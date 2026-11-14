/*
 * lf-brain-act.c - the brain's hands
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M24.  A decision becomes a short list of steps, each a command of the
 * control layer (the commands an MCP client or librefallctl plays with:
 * exit, travel, follow-waypoint, approach, activate, fight, loot-all,
 * rest, quest-accept) or one of the game's services the player uses
 * from a window (a guild's join, a quest item's use, the prompt's
 * button, the quest log's focus, the creation of the character).  The
 * steps run one after the other; a step that answers later (an agent's
 * walk, a rest) is polled every tick until its call completes.  A
 * follow-waypoint that ends at a travel step ("travel: Daggerfall
 * @207,213") goes on with the trip through the travel map.
 *
 * Nothing here moves the player but walking and the travel map, and
 * nothing sets a quest's task.
 */

#include "brain/lf-brain-private.h"
#include "economy/lf-economy-private.h"

#include <math.h>
#include <string.h>

#include "scripting/lf-script-api-private.h"

/* the brain's own command origin, as the control layer logs it */
#define ORIGIN "brain"

/*
 * BrainStep:
 * One command of the list: a control command (name and parameters), or
 * an internal step run in C (@internal != NULL).
 */
typedef gboolean (*InternalFunc)(LfBrain *self, const gchar *arg, gint64 number, GError **error);

typedef struct {
	gchar        *name;
	JsonObject   *params;
	InternalFunc  internal;
	gchar        *arg;
	gint64        number;
	gboolean      optional;  /* its failure goes on to the next step */
} BrainStep;

/* the hands' state, object data of the brain */
typedef struct {
	GQueue          steps;     /* BrainStep */
	LrgCommandCall *call;      /* the step running, NULL between steps */
	gchar          *running;   /* its command's name */
	LfBrainActionKind kind;
	guint64         uid;       /* the quest run the action is for */
	gint64          kills;     /* what the fights of the action killed */
	gboolean        in_town;   /* a wait in a town's streets (a refusal goes indoors) */
	guint           retries;   /* walks retried after "no path" this action */
	guint64         door;      /* the door the action walks to, 0 none */
	gboolean        clicked;   /* an activate of the action was consumed (a quest's click) */
	gdouble         follow_timeout; /* seconds a waypoint walk of this action may take */
	gboolean        optional;  /* the step running may fail (BrainStep.optional) */
} BrainHands;

#define HANDS_KEY "lf-brain-hands"

static void
step_free(gpointer data)
{
	BrainStep *step = data;

	g_free(step->name);
	g_clear_pointer(&step->params, json_object_unref);
	g_free(step->arg);
	g_free(step);
}

static void
hands_free(gpointer data)
{
	BrainHands *hands = data;

	g_queue_clear_full(&hands->steps, step_free);
	g_clear_object(&hands->call);
	g_free(hands->running);
	g_free(hands);
}

static BrainHands *
hands_of(LfBrain *self)
{
	BrainHands *hands;

	hands = g_object_get_data(G_OBJECT(self), HANDS_KEY);
	if (hands == NULL) {
		hands = g_new0(BrainHands, 1);
		g_queue_init(&hands->steps);
		g_object_set_data_full(G_OBJECT(self), HANDS_KEY, hands, hands_free);
	}
	return hands;
}

/* a control step; @params is taken (NULL: none) */
static void
push_command(
	BrainHands  *hands,
	const gchar *name,
	JsonObject  *params
){
	BrainStep *step = g_new0(BrainStep, 1);

	step->name = g_strdup(name);
	step->params = params != NULL ? params : json_object_new();
	g_queue_push_tail(&hands->steps, step);
}

static void
push_internal(
	BrainHands   *hands,
	const gchar  *name,
	InternalFunc  func,
	const gchar  *arg,
	gint64        number
){
	BrainStep *step = g_new0(BrainStep, 1);

	step->name = g_strdup(name);
	step->internal = func;
	step->arg = g_strdup(arg);
	step->number = number;
	g_queue_push_tail(&hands->steps, step);
}

/* as push_internal(), at the head: the step runs next */
static void
push_internal_head(
	BrainHands   *hands,
	const gchar  *name,
	InternalFunc  func,
	const gchar  *arg,
	gint64        number
){
	BrainStep *step = g_new0(BrainStep, 1);

	step->name = g_strdup(name);
	step->internal = func;
	step->arg = g_strdup(arg);
	step->number = number;
	g_queue_push_head(&hands->steps, step);
}

static JsonObject *
params_string(
	const gchar *key,
	const gchar *value
){
	JsonObject *params = json_object_new();

	json_object_set_string_member(params, key, value);
	return params;
}

static JsonObject *
params_number(
	const gchar *key,
	gdouble      value
){
	JsonObject *params = json_object_new();

	json_object_set_double_member(params, key, value);
	return params;
}

static JsonObject *
params_int(
	const gchar *key,
	gint64       value
){
	JsonObject *params = json_object_new();

	json_object_set_int_member(params, key, value);
	return params;
}

/* =========================================================================
 * Internal steps
 * ========================================================================= */

/* uses (reads) the quest item @number */
static gboolean
step_read(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfQuestSessionWorld *quest_world;
	LfItemCollection *items;
	LfPlayer *player;
	LfItem *item;
	gchar *key;

	(void)arg;
	key = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)number);
	/* read or not, a letter is tried once */
	g_hash_table_add(lf_brain_get_memory(self)->read, key);
	quest_world = lf_session_get_quest_world(session);
	player = lf_session_get_player(session);
	items = player != NULL ? lf_entity_get_items(LF_ENTITY(player)) : NULL;
	item = items != NULL ? lf_item_collection_find(items, (guint64)number) : NULL;
	if (quest_world == NULL || item == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "read: no item %" G_GINT64_FORMAT, number);
		return FALSE;
	}
	if (!lf_quest_session_world_use_item(quest_world, item)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "read: %s cannot be used", lf_item_get_name(item));
		return FALSE;
	}
	g_message("brain: read %s", lf_item_get_name(item));
	return TRUE;
}

/* joins the faction @number through its guild's service */
static gboolean
step_join(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfGuildManager *guilds = lf_session_get_guilds(session);

	if (guilds == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "join: no guilds");
		return FALSE;
	}
	if (!lf_guild_manager_can_join(guilds, session, (gint)number, error))
		return FALSE;
	if (!lf_guild_manager_join(guilds, session, (gint)number, error))
		return FALSE;
	g_message("brain: joined %s", arg != NULL ? arg : "the guild");
	return TRUE;
}

/* the guild's training service (the guild window's Training button):
 * @number the skill, @arg the guild's name; the brain stands in its hall */
static gboolean
step_train(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfEconomy *economy = lf_session_get_economy(session);
	gint faction;

	if (economy == NULL || arg == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "train: no trainer");
		return FALSE;
	}
	faction = lf_faction_table_find(lf_session_get_factions(session), arg);
	if (!lf_economy_train(economy, (LfSkill)number, faction, error))
		return FALSE;
	g_message("brain: trained %s at %s", lf_skill_get_display_name((LfSkill)number), arg);
	return TRUE;
}

gboolean
lf_brain_sellable(
	LfSession *session,
	LfItem    *item
){
	LfLaw *law;

	if (item == NULL || (!lf_item_is_weapon(item) && lf_item_get_armor_value(item) <= 0))
		return FALSE;
	if (lf_item_get_group(item) == LF_ITEM_GROUP_QUEST_ITEMS || lf_item_is_cursed(item) || lf_item_is_locked(item))
		return FALSE;
	law = session != NULL ? lf_law_get_for_session(session) : NULL;
	return law == NULL || !lf_law_is_stolen(law, item);
}

/* the unworn weapons and armour carried, each sold through the control
 * layer's "sell" (the store's own price, the trade window's rules); the
 * weapon put away for a fist fight is kept */
static gboolean
step_sell(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	BrainHands *hands = hands_of(self);
	LfSession *session = lf_brain_get_session(self);
	LfPlayer *player = lf_session_get_player(session);
	LfItemCollection *items = player != NULL ? lf_entity_get_items(LF_ENTITY(player)) : NULL;
	LfEquipTable *table = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	guint queued = 0;
	guint i;

	(void)arg;
	(void)number;
	for (i = 0; items != NULL && table != NULL && i < lf_item_collection_get_count(items); i++) {
		LfItem *item = lf_item_collection_get_item(items, i);
		g_autofree gchar *uid = NULL;
		BrainStep *sell;

		if (!lf_brain_sellable(session, item))
			continue;
		if (lf_equip_table_get_slot(table, item) != LF_EQUIP_SLOT_NONE ||
		    (guint64)lf_item_get_uid(item) == lf_brain_get_memory(self)->stowed)
			continue;
		uid = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)lf_item_get_uid(item));
		sell = g_new0(BrainStep, 1);
		sell->name = g_strdup("sell");
		sell->params = params_string("item", uid);
		/* one the store will not take: the next */
		sell->optional = TRUE;
		g_queue_push_tail(&hands->steps, sell);
		queued++;
	}
	if (queued == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "sell: nothing the store buys");
		return FALSE;
	}
	g_message("brain: %u pieces to sell", queued);
	return TRUE;
}

/* a loan of @number gold from the bank of the region the brain stands in
 * (the banking window's loan, lf_bank_transact()) */
/* puts @number gold of the purse into the region's bank the player is in
 * (the purse's weight: 400 pieces a kilogram) */
static gboolean
step_deposit(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfEconomy *economy = lf_session_get_economy(session);
	LfWorld *world = lf_session_get_world(session);
	gint region;

	(void)arg;
	if (economy == NULL || lf_economy_get_bank(economy) == NULL || world == NULL ||
	    lf_world_get_location(world) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "deposit: no bank here");
		return FALSE;
	}
	region = (gint)lf_location_get_region_index(lf_world_get_location(world));
	if (!lf_bank_transact(lf_economy_get_bank(economy), session, LF_BANK_TRANSACTION_DEPOSIT_GOLD, region, (gint)number,
	                      error))
		return FALSE;
	g_message("brain: deposited %" G_GINT64_FORMAT " gold", number);
	return TRUE;
}

static gboolean
step_borrow(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfEconomy *economy = lf_session_get_economy(session);
	LfWorld *world = lf_session_get_world(session);
	gint region;

	(void)arg;
	if (economy == NULL || lf_economy_get_bank(economy) == NULL || world == NULL ||
	    lf_world_get_location(world) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "borrow: no bank here");
		return FALSE;
	}
	region = (gint)lf_location_get_region_index(lf_world_get_location(world));
	if (!lf_bank_transact(lf_economy_get_bank(economy), session, LF_BANK_TRANSACTION_LOAN, region, (gint)number, error))
		return FALSE;
	/* the loan goes to the account; trips and lessons are paid from the
	 * purse: it is drawn (a smaller sum when the purse's weight refuses) */
	{
		g_autoptr(GError) local = NULL;

		if (!lf_bank_transact(lf_economy_get_bank(economy), session, LF_BANK_TRANSACTION_WITHDRAW_GOLD, region,
		                      (gint)number, &local)) {
			g_clear_error(&local);
			(void)lf_bank_transact(lf_economy_get_bank(economy), session, LF_BANK_TRANSACTION_WITHDRAW_GOLD, region,
			                       (gint)number / 3, &local);
		}
	}
	g_message("brain: borrowed %" G_GINT64_FORMAT " gold", number);
	return TRUE;
}

/* the run @number's item carried (the one named @arg, else its first)
 * put down at the player's feet, as the inventory's drop does: the
 * quest's "dropped at" condition takes it */
static gboolean
step_drop(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfQuestSessionWorld *quest_world = lf_session_get_quest_world(session);
	LfLootSystem *loot = lf_session_get_loot(session);
	LfPlayer *player = lf_session_get_player(session);
	LfItemCollection *items = player != NULL ? lf_entity_get_items(LF_ENTITY(player)) : NULL;
	LfItem *chosen = NULL;
	gfloat feet[3];
	guint i;

	for (i = 0; quest_world != NULL && items != NULL && i < lf_item_collection_get_count(items); i++) {
		LfItem *item = lf_item_collection_get_item(items, i);
		guint64 run = 0;
		g_autofree gchar *name = NULL;

		if (item == NULL || !lf_quest_session_world_get_item_run(quest_world, item, &run) || run != (guint64)number)
			continue;
		name = lf_item_get_name(item);
		if (chosen == NULL || (arg != NULL && name != NULL && g_strrstr(name, arg) != NULL))
			chosen = item;
	}
	if (chosen == NULL || loot == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "drop: no item of the quest carried");
		return FALSE;
	}
	lf_session_get_player_position(session, feet);
	if (lf_loot_system_drop(loot, chosen, feet) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "drop: the item would not go down");
		return FALSE;
	}
	g_message("brain: put the quest's item down");
	return TRUE;
}

/* in the shop the brain stands in, the weapon (no bow) of material
 * @number or better the purse pays for (the kind in hand, then the
 * hardest blow, then the lower price), keeping
 * LF_BRAIN_WEAPON_GOLD / 2 back; bought (the shop's own rules,
 * lf_shop_buy()) and then held (the "equip" command next) */
static gboolean
step_buy_weapon(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfEconomy *economy = lf_session_get_economy(session);
	BrainHands *hands = hands_of(self);
	g_autoptr(GPtrArray) basket = NULL;
	LfItemCollection *stock;
	LfShop *shop;
	LfItem *best = NULL;
	gint best_price = G_MAXINT;
	gint best_score = -1;
	gint held_type = -1;
	gdouble heavy_weight = 0.0;
	gint key;
	gint gold;
	guint i;

	(void)arg;
	/* the kind of weapon in hand: its skill is the one trained */
	{
		LfPlayer *player = lf_session_get_player(session);
		LfEquipTable *table = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
		LfItem *held = table != NULL ? lf_equip_table_get_item(table, LF_EQUIP_SLOT_RIGHT_HAND) : NULL;

		if (held != NULL && lf_item_is_weapon(held))
			held_type = (gint)lf_item_get_weapon_type(held);
	}
	key = lf_economy_current_building_key(session);
	shop = key != LF_BUILDING_KEY_NONE && economy != NULL ? lf_economy_get_shop(economy, key) : NULL;
	if (shop == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "buy-weapon: not in a shop");
		return FALSE;
	}
	gold = lf_economy_gold_amount(session);
	stock = lf_shop_get_stock(shop, session);
	for (i = 0; stock != NULL && i < lf_item_collection_get_count(stock); i++) {
		LfItem *item = lf_item_collection_get_item(stock, i);
		gint price;

		if (item == NULL || !lf_item_is_weapon(item) || lf_item_get_weapon_type(item) == LF_WEAPON_TYPE_BOW ||
		    lf_item_get_material(item) < (gint)number)
			continue;
		price = lf_trade_get_price(session, item, LF_TRADE_MODE_BUY, lf_shop_get_quality(shop),
		                           lf_shop_get_guild_faction(shop));
		if (price > gold - LF_BRAIN_WEAPON_GOLD / 2)
			continue;
		/* one the load takes (the shop refuses the rest: "You cannot
		 * carry that much"); the heaviest refused is told */
		if (!lf_economy_can_carry(session, lf_item_get_weight(item))) {
			heavy_weight = MAX(heavy_weight, lf_item_get_weight(item));
			continue;
		}
		/* the kind in hand first (its trained skill), then the hardest
		 * blow, then the lower price: a dagger for 12 gold took the place
		 * of a longsword before */
		{
			gint score = ((gint)lf_item_get_weapon_type(item) == held_type ? 1000 : 0) +
			             lf_formulas_weapon_template_max_damage(lf_item_get_template_index(item));

			if (score > best_score || (score == best_score && price < best_price)) {
				best = item;
				best_price = price;
				best_score = score;
			}
		}
	}
	if (best == NULL && heavy_weight > 0.0) {
		LfPlayer *player = lf_session_get_player(session);

		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "buy-weapon: You cannot carry that much (%.1f kg on %.1f of %d kg)", heavy_weight,
		            player != NULL ? lf_player_get_encumbrance(player) : 0.0,
		            player != NULL ? lf_formulas_max_encumbrance(lf_entity_get_attribute(LF_ENTITY(player),
		                                                                                  LF_ATTRIBUTE_STRENGTH)) : 0);
		return FALSE;
	}
	if (best == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "buy-weapon: no weapon of material %d the purse pays for",
		            (gint)number);
		return FALSE;
	}
	basket = g_ptr_array_new();
	g_ptr_array_add(basket, best);
	if (!lf_shop_buy(shop, session, basket, error))
		return FALSE;
	{
		g_autofree gchar *name = lf_item_get_name(best);
		g_autofree gchar *uid = g_strdup_printf("%" G_GUINT64_FORMAT, lf_item_get_uid(best));
		BrainStep *equip = g_new0(BrainStep, 1);

		g_message("brain: bought %s (material %d) for %d gold", name != NULL ? name : "a weapon",
		          lf_item_get_material(best), best_price);
		equip->name = g_strdup("equip");
		equip->params = params_string("item", uid);
		g_queue_push_head(&hands->steps, equip);
	}
	return TRUE;
}

/* the longest loiter a wait asks for at once (enhancements.loiter-limit-hours' default) */
#define WAIT_TURN (3)

/* a trip the foes about keep refusing, on no quest's way: a walk this far away from them */
#define LONG_WALK_AWAY (150.0f)

/* the Mages Guild's price factor: four times the casting cost (the
 * spellbook window's buy mode) */
#define BRAIN_SPELL_PRICE_FACTOR (4)

LfEffectBundleSettings *
lf_brain_standard_spell(
	LfSession   *session,
	const gchar *effect_key,
	gint        *price
){
	LfMagic *magic = lf_session_get_magic(session);
	LfEffectRegistry *registry = magic != NULL ? lf_magic_get_registry(magic) : NULL;
	LfSpellsStd *spells = magic != NULL ? lf_magic_get_spells(magic) : NULL;
	LfPlayer *player = lf_session_get_player(session);
	g_autoptr(LfEffectBundleSettings) best = NULL;
	gint best_points = G_MAXINT;
	guint i;

	if (price != NULL)
		*price = 0;
	if (registry == NULL || spells == NULL || player == NULL)
		return NULL;
	/* the cheapest of the standard spells of the one effect (Balyna's
	 * Antidote and Cure Poison both cure poison) */
	for (i = 0; i < lf_spells_std_get_count(spells); i++) {
		const LfSpellRecord *record = lf_spells_std_get_record(spells, i);
		g_autoptr(LfEffectBundleSettings) spell = NULL;
		gint points = 0;
		guint j;

		if (record == NULL || record->name == NULL || record->name[0] == '!')
			continue;
		spell = lf_effect_registry_spell_to_bundle_settings(registry, record, LF_BUNDLE_TYPE_SPELL, NULL);
		if (spell == NULL || spell->effects == NULL)
			continue;
		for (j = 0; j < spell->effects->len; j++) {
			const LfEffectEntry *entry = g_ptr_array_index(spell->effects, j);

			if (entry != NULL && g_strcmp0(entry->key, effect_key) == 0)
				break;
		}
		/* the one effect alone (not a bundle that also harms) */
		if (j == spell->effects->len || spell->effects->len != 1)
			continue;
		lf_magic_total_costs(registry, spell, LF_ENTITY(player), NULL, &points);
		if (points < best_points) {
			best_points = points;
			g_clear_pointer(&best, lf_effect_bundle_settings_unref);
			best = g_steal_pointer(&spell);
		}
	}
	if (best != NULL && price != NULL)
		*price = best_points * BRAIN_SPELL_PRICE_FACTOR;
	return (LfEffectBundleSettings *)g_steal_pointer(&best);
}

/* the standard spell @arg names an effect of (Levitate) bought in the
 * Mages Guild hall the brain stands in: the guild's own service rule
 * (lf_guild_manager_check_service(): "buy-spells-mages" is open to
 * anyone), the gold taken, the spell in the book */
static gboolean
step_buy_spell(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfGuildManager *guilds = lf_session_get_guilds(session);
	LfPlayer *player = lf_session_get_player(session);
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	gint faction;
	gint price;

	(void)number;
	faction = lf_faction_table_find(lf_session_get_factions(session), "The Mages Guild");
	if (guilds == NULL || player == NULL ||
	    !lf_guild_manager_check_service(guilds, session, faction, LF_GUILD_SERVICE_BUY_SPELLS_MAGES, error))
		return FALSE;
	spell = lf_brain_standard_spell(session, arg, &price);
	if (spell == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "buy-spell: no standard spell of %s", arg);
		return FALSE;
	}
	if (lf_entity_get_gold(LF_ENTITY(player)) < price) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "buy-spell: %s costs %d gold", spell->name, price);
		return FALSE;
	}
	lf_entity_set_gold(LF_ENTITY(player), lf_entity_get_gold(LF_ENTITY(player)) - price);
	lf_spellbook_add_spell(lf_entity_get_spellbook(LF_ENTITY(player)), spell);
	g_message("brain: bought %s for %d gold", spell->name, price);
	return TRUE;
}

/* the choice a pending spell waits for (DFU's Teleport window): @number
 * its index, -1 to close it */
static gboolean
step_choose(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfPlayer *player = lf_session_get_player(lf_brain_get_session(self));
	LfEffectManager *effects = player != NULL ? lf_entity_get_effects(LF_ENTITY(player)) : NULL;
	LfEffect *effect = effects != NULL ? lf_effects_find_choice(effects) : NULL;

	(void)arg;
	if (effect == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "choose: no spell waits for a choice");
		return FALSE;
	}
	if (!lf_effects_choose(effect, (gint)number, error))
		return FALSE;
	g_message("brain: chose %" G_GINT64_FORMAT " for %s", number, lf_effect_get_display_name(effect) != NULL ?
	          lf_effect_get_display_name(effect) : "the spell");
	return TRUE;
}

/* a lycanthrope's change back to the human form (DFU MorphSelf) */
static gboolean
step_human_form(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfPlayer *player = lf_session_get_player(lf_brain_get_session(self));
	LfEffectManager *effects = player != NULL ? lf_entity_get_effects(LF_ENTITY(player)) : NULL;

	(void)arg;
	(void)number;
	if (effects == NULL || !lf_curses_is_transformed(effects)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "human-form: not in beast form");
		return FALSE;
	}
	if (!lf_curses_shapechange(effects, FALSE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "human-form: the change did not take");
		return FALSE;
	}
	g_message("brain: back to the human form");
	return TRUE;
}

/* every disease cured by the temple the brain stands in, at its price
 * (lf_guild_manager_cure(): the guild's service rule, the gold) */
static gboolean
step_cure(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfGuildManager *guilds = lf_session_get_guilds(session);
	LfBuildingDirectory *buildings = lf_session_get_buildings(session);
	LfWorld *world = lf_session_get_world(session);
	const LfBuildingInfo *info = NULL;
	LfBuildingKey inside;

	(void)arg;
	(void)number;
	if (world != NULL && buildings != NULL && lf_world_get_interior(world, &inside, NULL))
		info = lf_building_directory_lookup(buildings,
			lf_building_directory_make_key(inside.block_x, inside.block_y, inside.record));
	if (guilds == NULL || info == NULL || info->building_type != LF_BUILDING_TYPE_TEMPLE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "cure: not in a temple");
		return FALSE;
	}
	if (!lf_guild_manager_cure(guilds, session, info->faction_id, info->quality, error))
		return FALSE;
	g_message("brain: cured at the temple");
	return TRUE;
}

/* a gift at the temple the brain stands in: @arg its name, @number the gold */
static gboolean
step_donate(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfGuildManager *guilds = lf_session_get_guilds(session);
	gint faction;

	if (guilds == NULL || arg == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "donate: no temple");
		return FALSE;
	}
	faction = lf_faction_table_find(lf_session_get_factions(session), arg);
	if (!lf_guild_manager_donate(guilds, session, faction, (gint)number, error))
		return FALSE;
	g_message("brain: gave %" G_GINT64_FORMAT " gold to %s", number, arg);
	return TRUE;
}

/* the agent's travel mode (@number an LfAgentTravel): walk the roads
 * across the map, or stop at a trip for the brain to take */
static gboolean
step_travel_mode(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	(void)arg;
	(void)error;
	lf_agent_set_travel(lf_agent_ensure_for_session(lf_brain_get_session(self)), (LfAgentTravel)number);
	return TRUE;
}

/* answers the prompt the brain holds: @number the button */
static gboolean
step_answer(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfQuestMachine *machine = lf_session_get_quest_machine(lf_brain_get_session(self));
	guint64 uid;
	guint prompt;
	const gchar *quest;
	const gchar *text;

	(void)arg;
	if (!lf_brain_get_prompt(self, &uid, &prompt, &quest, &text) || machine == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "answer: no prompt");
		return FALSE;
	}
	lf_brain_forget_prompt(self);
	if (!lf_quest_machine_answer_prompt(machine, prompt, (gint)number)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "answer: the prompt %u is gone", prompt);
		return FALSE;
	}
	return TRUE;
}

/* makes run @number the quest log's focus */
static gboolean
step_focus(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfQuestGuidance *guidance = lf_quest_guidance_attach(lf_brain_get_session(self));

	(void)arg;
	if (guidance == NULL || !lf_quest_guidance_set_focus(guidance, (guint64)number)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "focus: %" G_GINT64_FORMAT " is not in the log", number);
		return FALSE;
	}
	return TRUE;
}

static gboolean
step_check_entered(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
);

/*
 * the door of the building @arg names (a hall of the goal's guild): the
 * nearest static door of the active space whose building's name has
 * @arg, or whose building the faction @number owns.  Then the steps to
 * walk there and open it.
 */
static gboolean
step_find_door(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfBuildingDirectory *buildings = lf_session_get_buildings(session);
	g_autoptr(GArray) refs = NULL;
	g_autofree gchar *id = NULL;
	BrainHands *hands = hands_of(self);
	gfloat feet[3];
	gfloat best_d = -1.0f;
	gfloat tried_d = -1.0f;
	guint64 best = 0;
	guint64 tried = 0;
	guint i;

	if (lf_session_get_world(session) == NULL || buildings == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "enter: no town here");
		return FALSE;
	}
	lf_session_get_player_position(session, feet);
	refs = lf_script_world_collect_objects(lf_session_get_world(session), (gint)LF_SCENE_OBJECT_KIND_STATIC_DOOR);
	for (i = 0; i < refs->len; i++) {
		LfScriptObjectRef *ref = &g_array_index(refs, LfScriptObjectRef, i);
		const LfBuildingKey *key = lf_scene_object_get_building(ref->object);
		const LfBuildingInfo *info = NULL;
		const gchar *display = NULL;
		gfloat center[3];
		gfloat dx;
		gfloat dz;
		gint packed;

		/* "@dungeon": the location's dungeon entrance (no building) */
		if (g_strcmp0(arg, "@dungeon") == 0) {
			const LfSceneObjectStaticDoor *door = lf_scene_object_get_static_door(ref->object);

			if (door == NULL || door->type != LF_STATIC_DOOR_TYPE_DUNGEON_ENTRANCE)
				continue;
			goto candidate;
		}
		if (key == NULL)
			continue;
		packed = lf_building_directory_make_key(key->block_x, key->block_y, key->record);
		info = lf_building_directory_lookup(buildings, packed);
		display = lf_building_directory_get_display_name(buildings, packed);
		/* "@tavern": any tavern, the nearest; "@store": a pawn shop, an
		 * armourer or a weapon smith (they buy weapons and armour; a
		 * general store takes no armour: a run carried 119 pieces of it
		 * into one every day, sold nothing, and could not pay a trip) */
		if (g_strcmp0(arg, "@tavern") == 0) {
			if (info == NULL || info->building_type != LF_BUILDING_TYPE_TAVERN)
				continue;
		} else if (g_strcmp0(arg, "@weapons") == 0) {
			if (info == NULL || (info->building_type != LF_BUILDING_TYPE_WEAPON_SMITH &&
			                     info->building_type != LF_BUILDING_TYPE_GENERAL_STORE &&
			                     info->building_type != LF_BUILDING_TYPE_PAWN_SHOP))
				continue;
		} else if (g_strcmp0(arg, "@temple") == 0) {
			if (info == NULL || info->building_type != LF_BUILDING_TYPE_TEMPLE)
				continue;
		} else if (g_strcmp0(arg, "@bank") == 0) {
			if (info == NULL || info->building_type != LF_BUILDING_TYPE_BANK)
				continue;
		} else if (g_strcmp0(arg, "@store") == 0) {
			if (info == NULL || (info->building_type != LF_BUILDING_TYPE_PAWN_SHOP &&
			                     info->building_type != LF_BUILDING_TYPE_ARMORER &&
			                     info->building_type != LF_BUILDING_TYPE_WEAPON_SMITH))
				continue;
		} else if (!((info != NULL && number > 0 && info->faction_id == (gint)number &&
		       (info->building_type == LF_BUILDING_TYPE_GUILD_HALL || info->building_type == LF_BUILDING_TYPE_TEMPLE)) ||
		      (display != NULL && arg != NULL && g_strrstr(display, arg) != NULL)))
			continue;
candidate:
		lf_script_object_center(ref, center);
		dx = center[0] - feet[0];
		dz = center[2] - feet[2];
		/* a door the brain could not reach before: another one (the
		 * nearest of those kept, in case no other is left) */
		{
			g_autofree gchar *key = g_strdup_printf("door:%" G_GUINT64_FORMAT,
			                                        (guint64)lf_scene_object_get_load_id(ref->object));
			g_autofree gchar *trap = g_strdup_printf("trap:%" G_GUINT64_FORMAT,
			                                         (guint64)lf_scene_object_get_load_id(ref->object));

			/* a building whose exit walled the player in: never again
			 * when any of its kind will do ("@tavern"); a building
			 * named (the goal guild's hall) is the only one */
			if (arg != NULL && arg[0] == '@' && g_hash_table_contains(lf_brain_get_memory(self)->asked, trap))
				continue;
			/* a shop that had no weapon of the metal: the town's others */
			if (g_strcmp0(arg, "@weapons") == 0) {
				g_autofree gchar *noweapon = g_strdup_printf("noweapon:%" G_GUINT64_FORMAT,
				                                             (guint64)lf_scene_object_get_load_id(ref->object));

				if (g_hash_table_contains(lf_brain_get_memory(self)->asked, noweapon))
					continue;
			}

			if (g_hash_table_contains(lf_brain_get_memory(self)->asked, key)) {
				if (tried_d < 0.0f || dx * dx + dz * dz < tried_d) {
					tried_d = dx * dx + dz * dz;
					tried = lf_scene_object_get_load_id(ref->object);
				}
				continue;
			}
		}
		if (best_d < 0.0f || dx * dx + dz * dz < best_d) {
			best_d = dx * dx + dz * dz;
			best = lf_scene_object_get_load_id(ref->object);
		}
	}
	/* every door of it tried: the nearest again (a walk that stuck once
	 * may pass the next time), forgotten as tried */
	if (best == 0 && tried != 0) {
		g_autofree gchar *key = g_strdup_printf("door:%" G_GUINT64_FORMAT, (guint64)tried);

		g_hash_table_remove(lf_brain_get_memory(self)->asked, key);
		best = tried;
	}
	if (best == 0) {
		/* away from the streets (run from a wraith, the town's edge): to
		 * the middle of the town, then the doors once more */
		if (hands->retries < 1 && lf_world_get_space(lf_session_get_world(session)) == LF_SPACE_EXTERIOR) {
			BrainStep *again = g_new0(BrainStep, 1);
			BrainStep *middle = g_new0(BrainStep, 1);
			JsonObject *params = json_object_new();

			hands->retries++;
			again->name = g_strdup("find-door");
			again->internal = step_find_door;
			again->arg = g_strdup(arg);
			again->number = number;
			json_object_set_boolean_member(params, "town", TRUE);
			middle->name = g_strdup("exit");
			middle->params = params;
			g_queue_push_head(&hands->steps, again);
			g_queue_push_head(&hands->steps, middle);
			return TRUE;
		}
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "enter: no door of %s has streamed in", arg);
		return FALSE;
	}
	id = g_strdup_printf("%" G_GUINT64_FORMAT, best);
	hands->door = best;
	/* walk up to it, then open it: in front of the queue */
	{
		BrainStep *open = g_new0(BrainStep, 1);
		BrainStep *walk = g_new0(BrainStep, 1);
		BrainStep *check = g_new0(BrainStep, 1);

		check->name = g_strdup("entered");
		check->internal = step_check_entered;
		open->name = g_strdup("activate");
		open->params = params_string("id", id);
		walk->name = g_strdup("approach");
		walk->params = params_string("what", id);
		/* a walk held short of the door (a guild hall's door box lies
		 * metres behind its wall: Daggerfall's Fighters Guild) still
		 * tries the door from there; the activation's reach decides and
		 * "entered" fails the step when nothing opened */
		walk->optional = TRUE;
		g_queue_push_head(&hands->steps, check);
		g_queue_push_head(&hands->steps, open);
		g_queue_push_head(&hands->steps, walk);
	}
	return TRUE;
}

/* after a door's activation: still in the streets (a bank or a shop
 * shut at this hour, a door that kept its lock) is a failed entry, never
 * a success the brain enters again and again */
static gboolean
step_check_entered(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfWorld *world = lf_session_get_world(lf_brain_get_session(self));

	(void)arg;
	(void)number;
	if (world != NULL && lf_world_get_space(world) == LF_SPACE_EXTERIOR) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "enter: the door stayed shut");
		return FALSE;
	}
	return TRUE;
}

/*
 * asks the people of the goal's guild in this space for work: the first
 * member (the guild's kind of faction) with an offer the brain did not
 * take before; the steps to walk up to them and take it
 */
static gboolean
step_find_work(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfNpcManager *npcs = lf_session_get_npcs(session);
	LfGuildManager *guilds = lf_session_get_guilds(session);
	LfQuestSessionWorld *quest_world = lf_session_get_quest_world(session);
	LfBrainMemory *memory = lf_brain_get_memory(self);
	BrainHands *hands = hands_of(self);
	LfGuildKind kind;
	guint i;

	if (npcs == NULL || guilds == NULL || quest_world == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "work: nobody here");
		return FALSE;
	}
	kind = lf_guild_manager_get_guild_kind(guilds, (gint)number);
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc = lf_npc_manager_get_npc(npcs, i);
		g_autofree gchar *offer = NULL;
		g_autofree gchar *id = NULL;
		gint faction;

		if (npc == NULL)
			continue;
		faction = lf_npc_get_faction_id(npc);
		if (faction <= 0 || lf_guild_manager_get_guild_kind(guilds, faction) != kind)
			continue;
		id = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)lf_npc_get_load_id(npc));
		if (g_hash_table_contains(memory->asked, id))
			continue;
		offer = lf_quest_session_world_get_offer(quest_world, npc, NULL);
		if (offer == NULL)
			continue;
		g_hash_table_add(memory->asked, g_strdup(id));
		g_free(memory->questor);
		memory->questor = g_strdup(lf_npc_get_name(npc));
		g_message("brain: %s offers %s", lf_npc_get_name(npc) != NULL ? lf_npc_get_name(npc) : id, offer);
		{
			BrainStep *take = g_new0(BrainStep, 1);
			BrainStep *walk = g_new0(BrainStep, 1);
			JsonObject *params = json_object_new();

			json_object_set_string_member(params, "person", id);
			json_object_set_string_member(params, "quest", offer);
			take->name = g_strdup("quest-accept");
			take->params = params;
			walk->name = g_strdup("approach");
			walk->params = params_string("what", id);
			g_queue_push_head(&hands->steps, take);
			g_queue_push_head(&hands->steps, walk);
		}
		return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "work: nobody of %s here has work", arg);
	return FALSE;
}

/*
 * one crime of an initiation, @arg the crime: the nearest passer-by not
 * tried yet, walked up to and pickpocketed (the steal mode's click), or
 * attacked for a murder
 */
static gboolean
step_find_victim(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfNpcManager *npcs = lf_session_get_npcs(session);
	LfBrainMemory *memory = lf_brain_get_memory(self);
	BrainHands *hands = hands_of(self);
	g_autofree gchar *id = NULL;
	LfNpc *best = NULL;
	gfloat best_d = 0.0f;
	gfloat feet[3];
	guint i;

	(void)number;
	if (npcs == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "crime: nobody here");
		return FALSE;
	}
	lf_session_get_player_position(session, feet);
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc = lf_npc_manager_get_npc(npcs, i);
		g_autofree gchar *key = NULL;
		gfloat position[3];
		gfloat d;

		if (npc == NULL || lf_npc_get_kind(npc) != LF_NPC_KIND_MOBILE)
			continue;
		key = g_strdup_printf("victim:%" G_GUINT64_FORMAT, (guint64)lf_npc_get_load_id(npc));
		if (g_hash_table_contains(memory->asked, key))
			continue;
		lf_npc_get_position(npc, position);
		d = (position[0] - feet[0]) * (position[0] - feet[0]) + (position[2] - feet[2]) * (position[2] - feet[2]);
		if (best == NULL || d < best_d) {
			best = npc;
			best_d = d;
		}
	}
	if (best == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "crime: no passer-by left to try");
		return FALSE;
	}
	g_hash_table_add(memory->asked, g_strdup_printf("victim:%" G_GUINT64_FORMAT, (guint64)lf_npc_get_load_id(best)));
	id = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)lf_npc_get_load_id(best));
	{
		BrainStep *deed = g_new0(BrainStep, 1);
		BrainStep *walk = g_new0(BrainStep, 1);

		if (g_strcmp0(arg, "murder") == 0) {
			/* a townsperson is no entity to attack: faced and struck
			 * (any hit kills a passer-by) */
			BrainStep *face = g_new0(BrainStep, 1);

			face->name = g_strdup("face");
			face->params = params_string("what", id);
			deed->name = g_strdup("swing");
			deed->params = json_object_new();
			g_queue_push_head(&hands->steps, deed);
			deed = face;
		} else {
			deed->name = g_strdup("pickpocket");
			deed->internal = NULL;
			deed->params = params_string("id", id);
		}
		/* close: a pickpocket's reach is short and passers-by walk on */
		walk->name = g_strdup("approach");
		walk->params = params_string("what", id);
		json_object_set_double_member(walk->params, "tolerance", 0.6);
		g_queue_push_head(&hands->steps, deed);
		g_queue_push_head(&hands->steps, walk);
	}
	return TRUE;
}

/* pickpockets the person @arg (a load id) in front: the steal mode's click */
static gboolean
step_pickpocket(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfNpcManager *npcs = lf_session_get_npcs(session);
	guint64 id;
	guint i;

	(void)number;
	id = g_ascii_strtoull(arg, NULL, 10);
	for (i = 0; npcs != NULL && i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc = lf_npc_manager_get_npc(npcs, i);

		if (npc != NULL && lf_npc_get_load_id(npc) == id)
			return lf_npc_manager_click(npcs, session, npc, LF_ACTIVATION_MODE_STEAL, error);
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "crime: the passer-by walked away");
	return FALSE;
}

/* the weapon in the right hand put away (its uid remembered); fists next */
static gboolean
step_stow(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfPlayer *player = lf_session_get_player(lf_brain_get_session(self));
	LfEquipTable *table = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	LfItem *weapon = table != NULL ? lf_equip_table_get_item(table, LF_EQUIP_SLOT_RIGHT_HAND) : NULL;
	BrainHands *hands = hands_of(self);
	g_autofree gchar *uid = NULL;
	BrainStep *step;

	(void)arg;
	(void)number;
	(void)error;
	if (weapon == NULL)
		return TRUE;
	uid = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)lf_item_get_uid(weapon));
	lf_brain_get_memory(self)->stowed = (guint64)lf_item_get_uid(weapon);
	step = g_new0(BrainStep, 1);
	step->name = g_strdup("unequip");
	step->params = params_string("item", uid);
	g_queue_push_head(&hands->steps, step);
	return TRUE;
}

/*
 * the witch @number's service: a Daedra summoned (the cost paid), and
 * the Prince @arg's offer taken (the session starts its quest); another
 * Prince's offer is refused
 */
static gboolean
step_summon(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfNpcManager *npcs = lf_session_get_npcs(session);
	LfFactionTable *factions = lf_session_get_factions(session);
	LfDaedraSummoning *summoning = lf_daedra_summoning_get_for_session(session);
	LfWorldTime *clock = lf_session_get_world_time(session);
	LfDaedraSummoner summoner;
	const LfDaedra *daedra = NULL;
	LfDaedraSummonResult result;
	const gchar *name;
	LfNpc *witch = NULL;
	gint cost = 0;
	guint i;

	for (i = 0; npcs != NULL && i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc = lf_npc_manager_get_npc(npcs, i);

		if (npc != NULL && (gint64)lf_npc_get_load_id(npc) == number)
			witch = npc;
	}
	if (witch == NULL || summoning == NULL || factions == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "summon: the witch is gone");
		return FALSE;
	}
	summoner.faction_id = lf_npc_get_faction_id(witch);
	summoner.faction_type = lf_faction_table_get_faction_type(factions, summoner.faction_id);
	summoner.guild_group = lf_faction_table_get_guild_group(factions, summoner.faction_id);
	summoner.reputation = lf_faction_table_get_reputation(factions, summoner.faction_id);
	result = lf_daedra_summoning_summon(summoning, &summoner, clock != NULL ? lf_world_time_get_day_of_year(clock) : 1,
	                                    LF_DAEDRA_WEATHER_NONE, &daedra, &cost);
	name = daedra != NULL ? lf_faction_table_get_name(factions, daedra->faction_id) : NULL;
	g_message("brain: summoning (%d gold): %s%s%s", cost, lf_enum_to_nick(LF_TYPE_DAEDRA_SUMMON_RESULT, (gint)result),
	          name != NULL ? ": " : "", name != NULL ? name : "");
	if (result != LF_DAEDRA_SUMMON_OFFERED) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "summon: %s",
		            lf_enum_to_nick(LF_TYPE_DAEDRA_SUMMON_RESULT, (gint)result));
		return FALSE;
	}
	/* the goal's Prince: yes; another: no (its foes come; fought next) */
	(void)lf_daedra_summoning_answer(summoning, daedra, summoner.faction_id,
	                                 name != NULL && arg != NULL && g_strrstr(name, arg) != NULL);
	return TRUE;
}

/*
 * the quest item of run @number where the waypoint's target lies: the
 * container nearest that spot (its own at an item marker, a body, a
 * pile), walked to and taken by its id; nothing there: the steps that
 * look around it instead
 */
static gboolean
step_find_item(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfQuestGuidance *guidance = lf_quest_guidance_attach(session);
	LfLootSystem *loot = lf_session_get_loot(session);
	g_autoptr(LfQuestWaypoint) waypoint = NULL;
	BrainHands *hands = hands_of(self);
	LfContainer *best = NULL;
	gfloat best_d = 0.0f;
	gfloat spot[3];
	guint i;

	(void)arg;
	(void)error;
	waypoint = guidance != NULL ? lf_quest_guidance_get_waypoint(guidance, (guint64)number) : NULL;
	if (waypoint == NULL || (!waypoint->has_target && !waypoint->has_position) || loot == NULL) {
		push_command(hands, "loot-all", params_number("radius", 4.0));
		return TRUE;
	}
	memcpy(spot, waypoint->has_target ? waypoint->target : waypoint->position, sizeof spot);
	for (i = 0; i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container = lf_loot_system_get_container(loot, i);
		LfItemCollection *items;
		gfloat at[3];
		gfloat d;

		if (container == NULL || lf_container_get_kind(container) == LF_CONTAINER_KIND_SHOP_SHELVES)
			continue;
		items = lf_container_get_items(container);
		if (items == NULL || lf_item_collection_get_count(items) == 0)
			continue;
		lf_container_get_position(container, at);
		d = (at[0] - spot[0]) * (at[0] - spot[0]) + (at[1] - spot[1]) * (at[1] - spot[1]) +
		    (at[2] - spot[2]) * (at[2] - spot[2]);
		if (best == NULL || d < best_d) {
			best = container;
			best_d = d;
		}
	}
	if (best == NULL || best_d > 9.0f) {
		push_command(hands, "loot-all", params_number("radius", 4.0));
		return TRUE;
	}
	{
		BrainStep *walk = g_new0(BrainStep, 1);
		BrainStep *take = g_new0(BrainStep, 1);
		gfloat at[3];

		lf_container_get_position(best, at);
		walk->name = g_strdup("walk-to");
		walk->params = json_object_new();
		json_object_set_double_member(walk->params, "x", (gdouble)at[0]);
		json_object_set_double_member(walk->params, "y", (gdouble)at[1]);
		json_object_set_double_member(walk->params, "z", (gdouble)at[2]);
		json_object_set_double_member(walk->params, "tolerance", 1.0);
		take->name = g_strdup("loot");
		take->params = params_int("id", (gint64)lf_container_get_load_id(best));
		g_queue_push_head(&hands->steps, take);
		g_queue_push_head(&hands->steps, walk);
	}
	return TRUE;
}

/* the guard's question answered (@number 1: surrender) */
static gboolean
step_surrender(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfCrimeSystem *crime = lf_session_get_crime(session);

	(void)arg;
	lf_brain_forget_crime_asks(self);
	if (crime == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "surrender: no law here");
		return FALSE;
	}
	(void)lf_crime_system_answer_surrender(crime, session, number != 0, error);
	return error == NULL || *error == NULL;
}

/* the court: the plea @number, the sentence served */
static gboolean
step_court(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfSession *session = lf_brain_get_session(self);
	LfSentence sentence;

	(void)arg;
	lf_brain_forget_crime_asks(self);
	memset(&sentence, 0, sizeof sentence);
	if (!lf_court_sentence(session, (LfCourtPlea)number, &sentence, error))
		return FALSE;
	return lf_court_apply(session, &sentence, error);
}

/* the question's typed answer */
static gboolean
step_reply(
	LfBrain      *self,
	const gchar  *arg,
	gint64        number,
	GError      **error
){
	LfMainQuest *main_quest = lf_session_get_main_quest(lf_brain_get_session(self));

	(void)number;
	if (main_quest == NULL || lf_main_quest_get_question(main_quest) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "reply: no question waits");
		return FALSE;
	}
	if (!lf_main_quest_answer(main_quest, arg)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "reply: '%s' was not the answer", arg);
		return FALSE;
	}
	return TRUE;
}

/* =========================================================================
 * Building the steps
 * ========================================================================= */

/* the steps to the quest's waypoint, then @then (NULL: none) */
static void
push_follow(
	BrainHands  *hands,
	guint64      uid
){
	JsonObject *params = params_int("quest", (gint64)uid);

	/* a dungeon's walk to its target takes longer than two minutes */
	json_object_set_double_member(params, "timeout", hands->follow_timeout > 0.0 ? hands->follow_timeout : 600.0);
	push_command(hands, "follow-waypoint", params);
}

/*
 * end_stray_talk:
 * A conversation open while the action does not talk (a click on a
 * passer-by left open, the walker using the person it faces when it
 * stands stuck) holds the player and the foes still: it is ended.  The
 * actions that talk (work asked for, a person met, a prompt or a
 * question answered, the court) keep theirs.
 */
static void
end_stray_talk(
	LfBrain    *self,
	BrainHands *hands
){
	LfTalkManager *talk;

	switch (hands->kind) {
	case LF_BRAIN_ACTION_ASK_WORK:
	case LF_BRAIN_ACTION_MEET:
	case LF_BRAIN_ACTION_ANSWER:
	case LF_BRAIN_ACTION_REPLY:
	case LF_BRAIN_ACTION_SURRENDER:
	case LF_BRAIN_ACTION_COURT:
	case LF_BRAIN_ACTION_CRIME:
	case LF_BRAIN_ACTION_SUMMON:
	case LF_BRAIN_ACTION_JOIN:
	case LF_BRAIN_ACTION_TRAIN:
	case LF_BRAIN_ACTION_DONATE:
	case LF_BRAIN_ACTION_SELL:
	case LF_BRAIN_ACTION_BORROW:
	case LF_BRAIN_ACTION_BUY_SPELL:
	case LF_BRAIN_ACTION_CURE:
	case LF_BRAIN_ACTION_BUY_WEAPON:
		return;
	default:
		break;
	}
	talk = lf_session_get_talk(lf_brain_get_session(self));
	if (talk != NULL && lf_talk_manager_get_npc(talk) != NULL) {
		g_message("brain: a conversation open during %s is ended", lf_brain_action_kind_nick(hands->kind));
		lf_talk_manager_end(talk);
	}
}

gboolean
lf_brain_act(
	LfBrain              *self,
	const LfBrainAction  *action,
	GError              **error
){
	BrainHands *hands = hands_of(self);
	gint hours;

	lf_brain_act_cancel(self);
	hands->kind = action->kind;
	end_stray_talk(self, hands);
	hands->uid = 0;
	hands->kills = 0;
	hands->in_town = g_strcmp0(action->extra, "town") == 0;
	hands->retries = 0;
	hands->door = 0;
	hands->clicked = FALSE;
	/* a walk to the waypoint that ran out of its ten minutes: the next
	 * gets five (a run spent a quarter of its time on walks that timed
	 * out, three to an objective before time passed for it) */
	{
		const LfBrainMemory *memory = lf_brain_get_memory(self);

		hands->follow_timeout = memory->same_failures > 0 && memory->last_failed != NULL &&
		                        strstr(memory->last_failed, "follow-waypoint: timed out") != NULL ? 300.0 : 600.0;
	}
	switch (action->kind) {
	case LF_BRAIN_ACTION_LEAVE:
	case LF_BRAIN_ACTION_FLEE:
		push_command(hands, "exit", NULL);
		break;
	case LF_BRAIN_ACTION_TRAVEL: {
		JsonObject *params = params_string("place", action->target);

		if (action->extra != NULL)
			json_object_set_string_member(params, "region", action->extra);
		/* a quest's clock counts the trip: the fastest one (reckless, camping) */
		json_object_set_string_member(params, "options", "fast,camp");
		push_command(hands, "travel", params);
		break;
	}
	case LF_BRAIN_ACTION_FIGHT: {
		/* a strong foe (a Daedroth) takes longer than two minutes; the
		 * fight goes on while any foe would refuse a trip (its range) */
		JsonObject *params = params_number("radius", LF_BRAIN_FIGHT_REACH);

		json_object_set_double_member(params, "timeout", 300.0);
		push_command(hands, "fight", params);
		break;
	}
	case LF_BRAIN_ACTION_LOOT:
		push_command(hands, "loot-all", params_number("radius", LF_BRAIN_LOOT_RADIUS));
		break;
	case LF_BRAIN_ACTION_BARE:
		push_internal(hands, "stow", step_stow, NULL, 0);
		push_command(hands, "fight", params_number("radius", LF_BRAIN_FIGHT_REACH));
		break;
	case LF_BRAIN_ACTION_EQUIP: {
		g_autofree gchar *uid = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)action->number);

		push_command(hands, "equip", params_string("item", uid));
		break;
	}
	case LF_BRAIN_ACTION_CAST: {
		g_autofree gchar *id = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)action->number);
		JsonObject *params = params_string("spell", action->target);

		/* number 0: a spell on the caster (Cure Poison) */
		if (action->number == 0) {
			push_command(hands, "cast", params);
			break;
		}
		json_object_set_string_member(params, "target", id);
		/* within a touch spell's reach first (Shock is cast by touch:
		 * from 5 m the cast found "no target in reach") */
		{
			JsonObject *near = params_string("what", id);

			json_object_set_double_member(near, "tolerance", LF_BRAIN_CAST_REACH);
			json_object_set_double_member(near, "timeout", LF_BRAIN_CAST_APPROACH);
			push_command(hands, "approach", near);
		}
		push_command(hands, "face", params_string("what", id));
		push_command(hands, "cast", params);
		/* the cast's animation out before the next think (a second cast
		 * at once was refused "You are still casting") */
		push_command(hands, "wait", params_number("seconds", LF_BRAIN_CAST_SETTLE));
		break;
	}
	case LF_BRAIN_ACTION_RECALL:
		/* the cast, then a moment for it to take (its choice waits) */
		push_command(hands, "cast", params_string("spell", action->target));
		push_command(hands, "wait", params_number("seconds", 2.0));
		break;
	case LF_BRAIN_ACTION_CHOOSE:
		push_internal(hands, "choose", step_choose, NULL, action->number);
		break;
	case LF_BRAIN_ACTION_REST: {
		JsonObject *params = params_int("hours", 12);

		json_object_set_string_member(params, "mode", "until-healed");
		push_command(hands, "rest", params);
		break;
	}
	case LF_BRAIN_ACTION_WAIT: {
		JsonObject *params;
		LfWorldTime *clock = lf_session_get_world_time(lf_brain_get_session(self));
		gint now = clock != NULL ? lf_world_time_get_hour(clock) : 0;

		/* "stand": a few game seconds where the player is (the guards come) */
		/* out of the town: 500 m one way of four (north, east, south,
		 * west), the walk's own route */
		if (g_strcmp0(action->target, "out-of-town") == 0) {
			gfloat feet[3];
			gdouble a = (gdouble)action->number * G_PI / 2.0;
			JsonObject *walk;

			lf_session_get_player_position(lf_brain_get_session(self), feet);
			walk = params_number("x", (gdouble)feet[0] + sin(a) * 500.0);
			json_object_set_double_member(walk, "y", (gdouble)feet[1]);
			json_object_set_double_member(walk, "z", (gdouble)feet[2] + cos(a) * 500.0);
			json_object_set_double_member(walk, "tolerance", 20.0);
			json_object_set_double_member(walk, "timeout", 300.0);
			push_command(hands, "walk-to", walk);
			break;
		}
		if (g_strcmp0(action->target, "stand") == 0) {
			push_command(hands, "wait", params_number("seconds", 20.0));
			break;
		}

		hours = ((gint)action->number - now + 24) % 24;
		if (hours <= 0)
			hours = 1;
		/* loitering stops at its limit (three hours, DFU's enhancement):
		 * the hours asked for in turns of at most WAIT_TURN, so a day's
		 * wait is a day (a stalled objective was tried again every three
		 * hours, each try a dungeon's mechanism search) */
		while (hours > 0) {
			gint turn = MIN(hours, WAIT_TURN);

			params = params_int("hours", turn);
			json_object_set_string_member(params, "mode", "loiter");
			push_command(hands, "rest", params);
			hours -= turn;
		}
		break;
	}
	case LF_BRAIN_ACTION_READ:
		push_internal(hands, "read", step_read, NULL, action->number);
		break;
	case LF_BRAIN_ACTION_ENTER:
		push_internal(hands, "find-door", step_find_door, action->target,
		              action->target != NULL && *action->target != '@' ?
		              lf_faction_table_find(lf_session_get_factions(lf_brain_get_session(self)), action->target) : 0);
		break;
	case LF_BRAIN_ACTION_JOIN:
		push_internal(hands, "join", step_join, action->target, action->number);
		break;
	case LF_BRAIN_ACTION_TRAIN:
		push_internal(hands, "train", step_train, action->target, action->number);
		break;
	case LF_BRAIN_ACTION_DONATE:
		push_internal(hands, "donate", step_donate, action->target, action->number);
		break;
	case LF_BRAIN_ACTION_BUY_SPELL:
		push_internal(hands, "buy-spell", step_buy_spell, action->target, action->number);
		break;
	case LF_BRAIN_ACTION_HUMAN_FORM:
		push_internal(hands, "human-form", step_human_form, NULL, 0);
		break;
	case LF_BRAIN_ACTION_CURE:
		push_internal(hands, "cure", step_cure, NULL, 0);
		break;
	case LF_BRAIN_ACTION_BUY_WEAPON:
		push_internal(hands, "buy-weapon", step_buy_weapon, NULL, action->number);
		break;
	case LF_BRAIN_ACTION_SELL:
		push_internal(hands, "sell", step_sell, NULL, 0);
		break;
	case LF_BRAIN_ACTION_BORROW:
		push_internal(hands, "borrow", step_borrow, NULL, action->number);
		break;
	case LF_BRAIN_ACTION_DEPOSIT:
		push_internal(hands, "deposit", step_deposit, NULL, action->number);
		break;
	case LF_BRAIN_ACTION_ASK_WORK:
		push_internal(hands, "find-work", step_find_work, action->target, action->number);
		break;
	case LF_BRAIN_ACTION_CRIME:
		push_internal(hands, "find-victim", step_find_victim, action->target, 0);
		break;
	case LF_BRAIN_ACTION_FOLLOW:
		hands->uid = (guint64)action->number;
		push_follow(hands, hands->uid);
		break;
	case LF_BRAIN_ACTION_MEET: {
		/* to the person by name (the objective's), else the waypoint's
		 * target; the click a quest's "clicked npc" waits for */
		gboolean named = action->target != NULL && *action->target != '\0';

		hands->uid = (guint64)action->number;
		push_follow(hands, hands->uid);
		push_command(hands, "approach", params_string("what", named ? action->target : "waypoint"));
		push_command(hands, "activate", named ? params_string("id", action->target) : NULL);
		break;
	}
	case LF_BRAIN_ACTION_TAKE: {
		/* the quest item lies in its own container at an item marker (or
		 * on a body): to the waypoint's target, the container there taken */
		hands->uid = (guint64)action->number;
		push_follow(hands, hands->uid);
		push_internal(hands, "find-item", step_find_item, NULL, action->number);
		break;
	}
	case LF_BRAIN_ACTION_DEFEAT:
		hands->uid = (guint64)action->number;
		push_follow(hands, hands->uid);
		push_command(hands, "fight", params_number("radius", 24.0));
		break;
	case LF_BRAIN_ACTION_FOCUS:
		push_internal(hands, "focus", step_focus, NULL, action->number);
		break;
	case LF_BRAIN_ACTION_UNLOCK: {
		g_autofree gchar *id = g_strdup_printf("%" G_GINT64_FORMAT, action->number);

		push_command(hands, "approach", params_string("what", id));
		push_command(hands, "activate", params_string("id", id));
		break;
	}
	case LF_BRAIN_ACTION_USE: {
		g_autofree gchar *id = g_strdup_printf("%" G_GINT64_FORMAT, action->number);
		JsonObject *params = params_string("what", id);

		/* the way may be long (Lysandus' Tomb: a teleporter, two lifts,
		 * two levers and a fall, about five minutes of play) */
		json_object_set_double_member(params, "timeout", LF_BRAIN_USE_TIMEOUT);
		push_command(hands, "approach", params);
		push_command(hands, "activate", params_string("id", id));
		break;
	}
	case LF_BRAIN_ACTION_SURRENDER:
		push_internal(hands, "surrender", step_surrender, NULL, action->number);
		break;
	case LF_BRAIN_ACTION_COURT:
		push_internal(hands, "court", step_court, NULL, action->number);
		break;
	case LF_BRAIN_ACTION_REPLY:
		push_internal(hands, "reply", step_reply, action->target, 0);
		break;
	case LF_BRAIN_ACTION_SUMMON: {
		g_autofree gchar *id = g_strdup_printf("%" G_GINT64_FORMAT, action->number);

		push_command(hands, "approach", params_string("what", id));
		push_internal(hands, "summon", step_summon, action->target, action->number);
		break;
	}
	case LF_BRAIN_ACTION_ANSWER:
		push_internal(hands, "answer", step_answer, NULL, action->number);
		break;
	case LF_BRAIN_ACTION_RELOAD:
		push_command(hands, "load", params_string("slot", action->target != NULL ? action->target : "brain"));
		break;
	case LF_BRAIN_ACTION_DROP:
		/* to the place first (the objective's waypoint), then the item put down */
		push_follow(hands, (guint64)action->number);
		push_internal(hands, "drop", step_drop, action->target, action->number);
		break;
	case LF_BRAIN_ACTION_CHARGEN:
	case LF_BRAIN_ACTION_NONE:
	case LF_BRAIN_ACTION_DONE:
	case LF_BRAIN_ACTION_FAIL:
	default:
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "the hands do not %s",
		            lf_brain_action_kind_nick(action->kind));
		return FALSE;
	}
	return lf_brain_act_poll(self, error);
}

/* the next pending step started (internal ones run at once); FALSE when
 * none is left; @error when one failed */
static gboolean
start_next(
	LfBrain  *self,
	GError  **error
){
	BrainHands *hands = hands_of(self);
	LfControl *control = lf_brain_get_control(self);

	while (!g_queue_is_empty(&hands->steps)) {
		BrainStep *step = g_queue_pop_head(&hands->steps);
		gboolean ok;

		if (step->internal != NULL) {
			ok = step->internal(self, step->arg, step->number, error);
			step_free(step);
			if (!ok)
				return FALSE;
			continue;
		}
		if (g_strcmp0(step->name, "pickpocket") == 0) {
			const gchar *id = json_object_get_string_member(step->params, "id");

			ok = step_pickpocket(self, id, 0, error);
			step_free(step);
			if (!ok)
				return FALSE;
			continue;
		}
		g_clear_object(&hands->call);
		g_free(hands->running);
		hands->running = g_strdup(step->name);
		hands->optional = step->optional;
		hands->call = lrg_command_registry_invoke(lf_control_get_registry(control), step->name,
		                                          (JsonObject *)g_steal_pointer(&step->params), ORIGIN);
		step_free(step);
		return TRUE;
	}
	return FALSE;
}

/* a finished follow-waypoint that stopped at a travel step: the trip next */
static void
after_follow(
	BrainHands *hands,
	JsonNode   *result
){
	JsonObject *object;
	const gchar *message;

	if (result == NULL || !JSON_NODE_HOLDS_OBJECT(result))
		return;
	object = json_node_get_object(result);
	if (!json_object_has_member(object, "message"))
		return;
	message = json_object_get_string_member(object, "message");
	if (message == NULL || !g_str_has_prefix(message, "travel: "))
		return;
	{
		BrainStep *trip = g_new0(BrainStep, 1);

		trip->name = g_strdup("travel");
		trip->params = params_string("place", message + strlen("travel: "));
		json_object_set_string_member(trip->params, "options", "fast,camp");
		g_queue_push_head(&hands->steps, trip);
	}
}

/*
 * away_from_foes:
 * The point @distance metres from the feet, straight away from the
 * hostile enemies within the trip's range (LF_TRAVEL_ENEMY_RANGE,
 * lf_progression_enemy_near()), their mean position; FALSE when none
 * is there (an NPC's hostility, a foe not an entity).
 */
static gboolean
away_from_foes(
	LfSession *session,
	gfloat     distance,
	gfloat    *point
){
	LfEntityManager *entities = lf_session_get_entities(session);
	gfloat feet[3];
	gdouble sx = 0.0;
	gdouble sz = 0.0;
	gdouble len;
	guint n = 0;
	guint i;

	if (entities == NULL)
		return FALSE;
	lf_session_get_player_position(session, feet);
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity = lf_entity_manager_get_entity(entities, i);
		gfloat at[3];
		gdouble dx;
		gdouble dy;
		gdouble dz;

		if (entity == NULL || !LF_IS_ENEMY(entity) || lf_entity_is_dead(entity) ||
		    !lf_enemy_is_hostile(LF_ENEMY(entity)))
			continue;
		lf_entity_get_position(entity, at);
		dx = (gdouble)(at[0] - feet[0]);
		dy = (gdouble)(at[1] - feet[1]);
		dz = (gdouble)(at[2] - feet[2]);
		if (dx * dx + dy * dy + dz * dz > LF_TRAVEL_ENEMY_RANGE * LF_TRAVEL_ENEMY_RANGE)
			continue;
		sx += dx;
		sz += dz;
		n++;
	}
	if (n == 0)
		return FALSE;
	len = sqrt(sx * sx + sz * sz);
	/* right on top of the player: any way out, north */
	if (len < 0.01) {
		sx = 0.0;
		sz = -1.0;
		len = 1.0;
	}
	point[0] = feet[0] - (gfloat)(sx / len) * distance;
	point[1] = feet[1];
	point[2] = feet[2] - (gfloat)(sz / len) * distance;
	return TRUE;
}

gboolean
lf_brain_act_poll(
	LfBrain  *self,
	GError  **error
){
	BrainHands *hands = hands_of(self);

	end_stray_talk(self, hands);
	for (;;) {
		if (hands->call != NULL) {
			if (!lrg_command_call_is_done(hands->call))
				return TRUE;
			/* M24: rest refused to a vampire who has not fed ("you must
			 * feed before you can rest"), anywhere: the hours asked for
			 * are stood out instead (simulated seconds at the clock's
			 * scale), so the dusk a vampire's trip waits for does come
			 * (a run took turns between the trip and the refused rest,
			 * thousands of times, the clock standing still) */
			if (lrg_command_call_get_error(hands->call) != NULL && g_strcmp0(hands->running, "rest") == 0 &&
			    strstr(lrg_command_call_get_error(hands->call)->message, "must feed") != NULL) {
				LfWorldTime *clock = lf_session_get_world_time(lf_brain_get_session(self));
				JsonObject *asked = lrg_command_call_get_params(hands->call);
				gdouble scale = clock != NULL ? lf_world_time_get_time_scale(clock) : 12.0;
				gint64 hours = asked != NULL && json_object_has_member(asked, "hours") ?
				               json_object_get_int_member(asked, "hours") : 1;
				BrainStep *stand = g_new0(BrainStep, 1);

				stand->name = g_strdup("wait");
				stand->params = params_number("seconds", (gdouble)MAX(hours, 1) * 3600.0 / MAX(scale, 1.0));
				g_queue_push_head(&hands->steps, stand);
				g_clear_object(&hands->call);
				continue;
			}
			/* rest refused (foes near) away from a town: a few game
			 * minutes pass instead, as standing still would; in a
			 * town the brain waits indoors next (rest_refused) */
			if (lrg_command_call_get_error(hands->call) != NULL && g_strcmp0(hands->running, "rest") == 0 &&
			    hands->kind == LF_BRAIN_ACTION_WAIT && !hands->in_town) {
				gfloat point[3];

				/* first away from the foes (40, then 60 m: a wraith keeps
				 * no pace with a runner) and the rest again, twice; then
				 * standing, which a rest cannot be refused */
				if (hands->retries < 2 &&
				    away_from_foes(lf_brain_get_session(self), 40.0f + 20.0f * (gfloat)hands->retries, point)) {
					LrgCommandCall *failed = hands->call;
					BrainStep *away = g_new0(BrainStep, 1);
					BrainStep *again = g_new0(BrainStep, 1);

					hands->retries++;
					away->name = g_strdup("walk-to");
					away->params = params_number("x", (gdouble)point[0]);
					json_object_set_double_member(away->params, "y", (gdouble)point[1]);
					json_object_set_double_member(away->params, "z", (gdouble)point[2]);
					json_object_set_double_member(away->params, "tolerance", 4.0);
					json_object_set_double_member(away->params, "timeout", 40.0);
					away->optional = TRUE;
					again->name = g_strdup("rest");
					again->params = json_object_ref(lrg_command_call_get_params(failed));
					g_queue_push_head(&hands->steps, again);
					g_queue_push_head(&hands->steps, away);
					hands->call = NULL;
					g_object_unref(failed);
					continue;
				} else if (hands->retries < 3 &&
				           lf_world_get_space(lf_session_get_world(lf_brain_get_session(self))) !=
				           LF_SPACE_EXTERIOR) {
					/* still refused in a dungeon or a building: its
					 * hostiles count through the walls (a werewolf's full
					 * moon in Castle Wayrest, its guards about, stood the
					 * hours out in real time, two game hours in ten
					 * minutes); out on foot, then the rest again, once */
					LrgCommandCall *failed = hands->call;
					BrainStep *out = g_new0(BrainStep, 1);
					BrainStep *again = g_new0(BrainStep, 1);

					hands->retries = 3;
					out->name = g_strdup("exit");
					out->optional = TRUE;
					again->name = g_strdup("rest");
					again->params = json_object_ref(lrg_command_call_get_params(failed));
					g_queue_push_head(&hands->steps, again);
					g_queue_push_head(&hands->steps, out);
					hands->call = NULL;
					g_object_unref(failed);
					continue;
				} else {
					BrainStep *stand = g_new0(BrainStep, 1);

					stand->name = g_strdup("wait");
					stand->params = params_number("seconds", 300.0);
					g_queue_push_head(&hands->steps, stand);
					g_clear_object(&hands->call);
					continue;
				}
			}
			/* a trip refused with enemies nearby (a wraith that shadows
			 * the player through the streets): run away from them for a
			 * stretch, then the trip again, three times */
			/* the trip still refused after three walks away, on a quest's
			 * way: the waypoint walked instead (the agent's walk mode
			 * follows the roads a map pixel at a time, which no foe
			 * about forbids), the trips back on after it */
			if (lrg_command_call_get_error(hands->call) != NULL && hands->retries == 3 && hands->uid != 0 &&
			    g_strcmp0(hands->running, "travel") == 0 &&
			    strstr(lrg_command_call_get_error(hands->call)->message, "enemies nearby") != NULL) {
				hands->retries++;
				push_internal_head(hands, "trips", step_travel_mode, NULL, (gint64)LF_AGENT_TRAVEL_STOP);
				{
					BrainStep *walk = g_new0(BrainStep, 1);

					walk->name = g_strdup("follow-waypoint");
					walk->params = params_int("quest", (gint64)hands->uid);
					json_object_set_double_member(walk->params, "timeout", 1200.0);
					g_queue_push_head(&hands->steps, walk);
				}
				push_internal_head(hands, "walks", step_travel_mode, NULL, (gint64)LF_AGENT_TRAVEL_WALK);
				g_clear_object(&hands->call);
				continue;
			}
			/* ... and on no quest's way (the trip to the goal's town): a
			 * long walk away from them, LONG_WALK_AWAY, then the trip once
			 * more (a centaur out of reach in the wilderness refused 115
			 * trips in a row; no foe about holds a player far off) */
			if (lrg_command_call_get_error(hands->call) != NULL && hands->retries == 3 && hands->uid == 0 &&
			    g_strcmp0(hands->running, "travel") == 0 &&
			    strstr(lrg_command_call_get_error(hands->call)->message, "enemies nearby") != NULL) {
				LrgCommandCall *failed = hands->call;
				gfloat point[3];

				hands->retries++;
				if (away_from_foes(lf_brain_get_session(self), LONG_WALK_AWAY, point)) {
					BrainStep *again = g_new0(BrainStep, 1);
					BrainStep *away = g_new0(BrainStep, 1);

					again->name = g_strdup("travel");
					again->params = json_object_ref(lrg_command_call_get_params(failed));
					away->name = g_strdup("walk-to");
					away->params = params_number("x", (gdouble)point[0]);
					json_object_set_double_member(away->params, "y", (gdouble)point[1]);
					json_object_set_double_member(away->params, "z", (gdouble)point[2]);
					json_object_set_double_member(away->params, "tolerance", 6.0);
					json_object_set_double_member(away->params, "timeout", 240.0);
					away->optional = TRUE;
					g_queue_push_head(&hands->steps, again);
					g_queue_push_head(&hands->steps, away);
					hands->call = NULL;
					g_object_unref(failed);
					continue;
				}
			}
			if (lrg_command_call_get_error(hands->call) != NULL && hands->retries < 3 &&
			    g_strcmp0(hands->running, "travel") == 0 &&
			    strstr(lrg_command_call_get_error(hands->call)->message, "enemies nearby") != NULL) {
				LrgCommandCall *failed = hands->call;
				BrainStep *again = g_new0(BrainStep, 1);
				BrainStep *away = g_new0(BrainStep, 1);
				BrainStep *turn = g_new0(BrainStep, 1);

				gfloat point[3];

				hands->retries++;
				again->name = g_strdup("travel");
				again->params = json_object_ref(lrg_command_call_get_params(failed));
				/* a walk planned away from the hostiles that refuse the
				 * trip (30, 45, 60 m): it may fail, the trip is tried after */
				if (away_from_foes(lf_brain_get_session(self), 15.0f + 15.0f * (gfloat)hands->retries, point)) {
					away->name = g_strdup("walk-to");
					away->params = params_number("x", (gdouble)point[0]);
					json_object_set_double_member(away->params, "y", (gdouble)point[1]);
					json_object_set_double_member(away->params, "z", (gdouble)point[2]);
					json_object_set_double_member(away->params, "tolerance", 4.0);
					json_object_set_double_member(away->params, "timeout", 40.0);
					away->optional = TRUE;
					step_free(turn);
				} else {
					away->name = g_strdup("move");
					away->params = params_string("direction", "forward");
					json_object_set_double_member(away->params, "seconds", 12.0);
					json_object_set_boolean_member(away->params, "run", TRUE);
					turn->name = g_strdup("turn");
					turn->params = params_number("degrees", 180.0);
				}
				g_queue_push_head(&hands->steps, again);
				g_queue_push_head(&hands->steps, away);
				/* blind, first away from where it faces (the foe in front), then on */
				if (!away->optional && hands->retries == 1)
					g_queue_push_head(&hands->steps, turn);
				else if (!away->optional)
					step_free(turn);
				hands->call = NULL;
				g_object_unref(failed);
				continue;
			}
			/* a trip refused indoors (the waypoint's exit said done, the
			 * player still inside): out on foot first, then the trip, once */
			if (lrg_command_call_get_error(hands->call) != NULL && g_strcmp0(hands->running, "travel") == 0 &&
			    strstr(lrg_command_call_get_error(hands->call)->message, "indoors") != NULL &&
			    hands->retries < 3) {
				LrgCommandCall *failed = hands->call;
				BrainStep *out = g_new0(BrainStep, 1);
				BrainStep *again = g_new0(BrainStep, 1);

				hands->retries = 3;
				out->name = g_strdup("exit");
				again->name = g_strdup("travel");
				again->params = json_object_ref(lrg_command_call_get_params(failed));
				g_queue_push_head(&hands->steps, again);
				g_queue_push_head(&hands->steps, out);
				hands->call = NULL;
				g_object_unref(failed);
				continue;
			}
			/* a trip the purse cannot pay (an inn, a ship's passage): on
			 * foot and camping, once */
			/* (the first refusal goes back to the brain, which sells the
			 * loot it carries first: memory->need_gold) */
			if (lrg_command_call_get_error(hands->call) != NULL && g_strcmp0(hands->running, "travel") == 0 &&
			    strstr(lrg_command_call_get_error(hands->call)->message, "enough gold") != NULL &&
			    hands->retries < 4 && lf_brain_get_memory(self)->need_gold) {
				LrgCommandCall *failed = hands->call;
				BrainStep *again = g_new0(BrainStep, 1);

				hands->retries = 4;
				again->name = g_strdup("travel");
				again->params = json_object_ref(lrg_command_call_get_params(failed));
				json_object_set_string_member(again->params, "options", "fast,camp,foot");
				g_queue_push_head(&hands->steps, again);
				hands->call = NULL;
				g_object_unref(failed);
				continue;
			}
			/* a walk with no path from where the player stands (off the
			 * walk grid, wedged in a corner): a step back and aside, then
			 * the walk again, twice */
			if (lrg_command_call_get_error(hands->call) != NULL && hands->retries < 2 &&
			    (g_strcmp0(hands->running, "exit") == 0 || g_strcmp0(hands->running, "follow-waypoint") == 0 ||
			     g_strcmp0(hands->running, "approach") == 0) &&
			    (strstr(lrg_command_call_get_error(hands->call)->message, "no path") != NULL ||
			     strstr(lrg_command_call_get_error(hands->call)->message, "stuck") != NULL)) {
				LrgCommandCall *failed = hands->call;
				BrainStep *again = g_new0(BrainStep, 1);
				BrainStep *aside = g_new0(BrainStep, 1);
				BrainStep *back = g_new0(BrainStep, 1);
				JsonObject *params;

				hands->retries++;
				again->name = g_strdup(hands->running);
				again->params = json_object_ref(lrg_command_call_get_params(failed));
				/* a walk that may fail (to a door: the door is tried from
				 * where it ends) stays one that may */
				again->optional = hands->optional;
				aside->name = g_strdup("move");
				aside->params = params_string("direction", hands->retries % 2 == 1 ? "left" : "right");
				json_object_set_double_member(aside->params, "seconds", 0.8);
				back->name = g_strdup("move");
				params = params_string("direction", "back");
				json_object_set_double_member(params, "seconds", 0.8);
				back->params = params;
				g_queue_push_head(&hands->steps, again);
				g_queue_push_head(&hands->steps, aside);
				g_queue_push_head(&hands->steps, back);
				hands->call = NULL;
				g_object_unref(failed);
				continue;
			}
			/* a step that may fail (a walk away from foes): the next one */
			if (lrg_command_call_get_error(hands->call) != NULL && hands->optional) {
				/* a piece the store refused is in the journal: a run sold
				 * nothing for days with 17030 gold of loot in the pack */
				if (g_strcmp0(hands->running, "sell") == 0)
					g_message("brain: sell failed (%s)", lrg_command_call_get_error(hands->call)->message);
				else
					g_debug("brain: %s failed (%s): on", hands->running,
					        lrg_command_call_get_error(hands->call)->message);
				g_clear_object(&hands->call);
				if (!start_next(self, error))
					return FALSE;
				if (hands->call == NULL)
					return FALSE;
				continue;
			}
			if (lrg_command_call_get_error(hands->call) != NULL) {
				g_propagate_error(error, g_error_copy(lrg_command_call_get_error(hands->call)));
				g_queue_clear_full(&hands->steps, step_free);
				g_clear_object(&hands->call);
				return FALSE;
			}
			/* the result of a quest-accept is the goal's run */
			if (g_strcmp0(hands->running, "quest-accept") == 0) {
				JsonNode *result = lrg_command_call_get_result(hands->call);

				if (result != NULL && JSON_NODE_HOLDS_OBJECT(result) &&
				    json_object_has_member(json_node_get_object(result), "uid"))
					lf_brain_get_memory(self)->goal_uid =
						(guint64)json_object_get_int_member(json_node_get_object(result), "uid");
			}
			if (g_strcmp0(hands->running, "follow-waypoint") == 0)
				after_follow(hands, lrg_command_call_get_result(hands->call));
			/* a trip's end in the log: where it was for, where it ended,
			 * and whether an encounter stopped it on the way */
			if (g_strcmp0(hands->running, "travel") == 0) {
				JsonNode *result = lrg_command_call_get_result(hands->call);
				JsonObject *params = lrg_command_call_get_params(hands->call);
				JsonObject *object;

				object = result != NULL && JSON_NODE_HOLDS_OBJECT(result) ? json_node_get_object(result) : NULL;
				g_message("brain: trip to %s (%s) ended at %s%s",
				          params != NULL && json_object_has_member(params, "place") ?
				          json_object_get_string_member(params, "place") : "?",
				          params != NULL && json_object_has_member(params, "options") ?
				          json_object_get_string_member(params, "options") : "default",
				          object != NULL && json_object_has_member(object, "location") ?
				          json_object_get_string_member(object, "location") : "the wilderness",
				          object != NULL && json_object_get_boolean_member_with_default(object, "interrupted", FALSE) ?
				          ", stopped by an encounter" : "");
			}
			if (g_strcmp0(hands->running, "activate") == 0) {
				JsonNode *result = lrg_command_call_get_result(hands->call);

				if (result != NULL && JSON_NODE_HOLDS_OBJECT(result) &&
				    json_object_has_member(json_node_get_object(result), "outcome") &&
				    g_strcmp0(json_object_get_string_member(json_node_get_object(result), "outcome"), "clicked") == 0)
					hands->clicked = TRUE;
			}
			if (g_strcmp0(hands->running, "fight") == 0) {
				JsonNode *result = lrg_command_call_get_result(hands->call);

				if (result != NULL && JSON_NODE_HOLDS_OBJECT(result) &&
				    json_object_has_member(json_node_get_object(result), "kills"))
					hands->kills += json_object_get_int_member(json_node_get_object(result), "kills");
			}
			g_clear_object(&hands->call);
		}
		if (!start_next(self, error))
			return FALSE;
		if (hands->call == NULL)
			return FALSE;
	}
}

void
lf_brain_act_cancel(LfBrain *self)
{
	BrainHands *hands = hands_of(self);

	g_queue_clear_full(&hands->steps, step_free);
	if (hands->call != NULL && !lrg_command_call_is_done(hands->call))
		lrg_command_call_cancel(hands->call);
	g_clear_object(&hands->call);
	g_clear_pointer(&hands->running, g_free);
	/* a walk across the map cut short: the trips are the brain's again */
	if (lf_brain_get_session(self) != NULL)
		lf_agent_set_travel(lf_agent_ensure_for_session(lf_brain_get_session(self)), LF_AGENT_TRAVEL_STOP);
}

guint64
lf_brain_act_get_uid(LfBrain *self)
{
	return hands_of(self)->uid;
}

const gchar *
lf_brain_act_get_running(LfBrain *self)
{
	return hands_of(self)->running;
}

gint64
lf_brain_act_get_kills(LfBrain *self)
{
	return hands_of(self)->kills;
}

guint64
lf_brain_act_get_door(LfBrain *self)
{
	return hands_of(self)->door;
}

gboolean
lf_brain_act_was_clicked(LfBrain *self)
{
	return hands_of(self)->clicked;
}

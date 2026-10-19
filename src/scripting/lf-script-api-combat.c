/*
 * lf-script-api-combat.c - lf.combat.*: combat feel (M11, U11.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.combat and the flat names lf_combat_*: the death mode and the
 * respawn (its point, the penalty), the arrows (stuck piles, fletching),
 * the hits' flash and sprays, the off hand and the readied hands, the
 * wallet, the healing supply and repair kits (docs/combat/feel.org).
 * Refusals that are part of play (a cooldown, nothing to use) return
 * nil or 0; a call without a session raises LF_ERROR_UNSUPPORTED.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* =========================================================================
 * Helpers
 * ========================================================================= */

/* the session's combat feel (LF_ERROR_UNSUPPORTED without it) */
static LfCombatFeel *
require_feel(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfCombatFeel *feel;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	feel = lf_combat_feel_get_for_session(session);
	if (feel == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no combat feel", name);
	return feel;
}

/* the start of every host function: the arity and the feel */
#define FEEL_BEGIN(fname, lo, hi) \
	LfCombatFeel *feel; \
	(void)scripting; \
	(void)args; \
	if (!lf_script_check_arity((fname), n_args, (lo), (hi), error)) \
		return FALSE; \
	feel = require_feel(user_data, (fname), error); \
	if (feel == NULL) \
		return FALSE

/* =========================================================================
 * Respawn
 * ========================================================================= */

/* lf.combat.death_mode() -> "classic", "respawn" or "spirit" */
static gboolean
host_combat_death_mode(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	FEEL_BEGIN("lf.combat.death_mode", 0, 0);
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_DEATH_MODE, (gint)lf_combat_feel_get_death_mode(feel)));
	return TRUE;
}

/* lf.combat.respawn() -> true when the dead player came back, else false */
static gboolean
host_combat_respawn(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	gboolean done;

	FEEL_BEGIN("lf.combat.respawn", 0, 0);
	done = lf_combat_feel_respawn(feel, &refused);
	if (!done)
		g_debug("lf.combat.respawn: %s", refused->message);
	lf_script_return_boolean(return_value, done);
	return TRUE;
}

/* lf.combat.respawn_kind() -> "none", "town", "temple" or "dungeon" */
static gboolean
host_combat_respawn_kind(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfRespawnPoint point;

	FEEL_BEGIN("lf.combat.respawn_kind", 0, 0);
	lf_combat_feel_get_respawn_point(feel, &point);
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_RESPAWN_KIND, (gint)point.kind));
	return TRUE;
}

/* lf.combat.respawn_map() -> "x,y" of the point's map pixel, nil for none */
static gboolean
host_combat_respawn_map(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfRespawnPoint point;

	FEEL_BEGIN("lf.combat.respawn_map", 0, 0);
	if (lf_combat_feel_get_respawn_point(feel, &point))
		text = g_strdup_printf("%d,%d", point.map_x, point.map_y);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.combat.debuff() -> seconds left on the respawn penalty */
static gboolean
host_combat_debuff(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	FEEL_BEGIN("lf.combat.debuff", 0, 0);
	lf_script_return_double(return_value, lf_combat_feel_get_debuff_remaining(feel, NULL));
	return TRUE;
}

/* lf.combat.gold_loss(gold, percent) -> what a respawn takes */
static gboolean
host_combat_gold_loss(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	gdouble gold;
	gdouble percent;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.combat.gold_loss", n_args, 2, 2, error) ||
	    !lf_script_require_number("lf.combat.gold_loss", args, 0, &gold, error) ||
	    !lf_script_require_number("lf.combat.gold_loss", args, 1, &percent, error))
		return FALSE;
	lf_script_return_int(return_value, lf_combat_feel_gold_loss((gint)gold, (gint)percent));
	return TRUE;
}

/* =========================================================================
 * Arrows
 * ========================================================================= */

/* lf.combat.fletch() -> arrows made, 0 when refused */
static gboolean
host_combat_fletch(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;

	FEEL_BEGIN("lf.combat.fletch", 0, 0);
	lf_script_return_int(return_value, lf_combat_feel_fletch(feel, &refused));
	return TRUE;
}

/* lf.combat.stuck_arrows() -> the arrows stuck in the active space */
static gboolean
host_combat_stuck_arrows(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootSystem *loot;
	gint64 count;
	guint i;

	FEEL_BEGIN("lf.combat.stuck_arrows", 0, 0);
	loot = lf_session_get_loot(lf_combat_feel_get_session(feel));
	count = 0;
	for (i = 0; loot != NULL && i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container;
		LfItemCollection *items;
		guint k;

		container = lf_loot_system_get_container(loot, i);
		if (g_strcmp0(lf_container_get_name(container), LF_COMBAT_FEEL_STUCK_ARROWS_NAME) != 0)
			continue;
		items = lf_container_get_items(container);
		for (k = 0; k < lf_item_collection_get_count(items); k++)
			count += lf_item_get_stack_count(lf_item_collection_get_item(items, k));
	}
	lf_script_return_int(return_value, count);
	return TRUE;
}

/* lf.combat.stick_arrow(x, y, z) -> true when an arrow now sticks there */
static gboolean
host_combat_stick_arrow(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	gfloat point[3];

	FEEL_BEGIN("lf.combat.stick_arrow", 3, 3);
	if (!lf_script_require_position("lf.combat.stick_arrow", args, 0, point, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_combat_feel_stick_arrow(feel, point) != NULL);
	return TRUE;
}

/* =========================================================================
 * Hits and hands
 * ========================================================================= */

/* lf.combat.hit(id, amount): a hit's flash and spray on enemy id */
static gboolean
host_combat_hit(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntityManager *entities;
	LfEntity *entity;
	guint64 load_id;
	gdouble amount;

	FEEL_BEGIN("lf.combat.hit", 2, 2);
	(void)return_value;
	if (!lf_script_require_load_id("lf.combat.hit", args, 0, &load_id, error) ||
	    !lf_script_require_number("lf.combat.hit", args, 1, &amount, error))
		return FALSE;
	entities = lf_session_get_entities(lf_combat_feel_get_session(feel));
	entity = entities != NULL ? lf_entity_manager_find(entities, load_id) : NULL;
	if (entity == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.combat.hit: no entity %" G_GUINT64_FORMAT " in the active space", load_id);
		return FALSE;
	}
	lf_combat_feel_hit(feel, entity, (gint)amount);
	return TRUE;
}

/* lf.combat.spray(kind, x, y, z): a spray of "blood", "dust" or "sparks" */
static gboolean
host_combat_spray(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *nick;
	gfloat point[3];
	gint kind;

	FEEL_BEGIN("lf.combat.spray", 4, 4);
	(void)return_value;
	nick = lf_script_require_string("lf.combat.spray", args, 0, error);
	if (nick == NULL || !lf_script_require_position("lf.combat.spray", args, 1, point, error))
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_IMPACT_KIND, nick, &kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.combat.spray: unknown spray \"%s\"", nick);
		return FALSE;
	}
	lf_combat_feel_spray(feel, (LfImpactKind)kind, point);
	return TRUE;
}

/* lf.combat.sprays() -> the live spray particles of every kind */
static gboolean
host_combat_sprays(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	FEEL_BEGIN("lf.combat.sprays", 0, 0);
	lf_script_return_int(return_value,
	                     (gint64)lf_combat_feel_get_spray_particles(feel, LF_IMPACT_KIND_BLOOD) +
	                     lf_combat_feel_get_spray_particles(feel, LF_IMPACT_KIND_DUST) +
	                     lf_combat_feel_get_spray_particles(feel, LF_IMPACT_KIND_SPARKS) +
	                     lf_combat_feel_get_spray_particles(feel, LF_IMPACT_KIND_FLAME) +
	                     lf_combat_feel_get_spray_particles(feel, LF_IMPACT_KIND_WARD));
	return TRUE;
}

/* lf.combat.off_hand() -> the off-hand weapon's name when dual wielding, nil */
static gboolean
host_combat_off_hand(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *name = NULL;
	LfMelee *melee;
	LfItem *off;

	FEEL_BEGIN("lf.combat.off_hand", 0, 0);
	melee = lf_session_get_melee(lf_combat_feel_get_session(feel));
	off = melee != NULL ? lf_melee_get_off_hand(melee, NULL) : NULL;
	if (off != NULL)
		name = lf_item_get_name(off);
	lf_script_return_string(return_value, name);
	return TRUE;
}

/* lf.combat.readied() -> true while a ready spell's hands are held up */
static gboolean
host_combat_readied(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSpellCast *cast;

	FEEL_BEGIN("lf.combat.readied", 0, 0);
	cast = lf_session_get_spell_cast(lf_combat_feel_get_session(feel));
	lf_script_return_boolean(return_value, cast != NULL && lf_spell_cast_get_readied_element(cast, NULL));
	return TRUE;
}

/* =========================================================================
 * The wallet, the healing supply, repair kits
 * ========================================================================= */

/* lf.combat.wallet_capacity() -> the purse's gold, -1 without the wallet */
static gboolean
host_combat_wallet_capacity(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	FEEL_BEGIN("lf.combat.wallet_capacity", 0, 0);
	lf_script_return_int(return_value, lf_combat_feel_get_wallet_capacity(feel));
	return TRUE;
}

/* lf.combat.wallet_room() -> the gold the purse still takes, -1 without */
static gboolean
host_combat_wallet_room(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	FEEL_BEGIN("lf.combat.wallet_room", 0, 0);
	lf_script_return_int(return_value, lf_combat_feel_get_wallet_room(feel));
	return TRUE;
}

/* lf.combat.quick_heal() -> "drink" or "bandage", nil when refused */
static gboolean
host_combat_quick_heal(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;

	FEEL_BEGIN("lf.combat.quick_heal", 0, 0);
	lf_script_return_string(return_value, lf_combat_feel_quick_heal(feel, &refused));
	return TRUE;
}

/* lf.combat.cooldown() -> seconds before the next bandage or potion */
static gboolean
host_combat_cooldown(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	FEEL_BEGIN("lf.combat.cooldown", 0, 0);
	lf_script_return_double(return_value, lf_combat_feel_get_cooldown(feel, NULL));
	return TRUE;
}

/* lf.combat.repair() -> condition one carried repair kit restores to the
 * most worn equipped piece, 0 when refused */
static gboolean
host_combat_repair(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfItemCollection *items;
	LfPlayer *player;
	gint restored;
	guint i;

	FEEL_BEGIN("lf.combat.repair", 0, 0);
	player = lf_session_get_player(lf_combat_feel_get_session(feel));
	items = player != NULL ? lf_entity_get_items(LF_ENTITY(player)) : NULL;
	restored = 0;
	for (i = 0; items != NULL && i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_combat_feel_supply_kind(feel, item) == LF_SUPPLY_KIND_REPAIR_KIT) {
			restored = lf_combat_feel_repair(feel, item, NULL, &refused);
			break;
		}
	}
	lf_script_return_int(return_value, restored);
	return TRUE;
}

/* lf.combat.give_supply(kind, count) -> true: "bandage" or "repair-kit"
 * stacks into the player's inventory (scripts, tests, quest rewards) */
static gboolean
host_combat_give_supply(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfItem) item = NULL;
	const gchar *nick;
	LfPlayer *player;
	gdouble count;
	gint kind;

	FEEL_BEGIN("lf.combat.give_supply", 2, 2);
	nick = lf_script_require_string("lf.combat.give_supply", args, 0, error);
	if (nick == NULL || !lf_script_require_number("lf.combat.give_supply", args, 1, &count, error))
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_SUPPLY_KIND, nick, &kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.combat.give_supply: unknown supply \"%s\"", nick);
		return FALSE;
	}
	player = lf_session_get_player(lf_combat_feel_get_session(feel));
	item = lf_combat_feel_create_supply(feel, (LfSupplyKind)kind, (gint)count);
	if (item != NULL && player != NULL) {
		lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), item);
		lf_player_actions_notify_inventory(lf_combat_feel_get_session(feel), "script", item);
	}
	lf_script_return_boolean(return_value, item != NULL && player != NULL);
	return TRUE;
}

/* lf.combat.ready_spell(spell) -> true: a spellbook spell (name or "#N")
 * becomes the ready spell without being cast (what the readied hands
 * show; the cast follows the attack key) */
static gboolean
host_combat_ready_spell(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfEffectBundleSettings *spell;
	const gchar *name;
	LfSession *session;
	LfPlayer *player;

	FEEL_BEGIN("lf.combat.ready_spell", 1, 1);
	name = lf_script_require_string("lf.combat.ready_spell", args, 0, error);
	if (name == NULL)
		return FALSE;
	session = lf_combat_feel_get_session(feel);
	player = lf_session_get_player(session);
	spell = lf_player_actions_find_spell(session, name);
	if (spell == NULL || player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.combat.ready_spell: no spell \"%s\"", name);
		return FALSE;
	}
	lf_script_return_boolean(return_value,
	                         lf_effect_manager_set_ready_spell(lf_entity_get_effects(LF_ENTITY(player)), spell,
	                                                           FALSE, &refused));
	return TRUE;
}

/* lf.combat.give_weapon(template) -> uid: a weapon of a FALL.EXE weapon
 * template (113 dagger .. 131 arrow) into the inventory (scripts, tests) */
static gboolean
host_combat_give_weapon(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfItem) weapon = NULL;
	g_autofree gchar *uid = NULL;
	LfSession *session;
	LfPlayer *player;
	gdouble template_index;

	FEEL_BEGIN("lf.combat.give_weapon", 1, 1);
	if (!lf_script_require_number("lf.combat.give_weapon", args, 0, &template_index, error))
		return FALSE;
	session = lf_combat_feel_get_session(feel);
	player = lf_session_get_player(session);
	if (player == NULL || lf_session_get_item_templates(session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.combat.give_weapon: no player or templates");
		return FALSE;
	}
	weapon = lf_item_builder_create_weapon(lf_session_get_item_templates(session), (gint)template_index, 0,
	                                       lf_entity_get_gender(LF_ENTITY(player)),
	                                       lf_session_get_random(session), error);
	if (weapon == NULL)
		return FALSE;
	uid = g_strdup_printf("%" G_GUINT64_FORMAT, lf_item_get_uid(weapon));
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), weapon);
	lf_player_actions_notify_inventory(session, "script", weapon);
	lf_script_return_string(return_value, uid);
	return TRUE;
}

const LfHostFunction lf_script_api_combat_functions[] = {
	{ "lf_combat_death_mode", host_combat_death_mode },
	{ "lf_combat_respawn", host_combat_respawn },
	{ "lf_combat_respawn_kind", host_combat_respawn_kind },
	{ "lf_combat_respawn_map", host_combat_respawn_map },
	{ "lf_combat_debuff", host_combat_debuff },
	{ "lf_combat_gold_loss", host_combat_gold_loss },
	{ "lf_combat_fletch", host_combat_fletch },
	{ "lf_combat_stuck_arrows", host_combat_stuck_arrows },
	{ "lf_combat_stick_arrow", host_combat_stick_arrow },
	{ "lf_combat_hit", host_combat_hit },
	{ "lf_combat_spray", host_combat_spray },
	{ "lf_combat_sprays", host_combat_sprays },
	{ "lf_combat_off_hand", host_combat_off_hand },
	{ "lf_combat_readied", host_combat_readied },
	{ "lf_combat_wallet_capacity", host_combat_wallet_capacity },
	{ "lf_combat_wallet_room", host_combat_wallet_room },
	{ "lf_combat_quick_heal", host_combat_quick_heal },
	{ "lf_combat_cooldown", host_combat_cooldown },
	{ "lf_combat_repair", host_combat_repair },
	{ "lf_combat_give_supply", host_combat_give_supply },
	{ "lf_combat_ready_spell", host_combat_ready_spell },
	{ "lf_combat_give_weapon", host_combat_give_weapon },
	{ NULL, NULL }
};

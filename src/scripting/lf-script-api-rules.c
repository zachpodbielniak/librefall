/*
 * lf-script-api-rules.c - lf.rules.*: what the rule mods need (M11, U11.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.rules and the flat names lf_rules_*: the built-in rule mods of
 * data/mods (Roleplay & Realism, Unleveled Loot, the physical combat
 * overhaul, DFO's balance rules) are small Lua scripts on the formula
 * hooks, and these are the few things those scripts ask the engine
 * that no other area answers:
 *
 *   range(min, max) -> int           a draw in [min, max) from the
 *                                    session's random (seeded), else the
 *                                    module's own (lf.rules.seed)
 *   seed(n) -> true                  reseeds the module's own random
 *   place() -> "none", "exterior", "dungeon", "interior" or "shop"
 *   dungeon_type() -> int            DFU DungeonTypes index, -1 outside
 *   region() -> int                  the region index, -1 in the wilds
 *   shop_quality() -> int            the shop's quality (1 .. 20), -1
 *   carried() -> number              the player's carried weight, kg
 *   max_carry() -> int               lf_formulas_max_encumbrance()
 *   permanent(attribute) -> int      the permanent attribute
 *   stat_mod(attribute, delta) -> true   a direct modifier until the
 *                                    next magic round (DFU MergeDirectStatMods)
 *   fatigue(), max_fatigue() -> int  the player's fatigue (raw units)
 *   spend_fatigue(amount) -> int     fatigue taken off, never below 0
 *   heal(amount) -> int              health given back to the player
 *   consume(uid [, count]) -> bool   one (or count) off a carried stack
 *   message(text) -> true            the mid-screen message
 *   items() -> "id,id,..."           the custom templates
 *   template(id) -> int              a custom template's index, -1
 *   give(what [, material]) -> uid   a new item into the player's pack
 *   loot_add(what [, material [, condition]]) -> uid   a new item into
 *                                    the container of the running
 *                                    loot-generated handler
 *   loot_gold([gold]) -> int         that container's gold (set it)
 *   id([field]) -> "load id"         the load id (a decimal string) of
 *                                    the running handler's entity: its
 *                                    object field ("attacker", "target")
 *                                    or, without one, its subject
 *   mobile_level(mobile_id) -> int   a monster's base level, -1
 *   scale_health(id, factor) -> int  an enemy's new maximum health
 *
 * "what" is a custom template's id ("ring-shirt") or a template index;
 * "material" a DFU weapon material index (0 Iron .. 9 Daedric) for
 * weapons, the encoded armour material for armour (0 leather, 256
 * chain, 512 + metal plate), a custom piece's own cover by default.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "scripting/lf-script-api-m6-private.h"
#include "economy/lf-economy-private.h"
#include "items/lf-items-private.h"

#include <math.h>
#include <string.h>

/* DFU ArmorMaterialTypes */
#define ARMOR_CHAIN (0x0100)
#define ARMOR_PLATE (0x0200)

/* the module's own random, for scripts run without a session */
static LfRandom *rules_random = NULL;

/* =========================================================================
 * Helpers
 * ========================================================================= */

static LfRandom *
random_for(gpointer user_data)
{
	LfSession *session;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.rules", NULL);
	if (session != NULL && lf_session_get_random(session) != NULL)
		return lf_session_get_random(session);
	if (rules_random == NULL)
		rules_random = lf_random_new(1);
	return rules_random;
}

/* the player entity of the session, LF_ERROR_UNSUPPORTED without one */
static LfEntity *
require_player(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfPlayer *player;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: there is no player yet", name);
		return NULL;
	}
	return LF_ENTITY(player);
}

/* an attribute nick argument */
static gboolean
require_attribute(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	LfAttribute   *out,
	GError       **error
){
	const gchar *nick;
	gint value;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_ATTRIBUTE, nick, &value) || value < 0 ||
	    value >= LF_ATTRIBUTE_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: unknown attribute \"%s\"", name, nick);
		return FALSE;
	}
	*out = (LfAttribute)value;
	return TRUE;
}

/* an integer argument */
static gboolean
require_int(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	gint64        *out,
	GError       **error
){
	if (!lf_script_value_get_int64(&args[index], out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument %u must be a number", name, index + 1);
		return FALSE;
	}
	return TRUE;
}

/*
 * make_item:
 * A new item of "what" (args[index]: a custom id or a template index) in
 * "material" (args[index + 1], optional): weapons and armour through the
 * item builder, anything else plain.
 */
static LfItem *
make_item(
	LfSession     *session,
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfItemTemplateTable *templates;
	const gchar *id;
	const gchar *cover;
	LfItemGroup group;
	gint64 number;
	gint template_index;
	gint group_index;
	gint material;
	LfMobileGender gender;

	templates = lf_session_get_item_templates(session);
	if (templates == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no item templates", name);
		return NULL;
	}
	cover = "";
	id = lf_script_value_get_string(&args[index]);
	if (id != NULL) {
		template_index = lf_item_template_table_find_custom(templates, id, &cover);
	} else if (lf_script_value_get_int64(&args[index], &number)) {
		template_index = (gint)CLAMP(number, -1, G_MAXINT);
	} else {
		template_index = -1;
	}
	group_index = -1;
	group = template_index >= 0 ? lf_item_template_table_get_group(templates, template_index, &group_index)
	                            : LF_ITEM_GROUP_NONE;
	if (group == LF_ITEM_GROUP_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no item template %s", name,
		            id != NULL ? id : "of that index");
		return NULL;
	}

	/* the material: the argument, else the piece's own cover */
	material = g_strcmp0(cover, "chain") == 0 ? ARMOR_CHAIN : 0;
	if (n_args > index + 1 && G_IS_VALUE(&args[index + 1]) &&
	    lf_script_value_get_int64(&args[index + 1], &number))
		material = (gint)CLAMP(number, 0, ARMOR_PLATE + 9);
	gender = lf_session_get_player(session) != NULL &&
	         lf_entity_get_gender(LF_ENTITY(lf_session_get_player(session))) == LF_MOBILE_GENDER_FEMALE
	         ? LF_MOBILE_GENDER_FEMALE : LF_MOBILE_GENDER_MALE;
	if (group == LF_ITEM_GROUP_WEAPONS)
		return lf_item_builder_create_weapon(templates, template_index, MIN(material, 9), gender,
		                                     lf_session_get_random(session), error);
	if (group == LF_ITEM_GROUP_ARMOR)
		return lf_item_builder_create_armor(templates, template_index, material, gender,
		                                    lf_session_get_random(session), error);
	/* anything else by its group index (a custom template shares its
	 * base's, so only classic templates get here) */
	if (lf_item_template_table_is_custom(templates, template_index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: a custom template that is not a weapon or armour",
		            name);
		return NULL;
	}
	return lf_item_new(templates, group, group_index, error);
}

/* the container of the running loot-generated handler */
static LfContainer *
require_loot(
	const gchar  *name,
	GError      **error
){
	LfHookEvent *event;
	GObject *subject;

	event = lf_script_require_current_event(name, error);
	if (event == NULL)
		return NULL;
	subject = lf_hook_event_get_subject(event);
	if (lf_hook_event_get_point(event) != LF_HOOK_LOOT_GENERATED || !LF_IS_CONTAINER(subject)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "%s: only inside a loot-generated handler", name);
		return NULL;
	}
	return LF_CONTAINER(subject);
}

/* =========================================================================
 * Draws and places
 * ========================================================================= */

/* lf.rules.range(min, max) -> an integer in [min, max) */
static gboolean
host_rules_range(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	gint64 low;
	gint64 high;

	(void)scripting;
	if (!lf_script_check_arity("lf.rules.range", n_args, 2, 2, error) ||
	    !require_int("lf.rules.range", args, 0, &low, error) ||
	    !require_int("lf.rules.range", args, 1, &high, error))
		return FALSE;
	low = CLAMP(low, G_MININT / 2, G_MAXINT / 2);
	high = CLAMP(high, G_MININT / 2, G_MAXINT / 2);
	/* Unity's Range: an empty range answers its minimum */
	if (high <= low) {
		lf_script_return_int(return_value, low);
		return TRUE;
	}
	lf_script_return_int(return_value, lf_random_range(random_for(user_data), (gint)low, (gint)high));
	return TRUE;
}

/* lf.rules.seed(n) -> true: the module's own random, for sessionless runs */
static gboolean
host_rules_seed(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	gint64 seed;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.rules.seed", n_args, 1, 1, error) ||
	    !require_int("lf.rules.seed", args, 0, &seed, error))
		return FALSE;
	g_clear_object(&rules_random);
	rules_random = lf_random_new((guint32)(seed & 0xffffffff));
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* the open shop the player stands in, NULL elsewhere */
static LfShop *
current_shop(LfSession *session)
{
	gint key;

	if (lf_session_get_economy(session) == NULL)
		return NULL;
	key = lf_economy_current_building_key(session);
	if (key == LF_BUILDING_KEY_NONE)
		return NULL;
	return lf_economy_get_shop(lf_session_get_economy(session), key);
}

/* lf.rules.place() -> none, exterior, dungeon, interior or shop */
static gboolean
host_rules_place(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfWorld *world;
	LfSpace space;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.rules.place", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.rules.place", error);
	if (session == NULL)
		return FALSE;
	world = lf_session_get_world(session);
	space = world != NULL ? lf_world_get_space(world) : LF_SPACE_NONE;
	if (space == LF_SPACE_INTERIOR && current_shop(session) != NULL) {
		lf_script_return_string(return_value, "shop");
		return TRUE;
	}
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_SPACE, (gint)space));
	return TRUE;
}

/* lf.rules.dungeon_type() -> the dungeon's DFU DungeonTypes index, -1 */
static gboolean
host_rules_dungeon_type(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfWorld *world;
	LfLocation *location;
	gint type;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.rules.dungeon_type", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.rules.dungeon_type", error);
	if (session == NULL)
		return FALSE;
	world = lf_session_get_world(session);
	type = -1;
	if (world != NULL && lf_world_get_space(world) == LF_SPACE_DUNGEON) {
		location = lf_world_get_location(world);
		if (location != NULL)
			type = (gint)lf_location_get_summary(location)->dungeon_type;
	}
	lf_script_return_int(return_value, type);
	return TRUE;
}

/* lf.rules.region() -> the region index, -1 away from locations */
static gboolean
host_rules_region(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.rules.region", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.rules.region", error);
	if (session == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_script_m6_player_region(session));
	return TRUE;
}

/* lf.rules.shop_quality() -> the shop's quality 1 .. 20, -1 outside shops */
static gboolean
host_rules_shop_quality(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfShop *shop;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.rules.shop_quality", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.rules.shop_quality", error);
	if (session == NULL)
		return FALSE;
	shop = current_shop(session);
	lf_script_return_int(return_value, shop != NULL ? lf_shop_get_quality(shop) : -1);
	return TRUE;
}

/* =========================================================================
 * The player's body
 * ========================================================================= */

/* lf.rules.carried() -> the weight the player carries, kg */
static gboolean
host_rules_carried(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.rules.carried", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.rules.carried", error);
	if (player == NULL)
		return FALSE;
	lf_script_return_double(return_value, lf_item_collection_get_weight(lf_entity_get_items(player)));
	return TRUE;
}

/* lf.rules.max_carry() -> the weight carried without being slowed */
static gboolean
host_rules_max_carry(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.rules.max_carry", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.rules.max_carry", error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_formulas_max_encumbrance(lf_entity_get_attribute(player, LF_ATTRIBUTE_STRENGTH)));
	return TRUE;
}

/* lf.rules.permanent(attribute) -> the permanent value */
static gboolean
host_rules_permanent(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	LfAttribute attribute;

	(void)scripting;
	if (!lf_script_check_arity("lf.rules.permanent", n_args, 1, 1, error) ||
	    !require_attribute("lf.rules.permanent", args, 0, &attribute, error))
		return FALSE;
	player = require_player(user_data, "lf.rules.permanent", error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_entity_get_permanent_attribute(player, attribute));
	return TRUE;
}

/* lf.rules.stat_mod(attribute, delta) -> true: until the next magic round */
static gboolean
host_rules_stat_mod(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	gint mods[LF_ATTRIBUTE_COUNT];
	LfEntity *player;
	LfAttribute attribute;
	gint64 delta;

	(void)scripting;
	if (!lf_script_check_arity("lf.rules.stat_mod", n_args, 2, 2, error) ||
	    !require_attribute("lf.rules.stat_mod", args, 0, &attribute, error) ||
	    !require_int("lf.rules.stat_mod", args, 1, &delta, error))
		return FALSE;
	player = require_player(user_data, "lf.rules.stat_mod", error);
	if (player == NULL)
		return FALSE;
	if (lf_entity_get_effects(player) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.rules.stat_mod: the player has no effects");
		return FALSE;
	}
	memset(mods, 0, sizeof(mods));
	mods[attribute] = (gint)CLAMP(delta, -100, 100);
	lf_effect_manager_merge_direct_stat_mods(lf_entity_get_effects(player), mods);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.rules.fatigue() -> the player's fatigue */
static gboolean
host_rules_fatigue(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.rules.fatigue", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.rules.fatigue", error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_entity_get_fatigue(player));
	return TRUE;
}

/* lf.rules.max_fatigue() -> the player's maximum fatigue */
static gboolean
host_rules_max_fatigue(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.rules.max_fatigue", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.rules.max_fatigue", error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_entity_get_max_fatigue(player));
	return TRUE;
}

/* lf.rules.spend_fatigue(amount) -> the fatigue taken off */
static gboolean
host_rules_spend_fatigue(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	gint64 amount;
	gint fatigue;
	gint spent;

	(void)scripting;
	if (!lf_script_check_arity("lf.rules.spend_fatigue", n_args, 1, 1, error) ||
	    !require_int("lf.rules.spend_fatigue", args, 0, &amount, error))
		return FALSE;
	player = require_player(user_data, "lf.rules.spend_fatigue", error);
	if (player == NULL)
		return FALSE;
	fatigue = lf_entity_get_fatigue(player);
	spent = (gint)CLAMP(amount, 0, (gint64)fatigue);
	lf_entity_set_fatigue(player, fatigue - spent);
	lf_script_return_int(return_value, spent);
	return TRUE;
}

/* lf.rules.heal(amount) -> the health given back */
static gboolean
host_rules_heal(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	gint64 amount;
	gint health;
	gint healed;

	(void)scripting;
	if (!lf_script_check_arity("lf.rules.heal", n_args, 1, 1, error) ||
	    !require_int("lf.rules.heal", args, 0, &amount, error))
		return FALSE;
	player = require_player(user_data, "lf.rules.heal", error);
	if (player == NULL)
		return FALSE;
	if (lf_entity_is_dead(player)) {
		lf_script_return_int(return_value, 0);
		return TRUE;
	}
	health = lf_entity_get_health(player);
	healed = (gint)CLAMP(amount, 0, (gint64)MAX(0, lf_entity_get_max_health(player) - health));
	lf_entity_set_health(player, health + healed);
	lf_script_return_int(return_value, healed);
	return TRUE;
}

/* lf.rules.consume(uid [, count]) -> true when the stack had them */
static gboolean
host_rules_consume(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	LfItemCollection *items;
	LfItem *item;
	guint64 uid;
	gint64 count;
	gint stack;

	(void)scripting;
	if (!lf_script_check_arity("lf.rules.consume", n_args, 1, 2, error) ||
	    !lf_script_require_load_id("lf.rules.consume", args, 0, &uid, error))
		return FALSE;
	count = 1;
	if (n_args > 1 && !require_int("lf.rules.consume", args, 1, &count, error))
		return FALSE;
	player = require_player(user_data, "lf.rules.consume", error);
	if (player == NULL)
		return FALSE;
	items = lf_entity_get_items(player);
	item = lf_item_collection_find(items, uid);
	if (item == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.rules.consume: the player carries no item %" G_GUINT64_FORMAT, uid);
		return FALSE;
	}
	stack = MAX(1, lf_item_get_stack_count(item));
	if (count < 1 || count > stack) {
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	if (count < stack)
		lf_item_set_stack_count(item, stack - (gint)count);
	else
		lf_item_collection_remove(items, item);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.rules.message(text) -> true: the mid-screen message */
static gboolean
host_rules_message(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	const gchar *text;

	(void)scripting;
	if (!lf_script_check_arity("lf.rules.message", n_args, 1, 1, error))
		return FALSE;
	text = lf_script_require_string("lf.rules.message", args, 0, error);
	if (text == NULL)
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.rules.message", error);
	if (session == NULL)
		return FALSE;
	lf_session_post_message(session, text);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* =========================================================================
 * Items
 * ========================================================================= */

/* lf.rules.items() -> the custom templates' ids, comma separated */
static gboolean
host_rules_items(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) ids = NULL;
	g_autofree gchar *text = NULL;
	LfSession *session;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.rules.items", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.rules.items", error);
	if (session == NULL)
		return FALSE;
	if (lf_session_get_item_templates(session) == NULL) {
		lf_script_return_string(return_value, "");
		return TRUE;
	}
	ids = lf_item_template_table_list_custom(lf_session_get_item_templates(session));
	text = g_strjoinv(",", ids);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.rules.template(id) -> a custom template's index, -1 */
static gboolean
host_rules_template(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.rules.template", n_args, 1, 1, error))
		return FALSE;
	id = lf_script_require_string("lf.rules.template", args, 0, error);
	if (id == NULL)
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.rules.template", error);
	if (session == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_session_get_item_templates(session) != NULL
	                     ? lf_item_template_table_find_custom(lf_session_get_item_templates(session), id, NULL)
	                     : -1);
	return TRUE;
}

/* lf.rules.give(what [, material]) -> the new item's uid */
static gboolean
host_rules_give(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfItem) item = NULL;
	LfSession *session;
	LfEntity *player;

	(void)scripting;
	if (!lf_script_check_arity("lf.rules.give", n_args, 1, 2, error))
		return FALSE;
	player = require_player(user_data, "lf.rules.give", error);
	if (player == NULL)
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.rules.give", error);
	item = make_item(session, "lf.rules.give", n_args, args, 0, error);
	if (item == NULL)
		return FALSE;
	lf_item_collection_add(lf_entity_get_items(player), item);
	lf_player_actions_notify_inventory(session, "take", item);
	lf_script_return_load_id(return_value, lf_item_get_uid(item));
	return TRUE;
}

/* lf.rules.loot_add(what [, material [, condition]]) -> uid */
static gboolean
host_rules_loot_add(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfItem) item = NULL;
	LfSession *session;
	LfContainer *container;
	gdouble condition;

	(void)scripting;
	if (!lf_script_check_arity("lf.rules.loot_add", n_args, 1, 3, error))
		return FALSE;
	container = require_loot("lf.rules.loot_add", error);
	if (container == NULL)
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.rules.loot_add", error);
	if (session == NULL)
		return FALSE;
	item = make_item(session, "lf.rules.loot_add", n_args, args, 0, error);
	if (item == NULL)
		return FALSE;
	/* a found piece is worn: a fraction of its maximum condition */
	if (n_args > 2 && lf_script_require_number("lf.rules.loot_add", args, 2, &condition, NULL) &&
	    condition > 0.0 && condition < 1.0)
		lf_item_set_condition(item, MAX(1, (gint)((gdouble)lf_item_get_max_condition(item) * condition)));
	lf_item_collection_add(lf_container_get_items(container), item);
	lf_script_return_load_id(return_value, lf_item_get_uid(item));
	return TRUE;
}

/* lf.rules.loot_gold([gold]) -> the container's gold (after setting it) */
static gboolean
host_rules_loot_gold(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfContainer *container;
	LfItemCollection *items;
	LfSession *session;
	gint64 gold;
	guint i;

	(void)scripting;
	if (!lf_script_check_arity("lf.rules.loot_gold", n_args, 0, 1, error))
		return FALSE;
	container = require_loot("lf.rules.loot_gold", error);
	if (container == NULL)
		return FALSE;
	items = lf_container_get_items(container);
	if (n_args == 0) {
		lf_script_return_int(return_value, lf_item_collection_count_gold(items));
		return TRUE;
	}
	if (!require_int("lf.rules.loot_gold", args, 0, &gold, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.rules.loot_gold", error);
	if (session == NULL || lf_session_get_item_templates(session) == NULL) {
		if (session != NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.rules.loot_gold: no item templates");
		return FALSE;
	}
	/* every gold stack goes; one stack of the new amount comes */
	for (i = lf_item_collection_get_count(items); i > 0; i--) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i - 1);
		if (lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY &&
		    lf_item_get_template_index(item) == LF_ITEM_TEMPLATE_GOLD)
			lf_item_collection_remove(items, item);
	}
	gold = CLAMP(gold, 0, (gint64)G_MAXINT / 2);
	if (gold > 0) {
		g_autoptr(LfItem) coins = NULL;

		coins = lf_item_new_gold(lf_session_get_item_templates(session), (gint)gold);
		if (coins != NULL)
			lf_item_collection_add(items, coins);
	}
	lf_script_return_int(return_value, lf_item_collection_count_gold(items));
	return TRUE;
}

/* =========================================================================
 * Foes
 * ========================================================================= */

/* lf.rules.id([field]) -> the load id of the running handler's entity */
static gboolean
host_rules_id(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHookEvent *event;
	const gchar *key;
	GObject *object;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.rules.id", n_args, 0, 1, error))
		return FALSE;
	event = lf_script_require_current_event("lf.rules.id", error);
	if (event == NULL)
		return FALSE;
	key = n_args > 0 ? lf_script_value_get_string(&args[0]) : NULL;
	if (key != NULL) {
		object = lf_hook_event_get_object(event, key);
	} else {
		object = lf_hook_event_get_subject(event);
	}
	/* entities only; anything else is nil */
	if (object != NULL && LF_IS_ENTITY(object))
		lf_script_return_load_id(return_value, lf_entity_get_load_id(LF_ENTITY(object)));
	return TRUE;
}

/* lf.rules.mobile_level(mobile_id) -> a monster's base level, -1 */
static gboolean
host_rules_mobile_level(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const LfMobileEnemy *definition;
	LfSession *session;
	gint64 mobile;

	(void)scripting;
	if (!lf_script_check_arity("lf.rules.mobile_level", n_args, 1, 1, error) ||
	    !require_int("lf.rules.mobile_level", args, 0, &mobile, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.rules.mobile_level", error);
	if (session == NULL)
		return FALSE;
	definition = lf_session_get_enemies(session) != NULL && mobile >= 0 && mobile < G_MAXINT
	             ? lf_enemy_catalog_lookup(lf_session_get_enemies(session), (gint)mobile) : NULL;
	lf_script_return_int(return_value, definition != NULL ? definition->level : -1);
	return TRUE;
}

/* lf.rules.scale_health(id, factor) -> the enemy's new maximum health */
static gboolean
host_rules_scale_health(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfEntity *entity;
	guint64 load_id;
	gdouble factor;
	gint health;
	gint max_health;
	gint scaled;

	(void)scripting;
	if (!lf_script_check_arity("lf.rules.scale_health", n_args, 2, 2, error) ||
	    !lf_script_require_load_id("lf.rules.scale_health", args, 0, &load_id, error) ||
	    !lf_script_require_number("lf.rules.scale_health", args, 1, &factor, error))
		return FALSE;
	if (!isfinite(factor) || factor <= 0.0 || factor > 100.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.rules.scale_health: factor must be in (0, 100]");
		return FALSE;
	}
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.rules.scale_health", error);
	if (session == NULL)
		return FALSE;
	entity = lf_session_get_entities(session) != NULL
	         ? lf_entity_manager_find(lf_session_get_entities(session), load_id) : NULL;
	if (entity == NULL || !LF_IS_ENEMY(entity)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.rules.scale_health: no enemy %" G_GUINT64_FORMAT " in the active space", load_id);
		return FALSE;
	}
	/* the health keeps its share of the maximum */
	health = lf_entity_get_health(entity);
	max_health = MAX(1, lf_entity_get_max_health(entity));
	scaled = (gint)CLAMP((gdouble)max_health * factor + 0.5, 1.0, (gdouble)(G_MAXINT / 4));
	lf_entity_set_max_health(entity, scaled);
	lf_entity_set_health(entity, (gint)CLAMP((gdouble)health * (gdouble)scaled / (gdouble)max_health + 0.5,
	                                         1.0, (gdouble)scaled));
	lf_script_return_int(return_value, scaled);
	return TRUE;
}

const LfHostFunction lf_script_api_rules_functions[] = {
	{ "lf_rules_range", host_rules_range },
	{ "lf_rules_seed", host_rules_seed },
	{ "lf_rules_place", host_rules_place },
	{ "lf_rules_dungeon_type", host_rules_dungeon_type },
	{ "lf_rules_region", host_rules_region },
	{ "lf_rules_shop_quality", host_rules_shop_quality },
	{ "lf_rules_carried", host_rules_carried },
	{ "lf_rules_max_carry", host_rules_max_carry },
	{ "lf_rules_permanent", host_rules_permanent },
	{ "lf_rules_stat_mod", host_rules_stat_mod },
	{ "lf_rules_fatigue", host_rules_fatigue },
	{ "lf_rules_max_fatigue", host_rules_max_fatigue },
	{ "lf_rules_spend_fatigue", host_rules_spend_fatigue },
	{ "lf_rules_heal", host_rules_heal },
	{ "lf_rules_consume", host_rules_consume },
	{ "lf_rules_message", host_rules_message },
	{ "lf_rules_items", host_rules_items },
	{ "lf_rules_template", host_rules_template },
	{ "lf_rules_give", host_rules_give },
	{ "lf_rules_loot_add", host_rules_loot_add },
	{ "lf_rules_loot_gold", host_rules_loot_gold },
	{ "lf_rules_id", host_rules_id },
	{ "lf_rules_mobile_level", host_rules_mobile_level },
	{ "lf_rules_scale_health", host_rules_scale_health },
	{ NULL, NULL }
};

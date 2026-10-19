/*
 * lf-script-api-gear.c - lf.gear.* and the lf.items tier accessors (M11, U11.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.gear and the flat names lf_gear_*: the session's #LfGear (rolls,
 * the drought counter, the codex, materials and essence, the item
 * services), the pickup banner and the codex window.  The tier and affix
 * accessors of a single item (lf.items.tier, .item_level, .affixes, ...)
 * live here too and are listed in the items table
 * (lf-script-api-items.c, lf-script-api-gear-private.h).
 *
 * Items are named by uid (a decimal string or an integer): the player's
 * inventory first, then the containers of the active space.  Services
 * raise the refusal's message (LF_ERROR_NOT_ALLOWED) and fire
 * inventory-changed (reason "gear") when they change something.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "scripting/lf-script-api-gear-private.h"

/* =========================================================================
 * Helpers
 * ========================================================================= */

/* the session's gear state (LF_ERROR_UNSUPPORTED without one) */
static LfGear *
require_gear(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfGear *gear;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	gear = lf_gear_get_for_session(session);
	if (gear == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no gear state", name);
	return gear;
}

/* the session's player entity */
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
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no player", name);
		return NULL;
	}
	return LF_ENTITY(player);
}

/* the item of uid argument @index: the player's, else a container's of the space */
static LfItem *
require_item(
	gpointer       user_data,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfSession *session;
	LfLootSystem *loot;
	LfEntity *player;
	LfItem *item;
	guint64 uid;
	guint i;

	if (!lf_script_require_load_id(name, args, index, &uid, error))
		return NULL;
	player = require_player(user_data, name, error);
	if (player == NULL)
		return NULL;
	item = lf_item_collection_find(lf_entity_get_items(player), uid);
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, NULL);
	loot = session != NULL ? lf_session_get_loot(session) : NULL;
	for (i = 0; item == NULL && loot != NULL && i < lf_loot_system_get_count(loot); i++)
		item = lf_item_collection_find(lf_container_get_items(lf_loot_system_get_container(loot, i)), uid);
	if (item == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no item %" G_GUINT64_FORMAT
		            " with the player or in the space", name, uid);
	return item;
}

/* the player's live Luck (50 without a player) */
static gint
player_luck(LfSession *session)
{
	LfPlayer *player;

	player = lf_session_get_player(session);
	return player != NULL ? lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_LUCK) : 50;
}

/* an attribute or skill nick argument for an affix kind */
static gboolean
param_of(
	const gchar   *name,
	LfAffixKind    kind,
	const GValue  *args,
	guint          index,
	gint          *out,
	GError       **error
){
	const gchar *nick;
	GType type;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	type = kind == LF_AFFIX_KIND_SKILL ? LF_TYPE_SKILL
	       : kind == LF_AFFIX_KIND_RESISTANCE ? LF_TYPE_RESIST_ELEMENT : LF_TYPE_ATTRIBUTE;
	if (!lf_enum_from_nick(type, nick, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: unknown attribute, skill or resistance \"%s\"", name, nick);
		return FALSE;
	}
	return TRUE;
}

/* inventory-changed (reason "gear") for the player */
static void
changed(
	gpointer  user_data,
	LfEntity *player,
	LfItem   *item
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
	lf_hook_event_set_subject(event, G_OBJECT(player));
	lf_hook_event_set_int(event, "load-id", (gint64)lf_entity_get_load_id(player));
	lf_hook_event_set_string(event, "reason", "gear");
	if (item != NULL)
		lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
	lf_hook_bus_emit(LF_SCRIPT_API(user_data)->hooks, event);
}

/* the game's windows (LF_ERROR_UNSUPPORTED headless) */
static LfUiManager *
require_ui(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfGame *game;
	LfUiManager *ui;

	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return NULL;
	ui = lf_game_get_ui(game);
	if (ui == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: this game has no windows", name);
	return ui;
}

/* =========================================================================
 * The functions
 * ========================================================================= */

/* lf.items.tier(uid) -> the tier's nick ("none" .. "artifact") */
gboolean
lf_script_gear_items_tier(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.tier", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.items.tier", args, 0, error);
	if (item == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)lf_item_get_tier(item)));
	return TRUE;
}

/* lf.items.item_level(uid) -> the item level (0: never rolled) */
gboolean
lf_script_gear_items_item_level(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.item_level", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.items.item_level", args, 0, error);
	if (item == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_item_get_item_level(item));
	return TRUE;
}

/* lf.items.affixes(uid) -> one line per affix: "kind id param value source" (param: the attribute or skill nick, "-") */
gboolean
lf_script_gear_items_affixes(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;
	GString *text;
	guint i;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.affixes", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.items.affixes", args, 0, error);
	if (item == NULL)
		return FALSE;
	text = g_string_new(NULL);
	for (i = 0; i < lf_item_get_affix_count(item); i++) {
		LfAffixKind kind;
		const gchar *id;
		const gchar *source;
		const gchar *param_nick;
		gint param;
		gint value;

		lf_item_get_affix(item, i, &kind, &id, &param, &value, &source);
		param_nick = "-";
		if (kind == LF_AFFIX_KIND_ATTRIBUTE && param >= 0)
			param_nick = lf_enum_to_nick(LF_TYPE_ATTRIBUTE, param);
		else if (kind == LF_AFFIX_KIND_SKILL && param >= 0)
			param_nick = lf_enum_to_nick(LF_TYPE_SKILL, param);
		else if (kind == LF_AFFIX_KIND_RESISTANCE && param >= 0)
			param_nick = lf_enum_to_nick(LF_TYPE_RESIST_ELEMENT, param);
		g_string_append_printf(text, "%s%s %s %s %d %s", i > 0 ? "\n" : "",
		                       lf_enum_to_nick(LF_TYPE_AFFIX_KIND, (gint)kind), id, param_nick, value, source);
	}
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* lf.items.affix_total(uid, kind[, param]) -> the sum of the item's affixes of a kind (and attribute or skill nick) */
gboolean
lf_script_gear_items_affix_total(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;
	const gchar *kind_nick;
	gint kind;
	gint param;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.affix_total", n_args, 2, 3, error))
		return FALSE;
	item = require_item(user_data, "lf.items.affix_total", args, 0, error);
	kind_nick = item != NULL ? lf_script_require_string("lf.items.affix_total", args, 1, error) : NULL;
	if (kind_nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_AFFIX_KIND, kind_nick, &kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: unknown affix kind \"%s\"", "lf.items.affix_total", kind_nick);
		return FALSE;
	}
	param = -1;
	if (n_args > 2 && !param_of("lf.items.affix_total", (LfAffixKind)kind, args, 2, &param, error))
		return FALSE;
	lf_script_return_int(return_value, lf_item_get_affix_total(item, (LfAffixKind)kind, param));
	return TRUE;
}

/* lf.items.describe(uid) -> the tier's tooltip lines ("" for an untiered item) */
gboolean
lf_script_gear_items_describe(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfItem *item;
	LfGear *gear;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.describe", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.items.describe", args, 0, error);
	gear = item != NULL ? require_gear(user_data, "lf.items.describe", error) : NULL;
	if (gear == NULL)
		return FALSE;
	text = lf_gear_describe_item(gear, item);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.items.sockets(uid) -> the sockets, comma separated ("empty" or the gem's id), "" without sockets */
gboolean
lf_script_gear_items_sockets(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;
	GString *text;
	guint i;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.sockets", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.items.sockets", args, 0, error);
	if (item == NULL)
		return FALSE;
	text = g_string_new(NULL);
	for (i = 0; i < lf_item_get_socket_count(item); i++)
		g_string_append_printf(text, "%s%s", i > 0 ? "," : "",
		                       lf_item_get_socket(item, i) != NULL ? lf_item_get_socket(item, i) : "empty");
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* lf.items.legendary(uid) -> the legendary record's id, nil for none */
gboolean
lf_script_gear_items_legendary(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.legendary", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.items.legendary", args, 0, error);
	if (item == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_item_get_legendary(item));
	return TRUE;
}

/* lf.items.set(uid) -> the gear set's id, nil for none */
gboolean
lf_script_gear_items_set(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.set", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.items.set", args, 0, error);
	if (item == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_item_get_set_id(item));
	return TRUE;
}

/* lf.items.hone(uid) -> the hones of a weapon */
gboolean
lf_script_gear_items_hone(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.hone", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.items.hone", args, 0, error);
	if (item == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_item_get_hone(item));
	return TRUE;
}

/* lf.items.locked(uid[, locked]) -> the item lock (sets it when given) */
gboolean
lf_script_gear_items_locked(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.locked", n_args, 1, 2, error))
		return FALSE;
	item = require_item(user_data, "lf.items.locked", args, 0, error);
	if (item == NULL)
		return FALSE;
	if (n_args > 1)
		lf_item_set_locked(item, lf_script_value_is_truthy(&args[1]));
	lf_script_return_boolean(return_value, lf_item_is_locked(item));
	return TRUE;
}

/* lf.items.junk(uid[, marked]) -> the item is junk (sets the player's mark when given) */
gboolean
lf_script_gear_items_junk(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.junk", n_args, 1, 2, error))
		return FALSE;
	item = require_item(user_data, "lf.items.junk", args, 0, error);
	if (item == NULL)
		return FALSE;
	if (n_args > 1)
		lf_item_set_junk(item, lf_script_value_is_truthy(&args[1]));
	lf_script_return_boolean(return_value, lf_item_is_junk(item));
	return TRUE;
}

/* lf.items.cursed(uid) -> a curse holds the item */
gboolean
lf_script_gear_items_cursed(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.items.cursed", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.items.cursed", args, 0, error);
	if (item == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_item_is_cursed(item));
	return TRUE;
}

/* lf.items.tier_color(tier) -> "#rrggbb", World of Warcraft's colour of a tier nick */
gboolean
lf_script_gear_items_tier_color(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	const gchar *nick;
	LfItemTier tier;
	gfloat r;
	gfloat g;
	gfloat b;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.items.tier_color", n_args, 1, 1, error))
		return FALSE;
	nick = lf_script_require_string("lf.items.tier_color", args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_item_tier_from_nick(nick, &tier)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: unknown tier \"%s\"", "lf.items.tier_color", nick);
		return FALSE;
	}
	lf_item_tier_get_color(tier, &r, &g, &b);
	text = g_strdup_printf("#%02x%02x%02x", (guint)(r * 255.0f + 0.5f), (guint)(g * 255.0f + 0.5f),
	                       (guint)(b * 255.0f + 0.5f));
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.gear.enabled() -> loot.tiers */
static gboolean
host_gear_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGear *gear;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.gear.enabled", n_args, 0, 0, error))
		return FALSE;
	gear = require_gear(user_data, "lf.gear.enabled", error);
	if (gear == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_gear_is_enabled(gear));
	return TRUE;
}

/* lf.gear.roll(uid[, tier[, level]]) -> the tier an item took (a roll at the level, or the tier given), nil when it is not eligible */
static gboolean
host_gear_roll(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfItem *item;
	LfGear *gear;
	const gchar *nick;
	LfItemTier tier;
	gint64 level;
	gboolean ok;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.roll", n_args, 1, 3, error))
		return FALSE;
	item = require_item(user_data, "lf.gear.roll", args, 0, error);
	gear = item != NULL ? require_gear(user_data, "lf.gear.roll", error) : NULL;
	session = gear != NULL ? lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.gear.roll", error) : NULL;
	if (session == NULL)
		return FALSE;
	level = 1;
	if (n_args > 2 && !lf_script_value_get_int64(&args[2], &level)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument 3 must be a level", "lf.gear.roll");
		return FALSE;
	}
	nick = n_args > 1 ? lf_script_value_get_string(&args[1]) : NULL;
	if (nick != NULL && nick[0] != '\0') {
		if (!lf_item_tier_from_nick(nick, &tier) || tier < LF_ITEM_TIER_POOR || tier > LF_ITEM_TIER_LEGENDARY) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: \"%s\" is not a rollable tier", "lf.gear.roll", nick);
			return FALSE;
		}
		ok = lf_gear_apply_tier(gear, item, tier, (gint)CLAMP(level, 1, 100), lf_session_get_random(session));
	} else {
		ok = lf_gear_roll_item(gear, item, (gint)CLAMP(level, 1, 100), LF_GEAR_SOURCE_SCRIPT, NULL, player_luck(session),
		                       lf_session_get_random(session));
	}
	if (ok)
		lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)lf_item_get_tier(item)));
	return TRUE;
}

/* lf.gear.roll_tier(level[, source[, theme]]) -> a tier nick drawn from the session's stream (counts for the drought) */
static gboolean
host_gear_roll_tier(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfGear *gear;
	const gchar *theme;
	LfItemTier tier;
	gdouble level;
	gint source;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.roll_tier", n_args, 1, 3, error))
		return FALSE;
	gear = require_gear(user_data, "lf.gear.roll_tier", error);
	session = gear != NULL ? lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.gear.roll_tier", error) : NULL;
	if (session == NULL || !lf_script_require_number("lf.gear.roll_tier", args, 0, &level, error) ||
	    !lf_script_optional_nick("lf.gear.roll_tier", LF_TYPE_GEAR_SOURCE, args, n_args, 1, LF_GEAR_SOURCE_SCRIPT, &source, error))
		return FALSE;
	theme = n_args > 2 ? lf_script_value_get_string(&args[2]) : NULL;
	tier = lf_gear_roll_tier(gear, (gint)level, (LfGearSource)source, theme, player_luck(session),
	                         lf_session_get_random(session));
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier));
	return TRUE;
}

/* lf.gear.threshold(tier, level[, source[, theme]]) -> the per mille the next roll gives a tier and better */
static gboolean
host_gear_threshold(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfGear *gear;
	const gchar *nick;
	const gchar *theme;
	LfItemTier tier;
	gdouble level;
	gint source;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.threshold", n_args, 2, 4, error))
		return FALSE;
	gear = require_gear(user_data, "lf.gear.threshold", error);
	session = gear != NULL ? lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.gear.threshold", error) : NULL;
	nick = session != NULL ? lf_script_require_string("lf.gear.threshold", args, 0, error) : NULL;
	if (nick == NULL || !lf_script_require_number("lf.gear.threshold", args, 1, &level, error) ||
	    !lf_script_optional_nick("lf.gear.threshold", LF_TYPE_GEAR_SOURCE, args, n_args, 2, LF_GEAR_SOURCE_SCRIPT, &source, error))
		return FALSE;
	if (!lf_item_tier_from_nick(nick, &tier) || tier < LF_ITEM_TIER_UNCOMMON || tier > LF_ITEM_TIER_LEGENDARY) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: \"%s\" is not uncommon .. legendary", "lf.gear.threshold", nick);
		return FALSE;
	}
	theme = n_args > 3 ? lf_script_value_get_string(&args[3]) : NULL;
	lf_script_return_int(return_value, lf_gear_get_tier_threshold(gear, tier, (gint)level, (LfGearSource)source,
	                                                              theme, player_luck(session)));
	return TRUE;
}

/* lf.gear.drought([count]) -> the drought counter (sets it when given) */
static gboolean
host_gear_drought(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGear *gear;
	gint64 count;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.drought", n_args, 0, 1, error))
		return FALSE;
	gear = require_gear(user_data, "lf.gear.drought", error);
	if (gear == NULL)
		return FALSE;
	if (n_args > 0) {
		if (!lf_script_value_get_int64(&args[0], &count) || count < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: the count is a non-negative integer", "lf.gear.drought");
			return FALSE;
		}
		lf_gear_set_drought(gear, (guint)MIN(count, (gint64)G_MAXUINT));
	}
	lf_script_return_int(return_value, lf_gear_get_drought(gear));
	return TRUE;
}

/* lf.gear.drought_bonus() -> the per mille the drought adds to uncommon */
static gboolean
host_gear_drought_bonus(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGear *gear;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.gear.drought_bonus", n_args, 0, 0, error))
		return FALSE;
	gear = require_gear(user_data, "lf.gear.drought_bonus", error);
	if (gear == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_gear_get_drought_bonus(gear));
	return TRUE;
}

/* lf.gear.codex_seen(tier) -> pieces of a tier found */
static gboolean
host_gear_codex_seen(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGear *gear;
	const gchar *nick;
	LfItemTier tier;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.codex_seen", n_args, 1, 1, error))
		return FALSE;
	gear = require_gear(user_data, "lf.gear.codex_seen", error);
	nick = gear != NULL ? lf_script_require_string("lf.gear.codex_seen", args, 0, error) : NULL;
	if (nick == NULL)
		return FALSE;
	if (!lf_item_tier_from_nick(nick, &tier)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: unknown tier \"%s\"", "lf.gear.codex_seen", nick);
		return FALSE;
	}
	lf_script_return_int(return_value, lf_gear_codex_get_seen(gear, tier));
	return TRUE;
}

/* lf.gear.codex_legendaries() -> the legendaries found, comma separated */
static gboolean
host_gear_codex_legendaries(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) found = NULL;
	g_autofree gchar *text = NULL;
	LfGear *gear;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.gear.codex_legendaries", n_args, 0, 0, error))
		return FALSE;
	gear = require_gear(user_data, "lf.gear.codex_legendaries", error);
	if (gear == NULL)
		return FALSE;
	found = lf_gear_codex_get_legendaries(gear);
	text = g_strjoinv(",", found);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.gear.codex_record(uid) -> records a piece in the codex as found */
static gboolean
host_gear_codex_record(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;
	LfGear *gear;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.codex_record", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.gear.codex_record", args, 0, error);
	gear = item != NULL ? require_gear(user_data, "lf.gear.codex_record", error) : NULL;
	if (gear == NULL)
		return FALSE;
	lf_gear_codex_record(gear, item);
	lf_script_return_boolean(return_value, lf_item_get_tier(item) != LF_ITEM_TIER_NONE);
	return TRUE;
}

/* lf.gear.material(name) -> the count of a salvaged material */
static gboolean
host_gear_material(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGear *gear;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.material", n_args, 1, 1, error))
		return FALSE;
	gear = require_gear(user_data, "lf.gear.material", error);
	name = gear != NULL ? lf_script_require_string("lf.gear.material", args, 0, error) : NULL;
	if (name == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_gear_get_material(gear, name));
	return TRUE;
}

/* lf.gear.materials() -> "name=count" pairs, comma separated */
static gboolean
host_gear_materials(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) names = NULL;
	LfGear *gear;
	GString *text;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.gear.materials", n_args, 0, 0, error))
		return FALSE;
	gear = require_gear(user_data, "lf.gear.materials", error);
	if (gear == NULL)
		return FALSE;
	names = lf_gear_get_material_names(gear);
	text = g_string_new(NULL);
	for (i = 0; names[i] != NULL; i++)
		g_string_append_printf(text, "%s%s=%d", i > 0 ? "," : "", names[i], lf_gear_get_material(gear, names[i]));
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* lf.gear.essence() -> the magicka essence held */
static gboolean
host_gear_essence(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGear *gear;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.gear.essence", n_args, 0, 0, error))
		return FALSE;
	gear = require_gear(user_data, "lf.gear.essence", error);
	if (gear == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_gear_get_essence(gear));
	return TRUE;
}

/* lf.gear.available(service) -> the player's place offers a service ("hone", "scry", "lift-curse", "sell-junk", ...) */
static gboolean
host_gear_available(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGear *gear;
	const gchar *service;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.available", n_args, 1, 1, error))
		return FALSE;
	gear = require_gear(user_data, "lf.gear.available", error);
	service = gear != NULL ? lf_script_require_string("lf.gear.available", args, 0, error) : NULL;
	if (service == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_gear_service_available(gear, service));
	return TRUE;
}

/* lf.gear.hone_cost(uid) -> the gold of the next hone, -1 when it cannot be honed */
static gboolean
host_gear_hone_cost(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;
	LfGear *gear;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.hone_cost", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.gear.hone_cost", args, 0, error);
	gear = item != NULL ? require_gear(user_data, "lf.gear.hone_cost", error) : NULL;
	if (gear == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_gear_get_hone_cost(gear, item));
	return TRUE;
}

/* lf.gear.scry_cost(uid) -> the gold of scrying, -1 when known */
static gboolean
host_gear_scry_cost(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;
	LfGear *gear;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.scry_cost", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.gear.scry_cost", args, 0, error);
	gear = item != NULL ? require_gear(user_data, "lf.gear.scry_cost", error) : NULL;
	if (gear == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_gear_get_scry_cost(gear, item));
	return TRUE;
}

/* lf.gear.lift_cost(uid) -> the gold a temple asks for the curse, -1 when not cursed */
static gboolean
host_gear_lift_cost(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;
	LfGear *gear;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.lift_cost", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.gear.lift_cost", args, 0, error);
	gear = item != NULL ? require_gear(user_data, "lf.gear.lift_cost", error) : NULL;
	if (gear == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_gear_get_lift_curse_cost(gear, item));
	return TRUE;
}

/* lf.gear.hone(uid) -> true when honed (pays; raises on refusal) */
static gboolean
host_gear_hone(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	LfItem *item;
	LfGear *gear;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.hone", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.gear.hone", args, 0, error);
	gear = item != NULL ? require_gear(user_data, "lf.gear.hone", error) : NULL;
	player = gear != NULL ? require_player(user_data, "lf.gear.hone", error) : NULL;
	if (player == NULL || !lf_gear_hone(gear, player, item, error))
		return FALSE;
	changed(user_data, player, item);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.gear.scry(uid) -> true when scried (pays; raises on refusal) */
static gboolean
host_gear_scry(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	LfItem *item;
	LfGear *gear;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.scry", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.gear.scry", args, 0, error);
	gear = item != NULL ? require_gear(user_data, "lf.gear.scry", error) : NULL;
	player = gear != NULL ? require_player(user_data, "lf.gear.scry", error) : NULL;
	if (player == NULL || !lf_gear_scry(gear, player, item, error))
		return FALSE;
	changed(user_data, player, item);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.gear.lift_curse(uid) -> true when the curse is lifted (pays; raises on refusal) */
static gboolean
host_gear_lift_curse(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	LfItem *item;
	LfGear *gear;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.lift_curse", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.gear.lift_curse", args, 0, error);
	gear = item != NULL ? require_gear(user_data, "lf.gear.lift_curse", error) : NULL;
	player = gear != NULL ? require_player(user_data, "lf.gear.lift_curse", error) : NULL;
	if (player == NULL || !lf_gear_lift_curse(gear, player, item, error))
		return FALSE;
	changed(user_data, player, item);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.gear.reforge(uid) -> true when reforged (gold and scrap; raises on refusal) */
static gboolean
host_gear_reforge(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfEntity *player;
	LfItem *item;
	LfGear *gear;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.reforge", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.gear.reforge", args, 0, error);
	gear = item != NULL ? require_gear(user_data, "lf.gear.reforge", error) : NULL;
	player = gear != NULL ? require_player(user_data, "lf.gear.reforge", error) : NULL;
	session = player != NULL ? lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.gear.reforge", error) : NULL;
	if (session == NULL || !lf_gear_reforge(gear, player, item, lf_session_get_random(session), error))
		return FALSE;
	changed(user_data, player, item);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.gear.salvage(uid) -> the material count gained (the item is gone; raises on refusal) */
static gboolean
host_gear_salvage(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfItem) held = NULL;
	LfEntity *player;
	LfItem *item;
	LfGear *gear;
	gint gained;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.salvage", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.gear.salvage", args, 0, error);
	gear = item != NULL ? require_gear(user_data, "lf.gear.salvage", error) : NULL;
	player = gear != NULL ? require_player(user_data, "lf.gear.salvage", error) : NULL;
	if (player == NULL)
		return FALSE;
	held = (LfItem *)g_object_ref(item);
	gained = lf_gear_salvage(gear, player, item, error);
	if (gained < 0)
		return FALSE;
	changed(user_data, player, NULL);
	lf_script_return_int(return_value, gained);
	return TRUE;
}

/* lf.gear.disenchant(uid) -> the magicka essence gained (the item is gone; raises on refusal) */
static gboolean
host_gear_disenchant(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfItem) held = NULL;
	LfEntity *player;
	LfItem *item;
	LfGear *gear;
	gint gained;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.disenchant", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.gear.disenchant", args, 0, error);
	gear = item != NULL ? require_gear(user_data, "lf.gear.disenchant", error) : NULL;
	player = gear != NULL ? require_player(user_data, "lf.gear.disenchant", error) : NULL;
	if (player == NULL)
		return FALSE;
	held = (LfItem *)g_object_ref(item);
	gained = lf_gear_disenchant(gear, player, item, error);
	if (gained < 0)
		return FALSE;
	changed(user_data, player, NULL);
	lf_script_return_int(return_value, gained);
	return TRUE;
}

/* lf.gear.socket(uid, socket, gem_uid) -> true when the gem is set (sockets count from 0; raises on refusal) */
static gboolean
host_gear_socket(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	LfItem *item;
	LfItem *gem;
	LfGear *gear;
	gint64 socket;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.socket", n_args, 3, 3, error))
		return FALSE;
	item = require_item(user_data, "lf.gear.socket", args, 0, error);
	gem = item != NULL ? require_item(user_data, "lf.gear.socket", args, 2, error) : NULL;
	gear = gem != NULL ? require_gear(user_data, "lf.gear.socket", error) : NULL;
	player = gear != NULL ? require_player(user_data, "lf.gear.socket", error) : NULL;
	if (player == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[1], &socket) || socket < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument 2 must be a socket index", "lf.gear.socket");
		return FALSE;
	}
	if (!lf_gear_socket_gem(gear, player, item, (guint)MIN(socket, (gint64)G_MAXUINT), gem, error))
		return FALSE;
	changed(user_data, player, item);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.gear.junk() -> the junk filter: uids of what "sell all junk" sells, comma separated */
static gboolean
host_gear_junk(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) junk = NULL;
	LfEntity *player;
	LfGear *gear;
	GString *text;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.gear.junk", n_args, 0, 0, error))
		return FALSE;
	gear = require_gear(user_data, "lf.gear.junk", error);
	player = gear != NULL ? require_player(user_data, "lf.gear.junk", error) : NULL;
	if (player == NULL)
		return FALSE;
	junk = lf_gear_collect_junk(gear, player);
	text = g_string_new(NULL);
	for (i = 0; i < junk->len; i++)
		g_string_append_printf(text, "%s%" G_GUINT64_FORMAT, i > 0 ? "," : "",
		                       lf_item_get_uid(LF_ITEM(g_ptr_array_index(junk, i))));
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* lf.gear.legendary(id[, level]) -> the uid of a legendary's signature piece put into the player's inventory */
static gboolean
host_gear_legendary(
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
	LfGear *gear;
	const gchar *id;
	gint64 level;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.legendary", n_args, 1, 2, error))
		return FALSE;
	gear = require_gear(user_data, "lf.gear.legendary", error);
	player = gear != NULL ? require_player(user_data, "lf.gear.legendary", error) : NULL;
	session = player != NULL ? lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.gear.legendary", error) : NULL;
	id = session != NULL ? lf_script_require_string("lf.gear.legendary", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	level = 10;
	if (n_args > 1 && !lf_script_value_get_int64(&args[1], &level)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument 2 must be a level", "lf.gear.legendary");
		return FALSE;
	}
	if (lf_session_get_item_templates(session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no item templates", "lf.gear.legendary");
		return FALSE;
	}
	item = lf_gear_create_legendary(gear, lf_session_get_item_templates(session), id, (gint)CLAMP(level, 1, 100),
	                                error);
	if (item == NULL)
		return FALSE;
	lf_item_collection_add(lf_entity_get_items(player), item);
	changed(user_data, player, item);
	lf_script_return_load_id(return_value, lf_item_get_uid(item));
	return TRUE;
}

/* lf.gear.set_pieces(set) -> the pieces of a gear set the player wears */
static gboolean
host_gear_set_pieces(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *player;
	LfGear *gear;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.set_pieces", n_args, 1, 1, error))
		return FALSE;
	gear = require_gear(user_data, "lf.gear.set_pieces", error);
	player = gear != NULL ? require_player(user_data, "lf.gear.set_pieces", error) : NULL;
	id = player != NULL ? lf_script_require_string("lf.gear.set_pieces", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_gear_count_set_pieces(gear, player, id));
	return TRUE;
}

/* lf.gear.banner() -> the pickup banner's text while it shows, nil else (the game window) */
static gboolean
host_gear_banner(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.gear.banner", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.gear.banner", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_ui_gear_get_banner(ui));
	return TRUE;
}

/* lf.gear.show_banner(uid) -> shows the pickup banner of an item (the game window) */
static gboolean
host_gear_show_banner(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.show_banner", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.gear.show_banner", args, 0, error);
	ui = item != NULL ? require_ui(user_data, "lf.gear.show_banner", error) : NULL;
	if (ui == NULL)
		return FALSE;
	lf_ui_gear_show_banner(ui, item);
	lf_script_return_boolean(return_value, lf_ui_gear_get_banner(ui) != NULL);
	return TRUE;
}

/* lf.gear.codex_open() -> true when the loot codex window opened (loot.tiers) */
static gboolean
host_gear_codex_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.gear.codex_open", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.gear.codex_open", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_gear_open_codex(ui));
	return TRUE;
}

/* lf.gear.codex_line(row) -> the text of a row of the open codex, nil else */
static gboolean
host_gear_codex_line(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	gint64 row;

	(void)scripting;
	if (!lf_script_check_arity("lf.gear.codex_line", n_args, 1, 1, error))
		return FALSE;
	ui = require_ui(user_data, "lf.gear.codex_line", error);
	if (ui == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &row) || row < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument 1 must be a row", "lf.gear.codex_line");
		return FALSE;
	}
	lf_script_return_string(return_value, lf_ui_gear_get_codex_line(ui, (guint)MIN(row, (gint64)G_MAXUINT)));
	return TRUE;
}

const LfHostFunction lf_script_api_gear_functions[] = {
	{ "lf_gear_enabled", host_gear_enabled },
	{ "lf_gear_roll", host_gear_roll },
	{ "lf_gear_roll_tier", host_gear_roll_tier },
	{ "lf_gear_threshold", host_gear_threshold },
	{ "lf_gear_drought", host_gear_drought },
	{ "lf_gear_drought_bonus", host_gear_drought_bonus },
	{ "lf_gear_codex_seen", host_gear_codex_seen },
	{ "lf_gear_codex_legendaries", host_gear_codex_legendaries },
	{ "lf_gear_codex_record", host_gear_codex_record },
	{ "lf_gear_material", host_gear_material },
	{ "lf_gear_materials", host_gear_materials },
	{ "lf_gear_essence", host_gear_essence },
	{ "lf_gear_available", host_gear_available },
	{ "lf_gear_hone_cost", host_gear_hone_cost },
	{ "lf_gear_scry_cost", host_gear_scry_cost },
	{ "lf_gear_lift_cost", host_gear_lift_cost },
	{ "lf_gear_hone", host_gear_hone },
	{ "lf_gear_scry", host_gear_scry },
	{ "lf_gear_lift_curse", host_gear_lift_curse },
	{ "lf_gear_reforge", host_gear_reforge },
	{ "lf_gear_salvage", host_gear_salvage },
	{ "lf_gear_disenchant", host_gear_disenchant },
	{ "lf_gear_socket", host_gear_socket },
	{ "lf_gear_junk", host_gear_junk },
	{ "lf_gear_legendary", host_gear_legendary },
	{ "lf_gear_set_pieces", host_gear_set_pieces },
	{ "lf_gear_banner", host_gear_banner },
	{ "lf_gear_show_banner", host_gear_show_banner },
	{ "lf_gear_codex_open", host_gear_codex_open },
	{ "lf_gear_codex_line", host_gear_codex_line },
	{ NULL, NULL }
};

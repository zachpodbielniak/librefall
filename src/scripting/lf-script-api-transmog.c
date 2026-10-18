/*
 * lf-script-api-transmog.c - lf.transmog.* (M21, U21.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.transmog and the flat names lf_transmog_*: the session's
 * #LfTransmog (the appearance collection, the rules and cost of a
 * change, outfits) and the two windows.  Items are named by uid (a
 * decimal string or an integer) among the player's keeping; appearances
 * by their id ("gG.tT.mM.vV", or one of the hidden looks).  Lists come
 * back as one string, an entry to a line.  A refused change raises the
 * refusal's message (LF_ERROR_NOT_ALLOWED).
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* the session's transmog state (LF_ERROR_UNSUPPORTED without one) */
static LfTransmog *
require_transmog(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfTransmog *transmog;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	transmog = lf_transmog_get_for_session(session);
	if (transmog == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no transmog state", name);
	return transmog;
}

/* the player's item of uid argument @index */
static LfItem *
require_item(
	gpointer       user_data,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfSession *session;
	LfPlayer *player;
	LfItem *item;
	guint64 uid;

	if (!lf_script_require_load_id(name, args, index, &uid, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	player = lf_session_get_player(session);
	item = player != NULL ? lf_item_collection_find(lf_entity_get_items(LF_ENTITY(player)), uid) : NULL;
	if (item == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no item %" G_GUINT64_FORMAT " with the player", name,
		            uid);
	return item;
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

/* an equip slot nick argument */
static gboolean
require_slot(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	LfEquipSlot   *out,
	GError       **error
){
	const gchar *nick;
	gint value;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_EQUIP_SLOT, nick, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: unknown slot \"%s\"", name, nick);
		return FALSE;
	}
	*out = (LfEquipSlot)value;
	return TRUE;
}

/* the ids of a listing, a line each */
static gchar *
join_ids(GPtrArray *rows)
{
	GString *text;
	guint i;

	text = g_string_new(NULL);
	for (i = 0; i < rows->len; i++) {
		if (i > 0)
			g_string_append_c(text, '\n');
		g_string_append(text, lf_appearance_get_id((LfAppearance *)g_ptr_array_index(rows, i)));
	}
	return g_string_free(text, FALSE);
}

/* lf.transmog.enabled() -> transmog.enabled */
static gboolean
host_transmog_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.transmog.enabled", n_args, 0, 0, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.enabled", error);
	if (transmog == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_transmog_is_enabled(transmog));
	return TRUE;
}

/* lf.transmog.available() -> whether the player can have a look changed here */
static gboolean
host_transmog_available(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.transmog.available", n_args, 0, 0, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.available", error);
	if (transmog == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_transmog_service_available(transmog));
	return TRUE;
}

/* lf.transmog.appearance(uid) -> the appearance id of the item's own look, nil for none */
static gboolean
host_transmog_appearance(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *id = NULL;
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.appearance", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.transmog.appearance", args, 0, error);
	if (item == NULL)
		return FALSE;
	id = lf_transmog_get_appearance_id(item);
	lf_script_return_string(return_value, id);
	return TRUE;
}

/* lf.transmog.look(uid) -> the look the item is drawn as, nil when its own */
static gboolean
host_transmog_look(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.look", n_args, 1, 1, error))
		return FALSE;
	item = require_item(user_data, "lf.transmog.look", args, 0, error);
	if (item == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_item_get_look(item));
	return TRUE;
}

/* lf.transmog.collected(id) -> whether the appearance is in the collection */
static gboolean
host_transmog_collected(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.collected", n_args, 1, 1, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.collected", error);
	id = transmog != NULL ? lf_script_require_string("lf.transmog.collected", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_transmog_is_collected(transmog, id));
	return TRUE;
}

/* lf.transmog.item_state(uid) -> "collected", "not-collected" or "none" (the tooltip seam) */
static gboolean
host_transmog_item_state(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.item_state", n_args, 1, 1, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.item_state", error);
	item = transmog != NULL ? require_item(user_data, "lf.transmog.item_state", args, 0, error) : NULL;
	if (item == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_APPEARANCE_STATE,
	                                                      (gint)lf_transmog_get_item_state(transmog, item)));
	return TRUE;
}

/* lf.transmog.describe(uid) -> the tooltip line ("Appearance collected" ...), nil for none */
static gboolean
host_transmog_describe(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *line = NULL;
	LfTransmog *transmog;
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.describe", n_args, 1, 1, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.describe", error);
	item = transmog != NULL ? require_item(user_data, "lf.transmog.describe", args, 0, error) : NULL;
	if (item == NULL)
		return FALSE;
	line = lf_transmog_describe_item(transmog, item);
	lf_script_return_string(return_value, line);
	return TRUE;
}

/* lf.transmog.note(uid) -> collects the item's appearance; whether it was new */
static gboolean
host_transmog_note(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.note", n_args, 1, 1, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.note", error);
	item = transmog != NULL ? require_item(user_data, "lf.transmog.note", args, 0, error) : NULL;
	if (item == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_transmog_note_item(transmog, item));
	return TRUE;
}

/* lf.transmog.count() -> the appearances collected */
static gboolean
host_transmog_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.transmog.count", n_args, 0, 0, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.count", error);
	if (transmog == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_transmog_get_count(transmog));
	return TRUE;
}

/* lf.transmog.total() -> the appearances that exist */
static gboolean
host_transmog_total(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.transmog.total", n_args, 0, 0, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.total", error);
	if (transmog == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_transmog_get_total(transmog));
	return TRUE;
}

/* lf.transmog.slot_count(slot) -> collected in the slot; lf.transmog.slot_total(slot) -> how many exist */
static gboolean
slot_numbers(
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error,
	const gchar   *name,
	gboolean       total
){
	LfTransmog *transmog;
	LfEquipSlot slot;
	guint have;
	guint all;

	if (!lf_script_check_arity(name, n_args, 1, 1, error))
		return FALSE;
	transmog = require_transmog(user_data, name, error);
	if (transmog == NULL || !require_slot(name, args, 0, &slot, error))
		return FALSE;
	have = lf_transmog_get_slot_count(transmog, slot, &all);
	lf_script_return_int(return_value, (gint64)(total ? all : have));
	return TRUE;
}

static gboolean
host_transmog_slot_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return slot_numbers(n_args, args, return_value, user_data, error, "lf.transmog.slot_count", FALSE);
}

static gboolean
host_transmog_slot_total(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return slot_numbers(n_args, args, return_value, user_data, error, "lf.transmog.slot_total", TRUE);
}

/* lf.transmog.tier_count(tier) -> collected appearances best held at the gear tier (nick) */
static gboolean
host_transmog_tier_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;
	const gchar *nick;
	gint tier;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.tier_count", n_args, 1, 1, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.tier_count", error);
	nick = transmog != NULL ? lf_script_require_string("lf.transmog.tier_count", args, 0, error) : NULL;
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_ITEM_TIER, nick, &tier)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.transmog.tier_count: unknown tier \"%s\"", nick);
		return FALSE;
	}
	lf_script_return_int(return_value, (gint64)lf_transmog_get_tier_count(transmog, (LfItemTier)tier));
	return TRUE;
}

/* lf.transmog.list(slot, filter) -> the appearance ids of the slot ("all", "collected", "uncollected"), a line each */
static gboolean
host_transmog_list(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) rows = NULL;
	g_autofree gchar *text = NULL;
	LfTransmog *transmog;
	LfEquipSlot slot;
	const gchar *nick;
	gint filter;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.list", n_args, 1, 2, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.list", error);
	if (transmog == NULL || !require_slot("lf.transmog.list", args, 0, &slot, error))
		return FALSE;
	filter = LF_APPEARANCE_FILTER_ALL;
	if (n_args > 1) {
		nick = lf_script_require_string("lf.transmog.list", args, 1, error);
		if (nick == NULL)
			return FALSE;
		if (!lf_enum_from_nick(LF_TYPE_APPEARANCE_FILTER, nick, &filter)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.transmog.list: unknown filter \"%s\"", nick);
			return FALSE;
		}
	}
	rows = lf_transmog_list(transmog, slot, (LfAppearanceFilter)filter);
	text = join_ids(rows);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.transmog.name(id) -> what an appearance is called, nil for an unknown id */
static gboolean
host_transmog_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfAppearance) row = NULL;
	LfTransmog *transmog;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.name", n_args, 1, 1, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.name", error);
	id = transmog != NULL ? lf_script_require_string("lf.transmog.name", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	row = lf_transmog_get_appearance(transmog, id);
	lf_script_return_string(return_value, row != NULL ? lf_appearance_get_name(row) : NULL);
	return TRUE;
}

/* lf.transmog.favorite(id, on) -> marks or unmarks a collected appearance */
static gboolean
host_transmog_favorite(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.favorite", n_args, 1, 2, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.favorite", error);
	id = transmog != NULL ? lf_script_require_string("lf.transmog.favorite", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_transmog_set_favorite(transmog, id,
	                                       n_args < 2 || lf_script_value_is_truthy(&args[1])));
	return TRUE;
}

/* lf.transmog.candidates(uid) -> the ids of the looks the item could take, a line each */
static gboolean
host_transmog_candidates(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) rows = NULL;
	g_autofree gchar *text = NULL;
	LfTransmog *transmog;
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.candidates", n_args, 1, 1, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.candidates", error);
	item = transmog != NULL ? require_item(user_data, "lf.transmog.candidates", args, 0, error) : NULL;
	if (item == NULL)
		return FALSE;
	rows = lf_transmog_list_for_item(transmog, item);
	text = join_ids(rows);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.transmog.cost(uid, id) -> the gold a change costs (id omitted: the item's own look, free) */
static gboolean
host_transmog_cost(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;
	LfItem *item;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.cost", n_args, 1, 2, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.cost", error);
	item = transmog != NULL ? require_item(user_data, "lf.transmog.cost", args, 0, error) : NULL;
	if (item == NULL)
		return FALSE;
	id = n_args > 1 ? lf_script_value_get_string(&args[1]) : NULL;
	lf_script_return_int(return_value, lf_transmog_get_cost(transmog, item, id));
	return TRUE;
}

/* lf.transmog.can_apply(uid, id) -> whether the item may show the look (gold aside) */
static gboolean
host_transmog_can_apply(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;
	LfItem *item;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.can_apply", n_args, 1, 2, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.can_apply", error);
	item = transmog != NULL ? require_item(user_data, "lf.transmog.can_apply", args, 0, error) : NULL;
	if (item == NULL)
		return FALSE;
	id = n_args > 1 ? lf_script_value_get_string(&args[1]) : NULL;
	lf_script_return_boolean(return_value, lf_transmog_can_apply(transmog, item, id, NULL));
	return TRUE;
}

/* lf.transmog.apply(uid, id) -> changes the item's look for the cost; raises the refusal.
 * Without an id the item shows its own look again (free) */
static gboolean
host_transmog_apply(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;
	LfItem *item;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.apply", n_args, 1, 2, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.apply", error);
	item = transmog != NULL ? require_item(user_data, "lf.transmog.apply", args, 0, error) : NULL;
	if (item == NULL)
		return FALSE;
	id = n_args > 1 ? lf_script_value_get_string(&args[1]) : NULL;
	if (!lf_transmog_apply(transmog, item, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.transmog.outfits() -> the outfits' names, a line each */
static gboolean
host_transmog_outfits(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) names = NULL;
	g_autofree gchar *text = NULL;
	LfTransmog *transmog;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.transmog.outfits", n_args, 0, 0, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.outfits", error);
	if (transmog == NULL)
		return FALSE;
	names = lf_transmog_list_outfits(transmog);
	text = g_strjoinv("\n", names);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.transmog.outfit_save(name) -> saves what is worn now; raises a refusal */
static gboolean
host_transmog_outfit_save(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.outfit_save", n_args, 1, 1, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.outfit_save", error);
	name = transmog != NULL ? lf_script_require_string("lf.transmog.outfit_save", args, 0, error) : NULL;
	if (name == NULL || !lf_transmog_save_outfit(transmog, name, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.transmog.outfit_wear(name) -> how many items took a look; raises a refusal */
static gboolean
host_transmog_outfit_wear(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;
	const gchar *name;
	guint applied;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.outfit_wear", n_args, 1, 1, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.outfit_wear", error);
	name = transmog != NULL ? lf_script_require_string("lf.transmog.outfit_wear", args, 0, error) : NULL;
	if (name == NULL || !lf_transmog_apply_outfit(transmog, name, &applied, NULL, error))
		return FALSE;
	lf_script_return_int(return_value, (gint64)applied);
	return TRUE;
}

/* lf.transmog.outfit_remove(name) -> whether it existed */
static gboolean
host_transmog_outfit_remove(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTransmog *transmog;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.outfit_remove", n_args, 1, 1, error))
		return FALSE;
	transmog = require_transmog(user_data, "lf.transmog.outfit_remove", error);
	name = transmog != NULL ? lf_script_require_string("lf.transmog.outfit_remove", args, 0, error) : NULL;
	if (name == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_transmog_remove_outfit(transmog, name));
	return TRUE;
}

/* lf.transmog.open_collections() -> opens the collections window */
static gboolean
host_transmog_open_collections(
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
	if (!lf_script_check_arity("lf.transmog.open_collections", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.transmog.open_collections", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_transmog_open_collections(ui));
	return TRUE;
}

/* lf.transmog.open([anywhere]) -> opens the transmog window (at a counter, or anywhere with true) */
static gboolean
host_transmog_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.open", n_args, 0, 1, error))
		return FALSE;
	ui = require_ui(user_data, "lf.transmog.open", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_transmog_open(ui, n_args > 0 && lf_script_value_is_truthy(&args[0])));
	return TRUE;
}

/* lf.transmog.collections_set(slot, filter) -> switches the open collections window */
static gboolean
host_transmog_collections_set(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	LfEquipSlot slot;
	const gchar *nick;
	gint filter;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.collections_set", n_args, 1, 2, error))
		return FALSE;
	ui = require_ui(user_data, "lf.transmog.collections_set", error);
	if (ui == NULL || !require_slot("lf.transmog.collections_set", args, 0, &slot, error))
		return FALSE;
	filter = LF_APPEARANCE_FILTER_ALL;
	if (n_args > 1) {
		nick = lf_script_require_string("lf.transmog.collections_set", args, 1, error);
		if (nick == NULL)
			return FALSE;
		if (!lf_enum_from_nick(LF_TYPE_APPEARANCE_FILTER, nick, &filter)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.transmog.collections_set: unknown filter \"%s\"", nick);
			return FALSE;
		}
	}
	lf_ui_transmog_collections_set(ui, slot, (LfAppearanceFilter)filter);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* which window pick: 0 collections row, 1 transmog item row, 2 transmog look row */
static gboolean
pick(
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error,
	const gchar   *name,
	guint          which
){
	LfUiManager *ui;
	gint64 row;
	gboolean ok;

	if (!lf_script_check_arity(name, n_args, 1, 1, error))
		return FALSE;
	ui = require_ui(user_data, name, error);
	if (ui == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &row) || row < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument 1 must be a row", name);
		return FALSE;
	}
	row = MIN(row, (gint64)G_MAXINT);
	if (which == 0)
		ok = lf_ui_transmog_collections_select(ui, (guint)row);
	else if (which == 1)
		ok = lf_ui_transmog_select_item(ui, (guint)row);
	else
		ok = lf_ui_transmog_select_look(ui, (guint)row);
	lf_script_return_boolean(return_value, ok);
	return TRUE;
}

static gboolean
host_transmog_collections_select(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return pick(n_args, args, return_value, user_data, error, "lf.transmog.collections_select", 0);
}

static gboolean
host_transmog_select_item(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return pick(n_args, args, return_value, user_data, error, "lf.transmog.select_item", 1);
}

static gboolean
host_transmog_select_look(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return pick(n_args, args, return_value, user_data, error, "lf.transmog.select_look", 2);
}

/* lf.transmog.line(window, part, row) -> a text of the open window ("collections" or "transmog";
 * parts "row", "item", "look", "count", "slot", "cost", "message"), nil when closed */
static gboolean
host_transmog_line(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	const gchar *window;
	const gchar *part;
	gint64 row;

	(void)scripting;
	if (!lf_script_check_arity("lf.transmog.line", n_args, 2, 3, error))
		return FALSE;
	ui = require_ui(user_data, "lf.transmog.line", error);
	window = ui != NULL ? lf_script_require_string("lf.transmog.line", args, 0, error) : NULL;
	part = window != NULL ? lf_script_require_string("lf.transmog.line", args, 1, error) : NULL;
	if (part == NULL)
		return FALSE;
	row = 0;
	if (n_args > 2 && (!lf_script_value_get_int64(&args[2], &row) || row < 0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.transmog.line: argument 3 must be a row");
		return FALSE;
	}
	if (strcmp(window, "collections") != 0 && strcmp(window, "transmog") != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.transmog.line: unknown window \"%s\"", window);
		return FALSE;
	}
	lf_script_return_string(return_value,
	                        lf_ui_transmog_get_line(ui, strcmp(window, "collections") == 0 ?
	                                                    LF_UI_WINDOW_KIND_COLLECTIONS : LF_UI_WINDOW_KIND_TRANSMOG,
	                                                part, (guint)MIN(row, (gint64)G_MAXINT)));
	return TRUE;
}

const LfHostFunction lf_script_api_transmog_functions[] = {
	{ "lf_transmog_enabled", host_transmog_enabled },
	{ "lf_transmog_available", host_transmog_available },
	{ "lf_transmog_appearance", host_transmog_appearance },
	{ "lf_transmog_look", host_transmog_look },
	{ "lf_transmog_collected", host_transmog_collected },
	{ "lf_transmog_item_state", host_transmog_item_state },
	{ "lf_transmog_describe", host_transmog_describe },
	{ "lf_transmog_note", host_transmog_note },
	{ "lf_transmog_count", host_transmog_count },
	{ "lf_transmog_total", host_transmog_total },
	{ "lf_transmog_slot_count", host_transmog_slot_count },
	{ "lf_transmog_slot_total", host_transmog_slot_total },
	{ "lf_transmog_tier_count", host_transmog_tier_count },
	{ "lf_transmog_list", host_transmog_list },
	{ "lf_transmog_name", host_transmog_name },
	{ "lf_transmog_favorite", host_transmog_favorite },
	{ "lf_transmog_candidates", host_transmog_candidates },
	{ "lf_transmog_cost", host_transmog_cost },
	{ "lf_transmog_can_apply", host_transmog_can_apply },
	{ "lf_transmog_apply", host_transmog_apply },
	{ "lf_transmog_outfits", host_transmog_outfits },
	{ "lf_transmog_outfit_save", host_transmog_outfit_save },
	{ "lf_transmog_outfit_wear", host_transmog_outfit_wear },
	{ "lf_transmog_outfit_remove", host_transmog_outfit_remove },
	{ "lf_transmog_open_collections", host_transmog_open_collections },
	{ "lf_transmog_open", host_transmog_open },
	{ "lf_transmog_collections_set", host_transmog_collections_set },
	{ "lf_transmog_collections_select", host_transmog_collections_select },
	{ "lf_transmog_select_item", host_transmog_select_item },
	{ "lf_transmog_select_look", host_transmog_select_look },
	{ "lf_transmog_line", host_transmog_line },
	{ NULL, NULL }
};

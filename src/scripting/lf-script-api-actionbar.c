/*
 * lf-script-api-actionbar.c - lf.actionbar.*: action bars, sets, bindings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 unit U8.3): the session's
 * #LfActionBars, its equipment sets and the #LfKeyBindings catalogue
 * (docs/ui/action-bars.org, docs/ui/key-bindings.org).  Bars and slots
 * count from 1.
 *
 *   enabled() -> bool                 ui.action-bars
 *   count() -> int                    bars in use (ui.action-bar-count)
 *   place(bar, slot, kind, id) -> bool
 *                                     kind an LfActionSlotKind nick:
 *                                     "spell" (name), "item" (stable id
 *                                     or name), "equipment-set" (name),
 *                                     "macro" (id or name), "action"
 *   clear(bar, slot) -> bool
 *   move(bar, slot, to_bar, to_slot) -> bool   swaps with the target
 *   get(bar, slot) -> "kind:id" | nil
 *   describe(bar, slot) -> label | nil
 *   icon(bar, slot) -> icon name | nil
 *   state(bar, slot) -> "usable=1,available=1,active=0,count=-1,cooldown=0.00/0.00"
 *   use(bar, slot) -> bool            false when refused (the reason is
 *                                     logged and on the message line)
 *   press(action) -> bool             an action bar key as if pressed
 *   page(bar) -> int, set_page(bar, page) -> bool, turn(bar[, back]) -> int
 *   cooldown(category) -> number      seconds left ("spell")
 *   save_set(name[, icon]) -> bool    an equipment set of what is worn
 *   equip_set(name) -> bool, remove_set(name) -> bool
 *   sets() -> string                  set names, comma separated
 *   register_action(id, label[, key]) -> bool
 *                                     a mod's input action ("mods" group;
 *                                     its presses are input-action events)
 *   bind(action, key[, policy[, slot]]) -> bool
 *                                     policy "refuse" (default), "replace",
 *                                     "swap", "keep"
 *   unbind(action[, key]) -> bool
 *   keys(action) -> string            its keys, comma separated
 *   conflicts(key[, except]) -> string the actions holding a key
 *
 * With the game window (the HUD and the windows of U8.3):
 *
 *   window(name) -> bool              opens "macros" or "keybindings"
 *   ui_click(window, part) -> bool    clicks a part of "macros" or
 *                                     "keybindings" ("Save", "Row2Key1")
 *   ui_type(field, text) -> bool      types into the macro window's
 *                                     "name" or "body"
 *   ui_key(key) -> bool               a key for the key binding window
 *                                     while it waits for one
 *   ui_status(window) -> string | nil the window's status line
 *   ui_group(group) -> bool           the key binding window's group
 *   quick_bind(on) -> bool            quick-bind mode
 *   ui_hover(bar, slot) -> bool       the pointer over a button (the
 *                                     manager's pointer moves there)
 *   ui_slot(bar, slot) -> string | nil
 *                                     what the button shows:
 *                                     "label|key|count|state"
 *   ui_drag(kind, id, bar, slot) -> bool
 *                                     drags content onto a button as the
 *                                     pointer would (pick up, drop)
 *   ui_device(name) -> bool           "gamepad" or "keyboard": the device
 *                                     the key labels follow
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <libregnum.h>
#include <string.h>

static LfActionBars *
require_bars(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfActionBars *bars;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	bars = lf_action_bars_get_for_session(session);
	if (bars == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the session has no action bars", name);
	return bars;
}

static LfKeyBindings *
require_bindings(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfKeyBindings *bindings;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	bindings = lf_key_bindings_get_for_session(session);
	if (bindings == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the session has no key bindings", name);
	return bindings;
}

/* a 1-based bar or slot number into 0-based */
static gboolean
require_index(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint          limit,
	guint         *out,
	GError       **error
){
	gdouble number;

	if (!lf_script_require_number(name, args, index, &number, error))
		return FALSE;
	if (number < 1.0 || number > (gdouble)limit) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: argument %u must be 1 .. %u", name,
		            index + 1, limit);
		return FALSE;
	}
	*out = (guint)number - 1;
	return TRUE;
}

/* (bar, slot) at @first */
static gboolean
require_slot(
	const gchar   *name,
	const GValue  *args,
	guint          first,
	guint         *out_bar,
	guint         *out_slot,
	GError       **error
){
	return require_index(name, args, first, LF_ACTION_BARS_MAX, out_bar, error) &&
	       require_index(name, args, first + 1, LF_ACTION_BAR_SLOTS, out_slot, error);
}

#define HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

HOST(host_enabled)
{
	LfActionBars *bars;

	(void)scripting;
	(void)args;
	bars = require_bars(user_data, "lf.actionbar.enabled", n_args, 0, 0, error);
	if (bars == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_action_bars_get_enabled(bars));
	return TRUE;
}

HOST(host_count)
{
	LfActionBars *bars;

	(void)scripting;
	(void)args;
	bars = require_bars(user_data, "lf.actionbar.count", n_args, 0, 0, error);
	if (bars == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_action_bars_get_count(bars));
	return TRUE;
}

HOST(host_place)
{
	LfActionBars *bars;
	const gchar *kind_nick;
	const gchar *id;
	gint kind;
	guint bar;
	guint slot;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.place", n_args, 4, 4, error);
	if (bars == NULL || !require_slot("lf.actionbar.place", args, 0, &bar, &slot, error))
		return FALSE;
	kind_nick = lf_script_require_string("lf.actionbar.place", args, 2, error);
	if (kind_nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_ACTION_SLOT_KIND, kind_nick, &kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.actionbar.place: kind is spell, item, equipment-set, macro or action");
		return FALSE;
	}
	id = lf_script_value_get_string(&args[3]);
	{
		g_autofree gchar *number = NULL;
		gint64 value;

		/* an item's stable id may come as a number */
		if (id == NULL && lf_script_value_get_int64(&args[3], &value)) {
			number = g_strdup_printf("%" G_GINT64_FORMAT, value);
			if (!lf_action_bars_place(bars, bar, slot, (LfActionSlotKind)kind, number, error))
				return FALSE;
			lf_script_return_boolean(return_value, TRUE);
			return TRUE;
		}
	}
	if (!lf_action_bars_place(bars, bar, slot, (LfActionSlotKind)kind, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_clear)
{
	LfActionBars *bars;
	guint bar;
	guint slot;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.clear", n_args, 2, 2, error);
	if (bars == NULL || !require_slot("lf.actionbar.clear", args, 0, &bar, &slot, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_action_bars_clear_slot(bars, bar, slot));
	return TRUE;
}

HOST(host_move)
{
	LfActionBars *bars;
	guint bar;
	guint slot;
	guint to_bar;
	guint to_slot;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.move", n_args, 4, 4, error);
	if (bars == NULL || !require_slot("lf.actionbar.move", args, 0, &bar, &slot, error) ||
	    !require_slot("lf.actionbar.move", args, 2, &to_bar, &to_slot, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_action_bars_move(bars, bar, slot, to_bar, to_slot));
	return TRUE;
}

HOST(host_get)
{
	g_autofree gchar *text = NULL;
	LfActionBars *bars;
	LfActionSlotKind kind;
	const gchar *id;
	guint bar;
	guint slot;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.get", n_args, 2, 2, error);
	if (bars == NULL || !require_slot("lf.actionbar.get", args, 0, &bar, &slot, error))
		return FALSE;
	id = lf_action_bars_get_kind(bars, bar, slot, &kind);
	if (id == NULL)
		return TRUE;
	text = g_strdup_printf("%s:%s", lf_enum_to_nick(LF_TYPE_ACTION_SLOT_KIND, (gint)kind), id);
	lf_script_return_string(return_value, text);
	return TRUE;
}

HOST(host_describe)
{
	g_autofree gchar *label = NULL;
	LfActionBars *bars;
	guint bar;
	guint slot;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.describe", n_args, 2, 2, error);
	if (bars == NULL || !require_slot("lf.actionbar.describe", args, 0, &bar, &slot, error))
		return FALSE;
	label = lf_action_bars_describe(bars, bar, slot, NULL);
	lf_script_return_string(return_value, label);
	return TRUE;
}

HOST(host_icon)
{
	g_autofree gchar *label = NULL;
	g_autofree gchar *icon = NULL;
	LfActionBars *bars;
	guint bar;
	guint slot;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.icon", n_args, 2, 2, error);
	if (bars == NULL || !require_slot("lf.actionbar.icon", args, 0, &bar, &slot, error))
		return FALSE;
	label = lf_action_bars_describe(bars, bar, slot, &icon);
	lf_script_return_string(return_value, icon);
	return TRUE;
}

HOST(host_state)
{
	g_autofree gchar *text = NULL;
	LrgActionSlotState state;
	LfActionBars *bars;
	guint bar;
	guint slot;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.state", n_args, 2, 2, error);
	if (bars == NULL || !require_slot("lf.actionbar.state", args, 0, &bar, &slot, error))
		return FALSE;
	if (!lf_action_bars_query(bars, bar, slot, &state))
		return TRUE;
	text = g_strdup_printf("usable=%d,available=%d,active=%d,count=%d,cooldown=%.2f/%.2f",
	                       state.usable ? 1 : 0, state.available ? 1 : 0, state.active ? 1 : 0,
	                       state.count, state.cooldown_remaining, state.cooldown_duration);
	lf_script_return_string(return_value, text);
	return TRUE;
}

HOST(host_use)
{
	g_autoptr(GError) refused = NULL;
	LfActionBars *bars;
	guint bar;
	guint slot;
	gboolean ok;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.use", n_args, 2, 2, error);
	if (bars == NULL || !require_slot("lf.actionbar.use", args, 0, &bar, &slot, error))
		return FALSE;
	ok = lf_action_bars_use(bars, bar, slot, &refused);
	if (!ok) {
		LfSession *session;

		g_message("lf.actionbar.use: %s", refused->message);
		session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.actionbar.use", NULL);
		if (session != NULL)
			lf_session_post_message(session, refused->message);
	}
	lf_script_return_boolean(return_value, ok);
	return TRUE;
}

HOST(host_press)
{
	LfActionBars *bars;
	const gchar *action;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.press", n_args, 1, 1, error);
	if (bars == NULL)
		return FALSE;
	action = lf_script_require_string("lf.actionbar.press", args, 0, error);
	if (action == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_action_bars_handle_action(bars, action));
	return TRUE;
}

HOST(host_page)
{
	LfActionBars *bars;
	guint bar;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.page", n_args, 1, 1, error);
	if (bars == NULL || !require_index("lf.actionbar.page", args, 0, LF_ACTION_BARS_MAX, &bar, error))
		return FALSE;
	lf_script_return_int(return_value,
	                     (gint64)lrg_action_bar_get_page((LrgActionBar *)lf_action_bars_get_bar(bars, bar)) + 1);
	return TRUE;
}

HOST(host_set_page)
{
	LfActionBars *bars;
	LrgActionBar *target;
	guint bar;
	guint page;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.set_page", n_args, 2, 2, error);
	if (bars == NULL || !require_index("lf.actionbar.set_page", args, 0, LF_ACTION_BARS_MAX, &bar, error))
		return FALSE;
	target = (LrgActionBar *)lf_action_bars_get_bar(bars, bar);
	if (!require_index("lf.actionbar.set_page", args, 1, lrg_action_bar_get_page_count(target), &page, error))
		return FALSE;
	lrg_action_bar_set_page(target, page);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_turn)
{
	LfActionBars *bars;
	guint bar;
	gboolean back;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.turn", n_args, 1, 2, error);
	if (bars == NULL || !require_index("lf.actionbar.turn", args, 0, LF_ACTION_BARS_MAX, &bar, error))
		return FALSE;
	back = n_args > 1 && lf_script_value_is_truthy(&args[1]);
	lf_script_return_int(return_value, (gint64)lf_action_bars_turn_page(bars, bar, !back) + 1);
	return TRUE;
}

HOST(host_cooldown)
{
	LfActionBars *bars;
	const gchar *category;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.cooldown", n_args, 1, 1, error);
	if (bars == NULL)
		return FALSE;
	category = lf_script_require_string("lf.actionbar.cooldown", args, 0, error);
	if (category == NULL)
		return FALSE;
	lf_script_return_double(return_value, lf_action_bars_get_cooldown(bars, category, NULL));
	return TRUE;
}

HOST(host_save_set)
{
	LfActionBars *bars;
	LfSession *session;
	const gchar *name;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.save_set", n_args, 1, 2, error);
	if (bars == NULL)
		return FALSE;
	name = lf_script_require_string("lf.actionbar.save_set", args, 0, error);
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.actionbar.save_set", error);
	if (name == NULL || session == NULL)
		return FALSE;
	if (lf_session_get_player(session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.actionbar.save_set: there is no player");
		return FALSE;
	}
	if (lf_equipment_sets_save_current(lf_action_bars_get_equipment_sets(bars),
	                                   LF_ENTITY(lf_session_get_player(session)), name,
	                                   n_args > 1 ? lf_script_value_get_string(&args[1]) : NULL,
	                                   error) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_equip_set)
{
	g_autoptr(GError) refused = NULL;
	LfActionBars *bars;
	LfSession *session;
	const gchar *name;
	gboolean ok;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.equip_set", n_args, 1, 1, error);
	if (bars == NULL)
		return FALSE;
	name = lf_script_require_string("lf.actionbar.equip_set", args, 0, error);
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.actionbar.equip_set", error);
	if (name == NULL || session == NULL)
		return FALSE;
	ok = lf_session_get_player(session) != NULL &&
	     lf_equipment_sets_equip(lf_action_bars_get_equipment_sets(bars), name,
	                             LF_ENTITY(lf_session_get_player(session)), NULL, NULL, &refused);
	if (ok)
		lf_player_actions_notify_inventory(session, "equip-set", NULL);
	else if (refused != NULL)
		g_message("lf.actionbar.equip_set: %s", refused->message);
	lf_script_return_boolean(return_value, ok);
	return TRUE;
}

HOST(host_remove_set)
{
	LfActionBars *bars;
	const gchar *name;

	(void)scripting;
	bars = require_bars(user_data, "lf.actionbar.remove_set", n_args, 1, 1, error);
	if (bars == NULL)
		return FALSE;
	name = lf_script_require_string("lf.actionbar.remove_set", args, 0, error);
	if (name == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_equipment_sets_remove(lf_action_bars_get_equipment_sets(bars), name));
	return TRUE;
}

HOST(host_sets)
{
	LfEquipmentSets *sets;
	LfActionBars *bars;
	GString *text;
	guint i;

	(void)scripting;
	(void)args;
	bars = require_bars(user_data, "lf.actionbar.sets", n_args, 0, 0, error);
	if (bars == NULL)
		return FALSE;
	sets = lf_action_bars_get_equipment_sets(bars);
	text = g_string_new(NULL);
	for (i = 0; i < lf_equipment_sets_get_count(sets); i++) {
		if (i > 0)
			g_string_append_c(text, ',');
		g_string_append(text, lf_equipment_set_get_name(lf_equipment_sets_get_nth(sets, i)));
	}
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

HOST(host_register_action)
{
	LfKeyBindings *bindings;
	const gchar *id;
	const gchar *key;
	const gchar *keys[2];

	(void)scripting;
	bindings = require_bindings(user_data, "lf.actionbar.register_action", n_args, 1, 3, error);
	if (bindings == NULL)
		return FALSE;
	id = lf_script_require_string("lf.actionbar.register_action", args, 0, error);
	if (id == NULL)
		return FALSE;
	key = n_args > 2 ? lf_script_value_get_string(&args[2]) : NULL;
	keys[0] = key;
	keys[1] = NULL;
	if (!lf_key_bindings_register_action(bindings, id, n_args > 1 ? lf_script_value_get_string(&args[1]) : NULL,
	                                     lf_script_api_get_owner(LF_SCRIPT_API(user_data)),
	                                     key != NULL ? keys : NULL, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_bind)
{
	g_auto(GStrv) conflicts = NULL;
	g_autoptr(GError) refused = NULL;
	LfKeyBindings *bindings;
	const gchar *action;
	const gchar *key;
	gint policy;
	gdouble slot;

	(void)scripting;
	bindings = require_bindings(user_data, "lf.actionbar.bind", n_args, 2, 4, error);
	if (bindings == NULL)
		return FALSE;
	action = lf_script_require_string("lf.actionbar.bind", args, 0, error);
	key = action != NULL ? lf_script_require_string("lf.actionbar.bind", args, 1, error) : NULL;
	if (key == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.actionbar.bind", LF_TYPE_BINDING_CONFLICT, args, n_args, 2,
	                             LF_BINDING_CONFLICT_REFUSE, &policy, error))
		return FALSE;
	slot = 0.0;
	if (n_args > 3 && !lf_script_require_number("lf.actionbar.bind", args, 3, &slot, error))
		return FALSE;
	if (!lf_key_bindings_bind(bindings, action, slot > 1.0 ? (guint)slot - 1 : 0, key,
	                          (LfBindingConflict)policy, &conflicts, &refused)) {
		if (!g_error_matches(refused, LF_ERROR, LF_ERROR_NOT_ALLOWED)) {
			g_propagate_error(error, g_steal_pointer(&refused));
			return FALSE;
		}
		g_message("lf.actionbar.bind: %s", refused->message);
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_unbind)
{
	LfKeyBindings *bindings;
	const gchar *action;

	(void)scripting;
	bindings = require_bindings(user_data, "lf.actionbar.unbind", n_args, 1, 2, error);
	if (bindings == NULL)
		return FALSE;
	action = lf_script_require_string("lf.actionbar.unbind", args, 0, error);
	if (action == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_key_bindings_unbind(bindings, action,
	                         n_args > 1 ? lf_script_value_get_string(&args[1]) : NULL));
	return TRUE;
}

HOST(host_keys)
{
	g_autofree gchar *text = NULL;
	LfKeyBindings *bindings;
	const gchar * const *keys;
	const gchar *action;

	(void)scripting;
	bindings = require_bindings(user_data, "lf.actionbar.keys", n_args, 1, 1, error);
	if (bindings == NULL)
		return FALSE;
	action = lf_script_require_string("lf.actionbar.keys", args, 0, error);
	if (action == NULL)
		return FALSE;
	keys = lf_key_bindings_get_keys(bindings, action);
	if (keys == NULL)
		return TRUE;
	text = g_strjoinv(",", (gchar **)keys);
	lf_script_return_string(return_value, text);
	return TRUE;
}

HOST(host_conflicts)
{
	g_auto(GStrv) found = NULL;
	g_autofree gchar *text = NULL;
	LfKeyBindings *bindings;
	const gchar *key;

	(void)scripting;
	bindings = require_bindings(user_data, "lf.actionbar.conflicts", n_args, 1, 2, error);
	if (bindings == NULL)
		return FALSE;
	key = lf_script_require_string("lf.actionbar.conflicts", args, 0, error);
	if (key == NULL)
		return FALSE;
	found = lf_key_bindings_find_conflicts(bindings, key, n_args > 1 ? lf_script_value_get_string(&args[1]) : NULL);
	text = g_strjoinv(",", found);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* --- the game window's HUD and windows --- */

static LfUiManager *
require_ui(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfGame *game;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return NULL;
	if (lf_game_get_ui(game) == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the game has no UI", name);
	return lf_game_get_ui(game);
}

HOST(host_window)
{
	LfUiManager *ui;
	const gchar *name;

	(void)scripting;
	ui = require_ui(user_data, "lf.actionbar.window", n_args, 1, 1, error);
	if (ui == NULL)
		return FALSE;
	name = lf_script_require_string("lf.actionbar.window", args, 0, error);
	if (name == NULL)
		return FALSE;
	if (lf_ui_windows_is_open(ui, g_strcmp0(name, "macros") == 0 ? LF_UI_WINDOW_KIND_MACROS
	                                                            : LF_UI_WINDOW_KIND_KEYBINDINGS)) {
		lf_script_return_boolean(return_value, TRUE);
		return TRUE;
	}
	lf_script_return_boolean(return_value, (g_strcmp0(name, "macros") == 0 || g_strcmp0(name, "keybindings") == 0) &&
	                                       lf_ui_action_bars_handle_action(ui, name));
	return TRUE;
}

HOST(host_ui_click)
{
	LfUiManager *ui;
	const gchar *window;
	const gchar *part;

	(void)scripting;
	ui = require_ui(user_data, "lf.actionbar.ui_click", n_args, 2, 2, error);
	if (ui == NULL)
		return FALSE;
	window = lf_script_require_string("lf.actionbar.ui_click", args, 0, error);
	part = window != NULL ? lf_script_require_string("lf.actionbar.ui_click", args, 1, error) : NULL;
	if (part == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, g_strcmp0(window, "macros") == 0 ? lf_ui_macro_window_click(ui, part)
	                                                                        : lf_ui_keybind_window_click(ui, part));
	return TRUE;
}

HOST(host_ui_type)
{
	LfUiManager *ui;
	const gchar *field;
	const gchar *text;

	(void)scripting;
	ui = require_ui(user_data, "lf.actionbar.ui_type", n_args, 2, 2, error);
	if (ui == NULL)
		return FALSE;
	field = lf_script_require_string("lf.actionbar.ui_type", args, 0, error);
	text = field != NULL ? lf_script_require_string("lf.actionbar.ui_type", args, 1, error) : NULL;
	if (text == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_macro_window_type(ui, field, text));
	return TRUE;
}

HOST(host_ui_key)
{
	LfUiManager *ui;
	const gchar *key;

	(void)scripting;
	ui = require_ui(user_data, "lf.actionbar.ui_key", n_args, 1, 1, error);
	if (ui == NULL)
		return FALSE;
	key = lf_script_require_string("lf.actionbar.ui_key", args, 0, error);
	if (key == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_keybind_window_key(ui, key));
	return TRUE;
}

HOST(host_ui_status)
{
	LfUiManager *ui;
	const gchar *window;

	(void)scripting;
	ui = require_ui(user_data, "lf.actionbar.ui_status", n_args, 1, 1, error);
	if (ui == NULL)
		return FALSE;
	window = lf_script_require_string("lf.actionbar.ui_status", args, 0, error);
	if (window == NULL)
		return FALSE;
	lf_script_return_string(return_value, g_strcmp0(window, "macros") == 0 ? lf_ui_macro_window_get_status(ui)
	                                                                       : lf_ui_keybind_window_get_status(ui));
	return TRUE;
}

HOST(host_ui_group)
{
	LfUiManager *ui;
	const gchar *group;

	(void)scripting;
	ui = require_ui(user_data, "lf.actionbar.ui_group", n_args, 1, 1, error);
	if (ui == NULL)
		return FALSE;
	group = lf_script_require_string("lf.actionbar.ui_group", args, 0, error);
	if (group == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_keybind_window_show_group(ui, group));
	return TRUE;
}

HOST(host_quick_bind)
{
	LfUiManager *ui;

	(void)scripting;
	ui = require_ui(user_data, "lf.actionbar.quick_bind", n_args, 1, 1, error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_ui_keybind_window_set_quick_bind(ui, lf_script_value_is_truthy(&args[0])));
	return TRUE;
}

/* the centre of a shown button, screen pixels */
static gboolean
slot_centre(
	LfUiManager *ui,
	guint        bar,
	guint        slot,
	gfloat      *out_x,
	gfloat      *out_y
){
	LfUiRect rect;
	gfloat scale;

	if (!lf_ui_action_bars_get_slot_rect(ui, bar, slot, &rect))
		return FALSE;
	scale = lf_ui_manager_get_canvas_scale(ui);
	*out_x = (rect.x + rect.width * 0.5f) * scale;
	*out_y = (rect.y + rect.height * 0.5f) * scale;
	return TRUE;
}

HOST(host_ui_hover)
{
	LfUiManager *ui;
	guint bar;
	guint slot;
	gfloat x;
	gfloat y;

	(void)scripting;
	ui = require_ui(user_data, "lf.actionbar.ui_hover", n_args, 2, 2, error);
	if (ui == NULL || !require_slot("lf.actionbar.ui_hover", args, 0, &bar, &slot, error))
		return FALSE;
	if (!slot_centre(ui, bar, slot, &x, &y)) {
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	lf_ui_manager_pointer_move(ui, x, y);
	lf_script_return_boolean(return_value, lf_ui_action_bars_get_hover(ui, NULL, NULL));
	return TRUE;
}

HOST(host_ui_slot)
{
	g_autofree gchar *text = NULL;
	LfUiManager *ui;
	guint bar;
	guint slot;

	(void)scripting;
	ui = require_ui(user_data, "lf.actionbar.ui_slot", n_args, 2, 2, error);
	if (ui == NULL || !require_slot("lf.actionbar.ui_slot", args, 0, &bar, &slot, error))
		return FALSE;
	text = lf_ui_action_bars_describe_slot(ui, bar, slot);
	lf_script_return_string(return_value, text);
	return TRUE;
}

HOST(host_ui_drag)
{
	LfUiManager *ui;
	const gchar *kind_nick;
	const gchar *id;
	LfUiRect rect;
	gint kind;
	guint bar;
	guint slot;

	(void)scripting;
	ui = require_ui(user_data, "lf.actionbar.ui_drag", n_args, 4, 4, error);
	if (ui == NULL)
		return FALSE;
	kind_nick = lf_script_require_string("lf.actionbar.ui_drag", args, 0, error);
	id = kind_nick != NULL ? lf_script_require_string("lf.actionbar.ui_drag", args, 1, error) : NULL;
	if (id == NULL || !require_slot("lf.actionbar.ui_drag", args, 2, &bar, &slot, error))
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_ACTION_SLOT_KIND, kind_nick, &kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.actionbar.ui_drag: unknown kind '%s'", kind_nick);
		return FALSE;
	}
	if (!lf_ui_action_bars_pick_up(ui, (LfActionSlotKind)kind, id) ||
	    !lf_ui_action_bars_get_slot_rect(ui, bar, slot, &rect)) {
		lf_ui_action_bars_cancel_carry(ui);
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	lf_script_return_boolean(return_value, lf_ui_action_bars_drop_at(ui, rect.x + rect.width * 0.5f,
	                                                                 rect.y + rect.height * 0.5f));
	return TRUE;
}

HOST(host_ui_device)
{
	LfScriptApi *api;
	LfGame *game;
	const gchar *name;

	(void)scripting;
	api = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.actionbar.ui_device", n_args, 1, 1, error))
		return FALSE;
	game = lf_script_api_require_game(api, "lf.actionbar.ui_device", error);
	name = game != NULL ? lf_script_require_string("lf.actionbar.ui_device", args, 0, error) : NULL;
	if (name == NULL)
		return FALSE;
	lf_input_set_last_device(lf_game_get_input(game), g_strcmp0(name, "gamepad") == 0 ? LF_INPUT_DEVICE_GAMEPAD
	                                                                                  : LF_INPUT_DEVICE_KEY);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

const LfHostFunction lf_script_api_actionbar_functions[] = {
	{ "lf_actionbar_window", host_window },
	{ "lf_actionbar_ui_click", host_ui_click },
	{ "lf_actionbar_ui_type", host_ui_type },
	{ "lf_actionbar_ui_key", host_ui_key },
	{ "lf_actionbar_ui_status", host_ui_status },
	{ "lf_actionbar_ui_group", host_ui_group },
	{ "lf_actionbar_quick_bind", host_quick_bind },
	{ "lf_actionbar_ui_hover", host_ui_hover },
	{ "lf_actionbar_ui_slot", host_ui_slot },
	{ "lf_actionbar_ui_drag", host_ui_drag },
	{ "lf_actionbar_ui_device", host_ui_device },
	{ "lf_actionbar_enabled", host_enabled },
	{ "lf_actionbar_count", host_count },
	{ "lf_actionbar_place", host_place },
	{ "lf_actionbar_clear", host_clear },
	{ "lf_actionbar_move", host_move },
	{ "lf_actionbar_get", host_get },
	{ "lf_actionbar_describe", host_describe },
	{ "lf_actionbar_icon", host_icon },
	{ "lf_actionbar_state", host_state },
	{ "lf_actionbar_use", host_use },
	{ "lf_actionbar_press", host_press },
	{ "lf_actionbar_page", host_page },
	{ "lf_actionbar_set_page", host_set_page },
	{ "lf_actionbar_turn", host_turn },
	{ "lf_actionbar_cooldown", host_cooldown },
	{ "lf_actionbar_save_set", host_save_set },
	{ "lf_actionbar_equip_set", host_equip_set },
	{ "lf_actionbar_remove_set", host_remove_set },
	{ "lf_actionbar_sets", host_sets },
	{ "lf_actionbar_register_action", host_register_action },
	{ "lf_actionbar_bind", host_bind },
	{ "lf_actionbar_unbind", host_unbind },
	{ "lf_actionbar_keys", host_keys },
	{ "lf_actionbar_conflicts", host_conflicts },
	{ NULL, NULL }
};

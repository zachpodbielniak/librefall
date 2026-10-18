/*
 * lf-script-api-ui.c - lf.ui.*: the built-in windows of a windowed game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M3), bound as the nested table
 * lf.ui and as the flat names lf_ui_*.  It opens and closes the M3
 * windows (src/ui/windows) the way their keys do, so scripted windowed
 * runs (tests/window, `make test-window`) and mods can show them without
 * synthesising key presses:
 *
 *   open(window) -> true          show a window on top (LfUiWindowKind
 *                                 nick: inventory, pause, save, load,
 *                                 death); the loot window needs a
 *                                 container: lf.items.open(id)
 *   close(window) -> bool         hide it; true when it was open
 *   is_open(window) -> bool       it is shown
 *   hover([frame]) -> bool        rests the pointer on the centre of a shown
 *                                 frame and holds it there (M21: item
 *                                 tooltips); without a frame lets go
 *   any_open() -> bool            any built-in window is shown (the game
 *                                 then holds the simulation, as classic)
 *   click(frame) -> bool          a left click at the centre of a shown
 *                                 frame (by its global name) through the
 *                                 manager's pointer routing, as the
 *                                 player's pointer: whatever lies on top
 *                                 there takes it (a message box, a
 *                                 button, the death screen)
 *
 * The windows belong to the game's window: they exist only when the
 * game runs windowed (without --no-window) and once its window started.
 * The addon functions (create_frame, register_event, replace, saved
 * variables, game queries, ...) live in lf-script-api-ui-addons.c and
 * are spliced into this table.
 *
 * Without a game the calls raise LF_ERROR_UNSUPPORTED; argument checks
 * come first.  While a window is open the session does not tick, so
 * post-update handlers stop: a script that waits on an open window
 * advances from draw-hud, which fires every drawn frame.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "scripting/lf-script-api-ui-addons-private.h"

/*
 * read_kind:
 * The window nick at argument 0 (@allow_loot: whether "loot" is
 * accepted; opening it needs a container, which lf.items.open() gives).
 */
static gboolean
read_kind(
	const gchar     *name,
	guint            n_args,
	const GValue    *args,
	gboolean         allow_loot,
	LfUiWindowKind  *out,
	GError         **error
){
	const gchar *nick;
	gint kind;

	if (!lf_script_check_arity(name, n_args, 1, 1, error))
		return FALSE;
	nick = lf_script_require_string(name, args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_UI_WINDOW_KIND, nick, &kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s: unknown window '%s' (inventory, loot, pause, save, load, death)",
		            name, nick);
		return FALSE;
	}
	if (!allow_loot && kind == LF_UI_WINDOW_KIND_LOOT) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s: the loot window shows a container: use lf.items.open(id)", name);
		return FALSE;
	}
	*out = (LfUiWindowKind)kind;
	return TRUE;
}

/* the game's UI manager, or LF_ERROR_UNSUPPORTED without a windowed game */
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
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: this game has no windows (a viewer run, not a new game)", name);
	return ui;
}

/* lf.ui.open(window) -> true */
static gboolean
host_ui_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	LfUiWindowKind kind;

	(void)scripting;
	if (!read_kind("lf.ui.open", n_args, args, FALSE, &kind, error))
		return FALSE;
	ui = require_ui(user_data, "lf.ui.open", error);
	if (ui == NULL)
		return FALSE;
	/* FALSE only before the window installed the windows */
	if (!lf_ui_windows_open(ui, kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "lf.ui.open: the windows are not installed yet (the game window has not "
		            "started)");
		return FALSE;
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.ui.close(window) -> whether it was open */
static gboolean
host_ui_close(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	LfUiWindowKind kind;

	(void)scripting;
	if (!read_kind("lf.ui.close", n_args, args, TRUE, &kind, error))
		return FALSE;
	ui = require_ui(user_data, "lf.ui.close", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_windows_close(ui, kind));
	return TRUE;
}

/* lf.ui.is_open(window) -> bool */
static gboolean
host_ui_is_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	LfUiWindowKind kind;

	(void)scripting;
	if (!read_kind("lf.ui.is_open", n_args, args, TRUE, &kind, error))
		return FALSE;
	ui = require_ui(user_data, "lf.ui.is_open", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_windows_is_open(ui, kind));
	return TRUE;
}

/* lf.ui.any_open() -> bool */
static gboolean
host_ui_any_open(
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
	if (!lf_script_check_arity("lf.ui.any_open", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.ui.any_open", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_windows_any_open(ui));
	return TRUE;
}

/*
 * lf.ui.click(frame) -> bool
 * A left press and release at the centre of the named frame, in screen
 * pixels of the last layout, through lf_ui_manager_pointer_move() and
 * lf_ui_manager_pointer_button(): the frame on top at that point takes
 * it, as for the player's pointer (an overlay keeps a button under it
 * from being clicked).  Returns whether a frame consumed the press.
 * Unknown and hidden frames raise, so a windowed check cannot click
 * what the player could not see.
 */
static gboolean
host_ui_click(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	LfUiFrame *frame;
	LfUiRect rect;
	const gchar *name;
	gfloat scale;
	gfloat x;
	gfloat y;
	gboolean consumed;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.click", n_args, 1, 1, error))
		return FALSE;
	name = lf_script_require_string("lf.ui.click", args, 0, error);
	if (name == NULL)
		return FALSE;
	ui = require_ui(user_data, "lf.ui.click", error);
	if (ui == NULL)
		return FALSE;
	frame = lf_ui_manager_get_frame(ui, name);
	if (frame == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.ui.click: no frame named '%s'", name);
		return FALSE;
	}
	if (!lf_ui_frame_is_visible(frame)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.ui.click: the frame '%s' is not shown",
		            name);
		return FALSE;
	}
	if (!lf_ui_frame_get_rect(frame, &rect)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.ui.click: the frame '%s' has no place yet (not laid out)", name);
		return FALSE;
	}
	scale = lf_ui_manager_get_canvas_scale(ui);
	if (scale <= 0.0f)
		scale = 1.0f;
	x = (rect.x + rect.width * 0.5f) * scale;
	y = (rect.y + rect.height * 0.5f) * scale;
	lf_ui_manager_pointer_move(ui, x, y);
	consumed = lf_ui_manager_pointer_button(ui, 0, TRUE, x, y);
	lf_ui_manager_pointer_button(ui, 0, FALSE, x, y);
	lf_script_return_boolean(return_value, consumed);
	return TRUE;
}

/*
 * lf.ui.hover([frame]) -> bool: rests the pointer on the centre of a shown
 * frame and holds it there across frames (M21, U21.3: the item tooltips
 * show while the pointer rests on an item; the real mouse and the pad's
 * cursor are ignored until the script lets go with lf.ui.hover() without
 * a frame).
 */
static gboolean
host_ui_hover(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGame *game;
	LfUiManager *ui;
	LfUiFrame *frame;
	LfUiRect rect;
	const gchar *name;
	gfloat scale;
	gfloat x;
	gfloat y;

	(void)scripting;
	if (!lf_script_check_arity("lf.ui.hover", n_args, 0, 1, error))
		return FALSE;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), "lf.ui.hover", error);
	if (game == NULL)
		return FALSE;
	ui = require_ui(user_data, "lf.ui.hover", error);
	if (ui == NULL)
		return FALSE;
	if (n_args == 0) {
		/* let go: the mouse has the pointer again */
		lf_game_set_script_pointer(game, FALSE, 0.0f, 0.0f);
		lf_script_return_boolean(return_value, TRUE);
		return TRUE;
	}
	name = lf_script_require_string("lf.ui.hover", args, 0, error);
	if (name == NULL)
		return FALSE;
	frame = lf_ui_manager_get_frame(ui, name);
	if (frame == NULL || !lf_ui_frame_is_visible(frame) || !lf_ui_frame_get_rect(frame, &rect)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.ui.hover: the frame '%s' does not exist, is not shown or is not laid out", name);
		return FALSE;
	}
	scale = lf_ui_manager_get_canvas_scale(ui);
	if (scale <= 0.0f)
		scale = 1.0f;
	x = (rect.x + rect.width * 0.5f) * scale;
	y = (rect.y + rect.height * 0.5f) * scale;
	lf_game_set_script_pointer(game, TRUE, x, y);
	lf_ui_item_tooltip_set_pointer(ui, x / scale, y / scale);
	lf_ui_manager_pointer_move(ui, x, y);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

const LfHostFunction lf_script_api_ui_functions[] = {
	{ "lf_ui_open", host_ui_open },
	{ "lf_ui_close", host_ui_close },
	{ "lf_ui_is_open", host_ui_is_open },
	{ "lf_ui_any_open", host_ui_any_open },
	{ "lf_ui_click", host_ui_click },
	{ "lf_ui_hover", host_ui_hover },
	/* M10: frames, events, addons, saved variables, game queries */
	LF_SCRIPT_API_UI_ADDON_FUNCTIONS
	{ NULL, NULL }
};

/*
 * lf-script-api-hud.c - lf.hud.*: the HUD pieces and the HUD layout
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 unit U8.4).  The session's
 * #LfHud (docs/ui/hud-pieces.org) and its #LfHudLayout
 * (docs/ui/hud-layout.org); the piece rectangles and the layout editor
 * need the game's window.  Indexes are 1-based.
 *
 * Layout:
 *   pieces() -> string               the piece ids, comma separated
 *   add_piece(id, label, frame, anchor, x, y) -> bool
 *                                    a mod's piece, placed by the layout
 *   layout_get(id) -> string | nil   "anchor x y" (the placement in effect)
 *   layout_set(id, anchor, x, y) -> bool
 *   move(id, dx, dy) -> bool         false for a locked piece
 *   lock(id[, on]) -> bool, locked(id) -> bool
 *   hide(id) -> bool, show(id) -> bool, shown(id) -> bool
 *   modified(id) -> bool             the player placed it
 *   reset([id]) -> bool              one piece, or every piece
 *   rect(id) -> string | nil         "x,y,w,h" on the canvas (window)
 *   edit([open]) -> bool             opens (or closes) the layout editor
 *   drag(id, dx, dy) -> bool         an editor drag of the piece's box
 *   text_scale([value]) -> number    ui.hud-text-scale (sets it with a value)
 *   laid_out() -> string             the pieces the last HUD layout pass
 *                                    placed, comma separated (window)
 *   dropped() -> string              the shown pieces it dropped for room
 * Pieces:
 *   look() -> nil                    looks along the crosshair now
 *   tooltip() -> string | nil        the world tooltip's title
 *   tooltip_action() -> string | nil, tooltip_detail() -> string | nil,
 *   tooltip_kind() -> string | nil   (an LfWorldTooltipKind nick)
 *   loot() -> string | nil           the plaque's items, one per line
 *   loot_selected() -> int           1-based, 0 for none
 *   loot_cycle(steps) -> int, loot_take() -> bool, loot_take_all() -> int
 *   target() -> string | nil, target_health() -> number (0 .. 1)
 *   feed() -> string                 the pickup feed's lines
 *   hits() -> int, hit_text(i) -> string | nil, flash() -> number
 *   wheel_open() -> bool, wheel_point(dx, dy) -> string | nil,
 *   wheel_step(n) -> string | nil, wheel_selected() -> string | nil,
 *   wheel_close([apply]) -> string | nil (the mode chosen)
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* the session's HUD (after an arity check), or an error */
static LfHud *
require_hud(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfHud *hud;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	hud = lf_hud_get_for_session(session);
	if (hud == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the session has no HUD", name);
	return hud;
}

/* the game's UI manager, or LF_ERROR_UNSUPPORTED */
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

/* a known piece id argument */
static const gchar *
require_piece(
	LfHud         *hud,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	const gchar *id;

	id = lf_script_require_string(name, args, index, error);
	if (id == NULL)
		return NULL;
	if (!lrg_hud_layout_has_piece(LRG_HUD_LAYOUT(lf_hud_layout_get_model(lf_hud_get_layout(hud))), id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no HUD piece '%s'", name, id);
		return NULL;
	}
	return id;
}

/* an LrgHudAnchor nick argument */
static gboolean
require_anchor(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	LrgHudAnchor  *out,
	GError       **error
){
	const gchar *nick;
	gint value;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LRG_TYPE_HUD_ANCHOR, nick, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s: unknown anchor '%s' (top-left, top, top-right, left, center, right, "
		            "bottom-left, bottom, bottom-right)", name, nick);
		return FALSE;
	}
	*out = (LrgHudAnchor)value;
	return TRUE;
}

/* --- layout --- */

static gboolean
host_hud_pieces(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) ids = NULL;
	g_autofree gchar *joined = NULL;
	LfHud *hud;

	(void)scripting;
	(void)args;
	hud = require_hud(user_data, "lf.hud.pieces", n_args, 0, 0, error);
	if (hud == NULL)
		return FALSE;
	ids = lf_hud_layout_get_pieces(lf_hud_get_layout(hud));
	joined = g_strjoinv(",", ids);
	lf_script_return_string(return_value, joined);
	return TRUE;
}

static gboolean
host_hud_add_piece(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *id;
	const gchar *label;
	const gchar *frame;
	LrgHudAnchor anchor;
	LfHud *hud;
	gdouble x;
	gdouble y;

	(void)scripting;
	hud = require_hud(user_data, "lf.hud.add_piece", n_args, 6, 6, error);
	if (hud == NULL)
		return FALSE;
	id = lf_script_require_string("lf.hud.add_piece", args, 0, error);
	label = id != NULL ? lf_script_require_string("lf.hud.add_piece", args, 1, error) : NULL;
	frame = label != NULL ? lf_script_require_string("lf.hud.add_piece", args, 2, error) : NULL;
	if (frame == NULL || !require_anchor("lf.hud.add_piece", args, 3, &anchor, error) ||
	    !lf_script_require_number("lf.hud.add_piece", args, 4, &x, error) ||
	    !lf_script_require_number("lf.hud.add_piece", args, 5, &y, error))
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_hud_layout_add_piece(lf_hud_get_layout(hud), id, label, frame, TRUE, anchor,
	                                                 (gfloat)x, (gfloat)y));
	return TRUE;
}

static gboolean
host_hud_layout_get(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	gchar x_text[G_ASCII_DTOSTR_BUF_SIZE];
	gchar y_text[G_ASCII_DTOSTR_BUF_SIZE];
	const gchar *id;
	gint anchor;
	LfHud *hud;
	gfloat x;
	gfloat y;

	(void)scripting;
	hud = require_hud(user_data, "lf.hud.layout_get", n_args, 1, 1, error);
	id = hud != NULL ? lf_script_require_string("lf.hud.layout_get", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	if (!lf_hud_layout_get_position(lf_hud_get_layout(hud), id, &anchor, &x, &y))
		return TRUE;
	g_ascii_dtostr(x_text, sizeof(x_text), (gdouble)x);
	g_ascii_dtostr(y_text, sizeof(y_text), (gdouble)y);
	text = g_strdup_printf("%s %s %s", lf_enum_to_nick(LRG_TYPE_HUD_ANCHOR, anchor), x_text, y_text);
	lf_script_return_string(return_value, text);
	return TRUE;
}

static gboolean
host_hud_layout_set(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *id;
	LrgHudAnchor anchor;
	LfHud *hud;
	gdouble x;
	gdouble y;

	(void)scripting;
	hud = require_hud(user_data, "lf.hud.layout_set", n_args, 4, 4, error);
	id = hud != NULL ? require_piece(hud, "lf.hud.layout_set", args, 0, error) : NULL;
	if (id == NULL || !require_anchor("lf.hud.layout_set", args, 1, &anchor, error) ||
	    !lf_script_require_number("lf.hud.layout_set", args, 2, &x, error) ||
	    !lf_script_require_number("lf.hud.layout_set", args, 3, &y, error))
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_hud_layout_set_position(lf_hud_get_layout(hud), id, anchor, (gfloat)x, (gfloat)y));
	return TRUE;
}

static gboolean
host_hud_move(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *id;
	LfHud *hud;
	gdouble dx;
	gdouble dy;

	(void)scripting;
	hud = require_hud(user_data, "lf.hud.move", n_args, 3, 3, error);
	id = hud != NULL ? require_piece(hud, "lf.hud.move", args, 0, error) : NULL;
	if (id == NULL || !lf_script_require_number("lf.hud.move", args, 1, &dx, error) ||
	    !lf_script_require_number("lf.hud.move", args, 2, &dy, error))
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_hud_layout_move_by(lf_hud_get_layout(hud), id, (gfloat)dx, (gfloat)dy));
	return TRUE;
}

static gboolean
host_hud_lock(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *id;
	LfHud *hud;

	(void)scripting;
	hud = require_hud(user_data, "lf.hud.lock", n_args, 1, 2, error);
	id = hud != NULL ? require_piece(hud, "lf.hud.lock", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_hud_layout_set_locked(lf_hud_get_layout(hud), id,
	                                                  n_args < 2 || lf_script_value_is_truthy(&args[1])));
	return TRUE;
}

static gboolean
host_hud_locked(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *id;
	LfHud *hud;

	(void)scripting;
	hud = require_hud(user_data, "lf.hud.locked", n_args, 1, 1, error);
	id = hud != NULL ? require_piece(hud, "lf.hud.locked", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_hud_layout_get_locked(lf_hud_get_layout(hud), id));
	return TRUE;
}

/* hide, show */
static gboolean
set_hidden(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	const GValue *args,
	GValue       *return_value,
	gboolean      hidden,
	GError      **error
){
	const gchar *id;
	LfHud *hud;

	hud = require_hud(user_data, name, n_args, 1, 1, error);
	id = hud != NULL ? require_piece(hud, name, args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_hud_layout_set_hidden(lf_hud_get_layout(hud), id, hidden));
	return TRUE;
}

static gboolean
host_hud_hide(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return set_hidden(user_data, "lf.hud.hide", n_args, args, return_value, TRUE, error);
}

static gboolean
host_hud_show(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return set_hidden(user_data, "lf.hud.show", n_args, args, return_value, FALSE, error);
}

static gboolean
host_hud_shown(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *id;
	LfHud *hud;

	(void)scripting;
	hud = require_hud(user_data, "lf.hud.shown", n_args, 1, 1, error);
	id = hud != NULL ? require_piece(hud, "lf.hud.shown", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, !lf_hud_layout_get_hidden(lf_hud_get_layout(hud), id));
	return TRUE;
}

static gboolean
host_hud_modified(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *id;
	LfHud *hud;

	(void)scripting;
	hud = require_hud(user_data, "lf.hud.modified", n_args, 1, 1, error);
	id = hud != NULL ? require_piece(hud, "lf.hud.modified", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_hud_layout_is_modified(lf_hud_get_layout(hud), id));
	return TRUE;
}

static gboolean
host_hud_reset(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *id;
	LfHud *hud;

	(void)scripting;
	hud = require_hud(user_data, "lf.hud.reset", n_args, 0, 1, error);
	if (hud == NULL)
		return FALSE;
	id = NULL;
	if (n_args == 1 && G_VALUE_TYPE(&args[0]) != G_TYPE_INVALID) {
		id = require_piece(hud, "lf.hud.reset", args, 0, error);
		if (id == NULL)
			return FALSE;
	}
	lf_script_return_boolean(return_value, lf_hud_layout_reset(lf_hud_get_layout(hud), id));
	return TRUE;
}

static gboolean
host_hud_rect(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	const gchar *id;
	LfUiManager *ui;
	LfUiRect rect;

	(void)scripting;
	if (!lf_script_check_arity("lf.hud.rect", n_args, 1, 1, error))
		return FALSE;
	id = lf_script_require_string("lf.hud.rect", args, 0, error);
	ui = id != NULL ? require_ui(user_data, "lf.hud.rect", error) : NULL;
	if (ui == NULL)
		return FALSE;
	if (!lf_ui_hud_pieces_get_piece_rect(ui, id, &rect))
		return TRUE;
	text = g_strdup_printf("%d,%d,%d,%d", (gint)(rect.x + 0.5f), (gint)(rect.y + 0.5f),
	                       (gint)(rect.width + 0.5f), (gint)(rect.height + 0.5f));
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* the pieces of the last layout pass that pass @laid (laid out, or dropped) */
static gboolean
list_pieces(
	gpointer       user_data,
	const gchar   *what,
	gboolean       laid,
	guint          n_args,
	GValue        *return_value,
	GError       **error
){
	g_auto(GStrv) ids = NULL;
	g_autoptr(GPtrArray) picked = NULL;
	g_autofree gchar *joined = NULL;
	LfUiManager *ui;
	LfHud *hud;
	guint i;

	hud = require_hud(user_data, what, n_args, 0, 0, error);
	ui = hud != NULL ? require_ui(user_data, what, error) : NULL;
	if (ui == NULL)
		return FALSE;
	ids = lf_hud_layout_get_pieces(lf_hud_get_layout(hud));
	picked = g_ptr_array_new();
	for (i = 0; ids[i] != NULL; i++) {
		if (laid ? lf_ui_hud_pieces_is_laid_out(ui, ids[i])
		         : lf_hud_layout_is_dropped(lf_hud_get_layout(hud), ids[i]))
			g_ptr_array_add(picked, ids[i]);
	}
	g_ptr_array_add(picked, NULL);
	joined = g_strjoinv(",", (gchar **)picked->pdata);
	lf_script_return_string(return_value, joined);
	return TRUE;
}

static gboolean
host_hud_laid_out(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return list_pieces(user_data, "lf.hud.laid_out", TRUE, n_args, return_value, error);
}

static gboolean
host_hud_dropped(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return list_pieces(user_data, "lf.hud.dropped", FALSE, n_args, return_value, error);
}

static gboolean
host_hud_edit(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	gboolean open;

	(void)scripting;
	if (!lf_script_check_arity("lf.hud.edit", n_args, 0, 1, error))
		return FALSE;
	ui = require_ui(user_data, "lf.hud.edit", error);
	if (ui == NULL)
		return FALSE;
	open = n_args == 0 || lf_script_value_is_truthy(&args[0]);
	if (open == lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HUD_LAYOUT))
		lf_script_return_boolean(return_value, TRUE);
	else if (open)
		lf_script_return_boolean(return_value, lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_HUD_LAYOUT));
	else
		lf_script_return_boolean(return_value, lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_HUD_LAYOUT));
	return TRUE;
}

static gboolean
host_hud_drag(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *id;
	LfUiManager *ui;
	gdouble dx;
	gdouble dy;

	(void)scripting;
	if (!lf_script_check_arity("lf.hud.drag", n_args, 3, 3, error))
		return FALSE;
	id = lf_script_require_string("lf.hud.drag", args, 0, error);
	if (id == NULL || !lf_script_require_number("lf.hud.drag", args, 1, &dx, error) ||
	    !lf_script_require_number("lf.hud.drag", args, 2, &dy, error))
		return FALSE;
	ui = require_ui(user_data, "lf.hud.drag", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_hud_layout_window_drag(ui, id, (gfloat)dx, (gfloat)dy));
	return TRUE;
}

static gboolean
host_hud_text_scale(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfConfig *config;
	gdouble value;

	(void)scripting;
	if (!lf_script_check_arity("lf.hud.text_scale", n_args, 0, 1, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.hud.text_scale", error);
	if (session == NULL)
		return FALSE;
	config = lf_session_get_config(session);
	if (n_args == 1) {
		if (!lf_script_require_number("lf.hud.text_scale", args, 0, &value, error))
			return FALSE;
		if (!(value >= 0.5 && value <= 3.0)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.hud.text_scale: %g is outside 0.5 .. 3", value);
			return FALSE;
		}
		g_object_set(config, "ui-hud-text-scale", value, NULL);
	}
	g_object_get(config, "ui-hud-text-scale", &value, NULL);
	lf_script_return_double(return_value, value);
	return TRUE;
}

/* --- the pieces --- */

static gboolean
host_hud_look(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHud *hud;

	(void)scripting;
	(void)args;
	(void)return_value;
	hud = require_hud(user_data, "lf.hud.look", n_args, 0, 0, error);
	if (hud == NULL)
		return FALSE;
	lf_hud_look(hud);
	return TRUE;
}

/* the tooltip's fields: 0 title, 1 action, 2 detail, 3 kind */
static gboolean
tooltip_field(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	GValue       *return_value,
	guint         field,
	GError      **error
){
	const LfWorldTooltip *tooltip;
	LfHud *hud;

	hud = require_hud(user_data, name, n_args, 0, 0, error);
	if (hud == NULL)
		return FALSE;
	tooltip = lf_hud_get_tooltip(hud);
	if (tooltip == NULL)
		return TRUE;
	switch (field) {
	case 0:
		lf_script_return_string(return_value, tooltip->title);
		break;
	case 1:
		lf_script_return_string(return_value, tooltip->action);
		break;
	case 2:
		lf_script_return_string(return_value, tooltip->detail);
		break;
	default:
		lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_WORLD_TOOLTIP_KIND, (gint)tooltip->kind));
		break;
	}
	return TRUE;
}

static gboolean
host_hud_tooltip(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return tooltip_field(user_data, "lf.hud.tooltip", n_args, return_value, 0, error);
}

static gboolean
host_hud_tooltip_action(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return tooltip_field(user_data, "lf.hud.tooltip_action", n_args, return_value, 1, error);
}

static gboolean
host_hud_tooltip_detail(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return tooltip_field(user_data, "lf.hud.tooltip_detail", n_args, return_value, 2, error);
}

static gboolean
host_hud_tooltip_kind(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	return tooltip_field(user_data, "lf.hud.tooltip_kind", n_args, return_value, 3, error);
}

static gboolean
host_hud_loot(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	GString *text;
	LfQuickLoot *loot;
	LfHud *hud;
	guint count;
	guint i;

	(void)scripting;
	(void)args;
	hud = require_hud(user_data, "lf.hud.loot", n_args, 0, 0, error);
	if (hud == NULL)
		return FALSE;
	loot = lf_hud_get_quick_loot(hud);
	count = lf_quick_loot_get_count(loot);
	if (count == 0)
		return TRUE;
	text = g_string_new(NULL);
	for (i = 0; i < count; i++) {
		g_autofree gchar *line = lf_quick_loot_describe_item(loot, i);

		if (i > 0)
			g_string_append_c(text, '\n');
		g_string_append(text, line != NULL ? line : "");
	}
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

static gboolean
host_hud_loot_selected(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHud *hud;

	(void)scripting;
	(void)args;
	hud = require_hud(user_data, "lf.hud.loot_selected", n_args, 0, 0, error);
	if (hud == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_quick_loot_get_selected(lf_hud_get_quick_loot(hud)) + 1);
	return TRUE;
}

static gboolean
host_hud_loot_cycle(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHud *hud;
	gdouble steps;

	(void)scripting;
	hud = require_hud(user_data, "lf.hud.loot_cycle", n_args, 1, 1, error);
	if (hud == NULL || !lf_script_require_number("lf.hud.loot_cycle", args, 0, &steps, error))
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_quick_loot_cycle(lf_hud_get_quick_loot(hud), (gint)steps) + 1);
	return TRUE;
}

static gboolean
host_hud_loot_take(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHud *hud;

	(void)scripting;
	(void)args;
	hud = require_hud(user_data, "lf.hud.loot_take", n_args, 0, 0, error);
	if (hud == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_quick_loot_take(lf_hud_get_quick_loot(hud)));
	return TRUE;
}

static gboolean
host_hud_loot_take_all(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHud *hud;

	(void)scripting;
	(void)args;
	hud = require_hud(user_data, "lf.hud.loot_take_all", n_args, 0, 0, error);
	if (hud == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_quick_loot_take_all(lf_hud_get_quick_loot(hud)));
	return TRUE;
}

static gboolean
host_hud_target(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEntity *target;
	LfHud *hud;

	(void)scripting;
	(void)args;
	hud = require_hud(user_data, "lf.hud.target", n_args, 0, 0, error);
	if (hud == NULL)
		return FALSE;
	target = lf_target_frame_get_target(lf_hud_get_target_frame(hud));
	if (target != NULL)
		lf_script_return_string(return_value, lf_entity_get_name(target));
	return TRUE;
}

static gboolean
host_hud_target_health(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHud *hud;

	(void)scripting;
	(void)args;
	hud = require_hud(user_data, "lf.hud.target_health", n_args, 0, 0, error);
	if (hud == NULL)
		return FALSE;
	lf_script_return_double(return_value, (gdouble)lf_target_frame_get_health(lf_hud_get_target_frame(hud)));
	return TRUE;
}

static gboolean
host_hud_feed(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPickupFeed *feed;
	GString *text;
	LfHud *hud;
	guint i;

	(void)scripting;
	(void)args;
	hud = require_hud(user_data, "lf.hud.feed", n_args, 0, 0, error);
	if (hud == NULL)
		return FALSE;
	feed = lf_hud_get_pickup_feed(hud);
	text = g_string_new(NULL);
	for (i = 0; i < lf_pickup_feed_get_count(feed); i++) {
		g_autofree gchar *line = lf_pickup_feed_get_line(feed, i);

		if (i > 0)
			g_string_append_c(text, '\n');
		g_string_append(text, line != NULL ? line : "");
	}
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

static gboolean
host_hud_hits(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHud *hud;

	(void)scripting;
	(void)args;
	hud = require_hud(user_data, "lf.hud.hits", n_args, 0, 0, error);
	if (hud == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_hit_numbers_get_count(lf_hud_get_hit_numbers(hud)));
	return TRUE;
}

static gboolean
host_hud_hit_text(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHud *hud;
	gdouble index;

	(void)scripting;
	hud = require_hud(user_data, "lf.hud.hit_text", n_args, 1, 1, error);
	if (hud == NULL || !lf_script_require_number("lf.hud.hit_text", args, 0, &index, error))
		return FALSE;
	if (index >= 1.0)
		lf_script_return_string(return_value,
		                        lf_hit_numbers_get_text(lf_hud_get_hit_numbers(hud), (guint)index - 1));
	return TRUE;
}

static gboolean
host_hud_flash(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHud *hud;

	(void)scripting;
	(void)args;
	hud = require_hud(user_data, "lf.hud.flash", n_args, 0, 0, error);
	if (hud == NULL)
		return FALSE;
	lf_script_return_double(return_value, (gdouble)lf_hit_numbers_get_flash(lf_hud_get_hit_numbers(hud)));
	return TRUE;
}

/* the selected mode's nick, nil for none */
static void
return_wheel_selection(
	LfHud  *hud,
	GValue *return_value
){
	gint selected;

	selected = lf_interaction_wheel_get_selected(lf_hud_get_interaction_wheel(hud));
	if (selected >= 0)
		lf_script_return_string(return_value,
		                        lf_enum_to_nick(LF_TYPE_ACTIVATION_MODE,
		                                        (gint)lf_interaction_wheel_get_mode_at((guint)selected)));
}

static gboolean
host_hud_wheel_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHud *hud;

	(void)scripting;
	(void)args;
	hud = require_hud(user_data, "lf.hud.wheel_open", n_args, 0, 0, error);
	if (hud == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_hud_open_wheel(hud));
	return TRUE;
}

static gboolean
host_hud_wheel_point(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHud *hud;
	gdouble dx;
	gdouble dy;

	(void)scripting;
	hud = require_hud(user_data, "lf.hud.wheel_point", n_args, 2, 2, error);
	if (hud == NULL || !lf_script_require_number("lf.hud.wheel_point", args, 0, &dx, error) ||
	    !lf_script_require_number("lf.hud.wheel_point", args, 1, &dy, error))
		return FALSE;
	lf_interaction_wheel_point(lf_hud_get_interaction_wheel(hud), (gfloat)dx, (gfloat)dy);
	return_wheel_selection(hud, return_value);
	return TRUE;
}

static gboolean
host_hud_wheel_step(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHud *hud;
	gdouble steps;

	(void)scripting;
	hud = require_hud(user_data, "lf.hud.wheel_step", n_args, 1, 1, error);
	if (hud == NULL || !lf_script_require_number("lf.hud.wheel_step", args, 0, &steps, error))
		return FALSE;
	lf_interaction_wheel_step(lf_hud_get_interaction_wheel(hud), (gint)steps);
	return_wheel_selection(hud, return_value);
	return TRUE;
}

static gboolean
host_hud_wheel_selected(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfHud *hud;

	(void)scripting;
	(void)args;
	hud = require_hud(user_data, "lf.hud.wheel_selected", n_args, 0, 0, error);
	if (hud == NULL)
		return FALSE;
	return_wheel_selection(hud, return_value);
	return TRUE;
}

static gboolean
host_hud_wheel_close(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfActivation *activation;
	LfSession *session;
	LfHud *hud;
	gboolean apply;

	(void)scripting;
	hud = require_hud(user_data, "lf.hud.wheel_close", n_args, 0, 1, error);
	if (hud == NULL)
		return FALSE;
	apply = n_args == 0 || lf_script_value_is_truthy(&args[0]);
	if (!lf_hud_close_wheel(hud, apply))
		return TRUE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.hud.wheel_close", error);
	activation = session != NULL ? lf_session_get_activation(session) : NULL;
	if (activation != NULL)
		lf_script_return_string(return_value,
		                        lf_enum_to_nick(LF_TYPE_ACTIVATION_MODE, (gint)lf_activation_get_mode(activation)));
	return TRUE;
}

const LfHostFunction lf_script_api_hud_functions[] = {
	{ "lf_hud_pieces", host_hud_pieces },
	{ "lf_hud_add_piece", host_hud_add_piece },
	{ "lf_hud_layout_get", host_hud_layout_get },
	{ "lf_hud_layout_set", host_hud_layout_set },
	{ "lf_hud_move", host_hud_move },
	{ "lf_hud_lock", host_hud_lock },
	{ "lf_hud_locked", host_hud_locked },
	{ "lf_hud_hide", host_hud_hide },
	{ "lf_hud_show", host_hud_show },
	{ "lf_hud_shown", host_hud_shown },
	{ "lf_hud_modified", host_hud_modified },
	{ "lf_hud_reset", host_hud_reset },
	{ "lf_hud_rect", host_hud_rect },
	{ "lf_hud_edit", host_hud_edit },
	{ "lf_hud_drag", host_hud_drag },
	{ "lf_hud_text_scale", host_hud_text_scale },
	{ "lf_hud_look", host_hud_look },
	{ "lf_hud_tooltip", host_hud_tooltip },
	{ "lf_hud_tooltip_action", host_hud_tooltip_action },
	{ "lf_hud_tooltip_detail", host_hud_tooltip_detail },
	{ "lf_hud_tooltip_kind", host_hud_tooltip_kind },
	{ "lf_hud_loot", host_hud_loot },
	{ "lf_hud_loot_selected", host_hud_loot_selected },
	{ "lf_hud_loot_cycle", host_hud_loot_cycle },
	{ "lf_hud_loot_take", host_hud_loot_take },
	{ "lf_hud_loot_take_all", host_hud_loot_take_all },
	{ "lf_hud_target", host_hud_target },
	{ "lf_hud_target_health", host_hud_target_health },
	{ "lf_hud_feed", host_hud_feed },
	{ "lf_hud_hits", host_hud_hits },
	{ "lf_hud_hit_text", host_hud_hit_text },
	{ "lf_hud_flash", host_hud_flash },
	{ "lf_hud_wheel_open", host_hud_wheel_open },
	{ "lf_hud_wheel_point", host_hud_wheel_point },
	{ "lf_hud_wheel_step", host_hud_wheel_step },
	{ "lf_hud_wheel_selected", host_hud_wheel_selected },
	{ "lf_hud_wheel_close", host_hud_wheel_close },
	/* the modern UI pass: the HUD layout's regions */
	{ "lf_hud_laid_out", host_hud_laid_out },
	{ "lf_hud_dropped", host_hud_dropped },
	{ NULL, NULL }
};

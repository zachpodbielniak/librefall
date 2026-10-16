/*
 * lf-script-api-automap.c - lf.automap.*: the dungeon and interior automap
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 automap lane, written by
 * the M6 contract from docs/design/lane-requests/automap.org).  The
 * session's #LfAutomap, and windowed the automap windows:
 *
 *   space() -> string | nil          the current space's key, nil outside
 *   segments() -> int                segments of the current space
 *   revealed() -> int                revealed segments
 *   reveal_all() -> true, hide_all() -> true
 *   entrance() -> string | nil       "x,y,z,discovered" (engine space;
 *                                    discovered 1 or 0), nil without one
 *   notes() -> string                "id:x,y,z:text" per note, separated
 *                                    by ";", in creation order
 *   add_note(text[, x, y, z]) -> int a note at the player (or the point);
 *                                    its id, 0 outside
 *   edit_note(id, text) -> bool, remove_note(id) -> bool
 *   open() -> bool, close() -> bool, is_open() -> bool
 *                                    windowed only: lf_ui_automap_toggle()
 *                                    and the windows (an error headless)
 *   click(button) -> bool            windowed only: clicks a button of the
 *                                    open map window ("Grid", "Exit", ...)
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the session's automap (after an arity check), or an error */
static LfAutomap *
require_automap(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	LfSession   **out_session,
	GError      **error
){
	LfSession *session;
	LfAutomap *automap;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	automap = lf_session_get_automap(session);
	if (automap == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the session has no automap", name);
	if (out_session != NULL)
		*out_session = session;
	return automap;
}

/* the windowed game's UI manager, or an error (headless) */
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
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the game has no UI", name);
	return ui;
}

static gboolean
host_automap_space(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAutomap *automap;

	(void)scripting;
	(void)args;
	automap = require_automap(user_data, "lf.automap.space", n_args, 0, 0, NULL, error);
	if (automap == NULL)
		return FALSE;
	if (lf_automap_get_space_key(automap) != NULL)
		lf_script_return_string(return_value, lf_automap_get_space_key(automap));
	return TRUE;
}

static gboolean
host_automap_segments(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAutomap *automap;
	LfAutomapGeometry *geometry;

	(void)scripting;
	(void)args;
	automap = require_automap(user_data, "lf.automap.segments", n_args, 0, 0, NULL, error);
	if (automap == NULL)
		return FALSE;
	geometry = lf_automap_get_geometry(automap);
	lf_script_return_int(return_value,
	                     geometry != NULL ? (gint64)lf_automap_geometry_get_segment_count(geometry)
	                                      : 0);
	return TRUE;
}

static gboolean
host_automap_revealed(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAutomap *automap;

	(void)scripting;
	(void)args;
	automap = require_automap(user_data, "lf.automap.revealed", n_args, 0, 0, NULL, error);
	if (automap == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_automap_get_revealed_count(automap));
	return TRUE;
}

static gboolean
host_automap_reveal_all(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAutomap *automap;

	(void)scripting;
	(void)args;
	automap = require_automap(user_data, "lf.automap.reveal_all", n_args, 0, 0, NULL, error);
	if (automap == NULL)
		return FALSE;
	lf_automap_reveal_all(automap);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_automap_hide_all(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAutomap *automap;

	(void)scripting;
	(void)args;
	automap = require_automap(user_data, "lf.automap.hide_all", n_args, 0, 0, NULL, error);
	if (automap == NULL)
		return FALSE;
	lf_automap_hide_all(automap);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_automap_entrance(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfAutomap *automap;
	gfloat position[3];
	gboolean discovered;

	(void)scripting;
	(void)args;
	automap = require_automap(user_data, "lf.automap.entrance", n_args, 0, 0, NULL, error);
	if (automap == NULL)
		return FALSE;
	if (!lf_automap_get_entrance(automap, position, &discovered))
		return TRUE;
	text = g_strdup_printf("%.3f,%.3f,%.3f,%d", (gdouble)position[0], (gdouble)position[1],
	                       (gdouble)position[2], discovered ? 1 : 0);
	lf_script_return_string(return_value, text);
	return TRUE;
}

static gboolean
host_automap_notes(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GString) text = NULL;
	LfAutomap *automap;
	guint i;

	(void)scripting;
	(void)args;
	automap = require_automap(user_data, "lf.automap.notes", n_args, 0, 0, NULL, error);
	if (automap == NULL)
		return FALSE;
	text = g_string_new(NULL);
	for (i = 0; i < lf_automap_get_note_count(automap); i++) {
		const gchar *note;
		gfloat position[3];
		guint id;

		note = lf_automap_get_note(automap, i, &id, position);
		g_string_append_printf(text, "%s%u:%.3f,%.3f,%.3f:%s", i > 0 ? ";" : "", id,
		                       (gdouble)position[0], (gdouble)position[1], (gdouble)position[2],
		                       note != NULL ? note : "");
	}
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

static gboolean
host_automap_add_note(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAutomap *automap;
	LfSession *session;
	const gchar *text;
	gfloat position[3];

	(void)scripting;
	automap = require_automap(user_data, "lf.automap.add_note", n_args, 1, 4, &session, error);
	if (automap == NULL)
		return FALSE;
	text = lf_script_require_string("lf.automap.add_note", args, 0, error);
	if (text == NULL)
		return FALSE;
	if (n_args == 4) {
		if (!lf_script_require_position("lf.automap.add_note", args, 1, position, error))
			return FALSE;
	} else if (n_args == 1) {
		lf_session_get_player_position(session, position);
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.automap.add_note: give a text, or a text and x, y, z");
		return FALSE;
	}
	lf_script_return_int(return_value, (gint64)lf_automap_add_note(automap, position, text));
	return TRUE;
}

/* a note id argument */
static gboolean
require_note_id(
	const gchar   *name,
	const GValue  *args,
	guint         *out,
	GError       **error
){
	gdouble number;

	if (!lf_script_require_number(name, args, 0, &number, error))
		return FALSE;
	if (number < 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: bad note id", name);
		return FALSE;
	}
	*out = (guint)number;
	return TRUE;
}

static gboolean
host_automap_edit_note(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAutomap *automap;
	const gchar *text;
	guint id;

	(void)scripting;
	automap = require_automap(user_data, "lf.automap.edit_note", n_args, 2, 2, NULL, error);
	if (automap == NULL || !require_note_id("lf.automap.edit_note", args, &id, error))
		return FALSE;
	text = lf_script_require_string("lf.automap.edit_note", args, 1, error);
	if (text == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_automap_edit_note(automap, id, text));
	return TRUE;
}

static gboolean
host_automap_remove_note(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAutomap *automap;
	guint id;

	(void)scripting;
	automap = require_automap(user_data, "lf.automap.remove_note", n_args, 1, 1, NULL, error);
	if (automap == NULL || !require_note_id("lf.automap.remove_note", args, &id, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_automap_remove_note(automap, id));
	return TRUE;
}

static gboolean
host_automap_open(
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
	if (!lf_script_check_arity("lf.automap.open", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.automap.open", error);
	if (ui == NULL)
		return FALSE;
	if (lf_ui_automap_window_is_open(ui) || lf_ui_exterior_automap_window_is_open(ui)) {
		lf_script_return_boolean(return_value, TRUE);
		return TRUE;
	}
	lf_script_return_boolean(return_value, lf_ui_windows_handle_action(ui, "automap"));
	return TRUE;
}

static gboolean
host_automap_close(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	gboolean closed;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.automap.close", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.automap.close", error);
	if (ui == NULL)
		return FALSE;
	closed = lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_AUTOMAP);
	closed |= lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_EXTERIOR_AUTOMAP);
	lf_script_return_boolean(return_value, closed);
	return TRUE;
}

static gboolean
host_automap_is_open(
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
	if (!lf_script_check_arity("lf.automap.is_open", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.automap.is_open", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_automap_window_is_open(ui) ||
	                                       lf_ui_exterior_automap_window_is_open(ui));
	return TRUE;
}

static gboolean
host_automap_click(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	const gchar *button;

	(void)scripting;
	if (!lf_script_check_arity("lf.automap.click", n_args, 1, 1, error))
		return FALSE;
	ui = require_ui(user_data, "lf.automap.click", error);
	if (ui == NULL)
		return FALSE;
	button = lf_script_require_string("lf.automap.click", args, 0, error);
	if (button == NULL)
		return FALSE;
	if (lf_ui_exterior_automap_window_is_open(ui))
		lf_script_return_boolean(return_value, lf_ui_exterior_automap_window_click(ui, button));
	else
		lf_script_return_boolean(return_value, lf_ui_automap_window_click(ui, button));
	return TRUE;
}

const LfHostFunction lf_script_api_automap_functions[] = {
	{ "lf_automap_space", host_automap_space },
	{ "lf_automap_segments", host_automap_segments },
	{ "lf_automap_revealed", host_automap_revealed },
	{ "lf_automap_reveal_all", host_automap_reveal_all },
	{ "lf_automap_hide_all", host_automap_hide_all },
	{ "lf_automap_entrance", host_automap_entrance },
	{ "lf_automap_notes", host_automap_notes },
	{ "lf_automap_add_note", host_automap_add_note },
	{ "lf_automap_edit_note", host_automap_edit_note },
	{ "lf_automap_remove_note", host_automap_remove_note },
	{ "lf_automap_open", host_automap_open },
	{ "lf_automap_close", host_automap_close },
	{ "lf_automap_is_open", host_automap_is_open },
	{ "lf_automap_click", host_automap_click },
	{ NULL, NULL }
};

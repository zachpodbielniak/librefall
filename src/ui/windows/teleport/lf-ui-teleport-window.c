/*
 * lf-ui-teleport-window.c - the Mages Guild's teleport over the travel map
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Ported from Daggerfall Unity's
 * Game/UserInterfaceWindows/DaggerfallTeleportPopUp.cs (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): TELE00I0.IMG at
 * mainPanelRect (0, 50, 171, 57) centred, the destination label in
 * (5, 15, 161, 8), Yes (4, 38, 52, 15) and No (115, 38, 52, 15);
 * TeleportAway leaves any interior, jumps to a start marker of the
 * destination and closes the travel windows.  The teleport itself is
 * LfGuildManager's (rank, discovery and the free price), so the rules
 * stay where the typed-name service had them.
 *
 * Without the art (tests, the modern skin) the buttons carry labels.
 * The view state lives on the manager as object data.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"

#define TELEPORT_STATE_KEY "lf-ui-teleport"
#define TELEPORT_ART       "classic:TELE00I0.IMG"
#define TELEPORT_Y         (50.0f)
#define TELEPORT_W         (171.0f)
#define TELEPORT_H         (57.0f)

enum {
	TP_YES,
	TP_NO
};

typedef struct {
	gint      faction_id;
	gchar    *destination;
	gint      map_x;
	gint      map_y;
} TeleportState;

static void
teleport_state_free(gpointer data)
{
	TeleportState *state;

	state = (TeleportState *)data;
	g_free(state->destination);
	g_free(state);
}

static TeleportState *
teleport_state(LfUiManager *ui)
{
	return (TeleportState *)g_object_get_data(G_OBJECT(ui), TELEPORT_STATE_KEY);
}

static void
refresh(LfUiWindows *w)
{
	TeleportState *state;
	gboolean classic;
	guint width;
	guint height;

	state = teleport_state(w->ui);
	if (state == NULL)
		return;
	classic = lf_ui_win_image_size(w, TELEPORT_ART, &width, &height);
	if (!classic) {
		LfUiFrame *art;

		art = lf_ui_win_get(w, "TeleportWindowArt", LF_TYPE_UI_TEXTURE);
		if (art != NULL)
			lf_ui_texture_set_color(LF_UI_TEXTURE(art), 0.15f, 0.12f, 0.1f, 0.95f);
	}
	lf_ui_magic_set_button_text(w, "TeleportWindowYes", classic ? NULL : "Yes");
	lf_ui_magic_set_button_text(w, "TeleportWindowNo", classic ? NULL : "No");
	lf_ui_win_set_text(w, "TeleportWindowDestination", state->destination);
}

/* the travel map's pick: this popup instead of the travel popup */
static gboolean
on_pick(
	LfUiManager *ui,
	const gchar *name,
	gint         map_x,
	gint         map_y,
	gpointer     user_data
){
	(void)user_data;
	return lf_ui_teleport_window_ask(ui, name, map_x, map_y);
}

static void
teleport_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	(void)args;
	if (id == TP_YES) {
		g_autoptr(GError) error = NULL;

		(void)lf_ui_teleport_window_confirm(w->ui, &error);
		return;
	}
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_TELEPORT);
}

static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	TeleportState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = (LfUiWindows *)user_data;
	state = teleport_state(w->ui);
	if (state != NULL)
		g_clear_pointer(&state->destination, g_free);
}

LfUiFrame *
lf_ui_teleport_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *art;
	LfUiFrame *label;
	TeleportState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_TELEPORT_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_TELEPORT_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(TeleportState, 1);
	state->faction_id = -1;
	g_object_set_data_full(G_OBJECT(ui), TELEPORT_STATE_KEY, state, teleport_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_TELEPORT_WINDOW_NAME, 0.0f, &panel, &local);
	art = NULL;
	if (panel != NULL)
		art = lf_ui_win_make(w, "Texture", "TeleportWindowArt", panel, &local);
	if (art != NULL) {
		lf_ui_frame_set_point(art, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, TELEPORT_Y);
		lf_ui_frame_set_size(art, TELEPORT_W, TELEPORT_H);
		lf_ui_texture_set_source(LF_UI_TEXTURE(art), TELEPORT_ART);
		lf_ui_frame_set_mouse_enabled(art, TRUE);
	}
	label = NULL;
	if (art != NULL)
		label = lf_ui_win_make(w, "FontString", "TeleportWindowDestination", art, &local);
	if (label != NULL) {
		lf_ui_win_place(label, 5.0f, 16.0f, 161.0f, 8.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(label), LF_UI_JUSTIFY_CENTER);
	}
	lf_ui_magic_button(w, art, "TeleportWindowYes", 4.0f, 38.0f, 52.0f, 15.0f, teleport_action, TP_YES,
	                   &local);
	lf_ui_magic_button(w, art, "TeleportWindowNo", 115.0f, 38.0f, 52.0f, 15.0f, teleport_action, TP_NO,
	                   &local);
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_TELEPORT_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_object_set_data(G_OBJECT(ui), TELEPORT_STATE_KEY, NULL);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return root;
}

gboolean
lf_ui_teleport_window_begin(
	LfUiManager  *ui,
	gint          faction_id,
	GError      **error
){
	TeleportState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	state = teleport_state(ui);
	if (state == NULL || lf_ui_windows_state_peek(ui) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "teleport: the windows are not installed");
		return FALSE;
	}
	state->faction_id = faction_id;
	if (!lf_ui_travel_map_window_set_pick_func(ui, on_pick, NULL, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "teleport: no travel map");
		return FALSE;
	}
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_TRAVEL_MAP)) {
		lf_ui_travel_map_window_set_pick_func(ui, NULL, NULL, NULL);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "teleport: the travel map did not open");
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_ui_teleport_window_ask(
	LfUiManager *ui,
	const gchar *name,
	gint         map_x,
	gint         map_y
){
	LfUiWindows *w;
	TeleportState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = teleport_state(ui);
	if (w == NULL || state == NULL)
		return FALSE;
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_TELEPORT))
		return FALSE;
	g_free(state->destination);
	state->destination = g_strdup(name);
	state->map_x = map_x;
	state->map_y = map_y;
	refresh(w);
	return TRUE;
}

const gchar *
lf_ui_teleport_window_get_destination(LfUiManager *ui)
{
	TeleportState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = teleport_state(ui);
	return state != NULL ? state->destination : NULL;
}

/* the region of the destination's pixel, for an unambiguous name */
static const gchar *
destination_region(
	LfSession *session,
	gint       map_x,
	gint       map_y
){
	LfMapsFile *maps;
	guint region;
	guint location;

	maps = lf_world_get_maps(lf_session_get_world(session));
	if (maps == NULL ||
	    !lf_maps_file_find_location_at_map_pixel(maps, map_x, map_y, &region, &location, NULL))
		return NULL;
	return lf_maps_file_get_region_name(region);
}

gboolean
lf_ui_teleport_window_confirm(
	LfUiManager  *ui,
	GError      **error
){
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *destination = NULL;
	LfUiWindows *w;
	TeleportState *state;
	LfGuildManager *guilds;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = teleport_state(ui);
	if (w == NULL || state == NULL || state->destination == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "teleport: no destination");
		return FALSE;
	}
	session = lf_ui_windows_get_session(w);
	guilds = session != NULL ? lf_session_get_guilds(session) : NULL;
	if (guilds == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "teleport: no guilds");
		return FALSE;
	}
	destination = g_strdup(state->destination);
	if (!lf_guild_manager_teleport(guilds, session, state->faction_id,
	                               destination_region(session, state->map_x, state->map_y),
	                               destination, error)) {
		lf_session_post_message(session, (*error)->message);
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_TELEPORT);
		return FALSE;
	}
	/* CloseTravelWindows: the popup, the map and the guild's window */
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_TELEPORT);
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_TRAVEL_MAP);
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_GUILD_SERVICES);
	return TRUE;
}

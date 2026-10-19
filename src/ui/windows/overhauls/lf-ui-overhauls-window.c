/*
 * lf-ui-overhauls-window.c - the Overhauls picker
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 unit U9.1.  A 320x200 panel: the title, ten pack rows a page (the
 * pack's place, id, state and what it replaces, an On / Off button and
 * the "^" / "v" order buttons), a status line, the page and close
 * buttons.  Like the mod settings window it is built the first time it
 * opens, on the windows state the game installed, so it needs no line
 * in lf_ui_windows_install().  The store comes from the game
 * (lf_ui_overhauls_window_set_store() in main.c).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define OVW_STATE_KEY "lf-ui-overhauls-window"
#define OVW_STORE_KEY "lf-ui-overhauls-store"
#define OVW_PATH_KEY  "lf-ui-overhauls-save-path"

#define ROW_TOP    (24.0f)
#define ROW_H      (14.0f)
#define BUTTON_H   (10.0f)

enum {
	ACT_TOGGLE = 0,
	ACT_UP = 100,
	ACT_DOWN = 200,
	ACT_PREVIOUS = 300,
	ACT_NEXT,
	ACT_CLOSE
};

typedef struct {
	guint  page;
	gchar *status;
	gint   back;    /* the LfUiWindowKind Close reopens, -1 none */
} OvwState;

static void
ovw_state_free(gpointer data)
{
	OvwState *state;

	state = (OvwState *)data;
	g_free(state->status);
	g_free(state);
}

static OvwState *
ovw_state(LfUiManager *ui)
{
	return (OvwState *)g_object_get_data(G_OBJECT(ui), OVW_STATE_KEY);
}

void
lf_ui_overhauls_window_set_store(
	LfUiManager *ui,
	LfOverhauls *overhauls,
	const gchar *save_path
){
	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(overhauls == NULL || LF_IS_OVERHAULS(overhauls));

	g_object_set_data_full(G_OBJECT(ui), OVW_STORE_KEY,
	                       overhauls != NULL ? g_object_ref(overhauls) : NULL, g_object_unref);
	g_object_set_data_full(G_OBJECT(ui), OVW_PATH_KEY, g_strdup(save_path), g_free);
}

LfOverhauls *
lf_ui_overhauls_window_get_store(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	return (LfOverhauls *)g_object_get_data(G_OBJECT(ui), OVW_STORE_KEY);
}

/* "1. hd-pack [on] textures, UI (42 files)" */
static gchar *
row_text(
	LfOverhauls    *store,
	LfOverhaulPack *pack,
	guint           index
){
	g_autofree gchar *what = NULL;

	what = lf_pack_contents_describe(lf_overhaul_pack_get_contents(pack));
	return g_strdup_printf("%u. %s [%s] %s", index + 1, lf_overhaul_pack_get_id(pack),
	                       lf_overhauls_is_enabled(store, lf_overhaul_pack_get_id(pack)) ? "on" : "off",
	                       what);
}

static void
set_status(
	OvwState    *state,
	const gchar *text
){
	g_free(state->status);
	state->status = g_strdup(text);
}

/* the status shown when nothing was changed yet */
static gchar *
idle_status(LfOverhauls *store)
{
	g_autofree gchar *dir = NULL;
	gboolean enabled;

	dir = lf_overhauls_get_directory(store);
	g_object_get(lf_overhauls_get_config(store), "replacements-enabled", &enabled, NULL);
	if (!enabled)
		return g_strdup("Replacements are off (replacements.enabled).");
	if (lf_overhauls_get_packs(store)->len == 0)
		return g_strdup_printf("No packs found in %s.", dir);
	return g_strdup_printf("Packs from %s; the top one wins.", dir);
}

/* --- refresh --- */

static void
refresh(LfUiWindows *w)
{
	g_autofree gchar *title = NULL;
	LfOverhauls *store;
	GPtrArray *packs;
	OvwState *state;
	guint pages;
	guint row;

	state = ovw_state(w->ui);
	store = lf_ui_overhauls_window_get_store(w->ui);
	if (state == NULL || store == NULL)
		return;
	packs = lf_overhauls_get_packs(store);

	pages = MAX(1u, (packs->len + LF_UI_OVERHAULS_WINDOW_ROWS - 1) / LF_UI_OVERHAULS_WINDOW_ROWS);
	state->page = MIN(state->page, pages - 1);
	title = pages > 1 ? g_strdup_printf("Overhauls (%u/%u)", state->page + 1, pages)
	                  : g_strdup("Overhauls");
	lf_ui_win_set_text(w, LF_UI_OVERHAULS_WINDOW_NAME "Title", title);

	for (row = 0; row < LF_UI_OVERHAULS_WINDOW_ROWS; row++) {
		g_autofree gchar *label = g_strdup_printf("%sRow%uLabel", LF_UI_OVERHAULS_WINDOW_NAME, row);
		g_autofree gchar *toggle = g_strdup_printf("%sRow%uToggle", LF_UI_OVERHAULS_WINDOW_NAME, row);
		g_autofree gchar *up = g_strdup_printf("%sRow%uUp", LF_UI_OVERHAULS_WINDOW_NAME, row);
		g_autofree gchar *down = g_strdup_printf("%sRow%uDown", LF_UI_OVERHAULS_WINDOW_NAME, row);
		g_autofree gchar *text = NULL;
		LfOverhaulPack *pack;
		LfUiFrame *button;
		guint index;

		index = state->page * LF_UI_OVERHAULS_WINDOW_ROWS + row;
		pack = index < packs->len ? (LfOverhaulPack *)g_ptr_array_index(packs, index) : NULL;
		lf_ui_win_set_shown(w, label, pack != NULL);
		lf_ui_win_set_shown(w, toggle, pack != NULL);
		lf_ui_win_set_shown(w, up, pack != NULL && index > 0);
		lf_ui_win_set_shown(w, down, pack != NULL && index + 1 < packs->len);
		if (pack == NULL)
			continue;
		text = row_text(store, pack, index);
		lf_ui_win_set_text(w, label, text);
		button = lf_ui_win_get(w, toggle, LF_TYPE_UI_BUTTON);
		if (button != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(button),
			                      lf_overhauls_is_enabled(store, lf_overhaul_pack_get_id(pack))
			                      ? "On" : "Off");
	}

	if (state->status == NULL) {
		g_autofree gchar *idle = idle_status(store);

		set_status(state, idle);
	}
	lf_ui_win_set_text(w, LF_UI_OVERHAULS_WINDOW_NAME "Status", state->status);
	lf_ui_win_set_shown(w, LF_UI_OVERHAULS_WINDOW_NAME "Previous", state->page > 0);
	lf_ui_win_set_shown(w, LF_UI_OVERHAULS_WINDOW_NAME "Next", state->page + 1 < pages);
}

/* --- clicks --- */

static void
ovw_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(GError) error = NULL;
	LfOverhauls *store;
	LfOverhaulPack *pack;
	GPtrArray *packs;
	OvwState *state;
	const gchar *pack_id;
	gboolean changed;
	guint index;

	(void)args;
	state = ovw_state(w->ui);
	store = lf_ui_overhauls_window_get_store(w->ui);
	if (state == NULL || store == NULL)
		return;
	set_status(state, NULL);

	switch (id) {
	case ACT_PREVIOUS:
		if (state->page > 0)
			state->page--;
		refresh(w);
		return;
	case ACT_NEXT:
		state->page++;
		refresh(w);
		return;
	case ACT_CLOSE:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_OVERHAULS);
		if (state->back >= 0) {
			LfUiWindowKind back = (LfUiWindowKind)state->back;

			state->back = -1;
			lf_ui_windows_open(w->ui, back);
		}
		return;
	default:
		break;
	}

	/* --- a row: on / off, up or down --- */
	packs = lf_overhauls_get_packs(store);
	index = state->page * LF_UI_OVERHAULS_WINDOW_ROWS + (guint)(id % 100);
	if (index >= packs->len)
		return;
	pack = (LfOverhaulPack *)g_ptr_array_index(packs, index);
	pack_id = lf_overhaul_pack_get_id(pack);
	if (id >= ACT_DOWN)
		changed = lf_overhauls_move(store, pack_id, 1);
	else if (id >= ACT_UP)
		changed = lf_overhauls_move(store, pack_id, -1);
	else
		changed = lf_overhauls_set_enabled(store, pack_id, !lf_overhauls_is_enabled(store, pack_id));

	if (changed) {
		const gchar *path;

		/* keep the moved pack on the page shown */
		path = (const gchar *)g_object_get_data(G_OBJECT(w->ui), OVW_PATH_KEY);
		if (!lf_overhauls_save(store, path, &error)) {
			g_autofree gchar *line = g_strdup_printf("Not saved: %s", error->message);

			g_warning("overhauls: %s", error->message);
			set_status(state, line);
		} else {
			g_autoptr(LfSession) session = NULL;
			LfVfs *vfs;

			/* G7: the pack layer is remounted at once and the textures already
			 * uploaded take the new pixels (lf_assets_reload_textures()); the UI art
			 * and the hands are decoded again at their next draw.  Models, sounds
			 * and music follow at their next load. */
			session = lf_ui_windows_get_session(w);
			vfs = session != NULL ? lf_session_get_vfs(session) : NULL;
			if (vfs != NULL) {
				lf_overhauls_apply(store, vfs);
				if (lf_session_get_assets(session) != NULL)
					lf_assets_reload_textures(lf_session_get_assets(session));
				set_status(state, "Saved and applied; the art on screen is reloaded.");
			} else {
				set_status(state, "Saved; used from the next start.");
			}
		}
	}
	refresh(w);
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	refresh(w);
	lf_ui_windows_state_unref(w);
}

/* --- building --- */

static LfUiFrame *
button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *text,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gint          id,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, BUTTON_H);
	lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	lf_ui_win_on_click(frame, w, ovw_action, id);
	return frame;
}

static LfUiFrame *
label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, 9.0f);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), LF_UI_JUSTIFY_LEFT);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 4);
	return frame;
}

/* builds the window on @w; FALSE with @error when a part fails */
static gboolean
build(
	LfUiWindows  *w,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *back;
	LfUiFrame *child;
	guint row;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_OVERHAULS_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		back = lf_ui_win_make(w, "Texture", LF_UI_OVERHAULS_WINDOW_NAME "Back", panel, &local);
		if (back != NULL) {
			lf_ui_frame_set_all_points(back, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(back), 0.09f, 0.07f, 0.06f, 0.95f);
			lf_ui_frame_set_mouse_enabled(back, FALSE);
		}
		child = label(w, panel, LF_UI_OVERHAULS_WINDOW_NAME "Title", 8.0f, 7.0f, 304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		for (row = 0; row < LF_UI_OVERHAULS_WINDOW_ROWS && local == NULL; row++) {
			g_autofree gchar *label_name = g_strdup_printf("%sRow%uLabel", LF_UI_OVERHAULS_WINDOW_NAME, row);
			g_autofree gchar *toggle = g_strdup_printf("%sRow%uToggle", LF_UI_OVERHAULS_WINDOW_NAME, row);
			g_autofree gchar *up = g_strdup_printf("%sRow%uUp", LF_UI_OVERHAULS_WINDOW_NAME, row);
			g_autofree gchar *down = g_strdup_printf("%sRow%uDown", LF_UI_OVERHAULS_WINDOW_NAME, row);
			gfloat y;

			y = ROW_TOP + ROW_H * (gfloat)row;
			label(w, panel, label_name, 8.0f, y + 1.0f, 226.0f, &local);
			button(w, panel, toggle, "", 238.0f, y, 30.0f, ACT_TOGGLE + (gint)row, &local);
			button(w, panel, up, "^", 272.0f, y, 18.0f, ACT_UP + (gint)row, &local);
			button(w, panel, down, "v", 294.0f, y, 18.0f, ACT_DOWN + (gint)row, &local);
		}
		child = label(w, panel, LF_UI_OVERHAULS_WINDOW_NAME "Status", 8.0f, 168.0f, 304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.72f, 0.64f, 1.0f);
		button(w, panel, LF_UI_OVERHAULS_WINDOW_NAME "Previous", "Previous", 8.0f, 183.0f, 52.0f,
		       ACT_PREVIOUS, &local);
		button(w, panel, LF_UI_OVERHAULS_WINDOW_NAME "Next", "Next", 64.0f, 183.0f, 52.0f, ACT_NEXT,
		       &local);
		button(w, panel, LF_UI_OVERHAULS_WINDOW_NAME "Close", "Close", 260.0f, 183.0f, 52.0f,
		       ACT_CLOSE, &local);
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_OVERHAULS_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the Overhauls window was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

/* --- entry points --- */

/* opens the picker; @back is the window Close reopens, -1 none */
static gboolean
open_picker(
	LfUiManager *ui,
	gint         back
){
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;
	OvwState *state;

	w = lf_ui_windows_state_peek(ui);
	if (lf_ui_overhauls_window_get_store(ui) == NULL || w == NULL)
		return FALSE;

	/* --- built on first use --- */
	if (lf_ui_manager_get_frame(ui, LF_UI_OVERHAULS_WINDOW_NAME) == NULL && !build(w, &error)) {
		g_warning("overhauls window: %s", error->message);
		return FALSE;
	}
	state = ovw_state(ui);
	if (state == NULL) {
		state = g_new0(OvwState, 1);
		g_object_set_data_full(G_OBJECT(ui), OVW_STATE_KEY, state, ovw_state_free);
	}
	state->page = 0;
	state->back = back;
	set_status(state, NULL);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_OVERHAULS)) {
		refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_OVERHAULS);
}

gboolean
lf_ui_overhauls_window_open(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	return open_picker(ui, -1);
}

gboolean
lf_ui_overhauls_window_open_from(
	LfUiManager    *ui,
	LfUiWindowKind  back
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	return open_picker(ui, (gint)back);
}

gboolean
lf_ui_overhauls_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_OVERHAULS))
		return FALSE;
	full = g_strconcat(LF_UI_OVERHAULS_WINDOW_NAME, part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}

gchar *
lf_ui_overhauls_window_get_row(
	LfUiManager *ui,
	guint        row
){
	LfOverhauls *store;
	GPtrArray *packs;
	OvwState *state;
	guint index;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = ovw_state(ui);
	store = lf_ui_overhauls_window_get_store(ui);
	if (state == NULL || store == NULL || row >= LF_UI_OVERHAULS_WINDOW_ROWS ||
	    !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_OVERHAULS))
		return NULL;
	packs = lf_overhauls_get_packs(store);
	index = state->page * LF_UI_OVERHAULS_WINDOW_ROWS + row;
	if (index >= packs->len)
		return NULL;
	return row_text(store, (LfOverhaulPack *)g_ptr_array_index(packs, index), index);
}

const gchar *
lf_ui_overhauls_window_get_status(LfUiManager *ui)
{
	OvwState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = ovw_state(ui);
	if (state == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_OVERHAULS))
		return NULL;
	return state->status;
}

/*
 * lf-ui-save-window.c - the save/load window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One frame tree for both modes (LF_UI_WINDOW_KIND_SAVE and _LOAD): a
 * name field, the slot list from lf_save_game_list_slots() (newest
 * first), the selected slot's details, a status line, Save/Load, Delete
 * (with a confirmation) and Cancel.  Saving over an existing slot asks
 * first.  The layout (280x170 panel, list, details and button
 * rectangles, colours) is Daggerfall Unity's
 * DaggerfallUnitySaveGameWindow (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity),
 * without its character folders.  M8 (U8.6): the selected slot's
 * thumbnail (`<slot>.png`, written by the windowed game on every save)
 * shows in the details as "SaveLoadWindowThumbnail".  See
 * docs/ui/windows.org and docs/frontend/screenshots.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define SAVE_MAIN_W        (280.0f)
#define SAVE_MAIN_H        (170.0f)
#define SAVE_ROW_H         (8.0f)
#define SAVE_NAME_MAX      (64)
#define SAVE_STATUS_W      (166.0f)

enum {
	SAVE_GO,
	SAVE_CANCEL,
	SAVE_DELETE,
	SAVE_SCROLL_UP,
	SAVE_SCROLL_DOWN,
	SAVE_CONFIRM_YES,
	SAVE_CONFIRM_NO,
	SAVE_FOCUS,
	SAVE_ROW0   /* + row */
};

/* DaggerfallUnitySaveGameWindow colours */
static const gfloat main_color[4]   = { 0.0f, 0.0f, 0.0f, 1.0f };
static const gfloat name_color[4]   = { 0.2f, 0.2f, 0.2f, 1.0f };
static const gfloat go_color[4]     = { 0.0f, 0.5f, 0.0f, 0.4f };
static const gfloat cancel_color[4] = { 0.7f, 0.0f, 0.0f, 0.4f };
static const gfloat list_color[4]   = { 0.1f, 0.1f, 0.1f, 0.4f };
static const gfloat select_color[4] = { 0.0f, 0.3f, 0.6f, 0.6f };

static void
set_status(
	LfUiWindows *w,
	const gchar *text
){
	g_free(w->status);
	w->status = g_strdup(text);
}

/* the selected slot, or NULL */
static const LfSaveSlotInfo *
selected_slot(LfUiWindows *w)
{
	if (w->slots == NULL || w->slot_selected < 0 || (guint)w->slot_selected >= w->slots->len)
		return NULL;
	return (const LfSaveSlotInfo *)g_ptr_array_index(w->slots, (guint)w->slot_selected);
}

/* classic game time as "3E 405, month 6 day 12, 13:05" (numbers only) */
static gchar *
format_game_time(gint64 seconds)
{
	g_autoptr(LfWorldTime) time = NULL;

	time = lf_world_time_new();
	lf_world_time_from_seconds(time, seconds > 0 ? (guint64)seconds : 0);
	return g_strdup_printf(LF_TR("3E %d, month %d day %d, %02d:%02d"),
	                       lf_world_time_get_year(time), lf_world_time_get_month(time) + 1,
	                       lf_world_time_get_day(time) + 1, lf_world_time_get_hour(time),
	                       lf_world_time_get_minute(time));
}

static gchar *
format_real_time(gint64 microseconds)
{
	g_autoptr(GDateTime) utc = NULL;
	g_autoptr(GDateTime) local = NULL;

	utc = g_date_time_new_from_unix_utc(microseconds / G_USEC_PER_SEC);
	if (utc == NULL)
		return g_strdup("?");
	local = g_date_time_to_local(utc);
	return g_date_time_format(local != NULL ? local : utc, "%Y-%m-%d %H:%M");
}

void
lf_ui_save_window_refresh(LfUiWindows *w)
{
	const LfSaveSlotInfo *slot;
	LfUiFrame *highlight;
	LfUiFrame *button;
	g_autofree gchar *name_line = NULL;
	guint count;
	guint i;

	lf_ui_win_set_text(w, "SaveLoadWindowPrompt", w->save_mode ? LF_N("Save Game") : LF_N("Load Game"));
	button = lf_ui_win_get(w, "SaveLoadWindowGo", LF_TYPE_UI_BUTTON);
	if (button != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(button), w->save_mode ? LF_N("Save") : LF_N("Load"));

	/* the name field only matters when saving; a caret shows it takes keys */
	lf_ui_win_set_shown(w, "SaveLoadWindowNameBackground", w->save_mode);
	name_line = g_strdup_printf("%s_", w->typed->str);
	lf_ui_win_set_text(w, "SaveLoadWindowNameText", w->save_mode ? name_line : NULL);

	/* rows */
	count = w->slots != NULL ? w->slots->len : 0;
	if (w->slot_scroll > 0 && w->slot_scroll + LF_UI_WIN_SLOT_ROWS > count)
		w->slot_scroll = count > LF_UI_WIN_SLOT_ROWS ? count - LF_UI_WIN_SLOT_ROWS : 0;
	highlight = lf_ui_win_get(w, "SaveLoadWindowSlotHighlight", LF_TYPE_UI_TEXTURE);
	if (highlight != NULL)
		lf_ui_frame_hide(highlight);
	for (i = 0; i < LF_UI_WIN_SLOT_ROWS; i++) {
		guint index;

		index = w->slot_scroll + i;
		button = lf_ui_win_getf(w, LF_TYPE_UI_BUTTON, "SaveLoadWindowSlot%u", i);
		if (button == NULL)
			continue;
		if (index >= count) {
			lf_ui_button_set_text(LF_UI_BUTTON(button), NULL);
			lf_ui_frame_hide(button);
			continue;
		}
		slot = (const LfSaveSlotInfo *)g_ptr_array_index(w->slots, index);
		lf_ui_button_set_text(LF_UI_BUTTON(button),
		                      slot->description != NULL ? slot->description : slot->slot);
		if (lf_ui_button_get_font_string(LF_UI_BUTTON(button)) != NULL)
			lf_ui_font_string_set_justify(lf_ui_button_get_font_string(LF_UI_BUTTON(button)),
			                              LF_UI_JUSTIFY_LEFT);
		lf_ui_frame_show(button);
		if (highlight != NULL && (gint)index == w->slot_selected) {
			lf_ui_win_place(highlight, 2.0f, 2.0f + SAVE_ROW_H * (gfloat)i, 91.0f, SAVE_ROW_H);
			lf_ui_frame_show(highlight);
		}
	}
	lf_ui_win_set_shown(w, "SaveLoadWindowScrollUp", w->slot_scroll > 0);
	lf_ui_win_set_shown(w, "SaveLoadWindowScrollDown",
	                    w->slot_scroll + LF_UI_WIN_SLOT_ROWS < count);

	/* details of the selection */
	slot = selected_slot(w);
	if (slot != NULL) {
		g_autoptr(LfSession) session = lf_ui_windows_get_session(w);
		LfSaveGame *save = session != NULL ? lf_session_get_save_game(session) : NULL;
		g_autofree gchar *thumb = save != NULL ?
		                          lf_save_thumbnail_path(lf_save_game_get_directory(save), slot->slot) : NULL;
		g_autofree gchar *source = NULL;

		/* M8 (U8.6): the thumbnail beside the slot, when there is one */
		if (thumb != NULL && g_file_test(thumb, G_FILE_TEST_IS_REGULAR))
			source = g_strdup_printf("file:%s", thumb);
		lf_ui_win_set_source(w, "SaveLoadWindowThumbnail", source);
		lf_ui_win_set_shown(w, "SaveLoadWindowThumbnail", source != NULL);
	}
	if (slot != NULL) {
		g_autofree gchar *who = NULL;
		g_autofree gchar *game = NULL;
		g_autofree gchar *real = NULL;

		who = g_strdup_printf(LF_TR("%s, level %d"), slot->character_name != NULL ?
		                      slot->character_name : "?", slot->level);
		game = format_game_time(slot->game_time);
		real = format_real_time(slot->real_time);
		lf_ui_win_set_text(w, "SaveLoadWindowDetail1", who);
		lf_ui_win_set_text(w, "SaveLoadWindowDetail2", slot->location_name);
		lf_ui_win_set_text(w, "SaveLoadWindowDetail3", game);
		lf_ui_win_set_text(w, "SaveLoadWindowDetail4", real);
	} else {
		lf_ui_win_set_shown(w, "SaveLoadWindowThumbnail", FALSE);
		lf_ui_win_set_text(w, "SaveLoadWindowDetail1", count == 0 ? LF_N("No saved games.") : NULL);
		lf_ui_win_set_text(w, "SaveLoadWindowDetail2", NULL);
		lf_ui_win_set_text(w, "SaveLoadWindowDetail3", NULL);
		lf_ui_win_set_text(w, "SaveLoadWindowDetail4", NULL);
	}
	button = lf_ui_win_get(w, "SaveLoadWindowDelete", LF_TYPE_UI_BUTTON);
	if (button != NULL)
		lf_ui_button_set_enabled(LF_UI_BUTTON(button), slot != NULL);
	/* DFU greys the delete button until a save is selected */
	{
		LfUiFrame *back;
		const gfloat *color;

		back = lf_ui_win_get(w, "SaveLoadWindowDeleteBackground", LF_TYPE_UI_TEXTURE);
		color = slot != NULL ? cancel_color : name_color;
		if (back != NULL)
			lf_ui_texture_set_color(LF_UI_TEXTURE(back), color[0], color[1], color[2], color[3]);
	}

	{
		g_autofree gchar *status = lf_ui_win_wrap(w, w->status, SAVE_STATUS_W);

		lf_ui_win_set_text(w, "SaveLoadWindowStatus", status);
	}

	/* confirmation */
	lf_ui_win_set_shown(w, "SaveLoadWindowConfirm", w->confirm != LF_UI_WIN_CONFIRM_NONE);
	if (w->confirm == LF_UI_WIN_CONFIRM_DELETE)
		lf_ui_win_set_text(w, "SaveLoadWindowConfirmText", LF_N("Delete this save?"));
	else if (w->confirm == LF_UI_WIN_CONFIRM_OVERWRITE)
		lf_ui_win_set_text(w, "SaveLoadWindowConfirmText", LF_N("Overwrite this save?"));
}

void
lf_ui_save_window_reload(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfSaveGame *saves;

	g_clear_pointer(&w->slots, g_ptr_array_unref);
	w->slot_selected = -1;
	w->slot_scroll = 0;
	w->confirm = LF_UI_WIN_CONFIRM_NONE;
	g_string_truncate(w->typed, 0);
	set_status(w, NULL);

	session = lf_ui_windows_get_session(w);
	saves = session != NULL ? lf_session_get_save_game(session) : NULL;
	if (saves != NULL)
		w->slots = lf_save_game_list_slots(saves, &error);
	if (w->slots == NULL) {
		w->slots = g_ptr_array_new_with_free_func((GDestroyNotify)lf_save_slot_info_free);
		if (error != NULL)
			set_status(w, error->message);
	}
	lf_ui_save_window_refresh(w);
}

/*
 * slot_from_name:
 * A slot (file) name from a typed description: ASCII letters and
 * digits lower-cased, '-' and '_' kept, anything else one '-'; at most
 * 64 characters.  Empty results become "save".
 */
static gchar *
slot_from_name(const gchar *name)
{
	GString *out;
	const gchar *p;

	out = g_string_new(NULL);
	for (p = name; *p != '\0' && out->len < SAVE_NAME_MAX; p++) {
		gchar c;

		c = *p;
		if (g_ascii_isalnum(c))
			g_string_append_c(out, g_ascii_tolower(c));
		else if (c == '-' || c == '_')
			g_string_append_c(out, c);
		else if (out->len > 0 && out->str[out->len - 1] != '-')
			g_string_append_c(out, '-');
	}
	while (out->len > 0 && out->str[out->len - 1] == '-')
		g_string_truncate(out, out->len - 1);
	if (out->len == 0)
		g_string_append(out, "save");
	return g_string_free(out, FALSE);
}

/* the existing slot whose description or name is @name, or -1 */
static gint
find_slot(
	LfUiWindows *w,
	const gchar *description,
	const gchar *slot_name
){
	guint i;

	for (i = 0; w->slots != NULL && i < w->slots->len; i++) {
		const LfSaveSlotInfo *slot;

		slot = (const LfSaveSlotInfo *)g_ptr_array_index(w->slots, i);
		if (g_strcmp0(slot->description, description) == 0 ||
		    g_strcmp0(slot->slot, slot_name) == 0)
			return (gint)i;
	}
	return -1;
}

/* the description being saved: the typed text, or "Save N" */
static gchar *
save_description(LfUiWindows *w)
{
	g_autofree gchar *typed = NULL;

	typed = g_strstrip(g_strdup(w->typed->str));
	if (typed[0] != '\0')
		return g_steal_pointer(&typed);
	return g_strdup_printf("Save %u", (w->slots != NULL ? w->slots->len : 0) + 1);
}

/* closes every window (a load replaced the game) */
static void
close_all(LfUiWindows *w)
{
	while (w->stack->len > 0) {
		LfUiWindowKind top;

		top = g_array_index(w->stack, LfUiWindowKind, w->stack->len - 1);
		if (!lf_ui_windows_close(w->ui, top))
			g_array_remove_index(w->stack, w->stack->len - 1);
	}
}

static void
do_save(
	LfUiWindows *w,
	gboolean     confirmed
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *description = NULL;
	g_autofree gchar *slot = NULL;
	LfSaveGame *saves;
	gint existing;

	session = lf_ui_windows_get_session(w);
	saves = session != NULL ? lf_session_get_save_game(session) : NULL;
	if (saves == NULL) {
		set_status(w, LF_N("There is no game to save."));
		return;
	}
	description = save_description(w);
	slot = slot_from_name(description);
	existing = find_slot(w, description, slot);
	if (existing >= 0) {
		const LfSaveSlotInfo *info;

		info = (const LfSaveSlotInfo *)g_ptr_array_index(w->slots, (guint)existing);
		/* never overwrite the quick or auto slot from here */
		if (info->kind != LF_SAVE_KIND_MANUAL) {
			g_free(slot);
			slot = g_strdup_printf("%s-1", info->slot);
		} else {
			if (!confirmed) {
				w->slot_selected = existing;
				w->confirm = LF_UI_WIN_CONFIRM_OVERWRITE;
				return;
			}
			g_free(slot);
			slot = g_strdup(info->slot);
		}
	}
	if (!lf_save_game_save(saves, slot, LF_SAVE_KIND_MANUAL, description, &error)) {
		set_status(w, error->message);
		return;
	}
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_SAVE);
	lf_session_post_message(session, LF_N("Game saved."));
}

static void
do_load(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *slot_name = NULL;
	const LfSaveSlotInfo *slot;
	LfSaveGame *saves;

	slot = selected_slot(w);
	if (slot == NULL) {
		set_status(w, LF_N("Select a saved game first."));
		return;
	}
	session = lf_ui_windows_get_session(w);
	saves = session != NULL ? lf_session_get_save_game(session) : NULL;
	if (saves == NULL) {
		set_status(w, LF_N("There is no game to load into."));
		return;
	}
	slot_name = g_strdup(slot->slot);
	if (!lf_save_game_load(saves, slot_name, &error)) {
		set_status(w, error->message);
		return;
	}
	close_all(w);
}

static void
do_delete(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *slot_name = NULL;
	const LfSaveSlotInfo *slot;
	LfSaveGame *saves;

	slot = selected_slot(w);
	session = lf_ui_windows_get_session(w);
	saves = session != NULL ? lf_session_get_save_game(session) : NULL;
	if (slot == NULL || saves == NULL)
		return;
	slot_name = g_strdup(slot->slot);
	if (!lf_save_game_delete_slot(saves, slot_name, &error)) {
		set_status(w, error->message);
		return;
	}
	lf_ui_save_window_reload(w);
}

static void
save_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	LfUiWinConfirm confirm;

	(void)args;
	/* the confirmation is modal */
	if (w->confirm != LF_UI_WIN_CONFIRM_NONE && id != SAVE_CONFIRM_YES && id != SAVE_CONFIRM_NO)
		return;

	switch (id) {
	case SAVE_GO:
		if (w->save_mode)
			do_save(w, FALSE);
		else
			do_load(w);
		break;
	case SAVE_CANCEL:
		lf_ui_windows_close(w->ui, w->save_mode ? LF_UI_WINDOW_KIND_SAVE : LF_UI_WINDOW_KIND_LOAD);
		return;
	case SAVE_DELETE:
		if (selected_slot(w) != NULL)
			w->confirm = LF_UI_WIN_CONFIRM_DELETE;
		break;
	case SAVE_SCROLL_UP:
		if (w->slot_scroll > 0)
			w->slot_scroll--;
		break;
	case SAVE_SCROLL_DOWN:
		if (w->slots != NULL && w->slot_scroll + LF_UI_WIN_SLOT_ROWS < w->slots->len)
			w->slot_scroll++;
		break;
	case SAVE_CONFIRM_YES:
		confirm = w->confirm;
		w->confirm = LF_UI_WIN_CONFIRM_NONE;
		if (confirm == LF_UI_WIN_CONFIRM_DELETE)
			do_delete(w);
		else if (confirm == LF_UI_WIN_CONFIRM_OVERWRITE)
			do_save(w, TRUE);
		break;
	case SAVE_CONFIRM_NO:
		w->confirm = LF_UI_WIN_CONFIRM_NONE;
		break;
	case SAVE_FOCUS:
		break;
	default:
		if (id >= SAVE_ROW0) {
			const LfSaveSlotInfo *slot;
			guint index;

			index = w->slot_scroll + (guint)(id - SAVE_ROW0);
			if (w->slots == NULL || index >= w->slots->len)
				break;
			w->slot_selected = (gint)index;
			slot = selected_slot(w);
			/* saving: the picked slot's name is the one saved over */
			if (w->save_mode) {
				g_string_assign(w->typed, slot->description != NULL ?
				                slot->description : slot->slot);
			}
		}
		break;
	}
	/* the window may have closed (a load, a save) */
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_SAVE) ||
	    lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_LOAD))
		lf_ui_save_window_refresh(w);
}

/*
 * name_on_key:
 * Typing into the name field (focused by a click): key names of the
 * `input:` configuration.  Letters and digits as named, Space, Minus;
 * Backspace deletes, Enter saves, Escape closes the window (the focused
 * field takes Escape before the window routing does).
 */
static void
name_on_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	const gchar *key;
	gunichar c;

	(void)frame;
	(void)slot;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	key = args != NULL ? lf_hook_event_get_string(args, "key") : NULL;
	if (key == NULL) {
		lf_ui_windows_state_unref(w);
		return;
	}
	c = 0;
	if (g_utf8_strlen(key, -1) == 1 && g_unichar_isprint(g_utf8_get_char(key)))
		c = g_utf8_get_char(key);
	else if (g_ascii_strcasecmp(key, "Space") == 0)
		c = ' ';
	else if (g_ascii_strcasecmp(key, "Minus") == 0)
		c = '-';

	if (g_ascii_strcasecmp(key, "Escape") == 0) {
		if (w->confirm != LF_UI_WIN_CONFIRM_NONE)
			w->confirm = LF_UI_WIN_CONFIRM_NONE;
		else
			lf_ui_windows_close(w->ui, w->save_mode ? LF_UI_WINDOW_KIND_SAVE
			                                         : LF_UI_WINDOW_KIND_LOAD);
	} else if (g_ascii_strcasecmp(key, "Backspace") == 0) {
		if (w->typed->len > 0) {
			const gchar *last;

			last = g_utf8_find_prev_char(w->typed->str, w->typed->str + w->typed->len);
			g_string_truncate(w->typed, last != NULL ? (gsize)(last - w->typed->str) : 0);
		}
	} else if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0) {
		save_action(w, SAVE_GO, NULL);
		lf_ui_windows_state_unref(w);
		return;
	} else if (c != 0 && w->save_mode && g_utf8_strlen(w->typed->str, -1) < SAVE_NAME_MAX) {
		g_string_append_unichar(w->typed, c);
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_SAVE) ||
	    lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_LOAD))
		lf_ui_save_window_refresh(w);
	lf_ui_windows_state_unref(w);
}

/* a solid-colour panel */
static LfUiFrame *
fill(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	const gfloat *color,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Texture", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	lf_ui_texture_set_color(LF_UI_TEXTURE(frame), color[0], color[1], color[2], color[3]);
	return frame;
}

/* a labelled button over a coloured panel */
static LfUiFrame *
button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *label,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	const gfloat *color,
	gint          id,
	GError      **error
){
	g_autofree gchar *background = NULL;
	LfUiFrame *frame;
	LfUiFrame *back;
	LfUiFontString *text;

	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	/* the colour panel is the button's child: it hides with the button */
	if (color != NULL) {
		background = g_strdup_printf("%sBackground", name);
		back = fill(w, frame, background, 0.0f, 0.0f, width, height, color, error);
		if (back != NULL)
			lf_ui_frame_set_all_points(back, NULL);
	}
	if (label != NULL) {
		lf_ui_button_set_text(LF_UI_BUTTON(frame), label);
		text = lf_ui_button_get_font_string(LF_UI_BUTTON(frame));
		if (text != NULL) {
			/* centred over the panel (DFU button labels) */
			lf_ui_frame_clear_all_points(LF_UI_FRAME(text));
			lf_ui_frame_set_point(LF_UI_FRAME(text), LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER,
			                      0.0f, 0.0f);
			lf_ui_frame_set_level(LF_UI_FRAME(text), lf_ui_frame_get_level(frame) + 2);
		}
	}
	lf_ui_win_on_click(frame, w, save_action, id);
	return frame;
}

static LfUiFrame *
label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_frame_set_point(frame, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, x, y);
	return frame;
}

/*
 * lf_ui_save_window_create:
 * SaveLoadWindow > SaveLoadWindowPanel (320x200) > SaveLoadWindowMain
 * (280x170, centred) with the parts at DFU's positions.
 */
LfUiFrame *
lf_ui_save_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *main_panel;
	LfUiFrame *list;
	LfUiFrame *name;
	LfUiFrame *box;
	LfUiFrame *frame;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_SAVE_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the save window (%s) already exists",
		            LF_UI_SAVE_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_SAVE_WINDOW_NAME, 0.5f, &panel, &local);
	main_panel = lf_ui_win_make(w, "Texture", "SaveLoadWindowMain", panel, &local);
	if (main_panel != NULL) {
		lf_ui_frame_set_point(main_panel, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
		lf_ui_frame_set_size(main_panel, SAVE_MAIN_W, SAVE_MAIN_H);
		lf_ui_texture_set_color(LF_UI_TEXTURE(main_panel), main_color[0], main_color[1],
		                        main_color[2], main_color[3]);
	}

	label(w, main_panel, "SaveLoadWindowPrompt", 4.0f, 4.0f, &local);

	/* the name field: a keyboard-enabled frame over a grey panel */
	fill(w, main_panel, "SaveLoadWindowNameBackground", 4.0f, 12.0f, 272.0f, 9.0f, name_color, &local);
	name = lf_ui_win_make(w, "Frame", "SaveLoadWindowName", main_panel, &local);
	if (name != NULL) {
		lf_ui_win_place(name, 4.0f, 12.0f, 272.0f, 9.0f);
		lf_ui_frame_set_keyboard_enabled(name, TRUE);
		lf_ui_win_on_click(name, w, save_action, SAVE_FOCUS);
		lf_ui_frame_set_script(name, LF_UI_SCRIPT_ON_KEY_DOWN, name_on_key,
		                       lf_ui_windows_state_ref(w), lf_ui_windows_state_unref);
	}
	label(w, name, "SaveLoadWindowNameText", 2.0f, 1.0f, &local);

	/* the slot list */
	list = fill(w, main_panel, "SaveLoadWindowList", 4.0f, 25.0f, 100.0f, 141.0f, list_color, &local);
	fill(w, list, "SaveLoadWindowSlotHighlight", 2.0f, 2.0f, 91.0f, SAVE_ROW_H, select_color,
	     &local);
	for (i = 0; i < LF_UI_WIN_SLOT_ROWS; i++) {
		g_autofree gchar *row = NULL;

		row = g_strdup_printf("SaveLoadWindowSlot%u", i);
		frame = button(w, list, row, NULL, 2.0f, 2.0f + SAVE_ROW_H * (gfloat)i, 91.0f,
		               SAVE_ROW_H, NULL, SAVE_ROW0 + (gint)i, &local);
		if (frame != NULL)
			lf_ui_frame_hide(frame);
	}
	button(w, list, "SaveLoadWindowScrollUp", "-", 94.0f, 2.0f, 5.0f, 10.0f, name_color,
	       SAVE_SCROLL_UP, &local);
	button(w, list, "SaveLoadWindowScrollDown", "+", 94.0f, 121.0f, 5.0f, 10.0f, name_color,
	       SAVE_SCROLL_DOWN, &local);
	button(w, list, "SaveLoadWindowDelete", LF_N("Delete"), 51.0f, 132.0f, 48.0f, 8.0f,
	       cancel_color, SAVE_DELETE, &local);

	/* details of the selection and the status line */
	frame = fill(w, main_panel, "SaveLoadWindowDetails", 108.0f, 25.0f, 168.0f, 95.0f, list_color,
	             &local);
	for (i = 0; i < 4; i++) {
		g_autofree gchar *line = NULL;

		line = g_strdup_printf("SaveLoadWindowDetail%u", i + 1);
		label(w, frame, line, 3.0f, 3.0f + 10.0f * (gfloat)i, &local);
	}
	/* M8 (U8.6): the slot's thumbnail at 16:10 under the lines */
	{
		LfUiFrame *thumb;

		thumb = lf_ui_win_make(w, "Texture", "SaveLoadWindowThumbnail", frame, &local);
		if (thumb != NULL) {
			lf_ui_win_place(thumb, 84.0f, 43.0f, 80.0f, 50.0f);
			lf_ui_frame_set_mouse_enabled(thumb, FALSE);
			lf_ui_frame_hide(thumb);
		}
	}
	label(w, main_panel, "SaveLoadWindowStatus", 108.0f, 124.0f, &local);

	button(w, main_panel, "SaveLoadWindowGo", LF_N("Save"), 108.0f, 150.0f, 40.0f, 16.0f, go_color,
	       SAVE_GO, &local);
	button(w, main_panel, "SaveLoadWindowCancel", LF_N("Cancel"), 236.0f, 150.0f, 40.0f, 16.0f,
	       cancel_color, SAVE_CANCEL, &local);

	/* the confirmation box over everything */
	box = fill(w, main_panel, "SaveLoadWindowConfirm", 70.0f, 60.0f, 140.0f, 40.0f, main_color, &local);
	if (box != NULL) {
		lf_ui_frame_set_level(box, lf_ui_frame_get_level(main_panel) + 10);
		lf_ui_frame_set_mouse_enabled(box, TRUE);
		lf_ui_frame_hide(box);
	}
	frame = label(w, box, "SaveLoadWindowConfirmText", 0.0f, 6.0f, &local);
	if (frame != NULL) {
		lf_ui_frame_clear_all_points(frame);
		lf_ui_frame_set_point(frame, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 6.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), LF_UI_JUSTIFY_CENTER);
	}
	button(w, box, "SaveLoadWindowConfirmYes", LF_N("Yes"), 20.0f, 22.0f, 40.0f, 12.0f, go_color,
	       SAVE_CONFIRM_YES, &local);
	button(w, box, "SaveLoadWindowConfirmNo", LF_N("No"), 80.0f, 22.0f, 40.0f, 12.0f, cancel_color,
	       SAVE_CONFIRM_NO, &local);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_SAVE_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	if (w->slots == NULL)
		w->slots = g_ptr_array_new_with_free_func((GDestroyNotify)lf_save_slot_info_free);
	lf_ui_save_window_refresh(w);
	return root;
}

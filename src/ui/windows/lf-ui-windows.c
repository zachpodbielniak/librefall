/*
 * lf-ui-windows.c - the built-in M3 windows and their routing
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The shared state of the windows (lf-ui-windows-private.h), the frame
 * helpers every window builds with, installation (all windows plus the
 * session signals and the inventory-changed hook) and the routing of
 * the window keys.  Window behaviour follows Daggerfall Unity's
 * DaggerfallUI window stack (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity):
 * one window on top, Escape closes it, the inventory key toggles the
 * inventory, nothing reaches the game while the death screen shows.
 * See docs/ui/windows.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/guidance/lf-ui-guidance-private.h"
#include "ui/windows/guild/lf-ui-guild-window-private.h"

#include <stdarg.h>
#include <string.h>

#define WINDOWS_STATE_KEY "lf-ui-windows-state"

/* windows open above each other; levels grow so the newest is on top */
#define WINDOWS_BASE_LEVEL (10)

/*
 * the level step between stacked windows: a window raises inner frames
 * (boxes, popups, pickers) up to a few dozen levels above its root, and
 * all window roots share the fullscreen stratum, so the next window
 * must start above the deepest of them (a message box left open under
 * the trade window drew over its lists with a step of one)
 */
#define WINDOWS_LEVEL_STRIDE (100)

/* --- state --- */

static void
inventory_view_clear(LfUiWinInventory *view)
{
	g_clear_pointer(&view->local, g_ptr_array_unref);
	g_clear_pointer(&view->remote, g_ptr_array_unref);
	g_clear_pointer(&view->info, g_free);
	g_clear_object(&view->info_item);
}

/* drops the signal and hook connections (the manager is going) */
static void
disconnect_all(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfHookBus) hooks = NULL;

	session = (LfSession *)g_weak_ref_get(&w->session);
	if (session != NULL) {
		if (w->container_id != 0 && g_signal_handler_is_connected(session, w->container_id))
			g_signal_handler_disconnect(session, w->container_id);
		if (w->died_id != 0 && g_signal_handler_is_connected(session, w->died_id))
			g_signal_handler_disconnect(session, w->died_id);
	}
	w->container_id = 0;
	w->died_id = 0;

	hooks = (LfHookBus *)g_weak_ref_get(&w->hooks);
	if (hooks != NULL && w->inventory_hook != 0)
		lf_hook_bus_disconnect(hooks, w->inventory_hook);
	w->inventory_hook = 0;
}

LfUiWindows *
lf_ui_windows_state_ref(LfUiWindows *w)
{
	w->ref_count++;
	return w;
}

void
lf_ui_windows_state_unref(gpointer data)
{
	LfUiWindows *w;

	w = (LfUiWindows *)data;
	if (--w->ref_count > 0)
		return;
	disconnect_all(w);
	g_weak_ref_clear(&w->session);
	g_weak_ref_clear(&w->hooks);
	g_weak_ref_clear(&w->front_end);
	g_array_unref(w->stack);
	inventory_view_clear(&w->inv[0]);
	inventory_view_clear(&w->inv[1]);
	g_clear_object(&w->loot);
	g_clear_pointer(&w->slots, g_ptr_array_unref);
	g_string_free(w->typed, TRUE);
	g_free(w->status);
	g_free(w->pause_note);
	g_hash_table_unref(w->textures);
	g_hash_table_unref(w->imgs);
	lf_ui_win_set_state(&w->sheet_state, &w->sheet_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->rest_state, &w->rest_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->options_state, &w->options_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->spellbook_state, &w->spellbook_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->spellmaker_state, &w->spellmaker_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->potion_maker_state, &w->potion_maker_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->item_maker_state, &w->item_maker_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->use_item_state, &w->use_item_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->effects_state, &w->effects_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->choice_state, &w->choice_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->travel_state, &w->travel_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->automap_state, &w->automap_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->exterior_automap_state, &w->exterior_automap_state_free,
	                    NULL, NULL);
	lf_ui_win_set_state(&w->talk_state, &w->talk_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->merchant_state, &w->merchant_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->trade_state, &w->trade_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->bank_state, &w->bank_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->tavern_state, &w->tavern_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->guild_state, &w->guild_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->court_state, &w->court_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->journal_state, &w->journal_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->offer_state, &w->offer_state_free, NULL, NULL);
	lf_ui_win_set_state(&w->message_state, &w->message_state_free, NULL, NULL);
	g_free(w);
}

/* lf_ui_win_set_state: the old state goes through its own notify */
void
lf_ui_win_set_state(
	gpointer       *slot,
	GDestroyNotify *notify_slot,
	gpointer        state,
	GDestroyNotify  notify
){
	gpointer old;
	GDestroyNotify old_notify;

	old = *slot;
	old_notify = *notify_slot;
	*slot = state;
	*notify_slot = notify;
	if (old != NULL && old_notify != NULL)
		old_notify(old);
}

/*
 * on_manager_gone:
 * The manager's own reference: when the manager is finalized the
 * connections go with it (frame scripts may hold the state a little
 * longer while their frames are destroyed).
 */
static void
on_manager_gone(gpointer data)
{
	LfUiWindows *w;

	w = (LfUiWindows *)data;
	disconnect_all(w);
	w->installed = FALSE;
	lf_ui_windows_state_unref(w);
}

static void
free_object_or_null(gpointer data)
{
	if (data != NULL)
		g_object_unref(data);
}

LfUiWindows *
lf_ui_windows_state_peek(LfUiManager *ui)
{
	return (LfUiWindows *)g_object_get_data(G_OBJECT(ui), WINDOWS_STATE_KEY);
}

LfUiWindows *
lf_ui_windows_state_ensure(
	LfUiManager *ui,
	LfSession   *session
){
	LfUiWindows *w;

	w = lf_ui_windows_state_peek(ui);
	if (w != NULL) {
		g_autoptr(LfSession) current = NULL;

		/* a window created for another session follows the newest one */
		current = (LfSession *)g_weak_ref_get(&w->session);
		if (current == NULL && session != NULL)
			g_weak_ref_set(&w->session, session);
		return w;
	}

	w = g_new0(LfUiWindows, 1);
	w->ref_count = 1;
	w->ui = ui;
	g_weak_ref_init(&w->session, session);
	g_weak_ref_init(&w->hooks, NULL);
	g_weak_ref_init(&w->front_end, NULL);
	w->stack = g_array_new(FALSE, FALSE, sizeof(LfUiWindowKind));
	w->next_level = WINDOWS_BASE_LEVEL;
	w->inv[0].mode = LF_UI_WIN_MODE_EQUIP;
	w->inv[1].mode = LF_UI_WIN_MODE_EQUIP;
	w->slot_selected = -1;
	w->typed = g_string_new(NULL);
	w->textures = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, free_object_or_null);
	w->imgs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, free_object_or_null);
	g_object_set_data_full(G_OBJECT(ui), WINDOWS_STATE_KEY, w, on_manager_gone);
	return w;
}

void
lf_ui_windows_set_front_end(
	LfUiManager *ui,
	LfFrontEnd  *front_end
){
	LfUiWindows *w;
	g_autoptr(LfSession) session = NULL;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(front_end == NULL || LF_IS_FRONT_END(front_end));

	if (front_end != NULL)
		session = (LfSession *)g_object_ref(lf_front_end_get_session(front_end));
	w = lf_ui_windows_state_ensure(ui, session);
	g_weak_ref_set(&w->front_end, front_end);
}

LfSession *
lf_ui_windows_get_session(LfUiWindows *w)
{
	return (LfSession *)g_weak_ref_get(&w->session);
}

/* --- frame helpers --- */

LfUiFrame *
lf_ui_win_make(
	LfUiWindows  *w,
	const gchar  *type,
	const gchar  *name,
	LfUiFrame    *parent,
	GError      **error
){
	if (error != NULL && *error != NULL)
		return NULL;
	return lf_ui_manager_create_frame(w->ui, type, name, parent, NULL, error);
}

void
lf_ui_win_place(
	LfUiFrame *frame,
	gfloat     x,
	gfloat     y,
	gfloat     width,
	gfloat     height
){
	if (frame == NULL)
		return;
	lf_ui_frame_clear_all_points(frame);
	lf_ui_frame_set_point(frame, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, x, y);
	lf_ui_frame_set_size(frame, width, height);
}

LfUiFrame *
lf_ui_win_get(
	LfUiWindows *w,
	const gchar *name,
	GType        type
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(w->ui, name);
	if (frame == NULL || !G_TYPE_CHECK_INSTANCE_TYPE(frame, type))
		return NULL;
	return frame;
}

LfUiFrame *
lf_ui_win_getf(
	LfUiWindows *w,
	GType        type,
	const gchar *format,
	...
){
	g_autofree gchar *name = NULL;
	va_list args;

	va_start(args, format);
	name = g_strdup_vprintf(format, args);
	va_end(args);
	return lf_ui_win_get(w, name, type);
}

void
lf_ui_win_set_text(
	LfUiWindows *w,
	const gchar *name,
	const gchar *text
){
	LfUiFrame *frame;

	frame = lf_ui_win_get(w, name, LF_TYPE_UI_FONT_STRING);
	if (frame != NULL)
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), text);
}

void
lf_ui_win_set_source(
	LfUiWindows *w,
	const gchar *name,
	const gchar *source
){
	LfUiFrame *frame;

	frame = lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
	if (frame != NULL && g_strcmp0(lf_ui_texture_get_source(LF_UI_TEXTURE(frame)), source) != 0)
		lf_ui_texture_set_source(LF_UI_TEXTURE(frame), source);
}

void
lf_ui_win_set_shown(
	LfUiWindows *w,
	const gchar *name,
	gboolean     shown
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(w->ui, name);
	if (frame == NULL)
		return;
	if (shown)
		lf_ui_frame_show(frame);
	else
		lf_ui_frame_hide(frame);
}

/* the closure behind lf_ui_win_on_click() */
typedef struct {
	LfUiWindows   *w;
	LfUiWinAction  action;
	gint           id;
} ClickData;

static void
click_data_free(gpointer data)
{
	ClickData *click;

	click = (ClickData *)data;
	lf_ui_windows_state_unref(click->w);
	g_free(click);
}

static void
on_click(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	ClickData *click;
	LfUiWindows *w;

	(void)frame;
	(void)slot;
	click = (ClickData *)user_data;
	/* the action may destroy this frame: keep the state alive */
	w = lf_ui_windows_state_ref(click->w);
	click->action(w, click->id, args);
	lf_ui_windows_state_unref(w);
}

void
lf_ui_win_on_click(
	LfUiFrame     *frame,
	LfUiWindows   *w,
	LfUiWinAction  action,
	gint           id
){
	ClickData *click;

	if (frame == NULL)
		return;
	click = g_new0(ClickData, 1);
	click->w = lf_ui_windows_state_ref(w);
	click->action = action;
	click->id = id;
	lf_ui_frame_set_script(frame, LF_UI_SCRIPT_ON_CLICK, on_click, click, click_data_free);
	lf_ui_frame_set_mouse_enabled(frame, TRUE);
}

LfUiFrame *
lf_ui_win_make_root(
	LfUiWindows  *w,
	const gchar  *name,
	gfloat        dim_alpha,
	LfUiFrame   **out_panel,
	GError      **error
){
	g_autofree gchar *dim_name = NULL;
	g_autofree gchar *panel_name = NULL;
	LfUiFrame *root;
	LfUiFrame *dim;
	LfUiFrame *panel;

	/* the root covers the canvas and swallows clicks beside the panel */
	root = lf_ui_win_make(w, "Frame", name, NULL, error);
	if (root == NULL)
		return NULL;
	lf_ui_frame_set_all_points(root, NULL);
	lf_ui_frame_set_strata(root, LF_UI_STRATA_FULLSCREEN);
	lf_ui_frame_set_level(root, WINDOWS_BASE_LEVEL);
	lf_ui_frame_set_mouse_enabled(root, TRUE);
	lf_ui_frame_hide(root);

	/* DaggerfallBaseWindow.ScreenDimColor under the native panel */
	if (dim_alpha > 0.0f) {
		dim_name = g_strdup_printf("%sDim", name);
		dim = lf_ui_win_make(w, "Texture", dim_name, root, error);
		if (dim == NULL)
			return NULL;
		lf_ui_frame_set_all_points(dim, NULL);
		lf_ui_texture_set_color(LF_UI_TEXTURE(dim), 0.0f, 0.0f, 0.0f, dim_alpha);
	}

	panel_name = g_strdup_printf("%sPanel", name);
	panel = lf_ui_win_make(w, "Frame", panel_name, root, error);
	if (panel == NULL)
		return NULL;
	lf_ui_frame_set_point(panel, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
	lf_ui_frame_set_size(panel, LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H);
	if (out_panel != NULL)
		*out_panel = panel;
	return root;
}

/* the classic skin that decodes the active skin's art, or NULL */
static LfUiSkinClassic *
art_skin(LfUiWindows *w)
{
	LfUiSkin *skin;

	skin = lf_ui_manager_get_skin(w->ui);
	if (skin == NULL)
		return NULL;
	/* M14 (U14.5): the Plus skin decodes through its modern skin */
	return lf_ui_skin_get_art_skin(skin);
}

gboolean
lf_ui_win_image_size(
	LfUiWindows *w,
	const gchar *source,
	guint       *width,
	guint       *height
){
	LfUiSkinClassic *skin;

	skin = art_skin(w);
	if (skin == NULL || source == NULL)
		return FALSE;
	return lf_ui_skin_classic_get_image_size(skin, source, width, height, NULL);
}

/* the session's VFS file, or NULL (missing data is not an error here) */
static GBytes *
map_file(
	LfUiWindows *w,
	const gchar *file
){
	g_autoptr(LfSession) session = NULL;
	LfVfs *vfs;

	session = lf_ui_windows_get_session(w);
	vfs = session != NULL ? lf_session_get_vfs(session) : NULL;
	if (vfs == NULL)
		return NULL;
	return lf_vfs_map_arena2(vfs, file, NULL);
}

gboolean
lf_ui_win_img_offset(
	LfUiWindows *w,
	const gchar *file,
	gint        *x,
	gint        *y,
	guint       *width,
	guint       *height
){
	LfImgFile *img;
	gpointer value;

	if (!g_hash_table_lookup_extended(w->imgs, file, NULL, &value)) {
		g_autoptr(GBytes) bytes = NULL;

		bytes = map_file(w, file);
		value = bytes != NULL ? (gpointer)lf_img_file_new_from_bytes(bytes, file, NULL) : NULL;
		g_hash_table_insert(w->imgs, g_strdup(file), value);
	}
	img = (LfImgFile *)value;
	if (img == NULL)
		return FALSE;
	lf_img_file_get_offset(img, x, y);
	if (width != NULL)
		*width = lf_img_file_get_width(img);
	if (height != NULL)
		*height = lf_img_file_get_height(img);
	return TRUE;
}

gboolean
lf_ui_win_texture_offset(
	LfUiWindows *w,
	gint         archive,
	gint         record,
	gint        *x,
	gint        *y,
	guint       *width,
	guint       *height
){
	g_autofree gchar *file = NULL;
	LfTextureFile *texture;
	gpointer value;

	if (archive < 0 || archive > 999 || record < 0)
		return FALSE;
	file = g_strdup_printf("TEXTURE.%03d", archive);
	if (!g_hash_table_lookup_extended(w->textures, file, NULL, &value)) {
		g_autoptr(GBytes) bytes = NULL;

		bytes = map_file(w, file);
		value = bytes != NULL ? (gpointer)lf_texture_file_new_from_bytes(bytes, file, NULL) : NULL;
		g_hash_table_insert(w->textures, g_strdup(file), value);
	}
	texture = (LfTextureFile *)value;
	if (texture == NULL)
		return FALSE;
	if (!lf_texture_file_get_offset(texture, (guint)record, x, y))
		return FALSE;
	return lf_texture_file_get_size(texture, (guint)record, width, height);
}

/* a little-endian signed 16-bit word */
static gint
read_i16(const guint8 *data)
{
	return (gint)(gint16)(guint16)((guint16)data[0] | (guint16)((guint16)data[1] << 8));
}

/*
 * lf_ui_win_cif_offset:
 * A CIF's records are headered IMG images back to back; the first
 * record's header starts the file: XOffset, YOffset, Width, Height
 * (16-bit words, ImgFile's header).
 */
gboolean
lf_ui_win_cif_offset(
	LfUiWindows *w,
	const gchar *file,
	gint        *x,
	gint        *y,
	guint       *width,
	guint       *height
){
	g_autoptr(GBytes) bytes = NULL;
	const guint8 *data;
	gsize size;

	bytes = map_file(w, file);
	if (bytes == NULL)
		return FALSE;
	data = (const guint8 *)g_bytes_get_data(bytes, &size);
	if (size < 8 || read_i16(data + 4) <= 0 || read_i16(data + 6) <= 0)
		return FALSE;
	*x = read_i16(data);
	*y = read_i16(data + 2);
	*width = (guint)read_i16(data + 4);
	*height = (guint)read_i16(data + 6);
	return TRUE;
}

/* the width of @text in the default font, or an estimate without a skin */
static gfloat
text_width(
	LfUiWindows *w,
	const gchar *text
){
	LfUiSkin *skin;
	gfloat width;

	skin = lf_ui_manager_get_skin(w->ui);
	if (skin != NULL && lf_ui_skin_measure_text(skin, NULL, text, &width, NULL))
		return width;
	return 4.0f * (gfloat)g_utf8_strlen(text, -1);
}

/*
 * lf_ui_win_ellipsize:
 * Gaps (G10): a one-line label that must not run into the buttons beside
 * it.  Characters come off the end (whole UTF-8 characters) until the
 * text with "..." fits; text that fits is returned as it is.
 */
gchar *
lf_ui_win_ellipsize(
	LfUiWindows *w,
	const gchar *text,
	gfloat       width
){
	GString *cut;
	glong length;

	if (text == NULL)
		return NULL;
	if (text_width(w, text) <= width)
		return g_strdup(text);
	length = g_utf8_strlen(text, -1);
	cut = g_string_new(NULL);
	while (length > 0) {
		const gchar *end;

		length--;
		end = g_utf8_offset_to_pointer(text, length);
		g_string_truncate(cut, 0);
		g_string_append_len(cut, text, (gssize)(end - text));
		g_string_append(cut, "...");
		if (text_width(w, cut->str) <= width)
			break;
	}
	return g_string_free(cut, FALSE);
}

/*
 * lf_ui_win_wrap:
 * Greedy word wrap: words join a line while it fits; a single word
 * longer than the width gets a line of its own.  Existing line breaks
 * are kept.
 */
gchar *
lf_ui_win_wrap(
	LfUiWindows *w,
	const gchar *text,
	gfloat       width
){
	g_auto(GStrv) paragraphs = NULL;
	GString *out;
	guint p;

	if (text == NULL)
		return NULL;
	out = g_string_new(NULL);
	paragraphs = g_strsplit(text, "\n", -1);
	for (p = 0; paragraphs[p] != NULL; p++) {
		g_auto(GStrv) words = NULL;
		GString *line;
		guint i;

		if (p > 0)
			g_string_append_c(out, '\n');
		words = g_strsplit(paragraphs[p], " ", -1);
		line = g_string_new(NULL);
		for (i = 0; words[i] != NULL; i++) {
			g_autofree gchar *candidate = NULL;

			if (words[i][0] == '\0')
				continue;
			candidate = line->len > 0 ? g_strdup_printf("%s %s", line->str, words[i])
			                          : g_strdup(words[i]);
			if (line->len > 0 && text_width(w, candidate) > width) {
				g_string_append(out, line->str);
				g_string_append_c(out, '\n');
				g_string_assign(line, words[i]);
			} else {
				g_string_assign(line, candidate);
			}
		}
		g_string_append(out, line->str);
		g_string_free(line, TRUE);
	}
	return g_string_free(out, FALSE);
}

void
lf_ui_win_fire(
	LfUiWindows *w,
	const gchar *event,
	const gchar *window
){
	g_autoptr(LfHookEvent) args = NULL;

	args = lf_hook_event_new(LF_HOOK_UI_EVENT);
	if (window != NULL)
		lf_hook_event_set_string(args, "window", window);
	lf_ui_manager_fire_event(w->ui, event, args);
}

/*
 * lf_ui_win_inventory_changed:
 * The windows equip, unequip and move items straight through
 * LfEquipTable and LfItemCollection, which have no hook bus: the window
 * announces those changes itself (the loot system announces take, take
 * all and drop).
 */
void
lf_ui_win_inventory_changed(
	LfUiWindows *w,
	const gchar *reason,
	LfItem      *item
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *load_id = NULL;
	g_autofree gchar *uid = NULL;
	LfPlayer *player;

	session = lf_ui_windows_get_session(w);
	if (session == NULL)
		return;
	player = lf_session_get_player(session);
	event = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
	if (player != NULL) {
		load_id = g_strdup_printf("%" G_GUINT64_FORMAT,
		                          lf_entity_get_load_id(LF_ENTITY(player)));
		lf_hook_event_set_string(event, "load-id", load_id);
		lf_hook_event_set_subject(event, G_OBJECT(player));
	}
	lf_hook_event_set_string(event, "reason", reason);
	if (item != NULL) {
		uid = g_strdup_printf("%" G_GUINT64_FORMAT, lf_item_get_uid(item));
		lf_hook_event_set_string(event, "uid", uid);
	}
	lf_hook_bus_emit(lf_session_get_hooks(session), event);
}

const gchar *
lf_ui_win_root_name(LfUiWindowKind kind)
{
	switch (kind) {
	case LF_UI_WINDOW_KIND_INVENTORY:
		return LF_UI_INVENTORY_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_LOOT:
		return LF_UI_LOOT_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_PAUSE:
		return LF_UI_PAUSE_MENU_NAME;
	case LF_UI_WINDOW_KIND_SAVE:
	case LF_UI_WINDOW_KIND_LOAD:
		return LF_UI_SAVE_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_DEATH:
		return LF_UI_DEATH_SCREEN_NAME;
	case LF_UI_WINDOW_KIND_CHARACTER_SHEET:
		return LF_UI_CHARACTER_SHEET_NAME;
	case LF_UI_WINDOW_KIND_REST:
		return LF_UI_REST_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_OPTIONS:
		return LF_UI_OPTIONS_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_SPELLBOOK:
		return LF_UI_SPELLBOOK_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_SPELLMAKER:
		return LF_UI_SPELLMAKER_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_POTION_MAKER:
		return LF_UI_POTION_MAKER_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_ITEM_MAKER:
		return LF_UI_ITEM_MAKER_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_USE_MAGIC_ITEM:
		return LF_UI_USE_MAGIC_ITEM_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_EFFECT_CHOICE:
		return LF_UI_EFFECT_CHOICE_WINDOW_NAME;
	/* lanes applied by the M6 contract */
	case LF_UI_WINDOW_KIND_TRAVEL_MAP:
		return LF_UI_TRAVEL_MAP_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_AUTOMAP:
		return LF_UI_AUTOMAP_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_EXTERIOR_AUTOMAP:
		return LF_UI_EXTERIOR_AUTOMAP_WINDOW_NAME;
	/* M6 */
	case LF_UI_WINDOW_KIND_TALK:
		return LF_UI_TALK_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_MERCHANT_SERVICES:
		return LF_UI_MERCHANT_SERVICES_NAME;
	case LF_UI_WINDOW_KIND_TRADE:
		return LF_UI_TRADE_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_GUILD_SERVICES:
		return LF_UI_GUILD_SERVICES_NAME;
	case LF_UI_WINDOW_KIND_BANK:
		return LF_UI_BANK_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_TAVERN:
		return LF_UI_TAVERN_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_COURT:
		return LF_UI_COURT_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_QUEST_JOURNAL:
		return LF_UI_QUEST_JOURNAL_NAME;
	case LF_UI_WINDOW_KIND_QUEST_OFFER:
		return LF_UI_QUEST_OFFER_NAME;
	case LF_UI_WINDOW_KIND_MESSAGE_BOX:
		return LF_UI_MESSAGE_BOX_NAME;
	/* M7 contract */
	case LF_UI_WINDOW_KIND_DAEDRA_SUMMONED:
		return LF_UI_DAEDRA_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_CREDITS:
		return LF_UI_CREDITS_WINDOW_NAME;
	/* M7 parity (U7.3) */
	case LF_UI_WINDOW_KIND_BOOK_READER:
		return LF_UI_BOOK_READER_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_TRANSPORT:
		return LF_UI_TRANSPORT_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_PLAYER_HISTORY:
		return LF_UI_PLAYER_HISTORY_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_INPUT_BOX:
		return LF_UI_INPUT_BOX_NAME;
	case LF_UI_WINDOW_KIND_TELEPORT:
		return LF_UI_TELEPORT_WINDOW_NAME;
	/* M8 (U8.2) */
	case LF_UI_WINDOW_KIND_QUEST_LOG:
		return LF_UI_QUEST_LOG_WINDOW_NAME;
	/* M8 (U8.3) */
	case LF_UI_WINDOW_KIND_MACROS:
		return LF_UI_MACRO_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_KEYBINDINGS:
		return LF_UI_KEYBIND_WINDOW_NAME;
	/* M8 (U8.4) */
	case LF_UI_WINDOW_KIND_HUD_LAYOUT:
		return LF_UI_HUD_LAYOUT_WINDOW_NAME;
	/* M8 (U8.5) */
	case LF_UI_WINDOW_KIND_SKILLS:
		return LF_UI_SKILLS_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_REPUTATION:
		return LF_UI_REPUTATION_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_ACHIEVEMENTS:
		return LF_UI_ACHIEVEMENTS_WINDOW_NAME;
	/* M8 (U8.7) */
	case LF_UI_WINDOW_KIND_MOD_SETTINGS:
		return LF_UI_MOD_SETTINGS_WINDOW_NAME;
	/* M8 (U8.6) */
	case LF_UI_WINDOW_KIND_PROFILES:
		return LF_UI_PROFILES_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_MODS:
		return LF_UI_MODS_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_TUTORIALS:
		return LF_UI_TUTORIALS_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_GALLERY:
		return LF_UI_GALLERY_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_FEATURES:
		return LF_UI_FEATURES_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_TUTORIAL:
		return LF_UI_TUTORIAL_POPUP_NAME;
	/* M9 (U9.1) */
	case LF_UI_WINDOW_KIND_OVERHAULS:
		return LF_UI_OVERHAULS_WINDOW_NAME;
	/* M10 (U10.1) */
	case LF_UI_WINDOW_KIND_MAP:
		return LF_UI_MAP_WINDOW_NAME;
	/* M10 (U10.3) */
	case LF_UI_WINDOW_KIND_STEED_YARD:
		return LF_UI_STEED_YARD_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_HOLDINGS:
		return LF_UI_HOLDINGS_WINDOW_NAME;
	/* M11 (U11.1) */
	case LF_UI_WINDOW_KIND_LOOT_CODEX:
		return LF_UI_LOOT_CODEX_WINDOW_NAME;
	/* M12 (U12.5) */
	case LF_UI_WINDOW_KIND_DELVES:
		return LF_UI_DELVES_WINDOW_NAME;
	/* M13 (U13.1) */
	case LF_UI_WINDOW_KIND_PROFESSIONS:
		return LF_UI_PROFESSIONS_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_RECIPES:
		return LF_UI_RECIPES_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_MATERIALS_BAG:
		return LF_UI_MATERIALS_BAG_WINDOW_NAME;
		return LF_UI_LOOT_CODEX_WINDOW_NAME;
	/* M13 (U13.2) */
	case LF_UI_WINDOW_KIND_WORLD_QUESTS:
		return LF_UI_WORLD_QUESTS_WINDOW_NAME;
	/* M13 (U13.3) */
	case LF_UI_WINDOW_KIND_HUNT_BOARD:
		return LF_UI_HUNT_BOARD_WINDOW_NAME;
	/* M13 (U13.5) */
	case LF_UI_WINDOW_KIND_PROPERTY_MARKET:
		return LF_UI_PROPERTY_MARKET_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_PROPERTIES:
		return LF_UI_PROPERTIES_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_BUSINESS:
		return LF_UI_BUSINESS_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_LEDGER:
		return LF_UI_LEDGER_WINDOW_NAME;
	/* M13 (U13.8) */
	case LF_UI_WINDOW_KIND_LAW:
		return LF_UI_LAW_WINDOW_NAME;
	/* M13 (U13.9) */
	case LF_UI_WINDOW_KIND_BOUNTY_BOARD:
	case LF_UI_WINDOW_KIND_CARD_GAME:
	case LF_UI_WINDOW_KIND_BOARD_GAME:
	case LF_UI_WINDOW_KIND_ARENA:
	case LF_UI_WINDOW_KIND_FAMILY_LINE:
		return lf_ui_activities_root_name(kind);
	/* M15 (U15.1) */
	case LF_UI_WINDOW_KIND_HARBOUR:
		return LF_UI_HARBOUR_WINDOW_NAME;
	/* M15 (U15.3) */
	case LF_UI_WINDOW_KIND_HARBOURMASTER:
		return LF_UI_HARBOURMASTER_WINDOW_NAME;
	/* M16 (U16.1) */
	case LF_UI_WINDOW_KIND_ONLINE:
		return LF_UI_ONLINE_WINDOW_NAME;
	/* M16 (U16.2) */
	case LF_UI_WINDOW_KIND_CHAT:
		return LF_UI_CHAT_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_ROSTER:
		return LF_UI_ROSTER_WINDOW_NAME;
	/* M18 (U18.1) */
	case LF_UI_WINDOW_KIND_MARKET:
		return LF_UI_MARKET_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_PLAYER_TRADE:
		return LF_UI_PLAYER_TRADE_WINDOW_NAME;
	/* M18 (U18.2) */
	case LF_UI_WINDOW_KIND_CRAFTING_ORDERS:
		return LF_UI_CRAFTING_WINDOW_NAME;
	/* M18 (U18.3) */
	case LF_UI_WINDOW_KIND_REALTY:
		return LF_UI_REALTY_WINDOW_NAME;
	/* M19 (U19.1) */
	case LF_UI_WINDOW_KIND_FINDER:
		return LF_UI_FINDER_WINDOW_NAME;
	/* M19 (U19.2) */
	case LF_UI_WINDOW_KIND_PVP_QUEUE:
		return LF_UI_PVP_QUEUE_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_PVP_SCOREBOARD:
		return LF_UI_PVP_SCOREBOARD_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_PVP_RATINGS:
		return LF_UI_PVP_RATINGS_WINDOW_NAME;
	/* M21 (U21.2) */
	case LF_UI_WINDOW_KIND_COLLECTIONS:
		return LF_UI_COLLECTIONS_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_TRANSMOG:
		return LF_UI_TRANSMOG_WINDOW_NAME;
	/* M21 (U21.4) */
	case LF_UI_WINDOW_KIND_LOOT_FILTER:
		return LF_UI_LOOT_FILTER_WINDOW_NAME;
	/* G9 */
	case LF_UI_WINDOW_KIND_PERKS:
		return LF_UI_PERKS_WINDOW_NAME;
	/* gaps (G10, U13.7) */
	case LF_UI_WINDOW_KIND_SURVIVAL:
		return LF_UI_SURVIVAL_WINDOW_NAME;
	/* G7 */
	case LF_UI_WINDOW_KIND_PICKER:
		return LF_UI_PICKER_WINDOW_NAME;
	default:
		return NULL;
	}
}

/* the M6 contract's empty window roots (lf-ui-windows-private.h) */
LfUiFrame *
lf_ui_win_make_contract_root(
	LfUiManager  *ui,
	LfSession    *session,
	const gchar  *name,
	GError      **error
){
	LfUiWindows *w;

	if (lf_ui_manager_get_frame(ui, name) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", name);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	return lf_ui_win_make_root(w, name, 0.5f, NULL, error);
}

/* --- the window stack --- */

static gint
stack_find(
	LfUiWindows    *w,
	LfUiWindowKind  kind
){
	guint i;

	for (i = 0; i < w->stack->len; i++)
		if (g_array_index(w->stack, LfUiWindowKind, i) == kind)
			return (gint)i;
	return -1;
}

static const gchar *
kind_nick(LfUiWindowKind kind)
{
	const gchar *nick;

	nick = lf_enum_to_nick(LF_TYPE_UI_WINDOW_KIND, (gint)kind);
	return nick != NULL ? nick : "unknown";
}

/* the root of @kind when it exists */
static LfUiFrame *
kind_root(
	LfUiWindows    *w,
	LfUiWindowKind  kind
){
	const gchar *name;

	name = lf_ui_win_root_name(kind);
	return name != NULL ? lf_ui_manager_get_frame(w->ui, name) : NULL;
}

/* whether @kind is open: in the stack and its root still shown */
static gboolean
kind_is_open(
	LfUiWindows    *w,
	LfUiWindowKind  kind
){
	LfUiFrame *root;

	if (stack_find(w, kind) < 0)
		return FALSE;
	root = kind_root(w, kind);
	return root != NULL && lf_ui_frame_is_shown(root);
}

/*
 * self_managed:
 * The lanes' map windows open and close themselves (their own checks,
 * key handling, WINDOW_OPENED / WINDOW_CLOSED): the stack only follows
 * them, adopting one that showed without lf_ui_windows_open().  The
 * Daedra summoned window (M7 contract, special lane) is built per
 * summoning (lf_ui_daedra_window_attach()) and closes on its last click.
 */
static gboolean
self_managed(LfUiWindowKind kind)
{
	return kind == LF_UI_WINDOW_KIND_TRAVEL_MAP || kind == LF_UI_WINDOW_KIND_AUTOMAP ||
	       kind == LF_UI_WINDOW_KIND_EXTERIOR_AUTOMAP ||
	       kind == LF_UI_WINDOW_KIND_DAEDRA_SUMMONED;
}

/* forgets windows whose roots were hidden or destroyed behind our back,
 * and adopts a self-managed window that showed itself */
static void
stack_prune(LfUiWindows *w)
{
	static const LfUiWindowKind adopted[] = {
		LF_UI_WINDOW_KIND_TRAVEL_MAP, LF_UI_WINDOW_KIND_AUTOMAP,
		LF_UI_WINDOW_KIND_EXTERIOR_AUTOMAP, LF_UI_WINDOW_KIND_DAEDRA_SUMMONED
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(adopted); i++) {
		LfUiFrame *root;

		root = kind_root(w, adopted[i]);
		if (root != NULL && lf_ui_frame_is_shown(root) && stack_find(w, adopted[i]) < 0)
			g_array_append_val(w->stack, adopted[i]);
	}

	i = 0;
	while (i < w->stack->len) {
		LfUiWindowKind kind;
		LfUiFrame *root;

		kind = g_array_index(w->stack, LfUiWindowKind, i);
		root = kind_root(w, kind);
		if (root == NULL || !lf_ui_frame_is_shown(root))
			g_array_remove_index(w->stack, i);
		else
			i++;
	}
}

/* the per-window work when a window opens (fresh view, data reread) */
static void
on_opening(
	LfUiWindows    *w,
	LfUiWindowKind  kind
){
	switch (kind) {
	case LF_UI_WINDOW_KIND_INVENTORY:
		lf_ui_inventory_window_reset(w, FALSE);
		lf_ui_inventory_window_refresh(w, FALSE);
		break;
	case LF_UI_WINDOW_KIND_LOOT:
		lf_ui_inventory_window_reset(w, TRUE);
		lf_ui_inventory_window_refresh(w, TRUE);
		break;
	case LF_UI_WINDOW_KIND_PAUSE:
		w->confirm_quit = FALSE;
		g_clear_pointer(&w->pause_note, g_free);
		lf_ui_pause_menu_refresh(w);
		break;
	case LF_UI_WINDOW_KIND_SAVE:
	case LF_UI_WINDOW_KIND_LOAD:
		w->save_mode = kind == LF_UI_WINDOW_KIND_SAVE;
		lf_ui_save_window_reload(w);
		break;
	case LF_UI_WINDOW_KIND_DEATH:
		lf_ui_death_screen_reset(w, FALSE);
		break;
	default:
		break;
	}
}

/*
 * on_skin_changed:
 * M14 (U14.5): the live skin switch.  The frames stay; the open built-in
 * windows rebuild their contents for the new skin in place (the open
 * order, tabs and selections stay: refresh, not reset).  The lanes'
 * windows lay out every frame and listen to "SKIN_CHANGED" themselves.
 */
static void
on_skin_changed(
	LfUiManager *ui,
	LfUiSkin    *skin,
	gpointer     user_data
){
	LfUiWindows *w;
	guint i;

	(void)skin;
	(void)user_data;
	w = lf_ui_windows_state_peek(ui);
	if (w == NULL)
		return;
	for (i = 0; i < w->stack->len; i++) {
		LfUiWindowKind kind;

		kind = g_array_index(w->stack, LfUiWindowKind, i);
		if (!kind_is_open(w, kind))
			continue;
		switch (kind) {
		case LF_UI_WINDOW_KIND_INVENTORY:
			lf_ui_inventory_window_refresh(w, FALSE);
			break;
		case LF_UI_WINDOW_KIND_LOOT:
			lf_ui_inventory_window_refresh(w, TRUE);
			break;
		case LF_UI_WINDOW_KIND_PAUSE:
			lf_ui_pause_menu_refresh(w);
			break;
		case LF_UI_WINDOW_KIND_SAVE:
		case LF_UI_WINDOW_KIND_LOAD:
			lf_ui_save_window_reload(w);
			break;
		default:
			break;
		}
	}
}

/*
 * open_kind:
 * Shows the window's root above every other window, records it on top
 * of the stack and fires WINDOW_OPENED.  Save and load share one frame
 * tree: opening one while the other shows switches the mode (the other
 * closes first).
 */
static gboolean
open_kind(
	LfUiWindows    *w,
	LfUiWindowKind  kind
){
	LfUiFrame *root;

	stack_prune(w);
	root = kind_root(w, kind);
	if (root == NULL)
		return FALSE;
	if (kind == LF_UI_WINDOW_KIND_SAVE && kind_is_open(w, LF_UI_WINDOW_KIND_LOAD))
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_LOAD);
	if (kind == LF_UI_WINDOW_KIND_LOAD && kind_is_open(w, LF_UI_WINDOW_KIND_SAVE))
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_SAVE);

	/* the lanes' windows run their own open path (checks, focus, events) */
	if (self_managed(kind)) {
		g_autoptr(GError) error = NULL;
		gboolean opened;

		if (kind == LF_UI_WINDOW_KIND_TRAVEL_MAP)
			opened = lf_ui_travel_map_window_open(w->ui, &error);
		else if (kind == LF_UI_WINDOW_KIND_AUTOMAP)
			opened = lf_ui_automap_window_open(w->ui);
		else if (kind == LF_UI_WINDOW_KIND_DAEDRA_SUMMONED)
			/* only a summoning builds one; this re-raises it */
			opened = lf_ui_daedra_window_get_open(w->ui) != NULL;
		else
			opened = lf_ui_exterior_automap_window_open(w->ui);
		if (!opened)
			return FALSE;
		if (stack_find(w, kind) < 0)
			g_array_append_val(w->stack, kind);
		w->next_level += WINDOWS_LEVEL_STRIDE;
		lf_ui_frame_set_level(root, w->next_level);
		return TRUE;
	}

	if (stack_find(w, kind) >= 0)
		g_array_remove_index(w->stack, (guint)stack_find(w, kind));
	g_array_append_val(w->stack, kind);
	w->next_level += WINDOWS_LEVEL_STRIDE;
	lf_ui_frame_set_level(root, w->next_level);
	on_opening(w, kind);
	lf_ui_frame_show(root);
	lf_ui_win_fire(w, "WINDOW_OPENED", kind_nick(kind));
	return TRUE;
}

/* --- public API --- */

static void
on_container_opened(
	LfSession   *session,
	LfContainer *container,
	gpointer     user_data
){
	(void)session;
	lf_ui_windows_open_loot(LF_UI_MANAGER(user_data), container);
}

/*
 * on_player_died:
 * Every other window closes; the death screen starts its fade.
 */
static void
on_player_died(
	LfSession *session,
	LfEntity  *killer,
	gpointer   user_data
){
	g_autoptr(LfHookEvent) args = NULL;
	LfUiManager *ui;
	LfUiWindows *w;

	(void)session;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	if (w == NULL)
		return;
	while (w->stack->len > 0) {
		LfUiWindowKind top;

		top = g_array_index(w->stack, LfUiWindowKind, w->stack->len - 1);
		if (!lf_ui_windows_close(ui, top))
			g_array_remove_index(w->stack, w->stack->len - 1);
	}
	args = lf_hook_event_new(LF_HOOK_UI_EVENT);
	if (killer != NULL) {
		lf_hook_event_set_string(args, "killer-name", lf_entity_get_name(killer));
		lf_hook_event_set_object(args, "killer", G_OBJECT(killer));
	}
	lf_ui_manager_fire_event(ui, "PLAYER_DEAD", args);
	lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_DEATH);
}

/*
 * on_inventory_changed:
 * Any inventory change (the loot system, scripts, the windows
 * themselves, a load) refreshes the open inventory views and becomes
 * the INVENTORY_CHANGED UI event.
 */
static gboolean
on_inventory_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfHookEvent) args = NULL;
	LfUiWindows *w;
	const gchar *reason;
	const gchar *load_id;

	w = (LfUiWindows *)user_data;
	args = lf_hook_event_new(LF_HOOK_UI_EVENT);
	reason = lf_hook_event_get_string(event, "reason");
	load_id = lf_hook_event_get_string(event, "load-id");
	if (reason != NULL)
		lf_hook_event_set_string(args, "reason", reason);
	if (load_id != NULL)
		lf_hook_event_set_string(args, "load-id", load_id);
	if (kind_is_open(w, LF_UI_WINDOW_KIND_INVENTORY))
		lf_ui_inventory_window_refresh(w, FALSE);
	if (kind_is_open(w, LF_UI_WINDOW_KIND_LOOT))
		lf_ui_inventory_window_refresh(w, TRUE);
	lf_ui_manager_fire_event(w->ui, "INVENTORY_CHANGED", args);
	return FALSE;
}

/*
 * try_shipwright:
 * A ship building in Daggerfall, Wayrest or Sentinel, while
 * travel.airships is on, sells from the trade window. 0 leaves the
 * click on the talk path. -1 is an open that failed (the error is set).
 * 1 means the buy window is open.
 */
static gint
try_shipwright(
	LfUiManager  *ui,
	LfSession    *session,
	LfNpc        *npc,
	gboolean     *opened,
	GError      **error
){
	LfAirship *airship;
	LfEconomy *economy;
	const LfBuildingInfo *building;
	gint key;

	*opened = FALSE;
	if (session == NULL)
		return 0;
	airship = lf_airship_get_for_session(session);
	if (airship == NULL || !lf_airship_shipwright_here(airship))
		return 0;
	key = lf_npc_get_building_key(npc);
	economy = lf_session_get_economy(session);
	building = economy != NULL ? lf_economy_lookup_building(economy, key) : NULL;
	if (building == NULL || building->building_type != LF_BUILDING_TYPE_SHIP)
		return 0;
	*opened = lf_ui_trade_window_open(ui, LF_TRADE_MODE_BUY, key, error);
	if (!*opened)
		return -1;
	return 1;
}

/*
 * on_npc_activated:
 * M6 routing: a person's default service opens its window (the talk
 * window, the shopkeeper's, guild's, bank's or tavern's), closing what
 * else is open first.  A refusal (the person will not talk) goes to the
 * HUD as the window's error. A shipwright in a major city opens the
 * buy window instead of talk.
 */
static void
on_npc_activated(
	LfNpcManager *npcs,
	LfNpc        *npc,
	LfNpcService  service,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSession) session = NULL;
	LfUiManager *ui;
	LfUiWindows *w;
	gboolean opened;

	(void)npcs;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || service == LF_NPC_SERVICE_NONE)
		return;
	while (w->stack->len > 0) {
		LfUiWindowKind top;

		top = g_array_index(w->stack, LfUiWindowKind, w->stack->len - 1);
		if (!lf_ui_windows_close(ui, top))
			g_array_remove_index(w->stack, w->stack->len - 1);
	}
	switch (service) {
	case LF_NPC_SERVICE_MERCHANT:
		opened = lf_ui_merchant_services_open(ui, npc, &error);
		break;
	case LF_NPC_SERVICE_GUILD:
		opened = lf_ui_guild_window_open(ui, npc, &error);
		break;
	case LF_NPC_SERVICE_BANK:
		/* M18 (U18.1): online, the banker of a region's capital is its
		 * auctioneer (the auction house window has a Bank button) */
		session = lf_ui_windows_get_session(w);
		opened = lf_ui_market_window_open_auctioneer(ui, session);
		if (!opened)
			opened = lf_ui_bank_window_open(ui, -1, &error);
		break;
	case LF_NPC_SERVICE_TAVERN:
		opened = lf_ui_tavern_window_open(ui, npc, &error);
		break;
	case LF_NPC_SERVICE_TALK:
	default:
		/* M6 integration: a talker in the building a "work" answer
		 * named offers that work (DFU TalkToStaticNPC's QuestOffer).
		 * A major-city shipwright sells before that. */
		session = lf_ui_windows_get_session(w);
		{
			gint ship;

			ship = try_shipwright(ui, session, npc, &opened, &error);
			if (ship != 0)
				break;
		}
		if (session != NULL && lf_session_get_talk(session) != NULL &&
		    lf_talk_manager_take_work(lf_session_get_talk(session), npc)) {
			opened = lf_ui_quest_offer_window_open(ui, npc, &error);
			break;
		}
		opened = lf_ui_talk_window_open(ui, npc, &error);
		break;
	}
	if (session == NULL)
		session = lf_ui_windows_get_session(w);
	if (!opened && error != NULL && session != NULL)
		lf_session_post_message(session, error->message);
}

/* G9 (U12.4): the town watch answering a monster says so on the HUD
 * (the guards' "Halt!" is the simulation's sound request) */
static void
on_watch_called(
	LfTownWatch *watch,
	LfEntity    *monster,
	guint        count,
	gpointer     user_data
){
	g_autofree gchar *text = NULL;

	(void)watch;
	if (count == 1)
		text = g_strdup_printf("The watch answers: a guard comes for the %s.", lf_entity_get_name(monster));
	else
		text = g_strdup_printf("The watch answers: %u guards come for the %s.", count,
		                       lf_entity_get_name(monster));
	lf_ui_hud_add_message(LF_UI_MANAGER(user_data), text);
}

/* G9 (U12.5): a placed delve board or stone opens the delve window */
static void
on_delve_board(
	LfDelves *delves,
	gboolean  stone,
	gpointer  user_data
){
	(void)delves;
	(void)stone;
	lf_ui_delves_open(LF_UI_MANAGER(user_data));
}

/* M6 routing: the crime system's court opens the court window */
static void
on_court(
	LfCrimeSystem *crime,
	LfCrime        charge,
	gpointer       user_data
){
	g_autoptr(GError) error = NULL;

	(void)crime;
	if (!lf_ui_court_window_open(LF_UI_MANAGER(user_data), charge, &error))
		g_debug("windows: court: %s", error->message);
}

/*
 * The guards' "do you surrender?" (DFU EnemyAttack, TEXT.RSC record 15)
 * as a yes / no box; the answer goes to the crime system.  A dismissed
 * box is a no, as closing DFU's box without Yes.
 */
#define SURRENDER_TEXT_RECORD (15u)

static void
surrender_answer_free(gpointer data)
{
	g_weak_ref_clear((GWeakRef *)data);
	g_free(data);
}

static void
on_surrender_answered(
	gint     button,
	gpointer user_data
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfCrimeSystem *crime;

	session = (LfSession *)g_weak_ref_get((GWeakRef *)user_data);
	crime = session != NULL ? lf_session_get_crime(session) : NULL;
	if (crime == NULL)
		return;
	if (!lf_crime_system_answer_surrender(crime, session, button == 0, &error) && error != NULL)
		g_debug("windows: surrender: %s", error->message);
}

static void
on_surrender_asked(
	LfCrimeSystem *crime,
	LfCrime        charge,
	gpointer       user_data
){
	static const gchar *const buttons[] = { "Yes", "No", NULL };
	static const gchar *const fallback[] = { "Do you surrender to the guards?", NULL };
	g_autoptr(LfSession) session = NULL;
	g_auto(GStrv) lines = NULL;
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;
	GWeakRef *ref;

	(void)crime;
	(void)charge;
	w = lf_ui_windows_state_peek(LF_UI_MANAGER(user_data));
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (session == NULL)
		return;
	lines = lf_ui_daedra_window_record_lines(session, SURRENDER_TEXT_RECORD, NULL, &error);
	if (lines == NULL)
		g_debug("windows: surrender text: %s", error->message);
	ref = g_new0(GWeakRef, 1);
	g_weak_ref_init(ref, session);
	lf_ui_message_box_show(LF_UI_MANAGER(user_data),
	                       lines != NULL ? (const gchar *const *)lines : fallback, buttons,
	                       on_surrender_answered, ref, surrender_answer_free);
}

/* a prompt's answer from the message box (-1: dismissed, unanswered) */
typedef struct {
	GWeakRef     machine;
	guint        prompt;
	LfUiManager *ui;      /* borrowed: the box lives in it (U8.2) */
	gchar      **lines;   /* the question, to ask it again (U8.2) */
} PromptAnswer;

static void
prompt_answer_free(gpointer data)
{
	PromptAnswer *answer;

	answer = (PromptAnswer *)data;
	g_weak_ref_clear(&answer->machine);
	g_strfreev(answer->lines);
	g_free(answer);
}

static void
on_prompt_answered(
	gint     button,
	gpointer user_data
){
	g_autoptr(LfQuestMachine) machine = NULL;
	PromptAnswer *answer;

	answer = (PromptAnswer *)user_data;
	machine = (LfQuestMachine *)g_weak_ref_get(&answer->machine);
	if (machine != NULL && button >= 0)
		lf_quest_machine_answer_prompt(machine, answer->prompt, button);
	/* U8.2: closed without an answer, the question may come back */
	else if (machine != NULL && answer->ui != NULL)
		lf_ui_guidance_prompt_dismissed(answer->ui, answer->prompt,
		                                (const gchar * const *)answer->lines);
}

/*
 * on_quest_message:
 * M6 routing (U6.7 implements the box): quest popups and the "quest
 * complete" box show in the message box; notes, rumours and HUD lines
 * are the journal's, the talk system's and the HUD's.
 */
static void
on_quest_message(
	LfQuestSessionWorld *world,
	guint64              uid,
	LfQuestMessageKind   kind,
	guint                message,
	gchar              **lines,
	gpointer             user_data
){
	(void)world;
	(void)uid;
	(void)message;
	if (lines == NULL ||
	    (kind != LF_QUEST_MESSAGE_POPUP && kind != LF_QUEST_MESSAGE_QUEST_COMPLETE))
		return;
	lf_ui_message_box_show(LF_UI_MANAGER(user_data), (const gchar *const *)lines, NULL, NULL,
	                       NULL, NULL);
}

/* a quest's question: a yes / no message box answering the machine */
static void
on_quest_prompt(
	LfQuestSessionWorld *world,
	guint64              uid,
	guint                prompt,
	guint                message,
	gchar              **lines,
	gpointer             user_data
){
	static const gchar *const buttons[] = { "Yes", "No", NULL };
	LfSession *session;
	PromptAnswer *answer;

	(void)uid;
	(void)message;
	session = lf_quest_session_world_get_session(world);
	if (session == NULL || lines == NULL)
		return;
	answer = g_new0(PromptAnswer, 1);
	g_weak_ref_init(&answer->machine, lf_session_get_quest_machine(session));
	answer->prompt = prompt;
	answer->ui = LF_UI_MANAGER(user_data);
	answer->lines = g_strdupv(lines);
	lf_ui_message_box_show(LF_UI_MANAGER(user_data), (const gchar *const *)lines, buttons,
	                       on_prompt_answered, answer, prompt_answer_free);
}

/* --- M7 contract: the special lane's windows and the end of the game --- */

/* a TEXT.RSC record as a message box (the curses' and the summoning's
 * texts); a missing record is logged, nothing shows */
static void
show_record(
	LfUiManager *ui,
	LfSession   *session,
	guint        record
){
	g_auto(GStrv) lines = NULL;
	g_autoptr(GError) error = NULL;

	lines = lf_ui_daedra_window_record_lines(session, record, lf_session_get_random(session),
	                                         &error);
	if (lines == NULL) {
		g_debug("windows: TEXT.RSC record %u: %s", record, error->message);
		return;
	}
	lf_ui_message_box_show(ui, (const gchar *const *)lines, NULL, NULL, NULL, NULL);
}

/* LfCurses::text-requested */
static void
on_curse_text(
	LfCurses *curses,
	gint      record,
	gpointer  user_data
){
	LfUiWindows *w;
	g_autoptr(LfSession) session = NULL;

	(void)curses;
	w = lf_ui_windows_state_peek(LF_UI_MANAGER(user_data));
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (session != NULL && record >= 0)
		show_record(LF_UI_MANAGER(user_data), session, (guint)record);
}

/*
 * offer_lines:
 * The Daedra's quest messages (QuestorOffer, AcceptQuest, RefuseQuest)
 * from a held run of the quest (DFU parses the quest before asking); the
 * held run is dropped at once: the answer starts a fresh run through
 * LfDaedraSummoning::quest-requested.
 */
static void
offer_lines(
	LfSession    *session,
	const gchar  *quest_name,
	gint          faction_id,
	gchar      ***offer,
	gchar      ***accept,
	gchar      ***refuse
){
	LfQuestMachine *machine;
	LfQuestLibrary *library;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;
	guint64 uid;

	*offer = NULL;
	*accept = NULL;
	*refuse = NULL;
	machine = lf_session_get_quest_machine(session);
	library = lf_session_get_quest_library(session);
	if (machine == NULL || library == NULL || quest_name == NULL)
		return;
	quest = lf_quest_library_load(library, quest_name, &error);
	if (quest == NULL) {
		g_debug("windows: the Daedra quest %s: %s", quest_name, error->message);
		return;
	}
	lf_quest_set_faction_id(quest, faction_id);
	uid = lf_quest_machine_prepare_quest(machine, quest, &error);
	if (uid == 0) {
		g_debug("windows: the Daedra quest %s: %s", quest_name, error->message);
		return;
	}
	*offer = lf_quest_machine_expand_message(machine, uid, LF_QUEST_MSG_ID_QUESTOR_OFFER, -1);
	*accept = lf_quest_machine_expand_message(machine, uid, LF_QUEST_MSG_ID_ACCEPT_QUEST, -1);
	*refuse = lf_quest_machine_expand_message(machine, uid, LF_QUEST_MSG_ID_REFUSE_QUEST, -1);
	lf_quest_machine_discard_quest(machine, uid);
}

/*
 * on_daedra_summoned:
 * LfDaedraSummoning::summoned: an offering Daedra speaks in its window
 * (QuestorOffer, then Y / N), one summoned before speaks record 482 in
 * it, a failed summoning is a message box of record 484.
 */
static void
on_daedra_summoned(
	LfDaedraSummoning    *summoning,
	const LfDaedra       *daedra,
	LfDaedraSummonResult  result,
	gpointer              user_data
){
	LfUiManager *ui;
	LfUiWindows *w;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiDaedraWindow) window = NULL;
	g_autoptr(GError) error = NULL;

	(void)summoning;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (session == NULL || daedra == NULL)
		return;

	switch (result) {
	case LF_DAEDRA_SUMMON_OFFERED: {
		g_auto(GStrv) offer = NULL;
		g_auto(GStrv) accept = NULL;
		g_auto(GStrv) refuse = NULL;
		static const gchar *const empty[] = { "", NULL };

		offer_lines(session, daedra->quest, daedra->faction_id, &offer, &accept, &refuse);
		window = lf_ui_daedra_window_new_offer(session, daedra, daedra->faction_id,
		                                       offer != NULL ? (const gchar *const *)offer : empty,
		                                       (const gchar *const *)accept,
		                                       (const gchar *const *)refuse);
		break;
	}
	case LF_DAEDRA_SUMMON_SUMMONED_BEFORE: {
		g_auto(GStrv) lines = NULL;

		lines = lf_ui_daedra_window_record_lines(session, LF_DAEDRA_TEXT_SUMMONED_BEFORE,
		                                         lf_session_get_random(session), NULL);
		if (lines != NULL)
			window = lf_ui_daedra_window_new_text(session, daedra, (const gchar *const *)lines);
		break;
	}
	case LF_DAEDRA_SUMMON_FAILED:
		show_record(ui, session, LF_DAEDRA_TEXT_FAILED);
		return;
	case LF_DAEDRA_SUMMON_NOT_TODAY:
	case LF_DAEDRA_SUMMON_NOT_ENOUGH_GOLD:
	default:
		return;
	}
	if (window == NULL)
		return;
	if (!lf_ui_daedra_window_attach(window, ui, &error)) {
		g_message("windows: the Daedra summoned window: %s", error->message);
		return;
	}
	open_kind(w, LF_UI_WINDOW_KIND_DAEDRA_SUMMONED);
}

/*
 * on_game_completed:
 * LfMainQuest::completed with quests.after-ending "credits": the credits
 * window (U7.1 fills it).  "title" is the game's (LfGame returns to the
 * front end's title); "continue" shows nothing.
 */
static void
on_game_completed(
	LfMainQuest *main_quest,
	LfEnding     ending,
	gpointer     user_data
){
	LfUiManager *ui;
	LfUiWindows *w;
	g_autoptr(LfSession) session = NULL;
	LfAfterEnding after;

	(void)main_quest;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (session == NULL)
		return;
	g_object_get(lf_session_get_config(session), "quests-after-ending", &after, NULL);
	if (after != LF_AFTER_ENDING_CREDITS)
		return;
	lf_ui_credits_window_refresh(ui, ending);
	open_kind(w, LF_UI_WINDOW_KIND_CREDITS);
}

/*
 * lf_ui_windows_install:
 * A failure half way destroys the windows built so far, so a retry can
 * succeed.
 */
gboolean
lf_ui_windows_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	static const gchar *const roots[] = {
		LF_UI_INVENTORY_WINDOW_NAME, LF_UI_LOOT_WINDOW_NAME, LF_UI_PAUSE_MENU_NAME,
		LF_UI_SAVE_WINDOW_NAME, LF_UI_DEATH_SCREEN_NAME,
		/* M4 */
		LF_UI_CHARACTER_SHEET_NAME, LF_UI_REST_WINDOW_NAME, LF_UI_OPTIONS_WINDOW_NAME,
		/* M5 */
		LF_UI_SPELLBOOK_WINDOW_NAME, LF_UI_SPELLMAKER_WINDOW_NAME,
		LF_UI_POTION_MAKER_WINDOW_NAME, LF_UI_ITEM_MAKER_WINDOW_NAME,
		LF_UI_USE_MAGIC_ITEM_WINDOW_NAME, LF_UI_ACTIVE_EFFECTS_NAME,
		LF_UI_EFFECT_CHOICE_WINDOW_NAME,
		/* lanes applied by the M6 contract */
		LF_UI_TRAVEL_MAP_WINDOW_NAME, LF_UI_AUTOMAP_WINDOW_NAME,
		LF_UI_EXTERIOR_AUTOMAP_WINDOW_NAME,
		/* M6 */
		LF_UI_TALK_WINDOW_NAME, LF_UI_MERCHANT_SERVICES_NAME, LF_UI_TRADE_WINDOW_NAME,
		LF_UI_GUILD_SERVICES_NAME, LF_UI_BANK_WINDOW_NAME, LF_UI_TAVERN_WINDOW_NAME,
		LF_UI_COURT_WINDOW_NAME, LF_UI_QUEST_JOURNAL_NAME, LF_UI_QUEST_OFFER_NAME,
		LF_UI_MESSAGE_BOX_NAME,
		/* M7 */
		LF_UI_CREDITS_WINDOW_NAME,
		/* M8 */
		LF_UI_QUEST_LOG_WINDOW_NAME, LF_UI_GUIDANCE_HUD_NAME,
		LF_UI_ACTION_BARS_HUD_NAME, LF_UI_MACRO_WINDOW_NAME, LF_UI_KEYBIND_WINDOW_NAME,
		/* M8 (U8.4) */
		LF_UI_HUD_PIECES_NAME, LF_UI_HUD_LAYOUT_WINDOW_NAME,
		/* M8 (U8.5) */
		LF_UI_SKILLS_WINDOW_NAME, LF_UI_REPUTATION_WINDOW_NAME, LF_UI_ACHIEVEMENTS_WINDOW_NAME,
		LF_UI_ACHIEVEMENT_TOAST_NAME,
		/* M8 (U8.6) */
		LF_UI_PROFILES_WINDOW_NAME, LF_UI_MODS_WINDOW_NAME, LF_UI_TUTORIALS_WINDOW_NAME,
		LF_UI_GALLERY_WINDOW_NAME, LF_UI_FEATURES_WINDOW_NAME, LF_UI_TUTORIAL_POPUP_NAME,
		LF_UI_CONSOLE_NAME,
		/* M10 (U10.1) */
		LF_UI_MAP_WINDOW_NAME, LF_UI_HELD_MAP_NAME,
		/* M10 (U10.3) */
		LF_UI_STEED_YARD_WINDOW_NAME, LF_UI_HOLDINGS_WINDOW_NAME,
		/* M11 (U11.1) */
		LF_UI_LOOT_BANNER_NAME,
		/* M13 (U13.3) */
		LF_UI_HUNT_BOARD_WINDOW_NAME, LF_UI_HUNT_TRACKER_NAME,
		/* M13 (U13.7) */
		LF_UI_SURVIVAL_HUD_NAME,
		/* M15 (U15.1) */
		LF_UI_HARBOUR_WINDOW_NAME,
		/* M15 (U15.3) */
		LF_UI_HARBOURMASTER_WINDOW_NAME,
		/* M21 (U21.2) */
		LF_UI_COLLECTIONS_WINDOW_NAME, LF_UI_TRANSMOG_WINDOW_NAME,
		/* M21 (U21.3) */
		LF_UI_ITEM_TOOLTIP_NAME
	};
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfHookBus *hooks;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_ensure(ui, session);
	if (w->installed) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the windows are installed already");
		return FALSE;
	}
	g_weak_ref_set(&w->session, session);

	/* a frame already holding one of the names is someone else's */
	for (i = 0; i < G_N_ELEMENTS(roots); i++) {
		if (lf_ui_manager_get_frame(ui, roots[i]) != NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
			            "windows: a frame named %s exists already", roots[i]);
			return FALSE;
		}
	}

	if (lf_ui_inventory_window_create(ui, session, &local) == NULL ||
	    lf_ui_loot_window_create(ui, session, &local) == NULL ||
	    lf_ui_pause_menu_create(ui, session, &local) == NULL ||
	    lf_ui_save_window_create(ui, session, &local) == NULL ||
	    lf_ui_death_screen_create(ui, session, &local) == NULL ||
	    lf_ui_character_sheet_create(ui, session, &local) == NULL ||
	    lf_ui_rest_window_create(ui, session, &local) == NULL ||
	    lf_ui_options_window_create(ui, session, &local) == NULL ||
	    lf_ui_spellbook_window_create(ui, session, &local) == NULL ||
	    lf_ui_spellmaker_window_create(ui, session, &local) == NULL ||
	    lf_ui_potion_maker_window_create(ui, session, &local) == NULL ||
	    lf_ui_item_maker_window_create(ui, session, &local) == NULL ||
	    lf_ui_use_magic_item_window_create(ui, session, &local) == NULL ||
	    lf_ui_active_effects_create(ui, session, &local) == NULL ||
	    lf_ui_effect_choice_window_create(ui, session, &local) == NULL ||
	    /* lanes applied by the M6 contract */
	    lf_ui_travel_map_window_create(ui, session, &local) == NULL ||
	    lf_ui_automap_window_create(ui, session, lf_session_get_automap(session), &local) == NULL ||
	    lf_ui_exterior_automap_window_create(ui, session, &local) == NULL ||
	    /* M6 */
	    lf_ui_talk_window_create(ui, session, &local) == NULL ||
	    lf_ui_merchant_services_create(ui, session, &local) == NULL ||
	    lf_ui_trade_window_create(ui, session, &local) == NULL ||
	    lf_ui_guild_window_create(ui, session, &local) == NULL ||
	    lf_ui_bank_window_create(ui, session, &local) == NULL ||
	    lf_ui_tavern_window_create(ui, session, &local) == NULL ||
	    lf_ui_court_window_create(ui, session, &local) == NULL ||
	    lf_ui_quest_journal_window_create(ui, session, &local) == NULL ||
	    lf_ui_quest_offer_window_create(ui, session, &local) == NULL ||
	    lf_ui_message_box_create(ui, session, &local) == NULL ||
	    /* M7 */
	    lf_ui_credits_window_create(ui, session, &local) == NULL ||
	    /* M7 parity (U7.3): its windows, HUD extras and overrides */
	    !lf_ui_parity_install(ui, session, &local) ||
	    /* M8 (U8.2): the quest log and the guidance HUD */
	    !lf_ui_guidance_install(ui, session, &local) ||
	    /* M8 (U8.3): the action bars, the macro and key binding windows */
	    !lf_ui_action_bars_install(ui, session, &local) ||
	    /* M8 (U8.4): the modern HUD pieces and the HUD layout editor */
	    !lf_ui_hud_pieces_install(ui, session, &local) ||
	    /* M8 (U8.5): the skills, reputation and achievements windows, the toast */
	    !lf_ui_character_windows_install(ui, session, &local) ||
	    /* M8 (U8.6): the front end's pages, the tutorial popup, the console */
	    !lf_ui_frontend_windows_install(ui, session, &local) ||
	    /* M8 (U8.8): the way-out and pin compass marks, the pin's label */
	    !lf_ui_explore_install(ui, session, &local) ||
	    /* M10 (U10.1): the one map window and the held map */
	    !lf_ui_map_window_install(ui, session, &local) ||
	    /* M10 (U10.2): the Portal Stone's and the carriage driver's menus */
	    !lf_ui_journey_install(ui, session, &local) ||
	    /* M10 (U10.3): the merchant yard and the holdings windows */
	    !lf_ui_steeds_install(ui, session, &local) ||
	    /* M11 (U11.1): the pickup banner (the codex is built on first open) */
	    !lf_ui_gear_install(ui, session, &local) ||
	    /* M12 (U12.3): the revenants' words and the kill-or-spare choice */
	    !lf_ui_revenants_install(ui, session, &local) ||
	    /* M13 (U13.1): the fishing HUD (the windows are built on first open) */
	    !lf_ui_professions_install(ui, session, &local) ||
	    /* M13 (U13.2): the world quest board (built on first open) */
	    !lf_ui_world_quests_install(ui, session, &local) ||
	    /* M13 (U13.3): the hunt board, the hunt tracker, the hunt's words */
	    !lf_ui_hunts_install(ui, session, &local) ||
	    /* M13 (U13.7): the survival indicators */
	    !lf_ui_survival_install(ui, session, &local) ||
	    /* M13 (U13.8): the guards' challenge box (the law page is built
	     * on first open) */
	    !lf_ui_law_window_install(ui, session, &local) ||
	    /* M15 (U15.1): the harbour window (shipyards, crew halls) */
	    !lf_ui_sea_install(ui, session, &local) ||
	    /* M15 (U15.3): the harbourmaster's window, the cabin's locker */
	    !lf_ui_captain_install(ui, session, &local) ||
	    /* M21 (U21.2): the appearance collection and the transmog window */
	    !lf_ui_transmog_install(ui, session, &local) ||
	    /* M21 (U21.3): the item tooltip overlay (ui.item-tooltips) */
	    !lf_ui_item_tooltip_install(ui, session, &local)) {
		for (i = 0; i < G_N_ELEMENTS(roots); i++) {
			LfUiFrame *partial;

			partial = lf_ui_manager_get_frame(ui, roots[i]);
			if (partial != NULL)
				lf_ui_manager_destroy_frame(ui, partial);
		}
		g_propagate_prefixed_error(error, g_steal_pointer(&local), "windows: ");
		return FALSE;
	}

	/* the session drives the loot window and the death screen */
	w->container_id = g_signal_connect_object(session, "container-opened",
		G_CALLBACK(on_container_opened), ui, 0);
	w->died_id = g_signal_connect_object(session, "player-died",
		G_CALLBACK(on_player_died), ui, 0);
	/* M6: people, the court, quest messages and prompts; the town map's
	 * name plates come from the building directory */
	if (lf_session_get_npcs(session) != NULL)
		g_signal_connect_object(lf_session_get_npcs(session), "npc-activated",
		                        G_CALLBACK(on_npc_activated), ui, (GConnectFlags)0);
	if (lf_delves_get_for_session(session) != NULL)
		g_signal_connect_object(lf_delves_get_for_session(session), "board-activated",
		                        G_CALLBACK(on_delve_board), ui, (GConnectFlags)0);
	if (lf_town_watch_get_for_session(session) != NULL)
		g_signal_connect_object(lf_town_watch_get_for_session(session), "called",
		                        G_CALLBACK(on_watch_called), ui, (GConnectFlags)0);
	if (lf_session_get_crime(session) != NULL) {
		g_signal_connect_object(lf_session_get_crime(session), "court",
		                        G_CALLBACK(on_court), ui, (GConnectFlags)0);
		/* M7 parity: the guards' surrender prompt */
		g_signal_connect_object(lf_session_get_crime(session), "surrender-asked",
		                        G_CALLBACK(on_surrender_asked), ui, (GConnectFlags)0);
	}
	if (lf_session_get_quest_world(session) != NULL) {
		g_signal_connect_object(lf_session_get_quest_world(session), "show-message",
		                        G_CALLBACK(on_quest_message), ui, (GConnectFlags)0);
		g_signal_connect_object(lf_session_get_quest_world(session), "show-prompt",
		                        G_CALLBACK(on_quest_prompt), ui, (GConnectFlags)0);
	}
	/* M7 contract: the curses' texts, the Daedra, the end of the game */
	if (lf_session_get_curses(session) != NULL)
		g_signal_connect_object(lf_session_get_curses(session), "text-requested",
		                        G_CALLBACK(on_curse_text), ui, (GConnectFlags)0);
	if (lf_session_get_daedra_summoning(session) != NULL)
		g_signal_connect_object(lf_session_get_daedra_summoning(session), "summoned",
		                        G_CALLBACK(on_daedra_summoned), ui, (GConnectFlags)0);
	if (lf_session_get_main_quest(session) != NULL)
		g_signal_connect_object(lf_session_get_main_quest(session), "completed",
		                        G_CALLBACK(on_game_completed), ui, (GConnectFlags)0);
	if (lf_session_get_buildings(session) != NULL)
		lf_ui_exterior_automap_window_set_name_provider(ui,
			LF_AUTOMAP_NAME_PROVIDER(lf_session_get_buildings(session)));
	hooks = lf_session_get_hooks(session);
	if (hooks != NULL) {
		g_weak_ref_set(&w->hooks, hooks);
		w->inventory_hook = lf_hook_bus_connect(hooks, LF_HOOK_INVENTORY_CHANGED,
			on_inventory_changed, w, NULL, LF_HOOK_PRIORITY_LATE);
	}
	/* M14 (U14.5): open windows rebuild after a live skin switch */
	g_signal_connect(ui, "skin-changed", G_CALLBACK(on_skin_changed), NULL);
	w->installed = TRUE;
	return TRUE;
}

/*
 * crafting_allowed:
 * The gate of the crafting stations: debug.spellmaker-anywhere (M5), or
 * the guild window opening the station for a member whose rank allows
 * it (U6.2, lf_ui_guild_window_grants_station()).
 */
static gboolean
crafting_allowed(
	LfUiWindows    *w,
	LfUiWindowKind  kind
){
	g_autoptr(LfSession) session = NULL;
	gboolean allowed;

	session = lf_ui_windows_get_session(w);
	if (session == NULL)
		return FALSE;
	g_object_get(lf_session_get_config(session), "debug-spellmaker-anywhere", &allowed, NULL);
	return allowed || lf_ui_guild_window_grants_station(w, kind);
}

gboolean
lf_ui_windows_open(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || kind == LF_UI_WINDOW_KIND_LOOT)
		return FALSE;
	if (lf_ui_win_root_name(kind) == NULL)
		return FALSE;
	/* G7: the Overhauls picker is built on first open (lf.ui.open("overhauls") too) */
	if (kind == LF_UI_WINDOW_KIND_OVERHAULS && lf_ui_manager_get_frame(ui, LF_UI_OVERHAULS_WINDOW_NAME) == NULL)
		return lf_ui_overhauls_window_open(ui);
	/* M13 (U13.5): the estate windows are built on first open */
	if (lf_ui_estate_is_kind(kind) && !lf_ui_estate_ensure(ui))
		return FALSE;
	/* M13 (U13.9): the activity windows are built on first open */
	if (lf_ui_activities_is_kind(kind) && !lf_ui_activities_ensure(ui))
		return FALSE;
	/* M18 (U18.3): the realty window is built on first open, online only */
	if (kind == LF_UI_WINDOW_KIND_REALTY && !lf_ui_realty_window_ensure(ui))
		return FALSE;
	/* the crafting stations: debug.spellmaker-anywhere, or a guild
	 * hall's service (M6, U6.2) */
	if ((kind == LF_UI_WINDOW_KIND_SPELLMAKER || kind == LF_UI_WINDOW_KIND_POTION_MAKER ||
	     kind == LF_UI_WINDOW_KIND_ITEM_MAKER) && !crafting_allowed(w, kind))
		return FALSE;
	/* opening the inventory replaces the loot view of the same art */
	if (kind == LF_UI_WINDOW_KIND_INVENTORY && kind_is_open(w, LF_UI_WINDOW_KIND_LOOT))
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_LOOT);
	return open_kind(w, kind);
}

gboolean
lf_ui_windows_open_loot(
	LfUiManager *ui,
	LfContainer *container
){
	g_autoptr(LfHookEvent) args = NULL;
	g_autofree gchar *load_id = NULL;
	LfUiWindows *w;
	const gchar *kind;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_CONTAINER(container), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || kind_root(w, LF_UI_WINDOW_KIND_LOOT) == NULL)
		return FALSE;
	if (kind_is_open(w, LF_UI_WINDOW_KIND_INVENTORY))
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_INVENTORY);
	g_set_object(&w->loot, container);
	if (!open_kind(w, LF_UI_WINDOW_KIND_LOOT))
		return FALSE;

	args = lf_hook_event_new(LF_HOOK_UI_EVENT);
	load_id = g_strdup_printf("%" G_GUINT64_FORMAT, lf_container_get_load_id(container));
	lf_hook_event_set_string(args, "container-load-id", load_id);
	if (lf_container_get_name(container) != NULL)
		lf_hook_event_set_string(args, "container-name", lf_container_get_name(container));
	kind = lf_enum_to_nick(LF_TYPE_CONTAINER_KIND, (gint)lf_container_get_kind(container));
	if (kind != NULL)
		lf_hook_event_set_string(args, "kind", kind);
	lf_ui_manager_fire_event(ui, "LOOT_OPENED", args);
	return TRUE;
}

gboolean
lf_ui_windows_close(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	gint index;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || !kind_is_open(w, kind))
		return FALSE;
	/* the lanes' windows close themselves (WINDOW_CLOSED included) */
	if (self_managed(kind)) {
		g_array_remove_index(w->stack, (guint)stack_find(w, kind));
		if (kind == LF_UI_WINDOW_KIND_TRAVEL_MAP) {
			lf_ui_travel_map_window_close(ui);
		} else if (kind == LF_UI_WINDOW_KIND_AUTOMAP) {
			lf_ui_automap_window_close(ui);
		} else if (kind == LF_UI_WINDOW_KIND_DAEDRA_SUMMONED) {
			/* the window itself closes (a waiting offer is refused):
			 * hiding only its root left the model open, so its FLC
			 * kept drawing over the world and the offer stayed open */
			if (lf_ui_daedra_window_get_open(ui) != NULL) {
				lf_ui_daedra_window_close(lf_ui_daedra_window_get_open(ui));
			} else {
				root = kind_root(w, kind);
				if (root != NULL)
					lf_ui_frame_hide(root);
			}
		} else {
			lf_ui_exterior_automap_window_close(ui);
		}
		if (w->stack->len == 0)
			w->next_level = WINDOWS_BASE_LEVEL;
		return TRUE;
	}
	index = stack_find(w, kind);
	g_array_remove_index(w->stack, (guint)index);
	root = kind_root(w, kind);
	if (root != NULL)
		lf_ui_frame_hide(root);

	/* per-window clean-up */
	if (kind == LF_UI_WINDOW_KIND_LOOT) {
		g_clear_object(&w->loot);
		inventory_view_clear(&w->inv[1]);
	} else if (kind == LF_UI_WINDOW_KIND_INVENTORY) {
		inventory_view_clear(&w->inv[0]);
	}
	if (w->stack->len == 0)
		w->next_level = WINDOWS_BASE_LEVEL;
	lf_ui_win_fire(w, "WINDOW_CLOSED", kind_nick(kind));

	/* a dead player who leaves the load window is back at the death
	 * screen, unless the death already returned to a front end's title */
	session = lf_ui_windows_get_session(w);
	if (kind == LF_UI_WINDOW_KIND_LOAD && session != NULL &&
	    lf_session_is_player_dead(session) && !kind_is_open(w, LF_UI_WINDOW_KIND_DEATH)) {
		g_autoptr(LfFrontEnd) front_end = NULL;

		front_end = (LfFrontEnd *)g_weak_ref_get(&w->front_end);
		if (front_end == NULL ||
		    lf_front_end_get_stage(front_end) == LF_FRONT_END_STAGE_GAME) {
			open_kind(w, LF_UI_WINDOW_KIND_DEATH);
			lf_ui_death_screen_reset(w, TRUE);
		}
	}
	return TRUE;
}

gboolean
lf_ui_windows_is_open(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	return w != NULL && kind_is_open(w, kind);
}

gboolean
lf_ui_windows_any_open(LfUiManager *ui)
{
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL)
		return FALSE;
	stack_prune(w);
	return w->stack->len > 0;
}

/*
 * lf_ui_windows_handle_action:
 * The death screen swallows everything (Escape steps it on once its
 * art shows); Escape closes the topmost window, or opens the pause menu
 * when none is open; the inventory key toggles the inventory, opening
 * it over (and closing) whatever else is open.
 */
gboolean
lf_ui_windows_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || !w->installed)
		return FALSE;
	stack_prune(w);

	if (w->stack->len > 0 &&
	    g_array_index(w->stack, LfUiWindowKind, w->stack->len - 1) == LF_UI_WINDOW_KIND_DEATH) {
		if (strcmp(action, "pause") == 0 && w->death_ready)
			lf_ui_death_screen_advance(w);
		return TRUE;
	}

	/* the Daedra summoned window is modal like DFU's (its Y / N, clicks
	 * and keys are its own): the game's keys do nothing while it shows,
	 * Escape acts as its own Escape (a click once answered) */
	if (lf_ui_daedra_window_get_open(ui) != NULL) {
		if (strcmp(action, "pause") == 0)
			lf_ui_daedra_window_key(lf_ui_daedra_window_get_open(ui), "Escape");
		return TRUE;
	}

	/* M7 parity (U7.3): transport, notebook, status */
	if (lf_ui_parity_handle_action(ui, action))
		return TRUE;

	/* M8 (U8.2): the quest log (J) */
	if (lf_ui_guidance_handle_action(ui, action))
		return TRUE;

	/* M8 (U8.3): the macro window (O), the key bindings (K), Escape lets
	 * carried bar content go */
	if (lf_ui_action_bars_handle_action(ui, action))
		return TRUE;

	/* M8 (U8.4): the HUD layout editor (End) */
	if (lf_ui_hud_layout_window_handle_action(ui, action))
		return TRUE;

	/* M8 (U8.5): the skills tracker (Comma), reputation (Period),
	 * achievements (Semicolon) */
	if (lf_ui_character_windows_handle_action(ui, action))
		return TRUE;

	/* M8 (U8.6): the developer console (Grave) */
	if (lf_ui_frontend_windows_handle_action(ui, action))
		return TRUE;

	/* M8 (U8.8): a map pin here (Slash), the dungeon sense (Backslash) */
	if (lf_ui_explore_handle_action(ui, action))
		return TRUE;

	/* M10 (U10.1): the map key, the held map, and with ui.map-window
	 * unified the automap (M) and travel-map actions */
	if (lf_ui_map_window_handle_action(ui, action))
		return TRUE;

	/* M10 (U10.3): the holdings (KPEnter), the call (Pause) */
	if (lf_ui_steeds_handle_action(ui, action))
		return TRUE;

	/* M11 (U11.1): the loot codex */
	if (lf_ui_gear_handle_action(ui, action))
		return TRUE;

	/* M12 (U12.5): the delve window (keypad plus) */
	if (lf_ui_delves_handle_action(ui, action))
		return TRUE;

	/* G9: the perks window */
	if (lf_ui_perks_handle_action(ui, action))
		return TRUE;

	/* M13 (U13.1): professions (G), the materials bag (keypad 1), the
	 * fish key striking a craft */
	if (lf_ui_professions_handle_action(ui, action))
		return TRUE;

	/* M13 (U13.2): the world quest board (keypad 2) */
	if (lf_ui_world_quests_handle_action(ui, action))
		return TRUE;

	/* M13 (U13.3): the hunt board (keypad 3) */
	if (lf_ui_hunts_handle_action(ui, action))
		return TRUE;

	/* M21 (U21.2): the appearance collection and the transmogrifier (unbound) */
	if (lf_ui_transmog_handle_action(ui, action))
		return TRUE;

	/* M13 (U13.5): the estate windows (keypad 4) */
	if (lf_ui_estate_handle_action(ui, action))
		return TRUE;

	/* M13 (U13.8): the law page */
	if (lf_ui_law_window_handle_action(ui, action))
		return TRUE;

	/* gaps (G10, U13.7): the survival page (unbound by default) */
	if (lf_ui_survival_window_handle_action(ui, action))
		return TRUE;

	/* M13 (U13.9): the activities of the place (Enter) */
	if (lf_ui_activities_handle_action(ui, action))
		return TRUE;

	/* M15 (U15.1): the helm, the anchor, the sails (unbound by default) */
	if (lf_ui_sea_handle_action(ui, action))
		return TRUE;

	/* M15 (U15.3): go below to the cabin, or back up (unbound by default) */
	if (lf_ui_captain_handle_action(ui, action))
		return TRUE;

	/* M18 (U18.3): the realty window (unbound) */
	if (lf_ui_realty_window_handle_action(ui, action))
		return TRUE;

	if (strcmp(action, "pause") == 0) {
		LfUiWindowKind top;

		if (w->stack->len == 0)
			return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_PAUSE);
		top = g_array_index(w->stack, LfUiWindowKind, w->stack->len - 1);
		/* a dialog inside the window closes before the window */
		if ((top == LF_UI_WINDOW_KIND_INVENTORY || top == LF_UI_WINDOW_KIND_LOOT) &&
		    w->inv[top == LF_UI_WINDOW_KIND_LOOT ? 1 : 0].info != NULL) {
			g_clear_pointer(&w->inv[top == LF_UI_WINDOW_KIND_LOOT ? 1 : 0].info, g_free);
			g_clear_object(&w->inv[top == LF_UI_WINDOW_KIND_LOOT ? 1 : 0].info_item);
			lf_ui_inventory_window_refresh(w, top == LF_UI_WINDOW_KIND_LOOT);
			return TRUE;
		}
		if (top == LF_UI_WINDOW_KIND_PAUSE && w->confirm_quit) {
			w->confirm_quit = FALSE;
			lf_ui_pause_menu_refresh(w);
			return TRUE;
		}
		if ((top == LF_UI_WINDOW_KIND_SAVE || top == LF_UI_WINDOW_KIND_LOAD) &&
		    w->confirm != LF_UI_WIN_CONFIRM_NONE) {
			w->confirm = LF_UI_WIN_CONFIRM_NONE;
			lf_ui_save_window_refresh(w);
			return TRUE;
		}
		lf_ui_windows_close(ui, top);
		return TRUE;
	}

	/* M4: the character sheet and the rest window toggle like the
	 * inventory, closing whatever else is open first; M5: so do the
	 * spellbook (cast-spell, spellbook) and the use magic item window */
	if (strcmp(action, "character-sheet") == 0 || strcmp(action, "rest") == 0 ||
	    strcmp(action, "cast-spell") == 0 || strcmp(action, "spellbook") == 0 ||
	    strcmp(action, "use-magic-item") == 0 || strcmp(action, "spellmaker") == 0 ||
	    strcmp(action, "potion-maker") == 0 || strcmp(action, "item-maker") == 0) {
		LfUiWindowKind kind;

		if (strcmp(action, "rest") == 0)
			kind = LF_UI_WINDOW_KIND_REST;
		else if (strcmp(action, "character-sheet") == 0)
			kind = LF_UI_WINDOW_KIND_CHARACTER_SHEET;
		else if (strcmp(action, "use-magic-item") == 0)
			kind = LF_UI_WINDOW_KIND_USE_MAGIC_ITEM;
		/* M5 integration: the crafting stations (debug.spellmaker-anywhere) */
		else if (strcmp(action, "spellmaker") == 0)
			kind = LF_UI_WINDOW_KIND_SPELLMAKER;
		else if (strcmp(action, "potion-maker") == 0)
			kind = LF_UI_WINDOW_KIND_POTION_MAKER;
		else if (strcmp(action, "item-maker") == 0)
			kind = LF_UI_WINDOW_KIND_ITEM_MAKER;
		else
			kind = LF_UI_WINDOW_KIND_SPELLBOOK;
		if (kind_is_open(w, kind))
			return lf_ui_windows_close(ui, kind);
		/* a refused station leaves the open windows alone */
		if ((kind == LF_UI_WINDOW_KIND_SPELLMAKER || kind == LF_UI_WINDOW_KIND_POTION_MAKER ||
		     kind == LF_UI_WINDOW_KIND_ITEM_MAKER) && !crafting_allowed(w, kind))
			return FALSE;
		while (w->stack->len > 0) {
			LfUiWindowKind top;

			top = g_array_index(w->stack, LfUiWindowKind, w->stack->len - 1);
			if (!lf_ui_windows_close(ui, top))
				g_array_remove_index(w->stack, w->stack->len - 1);
		}
		return lf_ui_windows_open(ui, kind);
	}

	/* The travel-map action toggles the world map.  M (automap) is the
	 * map key: the local map, then the world map, then closed.  A travel
	 * refusal (indoors, enemies near) closes the local map instead, which
	 * is what a second M did before the world map shared the key. */
	if (strcmp(action, "travel-map") == 0 || strcmp(action, "automap") == 0) {
		gboolean travel;
		gboolean local;

		travel = strcmp(action, "travel-map") == 0;
		local = kind_is_open(w, LF_UI_WINDOW_KIND_AUTOMAP) ||
		        kind_is_open(w, LF_UI_WINDOW_KIND_EXTERIOR_AUTOMAP);
		if (travel && kind_is_open(w, LF_UI_WINDOW_KIND_TRAVEL_MAP))
			return lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_TRAVEL_MAP);
		if (!travel && kind_is_open(w, LF_UI_WINDOW_KIND_TRAVEL_MAP))
			return lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_TRAVEL_MAP);
		while (w->stack->len > 0) {
			LfUiWindowKind top;

			top = g_array_index(w->stack, LfUiWindowKind, w->stack->len - 1);
			if (!lf_ui_windows_close(ui, top))
				g_array_remove_index(w->stack, w->stack->len - 1);
		}
		if (travel || local) {
			g_autoptr(GError) error = NULL;

			/* local map open: M steps to the world map.  Refused, the
			 * local map stays closed. */
			if (!lf_ui_travel_map_window_toggle(ui, &error))
				return TRUE;
		} else if (lf_ui_automap_toggle(ui)) {
			/* the place's own map */
		} else {
			g_autoptr(GError) error = NULL;

			if (!lf_ui_travel_map_window_toggle(ui, &error))
				return FALSE;
		}
		stack_prune(w);
		return TRUE;
	}

	/* M6: the quest journal (L) toggles like the inventory */
	if (strcmp(action, "quest-journal") == 0) {
		g_autoptr(GError) error = NULL;

		if (kind_is_open(w, LF_UI_WINDOW_KIND_QUEST_JOURNAL))
			return lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL);
		while (w->stack->len > 0) {
			LfUiWindowKind top;

			top = g_array_index(w->stack, LfUiWindowKind, w->stack->len - 1);
			if (!lf_ui_windows_close(ui, top))
				g_array_remove_index(w->stack, w->stack->len - 1);
		}
		return lf_ui_quest_journal_window_open(ui, &error);
	}

	if (strcmp(action, "inventory") == 0) {
		g_autoptr(LfSession) owner = NULL;

		if (kind_is_open(w, LF_UI_WINDOW_KIND_INVENTORY))
			return lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_INVENTORY);
		/* M7 (special lane request 7): a beast has no inventory (DFU
		 * LycanthropyEffect.GetSuppressInventory), the HUD says so */
		owner = lf_ui_windows_get_session(w);
		if (owner != NULL && lf_session_get_player(owner) != NULL &&
		    lf_entity_get_effects(LF_ENTITY(lf_session_get_player(owner))) != NULL) {
			LfCurseRefusal refusal;

			refusal = lf_curses_check_inventory(lf_entity_get_effects(LF_ENTITY(lf_session_get_player(owner))));
			if (refusal != LF_CURSE_REFUSAL_NONE) {
				lf_session_post_message(owner, lf_curses_refusal_message(refusal));
				return TRUE;
			}
		}
		while (w->stack->len > 0) {
			LfUiWindowKind top;

			top = g_array_index(w->stack, LfUiWindowKind, w->stack->len - 1);
			if (!lf_ui_windows_close(ui, top))
				g_array_remove_index(w->stack, w->stack->len - 1);
		}
		return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_INVENTORY);
	}
	return FALSE;
}

/*
 * lf_ui_windows_map_wheel:
 * The first open map owns the wheel, so a scroll never also turns an
 * action-bar page or the camera.
 */
gboolean
lf_ui_windows_map_wheel(
	LfUiManager *ui,
	gfloat       notches,
	gfloat       x,
	gfloat       y
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if (lf_ui_travel_map_window_wheel(ui, notches, x, y))
		return TRUE;
	if (lf_ui_automap_window_wheel(ui, notches))
		return TRUE;
	if (lf_ui_exterior_automap_window_wheel(ui, notches))
		return TRUE;
	if (lf_ui_map_window_wheel(ui, notches))
		return TRUE;
	return FALSE;
}

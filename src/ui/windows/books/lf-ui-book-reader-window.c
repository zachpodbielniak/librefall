/*
 * lf-ui-book-reader-window.c - reading a book from ARENA2/BOOKS
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Ported from Daggerfall Unity's
 * Game/UserInterfaceWindows/DaggerfallBookReaderWindow.cs (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): the native art
 * BOOK00I0.IMG, pagePanelPositionClassic (10, 21) and
 * pagePanelSizeClassic (300, 159), the next page (208, 188, 14, 8),
 * previous page (181, 188, 14, 8) and exit (277, 187, 32, 10) buttons,
 * the mouse wheel turning pages, CreateBookLabels' token handling (font
 * prefix: font number - 1; justify left / centre; a blank line resets
 * the alignment) and the open book sound.
 *
 * Layout: every BOK page is cut into shown lines (the page's text tokens
 * up to each new line, then word wrapped to the panel); the shown lines
 * fill pages of the panel's height, a BOK page always starting a new
 * one.  Each shown line is one FontString with its own font and
 * justification.  The view state lives on the manager as object data
 * ("lf-ui-book-reader").
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"

#include <string.h>

#define BOOK_STATE_KEY   "lf-ui-book-reader"
#define BOOK_ART         "classic:BOOK00I0.IMG"
#define BOOK_PAGE_X      (10.0f)
#define BOOK_PAGE_Y      (21.0f)
#define BOOK_PAGE_W      (300.0f)
#define BOOK_PAGE_H      (159.0f)
/* the line height without a skin to measure (FONT0003's glyphs) */
#define BOOK_LINE_H      (8.0f)
/* the classic fonts the font prefix names: FONT0000 .. FONT0004 */
#define BOOK_FONT_COUNT  (5)

enum {
	BOOK_NEXT,
	BOOK_PREVIOUS,
	BOOK_EXIT
};

/* one shown line */
typedef struct {
	gchar    *text;
	gint      font;       /* -1: the skin's default */
	gboolean  centred;
	gboolean  page_start; /* the first line of a BOK page */
} BookLine;

typedef struct {
	GArray   *lines;      /* BookLine */
	GArray   *pages;      /* guint: the first line of each shown page */
	guint     page;
	gchar    *title;
	gboolean  open;
} BookState;

static void
book_line_clear(gpointer data)
{
	g_free(((BookLine *)data)->text);
}

static void
book_state_free(gpointer data)
{
	BookState *state;

	state = (BookState *)data;
	g_array_unref(state->lines);
	g_array_unref(state->pages);
	g_free(state->title);
	g_free(state);
}

static BookState *
book_state(LfUiManager *ui)
{
	return (BookState *)g_object_get_data(G_OBJECT(ui), BOOK_STATE_KEY);
}

/* "FONT0003.FNT" for font prefix 4, NULL for the default */
static gchar *
font_name(gint font)
{
	if (font < 0 || font >= BOOK_FONT_COUNT)
		return NULL;
	return g_strdup_printf("FONT%04d.FNT", font);
}

/* the height of a line in @font (-1: the skin's default) */
static gfloat
line_height(
	LfUiWindows *w,
	gint         font
){
	g_autofree gchar *name = NULL;
	LfUiSkin *skin;
	gfloat height;

	skin = lf_ui_manager_get_skin(w->ui);
	name = font_name(font);
	if (skin != NULL && lf_ui_skin_measure_text(skin, name, "Ag", NULL, &height) && height >= 4.0f)
		return height;
	return BOOK_LINE_H;
}

/* one logical line of a page, word wrapped into shown lines */
static void
add_wrapped(
	LfUiWindows *w,
	BookState   *state,
	GString     *text,
	gint         font,
	gboolean     centred,
	gboolean    *page_start
){
	g_autofree gchar *wrapped = NULL;
	g_auto(GStrv) pieces = NULL;
	guint i;

	wrapped = lf_ui_win_wrap(w, text->str, BOOK_PAGE_W);
	pieces = g_strsplit(wrapped != NULL ? wrapped : "", "\n", -1);
	for (i = 0; pieces[i] != NULL; i++) {
		BookLine line;

		line.text = g_strdup(pieces[i]);
		line.font = font;
		line.centred = centred;
		line.page_start = *page_start;
		*page_start = FALSE;
		g_array_append_val(state->lines, line);
	}
	g_string_truncate(text, 0);
}

/*
 * layout:
 * CreateBookLabels per BOK page, then the shown pages by line height.
 */
static gboolean
layout(
	LfUiWindows  *w,
	BookState    *state,
	LfBookFile   *book,
	GError      **error
){
	g_autoptr(GString) text = NULL;
	gfloat used;
	guint lines;
	guint p;
	guint i;

	g_array_set_size(state->lines, 0);
	g_array_set_size(state->pages, 0);
	state->page = 0;
	text = g_string_new(NULL);
	for (p = 0; p < lf_book_file_get_page_count(book); p++) {
		g_autoptr(GPtrArray) tokens = NULL;
		gboolean page_start;
		gboolean centred;
		gboolean line_has_text;
		gint font;

		tokens = lf_book_file_get_page_tokens(book, p, error);
		if (tokens == NULL)
			return FALSE;
		page_start = TRUE;
		centred = FALSE;
		font = -1;
		line_has_text = FALSE;
		for (i = 0; i < tokens->len; i++) {
			const LfTextToken *token;

			token = (const LfTextToken *)g_ptr_array_index(tokens, i);
			switch (token->type) {
			case LF_TEXT_TOKEN_TEXT:
				if (token->text != NULL)
					g_string_append(text, token->text);
				line_has_text = TRUE;
				break;
			case LF_TEXT_TOKEN_FONT:
				font = CLAMP(token->x - 1, 0, BOOK_FONT_COUNT - 1);
				break;
			case LF_TEXT_TOKEN_JUSTIFY_CENTER:
				centred = TRUE;
				break;
			case LF_TEXT_TOKEN_JUSTIFY_LEFT:
				centred = FALSE;
				break;
			case LF_TEXT_TOKEN_POSITION:
				/* a tab: a space keeps the words apart */
				if (text->len > 0)
					g_string_append_c(text, ' ');
				break;
			case LF_TEXT_TOKEN_NEW_LINE:
				add_wrapped(w, state, text, font, centred, &page_start);
				/* an empty line resets the alignment (DFU) */
				if (!line_has_text)
					centred = FALSE;
				line_has_text = FALSE;
				break;
			case LF_TEXT_TOKEN_END_OF_PAGE:
			case LF_TEXT_TOKEN_END_OF_RECORD:
			case LF_TEXT_TOKEN_SAME_LINE_OFFSET:
			case LF_TEXT_TOKEN_PULL_PRECEDING:
			case LF_TEXT_TOKEN_INPUT_CURSOR:
			case LF_TEXT_TOKEN_SUBRECORD_SEPARATOR:
			case LF_TEXT_TOKEN_OTHER:
			default:
				break;
			}
		}
		if (text->len > 0)
			add_wrapped(w, state, text, font, centred, &page_start);
	}
	if (state->lines->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the book has no text");
		return FALSE;
	}

	/* --- the shown pages: lines in their fonts' heights --- */
	used = BOOK_PAGE_H + 1.0f;
	lines = 0;
	for (i = 0; i < state->lines->len; i++) {
		const BookLine *line;
		gfloat height;

		line = &g_array_index(state->lines, BookLine, i);
		height = line_height(w, line->font);
		if (lines == 0 || used + height > BOOK_PAGE_H || lines >= LF_UI_BOOK_READER_LINES ||
		    line->page_start) {
			g_array_append_val(state->pages, i);
			used = 0.0f;
			lines = 0;
		}
		used += height;
		lines++;
	}
	return TRUE;
}

/* the shown page's lines into the line frames */
static void
refresh(LfUiWindows *w)
{
	BookState *state;
	gfloat y;
	guint first;
	guint last;
	guint i;

	state = book_state(w->ui);
	if (state == NULL)
		return;
	y = BOOK_PAGE_Y;
	first = state->page < state->pages->len ? g_array_index(state->pages, guint, state->page) : 0;
	last = state->page + 1 < state->pages->len ? g_array_index(state->pages, guint, state->page + 1)
	       : state->lines->len;
	for (i = 0; i < LF_UI_BOOK_READER_LINES; i++) {
		LfUiFrame *frame;
		guint index;

		frame = lf_ui_win_getf(w, LF_TYPE_UI_FONT_STRING, "BookReaderWindowLine%u", i);
		if (frame == NULL)
			continue;
		index = first + i;
		if (state->pages->len == 0 || index >= last) {
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), NULL);
			lf_ui_frame_hide(frame);
			continue;
		}
		{
			const BookLine *line;
			g_autofree gchar *font = NULL;
			gfloat height;

			line = &g_array_index(state->lines, BookLine, index);
			font = font_name(line->font);
			height = line_height(w, line->font);
			lf_ui_win_place(frame, BOOK_PAGE_X, y, BOOK_PAGE_W, height);
			y += height;
			lf_ui_font_string_set_font(LF_UI_FONT_STRING(frame), font);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame),
			                              line->centred ? LF_UI_JUSTIFY_CENTER : LF_UI_JUSTIFY_LEFT);
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), line->text);
			lf_ui_frame_show(frame);
		}
	}
	{
		g_autofree gchar *number = NULL;

		number = state->pages->len > 0 ? g_strdup_printf("%u / %u", state->page + 1, state->pages->len)
		         : NULL;
		lf_ui_win_set_text(w, "BookReaderWindowPageNumber", number);
	}
}

static void
book_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	(void)args;
	switch (id) {
	case BOOK_NEXT:
		lf_ui_book_reader_window_turn(w->ui, 1);
		break;
	case BOOK_PREVIOUS:
		lf_ui_book_reader_window_turn(w->ui, -1);
		break;
	case BOOK_EXIT:
	default:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_BOOK_READER);
		break;
	}
}

/* the wheel turns pages; Left / Right as well */
static void
on_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	const gchar *key;

	(void)frame;
	(void)slot;
	w = (LfUiWindows *)user_data;
	key = args != NULL ? lf_hook_event_get_string(args, "key") : NULL;
	if (key == NULL)
		return;
	if (g_ascii_strcasecmp(key, "Right") == 0 || g_ascii_strcasecmp(key, "PageDown") == 0 ||
	    g_ascii_strcasecmp(key, "WheelDown") == 0)
		lf_ui_book_reader_window_turn(w->ui, 1);
	else if (g_ascii_strcasecmp(key, "Left") == 0 || g_ascii_strcasecmp(key, "PageUp") == 0 ||
	         g_ascii_strcasecmp(key, "WheelUp") == 0)
		lf_ui_book_reader_window_turn(w->ui, -1);
}

/*
 * on_show:
 * Opened without a book (lf.ui.open(), an addon): the first book of the
 * catalog, so the window never shows an empty page.
 */
static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GArray) ids = NULL;
	g_autoptr(LfBookFile) book = NULL;
	LfUiWindows *w;
	BookState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = (LfUiWindows *)user_data;
	state = book_state(w->ui);
	if (state == NULL || state->pages->len > 0)
		return;
	session = lf_ui_windows_get_session(w);
	if (session == NULL)
		return;
	ids = lf_book_catalog_list(lf_session_get_vfs(session));
	if (ids->len > 0)
		book = lf_book_catalog_open(lf_session_get_vfs(session), g_array_index(ids, gint, 0), NULL);
	if (book == NULL || !layout(w, state, book, NULL))
		return;
	g_free(state->title);
	state->title = g_strdup(lf_book_file_get_title(book));
	state->open = TRUE;
	refresh(w);
}

static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	BookState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = (LfUiWindows *)user_data;
	state = book_state(w->ui);
	if (state != NULL)
		state->open = FALSE;
	if (lf_ui_manager_get_focus(w->ui) == frame)
		lf_ui_manager_set_focus(w->ui, NULL);
}

static void
make_button(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gint          id,
	GError      **error
){
	LfUiFrame *button;

	button = lf_ui_win_make(w, "Button", name, panel, error);
	if (button == NULL)
		return;
	lf_ui_win_place(button, x, y, width, height);
	lf_ui_win_on_click(button, w, book_action, id);
}

/*
 * lf_ui_book_reader_window_create:
 * BookReaderWindow (dimmed) > BookReaderWindowPanel (320x200) >
 * BookReaderWindowArt (BOOK00I0.IMG), the line frames, the buttons and
 * the page number (librefall's addition, under the art's page buttons).
 */
LfUiFrame *
lf_ui_book_reader_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	BookState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_BOOK_READER_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_BOOK_READER_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(BookState, 1);
	state->lines = g_array_new(FALSE, FALSE, sizeof(BookLine));
	g_array_set_clear_func(state->lines, book_line_clear);
	state->pages = g_array_new(FALSE, FALSE, sizeof(guint));
	g_object_set_data_full(G_OBJECT(ui), BOOK_STATE_KEY, state, book_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_BOOK_READER_WINDOW_NAME, 0.6f, &panel, &local);
	child = lf_ui_win_make(w, "Texture", "BookReaderWindowArt", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_source(LF_UI_TEXTURE(child), BOOK_ART);
	}
	for (i = 0; i < LF_UI_BOOK_READER_LINES && local == NULL; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("BookReaderWindowLine%u", i);
		child = lf_ui_win_make(w, "FontString", name, panel, &local);
		if (child != NULL) {
			lf_ui_win_place(child, BOOK_PAGE_X, BOOK_PAGE_Y + (gfloat)i * BOOK_LINE_H, BOOK_PAGE_W,
			                BOOK_LINE_H);
			lf_ui_frame_hide(child);
		}
	}
	child = lf_ui_win_make(w, "FontString", "BookReaderWindowPageNumber", panel, &local);
	if (child != NULL) {
		lf_ui_win_place(child, 150.0f, 188.0f, 26.0f, 8.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_RIGHT);
	}
	make_button(w, panel, "BookReaderWindowNext", 208.0f, 188.0f, 14.0f, 8.0f, BOOK_NEXT, &local);
	make_button(w, panel, "BookReaderWindowPrevious", 181.0f, 188.0f, 14.0f, 8.0f, BOOK_PREVIOUS,
	            &local);
	make_button(w, panel, "BookReaderWindowExit", 277.0f, 187.0f, 32.0f, 10.0f, BOOK_EXIT, &local);
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_BOOK_READER_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_object_set_data(G_OBJECT(ui), BOOK_STATE_KEY, NULL);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_keyboard_enabled(root, TRUE);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_KEY_DOWN, on_key, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return root;
}

gboolean
lf_ui_book_reader_window_open_book(
	LfUiManager  *ui,
	LfBookFile   *book,
	GError      **error
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	BookState *state;
	LfUiFrame *root;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_BOOK_FILE(book), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = book_state(ui);
	root = lf_ui_manager_get_frame(ui, LF_UI_BOOK_READER_WINDOW_NAME);
	if (w == NULL || state == NULL || root == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "book reader: the window is not installed");
		return FALSE;
	}
	if (!layout(w, state, book, error))
		return FALSE;
	g_free(state->title);
	state->title = g_strdup(lf_book_file_get_title(book));
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_BOOK_READER)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "book reader: the window did not open");
		return FALSE;
	}
	state->open = TRUE;
	lf_ui_manager_set_focus(ui, root);
	refresh(w);
	/* DaggerfallBookReaderWindow.Setup: the open book sound */
	session = lf_ui_windows_get_session(w);
	if (session != NULL)
		lf_session_play_sound(session, lf_sound_clip_from_name("open-book"), NULL, 1.0f);
	return TRUE;
}

gboolean
lf_ui_book_reader_window_open_id(
	LfUiManager  *ui,
	gint          id,
	GError      **error
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfBookFile) book = NULL;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "book reader: no session");
		return FALSE;
	}
	book = lf_book_catalog_open(lf_session_get_vfs(session), id, error);
	if (book == NULL)
		return FALSE;
	return lf_ui_book_reader_window_open_book(ui, book, error);
}

gboolean
lf_ui_book_reader_window_open_item(
	LfUiManager  *ui,
	LfItem       *item,
	GError      **error
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	gint id;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (lf_item_get_group(item) != LF_ITEM_GROUP_BOOKS || lf_item_is_artifact(item)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "that is not a book to read");
		return FALSE;
	}
	w = lf_ui_windows_state_peek(ui);
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "book reader: no session");
		return FALSE;
	}
	id = lf_book_catalog_resolve_item(lf_session_get_vfs(session), item);
	if (id < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there are no books in ARENA2/%s",
		            LF_BOOK_CATALOG_DIR);
		return FALSE;
	}
	return lf_ui_book_reader_window_open_id(ui, id, error);
}

gboolean
lf_ui_book_reader_window_turn(
	LfUiManager *ui,
	gint         pages
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	BookState *state;
	gint page;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = book_state(ui);
	if (w == NULL || state == NULL || state->pages->len == 0)
		return FALSE;
	page = CLAMP((gint)state->page + pages, 0, (gint)state->pages->len - 1);
	if ((guint)page == state->page)
		return FALSE;
	state->page = (guint)page;
	refresh(w);
	/* ScrollBook: a page turn sound when the page changes */
	session = lf_ui_windows_get_session(w);
	if (session != NULL)
		lf_session_play_sound(session, lf_sound_clip_from_name("page-turn"), NULL, 1.0f);
	return TRUE;
}

gint
lf_ui_book_reader_window_get_page(
	LfUiManager *ui,
	guint       *out_count
){
	BookState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), -1);

	state = book_state(ui);
	if (out_count != NULL)
		*out_count = state != NULL ? state->pages->len : 0;
	if (state == NULL || state->pages->len == 0)
		return -1;
	return (gint)state->page;
}

const gchar *
lf_ui_book_reader_window_get_title(LfUiManager *ui)
{
	BookState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = book_state(ui);
	return state != NULL ? state->title : NULL;
}

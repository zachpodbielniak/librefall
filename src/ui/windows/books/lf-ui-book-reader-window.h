/*
 * lf-ui-book-reader-window.h - reading a book from ARENA2/BOOKS
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Daggerfall Unity's DaggerfallBookReaderWindow
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop): the
 * BOOK00I0.IMG art, the page panel at (10, 21) of 300 x 159, the page
 * buttons and exit at DFU's rectangles, the book's own fonts and
 * centring.  The pages are the user's BOK*.TXT pages (classic's paging)
 * instead of DFU's scrolled text; a page longer than the panel continues
 * on the next shown page.  See docs/ui/parity-windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_BOOK_READER_WINDOW_H
#define LF_UI_BOOK_READER_WINDOW_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_UI_BOOK_READER_WINDOW_NAME:
 *
 * Global name of the book reader's root frame (#LfUiWindowKind
 * %LF_UI_WINDOW_KIND_BOOK_READER).  Parts: "BookReaderWindowArt",
 * "BookReaderWindowLine0" .. (one FontString per shown line),
 * "BookReaderWindowNext", "BookReaderWindowPrevious",
 * "BookReaderWindowExit", "BookReaderWindowPageNumber".
 */
#define LF_UI_BOOK_READER_WINDOW_NAME "BookReaderWindow"

/**
 * LF_UI_BOOK_READER_LINES:
 *
 * Line frames of the page panel (the most lines a page shows).
 */
#define LF_UI_BOOK_READER_LINES (24)

/**
 * lf_ui_book_reader_window_create:
 * @ui: the UI manager
 * @session: the session (weak)
 * @error: return location for a #GError
 *
 * Builds the window hidden (lf_ui_parity_install() calls it).  Opened
 * without a book (lf_ui_windows_open(), `lf.ui.open("book-reader")`) it
 * shows the first book of the catalog.
 *
 * Returns: (transfer none) (nullable): the root, or %NULL with
 *   %LF_ERROR_FAILED when it exists
 */
LfUiFrame *
lf_ui_book_reader_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_book_reader_window_open_book:
 * @ui: the UI manager
 * @book: the book to show
 * @error: return location for a #GError
 *
 * Lays the book out (the first page) and opens the window.
 *
 * Returns: %TRUE when open; %LF_ERROR_NOT_FOUND when the window is not
 *   installed, %LF_ERROR_INVALID_DATA for a book without pages
 */
gboolean
lf_ui_book_reader_window_open_book(
	LfUiManager  *ui,
	LfBookFile   *book,
	GError      **error
);

/**
 * lf_ui_book_reader_window_open_id:
 * @ui: the UI manager
 * @id: a book id (BOKnnnnn.TXT)
 * @error: return location for a #GError
 *
 * Returns: %TRUE when open; the catalog's or the window's error
 */
gboolean
lf_ui_book_reader_window_open_id(
	LfUiManager  *ui,
	gint          id,
	GError      **error
);

/**
 * lf_ui_book_reader_window_open_item:
 * @ui: the UI manager
 * @item: a book (items group %LF_ITEM_GROUP_BOOKS)
 * @error: return location for a #GError
 *
 * DaggerfallBookReaderWindow.OpenBook(item): the item's book
 * (lf_book_catalog_resolve_item()).
 *
 * Returns: %TRUE when open; %LF_ERROR_NOT_ALLOWED for an item that is
 *   no book or an artifact, else as lf_ui_book_reader_window_open_id()
 */
gboolean
lf_ui_book_reader_window_open_item(
	LfUiManager  *ui,
	LfItem       *item,
	GError      **error
);

/**
 * lf_ui_book_reader_window_turn:
 * @ui: the UI manager
 * @pages: pages to turn (negative: back)
 *
 * Returns: %TRUE when the shown page changed
 */
gboolean
lf_ui_book_reader_window_turn(
	LfUiManager *ui,
	gint         pages
);

/**
 * lf_ui_book_reader_window_get_page:
 * @ui: the UI manager
 * @out_count: (out) (optional): pages of the open book
 *
 * Returns: the shown page (0 based), -1 without a book
 */
gint
lf_ui_book_reader_window_get_page(
	LfUiManager *ui,
	guint       *out_count
);

/**
 * lf_ui_book_reader_window_get_title:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the open book's title
 */
const gchar *
lf_ui_book_reader_window_get_title(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_BOOK_READER_WINDOW_H */

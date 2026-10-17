/*
 * lf-book-file.h - Daggerfall BOOKS/BOK*.TXT reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BOOK_FILE_H
#define LF_BOOK_FILE_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_BOOK_HEADER_SIZE:
 *
 * Bytes of the fixed book header before the page offset table.
 */
#define LF_BOOK_HEADER_SIZE (236)

#define LF_TYPE_BOOK_FILE (lf_book_file_get_type())

G_DECLARE_FINAL_TYPE(LfBookFile, lf_book_file, LF, BOOK_FILE, GObject)

/**
 * LfBookFile:
 *
 * A book from ARENA2/BOOKS: a header (title, author, "naughty" flag,
 * price, page count, page offsets) followed by pages of TEXT.RSC-style
 * tokens, each ending at an end-of-page byte (0xf6).
 *
 * Ported from Daggerfall Unity's BookFile (MIT).
 */

/**
 * lf_book_file_message_to_filename:
 * @message: a book item's message value
 *
 * DFU's messageToBookFilename(): the low byte selects the book.
 *
 * Returns: (transfer full): the file name, e.g. "BOK00042.TXT"
 */
gchar *
lf_book_file_message_to_filename(gint message);

/**
 * lf_book_file_new_from_bytes:
 * @bytes: the file contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the book, or %NULL with
 *   %LF_ERROR_INVALID_DATA (a truncated header or page table, a page
 *   offset outside the file)
 */
LfBookFile *
lf_book_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_book_file_new_from_file:
 * @path: path to a BOK*.TXT file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the book, or %NULL
 */
LfBookFile *
lf_book_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_book_file_get_title:
 * @self: an #LfBookFile
 *
 * Returns: (transfer none): the title
 */
const gchar *
lf_book_file_get_title(LfBookFile *self);

/**
 * lf_book_file_get_author:
 * @self: an #LfBookFile
 *
 * Returns: (transfer none): the author
 */
const gchar *
lf_book_file_get_author(LfBookFile *self);

/**
 * lf_book_file_is_naughty:
 * @self: an #LfBookFile
 *
 * Returns: %TRUE when the flag field reads "naughty" (adult content)
 */
gboolean
lf_book_file_is_naughty(LfBookFile *self);

/**
 * lf_book_file_get_raw_price:
 * @self: an #LfBookFile
 *
 * Returns: the price field as stored in the header
 */
guint32
lf_book_file_get_raw_price(LfBookFile *self);

/**
 * lf_book_file_get_price:
 * @self: an #LfBookFile
 *
 * The price classic actually uses: the header field is ignored and a
 * value in 300..800 is drawn from the classic generator seeded with the
 * file's first four bytes (as DFU does for every BOK file).
 *
 * Returns: the price
 */
guint
lf_book_file_get_price(LfBookFile *self);

/**
 * lf_book_file_get_page_count:
 * @self: an #LfBookFile
 *
 * Returns: the number of pages
 */
guint
lf_book_file_get_page_count(LfBookFile *self);

/**
 * lf_book_file_get_page_offset:
 * @self: an #LfBookFile
 * @page: a page index
 *
 * Returns: the page's file offset, or 0 when out of range
 */
guint32
lf_book_file_get_page_offset(
	LfBookFile *self,
	guint       page
);

/**
 * lf_book_file_get_page_tokens:
 * @self: an #LfBookFile
 * @page: a page index
 * @error: return location for a #GError
 *
 * Tokenizes from the page offset up to its end-of-page byte (or the end
 * of the file) with lf_text_rsc_parse_tokens().
 *
 * Returns: (transfer full) (element-type LfTextToken) (nullable): the
 *   tokens, or %NULL with %LF_ERROR_NOT_FOUND for a bad page index or
 *   the tokenizer's error
 */
GPtrArray *
lf_book_file_get_page_tokens(
	LfBookFile  *self,
	guint        page,
	GError     **error
);

/**
 * lf_book_file_new_from_localized:
 * @text: a Daggerfall Unity localized book (`BOKnnnnn-LOC.txt`, UTF-8)
 * @length: length of @text in bytes, or -1 when it is nul-terminated
 * @error: return location for a #GError
 *
 * Reads a localized book: `Title:`, `Author:`, `IsNaughty:` (True /
 * False), `Price:`, `IsUnique:` and `WhenVarSet:` header lines up to
 * `Content:`; every later line is content in Daggerfall Unity's book
 * markup (`[/center]`, `[/left]`, `[/font=N]`), one new line token per
 * line.  The book has one page holding all of the content (the reader
 * lays it out); its price is the header's price.
 *
 * Returns: (transfer full) (nullable): the book, or %NULL with
 *   %LF_ERROR_INVALID_DATA (not UTF-8, no `Content:` line, a bad
 *   `IsNaughty:` or `Price:`)
 */
LfBookFile *
lf_book_file_new_from_localized(
	const gchar  *text,
	gssize        length,
	GError      **error
);

G_END_DECLS

#endif /* LF_BOOK_FILE_H */

/*
 * lf-book-catalog.h - the books of the user's ARENA2/BOOKS
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Daggerfall Unity's ItemHelper book helpers
 * (GetBookFileName, GetRandomBookID, the book's title as the item name;
 * MIT License, Copyright (C) 2009-2023 Daggerfall Workshop).  No book
 * text is stored in librefall: the catalog lists and opens the user's
 * BOK*.TXT files.  See docs/items/books.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BOOK_CATALOG_H
#define LF_BOOK_CATALOG_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_BOOK_CATALOG_DIR:
 *
 * The directory of the books inside ARENA2.
 */
#define LF_BOOK_CATALOG_DIR "BOOKS"

/**
 * LF_BOOK_CATALOG_MAX_ID:
 *
 * The highest book id a file name can carry (the message's low byte).
 */
#define LF_BOOK_CATALOG_MAX_ID (255)

/**
 * lf_book_catalog_list:
 * @vfs: the data
 *
 * The ids of the BOK*.TXT files in ARENA2/BOOKS whose names are
 * "BOK" + five digits + ".TXT" (any case) and whose id is at most
 * %LF_BOOK_CATALOG_MAX_ID.
 *
 * Returns: (transfer full) (element-type gint): the ids, ascending
 *   (empty without books)
 */
GArray *
lf_book_catalog_list(LfVfs *vfs);

/**
 * lf_book_catalog_find_path:
 * @vfs: the data
 * @id: a book id
 *
 * Returns: (transfer full) (nullable): the file's path, %NULL when the
 *   book is missing
 */
gchar *
lf_book_catalog_find_path(
	LfVfs *vfs,
	gint   id
);

/**
 * lf_book_catalog_open:
 * @vfs: the data
 * @id: a book id
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the book; %NULL with
 *   %LF_ERROR_NOT_FOUND for a missing file, or the reader's error
 */
LfBookFile *
lf_book_catalog_open(
	LfVfs   *vfs,
	gint     id,
	GError **error
);

/**
 * lf_book_catalog_pick:
 * @vfs: the data
 * @seed: any number (an item's uid)
 *
 * GetRandomBookID made deterministic: the book at @seed modulo the
 * catalog's size.
 *
 * Returns: a book id, -1 without books
 */
gint
lf_book_catalog_pick(
	LfVfs   *vfs,
	guint64  seed
);

/**
 * lf_book_catalog_resolve_item:
 * @vfs: the data
 * @item: an item of the books group
 *
 * The book of @item: its message's book when that file exists; else
 * one is picked with lf_book_catalog_pick() from the item's uid and
 * stored as the item's message, so the item keeps its book (and saves
 * it).  Loot made before M7 carries message 0 for every book.
 *
 * Returns: the book id, -1 for a non-book item or without books
 */
gint
lf_book_catalog_resolve_item(
	LfVfs  *vfs,
	LfItem *item
);

G_END_DECLS

#endif /* LF_BOOK_CATALOG_H */

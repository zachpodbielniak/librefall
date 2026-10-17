/*
 * lf-book-catalog.h - the books of the user's ARENA2/BOOKS: ids, titles,
 * prices and files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 (U7.4 m7-polish and U7.3 m7-parity, merged at integration).
 * Daggerfall Unity gives every random book a book id and the price of its
 * BOK file (ItemBuilder.CreateRandomBook, ItemHelper.GetRandomBookID,
 * GetBookFileName; MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop).  The #LfBookCatalog object is the priced list a session
 * keeps (shops and houses); the lf_book_catalog_list() family lists and
 * opens the files straight from the VFS (the book reader).  No book text
 * is stored in librefall.  See docs/items/books.org.
 */
#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BOOK_CATALOG_H
#define LF_BOOK_CATALOG_H

#include <glib-object.h>

#include "lf-types.h"
#include "items/lf-item.h"
#include "rules/lf-random.h"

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


#define LF_TYPE_BOOK_CATALOG (lf_book_catalog_get_type())

G_DECLARE_FINAL_TYPE(LfBookCatalog, lf_book_catalog, LF, BOOK_CATALOG, GObject)

/**
 * LfBookCatalog:
 *
 * The books a random book can be: book ids (the number in
 * BOK<id>.TXT, an item's message), their titles and prices
 * (lf_book_file_get_price(): the classic price drawn from the file's
 * first bytes, 300 .. 800 gold).  Ordered by id.  Headless and
 * GPU-free; not thread-safe.
 */

/**
 * lf_book_catalog_new:
 *
 * Returns: (transfer full): an empty catalog
 */
LfBookCatalog *
lf_book_catalog_new(void);

/**
 * lf_book_catalog_add:
 * @self: an #LfBookCatalog
 * @id: the book id, 0 .. 255 (BOK files are named by the low byte)
 * @price: the book's value in gold
 * @title: (nullable): the title
 *
 * Adds a book, or replaces the one with the same id.
 *
 * Returns: %FALSE when @id is out of range
 */
gboolean
lf_book_catalog_add(
	LfBookCatalog *self,
	gint           id,
	guint          price,
	const gchar   *title
);

/**
 * lf_book_catalog_load_directory:
 * @self: an #LfBookCatalog
 * @directory: a BOOKS directory (names are matched without regard to
 *   case: BOK00012.TXT, bok00012.txt)
 * @error: return location for a #GError
 *
 * Adds every readable BOK<id>.TXT of @directory.  A file that does not
 * parse is skipped with a warning.
 *
 * Returns: the number of books added; 0 with @error set when the
 *   directory cannot be read
 */
guint
lf_book_catalog_load_directory(
	LfBookCatalog  *self,
	const gchar    *directory,
	GError        **error
);

/**
 * lf_book_catalog_get_count:
 * @self: an #LfBookCatalog
 *
 * Returns: the number of books
 */
guint
lf_book_catalog_get_count(LfBookCatalog *self);

/**
 * lf_book_catalog_get_id:
 * @self: an #LfBookCatalog
 * @index: 0 .. count - 1, in id order
 *
 * Returns: the book id, -1 out of range
 */
gint
lf_book_catalog_get_id(
	LfBookCatalog *self,
	guint          index
);

/**
 * lf_book_catalog_lookup:
 * @self: an #LfBookCatalog
 * @id: a book id
 * @out_price: (out) (optional): its price
 * @out_title: (out) (optional) (transfer none) (nullable): its title
 *
 * Returns: %TRUE when the catalog has the book
 */
gboolean
lf_book_catalog_lookup(
	LfBookCatalog  *self,
	gint            id,
	guint          *out_price,
	const gchar   **out_title
);

/**
 * lf_book_catalog_random_id:
 * @self: an #LfBookCatalog
 * @random: the random source (one roll)
 *
 * DFU ItemHelper.GetRandomBookID without mod books: a uniform pick.
 *
 * Returns: a book id, -1 for an empty catalog (no roll then)
 */
gint
lf_book_catalog_random_id(
	LfBookCatalog *self,
	LfRandom      *random
);

/**
 * lf_book_catalog_apply:
 * @self: an #LfBookCatalog
 * @book: a book item (%LF_ITEM_GROUP_BOOKS)
 * @id: a book id of the catalog
 *
 * Makes @book that book: its message becomes @id and its value the
 * book's price (DFU ItemBuilder.CreateBook).
 *
 * Returns: %FALSE when @book is not a book or @id is unknown
 */
gboolean
lf_book_catalog_apply(
	LfBookCatalog *self,
	LfItem        *book,
	gint           id
);

/**
 * lf_book_catalog_apply_random:
 * @self: an #LfBookCatalog
 * @book: a book item
 * @random: the random source
 *
 * DFU ItemBuilder.CreateRandomBook's title and price:
 * lf_book_catalog_random_id() then lf_book_catalog_apply().  An empty
 * catalog leaves @book alone and draws nothing, so runs without book
 * files (the hermetic tests) keep their random streams.
 *
 * Returns: %TRUE when @book became a catalog book
 */
gboolean
lf_book_catalog_apply_random(
	LfBookCatalog *self,
	LfItem        *book,
	LfRandom      *random
);

/**
 * lf_book_catalog_for_session:
 * @session: an #LfSession
 *
 * The session's catalog: loaded on the first call from the BOOKS
 * directory of the session's ARENA2 (its VFS) and kept on the session
 * for its lifetime.  Empty when the install has no BOOKS directory.
 *
 * Returns: (transfer none): the catalog
 */
LfBookCatalog *
lf_book_catalog_for_session(LfSession *session);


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
 * Opens a book: the default #LfL10n's localized `BOKnnnnn-LOC.txt`
 * when its translation pack has one (lf_l10n_open_book()), else the
 * classic file.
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

/**
 * lf_book_catalog_name_item:
 * @vfs: the data
 * @item: a book item
 * @id: its book id
 *
 * M8 (U8.8): names @item by the title of book @id's file (the book
 * reader's title).  A file without a title, or no file, leaves the name
 * alone (the template's "Book").
 *
 * Returns: %TRUE when the item was named
 */
gboolean
lf_book_catalog_name_item(
	LfVfs  *vfs,
	LfItem *item,
	gint    id
);

/**
 * lf_book_catalog_attach_naming:
 * @session: an #LfSession
 *
 * M8 (U8.8): after every pickup and load, the player's books without a
 * name (made without the catalog) are resolved and named by their
 * titles (lf_book_catalog_resolve_item()).  Once per session.
 */
void
lf_book_catalog_attach_naming(LfSession *session);

G_END_DECLS

#endif /* LF_BOOK_CATALOG_H */

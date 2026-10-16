/*
 * lf-book-catalog.c - the books of ARENA2/BOOKS: ids, titles and prices
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 (U7.4).  Ports the book choice and price of Daggerfall Unity's
 * ItemBuilder.CreateRandomBook / CreateBook and ItemHelper
 * .GetRandomBookID (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop, https://github.com/Interkarma/daggerfall-unity): a random
 * book is one of the known books, and its value is the price of its
 * BOK file (BookFile.Price, the classic price lf_book_file_get_price()
 * computes).  DFU knows its books from a resource list; librefall lists
 * the user's BOOKS directory.  No book data is kept in the repository.
 */

#include "librefall.h"
#include "items/lf-items-private.h"

#include <string.h>

/* book ids are the low byte of an item's message (BOK%05d of & 0xff) */
#define BOOK_ID_MAX (255)

/* object data key of the session's catalog */
#define SESSION_KEY "lf-book-catalog"

typedef struct {
	gint   id;
	guint  price;
	gchar *title;
} Book;

struct _LfBookCatalog {
	GObject  parent_instance;

	GArray  *books;   /* Book, ascending id */
};

G_DEFINE_FINAL_TYPE(LfBookCatalog, lf_book_catalog, G_TYPE_OBJECT)

static void
book_clear(gpointer data)
{
	g_free(((Book *)data)->title);
}

static void
lf_book_catalog_finalize(GObject *object)
{
	g_array_unref(LF_BOOK_CATALOG(object)->books);
	G_OBJECT_CLASS(lf_book_catalog_parent_class)->finalize(object);
}

static void
lf_book_catalog_class_init(LfBookCatalogClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_book_catalog_finalize;
}

static void
lf_book_catalog_init(LfBookCatalog *self)
{
	self->books = g_array_new(FALSE, TRUE, sizeof(Book));
	g_array_set_clear_func(self->books, book_clear);
}

LfBookCatalog *
lf_book_catalog_new(void)
{
	return (LfBookCatalog *)g_object_new(LF_TYPE_BOOK_CATALOG, NULL);
}

/* the index of @id, or where it would be inserted (*@found FALSE) */
static guint
find_index(
	LfBookCatalog *self,
	gint           id,
	gboolean      *found
){
	guint i;

	for (i = 0; i < self->books->len; i++) {
		gint here;

		here = g_array_index(self->books, Book, i).id;
		if (here == id) {
			*found = TRUE;
			return i;
		}
		if (here > id)
			break;
	}
	*found = FALSE;
	return i;
}

gboolean
lf_book_catalog_add(
	LfBookCatalog *self,
	gint           id,
	guint          price,
	const gchar   *title
){
	gboolean found;
	guint index;
	Book book;

	g_return_val_if_fail(LF_IS_BOOK_CATALOG(self), FALSE);

	if (id < 0 || id > BOOK_ID_MAX)
		return FALSE;
	index = find_index(self, id, &found);
	if (found) {
		Book *existing;

		existing = &g_array_index(self->books, Book, index);
		existing->price = price;
		g_free(existing->title);
		existing->title = g_strdup(title);
		return TRUE;
	}
	book.id = id;
	book.price = price;
	book.title = g_strdup(title);
	g_array_insert_val(self->books, index, book);
	return TRUE;
}

/*
 * book_id_of:
 * The id of a "BOKnnnnn.TXT" name (any case), -1 for anything else.
 * The number must fit the id range: classic names books by the low
 * byte of the message.
 */
static gint
book_id_of(const gchar *name)
{
	gint64 number;
	gchar *end;
	guint i;

	if (strlen(name) != 12 || g_ascii_strncasecmp(name, "BOK", 3) != 0 ||
	    g_ascii_strcasecmp(name + 8, ".TXT") != 0)
		return -1;
	for (i = 3; i < 8; i++) {
		if (!g_ascii_isdigit(name[i]))
			return -1;
	}
	number = g_ascii_strtoll(name + 3, &end, 10);
	if (end != name + 8 || number < 0 || number > BOOK_ID_MAX)
		return -1;
	return (gint)number;
}

guint
lf_book_catalog_load_directory(
	LfBookCatalog  *self,
	const gchar    *directory,
	GError        **error
){
	g_autoptr(GDir) dir = NULL;
	const gchar *name;
	guint added;

	g_return_val_if_fail(LF_IS_BOOK_CATALOG(self), 0);
	g_return_val_if_fail(directory != NULL, 0);

	dir = g_dir_open(directory, 0, error);
	if (dir == NULL)
		return 0;

	added = 0;
	while ((name = g_dir_read_name(dir)) != NULL) {
		g_autoptr(LfBookFile) file = NULL;
		g_autoptr(GError) local = NULL;
		g_autofree gchar *path = NULL;
		gint id;

		id = book_id_of(name);
		if (id < 0)
			continue;
		path = g_build_filename(directory, name, NULL);
		file = lf_book_file_new_from_file(path, &local);
		if (file == NULL) {
			g_warning("books: %s skipped: %s", path, local->message);
			continue;
		}
		if (lf_book_catalog_add(self, id, lf_book_file_get_price(file),
		                        lf_book_file_get_title(file)))
			added++;
	}
	return added;
}

guint
lf_book_catalog_get_count(LfBookCatalog *self)
{
	g_return_val_if_fail(LF_IS_BOOK_CATALOG(self), 0);

	return self->books->len;
}

gint
lf_book_catalog_get_id(
	LfBookCatalog *self,
	guint          index
){
	g_return_val_if_fail(LF_IS_BOOK_CATALOG(self), -1);

	if (index >= self->books->len)
		return -1;
	return g_array_index(self->books, Book, index).id;
}

gboolean
lf_book_catalog_lookup(
	LfBookCatalog  *self,
	gint            id,
	guint          *out_price,
	const gchar   **out_title
){
	gboolean found;
	guint index;
	Book *book;

	g_return_val_if_fail(LF_IS_BOOK_CATALOG(self), FALSE);

	index = find_index(self, id, &found);
	if (!found)
		return FALSE;
	book = &g_array_index(self->books, Book, index);
	if (out_price != NULL)
		*out_price = book->price;
	if (out_title != NULL)
		*out_title = book->title;
	return TRUE;
}

gint
lf_book_catalog_random_id(
	LfBookCatalog *self,
	LfRandom      *random
){
	g_return_val_if_fail(LF_IS_BOOK_CATALOG(self), -1);
	g_return_val_if_fail(LF_IS_RANDOM(random), -1);

	if (self->books->len == 0)
		return -1;
	return g_array_index(self->books, Book,
	                     (guint)lf_random_range(random, 0, (gint)self->books->len)).id;
}

gboolean
lf_book_catalog_apply(
	LfBookCatalog *self,
	LfItem        *book,
	gint           id
){
	guint price;

	g_return_val_if_fail(LF_IS_BOOK_CATALOG(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(book), FALSE);

	if (lf_item_get_group(book) != LF_ITEM_GROUP_BOOKS ||
	    !lf_book_catalog_lookup(self, id, &price, NULL))
		return FALSE;
	lf_item_set_message(book, id);
	lf_item_set_value(book, (gint)MIN(price, (guint)G_MAXINT));
	return TRUE;
}

gboolean
lf_book_catalog_apply_random(
	LfBookCatalog *self,
	LfItem        *book,
	LfRandom      *random
){
	gint id;

	g_return_val_if_fail(LF_IS_BOOK_CATALOG(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(book), FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);

	if (self->books->len == 0 || lf_item_get_group(book) != LF_ITEM_GROUP_BOOKS)
		return FALSE;
	id = lf_book_catalog_random_id(self, random);
	return lf_book_catalog_apply(self, book, id);
}

LfBookCatalog *
lf_book_catalog_for_session(LfSession *session)
{
	g_autoptr(LfBookCatalog) catalog = NULL;
	g_autofree gchar *directory = NULL;
	LfBookCatalog *cached;
	LfVfs *vfs;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	cached = (LfBookCatalog *)g_object_get_data(G_OBJECT(session), SESSION_KEY);
	if (cached != NULL)
		return cached;

	catalog = lf_book_catalog_new();
	vfs = lf_session_get_vfs(session);
	directory = vfs != NULL && lf_vfs_get_arena2_path(vfs) != NULL
	            ? lf_fs_resolve_ci(lf_vfs_get_arena2_path(vfs), "BOOKS") : NULL;
	if (directory != NULL && g_file_test(directory, G_FILE_TEST_IS_DIR)) {
		g_autoptr(GError) error = NULL;

		if (lf_book_catalog_load_directory(catalog, directory, &error) == 0 && error != NULL)
			g_warning("books: %s", error->message);
	}
	cached = catalog;
	g_object_set_data_full(G_OBJECT(session), SESSION_KEY, g_steal_pointer(&catalog),
	                       g_object_unref);
	return cached;
}

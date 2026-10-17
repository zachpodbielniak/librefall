/*
 * lf-book-catalog.c - the books of ARENA2/BOOKS: ids, titles, prices and
 * files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 (U7.4 m7-polish and U7.3 m7-parity, merged at integration).  Ports
 * the book choice and price of Daggerfall Unity's
 * ItemBuilder.CreateRandomBook / CreateBook and ItemHelper
 * .GetRandomBookID / GetBookFileName (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): a random book is one
 * of the known books, and its value is the price of its BOK file
 * (BookFile.Price, the classic price lf_book_file_get_price() computes).
 * DFU knows its books from a resource list; librefall lists the user's
 * BOOKS directory.  The #LfBookCatalog object caches the priced list for
 * a session; the lf_book_catalog_list() family lists the directory
 * afresh on every call (about a hundred files) for the book reader.  No
 * book data is kept in the repository.
 */

#include "librefall.h"
#include "items/lf-items-private.h"
#include "util/lf-fs.h"

#include <stdlib.h>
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
	const gchar *title;
	guint price;

	g_return_val_if_fail(LF_IS_BOOK_CATALOG(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(book), FALSE);

	if (lf_item_get_group(book) != LF_ITEM_GROUP_BOOKS ||
	    !lf_book_catalog_lookup(self, id, &price, &title))
		return FALSE;
	/* id 0 is stored as 256 (same file): message 0 means "no book yet"
	 * to lf_book_catalog_resolve_item() */
	lf_item_set_message(book, id == 0 ? 0x100 : id);
	lf_item_set_value(book, (gint)MIN(price, (guint)G_MAXINT));
	/* M7 integration: the book is called by its title (DFU
	 * ItemHelper.GetItemName for books) */
	if (title != NULL && title[0] != '\0')
		lf_item_set_custom_name(book, title);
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

/* ---- the files themselves (U7.3): listed afresh from the VFS ---- */

/* the books directory of @vfs, or NULL */
static gchar *
books_dir(LfVfs *vfs)
{
	const gchar *arena2;

	arena2 = lf_vfs_get_arena2_path(vfs);
	if (arena2 == NULL)
		return NULL;
	return lf_fs_find_child_ci(arena2, LF_BOOK_CATALOG_DIR);
}

/* "BOK00042.TXT" (any case) -> 42; -1 for any other name */
static gint
id_of_name(const gchar *name)
{
	gchar digits[6];
	gint64 id;
	guint i;

	if (strlen(name) != 12 || g_ascii_strncasecmp(name, "BOK", 3) != 0 ||
	    g_ascii_strcasecmp(name + 8, ".TXT") != 0)
		return -1;
	for (i = 0; i < 5; i++) {
		if (!g_ascii_isdigit(name[3 + i]))
			return -1;
		digits[i] = name[3 + i];
	}
	digits[5] = '\0';
	id = g_ascii_strtoll(digits, NULL, 10);
	return id >= 0 && id <= LF_BOOK_CATALOG_MAX_ID ? (gint)id : -1;
}

static gint
compare_ints(
	gconstpointer a,
	gconstpointer b
){
	return *(const gint *)a - *(const gint *)b;
}

GArray *
lf_book_catalog_list(LfVfs *vfs)
{
	g_autofree gchar *dir_path = NULL;
	g_autoptr(GDir) dir = NULL;
	GArray *ids;
	const gchar *name;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);

	ids = g_array_new(FALSE, FALSE, sizeof(gint));
	dir_path = books_dir(vfs);
	if (dir_path == NULL)
		return ids;
	dir = g_dir_open(dir_path, 0, NULL);
	if (dir == NULL)
		return ids;
	while ((name = g_dir_read_name(dir)) != NULL) {
		gint id;
		guint i;
		gboolean seen;

		id = id_of_name(name);
		if (id < 0)
			continue;
		/* two names differing only in case are one book */
		seen = FALSE;
		for (i = 0; i < ids->len && !seen; i++)
			seen = g_array_index(ids, gint, i) == id;
		if (!seen)
			g_array_append_val(ids, id);
	}
	g_array_sort(ids, compare_ints);
	return ids;
}

gchar *
lf_book_catalog_find_path(
	LfVfs *vfs,
	gint   id
){
	g_autofree gchar *dir_path = NULL;
	g_autofree gchar *name = NULL;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);

	if (id < 0 || id > LF_BOOK_CATALOG_MAX_ID)
		return NULL;
	dir_path = books_dir(vfs);
	if (dir_path == NULL)
		return NULL;
	name = lf_book_file_message_to_filename(id);
	return lf_fs_find_child_ci(dir_path, name);
}

LfBookFile *
lf_book_catalog_open(
	LfVfs   *vfs,
	gint     id,
	GError **error
){
	g_autofree gchar *path = NULL;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* M9: a translation pack's BOKnnnnn-LOC.txt is preferred, as in
	 * Daggerfall Unity (LocalizedBook.OpenBook) */
	{
		g_autoptr(GError) local = NULL;
		LfBookFile *localized;

		localized = lf_l10n_open_book(lf_l10n_get_default(), id, &local);
		if (localized != NULL)
			return localized;
		if (local != NULL)
			g_warning("book %d: the localized book is unreadable, using the classic one: %s",
			          id, local->message);
	}

	path = lf_book_catalog_find_path(vfs, id);
	if (path == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "book %d: no BOK%05d.TXT in ARENA2/%s",
		            id, id, LF_BOOK_CATALOG_DIR);
		return NULL;
	}
	return lf_book_file_new_from_file(path, error);
}

gint
lf_book_catalog_pick(
	LfVfs   *vfs,
	guint64  seed
){
	g_autoptr(GArray) ids = NULL;

	g_return_val_if_fail(LF_IS_VFS(vfs), -1);

	ids = lf_book_catalog_list(vfs);
	if (ids->len == 0)
		return -1;
	return g_array_index(ids, gint, (guint)(seed % (guint64)ids->len));
}

gint
lf_book_catalog_resolve_item(
	LfVfs  *vfs,
	LfItem *item
){
	g_autofree gchar *path = NULL;
	gint id;

	g_return_val_if_fail(LF_IS_VFS(vfs), -1);
	g_return_val_if_fail(LF_IS_ITEM(item), -1);

	if (lf_item_get_group(item) != LF_ITEM_GROUP_BOOKS)
		return -1;
	id = lf_item_get_message(item) & 0xff;
	path = lf_book_catalog_find_path(vfs, id);
	/* message 0 is what books made before M7 carry: pick one for them */
	if (path == NULL || lf_item_get_message(item) == 0) {
		gboolean keep;

		keep = FALSE;
		if (path != NULL) {
			g_autoptr(GArray) ids = NULL;

			/* BOK00000 exists: keep it only when it is the only book */
			ids = lf_book_catalog_list(vfs);
			keep = ids->len <= 1;
		}
		if (!keep) {
			id = lf_book_catalog_pick(vfs, lf_item_get_uid(item));
			if (id >= 0)
				lf_item_set_message(item, id == 0 ? 0x100 : id);
		}
	}
	/* M8 (U8.8): a book made without the catalog (old loot, quest
	 * items, scripts) is named by its file's title, as the catalog's
	 * books are (DFU ItemHelper.GetItemName); a file without a title
	 * keeps the template's name */
	if (id >= 0 && lf_item_get_custom_name(item) == NULL)
		lf_book_catalog_name_item(vfs, item, id);
	return id;
}

gboolean
lf_book_catalog_name_item(
	LfVfs  *vfs,
	LfItem *item,
	gint    id
){
	g_autoptr(LfBookFile) book = NULL;
	const gchar *title;

	g_return_val_if_fail(LF_IS_VFS(vfs), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (lf_item_get_group(item) != LF_ITEM_GROUP_BOOKS)
		return FALSE;
	book = lf_book_catalog_open(vfs, id, NULL);
	title = book != NULL ? lf_book_file_get_title(book) : NULL;
	if (title == NULL || title[0] == '\0')
		return FALSE;
	lf_item_set_custom_name(item, title);
	return TRUE;
}

/* M8 (U8.8): the player's books without a name are named by their titles */
static void
name_player_books(LfSession *session)
{
	LfItemCollection *items;
	LfPlayer *player;
	LfVfs *vfs;
	guint i;

	player = lf_session_get_player(session);
	vfs = lf_session_get_vfs(session);
	if (player == NULL || vfs == NULL)
		return;
	items = lf_entity_get_items(LF_ENTITY(player));
	for (i = 0; items != NULL && i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_item_get_group(item) == LF_ITEM_GROUP_BOOKS && lf_item_get_custom_name(item) == NULL &&
		    !lf_item_is_artifact(item))
			lf_book_catalog_resolve_item(vfs, item);
	}
}

static gboolean
on_books_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	name_player_books(LF_SESSION(user_data));
	return FALSE;
}

/* the handlers of one session, gone with it (sessions share a bus) */
typedef struct {
	LfHookBus *hooks;
	guint      ids[2];
} Naming;

static void
naming_free(gpointer data)
{
	Naming *naming;

	naming = (Naming *)data;
	lf_hook_bus_disconnect(naming->hooks, naming->ids[0]);
	lf_hook_bus_disconnect(naming->hooks, naming->ids[1]);
	g_object_unref(naming->hooks);
	g_free(naming);
}

void
lf_book_catalog_attach_naming(LfSession *session)
{
	LfHookBus *hooks;
	Naming *naming;

	g_return_if_fail(LF_IS_SESSION(session));

	hooks = lf_session_get_hooks(session);
	if (hooks == NULL || g_object_get_data(G_OBJECT(session), "lf-book-naming") != NULL)
		return;
	naming = g_new0(Naming, 1);
	naming->hooks = (LfHookBus *)g_object_ref(hooks);
	/* late: after the pickup and the load put the items in place */
	naming->ids[0] = lf_hook_bus_connect_full(hooks, LF_HOOK_ITEM_PICKED_UP, "book-naming", on_books_changed,
	                                          session, NULL, LF_HOOK_PRIORITY_LATE);
	naming->ids[1] = lf_hook_bus_connect_full(hooks, LF_HOOK_LOAD, "book-naming", on_books_changed, session,
	                                          NULL, LF_HOOK_PRIORITY_LATE);
	g_object_set_data_full(G_OBJECT(session), "lf-book-naming", naming, naming_free);
}

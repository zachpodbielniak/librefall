/*
 * lf-book-catalog.c - the books of the user's ARENA2/BOOKS
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Ported in behaviour from Daggerfall Unity's
 * ItemHelper (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): GetBookFileName (the
 * message's book file), GetRandomBookID (here seeded by the item uid so
 * the simulation stays deterministic) and ItemBuilder.CreateRandomBook's
 * message.  The directory is listed afresh on every call; it holds about
 * a hundred files.
 */

#include "librefall.h"
#include "items/lf-items-private.h"
#include "util/lf-fs.h"

#include <stdlib.h>
#include <string.h>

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
	if (path != NULL && lf_item_get_message(item) != 0)
		return id;
	if (path != NULL) {
		g_autoptr(GArray) ids = NULL;

		/* BOK00000 exists: keep it only when it is the only book */
		ids = lf_book_catalog_list(vfs);
		if (ids->len <= 1)
			return id;
	}
	id = lf_book_catalog_pick(vfs, lf_item_get_uid(item));
	if (id >= 0)
		lf_item_set_message(item, id == 0 ? 0x100 : id);
	return id;
}

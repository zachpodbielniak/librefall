/*
 * lf-dfmod-library.c - discovering and mounting the player's .dfmod bundles
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity reads its mods from StreamingAssets/Mods inside its
 * install (DaggerfallUnity_Data/StreamingAssets/Mods on Linux and
 * Windows).  librefall reads the same files in place: nothing is copied
 * besides the assets a lookup decodes into the cache.
 */

#include "librefall.h"

#include <string.h>

typedef struct {
	gchar    *path;
	gboolean  required;
} Directory;

struct _LfDfmodLibrary {
	GObject    parent_instance;

	GArray    *directories;  /* Directory */
	GStrv      disabled;     /* lower case */
	GPtrArray *mods;         /* LfDfmod* */
	GPtrArray *failures;     /* GError* */
	GPtrArray *skipped;      /* gchar*, NULL-terminated */
};

G_DEFINE_FINAL_TYPE(LfDfmodLibrary, lf_dfmod_library, G_TYPE_OBJECT)

static void
directory_clear(gpointer data)
{
	g_free(((Directory *)data)->path);
}

static void
lf_dfmod_library_finalize(GObject *object)
{
	LfDfmodLibrary *self;

	self = LF_DFMOD_LIBRARY(object);
	g_array_unref(self->directories);
	g_strfreev(self->disabled);
	g_ptr_array_unref(self->mods);
	g_ptr_array_unref(self->failures);
	g_ptr_array_unref(self->skipped);

	G_OBJECT_CLASS(lf_dfmod_library_parent_class)->finalize(object);
}

static void
lf_dfmod_library_class_init(LfDfmodLibraryClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_dfmod_library_finalize;
}

static GPtrArray *
new_skipped(void)
{
	GPtrArray *a;

	a = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(a, NULL);
	return a;
}

static void
lf_dfmod_library_init(LfDfmodLibrary *self)
{
	self->directories = g_array_new(FALSE, TRUE, sizeof(Directory));
	g_array_set_clear_func(self->directories, directory_clear);
	self->disabled = g_new0(gchar *, 1);
	self->mods = g_ptr_array_new_with_free_func(g_object_unref);
	self->failures = g_ptr_array_new_with_free_func((GDestroyNotify)g_error_free);
	self->skipped = new_skipped();
}

LfDfmodLibrary *
lf_dfmod_library_new(void)
{
	return (LfDfmodLibrary *)g_object_new(LF_TYPE_DFMOD_LIBRARY, NULL);
}

void
lf_dfmod_library_add_directory(
	LfDfmodLibrary *self,
	const gchar    *directory,
	gboolean        required
){
	Directory d;
	guint i;

	g_return_if_fail(LF_IS_DFMOD_LIBRARY(self));
	g_return_if_fail(directory != NULL);

	for (i = 0; i < self->directories->len; i++) {
		Directory *have;

		have = &g_array_index(self->directories, Directory, i);
		if (strcmp(have->path, directory) == 0) {
			have->required = have->required || required;
			return;
		}
	}
	d.path = g_strdup(directory);
	d.required = required;
	g_array_append_val(self->directories, d);
}

gchar **
lf_dfmod_library_get_directories(LfDfmodLibrary *self)
{
	gchar **out;
	guint i;

	g_return_val_if_fail(LF_IS_DFMOD_LIBRARY(self), NULL);

	out = g_new0(gchar *, self->directories->len + 1);
	for (i = 0; i < self->directories->len; i++)
		out[i] = g_strdup(g_array_index(self->directories, Directory, i).path);
	return out;
}

void
lf_dfmod_library_set_disabled(
	LfDfmodLibrary      *self,
	const gchar * const *names
){
	guint n;
	guint i;

	g_return_if_fail(LF_IS_DFMOD_LIBRARY(self));

	g_strfreev(self->disabled);
	n = names != NULL ? g_strv_length((gchar **)names) : 0;
	self->disabled = g_new0(gchar *, n + 1);
	for (i = 0; i < n; i++)
		self->disabled[i] = g_ascii_strdown(names[i], -1);
}

/* the child of @dir named @name in any case, or NULL */
static gchar *
child_ci(
	const gchar *dir,
	const gchar *name
){
	gchar *path;

	path = lf_fs_resolve_ci(dir, name);
	if (path != NULL && !g_file_test(path, G_FILE_TEST_IS_DIR))
		g_clear_pointer(&path, g_free);
	return path;
}

gchar *
lf_dfmod_library_find_dfu_mods_dir(const gchar *install)
{
	g_autofree gchar *data = NULL;
	g_autofree gchar *streaming = NULL;
	g_autofree gchar *base = NULL;

	g_return_val_if_fail(install != NULL, NULL);

	if (!g_file_test(install, G_FILE_TEST_IS_DIR))
		return NULL;

	/* already the Mods directory, or StreamingAssets, or DaggerfallUnity_Data */
	base = g_path_get_basename(install);
	if (g_ascii_strcasecmp(base, "Mods") == 0) {
		g_autofree gchar *parent = g_path_get_dirname(install);
		g_autofree gchar *parent_base = g_path_get_basename(parent);

		if (g_ascii_strcasecmp(parent_base, "StreamingAssets") == 0)
			return g_strdup(install);
	}
	if (g_ascii_strcasecmp(base, "StreamingAssets") == 0)
		return child_ci(install, "Mods");

	data = child_ci(install, "DaggerfallUnity_Data");
	if (data == NULL && g_ascii_strcasecmp(base, "DaggerfallUnity_Data") == 0)
		data = g_strdup(install);
	if (data == NULL)
		return NULL;
	streaming = child_ci(data, "StreamingAssets");
	if (streaming == NULL)
		return NULL;
	return child_ci(streaming, "Mods");
}

gchar *
lf_dfmod_library_autodetect(const gchar *home)
{
	static const gchar * const candidates[] = {
		"DaggerfallUnity", "Daggerfall Unity", "Games/DaggerfallUnity",
		"Games/Daggerfall Unity", "Games/daggerfall-unity", ".local/share/DaggerfallUnity",
		"Applications/DaggerfallUnity", NULL
	};
	guint i;

	if (home == NULL)
		home = g_get_home_dir();
	for (i = 0; candidates[i] != NULL; i++) {
		g_autofree gchar *install = NULL;
		gchar *mods;

		install = g_build_filename(home, candidates[i], NULL);
		mods = lf_dfmod_library_find_dfu_mods_dir(install);
		if (mods != NULL)
			return mods;
	}
	return NULL;
}

gboolean
lf_dfmod_library_configure(
	LfDfmodLibrary  *self,
	LfConfig        *config,
	GError         **error
){
	g_autofree gchar *mods_dir = NULL;
	g_autofree gchar *dfu_path = NULL;
	g_auto(GStrv) disabled = NULL;
	gboolean autodetect;
	gboolean ok;

	g_return_val_if_fail(LF_IS_DFMOD_LIBRARY(self), FALSE);
	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);

	g_object_get(config,
	             "dfmod-mods-dir", &mods_dir,
	             "dfmod-dfu-path", &dfu_path,
	             "dfmod-autodetect", &autodetect,
	             "dfmod-disabled", &disabled,
	             NULL);
	lf_dfmod_library_set_disabled(self, (const gchar * const *)disabled);

	ok = TRUE;
	if (mods_dir != NULL && mods_dir[0] != '\0')
		lf_dfmod_library_add_directory(self, mods_dir, TRUE);

	if (dfu_path != NULL && dfu_path[0] != '\0') {
		g_autofree gchar *found = NULL;

		found = lf_dfmod_library_find_dfu_mods_dir(dfu_path);
		if (found == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "dfmod.dfu-path %s is not a Daggerfall Unity install "
			            "(no DaggerfallUnity_Data/StreamingAssets/Mods)", dfu_path);
			ok = FALSE;
		} else {
			lf_dfmod_library_add_directory(self, found, TRUE);
		}
	} else if (autodetect) {
		g_autofree gchar *found = NULL;

		found = lf_dfmod_library_autodetect(NULL);
		if (found != NULL)
			lf_dfmod_library_add_directory(self, found, FALSE);
	}
	return ok;
}

static gboolean
is_disabled(
	LfDfmodLibrary *self,
	const gchar    *name
){
	g_autofree gchar *lower = NULL;
	guint i;

	lower = g_ascii_strdown(name, -1);
	for (i = 0; self->disabled[i] != NULL; i++) {
		if (strcmp(self->disabled[i], lower) == 0)
			return TRUE;
	}
	return FALSE;
}

static gboolean
loaded_already(
	LfDfmodLibrary *self,
	const gchar    *name
){
	guint i;

	for (i = 0; i < self->mods->len; i++) {
		if (g_ascii_strcasecmp(lf_dfmod_get_name((LfDfmod *)g_ptr_array_index(self->mods, i)),
		                       name) == 0)
			return TRUE;
	}
	return FALSE;
}

static gint
compare_names(
	gconstpointer a,
	gconstpointer b
){
	return g_ascii_strcasecmp(*(const gchar * const *)a, *(const gchar * const *)b);
}

gboolean
lf_dfmod_library_discover(
	LfDfmodLibrary  *self,
	GError         **error
){
	guint i;

	g_return_val_if_fail(LF_IS_DFMOD_LIBRARY(self), FALSE);

	g_ptr_array_set_size(self->mods, 0);
	g_ptr_array_set_size(self->failures, 0);
	g_ptr_array_unref(self->skipped);
	self->skipped = new_skipped();

	for (i = 0; i < self->directories->len; i++) {
		const Directory *d;
		g_autoptr(GDir) dir = NULL;
		g_autoptr(GPtrArray) files = NULL;
		g_autoptr(GError) local = NULL;
		const gchar *entry;
		guint k;

		d = &g_array_index(self->directories, Directory, i);
		dir = g_dir_open(d->path, 0, &local);
		if (dir == NULL) {
			if (d->required)
				g_ptr_array_add(self->failures,
				                g_error_new(LF_ERROR, LF_ERROR_CONFIG,
				                            "dfmod directory %s: %s", d->path, local->message));
			continue;
		}

		/* *.dfmod in any case, sorted by name */
		files = g_ptr_array_new_with_free_func(g_free);
		while ((entry = g_dir_read_name(dir)) != NULL) {
			gsize n;

			n = strlen(entry);
			if (n > 6 && g_ascii_strcasecmp(entry + n - 6, ".dfmod") == 0)
				g_ptr_array_add(files, g_strdup(entry));
		}
		g_ptr_array_sort(files, compare_names);

		for (k = 0; k < files->len; k++) {
			g_autofree gchar *path = NULL;
			g_autofree gchar *name = NULL;
			g_autoptr(GError) open_error = NULL;
			const gchar *file;
			LfDfmod *mod;

			file = (const gchar *)g_ptr_array_index(files, k);
			name = g_strndup(file, strlen(file) - 6);
			if (is_disabled(self, name)) {
				g_ptr_array_insert(self->skipped, (gint)self->skipped->len - 1, g_strdup(name));
				continue;
			}
			/* the same bundle in a later directory is the same mod */
			if (loaded_already(self, name))
				continue;
			path = g_build_filename(d->path, file, NULL);
			mod = lf_dfmod_new_from_file(path, &open_error);
			if (mod == NULL) {
				g_ptr_array_add(self->failures, g_steal_pointer(&open_error));
				continue;
			}
			g_ptr_array_add(self->mods, mod);
		}
	}

	if (self->failures->len > 0) {
		g_set_error_literal(error, LF_ERROR, ((GError *)g_ptr_array_index(self->failures, 0))->code,
		                    ((GError *)g_ptr_array_index(self->failures, 0))->message);
		return FALSE;
	}
	return TRUE;
}

GPtrArray *
lf_dfmod_library_get_mods(LfDfmodLibrary *self)
{
	g_return_val_if_fail(LF_IS_DFMOD_LIBRARY(self), NULL);
	return self->mods;
}

GPtrArray *
lf_dfmod_library_get_failures(LfDfmodLibrary *self)
{
	g_return_val_if_fail(LF_IS_DFMOD_LIBRARY(self), NULL);
	return self->failures;
}

const gchar * const *
lf_dfmod_library_get_skipped(LfDfmodLibrary *self)
{
	g_return_val_if_fail(LF_IS_DFMOD_LIBRARY(self), NULL);
	return (const gchar * const *)self->skipped->pdata;
}

guint
lf_dfmod_library_mount(
	LfDfmodLibrary *self,
	LfVfs          *vfs
){
	guint i;

	g_return_val_if_fail(LF_IS_DFMOD_LIBRARY(self), 0);
	g_return_val_if_fail(LF_IS_VFS(vfs), 0);

	for (i = 0; i < self->mods->len; i++) {
		LfDfmod *mod;
		g_autofree gchar *owner = NULL;

		mod = (LfDfmod *)g_ptr_array_index(self->mods, i);
		owner = g_strconcat(LF_DFMOD_OWNER_PREFIX, lf_dfmod_get_name(mod), NULL);
		lf_vfs_add_source(vfs, LF_VFS_SOURCE(mod), owner);
		g_debug("dfmod %s mounted: %u of %u assets exposed", lf_dfmod_get_name(mod),
		        lf_dfmod_get_exposed_count(mod), lf_dfmod_get_assets(mod)->len);
	}
	return self->mods->len;
}

guint
lf_dfmod_library_unmount(
	LfDfmodLibrary *self,
	LfVfs          *vfs
){
	guint removed;
	guint i;

	g_return_val_if_fail(LF_IS_DFMOD_LIBRARY(self), 0);
	g_return_val_if_fail(LF_IS_VFS(vfs), 0);

	removed = 0;
	for (i = 0; i < self->mods->len; i++) {
		g_autofree gchar *owner = NULL;

		owner = g_strconcat(LF_DFMOD_OWNER_PREFIX,
		                    lf_dfmod_get_name((LfDfmod *)g_ptr_array_index(self->mods, i)), NULL);
		removed += lf_vfs_remove_overlays(vfs, owner);
	}
	return removed;
}

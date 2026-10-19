/*
 * lf-mw-vfs.c - Morrowind data: archives, loose files and textures
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Lookup order: loose directories (newest first), then archives
 * (newest first).  Paths are normalised once (lower case, forward
 * slashes) and resolved case-insensitively inside loose directories,
 * so "Textures\\TX_Wood.dds" finds textures/tx_wood.dds.
 */

#include "librefall.h"
#include "mw/lf-mw-pixels-private.h"
#include "mw/lf-tga-private.h"

#include <string.h>

struct _LfMwVfs {
	GObject    parent_instance;

	GPtrArray *archives;     /* LfMwBsa, oldest first */
	GPtrArray *directories;  /* gchar *, oldest first */
};

G_DEFINE_FINAL_TYPE(LfMwVfs, lf_mw_vfs, G_TYPE_OBJECT)

static void
lf_mw_vfs_finalize(GObject *object)
{
	LfMwVfs *self;

	self = LF_MW_VFS(object);
	g_ptr_array_unref(self->archives);
	g_ptr_array_unref(self->directories);

	G_OBJECT_CLASS(lf_mw_vfs_parent_class)->finalize(object);
}

static void
lf_mw_vfs_class_init(LfMwVfsClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_mw_vfs_finalize;
}

static void
lf_mw_vfs_init(LfMwVfs *self)
{
	self->archives = g_ptr_array_new_with_free_func(g_object_unref);
	self->directories = g_ptr_array_new_with_free_func(g_free);
}

LfMwVfs *
lf_mw_vfs_new(void)
{
	return (LfMwVfs *)g_object_new(LF_TYPE_MW_VFS, NULL);
}

LfMwVfs *
lf_mw_vfs_new_for_install(
	LfMwInstall  *install,
	GError      **error
){
	g_autoptr(LfMwVfs) self = NULL;
	const gchar * const *archives;
	guint i;

	g_return_val_if_fail(install != NULL, NULL);

	if (!lf_mw_install_is_valid(install)) {
		g_autofree gchar *line = lf_mw_install_describe(install);

		g_set_error(error, LF_ERROR, LF_ERROR_INSTALL_INCOMPLETE,
		            "not a usable Morrowind install: %s", line);
		return NULL;
	}

	self = lf_mw_vfs_new();
	archives = lf_mw_install_get_archives(install);
	for (i = 0; archives != NULL && archives[i] != NULL; i++) {
		if (!lf_mw_vfs_add_archive(self, archives[i], error))
			return NULL;
	}
	lf_mw_vfs_add_directory(self, lf_mw_install_get_data_path(install));
	return g_steal_pointer(&self);
}

gboolean
lf_mw_vfs_add_archive(
	LfMwVfs      *self,
	const gchar  *path,
	GError      **error
){
	LfMwBsa *bsa;

	g_return_val_if_fail(LF_IS_MW_VFS(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);

	bsa = lf_mw_bsa_new_from_file(path, error);
	if (bsa == NULL)
		return FALSE;
	g_ptr_array_add(self->archives, bsa);
	return TRUE;
}

void
lf_mw_vfs_add_bsa(
	LfMwVfs *self,
	LfMwBsa *bsa
){
	g_return_if_fail(LF_IS_MW_VFS(self));
	g_return_if_fail(LF_IS_MW_BSA(bsa));

	g_ptr_array_add(self->archives, g_object_ref(bsa));
}

void
lf_mw_vfs_add_directory(
	LfMwVfs     *self,
	const gchar *directory
){
	g_return_if_fail(LF_IS_MW_VFS(self));
	g_return_if_fail(directory != NULL);

	g_ptr_array_add(self->directories, g_strdup(directory));
}

guint
lf_mw_vfs_get_archive_count(LfMwVfs *self)
{
	g_return_val_if_fail(LF_IS_MW_VFS(self), 0);
	return self->archives->len;
}

LfMwBsa *
lf_mw_vfs_get_archive(
	LfMwVfs *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_MW_VFS(self), NULL);

	if (index >= self->archives->len)
		return NULL;
	return (LfMwBsa *)g_ptr_array_index(self->archives, index);
}

/* the loose file for @norm, newest directory first, or NULL */
static gchar *
find_loose(
	LfMwVfs     *self,
	const gchar *norm
){
	guint i;

	for (i = self->directories->len; i > 0; i--) {
		const gchar *dir = (const gchar *)g_ptr_array_index(self->directories, i - 1);
		g_autofree gchar *path = NULL;

		path = lf_fs_resolve_ci(dir, norm);
		if (path != NULL && g_file_test(path, G_FILE_TEST_IS_REGULAR))
			return g_steal_pointer(&path);
	}
	return NULL;
}

/* the archive holding @norm, newest first, and its index there */
static LfMwBsa *
find_archived(
	LfMwVfs     *self,
	const gchar *norm,
	gint        *out_index
){
	guint i;

	for (i = self->archives->len; i > 0; i--) {
		LfMwBsa *bsa = (LfMwBsa *)g_ptr_array_index(self->archives, i - 1);
		gint index = lf_mw_bsa_find(bsa, norm);

		if (index >= 0) {
			*out_index = index;
			return bsa;
		}
	}
	return NULL;
}

gboolean
lf_mw_vfs_exists(
	LfMwVfs     *self,
	const gchar *path
){
	g_autofree gchar *norm = NULL;
	g_autofree gchar *loose = NULL;
	gint index;

	g_return_val_if_fail(LF_IS_MW_VFS(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);

	norm = lf_mw_bsa_normalize_name(path);
	loose = find_loose(self, norm);
	return loose != NULL || find_archived(self, norm, &index) != NULL;
}

GBytes *
lf_mw_vfs_open(
	LfMwVfs      *self,
	const gchar  *path,
	GError      **error
){
	g_autofree gchar *norm = NULL;
	g_autofree gchar *loose = NULL;
	LfMwBsa *bsa;
	gint index;

	g_return_val_if_fail(LF_IS_MW_VFS(self), NULL);
	g_return_val_if_fail(path != NULL, NULL);

	norm = lf_mw_bsa_normalize_name(path);
	loose = find_loose(self, norm);
	if (loose != NULL) {
		g_autoptr(GMappedFile) mapped = NULL;

		mapped = g_mapped_file_new(loose, FALSE, error);
		if (mapped == NULL)
			return NULL;
		return g_mapped_file_get_bytes(mapped);
	}
	bsa = find_archived(self, norm, &index);
	if (bsa != NULL)
		return lf_mw_bsa_get_data(bsa, (guint)index);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no Morrowind data file \"%s\"", path);
	return NULL;
}

gchar *
lf_mw_vfs_describe(
	LfMwVfs     *self,
	const gchar *path
){
	g_autofree gchar *norm = NULL;
	g_autofree gchar *loose = NULL;
	LfMwBsa *bsa;
	gint index;
	guint i;

	g_return_val_if_fail(LF_IS_MW_VFS(self), NULL);
	g_return_val_if_fail(path != NULL, NULL);

	norm = lf_mw_bsa_normalize_name(path);
	loose = find_loose(self, norm);
	if (loose != NULL)
		return g_strdup_printf("loose %s", loose);
	bsa = find_archived(self, norm, &index);
	if (bsa == NULL)
		return NULL;
	for (i = 0; i < self->archives->len; i++) {
		if (g_ptr_array_index(self->archives, i) == bsa)
			return g_strdup_printf("archive %u", i);
	}
	return NULL;
}

/*
 * walk_loose:
 * Gaps G8 (U9.4): the regular files under @dir (a directory of the VFS,
 * below @relative), as normalised paths relative to the VFS directory
 * @root, matching @prefix and @suffix, each added once.  Directory and
 * file names match case-insensitively by being lower-cased.
 */
static void
walk_loose(
	const gchar *root,
	const gchar *relative,
	const gchar *prefix,
	const gchar *suffix,
	GHashTable  *seen,
	GPtrArray   *names,
	GPtrArray   *owned,
	guint        depth
){
	g_autofree gchar *dir = NULL;
	g_autoptr(GDir) handle = NULL;
	const gchar *entry;

	if (depth > 16)
		return;
	dir = relative[0] != '\0' ? g_build_filename(root, relative, NULL) : g_strdup(root);
	handle = g_dir_open(dir, 0, NULL);
	if (handle == NULL)
		return;
	while ((entry = g_dir_read_name(handle)) != NULL) {
		g_autofree gchar *child = NULL;
		g_autofree gchar *full = NULL;
		g_autofree gchar *norm = NULL;

		child = relative[0] != '\0' ? g_build_filename(relative, entry, NULL) : g_strdup(entry);
		full = g_build_filename(root, child, NULL);
		norm = lf_mw_bsa_normalize_name(child);
		if (g_file_test(full, G_FILE_TEST_IS_DIR)) {
			/* a subtree that cannot match the prefix is not walked */
			if (prefix != NULL && !g_str_has_prefix(prefix, norm) && !g_str_has_prefix(norm, prefix) &&
			    !(g_str_has_prefix(prefix, norm) ))
				continue;
			walk_loose(root, child, prefix, suffix, seen, names, owned, depth + 1);
			continue;
		}
		if (!g_file_test(full, G_FILE_TEST_IS_REGULAR))
			continue;
		if (prefix != NULL && !g_str_has_prefix(norm, prefix))
			continue;
		if (suffix != NULL && !g_str_has_suffix(norm, suffix))
			continue;
		if (g_hash_table_contains(seen, norm))
			continue;
		g_ptr_array_add(owned, g_steal_pointer(&norm));
		g_hash_table_add(seen, g_ptr_array_index(owned, owned->len - 1));
		g_ptr_array_add(names, g_ptr_array_index(owned, owned->len - 1));
	}
}

GStrv
lf_mw_vfs_list(
	LfMwVfs     *self,
	const gchar *prefix,
	const gchar *suffix
){
	g_autoptr(GHashTable) seen = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GPtrArray) owned = NULL;
	g_autofree gchar *norm_prefix = NULL;
	g_autofree gchar *norm_suffix = NULL;
	GStrv out;
	guint a;
	guint i;

	g_return_val_if_fail(LF_IS_MW_VFS(self), NULL);

	norm_prefix = prefix != NULL ? lf_mw_bsa_normalize_name(prefix) : NULL;
	norm_suffix = suffix != NULL ? g_ascii_strdown(suffix, -1) : NULL;
	seen = g_hash_table_new(g_str_hash, g_str_equal);
	names = g_ptr_array_new();
	owned = g_ptr_array_new_with_free_func(g_free);
	for (a = 0; a < self->archives->len; a++) {
		LfMwBsa *bsa = (LfMwBsa *)g_ptr_array_index(self->archives, a);

		for (i = 0; i < lf_mw_bsa_get_count(bsa); i++) {
			const gchar *name = lf_mw_bsa_get_name(bsa, i);

			if (norm_prefix != NULL && !g_str_has_prefix(name, norm_prefix))
				continue;
			if (norm_suffix != NULL && !g_str_has_suffix(name, norm_suffix))
				continue;
			if (g_hash_table_contains(seen, name))
				continue;
			g_hash_table_add(seen, (gpointer)name);
			g_ptr_array_add(names, (gpointer)name);
		}
	}

	/* gaps G8: the loose files of the data directories (a loose file with an
	 * archived name is listed once) */
	for (a = 0; a < self->directories->len; a++)
		walk_loose((const gchar *)g_ptr_array_index(self->directories, a), "", norm_prefix,
		           norm_suffix, seen, names, owned, 0);
	g_ptr_array_sort_values(names, (GCompareFunc)strcmp);

	out = g_new0(gchar *, names->len + 1);
	for (i = 0; i < names->len; i++)
		out[i] = g_strdup((const gchar *)g_ptr_array_index(names, i));
	return out;
}

LfMwNif *
lf_mw_vfs_load_nif(
	LfMwVfs      *self,
	const gchar  *path,
	GError      **error
){
	g_autofree gchar *norm = NULL;
	g_autofree gchar *full = NULL;
	g_autoptr(GBytes) bytes = NULL;

	g_return_val_if_fail(LF_IS_MW_VFS(self), NULL);
	g_return_val_if_fail(path != NULL, NULL);

	norm = lf_mw_bsa_normalize_name(path);
	full = g_str_has_prefix(norm, "meshes/") ? g_strdup(norm)
	                                         : g_strconcat("meshes/", norm, NULL);
	bytes = lf_mw_vfs_open(self, full, error);
	if (bytes == NULL)
		return NULL;
	return lf_mw_nif_new_from_bytes(bytes, full, error);
}

gchar *
lf_mw_texture_resolve(
	LfMwVfs     *self,
	const gchar *name
){
	g_autofree gchar *norm = NULL;
	g_autofree gchar *full = NULL;
	g_autofree gchar *dds = NULL;
	gchar *dot;
	gchar *slash;

	g_return_val_if_fail(LF_IS_MW_VFS(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	norm = lf_mw_bsa_normalize_name(name);
	if (norm[0] == '\0')
		return NULL;
	full = g_str_has_prefix(norm, "textures/") ? g_strdup(norm)
	                                           : g_strconcat("textures/", norm, NULL);

	/* the shipped data replaced most .tga/.bmp with .dds of the same name */
	dds = g_strdup(full);
	dot = strrchr(dds, '.');
	slash = strrchr(dds, '/');
	if (dot != NULL && (slash == NULL || dot > slash))
		*dot = '\0';
	{
		g_autofree gchar *with_ext = g_strconcat(dds, ".dds", NULL);

		if (lf_mw_vfs_exists(self, with_ext))
			return g_steal_pointer(&with_ext);
	}
	if (lf_mw_vfs_exists(self, full))
		return g_steal_pointer(&full);
	return NULL;
}

GrlImage *
lf_mw_texture_load_image(
	LfMwVfs      *self,
	const gchar  *name,
	GError      **error
){
	g_autofree gchar *path = NULL;
	g_autoptr(GBytes) bytes = NULL;
	const gchar *dot;
	GrlImage *image;

	g_return_val_if_fail(LF_IS_MW_VFS(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	/* a texture that lives inside a NIF file (gaps G8) */
	if (g_str_has_prefix(name, "nif-embedded/")) {
		GrlImage *registered;

		registered = lf_mw_embedded_lookup(name);
		if (registered == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no embedded texture \"%s\"", name);
			return NULL;
		}
		return grl_image_copy(registered);
	}

	path = lf_mw_texture_resolve(self, name);
	if (path == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no Morrowind texture \"%s\"", name);
		return NULL;
	}
	bytes = lf_mw_vfs_open(self, path, error);
	if (bytes == NULL)
		return NULL;

	if (g_str_has_suffix(path, ".dds")) {
		g_autoptr(LrgDdsImage) dds = NULL;
		g_autoptr(GError) dds_error = NULL;

		dds = lrg_dds_image_new_from_bytes(bytes, &dds_error);
		if (dds == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", path,
			            dds_error->message);
			return NULL;
		}
		image = lrg_dds_image_to_image(dds, 0, &dds_error);
		if (image == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", path,
			            dds_error->message);
		}
		return image;
	}

	/* TGA: our own decoder (gaps G8), colour-mapped, run-length and 16-bit files included */
	dot = strrchr(path, '.');
	if (dot == NULL || g_ascii_strcasecmp(dot, ".tga") == 0) {
		g_autoptr(GError) tga_error = NULL;

		image = lf_tga_decode(bytes, &tga_error);
		if (image != NULL)
			return image;
		/* a file the reader refuses may still be one graylib's loader takes */
		g_debug("Morrowind TGA %s: %s; trying graylib's loader", path, tga_error->message);
	}

	/* BMP (and a TGA ours refused): graylib (stb_image) decodes from memory */
	image = grl_image_new_from_memory(dot != NULL ? dot : ".tga",
	                                  (const guint8 *)g_bytes_get_data(bytes, NULL),
	                                  g_bytes_get_size(bytes));
	if (image == NULL || !grl_image_is_valid(image)) {
		g_clear_object(&image);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: cannot decode the image", path);
		return NULL;
	}
	grl_image_set_format(image, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
	return image;
}

#define ATTACH_KEY "lf-mw-vfs"

void
lf_mw_vfs_attach(
	LfMwVfs *self,
	LfVfs   *vfs
){
	g_return_if_fail(self == NULL || LF_IS_MW_VFS(self));
	g_return_if_fail(LF_IS_VFS(vfs));

	g_object_set_data_full(G_OBJECT(vfs), ATTACH_KEY,
	                       self != NULL ? g_object_ref(self) : NULL, g_object_unref);
}

LfMwVfs *
lf_mw_vfs_get_attached(LfVfs *vfs)
{
	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	return (LfMwVfs *)g_object_get_data(G_OBJECT(vfs), ATTACH_KEY);
}

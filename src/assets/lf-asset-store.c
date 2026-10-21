/*
 * lf-asset-store.c - the downloaded asset packs on disk (assets.dir)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Extraction is the dangerous part: an archive is untrusted input.  Every
 * entry path is checked before anything is written (no absolute paths,
 * no ".." components, no drive letters), every directory is walked with
 * O_NOFOLLOW from a descriptor of the staging directory, files are
 * created with O_EXCL | O_NOFOLLOW, and the totals are capped.  Nothing
 * reaches <dir>/<id> until the whole archive extracted; the final rename
 * swaps the old install out in one step (renameat2 RENAME_EXCHANGE).
 */

#include "librefall.h"

#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <ftw.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <glib/gstdio.h>
#include <yaml-glib.h>

#ifdef LF_HAS_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif

struct _LfAssetStore {
	GObject  parent_instance;

	gchar   *dir;
	guint64  max_bytes;
	guint    max_entries;
};

G_DEFINE_FINAL_TYPE(LfAssetStore, lf_asset_store, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* LfAssetManifest                                                     */
/* ------------------------------------------------------------------ */

G_DEFINE_BOXED_TYPE(LfAssetManifest, lf_asset_manifest, lf_asset_manifest_ref, lf_asset_manifest_unref)

static LfAssetManifest *
manifest_new(void)
{
	LfAssetManifest *self;

	self = g_new0(LfAssetManifest, 1);
	self->ref_count = 1;
	return self;
}

LfAssetManifest *
lf_asset_manifest_ref(LfAssetManifest *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_asset_manifest_unref(LfAssetManifest *self)
{
	if (self == NULL)
		return;
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->id);
	g_free(self->file_name);
	g_free(self->version);
	g_free(self->path);
	g_free(self);
}

/* ------------------------------------------------------------------ */
/* LfAssetStore                                                        */
/* ------------------------------------------------------------------ */

static void
lf_asset_store_finalize(GObject *object)
{
	LfAssetStore *self;

	self = LF_ASSET_STORE(object);
	g_free(self->dir);
	G_OBJECT_CLASS(lf_asset_store_parent_class)->finalize(object);
}

static void
lf_asset_store_class_init(LfAssetStoreClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_asset_store_finalize;
}

static void
lf_asset_store_init(LfAssetStore *self)
{
	self->max_bytes = LF_ASSET_STORE_MAX_BYTES;
	self->max_entries = LF_ASSET_STORE_MAX_ENTRIES;
}

gchar *
lf_asset_store_default_dir(LfConfig *config)
{
	g_autofree gchar *dir = NULL;

	if (config != NULL)
		g_object_get(config, "assets-dir", &dir, NULL);
	if (dir == NULL || dir[0] == '\0')
		return g_build_filename(g_get_user_data_dir(), "librefall", "assets", NULL);
	return lf_fs_expand_user_path(dir);
}

LfAssetStore *
lf_asset_store_new(const gchar *dir)
{
	LfAssetStore *self;

	g_return_val_if_fail(dir != NULL, NULL);

	self = (LfAssetStore *)g_object_new(LF_TYPE_ASSET_STORE, NULL);
	self->dir = g_strdup(dir);
	return self;
}

LfAssetStore *
lf_asset_store_new_for_config(LfConfig *config)
{
	g_autofree gchar *dir = NULL;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	dir = lf_asset_store_default_dir(config);
	return lf_asset_store_new(dir);
}

const gchar *
lf_asset_store_get_dir(LfAssetStore *self)
{
	g_return_val_if_fail(LF_IS_ASSET_STORE(self), NULL);
	return self->dir;
}

gboolean
lf_asset_store_can_extract(void)
{
#ifdef LF_HAS_LIBARCHIVE
	return TRUE;
#else
	return FALSE;
#endif
}

void
lf_asset_store_set_limits(
	LfAssetStore *self,
	guint64       max_bytes,
	guint         max_entries
){
	g_return_if_fail(LF_IS_ASSET_STORE(self));
	self->max_bytes = max_bytes != 0 ? max_bytes : LF_ASSET_STORE_MAX_BYTES;
	self->max_entries = max_entries != 0 ? max_entries : LF_ASSET_STORE_MAX_ENTRIES;
}

/* the same rule as the catalogue's ids: never ".", "..", hidden or a path */
static gboolean
valid_id(const gchar *id)
{
	const gchar *p;

	if (id == NULL || id[0] == '\0' || id[0] == '-')
		return FALSE;
	for (p = id; *p != '\0'; p++) {
		if (!(g_ascii_islower(*p) || g_ascii_isdigit(*p) || *p == '-'))
			return FALSE;
	}
	return p[-1] != '-';
}

/* ------------------------------------------------------------------ */
/* Manifests                                                           */
/* ------------------------------------------------------------------ */

/* a string member, NULL when absent or empty */
static gchar *
yaml_string(
	YamlMapping *mapping,
	const gchar *key
){
	const gchar *value;

	if (!yaml_mapping_has_member(mapping, key))
		return NULL;
	value = yaml_mapping_get_string_member(mapping, key);
	return value != NULL && value[0] != '\0' ? g_strdup(value) : NULL;
}

static gint64
yaml_int(
	YamlMapping *mapping,
	const gchar *key
){
	return yaml_mapping_has_member(mapping, key) ? yaml_mapping_get_int_member(mapping, key) : 0;
}

/* reads <pack_dir>/librefall-asset.yaml; NULL when absent or not this pack's */
static LfAssetManifest *
read_manifest(
	const gchar *pack_dir,
	const gchar *id
){
	g_autoptr(YamlParser) parser = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *stored_id = NULL;
	YamlNode *root;
	YamlMapping *mapping;
	LfAssetManifest *manifest;
	GStatBuf st;
	gsize length;
	gint64 number;

	/* the pack directory itself must be a real directory, not a link */
	if (g_lstat(pack_dir, &st) != 0 || !S_ISDIR(st.st_mode))
		return NULL;
	path = g_build_filename(pack_dir, LF_ASSET_MANIFEST_NAME, NULL);
	if (g_lstat(path, &st) != 0 || !S_ISREG(st.st_mode))
		return NULL;
	if (!g_file_get_contents(path, &text, &length, NULL))
		return NULL;
	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, (gssize)length, NULL))
		return NULL;
	root = yaml_parser_get_root(parser);
	if (root == NULL || yaml_node_get_node_type(root) != YAML_NODE_MAPPING)
		return NULL;
	mapping = yaml_node_get_mapping(root);
	stored_id = yaml_string(mapping, "id");
	if (g_strcmp0(stored_id, id) != 0)
		return NULL;

	manifest = manifest_new();
	manifest->id = g_steal_pointer(&stored_id);
	number = yaml_int(mapping, "nexus-mod");
	manifest->nexus_mod = number > 0 && number <= G_MAXINT ? (guint)number : 0;
	number = yaml_int(mapping, "file-id");
	manifest->file_id = number > 0 && number <= G_MAXINT ? (guint)number : 0;
	manifest->file_name = yaml_string(mapping, "file-name");
	manifest->version = yaml_string(mapping, "version");
	manifest->installed = yaml_int(mapping, "installed");
	manifest->path = g_strdup(pack_dir);
	return manifest;
}

LfAssetManifest *
lf_asset_store_get_manifest(
	LfAssetStore *self,
	const gchar  *id
){
	g_autofree gchar *pack_dir = NULL;

	g_return_val_if_fail(LF_IS_ASSET_STORE(self), NULL);
	if (!valid_id(id))
		return NULL;
	pack_dir = g_build_filename(self->dir, id, NULL);
	return read_manifest(pack_dir, id);
}

static gint
compare_manifest_ids(
	gconstpointer a,
	gconstpointer b
){
	const LfAssetManifest *ma = *(LfAssetManifest * const *)a;
	const LfAssetManifest *mb = *(LfAssetManifest * const *)b;

	return strcmp(ma->id, mb->id);
}

GPtrArray *
lf_asset_store_list_installed(
	LfAssetStore   *self,
	LfAssetCatalog *catalog
){
	g_autoptr(GPtrArray) found = NULL;
	GPtrArray *out;
	GDir *dir;
	const gchar *entry;
	guint i;

	g_return_val_if_fail(LF_IS_ASSET_STORE(self), NULL);

	found = g_ptr_array_new_with_free_func((GDestroyNotify)lf_asset_manifest_unref);
	dir = g_dir_open(self->dir, 0, NULL);
	if (dir != NULL) {
		while ((entry = g_dir_read_name(dir)) != NULL) {
			LfAssetManifest *manifest;

			/* .staging-* and .download-* are never packs */
			if (entry[0] == '.' || !valid_id(entry))
				continue;
			manifest = lf_asset_store_get_manifest(self, entry);
			if (manifest != NULL)
				g_ptr_array_add(found, manifest);
		}
		g_dir_close(dir);
	}
	g_ptr_array_sort(found, compare_manifest_ids);

	/* the catalogue's load order first, the rest by id */
	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_asset_manifest_unref);
	if (catalog != NULL) {
		GPtrArray *packs;

		packs = lf_asset_catalog_get_packs(catalog);
		for (i = 0; i < packs->len; i++) {
			const gchar *id;
			guint j;

			id = lf_asset_pack_get_id((LfAssetPack *)g_ptr_array_index(packs, i));
			for (j = 0; j < found->len; j++) {
				LfAssetManifest *manifest;

				manifest = (LfAssetManifest *)g_ptr_array_index(found, j);
				if (manifest != NULL && strcmp(manifest->id, id) == 0) {
					g_ptr_array_add(out, lf_asset_manifest_ref(manifest));
					/* taken: leave a hole so it is not added twice */
					lf_asset_manifest_unref(manifest);
					g_ptr_array_index(found, j) = NULL;
					break;
				}
			}
		}
	}
	for (i = 0; i < found->len; i++) {
		LfAssetManifest *manifest;

		manifest = (LfAssetManifest *)g_ptr_array_index(found, i);
		if (manifest != NULL)
			g_ptr_array_add(out, lf_asset_manifest_ref(manifest));
	}
	return out;
}

/* ------------------------------------------------------------------ */
/* Searching a pack                                                    */
/* ------------------------------------------------------------------ */

typedef enum {
	FIND_SUFFIX,
	FIND_DIR_NAMED,
	FIND_FILE_NAMED
} FindKind;

/* the entries of @path in name order (deterministic results) */
static GPtrArray *
sorted_entries(const gchar *path)
{
	GPtrArray *names;
	GDir *dir;
	const gchar *entry;

	names = g_ptr_array_new_with_free_func(g_free);
	dir = g_dir_open(path, 0, NULL);
	if (dir == NULL)
		return names;
	while ((entry = g_dir_read_name(dir)) != NULL)
		g_ptr_array_add(names, g_strdup(entry));
	g_dir_close(dir);
	return names;
}

static gint
compare_names(
	gconstpointer a,
	gconstpointer b
){
	return strcmp(*(const gchar * const *)a, *(const gchar * const *)b);
}

/*
 * walk:
 * Depth-first, name order, never through a symbolic link (lstat).  A
 * directory is reported (FIND_SUFFIX) before its children, so a pack's
 * outer bundle directory comes first.
 */
static void
walk(
	const gchar *path,
	guint        depth,
	FindKind     kind,
	const gchar *needle,
	GPtrArray   *out,
	gboolean     first_only
){
	g_autoptr(GPtrArray) names = NULL;
	gboolean matched;
	guint i;

	names = sorted_entries(path);
	g_ptr_array_sort(names, compare_names);
	matched = FALSE;
	for (i = 0; i < names->len; i++) {
		g_autofree gchar *child = NULL;
		const gchar *name;
		GStatBuf st;

		if (first_only && out->len > 0)
			return;
		name = (const gchar *)g_ptr_array_index(names, i);
		child = g_build_filename(path, name, NULL);
		if (g_lstat(child, &st) != 0)
			continue;
		if (S_ISREG(st.st_mode)) {
			if (kind == FIND_SUFFIX && !matched) {
				gsize nl;
				gsize sl;

				nl = strlen(name);
				sl = strlen(needle);
				if (nl > sl && g_ascii_strcasecmp(name + nl - sl, needle) == 0) {
					g_ptr_array_add(out, g_strdup(path));
					matched = TRUE;
				}
			} else if (kind == FIND_FILE_NAMED && g_ascii_strcasecmp(name, needle) == 0) {
				g_ptr_array_add(out, g_steal_pointer(&child));
				return;
			}
		}
	}
	if (depth >= LF_ASSET_STORE_SEARCH_DEPTH)
		return;
	for (i = 0; i < names->len; i++) {
		g_autofree gchar *child = NULL;
		const gchar *name;
		GStatBuf st;

		if (first_only && out->len > 0)
			return;
		name = (const gchar *)g_ptr_array_index(names, i);
		child = g_build_filename(path, name, NULL);
		if (g_lstat(child, &st) != 0 || !S_ISDIR(st.st_mode))
			continue;
		if (kind == FIND_DIR_NAMED && g_ascii_strcasecmp(name, needle) == 0)
			g_ptr_array_add(out, g_strdup(child));
		walk(child, depth + 1, kind, needle, out, first_only);
	}
}

static GPtrArray *
find_in_pack(
	LfAssetStore *self,
	const gchar  *id,
	FindKind      kind,
	const gchar  *needle,
	gboolean      first_only
){
	g_autoptr(LfAssetManifest) manifest = NULL;
	GPtrArray *out;

	out = g_ptr_array_new_with_free_func(g_free);
	manifest = lf_asset_store_get_manifest(self, id);
	if (manifest == NULL || needle == NULL || needle[0] == '\0')
		return out;
	walk(manifest->path, 0, kind, needle, out, first_only);
	return out;
}

static gchar **
to_strv(GPtrArray *array)
{
	g_ptr_array_add(array, NULL);
	return (gchar **)g_ptr_array_free(array, FALSE);
}

gchar **
lf_asset_store_find_dirs_with_suffix(
	LfAssetStore *self,
	const gchar  *id,
	const gchar  *suffix
){
	g_return_val_if_fail(LF_IS_ASSET_STORE(self), NULL);
	return to_strv(find_in_pack(self, id, FIND_SUFFIX, suffix, FALSE));
}

gchar **
lf_asset_store_find_dirs_named(
	LfAssetStore *self,
	const gchar  *id,
	const gchar  *name
){
	g_return_val_if_fail(LF_IS_ASSET_STORE(self), NULL);
	return to_strv(find_in_pack(self, id, FIND_DIR_NAMED, name, FALSE));
}

gchar *
lf_asset_store_find_file(
	LfAssetStore *self,
	const gchar  *id,
	const gchar  *name
){
	g_autoptr(GPtrArray) found = NULL;

	g_return_val_if_fail(LF_IS_ASSET_STORE(self), NULL);
	found = find_in_pack(self, id, FIND_FILE_NAMED, name, TRUE);
	if (found->len == 0)
		return NULL;
	return g_strdup((const gchar *)g_ptr_array_index(found, 0));
}

/* ------------------------------------------------------------------ */
/* Installing                                                          */
/* ------------------------------------------------------------------ */

#ifdef LF_HAS_LIBARCHIVE

/* a YAML double-quoted scalar: backslashes, quotes and controls escaped */
static void
append_quoted(
	GString     *out,
	const gchar *text
){
	const gchar *p;

	g_string_append_c(out, '"');
	for (p = text != NULL ? text : ""; *p != '\0'; p++) {
		if (*p == '"' || *p == '\\')
			g_string_append_printf(out, "\\%c", *p);
		else if ((guchar)*p < 0x20)
			g_string_append_printf(out, "\\x%02x", (guint)(guchar)*p);
		else
			g_string_append_c(out, *p);
	}
	g_string_append_c(out, '"');
}

static gchar *
manifest_to_yaml(LfAssetManifest *manifest)
{
	g_autoptr(GDateTime) when = NULL;
	g_autofree gchar *stamp = NULL;
	GString *out;

	when = g_date_time_new_from_unix_utc(manifest->installed);
	stamp = when != NULL ? g_date_time_format_iso8601(when) : g_strdup("");
	out = g_string_new("# Written by librefall when it installed this pack; do not edit.\n");
	g_string_append(out, "id: ");
	append_quoted(out, manifest->id);
	g_string_append_printf(out, "\nnexus-mod: %u\nfile-id: %u\nfile-name: ", manifest->nexus_mod,
	                       manifest->file_id);
	append_quoted(out, manifest->file_name);
	g_string_append(out, "\nversion: ");
	append_quoted(out, manifest->version);
	g_string_append_printf(out, "\ninstalled: %" G_GINT64_FORMAT "\ninstalled-at: ", manifest->installed);
	append_quoted(out, stamp);
	g_string_append_c(out, '\n');
	return g_string_free(out, FALSE);
}

/* nftw callback: removes without following links (FTW_PHYS) */
static gint
remove_one(
	const gchar       *path,
	const struct stat *st,
	gint               flag,
	struct FTW        *ftw
){
	(void)st;
	(void)flag;
	(void)ftw;
	if (remove(path) != 0 && errno != ENOENT)
		g_debug("assets: could not remove %s: %s", path, g_strerror(errno));
	return 0;
}

/* removes a staging or old directory tree; links are removed, never followed */
static void
remove_tree(const gchar *path)
{
	if (path == NULL)
		return;
	nftw(path, remove_one, 16, FTW_DEPTH | FTW_PHYS);
}

/*
 * split_entry_path:
 * An archive path as components: "/" and "\" both separate (Windows
 * zips), empty and "." components drop out.  Absolute paths, a drive
 * letter ("C:"), ".." anywhere and an empty result are refused.
 */
static gchar **
split_entry_path(
	const gchar  *raw,
	GError      **error
){
	g_autofree gchar *path = NULL;
	g_auto(GStrv) parts = NULL;
	GPtrArray *kept;
	gchar *p;
	guint i;

	if (raw == NULL || raw[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "an entry has no name");
		return NULL;
	}
	path = g_strdup(raw);
	for (p = path; *p != '\0'; p++) {
		if (*p == '\\')
			*p = '/';
	}
	if (path[0] == '/') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "entry \"%s\" has an absolute path", raw);
		return NULL;
	}
	if (g_ascii_isalpha(path[0]) && path[1] == ':') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "entry \"%s\" names a drive", raw);
		return NULL;
	}
	parts = g_strsplit(path, "/", -1);
	kept = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; parts[i] != NULL; i++) {
		if (parts[i][0] == '\0' || strcmp(parts[i], ".") == 0)
			continue;
		if (strcmp(parts[i], "..") == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "entry \"%s\" leaves the pack (..)", raw);
			g_ptr_array_unref(kept);
			return NULL;
		}
		g_ptr_array_add(kept, g_strdup(parts[i]));
	}
	if (kept->len == 0) {
		g_ptr_array_unref(kept);
		return g_new0(gchar *, 1);
	}
	g_ptr_array_add(kept, NULL);
	return (gchar **)g_ptr_array_free(kept, FALSE);
}

/*
 * open_dirs:
 * Walks @n components from @root_fd, creating missing directories when
 * @create, opening each with O_NOFOLLOW so a symbolic link (planted by
 * an earlier entry) is never traversed.  Returns a new descriptor.
 */
static gint
open_dirs(
	gint           root_fd,
	gchar * const *parts,
	guint          n,
	gboolean       create,
	const gchar   *raw,
	GError       **error
){
	gint fd;
	guint i;

	fd = dup(root_fd);
	if (fd < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "dup: %s", g_strerror(errno));
		return -1;
	}
	for (i = 0; i < n; i++) {
		gint next;

		if (create && mkdirat(fd, parts[i], 0755) != 0 && errno != EEXIST) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "entry \"%s\": %s", raw, g_strerror(errno));
			close(fd);
			return -1;
		}
		next = openat(fd, parts[i], O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (next < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "entry \"%s\": %s is not a directory of the pack (%s)", raw, parts[i],
			            g_strerror(errno));
			close(fd);
			return -1;
		}
		close(fd);
		fd = next;
	}
	return fd;
}

/* creates @leaf in @dir_fd fresh: an earlier file or link of that name goes first */
static gint
create_file(
	gint         dir_fd,
	const gchar *leaf,
	const gchar *raw,
	GError     **error
){
	gint fd;

	fd = openat(dir_fd, leaf, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
	if (fd < 0 && errno == EEXIST) {
		/* a repeated entry: unlinkat never follows a link */
		if (unlinkat(dir_fd, leaf, 0) == 0)
			fd = openat(dir_fd, leaf, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
	}
	if (fd < 0)
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "entry \"%s\": %s", raw, g_strerror(errno));
	return fd;
}

/* the entry's data into @fd, counting against the size cap */
static gboolean
copy_data(
	struct archive *a,
	gint            fd,
	guint64        *total,
	guint64         max_bytes,
	const gchar    *raw,
	GError        **error
){
	gchar buffer[64 * 1024];

	for (;;) {
		la_ssize_t got;
		gssize written;
		gssize off;

		got = archive_read_data(a, buffer, sizeof buffer);
		if (got == 0)
			return TRUE;
		if (got < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "entry \"%s\": %s", raw,
			            archive_error_string(a) != NULL ? archive_error_string(a) : "read error");
			return FALSE;
		}
		*total += (guint64)got;
		if (*total > max_bytes) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "the archive extracts to more than %" G_GUINT64_FORMAT " bytes", max_bytes);
			return FALSE;
		}
		for (off = 0; off < (gssize)got; off += written) {
			written = write(fd, buffer + off, (gsize)got - (gsize)off);
			if (written < 0) {
				if (errno == EINTR) {
					written = 0;
					continue;
				}
				g_set_error(error, LF_ERROR, LF_ERROR_IO, "entry \"%s\": %s", raw, g_strerror(errno));
				return FALSE;
			}
		}
	}
}

/*
 * safe_link_target:
 * A symbolic link may only point down from where it is: relative, no
 * ".." (with "..", a link through another link can climb out even when
 * the text looks inside), no drive letter.
 */
static gboolean
safe_link_target(const gchar *target)
{
	g_auto(GStrv) parts = NULL;
	guint i;

	if (target == NULL || target[0] == '\0' || target[0] == '/' || target[0] == '\\')
		return FALSE;
	if (g_ascii_isalpha(target[0]) && target[1] == ':')
		return FALSE;
	parts = g_strsplit_set(target, "/\\", -1);
	for (i = 0; parts[i] != NULL; i++) {
		if (strcmp(parts[i], "..") == 0)
			return FALSE;
	}
	return TRUE;
}

/* one archive entry below @root_fd */
static gboolean
extract_entry(
	struct archive       *a,
	struct archive_entry *entry,
	gint                  root_fd,
	guint64              *total,
	guint64               max_bytes,
	GError              **error
){
	g_auto(GStrv) parts = NULL;
	const gchar *raw;
	const gchar *hardlink;
	const gchar *leaf;
	mode_t type;
	guint n;
	gint dir_fd;
	gint fd;
	gboolean ok;

	raw = archive_entry_pathname_utf8(entry);
	if (raw == NULL)
		raw = archive_entry_pathname(entry);
	parts = split_entry_path(raw, error);
	if (parts == NULL)
		return FALSE;
	n = g_strv_length(parts);
	type = archive_entry_filetype(entry);
	hardlink = archive_entry_hardlink(entry);

	/* "./" alone is the root itself; anything else needs a name */
	if (n == 0) {
		if (type == AE_IFDIR && hardlink == NULL)
			return TRUE;
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "entry \"%s\" has no name", raw);
		return FALSE;
	}

	if (hardlink == NULL && type == AE_IFDIR) {
		fd = open_dirs(root_fd, parts, n, TRUE, raw, error);
		if (fd < 0)
			return FALSE;
		close(fd);
		return TRUE;
	}

	if (hardlink == NULL && type != AE_IFREG && type != AE_IFLNK) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entry \"%s\" is a device, FIFO or socket", raw);
		return FALSE;
	}

	dir_fd = open_dirs(root_fd, parts, n - 1, TRUE, raw, error);
	if (dir_fd < 0)
		return FALSE;
	leaf = parts[n - 1];
	ok = TRUE;

	if (hardlink != NULL) {
		g_auto(GStrv) target = NULL;
		gint target_dir;
		struct stat st;
		guint tn;

		/* only to a regular file already extracted inside the pack */
		target = split_entry_path(hardlink, error);
		tn = target != NULL ? g_strv_length(target) : 0;
		if (target == NULL || tn == 0) {
			if (target != NULL)
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "entry \"%s\" is a hard link to nothing", raw);
			close(dir_fd);
			return FALSE;
		}
		target_dir = open_dirs(root_fd, target, tn - 1, FALSE, raw, error);
		if (target_dir < 0) {
			close(dir_fd);
			return FALSE;
		}
		if (fstatat(target_dir, target[tn - 1], &st, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(st.st_mode)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "entry \"%s\" is a hard link to \"%s\", not an extracted file", raw, hardlink);
			ok = FALSE;
		} else {
			unlinkat(dir_fd, leaf, 0);
			if (linkat(target_dir, target[tn - 1], dir_fd, leaf, 0) != 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_IO, "entry \"%s\": %s", raw, g_strerror(errno));
				ok = FALSE;
			}
		}
		close(target_dir);
	} else if (type == AE_IFLNK) {
		const gchar *target;

		target = archive_entry_symlink_utf8(entry);
		if (target == NULL)
			target = archive_entry_symlink(entry);
		if (!safe_link_target(target)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "entry \"%s\" is a symbolic link out of the pack (%s)", raw,
			            target != NULL ? target : "no target");
			ok = FALSE;
		} else {
			unlinkat(dir_fd, leaf, 0);
			if (symlinkat(target, dir_fd, leaf) != 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_IO, "entry \"%s\": %s", raw, g_strerror(errno));
				ok = FALSE;
			}
		}
	} else {
		fd = create_file(dir_fd, leaf, raw, error);
		if (fd < 0) {
			ok = FALSE;
		} else {
			ok = copy_data(a, fd, total, max_bytes, raw, error);
			if (close(fd) != 0 && ok) {
				g_set_error(error, LF_ERROR, LF_ERROR_IO, "entry \"%s\": %s", raw, g_strerror(errno));
				ok = FALSE;
			}
		}
	}
	close(dir_fd);
	return ok;
}

/* the whole archive into @staging (an empty directory) */
static gboolean
extract_archive(
	LfAssetStore *self,
	const gchar  *archive_path,
	const gchar  *staging,
	GError      **error
){
	struct archive *a;
	struct archive_entry *entry;
	guint64 total;
	guint count;
	gint root_fd;
	gint r;
	gboolean ok;

	root_fd = open(staging, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (root_fd < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", staging, g_strerror(errno));
		return FALSE;
	}
	a = archive_read_new();
	archive_read_support_filter_all(a);
	archive_read_support_format_all(a);
	if (archive_read_open_filename(a, archive_path, 64 * 1024) != ARCHIVE_OK) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", archive_path,
		            archive_error_string(a) != NULL ? archive_error_string(a) : "not an archive");
		archive_read_free(a);
		close(root_fd);
		return FALSE;
	}

	total = 0;
	count = 0;
	ok = TRUE;
	while (ok && (r = archive_read_next_header(a, &entry)) != ARCHIVE_EOF) {
		if (r < ARCHIVE_WARN) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", archive_path,
			            archive_error_string(a) != NULL ? archive_error_string(a) : "unreadable entry");
			ok = FALSE;
			break;
		}
		if (++count > self->max_entries) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s holds more than %u entries", archive_path, self->max_entries);
			ok = FALSE;
			break;
		}
		ok = extract_entry(a, entry, root_fd, &total, self->max_bytes, error);
		if (!ok)
			g_prefix_error(error, "%s: ", archive_path);
	}
	if (ok && count == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: the archive is empty", archive_path);
		ok = FALSE;
	}
	archive_read_free(a);
	close(root_fd);
	return ok;
}

/* writes the manifest inside @pack_dir without following a link there */
static gboolean
write_manifest(
	const gchar     *pack_dir,
	LfAssetManifest *manifest,
	GError         **error
){
	g_autofree gchar *text = NULL;
	g_autofree gchar *path = NULL;
	gssize length;
	gssize off;
	gint fd;

	text = manifest_to_yaml(manifest);
	path = g_build_filename(pack_dir, LF_ASSET_MANIFEST_NAME, NULL);
	/* an archive's own file of that name is replaced */
	if (unlink(path) != 0 && errno != ENOENT) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", path, g_strerror(errno));
		return FALSE;
	}
	fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
	if (fd < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", path, g_strerror(errno));
		return FALSE;
	}
	length = (gssize)strlen(text);
	for (off = 0; off < length;) {
		gssize written;

		written = write(fd, text + off, (gsize)(length - off));
		if (written < 0) {
			if (errno == EINTR)
				continue;
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", path, g_strerror(errno));
			close(fd);
			return FALSE;
		}
		off += written;
	}
	if (close(fd) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", path, g_strerror(errno));
		return FALSE;
	}
	return TRUE;
}

/*
 * publish:
 * Moves the finished @staging to @final.  When @final exists the two are
 * exchanged in one rename (the old install is never missing), then the
 * old tree, now at @staging, is removed.  A file system without
 * renameat2 gets the two-step fallback.
 */
static gboolean
publish(
	const gchar  *dir,
	const gchar  *id,
	const gchar  *staging,
	const gchar  *final,
	GError      **error
){
	if (renameat2(AT_FDCWD, staging, AT_FDCWD, final, RENAME_NOREPLACE) == 0)
		return TRUE;
	if (errno == EEXIST) {
		if (renameat2(AT_FDCWD, staging, AT_FDCWD, final, RENAME_EXCHANGE) == 0) {
			remove_tree(staging);
			return TRUE;
		}
	}
	if (errno == EINVAL || errno == ENOSYS) {
		g_autofree gchar *old = NULL;
		g_autofree gchar *old_template = NULL;

		old_template = g_strdup_printf(".old-%s-XXXXXX", id);
		old = g_build_filename(dir, old_template, NULL);
		if (g_mkdtemp_full(old, 0700) == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", dir, g_strerror(errno));
			return FALSE;
		}
		g_rmdir(old);
		if (g_file_test(final, G_FILE_TEST_EXISTS) && g_rename(final, old) != 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", final, g_strerror(errno));
			return FALSE;
		}
		if (g_rename(staging, final) != 0) {
			gint saved;

			saved = errno;
			g_rename(old, final);
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", final, g_strerror(saved));
			return FALSE;
		}
		remove_tree(old);
		return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", final, g_strerror(errno));
	return FALSE;
}

#endif /* LF_HAS_LIBARCHIVE */

LfAssetManifest *
lf_asset_store_install_archive(
	LfAssetStore  *self,
	const gchar   *id,
	const gchar   *archive,
	guint          nexus_mod,
	guint          file_id,
	const gchar   *file_name,
	const gchar   *version,
	GError       **error
){
	g_return_val_if_fail(LF_IS_ASSET_STORE(self), NULL);
	g_return_val_if_fail(archive != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!valid_id(id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "\"%s\" is not a pack id", id != NULL ? id : "");
		return NULL;
	}
#ifndef LF_HAS_LIBARCHIVE
	(void)nexus_mod;
	(void)file_id;
	(void)file_name;
	(void)version;
	g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
	            "this librefall was built without libarchive, so it cannot unpack %s "
	            "(install the Fedora package libarchive-devel and rebuild)", archive);
	return NULL;
#else
	{
		g_autofree gchar *template = NULL;
		g_autofree gchar *staging = NULL;
		g_autofree gchar *final = NULL;
		g_autofree gchar *base = NULL;
		LfAssetManifest *manifest;

		if (!g_file_test(archive, G_FILE_TEST_IS_REGULAR)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s is not a file", archive);
			return NULL;
		}
		if (g_mkdir_with_parents(self->dir, 0755) != 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", self->dir, g_strerror(errno));
			return NULL;
		}
		template = g_strdup_printf(".staging-%s-XXXXXX", id);
		staging = g_build_filename(self->dir, template, NULL);
		if (g_mkdtemp_full(staging, 0755) == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", self->dir, g_strerror(errno));
			return NULL;
		}

		if (!extract_archive(self, archive, staging, error)) {
			remove_tree(staging);
			return NULL;
		}

		base = g_path_get_basename(archive);
		manifest = manifest_new();
		manifest->id = g_strdup(id);
		manifest->nexus_mod = nexus_mod;
		manifest->file_id = file_id;
		manifest->file_name = g_strdup(file_name != NULL ? file_name : base);
		manifest->version = g_strdup(version);
		manifest->installed = g_get_real_time() / G_USEC_PER_SEC;
		if (!write_manifest(staging, manifest, error)) {
			lf_asset_manifest_unref(manifest);
			remove_tree(staging);
			return NULL;
		}

		final = g_build_filename(self->dir, id, NULL);
		if (!publish(self->dir, id, staging, final, error)) {
			lf_asset_manifest_unref(manifest);
			remove_tree(staging);
			return NULL;
		}
		manifest->path = g_steal_pointer(&final);
		return manifest;
	}
#endif
}

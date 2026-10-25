/*
 * lf-vfs.c - layered virtual filesystem over ARENA2 and mod overlays
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"

#include <string.h>

/* a directory overlay, a replacement pack (indexed), or (M9 U9.2) a
 * source such as a .dfmod bundle */
typedef struct {
	gchar       *directory;
	LfVfsSource *source;
	gchar       *owner;
	GHashTable  *index;  /* packs: lower-case relative path -> full path */
} Overlay;

/* how deep a pack's tree is indexed (DFU packs nest three levels) */
#define PACK_INDEX_DEPTH (8)

/* the prefix of a replacement pack's owner tag */
#define PACK_OWNER_PREFIX "pack:"


struct _LfVfs {
	GObject    parent_instance;

	gchar     *arena2_path;
	GPtrArray *overlays;   /* Overlay*, bottom first; searched from the end */
	GPtrArray *packs;      /* Overlay*, bottom first; searched before overlays */
};

G_DEFINE_FINAL_TYPE(LfVfs, lf_vfs, G_TYPE_OBJECT)

static void
overlay_free(gpointer data)
{
	Overlay *o;

	o = (Overlay *)data;
	g_free(o->directory);
	g_clear_object(&o->source);
	g_free(o->owner);
	if (o->index != NULL)
		g_hash_table_unref(o->index);
	g_free(o);
}

static void
lf_vfs_finalize(GObject *object)
{
	LfVfs *self;

	self = LF_VFS(object);
	g_free(self->arena2_path);
	g_ptr_array_unref(self->overlays);
	g_ptr_array_unref(self->packs);

	G_OBJECT_CLASS(lf_vfs_parent_class)->finalize(object);
}

static void
lf_vfs_class_init(LfVfsClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_vfs_finalize;
}

static void
lf_vfs_init(LfVfs *self)
{
	self->overlays = g_ptr_array_new_with_free_func(overlay_free);
	self->packs = g_ptr_array_new_with_free_func(overlay_free);
}

LfVfs *
lf_vfs_new(const gchar *arena2_path)
{
	LfVfs *self;

	g_return_val_if_fail(arena2_path != NULL, NULL);

	self = (LfVfs *)g_object_new(LF_TYPE_VFS, NULL);
	self->arena2_path = g_strdup(arena2_path);
	return self;
}

const gchar *
lf_vfs_get_arena2_path(LfVfs *self)
{
	g_return_val_if_fail(LF_IS_VFS(self), NULL);
	return self->arena2_path;
}

void
lf_vfs_add_overlay(
	LfVfs       *self,
	const gchar *directory,
	const gchar *owner
){
	Overlay *o;

	g_return_if_fail(LF_IS_VFS(self));
	g_return_if_fail(directory != NULL);

	o = g_new0(Overlay, 1);
	o->directory = g_strdup(directory);
	o->owner = g_strdup(owner);
	g_ptr_array_add(self->overlays, o);
}

guint
lf_vfs_remove_overlays(
	LfVfs       *self,
	const gchar *owner
){
	guint removed;
	guint i;

	g_return_val_if_fail(LF_IS_VFS(self), 0);
	g_return_val_if_fail(owner != NULL, 0);

	removed = 0;
	i = 0;
	while (i < self->overlays->len) {
		Overlay *o;

		o = (Overlay *)g_ptr_array_index(self->overlays, i);
		if (g_strcmp0(o->owner, owner) == 0) {
			g_ptr_array_remove_index(self->overlays, i);
			removed++;
		} else {
			i++;
		}
	}
	return removed;
}

guint
lf_vfs_get_overlay_count(LfVfs *self)
{
	g_return_val_if_fail(LF_IS_VFS(self), 0);
	return self->overlays->len;
}

gchar *
lf_vfs_find_arena2(
	LfVfs       *self,
	const gchar *name
){
	gchar *path;

	g_return_val_if_fail(LF_IS_VFS(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	path = lf_fs_resolve_ci(self->arena2_path, name);
	if (path != NULL && !g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
		g_free(path);
		return NULL;
	}
	return path;
}

/*
 * index_tree:
 * Records every regular file below @dir under its lower-case path
 * relative to the pack root.  Packs hold thousands of files and most
 * lookups miss, so a case-insensitive directory scan per lookup (what
 * lf_fs_resolve_ci() does for mods) would be far too slow.
 */
static void
index_tree(
	GHashTable  *index,
	const gchar *dir,
	const gchar *prefix,
	guint        depth
){
	g_autoptr(GDir) handle = NULL;
	const gchar *entry;

	if (depth > PACK_INDEX_DEPTH)
		return;
	handle = g_dir_open(dir, 0, NULL);
	if (handle == NULL)
		return;
	while ((entry = g_dir_read_name(handle)) != NULL) {
		g_autofree gchar *full = NULL;
		g_autofree gchar *relative = NULL;

		full = g_build_filename(dir, entry, NULL);
		relative = prefix != NULL ? g_strconcat(prefix, "/", entry, NULL) : g_strdup(entry);
		if (g_file_test(full, G_FILE_TEST_IS_DIR)) {
			index_tree(index, full, relative, depth + 1);
		} else if (g_file_test(full, G_FILE_TEST_IS_REGULAR)) {
			gchar *key;

			key = g_ascii_strdown(relative, -1);
			/* an exact-case name wins over a case-folded twin */
			if (!g_hash_table_contains(index, key) || strcmp(key, relative) == 0)
				g_hash_table_insert(index, key, g_steal_pointer(&full));
			else
				g_free(key);
		}
	}
}

/* "Textures//Img/X.png" -> "textures/img/x.png": the index's key form */
static gchar *
index_key(const gchar *relative)
{
	GString *out;
	const gchar *p;

	out = g_string_new(NULL);
	for (p = relative; *p != '\0'; p++) {
		if (*p == '/' && (out->len == 0 || out->str[out->len - 1] == '/'))
			continue;
		g_string_append_c(out, g_ascii_tolower(*p));
	}
	if (out->len > 0 && out->str[out->len - 1] == '/')
		g_string_truncate(out, out->len - 1);
	return g_string_free(out, FALSE);
}

/*
 * search_layer:
 * The first of @candidates inside the overlays of @layer, top first.
 */
static gchar *
search_layer(
	GPtrArray           *layer,
	const gchar * const *candidates,
	const gchar        **out_owner,
	gint                *out_index
){
	guint i;

	for (i = layer->len; i > 0; i--) {
		Overlay *o;
		gint c;

		o = (Overlay *)g_ptr_array_index(layer, i - 1);
		for (c = 0; candidates[c] != NULL; c++) {
			gchar *path;

			if (o->source != NULL) {
				/* a .dfmod bundle answers the same Daggerfall Unity
				 * names a loose-file pack does (M9 U9.2) */
				path = lf_vfs_source_find_file(o->source, candidates[c]);
			} else if (o->index != NULL) {
				g_autofree gchar *key = index_key(candidates[c]);

				path = g_strdup((const gchar *)g_hash_table_lookup(o->index, key));
			} else {
				path = lf_fs_resolve_ci(o->directory, candidates[c]);
			}
			if (path != NULL && g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
				if (out_owner != NULL)
					*out_owner = o->owner;
				if (out_index != NULL)
					*out_index = c;
				return path;
			}
			g_free(path);
		}
	}
	return NULL;
}

gchar *
lf_vfs_find_override_first(
	LfVfs               *self,
	const gchar * const *candidates,
	const gchar        **out_owner,
	gint                *out_index
){
	gchar *path;

	g_return_val_if_fail(LF_IS_VFS(self), NULL);
	g_return_val_if_fail(candidates != NULL, NULL);

	if (out_owner != NULL)
		*out_owner = NULL;
	if (out_index != NULL)
		*out_index = -1;

	/* replacement packs first (loose files beat mods), then the mods;
	 * inside each layer the latest addition wins */
	path = search_layer(self->packs, candidates, out_owner, out_index);
	if (path == NULL)
		path = search_layer(self->overlays, candidates, out_owner, out_index);
	return path;
}

gchar *
lf_vfs_find_override(
	LfVfs        *self,
	const gchar  *relative,
	const gchar **out_owner
){
	const gchar *candidates[2];

	g_return_val_if_fail(LF_IS_VFS(self), NULL);
	g_return_val_if_fail(relative != NULL, NULL);

	candidates[0] = relative;
	candidates[1] = NULL;
	return lf_vfs_find_override_first(self, candidates, out_owner, NULL);
}

void
lf_vfs_add_pack(
	LfVfs       *self,
	const gchar *directory,
	const gchar *pack_id
){
	Overlay *o;

	g_return_if_fail(LF_IS_VFS(self));
	g_return_if_fail(directory != NULL);
	g_return_if_fail(pack_id != NULL);

	o = g_new0(Overlay, 1);
	o->directory = g_strdup(directory);
	o->owner = g_strconcat(PACK_OWNER_PREFIX, pack_id, NULL);
	o->index = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	index_tree(o->index, directory, NULL, 0);
	g_ptr_array_add(self->packs, o);
}

guint
lf_vfs_remove_packs(LfVfs *self)
{
	guint removed;

	g_return_val_if_fail(LF_IS_VFS(self), 0);

	removed = self->packs->len;
	g_ptr_array_set_size(self->packs, 0);
	return removed;
}

guint
lf_vfs_get_pack_count(LfVfs *self)
{
	g_return_val_if_fail(LF_IS_VFS(self), 0);
	return self->packs->len;
}

GBytes *
lf_vfs_map_arena2(
	LfVfs        *self,
	const gchar  *name,
	GError      **error
){
	g_autofree gchar *path = NULL;
	g_autoptr(GMappedFile) mapped = NULL;

	g_return_val_if_fail(LF_IS_VFS(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	path = lf_vfs_find_arena2(self, name);
	if (path == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s not found in %s", name, self->arena2_path);
		return NULL;
	}

	mapped = g_mapped_file_new(path, FALSE, error);
	if (mapped == NULL)
		return NULL;
	return g_mapped_file_get_bytes(mapped);
}

/* ------------------------------------------------------------------ */
/* overlay sources (M9 U9.2)                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_INTERFACE(LfVfsSource, lf_vfs_source, G_TYPE_OBJECT)

static void
lf_vfs_source_default_init(LfVfsSourceInterface *iface)
{
	(void)iface;
}

gchar *
lf_vfs_source_find_file(
	LfVfsSource *self,
	const gchar *relative
){
	LfVfsSourceInterface *iface;

	g_return_val_if_fail(LF_IS_VFS_SOURCE(self), NULL);
	g_return_val_if_fail(relative != NULL, NULL);

	iface = LF_VFS_SOURCE_GET_IFACE(self);
	if (iface->find_file == NULL)
		return NULL;
	return iface->find_file(self, relative);
}

gchar **
lf_vfs_source_list_files(LfVfsSource *self)
{
	LfVfsSourceInterface *iface;

	g_return_val_if_fail(LF_IS_VFS_SOURCE(self), NULL);

	iface = LF_VFS_SOURCE_GET_IFACE(self);
	if (iface->list_files == NULL)
		return g_new0(gchar *, 1);
	return iface->list_files(self);
}

gboolean
lf_vfs_source_contains(
	LfVfsSource *self,
	const gchar *relative
){
	LfVfsSourceInterface *iface;

	g_return_val_if_fail(LF_IS_VFS_SOURCE(self), FALSE);
	g_return_val_if_fail(relative != NULL, FALSE);

	iface = LF_VFS_SOURCE_GET_IFACE(self);
	if (iface->contains == NULL)
		return FALSE;
	return iface->contains(self, relative);
}

gboolean
lf_vfs_source_image_size(
	LfVfsSource *self,
	const gchar *relative,
	guint       *width,
	guint       *height
){
	LfVfsSourceInterface *iface;

	g_return_val_if_fail(LF_IS_VFS_SOURCE(self), FALSE);
	g_return_val_if_fail(relative != NULL, FALSE);
	g_return_val_if_fail(width != NULL && height != NULL, FALSE);

	*width = 0;
	*height = 0;
	iface = LF_VFS_SOURCE_GET_IFACE(self);
	if (iface->image_size == NULL)
		return FALSE;
	return iface->image_size(self, relative, width, height);
}

GBytes *
lf_vfs_source_load_rgba(
	LfVfsSource *self,
	const gchar *relative,
	guint       *width,
	guint       *height,
	GError     **error
){
	LfVfsSourceInterface *iface;

	g_return_val_if_fail(LF_IS_VFS_SOURCE(self), NULL);
	g_return_val_if_fail(relative != NULL, NULL);
	g_return_val_if_fail(width != NULL && height != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	*width = 0;
	*height = 0;
	iface = LF_VFS_SOURCE_GET_IFACE(self);
	if (iface->load_rgba == NULL)
		return NULL;
	return iface->load_rgba(self, relative, width, height, error);
}

GBytes *
lf_vfs_source_load_blocks(
	LfVfsSource *self,
	const gchar *relative,
	gint        *format,
	guint       *width,
	guint       *height
){
	LfVfsSourceInterface *iface;

	g_return_val_if_fail(LF_IS_VFS_SOURCE(self), NULL);
	g_return_val_if_fail(relative != NULL, NULL);
	g_return_val_if_fail(format != NULL, NULL);
	g_return_val_if_fail(width != NULL && height != NULL, NULL);

	*format = 0;
	*width = 0;
	*height = 0;
	iface = LF_VFS_SOURCE_GET_IFACE(self);
	if (iface->load_blocks == NULL)
		return NULL;
	return iface->load_blocks(self, relative, format, width, height);
}

/*
 * claim_path:
 * How @relative sits in one overlay, without decoding.
 *  1  a source has it (@out_path stays NULL)
 *  0  a loose file has it (@out_path is that file when non-NULL)
 * -1  this overlay does not have it
 */
static gint
claim_path(
	Overlay      *o,
	const gchar  *relative,
	gchar       **out_path
){
	if (o->source != NULL)
		return lf_vfs_source_contains(o->source, relative) ? 1 : -1;

	if (o->index != NULL) {
		g_autofree gchar *key = NULL;
		const gchar *found;

		key = index_key(relative);
		found = (const gchar *)g_hash_table_lookup(o->index, key);
		if (found == NULL || !g_file_test(found, G_FILE_TEST_IS_REGULAR))
			return -1;
		if (out_path != NULL)
			*out_path = g_strdup(found);
		return 0;
	}

	{
		gchar *path;

		path = lf_fs_resolve_ci(o->directory, relative);
		if (path == NULL || !g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
			g_free(path);
			return -1;
		}
		if (out_path != NULL)
			*out_path = path;
		else
			g_free(path);
		return 0;
	}
}

/* the first claim in @layer, top first; packs and mods share this walk */
static gboolean
first_claim(
	GPtrArray            *layer,
	const gchar * const  *candidates,
	gint                 *out_claim,
	Overlay             **out_overlay,
	gint                 *out_index,
	gchar               **out_path
){
	guint i;

	for (i = layer->len; i > 0; i--) {
		Overlay *o;
		gint c;

		o = (Overlay *)g_ptr_array_index(layer, i - 1);
		for (c = 0; candidates[c] != NULL; c++) {
			gint claim;

			claim = claim_path(o, candidates[c], out_path);
			if (claim < 0)
				continue;
			*out_claim = claim;
			*out_overlay = o;
			*out_index = c;
			return TRUE;
		}
	}
	return FALSE;
}

gboolean
lf_vfs_has_override_first(
	LfVfs               *self,
	const gchar * const *candidates,
	const gchar        **out_owner,
	gint                *out_index
){
	gint claim;
	gint index;
	Overlay *overlay;

	g_return_val_if_fail(LF_IS_VFS(self), FALSE);
	g_return_val_if_fail(candidates != NULL, FALSE);

	if (out_owner != NULL)
		*out_owner = NULL;
	if (out_index != NULL)
		*out_index = -1;

	overlay = NULL;
	index = -1;
	claim = -1;
	if (!first_claim(self->packs, candidates, &claim, &overlay, &index, NULL) &&
	    !first_claim(self->overlays, candidates, &claim, &overlay, &index, NULL))
		return FALSE;
	if (out_owner != NULL)
		*out_owner = overlay->owner;
	if (out_index != NULL)
		*out_index = index;
	return TRUE;
}

gboolean
lf_vfs_override_image_size(
	LfVfs               *self,
	const gchar * const *candidates,
	guint               *width,
	guint               *height
){
	gint claim;
	gint index;
	Overlay *overlay;

	g_return_val_if_fail(LF_IS_VFS(self), FALSE);
	g_return_val_if_fail(candidates != NULL, FALSE);
	g_return_val_if_fail(width != NULL && height != NULL, FALSE);

	*width = 0;
	*height = 0;
	overlay = NULL;
	index = -1;
	claim = -1;
	/* the winner is the same layer find_override would pick; a loose
	 * file has no header size, and a lower bundle must not answer for it */
	if (!first_claim(self->packs, candidates, &claim, &overlay, &index, NULL) &&
	    !first_claim(self->overlays, candidates, &claim, &overlay, &index, NULL))
		return FALSE;
	if (claim != 1)
		return FALSE;
	return lf_vfs_source_image_size(overlay->source, candidates[index], width, height);
}

GBytes *
lf_vfs_load_blocks(
	LfVfs               *self,
	const gchar * const *candidates,
	gint                *out_format,
	guint               *out_width,
	guint               *out_height
){
	gint claim;
	gint index;
	Overlay *overlay;

	g_return_val_if_fail(LF_IS_VFS(self), NULL);
	g_return_val_if_fail(candidates != NULL, NULL);
	g_return_val_if_fail(out_format != NULL, NULL);
	g_return_val_if_fail(out_width != NULL && out_height != NULL, NULL);

	*out_format = 0;
	*out_width = 0;
	*out_height = 0;
	overlay = NULL;
	index = -1;
	claim = -1;
	/* same winner as the header-size probe: a loose file answers NULL
	 * and a lower bundle must not hand over its blocks instead */
	if (!first_claim(self->packs, candidates, &claim, &overlay, &index, NULL) &&
	    !first_claim(self->overlays, candidates, &claim, &overlay, &index, NULL))
		return NULL;
	if (claim != 1)
		return NULL;
	return lf_vfs_source_load_blocks(overlay->source, candidates[index],
	                                 out_format, out_width, out_height);
}

gboolean
lf_vfs_open_override(
	LfVfs               *self,
	const gchar * const *candidates,
	GBytes             **out_rgba,
	guint               *out_width,
	guint               *out_height,
	gchar              **out_path,
	const gchar        **out_owner
){
	GPtrArray *layers[2];
	guint layer;

	g_return_val_if_fail(LF_IS_VFS(self), FALSE);
	g_return_val_if_fail(candidates != NULL, FALSE);
	g_return_val_if_fail(out_rgba != NULL && out_path != NULL, FALSE);
	g_return_val_if_fail(out_width != NULL && out_height != NULL, FALSE);

	*out_rgba = NULL;
	*out_path = NULL;
	*out_width = 0;
	*out_height = 0;
	if (out_owner != NULL)
		*out_owner = NULL;

	layers[0] = self->packs;
	layers[1] = self->overlays;
	for (layer = 0; layer < 2; layer++) {
		GPtrArray *stack;
		guint i;

		stack = layers[layer];
		for (i = stack->len; i > 0; i--) {
			Overlay *o;
			gint c;

			o = (Overlay *)g_ptr_array_index(stack, i - 1);
			for (c = 0; candidates[c] != NULL; c++) {
				g_autoptr(GError) error = NULL;
				g_autoptr(GBytes) rgba = NULL;
				gchar *path;
				guint w;
				guint h;
				gint claim;

				path = NULL;
				claim = claim_path(o, candidates[c], &path);
				if (claim < 0)
					continue;
				if (claim == 0) {
					*out_path = path;
					if (out_owner != NULL)
						*out_owner = o->owner;
					return TRUE;
				}
				g_free(path);
				w = 0;
				h = 0;
				rgba = lf_vfs_source_load_rgba(o->source, candidates[c], &w, &h, &error);
				if (rgba != NULL && w > 0 && h > 0) {
					*out_rgba = (GBytes *)g_steal_pointer(&rgba);
					*out_width = w;
					*out_height = h;
					if (out_owner != NULL)
						*out_owner = o->owner;
					return TRUE;
				}
				/* a source that has the name but cannot decode it:
				 * warn once inside the source, then try the next
				 * layer.  Do not export a PNG of the broken asset. */
			}
		}
	}
	return FALSE;
}

void
lf_vfs_add_source(
	LfVfs       *self,
	LfVfsSource *source,
	const gchar *owner
){
	Overlay *o;

	g_return_if_fail(LF_IS_VFS(self));
	g_return_if_fail(LF_IS_VFS_SOURCE(source));

	o = g_new0(Overlay, 1);
	o->source = (LfVfsSource *)g_object_ref(source);
	o->owner = g_strdup(owner);
	g_ptr_array_add(self->overlays, o);
}

GPtrArray *
lf_vfs_get_sources(LfVfs *self)
{
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_VFS(self), NULL);

	out = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = self->overlays->len; i > 0; i--) {
		Overlay *o;

		o = (Overlay *)g_ptr_array_index(self->overlays, i - 1);
		if (o->source != NULL)
			g_ptr_array_add(out, g_object_ref(o->source));
	}
	return out;
}

/* M19 (U19.4): each overlay that has the file, bottom first */
GPtrArray *
lf_vfs_find_override_all(
	LfVfs        *self,
	const gchar  *relative,
	GPtrArray   **out_owners
){
	const gchar *candidates[2];
	GPtrArray *paths;
	guint i;

	g_return_val_if_fail(LF_IS_VFS(self), NULL);
	g_return_val_if_fail(relative != NULL, NULL);

	paths = g_ptr_array_new_with_free_func(g_free);
	if (out_owners != NULL)
		*out_owners = g_ptr_array_new_with_free_func(g_free);
	candidates[0] = relative;
	candidates[1] = NULL;
	for (i = 0; i < self->overlays->len; i++) {
		g_autoptr(GPtrArray) one = NULL;
		const gchar *owner;
		gchar *path;

		/* the layer search on a one-overlay layer: the same matching rules */
		one = g_ptr_array_new();
		g_ptr_array_add(one, g_ptr_array_index(self->overlays, i));
		owner = NULL;
		path = search_layer(one, candidates, &owner, NULL);
		if (path == NULL)
			continue;
		g_ptr_array_add(paths, path);
		if (out_owners != NULL)
			g_ptr_array_add(*out_owners, g_strdup(owner != NULL ? owner : ""));
	}
	return paths;
}

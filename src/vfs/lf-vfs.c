/*
 * lf-vfs.c - layered virtual filesystem over ARENA2 and mod overlays
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"

/* a directory overlay, or (M9 U9.2) a source such as a .dfmod bundle */
typedef struct {
	gchar       *directory;
	LfVfsSource *source;
	gchar       *owner;
} Overlay;

struct _LfVfs {
	GObject    parent_instance;

	gchar     *arena2_path;
	GPtrArray *overlays;   /* Overlay*, bottom first; searched from the end */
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
	g_free(o);
}

static void
lf_vfs_finalize(GObject *object)
{
	LfVfs *self;

	self = LF_VFS(object);
	g_free(self->arena2_path);
	g_ptr_array_unref(self->overlays);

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

gchar *
lf_vfs_find_override(
	LfVfs        *self,
	const gchar  *relative,
	const gchar **out_owner
){
	guint i;

	g_return_val_if_fail(LF_IS_VFS(self), NULL);
	g_return_val_if_fail(relative != NULL, NULL);

	/* top of the stack first: the latest overlay wins */
	for (i = self->overlays->len; i > 0; i--) {
		Overlay *o;
		gchar *path;

		o = (Overlay *)g_ptr_array_index(self->overlays, i - 1);
		if (o->source != NULL)
			path = lf_vfs_source_find_file(o->source, relative);
		else
			path = lf_fs_resolve_ci(o->directory, relative);
		if (path != NULL && g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
			if (out_owner != NULL)
				*out_owner = o->owner;
			return path;
		}
		g_free(path);
	}

	if (out_owner != NULL)
		*out_owner = NULL;
	return NULL;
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

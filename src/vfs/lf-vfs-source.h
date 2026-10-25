/*
 * lf-vfs-source.h - overlay sources that are not plain directories
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_VFS_SOURCE_H
#define LF_VFS_SOURCE_H

#include <gio/gio.h>
#include "lf-types.h"
#include "vfs/lf-vfs.h"

G_BEGIN_DECLS

#define LF_TYPE_VFS_SOURCE (lf_vfs_source_get_type())

G_DECLARE_INTERFACE(LfVfsSource, lf_vfs_source, LF, VFS_SOURCE, GObject)

/* values load_blocks writes: the top mip is raw blocks of that format */
#define LF_VFS_BLOCKS_DXT1 (1)
#define LF_VFS_BLOCKS_DXT5 (2)
#define LF_VFS_BLOCKS_BC7  (3)

/**
 * LfVfsSourceInterface:
 * @parent_iface: the parent interface
 * @find_file: resolves an override path to a regular file on disk (a
 *   source may materialize it first, e.g. extract it from an archive into
 *   a cache), or returns %NULL when the source has no such file
 * @list_files: every override path the source provides
 * @contains: whether the source has @relative, without creating a file
 *   or decoding pixels; %NULL means the source does not answer
 * @image_size: width and height of a texture at @relative from its
 *   header, without decoding pixels; %FALSE when it is absent or the
 *   size is not known until the pixels are read
 * @load_rgba: decodes a texture at @relative to RGBA8 in memory, without
 *   writing a file; %NULL when it is absent or cannot be decoded
 * @load_blocks: the top mip of a DXT1, DXT5 or BC7 texture, without
 *   decoding it; %NULL when the source has no such compressed image
 *
 * An overlay of an #LfVfs that is not a plain directory: a Daggerfall
 * Unity .dfmod bundle (#LfDfmod) is one.  Sources sit in the same stack
 * as directory overlays, so every override lookup
 * (lf_vfs_find_override()) sees them and the usual "latest wins" rule
 * applies.  Paths are '/'-separated and matched case-insensitively.
 * Existence, header size, compressed blocks and in-memory decode do not
 * materialize a cache file; only @find_file does.
 */
struct _LfVfsSourceInterface {
	GTypeInterface parent_iface;

	gchar  *(*find_file)  (LfVfsSource *self,
	                       const gchar *relative);
	gchar **(*list_files) (LfVfsSource *self);
	gboolean (*contains)  (LfVfsSource *self,
	                       const gchar *relative);
	gboolean (*image_size)(LfVfsSource *self,
	                       const gchar *relative,
	                       guint       *width,
	                       guint       *height);
	GBytes  *(*load_rgba) (LfVfsSource *self,
	                       const gchar *relative,
	                       guint       *width,
	                       guint       *height,
	                       GError     **error);
	GBytes  *(*load_blocks)(LfVfsSource *self,
	                        const gchar *relative,
	                        gint        *format,
	                        guint       *width,
	                        guint       *height);

	/*< private >*/
	gpointer padding[2];
};

/**
 * lf_vfs_source_find_file:
 * @self: an #LfVfsSource
 * @relative: a '/'-separated override path, any case
 *
 * Returns: (transfer full) (nullable): the path of a regular file
 *   holding the override, or %NULL
 */
gchar *
lf_vfs_source_find_file(
	LfVfsSource *self,
	const gchar *relative
);

/**
 * lf_vfs_source_list_files:
 * @self: an #LfVfsSource
 *
 * Returns: (transfer full) (array zero-terminated=1): the override paths
 *   the source provides, in its own spelling
 */
gchar **
lf_vfs_source_list_files(LfVfsSource *self);

/**
 * lf_vfs_source_contains:
 * @self: an #LfVfsSource
 * @relative: a '/'-separated override path, any case
 *
 * Whether @self provides @relative.  Does not create a file and does
 * not decode pixels.  A source with no @contains method does not.
 *
 * Returns: %TRUE when the source has the path
 */
gboolean
lf_vfs_source_contains(
	LfVfsSource *self,
	const gchar *relative
);

/**
 * lf_vfs_source_image_size:
 * @self: an #LfVfsSource
 * @relative: a '/'-separated override path, any case
 * @width: (out): the texture width
 * @height: (out): the texture height
 *
 * The texture's header size, when the source knows it without reading
 * pixels.  Absent paths and loose files the source does not understand
 * return %FALSE.
 *
 * Returns: %TRUE when @width and @height were set
 */
gboolean
lf_vfs_source_image_size(
	LfVfsSource *self,
	const gchar *relative,
	guint       *width,
	guint       *height
);

/**
 * lf_vfs_source_load_rgba:
 * @self: an #LfVfsSource
 * @relative: a '/'-separated override path, any case
 * @width: (out): the texture width
 * @height: (out): the texture height
 * @error: return location for a #GError
 *
 * Decodes the texture at @relative to RGBA8, top row first, in memory.
 * Does not write a cache file.  An absent path returns %NULL with no
 * error.  A texture that cannot be decoded returns %NULL and sets
 * @error.
 *
 * Returns: (transfer full) (nullable): the pixels
 */
GBytes *
lf_vfs_source_load_rgba(
	LfVfsSource *self,
	const gchar *relative,
	guint       *width,
	guint       *height,
	GError     **error
);

/**
 * lf_vfs_source_load_blocks:
 * @self: an #LfVfsSource
 * @relative: a '/'-separated override path, any case
 * @format: (out): #LF_VFS_BLOCKS_DXT1, #LF_VFS_BLOCKS_DXT5 or
 *   #LF_VFS_BLOCKS_BC7
 * @width: (out): the texture width
 * @height: (out): the texture height
 *
 * The top mip of a DXT1, DXT5 or BC7 texture, still compressed.  Does
 * not decode pixels and does not write a file.  Anything else (absent,
 * a loose image, an uncompressed texture, a size that is not a multiple
 * of 4) returns %NULL with no error: the caller decodes RGBA instead.
 *
 * Returns: (transfer full) (nullable): the blocks
 */
GBytes *
lf_vfs_source_load_blocks(
	LfVfsSource *self,
	const gchar *relative,
	gint        *format,
	guint       *width,
	guint       *height
);

/**
 * lf_vfs_add_source:
 * @self: an #LfVfs
 * @source: an overlay source
 * @owner: (nullable): a tag such as "dfmod:name", for
 *   lf_vfs_remove_overlays()
 *
 * Pushes @source on top of the overlay stack, exactly like
 * lf_vfs_add_overlay() does for a directory.  The VFS keeps a reference.
 */
void
lf_vfs_add_source(
	LfVfs       *self,
	LfVfsSource *source,
	const gchar *owner
);

/**
 * lf_vfs_get_sources:
 * @self: an #LfVfs
 *
 * The overlay sources of @self (lf_vfs_add_source()), the top of the
 * stack (the one that wins) first.  Directory overlays and replacement
 * packs are not listed.  The model registry finds the mounted .dfmod
 * bundles' prefabs through this list (docs/mods/models.org).
 *
 * Returns: (transfer container) (element-type LfVfsSource): the sources
 */
GPtrArray *
lf_vfs_get_sources(LfVfs *self);

G_END_DECLS

#endif /* LF_VFS_SOURCE_H */

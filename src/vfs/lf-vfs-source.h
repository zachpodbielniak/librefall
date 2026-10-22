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

/**
 * LfVfsSourceInterface:
 * @parent_iface: the parent interface
 * @find_file: resolves an override path to a regular file on disk (a
 *   source may materialize it first, e.g. extract it from an archive into
 *   a cache), or returns %NULL when the source has no such file
 * @list_files: every override path the source provides
 *
 * An overlay of an #LfVfs that is not a plain directory: a Daggerfall
 * Unity .dfmod bundle (#LfDfmod) is one.  Sources sit in the same stack
 * as directory overlays, so every override lookup
 * (lf_vfs_find_override()) sees them and the usual "latest wins" rule
 * applies.  Paths are '/'-separated and matched case-insensitively.
 */
struct _LfVfsSourceInterface {
	GTypeInterface parent_iface;

	gchar  *(*find_file)  (LfVfsSource *self,
	                       const gchar *relative);
	gchar **(*list_files) (LfVfsSource *self);

	/*< private >*/
	gpointer padding[6];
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

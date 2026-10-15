/*
 * lf-vfs.h - layered virtual filesystem over ARENA2 and mod overlays
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_VFS_H
#define LF_VFS_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

#define LF_TYPE_VFS (lf_vfs_get_type())

G_DECLARE_FINAL_TYPE(LfVfs, lf_vfs, LF, VFS, GObject)

/**
 * LfVfs:
 *
 * Resolves data paths through a stack of directories: mod overlays
 * (most recently added first) above the game's ARENA2 directory.
 *
 * Two namespaces are used:
 *
 * - *ARENA2 names* such as "ARCH3D.BSA" resolve only inside ARENA2;
 *   archives are never replaced wholesale by mods.
 * - *Override paths* such as "textures/TEXTURE.210/3-0.png" resolve only
 *   inside overlays; the asset layer looks for them before decoding the
 *   original data.
 *
 * Every component is matched case-insensitively.
 */

/**
 * lf_vfs_new:
 * @arena2_path: the ARENA2 directory
 *
 * Returns: (transfer full): a VFS with no overlays
 */
LfVfs *
lf_vfs_new(const gchar *arena2_path);

/**
 * lf_vfs_get_arena2_path:
 * @self: an #LfVfs
 *
 * Returns: (transfer none): the ARENA2 directory
 */
const gchar *
lf_vfs_get_arena2_path(LfVfs *self);

/**
 * lf_vfs_add_overlay:
 * @self: an #LfVfs
 * @directory: a directory whose files override data, e.g. a mod's data/
 * @owner: (nullable): a tag such as the mod id, for removal
 *
 * Pushes @directory on top of the stack: it wins over every overlay
 * added before it.  Missing directories are accepted and simply never
 * match.
 */
void
lf_vfs_add_overlay(
	LfVfs       *self,
	const gchar *directory,
	const gchar *owner
);

/**
 * lf_vfs_remove_overlays:
 * @self: an #LfVfs
 * @owner: the owner tag
 *
 * Returns: the number of overlays removed
 */
guint
lf_vfs_remove_overlays(
	LfVfs       *self,
	const gchar *owner
);

/**
 * lf_vfs_get_overlay_count:
 * @self: an #LfVfs
 *
 * Returns: the number of overlays
 */
guint
lf_vfs_get_overlay_count(LfVfs *self);

/**
 * lf_vfs_find_arena2:
 * @self: an #LfVfs
 * @name: a file name inside ARENA2, any case
 *
 * Returns: (transfer full) (nullable): the full path, or %NULL
 */
gchar *
lf_vfs_find_arena2(
	LfVfs       *self,
	const gchar *name
);

/**
 * lf_vfs_find_override:
 * @self: an #LfVfs
 * @relative: a '/'-separated path inside an overlay
 * @out_owner: (out) (optional) (transfer none): owner of the overlay
 *   that matched
 *
 * Searches overlays from the top of the stack.
 *
 * Returns: (transfer full) (nullable): the full path, or %NULL
 */
gchar *
lf_vfs_find_override(
	LfVfs        *self,
	const gchar  *relative,
	const gchar **out_owner
);

/**
 * lf_vfs_map_arena2:
 * @self: an #LfVfs
 * @name: a file name inside ARENA2
 * @error: return location for a #GError
 *
 * Maps an ARENA2 file read-only.
 *
 * Returns: (transfer full) (nullable): the contents, or %NULL with
 *   %LF_ERROR_NOT_FOUND
 */
GBytes *
lf_vfs_map_arena2(
	LfVfs        *self,
	const gchar  *name,
	GError      **error
);

G_END_DECLS

#endif /* LF_VFS_H */

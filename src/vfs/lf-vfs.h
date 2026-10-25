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
 * Override paths are searched in two layers: first the replacement
 * packs (lf_vfs_add_pack(), the Overhauls picker's loose-file packs,
 * most recently added first), then the mod overlays.  Daggerfall Unity
 * gives loose files the same precedence over its mods.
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

/**
 * lf_vfs_add_pack:
 * @self: an #LfVfs
 * @directory: the root of a loose-file replacement pack (it holds
 *   `Textures/`, `Sound/`, `Fonts/` ... in Daggerfall Unity's layout)
 * @pack_id: the pack's id
 *
 * Pushes @directory on top of the pack layer, which is searched before
 * every mod overlay: it wins over every pack added before it.  The
 * owner lf_vfs_find_override() reports for a pack is "pack:" + @pack_id.
 * The pack's files are indexed once here (packs hold thousands of
 * files), so files added to it later are seen only after it is mounted
 * again.
 */
void
lf_vfs_add_pack(
	LfVfs       *self,
	const gchar *directory,
	const gchar *pack_id
);

/**
 * lf_vfs_remove_packs:
 * @self: an #LfVfs
 *
 * Removes every replacement pack (mod overlays stay).
 *
 * Returns: the number of packs removed
 */
guint
lf_vfs_remove_packs(LfVfs *self);

/**
 * lf_vfs_get_pack_count:
 * @self: an #LfVfs
 *
 * Returns: the number of replacement packs mounted
 */
guint
lf_vfs_get_pack_count(LfVfs *self);

/**
 * lf_vfs_find_override_first:
 * @self: an #LfVfs
 * @candidates: (array zero-terminated=1): '/'-separated paths, the
 *   preferred name first
 * @out_owner: (out) (optional) (transfer none): owner of the overlay or
 *   pack that matched
 * @out_index: (out) (optional): the index in @candidates that matched,
 *   -1 when none did
 *
 * As lf_vfs_find_override() for several names of one asset: the layers
 * are searched from the top, and inside each the candidates in order,
 * so a higher pack or mod wins whichever of the names it uses.
 *
 * Returns: (transfer full) (nullable): the full path, or %NULL
 */
gchar *
lf_vfs_find_override_first(
	LfVfs               *self,
	const gchar * const *candidates,
	const gchar        **out_owner,
	gint                *out_index
);

/**
 * lf_vfs_has_override_first:
 * @self: an #LfVfs
 * @candidates: (array zero-terminated=1): '/'-separated paths, the
 *   preferred name first
 * @out_owner: (out) (optional) (transfer none): owner of the overlay or
 *   pack that matched
 * @out_index: (out) (optional): the index in @candidates that matched,
 *   -1 when none did
 *
 * As lf_vfs_find_override_first(), but only whether one of the names
 * exists.  A bundle is asked with lf_vfs_source_contains(), so this
 * does not decode pixels or write a cache file.
 *
 * Returns: %TRUE when a layer has one of @candidates
 */
gboolean
lf_vfs_has_override_first(
	LfVfs               *self,
	const gchar * const *candidates,
	const gchar        **out_owner,
	gint                *out_index
);

/**
 * lf_vfs_override_image_size:
 * @self: an #LfVfs
 * @candidates: (array zero-terminated=1): '/'-separated paths, the
 *   preferred name first
 * @width: (out): the texture width
 * @height: (out): the texture height
 *
 * The header size of the winning override when the layer that has it
 * knows the size without reading pixels (a .dfmod texture).  A loose
 * file wins the same way as lf_vfs_find_override_first() and then this
 * returns %FALSE: its size is the image's, read by the caller.
 *
 * Returns: %TRUE when @width and @height were set
 */
gboolean
lf_vfs_override_image_size(
	LfVfs               *self,
	const gchar * const *candidates,
	guint               *width,
	guint               *height
);

/**
 * lf_vfs_open_override:
 * @self: an #LfVfs
 * @candidates: (array zero-terminated=1): '/'-separated paths, the
 *   preferred name first
 * @out_rgba: (out) (transfer full) (nullable): RGBA8 pixels, top row
 *   first, when a source decodes the winner
 * @out_width: (out): width of @out_rgba, otherwise 0
 * @out_height: (out): height of @out_rgba, otherwise 0
 * @out_path: (out) (transfer full) (nullable): the loose file, when the
 *   winner is a file on disk
 * @out_owner: (out) (optional) (transfer none): owner of the winner
 *
 * The winning override, without writing a cache file.  A source decodes
 * straight to @out_rgba.  A directory or pack yields @out_path.  Exactly
 * one of the two is set when this returns %TRUE.  A source that has the
 * name but cannot decode it is skipped (it warns once) and the next
 * layer is tried, so a broken bundle neither hides a lower pack nor is
 * exported to a PNG.
 *
 * Returns: %TRUE when an override was found
 */
gboolean
lf_vfs_open_override(
	LfVfs               *self,
	const gchar * const *candidates,
	GBytes             **out_rgba,
	guint               *out_width,
	guint               *out_height,
	gchar              **out_path,
	const gchar        **out_owner
);

/**
 * lf_vfs_load_blocks:
 * @self: an #LfVfs
 * @candidates: (array zero-terminated=1): '/'-separated paths, the
 *   preferred name first
 * @out_format: (out): #LF_VFS_BLOCKS_DXT1, #LF_VFS_BLOCKS_DXT5 or
 *   #LF_VFS_BLOCKS_BC7
 * @out_width: (out): the texture width
 * @out_height: (out): the texture height
 *
 * The winning source's compressed top mip (lf_vfs_source_load_blocks()).
 * The winner is chosen the same way as lf_vfs_override_image_size(): a
 * loose file wins and this returns %NULL, so a lower bundle's blocks
 * are not used in its place.
 *
 * Returns: (transfer full) (nullable): the blocks, or %NULL when the
 *   winner is not a compressed texture
 */
GBytes *
lf_vfs_load_blocks(
	LfVfs               *self,
	const gchar * const *candidates,
	gint                *out_format,
	guint               *out_width,
	guint               *out_height
);

/**
 * lf_vfs_find_override_all:
 * @self: an #LfVfs
 * @relative: a '/'-separated path
 * @out_owners: (out) (optional) (transfer container) (element-type utf8):
 *   the owner of each match, in the same order
 *
 * M19 (U19.4): every mod overlay that holds @relative, bottom (the
 * first mod loaded) first, for data that stacks rather than replaces
 * (each mod's table overlaid on the one below).  Replacement packs are
 * not searched: they carry art, not tables.
 *
 * Returns: (transfer container) (element-type filename): the full
 *   paths, empty when no mod has the file
 */
GPtrArray *
lf_vfs_find_override_all(
	LfVfs        *self,
	const gchar  *relative,
	GPtrArray   **out_owners
);

G_END_DECLS

#endif /* LF_VFS_H */

/*
 * lf-mw-vfs.h - Morrowind data: archives, loose files and textures
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_VFS_H
#define LF_MW_VFS_H

#include <gio/gio.h>
#include <libregnum.h>
#include "lf-types.h"
#include "mw/lf-mw-install.h"
#include "mw/lf-mw-bsa.h"
#include "mw/lf-mw-nif.h"
#include "vfs/lf-vfs.h"

G_BEGIN_DECLS

#define LF_TYPE_MW_VFS (lf_mw_vfs_get_type())

G_DECLARE_FINAL_TYPE(LfMwVfs, lf_mw_vfs, LF, MW_VFS, GObject)

/**
 * LfMwVfs:
 *
 * The Morrowind data a player owns, as one tree of paths such as
 * "meshes/r/xguar.nif" or "textures/tx_wood.dds": loose directories
 * (the install's Data Files, mod folders) above BSA archives, the way
 * the game resolves them.  Within each layer the most recently added
 * wins.  Lookups ignore case and accept '/' or '\'.
 *
 * It is the optional overlay layer for Morrowind data: an #LfVfs can
 * carry one (lf_mw_vfs_attach()) so the asset layer finds it next to
 * ARENA2, and nothing requires it.
 */

/**
 * lf_mw_vfs_new:
 *
 * Returns: (transfer full): an empty tree
 */
LfMwVfs *
lf_mw_vfs_new(void);

/**
 * lf_mw_vfs_new_for_install:
 * @install: a valid #LfMwInstall
 * @error: return location for a #GError
 *
 * Adds the install's archives in load order and its Data Files
 * directory as the loose layer.
 *
 * Returns: (transfer full) (nullable): the tree, or %NULL when an
 *   archive does not open
 */
LfMwVfs *
lf_mw_vfs_new_for_install(
	LfMwInstall  *install,
	GError      **error
);

/**
 * lf_mw_vfs_add_archive:
 * @self: an #LfMwVfs
 * @path: a TES3 .bsa
 * @error: return location for a #GError
 *
 * Returns: %TRUE when the archive was opened and added on top of the
 *   other archives
 */
gboolean
lf_mw_vfs_add_archive(
	LfMwVfs      *self,
	const gchar  *path,
	GError      **error
);

/**
 * lf_mw_vfs_add_bsa:
 * @self: an #LfMwVfs
 * @bsa: an opened archive
 *
 * Adds @bsa on top of the other archives.
 */
void
lf_mw_vfs_add_bsa(
	LfMwVfs *self,
	LfMwBsa *bsa
);

/**
 * lf_mw_vfs_add_directory:
 * @self: an #LfMwVfs
 * @directory: a directory laid out like Data Files
 *
 * Adds @directory on top of the other loose directories (all loose
 * directories win over every archive).  A missing directory never
 * matches.
 */
void
lf_mw_vfs_add_directory(
	LfMwVfs     *self,
	const gchar *directory
);

/**
 * lf_mw_vfs_get_archive_count:
 * @self: an #LfMwVfs
 *
 * Returns: the number of archives
 */
guint
lf_mw_vfs_get_archive_count(LfMwVfs *self);

/**
 * lf_mw_vfs_get_archive:
 * @self: an #LfMwVfs
 * @index: 0 for the first archive added
 *
 * Returns: (transfer none) (nullable): the archive
 */
LfMwBsa *
lf_mw_vfs_get_archive(
	LfMwVfs *self,
	guint    index
);

/**
 * lf_mw_vfs_exists:
 * @self: an #LfMwVfs
 * @path: a data path
 *
 * Returns: %TRUE when a loose file or an archive entry has @path
 */
gboolean
lf_mw_vfs_exists(
	LfMwVfs     *self,
	const gchar *path
);

/**
 * lf_mw_vfs_open:
 * @self: an #LfMwVfs
 * @path: a data path
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the file's bytes (mapped loose
 *   files, archive slices), or %NULL with %LF_ERROR_NOT_FOUND
 */
GBytes *
lf_mw_vfs_open(
	LfMwVfs      *self,
	const gchar  *path,
	GError      **error
);

/**
 * lf_mw_vfs_describe:
 * @self: an #LfMwVfs
 * @path: a data path
 *
 * Returns: (transfer full) (nullable): where @path resolves ("loose
 *   /full/path" or "Morrowind.bsa"), or %NULL
 */
gchar *
lf_mw_vfs_describe(
	LfMwVfs     *self,
	const gchar *path
);

/**
 * lf_mw_vfs_list:
 * @self: an #LfMwVfs
 * @prefix: (nullable): only paths starting with this, e.g. "meshes/"
 * @suffix: (nullable): only paths ending with this, e.g. ".nif"
 *
 * Every archive entry and every loose file of the data directories
 * matching (gaps G8), each path once, sorted.  Paths are normalised
 * (lower case, forward slashes).
 *
 * Returns: (transfer full): the paths
 */
GStrv
lf_mw_vfs_list(
	LfMwVfs     *self,
	const gchar *prefix,
	const gchar *suffix
);

/**
 * lf_mw_vfs_load_nif:
 * @self: an #LfMwVfs
 * @path: a mesh path; "meshes/" is prepended when missing
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the parsed NIF or KF, or %NULL
 */
LfMwNif *
lf_mw_vfs_load_nif(
	LfMwVfs      *self,
	const gchar  *path,
	GError      **error
);

/**
 * lf_mw_texture_resolve:
 * @self: an #LfMwVfs
 * @name: a texture name as a NIF or record stores it ("tx_wood.tga",
 *   "textures\\tx_wood.tga")
 *
 * The game's texture lookup: "textures/" is prepended when missing and
 * a .dds of the same name wins over the stored extension, which is
 * tried next.
 *
 * Returns: (transfer full) (nullable): the data path found, or %NULL
 */
gchar *
lf_mw_texture_resolve(
	LfMwVfs     *self,
	const gchar *name
);

/**
 * lf_mw_texture_load_image:
 * @self: an #LfMwVfs
 * @name: a texture name (see lf_mw_texture_resolve())
 * @error: return location for a #GError
 *
 * Decodes the texture on the CPU: DDS through #LrgDdsImage (level 0),
 * TGA and BMP through graylib.
 *
 * Returns: (transfer full) (nullable): an RGBA image, or %NULL with
 *   %LF_ERROR_NOT_FOUND or %LF_ERROR_INVALID_DATA
 */
GrlImage *
lf_mw_texture_load_image(
	LfMwVfs      *self,
	const gchar  *name,
	GError      **error
);

/**
 * lf_mw_vfs_attach:
 * @self: (nullable): an #LfMwVfs, or %NULL to detach
 * @vfs: the game's #LfVfs
 *
 * Makes @self the Morrowind layer of @vfs (it takes a reference), so
 * code holding only the game VFS reaches the player's Morrowind data
 * with lf_mw_vfs_get_attached().
 */
void
lf_mw_vfs_attach(
	LfMwVfs *self,
	LfVfs   *vfs
);

/**
 * lf_mw_vfs_get_attached:
 * @vfs: the game's #LfVfs
 *
 * Returns: (transfer none) (nullable): the Morrowind layer of @vfs, or
 *   %NULL when the player has none
 */
LfMwVfs *
lf_mw_vfs_get_attached(LfVfs *vfs);

G_END_DECLS

#endif /* LF_MW_VFS_H */

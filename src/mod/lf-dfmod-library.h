/*
 * lf-dfmod-library.h - discovering and mounting the player's .dfmod bundles
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DFMOD_LIBRARY_H
#define LF_DFMOD_LIBRARY_H

#include <gio/gio.h>
#include "lf-types.h"
#include "config/lf-config.h"
#include "vfs/lf-vfs.h"
#include "mod/lf-dfmod.h"

G_BEGIN_DECLS

/**
 * LF_DFMOD_OWNER_PREFIX:
 *
 * The overlay owner tag of a mounted bundle is this prefix and the
 * bundle's name ("dfmod:mymod").
 */
#define LF_DFMOD_OWNER_PREFIX "dfmod:"

#define LF_TYPE_DFMOD_LIBRARY (lf_dfmod_library_get_type())

G_DECLARE_FINAL_TYPE(LfDfmodLibrary, lf_dfmod_library, LF, DFMOD_LIBRARY, GObject)

/**
 * LfDfmodLibrary:
 *
 * The player's Daggerfall Unity mod bundles: the directories to search
 * (dfmod.mods-dir, the StreamingAssets/Mods of dfmod.dfu-path or of an
 * autodetected Daggerfall Unity install), the bundles found there in
 * load order (directory order, then file name; a later bundle wins over
 * an earlier one), the ones that failed to open, and mounting them all
 * on an #LfVfs below the librefall mods.  See docs/mods/dfmod.org.
 */

/**
 * lf_dfmod_library_new:
 *
 * Returns: (transfer full): an empty library
 */
LfDfmodLibrary *
lf_dfmod_library_new(void);

/**
 * lf_dfmod_library_add_directory:
 * @self: an #LfDfmodLibrary
 * @directory: a directory holding .dfmod files
 * @required: whether a missing directory is an error (an explicitly
 *   configured one) rather than silently empty
 *
 * Appends a directory to the search list (duplicates are ignored).
 */
void
lf_dfmod_library_add_directory(
	LfDfmodLibrary *self,
	const gchar    *directory,
	gboolean        required
);

/**
 * lf_dfmod_library_get_directories:
 * @self: an #LfDfmodLibrary
 *
 * Returns: (transfer full): the search directories in order
 */
gchar **
lf_dfmod_library_get_directories(LfDfmodLibrary *self);

/**
 * lf_dfmod_library_set_disabled:
 * @self: an #LfDfmodLibrary
 * @names: (nullable) (array zero-terminated=1): bundle names (file names
 *   without ".dfmod", any case) never to load
 */
void
lf_dfmod_library_set_disabled(
	LfDfmodLibrary      *self,
	const gchar * const *names
);

/**
 * lf_dfmod_library_configure:
 * @self: an #LfDfmodLibrary
 * @config: the configuration
 * @error: return location for a #GError
 *
 * Adds the directories the dfmod.* options name: dfmod.mods-dir, then
 * the StreamingAssets/Mods of dfmod.dfu-path (or, with
 * dfmod.autodetect, of the first Daggerfall Unity install found), and
 * takes dfmod.disabled; then every directory of an installed asset pack
 * that holds a .dfmod (assets.dir, lf_asset_store_find_dirs_with_suffix(),
 * not required).  The packs come last, so a bundle of the same name in a
 * configured directory is the copy used.  A dfmod.dfu-path that is not a Daggerfall Unity
 * install fails with %LF_ERROR_CONFIG (an explicit broken path is never
 * silently ignored); the library is still configured with the rest.
 *
 * Returns: %TRUE when every configured path is usable
 */
gboolean
lf_dfmod_library_configure(
	LfDfmodLibrary  *self,
	LfConfig        *config,
	GError         **error
);

/**
 * lf_dfmod_library_find_dfu_mods_dir:
 * @install: a Daggerfall Unity install directory (its root, its
 *   DaggerfallUnity_Data, StreamingAssets or Mods directory)
 *
 * Returns: (transfer full) (nullable): the install's StreamingAssets/Mods
 *   directory, or %NULL when @install is not a Daggerfall Unity install
 */
gchar *
lf_dfmod_library_find_dfu_mods_dir(const gchar *install);

/**
 * lf_dfmod_library_autodetect:
 * @home: (nullable): the home directory to search, %NULL for the user's
 *
 * Looks for a Daggerfall Unity install under @home (~/DaggerfallUnity,
 * ~/Games/DaggerfallUnity, ~/Games/Daggerfall Unity,
 * ~/.local/share/DaggerfallUnity, ~/Applications/DaggerfallUnity).
 *
 * Returns: (transfer full) (nullable): the first install's Mods
 *   directory, or %NULL
 */
gchar *
lf_dfmod_library_autodetect(const gchar *home);

/**
 * lf_dfmod_library_discover:
 * @self: an #LfDfmodLibrary
 * @error: return location for a #GError
 *
 * Opens every .dfmod file of the search directories (replacing what an
 * earlier call found).  Bundles that fail to open, and required
 * directories that are missing, are recorded in the failures; the
 * others load.
 *
 * Returns: %TRUE when nothing failed; otherwise %FALSE with @error set
 *   to the first failure
 */
gboolean
lf_dfmod_library_discover(
	LfDfmodLibrary  *self,
	GError         **error
);

/**
 * lf_dfmod_library_get_mods:
 * @self: an #LfDfmodLibrary
 *
 * Returns: (transfer none) (element-type LfDfmod): the opened bundles in
 *   load order
 */
GPtrArray *
lf_dfmod_library_get_mods(LfDfmodLibrary *self);

/**
 * lf_dfmod_library_get_failures:
 * @self: an #LfDfmodLibrary
 *
 * Returns: (transfer none) (element-type GError): why bundles or
 *   directories failed, from the last discovery
 */
GPtrArray *
lf_dfmod_library_get_failures(LfDfmodLibrary *self);

/**
 * lf_dfmod_library_get_skipped:
 * @self: an #LfDfmodLibrary
 *
 * Returns: (transfer none) (array zero-terminated=1): the names of the
 *   bundles found but disabled (dfmod.disabled), from the last discovery
 */
const gchar * const *
lf_dfmod_library_get_skipped(LfDfmodLibrary *self);

/**
 * lf_dfmod_library_mount:
 * @self: an #LfDfmodLibrary
 * @vfs: the game's VFS
 *
 * Adds every opened bundle to @vfs as an overlay source (owner
 * "dfmod:NAME"), in load order, so the last bundle wins.  Mount before
 * the librefall mods' overlays so those still win over bundles; the
 * replacement packs (lf_vfs_add_pack()) win over both, as loose files do
 * in Daggerfall Unity.  Unless `mods.world-data` is off
 * (lf_dfmod_library_configure()), each bundle's `WorldData/` text assets
 * are added to the VFS's world-data layer (lf_world_data_get_for_vfs())
 * at %LF_WORLD_DATA_PRIORITY_DFMOD plus its place in the load order,
 * under the same owner; lf_dfmod_library_unmount() removes them again.
 *
 * Returns: the number of bundles mounted
 */
guint
lf_dfmod_library_mount(
	LfDfmodLibrary *self,
	LfVfs          *vfs
);

/**
 * lf_dfmod_library_unmount:
 * @self: an #LfDfmodLibrary
 * @vfs: the VFS passed to lf_dfmod_library_mount()
 *
 * Returns: the number of overlays removed
 */
guint
lf_dfmod_library_unmount(
	LfDfmodLibrary *self,
	LfVfs          *vfs
);

G_END_DECLS

#endif /* LF_DFMOD_LIBRARY_H */

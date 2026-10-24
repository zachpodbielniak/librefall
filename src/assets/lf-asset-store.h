/*
 * lf-asset-store.h - the downloaded asset packs on disk (assets.dir)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One directory per installed pack, <assets.dir>/<pack id>/, holding the
 * extracted archive and a librefall-asset.yaml manifest.  The store
 * extracts archives (libarchive, optional) and answers the loaders'
 * questions; it never touches the network (lf-nexus-client.h does).
 * See docs/assets/fetching.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ASSET_STORE_H
#define LF_ASSET_STORE_H

#include <glib-object.h>
#include "lf-types.h"
#include "assets/lf-asset-catalog.h"

G_BEGIN_DECLS

/**
 * LF_ASSET_MANIFEST_NAME:
 *
 * The manifest file inside an installed pack's directory.
 */
#define LF_ASSET_MANIFEST_NAME "librefall-asset.yaml"

/**
 * LF_ASSET_STORE_MAX_BYTES:
 *
 * The default cap on one archive, download and extracted (64 GiB).
 * DREAM's Linux archive is larger than 4 GiB.
 */
#define LF_ASSET_STORE_MAX_BYTES (G_GUINT64_CONSTANT(64) * 1024 * 1024 * 1024)

/**
 * LF_ASSET_STORE_MAX_ENTRIES:
 *
 * The default cap on the entries one archive may hold.
 */
#define LF_ASSET_STORE_MAX_ENTRIES (200000)

/**
 * LF_ASSET_STORE_SEARCH_DEPTH:
 *
 * How many directory levels below a pack's directory the loaders search
 * (the pack directory itself is level 0).
 */
#define LF_ASSET_STORE_SEARCH_DEPTH (4)

#define LF_TYPE_ASSET_MANIFEST (lf_asset_manifest_get_type())

typedef struct _LfAssetManifest LfAssetManifest;

/**
 * LfAssetManifest:
 * @id: the pack id (its directory name)
 * @nexus_mod: the Nexus Mods page it came from
 * @file_id: the Nexus file id, 0 when installed from a local archive
 *   whose file id is unknown
 * @file_name: (nullable): the archive's file name
 * @version: (nullable): the file's version
 * @installed: when it was installed, seconds since the Unix epoch
 * @path: the pack's directory
 *
 * What librefall-asset.yaml records about an installed pack.  A
 * reference-counted boxed type; treat the fields as read-only.
 */
struct _LfAssetManifest {
	gchar  *id;
	guint   nexus_mod;
	guint   file_id;
	gchar  *file_name;
	gchar  *version;
	gint64  installed;
	gchar  *path;

	/*< private >*/
	gint    ref_count;
};

GType
lf_asset_manifest_get_type(void) G_GNUC_CONST;

/**
 * lf_asset_manifest_ref:
 * @self: an #LfAssetManifest
 *
 * Returns: (transfer full): @self with an added reference
 */
LfAssetManifest *
lf_asset_manifest_ref(LfAssetManifest *self);

/**
 * lf_asset_manifest_unref:
 * @self: an #LfAssetManifest
 *
 * Drops a reference; frees @self when it was the last.
 */
void
lf_asset_manifest_unref(LfAssetManifest *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfAssetManifest, lf_asset_manifest_unref)

#define LF_TYPE_ASSET_STORE (lf_asset_store_get_type())

G_DECLARE_FINAL_TYPE(LfAssetStore, lf_asset_store, LF, ASSET_STORE, GObject)

/**
 * LfAssetStore:
 *
 * The packs installed under one assets directory.  A pack counts as
 * installed when <dir>/<id>/librefall-asset.yaml reads; staging and
 * download directories (names starting with a dot) never count.
 */

/**
 * lf_asset_store_default_dir:
 * @config: (nullable): the configuration, or %NULL for the default
 *
 * Returns: (transfer full): assets.dir with a leading ~/ expanded, or
 *   $XDG_DATA_HOME/librefall/assets when it is unset or empty
 */
gchar *
lf_asset_store_default_dir(LfConfig *config);

/**
 * lf_asset_store_new:
 * @dir: the assets directory (need not exist yet)
 *
 * Returns: (transfer full): a store for @dir
 */
LfAssetStore *
lf_asset_store_new(const gchar *dir);

/**
 * lf_asset_store_new_for_config:
 * @config: the configuration
 *
 * Returns: (transfer full): a store for lf_asset_store_default_dir()
 */
LfAssetStore *
lf_asset_store_new_for_config(LfConfig *config);

/**
 * lf_asset_store_get_dir:
 * @self: an #LfAssetStore
 *
 * Returns: (transfer none): the assets directory
 */
const gchar *
lf_asset_store_get_dir(LfAssetStore *self);

/**
 * lf_asset_store_can_extract:
 *
 * Returns: %TRUE when librefall was built with libarchive, so archives
 *   can be installed
 */
gboolean
lf_asset_store_can_extract(void);

/**
 * lf_asset_store_set_limits:
 * @self: an #LfAssetStore
 * @max_bytes: the most bytes one archive may extract to, 0 for
 *   %LF_ASSET_STORE_MAX_BYTES
 * @max_entries: the most entries one archive may hold, 0 for
 *   %LF_ASSET_STORE_MAX_ENTRIES
 */
void
lf_asset_store_set_limits(
	LfAssetStore *self,
	guint64       max_bytes,
	guint         max_entries
);

/**
 * lf_asset_store_get_manifest:
 * @self: an #LfAssetStore
 * @id: a pack id
 *
 * Returns: (transfer full) (nullable): the installed pack's manifest, or
 *   %NULL when it is not installed (or @id is not a valid pack id)
 */
LfAssetManifest *
lf_asset_store_get_manifest(
	LfAssetStore *self,
	const gchar  *id
);

/**
 * lf_asset_store_list_installed:
 * @self: an #LfAssetStore
 * @catalog: (nullable): orders the result by its load order
 *
 * Returns: (transfer full) (element-type LfAssetManifest): the installed
 *   packs: those @catalog lists in its order, then any others by id
 */
GPtrArray *
lf_asset_store_list_installed(
	LfAssetStore   *self,
	LfAssetCatalog *catalog
);

/**
 * lf_asset_store_install_archive:
 * @self: an #LfAssetStore
 * @id: the pack id to install as
 * @archive: a .7z, .zip, .rar (or tar) archive
 * @nexus_mod: the Nexus page it came from (0: unknown)
 * @file_id: the Nexus file id (0: unknown)
 * @file_name: (nullable): the archive's name on Nexus (default: the
 *   base name of @archive)
 * @version: (nullable): the file's version
 * @error: return location for a #GError
 *
 * Extracts @archive into <dir>/.staging-<id>-XXXXXX, writes the
 * manifest there, then renames it to <dir>/<id>, swapping it with an
 * older install atomically.  An entry with an absolute path or a ".."
 * component, a symbolic link whose target is absolute or holds "..",
 * a hard link to anything but an extracted file, a device, FIFO or
 * socket, more than the entry cap or more bytes than the size cap fails
 * the whole install; the staging directory is removed and an older
 * install stays untouched.  Writing never follows a symbolic link.
 *
 * Returns: (transfer full) (nullable): the new manifest, or %NULL with
 *   @error (%LF_ERROR_UNSUPPORTED without libarchive, naming the Fedora
 *   package libarchive-devel; %LF_ERROR_INVALID_DATA for a refused
 *   entry or an unreadable archive; %LF_ERROR_IO for the disk)
 */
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
);

/**
 * lf_asset_store_find_dirs_with_suffix:
 * @self: an #LfAssetStore
 * @id: an installed pack id
 * @suffix: a file name suffix, any case (".dfmod")
 *
 * Searches the pack's directory down to %LF_ASSET_STORE_SEARCH_DEPTH
 * levels, in name order, without following symbolic links.
 *
 * Returns: (transfer full) (array zero-terminated=1): the directories
 *   holding at least one regular file ending in @suffix (empty when the
 *   pack is not installed)
 */
gchar **
lf_asset_store_find_dirs_with_suffix(
	LfAssetStore *self,
	const gchar  *id,
	const gchar  *suffix
);

/**
 * lf_asset_store_find_dirs_named:
 * @self: an #LfAssetStore
 * @id: an installed pack id
 * @name: a directory name, any case ("WorldData")
 *
 * Returns: (transfer full) (array zero-terminated=1): the directories of
 *   that name in the pack (searched as by
 *   lf_asset_store_find_dirs_with_suffix())
 */
gchar **
lf_asset_store_find_dirs_named(
	LfAssetStore *self,
	const gchar  *id,
	const gchar  *name
);

/**
 * lf_asset_store_find_file:
 * @self: an #LfAssetStore
 * @id: an installed pack id
 * @name: a file name, any case
 *
 * Returns: (transfer full) (nullable): the first regular file of that
 *   name in the pack (searched as by
 *   lf_asset_store_find_dirs_with_suffix()), or %NULL
 */
gchar *
lf_asset_store_find_file(
	LfAssetStore *self,
	const gchar  *id,
	const gchar  *name
);

G_END_DECLS

#endif /* LF_ASSET_STORE_H */

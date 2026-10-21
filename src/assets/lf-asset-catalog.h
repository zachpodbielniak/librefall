/*
 * lf-asset-catalog.h - the asset packs librefall can download for the player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The catalogue is data/tables/asset-packs.yaml: one row per pack, its
 * Nexus Mods page, the file to pick there, the packs it requires and
 * the option that turns it on.  See docs/assets/fetching.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ASSET_CATALOG_H
#define LF_ASSET_CATALOG_H

#include <glib-object.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_ASSET_CATALOG_TABLE:
 *
 * The embedded table the built-in catalogue is read from
 * (data/tables/asset-packs.yaml).
 */
#define LF_ASSET_CATALOG_TABLE "asset-packs"

#define LF_TYPE_ASSET_PACK (lf_asset_pack_get_type())

G_DECLARE_FINAL_TYPE(LfAssetPack, lf_asset_pack, LF, ASSET_PACK, GObject)

/**
 * LfAssetPack:
 *
 * One downloadable pack of the catalogue: its id (the directory name
 * under assets.dir), its published name, its Nexus Mods page number,
 * how its file is chosen among the page's files, the packs it is built
 * on and the option that turns it on.  Immutable once loaded.
 */

/**
 * lf_asset_pack_get_id:
 * @self: an #LfAssetPack
 *
 * Returns: (transfer none): the pack id, e.g. "world-of-daggerfall"
 */
const gchar *
lf_asset_pack_get_id(LfAssetPack *self);

/**
 * lf_asset_pack_get_name:
 * @self: an #LfAssetPack
 *
 * Returns: (transfer none): the pack's published name
 */
const gchar *
lf_asset_pack_get_name(LfAssetPack *self);

/**
 * lf_asset_pack_get_nexus_mod:
 * @self: an #LfAssetPack
 *
 * Returns: the mod number of the pack's Nexus Mods page
 */
guint
lf_asset_pack_get_nexus_mod(LfAssetPack *self);

/**
 * lf_asset_pack_get_requires:
 * @self: an #LfAssetPack
 *
 * Returns: (transfer none) (array zero-terminated=1): the ids of the
 *   packs this one is built on
 */
const gchar * const *
lf_asset_pack_get_requires(LfAssetPack *self);

/**
 * lf_asset_pack_get_option:
 * @self: an #LfAssetPack
 *
 * Returns: (transfer none) (nullable): the option that turns the pack on
 *   ("world-pack.windmills"), or %NULL for a dependency or a pack that
 *   loads whenever it is installed
 */
const gchar *
lf_asset_pack_get_option(LfAssetPack *self);

/**
 * lf_asset_pack_matches_file:
 * @self: an #LfAssetPack
 * @file_name: the display name of a file on the pack's Nexus page
 *
 * Whether @file_name is the pack's file: the names are compared with
 * everything but letters and digits dropped and case folded, by the
 * row's `match` (exact, prefix or contains), and a name holding one of
 * the row's `exclude` words (folded the same way) never matches.  The
 * file category is checked by the caller.
 *
 * Returns: %TRUE when @file_name is a candidate
 */
gboolean
lf_asset_pack_matches_file(
	LfAssetPack *self,
	const gchar *file_name
);

/**
 * lf_asset_pack_files_url:
 * @self: an #LfAssetPack
 * @file_id: a Nexus file id, or 0 for the files tab alone
 *
 * Returns: (transfer full): the pack's Nexus Mods files page,
 *   `https://www.nexusmods.com/daggerfallunity/mods/MOD?tab=files&file_id=FILE`
 */
gchar *
lf_asset_pack_files_url(
	LfAssetPack *self,
	guint        file_id
);

#define LF_TYPE_ASSET_CATALOG (lf_asset_catalog_get_type())

G_DECLARE_FINAL_TYPE(LfAssetCatalog, lf_asset_catalog, LF, ASSET_CATALOG, GObject)

/**
 * LfAssetCatalog:
 *
 * Every pack librefall can download, in load order: a pack always comes
 * after the packs it requires.  Loaded and validated whole (unique ids,
 * known requirements listed earlier, one pack per Nexus page).
 */

/**
 * lf_asset_catalog_new_from_tables:
 * @tables: game tables holding %LF_ASSET_CATALOG_TABLE
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the catalogue, or %NULL with
 *   @error (%LF_ERROR_NOT_FOUND without the table,
 *   %LF_ERROR_INVALID_DATA for a malformed row)
 */
LfAssetCatalog *
lf_asset_catalog_new_from_tables(
	LfTables  *tables,
	GError   **error
);

/**
 * lf_asset_catalog_get_default:
 *
 * The built-in catalogue, read once from the embedded tables
 * (lf_tables_get_default()).
 *
 * Returns: (transfer none) (nullable): the catalogue, or %NULL when the
 *   embedded table is broken (logged once)
 */
LfAssetCatalog *
lf_asset_catalog_get_default(void);

/**
 * lf_asset_catalog_get_game_domain:
 * @self: an #LfAssetCatalog
 *
 * Returns: (transfer none): the Nexus Mods game domain, "daggerfallunity"
 */
const gchar *
lf_asset_catalog_get_game_domain(LfAssetCatalog *self);

/**
 * lf_asset_catalog_get_packs:
 * @self: an #LfAssetCatalog
 *
 * Returns: (transfer none) (element-type LfAssetPack): every pack in
 *   load order
 */
GPtrArray *
lf_asset_catalog_get_packs(LfAssetCatalog *self);

/**
 * lf_asset_catalog_lookup:
 * @self: an #LfAssetCatalog
 * @id: a pack id
 *
 * Returns: (transfer none) (nullable): the pack, or %NULL
 */
LfAssetPack *
lf_asset_catalog_lookup(
	LfAssetCatalog *self,
	const gchar    *id
);

/**
 * lf_asset_catalog_lookup_mod:
 * @self: an #LfAssetCatalog
 * @nexus_mod: a Nexus Mods mod number
 *
 * Returns: (transfer none) (nullable): the pack on that page, or %NULL
 */
LfAssetPack *
lf_asset_catalog_lookup_mod(
	LfAssetCatalog *self,
	guint           nexus_mod
);

/**
 * lf_asset_catalog_resolve:
 * @self: an #LfAssetCatalog
 * @list: "all", or pack ids separated by commas (spaces around them
 *   are ignored)
 * @error: return location for a #GError
 *
 * The packs named and every pack they require, each once, in load
 * order (requirements first).
 *
 * Returns: (transfer full) (element-type LfAssetPack) (nullable): the
 *   packs, or %NULL with %LF_ERROR_NOT_FOUND naming an unknown id
 *   (%LF_ERROR_CONFIG for an empty list)
 */
GPtrArray *
lf_asset_catalog_resolve(
	LfAssetCatalog  *self,
	const gchar     *list,
	GError         **error
);

/**
 * lf_asset_catalog_infer_file:
 * @self: an #LfAssetCatalog
 * @file_name: an archive's file name, with or without directories
 * @version: (out) (optional) (transfer full) (nullable): the version
 *   the name carries ("1.2.0"), or %NULL
 *
 * Nexus Mods names a downloaded archive
 * `<name>-<mod>-<version parts>-<timestamp>.<7z|zip|rar>`; the first
 * dash-separated number that is a catalogue page names the pack.
 *
 * Returns: (transfer none) (nullable): the pack, or %NULL when the name
 *   does not follow that pattern or names no catalogue page
 */
LfAssetPack *
lf_asset_catalog_infer_file(
	LfAssetCatalog  *self,
	const gchar     *file_name,
	gchar          **version
);

G_END_DECLS

#endif /* LF_ASSET_CATALOG_H */

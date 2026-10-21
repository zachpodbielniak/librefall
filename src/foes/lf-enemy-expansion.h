/*
 * lf-enemy-expansion.h - table changes for classic monsters, and new ids
 * when the player has the sprites
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.3). foes.expansion. The numbers are librefall's, in
 * data/tables/enemy-expansion.yaml. No sprite is committed. See
 * docs/entity/enemy-expansion.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ENEMY_EXPANSION_H
#define LF_ENEMY_EXPANSION_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_ENEMY_EXPANSION_TABLE:
 *
 * The embedded table of health and armor changes, and of new enemy ids.
 */
#define LF_ENEMY_EXPANSION_TABLE "enemy-expansion"

/**
 * LF_ENEMY_EXPANSION_ASSET_PACK:
 *
 * The asset pack (data/tables/asset-packs.yaml) searched for the sprite
 * files when foes.expansion-path is empty.
 */
#define LF_ENEMY_EXPANSION_ASSET_PACK "enemy-expansion"

/**
 * lf_enemy_expansion_prepare:
 * @config: the configuration
 * @vfs: (nullable): the virtual file system, for a mounted bundle when
 *   the path is empty
 * @tables: the game tables
 * @catalog: (inout): the session's catalog; created when the option is
 *   on and this is %NULL
 * @error: return location for a #GError
 *
 * The option off returns without reading the path, so a stale broken
 * path does not change a classic run. On, table changes to original
 * monsters always apply. A new id is added only when its sprite file is
 * in @foes.expansion-path, or, when that path is empty, anywhere in the
 * installed %LF_ENEMY_EXPANSION_ASSET_PACK asset pack (assets.dir) or on
 * a mounted bundle. An explicitly set path that is missing or not a
 * directory is an error. On, with no sprite anywhere, one warning is
 * logged and the new ids are left out.
 *
 * Returns: %TRUE, or %FALSE with @error
 */
gboolean
lf_enemy_expansion_prepare(
	LfConfig        *config,
	LfVfs           *vfs,
	LfTables        *tables,
	LfEnemyCatalog **catalog,
	GError         **error
);

/**
 * lf_enemy_expansion_newcomer_id:
 * @tables: the game tables
 *
 * Returns: the first new enemy id in the expansion table, or -1
 */
gint
lf_enemy_expansion_newcomer_id(LfTables *tables);

/**
 * lf_enemy_expansion_newcomer_sprite:
 * @tables: the game tables
 *
 * The file name the first new id needs before it is added. The file is
 * a presence gate; the enemy is drawn with the classic sprite it was
 * copied from.
 *
 * Returns: (transfer full) (nullable): the file name, or %NULL
 */
gchar *
lf_enemy_expansion_newcomer_sprite(LfTables *tables);

G_END_DECLS

#endif /* LF_ENEMY_EXPANSION_H */

/*
 * lf-enemy-expansion.h - an enemy pack's new enemies, sprites and
 * encounter tables, read from the player's own install
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.3). foes.expansion. The enemies are the player's pack's,
 * read at run time; nothing of it is committed. See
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
 * The embedded table naming the pack's definition files and the frame
 * sequences they leave out (data/tables/enemy-expansion.yaml).
 */
#define LF_ENEMY_EXPANSION_TABLE "enemy-expansion"

/**
 * LF_ENEMY_EXPANSION_ASSET_PACK:
 *
 * The asset pack (data/tables/asset-packs.yaml) read when
 * foes.expansion-path is empty.
 */
#define LF_ENEMY_EXPANSION_ASSET_PACK "enemy-expansion"

/**
 * lf_enemy_expansion_prepare:
 * @config: the configuration
 * @vfs: (nullable): the virtual file system the game draws from; %NULL
 *   reads the pack through a private one (its sprites then do not draw)
 * @tables: the game tables
 * @catalog: (inout): the session's catalog; created when the option is
 *   on and this is %NULL
 * @error: return location for a #GError
 *
 * The option off returns without reading the path, so a stale broken
 * path does not change a classic run.  On, the pack is found and its
 * definitions loaded (lf_enemy_expansion_load()): a set
 * foes.expansion-path is a Daggerfall Unity layout (`Text/` and
 * `Textures/`, what `lf-dump dfmod --out` writes) pushed on top of @vfs
 * as the overlay "enemy-expansion"; empty, the installed
 * %LF_ENEMY_EXPANSION_ASSET_PACK pack (assets.dir), whose .dfmod the
 * bundle loader has usually mounted already (else it is mounted here,
 * or its loose copy overlaid).  An explicitly set path that is missing
 * or not a directory is an error.  On with no new enemy anywhere, one
 * warning is logged and the classic catalog stays.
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
 * lf_enemy_expansion_load:
 * @catalog: the catalog to extend
 * @vfs: where the pack's files are (its bundles or overlays)
 * @tables: the game tables (%LF_ENEMY_EXPANSION_TABLE)
 *
 * Reads every mod's copy of the definition files the table names
 * (`Text/MonsterBase.mdb.csv`, `Text/ClassBase.mdb.csv`,
 * `Text/CareerBase.cdb.csv`, `Text/ClassicMonsterReplacement.mdb.csv`,
 * `Text/ClassicClassBase.mdb.csv`, `Text/DefaultTableReplacement.tdb.csv`),
 * bottom first: new monsters and classes join the catalog with their
 * careers (lf_enemy_catalog_insert()), classic ones take the changed
 * cells, and the encounter tables are replaced
 * (lf_enemy_catalog_set_encounters()).  A new enemy whose sprite
 * archive neither the game data (TEXTURE.nnn) nor a pack
 * (`Textures/<archive>_0-0.png`) provides is left out with a message,
 * and an encounter entry naming an enemy left out keeps the classic
 * table's entry.  Broken files are logged and skipped.
 *
 * Returns: the number of new enemies added
 */
guint
lf_enemy_expansion_load(
	LfEnemyCatalog *catalog,
	LfVfs          *vfs,
	LfTables       *tables
);

/**
 * lf_enemy_expansion_get_column_report:
 * @catalog: a catalog lf_enemy_expansion_load() extended
 * @column: a CSV column (`Group`, `Language`, `Spellbook`, `OnHit`,
 *   `NoBlood`, `EquipmentTable`), `corpse-prefab` (corpses that get back
 *   up) or `setting:<key>` (a key of the pack's modsettings.json read)
 * @out_set: (out) (optional): the rows of the last load that set it
 * @out_applied: (out) (optional): those librefall applies (the others
 *   name something it does not know and were logged)
 *
 * What the last load did with the columns past the classic ones
 * (docs/entity/enemy-expansion.org, "Columns").
 *
 * Returns: %TRUE when a row set @column
 */
gboolean
lf_enemy_expansion_get_column_report(
	LfEnemyCatalog *catalog,
	const gchar    *column,
	guint          *out_set,
	guint          *out_applied
);

/**
 * lf_enemy_expansion_attach:
 * @session: the session
 *
 * The run-time part of an enemy pack (nothing saved here; a burnt
 * corpse rides its enemy record, lf_enemy_is_burnt()): a dead enemy
 * whose definition has respawn_seconds (an enemy pack's corpse prefab)
 * gets back up whole after that many seconds, leaving what was in its
 * body on the ground, unless a spell dealt its killing blow (then its
 * corpse shows the ash record and stays down).  Idle without such
 * enemies.
 */
void
lf_enemy_expansion_attach(LfSession *session);

/**
 * lf_enemy_expansion_newcomer_id:
 * @tables: the game tables
 *
 * The new enemy a bandits' farm raid may bring (living.farm-raids),
 * when the catalog has it.
 *
 * Returns: its mobile id (the table's farm-raid-newcomer), or -1
 */
gint
lf_enemy_expansion_newcomer_id(LfTables *tables);

G_END_DECLS

#endif /* LF_ENEMY_EXPANSION_H */

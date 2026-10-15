/*
 * lf-loot-generator.h - random loot for corpses and treasure piles
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.4 (items).  Ports Daggerfall
 * Unity's LootTables and the enemy loot of EnemyEntity (MIT); the
 * chance tables live in data/tables/loot.yaml.  See docs/items/loot.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_LOOT_GENERATOR_H
#define LF_LOOT_GENERATOR_H

#include <glib-object.h>

#include "lf-types.h"
#include "items/lf-item-template-table.h"
#include "items/lf-item-collection.h"
#include "rules/lf-tables.h"

G_BEGIN_DECLS

#define LF_TYPE_LOOT_GENERATOR (lf_loot_generator_get_type())

G_DECLARE_FINAL_TYPE(LfLootGenerator, lf_loot_generator, LF, LOOT_GENERATOR, GObject)

/**
 * LfLootGenerator:
 *
 * Fills item collections from the classic loot tables (keys "A" .. "U"
 * of DFU `LootTables.DefaultLootTables`) scaled by the player's level,
 * random weapons and armor in level-appropriate materials
 * (lf_formulas_random_weapon_material()), gold and maps.  Deterministic
 * for a given #LfRandom state.
 */

/**
 * lf_loot_generator_new:
 * @templates: the item templates
 * @tables: tables holding "loot"
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the generator, or %NULL with
 *   %LF_ERROR_NOT_FOUND / %LF_ERROR_INVALID_DATA for the "loot" table
 */
LfLootGenerator *
lf_loot_generator_new(
	LfItemTemplateTable  *templates,
	LfTables             *tables,
	GError              **error
);

/**
 * lf_loot_generator_generate:
 * @self: an #LfLootGenerator
 * @key: a loot table key ("A" .. "U")
 * @player_level: the player's level
 * @random: the random source
 * @destination: where the items go
 * @error: return location for a #GError
 *
 * DFU `LootTables.GenerateRandomLoot(key, playerLevel)`.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND for an unknown key
 */
gboolean
lf_loot_generator_generate(
	LfLootGenerator   *self,
	const gchar       *key,
	gint               player_level,
	LfRandom          *random,
	LfItemCollection  *destination,
	GError           **error
);

/**
 * lf_loot_generator_generate_for_enemy:
 * @self: an #LfLootGenerator
 * @enemy: a dead enemy
 * @player_level: the player's level
 * @random: the random source
 * @destination: the corpse's collection
 *
 * DFU `EnemyEntity` loot: monsters by their definition's loot table key
 * (and map chance); humanoids also drop their equipment.
 */
void
lf_loot_generator_generate_for_enemy(
	LfLootGenerator  *self,
	LfEnemy          *enemy,
	gint              player_level,
	LfRandom         *random,
	LfItemCollection *destination
);

/**
 * lf_loot_generator_generate_treasure:
 * @self: an #LfLootGenerator
 * @dungeon_type: the location's dungeon type (DFU `DungeonTypes`)
 * @player_level: the player's level
 * @random: the random source
 * @destination: the treasure pile's collection
 *
 * DFU `LootTables.GenerateRandomLoot` with the dungeon type's key
 * (`LootTables.GetLootTableKeyForDungeonType`).
 */
void
lf_loot_generator_generate_treasure(
	LfLootGenerator  *self,
	gint              dungeon_type,
	gint              player_level,
	LfRandom         *random,
	LfItemCollection *destination
);

G_END_DECLS

#endif /* LF_LOOT_GENERATOR_H */

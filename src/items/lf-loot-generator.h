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
#include "lf-enums.h"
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

/**
 * lf_loot_generator_set_player_gender:
 * @self: an #LfLootGenerator
 * @gender: the player's gender
 *
 * Loot clothing and armor images follow the player's gender, as DFU's
 * `LootTables.GenerateRandomLoot(matrix, playerEntity)` does.
 * #LfLootSystem sets it from its player before rolling.  Default male.
 */
void
lf_loot_generator_set_player_gender(
	LfLootGenerator *self,
	LfMobileGender   gender
);

/**
 * lf_loot_generator_get_player_gender:
 * @self: an #LfLootGenerator
 *
 * Returns: the gender loot is made for
 */
LfMobileGender
lf_loot_generator_get_player_gender(LfLootGenerator *self);

/**
 * lf_loot_generator_get_equipment_variant:
 * @self: an #LfLootGenerator
 * @mobile_id: an enemy's mobile id
 * @kind: its entity kind (%LF_ENTITY_KIND_CLASS for humanoids)
 * @random: the random source (classes roll their variant)
 *
 * DFU `EnemyEntity.SetEnemyCareer`: orcs and orc shamans use variant 0,
 * centaurs and orc sergeants 1, orc warlords 2, class enemies 0 or 1.
 *
 * Returns: the equipment variant, -1 for enemies without equipment
 */
gint
lf_loot_generator_get_equipment_variant(
	LfLootGenerator *self,
	gint             mobile_id,
	LfEntityKind     kind,
	LfRandom        *random
);

/**
 * lf_loot_generator_assign_enemy_equipment:
 * @self: an #LfLootGenerator
 * @entity: the enemy
 * @mobile_id: its mobile id (the city watch keeps to iron and steel)
 * @player_level: the player's level (materials)
 * @variant: an equipment variant (lf_loot_generator_get_equipment_variant())
 * @random: the random source
 *
 * DFU `ItemHelper.AssignEnemyStartingEquipment`: variant 0 a one-handed
 * weapon and a shield or an off-hand weapon, variants 1 and 2 a
 * two-handed weapon; then each armor piece with the variant's chance.
 * The items are added to the entity's inventory and equipped.  Weapon
 * poisons arrive with the magic system (M5).
 */
void
lf_loot_generator_assign_enemy_equipment(
	LfLootGenerator *self,
	LfEntity        *entity,
	gint             mobile_id,
	gint             player_level,
	gint             variant,
	LfRandom        *random
);

/**
 * lf_loot_generator_has_key:
 * @self: an #LfLootGenerator
 * @key: a loot table key
 *
 * Returns: %TRUE when @key names a chance matrix
 */
gboolean
lf_loot_generator_has_key(
	LfLootGenerator *self,
	const gchar     *key
);

/**
 * lf_loot_generator_get_dungeon_key:
 * @self: an #LfLootGenerator
 * @dungeon_type: a dungeon type (DFU `DungeonTypes`)
 *
 * DFU `LootTables.GenerateLoot`'s key table.
 *
 * Returns: (transfer none) (nullable): the treasure key of @dungeon_type,
 *   %NULL for an unknown type
 */
const gchar *
lf_loot_generator_get_dungeon_key(
	LfLootGenerator *self,
	gint             dungeon_type
);

/**
 * lf_loot_generator_set_book_catalog:
 * @self: an #LfLootGenerator
 * @catalog: (nullable): the books a random book can be
 *
 * M7: random books of loot take a real book id and its classic price
 * from @catalog (lf_book_catalog_apply_random(), DFU
 * ItemBuilder.CreateRandomBook), as shop and house books do.  Without a
 * catalog (or with an empty one) they keep the template's, and no roll
 * is drawn.  The session sets lf_book_catalog_for_session().
 */
void
lf_loot_generator_set_book_catalog(
	LfLootGenerator *self,
	LfBookCatalog   *catalog
);

G_END_DECLS

#endif /* LF_LOOT_GENERATOR_H */

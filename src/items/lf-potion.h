/*
 * lf-potion.h - potions: drinking, brewing, potion items
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0); implemented by U5.5 (m5-items), following Daggerfall
 * Unity's EntityEffectManager.DrinkPotion, ItemBuilder.CreatePotion /
 * CreateRandomPotion and DaggerfallPotionMakerWindow's brewing rules (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop).  The recipe
 * record (#LfPotionRecipe) is the contract's (magic/lf-effect-types.h);
 * effects declare their recipes.  See docs/design/m5-contract.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_POTION_H
#define LF_POTION_H

#include <glib-object.h>

#include "lf-types.h"
#include "magic/lf-effect-types.h"

G_BEGIN_DECLS

/**
 * lf_potion_register_recipes:
 * @registry: the effect registry
 * @tables: the tables (data/tables/potion-recipes.yaml)
 *
 * Indexes DFU's potion recipes (each effect's PotionRecipe list: text
 * key, price, settings, ingredient template indices, icon record; U5.5
 * transcribes them into data/tables/potion-recipes.yaml with their
 * provenance) through lf_effect_registry_add_recipe(); recipes of
 * effects that are not registered are skipped.  lf_magic_new() calls it.
 *
 * Returns: the number of recipes indexed; contract stub: 0
 */
guint
lf_potion_register_recipes(
	LfEffectRegistry *registry,
	LfTables         *tables
);

/**
 * lf_potion_create_item:
 * @registry: the effect registry
 * @templates: the item templates
 * @recipe_key: a recipe key
 * @stack: how many
 * @error: return location for a #GError
 *
 * DFU `CreatePotion`: a potion item (the recipe's icon) with
 * lf_item_set_potion_recipe().
 *
 * Returns: (transfer full) (nullable): the item; %LF_ERROR_NOT_FOUND for
 *   an unknown recipe; contract stub: %LF_ERROR_NOT_IMPLEMENTED
 */
LfItem *
lf_potion_create_item(
	LfEffectRegistry     *registry,
	LfItemTemplateTable  *templates,
	gint                  recipe_key,
	gint                  stack,
	GError              **error
);

/**
 * lf_potion_create_random:
 * @registry: the effect registry
 * @templates: the item templates
 * @random: the random source
 * @error: return location for a #GError
 *
 * DFU `CreateRandomPotion` (loot).
 *
 * Returns: (transfer full) (nullable): the item; contract stub:
 *   %LF_ERROR_NOT_IMPLEMENTED
 */
LfItem *
lf_potion_create_random(
	LfEffectRegistry     *registry,
	LfItemTemplateTable  *templates,
	LfRandom             *random,
	GError              **error
);

/**
 * lf_potion_drink:
 * @manager: the drinker's effect manager
 * @potion: a potion item
 * @collection: (nullable): the collection holding it (one is removed)
 * @error: return location for a #GError
 *
 * DFU `DrinkPotion`: a %LF_BUNDLE_TYPE_POTION caster-only bundle of the
 * recipe's effect and settings, assigned with saving throws bypassed.
 *
 * Returns: %TRUE when drunk; %LF_ERROR_NOT_FOUND for an unknown recipe;
 *   contract stub: %LF_ERROR_NOT_IMPLEMENTED
 */
gboolean
lf_potion_drink(
	LfEffectManager   *manager,
	LfItem            *potion,
	LfItemCollection  *collection,
	GError           **error
);

/**
 * lf_potion_find_recipe:
 * @registry: the effect registry
 * @ingredients: (element-type LfItem): the chosen ingredient items
 *
 * The potion maker's match: the recipe whose ingredient set equals the
 * template indices of @ingredients (lf_potion_recipe_key_for_ingredients()).
 *
 * Returns: the recipe key, 0 for none; contract stub: 0
 */
gint
lf_potion_find_recipe(
	LfEffectRegistry *registry,
	GPtrArray        *ingredients
);

/**
 * lf_potion_brew:
 * @session: the session (the player's inventory and gold)
 * @ingredients: (element-type LfItem): ingredient items of the player
 * @error: return location for a #GError
 *
 * The potion maker (DFU DaggerfallPotionMakerWindow): consumes the
 * ingredients and the price, adds the potion (a failed mix wastes the
 * ingredients).
 *
 * Returns: (transfer none) (nullable): the potion added to the
 *   inventory; %LF_ERROR_NOT_ALLOWED without gold; contract stub:
 *   %LF_ERROR_NOT_IMPLEMENTED
 */
LfItem *
lf_potion_brew(
	LfSession  *session,
	GPtrArray  *ingredients,
	GError    **error
);

G_END_DECLS

#endif /* LF_POTION_H */

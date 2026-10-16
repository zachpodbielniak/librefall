/*
 * lf-magic-items-private.h - shared internals of enchantments, potions and
 * magic items (U5.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 U5.5 (m5-items).  Private to src/items/lf-enchant.c,
 * src/items/lf-potion.c, src/magic/lf-magic-items.c, the U5.5 blocks of
 * src/items/lf-loot-generator.c and src/ui/windows/lf-ui-inventory-window.c
 * and the U5.5 tests.  Not installed, not scanned.  Ports Daggerfall
 * Unity's FormulaHelper.CalculateCastingCost / getCostFromSettings /
 * GetSpellEnchantPtCost, ItemBuilder.CreateRegularMagicItem's worth,
 * DaggerfallUnityItem.LowerCondition / ItemBreaks and
 * ItemHelper.AssignEnemyStartingEquipment's weapon poison (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop).  See docs/items/magic.org.
 */

#ifndef LF_MAGIC_ITEMS_PRIVATE_H
#define LF_MAGIC_ITEMS_PRIVATE_H

#include "librefall.h"
#include "items/lf-items-private.h"

G_BEGIN_DECLS

/* --- the session behind a template table --- */

/*
 * lf_magic_items_set_session:
 * Remembers (weakly) the session whose item templates @templates are, so
 * code that only holds the template table (the loot generator, the
 * public magic item constructors) reaches the session's MAGIC.DEF,
 * SPELLS.STD, effect registry and enemy catalog.  lf_enchant_attach()
 * calls it.  @session NULL forgets.
 */
void
lf_magic_items_set_session(
	LfItemTemplateTable *templates,
	LfSession           *session
);

/*
 * lf_magic_items_get_session:
 * Returns: (transfer none) (nullable): the session set above, NULL when
 *   none was set or it is gone
 */
LfSession *
lf_magic_items_get_session(LfItemTemplateTable *templates);

/* --- classic spell costs (the item maker's form) --- */

/*
 * lf_enchant_classic_casting_cost:
 * DFU FormulaHelper.CalculateCastingCost(spell, enchantingItem = true):
 * the classic cost of a SPELLS.STD record at skill 50, at least 5.
 * Unknown effect types count nothing.
 */
gint
lf_enchant_classic_casting_cost(const LfSpellRecord *record);

/*
 * lf_enchant_spell_enchant_cost:
 * DFU FormulaHelper.GetSpellEnchantPtCost: 10 x the classic casting cost
 * of spell @spell_id of @spells, 0 when @spells is NULL or lacks it.
 */
gint
lf_enchant_spell_enchant_cost(
	LfSpellsStd *spells,
	gint         spell_id
);

/*
 * lf_enchant_classic_effect_key:
 * DFU GetCombinedEnchantmentSettings' key of a classic enchantment: the
 * EnchantmentTypes name ("CastWhenUsed"), for
 * LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT the ArtifactsSubTypes name
 * of @param ("Azuras_Star").
 * Returns: (transfer none) (nullable): the key, NULL for an unknown type
 *   or artifact
 */
const gchar *
lf_enchant_classic_effect_key(
	gint type,
	gint param
);

/*
 * lf_enchant_lower_condition:
 * DFU DaggerfallUnityItem.LowerCondition: @item loses @amount condition;
 * at 0 it breaks (DFU ItemBreaks: the "has broken" message, unequipped
 * from @owner with its unequip payloads, then the breaks payloads) and,
 * when @collection is given, is removed from it.
 * Returns: TRUE when the item broke
 */
gboolean
lf_enchant_lower_condition(
	LfEffectManager  *owner,
	LfItem           *item,
	gint              amount,
	LfItemCollection *collection
);

/*
 * lf_enchant_table_non_param_cost:
 * enchantments.yaml non-param-costs[@type], 0 outside the table.
 */
gint
lf_enchant_table_non_param_cost(gint type);

/*
 * lf_enchant_table_param_cost:
 * enchantments.yaml param-costs[@type][@param], 0 outside the table.
 */
gint
lf_enchant_table_param_cost(
	gint type,
	gint param
);

/*
 * lf_enchant_table_artifact_texture:
 * enchantments.yaml's inventory image of artifact @artifact_index
 * (ArtifactsSubTypes value) for the female or male player.
 * Returns: FALSE outside the table
 */
gboolean
lf_enchant_table_artifact_texture(
	gint      artifact_index,
	gboolean  female,
	gint     *out_archive,
	gint     *out_record
);

/* --- magic items --- */

/*
 * lf_magic_items_get_value:
 * DFU CreateRegularMagicItem's worth of a template: spell enchantments
 * cost their spell's enchantment points (@spells), the parameterless
 * powers their fixed points, soul bound items the soul's points
 * (@enemies), the other powers their parameter's points; side effects
 * (ItemDeteriorates and later) nothing.
 */
gint
lf_magic_items_get_value(
	const LfMagicItemTemplate *template,
	LfSpellsStd               *spells,
	LfEnemyCatalog            *enemies
);

/*
 * lf_magic_items_create_full:
 * lf_magic_items_create() with the base item's gender (armor and
 * clothing images) and the spells and catalog the worth needs.
 */
LfItem *
lf_magic_items_create_full(
	LfMagicDef           *magic_def,
	guint                 index,
	LfItemTemplateTable  *templates,
	gint                  player_level,
	LfMobileGender        gender,
	LfSpellsStd          *spells,
	LfEnemyCatalog       *enemies,
	LfRandom             *random,
	GError              **error
);

/*
 * lf_magic_items_create_random_full:
 * lf_magic_items_create_random() with lf_magic_items_create_full()'s
 * extra arguments.
 */
LfItem *
lf_magic_items_create_random_full(
	LfMagicDef           *magic_def,
	LfItemTemplateTable  *templates,
	gint                  player_level,
	LfMobileGender        gender,
	LfSpellsStd          *spells,
	LfEnemyCatalog       *enemies,
	LfRandom             *random,
	GError              **error
);

/*
 * lf_magic_items_artifact_index:
 * The ArtifactsSubTypes index of MAGIC.DEF template @index (its position
 * among the artifact templates), -1 for a regular template or a bad
 * index.
 */
gint
lf_magic_items_artifact_index(
	LfMagicDef *magic_def,
	guint       index
);

/* --- potions --- */

/*
 * lf_potion_create_recipe_item:
 * DFU ItemBuilder.CreateRandomRecipe: a potion recipe (misc items group
 * index 4) of a random registered recipe.
 * Returns: (transfer full) (nullable): the recipe item, NULL without
 *   recipes or templates
 */
LfItem *
lf_potion_create_recipe_item(
	LfEffectRegistry    *registry,
	LfItemTemplateTable *templates,
	LfRandom            *random
);

/*
 * lf_potion_remove_one:
 * DFU ItemCollection.RemoveOne: one less in @item's stack, the item gone
 * at one.  Returns: TRUE when something was removed
 */
gboolean
lf_potion_remove_one(
	LfItemCollection *collection,
	LfItem           *item
);

/* --- enemy weapons --- */

/*
 * lf_enchant_poison_enemy_weapon:
 * DFU AssignEnemyStartingEquipment's last step: above player level 1 a
 * class enemy or an orc, centaur or orc sergeant may carry a poisoned
 * right hand weapon (5 %, an assassin 60 %; Nux Vomica .. Thyrwort).
 * Returns: the poison applied, LF_POISON_NONE for none
 */
LfPoison
lf_enchant_poison_enemy_weapon(
	LfEntity *entity,
	gint      mobile_id,
	gint      player_level,
	LfRandom *random
);

G_END_DECLS

#endif /* LF_MAGIC_ITEMS_PRIVATE_H */

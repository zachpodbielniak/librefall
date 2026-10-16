/*
 * lf-effect-types.h - value records of the magic system
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0).  Ported from Daggerfall Unity's
 * MagicAndEffectsStructs.cs and PotionRecipe.cs (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop).  See docs/magic/effects.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_EFFECT_TYPES_H
#define LF_EFFECT_TYPES_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/* ------------------------------------------------------------------ */
/* costs                                                               */

#define LF_TYPE_EFFECT_COSTS (lf_effect_costs_get_type())

/**
 * LfEffectCosts:
 * @offset_gold: added to the gold cost
 * @factor: scaling factor (kept from DFU; unused by the cost formula)
 * @cost_a: gold per point of the starting value
 * @cost_b: gold per point of the per-level increase
 *
 * The cost constants of one component (duration, chance or magnitude)
 * of an effect (DFU `EffectCosts`).  See lf_magic_component_cost().
 */
typedef struct {
	gfloat offset_gold;
	gfloat factor;
	gfloat cost_a;
	gfloat cost_b;
} LfEffectCosts;

GType
lf_effect_costs_get_type(void) G_GNUC_CONST;

/**
 * lf_effect_costs_copy:
 * @costs: an #LfEffectCosts
 *
 * Returns: (transfer full): a copy
 */
LfEffectCosts *
lf_effect_costs_copy(const LfEffectCosts *costs);

/**
 * lf_effect_costs_free:
 * @costs: (nullable): an #LfEffectCosts
 */
void
lf_effect_costs_free(LfEffectCosts *costs);

/**
 * lf_effect_costs_make:
 * @costs: (out caller-allocates): the costs to fill
 * @cost_a: gold per starting point
 * @cost_b: gold per increase point
 * @offset_gold: gold offset
 *
 * DFU `BaseEntityEffect.MakeEffectCosts()`: factor 0.
 */
void
lf_effect_costs_make(
	LfEffectCosts *costs,
	gfloat         cost_a,
	gfloat         cost_b,
	gfloat         offset_gold
);

/* ------------------------------------------------------------------ */
/* settings                                                            */

#define LF_TYPE_EFFECT_SETTINGS (lf_effect_settings_get_type())

/**
 * LfEffectSettings:
 * @duration_base: rounds at level 1
 * @duration_plus: rounds added per @duration_per_level levels
 * @duration_per_level: levels per duration step (at least 1)
 * @chance_base: percent at level 1
 * @chance_plus: percent added per @chance_per_level levels
 * @chance_per_level: levels per chance step (at least 1)
 * @magnitude_base_min: lowest base magnitude
 * @magnitude_base_max: highest base magnitude
 * @magnitude_plus_min: lowest magnitude added per step
 * @magnitude_plus_max: highest magnitude added per step
 * @magnitude_per_level: levels per magnitude step (at least 1)
 *
 * The tunable values of one effect instance (DFU `EffectSettings`): the
 * spellmaker edits them, SPELLS.STD stores them, saves keep them.
 */
typedef struct {
	gint duration_base;
	gint duration_plus;
	gint duration_per_level;
	gint chance_base;
	gint chance_plus;
	gint chance_per_level;
	gint magnitude_base_min;
	gint magnitude_base_max;
	gint magnitude_plus_min;
	gint magnitude_plus_max;
	gint magnitude_per_level;
} LfEffectSettings;

GType
lf_effect_settings_get_type(void) G_GNUC_CONST;

/**
 * lf_effect_settings_copy:
 * @settings: an #LfEffectSettings
 *
 * Returns: (transfer full): a copy
 */
LfEffectSettings *
lf_effect_settings_copy(const LfEffectSettings *settings);

/**
 * lf_effect_settings_free:
 * @settings: (nullable): an #LfEffectSettings
 */
void
lf_effect_settings_free(LfEffectSettings *settings);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfEffectSettings, lf_effect_settings_free)

/**
 * lf_effect_settings_init_default:
 * @settings: (out caller-allocates): the settings to fill
 *
 * DFU `BaseEntityEffect.DefaultEffectSettings()`: every base, plus and
 * per-level value 1 (duration 1 + 1 per level, chance 1 + 1 per level,
 * magnitude 1-1 + 1-1 per level).
 */
void
lf_effect_settings_init_default(LfEffectSettings *settings);

/**
 * lf_effect_settings_set_duration:
 * @settings: the settings
 * @base: rounds at level 1
 * @plus: rounds per step
 * @per_level: levels per step
 */
void
lf_effect_settings_set_duration(
	LfEffectSettings *settings,
	gint              base,
	gint              plus,
	gint              per_level
);

/**
 * lf_effect_settings_set_chance:
 * @settings: the settings
 * @base: percent at level 1
 * @plus: percent per step
 * @per_level: levels per step
 */
void
lf_effect_settings_set_chance(
	LfEffectSettings *settings,
	gint              base,
	gint              plus,
	gint              per_level
);

/**
 * lf_effect_settings_set_magnitude:
 * @settings: the settings
 * @base_min: lowest base
 * @base_max: highest base
 * @plus_min: lowest per step
 * @plus_max: highest per step
 * @per_level: levels per step
 */
void
lf_effect_settings_set_magnitude(
	LfEffectSettings *settings,
	gint              base_min,
	gint              base_max,
	gint              plus_min,
	gint              plus_max,
	gint              per_level
);

/**
 * lf_effect_settings_equal:
 * @a: an #LfEffectSettings
 * @b: another
 *
 * Returns: %TRUE when every field matches (DFU `CompareSettings`)
 */
gboolean
lf_effect_settings_equal(
	const LfEffectSettings *a,
	const LfEffectSettings *b
);

/**
 * lf_effect_settings_to_variant:
 * @settings: an #LfEffectSettings
 *
 * Returns: (transfer floating): the eleven values as an `ai` array in
 *   field order (the save form)
 */
GVariant *
lf_effect_settings_to_variant(const LfEffectSettings *settings);

/**
 * lf_effect_settings_from_variant:
 * @settings: (out caller-allocates): the settings to fill
 * @value: an `ai` of eleven values (also `av` of integers)
 *
 * Returns: %TRUE when @value had the expected shape; @settings is left
 *   unchanged otherwise
 */
gboolean
lf_effect_settings_from_variant(
	LfEffectSettings *settings,
	GVariant         *value
);

/* ------------------------------------------------------------------ */
/* properties                                                          */

/**
 * LF_EFFECT_TEXT_NONE:
 *
 * #LfEffectProperties.spellmaker_text and .spellbook_text value meaning
 * "no TEXT.RSC description".
 */
#define LF_EFFECT_TEXT_NONE (-1)

#define LF_TYPE_EFFECT_PROPERTIES (lf_effect_properties_get_type())

/**
 * LfEffectProperties:
 * @key: unique effect key, as Daggerfall Unity names it ("Damage-Health");
 *   saves, bundles and scripts refer to effects by it
 * @classic_key: lf_magic_make_classic_key() of the classic effect group
 *   and subgroup the effect implements, 0 for none
 * @group_name: the spellmaker group name ("Damage"), %NULL for none
 * @subgroup_name: the spellmaker subgroup name ("Health"), %NULL for none
 * @display_name: shown name; %NULL derives "<group> <subgroup>"
 *   (lf_effect_get_display_name())
 * @spellmaker_text: TEXT.RSC record of the spellmaker description
 *   (read from the user's data), or %LF_EFFECT_TEXT_NONE
 * @spellbook_text: TEXT.RSC record of the spellbook description, or
 *   %LF_EFFECT_TEXT_NONE
 * @show_spell_icon: the HUD shows an icon while it runs
 * @support_duration: uses the duration settings
 * @support_chance: uses the chance settings
 * @support_magnitude: uses the magnitude settings
 * @chance_function: who rolls the chance
 * @allowed_targets: mask of #LfEffectTarget values
 * @allowed_elements: mask of #LfEffectElement values
 * @allowed_stations: mask of #LfMagicStation values
 * @magic_skill: the school skill (%LF_SKILL_DESTRUCTION ..
 *   %LF_SKILL_MYSTICISM) costs and tallies use, %LF_SKILL_NONE for none
 * @duration_costs: cost constants of the duration
 * @chance_costs: cost constants of the chance
 * @magnitude_costs: cost constants of the magnitude
 * @item_maker_flags: mask of #LfItemMakerFlags values
 * @payload_flags: mask of #LfPayloadFlags values
 *
 * What an effect is and supports (DFU `EffectProperties`).  Effects fill
 * it in their instance init (DFU's `SetProperties()`); the variant
 * setter may rewrite it.  Strings are owned by the record.
 */
typedef struct {
	gchar            *key;
	gint              classic_key;
	gchar            *group_name;
	gchar            *subgroup_name;
	gchar            *display_name;
	gint              spellmaker_text;
	gint              spellbook_text;
	gboolean          show_spell_icon;
	gboolean          support_duration;
	gboolean          support_chance;
	gboolean          support_magnitude;
	LfChanceFunction  chance_function;
	guint             allowed_targets;
	guint             allowed_elements;
	guint             allowed_stations;
	LfSkill           magic_skill;
	LfEffectCosts     duration_costs;
	LfEffectCosts     chance_costs;
	LfEffectCosts     magnitude_costs;
	guint             item_maker_flags;
	guint             payload_flags;
} LfEffectProperties;

GType
lf_effect_properties_get_type(void) G_GNUC_CONST;

/**
 * lf_effect_properties_new:
 * @key: the effect key
 *
 * DFU's BaseEntityEffect defaults: icon shown, no duration, chance or
 * magnitude, chance on cast, caster only, magic only, no station, no
 * skill, no TEXT.RSC records.
 *
 * Returns: (transfer full): new properties
 */
LfEffectProperties *
lf_effect_properties_new(const gchar *key);

/**
 * lf_effect_properties_init:
 * @props: (out caller-allocates): an uninitialized record
 * @key: (nullable): the effect key
 *
 * Fills @props with the defaults of lf_effect_properties_new().  Release
 * with lf_effect_properties_clear().
 */
void
lf_effect_properties_init(
	LfEffectProperties *props,
	const gchar        *key
);

/**
 * lf_effect_properties_clear:
 * @props: a record filled by lf_effect_properties_init()
 *
 * Frees the strings (the record itself is not freed).
 */
void
lf_effect_properties_clear(LfEffectProperties *props);

/**
 * lf_effect_properties_copy:
 * @props: an #LfEffectProperties
 *
 * Returns: (transfer full): a deep copy
 */
LfEffectProperties *
lf_effect_properties_copy(const LfEffectProperties *props);

/**
 * lf_effect_properties_copy_into:
 * @dest: (out caller-allocates): a record (cleared first when it was
 *   initialized; pass zeroed memory otherwise)
 * @src: the source
 *
 * Deep copy into existing storage.
 */
void
lf_effect_properties_copy_into(
	LfEffectProperties       *dest,
	const LfEffectProperties *src
);

/**
 * lf_effect_properties_free:
 * @props: (nullable): an #LfEffectProperties
 */
void
lf_effect_properties_free(LfEffectProperties *props);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfEffectProperties, lf_effect_properties_free)

/**
 * lf_effect_properties_set_key:
 * @props: an #LfEffectProperties
 * @key: (nullable): the new key
 */
void
lf_effect_properties_set_key(
	LfEffectProperties *props,
	const gchar        *key
);

/**
 * lf_effect_properties_set_names:
 * @props: an #LfEffectProperties
 * @group_name: (nullable): the group name
 * @subgroup_name: (nullable): the subgroup name
 */
void
lf_effect_properties_set_names(
	LfEffectProperties *props,
	const gchar        *group_name,
	const gchar        *subgroup_name
);

/* ------------------------------------------------------------------ */
/* enchantments                                                        */

/**
 * LF_ENCHANTMENT_PARAM_NONE:
 *
 * #LfEnchantmentParam.classic_param of an enchantment without a classic
 * parameter.
 */
#define LF_ENCHANTMENT_PARAM_NONE (-1)

#define LF_TYPE_ENCHANTMENT_PARAM (lf_enchantment_param_get_type())

/**
 * LfEnchantmentParam:
 * @classic_param: the classic parameter (a SPELLS.STD spell id, an
 *   enemy group, a skill ...), %LF_ENCHANTMENT_PARAM_NONE for none
 * @custom_param: (nullable): a custom parameter (mods), owned
 *
 * Which variant of an enchantment effect an item carries (DFU
 * `EnchantmentParam`).
 */
typedef struct {
	gint   classic_param;
	gchar *custom_param;
} LfEnchantmentParam;

GType
lf_enchantment_param_get_type(void) G_GNUC_CONST;

/**
 * lf_enchantment_param_new:
 * @classic_param: the classic parameter
 * @custom_param: (nullable): a custom parameter
 *
 * Returns: (transfer full): a new parameter
 */
LfEnchantmentParam *
lf_enchantment_param_new(
	gint         classic_param,
	const gchar *custom_param
);

/**
 * lf_enchantment_param_copy:
 * @param: an #LfEnchantmentParam
 *
 * Returns: (transfer full): a copy
 */
LfEnchantmentParam *
lf_enchantment_param_copy(const LfEnchantmentParam *param);

/**
 * lf_enchantment_param_free:
 * @param: (nullable): an #LfEnchantmentParam
 */
void
lf_enchantment_param_free(LfEnchantmentParam *param);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfEnchantmentParam, lf_enchantment_param_free)

/**
 * lf_enchantment_param_equal:
 * @a: (nullable): a parameter
 * @b: (nullable): another
 *
 * DFU's matching: with a custom parameter the custom parameters are
 * compared, otherwise the classic ones.  Two %NULL parameters match.
 *
 * Returns: %TRUE when they denote the same variant
 */
gboolean
lf_enchantment_param_equal(
	const LfEnchantmentParam *a,
	const LfEnchantmentParam *b
);

#define LF_TYPE_ENCHANTMENT_SETTINGS (lf_enchantment_settings_get_type())

/**
 * LfEnchantmentSettings:
 * @version: record version (1)
 * @effect_key: the enchantment effect's key, owned
 * @classic_type: the classic enchantment type, %LF_ENCHANTMENT_TYPE_NONE
 *   for custom effects
 * @classic_param: the classic parameter, %LF_ENCHANTMENT_PARAM_NONE
 * @custom_param: (nullable): the custom parameter, owned
 * @primary_display_name: (nullable): item maker primary name, owned
 * @secondary_display_name: (nullable): item maker secondary name, owned
 * @enchant_cost: enchantment points
 * @parent_enchantment: index of the parent in a forced set, 0 none
 *
 * One enchantment of an item, or one choice of the item maker (DFU
 * `EnchantmentSettings`).
 */
typedef struct {
	gint               version;
	gchar             *effect_key;
	LfEnchantmentType  classic_type;
	gint               classic_param;
	gchar             *custom_param;
	gchar             *primary_display_name;
	gchar             *secondary_display_name;
	gint               enchant_cost;
	gint               parent_enchantment;
} LfEnchantmentSettings;

GType
lf_enchantment_settings_get_type(void) G_GNUC_CONST;

/**
 * lf_enchantment_settings_new:
 * @effect_key: the effect key
 * @classic_type: the classic type
 * @classic_param: the classic parameter
 *
 * Returns: (transfer full): a version 1 record without names or cost
 */
LfEnchantmentSettings *
lf_enchantment_settings_new(
	const gchar       *effect_key,
	LfEnchantmentType  classic_type,
	gint               classic_param
);

/**
 * lf_enchantment_settings_copy:
 * @settings: an #LfEnchantmentSettings
 *
 * Returns: (transfer full): a deep copy
 */
LfEnchantmentSettings *
lf_enchantment_settings_copy(const LfEnchantmentSettings *settings);

/**
 * lf_enchantment_settings_free:
 * @settings: (nullable): an #LfEnchantmentSettings
 */
void
lf_enchantment_settings_free(LfEnchantmentSettings *settings);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfEnchantmentSettings, lf_enchantment_settings_free)

/**
 * lf_enchantment_settings_equal:
 * @a: a record
 * @b: another
 *
 * DFU `EnchantmentSettings.Equals`: version, key, type, parameters,
 * names and cost (not the parent index).
 *
 * Returns: %TRUE when equal
 */
gboolean
lf_enchantment_settings_equal(
	const LfEnchantmentSettings *a,
	const LfEnchantmentSettings *b
);

#define LF_TYPE_PAYLOAD_RESULT (lf_payload_result_get_type())

/**
 * LfPayloadResult:
 * @strikes_modulate_damage: damage added to (or taken from) a strike
 * @durability_loss: condition the item loses
 * @remove_item: the item is used up
 *
 * What an enchantment payload did (DFU `PayloadCallbackResults`).
 */
typedef struct {
	gint     strikes_modulate_damage;
	gint     durability_loss;
	gboolean remove_item;
} LfPayloadResult;

GType
lf_payload_result_get_type(void) G_GNUC_CONST;

/**
 * lf_payload_result_copy:
 * @result: an #LfPayloadResult
 *
 * Returns: (transfer full): a copy
 */
LfPayloadResult *
lf_payload_result_copy(const LfPayloadResult *result);

/**
 * lf_payload_result_free:
 * @result: (nullable): an #LfPayloadResult
 */
void
lf_payload_result_free(LfPayloadResult *result);

/* ------------------------------------------------------------------ */
/* potion recipes                                                      */

/**
 * LF_POTION_RECIPE_MAX_INGREDIENTS:
 *
 * Most ingredients a recipe lists.
 */
#define LF_POTION_RECIPE_MAX_INGREDIENTS (8)

#define LF_TYPE_POTION_RECIPE (lf_potion_recipe_get_type())

/**
 * LfPotionRecipe:
 * @name: the recipe's DFU text key ("healing"), owned
 * @price: the price in gold
 * @settings: the effect settings the potion applies
 * @texture_record: the potion's inventory icon record, -1 default
 * @ingredients: item template indices of the ingredients (FALL.EXE
 *   template numbers), sorted
 * @ingredient_count: used entries of @ingredients
 * @effect_key: (nullable): key of the effect that registered the
 *   recipe, filled by the registry, owned
 *
 * One potion recipe (DFU `PotionRecipe`): its key
 * (lf_potion_recipe_get_key()) is derived from the sorted ingredient
 * list, so the same ingredients always brew the same potion.  Effects
 * declare their recipes with lf_effect_add_potion_recipe().
 */
typedef struct {
	gchar            *name;
	gint              price;
	LfEffectSettings  settings;
	gint              texture_record;
	gint              ingredients[LF_POTION_RECIPE_MAX_INGREDIENTS];
	guint             ingredient_count;
	gchar            *effect_key;
} LfPotionRecipe;

GType
lf_potion_recipe_get_type(void) G_GNUC_CONST;

/**
 * lf_potion_recipe_new:
 * @name: the recipe's text key
 * @price: the price
 * @settings: the potion's effect settings
 * @ingredients: (array length=n_ingredients): ingredient template indices
 * @n_ingredients: number of ingredients, at most
 *   %LF_POTION_RECIPE_MAX_INGREDIENTS (more are dropped)
 *
 * Returns: (transfer full): a recipe with its ingredients sorted
 */
LfPotionRecipe *
lf_potion_recipe_new(
	const gchar            *name,
	gint                    price,
	const LfEffectSettings *settings,
	const gint             *ingredients,
	guint                   n_ingredients
);

/**
 * lf_potion_recipe_copy:
 * @recipe: an #LfPotionRecipe
 *
 * Returns: (transfer full): a deep copy
 */
LfPotionRecipe *
lf_potion_recipe_copy(const LfPotionRecipe *recipe);

/**
 * lf_potion_recipe_free:
 * @recipe: (nullable): an #LfPotionRecipe
 */
void
lf_potion_recipe_free(LfPotionRecipe *recipe);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfPotionRecipe, lf_potion_recipe_free)

/**
 * lf_potion_recipe_key_for_ingredients:
 * @ingredients: (array length=n_ingredients): ingredient template indices
 *   in any order (duplicates count once)
 * @n_ingredients: the count
 *
 * The recipe key of an ingredient set: a 31-bit FNV-1a hash of the
 * sorted, de-duplicated indices (stable across runs and platforms; saves
 * store it in potion items).
 *
 * Returns: the key, at least 1 (0 for no ingredients)
 */
gint
lf_potion_recipe_key_for_ingredients(
	const gint *ingredients,
	guint       n_ingredients
);

/**
 * lf_potion_recipe_get_key:
 * @recipe: an #LfPotionRecipe
 *
 * Returns: lf_potion_recipe_key_for_ingredients() of its ingredients
 */
gint
lf_potion_recipe_get_key(const LfPotionRecipe *recipe);

G_END_DECLS

#endif /* LF_EFFECT_TYPES_H */

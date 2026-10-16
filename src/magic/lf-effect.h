/*
 * lf-effect.h - one magic effect (base class of every effect)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0), implemented by the contract.  Ported from Daggerfall
 * Unity's IEntityEffect / BaseEntityEffect (EntityEffect.cs, MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop).  See
 * docs/magic/effects.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_EFFECT_H
#define LF_EFFECT_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "magic/lf-effect-types.h"

G_BEGIN_DECLS

#define LF_TYPE_EFFECT (lf_effect_get_type())

G_DECLARE_DERIVABLE_TYPE(LfEffect, lf_effect, LF, EFFECT, GObject)

/**
 * LfEffectClass:
 * @parent_class: the parent class
 * @start: the effect lands on an entity: the base remembers @manager and
 *   @caster, sets the rounds from the duration settings and the caster
 *   level, and rolls the chance (DFU `Start`); subclasses chain up first
 * @resume: the effect is restored from a save: the base restores rounds,
 *   chance, modifiers, variant and the ended flag from @state (DFU
 *   `Resume`); subclasses chain up first
 * @constant_effect: every simulation tick while the effect runs (the
 *   manager cleared the entity's constant state before): set flags,
 *   concealment, modifiers (DFU `ConstantEffect`); the base does nothing
 * @magic_round: once per magic round (one game minute) while rounds
 *   remain, and once when the effect lands; the base removes a round
 *   (DFU `MagicRound`)
 * @end: the effect ends; the base sets the ended flag (DFU `End`)
 * @remove_round: takes one round off; returns the rounds left (DFU
 *   `RemoveRound`)
 * @roll_chance: rolls the chance: the base uses lf_effect_get_chance_value()
 *   and the manager's random source; effects without chance fail
 * @set_variant: rebuild the properties for variant @variant (multi-variant
 *   effects such as poisons and elemental resistance); the base does
 *   nothing
 * @save_data: (nullable): the effect's own state for saves, a floating or
 *   full reference; the base returns %NULL
 * @restore_data: reads it back; the base accepts anything
 * @get_enchantment_settings: (nullable): the enchantments an enchantment
 *   effect offers the item maker (#LfEnchantmentSettings array, transfer
 *   full); the base returns %NULL
 * @enchantment_payload: delivers an enchantment's payload in @context;
 *   fill @result and return %TRUE when something happened; the base
 *   returns %FALSE
 * @get_forced_enchantments: (nullable): enchantments forced onto an item
 *   together with this one (soul bound items; transfer full); the base
 *   returns %NULL
 * @is_enchantment_exclusive_to: %TRUE when this enchantment cannot share
 *   an item with any of @settings; the base returns %FALSE
 *
 * Virtual methods of #LfEffect.  The lifecycle methods are called by the
 * #LfEffectManager only (through lf_effect_start() and friends).
 */
struct _LfEffectClass {
	GObjectClass parent_class;

	void       (*start)                      (LfEffect                 *self,
	                                          LfEffectManager          *manager,
	                                          LfEntity                 *caster);
	void       (*resume)                     (LfEffect                 *self,
	                                          GVariant                 *state,
	                                          LfEffectManager          *manager,
	                                          LfEntity                 *caster);
	void       (*constant_effect)            (LfEffect                 *self);
	void       (*magic_round)                (LfEffect                 *self);
	void       (*end)                        (LfEffect                 *self);
	gint       (*remove_round)               (LfEffect                 *self);
	gboolean   (*roll_chance)                (LfEffect                 *self);
	void       (*set_variant)                (LfEffect                 *self,
	                                          gint                      variant);
	GVariant * (*save_data)                  (LfEffect                 *self);
	gboolean   (*restore_data)               (LfEffect                 *self,
	                                          GVariant                 *data,
	                                          GError                  **error);
	GPtrArray *(*get_enchantment_settings)   (LfEffect                 *self);
	gboolean   (*enchantment_payload)        (LfEffect                 *self,
	                                          LfPayloadFlags            context,
	                                          const LfEnchantmentParam *param,
	                                          LfEntity                 *source,
	                                          LfEntity                 *target,
	                                          LfItem                   *item,
	                                          gint                      source_damage,
	                                          LfPayloadResult          *result);
	GPtrArray *(*get_forced_enchantments)    (LfEffect                 *self,
	                                          const LfEnchantmentParam *param);
	gboolean   (*is_enchantment_exclusive_to)(LfEffect                 *self,
	                                          GPtrArray                *settings,
	                                          const LfEnchantmentParam *param);

	/*< private >*/
	gpointer padding[12];
};

/**
 * LfEffect:
 *
 * One magic effect: a template in the #LfEffectRegistry, or a live
 * instance inside an #LfLiveBundle of an entity's #LfEffectManager.
 *
 * An effect type sets its #LfEffectProperties in its instance init
 * (lf_effect_get_properties_mut(), as DFU's `SetProperties()`), may add
 * potion recipes (lf_effect_add_potion_recipe()) and overrides the
 * lifecycle virtual methods.  Instances carry their #LfEffectSettings,
 * the rounds remaining, the chance outcome, and the attribute, maximum
 * attribute, skill and resistance modifiers the manager sums every tick.
 *
 * Effects reach the world through their manager: lf_effect_get_entity()
 * (the host), lf_effect_get_caster() (weak; may become %NULL),
 * lf_effect_get_bundle(), lf_effect_manager_get_session() and
 * lf_effect_manager_get_random().  They never read wall-clock time.
 *
 * Effect types are registered with lf_effect_registry_register_type();
 * PyGObject and Gjs mods may subclass #LfEffect through the typelib.
 */

/* --- identity and properties --- */

/**
 * lf_effect_get_properties:
 * @self: an #LfEffect
 *
 * Returns: (transfer none): the effect's properties
 */
const LfEffectProperties *
lf_effect_get_properties(LfEffect *self);

/**
 * lf_effect_get_properties_mut:
 * @self: an #LfEffect
 *
 * For effect implementations (instance init, variant setters) only.
 *
 * Returns: (transfer none): the properties to fill
 */
LfEffectProperties *
lf_effect_get_properties_mut(LfEffect *self);

/**
 * lf_effect_get_key:
 * @self: an #LfEffect
 *
 * Returns: (transfer none): the key ("" before the properties set one)
 */
const gchar *
lf_effect_get_key(LfEffect *self);

/**
 * lf_effect_get_display_name:
 * @self: an #LfEffect
 *
 * DFU `DisplayName`: the properties' display name, else
 * "<group> <subgroup>", else the group, else the key.
 *
 * Returns: (transfer full): the name
 */
gchar *
lf_effect_get_display_name(LfEffect *self);

/**
 * lf_effect_has_item_maker_flags:
 * @self: an #LfEffect
 * @flags: a mask of #LfItemMakerFlags
 *
 * Returns: %TRUE when every flag of @flags is set
 */
gboolean
lf_effect_has_item_maker_flags(
	LfEffect *self,
	guint     flags
);

/**
 * lf_effect_has_payload_flags:
 * @self: an #LfEffect
 * @flags: a mask of #LfPayloadFlags
 *
 * Returns: %TRUE when every flag of @flags is set
 */
gboolean
lf_effect_has_payload_flags(
	LfEffect *self,
	guint     flags
);

/* --- settings and variants --- */

/**
 * lf_effect_get_settings:
 * @self: an #LfEffect
 *
 * Returns: (transfer none): the instance settings
 */
const LfEffectSettings *
lf_effect_get_settings(LfEffect *self);

/**
 * lf_effect_set_settings:
 * @self: an #LfEffect
 * @settings: the new settings (copied)
 */
void
lf_effect_set_settings(
	LfEffect               *self,
	const LfEffectSettings *settings
);

/**
 * lf_effect_get_enchantment_param:
 * @self: an #LfEffect
 *
 * Returns: (transfer none) (nullable): the enchantment parameter of a
 *   live enchantment effect, %NULL for none
 */
const LfEnchantmentParam *
lf_effect_get_enchantment_param(LfEffect *self);

/**
 * lf_effect_set_enchantment_param:
 * @self: an #LfEffect
 * @param: (nullable): the parameter (copied), %NULL clears it
 */
void
lf_effect_set_enchantment_param(
	LfEffect                 *self,
	const LfEnchantmentParam *param
);

/**
 * lf_effect_get_variant_count:
 * @self: an #LfEffect
 *
 * Returns: the number of variants (1 for most effects)
 */
gint
lf_effect_get_variant_count(LfEffect *self);

/**
 * lf_effect_set_variant_count:
 * @self: an #LfEffect
 * @count: the number of variants, at least 1
 *
 * For effect implementations: called in instance init by multi-variant
 * effects before they fill the properties of variant 0.
 */
void
lf_effect_set_variant_count(
	LfEffect *self,
	gint      count
);

/**
 * lf_effect_get_current_variant:
 * @self: an #LfEffect
 *
 * Returns: the current variant, 0 .. count - 1
 */
gint
lf_effect_get_current_variant(LfEffect *self);

/**
 * lf_effect_set_current_variant:
 * @self: an #LfEffect
 * @variant: the variant, clamped to 0 .. count - 1
 *
 * Calls the set_variant virtual method, which rewrites the properties
 * (and key) for the variant.
 */
void
lf_effect_set_current_variant(
	LfEffect *self,
	gint      variant
);

/* --- potion recipes --- */

/**
 * lf_effect_add_potion_recipe:
 * @self: an #LfEffect
 * @recipe: a recipe (copied; its effect key is set to the effect's)
 *
 * For effect implementations (instance init, DFU `AssignPotionRecipes`).
 */
void
lf_effect_add_potion_recipe(
	LfEffect             *self,
	const LfPotionRecipe *recipe
);

/**
 * lf_effect_get_potion_recipe_count:
 * @self: an #LfEffect
 *
 * Returns: the number of recipes
 */
guint
lf_effect_get_potion_recipe_count(LfEffect *self);

/**
 * lf_effect_get_potion_recipe:
 * @self: an #LfEffect
 * @index: a recipe index
 *
 * Returns: (transfer none) (nullable): the recipe
 */
const LfPotionRecipe *
lf_effect_get_potion_recipe(
	LfEffect *self,
	guint     index
);

/* --- live state --- */

/**
 * lf_effect_get_manager:
 * @self: an #LfEffect
 *
 * Returns: (transfer none) (nullable): the manager of the host entity,
 *   %NULL for templates
 */
LfEffectManager *
lf_effect_get_manager(LfEffect *self);

/**
 * lf_effect_get_entity:
 * @self: an #LfEffect
 *
 * Returns: (transfer none) (nullable): the host entity
 */
LfEntity *
lf_effect_get_entity(LfEffect *self);

/**
 * lf_effect_get_caster:
 * @self: an #LfEffect
 *
 * Returns: (transfer none) (nullable): the caster (weak; %NULL for
 *   potions, diseases, items without a caster, or a caster that is gone)
 */
LfEntity *
lf_effect_get_caster(LfEffect *self);

/**
 * lf_effect_get_bundle:
 * @self: an #LfEffect
 *
 * Returns: (transfer none) (nullable): the live bundle holding the
 *   effect
 */
LfLiveBundle *
lf_effect_get_bundle(LfEffect *self);

/**
 * lf_effect_set_bundle:
 * @self: an #LfEffect
 * @bundle: (nullable): the bundle (not referenced: the bundle owns the
 *   effect)
 *
 * Used by the manager when it instances a bundle.
 */
void
lf_effect_set_bundle(
	LfEffect     *self,
	LfLiveBundle *bundle
);

/**
 * lf_effect_get_rounds_remaining:
 * @self: an #LfEffect
 *
 * Returns: magic rounds left
 */
gint
lf_effect_get_rounds_remaining(LfEffect *self);

/**
 * lf_effect_set_rounds_remaining:
 * @self: an #LfEffect
 * @rounds: magic rounds left (negative values become 0)
 */
void
lf_effect_set_rounds_remaining(
	LfEffect *self,
	gint      rounds
);

/**
 * lf_effect_get_chance_success:
 * @self: an #LfEffect
 *
 * Returns: the outcome of the chance rolled at start
 */
gboolean
lf_effect_get_chance_success(LfEffect *self);

/**
 * lf_effect_has_ended:
 * @self: an #LfEffect
 *
 * Returns: %TRUE after lf_effect_end()
 */
gboolean
lf_effect_has_ended(LfEffect *self);

/**
 * lf_effect_get_bypass_saving_throws:
 * @self: an #LfEffect
 *
 * Returns: %TRUE when the effect never allows a saving throw
 */
gboolean
lf_effect_get_bypass_saving_throws(LfEffect *self);

/**
 * lf_effect_set_bypass_saving_throws:
 * @self: an #LfEffect
 * @bypass: the flag
 *
 * For effect implementations.
 */
void
lf_effect_set_bypass_saving_throws(
	LfEffect *self,
	gboolean  bypass
);

/* --- modifiers (summed by the manager) --- */

/**
 * lf_effect_get_stat_mod:
 * @self: an #LfEffect
 * @attribute: an attribute
 *
 * Returns: the effect's modifier of @attribute
 */
gint
lf_effect_get_stat_mod(
	LfEffect    *self,
	LfAttribute  attribute
);

/**
 * lf_effect_set_stat_mod:
 * @self: an #LfEffect
 * @attribute: an attribute
 * @value: the modifier
 */
void
lf_effect_set_stat_mod(
	LfEffect    *self,
	LfAttribute  attribute,
	gint         value
);

/**
 * lf_effect_change_stat_mod:
 * @self: an #LfEffect
 * @attribute: an attribute
 * @amount: added to the modifier
 */
void
lf_effect_change_stat_mod(
	LfEffect    *self,
	LfAttribute  attribute,
	gint         amount
);

/**
 * lf_effect_get_stat_max_mod:
 * @self: an #LfEffect
 * @attribute: an attribute
 *
 * Returns: the effect's modifier of the attribute's maximum
 */
gint
lf_effect_get_stat_max_mod(
	LfEffect    *self,
	LfAttribute  attribute
);

/**
 * lf_effect_set_stat_max_mod:
 * @self: an #LfEffect
 * @attribute: an attribute
 * @value: the modifier of the maximum
 */
void
lf_effect_set_stat_max_mod(
	LfEffect    *self,
	LfAttribute  attribute,
	gint         value
);

/**
 * lf_effect_change_stat_max_mod:
 * @self: an #LfEffect
 * @attribute: an attribute
 * @amount: added to the modifier of the maximum
 */
void
lf_effect_change_stat_max_mod(
	LfEffect    *self,
	LfAttribute  attribute,
	gint         amount
);

/**
 * lf_effect_get_skill_mod:
 * @self: an #LfEffect
 * @skill: a skill
 *
 * Returns: the effect's modifier of @skill (0 for %LF_SKILL_NONE)
 */
gint
lf_effect_get_skill_mod(
	LfEffect *self,
	LfSkill   skill
);

/**
 * lf_effect_set_skill_mod:
 * @self: an #LfEffect
 * @skill: a skill (%LF_SKILL_NONE is ignored)
 * @value: the modifier
 */
void
lf_effect_set_skill_mod(
	LfEffect *self,
	LfSkill   skill,
	gint      value
);

/**
 * lf_effect_change_skill_mod:
 * @self: an #LfEffect
 * @skill: a skill (%LF_SKILL_NONE is ignored)
 * @amount: added to the modifier
 */
void
lf_effect_change_skill_mod(
	LfEffect *self,
	LfSkill   skill,
	gint      amount
);

/**
 * lf_effect_get_resistance_mod:
 * @self: an #LfEffect
 * @element: a resistance element
 *
 * Returns: the effect's modifier of the live resistance
 */
gint
lf_effect_get_resistance_mod(
	LfEffect        *self,
	LfResistElement  element
);

/**
 * lf_effect_set_resistance_mod:
 * @self: an #LfEffect
 * @element: a resistance element
 * @value: the modifier
 */
void
lf_effect_set_resistance_mod(
	LfEffect        *self,
	LfResistElement  element,
	gint             value
);

/**
 * lf_effect_change_resistance_mod:
 * @self: an #LfEffect
 * @element: a resistance element
 * @amount: added to the modifier
 */
void
lf_effect_change_resistance_mod(
	LfEffect        *self,
	LfResistElement  element,
	gint             amount
);

/**
 * lf_effect_heal_attribute_damage:
 * @self: an #LfEffect
 * @attribute: an attribute
 * @amount: points to heal (negative values are ignored)
 *
 * Raises a negative modifier of @attribute towards 0 (DFU
 * `HealAttributeDamage`; drains heal this way).
 */
void
lf_effect_heal_attribute_damage(
	LfEffect    *self,
	LfAttribute  attribute,
	gint         amount
);

/**
 * lf_effect_cure_attribute_damage:
 * @self: an #LfEffect
 *
 * Every negative attribute modifier back to 0.
 */
void
lf_effect_cure_attribute_damage(LfEffect *self);

/**
 * lf_effect_heal_skill_damage:
 * @self: an #LfEffect
 * @skill: a skill
 * @amount: points to heal (negative values are ignored)
 */
void
lf_effect_heal_skill_damage(
	LfEffect *self,
	LfSkill   skill,
	gint      amount
);

/**
 * lf_effect_cure_skill_damage:
 * @self: an #LfEffect
 *
 * Every negative skill modifier back to 0.
 */
void
lf_effect_cure_skill_damage(LfEffect *self);

/**
 * lf_effect_all_attributes_healed:
 * @self: an #LfEffect
 *
 * Returns: %TRUE when no attribute modifier is negative
 */
gboolean
lf_effect_all_attributes_healed(LfEffect *self);

/**
 * lf_effect_all_skills_healed:
 * @self: an #LfEffect
 *
 * Returns: %TRUE when no skill modifier is negative
 */
gboolean
lf_effect_all_skills_healed(LfEffect *self);

/* --- rolls --- */

/**
 * lf_effect_get_caster_level:
 * @self: an #LfEffect
 *
 * Returns: lf_magic_caster_level() of the caster, 1 without one
 */
gint
lf_effect_get_caster_level(LfEffect *self);

/**
 * lf_effect_get_chance_value:
 * @self: an #LfEffect
 *
 * DFU `ChanceValue`: chance base + chance plus x floor(caster level /
 * chance per level).
 *
 * Returns: the chance in percent
 */
gint
lf_effect_get_chance_value(LfEffect *self);

/**
 * lf_effect_roll_chance:
 * @self: an #LfEffect
 *
 * The roll_chance virtual method.
 *
 * Returns: %TRUE when the chance succeeded
 */
gboolean
lf_effect_roll_chance(LfEffect *self);

/**
 * lf_effect_get_magnitude:
 * @self: an #LfEffect
 *
 * DFU `GetMagnitude`: with magnitude support, a base roll in
 * [base min, base max] plus a plus roll in [plus min, plus max] times
 * floor(caster level / per level); then, for a bundle not targeting the
 * caster, lf_magic_modify_effect_amount() (the host's saving throw).
 * Rolls use the manager's random source.
 *
 * Returns: the magnitude, 0 without magnitude support
 */
gint
lf_effect_get_magnitude(LfEffect *self);

/* --- lifecycle (the manager calls these) --- */

/**
 * lf_effect_start:
 * @self: an #LfEffect
 * @manager: the host's manager
 * @caster: (nullable): the caster
 */
void
lf_effect_start(
	LfEffect        *self,
	LfEffectManager *manager,
	LfEntity        *caster
);

/**
 * lf_effect_resume:
 * @self: an #LfEffect
 * @state: a dictionary from lf_effect_save_state()
 * @manager: the host's manager
 * @caster: (nullable): the caster, when it could be resolved
 */
void
lf_effect_resume(
	LfEffect        *self,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
);

/**
 * lf_effect_constant_effect:
 * @self: an #LfEffect
 */
void
lf_effect_constant_effect(LfEffect *self);

/**
 * lf_effect_magic_round:
 * @self: an #LfEffect
 */
void
lf_effect_magic_round(LfEffect *self);

/**
 * lf_effect_end:
 * @self: an #LfEffect
 */
void
lf_effect_end(LfEffect *self);

/**
 * lf_effect_remove_round:
 * @self: an #LfEffect
 *
 * Returns: the rounds left after removing one (0 stays 0)
 */
gint
lf_effect_remove_round(LfEffect *self);

/**
 * lf_effect_mark_ended:
 * @self: an #LfEffect
 * @ended: the flag
 *
 * For effect implementations (DFU's protected `HasEnded` setter).
 */
void
lf_effect_mark_ended(
	LfEffect *self,
	gboolean  ended
);

/* --- enchantments --- */

/**
 * lf_effect_get_enchantment_settings:
 * @self: an #LfEffect
 *
 * Returns: (transfer full) (nullable) (element-type LfEnchantmentSettings):
 *   the enchantments the effect offers
 */
GPtrArray *
lf_effect_get_enchantment_settings(LfEffect *self);

/**
 * lf_effect_find_enchantment_settings:
 * @self: an #LfEffect
 * @param: the parameter to look for
 *
 * DFU `GetEnchantmentSettings(EnchantmentParam)`.
 *
 * Returns: (transfer full) (nullable): the matching settings
 */
LfEnchantmentSettings *
lf_effect_find_enchantment_settings(
	LfEffect                 *self,
	const LfEnchantmentParam *param
);

/**
 * lf_effect_enchantment_payload:
 * @self: an #LfEffect
 * @context: the payload moment (one #LfPayloadFlags bit)
 * @param: (nullable): the enchantment parameter
 * @source: (nullable): the item's user
 * @target: (nullable): the entity struck
 * @item: (nullable): the item
 * @source_damage: the strike's damage
 * @result: (out caller-allocates): what happened (zeroed first)
 *
 * Returns: %TRUE when the payload did something
 */
gboolean
lf_effect_enchantment_payload(
	LfEffect                 *self,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
);

/**
 * lf_effect_get_forced_enchantments:
 * @self: an #LfEffect
 * @param: (nullable): the parameter
 *
 * Returns: (transfer full) (nullable) (element-type LfEnchantmentSettings):
 *   enchantments forced along with this one
 */
GPtrArray *
lf_effect_get_forced_enchantments(
	LfEffect                 *self,
	const LfEnchantmentParam *param
);

/**
 * lf_effect_is_enchantment_exclusive_to:
 * @self: an #LfEffect
 * @settings: (element-type LfEnchantmentSettings): enchantments on the item
 * @param: (nullable): this enchantment's parameter
 *
 * Returns: %TRUE when this enchantment excludes them
 */
gboolean
lf_effect_is_enchantment_exclusive_to(
	LfEffect                 *self,
	GPtrArray                *settings,
	const LfEnchantmentParam *param
);

/* --- saves --- */

/**
 * lf_effect_save_state:
 * @self: an #LfEffect
 *
 * DFU `EffectSaveData_v1`: an `a{sv}` with "key" (s), "settings" (ai),
 * "rounds" (i), "chance-success" (b), "stat-mods", "stat-max-mods",
 * "skill-mods", "resistance-mods" (ai), "variant-count", "variant" (i),
 * "ended" (b), "incumbent" (b, #LfIncumbentEffect only), optionally
 * "enchantment-param" ((is)) and "data" (v, the save_data virtual
 * method).
 *
 * Returns: (transfer full): the state
 */
GVariant *
lf_effect_save_state(LfEffect *self);

/**
 * lf_effect_state_get_key:
 * @state: a dictionary from lf_effect_save_state()
 *
 * Returns: (transfer none) (nullable): the stored key
 */
const gchar *
lf_effect_state_get_key(GVariant *state);

G_END_DECLS

#endif /* LF_EFFECT_H */

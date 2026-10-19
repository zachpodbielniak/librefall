/*
 * lf-effect-manager.h - the live magic effects of one entity
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0), implemented by the contract.  Ported from Daggerfall
 * Unity's EntityEffectManager.cs (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).  See docs/magic/effects.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_EFFECT_MANAGER_H
#define LF_EFFECT_MANAGER_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "magic/lf-effect-types.h"
#include "magic/lf-effect-bundle.h"

G_BEGIN_DECLS

/**
 * LF_EFFECT_MANAGER_MIN_CAST_COST:
 *
 * Fewest spell points any spell costs (DFU `castCostFloor`).
 */
#define LF_EFFECT_MANAGER_MIN_CAST_COST (5)

#define LF_TYPE_EFFECT_MANAGER (lf_effect_manager_get_type())

G_DECLARE_FINAL_TYPE(LfEffectManager, lf_effect_manager, LF, EFFECT_MANAGER, GObject)

/**
 * LfEffectManager:
 *
 * The magic of one entity (DFU `EntityEffectManager`), owned by its
 * #LfEntity (lf_entity_get_effects()):
 *
 * - the ready spell and the cast flow: lf_effect_manager_set_ready_spell()
 *   checks silence and the spell point cost
 *   (lf_magic_total_costs()); lf_effect_manager_cast_ready_spell() asks
 *   %LF_HOOK_SPELL_CAST, spends the magicka, tallies the school skills of
 *   a player and hands the bundle to the session's #LfSpellCast, which
 *   plays the animation, flies missiles and finally calls
 *   lf_effect_manager_spell_released();
 * - the live bundles: lf_effect_manager_assign_bundle() instances an
 *   #LfEffectBundle with spell absorption, reflection, resistance, chance,
 *   incumbents and saving throws exactly as DFU's `AssignBundle`;
 *   lf_effect_manager_magic_round() runs a magic round (DFU
 *   `DoMagicRound`), lf_effect_manager_update() runs the constant effects
 *   and sums the modifiers every tick;
 * - the summed modifiers the entity reads: attribute, attribute maximum,
 *   skill and resistance modifiers, the constant flags
 *   (#LfEntityEffectFlags), concealment, the integer modifiers
 *   (#LfEffectModifier) and the resistance chances;
 * - diseases, poisons, vampirism and lycanthropy helpers;
 * - saves (lf_effect_manager_save_state()).
 *
 * The manager reaches the game through lf_effect_manager_get_session()
 * (weak; %NULL in unit tests): the session's #LfMagic registry and the
 * session random source.  Without a session it uses the process default
 * registry (lf_effect_registry_get_default()) and a private random
 * source seeded with 0.
 *
 * Signals:
 *
 * - #LfEffectManager::bundle-assigned (#LfLiveBundle), after a bundle
 *   with at least one effect was added; also when an incumbent took a new
 *   instance's state (the HUD refreshes its icons);
 * - #LfEffectManager::bundle-removed (#LfLiveBundle), after a bundle
 *   expired or was removed;
 * - #LfEffectManager::ready-spell-changed, when the ready spell was set,
 *   aborted or released;
 * - #LfEffectManager::spell-released (#LfEffectBundle), when a cast
 *   released its spell (DFU `OnCastReadySpell`).
 */

/**
 * lf_effect_manager_new:
 * @entity: the host (not referenced: the entity owns the manager)
 *
 * Returns: (transfer full): a manager without bundles
 */
LfEffectManager *
lf_effect_manager_new(LfEntity *entity);

/**
 * lf_effect_manager_get_entity:
 * @self: an #LfEffectManager
 *
 * Returns: (transfer none) (nullable): the host (%NULL once it is gone)
 */
LfEntity *
lf_effect_manager_get_entity(LfEffectManager *self);

/**
 * lf_effect_manager_is_player:
 * @self: an #LfEffectManager
 *
 * Returns: %TRUE when the host is the player
 */
gboolean
lf_effect_manager_is_player(LfEffectManager *self);

/**
 * lf_effect_manager_set_session:
 * @self: an #LfEffectManager
 * @session: (nullable): the session (weak)
 *
 * The session sets itself on the player and on every entity its entity
 * manager adds.
 */
void
lf_effect_manager_set_session(
	LfEffectManager *self,
	LfSession       *session
);

/**
 * lf_effect_manager_get_session:
 * @self: an #LfEffectManager
 *
 * Returns: (transfer none) (nullable): the session
 */
LfSession *
lf_effect_manager_get_session(LfEffectManager *self);

/**
 * lf_effect_manager_get_registry:
 * @self: an #LfEffectManager
 *
 * Returns: (transfer none): the session's registry, else the default one
 */
LfEffectRegistry *
lf_effect_manager_get_registry(LfEffectManager *self);

/**
 * lf_effect_manager_get_random:
 * @self: an #LfEffectManager
 *
 * Returns: (transfer none): the session's random source, else the
 *   manager's own (seed 0)
 */
LfRandom *
lf_effect_manager_get_random(LfEffectManager *self);

/**
 * lf_effect_manager_get_hooks:
 * @self: an #LfEffectManager
 *
 * Returns: (transfer none) (nullable): the session's hook bus
 */
LfHookBus *
lf_effect_manager_get_hooks(LfEffectManager *self);

/**
 * lf_effect_manager_post_message:
 * @self: an #LfEffectManager
 * @text: a HUD message
 *
 * Posts @text to the session's HUD when the host is the player (DFU
 * `DaggerfallUI.AddHUDText`); logs it at debug level otherwise.
 */
void
lf_effect_manager_post_message(
	LfEffectManager *self,
	const gchar     *text
);

/* --- the ready spell --- */

/**
 * lf_effect_manager_set_ready_spell:
 * @self: an #LfEffectManager
 * @settings: the spell
 * @no_cost: the spell costs nothing (items, innate powers)
 * @error: return location for a #GError
 *
 * DFU `SetReadySpell`: refused with %LF_ERROR_NOT_ALLOWED while silenced
 * (unless @no_cost) or while a cast is in progress, with
 * %LF_ERROR_INVALID_DATA for a version below 1 or without effects, and
 * for the player with %LF_ERROR_NOT_ALLOWED when the magicka is below
 * the cost ("You do not have the spell points"), unless @no_cost, the
 * god mode or `debug.unlimited-magicka`.  Costs are computed with the
 * player's skills (DFU `UsePlayerCharacterSkillsForEnemyMagicCost`).
 *
 * Returns: %TRUE when the spell is ready
 */
gboolean
lf_effect_manager_set_ready_spell(
	LfEffectManager         *self,
	LfEffectBundleSettings  *settings,
	gboolean                 no_cost,
	GError                 **error
);

/**
 * lf_effect_manager_set_ready_spell_classic:
 * @self: an #LfEffectManager
 * @spell_id: a SPELLS.STD spell id
 * @no_cost: the spell costs nothing
 * @error: return location for a #GError
 *
 * DFU `SetReadySpell(int)`: converts the standard spell with
 * lf_effect_registry_spell_to_bundle_settings().
 *
 * Returns: %TRUE when the spell is ready; %LF_ERROR_NOT_FOUND without the
 *   spell
 */
gboolean
lf_effect_manager_set_ready_spell_classic(
	LfEffectManager  *self,
	gint              spell_id,
	gboolean          no_cost,
	GError          **error
);

/**
 * lf_effect_manager_get_ready_spell:
 * @self: an #LfEffectManager
 *
 * Returns: (transfer none) (nullable): the ready spell
 */
LfEffectBundle *
lf_effect_manager_get_ready_spell(LfEffectManager *self);

/**
 * lf_effect_manager_get_ready_spell_cost:
 * @self: an #LfEffectManager
 *
 * Returns: spell points the ready spell costs (0 without one or when free)
 */
gint
lf_effect_manager_get_ready_spell_cost(LfEffectManager *self);

/**
 * lf_effect_manager_get_last_spell:
 * @self: an #LfEffectManager
 *
 * Returns: (transfer none) (nullable): the last released spell (recast)
 */
LfEffectBundle *
lf_effect_manager_get_last_spell(LfEffectManager *self);

/**
 * lf_effect_manager_abort_ready_spell:
 * @self: an #LfEffectManager
 *
 * Forgets the ready spell (DFU `AbortReadySpell`); a cast in progress
 * continues.
 */
void
lf_effect_manager_abort_ready_spell(LfEffectManager *self);

/**
 * lf_effect_manager_is_cast_in_progress:
 * @self: an #LfEffectManager
 *
 * Returns: %TRUE between lf_effect_manager_cast_ready_spell() and
 *   lf_effect_manager_spell_released()
 */
gboolean
lf_effect_manager_is_cast_in_progress(LfEffectManager *self);

/**
 * lf_effect_manager_cast_ready_spell:
 * @self: an #LfEffectManager
 * @error: return location for a #GError
 *
 * DFU `CastReadySpell`: needs a ready spell (%LF_ERROR_NOT_FOUND) and no
 * cast in progress (%LF_ERROR_NOT_ALLOWED); refuses while silenced; asks
 * %LF_HOOK_SPELL_CAST (a deny vote: %LF_ERROR_NOT_ALLOWED, nothing
 * spent, the spell stays ready); a player's touch spell needs a target
 * in reach (lf_spell_cast_find_touch_target(), %LF_ERROR_NOT_FOUND
 * otherwise, the spell stays ready).  Then the cost is spent (not for
 * free spells, god mode or `debug.unlimited-magicka`), a player tallies
 * one use of each effect's school skill, and lf_spell_cast_begin() of
 * the session's caster takes over (cast in progress).  Without a session
 * the bundle is released at once (lf_effect_manager_release_spell()).
 *
 * Returns: %TRUE when the cast began
 */
gboolean
lf_effect_manager_cast_ready_spell(
	LfEffectManager  *self,
	GError          **error
);

/**
 * lf_effect_manager_recast_last_spell:
 * @self: an #LfEffectManager
 * @error: return location for a #GError
 *
 * DFU's recast action: the last spell becomes the ready spell again
 * (lf_effect_manager_set_ready_spell()).
 *
 * Returns: %TRUE when it is ready; %LF_ERROR_NOT_FOUND without a last spell
 */
gboolean
lf_effect_manager_recast_last_spell(
	LfEffectManager  *self,
	GError          **error
);

/**
 * lf_effect_manager_release_spell:
 * @self: an #LfEffectManager
 * @target: (nullable): the entity a touch spell hit
 *
 * Delivers the cast spell without a caster object (headless fallback and
 * #LfSpellCast's caster-only and touch paths): caster-only bundles are
 * assigned to the host, touch bundles to @target
 * (lf_effect_manager_receive_spell()); other targets need #LfSpellCast
 * and are dropped here.  Then
 * lf_effect_manager_spell_released().
 */
void
lf_effect_manager_release_spell(
	LfEffectManager *self,
	LfEntity        *target
);

/**
 * lf_effect_manager_spell_released:
 * @self: an #LfEffectManager
 *
 * The cast finished (the animation's release frame): the ready spell
 * becomes the last spell, the cast is no longer in progress,
 * #LfEffectManager::spell-released fires.  #LfSpellCast calls it.
 */
void
lf_effect_manager_spell_released(LfEffectManager *self);

/* --- bundles --- */

/**
 * lf_effect_manager_assign_bundle:
 * @self: an #LfEffectManager
 * @bundle: the incoming bundle
 * @flags: a mask of #LfAssignFlags
 *
 * DFU `AssignBundle`: instantiates every effect through the registry
 * (unknown keys are skipped with a warning), drops disease effects on a
 * disease-immune host (unless %LF_ASSIGN_FLAGS_SPECIAL_INFECTION) and
 * paralysis on a paralysis-immune one; for spell bundles with a caster:
 * spell absorption (destruction effects only; effect-based
 * "SpellAbsorption", the career's absorption, or
 * %LF_ENTITY_EFFECT_FLAGS_ABSORBING_SPELLS; the absorbed casting cost is
 * refunded), reflection ("SpellReflection", once per bundle, back onto
 * the caster's manager) and resistance ("SpellResistance").  Then each
 * effect starts; an on-cast chance that failed, an incumbent that added
 * its state to the running incumbent, a saving throw made against an
 * effect without magnitude (other targets only) and paralysis on a god
 * mode player drop the effect; the others join the live bundle, fire
 * %LF_HOOK_EFFECT_STARTED and get their first magic round.  A bundle
 * with at least one effect is kept and #LfEffectManager::bundle-assigned
 * fires.
 *
 * Returns: (transfer none) (nullable): the live bundle, %NULL when no
 *   effect landed
 */
LfLiveBundle *
lf_effect_manager_assign_bundle(
	LfEffectManager *self,
	LfEffectBundle  *bundle,
	guint            flags
);

/**
 * lf_effect_manager_receive_spell:
 * @self: the target's #LfEffectManager
 * @bundle: a cast spell that reached the target (touch, missile, area)
 *
 * Emits %LF_HOOK_SPELL_HIT ("caster-load-id" when there is a caster,
 * "target-load-id", "spell", "target" and "element" nicks; subject: the
 * host), then lf_effect_manager_assign_bundle() without flags.
 * #LfSpellCast and lf_effect_manager_release_spell() deliver through it.
 *
 * Returns: (transfer none) (nullable): the live bundle
 */
LfLiveBundle *
lf_effect_manager_receive_spell(
	LfEffectManager *self,
	LfEffectBundle  *bundle
);

/**
 * lf_effect_manager_get_bundle_count:
 * @self: an #LfEffectManager
 *
 * Returns: the number of live bundles
 */
guint
lf_effect_manager_get_bundle_count(LfEffectManager *self);

/**
 * lf_effect_manager_get_bundle:
 * @self: an #LfEffectManager
 * @index: a bundle index (assignment order)
 *
 * Returns: (transfer none) (nullable): the live bundle
 */
LfLiveBundle *
lf_effect_manager_get_bundle(
	LfEffectManager *self,
	guint            index
);

/**
 * lf_effect_manager_get_effect_count:
 * @self: an #LfEffectManager
 *
 * Returns: live effects over all bundles
 */
guint
lf_effect_manager_get_effect_count(LfEffectManager *self);

/**
 * lf_effect_manager_count_bundles:
 * @self: an #LfEffectManager
 * @bundle_type: a bundle type
 *
 * Returns: live bundles of @bundle_type (DFU `DiseaseCount`, `PoisonCount`)
 */
guint
lf_effect_manager_count_bundles(
	LfEffectManager *self,
	LfBundleType     bundle_type
);

/**
 * lf_effect_manager_find_effect:
 * @self: an #LfEffectManager
 * @key: an effect key
 *
 * Returns: (transfer none) (nullable): the first live effect with @key
 */
LfEffect *
lf_effect_manager_find_effect(
	LfEffectManager *self,
	const gchar     *key
);

/**
 * lf_effect_manager_has_effect:
 * @self: an #LfEffectManager
 * @key: an effect key
 *
 * Returns: %TRUE when a live effect has @key
 */
gboolean
lf_effect_manager_has_effect(
	LfEffectManager *self,
	const gchar     *key
);

/**
 * lf_effect_manager_find_incumbent:
 * @self: an #LfEffectManager
 * @key: an effect key
 *
 * DFU `FindIncumbentEffect<T>`: the running incumbent of the kind.
 *
 * Returns: (transfer none) (nullable): the incumbent #LfIncumbentEffect
 *   with @key
 */
LfEffect *
lf_effect_manager_find_incumbent(
	LfEffectManager *self,
	const gchar     *key
);

/**
 * lf_effect_manager_end_incumbent:
 * @self: an #LfEffectManager
 * @key: an effect key
 *
 * DFU `EndIncumbentEffect<T>`: the incumbent's rounds drop to 0 and it
 * ends; its bundle goes at the next magic round.
 *
 * Returns: %TRUE when one was found
 */
gboolean
lf_effect_manager_end_incumbent(
	LfEffectManager *self,
	const gchar     *key
);

/**
 * lf_effect_manager_remove_bundle:
 * @self: an #LfEffectManager
 * @bundle: a live bundle of the manager
 *
 * DFU `RemoveBundle`: ends every effect (%LF_HOOK_EFFECT_ENDED each),
 * drops the bundle, emits #LfEffectManager::bundle-removed.  Safe to call
 * from an effect's magic round: the removal is then deferred to the end
 * of the round.
 */
void
lf_effect_manager_remove_bundle(
	LfEffectManager *self,
	LfLiveBundle    *bundle
);

/**
 * lf_effect_manager_clear_spell_bundles:
 * @self: an #LfEffectManager
 *
 * DFU `ClearSpellBundles`: removes the spell bundles (not potions,
 * diseases, poisons, curses or held items).
 */
void
lf_effect_manager_clear_spell_bundles(LfEffectManager *self);

/**
 * lf_effect_manager_clear:
 * @self: an #LfEffectManager
 *
 * Removes every bundle without ending its effects (new game, load), the
 * ready and last spells and the direct modifiers.
 */
void
lf_effect_manager_clear(LfEffectManager *self);

/* --- ticks --- */

/**
 * lf_effect_manager_update:
 * @self: an #LfEffectManager
 * @delta: seconds of simulation
 *
 * Every simulation tick (#LfMagic calls it for the player and every
 * entity): removes pending bundles, clears the constant state, runs the
 * constant effects of every running effect (dead hosts: none), clamps
 * the magicka to the maximum, then sums the modifiers; a live attribute
 * reduced to 0 kills the host (DFU `UpdateEntityMods`).  Last, DFU's
 * automatic casts: a player's ready spell that targets the caster or has
 * no casting animation is cast at once (DFU `instantCast`), an enemy's
 * ready spell always; a refused automatic cast drops the ready spell.
 * A living player always carries %LF_EFFECT_KEY_PASSIVE_SPECIALS once
 * the registry has it (DFU `PassiveSpecialsCheck`).
 */
void
lf_effect_manager_update(
	LfEffectManager *self,
	gdouble          delta
);

/**
 * lf_effect_manager_magic_round:
 * @self: an #LfEffectManager
 *
 * DFU `DoMagicRound`: clears the direct modifiers; for a living host
 * every bundle's effects with rounds left (all effects of an equipped
 * item's bundle) run a magic round, effects with duration support and
 * no rounds left end; a bundle without rounds left (and not held by an
 * equipped item) is removed.
 */
void
lf_effect_manager_magic_round(LfEffectManager *self);

/* --- summed modifiers --- */

/**
 * lf_effect_manager_get_stat_mod:
 * @self: an #LfEffectManager
 * @attribute: an attribute
 *
 * Returns: the summed modifier of @attribute (effects and direct mods)
 */
gint
lf_effect_manager_get_stat_mod(
	LfEffectManager *self,
	LfAttribute      attribute
);

/**
 * lf_effect_manager_get_stat_max_mod:
 * @self: an #LfEffectManager
 * @attribute: an attribute
 *
 * Returns: the summed modifier of the attribute's maximum
 */
gint
lf_effect_manager_get_stat_max_mod(
	LfEffectManager *self,
	LfAttribute      attribute
);

/**
 * lf_effect_manager_get_skill_mod:
 * @self: an #LfEffectManager
 * @skill: a skill
 *
 * Returns: the summed modifier of @skill
 */
gint
lf_effect_manager_get_skill_mod(
	LfEffectManager *self,
	LfSkill          skill
);

/**
 * lf_effect_manager_get_resistance_mod:
 * @self: an #LfEffectManager
 * @element: a resistance element
 *
 * Returns: the summed live resistance (DFU `Resistances.Live*`)
 */
gint
lf_effect_manager_get_resistance_mod(
	LfEffectManager *self,
	LfResistElement  element
);

/**
 * lf_effect_manager_merge_direct_stat_mods:
 * @self: an #LfEffectManager
 * @mods: (array fixed-size=8): attribute modifiers to add for this round
 *
 * DFU `MergeDirectStatMods`: modifiers effects apply directly (racial
 * and passive specials); cleared at every magic round.
 */
void
lf_effect_manager_merge_direct_stat_mods(
	LfEffectManager *self,
	const gint      *mods
);

/**
 * lf_effect_manager_merge_direct_skill_mods:
 * @self: an #LfEffectManager
 * @mods: (array fixed-size=35): skill modifiers to add for this round
 */
void
lf_effect_manager_merge_direct_skill_mods(
	LfEffectManager *self,
	const gint      *mods
);

/**
 * lf_effect_manager_merge_direct_resistance_mods:
 * @self: an #LfEffectManager
 * @mods: (array fixed-size=5): resistance modifiers to add for this
 *   round, one per #LfResistElement
 *
 * The resistance twin of lf_effect_manager_merge_direct_stat_mods():
 * resistance an item's affix grants directly (gear affixes of kind
 * %LF_AFFIX_KIND_RESISTANCE).  Added to the live resistances at once and
 * at every tick; cleared at every magic round like the other direct
 * modifiers.
 */
void
lf_effect_manager_merge_direct_resistance_mods(
	LfEffectManager *self,
	const gint      *mods
);

/* --- constant state (set by constant effects every tick) --- */

/**
 * lf_effect_manager_get_flags:
 * @self: an #LfEffectManager
 *
 * Returns: the #LfEntityEffectFlags mask of this tick
 */
guint
lf_effect_manager_get_flags(LfEffectManager *self);

/**
 * lf_effect_manager_has_flag:
 * @self: an #LfEffectManager
 * @flag: an #LfEntityEffectFlags bit
 *
 * Returns: %TRUE when set
 */
gboolean
lf_effect_manager_has_flag(
	LfEffectManager     *self,
	LfEntityEffectFlags  flag
);

/**
 * lf_effect_manager_set_flag:
 * @self: an #LfEffectManager
 * @flag: an #LfEntityEffectFlags bit
 * @enabled: set or clear it
 */
void
lf_effect_manager_set_flag(
	LfEffectManager     *self,
	LfEntityEffectFlags  flag,
	gboolean             enabled
);

/**
 * lf_effect_manager_get_concealment:
 * @self: an #LfEffectManager
 *
 * Returns: the #LfConcealment mask of this tick
 */
guint
lf_effect_manager_get_concealment(LfEffectManager *self);

/**
 * lf_effect_manager_add_concealment:
 * @self: an #LfEffectManager
 * @concealment: an #LfConcealment bit
 */
void
lf_effect_manager_add_concealment(
	LfEffectManager *self,
	LfConcealment    concealment
);

/**
 * lf_effect_manager_get_modifier:
 * @self: an #LfEffectManager
 * @modifier: an integer modifier
 *
 * Returns: its value this tick
 */
gint
lf_effect_manager_get_modifier(
	LfEffectManager  *self,
	LfEffectModifier  modifier
);

/**
 * lf_effect_manager_change_modifier:
 * @self: an #LfEffectManager
 * @modifier: an integer modifier
 * @amount: added to it (%LF_EFFECT_MODIFIER_MAX_HEALTH_LIMITER keeps the
 *   lowest positive value instead)
 */
void
lf_effect_manager_change_modifier(
	LfEffectManager  *self,
	LfEffectModifier  modifier,
	gint              amount
);

/**
 * lf_effect_manager_set_resistance_chance:
 * @self: an #LfEffectManager
 * @element: a resistance element
 * @chance: percent; the host resists @element this tick (DFU
 *   `IsResisting*` and `resistanceChances`)
 */
void
lf_effect_manager_set_resistance_chance(
	LfEffectManager *self,
	LfResistElement  element,
	gint             chance
);

/**
 * lf_effect_manager_get_resistance_chance:
 * @self: an #LfEffectManager
 * @element: a resistance element
 *
 * Returns: the chance in percent, 0 when not resisting
 */
gint
lf_effect_manager_get_resistance_chance(
	LfEffectManager *self,
	LfResistElement  element
);

/**
 * lf_effect_manager_is_resisting:
 * @self: an #LfEffectManager
 * @element: a resistance element
 *
 * Returns: %TRUE when an effect resists @element this tick
 */
gboolean
lf_effect_manager_is_resisting(
	LfEffectManager *self,
	LfResistElement  element
);

/* --- attributes and cures --- */

/**
 * lf_effect_manager_heal_attribute:
 * @self: an #LfEffectManager
 * @attribute: an attribute
 * @amount: points
 *
 * DFU `HealAttribute`: heals attribute damage across live effects, the
 * most damaging first, until @amount is used.
 */
void
lf_effect_manager_heal_attribute(
	LfEffectManager *self,
	LfAttribute      attribute,
	gint             amount
);

/**
 * lf_effect_manager_cure_all_attributes:
 * @self: an #LfEffectManager
 */
void
lf_effect_manager_cure_all_attributes(LfEffectManager *self);

/**
 * lf_effect_manager_cure_all_skills:
 * @self: an #LfEffectManager
 */
void
lf_effect_manager_cure_all_skills(LfEffectManager *self);

/**
 * lf_effect_manager_has_damaged_attributes:
 * @self: an #LfEffectManager
 *
 * Returns: %TRUE when a live effect lowers an attribute
 */
gboolean
lf_effect_manager_has_damaged_attributes(LfEffectManager *self);

/**
 * lf_effect_manager_has_damaged_skills:
 * @self: an #LfEffectManager
 *
 * Returns: %TRUE when a live effect lowers a skill
 */
gboolean
lf_effect_manager_has_damaged_skills(LfEffectManager *self);

/**
 * lf_effect_manager_is_immune_to_disease:
 * @self: an #LfEffectManager
 *
 * Returns: %TRUE for a career immune to disease or
 *   %LF_ENTITY_EFFECT_FLAGS_IMMUNE_DISEASE (vampires, lycanthropes)
 */
gboolean
lf_effect_manager_is_immune_to_disease(LfEffectManager *self);

/**
 * lf_effect_manager_is_immune_to_paralysis:
 * @self: an #LfEffectManager
 *
 * Returns: %TRUE for a career immune to paralysis or
 *   %LF_ENTITY_EFFECT_FLAGS_IMMUNE_PARALYSIS
 */
gboolean
lf_effect_manager_is_immune_to_paralysis(LfEffectManager *self);

/**
 * lf_effect_manager_create_disease:
 * @self: an #LfEffectManager
 * @disease: a disease (not %LF_DISEASE_NONE)
 *
 * DFU `CreateDisease`: a disease bundle of lf_disease_get_effect_key(),
 * cast by the host.
 *
 * Returns: (transfer full): the bundle, to assign
 */
LfEffectBundle *
lf_effect_manager_create_disease(
	LfEffectManager *self,
	LfDisease        disease
);

/**
 * lf_effect_manager_create_bundle_for_key:
 * @self: an #LfEffectManager
 * @bundle_type: the bundle type
 * @key: the single effect's key
 *
 * The building block of DFU's CreateDisease(key), CreatePoison,
 * CreateVampirismDisease / Curse and CreateLycanthropyDisease / Curse:
 * a caster-only magic bundle with one default-settings effect, cast by
 * the host.
 *
 * Returns: (transfer full): the bundle
 */
LfEffectBundle *
lf_effect_manager_create_bundle_for_key(
	LfEffectManager *self,
	LfBundleType     bundle_type,
	const gchar     *key
);

/**
 * lf_effect_manager_cure_disease:
 * @self: an #LfEffectManager
 * @disease: a disease
 *
 * Removes the bundle of the disease (DFU `CureDisease`; the disease
 * effects of U5.2c may cure themselves gradually instead).
 *
 * Returns: %TRUE when it was found
 */
gboolean
lf_effect_manager_cure_disease(
	LfEffectManager *self,
	LfDisease        disease
);

/**
 * lf_effect_manager_cure_all_diseases:
 * @self: an #LfEffectManager
 *
 * Removes every disease bundle, infections included (DFU
 * `CureAllDiseases`).
 */
void
lf_effect_manager_cure_all_diseases(LfEffectManager *self);

/**
 * lf_effect_manager_cure_all_poisons:
 * @self: an #LfEffectManager
 *
 * Removes every poison bundle.
 */
void
lf_effect_manager_cure_all_poisons(LfEffectManager *self);

/**
 * lf_effect_manager_cure_all:
 * @self: an #LfEffectManager
 *
 * DFU `CureAll`: health, fatigue and magicka to their maxima, then
 * poisons, diseases, attribute and skill damage.
 */
void
lf_effect_manager_cure_all(LfEffectManager *self);

/**
 * lf_effect_manager_has_vampirism:
 * @self: an #LfEffectManager
 *
 * Returns: %TRUE with a running "Vampirism-Curse" effect
 */
gboolean
lf_effect_manager_has_vampirism(LfEffectManager *self);

/**
 * lf_effect_manager_has_lycanthropy:
 * @self: an #LfEffectManager
 *
 * Returns: %TRUE with a running "Lycanthropy-Curse" effect
 */
gboolean
lf_effect_manager_has_lycanthropy(LfEffectManager *self);

/* --- saves --- */

/**
 * lf_effect_manager_save_state:
 * @self: an #LfEffectManager
 *
 * DFU `GetInstancedBundlesSaveData`: an `aa{sv}` of bundles with
 * "version", "type", "target", "element" (nicks), "runtime-flags",
 * "name", "icon", "caster-kind" (nick of #LfEntityKind, absent without a
 * caster), "caster-load-id" (t), "from-item" and "cast-by-item" (t
 * uids, 0 none) and "effects" (lf_effect_save_state() each).  Effect
 * state of bundles pending removal is left out.
 *
 * Returns: (transfer full): the state
 */
GVariant *
lf_effect_manager_save_state(LfEffectManager *self);

/**
 * lf_effect_manager_restore_state:
 * @self: an #LfEffectManager
 * @state: an array from lf_effect_manager_save_state()
 * @error: return location for a #GError
 *
 * DFU `RestoreInstancedBundleSaveData`: validates the whole state first
 * (%LF_ERROR_INVALID_DATA leaves the manager unchanged), then replaces
 * the bundles: effects are instantiated by key (unknown keys are skipped
 * with a warning) and resumed; items are found by uid in the host's
 * inventory, casters by load id in the session.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_effect_manager_restore_state(
	LfEffectManager  *self,
	GVariant         *state,
	GError          **error
);

/* --- keys --- */

/**
 * lf_disease_get_effect_key:
 * @disease: a disease
 *
 * Returns: (transfer none) (nullable): "Disease-<DFU name>"
 *   ("Disease-WitchesPox"), %NULL for %LF_DISEASE_NONE
 */
const gchar *
lf_disease_get_effect_key(LfDisease disease);

/**
 * lf_poison_get_effect_key:
 * @poison: a poison
 *
 * Returns: (transfer none) (nullable): "Poison-<DFU name>"
 *   ("Poison-Nux_Vomica"), %NULL for %LF_POISON_NONE
 */
const gchar *
lf_poison_get_effect_key(LfPoison poison);

G_END_DECLS

#endif /* LF_EFFECT_MANAGER_H */

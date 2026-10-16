/*
 * lf-effects.h - the built-in magic effects, one registration per school
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0).  The 153 effect classes of Daggerfall Unity's
 * Game/MagicAndEffects/Effects (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop) are ported into one C file per DFU directory:
 *
 *   lf-effects-destruction.c   U5.2a  (Damage-Health is the contract's
 *                                      reference effect)
 *   lf-effects-restoration.c   U5.2a  (Heal-Health is the contract's
 *                                      reference effect)
 *   lf-effects-alteration.c    U5.2b
 *   lf-effects-illusion.c      U5.2b
 *   lf-effects-mysticism.c     U5.2b
 *   lf-effects-thaumaturgy.c   U5.2b
 *   lf-effects-enchanting.c    U5.2c
 *   lf-effects-special.c       U5.2c
 *   lf-effects-diseases.c      U5.2c
 *   lf-effects-poisons.c       U5.2c
 *
 * Effect types are private to their file (static GTypes); other code
 * reaches them by key through the #LfEffectRegistry and the
 * #LfEffectManager.  See docs/magic/effects.org and
 * docs/design/m5-contract.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_EFFECTS_H
#define LF_EFFECTS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/* --- keys the framework and several units use --- */

/**
 * LF_EFFECT_KEY_DAMAGE_HEALTH:
 *
 * Destruction: Damage Health (classic group 4, subgroup 0).
 */
#define LF_EFFECT_KEY_DAMAGE_HEALTH "Damage-Health"

/**
 * LF_EFFECT_KEY_HEAL_HEALTH:
 *
 * Restoration: Heal Health (classic group 10, subgroup 8).
 */
#define LF_EFFECT_KEY_HEAL_HEALTH "Heal-Health"

/**
 * LF_EFFECT_KEY_PARALYZE:
 *
 * Alteration: Paralyze (paralysis immunity and god mode block it).
 */
#define LF_EFFECT_KEY_PARALYZE "Paralyze"

/**
 * LF_EFFECT_KEY_SPELL_ABSORPTION:
 *
 * Restoration: Spell Absorption (incumbent; read by spell absorption).
 */
#define LF_EFFECT_KEY_SPELL_ABSORPTION "SpellAbsorption"

/**
 * LF_EFFECT_KEY_SPELL_REFLECTION:
 *
 * Thaumaturgy: Spell Reflection (incumbent; read by reflection).
 */
#define LF_EFFECT_KEY_SPELL_REFLECTION "SpellReflection"

/**
 * LF_EFFECT_KEY_SPELL_RESISTANCE:
 *
 * Thaumaturgy: Spell Resistance (incumbent; read by resistance).
 */
#define LF_EFFECT_KEY_SPELL_RESISTANCE "SpellResistance"

/**
 * LF_EFFECT_KEY_VAMPIRISM_INFECTION:
 *
 * Diseases: the vampirism infection.
 */
#define LF_EFFECT_KEY_VAMPIRISM_INFECTION "Vampirism-Infection"

/**
 * LF_EFFECT_KEY_WEREWOLF_INFECTION:
 *
 * Diseases: the werewolf infection.
 */
#define LF_EFFECT_KEY_WEREWOLF_INFECTION "Werewolf-Infection"

/**
 * LF_EFFECT_KEY_WEREBOAR_INFECTION:
 *
 * Diseases: the wereboar infection.
 */
#define LF_EFFECT_KEY_WEREBOAR_INFECTION "Wereboar-Infection"

/**
 * LF_EFFECT_KEY_VAMPIRISM_CURSE:
 *
 * Special: vampirism (racial override).
 */
#define LF_EFFECT_KEY_VAMPIRISM_CURSE "Vampirism-Curse"

/**
 * LF_EFFECT_KEY_LYCANTHROPY_CURSE:
 *
 * Special: lycanthropy (racial override).
 */
#define LF_EFFECT_KEY_LYCANTHROPY_CURSE "Lycanthropy-Curse"

/**
 * LF_EFFECT_KEY_PASSIVE_SPECIALS:
 *
 * Special: the player's passive career specials (always present).
 */
#define LF_EFFECT_KEY_PASSIVE_SPECIALS "Passive-Specials"

/* --- registration --- */

/**
 * lf_effects_register_builtin:
 * @registry: the registry
 *
 * Registers every built-in effect (owner "builtin"), school by school in
 * the order of the functions below.  A registration failure is a
 * programming error (g_critical()).
 */
void
lf_effects_register_builtin(LfEffectRegistry *registry);

/**
 * lf_effects_register_destruction:
 * @registry: the registry
 *
 * DFU Effects/Destruction: continuous damage, damage, disintegrate,
 * drains and transfers (U5.2a; Damage-Health from the contract).
 */
void
lf_effects_register_destruction(LfEffectRegistry *registry);

/**
 * lf_effects_register_restoration:
 * @registry: the registry
 *
 * DFU Effects/Restoration: cures, fortify, free action, heals,
 * regenerate, spell absorption (U5.2a; Heal-Health from the contract).
 */
void
lf_effects_register_restoration(LfEffectRegistry *registry);

/**
 * lf_effects_register_alteration:
 * @registry: the registry
 *
 * DFU Effects/Alteration: climbing, elemental resistance, jumping,
 * paralyze, shield, slowfall, water breathing (U5.2b).
 */
void
lf_effects_register_alteration(LfEffectRegistry *registry);

/**
 * lf_effects_register_illusion:
 * @registry: the registry
 *
 * DFU Effects/Illusion: chameleon, invisibility, shadow, light, mage
 * light, morph self (U5.2b).
 */
void
lf_effects_register_illusion(LfEffectRegistry *registry);

/**
 * lf_effects_register_mysticism:
 * @registry: the registry
 *
 * DFU Effects/Mysticism: comprehend languages, create item, dispels,
 * lock, open, silence, soul trap, teleport (U5.2b).
 */
void
lf_effects_register_mysticism(LfEffectRegistry *registry);

/**
 * lf_effects_register_thaumaturgy:
 * @registry: the registry
 *
 * DFU Effects/Thaumaturgy: charm, detects, identify, levitate, pacify,
 * spell reflection, spell resistance, water walking (U5.2b).
 */
void
lf_effects_register_thaumaturgy(LfEffectRegistry *registry);

/**
 * lf_effects_register_enchanting:
 * @registry: the registry
 *
 * DFU Effects/Enchanting: the item enchantment payloads (U5.2c).
 */
void
lf_effects_register_enchanting(LfEffectRegistry *registry);

/**
 * lf_effects_register_special:
 * @registry: the registry
 *
 * DFU Effects/Special: artifacts' powers, vampirism and lycanthropy,
 * passive specials, racial override (U5.2c).
 */
void
lf_effects_register_special(LfEffectRegistry *registry);

/**
 * lf_effects_register_diseases:
 * @registry: the registry
 *
 * DFU Effects/Diseases: the 17 classic diseases and the vampirism and
 * lycanthropy infections (U5.2c).
 */
void
lf_effects_register_diseases(LfEffectRegistry *registry);

/**
 * lf_effects_register_poisons:
 * @registry: the registry
 *
 * DFU Effects/Poisons: the 12 classic poisons as variants of one type
 * (U5.2c).
 */
void
lf_effects_register_poisons(LfEffectRegistry *registry);

/* --- session wiring (U5.2c) --- */

/**
 * lf_effects_attach:
 * @session: the session
 *
 * Connects the effects that react to the game rather than to magic
 * rounds: monster hits that infect the player with diseases and poisons
 * (DFU `FormulaHelper.OnMonsterHit` / `InflictDisease` / `InflictPoison`,
 * from the %LF_HOOK_DAMAGE hook's attacker), poisoned weapons, and the
 * vampire's sunlight and holy place damage.  The session calls it once
 * after creating the magic system; the handlers (owner
 * "builtin-effects") look the player up at every event, so they follow
 * the session's player across new games and loads.  The sunlight and
 * holy place damage is Passive-Specials' (the player always carries it).
 */
void
lf_effects_attach(LfSession *session);

/* --- special state (U5.2c) --- */

/**
 * lf_effects_get_lycanthropy_type:
 * @manager: an #LfEffectManager
 *
 * DFU `LycanthropyType()`.
 *
 * Returns: the host's lycanthropy, %LF_LYCANTHROPY_NONE without one
 */
LfLycanthropy
lf_effects_get_lycanthropy_type(LfEffectManager *manager);

/**
 * lf_effects_is_transformed_lycanthrope:
 * @manager: an #LfEffectManager
 *
 * Returns: %TRUE while the host is in beast form
 */
gboolean
lf_effects_is_transformed_lycanthrope(LfEffectManager *manager);

/**
 * lf_effects_end_vampirism:
 * @manager: an #LfEffectManager
 *
 * DFU `EndVampirism`: cures the curse.
 *
 * Returns: %TRUE when the host was a vampire
 */
gboolean
lf_effects_end_vampirism(LfEffectManager *manager);

/**
 * lf_effects_end_lycanthropy:
 * @manager: an #LfEffectManager
 *
 * DFU `EndLycanthropy`: cures the curse.
 *
 * Returns: %TRUE when the host was a lycanthrope
 */
gboolean
lf_effects_end_lycanthropy(LfEffectManager *manager);

G_END_DECLS

#endif /* LF_EFFECTS_H */

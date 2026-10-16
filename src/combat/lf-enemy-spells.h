/*
 * lf-enemy-spells.h - enemies that cast spells
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0); implemented by U5.3 (m5-casting), following
 * Daggerfall Unity's EnemyEntity.SetEnemySpells, EnemyAttack's spell
 * casting and EnemySenses' CanCastRangedSpell / CanCastTouchSpell (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop).  The per-monster
 * spell lists are numbers DFU took from FALL.EXE; U5.3 keeps them in
 * data/tables/enemy-spells.yaml with their provenance.  See
 * docs/design/m5-contract.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ENEMY_SPELLS_H
#define LF_ENEMY_SPELLS_H

#include <glib-object.h>

#include "lf-types.h"
#include "magic/lf-effect-bundle.h"

G_BEGIN_DECLS

/**
 * lf_enemy_spells_assign:
 * @enemy: an enemy
 * @magic: the session's magic system (standard spells)
 * @error: return location for a #GError
 *
 * DFU `EnemyEntity.SetEnemySpells`: fills the enemy's spellbook
 * (lf_entity_get_spellbook()) with its monster's or class's SPELLS.STD
 * spells, and gives spellcasting class enemies magicka.  Called once for
 * a newly spawned enemy (the session's entity-spawned handler).
 *
 * Spells missing from the user's SPELLS.STD (or not convertible) are
 * skipped.
 *
 * Returns: %TRUE on success (an enemy without spells succeeds)
 */
gboolean
lf_enemy_spells_assign(
	LfEnemy  *enemy,
	LfMagic  *magic,
	GError  **error
);

/**
 * lf_enemy_spells_choose:
 * @enemy: an enemy
 * @target: its target
 * @distance: metres between them
 * @random: the random source
 *
 * DFU EnemyAttack / EnemySenses: a random spell of the spellbook the
 * enemy can use now (a touch spell within touch range, a ranged spell
 * with a clear line, a caster-only spell when it benefits), with at
 * least 1 magicka left.
 *
 * Within melee reach the candidates are touch spells and caster-only
 * spells (with `enhancements.enhanced-combat-ai`: touch and area around
 * caster), between 6 and 51.2 m single and area at range spells.  A
 * spell whose effects the target (the caster, for caster-only spells)
 * already carries is not chosen.
 *
 * Returns: (transfer none) (nullable): the spell, %NULL for none
 */
LfEffectBundleSettings *
lf_enemy_spells_choose(
	LfEnemy  *enemy,
	LfEntity *target,
	gfloat    distance,
	LfRandom *random
);

/**
 * lf_enemy_spells_try_cast:
 * @enemy: an enemy
 * @session: the session
 * @target: its target
 * @error: return location for a #GError
 *
 * The AI's entry point (#LfEnemyAi calls it when its attack state allows
 * a spell): chooses a spell, makes it the enemy's ready spell (no cost
 * check, as classic) and casts it (lf_effect_manager_cast_ready_spell(),
 * which releases at once for enemies).
 *
 * Returns: %TRUE when a spell was cast; %FALSE without error when there
 *   was nothing to cast
 */
gboolean
lf_enemy_spells_try_cast(
	LfEnemy    *enemy,
	LfSession  *session,
	LfEntity   *target,
	GError    **error
);

G_END_DECLS

#endif /* LF_ENEMY_SPELLS_H */

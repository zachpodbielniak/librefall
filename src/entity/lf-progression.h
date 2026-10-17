/*
 * lf-progression.h - skill advancement, levels, fatigue and encumbrance
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); implemented by U4.3 (m4-progression), porting
 * Daggerfall Unity's PlayerEntity (skill checks, level ups, fatigue),
 * FormulaHelper and PlayerSpeedChanger (encumbrance) (MIT).  See
 * docs/design/m4-contract.org and docs/entity/progression.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PROGRESSION_H
#define LF_PROGRESSION_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"
#include "mastery/lf-mastery-rules.h"

G_BEGIN_DECLS

/**
 * LF_PROGRESSION_SKILL_CHECK_MINUTES:
 *
 * Game minutes between two skill advancement checks (Daggerfall Unity
 * PlayerEntity: every 6 hours of game time, and on every rest).
 */
#define LF_PROGRESSION_SKILL_CHECK_MINUTES (360)

/**
 * LF_PROGRESSION_BONUS_POINTS_MIN:
 *
 * Fewest attribute bonus points a level up gives (a roll of
 * #LF_PROGRESSION_BONUS_POINTS_MIN .. #LF_PROGRESSION_BONUS_POINTS_MAX).
 */
#define LF_PROGRESSION_BONUS_POINTS_MIN (4)

/**
 * LF_PROGRESSION_BONUS_POINTS_MAX:
 *
 * Most attribute bonus points a level up gives.
 */
#define LF_PROGRESSION_BONUS_POINTS_MAX (6)

#define LF_TYPE_PROGRESSION (lf_progression_get_type())
G_DECLARE_FINAL_TYPE(LfProgression, lf_progression, LF, PROGRESSION, GObject)

/**
 * lf_progression_new:
 * @config: the configuration
 * @hooks: the hook bus (%LF_HOOK_LEVEL_UP is the player's own)
 *
 * The player's progression rules, owned and stepped by the session
 * (lf_session_get_progression()).  GPU-free and deterministic: every
 * roll draws from the session's #LfRandom.
 *
 * Returns: (transfer full): a new #LfProgression without a player
 */
LfProgression *
lf_progression_new(
	LfConfig  *config,
	LfHookBus *hooks
);

/**
 * lf_progression_set_player:
 * @self: an #LfProgression
 * @player: (nullable): the player it follows (held weakly; the session
 *   calls this whenever the player entity is replaced)
 */
void
lf_progression_set_player(
	LfProgression *self,
	LfPlayer      *player
);

/**
 * lf_progression_get_player:
 * @self: an #LfProgression
 *
 * Returns: (transfer none) (nullable): the player
 */
LfPlayer *
lf_progression_get_player(LfProgression *self);

/**
 * lf_progression_step:
 * @self: an #LfProgression
 * @session: the session
 * @dt: simulated seconds of this tick
 *
 * One tick after the motor moved: level ups other code made
 * (lf_player_raise_skills() called directly) become pending bonus
 * points; movement skills are tallied (lf_player_tally_skill(): running every
 * quarter second of running, jumping once per jump, stealth once per
 * game minute while sneaking with a hostile enemy within
 * %LF_REST_ENEMY_RANGE; climbing and swimming once the motor can climb
 * and swim); fatigue drains once per game minute as Daggerfall Unity
 * does (11, 88 while running, 11 more per jump; Athleticism 10% less;
 * none in god mode); at 0 fatigue the player collapses (an hour passes
 * with the vitals of an hour of rest, or death with enemies near); a
 * skill check runs every %LF_PROGRESSION_SKILL_CHECK_MINUTES game
 * minutes (skills rise only there and after rests, as in Daggerfall
 * Unity); the motor's Speed attribute follows the player's live Speed
 * scaled by lf_progression_get_speed_scale().  Does nothing for a dead
 * player or while resting (#LfRest recovers instead).
 */
void
lf_progression_step(
	LfProgression *self,
	LfSession     *session,
	gdouble        dt
);

/**
 * lf_progression_check_skills:
 * @self: an #LfProgression
 * @random: the random source
 *
 * Daggerfall Unity's RaiseSkills and CheckForLevelUp, now (the step
 * and rests gate it by time): skills whose tallies, scaled by the
 * player's reflexes, reached their threshold gain a point
 * (lf_player_raise_skills()), the level follows the level-up skill sum (the
 * health roll and %LF_HOOK_LEVEL_UP come from #LfPlayer), and every level
 * gained since the last look rolls %LF_PROGRESSION_BONUS_POINTS_MIN ..
 * %LF_PROGRESSION_BONUS_POINTS_MAX attribute bonus points (pending until
 * the character sheet spends them) and emits #LfProgression::level-up.
 *
 * Returns: %TRUE when the player gained at least one level
 */
gboolean
lf_progression_check_skills(
	LfProgression *self,
	LfRandom      *random
);

/**
 * lf_progression_get_bonus_points:
 * @self: an #LfProgression
 *
 * Returns: attribute bonus points of level ups not yet spent
 */
gint
lf_progression_get_bonus_points(LfProgression *self);

/**
 * lf_progression_add_bonus_points:
 * @self: an #LfProgression
 * @points: attribute bonus points to add (> 0)
 *
 * Adds pending bonus points without a level up (the Oghma Infinium,
 * special lane; DFU's character sheet bonus pool).  The pool is capped
 * as a saved one is.
 *
 * Returns: the pending points afterwards
 */
gint
lf_progression_add_bonus_points(
	LfProgression *self,
	gint           points
);

/**
 * lf_progression_spend_bonus_points:
 * @self: an #LfProgression
 * @deltas: (array fixed-size=8): points to add per #LfAttribute (each
 *   >= 0, at most to the attribute maximum)
 * @error: return location for a #GError
 *
 * Spends pending bonus points (the character sheet's level-up mode).
 * Nothing changes unless every delta is valid and the sum does not
 * exceed lf_progression_get_bonus_points().  When every attribute is at
 * the maximum afterwards the rest of the pool is dropped (Daggerfall
 * Unity lets the sheet close then).
 *
 * Returns: %TRUE when spent; %FALSE with %LF_ERROR_INVALID_DATA
 */
gboolean
lf_progression_spend_bonus_points(
	LfProgression  *self,
	const gint     *deltas,
	GError        **error
);

/**
 * lf_progression_get_encumbrance_ratio:
 * @self: an #LfProgression
 *
 * Returns: carried weight divided by the carrying capacity (Daggerfall
 *   Unity: strength x 1.5 kg); above 1 the player is over-encumbered
 */
gdouble
lf_progression_get_encumbrance_ratio(LfProgression *self);

/**
 * lf_progression_get_speed_scale:
 * @self: an #LfProgression
 *
 * Within the carrying capacity the player moves freely (Daggerfall
 * Unity has no slowdown there); over it the factor falls linearly from 1
 * to 0 at twice the capacity.  A dead or exhausted (0 fatigue) player
 * gets 0.  lf_progression_step() applies it through the motor's Speed
 * attribute (lf_player_motor_set_speed_attribute()), whose floor of 1
 * keeps the slowest walk at about two thirds of an average walk.
 *
 * Returns: the factor the motor's walk and run speeds take from
 *   encumbrance and exhaustion (1 unencumbered, 0 cannot move;
 *   Daggerfall Unity's PlayerSpeedChanger)
 */
gdouble
lf_progression_get_speed_scale(LfProgression *self);

/**
 * lf_progression_recover:
 * @self: an #LfProgression
 * @minutes: game minutes passed
 * @resting: %TRUE for resting (FormulaHelper recovery rates), %FALSE
 *   for loitering (no recovery)
 *
 * Recovers health, fatigue and magicka for @minutes of rest (the rest
 * window's TickVitals per hour, pro rata otherwise: FormulaHelper's
 * health rate with the career's rapid healing, an eighth of the maximum
 * fatigue and spell points, none for careers without spell point
 * regeneration) and tallies Medical once per full hour; called by
 * #LfRest for every hour it passes and by an exhaustion collapse.
 */
void
lf_progression_recover(
	LfProgression *self,
	gint           minutes,
	gboolean       resting
);

/**
 * lf_progression_save_state:
 * @self: an #LfProgression
 *
 * Returns: (transfer full): the progression's state (`a{sv}`:
 *   "bonus-points" (i), "known-level" (i, the last level rewarded),
 *   "last-check" (x, classic minutes of the last skill check, -1 none),
 *   "run-timer" (d))
 */
GVariant *
lf_progression_save_state(LfProgression *self);

/**
 * lf_progression_restore_state:
 * @self: an #LfProgression
 * @state: a state lf_progression_save_state() wrote
 * @error: return location for a #GError
 *
 * Validates everything before changing anything; every key is optional
 * (older saves load with nothing pending), present keys must have their
 * type and range.
 *
 * Returns: %TRUE when restored
 */
gboolean
lf_progression_restore_state(
	LfProgression  *self,
	GVariant       *state,
	GError        **error
);

/**
 * lf_progression_set_softcap:
 * @self: an #LfProgression
 * @softcap: whether career skills climb past 100 (M11, U11.4)
 *
 * Applied to the player followed now and to every later one
 * (lf_player_set_softcap()).  #LfMastery sets it from
 * `progression.softcap`.
 */
void
lf_progression_set_softcap(
	LfProgression *self,
	gboolean       softcap
);

/**
 * lf_progression_get_softcap:
 * @self: an #LfProgression
 *
 * Returns: whether career skills climb past 100
 */
gboolean
lf_progression_get_softcap(LfProgression *self);

/**
 * lf_progression_set_leveling:
 * @self: an #LfProgression
 * @mode: the character's leveling mode (M11, U11.4)
 *
 * Applied to the player followed now and to every later one
 * (lf_player_set_leveling()).  In the remastered mode every level up
 * first adds the attributes' bonus points (lf_remastered_attribute_bonus()
 * of lf_player_take_attribute_gains()) at once, then gives
 * %LF_REMASTERED_LEVEL_POINTS pending points of which each attribute
 * may take at most %LF_REMASTERED_MAX_PER_ATTRIBUTE
 * (lf_progression_get_attribute_allowance()).  Changing the mode drops
 * the allowances.  #LfMastery keeps the mode in its save section.
 */
void
lf_progression_set_leveling(
	LfProgression  *self,
	LfLevelingMode  mode
);

/**
 * lf_progression_get_leveling:
 * @self: an #LfProgression
 *
 * Returns: the leveling mode
 */
LfLevelingMode
lf_progression_get_leveling(LfProgression *self);

/**
 * lf_progression_get_attribute_allowance:
 * @self: an #LfProgression
 * @attribute: an attribute
 *
 * Returns: the pending points @attribute may still take (remastered:
 *   its allowance; classic: every pending point)
 */
gint
lf_progression_get_attribute_allowance(
	LfProgression *self,
	LfAttribute    attribute
);

/**
 * lf_progression_set_attribute_allowance:
 * @self: an #LfProgression
 * @attribute: an attribute
 * @points: the remastered allowance (clamped to 0 .. 100)
 *
 * Restores an allowance (#LfMastery's save section).
 */
void
lf_progression_set_attribute_allowance(
	LfProgression *self,
	LfAttribute    attribute,
	gint           points
);

/**
 * LfProgression::level-up:
 * @progression: the #LfProgression
 * @level: the new level
 * @bonus_points: attribute bonus points pending now
 *
 * The player gained a level (after %LF_HOOK_LEVEL_UP); the presentation
 * shows the classic level-up message and opens the character sheet.
 */

G_END_DECLS

#endif /* LF_PROGRESSION_H */

/*
 * lf-player.h - the player character
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.3 (entities).  Ports the parts of
 * Daggerfall Unity's PlayerEntity (MIT) M3 needs: the quick-start
 * character of StartGameBehaviour, skill tallies and level-ups, god
 * mode, the readied weapon.  See docs/entity/player.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PLAYER_H
#define LF_PLAYER_H

#include <glib-object.h>

#include "lf-types.h"
#include "entity/lf-entity.h"
#include "mastery/lf-mastery-rules.h"

G_BEGIN_DECLS

#define LF_TYPE_PLAYER (lf_player_get_type())

G_DECLARE_FINAL_TYPE(LfPlayer, lf_player, LF, PLAYER, LfEntity)

/**
 * LfPlayer:
 *
 * The player's #LfEntity (kind %LF_ENTITY_KIND_PLAYER, load id
 * %LF_ENTITY_PLAYER_LOAD_ID, team %LF_MOBILE_TEAM_PLAYER_ALLY).  The
 * session owns it (lf_session_get_player()) and copies the motor's feet
 * and the look yaw into it every tick; the motor's Speed attribute
 * follows the player's Speed.
 *
 * Level-ups: lf_player_tally_skill() only counts uses (Daggerfall
 * Unity's TallySkill).  lf_player_raise_skills() is RaiseSkills: a skill
 * whose uses, scaled by the player's reflexes
 * (lf_formulas_reflexes_skill_uses()), reach
 * lf_formulas_skill_uses_for_advancement() gains a point, and when
 * lf_formulas_player_level() of the level-up skill sums exceeds the
 * level the player levels up: health grows by
 * lf_formulas_hit_points_per_level_up() and %LF_HOOK_LEVEL_UP fires
 * ("level", "previous-level", "health-gained"; subject: the player).
 * #LfProgression runs it every six game hours and after rests.
 */

/**
 * lf_player_new:
 * @name: the character name
 * @career: (nullable): the class; %NULL gives every attribute 50 and
 *   no skills
 *
 * Returns: (transfer full): a level 1 player
 */
LfPlayer *
lf_player_new(
	const gchar *name,
	LfCareer    *career
);

/**
 * lf_player_new_quick:
 * @name: the character name
 * @career: the quick-start class (`start.quick-class` resolved through
 *   lf_class_file_find_class())
 * @templates: (nullable): item templates for the starting equipment
 * @random: the random source (starting health and gold)
 *
 * Daggerfall Unity's quick-start character (StartGameBehaviour with
 * `StartMethods.NewCharacter` defaults): the class attributes, skills
 * from the class, rolled maximum health, starting gold, and the class's
 * starting weapon and clothes (DFU `ItemHelper.AssignStartingGear`)
 * when @templates is given.
 *
 * Returns: (transfer full): the player
 */
LfPlayer *
lf_player_new_quick(
	const gchar         *name,
	LfCareer            *career,
	LfItemTemplateTable *templates,
	LfRandom            *random
);

/**
 * lf_player_get_god_mode:
 * @self: an #LfPlayer
 *
 * Returns: %TRUE when hits apply no damage (`debug.god-mode`)
 */
gboolean
lf_player_get_god_mode(LfPlayer *self);

/**
 * lf_player_set_god_mode:
 * @self: an #LfPlayer
 * @god_mode: %TRUE for no damage
 */
void
lf_player_set_god_mode(
	LfPlayer *self,
	gboolean  god_mode
);

/**
 * lf_player_is_weapon_ready:
 * @self: an #LfPlayer
 *
 * Returns: %TRUE while the weapon is drawn (the `ready-weapon` action
 *   toggles it; attacks need it drawn)
 */
gboolean
lf_player_is_weapon_ready(LfPlayer *self);

/**
 * lf_player_set_weapon_ready:
 * @self: an #LfPlayer
 * @ready: draw or sheathe
 */
void
lf_player_set_weapon_ready(
	LfPlayer *self,
	gboolean  ready
);

/**
 * lf_player_tally_skill:
 * @self: an #LfPlayer
 * @skill: a skill that was used
 * @amount: uses to add (DFU `TallySkill`; the count stays within 0 ..
 *   20000)
 *
 * Counts uses only; the skill rises at the next lf_player_raise_skills().
 */
void
lf_player_tally_skill(
	LfPlayer *self,
	LfSkill   skill,
	gint      amount
);

/**
 * lf_player_raise_skills:
 * @self: an #LfPlayer
 * @random: the random source (level-up health)
 *
 * Daggerfall Unity's RaiseSkills and CheckForLevelUp, ungated (the
 * caller keeps the six-hour rhythm): every skill whose tallied uses,
 * scaled by the reflexes (lf_formulas_reflexes_skill_uses()), reach its
 * threshold gains a point and its tally restarts (a second primary skill
 * cannot pass 95 while one is mastered); then the level follows the
 * level-up skill sum.
 *
 * M11 (U11.4): the skills are the permanent values
 * (lf_entity_get_base_skill()).  With lf_player_set_softcap() the 95 lock
 * is lifted and a career skill at 100 or more keeps rising to
 * %LF_SKILL_HARD_CAP: every check banks its scaled uses against the
 * point's cost (the classic threshold times
 * lf_skill_softcap_cost_multiplier()) and a point is gained whenever the
 * bank reaches a whole point (lf_player_get_skill_progress()).  Every
 * point gained counts towards lf_player_get_skill_gains() and its
 * governing attribute's gains; in the remastered leveling
 * (lf_player_set_leveling()) the level is
 * lf_remastered_level_for_gains() instead of the level-up skill sum.
 *
 * Returns: %TRUE when the player gained a level
 */
gboolean
lf_player_raise_skills(
	LfPlayer *self,
	LfRandom *random
);

/**
 * lf_player_get_skill_uses:
 * @self: an #LfPlayer
 * @skill: a skill
 *
 * Returns: uses counted towards the skill's next point
 */
gint
lf_player_get_skill_uses(
	LfPlayer *self,
	LfSkill   skill
);

/**
 * lf_player_get_skill_uses_needed:
 * @self: an #LfPlayer
 * @skill: a skill
 *
 * Returns: the uses (scaled by the reflexes) the skill's next point
 *   needs at its value and the player's level
 *   (lf_formulas_skill_uses_for_advancement() with the skill's and the
 *   career's multipliers)
 */
gint
lf_player_get_skill_uses_needed(
	LfPlayer *self,
	LfSkill   skill
);

/**
 * lf_player_get_scaled_skill_uses:
 * @self: an #LfPlayer
 * @skill: a skill
 *
 * Returns: the uses counted towards the next point as the skill check
 *   sees them (lf_formulas_reflexes_skill_uses())
 */
gint
lf_player_get_scaled_skill_uses(
	LfPlayer *self,
	LfSkill   skill
);

/**
 * lf_player_can_raise_skill:
 * @self: an #LfPlayer
 * @skill: a skill
 *
 * Returns: %FALSE when the skill is at 100, or at 95 while a primary
 *   skill is mastered (the skill checks then raise it no further); with
 *   the softcap a career skill rises to %LF_SKILL_HARD_CAP and the 95
 *   lock is lifted
 */
gboolean
lf_player_can_raise_skill(
	LfPlayer *self,
	LfSkill   skill
);

/**
 * lf_player_set_softcap:
 * @self: an #LfPlayer
 * @softcap: whether career skills climb past 100 (M11)
 *
 * Not saved with the player: #LfProgression applies
 * `progression.softcap` to every player it follows.
 */
void
lf_player_set_softcap(
	LfPlayer *self,
	gboolean  softcap
);

/**
 * lf_player_get_softcap:
 * @self: an #LfPlayer
 *
 * Returns: whether career skills climb past 100
 */
gboolean
lf_player_get_softcap(LfPlayer *self);

/**
 * lf_player_set_leveling:
 * @self: an #LfPlayer
 * @mode: how the level follows the skills (M11)
 *
 * Not saved with the player: #LfMastery keeps the character's mode in
 * its save section and #LfProgression applies it.
 */
void
lf_player_set_leveling(
	LfPlayer       *self,
	LfLevelingMode  mode
);

/**
 * lf_player_get_leveling:
 * @self: an #LfPlayer
 *
 * Returns: the leveling mode
 */
LfLevelingMode
lf_player_get_leveling(LfPlayer *self);

/**
 * lf_player_get_skill_progress:
 * @self: an #LfPlayer
 * @skill: a skill
 *
 * Returns: the fraction of the next point past 100 the skill checks
 *   banked (0.0 .. < 1.0; 0 below 100)
 */
gdouble
lf_player_get_skill_progress(
	LfPlayer *self,
	LfSkill   skill
);

/**
 * lf_player_get_skill_gains:
 * @self: an #LfPlayer
 *
 * Returns: skill points the skill checks raised since the character was
 *   created (M11; saved; 0 for characters of older saves)
 */
gint
lf_player_get_skill_gains(LfPlayer *self);

/**
 * lf_player_get_attribute_gains:
 * @self: an #LfPlayer
 * @attribute: an attribute
 *
 * Returns: skill points the skills @attribute governs gained since the
 *   last lf_player_take_attribute_gains()
 */
gint
lf_player_get_attribute_gains(
	LfPlayer    *self,
	LfAttribute  attribute
);

/**
 * lf_player_take_attribute_gains:
 * @self: an #LfPlayer
 * @out_gains: (array fixed-size=8) (out caller-allocates): the gains per
 *   #LfAttribute
 *
 * Reads the attributes' gains and starts them again from 0 (the
 * remastered level up).
 */
void
lf_player_take_attribute_gains(
	LfPlayer *self,
	gint     *out_gains
);

/**
 * lf_player_get_level_up_skill_sum:
 * @self: an #LfPlayer
 *
 * Returns: the current level-up skill sum (Daggerfall Unity's
 *   PlayerEntity.SetCurrentLevelUpSkillSum: every primary skill, the
 *   major skills without the lowest, the highest minor skill; 0 without
 *   a career)
 */
gint
lf_player_get_level_up_skill_sum(LfPlayer *self);

/**
 * lf_player_get_encumbrance:
 * @self: an #LfPlayer
 *
 * Returns: carried weight in kilograms (items with no encumbrance and
 *   gold by the classic rule: 400 pieces per kilogram)
 */
gdouble
lf_player_get_encumbrance(LfPlayer *self);

/* ------------------------------------------------------------------ */
/* M4 contract (U4.0): the character creation record on the player     */

/**
 * lf_player_get_race:
 * @self: an #LfPlayer
 *
 * Returns: the player's race (%LF_RACE_BRETON for quick-start
 *   characters, %LF_RACE_NONE before anything set one)
 */
LfRace
lf_player_get_race(LfPlayer *self);

/**
 * lf_player_set_race:
 * @self: an #LfPlayer
 * @race: a race
 */
void
lf_player_set_race(
	LfPlayer *self,
	LfRace    race
);

/**
 * lf_player_get_face_index:
 * @self: an #LfPlayer
 *
 * Returns: the chosen face (0 .. 9; FACES.CIF / the race's head CIF
 *   record), 0 by default
 */
gint
lf_player_get_face_index(LfPlayer *self);

/**
 * lf_player_set_face_index:
 * @self: an #LfPlayer
 * @face_index: a face, 0 .. 9
 */
void
lf_player_set_face_index(
	LfPlayer *self,
	gint      face_index
);

/**
 * lf_player_get_reflexes:
 * @self: an #LfPlayer
 *
 * Returns: the reflexes chosen in character creation
 *   (%LF_REFLEXES_AVERAGE by default)
 */
LfReflexes
lf_player_get_reflexes(LfPlayer *self);

/**
 * lf_player_set_reflexes:
 * @self: an #LfPlayer
 * @reflexes: the reflexes
 */
void
lf_player_set_reflexes(
	LfPlayer   *self,
	LfReflexes  reflexes
);

/**
 * lf_player_get_reputation:
 * @self: an #LfPlayer
 * @group: a social group
 *
 * Returns: the player's reputation with @group (0 by default; custom
 *   classes and biography answers change it)
 */
gint
lf_player_get_reputation(
	LfPlayer      *self,
	LfSocialGroup  group
);

/**
 * lf_player_set_reputation:
 * @self: an #LfPlayer
 * @group: a social group
 * @value: the reputation (clamped to -100 .. 100)
 */
void
lf_player_set_reputation(
	LfPlayer      *self,
	LfSocialGroup  group,
	gint           value
);

/**
 * lf_player_get_biography_modifier:
 * @self: an #LfPlayer
 * @modifier: which modifier
 *
 * Returns: the lasting modifier biography answers gave (0 by default)
 */
gint
lf_player_get_biography_modifier(
	LfPlayer            *self,
	LfBiographyModifier  modifier
);

/**
 * lf_player_set_biography_modifier:
 * @self: an #LfPlayer
 * @modifier: which modifier
 * @value: the modifier
 */
void
lf_player_set_biography_modifier(
	LfPlayer            *self,
	LfBiographyModifier  modifier,
	gint                 value
);

/**
 * lf_player_get_starting_level_up_skill_sum:
 * @self: an #LfPlayer
 *
 * Returns: the level-up skill sum the character started with (Daggerfall
 *   Unity's `startingLevelUpSkillSum`); levels follow how far the
 *   current sum grew past it
 */
gint
lf_player_get_starting_level_up_skill_sum(LfPlayer *self);

/**
 * lf_player_set_starting_level_up_skill_sum:
 * @self: an #LfPlayer
 * @sum: the starting sum
 *
 * Character creation sets it once the skills are final (bonus skill
 * points included); lf_player_new() sets it from the career's skills.
 */
void
lf_player_set_starting_level_up_skill_sum(
	LfPlayer *self,
	gint      sum
);

/* --- M11 (U11.5): the weight of gold --- */

/**
 * lf_player_set_gold_per_kilogram:
 * @self: an #LfPlayer
 * @pieces: gold pieces per kilogram of lf_player_get_encumbrance()
 *   (classic 400; at least 1)
 *
 * `wallet.gold-per-kilogram` (docs/combat/feel.org).
 */
void
lf_player_set_gold_per_kilogram(
	LfPlayer *self,
	gint      pieces
);

/**
 * lf_player_get_gold_per_kilogram:
 * @self: an #LfPlayer
 *
 * Returns: gold pieces per kilogram (400 unless set)
 */
gint
lf_player_get_gold_per_kilogram(LfPlayer *self);

G_END_DECLS

#endif /* LF_PLAYER_H */

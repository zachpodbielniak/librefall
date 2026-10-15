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
 * Level-ups: lf_player_tally_skill() counts uses; a skill whose uses
 * reach lf_formulas_skill_uses_for_advancement() gains a point, and when
 * lf_formulas_player_level() of the level-up skill sums exceeds the
 * level the player levels up: health grows by
 * lf_formulas_hit_points_per_level_up() and %LF_HOOK_LEVEL_UP fires
 * ("level", "previous-level", "health-gained"; subject: the player).
 * Daggerfall Unity's rest-to-level-up flow arrives with resting in M4.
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
 * @amount: uses to add (DFU `TallySkill`)
 * @random: the random source (level-up health)
 *
 * Counts uses and advances skills and the level as described above.
 *
 * Returns: %TRUE when the player gained a level
 */
gboolean
lf_player_tally_skill(
	LfPlayer *self,
	LfSkill   skill,
	gint      amount,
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

G_END_DECLS

#endif /* LF_PLAYER_H */

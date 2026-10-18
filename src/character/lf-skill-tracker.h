/*
 * lf-skill-tracker.h - the skills tracker's model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.5.  Every skill of the player with its progress to the
 * next point as Daggerfall's skill advancement counts it (the tallied
 * uses scaled by the reflexes against the uses the next point needs at
 * the skill's value and the player's level), its place in the career
 * (primary, major, minor, miscellaneous) and whether it counts towards
 * the next level now; the level's own progress; the recent gains (the
 * last points the skill checks gave, %LF_HOOK_SKILL_RAISED).  See
 * docs/ui/character-windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SKILL_TRACKER_H
#define LF_SKILL_TRACKER_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_SKILL_TRACKER_SAVE_SECTION:
 *
 * The save section of the recent gains (version 1).
 */
#define LF_SKILL_TRACKER_SAVE_SECTION "skill-gains"

/**
 * LF_SKILL_TRACKER_RECENT_GAINS:
 *
 * How many recent gains the tracker keeps.
 */
#define LF_SKILL_TRACKER_RECENT_GAINS (12)

#define LF_TYPE_SKILL_PROGRESS (lf_skill_progress_get_type())

/**
 * LfSkillProgress:
 * @skill: the skill
 * @name: its name ("Short Blade")
 * @group: its place in the career
 * @value: its value (0 .. 100)
 * @uses: the uses counted towards the next point, scaled by the
 *   reflexes as the skill check scales them
 * @needed: the uses the next point needs
 * @fraction: @uses / @needed, 0.0 .. 1.0 (1.0 once maxed)
 * @maxed: the skill checks raise it no further (100, or 95 while a
 *   primary skill is mastered)
 * @levels: it counts in the level-up skill sum now (the primary skills,
 *   the major skills but the lowest, the highest minor skill)
 * @recent: points it gained among the recent gains
 * @base: its permanent value (M11: up to 200 with the softcap; @value is
 *   the live, effective one)
 * @past_cap: it climbs past 100 now (M11: `progression.softcap` and a
 *   career skill); past 100 @fraction includes the banked progress
 * @title: (nullable): the softcap milestone's title it holds ("Expert"
 *   .. "Legend", lf_skill_softcap_title()), static
 *
 * One row of the skills tracker.  A boxed type.
 */
typedef struct {
	LfSkill       skill;
	gchar        *name;
	LfSkillGroup  group;
	gint          value;
	gint          uses;
	gint          needed;
	gdouble       fraction;
	gboolean      maxed;
	gboolean      levels;
	gint          recent;
	gint          base;
	gboolean      past_cap;
	const gchar  *title;
} LfSkillProgress;

GType
lf_skill_progress_get_type(void) G_GNUC_CONST;

/**
 * lf_skill_progress_copy:
 * @progress: a row
 *
 * Returns: (transfer full): a copy
 */
LfSkillProgress *
lf_skill_progress_copy(const LfSkillProgress *progress);

/**
 * lf_skill_progress_free:
 * @progress: (nullable): a row
 */
void
lf_skill_progress_free(LfSkillProgress *progress);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSkillProgress, lf_skill_progress_free)

/**
 * lf_skill_progress_new:
 * @player: the player
 * @skill: a skill
 *
 * Returns: (transfer full): the skill's row (@recent 0)
 */
LfSkillProgress *
lf_skill_progress_new(
	LfPlayer *player,
	LfSkill   skill
);

/**
 * lf_skill_progress_collect:
 * @player: the player
 *
 * Returns: (transfer container) (element-type LfSkillProgress): every
 *   skill, primary first, then major, minor and miscellaneous, each
 *   group by name (@recent 0)
 */
GPtrArray *
lf_skill_progress_collect(LfPlayer *player);

/**
 * lf_skill_get_display_name:
 * @skill: a skill
 *
 * Returns: (transfer full): its name, the nick in title case ("Short
 *   Blade", "Hand-to-Hand")
 */
gchar *
lf_skill_get_display_name(LfSkill skill);

/**
 * LfLevelProgress:
 * @level: the player's level
 * @sum: the level-up skill sum now
 * @level_sum: the sum the level was reached at
 * @next_sum: the sum the next level needs
 * @fraction: how far from @level_sum to @next_sum, 0.0 .. 1.0
 *
 * Daggerfall's level from the level-up skill sum: level
 * (sum - starting sum + 28) / 15, so every 15 points of the sum make a
 * level.  In the remastered leveling (M11) @sum is the skill points
 * gained and every %LF_REMASTERED_POINTS_PER_LEVEL make a level.
 */
typedef struct {
	gint    level;
	gint    sum;
	gint    level_sum;
	gint    next_sum;
	gdouble fraction;
} LfLevelProgress;

/**
 * lf_level_progress_get:
 * @player: the player
 * @out: (out caller-allocates): the level's progress
 */
void
lf_level_progress_get(
	LfPlayer        *player,
	LfLevelProgress *out
);

#define LF_TYPE_SKILL_GAIN (lf_skill_gain_get_type())

/**
 * LfSkillGain:
 * @skill: the skill
 * @value: the value it reached
 * @when: the game time it rose at (seconds since year 0,
 *   lf_world_time_to_seconds())
 *
 * One recent gain.  A boxed type.
 */
typedef struct {
	LfSkill  skill;
	gint     value;
	guint64  when;
} LfSkillGain;

GType
lf_skill_gain_get_type(void) G_GNUC_CONST;

/**
 * lf_skill_gain_copy:
 * @gain: a gain
 *
 * Returns: (transfer full): a copy
 */
LfSkillGain *
lf_skill_gain_copy(const LfSkillGain *gain);

/**
 * lf_skill_gain_free:
 * @gain: (nullable): a gain
 */
void
lf_skill_gain_free(LfSkillGain *gain);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSkillGain, lf_skill_gain_free)

#define LF_TYPE_SKILL_TRACKER (lf_skill_tracker_get_type())

G_DECLARE_FINAL_TYPE(LfSkillTracker, lf_skill_tracker, LF, SKILL_TRACKER, GObject)

/**
 * LfSkillTracker:
 *
 * The recent gains of a session's player, attached to the session as
 * object data (lf_skill_tracker_attach()): every %LF_HOOK_SKILL_RAISED
 * of the player is kept (the newest %LF_SKILL_TRACKER_RECENT_GAINS),
 * saved in the section %LF_SKILL_TRACKER_SAVE_SECTION and forgotten by
 * a new game.  Signal #LfSkillTracker::changed after a gain.
 */

/**
 * LfSkillTracker::changed:
 * @self: the tracker
 */

/**
 * lf_skill_tracker_new:
 *
 * Returns: (transfer full): a tracker without gains, not attached
 */
LfSkillTracker *
lf_skill_tracker_new(void);

/**
 * lf_skill_tracker_attach:
 * @session: a session
 *
 * Creates the session's tracker (once), listening to its hooks and
 * saving with it.
 *
 * Returns: (transfer none): the tracker
 */
LfSkillTracker *
lf_skill_tracker_attach(LfSession *session);

/**
 * lf_skill_tracker_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's tracker
 */
LfSkillTracker *
lf_skill_tracker_get_for_session(LfSession *session);

/**
 * lf_skill_tracker_record:
 * @self: an #LfSkillTracker
 * @skill: the skill that rose
 * @value: the value it reached
 * @when: the game time
 *
 * Keeps a gain (the oldest goes past %LF_SKILL_TRACKER_RECENT_GAINS).
 */
void
lf_skill_tracker_record(
	LfSkillTracker *self,
	LfSkill         skill,
	gint            value,
	guint64         when
);

/**
 * lf_skill_tracker_get_gains:
 * @self: an #LfSkillTracker
 *
 * Returns: (transfer container) (element-type LfSkillGain): the recent
 *   gains, newest first
 */
GPtrArray *
lf_skill_tracker_get_gains(LfSkillTracker *self);

/**
 * lf_skill_tracker_count_recent:
 * @self: an #LfSkillTracker
 * @skill: a skill
 *
 * Returns: the points @skill gained among the recent gains
 */
gint
lf_skill_tracker_count_recent(
	LfSkillTracker *self,
	LfSkill         skill
);

/**
 * lf_skill_tracker_collect:
 * @self: (nullable): an #LfSkillTracker
 * @player: the player
 *
 * lf_skill_progress_collect() with each row's @recent filled in.
 *
 * Returns: (transfer container) (element-type LfSkillProgress): the rows
 */
GPtrArray *
lf_skill_tracker_collect(
	LfSkillTracker *self,
	LfPlayer       *player
);

/**
 * lf_skill_tracker_reset:
 * @self: an #LfSkillTracker
 */
void
lf_skill_tracker_reset(LfSkillTracker *self);

/**
 * lf_skill_tracker_save_state:
 * @self: an #LfSkillTracker
 *
 * Returns: (transfer full): the gains as `a(sit)` (skill nick, value,
 *   time), oldest first
 */
GVariant *
lf_skill_tracker_save_state(LfSkillTracker *self);

/**
 * lf_skill_tracker_restore_state:
 * @self: an #LfSkillTracker
 * @state: what lf_skill_tracker_save_state() returned
 * @error: return location for a #GError
 *
 * Unknown skills are skipped; a variant of another type fails with
 * %LF_ERROR_INVALID_DATA and changes nothing.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_skill_tracker_restore_state(
	LfSkillTracker  *self,
	GVariant        *state,
	GError         **error
);

G_END_DECLS

#endif /* LF_SKILL_TRACKER_H */

/*
 * lf-fishing.h - fishing: the cast, the bite's timing act, catches, auto-repeat
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.1 (docs/professions/fishing.org).  One dedicated key
 * (the "fish" action) casts near water; after the line settles a fish
 * bites, the bite is a timing act (reel inside the zone for a sure
 * catch, the perfect band for a better one), and left alone the bite
 * resolves on the fishing skill, so a macro loop of lf.fish.cast() and
 * lf.wait() fishes on its own.  The key also repeats casts (held, or
 * toggled on) until it is pressed again, the player moves, or the cast
 * is cancelled.  Catches come from the professions table by water
 * (river, coast, dungeon water), climate, the hour and the bait, and go
 * to the materials bag with a tier.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FISHING_H
#define LF_FISHING_H

#include <glib-object.h>
#include "lf-types.h"
#include "items/lf-item-tier.h"
#include "professions/lf-timing-act.h"
#include "professions/lf-professions.h"

G_BEGIN_DECLS

/**
 * LfFishingState:
 * @LF_FISHING_STATE_IDLE: no line in the water
 * @LF_FISHING_STATE_CASTING: the line is flying out
 * @LF_FISHING_STATE_WAITING: the line is in, waiting for a bite
 * @LF_FISHING_STATE_BITE: a fish bites: the timing act runs
 * @LF_FISHING_STATE_CAUGHT: the last cast landed a catch
 * @LF_FISHING_STATE_ESCAPED: the last cast's fish got away
 *
 * Where a cast is.  %LF_FISHING_STATE_CAUGHT and _ESCAPED last a moment
 * (the HUD shows them) before idle or the next repeated cast.  The
 * nicks are what lf.fish.state() returns.
 */
typedef enum {
	LF_FISHING_STATE_IDLE,
	LF_FISHING_STATE_CASTING,
	LF_FISHING_STATE_WAITING,
	LF_FISHING_STATE_BITE,
	LF_FISHING_STATE_CAUGHT,
	LF_FISHING_STATE_ESCAPED
} LfFishingState;

GType lf_fishing_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FISHING_STATE (lf_fishing_state_get_type())

/**
 * LfFishingWater:
 * @LF_FISHING_WATER_NONE: no water in reach
 * @LF_FISHING_WATER_RIVER: inland water outside (rivers and lakes)
 * @LF_FISHING_WATER_COAST: the sea's edge outside
 * @LF_FISHING_WATER_DUNGEON: a dungeon's flooded halls
 * @LF_FISHING_WATER_DEEP: the open sea over deep water (M15, with
 *   sea.enabled: the sea's deep or abyss region at the player, from a
 *   ship's helm or deck, or swimming)
 *
 * The water a cast lands in.
 */
typedef enum {
	LF_FISHING_WATER_NONE,
	LF_FISHING_WATER_RIVER,
	LF_FISHING_WATER_COAST,
	LF_FISHING_WATER_DUNGEON,
	LF_FISHING_WATER_DEEP
} LfFishingWater;

GType lf_fishing_water_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FISHING_WATER (lf_fishing_water_get_type())

/**
 * LfFishingRepeat:
 * @LF_FISHING_REPEAT_OFF: one cast per press of the fish key
 * @LF_FISHING_REPEAT_HOLD: cast again after each catch while the key is
 *   held
 * @LF_FISHING_REPEAT_TOGGLE: a press starts casting again and again,
 *   the next press (while no fish bites) stops
 *
 * How the fish key repeats (fishing.repeat).
 */
typedef enum {
	LF_FISHING_REPEAT_OFF,
	LF_FISHING_REPEAT_HOLD,
	LF_FISHING_REPEAT_TOGGLE
} LfFishingRepeat;

GType lf_fishing_repeat_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FISHING_REPEAT (lf_fishing_repeat_get_type())

/**
 * LF_FISHING_RESULT_SECONDS:
 *
 * How long %LF_FISHING_STATE_CAUGHT or _ESCAPED shows before the next
 * repeated cast (or idle).
 */
#define LF_FISHING_RESULT_SECONDS (0.75)

/**
 * LF_FISHING_REACH:
 *
 * How far from the player (engine units) water counts for a cast.
 */
#define LF_FISHING_REACH (6.0f)

#define LF_TYPE_FISHING (lf_fishing_get_type())
G_DECLARE_FINAL_TYPE(LfFishing, lf_fishing, LF, FISHING, GObject)

/**
 * LfFishing::state-changed:
 * @fishing: the fishing
 * @state: the new #LfFishingState
 */

/**
 * LfFishing::caught:
 * @fishing: the fishing
 * @material: the catch's material id
 * @tier: its #LfItemTier
 * @count: units
 */

/**
 * lf_fishing_new:
 * @professions: the professions (skill, table, bag, bait)
 *
 * Fishing without a session (tests): water and conditions come from
 * lf_fishing_set_water() and lf_fishing_set_conditions(); the cast
 * point never moves.
 *
 * Returns: (transfer full): the fishing
 */
LfFishing *
lf_fishing_new(LfProfessions *professions);

/**
 * lf_fishing_attach:
 * @session: an #LfSession
 *
 * The session's fishing (object data, made once, after
 * lf_professions_attach()): advances every frame, detects water around
 * the player, reads the climate and the hour from the world, cancels
 * when the player moves away, the space changes, a game starts or loads.
 *
 * Returns: (transfer none) (nullable): the fishing
 */
LfFishing *
lf_fishing_attach(LfSession *session);

/**
 * lf_fishing_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's fishing
 */
LfFishing *
lf_fishing_get_for_session(LfSession *session);

/**
 * lf_fishing_is_enabled:
 * @self: an #LfFishing
 *
 * Returns: %TRUE when fishing is on (attached: fishing.enabled)
 */
gboolean
lf_fishing_is_enabled(LfFishing *self);

/**
 * lf_fishing_set_enabled:
 * @self: an #LfFishing
 * @enabled: on or off
 *
 * For fishing without a session.
 */
void
lf_fishing_set_enabled(
	LfFishing *self,
	gboolean   enabled
);

/**
 * lf_fishing_set_random:
 * @self: an #LfFishing
 * @random: the stream bites and catches draw from
 *
 * For fishing without a session (attached fishing draws from the
 * session's).
 */
void
lf_fishing_set_random(
	LfFishing *self,
	LfRandom  *random
);

/**
 * lf_fishing_set_water:
 * @self: an #LfFishing
 * @water: the water in reach, or -1 to detect it (attached)
 *
 * Overrides water detection (tests, scripts that stand at a known
 * spot).
 */
void
lf_fishing_set_water(
	LfFishing *self,
	gint       water
);

/**
 * lf_fishing_get_water:
 * @self: an #LfFishing
 *
 * The water in reach of the player now: a dungeon's water surface just
 * below or around the player, water terrain tiles around the player
 * outside (many of them: the coast, a few: a river).
 *
 * Returns: the water
 */
LfFishingWater
lf_fishing_get_water(LfFishing *self);

/**
 * lf_fishing_set_conditions:
 * @self: an #LfFishing
 * @climate: an #LfWeatherClimate, or -1 to read it from the world
 * @hour: the hour 0 .. 23, or -1 to read it from the world clock
 *
 * Overrides the catch conditions (tests).
 */
void
lf_fishing_set_conditions(
	LfFishing *self,
	gint       climate,
	gint       hour
);

/**
 * lf_fishing_pick_catch:
 * @self: an #LfFishing
 * @water: the water
 * @climate: an #LfWeatherClimate
 * @hour: the hour, 0 .. 23
 * @bait: (nullable): the bait on the hook
 * @skill: the fishing skill
 * @roll: a draw in [0, 1)
 *
 * The catch table's weighted draw among the catches that live in
 * @water, @climate and @hour and that @skill can land (a catch that
 * wants a bait only bites on it).
 *
 * Returns: (transfer none) (nullable): the catch's material id, %NULL
 *   when nothing lives there
 */
const gchar *
lf_fishing_pick_catch(
	LfFishing      *self,
	LfFishingWater  water,
	gint            climate,
	gint            hour,
	const gchar    *bait,
	guint           skill,
	gdouble         roll
);

/**
 * lf_fishing_cast:
 * @self: an #LfFishing
 * @error: return location for a #GError
 *
 * Casts once (no repeat): needs fishing on, the fishing profession and
 * water in reach, and no line already out.  Takes one bait from the bag
 * when one is chosen and held.  %LF_ERROR_NOT_ALLOWED says what is
 * missing, a line already out included.
 *
 * Returns: %TRUE when the line went out
 */
gboolean
lf_fishing_cast(
	LfFishing  *self,
	GError    **error
);

/**
 * lf_fishing_reel:
 * @self: an #LfFishing
 *
 * Reels in: during a bite, strikes the timing act (good or perfect
 * lands the fish, perfect a tier better; a miss loses it); before a
 * bite, pulls the line in empty.
 *
 * Returns: the grade (%LF_TIMING_GRADE_NONE without a bite)
 */
LfTimingGrade
lf_fishing_reel(LfFishing *self);

/**
 * lf_fishing_cancel:
 * @self: an #LfFishing
 *
 * Pulls the line in and stops repeating.
 */
void
lf_fishing_cancel(LfFishing *self);

/**
 * lf_fishing_press:
 * @self: an #LfFishing
 *
 * The fish key went down: casts (and starts repeating with
 * fishing.repeat toggle), reels during a bite, and with toggle stops
 * the repeat when pressed while waiting.
 */
void
lf_fishing_press(LfFishing *self);

/**
 * lf_fishing_set_held:
 * @self: an #LfFishing
 * @held: whether the fish key is held now
 *
 * With fishing.repeat hold, casting goes on while the key is held.
 */
void
lf_fishing_set_held(
	LfFishing *self,
	gboolean   held
);

/**
 * lf_fishing_set_repeat:
 * @self: an #LfFishing
 * @repeat: %TRUE to cast again after every catch until cancelled
 *
 * Turns the repeat on or off directly (scripts; the key does it
 * through lf_fishing_press()).
 */
void
lf_fishing_set_repeat(
	LfFishing *self,
	gboolean   repeat
);

/**
 * lf_fishing_is_repeating:
 * @self: an #LfFishing
 *
 * Returns: %TRUE while casts repeat
 */
gboolean
lf_fishing_is_repeating(LfFishing *self);

/**
 * lf_fishing_set_repeat_mode:
 * @self: an #LfFishing
 * @mode: the key's repeat mode
 *
 * For fishing without a session (attached fishing follows
 * fishing.repeat).
 */
void
lf_fishing_set_repeat_mode(
	LfFishing       *self,
	LfFishingRepeat  mode
);

/**
 * lf_fishing_update:
 * @self: an #LfFishing
 * @delta: seconds
 *
 * Advances the cast: the line lands, the bite comes (sooner with bait),
 * the timing act runs and, run out, resolves on the skill; repeats
 * cast again.  Moving more than a metre from the cast point cancels.
 */
void
lf_fishing_update(
	LfFishing *self,
	gdouble    delta
);

/**
 * lf_fishing_get_state:
 * @self: an #LfFishing
 *
 * Returns: the state
 */
LfFishingState
lf_fishing_get_state(LfFishing *self);

/**
 * lf_fishing_get_act:
 * @self: an #LfFishing
 *
 * Returns: (transfer none) (nullable): the bite's timing act while a
 *   fish bites
 */
LfTimingAct *
lf_fishing_get_act(LfFishing *self);

/**
 * lf_fishing_get_time_left:
 * @self: an #LfFishing
 *
 * Returns: seconds until the current state moves on (the bite comes,
 *   the act runs out), 0 when idle
 */
gdouble
lf_fishing_get_time_left(LfFishing *self);

/**
 * lf_fishing_get_last_catch:
 * @self: an #LfFishing
 * @out_tier: (out) (optional): its tier
 * @out_grade: (out) (optional): how the bite went (%LF_TIMING_GRADE_NONE:
 *   resolved on the skill)
 *
 * Returns: (transfer none) (nullable): the last catch's material id
 */
const gchar *
lf_fishing_get_last_catch(
	LfFishing     *self,
	LfItemTier    *out_tier,
	LfTimingGrade *out_grade
);

/**
 * lf_fishing_get_catch_count:
 * @self: an #LfFishing
 *
 * Returns: catches landed since the fishing was made (not saved)
 */
guint
lf_fishing_get_catch_count(LfFishing *self);

/**
 * lf_fishing_get_status:
 * @self: an #LfFishing
 *
 * Returns: (transfer none): the HUD's line ("Waiting for a bite...",
 *   "Caught a River Trout (uncommon)!")
 */
const gchar *
lf_fishing_get_status(LfFishing *self);

G_END_DECLS

#endif /* LF_FISHING_H */

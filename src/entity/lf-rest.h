/*
 * lf-rest.h - resting and loitering
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); implemented by U4.3 (m4-progression), porting the
 * rules of Daggerfall Unity's DaggerfallRestWindow (MIT): hours pass in
 * steps, vitals recover through #LfProgression, enemies nearby forbid
 * or interrupt the rest, loitering is limited by
 * `enhancements.loiter-limit-hours`.  See docs/design/m4-contract.org
 * and docs/entity/progression.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_REST_H
#define LF_REST_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"

G_BEGIN_DECLS

/**
 * LF_REST_MAX_HOURS:
 *
 * Most hours one rest may ask for (the classic rest window's 99).
 */
#define LF_REST_MAX_HOURS (99)

/**
 * LF_REST_HOUR_SECONDS:
 *
 * Real seconds one rested hour takes on screen (Daggerfall Unity's
 * restWaitTimePerHour); headless and fixed-dt runs pass the same
 * simulated time, so a rest is deterministic.
 */
#define LF_REST_HOUR_SECONDS (0.25)

/**
 * LF_REST_ENEMY_RANGE:
 *
 * Metres within which a living hostile enemy forbids resting and
 * interrupts a rest (Daggerfall Unity's AreEnemiesNearby range).
 */
#define LF_REST_ENEMY_RANGE (25.0)

#define LF_TYPE_REST (lf_rest_get_type())
G_DECLARE_FINAL_TYPE(LfRest, lf_rest, LF, REST, GObject)

/**
 * lf_rest_new:
 * @config: the configuration (`enhancements.loiter-limit-hours`)
 * @hooks: the hook bus (%LF_HOOK_REST_START, %LF_HOOK_REST_END)
 *
 * The rest state of a session (lf_session_get_rest()).  GPU-free.
 *
 * Returns: (transfer full): a new #LfRest, not resting
 */
LfRest *
lf_rest_new(
	LfConfig  *config,
	LfHookBus *hooks
);

/**
 * lf_rest_start:
 * @self: an #LfRest
 * @session: the session (player, enemies, clock, progression)
 * @mode: how to rest
 * @hours: hours for %LF_REST_MODE_FOR_HOURS and %LF_REST_MODE_LOITER
 *   (1 .. %LF_REST_MAX_HOURS; loitering is capped by
 *   `enhancements.loiter-limit-hours`); ignored for
 *   %LF_REST_MODE_UNTIL_HEALED
 * @error: return location for a #GError
 *
 * Asks %LF_HOOK_REST_START (a deny vote refuses), refuses with enemies
 * within %LF_REST_ENEMY_RANGE, a dead player or a rest already running,
 * camping in a town's streets (the crime system's vagrancy rule) and,
 * except loitering, resting inside a town's building without a rented
 * room, the player's own house or a guild hall whose members may rest
 * (Daggerfall Unity's CanRest), then starts resting.  The session's simulation keeps ticking while
 * resting: lf_rest_step() advances the clock instead of the player
 * moving.  Loitering longer than `enhancements.loiter-limit-hours` is
 * shortened to the limit and then ends with
 * %LF_REST_END_REASON_LOITER_LIMIT.
 *
 * Returns: %TRUE when the rest started; %FALSE with
 *   %LF_ERROR_NOT_ALLOWED (enemies, a denied hook, already resting, the
 *   town's rules),
 *   %LF_ERROR_INVALID_DATA (hours out of range)
 */
gboolean
lf_rest_start(
	LfRest      *self,
	LfSession   *session,
	LfRestMode   mode,
	gint         hours,
	GError     **error
);

/**
 * lf_rest_step:
 * @self: an #LfRest
 * @session: the session
 * @dt: simulated seconds of this tick
 *
 * While resting: every %LF_REST_HOUR_SECONDS one game hour passes
 * (lf_world_time_raise_time(): the clock moves, the session emits the hour hooks),
 * #LfProgression recovers the vitals (not while loitering) and runs its
 * rest skill check; an enemy within %LF_REST_ENEMY_RANGE interrupts
 * (Daggerfall Unity also spawns random monsters during long rests:
 * the M8 encounter rules).  Ends with %LF_HOOK_REST_END and
 * #LfRest::finished (after the rest's skill check, Daggerfall Unity's
 * RaiseSkills, and a message for the HUD).  A rest until healed that
 * finds the player healed ends at once; a dead player ends the rest as
 * interrupted.  Does nothing when not resting.
 */
void
lf_rest_step(
	LfRest    *self,
	LfSession *session,
	gdouble    dt
);

/**
 * lf_rest_cancel:
 * @self: an #LfRest
 *
 * Stops a running rest with %LF_REST_END_REASON_CANCELLED (the rest
 * window's stop button, or the window closing).
 */
void
lf_rest_cancel(LfRest *self);

/**
 * lf_rest_is_resting:
 * @self: an #LfRest
 *
 * Returns: whether a rest or loiter is running
 */
gboolean
lf_rest_is_resting(LfRest *self);

/**
 * lf_rest_get_mode:
 * @self: an #LfRest
 *
 * Returns: the mode of the running (or last) rest
 */
LfRestMode
lf_rest_get_mode(LfRest *self);

/**
 * lf_rest_get_hours_passed:
 * @self: an #LfRest
 *
 * Returns: whole hours the running (or last) rest has passed
 */
gint
lf_rest_get_hours_passed(LfRest *self);

/**
 * lf_rest_get_hours_requested:
 * @self: an #LfRest
 *
 * Returns: hours asked for (0 for %LF_REST_MODE_UNTIL_HEALED)
 */
gint
lf_rest_get_hours_requested(LfRest *self);

/**
 * LfRest::finished:
 * @rest: the #LfRest
 * @reason: the #LfRestEndReason
 * @hours: whole hours passed
 *
 * A rest ended (after %LF_HOOK_REST_END); the rest window closes or shows
 * why.
 */

/**
 * lf_rest_get_hour_progress:
 * @self: an #LfRest
 *
 * M14 U14.2: how far the rest is into its next game hour (the sky's
 * time-lapse glides through it).
 *
 * Returns: 0 .. 1; 0 when not resting
 */
gdouble
lf_rest_get_hour_progress(LfRest *self);

G_END_DECLS

#endif /* LF_REST_H */

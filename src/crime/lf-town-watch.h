/*
 * lf-town-watch.h - the town watch fighting monsters in town (M12, U12.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity's combat watch exists only for a crime; with
 * ai.town-watch on, guards also answer the hostile monsters that get
 * into a town (night spawns, wandering monsters, hostile summons,
 * revenants).  The behaviour follows Daggerfall Online's townWatch (MIT,
 * re-derived from its description; docs/crime/town-watch.org).
 */

#ifndef LF_TOWN_WATCH_H
#define LF_TOWN_WATCH_H

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#include <glib-object.h>

#include "lf-types.h"
#include "entity/lf-entity.h"

G_BEGIN_DECLS

/**
 * LF_TOWN_WATCH_CALL_RADIUS:
 *
 * Metres: a monster this close to the player raises the call, and
 * guards walking within it of the monster turn out first (Daggerfall
 * Unity's 77.5 of the crime response).
 */
#define LF_TOWN_WATCH_CALL_RADIUS (77.5f)

/**
 * LF_TOWN_WATCH_ROSTER:
 *
 * The guards a town can field before its fallen come back.
 */
#define LF_TOWN_WATCH_ROSTER (6)

/**
 * LF_TOWN_WATCH_MAX_DEFENDERS:
 *
 * Defenders out at once (the city watch's cap of five about still
 * counts every guard).
 */
#define LF_TOWN_WATCH_MAX_DEFENDERS (4)

/**
 * LF_TOWN_WATCH_RAID_STRENGTH:
 * What one guard of the roster adds to a town's defenders when a
 * raiding party of the living world arrives (%LF_HOOK_RAID_DEFEND, with
 * ai.town-watch; the M13 integration).
 */
#define LF_TOWN_WATCH_RAID_STRENGTH (3)

/**
 * LF_TOWN_WATCH_RESPAWN_MINUTES:
 *
 * Game minutes before a fallen guard's place in the roster is filled
 * again.
 */
#define LF_TOWN_WATCH_RESPAWN_MINUTES (60)

/**
 * LF_TOWN_WATCH_QUIET_SECONDS:
 *
 * Seconds without a threat before the defenders walk away.
 */
#define LF_TOWN_WATCH_QUIET_SECONDS (10.0)

/**
 * LF_TOWN_WATCH_MAX_WAVES:
 *
 * Calls answered in one incident (the count starts over once the town
 * was quiet), so a monster the watch cannot beat does not draw guards
 * forever.
 */
#define LF_TOWN_WATCH_MAX_WAVES (3)

/**
 * LF_TOWN_WATCH_REPUTATION:
 *
 * Reputation with the region's people for each monster the player
 * helped kill in town.
 */
#define LF_TOWN_WATCH_REPUTATION (1)

/**
 * LF_TOWN_WATCH_REPUTATION_PER_DAY:
 *
 * The most reputation helping the watch gains in one region per game
 * day.
 */
#define LF_TOWN_WATCH_REPUTATION_PER_DAY (5)

/**
 * LF_TOWN_WATCH_CALL_SOUND:
 *
 * The DAGGER.SND clip (by its #LfSoundLibrary name) the guards call as
 * they answer: their "Halt!" (G9).
 */
#define LF_TOWN_WATCH_CALL_SOUND "halt"

#define LF_TYPE_TOWN_WATCH (lf_town_watch_get_type())

G_DECLARE_FINAL_TYPE(LfTownWatch, lf_town_watch, LF, TOWN_WATCH, GObject)

/**
 * LfTownWatch:
 *
 * A session's town watch (object data of the session, ticking on
 * post-update).  With ai.town-watch on and the player outside in a
 * town, a hostile monster within %LF_TOWN_WATCH_CALL_RADIUS of the
 * player raises the call: after Daggerfall Unity's witnessed-crime
 * countdown (5 .. 10 seconds) two to four guards turn out (walking
 * guards near the monster first, then from nearby streets) as
 * defenders: city watch enemies friendly to the player that fight the
 * monster with the enemy AI, while the monster may fight them back.
 * Defenders die like anyone; a fallen guard's place returns after
 * %LF_TOWN_WATCH_RESPAWN_MINUTES.  Ten quiet seconds, the player
 * leaving the town or the option going off send them away.  A crime
 * makes them the ordinary watch, hunting the player.  A monster the
 * player hurt dying in town raises the region's reputation.
 *
 * Signals: #LfTownWatch::called when guards answered a call,
 * #LfTownWatch::helped when the player's help counted.
 */

/**
 * lf_town_watch_attach:
 * @session: an #LfSession
 *
 * The session's watch, created once: ticks on post-update, follows
 * damage-applied and entity-died, forgets its town on space-changed,
 * load and new-game.
 *
 * Returns: (transfer none): the watch
 */
LfTownWatch *
lf_town_watch_attach(LfSession *session);

/**
 * lf_town_watch_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's watch
 */
LfTownWatch *
lf_town_watch_get_for_session(LfSession *session);

/**
 * lf_town_watch_is_enabled:
 * @self: an #LfTownWatch
 *
 * Returns: %TRUE when ai.town-watch is on
 */
gboolean
lf_town_watch_is_enabled(LfTownWatch *self);

/**
 * lf_town_watch_update:
 * @self: an #LfTownWatch
 * @delta: seconds since the last update
 *
 * One tick (the post-update hook calls it): the roster's returns, the
 * threats, the countdown and the call, the defenders' targets, the
 * quiet time and the dismissal.
 */
void
lf_town_watch_update(
	LfTownWatch *self,
	gdouble      delta
);

/**
 * lf_town_watch_is_threat:
 * @self: an #LfTownWatch
 * @entity: an entity of the active space
 *
 * A living hostile monster (not of the city watch, not the player's
 * ally, no defender) while the player is outside in a town.
 *
 * Returns: %TRUE for a threat to the town
 */
gboolean
lf_town_watch_is_threat(
	LfTownWatch *self,
	LfEntity    *entity
);

/**
 * lf_town_watch_call:
 * @self: an #LfTownWatch
 * @monster: the monster to answer
 * @error: return location for a #GError
 *
 * Answers a call at once, without the countdown and the wave limit (the
 * update calls it after them): two to four guards, at most the roster's
 * free places and %LF_TOWN_WATCH_MAX_DEFENDERS out, go for @monster, then
 * %LF_HOOK_WATCH_CALLED and #LfTownWatch::called.
 *
 * Returns: the guards who came; 0 with %LF_ERROR_NOT_ALLOWED when the
 *   option is off, @monster is no threat or the player is not outside
 *   in a town, 0 without an error when no guard is free
 */
guint
lf_town_watch_call(
	LfTownWatch  *self,
	LfEntity     *monster,
	GError      **error
);

/**
 * lf_town_watch_dismiss:
 * @self: an #LfTownWatch
 *
 * The defenders walk away (removed, no bodies) and the incident ends.
 */
void
lf_town_watch_dismiss(LfTownWatch *self);

/**
 * lf_town_watch_get_defender_count:
 * @self: an #LfTownWatch
 *
 * Returns: the living defenders of the active space
 */
guint
lf_town_watch_get_defender_count(LfTownWatch *self);

/**
 * lf_town_watch_get_fallen_count:
 * @self: an #LfTownWatch
 *
 * Returns: the town's fallen guards whose places have not returned yet
 */
guint
lf_town_watch_get_fallen_count(LfTownWatch *self);

/**
 * lf_town_watch_get_available:
 * @self: an #LfTownWatch
 *
 * Returns: the guards the town can still send (the roster less the
 *   fallen and the defenders out)
 */
guint
lf_town_watch_get_available(LfTownWatch *self);

/**
 * lf_town_watch_get_helped_count:
 * @self: an #LfTownWatch
 *
 * Returns: the monsters the player helped kill in town this session
 */
guint
lf_town_watch_get_helped_count(LfTownWatch *self);

/**
 * lf_town_watch_get_call_count:
 * @self: an #LfTownWatch
 *
 * Returns: the calls answered this session
 */
guint
lf_town_watch_get_call_count(LfTownWatch *self);

G_END_DECLS

#endif /* LF_TOWN_WATCH_H */

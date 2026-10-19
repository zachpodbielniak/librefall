/*
 * lf-autoplay.h - the game plays itself: built-in and scripted behaviours
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.1.  #LfAutoplay runs one behaviour at a time on the
 * session's player, headless or windowed, through the same paths a
 * script's "play itself" takes (#LfAgent walks, fights and loots; the
 * rest, the shops and the travel are lf.player's): grind (hunt the foes
 * around, loot them, wander on), hunt (fight and loot what is near,
 * then stop), follow (stay by a leader and fight its foes), town (go to
 * town, sell the junk, repair what is worn), quest (follow the tracked
 * quest's waypoint, travelling where it says) and rest (rest whenever
 * hurt and safe).  A `.lua` file is a behaviour too: it is loaded as a
 * script and plays with lf.player.play_itself().  Safety: a death stops
 * it (with `death.mode` respawn or spirit it comes back up to
 * `autoplay.max-deaths` times), `autoplay.max-minutes` ends a run, and a
 * key the player presses in a window gives the game back.  See
 * docs/control/autoplay.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_AUTOPLAY_H
#define LF_AUTOPLAY_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"

G_BEGIN_DECLS

/**
 * LF_AUTOPLAY_OWNER:
 *
 * The owner tag autoplay hands the agent's "play itself" to.
 */
#define LF_AUTOPLAY_OWNER "autoplay"

/**
 * LfAutoplayState:
 * @LF_AUTOPLAY_STATE_IDLE: nothing runs (nick "idle")
 * @LF_AUTOPLAY_STATE_RUNNING: a behaviour plays (nick "running")
 * @LF_AUTOPLAY_STATE_STOPPED: the last behaviour ended; the reason tells
 *   why (nick "stopped")
 *
 * Where autoplay is.
 */
typedef enum {
	LF_AUTOPLAY_STATE_IDLE,
	LF_AUTOPLAY_STATE_RUNNING,
	LF_AUTOPLAY_STATE_STOPPED
} LfAutoplayState;

GType lf_autoplay_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_AUTOPLAY_STATE (lf_autoplay_state_get_type())

#define LF_TYPE_AUTOPLAY (lf_autoplay_get_type())

G_DECLARE_FINAL_TYPE(LfAutoplay, lf_autoplay, LF, AUTOPLAY, GObject)

/**
 * lf_autoplay_ensure_for_session:
 * @session: a session
 *
 * Returns: (transfer none): the session's autoplay (made once, object
 *   data of the session)
 */
LfAutoplay *
lf_autoplay_ensure_for_session(LfSession *session);

/**
 * lf_autoplay_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's autoplay
 */
LfAutoplay *
lf_autoplay_get_for_session(LfSession *session);

/**
 * lf_autoplay_list_builtin:
 *
 * Returns: (transfer none) (array zero-terminated=1): the built-in
 *   behaviours' names
 */
const gchar * const *
lf_autoplay_list_builtin(void);

/**
 * lf_autoplay_describe_builtin:
 * @name: a built-in behaviour
 *
 * Returns: (transfer none) (nullable): one line on what it does
 */
const gchar *
lf_autoplay_describe_builtin(const gchar *name);

/**
 * lf_autoplay_set_mod_host:
 * @self: an #LfAutoplay
 * @mods: (nullable): the host that loads `.lua` behaviours (referenced)
 */
void
lf_autoplay_set_mod_host(
	LfAutoplay *self,
	LfModHost  *mods
);

/**
 * lf_autoplay_start:
 * @self: an #LfAutoplay
 * @name: a built-in behaviour, or the path of a script (`.lua`, `.py`,
 *   `.js`, `.c`) that plays with lf.player.play_itself()
 * @options: (nullable): the behaviour's options as `a{sv}`: "leader"
 *   (s, follow: a unit name, "party1", "target"), "radius" (d, metres),
 *   "rest-below" (i, percent), "max-minutes" (i)
 * @error: return location for a #GError
 *
 * Starts a behaviour, replacing a running one.
 *
 * Returns: %TRUE when it plays; %LF_ERROR_NOT_FOUND for an unknown
 *   name, %LF_ERROR_NOT_ALLOWED without a game or with the player dead
 */
gboolean
lf_autoplay_start(
	LfAutoplay   *self,
	const gchar  *name,
	GVariant     *options,
	GError      **error
);

/**
 * lf_autoplay_stop:
 * @self: an #LfAutoplay
 * @reason: (nullable): why ("stopped" for %NULL)
 *
 * Stops the behaviour and gives the player back.
 */
void
lf_autoplay_stop(
	LfAutoplay  *self,
	const gchar *reason
);

/**
 * lf_autoplay_get_state:
 * @self: an #LfAutoplay
 *
 * Returns: the state
 */
LfAutoplayState
lf_autoplay_get_state(LfAutoplay *self);

/**
 * lf_autoplay_is_running:
 * @self: an #LfAutoplay
 *
 * Returns: %TRUE while a behaviour plays
 */
gboolean
lf_autoplay_is_running(LfAutoplay *self);

/**
 * lf_autoplay_get_behaviour:
 * @self: an #LfAutoplay
 *
 * Returns: (transfer none) (nullable): the running (or last) behaviour
 */
const gchar *
lf_autoplay_get_behaviour(LfAutoplay *self);

/**
 * lf_autoplay_get_activity:
 * @self: an #LfAutoplay
 *
 * Returns: (transfer none): what it does now ("fighting", "looting",
 *   "resting", "walking", "selling" ...)
 */
const gchar *
lf_autoplay_get_activity(LfAutoplay *self);

/**
 * lf_autoplay_get_reason:
 * @self: an #LfAutoplay
 *
 * Returns: (transfer none) (nullable): why the last behaviour stopped
 *   ("stopped", "died", "time limit", "input", "done", "finished",
 *   "failed: ...")
 */
const gchar *
lf_autoplay_get_reason(LfAutoplay *self);

/**
 * lf_autoplay_get_kills:
 * @self: an #LfAutoplay
 *
 * Returns: foes killed in this run
 */
guint
lf_autoplay_get_kills(LfAutoplay *self);

/**
 * lf_autoplay_get_looted:
 * @self: an #LfAutoplay
 *
 * Returns: stacks looted in this run
 */
guint
lf_autoplay_get_looted(LfAutoplay *self);

/**
 * lf_autoplay_get_deaths:
 * @self: an #LfAutoplay
 *
 * Returns: deaths in this run
 */
guint
lf_autoplay_get_deaths(LfAutoplay *self);

/**
 * lf_autoplay_get_sold:
 * @self: an #LfAutoplay
 *
 * Returns: items sold in this run
 */
guint
lf_autoplay_get_sold(LfAutoplay *self);

/**
 * lf_autoplay_get_runtime:
 * @self: an #LfAutoplay
 *
 * Returns: game seconds the current (or last) run has played
 */
gdouble
lf_autoplay_get_runtime(LfAutoplay *self);

/**
 * lf_autoplay_describe:
 * @self: an #LfAutoplay
 *
 * Returns: (transfer full): the state as `a{sv}`: "state", "behaviour",
 *   "activity", "reason", "kills", "looted", "sold", "deaths", "runtime"
 */
GVariant *
lf_autoplay_describe(LfAutoplay *self);

G_END_DECLS

#endif /* LF_AUTOPLAY_H */

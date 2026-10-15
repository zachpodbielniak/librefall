/*
 * lf-session.h - the GPU-free simulation root
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.6 (session + new game + headless
 * loop).  See docs/design/m2-contract.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SESSION_H
#define LF_SESSION_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"
#include "vfs/lf-vfs.h"
#include "assets/lf-assets.h"
#include "world/lf-world-time.h"
#include "world/lf-world.h"
#include "physics/lf-player-motor.h"
#include "interact/lf-action-system.h"
#include "interact/lf-activation.h"

G_BEGIN_DECLS

/**
 * LF_SESSION_MAX_TICKS_PER_STEP:
 *
 * With a fixed tick (`debug.fixed-dt`), the most ticks one
 * lf_session_step() runs to catch up; the rest of the backlog is
 * dropped so a slow frame cannot spiral.
 */
#define LF_SESSION_MAX_TICKS_PER_STEP (8)

/**
 * LF_SESSION_MAX_DELTA:
 *
 * Longest variable tick, seconds; longer frames are clamped.
 */
#define LF_SESSION_MAX_DELTA (0.25)

#define LF_TYPE_SESSION (lf_session_get_type())

G_DECLARE_FINAL_TYPE(LfSession, lf_session, LF, SESSION, GObject)

/**
 * LfSession:
 *
 * One running game without any graphics: the simulation root that
 * #LfGame (window, rig, UI, audio) presents and that `--no-window` runs
 * headless.  It owns
 *
 * - the #LfConfig and #LfHookBus it was created with (references);
 * - the archives (MAPS.BSA, BLOCKS.BSA, WOODS.WLD) and the #LfAssets
 *   over the #LfVfs (with mod overlays);
 * - the #LfWorldTime (world clock, `world.time-scale`);
 * - the #LfWorld (spaces and transitions) and its collision;
 * - the player: an #LfPlayerMotor, the look direction, the latched
 *   #LfMotorInput, the quick-start character's name and class;
 * - the #LfActionSystem and #LfActivation;
 * - a seeded random source (`debug.seed`; 0 seeds from the clock and
 *   lf_session_get_seed() reports the seed used).
 *
 * Time: lf_session_step() runs simulation ticks.  With `debug.fixed-dt`
 * > 0 every tick lasts exactly that long and the step's delta only
 * feeds an accumulator (at most %LF_SESSION_MAX_TICKS_PER_STEP ticks per
 * step); a headless frame steps by the fixed dt and so runs exactly one
 * tick.  Otherwise one tick of the step's delta (clamped to
 * %LF_SESSION_MAX_DELTA) runs.
 *
 * One tick, in order:
 *
 * 1. %LF_HOOK_PRE_UPDATE ("delta");
 * 2. the player motor steps with the latched input (look yaw applied);
 * 3. lf_world_update() at the player's feet; a floating origin shift
 *    moves the motor;
 * 4. lf_action_system_update();
 * 5. the world clock advances (%LF_HOOK_TIME_OF_DAY when the hour
 *    changes);
 * 6. %LF_HOOK_POST_UPDATE ("delta"); the tick counter increments.
 *
 * The session never touches the GPU and is single-threaded: every call
 * comes from the thread that created it.
 */

/**
 * lf_session_new:
 * @config: the configuration (kept)
 * @hooks: the hook bus (kept)
 * @vfs: the Daggerfall data with mod overlays (kept)
 * @error: return location for a #GError
 *
 * Opens MAPS.BSA (with CLIMATE.PAK and POLITIC.PAK), BLOCKS.BSA and
 * WOODS.WLD, runs the overworld start-up terrain passes and creates the
 * world in %LF_SPACE_NONE.  Start a game with lf_new_game_start() or a
 * lf_world_* transition.
 *
 * Returns: (transfer full) (nullable): a new session, or %NULL when the
 *   data is missing or corrupt
 */
LfSession *
lf_session_new(
	LfConfig   *config,
	LfHookBus  *hooks,
	LfVfs      *vfs,
	GError    **error
);

/**
 * lf_session_step:
 * @self: an #LfSession
 * @delta: real seconds since the previous step
 *
 * Runs simulation ticks; see #LfSession.
 *
 * Returns: the number of ticks run
 */
guint
lf_session_step(
	LfSession *self,
	gdouble    delta
);

/**
 * lf_session_run_headless:
 * @self: an #LfSession
 * @frames: frames to run; 0 runs until lf_session_request_quit()
 * @error: return location for a #GError
 *
 * The `--no-window` loop: steps the session @frames times with the
 * fixed dt (or 1/60 s without one), stopping early when a script calls
 * `lf.test.quit()`.
 *
 * Returns: %TRUE when the loop ended normally (frames done or quit)
 */
gboolean
lf_session_run_headless(
	LfSession  *self,
	guint       frames,
	GError    **error
);

/**
 * lf_session_request_quit:
 * @self: an #LfSession
 * @exit_code: process exit status to report (0 success)
 *
 * Asks the loop driving the session (headless or windowed) to stop
 * after the current tick.  The first request wins.
 */
void
lf_session_request_quit(
	LfSession *self,
	gint       exit_code
);

/**
 * lf_session_get_quit_requested:
 * @self: an #LfSession
 * @exit_code: (out) (optional): the requested exit status
 *
 * Returns: %TRUE once lf_session_request_quit() was called
 */
gboolean
lf_session_get_quit_requested(
	LfSession *self,
	gint      *exit_code
);

/**
 * lf_session_get_tick_count:
 * @self: an #LfSession
 *
 * Returns: simulation ticks run so far
 */
guint64
lf_session_get_tick_count(LfSession *self);

/**
 * lf_session_get_time:
 * @self: an #LfSession
 *
 * Returns: simulated seconds so far (sum of tick lengths)
 */
gdouble
lf_session_get_time(LfSession *self);

/**
 * lf_session_get_fixed_dt:
 * @self: an #LfSession
 *
 * Returns: the fixed tick length, 0 for variable ticks
 */
gdouble
lf_session_get_fixed_dt(LfSession *self);

/**
 * lf_session_set_fixed_dt:
 * @self: an #LfSession
 * @fixed_dt: seconds per tick, 0 for variable ticks (initially
 *   `debug.fixed-dt`)
 */
void
lf_session_set_fixed_dt(
	LfSession *self,
	gdouble    fixed_dt
);

/**
 * lf_session_get_seed:
 * @self: an #LfSession
 *
 * Returns: the seed of the random source
 */
guint32
lf_session_get_seed(LfSession *self);

/**
 * lf_session_random_int_range:
 * @self: an #LfSession
 * @begin: lowest value
 * @end: one past the highest value
 *
 * Returns: a value in [@begin, @end) from the seeded source
 */
gint32
lf_session_random_int_range(
	LfSession *self,
	gint32     begin,
	gint32     end
);

/**
 * lf_session_random_double:
 * @self: an #LfSession
 *
 * Returns: a value in [0, 1) from the seeded source
 */
gdouble
lf_session_random_double(LfSession *self);

/**
 * lf_session_set_player_input:
 * @self: an #LfSession
 * @input: (nullable): movement intent latched for the following ticks,
 *   %NULL to stop
 *
 * The @input's yaw is replaced by the session's look yaw at each tick.
 * A jump request is consumed by the first tick that sees it.
 */
void
lf_session_set_player_input(
	LfSession          *self,
	const LfMotorInput *input
);

/**
 * lf_session_set_player_look:
 * @self: an #LfSession
 * @yaw: degrees (#LfCameraRig convention: 0 looks along +Z, 180
 *   north); normalised to [0, 360)
 * @pitch: degrees, positive up, clamped to +-89
 *
 * Non-finite angles become 0.
 */
void
lf_session_set_player_look(
	LfSession *self,
	gfloat     yaw,
	gfloat     pitch
);

/**
 * lf_session_get_player_look:
 * @self: an #LfSession
 * @yaw: (out) (optional): degrees
 * @pitch: (out) (optional): degrees
 */
void
lf_session_get_player_look(
	LfSession *self,
	gfloat    *yaw,
	gfloat    *pitch
);

/**
 * lf_session_get_player_position:
 * @self: an #LfSession
 * @feet: (out caller-allocates) (array fixed-size=3): feet position
 */
void
lf_session_get_player_position(
	LfSession *self,
	gfloat    *feet
);

/**
 * lf_session_teleport_player:
 * @self: an #LfSession
 * @feet: (array fixed-size=3): new feet position in the current space
 */
void
lf_session_teleport_player(
	LfSession    *self,
	const gfloat *feet
);

/**
 * lf_session_activate:
 * @self: an #LfSession
 * @out_result: (out caller-allocates) (optional): what happened
 * @error: return location for a #GError
 *
 * lf_activation_activate() from the player's eye along the look
 * direction.
 *
 * Returns: %TRUE unless an error occurred
 */
gboolean
lf_session_activate(
	LfSession           *self,
	LfActivationResult  *out_result,
	GError             **error
);

/**
 * lf_session_get_player_name:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): the character's name, %NULL
 *   before a game started
 */
const gchar *
lf_session_get_player_name(LfSession *self);

/**
 * lf_session_get_player_class:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): the character's class name
 *   (`start.quick-class` for a quick start), %NULL before a game started
 */
const gchar *
lf_session_get_player_class(LfSession *self);

/**
 * lf_session_set_player_character:
 * @self: an #LfSession
 * @name: (nullable): the character's name
 * @class_name: (nullable): the class name
 *
 * Records the character (M2's quick-start character; entities replace
 * this in M3).  %NULL for either clears the record (no game started).
 */
void
lf_session_set_player_character(
	LfSession   *self,
	const gchar *name,
	const gchar *class_name
);

/**
 * lf_session_add_pending_quest:
 * @self: an #LfSession
 * @quest_name: a quest name such as `_BRISIEN`
 *
 * Queues a quest to start once the quest machine exists (M7).  A new
 * game queues `_TUTOR__` (with `start.tutorial`) and `_BRISIEN`, as
 * Daggerfall Unity's `StartNewCharacter` starts them; a name already
 * queued is not added twice.
 */
void
lf_session_add_pending_quest(
	LfSession   *self,
	const gchar *quest_name
);

/**
 * lf_session_get_pending_quests:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (array zero-terminated=1): the queued quest
 *   names in queue order, never %NULL; valid until the queue changes
 */
const gchar * const *
lf_session_get_pending_quests(LfSession *self);

/**
 * lf_session_clear_pending_quests:
 * @self: an #LfSession
 *
 * Empties the quest queue (a new game starts with an empty queue).
 */
void
lf_session_clear_pending_quests(LfSession *self);

/**
 * LfSession::message:
 * @session: the #LfSession
 * @text: a player-facing message ("This door is locked.")
 *
 * A message for the HUD's message line (classic `DaggerfallUI.AddHUDText`).
 * The session re-emits the "message" signals of its #LfActivation and
 * #LfActionSystem here, and lf_session_post_message() adds more; the
 * classic HUD (U2.7) shows them, headless runs log them at debug level.
 */

/**
 * lf_session_post_message:
 * @session: an #LfSession
 * @text: a player-facing message
 *
 * Emits #LfSession::message.
 */
void
lf_session_post_message(
	LfSession   *session,
	const gchar *text
);

/**
 * lf_session_get_config:
 * @self: an #LfSession
 *
 * Returns: (transfer none): the configuration
 */
LfConfig *
lf_session_get_config(LfSession *self);

/**
 * lf_session_get_hooks:
 * @self: an #LfSession
 *
 * Returns: (transfer none): the hook bus
 */
LfHookBus *
lf_session_get_hooks(LfSession *self);

/**
 * lf_session_get_vfs:
 * @self: an #LfSession
 *
 * Returns: (transfer none): the data file system
 */
LfVfs *
lf_session_get_vfs(LfSession *self);

/**
 * lf_session_get_assets:
 * @self: an #LfSession
 *
 * Returns: (transfer none): the asset store
 */
LfAssets *
lf_session_get_assets(LfSession *self);

/**
 * lf_session_get_world:
 * @self: an #LfSession
 *
 * Returns: (transfer none): the world
 */
LfWorld *
lf_session_get_world(LfSession *self);

/**
 * lf_session_get_world_time:
 * @self: an #LfSession
 *
 * Returns: (transfer none): the world clock
 */
LfWorldTime *
lf_session_get_world_time(LfSession *self);

/**
 * lf_session_get_player_motor:
 * @self: an #LfSession
 *
 * Returns: (transfer none): the player's motor
 */
LfPlayerMotor *
lf_session_get_player_motor(LfSession *self);

/**
 * lf_session_get_action_system:
 * @self: an #LfSession
 *
 * Returns: (transfer none): the action system
 */
LfActionSystem *
lf_session_get_action_system(LfSession *self);

/**
 * lf_session_get_activation:
 * @self: an #LfSession
 *
 * Returns: (transfer none): the activation
 */
LfActivation *
lf_session_get_activation(LfSession *self);

G_END_DECLS

#endif /* LF_SESSION_H */

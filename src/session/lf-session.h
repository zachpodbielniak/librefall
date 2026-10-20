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

/**
 * LF_SESSION_MIN_TIME_SCALE:
 *
 * The slowest simulation speed lf_session_set_time_scale() accepts
 * (M22, U22.1); 0 is pause (lf_session_set_paused()).
 */
#define LF_SESSION_MIN_TIME_SCALE (0.05)

/**
 * LF_SESSION_MAX_TIME_SCALE:
 *
 * The fastest simulation speed lf_session_set_time_scale() accepts.
 */
#define LF_SESSION_MAX_TIME_SCALE (64.0)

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
 * M3 adds (created by lf_session_new(), see docs/design/m3-contract.org):
 * the game tables (#LfTables, CLASS*.CFG careers, MONSTER.BSA, FALL.EXE
 * templates; each optional: missing data degrades, never fails), the
 * #LfRandom gameplay source (seeded with the session seed), the
 * #LfPlayer entity, the #LfEntityManager, the #LfLootSystem, the
 * #LfMelee and the #LfSaveGame.  The tick gains, after the action
 * system: the player entity follows the motor; lf_melee_update();
 * lf_entity_manager_update(); a floating origin shift also moves
 * entities and containers.  While the player is dead the motor and the
 * melee stop (the world keeps running).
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
 * after the current tick.  The first request wins.  Safe to call from
 * any thread (the game's SIGINT / SIGTERM thread does).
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
 * lf_session_get_player_ray:
 * @self: an #LfSession
 * @eye: (out caller-allocates) (array fixed-size=3): the player's eye
 * @direction: (out caller-allocates) (array fixed-size=3): the unit
 *   look direction
 *
 * The ray lf_session_activate() casts (M8, U8.4: world tooltips, the
 * quick-loot plaque and the target frame look along it too).
 *
 * Returns: %FALSE for a session without a player
 */
gboolean
lf_session_get_player_ray(
	LfSession *self,
	gfloat    *eye,
	gfloat    *direction
);

/**
 * lf_session_set_aim_ray:
 * @self: an #LfSession
 * @origin: (array fixed-size=3) (nullable): the aim's origin, engine
 *   space, %NULL to aim along the look again
 * @direction: (array fixed-size=3) (nullable): its direction (normalized
 *   here)
 *
 * M14 (U14.7): aims with something other than the eyes (a VR
 * controller).  While set, lf_session_get_player_ray() returns this ray,
 * so activation, the HUD's tooltips, spells and bows aim along it; melee
 * reach and the look itself stay the head's.  A zero or non-finite
 * direction clears it.
 */
void
lf_session_set_aim_ray(
	LfSession    *self,
	const gfloat *origin,
	const gfloat *direction
);

/**
 * lf_session_get_aim_ray:
 * @self: an #LfSession
 * @origin: (out caller-allocates) (optional) (array fixed-size=3): the aim
 *   ray's origin
 * @direction: (out caller-allocates) (optional) (array fixed-size=3): its
 *   unit direction
 *
 * Returns: %TRUE while lf_session_set_aim_ray() holds a ray
 */
gboolean
lf_session_get_aim_ray(
	LfSession *self,
	gfloat    *origin,
	gfloat    *direction
);

/**
 * lf_session_activate:
 * @self: an #LfSession
 * @out_result: (out caller-allocates) (optional): what happened
 * @error: return location for a #GError
 *
 * lf_activation_activate() from the player's eye along the look
 * direction.  M3: first, a container (lf_loot_system_pick()) within
 * %LF_LOOT_SYSTEM_REACH that is nearer than the first collision hit
 * opens instead (lf_session_open_container(), outcome
 * %LF_ACTIVATION_OUTCOME_CONTAINER_OPENED).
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
 * Queues a quest to start with the next %LF_HOOK_NEW_GAME.  A new game
 * queues `_TUTOR__` (with `start.tutorial`) and `_BRISIEN`, as
 * Daggerfall Unity's `StartNewCharacter` starts them; a name already
 * queued is not added twice.  The session's new game handler starts
 * every queued quest the quest machine can load (skipping
 * `quests.disabled`) and clears the queue (M6 contract).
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
 * lf_session_post_message_for:
 * @session: an #LfSession
 * @text: a player-facing message
 * @seconds: how long the HUD shows it; 0 or less for the HUD's default
 *   (%LF_UI_HUD_MESSAGE_SECONDS)
 *
 * Emits #LfSession::message like lf_session_post_message(); while the
 * signal runs, lf_session_get_message_seconds() returns @seconds
 * (Daggerfall Unity's `DaggerfallUI.AddHUDText(text, delay)`, e.g. the
 * shop quality lines with `ui.shop-quality-hud-delay`).
 */
void
lf_session_post_message_for(
	LfSession   *session,
	const gchar *text,
	gdouble      seconds
);

/**
 * lf_session_get_message_seconds:
 * @session: an #LfSession
 *
 * For #LfSession::message handlers: the display time the current
 * message was posted with.
 *
 * Returns: the seconds of lf_session_post_message_for(), 0 for a
 *   message without its own time (or outside an emission)
 */
gdouble
lf_session_get_message_seconds(LfSession *session);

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

/* ------------------------------------------------------------------ */
/* M3 contract (U3.0): fight, loot, save                                 */

/**
 * lf_session_get_random:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): the gameplay random source,
 *   seeded with lf_session_get_seed(); %NULL for a session not made by
 *   lf_session_new()
 */
LfRandom *
lf_session_get_random(LfSession *self);

/**
 * lf_session_get_tables:
 * @self: an #LfSession
 *
 * Returns: (transfer none): the numeric tables (the built-in ones,
 *   lf_tables_get_default())
 */
LfTables *
lf_session_get_tables(LfSession *self);

/**
 * lf_session_get_classes:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable) (element-type LfCareer): the
 *   CLASS*.CFG careers indexed by class number, %NULL when the data has
 *   none or they could not be read
 */
GPtrArray *
lf_session_get_classes(LfSession *self);

/**
 * lf_session_get_monsters:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): MONSTER.BSA, %NULL when absent
 */
LfMonsterFile *
lf_session_get_monsters(LfSession *self);

/**
 * lf_session_get_items_file:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): FALL.EXE's item templates, %NULL
 *   when FALL.EXE is absent or an unknown version
 */
LfItemsFile *
lf_session_get_items_file(LfSession *self);

/**
 * lf_session_get_item_templates:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): the item template table, %NULL
 *   without FALL.EXE templates
 */
LfItemTemplateTable *
lf_session_get_item_templates(LfSession *self);

/**
 * lf_session_get_enemies:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): the enemy catalog, %NULL when
 *   the data lacks it (no enemies spawn)
 */
LfEnemyCatalog *
lf_session_get_enemies(LfSession *self);

/**
 * lf_session_get_player:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): the player entity (a default
 *   character until lf_new_game_start() or a load replaces it); %NULL
 *   for a session not made by lf_session_new()
 */
LfPlayer *
lf_session_get_player(LfSession *self);

/**
 * lf_session_set_player:
 * @self: an #LfSession
 * @player: the new player entity (a reference is kept)
 *
 * Replaces the player (new game, load): the entity manager, loot system
 * and melee follow, `debug.god-mode` is applied, and the player name and
 * class of lf_session_get_player_name() follow the entity.
 */
void
lf_session_set_player(
	LfSession *self,
	LfPlayer  *player
);

/**
 * lf_session_is_player_dead:
 * @self: an #LfSession
 *
 * Returns: %TRUE once the player died (until a load or new game)
 */
gboolean
lf_session_is_player_dead(LfSession *self);

/**
 * lf_session_get_entities:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): the entity manager
 */
LfEntityManager *
lf_session_get_entities(LfSession *self);

/**
 * lf_session_get_loot:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): the loot system
 */
LfLootSystem *
lf_session_get_loot(LfSession *self);

/**
 * lf_session_get_melee:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): the player's melee state
 */
LfMelee *
lf_session_get_melee(LfSession *self);

/**
 * lf_session_get_save_game:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): the save slots
 */
LfSaveGame *
lf_session_get_save_game(LfSession *self);

/**
 * lf_session_play_sound:
 * @self: an #LfSession
 * @clip: a DAGGER.SND clip index (#LfSoundLibrary)
 * @position: (array fixed-size=3) (nullable): engine position, %NULL
 *   for a flat sound
 * @volume: 0..1
 *
 * Asks the presentation to play a sound: emits #LfSession::sound.  The
 * simulation never plays audio itself; headless runs ignore it.
 */
void
lf_session_play_sound(
	LfSession    *self,
	gint          clip,
	const gfloat *position,
	gfloat        volume
);

/**
 * lf_session_open_container:
 * @self: an #LfSession
 * @container: a container of the active space
 *
 * Emits #LfSession::container-opened (the loot window opens; scripts
 * take items with lf_loot_system_take()).  #LfLootSystem rolls random
 * contents once, when it places the container.
 */
void
lf_session_open_container(
	LfSession   *self,
	LfContainer *container
);

/**
 * LfSession::sound:
 * @session: the #LfSession
 * @clip: the DAGGER.SND clip index
 * @positional: whether @x, @y, @z are meaningful
 * @x: engine X
 * @y: engine Y
 * @z: engine Z
 * @volume: 0..1
 *
 * A sound request (lf_session_play_sound()); #LfSfx plays it.
 */

/**
 * LfSession::container-opened:
 * @session: the #LfSession
 * @container: the #LfContainer
 *
 * The player opened a container (lf_session_open_container()).
 */

/**
 * LfSession::player-died:
 * @session: the #LfSession
 * @killer: (nullable): the #LfEntity that killed the player
 *
 * The player died, after %LF_HOOK_PLAYER_DIED; the presentation shows
 * the death screen.
 */

/* ------------------------------------------------------------------ */
/* M4 contract (U4.0)                                                   */

/**
 * lf_session_get_progression:
 * @self: an #LfSession
 *
 * Skill tallies, level ups, fatigue and encumbrance of the player
 * (U4.3).  Stepped every tick after the enemies unless the player rests
 * or is dead; its state is the save section "progression".
 *
 * Returns: (transfer none): the progression
 */
LfProgression *
lf_session_get_progression(LfSession *self);

/**
 * lf_session_get_rest:
 * @self: an #LfSession
 *
 * Resting and loitering (U4.3).  While it rests the motor does not move
 * and lf_rest_step() runs instead of the progression.
 *
 * Returns: (transfer none): the rest state
 */
LfRest *
lf_session_get_rest(LfSession *self);

/**
 * lf_session_get_music:
 * @self: an #LfSession
 *
 * The song manager (U4.5), updated every tick; the windowed game plays
 * its choice through #LfMusicPlayer.
 *
 * Returns: (transfer none): the song manager
 */
LfMusic *
lf_session_get_music(LfSession *self);

/**
 * lf_session_get_ambience:
 * @self: an #LfSession
 *
 * Random ambient sounds (U4.5), updated every tick; they arrive as
 * #LfSession::sound.
 *
 * Returns: (transfer none): the ambience
 */
LfAmbience *
lf_session_get_ambience(LfSession *self);

/**
 * lf_session_get_lighting:
 * @self: an #LfSession
 *
 * The lights of the active space (U4.6), updated every tick; the
 * windowed game draws with them.
 *
 * Returns: (transfer none): the lighting
 */
LfLighting *
lf_session_get_lighting(LfSession *self);

/**
 * lf_session_get_magic:
 * @self: an #LfSession
 *
 * The magic system (M5): effect registry, standard spells, MAGIC.DEF and
 * the magic round clock, stepped every tick after the entities (each
 * game minute a magic round of the player and every entity, then the
 * effects' per-tick update) and reset on %LF_HOOK_NEW_GAME and
 * %LF_HOOK_LOAD.
 *
 * Returns: (transfer none) (nullable): the magic system, %NULL before
 *   the gameplay objects exist
 */
LfMagic *
lf_session_get_magic(LfSession *self);

/**
 * lf_session_get_spell_cast:
 * @self: an #LfSession
 *
 * The spell caster (M5): cast animations, releases, missiles; stepped
 * every tick after the entities, cleared on space changes, moved with
 * the floating origin.
 *
 * Returns: (transfer none) (nullable): the caster
 */
LfSpellCast *
lf_session_get_spell_cast(LfSession *self);

/*
 * Lanes applied by the M6 contract and M6 (docs/design/m6-contract.org).
 */

/**
 * lf_session_get_travel:
 * @self: an #LfSession
 *
 * Fast travel (M8 travel lane): discovered locations (each
 * %LF_HOOK_LOCATION_ENTER discovers the location), the travel options,
 * the ship; saved as section "travel".
 *
 * Returns: (transfer none) (nullable): the fast travel
 */
LfTravel *
lf_session_get_travel(LfSession *self);

/**
 * lf_session_get_encounters:
 * @self: an #LfSession
 *
 * Wandering monsters (M8 travel lane), stepped every tick after the rest
 * and progression (`world.random-encounters`); a new game and a load
 * prevent spawns at the arrival.
 *
 * Returns: (transfer none) (nullable): the encounters
 */
LfEncounters *
lf_session_get_encounters(LfSession *self);

/**
 * lf_session_get_weather:
 * @self: an #LfSession
 *
 * The regional weather (M8 travel lane), updated every tick before the
 * music, ambience and lighting read it (`world.weather` off keeps it
 * sunny); saved as section "weather".
 *
 * Returns: (transfer none) (nullable): the weather
 */
LfWeather *
lf_session_get_weather(LfSession *self);

/**
 * lf_session_get_automap:
 * @self: an #LfSession
 *
 * The automap of dungeons and interiors (M8 automap lane), attached to
 * the session (it follows #LfWorld::space-changed), updated every tick
 * after the player moved and before the enemies, emptied by a new game
 * and saved as section "automap".  `map.dungeon-memory` and
 * `debug.reveal-automap` apply.
 *
 * Returns: (transfer none) (nullable): the automap
 */
LfAutomap *
lf_session_get_automap(LfSession *self);

/**
 * lf_session_get_quest_machine:
 * @self: an #LfSession
 *
 * The quest machine (M7 quest lane) on the session's
 * #LfQuestSessionWorld, seeded from the session seed, updated every tick
 * after the world and the entities; its signals become the quest hooks
 * (%LF_HOOK_QUEST_STARTED ... %LF_HOOK_QUEST_REQUEST); saved as section
 * "quests".  It exists without quest data too (nothing loads by name).
 *
 * Returns: (transfer none) (nullable): the machine
 */
LfQuestMachine *
lf_session_get_quest_machine(LfSession *self);

/**
 * lf_session_get_quest_library:
 * @self: an #LfSession
 *
 * Where quests load from (`quests.source`, `quests.dfu-path`).
 *
 * Returns: (transfer none) (nullable): the library, %NULL when the
 *   configured sources are missing (reported at start)
 */
LfQuestLibrary *
lf_session_get_quest_library(LfSession *self);

/**
 * lf_session_get_quest_world:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): the quest world (game services of
 *   the quest machine)
 */
LfQuestSessionWorld *
lf_session_get_quest_world(LfSession *self);

/**
 * lf_session_get_quest_lists:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): the offerable quests (M6, U6.7),
 *   %NULL without a quest library
 */
LfQuestLists *
lf_session_get_quest_lists(LfSession *self);

/**
 * lf_session_get_factions:
 * @self: an #LfSession
 *
 * The factions with the player's reputation (M6, U6.2); reset by a new
 * game, saved as section "factions".  Without FACTION.TXT the table is
 * empty.
 *
 * Returns: (transfer none) (nullable): the faction table
 */
LfFactionTable *
lf_session_get_factions(LfSession *self);

/**
 * lf_session_get_guilds:
 * @self: an #LfSession
 *
 * Guild memberships (M6, U6.2), stepped every tick, reset by a new game,
 * saved as section "guilds".
 *
 * Returns: (transfer none) (nullable): the guild manager
 */
LfGuildManager *
lf_session_get_guilds(LfSession *self);

/**
 * lf_session_get_buildings:
 * @self: an #LfSession
 *
 * The buildings of the town at the player's map pixel (M6, U6.2),
 * following %LF_HOOK_LOCATION_ENTER; saved as section "buildings".
 *
 * Returns: (transfer none) (nullable): the building directory
 */
LfBuildingDirectory *
lf_session_get_buildings(LfSession *self);

/**
 * lf_session_get_npcs:
 * @self: an #LfSession
 *
 * The people of the active space (M6, U6.3): attached to the session,
 * stepped every tick after the player moved, moved with the floating
 * origin, clicked by lf_session_activate() (a person in reach comes
 * before the activation's objects); saved as section "npcs".
 *
 * Returns: (transfer none) (nullable): the NPC manager
 */
LfNpcManager *
lf_session_get_npcs(LfSession *self);

/**
 * lf_session_get_macros:
 * @self: an #LfSession
 *
 * Returns: (transfer none) (nullable): the text macro expander (M6,
 *   U6.4)
 */
LfMacros *
lf_session_get_macros(LfSession *self);

/**
 * lf_session_get_talk:
 * @self: an #LfSession
 *
 * Conversations, topics and rumours (M6, U6.4); reset by a new game,
 * saved as section "talk".
 *
 * Returns: (transfer none) (nullable): the talk manager
 */
LfTalkManager *
lf_session_get_talk(LfSession *self);

/**
 * lf_session_get_economy:
 * @self: an #LfSession
 *
 * Shops, the bank, taverns and training (M6, U6.5), stepped every tick,
 * reset by a new game, saved as section "economy".
 *
 * Returns: (transfer none) (nullable): the economy
 */
LfEconomy *
lf_session_get_economy(LfSession *self);

/**
 * lf_session_get_crime:
 * @self: an #LfSession
 *
 * The law (M6, U6.6): crimes, legal reputation, guards, arrests;
 * stepped every tick, reset by a new game, saved as section "crime".
 *
 * Returns: (transfer none) (nullable): the crime system
 */
LfCrimeSystem *
lf_session_get_crime(LfSession *self);

/* --- M7 contract: the lanes and the main quest --- */

/**
 * lf_session_get_movement:
 * @self: an #LfSession
 *
 * Breath, drowning, the motor's live skills, climbing and swimming
 * tallies and fatigue, water sounds (movement lane, owned since the M7
 * contract); saved as section "movement" (%LF_MOVEMENT_SAVE_SECTION).
 *
 * Returns: (transfer none) (nullable): the movement rules
 */
LfMovement *
lf_session_get_movement(LfSession *self);

/**
 * lf_session_get_curses:
 * @self: an #LfSession
 *
 * Vampirism and lycanthropy (special lane): updated every tick after
 * the law, reset by a new game, adopted from the player after a load
 * without its section; saved as section "curses".  Its videos go to the
 * cinematics, its quests to the quest machine, its transformations and
 * cures to %LF_HOOK_CURSE_CHANGED.
 *
 * Returns: (transfer none) (nullable): the curse keeper
 */
LfCurses *
lf_session_get_curses(LfSession *self);

/**
 * lf_session_get_daedra_summoning:
 * @self: an #LfSession
 *
 * The Daedra summoning service (special lane): reset by a new game,
 * saved as section "daedra"; an accepted Daedra quest starts with the
 * summoner's faction; every summoning emits %LF_HOOK_DAEDRA_SUMMONED.
 *
 * Returns: (transfer none) (nullable): the summoning service
 */
LfDaedraSummoning *
lf_session_get_daedra_summoning(LfSession *self);

/**
 * lf_session_get_cinematics:
 * @self: an #LfSession
 *
 * The in-game cinematics (M7): quests' videos, curses' videos, endings.
 * Without a presenter every request finishes on the next tick.
 *
 * Returns: (transfer none) (nullable): the cinematics queue
 */
LfCinematics *
lf_session_get_cinematics(LfSession *self);

/**
 * lf_session_get_main_quest:
 * @self: an #LfSession
 *
 * The main quest's companion (M7): endings, completion, story rules;
 * updated every tick after the quest machine, reset by a new game, saved
 * as section "mainquest".
 *
 * Returns: (transfer none) (nullable): the main quest
 */
LfMainQuest *
lf_session_get_main_quest(LfSession *self);

/**
 * lf_session_suppress_enemy_spawns:
 * @self: an #LfSession
 *
 * The next space change arrives without enemies: the space's placed
 * enemies are removed right after they spawn (their %LF_HOOK_ENTITY_SPAWNED
 * has fired) and wandering monsters keep away for the arrival (the
 * vampire's wake in a cemetery: DFU PlayerEnterExit without imported
 * enemies, PreventEnemySpawns).
 */
void
lf_session_suppress_enemy_spawns(LfSession *self);

/**
 * lf_session_revive_player:
 * @self: an #LfSession
 * @health: the health the player comes back with
 *
 * M11 (U11.5, death.mode respawn): the dead player lives again
 * (lf_entity_revive()) and lf_session_is_player_dead() turns %FALSE.
 * Where the player stands and what it lost are #LfCombatFeel's.
 *
 * Returns: %FALSE without a player
 */
gboolean
lf_session_revive_player(
	LfSession *self,
	gint       health
);

/**
 * LfSessionInputFilter:
 * @session: the session
 * @input: the tick's movement intent (the look's yaw and pitch set)
 * @delta: the tick's seconds
 * @user_data: the filter's data
 *
 * Sees the player's input before the motor (M15: a ship's helm).
 *
 * Returns: %TRUE when the filter took the input: the motor does not
 *   step this tick
 */
typedef gboolean (*LfSessionInputFilter)(
	LfSession          *session,
	const LfMotorInput *input,
	gdouble             delta,
	gpointer            user_data
);

/**
 * lf_session_set_input_filter:
 * @self: an #LfSession
 * @filter: (nullable) (scope notified) (closure user_data): the filter, %NULL for none
 * @user_data: data for @filter
 * @notify: (nullable): frees @user_data when the filter is replaced
 *
 * M15 (U15.1): one filter sees the player's input every tick before the
 * motor steps (the sea's helm); setting another replaces it.
 */
void
lf_session_set_input_filter(
	LfSession            *self,
	LfSessionInputFilter  filter,
	gpointer              user_data,
	GDestroyNotify        notify
);

/* --- M22 (U22.1): pause and simulation speed --- */

/**
 * lf_session_set_paused:
 * @self: an #LfSession
 * @paused: %TRUE to hold the simulation
 *
 * A paused session runs no tick: lf_session_step() returns 0 (the
 * window keeps drawing, the control socket keeps answering).  Used by
 * the control layer's `pause` and `resume` commands.
 */
void
lf_session_set_paused(
	LfSession *self,
	gboolean   paused
);

/**
 * lf_session_get_paused:
 * @self: an #LfSession
 *
 * Returns: %TRUE while lf_session_set_paused() holds the simulation
 */
gboolean
lf_session_get_paused(LfSession *self);

/**
 * lf_session_set_time_scale:
 * @self: an #LfSession
 * @scale: simulated seconds per real second, clamped to
 *   %LF_SESSION_MIN_TIME_SCALE .. %LF_SESSION_MAX_TIME_SCALE (1: real
 *   time)
 *
 * Speeds the simulation up or slows it down: lf_session_step() scales
 * its delta and runs up to %LF_SESSION_MAX_TICKS_PER_STEP times the
 * scale (rounded up) ticks per step.  The game clock's own rate
 * (`world.time-scale`) is unchanged; everything simply runs faster.
 */
void
lf_session_set_time_scale(
	LfSession *self,
	gdouble    scale
);

/**
 * lf_session_get_time_scale:
 * @self: an #LfSession
 *
 * Returns: the simulation speed (1 by default)
 */
gdouble
lf_session_get_time_scale(LfSession *self);

G_END_DECLS

#endif /* LF_SESSION_H */

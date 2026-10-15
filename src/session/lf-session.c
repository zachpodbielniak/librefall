/*
 * lf-session.c - the GPU-free simulation root
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The session owns everything a running game needs without a window:
 * the world archives, the asset store, the world clock, the world and
 * its collision, the player motor, the action system, the activation,
 * the quick-start character, a seeded random source and the queue of
 * quests waiting for the quest machine (M7).  LfGame (U2.4) presents a
 * session; `librefall --no-window --new-game` runs it headless through
 * lf_session_run_headless().
 *
 * Time model (see LfSession in lf-session.h): lf_session_step() runs
 * whole simulation ticks.  With a fixed dt the step delta feeds an
 * accumulator so the simulation is deterministic regardless of frame
 * timing; otherwise one tick of the clamped frame delta runs.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* a step's accumulator may undershoot one fixed dt by rounding noise;
 * this much slack still counts as a full tick */
#define LF_SESSION_DT_EPSILON (1e-9)

/* the headless loop's frame length without a fixed dt (60 Hz) */
#define LF_SESSION_HEADLESS_DT (1.0 / 60.0)

/* Daggerfall Unity's StreamingWorld start-up passes (main.c --overworld) */
#define LF_SESSION_COAST_PASSES     (2)
#define LF_SESSION_SMOOTH_THRESHOLD (20)

struct _LfSession {
	GObject         parent_instance;

	LfConfig       *config;      /* owned */
	LfHookBus      *hooks;       /* owned */
	LfVfs          *vfs;         /* owned */
	LfAssets       *assets;      /* owned */
	LfMapsFile     *maps;        /* owned */
	LfBlocksFile   *blocks;      /* owned */
	LfWoodsFile    *woods;       /* owned, nullable */
	LfWorldTime    *clock;       /* owned */
	LfWorld        *world;       /* owned */
	LfPlayerMotor  *motor;       /* owned */
	LfActionSystem *actions;     /* owned */
	LfActivation   *activation;  /* owned */
	GRand          *rand;        /* owned */
	GPtrArray      *quests;      /* owned gchar *, NULL-terminated */
	gchar          *player_name;
	gchar          *player_class;
	LfMotorInput    input;       /* latched; yaw replaced per tick */
	gfloat          yaw;
	gfloat          pitch;
	gdouble         fixed_dt;
	gdouble         accumulator;
	gdouble         time;
	guint64         ticks;
	guint32         seed;
	gint            exit_code;
	gboolean        quit;
};

G_DEFINE_FINAL_TYPE(LfSession, lf_session, G_TYPE_OBJECT)

enum {
	SIGNAL_MESSAGE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_session_dispose(GObject *object)
{
	LfSession *self;

	self = LF_SESSION(object);

	/* dependants first: activation and actions hold the world */
	g_clear_object(&self->activation);
	g_clear_object(&self->actions);
	g_clear_object(&self->motor);
	g_clear_object(&self->world);
	g_clear_object(&self->clock);
	g_clear_object(&self->assets);
	g_clear_object(&self->woods);
	g_clear_object(&self->blocks);
	g_clear_object(&self->maps);
	g_clear_object(&self->vfs);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_session_parent_class)->dispose(object);
}

static void
lf_session_finalize(GObject *object)
{
	LfSession *self;

	self = LF_SESSION(object);
	g_free(self->player_name);
	g_free(self->player_class);
	g_clear_pointer(&self->quests, g_ptr_array_unref);
	g_clear_pointer(&self->rand, g_rand_free);

	G_OBJECT_CLASS(lf_session_parent_class)->finalize(object);
}

static void
lf_session_class_init(LfSessionClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_session_dispose;
	object_class->finalize = lf_session_finalize;

	/* documented in lf-session.h (LfSession::message) */
	signals[SIGNAL_MESSAGE] = g_signal_new("message",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_session_init(LfSession *self)
{
	/* the quest queue is kept NULL-terminated for the getter */
	self->quests = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(self->quests, NULL);
}

/* ------------------------------------------------------------------ */
/* Construction                                                         */

/*
 * forward_message:
 * "message" of LfActivation / LfActionSystem -> LfSession::message.
 */
static void
forward_message(
	GObject     *source,
	const gchar *text,
	gpointer     user_data
){
	(void)source;
	if (text != NULL)
		lf_session_post_message(LF_SESSION(user_data), text);
}

/*
 * on_space_changed:
 * Every transition, whoever started it (a new game, an activated door,
 * a script, a teleport action), puts the player at the world's arrival
 * point facing its heading; the pitch is kept.  LfWorld never moves the
 * player itself (docs/world/spaces.org).
 */
static void
on_space_changed(
	LfWorld  *world,
	LfSpace   space,
	LfSpace   previous,
	gpointer  user_data
){
	LfSession *self;
	LfArrivalPoint arrival;

	(void)space;
	(void)previous;
	self = LF_SESSION(user_data);
	if (!lf_world_get_arrival(world, &arrival))
		return;
	lf_session_teleport_player(self, arrival.position);
	lf_session_set_player_look(self, arrival.yaw, self->pitch);
}

/*
 * on_teleport_player:
 * "teleport-player" of LfActivation (ladders) and LfActionSystem
 * (teleport actions): feet position and heading in engine space.
 */
static void
on_teleport_player(
	GObject  *source,
	gdouble   x,
	gdouble   y,
	gdouble   z,
	gdouble   yaw,
	gpointer  user_data
){
	LfSession *self;
	gfloat feet[3];

	(void)source;
	self = LF_SESSION(user_data);
	feet[0] = (gfloat)x;
	feet[1] = (gfloat)y;
	feet[2] = (gfloat)z;
	lf_session_teleport_player(self, feet);
	lf_session_set_player_look(self, (gfloat)yaw, self->pitch);
}

/*
 * seed_random:
 * debug.seed > 0 is used as is; 0 derives a seed from the clocks.  A
 * derived seed is never 0, so lf_session_get_seed() always reports a
 * value that reproduces the run when given back as debug.seed.
 */
static void
seed_random(
	LfSession *self,
	gint       configured
){
	guint64 mix;

	if (configured > 0) {
		self->seed = (guint32)configured;
	} else {
		mix = (guint64)g_get_real_time() ^ ((guint64)g_get_monotonic_time() << 17);
		self->seed = (guint32)(mix ^ (mix >> 32));
		/* debug.seed is a non-negative gint: stay inside it */
		self->seed &= (guint32)G_MAXINT;
		if (self->seed == 0)
			self->seed = 1;
	}
	self->rand = g_rand_new_with_seed(self->seed);
}

/*
 * open_archives:
 * MAPS.BSA (its sibling CLIMATE.PAK / POLITIC.PAK attach themselves)
 * and BLOCKS.BSA are required; WOODS.WLD is optional: without it the
 * dungeon and interiors still work, only the streamed exterior is
 * unavailable (LfWorld reports that when it is asked for one).  A file
 * that exists but cannot be read is always an error.
 */
static gboolean
open_archives(
	LfSession  *self,
	GError    **error
){
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *blocks_path = NULL;
	g_autofree gchar *woods_path = NULL;

	maps_path = lf_vfs_find_arena2(self->vfs, "MAPS.BSA");
	blocks_path = lf_vfs_find_arena2(self->vfs, "BLOCKS.BSA");
	if (maps_path == NULL || blocks_path == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s missing from %s", maps_path == NULL ? "MAPS.BSA" : "BLOCKS.BSA",
		            lf_vfs_get_arena2_path(self->vfs));
		return FALSE;
	}

	self->maps = lf_maps_file_new_from_file(maps_path, error);
	if (self->maps == NULL)
		return FALSE;
	self->blocks = lf_blocks_file_new_from_file(blocks_path, error);
	if (self->blocks == NULL)
		return FALSE;

	woods_path = lf_vfs_find_arena2(self->vfs, "WOODS.WLD");
	if (woods_path == NULL) {
		g_debug("session: WOODS.WLD missing from %s; no streamed exterior",
		        lf_vfs_get_arena2_path(self->vfs));
		return TRUE;
	}
	self->woods = lf_woods_file_new_from_file(woods_path, error);
	if (self->woods == NULL)
		return FALSE;

	/* StreamingWorld start-up: soften coasts and location surroundings */
	lf_terrain_dilate_coastal_climate(self->maps, LF_SESSION_COAST_PASSES);
	if (!lf_terrain_smooth_location_neighbourhood(self->woods, self->maps,
	                                              LF_SESSION_SMOOTH_THRESHOLD, error))
		return FALSE;
	return TRUE;
}

LfSession *
lf_session_new(
	LfConfig   *config,
	LfHookBus  *hooks,
	LfVfs      *vfs,
	GError    **error
){
	g_autoptr(LfSession) self = NULL;
	gint seed;
	gdouble fixed_dt;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	self = (LfSession *)g_object_new(LF_TYPE_SESSION, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->vfs = (LfVfs *)g_object_ref(vfs);

	/* --- data: a failure here drops the half-built session --- */
	if (!open_archives(self, error))
		return NULL;
	self->assets = lf_assets_new(vfs, hooks);

	/* --- simulation: clock, world, player, interaction --- */
	self->clock = lf_world_time_new_from_config(config);
	self->world = lf_world_new(config, hooks, self->assets, self->maps, self->blocks,
	                           self->woods, self->clock);
	self->motor = lf_player_motor_new(config, hooks);
	lf_player_motor_set_collision_world(self->motor, lf_world_get_collision(self->world));
	self->actions = lf_action_system_new(hooks, self->world);
	self->activation = lf_activation_new(config, hooks, self->world, self->actions);

	/* player-facing messages of both end up on LfSession::message */
	g_signal_connect_object(self->activation, "message", G_CALLBACK(forward_message),
	                        self, (GConnectFlags)0);
	g_signal_connect_object(self->actions, "message", G_CALLBACK(forward_message),
	                        self, (GConnectFlags)0);

	/* the player follows transitions, ladders and teleport actions */
	g_signal_connect_object(self->world, "space-changed", G_CALLBACK(on_space_changed),
	                        self, (GConnectFlags)0);
	g_signal_connect_object(self->activation, "teleport-player", G_CALLBACK(on_teleport_player),
	                        self, (GConnectFlags)0);
	g_signal_connect_object(self->actions, "teleport-player", G_CALLBACK(on_teleport_player),
	                        self, (GConnectFlags)0);

	/* --- time and randomness (debug.seed, debug.fixed-dt) --- */
	g_object_get(config, "debug-seed", &seed, "debug-fixed-dt", &fixed_dt, NULL);
	seed_random(self, seed);
	lf_session_set_fixed_dt(self, fixed_dt);
	lf_world_time_poll_changes(self->clock);

	/* the camera rig's default heading: looking north (-Z) */
	self->yaw = 180.0f;
	self->pitch = 0.0f;

	g_debug("session: seed %u, fixed dt %g", self->seed, self->fixed_dt);
	return (LfSession *)g_steal_pointer(&self);
}

/* ------------------------------------------------------------------ */
/* Ticks                                                                */

static void
emit_delta(
	LfSession   *self,
	LfHookPoint  point,
	gdouble      delta
){
	g_autoptr(LfHookEvent) event = NULL;

	if (lf_hook_bus_get_handler_count(self->hooks, point) == 0)
		return;
	event = lf_hook_event_new(point);
	lf_hook_event_set_double(event, "delta", delta);
	lf_hook_bus_emit(self->hooks, event);
}

/* time-of-day: hour, day, month, year (day and month zero-based) */
static void
emit_time_of_day(LfSession *self)
{
	g_autoptr(LfHookEvent) event = NULL;

	if (lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_TIME_OF_DAY) == 0)
		return;
	event = lf_hook_event_new(LF_HOOK_TIME_OF_DAY);
	lf_hook_event_set_int(event, "hour", lf_world_time_get_hour(self->clock));
	lf_hook_event_set_int(event, "day", lf_world_time_get_day(self->clock));
	lf_hook_event_set_int(event, "month", lf_world_time_get_month(self->clock));
	lf_hook_event_set_int(event, "year", lf_world_time_get_year(self->clock));
	lf_hook_bus_emit(self->hooks, event);
}

/*
 * run_tick:
 * One simulation tick of @delta seconds, in the documented order:
 * pre-update, motor, world (floating origin follows the motor),
 * actions, clock, post-update, counters.
 */
static void
run_tick(
	LfSession *self,
	gdouble    delta
){
	LfMotorInput input;
	gfloat feet[3];
	gfloat offset[3];

	emit_delta(self, LF_HOOK_PRE_UPDATE, delta);

	/* --- player: the latched intent with the session's look --- */
	input = self->input;
	input.yaw = self->yaw;
	lf_player_motor_step(self->motor, &input, (gfloat)delta);
	self->input.jump = FALSE;

	/* --- world: streaming, scene animation, floating origin --- */
	lf_player_motor_get_position(self->motor, feet);
	if (lf_world_update(self->world, feet, delta, offset))
		lf_player_motor_translate(self->motor, offset);

	/* --- doors, platforms and their collision --- */
	lf_action_system_update(self->actions, (gfloat)delta);

	/* --- world clock --- */
	lf_world_time_update(self->clock, delta);
	if (lf_world_time_poll_changes(self->clock) & LF_WORLD_TIME_CHANGE_HOUR)
		emit_time_of_day(self);

	emit_delta(self, LF_HOOK_POST_UPDATE, delta);
	self->time += delta;
	self->ticks++;
}

/*
 * lf_session_step:
 * Fixed dt: the delta feeds the accumulator, whole ticks run (at most
 * LF_SESSION_MAX_TICKS_PER_STEP, the rest of the backlog is dropped).
 * Variable: one tick of the delta clamped to [0, LF_SESSION_MAX_DELTA].
 * A quit request stops after the tick that made it.
 */
guint
lf_session_step(
	LfSession *self,
	gdouble    delta
){
	guint ran;

	g_return_val_if_fail(LF_IS_SESSION(self), 0);

	if (!isfinite(delta) || delta < 0.0)
		delta = 0.0;

	if (self->fixed_dt <= 0.0) {
		run_tick(self, MIN(delta, LF_SESSION_MAX_DELTA));
		return 1;
	}

	ran = 0;
	self->accumulator += delta;
	while (self->accumulator + LF_SESSION_DT_EPSILON >= self->fixed_dt &&
	       ran < LF_SESSION_MAX_TICKS_PER_STEP && !self->quit) {
		run_tick(self, self->fixed_dt);
		self->accumulator -= self->fixed_dt;
		ran++;
	}

	/* a backlog beyond the cap is dropped (keeping the partial tick);
	 * rounding slack never leaves the accumulator negative */
	if (ran == LF_SESSION_MAX_TICKS_PER_STEP && self->accumulator >= self->fixed_dt)
		self->accumulator = fmod(self->accumulator, self->fixed_dt);
	if (self->accumulator < 0.0)
		self->accumulator = 0.0;
	return ran;
}

/*
 * lf_session_run_headless:
 * Frames step by the fixed dt (exactly one tick each) or 1/60 s.  The
 * quit flag is checked before every frame, so a quit requested before
 * the loop (a script's top level) runs no frame at all.
 */
gboolean
lf_session_run_headless(
	LfSession  *self,
	guint       frames,
	GError    **error
){
	gdouble dt;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	dt = self->fixed_dt > 0.0 ? self->fixed_dt : LF_SESSION_HEADLESS_DT;
	for (i = 0; frames == 0 || i < frames; i++) {
		if (self->quit)
			break;
		lf_session_step(self, dt);
	}
	g_debug("session: headless loop ended after %u frame(s), %" G_GUINT64_FORMAT " tick(s)",
	        i, self->ticks);
	return TRUE;
}

/* the first request wins, so a failing assert's code is not overwritten */
void
lf_session_request_quit(
	LfSession *self,
	gint       exit_code
){
	g_return_if_fail(LF_IS_SESSION(self));

	if (self->quit)
		return;
	self->quit = TRUE;
	self->exit_code = exit_code;
}

gboolean
lf_session_get_quit_requested(
	LfSession *self,
	gint      *exit_code
){
	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);

	if (exit_code != NULL)
		*exit_code = self->exit_code;
	return self->quit;
}

guint64
lf_session_get_tick_count(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0);

	return self->ticks;
}

gdouble
lf_session_get_time(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0.0);

	return self->time;
}

gdouble
lf_session_get_fixed_dt(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0.0);

	return self->fixed_dt;
}

/* a change of tick length forgets the partial tick of the old length */
void
lf_session_set_fixed_dt(
	LfSession *self,
	gdouble    fixed_dt
){
	g_return_if_fail(LF_IS_SESSION(self));

	self->fixed_dt = (isfinite(fixed_dt) && fixed_dt > 0.0) ? fixed_dt : 0.0;
	self->accumulator = 0.0;
}

/* ------------------------------------------------------------------ */
/* Randomness                                                           */

guint32
lf_session_get_seed(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0);

	return self->seed;
}

/* an empty range [begin, begin) yields begin without consuming a draw */
gint32
lf_session_random_int_range(
	LfSession *self,
	gint32     begin,
	gint32     end
){
	g_return_val_if_fail(LF_IS_SESSION(self), begin);

	if (end <= begin || self->rand == NULL)
		return begin;
	return g_rand_int_range(self->rand, begin, end);
}

gdouble
lf_session_random_double(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0.0);

	if (self->rand == NULL)
		return 0.0;
	return g_rand_double(self->rand);
}

/* ------------------------------------------------------------------ */
/* The player                                                           */

void
lf_session_set_player_input(
	LfSession          *self,
	const LfMotorInput *input
){
	g_return_if_fail(LF_IS_SESSION(self));

	if (input == NULL)
		memset(&self->input, 0, sizeof(self->input));
	else
		self->input = *input;
}

/* yaw is normalised to [0, 360) like LfCameraRig; pitch clamped */
void
lf_session_set_player_look(
	LfSession *self,
	gfloat     yaw,
	gfloat     pitch
){
	g_return_if_fail(LF_IS_SESSION(self));

	if (!isfinite(yaw))
		yaw = 0.0f;
	if (!isfinite(pitch))
		pitch = 0.0f;
	self->yaw = fmodf(yaw, 360.0f);
	if (self->yaw < 0.0f)
		self->yaw += 360.0f;
	self->pitch = CLAMP(pitch, -89.0f, 89.0f);
}

void
lf_session_get_player_look(
	LfSession *self,
	gfloat    *yaw,
	gfloat    *pitch
){
	g_return_if_fail(LF_IS_SESSION(self));

	if (yaw != NULL)
		*yaw = self->yaw;
	if (pitch != NULL)
		*pitch = self->pitch;
}

void
lf_session_get_player_position(
	LfSession *self,
	gfloat    *feet
){
	g_return_if_fail(LF_IS_SESSION(self));
	g_return_if_fail(feet != NULL);

	if (self->motor == NULL) {
		memset(feet, 0, 3 * sizeof(gfloat));
		return;
	}
	lf_player_motor_get_position(self->motor, feet);
}

void
lf_session_teleport_player(
	LfSession    *self,
	const gfloat *feet
){
	g_return_if_fail(LF_IS_SESSION(self));
	g_return_if_fail(feet != NULL);

	if (self->motor != NULL)
		lf_player_motor_set_position(self->motor, feet);
}

/*
 * lf_session_activate:
 * The look direction is LfCameraRig's forward vector:
 * (sin yaw cos pitch, sin pitch, cos yaw cos pitch).
 */
gboolean
lf_session_activate(
	LfSession           *self,
	LfActivationResult  *out_result,
	GError             **error
){
	gfloat eye[3];
	gfloat direction[3];
	gfloat yaw;
	gfloat pitch;

	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* a session made without lf_session_new() has no player or world */
	if (self->motor == NULL || self->activation == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "the session has no player to activate with (not made by lf_session_new)");
		return FALSE;
	}

	yaw = (gfloat)((gdouble)self->yaw * G_PI / 180.0);
	pitch = (gfloat)((gdouble)self->pitch * G_PI / 180.0);
	direction[0] = sinf(yaw) * cosf(pitch);
	direction[1] = sinf(pitch);
	direction[2] = cosf(yaw) * cosf(pitch);
	lf_player_motor_get_eye_position(self->motor, eye);

	return lf_activation_activate(self->activation, eye, direction, out_result, error);
}

const gchar *
lf_session_get_player_name(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->player_name;
}

const gchar *
lf_session_get_player_class(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->player_class;
}

void
lf_session_set_player_character(
	LfSession   *self,
	const gchar *name,
	const gchar *class_name
){
	gchar *new_name;
	gchar *new_class;

	g_return_if_fail(LF_IS_SESSION(self));

	/* copy first: @name may be the current record */
	new_name = (name != NULL && class_name != NULL) ? g_strdup(name) : NULL;
	new_class = (name != NULL && class_name != NULL) ? g_strdup(class_name) : NULL;
	g_free(self->player_name);
	g_free(self->player_class);
	self->player_name = new_name;
	self->player_class = new_class;
}

/* ------------------------------------------------------------------ */
/* Pending quests (M7 starts them)                                      */

void
lf_session_add_pending_quest(
	LfSession   *self,
	const gchar *quest_name
){
	guint i;

	g_return_if_fail(LF_IS_SESSION(self));
	g_return_if_fail(quest_name != NULL && *quest_name != '\0');

	/* the last slot is the terminator */
	for (i = 0; i + 1 < self->quests->len; i++) {
		if (g_ascii_strcasecmp((const gchar *)g_ptr_array_index(self->quests, i), quest_name) == 0)
			return;
	}
	g_ptr_array_insert(self->quests, (gint)self->quests->len - 1, g_strdup(quest_name));
}

const gchar * const *
lf_session_get_pending_quests(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return (const gchar * const *)self->quests->pdata;
}

void
lf_session_clear_pending_quests(LfSession *self)
{
	g_return_if_fail(LF_IS_SESSION(self));

	g_ptr_array_set_size(self->quests, 0);
	g_ptr_array_add(self->quests, NULL);
}

/* ------------------------------------------------------------------ */
/* Getters and messages                                                 */

LfConfig *
lf_session_get_config(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->config;
}

LfHookBus *
lf_session_get_hooks(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->hooks;
}

LfVfs *
lf_session_get_vfs(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->vfs;
}

LfAssets *
lf_session_get_assets(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->assets;
}

LfWorld *
lf_session_get_world(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->world;
}

LfWorldTime *
lf_session_get_world_time(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->clock;
}

LfPlayerMotor *
lf_session_get_player_motor(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->motor;
}

LfActionSystem *
lf_session_get_action_system(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->actions;
}

LfActivation *
lf_session_get_activation(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->activation;
}

/* headless runs have no HUD: the debug log is the message line */
void
lf_session_post_message(
	LfSession   *session,
	const gchar *text
){
	g_return_if_fail(LF_IS_SESSION(session));
	g_return_if_fail(text != NULL);

	g_debug("session message: %s", text);
	g_signal_emit(session, signals[SIGNAL_MESSAGE], 0, text);
}

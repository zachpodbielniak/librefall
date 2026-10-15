/*
 * lf-game.c - the librefall game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LfGame is a plain GObject that owns a private subclass of libregnum's
 * LrgGame3DTemplate (LfGameWindow), so libregnum types stay out of
 * librefall's public headers.  Per frame (pre_update): poll input,
 * handle toggles, read the mouse, move the rig, point the libregnum
 * camera, animate the scene and emit the update hooks.  Drawing happens
 * in the active game state (inside the template's 3D pass) and the HUD
 * hook in draw_ui.
 *
 * On the overworld (lf_game_new_overworld()) the game also drives an
 * LfOverworld: the loading state loads and uploads the view distance,
 * pre_update feeds it the player's position after the rig moved and
 * applies floating origin shifts, and the world state draws it before
 * the features' scene.
 */

#include "librefall.h"

#include <libregnum.h>
#include <math.h>

#define LF_GAME_FAR_CLIP   (2000.0f)
#define LF_GAME_NEAR_CLIP  (0.05f)

/* --- private types --- */

#define LF_TYPE_GAME_WINDOW (lf_game_window_get_type())
G_DECLARE_FINAL_TYPE(LfGameWindow, lf_game_window, LF, GAME_WINDOW, LrgGame3DTemplate)

#define LF_TYPE_LOADING_STATE (lf_loading_state_get_type())
G_DECLARE_FINAL_TYPE(LfLoadingState, lf_loading_state, LF, LOADING_STATE, LrgGameState)

#define LF_TYPE_WORLD_STATE (lf_world_state_get_type())
G_DECLARE_FINAL_TYPE(LfWorldState, lf_world_state, LF, WORLD_STATE, LrgGameState)

struct _LfGame {
	GObject       parent_instance;

	LfConfig     *config;
	LfHookBus    *hooks;
	LfScene      *scene;
	LfOverworld  *overworld;    /* NULL for the single-scene viewer */
	LfInput      *input;
	LfCameraRig  *rig;
	GPtrArray    *features;     /* LfFeature, active while running */
	gchar        *title;
	LfGameWindow *window;
	gchar        *upload_error;
	gboolean      loading;      /* the loading state is current */
	gboolean      world_ready;  /* the world state is current */
	gboolean      captured;     /* the mouse is locked for looking */
	guint         mouse_settle; /* frames whose mouse delta is dropped */
};

struct _LfGameWindow {
	LrgGame3DTemplate  parent_instance;
	LfGame            *game;   /* borrowed: the owner outlives the window */
};

struct _LfLoadingState {
	LrgGameState  parent_instance;
	LfGame       *game;
	guint         frames;
};

struct _LfWorldState {
	LrgGameState  parent_instance;
	LfGame       *game;
};

G_DEFINE_FINAL_TYPE(LfGame, lf_game, G_TYPE_OBJECT)
G_DEFINE_FINAL_TYPE(LfGameWindow, lf_game_window, LRG_TYPE_GAME_3D_TEMPLATE)
G_DEFINE_FINAL_TYPE(LfLoadingState, lf_loading_state, LRG_TYPE_GAME_STATE)
G_DEFINE_FINAL_TYPE(LfWorldState, lf_world_state, LRG_TYPE_GAME_STATE)

static void
emit_with_double(
	LfHookBus   *hooks,
	LfHookPoint  point,
	const gchar *key,
	gdouble      value
){
	g_autoptr(LfHookEvent) event = NULL;

	if (lf_hook_bus_get_handler_count(hooks, point) == 0)
		return;
	event = lf_hook_event_new(point);
	lf_hook_event_set_double(event, key, value);
	lf_hook_bus_emit(hooks, event);
}

/*
 * update_overworld:
 * One overworld frame at the rig's position (the free camera's eye in
 * free mode, so streaming follows what is seen).  A floating origin
 * shift moves the rig and the flats of the features' scene with it.
 */
static void
update_overworld(
	LfGame  *game,
	gdouble  delta
){
	gfloat position[3];
	gfloat offset[3];
	guint i;

	if (lf_camera_rig_get_mode(game->rig) == LF_CAMERA_MODE_FREE)
		lf_camera_rig_get_eye(game->rig, position);
	else
		lf_camera_rig_get_player_position(game->rig, position);

	if (!lf_overworld_update(game->overworld, position, delta, offset))
		return;

	lf_camera_rig_translate(game->rig, offset);
	for (i = 0; i < lf_scene_get_flat_count(game->scene); i++) {
		gfloat flat[3];

		if (!lf_scene_get_flat(game->scene, i, NULL, NULL, flat))
			continue;
		flat[0] += offset[0];
		flat[1] += offset[1];
		flat[2] += offset[2];
		lf_scene_set_flat_position(game->scene, i, flat);
	}
}

/* --- shared state vfuncs --- */

/*
 * libregnum's LrgGameState requires enter, exit, update and draw; the
 * states below implement what they need and use these for the rest.
 */
static void
state_noop(LrgGameState *state)
{
	(void)state;
}

/* --- world state --- */

static void
lf_world_state_enter(LrgGameState *state)
{
	LfWorldState *self;
	g_autoptr(LfHookEvent) ready = NULL;

	self = LF_WORLD_STATE(state);
	self->game->loading = FALSE;
	self->game->world_ready = TRUE;

	ready = lf_hook_event_new(LF_HOOK_WORLD_READY);
	lf_hook_event_set_string(ready, "title", self->game->title);
	lf_hook_event_set_object(ready, "game", G_OBJECT(self->game));
	lf_hook_bus_emit(self->game->hooks, ready);
}

static void
lf_world_state_draw(LrgGameState *state)
{
	LfWorldState *self;
	gfloat eye[3];

	self = LF_WORLD_STATE(state);
	lf_camera_rig_get_eye(self->game->rig, eye);

	lf_hook_bus_emit_simple(self->game->hooks, LF_HOOK_PRE_DRAW);
	if (self->game->overworld != NULL)
		lf_overworld_draw(self->game->overworld, eye);
	lf_scene_draw(self->game->scene, eye);
	lf_hook_bus_emit_simple(self->game->hooks, LF_HOOK_POST_DRAW);
}

/* the world moves in the window's pre_update; nothing per state */
static void
lf_world_state_update(
	LrgGameState *state,
	gdouble       delta
){
	(void)state;
	(void)delta;
}

static void
lf_world_state_class_init(LfWorldStateClass *klass)
{
	LrgGameStateClass *state_class;

	state_class = LRG_GAME_STATE_CLASS(klass);
	state_class->enter = lf_world_state_enter;
	state_class->draw = lf_world_state_draw;
	state_class->update = lf_world_state_update;
	state_class->exit = state_noop;
}

static void
lf_world_state_init(LfWorldState *self)
{
	self->game = NULL;
}

/* --- loading state --- */

/*
 * The loading state lets one frame with the "Loading" text reach the
 * screen, then uploads the scene (which blocks) and switches to the
 * world state.
 */
static void
lf_loading_state_update(
	LrgGameState *state,
	gdouble       delta
){
	LfLoadingState *self;
	g_autoptr(GError) error = NULL;
	LfWorldState *world;

	(void)delta;
	self = LF_LOADING_STATE(state);
	if (++self->frames < 2)
		return;

	/* the overworld: whole view distance now, behind the loading text */
	if (self->game->overworld != NULL) {
		update_overworld(self->game, 0.0);
		lf_overworld_load_pending(self->game->overworld);
		if (!lf_overworld_upload(self->game->overworld, &error)) {
			self->game->upload_error = g_strdup(error->message);
			lrg_game_template_quit(LRG_GAME_TEMPLATE(self->game->window));
			return;
		}
	}

	if (!lf_scene_upload(self->game->scene, &error)) {
		self->game->upload_error = g_strdup(error->message);
		lrg_game_template_quit(LRG_GAME_TEMPLATE(self->game->window));
		return;
	}

	world = (LfWorldState *)g_object_new(LF_TYPE_WORLD_STATE, NULL);
	world->game = self->game;
	lrg_game_template_replace_state(LRG_GAME_TEMPLATE(self->game->window),
	                                LRG_GAME_STATE(world));
}

static void
lf_loading_state_class_init(LfLoadingStateClass *klass)
{
	LrgGameStateClass *state_class;

	/* the window's draw_ui shows the loading text; nothing in 3D */
	state_class = LRG_GAME_STATE_CLASS(klass);
	state_class->update = lf_loading_state_update;
	state_class->enter = state_noop;
	state_class->exit = state_noop;
	state_class->draw = state_noop;
}

static void
lf_loading_state_init(LfLoadingState *self)
{
	self->frames = 0;
}

/* --- the window (template subclass) --- */

static LrgGameState *
lf_game_window_create_initial_state(LrgGameTemplate *template)
{
	LfGameWindow *self;
	LfLoadingState *loading;

	self = LF_GAME_WINDOW(template);
	loading = (LfLoadingState *)g_object_new(LF_TYPE_LOADING_STATE, NULL);
	loading->game = self->game;
	self->game->loading = TRUE;
	return LRG_GAME_STATE(loading);
}

static void
lf_game_window_configure(LrgGameTemplate *template)
{
	LfGameWindow *self;
	LrgGame3DTemplate *t3d;
	gdouble fov;

	self = LF_GAME_WINDOW(template);
	t3d = LRG_GAME_3D_TEMPLATE(template);
	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->configure(template);

	/* title and size are set in lf_game_run(): the standalone host
	 * creates the window before configure runs */
	g_object_get(self->game->config, "video-fov", &fov, NULL);
	lrg_game_3d_template_set_fov(t3d, (gfloat)fov);
	lrg_game_3d_template_set_near_clip(t3d, LF_GAME_NEAR_CLIP);
	/* the overworld's far plane reaches the edge of the loaded terrain */
	if (self->game->overworld != NULL)
		lrg_game_3d_template_set_far_clip(t3d, MAX(LF_GAME_FAR_CLIP,
		                                           lf_overworld_get_draw_distance(self->game->overworld)));
	else
		lrg_game_3d_template_set_far_clip(t3d, LF_GAME_FAR_CLIP);
}

/* frames of mouse movement ignored after locking: the first deltas carry
 * the jump from wherever the pointer was to the lock position */
#define LF_GAME_MOUSE_SETTLE_FRAMES (2)

/* deltas beyond this (pixels per frame) are glitches, not looking */
#define LF_GAME_MOUSE_MAX_DELTA (400.0f)

/*
 * set_capture:
 * Locks or releases the pointer through the template's mouse look,
 * which grabs the game's own window only (never an embedding host's).
 */
static void
set_capture(
	LfGameWindow *self,
	gboolean      capture
){
	self->game->captured = capture;
	self->game->mouse_settle = LF_GAME_MOUSE_SETTLE_FRAMES;
	lrg_game_3d_template_set_mouse_look_enabled(LRG_GAME_3D_TEMPLATE(self), capture);
}

static void
lf_game_window_post_startup(LrgGameTemplate *template)
{
	LfGameWindow *self;
	g_autoptr(LrgCamera3D) camera = NULL;

	self = LF_GAME_WINDOW(template);
	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->post_startup(template);

	camera = lrg_camera3d_new();
	lrg_game_3d_template_set_camera(LRG_GAME_3D_TEMPLATE(template), camera);

	/* features add flats and hooks before the loading state uploads */
	self->game->features = lf_feature_activate_all(self->game, self->game->config);

	set_capture(self, TRUE);
}

static void
lf_game_window_shutdown(LrgGameTemplate *template)
{
	LfGameWindow *self;

	self = LF_GAME_WINDOW(template);
	if (self->game->features != NULL) {
		lf_feature_deactivate_all(self->game, self->game->features);
		g_clear_pointer(&self->game->features, g_ptr_array_unref);
	}
	/* GPU data goes while the window (and its context) still exists */
	if (self->game->overworld != NULL)
		lf_overworld_release_gpu(self->game->overworld);
	set_capture(self, FALSE);
	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->shutdown(template);
}

/*
 * lf_game_window_on_mouse_look:
 * The template reports pointer movement while the mouse is captured;
 * it turns the rig (right turns right, up looks up).  Deltas right
 * after capturing, and implausibly large ones, are dropped.
 */
static void
lf_game_window_on_mouse_look(
	LrgGame3DTemplate *template,
	gfloat             delta_x,
	gfloat             delta_y
){
	LfGame *game;
	gdouble sensitivity;
	gboolean invert;
	gfloat yaw;
	gfloat pitch;

	game = LF_GAME_WINDOW(template)->game;
	if (!game->world_ready || !game->captured || game->mouse_settle > 0)
		return;
	if (fabsf(delta_x) > LF_GAME_MOUSE_MAX_DELTA || fabsf(delta_y) > LF_GAME_MOUSE_MAX_DELTA)
		return;

	g_object_get(game->config,
	             "camera-mouse-sensitivity", &sensitivity,
	             "camera-invert-y", &invert,
	             NULL);

	lf_camera_rig_get_look(game->rig, &yaw, &pitch);
	yaw -= delta_x * (gfloat)sensitivity;
	pitch += (invert ? delta_y : -delta_y) * (gfloat)sensitivity;
	lf_camera_rig_set_look(game->rig, yaw, pitch);
}

/* a window that loses focus gives the pointer back */
static void
lf_game_window_on_focus_lost(LrgGameTemplate *template)
{
	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->on_focus_lost(template);
	if (LF_GAME_WINDOW(template)->game->captured)
		set_capture(LF_GAME_WINDOW(template), FALSE);
}

static void
lf_game_window_pre_update(
	LrgGameTemplate *template,
	gdouble          delta
){
	LfGameWindow *self;
	LfGame *game;
	LrgCamera3D *camera;
	LfRigInput move;
	gfloat eye[3];
	gfloat target[3];

	self = LF_GAME_WINDOW(template);
	game = self->game;

	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->pre_update(template, delta);
	if (!game->world_ready)
		return;

	emit_with_double(game->hooks, LF_HOOK_PRE_UPDATE, "delta", delta);

	/* the template already applied this frame's mouse look */
	if (game->mouse_settle > 0)
		game->mouse_settle--;

	lf_input_poll(game->input);

	/* Escape frees the pointer first and quits on a second press; a
	 * click into the window locks it again */
	if (lf_input_was_pressed(game->input, "pause")) {
		if (game->captured) {
			set_capture(self, FALSE);
		} else {
			lrg_game_template_quit(template);
			return;
		}
	} else if (!game->captured && grl_input_is_mouse_button_pressed(GRL_MOUSE_BUTTON_LEFT)) {
		set_capture(self, TRUE);
	}
	if (lf_input_was_pressed(game->input, "toggle-camera"))
		lf_camera_rig_toggle_person(game->rig);
	if (lf_input_was_pressed(game->input, "toggle-free-camera"))
		lf_camera_rig_toggle_free(game->rig);


	move.forward = (lf_input_is_down(game->input, "move-forward") ? 1.0f : 0.0f) -
	               (lf_input_is_down(game->input, "move-backward") ? 1.0f : 0.0f);
	move.right = (lf_input_is_down(game->input, "strafe-right") ? 1.0f : 0.0f) -
	             (lf_input_is_down(game->input, "strafe-left") ? 1.0f : 0.0f);
	move.up = (lf_input_is_down(game->input, "jump") ? 1.0f : 0.0f) -
	          (lf_input_is_down(game->input, "crouch") ? 1.0f : 0.0f);
	move.run = lf_input_is_down(game->input, "run");
	move.jump = lf_input_was_pressed(game->input, "jump");

	/* keyboard turning for players without a mouse */
	if (lf_input_is_down(game->input, "turn-left") || lf_input_is_down(game->input, "turn-right")) {
		gfloat yaw;
		gfloat pitch;
		gfloat turn;

		turn = 90.0f * (gfloat)delta;
		lf_camera_rig_get_look(game->rig, &yaw, &pitch);
		if (lf_input_is_down(game->input, "turn-left"))
			yaw += turn;
		if (lf_input_is_down(game->input, "turn-right"))
			yaw -= turn;
		lf_camera_rig_set_look(game->rig, yaw, pitch);
	}

	lf_camera_rig_update(game->rig, &move, (gfloat)delta);
	if (game->overworld != NULL)
		update_overworld(game, delta);

	camera = lrg_game_3d_template_get_camera(LRG_GAME_3D_TEMPLATE(template));
	lf_camera_rig_get_eye(game->rig, eye);
	lf_camera_rig_get_target(game->rig, target);
	lrg_camera3d_set_position_xyz(camera, eye[0], eye[1], eye[2]);
	lrg_camera3d_set_target_xyz(camera, target[0], target[1], target[2]);

	lf_scene_update(game->scene, (gfloat)delta);
	emit_with_double(game->hooks, LF_HOOK_POST_UPDATE, "delta", delta);
}

static void
lf_game_window_draw_ui(LrgGame3DTemplate *template)
{
	LfGameWindow *self;
	gint width;
	gint height;

	self = LF_GAME_WINDOW(template);
	lrg_game_template_get_window_size(LRG_GAME_TEMPLATE(template), &width, &height);

	if (self->game->loading) {
		g_autoptr(GrlColor) text = NULL;
		g_autofree gchar *line = NULL;

		text = grl_color_new(230, 220, 180, 255);
		line = g_strdup_printf("Loading %s...", self->game->title);
		grl_draw_text(line, 24, height / 2, 28, text);
		return;
	}

	if (lf_hook_bus_get_handler_count(self->game->hooks, LF_HOOK_DRAW_HUD) > 0) {
		g_autoptr(LfHookEvent) hud = NULL;

		hud = lf_hook_event_new(LF_HOOK_DRAW_HUD);
		lf_hook_event_set_int(hud, "width", width);
		lf_hook_event_set_int(hud, "height", height);
		lf_hook_bus_emit(self->game->hooks, hud);
	}
}

static void
lf_game_window_class_init(LfGameWindowClass *klass)
{
	LrgGameTemplateClass *template_class;
	LrgGame3DTemplateClass *t3d_class;

	template_class = LRG_GAME_TEMPLATE_CLASS(klass);
	t3d_class = LRG_GAME_3D_TEMPLATE_CLASS(klass);

	template_class->configure = lf_game_window_configure;
	template_class->post_startup = lf_game_window_post_startup;
	template_class->shutdown = lf_game_window_shutdown;
	template_class->pre_update = lf_game_window_pre_update;
	template_class->create_initial_state = lf_game_window_create_initial_state;
	template_class->on_focus_lost = lf_game_window_on_focus_lost;
	t3d_class->draw_ui = lf_game_window_draw_ui;
	t3d_class->on_mouse_look = lf_game_window_on_mouse_look;
}

static void
lf_game_window_init(LfGameWindow *self)
{
	self->game = NULL;
}

/* --- LfGame --- */

static void
lf_game_dispose(GObject *object)
{
	LfGame *self;

	self = LF_GAME(object);
	g_clear_object(&self->window);
	g_clear_pointer(&self->features, g_ptr_array_unref);
	g_clear_object(&self->input);
	g_clear_object(&self->rig);
	g_clear_object(&self->scene);
	g_clear_object(&self->overworld);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_game_parent_class)->dispose(object);
}

static void
lf_game_finalize(GObject *object)
{
	LfGame *self;

	self = LF_GAME(object);
	g_free(self->title);
	g_free(self->upload_error);

	G_OBJECT_CLASS(lf_game_parent_class)->finalize(object);
}

static void
lf_game_class_init(LfGameClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_game_dispose;
	object_class->finalize = lf_game_finalize;
}

static void
lf_game_init(LfGame *self)
{
	self->window = NULL;
	self->features = NULL;
	self->overworld = NULL;
}

/*
 * face_point:
 * Turns the rig level towards @target (yaw 0 looks down +Z, 90 down +X).
 */
static void
face_point(
	LfCameraRig  *rig,
	const gfloat *target
){
	gfloat feet[3];
	gfloat dx;
	gfloat dz;

	lf_camera_rig_get_player_position(rig, feet);
	dx = target[0] - feet[0];
	dz = target[2] - feet[2];
	if (fabsf(dx) < 1e-3f && fabsf(dz) < 1e-3f)
		return;
	lf_camera_rig_set_look(rig, atan2f(dx, dz) * (gfloat)(180.0 / G_PI), 0.0f);
}

LfGame *
lf_game_new(
	LfConfig    *config,
	LfHookBus   *hooks,
	LfScene     *scene,
	const gchar *title
){
	LfGame *self;
	gfloat start[3];

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_SCENE(scene), NULL);

	self = (LfGame *)g_object_new(LF_TYPE_GAME, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->scene = (LfScene *)g_object_ref(scene);
	self->title = g_strdup(title != NULL ? title : "librefall");
	self->input = lf_input_new(config, hooks);
	self->rig = lf_camera_rig_new(config, hooks);

	/* start markers are eye-level positions; the rig wants the feet */
	if (lf_scene_get_start(scene, start))
		start[1] -= LF_CAMERA_RIG_EYE_HEIGHT;
	else
		start[0] = start[1] = start[2] = 0.0f;
	lf_camera_rig_set_player_position(self->rig, start);

	/* look at the middle of what was built (a town from its edge) */
	if (lf_scene_get_flat_count(scene) > 0 ||
	    lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START) > 0) {
		gfloat min[3];
		gfloat max[3];
		gfloat middle[3];

		lf_scene_get_bounds(scene, min, max);
		middle[0] = (min[0] + max[0]) * 0.5f;
		middle[1] = (min[1] + max[1]) * 0.5f;
		middle[2] = (min[2] + max[2]) * 0.5f;
		face_point(self->rig, middle);
	}
	return self;
}

LfGame *
lf_game_new_overworld(
	LfConfig    *config,
	LfHookBus   *hooks,
	LfOverworld *overworld,
	const gchar *title
){
	g_autoptr(LfScene) scene = NULL;
	LfGame *self;
	gfloat start[3];

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_OVERWORLD(overworld), NULL);

	/* the features' scene starts empty; lf_game_new() wants one */
	scene = lf_scene_new(lf_overworld_get_assets(overworld), hooks);
	self = lf_game_new(config, hooks, scene, title);
	self->overworld = (LfOverworld *)g_object_ref(overworld);

	lf_overworld_get_start_position(overworld, start);
	lf_camera_rig_set_player_position(self->rig, start);

	/* start looking north (-Z), up the town from its start marker */
	if (lf_overworld_get_current_location(overworld) != NULL)
		lf_camera_rig_set_look(self->rig, 180.0f, 0.0f);
	lf_camera_rig_set_ground_func(self->rig, lf_overworld_ground_func,
	                              g_object_ref(overworld), g_object_unref);
	return self;
}

LfOverworld *
lf_game_get_overworld(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->overworld;
}

LfConfig *
lf_game_get_config(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->config;
}

LfHookBus *
lf_game_get_hooks(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->hooks;
}

LfScene *
lf_game_get_scene(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->scene;
}

LfCameraRig *
lf_game_get_rig(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->rig;
}

LfInput *
lf_game_get_input(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->input;
}

const gchar *
lf_game_get_title(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);
	return self->title;
}

gboolean
lf_game_run(
	LfGame  *self,
	GError **error
){
	g_autofree gchar *title = NULL;
	gint width;
	gint height;
	gchar *argv[2];
	gint status;

	g_return_val_if_fail(LF_IS_GAME(self), FALSE);

	self->window = (LfGameWindow *)g_object_new(LF_TYPE_GAME_WINDOW, NULL);
	self->window->game = self;

	/* libregnum's standalone host opens the window from these before
	 * the configure vfunc runs, so they must be set here */
	g_object_get(self->config,
	             "video-width", &width,
	             "video-height", &height,
	             NULL);
	title = g_strdup_printf("librefall - %s", self->title);
	lrg_game_template_set_title(LRG_GAME_TEMPLATE(self->window), title);
	lrg_game_template_set_window_size(LRG_GAME_TEMPLATE(self->window), width, height);

	/* librefall parsed its own command line already */
	argv[0] = (gchar *)"librefall";
	argv[1] = NULL;
	status = lrg_game_template_run(LRG_GAME_TEMPLATE(self->window), 1, argv);

	if (self->upload_error != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "uploading the scene failed: %s", self->upload_error);
		return FALSE;
	}
	if (status != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "game loop exited with status %d", status);
		return FALSE;
	}
	return TRUE;
}

/* --- M2 contract stubs (U2.0); implemented by U2.4 --- */

/*
 * lf_game_new_for_session:
 * Stub: presenting a session lands with U2.4.  Returns NULL so callers
 * report "not implemented" instead of opening an empty window.
 */
LfGame *
lf_game_new_for_session(
	LfConfig    *config,
	LfHookBus   *hooks,
	LfSession   *session,
	const gchar *title
){
	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	(void)title;
	return NULL;
}

/*
 * lf_game_get_session:
 * Stub: viewer games have no session.
 */
LfSession *
lf_game_get_session(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);

	return NULL;
}

/*
 * lf_game_get_ui:
 * Stub: no UI manager until U2.4/U2.7.
 */
LfUiManager *
lf_game_get_ui(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), NULL);

	return NULL;
}

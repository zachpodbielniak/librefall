/*
 * lf-game.c - the librefall game window (world viewer for now)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LfGame is a plain GObject that owns a private subclass of libregnum's
 * LrgGame3DTemplate (LfGameWindow below), so libregnum types stay out of
 * librefall's public headers.  The template drives the loop, camera
 * mode and mouse look; LfGameWindow adds the free camera, draws the
 * scene and emits the per-frame hooks.
 */

#include "librefall.h"

#include <libregnum.h>

#define LF_GAME_FAR_CLIP   (2000.0f)
#define LF_GAME_NEAR_CLIP  (0.05f)
#define LF_GAME_FAST       (4.0f)
#define LF_GAME_MOUSE_SCALE (0.0175f)  /* degrees per pixel -> template units */

/* --- the libregnum template subclass --- */

#define LF_TYPE_GAME_WINDOW (lf_game_window_get_type())
G_DECLARE_FINAL_TYPE(LfGameWindow, lf_game_window, LF, GAME_WINDOW, LrgGame3DTemplate)

struct _LfGameWindow {
	LrgGame3DTemplate  parent_instance;

	LfGame            *game;   /* borrowed: the owner outlives the window */
};

struct _LfGame {
	GObject       parent_instance;

	LfConfig     *config;
	LfHookBus    *hooks;
	LfScene      *scene;
	gchar        *title;
	LfGameWindow *window;
	gchar        *upload_error;
};

G_DEFINE_FINAL_TYPE(LfGameWindow, lf_game_window, LRG_TYPE_GAME_3D_TEMPLATE)
G_DEFINE_FINAL_TYPE(LfGame, lf_game, G_TYPE_OBJECT)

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

static void
lf_game_window_configure(LrgGameTemplate *template)
{
	LfGameWindow *self;
	LrgGame3DTemplate *t3d;
	gint width;
	gint height;
	gdouble fov;
	gdouble sensitivity;
	gboolean invert;

	self = LF_GAME_WINDOW(template);
	t3d = LRG_GAME_3D_TEMPLATE(template);
	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->configure(template);

	g_object_get(self->game->config,
	             "video-width", &width,
	             "video-height", &height,
	             "video-fov", &fov,
	             "camera-mouse-sensitivity", &sensitivity,
	             "camera-invert-y", &invert,
	             NULL);

	lrg_game_template_set_title(template, self->game->title);
	lrg_game_template_set_window_size(template, width, height);
	lrg_game_3d_template_set_fov(t3d, (gfloat)fov);
	lrg_game_3d_template_set_near_clip(t3d, LF_GAME_NEAR_CLIP);
	lrg_game_3d_template_set_far_clip(t3d, LF_GAME_FAR_CLIP);
	lrg_game_3d_template_set_mouse_sensitivity(t3d, (gfloat)sensitivity * LF_GAME_MOUSE_SCALE);
	lrg_game_3d_template_set_invert_y(t3d, invert);
}

static void
lf_game_window_post_startup(LrgGameTemplate *template)
{
	LfGameWindow *self;
	LrgGame3DTemplate *t3d;
	g_autoptr(LrgCamera3D) camera = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfHookEvent) ready = NULL;
	gfloat start[3];

	self = LF_GAME_WINDOW(template);
	t3d = LRG_GAME_3D_TEMPLATE(template);
	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->post_startup(template);

	/* the GL context exists now: upload textures and geometry */
	if (!lf_scene_upload(self->game->scene, &error)) {
		self->game->upload_error = g_strdup(error->message);
		lrg_game_template_quit(template);
		return;
	}

	if (!lf_scene_get_marker(self->game->scene, LF_SCENE_MARKER_START, 0, start)) {
		start[0] = 0.0f;
		start[1] = 2.0f;
		start[2] = 0.0f;
	}

	camera = lrg_camera3d_new();
	lrg_camera3d_set_position_xyz(camera, start[0], start[1], start[2]);
	lrg_game_3d_template_set_camera(t3d, camera);
	/* yaw 180 looks north (engine -Z) */
	lrg_game_3d_template_set_yaw(t3d, 180.0f);
	lrg_game_3d_template_set_pitch(t3d, 0.0f);
	lrg_game_3d_template_set_mouse_look_enabled(t3d, TRUE);

	ready = lf_hook_event_new(LF_HOOK_WORLD_READY);
	lf_hook_event_set_string(ready, "title", self->game->title);
	lf_hook_bus_emit(self->game->hooks, ready);
}

static void
lf_game_window_pre_update(
	LrgGameTemplate *template,
	gdouble          delta
){
	LfGameWindow *self;
	LrgGame3DTemplate *t3d;
	gfloat speed;
	gfloat step;

	self = LF_GAME_WINDOW(template);
	t3d = LRG_GAME_3D_TEMPLATE(template);

	emit_with_double(self->game->hooks, LF_HOOK_PRE_UPDATE, "delta", delta);

	/* mouse look and camera bookkeeping happen in the parent */
	LRG_GAME_TEMPLATE_CLASS(lf_game_window_parent_class)->pre_update(template, delta);

	if (grl_input_is_key_pressed(GRL_KEY_ESCAPE)) {
		lrg_game_template_quit(template);
		return;
	}

	/* free camera */
	speed = LF_GAME_FLY_SPEED;
	if (grl_input_is_key_down(GRL_KEY_LEFT_SHIFT))
		speed *= LF_GAME_FAST;
	step = speed * (gfloat)delta;

	if (grl_input_is_key_down(GRL_KEY_W))
		lrg_game_3d_template_move_forward(t3d, step);
	if (grl_input_is_key_down(GRL_KEY_S))
		lrg_game_3d_template_move_forward(t3d, -step);
	if (grl_input_is_key_down(GRL_KEY_D))
		lrg_game_3d_template_move_right(t3d, step);
	if (grl_input_is_key_down(GRL_KEY_A))
		lrg_game_3d_template_move_right(t3d, -step);
	if (grl_input_is_key_down(GRL_KEY_SPACE))
		lrg_game_3d_template_move_up(t3d, step);
	if (grl_input_is_key_down(GRL_KEY_C))
		lrg_game_3d_template_move_up(t3d, -step);

	lf_scene_update(self->game->scene, (gfloat)delta);
	emit_with_double(self->game->hooks, LF_HOOK_POST_UPDATE, "delta", delta);
}

static void
lf_game_window_draw_world(LrgGame3DTemplate *template)
{
	LfGameWindow *self;
	LrgCamera3D *camera;
	g_autoptr(GrlVector3) eye = NULL;
	gfloat position[3];

	self = LF_GAME_WINDOW(template);
	camera = lrg_game_3d_template_get_camera(template);
	if (camera == NULL)
		return;

	eye = lrg_camera3d_get_position(camera);
	position[0] = eye->x;
	position[1] = eye->y;
	position[2] = eye->z;

	lf_hook_bus_emit_simple(self->game->hooks, LF_HOOK_PRE_DRAW);
	lf_scene_draw(self->game->scene, position);
	lf_hook_bus_emit_simple(self->game->hooks, LF_HOOK_POST_DRAW);
}

static void
lf_game_window_draw_ui(LrgGame3DTemplate *template)
{
	LfGameWindow *self;
	g_autoptr(GrlColor) text = NULL;
	g_autofree gchar *line = NULL;
	gint width;
	gint height;

	self = LF_GAME_WINDOW(template);

	text = grl_color_new(230, 220, 180, 255);
	line = g_strdup_printf("%s  |  %u flats  |  WASD/Space/C move, Shift fast, Esc quit",
	                       self->game->title, lf_scene_get_flat_count(self->game->scene));
	grl_draw_text(line, 12, 12, 18, text);
	grl_draw_fps(12, 36);

	if (lf_hook_bus_get_handler_count(self->game->hooks, LF_HOOK_DRAW_HUD) > 0) {
		g_autoptr(LfHookEvent) hud = NULL;

		lrg_game_template_get_window_size(LRG_GAME_TEMPLATE(template), &width, &height);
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
	template_class->pre_update = lf_game_window_pre_update;
	t3d_class->draw_world = lf_game_window_draw_world;
	t3d_class->draw_ui = lf_game_window_draw_ui;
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
	g_clear_object(&self->scene);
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
}

LfGame *
lf_game_new(
	LfConfig    *config,
	LfHookBus   *hooks,
	LfScene     *scene,
	const gchar *title
){
	LfGame *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_SCENE(scene), NULL);

	self = (LfGame *)g_object_new(LF_TYPE_GAME, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->scene = (LfScene *)g_object_ref(scene);
	self->title = g_strdup(title != NULL ? title : "librefall");
	return self;
}

gboolean
lf_game_run(
	LfGame  *self,
	GError **error
){
	gchar *argv[2];
	gint status;

	g_return_val_if_fail(LF_IS_GAME(self), FALSE);

	self->window = (LfGameWindow *)g_object_new(LF_TYPE_GAME_WINDOW, NULL);
	self->window->game = self;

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

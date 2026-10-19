/*
 * lf-game-photo.c - photo mode in the game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.5 (docs/photo/00_index.org).  #LfPhoto (src/photo) owns
 * the rules; this file is the window's side of it:
 *
 *  - input: the photo-mode action (unbound by default) enters and
 *    leaves.  Entered, the game's own actions are suspended: the
 *    movement keys, the sticks and the mouse fly the photo camera (the
 *    session sees no input; with a frozen world it is not stepped at
 *    all), Tab frees the pointer for the panel and takes it back, Enter
 *    shoots (or, with the pointer free, acts on the panel's row), Escape
 *    leaves.  The panel takes the pointer (and the pad's UI pointer, the
 *    same one the menus use) and the arrow keys, Enter and Home while the
 *    pointer is free.  The pad's window buttons do the same (M21
 *    integration, U21.1 -> U21.5): Y (ui-right-click) is Tab, B (ui-back)
 *    leaves; flying, A (ui-click) shoots, the bumpers roll and the d-pad
 *    zooms up and down; on the panel the d-pad chooses and changes and A
 *    acts on the chosen row unless the stick's pointer is out.
 *  - the view: the 3D pass always draws into a render target of its own
 *    in photo mode (the grade, the vignette and grain and the depth of
 *    field are post passes); with the depth of field on it draws into a
 *    target whose depth buffer can be read, and the depth of field pass
 *    runs before the usual post passes (lf-game-look.c, which also adds
 *    the photo's grade, table and finish).  A requested photo is one
 *    frame rendered at the capture scale (up to 4x the window), read back
 *    and saved by #LfPhoto; the screen shows it afterwards.
 *  - the draw: the HUD, the weapon and the hands are skipped; the frame
 *    and the grid, the self timer's count, the shutter flash and the
 *    panel are drawn instead.
 */

#include "lf-game-private.h"
#include "online/lf-feature-online-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define PHOTO_STATE_KEY "lf-game-photo"

/* panel metrics are in multiples of the font size */
#define PANEL_WIDTH_EM   (19.5f)
#define PANEL_MARGIN     (16)

typedef struct {
	/* the panel */
	guint                selected;       /* index into the listed rows */
	gfloat               panel_rect[4];  /* x, y, width, height of the last draw */
	gfloat               row_top;        /* y of the first row of the last draw */
	gfloat               row_height;
	gint                 rows_n;
	LfPhotoRow           rows[LF_PHOTO_ROW_COUNT];

	/* what the entering changed in the rig */
	LfCameraMode         saved_rig_mode;

	/* the view */
	LrgPhotoDepthTarget *depth;          /* the depth of field's scene target */
	gboolean             depth_active;   /* this frame's 3D pass draws into it */
	gboolean             depth_failed;   /* no depth texture here: stop trying */
	GrlRenderTexture    *capture_rt;     /* the photo: the post passes' result */
	guint                capture_scale;  /* this frame renders the photo at this scale */
	gint                 window[2];
} PhotoState;

static void
photo_state_free(gpointer data)
{
	PhotoState *state;

	state = (PhotoState *)data;
	g_clear_object(&state->depth);
	g_clear_object(&state->capture_rt);
	g_free(state);
}

static PhotoState *
photo_state(LfGame *game)
{
	PhotoState *state;

	state = (PhotoState *)g_object_get_data(G_OBJECT(game), PHOTO_STATE_KEY);
	if (state == NULL) {
		state = g_new0(PhotoState, 1);
		g_object_set_data_full(G_OBJECT(game), PHOTO_STATE_KEY, state, photo_state_free);
	}
	return state;
}

/* the session's photo mode, NULL without a session */
static LfPhoto *
photo_of(LfGame *game)
{
	if (game->session == NULL)
		return NULL;
	return lf_photo_get_for_session(game->session);
}

gboolean
lf_game_photo_active(LfGame *game)
{
	LfPhoto *photo;

	photo = photo_of(game);
	return photo != NULL && lf_photo_is_active(photo);
}

gboolean
lf_game_photo_frozen(LfGame *game)
{
	LfPhoto *photo;

	photo = photo_of(game);
	return photo != NULL && lf_photo_is_frozen(photo);
}

gboolean
lf_game_photo_hud_hidden(LfGame *game)
{
	LfPhoto *photo;

	photo = photo_of(game);
	return photo != NULL && lf_photo_is_hud_hidden(photo);
}

/* --- entering and leaving --- */

/*
 * enter:
 * The rig goes to third person (so the player's body is drawn, see
 * lf_camera_rig_set_force_body()) and the photo camera starts where that
 * view is.
 */
static void
enter(LfGame *game)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgCamera3D) camera = NULL;
	g_autoptr(GrlVector3) position = NULL;
	g_autoptr(GrlVector3) target = NULL;
	LfRigInput still;
	LfPhoto *photo;
	PhotoState *state;
	gfloat eye[3];
	gfloat aim[3];

	photo = lf_photo_new_for_session(game->session);
	/* M21 integration (U21.5 -> M16): on a realm the world is the
	 * server's and runs on: photo mode only detaches the camera */
	{
		LfOnlineClient *client;
		LfOnlineState online;

		client = (LfOnlineClient *)g_object_get_data(G_OBJECT(game->session), LF_FEATURE_ONLINE_CLIENT_KEY);
		online = client != NULL ? lf_online_client_get_state(client) : LF_ONLINE_STATE_OFFLINE;
		lf_photo_set_can_freeze(photo, online != LF_ONLINE_STATE_ONLINE &&
		                               online != LF_ONLINE_STATE_CONNECTING &&
		                               online != LF_ONLINE_STATE_AUTHENTICATING);
	}
	state = photo_state(game);
	state->saved_rig_mode = lf_camera_rig_get_mode(game->rig);
	lf_camera_rig_set_mode(game->rig, LF_CAMERA_MODE_THIRD_PERSON);
	lf_camera_rig_set_force_body(game->rig, TRUE);
	memset(&still, 0, sizeof(still));
	lf_camera_rig_update(game->rig, &still, 0.0f);
	lf_camera_rig_get_eye(game->rig, eye);
	lf_camera_rig_get_target(game->rig, aim);

	camera = lrg_camera3d_new();
	position = grl_vector3_new(eye[0], eye[1], eye[2]);
	target = grl_vector3_new(aim[0], aim[1], aim[2]);
	lrg_camera3d_set_position(camera, position);
	lrg_camera3d_set_target(camera, target);
	{
		gdouble fov;

		g_object_get(game->config, "video-fov", &fov, NULL);
		lrg_camera3d_set_fovy(camera, (gfloat)fov);
	}
	if (!lf_photo_enter(photo, camera, &error)) {
		g_warning("photo mode: %s", error->message);
		lf_camera_rig_set_force_body(game->rig, FALSE);
		lf_camera_rig_set_mode(game->rig, state->saved_rig_mode);
		return;
	}
	state->selected = 0;
	/* the pointer is the panel's until Tab gives the mouse to the camera */
	lf_game_set_capture(game, FALSE);
}

/* leaves: the rig and the camera are as the game had them */
static void
leave(LfGame *game)
{
	LrgCamera3D *camera;
	LfPhoto *photo;
	PhotoState *state;
	g_autoptr(GrlVector3) up = NULL;
	gdouble fov;

	photo = photo_of(game);
	state = photo_state(game);
	if (photo != NULL)
		lf_photo_exit(photo);
	lf_camera_rig_set_force_body(game->rig, FALSE);
	lf_camera_rig_set_mode(game->rig, state->saved_rig_mode);
	camera = lrg_game_3d_template_get_camera(LRG_GAME_3D_TEMPLATE(game->window));
	g_object_get(game->config, "video-fov", &fov, NULL);
	lrg_camera3d_set_fovy(camera, (gfloat)fov);
	up = grl_vector3_new(0.0f, 1.0f, 0.0f);
	lrg_camera3d_set_up(camera, up);
	state->capture_scale = 0;
	state->depth_active = FALSE;
	/* the depth target is big: give it back */
	g_clear_object(&state->depth);
	g_clear_object(&state->capture_rt);
	lf_game_set_capture(game, TRUE);
}

/* --- the panel's input --- */

/* the pointer the way the menus see it: the mouse, or the pad's UI pointer */
static void
panel_pointer(
	LfGame *game,
	gfloat *x,
	gfloat *y,
	gboolean *pressed
){
	gint width;
	gint height;

	*x = (gfloat)grl_input_get_mouse_x();
	*y = (gfloat)grl_input_get_mouse_y();
	width = height = 0;
	lrg_game_template_get_window_size(LRG_GAME_TEMPLATE(game->window), &width, &height);
	game->pad_pointer = lf_controls_pointer(&game->controls, game->input, game->config,
	                                        game->frame_delta, *x, *y, width, height, x, y);
	game->pad_pointer_at[0] = *x;
	game->pad_pointer_at[1] = *y;
	*pressed = grl_input_is_mouse_button_pressed(GRL_MOUSE_BUTTON_LEFT) ||
	           lf_input_was_pressed(game->input, "ui-click");
}

/* the panel's rows and the selection kept in range */
static void
refresh_rows(
	LfPhoto    *photo,
	PhotoState *state
){
	state->rows_n = (gint)lf_photo_list_rows(photo, state->rows);
	if (state->rows_n > 0 && state->selected >= (guint)state->rows_n)
		state->selected = (guint)state->rows_n - 1;
}

/* the keys and the pointer on the panel while the pointer is free */
static void
panel_input(
	LfGame     *game,
	LfPhoto    *photo,
	PhotoState *state
){
	gboolean fast;
	gboolean pressed;
	gfloat x;
	gfloat y;
	gfloat wheel;

	refresh_rows(photo, state);
	fast = lf_input_is_down(game->input, "run");

	/* the keys (and the pad's d-pad): the arrows choose and change,
	 * Enter acts, Home resets the camera */
	if ((grl_input_is_key_pressed(GRL_KEY_DOWN) || lf_input_was_pressed(game->input, "ui-nav-down")) &&
	    state->rows_n > 0)
		state->selected = (state->selected + 1) % (guint)state->rows_n;
	if ((grl_input_is_key_pressed(GRL_KEY_UP) || lf_input_was_pressed(game->input, "ui-nav-up")) &&
	    state->rows_n > 0)
		state->selected = (state->selected + (guint)state->rows_n - 1) % (guint)state->rows_n;
	if (state->rows_n > 0) {
		LfPhotoRow row;

		row = state->rows[state->selected];
		if (grl_input_is_key_pressed(GRL_KEY_LEFT) || lf_input_was_pressed(game->input, "ui-nav-left"))
			(void)lf_photo_row_step(photo, row, -1, fast);
		if (grl_input_is_key_pressed(GRL_KEY_RIGHT) || lf_input_was_pressed(game->input, "ui-nav-right"))
			(void)lf_photo_row_step(photo, row, 1, fast);
		if (grl_input_is_key_pressed(GRL_KEY_ENTER) || grl_input_is_key_pressed(GRL_KEY_KP_ENTER))
			(void)lf_photo_row_activate(photo, row);
	}

	/* the pointer: hover chooses, a click in the left third steps down,
	 * the right third up, the middle (and a button anywhere) acts; the
	 * wheel steps the row under it */
	panel_pointer(game, &x, &y, &pressed);
	/* the pad's confirm button with the stick's pointer away: the chosen row */
	if (pressed && !game->pad_pointer && lf_input_get_last_device(game->input) == LF_INPUT_DEVICE_GAMEPAD &&
	    lf_input_was_pressed(game->input, "ui-click")) {
		if (state->rows_n > 0)
			(void)lf_photo_row_activate(photo, state->rows[state->selected]);
		return;
	}
	wheel = grl_input_get_mouse_wheel_move();
	if (x >= state->panel_rect[0] && x < state->panel_rect[0] + state->panel_rect[2] &&
	    y >= state->row_top && state->row_height > 0.0f && state->rows_n > 0) {
		gint index;

		index = (gint)((y - state->row_top) / state->row_height);
		if (index >= 0 && index < state->rows_n) {
			LfPhotoRow row;
			gfloat local;

			state->selected = (guint)index;
			row = state->rows[index];
			if (wheel != 0.0f)
				(void)lf_photo_row_step(photo, row, wheel > 0.0f ? 1 : -1, fast);
			if (pressed) {
				local = (x - state->panel_rect[0]) / state->panel_rect[2];
				if (lf_photo_row_is_button(row) || (local >= 0.4f && local <= 0.7f))
					(void)lf_photo_row_activate(photo, row);
				else
					(void)lf_photo_row_step(photo, row, local < 0.4f ? -1 : 1, fast);
			}
			return;
		}
	}
	/* a click in the world gives the mouse to the camera */
	if (pressed && !game->pad_pointer && !(x >= state->panel_rect[0] && x < state->panel_rect[0] +
	                                       state->panel_rect[2] && y >= state->panel_rect[1] &&
	                                       y < state->panel_rect[1] + state->panel_rect[3]))
		lf_game_set_capture(game, TRUE);
}

/* the keys of the captured pointer: the camera's own */
static void
camera_keys(
	LfGame                   *game,
	LfPhoto                  *photo,
	LrgPhotoCameraController *camera
){
	gfloat wheel;

	/* Enter, or the pad's confirm button, shoots */
	if (grl_input_is_key_pressed(GRL_KEY_ENTER) || grl_input_is_key_pressed(GRL_KEY_KP_ENTER) ||
	    lf_input_was_pressed(game->input, "ui-click")) {
		g_autoptr(GError) error = NULL;

		if (!lrg_photo_mode_shoot(lf_photo_get_mode(photo), &error))
			lf_session_post_message(game->session, error->message);
	}
	if (grl_input_is_key_pressed(GRL_KEY_HOME))
		lrg_photo_camera_controller_reset(camera);
	/* zoom: Page Up / Down or the d-pad; roll: [ ] or the bumpers */
	if (grl_input_is_key_down(GRL_KEY_PAGE_UP) || lf_input_is_down(game->input, "ui-nav-up"))
		lrg_photo_camera_controller_zoom(camera, 0.05f);
	if (grl_input_is_key_down(GRL_KEY_PAGE_DOWN) || lf_input_is_down(game->input, "ui-nav-down"))
		lrg_photo_camera_controller_zoom(camera, -0.05f);
	if (grl_input_is_key_down(GRL_KEY_LEFT_BRACKET) || lf_input_is_down(game->input, "ui-tab-previous"))
		lrg_photo_camera_controller_set_roll(camera, lrg_photo_camera_controller_get_roll(camera) - 0.8f);
	if (grl_input_is_key_down(GRL_KEY_RIGHT_BRACKET) || lf_input_is_down(game->input, "ui-tab-next"))
		lrg_photo_camera_controller_set_roll(camera, lrg_photo_camera_controller_get_roll(camera) + 0.8f);
	wheel = grl_input_get_mouse_wheel_move();
	if (wheel != 0.0f)
		lrg_photo_camera_controller_zoom(camera, wheel * 0.3f);
}

gboolean
lf_game_input_photo(
	LfGame  *game,
	gdouble  delta
){
	LfPhoto *photo;
	PhotoState *state;
	gboolean toggle;

	if (game->session == NULL || game->window == NULL || !game->world_ready)
		return FALSE;
	photo = photo_of(game);
	toggle = lf_input_was_pressed(game->input, "photo-mode");

	if (photo == NULL || !lf_photo_is_active(photo)) {
		/* the action is the way in, never while a window or a cinematic holds the game */
		if (!toggle || (game->ui != NULL && lf_ui_windows_any_open(game->ui)) ||
		    game->cinematic != NULL)
			return FALSE;
		enter(game);
		photo = photo_of(game);
		return photo != NULL && lf_photo_is_active(photo);
	}

	/* the way out: the action again, Escape (pause) or the pad's back */
	if (toggle || lf_input_was_pressed(game->input, "pause") || lf_input_was_pressed(game->input, "ui-back")) {
		leave(game);
		return FALSE;
	}

	state = photo_state(game);
	/* Tab, or the pad's Y (ui-right-click), swaps the camera and the panel */
	if (grl_input_is_key_pressed(GRL_KEY_TAB) || lf_input_was_pressed(game->input, "ui-right-click"))
		lf_game_set_capture(game, !game->captured);
	if (game->captured) {
		LrgPhotoCameraController *camera;

		camera = lrg_photo_mode_get_camera_controller(lf_photo_get_mode(photo));
		if (camera != NULL)
			camera_keys(game, photo, camera);
		/* the sticks and keys fly it in lf_game_photo_controls() */
	} else {
		panel_input(game, photo, state);
	}
	lf_photo_update(photo, delta);
	/* the panel's "leave" button */
	if (!lf_photo_is_active(photo)) {
		leave(game);
		return FALSE;
	}
	return TRUE;
}

/*
 * lf_game_photo_controls:
 * What apply_controls() does for the rig, for the photo camera: this
 * frame's keys, sticks and mouse look move and turn it (only while the
 * mouse is the camera's), and nothing reaches the player.
 */
void
lf_game_photo_controls(
	LfGame  *game,
	gdouble  delta
){
	LrgPhotoCameraController *camera;
	LfPhoto *photo;
	gdouble smoothing;
	gfloat mouse_yaw;
	gfloat mouse_pitch;
	gfloat speed;

	photo = photo_of(game);
	if (photo == NULL)
		return;
	camera = lrg_photo_mode_get_camera_controller(lf_photo_get_mode(photo));
	lf_controls_frame(&game->controls, game->input, game->config, (gfloat)delta, &game->frame_controls);
	g_object_get(game->config, "controls-mouse-smoothing", &smoothing, NULL);
	lf_controls_take_mouse_look(&game->controls, smoothing, (gfloat)delta, &mouse_yaw, &mouse_pitch);
	if (camera != NULL && game->captured) {
		speed = (gfloat)delta * (game->frame_controls.run ? 3.0f : 1.0f);
		lrg_photo_camera_controller_move_forward(camera, game->frame_controls.forward * speed);
		lrg_photo_camera_controller_move_right(camera, game->frame_controls.right * speed);
		lrg_photo_camera_controller_move_up(camera, game->frame_controls.up * speed);
		lrg_photo_camera_controller_rotate(camera, game->frame_controls.turn + mouse_yaw,
		                                   game->frame_controls.pitch + mouse_pitch);
	}
	/* the player stands still: nothing of the above reaches the session */
	memset(&game->frame_controls, 0, sizeof(game->frame_controls));
}

/*
 * lf_game_photo_session_input:
 * The session's input while photo mode holds the player: none (the
 * player stands still and keeps his look).
 */
void
lf_game_photo_session_input(LfGame *game)
{
	LfMotorInput input;
	gfloat yaw;
	gfloat pitch;

	memset(&input, 0, sizeof(input));
	lf_camera_rig_get_look(game->rig, &yaw, &pitch);
	input.yaw = yaw;
	lf_session_set_player_input(game->session, &input);
	lf_session_set_player_look(game->session, yaw, pitch);
}

/* the template's camera is the photo camera's */
void
lf_game_photo_camera(
	LfGame      *game,
	LrgCamera3D *camera
){
	g_autoptr(GrlVector3) position = NULL;
	g_autoptr(GrlVector3) target = NULL;
	g_autoptr(GrlVector3) up = NULL;
	LrgCamera3D *source;
	LfPhoto *photo;

	photo = photo_of(game);
	if (photo == NULL)
		return;
	source = lrg_photo_mode_get_camera(lf_photo_get_mode(photo));
	if (source == NULL)
		return;
	position = lrg_camera3d_get_position(source);
	target = lrg_camera3d_get_target(source);
	up = lrg_camera3d_get_up(source);
	lrg_camera3d_set_position(camera, position);
	lrg_camera3d_set_target(camera, target);
	lrg_camera3d_set_up(camera, up);
	lrg_camera3d_set_fovy(camera, lrg_camera3d_get_fovy(source));
	/* the lens needs the near and far planes to read the depth buffer */
	lrg_photo_dof_set_clip(lrg_photo_mode_get_dof(lf_photo_get_mode(photo)),
	                       lrg_game_3d_template_get_near_clip(LRG_GAME_3D_TEMPLATE(game->window)),
	                       lrg_game_3d_template_get_far_clip(LRG_GAME_3D_TEMPLATE(game->window)));
}

/* --- the view --- */

/*
 * lf_game_photo_view_frame:
 * Photo mode's 3D view always draws into a window sized target (the
 * photo passes need one) with none of the retro, render scale or 4:3
 * options; a requested photo draws at the capture scale.
 */
gboolean
lf_game_photo_view_frame(
	LfGame      *game,
	gint         width,
	gint         height,
	LfViewFrame *out
){
	PhotoState *state;
	LfPhoto *photo;
	guint scale;

	photo = photo_of(game);
	if (photo == NULL || !lf_photo_is_active(photo) || width <= 0 || height <= 0)
		return FALSE;
	state = photo_state(game);
	state->window[0] = width;
	state->window[1] = height;

	/* a requested photo: this frame is the photograph */
	scale = 1;
	if (lrg_photo_mode_is_capture_pending(lf_photo_get_mode(photo))) {
		gint w;
		gint h;

		scale = lrg_photo_mode_get_capture_size(lf_photo_get_mode(photo), width, height, &w, &h);
		state->capture_scale = scale;
	}
	memset(out, 0, sizeof(*out));
	out->target_width = width * (gint)scale;
	out->target_height = height * (gint)scale;
	out->point = FALSE;
	out->x = 0.0f;
	out->y = 0.0f;
	out->width = (gfloat)width;
	out->height = (gfloat)height;
	out->camera_aspect = 0.0f;
	return TRUE;
}

/* the depth of field is wanted and possible this frame */
static gboolean
dof_wanted(
	LfGame     *game,
	PhotoState *state
){
	LfPhoto *photo;

	photo = photo_of(game);
	return photo != NULL && lf_photo_is_active(photo) && !state->depth_failed &&
	       lrg_photo_dof_get_enabled(lrg_photo_mode_get_dof(lf_photo_get_mode(photo)));
}

/*
 * lf_game_photo_begin_scene:
 * Called where the 3D pass would begin its render texture: with the depth
 * of field on the scene is drawn into the depth target instead and %TRUE
 * says so.
 */
gboolean
lf_game_photo_begin_scene(
	LfGame *game,
	gint    width,
	gint    height
){
	g_autoptr(GError) error = NULL;
	PhotoState *state;

	state = photo_state(game);
	state->depth_active = FALSE;
	if (!dof_wanted(game, state))
		return FALSE;
	if (state->depth != NULL && (lrg_photo_depth_target_get_width(state->depth) != width ||
	                             lrg_photo_depth_target_get_height(state->depth) != height))
		g_clear_object(&state->depth);
	if (state->depth == NULL) {
		state->depth = lrg_photo_depth_target_new(width, height, &error);
		if (state->depth == NULL) {
			/* no depth texture here: the photo goes without the blur */
			g_warning("photo mode: depth of field unavailable: %s", error->message);
			state->depth_failed = TRUE;
			return FALSE;
		}
	}
	lrg_photo_depth_target_begin(state->depth);
	state->depth_active = TRUE;
	return TRUE;
}

/*
 * lf_game_photo_end_scene:
 * Called where the 3D pass ends its render texture: the depth target's
 * colour goes through the depth of field into @target (the texture the
 * post passes read), else @target simply ends.
 */
void
lf_game_photo_end_scene(
	LfGame           *game,
	GrlRenderTexture *target
){
	g_autoptr(GrlColor) black = NULL;
	PhotoState *state;
	GrlRectangle dest;

	state = photo_state(game);
	if (!state->depth_active) {
		grl_render_texture_end(target);
		return;
	}
	state->depth_active = FALSE;
	lrg_photo_depth_target_end(state->depth);

	/* the scene through the lens into the render texture */
	dest.x = 0.0f;
	dest.y = 0.0f;
	dest.width = (gfloat)grl_render_texture_get_width(target);
	dest.height = (gfloat)grl_render_texture_get_height(target);
	black = grl_color_new(0, 0, 0, 255);
	grl_render_texture_begin(target);
	grl_draw_clear_background(black);
	(void)lrg_photo_dof_draw_target(lrg_photo_mode_get_dof(lf_photo_get_mode(photo_of(game))),
	                                state->depth, &dest);
	grl_render_texture_end(target);
}

/*
 * lf_game_photo_capture_view:
 * The photo: when a capture was requested for this frame the post passes
 * draw into a render texture of the capture's size instead of the screen,
 * it is read back and saved, and the screen shows it.  Returns %TRUE when
 * it drew the view (the caller then must not).
 */
gboolean
lf_game_photo_capture_view(
	LfGame             *game,
	GrlTexture         *texture,
	const GrlRectangle *src,
	const GrlRectangle *dst,
	gint                width,
	gint                height
){
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	PhotoState *state;
	LfPhoto *photo;
	GrlRectangle full;
	GrlRectangle all;
	GrlVector2 origin;
	GrlColor white;
	gint cw;
	gint ch;

	state = photo_state(game);
	photo = photo_of(game);
	if (photo == NULL || state->capture_scale == 0)
		return FALSE;
	state->capture_scale = 0;
	if (!lrg_photo_mode_is_capture_pending(lf_photo_get_mode(photo)))
		return FALSE;

	cw = (gint)fabsf(src->width);
	ch = (gint)fabsf(src->height);
	if (state->capture_rt != NULL && (grl_render_texture_get_width(state->capture_rt) != cw ||
	                                  grl_render_texture_get_height(state->capture_rt) != ch))
		g_clear_object(&state->capture_rt);
	if (state->capture_rt == NULL)
		state->capture_rt = grl_render_texture_new(cw, ch);
	if (state->capture_rt == NULL || !grl_render_texture_is_valid(state->capture_rt)) {
		g_clear_object(&state->capture_rt);
		lf_photo_abort_capture(photo, "the graphics card could not make a picture this big");
		return FALSE;
	}

	/* the post passes into the photo's own texture, at its full size */
	full.x = 0.0f;
	full.y = 0.0f;
	full.width = (gfloat)cw;
	full.height = (gfloat)ch;
	origin.x = 0.0f;
	origin.y = 0.0f;
	white.r = 255;
	white.g = 255;
	white.b = 255;
	white.a = 255;
	if (!lf_game_look_draw_view_into(game, texture, src, &full, state->capture_rt)) {
		grl_render_texture_begin(state->capture_rt);
		grl_draw_texture_pro(texture, src, &full, &origin, 0.0f, &white);
		grl_render_texture_end(state->capture_rt);
	}

	/* gaps (G10): the 2D weather overlays (the lightning flash, the fog veil), which the window draws over
	 * the view, are in the photo too: drawn into the capture at its size */
	if (game->weather_view != NULL) {
		grl_render_texture_begin(state->capture_rt);
		lf_weather_view_set_flash_scale(game->weather_view, (gfloat)lf_a11y_get_flash_intensity(game->config));
		lf_weather_view_draw(game->weather_view, cw, ch);
		grl_render_texture_end(state->capture_rt);
	}

	/* read back (flipped the right way up) and saved with the frame baked in */
	image = grl_texture_to_image(grl_render_texture_get_texture(state->capture_rt));
	if (image == NULL) {
		lf_photo_abort_capture(photo, "the picture could not be read back");
	} else {
		grl_image_flip_vertical(image);
		/* the passes leave the scene's alpha: a photo is opaque */
		{
			gsize bytes;
			guint8 *pixels;
			gsize i;

			pixels = grl_image_get_pixels(image, &bytes);
			for (i = 3; pixels != NULL && i < bytes; i += 4)
				pixels[i] = 255;
		}
		path = lf_photo_finish_capture(photo, image, &error);
		if (path == NULL)
			g_warning("photo mode: %s", error->message);
		else
			g_message("photo %s (%dx%d)", path, cw, ch);
	}

	/* the screen shows the photo it took */
	all.x = 0.0f;
	all.y = 0.0f;
	all.width = (gfloat)cw;
	all.height = -(gfloat)ch;
	(void)width;
	(void)height;
	grl_draw_texture_pro(grl_render_texture_get_texture(state->capture_rt), &all, dst, &origin, 0.0f, &white);
	return TRUE;
}

/* --- the grade --- */

gboolean
lf_game_photo_wants_grade(LfGame *game)
{
	LfPhoto *photo;

	photo = photo_of(game);
	return photo != NULL && lf_photo_is_active(photo) &&
	       !lrg_photo_look_is_identity(lrg_photo_mode_get_look(lf_photo_get_mode(photo)));
}

/*
 * lf_game_photo_adjust_grade:
 * The photo's adjustments on top of the options' grade: exposure,
 * temperature, tint and lift add, contrast, saturation and gamma
 * multiply, and a photo look table replaces the time of day's.
 */
void
lf_game_photo_adjust_grade(
	LfGame        *game,
	LrgColorGrade *effect
){
	LrgPhotoLook *look;
	LfPhoto *photo;
	gfloat lr;
	gfloat lg;
	gfloat lb;
	gfloat gr;
	gfloat gg;
	gfloat gb;

	photo = photo_of(game);
	if (photo == NULL || !lf_photo_is_active(photo))
		return;
	look = lrg_photo_mode_get_look(lf_photo_get_mode(photo));
	lrg_color_grade_set_exposure(effect, lrg_color_grade_get_exposure(effect) + lrg_photo_look_get_exposure(look));
	lrg_color_grade_set_contrast(effect, lrg_color_grade_get_contrast(effect) * lrg_photo_look_get_contrast(look));
	lrg_color_grade_set_saturation(effect, lrg_color_grade_get_saturation(effect) *
	                                       lrg_photo_look_get_saturation(look));
	lrg_color_grade_set_temperature(effect, CLAMP(lrg_color_grade_get_temperature(effect) +
	                                              lrg_photo_look_get_temperature(look), -1.0f, 1.0f));
	lrg_color_grade_set_tint(effect, CLAMP(lrg_color_grade_get_tint(effect) + lrg_photo_look_get_tint(look),
	                                       -1.0f, 1.0f));
	lrg_color_grade_get_lift(effect, &lr, &lg, &lb);
	lrg_color_grade_set_lift(effect, lr + lrg_photo_look_get_lift(look), lg + lrg_photo_look_get_lift(look),
	                         lb + lrg_photo_look_get_lift(look));
	lrg_color_grade_get_gamma(effect, &gr, &gg, &gb);
	lrg_color_grade_set_gamma(effect, gr * lrg_photo_look_get_gamma(look), gg * lrg_photo_look_get_gamma(look),
	                          gb * lrg_photo_look_get_gamma(look));
	if (lrg_photo_look_get_lut(look) != NULL)
		lrg_color_grade_set_lut(effect, lrg_photo_look_get_lut(look), lrg_photo_look_get_lut_strength(look));
}

/* the vignette and grain pass, NULL when photo mode has neither */
LrgPhotoLook *
lf_game_photo_finish(LfGame *game)
{
	LfPhoto *photo;
	LrgPhotoLook *look;

	photo = photo_of(game);
	if (photo == NULL || !lf_photo_is_active(photo))
		return NULL;
	look = lrg_photo_mode_get_look(lf_photo_get_mode(photo));
	return lrg_photo_look_has_finish(look) ? look : NULL;
}

/* --- the draw --- */

static void
text_shadow(
	const gchar    *text,
	gint            x,
	gint            y,
	gint            size,
	const GrlColor *ink
){
	GrlColor shadow = { 0, 0, 0, 210 };

	grl_draw_text(text, x + 1, y + 1, size, &shadow);
	grl_draw_text(text, x, y, size, ink);
}

/* the panel: a title, the rows, the hints and the last message */
static void
draw_panel(
	LfGame     *game,
	LfPhoto    *photo,
	PhotoState *state,
	gint        width,
	gint        height
){
	GrlColor back = { 14, 16, 22, 215 };
	GrlColor line = { 120, 130, 150, 255 };
	GrlColor ink = { 232, 232, 236, 255 };
	GrlColor dim = { 160, 164, 176, 255 };
	GrlColor accent = { 255, 205, 90, 255 };
	GrlColor selected_back = { 60, 70, 96, 235 };
	GrlColor button_back = { 70, 110, 90, 235 };
	GrlRectangle rect;
	gboolean focused;
	gint size;
	gint row_h;
	gint panel_w;
	gint panel_h;
	gint x;
	gint y;
	gint i;

	size = CLAMP(height / 56, 13, 24);
	row_h = size + size / 2 + 2;
	panel_w = (gint)((gfloat)size * PANEL_WIDTH_EM);
	refresh_rows(photo, state);
	panel_h = row_h * (state->rows_n + 3) + size * 4;
	x = width - panel_w - PANEL_MARGIN;
	y = PANEL_MARGIN;
	focused = !game->captured;

	rect.x = (gfloat)x;
	rect.y = (gfloat)y;
	rect.width = (gfloat)panel_w;
	rect.height = (gfloat)panel_h;
	grl_draw_rectangle(x, y, panel_w, panel_h, &back);
	grl_draw_rectangle_lines(x, y, panel_w, panel_h, &line);
	state->panel_rect[0] = rect.x;
	state->panel_rect[1] = rect.y;
	state->panel_rect[2] = rect.width;
	state->panel_rect[3] = rect.height;

	text_shadow("PHOTO MODE", x + size / 2, y + size / 2, size + 2, &accent);
	text_shadow(focused ? "pointer: panel (Tab: look)" : "pointer: camera (Tab: panel)",
	            x + size / 2, y + size / 2 + size + 4, size - 2, &dim);

	state->row_top = (gfloat)(y + size * 3 + 2);
	state->row_height = (gfloat)row_h;
	for (i = 0; i < state->rows_n; i++) {
		g_autofree gchar *value = NULL;
		LfPhotoRow row;
		gint ry;
		gboolean is_selected;

		row = state->rows[i];
		ry = (gint)state->row_top + i * row_h;
		is_selected = focused && (guint)i == state->selected;
		if (lf_photo_row_is_button(row))
			grl_draw_rectangle(x + 4, ry, panel_w - 8, row_h - 2, is_selected ? &selected_back : &button_back);
		else if (is_selected)
			grl_draw_rectangle(x + 4, ry, panel_w - 8, row_h - 2, &selected_back);
		text_shadow(lf_photo_row_get_label(row), x + size / 2, ry + 2, size, is_selected ? &accent : &ink);
		value = lf_photo_row_get_value(photo, row);
		if (value != NULL && value[0] != '\0') {
			g_autofree gchar *shown = NULL;

			shown = is_selected ? g_strdup_printf("< %s >", value) : g_strdup(value);
			text_shadow(shown, x + panel_w - size / 2 - grl_measure_text(shown, size), ry + 2, size, &ink);
		}
	}

	{
		gint hy;

		hy = (gint)state->row_top + state->rows_n * row_h + size / 2;
		text_shadow("Enter: shoot   Tab: panel / look   Esc: leave", x + size / 2, hy, size - 3, &dim);
		text_shadow("Move keys fly   Jump / Crouch: up / down", x + size / 2, hy + size, size - 3, &dim);
		text_shadow("PgUp / PgDn: zoom   [ ]: roll   Home: reset", x + size / 2, hy + size * 2, size - 3, &dim);
		text_shadow("Pad: A shoot / act   Y panel / look   B leave", x + size / 2, hy + size * 3, size - 3, &dim);
	}
}

/*
 * lf_game_draw_ui_photo:
 * The 2D part of a photo mode frame (after the 3D view): returns %TRUE
 * when photo mode drew it, and then the HUD, the weapon and the hands
 * are not.
 */
gboolean
lf_game_draw_ui_photo(
	LfGame *game,
	gint    width,
	gint    height
){
	GrlColor white = { 255, 255, 255, 255 };
	GrlColor ink = { 255, 255, 255, 240 };
	LrgPhotoMode *mode;
	PhotoState *state;
	LfPhoto *photo;
	GrlRectangle area;
	gdouble flash;

	photo = photo_of(game);
	if (photo == NULL || !lf_photo_is_active(photo))
		return FALSE;
	state = photo_state(game);
	mode = lf_photo_get_mode(photo);

	/* the frame and the grid over the view (the frame is part of the
	 * photo, the grid only a guide) */
	{
		guint rgb;

		rgb = lrg_photo_mode_get_frame_color(mode);
		lrg_photo_overlay_draw_frame(lrg_photo_mode_get_frame(mode), width, height,
		                             (guint8)((rgb >> 16) & 0xff), (guint8)((rgb >> 8) & 0xff),
		                             (guint8)(rgb & 0xff));
	}
	lrg_photo_overlay_get_picture_rect(lrg_photo_mode_get_frame(mode), width, height, &area);
	lrg_photo_overlay_draw_grid(lrg_photo_mode_get_grid(mode), width, height, &area);

	/* the self timer's count */
	if (lrg_photo_mode_is_timer_running(mode)) {
		g_autofree gchar *count = NULL;
		gint size;

		count = g_strdup_printf("%.0f", ceilf(lrg_photo_mode_get_timer_remaining(mode)));
		size = height / 5;
		text_shadow(count, (width - grl_measure_text(count, size)) / 2, height / 2 - size / 2, size, &ink);
	}

	/* the panel (the camera's own hints only while it is hidden) */
	if (lrg_photo_mode_get_ui_visible(mode))
		draw_panel(game, photo, state, width, height);

	/* the line of the last photo */
	if (lf_photo_get_message(photo) != NULL) {
		const gchar *line;
		gint size;

		line = lf_photo_get_message(photo);
		size = CLAMP(height / 60, 12, 22);
		text_shadow(line, (width - grl_measure_text(line, size)) / 2, height - size * 3, size, &ink);
	}

	/* the shutter's flash */
	flash = lf_photo_get_flash(photo);
	if (flash > 0.0) {
		white.a = (guint8)(MIN(flash, 1.0) * 200.0);
		grl_draw_rectangle(0, 0, width, height, &white);
	}
	return TRUE;
}

void
lf_game_shutdown_photo(LfGame *game)
{
	LfPhoto *photo;

	photo = photo_of(game);
	if (photo != NULL) {
		if (lf_photo_is_active(photo))
			lf_photo_exit(photo);
		lrg_photo_look_release_gpu(lrg_photo_mode_get_look(lf_photo_get_mode(photo)));
		lrg_photo_dof_release_gpu(lrg_photo_mode_get_dof(lf_photo_get_mode(photo)));
	}
	/* the render targets go while the context lives */
	g_object_set_data(G_OBJECT(game), PHOTO_STATE_KEY, NULL);
}

/* --- for scripts and windowed checks --- */

gboolean
lf_game_get_photo_mode(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), FALSE);

	return lf_game_photo_active(self);
}

gboolean
lf_game_set_photo_mode(
	LfGame    *self,
	gboolean   on,
	GError   **error
){
	g_return_val_if_fail(LF_IS_GAME(self), FALSE);

	if (self->session == NULL || self->window == NULL || !self->world_ready) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		                    "photo mode needs the game window with a world");
		return FALSE;
	}
	if (!!on == lf_game_photo_active(self))
		return TRUE;
	if (on)
		enter(self);
	else
		leave(self);
	return !!on == lf_game_photo_active(self);
}

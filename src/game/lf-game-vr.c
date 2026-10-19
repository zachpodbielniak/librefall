/*
 * lf-game-vr.c - presenting the game in a VR headset
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.7.  With video.vr (--vr) the window still opens (it holds
 * the GL context OpenXR binds to and mirrors the left eye's camera), and
 * after each desktop frame the headset gets its own: the UI drawn into
 * the panel's texture, then per eye the world pass from the eye's pose
 * (lf_game_draw_world_scene() with the eye's view and projection), the
 * UI panel, the controller rays and the comfort vignette, into the
 * runtime's swapchain images.  The input half (lf_game_vr_frame(),
 * lf_game_vr_actions(), lf_game_vr_motor_input()) turns the camera to
 * the head and feeds the controllers to the session, the UI and the
 * motor.  See docs/vr/rendering.org.
 */

#include "librefall.h"
#include "game/lf-game-private.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

/* the controller ray's length when it points at nothing near */
#define LF_GAME_VR_RAY_LENGTH (3.0f)

/* the vignette ring's segments */
#define LF_GAME_VR_VIGNETTE_SEGMENTS (32)

/* gaps (G10): vr.allow-third-person lets the camera stand behind the character */
static gboolean
third_person_allowed(LfGame *game)
{
	gboolean allowed;

	allowed = FALSE;
	g_object_get(game->config, "vr-allow-third-person", &allowed, NULL);
	return allowed;
}

/* --- setup and shutdown --- */

void
lf_game_setup_vr(LfGame *game)
{
	g_autoptr(GError) error = NULL;
	gboolean wanted;
	gfloat yaw;

	g_object_get(game->config, "video-vr", &wanted, NULL);
	if (game->vr == NULL && !wanted)
		return;
	if (game->vr == NULL)
		game->vr = lf_vr_new(game->config, NULL);

	/* the OpenXR session binds to this window's GL context */
	if (!lf_vr_start(game->vr, &error)) {
		g_clear_error(&game->vr_error);
		game->vr_error = g_error_new(error->domain, error->code, "--vr: %s", error->message);
		g_clear_object(&game->vr);
		lrg_game_template_quit(LRG_GAME_TEMPLATE(game->window));
		return;
	}
	if (LRG_IS_OPENXR_SERVICE(lf_vr_get_service(game->vr)))
		g_message("VR: %s on %s",
		          lrg_openxr_service_get_runtime_name(LRG_OPENXR_SERVICE(lf_vr_get_service(game->vr))) != NULL
		          ? lrg_openxr_service_get_runtime_name(LRG_OPENXR_SERVICE(lf_vr_get_service(game->vr)))
		          : "an OpenXR runtime",
		          lrg_openxr_service_get_system_name(LRG_OPENXR_SERVICE(lf_vr_get_service(game->vr))) != NULL
		          ? lrg_openxr_service_get_system_name(LRG_OPENXR_SERVICE(lf_vr_get_service(game->vr)))
		          : "a headset");

	/* the headset is the player's eyes: first person, facing the look (gaps: unless vr.allow-third-person) */
	if (!third_person_allowed(game) && lf_camera_rig_get_mode(game->rig) == LF_CAMERA_MODE_THIRD_PERSON)
		lf_camera_rig_set_mode(game->rig, LF_CAMERA_MODE_FIRST_PERSON);
	lf_camera_rig_get_look(game->rig, &yaw, NULL);
	lf_vr_rig_set_body_yaw(lf_vr_get_rig(game->vr), yaw);
	memset(&game->vr_frame, 0, sizeof(game->vr_frame));
}

void
lf_game_shutdown_vr(LfGame *game)
{
	g_clear_object(&game->vr_ui_target);
	g_clear_object(&game->vr_keyboard_target);
	g_clear_object(&game->vr_hands_target);
	if (game->vr != NULL)
		lf_vr_stop(game->vr);
}

/* --- input --- */

/* the UI wants the pointer: the front end's menus or a window */
static gboolean
ui_modal(LfGame *game)
{
	return game->ui != NULL &&
	       (lf_game_front_end_active(game) || lf_ui_windows_any_open(game->ui));
}

void
lf_game_vr_frame(
	LfGame  *game,
	gdouble  delta
){
	gfloat eye[3];
	gint width;
	gint height;

	if (game->vr == NULL || !lf_vr_is_running(game->vr))
		return;
	/* a quit from the headset's dashboard ends the game */
	if (lf_vr_should_quit(game->vr)) {
		lrg_game_template_quit(LRG_GAME_TEMPLATE(game->window));
		return;
	}

	/* gaps (G10): a third-person camera toggled on in the headset goes back unless allowed */
	if (!third_person_allowed(game) && lf_camera_rig_get_mode(game->rig) == LF_CAMERA_MODE_THIRD_PERSON)
		lf_camera_rig_set_mode(game->rig, LF_CAMERA_MODE_FIRST_PERSON);

	/* the head sits on the camera rig's eye; the UI's pointer space is
	 * the window */
	lf_camera_rig_get_eye(game->rig, eye);
	lf_vr_update(game->vr, eye, (gfloat)delta, &game->vr_frame);
	lrg_game_template_get_window_size(LRG_GAME_TEMPLATE(game->window), &width, &height);
	lf_vr_panel_set_canvas_size(lf_vr_get_panel(game->vr), width, height);

	/* the camera looks where the head looks; the body turned by stick */
	if (game->vr_frame.head_tracked && !lf_game_front_end_active(game))
		lf_camera_rig_set_look(game->rig, game->vr_frame.head_yaw, game->vr_frame.head_pitch);

	/* a menu button: back out of a window, or the pause menu */
	if (game->vr_frame.menu && game->ui != NULL) {
		if (lf_ui_manager_get_focus(game->ui) != NULL || ui_modal(game))
			lf_ui_manager_key(game->ui, "Escape", TRUE);
		else if (!lf_game_front_end_active(game))
			lf_ui_windows_handle_action(game->ui, "pause");
	}
}

void
lf_game_vr_actions(LfGame *game)
{
	LfSession *session;

	if (game->vr == NULL || !lf_vr_is_running(game->vr))
		return;
	session = lf_game_front_end_active(game) ? NULL : game->session;
	lf_vr_apply(game->vr, session, game->ui, ui_modal(game), &game->vr_frame);
}

void
lf_game_vr_motor_input(
	LfGame       *game,
	LfMotorInput *input
){
	if (game->vr == NULL || !lf_vr_is_running(game->vr) || ui_modal(game))
		return;
	/* the movement stick is head-relative: input->yaw is the head's */
	input->forward = CLAMP(input->forward + game->vr_frame.move_forward, -1.0f, 1.0f);
	input->right = CLAMP(input->right + game->vr_frame.move_right, -1.0f, 1.0f);
	input->run |= game->vr_frame.run;
	input->jump |= game->vr_frame.jump;
}

/* --- rendering --- */

static Matrix
matrix_from(const gfloat *a)
{
	Matrix m;

	/* raylib's mN is element N of the column-major array */
	m.m0 = a[0];   m.m1 = a[1];   m.m2 = a[2];   m.m3 = a[3];
	m.m4 = a[4];   m.m5 = a[5];   m.m6 = a[6];   m.m7 = a[7];
	m.m8 = a[8];   m.m9 = a[9];   m.m10 = a[10]; m.m11 = a[11];
	m.m12 = a[12]; m.m13 = a[13]; m.m14 = a[14]; m.m15 = a[15];
	return m;
}

/* the UI (HUD, windows, menus) into the panel's texture, window sized */
static gboolean
draw_panel_texture(
	LfGame *game,
	gint    width,
	gint    height
){
	GrlColor clear;
	gfloat px;
	gfloat py;

	if (game->ui == NULL || width <= 0 || height <= 0)
		return FALSE;
	if (game->vr_ui_target != NULL &&
	    (grl_render_texture_get_width(game->vr_ui_target) != width ||
	     grl_render_texture_get_height(game->vr_ui_target) != height))
		g_clear_object(&game->vr_ui_target);
	if (game->vr_ui_target == NULL) {
		game->vr_ui_target = grl_render_texture_new(width, height);
		if (game->vr_ui_target == NULL || !grl_render_texture_is_valid(game->vr_ui_target)) {
			g_clear_object(&game->vr_ui_target);
			return FALSE;
		}
		grl_texture_set_filter(grl_render_texture_get_texture(game->vr_ui_target),
		                       GRL_TEXTURE_FILTER_BILINEAR);
	}

	grl_render_texture_begin(game->vr_ui_target);
	clear.r = 0;
	clear.g = 0;
	clear.b = 0;
	clear.a = 0;
	grl_draw_clear_background(&clear);
	lf_ui_manager_draw(game->ui, width, height);
	/* the controller's pointer, a ringed dot where the ray meets */
	if (lf_vr_panel_get_pointer(lf_vr_get_panel(game->vr), &px, &py) && ui_modal(game)) {
		GrlColor dot;
		GrlColor ring;

		dot.r = 255;
		dot.g = 230;
		dot.b = 150;
		dot.a = 255;
		ring.r = 0;
		ring.g = 0;
		ring.b = 0;
		ring.a = 200;
		grl_draw_circle((gint)px, (gint)py, 7.0f, &ring);
		grl_draw_circle((gint)px, (gint)py, 4.0f, &dot);
	}
	grl_render_texture_end(game->vr_ui_target);
	return TRUE;
}

/*
 * draw_keyboard_texture:
 * Gaps (G10).  The virtual keyboard into its own texture: dark keys with
 * light lines and their labels, the key under the main hand's ray lit, a
 * lit shift while it waits.
 */
static gboolean
draw_keyboard_texture(LfGame *game)
{
	LfVrKeyboard *keyboard;
	GrlColor clear;
	GrlColor face;
	GrlColor lit;
	GrlColor line;
	GrlColor ink;
	gfloat px;
	gfloat py;
	gint hover;
	guint i;

	if (game->vr_keyboard_target == NULL) {
		game->vr_keyboard_target = grl_render_texture_new(LF_VR_KEYBOARD_WIDTH, LF_VR_KEYBOARD_HEIGHT);
		if (game->vr_keyboard_target == NULL || !grl_render_texture_is_valid(game->vr_keyboard_target)) {
			g_clear_object(&game->vr_keyboard_target);
			return FALSE;
		}
		grl_texture_set_filter(grl_render_texture_get_texture(game->vr_keyboard_target),
		                       GRL_TEXTURE_FILTER_BILINEAR);
	}
	keyboard = lf_vr_get_keyboard(game->vr);
	hover = -1;
	if (game->vr_frame.aim_valid &&
	    lf_vr_panel_hit(lf_vr_get_keyboard_panel(game->vr), game->vr_frame.aim_origin,
	                    game->vr_frame.aim_direction, &px, &py, NULL))
		hover = lf_vr_keyboard_key_at(keyboard, px, py);

	clear.r = 18;
	clear.g = 18;
	clear.b = 24;
	clear.a = 235;
	face.r = 52;
	face.g = 54;
	face.b = 66;
	face.a = 255;
	lit.r = 235;
	lit.g = 200;
	lit.b = 110;
	lit.a = 255;
	line.r = 150;
	line.g = 150;
	line.b = 165;
	line.a = 255;
	ink.r = 240;
	ink.g = 240;
	ink.b = 245;
	ink.a = 255;
	grl_render_texture_begin(game->vr_keyboard_target);
	grl_draw_clear_background(&clear);
	for (i = 0; i < lf_vr_keyboard_get_key_count(keyboard); i++) {
		const gchar *label;
		GrlColor dark;
		gfloat x;
		gfloat y;
		gfloat w;
		gfloat h;
		gint size;
		gint text_w;
		gboolean shift_key;

		label = lf_vr_keyboard_get_key(keyboard, i, &x, &y, &w, &h);
		shift_key = g_strcmp0(label, "Shift") == 0;
		grl_draw_rectangle((gint)x + 3, (gint)y + 3, (gint)w - 6, (gint)h - 6,
		                   ((gint)i == hover || (shift_key && lf_vr_keyboard_get_shift(keyboard))) ? &lit : &face);
		grl_draw_rectangle_lines((gint)x + 3, (gint)y + 3, (gint)w - 6, (gint)h - 6, &line);
		size = strlen(label) > 1 ? 24 : 40;
		text_w = grl_measure_text(label, size);
		dark.r = 20;
		dark.g = 20;
		dark.b = 24;
		dark.a = 255;
		grl_draw_text(label, (gint)(x + (w - (gfloat)text_w) * 0.5f), (gint)(y + (h - (gfloat)size) * 0.5f), size,
		              ((gint)i == hover || (shift_key && lf_vr_keyboard_get_shift(keyboard))) ? &dark : &ink);
	}
	grl_render_texture_end(game->vr_keyboard_target);
	return TRUE;
}

/* the keyboard quad in the world (inside an eye's camera) */
static void
draw_keyboard_quad(LfGame *game)
{
	gfloat centre[3];
	gfloat right[3];
	gfloat up[3];

	if (game->vr_keyboard_target == NULL || !lf_vr_is_keyboard_shown(game->vr) ||
	    !lf_vr_panel_is_placed(lf_vr_get_keyboard_panel(game->vr)))
		return;
	lf_vr_panel_get_frame(lf_vr_get_keyboard_panel(game->vr), centre, right, up);
	lrg_vr_draw_quad(grl_render_texture_get_texture(game->vr_keyboard_target), centre, right, up, TRUE, NULL);
}

/*
 * draw_hands_texture:
 * Gaps (G10, vr.hand-sprites).  The first-person weapon and the casting
 * hand, which the desktop draws on the window, go into a transparent
 * texture the size of the window; each eye shows it on the main hand.
 */
static gboolean
draw_hands_texture(
	LfGame *game,
	gint    width,
	gint    height
){
	GrlColor clear;
	gboolean wanted;

	wanted = TRUE;
	g_object_get(game->config, "vr-hand-sprites", &wanted, NULL);
	if (!wanted || game->session == NULL || width <= 0 || height <= 0 || game->weapon_view == NULL ||
	    lf_camera_rig_get_mode(game->rig) != LF_CAMERA_MODE_FIRST_PERSON)
		return FALSE;
	if (game->vr_hands_target != NULL &&
	    (grl_render_texture_get_width(game->vr_hands_target) != width ||
	     grl_render_texture_get_height(game->vr_hands_target) != height))
		g_clear_object(&game->vr_hands_target);
	if (game->vr_hands_target == NULL) {
		game->vr_hands_target = grl_render_texture_new(width, height);
		if (game->vr_hands_target == NULL || !grl_render_texture_is_valid(game->vr_hands_target)) {
			g_clear_object(&game->vr_hands_target);
			return FALSE;
		}
		grl_texture_set_filter(grl_render_texture_get_texture(game->vr_hands_target),
		                       GRL_TEXTURE_FILTER_BILINEAR);
	}
	clear.r = 0;
	clear.g = 0;
	clear.b = 0;
	clear.a = 0;
	grl_render_texture_begin(game->vr_hands_target);
	grl_draw_clear_background(&clear);
	lf_weapon_view_set_bottom_offset(game->weapon_view, 0.0f);
	lf_weapon_view_set_readied(game->weapon_view, lf_game_hands_readied_m11(game));
	lf_weapon_view_draw(game->weapon_view, width, height);
	if (lf_session_get_spell_cast(game->session) != NULL) {
		lf_spell_cast_set_hand_offset(lf_session_get_spell_cast(game->session), 0.0f);
		lf_spell_cast_draw_hand(lf_session_get_spell_cast(game->session),
		                        lf_session_get_assets(game->session), width, height);
		if (lf_game_hands_readied_m11(game))
			lf_spell_cast_draw_readied_hands(lf_session_get_spell_cast(game->session),
			                                 lf_session_get_assets(game->session), width, height);
	}
	grl_render_texture_end(game->vr_hands_target);
	return TRUE;
}

/* the hands' quad: a little ahead of the main hand, standing up, turned to the head */
static void
draw_hands_quad(
	LfGame *game,
	gfloat  aspect
){
	const LfVrFrame *frame;
	gfloat centre[3];
	gfloat right[3];
	gfloat up[3];
	gfloat to_head[3];
	gfloat length;
	gfloat half;

	frame = &game->vr_frame;
	if (game->vr_hands_target == NULL || !frame->aim_valid || !frame->head_tracked)
		return;
	/* centred 0.4 m along the hand's ray, 0.1 m below it */
	centre[0] = frame->aim_origin[0] + frame->aim_direction[0] * 0.4f;
	centre[1] = frame->aim_origin[1] + frame->aim_direction[1] * 0.4f - 0.05f;
	centre[2] = frame->aim_origin[2] + frame->aim_direction[2] * 0.4f;
	to_head[0] = frame->head[0] - centre[0];
	to_head[1] = 0.0f;
	to_head[2] = frame->head[2] - centre[2];
	length = sqrtf(to_head[0] * to_head[0] + to_head[2] * to_head[2]);
	if (length < 0.05f)
		return;
	/* the viewer's right: up x toward-head... for a quad facing the head */
	right[0] = -to_head[2] / length;
	right[1] = 0.0f;
	right[2] = to_head[0] / length;
	half = 0.3f;
	up[0] = 0.0f;
	up[1] = half / aspect;
	up[2] = 0.0f;
	right[0] *= half;
	right[2] *= half;
	/* the sprites sit at the bottom of the window: lift the quad so they stand in the hand */
	centre[1] += up[1] * 0.45f;
	lrg_vr_draw_quad(grl_render_texture_get_texture(game->vr_hands_target), centre, right, up, TRUE, NULL);
}

/*
 * draw_teleport_arc:
 * The off hand's arc while the stick aims: green where it would land, red
 * where it would not, a ring at the landing spot.
 */
static void
draw_teleport_arc(LfGame *game)
{
	gfloat points[LF_VR_ARC_POINTS * 3];
	gfloat target[3];
	guint count;
	gboolean valid;
	guint i;

	if (!game->vr_frame.teleport_aiming)
		return;
	valid = lf_vr_get_teleport_arc(game->vr, points, &count, target);
	if (count < 2)
		return;
	rlBegin(RL_LINES);
	if (valid)
		rlColor4ub(120, 255, 140, 230);
	else
		rlColor4ub(255, 110, 100, 200);
	for (i = 0; i + 1 < count; i++) {
		rlVertex3f(points[i * 3], points[i * 3 + 1], points[i * 3 + 2]);
		rlVertex3f(points[(i + 1) * 3], points[(i + 1) * 3 + 1], points[(i + 1) * 3 + 2]);
	}
	rlEnd();
	if (valid) {
		/* a ring on the floor, 0.3 m across */
		rlBegin(RL_LINES);
		rlColor4ub(120, 255, 140, 255);
		for (i = 0; i < 16; i++) {
			gfloat a0 = (gfloat)i / 16.0f * 2.0f * (gfloat)G_PI;
			gfloat a1 = (gfloat)(i + 1) / 16.0f * 2.0f * (gfloat)G_PI;

			rlVertex3f(target[0] + cosf(a0) * 0.3f, target[1] + 0.03f, target[2] + sinf(a0) * 0.3f);
			rlVertex3f(target[0] + cosf(a1) * 0.3f, target[1] + 0.03f, target[2] + sinf(a1) * 0.3f);
		}
		rlEnd();
	}
}

/* the panel quad in the world (inside an eye's camera) */
static void
draw_panel_quad(LfGame *game)
{
	gfloat centre[3];
	gfloat right[3];
	gfloat up[3];

	if (game->vr_ui_target == NULL || !lf_vr_panel_is_placed(lf_vr_get_panel(game->vr)))
		return;
	lf_vr_panel_get_frame(lf_vr_get_panel(game->vr), centre, right, up);
	/* render textures are stored bottom up */
	lrg_vr_draw_quad(grl_render_texture_get_texture(game->vr_ui_target), centre, right, up, TRUE, NULL);
}

/* the main hand's ray: to the panel while the UI is up, else a pointer */
static void
draw_controller_ray(LfGame *game)
{
	const LfVrFrame *frame;
	gfloat length;
	gfloat distance;

	frame = &game->vr_frame;
	if (!frame->aim_valid)
		return;
	length = LF_GAME_VR_RAY_LENGTH;
	if (ui_modal(game) &&
	    lf_vr_panel_hit(lf_vr_get_panel(game->vr), frame->aim_origin, frame->aim_direction,
	                    NULL, NULL, &distance))
		length = distance;
	rlBegin(RL_LINES);
	rlColor4ub(255, 230, 150, 220);
	rlVertex3f(frame->aim_origin[0], frame->aim_origin[1], frame->aim_origin[2]);
	rlColor4ub(255, 230, 150, 40);
	rlVertex3f(frame->aim_origin[0] + frame->aim_direction[0] * length,
	           frame->aim_origin[1] + frame->aim_direction[1] * length,
	           frame->aim_origin[2] + frame->aim_direction[2] * length);
	rlEnd();
}

/* the comfort vignette: a dark ring around the view, in eye space */
static void
draw_vignette(gfloat amount)
{
	gfloat inner;
	gfloat soft;
	gfloat outer;
	guchar alpha;
	gint i;

	if (amount <= 0.001f)
		return;
	/* radii on the plane z = -0.1 (just past the near clip) */
	inner = 0.12f * (1.0f - 0.75f * amount);
	soft = inner * 1.4f;
	outer = 1.0f;
	alpha = (guchar)CLAMP(amount * 255.0f, 0.0f, 255.0f);

	rlMatrixMode(RL_MODELVIEW);
	rlPushMatrix();
	rlLoadIdentity();
	rlDisableDepthTest();
	rlDisableBackfaceCulling();
	rlBegin(RL_TRIANGLES);
	for (i = 0; i < LF_GAME_VR_VIGNETTE_SEGMENTS; i++) {
		gfloat a0;
		gfloat a1;
		gfloat c0;
		gfloat s0;
		gfloat c1;
		gfloat s1;

		a0 = (gfloat)i / LF_GAME_VR_VIGNETTE_SEGMENTS * 2.0f * (gfloat)G_PI;
		a1 = (gfloat)(i + 1) / LF_GAME_VR_VIGNETTE_SEGMENTS * 2.0f * (gfloat)G_PI;
		c0 = cosf(a0);
		s0 = sinf(a0);
		c1 = cosf(a1);
		s1 = sinf(a1);
		/* the fading band: clear inside, dark outside */
		rlColor4ub(0, 0, 0, 0);
		rlVertex3f(c0 * inner, s0 * inner, -0.1f);
		rlColor4ub(0, 0, 0, alpha);
		rlVertex3f(c0 * soft, s0 * soft, -0.1f);
		rlVertex3f(c1 * soft, s1 * soft, -0.1f);
		rlColor4ub(0, 0, 0, 0);
		rlVertex3f(c0 * inner, s0 * inner, -0.1f);
		rlColor4ub(0, 0, 0, alpha);
		rlVertex3f(c1 * soft, s1 * soft, -0.1f);
		rlColor4ub(0, 0, 0, 0);
		rlVertex3f(c1 * inner, s1 * inner, -0.1f);
		/* the dark rim out to the edge of any field of view */
		rlColor4ub(0, 0, 0, alpha);
		rlVertex3f(c0 * soft, s0 * soft, -0.1f);
		rlVertex3f(c0 * outer, s0 * outer, -0.1f);
		rlVertex3f(c1 * outer, s1 * outer, -0.1f);
		rlVertex3f(c0 * soft, s0 * soft, -0.1f);
		rlVertex3f(c1 * outer, s1 * outer, -0.1f);
		rlVertex3f(c1 * soft, s1 * soft, -0.1f);
	}
	rlEnd();
	rlDrawRenderBatchActive();
	rlEnableBackfaceCulling();
	rlPopMatrix();
}

void
lf_game_vr_render(
	LfGame *game,
	gint    width,
	gint    height
){
	GrlColor *background;
	Matrix saved_projection;
	Matrix saved_view;
	gboolean world;
	guint views;
	guint v;
	guchar clear[3];
	gboolean hands;

	if (game->vr == NULL || !lf_vr_is_running(game->vr))
		return;

	/* --- the UI into the panel, then the desktop's state saved --- */
	(void)draw_panel_texture(game, width, height);
	/* gaps (G10): the keyboard and the hands, each into a texture of its own */
	if (lf_vr_is_keyboard_shown(game->vr))
		(void)draw_keyboard_texture(game);
	hands = draw_hands_texture(game, width, height);
	rlDrawRenderBatchActive();
	saved_projection = rlGetMatrixProjection();
	saved_view = rlGetMatrixModelview();

	if (!lrg_vr_service_begin_frame(lf_vr_get_service(game->vr)))
		return;

	world = game->world_ready && !game->loading && !lf_game_front_end_active(game);
	background = lrg_game_template_get_background_color(LRG_GAME_TEMPLATE(game->window));
	clear[0] = background != NULL ? background->r : 0;
	clear[1] = background != NULL ? background->g : 0;
	clear[2] = background != NULL ? background->b : 0;

	views = lrg_vr_service_get_view_count(lf_vr_get_service(game->vr));
	game->vr_eye_pass = TRUE;
	for (v = 0; v < views; v++) {
		gfloat eye_pose[16];
		gfloat projection[16];
		gfloat view[16];
		gfloat eye[3];
		guint framebuffer;
		guint w;
		guint h;

		/* the far clip is the desktop camera's (set_far_clip()) */
		if (!lrg_vr_service_begin_view(lf_vr_get_service(game->vr), v, LF_VR_NEAR_CLIP,
		                               lrg_game_3d_template_get_far_clip(LRG_GAME_3D_TEMPLATE(game->window)),
		                               eye_pose, projection, &framebuffer, &w, &h))
			continue;
		rlClearColor(clear[0], clear[1], clear[2], 255);
		rlClearScreenBuffers();

		/* the eye's camera: its pose through the rig, its projection */
		lf_vr_rig_get_view(lf_vr_get_rig(game->vr), eye_pose, view, eye);
		rlSetMatrixProjection(matrix_from(projection));
		rlSetMatrixModelview(matrix_from(view));
		rlEnableDepthTest();

		if (world)
			lf_game_draw_world_scene(game, eye);
		draw_panel_quad(game);
		draw_keyboard_quad(game);
		if (hands && world && !ui_modal(game))
			draw_hands_quad(game, (gfloat)width / (gfloat)MAX(height, 1));
		draw_teleport_arc(game);
		draw_controller_ray(game);
		rlDrawRenderBatchActive();
		if (world)
			draw_vignette(game->vr_frame.vignette);

		rlDrawRenderBatchActive();
		rlDisableDepthTest();
		lrg_vr_service_end_view(lf_vr_get_service(game->vr), v);
	}
	game->vr_eye_pass = FALSE;
	lrg_vr_service_end_frame(lf_vr_get_service(game->vr));

	/* --- back to the desktop's framebuffer, viewport and matrices --- */
	rlDisableFramebuffer();
	rlViewport(0, 0, width, height);
	rlSetMatrixProjection(saved_projection);
	rlSetMatrixModelview(saved_view);
}

/*
 * test-photo.c - photo mode (M21 U21.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LfPhoto over libregnum's LrgPhotoMode, hermetic and without a window:
 * the options and their defaults, the panel's rows (what they show, how
 * they step, what Enter does), the world contract on a session (freeze,
 * the online seam, HUD, hour and weather overrides and their return),
 * the anchored camera with its distance limit and its collision with the
 * session's collision world, the capture path on a synthetic render
 * (frame, metadata, directory, failures), the lookup table row, and the
 * small seams the game window needs (the rig's forced body, the held
 * weather).  The window's own glue is checked by tests/window/m21-photo.lua.
 */

#include <librefall.h>

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-session.h"

#define NEAR_F(a, b, eps) g_assert_cmpfloat_with_epsilon((a), (b), (eps))

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfPhoto   *photo;
	gchar     *dir;      /* where photos go */
} Ph;

static void
remove_dir(const gchar *dir)
{
	GDir *handle;
	const gchar *name;

	handle = g_dir_open(dir, 0, NULL);
	if (handle != NULL) {
		while ((name = g_dir_read_name(handle)) != NULL) {
			g_autofree gchar *path = g_build_filename(dir, name, NULL);

			g_remove(path);
		}
		g_dir_close(handle);
	}
	g_rmdir(dir);
}

static void
ph_setup(
	Ph            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	lf_ts_world_setup(&t->world);
	t->dir = g_dir_make_tmp("lf-photo-XXXXXX", &error);
	g_assert_no_error(error);
	g_object_set(t->world.config, "photo-directory", t->dir, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	t->photo = lf_photo_new_for_session(t->session);
	g_assert_nonnull(t->photo);
	/* a session's photo mode keeps its choices in the profile: here in
	 * this test's own directory, so the tests do not see each other's */
	g_assert_nonnull(lf_photo_get_choices_file(t->photo));
	{
		g_autofree gchar *choices = g_build_filename(t->dir, "photo.yaml", NULL);

		lf_photo_set_choices_file(t->photo, choices);
	}
}

static void
ph_teardown(
	Ph            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
	remove_dir(t->dir);
	g_free(t->dir);
}

/* a camera at @x, @y, @z looking along +z */
static LrgCamera3D *
camera_at(
	gfloat x,
	gfloat y,
	gfloat z
){
	LrgCamera3D *camera;
	g_autoptr(GrlVector3) position = NULL;
	g_autoptr(GrlVector3) target = NULL;

	camera = lrg_camera3d_new();
	position = grl_vector3_new(x, y, z);
	target = grl_vector3_new(x, y, z + 1.0f);
	lrg_camera3d_set_position(camera, position);
	lrg_camera3d_set_target(camera, target);
	return camera;
}

static GrlImage *
make_image(
	gint   w,
	gint   h,
	guint8 v
){
	g_autoptr(GrlColor) color = grl_color_new(v, v, v, 255);
	GrlImage *image;

	image = grl_image_new_color(w, h, color);
	g_assert_nonnull(image);
	return image;
}

static void
get_px(
	GrlImage *image,
	gint      x,
	gint      y,
	guint8   *rgb
){
	gsize size;
	guint8 *pixels;
	gint w;

	pixels = grl_image_get_pixels(image, &size);
	w = grl_image_get_width(image);
	rgb[0] = pixels[((gsize)y * (gsize)w + (gsize)x) * 4 + 0];
	rgb[1] = pixels[((gsize)y * (gsize)w + (gsize)x) * 4 + 1];
	rgb[2] = pixels[((gsize)y * (gsize)w + (gsize)x) * 4 + 2];
}

/* the clock's hour as a fraction */
static gfloat
hour_of(LfWorldTime *clock)
{
	return (gfloat)lf_world_time_get_hour(clock) + (gfloat)lf_world_time_get_minute(clock) / 60.0f;
}

/* the player's position */
static void
player_at(
	LfSession *session,
	gfloat    *xyz
){
	lf_player_motor_get_position(lf_session_get_player_motor(session), xyz);
}

static gboolean
has_row(
	const LfPhotoRow *rows,
	guint             n,
	LfPhotoRow        row
){
	guint i;

	for (i = 0; i < n; i++)
		if (rows[i] == row)
			return TRUE;
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Options, the action and the seams                                    */
/* ------------------------------------------------------------------ */

static void
test_options_defaults(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autofree gchar *dir = NULL;
	gboolean freeze;
	gboolean hide;
	gboolean collision;
	gboolean grid;
	gint scale;
	gdouble max_distance;
	gdouble timer;

	g_object_get(config, "photo-directory", &dir, "photo-freeze-world", &freeze, "photo-hide-hud", &hide,
	             "photo-capture-scale", &scale, "photo-max-distance", &max_distance,
	             "photo-collision", &collision, "photo-grid", &grid, "photo-timer", &timer, NULL);
	g_assert_null(dir);
	g_assert_true(freeze);
	g_assert_true(hide);
	g_assert_cmpint(scale, ==, 2);
	NEAR_F(max_distance, 60.0, 1e-9);
	g_assert_true(collision);
	g_assert_true(grid);
	NEAR_F(timer, 0.0, 1e-9);

	/* the capture scale is 1 to 4 */
	g_object_set(config, "photo-capture-scale", 4, NULL);
	g_object_get(config, "photo-capture-scale", &scale, NULL);
	g_assert_cmpint(scale, ==, 4);
}

static void
test_action_unbound(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfKeyBindings) bindings = lf_key_bindings_new(config);
	const gchar * const *keys;

	/* in the catalogue (the key binding window lists it), with no key by default */
	keys = lf_config_get_binding(config, "photo-mode");
	g_assert_true(keys == NULL || keys[0] == NULL);
	{
		g_auto(GStrv) actions = lf_key_bindings_get_actions(bindings, NULL);

		g_assert_true(g_strv_contains((const gchar * const *)actions, "photo-mode"));
	}
}

static void
test_default_directory(void)
{
	g_autofree gchar *dir = lf_photo_default_directory();
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfPhoto) photo = lf_photo_new(config);
	g_autofree gchar *chosen = NULL;

	g_assert_true(g_str_has_suffix(dir, "/librefall"));
	chosen = lf_photo_get_directory(photo);
	g_assert_cmpstr(chosen, ==, dir);
	g_clear_pointer(&chosen, g_free);

	/* an option names another */
	g_object_set(config, "photo-directory", "/tmp/somewhere-else", NULL);
	chosen = lf_photo_get_directory(photo);
	g_assert_cmpstr(chosen, ==, "/tmp/somewhere-else");
	lf_photo_apply_config(photo);
	g_assert_cmpstr(lrg_photo_mode_get_screenshot_directory(lf_photo_get_mode(photo)), ==, "/tmp/somewhere-else");

	/* an empty one means the default too */
	g_clear_pointer(&chosen, g_free);
	g_object_set(config, "photo-directory", "", NULL);
	chosen = lf_photo_get_directory(photo);
	g_assert_cmpstr(chosen, ==, dir);
}

static void
test_config_reaches_mode(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfPhoto) photo = NULL;
	LrgPhotoMode *mode;

	g_object_set(config, "photo-capture-scale", 4, "photo-timer", 5.0, "photo-grid", FALSE, NULL);
	photo = lf_photo_new(config);
	mode = lf_photo_get_mode(photo);
	g_assert_cmpuint(lrg_photo_mode_get_capture_scale(mode), ==, 4);
	NEAR_F(lrg_photo_mode_get_timer_seconds(mode), 5.0f, 1e-6);
	g_assert_cmpint(lrg_photo_mode_get_grid(mode), ==, LRG_PHOTO_GRID_NONE);
	g_assert_cmpstr(lrg_photo_mode_get_filename_prefix(mode), ==, LF_PHOTO_FILENAME_PREFIX);
	g_assert_cmpuint(lrg_photo_mode_get_max_capture_side(mode), ==, LF_PHOTO_MAX_CAPTURE_SIDE);

	/* the grid defaults on */
	g_clear_object(&photo);
	g_object_set(config, "photo-grid", TRUE, NULL);
	photo = lf_photo_new(config);
	g_assert_cmpint(lrg_photo_mode_get_grid(lf_photo_get_mode(photo)), ==, LRG_PHOTO_GRID_THIRDS);
}

static void
test_rig_force_body(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfCameraRig) rig = lf_camera_rig_new(config, NULL);

	g_assert_false(lf_camera_rig_get_force_body(rig));
	lf_camera_rig_set_mode(rig, LF_CAMERA_MODE_THIRD_PERSON);
	lf_camera_rig_set_force_body(rig, TRUE);
	g_assert_true(lf_camera_rig_get_force_body(rig));
	g_assert_true(lf_camera_rig_get_body_visible(rig));
	/* first person never shows a body, forced or not */
	lf_camera_rig_set_mode(rig, LF_CAMERA_MODE_FIRST_PERSON);
	g_assert_false(lf_camera_rig_get_body_visible(rig));
	lf_camera_rig_set_force_body(rig, FALSE);
	g_assert_false(lf_camera_rig_get_force_body(rig));
}

/* ------------------------------------------------------------------ */
/* The panel                                                            */
/* ------------------------------------------------------------------ */

static void
test_rows_without_a_world(void)
{
	g_autoptr(LfPhoto) photo = lf_photo_new(NULL);
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);
	LfPhotoRow rows[LF_PHOTO_ROW_COUNT];
	LrgPhotoDof *dof;
	guint n;
	gint i;

	g_assert_true(lf_photo_enter(photo, camera, NULL));
	dof = lrg_photo_mode_get_dof(lf_photo_get_mode(photo));

	/* no clock, no weather, no depth of field: those rows are not offered */
	n = lf_photo_list_rows(photo, rows);
	g_assert_cmpuint(n, ==, LF_PHOTO_ROW_COUNT - 4);
	g_assert_false(has_row(rows, n, LF_PHOTO_ROW_TIME));
	g_assert_false(has_row(rows, n, LF_PHOTO_ROW_WEATHER));
	g_assert_false(has_row(rows, n, LF_PHOTO_ROW_FOCUS));
	g_assert_false(has_row(rows, n, LF_PHOTO_ROW_APERTURE));
	g_assert_true(has_row(rows, n, LF_PHOTO_ROW_SHOOT));
	g_assert_cmpint(rows[n - 1], ==, LF_PHOTO_ROW_EXIT);
	/* the pose row (appended to the enum) is listed with the look rows,
	 * right before the frame row */
	for (i = 0; i + 1 < (gint)n; i++)
		if (rows[i] == LF_PHOTO_ROW_POSE)
			break;
	g_assert_cmpint(i + 1, <, (gint)n);
	g_assert_cmpint(rows[i + 1], ==, LF_PHOTO_ROW_FRAME);

	/* the depth of field brings its rows */
	lrg_photo_dof_set_enabled(dof, TRUE);
	n = lf_photo_list_rows(photo, rows);
	g_assert_cmpuint(n, ==, LF_PHOTO_ROW_COUNT - 2);
	g_assert_true(has_row(rows, n, LF_PHOTO_ROW_FOCUS));

	/* every row has a label; only the three buttons have no value */
	for (i = 0; i < LF_PHOTO_ROW_COUNT; i++) {
		g_autofree gchar *value = lf_photo_row_get_value(photo, (LfPhotoRow)i);

		g_assert_cmpstr(lf_photo_row_get_label((LfPhotoRow)i), !=, "");
		if (lf_photo_row_is_button((LfPhotoRow)i))
			g_assert_cmpstr(value, ==, "");
	}
	g_assert_true(lf_photo_row_is_button(LF_PHOTO_ROW_SHOOT));
	g_assert_false(lf_photo_row_is_button(LF_PHOTO_ROW_FOV));
	lf_photo_exit(photo);
}

/* gaps: a pose lives while photo mode runs */
static void
test_pose_lifetime(void)
{
	g_autoptr(LfPhoto) photo = lf_photo_new(NULL);
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);

	g_assert_cmpint(lf_photo_get_pose(photo), ==, LF_BODY_POSE_STAND);
	lf_photo_set_pose(photo, LF_BODY_POSE_WAVE);
	/* not entered: the body stands whatever was set */
	g_assert_cmpint(lf_photo_get_pose(photo), ==, LF_BODY_POSE_STAND);
	g_assert_true(lf_photo_enter(photo, camera, NULL));
	g_assert_cmpint(lf_photo_get_pose(photo), ==, LF_BODY_POSE_WAVE);
	lf_photo_exit(photo);
	g_assert_cmpint(lf_photo_get_pose(photo), ==, LF_BODY_POSE_STAND);
	g_assert_true(lf_photo_enter(photo, camera, NULL));
	g_assert_cmpint(lf_photo_get_pose(photo), ==, LF_BODY_POSE_STAND);
	lf_photo_exit(photo);
}

static void
test_row_values_and_steps(void)
{
	g_autoptr(LfPhoto) photo = lf_photo_new(NULL);
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);
	g_autofree gchar *value = NULL;
	LrgPhotoCameraController *controller;
	LrgPhotoLook *look;
	LrgPhotoMode *mode;
	gint i;

	g_assert_true(lf_photo_enter(photo, camera, NULL));
	mode = lf_photo_get_mode(photo);
	look = lrg_photo_mode_get_look(mode);
	controller = lrg_photo_mode_get_camera_controller(mode);

	/* field of view: steps of 5 (15 when fast), kept in 20 .. 110 */
	lrg_photo_camera_controller_set_fov(controller, 60.0f);
	g_assert_true(lf_photo_row_step(photo, LF_PHOTO_ROW_FOV, 1, FALSE));
	NEAR_F(lrg_photo_camera_controller_get_fov(controller), 65.0f, 1e-4);
	g_assert_true(lf_photo_row_step(photo, LF_PHOTO_ROW_FOV, -1, TRUE));
	NEAR_F(lrg_photo_camera_controller_get_fov(controller), 50.0f, 1e-4);
	for (i = 0; i < 40; i++)
		lf_photo_row_step(photo, LF_PHOTO_ROW_FOV, -1, FALSE);
	NEAR_F(lrg_photo_camera_controller_get_fov(controller), 20.0f, 1e-4);
	for (i = 0; i < 40; i++)
		lf_photo_row_step(photo, LF_PHOTO_ROW_FOV, 1, FALSE);
	NEAR_F(lrg_photo_camera_controller_get_fov(controller), 110.0f, 1e-4);
	value = lf_photo_row_get_value(photo, LF_PHOTO_ROW_FOV);
	g_assert_cmpstr(value, ==, "110 deg");
	g_clear_pointer(&value, g_free);

	/* roll is limited to 90 either way */
	for (i = 0; i < 40; i++)
		lf_photo_row_step(photo, LF_PHOTO_ROW_ROLL, 1, FALSE);
	NEAR_F(lrg_photo_camera_controller_get_roll(controller), 90.0f, 1e-4);
	value = lf_photo_row_get_value(photo, LF_PHOTO_ROW_ROLL);
	g_assert_cmpstr(value, ==, "+90 deg");
	g_clear_pointer(&value, g_free);

	/* the grade: the preset cycles (and wraps), the numbers step and clamp */
	lf_photo_row_step(photo, LF_PHOTO_ROW_PRESET, 1, FALSE);
	g_assert_cmpint(lrg_photo_look_get_preset(look), ==, LRG_PHOTO_PRESET_VIVID);
	lf_photo_row_step(photo, LF_PHOTO_ROW_PRESET, -1, FALSE);
	lf_photo_row_step(photo, LF_PHOTO_ROW_PRESET, -1, FALSE);
	g_assert_cmpint(lrg_photo_look_get_preset(look), ==, LRG_PHOTO_PRESET_DRAMATIC);
	lf_photo_row_step(photo, LF_PHOTO_ROW_PRESET, 1, FALSE);
	g_assert_cmpint(lrg_photo_look_get_preset(look), ==, LRG_PHOTO_PRESET_NONE);
	lrg_photo_look_reset(look);
	lf_photo_row_step(photo, LF_PHOTO_ROW_EXPOSURE, 1, FALSE);
	NEAR_F(lrg_photo_look_get_exposure(look), 0.25f, 1e-5);
	lf_photo_row_step(photo, LF_PHOTO_ROW_EXPOSURE, 1, TRUE);
	NEAR_F(lrg_photo_look_get_exposure(look), 1.25f, 1e-5);
	value = lf_photo_row_get_value(photo, LF_PHOTO_ROW_EXPOSURE);
	g_assert_cmpstr(value, ==, "+1.25 EV");
	g_clear_pointer(&value, g_free);
	for (i = 0; i < 40; i++)
		lf_photo_row_step(photo, LF_PHOTO_ROW_EXPOSURE, 1, TRUE);
	NEAR_F(lrg_photo_look_get_exposure(look), 3.0f, 1e-5);
	lf_photo_row_step(photo, LF_PHOTO_ROW_VIGNETTE, 1, FALSE);
	lf_photo_row_step(photo, LF_PHOTO_ROW_GRAIN, 1, FALSE);
	g_assert_true(lrg_photo_look_has_finish(look));
	value = lf_photo_row_get_value(photo, LF_PHOTO_ROW_VIGNETTE);
	g_assert_cmpstr(value, ==, "5%");
	g_clear_pointer(&value, g_free);

	/* the depth of field: a toggle, the aperture through f-stops, the focus by a factor */
	g_assert_true(lf_photo_row_step(photo, LF_PHOTO_ROW_DOF, 1, FALSE));
	g_assert_true(lrg_photo_dof_get_enabled(lrg_photo_mode_get_dof(mode)));
	lrg_photo_dof_set_aperture(lrg_photo_mode_get_dof(mode), 4.0f);
	lf_photo_row_step(photo, LF_PHOTO_ROW_APERTURE, 1, FALSE);
	NEAR_F(lrg_photo_dof_get_aperture(lrg_photo_mode_get_dof(mode)), 5.6f, 1e-5);
	for (i = 0; i < 20; i++)
		lf_photo_row_step(photo, LF_PHOTO_ROW_APERTURE, -1, FALSE);
	NEAR_F(lrg_photo_dof_get_aperture(lrg_photo_mode_get_dof(mode)), 1.4f, 1e-5);
	lrg_photo_dof_set_focus_distance(lrg_photo_mode_get_dof(mode), 10.0f);
	lf_photo_row_step(photo, LF_PHOTO_ROW_FOCUS, 1, FALSE);
	NEAR_F(lrg_photo_dof_get_focus_distance(lrg_photo_mode_get_dof(mode)), 11.0f, 1e-4);

	/* gaps: the pose row cycles the body's poses, and only while the mode is on */
	{
		g_autofree gchar *pose_text = NULL;
		LfBodyPose shape_pose;
		gfloat height_scale;
		gfloat lift;
		gfloat lean;
		gboolean sideways;

		g_assert_cmpint(lf_photo_get_pose(photo), ==, LF_BODY_POSE_STAND);
		g_assert_true(lf_photo_row_step(photo, LF_PHOTO_ROW_POSE, 1, FALSE));
		g_assert_cmpint(lf_photo_get_pose(photo), ==, LF_BODY_POSE_BOW);
		pose_text = lf_photo_row_get_value(photo, LF_PHOTO_ROW_POSE);
		g_assert_cmpstr(pose_text, ==, "Bow");
		g_assert_true(lf_photo_row_step(photo, LF_PHOTO_ROW_POSE, -1, FALSE));
		g_assert_true(lf_photo_row_step(photo, LF_PHOTO_ROW_POSE, -1, FALSE));
		g_assert_cmpint(lf_photo_get_pose(photo), ==, LF_BODY_POSE_LEAN);    /* round the end */
		for (shape_pose = LF_BODY_POSE_STAND; shape_pose < LF_BODY_POSE_COUNT; shape_pose++) {
			lf_body_pose_get_shape(shape_pose, &height_scale, &lift, &lean, &sideways);
			g_assert_cmpfloat(height_scale, >, 0.5f);
			g_assert_cmpfloat(height_scale, <=, 1.1f);
			g_assert_cmpfloat(lift, >=, 0.0f);
			if (shape_pose == LF_BODY_POSE_STAND) {
				g_assert_cmpfloat(height_scale, ==, 1.0f);
				g_assert_cmpfloat(lean, ==, 0.0f);
			}
		}
		lf_body_pose_get_shape(LF_BODY_POSE_SIT, &height_scale, NULL, NULL, NULL);
		g_assert_cmpfloat(height_scale, <, 0.8f);
		lf_photo_set_pose(photo, LF_BODY_POSE_STAND);
	}

	/* frame, grid, resolution and timer cycle */
	lf_photo_row_step(photo, LF_PHOTO_ROW_FRAME, 1, FALSE);
	g_assert_cmpint(lrg_photo_mode_get_frame(mode), ==, LRG_PHOTO_FRAME_THIN);
	lf_photo_row_step(photo, LF_PHOTO_ROW_FRAME, -1, FALSE);
	lf_photo_row_step(photo, LF_PHOTO_ROW_FRAME, -1, FALSE);
	g_assert_cmpint(lrg_photo_mode_get_frame(mode), ==, LRG_PHOTO_FRAME_CINEMA);
	lrg_photo_mode_set_capture_scale(mode, 1);
	lf_photo_row_step(photo, LF_PHOTO_ROW_SCALE, 1, FALSE);
	g_assert_cmpuint(lrg_photo_mode_get_capture_scale(mode), ==, 2);
	lf_photo_row_step(photo, LF_PHOTO_ROW_SCALE, 1, FALSE);
	g_assert_cmpuint(lrg_photo_mode_get_capture_scale(mode), ==, 4);
	lf_photo_row_step(photo, LF_PHOTO_ROW_SCALE, 1, FALSE);
	g_assert_cmpuint(lrg_photo_mode_get_capture_scale(mode), ==, 1);
	lrg_photo_mode_set_timer_seconds(mode, 0.0f);
	lf_photo_row_step(photo, LF_PHOTO_ROW_TIMER, 1, FALSE);
	NEAR_F(lrg_photo_mode_get_timer_seconds(mode), 3.0f, 1e-6);
	value = lf_photo_row_get_value(photo, LF_PHOTO_ROW_TIMER);
	g_assert_cmpstr(value, ==, "3 s");
	g_clear_pointer(&value, g_free);
	lf_photo_row_step(photo, LF_PHOTO_ROW_TIMER, -1, FALSE);
	value = lf_photo_row_get_value(photo, LF_PHOTO_ROW_TIMER);
	g_assert_cmpstr(value, ==, "Off");
	g_clear_pointer(&value, g_free);

	/* the HUD row toggles the mode's flag */
	g_assert_false(lrg_photo_mode_get_hud_visible(mode));
	lf_photo_row_step(photo, LF_PHOTO_ROW_HUD, 1, FALSE);
	g_assert_true(lrg_photo_mode_get_hud_visible(mode));

	/* buttons do not step */
	g_assert_false(lf_photo_row_step(photo, LF_PHOTO_ROW_SHOOT, 1, FALSE));
	lf_photo_exit(photo);
}

static void
test_camera_row_orbits_the_player(void)
{
	g_autoptr(LfPhoto) photo = lf_photo_new(NULL);
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, -6);
	g_autofree gchar *value = NULL;
	LrgPhotoCameraController *controller;

	g_assert_true(lf_photo_enter(photo, camera, NULL));
	controller = lrg_photo_mode_get_camera_controller(lf_photo_get_mode(photo));
	g_assert_cmpint(lrg_photo_camera_controller_get_mode(controller), ==, LRG_PHOTO_CAMERA_MODE_FREE);

	/* without a session there is no player: orbit round the origin */
	g_assert_true(lf_photo_row_step(photo, LF_PHOTO_ROW_CAMERA, 1, FALSE));
	g_assert_cmpint(lrg_photo_camera_controller_get_mode(controller), ==, LRG_PHOTO_CAMERA_MODE_ORBIT);
	value = lf_photo_row_get_value(photo, LF_PHOTO_ROW_CAMERA);
	g_assert_cmpstr(value, ==, "Orbit the player");
	g_assert_true(lf_photo_row_step(photo, LF_PHOTO_ROW_CAMERA, 1, FALSE));
	g_assert_cmpint(lrg_photo_camera_controller_get_mode(controller), ==, LRG_PHOTO_CAMERA_MODE_FREE);
	lf_photo_exit(photo);
}

/*
 * test_choices_kept:
 * M21 integration: the look (preset, exposure, colour table), the lens
 * and the frame chosen in the panel are written to the choices file on
 * leaving and come back in a new photo mode (a restart), but not the
 * grid and the resolution (options of their own); a broken file and a
 * file of another version change nothing.
 */
static void
test_choices_kept(
	Ph            *t,
	gconstpointer  data
){
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);
	g_autoptr(LfPhoto) again = NULL;
	g_autoptr(LfPhoto) broken = NULL;
	g_autofree gchar *text = NULL;
	LrgPhotoMode *mode;
	LrgPhotoLook *look;
	LrgPhotoDof *dof;

	(void)data;
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));
	mode = lf_photo_get_mode(t->photo);
	lrg_photo_look_apply_preset(lrg_photo_mode_get_look(mode), LRG_PHOTO_PRESET_SEPIA);
	lrg_photo_look_set_exposure(lrg_photo_mode_get_look(mode), 0.5f);
	lf_photo_set_lut_index(t->photo, 3);
	lrg_photo_dof_set_enabled(lrg_photo_mode_get_dof(mode), TRUE);
	lrg_photo_dof_set_aperture(lrg_photo_mode_get_dof(mode), 2.8f);
	lrg_photo_mode_set_frame(mode, LRG_PHOTO_FRAME_POLAROID);
	lf_photo_exit(t->photo);
	g_assert_true(g_file_get_contents(lf_photo_get_choices_file(t->photo), &text, NULL, NULL));
	g_assert_nonnull(strstr(text, "sepia"));
	g_assert_nonnull(strstr(text, "polaroid"));

	/* a new photo mode on the same file (a restart) */
	again = lf_photo_new(t->world.config);
	lf_photo_set_choices_file(again, lf_photo_get_choices_file(t->photo));
	g_assert_true(lf_photo_enter(again, camera, NULL));
	mode = lf_photo_get_mode(again);
	look = lrg_photo_mode_get_look(mode);
	dof = lrg_photo_mode_get_dof(mode);
	g_assert_cmpint(lrg_photo_look_get_preset(look), ==, LRG_PHOTO_PRESET_SEPIA);
	g_assert_cmpfloat_with_epsilon(lrg_photo_look_get_exposure(look), 0.5f, 0.001f);
	g_assert_cmpuint(lf_photo_get_lut_index(again), ==, 3);
	g_assert_true(lrg_photo_dof_get_enabled(dof));
	g_assert_cmpfloat_with_epsilon(lrg_photo_dof_get_aperture(dof), 2.8f, 0.001f);
	g_assert_cmpint(lrg_photo_mode_get_frame(mode), ==, LRG_PHOTO_FRAME_POLAROID);
	lf_photo_exit(again);

	/* a broken file and another version: the defaults stand */
	g_assert_true(g_file_set_contents(lf_photo_get_choices_file(t->photo), "frame: [cinema", -1, NULL));
	broken = lf_photo_new(t->world.config);
	lf_photo_set_choices_file(broken, lf_photo_get_choices_file(t->photo));
	g_assert_true(lf_photo_enter(broken, camera, NULL));
	g_assert_cmpint(lrg_photo_mode_get_frame(lf_photo_get_mode(broken)), ==, LRG_PHOTO_FRAME_NONE);
	lf_photo_set_choices_file(broken, NULL);
	lf_photo_exit(broken);
}

static void
test_lut_row(void)
{
	g_autoptr(LfPhoto) photo = lf_photo_new(NULL);
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);
	LrgPhotoLook *look;
	guint i;

	g_assert_cmpuint(lf_photo_get_lut_count(), ==, 9);
	g_assert_cmpstr(lf_photo_get_lut_label(0), ==, "None");
	g_assert_cmpstr(lf_photo_get_lut_label(4), ==, "Night");
	g_assert_true(lf_photo_enter(photo, camera, NULL));
	look = lrg_photo_mode_get_look(lf_photo_get_mode(photo));

	g_assert_null(lrg_photo_look_get_lut(look));
	for (i = 1; i < lf_photo_get_lut_count(); i++) {
		lf_photo_row_step(photo, LF_PHOTO_ROW_LUT, 1, FALSE);
		g_assert_cmpuint(lf_photo_get_lut_index(photo), ==, i);
		g_assert_nonnull(lrg_photo_look_get_lut(look));
		g_assert_false(lrg_photo_look_is_identity(look));
	}
	/* round again to none; an index past the end wraps */
	lf_photo_row_step(photo, LF_PHOTO_ROW_LUT, 1, FALSE);
	g_assert_cmpuint(lf_photo_get_lut_index(photo), ==, 0);
	g_assert_null(lrg_photo_look_get_lut(look));
	lf_photo_set_lut_index(photo, 11);
	g_assert_cmpuint(lf_photo_get_lut_index(photo), ==, 2);

	/* reset (the button) drops the table, the grade and the lens */
	lrg_photo_look_set_exposure(look, 1.0f);
	lrg_photo_dof_set_enabled(lrg_photo_mode_get_dof(lf_photo_get_mode(photo)), TRUE);
	g_assert_true(lf_photo_row_activate(photo, LF_PHOTO_ROW_RESET));
	g_assert_null(lrg_photo_look_get_lut(look));
	g_assert_true(lrg_photo_look_is_identity(look));
	g_assert_false(lrg_photo_dof_get_enabled(lrg_photo_mode_get_dof(lf_photo_get_mode(photo))));
	lf_photo_exit(photo);
}

/* ------------------------------------------------------------------ */
/* The world contract                                                   */
/* ------------------------------------------------------------------ */

static void
test_freeze_and_hud(
	Ph            *t,
	gconstpointer  data
){
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);
	g_autoptr(GError) error = NULL;

	(void)data;
	g_assert_false(lf_photo_is_active(t->photo));
	g_assert_false(lf_photo_is_frozen(t->photo));
	g_assert_false(lf_photo_is_hud_hidden(t->photo));

	g_assert_true(lf_photo_enter(t->photo, camera, &error));
	g_assert_no_error(error);
	g_assert_true(lf_photo_is_active(t->photo));
	g_assert_true(lf_photo_is_frozen(t->photo));
	g_assert_true(lf_photo_is_hud_hidden(t->photo));

	/* entered twice is refused */
	g_assert_false(lf_photo_enter(t->photo, camera, &error));
	g_assert_error(error, LRG_PHOTO_MODE_ERROR, LRG_PHOTO_MODE_ERROR_ALREADY_ACTIVE);
	g_clear_error(&error);

	/* the HUD row shows the HUD again, still frozen */
	lf_photo_row_step(t->photo, LF_PHOTO_ROW_HUD, 1, FALSE);
	g_assert_false(lf_photo_is_hud_hidden(t->photo));
	g_assert_true(lf_photo_is_frozen(t->photo));

	/* the panel's Leave button leaves: the world resumes */
	g_assert_true(lf_photo_row_activate(t->photo, LF_PHOTO_ROW_EXIT));
	g_assert_false(lf_photo_is_active(t->photo));
	g_assert_false(lf_photo_is_frozen(t->photo));
	g_assert_false(lf_photo_is_hud_hidden(t->photo));
}

static void
test_freeze_refused(
	Ph            *t,
	gconstpointer  data
){
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);

	(void)data;
	/* the online seam: a world that cannot stop only gets a detached camera */
	lf_photo_set_can_freeze(t->photo, FALSE);
	g_assert_false(lf_photo_get_can_freeze(t->photo));
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));
	g_assert_true(lf_photo_is_active(t->photo));
	g_assert_false(lf_photo_is_frozen(t->photo));
	g_assert_false(lrg_photo_mode_is_world_frozen(lf_photo_get_mode(t->photo)));
	g_assert_true(lf_photo_is_hud_hidden(t->photo));
	lf_photo_exit(t->photo);
	g_assert_false(lf_photo_is_frozen(t->photo));

	/* the option says no too, with an offline world */
	lf_photo_set_can_freeze(t->photo, TRUE);
	g_object_set(t->world.config, "photo-freeze-world", FALSE, NULL);
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));
	g_assert_false(lf_photo_is_frozen(t->photo));
	lf_photo_exit(t->photo);

	g_object_set(t->world.config, "photo-freeze-world", TRUE, NULL);
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));
	g_assert_true(lf_photo_is_frozen(t->photo));
	lf_photo_exit(t->photo);
}

static void
test_hide_hud_option(
	Ph            *t,
	gconstpointer  data
){
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);

	(void)data;
	g_object_set(t->world.config, "photo-hide-hud", FALSE, NULL);
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));
	g_assert_false(lf_photo_is_hud_hidden(t->photo));
	g_assert_true(lrg_photo_mode_get_hud_visible(lf_photo_get_mode(t->photo)));
	lf_photo_exit(t->photo);

	g_object_set(t->world.config, "photo-hide-hud", TRUE, NULL);
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));
	g_assert_true(lf_photo_is_hud_hidden(t->photo));
	lf_photo_exit(t->photo);
}

static void
test_time_of_day(
	Ph            *t,
	gconstpointer  data
){
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);
	LfWorldTime *clock;
	LfPhotoRow rows[LF_PHOTO_ROW_COUNT];
	LrgPhotoMode *mode;
	guint64 before;
	gfloat hour;
	guint n;

	(void)data;
	clock = lf_session_get_world_time(t->session);
	lf_world_time_set(clock, 405, 3, 10, 9, 15, 0.0);
	before = lf_world_time_to_seconds(clock);
	mode = lf_photo_get_mode(t->photo);
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));

	/* the row is offered: the world has a clock */
	n = lf_photo_list_rows(t->photo, rows);
	g_assert_true(has_row(rows, n, LF_PHOTO_ROW_TIME));
	g_assert_true(lrg_photo_mode_get_time_of_day(mode, &hour));
	NEAR_F(hour, 9.25f, 1e-4);

	/* to 18:30 the same day: no date rolls */
	g_assert_true(lrg_photo_mode_set_time_of_day(mode, 18.5f));
	g_assert_cmpint(lf_world_time_get_hour(clock), ==, 18);
	g_assert_cmpint(lf_world_time_get_minute(clock), ==, 30);
	g_assert_cmpint(lf_world_time_get_day(clock), ==, 10);
	g_assert_cmpint(lf_world_time_get_month(clock), ==, 3);
	/* the shift is not reported as dawn or dusk, nor as a new hour */
	g_assert_cmpuint(lf_world_time_poll_changes(clock), ==, LF_WORLD_TIME_CHANGE_NONE);

	/* the row steps by half hours (and an hour past midnight wraps) */
	g_assert_true(lf_photo_row_step(t->photo, LF_PHOTO_ROW_TIME, 1, FALSE));
	NEAR_F(hour_of(clock), 19.0f, 1e-3);
	g_assert_true(lrg_photo_mode_set_time_of_day(mode, 23.9f));
	g_assert_true(lf_photo_row_step(t->photo, LF_PHOTO_ROW_TIME, 1, TRUE));
	g_assert_cmpint(lf_world_time_get_day(clock), ==, 10);

	/* leaving puts the clock back exactly */
	lf_photo_exit(t->photo);
	g_assert_cmpuint(lf_world_time_to_seconds(clock), ==, before);
	g_assert_cmpint(lf_world_time_get_hour(clock), ==, 9);
}

static void
test_time_returns_when_the_world_ran_on(
	Ph            *t,
	gconstpointer  data
){
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);
	LfWorldTime *clock;
	guint64 before;

	(void)data;
	/* an unfrozen (online) world's clock keeps going: the shift is taken
	 * back from where it is, not from where it was */
	clock = lf_session_get_world_time(t->session);
	lf_world_time_set(clock, 405, 3, 10, 9, 0, 0.0);
	before = lf_world_time_to_seconds(clock);
	lf_photo_set_can_freeze(t->photo, FALSE);
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));
	g_assert_true(lrg_photo_mode_set_time_of_day(lf_photo_get_mode(t->photo), 21.0f));
	lf_world_time_raise_time(clock, 600.0);
	lf_photo_exit(t->photo);
	g_assert_cmpuint(lf_world_time_to_seconds(clock), ==, before + 600);
}

static void
test_weather(
	Ph            *t,
	gconstpointer  data
){
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);
	LfWeather *weather;
	LfPhotoRow rows[LF_PHOTO_ROW_COUNT];
	LrgPhotoMode *mode;
	const gchar * const *known;
	LfWeatherType original;
	guint n;

	(void)data;
	weather = lf_weather_get_for_session(t->session);
	g_assert_nonnull(weather);
	lf_weather_set_weather(weather, LF_WEATHER_TYPE_CLOUDY, NULL);
	original = lf_weather_get_weather(weather);
	mode = lf_photo_get_mode(t->photo);

	/* not entered: refused */
	g_assert_false(lrg_photo_mode_set_weather(mode, "rain"));
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));
	n = lf_photo_list_rows(t->photo, rows);
	g_assert_true(has_row(rows, n, LF_PHOTO_ROW_WEATHER));
	known = lrg_photo_mode_list_weathers(mode);
	g_assert_cmpstr(known[0], ==, "sunny");
	g_assert_cmpstr(lrg_photo_mode_get_weather(mode), ==, "cloudy");

	/* a listed weather is set and held */
	g_assert_true(lrg_photo_mode_set_weather(mode, "snow"));
	g_assert_cmpint(lf_weather_get_weather(weather), ==, LF_WEATHER_TYPE_SNOW);
	g_assert_true(lf_weather_get_held(weather));
	g_assert_false(lrg_photo_mode_set_weather(mode, "meteors"));
	g_assert_cmpint(lf_weather_get_weather(weather), ==, LF_WEATHER_TYPE_SNOW);

	/* the row cycles on from the current one (and says it is overridden) */
	g_assert_true(lf_photo_row_step(t->photo, LF_PHOTO_ROW_WEATHER, 1, FALSE));
	g_assert_cmpint(lf_weather_get_weather(weather), ==, LF_WEATHER_TYPE_SUNNY);
	{
		g_autofree gchar *value = lf_photo_row_get_value(t->photo, LF_PHOTO_ROW_WEATHER);

		g_assert_cmpstr(value, ==, "sunny *");
	}
	g_assert_true(lf_photo_row_step(t->photo, LF_PHOTO_ROW_WEATHER, -1, FALSE));
	g_assert_cmpint(lf_weather_get_weather(weather), ==, LF_WEATHER_TYPE_SNOW);

	/* leaving: the hold ends and the weather is what it was */
	lf_photo_exit(t->photo);
	g_assert_false(lf_weather_get_held(weather));
	g_assert_cmpint(lf_weather_get_weather(weather), ==, original);
	g_assert_null(lrg_photo_mode_get_weather_override(mode));
}

/* ------------------------------------------------------------------ */
/* The camera                                                           */
/* ------------------------------------------------------------------ */

static void
test_anchor_and_max_distance(
	Ph            *t,
	gconstpointer  data
){
	g_autoptr(LrgCamera3D) camera = NULL;
	LrgPhotoCameraController *controller;
	gfloat feet[3];
	gfloat ax;
	gfloat ay;
	gfloat az;
	gint i;

	(void)data;
	player_at(t->session, feet);
	camera = camera_at(feet[0], feet[1] + 2.0f, feet[2]);
	g_object_set(t->world.config, "photo-max-distance", 25.0, "photo-collision", FALSE, NULL);
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));
	controller = lrg_photo_mode_get_camera_controller(lf_photo_get_mode(t->photo));
	lrg_photo_camera_controller_set_smoothing(controller, 0.0f);

	/* the camera is anchored at the player's chest, limited to the option */
	lrg_photo_camera_controller_get_anchor(controller, &ax, &ay, &az);
	NEAR_F(ax, feet[0], 1e-3);
	NEAR_F(az, feet[2], 1e-3);
	g_assert_cmpfloat(ay, >, feet[1]);
	NEAR_F(lrg_photo_camera_controller_get_max_distance(controller), 25.0f, 1e-4);

	/* flying away stops at the sphere's edge */
	for (i = 0; i < 100; i++) {
		lrg_photo_camera_controller_move_forward(controller, 3.0f);
		lf_photo_update(t->photo, 0.1);
	}
	g_assert_cmpfloat(lrg_photo_camera_controller_get_distance_to_anchor(controller), <=, 25.01f);
	g_assert_cmpfloat(lrg_photo_camera_controller_get_distance_to_anchor(controller), >, 20.0f);

	/* 0 is no limit (changed while entered) */
	g_object_set(t->world.config, "photo-max-distance", 0.0, NULL);
	lf_photo_apply_config(t->photo);
	for (i = 0; i < 100; i++) {
		lrg_photo_camera_controller_move_forward(controller, 3.0f);
		lf_photo_update(t->photo, 0.1);
	}
	g_assert_cmpfloat(lrg_photo_camera_controller_get_distance_to_anchor(controller), >, 100.0f);
	lf_photo_exit(t->photo);
}

/* a wall across x and y at z, as the physics tests build them */
static void
add_wall(
	LfCollisionWorld *world,
	gfloat            z
){
	g_autoptr(LfCollisionGeometry) geometry = lf_collision_geometry_new();
	g_autoptr(GError) error = NULL;
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];
	gfloat d[3];

	a[0] = -500.0f; a[1] = -500.0f; a[2] = z;
	b[0] = 500.0f;  b[1] = -500.0f; b[2] = z;
	c[0] = 500.0f;  c[1] = 500.0f;  c[2] = z;
	d[0] = -500.0f; d[1] = 500.0f;  d[2] = z;
	lf_collision_geometry_append_triangle(geometry, a, b, c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(geometry, a, c, d, LF_COLLISION_TAG_STATIC);
	g_assert_cmpuint(lf_collision_world_add_static(world, geometry, NULL, &error), !=, 0);
	g_assert_no_error(error);
}

static void
test_collision_is_optional(
	Ph            *t,
	gconstpointer  data
){
	g_autoptr(LrgCamera3D) camera = NULL;
	LrgPhotoCameraController *controller;
	LfCollisionWorld *collision;
	gfloat feet[3];
	gfloat wall_z;
	gint i;

	(void)data;
	collision = lf_world_get_collision(lf_session_get_world(t->session));
	g_assert_nonnull(collision);
	player_at(t->session, feet);
	wall_z = feet[2] + 8.0f;
	add_wall(collision, wall_z);
	camera = camera_at(feet[0], feet[1] + 2.0f, feet[2]);

	/* with collision (the default) the camera stops short of the wall */
	g_object_set(t->world.config, "photo-max-distance", 0.0, NULL);
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));
	controller = lrg_photo_mode_get_camera_controller(lf_photo_get_mode(t->photo));
	g_assert_true(lrg_photo_camera_controller_get_collision_enabled(controller));
	lrg_photo_camera_controller_set_smoothing(controller, 0.0f);
	for (i = 0; i < 60; i++) {
		lrg_photo_camera_controller_move_forward(controller, 1.0f);
		lf_photo_update(t->photo, 0.1);
	}
	{
		g_autoptr(GrlVector3) p = lrg_photo_camera_controller_get_position(controller);

		g_assert_cmpfloat(p->z, <, wall_z);
		g_assert_cmpfloat(p->z, >, wall_z - 2.0f);
	}
	lf_photo_exit(t->photo);

	/* collision off: the camera goes through */
	g_object_set(t->world.config, "photo-collision", FALSE, NULL);
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));
	controller = lrg_photo_mode_get_camera_controller(lf_photo_get_mode(t->photo));
	g_assert_false(lrg_photo_camera_controller_get_collision_enabled(controller));
	lrg_photo_camera_controller_set_smoothing(controller, 0.0f);
	for (i = 0; i < 60; i++) {
		lrg_photo_camera_controller_move_forward(controller, 1.0f);
		lf_photo_update(t->photo, 0.1);
	}
	{
		g_autoptr(GrlVector3) p = lrg_photo_camera_controller_get_position(controller);

		g_assert_cmpfloat(p->z, >, wall_z + 5.0f);
	}
	lf_photo_exit(t->photo);
}

/* ------------------------------------------------------------------ */
/* Capture                                                              */
/* ------------------------------------------------------------------ */

static gint requested = 0;

static void
on_requested(
	LrgPhotoMode *mode,
	guint         scale,
	gpointer      data
){
	(void)mode;
	(void)scale;
	(void)data;
	requested++;
}

static void
test_capture_path(
	Ph            *t,
	gconstpointer  data
){
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);
	g_autoptr(GrlImage) image = make_image(160, 90, 128);
	g_autoptr(GrlImage) loaded = NULL;
	g_autoptr(GHashTable) meta = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	LrgPhotoMode *mode;
	guint8 px[3];

	(void)data;
	requested = 0;
	mode = lf_photo_get_mode(t->photo);
	g_signal_connect(mode, "capture-requested", G_CALLBACK(on_requested), NULL);
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));

	/* the Take the photo button asks for a capture (no timer: at once) */
	lrg_photo_mode_set_frame(mode, LRG_PHOTO_FRAME_WIDE);
	lrg_photo_mode_set_frame_color(mode, 0x102030u);
	g_assert_true(lf_photo_row_activate(t->photo, LF_PHOTO_ROW_SHOOT));
	g_assert_cmpint(requested, ==, 1);
	g_assert_true(lrg_photo_mode_is_capture_pending(mode));
	/* a second press while it is pending is refused with a message */
	g_assert_false(lf_photo_row_activate(t->photo, LF_PHOTO_ROW_SHOOT));
	g_assert_nonnull(lf_photo_get_message(t->photo));

	/* the window rendered it: finishing writes the PNG under the directory */
	NEAR_F(lf_photo_get_flash(t->photo), 0.0, 1e-9);
	path = lf_photo_finish_capture(t->photo, image, &error);
	g_assert_no_error(error);
	g_assert_nonnull(path);
	g_assert_true(g_str_has_prefix(path, t->dir));
	g_assert_nonnull(strstr(path, "/librefall-photo_"));
	g_assert_true(g_file_test(path, G_FILE_TEST_IS_REGULAR));
	g_assert_true(g_str_has_prefix(lf_photo_get_message(t->photo), "Saved "));
	NEAR_F(lf_photo_get_flash(t->photo), 1.0, 1e-9);
	g_assert_false(lrg_photo_mode_is_capture_pending(mode));

	/* the frame is baked in, the middle is the render */
	loaded = grl_image_new_from_file(path);
	g_assert_nonnull(loaded);
	g_assert_cmpint(grl_image_get_width(loaded), ==, 160);
	get_px(loaded, 0, 0, px);
	g_assert_cmpint(px[0], ==, 0x10);
	g_assert_cmpint(px[2], ==, 0x30);
	get_px(loaded, 80, 45, px);
	g_assert_cmpint(px[0], ==, 128);

	/* metadata: the game, the world, the camera */
	meta = lrg_screenshot_read_png_metadata(path, &error);
	g_assert_no_error(error);
	g_assert_true(g_str_has_prefix(g_hash_table_lookup(meta, "Game"), "librefall "));
	g_assert_nonnull(g_hash_table_lookup(meta, "World.Date"));
	g_assert_nonnull(g_hash_table_lookup(meta, "World.Space"));
	g_assert_nonnull(g_hash_table_lookup(meta, "Camera.Position"));
	g_assert_cmpstr(g_hash_table_lookup(meta, "Software"), ==, "librefall " LF_VERSION_STRING);

	/* the flash fades */
	lf_photo_update(t->photo, 0.3);
	g_assert_cmpfloat(lf_photo_get_flash(t->photo), <, 1.0);
	lf_photo_update(t->photo, 1.0);
	NEAR_F(lf_photo_get_flash(t->photo), 0.0, 1e-9);

	lf_photo_exit(t->photo);
}

/* gaps (G10): photo.format jpeg / webp turn the PNG into the format with its text entries */
static void
capture_as(
	Ph            *t,
	LfPhotoFormat  format,
	const gchar   *extension,
	const guint8  *magic,
	gsize          magic_len
){
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);
	g_autoptr(GrlImage) image = make_image(160, 90, 128);
	g_autoptr(GHashTable) meta = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *png = NULL;
	g_autofree gchar *data = NULL;
	gsize size;

	g_object_set(t->world.config, "photo-format", format, "photo-quality", 80, NULL);
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));
	g_assert_true(lf_photo_row_activate(t->photo, LF_PHOTO_ROW_SHOOT));
	path = lf_photo_finish_capture(t->photo, image, &error);
	g_assert_no_error(error);
	g_assert_nonnull(path);
	g_assert_cmpstr(lf_photo_get_last_path(t->photo), ==, path);
	if (!lf_photo_format_is_available(format)) {
		/* without the encoder the PNG stays and the panel says why */
		g_assert_true(g_str_has_suffix(path, ".png"));
		g_assert_nonnull(strstr(lf_photo_get_message(t->photo), "kept as PNG"));
		lf_photo_exit(t->photo);
		return;
	}
	g_assert_true(g_str_has_suffix(path, extension));
	g_assert_true(g_file_get_contents(path, &data, &size, NULL));
	g_assert_cmpuint(size, >, magic_len);
	g_assert_cmpmem(data, magic_len, magic, magic_len);
	/* the PNG it came from is gone */
	png = g_strndup(path, strlen(path) - strlen(extension));
	{
		g_autofree gchar *png_path = g_strconcat(png, ".png", NULL);

		g_assert_false(g_file_test(png_path, G_FILE_TEST_EXISTS));
	}
	/* the text entries went along */
	meta = lf_photo_export_read_metadata(path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(meta);
	g_assert_true(g_str_has_prefix(g_hash_table_lookup(meta, "Game"), "librefall "));
	g_assert_nonnull(g_hash_table_lookup(meta, "Camera.Position"));
	g_assert_cmpstr(g_hash_table_lookup(meta, "Software"), ==, "librefall " LF_VERSION_STRING);
	g_assert_true(g_str_has_prefix(lf_photo_get_message(t->photo), "Saved "));
	lf_photo_exit(t->photo);
}

static void
test_capture_jpeg(
	Ph            *t,
	gconstpointer  data
){
	static const guint8 magic[3] = { 0xFF, 0xD8, 0xFF };

	(void)data;
	capture_as(t, LF_PHOTO_FORMAT_JPEG, ".jpg", magic, sizeof(magic));
}

static void
test_capture_webp(
	Ph            *t,
	gconstpointer  data
){
	(void)data;
	capture_as(t, LF_PHOTO_FORMAT_WEBP, ".webp", (const guint8 *)"RIFF", 4);
}

/* the readers refuse what is not a photo, and a direct conversion of a missing file fails cleanly */
static void
test_export_failures(void)
{
	g_autofree gchar *dir = g_dir_make_tmp("lf-photo-export-XXXXXX", NULL);
	g_autofree gchar *junk = g_build_filename(dir, "junk.jpg", NULL);
	g_autofree gchar *cut = g_build_filename(dir, "cut.jpg", NULL);
	g_autofree gchar *missing = g_build_filename(dir, "missing.png", NULL);
	static const guint8 truncated[] = { 0xFF, 0xD8, 0xFF, 0xFE, 0x40, 0x00, 'a' };
	g_autoptr(GError) error = NULL;
	g_autofree gchar *out = NULL;
	GHashTable *meta;

	g_assert_true(g_file_set_contents(junk, "not a picture", -1, NULL));
	meta = lf_photo_export_read_metadata(junk, &error);
	g_assert_null(meta);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(g_file_set_contents(cut, (const gchar *)truncated, sizeof(truncated), NULL));
	meta = lf_photo_export_read_metadata(cut, &error);
	g_assert_null(meta);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	out = lf_photo_export_convert(missing, LF_PHOTO_FORMAT_JPEG, 90, &error);
	g_assert_null(out);
	g_assert_nonnull(error);
	g_clear_error(&error);
	/* PNG is no conversion at all */
	out = lf_photo_export_convert(missing, LF_PHOTO_FORMAT_PNG, 90, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(out, ==, missing);
	g_assert_cmpstr(lf_photo_format_get_extension(LF_PHOTO_FORMAT_JPEG), ==, "jpg");
	g_assert_true(lf_photo_format_is_available(LF_PHOTO_FORMAT_PNG));
	g_unlink(junk);
	g_unlink(cut);
	g_rmdir(dir);
}

static void
test_capture_failures(
	Ph            *t,
	gconstpointer  data
){
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);
	g_autoptr(GrlImage) image = make_image(8, 8, 1);
	g_autoptr(GError) error = NULL;
	g_autofree gchar *blocker = g_build_filename(t->dir, "afile", NULL);
	g_autofree gchar *under = g_build_filename(blocker, "photos", NULL);
	LrgPhotoMode *mode;

	(void)data;
	mode = lf_photo_get_mode(t->photo);
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));

	/* finishing what nobody asked for */
	g_assert_null(lf_photo_finish_capture(t->photo, image, &error));
	g_assert_error(error, LRG_PHOTO_MODE_ERROR, LRG_PHOTO_MODE_ERROR_NOT_ACTIVE);
	g_clear_error(&error);
	g_assert_true(g_str_has_prefix(lf_photo_get_message(t->photo), "Photo not saved"));

	/* a directory that cannot be made: the message says so and the request is over */
	g_assert_true(g_file_set_contents(blocker, "x", -1, NULL));
	g_object_set(t->world.config, "photo-directory", under, NULL);
	lf_photo_apply_config(t->photo);
	g_assert_true(lf_photo_row_activate(t->photo, LF_PHOTO_ROW_SHOOT));
	g_assert_null(lf_photo_finish_capture(t->photo, image, &error));
	g_assert_error(error, LRG_PHOTO_MODE_ERROR, LRG_PHOTO_MODE_ERROR_SAVE);
	g_clear_error(&error);
	g_assert_false(lrg_photo_mode_is_capture_pending(mode));
	g_assert_true(g_str_has_prefix(lf_photo_get_message(t->photo), "Photo not saved"));
	NEAR_F(lf_photo_get_flash(t->photo), 0.0, 1e-9);

	/* the window could not render it: aborted with its reason */
	g_assert_true(lf_photo_row_activate(t->photo, LF_PHOTO_ROW_SHOOT));
	lf_photo_abort_capture(t->photo, "no memory for a picture this big");
	g_assert_false(lrg_photo_mode_is_capture_pending(mode));
	g_assert_cmpstr(lf_photo_get_message(t->photo), ==, "Photo not taken: no memory for a picture this big");
	lf_photo_exit(t->photo);
}

static void
test_timer_and_capture_size(
	Ph            *t,
	gconstpointer  data
){
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);
	LrgPhotoMode *mode;
	gint w;
	gint h;

	(void)data;
	g_object_set(t->world.config, "photo-timer", 3.0, "photo-capture-scale", 4, NULL);
	lf_photo_apply_config(t->photo);
	mode = lf_photo_get_mode(t->photo);
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));

	/* the shutter starts the countdown; the photo is requested at its end */
	g_assert_true(lf_photo_row_activate(t->photo, LF_PHOTO_ROW_SHOOT));
	g_assert_true(lrg_photo_mode_is_timer_running(mode));
	g_assert_false(lrg_photo_mode_is_capture_pending(mode));
	lf_photo_update(t->photo, 2.0);
	g_assert_false(lrg_photo_mode_is_capture_pending(mode));
	lf_photo_update(t->photo, 1.5);
	g_assert_true(lrg_photo_mode_is_capture_pending(mode));
	lrg_photo_mode_abort_capture(mode);

	/* a 4x photo of a 1920 x 1080 window is 7680 x 4320; the side limit lowers it */
	g_assert_cmpuint(lrg_photo_mode_get_capture_size(mode, 1920, 1080, &w, &h), ==, 4);
	g_assert_cmpint(w, ==, 7680);
	g_assert_cmpint(h, ==, 4320);
	g_assert_cmpuint(lrg_photo_mode_get_capture_size(mode, 3840, 2160, &w, &h), ==, 2);
	g_assert_cmpint(w, ==, 7680);
	lf_photo_exit(t->photo);
}

/* ------------------------------------------------------------------ */
/* The photo mode is released with its session                          */
/* ------------------------------------------------------------------ */

static void
test_dropped_while_entered(
	Ph            *t,
	gconstpointer  data
){
	g_autoptr(LrgCamera3D) camera = camera_at(0, 2, 0);
	LfWorldTime *clock;
	guint64 before;

	(void)data;
	clock = lf_session_get_world_time(t->session);
	lf_world_time_set(clock, 405, 3, 10, 9, 0, 0.0);
	before = lf_world_time_to_seconds(clock);
	g_assert_true(lf_photo_enter(t->photo, camera, NULL));
	g_assert_true(lrg_photo_mode_set_time_of_day(lf_photo_get_mode(t->photo), 22.0f));
	/* the same photo mode is not made twice for a session */
	g_assert_true(lf_photo_new_for_session(t->session) == t->photo);
	g_assert_true(lf_photo_get_for_session(t->session) == t->photo);
	g_assert_cmpuint(lf_world_time_to_seconds(clock), !=, before);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/photo/options/defaults", test_options_defaults);
	g_test_add_func("/photo/options/action-unbound", test_action_unbound);
	g_test_add_func("/photo/options/default-directory", test_default_directory);
	g_test_add_func("/photo/options/reach-the-mode", test_config_reaches_mode);
	g_test_add_func("/photo/seams/rig-force-body", test_rig_force_body);
	g_test_add_func("/photo/panel/rows-without-a-world", test_rows_without_a_world);
	g_test_add_func("/photo/panel/values-and-steps", test_row_values_and_steps);
	g_test_add_func("/photo/panel/pose-lifetime", test_pose_lifetime);
	g_test_add_func("/photo/panel/camera-row", test_camera_row_orbits_the_player);
	g_test_add_func("/photo/panel/lut-and-reset", test_lut_row);
	g_test_add("/photo/world/freeze-and-hud", Ph, NULL, ph_setup, test_freeze_and_hud, ph_teardown);
	g_test_add("/photo/world/freeze-refused", Ph, NULL, ph_setup, test_freeze_refused, ph_teardown);
	g_test_add("/photo/world/hide-hud-option", Ph, NULL, ph_setup, test_hide_hud_option, ph_teardown);
	g_test_add("/photo/world/time-of-day", Ph, NULL, ph_setup, test_time_of_day, ph_teardown);
	g_test_add("/photo/world/time-returns", Ph, NULL, ph_setup, test_time_returns_when_the_world_ran_on, ph_teardown);
	g_test_add("/photo/world/weather", Ph, NULL, ph_setup, test_weather, ph_teardown);
	g_test_add("/photo/camera/anchor-and-max-distance", Ph, NULL, ph_setup, test_anchor_and_max_distance, ph_teardown);
	g_test_add("/photo/camera/collision-is-optional", Ph, NULL, ph_setup, test_collision_is_optional, ph_teardown);
	g_test_add("/photo/capture/path", Ph, NULL, ph_setup, test_capture_path, ph_teardown);
	g_test_add("/photo/capture/failures", Ph, NULL, ph_setup, test_capture_failures, ph_teardown);
	g_test_add("/photo/capture/jpeg", Ph, NULL, ph_setup, test_capture_jpeg, ph_teardown);
	g_test_add("/photo/capture/webp", Ph, NULL, ph_setup, test_capture_webp, ph_teardown);
	g_test_add_func("/photo/capture/export-failures", test_export_failures);
	g_test_add("/photo/capture/timer-and-size", Ph, NULL, ph_setup, test_timer_and_capture_size, ph_teardown);
	g_test_add("/photo/panel/choices-kept", Ph, NULL, ph_setup, test_choices_kept, ph_teardown);
	g_test_add("/photo/world/dropped-while-entered", Ph, NULL, ph_setup, test_dropped_while_entered, ph_teardown);

	return g_test_run();
}

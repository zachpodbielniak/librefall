/*
 * lf-script-api-camera.c - lf.camera.*: the camera's zoom
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 unit U8.4).  The windowed
 * game's #LfCameraRig: the third-person spring arm's zoom, which crosses
 * into first person at its near end (docs/game/camera.org).  Headless
 * runs have no camera (LF_ERROR_UNSUPPORTED).
 *
 *   zoom(notches) -> bool            as many wheel notches: positive in
 *                                    (towards first person), negative out;
 *                                    false when nothing changed (the free
 *                                    camera, first person zoomed in)
 *   set_distance(d) -> true          jumps the arm to d units (0 enters
 *                                    first person)
 *   distance() -> number             the arm's wanted length now, 0 outside
 *                                    third person
 *   target_distance() -> number      the length it eases to
 *   crossing() -> bool               easing to the near end to enter first
 *                                    person
 *   mode() -> string                 "first-person", "third-person", "free"
 *   limits() -> string               "near,far"
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the game's rig (after an arity check), or an error */
static LfCameraRig *
require_rig(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfGame *game;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	return game != NULL ? lf_game_get_rig(game) : NULL;
}

/* lf.camera.zoom(notches) -> bool */
static gboolean
host_camera_zoom(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfCameraRig *rig;
	gdouble notches;

	(void)scripting;
	rig = require_rig(user_data, "lf.camera.zoom", n_args, 1, 1, error);
	if (rig == NULL || !lf_script_require_number("lf.camera.zoom", args, 0, &notches, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_camera_rig_zoom(rig, (gfloat)notches));
	return TRUE;
}

/* lf.camera.set_distance(d) -> true */
static gboolean
host_camera_set_distance(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfCameraRig *rig;
	gdouble distance;

	(void)scripting;
	rig = require_rig(user_data, "lf.camera.set_distance", n_args, 1, 1, error);
	if (rig == NULL || !lf_script_require_number("lf.camera.set_distance", args, 0, &distance, error))
		return FALSE;
	lf_camera_rig_set_distance(rig, (gfloat)distance);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.camera.distance() -> number */
static gboolean
host_camera_distance(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfCameraRig *rig;

	(void)scripting;
	(void)args;
	rig = require_rig(user_data, "lf.camera.distance", n_args, 0, 0, error);
	if (rig == NULL)
		return FALSE;
	lf_script_return_double(return_value, (gdouble)lf_camera_rig_get_distance(rig));
	return TRUE;
}

/* lf.camera.target_distance() -> number */
static gboolean
host_camera_target_distance(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfCameraRig *rig;

	(void)scripting;
	(void)args;
	rig = require_rig(user_data, "lf.camera.target_distance", n_args, 0, 0, error);
	if (rig == NULL)
		return FALSE;
	lf_script_return_double(return_value, (gdouble)lf_camera_rig_get_zoom_target(rig));
	return TRUE;
}

/* lf.camera.crossing() -> bool */
static gboolean
host_camera_crossing(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfCameraRig *rig;

	(void)scripting;
	(void)args;
	rig = require_rig(user_data, "lf.camera.crossing", n_args, 0, 0, error);
	if (rig == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_camera_rig_is_zoom_crossing(rig));
	return TRUE;
}

/* lf.camera.mode() -> string */
static gboolean
host_camera_mode(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfCameraRig *rig;

	(void)scripting;
	(void)args;
	rig = require_rig(user_data, "lf.camera.mode", n_args, 0, 0, error);
	if (rig == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_CAMERA_MODE, (gint)lf_camera_rig_get_mode(rig)));
	return TRUE;
}

/* lf.camera.limits() -> "near,far" */
static gboolean
host_camera_limits(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	gchar near_text[G_ASCII_DTOSTR_BUF_SIZE];
	gchar far_text[G_ASCII_DTOSTR_BUF_SIZE];
	LfCameraRig *rig;
	gfloat near_end;
	gfloat far_end;

	(void)scripting;
	(void)args;
	rig = require_rig(user_data, "lf.camera.limits", n_args, 0, 0, error);
	if (rig == NULL)
		return FALSE;
	lf_camera_rig_get_zoom_limits(rig, &near_end, &far_end);
	g_ascii_dtostr(near_text, sizeof(near_text), (gdouble)near_end);
	g_ascii_dtostr(far_text, sizeof(far_text), (gdouble)far_end);
	text = g_strdup_printf("%s,%s", near_text, far_text);
	lf_script_return_string(return_value, text);
	return TRUE;
}

const LfHostFunction lf_script_api_camera_functions[] = {
	{ "lf_camera_zoom", host_camera_zoom },
	{ "lf_camera_set_distance", host_camera_set_distance },
	{ "lf_camera_distance", host_camera_distance },
	{ "lf_camera_target_distance", host_camera_target_distance },
	{ "lf_camera_crossing", host_camera_crossing },
	{ "lf_camera_mode", host_camera_mode },
	{ "lf_camera_limits", host_camera_limits },
	{ NULL, NULL }
};

/*
 * lf-script-api-a11y.c - lf.a11y.*: what the accessibility options give
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M14 unit U14.8)
 * (docs/look/accessibility.org).  The options themselves are a11y.* and
 * video.* keys (lf.config_get / lf.config_set); these functions read the
 * effective values the game uses.
 *
 *   flash() -> number             the global flash intensity, 0 .. 1
 *   motion(effect) -> number      the share of "head-bob", "camera-shake"
 *                                 or "weapon-sway" shown
 *   recoil() -> string            the camera recoil in effect (a nick of
 *                                 controls.camera-recoil)
 *   view_frame(w, h) -> string    "target_w,target_h,x,y,w,h,aspect": the
 *                                 3D view's target and place in a w x h
 *                                 window (aspect 0: the target's own)
 *   passes() -> string            the post passes the game's last 3D
 *                                 view drew, in order ("grade,palettize,
 *                                 colour-blind"; "" for none; needs the
 *                                 running game)
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "game/lf-game-private.h"

/* the configuration of the API's session, or an error */
static LfConfig *
require_config(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	return session != NULL ? lf_session_get_config(session) : NULL;
}

/* lf.a11y.flash() -> number */
static gboolean
host_flash(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfConfig *config;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.a11y.flash", n_args, 0, 0, error))
		return FALSE;
	config = require_config(user_data, "lf.a11y.flash", error);
	if (config == NULL)
		return FALSE;
	lf_script_return_double(return_value, lf_a11y_get_flash_intensity(config));
	return TRUE;
}

/* lf.a11y.motion(effect) -> number */
static gboolean
host_motion(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfConfig *config;
	const gchar *nick;
	gint effect;

	(void)scripting;
	if (!lf_script_check_arity("lf.a11y.motion", n_args, 1, 1, error))
		return FALSE;
	nick = lf_script_require_string("lf.a11y.motion", args, 0, error);
	config = nick != NULL ? require_config(user_data, "lf.a11y.motion", error) : NULL;
	if (config == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_MOTION_EFFECT, nick, &effect)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.a11y.motion: no motion '%s'", nick);
		return FALSE;
	}
	lf_script_return_double(return_value, lf_a11y_get_motion_scale(config, (LfMotionEffect)effect));
	return TRUE;
}

/* lf.a11y.recoil() -> string */
static gboolean
host_recoil(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfConfig *config;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.a11y.recoil", n_args, 0, 0, error))
		return FALSE;
	config = require_config(user_data, "lf.a11y.recoil", error);
	if (config == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_CAMERA_RECOIL, (gint)lf_a11y_get_camera_recoil(config)));
	return TRUE;
}

/* lf.a11y.view_frame(w, h) -> string */
static gboolean
host_view_frame(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfViewFrame frame;
	LfConfig *config;
	gdouble width;
	gdouble height;
	gdouble scale;
	gboolean aspect;
	gint mode;

	(void)scripting;
	if (!lf_script_check_arity("lf.a11y.view_frame", n_args, 2, 2, error) ||
	    !lf_script_require_number("lf.a11y.view_frame", args, 0, &width, error) ||
	    !lf_script_require_number("lf.a11y.view_frame", args, 1, &height, error))
		return FALSE;
	config = require_config(user_data, "lf.a11y.view_frame", error);
	if (config == NULL)
		return FALSE;
	if (!(width >= 1.0 && width <= 65536.0 && height >= 1.0 && height <= 65536.0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.a11y.view_frame: a window of 1 .. 65536 pixels a side");
		return FALSE;
	}
	g_object_get(config, "video-retro-mode", &mode, "video-render-scale", &scale,
	             "video-aspect-correct", &aspect, NULL);
	lf_a11y_get_view_frame(aspect, (LfRetroMode)mode, scale, (gint)width, (gint)height, &frame);
	text = g_strdup_printf("%d,%d,%.1f,%.1f,%.1f,%.1f,%.4f", frame.target_width, frame.target_height,
	                       frame.x, frame.y, frame.width, frame.height, frame.camera_aspect);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.a11y.passes() -> string */
static gboolean
host_passes(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGame *game;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.a11y.passes", n_args, 0, 0, error))
		return FALSE;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), "lf.a11y.passes", error);
	if (game == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_game_look_get_passes(game));
	return TRUE;
}

const LfHostFunction lf_script_api_a11y_functions[] = {
	{ "lf_a11y_flash", host_flash },
	{ "lf_a11y_motion", host_motion },
	{ "lf_a11y_recoil", host_recoil },
	{ "lf_a11y_view_frame", host_view_frame },
	{ "lf_a11y_passes", host_passes },
	{ NULL, NULL }
};

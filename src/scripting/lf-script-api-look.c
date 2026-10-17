/*
 * lf-script-api-look.c - lf.look.*: the colour presets and the grade
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 unit U8.8)
 * (docs/look/colour.org).  The options themselves are colour.* keys
 * (lf.config_get / lf.config_set); these functions read the result.
 *
 *   presets() -> string           "classic,bright,soft,vivid"
 *   preset() -> string            colour.preset's nick
 *   set_preset(nick) -> bool      sets colour.preset
 *   grade([nick]) -> string       "exposure,saturation,warmth,gamma,contrast,
 *                                 dungeon_floor,night_floor" of the
 *                                 configured look, or of a preset alone
 *   identity() -> bool            the 3D view is drawn unchanged
 *   apply(r, g, b) -> string      "r,g,b": what the view shows for a colour
 *   ambient() -> string           "r,g,b": the lighting's ambient now (the
 *                                 floor included; needs a session)
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* the configuration of the API's session or game, or an error */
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

/* lf.look.presets() -> string */
static gboolean
host_presets(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	GString *text;
	gint i;

	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.look.presets", n_args, 0, 0, error))
		return FALSE;
	text = g_string_new(NULL);
	for (i = 0; i < LF_COLOUR_PRESET_COUNT; i++)
		g_string_append_printf(text, "%s%s", i > 0 ? "," : "", lf_enum_to_nick(LF_TYPE_COLOUR_PRESET, i));
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* lf.look.preset() -> string */
static gboolean
host_preset(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfConfig *config;
	gint preset;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.look.preset", n_args, 0, 0, error))
		return FALSE;
	config = require_config(user_data, "lf.look.preset", error);
	if (config == NULL)
		return FALSE;
	g_object_get(config, "colour-preset", &preset, NULL);
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_COLOUR_PRESET, preset));
	return TRUE;
}

/* lf.look.set_preset(nick) -> bool */
static gboolean
host_set_preset(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfConfig *config;
	const gchar *nick;
	gint preset;

	(void)scripting;
	if (!lf_script_check_arity("lf.look.set_preset", n_args, 1, 1, error))
		return FALSE;
	nick = lf_script_require_string("lf.look.set_preset", args, 0, error);
	config = nick != NULL ? require_config(user_data, "lf.look.set_preset", error) : NULL;
	if (config == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_COLOUR_PRESET, nick, &preset)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.look.set_preset: no preset '%s'", nick);
		return FALSE;
	}
	g_object_set(config, "colour-preset", preset, NULL);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* the configured look, or a preset's own values for @nick */
static LfColourGrade *
look_for(
	gpointer      user_data,
	const gchar  *name,
	const gchar  *nick,
	GError      **error
){
	LfConfig *config;
	gint preset;

	if (nick != NULL) {
		if (!lf_enum_from_nick(LF_TYPE_COLOUR_PRESET, nick, &preset)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no preset '%s'", name, nick);
			return NULL;
		}
		return lf_colour_grade_new_for_preset((LfColourPreset)preset);
	}
	config = require_config(user_data, name, error);
	return config != NULL ? lf_colour_grade_new_from_config(config) : NULL;
}

/* lf.look.grade([nick]) -> string */
static gboolean
host_grade(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfColourGrade) look = NULL;
	g_autofree gchar *text = NULL;
	const gchar *nick;

	(void)scripting;
	if (!lf_script_check_arity("lf.look.grade", n_args, 0, 1, error))
		return FALSE;
	nick = NULL;
	if (n_args > 0) {
		nick = lf_script_require_string("lf.look.grade", args, 0, error);
		if (nick == NULL)
			return FALSE;
	}
	look = look_for(user_data, "lf.look.grade", nick, error);
	if (look == NULL)
		return FALSE;
	text = g_strdup_printf("%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f", look->exposure, look->saturation,
	                       look->warmth, look->gamma, look->contrast, look->dungeon_floor,
	                       look->night_floor);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.look.identity() -> bool */
static gboolean
host_identity(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfColourGrade) look = NULL;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.look.identity", n_args, 0, 0, error))
		return FALSE;
	look = look_for(user_data, "lf.look.identity", NULL, error);
	if (look == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_colour_grade_is_identity(look));
	return TRUE;
}

/* lf.look.apply(r, g, b) -> string */
static gboolean
host_apply(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfColourGrade) look = NULL;
	g_autofree gchar *text = NULL;
	gdouble value[3];
	gfloat in[3];
	gfloat out[3];
	guint k;

	(void)scripting;
	if (!lf_script_check_arity("lf.look.apply", n_args, 3, 3, error))
		return FALSE;
	for (k = 0; k < 3; k++) {
		if (!lf_script_require_number("lf.look.apply", args, k, &value[k], error))
			return FALSE;
		in[k] = (gfloat)CLAMP(value[k], 0.0, 1.0);
	}
	look = look_for(user_data, "lf.look.apply", NULL, error);
	if (look == NULL)
		return FALSE;
	lf_colour_grade_apply_rgb(look, in, out);
	text = g_strdup_printf("%.4f,%.4f,%.4f", out[0], out[1], out[2]);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.look.ambient() -> string */
static gboolean
host_ambient(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfSession *session;
	gfloat rgb[3];

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.look.ambient", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.look.ambient", error);
	if (session == NULL)
		return FALSE;
	if (lf_session_get_lighting(session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.look.ambient: no lighting");
		return FALSE;
	}
	lf_lighting_get_ambient(lf_session_get_lighting(session), rgb);
	text = g_strdup_printf("%.4f,%.4f,%.4f", rgb[0], rgb[1], rgb[2]);
	lf_script_return_string(return_value, text);
	return TRUE;
}

const LfHostFunction lf_script_api_look_functions[] = {
	{ "lf_look_presets", host_presets },
	{ "lf_look_preset", host_preset },
	{ "lf_look_set_preset", host_set_preset },
	{ "lf_look_grade", host_grade },
	{ "lf_look_identity", host_identity },
	{ "lf_look_apply", host_apply },
	{ "lf_look_ambient", host_ambient },
	{ NULL, NULL }
};

/*
 * lf-script-api-lighting.c - lf.lighting.*: the lights of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M4, U4.6), bound as the nested
 * table lf.lighting and as the flat names lf_lighting_*.  Everything
 * reads the session's #LfLighting (as of its last update):
 *
 *   ambient([channel])        ambient colour: channel 0 r, 1 g, 2 b;
 *                             without one the mean of the three
 *   sun([channel])            true while a sun or moon shines; with a
 *                             channel, that channel of its colour
 *   torch()                   true while the player's torch is lit
 *   torch_radius()            the torch's reach in metres (0 when out)
 *   lights()                  point lights of the active space
 *   light_x(i), light_y(i), light_z(i), light_radius(i)
 *                             one of them (engine space), zero-based
 *   enabled(), set_enabled(b) the debug switch: false draws unlit
 *
 * Script values are scalars, so colours are read one channel per call.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the session's lighting (LF_ERROR_UNSUPPORTED without a session) */
static LfLighting *
require_lighting(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	return lf_session_get_lighting(session);
}

/*
 * optional_channel:
 * Reads the optional channel argument at @index: -1 when absent or nil,
 * else 0 .. 2 (anything else is an error).
 */
static gboolean
optional_channel(
	const gchar   *name,
	const GValue  *args,
	guint          n_args,
	guint          index,
	gint          *out,
	GError       **error
){
	gint64 channel;

	*out = -1;
	if (n_args <= index || !G_IS_VALUE(&args[index]))
		return TRUE;
	if (!lf_script_value_get_int64(&args[index], &channel) || channel < 0 || channel > 2) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s: the channel must be 0 (r), 1 (g) or 2 (b)", name);
		return FALSE;
	}
	*out = (gint)channel;
	return TRUE;
}

static gboolean
host_lighting_ambient(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLighting *lighting;
	gfloat rgb[3];
	gint channel;

	(void)scripting;
	if (!lf_script_check_arity("lf.lighting.ambient", n_args, 0, 1, error) ||
	    !optional_channel("lf.lighting.ambient", args, n_args, 0, &channel, error))
		return FALSE;
	lighting = require_lighting(user_data, "lf.lighting.ambient", error);
	if (lighting == NULL)
		return FALSE;

	lf_lighting_get_ambient(lighting, rgb);
	lf_script_return_double(return_value, channel < 0 ?
	                        (gdouble)(rgb[0] + rgb[1] + rgb[2]) / 3.0 : (gdouble)rgb[channel]);
	return TRUE;
}

static gboolean
host_lighting_sun(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLighting *lighting;
	gfloat direction[3];
	gfloat rgb[3];
	gboolean shining;
	gint channel;

	(void)scripting;
	if (!lf_script_check_arity("lf.lighting.sun", n_args, 0, 1, error) ||
	    !optional_channel("lf.lighting.sun", args, n_args, 0, &channel, error))
		return FALSE;
	lighting = require_lighting(user_data, "lf.lighting.sun", error);
	if (lighting == NULL)
		return FALSE;

	shining = lf_lighting_get_sun(lighting, direction, rgb);
	if (channel < 0)
		lf_script_return_boolean(return_value, shining);
	else
		lf_script_return_double(return_value, shining ? (gdouble)rgb[channel] : 0.0);
	return TRUE;
}

static gboolean
host_lighting_torch(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLighting *lighting;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.lighting.torch", n_args, 0, 0, error))
		return FALSE;
	lighting = require_lighting(user_data, "lf.lighting.torch", error);
	if (lighting == NULL)
		return FALSE;

	lf_script_return_boolean(return_value, lf_lighting_get_torch(lighting, NULL, NULL, NULL));
	return TRUE;
}

static gboolean
host_lighting_torch_radius(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLighting *lighting;
	gfloat radius;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.lighting.torch_radius", n_args, 0, 0, error))
		return FALSE;
	lighting = require_lighting(user_data, "lf.lighting.torch_radius", error);
	if (lighting == NULL)
		return FALSE;

	radius = 0.0f;
	lf_lighting_get_torch(lighting, NULL, NULL, &radius);
	lf_script_return_double(return_value, (gdouble)radius);
	return TRUE;
}

static gboolean
host_lighting_lights(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLighting *lighting;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.lighting.lights", n_args, 0, 0, error))
		return FALSE;
	lighting = require_lighting(user_data, "lf.lighting.lights", error);
	if (lighting == NULL)
		return FALSE;

	lf_script_return_int(return_value, (gint64)lf_lighting_get_light_count(lighting));
	return TRUE;
}

/* shared body of light_x(), light_y(), light_z() and light_radius() */
static gboolean
light_field(
	gpointer       user_data,
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	gint           field,
	GValue        *return_value,
	GError       **error
){
	LfLighting *lighting;
	const LfSceneLight *light;
	gint64 index;

	if (!lf_script_check_arity(name, n_args, 1, 1, error))
		return FALSE;
	lighting = require_lighting(user_data, name, error);
	if (lighting == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &index) || index < 0 ||
	    (light = lf_lighting_get_light(lighting, (guint)index)) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: no such light (the index runs from 0 below %u)", name,
		            lf_lighting_get_light_count(lighting));
		return FALSE;
	}

	lf_script_return_double(return_value, field < 3 ? (gdouble)light->position[field] :
	                                                   (gdouble)light->radius);
	return TRUE;
}

static gboolean
host_lighting_light_x(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return light_field(user_data, "lf.lighting.light_x", n_args, args, 0, return_value, error);
}

static gboolean
host_lighting_light_y(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return light_field(user_data, "lf.lighting.light_y", n_args, args, 1, return_value, error);
}

static gboolean
host_lighting_light_z(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return light_field(user_data, "lf.lighting.light_z", n_args, args, 2, return_value, error);
}

static gboolean
host_lighting_light_radius(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return light_field(user_data, "lf.lighting.light_radius", n_args, args, 3, return_value,
	                   error);
}

static gboolean
host_lighting_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLighting *lighting;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.lighting.enabled", n_args, 0, 0, error))
		return FALSE;
	lighting = require_lighting(user_data, "lf.lighting.enabled", error);
	if (lighting == NULL)
		return FALSE;

	lf_script_return_boolean(return_value, lf_lighting_get_enabled(lighting));
	return TRUE;
}

static gboolean
host_lighting_set_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLighting *lighting;
	gboolean enabled;

	(void)scripting;
	if (!lf_script_check_arity("lf.lighting.set_enabled", n_args, 1, 1, error))
		return FALSE;
	lighting = require_lighting(user_data, "lf.lighting.set_enabled", error);
	if (lighting == NULL)
		return FALSE;

	enabled = lf_script_value_is_truthy(&args[0]);
	lf_lighting_set_enabled(lighting, enabled);
	lf_script_return_boolean(return_value, enabled);
	return TRUE;
}

const LfHostFunction lf_script_api_lighting_functions[] = {
	{ "lf_lighting_ambient", host_lighting_ambient },
	{ "lf_lighting_sun", host_lighting_sun },
	{ "lf_lighting_torch", host_lighting_torch },
	{ "lf_lighting_torch_radius", host_lighting_torch_radius },
	{ "lf_lighting_lights", host_lighting_lights },
	{ "lf_lighting_light_x", host_lighting_light_x },
	{ "lf_lighting_light_y", host_lighting_light_y },
	{ "lf_lighting_light_z", host_lighting_light_z },
	{ "lf_lighting_light_radius", host_lighting_light_radius },
	{ "lf_lighting_enabled", host_lighting_enabled },
	{ "lf_lighting_set_enabled", host_lighting_set_enabled },
	{ NULL, NULL }
};

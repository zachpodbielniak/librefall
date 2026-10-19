/*
 * lf-script-api-photo.c - lf.photo.*: photo mode
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M21 unit U21.5)
 * (docs/photo/00_index.org).  Entering and leaving need the windowed
 * game (LF_ERROR_UNSUPPORTED headless); the rest needs a session.  Rows
 * are the panel's nicks (camera, fov, roll, dof, focus, aperture, preset,
 * exposure, contrast, saturation, vignette, grain, lut, time, weather,
 * frame, grid, hud, scale, timer, reset, shoot, exit).
 *
 *   active() -> bool                       photo mode is entered
 *   enter() -> bool                        windowed: as the photo-mode action
 *   exit() -> bool                         windowed
 *   frozen() -> bool                       the world is held
 *   hud_hidden() -> bool
 *   can_freeze() -> bool
 *   set_can_freeze(bool)                   the online seam
 *   rows() -> string                       "row\tlabel\tvalue" lines of the rows offered now
 *   value(row) -> string                   the row's value as the panel shows it
 *   step(row [, direction [, fast]]) -> bool   direction -1 or 1 (default 1)
 *   activate(row) -> bool                  Enter on the row
 *   camera(x, y, z [, yaw, pitch]) -> bool the photo camera there (degrees; entered)
 *   position() -> string                   "x,y,z,yaw,pitch,roll,fov" of the photo camera
 *   set_time(hour) -> bool                 the hour override (the host needs a clock)
 *   set_weather(id) -> bool                a weather override (a listed one)
 *   shoot() -> bool                        the shutter (the timer, if set, counts first)
 *   pending() -> bool                      a photo is requested and not yet rendered
 *   last_path() -> string                  the last photo written, or nil
 *   message() -> string                    the panel's last line, or nil
 *   metadata(path) -> string               "key\tvalue" lines of a photo's text entries
 *                                          (PNG, JPEG or WebP)
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

#define HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

/* the session's photo mode (made on first use) after an arity check */
static LfPhoto *
require_photo(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	return lf_photo_new_for_session(session);
}

/* a row's nick */
static gboolean
require_row(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	LfPhotoRow    *out,
	GError       **error
){
	const gchar *text;
	gint value;

	text = lf_script_require_string(name, args, index, error);
	if (text == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_PHOTO_ROW, text, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown row \"%s\"", name, text);
		return FALSE;
	}
	*out = (LfPhotoRow)value;
	return TRUE;
}

/* a boolean (or number) argument */
static gboolean
bool_arg(
	const GValue *args,
	guint         index
){
	if (G_VALUE_HOLDS_BOOLEAN(&args[index]))
		return g_value_get_boolean(&args[index]);
	if (G_VALUE_HOLDS_DOUBLE(&args[index]))
		return g_value_get_double(&args[index]) != 0.0;
	if (G_VALUE_HOLDS_INT(&args[index]))
		return g_value_get_int(&args[index]) != 0;
	if (G_VALUE_HOLDS_INT64(&args[index]))
		return g_value_get_int64(&args[index]) != 0;
	return FALSE;
}

HOST(host_active)
{
	LfPhoto *photo;

	(void)scripting;
	(void)args;
	if ((photo = require_photo(user_data, "lf.photo.active", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_photo_is_active(photo));
	return TRUE;
}

/* enter and exit go through the game: the rig and the pointer are the window's */
static gboolean
switch_mode(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	gboolean      on,
	GValue       *return_value,
	GError      **error
){
	LfGame *game;

	if (!lf_script_check_arity(name, n_args, 0, 0, error))
		return FALSE;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return FALSE;
	if (!lf_game_set_photo_mode(game, on, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_enter)
{
	(void)scripting;
	(void)args;
	return switch_mode(user_data, "lf.photo.enter", n_args, TRUE, return_value, error);
}

HOST(host_exit)
{
	(void)scripting;
	(void)args;
	return switch_mode(user_data, "lf.photo.exit", n_args, FALSE, return_value, error);
}

HOST(host_frozen)
{
	LfPhoto *photo;

	(void)scripting;
	(void)args;
	if ((photo = require_photo(user_data, "lf.photo.frozen", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_photo_is_frozen(photo));
	return TRUE;
}

HOST(host_hud_hidden)
{
	LfPhoto *photo;

	(void)scripting;
	(void)args;
	if ((photo = require_photo(user_data, "lf.photo.hud_hidden", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_photo_is_hud_hidden(photo));
	return TRUE;
}

HOST(host_can_freeze)
{
	LfPhoto *photo;

	(void)scripting;
	(void)args;
	if ((photo = require_photo(user_data, "lf.photo.can_freeze", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_photo_get_can_freeze(photo));
	return TRUE;
}

HOST(host_set_can_freeze)
{
	LfPhoto *photo;

	(void)scripting;
	(void)return_value;
	if ((photo = require_photo(user_data, "lf.photo.set_can_freeze", n_args, 1, 1, error)) == NULL)
		return FALSE;
	lf_photo_set_can_freeze(photo, bool_arg(args, 0));
	return TRUE;
}

HOST(host_rows)
{
	g_autoptr(GString) out = NULL;
	LfPhoto *photo;
	LfPhotoRow rows[LF_PHOTO_ROW_COUNT];
	guint n;
	guint i;

	(void)scripting;
	(void)args;
	if ((photo = require_photo(user_data, "lf.photo.rows", n_args, 0, 0, error)) == NULL)
		return FALSE;
	n = lf_photo_list_rows(photo, rows);
	out = g_string_new(NULL);
	for (i = 0; i < n; i++) {
		g_autofree gchar *value = lf_photo_row_get_value(photo, rows[i]);

		g_string_append_printf(out, "%s%s\t%s\t%s", i > 0 ? "\n" : "",
		                       lf_enum_to_nick(LF_TYPE_PHOTO_ROW, (gint)rows[i]),
		                       lf_photo_row_get_label(rows[i]), value);
	}
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

HOST(host_value)
{
	g_autofree gchar *value = NULL;
	LfPhoto *photo;
	LfPhotoRow row;

	(void)scripting;
	if ((photo = require_photo(user_data, "lf.photo.value", n_args, 1, 1, error)) == NULL ||
	    !require_row("lf.photo.value", args, 0, &row, error))
		return FALSE;
	value = lf_photo_row_get_value(photo, row);
	lf_script_return_string(return_value, value);
	return TRUE;
}

HOST(host_step)
{
	LfPhoto *photo;
	LfPhotoRow row;
	gdouble direction;

	(void)scripting;
	if ((photo = require_photo(user_data, "lf.photo.step", n_args, 1, 3, error)) == NULL ||
	    !require_row("lf.photo.step", args, 0, &row, error))
		return FALSE;
	direction = 1.0;
	if (n_args > 1 && !lf_script_require_number("lf.photo.step", args, 1, &direction, error))
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_photo_row_step(photo, row, direction < 0.0 ? -1 : 1, n_args > 2 && bool_arg(args, 2)));
	return TRUE;
}

HOST(host_activate)
{
	LfPhoto *photo;
	LfPhotoRow row;

	(void)scripting;
	if ((photo = require_photo(user_data, "lf.photo.activate", n_args, 1, 1, error)) == NULL ||
	    !require_row("lf.photo.activate", args, 0, &row, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_photo_row_activate(photo, row));
	return TRUE;
}

/* the photo camera needs photo mode entered */
static LrgPhotoCameraController *
require_camera(
	LfPhoto      *photo,
	const gchar  *name,
	GError      **error
){
	LrgPhotoCameraController *camera;

	camera = lrg_photo_mode_get_camera_controller(lf_photo_get_mode(photo));
	if (camera == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: photo mode is not entered", name);
	return camera;
}

HOST(host_camera)
{
	g_autoptr(GrlVector3) position = NULL;
	LrgPhotoCameraController *camera;
	LfPhoto *photo;
	gfloat xyz[3];
	gdouble angle;

	(void)scripting;
	if ((photo = require_photo(user_data, "lf.photo.camera", n_args, 3, 5, error)) == NULL ||
	    !lf_script_require_position("lf.photo.camera", args, 0, xyz, error) ||
	    (camera = require_camera(photo, "lf.photo.camera", error)) == NULL)
		return FALSE;
	position = grl_vector3_new(xyz[0], xyz[1], xyz[2]);
	lrg_photo_camera_controller_set_position(camera, position);
	if (n_args > 3) {
		if (!lf_script_require_number("lf.photo.camera", args, 3, &angle, error))
			return FALSE;
		lrg_photo_camera_controller_set_yaw(camera, (gfloat)angle);
	}
	if (n_args > 4) {
		if (!lf_script_require_number("lf.photo.camera", args, 4, &angle, error))
			return FALSE;
		lrg_photo_camera_controller_set_pitch(camera, (gfloat)angle);
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_position)
{
	g_autoptr(GrlVector3) p = NULL;
	g_autofree gchar *text = NULL;
	LrgPhotoCameraController *camera;
	LfPhoto *photo;

	(void)scripting;
	(void)args;
	if ((photo = require_photo(user_data, "lf.photo.position", n_args, 0, 0, error)) == NULL ||
	    (camera = require_camera(photo, "lf.photo.position", error)) == NULL)
		return FALSE;
	p = lrg_photo_camera_controller_get_position(camera);
	text = g_strdup_printf("%.3f,%.3f,%.3f,%.2f,%.2f,%.2f,%.2f", p->x, p->y, p->z,
	                       lrg_photo_camera_controller_get_yaw(camera),
	                       lrg_photo_camera_controller_get_pitch(camera),
	                       lrg_photo_camera_controller_get_roll(camera),
	                       lrg_photo_camera_controller_get_fov(camera));
	lf_script_return_string(return_value, text);
	return TRUE;
}

HOST(host_set_time)
{
	LfPhoto *photo;
	gdouble hour;

	(void)scripting;
	if ((photo = require_photo(user_data, "lf.photo.set_time", n_args, 1, 1, error)) == NULL ||
	    !lf_script_require_number("lf.photo.set_time", args, 0, &hour, error))
		return FALSE;
	lf_script_return_boolean(return_value, lrg_photo_mode_set_time_of_day(lf_photo_get_mode(photo), (gfloat)hour));
	return TRUE;
}

HOST(host_set_weather)
{
	LfPhoto *photo;
	const gchar *id;

	(void)scripting;
	if ((photo = require_photo(user_data, "lf.photo.set_weather", n_args, 1, 1, error)) == NULL)
		return FALSE;
	id = lf_script_require_string("lf.photo.set_weather", args, 0, error);
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lrg_photo_mode_set_weather(lf_photo_get_mode(photo), id));
	return TRUE;
}

HOST(host_shoot)
{
	g_autoptr(GError) local = NULL;
	LfPhoto *photo;

	(void)scripting;
	(void)args;
	if ((photo = require_photo(user_data, "lf.photo.shoot", n_args, 0, 0, error)) == NULL)
		return FALSE;
	/* a refusal is a false, the panel's message says why */
	if (!lrg_photo_mode_shoot(lf_photo_get_mode(photo), &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.photo.shoot: %s", local->message);
		return FALSE;
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_pending)
{
	LfPhoto *photo;

	(void)scripting;
	(void)args;
	if ((photo = require_photo(user_data, "lf.photo.pending", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lrg_photo_mode_is_capture_pending(lf_photo_get_mode(photo)));
	return TRUE;
}

HOST(host_last_path)
{
	LfPhoto *photo;
	const gchar *path;

	(void)scripting;
	(void)args;
	if ((photo = require_photo(user_data, "lf.photo.last_path", n_args, 0, 0, error)) == NULL)
		return FALSE;
	/* gaps (G10): the file as written (a JPEG or a WebP under photo.format) */
	path = lf_photo_get_last_path(photo);
	if (path == NULL)
		path = lrg_photo_mode_get_last_path(lf_photo_get_mode(photo));
	if (path != NULL)
		lf_script_return_string(return_value, path);
	return TRUE;
}

HOST(host_message)
{
	LfPhoto *photo;
	const gchar *text;

	(void)scripting;
	(void)args;
	if ((photo = require_photo(user_data, "lf.photo.message", n_args, 0, 0, error)) == NULL)
		return FALSE;
	text = lf_photo_get_message(photo);
	if (text != NULL)
		lf_script_return_string(return_value, text);
	return TRUE;
}

/* g_ptr_array_sort() hands pointers to the elements */
static gint
compare_keys(
	gconstpointer a,
	gconstpointer b
){
	return strcmp(*(const gchar * const *)a, *(const gchar * const *)b);
}

HOST(host_metadata)
{
	g_autoptr(GHashTable) table = NULL;
	g_autoptr(GString) out = NULL;
	g_autoptr(GPtrArray) keys = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	const gchar *path;
	guint i;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.photo.metadata", n_args, 1, 1, error))
		return FALSE;
	path = lf_script_require_string("lf.photo.metadata", args, 0, error);
	if (path == NULL)
		return FALSE;
	/* gaps (G10): PNG text chunks, JPEG comments or WebP XMP */
	table = lf_photo_export_read_metadata(path, error);
	if (table == NULL)
		return FALSE;
	/* sorted, so a script sees the same lines every run */
	keys = g_ptr_array_new();
	g_hash_table_iter_init(&iter, table);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_ptr_array_add(keys, key);
	g_ptr_array_sort(keys, compare_keys);
	out = g_string_new(NULL);
	for (i = 0; i < keys->len; i++)
		g_string_append_printf(out, "%s%s\t%s", i > 0 ? "\n" : "", (const gchar *)g_ptr_array_index(keys, i),
		                       (const gchar *)g_hash_table_lookup(table, g_ptr_array_index(keys, i)));
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

const LfHostFunction lf_script_api_photo_functions[] = {
	{ "lf_photo_active", host_active },
	{ "lf_photo_enter", host_enter },
	{ "lf_photo_exit", host_exit },
	{ "lf_photo_frozen", host_frozen },
	{ "lf_photo_hud_hidden", host_hud_hidden },
	{ "lf_photo_can_freeze", host_can_freeze },
	{ "lf_photo_set_can_freeze", host_set_can_freeze },
	{ "lf_photo_rows", host_rows },
	{ "lf_photo_value", host_value },
	{ "lf_photo_step", host_step },
	{ "lf_photo_activate", host_activate },
	{ "lf_photo_camera", host_camera },
	{ "lf_photo_position", host_position },
	{ "lf_photo_set_time", host_set_time },
	{ "lf_photo_set_weather", host_set_weather },
	{ "lf_photo_shoot", host_shoot },
	{ "lf_photo_pending", host_pending },
	{ "lf_photo_last_path", host_last_path },
	{ "lf_photo_message", host_message },
	{ "lf_photo_metadata", host_metadata },
	{ NULL, NULL }
};

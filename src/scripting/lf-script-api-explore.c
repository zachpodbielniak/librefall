/*
 * lf-script-api-explore.c - lf.explore.*: map pins, the way out, the
 * dungeon sense and the lever echo
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 unit U8.8)
 * (docs/explore/00_index.org).  The model functions need a session, the
 * HUD functions (pin_label, pin_mark, way_out_mark, travel_pin,
 * travel_pin_marks) the windowed game (LF_ERROR_UNSUPPORTED headless).
 *
 *   pin_add(name, map_x, map_y) -> int   a location pin, its id
 *   pin_here([name]) -> int              a pin where the player stands
 *   pin_remove(id) -> bool
 *   pin_rename(id, name) -> bool
 *   pin_toggle(map_x, map_y, name) -> int  the travel map's click: 0
 *                                        when a pin was removed
 *   pins() -> string                     the ids, oldest first: "1,2,5"
 *   pin_count() -> int
 *   pin(id) -> string                    "name\tmap_x\tmap_y\tspace\tx,y,z"
 *                                        (space "" for a location pin)
 *   pin_choose(id) -> bool               0 for none
 *   pin_chosen() -> int
 *   pin_position(id) -> string           "x,y,z" in this space, or nil
 *   pin_label() -> string                the HUD's label, or nil
 *   pin_mark() -> number                 the compass mark, 0 .. 1, or -1
 *   pins_window() -> bool                the pin list window (G7)
 *   travel_pin() -> bool                 pins the travel map's selection
 *   travel_pin_marks() -> int            pin marks the travel map shows
 *   way_out() -> string                  "distance,bearing,walkable,x,y,z",
 *                                        "" outside dungeons
 *   way_out_mark() -> number             the compass mark, 0 .. 1, or -1
 *   raid_mark() -> number                the red raid/gate/boss compass
 *                                        mark, 0 .. 1, or -1 (gaps G10)
 *   pulse() -> string                    "ok", or why not
 *   sense_marks() -> string              "kind x y z;..." nearest first
 *   sense_left() -> number               seconds the marks still show
 *   sense_cooldown() -> number           seconds before the next pulse
 *   echo(load_id) -> bool                an echo mark on an object
 *   echoes() -> int                      echo marks shown
 *   echo_text() -> string                the echo's message, or nil
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* the session's pins (after an arity check), or an error */
static LfMapPins *
require_pins(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	LfSession   **out_session,
	GError      **error
){
	LfSession *session;
	LfMapPins *pins;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	pins = lf_map_pins_get_for_session(session);
	if (pins == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no map pins", name);
	if (out_session != NULL)
		*out_session = session;
	return pins;
}

static LfDungeonSense *
require_sense(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	LfSession   **out_session,
	GError      **error
){
	LfSession *session;
	LfDungeonSense *sense;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	sense = lf_dungeon_sense_get_for_session(session);
	if (sense == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no dungeon sense", name);
	if (out_session != NULL)
		*out_session = session;
	return sense;
}

static LfUiManager *
require_ui(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	GError      **error
){
	LfGame *game;
	LfUiManager *ui;

	if (!lf_script_check_arity(name, n_args, 0, 0, error))
		return NULL;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return NULL;
	ui = lf_game_get_ui(game);
	if (ui == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: this game has no windows", name);
	return ui;
}

static gboolean
require_id(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint         *out,
	GError       **error
){
	gdouble value;

	if (!lf_script_require_number(name, args, index, &value, error))
		return FALSE;
	if (value < 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a pin id is 0 or more", name);
		return FALSE;
	}
	*out = (guint)value;
	return TRUE;
}

/* lf.explore.pin_add(name, map_x, map_y) -> int */
static gboolean
host_pin_add(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMapPins *pins;
	const gchar *name;
	gdouble x;
	gdouble y;
	guint id;

	(void)scripting;
	pins = require_pins(user_data, "lf.explore.pin_add", n_args, 3, 3, NULL, error);
	name = pins != NULL ? lf_script_require_string("lf.explore.pin_add", args, 0, error) : NULL;
	if (name == NULL || !lf_script_require_number("lf.explore.pin_add", args, 1, &x, error) ||
	    !lf_script_require_number("lf.explore.pin_add", args, 2, &y, error))
		return FALSE;
	id = lf_map_pins_add(pins, name, (gint)x, (gint)y, NULL, NULL, error);
	if (id == 0)
		return FALSE;
	lf_script_return_int(return_value, id);
	return TRUE;
}

/* lf.explore.pin_here([name]) -> int */
static gboolean
host_pin_here(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfMapPins *pins;
	const gchar *name;
	guint id;

	(void)scripting;
	pins = require_pins(user_data, "lf.explore.pin_here", n_args, 0, 1, &session, error);
	if (pins == NULL)
		return FALSE;
	name = NULL;
	if (n_args > 0 && (name = lf_script_require_string("lf.explore.pin_here", args, 0, error)) == NULL)
		return FALSE;
	id = lf_map_pins_add_here(pins, session, name, error);
	if (id == 0)
		return FALSE;
	lf_script_return_int(return_value, id);
	return TRUE;
}

/* lf.explore.pin_remove(id) -> bool */
static gboolean
host_pin_remove(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMapPins *pins;
	guint id;

	(void)scripting;
	pins = require_pins(user_data, "lf.explore.pin_remove", n_args, 1, 1, NULL, error);
	if (pins == NULL || !require_id("lf.explore.pin_remove", args, 0, &id, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_map_pins_remove(pins, id));
	return TRUE;
}

/* lf.explore.pin_rename(id, name) -> bool */
static gboolean
host_pin_rename(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMapPins *pins;
	const gchar *name;
	guint id;

	(void)scripting;
	pins = require_pins(user_data, "lf.explore.pin_rename", n_args, 2, 2, NULL, error);
	if (pins == NULL || !require_id("lf.explore.pin_rename", args, 0, &id, error))
		return FALSE;
	name = lf_script_require_string("lf.explore.pin_rename", args, 1, error);
	if (name == NULL || !lf_map_pins_rename(pins, id, name, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.explore.pin_toggle(map_x, map_y, name) -> int */
static gboolean
host_pin_toggle(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMapPins *pins;
	const gchar *name;
	gdouble x;
	gdouble y;

	(void)scripting;
	pins = require_pins(user_data, "lf.explore.pin_toggle", n_args, 3, 3, NULL, error);
	if (pins == NULL || !lf_script_require_number("lf.explore.pin_toggle", args, 0, &x, error) ||
	    !lf_script_require_number("lf.explore.pin_toggle", args, 1, &y, error))
		return FALSE;
	name = lf_script_require_string("lf.explore.pin_toggle", args, 2, error);
	if (name == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_map_pins_toggle_location(pins, (gint)x, (gint)y, name));
	return TRUE;
}

/* lf.explore.pins() -> string */
static gboolean
host_pins(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) list = NULL;
	LfMapPins *pins;
	GString *text;
	guint i;

	(void)scripting;
	(void)args;
	pins = require_pins(user_data, "lf.explore.pins", n_args, 0, 0, NULL, error);
	if (pins == NULL)
		return FALSE;
	list = lf_map_pins_list(pins);
	text = g_string_new(NULL);
	for (i = 0; i < list->len; i++)
		g_string_append_printf(text, "%s%u", i > 0 ? "," : "", ((LfMapPin *)g_ptr_array_index(list, i))->id);
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* lf.explore.pin_count() -> int */
static gboolean
host_pin_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMapPins *pins;

	(void)scripting;
	(void)args;
	pins = require_pins(user_data, "lf.explore.pin_count", n_args, 0, 0, NULL, error);
	if (pins == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_map_pins_get_count(pins));
	return TRUE;
}

/* lf.explore.pin(id) -> string */
static gboolean
host_pin(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfMapPin) pin = NULL;
	g_autofree gchar *text = NULL;
	LfMapPins *pins;
	guint id;

	(void)scripting;
	pins = require_pins(user_data, "lf.explore.pin", n_args, 1, 1, NULL, error);
	if (pins == NULL || !require_id("lf.explore.pin", args, 0, &id, error))
		return FALSE;
	pin = lf_map_pins_get(pins, id);
	if (pin == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.explore.pin: no pin %u", id);
		return FALSE;
	}
	text = g_strdup_printf("%s\t%d\t%d\t%s\t%.2f,%.2f,%.2f", pin->name, pin->map_x, pin->map_y,
	                       pin->space != NULL ? pin->space : "", pin->position[0], pin->position[1],
	                       pin->position[2]);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.explore.pin_choose(id) -> bool */
static gboolean
host_pin_choose(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMapPins *pins;
	guint id;

	(void)scripting;
	pins = require_pins(user_data, "lf.explore.pin_choose", n_args, 1, 1, NULL, error);
	if (pins == NULL || !require_id("lf.explore.pin_choose", args, 0, &id, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_map_pins_set_chosen(pins, id));
	return TRUE;
}

/* lf.explore.pin_chosen() -> int */
static gboolean
host_pin_chosen(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMapPins *pins;

	(void)scripting;
	(void)args;
	pins = require_pins(user_data, "lf.explore.pin_chosen", n_args, 0, 0, NULL, error);
	if (pins == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_map_pins_get_chosen(pins));
	return TRUE;
}

/* lf.explore.pin_position(id) -> string or nil */
static gboolean
host_pin_position(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfSession *session;
	LfMapPins *pins;
	gfloat where[3];
	guint id;

	(void)scripting;
	pins = require_pins(user_data, "lf.explore.pin_position", n_args, 1, 1, &session, error);
	if (pins == NULL || !require_id("lf.explore.pin_position", args, 0, &id, error))
		return FALSE;
	if (!lf_map_pins_resolve(pins, session, id, where))
		return TRUE;
	text = g_strdup_printf("%.2f,%.2f,%.2f", where[0], where[1], where[2]);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.explore.pin_label() -> string or nil */
static gboolean
host_pin_label(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	ui = require_ui(user_data, "lf.explore.pin_label", n_args, error);
	if (ui == NULL)
		return FALSE;
	lf_ui_explore_update(ui);
	if (lf_ui_explore_get_pin_label(ui) != NULL)
		lf_script_return_string(return_value, lf_ui_explore_get_pin_label(ui));
	return TRUE;
}

/* lf.explore.pins_window() -> bool: the pin list (the picker window; G7) */
static gboolean
host_pins_window(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	ui = require_ui(user_data, "lf.explore.pins_window", n_args, error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_explore_open_pins(ui));
	return TRUE;
}

/* lf.explore.pin_mark() -> number */
static gboolean
host_pin_mark(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	gfloat lerp;

	(void)scripting;
	(void)args;
	ui = require_ui(user_data, "lf.explore.pin_mark", n_args, error);
	if (ui == NULL)
		return FALSE;
	lf_ui_explore_update(ui);
	lf_script_return_double(return_value, lf_ui_explore_get_pin_mark(ui, &lerp) ? lerp : -1.0);
	return TRUE;
}

/* lf.explore.travel_pin() -> bool */
static gboolean
host_travel_pin(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	ui = require_ui(user_data, "lf.explore.travel_pin", n_args, error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_travel_map_window_toggle_pin(ui));
	return TRUE;
}

/* lf.explore.travel_pin_marks() -> int */
static gboolean
host_travel_pin_marks(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	ui = require_ui(user_data, "lf.explore.travel_pin_marks", n_args, error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_ui_travel_map_window_get_pin_mark_count(ui));
	return TRUE;
}

/* lf.explore.way_out() -> string */
static gboolean
host_way_out(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfSession *session;
	LfWayOut way;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.explore.way_out", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.explore.way_out", error);
	if (session == NULL)
		return FALSE;
	if (!lf_way_out_for_session(session, &way)) {
		lf_script_return_string(return_value, "");
		return TRUE;
	}
	text = g_strdup_printf("%.2f,%.1f,%s,%.2f,%.2f,%.2f", way.distance, way.bearing,
	                       way.walkable ? "true" : "false", way.exit[0], way.exit[1], way.exit[2]);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.explore.way_out_mark() -> number */
static gboolean
host_way_out_mark(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	gfloat lerp;

	(void)scripting;
	(void)args;
	ui = require_ui(user_data, "lf.explore.way_out_mark", n_args, error);
	if (ui == NULL)
		return FALSE;
	lf_ui_explore_update(ui);
	lf_script_return_double(return_value, lf_ui_explore_get_way_out_mark(ui, &lerp) ? lerp : -1.0);
	return TRUE;
}

/* lf.explore.raid_mark() -> number (gaps G10: the gate's, the sigil's or a world boss's mark offline) */
static gboolean
host_raid_mark(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	gfloat lerp;

	(void)scripting;
	(void)args;
	ui = require_ui(user_data, "lf.explore.raid_mark", n_args, error);
	if (ui == NULL)
		return FALSE;
	lf_ui_explore_update(ui);
	lf_script_return_double(return_value, lf_ui_explore_get_raid_mark(ui, &lerp) ? lerp : -1.0);
	return TRUE;
}

/* lf.explore.pulse() -> string */
static gboolean
host_pulse(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refusal = NULL;
	LfDungeonSense *sense;
	LfSession *session;

	(void)scripting;
	(void)args;
	sense = require_sense(user_data, "lf.explore.pulse", n_args, 0, 0, &session, error);
	if (sense == NULL)
		return FALSE;
	if (!lf_dungeon_sense_pulse(sense, session, &refusal))
		lf_script_return_string(return_value, refusal->message);
	else
		lf_script_return_string(return_value, "ok");
	return TRUE;
}

/* lf.explore.sense_marks() -> string */
static gboolean
host_sense_marks(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) marks = NULL;
	LfDungeonSense *sense;
	GString *text;
	guint i;

	(void)scripting;
	(void)args;
	sense = require_sense(user_data, "lf.explore.sense_marks", n_args, 0, 0, NULL, error);
	if (sense == NULL)
		return FALSE;
	marks = lf_dungeon_sense_get_marks(sense);
	text = g_string_new(NULL);
	for (i = 0; i < marks->len; i++) {
		const LfSenseMark *mark;

		mark = (const LfSenseMark *)g_ptr_array_index(marks, i);
		g_string_append_printf(text, "%s%s %.2f %.2f %.2f", i > 0 ? ";" : "",
		                       lf_enum_to_nick(LF_TYPE_SENSE_KIND, (gint)mark->kind),
		                       mark->position[0], mark->position[1], mark->position[2]);
	}
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* lf.explore.sense_left() -> number */
static gboolean
host_sense_left(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfDungeonSense *sense;

	(void)scripting;
	(void)args;
	sense = require_sense(user_data, "lf.explore.sense_left", n_args, 0, 0, NULL, error);
	if (sense == NULL)
		return FALSE;
	lf_script_return_double(return_value, lf_dungeon_sense_get_reveal_left(sense));
	return TRUE;
}

/* lf.explore.sense_cooldown() -> number */
static gboolean
host_sense_cooldown(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfDungeonSense *sense;

	(void)scripting;
	(void)args;
	sense = require_sense(user_data, "lf.explore.sense_cooldown", n_args, 0, 0, NULL, error);
	if (sense == NULL)
		return FALSE;
	lf_script_return_double(return_value, lf_dungeon_sense_get_cooldown_left(sense));
	return TRUE;
}

/* lf.explore.echo(load_id) -> bool */
static gboolean
host_echo(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfDungeonSense *sense;
	LfSession *session;
	guint64 load_id;

	(void)scripting;
	sense = require_sense(user_data, "lf.explore.echo", n_args, 1, 1, &session, error);
	if (sense == NULL || !lf_script_require_load_id("lf.explore.echo", args, 0, &load_id, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_dungeon_sense_echo(sense, session, load_id));
	return TRUE;
}

/* lf.explore.echoes() -> int */
static gboolean
host_echoes(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) echoes = NULL;
	LfDungeonSense *sense;

	(void)scripting;
	(void)args;
	sense = require_sense(user_data, "lf.explore.echoes", n_args, 0, 0, NULL, error);
	if (sense == NULL)
		return FALSE;
	echoes = lf_dungeon_sense_get_echoes(sense);
	lf_script_return_int(return_value, echoes->len);
	return TRUE;
}

/* lf.explore.echo_text() -> string or nil */
static gboolean
host_echo_text(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfDungeonSense *sense;
	LfSession *session;

	(void)scripting;
	(void)args;
	sense = require_sense(user_data, "lf.explore.echo_text", n_args, 0, 0, &session, error);
	if (sense == NULL)
		return FALSE;
	text = lf_dungeon_sense_describe_echo(sense, session);
	if (text != NULL)
		lf_script_return_string(return_value, text);
	return TRUE;
}

const LfHostFunction lf_script_api_explore_functions[] = {
	{ "lf_explore_pin_add", host_pin_add },
	{ "lf_explore_pin_here", host_pin_here },
	{ "lf_explore_pin_remove", host_pin_remove },
	{ "lf_explore_pin_rename", host_pin_rename },
	{ "lf_explore_pin_toggle", host_pin_toggle },
	{ "lf_explore_pins", host_pins },
	{ "lf_explore_pin_count", host_pin_count },
	{ "lf_explore_pin", host_pin },
	{ "lf_explore_pin_choose", host_pin_choose },
	{ "lf_explore_pin_chosen", host_pin_chosen },
	{ "lf_explore_pin_position", host_pin_position },
	{ "lf_explore_pin_label", host_pin_label },
	{ "lf_explore_pin_mark", host_pin_mark },
	{ "lf_explore_pins_window", host_pins_window },
	{ "lf_explore_travel_pin", host_travel_pin },
	{ "lf_explore_travel_pin_marks", host_travel_pin_marks },
	{ "lf_explore_way_out", host_way_out },
	{ "lf_explore_way_out_mark", host_way_out_mark },
	{ "lf_explore_pulse", host_pulse },
	{ "lf_explore_sense_marks", host_sense_marks },
	{ "lf_explore_sense_left", host_sense_left },
	{ "lf_explore_sense_cooldown", host_sense_cooldown },
	{ "lf_explore_echo", host_echo },
	{ "lf_explore_echoes", host_echoes },
	{ "lf_explore_echo_text", host_echo_text },
	{ "lf_explore_raid_mark", host_raid_mark },
	{ NULL, NULL }
};

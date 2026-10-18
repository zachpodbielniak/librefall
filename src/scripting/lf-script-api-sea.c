/*
 * lf-script-api-sea.c - lf.sea.*: owned ships, the helm, the harbours,
 * the wind, deep water and the lighthouses
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M15 unit U15.1)
 * (docs/sea/00_index.org).  The model functions need a session; open,
 * window_take and window_lines the windowed game (LF_ERROR_UNSUPPORTED
 * headless).  Types, states, places, services and regions are the
 * enums' nicks; positions are Daggerfall world coordinates (X east, Z
 * north, 40 units a metre).  Steering is the player's own movement
 * (lf.player.move): at the helm Forward / Back row (or set the sails on
 * a ship without oars), with Run they set the sails, Right / Left put
 * the helm over.
 *
 *   enabled() -> bool                     sea.enabled
 *   types() -> string                     "rowboat,sloop,cog,caravel,carrack"
 *   type(type) -> string                  "name\tprice\thull\tcargo\tcrew-min\t
 *                                         crew-max\toars\tsail\tturn\tdepth"
 *   list() -> string                      owned ids, oldest first: "1,2"
 *   ship(id) -> string                    "type\tname\tstate\thull\tcrew\tcargo\t
 *                                         x\tz\theading\tspeed\tsail\tdraft\t
 *                                         harbour\tberth" (an unknown id raises)
 *   add(type [, name]) -> int             owned (anchored nowhere yet)
 *   remove(id) -> bool                    refusals raise
 *   place(id, x, z, heading) -> bool      at anchor there; refusals raise
 *   berth(id, harbour, index) -> bool     refusals raise
 *   set_crew(id, hands) -> bool           (tests) clamped to her maximum
 *   set_cargo(id, kg) -> bool             (tests)
 *   harbour() -> string                   the harbour the player is at, or nil
 *   harbour_at(map_x, map_y) -> string    the pixel's harbour id, or nil
 *   harbour_info(id) -> string            "name\tmap_x\tmap_y\tberths\tdepth\theading"
 *   place_of(id, place [, index]) -> string  "x,z,heading"
 *   go_to(id, place [, index]) -> bool    the player there (a berth: in the water)
 *   board([id]) -> bool                   refusals raise
 *   leave() -> bool                       refusals raise
 *   helm() -> int                         the ship at the helm, 0 for none
 *   anchor([down]) -> bool                the anchor (set it when given)
 *   sail([value]) -> number               the canvas set (set it when given)
 *   wind() -> string                      "towards,speed"
 *   set_wind(towards, speed) / clear_wind()
 *   depth([x, z]) -> number               metres of water (the player's when no point)
 *   region([x, z]) -> string              the sea region
 *   deep([x, z]) -> bool                  deep water (the fishing grounds)
 *   coast(map_x, map_y) -> string         the pixel's place on the coast
 *   shore(map_x, map_y) -> int            shoreline points (step 4)
 *   sea_level() -> number                 engine Y of the surface, or nil
 *   world() -> string                     the player's "x,z", or nil inside
 *   offers(service [, harbour]) -> string "action\tprice\tavailable\tlabel" lines
 *   take(service, index [, harbour]) -> bool  refusals raise
 *   lit() -> bool                         the lighthouses burn
 *   lighthouse() -> string                "bearing,distance" of the nearest, or nil
 *   describe() -> string                  the helm's HUD line, or nil
 *   open(service) -> bool                 windowed: the harbour window
 *   window_take(index) -> bool            windowed: as a click and Take
 *   window_lines() -> string              windowed: the window's lines, "\n" joined
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "sea/lf-sea-private.h"

#include <math.h>
#include <string.h>

#define HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

/* the session's sea (after an arity check), or an error */
static LfSea *
require_sea(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfSea *sea;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	sea = lf_sea_get_for_session(session);
	if (sea == NULL || lf_sea_get_table(sea) == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no sea", name);
	return sea != NULL && lf_sea_get_table(sea) != NULL ? sea : NULL;
}

static LfUiManager *
require_ui(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfGame *game;
	LfUiManager *ui;

	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return NULL;
	ui = lf_game_get_ui(game);
	if (ui == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: this game has no windows", name);
	return ui;
}

static gboolean
require_nick(
	const gchar   *name,
	GType          type,
	const GValue  *args,
	guint          index,
	gint          *out,
	GError       **error
){
	const gchar *text;

	text = lf_script_require_string(name, args, index, error);
	if (text == NULL)
		return FALSE;
	if (!lf_enum_from_nick(type, text, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown value \"%s\"", name, text);
		return FALSE;
	}
	return TRUE;
}

static gboolean
require_count(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint         *out,
	GError       **error
){
	gdouble value;

	if (!lf_script_require_number(name, args, index, &value, error))
		return FALSE;
	if (value < 0.0 || value > 1.0e9) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: argument %u is out of range", name, index + 1u);
		return FALSE;
	}
	*out = (guint)value;
	return TRUE;
}

static LfShip *
require_ship(
	LfSea         *sea,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfShip *ship;
	guint id;

	if (!require_count(name, args, index, &id, error))
		return NULL;
	ship = lf_sea_find_ship(sea, id);
	if (ship == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no ship %u", name, id);
	return ship;
}

/* an optional point (x, z) at @index, else the player's */
static gboolean
point_or_player(
	LfSea         *sea,
	const gchar   *name,
	const GValue  *args,
	guint          n_args,
	guint          index,
	gdouble       *x,
	gdouble       *z,
	GError       **error
){
	if (n_args > index) {
		if (n_args < index + 2u) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a point is x and z", name);
			return FALSE;
		}
		return lf_script_require_number(name, args, index, x, error) &&
		       lf_script_require_number(name, args, index + 1u, z, error);
	}
	if (!lf_sea_get_player_world(sea, x, z)) {
		*x = NAN;
		*z = NAN;
	}
	return TRUE;
}

/* --- the fleet --- */

HOST(host_enabled)
{
	LfSea *sea;

	(void)scripting;
	(void)args;
	if ((sea = require_sea(user_data, "lf.sea.enabled", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_sea_is_enabled(sea));
	return TRUE;
}

HOST(host_types)
{
	g_autoptr(GString) out = NULL;
	LfSea *sea;
	guint i;

	(void)scripting;
	(void)args;
	if ((sea = require_sea(user_data, "lf.sea.types", n_args, 0, 0, error)) == NULL)
		return FALSE;
	out = g_string_new(NULL);
	for (i = 0; i < LF_SHIP_CLASS_COUNT; i++)
		g_string_append_printf(out, "%s%s", i > 0 ? "," : "", lf_enum_to_nick(LF_TYPE_SHIP_CLASS, (gint)i));
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

HOST(host_type)
{
	g_autofree gchar *line = NULL;
	const LfShipType *type;
	LfSea *sea;
	gint klass;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.type", n_args, 1, 1, error)) == NULL ||
	    !require_nick("lf.sea.type", LF_TYPE_SHIP_CLASS, args, 0, &klass, error))
		return FALSE;
	type = lf_ship_table_get_ship_type(lf_sea_get_table(sea), (LfShipClass)klass);
	line = g_strdup_printf("%s\t%d\t%d\t%.0f\t%u\t%u\t%.2f\t%.2f\t%.1f\t%.2f", type->name, type->price, type->hull,
	                       type->cargo, type->crew_min, type->crew_max, type->oars, type->sail, type->turn,
	                       type->depth);
	lf_script_return_string(return_value, line);
	return TRUE;
}

HOST(host_list)
{
	g_autoptr(GPtrArray) ships = NULL;
	g_autoptr(GString) out = NULL;
	LfSea *sea;
	guint i;

	(void)scripting;
	(void)args;
	if ((sea = require_sea(user_data, "lf.sea.list", n_args, 0, 0, error)) == NULL)
		return FALSE;
	ships = lf_sea_get_ships(sea);
	out = g_string_new(NULL);
	for (i = 0; i < ships->len; i++)
		g_string_append_printf(out, "%s%u", i > 0 ? "," : "", ((LfShip *)g_ptr_array_index(ships, i))->id);
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

HOST(host_ship)
{
	g_autofree gchar *line = NULL;
	LfShip *ship;
	LfSea *sea;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.ship", n_args, 1, 1, error)) == NULL ||
	    (ship = require_ship(sea, "lf.sea.ship", args, 0, error)) == NULL)
		return FALSE;
	line = g_strdup_printf("%s\t%s\t%s\t%.1f\t%u\t%.1f\t%.1f\t%.1f\t%.2f\t%.3f\t%.3f\t%.3f\t%s\t%u",
	                       lf_enum_to_nick(LF_TYPE_SHIP_CLASS, (gint)ship->klass), ship->name,
	                       lf_enum_to_nick(LF_TYPE_SHIP_STATE, (gint)ship->state), ship->hull, ship->crew,
	                       ship->cargo, ship->world_x, ship->world_z, ship->heading, ship->speed, ship->sail,
	                       lf_ship_get_draft(lf_sea_get_table(sea), ship),
	                       ship->harbour != NULL ? ship->harbour : "", ship->berth);
	lf_script_return_string(return_value, line);
	return TRUE;
}

HOST(host_add)
{
	g_autoptr(LfShip) ship = NULL;
	const gchar *name;
	LfSea *sea;
	gint klass;
	guint id;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.add", n_args, 1, 2, error)) == NULL ||
	    !require_nick("lf.sea.add", LF_TYPE_SHIP_CLASS, args, 0, &klass, error))
		return FALSE;
	name = n_args > 1 ? lf_script_require_string("lf.sea.add", args, 1, error) : NULL;
	if (n_args > 1 && name == NULL)
		return FALSE;
	ship = lf_ship_new(lf_sea_get_table(sea), (LfShipClass)klass, name);
	id = lf_sea_own_ship(sea, ship, error);
	if (id == 0)
		return FALSE;
	lf_script_return_int(return_value, id);
	return TRUE;
}

HOST(host_remove)
{
	LfSea *sea;
	guint id;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.remove", n_args, 1, 1, error)) == NULL ||
	    !require_count("lf.sea.remove", args, 0, &id, error) || !lf_sea_remove_ship(sea, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_place)
{
	LfSea *sea;
	guint id;
	gdouble x;
	gdouble z;
	gdouble heading;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.place", n_args, 4, 4, error)) == NULL ||
	    !require_count("lf.sea.place", args, 0, &id, error) ||
	    !lf_script_require_number("lf.sea.place", args, 1, &x, error) ||
	    !lf_script_require_number("lf.sea.place", args, 2, &z, error) ||
	    !lf_script_require_number("lf.sea.place", args, 3, &heading, error) ||
	    !lf_sea_place_ship(sea, id, x, z, heading, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_berth)
{
	const gchar *harbour;
	LfSea *sea;
	guint id;
	guint berth;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.berth", n_args, 3, 3, error)) == NULL ||
	    !require_count("lf.sea.berth", args, 0, &id, error) ||
	    (harbour = lf_script_require_string("lf.sea.berth", args, 1, error)) == NULL ||
	    !require_count("lf.sea.berth", args, 2, &berth, error) ||
	    !lf_sea_berth_ship(sea, id, harbour, berth, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_set_crew)
{
	const LfShipType *type;
	LfShip *ship;
	LfSea *sea;
	guint hands;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.set_crew", n_args, 2, 2, error)) == NULL ||
	    (ship = require_ship(sea, "lf.sea.set_crew", args, 0, error)) == NULL ||
	    !require_count("lf.sea.set_crew", args, 1, &hands, error))
		return FALSE;
	type = lf_ship_table_get_ship_type(lf_sea_get_table(sea), ship->klass);
	ship->crew = MIN(hands, type->crew_max);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_set_cargo)
{
	LfShip *ship;
	LfSea *sea;
	gdouble kg;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.set_cargo", n_args, 2, 2, error)) == NULL ||
	    (ship = require_ship(sea, "lf.sea.set_cargo", args, 0, error)) == NULL ||
	    !lf_script_require_number("lf.sea.set_cargo", args, 1, &kg, error))
		return FALSE;
	if (!isfinite(kg) || kg < 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.sea.set_cargo: kilograms are 0 or more");
		return FALSE;
	}
	ship->cargo = kg;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* --- harbours --- */

HOST(host_harbour)
{
	LfHarbour *harbour;
	LfSea *sea;

	(void)scripting;
	(void)args;
	if ((sea = require_sea(user_data, "lf.sea.harbour", n_args, 0, 0, error)) == NULL)
		return FALSE;
	harbour = NULL;
	if (lf_sea_find_place(sea, 90.0, &harbour, NULL, NULL) && harbour != NULL)
		lf_script_return_string(return_value, harbour->id);
	return TRUE;
}

HOST(host_harbour_at)
{
	LfHarbour *harbour;
	LfSea *sea;
	gdouble x;
	gdouble y;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.harbour_at", n_args, 2, 2, error)) == NULL ||
	    !lf_script_require_number("lf.sea.harbour_at", args, 0, &x, error) ||
	    !lf_script_require_number("lf.sea.harbour_at", args, 1, &y, error))
		return FALSE;
	harbour = lf_sea_get_harbour(sea, (gint)x, (gint)y);
	if (harbour != NULL)
		lf_script_return_string(return_value, harbour->id);
	return TRUE;
}

static LfHarbour *
require_harbour(
	LfSea         *sea,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	const gchar *id;
	LfHarbour *harbour;

	id = lf_script_require_string(name, args, index, error);
	if (id == NULL)
		return NULL;
	harbour = lf_sea_find_harbour(sea, id);
	if (harbour == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no harbour \"%s\"", name, id);
	return harbour;
}

HOST(host_harbour_info)
{
	g_autofree gchar *line = NULL;
	LfHarbour *harbour;
	LfSea *sea;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.harbour_info", n_args, 1, 1, error)) == NULL ||
	    (harbour = require_harbour(sea, "lf.sea.harbour_info", args, 0, error)) == NULL)
		return FALSE;
	line = g_strdup_printf("%s\t%d\t%d\t%u\t%.2f\t%.1f", harbour->name, harbour->map_x, harbour->map_y,
	                       harbour->n_berths, harbour->depth, harbour->heading);
	lf_script_return_string(return_value, line);
	return TRUE;
}

static gboolean
read_place(
	const gchar     *name,
	const GValue    *args,
	guint            n_args,
	LfHarbourPlace  *place,
	guint           *index,
	GError         **error
){
	gint value;

	if (!require_nick(name, LF_TYPE_HARBOUR_PLACE, args, 1, &value, error))
		return FALSE;
	*place = (LfHarbourPlace)value;
	*index = 0;
	if (n_args > 2 && !require_count(name, args, 2, index, error))
		return FALSE;
	return TRUE;
}

HOST(host_place_of)
{
	g_autofree gchar *line = NULL;
	LfHarbourPlace place;
	LfHarbour *harbour;
	LfSea *sea;
	guint index;
	gdouble x;
	gdouble z;
	gdouble yaw;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.place_of", n_args, 2, 3, error)) == NULL ||
	    (harbour = require_harbour(sea, "lf.sea.place_of", args, 0, error)) == NULL ||
	    !read_place("lf.sea.place_of", args, n_args, &place, &index, error))
		return FALSE;
	if (!lf_harbour_get_place(harbour, place, index, &x, &z, &yaw)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.sea.place_of: no berth %u", index);
		return FALSE;
	}
	line = g_strdup_printf("%.1f,%.1f,%.1f", x, z, yaw);
	lf_script_return_string(return_value, line);
	return TRUE;
}

HOST(host_go_to)
{
	LfHarbourPlace place;
	LfHarbour *harbour;
	LfSession *session;
	LfSea *sea;
	guint index;
	gdouble x;
	gdouble z;
	gfloat feet[3];
	gfloat sea_y;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.go_to", n_args, 2, 3, error)) == NULL ||
	    (harbour = require_harbour(sea, "lf.sea.go_to", args, 0, error)) == NULL ||
	    !read_place("lf.sea.go_to", args, n_args, &place, &index, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.sea.go_to", error);
	if (!lf_harbour_get_place(harbour, place, index, &x, &z, NULL) ||
	    !lf_sea_world_to_engine(sea, x, z, 0.0f, feet) || !lf_sea_get_sea_level(sea, &sea_y)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.sea.go_to: the harbour is not in the world here");
		return FALSE;
	}
	feet[1] = place == LF_HARBOUR_PLACE_BERTH ? sea_y - 1.2f : lf_sea_ground_engine_y(sea, x, z) + 0.05f;
	if (place == LF_HARBOUR_PLACE_QUAY)
		feet[1] = MAX(feet[1], sea_y + 1.6f);
	lf_session_teleport_player(session, feet);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* --- the helm --- */

HOST(host_board)
{
	LfSea *sea;
	guint id;

	(void)scripting;
	id = 0;
	if ((sea = require_sea(user_data, "lf.sea.board", n_args, 0, 1, error)) == NULL ||
	    (n_args > 0 && !require_count("lf.sea.board", args, 0, &id, error)) || !lf_sea_board(sea, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_leave)
{
	LfSea *sea;

	(void)scripting;
	(void)args;
	if ((sea = require_sea(user_data, "lf.sea.leave", n_args, 0, 0, error)) == NULL ||
	    !lf_sea_leave_helm(sea, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_helm)
{
	LfSea *sea;

	(void)scripting;
	(void)args;
	if ((sea = require_sea(user_data, "lf.sea.helm", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_sea_get_helm_ship(sea));
	return TRUE;
}

HOST(host_anchor)
{
	LfSea *sea;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.anchor", n_args, 0, 1, error)) == NULL)
		return FALSE;
	if (n_args > 0 && !lf_sea_set_anchor(sea, lf_script_value_is_truthy(&args[0]))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.sea.anchor: not at a helm");
		return FALSE;
	}
	lf_script_return_boolean(return_value, lf_sea_get_anchor(sea));
	return TRUE;
}

HOST(host_sail)
{
	LfShip *ship;
	LfSea *sea;
	gdouble value;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.sail", n_args, 0, 1, error)) == NULL)
		return FALSE;
	if (n_args > 0 && (!lf_script_require_number("lf.sea.sail", args, 0, &value, error) ||
	                   !lf_sea_set_sail(sea, value))) {
		if (error != NULL && *error == NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.sea.sail: not at the helm of a ship with sails");
		return FALSE;
	}
	ship = lf_sea_find_ship(sea, lf_sea_get_helm_ship(sea));
	lf_script_return_double(return_value, ship != NULL ? ship->sail : 0.0);
	return TRUE;
}

/* --- wind and water --- */

HOST(host_wind)
{
	g_autofree gchar *line = NULL;
	LfSea *sea;
	LfWind wind;

	(void)scripting;
	(void)args;
	if ((sea = require_sea(user_data, "lf.sea.wind", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_sea_get_wind(sea, &wind);
	line = g_strdup_printf("%.2f,%.3f", wind.towards, wind.speed);
	lf_script_return_string(return_value, line);
	return TRUE;
}

HOST(host_set_wind)
{
	LfSea *sea;
	LfWind wind;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.set_wind", n_args, 2, 2, error)) == NULL ||
	    !lf_script_require_number("lf.sea.set_wind", args, 0, &wind.towards, error) ||
	    !lf_script_require_number("lf.sea.set_wind", args, 1, &wind.speed, error))
		return FALSE;
	lf_sea_set_wind_override(sea, &wind);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_clear_wind)
{
	LfSea *sea;

	(void)scripting;
	(void)args;
	if ((sea = require_sea(user_data, "lf.sea.clear_wind", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_sea_set_wind_override(sea, NULL);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_depth)
{
	LfSea *sea;
	gdouble x;
	gdouble z;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.depth", n_args, 0, 2, error)) == NULL ||
	    !point_or_player(sea, "lf.sea.depth", args, n_args, 0, &x, &z, error))
		return FALSE;
	lf_script_return_double(return_value, isfinite(x) ? lf_sea_get_depth(sea, x, z) : 0.0);
	return TRUE;
}

HOST(host_region)
{
	LfSea *sea;
	gdouble x;
	gdouble z;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.region", n_args, 0, 2, error)) == NULL ||
	    !point_or_player(sea, "lf.sea.region", args, n_args, 0, &x, &z, error))
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_SEA_REGION,
	                        isfinite(x) ? (gint)lf_seabed_region_for_depth(lf_sea_get_depth(sea, x, z)) :
	                                      (gint)LF_SEA_REGION_LAND));
	return TRUE;
}

HOST(host_deep)
{
	LfSea *sea;
	gdouble x;
	gdouble z;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.deep", n_args, 0, 2, error)) == NULL ||
	    !point_or_player(sea, "lf.sea.deep", args, n_args, 0, &x, &z, error))
		return FALSE;
	lf_script_return_boolean(return_value, isfinite(x) &&
	                         lf_seabed_region_for_depth(lf_sea_get_depth(sea, x, z)) >= LF_SEA_REGION_DEEP);
	return TRUE;
}

HOST(host_coast)
{
	LfSea *sea;
	gdouble x;
	gdouble y;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.coast", n_args, 2, 2, error)) == NULL ||
	    !lf_script_require_number("lf.sea.coast", args, 0, &x, error) ||
	    !lf_script_require_number("lf.sea.coast", args, 1, &y, error))
		return FALSE;
	if (lf_sea_get_seabed(sea) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.sea.coast: no seabed (WOODS.WLD)");
		return FALSE;
	}
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_COAST_KIND,
	                        (gint)lf_seabed_classify_pixel(lf_sea_get_seabed(sea), (gint)x, (gint)y)));
	return TRUE;
}

HOST(host_shore)
{
	g_autoptr(GArray) points = NULL;
	LfSea *sea;
	gdouble x;
	gdouble y;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.shore", n_args, 2, 2, error)) == NULL ||
	    !lf_script_require_number("lf.sea.shore", args, 0, &x, error) ||
	    !lf_script_require_number("lf.sea.shore", args, 1, &y, error))
		return FALSE;
	if (lf_sea_get_seabed(sea) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.sea.shore: no seabed (WOODS.WLD)");
		return FALSE;
	}
	points = lf_seabed_find_shore(lf_sea_get_seabed(sea), (gint)x, (gint)y, 4);
	lf_script_return_int(return_value, points->len);
	return TRUE;
}

HOST(host_sea_level)
{
	LfSea *sea;
	gfloat y;

	(void)scripting;
	(void)args;
	if ((sea = require_sea(user_data, "lf.sea.sea_level", n_args, 0, 0, error)) == NULL)
		return FALSE;
	if (lf_sea_get_sea_level(sea, &y))
		lf_script_return_double(return_value, y);
	return TRUE;
}

HOST(host_world)
{
	g_autofree gchar *line = NULL;
	LfSea *sea;
	gdouble x;
	gdouble z;

	(void)scripting;
	(void)args;
	if ((sea = require_sea(user_data, "lf.sea.world", n_args, 0, 0, error)) == NULL)
		return FALSE;
	if (lf_sea_get_player_world(sea, &x, &z)) {
		line = g_strdup_printf("%.1f,%.1f", x, z);
		lf_script_return_string(return_value, line);
	}
	return TRUE;
}

/* --- the trades --- */

HOST(host_offers)
{
	g_autoptr(GPtrArray) offers = NULL;
	g_autoptr(GString) out = NULL;
	const gchar *harbour;
	LfSea *sea;
	gint service;
	guint i;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.offers", n_args, 1, 2, error)) == NULL ||
	    !require_nick("lf.sea.offers", LF_TYPE_SEA_SERVICE, args, 0, &service, error))
		return FALSE;
	harbour = n_args > 1 ? lf_script_require_string("lf.sea.offers", args, 1, error) : NULL;
	if (n_args > 1 && harbour == NULL)
		return FALSE;
	offers = lf_sea_get_offers(sea, harbour, (LfSeaService)service);
	out = g_string_new(NULL);
	for (i = 0; i < offers->len; i++) {
		LfSeaOffer *offer;

		offer = (LfSeaOffer *)g_ptr_array_index(offers, i);
		g_string_append_printf(out, "%s%s\t%d\t%s\t%s", i > 0 ? "\n" : "",
		                       lf_enum_to_nick(LF_TYPE_SEA_OFFER_ACTION, (gint)offer->action), offer->price,
		                       offer->available ? "true" : "false", offer->label);
	}
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

HOST(host_take)
{
	const gchar *harbour;
	LfSea *sea;
	gint service;
	guint index;

	(void)scripting;
	if ((sea = require_sea(user_data, "lf.sea.take", n_args, 2, 3, error)) == NULL ||
	    !require_nick("lf.sea.take", LF_TYPE_SEA_SERVICE, args, 0, &service, error) ||
	    !require_count("lf.sea.take", args, 1, &index, error))
		return FALSE;
	harbour = n_args > 2 ? lf_script_require_string("lf.sea.take", args, 2, error) : NULL;
	if ((n_args > 2 && harbour == NULL) || !lf_sea_take_offer(sea, harbour, (LfSeaService)service, index, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* --- lighthouses and the HUD --- */

HOST(host_lit)
{
	LfSea *sea;

	(void)scripting;
	(void)args;
	if ((sea = require_sea(user_data, "lf.sea.lit", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_sea_lighthouses_lit(sea));
	return TRUE;
}

HOST(host_lighthouse)
{
	g_autofree gchar *line = NULL;
	LfSea *sea;
	gdouble x;
	gdouble z;
	gdouble bearing;
	gdouble distance;

	(void)scripting;
	(void)args;
	if ((sea = require_sea(user_data, "lf.sea.lighthouse", n_args, 0, 0, error)) == NULL)
		return FALSE;
	if (lf_sea_get_player_world(sea, &x, &z) &&
	    lf_sea_get_nearest_lighthouse(sea, x, z, &bearing, &distance) != NULL) {
		line = g_strdup_printf("%.1f,%.1f", bearing, distance);
		lf_script_return_string(return_value, line);
	}
	return TRUE;
}

HOST(host_describe)
{
	g_autofree gchar *line = NULL;
	LfSea *sea;

	(void)scripting;
	(void)args;
	if ((sea = require_sea(user_data, "lf.sea.describe", n_args, 0, 0, error)) == NULL)
		return FALSE;
	line = lf_sea_describe_helm(sea);
	if (line != NULL)
		lf_script_return_string(return_value, line);
	return TRUE;
}

/* --- the window --- */

HOST(host_open)
{
	LfUiManager *ui;
	gint service;

	(void)scripting;
	if (!lf_script_check_arity("lf.sea.open", n_args, 1, 1, error) ||
	    !require_nick("lf.sea.open", LF_TYPE_SEA_SERVICE, args, 0, &service, error) ||
	    (ui = require_ui(user_data, "lf.sea.open", error)) == NULL ||
	    !lf_ui_harbour_window_open(ui, NULL, (LfSeaService)service, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_window_take)
{
	LfUiManager *ui;
	guint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.sea.window_take", n_args, 1, 1, error) ||
	    !require_count("lf.sea.window_take", args, 0, &index, error) ||
	    (ui = require_ui(user_data, "lf.sea.window_take", error)) == NULL ||
	    !lf_ui_harbour_window_take(ui, index, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_window_lines)
{
	g_auto(GStrv) lines = NULL;
	g_autofree gchar *text = NULL;
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.sea.window_lines", n_args, 0, 0, error) ||
	    (ui = require_ui(user_data, "lf.sea.window_lines", error)) == NULL)
		return FALSE;
	lines = lf_ui_harbour_window_get_lines(ui);
	if (lines != NULL) {
		text = g_strjoinv("\n", lines);
		lf_script_return_string(return_value, text);
	}
	return TRUE;
}

const LfHostFunction lf_script_api_sea_functions[] = {
	{ "lf_sea_enabled", host_enabled },
	{ "lf_sea_types", host_types },
	{ "lf_sea_type", host_type },
	{ "lf_sea_list", host_list },
	{ "lf_sea_ship", host_ship },
	{ "lf_sea_add", host_add },
	{ "lf_sea_remove", host_remove },
	{ "lf_sea_place", host_place },
	{ "lf_sea_berth", host_berth },
	{ "lf_sea_set_crew", host_set_crew },
	{ "lf_sea_set_cargo", host_set_cargo },
	{ "lf_sea_harbour", host_harbour },
	{ "lf_sea_harbour_at", host_harbour_at },
	{ "lf_sea_harbour_info", host_harbour_info },
	{ "lf_sea_place_of", host_place_of },
	{ "lf_sea_go_to", host_go_to },
	{ "lf_sea_board", host_board },
	{ "lf_sea_leave", host_leave },
	{ "lf_sea_helm", host_helm },
	{ "lf_sea_anchor", host_anchor },
	{ "lf_sea_sail", host_sail },
	{ "lf_sea_wind", host_wind },
	{ "lf_sea_set_wind", host_set_wind },
	{ "lf_sea_clear_wind", host_clear_wind },
	{ "lf_sea_depth", host_depth },
	{ "lf_sea_region", host_region },
	{ "lf_sea_deep", host_deep },
	{ "lf_sea_coast", host_coast },
	{ "lf_sea_shore", host_shore },
	{ "lf_sea_sea_level", host_sea_level },
	{ "lf_sea_world", host_world },
	{ "lf_sea_offers", host_offers },
	{ "lf_sea_take", host_take },
	{ "lf_sea_lit", host_lit },
	{ "lf_sea_lighthouse", host_lighthouse },
	{ "lf_sea_describe", host_describe },
	{ "lf_sea_open", host_open },
	{ "lf_sea_window_take", host_window_take },
	{ "lf_sea_window_lines", host_window_lines },
	{ NULL, NULL }
};

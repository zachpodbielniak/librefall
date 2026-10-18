/*
 * lf-script-api-naval.c - lf.naval.*: naval combat and boarding, the
 * crews, the sea lanes and the ambushes
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M15 unit U15.2)
 * (docs/sea/naval.org).  Factions, states, sides, shots and prizes are
 * the enums' nicks; positions are Daggerfall world coordinates (X east,
 * Z north, 40 units a metre).  Naval ids name the AI ships; fleet ids
 * (lf.sea.list()) the player's.
 *
 *   enabled() -> bool                       sea.enabled and sea.combat
 *   ships() -> string                       naval ids: "1,2"
 *   ship(id) -> string                      "faction\tstate\ttype\tname\thull\tcrew\t
 *                                           morale\trigging\tx\tz\theading\tspeed\t
 *                                           sail\tcargo-value\tlane" (unknown ids raise)
 *   spawn(faction, type, x, z, heading) -> int   refusals raise
 *   remove(id) -> bool
 *   fire(side [, shot [, id]]) -> int       shots thrown (id 0 / none: the helm's)
 *   reload(side [, id]) -> number           seconds to ready
 *   shots() -> int                          shots in flight
 *   step(seconds) -> bool                   steps the fights (tests; the session does it)
 *   can_grapple(id) -> bool
 *   grapple([id]) -> bool                   refusals raise
 *   boarding() -> int                       the ship boarded, 0 none
 *   fighters() -> int                       foes left on her deck
 *   prize() -> int                          a won ship waiting, 0 none
 *   claim(prize) -> int                     "ship": her fleet id; "cargo": 0
 *   prizes() -> string                      fleet ids taken: "3,4"
 *   crew(fleet_id) -> string                "name\tmorale\twage\tdays\tunpaid" lines
 *   morale(fleet_id [, change]) -> number   the mean (after the change)
 *   pay() -> int                            a day's wages paid now
 *   lanes() -> string                       "id\tfrom\tto\tmetres\tmerchants" lines
 *   add_lane(from, fx, fy, to, tx, ty) -> string   the lane's id
 *   survey([map_x, map_y]) -> int           lanes known (the player's pixel by default)
 *   ambush() -> int                         ships placed; refusals raise
 *   crossing(fx, fy, tx, ty) -> bool        an ambushed crossing; refusals raise
 *   passage() -> int                        the passage ship's fleet id, 0 none
 *   infamous() -> bool
 *   describe() -> string                    the HUD's combat line, or nil
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <math.h>
#include <string.h>

#define HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

/* the session's naval state (after an arity check), or an error */
static LfNaval *
require_naval(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfNaval *naval;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	naval = lf_naval_get_for_session(session);
	if (naval == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no sea", name);
	return naval;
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
	if (!isfinite(value) || value < 0.0 || value > 1.0e9) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: argument %u is out of range", name, index + 1u);
		return FALSE;
	}
	*out = (guint)value;
	return TRUE;
}

static gboolean
require_pixel(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	gint          *out,
	GError       **error
){
	gdouble value;

	if (!lf_script_require_number(name, args, index, &value, error))
		return FALSE;
	if (!isfinite(value) || value < 0.0 || value > 999.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: argument %u is not a map pixel", name, index + 1u);
		return FALSE;
	}
	*out = (gint)value;
	return TRUE;
}

static gchar *
join_ids(GPtrArray *ids)
{
	GString *out;
	guint i;

	out = g_string_new(NULL);
	for (i = 0; i < ids->len; i++)
		g_string_append_printf(out, i == 0 ? "%u" : ",%u", GPOINTER_TO_UINT(g_ptr_array_index(ids, i)));
	return g_string_free(out, FALSE);
}

HOST(host_enabled)
{
	LfNaval *naval;

	(void)scripting;
	(void)args;
	if ((naval = require_naval(user_data, "lf.naval.enabled", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_naval_is_enabled(naval));
	return TRUE;
}

HOST(host_ships)
{
	g_autoptr(GPtrArray) ships = NULL;
	g_autoptr(GPtrArray) ids = NULL;
	g_autofree gchar *text = NULL;
	LfNaval *naval;
	guint i;

	(void)scripting;
	(void)args;
	if ((naval = require_naval(user_data, "lf.naval.ships", n_args, 0, 0, error)) == NULL)
		return FALSE;
	ships = lf_naval_get_ships(naval);
	ids = g_ptr_array_new();
	for (i = 0; i < ships->len; i++)
		g_ptr_array_add(ids, GUINT_TO_POINTER(((LfNavalShip *)g_ptr_array_index(ships, i))->id));
	text = join_ids(ids);
	lf_script_return_string(return_value, text);
	return TRUE;
}

HOST(host_ship)
{
	g_autofree gchar *line = NULL;
	LfNavalShip *ns;
	LfNaval *naval;
	guint id;

	(void)scripting;
	if ((naval = require_naval(user_data, "lf.naval.ship", n_args, 1, 1, error)) == NULL ||
	    !require_count("lf.naval.ship", args, 0, &id, error))
		return FALSE;
	ns = lf_naval_find_ship(naval, id);
	if (ns == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.naval.ship: no ship %u", id);
		return FALSE;
	}
	line = g_strdup_printf("%s\t%s\t%s\t%s\t%.1f\t%u\t%.1f\t%.2f\t%.1f\t%.1f\t%.2f\t%.3f\t%.3f\t%d\t%s",
	                       lf_enum_to_nick(LF_TYPE_NAVAL_FACTION, (gint)ns->faction),
	                       lf_enum_to_nick(LF_TYPE_NAVAL_STATE, (gint)ns->state),
	                       lf_enum_to_nick(LF_TYPE_SHIP_CLASS, (gint)ns->ship->klass), ns->ship->name, ns->ship->hull,
	                       ns->ship->crew, ns->morale, ns->rigging, ns->ship->world_x, ns->ship->world_z,
	                       ns->ship->heading, ns->ship->speed, ns->ship->sail, ns->cargo_value,
	                       ns->lane != NULL ? ns->lane : "");
	lf_script_return_string(return_value, line);
	return TRUE;
}

HOST(host_spawn)
{
	LfNaval *naval;
	gdouble x;
	gdouble z;
	gdouble heading;
	gint faction;
	gint klass;
	guint id;

	(void)scripting;
	if ((naval = require_naval(user_data, "lf.naval.spawn", n_args, 5, 5, error)) == NULL ||
	    !require_nick("lf.naval.spawn", LF_TYPE_NAVAL_FACTION, args, 0, &faction, error) ||
	    !require_nick("lf.naval.spawn", LF_TYPE_SHIP_CLASS, args, 1, &klass, error) ||
	    !lf_script_require_number("lf.naval.spawn", args, 2, &x, error) ||
	    !lf_script_require_number("lf.naval.spawn", args, 3, &z, error) ||
	    !lf_script_require_number("lf.naval.spawn", args, 4, &heading, error))
		return FALSE;
	id = lf_naval_spawn_ship(naval, (LfNavalFaction)faction, (LfShipClass)klass, x, z, heading, error);
	if (id == 0)
		return FALSE;
	lf_script_return_int(return_value, id);
	return TRUE;
}

HOST(host_remove)
{
	LfNaval *naval;
	guint id;

	(void)scripting;
	if ((naval = require_naval(user_data, "lf.naval.remove", n_args, 1, 1, error)) == NULL ||
	    !require_count("lf.naval.remove", args, 0, &id, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_naval_remove_ship(naval, id));
	return TRUE;
}

HOST(host_fire)
{
	LfNaval *naval;
	gint side;
	gint shot;
	guint id;
	guint fired;

	(void)scripting;
	shot = LF_NAVAL_SHOT_BOLT;
	id = 0;
	if ((naval = require_naval(user_data, "lf.naval.fire", n_args, 1, 3, error)) == NULL ||
	    !require_nick("lf.naval.fire", LF_TYPE_NAVAL_SIDE, args, 0, &side, error) ||
	    (n_args > 1 && !require_nick("lf.naval.fire", LF_TYPE_NAVAL_SHOT, args, 1, &shot, error)) ||
	    (n_args > 2 && !require_count("lf.naval.fire", args, 2, &id, error)))
		return FALSE;
	fired = lf_naval_fire(naval, id, (LfNavalSide)side, (LfNavalShot)shot, error);
	if (fired == 0)
		return FALSE;
	lf_script_return_int(return_value, fired);
	return TRUE;
}

HOST(host_reload)
{
	LfNaval *naval;
	gint side;
	guint id;

	(void)scripting;
	id = 0;
	if ((naval = require_naval(user_data, "lf.naval.reload", n_args, 1, 2, error)) == NULL ||
	    !require_nick("lf.naval.reload", LF_TYPE_NAVAL_SIDE, args, 0, &side, error) ||
	    (n_args > 1 && !require_count("lf.naval.reload", args, 1, &id, error)))
		return FALSE;
	lf_script_return_double(return_value, lf_naval_get_reload(naval, id, (LfNavalSide)side));
	return TRUE;
}

HOST(host_shots)
{
	LfNaval *naval;
	guint count;

	(void)scripting;
	(void)args;
	if ((naval = require_naval(user_data, "lf.naval.shots", n_args, 0, 0, error)) == NULL)
		return FALSE;
	(void)lf_naval_get_projectiles(naval, &count);
	lf_script_return_int(return_value, count);
	return TRUE;
}

HOST(host_step)
{
	LfNaval *naval;
	gdouble seconds;
	gdouble done;

	(void)scripting;
	if ((naval = require_naval(user_data, "lf.naval.step", n_args, 1, 1, error)) == NULL ||
	    !lf_script_require_number("lf.naval.step", args, 0, &seconds, error))
		return FALSE;
	if (!isfinite(seconds) || seconds < 0.0 || seconds > 600.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.naval.step: 0 .. 600 seconds");
		return FALSE;
	}
	for (done = 0.0; done < seconds; done += 1.0 / 60.0)
		lf_naval_step(naval, 1.0 / 60.0);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_can_grapple)
{
	LfNaval *naval;
	guint id;

	(void)scripting;
	if ((naval = require_naval(user_data, "lf.naval.can_grapple", n_args, 1, 1, error)) == NULL ||
	    !require_count("lf.naval.can_grapple", args, 0, &id, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_naval_can_grapple(naval, id));
	return TRUE;
}

HOST(host_grapple)
{
	LfNaval *naval;
	guint id;

	(void)scripting;
	id = 0;
	if ((naval = require_naval(user_data, "lf.naval.grapple", n_args, 0, 1, error)) == NULL ||
	    (n_args > 0 && !require_count("lf.naval.grapple", args, 0, &id, error)) ||
	    !lf_naval_grapple(naval, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_boarding)
{
	LfNaval *naval;

	(void)scripting;
	(void)args;
	if ((naval = require_naval(user_data, "lf.naval.boarding", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_naval_get_boarding(naval));
	return TRUE;
}

HOST(host_fighters)
{
	LfNaval *naval;

	(void)scripting;
	(void)args;
	if ((naval = require_naval(user_data, "lf.naval.fighters", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_naval_get_fighters_left(naval));
	return TRUE;
}

HOST(host_prize)
{
	LfNaval *naval;

	(void)scripting;
	(void)args;
	if ((naval = require_naval(user_data, "lf.naval.prize", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_naval_get_prize(naval));
	return TRUE;
}

HOST(host_claim)
{
	g_autoptr(GError) local = NULL;
	LfNaval *naval;
	gint prize;
	guint id;

	(void)scripting;
	if ((naval = require_naval(user_data, "lf.naval.claim", n_args, 1, 1, error)) == NULL ||
	    !require_nick("lf.naval.claim", LF_TYPE_NAVAL_PRIZE, args, 0, &prize, error))
		return FALSE;
	id = lf_naval_claim_prize(naval, (LfNavalPrize)prize, &local);
	if (local != NULL) {
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	lf_script_return_int(return_value, id);
	return TRUE;
}

HOST(host_prizes)
{
	g_autoptr(GArray) prizes = NULL;
	g_autoptr(GPtrArray) ids = NULL;
	g_autofree gchar *text = NULL;
	LfNaval *naval;
	guint i;

	(void)scripting;
	(void)args;
	if ((naval = require_naval(user_data, "lf.naval.prizes", n_args, 0, 0, error)) == NULL)
		return FALSE;
	prizes = lf_naval_get_prizes(naval);
	ids = g_ptr_array_new();
	for (i = 0; i < prizes->len; i++)
		g_ptr_array_add(ids, GUINT_TO_POINTER(g_array_index(prizes, guint, i)));
	text = join_ids(ids);
	lf_script_return_string(return_value, text);
	return TRUE;
}

HOST(host_crew)
{
	GString *out;
	GPtrArray *roster;
	LfNaval *naval;
	guint id;
	guint i;

	(void)scripting;
	if ((naval = require_naval(user_data, "lf.naval.crew", n_args, 1, 1, error)) == NULL ||
	    !require_count("lf.naval.crew", args, 0, &id, error))
		return FALSE;
	roster = lf_naval_get_crew(naval, id);
	if (roster == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.naval.crew: you own no ship %u", id);
		return FALSE;
	}
	out = g_string_new(NULL);
	for (i = 0; i < roster->len; i++) {
		LfCrewMember *hand;

		hand = (LfCrewMember *)g_ptr_array_index(roster, i);
		g_string_append_printf(out, "%s%s\t%.1f\t%d\t%u\t%u", i == 0 ? "" : "\n", hand->name, hand->morale,
		                       hand->wage, hand->days, hand->unpaid);
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

HOST(host_morale)
{
	LfNaval *naval;
	gdouble change;
	guint id;

	(void)scripting;
	if ((naval = require_naval(user_data, "lf.naval.morale", n_args, 1, 2, error)) == NULL ||
	    !require_count("lf.naval.morale", args, 0, &id, error) ||
	    (n_args > 1 && !lf_script_require_number("lf.naval.morale", args, 1, &change, error)))
		return FALSE;
	if (n_args > 1)
		lf_naval_change_morale(naval, id, change);
	lf_script_return_double(return_value, lf_naval_get_morale(naval, id));
	return TRUE;
}

HOST(host_pay)
{
	LfNaval *naval;

	(void)scripting;
	(void)args;
	if ((naval = require_naval(user_data, "lf.naval.pay", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_naval_pay_wages(naval));
	return TRUE;
}

HOST(host_lanes)
{
	g_autoptr(GPtrArray) lanes = NULL;
	GString *out;
	LfNaval *naval;
	guint i;

	(void)scripting;
	(void)args;
	if ((naval = require_naval(user_data, "lf.naval.lanes", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lanes = lf_naval_get_lanes(naval);
	out = g_string_new(NULL);
	for (i = 0; i < lanes->len; i++) {
		LfSeaLane *lane;

		lane = (LfSeaLane *)g_ptr_array_index(lanes, i);
		g_string_append_printf(out, "%s%s\t%s\t%s\t%.0f\t%u", i == 0 ? "" : "\n", lane->id, lane->from_name,
		                       lane->to_name, lf_sea_lane_get_length(lane), lane->merchants);
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

HOST(host_add_lane)
{
	g_autoptr(LfSeaLane) lane = NULL;
	const gchar *from;
	const gchar *to;
	LfNaval *naval;
	gint fx;
	gint fy;
	gint tx;
	gint ty;

	(void)scripting;
	if ((naval = require_naval(user_data, "lf.naval.add_lane", n_args, 6, 6, error)) == NULL ||
	    (from = lf_script_require_string("lf.naval.add_lane", args, 0, error)) == NULL ||
	    !require_pixel("lf.naval.add_lane", args, 1, &fx, error) ||
	    !require_pixel("lf.naval.add_lane", args, 2, &fy, error) ||
	    (to = lf_script_require_string("lf.naval.add_lane", args, 3, error)) == NULL ||
	    !require_pixel("lf.naval.add_lane", args, 4, &tx, error) ||
	    !require_pixel("lf.naval.add_lane", args, 5, &ty, error))
		return FALSE;
	if (fx == tx && fy == ty) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.naval.add_lane: a lane needs two ends");
		return FALSE;
	}
	lane = lf_sea_lane_new(from, fx, fy, to, tx, ty);
	lf_naval_add_lane(naval, lane);
	lf_script_return_string(return_value, lane->id);
	return TRUE;
}

HOST(host_survey)
{
	LfSession *session;
	LfNaval *naval;
	gint x;
	gint y;

	(void)scripting;
	if ((naval = require_naval(user_data, "lf.naval.survey", n_args, 0, 2, error)) == NULL)
		return FALSE;
	if (n_args == 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.naval.survey: give both map_x and map_y");
		return FALSE;
	}
	if (n_args == 2) {
		if (!require_pixel("lf.naval.survey", args, 0, &x, error) ||
		    !require_pixel("lf.naval.survey", args, 1, &y, error))
			return FALSE;
	} else {
		session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.naval.survey", error);
		if (session == NULL)
			return FALSE;
		if (!lf_travel_get_player_pixel(session, &x, &y)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.naval.survey: the player is nowhere");
			return FALSE;
		}
	}
	lf_script_return_int(return_value, lf_naval_survey_lanes(naval, x, y));
	return TRUE;
}

HOST(host_ambush)
{
	LfNaval *naval;
	guint placed;

	(void)scripting;
	(void)args;
	if ((naval = require_naval(user_data, "lf.naval.ambush", n_args, 0, 0, error)) == NULL)
		return FALSE;
	placed = lf_naval_ambush(naval, error);
	if (placed == 0)
		return FALSE;
	lf_script_return_int(return_value, placed);
	return TRUE;
}

HOST(host_crossing)
{
	LfNaval *naval;
	gint fx;
	gint fy;
	gint tx;
	gint ty;

	(void)scripting;
	if ((naval = require_naval(user_data, "lf.naval.crossing", n_args, 4, 4, error)) == NULL ||
	    !require_pixel("lf.naval.crossing", args, 0, &fx, error) ||
	    !require_pixel("lf.naval.crossing", args, 1, &fy, error) ||
	    !require_pixel("lf.naval.crossing", args, 2, &tx, error) ||
	    !require_pixel("lf.naval.crossing", args, 3, &ty, error) ||
	    !lf_naval_interrupt_crossing(naval, fx, fy, tx, ty, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_passage)
{
	LfNaval *naval;

	(void)scripting;
	(void)args;
	if ((naval = require_naval(user_data, "lf.naval.passage", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_naval_get_passage(naval, NULL, NULL));
	return TRUE;
}

HOST(host_infamous)
{
	LfNaval *naval;

	(void)scripting;
	(void)args;
	if ((naval = require_naval(user_data, "lf.naval.infamous", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_naval_is_infamous(naval));
	return TRUE;
}

HOST(host_describe)
{
	g_autofree gchar *line = NULL;
	LfNaval *naval;

	(void)scripting;
	(void)args;
	if ((naval = require_naval(user_data, "lf.naval.describe", n_args, 0, 0, error)) == NULL)
		return FALSE;
	line = lf_naval_describe(naval);
	if (line != NULL)
		lf_script_return_string(return_value, line);
	return TRUE;
}

const LfHostFunction lf_script_api_naval_functions[] = {
	{ "lf_naval_enabled", host_enabled },
	{ "lf_naval_ships", host_ships },
	{ "lf_naval_ship", host_ship },
	{ "lf_naval_spawn", host_spawn },
	{ "lf_naval_remove", host_remove },
	{ "lf_naval_fire", host_fire },
	{ "lf_naval_reload", host_reload },
	{ "lf_naval_shots", host_shots },
	{ "lf_naval_step", host_step },
	{ "lf_naval_can_grapple", host_can_grapple },
	{ "lf_naval_grapple", host_grapple },
	{ "lf_naval_boarding", host_boarding },
	{ "lf_naval_fighters", host_fighters },
	{ "lf_naval_prize", host_prize },
	{ "lf_naval_claim", host_claim },
	{ "lf_naval_prizes", host_prizes },
	{ "lf_naval_crew", host_crew },
	{ "lf_naval_morale", host_morale },
	{ "lf_naval_pay", host_pay },
	{ "lf_naval_lanes", host_lanes },
	{ "lf_naval_add_lane", host_add_lane },
	{ "lf_naval_survey", host_survey },
	{ "lf_naval_ambush", host_ambush },
	{ "lf_naval_crossing", host_crossing },
	{ "lf_naval_passage", host_passage },
	{ "lf_naval_infamous", host_infamous },
	{ "lf_naval_describe", host_describe },
	{ NULL, NULL }
};

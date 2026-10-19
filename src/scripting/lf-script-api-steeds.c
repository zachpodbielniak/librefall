/*
 * lf-script-api-steeds.c - lf.steeds.*: owned horses and wagons, care,
 * following, the yards, the caravan, the holdings window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M10 unit U10.3)
 * (docs/steeds/00_index.org).  The model functions need a session; the
 * window functions (open_yard, yard_take, open_holdings, holdings_lines)
 * the windowed game (LF_ERROR_UNSUPPORTED headless).  Kinds, coats,
 * sizes, states, modes and yards are the enums' nicks.
 *
 *   enabled() -> bool                     steeds.enabled
 *   list() -> string                      ids, oldest first: "1,2"
 *   count([kind]) -> int
 *   steed(id) -> string                   "kind\tname\tcoat-or-size\tstate\t
 *                                         stamina\thunger\tbond\tcondition\t
 *                                         place" (an unknown id raises)
 *   add_horse([name [, coat]]) -> int     owned beside the player
 *   add_wagon([size]) -> int
 *   remove(id) -> bool                    refusals raise
 *   active(kind) -> int                   0 for none
 *   set_active(id) -> bool                refusals raise
 *   rename(id, name) -> bool
 *   set_care(id, stamina, hunger, bond) -> bool
 *   set_condition(id, condition) -> bool
 *   simulate(hours [, km]) -> bool        care and wear
 *   factor(mode) -> number                the steeds' factor on "horse"/"cart"
 *   speed(mode) -> number                 lf_transport_get_ride_speed()
 *   park(id), follow(id) -> bool          refusals raise
 *   call() -> int                         how many came
 *   position(id) -> string                "x,y,z" here, or nil
 *   near(id [, reach]) -> bool
 *   place_beside(id) -> bool
 *   feed(id) -> bool                      the first fodder carried
 *   yard() -> string                      the yard at hand, or nil
 *   offers(yard) -> string                "action\tprice\tavailable\tlabel"
 *                                         lines joined by "\n"
 *   take(yard, index) -> bool             refusals raise
 *   enter_caravan() -> bool               refusals raise
 *   in_caravan() -> bool
 *   cargo(id) -> int                      stacks the wagon carries
 *   cargo_weight(id) -> number            kilograms
 *   capacity() -> number                  the transport's wagon limit
 *   open_yard(yard) -> bool               windowed
 *   yard_take(index) -> bool              windowed: as a click and Take
 *   open_holdings([cargo]) -> bool        windowed
 *   holdings_lines() -> string            the open tab's rows, "\n" joined
 *   ride(mode) -> bool                    lf_transport_set_mode(); refusals raise (G8)
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* the session's steeds (after an arity check), or an error */
static LfSteeds *
require_steeds(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfSteeds *steeds;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	steeds = lf_steeds_get_for_session(session);
	if (steeds == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no steeds", name);
	return steeds;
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
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: an id is 0 or more", name);
		return FALSE;
	}
	*out = (guint)value;
	return TRUE;
}

/* a required enum nick */
static gboolean
require_nick(
	const gchar   *name,
	GType          type,
	const GValue  *args,
	guint          index,
	gint          *out,
	GError       **error
){
	const gchar *nick;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(type, nick, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown name \"%s\"", name, nick);
		return FALSE;
	}
	return TRUE;
}

#define HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

/* lf.steeds.enabled() -> bool */
HOST(host_enabled)
{
	LfSteeds *steeds;

	(void)scripting;
	(void)args;
	steeds = require_steeds(user_data, "lf.steeds.enabled", n_args, 0, 0, error);
	if (steeds == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_steeds_is_enabled(steeds));
	return TRUE;
}

/* lf.steeds.list() -> "1,2" */
HOST(host_list)
{
	g_autoptr(GPtrArray) list = NULL;
	g_autoptr(GString) out = NULL;
	LfSteeds *steeds;
	guint i;

	(void)scripting;
	(void)args;
	steeds = require_steeds(user_data, "lf.steeds.list", n_args, 0, 0, error);
	if (steeds == NULL)
		return FALSE;
	list = lf_steeds_list(steeds);
	out = g_string_new(NULL);
	for (i = 0; i < list->len; i++)
		g_string_append_printf(out, "%s%u", i > 0 ? "," : "", ((LfSteed *)g_ptr_array_index(list, i))->id);
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

/* lf.steeds.count([kind]) -> int */
HOST(host_count)
{
	LfSteeds *steeds;
	gint kind;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.count", n_args, 0, 1, error);
	if (steeds == NULL)
		return FALSE;
	if (n_args == 0) {
		lf_script_return_int(return_value, lf_steeds_get_count(steeds, LF_STEED_KIND_HORSE) +
		                                   lf_steeds_get_count(steeds, LF_STEED_KIND_WAGON));
		return TRUE;
	}
	if (!require_nick("lf.steeds.count", LF_TYPE_STEED_KIND, args, 0, &kind, error))
		return FALSE;
	lf_script_return_int(return_value, lf_steeds_get_count(steeds, (LfSteedKind)kind));
	return TRUE;
}

/* lf.steeds.steed(id) -> string */
HOST(host_steed)
{
	g_autoptr(LfSteed) steed = NULL;
	g_autofree gchar *text = NULL;
	LfSteeds *steeds;
	guint id;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.steed", n_args, 1, 1, error);
	if (steeds == NULL || !require_id("lf.steeds.steed", args, 0, &id, error))
		return FALSE;
	steed = lf_steeds_get(steeds, id);
	if (steed == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.steeds.steed: no steed %u", id);
		return FALSE;
	}
	text = g_strdup_printf("%s\t%s\t%s\t%s\t%.2f\t%.2f\t%.2f\t%.2f\t%s",
	                       lf_enum_to_nick(LF_TYPE_STEED_KIND, (gint)steed->kind), steed->name,
	                       steed->kind == LF_STEED_KIND_HORSE ?
	                       lf_enum_to_nick(LF_TYPE_HORSE_COAT, (gint)steed->coat) :
	                       lf_enum_to_nick(LF_TYPE_WAGON_SIZE, (gint)steed->size),
	                       lf_enum_to_nick(LF_TYPE_STEED_STATE, (gint)steed->state), steed->stamina,
	                       steed->hunger, steed->bond, steed->condition,
	                       steed->place != NULL ? steed->place : "");
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.steeds.add_horse([name [, coat]]) -> int */
HOST(host_add_horse)
{
	g_autoptr(LfSteed) horse = NULL;
	LfSteeds *steeds;
	const gchar *name;
	gint coat;
	guint id;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.add_horse", n_args, 0, 2, error);
	if (steeds == NULL)
		return FALSE;
	name = NULL;
	if (n_args > 0 && (name = lf_script_require_string("lf.steeds.add_horse", args, 0, error)) == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.steeds.add_horse", LF_TYPE_HORSE_COAT, args, n_args, 1,
	                             LF_HORSE_COAT_BAY, &coat, error))
		return FALSE;
	horse = lf_steed_new_horse(name, (LfHorseCoat)coat);
	id = lf_steeds_add(steeds, horse, error);
	if (id == 0)
		return FALSE;
	lf_script_return_int(return_value, id);
	return TRUE;
}

/* lf.steeds.add_wagon([size]) -> int */
HOST(host_add_wagon)
{
	g_autoptr(LfSteed) wagon = NULL;
	LfSteeds *steeds;
	gint size;
	guint id;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.add_wagon", n_args, 0, 1, error);
	if (steeds == NULL || !lf_script_optional_nick("lf.steeds.add_wagon", LF_TYPE_WAGON_SIZE, args,
	                                               n_args, 0, LF_WAGON_SIZE_MEDIUM, &size, error))
		return FALSE;
	wagon = lf_steed_new_wagon((LfWagonSize)size);
	id = lf_steeds_add(steeds, wagon, error);
	if (id == 0)
		return FALSE;
	lf_script_return_int(return_value, id);
	return TRUE;
}

/* lf.steeds.remove(id) -> bool */
HOST(host_remove)
{
	LfSteeds *steeds;
	guint id;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.remove", n_args, 1, 1, error);
	if (steeds == NULL || !require_id("lf.steeds.remove", args, 0, &id, error) ||
	    !lf_steeds_remove(steeds, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.steeds.active(kind) -> int */
HOST(host_active)
{
	LfSteeds *steeds;
	gint kind;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.active", n_args, 1, 1, error);
	if (steeds == NULL || !require_nick("lf.steeds.active", LF_TYPE_STEED_KIND, args, 0, &kind, error))
		return FALSE;
	lf_script_return_int(return_value, lf_steeds_get_active(steeds, (LfSteedKind)kind));
	return TRUE;
}

/* lf.steeds.set_active(id) -> bool */
HOST(host_set_active)
{
	LfSteeds *steeds;
	guint id;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.set_active", n_args, 1, 1, error);
	if (steeds == NULL || !require_id("lf.steeds.set_active", args, 0, &id, error) ||
	    !lf_steeds_set_active(steeds, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.steeds.rename(id, name) -> bool */
HOST(host_rename)
{
	LfSteeds *steeds;
	const gchar *name;
	guint id;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.rename", n_args, 2, 2, error);
	if (steeds == NULL || !require_id("lf.steeds.rename", args, 0, &id, error) ||
	    (name = lf_script_require_string("lf.steeds.rename", args, 1, error)) == NULL ||
	    !lf_steeds_rename(steeds, id, name, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.steeds.set_care(id, stamina, hunger, bond) -> bool */
HOST(host_set_care)
{
	LfSteeds *steeds;
	gdouble care[3];
	guint id;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.set_care", n_args, 4, 4, error);
	if (steeds == NULL || !require_id("lf.steeds.set_care", args, 0, &id, error) ||
	    !lf_script_require_number("lf.steeds.set_care", args, 1, &care[0], error) ||
	    !lf_script_require_number("lf.steeds.set_care", args, 2, &care[1], error) ||
	    !lf_script_require_number("lf.steeds.set_care", args, 3, &care[2], error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_steeds_set_care(steeds, id, care[0], care[1], care[2]));
	return TRUE;
}

/* lf.steeds.set_condition(id, condition) -> bool */
HOST(host_set_condition)
{
	LfSteeds *steeds;
	gdouble condition;
	guint id;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.set_condition", n_args, 2, 2, error);
	if (steeds == NULL || !require_id("lf.steeds.set_condition", args, 0, &id, error) ||
	    !lf_script_require_number("lf.steeds.set_condition", args, 1, &condition, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_steeds_set_condition(steeds, id, condition));
	return TRUE;
}

/* lf.steeds.simulate(hours [, km]) -> bool */
HOST(host_simulate)
{
	LfSteeds *steeds;
	gdouble hours;
	gdouble km;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.simulate", n_args, 1, 2, error);
	if (steeds == NULL || !lf_script_require_number("lf.steeds.simulate", args, 0, &hours, error))
		return FALSE;
	km = 0.0;
	if (n_args > 1 && !lf_script_require_number("lf.steeds.simulate", args, 1, &km, error))
		return FALSE;
	lf_steeds_simulate(steeds, hours, km);
	lf_script_return_boolean(return_value, lf_steeds_is_enabled(steeds));
	return TRUE;
}

/* the riding mode of a script argument: "horse" or "cart" */
static gboolean
require_mode(
	const gchar      *name,
	const GValue     *args,
	LfTransportMode  *out,
	GError          **error
){
	gint mode;

	if (!require_nick(name, LF_TYPE_TRANSPORT_MODE, args, 0, &mode, error))
		return FALSE;
	*out = (LfTransportMode)mode;
	return TRUE;
}

/* lf.steeds.factor(mode) -> number */
HOST(host_factor)
{
	LfSteeds *steeds;
	LfTransportMode mode;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.factor", n_args, 1, 1, error);
	if (steeds == NULL || !require_mode("lf.steeds.factor", args, &mode, error))
		return FALSE;
	lf_script_return_double(return_value, lf_steeds_get_ride_factor(steeds, mode));
	return TRUE;
}

/* lf.steeds.speed(mode) -> number */
HOST(host_speed)
{
	LfSession *session;
	LfTransport *transport;
	LfTransportMode mode;

	(void)scripting;
	if (!lf_script_check_arity("lf.steeds.speed", n_args, 1, 1, error) ||
	    (session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.steeds.speed", error)) == NULL ||
	    !require_mode("lf.steeds.speed", args, &mode, error))
		return FALSE;
	transport = lf_transport_get_for_session(session);
	if (transport == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.steeds.speed: no transport");
		return FALSE;
	}
	lf_script_return_double(return_value, lf_transport_get_ride_speed(transport, mode));
	return TRUE;
}

/* lf.steeds.ride(mode) -> bool (gaps G8): the transport's mode, "foot",
 * "horse", "cart" or "ship" */
HOST(host_ride)
{
	LfSession *session;
	LfTransport *transport;
	LfTransportMode mode;

	(void)scripting;
	if (!lf_script_check_arity("lf.steeds.ride", n_args, 1, 1, error) ||
	    (session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.steeds.ride", error)) == NULL ||
	    !require_mode("lf.steeds.ride", args, &mode, error))
		return FALSE;
	transport = lf_transport_get_for_session(session);
	if (transport == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.steeds.ride: no transport");
		return FALSE;
	}
	if (!lf_transport_set_mode(transport, mode, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.steeds.park(id) -> bool */
HOST(host_park)
{
	LfSteeds *steeds;
	guint id;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.park", n_args, 1, 1, error);
	if (steeds == NULL || !require_id("lf.steeds.park", args, 0, &id, error) ||
	    !lf_steeds_park(steeds, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.steeds.follow(id) -> bool */
HOST(host_follow)
{
	LfSteeds *steeds;
	guint id;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.follow", n_args, 1, 1, error);
	if (steeds == NULL || !require_id("lf.steeds.follow", args, 0, &id, error) ||
	    !lf_steeds_follow(steeds, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.steeds.call() -> int */
HOST(host_call)
{
	LfSteeds *steeds;

	(void)scripting;
	(void)args;
	steeds = require_steeds(user_data, "lf.steeds.call", n_args, 0, 0, error);
	if (steeds == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_steeds_call(steeds));
	return TRUE;
}

/* lf.steeds.position(id) -> "x,y,z" or nil */
HOST(host_position)
{
	g_autofree gchar *text = NULL;
	LfSteeds *steeds;
	gfloat where[3];
	guint id;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.position", n_args, 1, 1, error);
	if (steeds == NULL || !require_id("lf.steeds.position", args, 0, &id, error))
		return FALSE;
	if (lf_steeds_get_position(steeds, id, where)) {
		text = g_strdup_printf("%.3f,%.3f,%.3f", where[0], where[1], where[2]);
		lf_script_return_string(return_value, text);
	}
	return TRUE;
}

/* lf.steeds.near(id [, reach]) -> bool */
HOST(host_near)
{
	LfSteeds *steeds;
	gdouble reach;
	guint id;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.near", n_args, 1, 2, error);
	if (steeds == NULL || !require_id("lf.steeds.near", args, 0, &id, error))
		return FALSE;
	reach = LF_STEED_REACH;
	if (n_args > 1 && !lf_script_require_number("lf.steeds.near", args, 1, &reach, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_steeds_is_near(steeds, id, (gfloat)reach));
	return TRUE;
}

/* lf.steeds.place_beside(id) -> bool */
HOST(host_place_beside)
{
	LfSteeds *steeds;
	guint id;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.place_beside", n_args, 1, 1, error);
	if (steeds == NULL || !require_id("lf.steeds.place_beside", args, 0, &id, error) ||
	    !lf_steeds_place_beside(steeds, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.steeds.feed(id) -> bool: the first fodder carried */
HOST(host_feed)
{
	LfItemCollection *items;
	LfSession *session;
	LfSteeds *steeds;
	LfPlayer *player;
	guint id;
	guint i;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.feed", n_args, 1, 1, error);
	if (steeds == NULL || !require_id("lf.steeds.feed", args, 0, &id, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.steeds.feed", error);
	player = session != NULL ? lf_session_get_player(session) : NULL;
	items = player != NULL ? lf_entity_get_items(LF_ENTITY(player)) : NULL;
	for (i = 0; items != NULL && i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_steed_item_feed_value(item) > 0.0) {
			if (!lf_steeds_feed_item(steeds, id, item, error))
				return FALSE;
			lf_script_return_boolean(return_value, TRUE);
			return TRUE;
		}
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.steeds.feed: you carry no fodder");
	return FALSE;
}

/* lf.steeds.yard() -> nick or nil */
HOST(host_yard)
{
	LfSteedYardKind kind;
	LfSteeds *steeds;

	(void)scripting;
	(void)args;
	steeds = require_steeds(user_data, "lf.steeds.yard", n_args, 0, 0, error);
	if (steeds == NULL)
		return FALSE;
	if (lf_steeds_find_yard(steeds, &kind))
		lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_STEED_YARD_KIND, (gint)kind));
	return TRUE;
}

/* lf.steeds.offers(yard) -> lines */
HOST(host_offers)
{
	g_autoptr(GPtrArray) offers = NULL;
	g_autoptr(GString) out = NULL;
	LfSteeds *steeds;
	gint kind;
	guint i;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.offers", n_args, 1, 1, error);
	if (steeds == NULL ||
	    !require_nick("lf.steeds.offers", LF_TYPE_STEED_YARD_KIND, args, 0, &kind, error))
		return FALSE;
	offers = lf_steeds_get_offers(steeds, (LfSteedYardKind)kind);
	out = g_string_new(NULL);
	for (i = 0; i < offers->len; i++) {
		LfSteedOffer *offer;

		offer = (LfSteedOffer *)g_ptr_array_index(offers, i);
		g_string_append_printf(out, "%s%s\t%d\t%s\t%s", i > 0 ? "\n" : "",
		                       lf_enum_to_nick(LF_TYPE_STEED_OFFER_ACTION, (gint)offer->action),
		                       offer->price, offer->available ? "true" : "false", offer->label);
	}
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

/* lf.steeds.take(yard, index) -> bool */
HOST(host_take)
{
	g_autoptr(GPtrArray) offers = NULL;
	LfSteeds *steeds;
	gdouble index;
	gint kind;

	(void)scripting;
	steeds = require_steeds(user_data, "lf.steeds.take", n_args, 2, 2, error);
	if (steeds == NULL ||
	    !require_nick("lf.steeds.take", LF_TYPE_STEED_YARD_KIND, args, 0, &kind, error) ||
	    !lf_script_require_number("lf.steeds.take", args, 1, &index, error))
		return FALSE;
	offers = lf_steeds_get_offers(steeds, (LfSteedYardKind)kind);
	if (index < 0.0 || (guint)index >= offers->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.steeds.take: no offer %d", (gint)index);
		return FALSE;
	}
	if (!lf_steeds_take_offer(steeds, (LfSteedOffer *)g_ptr_array_index(offers, (guint)index), error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.steeds.enter_caravan() -> bool */
HOST(host_enter_caravan)
{
	LfSteeds *steeds;

	(void)scripting;
	(void)args;
	steeds = require_steeds(user_data, "lf.steeds.enter_caravan", n_args, 0, 0, error);
	if (steeds == NULL || !lf_steeds_enter_caravan(steeds, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.steeds.in_caravan() -> bool */
HOST(host_in_caravan)
{
	LfSteeds *steeds;

	(void)scripting;
	(void)args;
	steeds = require_steeds(user_data, "lf.steeds.in_caravan", n_args, 0, 0, error);
	if (steeds == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_steeds_in_caravan(steeds));
	return TRUE;
}

/* lf.steeds.cargo(id) -> int, cargo_weight(id) -> number */
static gboolean
cargo_of(
	gpointer            user_data,
	const gchar        *name,
	guint               n_args,
	const GValue       *args,
	LfItemCollection  **out,
	GError            **error
){
	LfSteeds *steeds;
	guint id;

	steeds = require_steeds(user_data, name, n_args, 1, 1, error);
	if (steeds == NULL || !require_id(name, args, 0, &id, error))
		return FALSE;
	*out = lf_steeds_get_cargo(steeds, id);
	if (*out == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no wagon %u", name, id);
		return FALSE;
	}
	return TRUE;
}

HOST(host_cargo)
{
	LfItemCollection *cargo;

	(void)scripting;
	if (!cargo_of(user_data, "lf.steeds.cargo", n_args, args, &cargo, error))
		return FALSE;
	lf_script_return_int(return_value, lf_item_collection_get_count(cargo));
	return TRUE;
}

HOST(host_cargo_weight)
{
	LfItemCollection *cargo;

	(void)scripting;
	if (!cargo_of(user_data, "lf.steeds.cargo_weight", n_args, args, &cargo, error))
		return FALSE;
	lf_script_return_double(return_value, lf_item_collection_get_weight(cargo));
	return TRUE;
}

/* lf.steeds.capacity() -> number */
HOST(host_capacity)
{
	LfSession *session;
	LfTransport *transport;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.steeds.capacity", n_args, 0, 0, error) ||
	    (session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.steeds.capacity", error)) == NULL)
		return FALSE;
	transport = lf_transport_get_for_session(session);
	lf_script_return_double(return_value, transport != NULL ? lf_transport_get_wagon_kg_limit(transport) :
	                        LF_TRANSPORT_WAGON_KG_LIMIT);
	return TRUE;
}

/* --- the windows --- */

/* lf.steeds.open_yard(yard) -> bool */
HOST(host_open_yard)
{
	LfUiManager *ui;
	gint kind;

	(void)scripting;
	if (!lf_script_check_arity("lf.steeds.open_yard", n_args, 1, 1, error) ||
	    !require_nick("lf.steeds.open_yard", LF_TYPE_STEED_YARD_KIND, args, 0, &kind, error) ||
	    (ui = require_ui(user_data, "lf.steeds.open_yard", error)) == NULL ||
	    !lf_ui_steed_yard_window_open(ui, (LfSteedYardKind)kind, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.steeds.yard_take(index) -> bool */
HOST(host_yard_take)
{
	LfUiManager *ui;
	gdouble index;

	(void)scripting;
	if (!lf_script_check_arity("lf.steeds.yard_take", n_args, 1, 1, error) ||
	    !lf_script_require_number("lf.steeds.yard_take", args, 0, &index, error) ||
	    (ui = require_ui(user_data, "lf.steeds.yard_take", error)) == NULL)
		return FALSE;
	if (index < 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.steeds.yard_take: an index is 0 or more");
		return FALSE;
	}
	if (!lf_ui_steed_yard_window_take(ui, (guint)index, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.steeds.open_holdings([cargo]) -> bool */
HOST(host_open_holdings)
{
	LfUiManager *ui;

	(void)scripting;
	if (!lf_script_check_arity("lf.steeds.open_holdings", n_args, 0, 1, error) ||
	    (ui = require_ui(user_data, "lf.steeds.open_holdings", error)) == NULL ||
	    !lf_ui_holdings_window_open(ui, n_args > 0 && lf_script_value_is_truthy(&args[0]), error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.steeds.holdings_lines() -> string or nil */
HOST(host_holdings_lines)
{
	g_auto(GStrv) lines = NULL;
	g_autofree gchar *text = NULL;
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.steeds.holdings_lines", n_args, 0, 0, error) ||
	    (ui = require_ui(user_data, "lf.steeds.holdings_lines", error)) == NULL)
		return FALSE;
	lines = lf_ui_holdings_window_get_lines(ui);
	if (lines != NULL) {
		text = g_strjoinv("\n", lines);
		lf_script_return_string(return_value, text);
	}
	return TRUE;
}

const LfHostFunction lf_script_api_steeds_functions[] = {
	{ "lf_steeds_enabled", host_enabled },
	{ "lf_steeds_list", host_list },
	{ "lf_steeds_count", host_count },
	{ "lf_steeds_steed", host_steed },
	{ "lf_steeds_add_horse", host_add_horse },
	{ "lf_steeds_add_wagon", host_add_wagon },
	{ "lf_steeds_remove", host_remove },
	{ "lf_steeds_active", host_active },
	{ "lf_steeds_set_active", host_set_active },
	{ "lf_steeds_rename", host_rename },
	{ "lf_steeds_set_care", host_set_care },
	{ "lf_steeds_set_condition", host_set_condition },
	{ "lf_steeds_simulate", host_simulate },
	{ "lf_steeds_factor", host_factor },
	{ "lf_steeds_speed", host_speed },
	{ "lf_steeds_park", host_park },
	{ "lf_steeds_follow", host_follow },
	{ "lf_steeds_call", host_call },
	{ "lf_steeds_position", host_position },
	{ "lf_steeds_near", host_near },
	{ "lf_steeds_place_beside", host_place_beside },
	{ "lf_steeds_feed", host_feed },
	{ "lf_steeds_yard", host_yard },
	{ "lf_steeds_offers", host_offers },
	{ "lf_steeds_take", host_take },
	{ "lf_steeds_enter_caravan", host_enter_caravan },
	{ "lf_steeds_in_caravan", host_in_caravan },
	{ "lf_steeds_cargo", host_cargo },
	{ "lf_steeds_cargo_weight", host_cargo_weight },
	{ "lf_steeds_capacity", host_capacity },
	{ "lf_steeds_open_yard", host_open_yard },
	{ "lf_steeds_yard_take", host_yard_take },
	{ "lf_steeds_open_holdings", host_open_holdings },
	{ "lf_steeds_holdings_lines", host_holdings_lines },
	{ "lf_steeds_ride", host_ride },
	{ NULL, NULL }
};

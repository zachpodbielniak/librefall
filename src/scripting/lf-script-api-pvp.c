/*
 * lf-script-api-pvp.c - lf.pvp: duels, queues, matches and ratings of
 *                       the player's realm
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.2.  Scripts read what the server last said about the
 * player's PvP (the queue, the match, the duel, the wild zone, the
 * ratings) and send the same requests as /duel and /pvp; every decision
 * stays the server's.  Without the "online" feature, or offline, reads
 * answer "nothing" and requests FALSE.  See docs/mods/scripting-api.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "online/lf-feature-online-private.h"
#include "online/lf-pvp-map-private.h"

#define HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

/* the feature client's PvP view, NULL when the feature is off */
static LfOnlinePvp *
pvp_of(gpointer user_data)
{
	LfScriptApi *self;
	LfOnlineClient *client;

	self = LF_SCRIPT_API(user_data);
	if (self->session == NULL)
		return NULL;
	client = (LfOnlineClient *)g_object_get_data(G_OBJECT(self->session),
	                                             LF_FEATURE_ONLINE_CLIENT_KEY);
	return client != NULL ? lf_online_pvp_get_for_client(client) : NULL;
}

/* an optional string argument at @index ("" when absent) */
static const gchar *
optional_string(
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	guint          index,
	GError       **error
){
	if (n_args <= index)
		return "";
	return lf_script_require_string(name, args, index, error);
}

/* lf.pvp.queue(mode, [party]) -> sent */
HOST(host_pvp_queue)
{
	LfOnlinePvp *pvp;
	const gchar *mode;
	gint value;

	(void)scripting;
	if (!lf_script_check_arity("lf.pvp.queue", n_args, 1, 2, error))
		return FALSE;
	mode = lf_script_require_string("lf.pvp.queue", args, 0, error);
	if (mode == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_PVP_MODE, mode, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.pvp.queue: no mode \"%s\"", mode);
		return FALSE;
	}
	pvp = pvp_of(user_data);
	lf_script_return_boolean(return_value, pvp != NULL &&
	                         lf_online_pvp_command(pvp, LF_PVP_COMMAND_QUEUE, NULL, mode,
	                                               n_args > 1 && lf_script_value_is_truthy(&args[1])));
	return TRUE;
}

/* lf.pvp.leave_queue() -> sent */
HOST(host_pvp_leave_queue)
{
	LfOnlinePvp *pvp;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.pvp.leave_queue", n_args, 0, 0, error))
		return FALSE;
	pvp = pvp_of(user_data);
	lf_script_return_boolean(return_value, pvp != NULL &&
	                         lf_online_pvp_command(pvp, LF_PVP_COMMAND_LEAVE_QUEUE, NULL, NULL, 0));
	return TRUE;
}

/* lf.pvp.desert() -> sent: leave the match (a deserter while it runs) */
HOST(host_pvp_desert)
{
	LfOnlinePvp *pvp;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.pvp.desert", n_args, 0, 0, error))
		return FALSE;
	pvp = pvp_of(user_data);
	lf_script_return_boolean(return_value, pvp != NULL &&
	                         lf_online_pvp_command(pvp, LF_PVP_COMMAND_LEAVE_MATCH, NULL, NULL, 0));
	return TRUE;
}

/* lf.pvp.duel(name) -> sent */
HOST(host_pvp_duel)
{
	LfOnlinePvp *pvp;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.pvp.duel", n_args, 1, 1, error))
		return FALSE;
	name = lf_script_require_string("lf.pvp.duel", args, 0, error);
	if (name == NULL)
		return FALSE;
	pvp = pvp_of(user_data);
	lf_script_return_boolean(return_value, pvp != NULL &&
	                         lf_online_pvp_command(pvp, LF_PVP_COMMAND_DUEL, name, NULL, 0));
	return TRUE;
}

/* lf.pvp.answer(accept, [challenger]) -> sent */
HOST(host_pvp_answer)
{
	LfOnlinePvp *pvp;
	const gchar *challenger;

	(void)scripting;
	if (!lf_script_check_arity("lf.pvp.answer", n_args, 1, 2, error))
		return FALSE;
	challenger = optional_string("lf.pvp.answer", n_args, args, 1, error);
	if (challenger == NULL)
		return FALSE;
	pvp = pvp_of(user_data);
	lf_script_return_boolean(return_value, pvp != NULL &&
	                         lf_online_pvp_command(pvp, lf_script_value_is_truthy(&args[0])
	                                                    ? LF_PVP_COMMAND_DUEL_ACCEPT : LF_PVP_COMMAND_DUEL_DECLINE,
	                                               challenger, NULL, 0));
	return TRUE;
}

/* lf.pvp.forfeit() -> sent: give the duel up (or withdraw the challenge) */
HOST(host_pvp_forfeit)
{
	LfOnlinePvp *pvp;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.pvp.forfeit", n_args, 0, 0, error))
		return FALSE;
	pvp = pvp_of(user_data);
	lf_script_return_boolean(return_value, pvp != NULL &&
	                         lf_online_pvp_command(pvp, LF_PVP_COMMAND_DUEL_FORFEIT, NULL, NULL, 0));
	return TRUE;
}

/* lf.pvp.block_duels(on) -> sent */
HOST(host_pvp_block_duels)
{
	LfOnlinePvp *pvp;

	(void)scripting;
	if (!lf_script_check_arity("lf.pvp.block_duels", n_args, 1, 1, error))
		return FALSE;
	pvp = pvp_of(user_data);
	lf_script_return_boolean(return_value, pvp != NULL &&
	                         lf_online_pvp_command(pvp, LF_PVP_COMMAND_DUEL_BLOCK, NULL, NULL,
	                                               lf_script_value_is_truthy(&args[0]) ? 1 : 0));
	return TRUE;
}

/* lf.pvp.request(what) -> sent: "state", "scoreboard" or "ratings" */
HOST(host_pvp_request)
{
	LfOnlinePvp *pvp;
	const gchar *what;
	LfPvpCommand command;

	(void)scripting;
	if (!lf_script_check_arity("lf.pvp.request", n_args, 1, 1, error))
		return FALSE;
	what = lf_script_require_string("lf.pvp.request", args, 0, error);
	if (what == NULL)
		return FALSE;
	if (g_strcmp0(what, "state") == 0)
		command = LF_PVP_COMMAND_STATE;
	else if (g_strcmp0(what, "scoreboard") == 0)
		command = LF_PVP_COMMAND_SCOREBOARD;
	else if (g_strcmp0(what, "ratings") == 0)
		command = LF_PVP_COMMAND_RATINGS;
	else {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "lf.pvp.request: state, scoreboard or ratings");
		return FALSE;
	}
	pvp = pvp_of(user_data);
	lf_script_return_boolean(return_value, pvp != NULL && lf_online_pvp_command(pvp, command, NULL, NULL, 0));
	return TRUE;
}

/* lf.pvp.queue_mode() -> the mode waited for, "" */
HOST(host_pvp_queue_mode)
{
	LfOnlinePvp *pvp;
	const gchar *mode;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.pvp.queue_mode", n_args, 0, 0, error))
		return FALSE;
	pvp = pvp_of(user_data);
	mode = pvp != NULL ? lf_online_pvp_get_queue_mode(pvp) : NULL;
	lf_script_return_string(return_value, mode != NULL ? mode : "");
	return TRUE;
}

/* lf.pvp.match_room() -> the match's room key, "" */
HOST(host_pvp_match_room)
{
	LfOnlinePvp *pvp;
	const gchar *room;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.pvp.match_room", n_args, 0, 0, error))
		return FALSE;
	pvp = pvp_of(user_data);
	room = pvp != NULL ? lf_online_pvp_get_match_room(pvp) : NULL;
	lf_script_return_string(return_value, room != NULL ? room : "");
	return TRUE;
}

/* lf.pvp.phase() -> the match's phase nick ("none" .. "over") */
HOST(host_pvp_phase)
{
	LfOnlinePvp *pvp;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.pvp.phase", n_args, 0, 0, error))
		return FALSE;
	pvp = pvp_of(user_data);
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_PVP_PHASE,
	                                                      pvp != NULL ? (gint)lf_online_pvp_get_phase(pvp)
	                                                                  : (gint)LF_PVP_PHASE_NONE));
	return TRUE;
}

/* lf.pvp.team() -> the player's side (0, 1), -1 without a match */
HOST(host_pvp_team)
{
	LfOnlinePvp *pvp;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.pvp.team", n_args, 0, 0, error))
		return FALSE;
	pvp = pvp_of(user_data);
	lf_script_return_int(return_value, pvp != NULL && lf_online_pvp_get_match_room(pvp) != NULL
	                     ? (gint64)lf_online_pvp_get_team(pvp) : -1);
	return TRUE;
}

/* lf.pvp.score(side) -> that side's score, 0 */
HOST(host_pvp_score)
{
	LfOnlinePvp *pvp;
	gdouble side;
	guint first;
	guint second;

	(void)scripting;
	if (!lf_script_check_arity("lf.pvp.score", n_args, 1, 1, error))
		return FALSE;
	if (!lf_script_require_number("lf.pvp.score", args, 0, &side, error))
		return FALSE;
	pvp = pvp_of(user_data);
	first = 0;
	second = 0;
	if (pvp != NULL)
		lf_online_pvp_get_scores(pvp, &first, &second);
	lf_script_return_int(return_value, side == 0.0 ? (gint64)first : (side == 1.0 ? (gint64)second : 0));
	return TRUE;
}

/* lf.pvp.duel_phase() -> "none", "asked", "challenged", "countdown", "fighting" */
HOST(host_pvp_duel_phase)
{
	LfOnlinePvp *pvp;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.pvp.duel_phase", n_args, 0, 0, error))
		return FALSE;
	pvp = pvp_of(user_data);
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_PVP_DUEL_PHASE,
	                                                      pvp != NULL ? (gint)lf_online_pvp_get_duel_phase(pvp)
	                                                                  : (gint)LF_PVP_DUEL_NONE));
	return TRUE;
}

/* lf.pvp.opponent() -> the duel's other player, "" */
HOST(host_pvp_opponent)
{
	LfOnlinePvp *pvp;
	const gchar *name;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.pvp.opponent", n_args, 0, 0, error))
		return FALSE;
	pvp = pvp_of(user_data);
	name = pvp != NULL ? lf_online_pvp_get_duel_opponent(pvp) : NULL;
	lf_script_return_string(return_value, name != NULL ? name : "");
	return TRUE;
}

/* lf.pvp.wild() -> whether the player stands in the wild zone */
HOST(host_pvp_wild)
{
	LfOnlinePvp *pvp;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.pvp.wild", n_args, 0, 0, error))
		return FALSE;
	pvp = pvp_of(user_data);
	lf_script_return_boolean(return_value, pvp != NULL && lf_online_pvp_is_wild(pvp));
	return TRUE;
}

/* lf.pvp.rating(bracket) -> the last rating the server told, 0 */
HOST(host_pvp_rating)
{
	g_autoptr(GVariant) ratings = NULL;
	g_autoptr(GVariant) mine = NULL;
	LfOnlinePvp *pvp;
	const gchar *bracket;
	const gchar *name;
	GVariantIter iter;
	guint32 rating;
	guint32 games;
	gint64 found;

	(void)scripting;
	if (!lf_script_check_arity("lf.pvp.rating", n_args, 1, 1, error))
		return FALSE;
	bracket = lf_script_require_string("lf.pvp.rating", args, 0, error);
	if (bracket == NULL)
		return FALSE;
	pvp = pvp_of(user_data);
	ratings = pvp != NULL ? lf_online_pvp_get_ratings(pvp) : NULL;
	found = 0;
	if (ratings != NULL) {
		mine = g_variant_get_child_value(ratings, 3);
		g_variant_iter_init(&iter, mine);
		while (g_variant_iter_next(&iter, "(&suu)", &name, &rating, &games))
			if (g_strcmp0(name, bracket) == 0)
				found = rating;
	}
	lf_script_return_int(return_value, found);
	return TRUE;
}

/* lf.pvp.honor() -> the honour the server last told, 0 */
HOST(host_pvp_honor)
{
	g_autoptr(GVariant) ratings = NULL;
	g_autoptr(GVariant) tally = NULL;
	LfOnlinePvp *pvp;
	guint32 honor;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.pvp.honor", n_args, 0, 0, error))
		return FALSE;
	pvp = pvp_of(user_data);
	ratings = pvp != NULL ? lf_online_pvp_get_ratings(pvp) : NULL;
	honor = 0;
	if (ratings != NULL) {
		tally = g_variant_get_child_value(ratings, 5);
		g_variant_get_child(tally, 0, "u", &honor);
	}
	lf_script_return_int(return_value, (gint64)honor);
	return TRUE;
}

/* the session of the script, NULL */
static LfSession *
session_of(gpointer user_data)
{
	return LF_SCRIPT_API(user_data)->session;
}

/* a map's nick checked against the maps there are */
static gboolean
map_ok(
	const gchar  *function,
	const gchar  *map,
	GError      **error
){
	if (g_strcmp0(map, "arena") == 0 || g_strcmp0(map, "capture-the-flag") == 0 ||
	    g_strcmp0(map, "resource-control") == 0 || g_strcmp0(map, "iliac-siege") == 0)
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "%s: arena, capture-the-flag, resource-control or iliac-siege", function);
	return FALSE;
}

/* lf.pvp.preview(map) -> entered: the match map's hall, offline (a look) */
HOST(host_pvp_preview)
{
	g_autoptr(GError) local = NULL;
	g_autofree gchar *key = NULL;
	LfSession *session;
	LfWorld *world;
	const gchar *map;

	(void)scripting;
	if (!lf_script_check_arity("lf.pvp.preview", n_args, 1, 1, error))
		return FALSE;
	map = lf_script_require_string("lf.pvp.preview", args, 0, error);
	if (map == NULL || !map_ok("lf.pvp.preview", map, error))
		return FALSE;
	session = session_of(user_data);
	world = session != NULL ? lf_session_get_world(session) : NULL;
	if (world == NULL) {
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	lf_pvp_map_register(world);
	key = g_strdup_printf(LF_PVP_INTERIOR_PREFIX ":%s:1", map);
	if (!lf_world_enter_custom_interior(world, key, &local))
		g_message("lf.pvp.preview: %s", local->message);
	lf_script_return_boolean(return_value, local == NULL);
	return TRUE;
}

/* lf.pvp.layout(map) -> "kind:team:x:y:z;...": the map's points on its
 * hall's walkable floor, engine positions of the hall ("" without one) */
HOST(host_pvp_layout)
{
	g_autoptr(GError) local = NULL;
	LfPvpMapLayout layout;
	LfSession *session;
	GString *out;
	gdouble arrival[3];
	const gchar *map;
	guint i;

	(void)scripting;
	if (!lf_script_check_arity("lf.pvp.layout", n_args, 1, 1, error))
		return FALSE;
	map = lf_script_require_string("lf.pvp.layout", args, 0, error);
	if (map == NULL || !map_ok("lf.pvp.layout", map, error))
		return FALSE;
	session = session_of(user_data);
	out = g_string_new(NULL);
	if (session != NULL && lf_pvp_map_layout(session, map, &layout, arrival, &local)) {
		for (i = 0; i < layout.n_points; i++)
			g_string_append_printf(out, "%s%s:%d:%.2f:%.2f:%.2f", i > 0 ? ";" : "",
			                       lf_enum_to_nick(LF_TYPE_PVP_OBJECTIVE_KIND, (gint)layout.points[i].kind),
			                       layout.points[i].team, arrival[0] + layout.points[i].at[0],
			                       arrival[1] + layout.points[i].at[1], arrival[2] + layout.points[i].at[2]);
	} else if (local != NULL) {
		g_message("lf.pvp.layout: %s", local->message);
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

const LfHostFunction lf_script_api_pvp_functions[] = {
	{ "lf_pvp_preview", host_pvp_preview },
	{ "lf_pvp_layout", host_pvp_layout },
	{ "lf_pvp_queue", host_pvp_queue },
	{ "lf_pvp_leave_queue", host_pvp_leave_queue },
	{ "lf_pvp_desert", host_pvp_desert },
	{ "lf_pvp_duel", host_pvp_duel },
	{ "lf_pvp_answer", host_pvp_answer },
	{ "lf_pvp_forfeit", host_pvp_forfeit },
	{ "lf_pvp_block_duels", host_pvp_block_duels },
	{ "lf_pvp_request", host_pvp_request },
	{ "lf_pvp_queue_mode", host_pvp_queue_mode },
	{ "lf_pvp_match_room", host_pvp_match_room },
	{ "lf_pvp_phase", host_pvp_phase },
	{ "lf_pvp_team", host_pvp_team },
	{ "lf_pvp_score", host_pvp_score },
	{ "lf_pvp_duel_phase", host_pvp_duel_phase },
	{ "lf_pvp_opponent", host_pvp_opponent },
	{ "lf_pvp_wild", host_pvp_wild },
	{ "lf_pvp_rating", host_pvp_rating },
	{ "lf_pvp_honor", host_pvp_honor },
	{ NULL, NULL }
};

/*
 * lf-script-api-society.c - lf.society.*: factions, reputation, guilds and buildings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, created by the M6 contract
 * (U6.0) as thin wrappers over the C API; U6.2 (m6-society) owns it and adds
 * functions as its subsystem grows.  Refusals of the game (joining,
 * services) are LF_ERROR_NOT_ALLOWED script errors for join(), and the
 * reason as a string for can_join() / check_service().
 *
 *   faction(name) -> int             a faction's id, -1 for none
 *   faction_name(id) -> string | nil
 *   reputation(id) -> int            the player's reputation
 *   change_reputation(id, delta[, propagate]) -> int
 *                                    the new reputation
 *   is_member(id) -> bool, rank(id) -> int (-1 not a member)
 *   join(id) -> bool                 joins the faction's guild
 *   building(name) -> int            a town building's key, -1 for none
 *   building_name(key) -> string | nil
 *
 * U6.2 additions:
 *   set_reputation(id, value) -> bool
 *   guild_kind(id) -> string         the LfGuildKind nick ("none")
 *   title(id) -> string | nil        the player's rank title
 *   leave(id) -> bool
 *   can_join(id) -> true | string    true when eligible, else the reason
 *   check_service(id, service) -> true | string
 *                                    an LfGuildService nick allowed now, else the reason
 *   power(id) -> int                 the faction's power
 *   legal(region) -> int             the legal reputation store
 *   building_open(key) -> bool       opening hours now
 *   building_locked(key) -> bool     the door rule and building-locked
 *   discover(key)                    marks a building discovered
 *   discovered(key) -> bool
 *
 * M7 (integration):
 *   crime_tally(thieving) -> "tally,letter"
 *                                    the Thieves Guild's (true) or the Dark
 *                                    Brotherhood's (false) crime tally (100:
 *                                    invitation sent) and the classic minute
 *                                    its letter comes (0 none)
 */

#include "librefall.h"
#include "scripting/lf-script-api-m6-private.h"

static gboolean
host_society_faction(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	const gchar *name;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.faction", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	name = lf_script_require_string("lf.society.faction", args, 0, error);
	if (name == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_faction_table_find(lf_session_get_factions(session), name));
	return TRUE;
}

static gboolean
host_society_faction_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.faction_name", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.faction_name", args, 0, &id, error))
		return FALSE;
	if (lf_faction_table_get_name(lf_session_get_factions(session), id) != NULL)
		lf_script_return_string(return_value, lf_faction_table_get_name(lf_session_get_factions(session), id));
	return TRUE;
}

static gboolean
host_society_reputation(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.reputation", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.reputation", args, 0, &id, error))
		return FALSE;
	lf_script_return_int(return_value, lf_faction_table_get_reputation(lf_session_get_factions(session), id));
	return TRUE;
}

static gboolean
host_society_change_reputation(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint id;
	gint delta;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.change_reputation", n_args, 2, 3, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.change_reputation", args, 0, &id, error) ||
	    !lf_script_m6_require_int("lf.society.change_reputation", args, 1, &delta, error))
		return FALSE;
	lf_script_return_int(return_value, lf_faction_table_change_reputation(lf_session_get_factions(session), id, delta, n_args > 2 && lf_script_value_is_truthy(&args[2]), "script"));
	return TRUE;
}

static gboolean
host_society_is_member(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.is_member", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.is_member", args, 0, &id, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_guild_manager_is_member(lf_session_get_guilds(session), id));
	return TRUE;
}

static gboolean
host_society_crime_tally(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfSession *session;
	guint32 letter;
	gint tally;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.crime_tally", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	tally = lf_guild_manager_get_crime_tally(lf_session_get_guilds(session),
	                                         lf_script_value_is_truthy(&args[0]), &letter);
	/* one string "tally,letter": the host API returns one value */
	text = g_strdup_printf("%d,%u", tally, letter);
	lf_script_return_string(return_value, text);
	return TRUE;
}

static gboolean
host_society_rank(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.rank", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.rank", args, 0, &id, error))
		return FALSE;
	lf_script_return_int(return_value, lf_guild_manager_get_rank(lf_session_get_guilds(session), id));
	return TRUE;
}

static gboolean
host_society_join(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.join", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.join", args, 0, &id, error))
		return FALSE;
	if (!lf_guild_manager_join(lf_session_get_guilds(session), session, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_society_building(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	const gchar *name;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.building", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	name = lf_script_require_string("lf.society.building", args, 0, error);
	if (name == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_building_directory_find_by_name(lf_session_get_buildings(session), name));
	return TRUE;
}

static gboolean
host_society_building_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	const LfBuildingInfo *info;
	gint key;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.building_name", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.building_name", args, 0, &key, error))
		return FALSE;
	info = lf_building_directory_lookup(lf_session_get_buildings(session), key);
	if (info != NULL)
		lf_script_return_string(return_value,
			lf_building_directory_get_display_name(lf_session_get_buildings(session), key));
	return TRUE;
}

/* --- U6.2 additions --- */

static gboolean
host_society_set_reputation(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint id;
	gint value;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.set_reputation", n_args, 2, 2, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.set_reputation", args, 0, &id, error) ||
	    !lf_script_m6_require_int("lf.society.set_reputation", args, 1, &value, error))
		return FALSE;
	lf_script_return_boolean(return_value,
		lf_faction_table_set_reputation(lf_session_get_factions(session), id, value, "script"));
	return TRUE;
}

static gboolean
host_society_guild_kind(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.guild_kind", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.guild_kind", args, 0, &id, error))
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_GUILD_KIND,
		(gint)lf_guild_manager_get_guild_kind(lf_session_get_guilds(session), id)));
	return TRUE;
}

static gboolean
host_society_title(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	const gchar *title;
	gint id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.title", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.title", args, 0, &id, error))
		return FALSE;
	title = lf_guild_manager_get_rank_title(lf_session_get_guilds(session), id);
	if (title != NULL)
		lf_script_return_string(return_value, title);
	return TRUE;
}

static gboolean
host_society_leave(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.leave", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.leave", args, 0, &id, error))
		return FALSE;
	lf_script_return_boolean(return_value,
		lf_guild_manager_leave(lf_session_get_guilds(session), id, FALSE));
	return TRUE;
}

/* a refusal is not a script error: false and the reason (as a string) */
static gboolean
host_society_can_join(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refusal = NULL;
	LfSession *session;
	gint id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.can_join", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.can_join", args, 0, &id, error))
		return FALSE;
	if (lf_guild_manager_can_join(lf_session_get_guilds(session), session, id, &refusal))
		lf_script_return_boolean(return_value, TRUE);
	else
		lf_script_return_string(return_value, refusal->message);
	return TRUE;
}

static gboolean
host_society_check_service(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refusal = NULL;
	LfSession *session;
	const gchar *nick;
	gint id;
	gint service;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.check_service", n_args, 2, 2, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.check_service", args, 0, &id, error))
		return FALSE;
	nick = lf_script_require_string("lf.society.check_service", args, 1, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_GUILD_SERVICE, nick, &service)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.society.check_service: unknown service \"%s\"", nick);
		return FALSE;
	}
	if (lf_guild_manager_check_service(lf_session_get_guilds(session), session, id,
	                                   (LfGuildService)service, &refusal))
		lf_script_return_boolean(return_value, TRUE);
	else
		lf_script_return_string(return_value, refusal->message);
	return TRUE;
}

static gboolean
host_society_power(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.power", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.power", args, 0, &id, error))
		return FALSE;
	lf_script_return_int(return_value, lf_faction_table_get_power(lf_session_get_factions(session), id));
	return TRUE;
}

static gboolean
host_society_legal(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint region;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.legal", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.legal", args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value,
		lf_faction_table_get_legal_reputation(lf_session_get_factions(session), region));
	return TRUE;
}

static gboolean
host_society_building_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint key;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.building_open", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.building_open", args, 0, &key, error))
		return FALSE;
	lf_script_return_boolean(return_value,
		lf_building_directory_is_open(lf_session_get_buildings(session), key,
		                              lf_session_get_world_time(session)));
	return TRUE;
}

static gboolean
host_society_building_locked(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint key;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.building_locked", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.building_locked", args, 0, &key, error))
		return FALSE;
	lf_script_return_boolean(return_value,
		lf_building_directory_is_door_locked(lf_session_get_buildings(session),
		                                     lf_session_get_hooks(session), key,
		                                     lf_session_get_world_time(session)));
	return TRUE;
}

static gboolean
host_society_discover(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint key;

	(void)scripting;
	(void)return_value;
	session = lf_script_m6_session(user_data, "lf.society.discover", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.discover", args, 0, &key, error))
		return FALSE;
	lf_building_directory_mark_discovered(lf_session_get_buildings(session), key);
	return TRUE;
}

static gboolean
host_society_discovered(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint key;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.discovered", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.discovered", args, 0, &key, error))
		return FALSE;
	lf_script_return_boolean(return_value,
		lf_building_directory_is_discovered(lf_session_get_buildings(session), key));
	return TRUE;
}

static gboolean
host_society_perform(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfBards *bards;
	gint roll;
	gint place;
	gint pay;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.society.perform", n_args, 2, 2, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.society.perform", args, 0, &roll, error) ||
	    !lf_script_m6_require_int("lf.society.perform", args, 1, &place, error))
		return FALSE;
	bards = lf_bards_get_for_session(session);
	if (bards == NULL) {
		lf_script_return_int(return_value, 0);
		return TRUE;
	}
	pay = lf_bards_perform(bards, place != 0, roll, error);
	if (error != NULL && *error != NULL)
		return FALSE;
	lf_script_return_int(return_value, pay);
	return TRUE;
}

static gboolean
host_society_bards_join(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfBards *bards;

	(void)scripting;
	(void)args;
	session = lf_script_m6_session(user_data, "lf.society.bards_join", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	bards = lf_bards_get_for_session(session);
	if (bards == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "bards: there is no guild");
		return FALSE;
	}
	if (!lf_bards_join(bards, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_society_bards_member(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfBards *bards;

	(void)scripting;
	(void)args;
	session = lf_script_m6_session(user_data, "lf.society.bards_member", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	bards = lf_bards_get_for_session(session);
	lf_script_return_boolean(return_value, bards != NULL && lf_bards_is_member(bards));
	return TRUE;
}

const LfHostFunction lf_script_api_society_functions[] = {
	{ "lf_society_faction", host_society_faction },
	{ "lf_society_faction_name", host_society_faction_name },
	{ "lf_society_reputation", host_society_reputation },
	{ "lf_society_change_reputation", host_society_change_reputation },
	{ "lf_society_is_member", host_society_is_member },
	{ "lf_society_rank", host_society_rank },
	{ "lf_society_join", host_society_join },
	{ "lf_society_building", host_society_building },
	{ "lf_society_building_name", host_society_building_name },
	{ "lf_society_set_reputation", host_society_set_reputation },
	{ "lf_society_guild_kind", host_society_guild_kind },
	{ "lf_society_title", host_society_title },
	{ "lf_society_leave", host_society_leave },
	{ "lf_society_can_join", host_society_can_join },
	{ "lf_society_check_service", host_society_check_service },
	{ "lf_society_power", host_society_power },
	{ "lf_society_legal", host_society_legal },
	{ "lf_society_building_open", host_society_building_open },
	{ "lf_society_building_locked", host_society_building_locked },
	{ "lf_society_discover", host_society_discover },
	{ "lf_society_discovered", host_society_discovered },
	{ "lf_society_crime_tally", host_society_crime_tally },
	{ "lf_society_perform", host_society_perform },
	{ "lf_society_bards_join", host_society_bards_join },
	{ "lf_society_bards_member", host_society_bards_member },
	{ NULL, NULL }
};

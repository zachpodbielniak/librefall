/*
 * lf-script-api-society.c - lf.society.*: factions, reputation, guilds and buildings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, created by the M6 contract
 * (U6.0) as thin wrappers over the C API; U6.2 (m6-society) owns it and adds
 * functions as its subsystem grows.  Until U6.2 (m6-society) lands, the C
 * functions are contract stubs (empty answers, or
 * LF_ERROR_NOT_IMPLEMENTED raised as script errors).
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
	if (info != NULL && info->name != NULL)
		lf_script_return_string(return_value, info->name);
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
	{ NULL, NULL }
};

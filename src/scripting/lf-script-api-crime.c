/*
 * lf-script-api-crime.c - lf.crime.*: crimes, legal reputation and the guards
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, created by the M6 contract
 * (U6.0) as thin wrappers over the C API; U6.6 (m6-crime) owns it and adds
 * functions as its subsystem grows.  Until U6.6 (m6-crime) lands, the C
 * functions are contract stubs (empty answers, or
 * LF_ERROR_NOT_IMPLEMENTED raised as script errors).
 *
 *   commit(crime[, witnessed]) -> true
 *                                    records a crime (LfCrime nick,
 *                                    witnessed by default)
 *   current() -> string              the pursued crime's nick ("none")
 *   legal_reputation([region]) -> int
 *   arrest() -> bool                 the guards take the player
 */

#include "librefall.h"
#include "scripting/lf-script-api-m6-private.h"

static gboolean
host_crime_commit(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint crime;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.crime.commit", n_args, 1, 2, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.crime.commit", LF_TYPE_CRIME, args, n_args, 0, LF_CRIME_NONE, &crime, error))
		return FALSE;
	lf_crime_system_commit(lf_session_get_crime(session), session, (LfCrime)crime, n_args < 2 || lf_script_value_is_truthy(&args[1]));
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_crime_current(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	session = lf_script_m6_session(user_data, "lf.crime.current", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_CRIME, (gint)lf_crime_system_get_crime(lf_session_get_crime(session))));
	return TRUE;
}

static gboolean
host_crime_legal_reputation(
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
	session = lf_script_m6_session(user_data, "lf.crime.legal_reputation", n_args, 0, 1, error);
	if (session == NULL)
		return FALSE;
	region = lf_script_m6_player_region(session);
	if (n_args > 0 && !lf_script_m6_require_int("lf.crime.legal_reputation", args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value, lf_crime_system_get_legal_reputation(lf_session_get_crime(session), region));
	return TRUE;
}

static gboolean
host_crime_arrest(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	session = lf_script_m6_session(user_data, "lf.crime.arrest", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	if (!lf_crime_system_arrest(lf_session_get_crime(session), session, error) && error != NULL && *error != NULL)
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

const LfHostFunction lf_script_api_crime_functions[] = {
	{ "lf_crime_commit", host_crime_commit },
	{ "lf_crime_current", host_crime_current },
	{ "lf_crime_legal_reputation", host_crime_legal_reputation },
	{ "lf_crime_arrest", host_crime_arrest },
	{ NULL, NULL }
};

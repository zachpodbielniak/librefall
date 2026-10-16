/*
 * lf-script-api-crime.c - lf.crime.*: crimes, legal reputation, the guards and the court
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, created by the M6 contract
 * (U6.0) as thin wrappers over the C API; U6.6 (m6-crime) owns it.
 * Regions default to the player's (lf_crime_get_player_region()).
 *
 *   commit(crime[, witnessed]) -> true
 *                                    records a crime (LfCrime nick,
 *                                    witnessed by default)
 *   current() -> string              the pursued crime's nick ("none")
 *   region() -> int                  the pursued crime's region, -1
 *   clear() -> true                  the pursuit ends
 *   legal_reputation([region]) -> int
 *   change_legal_reputation(delta[, region]) -> int
 *                                    the new reputation (reason "script")
 *   banished([region]) -> bool
 *   set_banished(banished[, region]) -> true
 *   in_town() -> bool                the player is in a town
 *   arrest() -> bool                 the guards take the player (false
 *                                    without a crime)
 *   arrested() -> bool               waiting for the court
 *   court([plea]) -> string          judges (plea nick, "guilty" by
 *                                    default) and serves the sentence;
 *                                    the punishment's nick
 *   reputation_loss(crime) -> int    the classic loss of a crime
 */

#include "librefall.h"
#include "scripting/lf-script-api-m6-private.h"

/* the region argument at @index, else the player's */
static gboolean
optional_region(
	const gchar   *name,
	LfSession     *session,
	const GValue  *args,
	guint          n_args,
	guint          index,
	gint          *out,
	GError       **error
){
	*out = lf_crime_get_player_region(session);
	if (n_args > index)
		return lf_script_m6_require_int(name, args, index, out, error);
	return TRUE;
}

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
host_crime_region(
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
	session = lf_script_m6_session(user_data, "lf.crime.region", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_crime_system_get_region(lf_session_get_crime(session)));
	return TRUE;
}

static gboolean
host_crime_clear(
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
	session = lf_script_m6_session(user_data, "lf.crime.clear", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_crime_system_clear_crime(lf_session_get_crime(session));
	lf_script_return_boolean(return_value, TRUE);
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
	if (!optional_region("lf.crime.legal_reputation", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value, lf_crime_system_get_legal_reputation(lf_session_get_crime(session), region));
	return TRUE;
}

static gboolean
host_crime_change_legal_reputation(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint delta;
	gint region;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.crime.change_legal_reputation", n_args, 1, 2, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_m6_require_int("lf.crime.change_legal_reputation", args, 0, &delta, error) ||
	    !optional_region("lf.crime.change_legal_reputation", session, args, n_args, 1, &region, error))
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_crime_system_change_legal_reputation(lf_session_get_crime(session), region, delta,
	                                                             "script"));
	return TRUE;
}

static gboolean
host_crime_banished(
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
	session = lf_script_m6_session(user_data, "lf.crime.banished", n_args, 0, 1, error);
	if (session == NULL)
		return FALSE;
	if (!optional_region("lf.crime.banished", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_crime_system_is_banished(lf_session_get_crime(session), region));
	return TRUE;
}

static gboolean
host_crime_set_banished(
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
	session = lf_script_m6_session(user_data, "lf.crime.set_banished", n_args, 1, 2, error);
	if (session == NULL)
		return FALSE;
	if (!optional_region("lf.crime.set_banished", session, args, n_args, 1, &region, error))
		return FALSE;
	lf_crime_system_set_banished(lf_session_get_crime(session), region, lf_script_value_is_truthy(&args[0]));
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_crime_in_town(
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
	session = lf_script_m6_session(user_data, "lf.crime.in_town", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_crime_is_player_in_town(session, TRUE, FALSE));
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
	gboolean arrested;

	(void)scripting;
	(void)args;
	session = lf_script_m6_session(user_data, "lf.crime.arrest", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	arrested = lf_crime_system_arrest(lf_session_get_crime(session), session, error);
	if (!arrested && error != NULL && *error != NULL)
		return FALSE;
	lf_script_return_boolean(return_value, arrested);
	return TRUE;
}

static gboolean
host_crime_arrested(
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
	session = lf_script_m6_session(user_data, "lf.crime.arrested", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_crime_system_is_arrested(lf_session_get_crime(session)));
	return TRUE;
}

static gboolean
host_crime_court(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSentence sentence;
	LfSession *session;
	gint plea;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.crime.court", n_args, 0, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.crime.court", LF_TYPE_COURT_PLEA, args, n_args, 0,
	                             LF_COURT_PLEA_GUILTY, &plea, error))
		return FALSE;
	if (!lf_court_sentence(session, (LfCourtPlea)plea, &sentence, error) ||
	    !lf_court_apply(session, &sentence, error))
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_PUNISHMENT, (gint)sentence.punishment));
	return TRUE;
}

static gboolean
host_crime_reputation_loss(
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
	session = lf_script_m6_session(user_data, "lf.crime.reputation_loss", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.crime.reputation_loss", LF_TYPE_CRIME, args, n_args, 0,
	                             LF_CRIME_NONE, &crime, error))
		return FALSE;
	lf_script_return_int(return_value, lf_crime_get_reputation_loss((LfCrime)crime));
	return TRUE;
}

const LfHostFunction lf_script_api_crime_functions[] = {
	{ "lf_crime_commit", host_crime_commit },
	{ "lf_crime_current", host_crime_current },
	{ "lf_crime_region", host_crime_region },
	{ "lf_crime_clear", host_crime_clear },
	{ "lf_crime_legal_reputation", host_crime_legal_reputation },
	{ "lf_crime_change_legal_reputation", host_crime_change_legal_reputation },
	{ "lf_crime_banished", host_crime_banished },
	{ "lf_crime_set_banished", host_crime_set_banished },
	{ "lf_crime_in_town", host_crime_in_town },
	{ "lf_crime_arrest", host_crime_arrest },
	{ "lf_crime_arrested", host_crime_arrested },
	{ "lf_crime_court", host_crime_court },
	{ "lf_crime_reputation_loss", host_crime_reputation_loss },
	{ NULL, NULL }
};

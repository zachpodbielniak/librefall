/*
 * lf-script-api-progression.c - lf.progression.*: skill tallies, levels, bonus points, encumbrance, fatigue, resting and loitering
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M4, U4.3), bound as the nested
 * table lf.progression and as the flat names lf_progression_*.  Every
 * function acts on the session the API learnt from world-ready (or the
 * mod host), through its #LfProgression and #LfRest:
 *
 *   level() -> int                  the player's level
 *   bonus_points() -> int           level-up attribute points pending
 *   spend(attribute, points) -> true
 *                                   spends pending points on one
 *                                   attribute (nick: "strength", ...)
 *   skill_uses(skill) -> int        uses tallied towards the skill's next
 *                                   point (nick: "long-blade", ...)
 *   tally(skill, uses) -> int       counts uses of a skill as play does
 *                                   (DFU TallySkill: lf_player_tally_skill());
 *                                   the skill's tally now (it rises at
 *                                   the next skill check)
 *   check_skills() -> bool          the skill check now; true on a level up
 *   encumbrance() -> number         carried weight / carrying capacity
 *   speed_scale() -> number         the motor's speed factor (1 free)
 *   fatigue() -> int                current fatigue in shown points
 *   rest(mode[, hours]) -> true     "until-healed", "for-hours", "loiter"
 *   resting() -> bool               a rest or loiter runs
 *   cancel_rest() -> true           stops it ("cancelled")
 *   hours_rested() -> int           hours the running (or last) rest passed
 *
 * Refusals (a dead player, enemies near, a vetoing rest-start handler,
 * bad nicks or hours) raise script errors carrying the GError message,
 * so pcall() sees them.  Resting runs while the session ticks: a script
 * starts the rest, then waits (lf.test.wait_frames, hooks) for rest-end.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the session's player, or LF_ERROR_UNSUPPORTED without one */
static LfPlayer *
require_player(
	gpointer      user_data,
	const gchar  *name,
	LfSession   **out_session,
	GError      **error
){
	LfSession *session;
	LfPlayer *player;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no player", name);
		return NULL;
	}
	if (out_session != NULL)
		*out_session = session;
	return player;
}

/* lf.progression.level() -> int */
static gboolean
host_progression_level(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayer *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.progression.level", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.progression.level", NULL, error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_entity_get_level(LF_ENTITY(player)));
	return TRUE;
}

/* lf.progression.bonus_points() -> int */
static gboolean
host_progression_bonus_points(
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
	if (!lf_script_check_arity("lf.progression.bonus_points", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data),
	                                        "lf.progression.bonus_points", error);
	if (session == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_progression_get_bonus_points(lf_session_get_progression(session)));
	return TRUE;
}

/* lf.progression.spend(attribute, points) -> true */
static gboolean
host_progression_spend(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	gint deltas[LF_ATTRIBUTE_COUNT] = { 0 };
	LfSession *session;
	const gchar *nick;
	gdouble points;
	gint attribute;

	(void)scripting;
	if (!lf_script_check_arity("lf.progression.spend", n_args, 2, 2, error))
		return FALSE;
	nick = lf_script_require_string("lf.progression.spend", args, 0, error);
	if (nick == NULL ||
	    !lf_script_require_number("lf.progression.spend", args, 1, &points, error))
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_ATTRIBUTE, nick, &attribute)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.progression.spend: unknown attribute \"%s\"", nick);
		return FALSE;
	}
	if (points < 0.0 || points > (gdouble)LF_FORMULAS_MAX_STAT_VALUE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.progression.spend: %g points out of range", points);
		return FALSE;
	}
	if (require_player(user_data, "lf.progression.spend", &session, error) == NULL)
		return FALSE;
	deltas[attribute] = (gint)points;
	if (!lf_progression_spend_bonus_points(lf_session_get_progression(session), deltas, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.progression.skill_uses(skill) -> int */
static gboolean
host_progression_skill_uses(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayer *player;
	const gchar *nick;
	gint skill;

	(void)scripting;
	if (!lf_script_check_arity("lf.progression.skill_uses", n_args, 1, 1, error))
		return FALSE;
	nick = lf_script_require_string("lf.progression.skill_uses", args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_SKILL, nick, &skill) || skill < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.progression.skill_uses: unknown skill \"%s\"", nick);
		return FALSE;
	}
	player = require_player(user_data, "lf.progression.skill_uses", NULL, error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_player_get_skill_uses(player, (LfSkill)skill));
	return TRUE;
}

/* the most uses one tally() call may add (LfPlayer clamps the tally) */
#define LF_SCRIPT_MAX_TALLY_USES (20000)

/*
 * lf.progression.tally(skill, uses) -> int
 * Counts @uses of @skill exactly as play does (combat, movement and
 * dodging all go through lf_player_tally_skill()); the skill rises at
 * the next skill check (every six game hours, after a rest, or
 * check_skills()), with the reflexes' scaling.  Returns the skill's
 * tally afterwards.  Mods use it for trainers and books; play tests use
 * it to reach a level up without hours of fighting.
 */
static gboolean
host_progression_tally(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfPlayer *player;
	const gchar *nick;
	gdouble uses;
	gint skill;

	(void)scripting;
	if (!lf_script_check_arity("lf.progression.tally", n_args, 2, 2, error))
		return FALSE;
	nick = lf_script_require_string("lf.progression.tally", args, 0, error);
	if (nick == NULL ||
	    !lf_script_require_number("lf.progression.tally", args, 1, &uses, error))
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_SKILL, nick, &skill) || skill < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.progression.tally: unknown skill \"%s\"", nick);
		return FALSE;
	}
	if (uses < 1.0 || uses > (gdouble)LF_SCRIPT_MAX_TALLY_USES) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.progression.tally: %g uses out of range (1 .. %d)",
		            uses, LF_SCRIPT_MAX_TALLY_USES);
		return FALSE;
	}
	player = require_player(user_data, "lf.progression.tally", &session, error);
	if (player == NULL)
		return FALSE;
	lf_player_tally_skill(player, (LfSkill)skill, (gint)uses);
	lf_script_return_int(return_value, lf_player_get_skill_uses(player, (LfSkill)skill));
	return TRUE;
}

/* lf.progression.check_skills() -> bool */
static gboolean
host_progression_check_skills(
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
	if (!lf_script_check_arity("lf.progression.check_skills", n_args, 0, 0, error))
		return FALSE;
	if (require_player(user_data, "lf.progression.check_skills", &session, error) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_progression_check_skills(lf_session_get_progression(session),
	                                                     lf_session_get_random(session)));
	return TRUE;
}

/* lf.progression.encumbrance() -> number */
static gboolean
host_progression_encumbrance(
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
	if (!lf_script_check_arity("lf.progression.encumbrance", n_args, 0, 0, error))
		return FALSE;
	if (require_player(user_data, "lf.progression.encumbrance", &session, error) == NULL)
		return FALSE;
	lf_script_return_double(return_value,
	                        lf_progression_get_encumbrance_ratio(lf_session_get_progression(session)));
	return TRUE;
}

/* lf.progression.speed_scale() -> number */
static gboolean
host_progression_speed_scale(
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
	if (!lf_script_check_arity("lf.progression.speed_scale", n_args, 0, 0, error))
		return FALSE;
	if (require_player(user_data, "lf.progression.speed_scale", &session, error) == NULL)
		return FALSE;
	lf_script_return_double(return_value,
	                        lf_progression_get_speed_scale(lf_session_get_progression(session)));
	return TRUE;
}

/* lf.progression.fatigue() -> int (shown points: classic units / 64) */
static gboolean
host_progression_fatigue(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfPlayer *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.progression.fatigue", n_args, 0, 0, error))
		return FALSE;
	player = require_player(user_data, "lf.progression.fatigue", NULL, error);
	if (player == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_entity_get_fatigue(LF_ENTITY(player)) / LF_FORMULAS_FATIGUE_MULTIPLIER);
	return TRUE;
}

/* lf.progression.rest(mode[, hours]) -> true */
static gboolean
host_progression_rest(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	const gchar *nick;
	gdouble hours;
	gint mode;

	(void)scripting;
	if (!lf_script_check_arity("lf.progression.rest", n_args, 1, 2, error))
		return FALSE;
	nick = lf_script_require_string("lf.progression.rest", args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_REST_MODE, nick, &mode)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.progression.rest: unknown mode \"%s\"", nick);
		return FALSE;
	}
	hours = 0.0;
	if (n_args > 1 && !lf_script_require_number("lf.progression.rest", args, 1, &hours, error))
		return FALSE;
	if (hours < -1.0 || hours > (gdouble)G_MAXINT16) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.progression.rest: %g hours out of range", hours);
		return FALSE;
	}
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.progression.rest",
	                                        error);
	if (session == NULL ||
	    !lf_rest_start(lf_session_get_rest(session), session, (LfRestMode)mode, (gint)hours, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.progression.resting() -> bool */
static gboolean
host_progression_resting(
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
	if (!lf_script_check_arity("lf.progression.resting", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.progression.resting",
	                                        error);
	if (session == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_rest_is_resting(lf_session_get_rest(session)));
	return TRUE;
}

/* lf.progression.cancel_rest() -> true */
static gboolean
host_progression_cancel_rest(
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
	if (!lf_script_check_arity("lf.progression.cancel_rest", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data),
	                                        "lf.progression.cancel_rest", error);
	if (session == NULL)
		return FALSE;
	lf_rest_cancel(lf_session_get_rest(session));
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.progression.hours_rested() -> int */
static gboolean
host_progression_hours_rested(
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
	if (!lf_script_check_arity("lf.progression.hours_rested", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data),
	                                        "lf.progression.hours_rested", error);
	if (session == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_rest_get_hours_passed(lf_session_get_rest(session)));
	return TRUE;
}

const LfHostFunction lf_script_api_progression_functions[] = {
	{ "lf_progression_level", host_progression_level },
	{ "lf_progression_bonus_points", host_progression_bonus_points },
	{ "lf_progression_spend", host_progression_spend },
	{ "lf_progression_skill_uses", host_progression_skill_uses },
	{ "lf_progression_tally", host_progression_tally },
	{ "lf_progression_check_skills", host_progression_check_skills },
	{ "lf_progression_encumbrance", host_progression_encumbrance },
	{ "lf_progression_speed_scale", host_progression_speed_scale },
	{ "lf_progression_fatigue", host_progression_fatigue },
	{ "lf_progression_rest", host_progression_rest },
	{ "lf_progression_resting", host_progression_resting },
	{ "lf_progression_cancel_rest", host_progression_cancel_rest },
	{ "lf_progression_hours_rested", host_progression_hours_rested },
	{ NULL, NULL }
};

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
 * M11 (U11.4): skills past 100, master perks, the leveling mode,
 * specialisations and signature spells (#LfMastery):
 *
 *   leveling() -> string            "classic" or "remastered"
 *   set_leveling(mode) -> true      the character's mode
 *   softcap() -> bool               career skills climb past 100
 *   base_skill(skill) -> int        the permanent value (to 200)
 *   set_base_skill(skill, value) -> int
 *                                   sets it (0 .. 200: trainers, tests);
 *                                   the value afterwards
 *   effective(value) -> int         what a permanent value counts as
 *   skill_progress(skill) -> number the banked part of the next point
 *                                   past 100 (0 .. 1)
 *   skill_gains() -> int            skill points gained since creation
 *   allowance(attribute) -> int     pending points the attribute may take
 *   master(skill) -> bool           its master perk works
 *   master_perk(skill) -> string    the perk's name, nil without one
 *   specialisation() -> string      "none", "destruction", ...
 *   specialise(school) -> true      chooses it, once
 *   perk_points() -> int            perk points earned
 *   perk_rank(perk) -> int          "economy", "potency", "studious",
 *                                   "archmage"
 *   buy_perk(perk) -> true          spends a point
 *   signature() -> string           the signature spell, nil for none
 *   set_signature(name) -> true     "" gives it up
 *   signature_level() -> int        1 .. 5, 0 without one
 *   signature_casts() -> int        casts towards the next level
 *   describe() -> string            the character's path in a few lines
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

/* --- M11 (U11.4): mastery --- */

/* the session's mastery, or LF_ERROR_UNSUPPORTED */
static LfMastery *
require_mastery(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfMastery *mastery;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	mastery = lf_mastery_get_for_session(session);
	if (mastery == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no mastery", name);
	return mastery;
}

/* a nick argument of @type, refused with the function's name */
static gboolean
require_nick(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GType          type,
	gint          *out,
	GError       **error
){
	const gchar *nick;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(type, nick, out) || (type == LF_TYPE_SKILL && *out < 0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown %s \"%s\"", name,
		            g_type_name(type), nick);
		return FALSE;
	}
	return TRUE;
}

#define MASTERY_HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

MASTERY_HOST(host_progression_leveling)
{
	LfMastery *mastery;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.progression.leveling", n_args, 0, 0, error) ||
	    (mastery = require_mastery(user_data, "lf.progression.leveling", error)) == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_LEVELING_MODE,
	                                                      (gint)lf_mastery_get_leveling(mastery)));
	return TRUE;
}

MASTERY_HOST(host_progression_set_leveling)
{
	LfMastery *mastery;
	gint mode;

	(void)scripting;
	if (!lf_script_check_arity("lf.progression.set_leveling", n_args, 1, 1, error) ||
	    !require_nick("lf.progression.set_leveling", args, 0, LF_TYPE_LEVELING_MODE, &mode, error) ||
	    (mastery = require_mastery(user_data, "lf.progression.set_leveling", error)) == NULL)
		return FALSE;
	lf_mastery_set_leveling(mastery, (LfLevelingMode)mode);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

MASTERY_HOST(host_progression_softcap)
{
	LfPlayer *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.progression.softcap", n_args, 0, 0, error) ||
	    (player = require_player(user_data, "lf.progression.softcap", NULL, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_player_get_softcap(player));
	return TRUE;
}

MASTERY_HOST(host_progression_base_skill)
{
	LfPlayer *player;
	gint skill;

	(void)scripting;
	if (!lf_script_check_arity("lf.progression.base_skill", n_args, 1, 1, error) ||
	    !require_nick("lf.progression.base_skill", args, 0, LF_TYPE_SKILL, &skill, error) ||
	    (player = require_player(user_data, "lf.progression.base_skill", NULL, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_entity_get_base_skill(LF_ENTITY(player), (LfSkill)skill));
	return TRUE;
}

MASTERY_HOST(host_progression_set_base_skill)
{
	LfPlayer *player;
	gdouble value;
	gint skill;

	(void)scripting;
	if (!lf_script_check_arity("lf.progression.set_base_skill", n_args, 2, 2, error) ||
	    !require_nick("lf.progression.set_base_skill", args, 0, LF_TYPE_SKILL, &skill, error) ||
	    !lf_script_require_number("lf.progression.set_base_skill", args, 1, &value, error))
		return FALSE;
	if (!(value >= 0.0 && value <= (gdouble)LF_SKILL_HARD_CAP)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.progression.set_base_skill: %g out of 0 .. %d", value, LF_SKILL_HARD_CAP);
		return FALSE;
	}
	if ((player = require_player(user_data, "lf.progression.set_base_skill", NULL, error)) == NULL)
		return FALSE;
	lf_entity_set_skill(LF_ENTITY(player), (LfSkill)skill, (gint)value);
	lf_script_return_int(return_value, lf_entity_get_base_skill(LF_ENTITY(player), (LfSkill)skill));
	return TRUE;
}

MASTERY_HOST(host_progression_effective)
{
	gdouble value;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.progression.effective", n_args, 1, 1, error) ||
	    !lf_script_require_number("lf.progression.effective", args, 0, &value, error))
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_skill_softcap_effective(CLAMP((gint)value, 0, LF_SKILL_HARD_CAP)));
	return TRUE;
}

MASTERY_HOST(host_progression_skill_progress)
{
	LfPlayer *player;
	gint skill;

	(void)scripting;
	if (!lf_script_check_arity("lf.progression.skill_progress", n_args, 1, 1, error) ||
	    !require_nick("lf.progression.skill_progress", args, 0, LF_TYPE_SKILL, &skill, error) ||
	    (player = require_player(user_data, "lf.progression.skill_progress", NULL, error)) == NULL)
		return FALSE;
	lf_script_return_double(return_value, lf_player_get_skill_progress(player, (LfSkill)skill));
	return TRUE;
}

MASTERY_HOST(host_progression_skill_gains)
{
	LfPlayer *player;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.progression.skill_gains", n_args, 0, 0, error) ||
	    (player = require_player(user_data, "lf.progression.skill_gains", NULL, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_player_get_skill_gains(player));
	return TRUE;
}

MASTERY_HOST(host_progression_allowance)
{
	LfSession *session;
	gint attribute;

	(void)scripting;
	if (!lf_script_check_arity("lf.progression.allowance", n_args, 1, 1, error) ||
	    !require_nick("lf.progression.allowance", args, 0, LF_TYPE_ATTRIBUTE, &attribute, error) ||
	    require_player(user_data, "lf.progression.allowance", &session, error) == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_progression_get_attribute_allowance(lf_session_get_progression(session),
	                                                            (LfAttribute)attribute));
	return TRUE;
}

MASTERY_HOST(host_progression_master)
{
	LfMastery *mastery;
	gint skill;

	(void)scripting;
	if (!lf_script_check_arity("lf.progression.master", n_args, 1, 1, error) ||
	    !require_nick("lf.progression.master", args, 0, LF_TYPE_SKILL, &skill, error) ||
	    (mastery = require_mastery(user_data, "lf.progression.master", error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_mastery_is_master(mastery, (LfSkill)skill) &&
	                         lf_master_perk_get_kind((LfSkill)skill) != LF_MASTER_PERK_KIND_NONE);
	return TRUE;
}

MASTERY_HOST(host_progression_master_perk)
{
	gint skill;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.progression.master_perk", n_args, 1, 1, error) ||
	    !require_nick("lf.progression.master_perk", args, 0, LF_TYPE_SKILL, &skill, error))
		return FALSE;
	lf_script_return_string(return_value, lf_master_perk_get_name((LfSkill)skill));
	return TRUE;
}

MASTERY_HOST(host_progression_specialisation)
{
	LfMastery *mastery;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.progression.specialisation", n_args, 0, 0, error) ||
	    (mastery = require_mastery(user_data, "lf.progression.specialisation", error)) == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_SPECIALISATION,
	                                        (gint)lf_mastery_get_specialisation(mastery)));
	return TRUE;
}

MASTERY_HOST(host_progression_specialise)
{
	LfMastery *mastery;
	gint school;

	(void)scripting;
	if (!lf_script_check_arity("lf.progression.specialise", n_args, 1, 1, error) ||
	    !require_nick("lf.progression.specialise", args, 0, LF_TYPE_SPECIALISATION, &school, error) ||
	    (mastery = require_mastery(user_data, "lf.progression.specialise", error)) == NULL ||
	    !lf_mastery_specialise(mastery, (LfSpecialisation)school, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

MASTERY_HOST(host_progression_perk_points)
{
	LfMastery *mastery;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.progression.perk_points", n_args, 0, 0, error) ||
	    (mastery = require_mastery(user_data, "lf.progression.perk_points", error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_mastery_get_perk_points(mastery));
	return TRUE;
}

MASTERY_HOST(host_progression_perk_rank)
{
	LfMastery *mastery;
	gint perk;

	(void)scripting;
	if (!lf_script_check_arity("lf.progression.perk_rank", n_args, 1, 1, error) ||
	    !require_nick("lf.progression.perk_rank", args, 0, LF_TYPE_ARCANE_PERK, &perk, error) ||
	    (mastery = require_mastery(user_data, "lf.progression.perk_rank", error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_mastery_get_perk_rank(mastery, (LfArcanePerk)perk));
	return TRUE;
}

MASTERY_HOST(host_progression_buy_perk)
{
	LfMastery *mastery;
	gint perk;

	(void)scripting;
	if (!lf_script_check_arity("lf.progression.buy_perk", n_args, 1, 1, error) ||
	    !require_nick("lf.progression.buy_perk", args, 0, LF_TYPE_ARCANE_PERK, &perk, error) ||
	    (mastery = require_mastery(user_data, "lf.progression.buy_perk", error)) == NULL ||
	    !lf_mastery_buy_perk(mastery, (LfArcanePerk)perk, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

MASTERY_HOST(host_progression_signature)
{
	LfMastery *mastery;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.progression.signature", n_args, 0, 0, error) ||
	    (mastery = require_mastery(user_data, "lf.progression.signature", error)) == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_mastery_get_signature(mastery));
	return TRUE;
}

MASTERY_HOST(host_progression_set_signature)
{
	LfMastery *mastery;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.progression.set_signature", n_args, 1, 1, error) ||
	    (name = lf_script_require_string("lf.progression.set_signature", args, 0, error)) == NULL ||
	    (mastery = require_mastery(user_data, "lf.progression.set_signature", error)) == NULL ||
	    !lf_mastery_set_signature(mastery, name, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

MASTERY_HOST(host_progression_signature_level)
{
	LfMastery *mastery;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.progression.signature_level", n_args, 0, 0, error) ||
	    (mastery = require_mastery(user_data, "lf.progression.signature_level", error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_mastery_get_signature_level(mastery));
	return TRUE;
}

MASTERY_HOST(host_progression_signature_casts)
{
	LfMastery *mastery;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.progression.signature_casts", n_args, 0, 0, error) ||
	    (mastery = require_mastery(user_data, "lf.progression.signature_casts", error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_mastery_get_signature_casts(mastery));
	return TRUE;
}

MASTERY_HOST(host_progression_describe)
{
	g_autofree gchar *text = NULL;
	LfMastery *mastery;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.progression.describe", n_args, 0, 0, error) ||
	    (mastery = require_mastery(user_data, "lf.progression.describe", error)) == NULL)
		return FALSE;
	text = lf_mastery_describe(mastery);
	lf_script_return_string(return_value, text);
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
	/* M11 (U11.4) */
	{ "lf_progression_leveling", host_progression_leveling },
	{ "lf_progression_set_leveling", host_progression_set_leveling },
	{ "lf_progression_softcap", host_progression_softcap },
	{ "lf_progression_base_skill", host_progression_base_skill },
	{ "lf_progression_set_base_skill", host_progression_set_base_skill },
	{ "lf_progression_effective", host_progression_effective },
	{ "lf_progression_skill_progress", host_progression_skill_progress },
	{ "lf_progression_skill_gains", host_progression_skill_gains },
	{ "lf_progression_allowance", host_progression_allowance },
	{ "lf_progression_master", host_progression_master },
	{ "lf_progression_master_perk", host_progression_master_perk },
	{ "lf_progression_specialisation", host_progression_specialisation },
	{ "lf_progression_specialise", host_progression_specialise },
	{ "lf_progression_perk_points", host_progression_perk_points },
	{ "lf_progression_perk_rank", host_progression_perk_rank },
	{ "lf_progression_buy_perk", host_progression_buy_perk },
	{ "lf_progression_signature", host_progression_signature },
	{ "lf_progression_set_signature", host_progression_set_signature },
	{ "lf_progression_signature_level", host_progression_signature_level },
	{ "lf_progression_signature_casts", host_progression_signature_casts },
	{ "lf_progression_describe", host_progression_describe },
	{ NULL, NULL }
};

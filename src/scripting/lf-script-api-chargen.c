/*
 * lf-script-api-chargen.c - lf.chargen.*: character creation driven by scripts and play tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M4, U4.2), bound as the nested
 * table lf.chargen and as the flat names lf_chargen_*.  begin() makes a
 * headless LfChargen for the API's session (held on the LfScriptApi);
 * the other functions call its step functions, so scripts follow the
 * same rules as the windows.  In a windowed run whose front end shows
 * character creation, begin() takes the front end's own LfChargen
 * instead: the creation windows follow every step a script makes (a
 * window test photographs them), and accepting the summary starts the
 * game through the front end, as the window's button does:
 *
 *   begin() -> step                     a new creation (data loaded)
 *   step() -> nick                      "race", "gender", ..., "done"
 *   race(nick) / gender(nick)           "breton" .. "argonian"; "male", "female"
 *   class_method(generate)              true: the questionnaire
 *   answer_class(n)                     0, 1, 2 or "a", "b", "c"
 *   suggested_class() -> name|nil       the questionnaire's class waiting
 *                                       for Yes / No
 *   confirm_class(yes)                  true takes it, false: the list
 *   class(index_or_name)                0 .. 17, a class name, -1 custom
 *   custom_class(name, skills, hp[, advantages[, reputation]])
 *                                       skills: 12 skill nicks "a,b,..."
 *                                       (3 primary, 3 major, 6 minor);
 *                                       advantages: "acute-hearing,
 *                                       resistance:fire"; reputation: five
 *                                       numbers (commoners .. underworld)
 *   biography_method(by_hand)           false: random answers
 *   answer_biography(n)                 0 .. or "a" ..
 *   question() -> n                     the class or biography question
 *   random_name() -> name|nil           NAMEGEN
 *   name(text) / face(n)                the name and face steps
 *   reroll()                            the attribute roll
 *   add_attribute(nick, points)         bonus attribute points
 *   add_skill(nick, points)             bonus skill points
 *   attribute(nick) / skill(nick)       the document's working values
 *   biography_skill(nick)               the biography answers' skill effect
 *   bonus_points() -> n                 attribute bonus points left
 *   reflexes(nick)                      "very-high" .. "very-low"
 *   path(leveling[, school]) -> step    M11 U11.4: the path page's choices
 *                                       ("classic"/"remastered", a school
 *                                       or "none"), at the reflexes or the
 *                                       summary
 *   next() / accept() / back()          the step buttons
 *   random() -> name                    start.skip-chargen's character
 *   start() -> true                     lf_new_game_start() with it; for
 *                                       the front end's creation, true
 *                                       once accepting started the game
 *
 * Refused choices raise script errors with the GError message (pcall()
 * sees them).  Functions other than begin() need a creation begun.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "ui/windows/chargen/lf-chargen-private.h"

#include <string.h>

/* where the creation hangs on the LfScriptApi */
#define CHARGEN_KEY "lf-script-chargen"
/* set (to the front end, weakly) when begin() took the front end's creation */
#define CHARGEN_FRONT_END_KEY "lf-script-chargen-front-end"

/* the creation begin() made, or an error */
static LfChargen *
require_chargen(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfChargen *chargen;

	chargen = (LfChargen *)g_object_get_data(G_OBJECT(user_data), CHARGEN_KEY);
	if (chargen == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: call lf.chargen.begin() first",
		            name);
	return chargen;
}

/* an enum argument given by nick */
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
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown name '%s'", name, nick);
		return FALSE;
	}
	return TRUE;
}

/* an answer: a number from 0, or a letter from "a" */
static gboolean
require_answer(
	const gchar   *name,
	const GValue  *args,
	guint         *out,
	GError       **error
){
	const gchar *text;
	gint64 number;

	text = lf_script_value_get_string(&args[0]);
	if (text != NULL && strlen(text) == 1 && g_ascii_isalpha(text[0])) {
		*out = (guint)(g_ascii_tolower(text[0]) - 'a');
		return TRUE;
	}
	if (!lf_script_value_get_int64(&args[0], &number) || number < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: the answer is a number from 0 or a letter", name);
		return FALSE;
	}
	*out = (guint)number;
	return TRUE;
}

/* the step nick as the return value */
static void
return_step(
	GValue    *out,
	LfChargen *chargen
){
	lf_script_return_string(out, lf_enum_to_nick(LF_TYPE_CHARGEN_STEP,
	                                              (gint)lf_chargen_get_step(chargen)));
}

/* lf.chargen.begin() -> step */
static gboolean
host_chargen_begin(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfChargen) chargen = NULL;
	LfScriptApi *api;
	LfFrontEnd *front_end;
	LfSession *session;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.chargen.begin", n_args, 0, 0, error))
		return FALSE;
	api = LF_SCRIPT_API(user_data);
	session = lf_script_api_require_session(api, "lf.chargen.begin", error);
	if (session == NULL)
		return FALSE;

	/* --- a front end showing its creation windows: drive that one --- */
	front_end = api->game != NULL ? lf_game_get_front_end(api->game) : NULL;
	if (front_end != NULL &&
	    lf_front_end_get_stage(front_end) == LF_FRONT_END_STAGE_CHARGEN &&
	    lf_front_end_get_chargen(front_end) != NULL) {
		chargen = (LfChargen *)g_object_ref(lf_front_end_get_chargen(front_end));
		g_object_set_data(G_OBJECT(user_data), CHARGEN_FRONT_END_KEY, front_end);
	} else {
		/* --- otherwise a creation of the script's own --- */
		chargen = lf_chargen_new(session);
		if (!lf_chargen_load_data(chargen, error))
			return FALSE;
		g_object_set_data(G_OBJECT(user_data), CHARGEN_FRONT_END_KEY, NULL);
	}
	g_object_set_data_full(G_OBJECT(user_data), CHARGEN_KEY, g_object_ref(chargen),
	                       g_object_unref);
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.step() -> nick */
static gboolean
host_chargen_step(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.chargen.step", n_args, 0, 0, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.step", error);
	if (chargen == NULL)
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.race(nick) -> step */
static gboolean
host_chargen_race(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	gint race;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.race", n_args, 1, 1, error) ||
	    !require_nick("lf.chargen.race", LF_TYPE_RACE, args, 0, &race, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.race", error);
	if (chargen == NULL || !lf_chargen_select_race(chargen, (LfRace)race, error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.gender(nick) -> step */
static gboolean
host_chargen_gender(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	gint gender;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.gender", n_args, 1, 1, error) ||
	    !require_nick("lf.chargen.gender", LF_TYPE_MOBILE_GENDER, args, 0, &gender, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.gender", error);
	if (chargen == NULL || !lf_chargen_select_gender(chargen, (LfMobileGender)gender, error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.class_method(generate) -> step */
static gboolean
host_chargen_class_method(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.class_method", n_args, 1, 1, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.class_method", error);
	if (chargen == NULL ||
	    !lf_chargen_choose_class_method(chargen, lf_script_value_is_truthy(&args[0]), error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.answer_class(n) -> step */
static gboolean
host_chargen_answer_class(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	guint answer;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.answer_class", n_args, 1, 1, error) ||
	    !require_answer("lf.chargen.answer_class", args, &answer, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.answer_class", error);
	if (chargen == NULL || !lf_chargen_answer_class_question(chargen, answer, error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.suggested_class() -> name|nil */
static gboolean
host_chargen_suggested_class(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	GPtrArray *classes;
	gint index;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.chargen.suggested_class", n_args, 0, 0, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.suggested_class", error);
	if (chargen == NULL)
		return FALSE;
	index = lf_chargen_get_suggested_class(chargen);
	classes = lf_chargen_get_classes(chargen);
	if (index >= 0 && classes != NULL && (guint)index < classes->len &&
	    g_ptr_array_index(classes, index) != NULL)
		lf_script_return_string(return_value,
		                        ((LfCareer *)g_ptr_array_index(classes, index))->name);
	return TRUE;
}

/* lf.chargen.confirm_class(yes) -> step */
static gboolean
host_chargen_confirm_class(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.confirm_class", n_args, 1, 1, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.confirm_class", error);
	if (chargen == NULL ||
	    !lf_chargen_confirm_suggested_class(chargen, lf_script_value_is_truthy(&args[0]), error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.class(index_or_name) -> step */
static gboolean
host_chargen_class(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	const gchar *name;
	gint64 index;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.class", n_args, 1, 1, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.class", error);
	if (chargen == NULL)
		return FALSE;
	name = lf_script_value_get_string(&args[0]);
	if (name != NULL) {
		index = lf_class_file_find_class(lf_chargen_get_classes(chargen), name);
		if (index < 0 && g_ascii_strcasecmp(name, "custom") == 0)
			index = -1;
		else if (index < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.chargen.class: no class '%s'",
			            name);
			return FALSE;
		}
	} else if (!lf_script_value_get_int64(&args[0], &index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.chargen.class: a class number or name");
		return FALSE;
	}
	if (!lf_chargen_select_class(chargen, (gint)index, error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* fills a custom class's twelve skills from "nick,nick,..." */
static gboolean
parse_skills(
	LfCareer     *career,
	const gchar  *text,
	GError      **error
){
	g_auto(GStrv) nicks = NULL;
	guint i;

	nicks = g_strsplit(text, ",", -1);
	if (g_strv_length(nicks) != 12) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.chargen.custom_class: 12 skills (3 primary, 3 major, 6 minor)");
		return FALSE;
	}
	for (i = 0; i < 12; i++) {
		gint skill;

		if (!lf_enum_from_nick(LF_TYPE_SKILL, g_strstrip(nicks[i]), &skill)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "lf.chargen.custom_class: unknown skill '%s'", nicks[i]);
			return FALSE;
		}
		if (i < 3)
			career->primary_skills[i] = (LfSkill)skill;
		else if (i < 6)
			career->major_skills[i - 3] = (LfSkill)skill;
		else
			career->minor_skills[i - 6] = (LfSkill)skill;
	}
	return TRUE;
}

/* applies "acute-hearing,resistance:fire" through the advantage rules */
static gboolean
parse_advantages(
	LfCareer     *career,
	const gchar  *text,
	GError      **error
){
	g_auto(GStrv) parts = NULL;
	g_autoptr(GArray) list = NULL;
	guint i;

	list = g_array_new(FALSE, FALSE, sizeof(LfChargenAdvantage));
	parts = g_strsplit(text, ",", -1);
	for (i = 0; parts[i] != NULL; i++) {
		LfChargenAdvantage entry;

		if (g_strstrip(parts[i])[0] == '\0')
			continue;
		if (!lf_chargen_advantage_parse(parts[i], &entry)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "lf.chargen.custom_class: unknown advantage '%s'", parts[i]);
			return FALSE;
		}
		if (!lf_chargen_advantage_can_add((const LfChargenAdvantage *)(gpointer)list->data,
		                                  list->len, &entry, error))
			return FALSE;
		g_array_append_val(list, entry);
		lf_chargen_advantage_apply(career, &entry);
	}
	return TRUE;
}

/* lf.chargen.custom_class(name, skills, hp[, advantages[, reputation]]) -> step */
static gboolean
host_chargen_custom_class(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfCareer) career = NULL;
	LfChargen *chargen;
	const gchar *name;
	const gchar *skills;
	gint reputation[LF_SOCIAL_GROUP_COUNT];
	gdouble hp;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.custom_class", n_args, 3, 5, error))
		return FALSE;
	name = lf_script_require_string("lf.chargen.custom_class", args, 0, error);
	skills = name != NULL ? lf_script_require_string("lf.chargen.custom_class", args, 1, error)
	                      : NULL;
	if (skills == NULL || !lf_script_require_number("lf.chargen.custom_class", args, 2, &hp, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.custom_class", error);
	if (chargen == NULL)
		return FALSE;

	career = lf_chargen_custom_career_new();
	g_free(career->name);
	career->name = g_strdup(name);
	career->hit_points_per_level = (gint)hp;
	if (!parse_skills(career, skills, error))
		return FALSE;
	if (n_args > 3 && lf_script_value_get_string(&args[3]) != NULL &&
	    !parse_advantages(career, lf_script_value_get_string(&args[3]), error))
		return FALSE;
	memset(reputation, 0, sizeof(reputation));
	if (n_args > 4 && lf_script_value_get_string(&args[4]) != NULL) {
		g_auto(GStrv) values = NULL;
		guint i;

		values = g_strsplit(lf_script_value_get_string(&args[4]), ",", -1);
		for (i = 0; values[i] != NULL && i < LF_SOCIAL_GROUP_COUNT; i++)
			reputation[i] = (gint)g_ascii_strtoll(g_strstrip(values[i]), NULL, 10);
	}
	if (!lf_chargen_set_custom_class(chargen, career, reputation, error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.biography_method(by_hand) -> step */
static gboolean
host_chargen_biography_method(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.biography_method", n_args, 1, 1, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.biography_method", error);
	if (chargen == NULL ||
	    !lf_chargen_choose_biography_method(chargen, lf_script_value_is_truthy(&args[0]), error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.answer_biography(n) -> step */
static gboolean
host_chargen_answer_biography(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	guint answer;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.answer_biography", n_args, 1, 1, error) ||
	    !require_answer("lf.chargen.answer_biography", args, &answer, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.answer_biography", error);
	if (chargen == NULL || !lf_chargen_answer_biography_question(chargen, answer, error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.question() -> the class or biography question being asked */
static gboolean
host_chargen_question(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.chargen.question", n_args, 0, 0, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.question", error);
	if (chargen == NULL)
		return FALSE;
	if (lf_chargen_get_step(chargen) == LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS)
		lf_script_return_int(return_value, lf_chargen_get_biography_question(chargen));
	else
		lf_script_return_int(return_value, lf_chargen_get_class_question(chargen));
	return TRUE;
}

/* lf.chargen.random_name() -> name or nil */
static gboolean
host_chargen_random_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *name = NULL;
	LfChargen *chargen;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.chargen.random_name", n_args, 0, 0, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.random_name", error);
	if (chargen == NULL)
		return FALSE;
	name = lf_chargen_random_name(chargen);
	lf_script_return_string(return_value, name);
	return TRUE;
}

/* lf.chargen.name(text) -> step */
static gboolean
host_chargen_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.name", n_args, 1, 1, error))
		return FALSE;
	name = lf_script_require_string("lf.chargen.name", args, 0, error);
	if (name == NULL)
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.name", error);
	if (chargen == NULL || !lf_chargen_set_name(chargen, name, error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.face(n) -> step */
static gboolean
host_chargen_face(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	gdouble face;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.face", n_args, 1, 1, error) ||
	    !lf_script_require_number("lf.chargen.face", args, 0, &face, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.face", error);
	if (chargen == NULL || !lf_chargen_set_face(chargen, (gint)face, error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.reroll() -> bonus points */
static gboolean
host_chargen_reroll(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.chargen.reroll", n_args, 0, 0, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.reroll", error);
	if (chargen == NULL || !lf_chargen_reroll_attributes(chargen, error))
		return FALSE;
	lf_script_return_int(return_value, lf_chargen_get_document(chargen)->bonus_attribute_points);
	return TRUE;
}

/* lf.chargen.add_attribute(nick, points) -> the attribute's value */
static gboolean
host_chargen_add_attribute(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	gint attribute;
	gdouble points;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.add_attribute", n_args, 2, 2, error) ||
	    !require_nick("lf.chargen.add_attribute", LF_TYPE_ATTRIBUTE, args, 0, &attribute, error) ||
	    !lf_script_require_number("lf.chargen.add_attribute", args, 1, &points, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.add_attribute", error);
	if (chargen == NULL ||
	    !lf_chargen_add_attribute_points(chargen, (LfAttribute)attribute, (gint)points, error))
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_chargen_get_document(chargen)->working_attributes[attribute]);
	return TRUE;
}

/* lf.chargen.add_skill(nick, points) -> the skill's value */
static gboolean
host_chargen_add_skill(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	gint skill;
	gdouble points;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.add_skill", n_args, 2, 2, error) ||
	    !require_nick("lf.chargen.add_skill", LF_TYPE_SKILL, args, 0, &skill, error) ||
	    !lf_script_require_number("lf.chargen.add_skill", args, 1, &points, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.add_skill", error);
	if (chargen == NULL || !lf_chargen_add_skill_points(chargen, (LfSkill)skill, (gint)points, error))
		return FALSE;
	lf_script_return_int(return_value, lf_chargen_get_document(chargen)->working_skills[skill]);
	return TRUE;
}

/* lf.chargen.attribute(nick) -> the document's working attribute */
static gboolean
host_chargen_attribute(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	gint attribute;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.attribute", n_args, 1, 1, error) ||
	    !require_nick("lf.chargen.attribute", LF_TYPE_ATTRIBUTE, args, 0, &attribute, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.attribute", error);
	if (chargen == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_chargen_get_document(chargen)->working_attributes[attribute]);
	return TRUE;
}

/*
 * lf.chargen.skill(nick) -> the document's working skill (any skill,
 * read only: the rolled value plus the bonus points spent, without the
 * biography's skill effects, which the new game applies to the player)
 */
static gboolean
host_chargen_skill(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	gint skill;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.skill", n_args, 1, 1, error) ||
	    !require_nick("lf.chargen.skill", LF_TYPE_SKILL, args, 0, &skill, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.skill", error);
	if (chargen == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_chargen_get_document(chargen)->working_skills[skill]);
	return TRUE;
}

/*
 * lf.chargen.biography_skill(nick) -> the summed skill effects of the
 * biography answers given so far for one skill (DFU
 * BiogFile.GetSkillEffects; the bonus skill and summary windows show
 * them on top of the document's value, the new game adds them)
 */
static gboolean
host_chargen_biography_skill(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	gint skill;
	gint effects[LF_SKILL_COUNT];

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.biography_skill", n_args, 1, 1, error) ||
	    !require_nick("lf.chargen.biography_skill", LF_TYPE_SKILL, args, 0, &skill, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.biography_skill", error);
	if (chargen == NULL)
		return FALSE;
	lf_character_document_skill_effects(lf_chargen_get_document(chargen), effects);
	lf_script_return_int(return_value, effects[skill]);
	return TRUE;
}

/* lf.chargen.bonus_points() -> attribute bonus points left */
static gboolean
host_chargen_bonus_points(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.chargen.bonus_points", n_args, 0, 0, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.bonus_points", error);
	if (chargen == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_chargen_get_document(chargen)->bonus_attribute_points);
	return TRUE;
}

/* lf.chargen.reflexes(nick) -> step */
static gboolean
host_chargen_reflexes(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	gint reflexes;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.reflexes", n_args, 1, 1, error) ||
	    !require_nick("lf.chargen.reflexes", LF_TYPE_REFLEXES, args, 0, &reflexes, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.reflexes", error);
	if (chargen == NULL || !lf_chargen_select_reflexes(chargen, (LfReflexes)reflexes, error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.path(leveling[, school]) -> step (M11 U11.4) */
static gboolean
host_chargen_path(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	gint leveling;
	gint school;

	(void)scripting;
	if (!lf_script_check_arity("lf.chargen.path", n_args, 1, 2, error) ||
	    !require_nick("lf.chargen.path", LF_TYPE_LEVELING_MODE, args, 0, &leveling, error) ||
	    !lf_script_optional_nick("lf.chargen.path", LF_TYPE_SPECIALISATION, args, n_args, 1,
	                             LF_SPECIALISATION_NONE, &school, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.path", error);
	if (chargen == NULL || !lf_chargen_set_path(chargen, (LfLevelingMode)leveling,
	                                            (LfSpecialisation)school, error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.next() / accept() -> step */
static gboolean
host_chargen_next(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.chargen.next", n_args, 0, 0, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.next", error);
	if (chargen == NULL || !lf_chargen_next(chargen, error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

static gboolean
host_chargen_accept(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.chargen.accept", n_args, 0, 0, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.accept", error);
	if (chargen == NULL || !lf_chargen_accept(chargen, error))
		return FALSE;
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.back() -> step (at the race step it cancels: still "race") */
static gboolean
host_chargen_back(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.chargen.back", n_args, 0, 0, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.back", error);
	if (chargen == NULL)
		return FALSE;
	lf_chargen_back(chargen);
	return_step(return_value, chargen);
	return TRUE;
}

/* lf.chargen.random() -> name (begins a creation when none was begun) */
static gboolean
host_chargen_random(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfChargen *chargen;
	LfCharacterDocument *document;

	(void)args;
	if (!lf_script_check_arity("lf.chargen.random", n_args, 0, 0, error))
		return FALSE;
	chargen = (LfChargen *)g_object_get_data(G_OBJECT(user_data), CHARGEN_KEY);
	if (chargen == NULL) {
		GValue ignored = G_VALUE_INIT;

		if (!host_chargen_begin(scripting, 0, NULL, &ignored, user_data, error))
			return FALSE;
		if (G_IS_VALUE(&ignored))
			g_value_unset(&ignored);
		chargen = require_chargen(user_data, "lf.chargen.random", error);
	}
	document = lf_chargen_roll_random(chargen, error);
	if (document == NULL)
		return FALSE;
	lf_script_return_string(return_value, document->name);
	return TRUE;
}

/* lf.chargen.start() -> true: a new game with the finished character */
static gboolean
host_chargen_start(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfNewGameOptions) options = NULL;
	LfScriptApi *api;
	LfFrontEnd *front_end;
	LfChargen *chargen;
	LfSession *session;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.chargen.start", n_args, 0, 0, error))
		return FALSE;
	chargen = require_chargen(user_data, "lf.chargen.start", error);
	if (chargen == NULL)
		return FALSE;
	if (lf_chargen_get_step(chargen) != LF_CHARGEN_STEP_DONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.chargen.start: the character is not finished (accept() or random())");
		return FALSE;
	}

	/*
	 * the front end's creation: LfChargen::finished already started the
	 * game through the front end (a second start would begin another);
	 * the front end's own failure message explains a game that did not
	 */
	api = LF_SCRIPT_API(user_data);
	front_end = (LfFrontEnd *)g_object_get_data(G_OBJECT(user_data), CHARGEN_FRONT_END_KEY);
	if (front_end != NULL) {
		const gchar *message;

		/* the pointer is only compared until the game shows it is alive */
		if (api->game == NULL || lf_game_get_front_end(api->game) != front_end) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "lf.chargen.start: the front end of this creation is gone");
			return FALSE;
		}
		if (lf_front_end_get_stage(front_end) != LF_FRONT_END_STAGE_GAME) {
			message = lf_front_end_get_message(front_end);
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "lf.chargen.start: the front end did not start the game%s%s",
			            message != NULL ? ": " : "", message != NULL ? message : "");
			return FALSE;
		}
		lf_script_return_boolean(return_value, TRUE);
		return TRUE;
	}
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.chargen.start", error);
	if (session == NULL)
		return FALSE;
	options = lf_new_game_options_new_from_config(lf_session_get_config(session));
	lf_new_game_options_set_character(options, lf_chargen_get_document(chargen));
	if (!lf_new_game_start(session, options, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

const LfHostFunction lf_script_api_chargen_functions[] = {
	{ "lf_chargen_begin", host_chargen_begin },
	{ "lf_chargen_step", host_chargen_step },
	{ "lf_chargen_race", host_chargen_race },
	{ "lf_chargen_gender", host_chargen_gender },
	{ "lf_chargen_class_method", host_chargen_class_method },
	{ "lf_chargen_answer_class", host_chargen_answer_class },
	{ "lf_chargen_suggested_class", host_chargen_suggested_class },
	{ "lf_chargen_confirm_class", host_chargen_confirm_class },
	{ "lf_chargen_class", host_chargen_class },
	{ "lf_chargen_custom_class", host_chargen_custom_class },
	{ "lf_chargen_biography_method", host_chargen_biography_method },
	{ "lf_chargen_answer_biography", host_chargen_answer_biography },
	{ "lf_chargen_question", host_chargen_question },
	{ "lf_chargen_random_name", host_chargen_random_name },
	{ "lf_chargen_name", host_chargen_name },
	{ "lf_chargen_face", host_chargen_face },
	{ "lf_chargen_reroll", host_chargen_reroll },
	{ "lf_chargen_add_attribute", host_chargen_add_attribute },
	{ "lf_chargen_add_skill", host_chargen_add_skill },
	{ "lf_chargen_attribute", host_chargen_attribute },
	{ "lf_chargen_skill", host_chargen_skill },
	{ "lf_chargen_biography_skill", host_chargen_biography_skill },
	{ "lf_chargen_bonus_points", host_chargen_bonus_points },
	{ "lf_chargen_reflexes", host_chargen_reflexes },
	{ "lf_chargen_next", host_chargen_next },
	{ "lf_chargen_accept", host_chargen_accept },
	{ "lf_chargen_back", host_chargen_back },
	{ "lf_chargen_random", host_chargen_random },
	{ "lf_chargen_start", host_chargen_start },
	/* M11 (U11.4) */
	{ "lf_chargen_path", host_chargen_path },
	{ NULL, NULL }
};

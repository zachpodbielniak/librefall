/*
 * lf-script-api-achievements.c - lf.achievements.*: the achievements
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 unit U8.5) over the
 * session's #LfAchievements (docs/achievements/achievements.org).  Mods
 * add achievements under their own id (removed, their progress kept,
 * when the mod unloads).  Lists are comma-separated strings.
 *
 *   list([category]) -> string        ids in catalogue order
 *   categories() -> string            category ids
 *   category_name(id) -> string
 *   name(id) / description(id) / category(id) / scope(id) / owner(id)
 *   points(id) -> int
 *   hidden(id) / unlocked(id) -> bool
 *   fraction(id) -> number            0 .. 1
 *   describe(id) -> string            the criteria and their progress
 *   criteria(id) -> string            criterion ids
 *   current(id, criterion) / target(id, criterion) -> int
 *   progress(id, criterion[, n]) -> bool   adds n (1)
 *   unlock(id) -> bool
 *   register(id, name, description, category, points[, scope[, count]])
 *                                     -> bool: an achievement of this
 *                                     script's owner; with count, one
 *                                     criterion "progress" of that target
 *   register_yaml(text) -> int        a catalogue file's text
 *   add_category(id, name) -> bool
 *   earned([category]) / total([category]) -> int   unlocked / all
 *   score([category]) -> string       "earned,total" points
 *   toast() -> string                 the toast showing ("" none)
 *   enabled() -> bool                 achievements.enabled
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* the session's achievements (after an arity check), or an error */
static LfAchievements *
require_achievements(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfAchievements *achievements;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	achievements = lf_achievements_get_for_session(session);
	if (achievements == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: this game has no achievements", name);
	return achievements;
}

/* an achievement id argument that exists */
static LrgAchievement *
require_achievement(
	LfAchievements  *achievements,
	const gchar     *name,
	const GValue    *args,
	guint            index,
	GError         **error
){
	const gchar *id;
	LrgAchievement *achievement;

	id = lf_script_require_string(name, args, index, error);
	if (id == NULL)
		return NULL;
	achievement = lf_achievements_get(achievements, id);
	if (achievement == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no achievement '%s'", name, id);
	return achievement;
}

/* the optional category argument at @index */
static const gchar *
optional_category(
	const GValue *args,
	guint         n_args,
	guint         index
){
	return n_args > index ? lf_script_value_get_string(&args[index]) : NULL;
}

/* lf.achievements.list([category]) -> string */
static gboolean
host_list(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) list = NULL;
	LfAchievements *achievements;
	GString *text;
	guint i;

	(void)scripting;
	achievements = require_achievements(user_data, "lf.achievements.list", n_args, 0, 1, error);
	if (achievements == NULL)
		return FALSE;
	list = lrg_achievement_manager_list(lf_achievements_get_manager(achievements),
	                                    optional_category(args, n_args, 0));
	text = g_string_new(NULL);
	for (i = 0; i < list->len; i++)
		g_string_append_printf(text, "%s%s", i > 0 ? "," : "",
		                       lrg_achievement_get_id((LrgAchievement *)g_ptr_array_index(list, i)));
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* lf.achievements.categories() -> string */
static gboolean
host_categories(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) ids = NULL;
	g_autofree gchar *text = NULL;
	LfAchievements *achievements;

	(void)scripting;
	(void)args;
	achievements = require_achievements(user_data, "lf.achievements.categories", n_args, 0, 0, error);
	if (achievements == NULL)
		return FALSE;
	ids = lf_achievements_get_categories(achievements);
	text = g_strjoinv(",", ids);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.achievements.category_name(id) -> string */
static gboolean
host_category_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAchievements *achievements;
	const gchar *id;

	(void)scripting;
	achievements = require_achievements(user_data, "lf.achievements.category_name", n_args, 1, 1, error);
	if (achievements == NULL)
		return FALSE;
	id = lf_script_require_string("lf.achievements.category_name", args, 0, error);
	if (id == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_achievements_get_category_name(achievements, id));
	return TRUE;
}

/* the one-achievement string queries: name, description, category, scope, owner */
static gboolean
string_query(
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAchievements *achievements;
	LrgAchievement *a;
	const gchar *member;

	achievements = require_achievements(user_data, name, n_args, 1, 1, error);
	a = achievements != NULL ? require_achievement(achievements, name, args, 0, error) : NULL;
	if (a == NULL)
		return FALSE;
	member = strrchr(name, '.') + 1;
	if (g_strcmp0(member, "name") == 0)
		lf_script_return_string(return_value, lrg_achievement_get_name(a));
	else if (g_strcmp0(member, "description") == 0)
		lf_script_return_string(return_value, lrg_achievement_get_description(a) != NULL ?
		                        lrg_achievement_get_description(a) : "");
	else if (g_strcmp0(member, "category") == 0)
		lf_script_return_string(return_value, lrg_achievement_get_category(a) != NULL ?
		                        lrg_achievement_get_category(a) : "");
	else if (g_strcmp0(member, "scope") == 0)
		lf_script_return_string(return_value, lf_enum_to_nick(LRG_TYPE_ACHIEVEMENT_SCOPE,
		                                                       (gint)lrg_achievement_get_scope(a)));
	else
		lf_script_return_string(return_value, lf_achievements_get_owner(achievements,
		                                                                 lrg_achievement_get_id(a)));
	return TRUE;
}

#define STRING_QUERY(fn, full) \
	static gboolean \
	fn( \
		LrgScripting  *scripting, \
		guint          n_args, \
		const GValue  *args, \
		GValue        *return_value, \
		gpointer       user_data, \
		GError       **error \
	){ \
		(void)scripting; \
		return string_query(full, n_args, args, return_value, user_data, error); \
	}

STRING_QUERY(host_name, "lf.achievements.name")
STRING_QUERY(host_description, "lf.achievements.description")
STRING_QUERY(host_category, "lf.achievements.category")
STRING_QUERY(host_scope, "lf.achievements.scope")
STRING_QUERY(host_owner, "lf.achievements.owner")

/* lf.achievements.points(id) -> int */
static gboolean
host_points(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAchievements *achievements;
	LrgAchievement *a;

	(void)scripting;
	achievements = require_achievements(user_data, "lf.achievements.points", n_args, 1, 1, error);
	a = achievements != NULL ? require_achievement(achievements, "lf.achievements.points", args, 0, error) : NULL;
	if (a == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lrg_achievement_get_points(a));
	return TRUE;
}

/* lf.achievements.hidden(id) -> bool */
static gboolean
host_hidden(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAchievements *achievements;
	LrgAchievement *a;

	(void)scripting;
	achievements = require_achievements(user_data, "lf.achievements.hidden", n_args, 1, 1, error);
	a = achievements != NULL ? require_achievement(achievements, "lf.achievements.hidden", args, 0, error) : NULL;
	if (a == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lrg_achievement_is_hidden(a));
	return TRUE;
}

/* lf.achievements.unlocked(id) -> bool */
static gboolean
host_unlocked(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAchievements *achievements;
	LrgAchievement *a;

	(void)scripting;
	achievements = require_achievements(user_data, "lf.achievements.unlocked", n_args, 1, 1, error);
	a = achievements != NULL ? require_achievement(achievements, "lf.achievements.unlocked", args, 0, error) : NULL;
	if (a == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lrg_achievement_is_unlocked(a));
	return TRUE;
}

/* lf.achievements.fraction(id) -> number */
static gboolean
host_fraction(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAchievements *achievements;
	LrgAchievement *a;

	(void)scripting;
	achievements = require_achievements(user_data, "lf.achievements.fraction", n_args, 1, 1, error);
	a = achievements != NULL ? require_achievement(achievements, "lf.achievements.fraction", args, 0, error) : NULL;
	if (a == NULL)
		return FALSE;
	lf_script_return_double(return_value, lrg_achievement_get_fraction(a));
	return TRUE;
}

/* lf.achievements.describe(id) -> string */
static gboolean
host_describe(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfAchievements *achievements;
	LrgAchievement *a;

	(void)scripting;
	achievements = require_achievements(user_data, "lf.achievements.describe", n_args, 1, 1, error);
	a = achievements != NULL ? require_achievement(achievements, "lf.achievements.describe", args, 0, error) : NULL;
	if (a == NULL)
		return FALSE;
	text = lf_achievements_describe(achievements, lrg_achievement_get_id(a));
	lf_script_return_string(return_value, text != NULL ? text : "");
	return TRUE;
}

/* lf.achievements.criteria(id) -> string */
static gboolean
host_criteria(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAchievements *achievements;
	LrgAchievement *a;
	GPtrArray *criteria;
	GString *text;
	guint i;

	(void)scripting;
	achievements = require_achievements(user_data, "lf.achievements.criteria", n_args, 1, 1, error);
	a = achievements != NULL ? require_achievement(achievements, "lf.achievements.criteria", args, 0, error) : NULL;
	if (a == NULL)
		return FALSE;
	criteria = lrg_achievement_get_criteria(a);
	text = g_string_new(NULL);
	for (i = 0; i < criteria->len; i++)
		g_string_append_printf(text, "%s%s", i > 0 ? "," : "",
			lrg_achievement_criterion_get_id((LrgAchievementCriterion *)g_ptr_array_index(criteria, i)));
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* current / target of a criterion */
static gboolean
criterion_query(
	const gchar   *name,
	gboolean       target,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAchievements *achievements;
	LrgAchievement *a;
	LrgAchievementCriterion *c;
	const gchar *id;

	achievements = require_achievements(user_data, name, n_args, 2, 2, error);
	a = achievements != NULL ? require_achievement(achievements, name, args, 0, error) : NULL;
	id = a != NULL ? lf_script_require_string(name, args, 1, error) : NULL;
	if (id == NULL)
		return FALSE;
	c = lrg_achievement_get_criterion(a, id);
	if (c == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no criterion '%s'", name, id);
		return FALSE;
	}
	lf_script_return_int(return_value, target ? lrg_achievement_criterion_get_target(c)
	                                          : lrg_achievement_criterion_get_current(c));
	return TRUE;
}

static gboolean
host_current(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return criterion_query("lf.achievements.current", FALSE, n_args, args, return_value, user_data, error);
}

static gboolean
host_target(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return criterion_query("lf.achievements.target", TRUE, n_args, args, return_value, user_data, error);
}

/* lf.achievements.progress(id, criterion[, n]) -> bool */
static gboolean
host_progress(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAchievements *achievements;
	LrgAchievement *a;
	const gchar *criterion;
	gdouble amount;

	(void)scripting;
	achievements = require_achievements(user_data, "lf.achievements.progress", n_args, 2, 3, error);
	a = achievements != NULL ? require_achievement(achievements, "lf.achievements.progress", args, 0, error) : NULL;
	criterion = a != NULL ? lf_script_require_string("lf.achievements.progress", args, 1, error) : NULL;
	if (criterion == NULL)
		return FALSE;
	amount = 1.0;
	if (n_args > 2 && !lf_script_require_number("lf.achievements.progress", args, 2, &amount, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_achievements_progress(achievements, lrg_achievement_get_id(a),
	                                                                criterion, (gint64)amount));
	return TRUE;
}

/* lf.achievements.unlock(id) -> bool */
static gboolean
host_unlock(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAchievements *achievements;
	LrgAchievement *a;

	(void)scripting;
	achievements = require_achievements(user_data, "lf.achievements.unlock", n_args, 1, 1, error);
	a = achievements != NULL ? require_achievement(achievements, "lf.achievements.unlock", args, 0, error) : NULL;
	if (a == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_achievements_unlock(achievements, lrg_achievement_get_id(a)));
	return TRUE;
}

/* lf.achievements.register(id, name, description, category, points[, scope[, count]]) -> bool */
static gboolean
host_register(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LrgAchievement) a = NULL;
	LfAchievements *achievements;
	const gchar *id;
	const gchar *title;
	const gchar *description;
	const gchar *category;
	gdouble points;
	gint scope;

	(void)scripting;
	achievements = require_achievements(user_data, "lf.achievements.register", n_args, 5, 7, error);
	if (achievements == NULL)
		return FALSE;
	id = lf_script_require_string("lf.achievements.register", args, 0, error);
	title = id != NULL ? lf_script_require_string("lf.achievements.register", args, 1, error) : NULL;
	if (title == NULL || !lf_script_require_number("lf.achievements.register", args, 4, &points, error))
		return FALSE;
	description = lf_script_value_get_string(&args[2]);
	category = lf_script_value_get_string(&args[3]);
	scope = LRG_ACHIEVEMENT_SCOPE_CHARACTER;
	if (n_args > 5 && lf_script_value_get_string(&args[5]) != NULL &&
	    !lf_enum_from_nick(LRG_TYPE_ACHIEVEMENT_SCOPE, lf_script_value_get_string(&args[5]), &scope)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.achievements.register: scope '%s' is not character or account",
		            lf_script_value_get_string(&args[5]));
		return FALSE;
	}
	a = lrg_achievement_new(id, title, description);
	lrg_achievement_set_category(a, category != NULL && *category != '\0' ? category : NULL);
	lrg_achievement_set_points(a, (guint)CLAMP(points, 0.0, 100000.0));
	lrg_achievement_set_scope(a, (LrgAchievementScope)scope);
	if (n_args > 6) {
		g_autoptr(LrgAchievementCriterion) c = NULL;
		gdouble count;

		if (!lf_script_require_number("lf.achievements.register", args, 6, &count, error))
			return FALSE;
		c = lrg_achievement_criterion_new("progress", NULL, (gint64)MAX(count, 1.0));
		lrg_achievement_add_criterion(a, c);
	}
	if (!lf_achievements_add(achievements, a, LF_SCRIPT_API(user_data)->owner, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.achievements.register_yaml(text) -> int */
static gboolean
host_register_yaml(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAchievements *achievements;
	const gchar *text;
	guint added;

	(void)scripting;
	achievements = require_achievements(user_data, "lf.achievements.register_yaml", n_args, 1, 1, error);
	text = achievements != NULL ? lf_script_require_string("lf.achievements.register_yaml", args, 0, error) : NULL;
	if (text == NULL)
		return FALSE;
	added = lf_achievements_load_catalogue(achievements, text, -1, LF_SCRIPT_API(user_data)->owner, error);
	if (added == 0 && error != NULL && *error != NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)added);
	return TRUE;
}

/* lf.achievements.add_category(id, name) -> bool */
static gboolean
host_add_category(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAchievements *achievements;
	const gchar *id;
	const gchar *title;

	(void)scripting;
	achievements = require_achievements(user_data, "lf.achievements.add_category", n_args, 2, 2, error);
	id = achievements != NULL ? lf_script_require_string("lf.achievements.add_category", args, 0, error) : NULL;
	title = id != NULL ? lf_script_require_string("lf.achievements.add_category", args, 1, error) : NULL;
	if (title == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_achievements_add_category(achievements, id, title,
	                                                                    LF_SCRIPT_API(user_data)->owner));
	return TRUE;
}

/* the counts: earned, total and score */
static gboolean
count_query(
	const gchar   *name,
	gint           which,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAchievements *achievements;
	guint unlocked;
	guint points;
	guint total_points;
	guint count;

	achievements = require_achievements(user_data, name, n_args, 0, 1, error);
	if (achievements == NULL)
		return FALSE;
	count = lf_achievements_count(achievements, optional_category(args, n_args, 0), &unlocked, &points,
	                              &total_points);
	if (which == 0) {
		lf_script_return_int(return_value, (gint64)unlocked);
	} else if (which == 1) {
		lf_script_return_int(return_value, (gint64)count);
	} else {
		g_autofree gchar *text = g_strdup_printf("%u,%u", points, total_points);

		lf_script_return_string(return_value, text);
	}
	return TRUE;
}

static gboolean
host_earned(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return count_query("lf.achievements.earned", 0, n_args, args, return_value, user_data, error);
}

static gboolean
host_total(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return count_query("lf.achievements.total", 1, n_args, args, return_value, user_data, error);
}

static gboolean
host_score(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return count_query("lf.achievements.score", 2, n_args, args, return_value, user_data, error);
}

/* lf.achievements.toast() -> string */
static gboolean
host_toast(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAchievements *achievements;
	LrgAchievementToast *toast;

	(void)scripting;
	(void)args;
	achievements = require_achievements(user_data, "lf.achievements.toast", n_args, 0, 0, error);
	if (achievements == NULL)
		return FALSE;
	toast = lrg_achievement_toasts_get_toast(lf_achievements_get_toasts(achievements), 0);
	lf_script_return_string(return_value, toast != NULL ? lrg_achievement_toast_get_name(toast) : "");
	return TRUE;
}

/* lf.achievements.enabled() -> bool */
static gboolean
host_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	gboolean on;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.achievements.enabled", n_args, 0, 0, error))
		return FALSE;
	on = TRUE;
	g_object_get(LF_SCRIPT_API(user_data)->config, "achievements-enabled", &on, NULL);
	lf_script_return_boolean(return_value, on);
	return TRUE;
}

const LfHostFunction lf_script_api_achievements_functions[] = {
	{ "lf_achievements_list", host_list },
	{ "lf_achievements_categories", host_categories },
	{ "lf_achievements_category_name", host_category_name },
	{ "lf_achievements_name", host_name },
	{ "lf_achievements_description", host_description },
	{ "lf_achievements_category", host_category },
	{ "lf_achievements_scope", host_scope },
	{ "lf_achievements_owner", host_owner },
	{ "lf_achievements_points", host_points },
	{ "lf_achievements_hidden", host_hidden },
	{ "lf_achievements_unlocked", host_unlocked },
	{ "lf_achievements_fraction", host_fraction },
	{ "lf_achievements_describe", host_describe },
	{ "lf_achievements_criteria", host_criteria },
	{ "lf_achievements_current", host_current },
	{ "lf_achievements_target", host_target },
	{ "lf_achievements_progress", host_progress },
	{ "lf_achievements_unlock", host_unlock },
	{ "lf_achievements_register", host_register },
	{ "lf_achievements_register_yaml", host_register_yaml },
	{ "lf_achievements_add_category", host_add_category },
	{ "lf_achievements_earned", host_earned },
	{ "lf_achievements_total", host_total },
	{ "lf_achievements_score", host_score },
	{ "lf_achievements_toast", host_toast },
	{ "lf_achievements_enabled", host_enabled },
	{ NULL, NULL }
};

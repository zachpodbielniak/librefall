/*
 * lf-script-api-professions.c - lf.professions.* (M13, U13.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.professions and the flat names lf_professions_*: the session's
 * #LfProfessions (professions, ranks, specialisations, recipes,
 * gathering, nodes, stations, crafting with its timing act, the
 * materials bag) and the professions windows.  Refusals raise their
 * sentence (LF_ERROR_NOT_ALLOWED); lists come back comma separated.
 * See docs/mods/scripting-api.org and docs/professions/professions.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "professions/lf-professions-private.h"

/* every host function has the same signature */
#define HOST_FUNCTION(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value, \
	                   gpointer user_data, GError **error)

/* =========================================================================
 * Helpers
 * ========================================================================= */

static LfProfessions *
require_professions(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfProfessions *professions;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	professions = lf_professions_get_for_session(session);
	if (professions == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no professions", name);
	return professions;
}

/* the player entity, or NULL (no error: some calls work without one) */
static LfEntity *
player_entity(gpointer user_data)
{
	LfSession *session;
	LfPlayer *player;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.professions", NULL);
	player = session != NULL ? lf_session_get_player(session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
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

/* a strv as one comma separated string */
static void
return_list(
	GValue *return_value,
	gchar **list
){
	g_autofree gchar *joined = NULL;

	joined = g_strjoinv(",", list);
	lf_script_return_string(return_value, joined);
}

/* an optional tier nick at @index, @fallback when absent */
static gboolean
optional_tier(
	const gchar   *name,
	const GValue  *args,
	guint          n_args,
	guint          index,
	gint           fallback,
	gint          *out,
	GError       **error
){
	return lf_script_optional_nick(name, LF_TYPE_ITEM_TIER, args, n_args, index, fallback, out, error);
}

/* an optional truthy argument (FALSE when absent) */
static gboolean
optional_flag(
	const GValue *args,
	guint         n_args,
	guint         index
){
	return index < n_args && lf_script_value_is_truthy(&args[index]);
}

/* a window nick: professions, recipes, materials-bag */
static gboolean
window_kind(
	const gchar     *name,
	const GValue    *args,
	guint            index,
	LfUiWindowKind  *out,
	GError         **error
){
	const gchar *nick;
	gint kind;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_UI_WINDOW_KIND, nick, &kind) ||
	    (kind != LF_UI_WINDOW_KIND_PROFESSIONS && kind != LF_UI_WINDOW_KIND_RECIPES &&
	     kind != LF_UI_WINDOW_KIND_MATERIALS_BAG)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: \"%s\" is not professions, recipes or materials-bag",
		            name, nick);
		return FALSE;
	}
	*out = (LfUiWindowKind)kind;
	return TRUE;
}

/* =========================================================================
 * Professions, ranks, specialisations
 * ========================================================================= */

/* lf.professions.enabled() -> professions.enabled */
HOST_FUNCTION(host_enabled)
{
	LfProfessions *p;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.professions.enabled", n_args, 0, 0, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.enabled", error);
	if (p == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_professions_is_enabled(p));
	return TRUE;
}

/* lf.professions.all() -> every profession of the table */
HOST_FUNCTION(host_all)
{
	g_auto(GStrv) ids = NULL;
	LfProfessions *p;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.professions.all", n_args, 0, 0, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.all", error);
	if (p == NULL)
		return FALSE;
	ids = lf_professions_table_get_profession_ids(lf_professions_get_table(p));
	return_list(return_value, ids);
	return TRUE;
}

/* lf.professions.list() -> the professions learned */
HOST_FUNCTION(host_list)
{
	g_auto(GStrv) ids = NULL;
	LfProfessions *p;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.professions.list", n_args, 0, 0, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.list", error);
	if (p == NULL)
		return FALSE;
	ids = lf_professions_get_known(p);
	return_list(return_value, ids);
	return TRUE;
}

/* lf.professions.learn(id) -> true */
HOST_FUNCTION(host_learn)
{
	LfProfessions *p;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.learn", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.learn", error);
	id = p != NULL ? lf_script_require_string("lf.professions.learn", args, 0, error) : NULL;
	if (id == NULL || !lf_professions_learn(p, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.professions.unlearn(id) -> whether it was known */
HOST_FUNCTION(host_unlearn)
{
	LfProfessions *p;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.unlearn", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.unlearn", error);
	id = p != NULL ? lf_script_require_string("lf.professions.unlearn", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_professions_unlearn(p, id));
	return TRUE;
}

/* lf.professions.knows(id) -> bool */
HOST_FUNCTION(host_knows)
{
	LfProfessions *p;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.knows", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.knows", error);
	id = p != NULL ? lf_script_require_string("lf.professions.knows", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_professions_knows(p, id));
	return TRUE;
}

/* lf.professions.skill(id) -> the skill (0 unknown) */
HOST_FUNCTION(host_skill)
{
	LfProfessions *p;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.skill", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.skill", error);
	id = p != NULL ? lf_script_require_string("lf.professions.skill", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_professions_get_skill(p, id));
	return TRUE;
}

/* lf.professions.max_skill(id) -> the rank's cap (0 unknown) */
HOST_FUNCTION(host_max_skill)
{
	LfProfessions *p;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.max_skill", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.max_skill", error);
	id = p != NULL ? lf_script_require_string("lf.professions.max_skill", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_professions_get_max_skill(p, id));
	return TRUE;
}

/* lf.professions.set_skill(id, n) -> true (clamped to the cap) */
HOST_FUNCTION(host_set_skill)
{
	LfProfessions *p;
	const gchar *id;
	gint64 skill;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.set_skill", n_args, 2, 2, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.set_skill", error);
	id = p != NULL ? lf_script_require_string("lf.professions.set_skill", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[1], &skill) || skill < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.professions.set_skill: argument 2 must be a skill");
		return FALSE;
	}
	if (!lf_professions_set_skill(p, id, (guint)MIN(skill, (gint64)G_MAXUINT))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf.professions.set_skill: %s is not learned", id);
		return FALSE;
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.professions.rank(id) -> the rank's name, nil when not learned */
HOST_FUNCTION(host_rank)
{
	LfProfessions *p;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.rank", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.rank", error);
	id = p != NULL ? lf_script_require_string("lf.professions.rank", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_professions_get_rank_name(p, id));
	return TRUE;
}

/* lf.professions.train_cost(id) -> gold, nil when it cannot be trained now */
HOST_FUNCTION(host_train_cost)
{
	g_autoptr(GError) local = NULL;
	LfProfessions *p;
	LfEntity *player;
	const gchar *id;
	gint cost;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.train_cost", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.train_cost", error);
	id = p != NULL ? lf_script_require_string("lf.professions.train_cost", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	player = player_entity(user_data);
	cost = lf_professions_get_train_cost(p, id, player != NULL ? (guint)lf_entity_get_level(player) : 1000u,
	                                     &local);
	if (cost >= 0)
		lf_script_return_int(return_value, cost);
	return TRUE;
}

/* lf.professions.train(id[, free]) -> true (the player pays unless free) */
HOST_FUNCTION(host_train)
{
	LfProfessions *p;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.train", n_args, 1, 2, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.train", error);
	id = p != NULL ? lf_script_require_string("lf.professions.train", args, 0, error) : NULL;
	if (id == NULL ||
	    !lf_professions_train(p, id, optional_flag(args, n_args, 1) ? NULL : player_entity(user_data), error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.professions.specialise(id, spec) -> true */
HOST_FUNCTION(host_specialise)
{
	LfProfessions *p;
	const gchar *id;
	const gchar *spec;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.specialise", n_args, 2, 2, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.specialise", error);
	id = p != NULL ? lf_script_require_string("lf.professions.specialise", args, 0, error) : NULL;
	spec = id != NULL ? lf_script_require_string("lf.professions.specialise", args, 1, error) : NULL;
	if (spec == NULL || !lf_professions_specialise(p, id, spec, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.professions.specialisation(id) -> the chosen specialisation or nil */
HOST_FUNCTION(host_specialisation)
{
	LfProfessions *p;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.specialisation", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.specialisation", error);
	id = p != NULL ? lf_script_require_string("lf.professions.specialisation", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_professions_get_specialisation(p, id));
	return TRUE;
}

/* =========================================================================
 * Recipes and crafting
 * ========================================================================= */

/* lf.professions.recipes([profession]) -> the known recipes */
HOST_FUNCTION(host_recipes)
{
	g_auto(GStrv) ids = NULL;
	LfProfessions *p;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.recipes", n_args, 0, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.recipes", error);
	if (p == NULL)
		return FALSE;
	ids = lf_professions_get_recipes(p, n_args > 0 ? lf_script_value_get_string(&args[0]) : NULL);
	return_list(return_value, ids);
	return TRUE;
}

/* lf.professions.learn_recipe(id[, free]) -> true */
HOST_FUNCTION(host_learn_recipe)
{
	LfProfessions *p;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.learn_recipe", n_args, 1, 2, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.learn_recipe", error);
	id = p != NULL ? lf_script_require_string("lf.professions.learn_recipe", args, 0, error) : NULL;
	if (id == NULL ||
	    !lf_professions_learn_recipe(p, id, optional_flag(args, n_args, 1) ? NULL : player_entity(user_data),
	                                 error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.professions.knows_recipe(id) -> bool */
HOST_FUNCTION(host_knows_recipe)
{
	LfProfessions *p;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.knows_recipe", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.knows_recipe", error);
	id = p != NULL ? lf_script_require_string("lf.professions.knows_recipe", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_professions_knows_recipe(p, id));
	return TRUE;
}

/* lf.professions.can_craft(id) -> true, or false and the reason */
HOST_FUNCTION(host_can_craft)
{
	g_autoptr(GError) local = NULL;
	LfProfessions *p;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.can_craft", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.can_craft", error);
	id = p != NULL ? lf_script_require_string("lf.professions.can_craft", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	if (lf_professions_can_craft(p, id, &local))
		lf_script_return_boolean(return_value, TRUE);
	else
		lf_script_return_string(return_value, local->message);
	return TRUE;
}

/* lf.professions.craft(id[, grade]) -> the product's tier nick */
HOST_FUNCTION(host_craft)
{
	LfProfessions *p;
	const gchar *id;
	LfItemTier tier;
	gint grade;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.craft", n_args, 1, 2, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.craft", error);
	id = p != NULL ? lf_script_require_string("lf.professions.craft", args, 0, error) : NULL;
	if (id == NULL || !lf_script_optional_nick("lf.professions.craft", LF_TYPE_TIMING_GRADE, args, n_args, 1,
	                                           LF_TIMING_GRADE_GOOD, &grade, error))
		return FALSE;
	tier = lf_professions_craft(p, id, (LfTimingGrade)grade, player_entity(user_data), NULL, NULL, error);
	if (tier == LF_ITEM_TIER_NONE)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier));
	return TRUE;
}

/* lf.professions.masterwork() -> whether the last craft was a masterwork */
HOST_FUNCTION(host_masterwork)
{
	LfProfessions *p;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.professions.masterwork", n_args, 0, 0, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.masterwork", error);
	if (p == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_professions_get_last_masterwork(p));
	return TRUE;
}

/* lf.professions.masterwork_chance(id[, grade]) -> per mille */
HOST_FUNCTION(host_masterwork_chance)
{
	LfProfessions *p;
	const gchar *id;
	gint grade;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.masterwork_chance", n_args, 1, 2, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.masterwork_chance", error);
	id = p != NULL ? lf_script_require_string("lf.professions.masterwork_chance", args, 0, error) : NULL;
	if (id == NULL || !lf_script_optional_nick("lf.professions.masterwork_chance", LF_TYPE_TIMING_GRADE, args,
	                                           n_args, 1, LF_TIMING_GRADE_GOOD, &grade, error))
		return FALSE;
	lf_script_return_int(return_value, lf_professions_get_masterwork_chance(p, id, (LfTimingGrade)grade));
	return TRUE;
}

/* lf.professions.begin(id) -> true: the station's timing act starts */
HOST_FUNCTION(host_begin)
{
	LfProfessions *p;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.begin", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.begin", error);
	id = p != NULL ? lf_script_require_string("lf.professions.begin", args, 0, error) : NULL;
	if (id == NULL || !lf_professions_begin_craft(p, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.professions.strike() -> the grade nick ("none" without a craft) */
HOST_FUNCTION(host_strike)
{
	LfProfessions *p;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.professions.strike", n_args, 0, 0, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.strike", error);
	if (p == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_TIMING_GRADE, (gint)lf_professions_strike(p)));
	return TRUE;
}

/* lf.professions.act() -> "position,start,width,perfect" of the craft's act, nil without */
HOST_FUNCTION(host_act)
{
	g_autofree gchar *text = NULL;
	LfProfessions *p;
	LfTimingAct *act;
	gdouble start;
	gdouble width;
	gdouble perfect;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.professions.act", n_args, 0, 0, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.act", error);
	if (p == NULL)
		return FALSE;
	act = lf_professions_get_craft_act(p);
	if (act == NULL)
		return TRUE;
	lf_timing_act_get_zone(act, &start, &width, &perfect);
	text = g_strdup_printf("%.3f,%.3f,%.3f,%.3f", lf_timing_act_get_position(act), start, width, perfect);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.professions.crafting() -> the running craft's recipe or nil */
HOST_FUNCTION(host_crafting)
{
	LfProfessions *p;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.professions.crafting", n_args, 0, 0, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.crafting", error);
	if (p == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_professions_get_crafting(p));
	return TRUE;
}

/* lf.professions.result() -> the last craft's sentence or nil */
HOST_FUNCTION(host_result)
{
	LfProfessions *p;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.professions.result", n_args, 0, 0, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.result", error);
	if (p == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_professions_get_last_result(p));
	return TRUE;
}

/* =========================================================================
 * Gathering, nodes, stations
 * ========================================================================= */

/* lf.professions.gather(node) -> units gathered */
HOST_FUNCTION(host_gather)
{
	LfProfessions *p;
	const gchar *id;
	gint units;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.gather", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.gather", error);
	id = p != NULL ? lf_script_require_string("lf.professions.gather", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	units = lf_professions_gather(p, id, NULL, error);
	if (units < 0)
		return FALSE;
	lf_script_return_int(return_value, units);
	return TRUE;
}

/* lf.professions.last_gather() -> "material tier count" lines */
HOST_FUNCTION(host_last_gather)
{
	LfProfessions *p;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.professions.last_gather", n_args, 0, 0, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.last_gather", error);
	if (p == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_professions_get_last_gather(p));
	return TRUE;
}

/* lf.professions.nodes() -> the nodes placed in the space */
HOST_FUNCTION(host_nodes)
{
	LfProfessions *p;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.professions.nodes", n_args, 0, 0, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.nodes", error);
	if (p == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_professions_get_node_count(p));
	return TRUE;
}

/* lf.professions.node(index) -> "id x y z ready respawn-seconds", nil past the end */
HOST_FUNCTION(host_node)
{
	g_autofree gchar *text = NULL;
	LfProfessions *p;
	const gchar *id;
	gfloat position[3];
	gboolean ready;
	guint64 respawn;
	gint64 index;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.node", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.node", error);
	if (p == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &index) || index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.professions.node: argument 1 must be an index");
		return FALSE;
	}
	if (!lf_professions_get_node(p, (guint)MIN(index, (gint64)G_MAXUINT), &id, position, &ready, &respawn))
		return TRUE;
	text = g_strdup_printf("%s %.2f %.2f %.2f %s %" G_GUINT64_FORMAT, id, position[0], position[1], position[2],
	                       ready ? "true" : "false", respawn);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.professions.gather_node(index) -> units gathered (it then grows back) */
HOST_FUNCTION(host_gather_node)
{
	LfProfessions *p;
	gint64 index;
	gint units;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.gather_node", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.gather_node", error);
	if (p == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &index) || index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.professions.gather_node: argument 1 must be an index");
		return FALSE;
	}
	units = lf_professions_gather_node(p, (guint)MIN(index, (gint64)G_MAXUINT), NULL, error);
	if (units < 0)
		return FALSE;
	lf_script_return_int(return_value, units);
	return TRUE;
}

/* lf.professions.add_node(id, x, y, z) -> its index */
HOST_FUNCTION(host_add_node)
{
	LfProfessions *p;
	const gchar *id;
	gfloat position[3];
	gint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.add_node", n_args, 4, 4, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.add_node", error);
	id = p != NULL ? lf_script_require_string("lf.professions.add_node", args, 0, error) : NULL;
	if (id == NULL || !lf_script_require_position("lf.professions.add_node", args, 1, position, error))
		return FALSE;
	index = lf_professions_add_node(p, id, position);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.professions.add_node: no gather node \"%s\"", id);
		return FALSE;
	}
	lf_script_return_int(return_value, index);
	return TRUE;
}

/* lf.professions.aimed_node() -> the ready node under the player's aim, nil none */
HOST_FUNCTION(host_aimed_node)
{
	LfSession *session;
	LfProfessions *p;
	gfloat eye[3];
	gfloat direction[3];
	gint index;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.professions.aimed_node", n_args, 0, 0, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.aimed_node", error);
	session = p != NULL ? lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.professions.aimed_node", error)
	                    : NULL;
	if (session == NULL)
		return FALSE;
	if (!lf_session_get_player_ray(session, eye, direction))
		return TRUE;
	index = lf_professions_find_node(p, eye, direction);
	if (index >= 0)
		lf_script_return_int(return_value, index);
	return TRUE;
}

/* lf.professions.skin(mobile) -> units */
HOST_FUNCTION(host_skin)
{
	LfProfessions *p;
	gint64 mobile;
	gint units;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.skin", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.skin", error);
	if (p == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &mobile)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.professions.skin: argument 1 must be a mobile id");
		return FALSE;
	}
	units = lf_professions_skin(p, (gint)CLAMP(mobile, G_MININT32, G_MAXINT32), NULL, error);
	if (units < 0)
		return FALSE;
	lf_script_return_int(return_value, units);
	return TRUE;
}

/* lf.professions.add_station(id, x, y, z) -> true */
HOST_FUNCTION(host_add_station)
{
	LfProfessions *p;
	const gchar *id;
	gfloat position[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.add_station", n_args, 4, 4, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.add_station", error);
	id = p != NULL ? lf_script_require_string("lf.professions.add_station", args, 0, error) : NULL;
	if (id == NULL || !lf_script_require_position("lf.professions.add_station", args, 1, position, error))
		return FALSE;
	if (!lf_professions_add_station(p, id, position)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.professions.add_station: no station \"%s\"", id);
		return FALSE;
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.professions.station(id) -> whether it can be used here */
HOST_FUNCTION(host_station)
{
	LfProfessions *p;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.station", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.station", error);
	id = p != NULL ? lf_script_require_string("lf.professions.station", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_professions_station_available(p, id));
	return TRUE;
}

/* =========================================================================
 * The bag
 * ========================================================================= */

/* lf.professions.bag(material[, tier]) -> units (every tier without one) */
HOST_FUNCTION(host_bag)
{
	LfProfessions *p;
	const gchar *id;
	gint tier;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.bag", n_args, 1, 2, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.bag", error);
	id = p != NULL ? lf_script_require_string("lf.professions.bag", args, 0, error) : NULL;
	if (id == NULL || !optional_tier("lf.professions.bag", args, n_args, 1, -1, &tier, error))
		return FALSE;
	lf_script_return_int(return_value, tier < 0 ? lf_materials_bag_get_total(lf_professions_get_bag(p), id)
	                                            : lf_materials_bag_get_count(lf_professions_get_bag(p), id,
	                                                                         (LfItemTier)tier));
	return TRUE;
}

/* lf.professions.bag_add(material, n[, tier]) -> the stack's count */
HOST_FUNCTION(host_bag_add)
{
	LfProfessions *p;
	const gchar *id;
	gint64 delta;
	gint tier;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.bag_add", n_args, 2, 3, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.bag_add", error);
	id = p != NULL ? lf_script_require_string("lf.professions.bag_add", args, 0, error) : NULL;
	if (id == NULL || !optional_tier("lf.professions.bag_add", args, n_args, 2, LF_ITEM_TIER_COMMON, &tier, error))
		return FALSE;
	if (lf_professions_table_find_material(lf_professions_get_table(p), id) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.professions.bag_add: no material \"%s\"", id);
		return FALSE;
	}
	if (!lf_script_value_get_int64(&args[1], &delta)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.professions.bag_add: argument 2 must be a count");
		return FALSE;
	}
	lf_script_return_int(return_value, lf_materials_bag_add(lf_professions_get_bag(p), id, (LfItemTier)tier,
	                                                        (gint)CLAMP(delta, -LF_MATERIALS_BAG_MAX_COUNT,
	                                                                    LF_MATERIALS_BAG_MAX_COUNT)));
	return TRUE;
}

/* lf.professions.bag_list() -> "material:tier:count" stacks */
HOST_FUNCTION(host_bag_list)
{
	LfProfessions *p;
	GString *text;
	const gchar *material;
	LfItemTier tier;
	gint count;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.professions.bag_list", n_args, 0, 0, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.bag_list", error);
	if (p == NULL)
		return FALSE;
	text = g_string_new(NULL);
	for (i = 0; lf_materials_bag_get_stack(lf_professions_get_bag(p), i, &material, &tier, &count); i++)
		g_string_append_printf(text, "%s%s:%s:%d", i > 0 ? "," : "", material,
		                       lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier), count);
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* lf.professions.bag_weight() -> kilograms counted against encumbrance */
HOST_FUNCTION(host_bag_weight)
{
	LfProfessions *p;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.professions.bag_weight", n_args, 0, 0, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.bag_weight", error);
	if (p == NULL)
		return FALSE;
	lf_script_return_double(return_value, lf_professions_get_bag_weight(p));
	return TRUE;
}

/* lf.professions.eat(material) -> true */
HOST_FUNCTION(host_eat)
{
	LfProfessions *p;
	LfEntity *player;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.eat", n_args, 1, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.eat", error);
	id = p != NULL ? lf_script_require_string("lf.professions.eat", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	player = player_entity(user_data);
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.professions.eat: the session has no player");
		return FALSE;
	}
	if (!lf_professions_eat(p, id, player, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.professions.bait([material]) -> the bait (setting it when given; "" for none) */
HOST_FUNCTION(host_bait)
{
	LfProfessions *p;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.bait", n_args, 0, 1, error))
		return FALSE;
	p = require_professions(user_data, "lf.professions.bait", error);
	if (p == NULL)
		return FALSE;
	if (n_args > 0) {
		id = lf_script_value_get_string(&args[0]);
		if (!lf_professions_set_bait(p, id != NULL && id[0] != '\0' ? id : NULL, error))
			return FALSE;
	}
	lf_script_return_string(return_value, lf_professions_get_bait(p));
	return TRUE;
}

/* =========================================================================
 * The windows
 * ========================================================================= */

/* lf.professions.open(window[, profession]) -> true when it opened (the game window) */
HOST_FUNCTION(host_open)
{
	LfUiWindowKind kind;
	LfUiManager *ui;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.open", n_args, 1, 2, error))
		return FALSE;
	if (!window_kind("lf.professions.open", args, 0, &kind, error))
		return FALSE;
	ui = require_ui(user_data, "lf.professions.open", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_professions_open(ui, kind, n_args > 1
	                                                              ? lf_script_value_get_string(&args[1]) : NULL));
	return TRUE;
}

/* lf.professions.select(window, row) -> true when the row holds an entry */
HOST_FUNCTION(host_select)
{
	LfUiWindowKind kind;
	LfUiManager *ui;
	gint64 row;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.select", n_args, 2, 2, error))
		return FALSE;
	if (!window_kind("lf.professions.select", args, 0, &kind, error))
		return FALSE;
	ui = require_ui(user_data, "lf.professions.select", error);
	if (ui == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[1], &row) || row < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.professions.select: argument 2 must be a row");
		return FALSE;
	}
	lf_script_return_boolean(return_value, lf_ui_professions_select(ui, kind, (guint)MIN(row, (gint64)G_MAXUINT)));
	return TRUE;
}

/* lf.professions.line(window, row) -> the text shown (rows 0 .., details 100 ..) */
HOST_FUNCTION(host_line)
{
	LfUiWindowKind kind;
	LfUiManager *ui;
	gint64 row;

	(void)scripting;
	if (!lf_script_check_arity("lf.professions.line", n_args, 2, 2, error))
		return FALSE;
	if (!window_kind("lf.professions.line", args, 0, &kind, error))
		return FALSE;
	ui = require_ui(user_data, "lf.professions.line", error);
	if (ui == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[1], &row) || row < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.professions.line: argument 2 must be a row");
		return FALSE;
	}
	lf_script_return_string(return_value, lf_ui_professions_get_line(ui, kind, (guint)MIN(row, (gint64)G_MAXUINT)));
	return TRUE;
}

const LfHostFunction lf_script_api_professions_functions[] = {
	{ "lf_professions_enabled", host_enabled },
	{ "lf_professions_all", host_all },
	{ "lf_professions_list", host_list },
	{ "lf_professions_learn", host_learn },
	{ "lf_professions_unlearn", host_unlearn },
	{ "lf_professions_knows", host_knows },
	{ "lf_professions_skill", host_skill },
	{ "lf_professions_max_skill", host_max_skill },
	{ "lf_professions_set_skill", host_set_skill },
	{ "lf_professions_rank", host_rank },
	{ "lf_professions_train_cost", host_train_cost },
	{ "lf_professions_train", host_train },
	{ "lf_professions_specialise", host_specialise },
	{ "lf_professions_specialisation", host_specialisation },
	{ "lf_professions_recipes", host_recipes },
	{ "lf_professions_learn_recipe", host_learn_recipe },
	{ "lf_professions_knows_recipe", host_knows_recipe },
	{ "lf_professions_can_craft", host_can_craft },
	{ "lf_professions_craft", host_craft },
	{ "lf_professions_masterwork", host_masterwork },
	{ "lf_professions_masterwork_chance", host_masterwork_chance },
	{ "lf_professions_begin", host_begin },
	{ "lf_professions_strike", host_strike },
	{ "lf_professions_act", host_act },
	{ "lf_professions_crafting", host_crafting },
	{ "lf_professions_result", host_result },
	{ "lf_professions_gather", host_gather },
	{ "lf_professions_last_gather", host_last_gather },
	{ "lf_professions_nodes", host_nodes },
	{ "lf_professions_node", host_node },
	{ "lf_professions_gather_node", host_gather_node },
	{ "lf_professions_add_node", host_add_node },
	{ "lf_professions_aimed_node", host_aimed_node },
	{ "lf_professions_skin", host_skin },
	{ "lf_professions_add_station", host_add_station },
	{ "lf_professions_station", host_station },
	{ "lf_professions_bag", host_bag },
	{ "lf_professions_bag_add", host_bag_add },
	{ "lf_professions_bag_list", host_bag_list },
	{ "lf_professions_bag_weight", host_bag_weight },
	{ "lf_professions_eat", host_eat },
	{ "lf_professions_bait", host_bait },
	{ "lf_professions_open", host_open },
	{ "lf_professions_select", host_select },
	{ "lf_professions_line", host_line },
	{ NULL, NULL }
};

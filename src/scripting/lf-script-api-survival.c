/*
 * lf-script-api-survival.c - lf.survival.* (M13, U13.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.survival and the flat names lf_survival_*: the session's
 * #LfSurvival for scripts, mods and macros.  Needs are named by their
 * nicks ("hunger", "thirst", "sleep", "wetness", "temperature"),
 * provisions by their survival table ids ("rations", "water").  Refusals
 * (survival off, nothing to eat, not in the wilderness) raise with the
 * message the player would see.  See docs/survival/survival.org and
 * docs/mods/scripting-api.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* every host function has the same signature */
#define HOST_FUNCTION(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value, \
	                   gpointer user_data, GError **error)

static LfSurvival *
require_survival(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfSurvival *survival;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	survival = lf_survival_get_for_session(session);
	if (survival == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no survival", name);
	return survival;
}

/* a need nick argument */
static gboolean
require_need(
	const gchar     *name,
	const GValue    *args,
	guint            index,
	LfSurvivalNeed  *out,
	GError         **error
){
	const gchar *nick;
	gint value;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_SURVIVAL_NEED, nick, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: \"%s\" is not hunger, thirst, sleep, "
		            "wetness or temperature", name, nick);
		return FALSE;
	}
	*out = (LfSurvivalNeed)value;
	return TRUE;
}

/* propagates @local with the function's name */
static gboolean
refused(
	GError      **error,
	GError       *local,
	const gchar  *name
){
	g_propagate_prefixed_error(error, local, "%s: ", name);
	return FALSE;
}

/* lf.survival.enabled([on]) -> survival.enabled (switching it when given) */
HOST_FUNCTION(host_enabled)
{
	LfSurvival *s;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.enabled", n_args, 0, 1, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.enabled", error);
	if (s == NULL)
		return FALSE;
	if (n_args == 1)
		lf_survival_set_enabled(s, lf_script_value_is_truthy(&args[0]));
	lf_script_return_boolean(return_value, lf_survival_is_enabled(s));
	return TRUE;
}

/* lf.survival.get(need) -> the need's value */
HOST_FUNCTION(host_get)
{
	LfSurvival *s;
	LfSurvivalNeed need;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.get", n_args, 1, 1, error) ||
	    !require_need("lf.survival.get", args, 0, &need, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.get", error);
	if (s == NULL)
		return FALSE;
	lf_script_return_double(return_value, lf_survival_get_value(s, need));
	return TRUE;
}

/* lf.survival.set(need, value) -> the stage nick after */
HOST_FUNCTION(host_set)
{
	LfSurvival *s;
	LfSurvivalNeed need;
	gdouble value;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.set", n_args, 2, 2, error) ||
	    !require_need("lf.survival.set", args, 0, &need, error) ||
	    !lf_script_require_number("lf.survival.set", args, 1, &value, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.set", error);
	if (s == NULL)
		return FALSE;
	lf_survival_set_value(s, need, value);
	lf_script_return_string(return_value, lf_survival_stage_nick(need, lf_survival_get_stage(s, need)));
	return TRUE;
}

/* lf.survival.stage(need) -> the stage nick ("hungry", "chilly") */
HOST_FUNCTION(host_stage)
{
	LfSurvival *s;
	LfSurvivalNeed need;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.stage", n_args, 1, 1, error) ||
	    !require_need("lf.survival.stage", args, 0, &need, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.stage", error);
	if (s == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_survival_stage_nick(need, lf_survival_get_stage(s, need)));
	return TRUE;
}

/* lf.survival.level(need) -> the stage number (temperature -3 .. 3) */
HOST_FUNCTION(host_level)
{
	LfSurvival *s;
	LfSurvivalNeed need;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.level", n_args, 1, 1, error) ||
	    !require_need("lf.survival.level", args, 0, &need, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.level", error);
	if (s == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_survival_get_stage(s, need));
	return TRUE;
}

/* lf.survival.status() -> one line of every need */
HOST_FUNCTION(host_status)
{
	g_autofree gchar *text = NULL;
	LfSurvival *s;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.status", n_args, 0, 0, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.status", error);
	if (s == NULL)
		return FALSE;
	text = lf_survival_get_status(s);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.survival.temperature() -> the felt temperature where the player stands now */
HOST_FUNCTION(host_temperature)
{
	LfSurvival *s;
	LfSurvivalEnv env;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.temperature", n_args, 0, 0, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.temperature", error);
	if (s == NULL)
		return FALSE;
	lf_survival_sample_env(s, &env);
	lf_script_return_double(return_value, lf_survival_compute_temperature(s, &env));
	return TRUE;
}

/* lf.survival.natural() -> the world's own temperature here */
HOST_FUNCTION(host_natural)
{
	LfSurvival *s;
	LfSurvivalEnv env;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.natural", n_args, 0, 0, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.natural", error);
	if (s == NULL)
		return FALSE;
	lf_survival_sample_env(s, &env);
	lf_script_return_double(return_value, lf_survival_get_natural_temperature(s, &env));
	return TRUE;
}

/* lf.survival.warmth() -> the warmth of what the player wears */
HOST_FUNCTION(host_warmth)
{
	LfSurvival *s;
	LfSurvivalEnv env;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.warmth", n_args, 0, 0, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.warmth", error);
	if (s == NULL)
		return FALSE;
	lf_survival_sample_env(s, &env);
	lf_script_return_double(return_value, env.warmth);
	return TRUE;
}

/* lf.survival.advance(minutes[, rest]) -> the status after (here and now) */
HOST_FUNCTION(host_advance)
{
	g_autofree gchar *text = NULL;
	LfSurvival *s;
	LfSurvivalEnv env;
	gdouble minutes;
	gint rest;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.advance", n_args, 1, 2, error) ||
	    !lf_script_require_number("lf.survival.advance", args, 0, &minutes, error) ||
	    !lf_script_optional_nick("lf.survival.advance", LF_TYPE_SURVIVAL_REST_KIND, args, n_args, 1,
	                             LF_SURVIVAL_REST_NONE, &rest, error))
		return FALSE;
	if (minutes < 0.0 || minutes > 100000.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.survival.advance: %g minutes", minutes);
		return FALSE;
	}
	s = require_survival(user_data, "lf.survival.advance", error);
	if (s == NULL)
		return FALSE;
	lf_survival_sample_env(s, &env);
	lf_survival_advance(s, &env, (guint)minutes, (LfSurvivalRestKind)rest);
	text = lf_survival_get_status(s);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.survival.penalty(attribute) -> what survival takes from it now */
HOST_FUNCTION(host_penalty)
{
	LfSurvival *s;
	const gchar *nick;
	gint attribute;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.penalty", n_args, 1, 1, error))
		return FALSE;
	nick = lf_script_require_string("lf.survival.penalty", args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_ATTRIBUTE, nick, &attribute)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.survival.penalty: \"%s\" is no attribute", nick);
		return FALSE;
	}
	s = require_survival(user_data, "lf.survival.penalty", error);
	if (s == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_survival_get_attribute_penalty(s, (LfAttribute)attribute));
	return TRUE;
}

/* lf.survival.count(provision) -> how many the pack holds */
HOST_FUNCTION(host_count)
{
	LfSurvival *s;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.count", n_args, 1, 1, error))
		return FALSE;
	id = lf_script_require_string("lf.survival.count", args, 0, error);
	if (id == NULL)
		return FALSE;
	s = require_survival(user_data, "lf.survival.count", error);
	if (s == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_survival_get_count(s, id));
	return TRUE;
}

/* lf.survival.add(provision[, count]) -> the new count */
HOST_FUNCTION(host_add)
{
	g_autoptr(GError) local = NULL;
	LfSurvival *s;
	const gchar *id;
	gdouble count;
	gint result;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.add", n_args, 1, 2, error))
		return FALSE;
	id = lf_script_require_string("lf.survival.add", args, 0, error);
	if (id == NULL)
		return FALSE;
	count = 1.0;
	if (n_args == 2 && !lf_script_require_number("lf.survival.add", args, 1, &count, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.add", error);
	if (s == NULL)
		return FALSE;
	result = lf_survival_add(s, id, (gint)count, &local);
	if (result < 0)
		return refused(error, g_steal_pointer(&local), "lf.survival.add");
	lf_script_return_int(return_value, result);
	return TRUE;
}

/* lf.survival.provisions() -> "id:count,..." of every provision of the table */
HOST_FUNCTION(host_provisions)
{
	g_auto(GStrv) ids = NULL;
	GString *out;
	LfSurvival *s;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.provisions", n_args, 0, 0, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.provisions", error);
	if (s == NULL)
		return FALSE;
	ids = lf_survival_get_provisions(s);
	out = g_string_new(NULL);
	for (i = 0; ids[i] != NULL; i++)
		g_string_append_printf(out, "%s%s:%d", i > 0 ? "," : "", ids[i], lf_survival_get_count(s, ids[i]));
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

/* lf.survival.starting_pack() -> true: the table's starting pack is added */
HOST_FUNCTION(host_starting_pack)
{
	LfSurvival *s;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.starting_pack", n_args, 0, 0, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.starting_pack", error);
	if (s == NULL)
		return FALSE;
	lf_survival_give_starting_pack(s);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.survival.eat(provision) -> true (raises when refused) */
HOST_FUNCTION(host_eat)
{
	g_autoptr(GError) local = NULL;
	LfSurvival *s;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.eat", n_args, 1, 1, error))
		return FALSE;
	id = lf_script_require_string("lf.survival.eat", args, 0, error);
	if (id == NULL)
		return FALSE;
	s = require_survival(user_data, "lf.survival.eat", error);
	if (s == NULL)
		return FALSE;
	if (!lf_survival_eat(s, id, &local))
		return refused(error, g_steal_pointer(&local), "lf.survival.eat");
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.survival.eat_bag_food(material) -> whether it is a known food (U13.1's meals) */
HOST_FUNCTION(host_eat_bag_food)
{
	LfSurvival *s;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.eat_bag_food", n_args, 1, 1, error))
		return FALSE;
	id = lf_script_require_string("lf.survival.eat_bag_food", args, 0, error);
	if (id == NULL)
		return FALSE;
	s = require_survival(user_data, "lf.survival.eat_bag_food", error);
	if (s == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_survival_eat_bag_food(s, id));
	return TRUE;
}

/* lf.survival.drink() -> true: from water here, else a waterskin */
HOST_FUNCTION(host_drink)
{
	g_autoptr(GError) local = NULL;
	LfSurvival *s;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.drink", n_args, 0, 0, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.drink", error);
	if (s == NULL)
		return FALSE;
	if (!lf_survival_drink(s, &local))
		return refused(error, g_steal_pointer(&local), "lf.survival.drink");
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.survival.use() -> true: the survival key (drink here, else the worse need) */
HOST_FUNCTION(host_use)
{
	g_autoptr(GError) local = NULL;
	LfSurvival *s;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.use", n_args, 0, 0, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.use", error);
	if (s == NULL)
		return FALSE;
	if (!lf_survival_use(s, &local))
		return refused(error, g_steal_pointer(&local), "lf.survival.use");
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.survival.water() -> whether the player stands at a water source */
HOST_FUNCTION(host_water)
{
	LfSurvival *s;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.water", n_args, 0, 0, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.water", error);
	if (s == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_survival_find_water(s));
	return TRUE;
}

/* lf.survival.camp([hours]) -> true: the camp's rest started (8 hours by default) */
HOST_FUNCTION(host_camp)
{
	g_autoptr(GError) local = NULL;
	LfSurvival *s;
	gdouble hours;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.camp", n_args, 0, 1, error))
		return FALSE;
	hours = 8.0;
	if (n_args == 1 && !lf_script_require_number("lf.survival.camp", args, 0, &hours, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.camp", error);
	if (s == NULL)
		return FALSE;
	if (!lf_survival_camp(s, (gint)hours, &local))
		return refused(error, g_steal_pointer(&local), "lf.survival.camp");
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.survival.rest_kind() -> how the running rest sleeps ("none" awake) */
HOST_FUNCTION(host_rest_kind)
{
	LfSurvival *s;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.rest_kind", n_args, 0, 0, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.rest_kind", error);
	if (s == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_SURVIVAL_REST_KIND,
	                                                      (gint)lf_survival_get_rest_kind(s)));
	return TRUE;
}

/* lf.survival.campfire() -> true: a campfire burns a pace ahead */
HOST_FUNCTION(host_campfire)
{
	g_autoptr(GError) local = NULL;
	LfSurvival *s;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.campfire", n_args, 0, 0, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.campfire", error);
	if (s == NULL)
		return FALSE;
	if (!lf_survival_place_campfire(s, &local))
		return refused(error, g_steal_pointer(&local), "lf.survival.campfire");
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.survival.add_fire(x, y, z[, hours]) -> the fire's index */
HOST_FUNCTION(host_add_fire)
{
	LfSurvival *s;
	gfloat position[3];
	gdouble hours;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.add_fire", n_args, 3, 4, error) ||
	    !lf_script_require_position("lf.survival.add_fire", args, 0, position, error))
		return FALSE;
	hours = 8.0;
	if (n_args == 4 && !lf_script_require_number("lf.survival.add_fire", args, 3, &hours, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.add_fire", error);
	if (s == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_survival_add_fire(s, position, hours));
	return TRUE;
}

/* lf.survival.fires() -> campfires burning in this space */
HOST_FUNCTION(host_fires)
{
	LfSurvival *s;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.fires", n_args, 0, 0, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.fires", error);
	if (s == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_survival_get_fire_count(s));
	return TRUE;
}

/* lf.survival.fire(index) -> "x y z hours-left", nil past the end */
HOST_FUNCTION(host_fire)
{
	g_autofree gchar *text = NULL;
	LfSurvival *s;
	gfloat position[3];
	gdouble index;
	gdouble hours;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.fire", n_args, 1, 1, error) ||
	    !lf_script_require_number("lf.survival.fire", args, 0, &index, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.fire", error);
	if (s == NULL)
		return FALSE;
	if (index < 0.0 || !lf_survival_get_fire(s, (guint)index, position, &hours))
		return TRUE;
	text = g_strdup_printf("%.2f %.2f %.2f %.2f", position[0], position[1], position[2], hours);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.survival.heat(x, y, z) -> the fires' warmth at a point */
HOST_FUNCTION(host_heat)
{
	LfSurvival *s;
	gfloat position[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.heat", n_args, 3, 3, error) ||
	    !lf_script_require_position("lf.survival.heat", args, 0, position, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.heat", error);
	if (s == NULL)
		return FALSE;
	lf_script_return_double(return_value, lf_survival_get_heat_at(s, position));
	return TRUE;
}

/* lf.survival.menu([region, climate]) -> the tavern menu's id (here, or of a place) */
HOST_FUNCTION(host_menu)
{
	LfSurvival *s;
	gdouble region;
	gdouble climate;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.menu", n_args, 0, 2, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.menu", error);
	if (s == NULL)
		return FALSE;
	if (n_args == 0) {
		lf_script_return_string(return_value, lf_survival_get_local_menu_id(s));
		return TRUE;
	}
	climate = 0.0;
	if (!lf_script_require_number("lf.survival.menu", args, 0, &region, error) ||
	    (n_args == 2 && !lf_script_require_number("lf.survival.menu", args, 1, &climate, error)))
		return FALSE;
	lf_script_return_string(return_value, lf_survival_get_menu_id(s, (gint)region, (gint)climate));
	return TRUE;
}

/* lf.survival.menu_rows(menu) -> "Name (price)" rows joined by ";", nil for an unknown menu */
HOST_FUNCTION(host_menu_rows)
{
	g_auto(GStrv) rows = NULL;
	g_autofree gchar *text = NULL;
	LfSurvival *s;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.menu_rows", n_args, 1, 1, error))
		return FALSE;
	id = lf_script_require_string("lf.survival.menu_rows", args, 0, error);
	if (id == NULL)
		return FALSE;
	s = require_survival(user_data, "lf.survival.menu_rows", error);
	if (s == NULL)
		return FALSE;
	rows = lf_survival_get_menu_rows(s, id);
	if (rows == NULL)
		return TRUE;
	text = g_strjoinv(";", rows);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.survival.buy(menu, row) -> true (raises when refused) */
HOST_FUNCTION(host_buy)
{
	g_autoptr(GError) local = NULL;
	LfSurvival *s;
	const gchar *id;
	gdouble row;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.buy", n_args, 2, 2, error))
		return FALSE;
	id = lf_script_require_string("lf.survival.buy", args, 0, error);
	if (id == NULL || !lf_script_require_number("lf.survival.buy", args, 1, &row, error))
		return FALSE;
	s = require_survival(user_data, "lf.survival.buy", error);
	if (s == NULL)
		return FALSE;
	if (row < 0.0 || !lf_survival_buy(s, id, (guint)row, NULL, &local)) {
		if (local == NULL)
			g_set_error(&local, LF_ERROR, LF_ERROR_NOT_FOUND, "no row %g", row);
		return refused(error, g_steal_pointer(&local), "lf.survival.buy");
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* gaps (G10): the windowed game's UI, or NULL with @error set */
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

/* lf.survival.window() -> whether the survival page opened (gaps, G10) */
HOST_FUNCTION(host_window)
{
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.window", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.survival.window", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_survival_window_open(ui));
	return TRUE;
}

/* lf.survival.window_lines() -> the open page's rows, "\n" joined (nil when closed) */
HOST_FUNCTION(host_window_lines)
{
	g_autoptr(GString) text = NULL;
	LfUiManager *ui;
	guint row;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.window_lines", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.survival.window_lines", error);
	if (ui == NULL)
		return FALSE;
	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SURVIVAL))
		return TRUE;
	text = g_string_new(NULL);
	for (row = 0; row < LF_UI_SURVIVAL_WINDOW_ROWS; row++) {
		g_autofree gchar *line = lf_ui_survival_window_get_line(ui, row);

		g_string_append_printf(text, "%s%s", row > 0 ? "\n" : "", line != NULL ? line : "");
	}
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

/* lf.survival.window_click(part) -> whether the page's button ("Use", "Item", ...) was clicked */
HOST_FUNCTION(host_window_click)
{
	LfUiManager *ui;
	const gchar *part;

	(void)scripting;
	if (!lf_script_check_arity("lf.survival.window_click", n_args, 1, 1, error))
		return FALSE;
	part = lf_script_require_string("lf.survival.window_click", args, 0, error);
	if (part == NULL)
		return FALSE;
	ui = require_ui(user_data, "lf.survival.window_click", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_survival_window_click(ui, part));
	return TRUE;
}

/* lf.survival.window_status() -> the page's status line (nil when closed or empty) */
HOST_FUNCTION(host_window_status)
{
	LfUiManager *ui;
	const gchar *status;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.survival.window_status", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.survival.window_status", error);
	if (ui == NULL)
		return FALSE;
	status = lf_ui_survival_window_get_status(ui);
	if (status != NULL)
		lf_script_return_string(return_value, status);
	return TRUE;
}

const LfHostFunction lf_script_api_survival_functions[] = {
	{ "lf_survival_enabled", host_enabled },
	{ "lf_survival_get", host_get },
	{ "lf_survival_set", host_set },
	{ "lf_survival_stage", host_stage },
	{ "lf_survival_level", host_level },
	{ "lf_survival_status", host_status },
	{ "lf_survival_temperature", host_temperature },
	{ "lf_survival_natural", host_natural },
	{ "lf_survival_warmth", host_warmth },
	{ "lf_survival_advance", host_advance },
	{ "lf_survival_penalty", host_penalty },
	{ "lf_survival_count", host_count },
	{ "lf_survival_add", host_add },
	{ "lf_survival_provisions", host_provisions },
	{ "lf_survival_starting_pack", host_starting_pack },
	{ "lf_survival_eat", host_eat },
	{ "lf_survival_eat_bag_food", host_eat_bag_food },
	{ "lf_survival_drink", host_drink },
	{ "lf_survival_use", host_use },
	{ "lf_survival_water", host_water },
	{ "lf_survival_camp", host_camp },
	{ "lf_survival_rest_kind", host_rest_kind },
	{ "lf_survival_campfire", host_campfire },
	{ "lf_survival_add_fire", host_add_fire },
	{ "lf_survival_fires", host_fires },
	{ "lf_survival_fire", host_fire },
	{ "lf_survival_heat", host_heat },
	{ "lf_survival_menu", host_menu },
	{ "lf_survival_menu_rows", host_menu_rows },
	{ "lf_survival_buy", host_buy },
	{ "lf_survival_window", host_window },
	{ "lf_survival_window_lines", host_window_lines },
	{ "lf_survival_window_click", host_window_click },
	{ "lf_survival_window_status", host_window_status },
	{ NULL, NULL }
};

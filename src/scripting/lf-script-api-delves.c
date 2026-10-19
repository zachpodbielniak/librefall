/*
 * lf-script-api-delves.c - lf.delves.*: delves (M12, U12.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.delves and the flat names lf_delves_*: the week and its affixes,
 * the board's delves, a delve's layout, starting and leaving a run, the
 * run's tier, affixes, kills, objective and keeper, progress (best tier,
 * completions, keys, the journey), the companion (role, level, talents)
 * and the delve window.  Lists cross the bridge as text: sites as
 * "region,location,bountiful,name;..." (bountiful 1 or 0), a layout as
 * "name x z start;..." (start 1 or 0).  See docs/mods/scripting-api.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* every host function has the same shape */
#define HOST(fn) \
	static gboolean \
	fn( \
		LrgScripting  *scripting, \
		guint          n_args, \
		const GValue  *args, \
		GValue        *return_value, \
		gpointer       user_data, \
		GError       **error \
	)

/* =========================================================================
 * Helpers
 * ========================================================================= */

/* the session's delves (LF_ERROR_UNSUPPORTED without them) */
static LfDelves *
require_delves(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfDelves *delves;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	delves = lf_delves_get_for_session(session);
	if (delves == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no delves", name);
	return delves;
}

/* argument @index as an integer */
static gboolean
require_int(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	gint64        *out,
	GError       **error
){
	if (!lf_script_value_get_int64(&args[index], out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument %u must be a number", name, index + 1);
		return FALSE;
	}
	return TRUE;
}

/* the game's windows (LF_ERROR_UNSUPPORTED headless) */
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

/* "region,location,bountiful,name;..." */
static gchar *
sites_text(GPtrArray *sites)
{
	GString *text;
	guint i;

	text = g_string_new(NULL);
	for (i = 0; sites != NULL && i < sites->len; i++) {
		const LfDelveSite *site;

		site = (const LfDelveSite *)g_ptr_array_index(sites, i);
		g_string_append_printf(text, "%s%d,%d,%d,%s", i > 0 ? ";" : "", site->region, site->location,
		                       site->bountiful ? 1 : 0, site->name);
	}
	return g_string_free(text, FALSE);
}

/* the common "no argument, one number" accessor */
#define GETTER_INT(fn, script_name, expr) \
	HOST(fn) \
	{ \
		LfDelves *delves; \
		\
		(void)scripting; \
		(void)args; \
		if (!lf_script_check_arity(script_name, n_args, 0, 0, error)) \
			return FALSE; \
		delves = require_delves(user_data, script_name, error); \
		if (delves == NULL) \
			return FALSE; \
		lf_script_return_int(return_value, (gint64)(expr)); \
		return TRUE; \
	}

#define GETTER_BOOL(fn, script_name, expr) \
	HOST(fn) \
	{ \
		LfDelves *delves; \
		\
		(void)scripting; \
		(void)args; \
		if (!lf_script_check_arity(script_name, n_args, 0, 0, error)) \
			return FALSE; \
		delves = require_delves(user_data, script_name, error); \
		if (delves == NULL) \
			return FALSE; \
		lf_script_return_boolean(return_value, (expr)); \
		return TRUE; \
	}

/* =========================================================================
 * The week and the board
 * ========================================================================= */

GETTER_BOOL(host_delves_enabled, "lf.delves.enabled", lf_delves_is_enabled(delves))
GETTER_BOOL(host_delves_board_available, "lf.delves.board_available", lf_delves_board_available(delves))
GETTER_INT(host_delves_week, "lf.delves.week", lf_delves_get_week(delves))

/* lf.delves.week_affixes() -> "darkness,swift" */
HOST(host_delves_week_affixes)
{
	g_autofree gchar *text = NULL;
	LfDelves *delves;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.delves.week_affixes", n_args, 0, 0, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.week_affixes", error);
	if (delves == NULL)
		return FALSE;
	text = lf_delve_affixes_to_string(lf_delves_get_week_affixes(delves));
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.delves.affixes(tier) -> the affixes a run at the tier would have */
HOST(host_delves_affixes)
{
	g_autofree gchar *text = NULL;
	LfDelves *delves;
	gint64 tier;

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.affixes", n_args, 1, 1, error) ||
	    !require_int("lf.delves.affixes", args, 0, &tier, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.affixes", error);
	if (delves == NULL)
		return FALSE;
	text = lf_delve_affixes_to_string(lf_delves_affixes_for_tier(delves, (gint)tier));
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.delves.sites() -> the board, "region,location,bountiful,name;..." */
HOST(host_delves_sites)
{
	g_autoptr(GPtrArray) sites = NULL;
	g_autofree gchar *text = NULL;
	LfDelves *delves;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.delves.sites", n_args, 0, 0, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.sites", error);
	if (delves == NULL)
		return FALSE;
	sites = lf_delves_list_sites(delves);
	text = sites_text(sites);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.delves.region_sites(region) -> every delve of a region */
HOST(host_delves_region_sites)
{
	g_autoptr(GPtrArray) sites = NULL;
	g_autofree gchar *text = NULL;
	LfDelves *delves;
	gint64 region;

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.region_sites", n_args, 1, 1, error) ||
	    !require_int("lf.delves.region_sites", args, 0, &region, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.region_sites", error);
	if (delves == NULL)
		return FALSE;
	sites = lf_delves_list_region_sites(delves, (gint)region, error);
	if (sites == NULL)
		return FALSE;
	text = sites_text(sites);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.delves.layout(region, location) -> "name x z start;..." */
HOST(host_delves_layout)
{
	g_autofree LfDungeonBlock *layout = NULL;
	LfDelves *delves;
	GString *text;
	gint64 region;
	gint64 location;
	guint n;
	guint i;

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.layout", n_args, 2, 2, error) ||
	    !require_int("lf.delves.layout", args, 0, &region, error) ||
	    !require_int("lf.delves.layout", args, 1, &location, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.layout", error);
	if (delves == NULL)
		return FALSE;
	layout = lf_delves_build_layout(delves, (gint)region, (gint)location, &n, error);
	if (layout == NULL)
		return FALSE;
	text = g_string_new(NULL);
	for (i = 0; i < n; i++)
		g_string_append_printf(text, "%s%s %d %d %d", i > 0 ? ";" : "", layout[i].block_name, layout[i].x,
		                       layout[i].z, layout[i].is_starting_block ? 1 : 0);
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* =========================================================================
 * A run
 * ========================================================================= */

/* lf.delves.start(region, location, tier[, party]) -> true (raises on refusal) */
HOST(host_delves_start)
{
	LfDelves *delves;
	gint64 region;
	gint64 location;
	gint64 tier;
	gint64 party;

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.start", n_args, 3, 4, error) ||
	    !require_int("lf.delves.start", args, 0, &region, error) ||
	    !require_int("lf.delves.start", args, 1, &location, error) ||
	    !require_int("lf.delves.start", args, 2, &tier, error))
		return FALSE;
	party = 1;
	if (n_args > 3 && !require_int("lf.delves.start", args, 3, &party, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.start", error);
	if (delves == NULL || !lf_delves_start(delves, (gint)region, (gint)location, (gint)tier,
	                                       (guint)CLAMP(party, 0, G_MAXUINT), error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.delves.leave() -> true (raises without a run) */
HOST(host_delves_leave)
{
	LfDelves *delves;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.delves.leave", n_args, 0, 0, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.leave", error);
	if (delves == NULL || !lf_delves_leave(delves, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

GETTER_BOOL(host_delves_in_run, "lf.delves.in_run", lf_delves_in_run(delves))
GETTER_INT(host_delves_tier, "lf.delves.tier", lf_delves_get_run_tier(delves))
GETTER_BOOL(host_delves_bountiful, "lf.delves.bountiful", lf_delves_get_run_bountiful(delves))
GETTER_INT(host_delves_kills, "lf.delves.kills", lf_delves_get_run_kills(delves))
GETTER_INT(host_delves_foes, "lf.delves.foes", lf_delves_get_run_foes(delves))
GETTER_INT(host_delves_reachable, "lf.delves.reachable", lf_delves_get_run_reachable(delves))
GETTER_INT(host_delves_objective, "lf.delves.objective", lf_delves_get_run_objective(delves))
GETTER_BOOL(host_delves_complete, "lf.delves.complete", lf_delves_is_run_complete(delves))
GETTER_INT(host_delves_party, "lf.delves.party", lf_delves_get_run_party(delves))

/* lf.delves.run_affixes() -> the run's affixes */
HOST(host_delves_run_affixes)
{
	g_autofree gchar *text = NULL;
	LfDelves *delves;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.delves.run_affixes", n_args, 0, 0, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.run_affixes", error);
	if (delves == NULL)
		return FALSE;
	text = lf_delve_affixes_to_string(lf_delves_get_run_affixes(delves));
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.delves.keeper() -> the keeper's load id, nil before it came */
HOST(host_delves_keeper)
{
	LfDelves *delves;
	guint64 keeper;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.delves.keeper", n_args, 0, 0, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.keeper", error);
	if (delves == NULL)
		return FALSE;
	keeper = lf_delves_get_keeper(delves);
	if (keeper != 0 && keeper != G_MAXUINT64)
		lf_script_return_load_id(return_value, keeper);
	return TRUE;
}

/* lf.delves.board_spot(index) -> "x y z" of the placed board (0) or
 * stone (1) at the player's location, nil when it does not stand (G9) */
HOST(host_delves_board_spot)
{
	LfDelves *delves;
	gint64 index;
	gfloat at[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.board_spot", n_args, 1, 1, error) ||
	    !require_int("lf.delves.board_spot", args, 0, &index, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.board_spot", error);
	if (delves == NULL)
		return FALSE;
	if (index >= 0 && index < LF_DELVES_N_BOARD_SPOTS && lf_delves_get_board_spot(delves, (guint)index, at)) {
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("%.3f %.3f %.3f", (gdouble)at[0], (gdouble)at[1], (gdouble)at[2]);
		lf_script_return_string(return_value, text);
	}
	return TRUE;
}

/* lf.delves.rewards() -> the last completion's reward line, nil before any */
HOST(host_delves_rewards)
{
	LfDelves *delves;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.delves.rewards", n_args, 0, 0, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.rewards", error);
	if (delves == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_delves_get_run_rewards(delves));
	return TRUE;
}

/* =========================================================================
 * Progress
 * ========================================================================= */

GETTER_INT(host_delves_best_tier, "lf.delves.best_tier", lf_delves_get_best_tier(delves))
GETTER_INT(host_delves_keys, "lf.delves.keys", lf_delves_get_keys(delves))
GETTER_INT(host_delves_journey_xp, "lf.delves.journey_xp", lf_delves_get_journey_xp(delves))
GETTER_INT(host_delves_journey_level, "lf.delves.journey_level", lf_delves_get_journey_level(delves))

/* lf.delves.set_best_tier(tier) -> true (scripts and tests: the tiers above
 * open); raises for a grant without delves.grant-tiers (G9) */
HOST(host_delves_set_best_tier)
{
	LfDelves *delves;
	gint64 tier;

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.set_best_tier", n_args, 1, 1, error) ||
	    !require_int("lf.delves.set_best_tier", args, 0, &tier, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.set_best_tier", error);
	if (delves == NULL)
		return FALSE;
	if (!lf_delves_set_best_tier(delves, (gint)CLAMP(tier, 0, LF_DELVE_MAX_TIER), error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.delves.completions([tier]) -> runs completed (at the tier, or all) */
HOST(host_delves_completions)
{
	LfDelves *delves;
	gint64 tier;

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.completions", n_args, 0, 1, error))
		return FALSE;
	tier = 0;
	if (n_args > 0 && !require_int("lf.delves.completions", args, 0, &tier, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.completions", error);
	if (delves == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_delves_get_completions(delves, (gint)tier));
	return TRUE;
}

/* lf.delves.add_keys(n) -> keys held now */
HOST(host_delves_add_keys)
{
	LfDelves *delves;
	gint64 count;

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.add_keys", n_args, 1, 1, error) ||
	    !require_int("lf.delves.add_keys", args, 0, &count, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.add_keys", error);
	if (delves == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_delves_add_keys(delves, (gint)CLAMP(count, -100, 100)));
	return TRUE;
}

/* lf.delves.add_journey_xp(xp) -> journey levels gained */
HOST(host_delves_add_journey_xp)
{
	LfDelves *delves;
	gint64 xp;

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.add_journey_xp", n_args, 1, 1, error) ||
	    !require_int("lf.delves.add_journey_xp", args, 0, &xp, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.add_journey_xp", error);
	if (delves == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_delves_add_journey_xp(delves, xp));
	return TRUE;
}

/* =========================================================================
 * The companion
 * ========================================================================= */

GETTER_INT(host_delves_companion_level, "lf.delves.companion_level", lf_delves_get_companion_level(delves))
GETTER_INT(host_delves_companion_xp, "lf.delves.companion_xp", lf_delves_get_companion_xp(delves))
GETTER_INT(host_delves_talent_points, "lf.delves.talent_points", lf_delves_get_free_talent_points(delves))
GETTER_BOOL(host_delves_companion_downed, "lf.delves.companion_downed", lf_delves_is_companion_downed(delves))

/* lf.delves.role() -> "healer", "tank" or "damage" */
HOST(host_delves_role)
{
	LfDelves *delves;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.delves.role", n_args, 0, 0, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.role", error);
	if (delves == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_DELVE_ROLE, (gint)lf_delves_get_companion_role(delves)));
	return TRUE;
}

/* lf.delves.set_role(nick) -> true */
HOST(host_delves_set_role)
{
	LfDelves *delves;
	const gchar *nick;
	gint role;

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.set_role", n_args, 1, 1, error))
		return FALSE;
	nick = lf_script_require_string("lf.delves.set_role", args, 0, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_DELVE_ROLE, nick, &role)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.delves.set_role: unknown role \"%s\"", nick);
		return FALSE;
	}
	delves = require_delves(user_data, "lf.delves.set_role", error);
	if (delves == NULL)
		return FALSE;
	lf_delves_set_companion_role(delves, (LfDelveRole)role);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.delves.companion() -> the companion's load id, nil outside a delve */
HOST(host_delves_companion)
{
	LfDelves *delves;
	LfEnemy *companion;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.delves.companion", n_args, 0, 0, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.companion", error);
	if (delves == NULL)
		return FALSE;
	companion = lf_delves_get_companion(delves);
	if (companion != NULL)
		lf_script_return_load_id(return_value, lf_entity_get_load_id(LF_ENTITY(companion)));
	return TRUE;
}

/* lf.delves.add_companion_xp(xp) -> levels gained */
HOST(host_delves_add_companion_xp)
{
	LfDelves *delves;
	gint64 xp;

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.add_companion_xp", n_args, 1, 1, error) ||
	    !require_int("lf.delves.add_companion_xp", args, 0, &xp, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.add_companion_xp", error);
	if (delves == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_delves_add_companion_xp(delves, xp));
	return TRUE;
}

/* lf.delves.talent(id) -> its rank (raises for an unknown id) */
HOST(host_delves_talent)
{
	LfDelves *delves;
	const gchar *id;
	gint rank;

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.talent", n_args, 1, 1, error))
		return FALSE;
	id = lf_script_require_string("lf.delves.talent", args, 0, error);
	if (id == NULL)
		return FALSE;
	delves = require_delves(user_data, "lf.delves.talent", error);
	if (delves == NULL)
		return FALSE;
	rank = lf_delves_get_talent_rank(delves, id);
	if (rank < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.delves.talent: no talent \"%s\"", id);
		return FALSE;
	}
	lf_script_return_int(return_value, rank);
	return TRUE;
}

/* lf.delves.spend_talent(id) -> true (raises on refusal) */
HOST(host_delves_spend_talent)
{
	LfDelves *delves;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.spend_talent", n_args, 1, 1, error))
		return FALSE;
	id = lf_script_require_string("lf.delves.spend_talent", args, 0, error);
	if (id == NULL)
		return FALSE;
	delves = require_delves(user_data, "lf.delves.spend_talent", error);
	if (delves == NULL || !lf_delves_spend_talent(delves, id, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.delves.reset_talents() -> true */
HOST(host_delves_reset_talents)
{
	LfDelves *delves;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.delves.reset_talents", n_args, 0, 0, error))
		return FALSE;
	delves = require_delves(user_data, "lf.delves.reset_talents", error);
	if (delves == NULL)
		return FALSE;
	lf_delves_reset_talents(delves);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* =========================================================================
 * The window
 * ========================================================================= */

/* lf.delves.open_board() -> whether the delve window opened */
HOST(host_delves_open_board)
{
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.delves.open_board", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.delves.open_board", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_delves_open(ui));
	return TRUE;
}

/* lf.delves.board_line(row) -> a line of the open window, nil else */
HOST(host_delves_board_line)
{
	LfUiManager *ui;
	gint64 row;

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.board_line", n_args, 1, 1, error) ||
	    !require_int("lf.delves.board_line", args, 0, &row, error))
		return FALSE;
	ui = require_ui(user_data, "lf.delves.board_line", error);
	if (ui == NULL)
		return FALSE;
	if (row >= 0 && row < LF_UI_DELVES_ROWS)
		lf_script_return_string(return_value, lf_ui_delves_get_line(ui, (guint)row));
	return TRUE;
}

/* lf.delves.board_tier(tier) -> the tier the window chose */
HOST(host_delves_board_tier)
{
	LfUiManager *ui;
	gint64 tier;

	(void)scripting;
	if (!lf_script_check_arity("lf.delves.board_tier", n_args, 1, 1, error) ||
	    !require_int("lf.delves.board_tier", args, 0, &tier, error))
		return FALSE;
	ui = require_ui(user_data, "lf.delves.board_tier", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_ui_delves_set_tier(ui, (gint)CLAMP(tier, -100, 100)));
	return TRUE;
}

/* lf.delves.board_enter() -> whether the window's Enter started a run */
HOST(host_delves_board_enter)
{
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.delves.board_enter", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.delves.board_enter", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_delves_enter(ui));
	return TRUE;
}

const LfHostFunction lf_script_api_delves_functions[] = {
	{ "lf_delves_enabled", host_delves_enabled },
	{ "lf_delves_board_available", host_delves_board_available },
	{ "lf_delves_week", host_delves_week },
	{ "lf_delves_week_affixes", host_delves_week_affixes },
	{ "lf_delves_affixes", host_delves_affixes },
	{ "lf_delves_sites", host_delves_sites },
	{ "lf_delves_region_sites", host_delves_region_sites },
	{ "lf_delves_layout", host_delves_layout },
	{ "lf_delves_start", host_delves_start },
	{ "lf_delves_leave", host_delves_leave },
	{ "lf_delves_in_run", host_delves_in_run },
	{ "lf_delves_tier", host_delves_tier },
	{ "lf_delves_run_affixes", host_delves_run_affixes },
	{ "lf_delves_bountiful", host_delves_bountiful },
	{ "lf_delves_party", host_delves_party },
	{ "lf_delves_kills", host_delves_kills },
	{ "lf_delves_foes", host_delves_foes },
	{ "lf_delves_reachable", host_delves_reachable },
	{ "lf_delves_objective", host_delves_objective },
	{ "lf_delves_keeper", host_delves_keeper },
	{ "lf_delves_complete", host_delves_complete },
	{ "lf_delves_rewards", host_delves_rewards },
	{ "lf_delves_board_spot", host_delves_board_spot },
	{ "lf_delves_best_tier", host_delves_best_tier },
	{ "lf_delves_set_best_tier", host_delves_set_best_tier },
	{ "lf_delves_completions", host_delves_completions },
	{ "lf_delves_keys", host_delves_keys },
	{ "lf_delves_add_keys", host_delves_add_keys },
	{ "lf_delves_journey_xp", host_delves_journey_xp },
	{ "lf_delves_journey_level", host_delves_journey_level },
	{ "lf_delves_add_journey_xp", host_delves_add_journey_xp },
	{ "lf_delves_role", host_delves_role },
	{ "lf_delves_set_role", host_delves_set_role },
	{ "lf_delves_companion", host_delves_companion },
	{ "lf_delves_companion_level", host_delves_companion_level },
	{ "lf_delves_companion_xp", host_delves_companion_xp },
	{ "lf_delves_add_companion_xp", host_delves_add_companion_xp },
	{ "lf_delves_companion_downed", host_delves_companion_downed },
	{ "lf_delves_talent", host_delves_talent },
	{ "lf_delves_talent_points", host_delves_talent_points },
	{ "lf_delves_spend_talent", host_delves_spend_talent },
	{ "lf_delves_reset_talents", host_delves_reset_talents },
	{ "lf_delves_open_board", host_delves_open_board },
	{ "lf_delves_board_line", host_delves_board_line },
	{ "lf_delves_board_tier", host_delves_board_tier },
	{ "lf_delves_board_enter", host_delves_board_enter },
	{ NULL, NULL }
};

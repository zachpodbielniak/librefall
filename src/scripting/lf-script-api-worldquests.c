/*
 * lf-script-api-worldquests.c - lf.worldquests.*: world quest boards (M13, U13.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.worldquests and the flat names lf_worldquests_*: the boards, one
 * quest's state, taking up and finishing quests, the emissary, the
 * mounts earned, the mods' own templates and the board window.  Quests
 * are named by uid as a decimal string (they do not fit script numbers);
 * an unknown uid raises LF_ERROR_NOT_FOUND.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* =========================================================================
 * Helpers
 * ========================================================================= */

/* the session's boards (LF_ERROR_UNSUPPORTED without them) */
static LfWorldQuests *
require_boards(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfWorldQuests *boards;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	boards = lf_world_quests_get_for_session(session);
	if (boards == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no world quest boards", name);
	return boards;
}

/* argument @index as a world quest still on a board */
static LfWorldQuest *
require_quest(
	gpointer       user_data,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfWorldQuests *boards;
	LfWorldQuest *quest;
	guint64 uid;

	boards = require_boards(user_data, name, error);
	if (boards == NULL)
		return NULL;
	if (!lf_script_require_load_id(name, args, index, &uid, error))
		return NULL;
	quest = lf_world_quests_find(boards, uid);
	if (quest == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no world quest %" G_GUINT64_FORMAT, name, uid);
	return quest;
}

/* argument @index as a region index */
static gboolean
require_region(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	gint          *out,
	GError       **error
){
	gint64 value;

	if (!lf_script_value_get_int64(&args[index], &value) || value < 0 || value >= LF_REGION_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument %u must be a region index", name, index + 1);
		return FALSE;
	}
	*out = (gint)value;
	return TRUE;
}

/* the uids of @quests as "a,b,c" */
static gchar *
join_uids(GPtrArray *quests)
{
	GString *text;
	guint i;

	text = g_string_new(NULL);
	for (i = 0; i < quests->len; i++)
		g_string_append_printf(text, "%s%" G_GUINT64_FORMAT, i > 0 ? "," : "",
		                       lf_world_quest_get_uid((LfWorldQuest *)g_ptr_array_index(quests, i)));
	return g_string_free(text, FALSE);
}

static guint64
now_of(gpointer user_data)
{
	LfSession *session;

	session = LF_SCRIPT_API(user_data)->session;
	return session != NULL ? (guint64)lf_world_time_to_seconds(lf_session_get_world_time(session)) : 0;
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

/* =========================================================================
 * The boards
 * ========================================================================= */

/* lf.worldquests.enabled() -> worldquests.enabled */
static gboolean
host_wq_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldQuests *boards;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.worldquests.enabled", n_args, 0, 0, error))
		return FALSE;
	boards = require_boards(user_data, "lf.worldquests.enabled", error);
	if (boards == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_world_quests_is_enabled(boards));
	return TRUE;
}

/* lf.worldquests.regions() -> "0,17": the regions with a board */
static gboolean
host_wq_regions(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GArray) regions = NULL;
	g_autoptr(GString) text = NULL;
	LfWorldQuests *boards;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.worldquests.regions", n_args, 0, 0, error))
		return FALSE;
	boards = require_boards(user_data, "lf.worldquests.regions", error);
	if (boards == NULL)
		return FALSE;
	regions = lf_world_quests_get_regions(boards);
	text = g_string_new(NULL);
	for (i = 0; i < regions->len; i++)
		g_string_append_printf(text, "%s%d", i > 0 ? "," : "", g_array_index(regions, gint, i));
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

/* lf.worldquests.board(region) -> "uid,uid": the region's quests by slot
 * (its board rolled now when it has none) */
static gboolean
host_wq_board(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) board = NULL;
	g_autofree gchar *text = NULL;
	LfWorldQuests *boards;
	gint region;

	(void)scripting;
	if (!lf_script_check_arity("lf.worldquests.board", n_args, 1, 1, error))
		return FALSE;
	boards = require_boards(user_data, "lf.worldquests.board", error);
	if (boards == NULL || !require_region("lf.worldquests.board", args, 0, &region, error))
		return FALSE;
	lf_world_quests_roll_board(boards, region, now_of(user_data));
	board = lf_world_quests_get_board(boards, region);
	text = join_uids(board);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.worldquests.active() -> "uid,uid": the quests taken up */
static gboolean
host_wq_active(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) active = NULL;
	g_autofree gchar *text = NULL;
	LfWorldQuests *boards;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.worldquests.active", n_args, 0, 0, error))
		return FALSE;
	boards = require_boards(user_data, "lf.worldquests.active", error);
	if (boards == NULL)
		return FALSE;
	active = lf_world_quests_get_active(boards);
	text = join_uids(active);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.worldquests.update() -> the quests replaced (the clock now) */
static gboolean
host_wq_update(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldQuests *boards;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.worldquests.update", n_args, 0, 0, error))
		return FALSE;
	boards = require_boards(user_data, "lf.worldquests.update", error);
	if (boards == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_world_quests_update(boards, now_of(user_data)));
	return TRUE;
}

/* =========================================================================
 * One quest
 * ========================================================================= */

/* lf.worldquests.info(uid, field) -> one field of a quest:
 * "title", "kind", "state", "template", "region", "region-name",
 * "location", "time-left", "progress", "total", "objective", "rewards",
 * "map" ("x,y") */
static gboolean
host_wq_info(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldQuestObjective *objective;
	LfWorldQuest *quest;
	const gchar *field;

	(void)scripting;
	if (!lf_script_check_arity("lf.worldquests.info", n_args, 2, 2, error))
		return FALSE;
	quest = require_quest(user_data, "lf.worldquests.info", args, 0, error);
	field = quest != NULL ? lf_script_require_string("lf.worldquests.info", args, 1, error) : NULL;
	if (field == NULL)
		return FALSE;
	objective = lf_world_quest_get_objective(quest);
	if (g_strcmp0(field, "title") == 0) {
		lf_script_return_string(return_value, lf_world_quest_get_title(quest));
	} else if (g_strcmp0(field, "kind") == 0) {
		lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_WORLD_QUEST_KIND,
		                                                      (gint)lf_world_quest_get_template(quest)->kind));
	} else if (g_strcmp0(field, "state") == 0) {
		lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_WORLD_QUEST_STATE,
		                                                      (gint)lf_world_quest_get_state(quest)));
	} else if (g_strcmp0(field, "template") == 0) {
		lf_script_return_string(return_value, lf_world_quest_get_template(quest)->id);
	} else if (g_strcmp0(field, "region") == 0) {
		lf_script_return_int(return_value, lf_world_quest_get_spot(quest)->region);
	} else if (g_strcmp0(field, "region-name") == 0) {
		lf_script_return_string(return_value, lf_world_quest_get_region_name(quest));
	} else if (g_strcmp0(field, "location") == 0) {
		lf_script_return_string(return_value, lf_world_quest_get_location_name(quest));
	} else if (g_strcmp0(field, "time-left") == 0) {
		lf_script_return_int(return_value, (gint64)lf_world_quest_get_time_left(quest, now_of(user_data)));
	} else if (g_strcmp0(field, "progress") == 0) {
		lf_script_return_int(return_value, lf_world_quest_objective_get_progress(objective));
	} else if (g_strcmp0(field, "total") == 0) {
		lf_script_return_int(return_value, lf_world_quest_objective_get_total(objective));
	} else if (g_strcmp0(field, "objective") == 0) {
		g_autofree gchar *text = lf_world_quest_objective_describe(objective);

		lf_script_return_string(return_value, text);
	} else if (g_strcmp0(field, "rewards") == 0) {
		g_autofree gchar *text = lf_world_quest_describe_rewards(quest);

		lf_script_return_string(return_value, text);
	} else if (g_strcmp0(field, "map") == 0) {
		g_autofree gchar *text = g_strdup_printf("%d,%d", lf_world_quest_get_spot(quest)->map_x,
		                                         lf_world_quest_get_spot(quest)->map_y);

		lf_script_return_string(return_value, text);
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.worldquests.info: unknown field \"%s\"", field);
		return FALSE;
	}
	return TRUE;
}

/* lf.worldquests.target(uid) -> x, y, z of the objective's target in the
 * active space ("x,y,z"), nil when it has none here */
static gboolean
host_wq_target(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfWorldQuest *quest;
	gfloat where[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.worldquests.target", n_args, 1, 1, error))
		return FALSE;
	quest = require_quest(user_data, "lf.worldquests.target", args, 0, error);
	if (quest == NULL)
		return FALSE;
	if (!lf_world_quest_objective_get_target(lf_world_quest_get_objective(quest), LF_SCRIPT_API(user_data)->session,
	                                         where)) {
		lf_script_return_string(return_value, NULL);
		return TRUE;
	}
	text = g_strdup_printf("%.2f,%.2f,%.2f", (gdouble)where[0], (gdouble)where[1], (gdouble)where[2]);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.worldquests.start(uid) -> true (raises when not on offer) */
static gboolean
host_wq_start(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldQuest *quest;

	(void)scripting;
	if (!lf_script_check_arity("lf.worldquests.start", n_args, 1, 1, error))
		return FALSE;
	quest = require_quest(user_data, "lf.worldquests.start", args, 0, error);
	if (quest == NULL ||
	    !lf_world_quests_start(require_boards(user_data, "lf.worldquests.start", error), lf_world_quest_get_uid(quest),
	                           error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.worldquests.complete(uid) -> true: finishes an active quest now */
static gboolean
host_wq_complete(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldQuest *quest;

	(void)scripting;
	if (!lf_script_check_arity("lf.worldquests.complete", n_args, 1, 1, error))
		return FALSE;
	quest = require_quest(user_data, "lf.worldquests.complete", args, 0, error);
	if (quest == NULL ||
	    !lf_world_quests_complete(require_boards(user_data, "lf.worldquests.complete", error),
	                              lf_world_quest_get_uid(quest), error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* =========================================================================
 * The emissary, the totals
 * ========================================================================= */

/* lf.worldquests.emissary(region) -> quests done there today */
static gboolean
host_wq_emissary(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldQuests *boards;
	gint region;

	(void)scripting;
	if (!lf_script_check_arity("lf.worldquests.emissary", n_args, 1, 1, error))
		return FALSE;
	boards = require_boards(user_data, "lf.worldquests.emissary", error);
	if (boards == NULL || !require_region("lf.worldquests.emissary", args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value, lf_world_quests_get_emissary_progress(boards, region));
	return TRUE;
}

/* lf.worldquests.emissary_paid(region) -> the bonus was paid today */
static gboolean
host_wq_emissary_paid(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldQuests *boards;
	gint region;

	(void)scripting;
	if (!lf_script_check_arity("lf.worldquests.emissary_paid", n_args, 1, 1, error))
		return FALSE;
	boards = require_boards(user_data, "lf.worldquests.emissary_paid", error);
	if (boards == NULL || !require_region("lf.worldquests.emissary_paid", args, 0, &region, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_world_quests_is_emissary_paid(boards, region));
	return TRUE;
}

/* lf.worldquests.completed() -> world quests done since the new game */
static gboolean
host_wq_completed(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldQuests *boards;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.worldquests.completed", n_args, 0, 0, error))
		return FALSE;
	boards = require_boards(user_data, "lf.worldquests.completed", error);
	if (boards == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_world_quests_get_completed_total(boards));
	return TRUE;
}

/* lf.worldquests.mounts() -> "a,b": the rare mounts earned */
static gboolean
host_wq_mounts(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) mounts = NULL;
	g_autofree gchar *text = NULL;
	LfWorldQuests *boards;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.worldquests.mounts", n_args, 0, 0, error))
		return FALSE;
	boards = require_boards(user_data, "lf.worldquests.mounts", error);
	if (boards == NULL)
		return FALSE;
	mounts = lf_world_quests_get_mounts(boards);
	text = g_strjoinv(",", mounts);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.worldquests.pending_mounts() -> "a,b": earned mounts the steeds have not taken */
static gboolean
host_wq_pending_mounts(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) mounts = NULL;
	g_autofree gchar *text = NULL;
	LfWorldQuests *boards;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.worldquests.pending_mounts", n_args, 0, 0, error))
		return FALSE;
	boards = require_boards(user_data, "lf.worldquests.pending_mounts", error);
	if (boards == NULL)
		return FALSE;
	mounts = lf_world_quests_get_pending_mounts(boards);
	text = g_strjoinv(",", mounts);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.worldquests.grant_mounts() -> int: pending mounts given to the stable now */
static gboolean
host_wq_grant_mounts(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldQuests *boards;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.worldquests.grant_mounts", n_args, 0, 0, error))
		return FALSE;
	boards = require_boards(user_data, "lf.worldquests.grant_mounts", error);
	if (boards == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint)lf_world_quests_grant_mounts(boards));
	return TRUE;
}

/* =========================================================================
 * Templates
 * ========================================================================= */

/* lf.worldquests.add_templates(yaml) -> the templates added, under the
 * calling mod (raises on a bad document) */
static gboolean
host_wq_add_templates(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldQuests *boards;
	const gchar *text;
	guint added;

	(void)scripting;
	if (!lf_script_check_arity("lf.worldquests.add_templates", n_args, 1, 1, error))
		return FALSE;
	boards = require_boards(user_data, "lf.worldquests.add_templates", error);
	text = boards != NULL ? lf_script_require_string("lf.worldquests.add_templates", args, 0, error) : NULL;
	if (text == NULL)
		return FALSE;
	added = lf_world_quests_add_templates(boards, text, LF_SCRIPT_API(user_data)->owner, error);
	if (added == 0 && error != NULL && *error != NULL)
		return FALSE;
	lf_script_return_int(return_value, added);
	return TRUE;
}

/* lf.worldquests.remove_templates() -> the calling mod's templates removed */
static gboolean
host_wq_remove_templates(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfWorldQuests *boards;
	const gchar *owner;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.worldquests.remove_templates", n_args, 0, 0, error))
		return FALSE;
	boards = require_boards(user_data, "lf.worldquests.remove_templates", error);
	if (boards == NULL)
		return FALSE;
	owner = LF_SCRIPT_API(user_data)->owner;
	lf_script_return_int(return_value, owner != NULL ? lf_world_quests_remove_owner(boards, owner) : 0);
	return TRUE;
}

/* lf.worldquests.templates() -> "id,id": the loaded templates */
static gboolean
host_wq_templates(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) templates = NULL;
	g_autoptr(GString) text = NULL;
	LfWorldQuests *boards;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.worldquests.templates", n_args, 0, 0, error))
		return FALSE;
	boards = require_boards(user_data, "lf.worldquests.templates", error);
	if (boards == NULL)
		return FALSE;
	templates = lf_world_quests_get_templates(boards);
	text = g_string_new(NULL);
	for (i = 0; i < templates->len; i++)
		g_string_append_printf(text, "%s%s", i > 0 ? "," : "",
		                       ((LfWorldQuestTemplate *)g_ptr_array_index(templates, i))->id);
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

/* =========================================================================
 * The board window
 * ========================================================================= */

/* lf.worldquests.open() -> true when the board window opened */
static gboolean
host_wq_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.worldquests.open", n_args, 0, 0, error))
		return FALSE;
	ui = require_ui(user_data, "lf.worldquests.open", error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_world_quests_open(ui));
	return TRUE;
}

/* lf.worldquests.window_line(row) -> a row's text of the open board, nil */
static gboolean
host_wq_window_line(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	gint64 row;

	(void)scripting;
	if (!lf_script_check_arity("lf.worldquests.window_line", n_args, 1, 1, error))
		return FALSE;
	ui = require_ui(user_data, "lf.worldquests.window_line", error);
	if (ui == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &row) || row < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.worldquests.window_line: argument 1 must be a row");
		return FALSE;
	}
	lf_script_return_string(return_value, lf_ui_world_quests_get_line(ui, (guint)MIN(row, (gint64)G_MAXUINT)));
	return TRUE;
}

/* lf.worldquests.window_click(button) -> true: "Take", "Map", "Up", "Down", "Close" */
static gboolean
host_wq_window_click(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	const gchar *button;

	(void)scripting;
	if (!lf_script_check_arity("lf.worldquests.window_click", n_args, 1, 1, error))
		return FALSE;
	ui = require_ui(user_data, "lf.worldquests.window_click", error);
	button = ui != NULL ? lf_script_require_string("lf.worldquests.window_click", args, 0, error) : NULL;
	if (button == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_world_quests_click(ui, button));
	return TRUE;
}

const LfHostFunction lf_script_api_worldquests_functions[] = {
	{ "lf_worldquests_enabled", host_wq_enabled },
	{ "lf_worldquests_regions", host_wq_regions },
	{ "lf_worldquests_board", host_wq_board },
	{ "lf_worldquests_active", host_wq_active },
	{ "lf_worldquests_update", host_wq_update },
	{ "lf_worldquests_info", host_wq_info },
	{ "lf_worldquests_target", host_wq_target },
	{ "lf_worldquests_start", host_wq_start },
	{ "lf_worldquests_complete", host_wq_complete },
	{ "lf_worldquests_emissary", host_wq_emissary },
	{ "lf_worldquests_emissary_paid", host_wq_emissary_paid },
	{ "lf_worldquests_completed", host_wq_completed },
	{ "lf_worldquests_mounts", host_wq_mounts },
	{ "lf_worldquests_pending_mounts", host_wq_pending_mounts },
	{ "lf_worldquests_grant_mounts", host_wq_grant_mounts },
	{ "lf_worldquests_add_templates", host_wq_add_templates },
	{ "lf_worldquests_remove_templates", host_wq_remove_templates },
	{ "lf_worldquests_templates", host_wq_templates },
	{ "lf_worldquests_open", host_wq_open },
	{ "lf_worldquests_window_line", host_wq_window_line },
	{ "lf_worldquests_window_click", host_wq_window_click },
	{ NULL, NULL }
};

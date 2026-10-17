/*
 * lf-script-api-character.c - lf.character.*: the skills tracker and the
 * reputation, and the three character windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 unit U8.5)
 * (docs/ui/character-windows.org).  The model functions need a session,
 * the window functions the windowed game (LF_ERROR_UNSUPPORTED
 * headless).  WINDOW is "skills", "reputation" or "achievements".
 *
 *   skill(nick) -> string         "value,uses,needed,group,levels,maxed"
 *   level() -> string             "level,sum,next_sum,percent"
 *   gains() -> string             recent gains, newest first: "nick:value,..."
 *   reputation(faction) -> string "reputation,standing,rank,next_rank"
 *   next_rank(faction) -> string  what the next rank needs and brings
 *   factions([filter]) -> string  faction ids of the reputation rows
 *                                 (filter "known", "guilds", "all")
 *   window(WINDOW[, open]) -> bool    opens (true; as its key: the other
 *                                 character windows close) or closes it
 *   rows(WINDOW) -> int
 *   row(WINDOW, i) -> string      "text\tvalue" (0-based)
 *   select(WINDOW, key) -> bool   a skill nick, a faction id, an
 *                                 achievement id
 *   selected(WINDOW) -> string
 *   details(WINDOW) -> string
 *   title(WINDOW) -> string
 *   click(WINDOW, button) -> bool "Up", "Down", "Close", "Filter"
 *   filter(WINDOW, n) -> bool     the reputation filter / category index
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* the session's player (after an arity check), or an error */
static LfPlayer *
require_player(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	LfSession   **out_session,
	GError      **error
){
	LfSession *session;
	LfPlayer *player;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	player = lf_session_get_player(session);
	if (player == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no player", name);
	if (out_session != NULL)
		*out_session = session;
	return player;
}

/* lf.character.skill(nick) -> string */
static gboolean
host_skill(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfSkillProgress) row = NULL;
	g_autofree gchar *text = NULL;
	LfPlayer *player;
	const gchar *nick;
	gint skill;

	(void)scripting;
	player = require_player(user_data, "lf.character.skill", n_args, 1, 1, NULL, error);
	nick = player != NULL ? lf_script_require_string("lf.character.skill", args, 0, error) : NULL;
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_SKILL, nick, &skill) || skill < 0 || skill >= LF_SKILL_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.character.skill: no skill '%s'", nick);
		return FALSE;
	}
	row = lf_skill_progress_new(player, (LfSkill)skill);
	text = g_strdup_printf("%d,%d,%d,%s,%s,%s", row->value, row->uses, row->needed,
	                       lf_enum_to_nick(LF_TYPE_SKILL_GROUP, (gint)row->group),
	                       row->levels ? "true" : "false", row->maxed ? "true" : "false");
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.character.level() -> string */
static gboolean
host_level(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfLevelProgress level;
	LfPlayer *player;

	(void)scripting;
	(void)args;
	player = require_player(user_data, "lf.character.level", n_args, 0, 0, NULL, error);
	if (player == NULL)
		return FALSE;
	lf_level_progress_get(player, &level);
	text = g_strdup_printf("%d,%d,%d,%d", level.level, level.sum, level.next_sum, (gint)(level.fraction * 100.0));
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.character.gains() -> string */
static gboolean
host_gains(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) gains = NULL;
	LfSkillTracker *tracker;
	LfSession *session;
	GString *text;
	guint i;

	(void)scripting;
	(void)args;
	session = NULL;
	if (require_player(user_data, "lf.character.gains", n_args, 0, 0, &session, error) == NULL)
		return FALSE;
	tracker = lf_skill_tracker_get_for_session(session);
	text = g_string_new(NULL);
	gains = tracker != NULL ? lf_skill_tracker_get_gains(tracker) : NULL;
	for (i = 0; gains != NULL && i < gains->len; i++) {
		const LfSkillGain *gain = (const LfSkillGain *)g_ptr_array_index(gains, i);

		g_string_append_printf(text, "%s%s:%d", i > 0 ? "," : "",
		                       lf_enum_to_nick(LF_TYPE_SKILL, (gint)gain->skill), gain->value);
	}
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* a faction argument's row, or an error */
static LfReputationRow *
require_row(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	const GValue *args,
	GError      **error
){
	LfReputationRow *row;
	LfSession *session;
	gint64 faction;

	if (!lf_script_check_arity(name, n_args, 1, 1, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	if (!lf_script_value_get_int64(&args[0], &faction)) {
		const gchar *text = lf_script_value_get_string(&args[0]);

		if (text == NULL || !g_ascii_string_to_signed(text, 10, G_MININT32, G_MAXINT32, &faction, NULL)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a faction id is needed", name);
			return NULL;
		}
	}
	row = lf_reputation_row_new(session, (gint)faction);
	if (row == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no faction %" G_GINT64_FORMAT, name, faction);
	return row;
}

/* lf.character.reputation(faction) -> string */
static gboolean
host_reputation(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfReputationRow) row = NULL;
	g_autofree gchar *text = NULL;

	(void)scripting;
	row = require_row(user_data, "lf.character.reputation", n_args, args, error);
	if (row == NULL)
		return FALSE;
	text = g_strdup_printf("%d,%s,%d,%d", row->reputation, row->standing, row->rank, row->next_rank);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.character.next_rank(faction) -> string */
static gboolean
host_next_rank(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfReputationRow) row = NULL;

	(void)scripting;
	row = require_row(user_data, "lf.character.next_rank", n_args, args, error);
	if (row == NULL)
		return FALSE;
	lf_script_return_string(return_value, row->next_text != NULL ? row->next_text : "");
	return TRUE;
}

/* lf.character.factions([filter]) -> string */
static gboolean
host_factions(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) rows = NULL;
	LfSession *session;
	GString *text;
	gint filter;
	guint i;

	(void)scripting;
	if (!lf_script_check_arity("lf.character.factions", n_args, 0, 1, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.character.factions", error);
	if (session == NULL)
		return FALSE;
	filter = LF_REPUTATION_FILTER_KNOWN;
	if (n_args > 0 && lf_script_value_get_string(&args[0]) != NULL &&
	    !lf_enum_from_nick(LF_TYPE_REPUTATION_FILTER, lf_script_value_get_string(&args[0]), &filter)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.character.factions: filter '%s' is not "
		            "known, guilds or all", lf_script_value_get_string(&args[0]));
		return FALSE;
	}
	rows = lf_reputation_collect(session, (LfReputationFilter)filter);
	text = g_string_new(NULL);
	for (i = 0; i < rows->len; i++)
		g_string_append_printf(text, "%s%d", i > 0 ? "," : "",
		                       ((const LfReputationRow *)g_ptr_array_index(rows, i))->faction);
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

/* --- the windows --- */

/* the game's UI manager and the WINDOW argument's kind */
static LfUiManager *
require_window(
	gpointer         user_data,
	const gchar     *name,
	guint            n_args,
	guint            min_args,
	guint            max_args,
	const GValue    *args,
	LfUiWindowKind  *kind,
	GError         **error
){
	LfGame *game;
	LfUiManager *ui;
	const gchar *window;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	window = lf_script_require_string(name, args, 0, error);
	if (window == NULL)
		return NULL;
	if (strcmp(window, "skills") == 0)
		*kind = LF_UI_WINDOW_KIND_SKILLS;
	else if (strcmp(window, "reputation") == 0)
		*kind = LF_UI_WINDOW_KIND_REPUTATION;
	else if (strcmp(window, "achievements") == 0)
		*kind = LF_UI_WINDOW_KIND_ACHIEVEMENTS;
	else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: '%s' is not skills, reputation or achievements", name, window);
		return NULL;
	}
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return NULL;
	ui = lf_game_get_ui(game);
	if (ui == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: this game has no windows", name);
	return ui;
}

/* lf.character.window(WINDOW[, open]) -> bool */
static gboolean
host_window(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiWindowKind kind;
	LfUiManager *ui;
	gboolean open;

	(void)scripting;
	ui = require_window(user_data, "lf.character.window", n_args, 1, 2, args, &kind, error);
	if (ui == NULL)
		return FALSE;
	open = n_args < 2 || lf_script_value_is_truthy(&args[1]);
	if (open == lf_ui_windows_is_open(ui, kind))
		lf_script_return_boolean(return_value, TRUE);
	else if (open)
		/* as its key: the other character windows close */
		lf_script_return_boolean(return_value, lf_ui_character_windows_handle_action(ui,
			lf_enum_to_nick(LF_TYPE_UI_WINDOW_KIND, (gint)kind)));
	else
		lf_script_return_boolean(return_value, lf_ui_windows_close(ui, kind));
	return TRUE;
}

/* lf.character.rows(WINDOW) -> int */
static gboolean
host_rows(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiWindowKind kind;
	LfUiManager *ui;

	(void)scripting;
	ui = require_window(user_data, "lf.character.rows", n_args, 1, 1, args, &kind, error);
	if (ui == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_ui_character_window_get_row_count(ui, kind));
	return TRUE;
}

/* lf.character.row(WINDOW, i) -> string */
static gboolean
host_row(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiWindowKind kind;
	LfUiManager *ui;
	gdouble index;

	(void)scripting;
	ui = require_window(user_data, "lf.character.row", n_args, 2, 2, args, &kind, error);
	if (ui == NULL || !lf_script_require_number("lf.character.row", args, 1, &index, error))
		return FALSE;
	lf_script_return_string(return_value, index < 0.0 ? NULL :
	                        lf_ui_character_window_get_row_text(ui, kind, (guint)index));
	return TRUE;
}

/* lf.character.select(WINDOW, key) -> bool */
static gboolean
host_select(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *key = NULL;
	LfUiWindowKind kind;
	LfUiManager *ui;

	(void)scripting;
	ui = require_window(user_data, "lf.character.select", n_args, 2, 2, args, &kind, error);
	if (ui == NULL)
		return FALSE;
	key = lf_script_value_to_text(&args[1]);
	if (key == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.character.select: a key is needed");
		return FALSE;
	}
	lf_script_return_boolean(return_value, lf_ui_character_window_select(ui, kind, key));
	return TRUE;
}

/* the string queries of a window: selected, details, title */
static gboolean
window_text(
	const gchar   *name,
	gint           which,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiWindowKind kind;
	LfUiManager *ui;
	const gchar *text;

	ui = require_window(user_data, name, n_args, 1, 1, args, &kind, error);
	if (ui == NULL)
		return FALSE;
	text = which == 0 ? lf_ui_character_window_get_selected(ui, kind)
	     : which == 1 ? lf_ui_character_window_get_details(ui, kind)
	     : lf_ui_character_window_get_title(ui, kind);
	lf_script_return_string(return_value, text != NULL ? text : "");
	return TRUE;
}

static gboolean
host_selected(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return window_text("lf.character.selected", 0, n_args, args, return_value, user_data, error);
}

static gboolean
host_details(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return window_text("lf.character.details", 1, n_args, args, return_value, user_data, error);
}

static gboolean
host_title(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return window_text("lf.character.title", 2, n_args, args, return_value, user_data, error);
}

/* lf.character.click(WINDOW, button) -> bool */
static gboolean
host_click(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiWindowKind kind;
	LfUiManager *ui;
	const gchar *button;

	(void)scripting;
	ui = require_window(user_data, "lf.character.click", n_args, 2, 2, args, &kind, error);
	button = ui != NULL ? lf_script_require_string("lf.character.click", args, 1, error) : NULL;
	if (button == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_character_window_click(ui, kind, button));
	return TRUE;
}

/* lf.character.filter(WINDOW, n) -> bool */
static gboolean
host_filter(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiWindowKind kind;
	LfUiManager *ui;
	gdouble filter;

	(void)scripting;
	ui = require_window(user_data, "lf.character.filter", n_args, 2, 2, args, &kind, error);
	if (ui == NULL || !lf_script_require_number("lf.character.filter", args, 1, &filter, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_ui_character_window_set_filter(ui, kind, (gint)filter));
	return TRUE;
}

const LfHostFunction lf_script_api_character_functions[] = {
	{ "lf_character_skill", host_skill },
	{ "lf_character_level", host_level },
	{ "lf_character_gains", host_gains },
	{ "lf_character_reputation", host_reputation },
	{ "lf_character_next_rank", host_next_rank },
	{ "lf_character_factions", host_factions },
	{ "lf_character_window", host_window },
	{ "lf_character_rows", host_rows },
	{ "lf_character_row", host_row },
	{ "lf_character_select", host_select },
	{ "lf_character_selected", host_selected },
	{ "lf_character_details", host_details },
	{ "lf_character_title", host_title },
	{ "lf_character_click", host_click },
	{ "lf_character_filter", host_filter },
	{ NULL, NULL }
};

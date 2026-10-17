/*
 * lf-script-api-guidance.c - lf.guidance.*: the quest log and the waypoint
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M8 unit U8.2).  The session's
 * #LfQuestGuidance (docs/quests/guidance.org).  Uids are numbers;
 * positions are engine space "x,y,z" strings (one unit about a metre).
 *
 *   tier() -> string                 the tier in force ("journal", "town",
 *                                    "exact")
 *   set_tier(nick|nil) -> bool       the character's own tier; nil or
 *                                    "default" follows quests.guidance
 *   log([filter[, sort[, search]]]) -> string
 *                                    one quest per line:
 *                                    "uid|zone|title|tracked|abandoned|deadline"
 *                                    (tracked, abandoned 1 or 0; deadline
 *                                    seconds or -1); filter "all",
 *                                    "active" (default), "tracked",
 *                                    "abandoned"; sort "zone" (default),
 *                                    "name", "started", "deadline"
 *   objectives(uid) -> string        one per line:
 *                                    "kind|text|site|map_x,map_y|count/total"
 *                                    (site an LfQuestSiteKind nick)
 *   tracked() -> string              tracked uids, comma separated, in order
 *   track(uid[, on]) -> bool         tracks (or untracks) a quest of the log
 *   focus([uid]) -> int | bool       the quest the waypoint follows (0 for
 *                                    none); with a uid, makes it the focus
 *   abandon(uid) -> bool             sets a quest aside (false, logged,
 *                                    when refused)
 *   reclaim(uid) -> bool             resumes an abandoned quest
 *   abandoned() -> string            abandoned uids, comma separated
 *   waypoint([uid]) -> string | nil  "step|x,y,z|distance|label|uid" (x,y,z
 *                                    and distance empty without a position)
 *   step([uid]) -> string | nil      the step's LfQuestWaypointStep nick
 *   position([uid]) -> string | nil  where to go next, "x,y,z"
 *   target([uid]) -> string | nil    the final target when it is in this
 *                                    space, "x,y,z"
 *   distance([uid]) -> number        to the position, -1 without one
 *   label([uid]) -> string | nil     what the position is
 *   marks() -> string                the map marks: "map_x,map_y:text" per
 *                                    objective, separated by ";"
 *   asked(uid, symbol) -> bool       as if the player had asked where a
 *                                    place or person is (town map mark)
 *   repair() -> int                  "repair active quests"; things put right
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* the session's guidance (after an arity check), or an error */
static LfQuestGuidance *
require_guidance(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfQuestGuidance *guidance;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	guidance = lf_quest_guidance_get_for_session(session);
	if (guidance == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the session has no quest guidance", name);
	return guidance;
}

/* a uid argument (a non-negative number) */
static gboolean
require_uid(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint64       *out,
	GError       **error
){
	gdouble number;

	if (!lf_script_require_number(name, args, index, &number, error))
		return FALSE;
	if (number < 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: uid must not be negative", name);
		return FALSE;
	}
	*out = (guint64)number;
	return TRUE;
}

/* an optional uid: 0 (the focus) when absent or nil */
static gboolean
optional_uid(
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	guint64       *out,
	GError       **error
){
	gint64 value;
	const gchar *text;

	*out = 0;
	/* absent or nil: the focus; a uid may come as a number or as the
	 * digits of one (Lua's gmatch over lf.guidance.tracked()) */
	if (n_args == 0)
		return TRUE;
	if (!lf_script_value_get_int64(&args[0], &value)) {
		guint64 parsed;

		text = lf_script_value_get_string(&args[0]);
		if (text == NULL)
			return TRUE;
		if (!g_ascii_string_to_unsigned(text, 10, 0, G_MAXUINT64, &parsed, NULL)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: '%s' is no quest uid", name, text);
			return FALSE;
		}
		*out = parsed;
		return TRUE;
	}
	if (value < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: uid must not be negative", name);
		return FALSE;
	}
	*out = (guint64)value;
	return TRUE;
}

/* an optional enum nick argument */
static gboolean
optional_nick(
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	guint          index,
	GType          type,
	gint          *value,
	GError       **error
){
	const gchar *nick;

	if (index >= n_args)
		return TRUE;
	nick = lf_script_value_get_string(&args[index]);
	if (nick == NULL || nick[0] == '\0')
		return TRUE;
	if (!lf_enum_from_nick(type, nick, value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown value \"%s\"", name, nick);
		return FALSE;
	}
	return TRUE;
}

static gchar *
point_text(const gfloat *p)
{
	return g_strdup_printf("%.3f,%.3f,%.3f", (gdouble)p[0], (gdouble)p[1], (gdouble)p[2]);
}

static gchar *
uid_list(
	const guint64 *uids,
	guint          n
){
	GString *out;
	guint i;

	out = g_string_new(NULL);
	for (i = 0; i < n; i++)
		g_string_append_printf(out, "%s%" G_GUINT64_FORMAT, i > 0 ? "," : "", uids[i]);
	return g_string_free(out, FALSE);
}

static gboolean
host_guidance_tier(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestGuidance *guidance;

	(void)scripting;
	(void)args;
	guidance = require_guidance(user_data, "lf.guidance.tier", n_args, 0, 0, error);
	if (guidance == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_QUEST_GUIDANCE_TIER,
	                                        (gint)lf_quest_guidance_get_tier(guidance)));
	return TRUE;
}

static gboolean
host_guidance_set_tier(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestGuidance *guidance;
	const gchar *nick;
	gint tier;

	(void)scripting;
	guidance = require_guidance(user_data, "lf.guidance.set_tier", n_args, 0, 1, error);
	if (guidance == NULL)
		return FALSE;
	tier = -1;
	nick = n_args > 0 ? lf_script_value_get_string(&args[0]) : NULL;
	if (nick != NULL && strcmp(nick, "default") != 0 &&
	    !lf_enum_from_nick(LF_TYPE_QUEST_GUIDANCE_TIER, nick, &tier)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.guidance.set_tier: unknown tier \"%s\" (journal, town, exact, default)", nick);
		return FALSE;
	}
	lf_quest_guidance_set_character_tier(guidance, tier);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_guidance_log(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) rows = NULL;
	LfQuestGuidance *guidance;
	const gchar *search;
	GString *out;
	gint filter;
	gint sort;
	guint i;

	(void)scripting;
	guidance = require_guidance(user_data, "lf.guidance.log", n_args, 0, 3, error);
	if (guidance == NULL)
		return FALSE;
	filter = (gint)LF_QUEST_LOG_FILTER_ACTIVE;
	sort = (gint)LF_QUEST_LOG_SORT_ZONE;
	if (!optional_nick("lf.guidance.log", n_args, args, 0, LF_TYPE_QUEST_LOG_FILTER, &filter, error) ||
	    !optional_nick("lf.guidance.log", n_args, args, 1, LF_TYPE_QUEST_LOG_SORT, &sort, error))
		return FALSE;
	search = n_args > 2 ? lf_script_value_get_string(&args[2]) : NULL;
	rows = lf_quest_guidance_list(guidance, (LfQuestLogFilter)filter, (LfQuestLogSort)sort, search);
	out = g_string_new(NULL);
	for (i = 0; i < rows->len; i++) {
		const LfQuestLogItem *row;

		row = (const LfQuestLogItem *)g_ptr_array_index(rows, i);
		g_string_append_printf(out, "%s%" G_GUINT64_FORMAT "|%s|%s|%d|%d|%d", i > 0 ? "\n" : "",
		                       row->uid, row->zone, row->title, row->tracked ? 1 : 0,
		                       row->abandoned ? 1 : 0, row->deadline);
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

static gboolean
host_guidance_objectives(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) objectives = NULL;
	LfQuestGuidance *guidance;
	GString *out;
	guint64 uid;
	guint i;

	(void)scripting;
	guidance = require_guidance(user_data, "lf.guidance.objectives", n_args, 1, 1, error);
	if (guidance == NULL || !require_uid("lf.guidance.objectives", args, 0, &uid, error))
		return FALSE;
	objectives = lf_quest_guidance_get_objectives(guidance, uid);
	out = g_string_new(NULL);
	for (i = 0; i < objectives->len; i++) {
		const LfQuestObjective *o;

		o = (const LfQuestObjective *)g_ptr_array_index(objectives, i);
		g_string_append_printf(out, "%s%s|%s|%s|%d,%d|%d/%d", i > 0 ? "\n" : "",
		                       lf_enum_to_nick(LF_TYPE_QUEST_OBJECTIVE_KIND, (gint)o->kind), o->text,
		                       lf_enum_to_nick(LF_TYPE_QUEST_SITE_KIND, (gint)o->site.site_kind),
		                       o->site.map_x, o->site.map_y, o->count, o->total);
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

static gboolean
host_guidance_tracked(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree guint64 *tracked = NULL;
	g_autofree gchar *text = NULL;
	LfQuestGuidance *guidance;
	guint n;

	(void)scripting;
	(void)args;
	guidance = require_guidance(user_data, "lf.guidance.tracked", n_args, 0, 0, error);
	if (guidance == NULL)
		return FALSE;
	tracked = lf_quest_guidance_get_tracked(guidance, &n);
	text = uid_list(tracked, n);
	lf_script_return_string(return_value, text);
	return TRUE;
}

static gboolean
host_guidance_track(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestGuidance *guidance;
	guint64 uid;
	gboolean on;

	(void)scripting;
	guidance = require_guidance(user_data, "lf.guidance.track", n_args, 1, 2, error);
	if (guidance == NULL || !require_uid("lf.guidance.track", args, 0, &uid, error))
		return FALSE;
	on = n_args < 2 || lf_script_value_is_truthy(&args[1]);
	lf_quest_guidance_set_tracked(guidance, uid, on);
	lf_script_return_boolean(return_value, lf_quest_guidance_is_tracked(guidance, uid) == on);
	return TRUE;
}

static gboolean
host_guidance_focus(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestGuidance *guidance;
	guint64 uid;

	(void)scripting;
	guidance = require_guidance(user_data, "lf.guidance.focus", n_args, 0, 1, error);
	if (guidance == NULL || !optional_uid("lf.guidance.focus", n_args, args, &uid, error))
		return FALSE;
	if (uid == 0)
		lf_script_return_int(return_value, (gint64)lf_quest_guidance_get_focus(guidance));
	else
		lf_script_return_boolean(return_value, lf_quest_guidance_set_focus(guidance, uid));
	return TRUE;
}

static gboolean
host_guidance_abandon(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfQuestGuidance *guidance;
	guint64 uid;
	gboolean ok;

	(void)scripting;
	guidance = require_guidance(user_data, "lf.guidance.abandon", n_args, 1, 1, error);
	if (guidance == NULL || !require_uid("lf.guidance.abandon", args, 0, &uid, error))
		return FALSE;
	ok = lf_quest_guidance_abandon(guidance, uid, &refused);
	if (!ok)
		g_message("lf.guidance.abandon: %s", refused->message);
	lf_script_return_boolean(return_value, ok);
	return TRUE;
}

static gboolean
host_guidance_reclaim(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfQuestGuidance *guidance;
	guint64 uid;
	gboolean ok;

	(void)scripting;
	guidance = require_guidance(user_data, "lf.guidance.reclaim", n_args, 1, 1, error);
	if (guidance == NULL || !require_uid("lf.guidance.reclaim", args, 0, &uid, error))
		return FALSE;
	ok = lf_quest_guidance_reclaim(guidance, uid, &refused);
	if (!ok)
		g_message("lf.guidance.reclaim: %s", refused->message);
	lf_script_return_boolean(return_value, ok);
	return TRUE;
}

static gboolean
host_guidance_abandoned(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) rows = NULL;
	g_autoptr(GArray) uids = NULL;
	g_autofree gchar *text = NULL;
	LfQuestGuidance *guidance;
	guint i;

	(void)scripting;
	(void)args;
	guidance = require_guidance(user_data, "lf.guidance.abandoned", n_args, 0, 0, error);
	if (guidance == NULL)
		return FALSE;
	rows = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_ABANDONED, LF_QUEST_LOG_SORT_STARTED,
	                              NULL);
	uids = g_array_new(FALSE, FALSE, sizeof(guint64));
	for (i = 0; i < rows->len; i++)
		g_array_append_val(uids, ((const LfQuestLogItem *)g_ptr_array_index(rows, i))->uid);
	text = uid_list((const guint64 *)(gpointer)uids->data, uids->len);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* the waypoint of an optional uid argument, or NULL (no error) */
static LfQuestWaypoint *
waypoint_of(
	gpointer       user_data,
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	gboolean      *ok,
	GError       **error
){
	LfQuestGuidance *guidance;
	guint64 uid;

	*ok = FALSE;
	guidance = require_guidance(user_data, name, n_args, 0, 1, error);
	if (guidance == NULL || !optional_uid(name, n_args, args, &uid, error))
		return NULL;
	*ok = TRUE;
	return lf_quest_guidance_get_waypoint(guidance, uid);
}

static gboolean
host_guidance_waypoint(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfQuestWaypoint) w = NULL;
	g_autofree gchar *point = NULL;
	g_autofree gchar *text = NULL;
	gboolean ok;

	(void)scripting;
	w = waypoint_of(user_data, "lf.guidance.waypoint", n_args, args, &ok, error);
	if (!ok)
		return FALSE;
	if (w == NULL)
		return TRUE;
	point = w->has_position ? point_text(w->position) : g_strdup("");
	if (w->has_position)
		text = g_strdup_printf("%s|%s|%.2f|%s|%" G_GUINT64_FORMAT,
		                       lf_enum_to_nick(LF_TYPE_QUEST_WAYPOINT_STEP, (gint)w->step), point,
		                       (gdouble)w->distance, w->label != NULL ? w->label : "", w->uid);
	else
		text = g_strdup_printf("%s|||%s|%" G_GUINT64_FORMAT,
		                       lf_enum_to_nick(LF_TYPE_QUEST_WAYPOINT_STEP, (gint)w->step),
		                       w->label != NULL ? w->label : "", w->uid);
	lf_script_return_string(return_value, text);
	return TRUE;
}

static gboolean
host_guidance_step(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfQuestWaypoint) w = NULL;
	gboolean ok;

	(void)scripting;
	w = waypoint_of(user_data, "lf.guidance.step", n_args, args, &ok, error);
	if (!ok)
		return FALSE;
	if (w != NULL)
		lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_QUEST_WAYPOINT_STEP, (gint)w->step));
	return TRUE;
}

static gboolean
host_guidance_position(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfQuestWaypoint) w = NULL;
	gboolean ok;

	(void)scripting;
	w = waypoint_of(user_data, "lf.guidance.position", n_args, args, &ok, error);
	if (!ok)
		return FALSE;
	if (w != NULL && w->has_position) {
		g_autofree gchar *text = point_text(w->position);

		lf_script_return_string(return_value, text);
	}
	return TRUE;
}

static gboolean
host_guidance_target(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfQuestWaypoint) w = NULL;
	gboolean ok;

	(void)scripting;
	w = waypoint_of(user_data, "lf.guidance.target", n_args, args, &ok, error);
	if (!ok)
		return FALSE;
	if (w != NULL && w->has_target) {
		g_autofree gchar *text = point_text(w->target);

		lf_script_return_string(return_value, text);
	}
	return TRUE;
}

static gboolean
host_guidance_distance(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfQuestWaypoint) w = NULL;
	gboolean ok;

	(void)scripting;
	w = waypoint_of(user_data, "lf.guidance.distance", n_args, args, &ok, error);
	if (!ok)
		return FALSE;
	lf_script_return_double(return_value, w != NULL ? (gdouble)w->distance : -1.0);
	return TRUE;
}

static gboolean
host_guidance_label(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfQuestWaypoint) w = NULL;
	gboolean ok;

	(void)scripting;
	w = waypoint_of(user_data, "lf.guidance.label", n_args, args, &ok, error);
	if (!ok)
		return FALSE;
	if (w != NULL && w->label != NULL)
		lf_script_return_string(return_value, w->label);
	return TRUE;
}

/* the world map pixel of the waypoint's site ("x,y"), for its travel step */
static gboolean
host_guidance_place(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfQuestWaypoint) w = NULL;
	g_autofree gchar *text = NULL;
	gboolean ok;

	(void)scripting;
	w = waypoint_of(user_data, "lf.guidance.place", n_args, args, &ok, error);
	if (!ok)
		return FALSE;
	if (w == NULL || w->map_x < 0 || w->map_y < 0)
		return TRUE;
	text = g_strdup_printf("%d,%d", w->map_x, w->map_y);
	lf_script_return_string(return_value, text);
	return TRUE;
}

static gboolean
host_guidance_marks(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) marks = NULL;
	LfQuestGuidance *guidance;
	GString *out;
	guint i;

	(void)scripting;
	(void)args;
	guidance = require_guidance(user_data, "lf.guidance.marks", n_args, 0, 0, error);
	if (guidance == NULL)
		return FALSE;
	marks = lf_quest_guidance_get_map_marks(guidance);
	out = g_string_new(NULL);
	for (i = 0; i < marks->len; i++) {
		const LfQuestObjective *o;

		o = (const LfQuestObjective *)g_ptr_array_index(marks, i);
		g_string_append_printf(out, "%s%d,%d:%s", i > 0 ? ";" : "", o->site.map_x, o->site.map_y,
		                       o->text);
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

static gboolean
host_guidance_asked(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestGuidance *guidance;
	LfQuestMachine *machine;
	LfQuest *quest;
	const gchar *symbol;
	guint64 uid;
	gint resource;

	(void)scripting;
	guidance = require_guidance(user_data, "lf.guidance.asked", n_args, 2, 2, error);
	if (guidance == NULL || !require_uid("lf.guidance.asked", args, 0, &uid, error))
		return FALSE;
	symbol = lf_script_require_string("lf.guidance.asked", args, 1, error);
	if (symbol == NULL)
		return FALSE;
	machine = lf_quest_guidance_get_machine(guidance);
	quest = machine != NULL ? lf_quest_machine_get_quest(machine, uid) : NULL;
	resource = quest != NULL ? lf_quest_find_resource(quest, symbol) : -1;
	if (resource < 0) {
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	lf_quest_guidance_mark_asked(guidance, uid, (guint)resource);
	lf_script_return_boolean(return_value, lf_quest_guidance_is_asked(guidance, uid, (guint)resource));
	return TRUE;
}

static gboolean
host_guidance_repair(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestGuidance *guidance;

	(void)scripting;
	(void)args;
	guidance = require_guidance(user_data, "lf.guidance.repair", n_args, 0, 0, error);
	if (guidance == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_quest_guidance_repair(guidance));
	return TRUE;
}

const LfHostFunction lf_script_api_guidance_functions[] = {
	{ "lf_guidance_tier", host_guidance_tier },
	{ "lf_guidance_set_tier", host_guidance_set_tier },
	{ "lf_guidance_log", host_guidance_log },
	{ "lf_guidance_objectives", host_guidance_objectives },
	{ "lf_guidance_tracked", host_guidance_tracked },
	{ "lf_guidance_track", host_guidance_track },
	{ "lf_guidance_focus", host_guidance_focus },
	{ "lf_guidance_abandon", host_guidance_abandon },
	{ "lf_guidance_reclaim", host_guidance_reclaim },
	{ "lf_guidance_abandoned", host_guidance_abandoned },
	{ "lf_guidance_waypoint", host_guidance_waypoint },
	{ "lf_guidance_step", host_guidance_step },
	{ "lf_guidance_position", host_guidance_position },
	{ "lf_guidance_target", host_guidance_target },
	{ "lf_guidance_distance", host_guidance_distance },
	{ "lf_guidance_label", host_guidance_label },
	{ "lf_guidance_place", host_guidance_place },
	{ "lf_guidance_marks", host_guidance_marks },
	{ "lf_guidance_asked", host_guidance_asked },
	{ "lf_guidance_repair", host_guidance_repair },
	{ NULL, NULL }
};

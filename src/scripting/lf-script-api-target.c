/*
 * lf-script-api-target.c - lf.target.*: tab targeting
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.target and the flat names lf_target_*: the target, the focus, Tab,
 * the crosshair click, auto-attack and /assist of the session's
 * #LfTargeting (docs/combat/targeting.org).  Units are written as
 * "kind\tid\tname\treaction\thealth\tdead" lines (the id a decimal
 * string: 64-bit load ids do not fit script numbers).  Refusals that are
 * part of play return false; a call without a session raises
 * LF_ERROR_UNSUPPORTED.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the session's targeting (LF_ERROR_UNSUPPORTED without it) */
static LfTargeting *
require_targeting(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfTargeting *targeting;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	targeting = lf_targeting_get_for_session(session);
	if (targeting == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no targeting", name);
	return targeting;
}

#define TARGET_BEGIN(fname, lo, hi) \
	LfTargeting *targeting; \
	(void)scripting; \
	(void)args; \
	if (!lf_script_check_arity((fname), n_args, (lo), (hi), error)) \
		return FALSE; \
	targeting = require_targeting(user_data, (fname), error); \
	if (targeting == NULL) \
		return FALSE

/* an optional string argument; absent or nil gives @fallback */
static const gchar *
optional_string(
	const GValue *args,
	guint         n_args,
	guint         index,
	const gchar  *fallback
){
	if (index >= n_args || !G_VALUE_HOLDS_STRING(&args[index]) || g_value_get_string(&args[index]) == NULL)
		return fallback;
	return g_value_get_string(&args[index]);
}

/* one unit as a line */
static void
append_unit(
	GString            *out,
	const LfTargetUnit *unit
){
	g_string_append_printf(out, "%s%s\t%" G_GUINT64_FORMAT "\t%s\t%s\t%.3f\t%s", out->len > 0 ? "\n" : "",
	                       lf_enum_to_nick(LF_TYPE_TARGET_KIND, (gint)unit->kind), unit->id,
	                       unit->name != NULL ? unit->name : "",
	                       lf_enum_to_nick(LF_TYPE_TARGET_REACTION, (gint)unit->reaction), unit->health,
	                       unit->dead ? "true" : "false");
}

/* lf.target.enabled() -> combat.tab-targeting is on */
static gboolean
host_target_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	TARGET_BEGIN("lf.target.enabled", 0, 0);
	lf_script_return_boolean(return_value, lf_targeting_is_enabled(targeting));
	return TRUE;
}

/* lf.target.describe([unit]) -> the unit's line ("target", "focus",
 * "targettarget", "mouseover", "player", "party1", a name), "" for none */
static gboolean
host_target_describe(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfTargetUnit) unit = NULL;
	g_autoptr(GString) text = NULL;

	TARGET_BEGIN("lf.target.describe", 0, 1);
	unit = lf_targeting_resolve(targeting, optional_string(args, n_args, 0, "target"));
	text = g_string_new(NULL);
	if (unit != NULL)
		append_unit(text, unit);
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

/* lf.target.id([unit]) -> the unit's id as a string, "" for none */
static gboolean
host_target_id(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfTargetUnit) unit = NULL;

	TARGET_BEGIN("lf.target.id", 0, 1);
	unit = lf_targeting_resolve(targeting, optional_string(args, n_args, 0, "target"));
	if (unit == NULL)
		lf_script_return_string(return_value, "");
	else
		lf_script_return_load_id(return_value, unit->id);
	return TRUE;
}

/* lf.target.set(kind, id) -> true when the unit exists */
static gboolean
host_target_set(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	gint kind;
	guint64 id;

	TARGET_BEGIN("lf.target.set", 2, 2);
	if (!lf_script_optional_nick("lf.target.set", LF_TYPE_TARGET_KIND, args, n_args, 0,
	                             LF_TARGET_KIND_NONE, &kind, error) ||
	    !lf_script_require_load_id("lf.target.set", args, 1, &id, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_targeting_set_target(targeting, (LfTargetKind)kind, id));
	return TRUE;
}

/* lf.target.clear() -> true when there was a target */
static gboolean
host_target_clear(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	TARGET_BEGIN("lf.target.clear", 0, 0);
	lf_script_return_boolean(return_value, lf_targeting_clear_target(targeting));
	return TRUE;
}

/* lf.target.next([filter[, backwards]]) -> true when a target was set (Tab) */
static gboolean
host_target_next(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	gint filter;
	gboolean backwards;

	TARGET_BEGIN("lf.target.next", 0, 2);
	if (!lf_script_optional_nick("lf.target.next", LF_TYPE_TARGET_FILTER, args, n_args, 0,
	                             LF_TARGET_FILTER_HOSTILE, &filter, error))
		return FALSE;
	backwards = n_args > 1 && lf_script_value_is_truthy(&args[1]);
	lf_script_return_boolean(return_value, lf_targeting_cycle(targeting, (LfTargetFilter)filter, backwards));
	return TRUE;
}

/* lf.target.order([filter]) -> the Tab order, one unit per line */
static gboolean
host_target_order(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) order = NULL;
	g_autoptr(GString) text = NULL;
	gint filter;
	guint i;

	TARGET_BEGIN("lf.target.order", 0, 1);
	if (!lf_script_optional_nick("lf.target.order", LF_TYPE_TARGET_FILTER, args, n_args, 0,
	                             LF_TARGET_FILTER_HOSTILE, &filter, error))
		return FALSE;
	order = lf_targeting_order(targeting, (LfTargetFilter)filter);
	text = g_string_new(NULL);
	for (i = 0; i < order->len; i++)
		append_unit(text, (const LfTargetUnit *)g_ptr_array_index(order, i));
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

/* lf.target.click() -> true when the unit under the crosshair became the target */
static gboolean
host_target_click(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	TARGET_BEGIN("lf.target.click", 0, 0);
	lf_script_return_boolean(return_value, lf_targeting_click(targeting, NULL, NULL));
	return TRUE;
}

/* lf.target.last() -> true when the last target came back */
static gboolean
host_target_last(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	TARGET_BEGIN("lf.target.last", 0, 0);
	lf_script_return_boolean(return_value, lf_targeting_target_last(targeting));
	return TRUE;
}

/* lf.target.focus() -> true when the target became the focus */
static gboolean
host_target_focus(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	TARGET_BEGIN("lf.target.focus", 0, 0);
	lf_script_return_boolean(return_value, lf_targeting_focus_target(targeting));
	return TRUE;
}

/* lf.target.clear_focus() -> true when there was a focus */
static gboolean
host_target_clear_focus(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	TARGET_BEGIN("lf.target.clear_focus", 0, 0);
	lf_script_return_boolean(return_value, lf_targeting_clear_focus(targeting));
	return TRUE;
}

/* lf.target.target_focus() -> true when the focus became the target */
static gboolean
host_target_target_focus(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	TARGET_BEGIN("lf.target.target_focus", 0, 0);
	lf_script_return_boolean(return_value, lf_targeting_target_focus(targeting));
	return TRUE;
}

/* lf.target.start_attack() -> true when auto-attack is on */
static gboolean
host_target_start_attack(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	gboolean ok;

	TARGET_BEGIN("lf.target.start_attack", 0, 0);
	ok = lf_targeting_start_attack(targeting, &refused);
	if (!ok)
		g_debug("lf.target.start_attack: %s", refused->message);
	lf_script_return_boolean(return_value, ok);
	return TRUE;
}

/* lf.target.stop_attack() -> true when it was on */
static gboolean
host_target_stop_attack(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	TARGET_BEGIN("lf.target.stop_attack", 0, 0);
	lf_script_return_boolean(return_value, lf_targeting_stop_attack(targeting, "stopped"));
	return TRUE;
}

/* lf.target.attacking() -> auto-attack is on */
static gboolean
host_target_attacking(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	TARGET_BEGIN("lf.target.attacking", 0, 0);
	lf_script_return_boolean(return_value, lf_targeting_is_attacking(targeting));
	return TRUE;
}

/* lf.target.swings() -> swings and shots auto-attack started */
static gboolean
host_target_swings(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	TARGET_BEGIN("lf.target.swings", 0, 0);
	lf_script_return_int(return_value, (gint64)lf_targeting_get_swing_count(targeting));
	return TRUE;
}

/* lf.target.stop_reason() -> why auto-attack last stopped ("" never) */
static gboolean
host_target_stop_reason(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *reason;

	TARGET_BEGIN("lf.target.stop_reason", 0, 0);
	reason = lf_targeting_get_stop_reason(targeting);
	lf_script_return_string(return_value, reason != NULL ? reason : "");
	return TRUE;
}

/* lf.target.assist([name]) -> true when the unit's target became the target */
static gboolean
host_target_assist(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	gboolean ok;

	TARGET_BEGIN("lf.target.assist", 0, 1);
	ok = lf_targeting_assist(targeting, optional_string(args, n_args, 0, NULL), &refused);
	if (!ok)
		g_debug("lf.target.assist: %s", refused->message);
	lf_script_return_boolean(return_value, ok);
	return TRUE;
}

/* lf.target.key_notes() -> what the option's keys displaced, one per line */
static gboolean
host_target_key_notes(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) notes = NULL;
	g_autofree gchar *text = NULL;

	TARGET_BEGIN("lf.target.key_notes", 0, 0);
	notes = lf_targeting_get_key_notes(targeting);
	text = g_strjoinv("\n", notes);
	lf_script_return_string(return_value, text);
	return TRUE;
}

const LfHostFunction lf_script_api_target_functions[] = {
	{ "lf_target_enabled", host_target_enabled },
	{ "lf_target_describe", host_target_describe },
	{ "lf_target_id", host_target_id },
	{ "lf_target_set", host_target_set },
	{ "lf_target_clear", host_target_clear },
	{ "lf_target_next", host_target_next },
	{ "lf_target_order", host_target_order },
	{ "lf_target_click", host_target_click },
	{ "lf_target_last", host_target_last },
	{ "lf_target_focus", host_target_focus },
	{ "lf_target_clear_focus", host_target_clear_focus },
	{ "lf_target_target_focus", host_target_target_focus },
	{ "lf_target_start_attack", host_target_start_attack },
	{ "lf_target_stop_attack", host_target_stop_attack },
	{ "lf_target_attacking", host_target_attacking },
	{ "lf_target_swings", host_target_swings },
	{ "lf_target_stop_reason", host_target_stop_reason },
	{ "lf_target_assist", host_target_assist },
	{ "lf_target_key_notes", host_target_key_notes },
	{ NULL, NULL }
};

/*
 * lf-script-api-quest.c - lf.quest.*: the quest machine
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M7 quest lane, written by the
 * M6 contract; U6.7 owns it afterwards and adds the M6 functions:
 * offers, persons).  The session's #LfQuestMachine:
 *
 *   start(name) -> int               starts a quest by name; its run's uid
 *   list() -> string                 every run as "uid:name:status",
 *                                    comma separated, oldest first
 *   status(uid) -> string            LfQuestStatus nick ("none",
 *                                    "scheduled", "active", "complete",
 *                                    "tombstoned")
 *   success(uid) -> bool             the run ended successfully
 *   task(uid, name) -> bool          a task is set
 *   set_task(uid, name, on) -> true  sets or clears a task
 *   global(index) -> bool            a global quest variable (0 .. 63)
 *   set_global(index, on) -> true
 *   click(uid, resource) -> bool     clicks a resource (symbol) as the
 *                                    player would; false for an unknown one
 *   kill(uid, foe) -> bool           reports a foe (symbol) killed
 *   answer(prompt, button) -> bool   answers a pending prompt
 *   log() -> string                  the journal: one "uid:quest:step"
 *                                    entry per step, comma separated
 *   stop(uid) -> true                ends a run now ("end" is a Lua
 *                                    keyword)
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the session's machine (after an arity check), or an error */
static LfQuestMachine *
require_machine(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfQuestMachine *machine;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	machine = lf_session_get_quest_machine(session);
	if (machine == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the session has no quest machine",
		            name);
	return machine;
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
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: uid must not be negative",
		            name);
		return FALSE;
	}
	*out = (guint64)number;
	return TRUE;
}

/* a resource of a run by symbol, or an error */
static gboolean
require_resource(
	LfQuestMachine  *machine,
	const gchar     *name,
	guint64          uid,
	const gchar     *symbol,
	guint           *out,
	GError         **error
){
	LfQuest *quest;
	gint index;

	quest = lf_quest_machine_get_quest(machine, uid);
	if (quest == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no quest run %" G_GUINT64_FORMAT,
		            name, uid);
		return FALSE;
	}
	index = lf_quest_find_resource(quest, symbol);
	if (index < 0)
		return FALSE;
	*out = (guint)index;
	return TRUE;
}

static gboolean
host_quest_start(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestMachine *machine;
	const gchar *name;
	guint64 uid;

	(void)scripting;
	machine = require_machine(user_data, "lf.quest.start", n_args, 1, 1, error);
	if (machine == NULL)
		return FALSE;
	name = lf_script_require_string("lf.quest.start", args, 0, error);
	if (name == NULL)
		return FALSE;
	uid = lf_quest_machine_start_quest_by_name(machine, name, error);
	if (uid == 0)
		return FALSE;
	lf_script_return_int(return_value, (gint64)uid);
	return TRUE;
}

static gboolean
host_quest_list(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree guint64 *uids = NULL;
	g_autoptr(GString) text = NULL;
	LfQuestMachine *machine;
	guint n_uids;
	guint i;

	(void)scripting;
	(void)args;
	machine = require_machine(user_data, "lf.quest.list", n_args, 0, 0, error);
	if (machine == NULL)
		return FALSE;
	uids = lf_quest_machine_get_quest_uids(machine, &n_uids);
	text = g_string_new(NULL);
	for (i = 0; i < n_uids; i++) {
		LfQuest *quest;

		quest = lf_quest_machine_get_quest(machine, uids[i]);
		g_string_append_printf(text, "%s%" G_GUINT64_FORMAT ":%s:%s", i > 0 ? "," : "", uids[i],
		                       quest != NULL && lf_quest_get_name(quest) != NULL
		                       ? lf_quest_get_name(quest) : "",
		                       lf_enum_to_nick(LF_TYPE_QUEST_STATUS,
		                                       (gint)lf_quest_machine_get_status(machine, uids[i])));
	}
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

static gboolean
host_quest_status(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestMachine *machine;
	guint64 uid;

	(void)scripting;
	machine = require_machine(user_data, "lf.quest.status", n_args, 1, 1, error);
	if (machine == NULL || !require_uid("lf.quest.status", args, 0, &uid, error))
		return FALSE;
	lf_script_return_string(return_value,
		lf_enum_to_nick(LF_TYPE_QUEST_STATUS, (gint)lf_quest_machine_get_status(machine, uid)));
	return TRUE;
}

static gboolean
host_quest_success(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestMachine *machine;
	guint64 uid;

	(void)scripting;
	machine = require_machine(user_data, "lf.quest.success", n_args, 1, 1, error);
	if (machine == NULL || !require_uid("lf.quest.success", args, 0, &uid, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_quest_machine_get_success(machine, uid));
	return TRUE;
}

static gboolean
host_quest_task(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestMachine *machine;
	const gchar *task;
	guint64 uid;

	(void)scripting;
	machine = require_machine(user_data, "lf.quest.task", n_args, 2, 2, error);
	if (machine == NULL || !require_uid("lf.quest.task", args, 0, &uid, error))
		return FALSE;
	task = lf_script_require_string("lf.quest.task", args, 1, error);
	if (task == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_quest_machine_is_task_set(machine, uid, task));
	return TRUE;
}

static gboolean
host_quest_set_task(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestMachine *machine;
	const gchar *task;
	guint64 uid;

	(void)scripting;
	machine = require_machine(user_data, "lf.quest.set_task", n_args, 3, 3, error);
	if (machine == NULL || !require_uid("lf.quest.set_task", args, 0, &uid, error))
		return FALSE;
	task = lf_script_require_string("lf.quest.set_task", args, 1, error);
	if (task == NULL)
		return FALSE;
	lf_quest_machine_set_task(machine, uid, task, lf_script_value_is_truthy(&args[2]));
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* a global variable index argument (0 .. LF_QUEST_GLOBAL_VAR_COUNT - 1) */
static gboolean
require_global(
	const gchar   *name,
	const GValue  *args,
	guint         *out,
	GError       **error
){
	gdouble number;

	if (!lf_script_require_number(name, args, 0, &number, error))
		return FALSE;
	if (number < 0.0 || number >= (gdouble)LF_QUEST_GLOBAL_VAR_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: index must be 0..%d", name,
		            LF_QUEST_GLOBAL_VAR_COUNT - 1);
		return FALSE;
	}
	*out = (guint)number;
	return TRUE;
}

static gboolean
host_quest_global(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestMachine *machine;
	guint index;

	(void)scripting;
	machine = require_machine(user_data, "lf.quest.global", n_args, 1, 1, error);
	if (machine == NULL || !require_global("lf.quest.global", args, &index, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_quest_machine_get_global(machine, index));
	return TRUE;
}

static gboolean
host_quest_set_global(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestMachine *machine;
	guint index;

	(void)scripting;
	machine = require_machine(user_data, "lf.quest.set_global", n_args, 2, 2, error);
	if (machine == NULL || !require_global("lf.quest.set_global", args, &index, error))
		return FALSE;
	lf_quest_machine_set_global(machine, index, lf_script_value_is_truthy(&args[1]));
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_quest_click(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestMachine *machine;
	const gchar *symbol;
	guint64 uid;
	guint resource;

	(void)scripting;
	machine = require_machine(user_data, "lf.quest.click", n_args, 2, 2, error);
	if (machine == NULL || !require_uid("lf.quest.click", args, 0, &uid, error))
		return FALSE;
	symbol = lf_script_require_string("lf.quest.click", args, 1, error);
	if (symbol == NULL)
		return FALSE;
	if (!require_resource(machine, "lf.quest.click", uid, symbol, &resource, error)) {
		if (error != NULL && *error != NULL)
			return FALSE;
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	lf_quest_machine_click(machine, uid, resource);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_quest_kill(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestMachine *machine;
	const gchar *symbol;
	guint64 uid;
	guint foe;

	(void)scripting;
	machine = require_machine(user_data, "lf.quest.kill", n_args, 2, 2, error);
	if (machine == NULL || !require_uid("lf.quest.kill", args, 0, &uid, error))
		return FALSE;
	symbol = lf_script_require_string("lf.quest.kill", args, 1, error);
	if (symbol == NULL)
		return FALSE;
	if (!require_resource(machine, "lf.quest.kill", uid, symbol, &foe, error)) {
		if (error != NULL && *error != NULL)
			return FALSE;
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	lf_quest_machine_foe_killed(machine, uid, foe);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_quest_answer(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestMachine *machine;
	gdouble prompt;
	gdouble button;

	(void)scripting;
	machine = require_machine(user_data, "lf.quest.answer", n_args, 2, 2, error);
	if (machine == NULL ||
	    !lf_script_require_number("lf.quest.answer", args, 0, &prompt, error) ||
	    !lf_script_require_number("lf.quest.answer", args, 1, &button, error))
		return FALSE;
	if (prompt < 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.quest.answer: bad prompt");
		return FALSE;
	}
	lf_script_return_boolean(return_value,
		lf_quest_machine_answer_prompt(machine, (guint)prompt, (gint)button));
	return TRUE;
}

static gboolean
host_quest_log(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) log = NULL;
	g_autoptr(GString) text = NULL;
	LfQuestMachine *machine;
	guint i;

	(void)scripting;
	(void)args;
	machine = require_machine(user_data, "lf.quest.log", n_args, 0, 0, error);
	if (machine == NULL)
		return FALSE;
	log = lf_quest_machine_get_log(machine, 0);
	text = g_string_new(NULL);
	for (i = 0; log != NULL && i < log->len; i++) {
		const LfQuestLogEntry *entry;

		entry = (const LfQuestLogEntry *)g_ptr_array_index(log, i);
		g_string_append_printf(text, "%s%" G_GUINT64_FORMAT ":%s:%u", i > 0 ? "," : "",
		                       entry->uid, entry->quest != NULL ? entry->quest : "", entry->step);
	}
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

static gboolean
host_quest_stop(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestMachine *machine;
	guint64 uid;

	(void)scripting;
	machine = require_machine(user_data, "lf.quest.stop", n_args, 1, 1, error);
	if (machine == NULL || !require_uid("lf.quest.stop", args, 0, &uid, error))
		return FALSE;
	lf_quest_machine_end_quest(machine, uid);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

const LfHostFunction lf_script_api_quest_functions[] = {
	{ "lf_quest_start", host_quest_start },
	{ "lf_quest_list", host_quest_list },
	{ "lf_quest_status", host_quest_status },
	{ "lf_quest_success", host_quest_success },
	{ "lf_quest_task", host_quest_task },
	{ "lf_quest_set_task", host_quest_set_task },
	{ "lf_quest_global", host_quest_global },
	{ "lf_quest_set_global", host_quest_set_global },
	{ "lf_quest_click", host_quest_click },
	{ "lf_quest_kill", host_quest_kill },
	{ "lf_quest_answer", host_quest_answer },
	{ "lf_quest_log", host_quest_log },
	{ "lf_quest_stop", host_quest_stop },
	{ NULL, NULL }
};

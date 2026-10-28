/*
 * lf-script-api-brain.c - lf.brain.*: the decision model that plays
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M24), bound as the nested
 * table lf.brain and the flat names lf_brain_*.  It drives the
 * session's #LfBrain (src/brain/lf-brain.h, docs/brain/):
 *
 *   start([goal]) -> true                 plays towards the goal ("play",
 *                                         "opening", "guild:NAME",
 *                                         "daedra:NAME", "mainquest",
 *                                         "ending:NAME"; nil: brain.goal);
 *                                         a character is created first
 *                                         when the session has none
 *   stop()                                stops playing
 *   playing() -> bool, state() -> nick    "idle", "playing", "done",
 *                                         "failed", "stopped"
 *   goal(), stage(), message() -> string|nil
 *   decisions() -> int, questions() -> int
 *   decision([n]) -> string|nil           the n-th newest decision
 *   status() -> string (YAML), facts() -> string (JSON)
 *   journal(path)                         where the next start journals
 *                                         ("none": nowhere)
 *   replay(journal) -> true               the next start answers from a
 *                                         journal instead of a model
 *   quest() -> uid|nil                    the run the goal plays
 *   built_in() -> bool                    the build asks models (AI=1)
 *
 * start() raises the brain's error (no model in the build, an unknown
 * goal, the character not created).
 */

#include "scripting/lf-script-api-private.h"

#include "brain/lf-brain.h"

#define BRAIN_HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

/* the session's brain, created on first use */
static LfBrain *
require_brain(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	return session != NULL ? lf_brain_ensure_for_session(session) : NULL;
}

/* an optional string argument: nil or absent gives NULL */
static const gchar *
optional_string(
	const GValue *args,
	guint         n_args,
	guint         index
){
	if (index >= n_args || !G_IS_VALUE(&args[index]))
		return NULL;
	return lf_script_value_get_string(&args[index]);
}

BRAIN_HOST(host_brain_start)
{
	LfBrain *brain;

	(void)scripting;
	brain = require_brain(user_data, "lf.brain.start", n_args, 0, 1, error);
	if (brain == NULL || !lf_brain_start(brain, optional_string(args, n_args, 0), error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

BRAIN_HOST(host_brain_stop)
{
	LfBrain *brain;

	(void)scripting;
	(void)args;
	(void)return_value;
	brain = require_brain(user_data, "lf.brain.stop", n_args, 0, 0, error);
	if (brain == NULL)
		return FALSE;
	lf_brain_stop(brain);
	return TRUE;
}

BRAIN_HOST(host_brain_playing)
{
	LfBrain *brain;

	(void)scripting;
	(void)args;
	brain = require_brain(user_data, "lf.brain.playing", n_args, 0, 0, error);
	if (brain == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_brain_is_playing(brain));
	return TRUE;
}

BRAIN_HOST(host_brain_state)
{
	LfBrain *brain;

	(void)scripting;
	(void)args;
	brain = require_brain(user_data, "lf.brain.state", n_args, 0, 0, error);
	if (brain == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_BRAIN_STATE, (gint)lf_brain_get_state(brain)));
	return TRUE;
}

BRAIN_HOST(host_brain_goal)
{
	LfBrain *brain;

	(void)scripting;
	(void)args;
	brain = require_brain(user_data, "lf.brain.goal", n_args, 0, 0, error);
	if (brain == NULL)
		return FALSE;
	if (lf_brain_get_goal(brain) != NULL)
		lf_script_return_string(return_value, lf_brain_get_goal(brain));
	return TRUE;
}

BRAIN_HOST(host_brain_stage)
{
	LfBrain *brain;

	(void)scripting;
	(void)args;
	brain = require_brain(user_data, "lf.brain.stage", n_args, 0, 0, error);
	if (brain == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_brain_get_stage(brain));
	return TRUE;
}

BRAIN_HOST(host_brain_message)
{
	LfBrain *brain;

	(void)scripting;
	(void)args;
	brain = require_brain(user_data, "lf.brain.message", n_args, 0, 0, error);
	if (brain == NULL)
		return FALSE;
	if (lf_brain_get_message(brain) != NULL)
		lf_script_return_string(return_value, lf_brain_get_message(brain));
	return TRUE;
}

BRAIN_HOST(host_brain_decisions)
{
	LfBrain *brain;

	(void)scripting;
	(void)args;
	brain = require_brain(user_data, "lf.brain.decisions", n_args, 0, 0, error);
	if (brain == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_brain_get_n_decisions(brain));
	return TRUE;
}

BRAIN_HOST(host_brain_questions)
{
	LfBrain *brain;

	(void)scripting;
	(void)args;
	brain = require_brain(user_data, "lf.brain.questions", n_args, 0, 0, error);
	if (brain == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_brain_get_n_questions(brain));
	return TRUE;
}

BRAIN_HOST(host_brain_decision)
{
	LfBrain *brain;
	gint64 index = 0;

	(void)scripting;
	brain = require_brain(user_data, "lf.brain.decision", n_args, 0, 1, error);
	if (brain == NULL)
		return FALSE;
	if (n_args == 1 && G_IS_VALUE(&args[0]) && !lf_script_value_get_int64(&args[0], &index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.brain.decision: an index");
		return FALSE;
	}
	if (index >= 0 && lf_brain_get_decision(brain, (guint)index) != NULL)
		lf_script_return_string(return_value, lf_brain_get_decision(brain, (guint)index));
	return TRUE;
}

BRAIN_HOST(host_brain_status)
{
	g_autofree gchar *text = NULL;
	LfBrain *brain;

	(void)scripting;
	(void)args;
	brain = require_brain(user_data, "lf.brain.status", n_args, 0, 0, error);
	if (brain == NULL)
		return FALSE;
	text = lf_brain_dup_status(brain);
	lf_script_return_string(return_value, text);
	return TRUE;
}

BRAIN_HOST(host_brain_facts)
{
	g_autofree gchar *text = NULL;
	LfBrain *brain;

	(void)scripting;
	(void)args;
	brain = require_brain(user_data, "lf.brain.facts", n_args, 0, 0, error);
	if (brain == NULL)
		return FALSE;
	text = lf_brain_dup_facts(brain);
	lf_script_return_string(return_value, text);
	return TRUE;
}

BRAIN_HOST(host_brain_journal)
{
	LfBrain *brain;
	const gchar *path;

	(void)scripting;
	(void)return_value;
	brain = require_brain(user_data, "lf.brain.journal", n_args, 1, 1, error);
	if (brain == NULL)
		return FALSE;
	path = lf_script_require_string("lf.brain.journal", args, 0, error);
	if (path == NULL)
		return FALSE;
	lf_brain_set_journal(brain, path);
	return TRUE;
}

BRAIN_HOST(host_brain_replay)
{
	g_autoptr(GObject) decider = NULL;
	LfBrain *brain;
	const gchar *path;

	(void)scripting;
	brain = require_brain(user_data, "lf.brain.replay", n_args, 1, 1, error);
	if (brain == NULL)
		return FALSE;
	path = lf_script_require_string("lf.brain.replay", args, 0, error);
	if (path == NULL)
		return FALSE;
	decider = lf_brain_replay_decider_new(path, error);
	if (decider == NULL)
		return FALSE;
	lf_brain_set_decider(brain, decider);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

BRAIN_HOST(host_brain_quest)
{
	LfBrain *brain;

	(void)scripting;
	(void)args;
	brain = require_brain(user_data, "lf.brain.quest", n_args, 0, 0, error);
	if (brain == NULL)
		return FALSE;
	if (lf_brain_get_goal_uid(brain) != 0)
		lf_script_return_int(return_value, (gint64)lf_brain_get_goal_uid(brain));
	return TRUE;
}

BRAIN_HOST(host_brain_built_in)
{
	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.brain.built_in", n_args, 0, 0, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_brain_is_built_in());
	return TRUE;
}

const LfHostFunction lf_script_api_brain_functions[] = {
	{ "lf_brain_start", host_brain_start },
	{ "lf_brain_stop", host_brain_stop },
	{ "lf_brain_playing", host_brain_playing },
	{ "lf_brain_state", host_brain_state },
	{ "lf_brain_goal", host_brain_goal },
	{ "lf_brain_stage", host_brain_stage },
	{ "lf_brain_message", host_brain_message },
	{ "lf_brain_decisions", host_brain_decisions },
	{ "lf_brain_questions", host_brain_questions },
	{ "lf_brain_decision", host_brain_decision },
	{ "lf_brain_status", host_brain_status },
	{ "lf_brain_facts", host_brain_facts },
	{ "lf_brain_journal", host_brain_journal },
	{ "lf_brain_replay", host_brain_replay },
	{ "lf_brain_quest", host_brain_quest },
	{ "lf_brain_built_in", host_brain_built_in },
	{ NULL, NULL }
};

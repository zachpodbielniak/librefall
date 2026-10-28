/*
 * lf-script-api-test-quest.c - lf.test.quest_*: the certification helpers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0); U7.2 (m7-certify) owns this file and implemented
 * the actions behind it (quest/lf-quest-certify.c).  Host functions
 * of the lf.test table (listed in lf-script-api-test.c's table, so they
 * nest as lf.test.*) over #LfQuestRecorder, the session's #LfCinematics
 * and the lf_quest_certify_*() actions of quest/lf-quest-certify.h:
 *
 *   quest_watch() -> true            creates the script's recorder now
 *                                    (every other helper creates it too;
 *                                    call this first to see everything)
 *   quest_log() -> string            the recorder's lines, "\n" separated
 *   quest_message_seen(quest, id)    bool; quest nil matches any quest
 *   quest_task_seen(quest, task)     bool
 *   quest_ended(quest) -> bool|nil   nil while no run of it ended, else
 *                                    whether it succeeded
 *   quest_goto(uid, symbol) -> bool  lf_quest_certify_goto()
 *   quest_meet(uid, symbol) -> bool  lf_quest_certify_meet()
 *   quest_defeat(uid, symbol)        lf_quest_certify_defeat()
 *   quest_take(uid, symbol)          lf_quest_certify_take()
 *   quest_describe(uid) -> string|nil
 *   cinematics() -> string           the first file of every finished
 *                                    cinematic, comma separated
 *   give_gold(amount) -> int         the player's purse grows by amount
 *                                    (a certification's money for priced
 *                                    services: the Daedra summoning's
 *                                    100000 gold and more); the new total
 *
 * The four actions raise the certify functions' errors ("certify: ..."
 * messages: an unknown run or symbol, nobody standing where a person
 * lives, an item lying nowhere, a dead player); the certification
 * library tests/certify/lib/cert.lua catches them with pcall where a
 * failure is a finding rather than the end of the run.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

LfQuestRecorder *
lf_script_api_quest_recorder(LfScriptApi *self)
{
	if (self->quest_recorder == NULL && self->hooks != NULL)
		self->quest_recorder = lf_quest_recorder_new(self->hooks);
	return self->quest_recorder;
}

/* lf.test.quest_watch() */
gboolean
lf_script_test_quest_watch(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.test.quest_watch", n_args, 0, 0, error))
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_script_api_quest_recorder(LF_SCRIPT_API(user_data)) != NULL);
	return TRUE;
}

/* lf.test.quest_log() */
gboolean
lf_script_test_quest_log(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestRecorder *recorder;
	g_autofree gchar *log = NULL;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.test.quest_log", n_args, 0, 0, error))
		return FALSE;
	recorder = lf_script_api_quest_recorder(LF_SCRIPT_API(user_data));
	log = recorder != NULL ? lf_quest_recorder_get_log(recorder) : g_strdup("");
	lf_script_return_string(return_value, log);
	return TRUE;
}

/* an optional quest name: nil or "" for any */
static const gchar *
optional_quest(const GValue *value)
{
	const gchar *quest;

	quest = lf_script_value_get_string(value);
	return quest != NULL && *quest != '\0' ? quest : NULL;
}

/* lf.test.quest_message_seen(quest, id) */
gboolean
lf_script_test_quest_message_seen(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestRecorder *recorder;
	gint64 message;

	(void)scripting;
	if (!lf_script_check_arity("lf.test.quest_message_seen", n_args, 2, 2, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[1], &message)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.test.quest_message_seen: argument 2 (message id) must be a number");
		return FALSE;
	}
	recorder = lf_script_api_quest_recorder(LF_SCRIPT_API(user_data));
	lf_script_return_boolean(return_value,
	                         recorder != NULL &&
	                         lf_quest_recorder_has_message(recorder, optional_quest(&args[0]),
	                                                       (gint)message));
	return TRUE;
}

/* lf.test.quest_task_seen(quest, task) */
gboolean
lf_script_test_quest_task_seen(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestRecorder *recorder;
	const gchar *task;

	(void)scripting;
	if (!lf_script_check_arity("lf.test.quest_task_seen", n_args, 2, 2, error))
		return FALSE;
	task = lf_script_require_string("lf.test.quest_task_seen", args, 1, error);
	if (task == NULL)
		return FALSE;
	recorder = lf_script_api_quest_recorder(LF_SCRIPT_API(user_data));
	lf_script_return_boolean(return_value,
	                         recorder != NULL &&
	                         lf_quest_recorder_has_task(recorder, optional_quest(&args[0]), task));
	return TRUE;
}

/* lf.test.quest_ended(quest) */
gboolean
lf_script_test_quest_ended(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfQuestRecorder *recorder;
	const gchar *quest;
	gboolean success;

	(void)scripting;
	if (!lf_script_check_arity("lf.test.quest_ended", n_args, 1, 1, error))
		return FALSE;
	quest = lf_script_require_string("lf.test.quest_ended", args, 0, error);
	if (quest == NULL)
		return FALSE;
	recorder = lf_script_api_quest_recorder(LF_SCRIPT_API(user_data));
	if (recorder != NULL && lf_quest_recorder_has_ended(recorder, quest, &success))
		lf_script_return_boolean(return_value, success);
	return TRUE;
}

/* the shared (uid, symbol) arguments of the four actions */
typedef gboolean (*CertifyAction)(LfSession    *session,
                                  guint64       uid,
                                  const gchar  *symbol,
                                  GError      **error);

static gboolean
run_action(
	const gchar    *name,
	CertifyAction   action,
	guint           n_args,
	const GValue   *args,
	GValue         *return_value,
	gpointer        user_data,
	GError        **error
){
	LfSession *session;
	const gchar *symbol;
	gint64 uid;

	if (!lf_script_check_arity(name, n_args, 2, 2, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &uid) || uid <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument 1 must be a quest uid", name);
		return FALSE;
	}
	symbol = lf_script_require_string(name, args, 1, error);
	if (symbol == NULL)
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return FALSE;
	/* M24: while the brain plays, the harness's shortcuts are not the
	 * player's: a brain run that reached for one would not count */
	if (lf_brain_get_for_session(session) != NULL && lf_brain_is_playing(lf_brain_get_for_session(session))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "%s: the brain plays this session; the harness's actions are refused", name);
		return FALSE;
	}
	/* every lf.test.quest_* helper starts the recorder */
	lf_script_api_quest_recorder(LF_SCRIPT_API(user_data));
	if (!action(session, (guint64)uid, symbol, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.test.quest_goto(uid, symbol) */
gboolean
lf_script_test_quest_goto(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return run_action("lf.test.quest_goto", lf_quest_certify_goto, n_args, args, return_value,
	                  user_data, error);
}

/* lf.test.quest_meet(uid, symbol) */
gboolean
lf_script_test_quest_meet(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return run_action("lf.test.quest_meet", lf_quest_certify_meet, n_args, args, return_value,
	                  user_data, error);
}

/* lf.test.quest_defeat(uid, symbol) */
gboolean
lf_script_test_quest_defeat(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return run_action("lf.test.quest_defeat", lf_quest_certify_defeat, n_args, args,
	                  return_value, user_data, error);
}

/* lf.test.quest_take(uid, symbol) */
gboolean
lf_script_test_quest_take(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return run_action("lf.test.quest_take", lf_quest_certify_take, n_args, args, return_value,
	                  user_data, error);
}

/* lf.test.quest_describe(uid) */
gboolean
lf_script_test_quest_describe(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	g_autofree gchar *text = NULL;
	gint64 uid;

	(void)scripting;
	if (!lf_script_check_arity("lf.test.quest_describe", n_args, 1, 1, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &uid) || uid <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.test.quest_describe: argument 1 must be a quest uid");
		return FALSE;
	}
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.test.quest_describe",
	                                        error);
	if (session == NULL)
		return FALSE;
	text = lf_quest_certify_describe(session, (guint64)uid);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.test.cinematics() */
gboolean
lf_script_test_cinematics(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfCinematics *cinematics;
	GPtrArray *history;
	GString *out;
	guint i;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.test.cinematics", n_args, 0, 0, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.test.cinematics", error);
	if (session == NULL)
		return FALSE;
	cinematics = lf_session_get_cinematics(session);
	out = g_string_new(NULL);
	history = cinematics != NULL ? lf_cinematics_get_history(cinematics) : NULL;
	for (i = 0; history != NULL && i < history->len; i++) {
		if (i > 0)
			g_string_append_c(out, ',');
		g_string_append(out, (const gchar *)g_ptr_array_index(history, i));
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

/* lf.test.give_gold(amount): the purse of a certification (M7) */
gboolean
lf_script_test_give_gold(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfPlayer *player;
	gint64 amount;
	gint64 total;

	(void)scripting;
	if (!lf_script_check_arity("lf.test.give_gold", n_args, 1, 1, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &amount) || amount < 0 || amount > G_MAXINT / 2) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.test.give_gold: argument 1 (amount) must be a number in 0 .. %d",
		            G_MAXINT / 2);
		return FALSE;
	}
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.test.give_gold", error);
	if (session == NULL)
		return FALSE;
	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.test.give_gold: no player");
		return FALSE;
	}
	total = MIN((gint64)lf_entity_get_gold(LF_ENTITY(player)) + amount, (gint64)G_MAXINT);
	lf_entity_set_gold(LF_ENTITY(player), (gint)total);
	lf_script_return_int(return_value, total);
	return TRUE;
}

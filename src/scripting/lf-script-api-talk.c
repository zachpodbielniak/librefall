/*
 * lf-script-api-talk.c - lf.talk.*: conversations and text macros
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, created by the M6 contract
 * (U6.0) as thin wrappers over the C API; U6.4 (m6-talk) owns it and
 * implemented the subsystem (refusals raise LF_ERROR_NOT_ALLOWED as
 * script errors).
 *
 *   start(load_id) -> bool           begins talking to a person
 *   topics(category) -> string       captions of a category's topics
 *                                    (LfTalkQuestion nick: "local-building",
 *                                    "person", "work", "organization",
 *                                    "news"), separated by "|"
 *   ask(category, index[, tone]) -> string
 *                                    asks a topic (0 based) in a tone
 *                                    ("polite", "normal", "blunt"); the answer
 *   stop() -> true                   ends the conversation
 *   expand(text) -> string           expands the text's macros
 *   greeting() -> string|nil         the person's greeting (U6.4)
 *   question(category, index[, tone]) -> string|nil
 *                                    what the player says asking it (U6.4)
 *   reaction(load_id) -> int         the person's reaction to the player
 *                                    (below -20: no answer) (U6.4)
 *   rumors() -> int                  rumours in the mill (U6.4)
 */

#include "librefall.h"
#include "scripting/lf-script-api-m6-private.h"

static gboolean
host_talk_start(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;
	guint64 load_id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.talk.start", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_require_load_id("lf.talk.start", args, 0, &load_id, error))
		return FALSE;
	npc = lf_npc_manager_find(lf_session_get_npcs(session), load_id);
	if (npc == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.talk.start: no such person");
		return FALSE;
	}
	if (!lf_talk_manager_begin(lf_session_get_talk(session), npc, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_talk_topics(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	g_autoptr(GPtrArray) topics = NULL;
	g_autoptr(GString) text = NULL;
	gint category;
	guint i;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.talk.topics", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.talk.topics", LF_TYPE_TALK_QUESTION, args, n_args, 0, LF_TALK_QUESTION_NEWS, &category, error))
		return FALSE;
	topics = lf_talk_manager_get_topics(lf_session_get_talk(session), (LfTalkQuestion)category);
	text = g_string_new(NULL);
	for (i = 0; i < topics->len; i++) {
		const LfTalkTopic *topic;

		topic = (const LfTalkTopic *)g_ptr_array_index(topics, i);
		g_string_append_printf(text, "%s%s", i > 0 ? "|" : "", topic->caption != NULL ? topic->caption : "");
	}
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

static gboolean
host_talk_ask(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	g_autoptr(GPtrArray) topics = NULL;
	g_autofree gchar *answer = NULL;
	gint category;
	gint index;
	gint tone;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.talk.ask", n_args, 2, 3, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.talk.ask", LF_TYPE_TALK_QUESTION, args, n_args, 0, LF_TALK_QUESTION_NEWS, &category, error) ||
	    !lf_script_m6_require_int("lf.talk.ask", args, 1, &index, error) ||
	    !lf_script_optional_nick("lf.talk.ask", LF_TYPE_TALK_TONE, args, n_args, 2, LF_TALK_TONE_NORMAL, &tone, error))
		return FALSE;
	topics = lf_talk_manager_get_topics(lf_session_get_talk(session), (LfTalkQuestion)category);
	if (index < 0 || (guint)index >= topics->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.talk.ask: no topic %d", index);
		return FALSE;
	}
	answer = lf_talk_manager_ask(lf_session_get_talk(session), (const LfTalkTopic *)g_ptr_array_index(topics, (guint)index), (LfTalkTone)tone, error);
	if (answer == NULL)
		return FALSE;
	lf_script_return_string(return_value, answer);
	return TRUE;
}

static gboolean
host_talk_stop(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	session = lf_script_m6_session(user_data, "lf.talk.stop", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_talk_manager_end(lf_session_get_talk(session));
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_talk_expand(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	g_autofree gchar *expanded = NULL;
	const gchar *text;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.talk.expand", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	text = lf_script_require_string("lf.talk.expand", args, 0, error);
	if (text == NULL)
		return FALSE;
	expanded = lf_macros_expand(lf_session_get_macros(session), text, NULL);
	lf_script_return_string(return_value, expanded);
	return TRUE;
}

static gboolean
host_talk_greeting(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	g_autofree gchar *greeting = NULL;

	(void)scripting;
	(void)args;
	session = lf_script_m6_session(user_data, "lf.talk.greeting", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	greeting = lf_talk_manager_get_greeting(lf_session_get_talk(session));
	lf_script_return_string(return_value, greeting);
	return TRUE;
}

static gboolean
host_talk_question(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	g_autoptr(GPtrArray) topics = NULL;
	g_autofree gchar *question = NULL;
	gint category;
	gint index;
	gint tone;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.talk.question", n_args, 2, 3, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_optional_nick("lf.talk.question", LF_TYPE_TALK_QUESTION, args, n_args, 0, LF_TALK_QUESTION_NEWS, &category, error) ||
	    !lf_script_m6_require_int("lf.talk.question", args, 1, &index, error) ||
	    !lf_script_optional_nick("lf.talk.question", LF_TYPE_TALK_TONE, args, n_args, 2, LF_TALK_TONE_NORMAL, &tone, error))
		return FALSE;
	topics = lf_talk_manager_get_topics(lf_session_get_talk(session), (LfTalkQuestion)category);
	if (index < 0 || (guint)index >= topics->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.talk.question: no topic %d", index);
		return FALSE;
	}
	question = lf_talk_manager_get_question(lf_session_get_talk(session),
	                                        (const LfTalkTopic *)g_ptr_array_index(topics, (guint)index), (LfTalkTone)tone);
	lf_script_return_string(return_value, question);
	return TRUE;
}

static gboolean
host_talk_reaction(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfNpc *npc;
	guint64 load_id;

	(void)scripting;
	session = lf_script_m6_session(user_data, "lf.talk.reaction", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_require_load_id("lf.talk.reaction", args, 0, &load_id, error))
		return FALSE;
	npc = lf_npc_manager_find(lf_session_get_npcs(session), load_id);
	if (npc == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.talk.reaction: no such person");
		return FALSE;
	}
	lf_script_return_int(return_value,
	                     lf_talk_manager_get_reaction(lf_session_get_talk(session), npc, LF_TALK_TONE_NORMAL));
	return TRUE;
}

static gboolean
host_talk_rumors(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	session = lf_script_m6_session(user_data, "lf.talk.rumors", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	lf_script_return_int(return_value,
	                     lf_rumor_mill_get_count(lf_talk_manager_get_rumor_mill(lf_session_get_talk(session))));
	return TRUE;
}

const LfHostFunction lf_script_api_talk_functions[] = {
	{ "lf_talk_start", host_talk_start },
	{ "lf_talk_topics", host_talk_topics },
	{ "lf_talk_ask", host_talk_ask },
	{ "lf_talk_stop", host_talk_stop },
	{ "lf_talk_expand", host_talk_expand },
	{ "lf_talk_greeting", host_talk_greeting },
	{ "lf_talk_question", host_talk_question },
	{ "lf_talk_reaction", host_talk_reaction },
	{ "lf_talk_rumors", host_talk_rumors },
	{ NULL, NULL }
};

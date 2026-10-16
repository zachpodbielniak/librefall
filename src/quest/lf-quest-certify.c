/*
 * lf-quest-certify.c - the certification harness: drive and watch quests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0).  Real here: #LfQuestRecorder.  The lf_quest_certify_*
 * functions are stubs marked "M7 contract stub: U7.2 implements it".
 */

#include "librefall.h"

#include <string.h>

/* the hook owner of the recorder's handlers */
#define RECORDER_OWNER "quest-recorder"

/* the recorder's hooks, in connection order */
static const LfHookPoint recorder_points[] = {
	LF_HOOK_QUEST_STARTED,
	LF_HOOK_QUEST_ENDED,
	LF_HOOK_QUEST_TASK_SET,
	LF_HOOK_QUEST_MESSAGE,
	LF_HOOK_QUEST_VIDEO,
	LF_HOOK_GAME_COMPLETED
};

struct _LfQuestRecorder {
	GObject     parent_instance;

	LfHookBus  *hooks;     /* owned */
	guint       handlers[G_N_ELEMENTS(recorder_points)];
	GPtrArray  *lines;     /* gchar * */
};

G_DEFINE_FINAL_TYPE(LfQuestRecorder, lf_quest_recorder, G_TYPE_OBJECT)

static void
lf_quest_recorder_dispose(GObject *object)
{
	LfQuestRecorder *self;
	guint i;

	self = LF_QUEST_RECORDER(object);
	for (i = 0; i < G_N_ELEMENTS(self->handlers); i++) {
		if (self->hooks != NULL && self->handlers[i] != 0)
			lf_hook_bus_disconnect(self->hooks, self->handlers[i]);
		self->handlers[i] = 0;
	}
	g_clear_object(&self->hooks);

	G_OBJECT_CLASS(lf_quest_recorder_parent_class)->dispose(object);
}

static void
lf_quest_recorder_finalize(GObject *object)
{
	LfQuestRecorder *self;

	self = LF_QUEST_RECORDER(object);
	g_clear_pointer(&self->lines, g_ptr_array_unref);

	G_OBJECT_CLASS(lf_quest_recorder_parent_class)->finalize(object);
}

static void
lf_quest_recorder_class_init(LfQuestRecorderClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_quest_recorder_dispose;
	object_class->finalize = lf_quest_recorder_finalize;
}

static void
lf_quest_recorder_init(LfQuestRecorder *self)
{
	self->lines = g_ptr_array_new_with_free_func(g_free);
}

/* a string field or "" */
static const gchar *
field(
	LfHookEvent *event,
	const gchar *key
){
	const gchar *value;

	value = lf_hook_event_get_string(event, key);
	return value != NULL ? value : "";
}

/*
 * on_event:
 * One line per event; never consumes (FALSE), so a consumable
 * quest-video reaches the handlers after it.
 */
static gboolean
on_event(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestRecorder *self;
	gchar *line;

	self = LF_QUEST_RECORDER(user_data);
	line = NULL;
	switch (lf_hook_event_get_point(event)) {
	case LF_HOOK_QUEST_STARTED:
		line = g_strdup_printf("started:%s:%" G_GINT64_FORMAT, field(event, "quest"),
		                       lf_hook_event_get_int(event, "uid", 0));
		break;
	case LF_HOOK_QUEST_ENDED:
		line = g_strdup_printf("ended:%s:%d", field(event, "quest"),
		                       lf_hook_event_get_boolean(event, "success", FALSE) ? 1 : 0);
		break;
	case LF_HOOK_QUEST_TASK_SET:
		line = g_strdup_printf("task:%s:%s:%d", field(event, "quest"), field(event, "task"),
		                       lf_hook_event_get_boolean(event, "set", FALSE) ? 1 : 0);
		break;
	case LF_HOOK_QUEST_MESSAGE:
		line = g_strdup_printf("message:%s:%" G_GINT64_FORMAT, field(event, "quest"),
		                       lf_hook_event_get_int(event, "message", -1));
		break;
	case LF_HOOK_QUEST_VIDEO:
		line = g_strdup_printf("video:%s:%s", field(event, "quest"), field(event, "video"));
		break;
	case LF_HOOK_GAME_COMPLETED:
		line = g_strdup_printf("completed:%s", field(event, "ending"));
		break;
	default:
		break;
	}
	if (line != NULL)
		g_ptr_array_add(self->lines, line);
	return FALSE;
}

LfQuestRecorder *
lf_quest_recorder_new(LfHookBus *hooks)
{
	LfQuestRecorder *self;
	guint i;

	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfQuestRecorder *)g_object_new(LF_TYPE_QUEST_RECORDER, NULL);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	/* early (low priority value): a consuming quest-video handler later
	 * in the order must not hide the request from the log */
	for (i = 0; i < G_N_ELEMENTS(recorder_points); i++)
		self->handlers[i] = lf_hook_bus_connect_full(hooks, recorder_points[i], RECORDER_OWNER,
		                                             on_event, self, NULL, -1000);
	return self;
}

/* TRUE when a line starts with @prefix (quest NULL: any quest) */
static gboolean
has_line(
	LfQuestRecorder *self,
	const gchar     *kind,
	const gchar     *quest,
	const gchar     *rest
){
	guint i;

	for (i = 0; i < self->lines->len; i++) {
		const gchar *line;
		gchar **parts;
		gboolean match;

		line = (const gchar *)g_ptr_array_index(self->lines, i);
		parts = g_strsplit(line, ":", 3);
		match = g_strv_length(parts) == 3 && g_strcmp0(parts[0], kind) == 0 &&
		        (quest == NULL || g_ascii_strcasecmp(parts[1], quest) == 0) &&
		        (rest == NULL || g_str_has_prefix(parts[2], rest));
		g_strfreev(parts);
		if (match)
			return TRUE;
	}
	return FALSE;
}

gboolean
lf_quest_recorder_has_message(
	LfQuestRecorder *self,
	const gchar     *quest,
	gint             message
){
	g_autofree gchar *id = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_RECORDER(self), FALSE);

	/* exact id match: "message:Q:101" must not answer 10 */
	id = g_strdup_printf("%d", message);
	for (i = 0; i < self->lines->len; i++) {
		const gchar *line;
		gchar **parts;
		gboolean match;

		line = (const gchar *)g_ptr_array_index(self->lines, i);
		parts = g_strsplit(line, ":", 3);
		match = g_strv_length(parts) == 3 && g_strcmp0(parts[0], "message") == 0 &&
		        (quest == NULL || g_ascii_strcasecmp(parts[1], quest) == 0) &&
		        g_strcmp0(parts[2], id) == 0;
		g_strfreev(parts);
		if (match)
			return TRUE;
	}
	return FALSE;
}

gboolean
lf_quest_recorder_has_task(
	LfQuestRecorder *self,
	const gchar     *quest,
	const gchar     *task
){
	g_autofree gchar *rest = NULL;

	g_return_val_if_fail(LF_IS_QUEST_RECORDER(self), FALSE);
	g_return_val_if_fail(task != NULL, FALSE);

	rest = g_strdup_printf("%s:1", task);
	return has_line(self, "task", quest, rest);
}

gboolean
lf_quest_recorder_has_ended(
	LfQuestRecorder *self,
	const gchar     *quest,
	gboolean        *success
){
	g_return_val_if_fail(LF_IS_QUEST_RECORDER(self), FALSE);
	g_return_val_if_fail(quest != NULL, FALSE);

	if (has_line(self, "ended", quest, "1")) {
		if (success != NULL)
			*success = TRUE;
		return TRUE;
	}
	if (has_line(self, "ended", quest, "0")) {
		if (success != NULL)
			*success = FALSE;
		return TRUE;
	}
	return FALSE;
}

gchar *
lf_quest_recorder_get_log(LfQuestRecorder *self)
{
	GString *log;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_RECORDER(self), NULL);

	log = g_string_new(NULL);
	for (i = 0; i < self->lines->len; i++) {
		if (i > 0)
			g_string_append_c(log, '\n');
		g_string_append(log, (const gchar *)g_ptr_array_index(self->lines, i));
	}
	return g_string_free(log, FALSE);
}

guint
lf_quest_recorder_get_line_count(LfQuestRecorder *self)
{
	g_return_val_if_fail(LF_IS_QUEST_RECORDER(self), 0);

	return self->lines->len;
}

void
lf_quest_recorder_clear(LfQuestRecorder *self)
{
	g_return_if_fail(LF_IS_QUEST_RECORDER(self));

	g_ptr_array_set_size(self->lines, 0);
}

/* --- acting for the player --- */

/* the shared argument checks and the stub's error */
static gboolean
certify_stub(
	LfSession    *session,
	const gchar  *what,
	const gchar  *symbol,
	GError      **error
){
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(symbol != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "certify: %s %s: not implemented (M7 U7.2)", what, symbol);
	return FALSE;
}

/*
 * lf_quest_certify_goto:
 * M7 contract stub: U7.2 implements it.
 */
gboolean
lf_quest_certify_goto(
	LfSession    *session,
	guint64       uid,
	const gchar  *symbol,
	GError      **error
){
	(void)uid;
	return certify_stub(session, "goto", symbol, error);
}

/*
 * lf_quest_certify_meet:
 * M7 contract stub: U7.2 implements it.
 */
gboolean
lf_quest_certify_meet(
	LfSession    *session,
	guint64       uid,
	const gchar  *symbol,
	GError      **error
){
	(void)uid;
	return certify_stub(session, "meet", symbol, error);
}

/*
 * lf_quest_certify_defeat:
 * M7 contract stub: U7.2 implements it.
 */
gboolean
lf_quest_certify_defeat(
	LfSession    *session,
	guint64       uid,
	const gchar  *symbol,
	GError      **error
){
	(void)uid;
	return certify_stub(session, "defeat", symbol, error);
}

/*
 * lf_quest_certify_take:
 * M7 contract stub: U7.2 implements it.
 */
gboolean
lf_quest_certify_take(
	LfSession    *session,
	guint64       uid,
	const gchar  *symbol,
	GError      **error
){
	(void)uid;
	return certify_stub(session, "take", symbol, error);
}

/*
 * lf_quest_certify_describe:
 * M7 contract stub: U7.2 implements it.
 */
gchar *
lf_quest_certify_describe(
	LfSession *session,
	guint64    uid
){
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	(void)uid;
	return NULL;
}

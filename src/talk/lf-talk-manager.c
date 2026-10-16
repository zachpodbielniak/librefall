/*
 * lf-talk-manager.c - conversations with the people of Daggerfall
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton.  Real: the topic record, the object, the
 * rumour mill it owns.  Stubs ("M6 contract stub: U6.4 implements it"):
 * conversations, topics, answers, reactions.  U6.4 ports Daggerfall
 * Unity's TalkManager here (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).
 */

#include "librefall.h"

struct _LfTalkManager {
	GObject      parent_instance;

	LfSession   *session;   /* weak */
	LfRumorMill *rumors;    /* owned */
};

G_DEFINE_FINAL_TYPE(LfTalkManager, lf_talk_manager, G_TYPE_OBJECT)

G_DEFINE_BOXED_TYPE(LfTalkTopic, lf_talk_topic, lf_talk_topic_copy, lf_talk_topic_free)

LfTalkTopic *
lf_talk_topic_new(
	LfTalkQuestion  question,
	const gchar    *caption
){
	LfTalkTopic *topic;

	topic = g_new0(LfTalkTopic, 1);
	topic->question = question;
	topic->caption = g_strdup(caption);
	topic->faction_id = -1;
	topic->building_key = LF_BUILDING_KEY_NONE;
	return topic;
}

LfTalkTopic *
lf_talk_topic_copy(const LfTalkTopic *topic)
{
	LfTalkTopic *copy;

	g_return_val_if_fail(topic != NULL, NULL);

	copy = g_new(LfTalkTopic, 1);
	*copy = *topic;
	copy->caption = g_strdup(topic->caption);
	copy->key = g_strdup(topic->key);
	return copy;
}

void
lf_talk_topic_free(LfTalkTopic *topic)
{
	if (topic == NULL)
		return;
	g_free(topic->caption);
	g_free(topic->key);
	g_free(topic);
}

static void
lf_talk_manager_dispose(GObject *object)
{
	LfTalkManager *self;

	self = LF_TALK_MANAGER(object);
	g_clear_weak_pointer(&self->session);
	g_clear_object(&self->rumors);
	G_OBJECT_CLASS(lf_talk_manager_parent_class)->dispose(object);
}

static void
lf_talk_manager_class_init(LfTalkManagerClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_talk_manager_dispose;
}

static void
lf_talk_manager_init(LfTalkManager *self)
{
	self->rumors = lf_rumor_mill_new();
}

LfTalkManager *
lf_talk_manager_new(LfSession *session)
{
	LfTalkManager *self;

	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), NULL);

	self = (LfTalkManager *)g_object_new(LF_TYPE_TALK_MANAGER, NULL);
	g_set_weak_pointer(&self->session, session);
	return self;
}

LfRumorMill *
lf_talk_manager_get_rumor_mill(LfTalkManager *self)
{
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);

	return self->rumors;
}

/* M6 contract stub: U6.4 implements it */
GPtrArray *
lf_talk_manager_get_topics(
	LfTalkManager  *self,
	LfTalkQuestion  category
){
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);

	(void)category;
	return g_ptr_array_new_with_free_func((GDestroyNotify)lf_talk_topic_free);
}

/* M6 contract stub: U6.4 implements it */
gboolean
lf_talk_manager_begin(
	LfTalkManager  *self,
	LfNpc          *npc,
	GError        **error
){
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)npc;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_talk_manager_begin: not implemented yet (U6.4)");
	return FALSE;
}

/* M6 contract stub: U6.4 implements it */
void
lf_talk_manager_end(LfTalkManager *self)
{
	g_return_if_fail(LF_IS_TALK_MANAGER(self));
}

/* M6 contract stub: U6.4 implements it */
LfNpc *
lf_talk_manager_get_npc(LfTalkManager *self)
{
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);

	return NULL;
}

/* M6 contract stub: U6.4 implements it */
gchar *
lf_talk_manager_get_greeting(LfTalkManager *self)
{
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);

	return NULL;
}

/* M6 contract stub: U6.4 implements it */
gchar *
lf_talk_manager_ask(
	LfTalkManager      *self,
	const LfTalkTopic  *topic,
	LfTalkTone          tone,
	GError            **error
){
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	(void)topic;
	(void)tone;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_talk_manager_ask: not implemented yet (U6.4)");
	return NULL;
}

/* M6 contract stub: U6.4 implements it */
gint
lf_talk_manager_get_reaction(
	LfTalkManager *self,
	LfNpc         *npc,
	LfTalkTone     tone
){
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), 0);

	(void)npc;
	(void)tone;
	return 0;
}

/* M6 contract stub: U6.4 implements it */
void
lf_talk_manager_add_quest_topic(
	LfTalkManager      *self,
	guint64             uid,
	LfTalkQuestion      question,
	const gchar        *key,
	const gchar        *caption,
	const gchar *const *answers
){
	g_return_if_fail(LF_IS_TALK_MANAGER(self));

	(void)uid;
	(void)question;
	(void)key;
	(void)caption;
	(void)answers;
}

/* M6 contract stub: U6.4 implements it */
guint
lf_talk_manager_remove_quest_topics(
	LfTalkManager *self,
	guint64        uid
){
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), 0);

	(void)uid;
	return 0;
}

/* M6 contract stub: U6.4 implements it */
void
lf_talk_manager_reset(LfTalkManager *self)
{
	g_return_if_fail(LF_IS_TALK_MANAGER(self));
}

/* M6 contract stub: U6.4 implements it (an empty, valid state) */
GVariant *
lf_talk_manager_save_state(LfTalkManager *self)
{
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_TALK_MANAGER_STATE_VERSION));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* M6 contract stub: U6.4 implements it (accepts any vardict) */
gboolean
lf_talk_manager_restore_state(
	LfTalkManager  *self,
	GVariant       *state,
	GError        **error
){
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf_talk_manager_restore_state: state is not a{sv}");
		return FALSE;
	}
	return TRUE;
}

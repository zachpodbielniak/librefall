/*
 * lf-quest-lists.c - which quests guilds and questors offer
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the boxed entry and the object are real,
 * the rules are stubs ("M6 contract stub: U6.7 implements it").  U6.7
 * ports Daggerfall Unity's QuestListsManager rules here (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

struct _LfQuestLists {
	GObject         parent_instance;

	LfQuestLibrary *library;   /* owned */
};

G_DEFINE_FINAL_TYPE(LfQuestLists, lf_quest_lists, G_TYPE_OBJECT)

G_DEFINE_BOXED_TYPE(LfQuestListEntry, lf_quest_list_entry, lf_quest_list_entry_copy,
                    lf_quest_list_entry_free)

LfQuestListEntry *
lf_quest_list_entry_copy(const LfQuestListEntry *entry)
{
	LfQuestListEntry *copy;

	g_return_val_if_fail(entry != NULL, NULL);

	copy = g_new(LfQuestListEntry, 1);
	*copy = *entry;
	copy->name = g_strdup(entry->name);
	return copy;
}

void
lf_quest_list_entry_free(LfQuestListEntry *entry)
{
	if (entry == NULL)
		return;
	g_free(entry->name);
	g_free(entry);
}

static void
lf_quest_lists_dispose(GObject *object)
{
	g_clear_object(&LF_QUEST_LISTS(object)->library);
	G_OBJECT_CLASS(lf_quest_lists_parent_class)->dispose(object);
}

static void
lf_quest_lists_class_init(LfQuestListsClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_quest_lists_dispose;
}

static void
lf_quest_lists_init(LfQuestLists *self)
{
	(void)self;
}

LfQuestLists *
lf_quest_lists_new(LfQuestLibrary *library)
{
	LfQuestLists *self;

	g_return_val_if_fail(LF_IS_QUEST_LIBRARY(library), NULL);

	self = (LfQuestLists *)g_object_new(LF_TYPE_QUEST_LISTS, NULL);
	self->library = (LfQuestLibrary *)g_object_ref(library);
	return self;
}

/* M6 contract stub: U6.7 implements it */
GPtrArray *
lf_quest_lists_get_guild_quests(
	LfQuestLists *self,
	LfGuildGroup  guild_group,
	gboolean      member,
	gint          reputation
){
	g_return_val_if_fail(LF_IS_QUEST_LISTS(self), NULL);

	(void)guild_group;
	(void)member;
	(void)reputation;
	return g_ptr_array_new();
}

/* M6 contract stub: U6.7 implements it */
gboolean
lf_quest_list_entry_parse_name(
	const gchar      *name,
	LfQuestListEntry *out
){
	(void)name;
	(void)out;
	return FALSE;
}

/* M6 contract stub: U6.7 implements it */
guint
lf_quest_lists_get_count(LfQuestLists *self)
{
	g_return_val_if_fail(LF_IS_QUEST_LISTS(self), 0);

	return 0;
}

/* M6 contract stub: U6.7 implements it */
const gchar *
lf_quest_lists_pick_guild_quest(
	LfQuestLists *self,
	LfRandom     *random,
	LfGuildGroup  guild_group,
	gboolean      member,
	gint          reputation
){
	g_return_val_if_fail(LF_IS_QUEST_LISTS(self), NULL);

	(void)random;
	(void)guild_group;
	(void)member;
	(void)reputation;
	return NULL;
}

/* M6 contract stub: U6.7 implements it */
const gchar *
lf_quest_lists_pick_social_quest(
	LfQuestLists *self,
	LfRandom     *random,
	gint          social_group,
	gint          reputation
){
	g_return_val_if_fail(LF_IS_QUEST_LISTS(self), NULL);

	(void)random;
	(void)social_group;
	(void)reputation;
	return NULL;
}

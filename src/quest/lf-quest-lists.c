/*
 * lf-quest-lists.c - which quests guilds and questors offer
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports the offer rules of Daggerfall Unity's QuestListsManager
 * (GetGuildQuestPool, GetSocialQuest, SelectQuest and the one-time quest
 * record of QuestMachine_OnQuestStarted; MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop, original author Hazelnut).
 *
 * Daggerfall Unity reads the quest list from its QuestList-Classic
 * table.  That table is not copied here: every classic quest name
 * already encodes what the table spells out, so the lists are derived
 * from the names the user's data has (#LfQuestLibrary):
 *
 *   name[0]  who offers it: a guild group letter (B knightly orders,
 *            C temples, D .. J and 0 a temple of one divine, L the Dark
 *            Brotherhood, M the Fighters Guild, N the Mages Guild, O the
 *            Thieves Guild, P vampires, Q witches) or a social group
 *            letter (A commoners, K merchants, R nobility); digits and
 *            T .. Z are Daedra quests, not offered from lists;
 *   name[2]  B members, C non-members (joining quests), A prospects
 *            (invitations, not offered from lists);
 *   name[3]  minReq: a guild rank or the player's level (0 .. 9);
 *   name[4]  0, 1 (offered once per game) or X (adult content).
 *
 * See docs/quests/offers.org.
 */

#include "librefall.h"

#include <string.h>

/* Daggerfall Unity's Temple.Divines: the faction ids of the divines */
#define DIVINE_ARKAY    (21)
#define DIVINE_ZENITHAR (22)
#define DIVINE_MARA     (24)
#define DIVINE_AKATOSH  (26)
#define DIVINE_JULIANOS (27)
#define DIVINE_DIBELLA  (29)
#define DIVINE_STENDARR (33)
#define DIVINE_KYNARETH (35)

struct _LfQuestLists {
	GObject         parent_instance;

	LfQuestLibrary *library;    /* owned */
	GPtrArray      *entries;    /* LfQuestListEntry, sorted by name */
	GHashTable     *accepted;   /* upper-case name -> NULL: one-time quests taken */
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

/*
 * group_of_letter:
 * The guild group (or social group) and the divine a quest name's first
 * letter stands for.  Returns FALSE for letters no list offers (Daedra
 * quests, unknown letters).
 */
static gboolean
group_of_letter(
	gchar         letter,
	LfGuildGroup *guild_group,
	gint         *social_group,
	gint         *deity
){
	*guild_group = LF_GUILD_GROUP_NONE;
	*social_group = -1;
	*deity = -1;
	switch (letter) {
	case 'A': *social_group = (gint)LF_SOCIAL_GROUP_COMMONERS; return TRUE;
	case 'K': *social_group = (gint)LF_SOCIAL_GROUP_MERCHANTS; return TRUE;
	case 'R': *social_group = (gint)LF_SOCIAL_GROUP_NOBILITY; return TRUE;
	case 'B': *guild_group = LF_GUILD_GROUP_KNIGHTLY_ORDER; return TRUE;
	case 'C': *guild_group = LF_GUILD_GROUP_HOLY_ORDER; return TRUE;
	case 'D': *guild_group = LF_GUILD_GROUP_HOLY_ORDER; *deity = DIVINE_AKATOSH; return TRUE;
	case 'E': *guild_group = LF_GUILD_GROUP_HOLY_ORDER; *deity = DIVINE_ARKAY; return TRUE;
	case 'F': *guild_group = LF_GUILD_GROUP_HOLY_ORDER; *deity = DIVINE_DIBELLA; return TRUE;
	case 'G': *guild_group = LF_GUILD_GROUP_HOLY_ORDER; *deity = DIVINE_KYNARETH; return TRUE;
	case 'H': *guild_group = LF_GUILD_GROUP_HOLY_ORDER; *deity = DIVINE_MARA; return TRUE;
	case 'I': *guild_group = LF_GUILD_GROUP_HOLY_ORDER; *deity = DIVINE_STENDARR; return TRUE;
	case 'J': *guild_group = LF_GUILD_GROUP_HOLY_ORDER; *deity = DIVINE_ZENITHAR; return TRUE;
	case '0': *guild_group = LF_GUILD_GROUP_HOLY_ORDER; *deity = DIVINE_JULIANOS; return TRUE;
	case 'L': *guild_group = LF_GUILD_GROUP_DARK_BROTHERHOOD; return TRUE;
	case 'M': *guild_group = LF_GUILD_GROUP_FIGHTERS_GUILD; return TRUE;
	case 'N': *guild_group = LF_GUILD_GROUP_MAGES_GUILD; return TRUE;
	case 'O': *guild_group = LF_GUILD_GROUP_GENERAL_POPULACE; return TRUE;
	case 'P': *guild_group = LF_GUILD_GROUP_VAMPIRES; return TRUE;
	case 'Q': *guild_group = LF_GUILD_GROUP_WITCHES; return TRUE;
	default:  return FALSE;
	}
}

/*
 * lf_quest_list_entry_parse_name:
 * Eight characters, the second '0', the membership letter B or C, a
 * requirement digit and a flag of 0, 1 or X.  Social quests have no
 * membership of their own: Daggerfall Unity's per-gender rows are not
 * in the name, so they are offered to anyone.
 */
gboolean
lf_quest_list_entry_parse_name(
	const gchar      *name,
	LfQuestListEntry *out
){
	LfGuildGroup guild_group;
	gint social_group;
	gint deity;
	gchar upper[9];
	guint i;

	g_return_val_if_fail(out != NULL, FALSE);

	memset(out, 0, sizeof(*out));
	out->guild_group = LF_GUILD_GROUP_NONE;
	out->social_group = -1;
	out->deity = -1;
	if (name == NULL || strlen(name) != 8)
		return FALSE;
	for (i = 0; i < 8; i++)
		upper[i] = g_ascii_toupper(name[i]);
	upper[8] = '\0';
	if (upper[1] != '0' || !g_ascii_isdigit(upper[3]) ||
	    (upper[4] != '0' && upper[4] != '1' && upper[4] != 'X'))
		return FALSE;
	if (upper[2] != 'B' && upper[2] != 'C')
		return FALSE;
	if (!group_of_letter(upper[0], &guild_group, &social_group, &deity))
		return FALSE;
	/* social quests are all non-member rows in the classic naming */
	if (social_group >= 0 && upper[2] != 'C')
		return FALSE;

	out->name = g_strdup(upper);
	out->guild_group = guild_group;
	out->social_group = social_group;
	out->member = upper[2] == 'B';
	out->min_reputation = upper[3] - '0';
	out->one_time = upper[4] == '1';
	out->adult = upper[4] == 'X';
	out->deity = deity;
	return TRUE;
}

static void
lf_quest_lists_dispose(GObject *object)
{
	g_clear_object(&LF_QUEST_LISTS(object)->library);
	G_OBJECT_CLASS(lf_quest_lists_parent_class)->dispose(object);
}

static void
lf_quest_lists_finalize(GObject *object)
{
	LfQuestLists *self;

	self = LF_QUEST_LISTS(object);
	g_ptr_array_unref(self->entries);
	g_hash_table_unref(self->accepted);
	G_OBJECT_CLASS(lf_quest_lists_parent_class)->finalize(object);
}

static void
lf_quest_lists_class_init(LfQuestListsClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_quest_lists_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_quest_lists_finalize;
}

static void
lf_quest_lists_init(LfQuestLists *self)
{
	self->entries = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_list_entry_free);
	self->accepted = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

/* the library's names that parse, in the library's (sorted) order */
LfQuestLists *
lf_quest_lists_new(LfQuestLibrary *library)
{
	LfQuestLists *self;
	g_auto(GStrv) names = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_LIBRARY(library), NULL);

	self = (LfQuestLists *)g_object_new(LF_TYPE_QUEST_LISTS, NULL);
	self->library = (LfQuestLibrary *)g_object_ref(library);
	names = lf_quest_library_list(library);
	for (i = 0; names != NULL && names[i] != NULL; i++) {
		LfQuestListEntry entry;

		if (lf_quest_list_entry_parse_name(names[i], &entry))
			g_ptr_array_add(self->entries, lf_quest_list_entry_copy(&entry));
		g_free(entry.name);
	}
	return self;
}

guint
lf_quest_lists_get_count(LfQuestLists *self)
{
	g_return_val_if_fail(LF_IS_QUEST_LISTS(self), 0);

	return self->entries->len;
}

const LfQuestListEntry *
lf_quest_lists_get_entry(
	LfQuestLists *self,
	const gchar  *name
){
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_LISTS(self), NULL);

	if (name == NULL)
		return NULL;
	for (i = 0; i < self->entries->len; i++) {
		const LfQuestListEntry *entry;

		entry = (const LfQuestListEntry *)g_ptr_array_index(self->entries, i);
		if (g_ascii_strcasecmp(entry->name, name) == 0)
			return entry;
	}
	return NULL;
}

/* a one-time quest the player took already */
static gboolean
taken(
	LfQuestLists           *self,
	const LfQuestListEntry *entry
){
	return entry->one_time && g_hash_table_contains(self->accepted, entry->name);
}

/*
 * deity_matches:
 * A divine's quest is offered by that divine's temple only (the caller
 * resolves a templar order to its divine, Temple.GetDivine).
 */
static gboolean
deity_matches(
	const LfQuestListEntry *entry,
	gint                    divine
){
	return entry->deity < 0 || entry->deity == divine;
}

/*
 * pool:
 * GetGuildQuestPool.  Quests of one divine need that divine (@divine,
 * -1 offers none of them; DFU's tplMemb lets temple members see both
 * the generic and their divine's member quests); non-members only get
 * quests without a requirement; members' requirements below 10 are
 * ranks, from 10 on reputations.
 */
static GPtrArray *
pool(
	LfQuestLists *self,
	LfGuildGroup  guild_group,
	gboolean      member,
	gint          rank,
	gint          reputation,
	gint          divine
){
	GPtrArray *found;
	guint i;

	found = g_ptr_array_new();
	for (i = 0; i < self->entries->len; i++) {
		const LfQuestListEntry *entry;
		gboolean requirement;

		entry = (const LfQuestListEntry *)g_ptr_array_index(self->entries, i);
		if (entry->guild_group != guild_group || entry->social_group >= 0)
			continue;
		if (entry->member != member)
			continue;
		if (!deity_matches(entry, divine))
			continue;
		if (!member)
			requirement = entry->min_reputation == 0;
		else if (entry->min_reputation < 10)
			requirement = entry->min_reputation <= rank;
		else
			requirement = entry->min_reputation <= reputation;
		if (!requirement || taken(self, entry))
			continue;
		g_ptr_array_add(found, (gpointer)entry);
	}
	return found;
}

GPtrArray *
lf_quest_lists_get_guild_quests(
	LfQuestLists *self,
	LfGuildGroup  guild_group,
	gboolean      member,
	gint          reputation
){
	g_return_val_if_fail(LF_IS_QUEST_LISTS(self), NULL);

	return pool(self, guild_group, member, member ? MAX(reputation, 0) / 10 : 0, reputation, -1);
}

GPtrArray *
lf_quest_lists_get_guild_quests_ranked(
	LfQuestLists *self,
	LfGuildGroup  guild_group,
	gboolean      member,
	gint          rank,
	gint          reputation,
	gint          divine
){
	g_return_val_if_fail(LF_IS_QUEST_LISTS(self), NULL);

	return pool(self, guild_group, member, rank, reputation, divine > 0 ? divine : -1);
}

/* SelectQuest: one entry at random */
static const gchar *
select_quest(
	GPtrArray *found,
	LfRandom  *random
){
	const LfQuestListEntry *entry;

	if (found == NULL || found->len == 0)
		return NULL;
	entry = (const LfQuestListEntry *)g_ptr_array_index(found,
		random != NULL ? (guint)lf_random_range(random, 0, (gint)found->len) : 0);
	return entry->name;
}

const gchar *
lf_quest_lists_pick_guild_quest(
	LfQuestLists *self,
	LfRandom     *random,
	LfGuildGroup  guild_group,
	gboolean      member,
	gint          reputation
){
	g_autoptr(GPtrArray) found = NULL;

	g_return_val_if_fail(LF_IS_QUEST_LISTS(self), NULL);

	found = lf_quest_lists_get_guild_quests(self, guild_group, member, reputation);
	return select_quest(found, random);
}

const gchar *
lf_quest_lists_pick_guild_quest_ranked(
	LfQuestLists *self,
	LfRandom     *random,
	LfGuildGroup  guild_group,
	gboolean      member,
	gint          rank,
	gint          reputation,
	gint          divine
){
	g_autoptr(GPtrArray) found = NULL;

	g_return_val_if_fail(LF_IS_QUEST_LISTS(self), NULL);

	found = lf_quest_lists_get_guild_quests_ranked(self, guild_group, member, rank, reputation,
	                                               divine);
	return select_quest(found, random);
}

const gchar *
lf_quest_lists_pick_social_quest_leveled(
	LfQuestLists *self,
	LfRandom     *random,
	gint          social_group,
	gint          reputation,
	gint          level
){
	g_autoptr(GPtrArray) found = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_LISTS(self), NULL);

	if (social_group < 0)
		return NULL;
	found = g_ptr_array_new();
	for (i = 0; i < self->entries->len; i++) {
		const LfQuestListEntry *entry;

		entry = (const LfQuestListEntry *)g_ptr_array_index(self->entries, i);
		if (entry->social_group != social_group)
			continue;
		if (!((entry->min_reputation < 10 && entry->min_reputation <= level) ||
		      reputation >= entry->min_reputation))
			continue;
		if (taken(self, entry))
			continue;
		g_ptr_array_add(found, (gpointer)entry);
	}
	return select_quest(found, random);
}

const gchar *
lf_quest_lists_pick_social_quest(
	LfQuestLists *self,
	LfRandom     *random,
	gint          social_group,
	gint          reputation
){
	g_return_val_if_fail(LF_IS_QUEST_LISTS(self), NULL);

	return lf_quest_lists_pick_social_quest_leveled(self, random, social_group, reputation, 1);
}

void
lf_quest_lists_mark_accepted(
	LfQuestLists *self,
	const gchar  *name
){
	const LfQuestListEntry *entry;

	g_return_if_fail(LF_IS_QUEST_LISTS(self));

	entry = lf_quest_lists_get_entry(self, name);
	if (entry != NULL && entry->one_time)
		g_hash_table_add(self->accepted, g_strdup(entry->name));
}

gchar **
lf_quest_lists_get_accepted(LfQuestLists *self)
{
	GPtrArray *names;
	GHashTableIter iter;
	gpointer key;

	g_return_val_if_fail(LF_IS_QUEST_LISTS(self), NULL);

	names = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->accepted);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(names, g_strdup((const gchar *)key));
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free(names, FALSE);
}

void
lf_quest_lists_set_accepted(
	LfQuestLists        *self,
	const gchar * const *names
){
	guint i;

	g_return_if_fail(LF_IS_QUEST_LISTS(self));

	g_hash_table_remove_all(self->accepted);
	for (i = 0; names != NULL && names[i] != NULL; i++)
		g_hash_table_add(self->accepted, g_ascii_strup(names[i], -1));
}

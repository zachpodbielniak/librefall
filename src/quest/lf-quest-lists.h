/*
 * lf-quest-lists.h - which quests guilds and questors offer
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.7 (m6-quests), porting the rules
 * of Daggerfall Unity's QuestListsManager (guild quests by guild group,
 * membership and reputation; social-group questors; the minimum
 * reputation and the membership flag of each quest; GetGuildQuest,
 * GetSocialQuest; MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop) as code.  The quest list is built from the quest names the
 * user's data has (#LfQuestLibrary): classic quest names encode the
 * guild letter, the membership and the reputation needed, which is what
 * Daggerfall Unity's QuestList-Classic table spells out.  See
 * docs/quests/offers.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QUEST_LISTS_H
#define LF_QUEST_LISTS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "rules/lf-random.h"
#include "quest/lf-quest-library.h"

G_BEGIN_DECLS

#define LF_TYPE_QUEST_LIST_ENTRY (lf_quest_list_entry_get_type())

/**
 * LfQuestListEntry:
 * @name: the quest's name ("M0B00Y16")
 * @guild_group: the guild group offering it, %LF_GUILD_GROUP_NONE for a
 *   social questor's
 * @social_group: the social group of a questor's quest (an
 *   #LfSocialGroup value), -1 for guild quests
 * @member: %TRUE for members only, %FALSE for joining quests
 * @min_reputation: the reputation with the offering faction it needs
 * @one_time: offered once per game (main quest, special quests)
 * @deity: temple quests of one divine only: the deity's faction id
 *   (Daggerfall Unity's Temple.Divines: 21 Arkay .. 35 Kynareth), -1
 *   for any hall of the guild group (U6.7)
 * @adult: the quest shows nudity (Daggerfall Unity's flag X; offered
 *   all the same, the flag is informational) (U6.7)
 *
 * One offerable quest.  @min_reputation is the classic "minReq": below
 * 10 a guild rank (guild quests) or the player's level (social quests),
 * from 10 on a reputation.  A boxed type.
 */
typedef struct {
	gchar        *name;
	LfGuildGroup  guild_group;
	gint          social_group;
	gboolean      member;
	gint          min_reputation;
	gboolean      one_time;
	gint          deity;
	gboolean      adult;
} LfQuestListEntry;

GType
lf_quest_list_entry_get_type(void) G_GNUC_CONST;

/**
 * lf_quest_list_entry_copy:
 * @entry: an entry
 *
 * Returns: (transfer full): a copy
 */
LfQuestListEntry *
lf_quest_list_entry_copy(const LfQuestListEntry *entry);

/**
 * lf_quest_list_entry_free:
 * @entry: (nullable): an entry
 */
void
lf_quest_list_entry_free(LfQuestListEntry *entry);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQuestListEntry, lf_quest_list_entry_free)

/**
 * lf_quest_list_entry_parse_name:
 * @name: a classic quest name
 * @out: (out caller-allocates): the entry the name encodes (free its
 *   name with g_free())
 *
 * Decodes a classic quest name's guild letter, membership and
 * reputation fields.
 *
 * Returns: %TRUE when @name is an offerable quest name
 */
gboolean
lf_quest_list_entry_parse_name(
	const gchar      *name,
	LfQuestListEntry *out
);

#define LF_TYPE_QUEST_LISTS (lf_quest_lists_get_type())

G_DECLARE_FINAL_TYPE(LfQuestLists, lf_quest_lists, LF, QUEST_LISTS, GObject)

/**
 * LfQuestLists:
 *
 * Every offerable quest of the user's data, indexed by guild group and
 * social group.  The session owns one (lf_session_get_quest_lists())
 * built from its #LfQuestLibrary.
 */

/**
 * lf_quest_lists_new:
 * @library: the quest library (its names)
 *
 * Returns: (transfer full): the lists
 */
LfQuestLists *
lf_quest_lists_new(LfQuestLibrary *library);

/**
 * lf_quest_lists_get_count:
 * @self: an #LfQuestLists
 *
 * Returns: the number of offerable quests
 */
guint
lf_quest_lists_get_count(LfQuestLists *self);

/**
 * lf_quest_lists_get_guild_quests:
 * @self: an #LfQuestLists
 * @guild_group: the guild group of the hall
 * @member: whether the player is a member
 * @reputation: the player's reputation with the guild's faction
 *
 * The quests a guild offers the player now (the guild quest list box of
 * `enhancements.guild-quest-list-box` shows them all).  The rank a
 * requirement below 10 compares with is taken as @reputation / 10 (the
 * guilds' rank thresholds are ten points apart); temple quests of one
 * divine are left out.  lf_quest_lists_get_guild_quests_ranked() takes
 * the real rank and the hall's faction.
 *
 * Returns: (transfer container) (element-type LfQuestListEntry): the
 *   entries (borrowed)
 */
GPtrArray *
lf_quest_lists_get_guild_quests(
	LfQuestLists *self,
	LfGuildGroup  guild_group,
	gboolean      member,
	gint          reputation
);

/**
 * lf_quest_lists_pick_guild_quest:
 * @self: an #LfQuestLists
 * @random: the random source
 * @guild_group: the guild group
 * @member: whether the player is a member
 * @reputation: the reputation with the guild's faction
 *
 * GetGuildQuest: one quest at random among those offered
 * (lf_quest_lists_get_guild_quests()).
 *
 * Returns: (transfer none) (nullable): the quest's name, %NULL when the
 *   guild has nothing for the player
 */
const gchar *
lf_quest_lists_pick_guild_quest(
	LfQuestLists *self,
	LfRandom     *random,
	LfGuildGroup  guild_group,
	gboolean      member,
	gint          reputation
);

/**
 * lf_quest_lists_pick_social_quest:
 * @self: an #LfQuestLists
 * @random: the random source
 * @social_group: the questor's social group
 * @reputation: the player's reputation with the social group
 *
 * GetSocialQuest: a questor's quest (nobles, merchants, commoners);
 * requirements below 10 compare with level 1 here (see
 * lf_quest_lists_pick_social_quest_leveled()).
 *
 * Returns: (transfer none) (nullable): the quest's name
 */
const gchar *
lf_quest_lists_pick_social_quest(
	LfQuestLists *self,
	LfRandom     *random,
	gint          social_group,
	gint          reputation
);

/* --- U6.7 (m6-quests) additions --- */

/**
 * lf_quest_lists_get_entry:
 * @self: an #LfQuestLists
 * @name: a quest name (any case)
 *
 * Returns: (transfer none) (nullable): the quest's entry, %NULL when
 *   the lists do not offer it
 */
const LfQuestListEntry *
lf_quest_lists_get_entry(
	LfQuestLists *self,
	const gchar  *name
);

/**
 * lf_quest_lists_get_guild_quests_ranked:
 * @self: an #LfQuestLists
 * @guild_group: the guild group of the hall
 * @member: whether the player is a member
 * @rank: the player's rank in the guild (0 .. 9; 0 for non-members)
 * @reputation: the player's reputation with the guild's faction
 * @divine: temples: the faction id of the hall's divine (Daggerfall
 *   Unity's Temple.GetDivine: the hall's faction, or the parent of a
 *   templar order); 0 or -1 elsewhere
 *
 * Daggerfall Unity's QuestListsManager.GetGuildQuestPool: entries of
 * @guild_group whose membership matches (the quests of one divine only
 * in that divine's temple), whose requirement is met (non-members:
 * none; below 10 the rank, else the reputation) and that are not
 * one-time quests already accepted.
 *
 * Returns: (transfer container) (element-type LfQuestListEntry): the
 *   entries (borrowed)
 */
GPtrArray *
lf_quest_lists_get_guild_quests_ranked(
	LfQuestLists *self,
	LfGuildGroup  guild_group,
	gboolean      member,
	gint          rank,
	gint          reputation,
	gint          divine
);

/**
 * lf_quest_lists_pick_guild_quest_ranked:
 * @self: an #LfQuestLists
 * @random: the random source
 * @guild_group: the guild group of the hall
 * @member: whether the player is a member
 * @rank: the player's rank in the guild
 * @reputation: the reputation with the guild's faction
 * @divine: temples: the hall's divine, 0 or -1 elsewhere
 *
 * Returns: (transfer none) (nullable): a quest of
 *   lf_quest_lists_get_guild_quests_ranked() at random, %NULL for none
 */
const gchar *
lf_quest_lists_pick_guild_quest_ranked(
	LfQuestLists *self,
	LfRandom     *random,
	LfGuildGroup  guild_group,
	gboolean      member,
	gint          rank,
	gint          reputation,
	gint          divine
);

/**
 * lf_quest_lists_pick_social_quest_leveled:
 * @self: an #LfQuestLists
 * @random: the random source
 * @social_group: the questor's social group
 * @reputation: the player's reputation with the social group
 * @level: the player's level
 *
 * GetSocialQuest: entries of @social_group whose requirement is met
 * (below 10 the level, else the reputation), one-time quests accepted
 * before left out.
 *
 * Returns: (transfer none) (nullable): the quest's name, %NULL for none
 */
const gchar *
lf_quest_lists_pick_social_quest_leveled(
	LfQuestLists *self,
	LfRandom     *random,
	gint          social_group,
	gint          reputation,
	gint          level
);

/**
 * lf_quest_lists_mark_accepted:
 * @self: an #LfQuestLists
 * @name: a quest name
 *
 * Records that the player accepted @name (QuestMachine_OnQuestStarted):
 * a one-time quest is not offered again.
 */
void
lf_quest_lists_mark_accepted(
	LfQuestLists *self,
	const gchar  *name
);

/**
 * lf_quest_lists_get_accepted:
 * @self: an #LfQuestLists
 *
 * Returns: (transfer full) (array zero-terminated=1): the one-time
 *   quests accepted, sorted (the quest world saves them)
 */
gchar **
lf_quest_lists_get_accepted(LfQuestLists *self);

/**
 * lf_quest_lists_set_accepted:
 * @self: an #LfQuestLists
 * @names: (array zero-terminated=1) (nullable): one-time quests
 *   accepted, %NULL for none (a new game)
 *
 * Replaces the record of accepted one-time quests.
 */
void
lf_quest_lists_set_accepted(
	LfQuestLists        *self,
	const gchar * const *names
);

G_END_DECLS

#endif /* LF_QUEST_LISTS_H */

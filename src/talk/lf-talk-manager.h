/*
 * lf-talk-manager.h - conversations with the people of Daggerfall
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.4 (m6-talk), porting Daggerfall
 * Unity's TalkManager (topic lists, the reaction to the player from
 * reputation, tone and the Etiquette / Streetwise skills, directions,
 * "tell me about", work, news, the greetings and the quest topics;
 * MIT License, Copyright (C) 2009-2023 Daggerfall Workshop).  See
 * docs/talk/talk.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TALK_MANAGER_H
#define LF_TALK_MANAGER_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "entity/lf-npc.h"
#include "talk/lf-rumor-mill.h"

G_BEGIN_DECLS

/**
 * LF_TALK_MANAGER_STATE_VERSION:
 *
 * Version of lf_talk_manager_save_state()'s layout.
 */
#define LF_TALK_MANAGER_STATE_VERSION (1u)

/**
 * LF_TALK_MIN_REACTION:
 *
 * The lowest reaction (lf_talk_manager_get_reaction()) a person still
 * talks at (Daggerfall Unity's TalkToNpc: below it "you get no
 * response").
 */
#define LF_TALK_MIN_REACTION (-20)

#define LF_TYPE_TALK_TOPIC (lf_talk_topic_get_type())

/**
 * LfTalkTopic:
 * @question: what asking it asks
 * @caption: the topic's line in the talk window's list
 * @key: (nullable): a quest resource's symbol for quest topics, %NULL
 *   otherwise
 * @faction_id: the organization asked about, -1 none
 * @building_key: the building asked about, %LF_BUILDING_KEY_NONE none
 * @quest_uid: the quest run of a quest topic, 0 none
 *
 * One entry of a topic list (Daggerfall Unity's TalkManager.ListItem
 * without the list navigation).  A boxed type.
 */
typedef struct {
	LfTalkQuestion  question;
	gchar          *caption;
	gchar          *key;
	gint            faction_id;
	gint            building_key;
	guint64         quest_uid;
} LfTalkTopic;

GType
lf_talk_topic_get_type(void) G_GNUC_CONST;

/**
 * lf_talk_topic_new:
 * @question: the question
 * @caption: the caption
 *
 * Returns: (transfer full): a topic about nothing in particular
 */
LfTalkTopic *
lf_talk_topic_new(
	LfTalkQuestion  question,
	const gchar    *caption
);

/**
 * lf_talk_topic_copy:
 * @topic: a topic
 *
 * Returns: (transfer full): a copy
 */
LfTalkTopic *
lf_talk_topic_copy(const LfTalkTopic *topic);

/**
 * lf_talk_topic_free:
 * @topic: (nullable): a topic
 */
void
lf_talk_topic_free(LfTalkTopic *topic);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfTalkTopic, lf_talk_topic_free)

#define LF_TYPE_TALK_MANAGER (lf_talk_manager_get_type())

G_DECLARE_FINAL_TYPE(LfTalkManager, lf_talk_manager, LF, TALK_MANAGER, GObject)

/**
 * LfTalkManager:
 *
 * The conversation rules of a game.  lf_talk_manager_begin() opens a
 * conversation with a person (%LF_HOOK_TALK_STARTED), which rolls the
 * person's reaction to the player once; the talk window then lists the
 * topics of each category ("where is": locations, people, work;
 * "tell me about": organizations and quest topics; "any news?") and asks
 * them in a tone (lf_talk_manager_ask(), %LF_HOOK_TOPIC_ASKED lets
 * handlers replace the answer); lf_talk_manager_end() closes it
 * (%LF_HOOK_TALK_ENDED).  Answers are expanded with the session's
 * #LfMacros.  Quests add and remove topics (Daggerfall's "add dialog")
 * and rumours.  The session owns one (lf_session_get_talk()); saved as
 * section "talk".
 *
 * The manager is the #LfMacroContext of its own texts: the person's
 * name in greetings ("%n"), directions ("%di"), hints ("%hnt",
 * "%hnt2"), the subject ("%key"), map marks ("%loc"), the player's
 * opening words ("%1com"), the faction greetings ("%fa", "%fe",
 * "%fae", "%fea", "%fpc", "%fnpc", "%fpa"), the questor of work
 * ("%pqn", "%pqp", "%g" .. "%g4"), the regional town ("%fcn") and the
 * person's oath ("%oth").
 */

/**
 * lf_talk_manager_new:
 * @session: (nullable): the session (weak; its factions, buildings,
 *   macros, random source and clock)
 *
 * Returns: (transfer full): the manager, not talking
 */
LfTalkManager *
lf_talk_manager_new(LfSession *session);

/**
 * lf_talk_manager_get_rumor_mill:
 * @self: an #LfTalkManager
 *
 * Returns: (transfer none): the game's rumours
 */
LfRumorMill *
lf_talk_manager_get_rumor_mill(LfTalkManager *self);

/**
 * lf_talk_manager_begin:
 * @self: an #LfTalkManager
 * @npc: the person
 * @error: return location for a #GError
 *
 * Starts a conversation and emits %LF_HOOK_TALK_STARTED (fields
 * "load-id", "name", "faction", "reaction"; subject the person).  A
 * person who dislikes the player refuses (Daggerfall's "you get no
 * response").
 *
 * Returns: %TRUE when the person talks; %LF_ERROR_NOT_ALLOWED when they
 *   refuse
 */
gboolean
lf_talk_manager_begin(
	LfTalkManager  *self,
	LfNpc          *npc,
	GError        **error
);

/**
 * lf_talk_manager_end:
 * @self: an #LfTalkManager
 *
 * Ends the conversation (%LF_HOOK_TALK_ENDED); nothing without one.
 */
void
lf_talk_manager_end(LfTalkManager *self);

/**
 * lf_talk_manager_get_npc:
 * @self: an #LfTalkManager
 *
 * Returns: (transfer none) (nullable): the person talked to, %NULL when
 *   not talking
 */
LfNpc *
lf_talk_manager_get_npc(LfTalkManager *self);

/**
 * lf_talk_manager_get_greeting:
 * @self: an #LfTalkManager
 *
 * Returns: (transfer full) (nullable): the person's greeting, macros
 *   expanded
 */
gchar *
lf_talk_manager_get_greeting(LfTalkManager *self);

/**
 * lf_talk_manager_get_topics:
 * @self: an #LfTalkManager
 * @category: %LF_TALK_QUESTION_LOCAL_BUILDING (where is: locations),
 *   %LF_TALK_QUESTION_PERSON (where is: people),
 *   %LF_TALK_QUESTION_WORK, %LF_TALK_QUESTION_ORGANIZATION (tell me
 *   about, with the quest topics), %LF_TALK_QUESTION_NEWS
 *
 * Returns: (transfer full) (element-type LfTalkTopic): the topics.
 *   The array owns them and frees them with lf_talk_topic_free().
 */
GPtrArray *
lf_talk_manager_get_topics(
	LfTalkManager  *self,
	LfTalkQuestion  category
);

/**
 * lf_talk_manager_ask:
 * @self: an #LfTalkManager
 * @topic: a topic of lf_talk_manager_get_topics()
 * @tone: the tone
 * @error: return location for a #GError
 *
 * The person's answer (directions mark the building discovered on the
 * town map), after %LF_HOOK_TOPIC_ASKED (transform: fields "question",
 * "caption", "tone", "answer"; a handler may replace "answer").
 *
 * Returns: (transfer full) (nullable): the answer; %NULL with
 *   %LF_ERROR_NOT_ALLOWED when not talking
 */
gchar *
lf_talk_manager_ask(
	LfTalkManager      *self,
	const LfTalkTopic  *topic,
	LfTalkTone          tone,
	GError            **error
);

/**
 * lf_talk_manager_get_reaction:
 * @self: an #LfTalkManager
 * @npc: a person
 * @tone: the tone
 *
 * Daggerfall Unity's GetReactionToPlayer: the player's reputation with
 * the person's faction (static persons: the faction or its nearest
 * meaningful parent; townsfolk: the people of the region), the
 * biography's reaction modifier and the reputation with the person's
 * social group; librefall adds a negative legal reputation of the
 * region.  @tone does not change the reaction (it changes each
 * answer's roll, lf_talk_manager_ask()).
 *
 * Returns: the reaction (below %LF_TALK_MIN_REACTION the person
 *   refuses)
 */
gint
lf_talk_manager_get_reaction(
	LfTalkManager *self,
	LfNpc         *npc,
	LfTalkTone     tone
);

/**
 * lf_talk_manager_add_quest_topic:
 * @self: an #LfTalkManager
 * @uid: the quest run
 * @question: %LF_TALK_QUESTION_QUEST_LOCATION, _QUEST_PERSON or
 *   _QUEST_ITEM
 * @key: the resource's symbol
 * @caption: the topic's caption (the resource's name)
 * @answers: (array zero-terminated=1) (nullable): what people say about
 *   it, macros expanded (the quest's anyInfo / rumors messages)
 *
 * Daggerfall's "add dialog": the topic shows under "tell me about".
 */
void
lf_talk_manager_add_quest_topic(
	LfTalkManager      *self,
	guint64             uid,
	LfTalkQuestion      question,
	const gchar        *key,
	const gchar        *caption,
	const gchar *const *answers
);

/**
 * lf_talk_manager_remove_quest_topics:
 * @self: an #LfTalkManager
 * @uid: a quest run
 *
 * Returns: the number of topics removed (the quest ended)
 */
guint
lf_talk_manager_remove_quest_topics(
	LfTalkManager *self,
	guint64        uid
);

/**
 * lf_talk_manager_get_question:
 * @self: an #LfTalkManager
 * @topic: a topic
 * @tone: the tone
 *
 * What the player says when asking @topic in @tone (Daggerfall Unity's
 * GetQuestionText: the tone's TEXT.RSC records for news, "where is" and
 * "tell me about", macros expanded), shown in the talk window.
 *
 * Returns: (transfer full) (nullable): the question, %NULL when not
 *   talking or for a group entry
 */
gchar *
lf_talk_manager_get_question(
	LfTalkManager     *self,
	const LfTalkTopic *topic,
	LfTalkTone         tone
);

/**
 * lf_talk_manager_get_work_questor:
 * @self: an #LfTalkManager
 *
 * The person the last "work" answer sent the player to (Daggerfall
 * Unity's npcsWithWork questor), a static person of a named building
 * with the quest lf_talk_manager_get_work_quest() names; the quest
 * system places and binds them (U6.7).
 *
 * Returns: (transfer none) (nullable): the questor, %NULL when no work
 *   was given in this town
 */
LfNpc *
lf_talk_manager_get_work_questor(LfTalkManager *self);

/**
 * lf_talk_manager_get_work_quest:
 * @self: an #LfTalkManager
 *
 * Returns: (transfer none) (nullable): the quest the work questor
 *   offers (lf_quest_session_world_get_offer())
 */
const gchar *
lf_talk_manager_get_work_quest(LfTalkManager *self);

/**
 * lf_talk_manager_take_work:
 * @self: an #LfTalkManager
 * @npc: the person the player clicked
 *
 * Whether @npc offers the work a "work" answer told of (Daggerfall
 * Unity's IsNpcOfferingQuest over npcsWithWork): a static person with
 * the talk service, not a quest person, standing in the building of
 * the work questor (lf_talk_manager_get_work_questor()).  A %TRUE
 * answer hands the work over (DFU RemoveNpcQuestor): the windows open
 * the quest offer for @npc and the next "work" question picks anew.
 *
 * Returns: %TRUE when @npc offers the work
 */
gboolean
lf_talk_manager_take_work(
	LfTalkManager *self,
	LfNpc         *npc
);

/**
 * lf_talk_manager_reset:
 * @self: an #LfTalkManager
 *
 * No conversation, topics or rumours (a new game).
 */
void
lf_talk_manager_reset(LfTalkManager *self);

/**
 * lf_talk_manager_save_state:
 * @self: an #LfTalkManager
 *
 * `a{sv}` with "version" (u, %LF_TALK_MANAGER_STATE_VERSION), the quest
 * topics ("topics", `a(tissas)`: run, question, key, caption,
 * answers) and the rumour mill ("rumors", the mill's
 * own state; layout in docs/talk/talk.org).
 *
 * Returns: (transfer full): the state (not floating)
 */
GVariant *
lf_talk_manager_save_state(LfTalkManager *self);

/**
 * lf_talk_manager_restore_state:
 * @self: an #LfTalkManager
 * @state: a state from lf_talk_manager_save_state()
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; on error the manager is reset
 */
gboolean
lf_talk_manager_restore_state(
	LfTalkManager  *self,
	GVariant       *state,
	GError        **error
);

/**
 * lf_talk_manager_get_bulletin_news:
 * @self: an #LfTalkManager
 *
 * M8 (U8.8): the news a town's bulletin board shows (Daggerfall Unity's
 * GetNewsOrRumorsForBulletinBoard): the first general rumour of the
 * current region, sign messages included, its macros expanded.
 *
 * Returns: (transfer full) (nullable): the text, %NULL when the board
 *   has nothing posted
 */
gchar *
lf_talk_manager_get_bulletin_news(LfTalkManager *self);

G_END_DECLS

#endif /* LF_TALK_MANAGER_H */

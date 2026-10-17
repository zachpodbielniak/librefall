/*
 * lf-talk-manager.c - conversations with the people of Daggerfall
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.4 (m6-talk), porting Daggerfall Unity's TalkManager and
 * TalkManagerMCP (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop, https://github.com/Interkarma/daggerfall-unity):
 *
 * - beginning a conversation: the person's faction data (static persons:
 *   GetStaticNPCFactionData and the parent climb of TalkToStaticNPC;
 *   townsfolk: the people of the region), the reaction to the player
 *   (GetReactionToPlayer), the refusal below -20 or after a failed
 *   faction greeting (TalkToNpc), the greeting (GetNPCGreetingRecord,
 *   GetGreetingIndex with the player's guild memberships);
 * - M6 integration: the faction politics as news and sign messages
 *   (PlayerEntity.RegionPowerAndConditionsUpdate's AddNonQuestRumor
 *   calls, GetFlagsForNewRumor), the work questors' social groups
 *   (GetBuildingList) and the talker who stands in for the questor
 *   (IsNpcOfferingQuest, RemoveNpcQuestor);
 * - the topic lists (AssembleTopicListLocation with the building groups,
 *   "General" and "Regional"; AssembleTopicListPerson;
 *   AssembleTopiclistTellMeAbout with news, "where am I", the quest
 *   topics and the organizations; the work entry);
 * - asking (GetQuestionText, GetAnswerText): the reaction roll per tone
 *   (GetReactionToPlayer_0_1_2 with Etiquette and Streetwise), the NPC's
 *   knowledge (GetNPCKnowledgeAboutItem), "where is" answers with
 *   directions or a mark on the town map (GetKeySubjectBuildingHint),
 *   "tell me about" answers (GetAnswerTellMeAboutTopic, one per
 *   conversation), news (GetNewsOrRumors), "where am I", "any X" in
 *   the region (GetAnswerWhereIsRegionalBuilding) and work (8075 ..
 *   8078 with a questor of the town and the quest unit's offer);
 * - the conversation's macros (TalkManagerDataSource and the talk
 *   handlers of MacroHelper) as the manager's #LfMacroContext;
 * - quest topics ("add dialog") and quest rumours, saved with the mill.
 *
 * Deterministic: rolls come from the session's LfRandom; the rolls DFU
 * seeds with the person (the reaction roll, the knowledge rolls) use a
 * random source seeded with the session seed, the person's load id and
 * the topic, so the same person answers the same way.  See
 * docs/talk/talk.org.
 */

#include <string.h>

#include "talk/lf-talk-private.h"

/* DFU FactionFile.FactionIDs the static persons of no real faction use */
#define FACTION_RANDOM_NOBLE  (242)
#define FACTION_RANDOM_RULER  (852)
#define FACTION_RANDOM_KNIGHT (853)

/* DFU FactionFile.GuildGroups.HolyOrder */
#define GUILD_GROUP_HOLY_ORDER (17)

/* the greeting index of a stranger (GetGreetingIndex's default) */
#define GREETING_STRANGER (8)

/* the answer when a record is missing (DFU "resolvingError") */
#define TALK_RESOLVING_ERROR "...never mind..."

/* a load id prefix for work questors the talk system makes */
#define WORK_QUESTOR_ID (G_GUINT64_CONSTANT(0x574f524b00000000))

/* the kind of subject %key names (DFU KeySubjectType) */
typedef enum {
	KEY_UNSET,
	KEY_BUILDING,
	KEY_PERSON,
	KEY_THING,
	KEY_WORK,
	KEY_QUEST_TOPIC,
	KEY_ORGANIZATION
} KeySubject;

/* a quest's topic and what people say about it */
typedef struct {
	LfTalkTopic *topic;
	GPtrArray   *answers;   /* gchar * */
} QuestTopic;

struct _LfTalkManager {
	GObject       parent_instance;

	LfSession    *session;         /* weak */
	LfRumorMill  *rumors;          /* owned */
	GPtrArray    *quest_topics;    /* QuestTopic * */

	/* --- the conversation --- */
	LfNpc        *npc;             /* ref; NULL when not talking */
	gboolean      rejected_valid;  /* DFU alreadyRejectedOnce, per person */
	guint64       rejected_id;
	gint          faction_id;      /* the faction the person speaks for */
	gint          social_group;
	gint          guild_group;
	gint          race_faction;    /* the person's FACTION.TXT race, -1 */
	gint          reaction;
	gchar        *greeting;
	gchar        *greeting_name;   /* %n while the player greets */
	gchar        *npc_faction_name;
	gchar        *pc_faction_name;
	gchar        *ally_faction_name;
	gchar        *enemy_faction_name;
	gint          tone_reaction[3];
	gboolean      tone_set[3];
	gint          last_tone;
	gint          reaction_level;
	guint         questions_asked;
	guint         answers_given;   /* DFU numAnswersGivenTellMeAboutOrRumors */
	gboolean      seeded;          /* faction news made for this game */

	/* --- the question being asked --- */
	LfTalkTopic  *current;
	LfTalkTone    tone;
	KeySubject    key_type;
	gchar        *key_subject;
	gint          key_building;
	gboolean      mark_on_map;
	gchar        *regional_location;
	gchar        *opening;         /* %1com of the current question */

	/* --- work --- */
	LfNpc        *work_questor;    /* ref */
	gchar        *work_quest;
	gchar        *work_building;
};

static void lf_talk_manager_context_init(LfMacroContextInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfTalkManager, lf_talk_manager, G_TYPE_OBJECT,
                              G_IMPLEMENT_INTERFACE(LF_TYPE_MACRO_CONTEXT, lf_talk_manager_context_init))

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
quest_topic_free(gpointer data)
{
	QuestTopic *entry;

	entry = (QuestTopic *)data;
	lf_talk_topic_free(entry->topic);
	g_clear_pointer(&entry->answers, g_ptr_array_unref);
	g_free(entry);
}

/* the question being asked, forgotten */
static void
clear_question(LfTalkManager *self)
{
	g_clear_pointer(&self->current, lf_talk_topic_free);
	g_clear_pointer(&self->key_subject, g_free);
	g_clear_pointer(&self->regional_location, g_free);
	g_clear_pointer(&self->opening, g_free);
	self->key_type = KEY_UNSET;
	self->key_building = LF_BUILDING_KEY_NONE;
	self->mark_on_map = FALSE;
}

/* the conversation's state, forgotten (no hook) */
static void
clear_conversation(LfTalkManager *self)
{
	clear_question(self);
	g_clear_object(&self->npc);
	g_clear_pointer(&self->greeting, g_free);
	g_clear_pointer(&self->greeting_name, g_free);
	g_clear_pointer(&self->npc_faction_name, g_free);
	g_clear_pointer(&self->pc_faction_name, g_free);
	g_clear_pointer(&self->ally_faction_name, g_free);
	g_clear_pointer(&self->enemy_faction_name, g_free);
	memset(self->tone_reaction, 0, sizeof(self->tone_reaction));
	memset(self->tone_set, 0, sizeof(self->tone_set));
	self->last_tone = -1;
	self->reaction_level = 1;
	self->questions_asked = 0;
	self->answers_given = 0;
}

static void
clear_work(LfTalkManager *self)
{
	g_clear_object(&self->work_questor);
	g_clear_pointer(&self->work_quest, g_free);
	g_clear_pointer(&self->work_building, g_free);
}

static void
lf_talk_manager_dispose(GObject *object)
{
	LfTalkManager *self;

	self = LF_TALK_MANAGER(object);
	clear_conversation(self);
	clear_work(self);
	g_clear_weak_pointer(&self->session);
	g_clear_object(&self->rumors);
	g_clear_pointer(&self->quest_topics, g_ptr_array_unref);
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
	self->quest_topics = g_ptr_array_new_with_free_func(quest_topic_free);
	self->key_building = LF_BUILDING_KEY_NONE;
	self->last_tone = -1;
	self->reaction_level = 1;
	self->race_faction = -1;
}

static void
on_politics(
	LfFactionTable *table,
	const gchar    *event,
	gint            faction,
	gint            other,
	LfTalkManager  *self
);

LfTalkManager *
lf_talk_manager_new(LfSession *session)
{
	LfTalkManager *self;

	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), NULL);

	self = (LfTalkManager *)g_object_new(LF_TYPE_TALK_MANAGER, NULL);
	g_set_weak_pointer(&self->session, session);
	/* M6 integration: the faction politics of the session's table become
	 * news (DFU AddNonQuestRumor from RegionPowerAndConditionsUpdate) */
	if (session != NULL && lf_session_get_factions(session) != NULL)
		g_signal_connect_object(lf_session_get_factions(session), "politics", G_CALLBACK(on_politics),
		                        self, (GConnectFlags)0);
	return self;
}

LfRumorMill *
lf_talk_manager_get_rumor_mill(LfTalkManager *self)
{
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);

	return self->rumors;
}

/* ------------------------------------------------------------------ */
/* Session helpers                                                      */

static LfMacros *
talk_macros(LfTalkManager *self)
{
	return self->session != NULL ? lf_session_get_macros(self->session) : NULL;
}

static LfFactionTable *
talk_factions(LfTalkManager *self)
{
	return self->session != NULL ? lf_session_get_factions(self->session) : NULL;
}

static LfBuildingDirectory *
talk_buildings(LfTalkManager *self)
{
	return self->session != NULL ? lf_session_get_buildings(self->session) : NULL;
}

static LfPlayer *
talk_player(LfTalkManager *self)
{
	return self->session != NULL ? lf_session_get_player(self->session) : NULL;
}

static LfRandom *
talk_random(LfTalkManager *self)
{
	return self->session != NULL ? lf_session_get_random(self->session) : NULL;
}

static gint
current_region(LfTalkManager *self)
{
	LfMacros *macros;

	macros = talk_macros(self);
	return macros != NULL ? lf_macros_current_region(macros) : -1;
}

static LfLocation *
current_location(LfTalkManager *self)
{
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	return world != NULL ? lf_world_get_location(world) : NULL;
}

/* the building the player is in, -1 outside */
static gint
current_building_key(LfTalkManager *self)
{
	LfBuildingKey key;
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL || !lf_world_get_interior(world, &key, NULL))
		return LF_BUILDING_KEY_NONE;
	return lf_building_directory_make_key(key.block_x, key.block_y, key.record);
}

/* a TEXT.RSC record expanded in the conversation's context */
static gchar *
expand_record(
	LfTalkManager *self,
	guint          id
){
	LfMacros *macros;
	gchar *text;

	macros = talk_macros(self);
	text = macros != NULL ? lf_macros_expand_record(macros, id, LF_MACRO_CONTEXT(self), NULL) : NULL;
	return text != NULL ? text : g_strdup(TALK_RESOLVING_ERROR);
}

/* a faction's data, NULL without one */
static const LfFactionData *
faction_data(
	LfTalkManager *self,
	gint           id
){
	LfFactionTable *factions;

	factions = talk_factions(self);
	return factions != NULL && id > 0 ? lf_faction_table_get_faction(factions, id) : NULL;
}

/*
 * find_faction:
 * DFU FindFactionByTypeAndRegion / FindFactions: the first faction of
 * @type in @region (the people or the court of a region), -1 none.
 */
static gint
find_faction(
	LfTalkManager *self,
	LfFactionType  type,
	gint           region
){
	g_autoptr(GArray) ids = NULL;
	LfFactionTable *factions;
	guint i;

	factions = talk_factions(self);
	if (factions == NULL || region < 0)
		return -1;
	ids = lf_faction_table_get_ids(factions);
	for (i = 0; ids != NULL && i < ids->len; i++) {
		const LfFactionData *data;

		data = lf_faction_table_get_faction(factions, g_array_index(ids, gint, i));
		if (data != NULL && data->type == (gint)type && data->region == region)
			return data->id;
	}
	return -1;
}

/* whether @related is @faction or one of its ancestors' (DFU
 * IsFaction2RelatedToFaction1 for "tell me about") */
static gboolean
faction_related(
	LfTalkManager *self,
	gint           faction,
	gint           related
){
	const LfFactionData *data;
	guint guard;

	for (guard = 0; faction > 0 && guard < 16; guard++) {
		if (faction == related)
			return TRUE;
		data = faction_data(self, faction);
		faction = data != NULL ? data->parent : 0;
	}
	return FALSE;
}

/* a random source seeded with the session, the person and @salt (the
 * rolls DFU seeds with the person's hash code) */
static LfRandom *
person_random(
	LfTalkManager *self,
	guint32        salt
){
	guint64 seed;

	seed = self->session != NULL ? (guint64)lf_session_get_seed(self->session) : 0;
	seed = seed * G_GUINT64_CONSTANT(0x9e3779b97f4a7c15) ^
	       (self->npc != NULL ? lf_npc_get_load_id(self->npc) : 0) ^ ((guint64)salt << 17);
	return lf_random_new(seed);
}

/* ------------------------------------------------------------------ */
/* Reactions and greetings                                              */

/*
 * resolve_faction:
 * The faction a person speaks for (DFU TalkToMobileNPC /
 * GetStaticNPCFactionData / the parent climb of TalkToStaticNPC).
 */
static gint
resolve_faction(
	LfTalkManager *self,
	LfNpc         *npc
){
	const LfFactionData *data;
	gint region;
	gint id;
	gint building_type;
	guint guard;

	region = current_region(self);
	if (lf_npc_get_kind(npc) != LF_NPC_KIND_STATIC)
		return find_faction(self, LF_FACTION_TYPE_PEOPLE, region);
	id = lf_npc_get_faction_id(npc);
	building_type = -1;
	if (self->session != NULL && lf_session_get_world(self->session) != NULL)
		lf_world_get_interior(lf_session_get_world(self->session), NULL, &building_type);
	if (id == 0) {
		id = building_type == LF_BUILDING_TYPE_PALACE ? find_faction(self, LF_FACTION_TYPE_COURTS, region)
		                                              : find_faction(self, LF_FACTION_TYPE_PEOPLE, region);
	} else if (id == FACTION_RANDOM_RULER || id == FACTION_RANDOM_NOBLE || id == FACTION_RANDOM_KNIGHT) {
		id = find_faction(self, LF_FACTION_TYPE_COURTS, region);
	}
	data = faction_data(self, id);
	for (guard = 0; data != NULL && data->parent != 0 && guard < 16; guard++) {
		const LfFactionData *parent;

		if (data->type == LF_FACTION_TYPE_GROUP || data->type == LF_FACTION_TYPE_PROVINCE ||
		    data->type == LF_FACTION_TYPE_TEMPLE || data->type == LF_FACTION_TYPE_PEOPLE ||
		    data->type == LF_FACTION_TYPE_COURTS || data->type == LF_FACTION_TYPE_INDIVIDUAL)
			break;
		parent = faction_data(self, data->parent);
		if (parent == NULL)
			break;
		data = parent;
	}
	return data != NULL ? data->id : id;
}

/* DFU SetTargetNPC: the social group (5 and up count as merchants;
 * townsfolk are commoners) and guild group */
static void
resolve_groups(
	LfTalkManager *self,
	LfNpc         *npc
){
	const LfFactionData *data;

	data = faction_data(self, self->faction_id);
	if (lf_npc_get_kind(npc) != LF_NPC_KIND_STATIC || data == NULL) {
		self->social_group = LF_SOCIAL_GROUP_COMMONERS;
		self->guild_group = -1;
	} else {
		self->social_group = data->sgroup >= 0 && data->sgroup < LF_SOCIAL_GROUP_COUNT
		                     ? data->sgroup : LF_SOCIAL_GROUP_MERCHANTS;
		self->guild_group = data->ggroup;
	}
	self->race_faction = lf_talk_faction_race(lf_npc_get_race(npc));
	if (self->race_faction < 0 && data != NULL && data->race >= 0 && data->race <= 7)
		self->race_faction = data->race;
}

/* the reaction of a person speaking for @faction_id in @social_group */
static gint
reaction_for(
	LfTalkManager *self,
	gint           faction_id,
	gint           social_group
){
	LfFactionTable *factions;
	LfCrimeSystem *crime;
	LfPlayer *player;
	gint faction_rep;
	gint social_rep;
	gint biography;
	gint legal;

	factions = talk_factions(self);
	player = talk_player(self);
	crime = self->session != NULL ? lf_session_get_crime(self->session) : NULL;
	faction_rep = factions != NULL && faction_id > 0 ? lf_faction_table_get_reputation(factions, faction_id) : 0;
	social_rep = 0;
	biography = 0;
	if (player != NULL) {
		biography = lf_player_get_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_REACTION);
		if (social_group >= 0 && social_group < LF_SOCIAL_GROUP_COUNT)
			social_rep = lf_player_get_reputation(player, (LfSocialGroup)social_group);
	}
	legal = crime != NULL ? lf_crime_system_get_legal_reputation(crime, current_region(self)) : 0;
	return lf_talk_reaction_to_player(faction_rep, biography, social_rep, legal);
}

gint
lf_talk_manager_get_reaction(
	LfTalkManager *self,
	LfNpc         *npc,
	LfTalkTone     tone
){
	const LfFactionData *data;
	gint faction;
	gint group;

	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), 0);
	g_return_val_if_fail(LF_IS_NPC(npc), 0);

	(void)tone;
	faction = resolve_faction(self, npc);
	data = faction_data(self, faction);
	group = lf_npc_get_kind(npc) != LF_NPC_KIND_STATIC || data == NULL
	        ? LF_SOCIAL_GROUP_COMMONERS
	        : (data->sgroup >= 0 && data->sgroup < LF_SOCIAL_GROUP_COUNT ? data->sgroup : LF_SOCIAL_GROUP_MERCHANTS);
	return reaction_for(self, faction, group);
}

static gboolean
is_ally(
	const LfFactionData *first,
	const LfFactionData *second
){
	return first->ally1 == second->id || first->ally2 == second->id || first->ally3 == second->id;
}

static gboolean
is_enemy(
	const LfFactionData *first,
	const LfFactionData *second
){
	return first->enemy1 == second->id || first->enemy2 == second->id || first->enemy3 == second->id;
}

/* the name of faction @id, "" without */
static const gchar *
faction_name(
	LfTalkManager *self,
	gint           id
){
	const LfFactionData *data;

	data = faction_data(self, id);
	return data != NULL && data->name != NULL ? data->name : "";
}

static void
set_faction_names(
	LfTalkManager       *self,
	const LfFactionData *npc_group,
	const LfFactionData *guild
){
	g_free(self->npc_faction_name);
	self->npc_faction_name = g_strdup(npc_group->name);
	g_free(self->pc_faction_name);
	self->pc_faction_name = g_strdup(guild->name);
}

/*
 * greeting_index:
 * DFU GetGreetingIndex: the closest bond between one of the player's
 * guilds and the person's group: 0 same guild, 1 related, 2 allies,
 * 3 enemies, 4 common enemy, 5 common ally, 6 the guild's ally is the
 * person's enemy, 7 the guild's enemy is the person's ally, 8 none.
 * @reputation moves with each bond found.
 */
static guint
greeting_index(
	LfTalkManager       *self,
	const LfFactionData *group,
	gint                *reputation
){
	g_autoptr(GArray) memberships = NULL;
	LfGuildManager *guilds;
	guint index;
	guint m;

	index = GREETING_STRANGER;
	guilds = self->session != NULL ? lf_session_get_guilds(self->session) : NULL;
	memberships = guilds != NULL ? lf_guild_manager_get_memberships(guilds) : NULL;
	for (m = 0; memberships != NULL && m < memberships->len; m++) {
		const LfFactionData *guild;
		gint guild_enemies[3];
		gint group_enemies[3];
		gint guild_allies[3];
		gint group_allies[3];
		guint i;
		guint j;

		guild = faction_data(self, g_array_index(memberships, gint, m));
		if (guild == NULL)
			continue;
		if (group->id == guild->id) {
			set_faction_names(self, guild, guild);
			return 0;
		}
		if (((guild->parent != 0 && group->parent != 0 && guild->parent == group->parent) ||
		     guild->parent == group->id || group->parent == guild->id) && index > 1) {
			set_faction_names(self, group, guild);
			index = 1;
			*reputation += 15;
		}
		if ((is_ally(guild, group) || is_ally(group, guild)) && index > 2) {
			set_faction_names(self, group, guild);
			*reputation += 10;
			index = 2;
		}
		if ((is_enemy(guild, group) || is_enemy(group, guild)) && index > 3) {
			set_faction_names(self, group, guild);
			*reputation -= 20;
			index = 3;
		}
		guild_enemies[0] = guild->enemy1; guild_enemies[1] = guild->enemy2; guild_enemies[2] = guild->enemy3;
		group_enemies[0] = group->enemy1; group_enemies[1] = group->enemy2; group_enemies[2] = group->enemy3;
		guild_allies[0] = guild->ally1; guild_allies[1] = guild->ally2; guild_allies[2] = guild->ally3;
		group_allies[0] = group->ally1; group_allies[1] = group->ally2; group_allies[2] = group->ally3;
		for (i = 0; i < 3; i++) {
			for (j = 0; j < 3; j++) {
				if (guild_enemies[i] != 0 && guild_enemies[i] == group_enemies[j] && index > 4) {
					set_faction_names(self, group, guild);
					g_free(self->enemy_faction_name);
					self->enemy_faction_name = g_strdup(faction_name(self, guild_enemies[i]));
					index = 4;
					*reputation += 5;
				}
			}
		}
		for (i = 0; i < 3; i++) {
			for (j = 0; j < 3; j++) {
				if (guild_allies[i] != 0 && guild_allies[i] == group_allies[j] && index > 5) {
					set_faction_names(self, group, guild);
					g_free(self->ally_faction_name);
					self->ally_faction_name = g_strdup(faction_name(self, guild_allies[i]));
					index = 5;
					*reputation += 5;
				}
			}
		}
		for (i = 0; i < 3; i++) {
			const LfFactionData *enemy;

			enemy = faction_data(self, group_enemies[i]);
			if (enemy != NULL && is_ally(guild, enemy) && index > 6) {
				set_faction_names(self, group, guild);
				g_free(self->enemy_faction_name);
				self->enemy_faction_name = g_strdup(enemy->name);
				index = 6;
				*reputation -= 5;
			}
		}
		for (i = 0; i < 3; i++) {
			const LfFactionData *ally;

			ally = faction_data(self, group_allies[i]);
			if (ally != NULL && is_enemy(guild, ally) && index > 7) {
				set_faction_names(self, group, guild);
				g_free(self->ally_faction_name);
				self->ally_faction_name = g_strdup(ally->name);
				index = 7;
				*reputation -= 5;
			}
		}
	}
	return index;
}

/* DFU GetParentGroupFaction: up to a group, a province or a temple */
static const LfFactionData *
parent_group(
	LfTalkManager       *self,
	const LfFactionData *data
){
	guint guard;

	for (guard = 0; data != NULL && data->parent != 0 && guard < 16; guard++) {
		const LfFactionData *parent;

		if (data->type == LF_FACTION_TYPE_GROUP || data->type == LF_FACTION_TYPE_PROVINCE ||
		    data->type == LF_FACTION_TYPE_TEMPLE)
			break;
		parent = faction_data(self, data->parent);
		if (parent == NULL)
			break;
		data = parent;
	}
	return data;
}

/*
 * greeting_record:
 * DFU GetNPCGreetingRecord: a faction greeting (by greeting_index())
 * unless the person's group is a province; a failed roll refuses
 * (@rejected).  Otherwise the mood greeting by the reaction.
 */
static guint
greeting_record(
	LfTalkManager *self,
	gboolean      *rejected
){
	const LfFactionData *data;
	const LfFactionData *group;
	LfPlayer *player;
	LfRandom *random;
	gint reputation;
	gint roll;
	guint index;

	*rejected = FALSE;
	data = faction_data(self, self->faction_id);
	group = parent_group(self, data);
	random = talk_random(self);
	if (data != NULL && group != NULL && group->type != LF_FACTION_TYPE_PROVINCE && random != NULL) {
		reputation = lf_faction_table_get_reputation(talk_factions(self), data->id);
		index = greeting_index(self, group, &reputation);
		player = talk_player(self);
		if (data->sgroup >= 0 && data->sgroup < LF_SOCIAL_GROUP_COUNT && player != NULL)
			reputation += lf_player_get_reputation(player, (LfSocialGroup)data->sgroup);
		roll = lf_random_range_inclusive(random, 0, 15) - 10;
		if (reputation >= roll) {
			/* DFU: a stranger only up to reputation 5 */
			if (data->rep >= 30 && index != GREETING_STRANGER)
				return lf_talk_greeting_record(3 * index);
			if (data->rep <= 5 || index != GREETING_STRANGER)
				return lf_talk_greeting_record(1 + 3 * index);
		} else {
			*rejected = TRUE;
			return lf_talk_greeting_record(2 + 3 * index);
		}
	}
	return lf_talk_mood_greeting_record(self->reaction);
}

/* emits a talk hook for the person */
static void
emit_talk_hook(
	LfTalkManager *self,
	LfHookPoint    point,
	LfNpc         *npc
){
	g_autoptr(LfHookEvent) event = NULL;
	LfHookBus *hooks;

	hooks = self->session != NULL ? lf_session_get_hooks(self->session) : NULL;
	if (hooks == NULL || lf_hook_bus_get_handler_count(hooks, point) == 0)
		return;
	event = lf_hook_event_new(point);
	lf_hook_event_set_subject(event, G_OBJECT(npc));
	lf_hook_event_set_int(event, "load-id", (gint64)lf_npc_get_load_id(npc));
	lf_hook_event_set_string(event, "name", lf_npc_get_name(npc));
	if (point == LF_HOOK_TALK_STARTED) {
		lf_hook_event_set_int(event, "faction", self->faction_id);
		lf_hook_event_set_int(event, "reaction", self->reaction);
	}
	lf_hook_bus_emit(hooks, event);
}

gboolean
lf_talk_manager_begin(
	LfTalkManager  *self,
	LfNpc          *npc,
	GError        **error
){
	g_autofree gchar *refusal = NULL;
	gboolean rejected;
	gboolean same;
	guint record;

	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* a new conversation ends the current one, whether it begins or not */
	if (self->npc != NULL)
		lf_talk_manager_end(self);
	if (lf_npc_is_dead(npc)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s cannot talk",
		            lf_npc_get_name(npc) != NULL ? lf_npc_get_name(npc) : "The person");
		return FALSE;
	}

	/* M7 (special lane request 7): a lycanthrope in beast form gets no
	 * answer (DFU LycanthropyEffect.GetSuppressTalk) */
	if (self->session != NULL && lf_session_get_player(self->session) != NULL &&
	    lf_entity_get_effects(LF_ENTITY(lf_session_get_player(self->session))) != NULL &&
	    lf_curses_check_talk(lf_entity_get_effects(LF_ENTITY(lf_session_get_player(self->session)))) !=
	        LF_CURSE_REFUSAL_NONE) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You get no response.");
		return FALSE;
	}

	/* DFU SetTargetNPC: a refusal sticks to the person (alreadyRejectedOnce) */
	same = self->rejected_valid && self->rejected_id == lf_npc_get_load_id(npc);
	if (!same)
		self->rejected_valid = FALSE;
	clear_conversation(self);
	self->npc = (LfNpc *)g_object_ref(npc);
	self->faction_id = resolve_faction(self, npc);
	resolve_groups(self, npc);
	self->reaction = reaction_for(self, self->faction_id, self->social_group);

	/* TalkToNpc: no response below -20 or after a rejection */
	if (self->reaction < LF_TALK_MIN_REACTION || self->rejected_valid) {
		refusal = expand_record(self, LF_TALK_TEXT_NO_RESPONSE);
		clear_conversation(self);
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		                    g_strcmp0(refusal, TALK_RESOLVING_ERROR) != 0 ? refusal : "You get no response.");
		return FALSE;
	}
	record = greeting_record(self, &rejected);
	if (rejected) {
		refusal = expand_record(self, record);
		self->rejected_valid = TRUE;
		self->rejected_id = lf_npc_get_load_id(npc);
		clear_conversation(self);
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, refusal);
		return FALSE;
	}
	self->greeting = expand_record(self, record);
	emit_talk_hook(self, LF_HOOK_TALK_STARTED, npc);
	return TRUE;
}

void
lf_talk_manager_end(LfTalkManager *self)
{
	g_autoptr(LfNpc) npc = NULL;

	g_return_if_fail(LF_IS_TALK_MANAGER(self));

	if (self->npc == NULL)
		return;
	npc = (LfNpc *)g_object_ref(self->npc);
	clear_conversation(self);
	emit_talk_hook(self, LF_HOOK_TALK_ENDED, npc);
}

LfNpc *
lf_talk_manager_get_npc(LfTalkManager *self)
{
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);

	return self->npc;
}

gchar *
lf_talk_manager_get_greeting(LfTalkManager *self)
{
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);

	return g_strdup(self->greeting);
}

/* ------------------------------------------------------------------ */
/* Topic lists                                                          */

static LfTalkTopic *
topic_new_building(
	LfTalkQuestion  question,
	const gchar    *caption,
	gint            key
){
	LfTalkTopic *topic;

	topic = lf_talk_topic_new(question, caption);
	topic->building_key = key;
	return topic;
}

/* the town's named buildings of a type, in directory order */
static void
add_building_group(
	LfTalkManager  *self,
	GPtrArray      *topics,
	LfBuildingType  type
){
	g_autoptr(GPtrArray) buildings = NULL;
	const gchar *group;
	guint i;

	group = lf_talk_building_group(type);
	if (group == NULL || talk_buildings(self) == NULL)
		return;
	buildings = lf_building_directory_find_by_type(talk_buildings(self), type);
	if (buildings == NULL || buildings->len == 0)
		return;
	g_ptr_array_add(topics, lf_talk_topic_new(LF_TALK_QUESTION_NONE, group));
	for (i = 0; i < buildings->len; i++) {
		const LfBuildingInfo *info;

		info = (const LfBuildingInfo *)g_ptr_array_index(buildings, i);
		if (info->name != NULL)
			g_ptr_array_add(topics, topic_new_building(LF_TALK_QUESTION_LOCAL_BUILDING, info->name, info->key));
	}
}

/* DFU DoesBuildingExistLocally over the location's building list */
static gboolean
exists_locally(
	LfTalkManager *self,
	gint           target,
	gboolean       by_type
){
	const LfLocationBuilding *buildings;
	LfLocation *location;
	guint count;
	guint i;

	location = current_location(self);
	if (location == NULL)
		return FALSE;
	buildings = lf_location_get_buildings(location, &count);
	for (i = 0; buildings != NULL && i < count; i++) {
		if (by_type ? (gint)buildings[i].building_type == target : (gint)buildings[i].faction_id == target)
			return TRUE;
	}
	return FALSE;
}

/* AddRegionalItems: "any X" for what the town lacks (knightly orders
 * only in their own region) */
static void
add_regional(
	LfTalkManager *self,
	GPtrArray     *topics
){
	gint region;
	guint i;

	region = current_region(self);
	for (i = 0; i < LF_TALK_REGIONAL_COUNT; i++) {
		LfTalkTopic *topic;
		gboolean by_type;
		gint target;

		target = lf_talk_regional_target(i, &by_type);
		if (lf_talk_regional_order_region(i) >= 0 && lf_talk_regional_order_region(i) != region)
			continue;
		if (exists_locally(self, target, by_type))
			continue;
		topic = lf_talk_topic_new(LF_TALK_QUESTION_REGIONAL, lf_talk_regional_name(i));
		topic->key = g_strdup_printf("regional:%u", i);
		g_ptr_array_add(topics, topic);
	}
}

/* AssembleTopicListLocation */
static void
add_location_topics(
	LfTalkManager *self,
	GPtrArray     *topics,
	gboolean       with_regional
){
	g_autoptr(GPtrArray) palaces = NULL;
	LfBuildingDirectory *buildings;
	gboolean general;
	guint type;
	guint i;

	for (type = 0; type <= LF_BUILDING_TYPE_SHIP; type++)
		add_building_group(self, topics, (LfBuildingType)type);

	/* "General": quest residences of this town, then the palaces */
	general = FALSE;
	buildings = talk_buildings(self);
	for (i = 0; buildings != NULL && i < self->quest_topics->len; i++) {
		const QuestTopic *entry;
		const LfBuildingInfo *info;
		gint key;

		entry = (const QuestTopic *)g_ptr_array_index(self->quest_topics, i);
		if (entry->topic->question != LF_TALK_QUESTION_QUEST_LOCATION || entry->topic->caption == NULL)
			continue;
		key = lf_building_directory_find_by_name(buildings, entry->topic->caption);
		info = key != LF_BUILDING_KEY_NONE ? lf_building_directory_lookup(buildings, key) : NULL;
		if (info == NULL || lf_talk_building_group(info->building_type) != NULL ||
		    info->building_type == LF_BUILDING_TYPE_PALACE)
			continue;
		if (!general) {
			g_ptr_array_add(topics, lf_talk_topic_new(LF_TALK_QUESTION_NONE, "General"));
			general = TRUE;
		}
		{
			LfTalkTopic *topic;

			topic = topic_new_building(LF_TALK_QUESTION_LOCAL_BUILDING, entry->topic->caption, key);
			topic->quest_uid = entry->topic->quest_uid;
			topic->key = g_strdup(entry->topic->key);
			g_ptr_array_add(topics, topic);
		}
	}
	palaces = buildings != NULL ? lf_building_directory_find_by_type(buildings, LF_BUILDING_TYPE_PALACE) : NULL;
	for (i = 0; palaces != NULL && i < palaces->len; i++) {
		const LfBuildingInfo *info;

		info = (const LfBuildingInfo *)g_ptr_array_index(palaces, i);
		if (info->name == NULL)
			continue;
		if (!general) {
			g_ptr_array_add(topics, lf_talk_topic_new(LF_TALK_QUESTION_NONE, "General"));
			general = TRUE;
		}
		g_ptr_array_add(topics, topic_new_building(LF_TALK_QUESTION_LOCAL_BUILDING, info->name, info->key));
	}
	if (with_regional) {
		g_ptr_array_add(topics, lf_talk_topic_new(LF_TALK_QUESTION_NONE, "Regional"));
		add_regional(self, topics);
	}
}

/* the person placed for a quest person topic, NULL when not here */
static LfNpc *
find_quest_person(
	LfTalkManager     *self,
	const LfTalkTopic *topic
){
	LfNpcManager *npcs;
	guint count;
	guint i;

	npcs = self->session != NULL ? lf_session_get_npcs(self->session) : NULL;
	count = npcs != NULL ? lf_npc_manager_get_count(npcs) : 0;
	for (i = 0; i < count; i++) {
		LfNpc *npc;
		guint64 uid;

		npc = lf_npc_manager_get_npc(npcs, i);
		if (npc != NULL && lf_npc_get_quest_person(npc, &uid, NULL) && uid == topic->quest_uid &&
		    g_strcmp0(lf_npc_get_name(npc), topic->caption) == 0)
			return npc;
	}
	return NULL;
}

/* whether the topic is about the person the player talks to */
static gboolean
is_partner(
	LfTalkManager     *self,
	const LfTalkTopic *topic
){
	return self->npc != NULL && topic->question == LF_TALK_QUESTION_QUEST_PERSON &&
	       g_strcmp0(lf_npc_get_name(self->npc), topic->caption) == 0;
}

/* AssembleTopicListPerson: the quest persons who are in this place */
static void
add_person_topics(
	LfTalkManager *self,
	GPtrArray     *topics
){
	guint i;

	for (i = 0; i < self->quest_topics->len; i++) {
		const QuestTopic *entry;
		LfTalkTopic *topic;
		LfNpc *person;

		entry = (const QuestTopic *)g_ptr_array_index(self->quest_topics, i);
		if (entry->topic->question != LF_TALK_QUESTION_QUEST_PERSON || is_partner(self, entry->topic))
			continue;
		person = find_quest_person(self, entry->topic);
		if (person == NULL)
			continue;
		topic = lf_talk_topic_copy(entry->topic);
		topic->question = LF_TALK_QUESTION_PERSON;
		topic->building_key = lf_npc_get_building_key(person);
		g_ptr_array_add(topics, topic);
	}
}

/* AssembleTopiclistTellMeAbout */
static void
add_tell_me_about(
	LfTalkManager  *self,
	GPtrArray      *topics,
	LfTalkQuestion  only
){
	LfFactionTable *factions;
	guint i;

	if (only == LF_TALK_QUESTION_NONE) {
		g_ptr_array_add(topics, lf_talk_topic_new(LF_TALK_QUESTION_NEWS, "Any news?"));
		g_ptr_array_add(topics, lf_talk_topic_new(LF_TALK_QUESTION_WHERE_AM_I, "Where am I?"));
	}
	for (i = 0; i < self->quest_topics->len; i++) {
		const QuestTopic *entry;

		entry = (const QuestTopic *)g_ptr_array_index(self->quest_topics, i);
		if ((only != LF_TALK_QUESTION_NONE && entry->topic->question != only) || is_partner(self, entry->topic))
			continue;
		g_ptr_array_add(topics, lf_talk_topic_copy(entry->topic));
	}
	if (only != LF_TALK_QUESTION_NONE)
		return;
	factions = talk_factions(self);
	for (i = 0; factions != NULL && i < LF_TALK_ORGANIZATION_COUNT; i++) {
		LfTalkTopic *topic;
		const gchar *name;
		gint id;

		id = lf_talk_organization_faction(i);
		name = lf_faction_table_get_name(factions, id);
		if (name == NULL)
			continue;
		topic = lf_talk_topic_new(LF_TALK_QUESTION_ORGANIZATION, name);
		topic->faction_id = id;
		topic->key = g_strdup_printf("organization:%u", i);
		g_ptr_array_add(topics, topic);
	}
}

GPtrArray *
lf_talk_manager_get_topics(
	LfTalkManager  *self,
	LfTalkQuestion  category
){
	GPtrArray *topics;

	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);

	topics = g_ptr_array_new_with_free_func((GDestroyNotify)lf_talk_topic_free);
	switch (category) {
	case LF_TALK_QUESTION_LOCAL_BUILDING:
		add_location_topics(self, topics, TRUE);
		break;
	case LF_TALK_QUESTION_REGIONAL:
		add_regional(self, topics);
		break;
	case LF_TALK_QUESTION_PERSON:
		add_person_topics(self, topics);
		break;
	case LF_TALK_QUESTION_WORK:
		{
			g_autofree gchar *caption = NULL;
			LfMacros *macros;

			macros = talk_macros(self);
			caption = macros != NULL ? lf_macros_expand_record(macros, LF_TALK_TEXT_WORK_CAPTION,
			                                                   LF_MACRO_CONTEXT(self), NULL) : NULL;
			g_ptr_array_add(topics, lf_talk_topic_new(LF_TALK_QUESTION_WORK,
			                                          caption != NULL ? caption : "Work"));
		}
		break;
	case LF_TALK_QUESTION_ORGANIZATION:
		add_tell_me_about(self, topics, LF_TALK_QUESTION_NONE);
		break;
	case LF_TALK_QUESTION_NEWS:
		g_ptr_array_add(topics, lf_talk_topic_new(LF_TALK_QUESTION_NEWS, "Any news?"));
		break;
	case LF_TALK_QUESTION_WHERE_AM_I:
		g_ptr_array_add(topics, lf_talk_topic_new(LF_TALK_QUESTION_WHERE_AM_I, "Where am I?"));
		break;
	case LF_TALK_QUESTION_QUEST_LOCATION:
	case LF_TALK_QUESTION_QUEST_PERSON:
	case LF_TALK_QUESTION_QUEST_ITEM:
		add_tell_me_about(self, topics, category);
		break;
	case LF_TALK_QUESTION_THING:
	case LF_TALK_QUESTION_NONE:
	default:
		/* classic never had "where is" things */
		break;
	}
	return topics;
}

/* ------------------------------------------------------------------ */
/* Questions                                                            */

static gint
tone_index(LfTalkTone tone)
{
	return tone == LF_TALK_TONE_POLITE ? 0 : (tone == LF_TALK_TONE_BLUNT ? 2 : 1);
}

/*
 * set_subject:
 * GetQuestionText's bookkeeping: the topic becomes the current one, its
 * caption the key subject (a regional caption with "Any" lower-cased).
 */
static void
set_subject(
	LfTalkManager     *self,
	const LfTalkTopic *topic,
	LfTalkTone         tone
){
	clear_question(self);
	self->current = lf_talk_topic_copy(topic);
	self->tone = tone;
	self->key_subject = g_strdup(topic->caption != NULL ? topic->caption : "");
	switch (topic->question) {
	case LF_TALK_QUESTION_ORGANIZATION:
		self->key_type = KEY_ORGANIZATION;
		break;
	case LF_TALK_QUESTION_LOCAL_BUILDING:
		self->key_type = KEY_BUILDING;
		self->key_building = topic->building_key;
		break;
	case LF_TALK_QUESTION_PERSON:
		self->key_type = KEY_PERSON;
		self->key_building = topic->building_key;
		break;
	case LF_TALK_QUESTION_REGIONAL:
		self->key_type = KEY_BUILDING;
		if (g_str_has_prefix(self->key_subject, "Any"))
			self->key_subject[0] = 'a';
		break;
	case LF_TALK_QUESTION_QUEST_LOCATION:
	case LF_TALK_QUESTION_QUEST_PERSON:
	case LF_TALK_QUESTION_QUEST_ITEM:
		self->key_type = KEY_QUEST_TOPIC;
		break;
	case LF_TALK_QUESTION_WORK:
		self->key_type = KEY_WORK;
		break;
	default:
		break;
	}
}

/* the record of the player's question (GetQuestionText) */
static gint
question_record(
	LfTalkQuestion question,
	LfTalkTone     tone
){
	switch (question) {
	case LF_TALK_QUESTION_NEWS:
		return LF_TALK_TEXT_ASK_NEWS + tone_index(tone);
	case LF_TALK_QUESTION_ORGANIZATION:
	case LF_TALK_QUESTION_QUEST_LOCATION:
	case LF_TALK_QUESTION_QUEST_PERSON:
	case LF_TALK_QUESTION_QUEST_ITEM:
	case LF_TALK_QUESTION_WORK:
		return LF_TALK_TEXT_ASK_TELL_ME_ABOUT + tone_index(tone);
	case LF_TALK_QUESTION_LOCAL_BUILDING:
	case LF_TALK_QUESTION_PERSON:
	case LF_TALK_QUESTION_REGIONAL:
		return LF_TALK_TEXT_ASK_WHERE_IS + tone_index(tone);
	default:
		return -1;
	}
}

/* takes @text: no space before . , ? ! and no doubled spaces (empty
 * macros leave them) */
static gchar *
tidy_spaces(gchar *text)
{
	GString *out;
	const gchar *p;

	if (text == NULL)
		return NULL;
	out = g_string_new(NULL);
	for (p = text; *p != '\0'; p++) {
		if (*p == ' ' && (p[1] == ' ' || p[1] == '.' || p[1] == ',' || p[1] == '?' || p[1] == '!' ||
		                  p[1] == '\0'))
			continue;
		g_string_append_c(out, *p);
	}
	g_free(text);
	return g_string_free(out, FALSE);
}

gchar *
lf_talk_manager_get_question(
	LfTalkManager     *self,
	const LfTalkTopic *topic,
	LfTalkTone         tone
){
	gint record;

	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);
	g_return_val_if_fail(topic != NULL, NULL);

	if (self->npc == NULL || topic->question == LF_TALK_QUESTION_NONE)
		return NULL;
	set_subject(self, topic, tone);
	if (topic->question == LF_TALK_QUESTION_WHERE_AM_I)
		return g_strdup("Where am I?");
	if (topic->question == LF_TALK_QUESTION_THING)
		return g_strdup(TALK_RESOLVING_ERROR);
	record = question_record(topic->question, tone);
	if (record <= 0)
		return NULL;
	return tidy_spaces(expand_record(self, (guint)record));
}

/*
 * update_reaction_level:
 * GetReactionToPlayer_0_1_2, once per tone and conversation: the skill
 * of the tone is used (and tallied the first time), the reaction is
 * remembered per tone, the roll is the person's own.
 */
static void
update_reaction_level(
	LfTalkManager  *self,
	LfTalkQuestion  question,
	LfTalkTone      tone
){
	g_autoptr(LfRandom) roll = NULL;
	LfPlayer *player;
	LfRandom *random;
	LfSkill skill;
	gboolean failed;
	gint index;
	gint personality;
	gint reaction;

	index = tone_index(tone);
	if (index == self->last_tone)
		return;
	player = talk_player(self);
	random = talk_random(self);
	failed = FALSE;
	if (tone != LF_TALK_TONE_NORMAL) {
		skill = tone == LF_TALK_TONE_POLITE ? LF_SKILL_ETIQUETTE : LF_SKILL_STREETWISE;
		if (player != NULL) {
			if (!self->tone_set[index])
				lf_player_tally_skill(player, skill, 1);
			failed = random != NULL &&
			         !lf_random_success_roll(random, lf_entity_get_skill(LF_ENTITY(player), skill));
		}
	}
	personality = player != NULL ? lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_PERSONALITY) : 50;
	reaction = lf_talk_reaction_value(personality, question,
	                                  lf_talk_tone_modifier(tone, self->social_group, failed));
	if (self->tone_set[index]) {
		reaction = self->tone_reaction[index];
	} else {
		self->tone_reaction[index] = reaction;
		self->tone_set[index] = TRUE;
	}
	roll = person_random(self, 0);
	self->reaction_level = lf_talk_reaction_level_of(reaction, lf_random_range_inclusive(roll, 0, 20));
	self->last_tone = index;
}

/* a stable hash of a topic for the person's knowledge roll */
static guint32
topic_hash(const LfTalkTopic *topic)
{
	if (topic->building_key != LF_BUILDING_KEY_NONE)
		return (guint32)topic->building_key;
	if (topic->key != NULL)
		return g_str_hash(topic->key);
	return topic->caption != NULL ? g_str_hash(topic->caption) : 0;
}

/* CheckNPCisInSameBuildingAsTopic for buildings and persons */
static gboolean
same_building(
	LfTalkManager     *self,
	const LfTalkTopic *topic
){
	gint here;

	if (topic->question != LF_TALK_QUESTION_LOCAL_BUILDING && topic->question != LF_TALK_QUESTION_PERSON)
		return FALSE;
	here = current_building_key(self);
	return here != LF_BUILDING_KEY_NONE && topic->building_key == here;
}

/* GetNPCKnowledgeAboutItem: whether the person knows about @topic */
static gboolean
knows_about(
	LfTalkManager     *self,
	const LfTalkTopic *topic
){
	g_autoptr(LfRandom) roll = NULL;

	if (same_building(self, topic))
		return TRUE;
	if (topic->question == LF_TALK_QUESTION_ORGANIZATION &&
	    faction_related(self, self->faction_id, topic->faction_id))
		return TRUE;
	/* a person in no building of this town cannot be pointed at */
	if (topic->question == LF_TALK_QUESTION_PERSON && topic->building_key == LF_BUILDING_KEY_NONE)
		return FALSE;
	roll = person_random(self, topic_hash(topic));
	return lf_random_range_inclusive(roll, 1, 20) <=
	       lf_talk_knowledge_roll_to_beat(topic->question, self->social_group);
}

/* the building of the current subject, NULL when unknown */
static const LfBuildingInfo *
subject_building(LfTalkManager *self)
{
	LfBuildingDirectory *buildings;

	buildings = talk_buildings(self);
	if (buildings == NULL || self->key_building == LF_BUILDING_KEY_NONE)
		return NULL;
	return lf_building_directory_lookup(buildings, self->key_building);
}

/*
 * subject_direction:
 * GetBuildingCompassDirection: from the building the player is in, or
 * from the player outside (engine space: +X east, -Z north), to the
 * subject's building.
 */
static gchar *
subject_direction(LfTalkManager *self)
{
	const LfBuildingInfo *target;
	const LfBuildingInfo *here;
	gfloat from[3];
	gint here_key;

	target = subject_building(self);
	if (target == NULL || self->session == NULL)
		return g_strdup(TALK_RESOLVING_ERROR);
	here_key = current_building_key(self);
	if (here_key != LF_BUILDING_KEY_NONE) {
		if (here_key == target->key)
			return g_strdup("this place");
		here = lf_building_directory_lookup(talk_buildings(self), here_key);
		if (here == NULL)
			return g_strdup(TALK_RESOLVING_ERROR);
		memcpy(from, here->position, sizeof(from));
	} else {
		lf_session_get_player_position(self->session, from);
	}
	return g_strdup(lf_talk_direction_name(target->position[0] - from[0], from[2] - target->position[2]));
}

/*
 * building_hint:
 * GetKeySubjectBuildingHint: 35 % a mark on the town map (7332 with
 * %loc), else directions (7333 with %di); inside always directions.
 */
static gchar *
building_hint(LfTalkManager *self)
{
	LfRandom *random;
	gchar *answer;
	gboolean mark;

	random = talk_random(self);
	mark = random != NULL && current_building_key(self) == LF_BUILDING_KEY_NONE &&
	       lf_random_range(random, 0, 100) < LF_TALK_REVEAL_ON_MAP_PERCENT;
	if (!mark)
		return expand_record(self, LF_TALK_TEXT_DIRECTIONS);
	self->mark_on_map = TRUE;
	answer = expand_record(self, LF_TALK_TEXT_MARK_ON_MAP);
	self->mark_on_map = FALSE;
	return answer;
}

/* the quest topic of the current question, NULL when gone */
static const QuestTopic *
current_quest_topic(LfTalkManager *self)
{
	guint i;

	if (self->current == NULL)
		return NULL;
	for (i = 0; i < self->quest_topics->len; i++) {
		const QuestTopic *entry;

		entry = (const QuestTopic *)g_ptr_array_index(self->quest_topics, i);
		if (entry->topic->quest_uid == self->current->quest_uid &&
		    g_strcmp0(entry->topic->key, self->current->key) == 0)
			return entry;
	}
	return NULL;
}

/* %hnt / %hnt2 (TalkManagerDataSource.DialogHint) */
static gchar *
dialog_hint(LfTalkManager *self)
{
	const QuestTopic *entry;
	LfRandom *random;
	guint index;

	if (self->current == NULL)
		return g_strdup(TALK_RESOLVING_ERROR);
	switch (self->current->question) {
	case LF_TALK_QUESTION_LOCAL_BUILDING:
	case LF_TALK_QUESTION_PERSON:
		return building_hint(self);
	case LF_TALK_QUESTION_QUEST_LOCATION:
	case LF_TALK_QUESTION_QUEST_PERSON:
	case LF_TALK_QUESTION_QUEST_ITEM:
		entry = current_quest_topic(self);
		if (entry == NULL || entry->answers->len == 0)
			return g_strdup(TALK_RESOLVING_ERROR);
		random = talk_random(self);
		index = random != NULL ? (guint)lf_random_range(random, 0, (gint)entry->answers->len) : 0;
		return g_strdup((const gchar *)g_ptr_array_index(entry->answers, index));
	case LF_TALK_QUESTION_ORGANIZATION:
		/* GetOrganizationInfo: 860 + index, skipping 868 */
		if (self->current->key != NULL && g_str_has_prefix(self->current->key, "organization:")) {
			index = (guint)g_ascii_strtoull(self->current->key + strlen("organization:"), NULL, 10);
			return expand_record(self, LF_TALK_TEXT_ORGANIZATION_BASE + (index > 7 ? index + 1 : index));
		}
		return g_strdup(TALK_RESOLVING_ERROR);
	default:
		return g_strdup(TALK_RESOLVING_ERROR);
	}
}

/* GetAnswerWhereIs */
static gchar *
answer_where_is(
	LfTalkManager     *self,
	const LfTalkTopic *topic
){
	const LfBuildingInfo *here;
	gint key;

	if (!knows_about(self, topic))
		return expand_record(self, lf_talk_answer_record(TRUE, FALSE, self->social_group, self->reaction_level));
	if (topic->question == LF_TALK_QUESTION_LOCAL_BUILDING && same_building(self, topic))
		return g_strdup_printf("You have found %s. You are in it.", topic->caption);
	if (topic->question == LF_TALK_QUESTION_PERSON && same_building(self, topic)) {
		key = current_building_key(self);
		here = talk_buildings(self) != NULL ? lf_building_directory_lookup(talk_buildings(self), key) : NULL;
		if (here != NULL && here->name != NULL)
			return g_strdup_printf("%s is around here in %s.", topic->caption, here->name);
		return g_strdup(TALK_RESOLVING_ERROR);
	}
	return expand_record(self, lf_talk_answer_record(TRUE, TRUE, self->social_group, self->reaction_level));
}

/* GetAnswerTellMeAboutTopic: one real answer per conversation */
static gchar *
answer_tell_me_about(
	LfTalkManager     *self,
	const LfTalkTopic *topic
){
	if (!knows_about(self, topic) || (self->answers_given >= 1 && !same_building(self, topic)))
		return expand_record(self, lf_talk_answer_record(FALSE, FALSE, self->social_group, self->reaction_level));
	self->answers_given++;
	return expand_record(self, lf_talk_answer_record(FALSE, TRUE, self->social_group, self->reaction_level));
}

/* GetAnswerWhereAmI: "You are in X in Y." */
static gchar *
answer_where_am_i(LfTalkManager *self)
{
	const LfBuildingInfo *here;
	LfLocation *location;
	LfWorld *world;
	gint key;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	location = current_location(self);
	if (world == NULL || location == NULL)
		return g_strdup(TALK_RESOLVING_ERROR);
	switch (lf_world_get_space(world)) {
	case LF_SPACE_INTERIOR:
		key = current_building_key(self);
		here = talk_buildings(self) != NULL ? lf_building_directory_lookup(talk_buildings(self), key) : NULL;
		if (here != NULL && here->name != NULL)
			return g_strdup_printf("You are in %s in %s.", here->name, lf_location_get_name(location));
		return g_strdup_printf("You are in %s in %s.", lf_location_get_name(location),
		                       lf_location_get_region_name(location));
	case LF_SPACE_DUNGEON:
	case LF_SPACE_EXTERIOR:
	default:
		return g_strdup_printf("You are in %s in %s.", lf_location_get_name(location),
		                       lf_location_get_region_name(location));
	}
}

/*
 * seed_news:
 * librefall's stand-in for the RUMOR.DAT a new game lacks: the
 * standing alliances and rivalries of FACTION.TXT become the news DFU's
 * faction politics would spread (records 1400 and 1401, everywhere, for
 * DFU's 43140 minutes), at most eight picked at random.
 */
static void
seed_news(LfTalkManager *self)
{
	g_autoptr(GArray) ids = NULL;
	g_autoptr(GArray) pairs = NULL;
	LfFactionTable *factions;
	LfWorldTime *clock;
	LfMacros *macros;
	LfRandom *random;
	guint32 now;
	guint added;
	guint i;

	self->seeded = TRUE;
	factions = talk_factions(self);
	macros = talk_macros(self);
	random = talk_random(self);
	if (factions == NULL || macros == NULL || random == NULL)
		return;
	ids = lf_faction_table_get_ids(factions);
	pairs = g_array_new(FALSE, FALSE, sizeof(gint) * 3);
	for (i = 0; ids != NULL && i < ids->len; i++) {
		const LfFactionData *data;
		gint pair[3];

		data = lf_faction_table_get_faction(factions, g_array_index(ids, gint, i));
		if (data == NULL || (data->type != LF_FACTION_TYPE_GROUP && data->type != LF_FACTION_TYPE_PROVINCE &&
		                     data->type != LF_FACTION_TYPE_TEMPLE && data->type != LF_FACTION_TYPE_KNIGHTLY_GUARD))
			continue;
		if (data->ally1 > 0 && lf_faction_table_get_faction(factions, data->ally1) != NULL) {
			pair[0] = data->id; pair[1] = data->ally1; pair[2] = 1400;
			g_array_append_val(pairs, pair);
		}
		if (data->enemy1 > 0 && lf_faction_table_get_faction(factions, data->enemy1) != NULL) {
			pair[0] = data->id; pair[1] = data->enemy1; pair[2] = 1401;
			g_array_append_val(pairs, pair);
		}
	}
	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	now = clock != NULL ? lf_world_time_to_classic(clock) : 0;
	for (added = 0; added < 8 && pairs->len > 0; added++) {
		g_autofree gchar *text = NULL;
		const gint *pair;
		guint pick;

		pick = (guint)lf_random_range(random, 0, (gint)pairs->len);
		pair = (const gint *)(pairs->data + (gsize)pick * sizeof(gint) * 3);
		text = lf_macros_get_record_text(macros, (guint)pair[2]);
		if (text != NULL)
			lf_rumor_mill_add_rumor(self->rumors, pair[0], pair[1], -1, LF_TALK_RUMOR_TYPE_GENERAL, 8,
			                        now + LF_TALK_RUMOR_LIFETIME, pair[2], text);
		g_array_remove_index_fast(pairs, pick);
	}
}

/*
 * add_politics_rumor:
 * DFU AddNonQuestRumor: the record's text, told for 43140 minutes; a
 * sign's message (types 26, 27, 28 and the calamities) carries flag 1,
 * a spoken rumour flag 8.
 */
static void
add_politics_rumor(
	LfTalkManager *self,
	gint           faction1,
	gint           faction2,
	gint           region,
	gint           type,
	gint           text_id
){
	g_autofree gchar *text = NULL;
	LfWorldTime *clock;
	LfMacros *macros;
	guint32 now;
	gint flags;

	macros = talk_macros(self);
	if (macros == NULL)
		return;
	text = lf_macros_get_record_text(macros, (guint)text_id);
	if (text == NULL)
		return;
	clock = lf_session_get_world_time(self->session);
	now = clock != NULL ? lf_world_time_to_classic(clock) : 0;
	flags = (type == 26 || type == 27 || type == 28 || type == 4 || type == 7 || type == 10 || type == 18) ? 1 : 8;
	lf_rumor_mill_add_rumor(self->rumors, faction1, faction2, region, type, flags, now + LF_TALK_RUMOR_LIFETIME,
	                        text_id, text);
}

/* a province faction's own region for its sign messages, -1 otherwise */
static gint
province_region(
	LfFactionTable *table,
	gint            faction
){
	const LfFactionData *data;

	data = lf_faction_table_get_faction(table, faction);
	if (data == NULL || data->type != LF_FACTION_TYPE_PROVINCE)
		return -1;
	return data->region;
}

/*
 * on_politics:
 * LfFactionTable::politics, as RegionPowerAndConditionsUpdate tells it:
 * alliances and rivalries ending (1402, 1403), starting (1400, 1401,
 * each province with its sign message 1481 or 1482 in its own region)
 * and new rulers (1480, type 12).
 */
static void
on_politics(
	LfFactionTable *table,
	const gchar    *event,
	gint            faction,
	gint            other,
	LfTalkManager  *self
){
	gint region;

	if (self->session == NULL || event == NULL)
		return;
	if (g_strcmp0(event, "alliance-ended") == 0) {
		add_politics_rumor(self, faction, other, -1, LF_TALK_RUMOR_TYPE_GENERAL, 1402);
	} else if (g_strcmp0(event, "rivalry-ended") == 0) {
		add_politics_rumor(self, faction, other, -1, LF_TALK_RUMOR_TYPE_GENERAL, 1403);
	} else if (g_strcmp0(event, "alliance-started") == 0 || g_strcmp0(event, "rivalry-started") == 0) {
		gboolean alliance;

		alliance = g_strcmp0(event, "alliance-started") == 0;
		region = province_region(table, faction);
		if (region != -1)
			add_politics_rumor(self, faction, other, region, alliance ? 26 : 27, alliance ? 1481 : 1482);
		region = province_region(table, other);
		if (region != -1)
			add_politics_rumor(self, other, faction, region, alliance ? 26 : 27, alliance ? 1481 : 1482);
		add_politics_rumor(self, faction, other, -1, LF_TALK_RUMOR_TYPE_GENERAL, alliance ? 1400 : 1401);
	} else if (g_strcmp0(event, "new-ruler") == 0) {
		add_politics_rumor(self, faction, 0, -1, 12, 1480);
	}
}

/* whether the mill holds a general rumour */
static gboolean
has_common_rumors(LfTalkManager *self)
{
	GPtrArray *rumors;
	guint i;

	rumors = lf_rumor_mill_peek(self->rumors);
	for (i = 0; i < rumors->len; i++)
		if (((const LfTalkRumor *)g_ptr_array_index(rumors, i))->kind == LF_TALK_RUMOR_COMMON)
			return TRUE;
	return FALSE;
}

/*
 * answer_news:
 * GetNewsOrRumors: one rumour per conversation; a general rumour's
 * region comes from the rumour, else its factions, else the current
 * one (DFU's choice over classic's random region).
 */
static gchar *
answer_news(LfTalkManager *self)
{
	const LfTalkRumor *rumor;
	const LfFactionData *data;
	LfWorldTime *clock;
	LfMacros *macros;
	LfRandom *random;
	gchar *news;
	gint weight;
	gint region;

	random = talk_random(self);
	macros = talk_macros(self);
	if (self->answers_given >= 1 || random == NULL || macros == NULL)
		return expand_record(self, LF_TALK_TEXT_OUT_OF_NEWS);
	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	if (clock != NULL)
		lf_rumor_mill_expire(self->rumors, lf_world_time_to_classic(clock));
	if (!self->seeded && !has_common_rumors(self))
		seed_news(self);
	weight = 50;
	if (self->session != NULL)
		g_object_get(lf_session_get_config(self->session), "quests-rumor-weight", &weight, NULL);
	rumor = lf_rumor_mill_pick_rumor(self->rumors, random, current_region(self), weight, talk_factions(self));
	if (rumor == NULL)
		return expand_record(self, LF_TALK_TEXT_OUT_OF_NEWS);
	if (rumor->kind == LF_TALK_RUMOR_QUEST) {
		news = g_strdup((const gchar *)g_ptr_array_index(rumor->variants,
			rumor->variants->len > 1 ? (guint)lf_random_range(random, 0, (gint)rumor->variants->len) : 0));
	} else {
		region = rumor->region;
		if (region == -1 && (data = faction_data(self, rumor->faction1)) != NULL && data->region != -1)
			region = data->region;
		else if (region == -1 && (data = faction_data(self, rumor->faction2)) != NULL && data->region != -1)
			region = data->region;
		if (region == -1)
			region = current_region(self);
		lf_macros_set_rumor(macros, rumor->faction1, rumor->faction2, region);
		news = lf_macros_expand(macros, (const gchar *)g_ptr_array_index(rumor->variants, 0),
		                        LF_MACRO_CONTEXT(self));
		lf_macros_set_rumor(macros, -1, -1, -1);
	}
	self->answers_given++;
	return news;
}

/*
 * lf_talk_manager_get_bulletin_news (M8, U8.8):
 * GetNewsOrRumorsForBulletinBoard: GetValidRumors(readingSign: true)
 * keeps the general rumours of this region, sign messages included,
 * and the board shows the first one's first variant, its macros
 * expanded as in answer_news(); quest rumours never reach a board.
 */
gchar *
lf_talk_manager_get_bulletin_news(LfTalkManager *self)
{
	const LfTalkRumor *rumor;
	const LfFactionData *data;
	LfWorldTime *clock;
	LfMacros *macros;
	GPtrArray *rumors;
	gchar *news;
	gint region;
	guint i;

	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);

	macros = talk_macros(self);
	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	if (clock != NULL)
		lf_rumor_mill_expire(self->rumors, lf_world_time_to_classic(clock));
	if (!self->seeded && !has_common_rumors(self) && talk_random(self) != NULL)
		seed_news(self);
	region = current_region(self);
	rumors = lf_rumor_mill_peek(self->rumors);
	rumor = NULL;
	for (i = 0; i < rumors->len && rumor == NULL; i++) {
		const LfTalkRumor *r;

		r = (const LfTalkRumor *)g_ptr_array_index(rumors, i);
		if (r->kind != LF_TALK_RUMOR_COMMON || r->variants->len == 0)
			continue;
		if (r->region != -1 && region != -1 && r->region != region)
			continue;
		rumor = r;
	}
	if (rumor == NULL)
		return NULL;
	if (macros == NULL)
		return g_strdup((const gchar *)g_ptr_array_index(rumor->variants, 0));
	region = rumor->region;
	if (region == -1 && (data = faction_data(self, rumor->faction1)) != NULL && data->region != -1)
		region = data->region;
	else if (region == -1 && (data = faction_data(self, rumor->faction2)) != NULL && data->region != -1)
		region = data->region;
	if (region == -1)
		region = current_region(self);
	lf_macros_set_rumor(macros, rumor->faction1, rumor->faction2, region);
	news = lf_macros_expand(macros, (const gchar *)g_ptr_array_index(rumor->variants, 0),
	                        LF_MACRO_CONTEXT(self));
	lf_macros_set_rumor(macros, -1, -1, -1);
	return news;
}

/*
 * answer_regional:
 * GetAnswerWhereIsRegionalBuilding: a random town of the region whose
 * MAPS.BSA key has the building (record 10 with %fcn), else record 11.
 */
static gchar *
answer_regional(
	LfTalkManager     *self,
	const LfTalkTopic *topic
){
	g_autoptr(LfRegion) region = NULL;
	const LfLocationSummary *locations;
	LfRandom *random;
	LfWorld *world;
	guint count;
	guint index;
	guint found;
	guint pick;
	guint i;

	count = 0;
	index = topic->key != NULL && g_str_has_prefix(topic->key, "regional:")
	        ? (guint)g_ascii_strtoull(topic->key + strlen("regional:"), NULL, 10) : LF_TALK_REGIONAL_COUNT;
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	random = talk_random(self);
	if (index < LF_TALK_REGIONAL_COUNT && world != NULL && lf_world_get_maps(world) != NULL &&
	    current_region(self) >= 0 && random != NULL)
		region = lf_maps_file_get_region(lf_world_get_maps(world), (guint)current_region(self), NULL);
	locations = region != NULL ? lf_region_get_locations(region, &count) : NULL;
	found = 0;
	for (i = 0; locations != NULL && i < count; i++)
		found += (guint)lf_talk_regional_in_location(locations[i].key, index);
	if (found == 0)
		return expand_record(self, LF_TALK_TEXT_REGIONAL_NONE);
	pick = (guint)lf_random_range(random, 0, (gint)found) + 1;
	for (i = 0; i < count; i++) {
		pick -= (guint)lf_talk_regional_in_location(locations[i].key, index);
		if (pick == 0) {
			g_free(self->regional_location);
			self->regional_location = g_strdup(locations[i].name);
			break;
		}
	}
	return expand_record(self, LF_TALK_TEXT_REGIONAL_FOUND);
}

/*
 * find_work:
 * The questor of "work" (DFU GetBuildingList's npcsWithWork,
 * SetRandomQuestor): a person of a named building of the town (not a
 * guild hall or temple: those give guild quests), named from NAMEGEN,
 * who offers a quest of the quest unit's lists
 * (lf_quest_session_world_get_offer()).  Kept until the town changes.
 */
/*
 * work_faction:
 * GetBuildingList's questor pool: the faction a person of @info speaks
 * for (GetStaticNPCFactionData: no faction is the region's people, a
 * palace's its court), kept only for merchants, commoners and the
 * nobility, the social groups that hand out work; 0 for none.
 */
static gint
work_faction(
	LfTalkManager        *self,
	const LfBuildingInfo *info,
	gint                  region
){
	const LfFactionData *data;
	gint id;

	id = info->faction_id;
	if (id == 0)
		id = info->building_type == LF_BUILDING_TYPE_PALACE ? find_faction(self, LF_FACTION_TYPE_COURTS, region)
		                                                    : find_faction(self, LF_FACTION_TYPE_PEOPLE, region);
	data = faction_data(self, id);
	if (data == NULL)
		return 0;
	if (data->sgroup != LF_SOCIAL_GROUP_MERCHANTS && data->sgroup != LF_SOCIAL_GROUP_COMMONERS &&
	    data->sgroup != LF_SOCIAL_GROUP_NOBILITY)
		return 0;
	return data->id;
}

static gboolean
find_work(LfTalkManager *self)
{
	g_autoptr(GPtrArray) candidates = NULL;
	g_autoptr(LfNpc) questor = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *quest = NULL;
	LfBuildingDirectory *buildings;
	LfQuestSessionWorld *world;
	const LfBuildingInfo *info;
	LfMobileGender gender;
	LfRandom *random;
	gint region;
	guint count;
	guint i;

	buildings = talk_buildings(self);
	world = self->session != NULL ? lf_session_get_quest_world(self->session) : NULL;
	random = talk_random(self);
	if (self->work_questor != NULL && self->work_quest != NULL && buildings != NULL &&
	    lf_building_directory_lookup(buildings, lf_npc_get_building_key(self->work_questor)) != NULL)
		return TRUE;
	clear_work(self);
	if (buildings == NULL || world == NULL || random == NULL || talk_macros(self) == NULL)
		return FALSE;
	region = current_region(self);
	candidates = g_ptr_array_new();
	count = lf_building_directory_get_count(buildings);
	for (i = 0; i < count; i++) {
		info = lf_building_directory_get_building(buildings, i);
		if (info != NULL && info->name != NULL && info->building_type != LF_BUILDING_TYPE_GUILD_HALL &&
		    info->building_type != LF_BUILDING_TYPE_TEMPLE && work_faction(self, info, region) > 0)
			g_ptr_array_add(candidates, (gpointer)info);
	}
	if (candidates->len == 0)
		return FALSE;
	info = (const LfBuildingInfo *)g_ptr_array_index(candidates,
		(guint)lf_random_range(random, 0, (gint)candidates->len));
	gender = lf_random_range_inclusive(random, 0, 1) == 1 ? LF_MOBILE_GENDER_FEMALE : LF_MOBILE_GENDER_MALE;
	name = lf_macros_random_name(talk_macros(self), gender);
	questor = lf_npc_new(LF_NPC_KIND_STATIC, WORK_QUESTOR_ID | (guint64)(guint32)info->key);
	lf_npc_set_name(questor, name != NULL ? name : "a local");
	lf_npc_set_faction_id(questor, work_faction(self, info, region));
	lf_npc_set_building_key(questor, info->key);
	lf_npc_set_appearance(questor, region >= 0 && lf_maps_file_get_region_race((guint)region) == 1
	                               ? LF_RACE_REDGUARD : LF_RACE_BRETON, gender, -1, -1, -1);
	quest = lf_quest_session_world_get_offer(world, questor, NULL);
	if (quest == NULL)
		return FALSE;
	self->work_questor = (LfNpc *)g_steal_pointer(&questor);
	self->work_quest = (gchar *)g_steal_pointer(&quest);
	self->work_building = g_strdup(info->name);
	return TRUE;
}

/* the answer of "work" (GetAnswerText's Work case) */
static gchar *
answer_work(LfTalkManager *self)
{
	if (!find_work(self))
		return expand_record(self, LF_TALK_TEXT_WORK_NONE);
	if (self->reaction_level == 0)
		return expand_record(self, LF_TALK_TEXT_WORK_REFUSED);
	return expand_record(self, self->reaction_level == 1 ? LF_TALK_TEXT_WORK_NEUTRAL : LF_TALK_TEXT_WORK_FRIENDLY);
}

gchar *
lf_talk_manager_ask(
	LfTalkManager      *self,
	const LfTalkTopic  *topic,
	LfTalkTone          tone,
	GError            **error
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *answer = NULL;
	LfHookBus *hooks;
	const gchar *changed;

	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);
	g_return_val_if_fail(topic != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (self->npc == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "lf_talk_manager_ask: not talking to anyone");
		return NULL;
	}
	if (topic->question == LF_TALK_QUESTION_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "\"%s\" is not a question",
		            topic->caption != NULL ? topic->caption : "");
		return NULL;
	}

	/* the subject, the opening words, the reaction for this tone */
	set_subject(self, topic, tone);
	update_reaction_level(self, topic->question, tone);
	switch (topic->question) {
	case LF_TALK_QUESTION_NEWS:
		answer = answer_news(self);
		break;
	case LF_TALK_QUESTION_WHERE_AM_I:
		answer = answer_where_am_i(self);
		break;
	case LF_TALK_QUESTION_LOCAL_BUILDING:
	case LF_TALK_QUESTION_PERSON:
	case LF_TALK_QUESTION_THING:
		answer = answer_where_is(self, topic);
		break;
	case LF_TALK_QUESTION_REGIONAL:
		answer = answer_regional(self, topic);
		break;
	case LF_TALK_QUESTION_ORGANIZATION:
	case LF_TALK_QUESTION_QUEST_LOCATION:
	case LF_TALK_QUESTION_QUEST_PERSON:
	case LF_TALK_QUESTION_QUEST_ITEM:
		answer = answer_tell_me_about(self, topic);
		break;
	case LF_TALK_QUESTION_WORK:
		answer = answer_work(self);
		break;
	case LF_TALK_QUESTION_NONE:
	default:
		answer = g_strdup(TALK_RESOLVING_ERROR);
		break;
	}
	self->questions_asked++;

	/* topic-asked: a handler may replace the answer */
	hooks = self->session != NULL ? lf_session_get_hooks(self->session) : NULL;
	if (hooks != NULL && lf_hook_bus_get_handler_count(hooks, LF_HOOK_TOPIC_ASKED) > 0) {
		event = lf_hook_event_new(LF_HOOK_TOPIC_ASKED);
		lf_hook_event_set_subject(event, G_OBJECT(self->npc));
		lf_hook_event_set_string(event, "question", lf_enum_to_nick(LF_TYPE_TALK_QUESTION, (gint)topic->question));
		lf_hook_event_set_string(event, "caption", topic->caption);
		lf_hook_event_set_string(event, "tone", lf_enum_to_nick(LF_TYPE_TALK_TONE, (gint)tone));
		lf_hook_event_set_string(event, "answer", answer);
		lf_hook_event_set_int(event, "load-id", (gint64)lf_npc_get_load_id(self->npc));
		lf_hook_event_set_int(event, "quest-uid", (gint64)topic->quest_uid);
		lf_hook_bus_emit(hooks, event);
		changed = lf_hook_event_get_string(event, "answer");
		if (changed != NULL && g_strcmp0(changed, answer) != 0) {
			g_free(answer);
			answer = g_strdup(changed);
		}
	}
	return (gchar *)g_steal_pointer(&answer);
}

/* ------------------------------------------------------------------ */
/* The conversation's macros (LfMacroContext)                           */

/* %1com: GetPCGreetingOrFollowUpText, once per question */
static gchar *
opening_words(LfTalkManager *self)
{
	if (self->opening != NULL)
		return g_strdup(self->opening);
	if (self->questions_asked == 0) {
		g_free(self->greeting_name);
		self->greeting_name = self->reaction <= 0
		                      ? expand_record(self, (guint)(LF_TALK_TEXT_PC_GREETING_NAME + tone_index(self->tone)))
		                      : g_strdup(self->npc != NULL ? lf_npc_get_name(self->npc) : "");
		self->opening = expand_record(self, (guint)(LF_TALK_TEXT_PC_GREETING + tone_index(self->tone)));
		g_clear_pointer(&self->greeting_name, g_free);
	} else {
		self->opening = expand_record(self, (guint)(LF_TALK_TEXT_PC_FOLLOW_UP + tone_index(self->tone)));
	}
	return g_strdup(self->opening);
}

/* the work questor's pronouns (TalkManagerDataSource, male by default) */
static gchar *
questor_pronoun(
	LfTalkManager *self,
	const gchar   *macro
){
	LfMobileGender gender;
	gint which;
	gboolean capital;

	gender = self->work_questor != NULL ? lf_npc_get_gender(self->work_questor) : LF_MOBILE_GENDER_MALE;
	capital = macro[1] == 'G';
	if (strcmp(macro + 2, "2self") == 0)
		which = 5;
	else if (macro[2] >= '1' && macro[2] <= '4')
		which = macro[2] - '0';
	else if (macro[2] == '\0')
		which = 1;
	else
		return NULL;
	return capital ? lf_talk_capitalize(lf_talk_pronoun(gender, which))
	               : g_strdup(lf_talk_pronoun(gender, which));
}

gchar *
lf_talk_manager_resolve_macro(
	LfTalkManager *self,
	const gchar   *macro
){
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);
	g_return_val_if_fail(macro != NULL, NULL);

	if (strcmp(macro, "%n") == 0 || strcmp(macro, "%nam") == 0)
		return self->greeting_name != NULL ? g_strdup(self->greeting_name) : NULL;
	if (strcmp(macro, "%1com") == 0)
		return self->npc != NULL ? opening_words(self) : NULL;
	/* the closing words of a question: classic's are unknown and DFU has
	 * none, so they are empty (lf_talk_manager_get_question() tidies
	 * the space left before the punctuation) */
	if (strcmp(macro, "%2com") == 0)
		return self->npc != NULL ? g_strdup("") : NULL;
	if (strcmp(macro, "%di") == 0)
		return subject_direction(self);
	if (strcmp(macro, "%hnt") == 0 || strcmp(macro, "%hnt2") == 0)
		return dialog_hint(self);
	if (strcmp(macro, "%key") == 0) {
		if (self->key_type == KEY_WORK)
			return expand_record(self, LF_TALK_TEXT_WORK_CAPTION);
		return g_strdup(self->key_subject != NULL ? self->key_subject : "");
	}
	if (strcmp(macro, "%loc") == 0) {
		if (self->mark_on_map && self->key_building != LF_BUILDING_KEY_NONE && talk_buildings(self) != NULL)
			lf_building_directory_mark_discovered(talk_buildings(self), self->key_building);
		return g_strdup(self->key_subject != NULL ? self->key_subject : "");
	}
	if (strcmp(macro, "%fa") == 0 || strcmp(macro, "%fea") == 0)
		return g_strdup(self->ally_faction_name != NULL ? self->ally_faction_name : "");
	if (strcmp(macro, "%fe") == 0 || strcmp(macro, "%fae") == 0)
		return g_strdup(self->enemy_faction_name != NULL ? self->enemy_faction_name : "");
	if (strcmp(macro, "%fnpc") == 0)
		return g_strdup(self->npc_faction_name != NULL ? self->npc_faction_name : faction_name(self, self->faction_id));
	if (strcmp(macro, "%fpc") == 0)
		return g_strdup(self->pc_faction_name != NULL ? self->pc_faction_name : "");
	if (strcmp(macro, "%fpa") == 0) {
		/* a holy order's member names the order's god (DFU GetFactionName) */
		if (self->guild_group == GUILD_GROUP_HOLY_ORDER)
			return g_strdup(faction_name(self, self->faction_id));
		return g_strdup(self->pc_faction_name != NULL ? self->pc_faction_name : "");
	}
	if (strcmp(macro, "%fcn") == 0)
		return g_strdup(self->regional_location != NULL ? self->regional_location : "");
	if (strcmp(macro, "%pqn") == 0)
		return self->work_questor != NULL ? g_strdup(lf_npc_get_name(self->work_questor)) : NULL;
	if (strcmp(macro, "%pqp") == 0)
		return self->work_building != NULL ? g_strdup(self->work_building) : NULL;
	if ((macro[1] == 'g' || macro[1] == 'G') && macro[2] != 'i' && macro[2] != 'o' && macro[2] != 'd' &&
	    macro[2] != 't')
		return questor_pronoun(self, macro);
	if (strcmp(macro, "%oth") == 0 && self->race_faction >= 0 && talk_macros(self) != NULL) {
		g_autofree gchar *raw = NULL;

		raw = lf_macros_get_record_text(talk_macros(self), (guint)(LF_TALK_TEXT_OATH_BASE + self->race_faction));
		return raw != NULL ? lf_macros_expand(talk_macros(self), raw, NULL) : NULL;
	}
	return NULL;
}

static gchar *
context_resolve(
	LfMacroContext *context,
	const gchar    *macro
){
	return lf_talk_manager_resolve_macro(LF_TALK_MANAGER(context), macro);
}

static void
lf_talk_manager_context_init(LfMacroContextInterface *iface)
{
	iface->resolve = context_resolve;
}

/* ------------------------------------------------------------------ */
/* Quest topics, work, reset, saves                                     */

void
lf_talk_manager_add_quest_topic(
	LfTalkManager      *self,
	guint64             uid,
	LfTalkQuestion      question,
	const gchar        *key,
	const gchar        *caption,
	const gchar *const *answers
){
	QuestTopic *entry;
	guint i;

	g_return_if_fail(LF_IS_TALK_MANAGER(self));
	g_return_if_fail(question == LF_TALK_QUESTION_QUEST_LOCATION || question == LF_TALK_QUESTION_QUEST_PERSON ||
	                 question == LF_TALK_QUESTION_QUEST_ITEM);
	g_return_if_fail(key != NULL);
	g_return_if_fail(caption != NULL);

	/* a second "add dialog" for the same resource replaces it */
	for (i = 0; i < self->quest_topics->len; i++) {
		entry = (QuestTopic *)g_ptr_array_index(self->quest_topics, i);
		if (entry->topic->quest_uid == uid && g_strcmp0(entry->topic->key, key) == 0) {
			g_ptr_array_remove_index(self->quest_topics, i);
			break;
		}
	}
	entry = g_new0(QuestTopic, 1);
	entry->topic = lf_talk_topic_new(question, caption);
	entry->topic->key = g_strdup(key);
	entry->topic->quest_uid = uid;
	entry->answers = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; answers != NULL && answers[i] != NULL; i++)
		g_ptr_array_add(entry->answers, g_strdup(answers[i]));
	g_ptr_array_add(self->quest_topics, entry);
}

guint
lf_talk_manager_remove_quest_topics(
	LfTalkManager *self,
	guint64        uid
){
	guint removed;
	guint i;

	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), 0);

	removed = 0;
	for (i = self->quest_topics->len; i > 0; i--) {
		const QuestTopic *entry;

		entry = (const QuestTopic *)g_ptr_array_index(self->quest_topics, i - 1);
		if (entry->topic->quest_uid == uid) {
			g_ptr_array_remove_index(self->quest_topics, i - 1);
			removed++;
		}
	}
	lf_rumor_mill_remove_quest(self->rumors, uid);
	return removed;
}

LfNpc *
lf_talk_manager_get_work_questor(LfTalkManager *self)
{
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);

	return self->work_questor;
}

const gchar *
lf_talk_manager_get_work_quest(LfTalkManager *self)
{
	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);

	return self->work_quest;
}

/*
 * lf_talk_manager_take_work:
 * The clicked static talker of the work questor's building stands in
 * for the questor (DFU places the work questor on a person of the
 * building); the work is then given away.
 */
gboolean
lf_talk_manager_take_work(
	LfTalkManager *self,
	LfNpc         *npc
){
	guint64 uid;

	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);

	if (self->work_questor == NULL || self->work_quest == NULL)
		return FALSE;
	if (lf_npc_get_kind(npc) != LF_NPC_KIND_STATIC || lf_npc_get_service(npc) != LF_NPC_SERVICE_TALK ||
	    lf_npc_get_quest_person(npc, &uid, NULL))
		return FALSE;
	if (lf_npc_get_building_key(npc) == LF_BUILDING_KEY_NONE ||
	    lf_npc_get_building_key(npc) != lf_npc_get_building_key(self->work_questor))
		return FALSE;
	clear_work(self);
	return TRUE;
}

void
lf_talk_manager_reset(LfTalkManager *self)
{
	g_return_if_fail(LF_IS_TALK_MANAGER(self));

	clear_conversation(self);
	clear_work(self);
	g_ptr_array_set_size(self->quest_topics, 0);
	lf_rumor_mill_clear(self->rumors);
	self->rejected_valid = FALSE;
	self->seeded = FALSE;
}

#define TOPIC_TUPLE "(tissas)"

GVariant *
lf_talk_manager_save_state(LfTalkManager *self)
{
	g_autoptr(GVariant) rumors = NULL;
	GVariantBuilder builder;
	GVariantBuilder list;
	guint i;

	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), NULL);

	g_variant_builder_init(&list, G_VARIANT_TYPE("a" TOPIC_TUPLE));
	for (i = 0; i < self->quest_topics->len; i++) {
		const QuestTopic *entry;
		GVariantBuilder answers;
		guint j;

		entry = (const QuestTopic *)g_ptr_array_index(self->quest_topics, i);
		g_variant_builder_init(&answers, G_VARIANT_TYPE_STRING_ARRAY);
		for (j = 0; j < entry->answers->len; j++)
			g_variant_builder_add(&answers, "s", (const gchar *)g_ptr_array_index(entry->answers, j));
		g_variant_builder_add(&list, TOPIC_TUPLE, entry->topic->quest_uid, (gint)entry->topic->question,
		                      entry->topic->key, entry->topic->caption, &answers);
	}
	rumors = lf_rumor_mill_save_state(self->rumors);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_TALK_MANAGER_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "topics", g_variant_builder_end(&list));
	g_variant_builder_add(&builder, "{sv}", "rumors", rumors);
	g_variant_builder_add(&builder, "{sv}", "seeded", g_variant_new_boolean(self->seeded));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * lf_talk_manager_restore_state:
 * The topics are staged; the mill restores its own section; any error
 * leaves a reset manager.
 */
gboolean
lf_talk_manager_restore_state(
	LfTalkManager  *self,
	GVariant       *state,
	GError        **error
){
	g_autoptr(GVariant) topics = NULL;
	g_autoptr(GVariant) rumors = NULL;
	g_autoptr(GPtrArray) staged = NULL;
	GVariantIter iter;
	GVariantIter *answers;
	guint32 version;
	guint64 uid;
	gint question;
	gchar *key;
	gchar *caption;
	gboolean seeded;

	g_return_val_if_fail(LF_IS_TALK_MANAGER(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		lf_talk_manager_reset(self);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf_talk_manager_restore_state: state is not a{sv}");
		return FALSE;
	}
	if (!g_variant_lookup(state, "version", "u", &version) || version != LF_TALK_MANAGER_STATE_VERSION) {
		lf_talk_manager_reset(self);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "talk: unsupported state version");
		return FALSE;
	}
	staged = g_ptr_array_new_with_free_func(quest_topic_free);
	topics = g_variant_lookup_value(state, "topics", G_VARIANT_TYPE("a" TOPIC_TUPLE));
	if (topics != NULL) {
		g_variant_iter_init(&iter, topics);
		while (g_variant_iter_next(&iter, TOPIC_TUPLE, &uid, &question, &key, &caption, &answers)) {
			QuestTopic *entry;
			gchar *answer;

			if (question != LF_TALK_QUESTION_QUEST_LOCATION && question != LF_TALK_QUESTION_QUEST_PERSON &&
			    question != LF_TALK_QUESTION_QUEST_ITEM) {
				g_free(key);
				g_free(caption);
				g_variant_iter_free(answers);
				lf_talk_manager_reset(self);
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "talk: bad quest topic %d", question);
				return FALSE;
			}
			entry = g_new0(QuestTopic, 1);
			entry->topic = lf_talk_topic_new((LfTalkQuestion)question, caption);
			entry->topic->key = key;
			entry->topic->quest_uid = uid;
			entry->answers = g_ptr_array_new_with_free_func(g_free);
			while (g_variant_iter_next(answers, "s", &answer))
				g_ptr_array_add(entry->answers, answer);
			g_variant_iter_free(answers);
			g_free(caption);
			g_ptr_array_add(staged, entry);
		}
	}
	rumors = g_variant_lookup_value(state, "rumors", G_VARIANT_TYPE_VARDICT);
	lf_talk_manager_reset(self);
	if (rumors != NULL && !lf_rumor_mill_restore_state(self->rumors, rumors, error)) {
		lf_talk_manager_reset(self);
		return FALSE;
	}
	g_ptr_array_unref(self->quest_topics);
	self->quest_topics = (GPtrArray *)g_steal_pointer(&staged);
	if (g_variant_lookup(state, "seeded", "b", &seeded))
		self->seeded = seeded;
	return TRUE;
}

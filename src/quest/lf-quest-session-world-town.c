/*
 * lf-quest-session-world-town.c - quest persons, talk events and offers in towns
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The town half of LfQuestSessionWorld (lf-quest-session-world.h):
 *
 *   - clicks on people (%LF_HOOK_NPC_CLICKED): a quest's Person takes the
 *     click (lf_quest_machine_click(), the default talk is skipped),
 *     every individual's faction reaches "when NPC is available"
 *     (lf_quest_machine_npc_clicked()), and the person is remembered as
 *     the questor a quest started now binds to;
 *   - quest offers: the guild of the person's faction (or of the hall
 *     they stand in) with the player's membership, rank and reputation,
 *     or the person's social group (#LfQuestLists), prepared bound,
 *     started on acceptance with the person as the Questor resource and
 *     the guild's faction as the quest's faction.
 *
 * Ports Daggerfall Unity's PlayerActivate.StaticNPCClick quest part,
 * QuestResourceBehaviour.DoClick, Person.SetupQuestorNPC and the offer
 * flow of DaggerfallGuildServicePopupWindow / DaggerfallQuestOfferWindow
 * (QuestListsManager.GetGuildQuest / GetSocialQuest); MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop.
 */

#include "librefall.h"
#include "quest/lf-quest-session-world-private.h"

#define HOOK_OWNER "quest-session-world"

/* Daggerfall Unity's Temple.Divines: the faction ids of the divines */
static const gint divines[] = { 21, 22, 24, 26, 27, 29, 33, 35 };

/*
 * on_npc_clicked:
 * Grab and talk clicks only (info names the person, steal is the crime
 * system's).  The person is LastNPCClicked; a quest person's click is
 * recorded in its run and consumed when the run took it.
 */
static gboolean
on_npc_clicked(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestSessionWorld *self;
	GObject *subject;
	const gchar *mode;

	self = LF_QUEST_SESSION_WORLD(user_data);
	subject = lf_hook_event_get_subject(event);
	mode = lf_hook_event_get_string(event, "mode");
	if (subject == NULL || !LF_IS_NPC(subject))
		return FALSE;
	if (g_strcmp0(mode, "info") == 0 || g_strcmp0(mode, "steal") == 0)
		return FALSE;
	return lf_quest_session_world_npc_clicked(self, LF_NPC(subject));
}

void
lf_qsw_town_connect(LfQuestSessionWorld *self)
{
	if (self->session == NULL || self->npc_handler != 0)
		return;
	self->npc_handler = lf_hook_bus_connect_full(lf_session_get_hooks(self->session),
	                                             LF_HOOK_NPC_CLICKED, HOOK_OWNER, on_npc_clicked,
	                                             self, NULL, 0);
}

void
lf_qsw_town_disconnect(LfQuestSessionWorld *self)
{
	if (self->session != NULL && self->npc_handler != 0)
		lf_hook_bus_disconnect(lf_session_get_hooks(self->session), self->npc_handler);
	self->npc_handler = 0;
}

void
lf_qsw_clear_offer(LfQuestSessionWorld *self)
{
	if (self->offer_uid != 0 && self->machine != NULL)
		lf_quest_machine_discard_quest(self->machine, self->offer_uid);
	self->offer_uid = 0;
	g_clear_pointer(&self->offer_name, g_free);
}

/* TRUE when @faction_id is an individual of FACTION.TXT (a ruler, Nulfaga) */
static gboolean
is_individual(
	LfQuestSessionWorld *self,
	gint                 faction_id
){
	const LfFactionData *faction;

	if (faction_id <= 0)
		return FALSE;
	faction = lf_qsw_faction(self, faction_id);
	return faction != NULL && faction->type == (gint)LF_FACTION_TYPE_INDIVIDUAL;
}

/*
 * click_individuals:
 * Daggerfall Unity QuestResourceBehaviour.ClickAllIndividualNPCs (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop): a person of
 * the world whose faction is an individual (a ruler at court, built
 * from the layout's flats, which no quest created) is every running
 * quest's Person of that individual, so the click reaches each of
 * them.  This is how the story quests' "clicked" and "toting ... and
 * P clicked" conditions see the rulers at home.  The NPC's own quest
 * person (when it has one) was clicked by the caller already.
 */
static gboolean
click_individuals(
	LfQuestSessionWorld *self,
	LfNpc               *npc
){
	guint64 own_uid;
	guint own_resource;
	gboolean has_own;
	gboolean matched;
	gint faction_id;
	guint i;

	faction_id = lf_npc_get_faction_id(npc);
	if (!is_individual(self, faction_id))
		return FALSE;
	has_own = lf_npc_get_quest_person(npc, &own_uid, &own_resource);
	matched = FALSE;
	for (i = 0; i < self->persons->len; i++) {
		LfQswPerson *person;

		person = (LfQswPerson *)g_ptr_array_index(self->persons, i);
		if (lf_npc_get_faction_id(person->npc) != faction_id ||
		    lf_quest_machine_get_status(self->machine, person->uid) != LF_QUEST_STATUS_ACTIVE)
			continue;
		if (has_own && own_uid == person->uid && own_resource == person->resource)
			continue;
		if (lf_quest_machine_click(self->machine, person->uid, person->resource))
			matched = TRUE;
	}
	return matched;
}

/*
 * lf_quest_session_world_npc_clicked:
 * QuestResourceBehaviour.DoClick: the person's run records the click;
 * a muted or destroyed person ignores it (the machine says so) and the
 * talk goes on.  Every click also feeds "when NPC is available" with the
 * person's faction.
 */
gboolean
lf_quest_session_world_npc_clicked(
	LfQuestSessionWorld *self,
	LfNpc               *npc
){
	guint64 uid;
	guint resource;
	gboolean taken;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);

	if (npc != self->last_clicked) {
		g_clear_object(&self->last_clicked);
		self->last_clicked = (LfNpc *)g_object_ref(npc);
	}
	if (self->machine == NULL)
		return FALSE;
	taken = FALSE;
	if (lf_npc_get_quest_person(npc, &uid, &resource) &&
	    lf_quest_machine_get_status(self->machine, uid) == LF_QUEST_STATUS_ACTIVE)
		taken = lf_quest_machine_click(self->machine, uid, resource);
	if (click_individuals(self, npc))
		taken = TRUE;
	if (lf_npc_get_faction_id(npc) > 0)
		lf_quest_machine_npc_clicked(self->machine, lf_npc_get_faction_id(npc));
	return taken;
}

LfNpc *
lf_quest_session_world_get_person(
	LfQuestSessionWorld *self,
	guint64              uid,
	guint                resource
){
	LfQswPerson *person;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), NULL);

	person = lf_qsw_find_person(self, uid, resource);
	return person != NULL ? person->npc : NULL;
}

/* Temple.GetDivine: the hall's faction when it is a divine, else its parent */
static gint
divine_of(
	LfQuestSessionWorld *self,
	gint                 faction_id
){
	const LfFactionData *data;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(divines); i++) {
		if (divines[i] == faction_id)
			return faction_id;
	}
	data = lf_qsw_faction(self, faction_id);
	if (data == NULL)
		return -1;
	for (i = 0; i < G_N_ELEMENTS(divines); i++) {
		if (divines[i] == data->parent)
			return data->parent;
	}
	return -1;
}

/* who offers: the guild a person serves and the player's standing in it */
typedef struct {
	const LfFactionData *person;     /* the person's faction, or NULL */
	LfGuildGroup         group;      /* LF_GUILD_GROUP_NONE: no guild */
	gint                 faction;    /* the guild's faction */
	gboolean             member;
	gint                 rank;
	gint                 reputation;
	gint                 divine;     /* temples: the hall's divine, else -1 */
} Offerer;

/*
 * offerer:
 * The guild: the hall's when the person stands in a guild hall or a
 * temple (DFU uses the building's faction), else the person's own;
 * regions are not guilds.
 */
static void
offerer(
	LfQuestSessionWorld *self,
	LfNpc               *questor,
	Offerer             *out
){
	const LfFactionData *hall;
	LfGuildManager *guilds;

	out->person = lf_qsw_faction(self, lf_npc_get_faction_id(questor));
	out->group = LF_GUILD_GROUP_NONE;
	out->faction = 0;
	out->member = FALSE;
	out->rank = 0;
	out->reputation = 0;
	out->divine = -1;
	hall = lf_qsw_faction(self, lf_qsw_building_faction(self, lf_npc_get_building_key(questor)));
	if (hall != NULL && hall->ggroup >= 0 && hall->ggroup != (gint)LF_GUILD_GROUP_REGION) {
		out->group = (LfGuildGroup)hall->ggroup;
		out->faction = hall->id;
	} else if (out->person != NULL && out->person->ggroup >= 0 &&
	           out->person->ggroup != (gint)LF_GUILD_GROUP_REGION) {
		out->group = (LfGuildGroup)out->person->ggroup;
		out->faction = out->person->id;
	}
	if (out->group == LF_GUILD_GROUP_NONE)
		return;
	guilds = lf_session_get_guilds(self->session);
	out->member = guilds != NULL && lf_guild_manager_is_member(guilds, out->faction);
	out->rank = out->member ? MAX(lf_guild_manager_get_rank(guilds, out->faction), 0) : 0;
	out->reputation = lf_qsw_get_reputation(self, out->faction);
	if (out->group == LF_GUILD_GROUP_HOLY_ORDER)
		out->divine = divine_of(self, out->faction);
}

/*
 * lf_quest_session_world_get_offer:
 * The guild the person serves offers a guild quest for the player's
 * membership, rank and reputation; anyone else (and the Thieves Guild's
 * general populace) offers a quest of their social group for the
 * player's level and standing.
 */
gchar *
lf_quest_session_world_get_offer(
	LfQuestSessionWorld  *self,
	LfNpc                *questor,
	GError              **error
){
	LfQuestLists *lists;
	const gchar *name;
	Offerer who;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), NULL);
	g_return_val_if_fail(LF_IS_NPC(questor), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	lists = self->session != NULL ? lf_session_get_quest_lists(self->session) : NULL;
	if (lists == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there are no quests to offer");
		return NULL;
	}
	offerer(self, questor, &who);
	name = NULL;
	if (who.group != LF_GUILD_GROUP_NONE)
		name = lf_quest_lists_pick_guild_quest_ranked(lists, lf_qsw_random(self),
		                                             who.group, who.member, who.rank,
		                                             who.reputation, who.divine);
	if (name == NULL && who.person != NULL && who.person->sgroup >= 0 &&
	    who.person->sgroup < LF_SOCIAL_GROUP_COUNT &&
	    (who.group == LF_GUILD_GROUP_NONE || who.group == LF_GUILD_GROUP_GENERAL_POPULACE)) {
		LfFactionTable *table;
		gint reputation;
		gint level;

		table = lf_session_get_factions(self->session);
		reputation = table != NULL ? lf_faction_table_get_social_reputation(table, who.person->sgroup)
		                           : 0;
		level = lf_session_get_player(self->session) != NULL
		        ? lf_entity_get_level(LF_ENTITY(lf_session_get_player(self->session))) : 1;
		name = lf_quest_lists_pick_social_quest_leveled(lists, lf_qsw_random(self),
		                                               who.person->sgroup, reputation, level);
	}
	if (name == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no work for you",
		            lf_npc_get_name(questor) != NULL ? lf_npc_get_name(questor) : "this person");
		return NULL;
	}
	return g_strdup(name);
}

/*
 * lf_quest_session_world_list_offers:
 * GetGuildQuestPool for the person's guild (the guild quest list box);
 * empty for people who serve no guild.
 */
gchar **
lf_quest_session_world_list_offers(
	LfQuestSessionWorld *self,
	LfNpc               *questor
){
	g_autoptr(GPtrArray) pool = NULL;
	GPtrArray *names;
	LfQuestLists *lists;
	Offerer who;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), NULL);
	g_return_val_if_fail(LF_IS_NPC(questor), NULL);

	names = g_ptr_array_new();
	lists = self->session != NULL ? lf_session_get_quest_lists(self->session) : NULL;
	if (lists != NULL) {
		offerer(self, questor, &who);
		if (who.group != LF_GUILD_GROUP_NONE)
			pool = lf_quest_lists_get_guild_quests_ranked(lists, who.group, who.member, who.rank,
			                                              who.reputation, who.divine);
	}
	for (i = 0; pool != NULL && i < pool->len; i++)
		g_ptr_array_add(names, g_strdup(((const LfQuestListEntry *)g_ptr_array_index(pool, i))->name));
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free(names, FALSE);
}

/* the guild faction an offered quest's reputation goes to */
static gint
offer_faction(
	LfQuestSessionWorld *self,
	LfNpc               *questor
){
	const LfFactionData *hall;
	gint hall_faction;

	hall_faction = lf_qsw_building_faction(self, lf_npc_get_building_key(questor));
	hall = lf_qsw_faction(self, hall_faction);
	if (hall != NULL && hall->ggroup >= 0 && hall->ggroup != (gint)LF_GUILD_GROUP_REGION)
		return hall->id;
	return lf_npc_get_faction_id(questor);
}

guint64
lf_quest_session_world_prepare_offer(
	LfQuestSessionWorld  *self,
	const gchar          *name,
	LfNpc                *questor,
	GError              **error
){
	LfQuestLibrary *library;
	g_autoptr(LfQuest) quest = NULL;
	guint64 uid;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), 0);
	g_return_val_if_fail(name != NULL, 0);
	g_return_val_if_fail(LF_IS_NPC(questor), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	lf_qsw_clear_offer(self);
	library = self->session != NULL ? lf_session_get_quest_library(self->session) : NULL;
	if (library == NULL || self->machine == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there are no quests to offer");
		return 0;
	}
	quest = lf_quest_library_load(library, name, error);
	if (quest == NULL)
		return 0;
	lf_quest_set_faction_id(quest, offer_faction(self, questor));

	/* Person.SetupQuestorNPC binds the Questor to this person */
	g_set_object(&self->questor, questor);
	uid = lf_quest_machine_prepare_quest(self->machine, quest, error);
	g_clear_object(&self->questor);
	if (uid == 0)
		return 0;
	self->offer_uid = uid;
	self->offer_name = g_strdup(name);
	return uid;
}

gboolean
lf_quest_session_world_refuse_offer(LfQuestSessionWorld *self)
{
	gboolean waiting;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), FALSE);

	waiting = self->offer_uid != 0;
	lf_qsw_clear_offer(self);
	return waiting;
}

/*
 * lf_quest_session_world_accept_offer:
 * Starts the prepared offer of @name (or prepares and starts it), keeps
 * the guild's faction for the quest's reputation across saves and
 * records a one-time quest as taken.
 */
guint64
lf_quest_session_world_accept_offer(
	LfQuestSessionWorld  *self,
	const gchar          *name,
	LfNpc                *questor,
	GError              **error
){
	guint64 uid;
	gint64 *key;
	LfQuest *quest;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), 0);
	g_return_val_if_fail(name != NULL, 0);
	g_return_val_if_fail(LF_IS_NPC(questor), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	if (self->offer_uid == 0 || g_ascii_strcasecmp(self->offer_name, name) != 0) {
		if (lf_quest_session_world_prepare_offer(self, name, questor, error) == 0)
			return 0;
	}
	uid = self->offer_uid;
	self->offer_uid = 0;
	g_clear_pointer(&self->offer_name, g_free);
	if (!lf_quest_machine_release_quest(self->machine, uid)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the offer of %s is gone", name);
		return 0;
	}
	quest = lf_quest_machine_get_quest(self->machine, uid);
	if (quest != NULL && lf_quest_get_faction_id(quest) > 0) {
		key = g_new(gint64, 1);
		*key = (gint64)uid;
		g_hash_table_insert(self->quest_factions, key,
		                    GINT_TO_POINTER(lf_quest_get_faction_id(quest)));
	}
	if (lf_session_get_quest_lists(self->session) != NULL)
		lf_quest_lists_mark_accepted(lf_session_get_quest_lists(self->session), name);
	return uid;
}

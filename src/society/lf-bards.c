/*
 * lf-bards.c - performing, and a singers' membership on the guild save
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.5). Re-derived. Our pay, our jobs, the game's unused song.
 * There is no new guild kind: an unknown faction id still does not
 * round-trip, and membership is the optional "bards-rank" key.
 */

#include "librefall.h"

#define BARDS_DATA_KEY "lf-bards"
#define BARDS_TABLE    "bards-quests"

typedef struct {
	const gchar *id;
	const gchar *title_path;
	const gchar *line_path;
	const gchar *title;
	const gchar *line;
} BardJob;

static const BardJob JOBS[] = {
	{ "laneballad", "laneballad/title", "laneballad/line",
	  "A Lane Ballad", "Sing in the lane until the crowd thins." },
	{ "hallrequest", "hallrequest/title", "hallrequest/line",
	  "A Hall Request", "Carry a tune to the hall and bring back their answer." },
	{ "streetverse", "streetverse/title", "streetverse/line",
	  "A Street Verse", "Speak a verse on the corner and note who stays." }
};

struct _LfBards {
	GObject    parent_instance;

	LfSession *session; /* weak */
};

G_DEFINE_FINAL_TYPE(LfBards, lf_bards, G_TYPE_OBJECT)

static gboolean
option_on(LfBards *self)
{
	gboolean on;

	if (self->session == NULL || lf_session_get_config(self->session) == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(lf_session_get_config(self->session), "guilds-bards", &on, NULL);
	return on;
}

static gchar *
table_text(
	const gchar *path,
	const gchar *fallback
){
	gchar *text;

	text = lf_tables_lookup_string(lf_tables_get_default(), BARDS_TABLE, path);
	if (text == NULL || text[0] == '\0') {
		g_free(text);
		return g_strdup(fallback);
	}
	return text;
}

static guint64
start_job(
	LfSession   *session,
	const BardJob *job,
	GError     **error
){
	g_autoptr(LfQuest) quest = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *line = NULL;
	const gchar *lines[2];
	LfQuestMachine *machine;

	machine = lf_session_get_quest_machine(session);
	if (machine == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "bards: there is no quest machine");
		return 0;
	}
	title = table_text(job->title_path, job->title);
	line = table_text(job->line_path, job->line);
	lines[0] = line;
	lines[1] = NULL;
	quest = lf_quest_new(job->id, LF_QUEST_SOURCE_BUILDER);
	lf_quest_set_display_name(quest, title);
	lf_quest_add_message(quest, LF_QUEST_MSG_ID_QUEST_LOG_ENTRY, lines);
	if (lf_quest_add_task(quest, "startup", LF_QUEST_TASK_HEADLESS, -1, error) < 0)
		return 0;
	return lf_quest_machine_start_quest(machine, quest, error);
}

static void
lf_bards_dispose(GObject *object)
{
	LfBards *self;

	self = LF_BARDS(object);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_bards_parent_class)->dispose(object);
}

static void
lf_bards_class_init(LfBardsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_bards_dispose;
}

static void
lf_bards_init(LfBards *self)
{
	(void)self;
}

LfBards *
lf_bards_attach(LfSession *session)
{
	LfBards *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_bards_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfBards *)g_object_new(LF_TYPE_BARDS, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), BARDS_DATA_KEY, self, g_object_unref);
	return self;
}

LfBards *
lf_bards_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfBards *)g_object_get_data(G_OBJECT(session), BARDS_DATA_KEY);
}

gint
lf_bards_pay(
	gint roll,
	gint personality
){
	gint clamped;

	clamped = CLAMP(roll, 1, 100);
	if (personality < 0)
		personality = 0;
	return MAX(0, (personality + clamped) / 5);
}

gint
lf_bards_perform(
	LfBards  *self,
	gboolean  in_tavern,
	gint      roll,
	GError  **error
){
	LfEntity *player;
	LfMusic *music;
	gint personality;
	gint pay;

	g_return_val_if_fail(LF_IS_BARDS(self), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	if (!option_on(self))
		return 0;
	if (self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "bards: there is no session");
		return 0;
	}
	player = LF_ENTITY(lf_session_get_player(self->session));
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "bards: there is no player");
		return 0;
	}
	if (roll == 0)
		roll = lf_session_random_int_range(self->session, 1, 101);
	personality = lf_entity_get_attribute(player, LF_ATTRIBUTE_PERSONALITY);
	pay = lf_bards_pay(roll, personality);
	if (!in_tavern)
		pay = (pay * 3) / 4;
	lf_entity_set_gold(player, lf_entity_get_gold(player) + pay);
	music = lf_session_get_music(self->session);
	if (music != NULL)
		lf_music_play_song(music, LF_BARDS_SONG);
	return pay;
}

gboolean
lf_bards_join(
	LfBards  *self,
	GError  **error
){
	LfGuildManager *guilds;

	g_return_val_if_fail(LF_IS_BARDS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!option_on(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "bards: the guild is not open");
		return FALSE;
	}
	guilds = self->session != NULL ? lf_session_get_guilds(self->session) : NULL;
	if (guilds == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "bards: there is no guild list");
		return FALSE;
	}
	lf_guild_manager_set_bards_rank(guilds, 0);
	return TRUE;
}

gboolean
lf_bards_is_member(LfBards *self)
{
	LfGuildManager *guilds;

	g_return_val_if_fail(LF_IS_BARDS(self), FALSE);

	guilds = self->session != NULL ? lf_session_get_guilds(self->session) : NULL;
	if (guilds == NULL)
		return FALSE;
	return lf_guild_manager_get_bards_rank(guilds) >= 0;
}

guint64
lf_bards_offer_job(
	LfBards  *self,
	GError  **error
){
	LfQuestMachine *machine;
	guint i;

	g_return_val_if_fail(LF_IS_BARDS(self), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	if (!option_on(self) || !lf_bards_is_member(self) || self->session == NULL)
		return 0;
	machine = lf_session_get_quest_machine(self->session);
	if (machine == NULL)
		return 0;
	for (i = 0; i < G_N_ELEMENTS(JOBS); i++) {
		if (lf_quest_machine_find_quest(machine, JOBS[i].id) != 0)
			continue;
		return start_job(self->session, &JOBS[i], error);
	}
	return 0;
}

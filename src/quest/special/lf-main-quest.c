/*
 * lf-main-quest.c - the main quest's special systems and the endings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0) wrote the object, the ending and completion state
 * with its save section, %LF_HOOK_GAME_COMPLETED, "play video" on the
 * session's cinematics, the story quest names and the endings' global
 * variables; U7.1 (m7-mainquest) implemented the rest:
 *
 *   - the ending detection (lf_main_quest_play_video() marks the final
 *     quest's ending cinematic, lf_main_quest_update() completes the game
 *     when it finished);
 *   - "play song" on the music player (lf_main_quest_play_song());
 *   - the RDB "show text" actions of the story's people and their
 *     riddles (lf_main_quest_show_text(), lf_main_quest_answer());
 *   - the story dungeons, the special areas and the classic coding of
 *     the Mantellan Crux (data/tables/main-quest.yaml).
 *
 * Ported from Daggerfall Unity (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop): Game/Questing/QuestMachine.cs (IsProtectedQuest),
 * StreamingAssets/Tables/Quests-GlobalVars.txt (the ending variables
 * 11 .. 18), Game/Questing/Actions/PlayVideo.cs (the ANIM%04d.VID name),
 * Game/Questing/Actions/PlaySong.cs and SongFiles.cs with
 * Internal/DaggerfallSongPlayer.cs (EnumToFilename),
 * Internal/DaggerfallAction.cs (ShowText, ShowTextWithInput,
 * UserInputHandler, TYPE_11_TEXT_INDEX, TYPE_12_TEXT_INDEX),
 * Internal/DaggerfallDungeon.cs (IsMainStoryDungeon),
 * Game/PlayerEnterExit.cs (SpecialAreaCheck), Game/Questing/Place.cs
 * (the Mantellan Crux).  See docs/licenses.org.
 */

#include "librefall.h"

#include <string.h>

/* the owner tag of the main quest's hook handlers */
#define HOOK_OWNER "main-quest"

/* the table of the story's numbers */
#define TABLE "main-quest"

struct _LfMainQuest {
	GObject      parent_instance;

	LfSession   *session;          /* weak: the session owns us */
	LfHookBus   *hooks;            /* owned while connected */
	guint        action_handler;   /* action-triggered: show text */
	guint        load_handler;     /* load: the endings seen are resynced */

	LfEnding     ending;
	gboolean     completed;

	/* the ending detection */
	guint32      seen;             /* 1 << ending of the globals noticed */
	gboolean     sync_pending;     /* a load: seen follows the globals */
	LfEnding     pending;          /* set, cinematic not finished */
	gboolean     pending_has_video;
	guint        pending_video;    /* the cinematic's id, 0 consumed */
	gdouble      pending_wait;     /* seconds without a cinematic */

	gchar       *song;             /* the last quest song's record */

	/* "show text" actions */
	gchar      **text;             /* the last lines shown */
	gchar      **question;         /* a riddle waiting for an answer */
	gchar      **answers;          /* its accepted answers */
	guint64      question_object;  /* its action object */
};

G_DEFINE_FINAL_TYPE(LfMainQuest, lf_main_quest, G_TYPE_OBJECT)

enum {
	SIGNAL_COMPLETED,
	SIGNAL_TEXT_SHOWN,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* the global quest variable of each ending, by LfEnding value
 * (Quests-GlobalVars.txt: GothrydEnding 11, AkorithiEnding 14,
 * EadwyreEnding 17, GortwogEnding 13, KingOfWormsEnding 12,
 * UnderkingEnding 16, BrisiennaEnding 18) */
static const gint ending_globals[] = {
	-1,  /* none */
	11,  /* daggerfall */
	14,  /* sentinel */
	17,  /* wayrest */
	13,  /* orsinium */
	12,  /* king-of-worms */
	16,  /* underking */
	18   /* blades */
};

static void
clear_question(LfMainQuest *self)
{
	g_clear_pointer(&self->question, g_strfreev);
	g_clear_pointer(&self->answers, g_strfreev);
	self->question_object = 0;
}

static void
lf_main_quest_dispose(GObject *object)
{
	LfMainQuest *self;

	self = LF_MAIN_QUEST(object);
	lf_main_quest_detach(self);

	G_OBJECT_CLASS(lf_main_quest_parent_class)->dispose(object);
}

static void
lf_main_quest_finalize(GObject *object)
{
	LfMainQuest *self;

	self = LF_MAIN_QUEST(object);
	g_free(self->song);
	g_strfreev(self->text);
	clear_question(self);

	G_OBJECT_CLASS(lf_main_quest_parent_class)->finalize(object);
}

static void
lf_main_quest_class_init(LfMainQuestClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_main_quest_dispose;
	object_class->finalize = lf_main_quest_finalize;

	/*
	 * LfMainQuest::completed:
	 * The game was completed with an ending (after the hook).
	 */
	signals[SIGNAL_COMPLETED] = g_signal_new("completed", G_TYPE_FROM_CLASS(klass),
	                                         G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                         G_TYPE_NONE, 1, LF_TYPE_ENDING);

	/*
	 * LfMainQuest::text-shown:
	 * An RDB "show text" action showed lines; question: a riddle waits.
	 */
	signals[SIGNAL_TEXT_SHOWN] = g_signal_new("text-shown", G_TYPE_FROM_CLASS(klass),
	                                          G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                          G_TYPE_NONE, 2, G_TYPE_STRV, G_TYPE_BOOLEAN);
}

static void
lf_main_quest_init(LfMainQuest *self)
{
	self->ending = LF_ENDING_NONE;
	self->pending = LF_ENDING_NONE;
}

/* ------------------------------------------------------------------ */
/* the ending detection                                                */
/* ------------------------------------------------------------------ */

/* the session's quest machine, or NULL */
static LfQuestMachine *
machine_of(LfMainQuest *self)
{
	return self->session != NULL ? lf_session_get_quest_machine(self->session) : NULL;
}

/* the bits 1 << ending of the endings whose global is set now */
static guint32
endings_set(LfMainQuest *self)
{
	LfQuestMachine *machine;
	guint32 mask;
	guint i;

	machine = machine_of(self);
	if (machine == NULL)
		return 0;
	mask = 0;
	for (i = 1; i < G_N_ELEMENTS(ending_globals); i++) {
		if (lf_quest_machine_get_global(machine, (guint)ending_globals[i]))
			mask |= 1u << i;
	}
	return mask;
}

/* after a load the globals set in the save were seen before */
static void
sync_seen(LfMainQuest *self)
{
	if (!self->sync_pending || machine_of(self) == NULL)
		return;
	self->seen |= endings_set(self);
	self->sync_pending = FALSE;
}

/*
 * the first ending (in LfEnding order) whose global is set and was not
 * noticed yet; marks it noticed
 */
static LfEnding
take_new_ending(LfMainQuest *self)
{
	guint32 fresh;
	guint i;

	fresh = endings_set(self) & ~self->seen;
	for (i = 1; i < G_N_ELEMENTS(ending_globals); i++) {
		if ((fresh & (1u << i)) != 0) {
			self->seen |= 1u << i;
			return (LfEnding)i;
		}
	}
	return LF_ENDING_NONE;
}

/* an ending becomes the pending one, waiting for its cinematic */
static void
begin_pending(
	LfMainQuest *self,
	LfEnding     ending
){
	self->pending = ending;
	self->pending_has_video = FALSE;
	self->pending_video = 0;
	self->pending_wait = 0.0;
	g_message("main quest: the %s ending's global variable %d is set",
	          lf_enum_to_nick(LF_TYPE_ENDING, (gint)ending), lf_ending_get_global_var(ending));
}

/*
 * the active run whose quest has a global-var task on @global (the final
 * quest that sets the ending), or NULL
 */
static const gchar *
quest_of_global(
	LfMainQuest *self,
	gint         global
){
	LfQuestMachine *machine;
	g_autofree guint64 *uids = NULL;
	guint n_uids;
	guint i;

	machine = machine_of(self);
	if (machine == NULL)
		return NULL;
	uids = lf_quest_machine_get_quest_uids(machine, &n_uids);
	for (i = n_uids; i > 0; i--) {
		LfQuest *quest;
		guint t;

		quest = lf_quest_machine_get_quest(machine, uids[i - 1]);
		if (quest == NULL)
			continue;
		for (t = 0; t < lf_quest_get_task_count(quest); t++) {
			const LfQuestTask *task;

			task = lf_quest_get_task(quest, t);
			if (task != NULL && task->kind == LF_QUEST_TASK_GLOBAL_VAR && task->global_var == global)
				return lf_quest_get_name(quest);
		}
	}
	return NULL;
}

/* the pending ending is over: the game is completed */
static void
finish_pending(LfMainQuest *self)
{
	LfEnding ending;

	ending = self->pending;
	self->pending = LF_ENDING_NONE;
	self->pending_has_video = FALSE;
	self->pending_video = 0;
	self->pending_wait = 0.0;
	lf_main_quest_complete(self, ending);
}

/* ------------------------------------------------------------------ */
/* hooks                                                               */
/* ------------------------------------------------------------------ */

/*
 * action-triggered: the "show text" links of an action chain
 * (DaggerfallAction.Play calls ShowText / ShowTextWithInput) and the
 * "set global variable" links
 */
static gboolean
on_action_triggered(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMainQuest *self;
	g_autoptr(GError) error = NULL;
	const gchar *action;
	gboolean question;
	gint64 index;

	self = LF_MAIN_QUEST(user_data);
	action = lf_hook_event_get_string(event, "action");
	if (action == NULL)
		return FALSE;
	/* DaggerfallAction.SetGlobalVar (MIT License, Copyright (C) 2009-2023
	 * Daggerfall Workshop): a dungeon's action sets a quest global, as
	 * Lysandus' tomb sets "Lysandus satisfied" (43) for S0000022 */
	if (g_strcmp0(action, lf_enum_to_nick(LF_TYPE_ACTION_KIND, LF_ACTION_KIND_SET_GLOBAL_VAR)) == 0) {
		index = lf_hook_event_get_int(event, "magnitude", -1);
		if (self->session != NULL && lf_session_get_quest_machine(self->session) != NULL &&
		    index >= 0 && index < LF_QUEST_GLOBAL_VAR_COUNT)
			lf_quest_machine_set_global(lf_session_get_quest_machine(self->session), (guint)index, TRUE);
		return FALSE;
	}
	if (g_strcmp0(action, lf_enum_to_nick(LF_TYPE_ACTION_KIND, LF_ACTION_KIND_SHOW_TEXT)) == 0)
		question = FALSE;
	else if (g_strcmp0(action, lf_enum_to_nick(LF_TYPE_ACTION_KIND,
	                                           LF_ACTION_KIND_SHOW_TEXT_WITH_INPUT)) == 0)
		question = TRUE;
	else
		return FALSE;
	index = lf_hook_event_get_int(event, "index", -1);
	if (index < 0) {
		g_message("main quest: a %s action without a text index", action);
		return FALSE;
	}
	if (!lf_main_quest_show_text(self, (guint)index, question,
	                             (guint64)lf_hook_event_get_int(event, "load-id", 0), &error))
		g_message("main quest: %s %" G_GINT64_FORMAT ": %s", action, index, error->message);
	return FALSE;
}

/* load: the ending globals of the loaded game count as seen */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMainQuest *self;

	(void)event;
	self = LF_MAIN_QUEST(user_data);
	self->sync_pending = TRUE;
	clear_question(self);
	sync_seen(self);
	/* the machine may restore its globals after this handler */
	self->sync_pending = TRUE;
	return FALSE;
}

LfMainQuest *
lf_main_quest_new(LfSession *session)
{
	LfMainQuest *self;
	LfHookBus *hooks;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfMainQuest *)g_object_new(LF_TYPE_MAIN_QUEST, NULL);
	g_set_weak_pointer(&self->session, session);
	hooks = lf_session_get_hooks(session);
	if (hooks != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(hooks);
		self->action_handler = lf_hook_bus_connect_full(hooks, LF_HOOK_ACTION_TRIGGERED,
		                                                HOOK_OWNER, on_action_triggered,
		                                                self, NULL, 0);
		/* late: after the session's own load handlers */
		self->load_handler = lf_hook_bus_connect_full(hooks, LF_HOOK_LOAD, HOOK_OWNER, on_load,
		                                              self, NULL, 100);
	}
	return self;
}

void
lf_main_quest_detach(LfMainQuest *self)
{
	g_return_if_fail(LF_IS_MAIN_QUEST(self));

	if (self->hooks != NULL) {
		if (self->action_handler != 0)
			lf_hook_bus_disconnect(self->hooks, self->action_handler);
		if (self->load_handler != 0)
			lf_hook_bus_disconnect(self->hooks, self->load_handler);
		self->action_handler = 0;
		self->load_handler = 0;
		g_clear_object(&self->hooks);
	}
	g_clear_weak_pointer(&self->session);
}

/*
 * lf_main_quest_update:
 * A new ending global starts the wait; a pending ending finishes when
 * its cinematic left the queue (or, without one, after the grace time).
 */
void
lf_main_quest_update(
	LfMainQuest *self,
	gdouble      delta
){
	LfCinematics *cinematics;
	LfEnding fresh;

	g_return_if_fail(LF_IS_MAIN_QUEST(self));

	if (self->session == NULL)
		return;
	sync_seen(self);

	/* --- a global set outside a quest's video (or before it) --- */
	if (self->pending == LF_ENDING_NONE) {
		fresh = take_new_ending(self);
		if (fresh != LF_ENDING_NONE)
			begin_pending(self, fresh);
	}
	if (self->pending == LF_ENDING_NONE)
		return;

	/* --- the ending cinematic --- */
	cinematics = lf_session_get_cinematics(self->session);
	if (self->pending_has_video) {
		/* the final quest may queue more videos behind the ending's
		 * (S0000016 plays its "return" video in the same tick): the
		 * game is completed when the queue is empty */
		if (self->pending_video == 0 || cinematics == NULL ||
		    (lf_cinematics_get_names(cinematics, self->pending_video) == NULL &&
		     lf_cinematics_get_pending_count(cinematics) == 0))
			finish_pending(self);
		return;
	}
	self->pending_wait += MAX(delta, 0.0);
	if (self->pending_wait >= LF_MAIN_QUEST_ENDING_GRACE)
		finish_pending(self);
}

LfEnding
lf_main_quest_get_pending_ending(LfMainQuest *self)
{
	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), LF_ENDING_NONE);

	return self->pending;
}

void
lf_main_quest_reset(LfMainQuest *self)
{
	g_return_if_fail(LF_IS_MAIN_QUEST(self));

	self->ending = LF_ENDING_NONE;
	self->completed = FALSE;
	self->seen = 0;
	self->sync_pending = FALSE;
	self->pending = LF_ENDING_NONE;
	self->pending_has_video = FALSE;
	self->pending_video = 0;
	self->pending_wait = 0.0;
	g_clear_pointer(&self->song, g_free);
	g_clear_pointer(&self->text, g_strfreev);
	clear_question(self);
}

LfEnding
lf_main_quest_get_ending(LfMainQuest *self)
{
	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), LF_ENDING_NONE);

	return self->ending;
}

gboolean
lf_main_quest_is_completed(LfMainQuest *self)
{
	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), FALSE);

	return self->completed;
}

/*
 * lf_main_quest_complete:
 * The hook carries quests.after-ending so a mod or a script sees what
 * the presentation will do next.  A script's completion also marks the
 * ending's global as seen, so its global (set later) does not complete
 * the game a second time.
 */
void
lf_main_quest_complete(
	LfMainQuest *self,
	LfEnding     ending
){
	LfAfterEnding after;

	g_return_if_fail(LF_IS_MAIN_QUEST(self));
	g_return_if_fail(ending > LF_ENDING_NONE && ending <= LF_ENDING_BLADES);

	self->ending = ending;
	self->completed = TRUE;
	self->seen |= 1u << (guint)ending;
	if (self->pending == ending) {
		self->pending = LF_ENDING_NONE;
		self->pending_has_video = FALSE;
		self->pending_video = 0;
		self->pending_wait = 0.0;
	}

	after = LF_AFTER_ENDING_CONTINUE;
	if (self->session != NULL) {
		LfHookBus *hooks;

		g_object_get(lf_session_get_config(self->session), "quests-after-ending", &after, NULL);
		hooks = lf_session_get_hooks(self->session);
		if (hooks != NULL && lf_hook_bus_get_handler_count(hooks, LF_HOOK_GAME_COMPLETED) > 0) {
			g_autoptr(LfHookEvent) event = NULL;

			event = lf_hook_event_new(LF_HOOK_GAME_COMPLETED);
			lf_hook_event_set_string(event, "ending", lf_enum_to_nick(LF_TYPE_ENDING, (gint)ending));
			lf_hook_event_set_int(event, "global", lf_ending_get_global_var(ending));
			lf_hook_event_set_string(event, "after",
			                         lf_enum_to_nick(LF_TYPE_AFTER_ENDING, (gint)after));
			lf_hook_bus_emit(hooks, event);
		}
	}
	g_message("main quest: completed with the %s ending",
	          lf_enum_to_nick(LF_TYPE_ENDING, (gint)ending));
	g_signal_emit(self, signals[SIGNAL_COMPLETED], 0, (gint)ending);
}

/*
 * lf_main_quest_play_video:
 * The final quest's ending task sets its global (a global-var task) and
 * then runs "play video N" in the same quest tick, so a global set and
 * not yet noticed when a video starts names the ending the video is for.
 */
guint
lf_main_quest_play_video(
	LfMainQuest *self,
	gint         number,
	const gchar *quest
){
	LfCinematics *cinematics;
	LfEnding fresh;
	guint id;

	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), 0);

	if (self->session == NULL)
		return 0;
	cinematics = lf_session_get_cinematics(self->session);
	if (cinematics == NULL)
		return 0;
	sync_seen(self);
	if (self->pending == LF_ENDING_NONE) {
		fresh = take_new_ending(self);
		if (fresh != LF_ENDING_NONE)
			begin_pending(self, fresh);
	}
	if (self->pending == LF_ENDING_NONE || self->pending_has_video)
		return lf_cinematics_request_video(cinematics, number, LF_CINEMATIC_REASON_QUEST, quest);

	/* --- the ending's cinematic --- */
	if (quest == NULL)
		quest = quest_of_global(self, lf_ending_get_global_var(self->pending));
	id = lf_cinematics_request_video(cinematics, number, LF_CINEMATIC_REASON_ENDING, quest);
	self->pending_has_video = TRUE;
	self->pending_video = id;
	g_message("main quest: ANIM%04d.VID is the %s ending's cinematic", number,
	          lf_enum_to_nick(LF_TYPE_ENDING, (gint)self->pending));
	return id;
}

/* ------------------------------------------------------------------ */
/* songs                                                               */
/* ------------------------------------------------------------------ */

gchar *
lf_main_quest_song_to_file(const gchar *name)
{
	g_autofree gchar *upper = NULL;
	const gchar *rest;
	const gchar *p;

	if (name == NULL || g_ascii_strncasecmp(name, "song_", 5) != 0)
		return NULL;
	rest = name + 5;
	if (*rest == '\0')
		return NULL;
	/* SongFiles members: letters, digits and underscores */
	for (p = rest; *p != '\0'; p++) {
		if (!g_ascii_isalnum(*p) && *p != '_')
			return NULL;
	}
	upper = g_ascii_strup(rest, -1);
	return g_strconcat(upper, ".HMI", NULL);
}

/*
 * lf_main_quest_play_song:
 * The song must be one of the user's MIDI.BSA records; LfMusic's own
 * hook and signal carry it to the player.
 */
gboolean
lf_main_quest_play_song(
	LfMainQuest  *self,
	const gchar  *name,
	GError      **error
){
	g_autofree gchar *file = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfBsaFile) bsa = NULL;
	g_autoptr(GError) local = NULL;
	LfMusic *music;
	LfHookBus *hooks;
	LfVfs *vfs;

	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	file = lf_main_quest_song_to_file(name);
	if (file == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "main quest: play song %s: not a song name (song_NAME)", name);
		return FALSE;
	}

	/* --- the song must be in MIDI.BSA --- */
	vfs = self->session != NULL ? lf_session_get_vfs(self->session) : NULL;
	if (vfs != NULL)
		bytes = lf_vfs_map_arena2(vfs, "MIDI.BSA", &local);
	if (bytes != NULL)
		bsa = lf_bsa_file_new_from_bytes(bytes, "MIDI.BSA", &local);
	if (bsa == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "main quest: play song %s: no MIDI.BSA%s%s",
		            name, local != NULL ? ": " : "", local != NULL ? local->message : "");
		return FALSE;
	}
	if (!lf_bsa_file_find_by_name(bsa, file, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "main quest: play song %s: MIDI.BSA has no %s", name, file);
		return FALSE;
	}

	/* --- LfMusic's announcement, then the player follows --- */
	g_free(self->song);
	self->song = g_strdup(file);
	music = lf_session_get_music(self->session);
	hooks = lf_session_get_hooks(self->session);
	if (hooks != NULL && lf_hook_bus_get_handler_count(hooks, LF_HOOK_MUSIC_CHANGED) > 0) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_MUSIC_CHANGED);
		lf_hook_event_set_string(event, "playlist",
		                         lf_enum_to_nick(LF_TYPE_MUSIC_PLAYLIST,
		                                         music != NULL ? (gint)lf_music_get_playlist(music)
		                                                       : (gint)LF_MUSIC_PLAYLIST_NONE));
		lf_hook_event_set_string(event, "song", file);
		if (music != NULL)
			lf_hook_event_set_string(event, "environment",
			                         lf_enum_to_nick(LF_TYPE_MUSIC_ENVIRONMENT,
			                                         (gint)lf_music_get_current_environment(music)));
		lf_hook_bus_emit(hooks, event);
	}
	if (music != NULL)
		g_signal_emit_by_name(music, "song-changed", file, lf_music_get_playlist(music));
	g_message("main quest: a quest plays %s (%s)", file, name);
	return TRUE;
}

const gchar *
lf_main_quest_get_song(LfMainQuest *self)
{
	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), NULL);

	return self->song;
}

/* ------------------------------------------------------------------ */
/* "show text" and the riddles                                         */
/* ------------------------------------------------------------------ */

/*
 * the accepted answers of a riddle: the record is a quoted, comma
 * separated list ("Bow,bow and arrow,..."); blanks around each go
 */
static gchar **
parse_answers(const gchar *text)
{
	g_autoptr(GPtrArray) out = NULL;
	g_autofree gchar *copy = NULL;
	g_auto(GStrv) parts = NULL;
	guint i;

	copy = g_strdup(text);
	g_strdelimit(copy, "\"\n\r", ' ');
	parts = g_strsplit(copy, ",", -1);
	out = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; parts[i] != NULL; i++) {
		g_strstrip(parts[i]);
		if (parts[i][0] != '\0')
			g_ptr_array_add(out, g_strdup(parts[i]));
	}
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(g_steal_pointer(&out), FALSE);
}

gboolean
lf_main_quest_show_text(
	LfMainQuest  *self,
	guint         index,
	gboolean      question,
	guint64       object_load_id,
	GError      **error
){
	g_auto(GStrv) lines = NULL;
	g_auto(GStrv) answers = NULL;
	LfMacros *macros;
	guint record;

	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	macros = self->session != NULL ? lf_session_get_macros(self->session) : NULL;
	if (macros == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "main quest: no TEXT.RSC macros");
		return FALSE;
	}
	record = (question ? LF_MAIN_QUEST_TEXT_QUESTION_BASE : LF_MAIN_QUEST_TEXT_SHOW_BASE) + index;
	lines = lf_macros_expand_record_lines(macros, record, NULL, error);
	if (lines == NULL)
		return FALSE;

	/* --- a riddle: its answers follow the question --- */
	if (question) {
		g_autofree gchar *text = NULL;

		text = lf_macros_expand_record(macros, record + LF_MAIN_QUEST_TEXT_ANSWER_OFFSET, NULL,
		                               error);
		if (text == NULL)
			return FALSE;
		answers = parse_answers(text);
		clear_question(self);
		self->question = g_strdupv(lines);
		self->answers = g_steal_pointer(&answers);
		self->question_object = object_load_id;
	}
	g_strfreev(self->text);
	self->text = g_strdupv(lines);
	g_signal_emit(self, signals[SIGNAL_TEXT_SHOWN], 0, lines, question);
	return TRUE;
}

const gchar * const *
lf_main_quest_get_question(LfMainQuest *self)
{
	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), NULL);

	return (const gchar * const *)self->question;
}

const gchar * const *
lf_main_quest_get_text(LfMainQuest *self)
{
	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), NULL);

	return (const gchar * const *)self->text;
}

/* the waiting riddle's accepted answers (NULL without one) */
const gchar * const *
lf_main_quest_get_answers(LfMainQuest *self)
{
	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), NULL);

	return self->question != NULL ? (const gchar * const *)self->answers : NULL;
}

/*
 * lf_main_quest_answer:
 * ActivateNext: the next object of the riddle's chain receives an
 * action-object trigger.
 */
gboolean
lf_main_quest_answer(
	LfMainQuest *self,
	const gchar *answer
){
	g_autofree gchar *typed = NULL;
	gboolean right;
	guint64 object_id;
	guint i;

	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), FALSE);

	if (self->question == NULL || answer == NULL)
		return FALSE;
	typed = g_strstrip(g_strdup(answer));
	right = FALSE;
	for (i = 0; self->answers != NULL && self->answers[i] != NULL; i++) {
		if (g_ascii_strcasecmp(typed, self->answers[i]) == 0) {
			right = TRUE;
			break;
		}
	}
	object_id = self->question_object;
	clear_question(self);
	if (!right) {
		g_message("main quest: \"%s\" is not the answer", typed);
		return FALSE;
	}

	/* --- the chain goes on --- */
	if (self->session != NULL && object_id != 0 &&
	    lf_session_get_action_system(self->session) != NULL) {
		LfActionSystem *actions;
		const LfSceneObjectAction *action;
		LfSceneObject *object;
		LfSceneObject *next;

		actions = lf_session_get_action_system(self->session);
		object = lf_action_system_find_object(actions, object_id);
		action = object != NULL ? lf_scene_object_get_action(object) : NULL;
		next = action != NULL && action->next_load_id != 0
		           ? lf_action_system_find_object(actions, action->next_load_id) : NULL;
		if (next != NULL) {
			g_autoptr(GError) error = NULL;

			if (!lf_action_system_trigger(actions, next, &error) && error != NULL)
				g_message("main quest: the answer's next action: %s", error->message);
		}
	}
	g_message("main quest: \"%s\" is the answer", typed);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* the save section                                                    */
/* ------------------------------------------------------------------ */

GVariant *
lf_main_quest_save_state(LfMainQuest *self)
{
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_int32(LF_MAIN_QUEST_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "ending", g_variant_new_int32((gint32)self->ending));
	g_variant_builder_add(&builder, "{sv}", "completed", g_variant_new_boolean(self->completed));
	g_variant_builder_add(&builder, "{sv}", "seen", g_variant_new_uint32(self->seen));
	g_variant_builder_add(&builder, "{sv}", "pending", g_variant_new_int32((gint32)self->pending));
	g_variant_builder_add(&builder, "{sv}", "song",
	                      g_variant_new_string(self->song != NULL ? self->song : ""));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * lf_main_quest_restore_state:
 * Validates everything before changing anything.  The keys U7.1 added
 * are optional (a contract save has none).  A restored pending ending
 * completes on the next update: its cinematic was dropped by the load.
 */
gboolean
lf_main_quest_restore_state(
	LfMainQuest  *self,
	GVariant     *state,
	GError      **error
){
	g_autoptr(GVariant) ending = NULL;
	g_autoptr(GVariant) completed = NULL;
	g_autoptr(GVariant) seen = NULL;
	g_autoptr(GVariant) pending = NULL;
	g_autoptr(GVariant) song = NULL;
	gint32 value;
	gint32 pending_value;

	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE("a{sv}"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "main quest: the save state is not a dictionary");
		return FALSE;
	}
	ending = g_variant_lookup_value(state, "ending", G_VARIANT_TYPE_INT32);
	completed = g_variant_lookup_value(state, "completed", G_VARIANT_TYPE_BOOLEAN);
	seen = g_variant_lookup_value(state, "seen", G_VARIANT_TYPE_UINT32);
	pending = g_variant_lookup_value(state, "pending", G_VARIANT_TYPE_INT32);
	song = g_variant_lookup_value(state, "song", G_VARIANT_TYPE_STRING);
	value = ending != NULL ? g_variant_get_int32(ending) : (gint32)LF_ENDING_NONE;
	if (value < (gint32)LF_ENDING_NONE || value > (gint32)LF_ENDING_BLADES) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "main quest: ending %d is out of range", (gint)value);
		return FALSE;
	}
	pending_value = pending != NULL ? g_variant_get_int32(pending) : (gint32)LF_ENDING_NONE;
	if (pending_value < (gint32)LF_ENDING_NONE || pending_value > (gint32)LF_ENDING_BLADES) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "main quest: pending ending %d is out of range", (gint)pending_value);
		return FALSE;
	}

	self->ending = (LfEnding)value;
	self->completed = completed != NULL && g_variant_get_boolean(completed);
	self->seen = seen != NULL ? g_variant_get_uint32(seen) & 0x1feu : 0;
	self->sync_pending = TRUE;
	self->pending = (LfEnding)pending_value;
	self->pending_has_video = self->pending != LF_ENDING_NONE;
	self->pending_video = 0;
	self->pending_wait = 0.0;
	g_clear_pointer(&self->song, g_free);
	if (song != NULL && g_variant_get_string(song, NULL)[0] != '\0')
		self->song = g_variant_dup_string(song, NULL);
	clear_question(self);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* the story's facts                                                   */
/* ------------------------------------------------------------------ */

gboolean
lf_main_quest_is_story_quest(const gchar *name)
{
	if (name == NULL)
		return FALSE;
	return g_ascii_strncasecmp(name, LF_MAIN_QUEST_PREFIX, strlen(LF_MAIN_QUEST_PREFIX)) == 0;
}

gboolean
lf_main_quest_is_protected_quest(const gchar *name)
{
	if (name == NULL)
		return FALSE;
	return g_ascii_strcasecmp(name, "S0000999") == 0 ||
	       g_ascii_strcasecmp(name, "S0000977") == 0 ||
	       g_ascii_strcasecmp(name, "_BRISIEN") == 0;
}

/* the sequence @path of the built-in table, or NULL */
static GVariant *
table_list(const gchar *path)
{
	GVariant *list;

	list = lf_tables_lookup(lf_tables_get_default(), TABLE, path);
	if (list != NULL && !g_variant_is_of_type(list, G_VARIANT_TYPE("av"))) {
		g_variant_unref(list);
		return NULL;
	}
	return list;
}

/*
 * lf_main_quest_is_story_dungeon:
 * `story-dungeons` of data/tables/main-quest.yaml.
 */
gboolean
lf_main_quest_is_story_dungeon(guint32 location_id)
{
	g_autoptr(GVariant) list = NULL;
	gsize i;

	list = table_list("story-dungeons");
	for (i = 0; list != NULL && i < g_variant_n_children(list); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) value = NULL;

		boxed = g_variant_get_child_value(list, i);
		value = g_variant_get_variant(boxed);
		if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64) &&
		    g_variant_get_int64(value) == (gint64)location_id)
			return TRUE;
	}
	return FALSE;
}

/*
 * lf_main_quest_get_court:
 * `courts` of data/tables/main-quest.yaml: [faction, map x, map y]
 * entries.
 */
gboolean
lf_main_quest_get_court(
	gint  faction_id,
	gint *out_map_x,
	gint *out_map_y
){
	g_autoptr(GVariant) list = NULL;
	gsize i;

	list = table_list("courts");
	for (i = 0; list != NULL && i < g_variant_n_children(list); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) entry = NULL;
		gint64 values[3];
		gsize j;

		boxed = g_variant_get_child_value(list, i);
		entry = g_variant_get_variant(boxed);
		if (!g_variant_is_of_type(entry, G_VARIANT_TYPE("av")) || g_variant_n_children(entry) != 3)
			continue;
		for (j = 0; j < 3; j++) {
			g_autoptr(GVariant) item = NULL;
			g_autoptr(GVariant) value = NULL;

			item = g_variant_get_child_value(entry, j);
			value = g_variant_get_variant(item);
			values[j] = g_variant_is_of_type(value, G_VARIANT_TYPE_INT64) ? g_variant_get_int64(value) : -1;
		}
		if (values[0] != (gint64)faction_id || values[1] < 0 || values[2] < 0)
			continue;
		if (out_map_x != NULL)
			*out_map_x = (gint)values[1];
		if (out_map_y != NULL)
			*out_map_y = (gint)values[2];
		return TRUE;
	}
	return FALSE;
}

/*
 * lf_main_quest_is_special_area:
 * `special-areas` of data/tables/main-quest.yaml.
 */
gboolean
lf_main_quest_is_special_area(const gchar *block_name)
{
	g_autoptr(GVariant) list = NULL;
	gsize i;

	if (block_name == NULL)
		return FALSE;
	list = table_list("special-areas");
	for (i = 0; list != NULL && i < g_variant_n_children(list); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) value = NULL;

		boxed = g_variant_get_child_value(list, i);
		value = g_variant_get_variant(boxed);
		if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING) &&
		    g_ascii_strcasecmp(g_variant_get_string(value, NULL), block_name) == 0)
			return TRUE;
	}
	return FALSE;
}

/*
 * lf_main_quest_resolve_place:
 * `mantellan-crux` of data/tables/main-quest.yaml; p2 is the classic
 * signed 16-bit field (0xfa01 reads -1535).
 */
gint
lf_main_quest_resolve_place(
	gint p1,
	gint p2
){
	gint64 site;
	gint64 classic_p1;
	gint64 classic_p2;
	LfTables *tables;

	tables = lf_tables_get_default();
	if (!lf_tables_lookup_int(tables, TABLE, "mantellan-crux/site", &site) ||
	    !lf_tables_lookup_int(tables, TABLE, "mantellan-crux/classic-p1", &classic_p1) ||
	    !lf_tables_lookup_int(tables, TABLE, "mantellan-crux/classic-p2", &classic_p2))
		return p1;
	if ((gint64)p1 == classic_p1 && (gint64)(p2 & 0xffff) == classic_p2)
		return (gint)site;
	return p1;
}

gint
lf_ending_get_global_var(LfEnding ending)
{
	if ((gint)ending < 0 || (guint)ending >= G_N_ELEMENTS(ending_globals))
		return -1;
	return ending_globals[ending];
}

LfEnding
lf_ending_from_global_var(gint global_var)
{
	guint i;

	for (i = 1; i < G_N_ELEMENTS(ending_globals); i++) {
		if (ending_globals[i] == global_var)
			return (LfEnding)i;
	}
	return LF_ENDING_NONE;
}

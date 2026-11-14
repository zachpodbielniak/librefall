/*
 * lf-brain.c - the brain: a decision model plays the game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M24.  The object, its tick and what the parts share.  Every tick of
 * the session (%LF_HOOK_PRE_UPDATE) while it plays:
 *
 *   1. the action running (lf-brain-act.c) is polled; while it runs
 *      nothing else happens
 *   2. every brain.think-seconds of game time it thinks: senses
 *      (lf-brain-sense.c), asks what the facts call for (lf-brain-ask.c,
 *      synchronously: the tick holds for the answer), decides
 *      (lf_brain_decide()) and starts the decision
 *   3. the outcome goes into the memory the table reads (the tries of
 *      each objective, the waits with nothing to do)
 *
 * The hooks it listens to: the quest prompt (held for the table, which
 * answers it through the model), the quests' ends, their messages, the
 * game's completion.  The character is created at the start, before the
 * first tick, when the session has none (lf_brain_start()).
 *
 * The decision journal (brain.journal) is libregnum's: one JSON line per
 * question and answer; lf_brain_replay_decider_new() answers from one.
 */

#include "brain/lf-brain-private.h"

#include <string.h>

#include "ui/windows/chargen/lf-chargen-private.h"

#define BRAIN_KEY "lf-brain"
#define BRAIN_OWNER "brain"
/* answers are kept this long (real seconds) */
#define CACHE_SECONDS (1800.0)
/* the slot the brain saves to at each new stage, and loads after a death */
#define SAVE_SLOT "brain"
/* the slot written on entering a dungeon or a building: a player left
 * where the exit cannot be walked to loads it (LF_BRAIN_ACTION_RELOAD
 * with this target) */
#define ENTRY_SLOT "brain-entry"

struct _LfBrain {
	GObject parent_instance;

	LfSession *session;        /* weak */
	LfHookBus *hooks;
	gulong     tick_handler;
	gulong     prompt_handler;
	gulong     ended_handler;
	gulong     started_handler;
	gulong     message_handler;
	gulong     completed_handler;

	LfControl *control;        /* the session's, or the brain's own */
	gboolean   own_control;

	LrgDecider       *decider;
	LrgDecisionBrain *questions;
	gchar            *journal;
	gulong            answered_handler;
	gulong            failed_handler;

	LfBrainState      state;
	LfBrainGoal       goal;
	gchar            *message;
	gchar            *stage;
	LfSpace           last_space;  /* the space at the last think: an entry is saved */
	LfBrainFacts      facts;
	LfBrainJudgments  judgments;
	LfBrainMemory     memory;
	LfBrainAction     action;
	gboolean          acting;
	gdouble           next_think;
	GQueue            decisions;   /* strings, newest first */
	guint             n_decisions;
	guint             n_questions;

	/* the prompt held */
	gboolean  has_prompt;
	guint64   prompt_uid;
	guint     prompt_id;
	gchar    *prompt_quest;
	gchar    *prompt_text;

	LfCrimeSystem *crime;      /* the session's, weak: "surrender-asked", "court" */
	gulong     surrender_handler;
	gulong     court_handler;
	gboolean   surrender_asked;
	gboolean   in_court;

	gchar      *last_message;
	gchar      *ending;
	GHashTable *ended;           /* uid string -> GINT_TO_POINTER(success + 1) */
	GHashTable *met;             /* uid strings */

	/* a synchronous question */
	gchar        *waiting_topic;
	gboolean      waiting_done;
	LrgJudgments *waiting_answer;
	gchar        *waiting_error;
};

G_DEFINE_FINAL_TYPE(LfBrain, lf_brain, G_TYPE_OBJECT)

static const GEnumValue state_values[] = {
	{ LF_BRAIN_STATE_IDLE, "LF_BRAIN_STATE_IDLE", "idle" },
	{ LF_BRAIN_STATE_PLAYING, "LF_BRAIN_STATE_PLAYING", "playing" },
	{ LF_BRAIN_STATE_DONE, "LF_BRAIN_STATE_DONE", "done" },
	{ LF_BRAIN_STATE_FAILED, "LF_BRAIN_STATE_FAILED", "failed" },
	{ LF_BRAIN_STATE_STOPPED, "LF_BRAIN_STATE_STOPPED", "stopped" },
	{ 0, NULL, NULL }
};

GType
lf_brain_state_get_type(void)
{
	static gsize type = 0;

	if (g_once_init_enter(&type)) {
		GType id = g_enum_register_static(g_intern_static_string("LfBrainState"), state_values);

		g_once_init_leave(&type, id);
	}
	return (GType)type;
}

gboolean
lf_brain_is_built_in(void)
{
	return lrg_decider_is_built_in();
}

/* =========================================================================
 * Life
 * ========================================================================= */

static void
release_control(LfBrain *self)
{
	if (self->control == NULL)
		return;
	/* the brain's own control holds the session: let it go */
	if (self->own_control) {
		lf_control_set_session(self->control, NULL);
		g_object_unref(self->control);
	}
	self->control = NULL;
	self->own_control = FALSE;
}

static void
disconnect_hooks(LfBrain *self)
{
	if (self->hooks == NULL)
		return;
	if (self->tick_handler != 0)
		lf_hook_bus_disconnect(self->hooks, self->tick_handler);
	if (self->prompt_handler != 0)
		lf_hook_bus_disconnect(self->hooks, self->prompt_handler);
	if (self->ended_handler != 0)
		lf_hook_bus_disconnect(self->hooks, self->ended_handler);
	if (self->started_handler != 0)
		lf_hook_bus_disconnect(self->hooks, self->started_handler);
	if (self->message_handler != 0)
		lf_hook_bus_disconnect(self->hooks, self->message_handler);
	if (self->completed_handler != 0)
		lf_hook_bus_disconnect(self->hooks, self->completed_handler);
	self->tick_handler = 0;
	self->prompt_handler = 0;
	self->ended_handler = 0;
	self->started_handler = 0;
	self->message_handler = 0;
	self->completed_handler = 0;
	g_clear_object(&self->hooks);
}

static void
drop_questions(LfBrain *self)
{
	if (self->questions != NULL) {
		lrg_decision_brain_cancel(self->questions);
		g_clear_signal_handler(&self->answered_handler, self->questions);
		g_clear_signal_handler(&self->failed_handler, self->questions);
	}
	g_clear_object(&self->questions);
}

static void
lf_brain_dispose(GObject *object)
{
	LfBrain *self = LF_BRAIN(object);

	disconnect_hooks(self);
	if (self->crime != NULL) {
		g_clear_signal_handler(&self->surrender_handler, self->crime);
		g_clear_signal_handler(&self->court_handler, self->crime);
		g_object_remove_weak_pointer(G_OBJECT(self->crime), (gpointer *)&self->crime);
		self->crime = NULL;
	}
	release_control(self);
	drop_questions(self);
	g_clear_object(&self->decider);
	g_clear_object(&self->waiting_answer);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_brain_parent_class)->dispose(object);
}

static void
lf_brain_finalize(GObject *object)
{
	LfBrain *self = LF_BRAIN(object);

	lf_brain_goal_clear(&self->goal);
	lf_brain_facts_clear(&self->facts);
	lf_brain_judgments_clear(&self->judgments);
	g_clear_pointer(&self->judgments.picks, g_hash_table_unref);
	g_clear_pointer(&self->judgments.wrong, g_ptr_array_unref);
	lf_brain_memory_clear(&self->memory);
	lf_brain_action_clear(&self->action);
	g_queue_clear_full(&self->decisions, g_free);
	g_free(self->journal);
	g_free(self->message);
	g_free(self->stage);
	g_free(self->prompt_quest);
	g_free(self->prompt_text);
	g_free(self->last_message);
	g_free(self->ending);
	g_free(self->waiting_topic);
	g_free(self->waiting_error);
	g_hash_table_unref(self->ended);
	g_hash_table_unref(self->met);
	G_OBJECT_CLASS(lf_brain_parent_class)->finalize(object);
}

static void
lf_brain_class_init(LfBrainClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);

	object_class->dispose = lf_brain_dispose;
	object_class->finalize = lf_brain_finalize;
}

static void
lf_brain_init(LfBrain *self)
{
	self->state = LF_BRAIN_STATE_IDLE;
	self->stage = g_strdup("idle");
	g_queue_init(&self->decisions);
	lf_brain_memory_init(&self->memory);
	lf_brain_judgments_clear(&self->judgments);
	self->ended = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->met = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

/* =========================================================================
 * Hooks
 * ========================================================================= */

static gboolean on_tick(LfHookEvent *event, gpointer user_data);

/* a quest's yes/no question: held for the table while the brain plays */
static gboolean
on_prompt(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBrain *self = LF_BRAIN(user_data);

	if (self->state != LF_BRAIN_STATE_PLAYING)
		return FALSE;
	self->has_prompt = TRUE;
	self->prompt_uid = (guint64)lf_hook_event_get_int(event, "uid", 0);
	self->prompt_id = (guint)lf_hook_event_get_int(event, "prompt", 0);
	g_free(self->prompt_quest);
	g_free(self->prompt_text);
	self->prompt_quest = g_strdup(lf_hook_event_get_string(event, "quest"));
	self->prompt_text = g_strdup(lf_hook_event_get_string(event, "text"));
	g_message("brain: %s asks: %s", self->prompt_quest != NULL ? self->prompt_quest : "a quest",
	          self->prompt_text != NULL ? self->prompt_text : "");
	/* consumed: the brain answers it */
	return TRUE;
}

static gboolean
on_quest_ended(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBrain *self = LF_BRAIN(user_data);
	gboolean success = lf_hook_event_get_boolean(event, "success", FALSE);
	guint64 uid = (guint64)lf_hook_event_get_int(event, "uid", 0);

	g_hash_table_replace(self->ended, g_strdup_printf("%" G_GUINT64_FORMAT, uid),
	                     GINT_TO_POINTER(success ? 2 : 1));
	/* a quest that went through: the eight reloads a goal gets are its
	 * own again (a run of a day and more spent them on traps a guild's
	 * dungeons laid, then idled in the next one until it failed; a death
	 * loop never ends a quest between its reloads) */
	if (success && self->state == LF_BRAIN_STATE_PLAYING)
		self->memory.reloads = 0;
	if (self->state == LF_BRAIN_STATE_PLAYING)
		g_message("brain: %s ended (%s)", lf_hook_event_get_string(event, "quest"),
		          success ? "success" : "failure");
	return FALSE;
}

/* a quest that starts while an initiation waits for its letter is the goal's */
static gboolean
on_quest_started(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBrain *self = LF_BRAIN(user_data);

	if (self->state != LF_BRAIN_STATE_PLAYING || self->memory.goal_uid != 0)
		return FALSE;
	/* the quest a summoned Prince gives is the Daedra goal's */
	if (self->goal.kind == LF_BRAIN_GOAL_DAEDRA && g_strcmp0(self->stage, "summon") == 0) {
		self->memory.goal_uid = (guint64)lf_hook_event_get_int(event, "uid", 0);
		g_message("brain: %s: the Prince's quest", lf_hook_event_get_string(event, "quest"));
		return FALSE;
	}
	if (!lf_brain_goal_by_initiation(&self->goal))
		return FALSE;
	/* a quest that starts before the player is a member, at any stage of
	 * the crimes and the wait (a letter read, a night indoors), and not
	 * the story's own (S..., _...): the guild's initiation */
	{
		const gchar *name = lf_hook_event_get_string(event, "quest");
		LfGuildManager *guilds = lf_session_get_guilds(self->session);
		gint faction = lf_faction_table_find(lf_session_get_factions(self->session), self->goal.name);

		if (name == NULL || name[0] == 'S' || name[0] == '_' ||
		    (guilds != NULL && faction > 0 && lf_guild_manager_is_member(guilds, faction)))
			return FALSE;
		self->memory.goal_uid = (guint64)lf_hook_event_get_int(event, "uid", 0);
		g_message("brain: %s came: the initiation", name);
	}
	return FALSE;
}

static gboolean
on_quest_message(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBrain *self = LF_BRAIN(user_data);
	const gchar *text = lf_hook_event_get_string(event, "text");

	if (text != NULL && *text != '\0') {
		g_free(self->last_message);
		self->last_message = g_strdup(text);
	}
	return FALSE;
}

static gboolean
on_game_completed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBrain *self = LF_BRAIN(user_data);
	const gchar *ending = lf_hook_event_get_string(event, "ending");

	g_free(self->ending);
	self->ending = g_strdup(ending != NULL ? ending : "");
	g_message("brain: the game completed: %s", self->ending);
	return FALSE;
}

static void
on_surrender_asked(
	LfCrimeSystem *crime,
	gint           what,
	gpointer       user_data
){
	LfBrain *self = LF_BRAIN(user_data);

	(void)crime;
	(void)what;
	if (self->state == LF_BRAIN_STATE_PLAYING)
		self->surrender_asked = TRUE;
}

static void
on_court(
	LfCrimeSystem *crime,
	gint           what,
	gpointer       user_data
){
	LfBrain *self = LF_BRAIN(user_data);

	(void)what;
	if (self->state == LF_BRAIN_STATE_PLAYING) {
		self->in_court = TRUE;
		g_message("brain: in court for %s",
		          lf_enum_to_nick(LF_TYPE_CRIME, (gint)lf_crime_system_get_crime(crime)) != NULL
		          ? lf_enum_to_nick(LF_TYPE_CRIME, (gint)lf_crime_system_get_crime(crime)) : "?");
	}
}

/* the session's law, watched while the brain plays (a headless game has
 * no window to answer the guards and to hold the court) */
static void
watch_law(LfBrain *self)
{
	LfCrimeSystem *crime = lf_session_get_crime(self->session);

	if (crime == self->crime)
		return;
	if (self->crime != NULL) {
		g_clear_signal_handler(&self->surrender_handler, self->crime);
		g_clear_signal_handler(&self->court_handler, self->crime);
		g_object_remove_weak_pointer(G_OBJECT(self->crime), (gpointer *)&self->crime);
	}
	self->crime = crime;
	if (crime == NULL)
		return;
	g_object_add_weak_pointer(G_OBJECT(crime), (gpointer *)&self->crime);
	self->surrender_handler = g_signal_connect(crime, "surrender-asked", G_CALLBACK(on_surrender_asked), self);
	self->court_handler = g_signal_connect(crime, "court", G_CALLBACK(on_court), self);
}

gboolean
lf_brain_get_surrender(LfBrain *self)
{
	return self->surrender_asked;
}

gboolean
lf_brain_get_court(LfBrain *self)
{
	return self->in_court;
}

void
lf_brain_forget_crime_asks(LfBrain *self)
{
	self->surrender_asked = FALSE;
	self->in_court = FALSE;
}

/* =========================================================================
 * The session's brain
 * ========================================================================= */

LfBrain *
lf_brain_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return g_object_get_data(G_OBJECT(session), BRAIN_KEY);
}

LfBrain *
lf_brain_ensure_for_session(LfSession *session)
{
	LfBrain *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_brain_get_for_session(session);
	if (self != NULL)
		return self;
	self = g_object_new(LF_TYPE_BRAIN, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = g_object_ref(lf_session_get_hooks(session));
		/* after the agent and the control layer (late + 10, + 20) */
		self->tick_handler = lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE, BRAIN_OWNER, on_tick,
		                                              self, NULL, LF_HOOK_PRIORITY_LATE + 30);
		self->prompt_handler = lf_hook_bus_connect_full(self->hooks, LF_HOOK_QUEST_PROMPT, BRAIN_OWNER,
		                                                on_prompt, self, NULL, LF_HOOK_PRIORITY_EARLY);
		self->ended_handler = lf_hook_bus_connect_full(self->hooks, LF_HOOK_QUEST_ENDED, BRAIN_OWNER,
		                                               on_quest_ended, self, NULL, LF_HOOK_PRIORITY_LATE);
		self->started_handler = lf_hook_bus_connect_full(self->hooks, LF_HOOK_QUEST_STARTED, BRAIN_OWNER,
		                                                 on_quest_started, self, NULL, LF_HOOK_PRIORITY_LATE);
		self->message_handler = lf_hook_bus_connect_full(self->hooks, LF_HOOK_QUEST_MESSAGE, BRAIN_OWNER,
		                                                 on_quest_message, self, NULL, LF_HOOK_PRIORITY_LATE);
		self->completed_handler = lf_hook_bus_connect_full(self->hooks, LF_HOOK_GAME_COMPLETED, BRAIN_OWNER,
		                                                   on_game_completed, self, NULL, LF_HOOK_PRIORITY_LATE);
	}
	g_object_set_data_full(G_OBJECT(session), BRAIN_KEY, self, g_object_unref);
	return self;
}

void
lf_brain_set_decider(
	LfBrain  *self,
	gpointer  decider
){
	g_return_if_fail(LF_IS_BRAIN(self));
	g_return_if_fail(decider == NULL || LRG_IS_DECIDER(decider));

	drop_questions(self);
	g_set_object(&self->decider, decider);
}

void
lf_brain_set_journal(
	LfBrain     *self,
	const gchar *path
){
	g_return_if_fail(LF_IS_BRAIN(self));

	g_free(self->journal);
	self->journal = g_strdup(path);
	drop_questions(self);
}

/* =========================================================================
 * Questions, synchronously
 * ========================================================================= */

static void
on_answered(
	LrgDecisionBrain *questions,
	const gchar      *topic,
	LrgJudgments     *judgments,
	gpointer          user_data
){
	LfBrain *self = LF_BRAIN(user_data);

	(void)questions;
	if (g_strcmp0(topic, self->waiting_topic) != 0)
		return;
	g_set_object(&self->waiting_answer, judgments);
	self->waiting_done = TRUE;
}

static void
on_failed(
	LrgDecisionBrain *questions,
	const gchar      *topic,
	const gchar      *message,
	gpointer          user_data
){
	LfBrain *self = LF_BRAIN(user_data);

	(void)questions;
	if (g_strcmp0(topic, self->waiting_topic) != 0)
		return;
	g_free(self->waiting_error);
	self->waiting_error = g_strdup(message);
	self->waiting_done = TRUE;
}

/* the journal's path from the settings: "" the default, "none" none */
static gchar *
journal_path(LfBrain *self)
{
	g_autofree gchar *setting = NULL;

	if (self->journal != NULL)
		return g_strcmp0(self->journal, "none") == 0 ? NULL : g_strdup(self->journal);
	g_object_get(lf_session_get_config(self->session), "brain-journal", &setting, NULL);
	if (setting != NULL && g_strcmp0(setting, "none") == 0)
		return NULL;
	if (setting != NULL && *setting != '\0')
		return g_strdup(setting);
	return g_build_filename(g_get_user_state_dir(), "librefall", "brain.jsonl", NULL);
}

static gboolean
ensure_questions(
	LfBrain  *self,
	GError  **error
){
	g_autofree gchar *journal = NULL;

	if (self->questions != NULL)
		return TRUE;
	if (self->decider == NULL) {
		g_autofree gchar *replay = NULL;

		/* brain.replay: a journal answers */
		g_object_get(lf_session_get_config(self->session), "brain-replay", &replay, NULL);
		if (replay != NULL && *replay != '\0') {
			self->decider = lf_brain_replay_decider_new(replay, error);
			if (self->decider == NULL)
				return FALSE;
		}
	}
	if (self->decider == NULL) {
		g_autofree gchar *provider = NULL;
		g_autofree gchar *model = NULL;
		g_autoptr(GError) local = NULL;

		g_object_get(lf_session_get_config(self->session), "brain-provider", &provider, "brain-model", &model,
		             NULL);
		self->decider = lrg_decider_new(provider, &local);
		if (self->decider == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "brain: %s", local->message);
			return FALSE;
		}
		if (model != NULL && *model != '\0')
			lrg_decider_set_model(self->decider, model);
	}
	self->questions = lrg_decision_brain_new(self->decider);
	lrg_decision_brain_set_cache_seconds(self->questions, CACHE_SECONDS);
	journal = journal_path(self);
	if (journal != NULL)
		lrg_decision_brain_set_journal(self->questions, journal);
	self->answered_handler = g_signal_connect(self->questions, "answered", G_CALLBACK(on_answered), self);
	self->failed_handler = g_signal_connect(self->questions, "failed", G_CALLBACK(on_failed), self);
	return TRUE;
}

LrgJudgments *
lf_brain_ask_sync(
	LfBrain             *self,
	const gchar         *topic,
	LrgDecisionRequest  *request,
	GError             **error
){
	g_autoptr(GError) local = NULL;
	gboolean cached = FALSE;
	gint64 deadline;
	gint timeout = 60;

	if (self->questions == NULL && !ensure_questions(self, error))
		return NULL;
	g_object_get(lf_session_get_config(self->session), "brain-answer-timeout", &timeout, NULL);
	deadline = g_get_monotonic_time() + (gint64)timeout * G_USEC_PER_SEC;

	g_free(self->waiting_topic);
	self->waiting_topic = g_strdup(topic);
	self->waiting_done = FALSE;
	g_clear_object(&self->waiting_answer);
	g_clear_pointer(&self->waiting_error, g_free);
	self->n_questions++;

	/* a question still out on this topic (an earlier timeout): wait for it */
	while (!lrg_decision_brain_ask(self->questions, topic, request, &cached, &local)) {
		if (!g_error_matches(local, LRG_DECIDER_ERROR, LRG_DECIDER_ERROR_BUSY) ||
		    g_get_monotonic_time() > deadline) {
			g_propagate_error(error, g_steal_pointer(&local));
			return NULL;
		}
		g_clear_error(&local);
		if (!g_main_context_iteration(NULL, FALSE))
			g_usleep(1000);
	}
	if (cached || self->waiting_done) {
		LrgJudgments *answer = lrg_decision_brain_get_latest(self->questions, topic, NULL);

		return answer != NULL ? g_object_ref(answer) : NULL;
	}
	/* the game holds here: the answer comes on the default main context */
	while (!self->waiting_done && g_get_monotonic_time() <= deadline) {
		if (!g_main_context_iteration(NULL, FALSE))
			g_usleep(1000);
	}
	if (!self->waiting_done) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "brain: no answer to '%s' within %d s", topic, timeout);
		return NULL;
	}
	if (self->waiting_answer == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "brain: %s: %s", topic,
		            self->waiting_error != NULL ? self->waiting_error : "failed");
		return NULL;
	}
	return g_object_ref(self->waiting_answer);
}

/* =========================================================================
 * The character
 * ========================================================================= */

#define BIOGRAPHY_QUESTION \
	"The Elder Scrolls II: Daggerfall's character creation asks this question of the character's " \
	"past:\n\n%s\n\nThe player's goal is: %s. Which answer helps the goal most (the answers " \
	"change how guilds, temples, knightly orders and the underworld regard the character)?"

/* the biography answer the model picks (0 without an answer) */
static guint
biography_answer(
	LfBrain   *self,
	LfChargen *chargen
){
	g_autoptr(LrgDecisionRequest) request = NULL;
	g_autoptr(LrgJudgments) answer = NULL;
	g_autoptr(GPtrArray) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *question = NULL;
	const gchar *pick;
	guint q;
	guint n;
	guint i;

	if (chargen->biog == NULL)
		return 0;
	q = lf_chargen_get_biography_question(chargen);
	n = lf_biog_file_get_answer_count(chargen->biog, q);
	if (n < 2)
		return 0;
	text = g_strdup_printf("%s %s", lf_biog_file_get_question_line(chargen->biog, q, 0) != NULL ?
	                       lf_biog_file_get_question_line(chargen->biog, q, 0) : "",
	                       lf_biog_file_get_question_line(chargen->biog, q, 1) != NULL ?
	                       lf_biog_file_get_question_line(chargen->biog, q, 1) : "");
	options = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < n; i++) {
		const gchar *a = lf_biog_file_get_answer_text(chargen->biog, q, i);

		/* distinct names the model reads: the letter and the words */
		g_ptr_array_add(options, g_strdup_printf("%c) %s", 'a' + (gint)i, a != NULL ? g_strstrip(g_strdup(a)) : ""));
	}
	g_ptr_array_add(options, NULL);
	request = lrg_decision_request_new();
	lrg_decision_request_set_state_text(request, self->goal.text);
	question = g_strdup_printf(BIOGRAPHY_QUESTION, g_strstrip(text), self->goal.text);
	if (!lrg_decision_request_add_choice(request, "answer", question, (const gchar * const *)options->pdata, NULL,
	                                     &error))
		return 0;
	answer = lf_brain_ask_sync(self, "biography", request, &error);
	pick = answer != NULL ? lrg_judgments_get_choice(answer, "answer") : NULL;
	if (pick == NULL || pick[0] < 'a' || (guint)(pick[0] - 'a') >= n)
		return 0;
	return (guint)(pick[0] - 'a');
}

/*
 * create_character:
 * The classic creation as a player clicks through it (the same steps as
 * the certification's cert.chargen()): a Breton, the class the model
 * picked for the goal from the list, the biography by hand (first
 * answers), a NAMEGEN name, a face, every bonus point on the class's
 * strength, average reflexes; then the new game starts.
 */
static gboolean
create_character(
	LfBrain      *self,
	const gchar  *class_name,
	GError      **error
){
	g_autoptr(LfChargen) chargen = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autofree gchar *name = NULL;
	LfCharacterDocument *document;
	LfAttribute attribute;
	gint index;
	guint guard;
	gint skill;

	chargen = lf_chargen_new(self->session);
	if (!lf_chargen_load_data(chargen, error))
		return FALSE;
	if (!lf_chargen_select_race(chargen, LF_RACE_BRETON, error) ||
	    !lf_chargen_select_gender(chargen, LF_MOBILE_GENDER_FEMALE, error) ||
	    !lf_chargen_choose_class_method(chargen, FALSE, error))
		return FALSE;
	index = lf_class_file_find_class(lf_chargen_get_classes(chargen), class_name);
	if (index < 0)
		index = lf_class_file_find_class(lf_chargen_get_classes(chargen), "Spellsword");
	if (!lf_chargen_select_class(chargen, index, error) ||
	    !lf_chargen_choose_biography_method(chargen, TRUE, error))
		return FALSE;
	/* the biography: each question's answers put to the model with the
	 * goal (an answer moves reputations: a guild to join, a temple) */
	for (guard = 0; lf_chargen_get_step(chargen) == LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS && guard < 20; guard++)
		if (!lf_chargen_answer_biography_question(chargen, biography_answer(self, chargen), error))
			return FALSE;
	name = lf_chargen_random_name(chargen);
	if (name == NULL)
		name = g_strdup("Brisa");
	if (!lf_chargen_set_name(chargen, name, error) || !lf_chargen_set_face(chargen, 3, error))
		return FALSE;
	/* the bonus points where the class lives: magic or arms */
	attribute = (g_strcmp0(class_name, "Mage") == 0 || g_strcmp0(class_name, "Sorcerer") == 0 ||
	             g_strcmp0(class_name, "Healer") == 0 || g_strcmp0(class_name, "Battlemage") == 0)
	            ? LF_ATTRIBUTE_INTELLIGENCE : LF_ATTRIBUTE_ENDURANCE;
	document = lf_chargen_get_document(chargen);
	if (document->bonus_attribute_points > 0 &&
	    !lf_chargen_add_attribute_points(chargen, attribute, document->bonus_attribute_points, error))
		return FALSE;
	if (!lf_chargen_next(chargen, error))
		return FALSE;
	for (skill = LF_SKILL_MEDICAL; skill <= LF_SKILL_CRITICAL_STRIKE; skill++)
		while (lf_chargen_add_skill_points(chargen, (LfSkill)skill, 1, NULL))
			;
	if (!lf_chargen_next(chargen, error) || !lf_chargen_select_reflexes(chargen, LF_REFLEXES_AVERAGE, error) ||
	    !lf_chargen_accept(chargen, error))
		return FALSE;
	options = lf_new_game_options_new_from_config(lf_session_get_config(self->session));
	lf_new_game_options_set_character(options, lf_chargen_get_document(chargen));
	if (!lf_new_game_start(self->session, options, error))
		return FALSE;
	g_message("brain: created %s the %s", name, class_name);
	return TRUE;
}

/* =========================================================================
 * Play
 * ========================================================================= */

static void
set_stage(
	LfBrain     *self,
	const gchar *stage
){
	if (g_strcmp0(self->stage, stage) == 0)
		return;
	g_message("brain: stage %s -> %s", self->stage, stage);
	g_free(self->stage);
	self->stage = g_strdup(stage);
}

static void
record(
	LfBrain     *self,
	const gchar *text
){
	g_autofree gchar *line = NULL;

	line = g_strdup_printf("%.1f d%d %02dh %s %s", self->facts.clock, self->facts.day, self->facts.hour, self->stage,
	                       text);
	g_message("brain: %s", line);
	g_queue_push_head(&self->decisions, g_steal_pointer(&line));
	while (g_queue_get_length(&self->decisions) > LF_BRAIN_MAX_DECISIONS)
		g_free(g_queue_pop_tail(&self->decisions));
}

static void
finish(
	LfBrain      *self,
	LfBrainState  state,
	const gchar  *message
){
	lf_brain_act_cancel(self);
	self->acting = FALSE;
	self->state = state;
	g_free(self->message);
	self->message = g_strdup(message);
	g_message("brain: %s: %s", lf_enum_to_nick(LF_TYPE_BRAIN_STATE, (gint)state), message != NULL ? message : "");
	release_control(self);
}

/* the objective kinds an action plays (its tries count) */
static gboolean
counts_tries(LfBrainActionKind kind)
{
	return kind == LF_BRAIN_ACTION_MEET || kind == LF_BRAIN_ACTION_TAKE || kind == LF_BRAIN_ACTION_DEFEAT ||
	       kind == LF_BRAIN_ACTION_FOLLOW || kind == LF_BRAIN_ACTION_DROP;
}

/* a spell holds the player still now (a fight it ended is no foe out of reach) */
static gboolean
player_paralyzed(LfBrain *self)
{
	LfPlayer *player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	LfEffectManager *effects = player != NULL ? lf_entity_get_effects(LF_ENTITY(player)) : NULL;

	return effects != NULL && (lf_effect_manager_get_flags(effects) & LF_ENTITY_EFFECT_FLAGS_PARALYZED) != 0;
}

/* the memory's asked keys but the walled-in buildings' ("trap:") and the
 * shops without the weapon's metal ("noweapon:") */
static gboolean
not_a_trap(
	gpointer key,
	gpointer value,
	gpointer user_data
){
	(void)value;
	(void)user_data;
	return !g_str_has_prefix((const gchar *)key, "trap:") && !g_str_has_prefix((const gchar *)key, "noweapon:");
}

/* the outcome of the action that ended into the memory */
static void
ended(
	LfBrain      *self,
	const GError *error
){
	LfBrainAction *action = &self->action;
	LfBrainMemory *memory = &self->memory;

	if (error != NULL) {
		g_autofree gchar *line = g_strdup_printf("  %s failed: %s", lf_brain_action_kind_nick(action->kind),
		                                         error->message);

		record(self, line);
		/* the same failure over and over: the goal is stuck on it (a
		 * fight that ran out is not: the foe is left alone and the night's
		 * next undead is another one) */
		if (!((action->kind == LF_BRAIN_ACTION_FIGHT || action->kind == LF_BRAIN_ACTION_BARE) &&
		      strstr(error->message, "timed out") != NULL)) {
			g_autofree gchar *failed = NULL;

			/* a quest's walk to the exit with no path, or out of time,
			 * is an exit that failed (Recall's way out reads it: a run
			 * in Direnni Tower walked to its exit for the unicorn horn
			 * with no path, four minutes a walk, and never cast it) */
			if (action->kind == LF_BRAIN_ACTION_FOLLOW && g_strcmp0(action->target, "Exit") == 0 &&
			    (strstr(error->message, "no path") != NULL || strstr(error->message, "timed out") != NULL))
				failed = g_strdup_printf("%s (exit: %s)", error->message,
				                         strstr(error->message, "no path") != NULL ? "no path" : "timed out");
			else
				failed = g_strdup(error->message);
			if (g_strcmp0(memory->last_failed, failed) == 0)
				memory->same_failures++;
			else
				memory->same_failures = 1;
			g_free(memory->last_failed);
			memory->last_failed = g_steal_pointer(&failed);
		}
	} else if (action->kind != LF_BRAIN_ACTION_NONE) {
		memory->same_failures = 0;
	}
	/* the time let pass for a streak: once at each multiple */
	if (action->kind == LF_BRAIN_ACTION_WAIT && action->why != NULL && strstr(action->why, "failures in a row") != NULL)
		memory->streak_waited = memory->fail_streak;
	/* walks in the streets that ended stuck (a closed yard): counted until
	 * a walk or a trip arrives (lf_brain_decide()'s "walled-in") */
	if (counts_tries(action->kind) && error != NULL && self->facts.space == LF_SPACE_EXTERIOR &&
	    self->facts.in_town && (strstr(error->message, "stuck") != NULL || strstr(error->message, "no path") != NULL))
		memory->street_stuck++;
	else if (error == NULL && (counts_tries(action->kind) || action->kind == LF_BRAIN_ACTION_TRAVEL))
		memory->street_stuck = 0;
	/* a wait is no action going through: the streak goes on over it */
	if (error != NULL)
		memory->fail_streak++;
	else if (action->kind != LF_BRAIN_ACTION_NONE && action->kind != LF_BRAIN_ACTION_WAIT)
		memory->fail_streak = 0;
	/* a walk inside that did not arrive: what opens the locked doors near
	 * is looked for (sense_unlocker()); an objective played clears it */
	if (counts_tries(action->kind) && error != NULL && self->facts.space != LF_SPACE_EXTERIOR &&
	    (strstr(error->message, "timed out") != NULL || strstr(error->message, "stuck") != NULL ||
	     strstr(error->message, "no path") != NULL))
		memory->seek_unlock = TRUE;
	else if (counts_tries(action->kind) && error == NULL)
		memory->seek_unlock = FALSE;
	if (action->kind == LF_BRAIN_ACTION_UNLOCK)
		g_hash_table_add(memory->asked, g_strdup_printf("unlock:%" G_GUINT64_FORMAT, (guint64)action->number));
	/* M24: a global's setter that failed (no way there, nothing set) is
	 * tried once; the quest's clock or a later visit decides */
	if (action->kind == LF_BRAIN_ACTION_USE && error != NULL)
		g_hash_table_add(memory->asked, g_strdup_printf("use:%" G_GUINT64_FORMAT, (guint64)action->number));
	/* the building last entered; walled in since (its exit let the
	 * player out into a closed yard: The Feather and Goat in Daggerfall,
	 * the nearest tavern to the castle, every night), never again */
	if (action->kind == LF_BRAIN_ACTION_ENTER && error == NULL && lf_brain_act_get_door(self) != 0)
		memory->last_door = lf_brain_act_get_door(self);
	if (g_strcmp0(self->stage, "walled-in") == 0 && memory->last_door != 0)
		g_hash_table_add(memory->asked, g_strdup_printf("trap:%" G_GUINT64_FORMAT, memory->last_door));
	/* a door that could not be reached: another one next time */
	if (action->kind == LF_BRAIN_ACTION_ENTER && error != NULL && lf_brain_act_get_door(self) != 0)
		g_hash_table_add(memory->asked, g_strdup_printf("door:%" G_GUINT64_FORMAT, lf_brain_act_get_door(self)));
	/* time passed: every objective may be tried again (as the
	 * certification's solver after each wait); not a wait for a hall's
	 * hours (the guild's, the Mages Guild's for Levitate), which is the
	 * level work's own: a run met a queen who turned it away three times,
	 * went to the guild, waited for noon, and met her again, for days */
	if (action->kind == LF_BRAIN_ACTION_WAIT && error == NULL &&
	    g_strcmp0(self->stage, "wait-for-the-hall") != 0 && g_strcmp0(self->stage, "levitate") != 0)
		g_hash_table_remove_all(memory->tries);
	/* a trip refused for the foes about is not the objective's try */
	if (counts_tries(action->kind) &&
	    !(error != NULL && strstr(error->message, "enemies nearby") != NULL)) {
		guint i;

		for (i = 0; i < self->facts.n_quests; i++) {
			const LfBrainQuest *quest = &self->facts.quests[i];

			if (quest->uid == (guint64)action->number) {
				g_autofree gchar *key = g_strdup_printf("%" G_GUINT64_FORMAT ":%s:%d", quest->uid,
				                                        quest->task, (gint)quest->kind);
				guint tries = GPOINTER_TO_UINT(g_hash_table_lookup(memory->tries, key));

				g_hash_table_replace(memory->tries, g_steal_pointer(&key), GUINT_TO_POINTER(tries + 1));
				/* a court of S0000999's list tried out: a stall of its own
				 * (the level work takes the waits over, so none counted, and
				 * a run met Prince Lhotun 125 times while Medora waited) */
				if (tries + 1 == LF_BRAIN_OBJECTIVE_TRIES && g_strcmp0(quest->quest, "S0000999") == 0 &&
				    quest->objective != NULL) {
					g_autofree gchar *stall = g_strdup_printf("stall:%s", quest->objective);
					guint stalls = GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, stall));

					g_hash_table_replace(memory->bare_tries, g_steal_pointer(&stall), GUINT_TO_POINTER(stalls + 1));
				}
			}
		}
	}
	/* a fight that did not end: its foes are out of reach (another
	 * level, behind a wall, flying); they are left alone */
	if ((action->kind == LF_BRAIN_ACTION_FIGHT || action->kind == LF_BRAIN_ACTION_DEFEAT) &&
	    (error != NULL || lf_brain_act_get_kills(self) == 0) && !player_paralyzed(self)) {
		guint i;

		/* a fight that ran out or found nothing to swing at: the foe
		 * nearest is out of reach (another level, behind a wall,
		 * flying); it is left alone (whether blades hurt a kind is the
		 * game's rule: lf-brain-sense.c weapon_has_no_effect()) */
		/* every foe the fight faced: the fight goes from one to the next
		 * within its radius, so none of them was beaten */
		for (i = 0; i < self->facts.n_foes; i++) {
			const gchar *name = self->facts.foes[i].name;
			g_autofree gchar *count_key = NULL;
			guint timeouts;

			/* one the weapon does not hurt was in reach: the swings
			 * missed for its metal (Hircine's wereboar, r195); the
			 * immune foe's rows (a spell, fists) take it next */
			if (self->facts.foes[i].immune)
				continue;
			count_key = g_strdup_printf("timeouts:%s", name);
			timeouts = GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, count_key)) + 1;

			g_hash_table_add(memory->avoid, g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)self->facts.foes[i].id));
			/* two of a kind that ran out (a wraith the town sends every
			 * night): the kind is left alone for six game hours */
			g_hash_table_replace(memory->bare_tries, g_steal_pointer(&count_key), GUINT_TO_POINTER(timeouts));
			if (timeouts >= 2) {
				gint64 *until = g_new(gint64, 1);

				*until = self->facts.game_seconds + 6 * 3600;
				g_hash_table_replace(memory->untouchable, g_strdup(name), until);
			}
		}
	}
	/* a cast that found no target in reach: the foe is out of reach */
	/* (not a cast refused while the last one plays: "You are still
	 * casting" left Hircine's wereboar to the quest's iron blade) */
	if (action->kind == LF_BRAIN_ACTION_CAST && error != NULL && action->number != 0 &&
	    strstr(error->message, "still casting") == NULL)
		g_hash_table_add(memory->avoid, g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)action->number));
	/* a fist fight: counted per foe; the weapon back in hand clears the stow */
	if (action->kind == LF_BRAIN_ACTION_BARE) {
		g_autofree gchar *key = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)action->number);
		guint tries = GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, key));

		g_hash_table_replace(memory->bare_tries, g_steal_pointer(&key), GUINT_TO_POINTER(tries + 1));
		/* fists fought to the timeout too: its kind is left alone for
		 * six game hours (the goal goes on around it) */
		if (error != NULL && strstr(error->message, "timed out") != NULL && action->target != NULL) {
			gint64 *until = g_new(gint64, 1);

			*until = self->facts.game_seconds + 6 * 3600;
			g_hash_table_replace(memory->untouchable, g_strdup(action->target), until);
		}
	}
	if (action->kind == LF_BRAIN_ACTION_EQUIP)
		memory->stowed = 0;
	/* a weapon that would not go in hand is not tried again */
	if (action->kind == LF_BRAIN_ACTION_EQUIP && error != NULL)
		g_hash_table_add(memory->asked, g_strdup_printf("equip:%" G_GINT64_FORMAT, action->number));
	/* met: the click went to the quest (consumed), not into a talk */
	if (action->kind == LF_BRAIN_ACTION_MEET && error == NULL && lf_brain_act_was_clicked(self))
		g_hash_table_add(self->met, g_strdup_printf("%" G_GINT64_FORMAT, action->number));
	/* a fight, or a murder the guild counts: the bodies near are looted
	 * next (a passer-by's purse pays a ship's passage) */
	memory->fought = action->kind == LF_BRAIN_ACTION_FIGHT || action->kind == LF_BRAIN_ACTION_DEFEAT ||
	                 (action->kind == LF_BRAIN_ACTION_CRIME && error == NULL) ||
	                 (memory->fought && action->kind == LF_BRAIN_ACTION_LOOT);
	if (action->kind == LF_BRAIN_ACTION_LOOT)
		memory->loots++;
	else if (action->kind == LF_BRAIN_ACTION_FIGHT || action->kind == LF_BRAIN_ACTION_CRIME)
		memory->loots = 0;
	/* foes about refused a rest or a trip: the next waits go indoors; a
	 * wait that ran lets the brain out again */
	if (error != NULL && strstr(error->message, "enemies nearby") != NULL)
		memory->rest_refused = TRUE;
	else if (action->kind == LF_BRAIN_ACTION_WAIT && error == NULL)
		memory->rest_refused = FALSE;
	/* the guild's standing when its work was taken: the goal is done
	 * once a run raised it */
	if (action->kind == LF_BRAIN_ACTION_ASK_WORK && error == NULL && memory->work_reputation == G_MININT)
		memory->work_reputation = self->facts.reputation;
	/* a guild that refused the player for the standing: gifts first
	 * (a temple); a gift or a join that went through starts over */
	if (action->kind == LF_BRAIN_ACTION_JOIN)
		memory->join_refused = error != NULL && strstr(error->message, "reputation") != NULL;
	/* a run's objective tried out and time let pass for it: counted per
	 * run (lf-brain-decide.c play_quest()) */
	if (action->kind == LF_BRAIN_ACTION_WAIT && action->why != NULL && action->why[0] == '\'' &&
	    strstr(action->why, "' tried ") != NULL && strstr(action->why, "time passes for the quest to move") != NULL) {
		g_autofree gchar *objective = g_strndup(action->why + 1, (gsize)(strstr(action->why, "' tried ") - action->why - 1));
		g_autofree gchar *key = g_strdup_printf("stall:%s", objective);
		guint stalls = GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, key));

		g_hash_table_replace(memory->bare_tries, g_steal_pointer(&key), GUINT_TO_POINTER(stalls + 1));
		/* ... and at this level (lf-brain-decide.c objective_stalled():
		 * a court that turned the player away is tried again a level on) */
		key = g_strdup_printf("stall@%d:%s", self->facts.level, objective);
		stalls = GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, key));
		g_hash_table_replace(memory->bare_tries, g_steal_pointer(&key), GUINT_TO_POINTER(stalls + 1));
	}
	/* out of a trap through the save at the door: the goal run's
	 * objective that led in is given up (the brain would only walk back
	 * into the trap) */
	/* out through a leave that went through: the save at the door is no
	 * trap (not a glimpse of the outside while a save loads) */
	if (action->kind == LF_BRAIN_ACTION_LEAVE && error == NULL)
		memory->entry_traps = 0;
	/* Recall: the cast's choice remembered; the anchor's place, or out
	 * of the trap through it (as a leave that went through) */
	if (action->kind == LF_BRAIN_ACTION_RECALL)
		memory->recall_intent = (gint)action->number;
	if (action->kind == LF_BRAIN_ACTION_CHOOSE && error == NULL && action->number == 0) {
		g_free(memory->anchor_location);
		memory->anchor_location = g_strdup(self->facts.location);
	}
	if (action->kind == LF_BRAIN_ACTION_CHOOSE && error == NULL && action->number == 1) {
		g_clear_pointer(&memory->anchor_location, g_free);
		memory->entry_traps = 0;
	}
	if (action->kind == LF_BRAIN_ACTION_RELOAD && error == NULL && g_strcmp0(action->target, "brain-entry") == 0) {
		guint q;


		for (q = 0; q < self->facts.n_quests; q++) {
			if (self->facts.quests[q].uid != self->facts.goal_uid || self->facts.quests[q].objective == NULL)
				continue;
			g_hash_table_replace(memory->bare_tries, g_strdup_printf("stall:%s", self->facts.quests[q].objective),
			                     GUINT_TO_POINTER(LF_BRAIN_STALLS_ABANDON));
		}
	}
	/* a leave that went through with the player still inside (the exit
	 * found nothing to walk to): counted, the stall waits go on inside */
	{
		LfWorld *world = lf_session_get_world(self->session);
		gboolean inside = world != NULL && lf_world_get_space(world) != LF_SPACE_EXTERIOR;

		if (!inside)
			memory->left_in_vain = 0;
		else if (action->kind == LF_BRAIN_ACTION_LEAVE && error == NULL)
			memory->left_in_vain++;
	}
	/* a trip refused for its price: the loot is sold before the next
	 * (lf-brain-decide.c sell_loot()); a trip made or a sale clears it */
	if (error != NULL && strstr(error->message, "enough gold") != NULL)
		memory->need_gold = TRUE;
	else if ((action->kind == LF_BRAIN_ACTION_TRAVEL || action->kind == LF_BRAIN_ACTION_FOLLOW ||
	          action->kind == LF_BRAIN_ACTION_SELL || action->kind == LF_BRAIN_ACTION_BORROW) && error == NULL)
		memory->need_gold = FALSE;
	/* a trip for a temple's cure: the day it set out (cure_stages()) */
	if (action->kind == LF_BRAIN_ACTION_CURE && error != NULL)
		memory->cure_refused_day = self->facts.day;
	/* a shop tried for a better weapon: once a day */
	/* (refused for its weight, the first time: the loot sold there first,
	 * then the purchase again the same day; weapon_stages()) */
	if (action->kind == LF_BRAIN_ACTION_BUY_WEAPON) {
		guint heavy = GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, "weapon-heavy"));

		if (error != NULL && strstr(error->message, "carry") != NULL && heavy == 0) {
			g_hash_table_replace(memory->bare_tries, g_strdup("weapon-heavy"), GUINT_TO_POINTER(1));
		} else {
			memory->weapon_day = self->facts.day;
			g_hash_table_remove(memory->bare_tries, "weapon-heavy");
		}
	}
	/* ... and a shop that had none of the metal: the town's next shop
	 * ("noweapon:" doors, never again for "@weapons"), and with none left
	 * another town's (weapon_stages(): Sentinel sold no mithril, and a run
	 * at level 11 punched the Lich of the court for days) */
	if (action->kind == LF_BRAIN_ACTION_BUY_WEAPON && error != NULL && strstr(error->message, "no weapon") != NULL) {
		if (memory->last_door != 0)
			g_hash_table_add(memory->asked, g_strdup_printf("noweapon:%" G_GUINT64_FORMAT, memory->last_door));
		else if (self->facts.location != NULL && *self->facts.location != '\0')
			g_hash_table_replace(memory->bare_tries, g_strdup_printf("weaponless:%s", self->facts.location),
			                     GUINT_TO_POINTER(1));
	}
	if (action->kind == LF_BRAIN_ACTION_ENTER && error != NULL && g_strcmp0(action->target, "@weapons") == 0 &&
	    strstr(error->message, "no door") != NULL && self->facts.location != NULL && *self->facts.location != '\0')
		g_hash_table_replace(memory->bare_tries, g_strdup_printf("weaponless:%s", self->facts.location),
		                     GUINT_TO_POINTER(1));
	if (((action->why != NULL && strstr(action->why, "for a cure") != NULL) ||
	     (action->kind == LF_BRAIN_ACTION_CURE && error != NULL)) && memory->cure_day != self->facts.day) {
		memory->cure_day = self->facts.day;
		memory->cure_tries++;
	}
	if (self->facts.diseases <= 0)
		memory->cure_tries = 0;
	/* a sentence served: its fine (LF_BRAIN_GOLD_RESERVE) */
	if (action->kind == LF_BRAIN_ACTION_COURT && error == NULL)
		memory->sentenced++;
	/* a walk out of the town for a pursuit: the next takes another way */
	if (action->kind == LF_BRAIN_ACTION_WAIT && g_strcmp0(action->target, "out-of-town") == 0)
		memory->out_of_town++;
	/* the stands for guards: counted while the pursuit lasts */
	if (action->kind == LF_BRAIN_ACTION_WAIT && g_strcmp0(action->target, "stand") == 0)
		memory->pursuit_stands++;
	else if (action->kind == LF_BRAIN_ACTION_SURRENDER || action->kind == LF_BRAIN_ACTION_COURT ||
	         (!self->facts.pursued && self->facts.space == LF_SPACE_EXTERIOR))
		memory->pursuit_stands = 0;
	/* the loot sold (or what the store would not take): once a day */
	if (action->kind == LF_BRAIN_ACTION_SELL)
		memory->sold_day = self->facts.day;
	/* no store's door to be walked to: three tries, then none today */
	if (action->kind == LF_BRAIN_ACTION_ENTER && g_strcmp0(action->target, "@store") == 0 && error != NULL &&
	    ++memory->store_fails >= 3) {
		memory->sold_day = self->facts.day;
		memory->store_fails = 0;
	}
	/* a lesson taken, or refused (too recent, the purse short): the next
	 * one waits out the trainer's twelve hours */
	if (action->kind == LF_BRAIN_ACTION_TRAIN)
		memory->trained_at = self->facts.game_seconds;
	/* trips refused for foes about: past LF_BRAIN_TRIP_BLOCKED every foe in
	 * the trip's range is sensed and fought (lf-brain-sense.c); a trip made
	 * (or a walk of the quest) starts over */
	if (error != NULL && strstr(error->message, "travel") != NULL && strstr(error->message, "enemies nearby") != NULL)
		memory->trips_blocked++;
	else if (error == NULL && (action->kind == LF_BRAIN_ACTION_TRAVEL || action->kind == LF_BRAIN_ACTION_FOLLOW)) {
		memory->trips_blocked = 0;
		g_hash_table_remove_all(memory->blocked_fought);
	}
	/* a fight while trips are blocked that did not beat its foe: that foe
	 * is not fought again until a trip is made */
	if (memory->trips_blocked >= LF_BRAIN_TRIP_BLOCKED &&
	    (action->kind == LF_BRAIN_ACTION_FIGHT || action->kind == LF_BRAIN_ACTION_BARE ||
	     action->kind == LF_BRAIN_ACTION_DEFEAT) &&
	    (error != NULL || lf_brain_act_get_kills(self) == 0)) {
		guint f;

		for (f = 0; f < self->facts.n_foes; f++)
			g_hash_table_add(memory->blocked_fought,
			                 g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)self->facts.foes[f].id));
	}
	/* the walks to a door in a row that failed: past LF_BRAIN_DOOR_FAILS
	 * the waits go on where the player stands (lf_brain_decide) */
	if (action->kind == LF_BRAIN_ACTION_ENTER)
		memory->door_fails = error != NULL ? memory->door_fails + 1 : 0;
	else if (action->kind == LF_BRAIN_ACTION_WAIT && error == NULL)
		memory->door_fails = 0;
	/* the waits with nothing to do: only waits that ran count, and the
	 * goal moving on (an objective played, a trip, a letter) starts over */
	/* an answer the game refused (Shedungent's door: "Command me and
	 * entry shall be yours", whose answer is "shut up"; the model said
	 * "Yes" and the brain typed it at the door again and again): not
	 * offered for that question again, and the question asked anew */
	if (action->kind == LF_BRAIN_ACTION_REPLY && error != NULL && self->judgments.answer != NULL) {
		if (self->judgments.wrong != NULL)
			g_ptr_array_add(self->judgments.wrong, g_strdup(self->judgments.answer));
		g_clear_pointer(&self->judgments.answer, g_free);
	}
	/* a wait while the goal's run is under way waits for its clock (a
	 * target out of reach), which is the goal moving on: not idle */
	if (action->kind == LF_BRAIN_ACTION_WAIT && error == NULL && self->facts.goal_status != 1)
		memory->idle_waits++;
	else if (error == NULL && (counts_tries(action->kind) || action->kind == LF_BRAIN_ACTION_TRAVEL ||
	                           action->kind == LF_BRAIN_ACTION_READ || action->kind == LF_BRAIN_ACTION_JOIN ||
	                           action->kind == LF_BRAIN_ACTION_ASK_WORK || action->kind == LF_BRAIN_ACTION_ANSWER ||
	                           action->kind == LF_BRAIN_ACTION_COURT || action->kind == LF_BRAIN_ACTION_REPLY ||
	                           action->kind == LF_BRAIN_ACTION_UNLOCK ||
	                           action->kind == LF_BRAIN_ACTION_TRAIN || action->kind == LF_BRAIN_ACTION_DONATE ||
	                           action->kind == LF_BRAIN_ACTION_SELL || action->kind == LF_BRAIN_ACTION_BORROW ||
	                           action->kind == LF_BRAIN_ACTION_DEPOSIT ||
	                           action->kind == LF_BRAIN_ACTION_BUY_SPELL || action->kind == LF_BRAIN_ACTION_CURE)) {
		memory->idle_waits = 0;
		/* the clock now: an action may have passed days (a sentence served) */
		memory->idle_since = lf_session_get_world_time(self->session) != NULL ?
		                     (gint64)lf_world_time_to_seconds(lf_session_get_world_time(self->session)) :
		                     self->facts.game_seconds;
	}
	if (action->kind == LF_BRAIN_ACTION_CRIME)
		memory->crimes++;
	if (action->kind == LF_BRAIN_ACTION_RELOAD)
		memory->reloads++;
	if (action->kind == LF_BRAIN_ACTION_ASK_WORK && error != NULL) {
		/* nobody left with work: everyone may be asked again later (the
		 * buildings that walled the player in are kept) */
		g_hash_table_foreach_remove(memory->asked, not_a_trap, NULL);
		memory->work_failed_day = self->facts.day;
	}
}

/* a link a walk back out may take: doors (open, unlocked or lesser
 * locks) and the climbs of leaps, never a one-way drop or a long fall */
static gboolean
way_back_link(
	guint64  load_id,
	gpointer user_data
){
	(void)user_data;
	if (load_id == LF_NAV_MESH_DROP_ID || lf_nav_mesh_decode_fall(load_id, NULL))
		return FALSE;
	return TRUE;
}

/*
 * lf_brain_exit_reachable:
 * In a dungeon: whether the exit door is walked to from the feet without
 * a one-way drop.  A save made where it is not is a trap the loads of it
 * fall back into (Direnni Tower: the way to Medora drops a storey, and
 * the saves made in her chamber held every load there).  TRUE outside a
 * dungeon and when the navigator cannot tell.
 */
gboolean
lf_brain_exit_reachable(LfBrain *self)
{
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *path = NULL;
	LfWorld *world = lf_session_get_world(self->session);
	LfScene *scene;
	LfSceneObject *door;
	LfNavigator *grid;
	gfloat feet[3];
	gfloat at[3];
	gfloat normal[3];
	guint n;

	if (world == NULL || lf_world_get_space(world) != LF_SPACE_DUNGEON || (scene = lf_world_get_scene(world)) == NULL)
		return TRUE;
	grid = lf_navigator_ensure_for_world(world, &error);
	if (grid == NULL)
		return TRUE;
	lf_session_get_player_position(self->session, feet);
	door = lf_scene_find_closest_static_door(scene, feet, (gint)LF_STATIC_DOOR_TYPE_DUNGEON_EXIT);
	if (door == NULL || !lf_scene_object_get_static_door_world(door, at, normal))
		return TRUE;
	/* the floor in front of the door */
	at[0] += normal[0] * 1.0f;
	at[2] += normal[2] * 1.0f;
	if (!lf_navigator_project_near(grid, at, NULL, 2.0f, at))
		return TRUE;
	path = lf_navigator_find_path(grid, feet, at, 0, way_back_link, NULL, NULL, &n, NULL);
	return path != NULL && n >= 3;
}

/* the game saved to @slot: the brain's at a new stage (a death loads
 * it), the entry's at the door of a dungeon or building.  Never with a
 * foe near, dead, or poisoned: in Direnni Tower a trap's three poisons
 * were saved working on a player with 4 of 11 health, and every load
 * died within seconds and loaded the same save again */
static void
save_to(
	LfBrain     *self,
	const gchar *slot
){
	g_autoptr(JsonObject) params = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonNode) result = NULL;

	if (self->facts.n_foes > 0 || self->facts.dead || self->facts.poisons > 0 || !self->facts.have_world)
		return;
	/* never where the way out is lost (a pit, Medora's chamber) */
	if (!lf_brain_exit_reachable(self)) {
		g_debug("brain: save to %s skipped: no walk back to the exit from here", slot);
		return;
	}
	params = json_object_new();
	json_object_set_string_member(params, "slot", slot);
	json_object_set_string_member(params, "description", self->stage);
	result = lf_control_call_sync(self->control, "save", params, &error);
	if (result == NULL)
		g_debug("brain: save: %s", error != NULL ? error->message : "?");
}

/* the waypoint shows the door, the room, the person: the character's
 * own tier (a new game or a load resets it, so it is kept every think) */
static void
keep_exact_tier(LfBrain *self)
{
	LfQuestGuidance *guidance = lf_quest_guidance_attach(self->session);

	if (guidance != NULL && lf_quest_guidance_get_tier(guidance) != LF_QUEST_GUIDANCE_TIER_EXACT)
		lf_quest_guidance_set_character_tier(guidance, LF_QUEST_GUIDANCE_TIER_EXACT);
}

/* a quest whose open objectives changed moved on: its tries start over
 * (the certification's solver does the same when a run's state changes) */
static void
forget_moved_tries(LfBrain *self)
{
	LfBrainMemory *memory = &self->memory;
	guint i;

	for (i = 0; i < self->facts.n_quests; i++) {
		const LfBrainQuest *quest = &self->facts.quests[i];
		g_autofree gchar *key = g_strdup_printf("%" G_GUINT64_FORMAT, quest->uid);
		g_autofree gchar *prefix = g_strdup_printf("%" G_GUINT64_FORMAT ":", quest->uid);
		GString *signature = g_string_new(quest->journal);
		GHashTableIter iter;
		gpointer name;
		guint j;

		for (j = 0; j < quest->n_objs; j++)
			g_string_append_printf(signature, "\n%s%s", quest->objs[j].text, quest->objs[j].sited ? "@" : "");
		if (g_strcmp0(g_hash_table_lookup(memory->signatures, key), signature->str) == 0) {
			g_string_free(signature, TRUE);
			continue;
		}
		g_hash_table_replace(memory->signatures, g_steal_pointer(&key), g_string_free(signature, FALSE));
		g_hash_table_iter_init(&iter, memory->tries);
		while (g_hash_table_iter_next(&iter, &name, NULL))
			if (g_str_has_prefix(name, prefix))
				g_hash_table_iter_remove(&iter);
	}
}

static void
think(LfBrain *self)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *line = NULL;
	g_autofree gchar *previous = NULL;
	const gchar *stage;

	keep_exact_tier(self);
	watch_law(self);

	lf_brain_sense(self, &self->facts);

	/* the best material a foe met needed: remembered for the next shop */
	if (self->facts.need_metal > self->memory.need_metal)
		self->memory.need_metal = self->facts.need_metal;
	if (self->memory.idle_since < 0 && self->facts.have_world)
		self->memory.idle_since = self->facts.game_seconds;
	forget_moved_tries(self);
	(void)lf_brain_ask(self, self->questions, &self->facts, &self->goal, &self->judgments);
	stage = lf_brain_decide(&self->facts, &self->judgments, &self->goal, &self->memory, &self->action);
	/* the loads of the save at the door, counted as decided (a load ends
	 * the action it is: no outcome comes back for it) */
	if (self->action.kind == LF_BRAIN_ACTION_RELOAD && g_strcmp0(self->action.target, "brain-entry") == 0)
		self->memory.entry_traps++;
	/* a trap's way out loaded: the objective the focus walked into it
	 * stalls (the court list takes another first, rather than walking
	 * back into Medora's chamber of Direnni Tower after every load) */
	if ((self->action.kind == LF_BRAIN_ACTION_RELOAD || self->action.kind == LF_BRAIN_ACTION_RECALL) &&
	    g_strcmp0(stage, "trapped") == 0) {
		guint q;

		for (q = 0; q < self->facts.n_quests; q++) {
			const LfBrainQuest *quest = &self->facts.quests[q];
			g_autofree gchar *key = NULL;
			guint stalls;

			if (quest->uid != self->facts.focus || quest->objective == NULL || *quest->objective == '\0')
				continue;
			key = g_strdup_printf("stall:%s", quest->objective);
			stalls = GPOINTER_TO_UINT(g_hash_table_lookup(self->memory.bare_tries, key));
			g_hash_table_replace(self->memory.bare_tries, g_steal_pointer(&key),
			                     GUINT_TO_POINTER(MAX(stalls + 1, LF_BRAIN_STALLS_SWITCH)));
			/* ... at this level too (objective_stalled(): a run met
			 * Medora 32 times at level 3, each visit ended by a Recall
			 * out of her chamber, none by a wait) */
			key = g_strdup_printf("stall@%d:%s", self->facts.level, quest->objective);
			stalls = GPOINTER_TO_UINT(g_hash_table_lookup(self->memory.bare_tries, key));
			g_hash_table_replace(self->memory.bare_tries, g_steal_pointer(&key),
			                     GUINT_TO_POINTER(MAX(stalls + 1, LF_BRAIN_STALLS_SWITCH)));
		}
	}
	previous = g_strdup(self->stage);
	set_stage(self, stage);
	if (g_strcmp0(previous, self->stage) != 0 && g_strcmp0(self->stage, "done") != 0)
		save_to(self, SAVE_SLOT);
	/* just in through a door: the entry, the way out known to work */
	if (self->facts.have_world && self->facts.space != LF_SPACE_EXTERIOR && self->last_space == LF_SPACE_EXTERIOR)
		save_to(self, ENTRY_SLOT);
	self->last_space = self->facts.space;
	if (self->action.kind == LF_BRAIN_ACTION_NONE)
		return;
	self->n_decisions++;
	line = g_strdup_printf("%s%s%s: %s", lf_brain_action_kind_nick(self->action.kind),
	                       self->action.target != NULL ? " " : "",
	                       self->action.target != NULL ? self->action.target : "",
	                       self->action.why != NULL ? self->action.why : "");
	record(self, line);
	switch (self->action.kind) {
	case LF_BRAIN_ACTION_DONE:
		finish(self, LF_BRAIN_STATE_DONE, self->action.why);
		return;
	case LF_BRAIN_ACTION_FAIL:
		finish(self, LF_BRAIN_STATE_FAILED, self->action.why);
		return;
	default:
		break;
	}
	self->acting = lf_brain_act(self, &self->action, &error);
	if (!self->acting)
		ended(self, error);
}

static gboolean
on_tick(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBrain *self = LF_BRAIN(user_data);
	gdouble every = 0.25;
	gdouble now;

	(void)event;
	if (self->state != LF_BRAIN_STATE_PLAYING || self->session == NULL)
		return FALSE;
	if (self->acting) {
		g_autoptr(GError) error = NULL;

		if (lf_brain_act_poll(self, &error))
			return FALSE;
		self->acting = FALSE;
		ended(self, error);
	}
	now = lf_session_get_time(self->session);
	if (now < self->next_think)
		return FALSE;
	g_object_get(lf_session_get_config(self->session), "brain-think-seconds", &every, NULL);
	self->next_think = now + every;
	think(self);
	return FALSE;
}

/* brain.replay names a journal */
static gboolean
has_replay(LfBrain *self)
{
	g_autofree gchar *replay = NULL;

	g_object_get(lf_session_get_config(self->session), "brain-replay", &replay, NULL);
	return replay != NULL && *replay != '\0';
}

gboolean
lf_brain_start(
	LfBrain      *self,
	const gchar  *goal,
	GError      **error
){
	g_autofree gchar *setting = NULL;
	LfBrainGoal parsed;

	g_return_val_if_fail(LF_IS_BRAIN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "brain: the session is gone");
		return FALSE;
	}
	if (goal == NULL) {
		g_object_get(lf_session_get_config(self->session), "brain-goal", &setting, NULL);
		goal = setting;
	}
	if (!lf_brain_goal_parse(goal, &parsed, error))
		return FALSE;
	if (self->decider == NULL && !lf_brain_is_built_in() && !has_replay(self)) {
		lf_brain_goal_clear(&parsed);
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "brain: built without decision models (make AI=1), and no decider was given");
		return FALSE;
	}
	if (!ensure_questions(self, error)) {
		lf_brain_goal_clear(&parsed);
		return FALSE;
	}

	/* a fresh play */
	lf_brain_act_cancel(self);
	lf_brain_goal_clear(&self->goal);
	self->goal = parsed;
	lf_brain_memory_clear(&self->memory);
	lf_brain_memory_init(&self->memory);
	lf_brain_judgments_clear(&self->judgments);
	g_clear_pointer(&self->message, g_free);
	self->acting = FALSE;
	self->next_think = 0.0;
	self->n_decisions = 0;
	self->n_questions = 0;
	g_hash_table_remove_all(self->met);
	g_free(self->stage);
	self->stage = g_strdup("start");

	/* the hands: the session's control layer, else the brain's own */
	if (self->control == NULL) {
		self->control = lf_control_get_for_session(self->session);
		if (self->control == NULL) {
			self->control = lf_control_new(lf_session_get_config(self->session), lf_session_get_hooks(self->session));
			lf_control_set_session(self->control, self->session);
			self->own_control = TRUE;
		}
	}
	/* waypoint steps across the map end at the travel step: the brain travels */
	lf_agent_set_travel(lf_agent_ensure_for_session(self->session), LF_AGENT_TRAVEL_STOP);

	self->state = LF_BRAIN_STATE_PLAYING;
	self->memory.idle_since = -1;
	g_message("brain: playing for '%s' (%s%s%s)", self->goal.text, lrg_decider_get_provider(self->decider),
	          lrg_decider_get_model(self->decider) != NULL ? ", " : "",
	          lrg_decider_get_model(self->decider) != NULL ? lrg_decider_get_model(self->decider) : "");

	/* no character yet: created now, before the first tick */
	lf_brain_sense(self, &self->facts);
	/* the opening plays the creation; any goal creates a character
	 * suited to it (the model's class) in place of a new game's default
	 * "Nameless" one: a guild takes members whose skills suit it */
	if (self->goal.kind == LF_BRAIN_GOAL_OPENING ||
	    g_strcmp0(lf_session_get_player_name(self->session), "Nameless") == 0)
		self->facts.chargen = TRUE;
	if (self->facts.chargen) {
		g_autoptr(GError) local = NULL;

		set_stage(self, "character");
		(void)lf_brain_ask(self, self->questions, &self->facts, &self->goal, &self->judgments);
		record(self, self->judgments.chargen_class);
		if (!create_character(self, self->judgments.chargen_class, &local)) {
			finish(self, LF_BRAIN_STATE_FAILED, local->message);
			g_propagate_error(error, g_steal_pointer(&local));
			return FALSE;
		}
	}
	return TRUE;
}

void
lf_brain_stop(LfBrain *self)
{
	g_return_if_fail(LF_IS_BRAIN(self));

	if (self->state != LF_BRAIN_STATE_PLAYING)
		return;
	if (self->questions != NULL)
		lrg_decision_brain_cancel(self->questions);
	finish(self, LF_BRAIN_STATE_STOPPED, "stopped");
}

/* =========================================================================
 * What the parts share
 * ========================================================================= */

LfSession *
lf_brain_get_session(LfBrain *self)
{
	return self->session;
}

LfControl *
lf_brain_get_control(LfBrain *self)
{
	return self->control;
}

const LfBrainGoal *
lf_brain_get_goal_parsed(LfBrain *self)
{
	return &self->goal;
}

LfBrainMemory *
lf_brain_get_memory(LfBrain *self)
{
	return &self->memory;
}

const LfBrainJudgments *
lf_brain_get_judgments(LfBrain *self)
{
	return &self->judgments;
}

gboolean
lf_brain_get_prompt(
	LfBrain      *self,
	guint64      *uid,
	guint        *prompt,
	const gchar **quest,
	const gchar **text
){
	if (!self->has_prompt)
		return FALSE;
	*uid = self->prompt_uid;
	*prompt = self->prompt_id;
	*quest = self->prompt_quest;
	*text = self->prompt_text;
	return TRUE;
}

void
lf_brain_forget_prompt(LfBrain *self)
{
	self->has_prompt = FALSE;
}

const gchar *
lf_brain_get_last_message(LfBrain *self)
{
	return self->last_message;
}

const gchar *
lf_brain_get_ending(LfBrain *self)
{
	return self->ending;
}

gboolean
lf_brain_get_quest_end(
	LfBrain  *self,
	guint64   uid,
	gboolean *success
){
	g_autofree gchar *key = g_strdup_printf("%" G_GUINT64_FORMAT, uid);
	gint value = GPOINTER_TO_INT(g_hash_table_lookup(self->ended, key));

	if (value == 0)
		return FALSE;
	*success = value == 2;
	return TRUE;
}

gboolean
lf_brain_has_met(
	LfBrain *self,
	guint64  uid
){
	g_autofree gchar *key = g_strdup_printf("%" G_GUINT64_FORMAT, uid);

	return g_hash_table_contains(self->met, key);
}

/* =========================================================================
 * The public getters
 * ========================================================================= */

guint64
lf_brain_get_goal_uid(LfBrain *self)
{
	g_return_val_if_fail(LF_IS_BRAIN(self), 0);
	return self->facts.goal_uid != 0 ? self->facts.goal_uid : self->memory.goal_uid;
}

gboolean
lf_brain_is_playing(LfBrain *self)
{
	g_return_val_if_fail(LF_IS_BRAIN(self), FALSE);
	return self->state == LF_BRAIN_STATE_PLAYING;
}

LfBrainState
lf_brain_get_state(LfBrain *self)
{
	g_return_val_if_fail(LF_IS_BRAIN(self), LF_BRAIN_STATE_IDLE);
	return self->state;
}

const gchar *
lf_brain_get_goal(LfBrain *self)
{
	g_return_val_if_fail(LF_IS_BRAIN(self), NULL);
	return self->goal.text;
}

const gchar *
lf_brain_get_message(LfBrain *self)
{
	g_return_val_if_fail(LF_IS_BRAIN(self), NULL);
	return self->message;
}

const gchar *
lf_brain_get_stage(LfBrain *self)
{
	g_return_val_if_fail(LF_IS_BRAIN(self), "idle");
	return self->stage;
}

guint
lf_brain_get_n_decisions(LfBrain *self)
{
	g_return_val_if_fail(LF_IS_BRAIN(self), 0);
	return self->n_decisions;
}

guint
lf_brain_get_n_questions(LfBrain *self)
{
	g_return_val_if_fail(LF_IS_BRAIN(self), 0);
	return self->n_questions;
}

const gchar *
lf_brain_get_decision(
	LfBrain *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_BRAIN(self), NULL);
	return g_queue_peek_nth(&self->decisions, index);
}

/* a YAML scalar, double-quoted */
static void
yaml_string(
	GString     *out,
	const gchar *text
){
	const gchar *p;

	g_string_append_c(out, '"');
	for (p = text != NULL ? text : ""; *p != '\0'; p++) {
		if (*p == '"' || *p == '\\')
			g_string_append_c(out, '\\');
		if (*p == '\n')
			g_string_append(out, "\\n");
		else
			g_string_append_c(out, *p);
	}
	g_string_append_c(out, '"');
}

gchar *
lf_brain_dup_status(LfBrain *self)
{
	GString *out;
	guint i;

	g_return_val_if_fail(LF_IS_BRAIN(self), NULL);

	out = g_string_new(NULL);
	g_string_append_printf(out, "state: %s\n", lf_enum_to_nick(LF_TYPE_BRAIN_STATE, (gint)self->state));
	g_string_append(out, "goal: ");
	yaml_string(out, self->goal.text);
	g_string_append(out, "\nstage: ");
	yaml_string(out, self->stage);
	g_string_append(out, "\nmessage: ");
	yaml_string(out, self->message);
	g_string_append_printf(out, "\nacting: %s\n", self->acting ? lf_brain_action_kind_nick(self->action.kind) : "none");
	g_string_append_printf(out, "decisions: %u\nquestions: %u\n", self->n_decisions, self->n_questions);
	if (self->decider != NULL) {
		g_string_append(out, "provider: ");
		yaml_string(out, lrg_decider_get_provider(self->decider));
		g_string_append(out, "\nmodel: ");
		yaml_string(out, lrg_decider_get_model(self->decider));
		g_string_append_c(out, '\n');
	}
	g_string_append_printf(out, "idle_waits: %u\ncrimes: %u\nreloads: %u\n", self->memory.idle_waits,
	                       self->memory.crimes, self->memory.reloads);
	g_string_append(out, "last:\n");
	for (i = 0; i < 12 && i < g_queue_get_length(&self->decisions); i++) {
		g_string_append(out, "  - ");
		yaml_string(out, g_queue_peek_nth(&self->decisions, i));
		g_string_append_c(out, '\n');
	}
	return g_string_free(out, FALSE);
}

gchar *
lf_brain_dup_facts(LfBrain *self)
{
	g_return_val_if_fail(LF_IS_BRAIN(self), NULL);

	if (self->session != NULL && self->state != LF_BRAIN_STATE_PLAYING)
		lf_brain_sense(self, &self->facts);
	return lf_brain_facts_to_json(&self->facts, &self->goal);
}

gchar *
lf_brain_run_command(
	LfBrain      *self,
	const gchar  *line,
	GError      **error
){
	g_auto(GStrv) words = NULL;
	const gchar *verb;
	const gchar *rest;

	g_return_val_if_fail(LF_IS_BRAIN(self), NULL);

	line = line != NULL ? line : "";
	while (*line == ' ')
		line++;
	words = g_strsplit(line, " ", 2);
	verb = words[0] != NULL && *words[0] != '\0' ? words[0] : "status";
	rest = words[0] != NULL && words[1] != NULL ? words[1] : NULL;
	if (g_strcmp0(verb, "start") == 0) {
		if (!lf_brain_start(self, rest != NULL && *rest != '\0' ? rest : NULL, error))
			return NULL;
		return g_strdup_printf("brain: playing for '%s'", self->goal.text);
	}
	if (g_strcmp0(verb, "stop") == 0) {
		lf_brain_stop(self);
		return g_strdup("brain: stopped");
	}
	if (g_strcmp0(verb, "status") == 0)
		return lf_brain_dup_status(self);
	if (g_strcmp0(verb, "facts") == 0)
		return lf_brain_dup_facts(self);
	if (g_strcmp0(verb, "decisions") == 0) {
		GString *out = g_string_new(NULL);
		guint i;

		for (i = 0; i < g_queue_get_length(&self->decisions); i++)
			g_string_append_printf(out, "%s\n", (const gchar *)g_queue_peek_nth(&self->decisions, i));
		return g_string_free(out, FALSE);
	}
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "brain: unknown command '%s' (start [GOAL], stop, status, facts, decisions)", verb);
	return NULL;
}

/* =========================================================================
 * Replay
 * ========================================================================= */

/* a request without its model, as the key the replay answers by */
static gchar *
replay_key(JsonNode *request)
{
	g_autoptr(JsonNode) copy = NULL;

	if (request == NULL || !JSON_NODE_HOLDS_OBJECT(request))
		return NULL;
	copy = json_node_copy(request);
	json_object_remove_member(json_node_get_object(copy), "model");
	return json_to_string(copy, FALSE);
}

static gchar *
replay_answer(
	LrgDecider   *decider,
	const gchar  *request_json,
	gpointer      user_data,
	GError      **error
){
	GHashTable *answers = user_data;
	g_autoptr(JsonNode) request = NULL;
	g_autofree gchar *key = NULL;
	const gchar *answer;

	(void)decider;
	request = json_from_string(request_json, error);
	if (request == NULL)
		return NULL;
	key = replay_key(request);
	answer = key != NULL ? g_hash_table_lookup(answers, key) : NULL;
	if (answer == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "replay: the journal never answered this request");
		return NULL;
	}
	return g_strdup(answer);
}

gpointer
lf_brain_replay_decider_new(
	const gchar  *journal,
	GError      **error
){
	g_autofree gchar *contents = NULL;
	g_auto(GStrv) lines = NULL;
	GHashTable *answers;
	guint i;

	g_return_val_if_fail(journal != NULL, NULL);

	if (!g_file_get_contents(journal, &contents, NULL, error))
		return NULL;
	answers = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	lines = g_strsplit(contents, "\n", -1);
	for (i = 0; lines[i] != NULL; i++) {
		g_autoptr(JsonNode) node = NULL;
		JsonObject *object;
		gchar *key;

		if (*lines[i] == '\0')
			continue;
		node = json_from_string(lines[i], NULL);
		if (node == NULL || !JSON_NODE_HOLDS_OBJECT(node))
			continue;
		object = json_node_get_object(node);
		if (!json_object_has_member(object, "request") || !json_object_has_member(object, "response"))
			continue;
		key = replay_key(json_object_get_member(object, "request"));
		if (key == NULL)
			continue;
		g_hash_table_replace(answers, key, json_to_string(json_object_get_member(object, "response"), FALSE));
	}
	if (g_hash_table_size(answers) == 0) {
		g_hash_table_unref(answers);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "replay: %s holds no answers", journal);
		return NULL;
	}
	return lrg_decider_new_scripted(replay_answer, answers, (GDestroyNotify)g_hash_table_unref);
}

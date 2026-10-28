/*
 * lf-brain.h - the brain: a decision model plays the game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M24.  #LfBrain plays the session's character towards a goal (a guild's
 * first quest, the main quest, an ending, free play) the way a player
 * does: it senses what the player can see (the vitals, the people and
 * foes near, the quest log and its objectives, the prompt on the screen,
 * the conversation's topics), asks a decision model (libregnum's
 * #LrgDecider: TypeSafe's Jev, a local Ollama model, or a scripted one
 * in tests and replays) the judgments only a reader of the game's text
 * can make (what a prompt asks and whether the goal wants a yes, which
 * class suits the goal, whether a fight is to be fled, what to do with
 * an item), decides in code (lf_brain_decide(): a table of priorities
 * over those facts and judgments) and acts through the player's own
 * paths: the agent (#LfAgent: walking, the quest waypoint, fights,
 * loot), the conversation, the travel map, the guild's services, the
 * inventory.  It never teleports and never sets a quest's task.
 *
 * The brain ticks from the session's pre-update hook, so a windowed game
 * and a headless session (`--headless`, `--no-window --script`) play it
 * alike.  While it waits for an answer it needs it holds the session's
 * tick (the game time does not run on without it), which keeps a run
 * with the same answers the same run: the replay decider
 * (lf_brain_replay_decider_new()) plays a journal back without a model.
 *
 * See docs/brain/.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BRAIN_H
#define LF_BRAIN_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"

G_BEGIN_DECLS

/**
 * LfBrainState:
 * @LF_BRAIN_STATE_IDLE: not started
 * @LF_BRAIN_STATE_PLAYING: playing towards its goal
 * @LF_BRAIN_STATE_DONE: the goal was reached
 * @LF_BRAIN_STATE_FAILED: the goal cannot be reached (see
 *   lf_brain_get_message())
 * @LF_BRAIN_STATE_STOPPED: lf_brain_stop() stopped it
 *
 * How the brain's play goes; the nicks are what lf.brain.state() returns.
 */
typedef enum {
	LF_BRAIN_STATE_IDLE,
	LF_BRAIN_STATE_PLAYING,
	LF_BRAIN_STATE_DONE,
	LF_BRAIN_STATE_FAILED,
	LF_BRAIN_STATE_STOPPED
} LfBrainState;

GType lf_brain_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BRAIN_STATE (lf_brain_state_get_type())

#define LF_TYPE_BRAIN (lf_brain_get_type())

G_DECLARE_FINAL_TYPE(LfBrain, lf_brain, LF, BRAIN, GObject)

/**
 * lf_brain_is_built_in:
 *
 * Returns: whether this build asks decision models (an AI build,
 *   `make AI=1`); without, only a scripted decider given with
 *   lf_brain_set_decider() plays
 */
gboolean
lf_brain_is_built_in(void);

/**
 * lf_brain_ensure_for_session:
 * @session: a session
 *
 * The session's brain, created on first use (object data of @session,
 * dropped with it).
 *
 * Returns: (transfer none): the brain
 */
LfBrain *
lf_brain_ensure_for_session(LfSession *session);

/**
 * lf_brain_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's brain when one was
 *   created
 */
LfBrain *
lf_brain_get_for_session(LfSession *session);

/**
 * lf_brain_set_decider:
 * @self: an #LfBrain
 * @decider: (nullable) (type GObject): an #LrgDecider, %NULL for the
 *   one the settings name (brain.provider, brain.model)
 *
 * The decision model the brain asks from its next start (a scripted
 * decider in tests, the replay decider for a journal).
 */
void
lf_brain_set_decider(
	LfBrain  *self,
	gpointer  decider
);

/**
 * lf_brain_set_journal:
 * @self: an #LfBrain
 * @path: (nullable): a JSON-lines file, %NULL for brain.journal
 *
 * Where the next start journals its questions; "none" journals nothing.
 */
void
lf_brain_set_journal(
	LfBrain     *self,
	const gchar *path
);

/**
 * lf_brain_start:
 * @self: an #LfBrain
 * @goal: (nullable): the goal (docs/brain/goals.org): "play",
 *   "opening", "guild:The Fighters Guild", "daedra:Hircine",
 *   "mainquest", "ending:Blades"; %NULL for brain.goal
 * @error: return location for a #GError
 *
 * Starts playing towards @goal (a brain already playing takes the new
 * goal).
 *
 * Returns: %TRUE when it plays; %FALSE with %LF_ERROR_UNSUPPORTED when
 *   the build asks no models and no decider was given, or the model
 *   cannot be reached, %LF_ERROR_INVALID_DATA for a goal it does not
 *   know
 */
gboolean
lf_brain_start(
	LfBrain      *self,
	const gchar  *goal,
	GError      **error
);

/**
 * lf_brain_stop:
 * @self: an #LfBrain
 *
 * Stops playing: the agent's goal and the questions in flight are
 * cancelled; the state becomes %LF_BRAIN_STATE_STOPPED.
 */
void
lf_brain_stop(LfBrain *self);

/**
 * lf_brain_is_playing:
 * @self: an #LfBrain
 *
 * Returns: %TRUE while it plays
 */
gboolean
lf_brain_is_playing(LfBrain *self);

/**
 * lf_brain_get_state:
 * @self: an #LfBrain
 *
 * Returns: how the play goes or went
 */
LfBrainState
lf_brain_get_state(LfBrain *self);

/**
 * lf_brain_get_goal:
 * @self: an #LfBrain
 *
 * Returns: (transfer none) (nullable): the goal played for, or the last
 */
const gchar *
lf_brain_get_goal(LfBrain *self);

/**
 * lf_brain_get_message:
 * @self: an #LfBrain
 *
 * Returns: (transfer none) (nullable): why it failed, or how the goal
 *   was reached
 */
const gchar *
lf_brain_get_message(LfBrain *self);

/**
 * lf_brain_get_stage:
 * @self: an #LfBrain
 *
 * Returns: (transfer none): the stage of the goal it is at
 *   ("leave-the-hold", "join", "quest", ...)
 */
const gchar *
lf_brain_get_stage(LfBrain *self);

/**
 * lf_brain_get_goal_uid:
 * @self: an #LfBrain
 *
 * Returns: the quest run the goal plays (the guild's work, the
 *   initiation, Brisienna's letter), 0 before there is one
 */
guint64
lf_brain_get_goal_uid(LfBrain *self);

/**
 * lf_brain_get_n_decisions:
 * @self: an #LfBrain
 *
 * Returns: the decisions taken since the start
 */
guint
lf_brain_get_n_decisions(LfBrain *self);

/**
 * lf_brain_get_n_questions:
 * @self: an #LfBrain
 *
 * Returns: the questions asked of the model since the start (cached
 *   answers count too)
 */
guint
lf_brain_get_n_questions(LfBrain *self);

/**
 * lf_brain_get_decision:
 * @self: an #LfBrain
 * @index: 0 for the newest
 *
 * Returns: (transfer none) (nullable): one of the last decisions, as
 *   "TIME STAGE ACTION: WHY" (the newest 64 are kept)
 */
const gchar *
lf_brain_get_decision(
	LfBrain *self,
	guint    index
);

/**
 * lf_brain_dup_status:
 * @self: an #LfBrain
 *
 * Returns: (transfer full): the brain's state as YAML (state, goal,
 *   stage, the action running, counts, the model, the last decisions)
 */
gchar *
lf_brain_dup_status(LfBrain *self);

/**
 * lf_brain_dup_facts:
 * @self: an #LfBrain
 *
 * Returns: (transfer full): what the brain sensed last, as the JSON
 *   state it gives the model
 */
gchar *
lf_brain_dup_facts(LfBrain *self);

/**
 * lf_brain_run_command:
 * @self: an #LfBrain
 * @line: a brain command: "start [GOAL]", "stop", "status", "facts",
 *   "decisions"
 * @error: return location for a #GError
 *
 * The console's, the control socket's and the scripts' `brain` command.
 *
 * Returns: (transfer full) (nullable): what to print
 */
gchar *
lf_brain_run_command(
	LfBrain      *self,
	const gchar  *line,
	GError      **error
);

/**
 * lf_brain_replay_decider_new:
 * @journal: a brain journal (JSON lines)
 * @error: return location for a #GError
 *
 * A scripted decider (lrg_decider_new_scripted()) answering every
 * request the journal answered with the journal's answer; a request it
 * never saw fails (the replay went another way).
 *
 * Returns: (transfer full) (nullable) (type GObject): an #LrgDecider,
 *   %NULL with the read's error
 */
gpointer
lf_brain_replay_decider_new(
	const gchar  *journal,
	GError      **error
);

G_END_DECLS

#endif /* LF_BRAIN_H */

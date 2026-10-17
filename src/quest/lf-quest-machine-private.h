/*
 * lf-quest-machine-private.h - quest machine internals shared by the
 * machine (lf-quest-machine.c) and its opcode handlers
 * (lf-quest-machine-ops.c)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not scanned.  Tests may include it (after
 * librefall.h) to inspect run-time state.
 */

#ifndef LF_QUEST_MACHINE_PRIVATE_H
#define LF_QUEST_MACHINE_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* Task.cs: triggered, prevTriggered, dropped */
typedef struct {
	gboolean triggered;
	gboolean prev_triggered;
	gboolean dropped;
} LfQuestTaskState;

/*
 * ActionTemplate.IsComplete plus the per-class fields the handlers
 * need, folded into three integers and a flag:
 *   create-foe: a last spawn time, b spawn count, c spawn pending
 *   play-sound: a last played time, b times played
 *   give-pc:    flag waiting for town, a ticks until the offer
 *   run-quest:  flag started, a the child run's uid
 *   pc-at, dropped-item-at-place: flag message shown
 */
typedef struct {
	gboolean complete;
	gboolean flag;
	gint64   a;
	gint64   b;
	gint64   c;
} LfQuestActionState;

/* QuestResource, Clock, Foe, Item and Person run-time state */
typedef struct {
	gboolean        clicked;
	guint           flags;          /* LfQuestResourceFlags */
	gboolean        bound;
	LfQuestBinding  binding;
	/* clocks */
	gboolean        clock_enabled;
	gboolean        clock_finished;
	gint            clock_start;
	gint            clock_remaining;
	guint64         clock_sample;
	/* foes */
	gint            kills;
	gboolean        injured;
	/* items */
	gboolean        used;
	gboolean        dropped;
	gboolean        watching;
	gboolean        allow_drop;
} LfQuestResourceState;

/* Quest.LogEntry */
typedef struct {
	guint    step;
	guint    message;
	guint64  time;
} LfQuestLogStep;

/* one running quest (Quest.cs) */
typedef struct {
	guint64                uid;
	LfQuest               *quest;
	LfQuestTaskState      *tasks;
	LfQuestActionState    *actions;
	LfQuestResourceState  *resources;
	gboolean               started;
	gboolean               bound;       /* resources bound (run_bind) */
	gboolean               held;        /* prepared offer: bound, not started */
	gboolean               suspended;   /* U8.2: set aside (abandoned), not saved here */
	gboolean               complete;
	gboolean               success;
	gboolean               tombstoned;
	gboolean               quest_break;
	guint64                start_time;
	guint64                tombstone_time;
	gint                   ticks_to_end;
	GArray                *log;         /* LfQuestLogStep */
	GArray                *once;        /* guint: messages shown once */
	GArray                *rearms;      /* guint: resources to rearm */
} LfQuestRun;

/* a question waiting for the player (Prompt, PromptMulti) */
typedef struct {
	guint    id;
	guint64  uid;
	guint    n_buttons;
	gint     buttons[4];
	gint     tasks[4];
} LfQuestPrompt;

struct _LfQuestMachine {
	GObject                  parent_instance;

	LfQuestWorld            *world;
	GPtrArray               *runs;          /* LfQuestRun, oldest first */
	GPtrArray               *prompts;       /* LfQuestPrompt */
	guint64                  next_uid;
	guint                    next_prompt;
	guint64                  rng;
	gdouble                  accumulator;
	gboolean                 clocks_countdown;
	gboolean                 globals[LF_QUEST_GLOBAL_VAR_COUNT];

	LfQuestMachineLoadFunc   loader;
	gpointer                 loader_data;
	GDestroyNotify           loader_destroy;

	/* events that last until the end of the next tick */
	gint                     npc_clicked;   /* faction, -1 none */
	gint                     spell_cast;    /* spell id, -1 none */
	gchar                   *effect_cast;
	/* WhenPcEntersExits location types, -1 none */
	gint                     location_current;
	gint                     location_previous;
};

/* --- machine services the handlers use (lf-quest-machine.c) --- */

/* uniform integer in [low, high] from the machine's generator */
gint
lf_quest_machine_random_range(
	LfQuestMachine *self,
	gint            low,
	gint            high
);

/* the run with @uid, or NULL */
LfQuestRun *
lf_quest_machine_find_run(
	LfQuestMachine *self,
	guint64         uid
);

/* Task.IsTriggered (reads the global for global-var tasks) */
gboolean
lf_quest_machine_task_get(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           task
);

/* Task.IsTriggered setter: global link, dropped, rearm on clear */
void
lf_quest_machine_task_set(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           task,
	gboolean        value
);

/* Task.Drop */
void
lf_quest_machine_task_drop(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           task
);

/* Quest.ShowMessagePopup: expands and shows a message, optionally once */
void
lf_quest_machine_show_message(
	LfQuestMachine     *self,
	LfQuestRun         *run,
	guint               message,
	LfQuestMessageKind  kind,
	gboolean            once_per_quest
);

/* Quest.EndQuest: complete two ticks later; faction reputation */
void
lf_quest_machine_end_run(
	LfQuestMachine *self,
	LfQuestRun     *run
);

/* Quest.AddLogStep / RemoveLogStep */
void
lf_quest_machine_add_log_step(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           step,
	guint           message
);

void
lf_quest_machine_remove_log_step(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           step
);

/* Clock.StartTimer / StopTimer */
void
lf_quest_machine_clock_start(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           clock
);

void
lf_quest_machine_clock_stop(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           clock
);

/* reports a resource's flags to the world */
void
lf_quest_machine_resource_flags_changed(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           resource
);

/* a person's faction: the binding's, else the classic faction id */
gint
lf_quest_machine_person_faction(
	LfQuestRun *run,
	guint       person
);

/* registers a prompt and shows it; returns its id */
guint
lf_quest_machine_add_prompt(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           message,
	const gint     *buttons,
	const gint     *tasks,
	guint           n_buttons
);

/* loads @name with the loader and schedules it; 0 (logged) on failure */
guint64
lf_quest_machine_schedule_by_name(
	LfQuestMachine *self,
	const gchar    *name
);

/* Quest.ScheduleClickRearm */
void
lf_quest_machine_schedule_rearm(
	LfQuestRun *run,
	guint       resource
);

/* --- opcode handlers (lf-quest-machine-ops.c) --- */

/* ActionTemplate.CheckTrigger for a condition opcode */
gboolean
lf_quest_op_check(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	guint                task,
	const LfQuestAction *action
);

/* ActionTemplate.Update for an action opcode */
void
lf_quest_op_update(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	guint                task,
	const LfQuestAction *action
);

/* ActionTemplate.InitialiseOnSet */
void
lf_quest_op_initialise_on_set(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
);

/* ActionTemplate.RearmAction (incl. MuteNpc and PlaySound overrides) */
void
lf_quest_op_rearm(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
);

/* action set-up when the quest starts (PlaySound's start time) */
void
lf_quest_op_prepare(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
);

G_END_DECLS

#endif /* LF_QUEST_MACHINE_PRIVATE_H */

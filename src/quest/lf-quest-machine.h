/*
 * lf-quest-machine.h - the quest virtual machine
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QUEST_MACHINE_H
#define LF_QUEST_MACHINE_H

#include <glib-object.h>
#include "quest/lf-quest.h"
#include "quest/lf-quest-world.h"

G_BEGIN_DECLS

/**
 * LF_QUEST_MACHINE_TICKS_PER_SECOND:
 *
 * How often lf_quest_machine_update() ticks the quests (Daggerfall
 * Unity's QuestMachine runs at 10 Hz).
 */
#define LF_QUEST_MACHINE_TICKS_PER_SECOND (10)

/**
 * LF_QUEST_TOMBSTONE_SECONDS:
 *
 * How long a finished quest stays queryable (one game week) before the
 * machine forgets it.
 */
#define LF_QUEST_TOMBSTONE_SECONDS (604800)

/**
 * LfQuestStatus:
 * @LF_QUEST_STATUS_NONE: no such quest run
 * @LF_QUEST_STATUS_SCHEDULED: starts on the next tick
 * @LF_QUEST_STATUS_ACTIVE: running
 * @LF_QUEST_STATUS_COMPLETE: ended this tick, about to be tombstoned
 * @LF_QUEST_STATUS_TOMBSTONED: finished; kept for a week of game time
 *
 * Where a quest run is in its life.
 */
typedef enum {
	LF_QUEST_STATUS_NONE,
	LF_QUEST_STATUS_SCHEDULED,
	LF_QUEST_STATUS_ACTIVE,
	LF_QUEST_STATUS_COMPLETE,
	LF_QUEST_STATUS_TOMBSTONED
} LfQuestStatus;

GType lf_quest_status_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_STATUS (lf_quest_status_get_type())

#define LF_TYPE_QUEST_LOG_ENTRY (lf_quest_log_entry_get_type())

/**
 * LfQuestLogEntry:
 * @uid: the quest run
 * @quest: the quest name
 * @step: the journal step
 * @message: the message id
 * @time: game seconds when the step was logged
 * @lines: (array zero-terminated=1): the message text, macros expanded
 *
 * One journal (quest log) step.  A boxed type.
 */
typedef struct {
	guint64   uid;
	gchar    *quest;
	guint     step;
	guint     message;
	guint64   time;
	gchar   **lines;
} LfQuestLogEntry;

GType
lf_quest_log_entry_get_type(void) G_GNUC_CONST;

/**
 * lf_quest_log_entry_copy:
 * @entry: an #LfQuestLogEntry
 *
 * Returns: (transfer full): a deep copy
 */
LfQuestLogEntry *
lf_quest_log_entry_copy(const LfQuestLogEntry *entry);

/**
 * lf_quest_log_entry_free:
 * @entry: (nullable): an #LfQuestLogEntry
 */
void
lf_quest_log_entry_free(LfQuestLogEntry *entry);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQuestLogEntry, lf_quest_log_entry_free)

#define LF_TYPE_QUEST_MACHINE (lf_quest_machine_get_type())

G_DECLARE_FINAL_TYPE(LfQuestMachine, lf_quest_machine, LF, QUEST_MACHINE, GObject)

/**
 * LfQuestMachineLoadFunc:
 * @machine: the machine
 * @name: a quest name ("S0000999", "_BRISIEN")
 * @user_data: the data given to lf_quest_machine_set_loader()
 * @error: return location for a #GError
 *
 * Loads a quest by name: "start quest" / "run quest" actions,
 * lf_quest_machine_start_quest_by_name() and restoring a save use it.
 *
 * Returns: (transfer full) (nullable): the quest, or %NULL with an error
 */
typedef LfQuest *(*LfQuestMachineLoadFunc)(LfQuestMachine  *machine,
                                           const gchar     *name,
                                           gpointer         user_data,
                                           GError         **error);

/**
 * LfQuestMachine:
 *
 * Runs quests (#LfQuest) against an #LfQuestWorld, the way Daggerfall
 * Unity's QuestMachine does (Questing/QuestMachine.cs, Quest.cs,
 * Task.cs, Clock.cs and the action classes, MIT; see
 * docs/quests/vm.org):
 *
 * - lf_quest_machine_update() ticks at 10 Hz; each tick starts
 *   scheduled quests, updates every active quest, tombstones quests
 *   that ended and forgets tombstones a game week old;
 * - a quest update ticks its clocks, then runs its tasks in order:
 *   conditions set (and always-on conditions also clear) their task,
 *   actions run while their task is set and complete unless the task
 *   clears and lets them rearm; persist-until tasks run until their
 *   target is set; global-var tasks mirror the 64 global variables;
 * - every one of the IR opcodes has a handler; those that need systems
 *   (towns, NPCs, talk, factions, spells) delegate to the world.
 *
 * Game events reach the machine through lf_quest_machine_click(),
 * lf_quest_machine_foe_killed() and friends; questions answered by the
 * player through lf_quest_machine_answer_prompt().  All run-time state
 * (tasks, actions, resources, clocks, journal, globals, pending
 * prompts, the random generator) saves to a #GVariant and restores
 * against the same quests.
 */

/**
 * LfQuestMachine::quest-started:
 * @machine: the machine
 * @uid: the quest run
 * @name: the quest name
 *
 * A quest started (its start-up task is set).
 */

/**
 * LfQuestMachine::quest-ended:
 * @machine: the machine
 * @uid: the quest run
 * @name: the quest name
 * @success: %TRUE when the quest succeeded (give pc ran)
 *
 * A quest ended and was tombstoned.
 */

/**
 * LfQuestMachine::task-changed:
 * @machine: the machine
 * @uid: the quest run
 * @task: the task name
 * @set: the new value
 *
 * A task was set or cleared.
 */

/**
 * LfQuestMachine::message:
 * @machine: the machine
 * @uid: the quest run
 * @message: the message id
 * @kind: the #LfQuestMessageKind
 *
 * A quest message was shown (after lf_quest_world_show_message()).
 */

/**
 * LfQuestMachine::journal-changed:
 * @machine: the machine
 * @uid: the quest run
 *
 * A quest's journal steps changed.
 */

/**
 * lf_quest_machine_new:
 * @world: the game services
 *
 * Returns: (transfer full): a machine with no quests
 */
LfQuestMachine *
lf_quest_machine_new(LfQuestWorld *world);

/**
 * lf_quest_machine_get_world:
 * @self: an #LfQuestMachine
 *
 * Returns: (transfer none): the world
 */
LfQuestWorld *
lf_quest_machine_get_world(LfQuestMachine *self);

/**
 * lf_quest_machine_set_loader:
 * @self: an #LfQuestMachine
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   loads quests by name
 * @user_data: data for @func
 * @destroy: frees @user_data
 *
 * Sets how quests are loaded by name.
 */
void
lf_quest_machine_set_loader(
	LfQuestMachine         *self,
	LfQuestMachineLoadFunc  func,
	gpointer                user_data,
	GDestroyNotify          destroy
);

/**
 * lf_quest_machine_set_seed:
 * @self: an #LfQuestMachine
 * @seed: the random seed
 *
 * Seeds the machine's random generator (pick one of, clock durations,
 * spawn rolls, message variants).  The state is saved with the machine.
 */
void
lf_quest_machine_set_seed(
	LfQuestMachine *self,
	guint64         seed
);

/**
 * lf_quest_machine_set_clocks_as_countdown:
 * @self: an #LfQuestMachine
 * @countdown: %TRUE to show remaining time
 *
 * What a clock's "=clock_" macro shows: the days it was set to (the
 * classic behaviour, default) or the days remaining (the requested
 * `ui.quest-clocks-as-countdown` option).
 */
void
lf_quest_machine_set_clocks_as_countdown(
	LfQuestMachine *self,
	gboolean        countdown
);

/**
 * lf_quest_machine_start_quest:
 * @self: an #LfQuestMachine
 * @quest: the quest
 * @error: return location for a #GError
 *
 * Starts a quest now: binds its resources through the world, sizes its
 * clocks and sets its start-up and persist-until tasks.  The first
 * update happens on the next tick.
 *
 * Returns: the run's uid (never 0), or 0 with the world's error
 */
guint64
lf_quest_machine_start_quest(
	LfQuestMachine  *self,
	LfQuest         *quest,
	GError         **error
);

/**
 * lf_quest_machine_schedule_quest:
 * @self: an #LfQuestMachine
 * @quest: the quest
 *
 * Starts a quest at the beginning of the next tick ("start quest").
 *
 * Returns: the uid the run will have
 */
guint64
lf_quest_machine_schedule_quest(
	LfQuestMachine *self,
	LfQuest        *quest
);

/**
 * lf_quest_machine_start_quest_by_name:
 * @self: an #LfQuestMachine
 * @name: a quest name
 * @error: return location for a #GError
 *
 * Loads @name with the loader and starts it.
 *
 * Returns: the run's uid, or 0 with %LF_ERROR_NOT_FOUND (no loader) or
 *   the loader's error
 */
guint64
lf_quest_machine_start_quest_by_name(
	LfQuestMachine  *self,
	const gchar     *name,
	GError         **error
);

/**
 * lf_quest_machine_tick:
 * @self: an #LfQuestMachine
 *
 * Runs one machine tick.
 */
void
lf_quest_machine_tick(LfQuestMachine *self);

/**
 * lf_quest_machine_update:
 * @self: an #LfQuestMachine
 * @dt: seconds of real time
 *
 * Accumulates @dt and runs one tick per tenth of a second (at most ten
 * per call).
 *
 * Returns: the number of ticks run
 */
guint
lf_quest_machine_update(
	LfQuestMachine *self,
	gdouble         dt
);

/**
 * lf_quest_machine_reset:
 * @self: an #LfQuestMachine
 *
 * Forgets every run (scheduled, active and tombstoned), every pending
 * prompt, the global variables and the location and event state, as a
 * new game needs (Daggerfall Unity's QuestMachine.ClearState).  The
 * world, the loader, the clock mode and the random generator are kept.
 * Nothing is signalled for the forgotten runs.
 */
void
lf_quest_machine_reset(LfQuestMachine *self);

/**
 * lf_quest_machine_end_quest:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 *
 * Ends a quest as "end quest" does (it completes two ticks later and is
 * then tombstoned).
 *
 * Returns: %TRUE when @uid is an active run
 */
gboolean
lf_quest_machine_end_quest(
	LfQuestMachine *self,
	guint64         uid
);

/**
 * lf_quest_machine_get_quest_uids:
 * @self: an #LfQuestMachine
 * @n_uids: (out): number of runs
 *
 * Returns: (transfer full) (array length=n_uids): the uids of every run
 *   (scheduled, active and tombstoned), oldest first
 */
guint64 *
lf_quest_machine_get_quest_uids(
	LfQuestMachine *self,
	guint          *n_uids
);

/**
 * lf_quest_machine_find_quest:
 * @self: an #LfQuestMachine
 * @name: a quest name
 *
 * Returns: the uid of the newest run of @name that is not tombstoned,
 *   or 0
 */
guint64
lf_quest_machine_find_quest(
	LfQuestMachine *self,
	const gchar    *name
);

/**
 * lf_quest_machine_get_quest:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 *
 * Returns: (transfer none) (nullable): the run's quest, or %NULL
 */
LfQuest *
lf_quest_machine_get_quest(
	LfQuestMachine *self,
	guint64         uid
);

/**
 * lf_quest_machine_get_status:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 *
 * Returns: where the run is in its life
 */
LfQuestStatus
lf_quest_machine_get_status(
	LfQuestMachine *self,
	guint64         uid
);

/**
 * lf_quest_machine_get_success:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 *
 * Returns: %TRUE when the quest gave its reward (succeeded)
 */
gboolean
lf_quest_machine_get_success(
	LfQuestMachine *self,
	guint64         uid
);

/**
 * lf_quest_machine_is_task_set:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 * @task: a task name, decorated or not
 *
 * Returns: %TRUE when the task is set (global-var tasks read the global)
 */
gboolean
lf_quest_machine_is_task_set(
	LfQuestMachine *self,
	guint64         uid,
	const gchar    *task
);

/**
 * lf_quest_machine_set_task:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 * @task: a task name
 * @set: the new value
 *
 * Sets or clears a task (scripts, debugging).
 *
 * Returns: %TRUE when the task exists
 */
gboolean
lf_quest_machine_set_task(
	LfQuestMachine *self,
	guint64         uid,
	const gchar    *task,
	gboolean        set
);

/**
 * lf_quest_machine_get_global:
 * @self: an #LfQuestMachine
 * @index: a global variable, 0-63
 *
 * Returns: its value
 */
gboolean
lf_quest_machine_get_global(
	LfQuestMachine *self,
	guint           index
);

/**
 * lf_quest_machine_set_global:
 * @self: an #LfQuestMachine
 * @index: a global variable, 0-63
 * @value: the new value
 */
void
lf_quest_machine_set_global(
	LfQuestMachine *self,
	guint           index,
	gboolean        value
);

/**
 * lf_quest_machine_get_resource_flags:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 * @resource: a resource name
 *
 * Returns: the resource's #LfQuestResourceFlags, 0 when unknown
 */
guint
lf_quest_machine_get_resource_flags(
	LfQuestMachine *self,
	guint64         uid,
	const gchar    *resource
);

/**
 * lf_quest_machine_get_binding:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 * @resource: a resource name
 *
 * Returns: (transfer none) (nullable): how the world bound the
 *   resource, or %NULL
 */
const LfQuestBinding *
lf_quest_machine_get_binding(
	LfQuestMachine *self,
	guint64         uid,
	const gchar    *resource
);

/**
 * lf_quest_machine_is_building_site:
 * @self: an #LfQuestMachine
 * @map_x: map pixel x of the town
 * @map_y: map pixel y of the town
 * @building: a packed building key (lf_building_directory_make_key())
 *
 * Whether a running quest (started, not ended) has a place, or a person
 * standing in a building, bound to that building.  Daggerfall Unity unlocks a house that is an active
 * quest's site (PlayerActivate.BuildingIsUnlocked).
 *
 * Returns: %TRUE when the building is a running quest's site
 */
gboolean
lf_quest_machine_is_building_site(
	LfQuestMachine *self,
	gint            map_x,
	gint            map_y,
	gint            building
);

/**
 * lf_quest_machine_get_clock:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 * @clock: a clock name
 * @running: (out) (optional): the clock is counting
 * @remaining: (out) (optional): seconds left
 *
 * Returns: %TRUE when @clock exists (the out values are then set)
 */
gboolean
lf_quest_machine_get_clock(
	LfQuestMachine *self,
	guint64         uid,
	const gchar    *clock,
	gboolean       *running,
	gint           *remaining
);

/**
 * lf_quest_machine_get_foe_kills:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 * @foe: a foe name
 *
 * Returns: how many of the foe's enemies were killed, -1 when unknown
 */
gint
lf_quest_machine_get_foe_kills(
	LfQuestMachine *self,
	guint64         uid,
	const gchar    *foe
);

/**
 * lf_quest_machine_get_log:
 * @self: an #LfQuestMachine
 * @uid: a quest run, or 0 for every active quest
 *
 * The journal: active log steps in the order they were logged (a step
 * logged again replaces the old one in place).
 *
 * Returns: (transfer container) (element-type LfQuestLogEntry): the
 *   steps
 */
GPtrArray *
lf_quest_machine_get_log(
	LfQuestMachine *self,
	guint64         uid
);

/**
 * lf_quest_machine_expand_message:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 * @message: a message id
 * @variant: a variant index, or -1 for a random one
 *
 * Returns: (transfer full) (array zero-terminated=1) (nullable): the
 *   message lines with quest and context macros expanded, or %NULL when
 *   the quest has no such message
 */
gchar **
lf_quest_machine_expand_message(
	LfQuestMachine *self,
	guint64         uid,
	guint           message,
	gint            variant
);

/**
 * lf_quest_machine_click:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 * @resource: a resource index (person, item or foe)
 *
 * The player clicked a quest resource.  Muted or destroyed persons
 * ignore clicks.  Clicks last one tick.
 *
 * Returns: %TRUE when the click was recorded
 */
gboolean
lf_quest_machine_click(
	LfQuestMachine *self,
	guint64         uid,
	guint           resource
);

/**
 * lf_quest_machine_foe_killed:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 * @foe: a foe resource index
 *
 * One of the foe's enemies died.
 */
void
lf_quest_machine_foe_killed(
	LfQuestMachine *self,
	guint64         uid,
	guint           foe
);

/**
 * lf_quest_machine_foe_injured:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 * @foe: a foe resource index
 *
 * One of the foe's enemies was hurt.
 */
void
lf_quest_machine_foe_injured(
	LfQuestMachine *self,
	guint64         uid,
	guint           foe
);

/**
 * lf_quest_machine_item_used:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 * @item: an item resource index
 *
 * The player used (read, clicked "use" on) a quest item.  The item's
 * "used" message, if any, is shown.
 */
void
lf_quest_machine_item_used(
	LfQuestMachine *self,
	guint64         uid,
	guint           item
);

/**
 * lf_quest_machine_item_dropped:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 * @item: an item resource index
 *
 * The player tried to drop a quest item.
 *
 * Returns: %TRUE when a "dropped ... at" condition accepts the drop
 *   here (the world should then take the item)
 */
gboolean
lf_quest_machine_item_dropped(
	LfQuestMachine *self,
	guint64         uid,
	guint           item
);

/**
 * lf_quest_machine_npc_clicked:
 * @self: an #LfQuestMachine
 * @faction: the clicked NPC's faction id
 *
 * The player clicked an individual NPC (when ... is available); the
 * event lasts until the end of the next tick.
 */
void
lf_quest_machine_npc_clicked(
	LfQuestMachine *self,
	gint            faction
);

/**
 * lf_quest_machine_spell_cast:
 * @self: an #LfQuestMachine
 * @spell: a classic spell id, or -1 to leave the spell event as it is
 * @effect: (nullable): an effect key, or %NULL to leave the effect event
 *   as it is
 *
 * The player cast a spell (cast ... spell do) or one of its effects
 * landed (cast ... effect do); each event lasts until the end of the
 * next tick.
 */
void
lf_quest_machine_spell_cast(
	LfQuestMachine *self,
	gint            spell,
	const gchar    *effect
);

/**
 * lf_quest_machine_location_entered:
 * @self: an #LfQuestMachine
 * @location_type: the location's map type (Quests-Places p2 of the
 *   exterior types), -1 for none
 *
 * The player entered a location's rectangle (when pc enters).
 */
void
lf_quest_machine_location_entered(
	LfQuestMachine *self,
	gint            location_type
);

/**
 * lf_quest_machine_location_exited:
 * @self: an #LfQuestMachine
 *
 * The player left the location's rectangle (when pc exits).
 */
void
lf_quest_machine_location_exited(LfQuestMachine *self);

/**
 * lf_quest_machine_answer_prompt:
 * @self: an #LfQuestMachine
 * @prompt: the id lf_quest_world_show_prompt() received
 * @button: the button the player chose
 *
 * Starts the task tied to @button.
 *
 * Returns: %TRUE when @prompt was pending and @button one of its buttons
 */
gboolean
lf_quest_machine_answer_prompt(
	LfQuestMachine *self,
	guint           prompt,
	gint            button
);

/**
 * lf_quest_machine_get_pending_prompts:
 * @self: an #LfQuestMachine
 * @n_prompts: (out): number of prompts
 *
 * Returns: (transfer full) (array length=n_prompts): unanswered prompt
 *   ids, oldest first
 */
guint *
lf_quest_machine_get_pending_prompts(
	LfQuestMachine *self,
	guint          *n_prompts
);

/**
 * lf_quest_machine_save_state:
 * @self: an #LfQuestMachine
 *
 * Saves every run (task, action, resource and clock state, bindings,
 * journal, shown-once messages, pending click rearms), the scheduled
 * quests, pending prompts, globals and the random state.  Quests are
 * saved by name; the IR is not.
 *
 * Returns: (transfer full): an `a{sv}` dictionary
 */
GVariant *
lf_quest_machine_save_state(LfQuestMachine *self);

/**
 * lf_quest_machine_restore_state:
 * @self: an #LfQuestMachine
 * @state: a dictionary from lf_quest_machine_save_state()
 * @error: return location for a #GError
 *
 * Replaces every run with the saved ones, reloading each quest through
 * the loader.  A quest whose task, action or resource counts differ
 * from the save (another source or version) fails the restore.
 *
 * Returns: %TRUE on success; %FALSE with %LF_ERROR_INVALID_DATA or the
 *   loader's error leaves the machine unchanged
 */
gboolean
lf_quest_machine_restore_state(
	LfQuestMachine  *self,
	GVariant        *state,
	GError         **error
);

/* --- U6.7 (m6-quests) additions: offers held for an answer --- */

/**
 * lf_quest_machine_prepare_quest:
 * @self: an #LfQuestMachine
 * @quest: the quest
 * @error: return location for a #GError
 *
 * Binds a quest's resources through the world without starting it: the
 * run is held (it does not tick, is not announced, is not saved) until
 * lf_quest_machine_release_quest() starts it or
 * lf_quest_machine_discard_quest() drops it.  The offer window uses it
 * to show a questor's offer (expanded with the bound names) before the
 * player accepts, as Daggerfall Unity parses the quest before asking.
 *
 * Returns: the held run's uid, or 0 with the world's error
 */
guint64
lf_quest_machine_prepare_quest(
	LfQuestMachine  *self,
	LfQuest         *quest,
	GError         **error
);

/**
 * lf_quest_machine_release_quest:
 * @self: an #LfQuestMachine
 * @uid: a held run
 *
 * Starts a prepared quest (its start-up task runs on the next tick;
 * #LfQuestMachine::quest-started is emitted now).
 *
 * Returns: %TRUE when @uid was held
 */
gboolean
lf_quest_machine_release_quest(
	LfQuestMachine *self,
	guint64         uid
);

/**
 * lf_quest_machine_discard_quest:
 * @self: an #LfQuestMachine
 * @uid: a held run
 *
 * Drops a prepared quest the player refused: the world forgets what it
 * bound (lf_quest_world_quest_ended()), no signal, no reputation.
 *
 * Returns: %TRUE when @uid was held
 */
gboolean
lf_quest_machine_discard_quest(
	LfQuestMachine *self,
	guint64         uid
);

/**
 * lf_quest_machine_is_held:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 *
 * Returns: %TRUE while @uid is a prepared, unanswered offer
 */
gboolean
lf_quest_machine_is_held(
	LfQuestMachine *self,
	guint64         uid
);

/**
 * lf_quest_machine_get_run_log:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 *
 * The journal of one run, finished or not (lf_quest_machine_get_log()
 * lists active runs only): the notebook keeps finished quests' journals.
 *
 * Returns: (transfer container) (element-type LfQuestLogEntry): the
 *   steps
 */
GPtrArray *
lf_quest_machine_get_run_log(
	LfQuestMachine *self,
	guint64         uid
);

/**
 * lf_quest_machine_get_start_time:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 *
 * Returns: game seconds when the run was bound (the "%qdt" macro), 0
 *   for an unknown run
 */
guint64
lf_quest_machine_get_start_time(
	LfQuestMachine *self,
	guint64         uid
);

/* --- U8.2 (quest log and guidance): runs set aside --- */

/**
 * lf_quest_machine_set_suspended:
 * @self: an #LfQuestMachine
 * @uid: a running quest
 * @suspended: %TRUE to set the run aside, %FALSE to resume it
 *
 * A suspended run is kept with all its state but does nothing: its
 * tasks and clocks are not updated (a clock that ran out meanwhile
 * fires on the first tick after it resumes, since clocks count game
 * time), clicks on its resources and kills of its foes are not taken.
 * The quest log's abandon and reclaim (#LfQuestGuidance) use it.  The
 * flag is not part of the machine's save state: the guidance's section
 * keeps the abandoned runs and suspends them again after a load.
 *
 * Returns: %TRUE when @uid is a started, unfinished, not held run
 */
gboolean
lf_quest_machine_set_suspended(
	LfQuestMachine *self,
	guint64         uid,
	gboolean        suspended
);

/**
 * lf_quest_machine_is_suspended:
 * @self: an #LfQuestMachine
 * @uid: a quest run
 *
 * Returns: %TRUE when the run is suspended
 */
gboolean
lf_quest_machine_is_suspended(
	LfQuestMachine *self,
	guint64         uid
);

G_END_DECLS

#endif /* LF_QUEST_MACHINE_H */

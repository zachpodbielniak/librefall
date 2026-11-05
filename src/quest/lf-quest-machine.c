/*
 * lf-quest-machine.c - the quest virtual machine
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity (MIT License):
 *   Copyright (C) 2009-2023 Daggerfall Workshop
 *   Original author: Gavin Clayton (interkarma@dfworkshop.net)
 *   Assets/Scripts/Game/Questing/QuestMachine.cs (Tick), Quest.cs
 *   (Update, EndQuest, TombstoneQuest, log steps, ShowMessagePopup),
 *   Task.cs (Update, trigger value, rearming), Clock.cs (durations,
 *   ticking), QuestResource.cs (clicks) and QuestMacroHelper.cs (quest
 *   message macros).  See docs/licenses.org for the full notice.
 *
 * What differs from Daggerfall Unity:
 *   - run-time state lives in LfQuestRun arrays indexed like the IR,
 *     so one LfQuest can back several runs and saves are plain arrays;
 *   - everything that touches the game goes through LfQuestWorld;
 *   - the random generator is the machine's own (xorshift64*), seeded
 *     and saved, so runs are reproducible;
 *   - events Daggerfall Unity reads from game singletons (last NPC
 *     clicked, the spell being cast, the location type) are pushed in
 *     through lf_quest_machine_*() calls.
 * The per-opcode behaviour is in lf-quest-machine-ops.c.
 */

#include "librefall.h"
#include "quest/lf-quest-machine-private.h"

#include <math.h>
#include <string.h>

#define SAVE_VERSION (1u)

G_DEFINE_ENUM_TYPE(LfQuestStatus, lf_quest_status,
	G_DEFINE_ENUM_VALUE(LF_QUEST_STATUS_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_STATUS_SCHEDULED, "scheduled"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_STATUS_ACTIVE, "active"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_STATUS_COMPLETE, "complete"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_STATUS_TOMBSTONED, "tombstoned"))

/* --- LfQuestLogEntry --- */

G_DEFINE_BOXED_TYPE(LfQuestLogEntry, lf_quest_log_entry,
	lf_quest_log_entry_copy, lf_quest_log_entry_free)

LfQuestLogEntry *
lf_quest_log_entry_copy(const LfQuestLogEntry *entry)
{
	LfQuestLogEntry *copy;

	g_return_val_if_fail(entry != NULL, NULL);

	copy = g_new0(LfQuestLogEntry, 1);
	*copy = *entry;
	copy->quest = g_strdup(entry->quest);
	copy->lines = g_strdupv(entry->lines);
	return copy;
}

void
lf_quest_log_entry_free(LfQuestLogEntry *entry)
{
	if (entry == NULL)
		return;
	g_free(entry->quest);
	g_strfreev(entry->lines);
	g_free(entry);
}

/* --- object --- */

enum {
	SIGNAL_QUEST_STARTED,
	SIGNAL_QUEST_ENDED,
	SIGNAL_TASK_CHANGED,
	SIGNAL_MESSAGE,
	SIGNAL_JOURNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfQuestMachine, lf_quest_machine, G_TYPE_OBJECT)

static void
run_free(LfQuestRun *run)
{
	guint i;

	if (run == NULL)
		return;
	if (run->resources != NULL) {
		for (i = 0; i < lf_quest_get_resource_count(run->quest); i++)
			lf_quest_binding_clear(&run->resources[i].binding);
	}
	g_free(run->tasks);
	g_free(run->actions);
	g_free(run->resources);
	g_array_unref(run->log);
	g_array_unref(run->once);
	g_array_unref(run->rearms);
	g_object_unref(run->quest);
	g_free(run);
}

/* a run with zeroed state for @quest; bindings default to the symbol */
static LfQuestRun *
run_new(
	LfQuest *quest,
	guint64  uid
){
	LfQuestRun *run;
	guint n;
	guint i;

	run = g_new0(LfQuestRun, 1);
	run->uid = uid;
	run->quest = (LfQuest *)g_object_ref(quest);
	run->tasks = g_new0(LfQuestTaskState, lf_quest_get_task_count(quest) + 1);
	run->actions = g_new0(LfQuestActionState, lf_quest_get_action_count(quest) + 1);
	n = lf_quest_get_resource_count(quest);
	run->resources = g_new0(LfQuestResourceState, n + 1);
	for (i = 0; i < n; i++)
		lf_quest_binding_init(&run->resources[i].binding, lf_quest_get_resource(quest, i)->name);
	run->log = g_array_new(FALSE, FALSE, sizeof(LfQuestLogStep));
	run->once = g_array_new(FALSE, FALSE, sizeof(guint));
	run->rearms = g_array_new(FALSE, FALSE, sizeof(guint));
	return run;
}

static void
lf_quest_machine_dispose(GObject *object)
{
	LfQuestMachine *self;

	self = LF_QUEST_MACHINE(object);
	if (self->loader_destroy != NULL && self->loader_data != NULL)
		self->loader_destroy(self->loader_data);
	self->loader = NULL;
	self->loader_data = NULL;
	self->loader_destroy = NULL;
	g_clear_object(&self->world);
	G_OBJECT_CLASS(lf_quest_machine_parent_class)->dispose(object);
}

static void
lf_quest_machine_finalize(GObject *object)
{
	LfQuestMachine *self;

	self = LF_QUEST_MACHINE(object);
	g_ptr_array_unref(self->runs);
	g_ptr_array_unref(self->prompts);
	g_free(self->effect_cast);
	G_OBJECT_CLASS(lf_quest_machine_parent_class)->finalize(object);
}

static void
lf_quest_machine_class_init(LfQuestMachineClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_quest_machine_dispose;
	object_class->finalize = lf_quest_machine_finalize;

	signals[SIGNAL_QUEST_STARTED] = g_signal_new("quest-started",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, G_TYPE_UINT64, G_TYPE_STRING);
	signals[SIGNAL_QUEST_ENDED] = g_signal_new("quest-ended",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 3, G_TYPE_UINT64, G_TYPE_STRING, G_TYPE_BOOLEAN);
	signals[SIGNAL_TASK_CHANGED] = g_signal_new("task-changed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 3, G_TYPE_UINT64, G_TYPE_STRING, G_TYPE_BOOLEAN);
	signals[SIGNAL_MESSAGE] = g_signal_new("message",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 3, G_TYPE_UINT64, G_TYPE_UINT, LF_TYPE_QUEST_MESSAGE_KIND);
	signals[SIGNAL_JOURNAL_CHANGED] = g_signal_new("journal-changed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, G_TYPE_UINT64);
}

static void
lf_quest_machine_init(LfQuestMachine *self)
{
	self->runs = g_ptr_array_new_with_free_func((GDestroyNotify)run_free);
	self->prompts = g_ptr_array_new_with_free_func(g_free);
	self->next_uid = 1;
	self->next_prompt = 1;
	self->rng = G_GUINT64_CONSTANT(0x9e3779b97f4a7c15);
	self->npc_clicked = -1;
	self->spell_cast = -1;
	self->location_current = -1;
	self->location_previous = -1;
}

LfQuestMachine *
lf_quest_machine_new(LfQuestWorld *world)
{
	LfQuestMachine *self;

	g_return_val_if_fail(LF_IS_QUEST_WORLD(world), NULL);

	self = (LfQuestMachine *)g_object_new(LF_TYPE_QUEST_MACHINE, NULL);
	self->world = (LfQuestWorld *)g_object_ref(world);
	return self;
}

LfQuestWorld *
lf_quest_machine_get_world(LfQuestMachine *self)
{
	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), NULL);
	return self->world;
}

void
lf_quest_machine_set_loader(
	LfQuestMachine         *self,
	LfQuestMachineLoadFunc  func,
	gpointer                user_data,
	GDestroyNotify          destroy
){
	g_return_if_fail(LF_IS_QUEST_MACHINE(self));

	if (self->loader_destroy != NULL && self->loader_data != NULL)
		self->loader_destroy(self->loader_data);
	self->loader = func;
	self->loader_data = user_data;
	self->loader_destroy = destroy;
}

void
lf_quest_machine_set_clocks_as_countdown(
	LfQuestMachine *self,
	gboolean        countdown
){
	g_return_if_fail(LF_IS_QUEST_MACHINE(self));
	self->clocks_countdown = countdown != FALSE;
}

/*
 * lf_quest_machine_reset:
 * A new game: no runs, no prompts, cleared globals and events.  Run
 * uids start again at 1, so the new game's quests read 1 and 2 as a
 * fresh session's do.
 */
void
lf_quest_machine_reset(LfQuestMachine *self)
{
	guint i;

	g_return_if_fail(LF_IS_QUEST_MACHINE(self));

	g_ptr_array_set_size(self->runs, 0);
	g_ptr_array_set_size(self->prompts, 0);
	for (i = 0; i < LF_QUEST_GLOBAL_VAR_COUNT; i++)
		self->globals[i] = FALSE;
	self->next_uid = 1;
	self->next_prompt = 1;
	self->accumulator = 0.0;
	self->npc_clicked = -1;
	self->spell_cast = -1;
	g_clear_pointer(&self->effect_cast, g_free);
	self->location_current = -1;
	self->location_previous = -1;
}

/* --- random --- */

/* splitmix64 spreads the seed so that small seeds give unrelated states */
void
lf_quest_machine_set_seed(
	LfQuestMachine *self,
	guint64         seed
){
	guint64 z;

	g_return_if_fail(LF_IS_QUEST_MACHINE(self));

	z = seed + G_GUINT64_CONSTANT(0x9e3779b97f4a7c15);
	z = (z ^ (z >> 30)) * G_GUINT64_CONSTANT(0xbf58476d1ce4e5b9);
	z = (z ^ (z >> 27)) * G_GUINT64_CONSTANT(0x94d049bb133111eb);
	z = z ^ (z >> 31);
	self->rng = z != 0 ? z : 1;
}

/* xorshift64* */
static guint64
next_random(LfQuestMachine *self)
{
	self->rng ^= self->rng >> 12;
	self->rng ^= self->rng << 25;
	self->rng ^= self->rng >> 27;
	return self->rng * G_GUINT64_CONSTANT(0x2545f4914f6cdd1d);
}

gint
lf_quest_machine_random_range(
	LfQuestMachine *self,
	gint            low,
	gint            high
){
	guint64 span;

	if (high <= low)
		return low;
	span = (guint64)((gint64)high - (gint64)low + 1);
	return (gint)((gint64)low + (gint64)(next_random(self) % span));
}

/* --- runs --- */

LfQuestRun *
lf_quest_machine_find_run(
	LfQuestMachine *self,
	guint64         uid
){
	guint i;

	for (i = 0; i < self->runs->len; i++) {
		LfQuestRun *run;

		run = (LfQuestRun *)g_ptr_array_index(self->runs, i);
		if (run->uid == uid)
			return run;
	}
	return NULL;
}

static guint64
now(LfQuestMachine *self)
{
	return lf_quest_world_get_time(self->world);
}

/* --- tasks --- */

gboolean
lf_quest_machine_task_get(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           task
){
	const LfQuestTask *record;

	record = lf_quest_get_task(run->quest, task);
	if (record == NULL)
		return FALSE;
	if (record->global_var >= 0)
		run->tasks[task].triggered = self->globals[record->global_var];
	return run->tasks[task].triggered;
}

/* every action of @task whose class allows it becomes runnable again */
static void
rearm_actions(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           task
){
	guint n;
	guint i;

	n = lf_quest_get_task_action_count(run->quest, task);
	for (i = 0; i < n; i++)
		lf_quest_op_rearm(self, run, lf_quest_get_task_action(run->quest, task, i));
}

/*
 * Task.SetTriggerValue: a global link writes the global; a dropped task
 * stays clear; clearing rearms the task's actions (every time, as
 * Daggerfall Unity's setter does).
 */
void
lf_quest_machine_task_set(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           task,
	gboolean        value
){
	const LfQuestTask *record;
	gboolean before;

	record = lf_quest_get_task(run->quest, task);
	if (record == NULL)
		return;
	before = lf_quest_machine_task_get(self, run, task);
	if (record->global_var >= 0)
		self->globals[record->global_var] = value;
	run->tasks[task].triggered = value;
	if (run->tasks[task].dropped) {
		run->tasks[task].triggered = FALSE;
		return;
	}
	if (!value)
		rearm_actions(self, run, task);
	if (before != value)
		g_signal_emit(self, signals[SIGNAL_TASK_CHANGED], 0, run->uid, record->name, value);
}

void
lf_quest_machine_task_drop(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           task
){
	if (task >= lf_quest_get_task_count(run->quest))
		return;
	run->tasks[task].dropped = TRUE;
	lf_quest_machine_task_set(self, run, task, FALSE);
}

/* Task.Update */
static void
task_update(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           task
){
	const LfQuestTask *record;
	gboolean ran_primary;
	guint n;
	guint i;

	record = lf_quest_get_task(run->quest, task);
	ran_primary = FALSE;
	n = lf_quest_get_task_action_count(run->quest, task);
	for (i = 0; i < n; i++) {
		const LfQuestAction *action;
		const LfQuestOpInfo *info;

		action = lf_quest_get_task_action(run->quest, task, i);
		info = lf_quest_op_get_info(action->op);
		if (run->actions[action->index].complete)
			continue;

		/* conditions: check while clear; always-on ones every tick */
		if ((info->is_condition && !lf_quest_machine_task_get(self, run, task)) || info->always_on) {
			if (info->always_on && !ran_primary) {
				lf_quest_machine_task_set(self, run, task,
				                          lf_quest_op_check(self, run, task, action));
				ran_primary = TRUE;
			} else if (info->always_on) {
				if (lf_quest_op_check(self, run, task, action))
					lf_quest_machine_task_set(self, run, task, TRUE);
			} else {
				lf_quest_machine_task_set(self, run, task,
				                          lf_quest_op_check(self, run, task, action));
			}
		}

		/* actions: run while the task is set */
		if (lf_quest_machine_task_get(self, run, task) && !info->is_condition) {
			if (!run->tasks[task].prev_triggered)
				lf_quest_op_initialise_on_set(self, run, action);
			lf_quest_op_update(self, run, task, action);
			if (run->quest_break)
				return;
		}
	}

	if (record->kind == LF_QUEST_TASK_PERSIST_UNTIL && record->target >= 0) {
		if (lf_quest_machine_task_get(self, run, (guint)record->target))
			lf_quest_machine_task_set(self, run, task, FALSE);
		else
			rearm_actions(self, run, task);
	}
	run->tasks[task].prev_triggered = lf_quest_machine_task_get(self, run, task);
}

/* --- clocks --- */

/* Clock.GetTravelTimeInSeconds(place): at least a day, one way */
static gint
place_travel_seconds(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           place
){
	gint minutes;

	minutes = lf_quest_world_get_travel_minutes(self->world, &run->resources[place].binding);
	if (minutes < 1440)
		minutes = 1440;
	return minutes * 60;
}

/*
 * Clock.GetTravelTimeInSeconds(): every place, times 2.5 for the return.
 * A quest with no Place resource gets 0 in Daggerfall Unity, so a
 * targeted clock of zero length (C0C00Y10's "questtime", classic type 5
 * between two NPCs, flags 0x301) expired the tick it started and the
 * quest ended at once.  Classic measures such a timer between its linked
 * NPCs; the links are not kept, so the persons' homes stand in for the
 * places here (still at least a day each).
 */
static gint
quest_travel_seconds(
	LfQuestMachine *self,
	LfQuestRun     *run
){
	gint64 total;
	gboolean any_place;
	guint i;

	total = 0;
	any_place = FALSE;
	for (i = 0; i < lf_quest_get_resource_count(run->quest); i++) {
		if (lf_quest_get_resource(run->quest, i)->kind == LF_QUEST_RESOURCE_PLACE) {
			total += place_travel_seconds(self, run, i);
			any_place = TRUE;
		}
	}
	for (i = 0; !any_place && i < lf_quest_get_resource_count(run->quest); i++) {
		if (lf_quest_get_resource(run->quest, i)->kind == LF_QUEST_RESOURCE_PERSON &&
		    run->resources[i].binding.site_kind != LF_QUEST_SITE_NONE)
			total += place_travel_seconds(self, run, i);
	}
	return (gint)(total * 5 / 2);
}

/*
 * Clock.SetResource's duration rules: no value a random minute..week,
 * one value fixed, two values random between them (when ordered);
 * flag 16 the round trip to every place; flag 1 on a targeted clock
 * (type > 0) of zero length also the round trip.
 */
static void
clock_init(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           clock
){
	const LfQuestResource *r;
	gint seconds;

	r = lf_quest_get_resource(run->quest, clock);
	if (r->clock_n_values == 0)
		seconds = lf_quest_machine_random_range(self, 60, 7 * 86400);
	else if (r->clock_n_values == 1)
		seconds = r->clock_min_seconds;
	else if (r->clock_max_seconds > r->clock_min_seconds)
		seconds = lf_quest_machine_random_range(self, r->clock_min_seconds, r->clock_max_seconds);
	else
		seconds = r->clock_min_seconds;
	if ((r->clock_flags & 16u) == 16u)
		seconds = quest_travel_seconds(self, run);
	if ((r->clock_flags & 1u) == 1u && r->clock_type > 0 && seconds == 0)
		seconds = quest_travel_seconds(self, run);
	run->resources[clock].clock_start = seconds;
	run->resources[clock].clock_remaining = seconds;
}

/*
 * Clock.StartTimer: "_2place_" clocks with no duration measure the
 * one-way trip to "place" when started.
 */
void
lf_quest_machine_clock_start(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           clock
){
	LfQuestResourceState *state;
	const LfQuestResource *r;

	state = &run->resources[clock];
	if (state->clock_enabled)
		return;
	r = lf_quest_get_resource(run->quest, clock);
	if (r->name[0] == '2' && state->clock_start == 0) {
		gint place;

		place = lf_quest_find_resource(run->quest, r->name + 1);
		if (place >= 0 &&
		    lf_quest_get_resource(run->quest, (guint)place)->kind == LF_QUEST_RESOURCE_PLACE) {
			state->clock_start = place_travel_seconds(self, run, (guint)place);
			state->clock_remaining = state->clock_start;
		}
	}
	if (!state->clock_finished) {
		state->clock_enabled = TRUE;
		state->clock_sample = now(self);
	}
}

void
lf_quest_machine_clock_stop(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           clock
){
	(void)self;
	if (!run->resources[clock].clock_finished)
		run->resources[clock].clock_enabled = FALSE;
}

/* Clock.Tick: count down game time; at zero start the task of the same name */
static void
clock_tick(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           clock
){
	LfQuestResourceState *state;
	guint64 current;

	state = &run->resources[clock];
	if (!state->clock_enabled || state->clock_finished)
		return;
	current = now(self);
	if (current > state->clock_sample)
		state->clock_remaining -= (gint)MIN(current - state->clock_sample, (guint64)G_MAXINT);
	if (state->clock_remaining <= 0) {
		gint task;

		task = lf_quest_find_task(run->quest, lf_quest_get_resource(run->quest, clock)->name);
		if (task >= 0)
			lf_quest_machine_task_set(self, run, (guint)task, TRUE);
		else
			g_debug("quest %s: clock %s expired without a task",
			        lf_quest_get_name(run->quest), lf_quest_get_resource(run->quest, clock)->name);
		state->clock_enabled = FALSE;
		state->clock_finished = TRUE;
		state->clock_remaining = 0;
	}
	state->clock_sample = current;
}

/* --- text --- */

/* Clock.GetDaysString: whole days, rounded up */
static gchar *
days_string(gint seconds)
{
	return g_strdup_printf("%d", (gint)ceil((gdouble)seconds / 86400.0));
}

typedef struct {
	LfQuestMachine *machine;
	LfQuestRun     *run;
} ExpandCtx;

/*
 * QuestMacroHelper.GetMacro / ExpandQuestMessage: one alternation per
 * macro type; unknown symbols and macros a resource cannot expand stay
 * as written.
 */
static gboolean
expand_macro_cb(
	const GMatchInfo *match,
	GString          *result,
	gpointer          user_data
){
	ExpandCtx *ctx;
	g_autofree gchar *whole = NULL;
	gchar *expansion;
	guint group;

	ctx = (ExpandCtx *)user_data;
	whole = g_match_info_fetch(match, 0);
	expansion = NULL;
	for (group = 1; group <= 8; group++) {
		g_autofree gchar *symbol = NULL;
		gint start;
		gint end;
		gint index;
		const LfQuestResourceState *state;
		const LfQuestResource *r;

		if (!g_match_info_fetch_pos(match, (gint)group, &start, &end) || start < 0)
			continue;
		symbol = g_match_info_fetch(match, (gint)group);
		if (group == 8) {
			expansion = lf_quest_world_expand_macro(ctx->machine->world, ctx->run->quest,
			                                        ctx->run->uid, whole);
			break;
		}
		index = lf_quest_find_resource(ctx->run->quest, symbol);
		if (index < 0)
			break;
		state = &ctx->run->resources[index];
		r = lf_quest_get_resource(ctx->run->quest, (guint)index);
		switch (group) {
		case 1: /* ____x_: region */
			expansion = g_strdup(state->binding.region_name);
			break;
		case 2: /* ___x_: the place (dungeon, house) */
			expansion = g_strdup(state->binding.place_name);
			break;
		case 3: /* __x_: the town */
			expansion = g_strdup(state->binding.location_name);
			break;
		case 4: /* _x_: the name; clocks have none */
			if (r->kind != LF_QUEST_RESOURCE_CLOCK)
				expansion = g_strdup(state->binding.name);
			break;
		case 5: /* ==x_: faction */
			expansion = g_strdup(state->binding.faction_name);
			break;
		case 6: /* =#x_: key binding (Daggerfall Unity only) */
			break;
		case 7: /* =x_: details; a clock's days */
			if (r->kind == LF_QUEST_RESOURCE_CLOCK)
				expansion = days_string(ctx->machine->clocks_countdown ? state->clock_remaining
				                                                       : state->clock_start);
			else
				expansion = g_strdup(state->binding.details != NULL ? state->binding.details
				                                                    : state->binding.name);
			break;
		default:
			break;
		}
		break;
	}
	g_string_append(result, expansion != NULL ? expansion : whole);
	g_free(expansion);
	return FALSE;
}

static gchar *
expand_line(
	LfQuestMachine *self,
	LfQuestRun     *run,
	const gchar    *line
){
	static GRegex *regex = NULL;
	ExpandCtx ctx;

	if (g_once_init_enter(&regex)) {
		GRegex *compiled;

		compiled = g_regex_new("____([a-zA-Z0-9.]+)_|___([a-zA-Z0-9.]+)_|__([a-zA-Z0-9.]+)_|"
		                       "_([a-zA-Z0-9.]+)_|==([a-zA-Z0-9.]+)_|=#([a-zA-Z0-9.]+)_|"
		                       "=([a-zA-Z0-9.]+)_|%(\\w+)", G_REGEX_OPTIMIZE, 0, NULL);
		g_once_init_leave(&regex, compiled);
	}
	ctx.machine = self;
	ctx.run = run;
	return g_regex_replace_eval(regex, line, -1, 0, 0, expand_macro_cb, &ctx, NULL);
}

/* one variant of a message (random when @variant < 0), macros expanded */
static gchar **
expand_message(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           message,
	gint            variant
){
	const LfQuestMessage *record;
	g_auto(GStrv) lines = NULL;
	guint count;
	guint i;

	record = lf_quest_get_message(run->quest, message);
	if (record == NULL)
		return NULL;
	count = lf_quest_message_get_variant_count(record);
	if (variant < 0)
		variant = lf_quest_machine_random_range(self, 0, (gint)count - 1);
	lines = lf_quest_message_get_variant(record, (guint)variant);
	if (lines == NULL)
		return NULL;
	for (i = 0; lines[i] != NULL; i++) {
		gchar *expanded;

		expanded = expand_line(self, run, lines[i]);
		g_free(lines[i]);
		lines[i] = expanded;
	}
	return (gchar **)g_steal_pointer(&lines);
}

/*
 * Quest.ShowMessagePopup: a missing message shows nothing; once-only
 * messages are remembered per run.
 */
void
lf_quest_machine_show_message(
	LfQuestMachine     *self,
	LfQuestRun         *run,
	guint               message,
	LfQuestMessageKind  kind,
	gboolean            once_per_quest
){
	g_auto(GStrv) lines = NULL;
	guint i;

	if (message == 0)
		return;
	if (once_per_quest) {
		for (i = 0; i < run->once->len; i++) {
			if (g_array_index(run->once, guint, i) == message)
				return;
		}
	}
	lines = expand_message(self, run, message, -1);
	if (lines == NULL)
		return;
	if (once_per_quest)
		g_array_append_val(run->once, message);
	lf_quest_world_show_message(self->world, run->quest, run->uid, kind, message,
	                            (const gchar * const *)lines);
	g_signal_emit(self, signals[SIGNAL_MESSAGE], 0, run->uid, message, kind);
}

gchar **
lf_quest_machine_expand_message(
	LfQuestMachine *self,
	guint64         uid,
	guint           message,
	gint            variant
){
	LfQuestRun *run;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), NULL);

	run = lf_quest_machine_find_run(self, uid);
	if (run == NULL)
		return NULL;
	return expand_message(self, run, message, variant);
}

/* --- quest life --- */

/*
 * Item.CreateGold's default when no range is given: 150..200 times
 * (level / 2 + 1, at most 10), with the neutral region price and the
 * default faction power Daggerfall Unity uses outside guilds.
 */
static gint
default_gold(LfQuestMachine *self)
{
	gint mod;

	mod = lf_quest_world_get_player_level(self->world) / 2 + 1;
	if (mod > 10)
		mod = 10;
	return MAX(lf_quest_machine_random_range(self, 150 * mod, 200 * mod), 1);
}

/*
 * run_bind:
 * Quest construction: bind every resource, size gold and clocks.  On a
 * world error nothing is kept.
 */
static gboolean
run_bind(
	LfQuestMachine  *self,
	LfQuestRun      *run,
	GError         **error
){
	guint n;
	guint i;

	run->start_time = now(self);
	n = lf_quest_get_resource_count(run->quest);
	for (i = 0; i < n; i++) {
		const LfQuestResource *r;
		LfQuestResourceState *state;
		g_autoptr(GError) bind_error = NULL;

		r = lf_quest_get_resource(run->quest, i);
		state = &run->resources[i];
		state->bound = lf_quest_world_bind_resource(self->world, run->quest, run->uid, i,
		                                            &state->binding, &bind_error);
		if (bind_error != NULL) {
			g_propagate_prefixed_error(error, g_steal_pointer(&bind_error), "quest %s: %s: ",
			                           lf_quest_get_name(run->quest), r->name);
			return FALSE;
		}
		if (r->kind == LF_QUEST_RESOURCE_ITEM && r->item_kind == LF_QUEST_ITEM_GOLD &&
		    state->binding.gold < 0) {
			if (r->gold_min >= 0 && r->gold_max >= 0)
				state->binding.gold = MAX(lf_quest_machine_random_range(self, r->gold_min,
				                                                        r->gold_max), 1);
			else
				state->binding.gold = default_gold(self);
		}
		if (r->kind == LF_QUEST_RESOURCE_PERSON && state->binding.faction_id < 0 &&
		    r->person_group == LF_QUEST_PERSON_GROUP_FACTION)
			state->binding.faction_id = r->person_faction;
	}
	/* clocks after places: travel times need the bound sites */
	for (i = 0; i < n; i++) {
		if (lf_quest_get_resource(run->quest, i)->kind == LF_QUEST_RESOURCE_CLOCK)
			clock_init(self, run, i);
	}
	run->bound = TRUE;
	return TRUE;
}

/*
 * run_begin:
 * Quest.Start once bound: set the start-up and persist-until tasks,
 * prepare actions, announce the quest.
 */
static void
run_begin(
	LfQuestMachine *self,
	LfQuestRun     *run
){
	guint n;
	guint i;

	n = lf_quest_get_task_count(run->quest);
	for (i = 0; i < n; i++) {
		const LfQuestTask *task;

		task = lf_quest_get_task(run->quest, i);
		if (task->kind == LF_QUEST_TASK_HEADLESS || task->kind == LF_QUEST_TASK_PERSIST_UNTIL)
			run->tasks[i].triggered = TRUE;
	}
	for (i = 0; i < lf_quest_get_action_count(run->quest); i++)
		lf_quest_op_prepare(self, run, lf_quest_get_action(run->quest, i));

	run->held = FALSE;
	run->started = TRUE;
	g_signal_emit(self, signals[SIGNAL_QUEST_STARTED], 0, run->uid, lf_quest_get_name(run->quest));
}

/*
 * Quest construction and Quest.Start: bind every resource, size gold
 * and clocks, set the start-up and persist-until tasks, prepare
 * actions.  On a world error nothing is kept.
 */
static gboolean
run_start(
	LfQuestMachine  *self,
	LfQuestRun      *run,
	GError         **error
){
	if (!run->bound && !run_bind(self, run, error))
		return FALSE;
	run_begin(self, run);
	return TRUE;
}

guint64
lf_quest_machine_schedule_quest(
	LfQuestMachine *self,
	LfQuest        *quest
){
	LfQuestRun *run;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), 0);
	g_return_val_if_fail(LF_IS_QUEST(quest), 0);

	run = run_new(quest, self->next_uid++);
	g_ptr_array_add(self->runs, run);
	return run->uid;
}

guint64
lf_quest_machine_start_quest(
	LfQuestMachine  *self,
	LfQuest         *quest,
	GError         **error
){
	LfQuestRun *run;
	guint64 uid;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), 0);
	g_return_val_if_fail(LF_IS_QUEST(quest), 0);

	uid = lf_quest_machine_schedule_quest(self, quest);
	run = lf_quest_machine_find_run(self, uid);
	if (!run_start(self, run, error)) {
		g_ptr_array_remove(self->runs, run);
		return 0;
	}
	return uid;
}

guint64
lf_quest_machine_prepare_quest(
	LfQuestMachine  *self,
	LfQuest         *quest,
	GError         **error
){
	LfQuestRun *run;
	guint64 uid;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), 0);
	g_return_val_if_fail(LF_IS_QUEST(quest), 0);

	uid = lf_quest_machine_schedule_quest(self, quest);
	run = lf_quest_machine_find_run(self, uid);
	run->held = TRUE;
	if (!run_bind(self, run, error)) {
		g_ptr_array_remove(self->runs, run);
		return 0;
	}
	return uid;
}

gboolean
lf_quest_machine_release_quest(
	LfQuestMachine *self,
	guint64         uid
){
	LfQuestRun *run;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);

	run = lf_quest_machine_find_run(self, uid);
	if (run == NULL || !run->held)
		return FALSE;
	run_begin(self, run);
	return TRUE;
}

gboolean
lf_quest_machine_discard_quest(
	LfQuestMachine *self,
	guint64         uid
){
	LfQuestRun *run;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);

	run = lf_quest_machine_find_run(self, uid);
	if (run == NULL || !run->held)
		return FALSE;
	/* the world forgets what binding placed; nothing was announced */
	lf_quest_world_quest_ended(self->world, run->quest, run->uid);
	g_ptr_array_remove(self->runs, run);
	return TRUE;
}

gboolean
lf_quest_machine_is_held(
	LfQuestMachine *self,
	guint64         uid
){
	LfQuestRun *run;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);

	run = lf_quest_machine_find_run(self, uid);
	return run != NULL && run->held;
}

gboolean
lf_quest_machine_set_suspended(
	LfQuestMachine *self,
	guint64         uid,
	gboolean        suspended
){
	LfQuestRun *run;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);

	run = lf_quest_machine_find_run(self, uid);
	if (run == NULL || !run->started || run->complete || run->held)
		return FALSE;
	run->suspended = suspended != FALSE;
	return TRUE;
}

gboolean
lf_quest_machine_is_suspended(
	LfQuestMachine *self,
	guint64         uid
){
	LfQuestRun *run;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);

	run = lf_quest_machine_find_run(self, uid);
	return run != NULL && run->suspended;
}

guint64
lf_quest_machine_get_start_time(
	LfQuestMachine *self,
	guint64         uid
){
	LfQuestRun *run;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), 0);

	run = lf_quest_machine_find_run(self, uid);
	return run != NULL ? run->start_time : 0;
}

static LfQuest *
load_quest(
	LfQuestMachine  *self,
	const gchar     *name,
	GError         **error
){
	if (self->loader == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no quest loader to load %s", name);
		return NULL;
	}
	return self->loader(self, name, self->loader_data, error);
}

guint64
lf_quest_machine_start_quest_by_name(
	LfQuestMachine  *self,
	const gchar     *name,
	GError         **error
){
	g_autoptr(LfQuest) quest = NULL;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), 0);
	g_return_val_if_fail(name != NULL, 0);

	quest = load_quest(self, name, error);
	if (quest == NULL)
		return 0;
	return lf_quest_machine_start_quest(self, quest, error);
}

/* the start-quest / run-quest actions: load and schedule by name */
guint64
lf_quest_machine_schedule_by_name(
	LfQuestMachine *self,
	const gchar    *name
){
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;

	quest = load_quest(self, name, &error);
	if (quest == NULL) {
		g_warning("quest machine: cannot start %s: %s", name, error->message);
		return 0;
	}
	return lf_quest_machine_schedule_quest(self, quest);
}

void
lf_quest_machine_end_run(
	LfQuestMachine *self,
	LfQuestRun     *run
){
	gint faction;

	/* the first "end quest" decides: Daggerfall Unity's Quest.EndQuest
	 * runs again for a second ending task in the two ticks before the
	 * run completes (a deadline's failure and the reward's success in
	 * consecutive ticks), applying both reputations and restarting the
	 * countdown; a guild's rank check between them could expel the
	 * player for a quest won (found by the M7 certification) */
	if (run->ticks_to_end > 0)
		return;
	run->ticks_to_end = 2;
	/* guild quests: +5 for success, -2 for failure (Quest.QuestSuccessRep) */
	faction = lf_quest_get_faction_id(run->quest);
	if (faction > 0)
		lf_quest_world_change_reputation(self->world, faction, run->success ? 5 : -2);
}

gboolean
lf_quest_machine_end_quest(
	LfQuestMachine *self,
	guint64         uid
){
	LfQuestRun *run;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);

	run = lf_quest_machine_find_run(self, uid);
	if (run == NULL || !run->started || run->complete)
		return FALSE;
	run->quest_break = TRUE;
	lf_quest_machine_end_run(self, run);
	return TRUE;
}

/*
 * Quest.TombstoneQuest: rumours and the questor's after-quest line go
 * to the talk system, questors are dropped, the world forgets the
 * quest's placed resources.
 */
static void
run_tombstone(
	LfQuestMachine *self,
	LfQuestRun     *run
){
	guint i;

	run->tombstoned = TRUE;
	run->complete = TRUE;
	run->tombstone_time = now(self);
	lf_quest_world_talk(self->world, run->quest, run->uid, LF_QUEST_TALK_RUMOR, -1, -1, -1,
	                    run->success ? LF_QUEST_MSG_ID_RUMORS_POST_SUCCESS
	                                 : LF_QUEST_MSG_ID_RUMORS_POST_FAILURE);
	for (i = 0; i < lf_quest_get_resource_count(run->quest); i++) {
		if (run->resources[i].flags & LF_QUEST_RESOURCE_FLAG_QUESTOR) {
			run->resources[i].flags &= ~(guint)LF_QUEST_RESOURCE_FLAG_QUESTOR;
			lf_quest_world_talk(self->world, run->quest, run->uid, LF_QUEST_TALK_DROP_QUESTOR,
			                    -1, (gint)i, -1, 0);
		}
	}
	lf_quest_world_quest_ended(self->world, run->quest, run->uid);
	g_signal_emit(self, signals[SIGNAL_QUEST_ENDED], 0, run->uid,
	              lf_quest_get_name(run->quest), run->success);
}

/* Quest.Update */
static void
run_update(
	LfQuestMachine *self,
	LfQuestRun     *run
){
	guint n;
	guint i;

	if (run->complete)
		return;
	if (run->ticks_to_end > 0 && --run->ticks_to_end == 0)
		run->complete = TRUE;

	n = lf_quest_get_resource_count(run->quest);
	for (i = 0; i < n; i++) {
		if (lf_quest_get_resource(run->quest, i)->kind == LF_QUEST_RESOURCE_CLOCK)
			clock_tick(self, run, i);
	}

	for (i = 0; i < lf_quest_get_task_count(run->quest); i++) {
		guint r;

		if (run->tasks[i].dropped)
			continue;
		if (run->quest_break || run->complete) {
			run->quest_break = FALSE;
			return;
		}
		task_update(self, run, i);
		/* clicks a task consumed are released before the next task */
		for (r = 0; r < run->rearms->len; r++)
			run->resources[g_array_index(run->rearms, guint, r)].clicked = FALSE;
		g_array_set_size(run->rearms, 0);
	}

	/* PostTick: every click lasts one tick */
	for (i = 0; i < n; i++)
		run->resources[i].clicked = FALSE;
}

/* QuestMachine.Tick */
void
lf_quest_machine_tick(LfQuestMachine *self)
{
	guint64 current;
	guint i;

	g_return_if_fail(LF_IS_QUEST_MACHINE(self));

	/* scheduled quests start first; a failing one is dropped */
	for (i = 0; i < self->runs->len; i++) {
		LfQuestRun *run;
		g_autoptr(GError) error = NULL;

		run = (LfQuestRun *)g_ptr_array_index(self->runs, i);
		if (run->started || run->held)
			continue;
		if (!run_start(self, run, &error)) {
			g_warning("quest machine: %s will not start: %s",
			          lf_quest_get_name(run->quest), error->message);
			g_ptr_array_remove_index(self->runs, i);
			i--;
		}
	}

	/* update; quests started during the loop wait for the next tick */
	current = now(self);
	for (i = 0; i < self->runs->len; i++) {
		LfQuestRun *run;

		run = (LfQuestRun *)g_ptr_array_index(self->runs, i);
		if (!run->started)
			continue;
		/* U8.2: a quest set aside (abandoned) does nothing until reclaimed */
		if (!run->complete && !run->suspended)
			run_update(self, run);
		if (run->complete && !run->tombstoned)
			run_tombstone(self, run);
	}

	/* forget tombstones older than a game week */
	for (i = 0; i < self->runs->len; i++) {
		LfQuestRun *run;

		run = (LfQuestRun *)g_ptr_array_index(self->runs, i);
		if (run->tombstoned && current > run->tombstone_time &&
		    current - run->tombstone_time > LF_QUEST_TOMBSTONE_SECONDS) {
			g_ptr_array_remove_index(self->runs, i);
			i--;
		}
	}

	/* one-tick events */
	self->npc_clicked = -1;
	self->spell_cast = -1;
	g_clear_pointer(&self->effect_cast, g_free);
}

guint
lf_quest_machine_update(
	LfQuestMachine *self,
	gdouble         dt
){
	const gdouble period = 1.0 / (gdouble)LF_QUEST_MACHINE_TICKS_PER_SECOND;
	guint ticks;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), 0);

	if (dt > 0.0)
		self->accumulator += dt;
	ticks = 0;
	while (self->accumulator >= period && ticks < LF_QUEST_MACHINE_TICKS_PER_SECOND) {
		self->accumulator -= period;
		lf_quest_machine_tick(self);
		ticks++;
	}
	/* a long frame does not queue up a backlog of ticks */
	if (self->accumulator >= period)
		self->accumulator = 0.0;
	return ticks;
}

/* --- journal --- */

void
lf_quest_machine_add_log_step(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           step,
	guint           message
){
	LfQuestLogStep entry;
	guint i;

	entry.step = step;
	entry.message = message;
	entry.time = now(self);
	for (i = 0; i < run->log->len; i++) {
		if (g_array_index(run->log, LfQuestLogStep, i).step == step) {
			g_array_index(run->log, LfQuestLogStep, i) = entry;
			g_signal_emit(self, signals[SIGNAL_JOURNAL_CHANGED], 0, run->uid);
			return;
		}
	}
	g_array_append_val(run->log, entry);
	g_signal_emit(self, signals[SIGNAL_JOURNAL_CHANGED], 0, run->uid);
}

void
lf_quest_machine_remove_log_step(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           step
){
	guint i;

	for (i = 0; i < run->log->len; i++) {
		if (g_array_index(run->log, LfQuestLogStep, i).step == step) {
			g_array_remove_index(run->log, i);
			g_signal_emit(self, signals[SIGNAL_JOURNAL_CHANGED], 0, run->uid);
			return;
		}
	}
}

/* Quest.GetLogMessages: nothing once the quest is complete */
static void
append_log(
	LfQuestMachine *self,
	LfQuestRun     *run,
	gboolean        finished,
	GPtrArray      *out
){
	guint i;

	if ((run->complete && !finished) || !run->started)
		return;
	for (i = 0; i < run->log->len; i++) {
		const LfQuestLogStep *step;
		LfQuestLogEntry *entry;

		step = &g_array_index(run->log, LfQuestLogStep, i);
		entry = g_new0(LfQuestLogEntry, 1);
		entry->uid = run->uid;
		entry->quest = g_strdup(lf_quest_get_name(run->quest));
		entry->step = step->step;
		entry->message = step->message;
		entry->time = step->time;
		entry->lines = expand_message(self, run, step->message, 0);
		if (entry->lines == NULL)
			entry->lines = g_new0(gchar *, 1);
		g_ptr_array_add(out, entry);
	}
}

GPtrArray *
lf_quest_machine_get_log(
	LfQuestMachine *self,
	guint64         uid
){
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_log_entry_free);
	for (i = 0; i < self->runs->len; i++) {
		LfQuestRun *run;

		run = (LfQuestRun *)g_ptr_array_index(self->runs, i);
		if (uid == 0 || run->uid == uid)
			append_log(self, run, FALSE, out);
	}
	return out;
}

GPtrArray *
lf_quest_machine_get_run_log(
	LfQuestMachine *self,
	guint64         uid
){
	GPtrArray *out;
	LfQuestRun *run;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_log_entry_free);
	run = lf_quest_machine_find_run(self, uid);
	if (run != NULL)
		append_log(self, run, TRUE, out);
	return out;
}

/* --- shared helpers --- */

void
lf_quest_machine_resource_flags_changed(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           resource
){
	lf_quest_world_resource_changed(self->world, run->quest, run->uid, resource,
	                                run->resources[resource].flags);
}

gint
lf_quest_machine_person_faction(
	LfQuestRun *run,
	guint       person
){
	const LfQuestResource *r;

	if (run->resources[person].binding.faction_id >= 0)
		return run->resources[person].binding.faction_id;
	r = lf_quest_get_resource(run->quest, person);
	if (r->person_group == LF_QUEST_PERSON_GROUP_FACTION)
		return r->person_faction;
	return -1;
}

void
lf_quest_machine_schedule_rearm(
	LfQuestRun *run,
	guint       resource
){
	/* classic quests (the QBN front end) let every task of the tick see
	 * a click: Queen Barenziah's "clicked" (S0000011 S.00) comes before
	 * the "toting the book and clicked" that ends the quest, and taking
	 * the click first kept the book from ever being handed over.  The
	 * first-come click is Daggerfall Unity's fix for its own scripts
	 * (Quest.ScheduleClickRearm, N0B00Y16), kept for them. */
	if (lf_quest_get_source(run->quest) == LF_QUEST_SOURCE_QBN)
		return;
	g_array_append_val(run->rearms, resource);
}

guint
lf_quest_machine_add_prompt(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           message,
	const gint     *buttons,
	const gint     *tasks,
	guint           n_buttons
){
	g_auto(GStrv) lines = NULL;
	LfQuestPrompt *prompt;
	guint i;

	prompt = g_new0(LfQuestPrompt, 1);
	prompt->id = self->next_prompt++;
	prompt->uid = run->uid;
	prompt->n_buttons = MIN(n_buttons, 4u);
	for (i = 0; i < prompt->n_buttons; i++) {
		prompt->buttons[i] = buttons[i];
		prompt->tasks[i] = tasks[i];
	}
	g_ptr_array_add(self->prompts, prompt);

	lines = expand_message(self, run, message, -1);
	if (lines == NULL)
		lines = g_new0(gchar *, 1);
	lf_quest_world_show_prompt(self->world, run->quest, run->uid, prompt->id, message,
	                           (const gchar * const *)lines, prompt->buttons, prompt->n_buttons);
	g_signal_emit(self, signals[SIGNAL_MESSAGE], 0, run->uid, message, LF_QUEST_MESSAGE_POPUP);
	return prompt->id;
}

gboolean
lf_quest_machine_answer_prompt(
	LfQuestMachine *self,
	guint           prompt,
	gint            button
){
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);

	for (i = 0; i < self->prompts->len; i++) {
		LfQuestPrompt *p;
		LfQuestRun *run;
		guint b;

		p = (LfQuestPrompt *)g_ptr_array_index(self->prompts, i);
		if (p->id != prompt)
			continue;
		for (b = 0; b < p->n_buttons; b++) {
			if (p->buttons[b] != button)
				continue;
			run = lf_quest_machine_find_run(self, p->uid);
			if (run != NULL && !run->complete && p->tasks[b] >= 0)
				lf_quest_machine_task_set(self, run, (guint)p->tasks[b], TRUE);
			g_ptr_array_remove_index(self->prompts, i);
			return TRUE;
		}
		return FALSE;
	}
	return FALSE;
}

guint *
lf_quest_machine_get_pending_prompts(
	LfQuestMachine *self,
	guint          *n_prompts
){
	guint *ids;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), NULL);
	g_return_val_if_fail(n_prompts != NULL, NULL);

	*n_prompts = self->prompts->len;
	ids = g_new0(guint, self->prompts->len + 1);
	for (i = 0; i < self->prompts->len; i++)
		ids[i] = ((LfQuestPrompt *)g_ptr_array_index(self->prompts, i))->id;
	return ids;
}

/* --- queries --- */

guint64 *
lf_quest_machine_get_quest_uids(
	LfQuestMachine *self,
	guint          *n_uids
){
	guint64 *uids;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), NULL);
	g_return_val_if_fail(n_uids != NULL, NULL);

	*n_uids = self->runs->len;
	uids = g_new0(guint64, self->runs->len + 1);
	for (i = 0; i < self->runs->len; i++)
		uids[i] = ((LfQuestRun *)g_ptr_array_index(self->runs, i))->uid;
	return uids;
}

guint64
lf_quest_machine_find_quest(
	LfQuestMachine *self,
	const gchar    *name
){
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), 0);
	g_return_val_if_fail(name != NULL, 0);

	for (i = self->runs->len; i > 0; i--) {
		LfQuestRun *run;

		run = (LfQuestRun *)g_ptr_array_index(self->runs, i - 1);
		if (!run->tombstoned && g_ascii_strcasecmp(lf_quest_get_name(run->quest), name) == 0)
			return run->uid;
	}
	return 0;
}

LfQuest *
lf_quest_machine_get_quest(
	LfQuestMachine *self,
	guint64         uid
){
	LfQuestRun *run;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), NULL);

	run = lf_quest_machine_find_run(self, uid);
	return run != NULL ? run->quest : NULL;
}

LfQuestStatus
lf_quest_machine_get_status(
	LfQuestMachine *self,
	guint64         uid
){
	LfQuestRun *run;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), LF_QUEST_STATUS_NONE);

	run = lf_quest_machine_find_run(self, uid);
	if (run == NULL)
		return LF_QUEST_STATUS_NONE;
	if (!run->started)
		return LF_QUEST_STATUS_SCHEDULED;
	if (run->tombstoned)
		return LF_QUEST_STATUS_TOMBSTONED;
	if (run->complete)
		return LF_QUEST_STATUS_COMPLETE;
	return LF_QUEST_STATUS_ACTIVE;
}

gboolean
lf_quest_machine_get_success(
	LfQuestMachine *self,
	guint64         uid
){
	LfQuestRun *run;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);

	run = lf_quest_machine_find_run(self, uid);
	return run != NULL && run->success;
}

gboolean
lf_quest_machine_is_task_set(
	LfQuestMachine *self,
	guint64         uid,
	const gchar    *task
){
	LfQuestRun *run;
	gint index;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);
	g_return_val_if_fail(task != NULL, FALSE);

	run = lf_quest_machine_find_run(self, uid);
	if (run == NULL)
		return FALSE;
	index = lf_quest_find_task(run->quest, task);
	return index >= 0 && lf_quest_machine_task_get(self, run, (guint)index);
}

gboolean
lf_quest_machine_set_task(
	LfQuestMachine *self,
	guint64         uid,
	const gchar    *task,
	gboolean        set
){
	LfQuestRun *run;
	gint index;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);
	g_return_val_if_fail(task != NULL, FALSE);

	run = lf_quest_machine_find_run(self, uid);
	if (run == NULL)
		return FALSE;
	index = lf_quest_find_task(run->quest, task);
	if (index < 0)
		return FALSE;
	lf_quest_machine_task_set(self, run, (guint)index, set);
	return TRUE;
}

gboolean
lf_quest_machine_get_global(
	LfQuestMachine *self,
	guint           index
){
	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);
	g_return_val_if_fail(index < LF_QUEST_GLOBAL_VAR_COUNT, FALSE);
	return self->globals[index];
}

void
lf_quest_machine_set_global(
	LfQuestMachine *self,
	guint           index,
	gboolean        value
){
	g_return_if_fail(LF_IS_QUEST_MACHINE(self));
	g_return_if_fail(index < LF_QUEST_GLOBAL_VAR_COUNT);
	self->globals[index] = value != FALSE;
}

/* the run and resource index named @name, or FALSE */
static gboolean
find_resource(
	LfQuestMachine  *self,
	guint64          uid,
	const gchar     *name,
	LfQuestRun     **run,
	guint           *index
){
	gint found;

	*run = lf_quest_machine_find_run(self, uid);
	if (*run == NULL || name == NULL)
		return FALSE;
	found = lf_quest_find_resource((*run)->quest, name);
	if (found < 0)
		return FALSE;
	*index = (guint)found;
	return TRUE;
}

guint
lf_quest_machine_get_resource_flags(
	LfQuestMachine *self,
	guint64         uid,
	const gchar    *resource
){
	LfQuestRun *run;
	guint index;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), 0);

	if (!find_resource(self, uid, resource, &run, &index))
		return 0;
	return run->resources[index].flags;
}

const LfQuestBinding *
lf_quest_machine_get_binding(
	LfQuestMachine *self,
	guint64         uid,
	const gchar    *resource
){
	LfQuestRun *run;
	guint index;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), NULL);

	if (!find_resource(self, uid, resource, &run, &index))
		return NULL;
	return &run->resources[index].binding;
}

gboolean
lf_quest_machine_is_building_site(
	LfQuestMachine *self,
	gint            map_x,
	gint            map_y,
	gint            building
){
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);

	for (i = 0; i < self->runs->len; i++) {
		LfQuestRun *run = (LfQuestRun *)g_ptr_array_index(self->runs, i);
		guint r;

		if (!run->started || !run->bound || run->complete || run->tombstoned || run->suspended)
			continue;
		for (r = 0; r < lf_quest_get_resource_count(run->quest); r++) {
			const LfQuestBinding *site = &run->resources[r].binding;

			LfQuestResourceKind kind = lf_quest_get_resource(run->quest, r)->kind;

			/* a place, or a person who stands in a building (the house
			 * the quest put them in) */
			if ((kind == LF_QUEST_RESOURCE_PLACE || kind == LF_QUEST_RESOURCE_PERSON) &&
			    site->site_kind == LF_QUEST_SITE_BUILDING && site->building == building &&
			    site->map_x == map_x && site->map_y == map_y)
				return TRUE;
		}
	}
	return FALSE;
}

gboolean
lf_quest_machine_get_clock(
	LfQuestMachine *self,
	guint64         uid,
	const gchar    *clock,
	gboolean       *running,
	gint           *remaining
){
	LfQuestRun *run;
	guint index;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);

	if (!find_resource(self, uid, clock, &run, &index) ||
	    lf_quest_get_resource(run->quest, index)->kind != LF_QUEST_RESOURCE_CLOCK)
		return FALSE;
	if (running != NULL)
		*running = run->resources[index].clock_enabled;
	if (remaining != NULL)
		*remaining = run->resources[index].clock_remaining;
	return TRUE;
}

gint
lf_quest_machine_get_foe_kills(
	LfQuestMachine *self,
	guint64         uid,
	const gchar    *foe
){
	LfQuestRun *run;
	guint index;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), -1);

	if (!find_resource(self, uid, foe, &run, &index) ||
	    lf_quest_get_resource(run->quest, index)->kind != LF_QUEST_RESOURCE_FOE)
		return -1;
	return run->resources[index].kills;
}

/* --- events --- */

/* the active run @uid and a resource of @kind, or NULL */
static LfQuestRun *
event_run(
	LfQuestMachine      *self,
	guint64              uid,
	guint                resource,
	LfQuestResourceKind  kind
){
	LfQuestRun *run;
	const LfQuestResource *r;

	run = lf_quest_machine_find_run(self, uid);
	if (run == NULL || !run->started || run->complete || run->suspended)
		return NULL;
	r = lf_quest_get_resource(run->quest, resource);
	if (r == NULL || r->kind != kind)
		return NULL;
	return run;
}

/* QuestResource.SetPlayerClicked: muted or destroyed persons ignore it */
gboolean
lf_quest_machine_click(
	LfQuestMachine *self,
	guint64         uid,
	guint           resource
){
	LfQuestRun *run;
	const LfQuestResource *r;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);

	run = lf_quest_machine_find_run(self, uid);
	if (run == NULL || !run->started || run->complete || run->suspended)
		return FALSE;
	r = lf_quest_get_resource(run->quest, resource);
	if (r == NULL)
		return FALSE;
	if (r->kind == LF_QUEST_RESOURCE_PERSON &&
	    (run->resources[resource].flags &
	     (LF_QUEST_RESOURCE_FLAG_MUTED | LF_QUEST_RESOURCE_FLAG_DESTROYED)) != 0)
		return FALSE;
	run->resources[resource].clicked = TRUE;
	return TRUE;
}

void
lf_quest_machine_foe_killed(
	LfQuestMachine *self,
	guint64         uid,
	guint           foe
){
	LfQuestRun *run;

	g_return_if_fail(LF_IS_QUEST_MACHINE(self));

	run = event_run(self, uid, foe, LF_QUEST_RESOURCE_FOE);
	if (run != NULL)
		run->resources[foe].kills++;
}

void
lf_quest_machine_foe_injured(
	LfQuestMachine *self,
	guint64         uid,
	guint           foe
){
	LfQuestRun *run;

	g_return_if_fail(LF_IS_QUEST_MACHINE(self));

	run = event_run(self, uid, foe, LF_QUEST_RESOURCE_FOE);
	if (run != NULL)
		run->resources[foe].injured = TRUE;
}

/* Item use: "used N" text, and item-used-do watches the flag */
void
lf_quest_machine_item_used(
	LfQuestMachine *self,
	guint64         uid,
	guint           item
){
	LfQuestRun *run;
	const LfQuestResource *r;

	g_return_if_fail(LF_IS_QUEST_MACHINE(self));

	run = event_run(self, uid, item, LF_QUEST_RESOURCE_ITEM);
	if (run == NULL)
		return;
	r = lf_quest_get_resource(run->quest, item);
	if (r->used_message != 0)
		lf_quest_machine_show_message(self, run, r->used_message, LF_QUEST_MESSAGE_POPUP, FALSE);
	if (run->resources[item].watching)
		run->resources[item].used = TRUE;
}

gboolean
lf_quest_machine_item_dropped(
	LfQuestMachine *self,
	guint64         uid,
	guint           item
){
	LfQuestRun *run;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);

	run = event_run(self, uid, item, LF_QUEST_RESOURCE_ITEM);
	if (run == NULL || !run->resources[item].watching || !run->resources[item].allow_drop)
		return FALSE;
	run->resources[item].dropped = TRUE;
	return TRUE;
}

void
lf_quest_machine_npc_clicked(
	LfQuestMachine *self,
	gint            faction
){
	g_return_if_fail(LF_IS_QUEST_MACHINE(self));
	self->npc_clicked = faction;
}

void
lf_quest_machine_spell_cast(
	LfQuestMachine *self,
	gint            spell,
	const gchar    *effect
){
	g_return_if_fail(LF_IS_QUEST_MACHINE(self));

	if (spell >= 0)
		self->spell_cast = spell;
	if (effect != NULL) {
		g_free(self->effect_cast);
		self->effect_cast = g_strdup(effect);
	}
}

void
lf_quest_machine_location_entered(
	LfQuestMachine *self,
	gint            location_type
){
	g_return_if_fail(LF_IS_QUEST_MACHINE(self));
	self->location_previous = self->location_current;
	self->location_current = location_type;
}

void
lf_quest_machine_location_exited(LfQuestMachine *self)
{
	g_return_if_fail(LF_IS_QUEST_MACHINE(self));
	self->location_previous = self->location_current;
	self->location_current = -1;
}

/* --- save / restore --- */

static GVariant *
binding_to_variant(const LfQuestBinding *b)
{
	GVariantBuilder builder;

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
#define PUT_STR(key, field) \
	if (b->field != NULL) g_variant_builder_add(&builder, "{sv}", key, g_variant_new_string(b->field))
	PUT_STR("name", name);
	PUT_STR("location-name", location_name);
	PUT_STR("place-name", place_name);
	PUT_STR("region-name", region_name);
	PUT_STR("details", details);
	PUT_STR("faction-name", faction_name);
#undef PUT_STR
	g_variant_builder_add(&builder, "{sv}", "site",
	                      g_variant_new("(iiiiiiiii)", (gint)b->site_kind, b->region, b->location,
	                                    b->building, b->map_x, b->map_y, b->faction_id,
	                                    (gint)b->gender, b->gold));
	return g_variant_builder_end(&builder);
}

static void
binding_from_variant(
	LfQuestBinding *b,
	GVariant       *v
){
	g_autoptr(GVariantDict) dict = NULL;
	gint kind;
	gint gender;

	lf_quest_binding_clear(b);
	lf_quest_binding_init(b, NULL);
	dict = g_variant_dict_new(v);
	g_variant_dict_lookup(dict, "name", "s", &b->name);
	g_variant_dict_lookup(dict, "location-name", "s", &b->location_name);
	g_variant_dict_lookup(dict, "place-name", "s", &b->place_name);
	g_variant_dict_lookup(dict, "region-name", "s", &b->region_name);
	g_variant_dict_lookup(dict, "details", "s", &b->details);
	g_variant_dict_lookup(dict, "faction-name", "s", &b->faction_name);
	if (g_variant_dict_lookup(dict, "site", "(iiiiiiiii)", &kind, &b->region, &b->location,
	                          &b->building, &b->map_x, &b->map_y, &b->faction_id,
	                          &gender, &b->gold)) {
		b->site_kind = (LfQuestSiteKind)kind;
		b->gender = (LfQuestGender)gender;
	}
}

static GVariant *
run_to_variant(LfQuestRun *run)
{
	GVariantBuilder builder;
	GVariantBuilder list;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "uid", g_variant_new_uint64(run->uid));
	g_variant_builder_add(&builder, "{sv}", "name", g_variant_new_string(lf_quest_get_name(run->quest)));
	g_variant_builder_add(&builder, "{sv}", "flags",
	                      g_variant_new("(bbbbb)", run->started, run->complete, run->success,
	                                    run->tombstoned, run->quest_break));
	g_variant_builder_add(&builder, "{sv}", "times",
	                      g_variant_new("(tti)", run->start_time, run->tombstone_time, run->ticks_to_end));
	g_variant_builder_add(&builder, "{sv}", "shape",
	                      g_variant_new("(uuu)", lf_quest_get_task_count(run->quest),
	                                    lf_quest_get_action_count(run->quest),
	                                    lf_quest_get_resource_count(run->quest)));

	g_variant_builder_init(&list, G_VARIANT_TYPE("a(bbb)"));
	for (i = 0; i < lf_quest_get_task_count(run->quest); i++)
		g_variant_builder_add(&list, "(bbb)", run->tasks[i].triggered,
		                      run->tasks[i].prev_triggered, run->tasks[i].dropped);
	g_variant_builder_add(&builder, "{sv}", "tasks", g_variant_builder_end(&list));

	g_variant_builder_init(&list, G_VARIANT_TYPE("a(bbxxx)"));
	for (i = 0; i < lf_quest_get_action_count(run->quest); i++)
		g_variant_builder_add(&list, "(bbxxx)", run->actions[i].complete, run->actions[i].flag,
		                      run->actions[i].a, run->actions[i].b, run->actions[i].c);
	g_variant_builder_add(&builder, "{sv}", "actions", g_variant_builder_end(&list));

	g_variant_builder_init(&list, G_VARIANT_TYPE("a(bubbbiitibbbba{sv})"));
	for (i = 0; i < lf_quest_get_resource_count(run->quest); i++) {
		const LfQuestResourceState *s;

		s = &run->resources[i];
		g_variant_builder_add(&list, "(bubbbiitibbbb@a{sv})", s->clicked, s->flags, s->bound,
		                      s->clock_enabled, s->clock_finished, s->clock_start,
		                      s->clock_remaining, s->clock_sample, s->kills, s->injured,
		                      s->used, s->dropped, s->watching, binding_to_variant(&s->binding));
	}
	g_variant_builder_add(&builder, "{sv}", "resources", g_variant_builder_end(&list));

	/* allow_drop is recomputed by its condition every tick; not saved */
	g_variant_builder_init(&list, G_VARIANT_TYPE("a(uut)"));
	for (i = 0; i < run->log->len; i++) {
		const LfQuestLogStep *step;

		step = &g_array_index(run->log, LfQuestLogStep, i);
		g_variant_builder_add(&list, "(uut)", step->step, step->message, step->time);
	}
	g_variant_builder_add(&builder, "{sv}", "log", g_variant_builder_end(&list));
	g_variant_builder_add(&builder, "{sv}", "once",
	                      g_variant_new_fixed_array(G_VARIANT_TYPE_UINT32, run->once->data,
	                                                run->once->len, sizeof(guint)));
	g_variant_builder_add(&builder, "{sv}", "rearms",
	                      g_variant_new_fixed_array(G_VARIANT_TYPE_UINT32, run->rearms->data,
	                                                run->rearms->len, sizeof(guint)));
	return g_variant_builder_end(&builder);
}

GVariant *
lf_quest_machine_save_state(LfQuestMachine *self)
{
	GVariantBuilder builder;
	GVariantBuilder list;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(SAVE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "counters",
	                      g_variant_new("(tutd)", self->next_uid, self->next_prompt, self->rng,
	                                    self->accumulator));
	g_variant_builder_init(&list, G_VARIANT_TYPE("ab"));
	for (i = 0; i < LF_QUEST_GLOBAL_VAR_COUNT; i++)
		g_variant_builder_add(&list, "b", self->globals[i] != FALSE);
	g_variant_builder_add(&builder, "{sv}", "globals", g_variant_builder_end(&list));
	g_variant_builder_add(&builder, "{sv}", "location",
	                      g_variant_new("(ii)", self->location_current, self->location_previous));

	g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->runs->len; i++) {
		LfQuestRun *run;

		/* an offer the player has not answered is not part of the game yet */
		run = (LfQuestRun *)g_ptr_array_index(self->runs, i);
		if (!run->held)
			g_variant_builder_add_value(&list, run_to_variant(run));
	}
	g_variant_builder_add(&builder, "{sv}", "quests", g_variant_builder_end(&list));

	g_variant_builder_init(&list, G_VARIANT_TYPE("a(utu(iiii)(iiii))"));
	for (i = 0; i < self->prompts->len; i++) {
		const LfQuestPrompt *p;

		p = (const LfQuestPrompt *)g_ptr_array_index(self->prompts, i);
		g_variant_builder_add(&list, "(utu(iiii)(iiii))", p->id, p->uid, p->n_buttons,
		                      p->buttons[0], p->buttons[1], p->buttons[2], p->buttons[3],
		                      p->tasks[0], p->tasks[1], p->tasks[2], p->tasks[3]);
	}
	g_variant_builder_add(&builder, "{sv}", "prompts", g_variant_builder_end(&list));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* rebuilds one run; the quest is reloaded by name and must have the saved shape */
static LfQuestRun *
run_from_variant(
	LfQuestMachine  *self,
	GVariant        *v,
	GError         **error
){
	g_autoptr(GVariantDict) dict = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GVariant) tasks = NULL;
	g_autoptr(GVariant) actions = NULL;
	g_autoptr(GVariant) resources = NULL;
	g_autoptr(GVariant) log = NULL;
	g_autoptr(GVariant) once = NULL;
	g_autoptr(GVariant) rearms = NULL;
	g_autofree gchar *name = NULL;
	LfQuestRun *run;
	GVariantIter iter;
	guint64 uid;
	guint n_tasks;
	guint n_actions;
	guint n_resources;
	const guint32 *ids;
	gsize n_ids;
	guint i;

	dict = g_variant_dict_new(v);
	if (!g_variant_dict_lookup(dict, "uid", "t", &uid) ||
	    !g_variant_dict_lookup(dict, "name", "s", &name) ||
	    !g_variant_dict_lookup(dict, "shape", "(uuu)", &n_tasks, &n_actions, &n_resources)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a saved quest lacks uid, name or shape");
		return NULL;
	}
	quest = load_quest(self, name, error);
	if (quest == NULL)
		return NULL;
	if (lf_quest_get_task_count(quest) != n_tasks ||
	    lf_quest_get_action_count(quest) != n_actions ||
	    lf_quest_get_resource_count(quest) != n_resources) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "saved quest %s has %u tasks, %u actions, %u resources; the loaded one %u, %u, %u",
		            name, n_tasks, n_actions, n_resources, lf_quest_get_task_count(quest),
		            lf_quest_get_action_count(quest), lf_quest_get_resource_count(quest));
		return NULL;
	}
	tasks = g_variant_dict_lookup_value(dict, "tasks", G_VARIANT_TYPE("a(bbb)"));
	actions = g_variant_dict_lookup_value(dict, "actions", G_VARIANT_TYPE("a(bbxxx)"));
	resources = g_variant_dict_lookup_value(dict, "resources",
	                                        G_VARIANT_TYPE("a(bubbbiitibbbba{sv})"));
	log = g_variant_dict_lookup_value(dict, "log", G_VARIANT_TYPE("a(uut)"));
	once = g_variant_dict_lookup_value(dict, "once", G_VARIANT_TYPE("au"));
	rearms = g_variant_dict_lookup_value(dict, "rearms", G_VARIANT_TYPE("au"));
	if (tasks == NULL || actions == NULL || resources == NULL || log == NULL ||
	    once == NULL || rearms == NULL ||
	    g_variant_n_children(tasks) != n_tasks || g_variant_n_children(actions) != n_actions ||
	    g_variant_n_children(resources) != n_resources) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "saved quest %s is incomplete", name);
		return NULL;
	}

	run = run_new(quest, uid);
	if (!g_variant_dict_lookup(dict, "flags", "(bbbbb)", &run->started, &run->complete,
	                           &run->success, &run->tombstoned, &run->quest_break) ||
	    !g_variant_dict_lookup(dict, "times", "(tti)", &run->start_time, &run->tombstone_time,
	                           &run->ticks_to_end)) {
		run_free(run);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "saved quest %s lacks its flags", name);
		return NULL;
	}
	/* a started run was bound before it started (run_start()), and its
	 * bindings are restored below: bound again, or every check of a
	 * bound run (lf_quest_machine_is_building_site(): a quest's house
	 * stayed locked after a load, and Helseth's courier ran out of time
	 * at Lord Castellian's door) skips it */
	run->bound = run->started;

	g_variant_iter_init(&iter, tasks);
	for (i = 0; i < n_tasks; i++)
		g_variant_iter_next(&iter, "(bbb)", &run->tasks[i].triggered,
		                    &run->tasks[i].prev_triggered, &run->tasks[i].dropped);
	g_variant_iter_init(&iter, actions);
	for (i = 0; i < n_actions; i++)
		g_variant_iter_next(&iter, "(bbxxx)", &run->actions[i].complete, &run->actions[i].flag,
		                    &run->actions[i].a, &run->actions[i].b, &run->actions[i].c);
	g_variant_iter_init(&iter, resources);
	for (i = 0; i < n_resources; i++) {
		LfQuestResourceState *s;
		g_autoptr(GVariant) binding = NULL;

		s = &run->resources[i];
		g_variant_iter_next(&iter, "(bubbbiitibbbb@a{sv})", &s->clicked, &s->flags, &s->bound,
		                    &s->clock_enabled, &s->clock_finished, &s->clock_start,
		                    &s->clock_remaining, &s->clock_sample, &s->kills, &s->injured,
		                    &s->used, &s->dropped, &s->watching, &binding);
		binding_from_variant(&s->binding, binding);
	}
	g_variant_iter_init(&iter, log);
	{
		LfQuestLogStep step;

		while (g_variant_iter_next(&iter, "(uut)", &step.step, &step.message, &step.time))
			g_array_append_val(run->log, step);
	}
	ids = (const guint32 *)g_variant_get_fixed_array(once, &n_ids, sizeof(guint32));
	for (i = 0; i < n_ids; i++)
		g_array_append_val(run->once, ids[i]);
	ids = (const guint32 *)g_variant_get_fixed_array(rearms, &n_ids, sizeof(guint32));
	for (i = 0; i < n_ids; i++) {
		if (ids[i] < n_resources)
			g_array_append_val(run->rearms, ids[i]);
	}
	return run;
}

gboolean
lf_quest_machine_restore_state(
	LfQuestMachine  *self,
	GVariant        *state,
	GError         **error
){
	g_autoptr(GVariantDict) dict = NULL;
	g_autoptr(GVariant) quests = NULL;
	g_autoptr(GVariant) prompts = NULL;
	g_autoptr(GVariant) globals = NULL;
	g_autoptr(GPtrArray) runs = NULL;
	g_autoptr(GPtrArray) pending = NULL;
	GVariantIter iter;
	GVariant *child;
	guint32 version;
	guint64 next_uid;
	guint next_prompt;
	guint64 rng;
	gdouble accumulator;
	gint location_current;
	gint location_previous;
	gboolean values[LF_QUEST_GLOBAL_VAR_COUNT];
	gsize n_values;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "quest state is not a dictionary");
		return FALSE;
	}
	dict = g_variant_dict_new(state);
	if (!g_variant_dict_lookup(dict, "version", "u", &version) || version != SAVE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "unknown quest state version");
		return FALSE;
	}
	quests = g_variant_dict_lookup_value(dict, "quests", G_VARIANT_TYPE("aa{sv}"));
	prompts = g_variant_dict_lookup_value(dict, "prompts", G_VARIANT_TYPE("a(utu(iiii)(iiii))"));
	globals = g_variant_dict_lookup_value(dict, "globals", G_VARIANT_TYPE("ab"));
	if (quests == NULL || prompts == NULL || globals == NULL ||
	    !g_variant_dict_lookup(dict, "counters", "(tutd)", &next_uid, &next_prompt, &rng,
	                           &accumulator) ||
	    !g_variant_dict_lookup(dict, "location", "(ii)", &location_current, &location_previous)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "quest state is incomplete");
		return FALSE;
	}
	n_values = g_variant_n_children(globals);
	if (n_values == LF_QUEST_GLOBAL_VAR_COUNT) {
		for (i = 0; i < LF_QUEST_GLOBAL_VAR_COUNT; i++) {
			g_autoptr(GVariant) value = NULL;

			value = g_variant_get_child_value(globals, i);
			values[i] = g_variant_get_boolean(value);
		}
	}
	if (n_values != LF_QUEST_GLOBAL_VAR_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "quest state has %" G_GSIZE_FORMAT
		            " globals", n_values);
		return FALSE;
	}

	/* stage everything first: a failure leaves the machine untouched */
	runs = g_ptr_array_new_with_free_func((GDestroyNotify)run_free);
	g_variant_iter_init(&iter, quests);
	while ((child = g_variant_iter_next_value(&iter)) != NULL) {
		LfQuestRun *run;

		run = run_from_variant(self, child, error);
		g_variant_unref(child);
		if (run == NULL)
			return FALSE;
		g_ptr_array_add(runs, run);
	}
	pending = g_ptr_array_new_with_free_func(g_free);
	g_variant_iter_init(&iter, prompts);
	{
		LfQuestPrompt p;

		while (g_variant_iter_next(&iter, "(utu(iiii)(iiii))", &p.id, &p.uid, &p.n_buttons,
		                           &p.buttons[0], &p.buttons[1], &p.buttons[2], &p.buttons[3],
		                           &p.tasks[0], &p.tasks[1], &p.tasks[2], &p.tasks[3])) {
			p.n_buttons = MIN(p.n_buttons, 4u);
			g_ptr_array_add(pending, g_memdup2(&p, sizeof(p)));
		}
	}

	/* apply */
	g_ptr_array_set_size(self->runs, 0);
	for (i = 0; i < runs->len; i++)
		g_ptr_array_add(self->runs, g_ptr_array_index(runs, i));
	g_ptr_array_set_free_func(runs, NULL);
	g_ptr_array_set_size(self->prompts, 0);
	for (i = 0; i < pending->len; i++)
		g_ptr_array_add(self->prompts, g_ptr_array_index(pending, i));
	g_ptr_array_set_free_func(pending, NULL);
	for (i = 0; i < LF_QUEST_GLOBAL_VAR_COUNT; i++)
		self->globals[i] = values[i] != FALSE;
	self->next_uid = next_uid;
	self->next_prompt = next_prompt;
	self->rng = rng != 0 ? rng : 1;
	self->accumulator = accumulator;
	self->location_current = location_current;
	self->location_previous = location_previous;
	self->npc_clicked = -1;
	self->spell_cast = -1;
	g_clear_pointer(&self->effect_cast, g_free);
	return TRUE;
}

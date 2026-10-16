/*
 * lf-quest-machine-ops.c - the quest machine's opcode handlers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity (MIT License):
 *   Copyright (C) 2009-2023 Daggerfall Workshop
 *   Original author: Gavin Clayton (interkarma@dfworkshop.net)
 *   Assets/Scripts/Game/Questing/Actions (every class): CheckTrigger (conditions)
 *   and Update (actions) of every action class, InitialiseOnSet
 *   (CreateFoe) and RearmAction (MuteNpc, PlaySound).
 *   See docs/licenses.org for the full notice.
 *
 * One function per opcode, dispatched by lf_quest_op_check() and
 * lf_quest_op_update().  Arguments arrive in the IR schema order
 * (lf-quest-types.c), already checked by lf_quest_add_action(), so the
 * handlers index them directly.  Everything outside the quest's own
 * state goes through LfQuestWorld; docs/quests/opcodes.org lists which
 * handlers are complete on their own and which need a world service.
 */

#include "librefall.h"
#include "quest/lf-quest-machine-private.h"

#include <string.h>

/* --- argument access --- */

static gint64
arg_int(
	const LfQuestAction *action,
	guint                i
){
	if (i >= action->n_args || action->args[i].kind != LF_QUEST_ARG_INT)
		return -1;
	return action->args[i].value;
}

/* a task or resource index, -1 when absent */
static gint
arg_ref(
	const LfQuestAction *action,
	guint                i
){
	if (i >= action->n_args || action->args[i].kind == LF_QUEST_ARG_NONE ||
	    action->args[i].kind == LF_QUEST_ARG_INT || action->args[i].kind == LF_QUEST_ARG_STRING)
		return -1;
	return action->args[i].index;
}

static const gchar *
arg_text(
	const LfQuestAction *action,
	guint                i
){
	if (i >= action->n_args || action->args[i].kind != LF_QUEST_ARG_STRING)
		return NULL;
	return action->args[i].text;
}

static LfQuestActionState *
state_of(
	LfQuestRun          *run,
	const LfQuestAction *action
){
	return &run->actions[action->index];
}

/* ActionTemplate.SetComplete */
static void
complete(
	LfQuestRun          *run,
	const LfQuestAction *action
){
	run->actions[action->index].complete = TRUE;
}

/* Quest.StartTask / ClearTask on an optional task argument */
static void
start_task(
	LfQuestMachine *self,
	LfQuestRun     *run,
	gint            task
){
	if (task >= 0)
		lf_quest_machine_task_set(self, run, (guint)task, TRUE);
}

static void
clear_task(
	LfQuestMachine *self,
	LfQuestRun     *run,
	gint            task
){
	if (task >= 0)
		lf_quest_machine_task_set(self, run, (guint)task, FALSE);
}

static void
popup(
	LfQuestMachine *self,
	LfQuestRun     *run,
	guint           message
){
	lf_quest_machine_show_message(self, run, message, LF_QUEST_MESSAGE_POPUP, FALSE);
}

static guint64
world_now(LfQuestMachine *self)
{
	return lf_quest_world_get_time(self->world);
}

/* --- conditions (CheckTrigger) --- */

/*
 * WhenTask.CheckEvals, term by term: "when" and "when not" seed the
 * running value, "and" needs both sides, "or" either; a true "and"
 * followed by an "or" short-circuits to true.
 */
static gboolean
check_when_task(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	gboolean left;
	gboolean right;
	guint i;

	left = FALSE;
	right = FALSE;
	for (i = 0; i < action->n_args; i++) {
		const LfQuestArg *term;
		gboolean is_or;

		term = &action->args[i];
		is_or = (term->flags & LF_QUEST_ARG_FLAG_OR) != 0;
		right = lf_quest_machine_task_get(self, run, (guint)term->index);
		if (term->flags & LF_QUEST_ARG_FLAG_NEGATED)
			right = !right;

		if (i == 0) {
			/* When / WhenNot */
			if (action->n_args == 1 && !right)
				return FALSE;
		} else if (!is_or) {
			/* And / AndNot */
			if (!left || !right) {
				if (i < action->n_args - 1)
					right = FALSE;
				else
					return FALSE;
			} else {
				right = TRUE;
			}
			if (right && i < action->n_args - 1 &&
			    (action->args[i + 1].flags & LF_QUEST_ARG_FLAG_OR) != 0)
				return TRUE;
		} else {
			/* Or / OrNot */
			if (!left && !right) {
				if (i < action->n_args - 1)
					right = FALSE;
				else
					return FALSE;
			} else {
				right = TRUE;
			}
		}
		left = right;
	}
	return TRUE;
}

/*
 * ClickedNpc / ClickedFoe: stays true once its task is set; a click
 * with a gold demand takes the gold or starts the "otherwise" task.
 */
static gboolean
check_clicked(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	guint                task,
	const LfQuestAction *action,
	gboolean             rearm
){
	gint resource;
	gint64 gold;

	if (lf_quest_machine_task_get(self, run, task))
		return TRUE;
	resource = arg_ref(action, 0);
	if (resource < 0 || !run->resources[resource].clicked)
		return FALSE;
	gold = arg_int(action, 1);
	if (gold > 0 && arg_ref(action, 2) >= 0) {
		gint have;

		have = lf_quest_world_get_player_gold(self->world);
		if (have >= gold) {
			lf_quest_world_set_player_gold(self->world, have - (gint)gold);
		} else {
			start_task(self, run, arg_ref(action, 2));
			return FALSE;
		}
	}
	if (action->message != 0)
		popup(self, run, action->message);
	if (rearm)
		lf_quest_machine_schedule_rearm(run, (guint)resource);
	return TRUE;
}

/* ClickedItem */
static gboolean
check_clicked_item(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	guint                task,
	const LfQuestAction *action
){
	gint item;

	if (lf_quest_machine_task_get(self, run, task))
		return TRUE;
	item = arg_ref(action, 0);
	if (!run->resources[item].clicked)
		return FALSE;
	if (action->message != 0)
		popup(self, run, action->message);
	return TRUE;
}

/* TotingItemAndClickedNpc */
static gboolean
check_toting(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	guint                task,
	const LfQuestAction *action
){
	gint item;
	gint person;

	if (lf_quest_machine_task_get(self, run, task))
		return TRUE;
	item = arg_ref(action, 0);
	person = arg_ref(action, 1);
	if (!run->resources[person].clicked)
		return FALSE;
	if (!lf_quest_world_player_has_item(self->world, run->quest, run->uid, (guint)item))
		return FALSE;
	lf_quest_machine_schedule_rearm(run, (guint)person);
	popup(self, run, action->message);
	return TRUE;
}

/* KilledFoe: at least N of the foe killed */
static gboolean
check_killed_foe(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	gint foe;
	gint64 needed;

	foe = arg_ref(action, 0);
	needed = MAX(arg_int(action, 1), 1);
	if (run->resources[foe].kills < needed)
		return FALSE;
	if (action->message != 0)
		popup(self, run, action->message);
	return TRUE;
}

/* InjuredFoe */
static gboolean
check_injured_foe(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	gint foe;

	foe = arg_ref(action, 0);
	if (!run->resources[foe].injured)
		return FALSE;
	if (action->message != 0)
		popup(self, run, action->message);
	return TRUE;
}

/* DailyFrom: the minute of the day is within the range */
static gboolean
check_daily_from(
	LfQuestMachine      *self,
	const LfQuestAction *action
){
	gint64 minute;

	minute = (gint64)((world_now(self) % 86400) / 60);
	return minute >= arg_int(action, 0) && minute <= arg_int(action, 1);
}

/*
 * DroppedItemAtPlace: the item may be dropped only at the place; once
 * dropped there the condition completes (and keeps its task set).
 */
static gboolean
check_dropped_item(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	guint                task,
	const LfQuestAction *action
){
	LfQuestResourceState *item;
	gint place;

	if (lf_quest_machine_task_get(self, run, task))
		return TRUE;
	item = &run->resources[arg_ref(action, 0)];
	place = arg_ref(action, 1);
	item->watching = TRUE;
	if (!lf_quest_world_is_player_at(self->world, &run->resources[place].binding)) {
		item->allow_drop = FALSE;
		return FALSE;
	}
	item->allow_drop = TRUE;
	if (!item->dropped)
		return FALSE;
	if (action->message != 0 && !state_of(run, action)->flag) {
		popup(self, run, action->message);
		state_of(run, action)->flag = TRUE;
	}
	complete(run, action);
	return TRUE;
}

/* WhenPcEntersExits: the location state, not an edge */
static gboolean
check_when_pc_enters_exits(
	LfQuestMachine      *self,
	const LfQuestAction *action
){
	gint64 type;

	type = arg_int(action, 1);
	if (arg_int(action, 0) == 1)
		return self->location_current >= 0 && (type == -1 || type == self->location_current);
	return self->location_previous >= 0 && (type == -1 || type == self->location_previous);
}

/*
 * WhenNpcIsAvailable: the NPC was just clicked and no other running
 * quest has them as a person resource.
 */
static gboolean
check_when_npc_available(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	gint64 faction;
	guint i;

	faction = arg_int(action, 0);
	if (faction < 0 || self->npc_clicked != faction)
		return FALSE;
	for (i = 0; i < self->runs->len; i++) {
		LfQuestRun *other;
		guint r;

		other = (LfQuestRun *)g_ptr_array_index(self->runs, i);
		if (other == run || other->complete || !other->started)
			continue;
		for (r = 0; r < lf_quest_get_resource_count(other->quest); r++) {
			if (lf_quest_get_resource(other->quest, r)->kind == LF_QUEST_RESOURCE_PERSON &&
			    lf_quest_machine_person_faction(other, r) == faction &&
			    (other->resources[r].flags & LF_QUEST_RESOURCE_FLAG_DESTROYED) == 0)
				return FALSE;
		}
	}
	return TRUE;
}

gboolean
lf_quest_op_check(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	guint                task,
	const LfQuestAction *action
){
	gint64 value;

	switch (action->op) {
	case LF_QUEST_OP_WHEN_PC_ENTERS_EXITS:
		return check_when_pc_enters_exits(self, action);
	case LF_QUEST_OP_WHEN_NPC_IS_AVAILABLE:
		return check_when_npc_available(self, run, action);
	case LF_QUEST_OP_WHEN_REPUTE_WITH:
		return arg_int(action, 0) >= 0 &&
		       lf_quest_world_get_reputation(self->world, (gint)arg_int(action, 0)) >= arg_int(action, 1);
	case LF_QUEST_OP_WHEN_SKILL_LEVEL:
		return lf_quest_world_get_player_skill(self->world, (gint)arg_int(action, 0)) >= arg_int(action, 1);
	case LF_QUEST_OP_WHEN_ATTRIBUTE_LEVEL:
		return lf_quest_world_get_player_attribute(self->world, (gint)arg_int(action, 0)) >= arg_int(action, 1);
	case LF_QUEST_OP_WHEN_TASK:
		return check_when_task(self, run, action);
	case LF_QUEST_OP_CLICKED_NPC:
		return check_clicked(self, run, task, action, TRUE);
	case LF_QUEST_OP_CLICKED_FOE:
		return check_clicked(self, run, task, action, TRUE);
	case LF_QUEST_OP_CLICKED_ITEM:
		return check_clicked_item(self, run, task, action);
	case LF_QUEST_OP_LEVEL_COMPLETED:
		return lf_quest_world_get_player_level(self->world) >= arg_int(action, 0);
	case LF_QUEST_OP_INJURED_FOE:
		return check_injured_foe(self, run, action);
	case LF_QUEST_OP_KILLED_FOE:
		return check_killed_foe(self, run, action);
	case LF_QUEST_OP_TOTING_ITEM_AND_CLICKED_NPC:
		return check_toting(self, run, task, action);
	case LF_QUEST_OP_DAILY_FROM:
		return check_daily_from(self, action);
	case LF_QUEST_OP_DROPPED_ITEM_AT_PLACE:
		return check_dropped_item(self, run, task, action);
	case LF_QUEST_OP_SEASON:
		value = lf_quest_world_get_environment(self->world, LF_QUEST_ENVIRONMENT_SEASON);
		return value >= 0 && value == arg_int(action, 0);
	case LF_QUEST_OP_WEATHER:
		value = lf_quest_world_get_environment(self->world, LF_QUEST_ENVIRONMENT_WEATHER);
		return value >= 0 && value == arg_int(action, 0);
	case LF_QUEST_OP_CLIMATE:
		value = lf_quest_world_get_environment(self->world,
		                                       arg_int(action, 1) == 1 ? LF_QUEST_ENVIRONMENT_CLIMATE_BASE
		                                                               : LF_QUEST_ENVIRONMENT_CLIMATE);
		return value >= 0 && value == arg_int(action, 0);
	default:
		return FALSE;
	}
}

/* --- actions (Update) --- */

/*
 * GivePc.Update: notify / silently rewards wait until the player is in
 * town between 7:00 and 18:00, then a random 40-500 ticks; "nothing"
 * and plain rewards complete the quest successfully and offer the item
 * after the "quest complete" message.
 */
static void
update_give_pc(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	LfQuestActionState *state;
	LfQuestGivePcMode mode;
	gint item;

	state = state_of(run, action);
	mode = (LfQuestGivePcMode)arg_int(action, 1);
	item = arg_ref(action, 0);

	if (mode == LF_QUEST_GIVE_PC_NOTIFY || mode == LF_QUEST_GIVE_PC_SILENTLY) {
		guint hour;

		hour = (guint)((world_now(self) % 86400) / 3600);
		if (!lf_quest_world_is_player_in_town(self->world) || hour < 7 || hour > 18) {
			state->flag = TRUE;
			state->a = 0;
			return;
		}
		if (state->flag) {
			state->a = lf_quest_machine_random_range(self, 40, 500);
			state->flag = FALSE;
			return;
		}
	}
	if (state->a > 0) {
		state->a--;
		return;
	}

	switch (mode) {
	case LF_QUEST_GIVE_PC_NOTHING:
		run->success = TRUE;
		lf_quest_machine_show_message(self, run, LF_QUEST_MSG_ID_QUEST_COMPLETE,
		                              LF_QUEST_MESSAGE_QUEST_COMPLETE, FALSE);
		break;
	case LF_QUEST_GIVE_PC_NOTIFY:
		if (item >= 0)
			lf_quest_world_give_item(self->world, run->quest, run->uid, (guint)item, -1, mode);
		popup(self, run, action->message);
		break;
	case LF_QUEST_GIVE_PC_SILENTLY:
		if (item >= 0)
			lf_quest_world_give_item(self->world, run->quest, run->uid, (guint)item, -1, mode);
		break;
	default:
		run->success = TRUE;
		lf_quest_machine_show_message(self, run, LF_QUEST_MSG_ID_QUEST_COMPLETE,
		                              LF_QUEST_MESSAGE_QUEST_COMPLETE, FALSE);
		if (item >= 0)
			lf_quest_world_give_item(self->world, run->quest, run->uid, (guint)item, -1, mode);
		break;
	}
	complete(run, action);
}

/*
 * GetItem: gold goes straight to the purse (with a HUD line), other
 * items to the inventory, or to a person when the classic record names
 * one.
 */
static void
update_get_item(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	const LfQuestResource *r;
	gint item;

	item = arg_ref(action, 0);
	r = lf_quest_get_resource(run->quest, (guint)item);
	if (arg_ref(action, 1) >= 0) {
		lf_quest_world_give_item(self->world, run->quest, run->uid, (guint)item,
		                         arg_ref(action, 1), LF_QUEST_GIVE_PC_SILENTLY);
	} else if (r->item_kind == LF_QUEST_ITEM_GOLD) {
		gint amount;
		g_autofree gchar *text = NULL;
		const gchar *lines[2];

		amount = MAX(run->resources[item].binding.gold, 0);
		lf_quest_world_set_player_gold(self->world,
		                               lf_quest_world_get_player_gold(self->world) + amount);
		text = g_strdup_printf("You receive %d gold pieces.", amount);
		lines[0] = text;
		lines[1] = NULL;
		lf_quest_world_show_message(self->world, run->quest, run->uid, LF_QUEST_MESSAGE_HUD, 0, lines);
	} else {
		lf_quest_world_give_item(self->world, run->quest, run->uid, (guint)item, -1,
		                         LF_QUEST_GIVE_PC_SILENTLY);
	}
	popup(self, run, action->message);
	complete(run, action);
}

/*
 * CreateFoe ("create foe", "send"): every interval, roll the chance and
 * ask the world to spawn the foe's enemies near the player; a spawn the
 * world cannot place yet is retried each tick.  The first successful
 * spawn shows the optional message once.  Count -1 is unlimited.
 *   a: last spawn time (0: first update), b: spawns done, c: pending
 */
static void
update_create_foe(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	LfQuestActionState *state;
	const LfQuestResource *r;
	guint64 current;
	gint64 interval;
	gint64 max_times;
	gint foe;

	state = state_of(run, action);
	foe = arg_ref(action, 0);
	r = lf_quest_get_resource(run->quest, (guint)foe);
	current = world_now(self);
	interval = MAX(arg_int(action, 1), 0) * 60;
	max_times = arg_int(action, 2);

	if (state->a == 0)
		state->a = (gint64)current - (interval > 0 ? lf_quest_machine_random_range(self, 0, (gint)interval - 1) : 0);
	if (max_times != -1 && state->b >= max_times)
		return;

	if ((gint64)current >= state->a + interval && state->c == 0) {
		state->a = (gint64)current;
		if (lf_quest_machine_random_range(self, 1, 100) > arg_int(action, 3))
			return;
		if (run->resources[foe].flags & LF_QUEST_RESOURCE_FLAG_HIDDEN)
			return;
		state->c = 1;
	}
	if (state->c != 0) {
		if (lf_quest_world_spawn_foe(self->world, run->quest, run->uid, (guint)foe,
		                             r->foe_count, arg_int(action, 4) == 1) > 0) {
			state->c = 0;
			state->b++;
			if (action->message != 0)
				lf_quest_machine_show_message(self, run, action->message,
				                              LF_QUEST_MESSAGE_POPUP, TRUE);
		}
	}
}

/*
 * PlaySound: every interval, up to count times (0: forever).
 *   a: last played time, b: times played
 */
static void
update_play_sound(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	LfQuestActionState *state;
	guint64 current;
	gint64 count;

	state = state_of(run, action);
	current = world_now(self);
	count = arg_int(action, 2);
	if (state->a + MAX(arg_int(action, 1), 0) * 60 <= (gint64)current) {
		state->b++;
		if (count <= 0 || state->b <= count) {
			lf_quest_world_play_media(self->world, LF_QUEST_MEDIA_SOUND,
			                          (gint)arg_int(action, 0), arg_text(action, 3));
			state->a = (gint64)current;
		}
	}
}

/*
 * PcAt: while its task runs, set the target task when the player is at
 * the place (or any place of the type), clear it otherwise.  Never
 * completes.
 */
static void
update_pc_at(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	gint place;
	gboolean here;

	place = arg_ref(action, 0);
	if (place >= 0)
		here = lf_quest_world_is_player_at(self->world, &run->resources[place].binding);
	else
		here = lf_quest_world_is_player_at_type(self->world, (gint)arg_int(action, 3),
		                                        (gint)arg_int(action, 4), (gint)arg_int(action, 5));
	if (here) {
		if (action->message != 0 && !state_of(run, action)->flag) {
			popup(self, run, action->message);
			state_of(run, action)->flag = TRUE;
		}
		start_task(self, run, arg_ref(action, 1));
	} else {
		clear_task(self, run, arg_ref(action, 1));
	}
}

/* RunQuest: start the child once, then wait for it to end */
static void
update_run_quest(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	LfQuestActionState *state;
	LfQuestRun *child;

	state = state_of(run, action);
	if (!state->flag) {
		state->a = (gint64)lf_quest_machine_schedule_by_name(self, arg_text(action, 0));
		state->flag = TRUE;
	}
	child = state->a != 0 ? lf_quest_machine_find_run(self, (guint64)state->a) : NULL;
	if (child == NULL) {
		start_task(self, run, arg_ref(action, 2));
		complete(run, action);
		return;
	}
	if (child->complete) {
		start_task(self, run, child->success ? arg_ref(action, 1) : arg_ref(action, 2));
		complete(run, action);
	}
}

/* sets or clears a resource flag and tells the world */
static void
set_flag(
	LfQuestMachine *self,
	LfQuestRun     *run,
	gint            resource,
	guint           flag,
	gboolean        on
){
	if (resource < 0)
		return;
	if (on)
		run->resources[resource].flags |= flag;
	else
		run->resources[resource].flags &= ~flag;
	lf_quest_machine_resource_flags_changed(self, run, (guint)resource);
}

/* Prompt / PromptMulti: register the question; the answer starts a task */
static void
update_prompt(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	gint buttons[4];
	gint tasks[4];
	guint n;
	guint i;

	n = 0;
	if (action->op == LF_QUEST_OP_PROMPT) {
		buttons[0] = 0;
		tasks[0] = arg_ref(action, 0);
		buttons[1] = 1;
		tasks[1] = arg_ref(action, 1);
		n = 2;
	} else {
		for (i = 0; i < 4; i++) {
			if (arg_ref(action, i * 2 + 1) < 0)
				continue;
			buttons[n] = (gint)arg_int(action, i * 2);
			tasks[n] = arg_ref(action, i * 2 + 1);
			n++;
		}
	}
	lf_quest_machine_add_prompt(self, run, action->message, buttons, tasks, n);
	complete(run, action);
}

/* the place an item / foe / person goes to */
static void
update_place(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	gint resource;
	gint place;

	resource = arg_ref(action, 0);
	place = arg_ref(action, 1);
	if (action->op == LF_QUEST_OP_PLACE_NPC) {
		const LfQuestResource *r;

		r = lf_quest_get_resource(run->quest, (guint)resource);
		/* destroyed or at-home individuals stay where they are */
		if ((run->resources[resource].flags & LF_QUEST_RESOURCE_FLAG_DESTROYED) != 0 ||
		    (r->person_individual != NULL && r->person_at_home)) {
			complete(run, action);
			return;
		}
	}
	lf_quest_world_place_resource(self->world, run->quest, run->uid, (guint)resource,
	                              &run->resources[place].binding, (gint)arg_int(action, 2));
	if (action->op == LF_QUEST_OP_PLACE_NPC)
		set_flag(self, run, resource, LF_QUEST_RESOURCE_FLAG_HIDDEN, FALSE);
	complete(run, action);
}

void
lf_quest_op_update(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	guint                task,
	const LfQuestAction *action
){
	gint ref;
	guint i;

	(void)task;
	switch (action->op) {
	case LF_QUEST_OP_END_QUEST:
		if (action->message != 0)
			popup(self, run, action->message);
		run->quest_break = TRUE;
		lf_quest_machine_end_run(self, run);
		complete(run, action);
		return;
	case LF_QUEST_OP_PROMPT:
	case LF_QUEST_OP_PROMPT_MULTI:
		update_prompt(self, run, action);
		return;
	case LF_QUEST_OP_SAY:
		popup(self, run, action->message);
		complete(run, action);
		return;
	case LF_QUEST_OP_PLAY_SOUND:
		update_play_sound(self, run, action);
		return;
	case LF_QUEST_OP_PLAY_SOUND_ONCE:
		lf_quest_world_play_media(self->world, LF_QUEST_MEDIA_SOUND, (gint)arg_int(action, 0), NULL);
		complete(run, action);
		return;
	case LF_QUEST_OP_START_TASK:
		start_task(self, run, arg_ref(action, 0));
		complete(run, action);
		return;
	case LF_QUEST_OP_CLEAR_TASK:
		complete(run, action);
		for (i = 0; i < action->n_args; i++)
			clear_task(self, run, arg_ref(action, i));
		return;
	case LF_QUEST_OP_UNSET_TASK:
		complete(run, action);
		for (i = 0; i < action->n_args; i++)
			lf_quest_machine_task_drop(self, run, (guint)arg_ref(action, i));
		return;
	case LF_QUEST_OP_PICK_ONE_OF:
		start_task(self, run, arg_ref(action,
		                              (guint)lf_quest_machine_random_range(self, 0, (gint)action->n_args - 1)));
		complete(run, action);
		return;
	case LF_QUEST_OP_LOG_MESSAGE:
		lf_quest_machine_add_log_step(self, run, (guint)MAX(arg_int(action, 0), 0), action->message);
		complete(run, action);
		return;
	case LF_QUEST_OP_REMOVE_LOG_MESSAGE:
		lf_quest_machine_remove_log_step(self, run, (guint)MAX(arg_int(action, 0), 0));
		complete(run, action);
		return;
	case LF_QUEST_OP_JOURNAL_NOTE:
		lf_quest_machine_show_message(self, run, action->message, LF_QUEST_MESSAGE_NOTE, FALSE);
		complete(run, action);
		return;
	case LF_QUEST_OP_PLAY_VIDEO:
		lf_quest_world_play_media(self->world, LF_QUEST_MEDIA_VIDEO, (gint)arg_int(action, 0), NULL);
		complete(run, action);
		return;
	case LF_QUEST_OP_PC_AT:
		update_pc_at(self, run, action);
		return;
	case LF_QUEST_OP_CREATE_NPC_AT:
	case LF_QUEST_OP_PLACE_UNKNOWN:
		/* no effect in Daggerfall Unity / undetermined classic opcode */
		complete(run, action);
		return;
	case LF_QUEST_OP_CREATE_NPC:
		ref = arg_ref(action, 0);
		lf_quest_world_place_resource(self->world, run->quest, run->uid, (guint)ref,
		                              &run->resources[ref].binding, -1);
		complete(run, action);
		return;
	case LF_QUEST_OP_PLACE_NPC:
	case LF_QUEST_OP_PLACE_ITEM:
	case LF_QUEST_OP_PLACE_FOE:
		update_place(self, run, action);
		return;
	case LF_QUEST_OP_GIVE_PC:
		update_give_pc(self, run, action);
		return;
	case LF_QUEST_OP_GIVE_ITEM:
		lf_quest_world_give_item(self->world, run->quest, run->uid, (guint)arg_ref(action, 0),
		                         arg_ref(action, 1), LF_QUEST_GIVE_PC_SILENTLY);
		complete(run, action);
		return;
	case LF_QUEST_OP_GET_ITEM:
		update_get_item(self, run, action);
		return;
	case LF_QUEST_OP_TAKE_ITEM:
		lf_quest_world_take_item(self->world, run->quest, run->uid, (guint)arg_ref(action, 0));
		popup(self, run, action->message);
		complete(run, action);
		return;
	case LF_QUEST_OP_START_TIMER:
		lf_quest_machine_clock_start(self, run, (guint)arg_ref(action, 0));
		complete(run, action);
		return;
	case LF_QUEST_OP_STOP_TIMER:
		lf_quest_machine_clock_stop(self, run, (guint)arg_ref(action, 0));
		complete(run, action);
		return;
	case LF_QUEST_OP_CREATE_FOE:
		update_create_foe(self, run, action);
		return;
	case LF_QUEST_OP_HIDE_NPC:
		set_flag(self, run, arg_ref(action, 0), LF_QUEST_RESOURCE_FLAG_HIDDEN, TRUE);
		complete(run, action);
		return;
	case LF_QUEST_OP_RESTORE_NPC:
		set_flag(self, run, arg_ref(action, 0), LF_QUEST_RESOURCE_FLAG_HIDDEN, FALSE);
		complete(run, action);
		return;
	case LF_QUEST_OP_DESTROY_NPC:
		set_flag(self, run, arg_ref(action, 0),
		         LF_QUEST_RESOURCE_FLAG_DESTROYED | LF_QUEST_RESOURCE_FLAG_HIDDEN, TRUE);
		complete(run, action);
		return;
	case LF_QUEST_OP_MUTE_NPC:
		set_flag(self, run, arg_ref(action, 0), LF_QUEST_RESOURCE_FLAG_MUTED, TRUE);
		complete(run, action);
		return;
	case LF_QUEST_OP_ADD_AS_QUESTOR:
		set_flag(self, run, arg_ref(action, 0), LF_QUEST_RESOURCE_FLAG_QUESTOR, TRUE);
		lf_quest_world_talk(self->world, run->quest, run->uid, LF_QUEST_TALK_ADD_QUESTOR,
		                    -1, arg_ref(action, 0), -1, 0);
		complete(run, action);
		return;
	case LF_QUEST_OP_DROP_AS_QUESTOR:
		set_flag(self, run, arg_ref(action, 0), LF_QUEST_RESOURCE_FLAG_QUESTOR, FALSE);
		lf_quest_world_talk(self->world, run->quest, run->uid, LF_QUEST_TALK_DROP_QUESTOR,
		                    -1, arg_ref(action, 0), -1, 0);
		complete(run, action);
		return;
	case LF_QUEST_OP_ADD_FACE:
		if (action->message != 0)
			popup(self, run, action->message);
		lf_quest_world_escort_face(self->world, run->quest, run->uid, (guint)arg_ref(action, 0), TRUE);
		complete(run, action);
		return;
	case LF_QUEST_OP_DROP_FACE:
		lf_quest_world_escort_face(self->world, run->quest, run->uid, (guint)arg_ref(action, 0), FALSE);
		complete(run, action);
		return;
	case LF_QUEST_OP_START_QUEST: {
		g_autofree gchar *name = NULL;

		/* "start quest N N" names the S-quest numbered N */
		if (arg_text(action, 2) != NULL)
			name = g_strdup(arg_text(action, 2));
		else if (arg_int(action, 0) > 0)
			name = g_strdup_printf("S%07" G_GINT64_FORMAT, arg_int(action, 0));
		if (name != NULL)
			lf_quest_machine_schedule_by_name(self, name);
		complete(run, action);
		return;
	}
	case LF_QUEST_OP_RUN_QUEST:
		update_run_quest(self, run, action);
		return;
	case LF_QUEST_OP_CHANGE_REPUTE_WITH: {
		gint faction;

		faction = lf_quest_machine_person_faction(run, (guint)arg_ref(action, 0));
		if (faction >= 0)
			lf_quest_world_change_reputation(self->world, faction, (gint)arg_int(action, 1));
		complete(run, action);
		return;
	}
	case LF_QUEST_OP_REPUTE_EXCEEDS_DO: {
		gint faction;

		faction = lf_quest_machine_person_faction(run, (guint)arg_ref(action, 0));
		if (faction < 0 ||
		    lf_quest_world_get_reputation(self->world, faction) < arg_int(action, 1))
			return;
		start_task(self, run, arg_ref(action, 2));
		complete(run, action);
		return;
	}
	case LF_QUEST_OP_REVEAL_LOCATION:
		lf_quest_world_reveal(self->world, &run->resources[arg_ref(action, 0)].binding,
		                      arg_int(action, 1) == 1);
		complete(run, action);
		return;
	case LF_QUEST_OP_RESTRAIN_FOE:
		set_flag(self, run, arg_ref(action, 0), LF_QUEST_RESOURCE_FLAG_RESTRAINED, TRUE);
		lf_quest_world_foe_command(self->world, run->quest, run->uid, (guint)arg_ref(action, 0),
		                           LF_QUEST_FOE_RESTRAIN, 0, NULL);
		complete(run, action);
		return;
	case LF_QUEST_OP_UNRESTRAIN_FOE:
		set_flag(self, run, arg_ref(action, 0), LF_QUEST_RESOURCE_FLAG_RESTRAINED, FALSE);
		lf_quest_world_foe_command(self->world, run->quest, run->uid, (guint)arg_ref(action, 0),
		                           LF_QUEST_FOE_UNRESTRAIN, 0, NULL);
		complete(run, action);
		return;
	case LF_QUEST_OP_MAKE_PERMANENT:
		set_flag(self, run, arg_ref(action, 0), LF_QUEST_RESOURCE_FLAG_PERMANENT, TRUE);
		complete(run, action);
		return;
	case LF_QUEST_OP_HAVE_ITEM:
		if (lf_quest_world_player_has_item(self->world, run->quest, run->uid, (guint)arg_ref(action, 0)))
			start_task(self, run, arg_ref(action, 1));
		return;
	case LF_QUEST_OP_ITEM_USED_DO: {
		LfQuestResourceState *item;

		item = &run->resources[arg_ref(action, 0)];
		item->watching = TRUE;
		if (!item->used)
			return;
		if (action->message != 0)
			popup(self, run, action->message);
		start_task(self, run, arg_ref(action, 1));
		item->watching = FALSE;
		item->used = FALSE;
		complete(run, action);
		return;
	}
	case LF_QUEST_OP_TELEPORT_PC:
		lf_quest_world_teleport(self->world, &run->resources[arg_ref(action, 0)].binding,
		                        (gint)arg_int(action, 1));
		complete(run, action);
		return;
	case LF_QUEST_OP_DIALOG_LINK:
	case LF_QUEST_OP_ADD_DIALOG:
		lf_quest_world_talk(self->world, run->quest, run->uid,
		                    action->op == LF_QUEST_OP_ADD_DIALOG ? LF_QUEST_TALK_ADD_DIALOG
		                                                         : LF_QUEST_TALK_DIALOG_LINK,
		                    arg_ref(action, 0), arg_ref(action, 1), arg_ref(action, 2), 0);
		complete(run, action);
		return;
	case LF_QUEST_OP_RUMOR_MILL:
		lf_quest_machine_show_message(self, run, action->message, LF_QUEST_MESSAGE_RUMOR, FALSE);
		lf_quest_world_talk(self->world, run->quest, run->uid, LF_QUEST_TALK_RUMOR,
		                    -1, -1, -1, action->message);
		complete(run, action);
		return;
	case LF_QUEST_OP_MAKE_PC_DISEASED:
		lf_quest_world_player_effect(self->world, LF_QUEST_EFFECT_DISEASE,
		                             (gint)arg_int(action, 0), arg_text(action, 1));
		complete(run, action);
		return;
	case LF_QUEST_OP_CURE_PC_DISEASE:
		switch (arg_int(action, 0)) {
		case 1:
			lf_quest_world_player_effect(self->world, LF_QUEST_EFFECT_CURE_VAMPIRISM, -1, NULL);
			break;
		case 2:
			lf_quest_world_player_effect(self->world, LF_QUEST_EFFECT_CURE_LYCANTHROPY, -1, NULL);
			break;
		default:
			lf_quest_world_player_effect(self->world, LF_QUEST_EFFECT_CURE_DISEASE,
			                             (gint)arg_int(action, 1), arg_text(action, 2));
			break;
		}
		complete(run, action);
		return;
	case LF_QUEST_OP_CAST_SPELL_DO:
		/* an unknown spell can never match (Daggerfall Unity completes it) */
		if (arg_int(action, 0) < 0) {
			complete(run, action);
			return;
		}
		if (self->spell_cast >= 0 && self->spell_cast == arg_int(action, 0)) {
			start_task(self, run, arg_ref(action, 1));
			complete(run, action);
		}
		return;
	case LF_QUEST_OP_CAST_EFFECT_DO:
		if (self->effect_cast != NULL && g_strcmp0(self->effect_cast, arg_text(action, 0)) == 0) {
			start_task(self, run, arg_ref(action, 1));
			complete(run, action);
		}
		return;
	case LF_QUEST_OP_CAST_SPELL_ON_FOE:
		lf_quest_world_foe_command(self->world, run->quest, run->uid, (guint)arg_ref(action, 0),
		                           LF_QUEST_FOE_CAST_SPELL, (gint)arg_int(action, 1),
		                           arg_int(action, 3) == 1 ? arg_text(action, 2) : NULL);
		complete(run, action);
		return;
	case LF_QUEST_OP_REMOVE_FOE:
		lf_quest_world_foe_command(self->world, run->quest, run->uid, (guint)arg_ref(action, 0),
		                           LF_QUEST_FOE_REMOVE, 0, NULL);
		complete(run, action);
		return;
	case LF_QUEST_OP_KILL_FOE:
		lf_quest_world_foe_command(self->world, run->quest, run->uid, (guint)arg_ref(action, 0),
		                           LF_QUEST_FOE_KILL, 0, NULL);
		complete(run, action);
		return;
	case LF_QUEST_OP_LEGAL_REPUTE:
		lf_quest_world_change_legal_reputation(self->world, (gint)arg_int(action, 0));
		complete(run, action);
		return;
	case LF_QUEST_OP_WORLD_UPDATE:
		lf_quest_world_player_effect(self->world, LF_QUEST_EFFECT_WORLD_UPDATE, 0, arg_text(action, 0));
		complete(run, action);
		return;
	case LF_QUEST_OP_ENEMIES:
		lf_quest_world_player_effect(self->world,
		                             arg_int(action, 0) == 1 ? LF_QUEST_EFFECT_ENEMIES_CLEAR
		                                                     : LF_QUEST_EFFECT_ENEMIES_HOSTILE,
		                             0, NULL);
		complete(run, action);
		return;
	case LF_QUEST_OP_PAY_MONEY: {
		gint have;
		gint64 amount;

		/* gold and "money" (gold plus letters of credit) both pay from the purse */
		amount = arg_int(action, 0);
		if (amount > 0) {
			have = lf_quest_world_get_player_gold(self->world);
			if (have >= amount) {
				lf_quest_world_set_player_gold(self->world, have - (gint)amount);
				start_task(self, run, arg_ref(action, 2));
			} else {
				start_task(self, run, arg_ref(action, 3));
			}
		}
		complete(run, action);
		return;
	}
	case LF_QUEST_OP_CHANGE_FOE_INFIGHTING:
		lf_quest_world_foe_command(self->world, run->quest, run->uid, (guint)arg_ref(action, 0),
		                           LF_QUEST_FOE_INFIGHTING, (gint)arg_int(action, 1), NULL);
		complete(run, action);
		return;
	case LF_QUEST_OP_CHANGE_FOE_TEAM:
		lf_quest_world_foe_command(self->world, run->quest, run->uid, (guint)arg_ref(action, 0),
		                           LF_QUEST_FOE_TEAM, (gint)arg_int(action, 1), arg_text(action, 2));
		complete(run, action);
		return;
	case LF_QUEST_OP_PLAY_SONG:
		lf_quest_world_play_media(self->world, LF_QUEST_MEDIA_SONG, -1, arg_text(action, 0));
		complete(run, action);
		return;
	case LF_QUEST_OP_SET_PLAYER_CRIME:
		lf_quest_world_player_effect(self->world, LF_QUEST_EFFECT_CRIME, 0, arg_text(action, 0));
		complete(run, action);
		return;
	case LF_QUEST_OP_SPAWN_CITY_GUARDS:
		lf_quest_world_player_effect(self->world, LF_QUEST_EFFECT_CITY_GUARDS,
		                             (gint)arg_int(action, 0), NULL);
		complete(run, action);
		return;
	case LF_QUEST_OP_TRAIN_PC:
		lf_quest_world_player_effect(self->world, LF_QUEST_EFFECT_TRAIN_SKILL,
		                             (gint)arg_int(action, 0), arg_text(action, 1));
		complete(run, action);
		return;
	default:
		/* conditions never reach Update */
		return;
	}
}

/* CreateFoe.InitialiseOnSet: a newly set task restarts the spawn cycle */
void
lf_quest_op_initialise_on_set(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	(void)self;
	if (action->op == LF_QUEST_OP_CREATE_FOE) {
		state_of(run, action)->a = 0;
		state_of(run, action)->b = 0;
	}
}

/*
 * ActionTemplate.RearmAction with its overrides: a completed action
 * runs again unless its class forbids it; MuteNpc unmutes; PlaySound
 * restarts its count from now.
 */
void
lf_quest_op_rearm(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	LfQuestActionState *state;
	const LfQuestOpInfo *info;

	state = state_of(run, action);
	info = lf_quest_op_get_info(action->op);
	if (state->complete && info->allow_rearm)
		state->complete = FALSE;
	switch (action->op) {
	case LF_QUEST_OP_MUTE_NPC:
		if (arg_ref(action, 0) >= 0 &&
		    (run->resources[arg_ref(action, 0)].flags & LF_QUEST_RESOURCE_FLAG_MUTED) != 0)
			set_flag(self, run, arg_ref(action, 0), LF_QUEST_RESOURCE_FLAG_MUTED, FALSE);
		break;
	case LF_QUEST_OP_PLAY_SOUND:
		state->b = 0;
		state->a = (gint64)world_now(self);
		break;
	default:
		break;
	}
}

/* PlaySound.CreateNew: the first sound waits one interval from the start */
void
lf_quest_op_prepare(
	LfQuestMachine      *self,
	LfQuestRun          *run,
	const LfQuestAction *action
){
	if (action->op == LF_QUEST_OP_PLAY_SOUND)
		state_of(run, action)->a = (gint64)run->start_time;
	(void)self;
}

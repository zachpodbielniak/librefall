/*
 * lf-quest.h - the quest IR: resources, tasks, actions and messages
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QUEST_H
#define LF_QUEST_H

#include <glib-object.h>
#include "quest/lf-quest-types.h"

G_BEGIN_DECLS

#define LF_TYPE_QUEST_ARG (lf_quest_arg_get_type())

/**
 * LfQuestArg:
 * @kind: what the argument holds (%LF_QUEST_ARG_NONE: an absent
 *   optional argument)
 * @flags: #LfQuestArgFlags (when-task terms)
 * @index: the task or resource index for task and resource arguments,
 *   -1 otherwise
 * @value: the integer of an %LF_QUEST_ARG_INT argument
 * @text: (nullable): the string of an %LF_QUEST_ARG_STRING argument
 *
 * One argument of an IR action.  A boxed type.
 */
typedef struct {
	LfQuestArgKind  kind;
	guint           flags;
	gint            index;
	gint64          value;
	gchar          *text;
} LfQuestArg;

GType
lf_quest_arg_get_type(void) G_GNUC_CONST;

/**
 * lf_quest_arg_copy:
 * @arg: an #LfQuestArg
 *
 * Returns: (transfer full): a deep copy
 */
LfQuestArg *
lf_quest_arg_copy(const LfQuestArg *arg);

/**
 * lf_quest_arg_free:
 * @arg: (nullable): an #LfQuestArg
 */
void
lf_quest_arg_free(LfQuestArg *arg);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQuestArg, lf_quest_arg_free)

/**
 * lf_quest_arg_none:
 * @arg: (out caller-allocates): the argument to fill
 *
 * Fills @arg as an absent argument.
 */
void
lf_quest_arg_none(LfQuestArg *arg);

/**
 * lf_quest_arg_task:
 * @arg: (out caller-allocates): the argument to fill
 * @task: a task index
 * @flags: #LfQuestArgFlags
 *
 * Fills @arg as a task reference.
 */
void
lf_quest_arg_task(
	LfQuestArg *arg,
	guint       task,
	guint       flags
);

/**
 * lf_quest_arg_resource:
 * @arg: (out caller-allocates): the argument to fill
 * @kind: %LF_QUEST_ARG_PLACE .. %LF_QUEST_ARG_CLOCK
 * @resource: a resource index
 *
 * Fills @arg as a resource reference.
 */
void
lf_quest_arg_resource(
	LfQuestArg     *arg,
	LfQuestArgKind  kind,
	guint           resource
);

/**
 * lf_quest_arg_int:
 * @arg: (out caller-allocates): the argument to fill
 * @value: the integer
 *
 * Fills @arg as an integer.
 */
void
lf_quest_arg_int(
	LfQuestArg *arg,
	gint64      value
);

/**
 * lf_quest_arg_string:
 * @arg: (out caller-allocates): the argument to fill
 * @text: (nullable): the string, borrowed (lf_quest_add_action() copies
 *   it); %NULL fills an absent argument
 *
 * Fills @arg as a string.
 */
void
lf_quest_arg_string(
	LfQuestArg  *arg,
	const gchar *text
);

/**
 * lf_quest_arg_kind_for_resource:
 * @kind: a resource kind
 *
 * Returns: the argument kind that references a resource of @kind
 */
LfQuestArgKind
lf_quest_arg_kind_for_resource(LfQuestResourceKind kind);

#define LF_TYPE_QUEST_ACTION (lf_quest_action_get_type())

/**
 * LfQuestAction:
 * @index: the action's index in the quest
 * @op: the opcode
 * @task: the task the action belongs to (conditions set it, actions
 *   run while it is set)
 * @message: the QRC message id the action shows ("say N", "saying N",
 *   "notify N", the log message, the prompt question), 0 for none
 * @n_args: number of arguments
 * @args: (array length=n_args): the arguments, in the order
 *   lf_quest_op_get_info() lists the parameters
 * @qbn_opcode: the classic opcode the action came from, -1 for other
 *   front ends
 * @qbn_record: the classic action record, -1 for other front ends
 * @source: (nullable): the Daggerfall Unity source line, %NULL for
 *   other front ends
 *
 * One IR action or condition.  A boxed type.
 */
typedef struct {
	guint        index;
	LfQuestOp    op;
	guint        task;
	guint        message;
	guint        n_args;
	LfQuestArg  *args;
	gint         qbn_opcode;
	gint         qbn_record;
	gchar       *source;
} LfQuestAction;

GType
lf_quest_action_get_type(void) G_GNUC_CONST;

/**
 * lf_quest_action_copy:
 * @action: an #LfQuestAction
 *
 * Returns: (transfer full): a deep copy
 */
LfQuestAction *
lf_quest_action_copy(const LfQuestAction *action);

/**
 * lf_quest_action_free:
 * @action: (nullable): an #LfQuestAction
 */
void
lf_quest_action_free(LfQuestAction *action);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQuestAction, lf_quest_action_free)

#define LF_TYPE_QUEST_RESOURCE (lf_quest_resource_get_type())

/**
 * LfQuestResource:
 * @index: the resource's index in the quest
 * @kind: what the resource is
 * @name: the bare symbol name ("gold", not "_gold_")
 * @hash: the classic hash of @name
 * @info_message: "tell me about" message id ("anyInfo"), 0 for none
 * @used_message: message shown when an item is used ("used"), 0 for none
 * @rumors_message: rumour message id ("rumors"), 0 for none
 * @place_scope: places: where the site is picked
 * @place_p1: places: 0 building, 1 dungeon, 2 exterior; fixed places:
 *   the location key (Quests-Places column p1)
 * @place_p2: places: building or dungeon type, -1 random; fixed: site
 * @place_p3: places: door selector / detail, -1 any
 * @place_site: (nullable): places: the Quests-Places site name ("tavern")
 *   when the front end knows it
 * @person_group: persons: occupation (>= 0), or
 *   %LF_QUEST_PERSON_GROUP_FACTION, %LF_QUEST_PERSON_GROUP_FACTION_TYPE,
 *   -3 .. -7 for a social group (the classic -8, an individual at home,
 *   is read as %LF_QUEST_PERSON_GROUP_FACTION with @person_at_home)
 * @person_faction: persons: faction id, faction type or subgroup per
 *   @person_group
 * @person_gender: persons: requested gender
 * @person_face: persons: face picture, -1 chosen by the game
 * @person_locality: persons: where they live
 * @person_at_home: persons: an individual NPC stays at home
 * @person_individual: (nullable): persons: the individual NPC name
 *   ("named Lady_Brisienna")
 * @item_kind: items: what the item is
 * @item_group: items: item group, -1 random (Quests-Items p1)
 * @item_subgroup: items: index in the group, -1 random (p2)
 * @item_template: items: an item template index for modded items, -1
 * @item_key: items: book or potion id ("key N"), -1
 * @item_artifact: items: an artifact
 * @item_name: (nullable): items: the Quests-Items name ("letter") when
 *   the front end knows it
 * @gold_min: gold: minimum amount, -1 for the level-based default
 * @gold_max: gold: maximum amount, -1 for the level-based default
 * @foe_type: foes: monster or human class (MONSTER.BSA / Quests-Foes
 *   numbering)
 * @foe_count: foes: how many spawn
 * @clock_flags: clocks: timer flags (low byte "flag"; high byte what
 *   Template prints as "range min")
 * @clock_type: clocks: timer type (what Template prints as "range max")
 * @clock_n_values: clocks: how many durations were given (0-2)
 * @clock_min_seconds: clocks: first duration
 * @clock_max_seconds: clocks: second duration
 * @qbn_record: the classic record the resource came from, -1 otherwise
 *
 * One quest resource.  Fields that do not apply to @kind keep their
 * defaults (-1 or 0, see lf_quest_resource_init()).  A boxed type.
 */
typedef struct {
	guint                index;
	LfQuestResourceKind  kind;
	gchar               *name;
	guint32              hash;
	guint                info_message;
	guint                used_message;
	guint                rumors_message;

	LfQuestPlaceScope    place_scope;
	gint                 place_p1;
	gint                 place_p2;
	gint                 place_p3;
	gchar               *place_site;

	gint                 person_group;
	gint                 person_faction;
	LfQuestGender        person_gender;
	gint                 person_face;
	LfQuestLocality      person_locality;
	gboolean             person_at_home;
	gchar               *person_individual;

	LfQuestItemKind      item_kind;
	gint                 item_group;
	gint                 item_subgroup;
	gint                 item_template;
	gint                 item_key;
	gboolean             item_artifact;
	gchar               *item_name;
	gint                 gold_min;
	gint                 gold_max;

	gint                 foe_type;
	gint                 foe_count;

	guint                clock_flags;
	guint                clock_type;
	guint                clock_n_values;
	gint                 clock_min_seconds;
	gint                 clock_max_seconds;

	gint                 qbn_record;
} LfQuestResource;

GType
lf_quest_resource_get_type(void) G_GNUC_CONST;

/**
 * lf_quest_resource_init:
 * @resource: (out caller-allocates): the resource to fill
 * @kind: the resource kind
 * @name: (nullable): the symbol, decorated or not, borrowed
 *   (lf_quest_add_resource() copies it)
 *
 * Fills @resource with defaults: messages 0, every integer attribute
 * -1, counts 1, enums their first value.  @name is stored as given;
 * lf_quest_add_resource() strips and hashes it.
 */
void
lf_quest_resource_init(
	LfQuestResource     *resource,
	LfQuestResourceKind  kind,
	const gchar         *name
);

/**
 * lf_quest_resource_copy:
 * @resource: an #LfQuestResource
 *
 * Returns: (transfer full): a deep copy
 */
LfQuestResource *
lf_quest_resource_copy(const LfQuestResource *resource);

/**
 * lf_quest_resource_free:
 * @resource: (nullable): an #LfQuestResource
 */
void
lf_quest_resource_free(LfQuestResource *resource);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQuestResource, lf_quest_resource_free)

#define LF_TYPE_QUEST_TASK (lf_quest_task_get_type())

/**
 * LfQuestTask:
 * @index: the task's index in the quest
 * @name: the bare symbol name ("S.00", "questdone")
 * @hash: the classic hash of @name
 * @kind: what the task is
 * @target: persist-until tasks: the task that stops it; -1 otherwise
 * @global_var: global-var tasks: the global variable (0-63); -1 otherwise
 * @qbn_state: the classic state record the task came from, -1 otherwise
 *
 * One quest task (a classic "state").  Its actions are listed by
 * lf_quest_get_task_action().  A boxed type.
 */
typedef struct {
	guint            index;
	gchar           *name;
	guint32          hash;
	LfQuestTaskKind  kind;
	gint             target;
	gint             global_var;
	gint             qbn_state;
} LfQuestTask;

GType
lf_quest_task_get_type(void) G_GNUC_CONST;

/**
 * lf_quest_task_copy:
 * @task: an #LfQuestTask
 *
 * Returns: (transfer full): a deep copy
 */
LfQuestTask *
lf_quest_task_copy(const LfQuestTask *task);

/**
 * lf_quest_task_free:
 * @task: (nullable): an #LfQuestTask
 */
void
lf_quest_task_free(LfQuestTask *task);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQuestTask, lf_quest_task_free)

#define LF_TYPE_QUEST_MESSAGE (lf_quest_message_get_type())

/**
 * LfQuestMessage:
 * @id: the message id (1000 and up; 1000-1010 have fixed roles)
 * @lines: (array zero-terminated=1): the text in Daggerfall Unity's
 *   markup: one string per line, "<ce>" starts a centred line, a
 *   "<--->" line separates alternative variants; quest macros
 *   ("_symbol_", "=symbol_", "%pcn") are not expanded
 *
 * One quest message.  A boxed type.
 */
typedef struct {
	guint    id;
	gchar  **lines;
} LfQuestMessage;

GType
lf_quest_message_get_type(void) G_GNUC_CONST;

/**
 * lf_quest_message_copy:
 * @message: an #LfQuestMessage
 *
 * Returns: (transfer full): a deep copy
 */
LfQuestMessage *
lf_quest_message_copy(const LfQuestMessage *message);

/**
 * lf_quest_message_free:
 * @message: (nullable): an #LfQuestMessage
 */
void
lf_quest_message_free(LfQuestMessage *message);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQuestMessage, lf_quest_message_free)

/**
 * lf_quest_message_get_variant_count:
 * @message: an #LfQuestMessage
 *
 * Returns: how many alternative texts the message has (1 + the number
 *   of "<--->" lines)
 */
guint
lf_quest_message_get_variant_count(const LfQuestMessage *message);

/**
 * lf_quest_message_get_variant:
 * @message: an #LfQuestMessage
 * @variant: a variant index
 *
 * Returns: (transfer full) (array zero-terminated=1) (nullable): the
 *   lines of one variant, still with their "<ce>" markers, or %NULL
 *   when @variant is out of range
 */
gchar **
lf_quest_message_get_variant(
	const LfQuestMessage *message,
	guint                 variant
);

/**
 * LF_QUEST_MSG_ID_QUESTOR_OFFER:
 *
 * The fixed message the questor offers the quest with.
 */
#define LF_QUEST_MSG_ID_QUESTOR_OFFER (1000)

/**
 * LF_QUEST_MSG_ID_REFUSE_QUEST:
 *
 * The fixed message shown when the player refuses the quest.
 */
#define LF_QUEST_MSG_ID_REFUSE_QUEST (1001)

/**
 * LF_QUEST_MSG_ID_ACCEPT_QUEST:
 *
 * The fixed message shown when the player accepts the quest.
 */
#define LF_QUEST_MSG_ID_ACCEPT_QUEST (1002)

/**
 * LF_QUEST_MSG_ID_QUEST_FAIL:
 *
 * The fixed message of a failed quest.
 */
#define LF_QUEST_MSG_ID_QUEST_FAIL (1003)

/**
 * LF_QUEST_MSG_ID_QUEST_COMPLETE:
 *
 * The fixed "quest complete" message give-pc shows.
 */
#define LF_QUEST_MSG_ID_QUEST_COMPLETE (1004)

/**
 * LF_QUEST_MSG_ID_RUMORS_DURING:
 *
 * Rumours while the quest runs.
 */
#define LF_QUEST_MSG_ID_RUMORS_DURING (1005)

/**
 * LF_QUEST_MSG_ID_RUMORS_POST_FAILURE:
 *
 * Rumours after the quest failed.
 */
#define LF_QUEST_MSG_ID_RUMORS_POST_FAILURE (1006)

/**
 * LF_QUEST_MSG_ID_RUMORS_POST_SUCCESS:
 *
 * Rumours after the quest succeeded.
 */
#define LF_QUEST_MSG_ID_RUMORS_POST_SUCCESS (1007)

/**
 * LF_QUEST_MSG_ID_QUESTOR_POST_SUCCESS:
 *
 * What the questor says after the quest succeeded.
 */
#define LF_QUEST_MSG_ID_QUESTOR_POST_SUCCESS (1008)

/**
 * LF_QUEST_MSG_ID_QUESTOR_POST_FAILURE:
 *
 * What the questor says after the quest failed.
 */
#define LF_QUEST_MSG_ID_QUESTOR_POST_FAILURE (1009)

/**
 * LF_QUEST_MSG_ID_QUEST_LOG_ENTRY:
 *
 * The journal entry (Daggerfall Unity's "QuestLogEntry").
 */
#define LF_QUEST_MSG_ID_QUEST_LOG_ENTRY (1010)

#define LF_TYPE_QUEST (lf_quest_get_type())

G_DECLARE_FINAL_TYPE(LfQuest, lf_quest, LF, QUEST, GObject)

/**
 * LfQuest:
 *
 * One quest in the IR both front ends produce and #LfQuestMachine
 * runs: messages by id, resources (places, persons, items, foes,
 * clocks) in one list, tasks, and actions grouped by task.  Resources
 * and tasks have separate name spaces (a clock and the task it sets
 * share a name).  Names are bare symbols; lookups also accept the
 * decorated form.
 *
 * A quest is built once (by a front end or in code) and then treated
 * as immutable: the machine keeps all run-time state outside it, so
 * one #LfQuest can back several runs.  lf_quest_add_action() checks
 * every argument against the opcode's schema, so a built quest is
 * always consistent.  See docs/quests/ir.org.
 */

/**
 * lf_quest_new:
 * @name: the quest name ("_BRISIEN", "A0C00Y00")
 * @source: which front end builds it
 *
 * Returns: (transfer full): an empty quest
 */
LfQuest *
lf_quest_new(
	const gchar       *name,
	LfQuestSourceKind  source
);

/**
 * lf_quest_get_name:
 * @self: an #LfQuest
 *
 * Returns: (transfer none): the quest name
 */
const gchar *
lf_quest_get_name(LfQuest *self);

/**
 * lf_quest_get_source:
 * @self: an #LfQuest
 *
 * Returns: the front end that built the quest
 */
LfQuestSourceKind
lf_quest_get_source(LfQuest *self);

/**
 * lf_quest_get_display_name:
 * @self: an #LfQuest
 *
 * Returns: (transfer none) (nullable): the display name
 *   ("displayname:" in Daggerfall Unity text), or %NULL
 */
const gchar *
lf_quest_get_display_name(LfQuest *self);

/**
 * lf_quest_set_display_name:
 * @self: an #LfQuest
 * @display_name: (nullable): the display name
 */
void
lf_quest_set_display_name(
	LfQuest     *self,
	const gchar *display_name
);

/**
 * lf_quest_get_faction_id:
 * @self: an #LfQuest
 *
 * Returns: the faction of the quest giver (guild quests change its
 *   reputation when they end), 0 for none
 */
gint
lf_quest_get_faction_id(LfQuest *self);

/**
 * lf_quest_set_faction_id:
 * @self: an #LfQuest
 * @faction_id: a faction id, 0 for none
 */
void
lf_quest_set_faction_id(
	LfQuest *self,
	gint     faction_id
);

/**
 * lf_quest_add_message:
 * @self: an #LfQuest
 * @id: the message id
 * @lines: (array zero-terminated=1): the text lines (see
 *   #LfQuestMessage)
 *
 * Adds a message.  A second message with the same id is ignored, as
 * the classic QRC lookup returns the first.
 *
 * Returns: %TRUE when added, %FALSE when @id already exists
 */
gboolean
lf_quest_add_message(
	LfQuest             *self,
	guint                id,
	const gchar * const *lines
);

/**
 * lf_quest_set_message:
 * @self: an #LfQuest
 * @id: the message id
 * @lines: (array zero-terminated=1): the text lines (see
 *   #LfQuestMessage)
 *
 * Replaces the text of message @id, or adds it when the quest has none
 * (M9: localized quest text, lf_quest_apply_localized()).  A pointer
 * from lf_quest_get_message() stays valid; its lines change.
 */
void
lf_quest_set_message(
	LfQuest             *self,
	guint                id,
	const gchar * const *lines
);

/**
 * lf_quest_get_message:
 * @self: an #LfQuest
 * @id: a message id
 *
 * Returns: (transfer none) (nullable): the message, or %NULL
 */
const LfQuestMessage *
lf_quest_get_message(
	LfQuest *self,
	guint    id
);

/**
 * lf_quest_get_message_count:
 * @self: an #LfQuest
 *
 * Returns: the number of messages
 */
guint
lf_quest_get_message_count(LfQuest *self);

/**
 * lf_quest_get_message_at:
 * @self: an #LfQuest
 * @index: a message index (in the order they were added)
 *
 * Returns: (transfer none) (nullable): the message, or %NULL
 */
const LfQuestMessage *
lf_quest_get_message_at(
	LfQuest *self,
	guint    index
);

/**
 * lf_quest_add_resource:
 * @self: an #LfQuest
 * @resource: the resource; copied, @resource.name stripped and hashed,
 *   @resource.index ignored
 * @error: return location for a #GError
 *
 * Returns: the new resource's index, or -1 with %LF_ERROR_INVALID_DATA
 *   (no name, a duplicate name, an invalid kind)
 */
gint
lf_quest_add_resource(
	LfQuest                *self,
	const LfQuestResource  *resource,
	GError                **error
);

/**
 * lf_quest_get_resource_count:
 * @self: an #LfQuest
 *
 * Returns: the number of resources (all kinds)
 */
guint
lf_quest_get_resource_count(LfQuest *self);

/**
 * lf_quest_get_resource:
 * @self: an #LfQuest
 * @index: a resource index
 *
 * Returns: (transfer none) (nullable): the resource, or %NULL
 */
const LfQuestResource *
lf_quest_get_resource(
	LfQuest *self,
	guint    index
);

/**
 * lf_quest_find_resource:
 * @self: an #LfQuest
 * @name: a symbol, decorated or not
 *
 * Returns: the resource's index, or -1
 */
gint
lf_quest_find_resource(
	LfQuest     *self,
	const gchar *name
);

/**
 * lf_quest_count_resources:
 * @self: an #LfQuest
 * @kind: a resource kind
 *
 * Returns: the number of resources of @kind
 */
guint
lf_quest_count_resources(
	LfQuest             *self,
	LfQuestResourceKind  kind
);

/**
 * lf_quest_add_task:
 * @self: an #LfQuest
 * @name: the symbol, decorated or not
 * @kind: the task kind
 * @global_var: the global variable of a %LF_QUEST_TASK_GLOBAL_VAR task,
 *   -1 otherwise
 * @error: return location for a #GError
 *
 * Returns: the new task's index, or -1 with %LF_ERROR_INVALID_DATA (a
 *   duplicate name, a global variable outside 0-63 or given for another
 *   kind)
 */
gint
lf_quest_add_task(
	LfQuest          *self,
	const gchar      *name,
	LfQuestTaskKind   kind,
	gint              global_var,
	GError          **error
);

/**
 * lf_quest_set_task_kind:
 * @self: an #LfQuest
 * @task: a task index
 * @kind: the new kind
 *
 * Changes a task's kind (front ends declare tasks before they know
 * whether actions hang off them).  The global variable link is kept.
 */
void
lf_quest_set_task_kind(
	LfQuest         *self,
	guint            task,
	LfQuestTaskKind  kind
);

/**
 * lf_quest_set_task_target:
 * @self: an #LfQuest
 * @task: a %LF_QUEST_TASK_PERSIST_UNTIL task
 * @target: the task that stops it
 *
 * Sets the target of a persist-until task.
 */
void
lf_quest_set_task_target(
	LfQuest *self,
	guint    task,
	guint    target
);

/**
 * lf_quest_set_task_qbn_state:
 * @self: an #LfQuest
 * @task: a task index
 * @state: the classic state record
 *
 * Records which classic state a task came from.
 */
void
lf_quest_set_task_qbn_state(
	LfQuest *self,
	guint    task,
	gint     state
);

/**
 * lf_quest_get_task_count:
 * @self: an #LfQuest
 *
 * Returns: the number of tasks
 */
guint
lf_quest_get_task_count(LfQuest *self);

/**
 * lf_quest_get_task:
 * @self: an #LfQuest
 * @index: a task index
 *
 * Returns: (transfer none) (nullable): the task, or %NULL
 */
const LfQuestTask *
lf_quest_get_task(
	LfQuest *self,
	guint    index
);

/**
 * lf_quest_find_task:
 * @self: an #LfQuest
 * @name: a symbol, decorated or not
 *
 * Returns: the task's index, or -1
 */
gint
lf_quest_find_task(
	LfQuest     *self,
	const gchar *name
);

/**
 * lf_quest_get_task_action_count:
 * @self: an #LfQuest
 * @task: a task index
 *
 * Returns: the number of actions of @task
 */
guint
lf_quest_get_task_action_count(
	LfQuest *self,
	guint    task
);

/**
 * lf_quest_get_task_action:
 * @self: an #LfQuest
 * @task: a task index
 * @n: the action's position in the task (run order)
 *
 * Returns: (transfer none) (nullable): the action, or %NULL
 */
const LfQuestAction *
lf_quest_get_task_action(
	LfQuest *self,
	guint    task,
	guint    n
);

/**
 * lf_quest_add_action:
 * @self: an #LfQuest
 * @task: the task the action belongs to
 * @op: the opcode
 * @message: the message id, 0 for none
 * @args: (array length=n_args) (nullable): the arguments in schema
 *   order; borrowed (strings are copied)
 * @n_args: number of arguments: exactly the schema's count, or at
 *   least one for variadic opcodes
 * @error: return location for a #GError
 *
 * Appends an action to @task after checking every argument against
 * lf_quest_op_get_info(): kind (an optional parameter may be
 * %LF_QUEST_ARG_NONE, a "resource" parameter takes any resource kind),
 * task and resource indices in range, resource kinds matching.
 *
 * Returns: the action's index, or -1 with %LF_ERROR_INVALID_DATA
 */
gint
lf_quest_add_action(
	LfQuest           *self,
	guint              task,
	LfQuestOp          op,
	guint              message,
	const LfQuestArg  *args,
	guint              n_args,
	GError           **error
);

/**
 * lf_quest_set_action_origin:
 * @self: an #LfQuest
 * @action: an action index
 * @qbn_opcode: the classic opcode, -1 for none
 * @qbn_record: the classic action record, -1 for none
 * @source: (nullable): the Daggerfall Unity source line
 *
 * Records where an action came from (diagnostics, the differential
 * test).
 */
void
lf_quest_set_action_origin(
	LfQuest     *self,
	guint        action,
	gint         qbn_opcode,
	gint         qbn_record,
	const gchar *source
);

/**
 * lf_quest_get_action_count:
 * @self: an #LfQuest
 *
 * Returns: the number of actions (all tasks)
 */
guint
lf_quest_get_action_count(LfQuest *self);

/**
 * lf_quest_get_action:
 * @self: an #LfQuest
 * @index: an action index
 *
 * Returns: (transfer none) (nullable): the action, or %NULL
 */
const LfQuestAction *
lf_quest_get_action(
	LfQuest *self,
	guint    index
);

/**
 * lf_quest_get_headless_task:
 * @self: an #LfQuest
 *
 * Returns: the first %LF_QUEST_TASK_HEADLESS task, or -1
 */
gint
lf_quest_get_headless_task(LfQuest *self);

/**
 * lf_quest_add_warning:
 * @self: an #LfQuest
 * @warning: what a front end could not represent
 *
 * Records a front end diagnostic (an action dropped because it names
 * nothing, a line no template matches).
 */
void
lf_quest_add_warning(
	LfQuest     *self,
	const gchar *warning
);

/**
 * lf_quest_get_warnings:
 * @self: an #LfQuest
 *
 * Returns: (transfer none) (array zero-terminated=1): the front end's
 *   diagnostics, empty for a quest built without any
 */
const gchar * const *
lf_quest_get_warnings(LfQuest *self);

/**
 * lf_quest_dump:
 * @self: an #LfQuest
 *
 * A readable listing of the IR (resources with their attributes,
 * tasks with their actions), for lf-dump and test diagnostics.
 *
 * Returns: (transfer full): the listing
 */
gchar *
lf_quest_dump(LfQuest *self);

G_END_DECLS

#endif /* LF_QUEST_H */

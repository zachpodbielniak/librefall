/*
 * lf-quest-types.h - enumerations and the opcode table of the quest IR
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The quest IR (#LfQuest) is what both quest front ends produce: the
 * classic compiled QBN/QRC pair (lf-quest-qbn.h) and Daggerfall Unity's
 * quest source text (lf-quest-dfu.h).  The quest machine
 * (lf-quest-machine.h) runs it.  This header holds the shared
 * vocabulary: resource kinds, task kinds, argument kinds and the IR
 * opcodes with their argument schemas.  See docs/quests/ir.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QUEST_TYPES_H
#define LF_QUEST_TYPES_H

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * LF_QUEST_MAX_PARAMS:
 *
 * Most parameters an opcode schema lists (prompt-multi: four buttons
 * and four tasks).
 */
#define LF_QUEST_MAX_PARAMS (8)

/**
 * LF_QUEST_GLOBAL_VAR_COUNT:
 *
 * Number of global quest variables (classic SAVEVARS.DAT, Daggerfall
 * Unity's Quests-GlobalVars table).
 */
#define LF_QUEST_GLOBAL_VAR_COUNT (64)

/**
 * LfQuestSourceKind:
 * @LF_QUEST_SOURCE_QBN: built from a classic QBN/QRC pair
 * @LF_QUEST_SOURCE_DFU: built from Daggerfall Unity quest source text
 * @LF_QUEST_SOURCE_BUILDER: built in code (tests, scripts)
 *
 * Which front end produced an #LfQuest.
 */
typedef enum {
	LF_QUEST_SOURCE_QBN,
	LF_QUEST_SOURCE_DFU,
	LF_QUEST_SOURCE_BUILDER
} LfQuestSourceKind;

GType lf_quest_source_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_SOURCE_KIND (lf_quest_source_kind_get_type())

/**
 * LfQuestSourceMode:
 * @LF_QUEST_SOURCE_MODE_QBN: load quests from ARENA2 QBN/QRC only
 * @LF_QUEST_SOURCE_MODE_DFU: load quests from Daggerfall Unity text only
 * @LF_QUEST_SOURCE_MODE_QBN_DFU_OVERRIDE: QBN/QRC, but a quest that
 *   also exists as Daggerfall Unity text uses the text
 *
 * Quest source selection (the requested `quests.source` option, whose
 * values are "qbn", "dfu" and "qbn+dfu-override"; parse them with
 * lf_quest_source_mode_parse(), the third nick being
 * "qbn-dfu-override").
 */
typedef enum {
	LF_QUEST_SOURCE_MODE_QBN,
	LF_QUEST_SOURCE_MODE_DFU,
	LF_QUEST_SOURCE_MODE_QBN_DFU_OVERRIDE
} LfQuestSourceMode;

GType lf_quest_source_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_SOURCE_MODE (lf_quest_source_mode_get_type())

/**
 * lf_quest_source_mode_parse:
 * @text: (nullable): "qbn", "dfu", "qbn+dfu-override" (or the nick
 *   "qbn-dfu-override")
 * @mode: (out): the mode
 *
 * Returns: %TRUE when @text names a mode
 */
gboolean
lf_quest_source_mode_parse(
	const gchar       *text,
	LfQuestSourceMode *mode
);

/**
 * LfQuestResourceKind:
 * @LF_QUEST_RESOURCE_PLACE: a location (building, dungeon, exterior)
 * @LF_QUEST_RESOURCE_PERSON: an NPC
 * @LF_QUEST_RESOURCE_ITEM: an item or an amount of gold
 * @LF_QUEST_RESOURCE_FOE: a group of monsters or human enemies
 * @LF_QUEST_RESOURCE_CLOCK: a timer whose expiry sets the task of the
 *   same name
 *
 * The kinds of quest resources.
 */
typedef enum {
	LF_QUEST_RESOURCE_PLACE,
	LF_QUEST_RESOURCE_PERSON,
	LF_QUEST_RESOURCE_ITEM,
	LF_QUEST_RESOURCE_FOE,
	LF_QUEST_RESOURCE_CLOCK
} LfQuestResourceKind;

GType lf_quest_resource_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_RESOURCE_KIND (lf_quest_resource_kind_get_type())

/**
 * LfQuestPlaceScope:
 * @LF_QUEST_PLACE_FIXED: a permanent location (main quest sites,
 *   capitals); p1 is the location key
 * @LF_QUEST_PLACE_LOCAL: a site in the town the quest was given in
 * @LF_QUEST_PLACE_REMOTE: a site elsewhere in the region
 *
 * Where a place resource is picked.
 */
typedef enum {
	LF_QUEST_PLACE_FIXED,
	LF_QUEST_PLACE_LOCAL,
	LF_QUEST_PLACE_REMOTE
} LfQuestPlaceScope;

GType lf_quest_place_scope_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_PLACE_SCOPE (lf_quest_place_scope_get_type())

/**
 * LfQuestItemKind:
 * @LF_QUEST_ITEM_ITEM: an ordinary quest item (letter, artifact, reward)
 * @LF_QUEST_ITEM_COMMODITY: an item the quest asks for (classic kind 1)
 * @LF_QUEST_ITEM_GOLD: an amount of gold
 * @LF_QUEST_ITEM_ONCE: classic kind 3 (one file, a gold reward)
 *
 * The kinds of item resources.
 */
typedef enum {
	LF_QUEST_ITEM_ITEM,
	LF_QUEST_ITEM_COMMODITY,
	LF_QUEST_ITEM_GOLD,
	LF_QUEST_ITEM_ONCE
} LfQuestItemKind;

GType lf_quest_item_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_ITEM_KIND (lf_quest_item_kind_get_type())

/**
 * LfQuestGender:
 * @LF_QUEST_GENDER_ANY: chosen by the game
 * @LF_QUEST_GENDER_MALE: male
 * @LF_QUEST_GENDER_FEMALE: female
 *
 * A person resource's requested gender.
 */
typedef enum {
	LF_QUEST_GENDER_ANY,
	LF_QUEST_GENDER_MALE,
	LF_QUEST_GENDER_FEMALE
} LfQuestGender;

GType lf_quest_gender_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_GENDER (lf_quest_gender_get_type())

/**
 * LfQuestLocality:
 * @LF_QUEST_LOCALITY_ANY: anywhere
 * @LF_QUEST_LOCALITY_LOCAL: in the quest giver's town
 * @LF_QUEST_LOCALITY_REMOTE: elsewhere in the region
 *
 * Where a person resource lives (classic byte 2 of a person record,
 * Daggerfall Unity's `local` / `remote` keywords).
 */
typedef enum {
	LF_QUEST_LOCALITY_ANY,
	LF_QUEST_LOCALITY_LOCAL,
	LF_QUEST_LOCALITY_REMOTE
} LfQuestLocality;

GType lf_quest_locality_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_LOCALITY (lf_quest_locality_get_type())

/**
 * LF_QUEST_PERSON_GROUP_FACTION:
 *
 * #LfQuestResource.person_group of a person picked by faction id (an
 * individual NPC when the faction is one): the faction is in
 * person_faction.  Values >= 0 are occupations (21: the questor), -2 a
 * faction type, -3 .. -8 a social group with the subgroup in
 * person_faction; the classic encoding of person records.
 */
#define LF_QUEST_PERSON_GROUP_FACTION (-1)

/**
 * LF_QUEST_PERSON_GROUP_FACTION_TYPE:
 *
 * #LfQuestResource.person_group of a person picked by faction type.
 */
#define LF_QUEST_PERSON_GROUP_FACTION_TYPE (-2)

/**
 * LF_QUEST_PERSON_GROUP_QUESTOR:
 *
 * #LfQuestResource.person_group of the quest giver ("group Questor").
 */
#define LF_QUEST_PERSON_GROUP_QUESTOR (21)

/**
 * LfQuestTaskKind:
 * @LF_QUEST_TASK_HEADLESS: the start-up task, set when the quest starts
 * @LF_QUEST_TASK_STANDARD: a task its conditions or other actions set
 * @LF_QUEST_TASK_PERSIST_UNTIL: runs from the start until its target
 *   task is set ("until _x_ performed:")
 * @LF_QUEST_TASK_VARIABLE: a flag with no actions
 * @LF_QUEST_TASK_GLOBAL_VAR: mirrors a global variable
 *
 * The kinds of quest tasks (a classic QBN "state").
 */
typedef enum {
	LF_QUEST_TASK_HEADLESS,
	LF_QUEST_TASK_STANDARD,
	LF_QUEST_TASK_PERSIST_UNTIL,
	LF_QUEST_TASK_VARIABLE,
	LF_QUEST_TASK_GLOBAL_VAR
} LfQuestTaskKind;

GType lf_quest_task_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_TASK_KIND (lf_quest_task_kind_get_type())

/**
 * LfQuestArgKind:
 * @LF_QUEST_ARG_NONE: an absent optional argument
 * @LF_QUEST_ARG_TASK: a task (index into the quest's tasks)
 * @LF_QUEST_ARG_PLACE: a place resource
 * @LF_QUEST_ARG_PERSON: a person resource
 * @LF_QUEST_ARG_ITEM: an item resource
 * @LF_QUEST_ARG_FOE: a foe resource
 * @LF_QUEST_ARG_CLOCK: a clock resource
 * @LF_QUEST_ARG_INT: an integer
 * @LF_QUEST_ARG_STRING: a string
 * @LF_QUEST_ARG_RESOURCE: schema only: any resource kind
 *
 * What an action argument holds.  Resource arguments index the quest's
 * resource list (one list for all kinds).
 */
typedef enum {
	LF_QUEST_ARG_NONE,
	LF_QUEST_ARG_TASK,
	LF_QUEST_ARG_PLACE,
	LF_QUEST_ARG_PERSON,
	LF_QUEST_ARG_ITEM,
	LF_QUEST_ARG_FOE,
	LF_QUEST_ARG_CLOCK,
	LF_QUEST_ARG_INT,
	LF_QUEST_ARG_STRING,
	LF_QUEST_ARG_RESOURCE
} LfQuestArgKind;

GType lf_quest_arg_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_ARG_KIND (lf_quest_arg_kind_get_type())

/**
 * LfQuestArgFlags:
 * @LF_QUEST_ARG_FLAG_NONE: no flag
 * @LF_QUEST_ARG_FLAG_NEGATED: "not": the task must be clear (when-task)
 * @LF_QUEST_ARG_FLAG_OR: joined to the previous term with "or" instead
 *   of "and" (when-task)
 *
 * Flags of a task argument in a when-task condition.
 */
typedef enum {
	LF_QUEST_ARG_FLAG_NONE = 0,
	LF_QUEST_ARG_FLAG_NEGATED = 1 << 0,
	LF_QUEST_ARG_FLAG_OR = 1 << 1
} LfQuestArgFlags;

GType lf_quest_arg_flags_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_ARG_FLAGS (lf_quest_arg_flags_get_type())

/**
 * LfQuestGivePcMode:
 * @LF_QUEST_GIVE_PC_OFFER: quest complete: the reward is offered in a
 *   loot window after the "quest complete" message
 * @LF_QUEST_GIVE_PC_NOTIFY: straight to the inventory with a message
 * @LF_QUEST_GIVE_PC_SILENTLY: straight to the inventory
 * @LF_QUEST_GIVE_PC_NOTHING: quest complete with no reward
 *
 * How give-pc hands over its item.
 */
typedef enum {
	LF_QUEST_GIVE_PC_OFFER,
	LF_QUEST_GIVE_PC_NOTIFY,
	LF_QUEST_GIVE_PC_SILENTLY,
	LF_QUEST_GIVE_PC_NOTHING
} LfQuestGivePcMode;

GType lf_quest_give_pc_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_GIVE_PC_MODE (lf_quest_give_pc_mode_get_type())

/**
 * LfQuestOp:
 * @LF_QUEST_OP_WHEN_PC_ENTERS_EXITS: condition: the player enters or
 *   leaves a location of a type
 * @LF_QUEST_OP_WHEN_NPC_IS_AVAILABLE: condition: an individual NPC was
 *   clicked and no other quest uses them
 * @LF_QUEST_OP_WHEN_REPUTE_WITH: condition: reputation with an
 *   individual NPC is at least a value
 * @LF_QUEST_OP_WHEN_SKILL_LEVEL: condition: a skill is at least a value
 * @LF_QUEST_OP_WHEN_ATTRIBUTE_LEVEL: condition: an attribute is at least
 *   a value
 * @LF_QUEST_OP_WHEN_TASK: condition: a boolean expression over tasks
 *   (classic when-and / when-or)
 * @LF_QUEST_OP_CLICKED_NPC: condition: the player clicked a person (and
 *   paid an amount of gold, otherwise another task starts)
 * @LF_QUEST_OP_CLICKED_ITEM: condition: the player clicked an item
 * @LF_QUEST_OP_LEVEL_COMPLETED: condition: the player reached a level
 * @LF_QUEST_OP_INJURED_FOE: condition: a foe was injured
 * @LF_QUEST_OP_KILLED_FOE: condition: N of a foe were killed
 * @LF_QUEST_OP_TOTING_ITEM_AND_CLICKED_NPC: condition: the player
 *   clicked a person while carrying an item
 * @LF_QUEST_OP_DAILY_FROM: condition: the time of day is in a range
 * @LF_QUEST_OP_DROPPED_ITEM_AT_PLACE: condition: the player dropped an
 *   item at a place
 * @LF_QUEST_OP_SEASON: condition: the current season
 * @LF_QUEST_OP_WEATHER: condition: the current weather
 * @LF_QUEST_OP_CLIMATE: condition: the climate where the player is
 * @LF_QUEST_OP_CLICKED_FOE: condition: the player clicked a foe
 * @LF_QUEST_OP_END_QUEST: end the quest
 * @LF_QUEST_OP_PROMPT: a yes/no question; the answer starts a task
 * @LF_QUEST_OP_PROMPT_MULTI: a question with two to four buttons
 * @LF_QUEST_OP_SAY: show the action's message
 * @LF_QUEST_OP_PLAY_SOUND: play a sound periodically
 * @LF_QUEST_OP_PLAY_SOUND_ONCE: play a sound once (classic 0x3c)
 * @LF_QUEST_OP_START_TASK: set a task (also "setvar")
 * @LF_QUEST_OP_CLEAR_TASK: clear tasks
 * @LF_QUEST_OP_UNSET_TASK: drop tasks permanently
 * @LF_QUEST_OP_PICK_ONE_OF: set one random task of a list
 * @LF_QUEST_OP_LOG_MESSAGE: add a journal step
 * @LF_QUEST_OP_REMOVE_LOG_MESSAGE: remove a journal step
 * @LF_QUEST_OP_JOURNAL_NOTE: add the action's message to the notebook
 * @LF_QUEST_OP_PLAY_VIDEO: play a video
 * @LF_QUEST_OP_PC_AT: set (or clear) a task while the player is at a
 *   place or at any place of a type
 * @LF_QUEST_OP_CREATE_NPC_AT: create an NPC at a place (no effect in
 *   Daggerfall Unity)
 * @LF_QUEST_OP_CREATE_NPC: place a person at their home
 * @LF_QUEST_OP_PLACE_NPC: place a person at a place
 * @LF_QUEST_OP_PLACE_ITEM: place an item at a place
 * @LF_QUEST_OP_PLACE_FOE: place a foe at a place
 * @LF_QUEST_OP_PLACE_UNKNOWN: classic 0x11, effect undetermined (no-op)
 * @LF_QUEST_OP_GIVE_PC: give the player an item (the reward)
 * @LF_QUEST_OP_GIVE_ITEM: give an item to a foe or person
 * @LF_QUEST_OP_GET_ITEM: put an item in the player's inventory
 * @LF_QUEST_OP_TAKE_ITEM: take an item from the player
 * @LF_QUEST_OP_START_TIMER: start a clock
 * @LF_QUEST_OP_STOP_TIMER: stop a clock
 * @LF_QUEST_OP_CREATE_FOE: spawn a foe near the player periodically
 *   ("create foe", "send")
 * @LF_QUEST_OP_HIDE_NPC: hide a person
 * @LF_QUEST_OP_RESTORE_NPC: show a hidden person again
 * @LF_QUEST_OP_DESTROY_NPC: remove a person permanently
 * @LF_QUEST_OP_MUTE_NPC: stop a person from talking
 * @LF_QUEST_OP_ADD_AS_QUESTOR: make a person a questor
 * @LF_QUEST_OP_DROP_AS_QUESTOR: stop a person being a questor
 * @LF_QUEST_OP_ADD_FACE: add a person's or foe's face to the escort bar
 * @LF_QUEST_OP_DROP_FACE: drop a face from the escort bar
 * @LF_QUEST_OP_START_QUEST: start another quest
 * @LF_QUEST_OP_RUN_QUEST: run another quest and wait for its outcome
 * @LF_QUEST_OP_CHANGE_REPUTE_WITH: change reputation with a person
 * @LF_QUEST_OP_REPUTE_EXCEEDS_DO: start a task when reputation with a
 *   person reaches a value
 * @LF_QUEST_OP_REVEAL_LOCATION: reveal a place on the map
 * @LF_QUEST_OP_RESTRAIN_FOE: stop a foe attacking
 * @LF_QUEST_OP_UNRESTRAIN_FOE: let a restrained foe attack again
 * @LF_QUEST_OP_MAKE_PERMANENT: make a quest item an ordinary item
 * @LF_QUEST_OP_HAVE_ITEM: start a task while the player carries an item
 * @LF_QUEST_OP_ITEM_USED_DO: start a task when an item is used
 * @LF_QUEST_OP_TELEPORT_PC: move the player into a place
 * @LF_QUEST_OP_DIALOG_LINK: link dialog topics
 * @LF_QUEST_OP_ADD_DIALOG: add dialog topics
 * @LF_QUEST_OP_RUMOR_MILL: add the action's message as a rumour
 * @LF_QUEST_OP_MAKE_PC_DISEASED: give the player a disease
 * @LF_QUEST_OP_CURE_PC_DISEASE: cure a disease, vampirism or
 *   lycanthropy
 * @LF_QUEST_OP_CAST_SPELL_DO: start a task when the player casts a spell
 * @LF_QUEST_OP_CAST_EFFECT_DO: start a task when the player casts an
 *   effect
 * @LF_QUEST_OP_CAST_SPELL_ON_FOE: cast a spell on a foe
 * @LF_QUEST_OP_REMOVE_FOE: remove a foe's spawned enemies
 * @LF_QUEST_OP_KILL_FOE: kill a foe's spawned enemies
 * @LF_QUEST_OP_LEGAL_REPUTE: change legal reputation in the region
 * @LF_QUEST_OP_WORLD_UPDATE: change world data (locations, blocks)
 * @LF_QUEST_OP_ENEMIES: make all enemies hostile or clear them
 * @LF_QUEST_OP_PAY_MONEY: take gold, then start a "paid" or "not" task
 * @LF_QUEST_OP_CHANGE_FOE_INFIGHTING: allow or forbid AI attacks on a foe
 * @LF_QUEST_OP_CHANGE_FOE_TEAM: put a foe in a team
 * @LF_QUEST_OP_PLAY_SONG: play a song
 * @LF_QUEST_OP_SET_PLAYER_CRIME: set the crime the player is wanted for
 * @LF_QUEST_OP_SPAWN_CITY_GUARDS: spawn city guards
 * @LF_QUEST_OP_TRAIN_PC: train a skill
 *
 * The opcodes of the quest IR: every Daggerfall Unity action class
 * (start/stop timer split in two) plus the two classic opcodes
 * Daggerfall Unity has no keyword for.  lf_quest_op_get_info()
 * describes each one's parameters; docs/quests/opcodes.org maps them
 * to the classic QBN opcodes.  The nicks are stable script names.
 */
typedef enum {
	/* conditions */
	LF_QUEST_OP_WHEN_PC_ENTERS_EXITS,
	LF_QUEST_OP_WHEN_NPC_IS_AVAILABLE,
	LF_QUEST_OP_WHEN_REPUTE_WITH,
	LF_QUEST_OP_WHEN_SKILL_LEVEL,
	LF_QUEST_OP_WHEN_ATTRIBUTE_LEVEL,
	LF_QUEST_OP_WHEN_TASK,
	LF_QUEST_OP_CLICKED_NPC,
	LF_QUEST_OP_CLICKED_ITEM,
	LF_QUEST_OP_LEVEL_COMPLETED,
	LF_QUEST_OP_INJURED_FOE,
	LF_QUEST_OP_KILLED_FOE,
	LF_QUEST_OP_TOTING_ITEM_AND_CLICKED_NPC,
	LF_QUEST_OP_DAILY_FROM,
	LF_QUEST_OP_DROPPED_ITEM_AT_PLACE,
	LF_QUEST_OP_SEASON,
	LF_QUEST_OP_WEATHER,
	LF_QUEST_OP_CLIMATE,
	LF_QUEST_OP_CLICKED_FOE,
	/* actions */
	LF_QUEST_OP_END_QUEST,
	LF_QUEST_OP_PROMPT,
	LF_QUEST_OP_PROMPT_MULTI,
	LF_QUEST_OP_SAY,
	LF_QUEST_OP_PLAY_SOUND,
	LF_QUEST_OP_PLAY_SOUND_ONCE,
	LF_QUEST_OP_START_TASK,
	LF_QUEST_OP_CLEAR_TASK,
	LF_QUEST_OP_UNSET_TASK,
	LF_QUEST_OP_PICK_ONE_OF,
	LF_QUEST_OP_LOG_MESSAGE,
	LF_QUEST_OP_REMOVE_LOG_MESSAGE,
	LF_QUEST_OP_JOURNAL_NOTE,
	LF_QUEST_OP_PLAY_VIDEO,
	LF_QUEST_OP_PC_AT,
	LF_QUEST_OP_CREATE_NPC_AT,
	LF_QUEST_OP_CREATE_NPC,
	LF_QUEST_OP_PLACE_NPC,
	LF_QUEST_OP_PLACE_ITEM,
	LF_QUEST_OP_PLACE_FOE,
	LF_QUEST_OP_PLACE_UNKNOWN,
	LF_QUEST_OP_GIVE_PC,
	LF_QUEST_OP_GIVE_ITEM,
	LF_QUEST_OP_GET_ITEM,
	LF_QUEST_OP_TAKE_ITEM,
	LF_QUEST_OP_START_TIMER,
	LF_QUEST_OP_STOP_TIMER,
	LF_QUEST_OP_CREATE_FOE,
	LF_QUEST_OP_HIDE_NPC,
	LF_QUEST_OP_RESTORE_NPC,
	LF_QUEST_OP_DESTROY_NPC,
	LF_QUEST_OP_MUTE_NPC,
	LF_QUEST_OP_ADD_AS_QUESTOR,
	LF_QUEST_OP_DROP_AS_QUESTOR,
	LF_QUEST_OP_ADD_FACE,
	LF_QUEST_OP_DROP_FACE,
	LF_QUEST_OP_START_QUEST,
	LF_QUEST_OP_RUN_QUEST,
	LF_QUEST_OP_CHANGE_REPUTE_WITH,
	LF_QUEST_OP_REPUTE_EXCEEDS_DO,
	LF_QUEST_OP_REVEAL_LOCATION,
	LF_QUEST_OP_RESTRAIN_FOE,
	LF_QUEST_OP_UNRESTRAIN_FOE,
	LF_QUEST_OP_MAKE_PERMANENT,
	LF_QUEST_OP_HAVE_ITEM,
	LF_QUEST_OP_ITEM_USED_DO,
	LF_QUEST_OP_TELEPORT_PC,
	LF_QUEST_OP_DIALOG_LINK,
	LF_QUEST_OP_ADD_DIALOG,
	LF_QUEST_OP_RUMOR_MILL,
	LF_QUEST_OP_MAKE_PC_DISEASED,
	LF_QUEST_OP_CURE_PC_DISEASE,
	LF_QUEST_OP_CAST_SPELL_DO,
	LF_QUEST_OP_CAST_EFFECT_DO,
	LF_QUEST_OP_CAST_SPELL_ON_FOE,
	LF_QUEST_OP_REMOVE_FOE,
	LF_QUEST_OP_KILL_FOE,
	LF_QUEST_OP_LEGAL_REPUTE,
	LF_QUEST_OP_WORLD_UPDATE,
	LF_QUEST_OP_ENEMIES,
	LF_QUEST_OP_PAY_MONEY,
	LF_QUEST_OP_CHANGE_FOE_INFIGHTING,
	LF_QUEST_OP_CHANGE_FOE_TEAM,
	LF_QUEST_OP_PLAY_SONG,
	LF_QUEST_OP_SET_PLAYER_CRIME,
	LF_QUEST_OP_SPAWN_CITY_GUARDS,
	LF_QUEST_OP_TRAIN_PC
} LfQuestOp;

GType lf_quest_op_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_OP (lf_quest_op_get_type())

/**
 * LF_QUEST_OP_COUNT:
 *
 * Number of #LfQuestOp values.
 */
#define LF_QUEST_OP_COUNT (LF_QUEST_OP_TRAIN_PC + 1)

#define LF_TYPE_QUEST_OP_INFO (lf_quest_op_info_get_type())

/**
 * LfQuestOpInfo:
 * @op: the opcode
 * @name: the stable name (the #LfQuestOp nick)
 * @keyword: the Daggerfall Unity script syntax
 * @dfu_action: the Daggerfall Unity action class
 * @qbn_opcodes: (nullable): the classic opcodes that map to @op
 *   ("0x34 0x35"), %NULL when classic quests cannot express it
 * @is_condition: %TRUE for a trigger condition (sets its task)
 * @always_on: %TRUE for a condition checked even while its task is set
 *   (it can clear the task again)
 * @allow_rearm: %FALSE when clearing the task does not let the action
 *   run again
 * @variadic: %TRUE when the last parameter repeats (task lists)
 * @n_params: number of parameters
 * @kinds: (array fixed-size=8): the kind of each parameter
 * @roles: (array fixed-size=8): a short role name per parameter, %NULL
 *   past @n_params
 * @optional: (array fixed-size=8): %TRUE for a parameter that may be
 *   %LF_QUEST_ARG_NONE
 *
 * The static description of one IR opcode.  Strings are static.  A
 * boxed type.
 */
typedef struct {
	LfQuestOp        op;
	const gchar     *name;
	const gchar     *keyword;
	const gchar     *dfu_action;
	const gchar     *qbn_opcodes;
	gboolean         is_condition;
	gboolean         always_on;
	gboolean         allow_rearm;
	gboolean         variadic;
	guint            n_params;
	LfQuestArgKind   kinds[8];
	const gchar     *roles[8];
	gboolean         optional[8];
} LfQuestOpInfo;

GType
lf_quest_op_info_get_type(void) G_GNUC_CONST;

/**
 * lf_quest_op_info_copy:
 * @info: an #LfQuestOpInfo
 *
 * Returns: (transfer full): a copy (the strings stay static)
 */
LfQuestOpInfo *
lf_quest_op_info_copy(const LfQuestOpInfo *info);

/**
 * lf_quest_op_info_free:
 * @info: (nullable): an #LfQuestOpInfo
 */
void
lf_quest_op_info_free(LfQuestOpInfo *info);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQuestOpInfo, lf_quest_op_info_free)

/**
 * lf_quest_op_get_info:
 * @op: an opcode
 *
 * Returns: (transfer none) (nullable): the opcode's static description,
 *   or %NULL when @op is out of range
 */
const LfQuestOpInfo *
lf_quest_op_get_info(LfQuestOp op);

/**
 * lf_quest_op_get_name:
 * @op: an opcode
 *
 * Returns: (nullable): the stable name, or %NULL when out of range
 */
const gchar *
lf_quest_op_get_name(LfQuestOp op);

/**
 * lf_quest_op_from_name:
 * @name: a stable opcode name ("when-task")
 * @op: (out): the opcode
 *
 * Returns: %TRUE when @name names an opcode
 */
gboolean
lf_quest_op_from_name(
	const gchar *name,
	LfQuestOp   *op
);

/**
 * lf_quest_symbol_strip:
 * @symbol: a quest symbol, decorated ("_gold_", "=gold_", "__gold_") or
 *   not
 *
 * Removes the decoration: leading '_', '=' and '#' and trailing '_'.
 * Inner characters are kept ("_one_day_" becomes "one_day").
 *
 * Returns: (transfer full): the bare name
 */
gchar *
lf_quest_symbol_strip(const gchar *symbol);

/**
 * lf_quest_symbol_hash:
 * @symbol: a quest symbol, decorated or not
 *
 * The classic symbol hash of the bare name (the same function as
 * lf_qbn_hash_symbol()); QBN records store it, so names from either
 * front end can be matched against classic records.
 *
 * Returns: the hash
 */
guint32
lf_quest_symbol_hash(const gchar *symbol);

G_END_DECLS

#endif /* LF_QUEST_TYPES_H */

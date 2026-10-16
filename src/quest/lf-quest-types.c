/*
 * lf-quest-types.c - enumerations and the opcode table of the quest IR
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The opcode table describes every IR opcode: the Daggerfall Unity
 * keyword and action class it comes from (the Questing/Actions classes,
 * Daggerfall Unity, MIT, Copyright (C) 2009-2023 Daggerfall Workshop),
 * the classic QBN opcodes that map to it (docs/formats/qbn.org), the
 * condition flags that drive the task loop (IsTriggerCondition,
 * IsAlwaysOnTriggerCondition, allowRearm in Daggerfall Unity) and the
 * parameter schema both front ends fill and lf_quest_add_action()
 * checks.  Rows are in #LfQuestOp order; the hermetic tests assert it.
 */

#include "librefall.h"
#include "quest/lf-quest-types.h"
#include "formats/lf-qbn-file.h"

#include <string.h>

G_DEFINE_ENUM_TYPE(LfQuestSourceKind, lf_quest_source_kind,
	G_DEFINE_ENUM_VALUE(LF_QUEST_SOURCE_QBN, "qbn"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_SOURCE_DFU, "dfu"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_SOURCE_BUILDER, "builder"))

G_DEFINE_ENUM_TYPE(LfQuestSourceMode, lf_quest_source_mode,
	G_DEFINE_ENUM_VALUE(LF_QUEST_SOURCE_MODE_QBN, "qbn"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_SOURCE_MODE_DFU, "dfu"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_SOURCE_MODE_QBN_DFU_OVERRIDE, "qbn-dfu-override"))

G_DEFINE_ENUM_TYPE(LfQuestResourceKind, lf_quest_resource_kind,
	G_DEFINE_ENUM_VALUE(LF_QUEST_RESOURCE_PLACE, "place"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_RESOURCE_PERSON, "person"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_RESOURCE_ITEM, "item"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_RESOURCE_FOE, "foe"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_RESOURCE_CLOCK, "clock"))

G_DEFINE_ENUM_TYPE(LfQuestPlaceScope, lf_quest_place_scope,
	G_DEFINE_ENUM_VALUE(LF_QUEST_PLACE_FIXED, "fixed"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_PLACE_LOCAL, "local"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_PLACE_REMOTE, "remote"))

G_DEFINE_ENUM_TYPE(LfQuestItemKind, lf_quest_item_kind,
	G_DEFINE_ENUM_VALUE(LF_QUEST_ITEM_ITEM, "item"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ITEM_COMMODITY, "commodity"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ITEM_GOLD, "gold"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ITEM_ONCE, "once"))

G_DEFINE_ENUM_TYPE(LfQuestGender, lf_quest_gender,
	G_DEFINE_ENUM_VALUE(LF_QUEST_GENDER_ANY, "any"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_GENDER_MALE, "male"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_GENDER_FEMALE, "female"))

G_DEFINE_ENUM_TYPE(LfQuestLocality, lf_quest_locality,
	G_DEFINE_ENUM_VALUE(LF_QUEST_LOCALITY_ANY, "any"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_LOCALITY_LOCAL, "local"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_LOCALITY_REMOTE, "remote"))

G_DEFINE_ENUM_TYPE(LfQuestTaskKind, lf_quest_task_kind,
	G_DEFINE_ENUM_VALUE(LF_QUEST_TASK_HEADLESS, "headless"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_TASK_STANDARD, "standard"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_TASK_PERSIST_UNTIL, "persist-until"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_TASK_VARIABLE, "variable"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_TASK_GLOBAL_VAR, "global-var"))

G_DEFINE_ENUM_TYPE(LfQuestArgKind, lf_quest_arg_kind,
	G_DEFINE_ENUM_VALUE(LF_QUEST_ARG_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ARG_TASK, "task"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ARG_PLACE, "place"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ARG_PERSON, "person"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ARG_ITEM, "item"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ARG_FOE, "foe"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ARG_CLOCK, "clock"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ARG_INT, "int"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ARG_STRING, "string"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ARG_RESOURCE, "resource"))

G_DEFINE_FLAGS_TYPE(LfQuestArgFlags, lf_quest_arg_flags,
	G_DEFINE_ENUM_VALUE(LF_QUEST_ARG_FLAG_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ARG_FLAG_NEGATED, "negated"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ARG_FLAG_OR, "or"))

G_DEFINE_ENUM_TYPE(LfQuestGivePcMode, lf_quest_give_pc_mode,
	G_DEFINE_ENUM_VALUE(LF_QUEST_GIVE_PC_OFFER, "offer"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_GIVE_PC_NOTIFY, "notify"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_GIVE_PC_SILENTLY, "silently"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_GIVE_PC_NOTHING, "nothing"))

G_DEFINE_ENUM_TYPE(LfQuestOp, lf_quest_op,
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_WHEN_PC_ENTERS_EXITS, "when-pc-enters-exits"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_WHEN_NPC_IS_AVAILABLE, "when-npc-is-available"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_WHEN_REPUTE_WITH, "when-repute-with"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_WHEN_SKILL_LEVEL, "when-skill-level"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_WHEN_ATTRIBUTE_LEVEL, "when-attribute-level"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_WHEN_TASK, "when-task"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CLICKED_NPC, "clicked-npc"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CLICKED_ITEM, "clicked-item"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_LEVEL_COMPLETED, "level-completed"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_INJURED_FOE, "injured-foe"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_KILLED_FOE, "killed-foe"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_TOTING_ITEM_AND_CLICKED_NPC, "toting-item-and-clicked-npc"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_DAILY_FROM, "daily-from"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_DROPPED_ITEM_AT_PLACE, "dropped-item-at-place"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_SEASON, "season"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_WEATHER, "weather"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CLIMATE, "climate"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CLICKED_FOE, "clicked-foe"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_END_QUEST, "end-quest"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_PROMPT, "prompt"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_PROMPT_MULTI, "prompt-multi"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_SAY, "say"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_PLAY_SOUND, "play-sound"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_PLAY_SOUND_ONCE, "play-sound-once"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_START_TASK, "start-task"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CLEAR_TASK, "clear-task"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_UNSET_TASK, "unset-task"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_PICK_ONE_OF, "pick-one-of"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_LOG_MESSAGE, "log-message"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_REMOVE_LOG_MESSAGE, "remove-log-message"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_JOURNAL_NOTE, "journal-note"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_PLAY_VIDEO, "play-video"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_PC_AT, "pc-at"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CREATE_NPC_AT, "create-npc-at"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CREATE_NPC, "create-npc"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_PLACE_NPC, "place-npc"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_PLACE_ITEM, "place-item"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_PLACE_FOE, "place-foe"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_PLACE_UNKNOWN, "place-unknown"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_GIVE_PC, "give-pc"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_GIVE_ITEM, "give-item"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_GET_ITEM, "get-item"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_TAKE_ITEM, "take-item"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_START_TIMER, "start-timer"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_STOP_TIMER, "stop-timer"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CREATE_FOE, "create-foe"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_HIDE_NPC, "hide-npc"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_RESTORE_NPC, "restore-npc"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_DESTROY_NPC, "destroy-npc"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_MUTE_NPC, "mute-npc"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_ADD_AS_QUESTOR, "add-as-questor"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_DROP_AS_QUESTOR, "drop-as-questor"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_ADD_FACE, "add-face"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_DROP_FACE, "drop-face"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_START_QUEST, "start-quest"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_RUN_QUEST, "run-quest"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CHANGE_REPUTE_WITH, "change-repute-with"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_REPUTE_EXCEEDS_DO, "repute-exceeds-do"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_REVEAL_LOCATION, "reveal-location"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_RESTRAIN_FOE, "restrain-foe"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_UNRESTRAIN_FOE, "unrestrain-foe"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_MAKE_PERMANENT, "make-permanent"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_HAVE_ITEM, "have-item"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_ITEM_USED_DO, "item-used-do"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_TELEPORT_PC, "teleport-pc"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_DIALOG_LINK, "dialog-link"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_ADD_DIALOG, "add-dialog"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_RUMOR_MILL, "rumor-mill"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_MAKE_PC_DISEASED, "make-pc-diseased"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CURE_PC_DISEASE, "cure-pc-disease"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CAST_SPELL_DO, "cast-spell-do"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CAST_EFFECT_DO, "cast-effect-do"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CAST_SPELL_ON_FOE, "cast-spell-on-foe"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_REMOVE_FOE, "remove-foe"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_KILL_FOE, "kill-foe"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_LEGAL_REPUTE, "legal-repute"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_WORLD_UPDATE, "world-update"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_ENEMIES, "enemies"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_PAY_MONEY, "pay-money"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CHANGE_FOE_INFIGHTING, "change-foe-infighting"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_CHANGE_FOE_TEAM, "change-foe-team"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_PLAY_SONG, "play-song"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_SET_PLAYER_CRIME, "set-player-crime"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_SPAWN_CITY_GUARDS, "spawn-city-guards"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OP_TRAIN_PC, "train-pc"))

/* --- the opcode table --- */

/* short names for the schema columns */
#define A_N  LF_QUEST_ARG_NONE
#define A_T  LF_QUEST_ARG_TASK
#define A_PL LF_QUEST_ARG_PLACE
#define A_PE LF_QUEST_ARG_PERSON
#define A_IT LF_QUEST_ARG_ITEM
#define A_FO LF_QUEST_ARG_FOE
#define A_CL LF_QUEST_ARG_CLOCK
#define A_I  LF_QUEST_ARG_INT
#define A_S  LF_QUEST_ARG_STRING
#define A_R  LF_QUEST_ARG_RESOURCE

/*
 * One row per opcode, in enum order.  Columns: op, name, keyword, DFU
 * class, classic opcodes, condition, always-on, allow-rearm, variadic,
 * parameter count, kinds, roles, optional flags.  The parameter order
 * is the IR's; the QBN front end reorders classic arguments into it.
 * Messages ("saying N", "notify N", the classic record's message word)
 * are not parameters: they live in LfQuestAction.message.
 */
static const LfQuestOpInfo op_table[] = {
	/* conditions */
	{ LF_QUEST_OP_WHEN_PC_ENTERS_EXITS, "when-pc-enters-exits",
	  "when pc enters|exits TYPE", "WhenPcEntersExits", NULL,
	  TRUE, FALSE, TRUE, FALSE, 2,
	  { A_I, A_I }, { "enters", "location-type" }, { FALSE, FALSE } },
	{ LF_QUEST_OP_WHEN_NPC_IS_AVAILABLE, "when-npc-is-available",
	  "when NPC is available", "WhenNpcIsAvailable", "0x4e",
	  TRUE, TRUE, TRUE, FALSE, 2,
	  { A_I, A_S }, { "faction", "npc" }, { FALSE, TRUE } },
	{ LF_QUEST_OP_WHEN_REPUTE_WITH, "when-repute-with",
	  "when repute with NPC is at least N", "WhenReputeWith", "0x4f",
	  TRUE, TRUE, TRUE, FALSE, 3,
	  { A_I, A_I, A_S }, { "faction", "minimum", "npc" },
	  { FALSE, FALSE, TRUE } },
	{ LF_QUEST_OP_WHEN_SKILL_LEVEL, "when-skill-level",
	  "when skill SKILL is at least N", "WhenSkillLevel", NULL,
	  TRUE, FALSE, TRUE, FALSE, 3,
	  { A_I, A_I, A_S }, { "skill", "minimum", "skill-name" },
	  { FALSE, FALSE, TRUE } },
	{ LF_QUEST_OP_WHEN_ATTRIBUTE_LEVEL, "when-attribute-level",
	  "when attribute ATTRIBUTE is at least N", "WhenAttributeLevel", NULL,
	  TRUE, FALSE, TRUE, FALSE, 3,
	  { A_I, A_I, A_S }, { "attribute", "minimum", "attribute-name" },
	  { FALSE, FALSE, TRUE } },
	{ LF_QUEST_OP_WHEN_TASK, "when-task",
	  "when [not] TASK and|or [not] TASK...", "WhenTask", "0x34 0x35",
	  TRUE, TRUE, TRUE, TRUE, 1,
	  { A_T }, { "task" }, { FALSE } },
	{ LF_QUEST_OP_CLICKED_NPC, "clicked-npc",
	  "clicked npc PERSON [say N] / clicked PERSON and at least N gold otherwise do TASK",
	  "ClickedNpc", "0x1c 0x47",
	  TRUE, FALSE, TRUE, FALSE, 3,
	  { A_PE, A_I, A_T }, { "person", "gold", "otherwise" },
	  { FALSE, TRUE, TRUE } },
	{ LF_QUEST_OP_CLICKED_ITEM, "clicked-item",
	  "clicked item ITEM [say N]", "ClickedItem", "0x03",
	  TRUE, FALSE, TRUE, FALSE, 1,
	  { A_IT }, { "item" }, { FALSE } },
	{ LF_QUEST_OP_LEVEL_COMPLETED, "level-completed",
	  "level N completed", "LevelCompleted", "0x4d",
	  TRUE, FALSE, TRUE, FALSE, 1,
	  { A_I }, { "level" }, { FALSE } },
	{ LF_QUEST_OP_INJURED_FOE, "injured-foe",
	  "injured FOE [saying N]", "InjuredFoe", "0x15",
	  TRUE, FALSE, TRUE, FALSE, 1,
	  { A_FO }, { "foe" }, { FALSE } },
	{ LF_QUEST_OP_KILLED_FOE, "killed-foe",
	  "killed [N] FOE [saying N]", "KilledFoe", "0x02",
	  TRUE, FALSE, TRUE, FALSE, 2,
	  { A_FO, A_I }, { "foe", "count" }, { FALSE, FALSE } },
	{ LF_QUEST_OP_TOTING_ITEM_AND_CLICKED_NPC, "toting-item-and-clicked-npc",
	  "toting ITEM and PERSON clicked [saying N]", "TotingItemAndClickedNpc", "0x01",
	  TRUE, FALSE, TRUE, FALSE, 2,
	  { A_IT, A_PE }, { "item", "person" }, { FALSE, FALSE } },
	{ LF_QUEST_OP_DAILY_FROM, "daily-from",
	  "daily from HH:MM to HH:MM", "DailyFrom", "0x1f",
	  TRUE, TRUE, TRUE, FALSE, 2,
	  { A_I, A_I }, { "from-minute", "to-minute" }, { FALSE, FALSE } },
	{ LF_QUEST_OP_DROPPED_ITEM_AT_PLACE, "dropped-item-at-place",
	  "dropped ITEM at PLACE [saying N]", "DroppedItemAtPlace", "0x05",
	  TRUE, TRUE, TRUE, FALSE, 2,
	  { A_IT, A_PL }, { "item", "place" }, { FALSE, FALSE } },
	{ LF_QUEST_OP_SEASON, "season",
	  "season fall|summer|spring|winter", "Season", NULL,
	  TRUE, TRUE, TRUE, FALSE, 2,
	  { A_I, A_S }, { "season", "season-name" }, { FALSE, TRUE } },
	{ LF_QUEST_OP_WEATHER, "weather",
	  "weather sunny|cloudy|overcast|fog|rain|thunder|snow", "Weather", NULL,
	  TRUE, TRUE, TRUE, FALSE, 2,
	  { A_I, A_S }, { "weather", "weather-name" }, { FALSE, TRUE } },
	{ LF_QUEST_OP_CLIMATE, "climate",
	  "climate CLIMATE / climate base BASE", "Climate", NULL,
	  TRUE, TRUE, TRUE, FALSE, 3,
	  { A_I, A_I, A_S }, { "climate", "base", "climate-name" },
	  { FALSE, FALSE, TRUE } },
	{ LF_QUEST_OP_CLICKED_FOE, "clicked-foe",
	  "clicked foe FOE [say N] / ... and at least N gold otherwise do TASK",
	  "ClickedFoe", NULL,
	  TRUE, FALSE, TRUE, FALSE, 3,
	  { A_FO, A_I, A_T }, { "foe", "gold", "otherwise" },
	  { FALSE, TRUE, TRUE } },

	/* actions */
	{ LF_QUEST_OP_END_QUEST, "end-quest",
	  "end quest [saying N]", "EndQuest", "0x06",
	  FALSE, FALSE, FALSE, FALSE, 0,
	  { A_N }, { NULL }, { FALSE } },
	{ LF_QUEST_OP_PROMPT, "prompt",
	  "prompt N yes TASK no TASK", "Prompt", "0x1d",
	  FALSE, FALSE, FALSE, FALSE, 2,
	  { A_T, A_T }, { "yes", "no" }, { FALSE, FALSE } },
	{ LF_QUEST_OP_PROMPT_MULTI, "prompt-multi",
	  "promptmulti N B TASK B TASK [B TASK [B TASK]]", "PromptMulti", NULL,
	  FALSE, FALSE, FALSE, FALSE, 8,
	  { A_I, A_T, A_I, A_T, A_I, A_T, A_I, A_T },
	  { "button-1", "task-1", "button-2", "task-2",
	    "button-3", "task-3", "button-4", "task-4" },
	  { FALSE, FALSE, FALSE, FALSE, TRUE, TRUE, TRUE, TRUE } },
	{ LF_QUEST_OP_SAY, "say",
	  "say N", "Say", "0x33",
	  FALSE, FALSE, FALSE, FALSE, 0,
	  { A_N }, { NULL }, { FALSE } },
	{ LF_QUEST_OP_PLAY_SOUND, "play-sound",
	  "play sound SOUND every N minutes N times", "PlaySound", "0x54",
	  FALSE, FALSE, TRUE, FALSE, 4,
	  { A_I, A_I, A_I, A_S }, { "sound", "minutes", "count", "sound-name" },
	  { FALSE, FALSE, FALSE, TRUE } },
	{ LF_QUEST_OP_PLAY_SOUND_ONCE, "play-sound-once",
	  "(classic 0x3c)", NULL, "0x3c",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_I }, { "sound" }, { FALSE } },
	{ LF_QUEST_OP_START_TASK, "start-task",
	  "start task TASK / setvar TASK", "StartTask", "0x23",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_T }, { "task" }, { FALSE } },
	{ LF_QUEST_OP_CLEAR_TASK, "clear-task",
	  "clear TASK...", "ClearTask", "0x07",
	  FALSE, FALSE, TRUE, TRUE, 1,
	  { A_T }, { "task" }, { FALSE } },
	{ LF_QUEST_OP_UNSET_TASK, "unset-task",
	  "unset TASK...", "UnsetTask", NULL,
	  FALSE, FALSE, TRUE, TRUE, 1,
	  { A_T }, { "task" }, { FALSE } },
	{ LF_QUEST_OP_PICK_ONE_OF, "pick-one-of",
	  "pick one of TASK...", "PickOneOf", "0x22",
	  FALSE, FALSE, TRUE, TRUE, 1,
	  { A_T }, { "task" }, { FALSE } },
	{ LF_QUEST_OP_LOG_MESSAGE, "log-message",
	  "log N step N", "LogMessage", "0x17",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_I }, { "step" }, { FALSE } },
	{ LF_QUEST_OP_REMOVE_LOG_MESSAGE, "remove-log-message",
	  "remove log step N", "RemoveLogMessage", "0x18",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_I }, { "step" }, { FALSE } },
	{ LF_QUEST_OP_JOURNAL_NOTE, "journal-note",
	  "journal note N", "JournalNote", NULL,
	  FALSE, FALSE, FALSE, FALSE, 0,
	  { A_N }, { NULL }, { FALSE } },
	{ LF_QUEST_OP_PLAY_VIDEO, "play-video",
	  "play video N", "PlayVideo", "0x32",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_I }, { "video" }, { FALSE } },
	{ LF_QUEST_OP_PC_AT, "pc-at",
	  "pc at PLACE|any TYPE set|do TASK [saying N]", "PcAt", "0x2b",
	  FALSE, FALSE, TRUE, FALSE, 6,
	  { A_PL, A_T, A_I, A_I, A_I, A_I },
	  { "place", "task", "do", "type-p1", "type-p2", "type-p3" },
	  { TRUE, FALSE, FALSE, FALSE, FALSE, FALSE } },
	{ LF_QUEST_OP_CREATE_NPC_AT, "create-npc-at",
	  "create npc at PLACE", "CreateNpcAt", "0x51",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_PL }, { "place" }, { FALSE } },
	{ LF_QUEST_OP_CREATE_NPC, "create-npc",
	  "create npc PERSON", "CreateNpc", "0x51",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_PE }, { "person" }, { FALSE } },
	{ LF_QUEST_OP_PLACE_NPC, "place-npc",
	  "place npc PERSON at PLACE [marker N]", "PlaceNpc", "0x1e",
	  FALSE, FALSE, TRUE, FALSE, 3,
	  { A_PE, A_PL, A_I }, { "person", "place", "marker" },
	  { FALSE, FALSE, FALSE } },
	{ LF_QUEST_OP_PLACE_ITEM, "place-item",
	  "place item ITEM at PLACE [marker N|questmarker N|anymarker]", "PlaceItem", "0x00",
	  FALSE, FALSE, TRUE, FALSE, 4,
	  { A_IT, A_PL, A_I, A_I }, { "item", "place", "marker", "marker-preference" },
	  { FALSE, FALSE, FALSE, FALSE } },
	{ LF_QUEST_OP_PLACE_FOE, "place-foe",
	  "place foe FOE at PLACE [marker N]", "PlaceFoe", "0x16",
	  FALSE, FALSE, TRUE, FALSE, 3,
	  { A_FO, A_PL, A_I }, { "foe", "place", "marker" },
	  { FALSE, FALSE, FALSE } },
	{ LF_QUEST_OP_PLACE_UNKNOWN, "place-unknown",
	  "(classic 0x11)", NULL, "0x11",
	  FALSE, FALSE, TRUE, FALSE, 3,
	  { A_PL, A_I, A_I }, { "place", "value", "minutes" },
	  { FALSE, FALSE, FALSE } },
	{ LF_QUEST_OP_GIVE_PC, "give-pc",
	  "give pc ITEM [notify N|silently] / give pc nothing", "GivePc", "0x04 0x4c",
	  FALSE, FALSE, FALSE, FALSE, 2,
	  { A_IT, A_I }, { "item", "mode" }, { TRUE, FALSE } },
	{ LF_QUEST_OP_GIVE_ITEM, "give-item",
	  "give item ITEM to RESOURCE", "GiveItem", "0x27",
	  FALSE, FALSE, TRUE, FALSE, 2,
	  { A_IT, A_R }, { "item", "target" }, { FALSE, FALSE } },
	{ LF_QUEST_OP_GET_ITEM, "get-item",
	  "get item ITEM [saying N]", "GetItem", "0x1a",
	  FALSE, FALSE, TRUE, FALSE, 2,
	  { A_IT, A_PE }, { "item", "person" }, { FALSE, TRUE } },
	{ LF_QUEST_OP_TAKE_ITEM, "take-item",
	  "take ITEM from pc [saying N]", "TakeItem", "0x24",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_IT }, { "item" }, { FALSE } },
	{ LF_QUEST_OP_START_TIMER, "start-timer",
	  "start timer CLOCK", "StartStopTimer", "0x0c",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_CL }, { "clock" }, { FALSE } },
	{ LF_QUEST_OP_STOP_TIMER, "stop-timer",
	  "stop timer CLOCK", "StartStopTimer", "0x0d",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_CL }, { "clock" }, { FALSE } },
	{ LF_QUEST_OP_CREATE_FOE, "create-foe",
	  "create foe FOE every N minutes N times|indefinitely with N% success / send FOE ...",
	  "CreateFoe", "0x09 0x57",
	  FALSE, FALSE, TRUE, FALSE, 5,
	  { A_FO, A_I, A_I, A_I, A_I }, { "foe", "minutes", "count", "percent", "send" },
	  { FALSE, FALSE, FALSE, FALSE, FALSE } },
	{ LF_QUEST_OP_HIDE_NPC, "hide-npc",
	  "hide npc PERSON", "HideNpc", "0x2e",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_PE }, { "person" }, { FALSE } },
	{ LF_QUEST_OP_RESTORE_NPC, "restore-npc",
	  "restore npc PERSON", "RestoreNpc", "0x30",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_PE }, { "person" }, { FALSE } },
	{ LF_QUEST_OP_DESTROY_NPC, "destroy-npc",
	  "destroy npc PERSON", "DestroyNpc", "0x2c",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_PE }, { "person" }, { FALSE } },
	{ LF_QUEST_OP_MUTE_NPC, "mute-npc",
	  "mute npc PERSON", "MuteNpc", "0x52",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_PE }, { "person" }, { FALSE } },
	{ LF_QUEST_OP_ADD_AS_QUESTOR, "add-as-questor",
	  "add PERSON as questor", "AddAsQuestor", "0x55",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_PE }, { "person" }, { FALSE } },
	{ LF_QUEST_OP_DROP_AS_QUESTOR, "drop-as-questor",
	  "drop PERSON as questor", "DropAsQuestor", "0x56",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_PE }, { "person" }, { FALSE } },
	{ LF_QUEST_OP_ADD_FACE, "add-face",
	  "add PERSON face [saying N] / add foe FOE face", "AddFace", "0x37 0x3f",
	  FALSE, FALSE, FALSE, FALSE, 1,
	  { A_R }, { "target" }, { FALSE } },
	{ LF_QUEST_OP_DROP_FACE, "drop-face",
	  "drop PERSON face / drop foe FOE face", "DropFace", "0x38 0x40",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_R }, { "target" }, { FALSE } },
	{ LF_QUEST_OP_START_QUEST, "start-quest",
	  "start quest N N / start quest NAME", "StartQuest", "0x08",
	  FALSE, FALSE, FALSE, FALSE, 3,
	  { A_I, A_I, A_S }, { "index-1", "index-2", "quest" },
	  { FALSE, FALSE, TRUE } },
	{ LF_QUEST_OP_RUN_QUEST, "run-quest",
	  "run quest NAME then TASK or TASK", "RunQuest", NULL,
	  FALSE, FALSE, FALSE, FALSE, 3,
	  { A_S, A_T, A_T }, { "quest", "success", "failure" },
	  { FALSE, FALSE, FALSE } },
	{ LF_QUEST_OP_CHANGE_REPUTE_WITH, "change-repute-with",
	  "change repute with PERSON by +|-N", "ChangeReputeWith", "0x3d",
	  FALSE, FALSE, FALSE, FALSE, 2,
	  { A_PE, A_I }, { "person", "amount" }, { FALSE, FALSE } },
	{ LF_QUEST_OP_REPUTE_EXCEEDS_DO, "repute-exceeds-do",
	  "repute with PERSON exceeds N do TASK", "ReputeExceedsDo", "0x25",
	  FALSE, FALSE, TRUE, FALSE, 3,
	  { A_PE, A_I, A_T }, { "person", "minimum", "task" },
	  { FALSE, FALSE, FALSE } },
	{ LF_QUEST_OP_REVEAL_LOCATION, "reveal-location",
	  "reveal PLACE [readmap]", "RevealLocation", "0x13 0x1b",
	  FALSE, FALSE, TRUE, FALSE, 4,
	  { A_PL, A_I, A_I, A_I }, { "place", "read-map", "region", "location" },
	  { FALSE, FALSE, FALSE, FALSE } },
	{ LF_QUEST_OP_RESTRAIN_FOE, "restrain-foe",
	  "restrain foe FOE", "RestrainFoe", "0x44",
	  FALSE, FALSE, TRUE, FALSE, 2,
	  { A_FO, A_T }, { "foe", "state" }, { FALSE, TRUE } },
	{ LF_QUEST_OP_UNRESTRAIN_FOE, "unrestrain-foe",
	  "unrestrain foe FOE", "UnrestrainFoe", NULL,
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_FO }, { "foe" }, { FALSE } },
	{ LF_QUEST_OP_MAKE_PERMANENT, "make-permanent",
	  "make ITEM permanent", "MakePermanent", "0x36",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_IT }, { "item" }, { FALSE } },
	{ LF_QUEST_OP_HAVE_ITEM, "have-item",
	  "have ITEM set TASK", "HaveItem", "0x46",
	  FALSE, FALSE, TRUE, FALSE, 2,
	  { A_IT, A_T }, { "item", "task" }, { FALSE, FALSE } },
	{ LF_QUEST_OP_ITEM_USED_DO, "item-used-do",
	  "ITEM used [saying N] do TASK", "ItemUsedDo", "0x39",
	  FALSE, FALSE, TRUE, FALSE, 2,
	  { A_IT, A_T }, { "item", "task" }, { FALSE, FALSE } },
	{ LF_QUEST_OP_TELEPORT_PC, "teleport-pc",
	  "teleport pc to PLACE / transfer pc inside PLACE marker N", "TeleportPc", "0x53",
	  FALSE, FALSE, TRUE, FALSE, 3,
	  { A_PL, A_I, A_I }, { "place", "marker", "transfer" },
	  { FALSE, FALSE, FALSE } },
	{ LF_QUEST_OP_DIALOG_LINK, "dialog-link",
	  "dialog link for [location PLACE] [person PERSON] [item ITEM]", "DialogLink", "0x0b",
	  FALSE, FALSE, TRUE, FALSE, 3,
	  { A_PL, A_PE, A_IT }, { "place", "person", "item" },
	  { TRUE, TRUE, TRUE } },
	{ LF_QUEST_OP_ADD_DIALOG, "add-dialog",
	  "add dialog for [location PLACE] [person PERSON] [item ITEM]", "AddDialog", "0x0a",
	  FALSE, FALSE, TRUE, FALSE, 3,
	  { A_PL, A_PE, A_IT }, { "place", "person", "item" },
	  { TRUE, TRUE, TRUE } },
	{ LF_QUEST_OP_RUMOR_MILL, "rumor-mill",
	  "rumor mill N", "RumorMill", "0x26",
	  FALSE, FALSE, TRUE, FALSE, 0,
	  { A_N }, { NULL }, { FALSE } },
	{ LF_QUEST_OP_MAKE_PC_DISEASED, "make-pc-diseased",
	  "make pc ill with DISEASE", "MakePcDiseased", "0x48",
	  FALSE, FALSE, TRUE, FALSE, 2,
	  { A_I, A_S }, { "disease", "disease-name" }, { FALSE, TRUE } },
	{ LF_QUEST_OP_CURE_PC_DISEASE, "cure-pc-disease",
	  "cure DISEASE / cure vampirism / cure lycanthropy", "CurePcDisease", "0x31 0x3a 0x3b",
	  FALSE, FALSE, TRUE, FALSE, 3,
	  { A_I, A_I, A_S }, { "kind", "disease", "disease-name" },
	  { FALSE, FALSE, TRUE } },
	{ LF_QUEST_OP_CAST_SPELL_DO, "cast-spell-do",
	  "cast SPELL spell do TASK", "CastSpellDo", "0x49",
	  FALSE, FALSE, TRUE, FALSE, 3,
	  { A_I, A_T, A_S }, { "spell", "task", "spell-name" },
	  { FALSE, FALSE, TRUE } },
	{ LF_QUEST_OP_CAST_EFFECT_DO, "cast-effect-do",
	  "cast EFFECT effect do TASK", "CastEffectDo", NULL,
	  FALSE, FALSE, TRUE, FALSE, 2,
	  { A_S, A_T }, { "effect", "task" }, { FALSE, FALSE } },
	{ LF_QUEST_OP_CAST_SPELL_ON_FOE, "cast-spell-on-foe",
	  "cast SPELL spell on FOE / cast SPELL custom spell on FOE", "CastSpellOnFoe", "0x45",
	  FALSE, FALSE, TRUE, FALSE, 4,
	  { A_FO, A_I, A_S, A_I }, { "foe", "spell", "spell-name", "custom" },
	  { FALSE, FALSE, TRUE, FALSE } },
	{ LF_QUEST_OP_REMOVE_FOE, "remove-foe",
	  "remove foe FOE", "RemoveFoe", NULL,
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_FO }, { "foe" }, { FALSE } },
	{ LF_QUEST_OP_KILL_FOE, "kill-foe",
	  "kill foe FOE", "KillFoe", NULL,
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_FO }, { "foe" }, { FALSE } },
	{ LF_QUEST_OP_LEGAL_REPUTE, "legal-repute",
	  "legal repute N", "LegalRepute", "0x41",
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_I }, { "amount" }, { FALSE } },
	{ LF_QUEST_OP_WORLD_UPDATE, "world-update",
	  "worldupdate ...", "WorldUpdate", NULL,
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_S }, { "update" }, { FALSE } },
	{ LF_QUEST_OP_ENEMIES, "enemies",
	  "enemies makehostile|clear", "Enemies", NULL,
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_I }, { "clear" }, { FALSE } },
	{ LF_QUEST_OP_PAY_MONEY, "pay-money",
	  "pay N money|gold do TASK otherwise do TASK", "PayMoney", NULL,
	  FALSE, FALSE, TRUE, FALSE, 4,
	  { A_I, A_I, A_T, A_T }, { "amount", "gold-only", "paid", "not-paid" },
	  { FALSE, FALSE, FALSE, FALSE } },
	{ LF_QUEST_OP_CHANGE_FOE_INFIGHTING, "change-foe-infighting",
	  "change foe FOE infighting true|false", "ChangeFoeInfighting", NULL,
	  FALSE, FALSE, TRUE, FALSE, 2,
	  { A_FO, A_I }, { "foe", "attackable" }, { FALSE, FALSE } },
	{ LF_QUEST_OP_CHANGE_FOE_TEAM, "change-foe-team",
	  "change foe FOE team N|NAME", "ChangeFoeTeam", NULL,
	  FALSE, FALSE, TRUE, FALSE, 3,
	  { A_FO, A_I, A_S }, { "foe", "team", "team-name" },
	  { FALSE, FALSE, TRUE } },
	{ LF_QUEST_OP_PLAY_SONG, "play-song",
	  "play song SONG", "PlaySong", NULL,
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_S }, { "song" }, { FALSE } },
	{ LF_QUEST_OP_SET_PLAYER_CRIME, "set-player-crime",
	  "setplayercrime CRIME", "SetPlayerCrime", NULL,
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_S }, { "crime" }, { FALSE } },
	{ LF_QUEST_OP_SPAWN_CITY_GUARDS, "spawn-city-guards",
	  "spawncityguards [immediate]", "SpawnCityGuards", NULL,
	  FALSE, FALSE, TRUE, FALSE, 1,
	  { A_I }, { "immediate" }, { FALSE } },
	{ LF_QUEST_OP_TRAIN_PC, "train-pc",
	  "train pc SKILL", "TrainPc", NULL,
	  FALSE, FALSE, FALSE, FALSE, 2,
	  { A_I, A_S }, { "skill", "skill-name" }, { FALSE, TRUE } }
};

G_STATIC_ASSERT(G_N_ELEMENTS(op_table) == LF_QUEST_OP_COUNT);

#undef A_N
#undef A_T
#undef A_PL
#undef A_PE
#undef A_IT
#undef A_FO
#undef A_CL
#undef A_I
#undef A_S
#undef A_R

/* --- LfQuestOpInfo boxed type --- */

G_DEFINE_BOXED_TYPE(LfQuestOpInfo, lf_quest_op_info,
	lf_quest_op_info_copy, lf_quest_op_info_free)

/* plain copy: every string in a row is static */
LfQuestOpInfo *
lf_quest_op_info_copy(const LfQuestOpInfo *info)
{
	g_return_val_if_fail(info != NULL, NULL);

	return (LfQuestOpInfo *)g_memdup2(info, sizeof(LfQuestOpInfo));
}

void
lf_quest_op_info_free(LfQuestOpInfo *info)
{
	g_free(info);
}

/* rows are in enum order, so the opcode indexes the table */
const LfQuestOpInfo *
lf_quest_op_get_info(LfQuestOp op)
{
	if ((guint)op >= (guint)LF_QUEST_OP_COUNT)
		return NULL;
	return &op_table[op];
}

const gchar *
lf_quest_op_get_name(LfQuestOp op)
{
	const LfQuestOpInfo *info;

	info = lf_quest_op_get_info(op);
	return info != NULL ? info->name : NULL;
}

gboolean
lf_quest_op_from_name(
	const gchar *name,
	LfQuestOp   *op
){
	guint i;

	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(op != NULL, FALSE);

	for (i = 0; i < G_N_ELEMENTS(op_table); i++) {
		if (g_strcmp0(op_table[i].name, name) == 0) {
			*op = op_table[i].op;
			return TRUE;
		}
	}
	return FALSE;
}

/* --- source modes --- */

/*
 * The option is spelled "qbn+dfu-override"; the enum nick cannot hold
 * '+' (typelib names), so both spellings are accepted.
 */
gboolean
lf_quest_source_mode_parse(
	const gchar       *text,
	LfQuestSourceMode *mode
){
	gint value;

	g_return_val_if_fail(mode != NULL, FALSE);

	if (text == NULL)
		return FALSE;
	if (g_ascii_strcasecmp(text, "qbn+dfu-override") == 0) {
		*mode = LF_QUEST_SOURCE_MODE_QBN_DFU_OVERRIDE;
		return TRUE;
	}
	if (!lf_enum_from_nick(LF_TYPE_QUEST_SOURCE_MODE, text, &value))
		return FALSE;
	*mode = (LfQuestSourceMode)value;
	return TRUE;
}

/* --- symbols --- */

/*
 * Strips the decoration both formats put around symbols.  Daggerfall
 * Unity writes "_name_" in declarations and actions, "=name_" and
 * "__name_" ... in messages, "#name" for bindings; the classic hash
 * ignores the same characters, so the bare name hashes like the
 * record.
 */
gchar *
lf_quest_symbol_strip(const gchar *symbol)
{
	const gchar *start;
	const gchar *end;

	g_return_val_if_fail(symbol != NULL, NULL);

	start = symbol;
	while (*start == '_' || *start == '=' || *start == '#')
		start++;
	end = start + strlen(start);
	while (end > start && end[-1] == '_')
		end--;
	return g_strndup(start, (gsize)(end - start));
}

guint32
lf_quest_symbol_hash(const gchar *symbol)
{
	g_autofree gchar *bare = NULL;

	g_return_val_if_fail(symbol != NULL, 0);

	bare = lf_quest_symbol_strip(symbol);
	return lf_qbn_hash_symbol(bare);
}

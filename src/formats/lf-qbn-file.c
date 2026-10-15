/*
 * lf-qbn-file.c - Daggerfall compiled quest logic (*.QBN) reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Layout (all little-endian, documented in docs/formats/qbn.org):
 *
 *   header (60 bytes)
 *     0  u8[15]   reserved (quest/faction/resource ids, all 0)
 *     15 u8       non-zero: a debug symbol table follows the sections
 *     16 u16[10]  record count of sections 0-9
 *     36 u16[11]  file offset of sections 0-10
 *     58 u16      reserved (0)
 *
 *   sections: fixed-size records at the offsets the header names; the
 *   compiler lays them out as items, places, persons, clocks, states,
 *   foes, actions, but the reader trusts only the offsets.  Sections
 *   1, 2 and 5 are never used and have no known record size.
 *
 *   symbol table (section 10, optional): 27-byte records terminated by
 *   one whose name is empty.
 *
 * Field meanings were established by pairing every shipped QBN with
 * the Template-decompiled script Daggerfall Unity ships for it and by
 * the UESP format notes (Dave Humphrey's "Quest File Hacking Results",
 * "Quest hacking guide", "Quest pseudo-codes").  The opcode table
 * below maps each opcode to the script keyword and the Daggerfall
 * Unity action class (MIT) implementing it; no code is ported.
 *
 * Errors: anything that prevents decoding (truncation, a section past
 * the end of the file, overlapping sections, a used "unused" section,
 * more than five arguments, an unterminated symbol table) fails with
 * LF_ERROR_INVALID_DATA.  Anything decodable but outside the
 * documented layout becomes an anomaly string so tools can report it.
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <stdlib.h>
#include <string.h>

#define QBN_SECTION_COUNT     (10)   /* sections with a record count */
#define QBN_OFFSET_COUNT      (11)   /* sections with an offset */
#define QBN_ITEM_SIZE         (19)
#define QBN_PERSON_SIZE       (20)
#define QBN_PLACE_SIZE        (24)
#define QBN_CLOCK_SIZE        (33)
#define QBN_FOE_SIZE          (14)
#define QBN_ACTION_SIZE       (87)
#define QBN_STATE_SIZE        (8)
#define QBN_SYMBOL_SIZE       (27)
#define QBN_SYMBOL_NAME_SIZE  (20)
#define QBN_ARG_SIZE          (15)
#define QBN_REF_RECORD_NONE   (0xff)
#define QBN_REF_RECORD_END    (0xfe)

G_DEFINE_ENUM_TYPE(LfQbnSection, lf_qbn_section,
	G_DEFINE_ENUM_VALUE(LF_QBN_SECTION_ITEM, "item"),
	G_DEFINE_ENUM_VALUE(LF_QBN_SECTION_UNUSED_1, "unused-1"),
	G_DEFINE_ENUM_VALUE(LF_QBN_SECTION_UNUSED_2, "unused-2"),
	G_DEFINE_ENUM_VALUE(LF_QBN_SECTION_PERSON, "person"),
	G_DEFINE_ENUM_VALUE(LF_QBN_SECTION_PLACE, "place"),
	G_DEFINE_ENUM_VALUE(LF_QBN_SECTION_UNUSED_5, "unused-5"),
	G_DEFINE_ENUM_VALUE(LF_QBN_SECTION_CLOCK, "clock"),
	G_DEFINE_ENUM_VALUE(LF_QBN_SECTION_FOE, "foe"),
	G_DEFINE_ENUM_VALUE(LF_QBN_SECTION_ACTION, "action"),
	G_DEFINE_ENUM_VALUE(LF_QBN_SECTION_STATE, "state"),
	G_DEFINE_ENUM_VALUE(LF_QBN_SECTION_SYMBOL, "symbol"))

G_DEFINE_ENUM_TYPE(LfQbnArgKind, lf_qbn_arg_kind,
	G_DEFINE_ENUM_VALUE(LF_QBN_ARG_INVALID, "invalid"),
	G_DEFINE_ENUM_VALUE(LF_QBN_ARG_ITEM, "item"),
	G_DEFINE_ENUM_VALUE(LF_QBN_ARG_PERSON, "person"),
	G_DEFINE_ENUM_VALUE(LF_QBN_ARG_PLACE, "place"),
	G_DEFINE_ENUM_VALUE(LF_QBN_ARG_CLOCK, "clock"),
	G_DEFINE_ENUM_VALUE(LF_QBN_ARG_FOE, "foe"),
	G_DEFINE_ENUM_VALUE(LF_QBN_ARG_STATE, "state"),
	G_DEFINE_ENUM_VALUE(LF_QBN_ARG_CONSTANT, "constant"))

G_DEFINE_ENUM_TYPE(LfQbnOpcode, lf_qbn_opcode,
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_PLACE_ITEM, "place-item"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_TOTING_ITEM_AND_CLICKED_NPC, "toting-item-and-clicked-npc"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_KILLED_FOE, "killed-foe"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_CLICKED_ITEM, "clicked-item"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_GIVE_PC, "give-pc"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_DROPPED_ITEM_AT_PLACE, "dropped-item-at-place"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_END_QUEST, "end-quest"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_CLEAR, "clear"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_START_QUEST, "start-quest"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_CREATE_FOE, "create-foe"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_ADD_DIALOG, "add-dialog"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_DIALOG_LINK, "dialog-link"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_START_TIMER, "start-timer"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_STOP_TIMER, "stop-timer"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_PLACE_UNKNOWN, "place-unknown"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_REVEAL, "reveal"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_INJURED_FOE, "injured-foe"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_PLACE_FOE, "place-foe"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_LOG, "log"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_REMOVE_LOG_STEP, "remove-log-step"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_GET_ITEM, "get-item"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_REVEAL_LOCATION, "reveal-location"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_CLICKED_NPC, "clicked-npc"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_PROMPT, "prompt"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_PLACE_NPC, "place-npc"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_DAILY_FROM, "daily-from"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_PICK_ONE_OF, "pick-one-of"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_START_TASK, "start-task"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_TAKE_ITEM, "take-item"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_REPUTE_EXCEEDS, "repute-exceeds"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_RUMOR_MILL, "rumor-mill"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_GIVE_ITEM_TO_FOE, "give-item-to-foe"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_PC_AT, "pc-at"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_DESTROY_NPC, "destroy-npc"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_HIDE_NPC, "hide-npc"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_RESTORE_NPC, "restore-npc"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_CURE_DISEASE, "cure-disease"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_PLAY_VIDEO, "play-video"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_SAY, "say"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_WHEN_AND, "when-and"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_WHEN_OR, "when-or"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_MAKE_PERMANENT, "make-permanent"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_ADD_FACE, "add-face"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_DROP_FACE, "drop-face"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_ITEM_USED_DO, "item-used-do"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_CURE_VAMPIRISM, "cure-vampirism"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_CURE_LYCANTHROPY, "cure-lycanthropy"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_PLAY_SOUND_ONCE, "play-sound-once"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_CHANGE_REPUTE, "change-repute"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_ADD_FOE_FACE, "add-foe-face"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_DROP_FOE_FACE, "drop-foe-face"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_LEGAL_REPUTE, "legal-repute"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_RESTRAIN_FOE, "restrain-foe"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_CAST_SPELL_ON_FOE, "cast-spell-on-foe"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_HAVE_ITEM, "have-item"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_CLICKED_NPC_GOLD, "clicked-npc-gold"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_MAKE_PC_ILL, "make-pc-ill"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_CAST_SPELL_DO, "cast-spell-do"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_GIVE_PC_NOTIFY, "give-pc-notify"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_LEVEL_COMPLETED, "level-completed"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_WHEN_NPC_AVAILABLE, "when-npc-available"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_WHEN_REPUTE_WITH, "when-repute-with"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_CREATE_NPC, "create-npc"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_MUTE_NPC, "mute-npc"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_TRANSFER_PC, "transfer-pc"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_PLAY_SOUND, "play-sound"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_ADD_AS_QUESTOR, "add-as-questor"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_DROP_AS_QUESTOR, "drop-as-questor"),
	G_DEFINE_ENUM_VALUE(LF_QBN_OP_SEND_FOE, "send-foe"))

/* --- opcode table --- */

/*
 * OpcodeEntry:
 * One row of the opcode table.  @signature has one letter per argument
 * slot: S state, I item, P person, L place, C clock, F foe, K
 * constant.  Every row was checked against all 5655 action records of
 * the shipped quests (zero kind mismatches) and against the
 * Template-decompiled scripts.
 */
typedef struct {
	guint         opcode;
	const gchar  *name;
	const gchar  *keyword;
	const gchar  *dfu_action;
	gboolean      understood;
	guint         min_args;
	const gchar  *signature;
	const gchar  *roles[5];
} OpcodeEntry;

static const OpcodeEntry opcode_table[] = {
	{ 0x00, "place-item", "place item ITEM at PLACE", "PlaceItem", TRUE, 3, "SIL",
	  { "task", "item", "place", NULL, NULL } },
	{ 0x01, "toting-item-and-clicked-npc", "toting ITEM and PERSON clicked",
	  "TotingItemAndClickedNpc", TRUE, 3, "SIP",
	  { "task", "item", "person", NULL, NULL } },
	{ 0x02, "killed-foe", "killed N FOE", "KilledFoe", TRUE, 3, "SFK",
	  { "task", "foe", "count", NULL, NULL } },
	{ 0x03, "clicked-item", "clicked item ITEM", "ClickedItem", TRUE, 2, "SI",
	  { "task", "item", NULL, NULL, NULL } },
	{ 0x04, "give-pc", "give pc ITEM", "GivePc", TRUE, 5, "SIIII",
	  { "task", "item", "item", "item", "item" } },
	{ 0x05, "dropped-item-at-place", "dropped ITEM at PLACE", "DroppedItemAtPlace",
	  TRUE, 3, "SIL", { "task", "item", "place", NULL, NULL } },
	{ 0x06, "end-quest", "end quest", "EndQuest", TRUE, 1, "S",
	  { "task", NULL, NULL, NULL, NULL } },
	{ 0x07, "clear", "clear STATE...", "ClearTask", TRUE, 2, "SSSSS",
	  { "task", "state", "state", "state", "state" } },
	{ 0x08, "start-quest", "start quest N N", "StartQuest", TRUE, 3, "SKK",
	  { "task", "quest", "quest", NULL, NULL } },
	{ 0x09, "create-foe", "create foe FOE every N minutes N times with N% success",
	  "CreateFoe", TRUE, 5, "SFKKK",
	  { "task", "foe", "minutes", "percent", "count" } },
	{ 0x0a, "add-dialog", "add dialog for location PLACE person PERSON item ITEM",
	  "AddDialog", TRUE, 4, "SLPI", { "task", "place", "person", "item", NULL } },
	{ 0x0b, "dialog-link", "dialog link for location PLACE person PERSON item ITEM",
	  "DialogLink", TRUE, 4, "SLPI", { "task", "place", "person", "item", NULL } },
	{ 0x0c, "start-timer", "start timer CLOCK", "StartStopTimer", TRUE, 2, "SC",
	  { "task", "clock", NULL, NULL, NULL } },
	{ 0x0d, "stop-timer", "stop timer CLOCK", "StartStopTimer", TRUE, 2, "SC",
	  { "task", "clock", NULL, NULL, NULL } },
	{ 0x11, "place-unknown", NULL, NULL, FALSE, 4, "SLKK",
	  { "task", "place", "value", "minutes", NULL } },
	{ 0x13, "reveal", "reveal PLACE", "RevealLocation", TRUE, 2, "SL",
	  { "task", "place", NULL, NULL, NULL } },
	{ 0x15, "injured-foe", "injured FOE", "InjuredFoe", TRUE, 2, "SF",
	  { "task", "foe", NULL, NULL, NULL } },
	{ 0x16, "place-foe", "place foe FOE at PLACE", "PlaceFoe", TRUE, 3, "SFL",
	  { "task", "foe", "place", NULL, NULL } },
	{ 0x17, "log", "log N step N", "LogMessage", TRUE, 3, "SKK",
	  { "task", "message", "step", NULL, NULL } },
	{ 0x18, "remove-log-step", "remove log step N", "RemoveLogMessage", TRUE, 2, "SK",
	  { "task", "step", NULL, NULL, NULL } },
	{ 0x1a, "get-item", "get item ITEM", "GetItem", TRUE, 3, "SIP",
	  { "task", "item", "person", NULL, NULL } },
	{ 0x1b, "reveal-location", "reveal PLACE in province N at N", "RevealLocation",
	  TRUE, 4, "SLKK", { "task", "place", "region", "location", NULL } },
	{ 0x1c, "clicked-npc", "clicked npc PERSON", "ClickedNpc", TRUE, 2, "SP",
	  { "task", "person", NULL, NULL, NULL } },
	{ 0x1d, "prompt", "prompt N yes TASK no TASK", "Prompt", TRUE, 4, "SSSK",
	  { "task", "yes", "no", "message", NULL } },
	{ 0x1e, "place-npc", "place npc PERSON at PLACE", "PlaceNpc", TRUE, 3, "SPL",
	  { "task", "person", "place", NULL, NULL } },
	{ 0x1f, "daily-from", "daily from HH:MM to HH:MM", "DailyFrom", TRUE, 3, "SKK",
	  { "task", "from", "to", NULL, NULL } },
	{ 0x22, "pick-one-of", "pick one of TASK...", "PickOneOf", TRUE, 5, "SSSSS",
	  { "task", "state", "state", "state", "state" } },
	{ 0x23, "start-task", "start task TASK", "StartTask", TRUE, 5, "SSSSS",
	  { "task", "state", "state", "state", "state" } },
	{ 0x24, "take-item", "take ITEM from pc", "TakeItem", TRUE, 2, "SI",
	  { "task", "item", NULL, NULL, NULL } },
	{ 0x25, "repute-exceeds", "repute with PERSON exceeds N do TASK", "ReputeExceedsDo",
	  TRUE, 4, "SSPK", { "task", "do", "person", "amount", NULL } },
	{ 0x26, "rumor-mill", "rumor mill N", "RumorMill", TRUE, 2, "SK",
	  { "task", "message", NULL, NULL, NULL } },
	{ 0x27, "give-item-to-foe", "give item ITEM to FOE", "GiveItem", TRUE, 3, "SIF",
	  { "task", "item", "foe", NULL, NULL } },
	{ 0x2b, "pc-at", "pc at PLACE set TASK", "PcAt", TRUE, 3, "SSL",
	  { "task", "set", "place", NULL, NULL } },
	{ 0x2c, "destroy-npc", "destroy PERSON", "DestroyNpc", TRUE, 2, "SP",
	  { "task", "person", NULL, NULL, NULL } },
	{ 0x2e, "hide-npc", "hide npc PERSON", "HideNpc", TRUE, 2, "SP",
	  { "task", "person", NULL, NULL, NULL } },
	{ 0x30, "restore-npc", "restore PERSON", "RestoreNpc", TRUE, 2, "SP",
	  { "task", "person", NULL, NULL, NULL } },
	{ 0x31, "cure-disease", "cure DISEASE", "CurePcDisease", TRUE, 2, "SK",
	  { "task", "disease", NULL, NULL, NULL } },
	{ 0x32, "play-video", "play video N", "PlayVideo", TRUE, 2, "SK",
	  { "task", "video", NULL, NULL, NULL } },
	{ 0x33, "say", "say N", "Say", TRUE, 1, "S",
	  { "task", NULL, NULL, NULL, NULL } },
	{ 0x34, "when-and", "when TASK and [not] TASK...", "WhenTask", TRUE, 5, "SSSSS",
	  { "task", "state", "state", "state", "state" } },
	{ 0x35, "when-or", "when TASK or TASK...", "WhenTask", TRUE, 5, "SSSSS",
	  { "task", "state", "state", "state", "state" } },
	{ 0x36, "make-permanent", "make ITEM permanent", "MakePermanent", TRUE, 2, "SI",
	  { "task", "item", NULL, NULL, NULL } },
	{ 0x37, "add-face", "add PERSON face", "AddFace", TRUE, 2, "SP",
	  { "task", "person", NULL, NULL, NULL } },
	{ 0x38, "drop-face", "drop PERSON face", "DropFace", TRUE, 2, "SP",
	  { "task", "person", NULL, NULL, NULL } },
	{ 0x39, "item-used-do", "ITEM used do TASK", "ItemUsedDo", TRUE, 3, "SSI",
	  { "task", "do", "item", NULL, NULL } },
	{ 0x3a, "cure-vampirism", "cure vampirism", "CurePcDisease", TRUE, 1, "S",
	  { "task", NULL, NULL, NULL, NULL } },
	{ 0x3b, "cure-lycanthropy", "cure lycanthropy", "CurePcDisease", TRUE, 1, "S",
	  { "task", NULL, NULL, NULL, NULL } },
	{ 0x3c, "play-sound-once", NULL, NULL, TRUE, 2, "SK",
	  { "task", "sound", NULL, NULL, NULL } },
	{ 0x3d, "change-repute", "change repute with PERSON by N", "ChangeReputeWith",
	  TRUE, 3, "SPK", { "task", "person", "amount", NULL, NULL } },
	{ 0x3f, "add-foe-face", "add foe FOE face", "AddFace", TRUE, 2, "SF",
	  { "task", "foe", NULL, NULL, NULL } },
	{ 0x40, "drop-foe-face", "drop foe FOE face", "DropFace", TRUE, 2, "SF",
	  { "task", "foe", NULL, NULL, NULL } },
	{ 0x41, "legal-repute", "legal repute N", "LegalRepute", TRUE, 2, "SK",
	  { "task", "amount", NULL, NULL, NULL } },
	{ 0x44, "restrain-foe", "restrain foe FOE", "RestrainFoe", TRUE, 3, "SFS",
	  { "task", "foe", "state", NULL, NULL } },
	{ 0x45, "cast-spell-on-foe", "cast SPELL spell on FOE", "CastSpellOnFoe", TRUE, 3,
	  "SFK", { "task", "foe", "spell", NULL, NULL } },
	{ 0x46, "have-item", "have ITEM set TASK", "HaveItem", TRUE, 5, "SSIII",
	  { "task", "set", "item", "item", "item" } },
	{ 0x47, "clicked-npc-gold", "clicked PERSON and at least N gold otherwise do TASK",
	  "ClickedNpc", TRUE, 4, "SSKP", { "task", "otherwise", "gold", "person", NULL } },
	{ 0x48, "make-pc-ill", "make pc ill with DISEASE", "MakePcDiseased", TRUE, 2, "SK",
	  { "task", "disease", NULL, NULL, NULL } },
	{ 0x49, "cast-spell-do", "cast SPELL spell do TASK", "CastSpellDo", TRUE, 3, "SSK",
	  { "task", "do", "spell", NULL, NULL } },
	{ 0x4c, "give-pc-notify", "give pc ITEM notify N", "GivePc", TRUE, 2, "SI",
	  { "task", "item", NULL, NULL, NULL } },
	{ 0x4d, "level-completed", "level N completed", "LevelCompleted", TRUE, 2, "SK",
	  { "task", "level", NULL, NULL, NULL } },
	{ 0x4e, "when-npc-available", "when NPC is available", "WhenNpcIsAvailable", TRUE,
	  2, "SK", { "task", "npc", NULL, NULL, NULL } },
	{ 0x4f, "when-repute-with", "when repute with NPC is at least N", "WhenReputeWith",
	  TRUE, 3, "SKK", { "task", "npc", "amount", NULL, NULL } },
	{ 0x51, "create-npc", "create npc PERSON / create npc at PLACE", "CreateNpc", TRUE, 3, "SLP",
	  { "task", "place", "person", NULL, NULL } },
	{ 0x52, "mute-npc", "mute npc PERSON", "MuteNpc", TRUE, 2, "SP",
	  { "task", "person", NULL, NULL, NULL } },
	{ 0x53, "transfer-pc", "transfer pc inside PLACE marker N", "TeleportPc", TRUE, 4,
	  "SLKK", { "task", "place", "region", "location", NULL } },
	{ 0x54, "play-sound", "play sound SOUND every N minutes N times", "PlaySound", TRUE,
	  4, "SKKK", { "task", "sound", "minutes", "percent", NULL } },
	{ 0x55, "add-as-questor", "add PERSON as questor", "AddAsQuestor", TRUE, 2, "SP",
	  { "task", "person", NULL, NULL, NULL } },
	{ 0x56, "drop-as-questor", "drop PERSON as questor", "DropAsQuestor", TRUE, 2, "SP",
	  { "task", "person", NULL, NULL, NULL } },
	{ 0x57, "send-foe", "send FOE every N minutes N times with N% success", "CreateFoe",
	  TRUE, 5, "SFKKK", { "task", "foe", "minutes", "percent", "count" } }
};

/* binary search: the table is sorted by opcode */
static const OpcodeEntry *
find_opcode(guint opcode)
{
	gsize lo;
	gsize hi;

	lo = 0;
	hi = G_N_ELEMENTS(opcode_table);
	while (lo < hi) {
		gsize mid;

		mid = (lo + hi) / 2;
		if (opcode_table[mid].opcode == opcode)
			return &opcode_table[mid];
		if (opcode_table[mid].opcode < opcode)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}

/* signature letter -> argument kind */
static LfQbnArgKind
kind_from_letter(gchar letter)
{
	switch (letter) {
	case 'S': return LF_QBN_ARG_STATE;
	case 'I': return LF_QBN_ARG_ITEM;
	case 'P': return LF_QBN_ARG_PERSON;
	case 'L': return LF_QBN_ARG_PLACE;
	case 'C': return LF_QBN_ARG_CLOCK;
	case 'F': return LF_QBN_ARG_FOE;
	case 'K': return LF_QBN_ARG_CONSTANT;
	default: return LF_QBN_ARG_INVALID;
	}
}

G_DEFINE_BOXED_TYPE(LfQbnOpcodeInfo, lf_qbn_opcode_info,
                    lf_qbn_opcode_info_copy, lf_qbn_opcode_info_free)

LfQbnOpcodeInfo *
lf_qbn_opcode_info_copy(const LfQbnOpcodeInfo *info)
{
	g_return_val_if_fail(info != NULL, NULL);
	return (LfQbnOpcodeInfo *)g_memdup2(info, sizeof(LfQbnOpcodeInfo));
}

void
lf_qbn_opcode_info_free(LfQbnOpcodeInfo *info)
{
	g_free(info);
}

/*
 * lf_qbn_opcode_lookup:
 * Expands the table row: the signature string becomes the kinds array
 * and its length the maximum argument count.
 */
gboolean
lf_qbn_opcode_lookup(
	guint            opcode,
	LfQbnOpcodeInfo *info
){
	const OpcodeEntry *entry;
	guint i;

	g_return_val_if_fail(info != NULL, FALSE);

	memset(info, 0, sizeof(*info));
	entry = find_opcode(opcode);
	if (entry == NULL)
		return FALSE;

	info->opcode = entry->opcode;
	info->name = entry->name;
	info->keyword = entry->keyword;
	info->dfu_action = entry->dfu_action;
	info->understood = entry->understood;
	info->min_args = entry->min_args;
	info->max_args = (guint)strlen(entry->signature);
	for (i = 0; i < LF_QBN_MAX_ARGS; i++) {
		info->kinds[i] = i < info->max_args
			? kind_from_letter(entry->signature[i]) : LF_QBN_ARG_INVALID;
		info->roles[i] = entry->roles[i];
	}
	return TRUE;
}

const gchar *
lf_qbn_opcode_get_name(guint opcode)
{
	const OpcodeEntry *entry;

	entry = find_opcode(opcode);
	return entry != NULL ? entry->name : NULL;
}

/*
 * lf_qbn_hash_symbol:
 * Glen Wright's description of the classic hash (UESP quest FAQ,
 * appendix E): val = (val << 1) + c over the bare name.
 */
guint32
lf_qbn_hash_symbol(const gchar *name)
{
	const gchar *start;
	const gchar *end;
	guint32 hash;

	g_return_val_if_fail(name != NULL, 0);

	start = name;
	while (*start == '_' || *start == '=')
		start++;
	end = start + strlen(start);
	while (end > start && end[-1] == '_')
		end--;

	hash = 0;
	for (; start < end; start++)
		hash = (guint32)((hash << 1) + (guint32)(guint8)*start);
	return hash;
}

/* --- boxed records --- */

#define DEFINE_PLAIN_BOXED(TypeName, type_name)                          \
	G_DEFINE_BOXED_TYPE(TypeName, type_name, type_name##_copy, type_name##_free) \
	TypeName *                                                           \
	type_name##_copy(const TypeName *value)                              \
	{                                                                    \
		g_return_val_if_fail(value != NULL, NULL);                       \
		return (TypeName *)g_memdup2(value, sizeof(TypeName));           \
	}                                                                    \
	void                                                                 \
	type_name##_free(TypeName *value)                                    \
	{                                                                    \
		g_free(value);                                                   \
	}

DEFINE_PLAIN_BOXED(LfQbnArg, lf_qbn_arg)
DEFINE_PLAIN_BOXED(LfQbnAction, lf_qbn_action)
DEFINE_PLAIN_BOXED(LfQbnItem, lf_qbn_item)
DEFINE_PLAIN_BOXED(LfQbnPerson, lf_qbn_person)
DEFINE_PLAIN_BOXED(LfQbnPlace, lf_qbn_place)
DEFINE_PLAIN_BOXED(LfQbnClock, lf_qbn_clock)
DEFINE_PLAIN_BOXED(LfQbnFoe, lf_qbn_foe)
DEFINE_PLAIN_BOXED(LfQbnState, lf_qbn_state)

G_DEFINE_BOXED_TYPE(LfQbnSymbol, lf_qbn_symbol, lf_qbn_symbol_copy, lf_qbn_symbol_free)

LfQbnSymbol *
lf_qbn_symbol_copy(const LfQbnSymbol *symbol)
{
	LfQbnSymbol *copy;

	g_return_val_if_fail(symbol != NULL, NULL);

	copy = g_new0(LfQbnSymbol, 1);
	*copy = *symbol;
	copy->name = g_strdup(symbol->name);
	return copy;
}

void
lf_qbn_symbol_free(LfQbnSymbol *symbol)
{
	if (symbol == NULL)
		return;
	g_free(symbol->name);
	g_free(symbol);
}

/* --- the file --- */

struct _LfQbnFile {
	GObject     parent_instance;

	guint       counts[QBN_OFFSET_COUNT];   /* [10]: symbol entries */
	guint       offsets[QBN_OFFSET_COUNT];
	gsize       unparsed;

	GArray     *items;      /* LfQbnItem */
	GArray     *persons;    /* LfQbnPerson */
	GArray     *places;     /* LfQbnPlace */
	GArray     *clocks;     /* LfQbnClock */
	GArray     *foes;       /* LfQbnFoe */
	GArray     *states;     /* LfQbnState */
	GArray     *actions;    /* LfQbnAction */
	GPtrArray  *symbols;    /* LfQbnSymbol */
	GPtrArray  *anomalies;  /* gchar*, NULL-terminated */
};

G_DEFINE_FINAL_TYPE(LfQbnFile, lf_qbn_file, G_TYPE_OBJECT)

static void
lf_qbn_file_finalize(GObject *object)
{
	LfQbnFile *self;

	self = LF_QBN_FILE(object);
	g_array_unref(self->items);
	g_array_unref(self->persons);
	g_array_unref(self->places);
	g_array_unref(self->clocks);
	g_array_unref(self->foes);
	g_array_unref(self->states);
	g_array_unref(self->actions);
	g_ptr_array_unref(self->symbols);
	g_ptr_array_unref(self->anomalies);

	G_OBJECT_CLASS(lf_qbn_file_parent_class)->finalize(object);
}

static void
lf_qbn_file_class_init(LfQbnFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_qbn_file_finalize;
}

static void
lf_qbn_file_init(LfQbnFile *self)
{
	self->items = g_array_new(FALSE, TRUE, sizeof(LfQbnItem));
	self->persons = g_array_new(FALSE, TRUE, sizeof(LfQbnPerson));
	self->places = g_array_new(FALSE, TRUE, sizeof(LfQbnPlace));
	self->clocks = g_array_new(FALSE, TRUE, sizeof(LfQbnClock));
	self->foes = g_array_new(FALSE, TRUE, sizeof(LfQbnFoe));
	self->states = g_array_new(FALSE, TRUE, sizeof(LfQbnState));
	self->actions = g_array_new(FALSE, TRUE, sizeof(LfQbnAction));
	self->symbols = g_ptr_array_new_with_free_func((GDestroyNotify)lf_qbn_symbol_free);
	self->anomalies = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(self->anomalies, NULL);
}

/* appends a "category: detail" anomaly, keeping the NULL terminator */
static void
add_anomaly(
	LfQbnFile   *self,
	const gchar *category,
	const gchar *format,
	...
) G_GNUC_PRINTF(3, 4);

static void
add_anomaly(
	LfQbnFile   *self,
	const gchar *category,
	const gchar *format,
	...
){
	g_autofree gchar *detail = NULL;
	va_list args;

	va_start(args, format);
	detail = g_strdup_vprintf(format, args);
	va_end(args);

	g_ptr_array_index(self->anomalies, self->anomalies->len - 1) =
		g_strdup_printf("%s: %s", category, detail);
	g_ptr_array_add(self->anomalies, NULL);
}

/* record size of a section, 0 for the unused ones */
static gsize
section_record_size(guint section)
{
	switch (section) {
	case LF_QBN_SECTION_ITEM: return QBN_ITEM_SIZE;
	case LF_QBN_SECTION_PERSON: return QBN_PERSON_SIZE;
	case LF_QBN_SECTION_PLACE: return QBN_PLACE_SIZE;
	case LF_QBN_SECTION_CLOCK: return QBN_CLOCK_SIZE;
	case LF_QBN_SECTION_FOE: return QBN_FOE_SIZE;
	case LF_QBN_SECTION_ACTION: return QBN_ACTION_SIZE;
	case LF_QBN_SECTION_STATE: return QBN_STATE_SIZE;
	default: return 0;
	}
}

/* the record array of a hashed section, NULL for the others */
static GArray *
section_array(
	LfQbnFile *self,
	guint      section
){
	switch (section) {
	case LF_QBN_SECTION_ITEM: return self->items;
	case LF_QBN_SECTION_PERSON: return self->persons;
	case LF_QBN_SECTION_PLACE: return self->places;
	case LF_QBN_SECTION_CLOCK: return self->clocks;
	case LF_QBN_SECTION_FOE: return self->foes;
	case LF_QBN_SECTION_STATE: return self->states;
	default: return NULL;
	}
}

/* notes a non-zero reserved field */
static void
check_reserved(
	LfQbnFile   *self,
	const gchar *what,
	guint        index,
	guint32      value
){
	if (value != 0)
		add_anomaly(self, "reserved-nonzero", "%s %u = 0x%x", what, index, value);
}

/*
 * read_header:
 * Reads counts and offsets and checks that every used section lies
 * inside the file.  Section bounds are validated here so the record
 * readers below cannot fail on truncation.
 */
static gboolean
read_header(
	LfQbnFile     *self,
	LfBinReader   *r,
	gboolean      *has_symbols,
	GError       **error
){
	const guint8 *reserved;
	guint16 pad;
	guint i;

	reserved = lf_bin_reader_bytes(r, 15);
	*has_symbols = lf_bin_reader_u8(r) != 0;
	for (i = 0; i < QBN_SECTION_COUNT; i++)
		self->counts[i] = lf_bin_reader_u16(r);
	for (i = 0; i < QBN_OFFSET_COUNT; i++)
		self->offsets[i] = lf_bin_reader_u16(r);
	pad = lf_bin_reader_u16(r);
	if (!lf_bin_reader_check(r, "QBN header", error))
		return FALSE;

	for (i = 0; i < 15; i++)
		check_reserved(self, "header byte", i, reserved[i]);
	check_reserved(self, "header word", 58, pad);

	for (i = 0; i < QBN_SECTION_COUNT; i++) {
		gsize size;

		if (self->counts[i] == 0)
			continue;
		size = section_record_size(i);
		if (size == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "QBN section %u has %u records but no known layout",
			            i, self->counts[i]);
			return FALSE;
		}
		if (self->offsets[i] < LF_QBN_HEADER_SIZE ||
		    (gsize)self->offsets[i] + size * self->counts[i] > r->length) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "QBN section %u (%u records at %u) lies outside the %"
			            G_GSIZE_FORMAT "-byte file",
			            i, self->counts[i], self->offsets[i], r->length);
			return FALSE;
		}
	}
	if (*has_symbols &&
	    (self->offsets[LF_QBN_SECTION_SYMBOL] < LF_QBN_HEADER_SIZE ||
	     self->offsets[LF_QBN_SECTION_SYMBOL] >= r->length)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "QBN symbol table offset %u lies outside the file",
		            self->offsets[LF_QBN_SECTION_SYMBOL]);
		return FALSE;
	}
	return TRUE;
}

/* --- section readers; bounds were checked by read_header() --- */

/*
 * seek_section:
 * Positions @r at a used section.  Empty sections are skipped without
 * seeking: their header offset may point anywhere.
 */
static gboolean
seek_section(
	LfQbnFile    *self,
	LfBinReader  *r,
	LfQbnSection  section
){
	if (self->counts[section] == 0)
		return FALSE;
	return lf_bin_reader_seek(r, self->offsets[section]);
}

static void
read_items(
	LfQbnFile   *self,
	LfBinReader *r
){
	guint i;

	if (!seek_section(self, r, LF_QBN_SECTION_ITEM))
		return;
	for (i = 0; i < self->counts[LF_QBN_SECTION_ITEM]; i++) {
		LfQbnItem item;

		item.index = lf_bin_reader_u16(r);
		item.kind = lf_bin_reader_u8(r);
		item.group = lf_bin_reader_u16(r);
		item.subgroup = lf_bin_reader_u16(r);
		item.hash = lf_bin_reader_u32(r);
		item.reserved = lf_bin_reader_u32(r);
		item.info_message = lf_bin_reader_u16(r);
		item.used_message = lf_bin_reader_u16(r);
		check_reserved(self, "item reserved", i, item.reserved);
		g_array_append_val(self->items, item);
	}
}

static void
read_persons(
	LfQbnFile   *self,
	LfBinReader *r
){
	guint i;

	if (!seek_section(self, r, LF_QBN_SECTION_PERSON))
		return;
	for (i = 0; i < self->counts[LF_QBN_SECTION_PERSON]; i++) {
		LfQbnPerson person;

		person.index = lf_bin_reader_u16(r);
		person.locality = lf_bin_reader_u8(r);
		person.face = lf_bin_reader_u8(r);
		person.group = lf_bin_reader_i16(r);
		person.faction = lf_bin_reader_u16(r);
		person.hash = lf_bin_reader_u32(r);
		person.reserved = lf_bin_reader_u32(r);
		person.info_message = lf_bin_reader_u16(r);
		person.rumors_message = lf_bin_reader_u16(r);
		check_reserved(self, "person reserved", i, person.reserved);
		g_array_append_val(self->persons, person);
	}
}

static void
read_places(
	LfQbnFile   *self,
	LfBinReader *r
){
	guint i;

	if (!seek_section(self, r, LF_QBN_SECTION_PLACE))
		return;
	for (i = 0; i < self->counts[LF_QBN_SECTION_PLACE]; i++) {
		LfQbnPlace place;

		place.index = lf_bin_reader_u16(r);
		place.flags = lf_bin_reader_u8(r);
		place.scope = lf_bin_reader_u8(r);
		place.p1 = lf_bin_reader_u16(r);
		place.p2 = lf_bin_reader_i16(r);
		place.p3 = lf_bin_reader_i16(r);
		place.unknown = lf_bin_reader_u16(r);
		place.hash = lf_bin_reader_u32(r);
		place.reserved = lf_bin_reader_u32(r);
		place.info_message = lf_bin_reader_u16(r);
		place.rumors_message = lf_bin_reader_u16(r);
		check_reserved(self, "place flags", i, place.flags);
		check_reserved(self, "place reserved", i, place.reserved);
		g_array_append_val(self->places, place);
	}
}

static void
read_clocks(
	LfQbnFile   *self,
	LfBinReader *r
){
	guint i;

	if (!seek_section(self, r, LF_QBN_SECTION_CLOCK))
		return;
	for (i = 0; i < self->counts[LF_QBN_SECTION_CLOCK]; i++) {
		LfQbnClock clock;

		clock.index = lf_bin_reader_u16(r);
		clock.flags = lf_bin_reader_u16(r);
		clock.type = lf_bin_reader_u8(r);
		clock.min_minutes = lf_bin_reader_i32(r);
		clock.max_minutes = lf_bin_reader_i32(r);
		clock.started = lf_bin_reader_u32(r);
		clock.duration = lf_bin_reader_u32(r);
		clock.link1 = lf_bin_reader_i32(r);
		clock.link2 = lf_bin_reader_i32(r);
		clock.hash = lf_bin_reader_u32(r);
		check_reserved(self, "clock started", i, clock.started);
		check_reserved(self, "clock duration", i, clock.duration);
		g_array_append_val(self->clocks, clock);
	}
}

static void
read_foes(
	LfQbnFile   *self,
	LfBinReader *r
){
	guint i;

	if (!seek_section(self, r, LF_QBN_SECTION_FOE))
		return;
	for (i = 0; i < self->counts[LF_QBN_SECTION_FOE]; i++) {
		LfQbnFoe foe;

		foe.index = lf_bin_reader_u8(r);
		foe.reserved1 = lf_bin_reader_u16(r);
		foe.foe_type = lf_bin_reader_u8(r);
		foe.count = lf_bin_reader_u16(r);
		foe.hash = lf_bin_reader_u32(r);
		foe.reserved2 = lf_bin_reader_u32(r);
		check_reserved(self, "foe reserved1", i, foe.reserved1);
		check_reserved(self, "foe reserved2", i, foe.reserved2);
		g_array_append_val(self->foes, foe);
	}
}

static void
read_states(
	LfQbnFile   *self,
	LfBinReader *r
){
	guint i;

	if (!seek_section(self, r, LF_QBN_SECTION_STATE))
		return;
	for (i = 0; i < self->counts[LF_QBN_SECTION_STATE]; i++) {
		LfQbnState state;

		state.index = lf_bin_reader_u16(r);
		state.global = lf_bin_reader_u8(r) != 0;
		state.global_index = lf_bin_reader_u8(r);
		state.hash = lf_bin_reader_u32(r);
		g_array_append_val(self->states, state);
	}
}

/*
 * read_arg:
 * One 15-byte argument: u8 not, u32 pointer, u16 section, u32 value,
 * u32 object.  The pointer decides the kind: the constant marker, or
 * section << 8 | record with the section in the low byte of the upper
 * half.  Pointers with bits above the section byte set, or naming a
 * section no argument may reference, decode as LF_QBN_ARG_INVALID.
 */
static void
read_arg(
	LfBinReader *r,
	LfQbnArg    *arg
){
	guint section;
	guint record;

	arg->negated = lf_bin_reader_u8(r) != 0;
	arg->raw_pointer = lf_bin_reader_u32(r);
	arg->raw_section = lf_bin_reader_u16(r);
	arg->value = lf_bin_reader_i32(r);
	arg->raw_object = lf_bin_reader_u32(r);

	if (arg->raw_pointer == LF_QBN_CONSTANT_POINTER) {
		arg->kind = LF_QBN_ARG_CONSTANT;
		arg->index = 0;
		return;
	}

	section = (arg->raw_pointer >> 8) & 0xff;
	record = arg->raw_pointer & 0xff;
	if (record == QBN_REF_RECORD_NONE)
		arg->index = LF_QBN_REF_NONE;
	else if (record == QBN_REF_RECORD_END)
		arg->index = LF_QBN_REF_END;
	else
		arg->index = (gint)record;

	if ((arg->raw_pointer >> 16) != 0) {
		arg->kind = LF_QBN_ARG_INVALID;
		return;
	}
	switch (section) {
	case LF_QBN_SECTION_ITEM: arg->kind = LF_QBN_ARG_ITEM; break;
	case LF_QBN_SECTION_PERSON: arg->kind = LF_QBN_ARG_PERSON; break;
	case LF_QBN_SECTION_PLACE: arg->kind = LF_QBN_ARG_PLACE; break;
	case LF_QBN_SECTION_CLOCK: arg->kind = LF_QBN_ARG_CLOCK; break;
	case LF_QBN_SECTION_FOE: arg->kind = LF_QBN_ARG_FOE; break;
	case LF_QBN_SECTION_STATE: arg->kind = LF_QBN_ARG_STATE; break;
	default: arg->kind = LF_QBN_ARG_INVALID; break;
	}
}

/* section number of a reference kind, -1 for constants and invalid */
static gint
kind_section(LfQbnArgKind kind)
{
	switch (kind) {
	case LF_QBN_ARG_ITEM: return LF_QBN_SECTION_ITEM;
	case LF_QBN_ARG_PERSON: return LF_QBN_SECTION_PERSON;
	case LF_QBN_ARG_PLACE: return LF_QBN_SECTION_PLACE;
	case LF_QBN_ARG_CLOCK: return LF_QBN_SECTION_CLOCK;
	case LF_QBN_ARG_FOE: return LF_QBN_SECTION_FOE;
	case LF_QBN_ARG_STATE: return LF_QBN_SECTION_STATE;
	default: return -1;
	}
}

/*
 * check_action:
 * Compares one action against the opcode table and the file: known
 * opcode, argument count in range, each valid argument of the
 * expected kind, references consistent (section word, sign-extended
 * value) and inside their section.
 */
static void
check_action(
	LfQbnFile         *self,
	guint              index,
	const LfQbnAction *action
){
	LfQbnOpcodeInfo info;
	gboolean known;
	guint i;

	known = lf_qbn_opcode_lookup(action->opcode, &info);
	if (!known)
		add_anomaly(self, "unknown-opcode", "action %u opcode 0x%02x", index,
		            action->opcode);
	else if (action->n_args < info.min_args || action->n_args > info.max_args)
		add_anomaly(self, "argument-count", "action %u (%s) has %u arguments", index,
		            info.name, action->n_args);

	for (i = 0; i < action->n_args; i++) {
		const LfQbnArg *arg;
		gint section;

		arg = &action->args[i];
		if (arg->kind == LF_QBN_ARG_INVALID) {
			add_anomaly(self, "argument-kind", "action %u argument %u pointer 0x%x",
			            index, i, arg->raw_pointer);
			continue;
		}
		if (known && i < info.max_args && info.kinds[i] != arg->kind)
			add_anomaly(self, "argument-kind", "action %u (%s) argument %u is %s, expected %s",
			            index, info.name, i,
			            lf_enum_to_nick(LF_TYPE_QBN_ARG_KIND, (gint)arg->kind),
			            lf_enum_to_nick(LF_TYPE_QBN_ARG_KIND, (gint)info.kinds[i]));

		section = kind_section(arg->kind);
		if (section < 0)
			continue;
		if (arg->raw_section != (guint)section ||
		    arg->value != (gint32)(gint8)(arg->raw_pointer & 0xff))
			add_anomaly(self, "inconsistent-reference",
			            "action %u argument %u pointer 0x%x section %u value %d",
			            index, i, arg->raw_pointer, arg->raw_section, arg->value);
		if (arg->index >= 0 && (guint)arg->index >= self->counts[section])
			add_anomaly(self, "dangling-reference", "action %u argument %u: %s %d of %u",
			            index, i,
			            lf_enum_to_nick(LF_TYPE_QBN_SECTION, section),
			            arg->index, self->counts[section]);
	}
}

static gboolean
read_actions(
	LfQbnFile    *self,
	LfBinReader  *r,
	GError      **error
){
	guint i;

	if (!seek_section(self, r, LF_QBN_SECTION_ACTION))
		return TRUE;
	for (i = 0; i < self->counts[LF_QBN_SECTION_ACTION]; i++) {
		LfQbnAction action;
		guint k;

		action.opcode = lf_bin_reader_u16(r);
		action.flags = lf_bin_reader_u16(r);
		action.n_args = lf_bin_reader_u16(r);
		for (k = 0; k < LF_QBN_MAX_ARGS; k++)
			read_arg(r, &action.args[k]);
		action.message = lf_bin_reader_u16(r);
		action.last_update = lf_bin_reader_u32(r);

		if (action.n_args == 0 || action.n_args > LF_QBN_MAX_ARGS) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "QBN action %u has %u arguments (1-%d allowed)",
			            i, action.n_args, LF_QBN_MAX_ARGS);
			return FALSE;
		}
		g_array_append_val(self->actions, action);
	}
	return TRUE;
}

/*
 * read_symbols:
 * Entries until one with an empty name; the terminator is part of the
 * table.  Each hash is checked against the record it names.
 */
static gboolean
read_symbols(
	LfQbnFile    *self,
	LfBinReader  *r,
	GError      **error
){
	lf_bin_reader_seek(r, self->offsets[LF_QBN_SECTION_SYMBOL]);
	for (;;) {
		g_autoptr(LfQbnSymbol) symbol = NULL;
		GArray *records;

		symbol = g_new0(LfQbnSymbol, 1);
		symbol->name = lf_bin_reader_fixed_string(r, QBN_SYMBOL_NAME_SIZE);
		symbol->section = (LfQbnSection)lf_bin_reader_u8(r);
		symbol->record = lf_bin_reader_u16(r);
		symbol->pointer = lf_bin_reader_u32(r);
		if (!lf_bin_reader_ok(r)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "QBN symbol table has no terminating entry");
			return FALSE;
		}
		if (symbol->name[0] == '\0')
			return TRUE;
		self->counts[LF_QBN_SECTION_SYMBOL]++;

		check_reserved(self, "symbol pointer", self->symbols->len, symbol->pointer);
		records = section_array(self, (guint)symbol->section);
		if (records == NULL || symbol->record >= records->len) {
			add_anomaly(self, "dangling-reference", "symbol '%s' names %u/%u",
			            symbol->name, (guint)symbol->section, symbol->record);
		} else if (lf_qbn_file_get_record_hash(self, symbol->section, symbol->record) !=
		           lf_qbn_hash_symbol(symbol->name)) {
			add_anomaly(self, "symbol-hash", "symbol '%s' does not hash to %s %u",
			            symbol->name,
			            lf_enum_to_nick(LF_TYPE_QBN_SECTION, (gint)symbol->section),
			            symbol->record);
		}
		g_ptr_array_add(self->symbols, g_steal_pointer(&symbol));
	}
}

/* sort helper for coverage: (start, end) pairs */
static gint
compare_spans(
	gconstpointer a,
	gconstpointer b
){
	const gsize *sa;
	const gsize *sb;

	sa = (const gsize *)a;
	sb = (const gsize *)b;
	if (sa[0] != sb[0])
		return sa[0] < sb[0] ? -1 : 1;
	return 0;
}

/*
 * check_coverage:
 * Sorts the used sections by offset; overlapping sections are an
 * error, bytes no section covers are counted as unparsed.
 */
static gboolean
check_coverage(
	LfQbnFile    *self,
	gsize         length,
	gsize         symbols_end,
	GError      **error
){
	gsize spans[QBN_OFFSET_COUNT][2];
	guint n;
	guint i;
	gsize pos;

	n = 0;
	for (i = 0; i < QBN_SECTION_COUNT; i++) {
		if (self->counts[i] == 0)
			continue;
		spans[n][0] = self->offsets[i];
		spans[n][1] = self->offsets[i] + section_record_size(i) * self->counts[i];
		n++;
	}
	if (symbols_end > 0) {
		spans[n][0] = self->offsets[LF_QBN_SECTION_SYMBOL];
		spans[n][1] = symbols_end;
		n++;
	}
	qsort(spans, n, sizeof(spans[0]), compare_spans);

	pos = LF_QBN_HEADER_SIZE;
	for (i = 0; i < n; i++) {
		if (spans[i][0] < pos) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "QBN sections overlap at offset %" G_GSIZE_FORMAT, spans[i][0]);
			return FALSE;
		}
		self->unparsed += spans[i][0] - pos;
		pos = spans[i][1];
	}
	self->unparsed += length - pos;
	if (self->unparsed > 0)
		add_anomaly(self, "unparsed-bytes", "%" G_GSIZE_FORMAT " bytes outside every section",
		            self->unparsed);
	return TRUE;
}

/* every record's index field should equal its position */
static void
check_indices(LfQbnFile *self)
{
	static const guint sections[] = {
		LF_QBN_SECTION_ITEM, LF_QBN_SECTION_PERSON, LF_QBN_SECTION_PLACE,
		LF_QBN_SECTION_CLOCK, LF_QBN_SECTION_FOE, LF_QBN_SECTION_STATE
	};
	guint s;

	for (s = 0; s < G_N_ELEMENTS(sections); s++) {
		GArray *records;
		guint i;

		records = section_array(self, sections[s]);
		for (i = 0; i < records->len; i++) {
			guint stored;

			/* every record struct starts with "guint index" */
			stored = *(const guint *)(records->data + (gsize)i * g_array_get_element_size(records));
			if (stored != i)
				add_anomaly(self, "record-index", "%s %u stores index %u",
				            lf_enum_to_nick(LF_TYPE_QBN_SECTION, (gint)sections[s]), i, stored);
		}
	}
}

static gboolean
parse(
	LfQbnFile    *self,
	GBytes       *bytes,
	GError      **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	gboolean has_symbols;
	gsize symbols_end;
	guint i;

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	lf_bin_reader_init(&r, data, length);

	if (!read_header(self, &r, &has_symbols, error))
		return FALSE;

	read_items(self, &r);
	read_persons(self, &r);
	read_places(self, &r);
	read_clocks(self, &r);
	read_foes(self, &r);
	read_states(self, &r);
	if (!read_actions(self, &r, error))
		return FALSE;
	if (!lf_bin_reader_check(&r, "QBN sections", error))
		return FALSE;

	symbols_end = 0;
	self->counts[LF_QBN_SECTION_SYMBOL] = 0;
	if (has_symbols) {
		if (!read_symbols(self, &r, error))
			return FALSE;
		symbols_end = lf_bin_reader_tell(&r);
	} else {
		check_reserved(self, "symbol table offset", 0,
		               self->offsets[LF_QBN_SECTION_SYMBOL]);
	}

	if (!check_coverage(self, length, symbols_end, error))
		return FALSE;
	check_indices(self);
	for (i = 0; i < self->actions->len; i++)
		check_action(self, i, &g_array_index(self->actions, LfQbnAction, i));
	return TRUE;
}

LfQbnFile *
lf_qbn_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfQbnFile) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfQbnFile *)g_object_new(LF_TYPE_QBN_FILE, NULL);
	if (!parse(self, bytes, error))
		return NULL;
	return (LfQbnFile *)g_steal_pointer(&self);
}

LfQbnFile *
lf_qbn_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) local = NULL;
	LfQbnFile *self;

	g_return_val_if_fail(path != NULL, NULL);

	mapped = g_mapped_file_new(path, FALSE, error);
	if (mapped == NULL)
		return NULL;
	bytes = g_mapped_file_get_bytes(mapped);
	self = lf_qbn_file_new_from_bytes(bytes, &local);
	if (self == NULL) {
		/* name the file: the stats tool reports many at once */
		g_set_error(error, local->domain, local->code, "%s: %s", path, local->message);
		return NULL;
	}
	return self;
}

/* --- accessors --- */

guint
lf_qbn_file_get_section_count(
	LfQbnFile    *self,
	LfQbnSection  section
){
	g_return_val_if_fail(LF_IS_QBN_FILE(self), 0);
	g_return_val_if_fail((guint)section < QBN_OFFSET_COUNT, 0);
	return self->counts[section];
}

guint
lf_qbn_file_get_section_offset(
	LfQbnFile    *self,
	LfQbnSection  section
){
	g_return_val_if_fail(LF_IS_QBN_FILE(self), 0);
	g_return_val_if_fail((guint)section < QBN_OFFSET_COUNT, 0);
	return self->offsets[section];
}

/* hash field of a hashed record; 0 when out of range or not hashed */
guint32
lf_qbn_file_get_record_hash(
	LfQbnFile    *self,
	LfQbnSection  section,
	guint         index
){
	g_return_val_if_fail(LF_IS_QBN_FILE(self), 0);

	switch (section) {
	case LF_QBN_SECTION_ITEM:
		return index < self->items->len
			? g_array_index(self->items, LfQbnItem, index).hash : 0;
	case LF_QBN_SECTION_PERSON:
		return index < self->persons->len
			? g_array_index(self->persons, LfQbnPerson, index).hash : 0;
	case LF_QBN_SECTION_PLACE:
		return index < self->places->len
			? g_array_index(self->places, LfQbnPlace, index).hash : 0;
	case LF_QBN_SECTION_CLOCK:
		return index < self->clocks->len
			? g_array_index(self->clocks, LfQbnClock, index).hash : 0;
	case LF_QBN_SECTION_FOE:
		return index < self->foes->len
			? g_array_index(self->foes, LfQbnFoe, index).hash : 0;
	case LF_QBN_SECTION_STATE:
		return index < self->states->len
			? g_array_index(self->states, LfQbnState, index).hash : 0;
	default:
		return 0;
	}
}

gint
lf_qbn_file_find_hash(
	LfQbnFile    *self,
	LfQbnSection  section,
	guint32       hash
){
	GArray *records;
	guint i;

	g_return_val_if_fail(LF_IS_QBN_FILE(self), -1);

	records = section_array(self, (guint)section);
	if (records == NULL)
		return -1;
	for (i = 0; i < records->len; i++) {
		if (lf_qbn_file_get_record_hash(self, section, i) == hash)
			return (gint)i;
	}
	return -1;
}

#define DEFINE_RECORD_GETTER(TypeName, getter, array)          \
	const TypeName *                                           \
	getter(                                                    \
		LfQbnFile *self,                                       \
		guint      index                                       \
	){                                                         \
		g_return_val_if_fail(LF_IS_QBN_FILE(self), NULL);      \
		if (index >= self->array->len)                         \
			return NULL;                                       \
		return &g_array_index(self->array, TypeName, index);   \
	}

DEFINE_RECORD_GETTER(LfQbnItem, lf_qbn_file_get_item, items)
DEFINE_RECORD_GETTER(LfQbnPerson, lf_qbn_file_get_person, persons)
DEFINE_RECORD_GETTER(LfQbnPlace, lf_qbn_file_get_place, places)
DEFINE_RECORD_GETTER(LfQbnClock, lf_qbn_file_get_clock, clocks)
DEFINE_RECORD_GETTER(LfQbnFoe, lf_qbn_file_get_foe, foes)
DEFINE_RECORD_GETTER(LfQbnState, lf_qbn_file_get_state, states)
DEFINE_RECORD_GETTER(LfQbnAction, lf_qbn_file_get_action, actions)

const LfQbnSymbol *
lf_qbn_file_get_symbol(
	LfQbnFile *self,
	guint      index
){
	g_return_val_if_fail(LF_IS_QBN_FILE(self), NULL);
	if (index >= self->symbols->len)
		return NULL;
	return (const LfQbnSymbol *)g_ptr_array_index(self->symbols, index);
}

const gchar *
lf_qbn_file_get_symbol_name(
	LfQbnFile    *self,
	LfQbnSection  section,
	guint         index
){
	guint i;

	g_return_val_if_fail(LF_IS_QBN_FILE(self), NULL);

	for (i = 0; i < self->symbols->len; i++) {
		const LfQbnSymbol *symbol;

		symbol = (const LfQbnSymbol *)g_ptr_array_index(self->symbols, i);
		if (symbol->section == section && symbol->record == index)
			return symbol->name;
	}
	return NULL;
}

gsize
lf_qbn_file_get_unparsed_bytes(LfQbnFile *self)
{
	g_return_val_if_fail(LF_IS_QBN_FILE(self), 0);
	return self->unparsed;
}

const gchar * const *
lf_qbn_file_get_anomalies(LfQbnFile *self)
{
	g_return_val_if_fail(LF_IS_QBN_FILE(self), NULL);
	return (const gchar * const *)self->anomalies->pdata;
}

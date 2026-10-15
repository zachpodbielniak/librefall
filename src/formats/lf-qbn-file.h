/*
 * lf-qbn-file.h - Daggerfall compiled quest logic (*.QBN) reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QBN_FILE_H
#define LF_QBN_FILE_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_QBN_HEADER_SIZE:
 *
 * Size in bytes of the fixed QBN header.
 */
#define LF_QBN_HEADER_SIZE (60)

/**
 * LF_QBN_MAX_ARGS:
 *
 * Number of argument slots in every action record.
 */
#define LF_QBN_MAX_ARGS (5)

/**
 * LF_QBN_CONSTANT_POINTER:
 *
 * The pointer value (0x12345678) that marks an action argument as an
 * inline constant rather than a reference into a section.
 */
#define LF_QBN_CONSTANT_POINTER (0x12345678u)

/**
 * LF_QBN_NO_MESSAGE:
 *
 * The message id (0xffff) of an action record without a message.
 */
#define LF_QBN_NO_MESSAGE (0xffff)

/**
 * LF_QBN_REF_NONE:
 *
 * #LfQbnArg.index of a reference to record 0xff: "no record" (for a
 * first argument, "always": the action runs at quest start-up).
 */
#define LF_QBN_REF_NONE (-1)

/**
 * LF_QBN_REF_END:
 *
 * #LfQbnArg.index of a reference to record 0xfe: the terminator of a
 * variable length state list (and, or, clear, start task, pick one).
 */
#define LF_QBN_REF_END (-2)

/**
 * LF_QBN_ITEM_KIND_ITEM:
 *
 * #LfQbnItem.kind of an ordinary quest item (letters, artifacts,
 * rewards picked from an item group).
 */
#define LF_QBN_ITEM_KIND_ITEM (0)

/**
 * LF_QBN_ITEM_KIND_GOLD:
 *
 * #LfQbnItem.kind of a gold amount; @group/@subgroup then hold the
 * maximum/minimum amount (0xffff for the default range).
 */
#define LF_QBN_ITEM_KIND_GOLD (2)

/**
 * LfQbnSection:
 * @LF_QBN_SECTION_ITEM: 19-byte item records
 * @LF_QBN_SECTION_UNUSED_1: never used by the classic data
 * @LF_QBN_SECTION_UNUSED_2: never used by the classic data
 * @LF_QBN_SECTION_PERSON: 20-byte NPC records
 * @LF_QBN_SECTION_PLACE: 24-byte location records
 * @LF_QBN_SECTION_UNUSED_5: never used by the classic data
 * @LF_QBN_SECTION_CLOCK: 33-byte timer records
 * @LF_QBN_SECTION_FOE: 14-byte monster records
 * @LF_QBN_SECTION_ACTION: 87-byte action ("pseudo-code") records
 * @LF_QBN_SECTION_STATE: 8-byte state (task/flag) records
 * @LF_QBN_SECTION_SYMBOL: optional 27-byte debug symbol records
 *
 * The sections of a QBN file, numbered as in the header and as action
 * arguments name them.  The nicks are stable script names.
 */
typedef enum {
	LF_QBN_SECTION_ITEM = 0,
	LF_QBN_SECTION_UNUSED_1 = 1,
	LF_QBN_SECTION_UNUSED_2 = 2,
	LF_QBN_SECTION_PERSON = 3,
	LF_QBN_SECTION_PLACE = 4,
	LF_QBN_SECTION_UNUSED_5 = 5,
	LF_QBN_SECTION_CLOCK = 6,
	LF_QBN_SECTION_FOE = 7,
	LF_QBN_SECTION_ACTION = 8,
	LF_QBN_SECTION_STATE = 9,
	LF_QBN_SECTION_SYMBOL = 10
} LfQbnSection;

GType lf_qbn_section_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QBN_SECTION (lf_qbn_section_get_type())

/**
 * LfQbnArgKind:
 * @LF_QBN_ARG_INVALID: a reference to a section no argument may name
 *   (never produced by the classic data)
 * @LF_QBN_ARG_ITEM: a reference into the item section
 * @LF_QBN_ARG_PERSON: a reference into the person section
 * @LF_QBN_ARG_PLACE: a reference into the place section
 * @LF_QBN_ARG_CLOCK: a reference into the clock section
 * @LF_QBN_ARG_FOE: a reference into the foe section
 * @LF_QBN_ARG_STATE: a reference into the state section
 * @LF_QBN_ARG_CONSTANT: an inline 32-bit constant
 *
 * What an action argument holds.
 */
typedef enum {
	LF_QBN_ARG_INVALID,
	LF_QBN_ARG_ITEM,
	LF_QBN_ARG_PERSON,
	LF_QBN_ARG_PLACE,
	LF_QBN_ARG_CLOCK,
	LF_QBN_ARG_FOE,
	LF_QBN_ARG_STATE,
	LF_QBN_ARG_CONSTANT
} LfQbnArgKind;

GType lf_qbn_arg_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QBN_ARG_KIND (lf_qbn_arg_kind_get_type())

/**
 * LfQbnOpcode:
 * @LF_QBN_OP_PLACE_ITEM: 0x00, place an item at a place
 * @LF_QBN_OP_TOTING_ITEM_AND_CLICKED_NPC: 0x01, set when the player
 *   clicks a person while carrying an item
 * @LF_QBN_OP_KILLED_FOE: 0x02, set when N of a foe are killed
 * @LF_QBN_OP_CLICKED_ITEM: 0x03, set when the player clicks an item
 * @LF_QBN_OP_GIVE_PC: 0x04, give the player up to four items (the
 *   quest reward)
 * @LF_QBN_OP_DROPPED_ITEM_AT_PLACE: 0x05, set when an item is dropped
 *   at a place
 * @LF_QBN_OP_END_QUEST: 0x06, end the quest
 * @LF_QBN_OP_CLEAR: 0x07, clear up to four states
 * @LF_QBN_OP_START_QUEST: 0x08, start another (main) quest
 * @LF_QBN_OP_CREATE_FOE: 0x09, spawn a foe repeatedly
 * @LF_QBN_OP_ADD_DIALOG: 0x0a, add a place/person/item dialog topic
 * @LF_QBN_OP_DIALOG_LINK: 0x0b, link dialog topics
 * @LF_QBN_OP_START_TIMER: 0x0c, start a clock
 * @LF_QBN_OP_STOP_TIMER: 0x0d, stop a clock
 * @LF_QBN_OP_PLACE_UNKNOWN: 0x11, a place and two constants;
 *   semantics undetermined (Template cannot decompile it either)
 * @LF_QBN_OP_REVEAL: 0x13, reveal a place on the map
 * @LF_QBN_OP_INJURED_FOE: 0x15, set when a foe is injured
 * @LF_QBN_OP_PLACE_FOE: 0x16, place a foe at a place
 * @LF_QBN_OP_LOG: 0x17, add a journal (log) entry
 * @LF_QBN_OP_REMOVE_LOG_STEP: 0x18, remove a journal entry
 * @LF_QBN_OP_GET_ITEM: 0x1a, give an item to the player (or, with a
 *   person argument, to that person)
 * @LF_QBN_OP_REVEAL_LOCATION: 0x1b, reveal a world location by region
 *   and location id
 * @LF_QBN_OP_CLICKED_NPC: 0x1c, set when a person is clicked
 * @LF_QBN_OP_PROMPT: 0x1d, yes/no question box
 * @LF_QBN_OP_PLACE_NPC: 0x1e, place a person at a place
 * @LF_QBN_OP_DAILY_FROM: 0x1f, set between two times of day
 * @LF_QBN_OP_PICK_ONE_OF: 0x22, set one random state of a list
 * @LF_QBN_OP_START_TASK: 0x23, set a list of states
 * @LF_QBN_OP_TAKE_ITEM: 0x24, take an item from the player
 * @LF_QBN_OP_REPUTE_EXCEEDS: 0x25, set a state when reputation with a
 *   person exceeds a value
 * @LF_QBN_OP_RUMOR_MILL: 0x26, add a rumour
 * @LF_QBN_OP_GIVE_ITEM_TO_FOE: 0x27, give an item to a foe
 * @LF_QBN_OP_PC_AT: 0x2b, set a state when the player is at a place
 * @LF_QBN_OP_DESTROY_NPC: 0x2c, remove a person permanently
 * @LF_QBN_OP_HIDE_NPC: 0x2e, hide a person
 * @LF_QBN_OP_RESTORE_NPC: 0x30, show a hidden person again
 * @LF_QBN_OP_CURE_DISEASE: 0x31, cure a disease
 * @LF_QBN_OP_PLAY_VIDEO: 0x32, play a video
 * @LF_QBN_OP_SAY: 0x33, show the record's message
 * @LF_QBN_OP_WHEN_AND: 0x34, set when all listed states (each
 *   optionally negated) are set
 * @LF_QBN_OP_WHEN_OR: 0x35, set when any listed state is set
 * @LF_QBN_OP_MAKE_PERMANENT: 0x36, make a quest item ordinary
 * @LF_QBN_OP_ADD_FACE: 0x37, add a person's face to the escort bar
 * @LF_QBN_OP_DROP_FACE: 0x38, drop a person's face
 * @LF_QBN_OP_ITEM_USED_DO: 0x39, set a state when an item is used
 * @LF_QBN_OP_CURE_VAMPIRISM: 0x3a, cure vampirism
 * @LF_QBN_OP_CURE_LYCANTHROPY: 0x3b, cure lycanthropy
 * @LF_QBN_OP_PLAY_SOUND_ONCE: 0x3c, play a sound (Template cannot
 *   decompile it)
 * @LF_QBN_OP_CHANGE_REPUTE: 0x3d, change reputation with a person
 * @LF_QBN_OP_ADD_FOE_FACE: 0x3f, add a foe's face to the escort bar
 * @LF_QBN_OP_DROP_FOE_FACE: 0x40, drop a foe's face
 * @LF_QBN_OP_LEGAL_REPUTE: 0x41, change legal reputation
 * @LF_QBN_OP_RESTRAIN_FOE: 0x44, stop a foe from attacking
 * @LF_QBN_OP_CAST_SPELL_ON_FOE: 0x45, cast a spell on a foe
 * @LF_QBN_OP_HAVE_ITEM: 0x46, set a state when the player has items
 * @LF_QBN_OP_CLICKED_NPC_GOLD: 0x47, click a person while holding at
 *   least an amount of gold, otherwise set another state
 * @LF_QBN_OP_MAKE_PC_ILL: 0x48, give the player a disease
 * @LF_QBN_OP_CAST_SPELL_DO: 0x49, set a state when the player casts a
 *   spell
 * @LF_QBN_OP_GIVE_PC_NOTIFY: 0x4c, give the player an item and show
 *   the record's message
 * @LF_QBN_OP_LEVEL_COMPLETED: 0x4d, set when the player reaches a
 *   level
 * @LF_QBN_OP_WHEN_NPC_AVAILABLE: 0x4e, set when an individual NPC
 *   (faction id) is available
 * @LF_QBN_OP_WHEN_REPUTE_WITH: 0x4f, set when reputation with an
 *   individual NPC (faction id) is at least a value
 * @LF_QBN_OP_CREATE_NPC: 0x51, create a person (at a place)
 * @LF_QBN_OP_MUTE_NPC: 0x52, stop a person from talking
 * @LF_QBN_OP_TRANSFER_PC: 0x53, teleport the player into a place
 * @LF_QBN_OP_PLAY_SOUND: 0x54, play a sound periodically
 * @LF_QBN_OP_ADD_AS_QUESTOR: 0x55, make a person a questor
 * @LF_QBN_OP_DROP_AS_QUESTOR: 0x56, stop a person being a questor
 * @LF_QBN_OP_SEND_FOE: 0x57, send a foe after the player repeatedly
 *
 * Every action opcode found in the classic quest data.  Values not
 * listed here are unknown; lf_qbn_opcode_lookup() returns %FALSE for
 * them.  The nicks are stable script names.
 */
typedef enum {
	LF_QBN_OP_PLACE_ITEM = 0x00,
	LF_QBN_OP_TOTING_ITEM_AND_CLICKED_NPC = 0x01,
	LF_QBN_OP_KILLED_FOE = 0x02,
	LF_QBN_OP_CLICKED_ITEM = 0x03,
	LF_QBN_OP_GIVE_PC = 0x04,
	LF_QBN_OP_DROPPED_ITEM_AT_PLACE = 0x05,
	LF_QBN_OP_END_QUEST = 0x06,
	LF_QBN_OP_CLEAR = 0x07,
	LF_QBN_OP_START_QUEST = 0x08,
	LF_QBN_OP_CREATE_FOE = 0x09,
	LF_QBN_OP_ADD_DIALOG = 0x0a,
	LF_QBN_OP_DIALOG_LINK = 0x0b,
	LF_QBN_OP_START_TIMER = 0x0c,
	LF_QBN_OP_STOP_TIMER = 0x0d,
	LF_QBN_OP_PLACE_UNKNOWN = 0x11,
	LF_QBN_OP_REVEAL = 0x13,
	LF_QBN_OP_INJURED_FOE = 0x15,
	LF_QBN_OP_PLACE_FOE = 0x16,
	LF_QBN_OP_LOG = 0x17,
	LF_QBN_OP_REMOVE_LOG_STEP = 0x18,
	LF_QBN_OP_GET_ITEM = 0x1a,
	LF_QBN_OP_REVEAL_LOCATION = 0x1b,
	LF_QBN_OP_CLICKED_NPC = 0x1c,
	LF_QBN_OP_PROMPT = 0x1d,
	LF_QBN_OP_PLACE_NPC = 0x1e,
	LF_QBN_OP_DAILY_FROM = 0x1f,
	LF_QBN_OP_PICK_ONE_OF = 0x22,
	LF_QBN_OP_START_TASK = 0x23,
	LF_QBN_OP_TAKE_ITEM = 0x24,
	LF_QBN_OP_REPUTE_EXCEEDS = 0x25,
	LF_QBN_OP_RUMOR_MILL = 0x26,
	LF_QBN_OP_GIVE_ITEM_TO_FOE = 0x27,
	LF_QBN_OP_PC_AT = 0x2b,
	LF_QBN_OP_DESTROY_NPC = 0x2c,
	LF_QBN_OP_HIDE_NPC = 0x2e,
	LF_QBN_OP_RESTORE_NPC = 0x30,
	LF_QBN_OP_CURE_DISEASE = 0x31,
	LF_QBN_OP_PLAY_VIDEO = 0x32,
	LF_QBN_OP_SAY = 0x33,
	LF_QBN_OP_WHEN_AND = 0x34,
	LF_QBN_OP_WHEN_OR = 0x35,
	LF_QBN_OP_MAKE_PERMANENT = 0x36,
	LF_QBN_OP_ADD_FACE = 0x37,
	LF_QBN_OP_DROP_FACE = 0x38,
	LF_QBN_OP_ITEM_USED_DO = 0x39,
	LF_QBN_OP_CURE_VAMPIRISM = 0x3a,
	LF_QBN_OP_CURE_LYCANTHROPY = 0x3b,
	LF_QBN_OP_PLAY_SOUND_ONCE = 0x3c,
	LF_QBN_OP_CHANGE_REPUTE = 0x3d,
	LF_QBN_OP_ADD_FOE_FACE = 0x3f,
	LF_QBN_OP_DROP_FOE_FACE = 0x40,
	LF_QBN_OP_LEGAL_REPUTE = 0x41,
	LF_QBN_OP_RESTRAIN_FOE = 0x44,
	LF_QBN_OP_CAST_SPELL_ON_FOE = 0x45,
	LF_QBN_OP_HAVE_ITEM = 0x46,
	LF_QBN_OP_CLICKED_NPC_GOLD = 0x47,
	LF_QBN_OP_MAKE_PC_ILL = 0x48,
	LF_QBN_OP_CAST_SPELL_DO = 0x49,
	LF_QBN_OP_GIVE_PC_NOTIFY = 0x4c,
	LF_QBN_OP_LEVEL_COMPLETED = 0x4d,
	LF_QBN_OP_WHEN_NPC_AVAILABLE = 0x4e,
	LF_QBN_OP_WHEN_REPUTE_WITH = 0x4f,
	LF_QBN_OP_CREATE_NPC = 0x51,
	LF_QBN_OP_MUTE_NPC = 0x52,
	LF_QBN_OP_TRANSFER_PC = 0x53,
	LF_QBN_OP_PLAY_SOUND = 0x54,
	LF_QBN_OP_ADD_AS_QUESTOR = 0x55,
	LF_QBN_OP_DROP_AS_QUESTOR = 0x56,
	LF_QBN_OP_SEND_FOE = 0x57
} LfQbnOpcode;

GType lf_qbn_opcode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QBN_OPCODE (lf_qbn_opcode_get_type())

#define LF_TYPE_QBN_OPCODE_INFO (lf_qbn_opcode_info_get_type())

/**
 * LfQbnOpcodeInfo:
 * @opcode: the opcode
 * @name: the stable name (the #LfQbnOpcode nick)
 * @keyword: (nullable): the Template / Daggerfall Unity quest script
 *   syntax the opcode decompiles to, %NULL when no decompiler names it
 * @dfu_action: (nullable): the Daggerfall Unity action class that
 *   implements the keyword, %NULL when there is none
 * @understood: %FALSE when the argument layout is known but the
 *   effect is not
 * @min_args: fewest valid arguments a record may have
 * @max_args: most valid arguments a record may have
 * @kinds: (array fixed-size=5): the expected kind of each argument
 * @roles: (array fixed-size=5): a short role name for each argument
 *   ("task", "item", "count", ...), %NULL past @max_args
 *
 * The static description of one opcode, filled by
 * lf_qbn_opcode_lookup().  Strings are static.  A boxed type.
 */
typedef struct {
	guint          opcode;
	const gchar   *name;
	const gchar   *keyword;
	const gchar   *dfu_action;
	gboolean       understood;
	guint          min_args;
	guint          max_args;
	LfQbnArgKind   kinds[5];
	const gchar   *roles[5];
} LfQbnOpcodeInfo;

GType
lf_qbn_opcode_info_get_type(void) G_GNUC_CONST;

/**
 * lf_qbn_opcode_info_copy:
 * @info: an #LfQbnOpcodeInfo
 *
 * Returns: (transfer full): a copy (the strings stay static)
 */
LfQbnOpcodeInfo *
lf_qbn_opcode_info_copy(const LfQbnOpcodeInfo *info);

/**
 * lf_qbn_opcode_info_free:
 * @info: (nullable): an #LfQbnOpcodeInfo
 */
void
lf_qbn_opcode_info_free(LfQbnOpcodeInfo *info);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQbnOpcodeInfo, lf_qbn_opcode_info_free)

/**
 * lf_qbn_opcode_lookup:
 * @opcode: an opcode value from an action record
 * @info: (out caller-allocates): filled with the opcode's description
 *
 * Returns: %TRUE when @opcode is known, %FALSE (and @info zeroed)
 *   otherwise
 */
gboolean
lf_qbn_opcode_lookup(
	guint            opcode,
	LfQbnOpcodeInfo *info
);

/**
 * lf_qbn_opcode_get_name:
 * @opcode: an opcode value
 *
 * Returns: (nullable): the opcode's stable name, or %NULL when unknown
 */
const gchar *
lf_qbn_opcode_get_name(guint opcode);

/**
 * lf_qbn_hash_symbol:
 * @name: a quest symbol, with or without its QRC decoration
 *
 * The classic symbol hash: for each character, hash = hash * 2 + c
 * (32-bit wrap-around).  Leading '_' and '=' and trailing '_'
 * characters are stripped first, so "_gold_", "__gold_", "=gold_" and
 * "gold" hash alike.  Every QBN record stores the hash of its symbol.
 *
 * Returns: the hash
 */
guint32
lf_qbn_hash_symbol(const gchar *name);

#define LF_TYPE_QBN_ARG (lf_qbn_arg_get_type())

/**
 * LfQbnArg:
 * @kind: what the argument holds
 * @negated: the argument's "not" flag (negates a state condition)
 * @index: the referenced record, %LF_QBN_REF_NONE (0xff) or
 *   %LF_QBN_REF_END (0xfe); 0 for constants
 * @value: the constant, or the sign-extended record number stored
 *   beside a reference
 * @raw_pointer: the stored pointer word: section << 8 | record, or
 *   %LF_QBN_CONSTANT_POINTER
 * @raw_section: the stored section word (equals the pointer's section
 *   for references; compiler residue for constants)
 * @raw_object: the run-time object pointer word (compiler residue)
 *
 * One argument ("sub-record") of an action.  A boxed type.
 */
typedef struct {
	LfQbnArgKind  kind;
	gboolean      negated;
	gint          index;
	gint32        value;
	guint32       raw_pointer;
	guint16       raw_section;
	guint32       raw_object;
} LfQbnArg;

GType
lf_qbn_arg_get_type(void) G_GNUC_CONST;

/**
 * lf_qbn_arg_copy:
 * @arg: an #LfQbnArg
 *
 * Returns: (transfer full): a copy
 */
LfQbnArg *
lf_qbn_arg_copy(const LfQbnArg *arg);

/**
 * lf_qbn_arg_free:
 * @arg: (nullable): an #LfQbnArg
 */
void
lf_qbn_arg_free(LfQbnArg *arg);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQbnArg, lf_qbn_arg_free)

#define LF_TYPE_QBN_ACTION (lf_qbn_action_get_type())

/**
 * LfQbnAction:
 * @opcode: the opcode (see #LfQbnOpcode)
 * @flags: run-time flags (0x100 marks a completed action in saves;
 *   always 0 in the shipped files)
 * @n_args: number of valid arguments (1-5)
 * @args: (array fixed-size=5): the arguments; slots at or past @n_args
 *   hold compiler residue, decoded the same way
 * @message: the QRC message id, or %LF_QBN_NO_MESSAGE
 * @last_update: run-time word (constant compiler residue)
 *
 * One 87-byte action record.  By convention the first argument is
 * the state the action belongs to: for a condition opcode the state
 * it sets, for an action opcode the state that triggers it
 * (%LF_QBN_REF_NONE: quest start-up).  A boxed type.
 */
typedef struct {
	guint     opcode;
	guint16   flags;
	guint     n_args;
	LfQbnArg  args[5];
	guint     message;
	guint32   last_update;
} LfQbnAction;

GType
lf_qbn_action_get_type(void) G_GNUC_CONST;

/**
 * lf_qbn_action_copy:
 * @action: an #LfQbnAction
 *
 * Returns: (transfer full): a copy
 */
LfQbnAction *
lf_qbn_action_copy(const LfQbnAction *action);

/**
 * lf_qbn_action_free:
 * @action: (nullable): an #LfQbnAction
 */
void
lf_qbn_action_free(LfQbnAction *action);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQbnAction, lf_qbn_action_free)

#define LF_TYPE_QBN_ITEM (lf_qbn_item_get_type())

/**
 * LfQbnItem:
 * @index: the record number
 * @kind: %LF_QBN_ITEM_KIND_ITEM, %LF_QBN_ITEM_KIND_GOLD, or the
 *   rarely used 1 (commodities the quest asks for) and 3 (one file)
 * @group: item group (0xffff random); for gold the maximum amount
 * @subgroup: index in the group (0xffff random); for gold the minimum
 * @hash: the symbol hash (lf_qbn_hash_symbol())
 * @reserved: always 0
 * @info_message: QRC message id shown for the item (Template
 *   "anyInfo"), 0 for none
 * @used_message: QRC message id shown when the item is used or read
 *   (Template "used"), 0 for none
 *
 * One 19-byte item record.  A boxed type.
 */
typedef struct {
	guint    index;
	guint    kind;
	guint16  group;
	guint16  subgroup;
	guint32  hash;
	guint32  reserved;
	guint    info_message;
	guint    used_message;
} LfQbnItem;

GType
lf_qbn_item_get_type(void) G_GNUC_CONST;

/**
 * lf_qbn_item_copy:
 * @item: an #LfQbnItem
 *
 * Returns: (transfer full): a copy
 */
LfQbnItem *
lf_qbn_item_copy(const LfQbnItem *item);

/**
 * lf_qbn_item_free:
 * @item: (nullable): an #LfQbnItem
 */
void
lf_qbn_item_free(LfQbnItem *item);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQbnItem, lf_qbn_item_free)

#define LF_TYPE_QBN_PERSON (lf_qbn_person_get_type())

/**
 * LfQbnPerson:
 * @index: the record number
 * @locality: 0 local, 1 remote, 0xff anywhere (Template's reading;
 *   UESP documents the byte as gender), 0x8c once
 * @face: face picture index (0: chosen by the game)
 * @group: negative: a social group (-1 faction id in @faction, -2
 *   faction type in @faction, -3..-8 a group with the subgroup in
 *   @faction); otherwise an occupation (21 = the questor)
 * @faction: faction id, faction type or subgroup, per @group
 * @hash: the symbol hash
 * @reserved: always 0
 * @info_message: QRC message id for "tell me about" (Template
 *   "anyInfo"), 0 for none
 * @rumors_message: QRC message id for rumours (Template "rumors"), 0
 *   for none
 *
 * One 20-byte person (NPC) record.  A boxed type.
 */
typedef struct {
	guint    index;
	guint    locality;
	guint    face;
	gint16   group;
	guint16  faction;
	guint32  hash;
	guint32  reserved;
	guint    info_message;
	guint    rumors_message;
} LfQbnPerson;

GType
lf_qbn_person_get_type(void) G_GNUC_CONST;

/**
 * lf_qbn_person_copy:
 * @person: an #LfQbnPerson
 *
 * Returns: (transfer full): a copy
 */
LfQbnPerson *
lf_qbn_person_copy(const LfQbnPerson *person);

/**
 * lf_qbn_person_free:
 * @person: (nullable): an #LfQbnPerson
 */
void
lf_qbn_person_free(LfQbnPerson *person);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQbnPerson, lf_qbn_person_free)

#define LF_TYPE_QBN_PLACE (lf_qbn_place_get_type())

/**
 * LfQbnPlace:
 * @index: the record number
 * @flags: always 0
 * @scope: 0 a permanent location, 1 local (this town), 2 remote
 * @p1: 0 building, 1 dungeon, 2 exterior; for permanent places the
 *   location key (0xc3xx for the main quest sites)
 * @p2: building or dungeon type (-1 random); for permanent places the
 *   site within the location
 * @p3: door selector / detail (-1 any); -1 for permanent places
 * @unknown: undetermined 16-bit word
 * @hash: the symbol hash
 * @reserved: always 0
 * @info_message: QRC message id for "tell me about", 0 for none
 * @rumors_message: QRC message id for rumours, 0 for none
 *
 * One 24-byte place (location) record; @p1-@p3 are the columns of
 * Daggerfall Unity's Quests-Places table.  A boxed type.
 */
typedef struct {
	guint    index;
	guint    flags;
	guint    scope;
	guint16  p1;
	gint16   p2;
	gint16   p3;
	guint16  unknown;
	guint32  hash;
	guint32  reserved;
	guint    info_message;
	guint    rumors_message;
} LfQbnPlace;

GType
lf_qbn_place_get_type(void) G_GNUC_CONST;

/**
 * lf_qbn_place_copy:
 * @place: an #LfQbnPlace
 *
 * Returns: (transfer full): a copy
 */
LfQbnPlace *
lf_qbn_place_copy(const LfQbnPlace *place);

/**
 * lf_qbn_place_free:
 * @place: (nullable): an #LfQbnPlace
 */
void
lf_qbn_place_free(LfQbnPlace *place);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQbnPlace, lf_qbn_place_free)

#define LF_TYPE_QBN_CLOCK (lf_qbn_clock_get_type())

/**
 * LfQbnClock:
 * @index: the record number
 * @flags: timer flags (low byte: Template "flag"; 0x100/0x200 mark
 *   @link1/@link2 as persons)
 * @type: 0 random min..max, 1 fixed min, 2/4 travel to one target,
 *   3/5 travel between two targets
 * @min_minutes: minimum (or fixed) duration in game minutes
 * @max_minutes: maximum duration, 0 when unused
 * @started: run-time word, always 0
 * @duration: run-time word, always 0
 * @link1: first target (undetermined encoding; residue for types 0/1)
 * @link2: second target
 * @hash: the symbol hash (shared with the clock's state)
 *
 * One 33-byte clock (timer) record.  A boxed type.
 */
typedef struct {
	guint    index;
	guint16  flags;
	guint    type;
	gint32   min_minutes;
	gint32   max_minutes;
	guint32  started;
	guint32  duration;
	gint32   link1;
	gint32   link2;
	guint32  hash;
} LfQbnClock;

GType
lf_qbn_clock_get_type(void) G_GNUC_CONST;

/**
 * lf_qbn_clock_copy:
 * @clock: an #LfQbnClock
 *
 * Returns: (transfer full): a copy
 */
LfQbnClock *
lf_qbn_clock_copy(const LfQbnClock *clock);

/**
 * lf_qbn_clock_free:
 * @clock: (nullable): an #LfQbnClock
 */
void
lf_qbn_clock_free(LfQbnClock *clock);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQbnClock, lf_qbn_clock_free)

#define LF_TYPE_QBN_FOE (lf_qbn_foe_get_type())

/**
 * LfQbnFoe:
 * @index: the record number
 * @reserved1: always 0
 * @foe_type: monster type (0-42 creatures, 128-145 human classes; the
 *   MONSTER.BSA / Quests-Foes numbering)
 * @count: how many to spawn
 * @hash: the symbol hash
 * @reserved2: always 0
 *
 * One 14-byte foe (monster) record.  A boxed type.
 */
typedef struct {
	guint    index;
	guint16  reserved1;
	guint    foe_type;
	guint16  count;
	guint32  hash;
	guint32  reserved2;
} LfQbnFoe;

GType
lf_qbn_foe_get_type(void) G_GNUC_CONST;

/**
 * lf_qbn_foe_copy:
 * @foe: an #LfQbnFoe
 *
 * Returns: (transfer full): a copy
 */
LfQbnFoe *
lf_qbn_foe_copy(const LfQbnFoe *foe);

/**
 * lf_qbn_foe_free:
 * @foe: (nullable): an #LfQbnFoe
 */
void
lf_qbn_foe_free(LfQbnFoe *foe);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQbnFoe, lf_qbn_foe_free)

#define LF_TYPE_QBN_STATE (lf_qbn_state_get_type())

/**
 * LfQbnState:
 * @index: the record number
 * @global: %TRUE when the state mirrors a global variable
 * @global_index: the global variable (0-63) when @global
 * @hash: the symbol hash
 *
 * One 8-byte state (task / flag) record.  A boxed type.
 */
typedef struct {
	guint     index;
	gboolean  global;
	guint     global_index;
	guint32   hash;
} LfQbnState;

GType
lf_qbn_state_get_type(void) G_GNUC_CONST;

/**
 * lf_qbn_state_copy:
 * @state: an #LfQbnState
 *
 * Returns: (transfer full): a copy
 */
LfQbnState *
lf_qbn_state_copy(const LfQbnState *state);

/**
 * lf_qbn_state_free:
 * @state: (nullable): an #LfQbnState
 */
void
lf_qbn_state_free(LfQbnState *state);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQbnState, lf_qbn_state_free)

#define LF_TYPE_QBN_SYMBOL (lf_qbn_symbol_get_type())

/**
 * LfQbnSymbol:
 * @name: the symbol, without decoration (at most 19 characters)
 * @section: the section of the named record
 * @record: the named record
 * @pointer: run-time word (always 0)
 *
 * One 27-byte debug symbol, present in the few files compiled with
 * symbols.  A boxed type.
 */
typedef struct {
	gchar        *name;
	LfQbnSection  section;
	guint         record;
	guint32       pointer;
} LfQbnSymbol;

GType
lf_qbn_symbol_get_type(void) G_GNUC_CONST;

/**
 * lf_qbn_symbol_copy:
 * @symbol: an #LfQbnSymbol
 *
 * Returns: (transfer full): a deep copy
 */
LfQbnSymbol *
lf_qbn_symbol_copy(const LfQbnSymbol *symbol);

/**
 * lf_qbn_symbol_free:
 * @symbol: (nullable): an #LfQbnSymbol
 */
void
lf_qbn_symbol_free(LfQbnSymbol *symbol);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQbnSymbol, lf_qbn_symbol_free)

#define LF_TYPE_QBN_FILE (lf_qbn_file_get_type())

G_DECLARE_FINAL_TYPE(LfQbnFile, lf_qbn_file, LF, QBN_FILE, GObject)

/**
 * LfQbnFile:
 *
 * A compiled quest's logic: a 60-byte header of per-section record
 * counts and offsets, then fixed-size records for items, persons,
 * places, clocks, foes, states and actions, and optionally a debug
 * symbol table.  The text lives in the matching QRC file
 * (#LfQrcFile).
 *
 * Loading checks the structure (header, section bounds, argument
 * counts, symbol table terminator) and fails with
 * %LF_ERROR_INVALID_DATA.  Anything structurally valid but outside the
 * documented layout (unknown opcodes, unexpected argument kinds,
 * dangling references, non-zero reserved fields, bytes no section
 * covers, symbol hash mismatches) is recorded as an anomaly instead;
 * the shipped data has none.  See docs/formats/qbn.org.
 */

/**
 * lf_qbn_file_new_from_bytes:
 * @bytes: the file contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the quest logic, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfQbnFile *
lf_qbn_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_qbn_file_new_from_file:
 * @path: path to a .QBN file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the quest logic, or %NULL
 */
LfQbnFile *
lf_qbn_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_qbn_file_get_section_count:
 * @self: an #LfQbnFile
 * @section: a section
 *
 * Returns: the number of records in @section
 */
guint
lf_qbn_file_get_section_count(
	LfQbnFile    *self,
	LfQbnSection  section
);

/**
 * lf_qbn_file_get_section_offset:
 * @self: an #LfQbnFile
 * @section: a section
 *
 * Returns: the file offset of @section as stored in the header (0 for
 *   an absent symbol table)
 */
guint
lf_qbn_file_get_section_offset(
	LfQbnFile    *self,
	LfQbnSection  section
);

/**
 * lf_qbn_file_get_record_hash:
 * @self: an #LfQbnFile
 * @section: a section with hashed records (item, person, place, clock,
 *   foe or state)
 * @index: a record number
 *
 * Returns: the record's symbol hash, or 0 when out of range
 */
guint32
lf_qbn_file_get_record_hash(
	LfQbnFile    *self,
	LfQbnSection  section,
	guint         index
);

/**
 * lf_qbn_file_find_hash:
 * @self: an #LfQbnFile
 * @section: a section with hashed records
 * @hash: a symbol hash (lf_qbn_hash_symbol())
 *
 * Returns: the first record of @section with @hash, or -1
 */
gint
lf_qbn_file_find_hash(
	LfQbnFile    *self,
	LfQbnSection  section,
	guint32       hash
);

/**
 * lf_qbn_file_get_item:
 * @self: an #LfQbnFile
 * @index: a record number
 *
 * Returns: (transfer none) (nullable): the item, or %NULL when out of
 *   range
 */
const LfQbnItem *
lf_qbn_file_get_item(
	LfQbnFile *self,
	guint      index
);

/**
 * lf_qbn_file_get_person:
 * @self: an #LfQbnFile
 * @index: a record number
 *
 * Returns: (transfer none) (nullable): the person, or %NULL
 */
const LfQbnPerson *
lf_qbn_file_get_person(
	LfQbnFile *self,
	guint      index
);

/**
 * lf_qbn_file_get_place:
 * @self: an #LfQbnFile
 * @index: a record number
 *
 * Returns: (transfer none) (nullable): the place, or %NULL
 */
const LfQbnPlace *
lf_qbn_file_get_place(
	LfQbnFile *self,
	guint      index
);

/**
 * lf_qbn_file_get_clock:
 * @self: an #LfQbnFile
 * @index: a record number
 *
 * Returns: (transfer none) (nullable): the clock, or %NULL
 */
const LfQbnClock *
lf_qbn_file_get_clock(
	LfQbnFile *self,
	guint      index
);

/**
 * lf_qbn_file_get_foe:
 * @self: an #LfQbnFile
 * @index: a record number
 *
 * Returns: (transfer none) (nullable): the foe, or %NULL
 */
const LfQbnFoe *
lf_qbn_file_get_foe(
	LfQbnFile *self,
	guint      index
);

/**
 * lf_qbn_file_get_state:
 * @self: an #LfQbnFile
 * @index: a record number
 *
 * Returns: (transfer none) (nullable): the state, or %NULL
 */
const LfQbnState *
lf_qbn_file_get_state(
	LfQbnFile *self,
	guint      index
);

/**
 * lf_qbn_file_get_action:
 * @self: an #LfQbnFile
 * @index: a record number
 *
 * Returns: (transfer none) (nullable): the action, or %NULL
 */
const LfQbnAction *
lf_qbn_file_get_action(
	LfQbnFile *self,
	guint      index
);

/**
 * lf_qbn_file_get_symbol:
 * @self: an #LfQbnFile
 * @index: a symbol table entry
 *
 * Returns: (transfer none) (nullable): the symbol, or %NULL
 */
const LfQbnSymbol *
lf_qbn_file_get_symbol(
	LfQbnFile *self,
	guint      index
);

/**
 * lf_qbn_file_get_symbol_name:
 * @self: an #LfQbnFile
 * @section: a section
 * @index: a record number
 *
 * Returns: (transfer none) (nullable): the record's name from the debug
 *   symbol table, or %NULL (most files have no symbol table)
 */
const gchar *
lf_qbn_file_get_symbol_name(
	LfQbnFile    *self,
	LfQbnSection  section,
	guint         index
);

/**
 * lf_qbn_file_get_unparsed_bytes:
 * @self: an #LfQbnFile
 *
 * Returns: the number of bytes after the header that no section
 *   covers (gaps and trailing data; 0 for the shipped files)
 */
gsize
lf_qbn_file_get_unparsed_bytes(LfQbnFile *self);

/**
 * lf_qbn_file_get_anomalies:
 * @self: an #LfQbnFile
 *
 * Every deviation from the documented layout found while loading, as
 * "category: detail" strings.  Categories: unknown-opcode,
 * argument-count, argument-kind, inconsistent-reference,
 * dangling-reference, record-index, reserved-nonzero, unparsed-bytes,
 * symbol-hash.
 *
 * Returns: (transfer none) (array zero-terminated=1): the anomalies,
 *   empty for a file that matches the documentation
 */
const gchar * const *
lf_qbn_file_get_anomalies(LfQbnFile *self);

G_END_DECLS

#endif /* LF_QBN_FILE_H */

/*
 * lf-quest-qbn.h - the classic front end: QBN/QRC to the quest IR
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QUEST_QBN_H
#define LF_QUEST_QBN_H

#include <gio/gio.h>
#include "formats/lf-qbn-file.h"
#include "formats/lf-qrc-file.h"
#include "quest/lf-quest.h"

G_BEGIN_DECLS

/**
 * lf_quest_new_from_qbn:
 * @name: the quest name (the file stem, "A0C00Y00")
 * @qbn: the quest logic
 * @qrc: (nullable): the quest text; without it the quest has no
 *   messages and no symbol names recovered from message macros
 * @error: return location for a #GError
 *
 * Builds the IR of a classic quest.  Every item, person, place, clock
 * and foe record becomes a resource (classic attributes carried over);
 * every state becomes a task (global-var when the state mirrors a
 * global variable, standard when actions hang off it, variable
 * otherwise); actions whose first argument is "none" form the headless
 * start-up task, which comes first.  Each action record is mapped to
 * its IR opcode with the arguments reordered into the IR schema;
 * records with several item or state slots (give pc, have item, start
 * task) become one IR action per used slot.  QRC messages are converted
 * to Daggerfall Unity markup (see #LfQuestMessage).
 *
 * Names: the debug symbol table when the file has one, otherwise the
 * QRC macro whose hash matches the record; unnamed states are called
 * "S.NN" and unnamed resources "<kind>.NN" like Template's decompiler
 * does, so names match Daggerfall Unity's scripts where possible.
 *
 * A record the IR cannot hold (a required reference stored as "none",
 * which a few shipped quests have) is dropped and listed by
 * lf_quest_get_warnings().
 *
 * Returns: (transfer full) (nullable): the quest, or %NULL with
 *   %LF_ERROR_INVALID_DATA (an opcode the reader does not know, which
 *   the shipped data never has)
 */
LfQuest *
lf_quest_new_from_qbn(
	const gchar  *name,
	LfQbnFile    *qbn,
	LfQrcFile    *qrc,
	GError      **error
);

/**
 * lf_quest_new_from_arena2:
 * @arena2: path of an ARENA2 directory
 * @name: the quest name ("A0C00Y00", "_BRISIEN"); matched
 *   case-insensitively against NAME.QBN and NAME.QRC
 * @error: return location for a #GError
 *
 * Loads NAME.QBN (required) and NAME.QRC (optional) from @arena2 and
 * calls lf_quest_new_from_qbn().
 *
 * Returns: (transfer full) (nullable): the quest, or %NULL with
 *   %LF_ERROR_NOT_FOUND or a reader error
 */
LfQuest *
lf_quest_new_from_arena2(
	const gchar  *arena2,
	const gchar  *name,
	GError      **error
);

/**
 * lf_quest_qrc_message_lines:
 * @qrc: an #LfQrcFile
 * @index: an entry index
 * @error: return location for a #GError
 *
 * Converts one QRC message to Daggerfall Unity markup lines: text runs
 * joined, a line per new-line or justify code, "<ce>" before centred
 * lines, "<--->" between alternatives (0xff).
 *
 * Returns: (transfer full) (array zero-terminated=1) (nullable): the
 *   lines, or %NULL with the tokenizer's error
 */
gchar **
lf_quest_qrc_message_lines(
	LfQrcFile  *qrc,
	guint       index,
	GError    **error
);

G_END_DECLS

#endif /* LF_QUEST_QBN_H */

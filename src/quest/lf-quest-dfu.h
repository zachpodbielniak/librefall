/*
 * lf-quest-dfu.h - the Daggerfall Unity front end: quest text to the IR
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QUEST_DFU_H
#define LF_QUEST_DFU_H

#include <gio/gio.h>
#include "quest/lf-quest.h"

G_BEGIN_DECLS

/**
 * LfQuestDfuTable:
 * @LF_QUEST_DFU_TABLE_PLACES: Quests-Places (name -> p1, p2, p3)
 * @LF_QUEST_DFU_TABLE_FOES: Quests-Foes (name -> id)
 * @LF_QUEST_DFU_TABLE_ITEMS: Quests-Items (name -> p1 group, p2 index)
 * @LF_QUEST_DFU_TABLE_FACTIONS: Quests-Factions (name -> p1, p2 group
 *   code, p3 faction)
 * @LF_QUEST_DFU_TABLE_GLOBAL_VARS: Quests-GlobalVars (name -> id)
 * @LF_QUEST_DFU_TABLE_STATIC_MESSAGES: Quests-StaticMessages (name -> id)
 * @LF_QUEST_DFU_TABLE_DISEASES: Quests-Diseases (name -> id)
 * @LF_QUEST_DFU_TABLE_SPELLS: Quests-Spells (name -> id)
 * @LF_QUEST_DFU_TABLE_SOUNDS: Quests-Sounds (name -> id)
 *
 * The Daggerfall Unity name tables a quest text needs; the nicks are
 * the file stems' suffixes ("places" for Quests-Places.txt).
 */
typedef enum {
	LF_QUEST_DFU_TABLE_PLACES,
	LF_QUEST_DFU_TABLE_FOES,
	LF_QUEST_DFU_TABLE_ITEMS,
	LF_QUEST_DFU_TABLE_FACTIONS,
	LF_QUEST_DFU_TABLE_GLOBAL_VARS,
	LF_QUEST_DFU_TABLE_STATIC_MESSAGES,
	LF_QUEST_DFU_TABLE_DISEASES,
	LF_QUEST_DFU_TABLE_SPELLS,
	LF_QUEST_DFU_TABLE_SOUNDS
} LfQuestDfuTable;

GType lf_quest_dfu_table_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_DFU_TABLE (lf_quest_dfu_table_get_type())

#define LF_TYPE_QUEST_DFU_TABLES (lf_quest_dfu_tables_get_type())

G_DECLARE_FINAL_TYPE(LfQuestDfuTables, lf_quest_dfu_tables, LF, QUEST_DFU_TABLES, GObject)

/**
 * LfQuestDfuTables:
 *
 * The name tables of a Daggerfall Unity install
 * (StreamingAssets/Tables/Quests-*.txt): the quest text names places,
 * foes, items, factions, global variables, fixed messages, diseases,
 * spells and sounds, and these tables give the numbers the classic
 * data uses.  They are read from the user's Daggerfall Unity install
 * (`quests.dfu-path`), never shipped.  Format: "schema: a,*b,c" names
 * the columns ('*' marks the key), "--" starts a comment line, "//" an
 * inline comment, rows are comma separated; numbers may be hexadecimal
 * ("0xc35a").  Keys are case-sensitive.
 */

/**
 * lf_quest_dfu_tables_new:
 *
 * Returns: (transfer full): empty tables (fill them with
 *   lf_quest_dfu_tables_load_text())
 */
LfQuestDfuTables *
lf_quest_dfu_tables_new(void);

/**
 * lf_quest_dfu_tables_load_text:
 * @self: an #LfQuestDfuTables
 * @table: which table
 * @text: the table file's contents
 * @error: return location for a #GError
 *
 * Parses a table, replacing any earlier contents of @table.
 *
 * Returns: %TRUE on success; %FALSE with %LF_ERROR_INVALID_DATA (no
 *   schema, no key column, a row with the wrong number of fields)
 *   leaves @table unchanged
 */
gboolean
lf_quest_dfu_tables_load_text(
	LfQuestDfuTables  *self,
	LfQuestDfuTable    table,
	const gchar       *text,
	GError           **error
);

/**
 * lf_quest_dfu_tables_new_from_dir:
 * @dir: a Daggerfall Unity Tables directory
 * @error: return location for a #GError
 *
 * Loads every Quests-*.txt table #LfQuestDfuTable names.  The places,
 * foes, items, factions, global variable and static message tables
 * are required; diseases, spells and sounds are optional (actions that
 * name them then keep only the name).
 *
 * Returns: (transfer full) (nullable): the tables, or %NULL with
 *   %LF_ERROR_NOT_FOUND or a parse error
 */
LfQuestDfuTables *
lf_quest_dfu_tables_new_from_dir(
	const gchar  *dir,
	GError      **error
);

/**
 * lf_quest_dfu_tables_has:
 * @self: an #LfQuestDfuTables
 * @table: which table
 * @name: a key
 *
 * Returns: %TRUE when @table has a row keyed @name
 */
gboolean
lf_quest_dfu_tables_has(
	LfQuestDfuTables *self,
	LfQuestDfuTable   table,
	const gchar      *name
);

/**
 * lf_quest_dfu_tables_add_rows:
 * @self: an #LfQuestDfuTables
 * @table: a loaded table
 * @rows: (array zero-terminated=1): rows in the table's schema
 *   ("256, Name_With_Spaces" for the foes)
 * @error: return location for a #GError
 *
 * Daggerfall Unity's Table.AddIntoTable: mods add rows to a loaded
 * table (an enemy pack's foes, quests naming them).  Comment and empty
 * lines are skipped; a row whose key the table has keeps the existing
 * row.
 *
 * Returns: the rows added; 0 with %LF_ERROR_INVALID_DATA (nothing
 *   added) when @table is not loaded or a row does not match its schema
 */
guint
lf_quest_dfu_tables_add_rows(
	LfQuestDfuTables  *self,
	LfQuestDfuTable    table,
	const gchar       *const *rows,
	GError           **error
);

/**
 * lf_quest_dfu_tables_lookup:
 * @self: an #LfQuestDfuTables
 * @table: which table
 * @name: a key
 * @column: a column name ("id", "p1", ...)
 * @value: (out): the column's value as an integer (decimal or 0x hex)
 *
 * Returns: %TRUE when the row and column exist and the value is a
 *   number
 */
gboolean
lf_quest_dfu_tables_lookup(
	LfQuestDfuTables *self,
	LfQuestDfuTable   table,
	const gchar      *name,
	const gchar      *column,
	gint             *value
);

/**
 * lf_quest_dfu_tables_get_row_count:
 * @self: an #LfQuestDfuTables
 * @table: which table
 *
 * Returns: the number of rows of @table (0 when not loaded)
 */
guint
lf_quest_dfu_tables_get_row_count(
	LfQuestDfuTables *self,
	LfQuestDfuTable   table
);

/**
 * lf_quest_dfu_find_tables_dir:
 * @dfu_path: a Daggerfall Unity quest directory (StreamingAssets/Quests),
 *   its StreamingAssets directory, or the install root
 *
 * Returns: (transfer full) (nullable): the Tables directory beside the
 *   quests (StreamingAssets/Tables), or %NULL when none is found
 */
gchar *
lf_quest_dfu_find_tables_dir(const gchar *dfu_path);

/**
 * lf_quest_dfu_find_quests_dir:
 * @dfu_path: a Daggerfall Unity quest directory, its StreamingAssets
 *   directory, or the install root
 *
 * Returns: (transfer full) (nullable): the directory holding the quest
 *   .txt files, or %NULL
 */
gchar *
lf_quest_dfu_find_quests_dir(const gchar *dfu_path);

/**
 * lf_quest_apply_localized:
 * @quest: a quest
 * @text: a Daggerfall Unity localized quest (`NAME-LOC.txt`)
 * @tables: (nullable): the name tables for fixed message names (when
 *   %NULL or lacking the static messages table, Daggerfall Unity's
 *   fixed names QuestorOffer = 1000 .. QuestLogEntry = 1010 and
 *   QuestTimeLapse = 1045 are used)
 * @error: return location for a #GError
 *
 * Parser.ParseLocalized(): a `DisplayName:` header line, then the QRC
 * section's message blocks ("Message:  1011", "QuestorOffer:  [1000]")
 * up to an empty line that ends the block (an empty line followed by
 * more text that is not a block header is a blank line in the
 * message); `-` comment lines are skipped and anything from `QBN:` on
 * is ignored.  Every parsed message replaces the quest's text of that
 * id (lf_quest_set_message()) and the display name replaces the
 * quest's.  The quest is only changed when the whole file parsed.
 *
 * Returns: the number of messages replaced, or -1 with
 *   %LF_ERROR_INVALID_DATA (no display name, no messages, a message id
 *   that is not a number)
 */
gint
lf_quest_apply_localized(
	LfQuest           *quest,
	const gchar       *text,
	LfQuestDfuTables  *tables,
	GError           **error
);

/**
 * lf_quest_new_from_dfu_text:
 * @text: a Daggerfall Unity quest source file's contents
 * @tables: the name tables
 * @faction_id: the quest giver's faction (guild quests), 0 for none
 * @warnings: (out) (optional) (transfer full) (array zero-terminated=1):
 *   what Daggerfall Unity would only log: action lines no template
 *   matches, actions naming symbols the quest does not declare (those
 *   actions are dropped), unknown table names
 * @error: return location for a #GError
 *
 * A port of Daggerfall Unity's quest parser (Questing/Parser.cs,
 * Task.cs, the resource classes and the 82 action templates, MIT):
 * the "quest:" / "displayname:" header, the QRC messages (fixed
 * message names through Quests-StaticMessages), the QBN resources
 * (clock, item, person, foe, place), variables, global variable links,
 * the headless start-up task, standard and "until ... performed" tasks,
 * and every action line matched against the templates in Daggerfall
 * Unity's registration order.  Resources take the classic attribute
 * encoding (#LfQuestResource) so both front ends agree.
 *
 * Returns: (transfer full) (nullable): the quest, or %NULL with
 *   %LF_ERROR_INVALID_DATA where Daggerfall Unity throws (no name, no
 *   QRC or QBN section, a malformed message header, a declaration the
 *   tables cannot resolve, an unknown line signature, a duplicate
 *   symbol)
 */
LfQuest *
lf_quest_new_from_dfu_text(
	const gchar        *text,
	LfQuestDfuTables   *tables,
	gint                faction_id,
	gchar            ***warnings,
	GError            **error
);

/**
 * lf_quest_new_from_dfu_file:
 * @path: a quest .txt file
 * @tables: the name tables
 * @faction_id: the quest giver's faction, 0 for none
 * @warnings: (out) (optional) (transfer full) (array zero-terminated=1):
 *   see lf_quest_new_from_dfu_text()
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the quest, or %NULL
 */
LfQuest *
lf_quest_new_from_dfu_file(
	const gchar        *path,
	LfQuestDfuTables   *tables,
	gint                faction_id,
	gchar            ***warnings,
	GError            **error
);

G_END_DECLS

#endif /* LF_QUEST_DFU_H */

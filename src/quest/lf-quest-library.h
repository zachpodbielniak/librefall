/*
 * lf-quest-library.h - loading quests by name from the selected sources
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QUEST_LIBRARY_H
#define LF_QUEST_LIBRARY_H

#include <glib-object.h>
#include "quest/lf-quest.h"
#include "quest/lf-quest-dfu.h"
#include "quest/lf-quest-machine.h"

G_BEGIN_DECLS

#define LF_TYPE_QUEST_LIBRARY (lf_quest_library_get_type())

G_DECLARE_FINAL_TYPE(LfQuestLibrary, lf_quest_library, LF, QUEST_LIBRARY, GObject)

/**
 * LfQuestLibrary:
 *
 * Finds and builds quests by name according to the quest source mode
 * (the requested `quests.source` option): classic QBN/QRC pairs from
 * ARENA2, Daggerfall Unity quest text from a user-supplied install
 * (`quests.dfu-path`), or classic quests with Daggerfall Unity text
 * overriding the quests it has.  Built quests are cached (the IR is
 * immutable).  lf_quest_library_attach() makes it a machine's loader.
 */

/**
 * lf_quest_library_new:
 * @arena2: (nullable): the ARENA2 directory (required for the qbn and
 *   qbn+dfu-override modes)
 * @dfu_path: (nullable): a Daggerfall Unity install, StreamingAssets or
 *   Quests directory (required for the dfu mode, optional for
 *   qbn+dfu-override)
 * @mode: where quests come from
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the library, or %NULL with
 *   %LF_ERROR_CONFIG (a source the mode needs is missing) or a table
 *   error
 */
LfQuestLibrary *
lf_quest_library_new(
	const gchar        *arena2,
	const gchar        *dfu_path,
	LfQuestSourceMode   mode,
	GError            **error
);

/**
 * lf_quest_library_get_mode:
 * @self: an #LfQuestLibrary
 *
 * Returns: the source mode
 */
LfQuestSourceMode
lf_quest_library_get_mode(LfQuestLibrary *self);

/**
 * lf_quest_library_get_tables:
 * @self: an #LfQuestLibrary
 *
 * Returns: (transfer none) (nullable): the Daggerfall Unity tables, or
 *   %NULL without a Daggerfall Unity install
 */
LfQuestDfuTables *
lf_quest_library_get_tables(LfQuestLibrary *self);

/**
 * lf_quest_library_has:
 * @self: an #LfQuestLibrary
 * @name: a quest name
 *
 * Returns: %TRUE when a source the mode uses has @name
 */
gboolean
lf_quest_library_has(
	LfQuestLibrary *self,
	const gchar    *name
);

/**
 * lf_quest_library_list:
 * @self: an #LfQuestLibrary
 *
 * Returns: (transfer full) (array zero-terminated=1): every quest name
 *   the mode can load, sorted, upper case
 */
gchar **
lf_quest_library_list(LfQuestLibrary *self);

/**
 * lf_quest_library_load:
 * @self: an #LfQuestLibrary
 * @name: a quest name (case-insensitive)
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the quest, or %NULL with
 *   %LF_ERROR_NOT_FOUND or a front end error
 */
LfQuest *
lf_quest_library_load(
	LfQuestLibrary  *self,
	const gchar     *name,
	GError         **error
);

/**
 * lf_quest_library_relocalize:
 * @self: a library
 *
 * G7: puts the text of the language now (a translation pack's
 * Text/Quests/NAME-LOC.txt, else the quest's own) over every quest this
 * library loaded, in place: the quests a machine runs are these objects, so
 * their messages and names change at once (the library does this itself
 * when #LfL10n changes).  Messages already shown stay as they were.
 *
 * Returns: the quests re-texted
 */
guint
lf_quest_library_relocalize(LfQuestLibrary *self);

/**
 * lf_quest_library_attach:
 * @self: an #LfQuestLibrary
 * @machine: a quest machine
 *
 * Makes @self the loader of @machine (the machine keeps a reference).
 */
void
lf_quest_library_attach(
	LfQuestLibrary *self,
	LfQuestMachine *machine
);

G_END_DECLS

#endif /* LF_QUEST_LIBRARY_H */

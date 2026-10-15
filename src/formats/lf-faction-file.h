/*
 * lf-faction-file.h - Daggerfall FACTION.TXT faction tree reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FACTION_FILE_H
#define LF_FACTION_FILE_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_FACTION_FIRST_RESOLVED_ID:
 *
 * The id given to the first faction whose id duplicates an earlier one;
 * later duplicates count up from here (the unmodded FACTION.TXT repeats
 * ids).
 */
#define LF_FACTION_FIRST_RESOLVED_ID (980)

#define LF_TYPE_FACTION_DATA (lf_faction_data_get_type())

/**
 * LfFactionData:
 * @id: faction id (after duplicate resolution)
 * @parent: parent faction id, 0 for a root
 * @type: faction type (0 daedra, 1 god, 2 group, 3 subgroup, ...)
 * @name: (nullable): the name, %NULL when the block has none
 * @rep: starting reputation
 * @summon: summoning flag / cost
 * @region: 0-based region, -1 for none
 * @power: power
 * @flags: flags (several "flags:" lines are OR-ed)
 * @ruler: ruler
 * @ally1: first ally id, 0 for none
 * @ally2: second ally id
 * @ally3: third ally id
 * @enemy1: first enemy id, 0 for none
 * @enemy2: second enemy id
 * @enemy3: third enemy id
 * @face: face
 * @race: race, -1 for any
 * @flat1: male (or only) flat as archive << 7 | record, 0 for none
 * @flat2: female flat, equal to @flat1 when only one is given
 * @sgroup: social group
 * @ggroup: guild group
 * @minf: minimum NPC count
 * @maxf: maximum NPC count
 * @vam: vampire clan
 * @rank: rank
 *
 * One faction as read from FACTION.TXT (DFU's FactionFile.FactionData
 * without the run-time ruler seed and power bonus).  A boxed type.
 */
typedef struct {
	gint    id;
	gint    parent;
	gint    type;
	gchar  *name;
	gint    rep;
	gint    summon;
	gint    region;
	gint    power;
	gint    flags;
	gint    ruler;
	gint    ally1;
	gint    ally2;
	gint    ally3;
	gint    enemy1;
	gint    enemy2;
	gint    enemy3;
	gint    face;
	gint    race;
	gint    flat1;
	gint    flat2;
	gint    sgroup;
	gint    ggroup;
	gint    minf;
	gint    maxf;
	gint    vam;
	gint    rank;
} LfFactionData;

GType
lf_faction_data_get_type(void) G_GNUC_CONST;

/**
 * lf_faction_data_copy:
 * @data: an #LfFactionData
 *
 * Returns: (transfer full): a deep copy
 */
LfFactionData *
lf_faction_data_copy(const LfFactionData *data);

/**
 * lf_faction_data_free:
 * @data: (nullable): an #LfFactionData
 */
void
lf_faction_data_free(LfFactionData *data);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfFactionData, lf_faction_data_free)

/**
 * lf_faction_flat_archive:
 * @flat: a packed flat value (#LfFactionData.flat1 / flat2)
 *
 * Returns: the TEXTURE archive of the flat
 */
gint
lf_faction_flat_archive(gint flat);

/**
 * lf_faction_flat_record:
 * @flat: a packed flat value
 *
 * Returns: the record within the archive
 */
gint
lf_faction_flat_record(gint flat);

#define LF_TYPE_FACTION_FILE (lf_faction_file_get_type())

G_DECLARE_FINAL_TYPE(LfFactionFile, lf_faction_file, LF, FACTION_FILE, GObject)

/**
 * LfFactionFile:
 *
 * FACTION.TXT: a text tree of factions.  Each block starts at a line
 * containing '#' followed by the id; its indentation in tabs gives the
 * depth, and "tag: value" lines fill the fields.  ';' lines are
 * comments.
 *
 * Ported from Daggerfall Unity's FactionFile (MIT).
 */

/**
 * lf_faction_file_new_from_bytes:
 * @bytes: the file contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the factions, or %NULL with
 *   %LF_ERROR_INVALID_DATA (an unknown tag, a non-numeric value, more
 *   than three allies, enemies or flats, a malformed line)
 */
LfFactionFile *
lf_faction_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_faction_file_new_from_file:
 * @path: path to FACTION.TXT
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the factions, or %NULL
 */
LfFactionFile *
lf_faction_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_faction_file_get_count:
 * @self: an #LfFactionFile
 *
 * Returns: the number of factions
 */
guint
lf_faction_file_get_count(LfFactionFile *self);

/**
 * lf_faction_file_get_faction:
 * @self: an #LfFactionFile
 * @index: a faction index in file order
 *
 * Returns: (transfer none) (nullable): the faction, %NULL when out of
 *   range
 */
const LfFactionData *
lf_faction_file_get_faction(
	LfFactionFile *self,
	guint          index
);

/**
 * lf_faction_file_lookup:
 * @self: an #LfFactionFile
 * @id: a faction id
 *
 * Returns: (transfer none) (nullable): the faction, %NULL when absent
 */
const LfFactionData *
lf_faction_file_lookup(
	LfFactionFile *self,
	gint           id
);

/**
 * lf_faction_file_lookup_name:
 * @self: an #LfFactionFile
 * @name: a faction name (exact match)
 *
 * Returns: the id of the first faction with @name, or -1
 */
gint
lf_faction_file_lookup_name(
	LfFactionFile *self,
	const gchar   *name
);

/**
 * lf_faction_file_get_children:
 * @self: an #LfFactionFile
 * @id: a faction id
 *
 * The factions whose parent is @id, in file order (DFU's
 * RelinkChildren()).
 *
 * Returns: (transfer full) (element-type gint): the child ids
 */
GArray *
lf_faction_file_get_children(
	LfFactionFile *self,
	gint           id
);

G_END_DECLS

#endif /* LF_FACTION_FILE_H */

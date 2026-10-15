/*
 * lf-rumor-file.h - Daggerfall RUMOR.DAT reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_RUMOR_FILE_H
#define LF_RUMOR_FILE_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_RUMOR_HEADER_SIZE:
 *
 * Bytes of a rumor record before its text.
 */
#define LF_RUMOR_HEADER_SIZE (34)

/**
 * LfRumorType:
 * @LF_RUMOR_TYPE_PLAGUE: plague
 * @LF_RUMOR_TYPE_FAMINE: famine
 * @LF_RUMOR_TYPE_WITCH_BURNINGS: witch burnings
 * @LF_RUMOR_TYPE_CRIME_WAVE: crime wave
 * @LF_RUMOR_TYPE_NEW_RULER: new ruler
 * @LF_RUMOR_TYPE_PERSECUTED_TEMPLE: persecuted temple
 * @LF_RUMOR_TYPE_ALLIANCE_SIGN: alliance signed
 * @LF_RUMOR_TYPE_ENEMY_SIGN: factions became enemies
 * @LF_RUMOR_TYPE_WAR_SIGN: war declared
 * @LF_RUMOR_TYPE_FACTION: a faction rumor
 *
 * The known values of #LfRumorRecord.type (DFU's RumorFile.RumorTypes).
 * Other values occur; the field keeps the raw number.
 */
typedef enum {
	LF_RUMOR_TYPE_PLAGUE = 4,
	LF_RUMOR_TYPE_FAMINE = 7,
	LF_RUMOR_TYPE_WITCH_BURNINGS = 10,
	LF_RUMOR_TYPE_CRIME_WAVE = 11,
	LF_RUMOR_TYPE_NEW_RULER = 12,
	LF_RUMOR_TYPE_PERSECUTED_TEMPLE = 18,
	LF_RUMOR_TYPE_ALLIANCE_SIGN = 26,
	LF_RUMOR_TYPE_ENEMY_SIGN = 27,
	LF_RUMOR_TYPE_WAR_SIGN = 28,
	LF_RUMOR_TYPE_FACTION = 100
} LfRumorType;

GType lf_rumor_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RUMOR_TYPE (lf_rumor_type_get_type())

#define LF_TYPE_RUMOR_RECORD (lf_rumor_record_get_type())

/**
 * LfRumorRecord:
 * @faction1: first faction id
 * @faction2: second faction id
 * @type: rumor type (see #LfRumorType)
 * @region: region id
 * @flags: flags
 * @quest_id: quest id
 * @quest_name: the quest name (9-byte field)
 * @unknown: an unidentified u16
 * @npc_id: NPC id
 * @time_limit: time limit
 * @text: the rumor text, a TEXT.RSC-style token stream
 *
 * One record of RUMOR.DAT.  A boxed type.
 */
typedef struct {
	guint16  faction1;
	guint16  faction2;
	guint32  type;
	guint8   region;
	guint8   flags;
	guint8   quest_id;
	gchar   *quest_name;
	guint16  unknown;
	guint32  npc_id;
	guint32  time_limit;
	GBytes  *text;
} LfRumorRecord;

GType
lf_rumor_record_get_type(void) G_GNUC_CONST;

/**
 * lf_rumor_record_copy:
 * @record: an #LfRumorRecord
 *
 * Returns: (transfer full): a copy (the text bytes are shared)
 */
LfRumorRecord *
lf_rumor_record_copy(const LfRumorRecord *record);

/**
 * lf_rumor_record_free:
 * @record: (nullable): an #LfRumorRecord
 */
void
lf_rumor_record_free(LfRumorRecord *record);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfRumorRecord, lf_rumor_record_free)

/**
 * lf_rumor_record_get_tokens:
 * @record: an #LfRumorRecord
 * @error: return location for a #GError
 *
 * Tokenizes the whole text with lf_text_rsc_parse_tokens().
 *
 * Returns: (transfer full) (element-type LfTextToken) (nullable): the
 *   tokens, or %NULL
 */
GPtrArray *
lf_rumor_record_get_tokens(
	const LfRumorRecord  *record,
	GError              **error
);

#define LF_TYPE_RUMOR_FILE (lf_rumor_file_get_type())

G_DECLARE_FINAL_TYPE(LfRumorFile, lf_rumor_file, LF, RUMOR_FILE, GObject)

/**
 * LfRumorFile:
 *
 * RUMOR.DAT: the rumor mill of a classic save game (SAVEn/RUMOR.DAT).
 * Records are packed back to back: a 34-byte header ending in the text
 * length, then the text.
 *
 * Ported from Daggerfall Unity's RumorFile (MIT).
 */

/**
 * lf_rumor_file_new_from_bytes:
 * @bytes: the file contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the rumors, or %NULL with
 *   %LF_ERROR_INVALID_DATA (a truncated header or text)
 */
LfRumorFile *
lf_rumor_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_rumor_file_new_from_file:
 * @path: path to RUMOR.DAT
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the rumors, or %NULL
 */
LfRumorFile *
lf_rumor_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_rumor_file_get_count:
 * @self: an #LfRumorFile
 *
 * Returns: the number of records
 */
guint
lf_rumor_file_get_count(LfRumorFile *self);

/**
 * lf_rumor_file_get_record:
 * @self: an #LfRumorFile
 * @index: a record index
 *
 * Returns: (transfer none) (nullable): the record, %NULL when out of
 *   range
 */
const LfRumorRecord *
lf_rumor_file_get_record(
	LfRumorFile *self,
	guint        index
);

G_END_DECLS

#endif /* LF_RUMOR_FILE_H */

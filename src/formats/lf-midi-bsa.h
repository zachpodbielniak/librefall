/*
 * lf-midi-bsa.h - Daggerfall MIDI.BSA song archive
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MIDI_BSA_H
#define LF_MIDI_BSA_H

#include <gio/gio.h>
#include "lf-types.h"
#include "formats/lf-bsa-file.h"
#include "formats/lf-hmi-file.h"

G_BEGIN_DECLS

#define LF_TYPE_MIDI_BSA (lf_midi_bsa_get_type())

G_DECLARE_FINAL_TYPE(LfMidiBsa, lf_midi_bsa, LF, MIDI_BSA, GObject)

/**
 * LfMidiBsa:
 *
 * MIDI.BSA: a name-directory BSA archive of 131 HMI songs ("D1.HMI",
 * "TAVERN.HMI", ...).  Each song also has the name Daggerfall Unity's
 * SongFiles enumeration gives it: "song_" followed by the lower-cased
 * record name without its extension ("song_d1", "song_tavern"), which
 * is also what quest scripts use.
 */

/**
 * lf_midi_bsa_new_from_bytes:
 * @bytes: the archive
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the song archive, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfMidiBsa *
lf_midi_bsa_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_midi_bsa_new_from_file:
 * @path: path to MIDI.BSA
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the song archive, or %NULL
 */
LfMidiBsa *
lf_midi_bsa_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_midi_bsa_get_bsa_file:
 * @self: an #LfMidiBsa
 *
 * Returns: (transfer none): the underlying archive
 */
LfBsaFile *
lf_midi_bsa_get_bsa_file(LfMidiBsa *self);

/**
 * lf_midi_bsa_get_count:
 * @self: an #LfMidiBsa
 *
 * Returns: the number of songs
 */
guint
lf_midi_bsa_get_count(LfMidiBsa *self);

/**
 * lf_midi_bsa_get_record_name:
 * @self: an #LfMidiBsa
 * @index: a song index
 *
 * Returns: (transfer none) (nullable): the record name ("D1.HMI"), or
 *   %NULL
 */
const gchar *
lf_midi_bsa_get_record_name(
	LfMidiBsa *self,
	guint      index
);

/**
 * lf_midi_bsa_get_song_name:
 * @self: an #LfMidiBsa
 * @index: a song index
 *
 * Returns: (transfer full) (nullable): the DFU song name ("song_d1"),
 *   or %NULL
 */
gchar *
lf_midi_bsa_get_song_name(
	LfMidiBsa *self,
	guint      index
);

/**
 * lf_midi_bsa_find_song:
 * @self: an #LfMidiBsa
 * @name: a song name ("song_d1"), stem ("d1") or record name
 *   ("D1.HMI"), compared case-insensitively
 *
 * Returns: the song index, or -1
 */
gint
lf_midi_bsa_find_song(
	LfMidiBsa   *self,
	const gchar *name
);

/**
 * lf_midi_bsa_get_hmi:
 * @self: an #LfMidiBsa
 * @index: a song index
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the parsed song, or %NULL with
 *   %LF_ERROR_NOT_FOUND or %LF_ERROR_INVALID_DATA
 */
LfHmiFile *
lf_midi_bsa_get_hmi(
	LfMidiBsa  *self,
	guint       index,
	GError    **error
);

/**
 * lf_midi_bsa_get_smf:
 * @self: an #LfMidiBsa
 * @index: a song index
 * @error: return location for a #GError
 *
 * The song converted with lf_hmi_file_to_smf().
 *
 * Returns: (transfer full) (nullable): a Standard MIDI File, or %NULL
 */
GBytes *
lf_midi_bsa_get_smf(
	LfMidiBsa  *self,
	guint       index,
	GError    **error
);

G_END_DECLS

#endif /* LF_MIDI_BSA_H */

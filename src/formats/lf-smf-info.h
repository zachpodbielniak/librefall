/*
 * lf-smf-info.h - strict Standard MIDI File parser and statistics
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SMF_INFO_H
#define LF_SMF_INFO_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_SMF_DEFAULT_TEMPO:
 *
 * Microseconds per quarter note before the first tempo event (120 BPM).
 */
#define LF_SMF_DEFAULT_TEMPO (500000)

#define LF_TYPE_SMF_INFO (lf_smf_info_get_type())

G_DECLARE_FINAL_TYPE(LfSmfInfo, lf_smf_info, LF, SMF_INFO, GObject)

/**
 * LfSmfInfo:
 *
 * The result of parsing a Standard MIDI File strictly: the header must
 * be a 6-byte MThd, exactly the announced number of MTrk chunks must
 * follow with nothing after them, and every track must end with an
 * end-of-track meta event that is the last event of its chunk.  Used
 * to validate lf_hmi_to_smf() output and to summarise songs in
 * lf-dump.
 *
 * Statistics: notes per channel and per (channel, program), notes left
 * sounding at the end of their track, the length in ticks and the
 * duration in seconds following every tempo event.
 */

/**
 * lf_smf_info_new_from_bytes:
 * @smf: a Standard MIDI File
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the summary, or %NULL with
 *   %LF_ERROR_INVALID_DATA describing the first structural error
 */
LfSmfInfo *
lf_smf_info_new_from_bytes(
	GBytes  *smf,
	GError **error
);

/**
 * lf_smf_info_get_format:
 * @self: an #LfSmfInfo
 *
 * Returns: the SMF format (0, 1 or 2)
 */
guint
lf_smf_info_get_format(LfSmfInfo *self);

/**
 * lf_smf_info_get_track_count:
 * @self: an #LfSmfInfo
 *
 * Returns: the number of MTrk chunks
 */
guint
lf_smf_info_get_track_count(LfSmfInfo *self);

/**
 * lf_smf_info_get_division:
 * @self: an #LfSmfInfo
 *
 * Returns: ticks per quarter note (SMPTE timing is rejected)
 */
guint
lf_smf_info_get_division(LfSmfInfo *self);

/**
 * lf_smf_info_get_initial_tempo:
 * @self: an #LfSmfInfo
 *
 * Returns: microseconds per quarter note at tick 0
 */
guint
lf_smf_info_get_initial_tempo(LfSmfInfo *self);

/**
 * lf_smf_info_get_event_count:
 * @self: an #LfSmfInfo
 *
 * Returns: the number of events in all tracks, end-of-track included
 */
guint
lf_smf_info_get_event_count(LfSmfInfo *self);

/**
 * lf_smf_info_get_length:
 * @self: an #LfSmfInfo
 *
 * Returns: the tick of the latest end-of-track event
 */
guint
lf_smf_info_get_length(LfSmfInfo *self);

/**
 * lf_smf_info_get_duration:
 * @self: an #LfSmfInfo
 *
 * Returns: lf_smf_info_get_length() in seconds, following the tempo map
 */
gdouble
lf_smf_info_get_duration(LfSmfInfo *self);

/**
 * lf_smf_info_get_note_count:
 * @self: an #LfSmfInfo
 * @channel: a MIDI channel (0-15), or -1 for all channels
 *
 * Returns: the number of note-ons with a non-zero velocity
 */
guint
lf_smf_info_get_note_count(
	LfSmfInfo *self,
	gint       channel
);

/**
 * lf_smf_info_get_program_note_count:
 * @self: an #LfSmfInfo
 * @channel: a MIDI channel (0-15)
 * @program: a program number (0-127)
 *
 * Notes played on @channel while @program was selected there (notes
 * before any program change count as program 0).
 *
 * Returns: the note count
 */
guint
lf_smf_info_get_program_note_count(
	LfSmfInfo *self,
	guint      channel,
	guint      program
);

/**
 * lf_smf_info_get_hanging_note_count:
 * @self: an #LfSmfInfo
 *
 * Returns: notes still sounding when their track ended (a well-formed
 *   conversion has none)
 */
guint
lf_smf_info_get_hanging_note_count(LfSmfInfo *self);

/**
 * lf_smf_info_get_marker_count:
 * @self: an #LfSmfInfo
 * @text: (nullable): only count markers with this text, or %NULL for all
 *
 * Returns: the number of marker meta events (type 6)
 */
guint
lf_smf_info_get_marker_count(
	LfSmfInfo   *self,
	const gchar *text
);

G_END_DECLS

#endif /* LF_SMF_INFO_H */

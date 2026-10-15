/*
 * lf-hmi-file.h - HMI (Human Machine Interfaces SOS) song reader and
 *                 HMI to Standard MIDI File converter
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_HMI_FILE_H
#define LF_HMI_FILE_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_HMI_SMF_DIVISION:
 *
 * Ticks per quarter note of the Standard MIDI Files lf_hmi_to_smf()
 * writes.  The tempo meta event is chosen so one SMF tick is one HMI
 * tick, so event times are copied unchanged.
 */
#define LF_HMI_SMF_DIVISION (60)

/**
 * LF_HMI_LOOP_START_MARKER:
 *
 * Text of the marker meta event lf_hmi_to_smf() writes where the HMI
 * song's loop begins (the convention understood by libADLMIDI and
 * other players).
 */
#define LF_HMI_LOOP_START_MARKER "loopStart"

/**
 * LF_HMI_LOOP_END_MARKER:
 *
 * Text of the marker meta event written where the HMI loop ends.
 */
#define LF_HMI_LOOP_END_MARKER "loopEnd"

#define LF_TYPE_HMI_FILE (lf_hmi_file_get_type())

G_DECLARE_FINAL_TYPE(LfHmiFile, lf_hmi_file, LF, HMI_FILE, GObject)

/**
 * LfHmiFile:
 *
 * An HMI song ("HMI-MIDISONG061595"), the music format of the Human
 * Machine Interfaces Sound Operating System used by Daggerfall; every
 * record of MIDI.BSA is one.
 *
 * An HMI song is MIDI in a different container: a song header with a
 * track offset table, and one "HMI-MIDITRACK" chunk per track whose
 * event stream uses MIDI status bytes, running status and
 * variable-length delta times, except that a note-on carries its
 * duration (a variable-length tick count) instead of being paired with
 * a note-off, and that 0xFE introduces SOS driver events (loop points,
 * branch data).  The whole song is parsed and validated when it is
 * opened.
 *
 * Written from public format descriptions; see docs/formats/hmi.org.
 */

/**
 * lf_hmi_file_new_from_bytes:
 * @bytes: the HMI song
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the song, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the header, a track or an event is
 *   malformed
 */
LfHmiFile *
lf_hmi_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_hmi_file_new_from_file:
 * @path: path to an .HMI file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the song, or %NULL
 */
LfHmiFile *
lf_hmi_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_hmi_file_get_ticks_per_second:
 * @self: an #LfHmiFile
 *
 * Returns: the song's timebase in ticks per second (120 in every
 *   Daggerfall song)
 */
guint
lf_hmi_file_get_ticks_per_second(LfHmiFile *self);

/**
 * lf_hmi_file_get_track_count:
 * @self: an #LfHmiFile
 *
 * Returns: the number of tracks
 */
guint
lf_hmi_file_get_track_count(LfHmiFile *self);

/**
 * lf_hmi_file_get_track_event_count:
 * @self: an #LfHmiFile
 * @track: a track index
 *
 * Returns: the number of events in @track (excluding end of track),
 *   or 0
 */
guint
lf_hmi_file_get_track_event_count(
	LfHmiFile *self,
	guint      track
);

/**
 * lf_hmi_file_get_note_count:
 * @self: an #LfHmiFile
 *
 * Returns: the number of notes (note-ons with a non-zero velocity) in
 *   the whole song
 */
guint
lf_hmi_file_get_note_count(LfHmiFile *self);

/**
 * lf_hmi_file_get_length:
 * @self: an #LfHmiFile
 *
 * Returns: the song length in ticks: the latest event or note end in
 *   any track
 */
guint
lf_hmi_file_get_length(LfHmiFile *self);

/**
 * lf_hmi_file_get_duration:
 * @self: an #LfHmiFile
 *
 * Returns: the song length in seconds
 */
gdouble
lf_hmi_file_get_duration(LfHmiFile *self);

/**
 * lf_hmi_file_get_loop_start:
 * @self: an #LfHmiFile
 *
 * Returns: the tick of the song's earliest loop start event, or -1
 *   when the song has none
 */
gint
lf_hmi_file_get_loop_start(LfHmiFile *self);

/**
 * lf_hmi_file_get_loop_end:
 * @self: an #LfHmiFile
 *
 * Returns: the tick of the song's latest loop end event, or -1
 */
gint
lf_hmi_file_get_loop_end(LfHmiFile *self);

/**
 * lf_hmi_file_to_smf:
 * @self: an #LfHmiFile
 *
 * Converts the song to a format 1 Standard MIDI File: a conductor
 * track (tempo, and %LF_HMI_LOOP_START_MARKER / %LF_HMI_LOOP_END_MARKER
 * markers at lf_hmi_file_get_loop_start() and
 * lf_hmi_file_get_loop_end()) followed by one track per HMI track.
 * Note durations become explicit note-offs, SOS controllers 102-119
 * (driver commands with no General MIDI meaning) and 0xFE driver
 * events are dropped, and every track ends with an end-of-track meta
 * event after its last note-off.
 *
 * Returns: (transfer full): the SMF image
 */
GBytes *
lf_hmi_file_to_smf(LfHmiFile *self);

/**
 * lf_hmi_to_smf:
 * @hmi: an HMI song
 * @error: return location for a #GError
 *
 * Parses @hmi and converts it with lf_hmi_file_to_smf().
 *
 * Returns: (transfer full) (nullable): the SMF image, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
GBytes *
lf_hmi_to_smf(
	GBytes  *hmi,
	GError **error
);

G_END_DECLS

#endif /* LF_HMI_FILE_H */

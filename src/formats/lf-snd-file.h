/*
 * lf-snd-file.h - Daggerfall DAGGER.SND reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SND_FILE_H
#define LF_SND_FILE_H

#include <gio/gio.h>
#include "lf-types.h"
#include "formats/lf-bsa-file.h"

G_BEGIN_DECLS

/**
 * LF_SND_SAMPLE_RATE:
 *
 * Sample rate of every DAGGER.SND record, in Hz.  Samples are mono,
 * unsigned 8-bit PCM.
 */
#define LF_SND_SAMPLE_RATE (11025)

/**
 * LF_SND_WAV_HEADER_SIZE:
 *
 * Size of the RIFF/WAVE header lf_snd_file_get_wav() prepends.
 */
#define LF_SND_WAV_HEADER_SIZE (44)

#define LF_TYPE_SND_FILE (lf_snd_file_get_type())

G_DECLARE_FINAL_TYPE(LfSndFile, lf_snd_file, LF, SND_FILE, GObject)

/**
 * LfSndFile:
 *
 * DAGGER.SND: a number-directory BSA archive whose records are raw
 * sound effects (mono, unsigned 8-bit PCM at %LF_SND_SAMPLE_RATE Hz).
 * Records are addressed by index or by the sound id stored in the BSA
 * directory.
 *
 * Ported from Daggerfall Unity's SndFile and DFSound (MIT).
 */

/**
 * lf_snd_file_new_from_bytes:
 * @bytes: the archive
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the sound archive, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfSndFile *
lf_snd_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_snd_file_new_from_file:
 * @path: path to DAGGER.SND
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the sound archive, or %NULL
 */
LfSndFile *
lf_snd_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_snd_file_get_bsa_file:
 * @self: an #LfSndFile
 *
 * Returns: (transfer none): the underlying archive
 */
LfBsaFile *
lf_snd_file_get_bsa_file(LfSndFile *self);

/**
 * lf_snd_file_get_count:
 * @self: an #LfSndFile
 *
 * Returns: the number of sound records
 */
guint
lf_snd_file_get_count(LfSndFile *self);

/**
 * lf_snd_file_get_record_id:
 * @self: an #LfSndFile
 * @index: a record index
 *
 * Returns: the sound id of record @index, or 0
 */
guint32
lf_snd_file_get_record_id(
	LfSndFile *self,
	guint      index
);

/**
 * lf_snd_file_get_record_index:
 * @self: an #LfSndFile
 * @id: a sound id
 *
 * Returns: the index of the first record with @id, or -1
 */
gint
lf_snd_file_get_record_index(
	LfSndFile *self,
	guint32    id
);

/**
 * lf_snd_file_get_samples:
 * @self: an #LfSndFile
 * @index: a record index
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the raw unsigned 8-bit samples
 *   (possibly empty), or %NULL with %LF_ERROR_NOT_FOUND
 */
GBytes *
lf_snd_file_get_samples(
	LfSndFile  *self,
	guint       index,
	GError    **error
);

/**
 * lf_snd_file_get_wav:
 * @self: an #LfSndFile
 * @index: a record index
 * @error: return location for a #GError
 *
 * The record as a complete WAV file: the 44-byte PCM header DFU builds
 * (1 channel, 8 bits, 11025 Hz) followed by the samples.
 *
 * Returns: (transfer full) (nullable): the WAV image, or %NULL with
 *   %LF_ERROR_NOT_FOUND
 */
GBytes *
lf_snd_file_get_wav(
	LfSndFile  *self,
	guint       index,
	GError    **error
);

G_END_DECLS

#endif /* LF_SND_FILE_H */

/*
 * lf-mp3.h - MPEG audio files: probing and decoding replacement audio
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps unit G8 (U9.2 / U14.6).  Immersive Footsteps' clips and Daggerfall
 * Unity's MPEG AudioClips are `.mp3` files.  The probe walks the frames
 * (ISO/IEC 11172-3 and 13818-3 headers, an ID3v2 tag skipped) for the
 * rate, channels and length without decoding; the decoder turns a file
 * into the PCM WAV image the sound library hands out, through libregnum's
 * LrgWaveData over raylib's raudio (dr_mp3 by David Reid, public domain
 * or MIT-0, unmodified; see docs/mods/loose-files.org).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MP3_H
#define LF_MP3_H

#include <glib.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * lf_mp3_probe:
 * @data: the file's contents
 * @out_rate: (out) (optional): the sample rate in Hz
 * @out_channels: (out) (optional): the channel count
 * @out_duration: (out) (optional): the length in seconds (the frames'
 *   samples over the rate)
 * @error: return location for a #GError
 *
 * Checks that @data is an MPEG audio stream (after an optional ID3v2
 * tag) and reads its rate, channels and length from the frame headers.
 * The audio itself is not decoded.
 *
 * Returns: %TRUE for a usable file; %FALSE with %LF_ERROR_INVALID_DATA
 *   (no frame, free-format or reserved header values)
 */
gboolean
lf_mp3_probe(
	GBytes   *data,
	guint    *out_rate,
	guint    *out_channels,
	gdouble  *out_duration,
	GError  **error
);

/**
 * lf_mp3_to_wav:
 * @data: an MPEG audio file's contents
 * @error: return location for a #GError
 *
 * Probes, then decodes the whole file into a 16-bit PCM RIFF WAV image
 * with the file's rate and channels.
 *
 * Returns: (transfer full) (nullable): the WAV image, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
GBytes *
lf_mp3_to_wav(
	GBytes  *data,
	GError **error
);

/**
 * lf_pcm_to_wav:
 * @samples: interleaved float samples (-1 .. 1)
 * @count: the number of samples (frames times channels)
 * @rate: the sample rate in Hz
 * @channels: the channel count
 *
 * Packs @samples into a 16-bit PCM RIFF WAV image.
 *
 * Returns: (transfer full): the WAV image
 */
GBytes *
lf_pcm_to_wav(
	const gfloat *samples,
	gsize         count,
	guint         rate,
	guint         channels
);

G_END_DECLS

#endif /* LF_MP3_H */

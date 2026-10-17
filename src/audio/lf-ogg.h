/*
 * lf-ogg.h - Ogg Vorbis files: probing and decoding replacement audio
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 unit U9.1.  Daggerfall Unity packs replace songs with `.ogg` files
 * and may replace sound clips with them; the probe validates a file and
 * reads its length without decoding it (the music player's headless
 * clock and the malformed-file checks), the decoder turns one into the
 * PCM WAV image the sound library hands out.  See
 * docs/mods/loose-files.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_OGG_H
#define LF_OGG_H

#include <glib.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * lf_ogg_vorbis_probe:
 * @data: the file's contents
 * @out_rate: (out) (optional): the sample rate in Hz
 * @out_channels: (out) (optional): the channel count
 * @out_duration: (out) (optional): the length in seconds (the granule
 *   position of the stream's last page over the sample rate)
 * @error: return location for a #GError
 *
 * Checks that @data is an Ogg stream whose first packet is a Vorbis
 * identification header and reads its rate, channels and length.  The
 * audio itself is not decoded.
 *
 * Returns: %TRUE for a usable file; %FALSE with %LF_ERROR_INVALID_DATA
 *   (not Ogg, not Vorbis, truncated, no rate or channels)
 */
gboolean
lf_ogg_vorbis_probe(
	GBytes   *data,
	guint    *out_rate,
	guint    *out_channels,
	gdouble  *out_duration,
	GError  **error
);

/**
 * lf_ogg_vorbis_to_wav:
 * @data: an Ogg Vorbis file's contents
 * @error: return location for a #GError
 *
 * Decodes the whole file (libregnum's LrgWaveData over raylib's
 * stb_vorbis) into a 16-bit PCM RIFF WAV image with the file's rate and
 * channels.
 *
 * Returns: (transfer full) (nullable): the WAV image, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
GBytes *
lf_ogg_vorbis_to_wav(
	GBytes  *data,
	GError **error
);

G_END_DECLS

#endif /* LF_OGG_H */

/*
 * lf-audio-muffle-private.h - low-passed copies of clips for occluded voices
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps unit G8 (U14.6).  raudio's per-sound processors carry no user data
 * and a voice is an alias of shared samples, so a voice behind a wall
 * cannot be filtered while it plays; it is started from a muffled copy of
 * its clip instead (made once per clip and strength).  Not installed and
 * not introspected.
 */

#ifndef LF_AUDIO_MUFFLE_PRIVATE_H
#define LF_AUDIO_MUFFLE_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>

G_BEGIN_DECLS

/*
 * lf_audio_muffle_wave:
 * @wave: a decoded clip
 * @cutoff: the low-pass cut-off in Hz (clamped to 80 .. half the clip's rate)
 * @error: return location for a #GError
 *
 * A copy of @wave through libregnum's LrgLowPass (a resonant-free two-pole
 * filter run offline over the whole clip), as 32-bit float samples with the
 * clip's rate and channels.
 *
 * Returns: (transfer full) (nullable): the muffled clip, or %NULL with
 *   %LF_ERROR_INVALID_DATA for a clip without samples
 */
LrgWaveData *
lf_audio_muffle_wave(
	LrgWaveData  *wave,
	gfloat        cutoff,
	GError      **error
);

G_END_DECLS

#endif /* LF_AUDIO_MUFFLE_PRIVATE_H */

/*
 * lf-sfx.h - sound effect playback with positional attenuation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.8 (audio) on libregnum's
 * positional audio (upstream LrgAudioManager listener/emitter API, see
 * docs/design/m3-contract.org).  Attenuation and spatial blend follow
 * Daggerfall Unity's DaggerfallAudioSource presets (MIT).  See
 * docs/audio/sound-effects.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SFX_H
#define LF_SFX_H

#include <glib-object.h>

#include "lf-types.h"
#include "audio/lf-sound-library.h"

G_BEGIN_DECLS

/**
 * LF_SFX_MAX_DISTANCE:
 *
 * Distance in metres beyond which a positional sound is silent (DFU
 * audio source preset `maxDistance` for 3D sounds).
 */
#define LF_SFX_MAX_DISTANCE (30.0f)

/**
 * LF_SFX_MIN_DISTANCE:
 *
 * Distance in metres within which a positional sound plays at full
 * volume.
 */
#define LF_SFX_MIN_DISTANCE (1.0f)

#define LF_TYPE_SFX (lf_sfx_get_type())

G_DECLARE_FINAL_TYPE(LfSfx, lf_sfx, LF, SFX, GObject)

/**
 * LfSfx:
 *
 * Presentation side of sound effects: plays #LfSoundLibrary clips
 * through libregnum's audio manager at `audio.sfx-volume` times
 * `audio.master-volume`.  With `audio.positional-sfx` a sound with a
 * position is attenuated by distance to the listener (inverse distance
 * clamped to %LF_SFX_MIN_DISTANCE .. %LF_SFX_MAX_DISTANCE) and panned by
 * its direction; without it, or without a position, it plays flat.
 * lf_sfx_attach_session() plays every #LfSession::sound request.
 * Without an audio device every call is a no-op.
 */

/**
 * lf_sfx_new:
 * @config: the configuration (`audio.*`)
 * @library: the clips
 *
 * Returns: (transfer full): the player
 */
LfSfx *
lf_sfx_new(
	LfConfig       *config,
	LfSoundLibrary *library
);

/**
 * lf_sfx_attach_session:
 * @self: an #LfSfx
 * @session: (nullable): the session whose sound requests to play;
 *   %NULL detaches
 */
void
lf_sfx_attach_session(
	LfSfx     *self,
	LfSession *session
);

/**
 * lf_sfx_set_listener:
 * @self: an #LfSfx
 * @position: (array fixed-size=3): the ears (camera position)
 * @forward: (array fixed-size=3): unit view direction
 */
void
lf_sfx_set_listener(
	LfSfx        *self,
	const gfloat *position,
	const gfloat *forward
);

/**
 * lf_sfx_play:
 * @self: an #LfSfx
 * @clip: a clip index
 * @position: (array fixed-size=3) (nullable): where it sounds, %NULL
 *   for a flat (2D) sound
 * @volume: 0..1 before the configured volumes
 *
 * Returns: %TRUE when the clip started
 */
gboolean
lf_sfx_play(
	LfSfx        *self,
	gint          clip,
	const gfloat *position,
	gfloat        volume
);

/**
 * lf_sfx_update:
 * @self: an #LfSfx
 *
 * Once per presented frame: re-applies attenuation of playing
 * positional sounds and frees finished voices.
 */
void
lf_sfx_update(LfSfx *self);

/**
 * lf_sfx_stop_all:
 * @self: an #LfSfx
 */
void
lf_sfx_stop_all(LfSfx *self);

G_END_DECLS

#endif /* LF_SFX_H */

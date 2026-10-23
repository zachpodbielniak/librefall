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
#include "audio/lf-sound-events.h"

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
 * lf_sfx_attach_session() plays every #LfSession::sound request and
 * creates an #LfSoundEvents for the session, so doors, actions,
 * footsteps, falls, hurt sounds and monster sounds are heard without
 * any gameplay code calling audio.  Clips are decoded lazily on first
 * use (lf_sound_library_get_wav()) into a libregnum sound bank; each
 * request is its own voice, so a clip overlaps itself.  Sounds use a
 * linear rolloff (Daggerfall Unity's `EnemySounds.LinearRolloff`).
 * Without an audio device every play is a no-op.  A loop requested with
 * lf_sfx_loop_at() is still remembered, so lf_sfx_get_loop() answers it.
 *
 * Signals: #LfSfx::played (clip int, voice uint, volume float, pan
 * float) after a clip started.
 */

/**
 * LfSfx::played:
 * @sfx: the #LfSfx
 * @clip: the clip index
 * @voice: the libregnum voice id (0 without positional voices)
 * @volume: the volume it started with: request x `audio.sfx-volume` x
 *   `audio.master-volume` x attenuation
 * @pan: -1 (left) .. 1 (right)
 *
 * A clip started playing.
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
 * lf_sfx_new_full:
 * @config: the configuration (`audio.*`)
 * @library: the clips
 * @open_device: %FALSE never touches the audio device: every play is a
 *   no-op, but the volume and attenuation math (lf_sfx_compute()) and
 *   lf_sfx_attach_session() work (headless tools, tests)
 *
 * lf_sfx_new() is lf_sfx_new_full() with @open_device %TRUE, which opens
 * (or reuses) the default audio device.
 *
 * Returns: (transfer full): the player
 */
LfSfx *
lf_sfx_new_full(
	LfConfig       *config,
	LfSoundLibrary *library,
	gboolean        open_device
);

/**
 * lf_sfx_has_device:
 * @self: an #LfSfx
 *
 * Returns: %TRUE when an audio device is open and sounds can play
 */
gboolean
lf_sfx_has_device(LfSfx *self);

/**
 * lf_sfx_get_library:
 * @self: an #LfSfx
 *
 * Returns: (transfer none): the clips
 */
LfSoundLibrary *
lf_sfx_get_library(LfSfx *self);

/**
 * lf_sfx_get_events:
 * @self: an #LfSfx
 *
 * Returns: (transfer none) (nullable): the #LfSoundEvents of the
 *   attached session, %NULL while detached
 */
LfSoundEvents *
lf_sfx_get_events(LfSfx *self);

/**
 * lf_sfx_get_listener:
 * @self: an #LfSfx
 * @out_position: (out caller-allocates) (array fixed-size=3) (optional):
 *   the ears
 * @out_forward: (out caller-allocates) (array fixed-size=3) (optional):
 *   the view direction
 */
void
lf_sfx_get_listener(
	LfSfx  *self,
	gfloat *out_position,
	gfloat *out_forward
);

/**
 * lf_sfx_compute:
 * @self: an #LfSfx
 * @position: (array fixed-size=3) (nullable): where a sound would play,
 *   %NULL for a flat sound
 * @volume: 0..1 before the configured volumes
 * @out_pan: (out) (optional): the pan it would get, -1 .. 1
 *
 * What lf_sfx_play() would do with a sound now: the configured volumes
 * and, with `audio.positional-sfx` and a position, the distance
 * attenuation and pan around the current listener.  Needs no device.
 *
 * Returns: the volume it would start with, 0 .. 1
 */
gfloat
lf_sfx_compute(
	LfSfx        *self,
	const gfloat *position,
	gfloat        volume,
	gfloat       *out_pan
);

/**
 * lf_sfx_get_voice_count:
 * @self: an #LfSfx
 *
 * Returns: voices still playing (0 without a device)
 */
guint
lf_sfx_get_voice_count(LfSfx *self);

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
 * lf_sfx_play_bytes:
 * @self: an #LfSfx
 * @name: the bank key (kept; a second call with the same name does not
 *   reload)
 * @file_type: ".wav", ".ogg" or ".mp3"
 * @bytes: the file bytes
 * @volume: 0..1 before the configured volumes
 *
 * Plays a clip that is not in the sound library, flat (not positional).
 * %FALSE when no device is open, or the bytes do not load.  The
 * "played" signal carries clip -1.
 *
 * Returns: %TRUE when a voice started
 */
gboolean
lf_sfx_play_bytes(
	LfSfx       *self,
	const gchar *name,
	const gchar *file_type,
	GBytes      *bytes,
	gfloat       volume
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

/**
 * lf_sfx_loops_begin:
 * @self: an #LfSfx
 *
 * Starts one frame's loop pass.  Every emitter that should keep sounding
 * calls lf_sfx_loop_at() before lf_sfx_loops_end(), which stops the rest.
 */
void
lf_sfx_loops_begin(LfSfx *self);

/**
 * lf_sfx_loop_at:
 * @self: an #LfSfx
 * @key: a stable id for this emitter; the same key next frame keeps the voice
 * @clip: a clip index
 * @position: (array fixed-size=3): where it sounds
 * @min_distance: full volume inside this many metres
 * @max_distance: silent beyond this many metres
 * @rolloff: 0 linear, 1 the inverse-distance curve
 * @volume: 0..1 before the configured volumes
 *
 * Holds one voice for @key.  graylib's sounds have no loop flag, so a
 * voice that has finished is started again on the next call (one frame
 * of silence between them).  The curve is the one given here, not
 * %LF_SFX_MAX_DISTANCE.  Without a device the request is remembered and
 * no voice starts.  Call lf_sfx_update() first in a frame so a finished
 * voice is freed before this restarts it.
 *
 * Returns: %TRUE when the loop is held
 */
gboolean
lf_sfx_loop_at(
	LfSfx        *self,
	guint64       key,
	gint          clip,
	const gfloat *position,
	gfloat        min_distance,
	gfloat        max_distance,
	gfloat        rolloff,
	gfloat        volume
);

/**
 * lf_sfx_loops_end:
 * @self: an #LfSfx
 *
 * Stops every loop not touched since lf_sfx_loops_begin().
 */
void
lf_sfx_loops_end(LfSfx *self);

/**
 * lf_sfx_get_loop:
 * @self: an #LfSfx
 * @key: the id passed to lf_sfx_loop_at()
 * @out_clip: (out) (optional): the clip
 * @out_position: (out caller-allocates) (array fixed-size=3) (optional):
 *   where it sounds
 * @out_min: (out) (optional): the minimum distance
 * @out_max: (out) (optional): the maximum distance
 * @out_rolloff: (out) (optional): the rolloff
 * @out_voice: (out) (optional): the voice id, 0 without a device
 *
 * Returns: %TRUE when that loop is held
 */
gboolean
lf_sfx_get_loop(
	LfSfx   *self,
	guint64  key,
	gint    *out_clip,
	gfloat  *out_position,
	gfloat  *out_min,
	gfloat  *out_max,
	gfloat  *out_rolloff,
	guint   *out_voice
);

G_END_DECLS

#endif /* LF_SFX_H */

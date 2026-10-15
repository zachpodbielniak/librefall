/*
 * lf-sound-library.h - DAGGER.SND sound effects by clip index
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.8 (audio).  Clip indices are
 * Daggerfall Unity's SoundClips (MIT), which are DAGGER.SND record
 * indices.  See docs/audio/sound-effects.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SOUND_LIBRARY_H
#define LF_SOUND_LIBRARY_H

#include <glib-object.h>

#include "lf-types.h"
#include "vfs/lf-vfs.h"
#include "formats/lf-snd-file.h"

G_BEGIN_DECLS

/**
 * LF_SOUND_CLIP_NONE:
 *
 * No sound (as a "sound" field or table value).
 */
#define LF_SOUND_CLIP_NONE (-1)

/**
 * LF_SOUND_CLIP_SWING_LOW_PITCH:
 *
 * Heavy weapon swing (DFU `SoundClips.SwingLowPitch`).
 */
#define LF_SOUND_CLIP_SWING_LOW_PITCH (105)

/**
 * LF_SOUND_CLIP_SWING_HIGH_PITCH:
 *
 * Light weapon swing (DFU `SoundClips.SwingHighPitch`).
 */
#define LF_SOUND_CLIP_SWING_HIGH_PITCH (106)

/**
 * LF_SOUND_CLIP_SWING_MEDIUM_PITCH:
 *
 * Medium weapon swing (DFU `SoundClips.SwingMediumPitch`).
 */
#define LF_SOUND_CLIP_SWING_MEDIUM_PITCH (347)

/**
 * LF_SOUND_CLIP_HIT1:
 *
 * First of five hit sounds (DFU `SoundClips.Hit1` .. `Hit5`, 108 .. 112).
 */
#define LF_SOUND_CLIP_HIT1 (108)

/**
 * LF_SOUND_CLIP_PARRY1:
 *
 * First of nine parry sounds (DFU `SoundClips.Parry1` .. `Parry9`,
 * 428 .. 436).
 */
#define LF_SOUND_CLIP_PARRY1 (428)

/**
 * LF_SOUND_CLIP_GOLD_PIECES:
 *
 * Gold picked up (DFU `SoundClips.GoldPieces`).
 */
#define LF_SOUND_CLIP_GOLD_PIECES (361)

/**
 * LF_SOUND_CLIP_EQUIP_LEATHER:
 *
 * Equip leather or cloth (DFU `SoundClips.EquipLeather`).
 */
#define LF_SOUND_CLIP_EQUIP_LEATHER (417)

/**
 * LF_SOUND_CLIP_EQUIP_PLATE:
 *
 * Equip plate (DFU `SoundClips.EquipPlate`).
 */
#define LF_SOUND_CLIP_EQUIP_PLATE (419)

/**
 * LF_SOUND_CLIP_NORMAL_DOOR_OPEN:
 *
 * A door opens (DFU `SoundClips.NormalDoorOpen`).
 */
#define LF_SOUND_CLIP_NORMAL_DOOR_OPEN (94)

/**
 * LF_SOUND_CLIP_NORMAL_DOOR_CLOSE:
 *
 * A door closes (DFU `SoundClips.NormalDoorClose`).
 */
#define LF_SOUND_CLIP_NORMAL_DOOR_CLOSE (93)

#define LF_TYPE_SOUND_LIBRARY (lf_sound_library_get_type())

G_DECLARE_FINAL_TYPE(LfSoundLibrary, lf_sound_library, LF, SOUND_LIBRARY, GObject)

/**
 * LfSoundLibrary:
 *
 * DAGGER.SND decoded on demand into WAV images (lf_snd_file_get_wav()),
 * cached by clip index, with the overrides mods may place at
 * `sound/<index>.wav` in their overlay.  GPU- and device-free: #LfSfx
 * plays what it returns.
 */

/**
 * lf_sound_library_new:
 * @vfs: the data directory (DAGGER.SND, mod overrides)
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the library, or %NULL with
 *   %LF_ERROR_NOT_FOUND (no DAGGER.SND) or %LF_ERROR_INVALID_DATA
 */
LfSoundLibrary *
lf_sound_library_new(
	LfVfs   *vfs,
	GError **error
);

/**
 * lf_sound_library_get_count:
 * @self: an #LfSoundLibrary
 *
 * Returns: number of clips
 */
guint
lf_sound_library_get_count(LfSoundLibrary *self);

/**
 * lf_sound_library_get_wav:
 * @self: an #LfSoundLibrary
 * @clip: a clip index
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the clip as a WAV file image
 *   (a mod override when one exists), or %NULL with %LF_ERROR_NOT_FOUND
 */
GBytes *
lf_sound_library_get_wav(
	LfSoundLibrary  *self,
	gint             clip,
	GError         **error
);

/**
 * lf_sound_library_get_duration:
 * @self: an #LfSoundLibrary
 * @clip: a clip index
 *
 * Returns: length in seconds, 0 for an unknown clip
 */
gdouble
lf_sound_library_get_duration(
	LfSoundLibrary *self,
	gint            clip
);

G_END_DECLS

#endif /* LF_SOUND_LIBRARY_H */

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

/**
 * LF_SOUND_CLIP_ARROW_HIT:
 *
 * An arrow hits (DFU `SoundClips.ArrowHit`).
 */
#define LF_SOUND_CLIP_ARROW_HIT (4)

/**
 * LF_SOUND_CLIP_PLAYER_DOOR_BASH:
 *
 * The player bashes a door (DFU `SoundClips.PlayerDoorBash`).
 */
#define LF_SOUND_CLIP_PLAYER_DOOR_BASH (7)

/**
 * LF_SOUND_CLIP_BODY_FALL:
 *
 * A body falls (DFU `SoundClips.BodyFall`).
 */
#define LF_SOUND_CLIP_BODY_FALL (15)

/**
 * LF_SOUND_CLIP_DUNGEON_DOOR_CLOSE:
 *
 * A dungeon door closes (DFU `SoundClips.DungeonDoorClose`).
 */
#define LF_SOUND_CLIP_DUNGEON_DOOR_CLOSE (24)

/**
 * LF_SOUND_CLIP_DUNGEON_DOOR_OPEN:
 *
 * A dungeon door opens (DFU `SoundClips.DungeonDoorOpen`).
 */
#define LF_SOUND_CLIP_DUNGEON_DOOR_OPEN (25)

/**
 * LF_SOUND_CLIP_ARENA_FANFARE_LEVEL_UP:
 *
 * Level-up fanfare (DFU `SoundClips.ArenaFanfareLevelUp`).
 */
#define LF_SOUND_CLIP_ARENA_FANFARE_LEVEL_UP (32)

/**
 * LF_SOUND_CLIP_FALL_DAMAGE:
 *
 * A fall that hurts (DFU `SoundClips.FallDamage`).
 */
#define LF_SOUND_CLIP_FALL_DAMAGE (91)

/**
 * LF_SOUND_CLIP_FALL_HARD:
 *
 * A hard fall without damage (DFU `SoundClips.FallHard`).
 */
#define LF_SOUND_CLIP_FALL_HARD (92)

/**
 * LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE1:
 *
 * Footstep on stone, left (DFU `SoundClips.PlayerFootstepStone1`).
 */
#define LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE1 (309)

/**
 * LF_SOUND_CLIP_PLAYER_FOOTSTEP_OUTSIDE1:
 *
 * Footstep outdoors, left (DFU `SoundClips.PlayerFootstepOutside1`).
 */
#define LF_SOUND_CLIP_PLAYER_FOOTSTEP_OUTSIDE1 (310)

/**
 * LF_SOUND_CLIP_PLAYER_FOOTSTEP_SNOW1:
 *
 * Footstep in snow, left (DFU `SoundClips.PlayerFootstepSnow1`).
 */
#define LF_SOUND_CLIP_PLAYER_FOOTSTEP_SNOW1 (311)

/**
 * LF_SOUND_CLIP_PLAYER_FOOTSTEP_WOOD1:
 *
 * Footstep on wood, left (DFU `SoundClips.PlayerFootstepWood1`).
 */
#define LF_SOUND_CLIP_PLAYER_FOOTSTEP_WOOD1 (313)

/**
 * LF_SOUND_CLIP_ACTIVATE_LOCK_UNLOCK:
 *
 * A lock opens (DFU `SoundClips.ActivateLockUnlock`).
 */
#define LF_SOUND_CLIP_ACTIVATE_LOCK_UNLOCK (316)

/**
 * LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE2:
 *
 * Footstep on stone, right (DFU `SoundClips.PlayerFootstepStone2`).
 */
#define LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE2 (330)

/**
 * LF_SOUND_CLIP_PLAYER_FOOTSTEP_OUTSIDE2:
 *
 * Footstep outdoors, right (DFU `SoundClips.PlayerFootstepOutside2`).
 */
#define LF_SOUND_CLIP_PLAYER_FOOTSTEP_OUTSIDE2 (331)

/**
 * LF_SOUND_CLIP_PLAYER_FOOTSTEP_SNOW2:
 *
 * Footstep in snow, right (DFU `SoundClips.PlayerFootstepSnow2`).
 */
#define LF_SOUND_CLIP_PLAYER_FOOTSTEP_SNOW2 (332)

/**
 * LF_SOUND_CLIP_PLAYER_FOOTSTEP_WOOD2:
 *
 * Footstep on wood, right (DFU `SoundClips.PlayerFootstepWood2`).
 */
#define LF_SOUND_CLIP_PLAYER_FOOTSTEP_WOOD2 (333)

/**
 * LF_SOUND_CLIP_SPLASH_SMALL_LOW:
 *
 * Wading in shallow water (DFU `SoundClips.SplashSmallLow`).
 */
#define LF_SOUND_CLIP_SPLASH_SMALL_LOW (334)

/**
 * LF_SOUND_CLIP_SPLASH_LARGE:
 *
 * Falling into water (DFU `SoundClips.SplashLarge`).
 */
#define LF_SOUND_CLIP_SPLASH_LARGE (342)

/**
 * LF_SOUND_CLIP_SPLASH_SMALL:
 *
 * Swimming (DFU `SoundClips.SplashSmall`).
 */
#define LF_SOUND_CLIP_SPLASH_SMALL (346)

/**
 * LF_SOUND_CLIP_REDGUARD_FEMALE_PAIN1:
 *
 * Female pain voice (DFU `SoundClips.RedguardFemalePain1`).
 */
#define LF_SOUND_CLIP_REDGUARD_FEMALE_PAIN1 (46)

/**
 * LF_SOUND_CLIP_NORD_FEMALE_PAIN2:
 *
 * Female heavy pain voice (DFU `SoundClips.NordFemalePain2`).
 */
#define LF_SOUND_CLIP_NORD_FEMALE_PAIN2 (50)

/**
 * LF_SOUND_CLIP_DARK_ELF_FEMALE_PAIN1:
 *
 * Female pain voice (DFU `SoundClips.DarkElfFemalePain1`).
 */
#define LF_SOUND_CLIP_DARK_ELF_FEMALE_PAIN1 (52)

/**
 * LF_SOUND_CLIP_BRETON_MALE_PAIN2:
 *
 * Male pain voice (DFU `SoundClips.BretonMalePain2`).
 */
#define LF_SOUND_CLIP_BRETON_MALE_PAIN2 (391)

#define LF_TYPE_SOUND_LIBRARY (lf_sound_library_get_type())

G_DECLARE_FINAL_TYPE(LfSoundLibrary, lf_sound_library, LF, SOUND_LIBRARY, GObject)

/**
 * LfSoundLibrary:
 *
 * DAGGER.SND decoded on demand into WAV images (lf_snd_file_get_wav()),
 * cached by clip index, with the replacements packs and mods may hold:
 * Daggerfall Unity's `Sound/<ClipName>.wav` or `.ogg` (decoded to PCM)
 * or the older `sound/<index>.wav` (lf_dfu_find_sound()).  A broken
 * replacement is a warning and the original clip plays.  GPU- and device-free: #LfSfx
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

/**
 * lf_sound_library_get_snd_file:
 * @self: an #LfSoundLibrary
 *
 * Returns: (transfer none): the DAGGER.SND archive
 */
LfSndFile *
lf_sound_library_get_snd_file(LfSoundLibrary *self);

/**
 * lf_sound_library_get_clip_for_id:
 * @self: an #LfSoundLibrary
 * @id: a classic sound id (the BSA record id; RDB action records and
 *   DFU `DaggerfallAudioSource.SetSound(uint)` use these)
 *
 * Returns: the clip index of @id, or %LF_SOUND_CLIP_NONE
 */
gint
lf_sound_library_get_clip_for_id(
	LfSoundLibrary *self,
	guint32         id
);

/**
 * lf_sound_library_has_override:
 * @self: an #LfSoundLibrary
 * @clip: a clip index
 *
 * Returns: %TRUE when a pack or mod holds a replacement for @clip
 *   (lf_dfu_find_sound())
 */
gboolean
lf_sound_library_has_override(
	LfSoundLibrary *self,
	gint            clip
);

/**
 * lf_sound_library_clear_cache:
 * @self: an #LfSoundLibrary
 *
 * Forgets every decoded clip, e.g. after mods were loaded or unloaded
 * so overrides are looked up again.
 */
void
lf_sound_library_clear_cache(LfSoundLibrary *self);

/**
 * lf_sound_clip_get_name:
 * @clip: a clip index
 *
 * The stable name of a clip: Daggerfall Unity's `SoundClips` member in
 * kebab case ("player-footstep-stone1", "normal-door-open").  Scripts,
 * YAML and `lf-dump snd` use these names.
 *
 * Returns: (nullable): the name, %NULL for a clip DFU does not name
 */
const gchar *
lf_sound_clip_get_name(gint clip);

/**
 * lf_sound_clip_from_name:
 * @name: a clip name ("normal-door-open"), DFU's spelling
 *   ("NormalDoorOpen") or a decimal index ("94")
 *
 * Case, dashes and underscores are ignored.
 *
 * Returns: the clip index, or %LF_SOUND_CLIP_NONE
 */
gint
lf_sound_clip_from_name(const gchar *name);

/**
 * lf_sound_wav_get_duration:
 * @wav: a RIFF/WAVE file image
 *
 * Reads the `fmt ` and `data` chunks of a PCM WAV image.
 *
 * Returns: the length in seconds, 0 for anything that is not a usable
 *   PCM WAV image
 */
gdouble
lf_sound_wav_get_duration(GBytes *wav);

/**
 * LF_SOUND_CLIP_NAMED_BASE:
 *
 * The first clip index lf_sound_library_find_named_clip() hands out:
 * clips beyond DAGGER.SND that exist only as loose replacement files.
 */
#define LF_SOUND_CLIP_NAMED_BASE (0x10000)

/**
 * lf_sound_library_find_named_clip:
 * @self: an #LfSoundLibrary
 * @name: a clip file's base name ("sfx_footstep_stone_000")
 *
 * M14 (U14.6): a clip that is not in DAGGER.SND but installed by a pack
 * or mod as `Sound/<name>.wav` (or `.ogg`), such as the clips of a DFU
 * footstep or ambience mod.  The first lookup of a name that exists
 * gives it a clip index from %LF_SOUND_CLIP_NAMED_BASE on, which
 * lf_sound_library_get_wav() and #LfSfx play like any other; later
 * lookups give the same index.  A missing name is remembered until
 * lf_sound_library_clear_cache().
 *
 * Returns: the clip, or %LF_SOUND_CLIP_NONE when no such file is installed
 */
gint
lf_sound_library_find_named_clip(
	LfSoundLibrary *self,
	const gchar    *name
);

/**
 * lf_sound_library_find_generated_clip:
 * @self: an #LfSoundLibrary
 * @name: a clip name of a pack family ("sfx_footstep_stone_002")
 *
 * M14 (U14.10): the same name, made by code instead of read from a file.
 * The families the footsteps and the armour sway name
 * (`sfx_footstep_dirt`, `_stone`, `_wood`, `_grass`, `_crunchy-grass`,
 * `_mud`, `_crunchy-grass-wet`, `_water` and `sfx_footstep_armor_light`,
 * each followed by `_` and a number) are synthesized by libregnum's
 * lrg_foley_synthesize(), the number picking the take; the clip index
 * then plays like any other, and lf_sound_library_get_wav() makes (and
 * caches) the WAV on first use.  The caller looks for the pack's loose
 * files first (lf_sound_library_find_named_clip()); this is the fallback
 * so the families sound without anyone's recordings.
 *
 * Returns: the clip, or %LF_SOUND_CLIP_NONE for a name that is not a
 *   synthesizable family
 */
gint
lf_sound_library_find_generated_clip(
	LfSoundLibrary *self,
	const gchar    *name
);

/**
 * lf_sound_library_get_clip_file_name:
 * @self: an #LfSoundLibrary
 * @clip: a clip from lf_sound_library_find_named_clip()
 *
 * Returns: (nullable): the name the clip was found under (a generated
 *   clip's starts with `~`), %NULL for a DAGGER.SND clip
 */
const gchar *
lf_sound_library_get_clip_file_name(
	LfSoundLibrary *self,
	gint            clip
);

G_END_DECLS

#endif /* LF_SOUND_LIBRARY_H */

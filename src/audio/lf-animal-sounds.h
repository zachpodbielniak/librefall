/*
 * lf-animal-sounds.h - the animals' sounds near the player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.8 (a base-game leftover).  Daggerfall Unity gives every
 * animal flat (TEXTURE.201) of towns and dungeons an audio source that
 * plays its call now and then while the player is near
 * (GameObjectHelper.AddAnimalAudioSource, DaggerfallAudioSource
 * PlayRandomlyIfPlayerNear).  See docs/audio/animals.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ANIMAL_SOUNDS_H
#define LF_ANIMAL_SOUNDS_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_ANIMAL_SOUNDS_ARCHIVE:
 *
 * The texture archive of animal flats.
 */
#define LF_ANIMAL_SOUNDS_ARCHIVE (201)

/**
 * LF_ANIMAL_SOUNDS_MAX_DISTANCE:
 *
 * Metres within which an animal calls (animalSoundMaxDistance, 768
 * classic units).
 */
#define LF_ANIMAL_SOUNDS_MAX_DISTANCE (768.0f * 0.025f)

/**
 * LF_ANIMAL_SOUNDS_TICK:
 *
 * Seconds between two rolls of every animal in reach (the classic
 * update, 16 a second).
 */
#define LF_ANIMAL_SOUNDS_TICK (0.0625)

/**
 * LF_ANIMAL_SOUNDS_CHANCE:
 *
 * A roll of the classic random number (0 .. 32767) at most this calls
 * (PlayRandomlyIfPlayerNear's 100).
 */
#define LF_ANIMAL_SOUNDS_CHANCE (100)

/**
 * lf_animal_sound_for_record:
 * @record: a TEXTURE.201 record
 *
 * Returns: the DAGGER.SND clip of the animal (horse, cow, pig, cat,
 *   dog), -1 for animals without a call (the camel, the seagull)
 */
gint
lf_animal_sound_for_record(guint record);

/**
 * lf_animal_sound_is_animal_clip:
 * @clip: a DAGGER.SND clip
 *
 * Returns: %TRUE for the animals' calls
 */
gboolean
lf_animal_sound_is_animal_clip(gint clip);

#define LF_TYPE_ANIMAL_SOUNDS (lf_animal_sounds_get_type())

G_DECLARE_FINAL_TYPE(LfAnimalSounds, lf_animal_sounds, LF, ANIMAL_SOUNDS, GObject)

/**
 * LfAnimalSounds:
 *
 * The animal calls of a session: its own random stream (seeded from
 * the session's seed), so the other random streams stay as they were.
 */

/**
 * lf_animal_sounds_new:
 * @seed: the random stream's seed
 *
 * Returns: (transfer full): a new player of animal calls
 */
LfAnimalSounds *
lf_animal_sounds_new(guint64 seed);

/**
 * lf_animal_sounds_attach:
 * @session: an #LfSession
 *
 * The session's animal calls (object data), ticking on post-update.
 *
 * Returns: (transfer none): the animal calls
 */
LfAnimalSounds *
lf_animal_sounds_attach(LfSession *session);

/**
 * lf_animal_sounds_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's animal calls
 */
LfAnimalSounds *
lf_animal_sounds_get_for_session(LfSession *session);

/**
 * lf_animal_sounds_collect:
 * @session: an #LfSession
 * @n_floats: (out): the number of floats (four per animal: x, y, z and
 *   the clip)
 *
 * The animals within %LF_ANIMAL_SOUNDS_MAX_DISTANCE of the player: the
 * flats of archive 201 with a call in the active dungeon or interior, or
 * in the loaded exterior pixels.
 *
 * Returns: (transfer full) (array length=n_floats) (nullable): the
 *   animals, %NULL when none
 */
gfloat *
lf_animal_sounds_collect(
	LfSession *session,
	guint     *n_floats
);

/**
 * lf_animal_sounds_update:
 * @self: the animal calls
 * @session: the session
 * @delta: seconds
 *
 * Every %LF_ANIMAL_SOUNDS_TICK seconds each animal in reach rolls; a
 * roll of %LF_ANIMAL_SOUNDS_CHANCE or less plays its call at it
 * (lf_session_play_sound()).
 *
 * Returns: the calls played
 */
guint
lf_animal_sounds_update(
	LfAnimalSounds *self,
	LfSession      *session,
	gdouble         delta
);

/**
 * lf_animal_sounds_get_played_count:
 * @self: the animal calls
 *
 * Returns: the calls played so far
 */
guint
lf_animal_sounds_get_played_count(LfAnimalSounds *self);

G_END_DECLS

#endif /* LF_ANIMAL_SOUNDS_H */

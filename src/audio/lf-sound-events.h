/*
 * lf-sound-events.h - the game's sound effects requested from hooks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.8 (audio).  Ports the behaviour of Daggerfall Unity's
 * PlayerFootsteps, EnemySounds, DaggerfallActionDoor and DaggerfallAction
 * sound handling (MIT, Copyright (C) 2009-2023 Daggerfall Workshop).  See
 * docs/audio/sound-events.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SOUND_EVENTS_H
#define LF_SOUND_EVENTS_H

#include <glib-object.h>

#include "lf-types.h"
#include "audio/lf-sound-library.h"

G_BEGIN_DECLS

/**
 * LF_SOUND_EVENTS_STEP_DISTANCE:
 *
 * Horizontal metres between two footsteps, walking or running (DFU
 * `PlayerFootsteps.WalkStepInterval`, matched to classic).
 */
#define LF_SOUND_EVENTS_STEP_DISTANCE (2.5f)

/**
 * LF_SOUND_EVENTS_FOOTSTEP_VOLUME:
 *
 * Volume of a footstep (DFU `FootstepVolumeScale`); halved while
 * sneaking or crouching.
 */
#define LF_SOUND_EVENTS_FOOTSTEP_VOLUME (0.7f)

/**
 * LF_SOUND_EVENTS_TELEPORT_DISTANCE:
 *
 * A horizontal move longer than this within one tick is a teleport
 * (space change, script, teleport action), not walking: it plays no
 * footstep.
 */
#define LF_SOUND_EVENTS_TELEPORT_DISTANCE (4.0f)

/**
 * LF_SOUND_EVENTS_ATTRACT_RADIUS:
 *
 * Metres within which an enemy plays its move and bark sounds (DFU
 * `EnemySounds.AttractRadius`).
 */
#define LF_SOUND_EVENTS_ATTRACT_RADIUS (16.0f)

/**
 * LF_SOUND_EVENTS_ATTRACT_MIN_DELAY:
 *
 * Fewest seconds between two attract sounds of one enemy (DFU
 * `MinAttractDelay`).
 */
#define LF_SOUND_EVENTS_ATTRACT_MIN_DELAY (3)

/**
 * LF_SOUND_EVENTS_ATTRACT_MAX_DELAY:
 *
 * Most seconds between two attract sounds of one enemy (DFU
 * `MaxAttractDelay`).
 */
#define LF_SOUND_EVENTS_ATTRACT_MAX_DELAY (9)

/**
 * LF_SOUND_EVENTS_MUFFLED_VOLUME:
 *
 * Volume of an attract sound when geometry or a door is between the
 * enemy and the player (DFU `EnemySounds.SetVolumeScale`).
 */
#define LF_SOUND_EVENTS_MUFFLED_VOLUME (0.25f)

/**
 * LF_SOUND_EVENTS_PAIN_CHANCE:
 *
 * Percent chance that the player cries out when hurt (DFU
 * `PlayerFootsteps.RemoveHealth`, `Dice100.SuccessRoll(40)`).
 */
#define LF_SOUND_EVENTS_PAIN_CHANCE (40)

#define LF_TYPE_SOUND_EVENTS (lf_sound_events_get_type())

G_DECLARE_FINAL_TYPE(LfSoundEvents, lf_sound_events, LF, SOUND_EVENTS, GObject)

/**
 * LfSoundEvents:
 *
 * Turns what happens in an #LfSession into sound requests
 * (lf_session_play_sound(), so #LfSession::sound carries every one of
 * them), so that no gameplay code has to know about audio:
 *
 * - doors: an action door that starts opening or closing plays the
 *   dungeon or the normal door sound at the door;
 * - actions: an %LF_HOOK_ACTION_TRIGGERED link whose record carries a
 *   classic sound id ("index" > 0) plays that sound at the object;
 * - footsteps: every %LF_SOUND_EVENTS_STEP_DISTANCE metres the grounded
 *   player walks (half volume sneaking or crouching) alternates the two
 *   footstep clips of the ground: stone in dungeons, wood in buildings,
 *   outside sounds outdoors (snow in winter outside snow-free climates);
 *   touching ground again plays a step;
 * - falls: %LF_HOOK_PLAYER_LANDED with damage plays the fall damage
 *   sound, a fall longer than half the damage threshold the hard fall;
 * - the player hurt: a hit from an enemy plays a weapon or a weaponless
 *   hit sound, and with %LF_SOUND_EVENTS_PAIN_CHANCE the pain voice
 *   (heavy when a quarter of the maximum health or more is lost);
 * - monsters: living enemies within %LF_SOUND_EVENTS_ATTRACT_RADIUS of
 *   the player play their bark (80 %) or move sound (20 %) from
 *   MONSTER.BSA every %LF_SOUND_EVENTS_ATTRACT_MIN_DELAY ..
 *   %LF_SOUND_EVENTS_ATTRACT_MAX_DELAY seconds, muffled behind
 *   geometry; class enemies are silent except the city watch;
 * - gold picked up (%LF_HOOK_ITEM_PICKED_UP of the gold group) and
 *   level-ups (%LF_HOOK_LEVEL_UP) play their jingles.
 *
 * Swings, hits on enemies, parries, attack growls and death cries are
 * requested by the combat and entity code that knows about them.
 *
 * GPU- and device-free; it draws its own random numbers (seeded from
 * the session seed) so attaching it never changes gameplay.  The hooks
 * it connects carry the owner tag "lf-sound-events" and go with it.
 */

/**
 * lf_sound_events_new:
 * @session: the session to listen to (weak reference)
 * @library: (nullable): maps classic sound ids of action records to
 *   clips; without it action sounds are skipped
 *
 * Returns: (transfer full): the translator, connected
 */
LfSoundEvents *
lf_sound_events_new(
	LfSession      *session,
	LfSoundLibrary *library
);

/**
 * lf_sound_events_get_session:
 * @self: an #LfSoundEvents
 *
 * Returns: (transfer none) (nullable): the session, %NULL once it is
 *   gone
 */
LfSession *
lf_sound_events_get_session(LfSoundEvents *self);

/**
 * lf_sound_events_get_footstep_clips:
 * @self: an #LfSoundEvents
 * @out_first: (out) (optional): the clip of the next even step
 * @out_second: (out) (optional): the clip of the next odd step
 *
 * The footstep pair for where the player is now (see #LfSoundEvents).
 */
void
lf_sound_events_get_footstep_clips(
	LfSoundEvents *self,
	gint          *out_first,
	gint          *out_second
);

/**
 * lf_sound_events_get_pain_clip:
 * @gender: the voice
 * @heavy: a quarter of the maximum health or more was lost
 * @roll: any random integer (picks between equal choices)
 *
 * Daggerfall Unity's `GetRaceGenderPainSound` for a Breton, the race
 * every character has until character creation models races.
 *
 * Returns: the pain clip
 */
gint
lf_sound_events_get_pain_clip(
	LfMobileGender gender,
	gboolean       heavy,
	guint          roll
);

G_END_DECLS

#endif /* LF_SOUND_EVENTS_H */

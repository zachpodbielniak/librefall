/*
 * lf-ambience.h - random ambient sound effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); implemented by U4.5 (m4-music), porting Daggerfall
 * Unity's AmbientEffectsPlayer (MIT): dungeon drips and groans, birds by
 * day, crickets at night, rain and thunder (with weather, M8).  GPU- and
 * audio-free: clips are requested through lf_session_play_sound() at
 * random positions around the player, drawn from the session's
 * #LfRandom, so headless runs see the same sounds.  See
 * docs/design/m4-contract.org and docs/audio/ambience.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_AMBIENCE_H
#define LF_AMBIENCE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"

G_BEGIN_DECLS

/**
 * LF_AMBIENCE_MIN_INTERVAL:
 *
 * Fewest simulated seconds between two ambient sounds
 * (AmbientEffectsPlayer.MinWaitTime).
 */
#define LF_AMBIENCE_MIN_INTERVAL (4.0)

/**
 * LF_AMBIENCE_MAX_INTERVAL:
 *
 * Most simulated seconds between two ambient sounds
 * (AmbientEffectsPlayer.MaxWaitTime).
 */
#define LF_AMBIENCE_MAX_INTERVAL (35.0)

#define LF_TYPE_AMBIENCE (lf_ambience_get_type())
G_DECLARE_FINAL_TYPE(LfAmbience, lf_ambience, LF, AMBIENCE, GObject)

/**
 * lf_ambience_new:
 * @config: the configuration (`audio.sfx-volume` is applied by #LfSfx)
 *
 * The session's ambient sounds (lf_session_get_ambience()).
 *
 * Returns: (transfer full): a new #LfAmbience with no preset
 */
LfAmbience *
lf_ambience_new(LfConfig *config);

/**
 * lf_ambience_select_preset:
 * @session: a session
 *
 * The preset for where and when the player is: dungeons, then (outside)
 * the weather, then day or night.  Interiors are quiet.  (U4.5)
 *
 * Returns: the preset
 */
LfAmbientPreset
lf_ambience_select_preset(LfSession *session);

/**
 * lf_ambience_update:
 * @self: an #LfAmbience
 * @session: the session
 * @dt: simulated seconds of this tick
 *
 * Follows lf_ambience_select_preset() and, when its random wait
 * (%LF_AMBIENCE_MIN_INTERVAL .. %LF_AMBIENCE_MAX_INTERVAL) ran out,
 * plays one clip of the preset through lf_session_play_sound()
 * (positional, a few metres from the player).  The session calls it every
 * tick.  (U4.5)
 */
void
lf_ambience_update(
	LfAmbience *self,
	LfSession  *session,
	gdouble     dt
);

/**
 * lf_ambience_get_preset:
 * @self: an #LfAmbience
 *
 * Returns: the preset of the last update
 */
LfAmbientPreset
lf_ambience_get_preset(LfAmbience *self);

/**
 * lf_ambience_get_played_count:
 * @self: an #LfAmbience
 *
 * Returns: ambient clips requested so far (tests and scripts)
 */
guint
lf_ambience_get_played_count(LfAmbience *self);

G_END_DECLS

#endif /* LF_AMBIENCE_H */

/*
 * lf-drafty-doors.h - a quiet wind through a dungeon door opened by hand
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.4). audio.drafty-doors. The behaviour is re-derived; no mod
 * code, number or sample is used. The loop is the game's own
 * ambient-wind-moan. See docs/audio/drafty-doors.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DRAFTY_DOORS_H
#define LF_DRAFTY_DOORS_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

#define LF_TYPE_DRAFTY_DOORS (lf_drafty_doors_get_type())

G_DECLARE_FINAL_TYPE(LfDraftyDoors, lf_drafty_doors, LF, DRAFTY_DOORS, GObject)

/**
 * lf_drafty_doors_attach:
 * @session: a session whose gameplay objects exist
 *
 * Attaches the drafty-door object (once). Nothing is saved. The options
 * are read when a door finishes moving and on each tick.
 *
 * Returns: (transfer none): the session's object
 */
LfDraftyDoors *
lf_drafty_doors_attach(LfSession *session);

/**
 * lf_drafty_doors_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the object, or %NULL before attach
 */
LfDraftyDoors *
lf_drafty_doors_get_for_session(LfSession *session);

/**
 * lf_drafty_doors_is_sounding:
 * @self: an #LfDraftyDoors
 *
 * Returns: %TRUE while a hand-opened dungeon door's wind is in range
 */
gboolean
lf_drafty_doors_is_sounding(LfDraftyDoors *self);

/**
 * lf_drafty_doors_get_clip_name:
 * @self: an #LfDraftyDoors
 *
 * Returns: (transfer none) (nullable): the game clip playing, or %NULL
 *   when nothing is sounding
 */
const gchar *
lf_drafty_doors_get_clip_name(LfDraftyDoors *self);

/**
 * lf_drafty_doors_get_gain:
 * @self: an #LfDraftyDoors
 *
 * audio.drafty-volume times the fraction of audio.drafty-distance
 * still left. 0 when nothing is sounding.
 *
 * Returns: the gain of the current loop
 */
gdouble
lf_drafty_doors_get_gain(LfDraftyDoors *self);

/**
 * lf_drafty_doors_get_pitch:
 * @self: an #LfDraftyDoors
 *
 * audio.drafty-pitch, read live. Playback of the one-shot request cannot
 * take a pitch; the value is what a pitched loop would use.
 *
 * Returns: the configured pitch
 */
gdouble
lf_drafty_doors_get_pitch(LfDraftyDoors *self);

G_END_DECLS

#endif /* LF_DRAFTY_DOORS_H */

/*
 * lf-bards.h - performing, and a singers' membership on the guild save
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.5). Re-derived. Our jobs, our pay, the game's unused song.
 * See docs/society/bards.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BARDS_H
#define LF_BARDS_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_BARDS_SONG:
 *
 * The unused MIDI.BSA record a performance plays. It is not on a playlist.
 */
#define LF_BARDS_SONG "D1.HMI"

#define LF_TYPE_BARDS (lf_bards_get_type())

G_DECLARE_FINAL_TYPE(LfBards, lf_bards, LF, BARDS, GObject)

/**
 * lf_bards_attach:
 * @session: a session whose gameplay objects exist
 *
 * Returns: (transfer none): the session's object
 */
LfBards *
lf_bards_attach(LfSession *session);

/**
 * lf_bards_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the object, or %NULL before attach
 */
LfBards *
lf_bards_get_for_session(LfSession *session);

/**
 * lf_bards_pay:
 * @roll: a chance roll, clamped to 1 .. 100
 * @personality: live Personality
 *
 * The audience's pay: max(0, (@personality + clamp(@roll, 1, 100)) / 5).
 * A street performance pays three quarters of this, rounded down.
 *
 * Returns: the tavern pay in gold
 */
gint
lf_bards_pay(
	gint roll,
	gint personality
);

/**
 * lf_bards_perform:
 * @self: a bards object
 * @in_tavern: %TRUE in a tavern, %FALSE in the street
 * @roll: 1 .. 100; 0 draws from the session
 * @error: return location for a #GError
 *
 * The option off pays nothing and does not change the song. On, gold
 * rises by lf_bards_pay() (three quarters of that in the street) and
 * %LF_BARDS_SONG is played.
 *
 * Returns: the gold paid, 0 when the option is off
 */
gint
lf_bards_perform(
	LfBards  *self,
	gboolean  in_tavern,
	gint      roll,
	GError  **error
);

/**
 * lf_bards_join:
 * @self: a bards object
 * @error: return location for a #GError
 *
 * Membership is the guild save's optional "bards-rank" key, 0 once joined.
 * The option off refuses.
 *
 * Returns: %TRUE when the player is a member
 */
gboolean
lf_bards_join(
	LfBards  *self,
	GError  **error
);

/**
 * lf_bards_is_member:
 * @self: a bards object
 *
 * Returns: %TRUE when the rank key is at least 0
 */
gboolean
lf_bards_is_member(LfBards *self);

/**
 * lf_bards_offer_job:
 * @self: a bards object
 * @error: return location for a #GError
 *
 * Starts one of our jobs on the quest machine the journal already shows.
 * The option off, or a player who has not joined, returns 0.
 *
 * Returns: the run's uid, or 0
 */
guint64
lf_bards_offer_job(
	LfBards  *self,
	GError  **error
);

G_END_DECLS

#endif /* LF_BARDS_H */

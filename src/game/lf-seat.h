/*
 * lf-seat.h - sit on a chair, bench or stool; a castle throne is not a seat
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.4). rest.sit. The behaviour is re-derived; no mod code or
 * number is used. Sitting is not saved. See docs/game/seat.org.
 *
 * LF_SEAT_LOW and LF_SEAT_HIGH match the band lf_living_find_seat() uses
 * for an NPC. That finder does not know a throne and does not return the
 * hit tag, so the player rule does not call it. A throne that is part of
 * the castle model is tagged LF_SEAT_TAG_THRONE at build time
 * (LF_COLLISION_TAG_USER_FIRST + 2). The synthetic seat test tags its
 * throne the same way. No mesh is added.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SEAT_H
#define LF_SEAT_H

#include <glib-object.h>

#include "lf-types.h"
#include "physics/lf-player-motor.h"
#include "world/lf-collision-geometry.h"

G_BEGIN_DECLS

/**
 * LF_SEAT_LOW:
 *
 * Lowest seat surface above the floor, in metres. Matches the NPC finder.
 */
#define LF_SEAT_LOW (0.30f)

/**
 * LF_SEAT_HIGH:
 *
 * Highest seat surface above the floor, in metres. Matches the NPC finder.
 */
#define LF_SEAT_HIGH (0.70f)

/**
 * LF_SEAT_TAG_THRONE:
 *
 * Collision tag of furniture that is part of the castle model. Activate
 * never sits on it. Builders tag that geometry; an untagged triangle in
 * the seat band is a stool, chair or bench.
 */
#define LF_SEAT_TAG_THRONE (LF_COLLISION_TAG_USER_FIRST + 2u)

/**
 * LF_SEAT_FATIGUE_PER_SECOND:
 *
 * Classic fatigue units recovered each second while seated, when
 * rest.sit-fatigue is on. Our rate.
 */
#define LF_SEAT_FATIGUE_PER_SECOND (64)

#define LF_TYPE_SEAT (lf_seat_get_type())

G_DECLARE_FINAL_TYPE(LfSeat, lf_seat, LF, SEAT, GObject)

/**
 * lf_seat_attach:
 * @session: a session whose gameplay objects exist
 *
 * Attaches the seat object (once). Nothing is saved.
 *
 * Returns: (transfer none): the session's object
 */
LfSeat *
lf_seat_attach(LfSession *session);

/**
 * lf_seat_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the object, or %NULL before attach
 */
LfSeat *
lf_seat_get_for_session(LfSession *session);

/**
 * lf_seat_is_seated:
 * @self: an #LfSeat
 *
 * Returns: %TRUE while the player is sitting
 */
gboolean
lf_seat_is_seated(LfSeat *self);

/**
 * lf_seat_activate:
 * @session: a session
 * @eye: (array fixed-size=3): the activate ray's origin
 * @direction: (array fixed-size=3): the activate ray's direction
 *
 * When rest.sit is on: a second Activate stands, and a first Activate
 * sits when the ray hits a surface in the seat band whose normal points
 * up and whose tag is not %LF_SEAT_TAG_THRONE. A throne returns %FALSE
 * so the rest of Activate still runs. The motor is stopped by
 * lf_seat_apply_input(); the camera drop is the crouch height.
 *
 * Returns: %TRUE when the Activate was used to sit or stand
 */
gboolean
lf_seat_activate(
	LfSession    *session,
	const gfloat *eye,
	const gfloat *direction
);

/**
 * lf_seat_apply_input:
 * @session: a session
 * @input: the tick's movement intent
 *
 * While seated and rest.sit is on, zeroes forward, right, up and jump
 * and forces crouch. The motor still steps, so the height can fall.
 * Does not replace the session's input filter (the helm uses that).
 */
void
lf_seat_apply_input(
	LfSession    *session,
	LfMotorInput *input
);

/**
 * lf_seat_rest_key_allowed:
 * @session: a session, or %NULL
 *
 * %TRUE when rest.sit-only is off, the player is seated, or no seat
 * object is attached. The rest key and lf_rest_start() both ask this.
 */
gboolean
lf_seat_rest_key_allowed(LfSession *session);

/**
 * lf_seat_take_rest_menu:
 * @session: a session
 *
 * %TRUE once after a sit while rest.sit-menu is on, then %FALSE until
 * the next sit. The game opens the rest window on that one %TRUE.
 */
gboolean
lf_seat_take_rest_menu(LfSession *session);

G_END_DECLS

#endif /* LF_SEAT_H */

/*
 * lf-targeting-online-private.h - tab targeting on a realm
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The tab-targeting unit.  Not installed and not introspected: the
 * session's #LfMultibox (made with the online client) keeps one.  It
 * adds the other players' bodies of the room to the session's
 * #LfTargeting as units (by the realm's entity id: a member of the
 * player's group is friendly, with its party slot and vitals), marks the
 * player's own unit with its realm id, tells the room what the player
 * targets by id (%LF_ONLINE_OPCODE_TARGET_UNIT, again every few seconds
 * for players who came later) and keeps what the others target
 * (%LF_ONLINE_OPCODE_UNIT_TARGET) for their target-of-target and for
 * /assist.  A member made the target becomes the party target (M17's
 * party spells go to its body) and the party target set elsewhere (a
 * party frame, /target Name) becomes the target.
 */

#ifndef LF_TARGETING_ONLINE_PRIVATE_H
#define LF_TARGETING_ONLINE_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* seconds between repeats of an unchanged target for late comers */
#define LF_TARGETING_ONLINE_REPEAT_SECONDS (5.0)

/* the shortest gap between two target messages */
#define LF_TARGETING_ONLINE_MIN_SECONDS (0.25)

typedef struct _LfTargetingOnline LfTargetingOnline;

LfTargetingOnline *
lf_targeting_online_new(
	LfSession      *session,
	LfOnlineClient *client
);

void
lf_targeting_online_free(LfTargetingOnline *self);

/* one frame: the party target both ways, the player's target to the room */
void
lf_targeting_online_update(
	LfTargetingOnline *self,
	gdouble            delta
);

/* what the player whose body is @body targets, as the room heard it */
gboolean
lf_targeting_online_get_unit_target(
	LfTargetingOnline *self,
	guint64            body,
	guint8            *kind,
	guint64           *id
);

/* how many target messages the player sent (tests) */
guint
lf_targeting_online_get_sent_count(LfTargetingOnline *self);

G_END_DECLS

#endif /* LF_TARGETING_ONLINE_PRIVATE_H */

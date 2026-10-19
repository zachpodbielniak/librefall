/*
 * lf-online-peers-private.h - the other players' bodies and name plates
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2.  Not installed and not introspected: the online
 * feature keeps one #LfOnlinePeers.  Each replicated player of the
 * client's room becomes an #LfPlayerBody (the race's and gender's
 * townsperson sprites of the player's own ARENA2, as the third-person
 * body), walked by its interpolated position; the "peer-body-draw" hook
 * lets a mod draw it instead (the M14 Morrowind body).  Name plates are
 * drawn in the HUD pass from the same peers: the name, the guild tag
 * slot, the colour of the role and the party slot, and a chat bubble
 * with the speaker's last say or yell for six seconds.
 */

#ifndef LF_ONLINE_PEERS_PRIVATE_H
#define LF_ONLINE_PEERS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

typedef struct _LfOnlinePeers LfOnlinePeers;

/* the height of a name plate above a body's feet, world units */
#define LF_ONLINE_PEERS_PLATE_HEIGHT (2.2f)

LfOnlinePeers *
lf_online_peers_new(void);

void
lf_online_peers_free(LfOnlinePeers *self);

/* follows the client's replicated players; @origin turns room positions
 * into engine positions; @delta seconds since the last update */
void
lf_online_peers_update(
	LfOnlinePeers  *self,
	LfOnlineClient *client,
	const gfloat   *origin,
	gdouble         delta
);

/* forgets every body (offline, another room) */
void
lf_online_peers_clear(LfOnlinePeers *self);

guint
lf_online_peers_get_count(LfOnlinePeers *self);

/* the body of a peer, for tests and the window scripts (transfer none) */
LfPlayerBody *
lf_online_peers_get_body(
	LfOnlinePeers *self,
	guint64        entity
);

/*
 * LF_ONLINE_PEERS_NEAR:
 * The gaps batch 2 integration: a body whose feet stand nearer the eye
 * than this (flat, metres) is not drawn as a billboard: the camera would
 * stand inside its quad (a follower right behind its leader, two
 * followers on one spot) and it would cover half the view.
 */
#define LF_ONLINE_PEERS_NEAR (0.9f)

/* the 3D pass: bodies, each offered to "peer-body-draw" first (with the
 * worn looks @presence holds, M21); returns how many were drawn as
 * billboards (none nearer the eye than LF_ONLINE_PEERS_NEAR, which is
 * not offered either) */
guint
lf_online_peers_draw(
	LfOnlinePeers    *self,
	LfOnlinePresence *presence,
	LfHookBus        *hooks,
	LfAssets         *assets,
	const gfloat     *eye
);

/* "slot=appearance;..." of the worn looks @presence holds for @entity
 * ("" for none; transfer full) */
gchar *
lf_online_peers_looks_text(
	LfOnlinePresence *presence,
	guint64           entity
);

/* the HUD pass: name plates within @max_distance of @eye */
guint
lf_online_peers_draw_plates(
	LfOnlinePeers    *self,
	LfOnlinePresence *presence,
	const gfloat     *eye,
	const gfloat     *target,
	gfloat            fovy,
	gint              width,
	gint              height,
	gfloat            max_distance
);

/* the plate text of a peer ("Wren <Tag>", "[GM] Wren"); NULL unknown */
gchar *
lf_online_peers_plate_text(
	LfOnlinePeers    *self,
	LfOnlinePresence *presence,
	guint64           entity
);

void
lf_online_peers_release_gpu(LfOnlinePeers *self);

G_END_DECLS

#endif /* LF_ONLINE_PEERS_PRIVATE_H */

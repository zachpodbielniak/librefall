/*
 * lf-server-raids-private.h - how the server drives its world raids
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.3.  Not installed, not scanned.
 */

#ifndef LF_SERVER_RAIDS_PRIVATE_H
#define LF_SERVER_RAIDS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_server_raids_new:
 * The realm's raids of @server (borrowed: the server owns them): follows
 * the world's "event-due", "foe-hurt" and "foe-died" signals, stands the
 * raids' foes in the rooms that open (a foe provider of the world), adds
 * the world record's "raids" section to every save of the world and
 * restores it from the store.  Sites come later (lf_server_raids_add_site(),
 * the server key raids-sites).  Created after the world.
 */
LfServerRaids *
lf_server_raids_new(LfServer *server);

/* one fixed tick of @step seconds, after the world's (nothing runs while raids-enabled is off) */
void
lf_server_raids_tick(
	LfServerRaids *self,
	gdouble        step
);

/* the world action raid (list, status, lockouts); FALSE when it is not one or raids are off */
gboolean
lf_server_raids_handle(
	LfServerRaids *self,
	const gchar   *account,
	guint          opcode,
	GVariant      *payload
);

/* the seconds @account has stood in the fight of the raid @raid (its tag
 * board's presence; tests wait on it rather than on time) */
gdouble
lf_server_raids_get_presence(
	LfServerRaids *self,
	guint          raid,
	const gchar   *account
);

/* ends every raid without paying anyone and takes its foes out (the server stops) */
void
lf_server_raids_clear(LfServerRaids *self);

G_END_DECLS

#endif /* LF_SERVER_RAIDS_PRIVATE_H */

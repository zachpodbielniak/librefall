/*
 * lf-server-world-guilds-seam.c - the stand-in for G4's guilds accessor
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The gaps pass G1 prices the realm's journeys with the guild benefits of
 * a realm character's guilds (free passage, free rooms, the temples' fast
 * travel).  The guilds themselves are the gaps pass G4's "guilds"
 * section with its accessor lf_server_world_get_guilds() (same name and
 * shape, lf-server-world-private.h).  Until G4 is merged a character has
 * no guilds: this stand-in answers none.  THE INTEGRATOR DELETES THIS
 * FILE when merging G4 after G1 (the two definitions would clash at
 * link time, on purpose).
 */

#include "librefall.h"
#include "online/lf-server-world-private.h"

GVariant *
lf_server_world_get_guilds(
	LfServerWorld *self,
	const gchar   *account
){
	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);
	(void)account;
	return NULL;
}

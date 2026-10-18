/*
 * lf-portal-stone-private.h - the Portal Stone's places in the journey's save section
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected: the journey (lf-journey.c) saves
 * the stone's places in its own section.
 */

#ifndef LF_PORTAL_STONE_PRIVATE_H
#define LF_PORTAL_STONE_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* the places as `a(siidd)`: name, map pixel X, Y, world X, Z (floating) */
G_GNUC_INTERNAL GVariant *
lf_portal_stone_save_binds(LfPortalStone *self);

/* TRUE when @binds is a valid `a(siidd)` of at most five places */
G_GNUC_INTERNAL gboolean
lf_portal_stone_check_binds(
	GVariant  *binds,
	GError   **error
);

/* replaces the places with checked @binds */
G_GNUC_INTERNAL void
lf_portal_stone_restore_binds(
	LfPortalStone *self,
	GVariant      *binds
);

/* the item was used (the effect's payload): asks for a place */
G_GNUC_INTERNAL void
lf_portal_stone_request_use(LfPortalStone *self);

G_END_DECLS

#endif /* LF_PORTAL_STONE_PRIVATE_H */

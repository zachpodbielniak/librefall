/*
 * lf-location-builder-private.h - RMB blocks placed with a choice of what they carry
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The pack-gaps unit.  World of Daggerfall's farms and docks are RMB
 * blocks placed outside any location: their building doors lead into
 * interiors (docs/world/wod-locations.org), but their editor markers
 * (a town's start and enter flats) must not become markers of the map
 * pixel they stand in.  Not installed and not introspected.
 */

#ifndef LF_LOCATION_BUILDER_PRIVATE_H
#define LF_LOCATION_BUILDER_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* what a placed block carries besides its models, flats and ground */
typedef enum {
	LF_RMB_PLACE_DOORS   = 1 << 0,   /* static doors (building doors with their keys) */
	LF_RMB_PLACE_MARKERS = 1 << 1    /* the editor flats' start and enter markers */
} LfRmbPlaceFlags;

/*
 * lf_location_builder_add_rmb_placed:
 * lf_location_builder_add_rmb_at() with @flags (LfRmbPlaceFlags) instead
 * of the decorative switch: decorative is 0, a full block both flags.
 * Building doors carry the building key of layout position (0, 0).
 */
gboolean
lf_location_builder_add_rmb_placed(
	LfScene               *scene,
	LfRmbBlock            *block,
	const LfTransform     *unity_origin,
	const gchar           *scope,
	guint                  flags,
	const LfBuildOptions  *options,
	GError               **error
);

G_END_DECLS

#endif /* LF_LOCATION_BUILDER_PRIVATE_H */

/*
 * lf-wod-biomes-private.h - World of Daggerfall - Biomes: the sampler hook
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The terrain sampler paints the
 * climate map's rivers with the streams' painter through this.  See
 * docs/world/wod-terrain.org.
 */

#ifndef LF_WOD_BIOMES_PRIVATE_H
#define LF_WOD_BIOMES_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_wod_biomes_get_river_masks:
 * The river compass bits of every map pixel (LF_MAP_PIXEL_WIDTH x
 * LF_MAP_PIXEL_HEIGHT bytes, row-major by map Y), the layout
 * lf_terrain_streams_paint() reads; NULL without a climate map.  Owned
 * by @self and fixed once the map is read.
 */
const guint8 *
lf_wod_biomes_get_river_masks(LfWodBiomes *self);

G_END_DECLS

#endif /* LF_WOD_BIOMES_PRIVATE_H */

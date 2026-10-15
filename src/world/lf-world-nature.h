/*
 * lf-world-nature.h - nature billboards scattered over a map pixel
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WORLD_NATURE_H
#define LF_WORLD_NATURE_H

#include <glib-object.h>
#include "lf-types.h"
#include "world/lf-scene.h"
#include "world/lf-terrain-sampler.h"

G_BEGIN_DECLS

/**
 * LF_NATURE_MAX_STEEPNESS:
 *
 * Slopes steeper than this many degrees get no flats.
 */
#define LF_NATURE_MAX_STEEPNESS (50.0f)

/**
 * LF_NATURE_SLOPE_SINK_RATIO:
 *
 * Flats sink steepness / ratio engine units into the ground so trees
 * on slopes do not float.
 */
#define LF_NATURE_SLOPE_SINK_RATIO (70.0f)

/**
 * LF_NATURE_CLEARANCE:
 *
 * Tiles kept clear around a location's flattened rectangle.
 */
#define LF_NATURE_CLEARANCE (4)

/**
 * LfNatureFlat:
 * @archive: TEXTURE archive (the climate's nature set)
 * @record: record in the archive, 1-31
 * @position: engine position of the flat's base relative to the map
 *   pixel origin (its south-west corner; north is -Z)
 * @tile_x: tile column the flat stands on
 * @tile_y: tile row (counted northward) the flat stands on
 * @frame_seed: the random value Daggerfall Unity spends on a random
 *   start frame; use frame_seed % frame count
 *
 * One nature billboard (tree, bush, rock) on the open terrain.
 */
typedef struct {
	guint   archive;
	guint   record;
	gfloat  position[3];
	gint    tile_x;
	gint    tile_y;
	guint32 frame_seed;
} LfNatureFlat;

/**
 * lf_world_nature_layout:
 * @sample: a terrain sample
 * @winter: %TRUE in the winter season (snowy nature archives)
 * @n_flats: (out): the number of flats
 *
 * DefaultTerrainNature.LayoutNature.  Seeds the generator with the
 * pixel's terrain key, then walks the 128 x 128 tiles row by row from
 * the south: tiles steeper than %LF_NATURE_MAX_STEEPNESS or inside the
 * location rectangle grown by %LF_NATURE_CLEARANCE are skipped; dirt,
 * grass and stone tiles get a flat with chance 0.2, 0.9 and 0.05,
 * scaled by the pixel's world height / 128 (clamped to 0.4-1) and by
 * 0.25 in deserts; tiles below the beach line are skipped; the record
 * is drawn from 1-31.  Mesh replacements are not supported.
 *
 * The same pixel always gives the same flats.  The generator is a
 * reimplementation of UnityEngine.Random (closed source), so the
 * exact placement may differ from Daggerfall Unity's.
 *
 * Returns: (transfer full) (array length=n_flats) (nullable): the
 *   flats; free with g_free()
 */
LfNatureFlat *
lf_world_nature_layout(
	LfTerrainSample *sample,
	gboolean         winter,
	guint           *n_flats
);

/**
 * lf_world_nature_add_to_scene:
 * @scene: the scene to fill
 * @flats: (array length=n_flats): flats from lf_world_nature_layout()
 * @n_flats: number of flats
 * @origin: (array fixed-size=3): engine position of the map pixel origin
 * @error: return location for a #GError
 *
 * Adds each flat with lf_scene_add_flat() at @origin + its position
 * (so the %LF_HOOK_SPAWN_FLAT hook sees them).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_world_nature_add_to_scene(
	LfScene             *scene,
	const LfNatureFlat  *flats,
	guint                n_flats,
	const gfloat        *origin,
	GError             **error
);

G_END_DECLS

#endif /* LF_WORLD_NATURE_H */

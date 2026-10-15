/*
 * lf-coords.h - Daggerfall <-> engine coordinate conventions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_COORDS_H
#define LF_COORDS_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * LF_WORLD_SCALE:
 *
 * Engine units per Daggerfall unit.  1/40 (Daggerfall Unity's
 * MeshReader.GlobalScale) makes one engine unit roughly one metre while
 * keeping float precision.
 */
#define LF_WORLD_SCALE (0.025f)

/*
 * Axis conventions
 *
 * Daggerfall: X east, Y down, Z north (left-handed).
 * Engine (raylib/OpenGL): X east, Y up, Z south (right-handed), so
 * north is -Z.  The conversion is (x, -y, -z) * LF_WORLD_SCALE, a
 * rotation (no mirror), so faces keep their handedness: model faces are
 * fanned counter-clockwise around their stored normal, the reverse of
 * Daggerfall Unity's order (see lf_mesh_triangulate_submesh()).
 */

/**
 * lf_coords_df_to_engine:
 * @df: (array fixed-size=3): a Daggerfall position (units)
 * @out: (out caller-allocates) (array fixed-size=3): engine position
 */
void
lf_coords_df_to_engine(
	const gfloat *df,
	gfloat       *out
);

/**
 * lf_coords_df_normal_to_engine:
 * @df: (array fixed-size=3): a Daggerfall direction
 * @out: (out caller-allocates) (array fixed-size=3): engine direction,
 *   normalized (zero stays zero)
 */
void
lf_coords_df_normal_to_engine(
	const gfloat *df,
	gfloat       *out
);

G_END_DECLS

#endif /* LF_COORDS_H */

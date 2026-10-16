/*
 * lf-frustum-private.h - view frustum culling of axis-aligned boxes
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The overworld skips the map pixels (terrain chunks, location models,
 * nature flats) whose bounding box lies wholly outside the camera's
 * view.  The six planes come from the view-projection matrix (Gribb and
 * Hartmann); a box is outside when its corner furthest along a plane's
 * normal is still behind that plane.  The test is conservative: a box
 * that straddles a plane, or only touches the frustum's corners, is
 * kept.  Matrices are raylib's: sixteen floats by element number m0 ..
 * m15 (OpenGL column-major, translation in m12 .. m14), the view
 * applied before the projection.  See docs/world/performance.org.
 */

#ifndef LF_FRUSTUM_PRIVATE_H
#define LF_FRUSTUM_PRIVATE_H

#include <glib.h>

G_BEGIN_DECLS

/*
 * LfFrustum:
 * @planes: left, right, bottom, top, near, far; each (a, b, c, d) with
 *   a*x + b*y + c*z + d >= 0 inside (not normalized)
 */
typedef struct {
	gfloat planes[6][4];
} LfFrustum;

/*
 * lf_frustum_init:
 * @self: the frustum to fill
 * @view: the view (modelview) matrix, m0 .. m15
 * @projection: the projection matrix, m0 .. m15
 *
 * Extracts the planes of projection x view.
 */
void
lf_frustum_init(
	LfFrustum    *self,
	const gfloat *view,
	const gfloat *projection
);

/*
 * lf_frustum_test_box:
 * @self: the frustum
 * @min: the box's smallest corner (x, y, z)
 * @max: the box's largest corner
 *
 * Returns: %FALSE only when the box is certainly outside.
 */
gboolean
lf_frustum_test_box(
	const LfFrustum *self,
	const gfloat    *min,
	const gfloat    *max
);

G_END_DECLS

#endif /* LF_FRUSTUM_PRIVATE_H */

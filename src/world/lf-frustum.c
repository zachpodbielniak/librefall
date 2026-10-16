/*
 * lf-frustum.c - view frustum culling of axis-aligned boxes
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-frustum-private.h.
 */

#include "world/lf-frustum-private.h"

/*
 * lf_frustum_init:
 * The clip matrix is projection x view.  In element numbers (column c,
 * row r at 4c + r) raylib's MatrixMultiply(view, projection) gives
 * element 4i + j as the sum over k of view[4i + k] * projection[4k + j].
 * Row r of the clip matrix is then (m[r], m[4 + r], m[8 + r], m[12 + r]),
 * and the planes are row 3 plus or minus rows 0, 1 and 2.
 */
void
lf_frustum_init(
	LfFrustum    *self,
	const gfloat *view,
	const gfloat *projection
){
	gfloat m[16];
	guint i;
	guint j;
	guint p;

	g_return_if_fail(self != NULL);
	g_return_if_fail(view != NULL && projection != NULL);

	for (i = 0; i < 4; i++)
		for (j = 0; j < 4; j++)
			m[i * 4 + j] = view[i * 4 + 0] * projection[0 * 4 + j] +
			               view[i * 4 + 1] * projection[1 * 4 + j] +
			               view[i * 4 + 2] * projection[2 * 4 + j] +
			               view[i * 4 + 3] * projection[3 * 4 + j];

	/* plane p: row 3 + row (p / 2) for even p, row 3 - row (p / 2) for odd */
	for (p = 0; p < 6; p++) {
		guint row;
		gfloat sign;
		guint k;

		row = p / 2;
		sign = (p % 2 == 0) ? 1.0f : -1.0f;
		for (k = 0; k < 4; k++)
			self->planes[p][k] = m[4 * k + 3] + sign * m[4 * k + row];
	}
}

/*
 * lf_frustum_test_box:
 * For each plane the box corner furthest along the plane's normal (the
 * "positive vertex"); behind any plane means outside.
 */
gboolean
lf_frustum_test_box(
	const LfFrustum *self,
	const gfloat    *min,
	const gfloat    *max
){
	guint p;

	g_return_val_if_fail(self != NULL, TRUE);
	g_return_val_if_fail(min != NULL && max != NULL, TRUE);

	for (p = 0; p < 6; p++) {
		const gfloat *pl;
		gfloat x;
		gfloat y;
		gfloat z;

		pl = self->planes[p];
		x = pl[0] >= 0.0f ? max[0] : min[0];
		y = pl[1] >= 0.0f ? max[1] : min[1];
		z = pl[2] >= 0.0f ? max[2] : min[2];
		if (pl[0] * x + pl[1] * y + pl[2] * z + pl[3] < 0.0f)
			return FALSE;
	}
	return TRUE;
}

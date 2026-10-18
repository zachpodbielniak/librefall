/*
 * lf-vr-math.c - small matrix and vector helpers of the VR layer
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.7; see lf-vr-private.h.
 */

#include "vr/lf-vr-private.h"

#include <math.h>
#include <string.h>

void
lf_vr_mat4_identity(gfloat *m)
{
	gint i;

	for (i = 0; i < 16; i++)
		m[i] = (i % 5 == 0) ? 1.0f : 0.0f;
}

gboolean
lf_vr_mat4_is_identity(const gfloat *m)
{
	gint i;

	for (i = 0; i < 16; i++) {
		gfloat want;

		want = (i % 5 == 0) ? 1.0f : 0.0f;
		if (m[i] != want)
			return FALSE;
	}
	return TRUE;
}

void
lf_vr_mat4_multiply(
	const gfloat *a,
	const gfloat *b,
	gfloat       *out
){
	gint c;
	gint r;
	gint k;

	for (c = 0; c < 4; c++) {
		for (r = 0; r < 4; r++) {
			gfloat sum;

			sum = 0.0f;
			for (k = 0; k < 4; k++)
				sum += a[k * 4 + r] * b[c * 4 + k];
			out[c * 4 + r] = sum;
		}
	}
}

void
lf_vr_mat4_invert_rigid(
	const gfloat *m,
	gfloat       *out
){
	gint i;
	gint j;

	/* the rotation transposed, the translation rotated back and negated */
	for (i = 0; i < 3; i++) {
		for (j = 0; j < 3; j++)
			out[j * 4 + i] = m[i * 4 + j];
		out[12 + i] = -(m[i * 4 + 0] * m[12] + m[i * 4 + 1] * m[13] + m[i * 4 + 2] * m[14]);
	}
	out[3] = 0.0f;
	out[7] = 0.0f;
	out[11] = 0.0f;
	out[15] = 1.0f;
}

void
lf_vr_vec3_normalize(gfloat *v)
{
	gfloat length;

	length = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	if (length < 1e-9f)
		return;
	v[0] /= length;
	v[1] /= length;
	v[2] /= length;
}

gfloat
lf_vr_vec3_dot(
	const gfloat *a,
	const gfloat *b
){
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

void
lf_vr_direction_to_look(
	const gfloat *direction,
	gfloat       *yaw,
	gfloat       *pitch
){
	gfloat y;

	if (yaw != NULL)
		*yaw = (gfloat)(atan2((gdouble)direction[0], (gdouble)direction[2]) * 180.0 / G_PI);
	if (pitch != NULL) {
		y = CLAMP(direction[1], -1.0f, 1.0f);
		*pitch = (gfloat)(asin((gdouble)y) * 180.0 / G_PI);
	}
}

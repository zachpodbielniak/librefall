/*
 * lf-transform.c - placement matrices compatible with Daggerfall Unity
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Unity's Quaternion.Euler (x, y, z) rotates about Z first, then X,
 * then Y, i.e. R = Ry × Rx × Rz with the usual rotation matrices (the
 * numeric formulas do not depend on handedness).  TRS = T × R × S.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* element (row, col) of a column-major matrix */
#define M(t, row, col) ((t)->m[(col) * 4 + (row)])

void
lf_transform_identity(LfTransform *out)
{
	memset(out, 0, sizeof(*out));
	out->m[0] = 1.0f;
	out->m[5] = 1.0f;
	out->m[10] = 1.0f;
	out->m[15] = 1.0f;
}

void
lf_transform_multiply(
	const LfTransform *a,
	const LfTransform *b,
	LfTransform       *out
){
	LfTransform r;
	guint row;
	guint col;

	/* compute into a temporary so @out may alias an operand */
	for (row = 0; row < 4; row++) {
		for (col = 0; col < 4; col++) {
			gfloat sum;
			guint k;

			sum = 0.0f;
			for (k = 0; k < 4; k++)
				sum += M(a, row, k) * M(b, k, col);
			M(&r, row, col) = sum;
		}
	}
	*out = r;
}

static void
rotation_axis(
	guint        axis,
	gdouble      degrees,
	LfTransform *out
){
	gfloat c;
	gfloat s;

	c = (gfloat)cos(degrees * G_PI / 180.0);
	s = (gfloat)sin(degrees * G_PI / 180.0);
	lf_transform_identity(out);

	switch (axis) {
	case 0:   /* X */
		M(out, 1, 1) = c;
		M(out, 1, 2) = -s;
		M(out, 2, 1) = s;
		M(out, 2, 2) = c;
		break;
	case 1:   /* Y */
		M(out, 0, 0) = c;
		M(out, 0, 2) = s;
		M(out, 2, 0) = -s;
		M(out, 2, 2) = c;
		break;
	default:  /* Z */
		M(out, 0, 0) = c;
		M(out, 0, 1) = -s;
		M(out, 1, 0) = s;
		M(out, 1, 1) = c;
		break;
	}
}

void
lf_transform_rotation(
	guint        axis,
	gfloat       degrees,
	LfTransform *out
){
	rotation_axis(axis, degrees, out);
}

void
lf_transform_unity_trs(
	const gfloat *position,
	const gfloat *euler_degrees,
	const gfloat *scale,
	LfTransform  *out
){
	LfTransform rx;
	LfTransform ry;
	LfTransform rz;
	LfTransform r;
	guint axis;

	rotation_axis(0, euler_degrees[0], &rx);
	rotation_axis(1, euler_degrees[1], &ry);
	rotation_axis(2, euler_degrees[2], &rz);

	/* R = Ry * Rx * Rz */
	lf_transform_multiply(&rx, &rz, &r);
	lf_transform_multiply(&ry, &r, &r);

	/* scale the basis columns, then translate */
	*out = r;
	if (scale != NULL) {
		for (axis = 0; axis < 3; axis++) {
			guint row;

			for (row = 0; row < 3; row++)
				M(out, row, axis) *= scale[axis];
		}
	}
	M(out, 0, 3) = position[0];
	M(out, 1, 3) = position[1];
	M(out, 2, 3) = position[2];
}

void
lf_transform_from_unity(
	const LfTransform *unity,
	LfTransform       *out
){
	LfTransform r;
	guint row;
	guint col;

	/* (S M S)[i][j] = s_i * M[i][j] * s_j with s = (1, 1, -1, 1) */
	for (row = 0; row < 4; row++) {
		for (col = 0; col < 4; col++) {
			gfloat sign;

			sign = ((row == 2) ? -1.0f : 1.0f) * ((col == 2) ? -1.0f : 1.0f);
			M(&r, row, col) = M(unity, row, col) * sign;
		}
	}
	*out = r;
}

void
lf_transform_apply(
	const LfTransform *self,
	const gfloat      *point,
	gfloat            *out
){
	gfloat r[3];
	guint row;

	for (row = 0; row < 3; row++)
		r[row] = M(self, row, 0) * point[0] + M(self, row, 1) * point[1] +
		         M(self, row, 2) * point[2] + M(self, row, 3);
	out[0] = r[0];
	out[1] = r[1];
	out[2] = r[2];
}

GrlMatrix *
lf_transform_to_grl(const LfTransform *self)
{
	GrlMatrix *m;

	/* GrlMatrix mirrors raylib's Matrix: field mRC... named by storage
	 * index in column-major order (m0..m15) */
	m = grl_matrix_new();
	m->m0 = self->m[0];   m->m1 = self->m[1];   m->m2 = self->m[2];   m->m3 = self->m[3];
	m->m4 = self->m[4];   m->m5 = self->m[5];   m->m6 = self->m[6];   m->m7 = self->m[7];
	m->m8 = self->m[8];   m->m9 = self->m[9];   m->m10 = self->m[10]; m->m11 = self->m[11];
	m->m12 = self->m[12]; m->m13 = self->m[13]; m->m14 = self->m[14]; m->m15 = self->m[15];
	return m;
}

/*
 * lf-transform.h - placement matrices compatible with Daggerfall Unity
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TRANSFORM_H
#define LF_TRANSFORM_H

#include <glib-object.h>
#include <graylib.h>

G_BEGIN_DECLS

/**
 * LfTransform:
 * @m: 16 floats, column-major (OpenGL/raylib layout: m[12..14] is the
 *   translation)
 *
 * A 4x4 affine transform.
 *
 * Block layouts in Daggerfall Unity compose Unity-space matrices
 * (left-handed, Euler angles applied Z, then X, then Y).  Porting that
 * arithmetic verbatim and converting the result once keeps every
 * rotation sign identical to DFU: lf_transform_from_unity() conjugates
 * a Unity-space matrix by the Z mirror that separates Unity space from
 * engine space (see docs/world/coordinates.org).
 */
typedef struct {
	gfloat m[16];
} LfTransform;

/**
 * lf_transform_identity:
 * @out: (out caller-allocates): the identity transform
 */
void
lf_transform_identity(LfTransform *out);

/**
 * lf_transform_unity_trs:
 * @position: (array fixed-size=3): translation, Unity space
 * @euler_degrees: (array fixed-size=3): Unity Euler angles (x, y, z)
 * @scale: (array fixed-size=3) (nullable): scale, %NULL for 1
 * @out: (out caller-allocates): the Unity-space matrix, equal to
 *   Matrix4x4.TRS (position, Quaternion.Euler (euler), scale)
 */
void
lf_transform_unity_trs(
	const gfloat *position,
	const gfloat *euler_degrees,
	const gfloat *scale,
	LfTransform  *out
);

/**
 * lf_transform_rotation:
 * @axis: 0 = X, 1 = Y, 2 = Z
 * @degrees: angle (Unity sign convention)
 * @out: (out caller-allocates): the rotation matrix, as
 *   Matrix4x4.TRS (0, Quaternion.Euler (axis * degrees), 1)
 */
void
lf_transform_rotation(
	guint        axis,
	gfloat       degrees,
	LfTransform *out
);

/**
 * lf_transform_multiply:
 * @a: left operand
 * @b: right operand
 * @out: (out caller-allocates): a × b (b applied first); may alias @a or @b
 */
void
lf_transform_multiply(
	const LfTransform *a,
	const LfTransform *b,
	LfTransform       *out
);

/**
 * lf_transform_from_unity:
 * @unity: a Unity-space transform
 * @out: (out caller-allocates): the same placement in engine space,
 *   S × unity × S with S = diag (1, 1, -1); may alias @unity
 */
void
lf_transform_from_unity(
	const LfTransform *unity,
	LfTransform       *out
);

/**
 * lf_transform_apply:
 * @self: a transform
 * @point: (array fixed-size=3): a point
 * @out: (out caller-allocates) (array fixed-size=3): the transformed point
 */
void
lf_transform_apply(
	const LfTransform *self,
	const gfloat      *point,
	gfloat            *out
);

/**
 * lf_transform_to_grl:
 * @self: a transform
 *
 * Returns: (transfer full): the same matrix as a #GrlMatrix
 */
GrlMatrix *
lf_transform_to_grl(const LfTransform *self);

G_END_DECLS

#endif /* LF_TRANSFORM_H */

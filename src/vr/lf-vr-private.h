/*
 * lf-vr-private.h - small matrix and vector helpers of the VR layer
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.7.  Not installed and not introspected.  Matrices are
 * 4x4 column-major (OpenGL order, translation in [12..14]), as
 * #LrgVRService reports them.
 */

#ifndef LF_VR_PRIVATE_H
#define LF_VR_PRIVATE_H

#include <glib.h>

G_BEGIN_DECLS

/* the identity */
void
lf_vr_mat4_identity(gfloat *m);

/* TRUE for the identity (what a runtime reports before it tracks) */
gboolean
lf_vr_mat4_is_identity(const gfloat *m);

/* out = a * b; out may not alias a or b */
void
lf_vr_mat4_multiply(
	const gfloat *a,
	const gfloat *b,
	gfloat       *out
);

/* out = the inverse of a rigid transform (rotation + translation) */
void
lf_vr_mat4_invert_rigid(
	const gfloat *m,
	gfloat       *out
);

/* v / |v|, zero stays zero */
void
lf_vr_vec3_normalize(gfloat *v);

/* a . b */
gfloat
lf_vr_vec3_dot(
	const gfloat *a,
	const gfloat *b
);

/* a unit direction as an #LfCameraRig look: yaw 0 = +Z, 90 = +X,
 * pitch positive up, degrees; either output may be NULL */
void
lf_vr_direction_to_look(
	const gfloat *direction,
	gfloat       *yaw,
	gfloat       *pitch
);

G_END_DECLS

#endif /* LF_VR_PRIVATE_H */

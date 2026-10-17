/*
 * lf-map-transform.c - the affine maps between a map tab's plane and its sheet
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every map tab paints its own plane (map pixels, town layout pixels or
 * engine metres) onto a sheet of pixels; one affine map covers pan, zoom
 * and the town map's rotation, and its inverse is how a click on the
 * sheet finds the point under it.  Pure arithmetic: no GPU, no session.
 */

#include "librefall.h"

#include <math.h>

G_DEFINE_BOXED_TYPE(LfMapTransform, lf_map_transform, lf_map_transform_copy, lf_map_transform_free)

LfMapTransform *
lf_map_transform_copy(const LfMapTransform *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	return (LfMapTransform *)g_memdup2(self, sizeof(LfMapTransform));
}

void
lf_map_transform_free(LfMapTransform *self)
{
	g_free(self);
}

void
lf_map_transform_init_identity(LfMapTransform *self)
{
	g_return_if_fail(self != NULL);

	self->xx = 1.0;
	self->xy = 0.0;
	self->x0 = 0.0;
	self->yx = 0.0;
	self->yy = 1.0;
	self->y0 = 0.0;
}

/*
 * lf_map_transform_init_view:
 * sheet = R(rotation) * (source - centre) * scale + sheet centre, the
 * rotation clockwise on a y-down sheet (as raylib's DrawTexturePro and
 * the town map turn).
 */
void
lf_map_transform_init_view(
	LfMapTransform *self,
	gdouble         centre_x,
	gdouble         centre_y,
	gdouble         scale,
	gdouble         rotation,
	gdouble         sheet_width,
	gdouble         sheet_height
){
	gdouble c;
	gdouble s;

	g_return_if_fail(self != NULL);

	if (!isfinite(scale) || scale <= 0.0)
		scale = 1.0;
	if (!isfinite(rotation))
		rotation = 0.0;
	c = cos(rotation * G_PI / 180.0) * scale;
	s = sin(rotation * G_PI / 180.0) * scale;
	self->xx = c;
	self->xy = -s;
	self->yx = s;
	self->yy = c;
	self->x0 = sheet_width * 0.5 - (c * centre_x - s * centre_y);
	self->y0 = sheet_height * 0.5 - (s * centre_x + c * centre_y);
}

gdouble
lf_map_transform_fit_scale(
	gdouble src_width,
	gdouble src_height,
	gdouble sheet_width,
	gdouble sheet_height,
	gdouble margin
){
	gdouble w;
	gdouble h;

	w = sheet_width - 2.0 * margin;
	h = sheet_height - 2.0 * margin;
	if (!(src_width > 0.0) || !(src_height > 0.0) || !(w > 0.0) || !(h > 0.0))
		return 1.0;
	return MIN(w / src_width, h / src_height);
}

void
lf_map_transform_apply(
	const LfMapTransform *self,
	gdouble               x,
	gdouble               y,
	gdouble              *out_x,
	gdouble              *out_y
){
	g_return_if_fail(self != NULL);

	if (out_x != NULL)
		*out_x = self->xx * x + self->xy * y + self->x0;
	if (out_y != NULL)
		*out_y = self->yx * x + self->yy * y + self->y0;
}

gboolean
lf_map_transform_invert(
	const LfMapTransform *self,
	LfMapTransform       *out_inverse
){
	gdouble det;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(out_inverse != NULL, FALSE);

	det = self->xx * self->yy - self->xy * self->yx;
	if (!isfinite(det) || fabs(det) < 1e-12) {
		lf_map_transform_init_identity(out_inverse);
		return FALSE;
	}
	/* the 2x2 inverse, then the translation taken back through it */
	out_inverse->xx = self->yy / det;
	out_inverse->xy = -self->xy / det;
	out_inverse->yx = -self->yx / det;
	out_inverse->yy = self->xx / det;
	out_inverse->x0 = -(out_inverse->xx * self->x0 + out_inverse->xy * self->y0);
	out_inverse->y0 = -(out_inverse->yx * self->x0 + out_inverse->yy * self->y0);
	return TRUE;
}

gboolean
lf_map_transform_unapply(
	const LfMapTransform *self,
	gdouble               sheet_x,
	gdouble               sheet_y,
	gdouble              *out_x,
	gdouble              *out_y
){
	LfMapTransform inverse;

	g_return_val_if_fail(self != NULL, FALSE);

	if (!lf_map_transform_invert(self, &inverse))
		return FALSE;
	lf_map_transform_apply(&inverse, sheet_x, sheet_y, out_x, out_y);
	return TRUE;
}

gdouble
lf_map_transform_get_scale(const LfMapTransform *self)
{
	g_return_val_if_fail(self != NULL, 1.0);

	return sqrt(self->xx * self->xx + self->yx * self->yx);
}

/*
 * lf_map_engine_to_map_pixel:
 * The corner is the south-west one, i.e. map point (pixel_x, pixel_y +
 * 1) since map Y grows southwards; east adds to X, north takes from Y.
 */
void
lf_map_engine_to_map_pixel(
	gint          pixel_x,
	gint          pixel_y,
	const gfloat *corner,
	const gfloat *position,
	gdouble      *out_x,
	gdouble      *out_y
){
	gdouble east;
	gdouble north;

	g_return_if_fail(corner != NULL && position != NULL);
	g_return_if_fail(out_x != NULL && out_y != NULL);

	east = (gdouble)position[0] - (gdouble)corner[0];
	north = -((gdouble)position[2] - (gdouble)corner[2]);
	*out_x = (gdouble)pixel_x + east / LF_MAP_PIXEL_METRES;
	*out_y = (gdouble)pixel_y + 1.0 - north / LF_MAP_PIXEL_METRES;
}

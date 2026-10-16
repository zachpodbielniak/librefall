/*
 * lf-automap-camera.c - the automap's view: top or 3D, rotation, zoom, pan, slice
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Defaults and the slice shading follow Daggerfall Unity's
 * DaggerfallAutomapWindow (camera constants, ResetCameraTransform*,
 * SlicingBiasY) and its DaggerfallAutomap shader (fragments above the
 * slice plane are discarded; colour fades with the distance below it;
 * grey for geometry not visited in this run).  MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity.  DFU colours with the
 * models' textures; librefall uses a flat palette per surface kind.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* default 3D elevation: atan(8 / 20) */
#define DEFAULT_PITCH (21.80141f)
#define PITCH_MIN     (5.0f)
#define PITCH_MAX     (85.0f)

/* shader: colour *= 1 - min(0.6, distance / 20) */
#define FADE_DISTANCE (20.0f)
#define FADE_MAX      (0.6f)

G_DEFINE_ENUM_TYPE(LfAutomapViewMode, lf_automap_view_mode,
	G_DEFINE_ENUM_VALUE(LF_AUTOMAP_VIEW_TOP, "top"),
	G_DEFINE_ENUM_VALUE(LF_AUTOMAP_VIEW_3D, "3d"))

struct _LfAutomapCamera {
	GObject            parent_instance;

	LfAutomapViewMode  mode;
	gfloat             pivot[3];
	gfloat             rotation;   /* degrees, 0 .. 360 */
	gfloat             pitch;      /* 3D elevation, degrees */
	gfloat             zoom;
	gfloat             slice_bias;
};

G_DEFINE_FINAL_TYPE(LfAutomapCamera, lf_automap_camera, G_TYPE_OBJECT)

static void
lf_automap_camera_class_init(LfAutomapCameraClass *klass)
{
	(void)klass;
}

static void
lf_automap_camera_init(LfAutomapCamera *self)
{
	self->mode = LF_AUTOMAP_VIEW_TOP;
	self->pitch = DEFAULT_PITCH;
	self->zoom = 1.0f;
	self->slice_bias = LF_AUTOMAP_SLICE_BIAS;
}

LfAutomapCamera *
lf_automap_camera_new(void)
{
	return (LfAutomapCamera *)g_object_new(LF_TYPE_AUTOMAP_CAMERA, NULL);
}

void
lf_automap_camera_reset(
	LfAutomapCamera *self,
	const gfloat    *pivot
){
	g_return_if_fail(LF_IS_AUTOMAP_CAMERA(self));
	g_return_if_fail(pivot != NULL);

	if (isfinite(pivot[0]) && isfinite(pivot[1]) && isfinite(pivot[2]))
		memcpy(self->pivot, pivot, sizeof(self->pivot));
	self->rotation = 0.0f;
	self->pitch = DEFAULT_PITCH;
	self->zoom = 1.0f;
	self->slice_bias = LF_AUTOMAP_SLICE_BIAS;
}

LfAutomapViewMode
lf_automap_camera_get_mode(LfAutomapCamera *self)
{
	g_return_val_if_fail(LF_IS_AUTOMAP_CAMERA(self), LF_AUTOMAP_VIEW_TOP);

	return self->mode;
}

void
lf_automap_camera_set_mode(
	LfAutomapCamera   *self,
	LfAutomapViewMode  mode
){
	g_return_if_fail(LF_IS_AUTOMAP_CAMERA(self));

	self->mode = mode == LF_AUTOMAP_VIEW_3D ? LF_AUTOMAP_VIEW_3D : LF_AUTOMAP_VIEW_TOP;
}

LfAutomapViewMode
lf_automap_camera_toggle_mode(LfAutomapCamera *self)
{
	g_return_val_if_fail(LF_IS_AUTOMAP_CAMERA(self), LF_AUTOMAP_VIEW_TOP);

	self->mode = self->mode == LF_AUTOMAP_VIEW_TOP ? LF_AUTOMAP_VIEW_3D : LF_AUTOMAP_VIEW_TOP;
	return self->mode;
}

void
lf_automap_camera_get_pivot(
	LfAutomapCamera *self,
	gfloat          *out
){
	g_return_if_fail(LF_IS_AUTOMAP_CAMERA(self));
	g_return_if_fail(out != NULL);

	memcpy(out, self->pivot, sizeof(self->pivot));
}

gfloat
lf_automap_camera_get_rotation(LfAutomapCamera *self)
{
	g_return_val_if_fail(LF_IS_AUTOMAP_CAMERA(self), 0.0f);

	return self->rotation;
}

void
lf_automap_camera_rotate(
	LfAutomapCamera *self,
	gfloat           degrees
){
	g_return_if_fail(LF_IS_AUTOMAP_CAMERA(self));

	if (!isfinite(degrees))
		return;
	self->rotation = fmodf(self->rotation + degrees, 360.0f);
	if (self->rotation < 0.0f)
		self->rotation += 360.0f;
}

gfloat
lf_automap_camera_get_pitch(LfAutomapCamera *self)
{
	g_return_val_if_fail(LF_IS_AUTOMAP_CAMERA(self), DEFAULT_PITCH);

	return self->pitch;
}

void
lf_automap_camera_tilt(
	LfAutomapCamera *self,
	gfloat           degrees
){
	g_return_if_fail(LF_IS_AUTOMAP_CAMERA(self));

	if (isfinite(degrees))
		self->pitch = CLAMP(self->pitch + degrees, PITCH_MIN, PITCH_MAX);
}

gfloat
lf_automap_camera_get_zoom(LfAutomapCamera *self)
{
	g_return_val_if_fail(LF_IS_AUTOMAP_CAMERA(self), 1.0f);

	return self->zoom;
}

void
lf_automap_camera_zoom(
	LfAutomapCamera *self,
	gfloat           factor
){
	g_return_if_fail(LF_IS_AUTOMAP_CAMERA(self));

	if (isfinite(factor) && factor > 0.0f)
		self->zoom = CLAMP(self->zoom * factor, LF_AUTOMAP_ZOOM_MIN, LF_AUTOMAP_ZOOM_MAX);
}

/*
 * lf_automap_camera_get_axes:
 * Up is north (0, 0, -1) turned by the rotation about +Y; right is the
 * up vector turned a further 90 degrees (east at rotation 0).
 */
void
lf_automap_camera_get_axes(
	LfAutomapCamera *self,
	gfloat          *out_up,
	gfloat          *out_right
){
	gdouble r;

	g_return_if_fail(LF_IS_AUTOMAP_CAMERA(self));
	g_return_if_fail(out_up != NULL && out_right != NULL);

	r = (gdouble)self->rotation * G_PI / 180.0;
	out_up[0] = (gfloat)-sin(r);
	out_up[1] = 0.0f;
	out_up[2] = (gfloat)-cos(r);
	out_right[0] = (gfloat)cos(r);
	out_right[1] = 0.0f;
	out_right[2] = (gfloat)-sin(r);
}

void
lf_automap_camera_pan(
	LfAutomapCamera *self,
	gfloat           up,
	gfloat           right
){
	gfloat u[3];
	gfloat r[3];

	g_return_if_fail(LF_IS_AUTOMAP_CAMERA(self));

	if (!isfinite(up) || !isfinite(right))
		return;
	lf_automap_camera_get_axes(self, u, r);
	self->pivot[0] += u[0] * up + r[0] * right;
	self->pivot[2] += u[2] * up + r[2] * right;
}

gfloat
lf_automap_camera_get_slice_bias(LfAutomapCamera *self)
{
	g_return_val_if_fail(LF_IS_AUTOMAP_CAMERA(self), LF_AUTOMAP_SLICE_BIAS);

	return self->slice_bias;
}

void
lf_automap_camera_move_slice(
	LfAutomapCamera *self,
	gfloat           metres
){
	g_return_if_fail(LF_IS_AUTOMAP_CAMERA(self));

	if (isfinite(metres))
		self->slice_bias = CLAMP(self->slice_bias + metres, -1000.0f, 1000.0f);
}

gfloat
lf_automap_camera_get_slice_y(
	LfAutomapCamera *self,
	gfloat           eye_y
){
	g_return_val_if_fail(LF_IS_AUTOMAP_CAMERA(self), eye_y);

	return eye_y + self->slice_bias;
}

/*
 * lf_automap_camera_compute:
 * Top: straight above the pivot, screen up along the up axis.  3D:
 * behind the pivot (against the up axis) at the elevation pitch; the
 * distance is DFU's sqrt(8^2 + 20^2) times the zoom.
 */
void
lf_automap_camera_compute(
	LfAutomapCamera *self,
	gfloat          *out_position,
	gfloat          *out_target,
	gfloat          *out_up,
	gfloat          *out_fovy
){
	gfloat u[3];
	gfloat r[3];

	g_return_if_fail(LF_IS_AUTOMAP_CAMERA(self));
	g_return_if_fail(out_position != NULL && out_target != NULL && out_up != NULL);

	lf_automap_camera_get_axes(self, u, r);
	memcpy(out_target, self->pivot, sizeof(self->pivot));

	if (self->mode == LF_AUTOMAP_VIEW_TOP) {
		out_position[0] = self->pivot[0];
		out_position[1] = self->pivot[1] + LF_AUTOMAP_TOP_HEIGHT * self->zoom;
		out_position[2] = self->pivot[2];
		memcpy(out_up, u, sizeof(u));
		if (out_fovy != NULL)
			*out_fovy = LF_AUTOMAP_TOP_FOV;
		return;
	}

	{
		gdouble distance;
		gdouble pitch;
		gdouble back;
		gdouble rise;

		distance = sqrt((gdouble)(LF_AUTOMAP_3D_HEIGHT * LF_AUTOMAP_3D_HEIGHT +
		                          LF_AUTOMAP_3D_BACK * LF_AUTOMAP_3D_BACK)) * (gdouble)self->zoom;
		pitch = (gdouble)self->pitch * G_PI / 180.0;
		back = distance * cos(pitch);
		rise = distance * sin(pitch);
		out_position[0] = self->pivot[0] - u[0] * (gfloat)back;
		out_position[1] = self->pivot[1] + (gfloat)rise;
		out_position[2] = self->pivot[2] - u[2] * (gfloat)back;
		out_up[0] = 0.0f;
		out_up[1] = 1.0f;
		out_up[2] = 0.0f;
		if (out_fovy != NULL)
			*out_fovy = LF_AUTOMAP_3D_FOV;
	}
}

/* --- colours and slicing --- */

/* the palette, linear 0 .. 1 */
static const gfloat palette[][3] = {
	{ 0.50f, 0.42f, 0.30f },   /* floor: earth */
	{ 0.86f, 0.80f, 0.64f },   /* wall: pale stone */
	{ 0.72f, 0.36f, 0.12f },   /* door: wood */
	{ 0.00f, 0.30f, 0.50f },   /* water: DFU _WaterColor */
	{ 0.62f, 0.58f, 0.38f }    /* ladder */
};

void
lf_automap_surface_color(
	LfAutomapSurface  surface,
	gfloat            height,
	gfloat            slice_y,
	gboolean          visited,
	gfloat           *out_rgba
){
	gfloat fade;
	gfloat distance;
	guint kind;
	guint i;

	g_return_if_fail(out_rgba != NULL);

	kind = (guint)surface < G_N_ELEMENTS(palette) ? (guint)surface : (guint)LF_AUTOMAP_SURFACE_WALL;
	for (i = 0; i < 3; i++)
		out_rgba[i] = palette[kind][i];
	out_rgba[3] = 1.0f;

	/* the shader's fade below the slice plane */
	distance = fabsf(MIN(height, slice_y) - slice_y);
	fade = 1.0f - MIN(FADE_MAX, distance / FADE_DISTANCE);
	if (!isfinite(fade))
		fade = 1.0f - FADE_MAX;
	for (i = 0; i < 3; i++)
		out_rgba[i] *= fade;

	/* RENDER_IN_GRAYSCALE: luminance */
	if (!visited) {
		gfloat grey;

		grey = out_rgba[0] * 0.3f + out_rgba[1] * 0.59f + out_rgba[2] * 0.11f;
		out_rgba[0] = grey;
		out_rgba[1] = grey;
		out_rgba[2] = grey;
	}
}

/* the point where segment p -> q crosses y = plane_y */
static void
crossing(
	const gfloat *p,
	const gfloat *q,
	gfloat        plane_y,
	gfloat       *out
){
	gfloat t;

	t = (plane_y - p[1]) / (q[1] - p[1]);
	out[0] = p[0] + (q[0] - p[0]) * t;
	out[1] = plane_y;
	out[2] = p[2] + (q[2] - p[2]) * t;
}

/*
 * lf_automap_clip_below:
 * Sutherland-Hodgman against one plane: the polygon kept has at most
 * four corners, fanned into at most two triangles.
 */
guint
lf_automap_clip_below(
	const gfloat *triangle,
	gfloat        plane_y,
	gfloat       *out_triangles
){
	gfloat poly[4][3];
	guint n;
	guint i;

	g_return_val_if_fail(triangle != NULL && out_triangles != NULL, 0);

	n = 0;
	for (i = 0; i < 3; i++) {
		const gfloat *p;
		const gfloat *q;
		gboolean p_in;
		gboolean q_in;

		p = triangle + i * 3u;
		q = triangle + ((i + 1u) % 3u) * 3u;
		p_in = p[1] <= plane_y;
		q_in = q[1] <= plane_y;
		if (p_in)
			memcpy(poly[n++], p, 3u * sizeof(gfloat));
		if (p_in != q_in && n < 4)
			crossing(p, q, plane_y, poly[n++]);
	}
	if (n < 3)
		return 0;
	memcpy(out_triangles, poly[0], 3u * sizeof(gfloat));
	memcpy(out_triangles + 3, poly[1], 3u * sizeof(gfloat));
	memcpy(out_triangles + 6, poly[2], 3u * sizeof(gfloat));
	if (n == 3)
		return 1;
	memcpy(out_triangles + 9, poly[0], 3u * sizeof(gfloat));
	memcpy(out_triangles + 12, poly[2], 3u * sizeof(gfloat));
	memcpy(out_triangles + 15, poly[3], 3u * sizeof(gfloat));
	return 2;
}

/*
 * lf_automap_wall_footprint:
 * The pair of corners farthest apart on the ground plane gives the
 * wall's line; the band is that line widened by half @width either
 * side, lifted to the highest corner.
 */
gboolean
lf_automap_wall_footprint(
	const gfloat *triangle,
	gfloat        width,
	gfloat       *out_quad
){
	gfloat best;
	gfloat top;
	gfloat dx;
	gfloat dz;
	gfloat nx;
	gfloat nz;
	gfloat length;
	guint a;
	guint b;
	guint i;
	guint j;

	g_return_val_if_fail(triangle != NULL && out_quad != NULL, FALSE);

	if (!(width > 0.0f) || !isfinite(width))
		return FALSE;

	/* the longest horizontal edge and the highest corner */
	best = -1.0f;
	a = 0;
	b = 1;
	top = triangle[1];
	for (i = 0; i < 3; i++) {
		top = MAX(top, triangle[i * 3u + 1u]);
		for (j = i + 1u; j < 3; j++) {
			gfloat ex;
			gfloat ez;
			gfloat d;

			ex = triangle[j * 3u] - triangle[i * 3u];
			ez = triangle[j * 3u + 2u] - triangle[i * 3u + 2u];
			d = ex * ex + ez * ez;
			if (d > best) {
				best = d;
				a = i;
				b = j;
			}
		}
	}
	if (!(best > 1e-4f) || !isfinite(best) || !isfinite(top))
		return FALSE;

	/* the band: the line's two ends pushed half the width either way */
	length = sqrtf(best);
	dx = (triangle[b * 3u] - triangle[a * 3u]) / length;
	dz = (triangle[b * 3u + 2u] - triangle[a * 3u + 2u]) / length;
	nx = -dz * width * 0.5f;
	nz = dx * width * 0.5f;

	out_quad[0] = triangle[a * 3u] + nx;
	out_quad[1] = top;
	out_quad[2] = triangle[a * 3u + 2u] + nz;
	out_quad[3] = triangle[b * 3u] + nx;
	out_quad[4] = top;
	out_quad[5] = triangle[b * 3u + 2u] + nz;
	out_quad[6] = triangle[b * 3u] - nx;
	out_quad[7] = top;
	out_quad[8] = triangle[b * 3u + 2u] - nz;
	out_quad[9] = triangle[a * 3u] - nx;
	out_quad[10] = top;
	out_quad[11] = triangle[a * 3u + 2u] - nz;
	return TRUE;
}

/*
 * lf-held-map.c - the map held in the hands in first person
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Re-derived from Daggerfall Online's held map (MIT; its painted sprite
 * of gauntleted hands is not used): the sheet rises over 0.3 s and
 * lowers over 0.3 s, pan and zoom move the map under the hands clamped
 * to the paper, the hands and paper do not move with the map.  Our
 * paper is a tilted trapezoid drawn in rows, which makes the inverse
 * (a click on the paper to a sheet point) exact.
 */

#include "librefall.h"

#include <math.h>

/* the paper's height as a share of the view's height, and its aspect */
#define PAPER_HEIGHT (0.66)
#define PAPER_ASPECT (4.0 / 3.0)

/* the tilt foreshortens the paper's height a little */
#define PAPER_FORESHORTEN (0.92)

struct _LfHeldMap {
	GObject  parent_instance;

	gboolean held;
	gdouble  raise;
	gdouble  time;
	gdouble  zoom;
	gdouble  centre_u;
	gdouble  centre_v;
	gdouble  sway;     /* M14 (U14.8): 0 .. 1 of the breath */
};

G_DEFINE_FINAL_TYPE(LfHeldMap, lf_held_map, G_TYPE_OBJECT)

static void
lf_held_map_class_init(LfHeldMapClass *klass)
{
	(void)klass;
}

static void
lf_held_map_init(LfHeldMap *self)
{
	self->zoom = 1.0;
	self->centre_u = 0.5;
	self->centre_v = 0.5;
	self->sway = 1.0;
}

LfHeldMap *
lf_held_map_new(void)
{
	return (LfHeldMap *)g_object_new(LF_TYPE_HELD_MAP, NULL);
}

void
lf_held_map_set_held(
	LfHeldMap *self,
	gboolean   held
){
	g_return_if_fail(LF_IS_HELD_MAP(self));

	self->held = held != FALSE;
}

gboolean
lf_held_map_get_held(LfHeldMap *self)
{
	g_return_val_if_fail(LF_IS_HELD_MAP(self), FALSE);

	return self->held;
}

gboolean
lf_held_map_toggle(LfHeldMap *self)
{
	g_return_val_if_fail(LF_IS_HELD_MAP(self), FALSE);

	self->held = !self->held;
	return self->held;
}

void
lf_held_map_update(
	LfHeldMap *self,
	gdouble    delta
){
	gdouble step;

	g_return_if_fail(LF_IS_HELD_MAP(self));

	if (!isfinite(delta) || delta < 0.0)
		delta = 0.0;
	step = delta / LF_HELD_MAP_RAISE_SECONDS;
	if (self->held)
		self->raise = MIN(1.0, self->raise + step);
	else
		self->raise = MAX(0.0, self->raise - step);
	self->time = fmod(self->time + delta, 3600.0);
}

gdouble
lf_held_map_get_raise(LfHeldMap *self)
{
	g_return_val_if_fail(LF_IS_HELD_MAP(self), 0.0);

	return self->raise;
}

gboolean
lf_held_map_is_visible(LfHeldMap *self)
{
	g_return_val_if_fail(LF_IS_HELD_MAP(self), FALSE);

	return self->raise > 0.0;
}

/* the window's half size and the centre kept on the paper */
static void
clamp(LfHeldMap *self)
{
	gdouble half;

	self->zoom = CLAMP(self->zoom, 1.0, LF_HELD_MAP_ZOOM_MAX);
	half = 0.5 / self->zoom;
	self->centre_u = CLAMP(self->centre_u, half, 1.0 - half);
	self->centre_v = CLAMP(self->centre_v, half, 1.0 - half);
}

gdouble
lf_held_map_get_zoom(LfHeldMap *self)
{
	g_return_val_if_fail(LF_IS_HELD_MAP(self), 1.0);

	return self->zoom;
}

void
lf_held_map_zoom(
	LfHeldMap *self,
	gdouble    factor
){
	g_return_if_fail(LF_IS_HELD_MAP(self));

	if (!isfinite(factor) || factor <= 0.0)
		return;
	self->zoom *= factor;
	clamp(self);
}

void
lf_held_map_pan(
	LfHeldMap *self,
	gdouble    du,
	gdouble    dv
){
	g_return_if_fail(LF_IS_HELD_MAP(self));

	if (!isfinite(du) || !isfinite(dv))
		return;
	self->centre_u += du / self->zoom;
	self->centre_v += dv / self->zoom;
	clamp(self);
}

void
lf_held_map_centre_on(
	LfHeldMap *self,
	gdouble    u,
	gdouble    v
){
	g_return_if_fail(LF_IS_HELD_MAP(self));

	if (!isfinite(u) || !isfinite(v))
		return;
	self->centre_u = u;
	self->centre_v = v;
	clamp(self);
}

void
lf_held_map_get_window(
	LfHeldMap *self,
	gdouble   *out_u0,
	gdouble   *out_v0,
	gdouble   *out_u1,
	gdouble   *out_v1
){
	gdouble half;

	g_return_if_fail(LF_IS_HELD_MAP(self));

	half = 0.5 / self->zoom;
	if (out_u0 != NULL)
		*out_u0 = self->centre_u - half;
	if (out_v0 != NULL)
		*out_v0 = self->centre_v - half;
	if (out_u1 != NULL)
		*out_u1 = self->centre_u + half;
	if (out_v1 != NULL)
		*out_v1 = self->centre_v + half;
}

void
lf_held_map_reset(LfHeldMap *self)
{
	g_return_if_fail(LF_IS_HELD_MAP(self));

	self->zoom = 1.0;
	self->centre_u = 0.5;
	self->centre_v = 0.5;
}

void
lf_held_map_get_quad(
	LfHeldMap *self,
	gdouble    screen_width,
	gdouble    screen_height,
	gdouble   *out_corners
){
	gdouble height;
	gdouble near_w;
	gdouble far_w;
	gdouble near_y;
	gdouble far_y;
	gdouble cx;
	gdouble ease;
	gdouble drop;
	gdouble sway_x;
	gdouble sway_y;

	g_return_if_fail(LF_IS_HELD_MAP(self));
	g_return_if_fail(out_corners != NULL);

	height = PAPER_HEIGHT * MIN(screen_height, screen_width / PAPER_ASPECT);
	near_w = height * PAPER_ASPECT;
	far_w = near_w * LF_HELD_MAP_TILT;
	/* smoothstep up from below the view */
	ease = self->raise * self->raise * (3.0 - 2.0 * self->raise);
	drop = (1.0 - ease) * (height + screen_height * 0.08);
	/* the breath: a slow sway, only while raised */
	sway_x = cos(self->time * 0.7) * screen_width * 0.004 * ease * self->sway;
	sway_y = sin(self->time * 1.1) * screen_height * 0.006 * ease * self->sway;
	cx = screen_width * 0.5 + sway_x;
	near_y = screen_height * 0.97 + drop + sway_y;
	far_y = near_y - height * PAPER_FORESHORTEN;
	out_corners[0] = cx - far_w * 0.5;
	out_corners[1] = far_y;
	out_corners[2] = cx + far_w * 0.5;
	out_corners[3] = far_y;
	out_corners[4] = cx + near_w * 0.5;
	out_corners[5] = near_y;
	out_corners[6] = cx - near_w * 0.5;
	out_corners[7] = near_y;
}

gboolean
lf_held_map_screen_to_sheet(
	LfHeldMap *self,
	gdouble    screen_width,
	gdouble    screen_height,
	gdouble    x,
	gdouble    y,
	gdouble   *out_u,
	gdouble   *out_v
){
	gdouble q[8];
	gdouble pv;
	gdouble pu;
	gdouble left;
	gdouble right;
	gdouble u0;
	gdouble v0;
	gdouble u1;
	gdouble v1;

	g_return_val_if_fail(LF_IS_HELD_MAP(self), FALSE);

	lf_held_map_get_quad(self, screen_width, screen_height, q);
	if (!(q[7] > q[1]) || !isfinite(x) || !isfinite(y))
		return FALSE;
	/* the row: straight, from the far edge (0) to the near edge (1) */
	pv = (y - q[1]) / (q[7] - q[1]);
	if (pv < 0.0 || pv > 1.0)
		return FALSE;
	left = q[0] + (q[6] - q[0]) * pv;
	right = q[2] + (q[4] - q[2]) * pv;
	if (!(right > left))
		return FALSE;
	pu = (x - left) / (right - left);
	if (pu < 0.0 || pu > 1.0)
		return FALSE;
	/* the paper shows the zoom window of the sheet */
	lf_held_map_get_window(self, &u0, &v0, &u1, &v1);
	if (out_u != NULL)
		*out_u = u0 + pu * (u1 - u0);
	if (out_v != NULL)
		*out_v = v0 + pv * (v1 - v0);
	return TRUE;
}

gboolean
lf_held_map_sheet_to_screen(
	LfHeldMap *self,
	gdouble    screen_width,
	gdouble    screen_height,
	gdouble    u,
	gdouble    v,
	gdouble   *out_x,
	gdouble   *out_y
){
	gdouble q[8];
	gdouble pu;
	gdouble pv;
	gdouble left;
	gdouble right;
	gdouble u0;
	gdouble v0;
	gdouble u1;
	gdouble v1;

	g_return_val_if_fail(LF_IS_HELD_MAP(self), FALSE);

	lf_held_map_get_window(self, &u0, &v0, &u1, &v1);
	pu = (u - u0) / (u1 - u0);
	pv = (v - v0) / (v1 - v0);
	lf_held_map_get_quad(self, screen_width, screen_height, q);
	left = q[0] + (q[6] - q[0]) * pv;
	right = q[2] + (q[4] - q[2]) * pv;
	if (out_x != NULL)
		*out_x = left + (right - left) * pu;
	if (out_y != NULL)
		*out_y = q[1] + (q[7] - q[1]) * pv;
	return pu >= 0.0 && pu <= 1.0 && pv >= 0.0 && pv <= 1.0;
}

void
lf_held_map_set_sway(
	LfHeldMap *self,
	gdouble    scale
){
	g_return_if_fail(LF_IS_HELD_MAP(self));

	self->sway = isfinite(scale) ? CLAMP(scale, 0.0, 1.0) : 1.0;
}

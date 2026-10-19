/*
 * lf-vr-panel.c - the world-space UI quad and its controller pointer
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.7; see lf-vr-panel.h.  The quad stands upright: its
 * normal is the flattened direction back to the head, its right axis
 * the viewer's right (forward x up), its up axis +Y.
 */

#include "librefall.h"
#include "vr/lf-vr-private.h"

#include <math.h>
#include <string.h>

struct _LfVrPanel {
	GObject  parent_instance;

	gint     canvas_width;
	gint     canvas_height;
	gboolean placed;
	gfloat   yaw;
	gfloat   centre[3];
	gfloat   right[3];      /* unit */
	gfloat   normal[3];     /* unit, towards the viewer */
	gfloat   half_width;
	gfloat   half_height;
	gfloat   drop;          /* metres below the eyes */

	/* the pointer */
	gboolean on_panel;
	gfloat   pointer[2];
	gboolean button_down;
};

G_DEFINE_FINAL_TYPE(LfVrPanel, lf_vr_panel, G_TYPE_OBJECT)

static void
lf_vr_panel_class_init(LfVrPanelClass *klass)
{
	(void)klass;
}

static void
lf_vr_panel_init(LfVrPanel *self)
{
	self->canvas_width = 1;
	self->canvas_height = 1;
	self->drop = LF_VR_PANEL_DROP;
}

void
lf_vr_panel_set_drop(
	LfVrPanel *self,
	gfloat     drop
){
	g_return_if_fail(LF_IS_VR_PANEL(self));

	if (isfinite(drop))
		self->drop = drop;
}

LfVrPanel *
lf_vr_panel_new(
	gint canvas_width,
	gint canvas_height
){
	LfVrPanel *self;

	self = (LfVrPanel *)g_object_new(LF_TYPE_VR_PANEL, NULL);
	lf_vr_panel_set_canvas_size(self, canvas_width, canvas_height);
	return self;
}

void
lf_vr_panel_set_canvas_size(
	LfVrPanel *self,
	gint       width,
	gint       height
){
	g_return_if_fail(LF_IS_VR_PANEL(self));

	self->canvas_width = MAX(width, 1);
	self->canvas_height = MAX(height, 1);
	/* a placed quad keeps its width; the height follows the aspect */
	self->half_height = self->half_width * (gfloat)self->canvas_height / (gfloat)self->canvas_width;
}

void
lf_vr_panel_place(
	LfVrPanel    *self,
	const gfloat *head,
	gfloat        yaw,
	gfloat        distance,
	gfloat        width
){
	gfloat rad;
	gfloat forward[3];

	g_return_if_fail(LF_IS_VR_PANEL(self));
	g_return_if_fail(head != NULL);

	if (!isfinite(yaw) || !isfinite(distance) || !isfinite(width))
		return;
	rad = yaw * (gfloat)G_PI / 180.0f;
	forward[0] = sinf(rad);
	forward[1] = 0.0f;
	forward[2] = cosf(rad);

	self->yaw = yaw;
	self->centre[0] = head[0] + forward[0] * distance;
	self->centre[1] = head[1] - self->drop;
	self->centre[2] = head[2] + forward[2] * distance;
	/* forward x up = (-cos, 0, sin): the viewer's right */
	self->right[0] = -forward[2];
	self->right[1] = 0.0f;
	self->right[2] = forward[0];
	self->normal[0] = -forward[0];
	self->normal[1] = 0.0f;
	self->normal[2] = -forward[2];
	self->half_width = MAX(width, 0.05f) * 0.5f;
	self->half_height = self->half_width * (gfloat)self->canvas_height / (gfloat)self->canvas_width;
	self->placed = TRUE;
}

gboolean
lf_vr_panel_is_placed(LfVrPanel *self)
{
	g_return_val_if_fail(LF_IS_VR_PANEL(self), FALSE);

	return self->placed;
}

gfloat
lf_vr_panel_get_yaw(LfVrPanel *self)
{
	g_return_val_if_fail(LF_IS_VR_PANEL(self), 0.0f);

	return self->yaw;
}

void
lf_vr_panel_get_frame(
	LfVrPanel *self,
	gfloat    *centre,
	gfloat    *right,
	gfloat    *up
){
	gint i;

	g_return_if_fail(LF_IS_VR_PANEL(self));
	g_return_if_fail(centre != NULL && right != NULL && up != NULL);

	for (i = 0; i < 3; i++) {
		centre[i] = self->centre[i];
		right[i] = self->right[i] * self->half_width;
	}
	up[0] = 0.0f;
	up[1] = self->half_height;
	up[2] = 0.0f;
}

gboolean
lf_vr_panel_hit(
	LfVrPanel    *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat       *canvas_x,
	gfloat       *canvas_y,
	gfloat       *distance
){
	gfloat facing;
	gfloat to_centre[3];
	gfloat t;
	gfloat point[3];
	gfloat local_x;
	gfloat local_y;
	gint i;

	g_return_val_if_fail(LF_IS_VR_PANEL(self), FALSE);
	g_return_val_if_fail(origin != NULL && direction != NULL, FALSE);

	if (!self->placed)
		return FALSE;

	/* only the front: the ray must run against the normal */
	facing = lf_vr_vec3_dot(direction, self->normal);
	if (!(facing < -1e-6f))
		return FALSE;
	for (i = 0; i < 3; i++)
		to_centre[i] = self->centre[i] - origin[i];
	t = lf_vr_vec3_dot(to_centre, self->normal) / facing;
	if (t < 0.0f)
		return FALSE;

	/* the point on the plane, in the quad's axes */
	for (i = 0; i < 3; i++)
		point[i] = origin[i] + direction[i] * t - self->centre[i];
	local_x = lf_vr_vec3_dot(point, self->right);
	local_y = point[1];
	if (fabsf(local_x) > self->half_width || fabsf(local_y) > self->half_height)
		return FALSE;

	if (canvas_x != NULL)
		*canvas_x = (local_x / self->half_width * 0.5f + 0.5f) * (gfloat)self->canvas_width;
	if (canvas_y != NULL)
		*canvas_y = (0.5f - local_y / self->half_height * 0.5f) * (gfloat)self->canvas_height;
	if (distance != NULL)
		*distance = t;
	return TRUE;
}

gboolean
lf_vr_panel_pointer(
	LfVrPanel    *self,
	LfUiManager  *ui,
	const gfloat *origin,
	const gfloat *direction,
	gboolean      pressed
){
	gfloat x;
	gfloat y;
	gboolean consumed;

	g_return_val_if_fail(LF_IS_VR_PANEL(self), FALSE);
	g_return_val_if_fail(ui == NULL || LF_IS_UI_MANAGER(ui), FALSE);

	consumed = FALSE;
	self->on_panel = origin != NULL && direction != NULL &&
	                 lf_vr_panel_hit(self, origin, direction, &x, &y, NULL);
	if (self->on_panel) {
		self->pointer[0] = x;
		self->pointer[1] = y;
		if (ui != NULL)
			lf_ui_manager_pointer_move(ui, x, y);
	}

	/* a press counts only on the quad; its release always comes */
	if (pressed && !self->button_down && self->on_panel) {
		self->button_down = TRUE;
		if (ui != NULL)
			consumed |= lf_ui_manager_pointer_button(ui, 0, TRUE, self->pointer[0], self->pointer[1]);
	} else if (!pressed && self->button_down) {
		self->button_down = FALSE;
		if (ui != NULL)
			consumed |= lf_ui_manager_pointer_button(ui, 0, FALSE, self->pointer[0], self->pointer[1]);
	}
	return consumed;
}

gboolean
lf_vr_panel_get_pointer(
	LfVrPanel *self,
	gfloat    *canvas_x,
	gfloat    *canvas_y
){
	g_return_val_if_fail(LF_IS_VR_PANEL(self), FALSE);

	if (canvas_x != NULL)
		*canvas_x = self->pointer[0];
	if (canvas_y != NULL)
		*canvas_y = self->pointer[1];
	return self->on_panel;
}

/*
 * lf-interaction-wheel.c - Daggerfall's activation modes as a wheel
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  An LrgRadialMenu of four items whose ids are the
 * modes' nicks; the wheel only maps positions to modes and back.
 */

#include "librefall.h"

#include <libregnum.h>

/* the wheel's dead zone, canvas units */
#define DEAD_ZONE (10.0f)

static const struct {
	LfActivationMode  mode;
	const gchar      *label;
} wheel_items[LF_INTERACTION_WHEEL_ITEMS] = {
	{ LF_ACTIVATION_MODE_STEAL, "Steal" },
	{ LF_ACTIVATION_MODE_GRAB, "Grab" },
	{ LF_ACTIVATION_MODE_INFO, "Info" },
	{ LF_ACTIVATION_MODE_TALK, "Talk" }
};

struct _LfInteractionWheel {
	GObject        parent_instance;

	LrgRadialMenu *menu;   /* owned */
};

G_DEFINE_FINAL_TYPE(LfInteractionWheel, lf_interaction_wheel, G_TYPE_OBJECT)

static void
lf_interaction_wheel_dispose(GObject *object)
{
	g_clear_object(&LF_INTERACTION_WHEEL(object)->menu);
	G_OBJECT_CLASS(lf_interaction_wheel_parent_class)->dispose(object);
}

static void
lf_interaction_wheel_class_init(LfInteractionWheelClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_interaction_wheel_dispose;
}

static void
lf_interaction_wheel_init(LfInteractionWheel *self)
{
	guint i;

	self->menu = lrg_radial_menu_new();
	lrg_radial_menu_set_dead_zone(self->menu, DEAD_ZONE);
	for (i = 0; i < LF_INTERACTION_WHEEL_ITEMS; i++)
		lrg_radial_menu_add_item(self->menu,
		                         lf_enum_to_nick(LF_TYPE_ACTIVATION_MODE, (gint)wheel_items[i].mode),
		                         wheel_items[i].label);
}

LfInteractionWheel *
lf_interaction_wheel_new(void)
{
	return (LfInteractionWheel *)g_object_new(LF_TYPE_INTERACTION_WHEEL, NULL);
}

LfActivationMode
lf_interaction_wheel_get_mode_at(guint index)
{
	return index < LF_INTERACTION_WHEEL_ITEMS ? wheel_items[index].mode : LF_ACTIVATION_MODE_GRAB;
}

gint
lf_interaction_wheel_get_index_of(LfActivationMode mode)
{
	guint i;

	for (i = 0; i < LF_INTERACTION_WHEEL_ITEMS; i++) {
		if (wheel_items[i].mode == mode)
			return (gint)i;
	}
	return -1;
}

const gchar *
lf_interaction_wheel_get_label(guint index)
{
	return index < LF_INTERACTION_WHEEL_ITEMS ? wheel_items[index].label : NULL;
}

void
lf_interaction_wheel_open(
	LfInteractionWheel *self,
	LfActivationMode    current
){
	g_return_if_fail(LF_IS_INTERACTION_WHEEL(self));
	lrg_radial_menu_open(self->menu, lf_interaction_wheel_get_index_of(current));
}

gboolean
lf_interaction_wheel_is_open(LfInteractionWheel *self)
{
	g_return_val_if_fail(LF_IS_INTERACTION_WHEEL(self), FALSE);
	return lrg_radial_menu_is_open(self->menu);
}

gint
lf_interaction_wheel_point(
	LfInteractionWheel *self,
	gfloat              dx,
	gfloat              dy
){
	g_return_val_if_fail(LF_IS_INTERACTION_WHEEL(self), -1);
	return lrg_radial_menu_point(self->menu, dx, dy);
}

gint
lf_interaction_wheel_step(
	LfInteractionWheel *self,
	gint                steps
){
	g_return_val_if_fail(LF_IS_INTERACTION_WHEEL(self), -1);
	return lrg_radial_menu_step(self->menu, steps);
}

gint
lf_interaction_wheel_get_selected(LfInteractionWheel *self)
{
	g_return_val_if_fail(LF_IS_INTERACTION_WHEEL(self), -1);
	return lrg_radial_menu_get_selected(self->menu);
}

gboolean
lf_interaction_wheel_close(
	LfInteractionWheel *self,
	gboolean            apply,
	LfActivationMode   *out_mode
){
	gint chosen;

	g_return_val_if_fail(LF_IS_INTERACTION_WHEEL(self), FALSE);

	chosen = lrg_radial_menu_close(self->menu, apply);
	if (chosen < 0)
		return FALSE;
	if (out_mode != NULL)
		*out_mode = lf_interaction_wheel_get_mode_at((guint)chosen);
	return TRUE;
}

gboolean
lf_interaction_wheel_get_item_position(
	LfInteractionWheel *self,
	guint               index,
	gfloat              radius,
	gfloat             *out_x,
	gfloat             *out_y
){
	g_return_val_if_fail(LF_IS_INTERACTION_WHEEL(self), FALSE);
	return lrg_radial_menu_get_item_position(self->menu, index, radius, out_x, out_y);
}

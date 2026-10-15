/*
 * lf-lighting.c - ambient, sun, torch and point lights of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): the object and its getters are real (full white
 * ambient, no sun, no torch, no lights: exactly M3's unlit look); the
 * rules and the drawing are stubs ("M4 contract stub: U4.6 implements
 * it").
 */

#include "librefall.h"

#include <string.h>

struct _LfLighting {
	GObject   parent_instance;

	LfConfig *config;
	GArray   *lights;      /* LfSceneLight of the active space */
	gfloat    ambient[3];
	gboolean  sun_on;
	gfloat    sun_direction[3];
	gfloat    sun_color[3];
	gboolean  torch_on;
	gfloat    torch_position[3];
	gfloat    torch_color[3];
	gfloat    torch_radius;
};

G_DEFINE_FINAL_TYPE(LfLighting, lf_lighting, G_TYPE_OBJECT)

static void
lf_lighting_dispose(GObject *object)
{
	LfLighting *self;

	self = LF_LIGHTING(object);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_lighting_parent_class)->dispose(object);
}

static void
lf_lighting_finalize(GObject *object)
{
	LfLighting *self;

	self = LF_LIGHTING(object);
	g_array_unref(self->lights);

	G_OBJECT_CLASS(lf_lighting_parent_class)->finalize(object);
}

static void
lf_lighting_class_init(LfLightingClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_lighting_dispose;
	object_class->finalize = lf_lighting_finalize;
}

static void
lf_lighting_init(LfLighting *self)
{
	guint i;

	self->lights = g_array_new(FALSE, FALSE, sizeof(LfSceneLight));
	for (i = 0; i < 3; i++) {
		self->ambient[i] = 1.0f;
		self->sun_direction[i] = 0.0f;
		self->sun_color[i] = 0.0f;
		self->torch_position[i] = 0.0f;
		self->torch_color[i] = 0.0f;
	}
	self->sun_direction[1] = -1.0f;
	self->sun_on = FALSE;
	self->torch_on = FALSE;
	self->torch_radius = 0.0f;
}

LfLighting *
lf_lighting_new(LfConfig *config)
{
	LfLighting *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	self = (LfLighting *)g_object_new(LF_TYPE_LIGHTING, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	return self;
}

/* M4 contract stub: U4.6 implements it */
void
lf_lighting_update(
	LfLighting *self,
	LfSession  *session,
	gdouble     dt
){
	g_return_if_fail(LF_IS_LIGHTING(self));
	g_return_if_fail(LF_IS_SESSION(session));

	(void)dt;
}

void
lf_lighting_get_ambient(
	LfLighting *self,
	gfloat     *rgb
){
	g_return_if_fail(LF_IS_LIGHTING(self));
	g_return_if_fail(rgb != NULL);

	memcpy(rgb, self->ambient, sizeof(self->ambient));
}

gboolean
lf_lighting_get_sun(
	LfLighting *self,
	gfloat     *direction,
	gfloat     *rgb
){
	g_return_val_if_fail(LF_IS_LIGHTING(self), FALSE);

	if (direction != NULL)
		memcpy(direction, self->sun_direction, sizeof(self->sun_direction));
	if (rgb != NULL)
		memcpy(rgb, self->sun_color, sizeof(self->sun_color));
	return self->sun_on;
}

gboolean
lf_lighting_get_torch(
	LfLighting *self,
	gfloat     *position,
	gfloat     *rgb,
	gfloat     *radius
){
	g_return_val_if_fail(LF_IS_LIGHTING(self), FALSE);

	if (position != NULL)
		memcpy(position, self->torch_position, sizeof(self->torch_position));
	if (rgb != NULL)
		memcpy(rgb, self->torch_color, sizeof(self->torch_color));
	if (radius != NULL)
		*radius = self->torch_radius;
	return self->torch_on;
}

guint
lf_lighting_get_light_count(LfLighting *self)
{
	g_return_val_if_fail(LF_IS_LIGHTING(self), 0);

	return self->lights->len;
}

const LfSceneLight *
lf_lighting_get_light(
	LfLighting *self,
	guint       index
){
	g_return_val_if_fail(LF_IS_LIGHTING(self), NULL);

	if (index >= self->lights->len)
		return NULL;
	return &g_array_index(self->lights, LfSceneLight, index);
}

/* M4 contract stub: U4.6 implements it */
void
lf_lighting_begin_draw(
	LfLighting   *self,
	const gfloat *eye
){
	g_return_if_fail(LF_IS_LIGHTING(self));
	g_return_if_fail(eye != NULL);
}

/* M4 contract stub: U4.6 implements it */
void
lf_lighting_end_draw(LfLighting *self)
{
	g_return_if_fail(LF_IS_LIGHTING(self));
}

/* M4 contract stub: U4.6 implements it */
void
lf_lighting_release_gpu(LfLighting *self)
{
	g_return_if_fail(LF_IS_LIGHTING(self));
}

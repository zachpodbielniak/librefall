/*
 * lf-city-navigation.c - the walkable grid of a town for mobile townsfolk
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the type is real, building the grid and
 * its queries are stubs ("M6 contract stub: U6.3 implements it").
 * U6.3 ports Daggerfall Unity's CityNavigation here (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

struct _LfCityNavigation {
	GObject parent_instance;
};

G_DEFINE_FINAL_TYPE(LfCityNavigation, lf_city_navigation, G_TYPE_OBJECT)

static void
lf_city_navigation_class_init(LfCityNavigationClass *klass)
{
	(void)klass;
}

static void
lf_city_navigation_init(LfCityNavigation *self)
{
	(void)self;
}

/* M6 contract stub: U6.3 implements it */
void
lf_city_navigation_get_size(
	LfCityNavigation *self,
	guint            *width,
	guint            *height
){
	g_return_if_fail(LF_IS_CITY_NAVIGATION(self));

	if (width != NULL)
		*width = 0;
	if (height != NULL)
		*height = 0;
}

/* M6 contract stub: U6.3 implements it */
void
lf_city_navigation_cell_to_world(
	LfCityNavigation *self,
	gint              x,
	gint              y,
	gfloat           *out
){
	g_return_if_fail(LF_IS_CITY_NAVIGATION(self));
	g_return_if_fail(out != NULL);

	(void)x;
	(void)y;
	out[0] = 0.0f;
	out[1] = 0.0f;
	out[2] = 0.0f;
}

/* M6 contract stub: U6.3 implements it */
LfCityNavigation *
lf_city_navigation_new(
	LfLocation    *location,
	LfBlocksFile  *blocks,
	const gfloat  *origin,
	GError       **error
){
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	(void)location;
	(void)blocks;
	(void)origin;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_city_navigation_new: not implemented yet (U6.3)");
	return NULL;
}

/* M6 contract stub: U6.3 implements it */
guint
lf_city_navigation_get_weight(
	LfCityNavigation *self,
	gint              x,
	gint              y
){
	g_return_val_if_fail(LF_IS_CITY_NAVIGATION(self), 0);

	(void)x;
	(void)y;
	return 0;
}

/* M6 contract stub: U6.3 implements it */
gboolean
lf_city_navigation_world_to_cell(
	LfCityNavigation *self,
	const gfloat     *position,
	gint             *x,
	gint             *y
){
	g_return_val_if_fail(LF_IS_CITY_NAVIGATION(self), FALSE);

	(void)position;
	(void)x;
	(void)y;
	return FALSE;
}

/* M6 contract stub: U6.3 implements it */
gboolean
lf_city_navigation_find_spawn_cell(
	LfCityNavigation *self,
	LfRandom         *random,
	const gfloat     *near,
	gfloat            min_distance,
	gfloat            max_distance,
	gint             *x,
	gint             *y
){
	g_return_val_if_fail(LF_IS_CITY_NAVIGATION(self), FALSE);

	(void)random;
	(void)near;
	(void)min_distance;
	(void)max_distance;
	(void)x;
	(void)y;
	return FALSE;
}

/* M6 contract stub: U6.3 implements it */
void
lf_city_navigation_translate(
	LfCityNavigation *self,
	const gfloat     *offset
){
	g_return_if_fail(LF_IS_CITY_NAVIGATION(self));

	(void)offset;
}

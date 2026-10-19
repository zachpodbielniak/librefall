/*
 * lf-navigator.c - the navigation interface of dungeons and interiors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The dispatchers of the interface and the choice between the grid and
 * the mesh.  Each navigator attaches itself to the collision world
 * under its own key (lf_nav_grid_attach(), lf_nav_mesh_attach()), so a
 * switch of `ai.navigation` while in a space bakes the other one beside
 * the first instead of throwing it away.
 */

#include "librefall.h"
#include "entity/lf-navigator.h"

G_DEFINE_INTERFACE(LfNavigator, lf_navigator, G_TYPE_OBJECT)

static void
lf_navigator_default_init(LfNavigatorInterface *iface)
{
	(void)iface;
}

LfNavigatorKind
lf_navigator_get_kind(LfNavigator *self)
{
	g_return_val_if_fail(LF_IS_NAVIGATOR(self), LF_NAVIGATOR_KIND_GRID);

	return LF_NAVIGATOR_GET_IFACE(self)->get_kind(self);
}

guint
lf_navigator_get_node_count(LfNavigator *self)
{
	g_return_val_if_fail(LF_IS_NAVIGATOR(self), 0);

	return LF_NAVIGATOR_GET_IFACE(self)->get_node_count(self);
}

gdouble
lf_navigator_get_bake_seconds(LfNavigator *self)
{
	g_return_val_if_fail(LF_IS_NAVIGATOR(self), 0.0);

	return LF_NAVIGATOR_GET_IFACE(self)->get_bake_seconds(self);
}

gboolean
lf_navigator_project(
	LfNavigator  *self,
	const gfloat *position,
	gfloat       *out
){
	g_return_val_if_fail(LF_IS_NAVIGATOR(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	return LF_NAVIGATOR_GET_IFACE(self)->project(self, position, out);
}

gboolean
lf_navigator_project_near(
	LfNavigator  *self,
	const gfloat *position,
	const gfloat *from,
	gfloat        radius,
	gfloat       *out
){
	g_return_val_if_fail(LF_IS_NAVIGATOR(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	return LF_NAVIGATOR_GET_IFACE(self)->project_near(self, position, from, radius, out);
}

guint
lf_navigator_get_region(
	LfNavigator  *self,
	const gfloat *position
){
	g_return_val_if_fail(LF_IS_NAVIGATOR(self), 0);
	g_return_val_if_fail(position != NULL, 0);

	return LF_NAVIGATOR_GET_IFACE(self)->get_region(self, position);
}

/* both ends on floors of one region */
gboolean
lf_navigator_is_connected(
	LfNavigator  *self,
	const gfloat *a,
	const gfloat *b
){
	guint ra;

	g_return_val_if_fail(LF_IS_NAVIGATOR(self), FALSE);
	g_return_val_if_fail(a != NULL && b != NULL, FALSE);

	ra = lf_navigator_get_region(self, a);
	return ra != 0 && ra == lf_navigator_get_region(self, b);
}

gfloat *
lf_navigator_find_path(
	LfNavigator      *self,
	const gfloat     *start,
	const gfloat     *goal,
	guint             max_search,
	LfNavObjectFunc   object_func,
	gpointer          user_data,
	guint            *out_expanded,
	guint            *n_floats,
	GError          **error
){
	g_return_val_if_fail(LF_IS_NAVIGATOR(self), NULL);
	g_return_val_if_fail(start != NULL && goal != NULL, NULL);
	g_return_val_if_fail(n_floats != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	return LF_NAVIGATOR_GET_IFACE(self)->find_path(self, start, goal, max_search, object_func,
	                                               user_data, out_expanded, n_floats, error);
}

gboolean
lf_navigator_block(
	LfNavigator  *self,
	const gfloat *from,
	const gfloat *toward
){
	g_return_val_if_fail(LF_IS_NAVIGATOR(self), FALSE);
	g_return_val_if_fail(from != NULL && toward != NULL, FALSE);

	return LF_NAVIGATOR_GET_IFACE(self)->block(self, from, toward);
}

/*
 * lf_navigator_get_configured_kind:
 * Read through the property's presence so configurations built without
 * the M12 options (tests' minimal ones) keep the grid.
 */
LfNavigatorKind
lf_navigator_get_configured_kind(LfWorld *world)
{
	LfConfig *config;
	LfNavigatorKind kind;

	if (world == NULL)
		return LF_NAVIGATOR_KIND_GRID;
	g_return_val_if_fail(LF_IS_WORLD(world), LF_NAVIGATOR_KIND_GRID);

	config = lf_world_get_config(world);
	if (config == NULL || g_object_class_find_property(G_OBJECT_GET_CLASS(config), "ai-navigation") == NULL)
		return LF_NAVIGATOR_KIND_GRID;
	g_object_get(config, "ai-navigation", &kind, NULL);
	return kind;
}

LfNavigator *
lf_navigator_ensure_for_world(
	LfWorld  *world,
	GError  **error
){
	g_return_val_if_fail(LF_IS_WORLD(world), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_navigator_get_configured_kind(world) == LF_NAVIGATOR_KIND_NAVMESH) {
		LfNavMesh *mesh;
		LfConfig *config;
		gboolean climb;

		mesh = lf_nav_mesh_ensure_for_world(world, error);
		/* the gaps unit (G2): ai.climb-ladders switches the ladder links */
		config = lf_world_get_config(world);
		climb = FALSE;
		if (mesh != NULL && config != NULL &&
		    g_object_class_find_property(G_OBJECT_GET_CLASS(config), "ai-climb-ladders") != NULL)
			g_object_get(config, "ai-climb-ladders", &climb, NULL);
		if (mesh != NULL && lf_nav_mesh_get_ladders_enabled(mesh) != climb)
			lf_nav_mesh_set_ladders_enabled(mesh, climb);
		return (LfNavigator *)mesh;
	}
	return (LfNavigator *)lf_nav_grid_ensure_for_world(world, error);
}

LfNavigator *
lf_navigator_lookup(
	LfCollisionWorld *collision,
	LfScene          *scene
){
	LfNavMesh *mesh;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(collision), NULL);

	mesh = lf_nav_mesh_lookup(collision, scene);
	if (mesh != NULL)
		return LF_NAVIGATOR(mesh);
	return (LfNavigator *)lf_nav_grid_lookup(collision, scene);
}

void
lf_navigator_forget_for_world(LfWorld *world)
{
	g_return_if_fail(LF_IS_WORLD(world));

	lf_nav_grid_forget_for_world(world);
	lf_nav_mesh_forget_for_world(world);
}

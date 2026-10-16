/*
 * lf-script-api-nav.c - lf.nav.*: the walk grid of dungeons and interiors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (enemy AI lane, written by the
 * M7 contract from docs/design/lane-requests/enemy-ai.org).  The grid is
 * the current space's #LfNavGrid (lf_nav_grid_ensure_for_world(): baked
 * on first use in a dungeon or interior; exteriors have none):
 *
 *   path(x, y, z, x2, y2, z2) -> string|nil
 *                             the waypoints from one feet position to
 *                             another as "x,y,z,x,y,z,..." (engine
 *                             space), nil when there is no grid or no
 *                             path (door links are not used)
 *   samples() -> int          walkable samples of the grid, 0 without one
 *   project(x, y, z) -> string|nil
 *                             "x,y,z" of the floor sample under a feet
 *                             position (within a metre sideways, 0.42
 *                             above, 3 below), nil without one (M7
 *                             acceptance)
 *   region(x, y, z) -> int    the connected walkable region of that
 *                             sample, 0 without one (M7 acceptance)
 *   rebake() -> int           drops the space's grid and bakes it again
 *                             with the action models where they stand
 *                             now; its sample count (M7 acceptance)
 *
 * path() takes an optional seventh argument, the samples the search may
 * expand (default 40000): long walks across a big dungeon need more, and
 * an optional eighth, true to cross doors (action doors the walker opens
 * on the way; other scene objects stay walls).
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <math.h>

/* the current space's grid, NULL (no error) outside or after a failed bake */
static LfNavGrid *
current_grid(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfWorld *world;
	g_autoptr(GError) bake_error = NULL;
	LfNavGrid *grid;

	world = lf_script_api_require_world(LF_SCRIPT_API(user_data), name, error);
	if (world == NULL)
		return NULL;
	grid = lf_nav_grid_ensure_for_world(world, &bake_error);
	if (grid == NULL && bake_error != NULL)
		g_debug("%s: %s", name, bake_error->message);
	return grid;
}

/* M7 acceptance: a path may cross the scene's action doors */
static gboolean
door_links(
	guint64  load_id,
	gpointer user_data
){
	LfSceneObject *object;

	object = lf_scene_find_object((LfScene *)user_data, load_id);
	return object != NULL && lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_DOOR;
}

/* lf.nav.path(x, y, z, x2, y2, z2) */
static gboolean
host_nav_path(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) path_error = NULL;
	g_autofree gfloat *points = NULL;
	LfNavGrid *grid;
	GString *out;
	gfloat start[3];
	gfloat goal[3];
	gdouble max_search;
	gboolean doors;
	LfScene *scene;
	guint n_floats;
	guint i;

	(void)scripting;
	max_search = 0.0;
	if (!lf_script_check_arity("lf.nav.path", n_args, 6, 8, error) ||
	    !lf_script_require_position("lf.nav.path", args, 0, start, error) ||
	    !lf_script_require_position("lf.nav.path", args, 3, goal, error) ||
	    (n_args == 7 && !lf_script_require_number("lf.nav.path", args, 6, &max_search, error)))
		return FALSE;
	if (!isfinite(max_search) || max_search < 0.0 || max_search > 10000000.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.nav.path: the search limit must be 0 .. 10000000");
		return FALSE;
	}
	if (lf_script_api_require_world(LF_SCRIPT_API(user_data), "lf.nav.path", error) == NULL)
		return FALSE;
	grid = current_grid(user_data, "lf.nav.path", error);
	if (grid == NULL)
		return TRUE;
	doors = n_args == 8 && lf_script_value_is_truthy(&args[7]);
	scene = doors ? lf_world_get_scene(lf_script_api_require_world(LF_SCRIPT_API(user_data),
	                                                                "lf.nav.path", error)) : NULL;
	points = lf_nav_grid_find_path(grid, start, goal, (guint)max_search,
	                               scene != NULL ? door_links : NULL, scene, NULL, &n_floats,
	                               &path_error);
	if (points == NULL)
		return TRUE;
	out = g_string_new(NULL);
	for (i = 0; i < n_floats; i++) {
		gchar number[G_ASCII_DTOSTR_BUF_SIZE];

		if (i > 0)
			g_string_append_c(out, ',');
		g_string_append(out, g_ascii_formatd(number, sizeof(number), "%.3f", (gdouble)points[i]));
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

/* lf.nav.samples() */
static gboolean
host_nav_samples(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfNavGrid *grid;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.nav.samples", n_args, 0, 0, error))
		return FALSE;
	if (lf_script_api_require_world(LF_SCRIPT_API(user_data), "lf.nav.samples", error) == NULL)
		return FALSE;
	grid = current_grid(user_data, "lf.nav.samples", error);
	lf_script_return_int(return_value, grid != NULL ? (gint64)lf_nav_grid_get_sample_count(grid) : 0);
	return TRUE;
}

/* lf.nav.project(x, y, z) -> "x,y,z" or nil */
static gboolean
host_nav_project(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfNavGrid *grid;
	gfloat position[3];
	gfloat out[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.nav.project", n_args, 3, 3, error) ||
	    !lf_script_require_position("lf.nav.project", args, 0, position, error))
		return FALSE;
	if (lf_script_api_require_world(LF_SCRIPT_API(user_data), "lf.nav.project", error) == NULL)
		return FALSE;
	grid = current_grid(user_data, "lf.nav.project", error);
	if (grid == NULL || !lf_nav_grid_project(grid, position, out))
		return TRUE;
	text = g_strdup_printf("%.3f,%.3f,%.3f", (gdouble)out[0], (gdouble)out[1], (gdouble)out[2]);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.nav.region(x, y, z) -> int */
static gboolean
host_nav_region(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfNavGrid *grid;
	gfloat position[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.nav.region", n_args, 3, 3, error) ||
	    !lf_script_require_position("lf.nav.region", args, 0, position, error))
		return FALSE;
	if (lf_script_api_require_world(LF_SCRIPT_API(user_data), "lf.nav.region", error) == NULL)
		return FALSE;
	grid = current_grid(user_data, "lf.nav.region", error);
	lf_script_return_int(return_value,
	                     grid != NULL ? (gint64)lf_nav_grid_get_region(grid, position) : 0);
	return TRUE;
}

/* lf.nav.rebake() -> int */
static gboolean
host_nav_rebake(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfNavGrid *grid;
	LfWorld *world;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.nav.rebake", n_args, 0, 0, error))
		return FALSE;
	world = lf_script_api_require_world(LF_SCRIPT_API(user_data), "lf.nav.rebake", error);
	if (world == NULL)
		return FALSE;
	lf_nav_grid_forget_for_world(world);
	grid = current_grid(user_data, "lf.nav.rebake", error);
	lf_script_return_int(return_value, grid != NULL ? (gint64)lf_nav_grid_get_sample_count(grid) : 0);
	return TRUE;
}

const LfHostFunction lf_script_api_nav_functions[] = {
	{ "lf_nav_path", host_nav_path },
	{ "lf_nav_samples", host_nav_samples },
	{ "lf_nav_project", host_nav_project },
	{ "lf_nav_region", host_nav_region },
	{ "lf_nav_rebake", host_nav_rebake },
	{ NULL, NULL }
};

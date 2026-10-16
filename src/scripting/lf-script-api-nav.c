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
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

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
	guint n_floats;
	guint i;

	(void)scripting;
	if (!lf_script_check_arity("lf.nav.path", n_args, 6, 6, error) ||
	    !lf_script_require_position("lf.nav.path", args, 0, start, error) ||
	    !lf_script_require_position("lf.nav.path", args, 3, goal, error))
		return FALSE;
	if (lf_script_api_require_world(LF_SCRIPT_API(user_data), "lf.nav.path", error) == NULL)
		return FALSE;
	grid = current_grid(user_data, "lf.nav.path", error);
	if (grid == NULL)
		return TRUE;
	points = lf_nav_grid_find_path(grid, start, goal, 0, NULL, NULL, NULL, &n_floats, &path_error);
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

const LfHostFunction lf_script_api_nav_functions[] = {
	{ "lf_nav_path", host_nav_path },
	{ "lf_nav_samples", host_nav_samples },
	{ NULL, NULL }
};

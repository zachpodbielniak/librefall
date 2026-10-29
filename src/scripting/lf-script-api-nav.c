/*
 * lf-script-api-nav.c - lf.nav.*: the navigator of dungeons and interiors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (enemy AI lane, written by the
 * M7 contract from docs/design/lane-requests/enemy-ai.org).  The grid is
 * the current space's #LfNavigator (lf_navigator_ensure_for_world(): the
 * walk grid or, with ai.navigation navmesh, the navigation mesh (M12);
 * baked on first use in a dungeon or interior; exteriors have none):
 *
 *   path(x, y, z, x2, y2, z2) -> string|nil
 *                             the waypoints from one feet position to
 *                             another as "x,y,z,x,y,z,..." (engine
 *                             space), nil when there is no grid or no
 *                             path (door links are not used)
 *   samples() -> int          walkable samples of the grid (polygons of
 *                             the mesh), 0 without one
 *   kind() -> string|nil      "grid" or "navmesh": the navigator the
 *                             space uses now, nil without one (M12)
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
 *   fly_path(x, y, z, x2, y2, z2[, max_search]) -> string|nil
 *                             a route the player's capsule flies (while
 *                             levitating) through the space's collision,
 *                             "x,y,z,..." as path(); nil when there is
 *                             none (lf_flight_path_find(); any space)
 *   fly_reach(x, y, z, goals[, max_search]) -> string
 *                             which of the goals ("x,y,z,x,y,z,...") a
 *                             flight from the feet position reaches, one
 *                             "1" or "0" per goal, in one flood
 *                             (lf_flight_path_reach())
 *
 * path() takes an optional seventh argument, the samples the search may
 * expand (default 40000): long walks across a big dungeon need more, and
 * an optional eighth, true to cross doors (action doors the walker opens
 * on the way; other scene objects stay walls), and an optional ninth
 * (M24), true to take the mesh's leap links too (the leaps, steps and
 * one-way drops the player's agent takes on its second plan).
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <math.h>

/* the current space's grid, NULL (no error) outside or after a failed bake */
static LfNavigator *
current_grid(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfWorld *world;
	g_autoptr(GError) bake_error = NULL;
	LfNavigator *grid;

	world = lf_script_api_require_world(LF_SCRIPT_API(user_data), name, error);
	if (world == NULL)
		return NULL;
	grid = lf_navigator_ensure_for_world(world, &bake_error);
	if (grid == NULL && bake_error != NULL)
		g_debug("%s: %s", name, bake_error->message);
	return grid;
}

/* what a path may cross: the scene's action doors (M7 acceptance), the
 * mesh's leap links (M24) */
typedef struct {
	LfScene  *scene;    /* nullable: no doors */
	gboolean  leaps;
} PathLinks;

static gboolean
door_links(
	guint64  load_id,
	gpointer user_data
){
	PathLinks *links;
	LfSceneObject *object;

	links = (PathLinks *)user_data;
	if (load_id == LF_NAV_MESH_LEAP_ID || load_id == LF_NAV_MESH_DROP_ID ||
	    lf_nav_mesh_decode_jump(load_id, NULL, NULL) || lf_nav_mesh_decode_fall(load_id, NULL))
		return links->leaps;
	if (links->scene == NULL)
		return FALSE;
	object = lf_scene_find_object(links->scene, load_id);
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
	LfNavigator *grid;
	GString *out;
	gfloat start[3];
	gfloat goal[3];
	gdouble max_search;
	gboolean doors;
	PathLinks links;
	guint n_floats;
	guint i;

	(void)scripting;
	/* 0 asks the navigator for its own default (40000 grid samples,
	 * 20000 mesh polygons).  The limit is argument 6 whenever it is
	 * present: an 8-argument call is (limit, doors), and reading the
	 * limit only for exactly 7 arguments searched the default on every
	 * door-crossing call, including a caller's small cap. */
	max_search = 0.0;
	if (!lf_script_check_arity("lf.nav.path", n_args, 6, 9, error) ||
	    !lf_script_require_position("lf.nav.path", args, 0, start, error) ||
	    !lf_script_require_position("lf.nav.path", args, 3, goal, error) ||
	    (n_args >= 7 && !lf_script_require_number("lf.nav.path", args, 6, &max_search, error)))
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
	doors = n_args >= 8 && lf_script_value_is_truthy(&args[7]);
	links.scene = doors ? lf_world_get_scene(lf_script_api_require_world(LF_SCRIPT_API(user_data),
	                                                                      "lf.nav.path", error)) : NULL;
	links.leaps = n_args >= 9 && lf_script_value_is_truthy(&args[8]);
	points = lf_navigator_find_path(grid, start, goal, (guint)max_search,
	                               links.scene != NULL || links.leaps ? door_links : NULL, &links, NULL,
	                               &n_floats, &path_error);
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
	LfNavigator *grid;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.nav.samples", n_args, 0, 0, error))
		return FALSE;
	if (lf_script_api_require_world(LF_SCRIPT_API(user_data), "lf.nav.samples", error) == NULL)
		return FALSE;
	grid = current_grid(user_data, "lf.nav.samples", error);
	lf_script_return_int(return_value, grid != NULL ? (gint64)lf_navigator_get_node_count(grid) : 0);
	return TRUE;
}

/* lf.nav.kind() -> "grid", "navmesh" or nil (M12) */
static gboolean
host_nav_kind(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfNavigator *grid;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.nav.kind", n_args, 0, 0, error))
		return FALSE;
	if (lf_script_api_require_world(LF_SCRIPT_API(user_data), "lf.nav.kind", error) == NULL)
		return FALSE;
	grid = current_grid(user_data, "lf.nav.kind", error);
	if (grid != NULL)
		lf_script_return_string(return_value,
		                        lf_enum_to_nick(LF_TYPE_NAVIGATOR_KIND, (gint)lf_navigator_get_kind(grid)));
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
	LfNavigator *grid;
	gfloat position[3];
	gfloat out[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.nav.project", n_args, 3, 3, error) ||
	    !lf_script_require_position("lf.nav.project", args, 0, position, error))
		return FALSE;
	if (lf_script_api_require_world(LF_SCRIPT_API(user_data), "lf.nav.project", error) == NULL)
		return FALSE;
	grid = current_grid(user_data, "lf.nav.project", error);
	if (grid == NULL || !lf_navigator_project(grid, position, out))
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
	LfNavigator *grid;
	gfloat position[3];

	(void)scripting;
	if (!lf_script_check_arity("lf.nav.region", n_args, 3, 3, error) ||
	    !lf_script_require_position("lf.nav.region", args, 0, position, error))
		return FALSE;
	if (lf_script_api_require_world(LF_SCRIPT_API(user_data), "lf.nav.region", error) == NULL)
		return FALSE;
	grid = current_grid(user_data, "lf.nav.region", error);
	lf_script_return_int(return_value,
	                     grid != NULL ? (gint64)lf_navigator_get_region(grid, position) : 0);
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
	LfNavigator *grid;
	LfWorld *world;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.nav.rebake", n_args, 0, 0, error))
		return FALSE;
	world = lf_script_api_require_world(LF_SCRIPT_API(user_data), "lf.nav.rebake", error);
	if (world == NULL)
		return FALSE;
	lf_navigator_forget_for_world(world);
	grid = current_grid(user_data, "lf.nav.rebake", error);
	lf_script_return_int(return_value, grid != NULL ? (gint64)lf_navigator_get_node_count(grid) : 0);
	return TRUE;
}

/* lf.nav.fly_path(x, y, z, x2, y2, z2[, max_search]) -> "x,y,z,..." or nil */
static gboolean
host_nav_fly_path(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) path_error = NULL;
	g_autofree gfloat *points = NULL;
	LfPlayerMotor *motor;
	LfCollisionWorld *collision;
	LfSession *session;
	GString *out;
	gfloat start[3];
	gfloat goal[3];
	gdouble max_search;
	guint n_floats;
	guint i;

	(void)scripting;
	max_search = 0.0;
	if (!lf_script_check_arity("lf.nav.fly_path", n_args, 6, 7, error) ||
	    !lf_script_require_position("lf.nav.fly_path", args, 0, start, error) ||
	    !lf_script_require_position("lf.nav.fly_path", args, 3, goal, error) ||
	    (n_args == 7 && !lf_script_require_number("lf.nav.fly_path", args, 6, &max_search, error)))
		return FALSE;
	if (!isfinite(max_search) || max_search < 0.0 || max_search > 10000000.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.nav.fly_path: the search limit must be 0 .. 10000000");
		return FALSE;
	}
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.nav.fly_path", error);
	if (session == NULL)
		return FALSE;
	motor = lf_session_get_player_motor(session);
	collision = motor != NULL ? lf_player_motor_get_collision_world(motor) : NULL;
	if (collision == NULL)
		return TRUE;
	points = lf_flight_path_find(collision, start, goal, LF_PLAYER_MOTOR_RADIUS,
	                             LF_PLAYER_MOTOR_STANDING_HEIGHT, 0.0f, (guint)max_search,
	                             &n_floats, &path_error);
	if (points == NULL) {
		g_debug("lf.nav.fly_path: %s", path_error->message);
		return TRUE;
	}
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

/* lf.nav.fly_reach(x, y, z, "x,y,z,...", max_search) -> "1001..." */
static gboolean
host_nav_fly_reach(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) reach_error = NULL;
	g_autoptr(GArray) goals = NULL;
	g_auto(GStrv) parts = NULL;
	g_autofree gboolean *reached = NULL;
	g_autofree gchar *mask = NULL;
	LfPlayerMotor *motor;
	LfCollisionWorld *collision;
	LfSession *session;
	const gchar *text;
	gfloat start[3];
	gdouble max_search;
	guint n_goals;
	guint i;

	(void)scripting;
	max_search = 0.0;
	if (!lf_script_check_arity("lf.nav.fly_reach", n_args, 4, 5, error) ||
	    !lf_script_require_position("lf.nav.fly_reach", args, 0, start, error) ||
	    (n_args == 5 && !lf_script_require_number("lf.nav.fly_reach", args, 4, &max_search, error)))
		return FALSE;
	text = lf_script_require_string("lf.nav.fly_reach", args, 3, error);
	if (text == NULL)
		return FALSE;
	if (!isfinite(max_search) || max_search < 0.0 || max_search > 10000000.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.nav.fly_reach: the search limit must be 0 .. 10000000");
		return FALSE;
	}

	/* --- the goals: three numbers each --- */
	goals = g_array_new(FALSE, FALSE, sizeof(gfloat));
	parts = g_strsplit(text, ",", -1);
	for (i = 0; parts[i] != NULL; i++) {
		gchar *end;
		gfloat value;

		if (parts[i][0] == '\0' && parts[i + 1] == NULL && i > 0)
			break;
		value = (gfloat)g_ascii_strtod(parts[i], &end);
		if (end == parts[i] || *end != '\0' || !isfinite(value)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
			            "lf.nav.fly_reach: goal number %u (\"%s\") is not a number", i + 1, parts[i]);
			return FALSE;
		}
		g_array_append_val(goals, value);
	}
	if (goals->len % 3 != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.nav.fly_reach: the goals need three numbers each, got %u", goals->len);
		return FALSE;
	}

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.nav.fly_reach", error);
	if (session == NULL)
		return FALSE;
	n_goals = goals->len / 3;
	reached = g_new0(gboolean, MAX(n_goals, 1));
	motor = lf_session_get_player_motor(session);
	collision = motor != NULL ? lf_player_motor_get_collision_world(motor) : NULL;
	if (collision != NULL && n_goals > 0 &&
	    lf_flight_path_reach(collision, start, (const gfloat *)(gpointer)goals->data, goals->len,
	                         LF_PLAYER_MOTOR_RADIUS, LF_PLAYER_MOTOR_STANDING_HEIGHT, 0.0f,
	                         (guint)max_search, reached, &reach_error) < 0) {
		g_propagate_prefixed_error(error, g_steal_pointer(&reach_error), "lf.nav.fly_reach: ");
		return FALSE;
	}
	mask = g_new0(gchar, n_goals + 1);
	for (i = 0; i < n_goals; i++)
		mask[i] = reached[i] ? '1' : '0';
	lf_script_return_string(return_value, mask);
	return TRUE;
}

const LfHostFunction lf_script_api_nav_functions[] = {
	{ "lf_nav_path", host_nav_path },
	{ "lf_nav_samples", host_nav_samples },
	{ "lf_nav_project", host_nav_project },
	{ "lf_nav_region", host_nav_region },
	{ "lf_nav_rebake", host_nav_rebake },
	{ "lf_nav_fly_path", host_nav_fly_path },
	{ "lf_nav_fly_reach", host_nav_fly_reach },
	{ "lf_nav_kind", host_nav_kind },
	{ NULL, NULL }
};

/*
 * lf-way-out.c - the way-out compass: the nearest dungeon exit along the
 * walk grid's path
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.8 (docs/explore/way-out.org).  Re-derived from the
 * behaviour of Daggerfall Online's way-out compass: no code ported.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

#define WAY_OUT_CACHE_KEY  "lf-way-out"
/* a path is asked again when the player moved this far (metres) */
#define WAY_OUT_SLACK      (2.0f)
/* a path corner this close is passed already */
#define WAY_OUT_REACHED    (1.0f)
/* the standing point in front of an exit door, metres */
#define WAY_OUT_DOOR_STEP  (0.8f)

G_DEFINE_BOXED_TYPE(LfWayOut, lf_way_out, lf_way_out_copy, lf_way_out_free)

LfWayOut *
lf_way_out_copy(const LfWayOut *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return (LfWayOut *)g_memdup2(self, sizeof(LfWayOut));
}

void
lf_way_out_free(LfWayOut *self)
{
	g_free(self);
}

static gfloat
distance3(
	const gfloat *a,
	const gfloat *b
){
	return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
	             (a[2] - b[2]) * (a[2] - b[2]));
}

static gfloat
flat_distance(
	const gfloat *a,
	const gfloat *b
){
	return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]));
}

static gfloat
bearing_to(
	const gfloat *from,
	const gfloat *to
){
	return atan2f(to[0] - from[0], to[2] - from[2]) * 180.0f / (gfloat)G_PI;
}

gboolean
lf_way_out_find(
	LfNavigator     *grid,
	const gfloat    *feet,
	const gfloat    *exits,
	guint            n_floats,
	LfNavObjectFunc  object_func,
	gpointer         user_data,
	LfWayOut        *out
){
	gfloat best_walk;
	gfloat best_straight;
	gint straight_index;
	guint i;

	g_return_val_if_fail(LF_IS_NAVIGATOR(grid), FALSE);
	g_return_val_if_fail(feet != NULL, FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	memset(out, 0, sizeof(*out));
	best_walk = G_MAXFLOAT;
	best_straight = G_MAXFLOAT;
	straight_index = -1;
	for (i = 0; exits != NULL && i + 2 < n_floats; i += 3) {
		g_autofree gfloat *path = NULL;
		const gfloat *exit;
		gfloat length;
		gfloat previous[3];
		guint n_path;
		guint k;

		exit = &exits[i];
		/* the straight fallback */
		if (distance3(feet, exit) < best_straight) {
			best_straight = distance3(feet, exit);
			straight_index = (gint)(i / 3);
		}
		path = lf_navigator_find_path(grid, feet, exit, 0, object_func, user_data, NULL, &n_path, NULL);
		if (path == NULL || n_path < 3)
			continue;
		/* its length, from the feet through every waypoint */
		length = 0.0f;
		memcpy(previous, feet, sizeof(previous));
		for (k = 0; k + 2 < n_path; k += 3) {
			length += distance3(previous, &path[k]);
			memcpy(previous, &path[k], sizeof(previous));
		}
		if (length >= best_walk)
			continue;
		best_walk = length;
		out->found = TRUE;
		out->walkable = TRUE;
		out->exit_index = i / 3;
		out->distance = length;
		memcpy(out->exit, exit, sizeof(out->exit));
		/* the first corner not reached yet (the exit's own sample last) */
		memcpy(out->next, &path[n_path - 3], sizeof(out->next));
		for (k = 0; k + 2 < n_path; k += 3) {
			if (flat_distance(&path[k], feet) > WAY_OUT_REACHED) {
				memcpy(out->next, &path[k], sizeof(out->next));
				break;
			}
		}
	}
	if (!out->found && straight_index >= 0) {
		out->found = TRUE;
		out->walkable = FALSE;
		out->exit_index = (guint)straight_index;
		out->distance = best_straight;
		memcpy(out->exit, &exits[straight_index * 3], sizeof(out->exit));
		memcpy(out->next, out->exit, sizeof(out->next));
	}
	if (out->found)
		out->bearing = bearing_to(feet, out->next);
	return out->found;
}

gfloat *
lf_way_out_collect_exits(
	LfSession *session,
	guint     *n_floats
){
	GArray *points;
	LfWorld *world;
	LfScene *scene;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(n_floats != NULL, NULL);

	*n_floats = 0;
	world = lf_session_get_world(session);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_DUNGEON)
		return NULL;
	scene = lf_world_get_scene(world);
	if (scene == NULL)
		return NULL;
	points = g_array_new(FALSE, FALSE, sizeof(gfloat));
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		const LfSceneObjectStaticDoor *door;
		gfloat centre[3];
		gfloat normal[3];
		gfloat point[3];

		object = lf_scene_get_object(scene, i);
		if (lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_STATIC_DOOR)
			continue;
		door = lf_scene_object_get_static_door(object);
		if (door == NULL || door->type != LF_STATIC_DOOR_TYPE_DUNGEON_EXIT ||
		    !lf_scene_object_get_static_door_world(object, centre, normal))
			continue;
		/* in front of the door on the dungeon side, near the floor */
		point[0] = centre[0] + normal[0] * WAY_OUT_DOOR_STEP;
		point[1] = centre[1] - door->size[1] * 0.5f + 0.1f;
		point[2] = centre[2] + normal[2] * WAY_OUT_DOOR_STEP;
		g_array_append_vals(points, point, 3);
	}
	if (points->len == 0) {
		g_array_unref(points);
		return NULL;
	}
	*n_floats = points->len;
	return (gfloat *)(gpointer)g_array_free(points, FALSE);
}

/* the session's last answer */
typedef struct {
	gchar    *space;
	gfloat    asked_at[3];
	LfWayOut  answer;
	gboolean  valid;
} Cache;

static void
cache_free(gpointer data)
{
	g_free(((Cache *)data)->space);
	g_free(data);
}

static gboolean
door_links(
	guint64  load_id,
	gpointer user_data
){
	LfSceneObject *object;

	object = lf_scene_find_object((LfScene *)user_data, load_id);
	return object != NULL && lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_DOOR;
}

gboolean
lf_way_out_for_session(
	LfSession *session,
	LfWayOut  *out
){
	g_autofree gchar *space = NULL;
	g_autofree gfloat *exits = NULL;
	LfWorld *world;
	LfNavigator *grid;
	Cache *cache;
	gfloat feet[3];
	guint n_floats;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	memset(out, 0, sizeof(*out));
	world = lf_session_get_world(session);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_DUNGEON)
		return FALSE;
	lf_session_get_player_position(session, feet);
	space = lf_world_get_space_key(world);
	cache = (Cache *)g_object_get_data(G_OBJECT(session), WAY_OUT_CACHE_KEY);
	if (cache == NULL) {
		cache = g_new0(Cache, 1);
		g_object_set_data_full(G_OBJECT(session), WAY_OUT_CACHE_KEY, cache, cache_free);
	}
	/* the last answer while the player stays near where it was asked */
	if (cache->valid && g_strcmp0(cache->space, space) == 0 &&
	    distance3(cache->asked_at, feet) < WAY_OUT_SLACK) {
		*out = cache->answer;
		if (out->found)
			out->bearing = bearing_to(feet, out->next);
		return out->found;
	}
	g_free(cache->space);
	cache->space = g_strdup(space);
	memcpy(cache->asked_at, feet, sizeof(feet));
	cache->valid = TRUE;
	memset(&cache->answer, 0, sizeof(cache->answer));

	exits = lf_way_out_collect_exits(session, &n_floats);
	grid = exits != NULL ? lf_navigator_ensure_for_world(world, NULL) : NULL;
	if (grid != NULL)
		lf_way_out_find(grid, feet, exits, n_floats, door_links, lf_world_get_scene(world),
		                &cache->answer);
	*out = cache->answer;
	return out->found;
}

/*
 * lf-travel-view.c - the travel view: a lifted camera, click-to-route, far places
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The geometry of the view; the game window draws it.  See
 * docs/travel/travel-view.org.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

#define PICK_STEP (2.0f)

G_DEFINE_BOXED_TYPE(LfTravelViewPlace, lf_travel_view_place, lf_travel_view_place_copy,
                    lf_travel_view_place_free)

LfTravelViewPlace *
lf_travel_view_place_copy(const LfTravelViewPlace *place)
{
	LfTravelViewPlace *copy;

	g_return_val_if_fail(place != NULL, NULL);

	copy = g_new(LfTravelViewPlace, 1);
	*copy = *place;
	copy->name = g_strdup(place->name);
	return copy;
}

void
lf_travel_view_place_free(LfTravelViewPlace *place)
{
	if (place == NULL)
		return;
	g_free(place->name);
	g_free(place);
}

void
lf_travel_view_camera(
	const gfloat *feet,
	gfloat        yaw,
	gfloat       *out_eye,
	gfloat       *out_target
){
	gdouble r;

	g_return_if_fail(feet != NULL && out_eye != NULL && out_target != NULL);

	/* the heading's forward is (sin yaw, cos yaw) in X and Z */
	r = (gdouble)yaw * G_PI / 180.0;
	out_target[0] = feet[0] + (gfloat)sin(r) * LF_TRAVEL_VIEW_AHEAD;
	out_target[1] = feet[1];
	out_target[2] = feet[2] + (gfloat)cos(r) * LF_TRAVEL_VIEW_AHEAD;
	out_eye[0] = feet[0] - (gfloat)sin(r) * LF_TRAVEL_VIEW_BACK;
	out_eye[1] = feet[1] + LF_TRAVEL_VIEW_HEIGHT;
	out_eye[2] = feet[2] - (gfloat)cos(r) * LF_TRAVEL_VIEW_BACK;
}

static void
normalize(gfloat *v)
{
	gfloat len;

	len = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	if (len > 0.0f) {
		v[0] /= len;
		v[1] /= len;
		v[2] /= len;
	}
}

static void
cross(
	const gfloat *a,
	const gfloat *b,
	gfloat       *out
){
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

gboolean
lf_travel_view_pick_ray(
	const gfloat *eye,
	const gfloat *target,
	gfloat        fovy,
	gfloat        width,
	gfloat        height,
	gfloat        mouse_x,
	gfloat        mouse_y,
	gfloat       *out_dir
){
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat forward[3];
	gfloat right[3];
	gfloat cam_up[3];
	gfloat nx;
	gfloat ny;
	gfloat t;
	gfloat aspect;
	guint i;

	g_return_val_if_fail(eye != NULL && target != NULL && out_dir != NULL, FALSE);

	if (width <= 0.0f || height <= 0.0f || fovy <= 0.0f || fovy >= 180.0f)
		return FALSE;
	for (i = 0; i < 3; i++)
		forward[i] = target[i] - eye[i];
	normalize(forward);
	cross(forward, up, right);
	if (fabsf(right[0]) + fabsf(right[1]) + fabsf(right[2]) < 1e-6f)
		return FALSE;
	normalize(right);
	cross(right, forward, cam_up);
	/* raylib's GetMouseRay: normalised device coordinates, the frustum */
	nx = 2.0f * mouse_x / width - 1.0f;
	ny = 1.0f - 2.0f * mouse_y / height;
	t = tanf(fovy * (gfloat)G_PI / 360.0f);
	aspect = width / height;
	for (i = 0; i < 3; i++)
		out_dir[i] = forward[i] + right[i] * nx * t * aspect + cam_up[i] * ny * t;
	normalize(out_dir);
	return TRUE;
}

gboolean
lf_travel_view_pick_ground(
	const gfloat           *eye,
	const gfloat           *dir,
	LfTravelViewGroundFunc  ground,
	gpointer                user_data,
	gfloat                 *out_point
){
	gfloat t;
	gfloat prev;

	g_return_val_if_fail(eye != NULL && dir != NULL && ground != NULL && out_point != NULL, FALSE);

	prev = 0.0f;
	for (t = PICK_STEP; t <= LF_TRAVEL_VIEW_PICK_DISTANCE; t += PICK_STEP) {
		gfloat p[3];
		gfloat h;
		guint k;

		p[0] = eye[0] + dir[0] * t;
		p[1] = eye[1] + dir[1] * t;
		p[2] = eye[2] + dir[2] * t;
		if (!ground(p[0], p[2], &h, user_data)) {
			prev = t;
			continue;
		}
		if (p[1] > h) {
			prev = t;
			continue;
		}
		/* under the ground: halve the step back to the surface */
		for (k = 0; k < 8; k++) {
			gfloat mid;
			gfloat m[3];
			gfloat mh;

			mid = (prev + t) * 0.5f;
			m[0] = eye[0] + dir[0] * mid;
			m[1] = eye[1] + dir[1] * mid;
			m[2] = eye[2] + dir[2] * mid;
			if (ground(m[0], m[2], &mh, user_data) && m[1] <= mh)
				t = mid;
			else
				prev = mid;
		}
		out_point[0] = eye[0] + dir[0] * t;
		out_point[2] = eye[2] + dir[2] * t;
		if (!ground(out_point[0], out_point[2], &out_point[1], user_data))
			out_point[1] = eye[1] + dir[1] * t;
		return TRUE;
	}
	return FALSE;
}

static gint
place_compare(
	gconstpointer a,
	gconstpointer b
){
	const LfTravelViewPlace *pa;
	const LfTravelViewPlace *pb;

	pa = *(const LfTravelViewPlace *const *)a;
	pb = *(const LfTravelViewPlace *const *)b;
	if (pa->distance != pb->distance)
		return pa->distance < pb->distance ? -1 : 1;
	return g_strcmp0(pa->name, pb->name);
}

static gboolean
is_marked_type(LfLocationType type)
{
	switch (type) {
	case LF_LOCATION_TYPE_TOWN_CITY:
	case LF_LOCATION_TYPE_TOWN_HAMLET:
	case LF_LOCATION_TYPE_TOWN_VILLAGE:
	case LF_LOCATION_TYPE_DUNGEON_LABYRINTH:
	case LF_LOCATION_TYPE_DUNGEON_KEEP:
	case LF_LOCATION_TYPE_DUNGEON_RUIN:
		return TRUE;
	default:
		return FALSE;
	}
}

GPtrArray *
lf_travel_view_far_places(
	LfSession *session,
	gint       radius
){
	GPtrArray *out;
	LfWorld *world;
	LfOverworld *ov;
	LfStreamingPlan *plan;
	LfTravel *travel;
	LfMapsFile *maps;
	gfloat feet[3];
	gint px;
	gint py;
	gint grid;
	guint r;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_travel_view_place_free);
	world = lf_session_get_world(session);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR ||
	    (ov = lf_world_get_overworld(world)) == NULL)
		return out;
	plan = lf_overworld_get_streaming_plan(ov);
	travel = lf_session_get_travel(session);
	maps = lf_world_get_maps(world);
	lf_session_get_player_position(session, feet);
	(void)lf_streaming_plan_engine_to_map_pixel(plan, feet, &px, &py);
	grid = lf_streaming_plan_get_view_distance(plan);
	for (r = 0; r < lf_maps_file_get_region_count(maps); r++) {
		g_autoptr(LfRegion) region = NULL;
		const LfLocationSummary *list;
		guint n;
		guint i;

		region = lf_maps_file_get_region(maps, r, NULL);
		if (region == NULL)
			continue;
		list = lf_region_get_locations(region, &n);
		for (i = 0; i < n; i++) {
			LfTravelViewPlace *p;
			gint dx;
			gint dy;
			gdouble wx;
			gdouble wz;

			dx = list[i].map_pixel_x - px;
			dy = list[i].map_pixel_y - py;
			/* past the streamed grid, within the radius */
			if (MAX(ABS(dx), ABS(dy)) <= grid || dx * dx + dy * dy > radius * radius ||
			    !is_marked_type(list[i].location_type) ||
			    (travel != NULL && !lf_travel_is_discovered(travel, &list[i])))
				continue;
			p = g_new0(LfTravelViewPlace, 1);
			p->name = g_strdup(list[i].name);
			p->type = list[i].location_type;
			p->map_x = list[i].map_pixel_x;
			p->map_y = list[i].map_pixel_y;
			wx = (gdouble)list[i].longitude * 256.0;
			wz = (gdouble)list[i].latitude * 256.0;
			lf_streaming_plan_world_to_engine(plan, wx, wz, p->position);
			p->position[1] = feet[1];
			p->distance = hypot((gdouble)(p->position[0] - feet[0]), (gdouble)(p->position[2] - feet[2]));
			g_ptr_array_add(out, p);
		}
	}
	g_ptr_array_sort(out, place_compare);
	return out;
}

gboolean
lf_travel_view_click(
	LfSession     *session,
	const gfloat  *point,
	GError       **error
){
	LfJourney *journey;
	LfOverworld *ov;
	LfTransport *transport;
	gdouble wx;
	gdouble wz;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(point != NULL, FALSE);

	journey = lf_journey_get_for_session(session);
	ov = lf_world_get_overworld(lf_session_get_world(session));
	if (journey == NULL || ov == NULL ||
	    lf_world_get_space(lf_session_get_world(session)) != LF_SPACE_EXTERIOR) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You can only travel outside.");
		return FALSE;
	}
	lf_streaming_plan_engine_to_world(lf_overworld_get_streaming_plan(ov), point, &wx, &wz);
	transport = lf_transport_get_for_session(session);
	return lf_journey_travel_to_point(journey, wx, wz,
	                                  transport != NULL && lf_transport_has_horse(transport)
	                                  ? LF_JOURNEY_MODE_RIDE : LF_JOURNEY_MODE_WALK, error);
}

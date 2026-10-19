/*
 * lf-living-group.c - one party on the roads
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.6.  The party's record and the law of its place along
 * its route: the route is a polyline through its map pixels' centres
 * (the road itself, as the road painter draws each road bit from a
 * pixel's centre), so a party "travelled" world units along it stands
 * at one point of it, far or near alike.  See docs/living/roads.org.
 */

#include "librefall.h"
#include "living/lf-living-private.h"

#include <math.h>

G_DEFINE_FINAL_TYPE(LfLivingGroup, lf_living_group, G_TYPE_OBJECT)

static void
lf_living_group_finalize(GObject *object)
{
	LfLivingGroup *self;

	self = LF_LIVING_GROUP(object);
	g_free(self->origin);
	g_free(self->destination);
	g_clear_pointer(&self->route, lf_road_route_unref);
	g_free(self->cumulative);
	g_clear_pointer(&self->bodies, g_array_unref);
	g_clear_pointer(&self->foe_ids, g_array_unref);
	G_OBJECT_CLASS(lf_living_group_parent_class)->finalize(object);
}

static void
lf_living_group_class_init(LfLivingGroupClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_living_group_finalize;
}

static void
lf_living_group_init(LfLivingGroup *self)
{
	self->bodies = g_array_new(FALSE, TRUE, sizeof(LfLivingBody));
	self->foe_ids = g_array_new(FALSE, FALSE, sizeof(guint64));
	self->outcome = LF_RAID_OUTCOME_PENDING;
}

LfLivingGroup *
lf_living_group_new_internal(void)
{
	return (LfLivingGroup *)g_object_new(LF_TYPE_LIVING_GROUP, NULL);
}

void
lf_living_pixel_centre(
	gint     x,
	gint     y,
	gdouble *wx,
	gdouble *wz
){
	*wx = (gdouble)x * (gdouble)LF_WORLD_MAP_TERRAIN_DIM + (gdouble)LF_WORLD_MAP_TERRAIN_DIM / 2.0;
	*wz = (gdouble)(LF_MAP_PIXEL_HEIGHT - 1 - y) * (gdouble)LF_WORLD_MAP_TERRAIN_DIM +
	      (gdouble)LF_WORLD_MAP_TERRAIN_DIM / 2.0;
}

/*
 * lf_living_group_set_route:
 * The route and the world units from its start to each point.
 */
void
lf_living_group_set_route(
	LfLivingGroup *self,
	LfRoadRoute   *route
){
	guint n;
	guint i;

	g_clear_pointer(&self->route, lf_road_route_unref);
	g_clear_pointer(&self->cumulative, g_free);
	self->route = lf_road_route_ref(route);
	n = lf_road_route_get_length(route);
	self->cumulative = g_new0(gdouble, MAX(n, 1u));
	for (i = 1; i < n; i++) {
		gdouble ax;
		gdouble az;
		gdouble bx;
		gdouble bz;
		gint x;
		gint y;

		lf_road_route_get_point(route, i - 1, &x, &y);
		lf_living_pixel_centre(x, y, &ax, &az);
		lf_road_route_get_point(route, i, &x, &y);
		lf_living_pixel_centre(x, y, &bx, &bz);
		self->cumulative[i] = self->cumulative[i - 1] + hypot(bx - ax, bz - az);
	}
	self->length = n > 0 ? self->cumulative[n - 1] : 0.0;
}

/*
 * lf_living_group_position_at:
 * Interpolates along the polyline; the heading (degrees, engine yaw:
 * 0 faces engine +Z, which is world -Z) of the leg it stands on.
 */
void
lf_living_group_position_at(
	LfLivingGroup *self,
	gdouble        travelled,
	gdouble       *out_x,
	gdouble       *out_z,
	gdouble       *out_heading
){
	gdouble ax;
	gdouble az;
	gdouble bx;
	gdouble bz;
	gdouble t;
	guint n;
	guint i;
	gint x;
	gint y;

	n = self->route != NULL ? lf_road_route_get_length(self->route) : 0;
	if (n == 0) {
		*out_x = 0.0;
		*out_z = 0.0;
		if (out_heading != NULL)
			*out_heading = 0.0;
		return;
	}
	travelled = CLAMP(travelled, 0.0, self->length);

	/* --- the leg: the last point at or before @travelled --- */
	i = 0;
	while (i + 1 < n && self->cumulative[i + 1] < travelled)
		i++;
	lf_road_route_get_point(self->route, i, &x, &y);
	lf_living_pixel_centre(x, y, &ax, &az);
	if (i + 1 >= n) {
		*out_x = ax;
		*out_z = az;
		if (out_heading != NULL)
			*out_heading = 0.0;
		return;
	}
	lf_road_route_get_point(self->route, i + 1, &x, &y);
	lf_living_pixel_centre(x, y, &bx, &bz);
	t = self->cumulative[i + 1] > self->cumulative[i]
	    ? (travelled - self->cumulative[i]) / (self->cumulative[i + 1] - self->cumulative[i]) : 0.0;
	*out_x = ax + (bx - ax) * t;
	*out_z = az + (bz - az) * t;
	if (out_heading != NULL) {
		gdouble yaw;

		/* engine X is world X, engine Z is minus world Z */
		yaw = atan2(bx - ax, -(bz - az)) * 180.0 / G_PI;
		*out_heading = yaw < 0.0 ? yaw + 360.0 : yaw;
	}
}

guint
lf_living_group_get_id(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), 0);
	return self->id;
}

LfLivingGroupKind
lf_living_group_get_kind(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), LF_LIVING_GROUP_TRAVELLER);
	return self->kind;
}

LfLivingGroupState
lf_living_group_get_state(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), LF_LIVING_STATE_ROUTED);
	return self->state;
}

const gchar *
lf_living_group_get_origin(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), NULL);
	return self->origin;
}

const gchar *
lf_living_group_get_destination(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), NULL);
	return self->destination;
}

LfRoadRoute *
lf_living_group_get_route(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), NULL);
	return self->route;
}

gdouble
lf_living_group_get_travelled(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), 0.0);
	return self->travelled * (gdouble)LF_WORLD_SCALE;
}

gdouble
lf_living_group_get_length(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), 0.0);
	return self->length * (gdouble)LF_WORLD_SCALE;
}

void
lf_living_group_get_world_position(
	LfLivingGroup *self,
	gdouble       *out_x,
	gdouble       *out_z
){
	gdouble x;
	gdouble z;

	g_return_if_fail(LF_IS_LIVING_GROUP(self));
	lf_living_group_position_at(self, self->travelled, &x, &z, NULL);
	if (out_x != NULL)
		*out_x = x;
	if (out_z != NULL)
		*out_z = z;
}

void
lf_living_group_get_map_pixel(
	LfLivingGroup *self,
	gint          *out_x,
	gint          *out_y
){
	gdouble wx;
	gdouble wz;

	g_return_if_fail(LF_IS_LIVING_GROUP(self));
	lf_living_group_position_at(self, self->travelled, &wx, &wz, NULL);
	if (out_x != NULL)
		*out_x = CLAMP((gint)floor(wx / (gdouble)LF_WORLD_MAP_TERRAIN_DIM), 0, LF_MAP_PIXEL_WIDTH - 1);
	if (out_y != NULL)
		*out_y = CLAMP(LF_MAP_PIXEL_HEIGHT - 1 - (gint)floor(wz / (gdouble)LF_WORLD_MAP_TERRAIN_DIM), 0,
		               LF_MAP_PIXEL_HEIGHT - 1);
}

gint
lf_living_group_get_members(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), 0);
	return self->members;
}

gint
lf_living_group_get_guards(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), 0);
	return self->guards;
}

gint
lf_living_group_get_strength(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), 0);
	if (self->kind == LF_LIVING_GROUP_RAIDERS || self->kind == LF_LIVING_GROUP_BANDITS)
		return self->members * 2;
	return self->guards * 3 + MAX(self->members - self->guards, 0);
}

gint
lf_living_group_get_gold(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), 0);
	return self->gold;
}

gboolean
lf_living_group_is_near(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), FALSE);
	return self->near;
}

guint
lf_living_group_get_body_count(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), 0);
	return self->near ? self->bodies->len : 0;
}

gboolean
lf_living_group_get_body(
	LfLivingGroup *self,
	guint          index,
	gfloat        *out_position,
	gfloat        *out_yaw,
	gint          *out_archive,
	gint          *out_record
){
	const LfLivingBody *body;

	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), FALSE);
	g_return_val_if_fail(out_position != NULL, FALSE);

	if (!self->near || index >= self->bodies->len)
		return FALSE;
	body = &g_array_index(self->bodies, LfLivingBody, index);
	out_position[0] = body->position[0];
	out_position[1] = body->position[1];
	out_position[2] = body->position[2];
	if (out_yaw != NULL)
		*out_yaw = body->yaw;
	if (out_archive != NULL)
		*out_archive = body->archive;
	if (out_record != NULL)
		*out_record = body->record;
	return TRUE;
}

LfRaidOutcome
lf_living_group_get_raid_outcome(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), LF_RAID_OUTCOME_PENDING);
	return self->outcome;
}

gint
lf_living_group_get_defenders(LfLivingGroup *self)
{
	g_return_val_if_fail(LF_IS_LIVING_GROUP(self), 0);
	return self->defenders;
}

/* G2: the compass bit of the step (dx, dy) on the map (y grows south) */
static guint8
step_bit(
	gint dx,
	gint dy
){
	if (dx == 0 && dy == -1)
		return LF_ROAD_DIR_N;
	if (dx == 1 && dy == -1)
		return LF_ROAD_DIR_NE;
	if (dx == 1 && dy == 0)
		return LF_ROAD_DIR_E;
	if (dx == 1 && dy == 1)
		return LF_ROAD_DIR_SE;
	if (dx == 0 && dy == 1)
		return LF_ROAD_DIR_S;
	if (dx == -1 && dy == 1)
		return LF_ROAD_DIR_SW;
	if (dx == -1 && dy == 0)
		return LF_ROAD_DIR_W;
	if (dx == -1 && dy == -1)
		return LF_ROAD_DIR_NW;
	return 0;
}

/* the painted arms (roads and tracks) leaving a pixel */
static guint8
arms(
	LfRoadNetwork *roads,
	gint           x,
	gint           y
){
	return (guint8)(lf_road_network_get_mask(roads, x, y, LF_ROAD_KIND_ROAD) |
	                lf_road_network_get_mask(roads, x, y, LF_ROAD_KIND_TRACK));
}

/* whether the painter joins @a to @b (each has its arm to the other) */
static gboolean
painted_step(
	LfRoadNetwork *roads,
	gint           ax,
	gint           ay,
	gint           bx,
	gint           by
){
	return (arms(roads, ax, ay) & step_bit(bx - ax, by - ay)) != 0 &&
	       (arms(roads, bx, by) & step_bit(ax - bx, ay - by)) != 0;
}

/* G2: the painted way between two pixels that the route steps across
 * open ground: a breadth-first search over the painter's arms within
 * PAINTED_DETOUR pixels of @a (each way), appended to @xs / @ys without
 * @a itself and with @b; FALSE when the painted roads do not join there */
#define PAINTED_DETOUR (4)

static gboolean
painted_detour(
	LfRoadNetwork *roads,
	gint           ax,
	gint           ay,
	gint           bx,
	gint           by,
	GArray        *xs,
	GArray        *ys
){
	enum { SIDE = 2 * PAINTED_DETOUR + 1 };
	static const gint8 steps[8][2] = { { 0, -1 }, { 1, -1 }, { 1, 0 }, { 1, 1 },
	                                   { 0, 1 }, { -1, 1 }, { -1, 0 }, { -1, -1 } };
	gint from[SIDE * SIDE];
	gint queue[SIDE * SIDE];
	gint path[SIDE * SIDE];
	guint head;
	guint tail;
	gint goal;
	gint start;
	gint n;
	gint i;

	if (ABS(bx - ax) > PAINTED_DETOUR || ABS(by - ay) > PAINTED_DETOUR)
		return FALSE;
	for (i = 0; i < SIDE * SIDE; i++)
		from[i] = -2;
	start = PAINTED_DETOUR * SIDE + PAINTED_DETOUR;
	goal = (by - ay + PAINTED_DETOUR) * SIDE + (bx - ax + PAINTED_DETOUR);
	from[start] = -1;
	head = 0;
	tail = 0;
	queue[tail++] = start;
	while (head < tail && from[goal] == -2) {
		gint cell;
		gint cx;
		gint cy;
		guint k;

		cell = queue[head++];
		cx = cell % SIDE;
		cy = cell / SIDE;
		for (k = 0; k < 8; k++) {
			gint nx;
			gint ny;

			nx = cx + steps[k][0];
			ny = cy + steps[k][1];
			if (nx < 0 || ny < 0 || nx >= SIDE || ny >= SIDE || from[ny * SIDE + nx] != -2)
				continue;
			if (!painted_step(roads, ax + cx - PAINTED_DETOUR, ay + cy - PAINTED_DETOUR,
			                  ax + nx - PAINTED_DETOUR, ay + ny - PAINTED_DETOUR))
				continue;
			from[ny * SIDE + nx] = cell;
			queue[tail++] = ny * SIDE + nx;
		}
	}
	if (from[goal] == -2)
		return FALSE;
	n = 0;
	for (i = goal; i != start; i = from[i])
		path[n++] = i;
	while (n > 0) {
		gint x;
		gint y;

		n--;
		x = ax + path[n] % SIDE - PAINTED_DETOUR;
		y = ay + path[n] / SIDE - PAINTED_DETOUR;
		g_array_append_val(xs, x);
		g_array_append_val(ys, y);
	}
	return TRUE;
}

LfRoadRoute *
lf_living_painted_route(
	LfRoadNetwork *roads,
	LfRoadRoute   *route
){
	g_autoptr(GArray) xs = NULL;
	g_autoptr(GArray) ys = NULL;
	g_autoptr(GArray) kinds = NULL;
	guint n;
	guint i;

	g_return_val_if_fail(route != NULL, NULL);

	n = lf_road_route_get_length(route);
	if (roads == NULL || n < 2)
		return lf_road_route_ref(route);
	xs = g_array_new(FALSE, FALSE, sizeof(gint));
	ys = g_array_new(FALSE, FALSE, sizeof(gint));
	kinds = g_array_new(FALSE, FALSE, sizeof(LfRoadKind));
	for (i = 0; i < n; i++) {
		LfRoadKind kind;
		gint x;
		gint y;

		kind = lf_road_route_get_point(route, i, &x, &y);
		if (i > 0) {
			gint px;
			gint py;

			px = g_array_index(xs, gint, xs->len - 1);
			py = g_array_index(ys, gint, ys->len - 1);
			/*
			 * a step the painter does not draw, between two pixels that
			 * have painted roads, is walked along the painted roads that
			 * join them nearby (the road's bends, a road meeting a track)
			 * when there are such; otherwise as routed, across open ground
			 */
			if (!painted_step(roads, px, py, x, y) && arms(roads, px, py) != 0 && arms(roads, x, y) != 0) {
				guint before;

				before = xs->len;
				if (painted_detour(roads, px, py, x, y, xs, ys)) {
					guint k;

					for (k = before; k < xs->len; k++)
						g_array_append_val(kinds, kind);
					continue;
				}
			}
		}
		g_array_append_val(xs, x);
		g_array_append_val(ys, y);
		g_array_append_val(kinds, kind);
	}
	return lf_road_route_new((const gint *)(gpointer)xs->data, (const gint *)(gpointer)ys->data,
	                         (const LfRoadKind *)(gpointer)kinds->data, xs->len);
}

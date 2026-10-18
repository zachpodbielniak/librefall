/*
 * lf-harbour.c - quays, berths, shipyards, crew halls and lighthouses
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.1 (docs/sea/harbours.org).  Our own layout over the
 * seabed (lf-seabed.c): the town's middle, 32 bearings walked out to
 * deep water, the shortest carries the quay.  Deterministic: the same
 * data always gives the same harbour.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

#define BEARINGS      (32)
#define WALK_STEP     (3.0)      /* metres */
#define LAND_SEARCH   (900.0)    /* metres from the town's middle to its shore, at most */
#define PORT_SEARCH   (LF_HARBOUR_PORT_REACH)  /* a port town's port may lie further out */
#define BERTH_OUT     (6.0)      /* the berths lie past the deep point */
#define BERTH_SPACING (14.0)     /* metres between berths along the head */
#define POST_SIDE     (14.0)     /* the shipyard and the crew hall, beside the foot */
#define POST_BACK     (6.0)      /* and back from the water */
#define HEAD_EXTENSION (90.0)    /* the head goes this much further out for deep berths */
#define BERTH_SLACK   (0.5)      /* berths may be this much shallower than the table's depth */
#define TILE_METRES   ((gdouble)LF_TERRAIN_TILE_SIZE)
#define UNITS         (LF_SHIP_DF_UNITS_PER_METRE)

G_DEFINE_ENUM_TYPE(LfHarbourPlace, lf_harbour_place,
	G_DEFINE_ENUM_VALUE(LF_HARBOUR_PLACE_QUAY, "quay"),
	G_DEFINE_ENUM_VALUE(LF_HARBOUR_PLACE_BERTH, "berth"),
	G_DEFINE_ENUM_VALUE(LF_HARBOUR_PLACE_SHIPYARD, "shipyard"),
	G_DEFINE_ENUM_VALUE(LF_HARBOUR_PLACE_CREW_HALL, "crew-hall"),
	G_DEFINE_ENUM_VALUE(LF_HARBOUR_PLACE_LIGHTHOUSE, "lighthouse"))

G_DEFINE_BOXED_TYPE(LfHarbour, lf_harbour, lf_harbour_ref, lf_harbour_unref)

LfHarbour *
lf_harbour_ref(LfHarbour *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_harbour_unref(LfHarbour *self)
{
	g_return_if_fail(self != NULL);
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->id);
		g_free(self->name);
		g_free(self);
	}
}

gchar *
lf_harbour_make_id(
	gint map_x,
	gint map_y
){
	return g_strdup_printf("%d,%d", map_x, map_y);
}

/* a point @metres along @yaw (the camera convention) from (x, z) */
static void
walk(
	gdouble  x,
	gdouble  z,
	gdouble  yaw,
	gdouble  metres,
	gdouble *out_x,
	gdouble *out_z
){
	gdouble rad;

	rad = yaw * G_PI / 180.0;
	*out_x = x + sin(rad) * metres * UNITS;
	*out_z = z - cos(rad) * metres * UNITS;
}

static gboolean
is_town(gint type)
{
	return type == LF_LOCATION_TYPE_TOWN_CITY || type == LF_LOCATION_TYPE_TOWN_HAMLET ||
	       type == LF_LOCATION_TYPE_TOWN_VILLAGE;
}

/* the town's middle in world coordinates */
static void
town_middle(
	LfLocation *location,
	gint        map_x,
	gint        map_y,
	gdouble    *out_x,
	gdouble    *out_z
){
	gint tile_x;
	gint tile_y;
	gint origin_x;
	gint origin_z;
	gdouble width;
	gdouble height;

	lf_terrain_get_location_tile_origin(location, &tile_x, &tile_y);
	width = (gdouble)MAX(lf_location_get_width(location), 1u) * 16.0;
	height = (gdouble)MAX(lf_location_get_height(location), 1u) * 16.0;
	lf_map_coords_map_pixel_to_world_coord(map_x, map_y, &origin_x, &origin_z);
	*out_x = (gdouble)origin_x + ((gdouble)tile_x + width * 0.5) * TILE_METRES * UNITS;
	*out_z = (gdouble)origin_z + ((gdouble)tile_y + height * 0.5) * TILE_METRES * UNITS;
}

typedef struct {
	gboolean found;
	gdouble  bearing;
	gdouble  shore;       /* metres from the middle to the first water */
	gdouble  deep;        /* metres from the middle to the berth depth */
	gdouble  depth;
} Reach;

/* walks one bearing out to the first water, then on to @berth_depth */
static Reach
walk_bearing(
	LfSeabed *seabed,
	gdouble   x,
	gdouble   z,
	gdouble   bearing,
	gdouble   berth_depth,
	gdouble   quay_reach,
	gdouble   land_search
){
	Reach reach;
	gdouble metres;

	memset(&reach, 0, sizeof(reach));
	reach.bearing = bearing;
	reach.shore = -1.0;
	for (metres = 0.0; metres <= land_search + quay_reach; metres += WALK_STEP) {
		gdouble px;
		gdouble pz;
		gdouble depth;

		walk(x, z, bearing, metres, &px, &pz);
		depth = lf_seabed_get_depth(seabed, px, pz);
		if (reach.shore < 0.0) {
			if (depth > 0.0)
				reach.shore = metres;
			else if (metres > land_search)
				return reach;
			continue;
		}
		if (depth <= 0.0 && metres - reach.shore > WALK_STEP * 2.0) {
			/* back on land: an inlet, start over from here */
			reach.shore = -1.0;
			continue;
		}
		if (metres - reach.shore > quay_reach)
			return reach;
		if (depth >= berth_depth) {
			reach.found = TRUE;
			reach.deep = metres;
			reach.depth = depth;
			return reach;
		}
	}
	return reach;
}

/* from (x, z) along @yaw back towards land: the first dry point (or the start) */
static void
to_land(
	LfSeabed *seabed,
	gdouble   x,
	gdouble   z,
	gdouble   yaw,
	gdouble  *out_x,
	gdouble  *out_z
){
	gdouble metres;

	for (metres = 0.0; metres <= 120.0; metres += WALK_STEP) {
		walk(x, z, yaw, metres, out_x, out_z);
		if (lf_seabed_get_depth(seabed, *out_x, *out_z) <= 0.0)
			return;
	}
	*out_x = x;
	*out_z = z;
}

/* a lighthouse: a dry point beside water, 40 .. 200 m along the shore */
static void
place_lighthouse(
	LfSeabed  *seabed,
	LfHarbour *self
){
	gdouble side;
	gdouble along;

	for (along = 40.0; along <= 200.0; along += 8.0) {
		for (side = -1.0; side <= 1.0; side += 2.0) {
			gdouble yaw;
			gdouble px;
			gdouble pz;
			gdouble seaward_x;
			gdouble seaward_z;

			yaw = self->heading + 90.0 * side;
			walk(self->quay[0], self->quay[1], yaw, along, &px, &pz);
			if (lf_seabed_get_depth(seabed, px, pz) > 0.0)
				continue;
			/* water within 12 m seaward: a point on the coast */
			walk(px, pz, self->heading, 12.0, &seaward_x, &seaward_z);
			if (lf_seabed_get_depth(seabed, seaward_x, seaward_z) <= 0.0)
				continue;
			self->lighthouse[0] = px;
			self->lighthouse[1] = pz;
			return;
		}
	}
	/* no headland: beside the quay's foot */
	walk(self->quay[0], self->quay[1], self->heading + 90.0, 30.0, &self->lighthouse[0], &self->lighthouse[1]);
	to_land(seabed, self->lighthouse[0], self->lighthouse[1], self->heading + 180.0,
	        &self->lighthouse[0], &self->lighthouse[1]);
}

LfHarbour *
lf_harbour_lay_out(
	LfSeabed      *seabed,
	LfShipTable   *table,
	LfMapsFile    *maps,
	LfWorldData   *world_data,
	gint           map_x,
	gint           map_y,
	GError       **error
){
	g_autoptr(GError) find_error = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfHarbour) self = NULL;
	const LfLocationSummary *summary;
	LfCoastKind coast;
	Reach best;
	guint region;
	guint index;
	guint i;
	gdouble middle_x;
	gdouble middle_z;
	gdouble berth_depth;
	gdouble quay_reach;
	gint type;

	g_return_val_if_fail(LF_IS_SEABED(seabed), NULL);
	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), NULL);
	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), NULL);
	g_return_val_if_fail(world_data == NULL || LF_IS_WORLD_DATA(world_data), NULL);

	/* --- the town, through the world-data layer --- */
	if (!lf_maps_file_find_location_at_map_pixel(maps, map_x, map_y, &region, &index, &find_error)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "harbour: no town at %d,%d", map_x, map_y);
		return NULL;
	}
	if (world_data != NULL)
		location = lf_world_data_lookup_location(world_data, region, index);
	if (location == NULL)
		location = lf_maps_file_get_location(maps, region, index, error);
	if (location == NULL)
		return NULL;
	summary = lf_location_get_summary(location);
	type = summary != NULL ? (gint)summary->location_type : (gint)LF_LOCATION_TYPE_NONE;
	coast = lf_seabed_classify_pixel(seabed, map_x, map_y);
	if (!is_town(type) || (coast != LF_COAST_SHORE && coast != LF_COAST_COASTAL_SEA &&
	                       !lf_location_is_port_town(location))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "harbour: %s is not a town on the coast",
		            lf_location_get_name(location));
		return NULL;
	}

	/* --- the quay: the bearing reaching deep water soonest --- */
	town_middle(location, map_x, map_y, &middle_x, &middle_z);
	berth_depth = lf_ship_table_get_berth_depth(table);
	quay_reach = lf_ship_table_get_quay_reach(table);
	memset(&best, 0, sizeof(best));
	for (i = 0; i < BEARINGS; i++) {
		Reach reach;

		reach = walk_bearing(seabed, middle_x, middle_z, (gdouble)i * 360.0 / (gdouble)BEARINGS,
		                     berth_depth, quay_reach,
		                     lf_location_is_port_town(location) ? PORT_SEARCH : LAND_SEARCH);
		if (!reach.found)
			continue;
		/* the shortest quay, then the nearest shore */
		if (!best.found || reach.deep - reach.shore < best.deep - best.shore - 0.5 ||
		    (fabs((reach.deep - reach.shore) - (best.deep - best.shore)) <= 0.5 && reach.shore < best.shore))
			best = reach;
	}
	if (!best.found) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "harbour: no water %.1f m deep within %.0f m of %s's shore", berth_depth, quay_reach,
		            lf_location_get_name(location));
		return NULL;
	}

	self = g_new0(LfHarbour, 1);
	self->ref_count = 1;
	self->id = lf_harbour_make_id(map_x, map_y);
	self->name = g_strdup(lf_location_get_name(location));
	self->map_x = map_x;
	self->map_y = map_y;
	self->region = region;
	self->location = index;
	self->location_type = type;
	self->port_town = lf_location_is_port_town(location);
	self->heading = best.bearing;
	self->depth = best.depth;
	/* the foot a step back on the dry shore, the head past the deep point */
	walk(middle_x, middle_z, best.bearing, MAX(best.shore - WALK_STEP, 0.0), &self->quay[0], &self->quay[1]);
	/* --- the head and its berths: either side, outward from the head;
	 * the quay goes on out while a berth lies too shallow --- */
	self->n_berths = MIN(lf_ship_table_get_berth_count(table, type), (guint)LF_HARBOUR_MAX_BERTHS);
	{
		gdouble extra;

		for (extra = 0.0; extra <= HEAD_EXTENSION; extra += WALK_STEP) {
			walk(middle_x, middle_z, best.bearing, best.deep + BERTH_OUT * 0.5 + extra, &self->quay[2],
			     &self->quay[3]);
			self->depth = lf_seabed_get_depth(seabed, self->quay[2], self->quay[3]);
			for (i = 0; i < self->n_berths; i++) {
				gdouble side;
				gdouble out;
				gdouble bx;
				gdouble bz;

				side = (i % 2u == 0u) ? 1.0 : -1.0;
				out = (gdouble)(i / 2u) * BERTH_SPACING;
				walk(self->quay[2], self->quay[3], best.bearing, out, &bx, &bz);
				walk(bx, bz, best.bearing + 90.0 * side, BERTH_OUT + 2.0, &self->berths[i * 3],
				     &self->berths[i * 3 + 1]);
				self->berths[i * 3 + 2] = best.bearing;
				self->depth = MIN(self->depth,
				                  lf_seabed_get_depth(seabed, self->berths[i * 3], self->berths[i * 3 + 1]));
			}
			if (self->depth >= berth_depth - BERTH_SLACK)
				break;
		}
	}
	if (self->depth < berth_depth - BERTH_SLACK) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "harbour: the berths of %s stay too shallow (%.1f m)",
		            lf_location_get_name(location), self->depth);
		return NULL;
	}

	/* --- the shipyard and the crew hall at the foot, on land --- */
	{
		gdouble x;
		gdouble z;

		walk(self->quay[0], self->quay[1], best.bearing + 90.0, POST_SIDE, &x, &z);
		walk(x, z, best.bearing + 180.0, POST_BACK, &x, &z);
		to_land(seabed, x, z, best.bearing + 180.0, &self->shipyard[0], &self->shipyard[1]);
		walk(self->quay[0], self->quay[1], best.bearing - 90.0, POST_SIDE, &x, &z);
		walk(x, z, best.bearing + 180.0, POST_BACK, &x, &z);
		to_land(seabed, x, z, best.bearing + 180.0, &self->crew_hall[0], &self->crew_hall[1]);
	}
	place_lighthouse(seabed, self);
	return g_steal_pointer(&self);
}

gboolean
lf_harbour_get_place(
	const LfHarbour *self,
	LfHarbourPlace   place,
	guint            index,
	gdouble         *world_x,
	gdouble         *world_z,
	gdouble         *heading
){
	gdouble x;
	gdouble z;
	gdouble yaw;

	g_return_val_if_fail(self != NULL, FALSE);

	yaw = self->heading;
	switch (place) {
	case LF_HARBOUR_PLACE_QUAY:
		x = self->quay[0];
		z = self->quay[1];
		break;
	case LF_HARBOUR_PLACE_BERTH:
		if (index >= self->n_berths)
			return FALSE;
		x = self->berths[index * 3];
		z = self->berths[index * 3 + 1];
		yaw = self->berths[index * 3 + 2];
		break;
	case LF_HARBOUR_PLACE_SHIPYARD:
		x = self->shipyard[0];
		z = self->shipyard[1];
		break;
	case LF_HARBOUR_PLACE_CREW_HALL:
		x = self->crew_hall[0];
		z = self->crew_hall[1];
		break;
	case LF_HARBOUR_PLACE_LIGHTHOUSE:
		x = self->lighthouse[0];
		z = self->lighthouse[1];
		break;
	default:
		return FALSE;
	}
	if (world_x != NULL)
		*world_x = x;
	if (world_z != NULL)
		*world_z = z;
	if (heading != NULL)
		*heading = yaw;
	return TRUE;
}

gboolean
lf_harbour_find_place(
	const LfHarbour *self,
	gdouble          world_x,
	gdouble          world_z,
	gdouble          reach,
	LfHarbourPlace  *out_place,
	guint           *out_index
){
	static const LfHarbourPlace places[] = {
		LF_HARBOUR_PLACE_QUAY, LF_HARBOUR_PLACE_SHIPYARD, LF_HARBOUR_PLACE_CREW_HALL, LF_HARBOUR_PLACE_LIGHTHOUSE
	};
	gdouble best;
	gboolean found;
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);

	best = reach * UNITS;
	found = FALSE;
	for (i = 0; i < G_N_ELEMENTS(places) + self->n_berths; i++) {
		LfHarbourPlace place;
		guint index;
		gdouble x;
		gdouble z;
		gdouble d;

		place = i < G_N_ELEMENTS(places) ? places[i] : LF_HARBOUR_PLACE_BERTH;
		index = i < G_N_ELEMENTS(places) ? 0u : i - (guint)G_N_ELEMENTS(places);
		if (!lf_harbour_get_place(self, place, index, &x, &z, NULL))
			continue;
		d = hypot(x - world_x, z - world_z);
		if (d <= best) {
			best = d;
			found = TRUE;
			if (out_place != NULL)
				*out_place = place;
			if (out_index != NULL)
				*out_index = index;
		}
	}
	return found;
}

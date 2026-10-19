/*
 * lf-journey.c - real-time travel: accelerated journeys, the road autopilot,
 * inns and camps, discovery on approach
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Re-derived from Travel Options (MIT License, Copyright (C) 2020
 * Hazelnut; PlayerAutoPilot.cs Copyright (C) 2019 Jedidia) by way of
 * Daggerfall Online's port (MIT License, Copyright (c) 2026 Lattymoy).
 * The departures from the mod are named where they stand; see
 * docs/travel/realtime.org.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"
#include "travel/lf-portal-stone-private.h"
#include "entity/lf-progression-private.h"

#include <math.h>
#include <string.h>

#define JOURNEY_DATA_KEY  "lf-journey"
#define JOURNEY_OWNER     "journey"
#define STATE_TYPE        "a{sv}"

/* Daggerfall units per metre (LF_WORLD_SCALE is metres per unit) */
#define UNITS_PER_METRE   (1.0 / (gdouble)LF_WORLD_SCALE)

/* gaps (G10): the longest step (metres) of a swept accelerated journey */
#define JOURNEY_SWEEP_STEP (2.0)
/* one longitude / latitude unit in world units (32768 / 128) */
#define LONLAT_UNIT       (256.0)
/* the autopilot's reach of a pixel centre, metres */
#define AUTOPILOT_REACH   (6.0)
/* the travel view's spot is reached within this, metres */
#define POINT_REACH       (2.0)
/* twice a second, the discovery check */
#define DISCOVER_PERIOD   (0.5)
/* a rest at most once in this many game seconds */
#define REST_INTERVAL     (12.0 * 3600.0)
/* the longest road the autopilot follows, map pixels */
#define FOLLOW_LIMIT      (400)

G_DEFINE_ENUM_TYPE(LfJourneyMode, lf_journey_mode,
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_MODE_WALK, "walk"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_MODE_RIDE, "ride"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_MODE_CARRIAGE, "carriage"))

G_DEFINE_ENUM_TYPE(LfJourneyState, lf_journey_state,
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STATE_IDLE, "idle"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STATE_TRAVELLING, "travelling"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STATE_STOPPED, "stopped"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STATE_ARRIVED, "arrived"))

G_DEFINE_ENUM_TYPE(LfJourneyStop, lf_journey_stop,
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STOP_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STOP_ARRIVED, "arrived"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STOP_CANCELLED, "cancelled"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STOP_INPUT, "input"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STOP_ENCOUNTER, "encounter"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STOP_HEALTH, "health"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STOP_PLACE, "place"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STOP_AMBUSH, "ambush"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STOP_BLOCKED, "blocked"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STOP_DEATH, "death"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STOP_JUNCTION, "junction"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_STOP_LOADED, "loaded"))

G_DEFINE_ENUM_TYPE(LfJourneyRest, lf_journey_rest,
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_REST_INN, "inn"),
	G_DEFINE_ENUM_VALUE(LF_JOURNEY_REST_CAMP, "camp"))

/* one location of the map, indexed by its pixel */
typedef struct {
	gchar          *name;
	LfLocationType  type;
	gint            x;
	gint            y;
	gdouble         world_x;   /* its longitude / latitude, world units */
	gdouble         world_z;
} Place;

struct _LfJourney {
	GObject         parent_instance;

	LfSession      *session;        /* weak */
	LfHookBus      *hooks;
	gchar          *owner;
	gulong          tick_id;
	gulong          input_id;
	gulong          new_game_id;
	LfRoadNetwork  *roads;

	/* the map's places, built on first use */
	GHashTable     *places;         /* pixel id -> Place */

	/* the journey */
	LfJourneyState  state;
	LfJourneyStop   stop;
	gchar          *stop_place;
	LfJourneyMode   mode;
	gboolean        accelerated;
	LfRoadRoute    *route;
	guint           next;
	gchar          *destination;
	gint            dest_x;
	gint            dest_y;
	gboolean        has_point;
	gdouble         point_x;        /* world units */
	gdouble         point_z;
	gdouble         travelled;      /* game seconds */
	gdouble         rested;
	gdouble         distance;       /* metres */
	guint           inn_nights;
	guint           camp_nights;
	guint64         last_rest;      /* game seconds since year 0 */
	gdouble         rate;
	gboolean        holding;
	gboolean        on_road;
	gint            pixel_x;        /* the pixel the traveller is in */
	gint            pixel_y;
	gdouble         stuck_time;
	gdouble         stuck_from[2];
	GHashTable     *passed;         /* pixel ids that stopped it once */
	GHashTable     *foes;           /* LfEntity* met (refs) */

	/* discovery on approach */
	gdouble         discover_timer;
	GHashTable     *discovered;     /* pixel ids */
};

enum {
	SIGNAL_STARTED,
	SIGNAL_STOPPED,
	SIGNAL_RESTED,
	SIGNAL_DISCOVERED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfJourney, lf_journey, G_TYPE_OBJECT)

static void
place_free(gpointer data)
{
	Place *p;

	p = (Place *)data;
	g_free(p->name);
	g_free(p);
}

static void
lf_journey_dispose(GObject *object)
{
	LfJourney *self;

	self = LF_JOURNEY(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->roads);
	if (self->foes != NULL)
		g_hash_table_remove_all(self->foes);
	G_OBJECT_CLASS(lf_journey_parent_class)->dispose(object);
}

static void
lf_journey_finalize(GObject *object)
{
	LfJourney *self;

	self = LF_JOURNEY(object);
	g_free(self->owner);
	g_free(self->stop_place);
	g_free(self->destination);
	g_clear_pointer(&self->route, lf_road_route_unref);
	g_clear_pointer(&self->places, g_hash_table_unref);
	g_hash_table_unref(self->passed);
	g_hash_table_unref(self->foes);
	g_hash_table_unref(self->discovered);
	G_OBJECT_CLASS(lf_journey_parent_class)->finalize(object);
}

static void
lf_journey_class_init(LfJourneyClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_journey_dispose;
	object_class->finalize = lf_journey_finalize;

	signals[SIGNAL_STARTED] = g_signal_new("started", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	signals[SIGNAL_STOPPED] = g_signal_new("stopped", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 1,
	                                       LF_TYPE_JOURNEY_STOP);
	signals[SIGNAL_RESTED] = g_signal_new("rested", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                      0, NULL, NULL, NULL, G_TYPE_NONE, 2,
	                                      LF_TYPE_JOURNEY_REST, G_TYPE_DOUBLE);
	signals[SIGNAL_DISCOVERED] = g_signal_new("discovered", G_TYPE_FROM_CLASS(klass),
	                                          G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                          G_TYPE_NONE, 3, G_TYPE_STRING, G_TYPE_INT, G_TYPE_INT);
}

static void
lf_journey_init(LfJourney *self)
{
	self->passed = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->foes = g_hash_table_new_full(g_direct_hash, g_direct_equal, g_object_unref, NULL);
	self->discovered = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->pixel_x = -1;
	self->pixel_y = -1;
}

/* =========================================================================
 * Small helpers
 * ========================================================================= */

static gpointer
pixel_key(
	gint x,
	gint y
){
	return GINT_TO_POINTER(lf_map_coords_get_map_pixel_id(x, y) + 1);
}

static LfWorld *
world_of(LfJourney *self)
{
	return self->session != NULL ? lf_session_get_world(self->session) : NULL;
}

/* the exterior's overworld, NULL elsewhere */
static LfOverworld *
overworld_of(LfJourney *self)
{
	LfWorld *world;

	world = world_of(self);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR)
		return NULL;
	return lf_world_get_overworld(world);
}

static gboolean
config_bool(
	LfJourney   *self,
	const gchar *name
){
	gboolean value;

	value = FALSE;
	if (self->session != NULL)
		g_object_get(lf_session_get_config(self->session), name, &value, NULL);
	return value;
}

static gdouble
config_double(
	LfJourney   *self,
	const gchar *name
){
	gdouble value;

	value = 0.0;
	if (self->session != NULL)
		g_object_get(lf_session_get_config(self->session), name, &value, NULL);
	return value;
}

/* the player's Daggerfall world position */
static gboolean
player_world(
	LfJourney *self,
	gdouble   *wx,
	gdouble   *wz
){
	LfOverworld *ov;
	gfloat feet[3];

	ov = overworld_of(self);
	if (ov == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	lf_streaming_plan_engine_to_world(lf_overworld_get_streaming_plan(ov), feet, wx, wz);
	return TRUE;
}

/* the world position of a map pixel's centre */
static void
pixel_centre(
	gint     x,
	gint     y,
	gdouble *wx,
	gdouble *wz
){
	*wx = (gdouble)x * (gdouble)LF_WORLD_MAP_TERRAIN_DIM + (gdouble)LF_WORLD_MAP_TERRAIN_DIM / 2.0;
	*wz = (gdouble)(LF_MAP_PIXEL_HEIGHT - 1 - y) * (gdouble)LF_WORLD_MAP_TERRAIN_DIM +
	      (gdouble)LF_WORLD_MAP_TERRAIN_DIM / 2.0;
}

/* the map pixel of a world position */
static void
world_pixel(
	gdouble  wx,
	gdouble  wz,
	gint    *x,
	gint    *y
){
	*x = CLAMP((gint)floor(wx / (gdouble)LF_WORLD_MAP_TERRAIN_DIM), 0, LF_MAP_PIXEL_WIDTH - 1);
	*y = CLAMP(LF_MAP_PIXEL_HEIGHT - 1 - (gint)floor(wz / (gdouble)LF_WORLD_MAP_TERRAIN_DIM), 0,
	           LF_MAP_PIXEL_HEIGHT - 1);
}

static void
post(
	LfJourney   *self,
	const gchar *text
){
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

static LfEntity *
player_entity(LfJourney *self)
{
	return self->session != NULL && lf_session_get_player(self->session) != NULL
	       ? LF_ENTITY(lf_session_get_player(self->session)) : NULL;
}

/* =========================================================================
 * The places of the map
 * ========================================================================= */

static gboolean
is_dungeon_type(LfLocationType type)
{
	return type == LF_LOCATION_TYPE_DUNGEON_LABYRINTH || type == LF_LOCATION_TYPE_DUNGEON_KEEP ||
	       type == LF_LOCATION_TYPE_DUNGEON_RUIN || type == LF_LOCATION_TYPE_GRAVEYARD;
}

static gboolean
is_inn_type(LfLocationType type)
{
	return type == LF_LOCATION_TYPE_TOWN_CITY || type == LF_LOCATION_TYPE_TOWN_HAMLET ||
	       type == LF_LOCATION_TYPE_TOWN_VILLAGE || type == LF_LOCATION_TYPE_TAVERN;
}

static GHashTable *
places_of(LfJourney *self)
{
	LfWorld *world;
	LfMapsFile *maps;
	guint r;

	if (self->places != NULL)
		return self->places;
	self->places = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, place_free);
	world = world_of(self);
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (maps == NULL)
		return self->places;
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
			Place *p;
			gpointer key;

			key = pixel_key(list[i].map_pixel_x, list[i].map_pixel_y);
			if (g_hash_table_contains(self->places, key))
				continue;
			p = g_new0(Place, 1);
			p->name = g_strdup(list[i].name);
			p->type = list[i].location_type;
			p->x = list[i].map_pixel_x;
			p->y = list[i].map_pixel_y;
			p->world_x = (gdouble)list[i].longitude * LONLAT_UNIT;
			p->world_z = (gdouble)list[i].latitude * LONLAT_UNIT;
			g_hash_table_insert(self->places, key, p);
		}
	}
	return self->places;
}

static Place *
place_at(
	LfJourney *self,
	gint       x,
	gint       y
){
	return (Place *)g_hash_table_lookup(places_of(self), pixel_key(x, y));
}

/* =========================================================================
 * Discovery on approach
 * ========================================================================= */

guint
lf_journey_discover_nearby(LfJourney *self)
{
	LfTravel *travel;
	gdouble wx;
	gdouble wz;
	gdouble radius;
	gint reach;
	gint px;
	gint py;
	gint x;
	gint y;
	guint found;

	g_return_val_if_fail(LF_IS_JOURNEY(self), 0);

	travel = self->session != NULL ? lf_session_get_travel(self->session) : NULL;
	if (travel == NULL)
		return 0;
	/* G7: inside a dungeon or a building (no overworld: the quick start in
	 * Privateer's Hold) the player stands at the location itself, so the
	 * dungeons near it are found from where it lies on the map */
	if (!player_world(self, &wx, &wz)) {
		Place *inside;

		if (lf_session_get_world(self->session) == NULL ||
		    !lf_world_get_map_pixel(lf_session_get_world(self->session), &px, &py))
			return 0;
		inside = place_at(self, px, py);
		if (inside == NULL)
			return 0;
		wx = inside->world_x;
		wz = inside->world_z;
	}
	radius = config_double(self, "travel-discovery-radius") * UNITS_PER_METRE;
	reach = (gint)ceil(radius / (gdouble)LF_WORLD_MAP_TERRAIN_DIM) + 1;
	world_pixel(wx, wz, &px, &py);
	found = 0;
	for (y = py - reach; y <= py + reach; y++) {
		for (x = px - reach; x <= px + reach; x++) {
			Place *p;

			if (x < 0 || y < 0 || x >= LF_MAP_PIXEL_WIDTH || y >= LF_MAP_PIXEL_HEIGHT)
				continue;
			p = place_at(self, x, y);
			if (p == NULL || !is_dungeon_type(p->type) ||
			    g_hash_table_contains(self->discovered, pixel_key(x, y)) ||
			    hypot(p->world_x - wx, p->world_z - wz) > radius)
				continue;
			g_hash_table_add(self->discovered, pixel_key(x, y));
			lf_travel_discover(travel, x, y);
			found++;
			{
				g_autofree gchar *text = NULL;

				text = g_strdup_printf("You have discovered %s.", p->name);
				post(self, text);
			}
			g_signal_emit(self, signals[SIGNAL_DISCOVERED], 0, p->name, x, y);
		}
	}
	return found;
}

guint
lf_journey_get_discovered_count(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), 0);
	return g_hash_table_size(self->discovered);
}

/* =========================================================================
 * Laws
 * ========================================================================= */

gint
lf_journey_avoid_chance(
	gint luck,
	gint stealth
){
	/* TravelOptionsMod :1199-1213: the readme says "- 20", the code 50 */
	return CLAMP(luck + stealth - 50, 0, LF_JOURNEY_MAX_AVOID);
}

gdouble
lf_journey_road_rate(
	gdouble  max_rate,
	gboolean on_road,
	gboolean threat
){
	gdouble rate;

	max_rate = CLAMP(max_rate, 1.0, 100.0);
	rate = on_road ? max_rate : MAX(1.0, max_rate * LF_JOURNEY_OPEN_SHARE);
	if (threat)
		rate = MIN(rate, LF_JOURNEY_THREAT_RATE);
	return rate;
}

gdouble
lf_journey_get_speed(
	LfJourney     *self,
	LfJourneyMode  mode
){
	LfPlayerMotor *motor;
	LfTransport *transport;

	g_return_val_if_fail(LF_IS_JOURNEY(self), 0.0);

	motor = self->session != NULL ? lf_session_get_player_motor(self->session) : NULL;
	transport = self->session != NULL ? lf_transport_get_for_session(self->session) : NULL;
	switch (mode) {
	case LF_JOURNEY_MODE_RIDE:
		/* M10 (U10.5): the steed the player rides (or owns) sets the pace,
		 * its care and the wagon's load included (U10.3's
		 * lf_transport_get_ride_speed()); without one the classic horse */
		if (transport != NULL) {
			LfTransportMode ride;

			ride = lf_transport_get_mode(transport);
			if (ride != LF_TRANSPORT_MODE_HORSE && ride != LF_TRANSPORT_MODE_CART)
				ride = lf_transport_has_horse(transport) ? LF_TRANSPORT_MODE_HORSE :
				       lf_transport_has_cart(transport) ? LF_TRANSPORT_MODE_CART : LF_TRANSPORT_MODE_FOOT;
			if (ride == LF_TRANSPORT_MODE_HORSE || ride == LF_TRANSPORT_MODE_CART)
				return (gdouble)lf_transport_get_ride_speed(transport, ride);
		}
		return ((gdouble)(motor != NULL ? lf_player_motor_get_speed_attribute(motor)
		                                : LF_PLAYER_MOTOR_DEFAULT_SPEED_ATTRIBUTE) +
		        LF_JOURNEY_RIDE_BASE) / 39.5;
	case LF_JOURNEY_MODE_CARRIAGE:
		return LF_JOURNEY_CARRIAGE_SPEED;
	case LF_JOURNEY_MODE_WALK:
	default:
		if (motor != NULL && lf_player_motor_get_ride_base(motor) <= 0.0f)
			return (gdouble)lf_player_motor_get_speed(motor, LF_MOTOR_STATE_WALK);
		return ((gdouble)(motor != NULL ? lf_player_motor_get_speed_attribute(motor)
		                                : LF_PLAYER_MOTOR_DEFAULT_SPEED_ATTRIBUTE) + 150.0) / 39.5;
	}
}

/* =========================================================================
 * Starting and stopping
 * ========================================================================= */

static void
emit_started(LfJourney *self)
{
	g_autoptr(LfHookEvent) event = NULL;
	gint fx;
	gint fy;

	g_signal_emit(self, signals[SIGNAL_STARTED], 0);
	if (self->hooks == NULL || self->route == NULL)
		return;
	lf_road_route_get_point(self->route, 0, &fx, &fy);
	event = lf_hook_event_new(LF_HOOK_TRAVEL_STARTED);
	lf_hook_event_set_string(event, "mode", lf_enum_to_nick(LF_TYPE_JOURNEY_MODE, (gint)self->mode));
	lf_hook_event_set_boolean(event, "accelerated", self->accelerated);
	lf_hook_event_set_string(event, "destination", self->destination != NULL ? self->destination : "");
	lf_hook_event_set_int(event, "map-x", self->dest_x);
	lf_hook_event_set_int(event, "map-y", self->dest_y);
	lf_hook_event_set_int(event, "from-x", fx);
	lf_hook_event_set_int(event, "from-y", fy);
	lf_hook_event_set_int(event, "pixels", (gint64)lf_road_route_get_length(self->route));
	lf_hook_event_set_double(event, "road-share", lf_road_route_get_road_share(self->route));
	lf_hook_bus_emit(self->hooks, event);
}

/* the traveller stands still: the motor gets no intent */
static void
release_input(LfJourney *self)
{
	if (self->session != NULL)
		lf_session_set_player_input(self->session, NULL);
}

static void
stop(
	LfJourney     *self,
	LfJourneyStop  reason,
	const gchar   *place
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->state != LF_JOURNEY_STATE_TRAVELLING)
		return;
	self->state = reason == LF_JOURNEY_STOP_ARRIVED || reason == LF_JOURNEY_STOP_JUNCTION
	              ? LF_JOURNEY_STATE_ARRIVED : LF_JOURNEY_STATE_STOPPED;
	self->stop = reason;
	g_free(self->stop_place);
	self->stop_place = g_strdup(place);
	self->rate = 0.0;
	self->holding = FALSE;
	release_input(self);
	g_signal_emit(self, signals[SIGNAL_STOPPED], 0, (gint)reason);
	if (self->hooks == NULL)
		return;
	event = lf_hook_event_new(LF_HOOK_TRAVEL_STOPPED);
	lf_hook_event_set_string(event, "reason", lf_enum_to_nick(LF_TYPE_JOURNEY_STOP, (gint)reason));
	lf_hook_event_set_string(event, "mode", lf_enum_to_nick(LF_TYPE_JOURNEY_MODE, (gint)self->mode));
	lf_hook_event_set_int(event, "map-x", self->pixel_x);
	lf_hook_event_set_int(event, "map-y", self->pixel_y);
	lf_hook_event_set_double(event, "travelled", self->travelled);
	lf_hook_event_set_double(event, "rested", self->rested);
	lf_hook_event_set_string(event, "place", place != NULL ? place : "");
	lf_hook_bus_emit(self->hooks, event);
}

/* the refusals every start and resume asks */
static gboolean
check_can_go(
	LfJourney  *self,
	GError    **error
){
	if (self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "journey: no session");
		return FALSE;
	}
	if (lf_session_is_player_dead(self->session)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "journey: the dead do not travel");
		return FALSE;
	}
	if (overworld_of(self) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "journey: you can only travel outside");
		return FALSE;
	}
	return TRUE;
}

/* the player's current pixel */
static gboolean
player_pixel(
	LfJourney *self,
	gint      *x,
	gint      *y
){
	gdouble wx;
	gdouble wz;

	if (!player_world(self, &wx, &wz))
		return FALSE;
	world_pixel(wx, wz, x, y);
	return TRUE;
}

gboolean
lf_journey_start(
	LfJourney     *self,
	LfRoadRoute   *route,
	LfJourneyMode  mode,
	gboolean       accelerated,
	const gchar   *destination,
	GError       **error
){
	gint lx;
	gint ly;

	g_return_val_if_fail(LF_IS_JOURNEY(self), FALSE);
	g_return_val_if_fail(route != NULL, FALSE);

	if (!check_can_go(self, error))
		return FALSE;
	if (lf_progression_enemy_near(self->session, LF_TRAVEL_ENEMY_RANGE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "journey: you cannot travel with enemies nearby");
		return FALSE;
	}
	if (self->state == LF_JOURNEY_STATE_TRAVELLING)
		stop(self, LF_JOURNEY_STOP_CANCELLED, NULL);

	g_clear_pointer(&self->route, lf_road_route_unref);
	self->route = lf_road_route_ref(route);
	self->next = lf_road_route_get_length(route) > 1 ? 1 : 0;
	self->mode = mode;
	self->accelerated = accelerated;
	g_free(self->destination);
	self->destination = g_strdup(destination);
	lf_road_route_get_point(route, lf_road_route_get_length(route) - 1, &lx, &ly);
	self->dest_x = lx;
	self->dest_y = ly;
	self->has_point = FALSE;
	self->travelled = 0.0;
	self->rested = 0.0;
	self->distance = 0.0;
	self->inn_nights = 0;
	self->camp_nights = 0;
	self->stop = LF_JOURNEY_STOP_NONE;
	g_clear_pointer(&self->stop_place, g_free);
	g_hash_table_remove_all(self->passed);
	g_hash_table_remove_all(self->foes);
	self->stuck_time = 0.0;
	(void)player_pixel(self, &self->pixel_x, &self->pixel_y);
	/* the start's own place never stops the journey */
	if (self->pixel_x >= 0)
		g_hash_table_add(self->passed, pixel_key(self->pixel_x, self->pixel_y));
	self->state = LF_JOURNEY_STATE_TRAVELLING;
	emit_started(self);
	return TRUE;
}

/* the route from the player's pixel to (x, y) */
static LfRoadRoute *
plan_route(
	LfJourney  *self,
	gint        x,
	gint        y,
	GError    **error
){
	LfRoadNetwork *roads;
	gint px;
	gint py;

	if (!check_can_go(self, error))
		return NULL;
	roads = lf_journey_ensure_roads(self, error);
	if (roads == NULL)
		return NULL;
	if (!player_pixel(self, &px, &py)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "journey: you can only travel outside");
		return NULL;
	}
	return lf_road_network_find_route(roads, px, py, x, y, error);
}

gboolean
lf_journey_travel_to(
	LfJourney     *self,
	gint           map_x,
	gint           map_y,
	LfJourneyMode  mode,
	GError       **error
){
	g_autoptr(LfRoadRoute) route = NULL;
	Place *p;

	g_return_val_if_fail(LF_IS_JOURNEY(self), FALSE);

	route = plan_route(self, map_x, map_y, error);
	if (route == NULL)
		return FALSE;
	p = place_at(self, map_x, map_y);
	return lf_journey_start(self, route, mode, TRUE, p != NULL ? p->name : NULL, error);
}

gboolean
lf_journey_travel_to_location(
	LfJourney     *self,
	const gchar   *region_name,
	const gchar   *location_name,
	LfJourneyMode  mode,
	GError       **error
){
	GHashTableIter iter;
	gpointer value;
	LfMapsFile *maps;
	gint region_index;

	g_return_val_if_fail(LF_IS_JOURNEY(self), FALSE);
	g_return_val_if_fail(location_name != NULL, FALSE);

	maps = world_of(self) != NULL ? lf_world_get_maps(world_of(self)) : NULL;
	region_index = -1;
	if (region_name != NULL && maps != NULL)
		region_index = lf_maps_file_get_region_index(region_name);
	g_hash_table_iter_init(&iter, places_of(self));
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Place *p;

		p = (Place *)value;
		if (g_ascii_strcasecmp(p->name, location_name) != 0)
			continue;
		if (region_index >= 0 && maps != NULL &&
		    lf_maps_file_get_region_for_map_pixel(maps, p->x, p->y) != region_index)
			continue;
		return lf_journey_travel_to(self, p->x, p->y, mode, error);
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "journey: no location \"%s\"", location_name);
	return FALSE;
}

gboolean
lf_journey_travel_to_point(
	LfJourney     *self,
	gdouble        world_x,
	gdouble        world_z,
	LfJourneyMode  mode,
	GError       **error
){
	g_autoptr(LfRoadRoute) route = NULL;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_JOURNEY(self), FALSE);

	world_pixel(world_x, world_z, &x, &y);
	route = plan_route(self, x, y, error);
	if (route == NULL)
		return FALSE;
	if (!lf_journey_start(self, route, mode, TRUE, NULL, error))
		return FALSE;
	self->has_point = TRUE;
	self->point_x = world_x;
	self->point_z = world_z;
	return TRUE;
}

/* the compass index nearest the engine yaw (0 = +Z south, 90 = +X east) */
static gint
yaw_dir(gdouble yaw)
{
	static const gint dx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
	static const gint dy[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
	gdouble fx;
	gdouble fy;
	gdouble best;
	gint pick;
	gint k;

	fx = sin(yaw * G_PI / 180.0);
	fy = cos(yaw * G_PI / 180.0);
	best = -G_MAXDOUBLE;
	pick = 0;
	for (k = 0; k < 8; k++) {
		gdouble dot;

		dot = ((gdouble)dx[k] * fx + (gdouble)dy[k] * fy) / hypot((gdouble)dx[k], (gdouble)dy[k]);
		if (dot > best) {
			best = dot;
			pick = k;
		}
	}
	return pick;
}

static gint
popcount8(guint8 v)
{
	gint n;

	for (n = 0; v != 0; v &= (guint8)(v - 1))
		n++;
	return n;
}

gboolean
lf_journey_follow_road(
	LfJourney  *self,
	GError    **error
){
	static const gint dx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
	static const gint dy[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
	g_autoptr(GArray) xs = NULL;
	g_autoptr(GArray) ys = NULL;
	g_autoptr(GArray) kinds = NULL;
	g_autoptr(LfRoadRoute) route = NULL;
	LfRoadNetwork *roads;
	LfTransport *transport;
	LfRoadKind kind;
	gfloat yaw;
	gint px;
	gint py;
	gint sx;
	gint sy;
	gint heading;
	gint cx;
	gint cy;
	gint steps;

	g_return_val_if_fail(LF_IS_JOURNEY(self), FALSE);

	if (!check_can_go(self, error))
		return FALSE;
	roads = lf_journey_ensure_roads(self, error);
	if (roads == NULL)
		return FALSE;
	if (!player_pixel(self, &px, &py))
		return FALSE;
	if (!lf_road_network_find_nearest(roads, px, py, 1, LF_ROAD_KIND_TRACK, &sx, &sy)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "journey: there is no road here");
		return FALSE;
	}
	lf_session_get_player_look(self->session, &yaw, NULL);
	heading = yaw_dir((gdouble)yaw);

	/* walk the bits: carry on straight, or the bend nearest the heading;
	 * stop at a junction (more than two ways) or the road's end */
	xs = g_array_new(FALSE, FALSE, sizeof(gint));
	ys = g_array_new(FALSE, FALSE, sizeof(gint));
	kinds = g_array_new(FALSE, FALSE, sizeof(LfRoadKind));
	if (sx != px || sy != py) {
		kind = LF_ROAD_KIND_NONE;
		g_array_append_val(xs, px);
		g_array_append_val(ys, py);
		g_array_append_val(kinds, kind);
	}
	cx = sx;
	cy = sy;
	kind = lf_road_network_get_kind(roads, cx, cy);
	g_array_append_val(xs, cx);
	g_array_append_val(ys, cy);
	g_array_append_val(kinds, kind);
	for (steps = 0; steps < FOLLOW_LIMIT; steps++) {
		guint8 mask;
		gint best;
		gint best_turn;
		gint k;

		mask = (guint8)(lf_road_network_get_mask(roads, cx, cy, LF_ROAD_KIND_ROAD) |
		                lf_road_network_get_mask(roads, cx, cy, LF_ROAD_KIND_TRACK));
		if (steps > 0 && popcount8(mask) > 2)
			break;
		best = -1;
		best_turn = 9;
		for (k = 0; k < 8; k++) {
			gint bit;
			gint turn;

			bit = 1 << (7 - k);   /* N 128 .. NW 1 */
			if ((mask & bit) == 0 || (steps > 0 && k == (heading + 4) % 8))
				continue;
			turn = MIN((k - heading + 8) % 8, (heading - k + 8) % 8);
			if (turn < best_turn) {
				best_turn = turn;
				best = k;
			}
		}
		/* the first step goes the way the player faces, never behind */
		if (best < 0 || (steps == 0 && best_turn > 1))
			break;
		kind = (lf_road_network_get_mask(roads, cx, cy, LF_ROAD_KIND_ROAD) & (1 << (7 - best))) != 0
		       ? LF_ROAD_KIND_ROAD : LF_ROAD_KIND_TRACK;
		heading = best;
		cx += dx[best];
		cy += dy[best];
		g_array_append_val(xs, cx);
		g_array_append_val(ys, cy);
		g_array_append_val(kinds, kind);
	}
	if (xs->len < 2) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "journey: no road leads the way you are facing");
		return FALSE;
	}
	route = lf_road_route_new((const gint *)xs->data, (const gint *)ys->data,
	                          (const LfRoadKind *)kinds->data, xs->len);
	if (route == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "journey: the road is broken");
		return FALSE;
	}
	/* lf_journey_start() heads for the second point: from where the
	 * player stands straight to the next pixel's centre, on the road */
	/* M10 (U10.5): on a horse or cart the autopilot rides */
	transport = self->session != NULL ? lf_transport_get_for_session(self->session) : NULL;
	return lf_journey_start(self, route,
	                        transport != NULL && lf_transport_is_riding(transport) ? LF_JOURNEY_MODE_RIDE
	                                                                               : LF_JOURNEY_MODE_WALK,
	                        FALSE, NULL, error);
}

void
lf_journey_cancel(
	LfJourney     *self,
	LfJourneyStop  reason
){
	g_return_if_fail(LF_IS_JOURNEY(self));

	if (self->state == LF_JOURNEY_STATE_TRAVELLING) {
		stop(self, reason, NULL);
		return;
	}
	self->state = LF_JOURNEY_STATE_IDLE;
}

gboolean
lf_journey_resume(
	LfJourney  *self,
	GError    **error
){
	g_return_val_if_fail(LF_IS_JOURNEY(self), FALSE);

	if (self->state != LF_JOURNEY_STATE_STOPPED || self->route == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "journey: nothing to resume");
		return FALSE;
	}
	if (!check_can_go(self, error))
		return FALSE;
	/* every foe in sight now is one already met */
	if (self->session != NULL && lf_session_get_entities(self->session) != NULL) {
		LfEntityManager *entities;
		guint i;

		entities = lf_session_get_entities(self->session);
		for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
			LfEntity *e;

			e = lf_entity_manager_get_entity(entities, i);
			if (e != NULL && LF_IS_ENEMY(e) && !g_hash_table_contains(self->foes, e))
				g_hash_table_add(self->foes, g_object_ref(e));
		}
	}
	(void)player_pixel(self, &self->pixel_x, &self->pixel_y);
	if (self->pixel_x >= 0)
		g_hash_table_add(self->passed, pixel_key(self->pixel_x, self->pixel_y));
	self->stop = LF_JOURNEY_STOP_NONE;
	self->state = LF_JOURNEY_STATE_TRAVELLING;
	self->stuck_time = 0.0;
	emit_started(self);
	return TRUE;
}

/* =========================================================================
 * The tick
 * ========================================================================= */

/*
 * weigh_foes:
 * The nearest hostile foe not met before: within the encounter range it
 * stops the journey unless the avoid roll slips past (then it is met);
 * within the threat range it slows it.  Returns TRUE when it stopped.
 */
static gboolean
weigh_foes(
	LfJourney *self,
	gboolean  *out_threat
){
	LfEntityManager *entities;
	LfEntity *player;
	LfEntity *nearest;
	gdouble best;
	gfloat feet[3];
	guint i;

	*out_threat = FALSE;
	entities = lf_session_get_entities(self->session);
	player = player_entity(self);
	if (entities == NULL || player == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	nearest = NULL;
	best = G_MAXDOUBLE;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *e;
		gfloat at[3];
		gdouble d;

		e = lf_entity_manager_get_entity(entities, i);
		if (e == NULL || !LF_IS_ENEMY(e) || lf_entity_is_dead(e) || !lf_enemy_is_hostile(LF_ENEMY(e)))
			continue;
		lf_entity_get_position(e, at);
		d = sqrt((gdouble)((at[0] - feet[0]) * (at[0] - feet[0]) + (at[1] - feet[1]) * (at[1] - feet[1]) +
		                   (at[2] - feet[2]) * (at[2] - feet[2])));
		if (d <= LF_JOURNEY_THREAT_RANGE)
			*out_threat = TRUE;
		if (g_hash_table_contains(self->foes, e))
			continue;
		if (d < best) {
			best = d;
			nearest = e;
		}
	}
	if (nearest == NULL || best > LF_JOURNEY_ENCOUNTER_RANGE)
		return FALSE;
	g_hash_table_add(self->foes, g_object_ref(nearest));
	/* the avoid roll: the traveller slips past */
	if (lf_session_random_int_range(self->session, 0, 100) <
	    lf_journey_avoid_chance(lf_entity_get_attribute(player, LF_ATTRIBUTE_LUCK),
	                            lf_entity_get_skill(player, LF_SKILL_STEALTH))) {
		post(self, "You slip past unseen.");
		return FALSE;
	}
	/* a foe on the open road may run with a pack */
	if (self->accelerated && lf_session_get_encounters(self->session) != NULL &&
	    lf_session_random_int_range(self->session, 0, 100) < LF_JOURNEY_PACK_CHANCE) {
		gint extra;
		gint k;

		extra = lf_session_random_int_range(self->session, 1, 3);
		for (k = 0; k < extra; k++) {
			LfEnemy *more;

			more = lf_encounters_spawn(lf_session_get_encounters(self->session), self->session, -1, NULL);
			if (more == NULL)
				break;
		}
		post(self, "A pack bars the road!");
	} else {
		post(self, "An enemy bars your way!");
	}
	stop(self, LF_JOURNEY_STOP_ENCOUNTER, NULL);
	return TRUE;
}

/* health, fatigue and magicka full */
static void
restore_vitals(LfJourney *self)
{
	LfEntity *player;

	player = player_entity(self);
	if (player == NULL)
		return;
	lf_entity_set_health(player, lf_entity_get_max_health(player));
	lf_entity_set_fatigue(player, lf_entity_get_max_fatigue(player));
	lf_entity_set_magicka(player, lf_entity_get_max_magicka(player));
}

/* the inn of a town on or beside the traveller's pixel */
static Place *
inn_near(LfJourney *self)
{
	gint dx;
	gint dy;

	for (dy = -1; dy <= 1; dy++) {
		for (dx = -1; dx <= 1; dx++) {
			Place *p;

			p = place_at(self, self->pixel_x + dx, self->pixel_y + dy);
			if (p != NULL && is_inn_type(p->type))
				return p;
		}
	}
	return NULL;
}

/*
 * rest_night:
 * From LF_JOURNEY_REST_HOUR the journey sleeps until LF_JOURNEY_WAKE_HOUR:
 * at an inn when a town is at hand and the gold is there, else in camp,
 * where a pack may fall on it.  Returns TRUE when an ambush stopped it.
 */
static gboolean
rest_night(LfJourney *self)
{
	LfWorldTime *clock;
	LfEntity *player;
	LfEncounters *encounters;
	Place *inn;
	gdouble seconds;
	gint hour;
	guint64 now;

	clock = lf_session_get_world_time(self->session);
	player = player_entity(self);
	if (clock == NULL || player == NULL)
		return FALSE;
	hour = lf_world_time_get_hour(clock);
	if (hour < LF_JOURNEY_REST_HOUR && hour >= LF_JOURNEY_WAKE_HOUR - 2)
		return FALSE;
	now = lf_world_time_to_seconds(clock);
	if (self->last_rest != 0 && (gdouble)(now - MIN(now, self->last_rest)) < REST_INTERVAL)
		return FALSE;

	/* the hours to the morning */
	seconds = (gdouble)(((LF_JOURNEY_WAKE_HOUR - hour + 24) % 24) * 3600) -
	          (gdouble)lf_world_time_get_minute(clock) * 60.0;
	if (seconds <= 0.0)
		seconds += 24.0 * 3600.0;
	encounters = lf_session_get_encounters(self->session);
	inn = inn_near(self);
	self->last_rest = now;
	if (inn != NULL && (self->mode == LF_JOURNEY_MODE_CARRIAGE ||
	                    lf_entity_get_gold(player) >= LF_JOURNEY_INN_COST)) {
		g_autofree gchar *text = NULL;

		/* a carriage's fare paid its inns */
		if (self->mode != LF_JOURNEY_MODE_CARRIAGE)
			lf_entity_set_gold(player, lf_entity_get_gold(player) - LF_JOURNEY_INN_COST);
		lf_world_time_raise_time(clock, seconds);
		self->rested += seconds;
		self->last_rest = lf_world_time_to_seconds(clock);
		restore_vitals(self);
		self->inn_nights++;
		if (encounters != NULL)
			lf_encounters_prevent_spawns(encounters, self->session);
		text = g_strdup_printf("You spend the night at an inn in %s.", inn->name);
		post(self, text);
		g_signal_emit(self, signals[SIGNAL_RESTED], 0, (gint)LF_JOURNEY_REST_INN, seconds / 3600.0);
		return FALSE;
	}

	/* camp: a pack may fall on it part way through the night */
	self->camp_nights++;
	if (encounters != NULL &&
	    lf_session_random_int_range(self->session, 0, 100) < LF_JOURNEY_CAMP_AMBUSH_CHANCE) {
		gdouble slept;
		gint n;
		gint k;

		slept = floor(seconds * (gdouble)lf_session_random_int_range(self->session, 20, 80) / 100.0);
		lf_world_time_raise_time(clock, slept);
		self->rested += slept;
		self->last_rest = lf_world_time_to_seconds(clock);
		lf_encounters_prevent_spawns(encounters, self->session);
		n = lf_session_random_int_range(self->session, 2, 4);
		for (k = 0; k < n; k++) {
			if (lf_encounters_spawn(encounters, self->session, -1, NULL) == NULL)
				break;
		}
		g_signal_emit(self, signals[SIGNAL_RESTED], 0, (gint)LF_JOURNEY_REST_CAMP, slept / 3600.0);
		post(self, "You are ambushed in your camp!");
		/* the pack is no stranger to the stop rule: it already stopped us */
		stop(self, LF_JOURNEY_STOP_AMBUSH, NULL);
		return TRUE;
	}
	lf_world_time_raise_time(clock, seconds);
	self->rested += seconds;
	self->last_rest = lf_world_time_to_seconds(clock);
	restore_vitals(self);
	if (encounters != NULL)
		lf_encounters_prevent_spawns(encounters, self->session);
	post(self, "You make camp for the night.");
	g_signal_emit(self, signals[SIGNAL_RESTED], 0, (gint)LF_JOURNEY_REST_CAMP, seconds / 3600.0);
	return FALSE;
}

/* the world position the journey heads for at route point @i */
static void
target_of(
	LfJourney *self,
	guint      i,
	gdouble   *wx,
	gdouble   *wz
){
	gint x;
	gint y;

	if (self->has_point && i + 1 >= lf_road_route_get_length(self->route)) {
		*wx = self->point_x;
		*wz = self->point_z;
		return;
	}
	lf_road_route_get_point(self->route, i, &x, &y);
	pixel_centre(x, y, wx, wz);
}

/* the kind of the leg towards route point @i */
static gboolean
leg_on_road(
	LfJourney *self,
	guint      i
){
	return lf_road_route_get_point(self->route, MIN(i, lf_road_route_get_length(self->route) - 1),
	                               NULL, NULL) != LF_ROAD_KIND_NONE;
}

/* the entered pixel's place: arrival, or a stop on the way */
static gboolean
check_pixel(LfJourney *self)
{
	gint x;
	gint y;
	Place *p;

	if (!player_pixel(self, &x, &y) || (x == self->pixel_x && y == self->pixel_y))
		return FALSE;
	self->pixel_x = x;
	self->pixel_y = y;
	if (self->destination != NULL && x == self->dest_x && y == self->dest_y) {
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("You arrive at %s.", self->destination);
		post(self, text);
		stop(self, LF_JOURNEY_STOP_ARRIVED, self->destination);
		return TRUE;
	}
	p = place_at(self, x, y);
	/* a carriage's driver does not stop on the way */
	if (p != NULL && self->mode != LF_JOURNEY_MODE_CARRIAGE && config_bool(self, "travel-stop-at-places") &&
	    !g_hash_table_contains(self->passed, pixel_key(x, y))) {
		g_autofree gchar *text = NULL;

		g_hash_table_add(self->passed, pixel_key(x, y));
		text = g_strdup_printf("You reach %s.", p->name);
		post(self, text);
		stop(self, LF_JOURNEY_STOP_PLACE, p->name);
		return TRUE;
	}
	return FALSE;
}

/*
 * move_accelerated:
 * Carries the player @metres along the route in world space, each step
 * on the loaded ground; held (nothing moves) while the ground ahead is
 * still loading.  Returns the metres moved; sets *arrived at the end.
 */
static gdouble
move_accelerated(
	LfJourney *self,
	gdouble    metres,
	gboolean  *arrived,
	gboolean  *blocked
){
	LfCollisionWorld *collision;
	LfPlayerMotor *motor;
	gboolean collide;
	gdouble reach;
	gdouble step;
	LfOverworld *ov;
	LfStreamingPlan *plan;
	gdouble wx;
	gdouble wz;
	gdouble left;
	gdouble moved;
	gfloat pos[3];
	gfloat ground;
	guint n;

	*arrived = FALSE;
	*blocked = FALSE;
	ov = overworld_of(self);
	if (ov == NULL || !player_world(self, &wx, &wz))
		return 0.0;
	plan = lf_overworld_get_streaming_plan(ov);
	n = lf_road_route_get_length(self->route);
	left = metres * UNITS_PER_METRE;
	moved = 0.0;
	/* gaps (G10): travel.journey-collide: the traveller is swept through the capsule's collision, a metre or
	 * two a step, so walls and trees stop the journey instead of being passed through */
	motor = lf_session_get_player_motor(self->session);
	collision = motor != NULL ? lf_player_motor_get_collision_world(motor) : NULL;
	collide = collision != NULL && config_bool(self, "travel-journey-collide");
	reach = collide ? 0.5 * UNITS_PER_METRE : 1e-3;
	while (left > 0.0 && self->next < n) {
		gdouble tx;
		gdouble tz;
		gdouble d;
		gdouble nx;
		gdouble nz;
		gfloat yaw;

		target_of(self, self->next, &tx, &tz);
		d = hypot(tx - wx, tz - wz);
		if (d < reach) {
			self->next++;
			if (self->next >= n)
				*arrived = TRUE;
			continue;
		}
		/* a swept step is short (2 m) so a wall cannot be jumped */
		if (collide && d > JOURNEY_SWEEP_STEP * UNITS_PER_METRE && left > JOURNEY_SWEEP_STEP * UNITS_PER_METRE) {
			nx = wx + (tx - wx) * JOURNEY_SWEEP_STEP * UNITS_PER_METRE / d;
			nz = wz + (tz - wz) * JOURNEY_SWEEP_STEP * UNITS_PER_METRE / d;
		} else if (d <= left) {
			nx = tx;
			nz = tz;
		} else {
			nx = wx + (tx - wx) * left / d;
			nz = wz + (tz - wz) * left / d;
		}
		/* the ground there must be loaded */
		lf_streaming_plan_world_to_engine(plan, nx, nz, pos);
		if (!lf_overworld_get_ground_height(ov, pos[0], pos[2], &ground)) {
			self->holding = TRUE;
			break;
		}
		if (collide) {
			LfCollisionMove move;
			gfloat feet[3];
			gfloat motion[3];
			gfloat asked;
			gfloat got;

			lf_player_motor_get_position(motor, feet);
			motion[0] = pos[0] - feet[0];
			motion[1] = ground - feet[1];
			motion[2] = pos[2] - feet[2];
			asked = sqrtf(motion[0] * motion[0] + motion[2] * motion[2]);
			if (asked > 1e-4f &&
			    lf_collision_world_move_capsule(collision, feet, LF_PLAYER_MOTOR_RADIUS,
			                                    lf_player_motor_get_height(motor), motion,
			                                    LF_PLAYER_MOTOR_STEP_HEIGHT, LF_PLAYER_MOTOR_MAX_SLOPE, &move)) {
				got = sqrtf((move.position[0] - feet[0]) * (move.position[0] - feet[0]) +
				            (move.position[2] - feet[2]) * (move.position[2] - feet[2]));
				/* less than half the step got through: a wall in the way */
				if (got < 0.5f * asked) {
					*blocked = TRUE;
					break;
				}
				/* the place reached is where the capsule stands, which is not exactly the route point */
				pos[0] = move.position[0];
				pos[2] = move.position[2];
				ground = move.position[1];
				lf_streaming_plan_engine_to_world(plan, pos, &nx, &nz);
			}
		}
		/* face the way: engine X is world X, engine Z minus world Z */
		yaw = (gfloat)(atan2(tx - wx, -(tz - wz)) * 180.0 / G_PI);
		/* the classic step is exactly what was asked (no rounding left over); a swept step is what the capsule moved */
		step = collide ? hypot(nx - wx, nz - wz) : MIN(d, left);
		left -= step;
		moved += hypot(nx - wx, nz - wz);
		if (collide && step < 1e-6) {
			*blocked = TRUE;
			break;
		}
		wx = nx;
		wz = nz;
		pos[1] = ground;
		lf_player_motor_set_position(lf_session_get_player_motor(self->session), pos);
		lf_session_set_player_look(self->session, yaw < 0.0f ? yaw + 360.0f : yaw, 0.0f);
		if (hypot(tx - wx, tz - wz) < reach) {
			self->next++;
			if (self->next >= n)
				*arrived = TRUE;
		}
	}
	return moved / UNITS_PER_METRE;
}

/* the autopilot: the motor walks towards the next point */
static void
steer_autopilot(
	LfJourney *self,
	gdouble    delta,
	gboolean  *arrived
){
	LfMotorInput input;
	gdouble wx;
	gdouble wz;
	gdouble tx;
	gdouble tz;
	gdouble yaw;
	guint n;

	*arrived = FALSE;
	if (!player_world(self, &wx, &wz))
		return;
	n = lf_road_route_get_length(self->route);
	while (self->next < n) {
		target_of(self, self->next, &tx, &tz);
		if (hypot(tx - wx, tz - wz) > AUTOPILOT_REACH * UNITS_PER_METRE)
			break;
		self->next++;
	}
	if (self->next >= n) {
		*arrived = TRUE;
		return;
	}
	/* engine X is world X, engine Z is minus world Z: yaw 0 = +Z (south) */
	yaw = atan2(tx - wx, -(tz - wz)) * 180.0 / G_PI;
	lf_session_set_player_look(self->session, (gfloat)(yaw < 0.0 ? yaw + 360.0 : yaw), 0.0f);
	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	input.run = TRUE;
	/* stuck: a hop over what stands in the way */
	self->stuck_time += delta;
	if (self->stuck_time >= 1.5) {
		if (hypot(wx - self->stuck_from[0], wz - self->stuck_from[1]) < 0.5 * UNITS_PER_METRE)
			input.jump = TRUE;
		self->stuck_time = 0.0;
		self->stuck_from[0] = wx;
		self->stuck_from[1] = wz;
	}
	lf_session_set_player_input(self->session, &input);
}

static gboolean
on_tick(
	LfHookEvent *event,
	gpointer     user_data
){
	LfJourney *self;
	LfEntity *player;
	LfWorldTime *clock;
	gboolean threat;
	gboolean arrived;
	gdouble delta;

	self = LF_JOURNEY(user_data);
	if (self->session == NULL)
		return FALSE;
	delta = lf_hook_event_get_double(event, "delta", lf_session_get_fixed_dt(self->session));
	if (!isfinite(delta) || delta <= 0.0)
		return FALSE;

	/* --- 1. dungeons discovered on approach --- */
	if (config_bool(self, "travel-discover-on-approach")) {
		self->discover_timer -= delta;
		if (self->discover_timer <= 0.0) {
			self->discover_timer = DISCOVER_PERIOD;
			(void)lf_journey_discover_nearby(self);
		}
	}
	if (self->state != LF_JOURNEY_STATE_TRAVELLING || self->route == NULL)
		return FALSE;

	/* --- 2. death, indoors, wounds --- */
	if (lf_session_is_player_dead(self->session)) {
		stop(self, LF_JOURNEY_STOP_DEATH, NULL);
		return FALSE;
	}
	if (overworld_of(self) == NULL) {
		stop(self, LF_JOURNEY_STOP_BLOCKED, NULL);
		return FALSE;
	}
	player = player_entity(self);
	if (player != NULL && lf_entity_get_max_health(player) > 0 &&
	    (gdouble)lf_entity_get_health(player) < LF_JOURNEY_LOW_HEALTH *
	                                        (gdouble)lf_entity_get_max_health(player)) {
		post(self, "You are too badly hurt to go on.");
		stop(self, LF_JOURNEY_STOP_HEALTH, NULL);
		return FALSE;
	}

	/* --- 3. foes --- */
	if (weigh_foes(self, &threat))
		return FALSE;

	/* --- 4. the night --- */
	if (self->accelerated && config_bool(self, "travel-rest") && !threat && rest_night(self))
		return FALSE;

	/* --- 5. the move --- */
	clock = lf_session_get_world_time(self->session);
	self->holding = FALSE;
	self->on_road = leg_on_road(self, self->next);
	arrived = FALSE;
	if (self->accelerated) {
		gdouble rate;
		gdouble moved;
		gboolean blocked;

		release_input(self);
		rate = lf_journey_road_rate(config_double(self, "travel-max-rate"), self->on_road, threat);
		moved = move_accelerated(self, lf_journey_get_speed(self, self->mode) * delta * rate, &arrived, &blocked);
		if (blocked) {
			/* gaps (G10): travel.journey-collide met a wall */
			post(self, "Something blocks the way: the journey stops.");
			stop(self, LF_JOURNEY_STOP_BLOCKED, NULL);
			return FALSE;
		}
		/* held for the land: the clock runs at its own pace */
		if (self->holding && moved <= 0.0)
			rate = 1.0;
		self->rate = rate;
		self->distance += moved;
		if (clock != NULL) {
			gdouble scale;

			scale = lf_world_time_get_time_scale(clock);
			/* the session's own tick adds delta * scale after this */
			if (rate > 1.0)
				lf_world_time_raise_time(clock, delta * scale * (rate - 1.0));
			self->travelled += delta * scale * rate;
		}
	} else {
		gdouble wx;
		gdouble wz;
		gdouble ox;
		gdouble oz;

		self->rate = 1.0;
		ox = 0.0;
		oz = 0.0;
		(void)player_world(self, &ox, &oz);
		steer_autopilot(self, delta, &arrived);
		if (clock != NULL)
			self->travelled += delta * lf_world_time_get_time_scale(clock);
		if (player_world(self, &wx, &wz))
			self->distance += hypot(wx - ox, wz - oz) / UNITS_PER_METRE;
	}

	/* --- 6. places and the end --- */
	if (check_pixel(self))
		return FALSE;
	if (arrived) {
		if (!self->accelerated) {
			post(self, "The road ends here.");
			stop(self, LF_JOURNEY_STOP_JUNCTION, NULL);
		} else {
			if (self->destination != NULL) {
				g_autofree gchar *text = NULL;

				text = g_strdup_printf("You arrive at %s.", self->destination);
				post(self, text);
			}
			stop(self, LF_JOURNEY_STOP_ARRIVED, self->destination);
		}
	}
	return FALSE;
}

/* a pressed movement action takes the controls back */
static gboolean
on_input_action(
	LfHookEvent *event,
	gpointer     user_data
){
	static const gchar *const moves[] = {
		"move-forward", "move-backward", "strafe-left", "strafe-right", "jump", "auto-run", NULL
	};
	LfJourney *self;
	const gchar *action;

	self = LF_JOURNEY(user_data);
	if (self->state != LF_JOURNEY_STATE_TRAVELLING || !lf_hook_event_get_boolean(event, "pressed", FALSE))
		return FALSE;
	action = lf_hook_event_get_string(event, "action");
	if (action != NULL && g_strv_contains(moves, action))
		stop(self, LF_JOURNEY_STOP_INPUT, NULL);
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_journey_clear(LF_JOURNEY(user_data));
	return FALSE;
}

/* =========================================================================
 * Getters
 * ========================================================================= */

LfJourneyState
lf_journey_get_state(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), LF_JOURNEY_STATE_IDLE);
	return self->state;
}

LfJourneyStop
lf_journey_get_stop(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), LF_JOURNEY_STOP_NONE);
	return self->stop;
}

const gchar *
lf_journey_get_stop_place(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), NULL);
	return self->stop_place;
}

LfJourneyMode
lf_journey_get_mode(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), LF_JOURNEY_MODE_WALK);
	return self->mode;
}

gboolean
lf_journey_is_accelerated(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), FALSE);
	return self->accelerated;
}

gdouble
lf_journey_get_rate(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), 0.0);
	return self->state == LF_JOURNEY_STATE_TRAVELLING ? self->rate : 0.0;
}

gboolean
lf_journey_is_holding(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), FALSE);
	return self->holding;
}

gboolean
lf_journey_is_on_road(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), FALSE);
	return self->on_road;
}

const gchar *
lf_journey_get_destination(
	LfJourney *self,
	gint      *out_x,
	gint      *out_y
){
	g_return_val_if_fail(LF_IS_JOURNEY(self), NULL);

	if (out_x != NULL)
		*out_x = self->route != NULL ? self->dest_x : -1;
	if (out_y != NULL)
		*out_y = self->route != NULL ? self->dest_y : -1;
	return self->destination;
}

LfRoadRoute *
lf_journey_get_route(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), NULL);
	return self->route;
}

guint
lf_journey_get_next_point(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), 0);
	return self->next;
}

gdouble
lf_journey_get_travelled_seconds(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), 0.0);
	return self->travelled;
}

gdouble
lf_journey_get_rested_seconds(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), 0.0);
	return self->rested;
}

gdouble
lf_journey_get_distance(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), 0.0);
	return self->distance;
}

gdouble
lf_journey_get_remaining(LfJourney *self)
{
	gdouble wx;
	gdouble wz;
	gdouble total;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_JOURNEY(self), 0.0);

	if (self->route == NULL || self->state == LF_JOURNEY_STATE_IDLE ||
	    self->state == LF_JOURNEY_STATE_ARRIVED || !player_world(self, &wx, &wz))
		return 0.0;
	n = lf_road_route_get_length(self->route);
	total = 0.0;
	for (i = self->next; i < n; i++) {
		gdouble tx;
		gdouble tz;

		target_of(self, i, &tx, &tz);
		total += hypot(tx - wx, tz - wz);
		wx = tx;
		wz = tz;
	}
	return total / UNITS_PER_METRE;
}

guint
lf_journey_get_inn_nights(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), 0);
	return self->inn_nights;
}

guint
lf_journey_get_camp_nights(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), 0);
	return self->camp_nights;
}

/* =========================================================================
 * Roads
 * ========================================================================= */

LfRoadNetwork *
lf_journey_ensure_roads(
	LfJourney  *self,
	GError    **error
){
	LfWorld *world;
	LfWoodsFile *woods;

	g_return_val_if_fail(LF_IS_JOURNEY(self), NULL);

	if (self->roads != NULL)
		return self->roads;
	world = world_of(self);
	woods = world != NULL ? lf_world_get_woods(world) : NULL;
	if (woods == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "roads: the world has no WOODS.WLD");
		return NULL;
	}
	self->roads = lf_road_network_load_cached(lf_world_get_maps(world), woods, NULL, error);
	if (self->roads != NULL && config_bool(self, "travel-roads"))
		lf_world_set_roads(world, self->roads);
	return self->roads;
}

void
lf_journey_set_roads(
	LfJourney     *self,
	LfRoadNetwork *roads
){
	g_return_if_fail(LF_IS_JOURNEY(self));
	g_return_if_fail(roads == NULL || LF_IS_ROAD_NETWORK(roads));

	if (roads != NULL)
		g_object_ref(roads);
	g_clear_object(&self->roads);
	self->roads = roads;
	if (world_of(self) != NULL)
		lf_world_set_roads(world_of(self), roads != NULL && config_bool(self, "travel-roads") ? roads : NULL);
}

LfRoadNetwork *
lf_journey_get_roads(LfJourney *self)
{
	g_return_val_if_fail(LF_IS_JOURNEY(self), NULL);
	return self->roads;
}

static void
on_roads_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfJourney *self;
	g_autoptr(GError) error = NULL;
	gboolean on;

	(void)pspec;
	self = LF_JOURNEY(user_data);
	g_object_get(config, "travel-roads", &on, NULL);
	if (world_of(self) == NULL)
		return;
	if (!on) {
		lf_world_set_roads(world_of(self), NULL);
		return;
	}
	if (lf_journey_ensure_roads(self, &error) == NULL)
		g_message("journey: no roads: %s", error->message);
	else
		lf_world_set_roads(world_of(self), self->roads);
}

/* =========================================================================
 * Saves
 * ========================================================================= */

void
lf_journey_clear(LfJourney *self)
{
	g_return_if_fail(LF_IS_JOURNEY(self));

	if (self->state == LF_JOURNEY_STATE_TRAVELLING)
		release_input(self);
	self->state = LF_JOURNEY_STATE_IDLE;
	self->stop = LF_JOURNEY_STOP_NONE;
	g_clear_pointer(&self->stop_place, g_free);
	g_clear_pointer(&self->route, lf_road_route_unref);
	g_clear_pointer(&self->destination, g_free);
	self->has_point = FALSE;
	self->travelled = 0.0;
	self->rested = 0.0;
	self->distance = 0.0;
	self->inn_nights = 0;
	self->camp_nights = 0;
	self->last_rest = 0;
	self->rate = 0.0;
	g_hash_table_remove_all(self->passed);
	g_hash_table_remove_all(self->foes);
	g_hash_table_remove_all(self->discovered);
	if (self->session != NULL && lf_portal_stone_get_for_session(self->session) != NULL)
		lf_portal_stone_clear(lf_portal_stone_get_for_session(self->session));
}

static GVariant *
pixel_set_variant(GHashTable *set)
{
	GVariantBuilder b;
	GHashTableIter iter;
	gpointer key;
	g_autoptr(GArray) ids = NULL;
	guint i;

	ids = g_array_new(FALSE, FALSE, sizeof(guint32));
	g_hash_table_iter_init(&iter, set);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		guint32 id;

		id = (guint32)(GPOINTER_TO_INT(key) - 1);
		g_array_append_val(ids, id);
	}
	/* sorted, so saves are stable */
	for (i = 1; i < ids->len; i++) {
		guint j;
		guint32 v;

		v = g_array_index(ids, guint32, i);
		for (j = i; j > 0 && g_array_index(ids, guint32, j - 1) > v; j--)
			g_array_index(ids, guint32, j) = g_array_index(ids, guint32, j - 1);
		g_array_index(ids, guint32, j) = v;
	}
	g_variant_builder_init(&b, G_VARIANT_TYPE("au"));
	for (i = 0; i < ids->len; i++)
		g_variant_builder_add(&b, "u", g_array_index(ids, guint32, i));
	return g_variant_builder_end(&b);
}

GVariant *
lf_journey_save_state(LfJourney *self)
{
	GVariantDict d;
	GVariantBuilder route;
	LfPortalStone *stone;

	g_return_val_if_fail(LF_IS_JOURNEY(self), NULL);

	g_variant_dict_init(&d, NULL);
	g_variant_dict_insert(&d, "state", "s", lf_enum_to_nick(LF_TYPE_JOURNEY_STATE, (gint)self->state));
	g_variant_dict_insert(&d, "stop", "s", lf_enum_to_nick(LF_TYPE_JOURNEY_STOP, (gint)self->stop));
	g_variant_dict_insert(&d, "mode", "s", lf_enum_to_nick(LF_TYPE_JOURNEY_MODE, (gint)self->mode));
	g_variant_dict_insert(&d, "accelerated", "b", self->accelerated);
	g_variant_builder_init(&route, G_VARIANT_TYPE("a(iiy)"));
	if (self->route != NULL) {
		guint i;

		for (i = 0; i < lf_road_route_get_length(self->route); i++) {
			LfRoadKind kind;
			gint x;
			gint y;

			kind = lf_road_route_get_point(self->route, i, &x, &y);
			g_variant_builder_add(&route, "(iiy)", x, y, (guchar)kind);
		}
	}
	g_variant_dict_insert_value(&d, "route", g_variant_builder_end(&route));
	g_variant_dict_insert(&d, "next", "u", self->next);
	g_variant_dict_insert(&d, "destination", "s", self->destination != NULL ? self->destination : "");
	g_variant_dict_insert(&d, "dest-x", "i", self->dest_x);
	g_variant_dict_insert(&d, "dest-y", "i", self->dest_y);
	g_variant_dict_insert(&d, "has-point", "b", self->has_point);
	g_variant_dict_insert(&d, "point-x", "d", self->point_x);
	g_variant_dict_insert(&d, "point-z", "d", self->point_z);
	g_variant_dict_insert(&d, "travelled", "d", self->travelled);
	g_variant_dict_insert(&d, "rested", "d", self->rested);
	g_variant_dict_insert(&d, "distance", "d", self->distance);
	g_variant_dict_insert(&d, "inn", "u", self->inn_nights);
	g_variant_dict_insert(&d, "camp", "u", self->camp_nights);
	g_variant_dict_insert(&d, "last-rest", "t", self->last_rest);
	g_variant_dict_insert_value(&d, "passed", pixel_set_variant(self->passed));
	g_variant_dict_insert_value(&d, "discovered", pixel_set_variant(self->discovered));
	stone = self->session != NULL ? lf_portal_stone_get_for_session(self->session) : NULL;
	g_variant_dict_insert_value(&d, "portal", stone != NULL ? lf_portal_stone_save_binds(stone)
	                                                        : g_variant_new_array(G_VARIANT_TYPE("(siidd)"),
	                                                                              NULL, 0));
	return g_variant_ref_sink(g_variant_dict_end(&d));
}

static gboolean
nick_value(
	GType        type,
	const gchar *nick,
	gint        *out
){
	return nick != NULL && lf_enum_from_nick(type, nick, out);
}

static gboolean
read_pixel_set(
	GVariant    *v,
	GHashTable  *into
){
	GVariantIter iter;
	guint32 id;

	if (v == NULL || !g_variant_is_of_type(v, G_VARIANT_TYPE("au")))
		return FALSE;
	g_variant_iter_init(&iter, v);
	while (g_variant_iter_next(&iter, "u", &id)) {
		if (id >= (guint32)(LF_MAP_PIXEL_WIDTH * LF_MAP_PIXEL_HEIGHT))
			return FALSE;
		g_hash_table_add(into, GINT_TO_POINTER((gint)id + 1));
	}
	return TRUE;
}

gboolean
lf_journey_restore_state(
	LfJourney  *self,
	GVariant   *state,
	GError    **error
){
	g_autoptr(GVariant) route_v = NULL;
	g_autoptr(GVariant) passed_v = NULL;
	g_autoptr(GVariant) discovered_v = NULL;
	g_autoptr(GVariant) portal_v = NULL;
	g_autoptr(GHashTable) passed = NULL;
	g_autoptr(GHashTable) discovered = NULL;
	g_autoptr(LfRoadRoute) route = NULL;
	const gchar *state_nick;
	const gchar *stop_nick;
	const gchar *mode_nick;
	const gchar *destination;
	LfPortalStone *stone;
	gint st;
	gint sp;
	gint md;
	gboolean accelerated;
	gboolean has_point;
	guint next;
	gint dest_x;
	gint dest_y;
	gdouble point_x;
	gdouble point_z;
	gdouble travelled;
	gdouble rested;
	gdouble distance;
	guint inn;
	guint camp;
	guint64 last_rest;

	g_return_val_if_fail(LF_IS_JOURNEY(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE(STATE_TYPE)) ||
	    !g_variant_lookup(state, "state", "&s", &state_nick) ||
	    !g_variant_lookup(state, "stop", "&s", &stop_nick) ||
	    !g_variant_lookup(state, "mode", "&s", &mode_nick) ||
	    !nick_value(LF_TYPE_JOURNEY_STATE, state_nick, &st) ||
	    !nick_value(LF_TYPE_JOURNEY_STOP, stop_nick, &sp) ||
	    !nick_value(LF_TYPE_JOURNEY_MODE, mode_nick, &md) ||
	    !g_variant_lookup(state, "accelerated", "b", &accelerated) ||
	    !g_variant_lookup(state, "next", "u", &next) ||
	    !g_variant_lookup(state, "destination", "&s", &destination) ||
	    !g_variant_lookup(state, "dest-x", "i", &dest_x) ||
	    !g_variant_lookup(state, "dest-y", "i", &dest_y) ||
	    !g_variant_lookup(state, "has-point", "b", &has_point) ||
	    !g_variant_lookup(state, "point-x", "d", &point_x) ||
	    !g_variant_lookup(state, "point-z", "d", &point_z) ||
	    !g_variant_lookup(state, "travelled", "d", &travelled) ||
	    !g_variant_lookup(state, "rested", "d", &rested) ||
	    !g_variant_lookup(state, "distance", "d", &distance) ||
	    !g_variant_lookup(state, "inn", "u", &inn) ||
	    !g_variant_lookup(state, "camp", "u", &camp) ||
	    !g_variant_lookup(state, "last-rest", "t", &last_rest)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "journey: a field is missing or wrong");
		return FALSE;
	}
	route_v = g_variant_lookup_value(state, "route", G_VARIANT_TYPE("a(iiy)"));
	passed_v = g_variant_lookup_value(state, "passed", G_VARIANT_TYPE("au"));
	discovered_v = g_variant_lookup_value(state, "discovered", G_VARIANT_TYPE("au"));
	portal_v = g_variant_lookup_value(state, "portal", G_VARIANT_TYPE("a(siidd)"));
	passed = g_hash_table_new(g_direct_hash, g_direct_equal);
	discovered = g_hash_table_new(g_direct_hash, g_direct_equal);
	if (route_v == NULL || !read_pixel_set(passed_v, passed) || !read_pixel_set(discovered_v, discovered) ||
	    portal_v == NULL || !isfinite(travelled) || !isfinite(rested) || !isfinite(distance)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "journey: the route or a set is broken");
		return FALSE;
	}
	if (g_variant_n_children(route_v) > 0) {
		g_autofree gint *xs = NULL;
		g_autofree gint *ys = NULL;
		g_autofree LfRoadKind *kinds = NULL;
		gsize n;
		gsize i;

		n = g_variant_n_children(route_v);
		xs = g_new(gint, n);
		ys = g_new(gint, n);
		kinds = g_new(LfRoadKind, n);
		for (i = 0; i < n; i++) {
			guchar k;

			g_variant_get_child(route_v, i, "(iiy)", &xs[i], &ys[i], &k);
			if (xs[i] < 0 || xs[i] >= LF_MAP_PIXEL_WIDTH || ys[i] < 0 || ys[i] >= LF_MAP_PIXEL_HEIGHT ||
			    k > LF_ROAD_KIND_TRACK) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "journey: a route point is off the map");
				return FALSE;
			}
			kinds[i] = (LfRoadKind)k;
		}
		route = lf_road_route_new(xs, ys, kinds, (guint)n);
		if (route == NULL || next > n) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "journey: the route does not join up");
			return FALSE;
		}
	}
	stone = self->session != NULL ? lf_portal_stone_get_for_session(self->session) : NULL;
	if (stone != NULL && !lf_portal_stone_check_binds(portal_v, error))
		return FALSE;

	/* --- apply --- */
	lf_journey_clear(self);
	g_clear_pointer(&self->route, lf_road_route_unref);
	self->route = route != NULL ? lf_road_route_ref(route) : NULL;
	self->state = (LfJourneyState)st;
	self->stop = (LfJourneyStop)sp;
	/* a journey saved on the way waits for the player to go on */
	if (self->state == LF_JOURNEY_STATE_TRAVELLING) {
		self->state = LF_JOURNEY_STATE_STOPPED;
		self->stop = LF_JOURNEY_STOP_LOADED;
	}
	if (self->route == NULL && self->state == LF_JOURNEY_STATE_STOPPED)
		self->state = LF_JOURNEY_STATE_IDLE;
	self->mode = (LfJourneyMode)md;
	self->accelerated = accelerated;
	self->next = next;
	self->destination = destination[0] != '\0' ? g_strdup(destination) : NULL;
	self->dest_x = dest_x;
	self->dest_y = dest_y;
	self->has_point = has_point;
	self->point_x = point_x;
	self->point_z = point_z;
	self->travelled = travelled;
	self->rested = rested;
	self->distance = distance;
	self->inn_nights = inn;
	self->camp_nights = camp;
	self->last_rest = last_rest;
	g_hash_table_remove_all(self->passed);
	g_hash_table_remove_all(self->discovered);
	{
		GHashTableIter iter;
		gpointer key;

		g_hash_table_iter_init(&iter, passed);
		while (g_hash_table_iter_next(&iter, &key, NULL))
			g_hash_table_add(self->passed, key);
		g_hash_table_iter_init(&iter, discovered);
		while (g_hash_table_iter_next(&iter, &key, NULL))
			g_hash_table_add(self->discovered, key);
	}
	if (stone != NULL)
		lf_portal_stone_restore_binds(stone, portal_v);
	return TRUE;
}

/* --- attached to a session --- */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_journey_save_state(LF_JOURNEY(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	/* a broken section costs the journey, never the character */
	if (!lf_journey_restore_state(LF_JOURNEY(user_data), state, &local))
		g_message("journey: save section skipped: %s", local->message);
	return TRUE;
}

LfJourney *
lf_journey_attach(LfSession *session)
{
	LfJourney *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_journey_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfJourney *)g_object_new(LF_TYPE_JOURNEY, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), JOURNEY_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", JOURNEY_OWNER, (gpointer)self);
		self->tick_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE, self->owner,
		                                         on_tick, self, NULL, LF_HOOK_PRIORITY_LATE);
		self->input_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_INPUT_ACTION, self->owner,
		                                          on_input_action, self, NULL,
		                                          LF_HOOK_PRIORITY_EARLY);
		self->new_game_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner,
		                                             on_new_game, self, NULL, 0);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_JOURNEY_SAVE_SECTION, LF_SAVE_VERSION_JOURNEY,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	g_signal_connect_object(lf_session_get_config(session), "notify::travel-roads",
	                        G_CALLBACK(on_roads_changed), self, (GConnectFlags)0);
	if (config_bool(self, "travel-roads")) {
		g_autoptr(GError) error = NULL;

		if (lf_journey_ensure_roads(self, &error) == NULL)
			g_debug("journey: no roads: %s", error->message);
	}
	return self;
}

LfJourney *
lf_journey_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfJourney *)g_object_get_data(G_OBJECT(session), JOURNEY_DATA_KEY);
}

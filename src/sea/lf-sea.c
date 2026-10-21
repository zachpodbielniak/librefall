/*
 * lf-sea.c - the sea of a session: the fleet, the helm, the harbours'
 * trades, the lighthouses, the wind and deep water
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.1 (docs/sea/00_index.org).  Sailing is re-derived from
 * the described behaviour of Come Sail Away (a Daggerfall Unity mod with
 * a permission-only licence; nothing of its code): the helm is taken
 * and left at the ship, the movement keys row and steer, the sails are
 * set and trimmed, the anchor holds her, the player is carried at the
 * helm.  Daggerfall's own ship travel (the travel map's "ship" option)
 * is untouched: sea.enabled adds sailing beside it.
 */

#include "sea/lf-sea-private.h"
#include "economy/lf-economy-private.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define SEA_DATA_KEY     "lf-sea"
#define SEA_HOOK_OWNER   "sea"
#define UNITS            (LF_SHIP_DF_UNITS_PER_METRE)
/* the sea's surface around the player (sea.deep-water), metres each way */
#define SURFACE_HALF     (2400.0f)
/* the surface is laid again when the player is this near its edge */
#define SURFACE_MARGIN   (800.0f)
/* a harbour "here": its places within this many metres of the player */
#define HERE_REACH       (90.0)
/* the towns whose harbours are looked for around a point (map pixels
 * each way: a port town's port lies up to 6 km away), and how near
 * their quay must be (map pixels) */
#define HARBOUR_SCAN     (8)
#define HARBOUR_NEAR     (1.6)
/* wading ashore: the shore within this many metres of her side */
#define ASHORE_REACH     (25.0)

G_DEFINE_ENUM_TYPE(LfSeaService, lf_sea_service,
	G_DEFINE_ENUM_VALUE(LF_SEA_SERVICE_SHIPYARD, "shipyard"),
	G_DEFINE_ENUM_VALUE(LF_SEA_SERVICE_CREW_HALL, "crew-hall"))

G_DEFINE_ENUM_TYPE(LfSeaOfferAction, lf_sea_offer_action,
	G_DEFINE_ENUM_VALUE(LF_SEA_OFFER_BUY, "buy"),
	G_DEFINE_ENUM_VALUE(LF_SEA_OFFER_REPAIR, "repair"),
	G_DEFINE_ENUM_VALUE(LF_SEA_OFFER_UPGRADE, "upgrade"),
	G_DEFINE_ENUM_VALUE(LF_SEA_OFFER_SELL, "sell"),
	G_DEFINE_ENUM_VALUE(LF_SEA_OFFER_HIRE, "hire"),
	G_DEFINE_ENUM_VALUE(LF_SEA_OFFER_DISMISS, "dismiss"))

G_DEFINE_BOXED_TYPE(LfSeaOffer, lf_sea_offer, lf_sea_offer_ref, lf_sea_offer_unref)

LfSeaOffer *
lf_sea_offer_ref(LfSeaOffer *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_sea_offer_unref(LfSeaOffer *self)
{
	g_return_if_fail(self != NULL);
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->label);
		g_free(self);
	}
}

G_DEFINE_FINAL_TYPE(LfSea, lf_sea, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	SIGNAL_SERVICE_ACTIVATED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void drop_quays(LfSea *self);
static void sync_from_ship(LfSea *self);

static void
lf_sea_dispose(GObject *object)
{
	LfSea *self;

	self = LF_SEA(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	if (self->config != NULL) {
		g_clear_signal_handler(&self->config_id, self->config);
		g_clear_object(&self->config);
	}
	if (self->sampler != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->sampler), (gpointer *)&self->sampler);
		self->sampler = NULL;
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	if (self->view != NULL && self->view_free != NULL)
		self->view_free(self->view);
	self->view = NULL;
	lf_sea_set_open_water_func(self, NULL, NULL, NULL);
	G_OBJECT_CLASS(lf_sea_parent_class)->dispose(object);
}

static void
lf_sea_finalize(GObject *object)
{
	LfSea *self;

	self = LF_SEA(object);
	drop_quays(self);
	g_clear_pointer(&self->quays, g_hash_table_unref);
	g_clear_pointer(&self->ships, g_ptr_array_unref);
	g_clear_pointer(&self->harbours, g_hash_table_unref);
	g_clear_pointer(&self->no_harbour, g_hash_table_unref);
	g_clear_object(&self->table);
	g_clear_object(&self->seabed);
	g_free(self->owner);
	G_OBJECT_CLASS(lf_sea_parent_class)->finalize(object);
}

static void
lf_sea_class_init(LfSeaClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_sea_dispose;
	object_class->finalize = lf_sea_finalize;

	/**
	 * LfSea::changed:
	 * @sea: the sea
	 *
	 * The fleet, a crew or the helm changed.
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                       NULL, NULL, NULL, G_TYPE_NONE, 0);

	/**
	 * LfSea::service-activated:
	 * @sea: the sea
	 * @service: the trade (#LfSeaService)
	 * @harbour: the harbour's id
	 *
	 * The player activated a shipyard's or crew hall's post.
	 */
	signals[SIGNAL_SERVICE_ACTIVATED] = g_signal_new("service-activated", G_TYPE_FROM_CLASS(klass),
	                                                 G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE,
	                                                 2, LF_TYPE_SEA_SERVICE, G_TYPE_STRING);
}

static void
lf_sea_init(LfSea *self)
{
	self->ships = g_ptr_array_new_with_free_func((GDestroyNotify)lf_ship_unref);
	self->next_id = 1;
	self->harbours = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                       (GDestroyNotify)lf_harbour_unref);
	self->no_harbour = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->quays = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_object_unref);
}

/* ================================================================== */
/* Small helpers                                                      */
/* ================================================================== */

/* the gaps unit: takes every quay out of the collision world */
static void
drop_quays(LfSea *self)
{
	GHashTableIter iter;
	gpointer value;

	if (self->quays == NULL)
		return;
	if (self->quay_world != NULL) {
		g_hash_table_iter_init(&iter, self->quays);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			(void)lf_collision_world_remove_object(self->quay_world, LF_SCENE_OBJECT(value));
	}
	g_hash_table_remove_all(self->quays);
	g_clear_object(&self->quay_world);
}

gboolean
lf_sea_config_bool(
	LfSea       *self,
	const gchar *name
){
	gboolean value;

	if (self->config == NULL)
		return FALSE;
	value = FALSE;
	g_object_get(self->config, name, &value, NULL);
	return value;
}

gboolean
lf_sea_is_enabled(LfSea *self)
{
	g_return_val_if_fail(LF_IS_SEA(self), FALSE);
	return self->table != NULL && lf_sea_config_bool(self, "sea-enabled");
}

static gboolean
deep_water(LfSea *self)
{
	return lf_sea_is_enabled(self) && lf_sea_config_bool(self, "sea-deep-water");
}

static void
emit_changed(LfSea *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

static void
say(
	LfSea       *self,
	const gchar *text
){
	if (self->session != NULL && text != NULL)
		lf_session_post_message(self->session, text);
}

LfShipTable *
lf_sea_get_table(LfSea *self)
{
	g_return_val_if_fail(LF_IS_SEA(self), NULL);
	return self->table;
}

static LfWorld *
world_of(LfSea *self)
{
	return self->session != NULL ? lf_session_get_world(self->session) : NULL;
}

LfStreamingPlan *
lf_sea_plan(LfSea *self)
{
	LfWorld *world;

	world = world_of(self);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR || lf_world_get_overworld(world) == NULL)
		return NULL;
	return lf_overworld_get_streaming_plan(lf_world_get_overworld(world));
}

LfSeabed *
lf_sea_get_seabed(LfSea *self)
{
	LfWorld *world;
	LfWoodsFile *woods;
	gfloat scale;

	g_return_val_if_fail(LF_IS_SEA(self), NULL);

	if (self->seabed != NULL || self->seabed_tried)
		return self->seabed;
	world = world_of(self);
	woods = world != NULL ? lf_world_get_woods(world) : NULL;
	if (woods == NULL)
		return NULL;
	self->seabed_tried = TRUE;
	scale = LF_TERRAIN_DEFAULT_SCALE;
	if (lf_world_get_overworld(world) != NULL)
		scale = lf_terrain_sampler_get_terrain_scale(lf_overworld_get_sampler(lf_world_get_overworld(world)));
	self->seabed = lf_seabed_new(woods, lf_world_get_maps(world), scale);
	return self->seabed;
}

gboolean
lf_sea_get_player_world(
	LfSea   *self,
	gdouble *world_x,
	gdouble *world_z
){
	LfStreamingPlan *plan;
	gfloat feet[3];

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);

	plan = lf_sea_plan(self);
	if (plan == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	lf_streaming_plan_engine_to_world(plan, feet, world_x, world_z);
	return TRUE;
}

gboolean
lf_sea_world_to_engine(
	LfSea   *self,
	gdouble  world_x,
	gdouble  world_z,
	gfloat   y,
	gfloat  *out
){
	LfStreamingPlan *plan;

	plan = lf_sea_plan(self);
	if (plan == NULL)
		return FALSE;
	lf_streaming_plan_world_to_engine(plan, world_x, world_z, out);
	out[1] = y;
	return TRUE;
}

gboolean
lf_sea_get_sea_level(
	LfSea  *self,
	gfloat *out_y
){
	LfStreamingPlan *plan;
	LfSeabed *seabed;
	gdouble origin[3];

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);

	plan = lf_sea_plan(self);
	seabed = lf_sea_get_seabed(self);
	if (plan == NULL || seabed == NULL)
		return FALSE;
	/* the terrain's absolute heights less the streaming origin's */
	lf_streaming_plan_get_absolute_origin(plan, origin);
	if (out_y != NULL)
		*out_y = (gfloat)(lf_seabed_get_sea_level(seabed) - origin[1]);
	return TRUE;
}

gfloat
lf_sea_ground_engine_y(
	LfSea   *self,
	gdouble  world_x,
	gdouble  world_z
){
	LfWorld *world;
	LfStreamingPlan *plan;
	gdouble origin[3];
	gfloat at[3];
	gfloat height;

	world = world_of(self);
	plan = lf_sea_plan(self);
	if (plan == NULL)
		return 0.0f;
	lf_streaming_plan_world_to_engine(plan, world_x, world_z, at);
	if (lf_overworld_get_ground_height(lf_world_get_overworld(world), at[0], at[2], &height))
		return height;
	lf_streaming_plan_get_absolute_origin(plan, origin);
	/* U15.3: open water past the seabed: the ground under its depth */
	if (self->open_water != NULL && lf_sea_get_seabed(self) != NULL) {
		gdouble depth;

		if (self->open_water(world_x, world_z, &depth, self->open_water_data))
			return (gfloat)(lf_seabed_get_sea_level(lf_sea_get_seabed(self)) - depth - origin[1]);
	}
	if (lf_sea_get_seabed(self) == NULL)
		return 0.0f;
	return (gfloat)(lf_seabed_get_ground_height(lf_sea_get_seabed(self), world_x, world_z) - origin[1]);
}

gdouble
lf_sea_get_depth(
	LfSea   *self,
	gdouble  world_x,
	gdouble  world_z
){
	g_return_val_if_fail(LF_IS_SEA(self), 0.0);
	if (self->open_water != NULL) {
		gdouble depth;

		/* U15.3: the open ocean decides first */
		if (self->open_water(world_x, world_z, &depth, self->open_water_data))
			return MAX(depth, 0.0);
	}
	if (lf_sea_get_seabed(self) == NULL)
		return 0.0;
	return lf_seabed_get_depth(lf_sea_get_seabed(self), world_x, world_z);
}

void
lf_sea_set_open_water_func(
	LfSea              *self,
	LfSeaOpenWaterFunc  func,
	gpointer            user_data,
	GDestroyNotify      destroy
){
	GDestroyNotify old_destroy;
	gpointer old_data;

	g_return_if_fail(LF_IS_SEA(self));

	old_destroy = self->open_water_destroy;
	old_data = self->open_water_data;
	self->open_water = func;
	self->open_water_data = user_data;
	self->open_water_destroy = destroy;
	if (old_destroy != NULL)
		old_destroy(old_data);
}

LfSeaRegion
lf_sea_get_player_region(LfSea *self)
{
	gdouble x;
	gdouble z;

	g_return_val_if_fail(LF_IS_SEA(self), LF_SEA_REGION_LAND);
	if (lf_sea_get_seabed(self) == NULL || !lf_sea_get_player_world(self, &x, &z))
		return LF_SEA_REGION_LAND;
	if (self->open_water != NULL) {
		gdouble depth;

		if (self->open_water(x, z, &depth, self->open_water_data))
			return lf_seabed_region_for_depth(MAX(depth, 0.0));
	}
	return lf_seabed_get_region(lf_sea_get_seabed(self), x, z);
}

/* LfShipDepthFunc of the helm: the open water first, then the seabed */
static gdouble
seabed_depth(
	gdouble  world_x,
	gdouble  world_z,
	gpointer user_data
){
	return lf_sea_get_depth(LF_SEA(user_data), world_x, world_z);
}

/* ================================================================== */
/* The wind                                                           */
/* ================================================================== */

void
lf_sea_get_wind(
	LfSea  *self,
	LfWind *out
){
	LfWorldTime *clock;
	LfWeather *weather;
	LfWeatherType kind;
	gdouble hours;
	guint day;

	g_return_if_fail(LF_IS_SEA(self));
	g_return_if_fail(out != NULL);

	if (self->have_override) {
		*out = self->wind_override;
		return;
	}
	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	/*
	 * M15 integration (U15.4, U14.2 x U15.1): with weather.wind on and
	 * the session's atmosphere attached, the sails take the day's wind
	 * of lf_atmosphere_get_wind(), the one the flora sways in and the
	 * wind bed follows (downwind along world +X east and +Z south, which
	 * is the ships' yaw convention: 0 towards +Z, 90 towards +X).
	 * Otherwise the sea's own seeded field below.
	 */
	if (clock != NULL && lf_sea_config_bool(self, "weather-wind") &&
	    lf_atmosphere_get_for_session(self->session) != NULL) {
		gfloat wx;
		gfloat wz;
		gfloat speed;

		wx = 0.0f;
		wz = 0.0f;
		speed = lf_atmosphere_get_wind(lf_atmosphere_get_for_session(self->session),
		                               (gint64)(lf_world_time_to_classic(clock) / 1440u), &wx, &wz, NULL);
		if (isfinite(speed) && (wx != 0.0f || wz != 0.0f)) {
			gdouble gust;
			gdouble veer;

			/* the gaps unit: the day's wind gusts over minutes (it was
			 * steady through the day), the sea's own field's gusts */
			gust = lf_wind_get_gust((guint)lf_world_time_get_day_of_year(clock),
			                        (gdouble)lf_world_time_get_hour(clock) +
			                        (gdouble)lf_world_time_get_minute(clock) / 60.0 +
			                        (gdouble)lf_world_time_get_second(clock) / 3600.0, &veer);
			out->speed = MAX((gdouble)speed * gust, 0.0);
			out->towards = fmod(atan2((gdouble)wx, (gdouble)wz) * 180.0 / G_PI + veer + 720.0, 360.0);
			return;
		}
	}
	day = clock != NULL ? (guint)lf_world_time_get_day_of_year(clock) : 1u;
	hours = clock != NULL ? (gdouble)lf_world_time_get_hour(clock) +
	                        (gdouble)lf_world_time_get_minute(clock) / 60.0 +
	                        (gdouble)lf_world_time_get_second(clock) / 3600.0 : 12.0;
	weather = self->session != NULL ? lf_session_get_weather(self->session) : NULL;
	kind = weather != NULL ? lf_weather_get_weather(weather) : LF_WEATHER_TYPE_SUNNY;
	lf_wind_sample(self->session != NULL ? lf_session_get_seed(self->session) : 0u, day, hours, kind, out);
}

void
lf_sea_set_wind_override(
	LfSea        *self,
	const LfWind *wind
){
	g_return_if_fail(LF_IS_SEA(self));

	self->have_override = wind != NULL;
	if (wind != NULL) {
		self->wind_override = *wind;
		self->wind_override.speed = isfinite(wind->speed) ? MAX(wind->speed, 0.0) : 0.0;
		self->wind_override.towards = isfinite(wind->towards) ? fmod(fmod(wind->towards, 360.0) + 360.0, 360.0) : 0.0;
	}
}

/* ================================================================== */
/* The fleet                                                          */
/* ================================================================== */

GPtrArray *
lf_sea_get_ships(LfSea *self)
{
	GPtrArray *list;
	guint i;

	g_return_val_if_fail(LF_IS_SEA(self), NULL);

	list = g_ptr_array_new_with_free_func((GDestroyNotify)lf_ship_unref);
	for (i = 0; i < self->ships->len; i++)
		g_ptr_array_add(list, lf_ship_ref((LfShip *)g_ptr_array_index(self->ships, i)));
	return list;
}

LfShip *
lf_sea_find_ship(
	LfSea *self,
	guint  id
){
	guint i;

	g_return_val_if_fail(LF_IS_SEA(self), NULL);

	for (i = 0; i < self->ships->len; i++) {
		LfShip *ship;

		ship = (LfShip *)g_ptr_array_index(self->ships, i);
		if (ship->id == id)
			return ship;
	}
	return NULL;
}

guint
lf_sea_own_ship(
	LfSea         *self,
	const LfShip  *ship,
	GError       **error
){
	LfShip *copy;

	g_return_val_if_fail(LF_IS_SEA(self), 0);
	g_return_val_if_fail(ship != NULL, 0);

	if (!lf_sea_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Sailing is off (sea.enabled in the options).");
		return 0;
	}
	copy = lf_ship_copy(ship);
	copy->id = self->next_id++;
	g_ptr_array_add(self->ships, copy);
	emit_changed(self);
	return copy->id;
}

gboolean
lf_sea_remove_ship(
	LfSea   *self,
	guint    id,
	GError **error
){
	guint i;

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);

	if (id != 0 && id == self->helm) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are at her helm.");
		return FALSE;
	}
	for (i = 0; i < self->ships->len; i++) {
		if (((LfShip *)g_ptr_array_index(self->ships, i))->id == id) {
			g_ptr_array_remove_index(self->ships, i);
			emit_changed(self);
			return TRUE;
		}
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no ship %u", id);
	return FALSE;
}

guint
lf_sea_berth_taken(
	LfSea       *self,
	const gchar *harbour,
	guint        berth
){
	guint i;

	g_return_val_if_fail(LF_IS_SEA(self), 0);
	if (harbour == NULL)
		return 0;
	for (i = 0; i < self->ships->len; i++) {
		LfShip *ship;

		ship = (LfShip *)g_ptr_array_index(self->ships, i);
		if (ship->state == LF_SHIP_STATE_BERTHED && ship->harbour != NULL &&
		    strcmp(ship->harbour, harbour) == 0 && ship->berth == berth)
			return ship->id;
	}
	return 0;
}

/* ties @ship up at the berth (no checks) */
static void
tie_up(
	LfShip          *ship,
	const LfHarbour *harbour,
	guint            berth
){
	gdouble yaw;

	(void)lf_harbour_get_place(harbour, LF_HARBOUR_PLACE_BERTH, berth, &ship->world_x, &ship->world_z, &yaw);
	ship->heading = yaw;
	ship->state = LF_SHIP_STATE_BERTHED;
	ship->speed = 0.0;
	ship->sail = 0.0;
	ship->rudder = 0.0;
	g_free(ship->harbour);
	ship->harbour = g_strdup(harbour->id);
	ship->berth = berth;
}

gboolean
lf_sea_berth_ship(
	LfSea        *self,
	guint         id,
	const gchar  *harbour,
	guint         berth,
	GError      **error
){
	LfHarbour *place;
	LfShip *ship;
	guint taken;

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);

	ship = lf_sea_find_ship(self, id);
	if (ship == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no ship %u", id);
		return FALSE;
	}
	place = harbour != NULL ? lf_sea_find_harbour(self, harbour) : NULL;
	if (place == NULL || berth >= place->n_berths) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no berth %u at harbour %s", berth,
		            harbour != NULL ? harbour : "(none)");
		return FALSE;
	}
	if (id == self->helm) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are at her helm.");
		return FALSE;
	}
	taken = lf_sea_berth_taken(self, place->id, berth);
	if (taken != 0 && taken != id) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That berth is taken.");
		return FALSE;
	}
	tie_up(ship, place, berth);
	emit_changed(self);
	return TRUE;
}

gboolean
lf_sea_place_ship(
	LfSea    *self,
	guint     id,
	gdouble   world_x,
	gdouble   world_z,
	gdouble   heading,
	GError  **error
){
	LfShip *ship;
	gdouble draft;

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);

	ship = lf_sea_find_ship(self, id);
	if (ship == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no ship %u", id);
		return FALSE;
	}
	if (!isfinite(world_x) || !isfinite(world_z) || !isfinite(heading)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a position is not a number");
		return FALSE;
	}
	draft = lf_ship_get_draft(self->table, ship);
	if (lf_sea_get_depth(self, world_x, world_z) < draft + LF_SHIP_KEEL_CLEARANCE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The water there is too shallow for her.");
		return FALSE;
	}
	ship->world_x = world_x;
	ship->world_z = world_z;
	ship->heading = fmod(fmod(heading, 360.0) + 360.0, 360.0);
	ship->speed = 0.0;
	ship->state = id == self->helm ? LF_SHIP_STATE_SAILING : LF_SHIP_STATE_ANCHORED;
	g_clear_pointer(&ship->harbour, g_free);
	emit_changed(self);
	return TRUE;
}

/* ================================================================== */
/* Harbours                                                           */
/* ================================================================== */

LfHarbour *
lf_sea_get_harbour(
	LfSea *self,
	gint   map_x,
	gint   map_y
){
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfHarbour *harbour;
	gpointer key;

	g_return_val_if_fail(LF_IS_SEA(self), NULL);

	if (map_x < 0 || map_y < 0 || map_x >= LF_MAP_PIXEL_WIDTH || map_y >= LF_MAP_PIXEL_HEIGHT)
		return NULL;
	if (!lf_sea_config_bool(self, "sea-harbours"))
		return NULL;
	key = GINT_TO_POINTER(map_y * LF_MAP_PIXEL_WIDTH + map_x + 1);
	harbour = (LfHarbour *)g_hash_table_lookup(self->harbours, key);
	if (harbour != NULL || g_hash_table_contains(self->no_harbour, key))
		return harbour;
	world = world_of(self);
	if (world == NULL || lf_world_get_maps(world) == NULL || lf_sea_get_seabed(self) == NULL)
		return NULL;
	harbour = lf_harbour_lay_out(lf_sea_get_seabed(self), self->table, lf_world_get_maps(world),
	                             self->session != NULL ?
	                             lf_world_data_get_for_vfs(lf_session_get_vfs(self->session)) : NULL,
	                             map_x, map_y, &error);
	if (harbour == NULL) {
		if (!g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND))
			g_debug("sea: no harbour at %d,%d: %s", map_x, map_y, error->message);
		g_hash_table_add(self->no_harbour, key);
		return NULL;
	}
	g_hash_table_insert(self->harbours, key, harbour);
	return harbour;
}

LfHarbour *
lf_sea_find_harbour(
	LfSea       *self,
	const gchar *id
){
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_SEA(self), NULL);
	if (id == NULL || sscanf(id, "%d,%d", &x, &y) != 2)
		return NULL;
	return lf_sea_get_harbour(self, x, y);
}

GPtrArray *
lf_sea_get_harbours_near(
	LfSea   *self,
	gdouble  world_x,
	gdouble  world_z
){
	GPtrArray *list;
	gint px;
	gint py;
	gint dx;
	gint dy;

	g_return_val_if_fail(LF_IS_SEA(self), NULL);

	list = g_ptr_array_new_with_free_func((GDestroyNotify)lf_harbour_unref);
	if (!isfinite(world_x) || !isfinite(world_z))
		return list;
	px = (gint)floor(world_x / (gdouble)LF_WORLD_MAP_TERRAIN_DIM);
	py = (LF_MAP_PIXEL_HEIGHT - 1) - (gint)floor(world_z / (gdouble)LF_WORLD_MAP_TERRAIN_DIM);
	/* a port town's port may lie kilometres from it: the towns of a
	 * wider square, their harbours kept when their quay is near */
	for (dy = -HARBOUR_SCAN; dy <= HARBOUR_SCAN; dy++) {
		for (dx = -HARBOUR_SCAN; dx <= HARBOUR_SCAN; dx++) {
			LfHarbour *harbour;

			harbour = lf_sea_get_harbour(self, px + dx, py + dy);
			if (harbour != NULL && hypot(harbour->quay[0] - world_x, harbour->quay[1] - world_z) <=
			                       HARBOUR_NEAR * (gdouble)LF_WORLD_MAP_TERRAIN_DIM)
				g_ptr_array_add(list, lf_harbour_ref(harbour));
		}
	}
	return list;
}

gboolean
lf_sea_find_place(
	LfSea           *self,
	gdouble          reach,
	LfHarbour      **out_harbour,
	LfHarbourPlace  *out_place,
	guint           *out_index
){
	g_autoptr(GPtrArray) near = NULL;
	gdouble x;
	gdouble z;
	guint i;

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);

	if (!lf_sea_is_enabled(self) || !lf_sea_get_player_world(self, &x, &z))
		return FALSE;
	near = lf_sea_get_harbours_near(self, x, z);
	for (i = 0; i < near->len; i++) {
		LfHarbour *harbour;

		harbour = (LfHarbour *)g_ptr_array_index(near, i);
		if (lf_harbour_find_place(harbour, x, z, reach, out_place, out_index)) {
			if (out_harbour != NULL)
				*out_harbour = lf_sea_find_harbour(self, harbour->id);
			return TRUE;
		}
	}
	return FALSE;
}

/* the harbour named, or the one the player is at (NULL when none) */
static LfHarbour *
harbour_here(
	LfSea       *self,
	const gchar *id
){
	LfHarbour *harbour;

	if (id != NULL)
		return lf_sea_find_harbour(self, id);
	harbour = NULL;
	if (!lf_sea_find_place(self, HERE_REACH, &harbour, NULL, NULL))
		return NULL;
	return harbour;
}

/* ================================================================== */
/* The helm                                                           */
/* ================================================================== */

guint
lf_sea_get_helm_ship(LfSea *self)
{
	g_return_val_if_fail(LF_IS_SEA(self), 0);
	return self->helm;
}

gboolean
lf_sea_get_anchor(LfSea *self)
{
	g_return_val_if_fail(LF_IS_SEA(self), FALSE);
	return self->helm != 0 && self->anchor;
}

gboolean
lf_sea_set_anchor(
	LfSea    *self,
	gboolean  down
){
	LfShip *ship;

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);

	ship = lf_sea_find_ship(self, self->helm);
	if (ship == NULL)
		return FALSE;
	if (self->anchor != (down != FALSE)) {
		self->anchor = down != FALSE;
		say(self, self->anchor ? "You drop the anchor." : "You weigh the anchor.");
	}
	ship->state = self->anchor ? LF_SHIP_STATE_ANCHORED : LF_SHIP_STATE_SAILING;
	emit_changed(self);
	return TRUE;
}

gboolean
lf_sea_set_sail(
	LfSea   *self,
	gdouble  sail
){
	LfShip *ship;

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);

	ship = lf_sea_find_ship(self, self->helm);
	if (ship == NULL || lf_ship_table_get_ship_type(self->table, ship->klass)->rig == LF_SHIP_RIG_NONE ||
	    !isfinite(sail))
		return FALSE;
	ship->sail = CLAMP(sail, 0.0, 1.0);
	return TRUE;
}

gboolean
lf_sea_get_deck_position(
	LfSea   *self,
	guint    id,
	gfloat  *out_feet
){
	const LfShipType *type;
	LfShip *ship;
	gdouble x;
	gdouble z;
	gfloat sea_y;

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);
	g_return_val_if_fail(out_feet != NULL, FALSE);

	ship = lf_sea_find_ship(self, id);
	if (ship == NULL || !lf_sea_get_sea_level(self, &sea_y))
		return FALSE;
	type = lf_ship_table_get_ship_type(self->table, ship->klass);
	/* the helm: abaft the middle (a boat's thwart, a ship's quarterdeck) */
	lf_ship_get_point(ship, -type->length * (ship->klass == LF_SHIP_CLASS_ROWBOAT ? 0.15 : 0.32), 0.0, &x, &z);
	return lf_sea_world_to_engine(self, x, z,
	                              sea_y + (gfloat)lf_ship_get_freeboard(self->table, ship) +
	                              (ship->klass >= LF_SHIP_CLASS_COG ? 1.2f : 0.0f), out_feet);
}

/* the player onto @ship's deck */
static void
stand_at_helm(
	LfSea   *self,
	LfShip  *ship,
	gboolean teleport
){
	gfloat feet[3];

	if (!lf_sea_get_deck_position(self, ship->id, feet))
		return;
	if (teleport)
		lf_session_teleport_player(self->session, feet);
	else
		lf_player_motor_set_position(lf_session_get_player_motor(self->session), feet);
}

/* the ship within reach of the player's feet (her hull or her berth) */
static LfShip *
ship_in_reach(LfSea *self)
{
	LfHarbour *harbour;
	LfHarbourPlace place;
	gdouble x;
	gdouble z;
	guint index;
	guint i;

	if (!lf_sea_get_player_world(self, &x, &z))
		return NULL;
	/* at a quay's foot: the first ship berthed there; at a berth, hers */
	harbour = NULL;
	if (lf_sea_find_place(self, LF_SEA_REACH, &harbour, &place, &index) &&
	    (place == LF_HARBOUR_PLACE_QUAY || place == LF_HARBOUR_PLACE_BERTH)) {
		for (i = 0; i < harbour->n_berths; i++) {
			guint id;

			if (place == LF_HARBOUR_PLACE_BERTH && i != index)
				continue;
			id = lf_sea_berth_taken(self, harbour->id, i);
			if (id != 0)
				return lf_sea_find_ship(self, id);
		}
	}
	/* her hull: within reach of her middle line */
	for (i = 0; i < self->ships->len; i++) {
		const LfShipType *type;
		LfShip *ship;
		gdouble along;
		gdouble across;
		gdouble dx;
		gdouble dz;
		gdouble rad;

		ship = (LfShip *)g_ptr_array_index(self->ships, i);
		if (ship->state == LF_SHIP_STATE_WRECKED)
			continue;
		type = lf_ship_table_get_ship_type(self->table, ship->klass);
		dx = (x - ship->world_x) / UNITS;
		dz = -(z - ship->world_z) / UNITS;    /* engine Z runs south */
		rad = ship->heading * G_PI / 180.0;
		along = dx * sin(rad) + dz * cos(rad);
		across = -dx * cos(rad) + dz * sin(rad);
		if (fabs(along) <= type->length * 0.5 + LF_SEA_REACH && fabs(across) <= type->beam * 0.5 + LF_SEA_REACH)
			return ship;
	}
	return NULL;
}

gboolean
lf_sea_board(
	LfSea   *self,
	guint    id,
	GError **error
){
	LfShip *ship;
	LfShip *near;
	g_autofree gchar *line = NULL;

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);

	if (!lf_sea_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Sailing is off (sea.enabled in the options).");
		return FALSE;
	}
	if (lf_sea_plan(self) == NULL || lf_sea_get_seabed(self) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no sea here.");
		return FALSE;
	}
	if (self->helm != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are at a helm already.");
		return FALSE;
	}
	near = ship_in_reach(self);
	ship = id != 0 ? lf_sea_find_ship(self, id) : near;
	if (ship == NULL) {
		g_set_error(error, LF_ERROR, id != 0 ? LF_ERROR_NOT_FOUND : LF_ERROR_NOT_ALLOWED,
		            id != 0 ? "You own no such ship." : "No ship of yours is within reach.");
		return FALSE;
	}
	if (ship != near) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The %s is not within reach.", ship->name);
		return FALSE;
	}
	if (ship->state == LF_SHIP_STATE_WRECKED) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The %s is a wreck.", ship->name);
		return FALSE;
	}

	/* --- she casts off: under way, furled, the anchor up --- */
	ship->state = LF_SHIP_STATE_SAILING;
	ship->speed = 0.0;
	ship->sail = 0.0;
	g_clear_pointer(&ship->harbour, g_free);
	self->helm = ship->id;
	self->anchor = FALSE;
	self->aground = FALSE;
	self->jump_held = TRUE;   /* the press that boarded drops no anchor */
	stand_at_helm(self, ship, TRUE);
	sync_from_ship(self);
	line = g_strdup_printf("You take the helm of the %s.", ship->name);
	say(self, line);
	emit_changed(self);
	return TRUE;
}

/* a free berth within @reach metres of the ship, or none */
static gboolean
free_berth_near(
	LfSea       *self,
	LfShip      *ship,
	gdouble      reach,
	LfHarbour  **out_harbour,
	guint       *out_berth
){
	g_autoptr(GPtrArray) near = NULL;
	gdouble best;
	gboolean found;
	guint i;
	guint j;

	near = lf_sea_get_harbours_near(self, ship->world_x, ship->world_z);
	best = reach * UNITS;
	found = FALSE;
	for (i = 0; i < near->len; i++) {
		LfHarbour *harbour;

		harbour = (LfHarbour *)g_ptr_array_index(near, i);
		for (j = 0; j < harbour->n_berths; j++) {
			gdouble x;
			gdouble z;
			gdouble d;

			if (lf_sea_berth_taken(self, harbour->id, j) != 0)
				continue;
			(void)lf_harbour_get_place(harbour, LF_HARBOUR_PLACE_BERTH, j, &x, &z, NULL);
			d = hypot(x - ship->world_x, z - ship->world_z);
			if (d <= best) {
				best = d;
				found = TRUE;
				*out_harbour = lf_sea_find_harbour(self, harbour->id);
				*out_berth = j;
			}
		}
	}
	return found;
}

/* the player at a world point on the ground (or in the water at @swim) */
static void
put_player(
	LfSea   *self,
	gdouble  world_x,
	gdouble  world_z,
	gboolean swim
){
	gfloat feet[3];
	gfloat sea_y;

	if (!lf_sea_world_to_engine(self, world_x, world_z, 0.0f, feet))
		return;
	if (swim && lf_sea_get_sea_level(self, &sea_y))
		feet[1] = sea_y - 1.2f;
	else
		feet[1] = lf_sea_ground_engine_y(self, world_x, world_z) + 0.05f;
	lf_session_teleport_player(self->session, feet);
}

gboolean
lf_sea_leave_helm(
	LfSea   *self,
	GError **error
){
	g_autofree gchar *line = NULL;
	const LfShipType *type;
	LfHarbour *harbour;
	LfShip *ship;
	guint berth;
	guint k;

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);

	ship = lf_sea_find_ship(self, self->helm);
	if (ship == NULL) {
		self->helm = 0;
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are not at a helm.");
		return FALSE;
	}
	type = lf_ship_table_get_ship_type(self->table, ship->klass);
	self->helm = 0;
	sync_from_ship(self);

	/* --- a free berth near: she docks, the player steps ashore --- */
	harbour = NULL;
	berth = 0;
	if (ship->state != LF_SHIP_STATE_WRECKED &&
	    free_berth_near(self, ship, LF_SEA_DOCK_REACH + type->length * 0.5, &harbour, &berth)) {
		tie_up(ship, harbour, berth);
		put_player(self, harbour->quay[0], harbour->quay[1], FALSE);
		line = g_strdup_printf("You tie the %s up at %s's quay.", ship->name, harbour->name);
		say(self, line);
		emit_changed(self);
		return TRUE;
	}

	/* --- anchored where she is --- */
	if (ship->state != LF_SHIP_STATE_WRECKED)
		ship->state = LF_SHIP_STATE_ANCHORED;
	ship->speed = 0.0;
	ship->sail = 0.0;

	/* --- the shore beside her: wade ashore --- */
	for (k = 0; k < 16; k++) {
		gdouble metres;
		gdouble yaw;

		yaw = ship->heading + 90.0 + (gdouble)k * 22.5;
		for (metres = type->beam * 0.5 + 1.0; metres <= type->beam * 0.5 + ASHORE_REACH; metres += 2.0) {
			gdouble rad;
			gdouble x;
			gdouble z;

			rad = yaw * G_PI / 180.0;
			x = ship->world_x + sin(rad) * metres * UNITS;
			z = ship->world_z - cos(rad) * metres * UNITS;
			if (lf_sea_get_depth(self, x, z) <= 0.0) {
				put_player(self, x, z, FALSE);
				say(self, "You drop anchor and wade ashore.");
				emit_changed(self);
				return TRUE;
			}
		}
	}

	/* --- else over her side into the sea --- */
	{
		gdouble x;
		gdouble z;

		lf_ship_get_point(ship, 0.0, type->beam * 0.5 + 1.5, &x, &z);
		put_player(self, x, z, TRUE);
	}
	say(self, ship->state == LF_SHIP_STATE_WRECKED ? "You swim clear of the wreck." :
	          "You drop anchor and go over the side.");
	emit_changed(self);
	return TRUE;
}

void
lf_sea_release_helm(LfSea *self)
{
	g_return_if_fail(LF_IS_SEA(self));

	if (self->helm == 0)
		return;
	self->helm = 0;
	self->aground = FALSE;
	sync_from_ship(self);
	emit_changed(self);
}

gboolean
lf_sea_helm_can_dock(LfSea *self)
{
	const LfShipType *type;
	LfHarbour *harbour;
	LfShip *ship;
	guint berth;

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);

	ship = lf_sea_find_ship(self, self->helm);
	if (ship == NULL || ship->state == LF_SHIP_STATE_WRECKED)
		return FALSE;
	type = lf_ship_table_get_ship_type(self->table, ship->klass);
	harbour = NULL;
	berth = 0;
	return free_berth_near(self, ship, LF_SEA_DOCK_REACH + type->length * 0.5, &harbour, &berth);
}

/*
 * helm_filter:
 * The session's input filter: at the helm the keys steer the ship.
 * Forward / Back row (a ship without oars: set and take in the sails),
 * with Run held they set and take in the sails, Strafe (and Turn) left
 * and right put the helm over, Jump drops or weighs the anchor.  The
 * player is carried at the helm; the look turns with the ship.
 */
static gboolean
helm_filter(
	LfSession          *session,
	const LfMotorInput *input,
	gdouble             delta,
	gpointer            user_data
){
	g_autofree gchar *line = NULL;
	const LfShipType *type;
	LfShipControls controls;
	LfShipStepFlags flags;
	LfSea *self;
	LfShip *ship;
	LfWind wind;
	gdouble before;
	gfloat yaw;
	gfloat pitch;

	(void)session;
	self = LF_SEA(user_data);
	if (self->helm == 0)
		return FALSE;
	ship = lf_sea_find_ship(self, self->helm);
	if (ship == NULL || !lf_sea_is_enabled(self) || lf_sea_plan(self) == NULL || lf_sea_get_seabed(self) == NULL) {
		/* the ship or the sea went away: the helm is gone */
		self->helm = 0;
		emit_changed(self);
		return FALSE;
	}
	type = lf_ship_table_get_ship_type(self->table, ship->klass);

	/* --- the keys --- */
	memset(&controls, 0, sizeof(controls));
	controls.helm = CLAMP((gdouble)input->right, -1.0, 1.0);
	if (input->run || type->oars <= 0.0)
		controls.sail = CLAMP((gdouble)input->forward, -1.0, 1.0);
	else
		controls.oars = CLAMP((gdouble)input->forward, -1.0, 1.0);
	if ((input->jump || input->jump_held) && !self->jump_held)
		(void)lf_sea_set_anchor(self, !self->anchor);
	self->jump_held = input->jump || input->jump_held;
	controls.anchored = self->anchor;

	/* --- the step --- */
	lf_sea_get_wind(self, &wind);
	before = ship->heading;
	flags = lf_ship_step(self->table, ship, &wind, &controls, delta, seabed_depth, self);
	if ((flags & LF_SHIP_STEP_AGROUND) != 0) {
		if (!self->aground) {
			line = g_strdup_printf((flags & LF_SHIP_STEP_DAMAGED) != 0 ?
			                       "The %s strikes the ground!" : "The %s runs aground.", ship->name);
			say(self, line);
		}
		self->aground = TRUE;
	} else if ((flags & LF_SHIP_STEP_MOVED) != 0 && fabs(ship->speed) > 0.05) {
		self->aground = FALSE;
	}
	if ((flags & LF_SHIP_STEP_WRECKED) != 0) {
		g_clear_pointer(&line, g_free);
		line = g_strdup_printf("The %s breaks up!", ship->name);
		say(self, line);
		(void)lf_sea_leave_helm(self, NULL);
		return TRUE;
	}
	if (ship->state != LF_SHIP_STATE_WRECKED)
		ship->state = self->anchor ? LF_SHIP_STATE_ANCHORED : LF_SHIP_STATE_SAILING;

	/* --- the player rides at the helm, the look turning with her --- */
	stand_at_helm(self, ship, FALSE);
	if (self->helm_input != NULL)
		self->helm_input(self, input, delta, self->helm_input_data);
	if (ship->heading != before) {
		lf_session_get_player_look(self->session, &yaw, &pitch);
		lf_session_set_player_look(self->session, yaw + (gfloat)(ship->heading - before), pitch);
	}
	return TRUE;
}

gchar *
lf_sea_describe_helm(LfSea *self)
{
	static const gchar * const compass[] = { "S", "SW", "W", "NW", "N", "NE", "E", "SE" };
	LfShip *ship;
	LfWind wind;
	gdouble from;
	guint point;

	g_return_val_if_fail(LF_IS_SEA(self), NULL);

	ship = lf_sea_find_ship(self, self->helm);
	if (ship == NULL)
		return NULL;
	lf_sea_get_wind(self, &wind);
	/* the compass point the wind comes from (yaw 0 looks south, 90 east) */
	from = fmod(wind.towards + 180.0, 360.0);
	point = (guint)floor(fmod(360.0 - from + 22.5, 360.0) / 45.0) % 8u;
	return g_strdup_printf("%s  %.1f kn  sail %d%%%s  wind %s %.0f m/s  hull %.0f/%.0f",
	                       ship->name, ship->speed * 1.943844, (gint)floor(ship->sail * 100.0 + 0.5),
	                       self->anchor ? "  anchored" : "", compass[point], wind.speed, ship->hull,
	                       lf_ship_get_max_hull(self->table, ship));
}

/* ================================================================== */
/* Lighthouses                                                        */
/* ================================================================== */

gboolean
lf_sea_lighthouses_lit(LfSea *self)
{
	LfWorldTime *clock;

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);
	if (!lf_sea_is_enabled(self) || !lf_sea_config_bool(self, "sea-lighthouses"))
		return FALSE;
	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	return clock != NULL && (lf_world_time_is_city_lights_on(clock) || lf_world_time_is_night(clock));
}

LfHarbour *
lf_sea_get_nearest_lighthouse(
	LfSea   *self,
	gdouble  world_x,
	gdouble  world_z,
	gdouble *out_bearing,
	gdouble *out_distance
){
	g_autoptr(GPtrArray) near = NULL;
	LfHarbour *best;
	gdouble best_d;
	guint i;

	g_return_val_if_fail(LF_IS_SEA(self), NULL);

	if (!lf_sea_config_bool(self, "sea-lighthouses"))
		return NULL;
	near = lf_sea_get_harbours_near(self, world_x, world_z);
	best = NULL;
	best_d = G_MAXDOUBLE;
	for (i = 0; i < near->len; i++) {
		LfHarbour *harbour;
		gdouble d;

		harbour = (LfHarbour *)g_ptr_array_index(near, i);
		d = hypot(harbour->lighthouse[0] - world_x, harbour->lighthouse[1] - world_z);
		if (d < best_d) {
			best_d = d;
			best = harbour;
		}
	}
	if (best == NULL)
		return NULL;
	if (out_distance != NULL)
		*out_distance = best_d / UNITS;
	if (out_bearing != NULL) {
		gdouble east;
		gdouble south;

		east = best->lighthouse[0] - world_x;
		south = -(best->lighthouse[1] - world_z);
		*out_bearing = fmod(atan2(east, south) * 180.0 / G_PI + 360.0, 360.0);
	}
	return lf_sea_find_harbour(self, best->id);
}

/* ================================================================== */
/* The harbours' trades                                               */
/* ================================================================== */

static LfSeaOffer *
offer_new(
	LfSeaOfferAction  action,
	gchar            *label,
	gint              price,
	guint             ship,
	gboolean          available
){
	LfSeaOffer *offer;

	offer = g_new0(LfSeaOffer, 1);
	offer->ref_count = 1;
	offer->action = action;
	offer->label = label;
	offer->price = price;
	offer->ship = ship;
	offer->available = available;
	return offer;
}

static gint
gold_of(LfSea *self)
{
	if (self->session == NULL || lf_session_get_player(self->session) == NULL)
		return 0;
	return lf_economy_gold_amount(self->session);
}

static gboolean
has_free_berth(
	LfSea     *self,
	LfHarbour *harbour,
	guint     *out_berth
){
	guint i;

	for (i = 0; i < harbour->n_berths; i++) {
		if (lf_sea_berth_taken(self, harbour->id, i) == 0) {
			if (out_berth != NULL)
				*out_berth = i;
			return TRUE;
		}
	}
	return FALSE;
}

GPtrArray *
lf_sea_get_offers(
	LfSea        *self,
	const gchar  *harbour_id,
	LfSeaService  service
){
	GPtrArray *offers;
	LfHarbour *harbour;
	gint gold;
	guint i;

	g_return_val_if_fail(LF_IS_SEA(self), NULL);

	offers = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_offer_unref);
	harbour = lf_sea_is_enabled(self) ? harbour_here(self, harbour_id) : NULL;
	if (harbour == NULL)
		return offers;
	gold = gold_of(self);

	/* --- the shipyard: new ships first --- */
	if (service == LF_SEA_SERVICE_SHIPYARD) {
		gboolean room;

		room = has_free_berth(self, harbour, NULL);
		for (i = 0; i < LF_SHIP_CLASS_COUNT; i++) {
			const LfShipType *type;
			LfSeaOffer *offer;

			type = lf_ship_table_get_ship_type(self->table, (LfShipClass)i);
			offer = offer_new(LF_SEA_OFFER_BUY, g_strdup_printf("Buy a %s (%d gold)", type->name, type->price),
			                  type->price, 0, room && gold >= type->price);
			offer->klass = (LfShipClass)i;
			g_ptr_array_add(offers, offer);
		}
	}

	/* --- then what each ship berthed here can have --- */
	for (i = 0; i < self->ships->len; i++) {
		const LfShipType *type;
		LfShip *ship;
		guint u;

		ship = (LfShip *)g_ptr_array_index(self->ships, i);
		if (ship->state != LF_SHIP_STATE_BERTHED || ship->harbour == NULL || strcmp(ship->harbour, harbour->id) != 0)
			continue;
		type = lf_ship_table_get_ship_type(self->table, ship->klass);
		if (service == LF_SEA_SERVICE_SHIPYARD) {
			gint cost;

			cost = lf_ship_get_repair_cost(self->table, ship);
			if (cost > 0)
				g_ptr_array_add(offers, offer_new(LF_SEA_OFFER_REPAIR,
				                                  g_strdup_printf("Mend the %s's hull (%d gold)", ship->name, cost),
				                                  cost, ship->id, gold >= cost));
			for (u = 0; u < LF_SHIP_UPGRADE_COUNT; u++) {
				LfSeaOffer *offer;

				cost = lf_ship_get_upgrade_cost(self->table, ship, (LfShipUpgrade)u);
				if (cost < 0)
					continue;
				offer = offer_new(LF_SEA_OFFER_UPGRADE,
				                  g_strdup_printf("%s: a better %s, level %u (%d gold)", ship->name,
				                                  lf_enum_to_nick(LF_TYPE_SHIP_UPGRADE, (gint)u),
				                                  ship->upgrades[u] + 1u, cost),
				                  cost, ship->id, gold >= cost);
				offer->upgrade = (LfShipUpgrade)u;
				g_ptr_array_add(offers, offer);
			}
			cost = lf_ship_get_resale_value(self->table, ship);
			g_ptr_array_add(offers, offer_new(LF_SEA_OFFER_SELL,
			                                  g_strdup_printf("Sell the %s (%d gold)", ship->name, cost),
			                                  -cost, ship->id, TRUE));
		} else {
			gint fee;
			guint room;
			LfSeaOffer *offer;

			fee = lf_ship_table_get_crew_fee(self->table);
			room = type->crew_max > ship->crew ? type->crew_max - ship->crew : 0u;
			offer = offer_new(LF_SEA_OFFER_HIRE,
			                  g_strdup_printf("%s (%u of %u hands): hire one (%d gold)", ship->name, ship->crew,
			                                  type->crew_max, fee),
			                  fee, ship->id, room > 0 && gold >= fee);
			offer->count = 1;
			g_ptr_array_add(offers, offer);
			if (room > 1) {
				guint count;

				count = MIN(room, 5u);
				offer = offer_new(LF_SEA_OFFER_HIRE,
				                  g_strdup_printf("%s: hire %u (%d gold)", ship->name, count, fee * (gint)count),
				                  fee * (gint)count, ship->id, gold >= fee * (gint)count);
				offer->count = count;
				g_ptr_array_add(offers, offer);
			}
			offer = offer_new(LF_SEA_OFFER_DISMISS, g_strdup_printf("%s: pay one hand off", ship->name), 0,
			                  ship->id, ship->crew > 0);
			offer->count = 1;
			g_ptr_array_add(offers, offer);
		}
	}
	return offers;
}

static gboolean
pay(
	LfSea   *self,
	gint     price,
	GError **error
){
	if (price <= 0)
		return TRUE;
	if (gold_of(self) < price) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You do not have enough gold.");
		return FALSE;
	}
	(void)lf_economy_deduct_gold(self->session, price);
	return TRUE;
}

gboolean
lf_sea_take_offer(
	LfSea         *self,
	const gchar   *harbour_id,
	LfSeaService   service,
	guint          index,
	GError       **error
){
	g_autoptr(GPtrArray) offers = NULL;
	g_autofree gchar *line = NULL;
	LfHarbour *harbour;
	LfSeaOffer *offer;
	LfShip *ship;

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);

	offers = lf_sea_get_offers(self, harbour_id, service);
	if (index >= offers->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no offer %u here", index);
		return FALSE;
	}
	offer = (LfSeaOffer *)g_ptr_array_index(offers, index);
	harbour = harbour_here(self, harbour_id);
	ship = offer->ship != 0 ? lf_sea_find_ship(self, offer->ship) : NULL;
	if (harbour == NULL || (offer->ship != 0 && ship == NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the offer is stale");
		return FALSE;
	}

	switch (offer->action) {
	case LF_SEA_OFFER_BUY: {
		g_autoptr(LfShip) bought = NULL;
		g_autofree gchar *name = NULL;
		const LfShipType *type;
		guint berth;
		guint id;

		if (!has_free_berth(self, harbour, &berth)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Every berth here is taken.");
			return FALSE;
		}
		if (!pay(self, offer->price, error))
			return FALSE;
		type = lf_ship_table_get_ship_type(self->table, offer->klass);
		name = g_strdup_printf("%s of %s", type->name, harbour->name);
		bought = lf_ship_new(self->table, offer->klass, name);
		id = lf_sea_own_ship(self, bought, error);
		if (id == 0)
			return FALSE;
		tie_up(lf_sea_find_ship(self, id), harbour, berth);
		line = g_strdup_printf("The %s is yours; she lies at berth %u.", name, berth + 1u);
		break;
	}
	case LF_SEA_OFFER_REPAIR:
		if (!pay(self, offer->price, error))
			return FALSE;
		ship->hull = lf_ship_get_max_hull(self->table, ship);
		line = g_strdup_printf("The shipwrights mend the %s.", ship->name);
		break;
	case LF_SEA_OFFER_UPGRADE: {
		gdouble before;

		if (lf_ship_get_upgrade_cost(self->table, ship, offer->upgrade) < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "She has the best there is.");
			return FALSE;
		}
		if (!pay(self, offer->price, error))
			return FALSE;
		before = lf_ship_get_max_hull(self->table, ship);
		ship->upgrades[offer->upgrade]++;
		/* a stouter hull is a sound one: the new planks are whole */
		if (offer->upgrade == LF_SHIP_UPGRADE_HULL)
			ship->hull += lf_ship_get_max_hull(self->table, ship) - before;
		line = g_strdup_printf("The %s is refitted.", ship->name);
		break;
	}
	case LF_SEA_OFFER_SELL:
		if (ship->id == self->helm) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are at her helm.");
			return FALSE;
		}
		line = g_strdup_printf("You sell the %s.", ship->name);
		if (self->session != NULL && lf_session_get_player(self->session) != NULL && offer->price < 0)
			(void)lf_economy_pay_player(self->session, -offer->price);
		(void)lf_sea_remove_ship(self, ship->id, NULL);
		ship = NULL;
		break;
	case LF_SEA_OFFER_HIRE: {
		const LfShipType *type;

		type = lf_ship_table_get_ship_type(self->table, ship->klass);
		if (ship->crew + offer->count > type->crew_max) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "She has no room for more hands.");
			return FALSE;
		}
		if (!pay(self, offer->price, error))
			return FALSE;
		ship->crew += offer->count;
		line = g_strdup_printf("%u %s sign on the %s.", offer->count, offer->count == 1 ? "hand" : "hands",
		                       ship->name);
		break;
	}
	case LF_SEA_OFFER_DISMISS:
		if (ship->crew < offer->count) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "She has no hands to pay off.");
			return FALSE;
		}
		ship->crew -= offer->count;
		line = g_strdup_printf("A hand leaves the %s.", ship->name);
		break;
	default:
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "an unknown offer");
		return FALSE;
	}
	if (self->session != NULL && lf_session_get_player(self->session) != NULL &&
	    (offer->action == LF_SEA_OFFER_SELL || offer->price > 0))
		lf_economy_inventory_changed(self->session, "sea", NULL);
	say(self, line);
	emit_changed(self);
	return TRUE;
}

/* ================================================================== */
/* Deep water                                                         */
/* ================================================================== */

/* the pixels whose terrain the seabed changes: the coast's (sea or shore) */
static gboolean
coastal_pixel(
	gint     map_x,
	gint     map_y,
	gpointer user_data
){
	return lf_seabed_classify_pixel(LF_SEABED(user_data), map_x, map_y) != LF_COAST_INLAND;
}

/* the overworld hides the Crux entrance while the player is at a helm */
static void
sync_from_ship(LfSea *self)
{
	LfWorld *world;

	world = world_of(self);
	if (world == NULL || lf_world_get_overworld(world) == NULL)
		return;
	lf_overworld_set_from_ship(lf_world_get_overworld(world), lf_sea_get_helm_ship(self) != 0);
}

/* the seabed on the terrain sampler while sea.deep-water is on */
static void
apply_seabed(LfSea *self)
{
	LfWorld *world;
	LfTerrainSampler *sampler;
	g_autoptr(LfSeabed) current = NULL;
	gboolean want;
	gboolean changed;

	changed = FALSE;
	world = world_of(self);
	if (world == NULL || lf_world_get_overworld(world) == NULL)
		return;
	sync_from_ship(self);
	sampler = lf_overworld_get_sampler(lf_world_get_overworld(world));
	want = deep_water(self) && lf_sea_get_seabed(self) != NULL;
	current = lf_terrain_sampler_get_seabed(sampler);
	if ((want && current != self->seabed) || (!want && current != NULL && current == self->seabed)) {
		/* the gaps unit: the terrain already built keeps the old ground
		 * until it streams in again; the coast's pixels are built again
		 * now (the streaming loads them nearest first) */
		changed = self->seabed != NULL &&
		          lf_overworld_reload_pixels(lf_world_get_overworld(world), coastal_pixel, self->seabed) > 0;
	}
	if (want && current != self->seabed) {
		lf_terrain_sampler_set_seabed(sampler, self->seabed);
		if (self->sampler != sampler) {
			if (self->sampler != NULL)
				g_object_remove_weak_pointer(G_OBJECT(self->sampler), (gpointer *)&self->sampler);
			self->sampler = sampler;
			g_object_add_weak_pointer(G_OBJECT(sampler), (gpointer *)&self->sampler);
		}
	} else if (!want && current != NULL && current == self->seabed) {
		lf_terrain_sampler_set_seabed(sampler, NULL);
	}
	/* the pixels taken are built again at once, with the sampler as it now
	 * is, so the ground under the player is never missing for a frame */
	if (changed)
		lf_overworld_load_pending(lf_world_get_overworld(world));
}

/* the sea's surface in the player's water, around the player */
static void
lay_surface(LfSea *self)
{
	LfMovement *movement;
	LfWater *water;
	gfloat feet[3];
	gfloat sea_y;
	guint i;

	movement = self->session != NULL ? lf_session_get_movement(self->session) : NULL;
	water = movement != NULL ? lf_movement_get_water(movement) : NULL;
	if (water == NULL)
		return;
	if (!deep_water(self) || !lf_sea_get_sea_level(self, &sea_y)) {
		/* off (or inside): drop a surface laid before */
		for (i = 0; i < lf_water_get_region_count(water); i++) {
			gint level;

			if (lf_water_get_region(water, i, NULL, NULL, &level) && level == LF_SEA_SURFACE_LEVEL) {
				lf_movement_refresh_water(movement);
				break;
			}
		}
		return;
	}
	lf_session_get_player_position(self->session, feet);
	for (i = 0; i < lf_water_get_region_count(water); i++) {
		gfloat bounds[4];
		gfloat surface;
		gint level;

		if (!lf_water_get_region(water, i, bounds, &surface, &level) || level != LF_SEA_SURFACE_LEVEL)
			continue;
		if (fabsf(surface - sea_y) < 0.01f && feet[0] > bounds[0] + SURFACE_MARGIN &&
		    feet[0] < bounds[2] - SURFACE_MARGIN && feet[2] > bounds[1] + SURFACE_MARGIN &&
		    feet[2] < bounds[3] - SURFACE_MARGIN)
			return;
		break;
	}
	/* outside there is no other water: the sea is all of it */
	lf_water_clear(water);
	lf_water_add_region(water, feet[0] - SURFACE_HALF, feet[2] - SURFACE_HALF, feet[0] + SURFACE_HALF,
	                    feet[2] + SURFACE_HALF, sea_y, LF_SEA_SURFACE_LEVEL);
}

/* ================================================================== */
/* The hooks                                                          */
/* ================================================================== */

/*
 * quay_transform:
 * Where a harbour's quay stands in the engine: at its foot, its deck at
 * the drawn height (lf-sea-draw.c: 1.4 m above the sea, or 0.3 m above
 * the shore where that is higher), turned to the harbour's heading
 * (+Z out along the quay).
 */
static gboolean
quay_transform(
	LfSea       *self,
	LfHarbour   *harbour,
	gfloat       sea_y,
	LfTransform *out,
	gfloat      *out_length
){
	LfTransform turn;
	gfloat foot[3];
	gfloat head[3];
	gfloat dx;
	gfloat dz;

	if (!lf_sea_world_to_engine(self, harbour->quay[0], harbour->quay[1], 0.0f, foot) ||
	    !lf_sea_world_to_engine(self, harbour->quay[2], harbour->quay[3], 0.0f, head))
		return FALSE;
	dx = head[0] - foot[0];
	dz = head[2] - foot[2];
	*out_length = sqrtf(dx * dx + dz * dz);
	lf_transform_rotation(1, (gfloat)harbour->heading, &turn);
	lf_transform_identity(out);
	out->m[12] = foot[0];
	out->m[13] = MAX(sea_y + 1.4f, lf_sea_ground_engine_y(self, harbour->quay[0], harbour->quay[1]) + 0.3f);
	out->m[14] = foot[2];
	lf_transform_multiply(out, &turn, out);
	return TRUE;
}

/* an axis-aligned slab's twelve triangles */
static void
quay_box(
	LfCollisionGeometry *geometry,
	gfloat               x0,
	gfloat               y0,
	gfloat               z0,
	gfloat               x1,
	gfloat               y1,
	gfloat               z1
){
	static const guint faces[6][4] = {
		{ 1, 3, 7, 5 }, { 0, 4, 6, 2 }, { 2, 6, 7, 3 }, { 0, 1, 5, 4 }, { 4, 5, 7, 6 }, { 0, 2, 3, 1 }
	};
	gfloat c[8][3];
	guint i;

	for (i = 0; i < 8; i++) {
		c[i][0] = (i & 1u) != 0 ? x1 : x0;
		c[i][1] = (i & 2u) != 0 ? y1 : y0;
		c[i][2] = (i & 4u) != 0 ? z1 : z0;
	}
	for (i = 0; i < 6; i++) {
		lf_collision_geometry_append_triangle(geometry, c[faces[i][0]], c[faces[i][1]], c[faces[i][2]],
		                                      LF_COLLISION_TAG_STATIC);
		lf_collision_geometry_append_triangle(geometry, c[faces[i][0]], c[faces[i][2]], c[faces[i][3]],
		                                      LF_COLLISION_TAG_STATIC);
	}
}

/*
 * keep_quays:
 * The gaps unit (U15.1's quay had no collision: one boarded from its
 * foot by Activate or swam to a berth): the quays of the harbours near
 * the player stand in the exterior's collision world as static objects,
 * shaped as they are drawn (a 4 m plank deck 0.3 m thick from the shore
 * out, a 12 m head the berths lie along), so a walker walks out on one.
 * Quays out of reach, and every quay when the player goes inside or
 * the harbours are off, are taken out.
 */
static void
keep_quays(LfSea *self)
{
	g_autoptr(GPtrArray) near = NULL;
	g_autoptr(GList) keys = NULL;
	LfCollisionWorld *collision;
	LfWorld *world;
	GList *l;
	gdouble px;
	gdouble pz;
	gfloat sea_y;
	guint i;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	collision = world != NULL ? lf_world_get_collision(world) : NULL;
	if (!lf_sea_is_enabled(self) || !lf_sea_config_bool(self, "sea-harbours") || collision == NULL ||
	    lf_world_get_space(world) != LF_SPACE_EXTERIOR || lf_sea_plan(self) == NULL ||
	    !lf_sea_get_player_world(self, &px, &pz) || !lf_sea_get_sea_level(self, &sea_y)) {
		drop_quays(self);
		return;
	}
	if (collision != self->quay_world) {
		drop_quays(self);
		self->quay_world = g_object_ref(collision);
	}
	near = lf_sea_get_harbours_near(self, px, pz);
	for (i = 0; i < near->len; i++) {
		g_autoptr(GError) error = NULL;
		g_autoptr(LfCollisionGeometry) geometry = NULL;
		LfHarbour *harbour;
		LfSceneObject *object;
		LfTransform transform;
		gfloat length;

		harbour = (LfHarbour *)g_ptr_array_index(near, i);
		if (!quay_transform(self, harbour, sea_y, &transform, &length) || length < 1.0f)
			continue;
		object = (LfSceneObject *)g_hash_table_lookup(self->quays, harbour);
		if (object != NULL) {
			lf_scene_object_set_transform(object, &transform);
			lf_collision_world_update_object(self->quay_world, object);
			continue;
		}
		geometry = lf_collision_geometry_new();
		quay_box(geometry, -2.0f, -0.15f, 0.0f, 2.0f, 0.15f, length);
		quay_box(geometry, -6.0f, -0.15f, length - 12.0f, 6.0f, 0.15f, length);
		object = lf_scene_object_new(LF_SCENE_OBJECT_KIND_ACTION, 0, LF_SEA_QUAY_LOAD_ID + self->next_quay++,
		                             &transform);
		lf_scene_object_set_collision(object, geometry);
		if (!lf_collision_world_add_object(self->quay_world, object, &error)) {
			g_debug("sea: the quay of %s: %s", harbour->name, error->message);
			g_object_unref(object);
			continue;
		}
		g_hash_table_replace(self->quays, harbour, object);
	}
	/* quays out of reach go */
	keys = g_hash_table_get_keys(self->quays);
	for (l = keys; l != NULL; l = l->next) {
		gboolean kept;

		kept = FALSE;
		for (i = 0; i < near->len && !kept; i++)
			kept = g_ptr_array_index(near, i) == l->data;
		if (!kept) {
			(void)lf_collision_world_remove_object(self->quay_world,
			                                       LF_SCENE_OBJECT(g_hash_table_lookup(self->quays, l->data)));
			g_hash_table_remove(self->quays, l->data);
		}
	}
}

LfSceneObject *
lf_sea_get_quay(
	LfSea     *self,
	LfHarbour *harbour
){
	g_return_val_if_fail(LF_IS_SEA(self), NULL);

	return harbour != NULL ? (LfSceneObject *)g_hash_table_lookup(self->quays, harbour) : NULL;
}

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSea *self;

	(void)event;
	self = LF_SEA(user_data);
	if (self->table == NULL)
		return FALSE;
	if (lf_sea_is_enabled(self))
		apply_seabed(self);
	lay_surface(self);
	keep_quays(self);
	return FALSE;
}

static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	LfHarbour *harbour;
	LfHarbourPlace place;
	LfSea *self;
	guint index;

	(void)event;
	self = LF_SEA(user_data);
	if (!lf_sea_is_enabled(self) || lf_sea_plan(self) == NULL)
		return FALSE;

	/* --- at the helm: leave it --- */
	if (self->helm != 0) {
		if (!lf_sea_leave_helm(self, &error))
			say(self, error->message);
		return TRUE;
	}

	/* --- a harbour's post --- */
	harbour = NULL;
	if (lf_sea_find_place(self, LF_SEA_REACH, &harbour, &place, &index)) {
		switch (place) {
		case LF_HARBOUR_PLACE_SHIPYARD:
			g_signal_emit(self, signals[SIGNAL_SERVICE_ACTIVATED], 0, LF_SEA_SERVICE_SHIPYARD, harbour->id);
			return TRUE;
		case LF_HARBOUR_PLACE_CREW_HALL:
			g_signal_emit(self, signals[SIGNAL_SERVICE_ACTIVATED], 0, LF_SEA_SERVICE_CREW_HALL, harbour->id);
			return TRUE;
		case LF_HARBOUR_PLACE_LIGHTHOUSE:
			say(self, lf_sea_lighthouses_lit(self) ? "The keeper tends the lamp; its light burns out to sea." :
			          "The keeper sleeps by day; the lamp is lit at dusk.");
			return TRUE;
		case LF_HARBOUR_PLACE_QUAY:
		case LF_HARBOUR_PLACE_BERTH:
		default:
			break;
		}
	}

	/* --- a ship in reach: take her helm --- */
	if (ship_in_reach(self) != NULL) {
		if (!lf_sea_board(self, 0, &error))
			say(self, error->message);
		return TRUE;
	}
	if (harbour != NULL && place == LF_HARBOUR_PLACE_QUAY) {
		say(self, "No ship of yours lies at this quay.");
		return TRUE;
	}
	return FALSE;
}

/* the world changed space: inside there is no helm */
static gboolean
on_space_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSea *self;

	(void)event;
	self = LF_SEA(user_data);
	if (self->helm != 0 && lf_sea_plan(self) == NULL) {
		LfShip *ship;

		ship = lf_sea_find_ship(self, self->helm);
		if (ship != NULL && ship->state != LF_SHIP_STATE_WRECKED)
			ship->state = LF_SHIP_STATE_ANCHORED;
		self->helm = 0;
		emit_changed(self);
	}
	return FALSE;
}

void
lf_sea_reset(LfSea *self)
{
	g_return_if_fail(LF_IS_SEA(self));

	g_ptr_array_set_size(self->ships, 0);
	self->next_id = 1;
	self->helm = 0;
	self->anchor = FALSE;
	self->aground = FALSE;
	emit_changed(self);
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_sea_reset(LF_SEA(user_data));
	return FALSE;
}

static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSea *self;

	(void)event;
	self = LF_SEA(user_data);
	if (!self->restored)
		lf_sea_reset(self);
	self->restored = FALSE;
	return FALSE;
}

static void
on_config_notify(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfSea *self;

	(void)config;
	self = LF_SEA(user_data);
	if (!g_str_has_prefix(g_param_spec_get_name(pspec), "sea-"))
		return;
	apply_seabed(self);
	if (!lf_sea_is_enabled(self) && self->helm != 0) {
		LfShip *ship;

		ship = lf_sea_find_ship(self, self->helm);
		if (ship != NULL && ship->state != LF_SHIP_STATE_WRECKED)
			ship->state = LF_SHIP_STATE_ANCHORED;
		self->helm = 0;
	}
	emit_changed(self);
}

/* ================================================================== */
/* Saves                                                              */
/* ================================================================== */

GVariant *
lf_sea_save_state(LfSea *self)
{
	GVariantBuilder ships;
	GVariantDict dict;
	guint i;

	g_return_val_if_fail(LF_IS_SEA(self), NULL);

	g_variant_builder_init(&ships, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->ships->len; i++)
		g_variant_builder_add_value(&ships, lf_ship_save_state((LfShip *)g_ptr_array_index(self->ships, i)));
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "ships", g_variant_builder_end(&ships));
	g_variant_dict_insert(&dict, "next-id", "u", self->next_id);
	g_variant_dict_insert(&dict, "helm", "u", self->helm);
	g_variant_dict_insert(&dict, "anchor", "b", self->anchor);
	return g_variant_dict_end(&dict);
}

gboolean
lf_sea_restore_state(
	LfSea     *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GPtrArray) ships = NULL;
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GHashTable) ids = NULL;
	GVariantIter iter;
	GVariant *child;
	guint next_id;
	guint helm;
	gboolean anchor;

	g_return_val_if_fail(LF_IS_SEA(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (self->table == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "sea: no ships table");
		return FALSE;
	}
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "sea: the section is not a dictionary");
		return FALSE;
	}

	/* --- every ship, checked before anything changes --- */
	ships = g_ptr_array_new_with_free_func((GDestroyNotify)lf_ship_unref);
	ids = g_hash_table_new(g_direct_hash, g_direct_equal);
	next_id = 1;
	list = g_variant_lookup_value(state, "ships", G_VARIANT_TYPE("aa{sv}"));
	if (list != NULL) {
		g_variant_iter_init(&iter, list);
		while ((child = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = child;
			LfShip *ship;

			ship = lf_ship_new_from_state(self->table, owned, error);
			if (ship == NULL)
				return FALSE;
			if (ship->id == 0 || g_hash_table_contains(ids, GUINT_TO_POINTER(ship->id))) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "sea: ship id %u is not unique", ship->id);
				lf_ship_unref(ship);
				return FALSE;
			}
			g_hash_table_add(ids, GUINT_TO_POINTER(ship->id));
			next_id = MAX(next_id, ship->id + 1u);
			g_ptr_array_add(ships, ship);
		}
	}
	{
		guint saved;

		if (g_variant_lookup(state, "next-id", "u", &saved))
			next_id = MAX(next_id, saved);
	}
	if (!g_variant_lookup(state, "helm", "u", &helm) || !g_hash_table_contains(ids, GUINT_TO_POINTER(helm)))
		helm = 0;
	if (!g_variant_lookup(state, "anchor", "b", &anchor))
		anchor = FALSE;

	/* --- commit --- */
	g_ptr_array_unref(self->ships);
	self->ships = g_steal_pointer(&ships);
	self->next_id = next_id;
	self->helm = 0;
	self->anchor = anchor;
	self->aground = FALSE;
	if (helm != 0) {
		LfShip *ship;

		/* the voyage goes on: back at her helm once the world is there */
		ship = lf_sea_find_ship(self, helm);
		if (ship->state != LF_SHIP_STATE_WRECKED && ship->state != LF_SHIP_STATE_BERTHED) {
			self->helm = helm;
			self->jump_held = TRUE;
		}
	}
	emit_changed(self);
	return TRUE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_sea_save_state(LF_SEA(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;
	LfSea *self;

	(void)error;
	self = LF_SEA(user_data);
	/* a broken section costs the fleet, never the character */
	if (!lf_sea_restore_state(self, state, &local))
		g_message("sea: save section skipped: %s", local->message);
	else
		self->restored = TRUE;
	return TRUE;
}

/* ================================================================== */
/* Attached to a session                                              */
/* ================================================================== */

static void
connect_hook(
	LfSea       *self,
	LfHookPoint  point,
	LfHookFunc   func,
	gint         priority
){
	lf_hook_bus_connect_full(self->hooks, point, self->owner, func, self, NULL, priority);
}

LfSea *
lf_sea_attach(LfSession *session)
{
	LfSea *self;
	LfSaveGame *save;
	LfShipTable *table;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_sea_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfSea *)g_object_new(LF_TYPE_SEA, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), SEA_DATA_KEY, self, g_object_unref);
	self->owner = g_strdup_printf("%s:%p", SEA_HOOK_OWNER, (gpointer)self);
	table = lf_ship_table_get_default();
	self->table = table != NULL ? (LfShipTable *)g_object_ref(table) : NULL;
	if (lf_session_get_config(session) != NULL) {
		self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
		self->config_id = g_signal_connect(self->config, "notify", G_CALLBACK(on_config_notify), self);
	}
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		connect_hook(self, LF_HOOK_NEW_GAME, on_new_game, -40);
		connect_hook(self, LF_HOOK_LOAD, on_load, -40);
		connect_hook(self, LF_HOOK_PRE_UPDATE, on_pre_update, 0);
		connect_hook(self, LF_HOOK_SPACE_CHANGED, on_space_changed, 0);
		/* before the steeds' yards (-10): a post on a quay is ours */
		connect_hook(self, LF_HOOK_ACTIVATE, on_activate, -5);
	}
	lf_session_set_input_filter(session, helm_filter, self, NULL);
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_SEA_SAVE_SECTION, LF_SAVE_VERSION_SEA, section_save,
		                              section_load, g_object_ref(self), g_object_unref);
	apply_seabed(self);
	return self;
}

LfSea *
lf_sea_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfSea *)g_object_get_data(G_OBJECT(session), SEA_DATA_KEY);
}

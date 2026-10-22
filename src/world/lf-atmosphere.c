/*
 * lf-atmosphere.c - weather fronts, the daily wind and lying snow
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 U14.2.  A 125 x 63 LrgWeatherField over the 1000 x 500 map pixels
 * (8 pixels, about 6.5 km, a cell) stepping every game hour on the
 * day's wind, read as Daggerfall weathers by lf_atmosphere_weather_from();
 * LrgSnowCover for the snow around the player.  The session hook runs
 * after every tick (LF_HOOK_POST_UPDATE) and follows the game clock, so
 * resting, waiting and fast travel move the fronts as far as the time
 * that passed.  See docs/world/sky.org.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <string.h>

/* the session object data key and the hook owner */
#define ATMOSPHERE_DATA_KEY   "lf-atmosphere"
#define ATMOSPHERE_HOOK_OWNER "atmosphere"


/* seconds in a game day */
#define DAY_SECONDS (86400.0)

/* the fronts: per day over the bay, radius in cells, strength */
#define FRONTS_PER_DAY   (7.0)
#define FRONT_RADIUS     (4.5)
#define FRONT_STRENGTH   (0.55)
#define FIELD_RELAX      (0.03)

/* longest time one advance simulates */
#define MAX_ADVANCE_DAYS (10.0)

/* days the field runs before a new game starts */
#define SPIN_UP_DAYS (3)

/* the sightings: search radius and the overhead radius, cells */
#define NEAR_RADIUS_CELLS  (3.0)
#define OVERHEAD_CELLS     (1.0)

struct _LfAtmosphere {
	GObject          parent_instance;

	guint32          seed;
	LrgWeatherField *field;
	LrgSnowCover    *snow;
	gboolean         spun_up;
	gint64           field_day;     /* the day whose wind blows now */

	/* attached to a session */
	GWeakRef         session;
	LfHookBus       *hooks;         /* owned, nullable */
	gchar           *owner;
	gboolean         clock_known;
	guint64          last_seconds;  /* the clock at the last update */
	gdouble          map_x;         /* the player's pixel at the last update */
	gdouble          map_y;
	gint             climate;
	gdouble          held_snow;     /* the lying snow set aside in a snow-free
	                                 * climate, < 0 when none is held */
};

G_DEFINE_FINAL_TYPE(LfAtmosphere, lf_atmosphere, G_TYPE_OBJECT)

static void
lf_atmosphere_dispose(GObject *object)
{
	LfAtmosphere *self;

	self = LF_ATMOSPHERE(object);
	if (self->hooks != NULL)
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
	g_clear_object(&self->hooks);
	g_weak_ref_set(&self->session, NULL);
	g_clear_object(&self->field);
	g_clear_object(&self->snow);
	G_OBJECT_CLASS(lf_atmosphere_parent_class)->dispose(object);
}

static void
lf_atmosphere_finalize(GObject *object)
{
	LfAtmosphere *self;

	self = LF_ATMOSPHERE(object);
	g_weak_ref_clear(&self->session);
	g_free(self->owner);
	G_OBJECT_CLASS(lf_atmosphere_parent_class)->finalize(object);
}

static void
lf_atmosphere_class_init(LfAtmosphereClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_atmosphere_dispose;
	object_class->finalize = lf_atmosphere_finalize;
}

static void
lf_atmosphere_init(LfAtmosphere *self)
{
	g_weak_ref_init(&self->session, NULL);
	self->climate = LF_CLIMATE_DEFAULT;
	self->map_x = 500.0;
	self->map_y = 250.0;
	self->held_snow = -1.0;
}

LfAtmosphere *
lf_atmosphere_new(guint32 seed)
{
	LfAtmosphere *self;

	self = (LfAtmosphere *)g_object_new(LF_TYPE_ATMOSPHERE, NULL);
	self->seed = seed;
	self->field = lrg_weather_field_new(LF_ATMOSPHERE_FIELD_WIDTH, LF_ATMOSPHERE_FIELD_HEIGHT, seed);
	lrg_weather_field_set_fronts(self->field, FRONTS_PER_DAY, FRONT_RADIUS, FRONT_STRENGTH);
	lrg_weather_field_set_relaxation(self->field, FIELD_RELAX);
	self->snow = lrg_snow_cover_new();
	self->owner = g_strdup_printf("%s:%p", ATMOSPHERE_HOOK_OWNER, (gpointer)self);
	return self;
}

LrgWeatherField *
lf_atmosphere_get_field(LfAtmosphere *self)
{
	g_return_val_if_fail(LF_IS_ATMOSPHERE(self), NULL);
	return self->field;
}

LrgSnowCover *
lf_atmosphere_get_snow(LfAtmosphere *self)
{
	g_return_val_if_fail(LF_IS_ATMOSPHERE(self), NULL);
	return self->snow;
}

/* --- climate --- */

gfloat
lf_atmosphere_get_climate_moisture(gint world_climate)
{
	switch (world_climate) {
	case LF_CLIMATE_OCEAN:
		return 0.50f;
	case LF_CLIMATE_DESERT:
	case LF_CLIMATE_DESERT2:
		return 0.22f;
	case LF_CLIMATE_MOUNTAIN:
	case LF_CLIMATE_MOUNTAIN_WOODS:
		return 0.50f;
	case LF_CLIMATE_RAINFOREST:
		return 0.60f;
	case LF_CLIMATE_SWAMP:
		return 0.58f;
	case LF_CLIMATE_SUBTROPICAL:
		return 0.40f;
	case LF_CLIMATE_HAUNTED_WOODLANDS:
		return 0.52f;
	case LF_CLIMATE_WOODLANDS:
	default:
		return 0.47f;
	}
}

void
lf_atmosphere_set_climates(
	LfAtmosphere *self,
	LfMapsFile   *maps
){
	guint cx;
	guint cy;

	g_return_if_fail(LF_IS_ATMOSPHERE(self));
	g_return_if_fail(LF_IS_MAPS_FILE(maps));

	/* each cell: the mean of a 4 x 4 sample of its 8 x 8 pixels */
	for (cy = 0; cy < LF_ATMOSPHERE_FIELD_HEIGHT; cy++) {
		for (cx = 0; cx < LF_ATMOSPHERE_FIELD_WIDTH; cx++) {
			gfloat sum;
			guint n;
			guint i;
			guint j;

			sum = 0.0f;
			n = 0;
			for (j = 0; j < 4; j++) {
				for (i = 0; i < 4; i++) {
					gint x;
					gint y;
					gint climate;

					x = (gint)(cx * LF_ATMOSPHERE_CELL_PIXELS + i * 2 + 1);
					y = (gint)(cy * LF_ATMOSPHERE_CELL_PIXELS + j * 2 + 1);
					if (x >= 1000 || y >= 500)
						continue;
					climate = lf_maps_file_get_climate_index(maps, x, y);
					sum += lf_atmosphere_get_climate_moisture(climate < 0 ? LF_CLIMATE_DEFAULT
					                                                      : climate);
					n++;
				}
			}
			lrg_weather_field_set_base(self->field, cx, cy, n > 0 ? sum / (gfloat)n : 0.47f);
		}
	}
}

/* --- the wind --- */

/* a uniform number in [0, 1) of (seed, day, k) */
static gdouble
day_hash(
	guint32 seed,
	gint64  day,
	guint   k
){
	guint32 x;

	x = seed ^ 0x6a09e667u;
	x ^= (guint32)((guint64)day & 0xffffffffu) * 0x9e3779b1u;
	x ^= (guint32)((guint64)day >> 32) * 0x85ebca6bu;
	x ^= k * 0xc2b2ae35u;
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return (gdouble)x / 4294967296.0;
}

gfloat
lf_atmosphere_get_wind(
	LfAtmosphere *self,
	gint64        day,
	gfloat       *out_x,
	gfloat       *out_z,
	gfloat       *out_strength
){
	gdouble angle;
	gdouble strength;

	g_return_val_if_fail(LF_IS_ATMOSPHERE(self), 0.0f);

	/* from the west (blowing east, +X) give or take ~85 degrees; one day
	 * in six from anywhere */
	if (day_hash(self->seed, day, 0) < 1.0 / 6.0)
		angle = day_hash(self->seed, day, 1) * 2.0 * G_PI;
	else
		angle = (day_hash(self->seed, day, 1) - 0.5) * 3.0;
	strength = pow(day_hash(self->seed, day, 2), 1.6);

	if (out_x != NULL)
		*out_x = (gfloat)cos(angle);
	if (out_z != NULL)
		*out_z = (gfloat)sin(angle);
	if (out_strength != NULL)
		*out_strength = (gfloat)strength;
	return (gfloat)(1.0 + 11.0 * strength);
}

/* sets the field's wind to @day's (map y runs south like world +Z) */
static void
apply_wind(
	LfAtmosphere *self,
	gint64        day
){
	gfloat dx;
	gfloat dz;
	gfloat speed;
	gdouble cells_per_hour;

	speed = lf_atmosphere_get_wind(self, day, &dx, &dz, NULL);
	cells_per_hour = speed * 3600.0 / (LF_ATMOSPHERE_CELL_PIXELS * LF_ATMOSPHERE_PIXEL_METRES);
	lrg_weather_field_set_wind(self->field, dx * cells_per_hour, dz * cells_per_hour);
	self->field_day = day;
}

void
lf_atmosphere_spin_up(
	LfAtmosphere *self,
	gint64        day
){
	gint d;

	g_return_if_fail(LF_IS_ATMOSPHERE(self));

	lrg_weather_field_reset(self->field);
	for (d = SPIN_UP_DAYS; d > 0; d--) {
		apply_wind(self, day - d);
		lrg_weather_field_advance(self->field, DAY_SECONDS);
	}
	apply_wind(self, day);
	self->spun_up = TRUE;
}

guint
lf_atmosphere_advance(
	LfAtmosphere *self,
	gdouble       seconds,
	gint64        day
){
	gdouble left;
	guint steps;

	g_return_val_if_fail(LF_IS_ATMOSPHERE(self), 0);

	if (!isfinite(seconds) || seconds <= 0.0)
		return 0;
	left = MIN(seconds, MAX_ADVANCE_DAYS * DAY_SECONDS);

	/* one day's wind at a time */
	steps = 0;
	while (left > 0.0) {
		gdouble chunk;

		chunk = MIN(left, DAY_SECONDS);
		apply_wind(self, day);
		steps += lrg_weather_field_advance(self->field, chunk);
		left -= chunk;
		if (left > 0.0)
			day++;
	}
	return steps;
}

/* --- reading the field --- */

static gdouble
to_field(gdouble map)
{
	return map / (gdouble)LF_ATMOSPHERE_CELL_PIXELS;
}

gfloat
lf_atmosphere_get_moisture_at(
	LfAtmosphere *self,
	gdouble       map_x,
	gdouble       map_y
){
	g_return_val_if_fail(LF_IS_ATMOSPHERE(self), 0.0f);
	return lrg_weather_field_get_moisture(self->field, to_field(map_x), to_field(map_y));
}

gfloat
lf_atmosphere_get_storm_at(
	LfAtmosphere *self,
	gdouble       map_x,
	gdouble       map_y
){
	g_return_val_if_fail(LF_IS_ATMOSPHERE(self), 0.0f);
	return lrg_weather_field_get_storm(self->field, to_field(map_x), to_field(map_y));
}

LfWeatherType
lf_atmosphere_weather_from(
	gfloat         moisture,
	gfloat         storm,
	gfloat         wind,
	gint           world_climate,
	LfWorldSeason  season
){
	gfloat m;

	m = moisture;
	if (season == LF_WORLD_SEASON_WINTER)
		m += 0.04f;
	else if (season == LF_WORLD_SEASON_SUMMER)
		m -= 0.04f;
	if (world_climate == LF_CLIMATE_DESERT || world_climate == LF_CLIMATE_DESERT2)
		m -= 0.08f;

	if (m < 0.40f)
		return LF_WEATHER_TYPE_SUNNY;
	if (m < 0.52f)
		return LF_WEATHER_TYPE_CLOUDY;
	if (m < 0.62f)
		return (wind < 0.12f && m >= 0.58f) ? LF_WEATHER_TYPE_FOG : LF_WEATHER_TYPE_OVERCAST;
	/* winter snows, but the strongest storms still thunder */
	if (season == LF_WORLD_SEASON_WINTER && !lf_weather_is_snow_free_climate(world_climate))
		return storm > 0.55f ? LF_WEATHER_TYPE_THUNDER : LF_WEATHER_TYPE_SNOW;
	if (storm > 0.30f)
		return LF_WEATHER_TYPE_THUNDER;
	return LF_WEATHER_TYPE_RAIN;
}

LfWeatherType
lf_atmosphere_weather_at(
	LfAtmosphere  *self,
	gdouble        map_x,
	gdouble        map_y,
	gint           world_climate,
	LfWorldSeason  season,
	gint64         day
){
	gfloat strength;

	g_return_val_if_fail(LF_IS_ATMOSPHERE(self), LF_WEATHER_TYPE_SUNNY);

	lf_atmosphere_get_wind(self, day, NULL, NULL, &strength);
	return lf_atmosphere_weather_from(lf_atmosphere_get_moisture_at(self, map_x, map_y),
	                                  lf_atmosphere_get_storm_at(self, map_x, map_y), strength,
	                                  world_climate, season);
}

gfloat
lf_atmosphere_get_cloud_cover(
	LfAtmosphere *self,
	gdouble       map_x,
	gdouble       map_y
){
	gfloat m;

	g_return_val_if_fail(LF_IS_ATMOSPHERE(self), 0.0f);

	/* clear below 0.3, overcast from 0.7 */
	m = lf_atmosphere_get_moisture_at(self, map_x, map_y);
	return CLAMP((m - 0.30f) / 0.40f, 0.0f, 1.0f);
}

gfloat
lf_atmosphere_cover_for_weather(LfWeatherType weather)
{
	switch (weather) {
	case LF_WEATHER_TYPE_SUNNY:
		return 0.18f;
	case LF_WEATHER_TYPE_CLOUDY:
		return 0.55f;
	case LF_WEATHER_TYPE_OVERCAST:
		return 0.88f;
	case LF_WEATHER_TYPE_FOG:
	case LF_WEATHER_TYPE_RAIN:
	case LF_WEATHER_TYPE_SNOW:
		return 0.95f;
	case LF_WEATHER_TYPE_THUNDER:
	default:
		return 1.0f;
	}
}

/* orders sightings: storms first, then by strength */
static gint
compare_sightings(
	gconstpointer a,
	gconstpointer b
){
	const LfAtmosphereSighting *sa;
	const LfAtmosphereSighting *sb;
	gboolean storm_a;
	gboolean storm_b;

	sa = (const LfAtmosphereSighting *)a;
	sb = (const LfAtmosphereSighting *)b;
	storm_a = sa->weather == LF_WEATHER_TYPE_THUNDER;
	storm_b = sb->weather == LF_WEATHER_TYPE_THUNDER;
	if (storm_a != storm_b)
		return storm_a ? -1 : 1;
	if (sa->strength != sb->strength)
		return sa->strength > sb->strength ? -1 : 1;
	return (sa->distance > sb->distance) - (sa->distance < sb->distance);
}

guint
lf_atmosphere_find_near(
	LfAtmosphere         *self,
	gdouble               map_x,
	gdouble               map_y,
	LfWorldSeason         season,
	gint64                day,
	LfAtmosphereSighting *out
){
	g_autoptr(GArray) found = NULL;
	gdouble fx;
	gdouble fy;
	gfloat wind;
	gint cx;
	gint cy;
	gint r;
	gint x;
	gint y;
	guint n;

	g_return_val_if_fail(LF_IS_ATMOSPHERE(self), 0);
	g_return_val_if_fail(out != NULL, 0);

	lf_atmosphere_get_wind(self, day, NULL, NULL, &wind);
	found = g_array_new(FALSE, FALSE, sizeof(LfAtmosphereSighting));
	fx = to_field(map_x);
	fy = to_field(map_y);
	cx = (gint)floor(fx);
	cy = (gint)floor(fy);
	r = (gint)ceil(NEAR_RADIUS_CELLS);

	for (y = cy - r; y <= cy + r; y++) {
		for (x = cx - r; x <= cx + r; x++) {
			LfAtmosphereSighting s;
			gdouble dx;
			gdouble dy;
			gdouble d;
			gfloat m;
			gfloat st;

			if (x < 0 || y < 0 || x >= LF_ATMOSPHERE_FIELD_WIDTH || y >= LF_ATMOSPHERE_FIELD_HEIGHT)
				continue;
			dx = x + 0.5 - fx;
			dy = y + 0.5 - fy;
			d = sqrt(dx * dx + dy * dy);
			if (d <= OVERHEAD_CELLS || d > NEAR_RADIUS_CELLS)
				continue;
			m = lrg_weather_field_get_moisture(self->field, x + 0.5, y + 0.5);
			st = lrg_weather_field_get_storm(self->field, x + 0.5, y + 0.5);
			s.weather = lf_atmosphere_weather_from(m, st, wind, LF_CLIMATE_WOODLANDS, season);
			if (s.weather != LF_WEATHER_TYPE_RAIN && s.weather != LF_WEATHER_TYPE_THUNDER &&
			    s.weather != LF_WEATHER_TYPE_SNOW)
				continue;
			s.bearing = (gfloat)atan2(dy, dx);
			s.distance = (gfloat)(d * LF_ATMOSPHERE_CELL_PIXELS * LF_ATMOSPHERE_PIXEL_METRES);
			s.strength = CLAMP((m - 0.6f) / 0.3f + st * 0.5f, 0.1f, 1.0f);
			g_array_append_val(found, s);
		}
	}
	g_array_sort(found, compare_sightings);
	n = MIN(found->len, (guint)LF_ATMOSPHERE_MAX_SIGHTINGS);
	if (n > 0)
		memcpy(out, found->data, n * sizeof(LfAtmosphereSighting));
	return n;
}

/* --- snow --- */

void
lf_atmosphere_update_snow(
	LfAtmosphere  *self,
	gdouble        seconds,
	gboolean       snowing,
	LfWorldSeason  season,
	gint           world_climate,
	gboolean       is_day
){
	gdouble warmth;

	g_return_if_fail(LF_IS_ATMOSPHERE(self));

	/* deserts, rainforest and the subtropics never keep snow.  The lying
	 * snow is one level for the whole world, so it is set aside while the
	 * player is there and comes back when they leave: walking through a
	 * desert (or a World of Daggerfall savanna) does not melt the north */
	if (lf_weather_is_snow_free_climate(world_climate)) {
		if (self->held_snow < 0.0)
			self->held_snow = lrg_snow_cover_get_level(self->snow);
		lrg_snow_cover_set_level(self->snow, 0.0);
		return;
	}
	if (self->held_snow >= 0.0) {
		lrg_snow_cover_set_level(self->snow, self->held_snow);
		self->held_snow = -1.0;
	}
	switch (season) {
	case LF_WORLD_SEASON_WINTER:
		warmth = 0.0;
		break;
	case LF_WORLD_SEASON_SPRING:
		warmth = 0.45;
		break;
	case LF_WORLD_SEASON_SUMMER:
		warmth = 1.0;
		break;
	case LF_WORLD_SEASON_FALL:
	default:
		warmth = 0.25;
		break;
	}
	if (!is_day)
		warmth *= 0.4;
	if (world_climate == LF_CLIMATE_MOUNTAIN || world_climate == LF_CLIMATE_MOUNTAIN_WOODS)
		warmth *= 0.5;
	lrg_snow_cover_update(self->snow, seconds, snowing ? 1.0 : 0.0, warmth);
}

/* --- the weather map --- */

GBytes *
lf_atmosphere_paint_weather(
	LfAtmosphere  *self,
	LfWorldSeason  season,
	gint64         day,
	guint          width,
	guint          height
){
	guint8 *pixels;
	gfloat wind;
	guint x;
	guint y;

	g_return_val_if_fail(LF_IS_ATMOSPHERE(self), NULL);

	if (width == 0 || height == 0 || width > 4096 || height > 4096)
		return NULL;

	lf_atmosphere_get_wind(self, day, NULL, NULL, &wind);
	pixels = (guint8 *)g_malloc0((gsize)width * height * 4);
	for (y = 0; y < height; y++) {
		for (x = 0; x < width; x++) {
			guint8 *px;
			gdouble mx;
			gdouble my;
			gfloat m;
			gfloat st;
			gfloat cover;
			LfWeatherType w;

			px = pixels + ((gsize)y * width + x) * 4;
			mx = ((gdouble)x + 0.5) / width * 1000.0;
			my = ((gdouble)y + 0.5) / height * 500.0;
			m = lf_atmosphere_get_moisture_at(self, mx, my);
			st = lf_atmosphere_get_storm_at(self, mx, my);
			w = lf_atmosphere_weather_from(m, st, wind, LF_CLIMATE_WOODLANDS, season);
			cover = CLAMP((m - 0.30f) / 0.40f, 0.0f, 1.0f);
			switch (w) {
			case LF_WEATHER_TYPE_THUNDER:
				px[0] = 110; px[1] = 60; px[2] = 150; px[3] = 200;
				break;
			case LF_WEATHER_TYPE_RAIN:
				px[0] = 60; px[1] = 100; px[2] = 190; px[3] = (guint8)(120 + 80 * MIN(1.0f, (m - 0.6f) / 0.3f));
				break;
			case LF_WEATHER_TYPE_SNOW:
				px[0] = 200; px[1] = 235; px[2] = 250; px[3] = 190;
				break;
			default:
				px[0] = 245; px[1] = 245; px[2] = 245; px[3] = (guint8)(110.0f * cover);
				break;
			}
		}
	}
	return g_bytes_new_take(pixels, (gsize)width * height * 4);
}

/* --- state --- */

GVariant *
lf_atmosphere_save_state(LfAtmosphere *self)
{
	g_autoptr(GVariant) field = NULL;
	GVariantBuilder b;

	g_return_val_if_fail(LF_IS_ATMOSPHERE(self), NULL);

	/* the field's state is (transfer full) and not floating: the builder
	 * takes its own reference */
	field = lrg_weather_field_save_state(self->field);
	g_variant_builder_init(&b, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&b, "{sv}", "field", field);
	/* the snow held aside in a snow-free climate is the world's level */
	g_variant_builder_add(&b, "{sv}", "snow",
	                      g_variant_new_double(self->held_snow >= 0.0 ? self->held_snow
	                                                                  : lrg_snow_cover_get_level(self->snow)));
	g_variant_builder_add(&b, "{sv}", "spun-up", g_variant_new_boolean(self->spun_up));
	return g_variant_ref_sink(g_variant_builder_end(&b));
}

gboolean
lf_atmosphere_restore_state(
	LfAtmosphere  *self,
	GVariant      *state,
	GError       **error
){
	g_autoptr(GVariant) field_state = NULL;
	g_autoptr(LrgWeatherField) probe = NULL;
	g_autoptr(GError) local = NULL;
	gdouble snow;
	gboolean spun_up;

	g_return_val_if_fail(LF_IS_ATMOSPHERE(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(state, "snow", "d", &snow) ||
	    !g_variant_lookup(state, "spun-up", "b", &spun_up) ||
	    (field_state = g_variant_lookup_value(state, "field", G_VARIANT_TYPE_VARDICT)) == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "atmosphere state: missing or mistyped keys");
		return FALSE;
	}
	if (!isfinite(snow) || snow < 0.0 || snow > 1.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "atmosphere state: snow level %g out of range", snow);
		return FALSE;
	}

	/* the field validates on a scratch copy first, so a bad field leaves
	 * ours alone */
	probe = lrg_weather_field_new(LF_ATMOSPHERE_FIELD_WIDTH, LF_ATMOSPHERE_FIELD_HEIGHT, self->seed);
	if (!lrg_weather_field_restore_state(probe, field_state, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "atmosphere state: %s",
		            local->message);
		return FALSE;
	}

	lrg_weather_field_restore_state(self->field, field_state, NULL);
	lrg_snow_cover_set_level(self->snow, snow);
	lrg_snow_cover_clear_tracks(self->snow);
	self->held_snow = -1.0;
	self->spun_up = spun_up;
	self->clock_known = FALSE;
	return TRUE;
}

/* ================================================================== */
/* Attached to a session                                              */
/* ================================================================== */

static gboolean
option(
	LfSession   *session,
	const gchar *name
){
	gboolean value;

	if (lf_session_get_config(session) == NULL)
		return FALSE;
	value = FALSE;
	g_object_get(lf_session_get_config(session), name, &value, NULL);
	return value;
}

/* the classic day of the clock */
static gint64
clock_day(LfWorldTime *clock)
{
	return (gint64)(lf_world_time_to_classic(clock) / 1440u);
}

/* where the player is and the climate there; FALSE without a world */
static gboolean
player_place(
	LfAtmosphere *self,
	LfSession    *session
){
	LfWorld *world;
	LfMapsFile *maps;
	gint x;
	gint y;

	world = lf_session_get_world(session);
	if (world == NULL || !lf_world_get_map_pixel(world, &x, &y))
		return FALSE;
	self->map_x = x + 0.5;
	self->map_y = y + 0.5;
	maps = lf_world_get_maps(world);
	self->climate = maps != NULL ? lf_maps_file_get_climate_index(maps, x, y) : -1;
	if (self->climate < 0)
		self->climate = LF_CLIMATE_DEFAULT;
	return TRUE;
}

/* a climate weather slot's typical CLIMATE.PAK value */
static gint
slot_climate(LfWeatherClimate slot)
{
	switch (slot) {
	case LF_WEATHER_CLIMATE_DESERT:
		return LF_CLIMATE_DESERT;
	case LF_WEATHER_CLIMATE_MOUNTAINS:
		return LF_CLIMATE_MOUNTAIN;
	case LF_WEATHER_CLIMATE_JUNGLE:
		return LF_CLIMATE_RAINFOREST;
	case LF_WEATHER_CLIMATE_SWAMP:
		return LF_CLIMATE_SWAMP;
	case LF_WEATHER_CLIMATE_SUBTROPICAL:
		return LF_CLIMATE_SUBTROPICAL;
	case LF_WEATHER_CLIMATE_WOODLANDS:
	default:
		return LF_CLIMATE_WOODLANDS;
	}
}

/* LfWeatherSlotFunc: the fronts at the player's pixel, as each climate
 * would read them (the player's own climate for its slot) */
static gint
weather_slot(
	LfWeather        *weather,
	LfWeatherClimate  slot,
	LfWorldSeason     season,
	gpointer          user_data
){
	g_autoptr(LfSession) session = NULL;
	LfAtmosphere *self;
	gint climate;

	(void)weather;
	self = LF_ATMOSPHERE(user_data);
	session = (LfSession *)g_weak_ref_get(&self->session);
	if (session == NULL || !option(session, "weather-fronts"))
		return -1;
	if (!self->spun_up && lf_session_get_world_time(session) != NULL)
		lf_atmosphere_spin_up(self, clock_day(lf_session_get_world_time(session)));
	player_place(self, session);
	climate = lf_weather_climate_slot(self->climate) == slot ? self->climate : slot_climate(slot);
	return (gint)lf_atmosphere_weather_at(self, self->map_x, self->map_y, climate, season,
	                                      self->field_day);
}

/* after every tick: follow the clock */
static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	LfAtmosphere *self;
	LfWorldTime *clock;
	LfWeather *weather;
	guint64 now;
	gdouble elapsed;
	gboolean fronts;
	gboolean snow;
	gint64 day;

	(void)event;
	self = LF_ATMOSPHERE(user_data);
	session = (LfSession *)g_weak_ref_get(&self->session);
	if (session == NULL || (clock = lf_session_get_world_time(session)) == NULL)
		return FALSE;
	fronts = option(session, "weather-fronts");
	snow = option(session, "weather-snow-cover");
	now = lf_world_time_to_seconds(clock);
	day = clock_day(clock);

	elapsed = 0.0;
	if (self->clock_known && now > self->last_seconds)
		elapsed = (gdouble)(now - self->last_seconds);
	self->clock_known = TRUE;
	self->last_seconds = now;
	if (!fronts && !snow)
		return FALSE;

	/* --- the fronts --- */
	weather = lf_session_get_weather(session);
	if (fronts) {
		guint steps;
		gboolean new_day;

		if (!self->spun_up)
			lf_atmosphere_spin_up(self, day);
		steps = lf_atmosphere_advance(self, elapsed, day - (gint64)(elapsed / DAY_SECONDS));
		/* today's wind blows now: an advance of whole days (a rest, a
		 * journey, a raised clock) ends on the last day it stepped */
		new_day = self->field_day != day;
		if (new_day)
			apply_wind(self, day);
		if ((steps > 0 || new_day) && weather != NULL)
			lf_weather_refresh_slots(weather, lf_world_time_get_season(clock));
	}

	/* --- the snow around the player (outside only) --- */
	if (snow && player_place(self, session) &&
	    lf_world_get_space(lf_session_get_world(session)) == LF_SPACE_EXTERIOR)
		lf_atmosphere_update_snow(self, elapsed, weather != NULL && lf_weather_is_snowing(weather),
		                          lf_world_time_get_season(clock), self->climate,
		                          lf_world_time_is_day(clock));
	return FALSE;
}

/* a new game starts with today's fronts and, in winter, snow on the
 * ground (the classic winter ground) */
static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	LfAtmosphere *self;
	LfWorldTime *clock;

	(void)event;
	self = LF_ATMOSPHERE(user_data);
	session = (LfSession *)g_weak_ref_get(&self->session);
	if (session == NULL || (clock = lf_session_get_world_time(session)) == NULL)
		return FALSE;
	lf_atmosphere_spin_up(self, clock_day(clock));
	player_place(self, session);
	lrg_snow_cover_clear_tracks(self->snow);
	/* a winter start lays 0.6 over the world; in a snow-free climate it
	 * is held aside until the player leaves */
	self->held_snow = -1.0;
	if (lf_world_time_get_season(clock) == LF_WORLD_SEASON_WINTER &&
	    lf_weather_is_snow_free_climate(self->climate))
		self->held_snow = 0.6;
	lrg_snow_cover_set_level(self->snow,
	                         lf_world_time_get_season(clock) == LF_WORLD_SEASON_WINTER &&
	                         !lf_weather_is_snow_free_climate(self->climate) ? 0.6 : 0.0);
	self->clock_known = FALSE;
	if (lf_session_get_weather(session) != NULL)
		lf_weather_refresh_slots(lf_session_get_weather(session), lf_world_time_get_season(clock));
	return FALSE;
}

/* after a load the clock jumped: do not simulate the jump */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	LF_ATMOSPHERE(user_data)->clock_known = FALSE;
	return FALSE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_atmosphere_save_state(LF_ATMOSPHERE(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	/* a broken section costs the weather, never the character */
	if (!lf_atmosphere_restore_state(LF_ATMOSPHERE(user_data), state, &local))
		g_message("atmosphere: save section skipped: %s", local->message);
	return TRUE;
}

LfAtmosphere *
lf_atmosphere_attach(LfSession *session)
{
	LfAtmosphere *self;
	LfSaveGame *save;
	LfWorld *world;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_atmosphere_get_for_session(session);
	if (self != NULL)
		return self;

	self = lf_atmosphere_new(lf_session_get_seed(session) ^ 0x51c0ffeeu);
	g_object_set_data_full(G_OBJECT(session), ATMOSPHERE_DATA_KEY, self, g_object_unref);
	g_weak_ref_set(&self->session, session);

	world = lf_session_get_world(session);
	if (world != NULL && lf_world_get_maps(world) != NULL)
		lf_atmosphere_set_climates(self, lf_world_get_maps(world));

	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, self->owner, on_post_update,
		                         self, NULL, 5);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner, on_new_game, self,
		                         NULL, -30);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, self->owner, on_load, self, NULL, 0);
	}
	if (lf_session_get_weather(session) != NULL)
		lf_weather_set_slot_func(lf_session_get_weather(session), weather_slot, g_object_ref(self),
		                         g_object_unref);
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_ATMOSPHERE_SAVE_SECTION, LF_SAVE_VERSION_ATMOSPHERE,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfAtmosphere *
lf_atmosphere_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfAtmosphere *)g_object_get_data(G_OBJECT(session), ATMOSPHERE_DATA_KEY);
}

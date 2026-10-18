/*
 * lf-sky-view.c - the enhanced sky: bodies, presets, clouds, storms
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 U14.2.  Everything is drawn around the eye at the sky's radius
 * with depth off, like the dome: distant storms and rain curtains are
 * soft quads in their bearing below the cloud base (the terrain drawn
 * afterwards hides their feet), their bolts the polylines of an
 * LrgLightning whose camera stands at the origin, scaled about the eye
 * onto the sky (directions are what the eye sees).  The thunder of a
 * strike reaches the player after its real distance at the speed of
 * sound (lrg_lightning_set_thunder_from_distance()).  See
 * docs/world/sky.org.
 */

#include "librefall.h"
#include "world/lf-sky-private.h"

#include <math.h>
#include <string.h>
#include <rlgl.h>

/* the moons: angular radius (degrees), colour, orbit tilt */
#define MASSER_SIZE    (3.2f)
#define SECUNDA_SIZE   (1.7f)
#define MASSER_TILT    (14.0)
#define SECUNDA_TILT   (24.0)
/* Masser's and Secunda's calendar offsets (lf_world_time_get_lunar_phase) */
#define MASSER_OFFSET  (3.0)
#define SECUNDA_OFFSET (-1.0)

/* stars and their seed */
#define STAR_COUNT     (1400)
#define STAR_SEED      (0x5eedu)

/* the sun disc's angular radius */
#define SUN_SIZE       (1.6f)

/* storm and curtain shapes: cloud base and top (metres), angular half
 * width of a field cell seen from its distance */
#define STORM_BASE     (1400.0f)
#define STORM_TOP      (6500.0f)
#define CELL_METRES    (LF_ATMOSPHERE_CELL_PIXELS * LF_ATMOSPHERE_PIXEL_METRES)

/* distant thunder is heard out to this far (metres) */
#define THUNDER_RANGE  (20000.0f)

/* clips: DAGGER.SND's thunder (lf-sound-clips.c) */
#define CLIP_THUNDER       (349)
#define CLIP_THUNDER_ROLL  (350)

/* footprints: stride and size */
#define TRACK_STRIDE   (0.7)
#define TRACK_RADIUS   (0.2)
/* left and right feet this far either side of the path */
#define TRACK_SIDE     (0.16)

/* cloud cover eases towards the weather's at this rate per second */
#define COVER_RATE     (0.12f)

/* a clock jump longer than this (game seconds: waiting, travel, a
 * script) puts the clouds at the new weather's cover at once */
#define COVER_SNAP     (600.0)

struct _LfSkyView {
	GObject               parent_instance;

	/* options of the last sync */
	gboolean              bodies_on;
	gboolean              procedural;
	gboolean              clouds_on;
	gboolean              shadows_on;
	gboolean              time_lapse;
	gboolean              storms_on;
	gboolean              curtains_on;
	gboolean              thunder_on;
	gboolean              wind_on;
	gfloat                flash_scale;  /* a11y.flash-intensity (M14 U14.8) */
	gboolean              snow_on;

	LrgSkyBodies         *bodies;
	LrgCloudLayer        *clouds;
	LrgGroundOverlay     *overlay;
	LrgLightning         *storm_lightning;   /* the horizon's strikes */

	GWeakRef              session;
	LfSkyPreset           preset;
	gfloat                towards_sun[3];
	gdouble               display_hours;
	gfloat                cover;
	gboolean              cover_known;
	guint64               cover_clock;    /* the clock at the last cover step */
	gboolean              outside;

	LfAtmosphereSighting  sightings[LF_ATMOSPHERE_MAX_SIGHTINGS];
	guint                 n_sightings;
	gint                  strike_sighting;  /* the storm the current bolt is in */
	gdouble               strike_timer;     /* seconds to the next horizon strike */
	GRand                *rand;             /* strike timing and scatter (presentation only) */

	gfloat                wind[2];
	gfloat                wind_strength;
	gdouble               wind_time;

	gboolean              track_known;
	gdouble               last_track[2];
	gboolean              left_foot;
};

G_DEFINE_FINAL_TYPE(LfSkyView, lf_sky_view, G_TYPE_OBJECT)

static void
lf_sky_view_dispose(GObject *object)
{
	LfSkyView *self;

	self = LF_SKY_VIEW(object);
	g_weak_ref_set(&self->session, NULL);
	g_clear_object(&self->bodies);
	g_clear_object(&self->clouds);
	g_clear_object(&self->overlay);
	g_clear_object(&self->storm_lightning);
	g_clear_pointer(&self->rand, g_rand_free);
	G_OBJECT_CLASS(lf_sky_view_parent_class)->dispose(object);
}

static void
lf_sky_view_finalize(GObject *object)
{
	g_weak_ref_clear(&LF_SKY_VIEW(object)->session);
	G_OBJECT_CLASS(lf_sky_view_parent_class)->finalize(object);
}

static void
lf_sky_view_class_init(LfSkyViewClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_sky_view_dispose;
	object_class->finalize = lf_sky_view_finalize;
}

/* the horizon's thunder: louder near, silent past the range */
static void
on_storm_thunder(
	LrgLightning *lightning,
	gpointer      user_data
){
	g_autoptr(LfSession) session = NULL;
	LfSkyView *self;
	gfloat distance;
	gfloat volume;

	self = LF_SKY_VIEW(user_data);
	session = (LfSession *)g_weak_ref_get(&self->session);
	distance = lrg_lightning_get_thunder_distance(lightning);
	if (session == NULL || distance >= THUNDER_RANGE)
		return;
	volume = 0.9f * (1.0f - distance / THUNDER_RANGE);
	lf_session_play_sound(session, distance > 8000.0f ? CLIP_THUNDER_ROLL : CLIP_THUNDER, NULL,
	                      volume);
}

static void
lf_sky_view_init(LfSkyView *self)
{
	g_weak_ref_init(&self->session, NULL);
	self->flash_scale = 1.0f;
	self->bodies = lrg_sky_bodies_new();
	lrg_sky_bodies_set_stars(self->bodies, STAR_COUNT, STAR_SEED);
	self->clouds = lrg_cloud_layer_new(0x0c10d5u);
	lrg_cloud_layer_set_altitude(self->clouds, 1600.0f, 450.0f);
	lrg_cloud_layer_set_scale(self->clouds, 2200.0f);
	self->overlay = lrg_ground_overlay_new();
	lrg_ground_overlay_set_cloud_layer(self->overlay, self->clouds);

	/* the horizon's storm: the camera at the origin (the bolt is placed
	 * on the sky by direction); the view times the strikes itself, so
	 * each lands in the storm's bearing */
	self->storm_lightning = lrg_lightning_new();
	lrg_lightning_set_min_interval(self->storm_lightning, 1.0e6f);
	lrg_lightning_set_max_interval(self->storm_lightning, 1.0e6f);
	lrg_lightning_set_flash_count(self->storm_lightning, 2);
	lrg_lightning_set_flash_duration(self->storm_lightning, 0.18f);
	lrg_lightning_set_bolts_enabled(self->storm_lightning, TRUE);
	lrg_lightning_set_bolt_shape(self->storm_lightning, 15000.0f, STORM_BASE + 600.0f, 40.0f);
	lrg_lightning_set_thunder_from_distance(self->storm_lightning, TRUE);
	g_signal_connect_object(self->storm_lightning, "thunder", G_CALLBACK(on_storm_thunder), self, 0);
	self->strike_sighting = -1;
	self->rand = g_rand_new_with_seed(0x57041u);
	self->strike_timer = 4.0;
	self->towards_sun[1] = 1.0f;
	lf_sky_view_get_preset(LF_WEATHER_TYPE_SUNNY, 1.0f, &self->preset);
}

LfSkyView *
lf_sky_view_new(void)
{
	return (LfSkyView *)g_object_new(LF_TYPE_SKY_VIEW, NULL);
}

/* --- pure helpers --- */

gdouble
lf_sky_view_moon_phase(
	LfWorldTime *clock,
	gboolean     masser
){
	gdouble days;

	g_return_val_if_fail(LF_IS_WORLD_TIME(clock), 0.0);

	/* the cycle day of lf_world_time_get_lunar_phase(), full at 0 and new
	 * at 16, so the phase (0 new) is (day + offset + 16) / 32 */
	days = (gdouble)lf_world_time_get_day_of_year(clock) +
	       (gdouble)lf_world_time_get_year(clock) * 360.0 +
	       ((gdouble)lf_world_time_get_hour(clock) + lf_world_time_get_minute(clock) / 60.0) / 24.0;
	return lrg_celestial_moon_phase(days, (gdouble)LF_SKY_MOON_PERIOD,
	                                (masser ? MASSER_OFFSET : SECUNDA_OFFSET) + 16.0);
}

gdouble
lf_sky_view_sun_angle(gdouble hours)
{
	return (hours - 6.0) / 24.0 * 2.0 * G_PI;
}

/* mixes two RGB triples */
static void
mix3(
	const guint8 *a,
	const guint8 *b,
	gfloat        t,
	guint8       *out
){
	guint k;

	t = CLAMP(t, 0.0f, 1.0f);
	for (k = 0; k < 3; k++)
		out[k] = (guint8)floorf((gfloat)a[k] + ((gfloat)b[k] - (gfloat)a[k]) * t + 0.5f);
}

static void
set3(
	guint8 *out,
	guint8  r,
	guint8  g,
	guint8  b
){
	out[0] = r;
	out[1] = g;
	out[2] = b;
}

void
lf_sky_view_get_preset(
	LfWeatherType  weather,
	gfloat         sun_height,
	LfSkyPreset   *out
){
	guint8 day_zenith[3];
	guint8 day_horizon[3];
	guint8 dusk_zenith[3];
	guint8 dusk_horizon[3];
	guint8 night_zenith[3];
	guint8 night_horizon[3];
	guint8 tmp_z[3];
	guint8 tmp_h[3];
	gfloat day;
	gfloat dusk;
	gfloat gloom;
	gboolean sun_shows;

	g_return_if_fail(out != NULL);

	/* the weather's own day sky; gloom 0 clear .. 1 dark storm */
	switch (weather) {
	case LF_WEATHER_TYPE_CLOUDY:
		set3(day_zenith, 88, 128, 190); set3(day_horizon, 184, 204, 224); gloom = 0.2f;
		break;
	case LF_WEATHER_TYPE_OVERCAST:
		set3(day_zenith, 124, 130, 140); set3(day_horizon, 168, 172, 180); gloom = 0.6f;
		break;
	case LF_WEATHER_TYPE_FOG:
		set3(day_zenith, 150, 152, 156); set3(day_horizon, 176, 178, 181); gloom = 0.7f;
		break;
	case LF_WEATHER_TYPE_RAIN:
		set3(day_zenith, 92, 100, 112); set3(day_horizon, 132, 138, 146); gloom = 0.8f;
		break;
	case LF_WEATHER_TYPE_THUNDER:
		set3(day_zenith, 52, 56, 70); set3(day_horizon, 92, 96, 108); gloom = 1.0f;
		break;
	case LF_WEATHER_TYPE_SNOW:
		set3(day_zenith, 162, 168, 178); set3(day_horizon, 204, 207, 213); gloom = 0.7f;
		break;
	case LF_WEATHER_TYPE_SUNNY:
	default:
		set3(day_zenith, 58, 118, 210); set3(day_horizon, 168, 204, 236); gloom = 0.0f;
		break;
	}
	set3(dusk_zenith, 62, 72, 124);
	set3(dusk_horizon, 232, 142, 88);
	set3(night_zenith, 7, 9, 22);
	set3(night_horizon, 18, 22, 42);
	/* grey weather mutes the dusk glow */
	mix3(dusk_horizon, day_horizon, gloom * 0.8f, dusk_horizon);
	mix3(dusk_zenith, day_zenith, gloom * 0.6f, dusk_zenith);
	mix3(night_zenith, (const guint8[]){ 14, 15, 18 }, gloom, night_zenith);
	mix3(night_horizon, (const guint8[]){ 26, 27, 30 }, gloom, night_horizon);

	if (!isfinite(sun_height))
		sun_height = 1.0f;
	/* day from 3 degrees of sun up to 15; the dusk glow peaks at the
	 * horizon and is gone 12 degrees either side */
	day = CLAMP((sun_height - 0.05f) / 0.2f, 0.0f, 1.0f);
	dusk = 1.0f - CLAMP(fabsf(sun_height + 0.02f) / 0.22f, 0.0f, 1.0f);
	mix3(night_zenith, day_zenith, day, tmp_z);
	mix3(night_horizon, day_horizon, day, tmp_h);
	mix3(tmp_z, dusk_zenith, dusk * 0.7f, out->zenith);
	mix3(tmp_h, dusk_horizon, dusk, out->horizon);

	/* the sun: warm low, white high, hidden behind heavy cloud */
	sun_shows = gloom < 0.5f;
	out->sun[0] = 255;
	out->sun[1] = (guint8)(200 + 50 * day);
	out->sun[2] = (guint8)(150 + 90 * day);
	out->sun[3] = sun_shows ? (guint8)(255 * (1.0f - gloom)) : 0;

	/* clouds: white lit, grey undersides; darker in storms, tinted at
	 * dusk, dim at night */
	{
		guint8 lit[3];
		guint8 shade[3];

		set3(lit, 250, 250, 252);
		set3(shade, 128, 134, 146);
		mix3(lit, (const guint8[]){ 150, 152, 160 }, gloom, lit);
		mix3(shade, (const guint8[]){ 56, 58, 66 }, gloom, shade);
		mix3(lit, (const guint8[]){ 250, 176, 130 }, dusk * 0.6f, lit);
		mix3((const guint8[]){ 30, 32, 44 }, lit, MAX(day, dusk * 0.6f), out->cloud_lit);
		mix3((const guint8[]){ 14, 15, 22 }, shade, MAX(day, dusk * 0.6f), out->cloud_shade);
	}
	out->stars = 1.0f - CLAMP(gloom * 1.5f, 0.0f, 1.0f);
}

gboolean
lf_sky_view_seasonal_tint(
	LfWorldSeason  season,
	guint          record,
	guint8        *out_rgba
){
	g_return_val_if_fail(out_rgba != NULL, FALSE);

	out_rgba[0] = out_rgba[1] = out_rgba[2] = out_rgba[3] = 255;
	switch (season) {
	case LF_WORLD_SEASON_SPRING:
		/* fresh, lighter greens */
		out_rgba[0] = 226; out_rgba[1] = 255; out_rgba[2] = 214;
		return TRUE;
	case LF_WORLD_SEASON_FALL:
		/* the records low in a nature set are its trees: they turn the
		 * most; bushes and rocks (high records) only warm a little */
		if (record <= 16) {
			out_rgba[0] = 255; out_rgba[1] = 186; out_rgba[2] = 120;
		} else {
			out_rgba[0] = 255; out_rgba[1] = 222; out_rgba[2] = 182;
		}
		return TRUE;
	case LF_WORLD_SEASON_SUMMER:
	case LF_WORLD_SEASON_WINTER:
	default:
		return FALSE;
	}
}

/* --- per frame --- */

static gboolean
option(
	LfConfig    *config,
	const gchar *name
){
	gboolean value;

	if (config == NULL)
		return FALSE;
	value = FALSE;
	g_object_get(config, name, &value, NULL);
	return value;
}

/* the hour the sky shows (with the rest's time-lapse) */
static gdouble
display_hours(
	LfSkyView   *self,
	LfSession   *session,
	LfWorldTime *clock
){
	gdouble hours;
	LfRest *rest;

	hours = (gdouble)lf_world_time_get_hour(clock) + lf_world_time_get_minute(clock) / 60.0 +
	        lf_world_time_get_second(clock) / 3600.0;
	rest = lf_session_get_rest(session);
	if (self->time_lapse && rest != NULL && lf_rest_is_resting(rest))
		hours += lf_rest_get_hour_progress(rest);
	return fmod(hours, 24.0);
}

/* the sun, both moons and the stars at @hours */
static void
sync_bodies(
	LfSkyView   *self,
	LfWorldTime *clock,
	gdouble      hours
){
	GrlVector3 v;
	GrlColor masser = { 255, 206, 186, 255 };
	GrlColor secunda = { 226, 232, 244, 255 };
	GrlColor sun;
	gdouble sun_angle;
	gdouble phase;
	gfloat dir[3];
	gfloat moon_alpha;
	gfloat night;

	sun_angle = lf_sky_view_sun_angle(hours);
	lrg_celestial_orbit_direction(sun_angle, 0.0, self->towards_sun);
	v.x = self->towards_sun[0];
	v.y = self->towards_sun[1];
	v.z = self->towards_sun[2];
	sun.r = self->preset.sun[0];
	sun.g = self->preset.sun[1];
	sun.b = self->preset.sun[2];
	sun.a = self->preset.sun[3];
	/* the painted sky has its own sun: only the procedural sky gets a disc */
	lrg_sky_bodies_set_sun(self->bodies, &v, self->procedural ? SUN_SIZE : 0.0f, &sun);

	/* the moons fade by day and behind heavy cloud */
	night = lrg_celestial_night_factor(self->towards_sun[1]);
	moon_alpha = (0.35f + 0.65f * night) * (0.25f + 0.75f * self->preset.stars);

	phase = lf_sky_view_moon_phase(clock, TRUE);
	lrg_celestial_orbit_direction(lrg_celestial_moon_orbit_angle(sun_angle, phase), MASSER_TILT, dir);
	v.x = dir[0]; v.y = dir[1]; v.z = dir[2];
	masser.a = (guint8)(255.0f * moon_alpha);
	lrg_sky_bodies_set_moon(self->bodies, 0, &v, MASSER_SIZE, &masser, phase);

	phase = lf_sky_view_moon_phase(clock, FALSE);
	lrg_celestial_orbit_direction(lrg_celestial_moon_orbit_angle(sun_angle, phase), SECUNDA_TILT, dir);
	v.x = dir[0]; v.y = dir[1]; v.z = dir[2];
	secunda.a = (guint8)(255.0f * moon_alpha);
	lrg_sky_bodies_set_moon(self->bodies, 1, &v, SECUNDA_SIZE, &secunda, phase);

	/* the stars wheel with the sun and drift a full turn a year, so
	 * each season has its own night sky */
	lrg_sky_bodies_set_star_rotation(self->bodies,
	                                 sun_angle + 2.0 * G_PI *
	                                 (gdouble)lf_world_time_get_day_of_year(clock) / 360.0, 0.0);
	lrg_sky_bodies_set_star_visibility(self->bodies, night * self->preset.stars);
}

/* the distant weather and its lightning */
static void
sync_storms(
	LfSkyView    *self,
	LfAtmosphere *atmosphere,
	LfWorldTime  *clock,
	gint          map_x,
	gint          map_y,
	gdouble       delta
){
	gint storm;
	guint i;

	self->n_sightings = 0;
	if (atmosphere == NULL || (!self->storms_on && !self->curtains_on) || !self->outside)
		return;
	self->n_sightings = lf_atmosphere_find_near(atmosphere, map_x + 0.5, map_y + 0.5,
	                                            lf_world_time_get_season(clock),
	                                            (gint64)(lf_world_time_to_classic(clock) / 1440u),
	                                            self->sightings);

	/* lightning plays in the strongest storm (sightings come storms first) */
	storm = -1;
	for (i = 0; i < self->n_sightings && self->storms_on; i++) {
		if (self->sightings[i].weather == LF_WEATHER_TYPE_THUNDER) {
			storm = (gint)i;
			break;
		}
	}
	if (storm < 0) {
		if (lrg_weather_effect_is_active(LRG_WEATHER_EFFECT(self->storm_lightning)))
			lrg_weather_effect_deactivate(LRG_WEATHER_EFFECT(self->storm_lightning));
		return;
	}
	if (!lrg_weather_effect_is_active(LRG_WEATHER_EFFECT(self->storm_lightning))) {
		lrg_weather_effect_activate(LRG_WEATHER_EFFECT(self->storm_lightning));
		lrg_weather_effect_set_intensity(LRG_WEATHER_EFFECT(self->storm_lightning), 1.0f);
	}
	/* every 3 to 11 s a strike somewhere in the storm: its distance and
	 * bearing scattered over the cell, so the thunder delays vary */
	self->strike_timer -= delta;
	if (self->strike_timer <= 0.0) {
		const LfAtmosphereSighting *st;
		gfloat spread;

		st = &self->sightings[storm];
		spread = (gfloat)(CELL_METRES * 0.5 / st->distance);
		lrg_lightning_strike_at(self->storm_lightning,
		                        st->distance + (gfloat)g_rand_double_range(self->rand, -0.4, 0.4) *
		                        (gfloat)CELL_METRES,
		                        st->bearing + (gfloat)g_rand_double_range(self->rand, -spread, spread));
		self->strike_sighting = storm;
		self->strike_timer = g_rand_double_range(self->rand, 3.0, 11.0);
	}
	lrg_weather_effect_update(LRG_WEATHER_EFFECT(self->storm_lightning), (gfloat)delta);
}

/* footprints in lying snow, a stride apart */
static void
sync_tracks(
	LfSkyView    *self,
	LfSession    *session,
	LfOverworld  *overworld,
	LfAtmosphere *atmosphere
){
	LrgSnowCover *snow;
	gdouble origin[3];
	gfloat feet[3];
	gdouble x;
	gdouble z;

	if (atmosphere == NULL || overworld == NULL || !self->snow_on || !self->outside)
		return;
	snow = lf_atmosphere_get_snow(atmosphere);
	if (lrg_snow_cover_get_level(snow) < 0.05)
		return;
	lf_session_get_player_position(session, feet);
	lf_streaming_plan_get_absolute_origin(lf_overworld_get_streaming_plan(overworld), origin);
	x = feet[0] + origin[0];
	z = feet[2] + origin[2];
	if (self->track_known && hypot(x - self->last_track[0], z - self->last_track[1]) < TRACK_STRIDE)
		return;
	/* teleports and fast travel restart the trail; the feet alternate
	 * either side of the way walked */
	if (!self->track_known || hypot(x - self->last_track[0], z - self->last_track[1]) < 4.0) {
		gdouble dx;
		gdouble dz;
		gdouble len;
		gdouble side;

		dx = self->track_known ? x - self->last_track[0] : 0.0;
		dz = self->track_known ? z - self->last_track[1] : 0.0;
		len = hypot(dx, dz);
		side = self->left_foot ? TRACK_SIDE : -TRACK_SIDE;
		if (len > 1e-6)
			lrg_snow_cover_stamp(snow, x - dz / len * side, z + dx / len * side, TRACK_RADIUS, 0.9);
		else
			lrg_snow_cover_stamp(snow, x, z, TRACK_RADIUS, 0.9);
		self->left_foot = !self->left_foot;
	}
	self->last_track[0] = x;
	self->last_track[1] = z;
	self->track_known = TRUE;
}

void
lf_sky_view_sync(
	LfSkyView   *self,
	LfSession   *session,
	LfOverworld *overworld,
	gdouble      delta
){
	LfConfig *config;
	LfWorldTime *clock;
	LfWeather *weather;
	LfAtmosphere *atmosphere;
	LfWorld *world;
	LfWeatherType type;
	gdouble previous_hours;
	gfloat target_cover;
	gint map_x;
	gint map_y;
	gint64 day;

	g_return_if_fail(LF_IS_SKY_VIEW(self));
	g_return_if_fail(LF_IS_SESSION(session));

	if (!isfinite(delta) || delta < 0.0)
		delta = 0.0;
	g_weak_ref_set(&self->session, session);
	config = lf_session_get_config(session);
	self->bodies_on = option(config, "video-sky-bodies");
	self->procedural = option(config, "video-sky-procedural");
	self->clouds_on = option(config, "video-sky-clouds");
	self->shadows_on = self->clouds_on && option(config, "video-sky-cloud-shadows");
	self->time_lapse = option(config, "video-sky-time-lapse");
	/* M14 integration (U14.2 x U14.8): the horizon's flashes follow the
	 * global flash intensity, as the overhead storm's do */
	self->flash_scale = (gfloat)lf_a11y_get_flash_intensity(config);
	self->storms_on = option(config, "weather-fronts") && option(config, "weather-distant-storms");
	self->curtains_on = option(config, "weather-fronts") && option(config, "weather-rain-curtains");
	self->thunder_on = option(config, "weather-thunder-delay");
	self->wind_on = option(config, "weather-wind");
	self->snow_on = option(config, "weather-snow-cover");

	clock = lf_session_get_world_time(session);
	weather = lf_session_get_weather(session);
	atmosphere = lf_atmosphere_get_for_session(session);
	world = lf_session_get_world(session);
	if (clock == NULL || world == NULL)
		return;
	self->outside = lf_world_get_space(world) == LF_SPACE_EXTERIOR;
	if (!lf_world_get_map_pixel(world, &map_x, &map_y)) {
		map_x = 500;
		map_y = 250;
	}
	day = (gint64)(lf_world_time_to_classic(clock) / 1440u);
	type = weather != NULL ? lf_weather_get_weather(weather) : LF_WEATHER_TYPE_SUNNY;

	/* --- time and the preset --- */
	previous_hours = self->display_hours;
	self->display_hours = display_hours(self, session, clock);
	{
		gfloat dir[3];

		lrg_celestial_orbit_direction(lf_sky_view_sun_angle(self->display_hours), 0.0, dir);
		lf_sky_view_get_preset(type, dir[1], &self->preset);
	}
	sync_bodies(self, clock, self->display_hours);

	/* --- the wind of the day --- */
	self->wind[0] = 1.0f;
	self->wind[1] = 0.0f;
	self->wind_strength = 0.0f;
	if (atmosphere != NULL && self->wind_on)
		lf_atmosphere_get_wind(atmosphere, day, &self->wind[0], &self->wind[1], &self->wind_strength);
	self->wind_time += delta;

	/* --- the clouds: cover eases to the weather's, drift with the wind
	 * (faster aloft); a time-lapse rest drifts them with the hours --- */
	/* the weather's own cover; the fronts can only add cloud to it */
	target_cover = lf_atmosphere_cover_for_weather(type);
	if (atmosphere != NULL && option(config, "weather-fronts"))
		target_cover = MAX(lf_atmosphere_get_cloud_cover(atmosphere, map_x + 0.5, map_y + 0.5),
		                   target_cover * 0.9f);
	{
		guint64 now;

		now = lf_world_time_to_seconds(clock);
		if (self->cover_known && (now > self->cover_clock + (guint64)COVER_SNAP ||
		                          now < self->cover_clock))
			self->cover_known = FALSE;
		self->cover_clock = now;
	}
	if (!self->cover_known) {
		self->cover = target_cover;
		self->cover_known = TRUE;
	} else if (self->cover < target_cover) {
		self->cover = MIN(target_cover, self->cover + COVER_RATE * (gfloat)delta);
	} else {
		self->cover = MAX(target_cover, self->cover - COVER_RATE * (gfloat)delta);
	}
	lrg_cloud_layer_set_coverage(self->clouds, self->clouds_on ? self->cover : 0.0f);
	{
		gfloat speed;
		gdouble drift;
		GrlColor lit;
		GrlColor shade;
		gdouble lapse_hours;

		speed = 6.0f + 18.0f * self->wind_strength;
		lrg_cloud_layer_set_wind(self->clouds, self->wind[0] * speed, self->wind[1] * speed);
		drift = delta;
		lapse_hours = self->display_hours - previous_hours;
		if (lapse_hours < 0.0)
			lapse_hours += 24.0;
		/* while the hours fly by, the clouds do too (a quarter of the
		 * real drift keeps them readable) */
		if (self->time_lapse && lf_session_get_rest(session) != NULL &&
		    lf_rest_is_resting(lf_session_get_rest(session)) && lapse_hours < 2.0)
			drift = MAX(drift, lapse_hours * 3600.0 * 0.25);
		lrg_cloud_layer_advance(self->clouds, drift);
		lit.r = self->preset.cloud_lit[0]; lit.g = self->preset.cloud_lit[1];
		lit.b = self->preset.cloud_lit[2]; lit.a = 255;
		shade.r = self->preset.cloud_shade[0]; shade.g = self->preset.cloud_shade[1];
		shade.b = self->preset.cloud_shade[2]; shade.a = 255;
		lrg_cloud_layer_set_colors(self->clouds, &lit, &shade);
		lrg_cloud_layer_set_shadow_strength(self->clouds, self->shadows_on ? 0.45f : 0.0f);
	}
	if (overworld != NULL) {
		gdouble origin[3];

		lf_streaming_plan_get_absolute_origin(lf_overworld_get_streaming_plan(overworld), origin);
		lrg_cloud_layer_set_world_origin(self->clouds, origin[0], origin[1], origin[2]);
	}
	lrg_ground_overlay_set_sun_direction(self->overlay, self->towards_sun);
	lrg_ground_overlay_set_cloud_layer(self->overlay, self->shadows_on ? self->clouds : NULL);
	lrg_ground_overlay_set_snow_cover(self->overlay,
	                                  self->snow_on && atmosphere != NULL ?
	                                  lf_atmosphere_get_snow(atmosphere) : NULL);
	{
		GrlColor snow_colour;
		gfloat light;

		/* the snow takes the day's light (the overlay is unlit) */
		/* by day, dimmer under grey skies; a little of the ground's own
		 * texture shows through (alpha 0.9) */
		light = 0.18f + 0.82f * CLAMP((self->towards_sun[1] + 0.05f) / 0.3f, 0.0f, 1.0f);
		light *= 0.7f + 0.3f * self->preset.stars;
		snow_colour.r = (guint8)(236.0f * light);
		snow_colour.g = (guint8)(240.0f * light);
		snow_colour.b = (guint8)(248.0f * light);
		snow_colour.a = 230;
		lrg_ground_overlay_set_snow_color(self->overlay, &snow_colour);
	}

	/* --- the horizon and the snow underfoot --- */
	sync_storms(self, atmosphere, clock, map_x, map_y, delta);
	sync_tracks(self, session, overworld, atmosphere);

	/* --- the overworld follows the ground and flat options --- */
	if (overworld != NULL) {
		lf_overworld_set_snow_ground(overworld, self->snow_on);
		lf_overworld_set_seasonal_flats(overworld, option(config, "weather-seasonal-flats"));
	}
}

gboolean
lf_sky_view_is_procedural(LfSkyView *self)
{
	g_return_val_if_fail(LF_IS_SKY_VIEW(self), FALSE);
	return self->procedural;
}

void
lf_sky_view_apply_dome(
	LfSkyView  *self,
	LrgSkyDome *dome
){
	GrlColor zenith;
	GrlColor horizon;
	GrlColor hidden = { 0, 0, 0, 0 };
	GrlVector3 sun;

	g_return_if_fail(LF_IS_SKY_VIEW(self));
	g_return_if_fail(LRG_IS_SKY_DOME(dome));

	zenith.r = self->preset.zenith[0]; zenith.g = self->preset.zenith[1];
	zenith.b = self->preset.zenith[2]; zenith.a = 255;
	horizon.r = self->preset.horizon[0]; horizon.g = self->preset.horizon[1];
	horizon.b = self->preset.horizon[2]; horizon.a = 255;
	lrg_sky_dome_set_band_texture(dome, NULL);
	lrg_sky_dome_set_zenith_color(dome, &zenith);
	lrg_sky_dome_set_horizon_color(dome, &horizon);
	sun.x = self->towards_sun[0];
	sun.y = self->towards_sun[1];
	sun.z = self->towards_sun[2];
	lrg_sky_dome_set_sun_direction(dome, &sun);
	/* the bodies draw the sun over the clouds' layer order */
	lrg_sky_dome_set_sun_color(dome, &hidden);
}

/* one soft blob: a fan whose centre is @rgba and rim transparent */
static void
soft_blob(
	const gfloat *centre,
	const gfloat *right,
	const gfloat *up,
	gfloat        half_w,
	gfloat        half_h,
	const guint8 *rgba
){
	guint k;

	rlBegin(RL_TRIANGLES);
	for (k = 0; k < 20; k++) {
		gfloat a0;
		gfloat a1;

		a0 = (gfloat)k / 20.0f * 2.0f * (gfloat)G_PI;
		a1 = (gfloat)(k + 1) / 20.0f * 2.0f * (gfloat)G_PI;
		rlColor4ub(rgba[0], rgba[1], rgba[2], rgba[3]);
		rlVertex3f(centre[0], centre[1], centre[2]);
		rlColor4ub(rgba[0], rgba[1], rgba[2], 0);
		rlVertex3f(centre[0] + right[0] * cosf(a1) * half_w, centre[1] + up[1] * sinf(a1) * half_h,
		           centre[2] + right[2] * cosf(a1) * half_w);
		rlVertex3f(centre[0] + right[0] * cosf(a0) * half_w, centre[1] + up[1] * sinf(a0) * half_h,
		           centre[2] + right[2] * cosf(a0) * half_w);
	}
	rlEnd();
}

/* storms and showers on the horizon (and the bolt in the storm) */
static void
draw_horizon(
	LfSkyView    *self,
	const gfloat *eye,
	gfloat        radius
){
	gfloat flash;
	guint i;

	if (self->n_sightings == 0)
		return;
	flash = lrg_lightning_get_flash_level(self->storm_lightning) * self->flash_scale;

	rlDrawRenderBatchActive();
	rlDisableDepthTest();
	rlDisableDepthMask();
	rlDisableBackfaceCulling();
	rlSetTexture(0);
	for (i = 0; i < self->n_sightings; i++) {
		const LfAtmosphereSighting *s;
		gfloat dir[3];
		gfloat right[3];
		gfloat up[3] = { 0.0f, 1.0f, 0.0f };
		gfloat centre[3];
		gfloat base;
		gfloat top;
		gfloat half_w;
		gfloat dist;
		gboolean storm;
		guint8 cloud[4];
		guint k;

		s = &self->sightings[i];
		storm = s->weather == LF_WEATHER_TYPE_THUNDER;
		dir[0] = cosf(s->bearing);
		dir[1] = 0.0f;
		dir[2] = sinf(s->bearing);
		right[0] = -dir[2];
		right[1] = 0.0f;
		right[2] = dir[0];
		/* angles seen from the eye at the real distance, drawn at the sky */
		dist = radius * 0.86f;
		base = dist * STORM_BASE / s->distance;
		top = dist * (storm ? STORM_TOP : STORM_TOP * 0.55f) / s->distance;
		half_w = dist * (CELL_METRES * 0.75f) / s->distance;

		/* the rain curtain: a darker veil from the cloud base down */
		if (self->curtains_on) {
			guint8 veil_top;
			guint8 veil_bottom;
			guint8 shade;

			shade = s->weather == LF_WEATHER_TYPE_SNOW ? 200 : 88;
			veil_top = (guint8)(70.0f + 90.0f * s->strength);
			veil_bottom = (guint8)(20.0f + 30.0f * s->strength);
			/* soft shafts: each column fades to nothing at its sides
			 * and its foot, leaning a little with the wind */
			rlBegin(RL_QUADS);
			for (k = 0; k < 9; k++) {
				gfloat c;
				gfloat hw;
				gfloat lean;
				gint side;

				c = -half_w * 0.85f + half_w * 1.7f * ((gfloat)k + 0.5f) / 9.0f;
				hw = half_w * 1.7f / 9.0f * (0.7f + 0.25f * (gfloat)(k % 3));
				lean = (self->wind[0] * right[0] + self->wind[1] * right[2]) * base * 0.25f;
				for (side = -1; side <= 1; side += 2) {
					gfloat in;
					gfloat out;

					in = c;
					out = c + (gfloat)side * hw;
					rlColor4ub(shade, shade, (guint8)MIN(255, shade + 16), 0);
					rlVertex3f(eye[0] + dir[0] * dist + right[0] * (out + lean), eye[1] - base * 0.2f,
					           eye[2] + dir[2] * dist + right[2] * (out + lean));
					rlColor4ub(shade, shade, (guint8)MIN(255, shade + 16), veil_bottom);
					rlVertex3f(eye[0] + dir[0] * dist + right[0] * (in + lean), eye[1] - base * 0.2f,
					           eye[2] + dir[2] * dist + right[2] * (in + lean));
					rlColor4ub(shade, shade, (guint8)MIN(255, shade + 16), veil_top);
					rlVertex3f(eye[0] + dir[0] * dist + right[0] * in, eye[1] + base,
					           eye[2] + dir[2] * dist + right[2] * in);
					rlColor4ub(shade, shade, (guint8)MIN(255, shade + 16), 0);
					rlVertex3f(eye[0] + dir[0] * dist + right[0] * out, eye[1] + base,
					           eye[2] + dir[2] * dist + right[2] * out);
				}
			}
			rlEnd();
		}

		/* the cloud mass: soft blobs from the base to the top, lit by
		 * the flash in the storm being struck */
		if (storm || self->curtains_on) {
			guint8 grey;
			gfloat lit;

			lit = ((gint)i == self->strike_sighting) ? flash : 0.0f;
			grey = storm ? 70 : 118;
			grey = (guint8)MIN(255.0f, grey * (0.4f + 0.6f * self->preset.horizon[1] / 200.0f) + 160.0f * lit);
			cloud[0] = grey;
			cloud[1] = grey;
			cloud[2] = (guint8)MIN(255, grey + 12);
			cloud[3] = (guint8)(storm ? 235 : 190);
			for (k = 0; k < 4; k++) {
				gfloat h;

				h = base + (top - base) * ((gfloat)k + 0.5f) / 4.0f;
				centre[0] = eye[0] + dir[0] * dist + right[0] * half_w * 0.18f * ((gfloat)(k % 2) - 0.5f);
				centre[1] = eye[1] + h;
				centre[2] = eye[2] + dir[2] * dist + right[2] * half_w * 0.18f * ((gfloat)(k % 2) - 0.5f);
				soft_blob(centre, right, up, half_w * (1.1f - 0.15f * (gfloat)k),
				          (top - base) * 0.42f, cloud);
			}
		}
	}

	/* the bolt, from the LrgLightning's origin-camera space onto the sky */
	if (self->storms_on && self->strike_sighting >= 0 &&
	    lrg_lightning_get_bolt_point_count(self->storm_lightning) > 1) {
		guint n;
		guint k;
		guint8 a;

		n = lrg_lightning_get_bolt_point_count(self->storm_lightning);
		a = (guint8)(255.0f * CLAMP(flash * 1.4f, 0.0f, 1.0f));
		rlSetBlendMode(RL_BLEND_ADDITIVE);
		rlBegin(RL_LINES);
		for (k = 0; k + 1 < n; k++) {
			GrlVector3 p;
			GrlVector3 q;
			gfloat lp;
			gfloat lq;
			gfloat d;

			lrg_lightning_get_bolt_point(self->storm_lightning, k, &p);
			lrg_lightning_get_bolt_point(self->storm_lightning, k + 1, &q);
			lp = sqrtf(p.x * p.x + p.y * p.y + p.z * p.z);
			lq = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z);
			if (lp < 1.0f || lq < 1.0f)
				continue;
			d = radius * 0.85f;
			rlColor4ub(235, 230, 255, a);
			rlVertex3f(eye[0] + p.x / lp * d, eye[1] + p.y / lp * d, eye[2] + p.z / lp * d);
			rlVertex3f(eye[0] + q.x / lq * d, eye[1] + q.y / lq * d, eye[2] + q.z / lq * d);
		}
		rlEnd();
		rlDrawRenderBatchActive();
		rlSetBlendMode(RL_BLEND_ALPHA);
	}

	rlDrawRenderBatchActive();
	rlEnableBackfaceCulling();
	rlEnableDepthMask();
	rlEnableDepthTest();
}

void
lf_sky_view_draw_sky(
	LfSkyView    *self,
	const gfloat *eye,
	gfloat        sky_radius
){
	GrlVector3 e;

	g_return_if_fail(LF_IS_SKY_VIEW(self));
	g_return_if_fail(eye != NULL);

	e.x = eye[0];
	e.y = eye[1];
	e.z = eye[2];
	lrg_sky_bodies_set_radius(self->bodies, sky_radius);
	if (self->bodies_on || self->procedural)
		lrg_sky_bodies_draw(self->bodies, &e);
	/* the deck, then the storms beyond it: their towers rise over its
	 * far, faded edge */
	if (self->clouds_on)
		lrg_cloud_layer_draw(self->clouds, &e, sky_radius, self->towards_sun);
	draw_horizon(self, eye, sky_radius);
}

gboolean
lf_sky_view_begin_ground(
	LfSkyView  *self,
	LrgTerrain *terrain
){
	g_return_val_if_fail(LF_IS_SKY_VIEW(self), FALSE);
	g_return_val_if_fail(LRG_IS_TERRAIN(terrain), FALSE);

	if (!self->shadows_on && !self->snow_on)
		return FALSE;
	return lrg_ground_overlay_begin(self->overlay, terrain);
}

GrlShader *
lf_sky_view_begin_objects(
	LfSkyView  *self,
	LrgTerrain *terrain
){
	gdouble origin[3];

	g_return_val_if_fail(LF_IS_SKY_VIEW(self), NULL);
	g_return_val_if_fail(LRG_IS_TERRAIN(terrain), NULL);

	if (!self->shadows_on && !self->snow_on)
		return NULL;
	lrg_terrain_get_origin(terrain, &origin[0], &origin[1], &origin[2]);
	return lrg_ground_overlay_begin_objects(self->overlay, origin);
}

void
lf_sky_view_set_object_matrix(
	LfSkyView    *self,
	const gfloat *matrix
){
	g_return_if_fail(LF_IS_SKY_VIEW(self));
	lrg_ground_overlay_set_model_matrix(self->overlay, matrix);
}

void
lf_sky_view_end_objects(LfSkyView *self)
{
	g_return_if_fail(LF_IS_SKY_VIEW(self));
	lrg_ground_overlay_end_objects(self->overlay);
}

void
lf_sky_view_end_ground(
	LfSkyView  *self,
	LrgTerrain *terrain
){
	g_return_if_fail(LF_IS_SKY_VIEW(self));
	lrg_ground_overlay_end(self->overlay, terrain);
}

gboolean
lf_sky_view_get_wind(
	LfSkyView *self,
	gfloat    *out_x,
	gfloat    *out_z,
	gfloat    *out_lean,
	gfloat    *out_gust,
	gfloat    *out_frequency,
	gdouble   *out_time
){
	g_return_val_if_fail(LF_IS_SKY_VIEW(self), FALSE);
	g_return_val_if_fail(out_x != NULL && out_z != NULL && out_lean != NULL, FALSE);
	g_return_val_if_fail(out_gust != NULL && out_frequency != NULL && out_time != NULL, FALSE);

	*out_x = self->wind[0];
	*out_z = self->wind[1];
	*out_time = self->wind_time;
	if (!self->wind_on) {
		*out_lean = 0.0f;
		*out_gust = 0.0f;
		*out_frequency = 0.0f;
		return FALSE;
	}
	/* a breeze leans a tree a few percent of its height, a gale a lot */
	*out_lean = 0.008f + 0.05f * self->wind_strength;
	*out_gust = 0.006f + 0.035f * self->wind_strength;
	*out_frequency = 1.1f + 1.8f * self->wind_strength;
	return TRUE;
}

LrgSkyBodies *
lf_sky_view_get_bodies(LfSkyView *self)
{
	g_return_val_if_fail(LF_IS_SKY_VIEW(self), NULL);
	return self->bodies;
}

LrgCloudLayer *
lf_sky_view_get_clouds(LfSkyView *self)
{
	g_return_val_if_fail(LF_IS_SKY_VIEW(self), NULL);
	return self->clouds;
}

void
lf_sky_view_get_preset_now(
	LfSkyView   *self,
	LfSkyPreset *out
){
	g_return_if_fail(LF_IS_SKY_VIEW(self));
	g_return_if_fail(out != NULL);
	*out = self->preset;
}

gdouble
lf_sky_view_get_display_hours(LfSkyView *self)
{
	g_return_val_if_fail(LF_IS_SKY_VIEW(self), 0.0);
	return self->display_hours;
}

guint
lf_sky_view_get_sighting_count(LfSkyView *self)
{
	g_return_val_if_fail(LF_IS_SKY_VIEW(self), 0);
	return self->n_sightings;
}

gboolean
lf_sky_view_strike(LfSkyView *self)
{
	guint i;

	g_return_val_if_fail(LF_IS_SKY_VIEW(self), FALSE);

	for (i = 0; i < self->n_sightings; i++) {
		if (self->sightings[i].weather != LF_WEATHER_TYPE_THUNDER)
			continue;
		if (!lrg_weather_effect_is_active(LRG_WEATHER_EFFECT(self->storm_lightning))) {
			lrg_weather_effect_activate(LRG_WEATHER_EFFECT(self->storm_lightning));
			lrg_weather_effect_set_intensity(LRG_WEATHER_EFFECT(self->storm_lightning), 1.0f);
		}
		lrg_lightning_strike_at(self->storm_lightning, self->sightings[i].distance,
		                        self->sightings[i].bearing);
		self->strike_sighting = (gint)i;
		return TRUE;
	}
	return FALSE;
}

void
lf_sky_view_release_gpu(LfSkyView *self)
{
	g_return_if_fail(LF_IS_SKY_VIEW(self));

	lrg_cloud_layer_release_gpu(self->clouds);
	lrg_ground_overlay_release_gpu(self->overlay);
}

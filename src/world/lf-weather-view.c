/*
 * lf-weather-view.c - rain, snow, fog and lightning on screen
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The state lives in libregnum's weather module: one LrgWeather per
 * precipitation, switched by LrgWeatherManager with its fades, the
 * effects' intensities, colours and wind, LrgLightning's flashes.  The
 * screen particles are librefall's: normalized positions advanced by the
 * effects' speeds, so the update is GPU-free and the draw only scales
 * them to the screen.  Daggerfall Unity's PlayerWeather (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop) decides when they show:
 * rain for rain and thunder, snow for snow, nothing inside.  See
 * docs/world/weather.org.
 */

#include "librefall.h"
#include "world/lf-weather-view.h"

#include <libregnum.h>
#include <math.h>

/* the falling speed of a full-intensity particle, screens per second */
#define RAIN_SPEED (1.6f)
#define SNOW_SPEED (0.12f)
/* streak length (screen heights) and the fog veil's strongest alpha */
#define RAIN_LENGTH (0.035f)
#define FOG_VEIL_ALPHA (0.45f)

typedef struct {
	gfloat x;      /* 0 .. 1 across the screen */
	gfloat y;      /* 0 .. 1 down the screen */
	gfloat speed;  /* 0.7 .. 1.3 of the base speed */
	gfloat phase;  /* snow sway */
} Particle;

struct _LfWeatherView {
	GObject             parent_instance;

	LrgWeatherManager  *manager;     /* owned */
	LrgRain            *rain;        /* borrowed from their weathers */
	LrgRain            *storm_rain;
	LrgLightning       *lightning;
	LrgSnow            *snow;
	LrgFog             *fog;
	gchar              *active;      /* id shown, NULL clear */
	LfSpace             space;

	Particle            particles[LF_WEATHER_VIEW_MAX_PARTICLES];
	guint               shown;       /* particles drawn this frame */
	GRand              *rand;        /* presentation only */
	gfloat              time;
};

G_DEFINE_FINAL_TYPE(LfWeatherView, lf_weather_view, G_TYPE_OBJECT)

static void
lf_weather_view_finalize(GObject *object)
{
	LfWeatherView *self;

	self = LF_WEATHER_VIEW(object);
	g_clear_object(&self->manager);
	g_free(self->active);
	g_rand_free(self->rand);
	G_OBJECT_CLASS(lf_weather_view_parent_class)->finalize(object);
}

static void
lf_weather_view_class_init(LfWeatherViewClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_weather_view_finalize;
}

/* registers @effect under a new weather @id (the weather keeps it) */
static LrgWeather *
add_weather(
	LfWeatherView     *self,
	const gchar       *id,
	const gchar       *name
){
	g_autoptr(LrgWeather) weather = NULL;

	weather = lrg_weather_new(id, name);
	lrg_weather_manager_register_weather(self->manager, weather);
	return weather;
}

static void
lf_weather_view_init(LfWeatherView *self)
{
	LrgWeather *weather;
	guint i;

	self->rand = g_rand_new_with_seed(0x5eedu);
	self->space = LF_SPACE_NONE;
	self->manager = lrg_weather_manager_new();
	lrg_weather_manager_set_day_night_enabled(self->manager, FALSE);

	/* rain: steady grey streaks */
	weather = add_weather(self, "rain", "Rain");
	self->rain = lrg_rain_new();
	lrg_weather_effect_set_target_intensity(LRG_WEATHER_EFFECT(self->rain), 0.6f);
	lrg_rain_set_color(self->rain, 170, 180, 200, 150);
	lrg_weather_add_effect(weather, LRG_WEATHER_EFFECT(self->rain));
	g_object_unref(self->rain);

	/* storm: heavier rain with lightning */
	weather = add_weather(self, "storm", "Thunderstorm");
	self->storm_rain = lrg_rain_new();
	lrg_weather_effect_set_target_intensity(LRG_WEATHER_EFFECT(self->storm_rain), 1.0f);
	lrg_rain_set_color(self->storm_rain, 150, 160, 185, 170);
	lrg_weather_add_effect(weather, LRG_WEATHER_EFFECT(self->storm_rain));
	g_object_unref(self->storm_rain);
	self->lightning = lrg_lightning_new();
	lrg_weather_effect_set_target_intensity(LRG_WEATHER_EFFECT(self->lightning), 1.0f);
	lrg_weather_add_effect(weather, LRG_WEATHER_EFFECT(self->lightning));
	g_object_unref(self->lightning);

	/* snow: slow white flakes */
	weather = add_weather(self, "snow", "Snow");
	self->snow = lrg_snow_new();
	lrg_weather_effect_set_target_intensity(LRG_WEATHER_EFFECT(self->snow), 0.7f);
	lrg_snow_set_color(self->snow, 240, 240, 250, 220);
	lrg_weather_add_effect(weather, LRG_WEATHER_EFFECT(self->snow));
	g_object_unref(self->snow);

	/* fog: a grey veil */
	weather = add_weather(self, "fog", "Fog");
	self->fog = lrg_fog_new();
	lrg_weather_effect_set_target_intensity(LRG_WEATHER_EFFECT(self->fog), 1.0f);
	lrg_fog_set_color(self->fog, 128, 128, 128, 255);
	lrg_weather_add_effect(weather, LRG_WEATHER_EFFECT(self->fog));
	g_object_unref(self->fog);

	for (i = 0; i < LF_WEATHER_VIEW_MAX_PARTICLES; i++) {
		self->particles[i].x = (gfloat)g_rand_double(self->rand);
		self->particles[i].y = (gfloat)g_rand_double(self->rand);
		self->particles[i].speed = (gfloat)g_rand_double_range(self->rand, 0.7, 1.3);
		self->particles[i].phase = (gfloat)g_rand_double_range(self->rand, 0.0, 2.0 * G_PI);
	}
}

LfWeatherView *
lf_weather_view_new(void)
{
	return (LfWeatherView *)g_object_new(LF_TYPE_WEATHER_VIEW, NULL);
}

/* PlayerWeather.SetWeather: which registered weather a type shows */
static const gchar *
weather_id(
	LfWeather *weather,
	LfSpace    space
){
	if (weather == NULL || space != LF_SPACE_EXTERIOR)
		return NULL;
	switch (lf_weather_get_weather(weather)) {
	case LF_WEATHER_TYPE_RAIN:
		return "rain";
	case LF_WEATHER_TYPE_THUNDER:
		return "storm";
	case LF_WEATHER_TYPE_SNOW:
		return "snow";
	case LF_WEATHER_TYPE_FOG:
		return "fog";
	case LF_WEATHER_TYPE_SUNNY:
	case LF_WEATHER_TYPE_CLOUDY:
	case LF_WEATHER_TYPE_OVERCAST:
	default:
		return NULL;
	}
}

void
lf_weather_view_sync(
	LfWeatherView *self,
	LfWeather     *weather,
	LfSpace        space
){
	const gchar *id;
	gboolean space_changed;

	g_return_if_fail(LF_IS_WEATHER_VIEW(self));
	g_return_if_fail(weather == NULL || LF_IS_WEATHER(weather));

	id = weather_id(weather, space);
	space_changed = space != self->space;
	self->space = space;
	if (g_strcmp0(id, self->active) == 0)
		return;

	g_free(self->active);
	self->active = g_strdup(id);
	/* doors switch at once; the sky changes slowly */
	lrg_weather_manager_set_weather(self->manager, id,
	                                space_changed ? 0.0f : LF_WEATHER_VIEW_TRANSITION);
}

/* the effect whose intensity scales the particles, or NULL */
static LrgWeatherEffect *
particle_effect(LfWeatherView *self)
{
	if (g_strcmp0(self->active, "rain") == 0)
		return LRG_WEATHER_EFFECT(self->rain);
	if (g_strcmp0(self->active, "storm") == 0)
		return LRG_WEATHER_EFFECT(self->storm_rain);
	if (g_strcmp0(self->active, "snow") == 0)
		return LRG_WEATHER_EFFECT(self->snow);
	return NULL;
}

void
lf_weather_view_update(
	LfWeatherView *self,
	gfloat         delta
){
	LrgWeatherEffect *effect;
	gboolean snowing;
	gfloat wind_x;
	gfloat wind_y;
	gfloat speed;
	guint i;

	g_return_if_fail(LF_IS_WEATHER_VIEW(self));

	if (!isfinite(delta) || delta < 0.0f)
		delta = 0.0f;
	self->time += delta;
	lrg_weather_manager_update(self->manager, delta);

	effect = particle_effect(self);
	if (effect == NULL || !lrg_weather_effect_is_active(effect)) {
		self->shown = 0;
		return;
	}
	self->shown = (guint)((gfloat)LF_WEATHER_VIEW_MAX_PARTICLES *
	                      CLAMP(lrg_weather_effect_get_intensity(effect), 0.0f, 1.0f));

	/* fall, drift with the wind, wrap around the screen */
	snowing = effect == LRG_WEATHER_EFFECT(self->snow);
	lrg_weather_effect_get_wind(effect, &wind_x, &wind_y);
	speed = snowing ? SNOW_SPEED : RAIN_SPEED;
	for (i = 0; i < self->shown; i++) {
		Particle *p;

		p = &self->particles[i];
		p->y += speed * p->speed * delta;
		p->x += (wind_x * 0.05f + (snowing ? 0.02f * sinf(self->time + p->phase) : 0.0f)) *
		        delta;
		if (p->y > 1.0f) {
			p->y -= 1.0f;
			p->x = (gfloat)g_rand_double(self->rand);
		}
		p->x -= floorf(p->x);
	}
}

void
lf_weather_view_draw(
	LfWeatherView *self,
	gint           screen_width,
	gint           screen_height
){
	LrgWeatherEffect *effect;
	GrlColor color;
	guint8 r;
	guint8 g;
	guint8 b;
	guint8 a;
	guint i;

	g_return_if_fail(LF_IS_WEATHER_VIEW(self));

	if (screen_width <= 0 || screen_height <= 0)
		return;

	/* --- the fog veil --- */
	if (g_strcmp0(self->active, "fog") == 0) {
		lrg_fog_get_color(self->fog, &r, &g, &b, &a);
		color.r = r;
		color.g = g;
		color.b = b;
		color.a = (guint8)(255.0f * FOG_VEIL_ALPHA *
		                   CLAMP(lrg_weather_effect_get_intensity(LRG_WEATHER_EFFECT(self->fog)),
		                         0.0f, 1.0f));
		grl_draw_rectangle(0, 0, screen_width, screen_height, &color);
	}

	/* --- rain streaks or snow flakes --- */
	effect = particle_effect(self);
	if (effect != NULL && self->shown > 0) {
		gboolean snowing;

		snowing = effect == LRG_WEATHER_EFFECT(self->snow);
		if (snowing)
			lrg_snow_get_color(self->snow, &r, &g, &b, &a);
		else
			lrg_rain_get_color(LRG_RAIN(effect), &r, &g, &b, &a);
		color.r = r;
		color.g = g;
		color.b = b;
		color.a = a;
		for (i = 0; i < self->shown; i++) {
			gint x;
			gint y;

			x = (gint)(self->particles[i].x * (gfloat)screen_width);
			y = (gint)(self->particles[i].y * (gfloat)screen_height);
			if (snowing)
				grl_draw_rectangle(x, y, 2, 2, &color);
			else
				grl_draw_line(x, y, x, y + (gint)(RAIN_LENGTH * (gfloat)screen_height), &color);
		}
	}

	/* --- the lightning flash --- */
	if (lf_weather_view_is_flashing(self)) {
		color.r = color.g = color.b = 255;
		color.a = (guint8)(160.0f * CLAMP(lrg_lightning_get_flash_intensity(self->lightning),
		                                 0.0f, 1.0f));
		grl_draw_rectangle(0, 0, screen_width, screen_height, &color);
	}
}

const gchar *
lf_weather_view_get_active(LfWeatherView *self)
{
	g_return_val_if_fail(LF_IS_WEATHER_VIEW(self), NULL);

	return self->active;
}

gfloat
lf_weather_view_get_intensity(LfWeatherView *self)
{
	LrgWeatherEffect *effect;

	g_return_val_if_fail(LF_IS_WEATHER_VIEW(self), 0.0f);

	effect = particle_effect(self);
	if (effect == NULL && g_strcmp0(self->active, "fog") == 0)
		effect = LRG_WEATHER_EFFECT(self->fog);
	return effect != NULL ? lrg_weather_effect_get_intensity(effect) : 0.0f;
}

guint
lf_weather_view_get_particle_count(LfWeatherView *self)
{
	g_return_val_if_fail(LF_IS_WEATHER_VIEW(self), 0);

	return self->shown;
}

gboolean
lf_weather_view_is_flashing(LfWeatherView *self)
{
	g_return_val_if_fail(LF_IS_WEATHER_VIEW(self), FALSE);

	return g_strcmp0(self->active, "storm") == 0 && lrg_lightning_is_flashing(self->lightning);
}

GObject *
lf_weather_view_get_manager(LfWeatherView *self)
{
	g_return_val_if_fail(LF_IS_WEATHER_VIEW(self), NULL);

	return G_OBJECT(self->manager);
}

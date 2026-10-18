/*
 * lf-weather-view.c - rain, snow, fog and lightning on screen
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The state and the drawing live in libregnum's weather module: one
 * LrgWeather per precipitation, switched by LrgWeatherManager with its
 * fades, the effects' intensities, colours and wind, LrgLightning's
 * flashes.  Since the M7 contract rain and snow are world-space effects
 * drawn around the camera inside the 3D pass
 * (lf_weather_view_draw_world(), lrg_weather_manager_render_world()) and
 * the lightning flash and a light fog veil are the overlay pass
 * (lf_weather_view_draw(), lrg_weather_manager_render_overlay()); the
 * distance fog itself is LfLighting's (Daggerfall Unity's fog settings,
 * render lane).  A GPU-free particle count is kept for the tests.  Daggerfall Unity's PlayerWeather (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop) decides when they show:
 * rain for rain and thunder, snow for snow, nothing inside.  See
 * docs/world/weather.org.
 */

#include "librefall.h"
#include "world/lf-weather-view.h"

#include <libregnum.h>
#include <math.h>

/* the falling speed of a full-intensity particle, screens per second
 * (the GPU-free particle count only) */
#define RAIN_SPEED (1.6f)
#define SNOW_SPEED (0.12f)
/* the fog veil over the distance fog LfLighting draws */
#define FOG_VEIL_ALPHA (0.25f)
/* the world-space particle box around the camera, engine units (m) */
#define VOLUME_RADIUS (14.0f)
#define VOLUME_HEIGHT (18.0f)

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
	gboolean            thunder_delay;  /* M14: bolts, thunder by distance */

	/* M14 (U14.8): the lightning's own flash strength, before the scale */
	gfloat              flash_base;
};

enum {
	SIGNAL_THUNDER,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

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

	/* LfWeatherView::thunder (documented in lf-weather-view.h) */
	signals[SIGNAL_THUNDER] = g_signal_new("thunder", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_FLOAT);
}

/* the storm's thunder, heard after its bolt's distance (M14) */
static void
on_lightning_thunder(
	LrgLightning *lightning,
	gpointer      user_data
){
	LfWeatherView *self;

	self = LF_WEATHER_VIEW(user_data);
	if (self->thunder_delay)
		g_signal_emit(self, signals[SIGNAL_THUNDER], 0, lrg_lightning_get_thunder_distance(lightning));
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

/* a particle effect in world space, in a box around the camera (set
 * before speeds and colours: the space resets them) */
static void
world_space(LrgWeatherEffect *effect)
{
	lrg_weather_effect_set_space(effect, LRG_WEATHER_SPACE_WORLD);
	lrg_weather_effect_set_volume(effect, VOLUME_RADIUS, VOLUME_HEIGHT);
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

	/* rain: steady grey streaks around the camera */
	weather = add_weather(self, "rain", "Rain");
	self->rain = lrg_rain_new();
	world_space(LRG_WEATHER_EFFECT(self->rain));
	lrg_weather_effect_set_target_intensity(LRG_WEATHER_EFFECT(self->rain), 0.6f);
	lrg_rain_set_color(self->rain, 170, 180, 200, 150);
	lrg_weather_add_effect(weather, LRG_WEATHER_EFFECT(self->rain));
	g_object_unref(self->rain);

	/* storm: heavier rain with lightning */
	weather = add_weather(self, "storm", "Thunderstorm");
	self->storm_rain = lrg_rain_new();
	world_space(LRG_WEATHER_EFFECT(self->storm_rain));
	lrg_weather_effect_set_target_intensity(LRG_WEATHER_EFFECT(self->storm_rain), 1.0f);
	lrg_rain_set_color(self->storm_rain, 150, 160, 185, 170);
	lrg_weather_add_effect(weather, LRG_WEATHER_EFFECT(self->storm_rain));
	g_object_unref(self->storm_rain);
	self->lightning = lrg_lightning_new();
	self->flash_base = lrg_lightning_get_flash_intensity(self->lightning);
	lrg_weather_effect_set_target_intensity(LRG_WEATHER_EFFECT(self->lightning), 1.0f);
	lrg_weather_add_effect(weather, LRG_WEATHER_EFFECT(self->lightning));
	g_object_unref(self->lightning);
	g_signal_connect(self->lightning, "thunder", G_CALLBACK(on_lightning_thunder), self);

	/* snow: slow white flakes */
	weather = add_weather(self, "snow", "Snow");
	self->snow = lrg_snow_new();
	world_space(LRG_WEATHER_EFFECT(self->snow));
	lrg_weather_effect_set_target_intensity(LRG_WEATHER_EFFECT(self->snow), 0.7f);
	lrg_snow_set_color(self->snow, 240, 240, 250, 220);
	lrg_weather_add_effect(weather, LRG_WEATHER_EFFECT(self->snow));
	g_object_unref(self->snow);

	/* fog: a grey veil */
	weather = add_weather(self, "fog", "Fog");
	self->fog = lrg_fog_new();
	lrg_weather_effect_set_target_intensity(LRG_WEATHER_EFFECT(self->fog), 1.0f);
	lrg_fog_set_color(self->fog, 128, 128, 128, 255);
	lrg_fog_set_veil_opacity(self->fog, FOG_VEIL_ALPHA);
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
lf_weather_view_draw_world(
	LfWeatherView *self,
	const gfloat  *eye
){
	GrlVector3 camera;

	g_return_if_fail(LF_IS_WEATHER_VIEW(self));
	g_return_if_fail(eye != NULL);

	if (self->active == NULL)
		return;
	camera.x = eye[0];
	camera.y = eye[1];
	camera.z = eye[2];
	lrg_weather_manager_render_world(self->manager, &camera);
}

void
lf_weather_view_draw(
	LfWeatherView *self,
	gint           screen_width,
	gint           screen_height
){
	g_return_if_fail(LF_IS_WEATHER_VIEW(self));

	if (screen_width <= 0 || screen_height <= 0 || self->active == NULL)
		return;
	/* the lightning flash and the fog veil */
	lrg_weather_manager_render_overlay(self->manager, screen_width, screen_height);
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

/* documented in lf-weather-view.h */
void
lf_weather_view_set_thunder_delay(
	LfWeatherView *self,
	gboolean       enabled
){
	g_return_if_fail(LF_IS_WEATHER_VIEW(self));

	enabled = enabled ? TRUE : FALSE;
	if (self->thunder_delay == enabled)
		return;
	self->thunder_delay = enabled;
	/* bolts 150 to 450 m away: their thunder follows in 0.4 to 1.3 s */
	lrg_lightning_set_bolts_enabled(self->lightning, enabled);
	lrg_lightning_set_thunder_from_distance(self->lightning, enabled);
	lrg_lightning_set_bolt_shape(self->lightning, enabled ? 300.0f : 120.0f, enabled ? 160.0f : 80.0f,
	                             enabled ? 1.6f : 0.8f);
}

/* documented in lf-weather-view.h */
gboolean
lf_weather_view_get_thunder_delay(LfWeatherView *self)
{
	g_return_val_if_fail(LF_IS_WEATHER_VIEW(self), FALSE);
	return self->thunder_delay;
}

/* documented in lf-weather-view.h */
LrgLightning *
lf_weather_view_get_lightning(LfWeatherView *self)
{
	g_return_val_if_fail(LF_IS_WEATHER_VIEW(self), NULL);
	return self->lightning;
}

/*
 * lf_weather_view_set_flash_scale:
 * M14 (U14.8): the lightning's flash is its own strength times @scale
 * (the game passes lf_a11y_get_flash_intensity()).
 */
void
lf_weather_view_set_flash_scale(
	LfWeatherView *self,
	gfloat         scale
){
	g_return_if_fail(LF_IS_WEATHER_VIEW(self));

	scale = isfinite(scale) ? CLAMP(scale, 0.0f, 1.0f) : 1.0f;
	lrg_lightning_set_flash_intensity(self->lightning, self->flash_base * scale);
}

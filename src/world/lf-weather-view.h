/*
 * lf-weather-view.h - rain, snow, fog and lightning on screen
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane travel (U8.4).  The presentation of #LfWeather through
 * libregnum's weather module (LrgWeatherManager, LrgRain, LrgSnow,
 * LrgFog, LrgLightning), as Daggerfall Unity's PlayerWeather shows its
 * rain and snow particles.  See docs/world/weather.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WEATHER_VIEW_H
#define LF_WEATHER_VIEW_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "world/lf-weather.h"

G_BEGIN_DECLS

/**
 * LF_WEATHER_VIEW_TRANSITION:
 *
 * Seconds a change of weather fades over outside.
 */
#define LF_WEATHER_VIEW_TRANSITION (3.0f)

/**
 * LF_WEATHER_VIEW_MAX_PARTICLES:
 *
 * Screen particles of the heaviest rain or snow.
 */
#define LF_WEATHER_VIEW_MAX_PARTICLES (600)

#define LF_TYPE_WEATHER_VIEW (lf_weather_view_get_type())

G_DECLARE_FINAL_TYPE(LfWeatherView, lf_weather_view, LF, WEATHER_VIEW, GObject)

/**
 * LfWeatherView:
 *
 * Owns an LrgWeatherManager with four registered weathers: "rain"
 * (LrgRain), "storm" (heavier LrgRain and LrgLightning), "snow"
 * (LrgSnow) and "fog" (LrgFog).  lf_weather_view_sync() follows the
 * simulation's #LfWeather (no precipitation inside, as PlayerWeather
 * switches its particles off indoors; changes fade over
 * %LF_WEATHER_VIEW_TRANSITION), lf_weather_view_update() steps the
 * manager (intensities, lightning) and the screen particles, and
 * libregnum's effects draw themselves: rain and snow in the 3D pass
 * (lf_weather_view_draw_world()), the lightning flash and the fog veil
 * after the world and before the UI (lf_weather_view_draw()).
 * Everything but the drawing runs without a GPU.
 */

/**
 * lf_weather_view_new:
 *
 * Returns: (transfer full): a weather view showing clear skies
 */
LfWeatherView *
lf_weather_view_new(void);

/**
 * lf_weather_view_sync:
 * @self: an #LfWeatherView
 * @weather: (nullable): the simulation's weather, %NULL for clear
 * @space: the active space
 *
 * Selects the registered weather for the active weather type: rain,
 * storm (thunder), snow, fog, or none (sunny, cloudy, overcast, and
 * every space but the exterior).  Entering or leaving a building
 * switches at once, a change outside fades.
 */
void
lf_weather_view_sync(
	LfWeatherView *self,
	LfWeather     *weather,
	LfSpace        space
);

/**
 * lf_weather_view_update:
 * @self: an #LfWeatherView
 * @delta: real seconds
 *
 * Steps the weather manager and the screen particles.
 */
void
lf_weather_view_update(
	LfWeatherView *self,
	gfloat         delta
);

/**
 * lf_weather_view_draw_world:
 * @self: an #LfWeatherView
 * @eye: (array fixed-size=3): the camera's eye, engine units
 *
 * Presentation, inside the 3D pass after the lit world: rain streaks and
 * snow flakes in a box around @eye (libregnum's world-space weather
 * effects).  Nothing indoors or in clear weather.
 */
void
lf_weather_view_draw_world(
	LfWeatherView *self,
	const gfloat  *eye
);

/**
 * lf_weather_view_draw:
 * @self: an #LfWeatherView
 * @screen_width: the screen in pixels
 * @screen_height: the screen in pixels
 *
 * Presentation only, after the 3D pass: the lightning flash and the fog
 * veil over the world (the rain and snow are lf_weather_view_draw_world()).
 */
void
lf_weather_view_draw(
	LfWeatherView *self,
	gint           screen_width,
	gint           screen_height
);

/**
 * lf_weather_view_get_active:
 * @self: an #LfWeatherView
 *
 * Returns: (nullable): the registered weather shown ("rain", "storm",
 *   "snow", "fog"), %NULL for clear
 */
const gchar *
lf_weather_view_get_active(LfWeatherView *self);

/**
 * lf_weather_view_get_intensity:
 * @self: an #LfWeatherView
 *
 * Returns: the current intensity of the shown weather (0 .. 1, rising
 *   during a transition), 0 when clear
 */
gfloat
lf_weather_view_get_intensity(LfWeatherView *self);

/**
 * lf_weather_view_get_particle_count:
 * @self: an #LfWeatherView
 *
 * Returns: rain drops or snow flakes drawn this frame
 */
guint
lf_weather_view_get_particle_count(LfWeatherView *self);

/**
 * lf_weather_view_is_flashing:
 * @self: an #LfWeatherView
 *
 * Returns: %TRUE while a lightning flash lights the screen
 */
gboolean
lf_weather_view_is_flashing(LfWeatherView *self);

/**
 * lf_weather_view_get_manager:
 * @self: an #LfWeatherView
 *
 * Returns: (transfer none): the libregnum LrgWeatherManager (mods may
 *   register further weathers)
 */
GObject *
lf_weather_view_get_manager(LfWeatherView *self);

/**
 * LfWeatherView::thunder:
 * @view: the #LfWeatherView
 * @distance: metres from the bolt to the player
 *
 * With lf_weather_view_set_thunder_delay(): a storm's thunder arrives,
 * its bolt's distance at the speed of sound after the flash (the game
 * plays the thunder clip, quieter the further).
 */

/**
 * lf_weather_view_set_thunder_delay:
 * @self: an #LfWeatherView
 * @enabled: `weather.thunder-delay`: storms strike with visible bolts
 *   150 to 450 m away and each thunder follows its flash by the bolt's
 *   distance over the speed of sound (#LfWeatherView::thunder)
 *
 * M14 U14.2.  Off (the default) the storm flashes as before.
 */
void
lf_weather_view_set_thunder_delay(
	LfWeatherView *self,
	gboolean       enabled
);

/**
 * lf_weather_view_get_thunder_delay:
 * @self: an #LfWeatherView
 *
 * Returns: whether bolts and distance-delayed thunder are on
 */
gboolean
lf_weather_view_get_thunder_delay(LfWeatherView *self);

/**
 * lf_weather_view_get_lightning: (skip)
 * @self: an #LfWeatherView
 *
 * Returns: (transfer none): the storm's lightning (tests, scripts)
 */
LrgLightning *
lf_weather_view_get_lightning(LfWeatherView *self);

/**
 * lf_weather_view_set_flash_scale:
 * @self: an #LfWeatherView
 * @scale: 0 .. 1 of the lightning's own flash strength
 *
 * Scales the lightning flash (M14: the global flash intensity,
 * lf_a11y_get_flash_intensity(); the game sets it every frame).
 */
void
lf_weather_view_set_flash_scale(
	LfWeatherView *self,
	gfloat         scale
);

G_END_DECLS

#endif /* LF_WEATHER_VIEW_H */

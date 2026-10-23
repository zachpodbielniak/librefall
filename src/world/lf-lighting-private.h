/*
 * lf-lighting-private.h - lighting internals shared with the builders and
 *                         the draw paths
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected (U4.6).  The scene builders describe
 * the lights they record through lf_lighting_describe_flat() and
 * lf_lighting_describe_rdb_light() (numbers from
 * data/tables/lighting.yaml); the dungeon builder marks castle blocks with
 * lf_lighting_scene_add_zone().  The model batches, the overworld terrain
 * and the scene's billboards ask lf_lighting_get_draw_shader() which
 * shader to draw with between lf_lighting_begin_draw() and
 * lf_lighting_end_draw().
 */

#ifndef LF_LIGHTING_PRIVATE_H
#define LF_LIGHTING_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>

G_BEGIN_DECLS

/*
 * LfLightingContext:
 * Where a light flat stands; selects the reach and intensity of its
 * light (DFU's Dungeon, Interior and City light prefabs).
 */
typedef enum {
	LF_LIGHTING_CONTEXT_DUNGEON,
	LF_LIGHTING_CONTEXT_INTERIOR,
	LF_LIGHTING_CONTEXT_EXTERIOR
} LfLightingContext;

/*
 * LfLightingZoneKind:
 * Dungeon areas with their own ambient light (DFU PlayerAmbientLight):
 * castle blocks (start marker magnitude != 0) and special areas
 * (Daggerfall's treasure room block).
 */
typedef enum {
	LF_LIGHTING_ZONE_CASTLE,
	LF_LIGHTING_ZONE_SPECIAL
} LfLightingZoneKind;

/*
 * lf_lighting_describe_flat:
 * Fills @out (kind flat, colour, radius, intensity, archive 210 and
 * @record; the caller sets position and load id) for the TEXTURE.210
 * light flat @record in @context.  Returns FALSE for an extinguished
 * flat, which gives no light.
 */
gboolean
lf_lighting_describe_flat(
	LfLightingContext  context,
	gint               record,
	LfSceneLight      *out
);

/*
 * lf_lighting_describe_rdb_light:
 * Fills @out (kind marker, colour, radius, intensity, no texture) for an
 * RDB light object of @radius (Daggerfall units).
 */
void
lf_lighting_describe_rdb_light(
	guint          radius,
	LfSceneLight  *out
);

/*
 * lf_lighting_get_merge_distance:
 * A dungeon light flat this close (metres) to a LIGHT object of its block
 * is the same source and records no light of its own.
 */
gfloat
lf_lighting_get_merge_distance(void);

/*
 * lf_lighting_scene_add_zone:
 * Records a dungeon area of @kind covering engine X @min_x .. @max_x and
 * Z @min_z .. @max_z on @scene (kept as scene data, read by
 * #LfLighting).
 */
void
lf_lighting_scene_add_zone(
	LfScene            *scene,
	LfLightingZoneKind  kind,
	gfloat              min_x,
	gfloat              min_z,
	gfloat              max_x,
	gfloat              max_z
);

/*
 * lf_lighting_scene_find_zone:
 * Returns TRUE and the kind when engine (@x, @z) lies in a zone of
 * @scene.
 */
gboolean
lf_lighting_scene_find_zone(
	LfScene            *scene,
	gfloat              x,
	gfloat              z,
	LfLightingZoneKind *kind
);

/*
 * lf_lighting_get_draw_shader:
 * The lighting shader while a lighting is between begin_draw and
 * end_draw with a working shader, else NULL (raylib's default: unlit).
 */
GrlShader *
lf_lighting_get_draw_shader(void);

/*
 * M5 (U5.3): transient spell lights.
 *
 * lf_lighting_set_cast_lights:
 * Replaces the spell lights (missiles, impacts, the casting hand; engine
 * space) with a copy of @lights; the next lf_lighting_begin_draw()
 * uploads them beside the space's lights and the torch.  LfSpellCast
 * sets them every tick while enhancements.spell-lighting is on (an empty
 * list otherwise).  Headless: only the list is kept.
 *
 * lf_lighting_get_cast_light_count / lf_lighting_get_cast_light:
 * Read the current list (tests).
 */
void
lf_lighting_set_cast_lights(
	LfLighting         *self,
	const LfSceneLight *lights,
	guint               n_lights
);

guint
lf_lighting_get_cast_light_count(LfLighting *self);

const LfSceneLight *
lf_lighting_get_cast_light(
	LfLighting *self,
	guint       index
);

/*
 * LfFogWeather:
 * The outdoor weather as the fog sees it (DFU WeatherManager's fog
 * settings).  Sunny until the weather system sets another one with
 * lf_lighting_set_fog_weather().
 */
typedef enum {
	LF_FOG_WEATHER_SUNNY,
	LF_FOG_WEATHER_OVERCAST,
	LF_FOG_WEATHER_RAIN,
	LF_FOG_WEATHER_SNOW,
	LF_FOG_WEATHER_HEAVY_FOG
} LfFogWeather;

/*
 * LfFogSettings:
 * @enabled: FALSE: no fog (no space loaded)
 * @type: linear or exponential (Unity's FogMode)
 * @density: exponential density per metre
 * @start: linear start distance (metres)
 * @end: linear end distance (metres)
 * @sky_color: TRUE: the colour is the sky's clear colour (SetSkyFogColor)
 * @rgb: the colour otherwise (0-1)
 *
 * DFU WeatherManager: sunny and overcast linear to 2400 m, rain
 * exponential 0.003, snow 0.005, heavy fog 0.05 (grey), interiors
 * exponential 0.001 and dungeons 0.005, both black.  Outdoors the
 * colour follows the sky, except grey for anything denser than rain.
 */
typedef struct {
	gboolean   enabled;
	LrgFogType type;
	gfloat     density;
	gfloat     start;
	gfloat     end;
	gboolean   sky_color;
	gfloat     rgb[3];
} LfFogSettings;

/*
 * lf_lighting_get_fog_settings:
 * DFU's fog for @space and @weather (the weather only matters
 * outdoors).
 */
void
lf_lighting_get_fog_settings(
	LfSpace        space,
	LfFogWeather   weather,
	LfFogSettings *out
);

/*
 * lf_lighting_fog_weather_for:
 * The fog of a #LfWeatherType (WeatherManager: sunny and cloudy share
 * the sunny fog, overcast its own linear one, thunder rains).
 */
LfFogWeather
lf_lighting_fog_weather_for(LfWeatherType weather);

/*
 * lf_lighting_set_fog_weather / lf_lighting_get_fog_weather:
 * The outdoor weather of the fog (and nothing else).  A session with an
 * #LfWeather overrides it on every lf_lighting_update().
 */
void
lf_lighting_set_fog_weather(
	LfLighting   *self,
	LfFogWeather  weather
);

LfFogWeather
lf_lighting_get_fog_weather(LfLighting *self);

/*
 * lf_lighting_get_fog:
 * The fog of the last lf_lighting_update(): settings with the colour
 * resolved (the sky's clear colour outdoors) and the linear end capped
 * at the overworld's draw distance, so streamed terrain never ends in a
 * hard edge.  Returns @out->enabled.
 */
gboolean
lf_lighting_get_fog(
	LfLighting    *self,
	LfFogSettings *out
);

/*
 * lf_lighting_set_fog_override / lf_lighting_get_fog_override:
 * M14 (U14.6): a fog that replaces the space's own on every
 * lf_lighting_update() while set (%NULL clears it): Better Ambience's
 * dungeon fog (LfBetterAmbience sets it inside dungeons only).  The
 * getter returns whether one is set.
 */
void
lf_lighting_set_fog_override(
	LfLighting          *self,
	const LfFogSettings *fog
);

gboolean
lf_lighting_get_fog_override(
	LfLighting    *self,
	LfFogSettings *out
);

/*
 * lf_lighting_get_window_emission:
 * @rgb: (out caller-allocates): 3 floats, the colour (times intensity)
 *   window texels emit in the active space: DFU's day glass by day, the
 *   night colour while the city lights are on, black inside
 */
void
lf_lighting_get_window_emission(
	LfLighting *self,
	gfloat     *rgb
);

/*
 * lf_lighting_get_torch_intensity:
 * The torch's intensity of the last update (outside multiplied by the
 * exterior exposure); 0 while it is out.
 */
gfloat
lf_lighting_get_torch_intensity(LfLighting *self);

/*
 * M14 (U14.1): shadows and the interior lighting rules.
 *
 * lf_lighting_is_shadow_pass:
 * TRUE between lf_lighting_begin_shadow_pass() and its end: the draw
 * paths then draw only shadow casters (static models and terrain, no
 * sky, no billboards), and lf_lighting_get_draw_shader() is the caster
 * shader.
 *
 * lf_lighting_scene_add_window / _get_window_count / _get_window:
 * The windows of an interior (engine space: the glass's centre and its
 * face normal, either side), recorded by the interior builder from the
 * window faces of its models, kept as scene data.
 *
 * lf_lighting_window_lights:
 * The daylight the windows of @scene let in under @rules: one point
 * light a metre inside each window (toward the middle of the scene's
 * bounds), of the rules' colour and reach, at most 24; empty when the
 * rules light no windows.
 */
gboolean
lf_lighting_is_shadow_pass(void);

/*
 * gaps G8: lf_lighting_get_pass_renderer:
 * The shadow renderer of the open pass (NULL outside one), for casters
 * that bring their own program (the billboard batches).
 */
LrgShadowRenderer *
lf_lighting_get_pass_renderer(void);

/*
 * lf_lighting_get_billboard_shadows:
 * video.billboard-shadows as of the last shadow pass: billboards cast
 * into the passes and receive the sun's shadows.
 */
gboolean
lf_lighting_get_billboard_shadows(void);

/*
 * lf_lighting_billboard_actor:
 * gaps G8: an entity layer's billboard batch (foes, people, loot, road
 * parties) about to draw in the 3D view: it receives the sun's shadows
 * when video.billboard-shadows is on, and its quads cast in the next
 * frame's shadow passes (the batch is referenced until then).  Call it
 * outside a shadow pass, before lrg_billboard_batch_draw().
 */
void
lf_lighting_billboard_actor(LrgBillboardBatch *batch);

/*
 * lf_lighting_billboard_receiver:
 * lf_lighting_billboard_actor() for a batch that casts no shadow (an
 * enemy with NoShadow): it receives the sun's shadows when
 * video.billboard-shadows is on and is never noted as a caster.
 */
void
lf_lighting_billboard_receiver(LrgBillboardBatch *batch);

/*
 * lf_lighting_draw_actor_shadows:
 * Inside an open shadow pass: casts the batches noted by
 * lf_lighting_billboard_actor() during the last frame from @eye.
 */
void
lf_lighting_draw_actor_shadows(const gfloat *eye);

/* how many batches the open frame casts (tests) */
guint
lf_lighting_get_actor_caster_count(void);

void
lf_lighting_scene_add_window(
	LfScene      *scene,
	const gfloat *centre,
	const gfloat *normal
);

guint
lf_lighting_scene_get_window_count(LfScene *scene);

gboolean
lf_lighting_scene_get_window(
	LfScene *scene,
	guint    index,
	gfloat  *out_centre,
	gfloat  *out_normal
);

void
lf_lighting_window_lights(
	LfScene               *scene,
	const LfInteriorLight *rules,
	GArray                *out_lights
);

/*
 * lf_lighting_get_interior_rules:
 * The interior lighting rules' answer of the last update (classic
 * outside interiors).
 * lf_lighting_get_window_light_count:
 * Window lights of the last upload (tests).
 */
void
lf_lighting_get_interior_rules(
	LfLighting      *self,
	LfInteriorLight *out
);

guint
lf_lighting_get_window_light_count(LfLighting *self);

/*
 * lf_lighting_get_shadow_renderer:
 * The shadow renderer while video.shadows is on (after a prepare), else
 * NULL.
 * lf_lighting_get_light_set:
 * The light set (NULL before the first draw or prepare).
 */
LrgShadowRenderer *
lf_lighting_get_shadow_renderer(LfLighting *self);

LrgLightSet *
lf_lighting_get_light_set(LfLighting *self);

G_END_DECLS

#endif /* LF_LIGHTING_PRIVATE_H */

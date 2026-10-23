/*
 * test-m14-lighting.c - M14 (U14.1): the lighting options and rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic.  Covered:
 *   options          the video.* lighting options default to the classic
 *                    look and validate their ranges
 *   shadow-settings  video.shadows -> LrgShadowRenderer settings
 *   air-settings     video.volumetric-air per space and sun height
 *   interior-rules   classic and daylight interiors, day, overcast, night
 *   presets          the graphics presets gain the options at high and
 *                    ultra; medium stays the classic defaults
 *   lut-weights      the time-of-day / weather / space blend
 *   luts             built-in tables, the player's .cube files (lut-dir,
 *                    colour-lut), composition, failures change nothing
 *   interior         the session's interior under the daylight rules: a
 *                    brighter noon ambient, dimmed candles, window lights
 *                    inside the glass; classic stays DFU's levels
 *   headless         shadows planned without a context: nothing
 */

#include <librefall.h>
#include <libregnum.h>
#include <glib/gstdio.h>

#include <math.h>
#include <string.h>

#include "world/lf-lighting-private.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"

#define EPS (1e-3f)

/* the fixture town's tavern (lf_tb_rmb_interior()) and DFU's level */
#define TAVERN       (1)
#define INTERIOR_DAY (0.18f)

/* ------------------------------------------------------------------ */
/* Options and tables                                                   */

static void
test_options(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autofree gchar *dir = NULL;
	g_autofree gchar *lut = NULL;
	g_autoptr(GError) error = NULL;
	gint shadows;
	gint interior;
	gboolean spell;
	gboolean air;
	gboolean clustered;
	gboolean tod;
	gdouble distance;
	gdouble density;
	gdouble strength;

	g_object_get(config,
	             "video-shadows", &shadows,
	             "video-shadow-distance", &distance,
	             "video-spell-shadows", &spell,
	             "video-volumetric-air", &air,
	             "video-volumetric-density", &density,
	             "video-clustered-lights", &clustered,
	             "video-interior-lighting", &interior,
	             "video-lut-time-of-day", &tod,
	             "video-lut-strength", &strength,
	             "video-lut-dir", &dir,
	             "video-colour-lut", &lut,
	             NULL);
	/* classic defaults: a plain run is the base game's look */
	g_assert_cmpint(shadows, ==, LF_SHADOW_QUALITY_OFF);
	g_assert_cmpfloat(distance, ==, 80.0);
	g_assert_true(spell);
	g_assert_false(air);
	g_assert_cmpfloat(density, ==, 1.0);
	g_assert_false(clustered);
	g_assert_cmpint(interior, ==, LF_INTERIOR_LIGHTING_CLASSIC);
	g_assert_false(tod);
	g_assert_cmpfloat(strength, ==, 1.0);
	g_assert_null(dir);
	g_assert_null(lut);

	/* YAML: names by nick; a bad value leaves everything unchanged */
	g_assert_true(lf_config_load_yaml_data(config,
	              "video:\n  shadows: high\n  interior-lighting: daylight\n"
	              "  clustered-lights: true\n", -1, &error));
	g_assert_no_error(error);
	g_object_get(config, "video-shadows", &shadows, "video-interior-lighting", &interior, NULL);
	g_assert_cmpint(shadows, ==, LF_SHADOW_QUALITY_HIGH);
	g_assert_cmpint(interior, ==, LF_INTERIOR_LIGHTING_DAYLIGHT);
	g_assert_false(lf_config_load_yaml_data(config,
	               "video:\n  shadows: low\n  volumetric-density: 9\n", -1, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_false(lf_config_load_yaml_data(config, "video:\n  shadows: blinding\n", -1, &error));
	g_clear_error(&error);
	g_object_get(config, "video-shadows", &shadows, NULL);
	g_assert_cmpint(shadows, ==, LF_SHADOW_QUALITY_HIGH);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SHADOW_QUALITY, LF_SHADOW_QUALITY_ULTRA), ==, "ultra");
}

static void
test_shadow_settings(void)
{
	LfShadowSettings s;

	g_assert_false(lf_shadow_settings_for_quality(LF_SHADOW_QUALITY_OFF, 80.0, &s));
	g_assert_cmpuint(s.sun_resolution, ==, 0);
	g_assert_cmpuint(s.point_lights, ==, 0);

	g_assert_true(lf_shadow_settings_for_quality(LF_SHADOW_QUALITY_LOW, 80.0, &s));
	g_assert_cmpuint(s.cascades, ==, 1);
	g_assert_cmpuint(s.sun_resolution, ==, 1024);
	g_assert_cmpfloat(s.distance, ==, 40.0f);
	g_assert_cmpuint(s.point_lights, ==, 0);

	g_assert_true(lf_shadow_settings_for_quality(LF_SHADOW_QUALITY_MEDIUM, 80.0, &s));
	g_assert_cmpuint(s.cascades, ==, 2);
	g_assert_cmpuint(s.point_lights, ==, 1);
	g_assert_cmpfloat(s.distance, ==, 80.0f);

	g_assert_true(lf_shadow_settings_for_quality(LF_SHADOW_QUALITY_HIGH, 120.0, &s));
	g_assert_cmpuint(s.cascades, ==, 3);
	g_assert_cmpuint(s.point_lights, ==, 2);
	g_assert_cmpuint(s.point_resolution, ==, 512);
	g_assert_cmpfloat(s.distance, ==, 120.0f);

	g_assert_true(lf_shadow_settings_for_quality(LF_SHADOW_QUALITY_ULTRA, 80.0, &s));
	g_assert_cmpuint(s.cascades, ==, 4);
	g_assert_cmpuint(s.point_lights, ==, 4);
	g_assert_cmpuint(s.filter, ==, 2);
	g_assert_cmpfloat(s.distance, ==, 120.0f);
	g_assert_cmpfloat(s.point_distance, >, 0.0f);
	/* the budget fits libregnum's */
	g_assert_cmpuint(s.point_lights, <=, LRG_SHADOW_MAX_POINT_LIGHTS);
	g_assert_cmpuint(s.cascades, <=, LRG_SHADOW_MAX_CASCADES);

	/* a broken distance is clamped, never zero */
	g_assert_true(lf_shadow_settings_for_quality(LF_SHADOW_QUALITY_MEDIUM, NAN, &s));
	g_assert_cmpfloat(s.distance, >, 0.0f);
}

static void
test_air_settings(void)
{
	LfAirSettings noon;
	LfAirSettings dawn;
	LfAirSettings air;

	/* off: scale 0, no space, an exterior night */
	g_assert_false(lf_air_settings_for(LF_SPACE_DUNGEON, -1.0f, 0.0, &air));
	g_assert_false(lf_air_settings_for(LF_SPACE_NONE, 1.0f, 1.0, &air));
	g_assert_false(lf_air_settings_for(LF_SPACE_EXTERIOR, -0.4f, 1.0, &air));

	g_assert_true(lf_air_settings_for(LF_SPACE_DUNGEON, -1.0f, 1.0, &air));
	g_assert_cmpfloat(air.density, >, 0.01f);
	g_assert_cmpuint(air.steps, >=, 1);
	g_assert_cmpuint(air.steps, <=, LRG_LIGHT_SET_AIR_MAX_STEPS);
	g_assert_true(lf_air_settings_for(LF_SPACE_DUNGEON, -1.0f, 2.0, &dawn));
	g_assert_cmpfloat_with_epsilon(dawn.density, air.density * 2.0f, 1e-6);
	g_assert_true(lf_air_settings_for(LF_SPACE_INTERIOR, -1.0f, 1.0, &air));
	g_assert_cmpfloat(air.density, >, 0.0f);

	/* outside the low sun thickens and warms the haze */
	g_assert_true(lf_air_settings_for(LF_SPACE_EXTERIOR, 0.9f, 1.0, &noon));
	g_assert_true(lf_air_settings_for(LF_SPACE_EXTERIOR, 0.08f, 1.0, &dawn));
	g_assert_cmpfloat(dawn.density, >, noon.density * 2.0f);
	g_assert_cmpfloat(dawn.tint[2], <, noon.tint[2]);
	g_assert_cmpfloat(dawn.anisotropy, >, 0.5f);
	/* the high sun's thin haze is the closed form (no march); the low sun marches */
	g_assert_cmpuint(noon.steps, ==, 0);
	g_assert_cmpuint(dawn.steps, >=, 1);
	g_assert_cmpuint(dawn.steps, <=, LRG_LIGHT_SET_AIR_MAX_STEPS);
	g_assert_true(lf_air_settings_for(LF_SPACE_EXTERIOR, 0.4f, 1.0, &air));
	g_assert_cmpuint(air.steps, ==, 0);
	g_assert_true(lf_air_settings_for(LF_SPACE_EXTERIOR, 0.3f, 1.0, &air));
	g_assert_cmpuint(air.steps, >=, 1);
}

static void
test_interior_rules(void)
{
	const gfloat classic[3] = { 0.18f, 0.18f, 0.18f };
	LfInteriorLight noon;
	LfInteriorLight grey;
	LfInteriorLight night;
	guint k;

	/* classic: unchanged, candles at 1, no windows */
	lf_interior_lighting_rules(LF_INTERIOR_LIGHTING_CLASSIC, classic, 1.0f, 1.0f, &noon);
	for (k = 0; k < 3; k++)
		g_assert_cmpfloat(noon.ambient[k], ==, classic[k]);
	g_assert_cmpfloat(noon.candle_scale, ==, 1.0f);
	g_assert_false(noon.windows);

	/* daylight at noon: the windows light, the room brightens, candles dim */
	lf_interior_lighting_rules(LF_INTERIOR_LIGHTING_DAYLIGHT, classic, 1.0f, 1.0f, &noon);
	g_assert_true(noon.windows);
	g_assert_cmpfloat(noon.window_radius, >, 0.0f);
	g_assert_cmpfloat(noon.window_rgb[0], >, 1.0f);
	g_assert_cmpfloat(noon.window_rgb[0], >=, noon.window_rgb[2]);
	g_assert_cmpfloat(noon.ambient[0], >, classic[0]);
	g_assert_cmpfloat_with_epsilon(noon.candle_scale, 0.45f, EPS);

	/* an overcast noon: between */
	lf_interior_lighting_rules(LF_INTERIOR_LIGHTING_DAYLIGHT, classic, 1.0f, 0.5f, &grey);
	g_assert_cmpfloat(grey.ambient[0], <, noon.ambient[0]);
	g_assert_cmpfloat(grey.window_rgb[0], <, noon.window_rgb[0]);
	g_assert_cmpfloat(grey.candle_scale, >, noon.candle_scale);

	/* night: the candles alone, darker corners, no window light */
	lf_interior_lighting_rules(LF_INTERIOR_LIGHTING_DAYLIGHT, classic, 0.0f, 1.0f, &night);
	g_assert_false(night.windows);
	g_assert_cmpfloat(night.candle_scale, ==, 1.0f);
	g_assert_cmpfloat_with_epsilon(night.ambient[0], 0.8f * classic[0], EPS);
	g_assert_cmpfloat(night.window_rgb[0], ==, 0.0f);

	/* broken input stays sane */
	lf_interior_lighting_rules(LF_INTERIOR_LIGHTING_DAYLIGHT, classic, NAN, NAN, &night);
	g_assert_false(night.windows);
}

static void
test_presets(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	LfGraphicsPresetValues v;
	gint shadows;
	gint interior;
	gboolean clustered;
	gboolean air;
	gboolean tod;
	gboolean sky;
	gboolean cloud_shadows;
	gboolean ring;
	gboolean grass;
	gboolean haze;
	gint water;
	gint windows;
	gint trees;

	/* the defaults are still "medium", whose lighting is classic */
	g_assert_cmpint(lf_graphics_preset_detect(config), ==, LF_GRAPHICS_PRESET_MEDIUM);
	g_assert_true(lf_graphics_preset_get_values(LF_GRAPHICS_PRESET_MEDIUM, &v));
	g_assert_cmpint(v.shadows, ==, LF_SHADOW_QUALITY_OFF);
	g_assert_false(v.clustered_lights);
	g_assert_true(lf_graphics_preset_get_values(LF_GRAPHICS_PRESET_LOW, &v));
	g_assert_cmpint(v.shadows, ==, LF_SHADOW_QUALITY_OFF);

	/* high: shadows, clusters, daylit interiors, the time-of-day grade */
	g_assert_true(lf_graphics_preset_apply(config, LF_GRAPHICS_PRESET_HIGH));
	g_object_get(config, "video-shadows", &shadows, "video-clustered-lights", &clustered,
	             "video-volumetric-air", &air, "video-interior-lighting", &interior,
	             "video-lut-time-of-day", &tod, NULL);
	g_assert_cmpint(shadows, ==, LF_SHADOW_QUALITY_MEDIUM);
	g_assert_true(clustered);
	g_assert_false(air);
	g_assert_cmpint(interior, ==, LF_INTERIOR_LIGHTING_DAYLIGHT);
	g_assert_true(tod);
	g_assert_cmpint(lf_graphics_preset_detect(config), ==, LF_GRAPHICS_PRESET_HIGH);

	/* ultra adds the air; a change of one lighting option is "custom" */
	g_assert_true(lf_graphics_preset_apply(config, LF_GRAPHICS_PRESET_ULTRA));
	g_object_get(config, "video-shadows", &shadows, "video-volumetric-air", &air, NULL);
	g_assert_cmpint(shadows, ==, LF_SHADOW_QUALITY_HIGH);
	g_assert_true(air);
	g_assert_cmpint(lf_graphics_preset_detect(config), ==, LF_GRAPHICS_PRESET_ULTRA);
	g_object_set(config, "video-volumetric-air", FALSE, NULL);
	g_assert_cmpint(lf_graphics_preset_detect(config), ==, LF_GRAPHICS_PRESET_CUSTOM);

	/* back to medium: the classic lighting again */
	g_assert_true(lf_graphics_preset_apply(config, LF_GRAPHICS_PRESET_MEDIUM));
	g_object_get(config, "video-shadows", &shadows, "video-clustered-lights", &clustered,
	             "video-interior-lighting", &interior, "video-lut-time-of-day", &tod, NULL);
	g_assert_cmpint(shadows, ==, LF_SHADOW_QUALITY_OFF);
	g_assert_false(clustered);
	g_assert_cmpint(interior, ==, LF_INTERIOR_LIGHTING_CLASSIC);
	g_assert_false(tod);

	/* M14 integration: the sky (U14.2) and the world look (U14.3) join
	 * the presets: medium keeps the classic look but for the sky (on
	 * since v0.16.5); low keeps it all classic */
	g_object_get(config, "video-sky-bodies", &sky, "video-sky-cloud-shadows", &cloud_shadows,
	             "video-water", &water, "video-windows", &windows, "video-horizon-ring", &ring,
	             "video-grass", &grass, "video-trees", &trees, "video-heat-haze", &haze, NULL);
	g_assert_true(sky);
	g_assert_false(cloud_shadows);
	g_assert_cmpint(water, ==, LF_WATER_LOOK_CLASSIC);
	g_assert_cmpint(windows, ==, LF_WINDOW_LOOK_CLASSIC);
	g_assert_false(ring);
	g_assert_false(grass);
	g_assert_cmpint(trees, ==, LF_TREE_LOOK_CLASSIC);
	g_assert_false(haze);
	g_assert_true(lf_graphics_preset_get_values(LF_GRAPHICS_PRESET_LOW, &v));
	g_assert_false(v.sky);
	g_assert_cmpint(v.water, ==, LF_WATER_LOOK_CLASSIC);

	/* high: the sky, the water shader, real windows and the distant land */
	g_assert_true(lf_graphics_preset_apply(config, LF_GRAPHICS_PRESET_HIGH));
	g_object_get(config, "video-sky-procedural", &sky, "video-sky-cloud-shadows", &cloud_shadows,
	             "video-water", &water, "video-windows", &windows, "video-horizon-ring", &ring,
	             "video-grass", &grass, "video-trees", &trees, "video-heat-haze", &haze, NULL);
	g_assert_true(sky);
	g_assert_false(cloud_shadows);
	g_assert_cmpint(water, ==, LF_WATER_LOOK_SHADER);
	g_assert_cmpint(windows, ==, LF_WINDOW_LOOK_REAL);
	g_assert_true(ring);
	g_assert_false(grass);
	g_assert_cmpint(trees, ==, LF_TREE_LOOK_CLASSIC);
	g_assert_false(haze);

	/* ultra: the haze and the clouds' shadows (grass and low-poly trees
	 * stay opt-in); a world option of its own is "custom" */
	g_assert_true(lf_graphics_preset_apply(config, LF_GRAPHICS_PRESET_ULTRA));
	g_object_get(config, "video-sky-cloud-shadows", &cloud_shadows, "video-grass", &grass,
	             "video-trees", &trees, "video-heat-haze", &haze, NULL);
	g_assert_true(cloud_shadows);
	g_assert_false(grass);
	g_assert_cmpint(trees, ==, LF_TREE_LOOK_CLASSIC);
	g_assert_true(haze);
	g_assert_cmpint(lf_graphics_preset_detect(config), ==, LF_GRAPHICS_PRESET_ULTRA);
	g_object_set(config, "video-sky-clouds", FALSE, NULL);
	g_assert_cmpint(lf_graphics_preset_detect(config), ==, LF_GRAPHICS_PRESET_CUSTOM);
}

/* the sum of the weights */
static gfloat
weight_sum(const gfloat *w)
{
	gfloat sum = 0.0f;
	guint i;

	for (i = 0; i < LF_LOOK_LUT_COUNT; i++)
		sum += w[i];
	return sum;
}

static void
test_lut_weights(void)
{
	gfloat w[LF_LOOK_LUT_COUNT];

	lf_look_luts_weights(12.0, LF_WEATHER_TYPE_SUNNY, LF_SPACE_EXTERIOR, w);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_DAY], 1.0f, EPS);
	lf_look_luts_weights(6.5, LF_WEATHER_TYPE_SUNNY, LF_SPACE_EXTERIOR, w);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_DAWN], 1.0f, EPS);
	lf_look_luts_weights(18.5, LF_WEATHER_TYPE_CLOUDY, LF_SPACE_EXTERIOR, w);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_DUSK], 1.0f, EPS);
	lf_look_luts_weights(23.0, LF_WEATHER_TYPE_SUNNY, LF_SPACE_EXTERIOR, w);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_NIGHT], 1.0f, EPS);
	lf_look_luts_weights(2.0, LF_WEATHER_TYPE_SUNNY, LF_SPACE_EXTERIOR, w);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_NIGHT], 1.0f, EPS);
	lf_look_luts_weights(26.0, LF_WEATHER_TYPE_SUNNY, LF_SPACE_EXTERIOR, w);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_NIGHT], 1.0f, EPS);

	/* a crossing: half dawn, half day at 8:00 */
	lf_look_luts_weights(8.0, LF_WEATHER_TYPE_SUNNY, LF_SPACE_EXTERIOR, w);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_DAWN], 0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_DAY], 0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(weight_sum(w), 1.0f, EPS);

	/* the weather's share */
	lf_look_luts_weights(12.0, LF_WEATHER_TYPE_RAIN, LF_SPACE_EXTERIOR, w);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_RAIN], 0.6f, EPS);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_DAY], 0.4f, EPS);
	lf_look_luts_weights(12.0, LF_WEATHER_TYPE_SNOW, LF_SPACE_EXTERIOR, w);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_SNOW], 0.6f, EPS);
	lf_look_luts_weights(23.0, LF_WEATHER_TYPE_FOG, LF_SPACE_EXTERIOR, w);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_FOG], 0.6f, EPS);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_NIGHT], 0.4f, EPS);
	lf_look_luts_weights(12.0, LF_WEATHER_TYPE_OVERCAST, LF_SPACE_EXTERIOR, w);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_RAIN], 0.3f, EPS);

	/* dungeons have their own; interiors half the day, no weather */
	lf_look_luts_weights(23.0, LF_WEATHER_TYPE_RAIN, LF_SPACE_DUNGEON, w);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_DUNGEON], 1.0f, EPS);
	lf_look_luts_weights(23.0, LF_WEATHER_TYPE_RAIN, LF_SPACE_INTERIOR, w);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_DAY], 0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(w[LF_LOOK_LUT_NIGHT], 0.5f, EPS);
	g_assert_cmpfloat(w[LF_LOOK_LUT_RAIN], ==, 0.0f);
	g_assert_cmpfloat_with_epsilon(weight_sum(w), 1.0f, EPS);
}

/* a 2-sided table swapping red and blue */
static const gchar swap_cube[] =
	"TITLE \"swap\"\nLUT_3D_SIZE 2\n"
	"0 0 0\n0 0 1\n0 1 0\n0 1 1\n1 0 0\n1 0 1\n1 1 0\n1 1 1\n";

static void
test_luts(void)
{
	g_autoptr(LfLookLuts) luts = lf_look_luts_new();
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgColorLut) none = NULL;
	g_autoptr(LrgColorLut) noon = NULL;
	g_autoptr(LrgColorLut) night = NULL;
	g_autoptr(LrgColorLut) again = NULL;
	g_autoptr(LrgColorLut) swapped = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *dawn = NULL;
	g_autofree gchar *user = NULL;
	g_autofree gchar *broken = NULL;
	const gfloat grey[3] = { 0.5f, 0.5f, 0.5f };
	const gfloat red[3] = { 0.8f, 0.2f, 0.1f };
	gfloat out[3];
	gfloat a[3];
	guint i;

	/* every built-in table exists, at the blend size; none is the identity */
	for (i = 0; i < LF_LOOK_LUT_COUNT; i++) {
		LrgColorLut *t = lf_look_luts_get(luts, (LfLookLut)i);

		g_assert_nonnull(t);
		g_assert_cmpuint(lrg_color_lut_get_size(t), ==, LF_LOOK_LUT_SIZE);
		g_assert_false(lrg_color_lut_is_identity(t, 0.002f));
	}
	g_assert_null(lf_look_luts_get_builtin(LF_LOOK_LUT_COUNT));
	/* night is cooler than day, dusk warmer */
	lrg_color_lut_sample(lf_look_luts_get(luts, LF_LOOK_LUT_NIGHT), grey, out);
	g_assert_cmpfloat(out[2], >, out[0]);
	lrg_color_lut_sample(lf_look_luts_get(luts, LF_LOOK_LUT_DUSK), grey, out);
	g_assert_cmpfloat(out[0], >, out[2]);

	/* nothing asked: no table */
	none = lf_look_luts_compose(luts, FALSE, 12.0, LF_WEATHER_TYPE_SUNNY, LF_SPACE_EXTERIOR);
	g_assert_null(none);
	/* noon is the day table; the cache answers the same table */
	noon = lf_look_luts_compose(luts, TRUE, 12.0, LF_WEATHER_TYPE_SUNNY, LF_SPACE_EXTERIOR);
	g_assert_nonnull(noon);
	lrg_color_lut_sample(noon, red, out);
	lrg_color_lut_sample(lf_look_luts_get(luts, LF_LOOK_LUT_DAY), red, a);
	g_assert_cmpfloat_with_epsilon(out[0], a[0], 1e-4);
	again = lf_look_luts_compose(luts, TRUE, 12.02, LF_WEATHER_TYPE_SUNNY, LF_SPACE_EXTERIOR);
	g_assert_true(again == noon);
	night = lf_look_luts_compose(luts, TRUE, 23.0, LF_WEATHER_TYPE_SUNNY, LF_SPACE_EXTERIOR);
	g_assert_true(night != noon);

	/* the player's files: a dawn table and a table on top */
	dir = g_dir_make_tmp("lf-luts-XXXXXX", &error);
	g_assert_no_error(error);
	dawn = g_build_filename(dir, "dawn.cube", NULL);
	user = g_build_filename(dir, "mine.cube", NULL);
	broken = g_build_filename(dir, "broken.cube", NULL);
	g_assert_true(g_file_set_contents(dawn, swap_cube, -1, NULL));
	g_assert_true(g_file_set_contents(user, swap_cube, -1, NULL));
	g_assert_true(g_file_set_contents(broken, "LUT_3D_SIZE 2\n0 0 0\n", -1, NULL));

	g_assert_true(lf_look_luts_load(luts, dir, NULL, &error));
	g_assert_no_error(error);
	lrg_color_lut_sample(lf_look_luts_get(luts, LF_LOOK_LUT_DAWN), red, out);
	g_assert_cmpfloat_with_epsilon(out[0], 0.1f, 1e-4);
	g_assert_cmpfloat_with_epsilon(out[2], 0.8f, 1e-4);
	/* the others stay built in */
	g_assert_false(lrg_color_lut_is_identity(lf_look_luts_get(luts, LF_LOOK_LUT_DAY), 0.002f));
	g_assert_null(lf_look_luts_get_user(luts));

	/* the player's table alone, and after the blend (swap twice: back) */
	g_assert_true(lf_look_luts_load(luts, dir, user, &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_look_luts_get_user(luts));
	swapped = lf_look_luts_compose(luts, FALSE, 12.0, LF_WEATHER_TYPE_SUNNY, LF_SPACE_EXTERIOR);
	g_assert_true(swapped == lf_look_luts_get_user(luts));
	{
		g_autoptr(LrgColorLut) both = NULL;

		both = lf_look_luts_compose(luts, TRUE, 6.5, LF_WEATHER_TYPE_SUNNY, LF_SPACE_EXTERIOR);
		lrg_color_lut_sample(both, red, out);
		g_assert_cmpfloat_with_epsilon(out[0], 0.8f, 2e-3);
		g_assert_cmpfloat_with_epsilon(out[2], 0.1f, 2e-3);
	}

	/* failures: nothing changes */
	g_assert_false(lf_look_luts_load(luts, NULL, broken, &error));
	g_assert_error(error, LRG_COLOR_LUT_ERROR, LRG_COLOR_LUT_ERROR_SIZE);
	g_clear_error(&error);
	g_assert_nonnull(lf_look_luts_get_user(luts));
	g_assert_false(lf_look_luts_load(luts, "/nonexistent/luts", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_look_luts_load(luts, NULL, "/nonexistent/x.cube", &error));
	g_assert_error(error, LRG_COLOR_LUT_ERROR, LRG_COLOR_LUT_ERROR_IO);
	g_clear_error(&error);
	lrg_color_lut_sample(lf_look_luts_get(luts, LF_LOOK_LUT_DAWN), red, out);
	g_assert_cmpfloat_with_epsilon(out[0], 0.1f, 1e-4);

	/* a broken dawn.cube refuses the whole directory */
	g_assert_true(g_file_set_contents(dawn, "LUT_3D_SIZE 2\n0 0 x\n", -1, NULL));
	g_assert_false(lf_look_luts_load(luts, dir, NULL, &error));
	g_assert_error(error, LRG_COLOR_LUT_ERROR, LRG_COLOR_LUT_ERROR_PARSE);
	g_clear_error(&error);
	g_assert_nonnull(lf_look_luts_get_user(luts));

	/* back to none */
	g_assert_true(lf_look_luts_load(luts, NULL, NULL, &error));
	g_assert_null(lf_look_luts_get_user(luts));
	lrg_color_lut_sample(lf_look_luts_get(luts, LF_LOOK_LUT_DAWN), red, out);
	g_assert_cmpfloat(out[0], >, 0.5f);

	/* the configuration's tables follow video.lut-dir / video.colour-lut */
	{
		g_autoptr(LfConfig) config = lf_config_new();
		LfLookLuts *cl;

		g_assert_true(g_file_set_contents(dawn, swap_cube, -1, NULL));
		cl = lf_look_luts_get_for_config(config);
		g_assert_null(lf_look_luts_get_user(cl));
		g_object_set(config, "video-colour-lut", user, NULL);
		g_assert_true(lf_look_luts_get_for_config(config) == cl);
		g_assert_nonnull(lf_look_luts_get_user(cl));
		/* a broken value is reported once and keeps the tables */
		g_object_set(config, "video-colour-lut", broken, NULL);
		g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*colour lookup tables*");
		lf_look_luts_get_for_config(config);
		g_test_assert_expected_messages();
		g_assert_nonnull(lf_look_luts_get_user(cl));
		lf_look_luts_get_for_config(config);
	}

	g_unlink(dawn);
	g_unlink(user);
	g_unlink(broken);
	g_rmdir(dir);
}

/* ------------------------------------------------------------------ */
/* The session                                                          */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
} SessionFixture;

static void
session_setup(
	SessionFixture *f,
	gconstpointer   data
){
	(void)data;

	lf_ts_world_setup(&f->world);
	g_free(lf_tl_make_spaces_world(f->world.root));
	f->session = lf_ts_world_new_session(&f->world);
}

static void
session_teardown(
	SessionFixture *f,
	gconstpointer   data
){
	(void)data;

	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static void
set_hour(
	LfSession *session,
	gint       hour
){
	lf_world_time_set(lf_session_get_world_time(session), 405, 5, 10, hour, 0, 0.0);
	lf_world_time_poll_changes(lf_session_get_world_time(session));
}

static void
enter_tavern(SessionFixture *f)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfLocation) town = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;
	guint r;
	guint l;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_TOWN_NAME,
	                                         &r, &l, &error));
	town = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_building(world, town, 0, 0, TAVERN, -1, &error));
	g_assert_no_error(error);
}

static void
test_interior(
	SessionFixture *f,
	gconstpointer   data
){
	g_autoptr(GArray) lights = NULL;
	LfLighting *lighting;
	LfConfig *config;
	LfScene *scene;
	LfInteriorLight rules;
	gfloat rgb[3];
	gfloat min[3];
	gfloat max[3];
	gfloat centre[3];
	gfloat normal[3] = { 1.0f, 0.0f, 0.0f };
	guint k;

	(void)data;

	config = lf_session_get_config(f->session);
	enter_tavern(f);
	set_hour(f->session, 12);
	lighting = lf_session_get_lighting(f->session);

	/* classic: DFU's noon level, candles as they are, no windows */
	lf_lighting_update(lighting, f->session, 10.0);
	lf_lighting_get_ambient(lighting, rgb);
	g_assert_cmpfloat_with_epsilon(rgb[0], INTERIOR_DAY, EPS);
	lf_lighting_get_interior_rules(lighting, &rules);
	g_assert_false(rules.windows);
	g_assert_cmpfloat(rules.candle_scale, ==, 1.0f);

	/* daylight at noon: brighter, windows, candles dimmed */
	g_object_set(config, "video-interior-lighting", LF_INTERIOR_LIGHTING_DAYLIGHT, NULL);
	lf_lighting_update(lighting, f->session, 10.0);
	lf_lighting_get_ambient(lighting, rgb);
	g_assert_cmpfloat(rgb[0], >, INTERIOR_DAY + 0.05f);
	lf_lighting_get_interior_rules(lighting, &rules);
	g_assert_true(rules.windows);
	g_assert_cmpfloat(rules.candle_scale, <, 1.0f);

	/* the windows' light goes a metre inside, toward the room's middle */
	scene = lf_world_get_scene(lf_session_get_world(f->session));
	g_assert_nonnull(scene);
	lf_scene_get_bounds(scene, min, max);
	for (k = 0; k < 3; k++)
		centre[k] = (min[k] + max[k]) * 0.5f;
	centre[0] = max[0];          /* a window in the +X wall, normal +X */
	lf_lighting_scene_add_window(scene, centre, normal);
	g_assert_cmpuint(lf_lighting_scene_get_window_count(scene), >=, 1);
	lights = g_array_new(FALSE, FALSE, sizeof(LfSceneLight));
	lf_lighting_window_lights(scene, &rules, lights);
	g_assert_cmpuint(lights->len, ==, lf_lighting_scene_get_window_count(scene));
	{
		const LfSceneLight *light;

		light = &g_array_index(lights, LfSceneLight, lights->len - 1);
		g_assert_cmpfloat_with_epsilon(light->position[0], max[0] - 1.0f, EPS);
		g_assert_cmpfloat(light->radius, ==, rules.window_radius);
		g_assert_cmpfloat(light->color[0], >, 0.5f);
	}
	g_assert_false(lf_lighting_scene_get_window(scene, 999, NULL, NULL));

	/* night: the candles alone, no window light */
	set_hour(f->session, 23);
	lf_lighting_update(lighting, f->session, 10.0);
	lf_lighting_get_interior_rules(lighting, &rules);
	g_assert_false(rules.windows);
	g_assert_cmpfloat(rules.candle_scale, ==, 1.0f);
	lf_lighting_window_lights(scene, &rules, lights);
	g_assert_cmpuint(lights->len, ==, 0);
}

/* no context: nothing planned, nothing bound, no crash */
static void
test_headless(
	SessionFixture *f,
	gconstpointer   data
){
	const gfloat eye[3] = { 0.0f, 1.7f, 0.0f };
	const gfloat forward[3] = { 0.0f, 0.0f, -1.0f };
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	LfLighting *lighting;

	(void)data;

	g_object_set(lf_session_get_config(f->session), "video-shadows", LF_SHADOW_QUALITY_ULTRA,
	             "video-volumetric-air", TRUE, "video-clustered-lights", TRUE, NULL);
	enter_tavern(f);
	lighting = lf_session_get_lighting(f->session);
	lf_lighting_update(lighting, f->session, 1.0);
	g_assert_cmpuint(lf_lighting_prepare_shadows(lighting, eye, forward, up, 65.0f, 1.6f), ==, 0);
	g_assert_false(lf_lighting_begin_shadow_pass(lighting, 0));
	lf_lighting_end_shadow_pass(lighting);
	g_assert_false(lf_lighting_is_shadow_pass());
	g_assert_null(lf_lighting_get_draw_shader());
	lf_lighting_release_gpu(lighting);
}

/* gaps G8: the entity layers' batches noted in one frame cast in the next
 * frame's passes (once each, even when a VR frame draws twice), the notes
 * drop with video.billboard-shadows off, and the batch receives as the
 * option says */
static void
test_actor_casters(
	SessionFixture *f,
	gconstpointer   data
){
	const gfloat eye[3] = { 0.0f, 1.7f, 0.0f };
	const gfloat forward[3] = { 0.0f, 0.0f, -1.0f };
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	g_autoptr(LrgBillboardBatch) foe = lrg_billboard_batch_new();
	g_autoptr(LrgBillboardBatch) loot = lrg_billboard_batch_new();
	g_autoptr(LrgBillboardBatch) wisp = lrg_billboard_batch_new();
	LfLighting *lighting;

	(void)data;
	lighting = lf_session_get_lighting(f->session);
	(void)lf_lighting_prepare_shadows(lighting, eye, forward, up, 65.0f, 1.6f);
	g_assert_cmpuint(lf_lighting_get_actor_caster_count(), ==, 0);
	lf_lighting_billboard_actor(foe);
	lf_lighting_billboard_actor(loot);
	lf_lighting_billboard_actor(foe);
	/* a NoShadow enemy receives, and is never a caster */
	lf_lighting_billboard_receiver(wisp);
	g_assert_true(lrg_billboard_batch_get_receive_shadows(wisp));
	g_assert_true(lrg_billboard_batch_get_receive_shadows(foe));
	/* this frame casts nothing yet; the next one casts both */
	g_assert_cmpuint(lf_lighting_get_actor_caster_count(), ==, 0);
	(void)lf_lighting_prepare_shadows(lighting, eye, forward, up, 65.0f, 1.6f);
	g_assert_cmpuint(lf_lighting_get_actor_caster_count(), ==, 2);
	/* a frame that drew none casts none after it */
	(void)lf_lighting_prepare_shadows(lighting, eye, forward, up, 65.0f, 1.6f);
	g_assert_cmpuint(lf_lighting_get_actor_caster_count(), ==, 0);
	/* the option off: received no more, noted no more */
	g_object_set(lf_session_get_config(f->session), "video-billboard-shadows", FALSE, NULL);
	(void)lf_lighting_prepare_shadows(lighting, eye, forward, up, 65.0f, 1.6f);
	lf_lighting_billboard_actor(foe);
	g_assert_false(lrg_billboard_batch_get_receive_shadows(foe));
	(void)lf_lighting_prepare_shadows(lighting, eye, forward, up, 65.0f, 1.6f);
	g_assert_cmpuint(lf_lighting_get_actor_caster_count(), ==, 0);
	g_object_set(lf_session_get_config(f->session), "video-billboard-shadows", TRUE, NULL);
	(void)lf_lighting_prepare_shadows(lighting, eye, forward, up, 65.0f, 1.6f);
}

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/m14-lighting/options", test_options);
	g_test_add_func("/m14-lighting/shadow-settings", test_shadow_settings);
	g_test_add_func("/m14-lighting/air-settings", test_air_settings);
	g_test_add_func("/m14-lighting/interior-rules", test_interior_rules);
	g_test_add_func("/m14-lighting/presets", test_presets);
	g_test_add_func("/m14-lighting/lut-weights", test_lut_weights);
	g_test_add_func("/m14-lighting/luts", test_luts);
	g_test_add("/m14-lighting/interior", SessionFixture, NULL,
	           session_setup, test_interior, session_teardown);
	g_test_add("/m14-lighting/actor-casters", SessionFixture, NULL,
	           session_setup, test_actor_casters, session_teardown);
	g_test_add("/m14-lighting/headless", SessionFixture, NULL,
	           session_setup, test_headless, session_teardown);

	return g_test_run();
}

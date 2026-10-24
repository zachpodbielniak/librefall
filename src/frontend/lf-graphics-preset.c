/*
 * lf-graphics-preset.c - graphics presets and the render scale
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  The presets are a table over options that exist since
 * M1 .. M7; medium is librefall's defaults, so a plain configuration
 * reads as "Medium".  See docs/frontend/graphics.org.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* the table, indexed by LfGraphicsPreset (custom has none) */
static const LfGraphicsPresetValues preset_values[] = {
	/* custom */
	{ 0, NULL, 0.0, LF_SHADOW_QUALITY_OFF, FALSE, FALSE, LF_INTERIOR_LIGHTING_CLASSIC, FALSE,
	  FALSE, FALSE, LF_WATER_LOOK_CLASSIC, LF_WINDOW_LOOK_CLASSIC, FALSE, FALSE, LF_TREE_LOOK_CLASSIC, FALSE,
	  FALSE },
	/* low: the classic look, distant terrain off */
	{ 1, "point", 0.5, LF_SHADOW_QUALITY_OFF, FALSE, FALSE, LF_INTERIOR_LIGHTING_CLASSIC, FALSE,
	  FALSE, FALSE, LF_WATER_LOOK_CLASSIC, LF_WINDOW_LOOK_CLASSIC, FALSE, FALSE, LF_TREE_LOOK_CLASSIC, FALSE,
	  FALSE },
	/* medium: the defaults (the sun, moons, stars, procedural sky and
	 * clouds since v0.16.5, and distant terrain) */
	{ 2, "point-mipmapped", 1.0, LF_SHADOW_QUALITY_OFF, FALSE, FALSE,
	  LF_INTERIOR_LIGHTING_CLASSIC, FALSE,
	  TRUE, FALSE, LF_WATER_LOOK_CLASSIC, LF_WINDOW_LOOK_CLASSIC, FALSE, FALSE, LF_TREE_LOOK_CLASSIC, FALSE,
	  TRUE },
	/* high: M14 shadows, clusters, daylit interiors, the time-of-day grade;
	 * the sun, moons, stars, procedural sky and clouds; the water shader,
	 * real windows and the distant land */
	{ 3, "bilinear", 1.0, LF_SHADOW_QUALITY_MEDIUM, TRUE, FALSE,
	  LF_INTERIOR_LIGHTING_DAYLIGHT, TRUE,
	  TRUE, FALSE, LF_WATER_LOOK_SHADER, LF_WINDOW_LOOK_REAL, TRUE, FALSE, LF_TREE_LOOK_CLASSIC, FALSE,
	  TRUE },
	/* ultra: and the volumetric air, the clouds' shadows and the heat
	 * haze; grass and low-poly trees stay opt-in (they took ultra from
	 * 71 to 40 fps in the perf scenes, docs/world/performance.org) */
	{ 4, "trilinear", 1.0, LF_SHADOW_QUALITY_HIGH, TRUE, TRUE,
	  LF_INTERIOR_LIGHTING_DAYLIGHT, TRUE,
	  TRUE, TRUE, LF_WATER_LOOK_SHADER, LF_WINDOW_LOOK_REAL, TRUE, FALSE, LF_TREE_LOOK_CLASSIC, TRUE,
	  TRUE }
};

gboolean
lf_graphics_preset_get_values(
	LfGraphicsPreset        preset,
	LfGraphicsPresetValues *out_values
){
	g_return_val_if_fail(out_values != NULL, FALSE);

	if ((gint)preset <= (gint)LF_GRAPHICS_PRESET_CUSTOM || (gint)preset > (gint)LF_GRAPHICS_PRESET_ULTRA)
		return FALSE;
	*out_values = preset_values[preset];
	return TRUE;
}

gboolean
lf_graphics_preset_apply(
	LfConfig         *config,
	LfGraphicsPreset  preset
){
	LfGraphicsPresetValues values;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);

	if (!lf_graphics_preset_get_values(preset, &values))
		return FALSE;
	g_object_set(config,
	             "world-view-distance", values.view_distance,
	             "video-texture-filter", values.texture_filter,
	             "video-render-scale", values.render_scale,
	             "video-retro-mode", LF_RETRO_MODE_OFF,
	             "video-shadows", values.shadows,
	             "video-clustered-lights", values.clustered_lights,
	             "video-volumetric-air", values.volumetric_air,
	             "video-interior-lighting", values.interior_lighting,
	             "video-lut-time-of-day", values.lut_time_of_day,
	             "video-sky-bodies", values.sky,
	             "video-sky-procedural", values.sky,
	             "video-sky-clouds", values.sky,
	             "video-sky-cloud-shadows", values.cloud_shadows,
	             "video-water", values.water,
	             "video-windows", values.windows,
	             "video-horizon-ring", values.horizon_ring,
	             "video-distant-terrain", values.distant_terrain,
	             "video-grass", values.grass,
	             "video-trees", values.trees,
	             "video-heat-haze", values.heat_haze,
	             NULL);
	return TRUE;
}

LfGraphicsPreset
lf_graphics_preset_detect(LfConfig *config)
{
	g_autofree gchar *filter = NULL;
	gint distance;
	gint retro;
	gdouble scale;
	gint preset;
	gint shadows;
	gboolean clustered;
	gboolean air;
	gint interior;
	gboolean lut;
	gboolean bodies;
	gboolean procedural;
	gboolean clouds;
	gboolean cloud_shadows;
	gint water;
	gint windows;
	gboolean ring;
	gboolean distant;
	gboolean grass;
	gint trees;
	gboolean haze;

	g_return_val_if_fail(LF_IS_CONFIG(config), LF_GRAPHICS_PRESET_CUSTOM);

	distant = FALSE;

	g_object_get(config,
	             "world-view-distance", &distance,
	             "video-texture-filter", &filter,
	             "video-render-scale", &scale,
	             "video-retro-mode", &retro,
	             "video-shadows", &shadows,
	             "video-clustered-lights", &clustered,
	             "video-volumetric-air", &air,
	             "video-interior-lighting", &interior,
	             "video-lut-time-of-day", &lut,
	             "video-sky-bodies", &bodies,
	             "video-sky-procedural", &procedural,
	             "video-sky-clouds", &clouds,
	             "video-sky-cloud-shadows", &cloud_shadows,
	             "video-water", &water,
	             "video-windows", &windows,
	             "video-horizon-ring", &ring,
	             "video-distant-terrain", &distant,
	             "video-grass", &grass,
	             "video-trees", &trees,
	             "video-heat-haze", &haze,
	             NULL);
	if (retro != LF_RETRO_MODE_OFF)
		return LF_GRAPHICS_PRESET_CUSTOM;
	for (preset = LF_GRAPHICS_PRESET_LOW; preset <= LF_GRAPHICS_PRESET_ULTRA; preset++) {
		const LfGraphicsPresetValues *v = &preset_values[preset];

		if (v->view_distance == distance && g_strcmp0(v->texture_filter, filter) == 0 &&
		    fabs(v->render_scale - scale) < 0.001 && (gint)v->shadows == shadows &&
		    !v->clustered_lights == !clustered && !v->volumetric_air == !air &&
		    (gint)v->interior_lighting == interior && !v->lut_time_of_day == !lut &&
		    !v->sky == !bodies && !v->sky == !procedural && !v->sky == !clouds &&
		    !v->cloud_shadows == !cloud_shadows && (gint)v->water == water &&
		    (gint)v->windows == windows && !v->horizon_ring == !ring &&
		    !v->distant_terrain == !distant && !v->grass == !grass &&
		    (gint)v->trees == trees && !v->heat_haze == !haze)
			return (LfGraphicsPreset)preset;
	}
	return LF_GRAPHICS_PRESET_CUSTOM;
}

const gchar *
lf_graphics_preset_get_label(LfGraphicsPreset preset)
{
	switch (preset) {
	case LF_GRAPHICS_PRESET_LOW:
		return "Low";
	case LF_GRAPHICS_PRESET_MEDIUM:
		return "Medium";
	case LF_GRAPHICS_PRESET_HIGH:
		return "High";
	case LF_GRAPHICS_PRESET_ULTRA:
		return "Ultra";
	case LF_GRAPHICS_PRESET_CUSTOM:
	default:
		return "Custom";
	}
}

/*
 * lf_render_target_size:
 * Retro mode first (M7 acceptance, DFU RetroRenderingMode), then the
 * render scale (U8.6).
 */
gboolean
lf_render_target_size(
	LfRetroMode  retro_mode,
	gdouble      render_scale,
	gint         width,
	gint         height,
	gint        *out_width,
	gint        *out_height,
	gboolean    *out_point
){
	gint rows;

	g_return_val_if_fail(out_width != NULL && out_height != NULL && out_point != NULL, FALSE);

	*out_width = width;
	*out_height = height;
	*out_point = FALSE;
	if (width <= 0 || height <= 0)
		return FALSE;

	switch (retro_mode) {
	case LF_RETRO_MODE_320X200:
		rows = 200;
		break;
	case LF_RETRO_MODE_640X400:
		rows = 400;
		break;
	case LF_RETRO_MODE_OFF:
	default:
		rows = 0;
		break;
	}
	if (rows > 0) {
		/* a window no taller than the target draws straight */
		if (height <= rows)
			return FALSE;
		*out_height = rows;
		*out_width = MAX((gint)((gdouble)rows * (gdouble)width / (gdouble)height + 0.5), 1);
		*out_point = TRUE;
		return TRUE;
	}

	if (render_scale >= 0.999)
		return FALSE;
	render_scale = CLAMP(render_scale, 0.25, 1.0);
	*out_width = MAX((gint)((gdouble)width * render_scale + 0.5), 1);
	*out_height = MAX((gint)((gdouble)height * render_scale + 0.5), 1);
	return TRUE;
}

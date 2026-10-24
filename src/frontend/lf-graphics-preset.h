/*
 * lf-graphics-preset.h - graphics presets and the render scale
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  A preset is a name for a set of existing options
 * (world.view-distance, video.texture-filter, video.render-scale);
 * choosing one in the options window sets them, and the window shows
 * which preset the options match now (custom when none).  The render
 * scale draws the 3D view into a smaller target and scales it up, as
 * video.retro-mode does with point sampling.  See
 * docs/frontend/graphics.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_GRAPHICS_PRESET_H
#define LF_GRAPHICS_PRESET_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "look/lf-render-quality.h"
#include "look/lf-world-look.h"

G_BEGIN_DECLS

/**
 * LfGraphicsPresetValues:
 * @view_distance: `world.view-distance`
 * @texture_filter: `video.texture-filter`
 * @render_scale: `video.render-scale`
 * @shadows: `video.shadows` (M14)
 * @clustered_lights: `video.clustered-lights` (M14)
 * @volumetric_air: `video.volumetric-air` (M14)
 * @interior_lighting: `video.interior-lighting` (M14)
 * @lut_time_of_day: `video.lut-time-of-day` (M14)
 * @sky: `video.sky-bodies`, `video.sky-procedural` and `video.sky-clouds`
 *   together (M14)
 * @cloud_shadows: `video.sky-cloud-shadows` (M14)
 * @water: `video.water` (M14)
 * @windows: `video.windows` (M14)
 * @horizon_ring: `video.horizon-ring` (M14)
 * @grass: `video.grass` (M14)
 * @trees: `video.trees` (M14)
 * @heat_haze: `video.heat-haze` (M14)
 * @distant_terrain: `video.distant-terrain` (on for medium, high and ultra)
 *
 * What a preset sets (lf_graphics_preset_get_values()).
 */
typedef struct {
	gint               view_distance;
	const gchar       *texture_filter;
	gdouble            render_scale;
	LfShadowQuality    shadows;
	gboolean           clustered_lights;
	gboolean           volumetric_air;
	LfInteriorLighting interior_lighting;
	gboolean           lut_time_of_day;
	gboolean           sky;
	gboolean           cloud_shadows;
	LfWaterLook        water;
	LfWindowLook       windows;
	gboolean           horizon_ring;
	gboolean           grass;
	LfTreeLook         trees;
	gboolean           heat_haze;
	gboolean           distant_terrain;
} LfGraphicsPresetValues;

/**
 * lf_graphics_preset_get_values:
 * @preset: a preset other than %LF_GRAPHICS_PRESET_CUSTOM
 * @out_values: (out caller-allocates): the options it sets
 *
 * low: view distance 1, point sampling, render scale 0.5; medium (the
 * defaults): 2, point-mipmapped, 1; high: 3, bilinear, 1; ultra: 4,
 * trilinear, 1.  M14: low and medium keep the classic lighting; high
 * adds medium shadows, clustered lights, daylit interiors and the
 * time-of-day grade; ultra high shadows and the volumetric air too.
 *
 * Returns: %FALSE for %LF_GRAPHICS_PRESET_CUSTOM or an unknown value
 */
gboolean
lf_graphics_preset_get_values(
	LfGraphicsPreset        preset,
	LfGraphicsPresetValues *out_values
);

/**
 * lf_graphics_preset_apply:
 * @config: the configuration
 * @preset: a preset
 *
 * Sets the preset's options (notify follows for the ones that changed)
 * and turns `video.retro-mode` off, which would hide the render scale.
 *
 * Returns: %FALSE (nothing changed) for %LF_GRAPHICS_PRESET_CUSTOM
 */
gboolean
lf_graphics_preset_apply(
	LfConfig         *config,
	LfGraphicsPreset  preset
);

/**
 * lf_graphics_preset_detect:
 * @config: the configuration
 *
 * Returns: the preset whose options @config holds (with retro mode
 *   off), else %LF_GRAPHICS_PRESET_CUSTOM
 */
LfGraphicsPreset
lf_graphics_preset_detect(LfConfig *config);

/**
 * lf_graphics_preset_get_label:
 * @preset: a preset
 *
 * Returns: (transfer none): "Custom", "Low", "Medium", "High", "Ultra"
 */
const gchar *
lf_graphics_preset_get_label(LfGraphicsPreset preset);

/**
 * lf_render_target_size:
 * @retro_mode: `video.retro-mode`
 * @render_scale: `video.render-scale`
 * @width: the window's width
 * @height: the window's height
 * @out_width: (out): the 3D target's width
 * @out_height: (out): the 3D target's height
 * @out_point: (out): whether it is scaled up with point sampling (retro)
 *
 * The size the 3D view is drawn at: retro mode's 200 or 400 rows with
 * the window's aspect (point sampled) when it is on and the window is
 * taller, else the render scale's fraction of the window (smoothly
 * scaled, at least 1 x 1).  Pure.
 *
 * Returns: %FALSE when the view is drawn straight to the window (retro
 *   off and a scale of 1, or a window no larger than the retro target)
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
);

G_END_DECLS

#endif /* LF_GRAPHICS_PRESET_H */

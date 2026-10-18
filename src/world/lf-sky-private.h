/*
 * lf-sky-private.h - Daggerfall's painted sky (SKY??.DAT, NITE??I0.IMG)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's Internal/DaggerfallSky.cs (MIT,
 * Copyright (C) 2009-2023 Daggerfall Workshop).  Private: the overworld
 * draws the sky, the lighting reads its horizon colour for the fog, and
 * the tests drive the selection and the decode headlessly.
 */

#ifndef LF_SKY_PRIVATE_H
#define LF_SKY_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>

G_BEGIN_DECLS

/*
 * LF_SKY_WEATHER_*:
 * DaggerfallWorkshop.WeatherStyle: the offset added to a climate's sky
 * base for weather skies (Normal uses the season instead).
 */
#define LF_SKY_WEATHER_NORMAL (0)
#define LF_SKY_WEATHER_RAIN1  (4)
#define LF_SKY_WEATHER_RAIN2  (5)
#define LF_SKY_WEATHER_SNOW1  (6)
#define LF_SKY_WEATHER_SNOW2  (7)

/*
 * LF_SKY_BAND_TOP_DEGREES:
 * Elevation of the top edge of the sky picture.  DaggerfallSky draws the
 * 220-row picture 1.3 screen heights tall with its bottom at the screen
 * centre; at DFU's (and librefall's) 65 degree vertical field of view
 * the top row sits at atan(2.6 * tan(32.5 degrees)) = 58.9 degrees.
 */
#define LF_SKY_BAND_TOP_DEGREES (58.9f)

/*
 * LfSkySelection:
 * @sky_index: the SKY??.DAT file (climate sky base + season or weather)
 * @frame: the frame inside the file, 0-31
 * @flip: afternoon: the frames replay backwards with the halves swapped
 * @night: the night sky (NITE??I0.IMG with stars) instead of a SKY frame
 * @night_sky: the NITE??I0.IMG number for @sky_index
 *
 * What DaggerfallSky.ApplyTimeAndSpace() and Update() choose.
 */
typedef struct {
	gint     sky_index;
	gint     frame;
	gboolean flip;
	gboolean night;
	gint     night_sky;
} LfSkySelection;

/*
 * lf_sky_night_sky_for_index:
 * The night picture of a sky set: 0-7 -> 3, 8-15 -> 1, 16-23 -> 2,
 * otherwise 0 (DaggerfallSky.LoadVanillaNightSky()).
 */
gint
lf_sky_night_sky_for_index(gint sky_index);

/*
 * lf_sky_select:
 * @sky_base: the climate's sky base (0, 8, 16 or 24)
 * @season: lf_world_time_get_season()
 * @weather_style: one of LF_SKY_WEATHER_*
 * @is_night: lf_world_time_is_night()
 * @sky_frame: lf_world_time_get_sky_frame() (0-64)
 * @out: (out caller-allocates): the selection
 *
 * Weather skies replace the season; bad weather never shows the clear
 * night sky (it uses day frame 0 instead); afternoon frames (32 and up)
 * map to 63 - frame with the halves swapped.
 */
void
lf_sky_select(
	gint            sky_base,
	gint            season,
	gint            weather_style,
	gboolean        is_night,
	gint            sky_frame,
	LfSkySelection *out
);

#define LF_TYPE_SKY (lf_sky_get_type())

G_DECLARE_FINAL_TYPE(LfSky, lf_sky, LF, SKY, GObject)

/*
 * lf_sky_new:
 * @vfs: the ARENA2 file system the pictures are read from
 *
 * Returns: (transfer full): a sky with nothing loaded
 */
LfSky *
lf_sky_new(LfVfs *vfs);

/*
 * lf_sky_set_selection:
 * Decodes the pictures of @selection unless they already are (CPU only,
 * headless).  On failure (missing or short files) the previous pictures
 * stay and @error is set; callers fall back to the gradient sky.
 *
 * Returns: %TRUE when @selection's pictures are loaded
 */
gboolean
lf_sky_set_selection(
	LfSky                *self,
	const LfSkySelection *selection,
	GError              **error
);

/*
 * lf_sky_is_loaded:
 * Returns: %TRUE once a selection decoded
 */
gboolean
lf_sky_is_loaded(LfSky *self);

/*
 * lf_sky_get_half:
 * @half: 0 for azimuth 0-180 degrees (north through east to south), 1
 *   for 180-360
 * @out_width: (out) (optional): picture width (512)
 * @out_height: (out) (optional): picture height (220, 219 at night)
 *
 * Returns: (transfer none) (nullable): the RGBA8 rows of that half, top
 *   row first, or %NULL before a selection loaded
 */
GBytes *
lf_sky_get_half(
	LfSky *self,
	guint  half,
	guint *out_width,
	guint *out_height
);

/*
 * lf_sky_get_horizon_color:
 * @rgb: (out caller-allocates): 3 bytes
 *
 * DaggerfallSky's clear colour: the bottom-left pixel of the west half
 * (SKY record 1, never swapped), which is also the outdoor fog colour.
 *
 * Returns: %FALSE (and black) before a selection loaded
 */
gboolean
lf_sky_get_horizon_color(
	LfSky  *self,
	guint8 *rgb
);

/*
 * lf_sky_get_zenith_color:
 * @rgb: (out caller-allocates): 3 bytes, the mean of the top row of both
 *   halves (the dome above the picture)
 *
 * Returns: %FALSE (and black) before a selection loaded
 */
gboolean
lf_sky_get_zenith_color(
	LfSky  *self,
	guint8 *rgb
);

/*
 * lf_sky_apply:
 * Uploads changed pictures (needs a graphics context) and puts them on
 * @dome as its horizon band with the gradient taken from the picture's
 * colours and the dome's own sun hidden (the painted frames carry it).
 *
 * Returns: %FALSE when nothing is loaded or the upload failed; the
 *   dome is then left as it was
 */
gboolean
lf_sky_apply(
	LfSky      *self,
	LrgSkyDome *dome
);

/*
 * lf_sky_release_gpu:
 * Drops the textures (the CPU pictures stay); the next apply uploads
 * them again.
 */
void
lf_sky_release_gpu(LfSky *self);

/*
 * lf_overworld_get_sky_horizon_color:
 * @self: an #LfOverworld
 * @rgb: (out caller-allocates): 3 floats, 0-1
 *
 * The colour of the sky at the horizon as last drawn: the painted
 * sky's clear colour, or the gradient dome's horizon colour without
 * SKY files.  LfLighting fogs exteriors towards it (SetSkyFogColor).
 */
void
lf_overworld_get_sky_horizon_color(
	LfOverworld *self,
	gfloat      *rgb
);

/*
 * lf_overworld_set_sky_weather:
 * @self: an #LfOverworld
 * @weather_style: one of LF_SKY_WEATHER_* (the weather system's sky;
 *   %LF_SKY_WEATHER_NORMAL until weather lands)
 */
void
lf_overworld_set_sky_weather(
	LfOverworld *self,
	gint         weather_style
);

/*
 * lf_overworld_set_sky_view:
 * @self: an #LfOverworld
 * @view: (nullable): the enhanced sky (M14 U14.2), %NULL for none
 *
 * The overworld draws @view's bodies, horizon and clouds after its sky
 * dome, its ground overlay after the terrain, uses its procedural sky
 * when `video.sky-procedural` is on and gives the pixel scenes its wind.
 * The overworld keeps a reference.
 */
void
lf_overworld_set_sky_view(
	LfOverworld *self,
	LfSkyView   *view
);

/*
 * lf_overworld_set_snow_ground:
 * @self: an #LfOverworld
 * @snow_ground: %TRUE with `weather.snow-cover`: the ground keeps its
 *   snow-free tiles in winter (the lying snow whitens it instead);
 *   pixels loaded afterwards follow it
 */
void
lf_overworld_set_snow_ground(
	LfOverworld *self,
	gboolean     snow_ground
);

/*
 * lf_overworld_set_seasonal_flats:
 * @self: an #LfOverworld
 * @seasonal: %TRUE with `weather.seasonal-flats`: nature flats loaded
 *   afterwards take lf_sky_view_seasonal_tint()
 */
void
lf_overworld_set_seasonal_flats(
	LfOverworld *self,
	gboolean     seasonal
);

G_END_DECLS

#endif /* LF_SKY_PRIVATE_H */

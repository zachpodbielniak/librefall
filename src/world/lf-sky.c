/*
 * lf-sky.c - Daggerfall's painted sky (SKY??.DAT, NITE??I0.IMG)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's Internal/DaggerfallSky.cs (MIT,
 * Copyright (C) 2009-2023 Daggerfall Workshop): the sky set by climate
 * sky base + season (or weather), one of 32 frames by the sky curve
 * (afternoons replay them backwards with the halves swapped) and, at
 * night, the NITE picture of the set with stars sprinkled over its clear
 * sky indices.  DaggerfallSky draws the two 512-wide halves as screen
 * rectangles scrolled by the yaw, 180 degrees each; here they become
 * LrgSkyDome's horizon band (a camera-centred cylinder), which keeps the
 * same picture order without the screen-space swim.
 *
 * Ownership: the CPU pictures (RGBA8, top row first) live as long as the
 * selection; the textures are created lazily by lf_sky_apply() and
 * dropped by lf_sky_release_gpu().
 */

#include "librefall.h"
#include "replace/lf-dfu-sidecars-private.h"
#include "world/lf-sky-private.h"

#include <string.h>

/* DaggerfallSky: starChance and the clear sky index range of the stars */
#define STAR_CHANCE      (0.004)
#define STAR_FIRST_INDEX (17)
#define STAR_LAST_INDEX  (31)

/* the sky files' frames from dawn to noon */
#define FRAMES_PER_HALF  (32)

/* some sky colour indices the stars take (DaggerfallSky.starColorIndices) */
static const guint8 star_colors[] = { 16, 32, 74, 105, 112, 120 };

struct _LfSky {
	GObject         parent_instance;

	LfVfs          *vfs;
	LfSkySelection  current;
	gboolean        loaded;
	GBytes         *halves[2];   /* RGBA8, half 0 = azimuth 0-180 */
	guint           width;
	guint           height;
	guint8          horizon[3];
	guint8          zenith[3];

	GrlTexture     *textures[2];
	gboolean        dirty;       /* pictures changed since the upload */
};

G_DEFINE_FINAL_TYPE(LfSky, lf_sky, G_TYPE_OBJECT)

static void
lf_sky_dispose(GObject *object)
{
	LfSky *self;

	self = LF_SKY(object);
	g_clear_object(&self->textures[0]);
	g_clear_object(&self->textures[1]);
	g_clear_pointer(&self->halves[0], g_bytes_unref);
	g_clear_pointer(&self->halves[1], g_bytes_unref);
	g_clear_object(&self->vfs);
	G_OBJECT_CLASS(lf_sky_parent_class)->dispose(object);
}

static void
lf_sky_class_init(LfSkyClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_sky_dispose;
}

static void
lf_sky_init(LfSky *self)
{
	self->current.sky_index = -1;
}

LfSky *
lf_sky_new(LfVfs *vfs)
{
	LfSky *self;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);

	self = (LfSky *)g_object_new(LF_TYPE_SKY, NULL);
	self->vfs = (LfVfs *)g_object_ref(vfs);
	return self;
}

/* --- selection (DaggerfallSky.ApplyTimeAndSpace and Update) --- */

gint
lf_sky_night_sky_for_index(gint sky_index)
{
	if (sky_index >= 0 && sky_index <= 7)
		return 3;
	if (sky_index >= 8 && sky_index <= 15)
		return 1;
	if (sky_index >= 16 && sky_index <= 23)
		return 2;
	return 0;
}

void
lf_sky_select(
	gint            sky_base,
	gint            season,
	gint            weather_style,
	gboolean        is_night,
	gint            sky_frame,
	LfSkySelection *out
){
	gboolean normal;
	gint frame;

	g_return_if_fail(out != NULL);

	/* 1. the set: weather skies follow the base, clear skies the season */
	normal = weather_style == LF_SKY_WEATHER_NORMAL;
	out->sky_index = sky_base + (normal ? season : weather_style);
	out->night_sky = lf_sky_night_sky_for_index(out->sky_index);

	/* 2. the clear night sky only in normal weather; bad weather keeps
	 * the day sky at frame 0 (SkyFrame is 0 at night) */
	out->night = is_night && normal;
	frame = is_night ? 0 : sky_frame;

	/* 3. afternoon: 63 - frame, halves swapped; frame 64 (the curve's
	 * end) would be -1, clamp it */
	out->flip = FALSE;
	if (!is_night && frame >= FRAMES_PER_HALF) {
		frame = 2 * FRAMES_PER_HALF - 1 - frame;
		out->flip = TRUE;
	}
	out->frame = CLAMP(frame, 0, FRAMES_PER_HALF - 1);
}

/* --- decode --- */

/* the mean colour of row @y of an RGBA picture */
static void
row_mean(
	const guint8 *rgba,
	guint         width,
	guint         y,
	guint32      *sum
){
	guint x;

	for (x = 0; x < width; x++) {
		const guint8 *p;

		p = rgba + ((gsize)y * width + x) * 4;
		sum[0] += p[0];
		sum[1] += p[1];
		sum[2] += p[2];
	}
}

/*
 * replaced_pair:
 * gaps G8: a pack's or mod's sky pictures (DaggerfallSky's
 * TryLoadDayTextures() / TryLoadNightSkyTextures() names): both read, of
 * one size, as RGBA rows top-down.  A broken or mismatched pair is a
 * warning and the game's own sky is used.
 */
static gboolean
replaced_pair(
	LfSky       *self,
	const gchar *east_path,
	const gchar *west_path,
	GBytes     **out_east,
	GBytes     **out_west
){
	g_autoptr(GrlImage) east = NULL;
	g_autoptr(GrlImage) west = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *pixels;
	gsize size;

	east = lf_assets_load_replacement_png(east_path, NULL, &error);
	if (east != NULL)
		west = lf_assets_load_replacement_png(west_path, NULL, &error);
	if (east == NULL || west == NULL) {
		g_warning("sky: replacement ignored: %s", error->message);
		return FALSE;
	}
	if (grl_image_get_width(east) != grl_image_get_width(west) ||
	    grl_image_get_height(east) != grl_image_get_height(west)) {
		g_warning("sky: %s and %s differ in size; replacement ignored", east_path, west_path);
		return FALSE;
	}
	size = 0;
	pixels = grl_image_get_pixels(east, &size);
	*out_east = g_bytes_new(pixels, size);
	size = 0;
	pixels = grl_image_get_pixels(west, &size);
	*out_west = g_bytes_new(pixels, size);
	self->width = (guint)grl_image_get_width(west);
	self->height = (guint)grl_image_get_height(west);
	return TRUE;
}

/* a SKY??.DAT frame of both records (LoadVanillaDaySky) */
static gboolean
decode_day(
	LfSky                *self,
	const LfSkySelection *selection,
	GBytes              **out_east,
	GBytes              **out_west,
	GError              **error
){
	g_autofree gchar *name = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfSkyFile) file = NULL;
	g_autoptr(LfPalette) palette = NULL;
	g_autoptr(LfIndexedImage) east = NULL;
	g_autoptr(LfIndexedImage) west = NULL;

	/* gaps G8: a pack's SKYnn_0-f.DAT / SKYnn_1-f.DAT pictures first */
	{
		g_autofree gchar *east_path = NULL;
		g_autofree gchar *west_path = NULL;

		if (lf_dfu_find_day_sky(self->vfs, selection->sky_index, selection->frame, &east_path,
		                        &west_path) &&
		    replaced_pair(self, east_path, west_path, out_east, out_west))
			return TRUE;
	}

	name = lf_sky_file_index_to_filename((guint)MAX(selection->sky_index, 0));
	bytes = lf_vfs_map_arena2(self->vfs, name, error);
	if (bytes == NULL)
		return FALSE;
	file = lf_sky_file_new_from_bytes(bytes, error);
	if (file == NULL)
		return FALSE;
	palette = lf_sky_file_get_palette(file, (guint)selection->frame, error);
	if (palette == NULL)
		return FALSE;
	east = lf_sky_file_get_frame(file, 0, (guint)selection->frame, error);
	if (east == NULL)
		return FALSE;
	west = lf_sky_file_get_frame(file, 1, (guint)selection->frame, error);
	if (west == NULL)
		return FALSE;

	*out_east = lf_indexed_image_to_rgba(east, palette, -1);
	*out_west = lf_indexed_image_to_rgba(west, palette, -1);
	self->width = lf_indexed_image_get_width(west);
	self->height = lf_indexed_image_get_height(west);
	return TRUE;
}

/* NITE??I0.IMG with stars and the seam fix (LoadVanillaNightSky) */
static gboolean
decode_night(
	LfSky                *self,
	const LfSkySelection *selection,
	GBytes              **out_picture,
	GBytes              **out_east,
	GError              **error
){
	g_autofree gchar *name = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) palette_bytes = NULL;
	g_autoptr(LfImgFile) img = NULL;
	g_autoptr(LfPalette) palette = NULL;
	g_autoptr(LfIndexedImage) starry = NULL;
	g_autoptr(GRand) rand = NULL;
	g_autoptr(GBytes) starry_pixels = NULL;
	g_autoptr(LfIndexedImage) image = NULL;   /* lf_img_file_get_image(): transfer full */
	const gchar *palette_name;
	const guint8 *src;
	guint8 *pixels;
	guint8 *rgba;
	gsize size;
	guint w;
	guint h;
	guint i;
	guint y;

	/* gaps G8: a pack's night pictures first (drawn as they are: no stars
	 * are sprinkled over them, as Daggerfall Unity does) */
	{
		g_autofree gchar *east_path = NULL;
		g_autofree gchar *west_path = NULL;

		if (lf_dfu_find_night_sky(self->vfs, selection->night_sky, selection->sky_index,
		                          &east_path, &west_path) &&
		    replaced_pair(self, east_path, west_path, out_east, out_picture))
			return TRUE;
	}

	name = g_strdup_printf("NITE%02dI0.IMG", selection->night_sky);
	bytes = lf_vfs_map_arena2(self->vfs, name, error);
	if (bytes == NULL)
		return FALSE;
	img = lf_img_file_new_from_bytes(bytes, name, error);
	if (img == NULL)
		return FALSE;
	image = lf_img_file_get_image(img);
	if (image == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s has no picture", name);
		return FALSE;
	}

	/* the night palette (NIGHTSKY.COL), unless the file embeds one */
	if (lf_img_file_get_palette(img) != NULL) {
		palette = lf_palette_ref(lf_img_file_get_palette(img));
	} else {
		palette_name = lf_img_file_palette_name_for(name);
		palette_bytes = lf_vfs_map_arena2(self->vfs, palette_name, error);
		if (palette_bytes == NULL)
			return FALSE;
		palette = lf_palette_new_from_bytes(palette_bytes, 1, error);
		if (palette == NULL)
			return FALSE;
	}

	/* stars only over clear sky indices; a fixed seed keeps the night sky
	 * the same every night, as DFU's System.Random(0) does per load */
	w = lf_indexed_image_get_width(image);
	h = lf_indexed_image_get_height(image);
	src = (const guint8 *)g_bytes_get_data(lf_indexed_image_get_pixels(image), NULL);
	pixels = (guint8 *)g_memdup2(src, (gsize)w * h);
	rand = g_rand_new_with_seed(0);
	for (i = 0; i < w * h; i++) {
		if (pixels[i] >= STAR_FIRST_INDEX && pixels[i] <= STAR_LAST_INDEX &&
		    g_rand_double(rand) < STAR_CHANCE)
			pixels[i] = star_colors[g_rand_int_range(rand, 0, (gint32)G_N_ELEMENTS(star_colors))];
	}
	starry_pixels = g_bytes_new_take(pixels, (gsize)w * h);
	starry = lf_indexed_image_new(w, h, starry_pixels);
	if (starry == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: bad picture size", name);
		return FALSE;
	}

	/* the picture, then the seam: the last column repeats the one
	 * before it */
	*out_picture = lf_indexed_image_to_rgba(starry, palette, -1);
	rgba = (guint8 *)g_bytes_unref_to_data(*out_picture, &size);
	if (w >= 2) {
		for (y = 0; y < h; y++)
			memcpy(rgba + ((gsize)y * w + w - 1) * 4, rgba + ((gsize)y * w + w - 2) * 4, 4);
	}
	*out_picture = g_bytes_new_take(rgba, size);
	self->width = w;
	self->height = h;
	return TRUE;
}

gboolean
lf_sky_set_selection(
	LfSky                *self,
	const LfSkySelection *selection,
	GError              **error
){
	g_autoptr(GBytes) east = NULL;
	g_autoptr(GBytes) west = NULL;
	const guint8 *rgba;
	guint32 sum[3] = { 0, 0, 0 };
	guint k;

	g_return_val_if_fail(LF_IS_SKY(self), FALSE);
	g_return_val_if_fail(selection != NULL, FALSE);

	/* 1. unchanged: nothing to do (the night picture ignores the frame) */
	if (self->loaded && selection->night == self->current.night &&
	    (selection->night ? selection->night_sky == self->current.night_sky :
	     (selection->sky_index == self->current.sky_index &&
	      selection->frame == self->current.frame &&
	      selection->flip == self->current.flip)))
		return TRUE;

	/* 2. decode; the night sky shows one picture on both halves */
	if (selection->night) {
		if (!decode_night(self, selection, &west, &east, error))
			return FALSE;
		/* the game's own night shows one picture on both halves */
		if (east == NULL)
			east = g_bytes_ref(west);
	} else if (!decode_day(self, selection, &east, &west, error)) {
		return FALSE;
	}

	/* 3. the clear colour is the west picture's bottom-left pixel (DFU's
	 * Color32 rows run bottom-up, so west[0]), before any swap */
	rgba = (const guint8 *)g_bytes_get_data(west, NULL);
	memcpy(self->horizon, rgba + (gsize)(self->height - 1) * self->width * 4, 3);

	/* 4. afternoon: the halves change places */
	g_clear_pointer(&self->halves[0], g_bytes_unref);
	g_clear_pointer(&self->halves[1], g_bytes_unref);
	if (selection->flip) {
		self->halves[0] = g_bytes_ref(east);
		self->halves[1] = g_bytes_ref(west);
	} else {
		self->halves[0] = g_bytes_ref(west);
		self->halves[1] = g_bytes_ref(east);
	}

	/* 5. above the picture: the mean of both top rows */
	row_mean((const guint8 *)g_bytes_get_data(self->halves[0], NULL), self->width, 0, sum);
	row_mean((const guint8 *)g_bytes_get_data(self->halves[1], NULL), self->width, 0, sum);
	for (k = 0; k < 3; k++)
		self->zenith[k] = (guint8)(sum[k] / (2 * self->width));

	self->current = *selection;
	self->loaded = TRUE;
	self->dirty = TRUE;
	return TRUE;
}

gboolean
lf_sky_is_loaded(LfSky *self)
{
	g_return_val_if_fail(LF_IS_SKY(self), FALSE);
	return self->loaded;
}

GBytes *
lf_sky_get_half(
	LfSky *self,
	guint  half,
	guint *out_width,
	guint *out_height
){
	g_return_val_if_fail(LF_IS_SKY(self), NULL);
	g_return_val_if_fail(half < 2, NULL);

	if (out_width != NULL)
		*out_width = self->loaded ? self->width : 0;
	if (out_height != NULL)
		*out_height = self->loaded ? self->height : 0;
	return self->loaded ? self->halves[half] : NULL;
}

gboolean
lf_sky_get_horizon_color(
	LfSky  *self,
	guint8 *rgb
){
	g_return_val_if_fail(LF_IS_SKY(self), FALSE);
	g_return_val_if_fail(rgb != NULL, FALSE);

	if (!self->loaded) {
		memset(rgb, 0, 3);
		return FALSE;
	}
	memcpy(rgb, self->horizon, 3);
	return TRUE;
}

gboolean
lf_sky_get_zenith_color(
	LfSky  *self,
	guint8 *rgb
){
	g_return_val_if_fail(LF_IS_SKY(self), FALSE);
	g_return_val_if_fail(rgb != NULL, FALSE);

	if (!self->loaded) {
		memset(rgb, 0, 3);
		return FALSE;
	}
	memcpy(rgb, self->zenith, 3);
	return TRUE;
}

/* --- GPU --- */

/* one half as a crisp, clamped texture */
static GrlTexture *
upload_half(
	LfSky *self,
	guint  half
){
	g_autoptr(GrlImage) image = NULL;
	GrlTexture *texture;

	image = grl_image_new_from_pixels((gint)self->width, (gint)self->height,
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
	                                  (const guint8 *)g_bytes_get_data(self->halves[half], NULL));
	if (image == NULL)
		return NULL;
	texture = grl_texture_new_from_image(image);
	if (texture == NULL)
		return NULL;
	/* MaterialReader.SkyFilterMode: point, like the rest of the art */
	grl_texture_set_filter(texture, GRL_TEXTURE_FILTER_POINT);
	grl_texture_set_wrap(texture, GRL_TEXTURE_WRAP_CLAMP);
	return texture;
}

gboolean
lf_sky_apply(
	LfSky      *self,
	LrgSkyDome *dome
){
	GrlColor horizon;
	GrlColor zenith;

	g_return_val_if_fail(LF_IS_SKY(self), FALSE);
	g_return_val_if_fail(LRG_IS_SKY_DOME(dome), FALSE);

	if (!self->loaded)
		return FALSE;

	/* 1. (re)upload changed pictures */
	if (self->dirty || self->textures[0] == NULL || self->textures[1] == NULL) {
		g_autoptr(GrlTexture) first = NULL;
		g_autoptr(GrlTexture) second = NULL;

		first = upload_half(self, 0);
		second = upload_half(self, 1);
		if (first == NULL || second == NULL)
			return FALSE;
		g_set_object(&self->textures[0], first);
		g_set_object(&self->textures[1], second);
		self->dirty = FALSE;
	}

	/* 2. the band: half 0 from north (-Z) clockwise through east to
	 * south, its bottom row on the horizon */
	lrg_sky_dome_set_band_halves(dome, self->textures[0], self->textures[1]);
	lrg_sky_dome_set_band_heading(dome, 0.0f);
	lrg_sky_dome_set_band_range(dome, 0.0f, LF_SKY_BAND_TOP_DEGREES);
	lrg_sky_dome_set_band_tint(dome, NULL);

	/* 3. the gradient around it: the clear colour below the picture
	 * (DaggerfallSky clears the camera with it), the top row above */
	horizon.r = self->horizon[0];
	horizon.g = self->horizon[1];
	horizon.b = self->horizon[2];
	horizon.a = 255;
	zenith.r = self->zenith[0];
	zenith.g = self->zenith[1];
	zenith.b = self->zenith[2];
	zenith.a = 255;
	lrg_sky_dome_set_horizon_color(dome, &horizon);
	lrg_sky_dome_set_ground_color(dome, &horizon);
	lrg_sky_dome_set_zenith_color(dome, &zenith);

	/* 4. the painted frames carry the sun; DaggerfallSky draws no disc */
	lrg_sky_dome_set_sun_size(dome, 0.0f);
	return TRUE;
}

void
lf_sky_release_gpu(LfSky *self)
{
	g_return_if_fail(LF_IS_SKY(self));

	g_clear_object(&self->textures[0]);
	g_clear_object(&self->textures[1]);
	self->dirty = TRUE;
}

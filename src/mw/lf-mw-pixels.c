/*
 * lf-mw-pixels.c - textures embedded in NIF files (NiPixelData)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"
#include "mw/lf-mw-pixels-private.h"

#include <libregnum.h>
#include <string.h>

/* the shift and the width (in bits) of the run of ones in @mask */
static void
mask_shift(
	guint32  mask,
	guint   *shift,
	guint   *bits
){
	guint s;
	guint n;

	*shift = 0;
	*bits = 0;
	if (mask == 0)
		return;
	s = 0;
	while (((mask >> s) & 1u) == 0)
		s++;
	n = 0;
	while (s + n < 32 && ((mask >> (s + n)) & 1u) != 0)
		n++;
	*shift = s;
	*bits = n;
}

static guint8
channel(
	guint32 v,
	guint   shift,
	guint   bits
){
	guint32 max;

	if (bits == 0)
		return 255;
	max = bits >= 32 ? 0xffffffffu : (1u << bits) - 1u;
	return (guint8)(((v >> shift) & max) * 255u / max);
}

/* DXT data wrapped in a DDS header, decoded by libregnum */
static GrlImage *
decode_dxt(
	const LfMwPixelData *px,
	const gchar    *fourcc,
	GError        **error
){
	g_autoptr(GByteArray) dds = NULL;
	g_autoptr(LrgDdsImage) image = NULL;
	g_autoptr(GError) local = NULL;
	guint8 header[128];
	GrlImage *out;
	gsize size;
	const guint8 *data;

	data = (const guint8 *)g_bytes_get_data(px->data, &size);
	memset(header, 0, sizeof(header));
	memcpy(header, "DDS ", 4);
	header[4] = 124;                                  /* size */
	header[8] = 0x07; header[9] = 0x10;               /* caps, height, width, pixel format */
	header[12] = (guint8)(px->height & 0xff); header[13] = (guint8)(px->height >> 8);
	header[16] = (guint8)(px->width & 0xff); header[17] = (guint8)(px->width >> 8);
	header[28] = 1;                                   /* mip count */
	header[76] = 32;                                  /* pixel format size */
	header[80] = 4;                                   /* FOURCC */
	memcpy(header + 84, fourcc, 4);
	header[108] = 0x00; header[109] = 0x10;           /* caps: texture */
	dds = g_byte_array_sized_new((guint)(128 + size));
	g_byte_array_append(dds, header, 128);
	g_byte_array_append(dds, data, (guint)size);
	{
		g_autoptr(GBytes) bytes = g_byte_array_free_to_bytes(g_steal_pointer(&dds));

		image = lrg_dds_image_new_from_bytes(bytes, &local);
	}
	if (image == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "embedded %s texture: %s", fourcc,
		            local->message);
		return NULL;
	}
	out = lrg_dds_image_to_image(image, 0, &local);
	if (out == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "embedded %s texture: %s", fourcc,
		            local->message);
	return out;
}

GrlImage *
lf_mw_pixels_decode(
	const LfMwPixelData *pixels,
	GError             **error
){
	const guint8 *data;
	gsize size;
	guint width;
	guint height;
	gsize n;
	gsize i;
	guint8 *rgba;
	GrlImage *image;

	g_return_val_if_fail(pixels != NULL, NULL);

	width = pixels->width;
	height = pixels->height;
	if (pixels->data == NULL || width == 0 || height == 0 || width > 8192 || height > 8192) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "NiPixelData %u x %u without pixels", width, height);
		return NULL;
	}
	if (pixels->format >= 4 && pixels->format <= 6) {
		static const gchar *const fourcc[] = { "DXT1", "DXT3", "DXT5" };

		return decode_dxt(pixels, fourcc[pixels->format - 4], error);
	}
	if (pixels->format > 3) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "NiPixelData format %u",
		            pixels->format);
		return NULL;
	}

	data = (const guint8 *)g_bytes_get_data(pixels->data, &size);
	n = (gsize)width * height;
	rgba = g_new0(guint8, n * 4);

	if (pixels->format >= 2) {
		const guint8 *colors;
		gsize n_colors;

		/* 8-bit indices into the palette */
		if (pixels->palette == NULL || size < n) {
			g_free(rgba);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "a palettised NiPixelData needs its palette and %" G_GSIZE_FORMAT " bytes", n);
			return NULL;
		}
		colors = (const guint8 *)g_bytes_get_data(pixels->palette, &n_colors);
		n_colors /= 4;
		for (i = 0; i < n; i++) {
			guint index = data[i];

			if (index >= n_colors) {
				g_free(rgba);
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "a pixel names palette colour %u of %" G_GSIZE_FORMAT, index, n_colors);
				return NULL;
			}
			memcpy(rgba + i * 4, colors + (gsize)index * 4, 4);
			if (pixels->format == 2)
				rgba[i * 4 + 3] = 255;
		}
	} else {
		guint bytes;
		guint shifts[4];
		guint bits[4];
		guint k;

		bytes = pixels->bpp / 8;
		if (bytes < 2 || bytes > 4 || size < n * bytes) {
			g_free(rgba);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "NiPixelData with %u bits a pixel and %" G_GSIZE_FORMAT " bytes",
			            pixels->bpp, size);
			return NULL;
		}
		for (k = 0; k < 4; k++)
			mask_shift(pixels->masks[k], &shifts[k], &bits[k]);
		for (i = 0; i < n; i++) {
			guint32 v;

			v = 0;
			for (k = 0; k < bytes; k++)
				v |= (guint32)data[i * bytes + k] << (8 * k);
			if (pixels->masks[0] == 0 && pixels->masks[1] == 0 && pixels->masks[2] == 0) {
				/* no masks: bytes in order R, G, B, A */
				rgba[i * 4 + 0] = data[i * bytes];
				rgba[i * 4 + 1] = bytes > 1 ? data[i * bytes + 1] : 0;
				rgba[i * 4 + 2] = bytes > 2 ? data[i * bytes + 2] : 0;
				rgba[i * 4 + 3] = bytes > 3 ? data[i * bytes + 3] : 255;
			} else {
				rgba[i * 4 + 0] = channel(v, shifts[0], bits[0]);
				rgba[i * 4 + 1] = channel(v, shifts[1], bits[1]);
				rgba[i * 4 + 2] = channel(v, shifts[2], bits[2]);
				rgba[i * 4 + 3] = (pixels->format == 1 && bits[3] > 0) ? channel(v, shifts[3], bits[3])
				                                                          : 255;
			}
		}
	}

	/* the rows stay as stored: the same orientation as a DDS file's, which the
	 * meshes' UVs already expect */
	image = grl_image_new_from_pixels((gint)width, (gint)height,
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, rgba);
	g_free(rgba);
	if (image == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the embedded texture cannot be created");
	return image;
}

/* --- the embedded registry --- */

static GMutex       embedded_lock;
static GHashTable  *embedded = NULL;
static guint        embedded_serial = 0;

gchar *
lf_mw_embedded_register(GrlImage *image)
{
	gchar *name;

	g_return_val_if_fail(GRL_IS_IMAGE(image), NULL);

	g_mutex_lock(&embedded_lock);
	if (embedded == NULL)
		embedded = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	embedded_serial++;
	name = g_strdup_printf("nif-embedded/%u", embedded_serial);
	g_hash_table_insert(embedded, g_strdup(name), g_object_ref(image));
	g_mutex_unlock(&embedded_lock);
	return name;
}

GrlImage *
lf_mw_embedded_lookup(const gchar *name)
{
	GrlImage *image;

	g_return_val_if_fail(name != NULL, NULL);

	g_mutex_lock(&embedded_lock);
	image = embedded != NULL ? (GrlImage *)g_hash_table_lookup(embedded, name) : NULL;
	g_mutex_unlock(&embedded_lock);
	return image;
}

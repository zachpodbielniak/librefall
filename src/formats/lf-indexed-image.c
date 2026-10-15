/*
 * lf-indexed-image.c - palette-indexed 8-bit image
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"

struct _LfIndexedImage {
	gint     ref_count;
	guint    width;
	guint    height;
	GBytes  *pixels;
};

G_DEFINE_BOXED_TYPE(LfIndexedImage, lf_indexed_image,
                    lf_indexed_image_ref, lf_indexed_image_unref)

LfIndexedImage *
lf_indexed_image_new(
	guint   width,
	guint   height,
	GBytes *pixels
){
	LfIndexedImage *self;

	g_return_val_if_fail(pixels != NULL, NULL);

	if (width == 0 || height == 0 ||
	    g_bytes_get_size(pixels) != (gsize)width * (gsize)height)
		return NULL;

	self = g_new0(LfIndexedImage, 1);
	self->ref_count = 1;
	self->width = width;
	self->height = height;
	self->pixels = g_bytes_ref(pixels);
	return self;
}

LfIndexedImage *
lf_indexed_image_ref(LfIndexedImage *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_indexed_image_unref(LfIndexedImage *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_bytes_unref(self->pixels);
	g_free(self);
}

guint
lf_indexed_image_get_width(LfIndexedImage *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->width;
}

guint
lf_indexed_image_get_height(LfIndexedImage *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->height;
}

GBytes *
lf_indexed_image_get_pixels(LfIndexedImage *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->pixels;
}

GBytes *
lf_indexed_image_to_rgba(
	LfIndexedImage *self,
	LfPalette      *palette,
	gint            transparent_index
){
	const guint8 *src;
	const guint8 *rgb;
	guint8 *dst;
	gsize count;
	gsize i;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(palette != NULL, NULL);

	src = (const guint8 *)g_bytes_get_data(self->pixels, &count);
	rgb = lf_palette_get_data(palette);
	dst = (guint8 *)g_malloc(count * 4);

	for (i = 0; i < count; i++) {
		guint8 index;

		index = src[i];
		dst[i * 4 + 0] = rgb[index * 3 + 0];
		dst[i * 4 + 1] = rgb[index * 3 + 1];
		dst[i * 4 + 2] = rgb[index * 3 + 2];
		dst[i * 4 + 3] = ((gint)index == transparent_index) ? 0 : 255;
	}

	return g_bytes_new_take(dst, count * 4);
}

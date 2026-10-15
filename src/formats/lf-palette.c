/*
 * lf-palette.c - 256-colour Daggerfall palette
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/DFPalette.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 */

#include "librefall.h"

#include <string.h>

#define PALETTE_BYTES      (768)
#define COL_HEADER_BYTES   (8)

struct _LfPalette {
	gint    ref_count;
	guint8  rgb[PALETTE_BYTES];
};

G_DEFINE_BOXED_TYPE(LfPalette, lf_palette, lf_palette_ref, lf_palette_unref)

static LfPalette *
palette_alloc(void)
{
	LfPalette *self;

	self = g_new0(LfPalette, 1);
	self->ref_count = 1;
	return self;
}

LfPalette *
lf_palette_new_from_bytes(
	GBytes  *bytes,
	guint    scale,
	GError **error
){
	const guint8 *data;
	gsize length;
	gsize header;
	LfPalette *self;
	guint i;

	g_return_val_if_fail(bytes != NULL, NULL);

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	if (length == PALETTE_BYTES)
		header = 0;
	else if (length == PALETTE_BYTES + COL_HEADER_BYTES)
		header = COL_HEADER_BYTES;
	else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "palette must be 768 (PAL) or 776 (COL) bytes, got %" G_GSIZE_FORMAT,
		            length);
		return NULL;
	}

	self = palette_alloc();
	memcpy(self->rgb, data + header, PALETTE_BYTES);

	/* DFU multiplies with byte wrap-around; 6-bit data never wraps */
	if (scale > 1) {
		for (i = 0; i < PALETTE_BYTES; i++)
			self->rgb[i] = (guint8)(self->rgb[i] * scale);
	}
	return self;
}

LfPalette *
lf_palette_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autofree gchar *contents = NULL;
	g_autofree gchar *base = NULL;
	g_autoptr(GBytes) bytes = NULL;
	gsize length;

	g_return_val_if_fail(path != NULL, NULL);

	if (!g_file_get_contents(path, &contents, &length, error))
		return NULL;

	base = g_path_get_basename(path);
	bytes = g_bytes_new_take(g_steal_pointer(&contents), length);
	return lf_palette_new_from_bytes(bytes,
	                                 g_ascii_strcasecmp(base, "MAP.PAL") == 0 ? 4 : 1,
	                                 error);
}

LfPalette *
lf_palette_new_grayscale(void)
{
	LfPalette *self;
	guint i;

	self = palette_alloc();
	for (i = 0; i < 256; i++) {
		self->rgb[i * 3 + 0] = (guint8)i;
		self->rgb[i * 3 + 1] = (guint8)i;
		self->rgb[i * 3 + 2] = (guint8)i;
	}
	return self;
}

LfPalette *
lf_palette_ref(LfPalette *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_palette_unref(LfPalette *self)
{
	g_return_if_fail(self != NULL);
	if (g_atomic_int_dec_and_test(&self->ref_count))
		g_free(self);
}

void
lf_palette_get_color(
	LfPalette *self,
	guint8     index,
	guint8    *r,
	guint8    *g,
	guint8    *b
){
	g_return_if_fail(self != NULL);

	if (r != NULL)
		*r = self->rgb[index * 3 + 0];
	if (g != NULL)
		*g = self->rgb[index * 3 + 1];
	if (b != NULL)
		*b = self->rgb[index * 3 + 2];
}

const guint8 *
lf_palette_get_data(LfPalette *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->rgb;
}

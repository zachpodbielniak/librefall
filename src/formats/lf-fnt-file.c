/*
 * lf-fnt-file.c - Daggerfall FONT000?.FNT reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/FntFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * File layout:
 *   0   u16 fixed width, u16 fixed height
 *   4   240 glyph entries: u16 data offset (from file start), u16 width
 *   ... 32 bytes of bitmap per glyph at its offset: 16 rows, each a
 *       little-endian u16 whose most significant bit is the leftmost
 *       pixel (DFU: left half = byte 2y+1, right half = byte 2y)
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

typedef struct {
	guint16 offset;
	guint16 width;
} FntGlyph;

struct _LfFntFile {
	GObject   parent_instance;

	GBytes   *bytes;
	guint16   fixed_width;
	guint16   fixed_height;
	FntGlyph  glyphs[LF_FNT_GLYPH_COUNT];
};

G_DEFINE_FINAL_TYPE(LfFntFile, lf_fnt_file, G_TYPE_OBJECT)

static void
lf_fnt_file_finalize(GObject *object)
{
	LfFntFile *self;

	self = LF_FNT_FILE(object);
	g_clear_pointer(&self->bytes, g_bytes_unref);

	G_OBJECT_CLASS(lf_fnt_file_parent_class)->finalize(object);
}

static void
lf_fnt_file_class_init(LfFntFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_fnt_file_finalize;
}

static void
lf_fnt_file_init(LfFntFile *self)
{
	(void)self;
}

/*
 * parse:
 * Reads the header and glyph table.  DFU reads each glyph's 32 bytes
 * eagerly with a short read at the end of the file (and then indexes
 * past it when drawing); here every glyph's data must lie in the file.
 */
static gboolean
parse(
	LfFntFile  *self,
	GError    **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	guint i;

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	lf_bin_reader_init(&r, data, length);

	self->fixed_width = lf_bin_reader_u16(&r);
	self->fixed_height = lf_bin_reader_u16(&r);
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++) {
		self->glyphs[i].offset = lf_bin_reader_u16(&r);
		self->glyphs[i].width = lf_bin_reader_u16(&r);
	}
	if (!lf_bin_reader_check(&r, "FNT glyph table", error))
		return FALSE;

	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++) {
		if ((gsize)self->glyphs[i].offset + LF_FNT_GLYPH_DATA_LENGTH > length) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "FNT glyph %u data at %u lies outside the file",
			            i, self->glyphs[i].offset);
			return FALSE;
		}
	}
	return TRUE;
}

LfFntFile *
lf_fnt_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfFntFile) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfFntFile *)g_object_new(LF_TYPE_FNT_FILE, NULL);
	self->bytes = g_bytes_ref(bytes);
	if (!parse(self, error))
		return NULL;
	return (LfFntFile *)g_steal_pointer(&self);
}

LfFntFile *
lf_fnt_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;

	g_return_val_if_fail(path != NULL, NULL);

	mapped = g_mapped_file_new(path, FALSE, error);
	if (mapped == NULL)
		return NULL;
	bytes = g_mapped_file_get_bytes(mapped);
	return lf_fnt_file_new_from_bytes(bytes, error);
}

guint
lf_fnt_file_get_fixed_width(LfFntFile *self)
{
	g_return_val_if_fail(LF_IS_FNT_FILE(self), 0);
	return self->fixed_width;
}

guint
lf_fnt_file_get_fixed_height(LfFntFile *self)
{
	g_return_val_if_fail(LF_IS_FNT_FILE(self), 0);
	return self->fixed_height;
}

gint
lf_fnt_file_get_glyph_width(
	LfFntFile *self,
	guint      index
){
	g_return_val_if_fail(LF_IS_FNT_FILE(self), -1);
	if (index >= LF_FNT_GLYPH_COUNT)
		return -1;
	return self->glyphs[index].width;
}

GBytes *
lf_fnt_file_get_glyph_data(
	LfFntFile *self,
	guint      index
){
	g_return_val_if_fail(LF_IS_FNT_FILE(self), NULL);
	if (index >= LF_FNT_GLYPH_COUNT)
		return NULL;
	return g_bytes_new_from_bytes(self->bytes, self->glyphs[index].offset,
	                              LF_FNT_GLYPH_DATA_LENGTH);
}

guint16
lf_fnt_file_get_glyph_row(
	LfFntFile *self,
	guint      index,
	guint      row
){
	const guint8 *data;
	const guint8 *glyph;

	g_return_val_if_fail(LF_IS_FNT_FILE(self), 0);
	if (index >= LF_FNT_GLYPH_COUNT || row >= LF_FNT_GLYPH_DIMENSION)
		return 0;

	data = (const guint8 *)g_bytes_get_data(self->bytes, NULL);
	glyph = data + self->glyphs[index].offset;
	return (guint16)((guint16)glyph[row * 2] | ((guint16)glyph[row * 2 + 1] << 8));
}

LfIndexedImage *
lf_fnt_file_get_glyph_image(
	LfFntFile  *self,
	guint       index,
	guint8      color_index,
	GError    **error
){
	guint8 *pixels;
	g_autoptr(GBytes) bytes = NULL;
	guint y;

	g_return_val_if_fail(LF_IS_FNT_FILE(self), NULL);

	if (index >= LF_FNT_GLYPH_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "FNT has no glyph %u", index);
		return NULL;
	}

	/* DFU's GetGlyphPixels(): each row expands most significant bit first */
	pixels = (guint8 *)g_malloc0(LF_FNT_GLYPH_DIMENSION * LF_FNT_GLYPH_DIMENSION);
	for (y = 0; y < LF_FNT_GLYPH_DIMENSION; y++) {
		guint16 mask;
		guint x;

		mask = lf_fnt_file_get_glyph_row(self, index, y);
		for (x = 0; x < LF_FNT_GLYPH_DIMENSION; x++) {
			if (mask & (guint16)(0x8000u >> x))
				pixels[y * LF_FNT_GLYPH_DIMENSION + x] = color_index;
		}
	}

	bytes = g_bytes_new_take(pixels, LF_FNT_GLYPH_DIMENSION * LF_FNT_GLYPH_DIMENSION);
	return lf_indexed_image_new(LF_FNT_GLYPH_DIMENSION, LF_FNT_GLYPH_DIMENSION, bytes);
}

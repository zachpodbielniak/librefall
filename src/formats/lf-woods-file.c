/*
 * lf-woods-file.c - WOODS.WLD world height map reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/WoodsFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

#define WOODS_HEADER_SIZE      (144)  /* 8 fields + 28 null uint32 */
#define WOODS_PIXEL_DATA_SIZE  (47)   /* 22-byte prefix + 5 x 5 samples */
#define WOODS_LARGE_MAP_OFFSET (22)
#define WOODS_LARGE_MAP_COUNT  (LF_WOODS_LARGE_MAP_DIM * LF_WOODS_LARGE_MAP_DIM)

/* GetLargeHeightMapValuesRange keeps samples 1..3 of each axis */
#define LARGE_RANGE_OFFSET (1)
#define LARGE_RANGE_LEN    (3)

struct _LfWoodsFile {
	GObject       parent_instance;

	GBytes       *bytes;         /* the whole file, kept for pixel records */
	guint         width;
	guint         height;
	gsize         offsets_pos;   /* start of the pixel offset table */
	guint8       *height_map;    /* width * height, owned copy */
};

G_DEFINE_FINAL_TYPE(LfWoodsFile, lf_woods_file, G_TYPE_OBJECT)

static void
lf_woods_file_finalize(GObject *object)
{
	LfWoodsFile *self;

	self = LF_WOODS_FILE(object);
	g_clear_pointer(&self->bytes, g_bytes_unref);
	g_free(self->height_map);

	G_OBJECT_CLASS(lf_woods_file_parent_class)->finalize(object);
}

static void
lf_woods_file_class_init(LfWoodsFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_woods_file_finalize;
}

static void
lf_woods_file_init(LfWoodsFile *self)
{
	(void)self;
}

/*
 * parse:
 * Reads the header, validates every pixel record offset and copies the
 * height map.  Daggerfall Unity requires width * height == 1000 * 500;
 * this reader takes the dimensions from the header (any non-zero size
 * whose tables fit the file) so tests can use tiny worlds.  DFU never
 * checks the pixel offsets and its height map read silently comes up
 * short on a truncated file; both are rejected here instead.
 */
static gboolean
parse(
	LfWoodsFile  *self,
	GError      **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	guint32 width;
	guint32 height;
	guint32 height_map_offset;
	guint64 count;
	guint64 i;

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	lf_bin_reader_init(&r, data, length);

	/* header: offset size, width, height, null, data section 1 offset,
	 * unknown, unknown, height map offset, 28 nulls */
	(void)lf_bin_reader_u32(&r);
	width = lf_bin_reader_u32(&r);
	height = lf_bin_reader_u32(&r);
	lf_bin_reader_skip(&r, 4 * 4);
	height_map_offset = lf_bin_reader_u32(&r);
	lf_bin_reader_skip(&r, 28 * 4);
	if (!lf_bin_reader_check(&r, "WOODS.WLD header", error))
		return FALSE;

	if (width == 0 || height == 0 || width > G_MAXINT || height > G_MAXINT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "WOODS.WLD: invalid map size %u x %u", width, height);
		return FALSE;
	}

	/* offset table directly after the header */
	count = (guint64)width * (guint64)height;
	if (count * 4 > (guint64)(length - WOODS_HEADER_SIZE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "WOODS.WLD: offset table for %u x %u pixels is truncated",
		            width, height);
		return FALSE;
	}
	self->offsets_pos = WOODS_HEADER_SIZE;

	/* every pixel record must lie inside the file */
	for (i = 0; i < count; i++) {
		guint32 offset;

		offset = lf_bin_reader_u32(&r);
		if ((guint64)offset + WOODS_PIXEL_DATA_SIZE > (guint64)length) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "WOODS.WLD: pixel %" G_GUINT64_FORMAT " record offset %u is out of range",
			            i, offset);
			return FALSE;
		}
	}

	if ((guint64)height_map_offset + count > (guint64)length) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "WOODS.WLD: height map at %u is truncated", height_map_offset);
		return FALSE;
	}

	self->width = width;
	self->height = height;
	self->height_map = (guint8 *)g_memdup2(data + height_map_offset, (gsize)count);
	return TRUE;
}

LfWoodsFile *
lf_woods_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfWoodsFile) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfWoodsFile *)g_object_new(LF_TYPE_WOODS_FILE, NULL);
	self->bytes = g_bytes_ref(bytes);
	if (!parse(self, error))
		return NULL;
	return (LfWoodsFile *)g_steal_pointer(&self);
}

LfWoodsFile *
lf_woods_file_new_from_file(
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
	return lf_woods_file_new_from_bytes(bytes, error);
}

guint
lf_woods_file_get_width(LfWoodsFile *self)
{
	g_return_val_if_fail(LF_IS_WOODS_FILE(self), 0);
	return self->width;
}

guint
lf_woods_file_get_height(LfWoodsFile *self)
{
	g_return_val_if_fail(LF_IS_WOODS_FILE(self), 0);
	return self->height;
}

/*
 * clamp_pixel:
 * DFU's clamp: negative goes to 0, anything at or past the last
 * column/row goes to the last one.
 */
static gsize
clamp_pixel(
	LfWoodsFile *self,
	gint         x,
	gint         y
){
	if (x < 0)
		x = 0;
	if ((guint)x >= self->width - 1)
		x = (gint)self->width - 1;
	if (y < 0)
		y = 0;
	if ((guint)y >= self->height - 1)
		y = (gint)self->height - 1;
	return (gsize)y * self->width + (gsize)x;
}

guint8
lf_woods_file_get_height_value(
	LfWoodsFile *self,
	gint         map_pixel_x,
	gint         map_pixel_y
){
	g_return_val_if_fail(LF_IS_WOODS_FILE(self), 0);
	return self->height_map[clamp_pixel(self, map_pixel_x, map_pixel_y)];
}

gboolean
lf_woods_file_set_height_value(
	LfWoodsFile *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	guint8       value
){
	g_return_val_if_fail(LF_IS_WOODS_FILE(self), FALSE);

	if (map_pixel_x < 0 || (guint)map_pixel_x >= self->width ||
	    map_pixel_y < 0 || (guint)map_pixel_y >= self->height)
		return FALSE;
	self->height_map[(gsize)map_pixel_y * self->width + (gsize)map_pixel_x] = value;
	return TRUE;
}

const guint8 *
lf_woods_file_get_height_map(
	LfWoodsFile *self,
	gsize       *n_bytes
){
	g_return_val_if_fail(LF_IS_WOODS_FILE(self), NULL);

	if (n_bytes != NULL)
		*n_bytes = (gsize)self->width * self->height;
	return self->height_map;
}

guint8 *
lf_woods_file_get_height_map_range(
	LfWoodsFile *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	guint        dim,
	gsize       *n_bytes
){
	guint8 *out;
	guint x;
	guint y;

	g_return_val_if_fail(LF_IS_WOODS_FILE(self), NULL);

	out = g_new0(guint8, MAX((gsize)dim * dim, 1));
	for (y = 0; y < dim; y++) {
		for (x = 0; x < dim; x++) {
			out[x + y * dim] = lf_woods_file_get_height_value(self,
			        map_pixel_x + (gint)x, map_pixel_y + (gint)y);
		}
	}
	if (n_bytes != NULL)
		*n_bytes = (gsize)dim * dim;
	return out;
}

/* the validated record of a clamped pixel */
static const guint8 *
pixel_record(
	LfWoodsFile *self,
	gint         x,
	gint         y
){
	const guint8 *data;
	const guint8 *p;
	gsize index;
	guint32 offset;

	data = (const guint8 *)g_bytes_get_data(self->bytes, NULL);
	index = clamp_pixel(self, x, y);
	p = data + self->offsets_pos + index * 4;
	offset = (guint32)p[0] | ((guint32)p[1] << 8) | ((guint32)p[2] << 16) |
	         ((guint32)p[3] << 24);
	return data + offset;
}

void
lf_woods_file_get_pixel_data(
	LfWoodsFile      *self,
	gint              map_pixel_x,
	gint              map_pixel_y,
	LfWoodsPixelData *out_data
){
	LfBinReader r;
	const guint8 *rec;
	guint i;

	g_return_if_fail(LF_IS_WOODS_FILE(self));
	g_return_if_fail(out_data != NULL);

	/* parse() guaranteed WOODS_PIXEL_DATA_SIZE bytes at the offset */
	rec = pixel_record(self, map_pixel_x, map_pixel_y);
	lf_bin_reader_init(&r, rec, WOODS_PIXEL_DATA_SIZE);
	out_data->unknown1 = lf_bin_reader_u16(&r);
	out_data->null_value1 = lf_bin_reader_u32(&r);
	out_data->file_index = lf_bin_reader_u16(&r);
	out_data->climate = lf_bin_reader_u8(&r);
	out_data->climate_noise = lf_bin_reader_u8(&r);
	for (i = 0; i < 3; i++)
		out_data->null_value2[i] = lf_bin_reader_u32(&r);
	memcpy(out_data->elevation_noise, rec + WOODS_LARGE_MAP_OFFSET, WOODS_LARGE_MAP_COUNT);
}

void
lf_woods_file_get_large_map_data(
	LfWoodsFile *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	guint8      *out_samples
){
	g_return_if_fail(LF_IS_WOODS_FILE(self));
	g_return_if_fail(out_samples != NULL);

	memcpy(out_samples,
	       pixel_record(self, map_pixel_x, map_pixel_y) + WOODS_LARGE_MAP_OFFSET,
	       WOODS_LARGE_MAP_COUNT);
}

guint8 *
lf_woods_file_get_large_height_map_range(
	LfWoodsFile *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	guint        dim,
	gsize       *n_bytes
){
	guint8 src[WOODS_LARGE_MAP_COUNT];
	guint8 *out;
	gsize side;
	guint x;
	guint y;
	guint ix;
	guint iy;

	g_return_val_if_fail(LF_IS_WOODS_FILE(self), NULL);

	side = (gsize)dim * LARGE_RANGE_LEN;
	out = g_new0(guint8, MAX(side * side, 1));
	for (y = 0; y < dim; y++) {
		for (x = 0; x < dim; x++) {
			gsize start_x;
			gsize start_y;

			/* DFU walks source pixels with a DESCENDING map Y */
			lf_woods_file_get_large_map_data(self, map_pixel_x + (gint)x,
			                                 map_pixel_y - (gint)y, src);

			/* keep the inner 3 x 3; dst[ix - 1, iy - 1] = src[ix, 4 - iy] */
			start_x = (gsize)x * LARGE_RANGE_LEN;
			start_y = (gsize)y * LARGE_RANGE_LEN;
			for (iy = LARGE_RANGE_OFFSET; iy < LARGE_RANGE_OFFSET + LARGE_RANGE_LEN; iy++) {
				for (ix = LARGE_RANGE_OFFSET; ix < LARGE_RANGE_OFFSET + LARGE_RANGE_LEN; ix++) {
					out[(start_y + iy - LARGE_RANGE_OFFSET) * side +
					    (start_x + ix - LARGE_RANGE_OFFSET)] =
					        src[(4 - iy) * LF_WOODS_LARGE_MAP_DIM + ix];
				}
			}
		}
	}
	if (n_bytes != NULL)
		*n_bytes = side * side;
	return out;
}

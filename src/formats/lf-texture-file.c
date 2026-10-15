/*
 * lf-texture-file.c - Daggerfall TEXTURE.nnn reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/TextureFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * File layout:
 *   0   i16 record count, then a NUL-terminated description
 *   26  record headers, 20 bytes each: i16 type, i32 record offset,
 *       i16 type, i32 unknown, 8 bytes zero
 *   record (28 bytes): i16 offset x/y, i16 width/height, i16 compression,
 *       u32 size, u32 data offset, i16 normal, u16 frames, i16 unknown,
 *       i16 scale x/y; data follows at record + data offset
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

#define TEXTURE_RECORD_HEADERS_OFFSET  (26)
#define TEXTURE_RECORD_HEADER_SIZE     (20)
#define TEXTURE_UNCOMPRESSED_STRIDE    (256)
#define TEXTURE_MAX_DIMENSION          (4096)

#define COMPRESSION_UNCOMPRESSED (0x0000)
#define COMPRESSION_IMAGE_RLE    (0x0108)
#define COMPRESSION_RECORD_RLE   (0x1108)
#define ROW_IS_RLE               (0x8000)

typedef enum {
	SOLID_NONE,
	SOLID_A,    /* TEXTURE.000: index = record */
	SOLID_B     /* TEXTURE.001: index = 128 + record */
} SolidType;

typedef struct {
	gsize    position;
	gint16   offset_x;
	gint16   offset_y;
	gint16   width;
	gint16   height;
	guint16  compression;
	guint32  data_offset;
	guint16  frame_count;
	gint16   scale_x;
	gint16   scale_y;
} TextureRecord;

struct _LfTextureFile {
	GObject    parent_instance;

	gchar     *filename;
	gchar     *description;
	GBytes    *bytes;
	SolidType  solid;
	GArray    *records;   /* TextureRecord */
};

G_DEFINE_FINAL_TYPE(LfTextureFile, lf_texture_file, G_TYPE_OBJECT)

static void
lf_texture_file_finalize(GObject *object)
{
	LfTextureFile *self;

	self = LF_TEXTURE_FILE(object);
	g_free(self->filename);
	g_free(self->description);
	g_clear_pointer(&self->bytes, g_bytes_unref);
	g_clear_pointer(&self->records, g_array_unref);

	G_OBJECT_CLASS(lf_texture_file_parent_class)->finalize(object);
}

static void
lf_texture_file_class_init(LfTextureFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_texture_file_finalize;
}

static void
lf_texture_file_init(LfTextureFile *self)
{
	self->records = g_array_new(FALSE, TRUE, sizeof(TextureRecord));
}

gint
lf_texture_file_archive_from_name(const gchar *filename)
{
	g_autofree gchar *base = NULL;
	const gchar *digits;
	guint64 value;

	if (filename == NULL)
		return -1;

	base = g_path_get_basename(filename);
	if (g_ascii_strncasecmp(base, "TEXTURE.", 8) != 0)
		return -1;

	digits = base + 8;
	if (strlen(digits) != 3 ||
	    !g_ascii_string_to_unsigned(digits, 10, 0, 999, &value, NULL))
		return -1;
	return (gint)value;
}

gboolean
lf_texture_file_is_spectral_archive(gint archive)
{
	return archive == 273 || archive == 278 || archive == 473;
}

static gboolean
parse(
	LfTextureFile  *self,
	GError        **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	gint16 count;
	gint i;

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	lf_bin_reader_init(&r, data, length);

	count = lf_bin_reader_i16(&r);
	self->description = lf_bin_reader_fixed_string(&r, TEXTURE_RECORD_HEADERS_OFFSET - 2);
	g_strstrip(self->description);
	if (!lf_bin_reader_check(&r, self->filename, error))
		return FALSE;

	if (count < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: negative record count", self->filename);
		return FALSE;
	}

	for (i = 0; i < count; i++) {
		TextureRecord rec;
		LfBinReader rr;
		gint32 record_pos;

		/* record header: only the record's offset matters */
		lf_bin_reader_seek(&r, TEXTURE_RECORD_HEADERS_OFFSET +
		                       (gsize)i * TEXTURE_RECORD_HEADER_SIZE + 2);
		record_pos = lf_bin_reader_i32(&r);
		if (!lf_bin_reader_check(&r, self->filename, error))
			return FALSE;
		/* real data ships header-only archives (TEXTURE.215, .217: one
		 * record pointing at end of file); keep them as empty records
		 * that fail only when a frame is read */
		if ((gsize)record_pos == length) {
			memset(&rec, 0, sizeof(rec));
			rec.position = length;
			g_array_append_val(self->records, rec);
			continue;
		}
		if (record_pos < 0 || (gsize)record_pos > length) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: record %d offset %d out of range",
			            self->filename, i, record_pos);
			return FALSE;
		}

		lf_bin_reader_init(&rr, data, length);
		lf_bin_reader_seek(&rr, (gsize)record_pos);
		memset(&rec, 0, sizeof(rec));
		rec.position = (gsize)record_pos;
		rec.offset_x = lf_bin_reader_i16(&rr);
		rec.offset_y = lf_bin_reader_i16(&rr);
		rec.width = lf_bin_reader_i16(&rr);
		rec.height = lf_bin_reader_i16(&rr);
		rec.compression = lf_bin_reader_u16(&rr);
		(void)lf_bin_reader_u32(&rr);              /* record size */
		rec.data_offset = lf_bin_reader_u32(&rr);
		(void)lf_bin_reader_i16(&rr);              /* is normal */
		rec.frame_count = lf_bin_reader_u16(&rr);
		(void)lf_bin_reader_i16(&rr);              /* unknown */
		rec.scale_x = lf_bin_reader_i16(&rr);
		rec.scale_y = lf_bin_reader_i16(&rr);
		if (!lf_bin_reader_check(&rr, self->filename, error))
			return FALSE;

		if (self->solid != SOLID_NONE) {
			rec.width = LF_TEXTURE_SOLID_SIZE;
			rec.height = LF_TEXTURE_SOLID_SIZE;
			rec.frame_count = 1;
		}

		g_array_append_val(self->records, rec);
	}

	return TRUE;
}

LfTextureFile *
lf_texture_file_new_from_bytes(
	GBytes       *bytes,
	const gchar  *filename,
	GError      **error
){
	g_autoptr(LfTextureFile) self = NULL;
	gint archive;

	g_return_val_if_fail(bytes != NULL, NULL);
	g_return_val_if_fail(filename != NULL, NULL);

	self = (LfTextureFile *)g_object_new(LF_TYPE_TEXTURE_FILE, NULL);
	self->filename = g_path_get_basename(filename);
	self->bytes = g_bytes_ref(bytes);

	archive = lf_texture_file_archive_from_name(filename);
	self->solid = archive == 0 ? SOLID_A : archive == 1 ? SOLID_B : SOLID_NONE;

	if (!parse(self, error))
		return NULL;
	return (LfTextureFile *)g_steal_pointer(&self);
}

LfTextureFile *
lf_texture_file_new_from_file(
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
	return lf_texture_file_new_from_bytes(bytes, path, error);
}

const gchar *
lf_texture_file_get_description(LfTextureFile *self)
{
	g_return_val_if_fail(LF_IS_TEXTURE_FILE(self), NULL);
	return self->description;
}

guint
lf_texture_file_get_record_count(LfTextureFile *self)
{
	g_return_val_if_fail(LF_IS_TEXTURE_FILE(self), 0);
	return self->records->len;
}

static TextureRecord *
record_at(
	LfTextureFile *self,
	guint          record
){
	if (record >= self->records->len)
		return NULL;
	return &g_array_index(self->records, TextureRecord, record);
}

guint
lf_texture_file_get_frame_count(
	LfTextureFile *self,
	guint          record
){
	TextureRecord *rec;

	g_return_val_if_fail(LF_IS_TEXTURE_FILE(self), 0);
	rec = record_at(self, record);
	return rec != NULL ? rec->frame_count : 0;
}

gboolean
lf_texture_file_get_size(
	LfTextureFile *self,
	guint          record,
	guint         *width,
	guint         *height
){
	TextureRecord *rec;

	g_return_val_if_fail(LF_IS_TEXTURE_FILE(self), FALSE);
	rec = record_at(self, record);
	if (rec == NULL)
		return FALSE;
	if (width != NULL)
		*width = (guint)MAX(rec->width, 0);
	if (height != NULL)
		*height = (guint)MAX(rec->height, 0);
	return TRUE;
}

gboolean
lf_texture_file_get_offset(
	LfTextureFile *self,
	guint          record,
	gint          *x,
	gint          *y
){
	TextureRecord *rec;

	g_return_val_if_fail(LF_IS_TEXTURE_FILE(self), FALSE);
	rec = record_at(self, record);
	if (rec == NULL)
		return FALSE;
	if (x != NULL)
		*x = rec->offset_x;
	if (y != NULL)
		*y = rec->offset_y;
	return TRUE;
}

gboolean
lf_texture_file_get_scale(
	LfTextureFile *self,
	guint          record,
	gint          *x,
	gint          *y
){
	TextureRecord *rec;

	g_return_val_if_fail(LF_IS_TEXTURE_FILE(self), FALSE);
	rec = record_at(self, record);
	if (rec == NULL)
		return FALSE;
	if (x != NULL)
		*x = rec->scale_x;
	if (y != NULL)
		*y = rec->scale_y;
	return TRUE;
}

/* --- decoders --- */

static gboolean
invalid(
	LfTextureFile  *self,
	guint           record,
	guint           frame,
	const gchar    *why,
	GError        **error
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "%s record %u frame %u: %s", self->filename, record, frame, why);
	return FALSE;
}

static gboolean
check_dimensions(
	gint w,
	gint h
){
	return w > 0 && h > 0 && w <= TEXTURE_MAX_DIMENSION && h <= TEXTURE_MAX_DIMENSION;
}

/* single-frame uncompressed: rows padded to a 256-byte stride */
static guint8 *
decode_raw(
	LfTextureFile   *self,
	TextureRecord   *rec,
	guint            record,
	GError         **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	guint8 *out;
	gint y;

	if (rec->width > TEXTURE_UNCOMPRESSED_STRIDE) {
		invalid(self, record, 0, "uncompressed width exceeds 256", error);
		return NULL;
	}

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	lf_bin_reader_init(&r, data, length);
	out = (guint8 *)g_malloc((gsize)rec->width * (gsize)rec->height);

	for (y = 0; y < rec->height; y++) {
		const guint8 *row;

		lf_bin_reader_seek(&r, rec->position + rec->data_offset +
		                       (gsize)y * TEXTURE_UNCOMPRESSED_STRIDE);
		row = lf_bin_reader_bytes(&r, (gsize)rec->width);
		if (row == NULL) {
			g_free(out);
			invalid(self, record, 0, "pixel data truncated", error);
			return NULL;
		}
		memcpy(out + (gsize)y * (gsize)rec->width, row, (gsize)rec->width);
	}
	return out;
}

/*
 * multi-frame uncompressed: a frame offset table, then per frame its own
 * size and rows of (transparent run, opaque count, opaque pixels).
 */
static guint8 *
decode_frames(
	LfTextureFile   *self,
	TextureRecord   *rec,
	guint            record,
	guint            frame,
	guint           *out_w,
	guint           *out_h,
	GError         **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	gsize base;
	guint32 frame_offset;
	gint cx;
	gint cy;
	guint8 *out;
	gsize dst;
	gint y;

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	lf_bin_reader_init(&r, data, length);

	base = rec->position + rec->data_offset;
	lf_bin_reader_seek(&r, base + (gsize)frame * 4);
	frame_offset = lf_bin_reader_u32(&r);
	lf_bin_reader_seek(&r, base + frame_offset);
	cx = lf_bin_reader_i16(&r);
	cy = lf_bin_reader_i16(&r);
	if (!lf_bin_reader_ok(&r)) {
		invalid(self, record, frame, "frame header out of range", error);
		return NULL;
	}
	if (!check_dimensions(cx, cy)) {
		invalid(self, record, frame, "bad frame dimensions", error);
		return NULL;
	}

	out = (guint8 *)g_malloc0((gsize)cx * (gsize)cy);
	dst = 0;
	for (y = 0; y < cy; y++) {
		gint x;

		x = 0;
		while (x < cx) {
			guint8 skip;
			guint8 run;
			const guint8 *pixels;

			skip = lf_bin_reader_u8(&r);
			run = lf_bin_reader_u8(&r);
			if (!lf_bin_reader_ok(&r) || x + skip + run > cx || (skip == 0 && run == 0)) {
				g_free(out);
				invalid(self, record, frame, "corrupt run data", error);
				return NULL;
			}

			/* transparent pixels are already zero */
			x += skip;
			dst += skip;

			pixels = lf_bin_reader_bytes(&r, run);
			if (pixels == NULL) {
				g_free(out);
				invalid(self, record, frame, "pixel data truncated", error);
				return NULL;
			}
			memcpy(out + dst, pixels, run);
			x += run;
			dst += run;
		}
	}

	*out_w = (guint)cx;
	*out_h = (guint)cy;
	return out;
}

/* row-RLE: per-frame row headers point at raw or RLE row data */
static guint8 *
decode_rle(
	LfTextureFile   *self,
	TextureRecord   *rec,
	guint            record,
	guint            frame,
	GError         **error
){
	LfBinReader headers;
	LfBinReader row;
	const guint8 *data;
	gsize length;
	gsize width;
	guint8 *out;
	gint y;

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	width = (gsize)rec->width;
	lf_bin_reader_init(&headers, data, length);
	lf_bin_reader_init(&row, data, length);
	lf_bin_reader_seek(&headers, rec->position + rec->data_offset +
	                             (gsize)rec->height * (gsize)frame * 4);

	out = (guint8 *)g_malloc0(width * (gsize)rec->height);
	for (y = 0; y < rec->height; y++) {
		guint16 row_offset;
		guint16 encoding;
		guint8 *dst;

		row_offset = lf_bin_reader_u16(&headers);
		encoding = lf_bin_reader_u16(&headers);
		if (!lf_bin_reader_ok(&headers)) {
			g_free(out);
			invalid(self, record, frame, "row headers truncated", error);
			return NULL;
		}

		dst = out + (gsize)y * width;
		lf_bin_reader_seek(&row, rec->position + row_offset);

		if (encoding == ROW_IS_RLE) {
			guint16 row_width;
			gsize pos;

			row_width = lf_bin_reader_u16(&row);
			pos = 0;
			while (pos < row_width) {
				gint16 probe;

				probe = lf_bin_reader_i16(&row);
				if (!lf_bin_reader_ok(&row) || probe == 0) {
					g_free(out);
					invalid(self, record, frame, "corrupt RLE row", error);
					return NULL;
				}

				if (probe < 0) {
					gsize n;
					guint8 value;

					n = (gsize)(-(gint)probe);
					value = lf_bin_reader_u8(&row);
					if (pos + n > width) {
						g_free(out);
						invalid(self, record, frame, "RLE run overflows row", error);
						return NULL;
					}
					memset(dst + pos, value, n);
					pos += n;
				} else {
					const guint8 *literal;

					literal = lf_bin_reader_bytes(&row, (gsize)probe);
					if (literal == NULL || pos + (gsize)probe > width) {
						g_free(out);
						invalid(self, record, frame, "RLE literal overflows row", error);
						return NULL;
					}
					memcpy(dst + pos, literal, (gsize)probe);
					pos += (gsize)probe;
				}
			}
		} else {
			const guint8 *raw;

			raw = lf_bin_reader_bytes(&row, width);
			if (raw == NULL) {
				g_free(out);
				invalid(self, record, frame, "row data truncated", error);
				return NULL;
			}
			memcpy(dst, raw, width);
		}
	}
	return out;
}

LfIndexedImage *
lf_texture_file_get_frame(
	LfTextureFile  *self,
	guint           record,
	guint           frame,
	GError        **error
){
	TextureRecord *rec;
	guint8 *pixels;
	guint w;
	guint h;
	g_autoptr(GBytes) bytes = NULL;

	g_return_val_if_fail(LF_IS_TEXTURE_FILE(self), NULL);

	rec = record_at(self, record);
	if (rec == NULL || frame >= rec->frame_count) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s has no record %u frame %u", self->filename, record, frame);
		return NULL;
	}

	/* solid colour archives: a generated 32x32 swatch */
	if (self->solid != SOLID_NONE) {
		gsize n;

		n = (gsize)LF_TEXTURE_SOLID_SIZE * LF_TEXTURE_SOLID_SIZE;
		pixels = (guint8 *)g_malloc(n);
		memset(pixels, (gint)(self->solid == SOLID_A ? record : 128 + record) & 0xff, n);
		bytes = g_bytes_new_take(pixels, n);
		return lf_indexed_image_new(LF_TEXTURE_SOLID_SIZE, LF_TEXTURE_SOLID_SIZE, bytes);
	}

	if (!check_dimensions(rec->width, rec->height)) {
		invalid(self, record, frame, "bad record dimensions", error);
		return NULL;
	}

	w = (guint)rec->width;
	h = (guint)rec->height;

	switch (rec->compression) {
	case COMPRESSION_IMAGE_RLE:
	case COMPRESSION_RECORD_RLE:
		pixels = decode_rle(self, rec, record, frame, error);
		break;
	case COMPRESSION_UNCOMPRESSED:
	default:
		if (rec->frame_count == 1)
			pixels = decode_raw(self, rec, record, error);
		else
			pixels = decode_frames(self, rec, record, frame, &w, &h, error);
		break;
	}

	if (pixels == NULL)
		return NULL;

	bytes = g_bytes_new_take(pixels, (gsize)w * (gsize)h);
	return lf_indexed_image_new(w, h, bytes);
}

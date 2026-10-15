/*
 * lf-cif-rci-file.c - Daggerfall *.CIF / *.RCI reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/CifRciFile.cs and
 * BaseImageFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * Layouts (chosen from the file name):
 *   grid    (*.RCI, FACES.CIF): headerless width*height images back to
 *           back; the size comes from a per-name table and the count is
 *           file length / (width*height)
 *   images  (other *.CIF): a run of 12-byte IMG headers, each followed
 *           by its pixel data (raw, or RLE for compression 2)
 *   weapon  (names containing "WEAPO"): one IMG record (except in
 *           WEAPON09.CIF, the bow), then animation records:
 *             u16 width, u16 height, u16 last frame width,
 *             i16 x offset, i16 last frame y offset, i16 data length,
 *             u16 frame offsets[31], u16 total size
 *           frame n is RLE at record + offsets[n]; the next record
 *           starts at record + total size
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

#define IMG_HEADER_SIZE          (12)
#define WEAPON_HEADER_SIZE       (12 + LF_CIF_WEAPON_MAX_FRAMES * 2 + 2)
#define CIF_MAX_DIMENSION        (4096)
#define CIF_MAX_RECORDS          (64)     /* DFU's fixed record array */
#define COMPRESSION_UNCOMPRESSED (0x0000)
#define COMPRESSION_RLE          (0x0002)

G_DEFINE_ENUM_TYPE(LfCifRciLayout, lf_cif_rci_layout,
	G_DEFINE_ENUM_VALUE(LF_CIF_RCI_LAYOUT_IMAGES, "images"),
	G_DEFINE_ENUM_VALUE(LF_CIF_RCI_LAYOUT_GRID, "grid"),
	G_DEFINE_ENUM_VALUE(LF_CIF_RCI_LAYOUT_WEAPON, "weapon"))

G_DEFINE_ENUM_TYPE(LfCifRecordType, lf_cif_record_type,
	G_DEFINE_ENUM_VALUE(LF_CIF_RECORD_IMAGE, "image"),
	G_DEFINE_ENUM_VALUE(LF_CIF_RECORD_WEAPON_ANIM, "weapon-anim"))

typedef struct {
	LfCifRecordType type;

	/* image records */
	gint            offset_x;
	gint            offset_y;
	gint            width;
	gint            height;
	guint16         compression;
	guint16         pixel_length;
	gsize           data_pos;

	/* weapon animation records */
	gsize           anim_pos;
	guint16         anim_width;
	guint16         anim_height;
	guint16         last_frame_width;
	gint16          anim_x_offset;
	gint16          last_frame_y_offset;
	guint16         frame_offsets[LF_CIF_WEAPON_MAX_FRAMES];
	guint16         total_size;

	guint           frame_count;
} CifRecord;

struct _LfCifRciFile {
	GObject         parent_instance;

	gchar          *filename;
	GBytes         *bytes;
	LfCifRciLayout  layout;
	GArray         *records;   /* CifRecord */
};

G_DEFINE_FINAL_TYPE(LfCifRciFile, lf_cif_rci_file, G_TYPE_OBJECT)

static void
lf_cif_rci_file_finalize(GObject *object)
{
	LfCifRciFile *self;

	self = LF_CIF_RCI_FILE(object);
	g_free(self->filename);
	g_clear_pointer(&self->bytes, g_bytes_unref);
	g_clear_pointer(&self->records, g_array_unref);

	G_OBJECT_CLASS(lf_cif_rci_file_parent_class)->finalize(object);
}

static void
lf_cif_rci_file_class_init(LfCifRciFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_cif_rci_file_finalize;
}

static void
lf_cif_rci_file_init(LfCifRciFile *self)
{
	self->records = g_array_new(FALSE, TRUE, sizeof(CifRecord));
}

static gboolean
invalid(
	LfCifRciFile  *self,
	const gchar   *why,
	GError       **error
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", self->filename, why);
	return FALSE;
}

/* DFU's ReadRci() size table; FALSE for unknown names */
static gboolean
grid_size(
	const gchar *upper_name,
	gint        *width,
	gint        *height
){
	if (strcmp(upper_name, "FACES.CIF") == 0 ||
	    strcmp(upper_name, "CHLD00I0.RCI") == 0 ||
	    strcmp(upper_name, "TFAC00I0.RCI") == 0) {
		*width = 64;
		*height = 64;
	} else if (strcmp(upper_name, "BUTTONS.RCI") == 0) {
		*width = 32;
		*height = 16;
	} else if (strcmp(upper_name, "MPOP.RCI") == 0) {
		*width = 17;
		*height = 17;
	} else if (strcmp(upper_name, "NOTE.RCI") == 0) {
		*width = 44;
		*height = 9;
	} else if (strcmp(upper_name, "SPOP.RCI") == 0) {
		*width = 22;
		*height = 22;
	} else {
		return FALSE;
	}
	return TRUE;
}

static gboolean
add_record(
	LfCifRciFile  *self,
	CifRecord     *rec,
	GError       **error
){
	if (self->layout != LF_CIF_RCI_LAYOUT_GRID && self->records->len >= CIF_MAX_RECORDS)
		return invalid(self, "more than 64 records", error);
	g_array_append_val(self->records, *rec);
	return TRUE;
}

/*
 * read_image_record:
 * One 12-byte IMG header at *pos; *pos then moves past the pixel data
 * (possibly beyond the end of the file, which ends the record run).
 */
static gboolean
read_image_record(
	LfCifRciFile  *self,
	gsize         *pos,
	GError       **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	CifRecord rec;

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	lf_bin_reader_init(&r, data, length);
	lf_bin_reader_seek(&r, *pos);

	memset(&rec, 0, sizeof(rec));
	rec.type = LF_CIF_RECORD_IMAGE;
	rec.offset_x = lf_bin_reader_i16(&r);
	rec.offset_y = lf_bin_reader_i16(&r);
	rec.width = lf_bin_reader_i16(&r);
	rec.height = lf_bin_reader_i16(&r);
	rec.compression = lf_bin_reader_u16(&r);
	rec.pixel_length = lf_bin_reader_u16(&r);
	rec.frame_count = 1;
	if (!lf_bin_reader_check(&r, self->filename, error))
		return FALSE;

	rec.data_pos = *pos + IMG_HEADER_SIZE;
	*pos = rec.data_pos + rec.pixel_length;
	return add_record(self, &rec, error);
}

/*
 * read_weapon_record:
 * One animation header at *pos.  DFU advances by the file's own total
 * size, so a size smaller than the header would never make progress (or
 * overlap the next record); that is rejected.
 */
static gboolean
read_weapon_record(
	LfCifRciFile  *self,
	gsize         *pos,
	GError       **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	CifRecord rec;
	guint i;

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	lf_bin_reader_init(&r, data, length);
	lf_bin_reader_seek(&r, *pos);

	memset(&rec, 0, sizeof(rec));
	rec.type = LF_CIF_RECORD_WEAPON_ANIM;
	rec.anim_pos = *pos;
	rec.anim_width = lf_bin_reader_u16(&r);
	rec.anim_height = lf_bin_reader_u16(&r);
	rec.last_frame_width = lf_bin_reader_u16(&r);
	rec.anim_x_offset = lf_bin_reader_i16(&r);
	rec.last_frame_y_offset = lf_bin_reader_i16(&r);
	(void)lf_bin_reader_i16(&r);              /* data length */

	/* the frame count is the number of non-zero offsets */
	for (i = 0; i < LF_CIF_WEAPON_MAX_FRAMES; i++) {
		rec.frame_offsets[i] = lf_bin_reader_u16(&r);
		if (rec.frame_offsets[i] != 0)
			rec.frame_count++;
	}
	rec.total_size = lf_bin_reader_u16(&r);
	if (!lf_bin_reader_check(&r, self->filename, error))
		return FALSE;

	if (rec.total_size < WEAPON_HEADER_SIZE)
		return invalid(self, "weapon record size smaller than its header", error);

	rec.width = rec.anim_width;
	rec.height = rec.anim_height;
	*pos = rec.anim_pos + rec.total_size;
	return add_record(self, &rec, error);
}

static gboolean
parse(
	LfCifRciFile  *self,
	GError       **error
){
	g_autofree gchar *name = NULL;
	gsize length;
	gsize pos;

	length = g_bytes_get_size(self->bytes);
	name = g_ascii_strup(self->filename, -1);

	/* FACES.CIF is really an RCI file */
	if (g_str_has_suffix(name, ".RCI") || strcmp(name, "FACES.CIF") == 0) {
		gint w;
		gint h;
		gsize count;
		gsize i;

		self->layout = LF_CIF_RCI_LAYOUT_GRID;
		if (!grid_size(name, &w, &h))
			return TRUE;   /* DFU: unknown RCI loads with no records */

		count = length / ((gsize)w * (gsize)h);
		for (i = 0; i < count; i++) {
			CifRecord rec;

			memset(&rec, 0, sizeof(rec));
			rec.type = LF_CIF_RECORD_IMAGE;
			rec.width = w;
			rec.height = h;
			rec.compression = COMPRESSION_UNCOMPRESSED;
			rec.pixel_length = (guint16)(w * h);
			rec.data_pos = i * (gsize)w * (gsize)h;
			rec.frame_count = 1;
			g_array_append_val(self->records, rec);
		}
		return TRUE;
	}

	pos = 0;
	if (strstr(name, "WEAPO") != NULL) {
		self->layout = LF_CIF_RCI_LAYOUT_WEAPON;

		/* the "wielding" image; the bow has none */
		if (strcmp(name, "WEAPON09.CIF") != 0) {
			if (!read_image_record(self, &pos, error))
				return FALSE;
		}

		/* do/while as in DFU: at least one animation record */
		do {
			if (!read_weapon_record(self, &pos, error))
				return FALSE;
		} while (pos < length);
		return TRUE;
	}

	/* a contiguous run of single-frame IMG records, at least one */
	self->layout = LF_CIF_RCI_LAYOUT_IMAGES;
	do {
		if (!read_image_record(self, &pos, error))
			return FALSE;
	} while (pos < length);
	return TRUE;
}

LfCifRciFile *
lf_cif_rci_file_new_from_bytes(
	GBytes       *bytes,
	const gchar  *filename,
	GError      **error
){
	g_autoptr(LfCifRciFile) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);
	g_return_val_if_fail(filename != NULL, NULL);

	self = (LfCifRciFile *)g_object_new(LF_TYPE_CIF_RCI_FILE, NULL);
	self->filename = g_path_get_basename(filename);
	self->bytes = g_bytes_ref(bytes);
	if (!parse(self, error))
		return NULL;
	return (LfCifRciFile *)g_steal_pointer(&self);
}

LfCifRciFile *
lf_cif_rci_file_new_from_file(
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
	return lf_cif_rci_file_new_from_bytes(bytes, path, error);
}

const gchar *
lf_cif_rci_file_get_filename(LfCifRciFile *self)
{
	g_return_val_if_fail(LF_IS_CIF_RCI_FILE(self), NULL);
	return self->filename;
}

LfCifRciLayout
lf_cif_rci_file_get_layout(LfCifRciFile *self)
{
	g_return_val_if_fail(LF_IS_CIF_RCI_FILE(self), LF_CIF_RCI_LAYOUT_IMAGES);
	return self->layout;
}

guint
lf_cif_rci_file_get_record_count(LfCifRciFile *self)
{
	g_return_val_if_fail(LF_IS_CIF_RCI_FILE(self), 0);
	return self->records->len;
}

static CifRecord *
record_at(
	LfCifRciFile *self,
	guint         record
){
	if (record >= self->records->len)
		return NULL;
	return &g_array_index(self->records, CifRecord, record);
}

LfCifRecordType
lf_cif_rci_file_get_record_type(
	LfCifRciFile *self,
	guint         record
){
	CifRecord *rec;

	g_return_val_if_fail(LF_IS_CIF_RCI_FILE(self), LF_CIF_RECORD_IMAGE);
	rec = record_at(self, record);
	return rec != NULL ? rec->type : LF_CIF_RECORD_IMAGE;
}

guint
lf_cif_rci_file_get_frame_count(
	LfCifRciFile *self,
	guint         record
){
	CifRecord *rec;

	g_return_val_if_fail(LF_IS_CIF_RCI_FILE(self), 0);
	rec = record_at(self, record);
	return rec != NULL ? rec->frame_count : 0;
}

gboolean
lf_cif_rci_file_get_size(
	LfCifRciFile *self,
	guint         record,
	guint        *width,
	guint        *height
){
	CifRecord *rec;

	g_return_val_if_fail(LF_IS_CIF_RCI_FILE(self), FALSE);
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
lf_cif_rci_file_get_offset(
	LfCifRciFile *self,
	guint         record,
	gint         *x,
	gint         *y
){
	CifRecord *rec;

	g_return_val_if_fail(LF_IS_CIF_RCI_FILE(self), FALSE);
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
lf_cif_rci_file_get_weapon_info(
	LfCifRciFile *self,
	guint         record,
	guint        *last_frame_width,
	gint         *x_offset,
	gint         *last_frame_y_offset
){
	CifRecord *rec;

	g_return_val_if_fail(LF_IS_CIF_RCI_FILE(self), FALSE);
	rec = record_at(self, record);
	if (rec == NULL || rec->type != LF_CIF_RECORD_WEAPON_ANIM)
		return FALSE;
	if (last_frame_width != NULL)
		*last_frame_width = rec->last_frame_width;
	if (x_offset != NULL)
		*x_offset = rec->anim_x_offset;
	if (last_frame_y_offset != NULL)
		*last_frame_y_offset = rec->last_frame_y_offset;
	return TRUE;
}

/* --- decoders --- */

/*
 * decode_rle:
 * BaseImageFile.ReadRleData(): a code byte > 127 repeats the next byte
 * (code - 127) times, otherwise (code + 1) literal bytes follow.  Runs
 * past @out_length or the input fail instead of overflowing.
 */
static gboolean
decode_rle(
	LfBinReader *r,
	guint8      *out,
	gsize        out_length
){
	gsize pos;

	pos = 0;
	while (pos < out_length) {
		guint8 code;
		gsize run;

		code = lf_bin_reader_u8(r);
		if (!lf_bin_reader_ok(r))
			return FALSE;

		if (code > 127) {
			guint8 pixel;

			run = (gsize)code - 127;
			pixel = lf_bin_reader_u8(r);
			if (!lf_bin_reader_ok(r) || pos + run > out_length)
				return FALSE;
			memset(out + pos, pixel, run);
		} else {
			const guint8 *literal;

			run = (gsize)code + 1;
			literal = lf_bin_reader_bytes(r, run);
			if (literal == NULL || pos + run > out_length)
				return FALSE;
			memcpy(out + pos, literal, run);
		}
		pos += run;
	}
	return TRUE;
}

static gboolean
frame_invalid(
	LfCifRciFile  *self,
	guint          record,
	guint          frame,
	const gchar   *why,
	GError       **error
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "%s record %u frame %u: %s", self->filename, record, frame, why);
	return FALSE;
}

LfIndexedImage *
lf_cif_rci_file_get_frame(
	LfCifRciFile  *self,
	guint          record,
	guint          frame,
	GError       **error
){
	CifRecord *rec;
	LfBinReader r;
	const guint8 *data;
	gsize length;
	gsize n;
	guint8 *pixels;
	g_autoptr(GBytes) bytes = NULL;

	g_return_val_if_fail(LF_IS_CIF_RCI_FILE(self), NULL);

	rec = record_at(self, record);
	if (rec == NULL || frame >= rec->frame_count) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s has no record %u frame %u", self->filename, record, frame);
		return NULL;
	}

	if (rec->width <= 0 || rec->height <= 0 ||
	    rec->width > CIF_MAX_DIMENSION || rec->height > CIF_MAX_DIMENSION) {
		frame_invalid(self, record, frame, "bad dimensions", error);
		return NULL;
	}

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	lf_bin_reader_init(&r, data, length);
	n = (gsize)rec->width * (gsize)rec->height;

	if (rec->type == LF_CIF_RECORD_WEAPON_ANIM) {
		/* every frame has the record's full size, RLE from its offset */
		lf_bin_reader_seek(&r, rec->anim_pos + rec->frame_offsets[frame]);
		pixels = (guint8 *)g_malloc0(n);
		if (!decode_rle(&r, pixels, n)) {
			g_free(pixels);
			frame_invalid(self, record, frame, "corrupt weapon RLE data", error);
			return NULL;
		}
	} else if (rec->compression == COMPRESSION_RLE) {
		lf_bin_reader_seek(&r, rec->data_pos);
		pixels = (guint8 *)g_malloc0(n);
		if (!decode_rle(&r, pixels, n)) {
			g_free(pixels);
			frame_invalid(self, record, frame, "corrupt RLE data", error);
			return NULL;
		}
	} else if (rec->compression == COMPRESSION_UNCOMPRESSED) {
		const guint8 *raw;

		lf_bin_reader_seek(&r, rec->data_pos);
		raw = lf_bin_reader_bytes(&r, n);
		if (raw == NULL) {
			frame_invalid(self, record, frame, "pixel data truncated", error);
			return NULL;
		}
		pixels = (guint8 *)g_memdup2(raw, n);
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s record %u: unsupported compression 0x%04x",
		            self->filename, record, rec->compression);
		return NULL;
	}

	bytes = g_bytes_new_take(pixels, n);
	return lf_indexed_image_new((guint)rec->width, (guint)rec->height, bytes);
}

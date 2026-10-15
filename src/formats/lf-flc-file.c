/*
 * lf-flc-file.c - Autodesk FLI/FLC animation reader (the Daedra *.FLC)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/FlcFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 * (Original author Lypyl, contributor Gavin Clayton.)
 *
 * File layout (little-endian, Autodesk Animator Pro FLC):
 *   0    u32 file size, u16 type (0xAF11 FLI, 0xAF12 FLC), u16 frames,
 *        u16 width, u16 height, u16 depth (8), u16 flags, u32 speed
 *        (FLC: ms, FLI: 1/70 s), ... , 80: u32 offset of frame 1,
 *        84: u32 offset of frame 2; the header is 128 bytes
 *   frames (FLI: from 128, FLC: from the frame 1 offset): each a 16-byte
 *        header (u32 size, u16 type 0xF1FA, u16 chunk count, 8 reserved)
 *        followed by chunks (u32 size, u16 type, payload)
 *   a prefix chunk (type 0xF100) may precede the first frame; there is
 *   normally one more frame than the header counts: the ring frame
 *
 * Chunk types decoded: 4 COLOR_256, 11 COLOR_64, 7 DELTA_FLC (word
 * oriented), 12 DELTA_FLI (byte oriented), 13 BLACK, 15 BYTE_RUN,
 * 16 FLI_COPY.  Everything else (PSTAMP thumbnails, ...) is skipped by
 * its size.
 *
 * Corrections over DFU, following the FLC specification (Jim Kent,
 * "The FLIC File Format", Dr. Dobb's Journal, March 1993):
 *   - COLOR packets skip palette entries, not bytes;
 *   - DELTA_FLC "last pixel" opcodes store their low byte in the last
 *     column of the line instead of ending the line;
 *   - DELTA_FLI covers lines first .. first + count - 1;
 *   - every chunk is resumed from its declared size, and a zero-length
 *     BYTE_RUN packet is an error instead of an endless loop;
 *   - frames are produced top-down (DFU flips them for Unity).
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

#define FLC_HEADER_SIZE        (128)
#define FLC_FRAME_HEADER_SIZE  (16)
#define FLC_CHUNK_HEADER_SIZE  (6)
#define FLC_FRAME_TYPE         (0xF1FA)
#define FLC_PREFIX_TYPE        (0xF100)
#define FLC_MAX_DIMENSION      (4096)
#define FLC_PALETTE_BYTES      (768)

#define FLC_CHUNK_COLOR_256    (4)
#define FLC_CHUNK_DELTA_FLC    (7)
#define FLC_CHUNK_COLOR_64     (11)
#define FLC_CHUNK_DELTA_FLI    (12)
#define FLC_CHUNK_BLACK        (13)
#define FLC_CHUNK_BYTE_RUN     (15)
#define FLC_CHUNK_FLI_COPY     (16)

/* one frame located at open time */
typedef struct {
	gsize  offset;    /* frame header */
	gsize  size;      /* including the header */
	guint  chunks;
} FlcFrame;

struct _LfFlcFile {
	GObject   parent_instance;

	GBytes   *bytes;
	guint     type;
	guint     width;
	guint     height;
	guint     frame_count;    /* excluding the ring frame */
	guint     speed;
	GArray   *frames;         /* FlcFrame, frame_count or frame_count + 1 */

	/* decoder cursor: pixels/palette hold frame `decoded` (-1 = none) */
	guint8   *pixels;
	guint8    palette[FLC_PALETTE_BYTES];
	gint      decoded;
};

G_DEFINE_FINAL_TYPE(LfFlcFile, lf_flc_file, G_TYPE_OBJECT)

static void
lf_flc_file_finalize(GObject *object)
{
	LfFlcFile *self;

	self = LF_FLC_FILE(object);
	g_clear_pointer(&self->bytes, g_bytes_unref);
	g_clear_pointer(&self->frames, g_array_unref);
	g_clear_pointer(&self->pixels, g_free);

	G_OBJECT_CLASS(lf_flc_file_parent_class)->finalize(object);
}

static void
lf_flc_file_class_init(LfFlcFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_flc_file_finalize;
}

static void
lf_flc_file_init(LfFlcFile *self)
{
	self->frames = g_array_new(FALSE, TRUE, sizeof(FlcFrame));
	self->decoded = -1;
}

/*
 * index_frames:
 * Locates the frame headers from @start onwards.  Prefix chunks are
 * skipped; frame_count frames are required, the ring frame is taken
 * when present.
 */
static gboolean
index_frames(
	LfFlcFile    *self,
	LfBinReader  *r,
	gsize         start,
	GError      **error
){
	gsize pos;
	gsize length;

	length = lf_bin_reader_tell(r) + lf_bin_reader_remaining(r);
	pos = start;
	while (self->frames->len < self->frame_count + 1) {
		FlcFrame frame;
		guint32 size;
		guint type;

		if (pos + FLC_FRAME_HEADER_SIZE > length)
			break;
		lf_bin_reader_seek(r, pos);
		size = lf_bin_reader_u32(r);
		type = lf_bin_reader_u16(r);
		frame.chunks = lf_bin_reader_u16(r);
		if (!lf_bin_reader_check(r, "FLC frame header", error))
			return FALSE;
		if (size < FLC_FRAME_HEADER_SIZE || size > length - pos) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "FLC: frame at offset %" G_GSIZE_FORMAT " has invalid size %u",
			            pos, size);
			return FALSE;
		}
		if (type == FLC_PREFIX_TYPE) {
			pos += size;
			continue;
		}
		if (type != FLC_FRAME_TYPE) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "FLC: unknown frame type 0x%04x at offset %" G_GSIZE_FORMAT,
			            type, pos);
			return FALSE;
		}
		frame.offset = pos;
		frame.size = size;
		g_array_append_val(self->frames, frame);
		pos += size;
	}

	if (self->frames->len < self->frame_count) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "FLC: header announces %u frames, found %u",
		            self->frame_count, self->frames->len);
		return FALSE;
	}
	return TRUE;
}

LfFlcFile *
lf_flc_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfFlcFile) self = NULL;
	LfBinReader r;
	const guint8 *data;
	gsize length;
	guint depth;
	gsize first;

	g_return_val_if_fail(bytes != NULL, NULL);

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	if (length < FLC_HEADER_SIZE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "FLC: %" G_GSIZE_FORMAT " bytes is shorter than the header", length);
		return NULL;
	}
	lf_bin_reader_init(&r, data, length);

	self = (LfFlcFile *)g_object_new(LF_TYPE_FLC_FILE, NULL);
	self->bytes = g_bytes_ref(bytes);

	(void)lf_bin_reader_u32(&r);
	self->type = lf_bin_reader_u16(&r);
	self->frame_count = lf_bin_reader_u16(&r);
	self->width = lf_bin_reader_u16(&r);
	self->height = lf_bin_reader_u16(&r);
	depth = lf_bin_reader_u16(&r);
	(void)lf_bin_reader_u16(&r);
	self->speed = lf_bin_reader_u32(&r);
	lf_bin_reader_seek(&r, 80);
	first = lf_bin_reader_u32(&r);

	if (self->type != LF_FLC_MAGIC_FLC && self->type != LF_FLC_MAGIC_FLI) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "FLC: unknown file type 0x%04x", self->type);
		return NULL;
	}
	if (depth != 8) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "FLC: %u-bit animations are not supported", depth);
		return NULL;
	}
	if (self->width == 0 || self->height == 0 ||
	    self->width > FLC_MAX_DIMENSION || self->height > FLC_MAX_DIMENSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "FLC: invalid frame size %ux%u", self->width, self->height);
		return NULL;
	}
	if (self->frame_count == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "FLC: no frames");
		return NULL;
	}

	/* FLI frames follow the header; FLC records where frame 1 is */
	if (self->type == LF_FLC_MAGIC_FLI || first == 0)
		first = FLC_HEADER_SIZE;
	if (first < FLC_HEADER_SIZE || first >= length) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "FLC: frame 1 offset %" G_GSIZE_FORMAT " is out of range", first);
		return NULL;
	}
	if (!index_frames(self, &r, first, error))
		return NULL;

	self->pixels = (guint8 *)g_malloc0((gsize)self->width * self->height);
	return (LfFlcFile *)g_steal_pointer(&self);
}

LfFlcFile *
lf_flc_file_new_from_file(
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
	return lf_flc_file_new_from_bytes(bytes, error);
}

guint
lf_flc_file_get_file_type(LfFlcFile *self)
{
	g_return_val_if_fail(LF_IS_FLC_FILE(self), 0);
	return self->type;
}

guint
lf_flc_file_get_width(LfFlcFile *self)
{
	g_return_val_if_fail(LF_IS_FLC_FILE(self), 0);
	return self->width;
}

guint
lf_flc_file_get_height(LfFlcFile *self)
{
	g_return_val_if_fail(LF_IS_FLC_FILE(self), 0);
	return self->height;
}

guint
lf_flc_file_get_frame_count(LfFlcFile *self)
{
	g_return_val_if_fail(LF_IS_FLC_FILE(self), 0);
	return self->frame_count;
}

gboolean
lf_flc_file_has_ring_frame(LfFlcFile *self)
{
	g_return_val_if_fail(LF_IS_FLC_FILE(self), FALSE);
	return self->frames->len > self->frame_count;
}

/* FLC speed is in milliseconds, FLI speed in 1/70 s (DFU's CinematicSpeed) */
gdouble
lf_flc_file_get_frame_delay(LfFlcFile *self)
{
	g_return_val_if_fail(LF_IS_FLC_FILE(self), 0.0);
	if (self->type == LF_FLC_MAGIC_FLI)
		return (gdouble)self->speed / 70.0;
	return (gdouble)self->speed / 1000.0;
}

/* ------------------------------------------------------------------ */
/* chunk decoders; each reads from a reader limited to its chunk       */

static gboolean
corrupt(
	const gchar  *what,
	GError      **error
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "FLC: corrupt %s chunk", what);
	return FALSE;
}

/*
 * decode_color:
 * u16 packets; each: u8 entries to skip, u8 entries to set (0 = 256),
 * then that many RGB triples, scaled by 4 for the 6-bit COLOR_64.
 */
static gboolean
decode_color(
	LfFlcFile    *self,
	LfBinReader  *r,
	guint         scale,
	GError      **error
){
	guint packets;
	guint index;
	guint p;

	packets = lf_bin_reader_u16(r);
	index = 0;
	for (p = 0; p < packets; p++) {
		guint count;
		guint c;

		index += lf_bin_reader_u8(r);
		count = lf_bin_reader_u8(r);
		if (count == 0)
			count = 256;
		if (index + count > 256)
			return corrupt("COLOR", error);
		for (c = 0; c < count * 3; c++)
			self->palette[index * 3 + c] = (guint8)(lf_bin_reader_u8(r) * scale);
		index += count;
		if (!lf_bin_reader_ok(r))
			return corrupt("COLOR", error);
	}
	return TRUE;
}

/*
 * decode_byte_run:
 * One line per row: an ignored packet count byte, then signed counts
 * until the row is full: negative = copy -n literal bytes, positive =
 * repeat the next byte n times.
 */
static gboolean
decode_byte_run(
	LfFlcFile    *self,
	LfBinReader  *r,
	GError      **error
){
	guint y;

	for (y = 0; y < self->height; y++) {
		guint8 *row;
		guint x;

		row = self->pixels + (gsize)y * self->width;
		(void)lf_bin_reader_u8(r);
		x = 0;
		while (x < self->width) {
			gint count;

			count = lf_bin_reader_i8(r);
			if (!lf_bin_reader_ok(r) || count == 0)
				return corrupt("BYTE_RUN", error);
			if (count < 0) {
				const guint8 *src;

				count = -count;
				if (x + (guint)count > self->width)
					return corrupt("BYTE_RUN", error);
				src = lf_bin_reader_bytes(r, (gsize)count);
				if (src == NULL)
					return corrupt("BYTE_RUN", error);
				memcpy(row + x, src, (gsize)count);
			} else {
				if (x + (guint)count > self->width)
					return corrupt("BYTE_RUN", error);
				memset(row + x, lf_bin_reader_u8(r), (gsize)count);
			}
			x += (guint)count;
		}
	}
	return lf_bin_reader_ok(r) ? TRUE : corrupt("BYTE_RUN", error);
}

/*
 * decode_delta_fli:
 * u16 first line, u16 line count; per line a u8 packet count, each
 * packet a u8 column skip and a signed count: positive = copy n
 * literal bytes, negative = repeat the next byte -n times.
 */
static gboolean
decode_delta_fli(
	LfFlcFile    *self,
	LfBinReader  *r,
	GError      **error
){
	guint first;
	guint lines;
	guint l;

	first = lf_bin_reader_u16(r);
	lines = lf_bin_reader_u16(r);
	if (first + lines > self->height)
		return corrupt("DELTA_FLI", error);
	for (l = 0; l < lines; l++) {
		guint8 *row;
		guint packets;
		guint x;
		guint p;

		row = self->pixels + (gsize)(first + l) * self->width;
		packets = lf_bin_reader_u8(r);
		x = 0;
		for (p = 0; p < packets; p++) {
			gint count;

			x += lf_bin_reader_u8(r);
			count = lf_bin_reader_i8(r);
			if (count >= 0) {
				const guint8 *src;

				if (x + (guint)count > self->width)
					return corrupt("DELTA_FLI", error);
				src = lf_bin_reader_bytes(r, (gsize)count);
				if (src != NULL && count > 0)
					memcpy(row + x, src, (gsize)count);
			} else {
				count = -count;
				if (x + (guint)count > self->width)
					return corrupt("DELTA_FLI", error);
				memset(row + x, lf_bin_reader_u8(r), (gsize)count);
			}
			x += (guint)count;
			if (!lf_bin_reader_ok(r))
				return corrupt("DELTA_FLI", error);
		}
	}
	return TRUE;
}

/*
 * decode_delta_flc:
 * u16 line count; per line opcode words until a packet count:
 *   top bits 00  packet count (ends the opcodes)
 *   top bits 11  skip -opcode lines
 *   top bits 10  low byte goes into the last pixel of the line
 * then packets: u8 column skip, signed count: positive = copy n pixel
 * pairs, negative = repeat the next pixel pair -n times.
 */
static gboolean
decode_delta_flc(
	LfFlcFile    *self,
	LfBinReader  *r,
	GError      **error
){
	guint lines;
	guint y;
	guint l;

	lines = lf_bin_reader_u16(r);
	y = 0;
	for (l = 0; l < lines; l++) {
		guint packets;
		gboolean last_set;
		guint8 last;
		guint8 *row;
		guint x;
		guint p;

		packets = 0;
		last_set = FALSE;
		last = 0;
		for (;;) {
			guint16 opcode;

			opcode = lf_bin_reader_u16(r);
			if (!lf_bin_reader_ok(r))
				return corrupt("DELTA_FLC", error);
			if ((opcode & 0xC000) == 0x0000) {
				packets = opcode;
				break;
			} else if ((opcode & 0xC000) == 0xC000) {
				y += (guint)(0x10000 - opcode);
			} else if ((opcode & 0xC000) == 0x8000) {
				last_set = TRUE;
				last = (guint8)(opcode & 0xff);
			} else {
				return corrupt("DELTA_FLC", error);
			}
		}
		if (y >= self->height)
			return corrupt("DELTA_FLC", error);

		row = self->pixels + (gsize)y * self->width;
		x = 0;
		for (p = 0; p < packets; p++) {
			gint count;
			gsize bytes;

			x += lf_bin_reader_u8(r);
			count = lf_bin_reader_i8(r);
			if (count >= 0) {
				const guint8 *src;

				bytes = (gsize)count * 2;
				if (x + bytes > self->width)
					return corrupt("DELTA_FLC", error);
				src = lf_bin_reader_bytes(r, bytes);
				if (src != NULL && bytes > 0)
					memcpy(row + x, src, bytes);
			} else {
				guint8 a;
				guint8 b;
				gint i;

				bytes = (gsize)(-count) * 2;
				if (x + bytes > self->width)
					return corrupt("DELTA_FLC", error);
				a = lf_bin_reader_u8(r);
				b = lf_bin_reader_u8(r);
				for (i = 0; i < -count; i++) {
					row[x + (guint)i * 2] = a;
					row[x + (guint)i * 2 + 1] = b;
				}
			}
			x += (guint)bytes;
			if (!lf_bin_reader_ok(r))
				return corrupt("DELTA_FLC", error);
		}
		if (last_set)
			row[self->width - 1] = last;
		y++;
	}
	return TRUE;
}

/*
 * decode_frame:
 * Applies every chunk of @index on top of the cursor state.  Each chunk
 * is read through its own reader so it can never consume its
 * neighbours, and the next chunk starts at the declared size.
 */
static gboolean
decode_frame(
	LfFlcFile  *self,
	guint       index,
	GError    **error
){
	const FlcFrame *frame;
	const guint8 *data;
	gsize pos;
	gsize end;
	guint c;

	frame = &g_array_index(self->frames, FlcFrame, index);
	data = (const guint8 *)g_bytes_get_data(self->bytes, NULL);
	pos = frame->offset + FLC_FRAME_HEADER_SIZE;
	end = frame->offset + frame->size;

	for (c = 0; c < frame->chunks; c++) {
		LfBinReader r;
		guint32 size;
		guint type;
		gboolean ok;

		if (pos + FLC_CHUNK_HEADER_SIZE > end)
			return corrupt("frame", error);
		lf_bin_reader_init(&r, data + pos, end - pos);
		size = lf_bin_reader_u32(&r);
		type = lf_bin_reader_u16(&r);
		if (size < FLC_CHUNK_HEADER_SIZE || size > end - pos)
			return corrupt("frame", error);
		lf_bin_reader_init(&r, data + pos + FLC_CHUNK_HEADER_SIZE,
		                   size - FLC_CHUNK_HEADER_SIZE);

		ok = TRUE;
		switch (type) {
		case FLC_CHUNK_COLOR_256:
			ok = decode_color(self, &r, 1, error);
			break;
		case FLC_CHUNK_COLOR_64:
			ok = decode_color(self, &r, 4, error);
			break;
		case FLC_CHUNK_DELTA_FLC:
			ok = decode_delta_flc(self, &r, error);
			break;
		case FLC_CHUNK_DELTA_FLI:
			ok = decode_delta_fli(self, &r, error);
			break;
		case FLC_CHUNK_BLACK:
			memset(self->pixels, 0, (gsize)self->width * self->height);
			break;
		case FLC_CHUNK_BYTE_RUN:
			ok = decode_byte_run(self, &r, error);
			break;
		case FLC_CHUNK_FLI_COPY: {
			const guint8 *src;
			gsize n;

			n = (gsize)self->width * self->height;
			src = lf_bin_reader_bytes(&r, n);
			if (src == NULL)
				ok = corrupt("FLI_COPY", error);
			else
				memcpy(self->pixels, src, n);
			break;
		}
		default:
			/* PSTAMP thumbnails and anything else: skipped */
			break;
		}
		if (!ok)
			return FALSE;
		pos += size;
	}
	return TRUE;
}

/* brings the cursor to @frame, rewinding to a black frame 0 if needed */
static gboolean
decode_to(
	LfFlcFile  *self,
	guint       frame,
	GError    **error
){
	guint i;

	if (self->decoded > (gint)frame) {
		memset(self->pixels, 0, (gsize)self->width * self->height);
		memset(self->palette, 0, sizeof(self->palette));
		self->decoded = -1;
	}
	for (i = (guint)(self->decoded + 1); i <= frame; i++) {
		if (!decode_frame(self, i, error)) {
			memset(self->pixels, 0, (gsize)self->width * self->height);
			memset(self->palette, 0, sizeof(self->palette));
			self->decoded = -1;
			return FALSE;
		}
		self->decoded = (gint)i;
	}
	return TRUE;
}

LfIndexedImage *
lf_flc_file_decode_frame(
	LfFlcFile  *self,
	guint       frame,
	GError    **error
){
	g_autoptr(GBytes) pixels = NULL;

	g_return_val_if_fail(LF_IS_FLC_FILE(self), NULL);

	if (frame >= self->frames->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "FLC has no frame %u (%u frames)", frame, self->frames->len);
		return NULL;
	}
	if (!decode_to(self, frame, error))
		return NULL;

	pixels = g_bytes_new(self->pixels, (gsize)self->width * self->height);
	return lf_indexed_image_new(self->width, self->height, pixels);
}

GBytes *
lf_flc_file_decode_frame_rgba(
	LfFlcFile  *self,
	guint       frame,
	GError    **error
){
	g_autoptr(LfIndexedImage) image = NULL;
	g_autoptr(LfPalette) palette = NULL;

	g_return_val_if_fail(LF_IS_FLC_FILE(self), NULL);

	image = lf_flc_file_decode_frame(self, frame, error);
	if (image == NULL)
		return NULL;
	palette = lf_flc_file_get_palette(self);
	return lf_indexed_image_to_rgba(image, palette, -1);
}

LfPalette *
lf_flc_file_get_palette(LfFlcFile *self)
{
	g_autoptr(GBytes) bytes = NULL;

	g_return_val_if_fail(LF_IS_FLC_FILE(self), NULL);

	bytes = g_bytes_new(self->palette, sizeof(self->palette));
	return lf_palette_new_from_bytes(bytes, 1, NULL);
}

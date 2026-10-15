/*
 * lf-vid-file.c - Daggerfall *.VID cinematic reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/VidFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * File layout (little-endian):
 *   0   "VID", u16 unknown (512), u16 frame count, u16 width,
 *       u16 height, u16 global delay, u16 unknown (14)
 *   15  u8 block type 2 (palette), 768 bytes of 6-bit RGB
 *   then blocks, each a u8 type followed by its payload:
 *     0    null block (no payload)
 *     1    video delta frame: u16 delay, RLE delta data
 *     2    palette: 768 bytes of 6-bit RGB
 *     3    video key frame: u16 delay, RLE full data
 *     4    video delta frame from a row: u16 delay, u16 row, RLE delta
 *     20   end of file
 *     124  audio start: u16 unknown, u8 rate (166 = 11025 Hz),
 *          u16 length, PCM
 *     125  audio: u16 length, PCM
 *
 * RLE (a code byte c, then):
 *   c == 0     end of the frame
 *   c >= 0x80  key frame: c - 0x80 copies of the next byte;
 *              delta frame: skip c - 0x80 pixels
 *   otherwise  c literal pixel bytes
 * A frame also ends when the buffer is full; the terminator then reads
 * as a null block, which is why null blocks exist.
 *
 * Differences from DFU: DFU decodes straight into a Color32 buffer and
 * plays forward only; here the whole stream is indexed and validated
 * at open time so frames can be decoded by number, mid-stream palette
 * blocks take effect instead of being skipped, and a run that would
 * write past the frame buffer is an error rather than an exception.
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

#define VID_HEADER_SIZE        (15)
#define VID_PALETTE_SIZE       (768)
#define VID_PALETTE_SCALE      (4)
#define VID_AUDIO_RATE_11025   (166)
#define VID_MAX_DIMENSION      (1024)

/* block types (DFU's VidBlockTypes) */
#define VID_BLOCK_NULL             (0)
#define VID_BLOCK_VIDEO_DELTA      (1)
#define VID_BLOCK_PALETTE          (2)
#define VID_BLOCK_VIDEO_KEY        (3)
#define VID_BLOCK_VIDEO_DELTA_ROW  (4)
#define VID_BLOCK_END              (20)
#define VID_BLOCK_AUDIO_START      (124)
#define VID_BLOCK_AUDIO            (125)

/* one video block, located during the open-time index pass */
typedef struct {
	gsize    data_offset;    /* first RLE byte */
	gsize    start_pixel;    /* row * width for VID_BLOCK_VIDEO_DELTA_ROW */
	guint8   type;
	guint16  delay;
	guint    palette;        /* index into self->palettes */
	gsize    audio_offset;   /* samples before this frame */
	guint    audio_samples;  /* length of the last audio block, 0 if none */
} VidFrame;

struct _LfVidFile {
	GObject      parent_instance;

	GBytes      *bytes;
	guint        width;
	guint        height;
	guint        header_frames;
	guint        global_delay;
	GArray      *frames;       /* VidFrame */
	GPtrArray   *palettes;     /* LfPalette, [0] from the header */
	GByteArray  *audio;
	guint        audio_blocks;

	/* decoder cursor: the buffer holds frame `decoded` (-1 = none) */
	guint8      *buffer;
	gint         decoded;
};

G_DEFINE_FINAL_TYPE(LfVidFile, lf_vid_file, G_TYPE_OBJECT)

static void
lf_vid_file_finalize(GObject *object)
{
	LfVidFile *self;

	self = LF_VID_FILE(object);
	g_clear_pointer(&self->bytes, g_bytes_unref);
	g_clear_pointer(&self->frames, g_array_unref);
	g_clear_pointer(&self->palettes, g_ptr_array_unref);
	g_clear_pointer(&self->audio, g_byte_array_unref);
	g_clear_pointer(&self->buffer, g_free);

	G_OBJECT_CLASS(lf_vid_file_parent_class)->finalize(object);
}

static void
lf_vid_file_class_init(LfVidFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_vid_file_finalize;
}

static void
lf_vid_file_init(LfVidFile *self)
{
	self->frames = g_array_new(FALSE, TRUE, sizeof(VidFrame));
	self->palettes = g_ptr_array_new_with_free_func((GDestroyNotify)lf_palette_unref);
	self->audio = g_byte_array_new();
	self->decoded = -1;
}

/*
 * read_palette:
 * Reads 768 bytes of 6-bit RGB at the reader's position into a new
 * palette, scaled by 4 as DFU does.
 */
static LfPalette *
read_palette(
	LfBinReader  *r,
	GError      **error
){
	g_autoptr(GBytes) pal = NULL;
	const guint8 *data;

	data = lf_bin_reader_bytes(r, VID_PALETTE_SIZE);
	if (data == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "VID: truncated palette");
		return NULL;
	}
	pal = g_bytes_new(data, VID_PALETTE_SIZE);
	return lf_palette_new_from_bytes(pal, VID_PALETTE_SCALE, error);
}

/*
 * apply_rle:
 * Runs one frame's RLE data starting at @pos.  With @buffer NULL the
 * data is only validated (the open-time index pass); otherwise pixels
 * are written.  @key selects key-frame semantics (high codes repeat a
 * byte) over delta semantics (high codes skip pixels).  Stops at a zero
 * code or when the buffer is full, exactly like DFU's loops, and fails
 * when a run would cross the end of the buffer.
 */
static gboolean
apply_rle(
	LfBinReader  *r,
	guint8       *buffer,
	gsize         size,
	gsize         pos,
	gboolean      key,
	GError      **error
){
	while (pos < size) {
		guint8 code;
		gsize count;

		code = lf_bin_reader_u8(r);
		if (!lf_bin_reader_ok(r))
			break;
		if (code == 0)
			return TRUE;

		if (code >= 0x80) {
			count = (gsize)(code - 0x80);
			if (pos + count > size)
				goto overrun;
			if (key) {
				guint8 value;

				value = lf_bin_reader_u8(r);
				if (buffer != NULL)
					memset(buffer + pos, value, count);
			}
			pos += count;
		} else {
			const guint8 *src;

			count = (gsize)code;
			if (pos + count > size)
				goto overrun;
			src = lf_bin_reader_bytes(r, count);
			if (src != NULL && buffer != NULL)
				memcpy(buffer + pos, src, count);
			pos += count;
		}
	}
	return lf_bin_reader_check(r, "VID frame", error);

overrun:
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "VID: frame data runs past the %" G_GSIZE_FORMAT "-pixel frame buffer", size);
	return FALSE;
}

/*
 * index_stream:
 * Walks every block after the header palette, recording video blocks,
 * collecting audio and palettes, and validating each RLE payload.
 * Running off the end without an end block is tolerated (the last
 * frames of some files simply end), but a truncated block is not.
 */
static gboolean
index_stream(
	LfVidFile    *self,
	LfBinReader  *r,
	GError      **error
){
	gsize size;
	guint last_audio;
	gboolean ended;

	size = (gsize)self->width * self->height;
	last_audio = 0;
	ended = FALSE;

	while (!ended && lf_bin_reader_remaining(r) > 0) {
		guint8 type;
		VidFrame frame;
		guint length;
		const guint8 *pcm;

		type = lf_bin_reader_u8(r);
		switch (type) {
		case VID_BLOCK_NULL:
			break;

		case VID_BLOCK_PALETTE: {
			LfPalette *palette;

			palette = read_palette(r, error);
			if (palette == NULL)
				return FALSE;
			g_ptr_array_add(self->palettes, palette);
			break;
		}

		case VID_BLOCK_AUDIO_START:
		case VID_BLOCK_AUDIO:
			if (type == VID_BLOCK_AUDIO_START) {
				guint rate;

				(void)lf_bin_reader_u16(r);
				rate = lf_bin_reader_u8(r);
				if (lf_bin_reader_ok(r) && rate != VID_AUDIO_RATE_11025) {
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            "VID: unknown audio playback rate %u", rate);
					return FALSE;
				}
			}
			length = lf_bin_reader_u16(r);
			pcm = lf_bin_reader_bytes(r, length);
			if (pcm == NULL)
				return lf_bin_reader_check(r, "VID audio block", error);
			g_byte_array_append(self->audio, pcm, length);
			last_audio = length;
			self->audio_blocks++;
			break;

		case VID_BLOCK_VIDEO_KEY:
		case VID_BLOCK_VIDEO_DELTA:
		case VID_BLOCK_VIDEO_DELTA_ROW:
			memset(&frame, 0, sizeof(frame));
			frame.type = type;
			frame.delay = lf_bin_reader_u16(r);
			if (type == VID_BLOCK_VIDEO_DELTA_ROW) {
				guint row;

				row = lf_bin_reader_u16(r);
				if (lf_bin_reader_ok(r) && row >= self->height) {
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            "VID: delta row %u outside the %u-row frame",
					            row, self->height);
					return FALSE;
				}
				frame.start_pixel = (gsize)row * self->width;
			}
			if (!lf_bin_reader_check(r, "VID video block", error))
				return FALSE;
			frame.data_offset = lf_bin_reader_tell(r);
			frame.palette = self->palettes->len - 1;
			frame.audio_offset = self->audio->len;
			frame.audio_samples = last_audio;
			if (!apply_rle(r, NULL, size, frame.start_pixel,
			               type == VID_BLOCK_VIDEO_KEY, error))
				return FALSE;
			g_array_append_val(self->frames, frame);
			break;

		case VID_BLOCK_END:
			ended = TRUE;
			break;

		default:
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "VID: unknown block type %u at offset %" G_GSIZE_FORMAT,
			            (guint)type, lf_bin_reader_tell(r) - 1);
			return FALSE;
		}
		if (!lf_bin_reader_check(r, "VID block", error))
			return FALSE;
	}

	if (self->frames->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "VID: no video frames");
		return FALSE;
	}
	return TRUE;
}

LfVidFile *
lf_vid_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfVidFile) self = NULL;
	LfBinReader r;
	const guint8 *data;
	gsize length;
	const guint8 *magic;
	LfPalette *palette;

	g_return_val_if_fail(bytes != NULL, NULL);

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	lf_bin_reader_init(&r, data, length);

	/* header */
	magic = lf_bin_reader_bytes(&r, 3);
	if (magic == NULL || memcmp(magic, "VID", 3) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "VID: missing \"VID\" signature");
		return NULL;
	}

	self = (LfVidFile *)g_object_new(LF_TYPE_VID_FILE, NULL);
	self->bytes = g_bytes_ref(bytes);
	(void)lf_bin_reader_u16(&r);
	self->header_frames = lf_bin_reader_u16(&r);
	self->width = lf_bin_reader_u16(&r);
	self->height = lf_bin_reader_u16(&r);
	self->global_delay = lf_bin_reader_u16(&r);
	(void)lf_bin_reader_u16(&r);
	if (!lf_bin_reader_check(&r, "VID header", error))
		return NULL;
	if (self->width == 0 || self->height == 0 ||
	    self->width > VID_MAX_DIMENSION || self->height > VID_MAX_DIMENSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "VID: invalid frame size %ux%u", self->width, self->height);
		return NULL;
	}

	/* the header palette is mandatory (DFU's ReadPalette) */
	if (lf_bin_reader_u8(&r) != VID_BLOCK_PALETTE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "VID: palette block does not follow the header");
		return NULL;
	}
	palette = read_palette(&r, error);
	if (palette == NULL)
		return NULL;
	g_ptr_array_add(self->palettes, palette);

	if (!index_stream(self, &r, error))
		return NULL;

	self->buffer = (guint8 *)g_malloc0((gsize)self->width * self->height);
	return (LfVidFile *)g_steal_pointer(&self);
}

LfVidFile *
lf_vid_file_new_from_file(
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
	return lf_vid_file_new_from_bytes(bytes, error);
}

guint
lf_vid_file_get_width(LfVidFile *self)
{
	g_return_val_if_fail(LF_IS_VID_FILE(self), 0);
	return self->width;
}

guint
lf_vid_file_get_height(LfVidFile *self)
{
	g_return_val_if_fail(LF_IS_VID_FILE(self), 0);
	return self->height;
}

guint
lf_vid_file_get_frame_count(LfVidFile *self)
{
	g_return_val_if_fail(LF_IS_VID_FILE(self), 0);
	return self->frames->len;
}

guint
lf_vid_file_get_header_frame_count(LfVidFile *self)
{
	g_return_val_if_fail(LF_IS_VID_FILE(self), 0);
	return self->header_frames;
}

guint
lf_vid_file_get_global_delay(LfVidFile *self)
{
	g_return_val_if_fail(LF_IS_VID_FILE(self), 0);
	return self->global_delay;
}

static const VidFrame *
get_frame(
	LfVidFile *self,
	guint      frame
){
	if (frame >= self->frames->len)
		return NULL;
	return &g_array_index(self->frames, VidFrame, frame);
}

guint
lf_vid_file_get_frame_delay(
	LfVidFile *self,
	guint      frame
){
	const VidFrame *f;

	g_return_val_if_fail(LF_IS_VID_FILE(self), 0);
	f = get_frame(self, frame);
	return f != NULL ? f->delay : 0;
}

/* DFU: audioBuffer.Length / sampleRate, clamped to 740 samples */
gdouble
lf_vid_file_get_frame_duration(
	LfVidFile *self,
	guint      frame
){
	const VidFrame *f;
	guint samples;

	g_return_val_if_fail(LF_IS_VID_FILE(self), 0.0);
	f = get_frame(self, frame);
	if (f == NULL)
		return 0.0;
	samples = MAX(f->audio_samples, (guint)LF_VID_MIN_FRAME_SAMPLES);
	return (gdouble)samples / (gdouble)LF_VID_SAMPLE_RATE;
}

gdouble
lf_vid_file_get_duration(LfVidFile *self)
{
	gdouble total;
	guint i;

	g_return_val_if_fail(LF_IS_VID_FILE(self), 0.0);
	total = 0.0;
	for (i = 0; i < self->frames->len; i++)
		total += lf_vid_file_get_frame_duration(self, i);
	return total;
}

LfPalette *
lf_vid_file_get_frame_palette(
	LfVidFile *self,
	guint      frame
){
	const VidFrame *f;

	g_return_val_if_fail(LF_IS_VID_FILE(self), NULL);
	f = get_frame(self, frame);
	if (f == NULL)
		return NULL;
	return (LfPalette *)g_ptr_array_index(self->palettes, f->palette);
}

/*
 * decode_to:
 * Brings the cursor buffer to @frame: rewinds to an empty buffer when
 * moving backwards, then applies every frame up to @frame.  The data
 * was validated by index_stream(), so failures here mean corruption of
 * the mapped bytes and are still reported rather than ignored.
 */
static gboolean
decode_to(
	LfVidFile  *self,
	guint       frame,
	GError    **error
){
	const guint8 *data;
	gsize length;
	gsize size;
	guint i;

	if (self->decoded > (gint)frame) {
		memset(self->buffer, 0, (gsize)self->width * self->height);
		self->decoded = -1;
	}

	data = (const guint8 *)g_bytes_get_data(self->bytes, &length);
	size = (gsize)self->width * self->height;
	for (i = (guint)(self->decoded + 1); i <= frame; i++) {
		const VidFrame *f;
		LfBinReader r;

		f = get_frame(self, i);
		lf_bin_reader_init(&r, data, length);
		lf_bin_reader_seek(&r, f->data_offset);
		if (!apply_rle(&r, self->buffer, size, f->start_pixel,
		               f->type == VID_BLOCK_VIDEO_KEY, error)) {
			self->decoded = -1;
			memset(self->buffer, 0, size);
			return FALSE;
		}
		self->decoded = (gint)i;
	}
	return TRUE;
}

LfIndexedImage *
lf_vid_file_decode_frame(
	LfVidFile  *self,
	guint       frame,
	GError    **error
){
	g_autoptr(GBytes) pixels = NULL;
	gsize size;

	g_return_val_if_fail(LF_IS_VID_FILE(self), NULL);

	if (frame >= self->frames->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "VID has no frame %u (%u frames)", frame, self->frames->len);
		return NULL;
	}
	if (!decode_to(self, frame, error))
		return NULL;

	size = (gsize)self->width * self->height;
	pixels = g_bytes_new(self->buffer, size);
	return lf_indexed_image_new(self->width, self->height, pixels);
}

GBytes *
lf_vid_file_decode_frame_rgba(
	LfVidFile  *self,
	guint       frame,
	GError    **error
){
	g_autoptr(LfIndexedImage) image = NULL;

	g_return_val_if_fail(LF_IS_VID_FILE(self), NULL);

	image = lf_vid_file_decode_frame(self, frame, error);
	if (image == NULL)
		return NULL;
	return lf_indexed_image_to_rgba(image, lf_vid_file_get_frame_palette(self, frame), -1);
}

guint
lf_vid_file_get_audio_block_count(LfVidFile *self)
{
	g_return_val_if_fail(LF_IS_VID_FILE(self), 0);
	return self->audio_blocks;
}

GBytes *
lf_vid_file_get_audio(LfVidFile *self)
{
	g_return_val_if_fail(LF_IS_VID_FILE(self), NULL);
	return g_bytes_new(self->audio->data, self->audio->len);
}

gsize
lf_vid_file_get_frame_audio_offset(
	LfVidFile *self,
	guint      frame
){
	const VidFrame *f;

	g_return_val_if_fail(LF_IS_VID_FILE(self), 0);
	f = get_frame(self, frame);
	return f != NULL ? f->audio_offset : 0;
}

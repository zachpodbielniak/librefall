/*
 * lf-img-file.c - Daggerfall *.IMG reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/ImgFile.cs and
 * BaseImageFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * File layout (headered):
 *   0   i16 x offset, i16 y offset, i16 width, i16 height,
 *       u16 compression, u16 pixel data length
 *   12  pixel data (raw width*height bytes, or RLE for compression 2)
 *   then, for the six palettized files, 768 bytes of 6-bit RGB
 *
 * Headerless files are raw pixels whose size is implied by the file
 * length (the table in headerless_size()); the 64768-byte variant is a
 * 320x200 image followed by its 768-byte palette.
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

#define IMG_HEADER_SIZE        (12)
#define IMG_PALETTE_SIZE       (768)
#define IMG_PALETTE_SCALE      (4)
#define IMG_MAX_DIMENSION      (4096)
#define IMG_COMPRESSION_RLE    (0x0002)

struct _LfImgFile {
	GObject          parent_instance;

	gchar           *filename;
	gboolean         headerless;
	gboolean         palettized;
	gint             offset_x;
	gint             offset_y;
	guint            compression;
	LfIndexedImage  *image;
	LfPalette       *palette;
};

G_DEFINE_FINAL_TYPE(LfImgFile, lf_img_file, G_TYPE_OBJECT)

static void
lf_img_file_finalize(GObject *object)
{
	LfImgFile *self;

	self = LF_IMG_FILE(object);
	g_free(self->filename);
	g_clear_pointer(&self->image, lf_indexed_image_unref);
	g_clear_pointer(&self->palette, lf_palette_unref);

	G_OBJECT_CLASS(lf_img_file_parent_class)->finalize(object);
}

static void
lf_img_file_class_init(LfImgFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_img_file_finalize;
}

static void
lf_img_file_init(LfImgFile *self)
{
	(void)self;
}

/* upper-cased base name; DFU compares exact (upper-case) names */
static gchar *
upper_basename(const gchar *filename)
{
	g_autofree gchar *base = NULL;

	base = g_path_get_basename(filename);
	return g_ascii_strup(base, -1);
}

gboolean
lf_img_file_is_filename_supported(const gchar *filename)
{
	g_autofree gchar *name = NULL;

	g_return_val_if_fail(filename != NULL, FALSE);

	name = upper_basename(filename);
	return g_strcmp0(name, "FMAP0I00.IMG") != 0 &&
	       g_strcmp0(name, "FMAP0I01.IMG") != 0 &&
	       g_strcmp0(name, "FMAP0I16.IMG") != 0;
}

gboolean
lf_img_file_filename_has_palette(const gchar *filename)
{
	static const gchar * const palettized[] = {
		"CHGN00I0.IMG", "DIE_00I0.IMG", "PICK02I0.IMG",
		"PICK03I0.IMG", "PRIS00I0.IMG", "TITL00I0.IMG"
	};
	g_autofree gchar *name = NULL;
	guint i;

	g_return_val_if_fail(filename != NULL, FALSE);

	name = upper_basename(filename);
	for (i = 0; i < G_N_ELEMENTS(palettized); i++) {
		if (strcmp(name, palettized[i]) == 0)
			return TRUE;
	}
	return FALSE;
}

const gchar *
lf_img_file_palette_name_for(const gchar *filename)
{
	g_autofree gchar *name = NULL;

	g_return_val_if_fail(filename != NULL, NULL);

	if (lf_img_file_filename_has_palette(filename))
		return NULL;

	/* DFU: special prefixes first, then a few exact names */
	name = upper_basename(filename);
	if (g_str_has_prefix(name, "FMAP"))
		return "FMAP_PAL.COL";
	if (g_str_has_prefix(name, "NITE"))
		return "NIGHTSKY.COL";
	if (strcmp(name, "DANK02I0.IMG") == 0)
		return "DANKBMAP.COL";
	if (strcmp(name, "TMAP00I0.IMG") == 0)
		return "MAP.PAL";
	return "ART_PAL.COL";
}

/*
 * headerless_size:
 * DFU's GetHeaderlessFileImageDimensions(): files of exactly these
 * lengths carry no header.  Returns FALSE for every other length.
 */
static gboolean
headerless_size(
	gsize  length,
	gint  *width,
	gint  *height
){
	static const struct {
		gsize length;
		gint  width;
		gint  height;
	} table[] = {
		{ 44, 22, 22 },       { 289, 17, 17 },     { 441, 49, 9 },
		{ 512, 32, 16 },      { 720, 9, 80 },      { 990, 45, 22 },
		{ 1720, 43, 40 },     { 2140, 107, 20 },   { 2916, 81, 36 },
		{ 3200, 40, 80 },     { 3938, 179, 22 },   { 4280, 107, 40 },
		{ 4508, 322, 14 },    { 20480, 320, 64 },  { 26496, 184, 144 },
		{ 64000, 320, 200 },  { 64768, 320, 200 }, { 68800, 320, 215 },
		{ 112128, 512, 219 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(table); i++) {
		if (table[i].length == length) {
			*width = table[i].width;
			*height = table[i].height;
			return TRUE;
		}
	}
	return FALSE;
}

/*
 * decode_rle:
 * BaseImageFile.ReadRleData(): a code byte > 127 repeats the next byte
 * (code - 127) times, otherwise (code + 1) literal bytes follow.  Runs
 * that would write past @out_length or read past the input fail
 * instead of overflowing (DFU throws there).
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

		code = lf_bin_reader_u8(r);
		if (!lf_bin_reader_ok(r))
			return FALSE;

		if (code > 127) {
			gsize run;
			guint8 pixel;

			run = (gsize)code - 127;
			pixel = lf_bin_reader_u8(r);
			if (!lf_bin_reader_ok(r) || pos + run > out_length)
				return FALSE;
			memset(out + pos, pixel, run);
			pos += run;
		} else {
			gsize run;
			const guint8 *literal;

			run = (gsize)code + 1;
			literal = lf_bin_reader_bytes(r, run);
			if (literal == NULL || pos + run > out_length)
				return FALSE;
			memcpy(out + pos, literal, run);
			pos += run;
		}
	}
	return TRUE;
}

static gboolean
invalid(
	LfImgFile    *self,
	const gchar  *why,
	GError      **error
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", self->filename, why);
	return FALSE;
}

/*
 * parse:
 * Reads (or synthesizes) the header, decodes the pixels, then reads the
 * embedded palette of the palettized files.
 */
static gboolean
parse(
	LfImgFile     *self,
	GBytes        *bytes,
	GError       **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	gint width;
	gint height;
	gsize n;
	guint8 *pixels;
	g_autoptr(GBytes) pixel_bytes = NULL;

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	lf_bin_reader_init(&r, data, length);

	if (headerless_size(length, &width, &height)) {
		/* RCI-style image: no header, never compressed */
		self->headerless = TRUE;
		self->compression = 0;
	} else {
		self->offset_x = lf_bin_reader_i16(&r);
		self->offset_y = lf_bin_reader_i16(&r);
		width = lf_bin_reader_i16(&r);
		height = lf_bin_reader_i16(&r);
		self->compression = lf_bin_reader_u16(&r);
		(void)lf_bin_reader_u16(&r);      /* pixel data length */
		if (!lf_bin_reader_check(&r, self->filename, error))
			return FALSE;
	}

	if (width <= 0 || height <= 0 || width > IMG_MAX_DIMENSION || height > IMG_MAX_DIMENSION)
		return invalid(self, "bad image dimensions", error);

	n = (gsize)width * (gsize)height;
	pixels = (guint8 *)g_malloc(n);

	/*
	 * DFU copies width*height raw bytes whatever the compression field
	 * says; librefall additionally honours code 2 (the RLE variant that
	 * CIF records use) and keeps the raw copy for every other code.
	 */
	if (self->compression == IMG_COMPRESSION_RLE) {
		if (!decode_rle(&r, pixels, n)) {
			g_free(pixels);
			return invalid(self, "corrupt RLE pixel data", error);
		}
	} else if (self->headerless) {
		gsize available;

		/*
		 * The length table maps 44 bytes to 22x22 (484 pixels): DFU's
		 * short ReadBytes() leaves the rest of its zeroed buffer as is,
		 * so missing headerless pixels are index 0, not an error.
		 */
		available = MIN(n, length);
		memset(pixels, 0, n);
		memcpy(pixels, data, available);
		lf_bin_reader_skip(&r, available);
	} else {
		const guint8 *raw;

		raw = lf_bin_reader_bytes(&r, n);
		if (raw == NULL) {
			g_free(pixels);
			return invalid(self, "pixel data truncated", error);
		}
		memcpy(pixels, raw, n);
	}

	pixel_bytes = g_bytes_new_take(pixels, n);
	self->image = lf_indexed_image_new((guint)width, (guint)height, pixel_bytes);

	/* the palette follows the pixel data and is stored as 6-bit values */
	self->palettized = lf_img_file_filename_has_palette(self->filename);
	if (self->palettized) {
		g_autoptr(GBytes) pal = NULL;

		if (lf_bin_reader_remaining(&r) < IMG_PALETTE_SIZE)
			return invalid(self, "embedded palette truncated", error);
		pal = g_bytes_new_from_bytes(bytes, lf_bin_reader_tell(&r), IMG_PALETTE_SIZE);
		self->palette = lf_palette_new_from_bytes(pal, IMG_PALETTE_SCALE, error);
		if (self->palette == NULL)
			return FALSE;
	}
	return TRUE;
}

LfImgFile *
lf_img_file_new_from_bytes(
	GBytes       *bytes,
	const gchar  *filename,
	GError      **error
){
	g_autoptr(LfImgFile) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);
	g_return_val_if_fail(filename != NULL, NULL);

	if (!lf_img_file_is_filename_supported(filename)) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s holds no image data", filename);
		return NULL;
	}

	self = (LfImgFile *)g_object_new(LF_TYPE_IMG_FILE, NULL);
	self->filename = g_path_get_basename(filename);
	if (!parse(self, bytes, error))
		return NULL;
	return (LfImgFile *)g_steal_pointer(&self);
}

LfImgFile *
lf_img_file_new_from_file(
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
	return lf_img_file_new_from_bytes(bytes, path, error);
}

const gchar *
lf_img_file_get_filename(LfImgFile *self)
{
	g_return_val_if_fail(LF_IS_IMG_FILE(self), NULL);
	return self->filename;
}

const gchar *
lf_img_file_get_palette_name(LfImgFile *self)
{
	g_return_val_if_fail(LF_IS_IMG_FILE(self), NULL);
	return lf_img_file_palette_name_for(self->filename);
}

gboolean
lf_img_file_is_headerless(LfImgFile *self)
{
	g_return_val_if_fail(LF_IS_IMG_FILE(self), FALSE);
	return self->headerless;
}

gboolean
lf_img_file_is_palettized(LfImgFile *self)
{
	g_return_val_if_fail(LF_IS_IMG_FILE(self), FALSE);
	return self->palettized;
}

guint
lf_img_file_get_compression(LfImgFile *self)
{
	g_return_val_if_fail(LF_IS_IMG_FILE(self), 0);
	return self->compression;
}

guint
lf_img_file_get_width(LfImgFile *self)
{
	g_return_val_if_fail(LF_IS_IMG_FILE(self), 0);
	return lf_indexed_image_get_width(self->image);
}

guint
lf_img_file_get_height(LfImgFile *self)
{
	g_return_val_if_fail(LF_IS_IMG_FILE(self), 0);
	return lf_indexed_image_get_height(self->image);
}

void
lf_img_file_get_offset(
	LfImgFile *self,
	gint      *x,
	gint      *y
){
	g_return_if_fail(LF_IS_IMG_FILE(self));
	if (x != NULL)
		*x = self->offset_x;
	if (y != NULL)
		*y = self->offset_y;
}

LfIndexedImage *
lf_img_file_get_image(LfImgFile *self)
{
	g_return_val_if_fail(LF_IS_IMG_FILE(self), NULL);
	return lf_indexed_image_ref(self->image);
}

LfPalette *
lf_img_file_get_palette(LfImgFile *self)
{
	g_return_val_if_fail(LF_IS_IMG_FILE(self), NULL);
	return self->palette;
}

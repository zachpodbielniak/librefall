/*
 * test-mw-pixels.c - Morrowind's TGA files and NIF-embedded textures (gaps G8, U9.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: TGA files written by hand in every variant the reader takes
 * (true colour 24 and 32 bit, bottom-up and top-down, run-length coded,
 * colour-mapped, greyscale, 16 bit) and the ways one is broken; NiPixelData
 * blocks filled in by hand (masks, byte order, palettes, a bad index) and
 * the embedded registry that names their images for the texture loader.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>

#include "mw/lf-tga-private.h"
#include "mw/lf-mw-pixels-private.h"

/* the TGA header of a width x height image */
static GByteArray *
tga_header(
	guint8 map_type,
	guint8 type,
	guint  map_count,
	guint8 map_bits,
	guint  width,
	guint  height,
	guint8 depth,
	guint8 descriptor
){
	GByteArray *b;
	guint8 h[18];

	memset(h, 0, sizeof(h));
	h[1] = map_type;
	h[2] = type;
	h[5] = (guint8)(map_count & 0xff);
	h[6] = (guint8)(map_count >> 8);
	h[7] = map_bits;
	h[12] = (guint8)(width & 0xff);
	h[13] = (guint8)(width >> 8);
	h[14] = (guint8)(height & 0xff);
	h[15] = (guint8)(height >> 8);
	h[16] = depth;
	h[17] = descriptor;
	b = g_byte_array_new();
	g_byte_array_append(b, h, sizeof(h));
	return b;
}

static GrlImage *
decode(
	GByteArray *b,
	GError    **error
){
	g_autoptr(GBytes) bytes = g_byte_array_free_to_bytes(b);

	return lf_tga_decode(bytes, error);
}

static const guint8 *
pixels_of(GrlImage *image)
{
	gsize size = 0;

	return grl_image_get_pixels(image, &size);
}

/* 2 x 2, 24 bit, bottom-up (the default): file order is the bottom row first, B G R */
static void
test_true_colour_bottom_up(void)
{
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GError) error = NULL;
	GByteArray *b;
	const guint8 *px;
	/* bottom row: blue, white; top row: red, green */
	static const guint8 data[] = { 255, 0, 0,  255, 255, 255,   0, 0, 255,  0, 255, 0 };

	b = tga_header(0, 2, 0, 0, 2, 2, 24, 0);
	g_byte_array_append(b, data, sizeof(data));
	image = decode(b, &error);
	g_assert_no_error(error);
	g_assert_nonnull(image);
	g_assert_cmpint(grl_image_get_width(image), ==, 2);
	px = pixels_of(image);
	/* top row first: red, green */
	g_assert_cmpuint(px[0], ==, 255); g_assert_cmpuint(px[1], ==, 0);   g_assert_cmpuint(px[2], ==, 0);
	g_assert_cmpuint(px[4], ==, 0);   g_assert_cmpuint(px[5], ==, 255); g_assert_cmpuint(px[6], ==, 0);
	/* then the bottom row: blue, white */
	g_assert_cmpuint(px[8], ==, 0);   g_assert_cmpuint(px[10], ==, 255);
	g_assert_cmpuint(px[12], ==, 255); g_assert_cmpuint(px[15], ==, 255);
}

/* 2 x 1, 32 bit, top-down, with alpha */
static void
test_alpha_top_down(void)
{
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GError) error = NULL;
	GByteArray *b;
	const guint8 *px;
	static const guint8 data[] = { 0, 0, 255, 128,   0, 255, 0, 64 };

	b = tga_header(0, 2, 0, 0, 2, 1, 32, 0x28);   /* 8 alpha bits, top-down */
	g_byte_array_append(b, data, sizeof(data));
	image = decode(b, &error);
	g_assert_no_error(error);
	px = pixels_of(image);
	g_assert_cmpuint(px[0], ==, 255);
	g_assert_cmpuint(px[3], ==, 128);
	g_assert_cmpuint(px[5], ==, 255);
	g_assert_cmpuint(px[7], ==, 64);
}

/* a 32-bit file that declares no alpha bits is opaque */
static void
test_no_alpha_bits_is_opaque(void)
{
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GError) error = NULL;
	GByteArray *b;
	static const guint8 data[] = { 10, 20, 30, 0 };

	b = tga_header(0, 2, 0, 0, 1, 1, 32, 0x20);
	g_byte_array_append(b, data, sizeof(data));
	image = decode(b, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(pixels_of(image)[3], ==, 255);
	g_assert_cmpuint(pixels_of(image)[0], ==, 30);
}

/* run-length coded: a run of 3 and a raw packet of 2 */
static void
test_rle(void)
{
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GError) error = NULL;
	GByteArray *b;
	const guint8 *px;
	static const guint8 data[] = {
		0x82, 0, 0, 255,                 /* a run of 3 red */
		0x01, 0, 255, 0,  255, 0, 0      /* a raw packet of 2: green, blue */
	};

	b = tga_header(0, 10, 0, 0, 5, 1, 24, 0x20);
	g_byte_array_append(b, data, sizeof(data));
	image = decode(b, &error);
	g_assert_no_error(error);
	px = pixels_of(image);
	g_assert_cmpuint(px[0], ==, 255);
	g_assert_cmpuint(px[8], ==, 255);
	g_assert_cmpuint(px[12], ==, 0);
	g_assert_cmpuint(px[13], ==, 255);
	g_assert_cmpuint(px[18], ==, 255);
}

/* colour-mapped: three 24-bit entries, 8-bit indices */
static void
test_colour_mapped(void)
{
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GrlImage) bad = NULL;
	GByteArray *b;
	const guint8 *px;
	static const guint8 map[] = { 0, 0, 255,   0, 255, 0,   255, 0, 0 };

	b = tga_header(1, 1, 3, 24, 3, 1, 8, 0x20);
	g_byte_array_append(b, map, sizeof(map));
	g_byte_array_append(b, (const guint8 *)"\x02\x00\x01", 3);
	image = decode(b, &error);
	g_assert_no_error(error);
	px = pixels_of(image);
	g_assert_cmpuint(px[2], ==, 255);      /* index 2: blue */
	g_assert_cmpuint(px[4], ==, 255);      /* index 0: red */
	g_assert_cmpuint(px[9], ==, 255);      /* index 1: green */

	/* an index past the map */
	b = tga_header(1, 1, 3, 24, 1, 1, 8, 0x20);
	g_byte_array_append(b, map, sizeof(map));
	g_byte_array_append(b, (const guint8 *)"\x09", 1);
	bad = decode(b, &error);
	g_assert_null(bad);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
}

static void
test_grey_and_16_bit(void)
{
	g_autoptr(GrlImage) grey = NULL;
	g_autoptr(GrlImage) high = NULL;
	g_autoptr(GError) error = NULL;
	GByteArray *b;
	const guint8 *px;

	b = tga_header(0, 3, 0, 0, 2, 1, 8, 0x20);
	g_byte_array_append(b, (const guint8 *)"\x40\xc0", 2);
	grey = decode(b, &error);
	g_assert_no_error(error);
	px = pixels_of(grey);
	g_assert_cmpuint(px[0], ==, 0x40);
	g_assert_cmpuint(px[2], ==, 0x40);
	g_assert_cmpuint(px[4], ==, 0xc0);

	/* 16 bit: 5-5-5, pure red = 0x7c00 */
	b = tga_header(0, 2, 0, 0, 1, 1, 16, 0x20);
	g_byte_array_append(b, (const guint8 *)"\x00\x7c", 2);
	high = decode(b, &error);
	g_assert_no_error(error);
	px = pixels_of(high);
	g_assert_cmpuint(px[0], ==, 255);
	g_assert_cmpuint(px[1], ==, 0);
	g_assert_cmpuint(px[2], ==, 0);
}

static void
test_broken(void)
{
	g_autoptr(GError) error = NULL;
	GByteArray *b;
	g_autoptr(GBytes) tiny = g_bytes_new_static("TGA", 3);

	g_assert_null(lf_tga_decode(tiny, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* an unknown image type */
	b = tga_header(0, 7, 0, 0, 1, 1, 24, 0);
	g_byte_array_append(b, (const guint8 *)"\0\0\0", 3);
	g_assert_null(decode(b, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* truncated pixels, and a run that overruns the data */
	b = tga_header(0, 2, 0, 0, 4, 4, 24, 0);
	g_byte_array_append(b, (const guint8 *)"\0\0\0\0\0\0", 6);
	g_assert_null(decode(b, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	b = tga_header(0, 10, 0, 0, 4, 1, 24, 0);
	g_byte_array_append(b, (const guint8 *)"\x83\0", 2);
	g_assert_null(decode(b, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a depth it does not read, and an empty image */
	b = tga_header(0, 2, 0, 0, 1, 1, 12, 0);
	g_assert_null(decode(b, &error));
	g_clear_error(&error);
	b = tga_header(0, 2, 0, 0, 0, 1, 24, 0);
	g_assert_null(decode(b, &error));
	g_clear_error(&error);
}

/* --- NiPixelData --- */

static void
fill_block(
	LfMwPixelData *px,
	guint          format,
	guint          width,
	guint          height,
	guint          bpp,
	guint32       *masks,
	const guint8  *data,
	gsize          size
){
	memset(px, 0, sizeof(*px));
	px->format = format;
	px->width = width;
	px->height = height;
	px->bpp = bpp;
	if (masks != NULL)
		memcpy(px->masks, masks, sizeof(px->masks));
	px->data = g_bytes_new(data, size);
}

static void
test_pixels_masks(void)
{
	LfMwPixelData px;
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *p;
	/* RGBA in file order R, G, B, A with masks of those bytes (little-endian u32) */
	guint32 rgba_masks[4] = { 0x000000ff, 0x0000ff00, 0x00ff0000, 0xff000000 };
	/* BGR 24-bit with the red mask in the high byte */
	guint32 bgr_masks[4] = { 0xff0000, 0x00ff00, 0x0000ff, 0 };
	static const guint8 rgba[] = { 255, 0, 0, 128,   0, 255, 0, 255 };
	static const guint8 bgr[] = { 255, 0, 0,   0, 0, 255 };      /* blue, then red */

	fill_block(&px, 1, 2, 1, 32, rgba_masks, rgba, sizeof(rgba));
	image = lf_mw_pixels_decode(&px, &error);
	g_assert_no_error(error);
	p = pixels_of(image);
	g_assert_cmpuint(p[0], ==, 255);
	g_assert_cmpuint(p[3], ==, 128);
	g_assert_cmpuint(p[5], ==, 255);
	g_clear_object(&image);
	g_bytes_unref(px.data);

	fill_block(&px, 0, 2, 1, 24, bgr_masks, bgr, sizeof(bgr));
	image = lf_mw_pixels_decode(&px, &error);
	g_assert_no_error(error);
	p = pixels_of(image);
	g_assert_cmpuint(p[2], ==, 255);       /* the first pixel is blue */
	g_assert_cmpuint(p[0], ==, 0);
	g_assert_cmpuint(p[4], ==, 255);       /* the second is red */
	g_assert_cmpuint(p[3], ==, 255);       /* no alpha mask: opaque */
	g_clear_object(&image);
	g_bytes_unref(px.data);

	/* no masks: byte order */
	fill_block(&px, 1, 1, 1, 32, NULL, (const guint8 *)"\x01\x02\x03\x04", 4);
	image = lf_mw_pixels_decode(&px, &error);
	g_assert_no_error(error);
	p = pixels_of(image);
	g_assert_cmpuint(p[0], ==, 1);
	g_assert_cmpuint(p[3], ==, 4);
	g_bytes_unref(px.data);
}

static void
test_pixels_palette(void)
{
	LfMwPixelData px;
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GrlImage) bad = NULL;
	g_autoptr(GError) error = NULL;
	GBytes *palette;
	const guint8 *p;
	static const guint8 colours[] = { 255, 0, 0, 10,   0, 255, 0, 20 };

	palette = g_bytes_new(colours, sizeof(colours));
	fill_block(&px, 3, 2, 1, 8, NULL, (const guint8 *)"\x01\x00", 2);
	px.palette = palette;
	image = lf_mw_pixels_decode(&px, &error);
	g_assert_no_error(error);
	p = pixels_of(image);
	g_assert_cmpuint(p[1], ==, 255);       /* index 1: green */
	g_assert_cmpuint(p[3], ==, 20);        /* its alpha (format 3) */
	g_assert_cmpuint(p[4], ==, 255);       /* index 0: red */
	g_bytes_unref(px.data);

	/* format 2 ignores the palette's alpha */
	fill_block(&px, 2, 1, 1, 8, NULL, (const guint8 *)"\x00", 1);
	px.palette = palette;
	g_clear_object(&image);
	image = lf_mw_pixels_decode(&px, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(pixels_of(image)[3], ==, 255);
	g_bytes_unref(px.data);

	/* an index past the palette, and no palette at all */
	fill_block(&px, 3, 1, 1, 8, NULL, (const guint8 *)"\x07", 1);
	px.palette = palette;
	bad = lf_mw_pixels_decode(&px, &error);
	g_assert_null(bad);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	px.palette = NULL;
	g_assert_null(lf_mw_pixels_decode(&px, &error));
	g_clear_error(&error);
	g_bytes_unref(px.data);
	g_bytes_unref(palette);

	/* an unknown format and an empty block */
	fill_block(&px, 9, 1, 1, 8, NULL, (const guint8 *)"\x00", 1);
	g_assert_null(lf_mw_pixels_decode(&px, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	g_bytes_unref(px.data);
	memset(&px, 0, sizeof(px));
	g_assert_null(lf_mw_pixels_decode(&px, &error));
	g_clear_error(&error);
}

static void
test_embedded_registry(void)
{
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(LfMwVfs) vfs = lf_mw_vfs_new();
	g_autoptr(GrlImage) loaded = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	static const guint8 white[4] = { 255, 255, 255, 255 };

	image = grl_image_new_from_pixels(1, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, white);
	name = lf_mw_embedded_register(image);
	g_assert_true(g_str_has_prefix(name, "nif-embedded/"));
	g_assert_true(lf_mw_embedded_lookup(name) == image);
	g_assert_null(lf_mw_embedded_lookup("nif-embedded/999999"));

	/* the texture loader resolves the name like a file */
	loaded = lf_mw_texture_load_image(vfs, name, &error);
	g_assert_no_error(error);
	g_assert_nonnull(loaded);
	g_assert_cmpint(grl_image_get_width(loaded), ==, 1);
	g_assert_null(lf_mw_texture_load_image(vfs, "nif-embedded/999999", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/mw-pixels/tga/true-colour", test_true_colour_bottom_up);
	g_test_add_func("/mw-pixels/tga/alpha", test_alpha_top_down);
	g_test_add_func("/mw-pixels/tga/no-alpha-bits", test_no_alpha_bits_is_opaque);
	g_test_add_func("/mw-pixels/tga/rle", test_rle);
	g_test_add_func("/mw-pixels/tga/colour-mapped", test_colour_mapped);
	g_test_add_func("/mw-pixels/tga/grey-and-16-bit", test_grey_and_16_bit);
	g_test_add_func("/mw-pixels/tga/broken", test_broken);
	g_test_add_func("/mw-pixels/nif/masks", test_pixels_masks);
	g_test_add_func("/mw-pixels/nif/palette", test_pixels_palette);
	g_test_add_func("/mw-pixels/embedded-registry", test_embedded_registry);
	return g_test_run();
}

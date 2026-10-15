/*
 * test-formats-images.c - BSA, palette and TEXTURE reader tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <librefall.h>
#include "fixtures/lf-test-writer.h"

#include <string.h>

/* --- BSA --- */

static GBytes *
str_bytes(const gchar *s)
{
	return g_bytes_new(s, strlen(s));
}

static void
test_bsa_names(void)
{
	g_autoptr(GBytes) a = str_bytes("alpha");
	g_autoptr(GBytes) b = str_bytes("");
	g_autoptr(GBytes) c = str_bytes("charlie!");
	const gchar *names[] = { "GEMSAA01.RMB", "EMPTY.RDB", "LONGNAME1234.R" };
	GBytes *records[3];
	g_autoptr(GBytes) archive = NULL;
	g_autoptr(LfBsaFile) bsa = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) got = NULL;
	guint index;

	records[0] = a;
	records[1] = b;
	records[2] = c;
	archive = lf_tw_bsa_names(3, names, records);

	bsa = lf_bsa_file_new_from_bytes(archive, "BLOCKS.BSA", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_bsa_file_get_count(bsa), ==, 3);
	g_assert_cmpint(lf_bsa_file_get_directory_type(bsa), ==, LF_BSA_DIRECTORY_NAME);
	g_assert_cmpstr(lf_bsa_file_get_record_name(bsa, 0), ==, "GEMSAA01.RMB");
	g_assert_cmpstr(lf_bsa_file_get_record_name(bsa, 2), ==, "LONGNAME1234.R");
	g_assert_cmpuint(lf_bsa_file_get_record_size(bsa, 1), ==, 0);
	g_assert_null(lf_bsa_file_get_record_name(bsa, 3));
	g_assert_null(lf_bsa_file_get_record(bsa, 3));

	g_assert_true(lf_bsa_file_find_by_name(bsa, "gemsaa01.rmb", &index));
	g_assert_cmpuint(index, ==, 0);
	g_assert_false(lf_bsa_file_find_by_name(bsa, "nope", NULL));
	g_assert_false(lf_bsa_file_find_by_id(bsa, 0, NULL));

	got = lf_bsa_file_get_record(bsa, 2);
	g_assert_cmpmem(g_bytes_get_data(got, NULL), g_bytes_get_size(got), "charlie!", 8);
}

static void
test_bsa_numbers(void)
{
	g_autoptr(GBytes) a = str_bytes("model-a");
	g_autoptr(GBytes) b = str_bytes("model-bb");
	guint32 ids[] = { 456, 70000 };
	GBytes *records[2];
	g_autoptr(GBytes) archive = NULL;
	g_autoptr(LfBsaFile) bsa = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) got = NULL;
	guint index;

	records[0] = a;
	records[1] = b;
	archive = lf_tw_bsa_numbers(2, ids, records);

	bsa = lf_bsa_file_new_from_bytes(archive, "ARCH3D.BSA", &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_bsa_file_get_directory_type(bsa), ==, LF_BSA_DIRECTORY_NUMBER);
	g_assert_cmpuint(lf_bsa_file_get_record_id(bsa, 1), ==, 70000);
	g_assert_cmpstr(lf_bsa_file_get_record_name(bsa, 1), ==, "70000");
	g_assert_true(lf_bsa_file_find_by_id(bsa, 70000, &index));
	g_assert_cmpuint(index, ==, 1);

	got = lf_bsa_file_get_record(bsa, 1);
	g_assert_cmpmem(g_bytes_get_data(got, NULL), g_bytes_get_size(got), "model-bb", 8);
}

static void
test_bsa_malformed(void)
{
	static const guint8 tiny[] = { 0x01 };
	static const guint8 bad_type[] = { 0x00, 0x00, 0x00, 0x03 };
	static const guint8 negative[] = { 0xff, 0xff, 0x00, 0x01 };
	/* claims 1000 records in a 4-byte file */
	static const guint8 huge[] = { 0xe8, 0x03, 0x00, 0x01 };
	const guint8 *cases[4];
	gsize sizes[4];
	guint i;
	GByteArray *b;
	g_autoptr(GBytes) overrun = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfBsaFile) bsa = NULL;

	cases[0] = tiny;     sizes[0] = sizeof(tiny);
	cases[1] = bad_type; sizes[1] = sizeof(bad_type);
	cases[2] = negative; sizes[2] = sizeof(negative);
	cases[3] = huge;     sizes[3] = sizeof(huge);

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(GError) local = NULL;
		g_autoptr(LfBsaFile) result = NULL;

		bytes = g_bytes_new_static(cases[i], sizes[i]);
		result = lf_bsa_file_new_from_bytes(bytes, "BAD.BSA", &local);
		g_assert_null(result);
		g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
	}

	/* a directory entry whose size runs past the data region */
	b = g_byte_array_new();
	lf_tw_i16(b, 1);
	lf_tw_u16(b, 0x0200);
	lf_tw_zeros(b, 4);
	lf_tw_u32(b, 1);
	lf_tw_i32(b, 5);
	overrun = g_byte_array_free_to_bytes(b);
	bsa = lf_bsa_file_new_from_bytes(overrun, "OVERRUN.BSA", &error);
	g_assert_null(bsa);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* --- palette --- */

static void
test_palette(void)
{
	guint8 raw[776];
	g_autoptr(GBytes) pal_bytes = NULL;
	g_autoptr(GBytes) col_bytes = NULL;
	g_autoptr(LfPalette) pal = NULL;
	g_autoptr(LfPalette) col = NULL;
	g_autoptr(LfPalette) scaled = NULL;
	g_autoptr(LfPalette) gray = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) wrong = NULL;
	guint8 r;
	guint8 g;
	guint8 b;
	guint i;

	for (i = 0; i < 776; i++)
		raw[i] = (guint8)(i % 64);

	pal_bytes = g_bytes_new(raw, 768);
	pal = lf_palette_new_from_bytes(pal_bytes, 1, &error);
	g_assert_no_error(error);
	lf_palette_get_color(pal, 1, &r, &g, &b);
	g_assert_cmpuint(r, ==, 3);
	g_assert_cmpuint(g, ==, 4);
	g_assert_cmpuint(b, ==, 5);

	/* COL files carry an 8-byte header */
	col_bytes = g_bytes_new(raw, 776);
	col = lf_palette_new_from_bytes(col_bytes, 1, &error);
	g_assert_no_error(error);
	lf_palette_get_color(col, 0, &r, NULL, NULL);
	g_assert_cmpuint(r, ==, 8);

	/* 6-bit palettes are scaled */
	scaled = lf_palette_new_from_bytes(pal_bytes, 4, &error);
	lf_palette_get_color(scaled, 1, &r, NULL, NULL);
	g_assert_cmpuint(r, ==, 12);

	gray = lf_palette_new_grayscale();
	lf_palette_get_color(gray, 200, &r, &g, &b);
	g_assert_cmpuint(r, ==, 200);
	g_assert_cmpuint(b, ==, 200);

	wrong = g_bytes_new(raw, 100);
	g_assert_null(lf_palette_new_from_bytes(wrong, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* --- TEXTURE --- */

/*
 * build_texture:
 * Three records exercising each storage form:
 *   0: uncompressed 3x2, rows on a 256-byte stride
 *   1: row-RLE 4x2 (row 0 RLE: run of 7 then literal 8 9; row 1 raw)
 *   2: uncompressed 2-frame animation with transparent runs
 */
static GBytes *
build_texture(void)
{
	GByteArray *b;
	gsize rec_pos[3];
	gsize data_start;
	gsize row0;
	gsize row1;
	guint i;

	b = g_byte_array_new();
	lf_tw_i16(b, 3);
	lf_tw_fixed(b, "test archive", 24);
	g_assert_cmpuint(b->len, ==, 26);

	/* record headers: offsets patched later */
	for (i = 0; i < 3; i++) {
		lf_tw_i16(b, 0);
		lf_tw_i32(b, 0);
		lf_tw_i16(b, 0);
		lf_tw_i32(b, 0);
		lf_tw_zeros(b, 8);
	}

	/* record 0: uncompressed single frame */
	rec_pos[0] = b->len;
	lf_tw_i16(b, 1); lf_tw_i16(b, 2);     /* offset x/y */
	lf_tw_i16(b, 3); lf_tw_i16(b, 2);     /* width/height */
	lf_tw_u16(b, 0x0000);                 /* compression */
	lf_tw_u32(b, 0);                      /* size */
	lf_tw_u32(b, 28);                     /* data offset */
	lf_tw_i16(b, 1);                      /* normal */
	lf_tw_u16(b, 1);                      /* frames */
	lf_tw_i16(b, 0);
	lf_tw_i16(b, 256); lf_tw_i16(b, -16); /* scale */
	data_start = b->len;
	lf_tw_bytes(b, "\x01\x02\x03", 3);
	lf_tw_zeros(b, 253);
	lf_tw_bytes(b, "\x04\x05\x06", 3);
	lf_tw_zeros(b, 253);
	g_assert_cmpuint(data_start - rec_pos[0], ==, 28);

	/* record 1: row RLE */
	rec_pos[1] = b->len;
	lf_tw_i16(b, 0); lf_tw_i16(b, 0);
	lf_tw_i16(b, 4); lf_tw_i16(b, 2);
	lf_tw_u16(b, 0x0108);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 28);
	lf_tw_i16(b, 1);
	lf_tw_u16(b, 1);
	lf_tw_i16(b, 0);
	lf_tw_i16(b, 0); lf_tw_i16(b, 0);
	/* row headers (offsets relative to the record) */
	lf_tw_u16(b, 0); lf_tw_u16(b, 0x8000);
	lf_tw_u16(b, 0); lf_tw_u16(b, 0x0000);
	row0 = b->len - rec_pos[1];
	lf_tw_u16(b, 4);                      /* row width */
	lf_tw_i16(b, -2); lf_tw_u8(b, 7);     /* run: 7 7 */
	lf_tw_i16(b, 2); lf_tw_bytes(b, "\x08\x09", 2);
	row1 = b->len - rec_pos[1];
	lf_tw_bytes(b, "\x0a\x0b\x0c\x0d", 4);
	lf_tw_patch_u16(b, rec_pos[1] + 28 + 0, (guint16)row0);
	lf_tw_patch_u16(b, rec_pos[1] + 28 + 4, (guint16)row1);

	/* record 2: two frames, per-frame size and transparent runs */
	rec_pos[2] = b->len;
	lf_tw_i16(b, 0); lf_tw_i16(b, 0);
	lf_tw_i16(b, 3); lf_tw_i16(b, 1);
	lf_tw_u16(b, 0x0000);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 28);
	lf_tw_i16(b, 1);
	lf_tw_u16(b, 2);
	lf_tw_i16(b, 0);
	lf_tw_i16(b, 0); lf_tw_i16(b, 0);
	lf_tw_u32(b, 8);                      /* frame 0 offset */
	lf_tw_u32(b, 8 + 4 + 4);              /* frame 1 offset */
	/* frame 0: 3x1, one transparent then 2 opaque */
	lf_tw_i16(b, 3); lf_tw_i16(b, 1);
	lf_tw_u8(b, 1); lf_tw_u8(b, 2); lf_tw_bytes(b, "\x21\x22", 2);
	/* frame 1: 3x1, all opaque */
	lf_tw_i16(b, 3); lf_tw_i16(b, 1);
	lf_tw_u8(b, 0); lf_tw_u8(b, 3); lf_tw_bytes(b, "\x31\x32\x33", 3);

	for (i = 0; i < 3; i++)
		lf_tw_patch_u32(b, 26 + i * 20 + 2, (guint32)rec_pos[i]);

	return g_byte_array_free_to_bytes(b);
}

static void
assert_pixels(
	LfIndexedImage *image,
	guint           width,
	guint           height,
	const gchar    *expected
){
	GBytes *pixels;

	g_assert_cmpuint(lf_indexed_image_get_width(image), ==, width);
	g_assert_cmpuint(lf_indexed_image_get_height(image), ==, height);
	pixels = lf_indexed_image_get_pixels(image);
	g_assert_cmpmem(g_bytes_get_data(pixels, NULL), g_bytes_get_size(pixels),
	                expected, (gsize)width * height);
}

static void
test_texture_records(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfTextureFile) tex = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfIndexedImage) raw = NULL;
	g_autoptr(LfIndexedImage) rle = NULL;
	g_autoptr(LfIndexedImage) f0 = NULL;
	g_autoptr(LfIndexedImage) f1 = NULL;
	gint x;
	gint y;

	bytes = build_texture();
	tex = lf_texture_file_new_from_bytes(bytes, "TEXTURE.210", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_texture_file_get_description(tex), ==, "test archive");
	g_assert_cmpuint(lf_texture_file_get_record_count(tex), ==, 3);
	g_assert_cmpuint(lf_texture_file_get_frame_count(tex, 2), ==, 2);

	g_assert_true(lf_texture_file_get_offset(tex, 0, &x, &y));
	g_assert_cmpint(x, ==, 1);
	g_assert_cmpint(y, ==, 2);
	g_assert_true(lf_texture_file_get_scale(tex, 0, &x, &y));
	g_assert_cmpint(x, ==, 256);
	g_assert_cmpint(y, ==, -16);

	raw = lf_texture_file_get_frame(tex, 0, 0, &error);
	g_assert_no_error(error);
	assert_pixels(raw, 3, 2, "\x01\x02\x03\x04\x05\x06");

	rle = lf_texture_file_get_frame(tex, 1, 0, &error);
	g_assert_no_error(error);
	assert_pixels(rle, 4, 2, "\x07\x07\x08\x09\x0a\x0b\x0c\x0d");

	f0 = lf_texture_file_get_frame(tex, 2, 0, &error);
	g_assert_no_error(error);
	assert_pixels(f0, 3, 1, "\x00\x21\x22");
	f1 = lf_texture_file_get_frame(tex, 2, 1, &error);
	g_assert_no_error(error);
	assert_pixels(f1, 3, 1, "\x31\x32\x33");

	g_assert_null(lf_texture_file_get_frame(tex, 2, 2, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_texture_solid(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfTextureFile) a = NULL;
	g_autoptr(LfTextureFile) b = NULL;
	g_autoptr(LfIndexedImage) img_a = NULL;
	g_autoptr(LfIndexedImage) img_b = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *p;
	guint w;

	/* the solid archives reuse the record table; pixels are generated */
	bytes = build_texture();
	a = lf_texture_file_new_from_bytes(bytes, "/x/texture.000", &error);
	g_assert_no_error(error);
	b = lf_texture_file_new_from_bytes(bytes, "TEXTURE.001", &error);
	g_assert_no_error(error);

	g_assert_true(lf_texture_file_get_size(a, 2, &w, NULL));
	g_assert_cmpuint(w, ==, LF_TEXTURE_SOLID_SIZE);
	g_assert_cmpuint(lf_texture_file_get_frame_count(a, 2), ==, 1);

	img_a = lf_texture_file_get_frame(a, 2, 0, &error);
	img_b = lf_texture_file_get_frame(b, 2, 0, &error);
	g_assert_no_error(error);
	p = (const guint8 *)g_bytes_get_data(lf_indexed_image_get_pixels(img_a), NULL);
	g_assert_cmpuint(p[0], ==, 2);
	g_assert_cmpuint(p[1023], ==, 2);
	p = (const guint8 *)g_bytes_get_data(lf_indexed_image_get_pixels(img_b), NULL);
	g_assert_cmpuint(p[0], ==, 130);
}

/* every prefix of a valid file must fail cleanly or decode, never crash */
static void
test_texture_truncation(void)
{
	g_autoptr(GBytes) full = NULL;
	gsize size;
	gsize cut;

	full = build_texture();
	size = g_bytes_get_size(full);

	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfTextureFile) tex = NULL;
		guint r;

		part = g_bytes_new_from_bytes(full, 0, cut);
		tex = lf_texture_file_new_from_bytes(part, "TEXTURE.210", NULL);
		if (tex == NULL)
			continue;

		for (r = 0; r < lf_texture_file_get_record_count(tex); r++) {
			guint f;

			for (f = 0; f < lf_texture_file_get_frame_count(tex, r); f++) {
				g_autoptr(LfIndexedImage) img = NULL;
				g_autoptr(GError) error = NULL;

				img = lf_texture_file_get_frame(tex, r, f, &error);
				g_assert_true((img == NULL) == (error != NULL));
			}
		}
	}
}

static void
test_texture_corrupt_rle(void)
{
	g_autoptr(GBytes) good = NULL;
	g_autoptr(GBytes) bad = NULL;
	g_autoptr(LfTextureFile) tex = NULL;
	g_autoptr(LfIndexedImage) img = NULL;
	g_autoptr(GError) error = NULL;
	GByteArray *copy;
	const guint8 *data;
	gsize size;
	gsize i;

	good = build_texture();
	data = (const guint8 *)g_bytes_get_data(good, &size);
	copy = g_byte_array_new();
	g_byte_array_append(copy, data, (guint)size);

	/* turn the RLE run probe (-2) into a zero probe: DFU would spin
	 * forever on this; librefall must report corrupt data */
	for (i = 0; i + 3 < size; i++) {
		if (data[i] == 0xfe && data[i + 1] == 0xff && data[i + 2] == 0x07) {
			copy->data[i] = 0;
			copy->data[i + 1] = 0;
			break;
		}
	}
	bad = g_byte_array_free_to_bytes(copy);

	tex = lf_texture_file_new_from_bytes(bad, "TEXTURE.210", &error);
	g_assert_no_error(error);
	img = lf_texture_file_get_frame(tex, 1, 0, &error);
	g_assert_null(img);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_texture_names(void)
{
	g_assert_cmpint(lf_texture_file_archive_from_name("TEXTURE.210"), ==, 210);
	g_assert_cmpint(lf_texture_file_archive_from_name("/a/b/texture.007"), ==, 7);
	g_assert_cmpint(lf_texture_file_archive_from_name("TEXTURE.21"), ==, -1);
	g_assert_cmpint(lf_texture_file_archive_from_name("TEXTURE.ABC"), ==, -1);
	g_assert_cmpint(lf_texture_file_archive_from_name("ARCH3D.BSA"), ==, -1);
	g_assert_true(lf_texture_file_is_spectral_archive(273));
	g_assert_false(lf_texture_file_is_spectral_archive(274));
}

static void
test_indexed_to_rgba(void)
{
	static const guint8 px[] = { 0, 1, 2, 3 };
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfIndexedImage) img = NULL;
	g_autoptr(LfPalette) gray = NULL;
	g_autoptr(GBytes) rgba = NULL;
	const guint8 *out;

	bytes = g_bytes_new_static(px, sizeof(px));
	g_assert_null(lf_indexed_image_new(3, 1, bytes));
	img = lf_indexed_image_new(2, 2, bytes);
	gray = lf_palette_new_grayscale();
	rgba = lf_indexed_image_to_rgba(img, gray, LF_TRANSPARENT_INDEX);

	out = (const guint8 *)g_bytes_get_data(rgba, NULL);
	g_assert_cmpuint(g_bytes_get_size(rgba), ==, 16);
	g_assert_cmpuint(out[3], ==, 0);     /* index 0 transparent */
	g_assert_cmpuint(out[7], ==, 255);
	g_assert_cmpuint(out[12], ==, 3);
}

/* a header-only archive (real TEXTURE.215/217): one record at EOF */
static GBytes *
build_header_only_texture(gint32 record_offset)
{
	GByteArray *b;

	b = g_byte_array_new();
	lf_tw_i16(b, 1);
	lf_tw_fixed(b, "Town People", 24);
	lf_tw_i16(b, 0);
	lf_tw_i32(b, record_offset);
	lf_tw_i16(b, 0);
	lf_tw_i32(b, 0);
	lf_tw_zeros(b, 8);
	g_assert_cmpuint(b->len, ==, 46);
	return g_byte_array_free_to_bytes(b);
}

static void
test_texture_header_only(void)
{
	g_autoptr(GBytes) empty = NULL;
	g_autoptr(GBytes) beyond = NULL;
	g_autoptr(LfTextureFile) tex = NULL;
	g_autoptr(LfTextureFile) bad = NULL;
	g_autoptr(LfIndexedImage) img = NULL;
	g_autoptr(GError) error = NULL;

	empty = build_header_only_texture(46);
	tex = lf_texture_file_new_from_bytes(empty, "TEXTURE.215", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_texture_file_get_record_count(tex), ==, 1);
	g_assert_cmpuint(lf_texture_file_get_frame_count(tex, 0), ==, 0);

	/* the record exists but has no frames to read */
	img = lf_texture_file_get_frame(tex, 0, 0, &error);
	g_assert_null(img);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* an offset past the end is still corrupt */
	beyond = build_header_only_texture(47);
	bad = lf_texture_file_new_from_bytes(beyond, "TEXTURE.215", &error);
	g_assert_null(bad);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/formats/bsa/names", test_bsa_names);
	g_test_add_func("/formats/bsa/numbers", test_bsa_numbers);
	g_test_add_func("/formats/bsa/malformed", test_bsa_malformed);
	g_test_add_func("/formats/palette", test_palette);
	g_test_add_func("/formats/texture/records", test_texture_records);
	g_test_add_func("/formats/texture/solid", test_texture_solid);
	g_test_add_func("/formats/texture/truncation", test_texture_truncation);
	g_test_add_func("/formats/texture/corrupt-rle", test_texture_corrupt_rle);
	g_test_add_func("/formats/texture/names", test_texture_names);
	g_test_add_func("/formats/texture/header-only", test_texture_header_only);
	g_test_add_func("/formats/indexed-image/to-rgba", test_indexed_to_rgba);

	return g_test_run();
}

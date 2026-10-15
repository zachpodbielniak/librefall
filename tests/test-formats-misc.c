/*
 * test-formats-misc.c - IMG, CIF/RCI, SKY, SND, FNT, TEXT.RSC and
 * FLATS.CFG reader tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <librefall.h>
#include "fixtures/lf-test-writer.h"

#include <string.h>

/* --- helpers --- */

static const guint8 *
image_pixels(LfIndexedImage *image)
{
	return (const guint8 *)g_bytes_get_data(lf_indexed_image_get_pixels(image), NULL);
}

static GBytes *
corrupt_copy(
	GBytes *good,
	gsize   offset,
	guint8  value
){
	GByteArray *copy;

	copy = g_byte_array_new();
	g_byte_array_append(copy, g_bytes_get_data(good, NULL), (guint)g_bytes_get_size(good));
	copy->data[offset] = value;
	return g_byte_array_free_to_bytes(copy);
}

/* --- IMG --- */

static GBytes *
build_img_raw(void)
{
	GByteArray *b;
	guint8 px[] = { 1, 2, 3, 4, 5, 6 };

	b = g_byte_array_new();
	lf_tw_img_header(b, -3, 7, 3, 2, 0, 6);
	lf_tw_bytes(b, px, sizeof(px));
	return g_byte_array_free_to_bytes(b);
}

/* 4x2: a run of four 9s, then four literals */
static GBytes *
build_img_rle(void)
{
	GByteArray *b;
	guint8 rle[] = { 0x83, 9, 3, 10, 11, 12, 13 };

	b = g_byte_array_new();
	lf_tw_img_header(b, 0, 0, 4, 2, 2, sizeof(rle));
	lf_tw_bytes(b, rle, sizeof(rle));
	return g_byte_array_free_to_bytes(b);
}

static GBytes *
build_img_palettized(void)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_img_header(b, 0, 0, 2, 2, 0, 4);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 1);
	lf_tw_u8(b, 2);
	lf_tw_u8(b, 3);
	for (i = 0; i < 256; i++) {
		lf_tw_u8(b, 10);
		lf_tw_u8(b, 63);
		lf_tw_u8(b, 70);   /* * 4 wraps to 24 */
	}
	return g_byte_array_free_to_bytes(b);
}

static void
test_img_raw(void)
{
	g_autoptr(GBytes) bytes = build_img_raw();
	g_autoptr(LfImgFile) img = NULL;
	g_autoptr(LfIndexedImage) image = NULL;
	g_autoptr(GError) error = NULL;
	gint x;
	gint y;

	img = lf_img_file_new_from_bytes(bytes, "/some/dir/MENU00I0.IMG", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_img_file_get_filename(img), ==, "MENU00I0.IMG");
	g_assert_false(lf_img_file_is_headerless(img));
	g_assert_false(lf_img_file_is_palettized(img));
	g_assert_null(lf_img_file_get_palette(img));
	g_assert_cmpstr(lf_img_file_get_palette_name(img), ==, "ART_PAL.COL");
	g_assert_cmpuint(lf_img_file_get_width(img), ==, 3);
	g_assert_cmpuint(lf_img_file_get_height(img), ==, 2);
	g_assert_cmpuint(lf_img_file_get_compression(img), ==, 0);
	lf_img_file_get_offset(img, &x, &y);
	g_assert_cmpint(x, ==, -3);
	g_assert_cmpint(y, ==, 7);

	image = lf_img_file_get_image(img);
	g_assert_cmpmem(image_pixels(image), 6, "\1\2\3\4\5\6", 6);
}

static void
test_img_rle(void)
{
	g_autoptr(GBytes) bytes = build_img_rle();
	g_autoptr(LfImgFile) img = NULL;
	g_autoptr(LfIndexedImage) image = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 expect[] = { 9, 9, 9, 9, 10, 11, 12, 13 };

	img = lf_img_file_new_from_bytes(bytes, "RLE.IMG", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_img_file_get_compression(img), ==, 2);
	image = lf_img_file_get_image(img);
	g_assert_cmpuint(lf_indexed_image_get_width(image), ==, 4);
	g_assert_cmpmem(image_pixels(image), 8, expect, 8);
}

static void
test_img_headerless(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfImgFile) img = NULL;
	g_autoptr(LfIndexedImage) image = NULL;
	g_autoptr(GError) error = NULL;
	guint8 data[44];
	guint i;
	gint x;
	gint y;

	for (i = 0; i < sizeof(data); i++)
		data[i] = (guint8)i;
	bytes = g_bytes_new(data, sizeof(data));

	/* 44 bytes is the 22x22 entry of the length table */
	img = lf_img_file_new_from_bytes(bytes, "icon.img", &error);
	g_assert_no_error(error);
	g_assert_true(lf_img_file_is_headerless(img));
	g_assert_cmpuint(lf_img_file_get_width(img), ==, 22);
	g_assert_cmpuint(lf_img_file_get_height(img), ==, 22);
	lf_img_file_get_offset(img, &x, &y);
	g_assert_cmpint(x, ==, 0);
	g_assert_cmpint(y, ==, 0);
	image = lf_img_file_get_image(img);
	g_assert_cmpuint(image_pixels(image)[43], ==, 43);
}

static void
test_img_palettized(void)
{
	g_autoptr(GBytes) bytes = build_img_palettized();
	g_autoptr(LfImgFile) img = NULL;
	g_autoptr(GError) error = NULL;
	LfPalette *palette;
	guint8 r;
	guint8 g;
	guint8 b;

	img = lf_img_file_new_from_bytes(bytes, "titl00i0.img", &error);
	g_assert_no_error(error);
	g_assert_true(lf_img_file_is_palettized(img));
	g_assert_null(lf_img_file_get_palette_name(img));
	palette = lf_img_file_get_palette(img);
	g_assert_nonnull(palette);
	lf_palette_get_color(palette, 200, &r, &g, &b);
	g_assert_cmpuint(r, ==, 40);
	g_assert_cmpuint(g, ==, 252);
	g_assert_cmpuint(b, ==, 24);
}

static void
test_img_palette_names(void)
{
	g_autoptr(GBytes) bytes = build_img_raw();
	g_autoptr(LfImgFile) img = NULL;
	g_autoptr(GError) error = NULL;

	g_assert_cmpstr(lf_img_file_palette_name_for("FMAP0I05.IMG"), ==, "FMAP_PAL.COL");
	g_assert_cmpstr(lf_img_file_palette_name_for("nite00i0.img"), ==, "NIGHTSKY.COL");
	g_assert_cmpstr(lf_img_file_palette_name_for("DANK02I0.IMG"), ==, "DANKBMAP.COL");
	g_assert_cmpstr(lf_img_file_palette_name_for("/x/TMAP00I0.IMG"), ==, "MAP.PAL");
	g_assert_cmpstr(lf_img_file_palette_name_for("CHAR00I0.IMG"), ==, "ART_PAL.COL");
	g_assert_null(lf_img_file_palette_name_for("DIE_00I0.IMG"));
	g_assert_true(lf_img_file_filename_has_palette("pick03i0.img"));
	g_assert_false(lf_img_file_filename_has_palette("PICK01I0.IMG"));
	g_assert_false(lf_img_file_is_filename_supported("FMAP0I16.IMG"));
	g_assert_true(lf_img_file_is_filename_supported("FMAP0I15.IMG"));

	img = lf_img_file_new_from_bytes(bytes, "fmap0i00.img", &error);
	g_assert_null(img);
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
}

/* every prefix either loads or fails with INVALID_DATA, never crashes */
static void
check_img_prefixes(
	GBytes      *good,
	const gchar *name
){
	gsize size;
	gsize cut;

	size = g_bytes_get_size(good);
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfImgFile) img = NULL;
		g_autoptr(GError) local = NULL;

		part = g_bytes_new_from_bytes(good, 0, cut);
		img = lf_img_file_new_from_bytes(part, name, &local);
		if (img == NULL)
			g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

static void
test_img_malformed(void)
{
	g_autoptr(GBytes) raw = build_img_raw();
	g_autoptr(GBytes) rle = build_img_rle();
	g_autoptr(GBytes) pal = build_img_palettized();
	g_autoptr(GBytes) bad_width = NULL;
	g_autoptr(GBytes) bad_run = NULL;
	g_autoptr(LfImgFile) img = NULL;
	g_autoptr(GError) error = NULL;

	check_img_prefixes(raw, "MENU00I0.IMG");
	check_img_prefixes(rle, "RLE.IMG");
	check_img_prefixes(pal, "TITL00I0.IMG");

	/* negative width */
	bad_width = corrupt_copy(raw, 5, 0x80);
	img = lf_img_file_new_from_bytes(bad_width, "MENU00I0.IMG", &error);
	g_assert_null(img);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a run of 128 overflows the 8-pixel image */
	bad_run = corrupt_copy(rle, 12, 0xff);
	img = lf_img_file_new_from_bytes(bad_run, "RLE.IMG", &error);
	g_assert_null(img);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* --- CIF / RCI --- */

static GBytes *
build_cif_images(void)
{
	GByteArray *b;
	guint8 raw[] = { 1, 2, 3, 4 };
	guint8 rle[] = { 0x82, 7, 1, 8, 9 };

	b = g_byte_array_new();
	lf_tw_img_header(b, 5, -6, 2, 2, 0, sizeof(raw));
	lf_tw_bytes(b, raw, sizeof(raw));
	lf_tw_img_header(b, 0, 0, 5, 1, 2, sizeof(rle));
	lf_tw_bytes(b, rle, sizeof(rle));
	return g_byte_array_free_to_bytes(b);
}

/*
 * append_weapon_anim:
 * A 4x2 animation of @frames frames: even frames are one run of 8,
 * odd frames 8 literals.
 */
static void
append_weapon_anim(
	GByteArray *b,
	guint       frames,
	guint8      base
){
	gsize start;
	guint16 offset;
	guint i;

	start = b->len;
	lf_tw_u16(b, 4);
	lf_tw_u16(b, 2);
	lf_tw_u16(b, 3);
	lf_tw_i16(b, -5);
	lf_tw_i16(b, 7);
	lf_tw_i16(b, 0);

	offset = 76;
	for (i = 0; i < LF_CIF_WEAPON_MAX_FRAMES; i++) {
		if (i < frames) {
			lf_tw_u16(b, offset);
			offset = (guint16)(offset + (i % 2 == 0 ? 2 : 9));
		} else {
			lf_tw_u16(b, 0);
		}
	}
	lf_tw_u16(b, offset);   /* total size */

	for (i = 0; i < frames; i++) {
		if (i % 2 == 0) {
			lf_tw_u8(b, 0x87);
			lf_tw_u8(b, (guint8)(base + i));
		} else {
			guint j;

			lf_tw_u8(b, 7);
			for (j = 0; j < 8; j++)
				lf_tw_u8(b, (guint8)(base + j));
		}
	}
	g_assert_cmpuint(b->len - start, ==, offset);
}

static GBytes *
build_weapon(gboolean wielding)
{
	GByteArray *b;
	guint8 raw[] = { 4, 3, 2, 1, 0, 9 };

	b = g_byte_array_new();
	if (wielding) {
		lf_tw_img_header(b, 1, 2, 3, 2, 0, sizeof(raw));
		lf_tw_bytes(b, raw, sizeof(raw));
	}
	append_weapon_anim(b, 3, 20);
	append_weapon_anim(b, 1, 40);
	return g_byte_array_free_to_bytes(b);
}

static void
test_cif_images(void)
{
	g_autoptr(GBytes) bytes = build_cif_images();
	g_autoptr(LfCifRciFile) cif = NULL;
	g_autoptr(LfIndexedImage) a = NULL;
	g_autoptr(LfIndexedImage) b = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 expect[] = { 7, 7, 7, 8, 9 };
	guint w;
	guint h;
	gint x;
	gint y;

	cif = lf_cif_rci_file_new_from_bytes(bytes, "INVE00I0.CIF", &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_cif_rci_file_get_layout(cif), ==, LF_CIF_RCI_LAYOUT_IMAGES);
	g_assert_cmpuint(lf_cif_rci_file_get_record_count(cif), ==, 2);
	g_assert_cmpuint(lf_cif_rci_file_get_frame_count(cif, 1), ==, 1);
	g_assert_cmpuint(lf_cif_rci_file_get_frame_count(cif, 2), ==, 0);
	g_assert_true(lf_cif_rci_file_get_offset(cif, 0, &x, &y));
	g_assert_cmpint(x, ==, 5);
	g_assert_cmpint(y, ==, -6);
	g_assert_true(lf_cif_rci_file_get_size(cif, 1, &w, &h));
	g_assert_cmpuint(w, ==, 5);
	g_assert_cmpuint(h, ==, 1);
	g_assert_false(lf_cif_rci_file_get_size(cif, 2, NULL, NULL));
	g_assert_false(lf_cif_rci_file_get_weapon_info(cif, 0, NULL, NULL, NULL));

	a = lf_cif_rci_file_get_frame(cif, 0, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpmem(image_pixels(a), 4, "\1\2\3\4", 4);
	b = lf_cif_rci_file_get_frame(cif, 1, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpmem(image_pixels(b), 5, expect, 5);

	g_assert_null(lf_cif_rci_file_get_frame(cif, 0, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_cif_rci_file_get_frame(cif, 2, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_cif_grid(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfCifRciFile) rci = NULL;
	g_autoptr(LfCifRciFile) unknown = NULL;
	g_autoptr(LfCifRciFile) faces = NULL;
	g_autoptr(LfIndexedImage) image = NULL;
	g_autoptr(GError) error = NULL;
	GByteArray *b;
	guint i;

	/* two 32x16 buttons plus 5 trailing bytes, which are ignored */
	b = g_byte_array_new();
	for (i = 0; i < 2 * 32 * 16 + 5; i++)
		lf_tw_u8(b, (guint8)(i / 512));
	bytes = g_byte_array_free_to_bytes(b);

	rci = lf_cif_rci_file_new_from_bytes(bytes, "buttons.rci", &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_cif_rci_file_get_layout(rci), ==, LF_CIF_RCI_LAYOUT_GRID);
	g_assert_cmpuint(lf_cif_rci_file_get_record_count(rci), ==, 2);
	image = lf_cif_rci_file_get_frame(rci, 1, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_indexed_image_get_width(image), ==, 32);
	g_assert_cmpuint(lf_indexed_image_get_height(image), ==, 16);
	g_assert_cmpuint(image_pixels(image)[0], ==, 1);

	/* DFU: an RCI it has no size for loads with no records */
	unknown = lf_cif_rci_file_new_from_bytes(bytes, "MYSTERY.RCI", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_cif_rci_file_get_record_count(unknown), ==, 0);

	/* FACES.CIF is an RCI of 64x64 faces: 1029 bytes hold none */
	faces = lf_cif_rci_file_new_from_bytes(bytes, "FACES.CIF", &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_cif_rci_file_get_layout(faces), ==, LF_CIF_RCI_LAYOUT_GRID);
	g_assert_cmpuint(lf_cif_rci_file_get_record_count(faces), ==, 0);
}

static void
test_cif_weapon(void)
{
	g_autoptr(GBytes) bytes = build_weapon(TRUE);
	g_autoptr(GBytes) bow_bytes = build_weapon(FALSE);
	g_autoptr(LfCifRciFile) cif = NULL;
	g_autoptr(LfCifRciFile) bow = NULL;
	g_autoptr(GError) error = NULL;
	guint w;
	guint h;
	guint last_w;
	gint x;
	gint last_y;
	guint f;

	cif = lf_cif_rci_file_new_from_bytes(bytes, "WEAPON04.CIF", &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_cif_rci_file_get_layout(cif), ==, LF_CIF_RCI_LAYOUT_WEAPON);
	g_assert_cmpuint(lf_cif_rci_file_get_record_count(cif), ==, 3);
	g_assert_cmpint(lf_cif_rci_file_get_record_type(cif, 0), ==, LF_CIF_RECORD_IMAGE);
	g_assert_cmpint(lf_cif_rci_file_get_record_type(cif, 1), ==, LF_CIF_RECORD_WEAPON_ANIM);
	g_assert_cmpuint(lf_cif_rci_file_get_frame_count(cif, 1), ==, 3);
	g_assert_cmpuint(lf_cif_rci_file_get_frame_count(cif, 2), ==, 1);
	g_assert_true(lf_cif_rci_file_get_size(cif, 1, &w, &h));
	g_assert_cmpuint(w, ==, 4);
	g_assert_cmpuint(h, ==, 2);
	g_assert_true(lf_cif_rci_file_get_weapon_info(cif, 1, &last_w, &x, &last_y));
	g_assert_cmpuint(last_w, ==, 3);
	g_assert_cmpint(x, ==, -5);
	g_assert_cmpint(last_y, ==, 7);
	g_assert_true(lf_cif_rci_file_get_offset(cif, 1, &x, &last_y));
	g_assert_cmpint(x, ==, 0);

	for (f = 0; f < 3; f++) {
		g_autoptr(LfIndexedImage) image = NULL;
		const guint8 *px;

		image = lf_cif_rci_file_get_frame(cif, 1, f, &error);
		g_assert_no_error(error);
		px = image_pixels(image);
		if (f % 2 == 0) {
			g_assert_cmpuint(px[0], ==, 20 + f);
			g_assert_cmpuint(px[7], ==, 20 + f);
		} else {
			g_assert_cmpuint(px[0], ==, 20);
			g_assert_cmpuint(px[7], ==, 27);
		}
	}

	/* WEAPON09.CIF (the bow) has no wielding image */
	bow = lf_cif_rci_file_new_from_bytes(bow_bytes, "weapon09.cif", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_cif_rci_file_get_record_count(bow), ==, 2);
	g_assert_cmpint(lf_cif_rci_file_get_record_type(bow, 0), ==, LF_CIF_RECORD_WEAPON_ANIM);
}

static void
check_cif_prefixes(
	GBytes      *good,
	const gchar *name
){
	gsize size;
	gsize cut;

	size = g_bytes_get_size(good);
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfCifRciFile) cif = NULL;
		g_autoptr(GError) local = NULL;
		guint r;

		part = g_bytes_new_from_bytes(good, 0, cut);
		cif = lf_cif_rci_file_new_from_bytes(part, name, &local);
		if (cif == NULL) {
			g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
			continue;
		}

		/* whatever loaded must decode or fail cleanly */
		for (r = 0; r < lf_cif_rci_file_get_record_count(cif); r++) {
			guint f;

			for (f = 0; f < lf_cif_rci_file_get_frame_count(cif, r); f++) {
				g_autoptr(LfIndexedImage) image = NULL;
				g_autoptr(GError) frame_error = NULL;

				image = lf_cif_rci_file_get_frame(cif, r, f, &frame_error);
				if (image == NULL)
					g_assert_error(frame_error, LF_ERROR, LF_ERROR_INVALID_DATA);
			}
		}
	}
}

static void
test_cif_malformed(void)
{
	g_autoptr(GBytes) images = build_cif_images();
	g_autoptr(GBytes) weapon = build_weapon(TRUE);
	g_autoptr(GBytes) small_total = NULL;
	g_autoptr(GBytes) bad_compression = NULL;
	g_autoptr(GBytes) bad_run = NULL;
	g_autoptr(LfCifRciFile) cif = NULL;
	g_autoptr(LfCifRciFile) odd = NULL;
	g_autoptr(LfCifRciFile) overrun = NULL;
	g_autoptr(GError) error = NULL;
	GByteArray *many;
	g_autoptr(GBytes) many_bytes = NULL;
	g_autoptr(LfCifRciFile) too_many = NULL;
	guint i;

	check_cif_prefixes(images, "INVE00I0.CIF");
	check_cif_prefixes(weapon, "WEAPON04.CIF");

	/* animation total size smaller than its own header: no progress */
	small_total = corrupt_copy(weapon, 18 + 12 + 62, 10);
	cif = lf_cif_rci_file_new_from_bytes(small_total, "WEAPON04.CIF", &error);
	g_assert_null(cif);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* an unknown compression code loads but cannot be decoded */
	bad_compression = corrupt_copy(images, 8, 0x08);
	odd = lf_cif_rci_file_new_from_bytes(bad_compression, "INVE00I0.CIF", &error);
	g_assert_no_error(error);
	g_assert_null(lf_cif_rci_file_get_frame(odd, 0, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);

	/* an RLE run past the end of the image */
	bad_run = corrupt_copy(images, 12 + 4 + 12, 0xff);
	overrun = lf_cif_rci_file_new_from_bytes(bad_run, "INVE00I0.CIF", &error);
	g_assert_no_error(error);
	g_assert_null(lf_cif_rci_file_get_frame(overrun, 1, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* DFU holds at most 64 records */
	many = g_byte_array_new();
	for (i = 0; i < 65; i++) {
		lf_tw_img_header(many, 0, 0, 1, 1, 0, 1);
		lf_tw_u8(many, (guint8)i);
	}
	many_bytes = g_byte_array_free_to_bytes(many);
	too_many = lf_cif_rci_file_new_from_bytes(many_bytes, "MANY.CIF", &error);
	g_assert_null(too_many);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* --- SKY --- */

static GBytes *
build_sky(void)
{
	guint8 *data;

	data = (guint8 *)g_malloc0(LF_SKY_FILE_SIZE);

	/* palette 3, colour 1 */
	data[3 * 776 + 8 + 3] = 11;
	data[3 * 776 + 8 + 4] = 22;
	data[3 * 776 + 8 + 5] = 33;

	/* record 1 frame 5, first and last pixel */
	data[549120 + (gsize)(32 + 5) * 512 * 220] = 77;
	data[549120 + (gsize)(32 + 6) * 512 * 220 - 1] = 78;
	return g_bytes_new_take(data, LF_SKY_FILE_SIZE);
}

static void
test_sky(void)
{
	g_autoptr(GBytes) bytes = build_sky();
	g_autoptr(LfSkyFile) sky = NULL;
	g_autoptr(LfPalette) palette = NULL;
	g_autoptr(LfIndexedImage) image = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	const guint8 *px;
	guint8 r;
	guint8 g;
	guint8 b;

	sky = lf_sky_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	palette = lf_sky_file_get_palette(sky, 3, &error);
	g_assert_no_error(error);
	lf_palette_get_color(palette, 1, &r, &g, &b);
	g_assert_cmpuint(r, ==, 11);
	g_assert_cmpuint(g, ==, 22);
	g_assert_cmpuint(b, ==, 33);

	image = lf_sky_file_get_frame(sky, 1, 5, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_indexed_image_get_width(image), ==, LF_SKY_FRAME_WIDTH);
	g_assert_cmpuint(lf_indexed_image_get_height(image), ==, LF_SKY_FRAME_HEIGHT);
	px = image_pixels(image);
	g_assert_cmpuint(px[0], ==, 77);
	g_assert_cmpuint(px[512 * 220 - 1], ==, 78);

	g_assert_null(lf_sky_file_get_frame(sky, 2, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_sky_file_get_frame(sky, 0, 32, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_sky_file_get_palette(sky, 32, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);

	name = lf_sky_file_index_to_filename(7);
	g_assert_cmpstr(name, ==, "SKY07.DAT");
}

static void
test_sky_malformed(void)
{
	g_autoptr(GBytes) good = build_sky();
	gsize cuts[] = { 0, 1, 776, 549120, LF_SKY_FILE_SIZE / 2, LF_SKY_FILE_SIZE - 1 };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cuts); i++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfSkyFile) sky = NULL;
		g_autoptr(GError) local = NULL;

		part = g_bytes_new_from_bytes(good, 0, cuts[i]);
		sky = lf_sky_file_new_from_bytes(part, &local);
		g_assert_null(sky);
		g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* --- SND --- */

static GBytes *
build_snd(void)
{
	g_autoptr(GBytes) a = g_bytes_new("\x80\x90\xa0", 3);
	g_autoptr(GBytes) empty = g_bytes_new(NULL, 0);
	guint32 ids[] = { 12, 300 };
	GBytes *records[2];

	records[0] = a;
	records[1] = empty;
	return lf_tw_bsa_numbers(2, ids, records);
}

static guint32
le32(const guint8 *p)
{
	return (guint32)p[0] | ((guint32)p[1] << 8) | ((guint32)p[2] << 16) | ((guint32)p[3] << 24);
}

static void
test_snd(void)
{
	g_autoptr(GBytes) bytes = build_snd();
	g_autoptr(LfSndFile) snd = NULL;
	g_autoptr(GBytes) samples = NULL;
	g_autoptr(GBytes) wav = NULL;
	g_autoptr(GBytes) empty_wav = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *w;

	snd = lf_snd_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_snd_file_get_count(snd), ==, 2);
	g_assert_nonnull(lf_snd_file_get_bsa_file(snd));
	g_assert_cmpuint(lf_snd_file_get_record_id(snd, 1), ==, 300);
	g_assert_cmpint(lf_snd_file_get_record_index(snd, 300), ==, 1);
	g_assert_cmpint(lf_snd_file_get_record_index(snd, 5), ==, -1);

	samples = lf_snd_file_get_samples(snd, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpmem(g_bytes_get_data(samples, NULL), g_bytes_get_size(samples), "\x80\x90\xa0", 3);

	wav = lf_snd_file_get_wav(snd, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(g_bytes_get_size(wav), ==, LF_SND_WAV_HEADER_SIZE + 3);
	w = (const guint8 *)g_bytes_get_data(wav, NULL);
	g_assert_cmpmem(w, 4, "RIFF", 4);
	g_assert_cmpuint(le32(w + 4), ==, 39);
	g_assert_cmpmem(w + 8, 8, "WAVEfmt ", 8);
	g_assert_cmpuint(le32(w + 24), ==, LF_SND_SAMPLE_RATE);
	g_assert_cmpuint(w[34], ==, 8);
	g_assert_cmpmem(w + 36, 4, "data", 4);
	g_assert_cmpuint(le32(w + 40), ==, 3);
	g_assert_cmpuint(w[44], ==, 0x80);

	empty_wav = lf_snd_file_get_wav(snd, 1, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(g_bytes_get_size(empty_wav), ==, LF_SND_WAV_HEADER_SIZE);

	g_assert_null(lf_snd_file_get_samples(snd, 2, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_snd_file_get_wav(snd, 2, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_snd_malformed(void)
{
	g_autoptr(GBytes) good = build_snd();
	gsize size;
	gsize cut;

	size = g_bytes_get_size(good);
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfSndFile) snd = NULL;
		g_autoptr(GError) local = NULL;

		part = g_bytes_new_from_bytes(good, 0, cut);
		snd = lf_snd_file_new_from_bytes(part, &local);
		if (snd == NULL)
			g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* --- FNT --- */

#define FNT_DATA_START (4 + LF_FNT_GLYPH_COUNT * 4)

static GBytes *
build_fnt(void)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_u16(b, 8);
	lf_tw_u16(b, 11);
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++) {
		lf_tw_u16(b, (guint16)(FNT_DATA_START + i * LF_FNT_GLYPH_DATA_LENGTH));
		lf_tw_u16(b, (guint16)(i % 16));
	}
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++) {
		lf_tw_zeros(b, LF_FNT_GLYPH_DATA_LENGTH);
	}

	/* glyph 1, row 0: leftmost and rightmost pixel; row 15: 0x4002 */
	b->data[FNT_DATA_START + 32 + 0] = 0x01;
	b->data[FNT_DATA_START + 32 + 1] = 0x80;
	b->data[FNT_DATA_START + 32 + 30] = 0x02;
	b->data[FNT_DATA_START + 32 + 31] = 0x40;
	return g_byte_array_free_to_bytes(b);
}

static void
test_fnt(void)
{
	g_autoptr(GBytes) bytes = build_fnt();
	g_autoptr(LfFntFile) fnt = NULL;
	g_autoptr(LfIndexedImage) image = NULL;
	g_autoptr(GBytes) raw = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *px;
	guint i;
	guint set;

	fnt = lf_fnt_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_fnt_file_get_fixed_width(fnt), ==, 8);
	g_assert_cmpuint(lf_fnt_file_get_fixed_height(fnt), ==, 11);
	g_assert_cmpint(lf_fnt_file_get_glyph_width(fnt, 17), ==, 1);
	g_assert_cmpint(lf_fnt_file_get_glyph_width(fnt, LF_FNT_GLYPH_COUNT), ==, -1);
	g_assert_cmphex(lf_fnt_file_get_glyph_row(fnt, 1, 0), ==, 0x8001);
	g_assert_cmphex(lf_fnt_file_get_glyph_row(fnt, 1, 15), ==, 0x4002);
	g_assert_cmphex(lf_fnt_file_get_glyph_row(fnt, 1, 16), ==, 0);
	g_assert_null(lf_fnt_file_get_glyph_data(fnt, LF_FNT_GLYPH_COUNT));
	raw = lf_fnt_file_get_glyph_data(fnt, 1);
	g_assert_cmpuint(g_bytes_get_size(raw), ==, 32);

	image = lf_fnt_file_get_glyph_image(fnt, 1, 127, &error);
	g_assert_no_error(error);
	px = image_pixels(image);
	g_assert_cmpuint(px[0], ==, 127);
	g_assert_cmpuint(px[15], ==, 127);
	g_assert_cmpuint(px[15 * 16 + 1], ==, 127);
	g_assert_cmpuint(px[15 * 16 + 14], ==, 127);
	set = 0;
	for (i = 0; i < 256; i++)
		set += px[i] != 0;
	g_assert_cmpuint(set, ==, 4);

	g_assert_null(lf_fnt_file_get_glyph_image(fnt, LF_FNT_GLYPH_COUNT, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_fnt_malformed(void)
{
	g_autoptr(GBytes) good = build_fnt();
	g_autoptr(GBytes) bad_offset = NULL;
	g_autoptr(LfFntFile) fnt = NULL;
	g_autoptr(GError) error = NULL;
	gsize size;
	gsize cut;

	/* every glyph is needed, so every prefix fails */
	size = g_bytes_get_size(good);
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfFntFile) f = NULL;
		g_autoptr(GError) local = NULL;

		part = g_bytes_new_from_bytes(good, 0, cut);
		f = lf_fnt_file_new_from_bytes(part, &local);
		g_assert_null(f);
		g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
	}

	/* glyph 0 data far outside the file */
	bad_offset = corrupt_copy(good, 5, 0xff);
	fnt = lf_fnt_file_new_from_bytes(bad_offset, &error);
	g_assert_null(fnt);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* --- TEXT.RSC --- */

/*
 * build_text:
 * Three records (ids 100, 7, 9999) and the trailing index entry; the
 * last record has no terminator.
 */
static GBytes *
build_text(gboolean duplicate)
{
	GByteArray *b;
	const guint8 rec_a[] = {
		'H', 'i', ' ', 'y', 'o', 'u', 0xfd, 'W', 0x00, 0xf9, 0x02, 'x', 0xfb, 0x30,
		0xff, 0x80, 0xf6, 0xfe
	};
	const guint8 rec_b[] = { 0xfb, 0xfe };
	const guint8 rec_c[] = { 'n', 'o', ' ', 'e', 'n', 'd' };
	guint32 off_a;
	guint32 off_b;
	guint32 off_c;

	off_a = 2 + 6 * 4;
	off_b = off_a + sizeof(rec_a);
	off_c = off_b + sizeof(rec_b);

	b = g_byte_array_new();
	lf_tw_u16(b, 6 * 4);
	lf_tw_u16(b, 100);
	lf_tw_u32(b, off_a);
	lf_tw_u16(b, duplicate ? 100 : 7);
	lf_tw_u32(b, off_b);
	lf_tw_u16(b, 9999);
	lf_tw_u32(b, off_c);
	lf_tw_u16(b, 0xffff);
	lf_tw_u32(b, 0);
	lf_tw_bytes(b, rec_a, sizeof(rec_a));
	lf_tw_bytes(b, rec_b, sizeof(rec_b));
	lf_tw_bytes(b, rec_c, sizeof(rec_c));
	return g_byte_array_free_to_bytes(b);
}

static LfTextToken *
token_at(
	GPtrArray *tokens,
	guint      i
){
	return (LfTextToken *)g_ptr_array_index(tokens, i);
}

static void
test_text_rsc(void)
{
	g_autoptr(GBytes) bytes = build_text(FALSE);
	g_autoptr(LfTextRsc) rsc = NULL;
	g_autoptr(GBytes) record = NULL;
	g_autoptr(GPtrArray) tokens = NULL;
	g_autoptr(GPtrArray) tab = NULL;
	g_autoptr(LfTextToken) copy = NULL;
	g_autoptr(GError) error = NULL;

	rsc = lf_text_rsc_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_text_rsc_get_record_count(rsc), ==, 3);
	g_assert_cmpint(lf_text_rsc_index_to_id(rsc, 1), ==, 7);
	g_assert_cmpint(lf_text_rsc_index_to_id(rsc, 3), ==, -1);
	g_assert_cmpint(lf_text_rsc_id_to_index(rsc, 9999), ==, 2);
	g_assert_cmpint(lf_text_rsc_id_to_index(rsc, 8), ==, -1);

	/* the raw record includes its terminator */
	record = lf_text_rsc_get_record_bytes_by_id(rsc, 7, &error);
	g_assert_no_error(error);
	g_assert_cmpmem(g_bytes_get_data(record, NULL), g_bytes_get_size(record), "\xfb\xfe", 2);

	tokens = lf_text_rsc_get_tokens(rsc, 100, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(tokens->len, ==, 10);
	g_assert_cmpint(token_at(tokens, 0)->type, ==, LF_TEXT_TOKEN_TEXT);
	g_assert_cmpstr(token_at(tokens, 0)->text, ==, "Hi you");
	g_assert_cmpint(token_at(tokens, 1)->type, ==, LF_TEXT_TOKEN_JUSTIFY_CENTER);
	g_assert_null(token_at(tokens, 1)->text);
	g_assert_cmpstr(token_at(tokens, 2)->text, ==, "W");
	g_assert_cmpint(token_at(tokens, 3)->type, ==, LF_TEXT_TOKEN_NEW_LINE);
	g_assert_cmpint(token_at(tokens, 4)->type, ==, LF_TEXT_TOKEN_FONT);
	g_assert_cmpint(token_at(tokens, 4)->x, ==, 2);
	g_assert_cmpstr(token_at(tokens, 5)->text, ==, "x");
	g_assert_cmpint(token_at(tokens, 6)->type, ==, LF_TEXT_TOKEN_POSITION);
	g_assert_cmpint(token_at(tokens, 6)->x, ==, 0x30);
	g_assert_cmpint(token_at(tokens, 7)->type, ==, LF_TEXT_TOKEN_SUBRECORD_SEPARATOR);
	g_assert_cmpint(token_at(tokens, 8)->type, ==, LF_TEXT_TOKEN_OTHER);
	g_assert_cmpuint(token_at(tokens, 8)->code, ==, 0x80);
	g_assert_cmpint(token_at(tokens, 9)->type, ==, LF_TEXT_TOKEN_END_OF_PAGE);

	copy = lf_text_token_copy(token_at(tokens, 0));
	g_assert_cmpstr(copy->text, ==, "Hi you");

	/* DFU peeks any byte after 0xfb, even the record terminator */
	tab = lf_text_rsc_get_tokens(rsc, 7, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(tab->len, ==, 1);
	g_assert_cmpint(token_at(tab, 0)->x, ==, 0xfe);

	/* the unterminated record */
	g_assert_null(lf_text_rsc_get_tokens(rsc, 9999, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_text_rsc_get_tokens(rsc, 8, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_text_rsc_get_record_bytes(rsc, 3, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_text_tokens(void)
{
	g_autoptr(GBytes) font_last = g_bytes_new("ab\xf9", 3);
	g_autoptr(GBytes) tab_last = g_bytes_new("\xfb", 1);
	g_autoptr(GBytes) all = g_bytes_new("a\xfe" "b", 3);
	g_autoptr(GBytes) empty = g_bytes_new(NULL, 0);
	g_autoptr(GPtrArray) tokens = NULL;
	g_autoptr(GPtrArray) tab = NULL;
	g_autoptr(GPtrArray) none = NULL;
	g_autoptr(GError) error = NULL;
	GEnumClass *klass;

	g_assert_null(lf_text_rsc_parse_tokens(font_last, LF_TEXT_RSC_END_OF_RECORD, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	tab = lf_text_rsc_parse_tokens(tab_last, LF_TEXT_RSC_END_OF_RECORD, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(tab->len, ==, 1);
	g_assert_cmpint(token_at(tab, 0)->x, ==, 0);

	/* without an end code 0xfe is just another token */
	tokens = lf_text_rsc_parse_tokens(all, -1, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(tokens->len, ==, 3);
	g_assert_cmpint(token_at(tokens, 1)->type, ==, LF_TEXT_TOKEN_END_OF_RECORD);

	none = lf_text_rsc_parse_tokens(empty, -1, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(none->len, ==, 0);

	klass = (GEnumClass *)g_type_class_ref(LF_TYPE_TEXT_TOKEN_TYPE);
	g_assert_cmpstr(g_enum_get_value(klass, LF_TEXT_TOKEN_JUSTIFY_CENTER)->value_nick, ==,
	                "justify-center");
	g_type_class_unref(klass);
}

static void
test_text_malformed(void)
{
	g_autoptr(GBytes) good = build_text(FALSE);
	g_autoptr(GBytes) dup = build_text(TRUE);
	g_autoptr(GBytes) tiny = NULL;
	g_autoptr(GBytes) far = NULL;
	g_autoptr(LfTextRsc) rsc = NULL;
	g_autoptr(LfTextRsc) far_rsc = NULL;
	g_autoptr(GError) error = NULL;
	gsize size;
	gsize cut;

	size = g_bytes_get_size(good);
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfTextRsc) r = NULL;
		g_autoptr(GError) local = NULL;
		guint i;

		part = g_bytes_new_from_bytes(good, 0, cut);
		r = lf_text_rsc_new_from_bytes(part, &local);
		if (r == NULL) {
			g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
			continue;
		}
		for (i = 0; i < lf_text_rsc_get_record_count(r); i++) {
			g_autoptr(GPtrArray) tokens = NULL;
			g_autoptr(GError) record_error = NULL;

			tokens = lf_text_rsc_get_tokens(r, (guint)lf_text_rsc_index_to_id(r, i),
			                                &record_error);
			if (tokens == NULL)
				g_assert_error(record_error, LF_ERROR, LF_ERROR_INVALID_DATA);
		}
	}

	rsc = lf_text_rsc_new_from_bytes(dup, &error);
	g_assert_null(rsc);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	tiny = corrupt_copy(good, 0, 5);
	rsc = lf_text_rsc_new_from_bytes(tiny, &error);
	g_assert_null(rsc);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* record offset beyond the file */
	far = corrupt_copy(good, 7, 0x7f);
	far_rsc = lf_text_rsc_new_from_bytes(far, &error);
	g_assert_no_error(error);
	g_assert_null(lf_text_rsc_get_record_bytes(far_rsc, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* --- FLATS.CFG --- */

static const gchar flats_text[] =
	"500 3\r\n"
	"  a young lady  \r\n"
	"2\r\n"
	"0\r\n"
	"-1\r\n"
	"42\r\n"
	"\r\n"
	"500 3\n"
	"a duplicate\n"
	"1\n"
	"0\n"
	"0\n"
	"1\n"
	"\n"
	"\n"
	"182 0\r"
	"a guard\r"
	"?1\r"
	"5\r"
	"6\r"
	"7\r"
	"extra line\r\n"
	"\n"
	"10 1\n"
	"cap\n"
	"   \n"
	"1\n"
	"2\n"
	"3";

static void
test_flats(void)
{
	g_autoptr(GBytes) bytes = g_bytes_new(flats_text, strlen(flats_text));
	g_autoptr(LfFlatsFile) flats = NULL;
	g_autoptr(LfFlatData) copy = NULL;
	g_autoptr(GError) error = NULL;
	const LfFlatData *flat;
	gint archive;
	gint record;

	flats = lf_flats_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_flats_file_get_count(flats), ==, 3);

	/* the first definition wins, fields are trimmed */
	flat = lf_flats_file_lookup(flats, 500, 3);
	g_assert_nonnull(flat);
	g_assert_cmpstr(flat->caption, ==, "a young lady");
	g_assert_cmpstr(flat->gender, ==, "2");
	g_assert_cmpint(flat->unknown3, ==, -1);
	g_assert_cmpint(flat->face_index, ==, 42);

	flat = lf_flats_file_get_flat(flats, 1);
	g_assert_cmpint(flat->archive, ==, 182);
	g_assert_cmpstr(flat->gender, ==, "?1");
	g_assert_cmpint(flat->face_index, ==, 7);

	/* a line of spaces does not separate blocks: it is an empty gender */
	flat = lf_flats_file_lookup(flats, 10, 1);
	g_assert_nonnull(flat);
	g_assert_cmpstr(flat->gender, ==, "");
	g_assert_cmpint(flat->unknown2, ==, 1);
	g_assert_cmpint(flat->face_index, ==, 3);

	g_assert_null(lf_flats_file_lookup(flats, 10, 2));
	g_assert_null(lf_flats_file_get_flat(flats, 3));

	copy = lf_flat_data_copy(flat);
	g_assert_cmpstr(copy->caption, ==, "cap");

	g_assert_cmpint(lf_flats_file_flat_id(182, 5), ==, 182 * 128 + 5);
	lf_flats_file_reverse_flat_id(182 * 128 + 5, &archive, &record);
	g_assert_cmpint(archive, ==, 182);
	g_assert_cmpint(record, ==, 5);
}

static void
expect_flats_error(const gchar *text)
{
	g_autoptr(GBytes) bytes = g_bytes_new(text, strlen(text));
	g_autoptr(LfFlatsFile) flats = NULL;
	g_autoptr(GError) error = NULL;

	flats = lf_flats_file_new_from_bytes(bytes, &error);
	g_assert_null(flats);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_flats_malformed(void)
{
	gsize size;
	gsize cut;

	size = strlen(flats_text);
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfFlatsFile) flats = NULL;
		g_autoptr(GError) local = NULL;

		part = g_bytes_new(flats_text, cut);
		flats = lf_flats_file_new_from_bytes(part, &local);
		if (flats == NULL)
			g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
	}

	expect_flats_error("1 2\ncap\n1\n2\n3\n");
	expect_flats_error("1  2\ncap\n1\n2\n3\n4\n");
	expect_flats_error("1 x\ncap\n1\n2\n3\n4\n");
	expect_flats_error("1 2\ncap\n1\n2\n3\n99999999999\n");
	expect_flats_error("1 2 3\ncap\n1\n2\n3\n4\n");
}

static void
test_flats_empty(void)
{
	g_autoptr(GBytes) bytes = g_bytes_new("\n\n", 2);
	g_autoptr(LfFlatsFile) flats = NULL;
	g_autoptr(GError) error = NULL;

	flats = lf_flats_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_flats_file_get_count(flats), ==, 0);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/formats/img/raw", test_img_raw);
	g_test_add_func("/formats/img/rle", test_img_rle);
	g_test_add_func("/formats/img/headerless", test_img_headerless);
	g_test_add_func("/formats/img/palettized", test_img_palettized);
	g_test_add_func("/formats/img/palette-names", test_img_palette_names);
	g_test_add_func("/formats/img/malformed", test_img_malformed);
	g_test_add_func("/formats/cif-rci/images", test_cif_images);
	g_test_add_func("/formats/cif-rci/grid", test_cif_grid);
	g_test_add_func("/formats/cif-rci/weapon", test_cif_weapon);
	g_test_add_func("/formats/cif-rci/malformed", test_cif_malformed);
	g_test_add_func("/formats/sky/read", test_sky);
	g_test_add_func("/formats/sky/malformed", test_sky_malformed);
	g_test_add_func("/formats/snd/read", test_snd);
	g_test_add_func("/formats/snd/malformed", test_snd_malformed);
	g_test_add_func("/formats/fnt/read", test_fnt);
	g_test_add_func("/formats/fnt/malformed", test_fnt_malformed);
	g_test_add_func("/formats/text-rsc/read", test_text_rsc);
	g_test_add_func("/formats/text-rsc/tokens", test_text_tokens);
	g_test_add_func("/formats/text-rsc/malformed", test_text_malformed);
	g_test_add_func("/formats/flats/read", test_flats);
	g_test_add_func("/formats/flats/malformed", test_flats_malformed);
	g_test_add_func("/formats/flats/empty", test_flats_empty);

	return g_test_run();
}

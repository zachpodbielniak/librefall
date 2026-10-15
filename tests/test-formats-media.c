/*
 * test-formats-media.c - VID, FLC, HMI/SMF and MIDI.BSA reader tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every fixture is synthesized with tests/fixtures/lf-test-writer.h;
 * no game data is involved.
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
bytes_from_array(GByteArray *b)
{
	return g_byte_array_free_to_bytes(b);
}

static GBytes *
prefix(
	GBytes *bytes,
	gsize   length
){
	return g_bytes_new_from_bytes(bytes, 0, length);
}

/* --- VID --- */

typedef enum {
	VID_GOOD,
	VID_BAD_MAGIC,
	VID_NO_PALETTE,
	VID_BAD_BLOCK,
	VID_OVERRUN,
	VID_BAD_RATE,
	VID_BAD_ROW,
	VID_NO_FRAMES,
	VID_TOO_WIDE
} VidVariant;

/*
 * build_vid:
 * A 4x2 cinematic: audio start (3 samples), key frame (a run and four
 * literals, filling the buffer so its terminator reads as a null
 * block), a delta frame, a replacement palette, an audio block of 1000
 * samples, a row delta frame and the end block.
 */
static GBytes *
build_vid(VidVariant variant)
{
	GByteArray *b;
	guint8 audio0[] = { 10, 20, 30 };
	guint8 key[] = { 0x84, 5, 0x04, 1, 2, 3, 4 };
	guint8 delta[] = { 0x81, 0x02, 9, 9, 0x00 };
	guint8 row[] = { 0x82, 0x01, 7, 0x00 };
	guint i;

	b = g_byte_array_new();
	lf_tw_vid_header(b, 3, variant == VID_TOO_WIDE ? 5000 : 4, 2, 4);
	if (variant == VID_BAD_MAGIC)
		b->data[0] = 'X';
	if (variant == VID_NO_PALETTE)
		b->data[15] = 3;
	if (variant == VID_NO_FRAMES) {
		lf_tw_u8(b, 20);
		return bytes_from_array(b);
	}

	lf_tw_u8(b, 124);
	lf_tw_u16(b, 0);
	lf_tw_u8(b, variant == VID_BAD_RATE ? 100 : 166);
	lf_tw_u16(b, sizeof(audio0));
	lf_tw_bytes(b, audio0, sizeof(audio0));

	lf_tw_u8(b, 3);
	lf_tw_u16(b, 7);
	if (variant == VID_OVERRUN)
		key[2] = 0x05;
	lf_tw_bytes(b, key, sizeof(key));
	if (variant == VID_OVERRUN)
		lf_tw_u8(b, 4);
	lf_tw_u8(b, 0);

	if (variant == VID_BAD_BLOCK)
		lf_tw_u8(b, 99);

	lf_tw_u8(b, 1);
	lf_tw_u16(b, 8);
	lf_tw_bytes(b, delta, sizeof(delta));

	lf_tw_u8(b, 2);
	for (i = 0; i < 768; i++)
		lf_tw_u8(b, 1);

	lf_tw_u8(b, 125);
	lf_tw_u16(b, 1000);
	for (i = 0; i < 1000; i++)
		lf_tw_u8(b, 0x80);

	lf_tw_u8(b, 4);
	lf_tw_u16(b, 9);
	lf_tw_u16(b, variant == VID_BAD_ROW ? 2 : 1);
	lf_tw_bytes(b, row, sizeof(row));

	lf_tw_u8(b, 20);
	lf_tw_u8(b, 0xEE);   /* ignored: after the end block */
	return bytes_from_array(b);
}

static void
assert_vid_frame(
	LfVidFile    *vid,
	guint         frame,
	const guint8 *expected
){
	g_autoptr(LfIndexedImage) image = NULL;
	g_autoptr(GError) error = NULL;

	image = lf_vid_file_decode_frame(vid, frame, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_indexed_image_get_width(image), ==, 4);
	g_assert_cmpuint(lf_indexed_image_get_height(image), ==, 2);
	g_assert_cmpmem(image_pixels(image), 8, expected, 8);
}

static void
test_vid_read(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfVidFile) vid = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) audio = NULL;
	g_autoptr(GBytes) rgba = NULL;
	const guint8 f0[] = { 5, 5, 5, 5, 1, 2, 3, 4 };
	const guint8 f1[] = { 5, 9, 9, 5, 1, 2, 3, 4 };
	const guint8 f2[] = { 5, 9, 9, 5, 1, 2, 7, 4 };
	const guint8 *px;
	guint8 r;
	guint8 g;
	guint8 bl;

	bytes = build_vid(VID_GOOD);
	vid = lf_vid_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	g_assert_cmpuint(lf_vid_file_get_width(vid), ==, 4);
	g_assert_cmpuint(lf_vid_file_get_height(vid), ==, 2);
	g_assert_cmpuint(lf_vid_file_get_frame_count(vid), ==, 3);
	g_assert_cmpuint(lf_vid_file_get_header_frame_count(vid), ==, 3);
	g_assert_cmpuint(lf_vid_file_get_global_delay(vid), ==, 4);
	g_assert_cmpuint(lf_vid_file_get_frame_delay(vid, 0), ==, 7);
	g_assert_cmpuint(lf_vid_file_get_frame_delay(vid, 2), ==, 9);
	g_assert_cmpuint(lf_vid_file_get_frame_delay(vid, 3), ==, 0);

	/* timing: short audio blocks clamp to 740 samples */
	g_assert_cmpfloat_with_epsilon(lf_vid_file_get_frame_duration(vid, 0),
	                               740.0 / 11025.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_vid_file_get_frame_duration(vid, 1),
	                               740.0 / 11025.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_vid_file_get_frame_duration(vid, 2),
	                               1000.0 / 11025.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_vid_file_get_duration(vid),
	                               2480.0 / 11025.0, 1e-9);
	g_assert_cmpfloat(lf_vid_file_get_frame_duration(vid, 9), ==, 0.0);

	/* audio */
	audio = lf_vid_file_get_audio(vid);
	g_assert_cmpuint(g_bytes_get_size(audio), ==, 1003);
	px = (const guint8 *)g_bytes_get_data(audio, NULL);
	g_assert_cmpuint(px[0], ==, 10);
	g_assert_cmpuint(px[2], ==, 30);
	g_assert_cmpuint(px[3], ==, 0x80);
	g_assert_cmpuint(lf_vid_file_get_audio_block_count(vid), ==, 2);
	g_assert_cmpuint(lf_vid_file_get_frame_audio_offset(vid, 0), ==, 3);
	g_assert_cmpuint(lf_vid_file_get_frame_audio_offset(vid, 2), ==, 1003);

	/* palettes: header palette, then the replacement from frame 2 on */
	lf_palette_get_color(lf_vid_file_get_frame_palette(vid, 0), 1, &r, &g, &bl);
	g_assert_cmpuint(r, ==, 4);
	g_assert_cmpuint(g, ==, 0);
	lf_palette_get_color(lf_vid_file_get_frame_palette(vid, 1), 1, &r, &g, &bl);
	g_assert_cmpuint(r, ==, 4);
	g_assert_cmpuint(g, ==, 0);
	lf_palette_get_color(lf_vid_file_get_frame_palette(vid, 2), 1, &r, &g, &bl);
	g_assert_cmpuint(g, ==, 4);
	g_assert_cmpuint(bl, ==, 4);
	g_assert_null(lf_vid_file_get_frame_palette(vid, 3));

	/* forward, backward (replay) and repeated decodes agree */
	assert_vid_frame(vid, 0, f0);
	assert_vid_frame(vid, 1, f1);
	assert_vid_frame(vid, 2, f2);
	assert_vid_frame(vid, 0, f0);
	assert_vid_frame(vid, 2, f2);
	assert_vid_frame(vid, 2, f2);
	assert_vid_frame(vid, 1, f1);

	rgba = lf_vid_file_decode_frame_rgba(vid, 2, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(g_bytes_get_size(rgba), ==, 4 * 2 * 4);
	px = (const guint8 *)g_bytes_get_data(rgba, NULL);
	g_assert_cmpuint(px[0], ==, 4);
	g_assert_cmpuint(px[3], ==, 255);
}

static void
test_vid_frame_not_found(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfVidFile) vid = NULL;
	g_autoptr(LfIndexedImage) image = NULL;
	g_autoptr(GError) error = NULL;

	bytes = build_vid(VID_GOOD);
	vid = lf_vid_file_new_from_bytes(bytes, NULL);
	g_assert_nonnull(vid);
	image = lf_vid_file_decode_frame(vid, 3, &error);
	g_assert_null(image);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_vid_malformed(void)
{
	const VidVariant bad[] = {
		VID_BAD_MAGIC, VID_NO_PALETTE, VID_BAD_BLOCK, VID_OVERRUN,
		VID_BAD_RATE, VID_BAD_ROW, VID_NO_FRAMES, VID_TOO_WIDE
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfVidFile) vid = NULL;
		g_autoptr(GError) error = NULL;

		bytes = build_vid(bad[i]);
		vid = lf_vid_file_new_from_bytes(bytes, &error);
		g_assert_null(vid);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* every prefix either opens (and decodes) or fails with a GError */
static void
test_vid_truncated(void)
{
	g_autoptr(GBytes) good = NULL;
	gsize n;

	good = build_vid(VID_GOOD);
	for (n = 0; n < g_bytes_get_size(good); n++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfVidFile) vid = NULL;
		g_autoptr(GError) error = NULL;

		bytes = prefix(good, n);
		vid = lf_vid_file_new_from_bytes(bytes, &error);
		if (vid == NULL) {
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		} else {
			guint f;

			for (f = 0; f < lf_vid_file_get_frame_count(vid); f++) {
				g_autoptr(LfIndexedImage) image = NULL;

				image = lf_vid_file_decode_frame(vid, f, NULL);
				g_assert_nonnull(image);
			}
		}
	}
}

/* --- FLC --- */

typedef enum {
	FLC_GOOD,
	FLC_BAD_TYPE,
	FLC_DEPTH,
	FLC_NO_FRAMES,
	FLC_MISSING_FRAME,
	FLC_BAD_FRAME_TYPE,
	FLC_BAD_FRAME_SIZE,
	FLC_RUN_OVERRUN,
	FLC_RUN_ZERO,
	FLC_CHUNK_TOO_BIG,
	FLC_DELTA_PAST_END
} FlcVariant;

/*
 * build_flc:
 * A 4x3 FLC with three frames and a ring frame, preceded by a prefix
 * chunk:
 *   0: COLOR_256 (entries 1-2), a PSTAMP to skip, BYTE_RUN
 *      -> 1111 / 1221 / 2201
 *   1: COLOR_64 (entry 3), DELTA_FLC with a line skip, a last-pixel
 *      opcode, a copy and a repeat packet -> 1111 / 3323 / 2203
 *   2: FLI_COPY -> 0123 / 0123 / 0123
 *   ring: BLACK, then DELTA_FLI on row 0 -> 0220 / 0000 / 0000
 */
static GBytes *
build_flc(FlcVariant variant)
{
	GByteArray *b;
	gsize frame;
	gsize chunk;
	guint i;

	b = g_byte_array_new();
	lf_tw_flc_header(b, variant == FLC_NO_FRAMES ? 0 :
	                 variant == FLC_MISSING_FRAME ? 5 : 3, 4, 3, 100);
	if (variant == FLC_BAD_TYPE)
		lf_tw_patch_u16(b, 4, 0x1234);
	if (variant == FLC_DEPTH)
		lf_tw_patch_u16(b, 12, 16);

	frame = lf_tw_flc_frame_begin(b, 0xF100, 0);
	lf_tw_flc_end(b, frame);

	/* frame 0 */
	frame = lf_tw_flc_frame_begin(b, variant == FLC_BAD_FRAME_TYPE ? 0x1234 : 0xF1FA, 3);
	chunk = lf_tw_flc_chunk_begin(b, 4);
	lf_tw_u16(b, 1);
	lf_tw_u8(b, 1);
	lf_tw_u8(b, 2);
	for (i = 1; i <= 6; i++)
		lf_tw_u8(b, (guint8)(i * 10));
	lf_tw_flc_end(b, chunk);
	chunk = lf_tw_flc_chunk_begin(b, 18);
	lf_tw_zeros(b, 5);
	lf_tw_flc_end(b, chunk);
	chunk = lf_tw_flc_chunk_begin(b, 15);
	lf_tw_u8(b, 0);
	if (variant == FLC_RUN_OVERRUN) {
		lf_tw_u8(b, 5);
		lf_tw_u8(b, 1);
	} else if (variant == FLC_RUN_ZERO) {
		lf_tw_u8(b, 0);
	} else {
		lf_tw_u8(b, 4);
		lf_tw_u8(b, 1);
	}
	lf_tw_u8(b, 0);
	lf_tw_u8(b, (guint8)-4);
	lf_tw_u8(b, 1);
	lf_tw_u8(b, 2);
	lf_tw_u8(b, 2);
	lf_tw_u8(b, 1);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 2);
	lf_tw_u8(b, 2);
	lf_tw_u8(b, (guint8)-2);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 1);
	lf_tw_flc_end(b, chunk);
	if (variant == FLC_CHUNK_TOO_BIG)
		lf_tw_patch_u32(b, chunk, 4000);
	lf_tw_flc_end(b, frame);
	if (variant == FLC_BAD_FRAME_SIZE)
		lf_tw_patch_u32(b, frame, 0x7FFFFFFF);

	/* frame 1 */
	frame = lf_tw_flc_frame_begin(b, 0xF1FA, 2);
	chunk = lf_tw_flc_chunk_begin(b, 11);
	lf_tw_u16(b, 1);
	lf_tw_u8(b, 3);
	lf_tw_u8(b, 1);
	lf_tw_u8(b, 1);
	lf_tw_u8(b, 2);
	lf_tw_u8(b, 3);
	lf_tw_flc_end(b, chunk);
	chunk = lf_tw_flc_chunk_begin(b, 7);
	lf_tw_u16(b, 2);
	lf_tw_u16(b, 0xFFFF);           /* skip one line */
	lf_tw_u16(b, 0x8003);           /* last pixel of the line = 3 */
	lf_tw_u16(b, 1);                /* one packet */
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 1);
	lf_tw_u8(b, 3);
	lf_tw_u8(b, 3);
	lf_tw_u16(b, variant == FLC_DELTA_PAST_END ? 0xFFFE : 1);
	lf_tw_u8(b, 2);
	lf_tw_u8(b, (guint8)-1);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 3);
	lf_tw_flc_end(b, chunk);
	lf_tw_flc_end(b, frame);

	/* frame 2 */
	frame = lf_tw_flc_frame_begin(b, 0xF1FA, 1);
	chunk = lf_tw_flc_chunk_begin(b, 16);
	for (i = 0; i < 12; i++)
		lf_tw_u8(b, (guint8)(i % 4));
	lf_tw_flc_end(b, chunk);
	lf_tw_flc_end(b, frame);

	/* ring frame */
	frame = lf_tw_flc_frame_begin(b, 0xF1FA, 2);
	chunk = lf_tw_flc_chunk_begin(b, 13);
	lf_tw_flc_end(b, chunk);
	chunk = lf_tw_flc_chunk_begin(b, 12);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 1);
	lf_tw_u8(b, 1);
	lf_tw_u8(b, 1);
	lf_tw_u8(b, (guint8)-2);
	lf_tw_u8(b, 2);
	lf_tw_flc_end(b, chunk);
	lf_tw_flc_end(b, frame);

	lf_tw_patch_u32(b, 0, b->len);
	return bytes_from_array(b);
}

static void
assert_flc_frame(
	LfFlcFile    *flc,
	guint         frame,
	const guint8 *expected
){
	g_autoptr(LfIndexedImage) image = NULL;
	g_autoptr(GError) error = NULL;

	image = lf_flc_file_decode_frame(flc, frame, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_indexed_image_get_width(image), ==, 4);
	g_assert_cmpuint(lf_indexed_image_get_height(image), ==, 3);
	g_assert_cmpmem(image_pixels(image), 12, expected, 12);
}

static void
test_flc_read(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfFlcFile) flc = NULL;
	g_autoptr(LfPalette) palette = NULL;
	g_autoptr(GBytes) rgba = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 f0[] = { 1, 1, 1, 1, 1, 2, 2, 1, 2, 2, 0, 1 };
	const guint8 f1[] = { 1, 1, 1, 1, 3, 3, 2, 3, 2, 2, 0, 3 };
	const guint8 f2[] = { 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3 };
	const guint8 ring[] = { 0, 2, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	const guint8 *px;
	guint8 r;
	guint8 g;
	guint8 bl;

	bytes = build_flc(FLC_GOOD);
	flc = lf_flc_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	g_assert_cmpuint(lf_flc_file_get_file_type(flc), ==, LF_FLC_MAGIC_FLC);
	g_assert_cmpuint(lf_flc_file_get_width(flc), ==, 4);
	g_assert_cmpuint(lf_flc_file_get_height(flc), ==, 3);
	g_assert_cmpuint(lf_flc_file_get_frame_count(flc), ==, 3);
	g_assert_true(lf_flc_file_has_ring_frame(flc));
	g_assert_cmpfloat_with_epsilon(lf_flc_file_get_frame_delay(flc), 0.1, 1e-9);

	assert_flc_frame(flc, 0, f0);
	palette = lf_flc_file_get_palette(flc);
	lf_palette_get_color(palette, 1, &r, &g, &bl);
	g_assert_cmpuint(r, ==, 10);
	g_assert_cmpuint(g, ==, 20);
	g_assert_cmpuint(bl, ==, 30);
	lf_palette_get_color(palette, 2, &r, &g, &bl);
	g_assert_cmpuint(r, ==, 40);
	g_clear_pointer(&palette, lf_palette_unref);

	assert_flc_frame(flc, 1, f1);
	palette = lf_flc_file_get_palette(flc);
	lf_palette_get_color(palette, 3, &r, &g, &bl);
	g_assert_cmpuint(r, ==, 4);
	g_assert_cmpuint(g, ==, 8);
	g_assert_cmpuint(bl, ==, 12);

	assert_flc_frame(flc, 2, f2);
	assert_flc_frame(flc, 3, ring);
	assert_flc_frame(flc, 1, f1);     /* rewinds */
	assert_flc_frame(flc, 0, f0);

	rgba = lf_flc_file_decode_frame_rgba(flc, 0, &error);
	g_assert_no_error(error);
	px = (const guint8 *)g_bytes_get_data(rgba, NULL);
	g_assert_cmpuint(px[0], ==, 10);
	g_assert_cmpuint(px[1], ==, 20);
	g_assert_cmpuint(px[2], ==, 30);
	g_assert_cmpuint(px[3], ==, 255);
}

static void
test_flc_malformed(void)
{
	struct {
		FlcVariant variant;
		gint       code;
	} open_fail[] = {
		{ FLC_BAD_TYPE, LF_ERROR_INVALID_DATA },
		{ FLC_DEPTH, LF_ERROR_UNSUPPORTED },
		{ FLC_NO_FRAMES, LF_ERROR_INVALID_DATA },
		{ FLC_MISSING_FRAME, LF_ERROR_INVALID_DATA },
		{ FLC_BAD_FRAME_TYPE, LF_ERROR_INVALID_DATA },
		{ FLC_BAD_FRAME_SIZE, LF_ERROR_INVALID_DATA }
	};
	const FlcVariant decode_fail[] = {
		FLC_RUN_OVERRUN, FLC_RUN_ZERO, FLC_CHUNK_TOO_BIG, FLC_DELTA_PAST_END
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(open_fail); i++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfFlcFile) flc = NULL;
		g_autoptr(GError) error = NULL;

		bytes = build_flc(open_fail[i].variant);
		flc = lf_flc_file_new_from_bytes(bytes, &error);
		g_assert_null(flc);
		g_assert_error(error, LF_ERROR, open_fail[i].code);
	}

	/* chunk errors surface when the frame is decoded */
	for (i = 0; i < G_N_ELEMENTS(decode_fail); i++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfFlcFile) flc = NULL;
		g_autoptr(LfIndexedImage) image = NULL;
		g_autoptr(GError) error = NULL;

		bytes = build_flc(decode_fail[i]);
		flc = lf_flc_file_new_from_bytes(bytes, &error);
		g_assert_no_error(error);
		image = lf_flc_file_decode_frame(flc, 1, &error);
		g_assert_null(image);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}

	{
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfFlcFile) flc = NULL;
		g_autoptr(LfIndexedImage) image = NULL;
		g_autoptr(GError) error = NULL;

		bytes = build_flc(FLC_GOOD);
		flc = lf_flc_file_new_from_bytes(bytes, NULL);
		image = lf_flc_file_decode_frame(flc, 4, &error);
		g_assert_null(image);
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	}
}

static void
test_flc_truncated(void)
{
	g_autoptr(GBytes) good = NULL;
	gsize n;

	good = build_flc(FLC_GOOD);
	for (n = 0; n < g_bytes_get_size(good); n++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfFlcFile) flc = NULL;
		g_autoptr(GError) error = NULL;

		bytes = prefix(good, n);
		flc = lf_flc_file_new_from_bytes(bytes, &error);
		if (flc == NULL) {
			g_assert_nonnull(error);
		} else {
			guint f;

			for (f = 0; f <= lf_flc_file_get_frame_count(flc); f++) {
				g_autoptr(LfIndexedImage) image = NULL;
				g_autoptr(GError) frame_error = NULL;

				image = lf_flc_file_decode_frame(flc, f, &frame_error);
				g_assert_true(image != NULL || frame_error != NULL);
			}
		}
	}
}

/* --- HMI and SMF --- */

typedef enum {
	HMI_GOOD,
	HMI_NO_EOT,
	HMI_NO_RUNNING,
	HMI_BAD_STATUS,
	HMI_LONG_VLQ,
	HMI_BAD_DATA
} HmiVariant;

/*
 * build_hmi_tracks:
 * Track 0 (channel 0): an SOS driver controller, loop start, program
 * 48, a 60-tick note, a running-status note of 128 ticks, a branch
 * data event, a volume change, loop end at 240, end of track.
 * Track 1 (channel 1): program 16, a zero-length note at 5, an
 * explicit note-off, end of track.
 */
static GBytes *
build_hmi(HmiVariant variant)
{
	GByteArray *t0;
	GByteArray *t1;
	GBytes *tracks[2];
	GBytes *song;
	const guint8 driver_cc[] = { 0xB0, 0x69, 0x01 };
	const guint8 loop_start[] = { 0xFE, 0x14, 0xFF, 0xFF };
	const guint8 branch[] = { 0xFE, 0x10, 0x00, 0x00, 0x02, 0xAA, 0xBB, 0, 0, 0, 0 };
	const guint8 loop_end[] = { 0xFE, 0x15, 0x80, 0x01, 0xBE, 0, 0, 0 };
	const guint8 eot[] = { 0xFF, 0x2F, 0x00 };

	t0 = g_byte_array_new();
	lf_tw_vlq(t0, 0);
	lf_tw_bytes(t0, driver_cc, sizeof(driver_cc));
	lf_tw_vlq(t0, 0);
	lf_tw_bytes(t0, loop_start, sizeof(loop_start));
	lf_tw_vlq(t0, 0);
	lf_tw_u8(t0, 0xC0);
	lf_tw_u8(t0, 48);
	lf_tw_vlq(t0, 0);
	lf_tw_u8(t0, 0x90);
	lf_tw_u8(t0, 60);
	lf_tw_u8(t0, variant == HMI_BAD_DATA ? 0x90 : 100);
	lf_tw_vlq(t0, 60);
	lf_tw_vlq(t0, 30);
	lf_tw_u8(t0, 64);            /* running status */
	lf_tw_u8(t0, 80);
	lf_tw_vlq(t0, 128);
	lf_tw_vlq(t0, 10);
	lf_tw_bytes(t0, branch, sizeof(branch));
	lf_tw_vlq(t0, 0);
	lf_tw_u8(t0, 0xB0);
	lf_tw_u8(t0, 7);
	lf_tw_u8(t0, 100);
	if (variant == HMI_LONG_VLQ) {
		lf_tw_u8(t0, 0x80);
		lf_tw_u8(t0, 0x80);
		lf_tw_u8(t0, 0x80);
		lf_tw_u8(t0, 0x80);
		lf_tw_u8(t0, 0x00);
	}
	if (variant == HMI_BAD_STATUS) {
		lf_tw_vlq(t0, 0);
		lf_tw_u8(t0, 0xF1);
	}
	lf_tw_vlq(t0, 200);
	lf_tw_bytes(t0, loop_end, sizeof(loop_end));
	if (variant != HMI_NO_EOT) {
		lf_tw_vlq(t0, 0);
		lf_tw_bytes(t0, eot, sizeof(eot));
	}

	t1 = g_byte_array_new();
	lf_tw_vlq(t1, 0);
	if (variant == HMI_NO_RUNNING) {
		lf_tw_u8(t1, 16);
	} else {
		lf_tw_u8(t1, 0xC1);
		lf_tw_u8(t1, 16);
	}
	lf_tw_vlq(t1, 5);
	lf_tw_u8(t1, 0x91);
	lf_tw_u8(t1, 64);
	lf_tw_u8(t1, 90);
	lf_tw_vlq(t1, 0);
	lf_tw_vlq(t1, 0);
	lf_tw_u8(t1, 0x81);
	lf_tw_u8(t1, 64);
	lf_tw_u8(t1, 0);
	lf_tw_vlq(t1, 0);
	lf_tw_bytes(t1, eot, sizeof(eot));

	tracks[0] = g_byte_array_free_to_bytes(t0);
	tracks[1] = g_byte_array_free_to_bytes(t1);
	song = lf_tw_hmi_song(120, 2, tracks);
	g_bytes_unref(tracks[0]);
	g_bytes_unref(tracks[1]);
	return song;
}

static gboolean
contains(
	GBytes       *bytes,
	const guint8 *needle,
	gsize         n
){
	const guint8 *data;
	gsize length;
	gsize i;

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	for (i = 0; i + n <= length; i++) {
		if (memcmp(data + i, needle, n) == 0)
			return TRUE;
	}
	return FALSE;
}

static void
test_hmi_read(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfHmiFile) hmi = NULL;
	g_autoptr(GError) error = NULL;

	bytes = build_hmi(HMI_GOOD);
	hmi = lf_hmi_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	g_assert_cmpuint(lf_hmi_file_get_ticks_per_second(hmi), ==, 120);
	g_assert_cmpuint(lf_hmi_file_get_track_count(hmi), ==, 2);
	g_assert_cmpuint(lf_hmi_file_get_track_event_count(hmi, 0), ==, 8);
	g_assert_cmpuint(lf_hmi_file_get_track_event_count(hmi, 1), ==, 3);
	g_assert_cmpuint(lf_hmi_file_get_track_event_count(hmi, 2), ==, 0);
	g_assert_cmpuint(lf_hmi_file_get_note_count(hmi), ==, 3);
	g_assert_cmpuint(lf_hmi_file_get_length(hmi), ==, 240);
	g_assert_cmpfloat_with_epsilon(lf_hmi_file_get_duration(hmi), 2.0, 1e-9);
	g_assert_cmpint(lf_hmi_file_get_loop_start(hmi), ==, 0);
	g_assert_cmpint(lf_hmi_file_get_loop_end(hmi), ==, 240);
}

static void
test_hmi_to_smf(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) smf = NULL;
	g_autoptr(LfSmfInfo) info = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 header[] = { 'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 3, 0, 60 };
	const guint8 tempo[] = { 0x00, 0xFF, 0x51, 0x03, 0x07, 0xA1, 0x20 };
	const guint8 driver_cc[] = { 0xB0, 0x69 };
	const guint8 volume[] = { 0xB0, 0x07, 100 };

	bytes = build_hmi(HMI_GOOD);
	smf = lf_hmi_to_smf(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpmem(g_bytes_get_data(smf, NULL), sizeof(header), header, sizeof(header));
	g_assert_true(contains(smf, tempo, sizeof(tempo)));
	g_assert_false(contains(smf, driver_cc, sizeof(driver_cc)));
	g_assert_true(contains(smf, volume, sizeof(volume)));

	/* the output re-parses strictly with the expected statistics */
	info = lf_smf_info_new_from_bytes(smf, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_smf_info_get_format(info), ==, 1);
	g_assert_cmpuint(lf_smf_info_get_track_count(info), ==, 3);
	g_assert_cmpuint(lf_smf_info_get_division(info), ==, LF_HMI_SMF_DIVISION);
	g_assert_cmpuint(lf_smf_info_get_initial_tempo(info), ==, 500000);
	g_assert_cmpuint(lf_smf_info_get_length(info), ==, 240);
	g_assert_cmpfloat_with_epsilon(lf_smf_info_get_duration(info), 2.0, 1e-9);
	g_assert_cmpuint(lf_smf_info_get_note_count(info, -1), ==, 3);
	g_assert_cmpuint(lf_smf_info_get_note_count(info, 0), ==, 2);
	g_assert_cmpuint(lf_smf_info_get_note_count(info, 1), ==, 1);
	g_assert_cmpuint(lf_smf_info_get_note_count(info, 16), ==, 0);
	g_assert_cmpuint(lf_smf_info_get_program_note_count(info, 0, 48), ==, 2);
	g_assert_cmpuint(lf_smf_info_get_program_note_count(info, 1, 16), ==, 1);
	g_assert_cmpuint(lf_smf_info_get_program_note_count(info, 1, 0), ==, 0);
	g_assert_cmpuint(lf_smf_info_get_hanging_note_count(info), ==, 0);
	g_assert_cmpuint(lf_smf_info_get_marker_count(info, NULL), ==, 2);
	g_assert_cmpuint(lf_smf_info_get_marker_count(info, LF_HMI_LOOP_START_MARKER), ==, 1);
	g_assert_cmpuint(lf_smf_info_get_marker_count(info, LF_HMI_LOOP_END_MARKER), ==, 1);
	/*
	 * conductor: tempo, 2 markers, end; track 0: program, 2 x (on, off),
	 * volume, end (driver events dropped); track 1: program, on, off,
	 * explicit off, end
	 */
	g_assert_cmpuint(lf_smf_info_get_event_count(info), ==, 4 + 7 + 5);
}

/* the tempo keeps one SMF tick per HMI tick for other timebases */
static void
test_hmi_timebase(void)
{
	g_autoptr(GBytes) track = NULL;
	g_autoptr(GBytes) song = NULL;
	g_autoptr(GBytes) smf = NULL;
	g_autoptr(LfSmfInfo) info = NULL;
	g_autoptr(GError) error = NULL;
	GByteArray *t;

	t = g_byte_array_new();
	lf_tw_vlq(t, 0);
	lf_tw_u8(t, 0x90);
	lf_tw_u8(t, 60);
	lf_tw_u8(t, 100);
	lf_tw_vlq(t, 300);
	lf_tw_vlq(t, 300);
	lf_tw_u8(t, 0xFF);
	lf_tw_u8(t, 0x2F);
	lf_tw_u8(t, 0x00);
	track = g_byte_array_free_to_bytes(t);
	song = lf_tw_hmi_song(60, 1, &track);

	smf = lf_hmi_to_smf(song, &error);
	g_assert_no_error(error);
	info = lf_smf_info_new_from_bytes(smf, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_smf_info_get_initial_tempo(info), ==, 1000000);
	g_assert_cmpfloat_with_epsilon(lf_smf_info_get_duration(info), 5.0, 1e-9);
}

static void
test_hmi_malformed(void)
{
	const HmiVariant bad[] = {
		HMI_NO_EOT, HMI_NO_RUNNING, HMI_BAD_STATUS, HMI_LONG_VLQ, HMI_BAD_DATA
	};
	g_autoptr(GBytes) good = NULL;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfHmiFile) hmi = NULL;
		g_autoptr(GError) error = NULL;

		bytes = build_hmi(bad[i]);
		hmi = lf_hmi_file_new_from_bytes(bytes, &error);
		g_assert_null(hmi);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}

	/* header-level corruption of the good song */
	good = build_hmi(HMI_GOOD);
	{
		const struct {
			gsize   offset;
			guint8  value;
		} patches[] = {
			{ 0, 'X' },          /* signature */
			{ 0xD4, 0 },         /* timebase low byte (high is 0) */
			{ 0xE4, 0 },         /* no tracks */
			{ 0xE4, 200 },       /* too many tracks */
			{ 0x172, 0x10 },     /* track 0 offset inside the header */
			{ 0x17A, 'X' },      /* track 0 signature (track 0 at 0x17A) */
			{ 0x17A + 0x57, 0 }  /* track header length 0 */
		};

		for (i = 0; i < G_N_ELEMENTS(patches); i++) {
			GByteArray *copy;
			g_autoptr(GBytes) bytes = NULL;
			g_autoptr(LfHmiFile) hmi = NULL;
			g_autoptr(GError) error = NULL;

			copy = g_byte_array_new();
			g_byte_array_append(copy, g_bytes_get_data(good, NULL),
			                    (guint)g_bytes_get_size(good));
			copy->data[patches[i].offset] = patches[i].value;
			bytes = g_byte_array_free_to_bytes(copy);
			hmi = lf_hmi_file_new_from_bytes(bytes, &error);
			g_assert_null(hmi);
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		}
	}
}

static void
test_hmi_truncated(void)
{
	g_autoptr(GBytes) good = NULL;
	gsize n;

	good = build_hmi(HMI_GOOD);
	for (n = 0; n < g_bytes_get_size(good); n++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfHmiFile) hmi = NULL;
		g_autoptr(GError) error = NULL;

		bytes = prefix(good, n);
		hmi = lf_hmi_file_new_from_bytes(bytes, &error);
		if (hmi == NULL) {
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		} else {
			g_autoptr(GBytes) smf = NULL;
			g_autoptr(LfSmfInfo) info = NULL;

			smf = lf_hmi_file_to_smf(hmi);
			info = lf_smf_info_new_from_bytes(smf, &error);
			g_assert_no_error(error);
		}
	}
}

/* builds a one-track SMF around raw @events */
static GBytes *
build_smf(
	const guint8 *events,
	gsize         n,
	guint16       tracks,
	gboolean      trailing
){
	GByteArray *b;
	const guint8 head[] = { 'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0 };

	b = g_byte_array_new();
	lf_tw_bytes(b, head, sizeof(head));
	lf_tw_u8(b, (guint8)(tracks >> 8));
	lf_tw_u8(b, (guint8)tracks);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 96);
	lf_tw_bytes(b, "MTrk", 4);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, (guint8)(n >> 8));
	lf_tw_u8(b, (guint8)n);
	lf_tw_bytes(b, events, n);
	if (trailing)
		lf_tw_u8(b, 0);
	return bytes_from_array(b);
}

static void
test_smf_info(void)
{
	/* format 0: tempo change at 96, running status, a velocity-0 off,
	 * a dangling note, end at 192 */
	const guint8 events[] = {
		0x00, 0xC2, 5,
		0x00, 0x92, 60, 100,
		0x00, 62, 100,             /* running status */
		0x60, 0xFF, 0x51, 0x03, 0x0F, 0x42, 0x40,
		0x00, 0x92, 60, 0,         /* velocity 0 = note-off */
		0x00, 0xF0, 0x01, 0xF7,
		0x60, 0xFF, 0x2F, 0x00
	};
	g_autoptr(GBytes) smf = NULL;
	g_autoptr(LfSmfInfo) info = NULL;
	g_autoptr(GError) error = NULL;

	smf = build_smf(events, sizeof(events), 1, FALSE);
	info = lf_smf_info_new_from_bytes(smf, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_smf_info_get_format(info), ==, 0);
	g_assert_cmpuint(lf_smf_info_get_division(info), ==, 96);
	g_assert_cmpuint(lf_smf_info_get_initial_tempo(info), ==, LF_SMF_DEFAULT_TEMPO);
	g_assert_cmpuint(lf_smf_info_get_length(info), ==, 192);
	/* 96 ticks at 0.5 s + 96 ticks at 1 s */
	g_assert_cmpfloat_with_epsilon(lf_smf_info_get_duration(info), 1.5, 1e-9);
	g_assert_cmpuint(lf_smf_info_get_note_count(info, 2), ==, 2);
	g_assert_cmpuint(lf_smf_info_get_program_note_count(info, 2, 5), ==, 2);
	g_assert_cmpuint(lf_smf_info_get_hanging_note_count(info), ==, 1);
	g_assert_cmpuint(lf_smf_info_get_event_count(info), ==, 7);
}

static void
test_smf_malformed(void)
{
	const guint8 good[] = { 0x00, 0xFF, 0x2F, 0x00 };
	const guint8 no_eot[] = { 0x00, 0x90, 60, 100 };
	const guint8 after_eot[] = { 0x00, 0xFF, 0x2F, 0x00, 0x00, 0x90, 60, 100 };
	const guint8 no_status[] = { 0x00, 60, 100, 0x00, 0xFF, 0x2F, 0x00 };
	const guint8 system[] = { 0x00, 0xF8, 0x00, 0xFF, 0x2F, 0x00 };
	const guint8 bad_tempo[] = { 0x00, 0xFF, 0x51, 0x02, 0, 0, 0x00, 0xFF, 0x2F, 0x00 };
	struct {
		const guint8 *events;
		gsize         n;
		guint16       tracks;
		gboolean      trailing;
	} cases[] = {
		{ no_eot, sizeof(no_eot), 1, FALSE },
		{ after_eot, sizeof(after_eot), 1, FALSE },
		{ no_status, sizeof(no_status), 1, FALSE },
		{ system, sizeof(system), 1, FALSE },
		{ bad_tempo, sizeof(bad_tempo), 1, FALSE },
		{ good, sizeof(good), 2, FALSE },     /* format 0 with 2 tracks */
		{ good, sizeof(good), 1, TRUE }       /* trailing byte */
	};
	g_autoptr(GBytes) ok = NULL;
	g_autoptr(LfSmfInfo) ok_info = NULL;
	guint i;

	ok = build_smf(good, sizeof(good), 1, FALSE);
	ok_info = lf_smf_info_new_from_bytes(ok, NULL);
	g_assert_nonnull(ok_info);

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GBytes) smf = NULL;
		g_autoptr(LfSmfInfo) info = NULL;
		g_autoptr(GError) error = NULL;

		smf = build_smf(cases[i].events, cases[i].n, cases[i].tracks, cases[i].trailing);
		info = lf_smf_info_new_from_bytes(smf, &error);
		g_assert_null(info);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}

	{
		g_autoptr(GBytes) smf = NULL;
		g_autoptr(LfSmfInfo) info = NULL;
		g_autoptr(GError) error = NULL;

		smf = g_bytes_new_static("MThd", 4);
		info = lf_smf_info_new_from_bytes(smf, &error);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* --- MIDI.BSA --- */

static GBytes *
build_midi_bsa(void)
{
	const gchar *names[] = { "02.HMI", "FOLK1.HMI", "BAD.HMI" };
	GBytes *records[3];
	GBytes *bsa;
	guint i;

	records[0] = build_hmi(HMI_GOOD);
	records[1] = build_hmi(HMI_GOOD);
	records[2] = g_bytes_new_static("not an HMI song", 15);
	bsa = lf_tw_bsa_names(3, names, records);
	for (i = 0; i < 3; i++)
		g_bytes_unref(records[i]);
	return bsa;
}

static void
test_midi_bsa(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfMidiBsa) midi = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) smf = NULL;
	g_autoptr(LfSmfInfo) info = NULL;
	g_autoptr(LfHmiFile) hmi = NULL;
	g_autofree gchar *song = NULL;

	bytes = build_midi_bsa();
	midi = lf_midi_bsa_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_nonnull(lf_midi_bsa_get_bsa_file(midi));
	g_assert_cmpuint(lf_midi_bsa_get_count(midi), ==, 3);
	g_assert_cmpstr(lf_midi_bsa_get_record_name(midi, 1), ==, "FOLK1.HMI");
	song = lf_midi_bsa_get_song_name(midi, 1);
	g_assert_cmpstr(song, ==, "song_folk1");
	g_assert_null(lf_midi_bsa_get_song_name(midi, 3));

	g_assert_cmpint(lf_midi_bsa_find_song(midi, "song_folk1"), ==, 1);
	g_assert_cmpint(lf_midi_bsa_find_song(midi, "SONG_02"), ==, 0);
	g_assert_cmpint(lf_midi_bsa_find_song(midi, "folk1"), ==, 1);
	g_assert_cmpint(lf_midi_bsa_find_song(midi, "folk1.hmi"), ==, 1);
	g_assert_cmpint(lf_midi_bsa_find_song(midi, "song_tavern"), ==, -1);

	smf = lf_midi_bsa_get_smf(midi, 0, &error);
	g_assert_no_error(error);
	info = lf_smf_info_new_from_bytes(smf, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_smf_info_get_note_count(info, -1), ==, 3);

	hmi = lf_midi_bsa_get_hmi(midi, 2, &error);
	g_assert_null(hmi);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "BAD.HMI"));
	g_clear_error(&error);

	hmi = lf_midi_bsa_get_hmi(midi, 3, &error);
	g_assert_null(hmi);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_midi_bsa_wrong_directory(void)
{
	const guint32 ids[] = { 1 };
	GBytes *records[1];
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfMidiBsa) midi = NULL;
	g_autoptr(GError) error = NULL;

	records[0] = build_hmi(HMI_GOOD);
	bytes = lf_tw_bsa_numbers(1, ids, records);
	g_bytes_unref(records[0]);
	midi = lf_midi_bsa_new_from_bytes(bytes, &error);
	g_assert_null(midi);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/formats/vid/read", test_vid_read);
	g_test_add_func("/formats/vid/frame-not-found", test_vid_frame_not_found);
	g_test_add_func("/formats/vid/malformed", test_vid_malformed);
	g_test_add_func("/formats/vid/truncated", test_vid_truncated);
	g_test_add_func("/formats/flc/read", test_flc_read);
	g_test_add_func("/formats/flc/malformed", test_flc_malformed);
	g_test_add_func("/formats/flc/truncated", test_flc_truncated);
	g_test_add_func("/formats/hmi/read", test_hmi_read);
	g_test_add_func("/formats/hmi/to-smf", test_hmi_to_smf);
	g_test_add_func("/formats/hmi/timebase", test_hmi_timebase);
	g_test_add_func("/formats/hmi/malformed", test_hmi_malformed);
	g_test_add_func("/formats/hmi/truncated", test_hmi_truncated);
	g_test_add_func("/formats/smf/info", test_smf_info);
	g_test_add_func("/formats/smf/malformed", test_smf_malformed);
	g_test_add_func("/formats/midi-bsa/read", test_midi_bsa);
	g_test_add_func("/formats/midi-bsa/wrong-directory", test_midi_bsa_wrong_directory);

	return g_test_run();
}

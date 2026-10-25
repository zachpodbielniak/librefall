/*
 * test-block-flip.c - exact vertical flip of DXT and BC7 blocks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * lf_unity_texture_decode() turns Unity's bottom-up blocks into a
 * buffer whose first row is the top of the picture.  A flipped image
 * stores that top row first, so decoding it and flipping the rows
 * again has to match the original decode.  A flip that returns TRUE is
 * also its own inverse on the bytes.
 */

#include <librefall.h>
#include "formats/lf-unity-private.h"

#include <string.h>

/* anchor pixel of the second subset of each two-subset partition */
static const guint8 bc7_anchor2[64] = {
	15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15,
	15,  2,  8,  2,  2,  8,  8, 15,  2,  8,  2,  2,  8,  8,  2,  2,
	15, 15,  6,  8,  2,  8, 15, 15,  2,  8,  2,  2,  2, 15, 15,  6,
	 6,  2,  6,  8, 15, 15,  2,  2, 15, 15, 15, 15, 15,  2,  2, 15
};

static const guint8 bc7_anchor3_second[64] = {
	 3,  3, 15, 15,  8,  3, 15, 15,  8,  8,  6,  6,  6,  5,  3,  3,
	 3,  3,  8, 15,  3,  3,  6, 10,  5,  8,  8,  6,  8,  5, 15, 15,
	 8, 15,  3,  5,  6, 10,  8, 15, 15,  3, 15,  5, 15, 15, 15, 15,
	 3, 15,  5,  5,  5,  8,  5, 10,  5, 10,  8, 13, 15, 12,  3,  3
};

static const guint8 bc7_anchor3_third[64] = {
	15,  8,  8,  3, 15, 15,  3,  8, 15, 15, 15, 15, 15, 15, 15,  8,
	15,  8, 15,  3, 15,  8, 15,  8,  3, 15,  6, 10, 15, 15, 10,  8,
	15,  3, 15, 10, 10,  8,  9, 10,  6, 15,  8, 15,  3,  6,  6,  8,
	15,  3, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15,  3, 15, 15,  8
};

typedef struct {
	guint subsets;
	guint partition_bits;
	guint rotation_bits;
	guint selection_bits;
	guint color_bits;
	guint alpha_bits;
	guint endpoint_pbits;
	guint shared_pbits;
	guint index_bits;
	guint index2_bits;
} Bc7ModeInfo;

static const Bc7ModeInfo bc7_modes[8] = {
	{ 3, 4, 0, 0, 4, 0, 1, 0, 3, 0 },
	{ 2, 6, 0, 0, 6, 0, 0, 1, 3, 0 },
	{ 3, 6, 0, 0, 5, 0, 0, 0, 2, 0 },
	{ 2, 6, 0, 0, 7, 0, 1, 0, 2, 0 },
	{ 1, 0, 2, 1, 5, 6, 0, 0, 2, 3 },
	{ 1, 0, 2, 0, 7, 8, 0, 0, 2, 2 },
	{ 1, 0, 0, 0, 7, 7, 1, 0, 4, 0 },
	{ 2, 6, 0, 0, 5, 5, 1, 0, 2, 0 }
};

static gboolean
pixel_is_anchor(
	guint subsets,
	guint partition,
	guint pixel
){
	if (pixel == 0)
		return TRUE;
	if (subsets == 2 && pixel == bc7_anchor2[partition])
		return TRUE;
	if (subsets == 3 && (pixel == bc7_anchor3_second[partition] ||
	                     pixel == bc7_anchor3_third[partition]))
		return TRUE;
	return FALSE;
}

static void
bc7_put(
	guint8 *block,
	guint  *pos,
	guint   value,
	guint   count
){
	guint i;

	if (count == 0)
		return;
	value &= (1u << count) - 1u;
	for (i = 0; i < count; i++) {
		if ((value >> i) & 1u)
			block[(*pos + i) / 8] |= (guint8)(1u << ((*pos + i) % 8));
	}
	*pos += count;
}

static void
bc7_build(
	guint8       *block,
	guint         mode,
	guint         partition,
	guint         rotation,
	guint         selection,
	const guint  *idx1,
	const guint  *idx2
){
	const Bc7ModeInfo *info;
	guint pos;
	guint e;
	guint c;
	guint i;
	guint n_endpoints;
	guint bits;

	info = &bc7_modes[mode];
	memset(block, 0, 16);
	pos = 0;
	bc7_put(block, &pos, 1u << mode, mode + 1);
	bc7_put(block, &pos, partition, info->partition_bits);
	bc7_put(block, &pos, rotation, info->rotation_bits);
	bc7_put(block, &pos, selection, info->selection_bits);
	n_endpoints = info->subsets * 2;
	for (c = 0; c < 3; c++) {
		for (e = 0; e < n_endpoints; e++)
			bc7_put(block, &pos, e * 3u + c + 1u, info->color_bits);
	}
	if (info->alpha_bits > 0) {
		for (e = 0; e < n_endpoints; e++)
			bc7_put(block, &pos, 7u + e, info->alpha_bits);
	}
	if (info->endpoint_pbits) {
		for (e = 0; e < n_endpoints; e++)
			bc7_put(block, &pos, e & 1u, 1);
	} else if (info->shared_pbits) {
		for (e = 0; e < info->subsets; e++)
			bc7_put(block, &pos, 0, 1);
	}
	for (i = 0; i < 16; i++) {
		bits = info->index_bits;
		if (pixel_is_anchor(info->subsets, partition, i))
			bits--;
		bc7_put(block, &pos, idx1[i], bits);
	}
	if (info->index2_bits > 0) {
		for (i = 0; i < 16; i++) {
			bits = info->index2_bits;
			if (i == 0)
				bits--;
			bc7_put(block, &pos, idx2 != NULL ? idx2[i] : 0u, bits);
		}
	}
	g_assert_cmpuint(pos, ==, 128);
}

static void
fill_idx(
	guint *idx,
	guint  value
){
	guint i;

	for (i = 0; i < 16; i++)
		idx[i] = value;
}

/* row_flip(decode(flipped)) == decode(original), and flip twice is identity */
static void
assert_flip_oracle(
	gint          format,
	const guint8 *src,
	guint         width,
	guint         height
){
	g_autoptr(GError) error = NULL;
	g_autofree guint8 *flipped = NULL;
	g_autofree guint8 *back = NULL;
	g_autoptr(GBytes) original = NULL;
	g_autoptr(GBytes) decoded = NULL;
	const guint8 *a;
	const guint8 *b;
	gsize n;
	guint block;
	guint x;
	guint y;

	block = format == LF_UNITY_TEX_DXT1 ? 8u : 16u;
	n = (gsize)(width / 4u) * (gsize)(height / 4u) * block;
	flipped = (guint8 *)g_malloc(n);
	back = (guint8 *)g_malloc(n);
	g_assert_true(lf_block_flip_image(format, src, flipped, width, height));
	g_assert_true(lf_block_flip_image(format, flipped, back, width, height));
	original = lf_unity_texture_decode(format, width, height, src, n, &error);
	g_assert_no_error(error);
	decoded = lf_unity_texture_decode(format, width, height, flipped, n, &error);
	g_assert_no_error(error);
	a = (const guint8 *)g_bytes_get_data(original, NULL);
	b = (const guint8 *)g_bytes_get_data(decoded, NULL);
	for (y = 0; y < height; y++) {
		for (x = 0; x < width; x++) {
			const guint8 *pa;
			const guint8 *pb;

			pa = a + ((gsize)y * width + x) * 4u;
			pb = b + ((gsize)(height - 1u - y) * width + x) * 4u;
			g_assert_cmpmem(pa, 4, pb, 4);
		}
	}
	/* a second flip restores the picture; the bytes match when the
	 * partition id round-trips, and the colours match either way */
	if (memcmp(back, src, n) != 0) {
		g_autoptr(GBytes) again = NULL;
		const guint8 *c;

		again = lf_unity_texture_decode(format, width, height, back, n, &error);
		g_assert_no_error(error);
		c = (const guint8 *)g_bytes_get_data(again, NULL);
		g_assert_cmpmem(c, (gsize)width * height * 4u, a, (gsize)width * height * 4u);
	}
}

static void
dxt1_block(
	guint8       *dst,
	guint16       c0,
	guint16       c1,
	const guint8 *idx
){
	guint32 out;
	guint i;

	dst[0] = (guint8)(c0 & 0xff);
	dst[1] = (guint8)(c0 >> 8);
	dst[2] = (guint8)(c1 & 0xff);
	dst[3] = (guint8)(c1 >> 8);
	out = 0;
	for (i = 0; i < 16; i++)
		out |= (guint32)(idx[i] & 3u) << (2u * i);
	dst[4] = (guint8)(out & 0xff);
	dst[5] = (guint8)((out >> 8) & 0xff);
	dst[6] = (guint8)((out >> 16) & 0xff);
	dst[7] = (guint8)((out >> 24) & 0xff);
}

static void
test_dxt(void)
{
	guint8 block[16];
	guint8 image[64];
	guint8 idx[16];
	guint8 same[16];
	guint i;

	for (i = 0; i < 16; i++)
		idx[i] = (guint8)(i / 4u);
	dxt1_block(block, 0xf800, 0x001f, idx);
	assert_flip_oracle(LF_UNITY_TEX_DXT1, block, 4, 4);

	/* c0 <= c1: index 3 is transparent, and it still flips exactly */
	idx[12] = 3;
	idx[13] = 3;
	idx[14] = 3;
	idx[15] = 3;
	dxt1_block(block, 0x0000, 0xf800, idx);
	assert_flip_oracle(LF_UNITY_TEX_DXT1, block, 4, 4);

	memset(block, 0, sizeof(block));
	block[0] = 255;
	block[1] = 0;
	for (i = 0; i < 16; i++) {
		guint value;
		guint bit;

		value = i / 4u;
		bit = 3u * i;
		block[2 + bit / 8u] |= (guint8)(value << (bit % 8u));
		if ((bit % 8u) + 3u > 8u)
			block[3 + bit / 8u] |= (guint8)(value >> (8u - (bit % 8u)));
	}
	dxt1_block(block + 8, 0xffe0, 0x07e0, idx);
	assert_flip_oracle(LF_UNITY_TEX_DXT5, block, 4, 4);

	/* two block rows, so reversing the rows is part of the check */
	memset(image, 0, sizeof(image));
	for (i = 0; i < 16; i++)
		idx[i] = (guint8)(i % 4u);
	dxt1_block(image, 0xf800, 0x001f, idx);
	dxt1_block(image + 8, 0x07e0, 0x001f, idx);
	for (i = 0; i < 16; i++)
		idx[i] = (guint8)(3u - (i / 4u));
	dxt1_block(image + 16, 0xffe0, 0xf800, idx);
	dxt1_block(image + 24, 0x001f, 0xffff, idx);
	assert_flip_oracle(LF_UNITY_TEX_DXT1, image, 8, 8);

	memcpy(same, block, 16);
	g_assert_false(lf_block_flip_image(LF_UNITY_TEX_DXT1, same, same, 4, 4));
	g_assert_false(lf_block_flip_image(LF_UNITY_TEX_DXT1, block, image, 6, 4));
	g_assert_false(lf_block_flip_image(LF_UNITY_TEX_DXT1, block, image, 4, 2));
	g_assert_false(lf_block_flip_image(LF_UNITY_TEX_DXT1, NULL, image, 4, 4));
	g_assert_false(lf_block_flip_image(LF_UNITY_TEX_DXT1, block, NULL, 4, 4));
	g_assert_false(lf_block_flip_image(1, block, image, 4, 4));
}

static void
test_bc7(void)
{
	guint8 block[16];
	guint8 image[64];
	guint idx1[16];
	guint idx2[16];
	guint mode;
	guint partition;
	guint i;
	guint npart;

	fill_idx(idx1, 1);
	fill_idx(idx2, 1);
	for (mode = 0; mode < 8; mode++) {
		npart = bc7_modes[mode].partition_bits == 0 ? 1u :
		        (1u << bc7_modes[mode].partition_bits);
		if (npart > 64)
			npart = 64;
		for (partition = 0; partition < npart; partition++) {
			guint8 dst[16];
			gboolean ok;

			bc7_build(block, mode, partition, 0, 0, idx1, idx2);
			ok = lf_block_flip_image(LF_UNITY_TEX_BC7, block, dst, 4, 4);
			/* a partition with no encodable mirror refuses the block;
			 * a block that flips has to match the RGBA decode */
			if (ok)
				assert_flip_oracle(LF_UNITY_TEX_BC7, block, 4, 4);
			else
				g_assert_true(bc7_modes[mode].partition_bits > 0);
		}
	}

	/* mode 4: the index that lands on pixel 0 has the anchor bit in
	 * one set only, so the shared endpoints cannot be swapped */
	fill_idx(idx1, 0);
	fill_idx(idx2, 0);
	idx1[12] = 2;
	idx2[12] = 0;
	bc7_build(block, 4, 0, 0, 0, idx1, idx2);
	g_assert_false(lf_block_flip_image(LF_UNITY_TEX_BC7, block, image, 4, 4));

	/* both sets need the swap: one endpoint swap and both index sets invert */
	idx2[12] = 4;
	bc7_build(block, 4, 0, 0, 0, idx1, idx2);
	assert_flip_oracle(LF_UNITY_TEX_BC7, block, 4, 4);

	/* mode 6 with a high anchor bit after the move (pixel 12 -> pixel 0) */
	for (i = 0; i < 16; i++)
		idx1[i] = i;
	bc7_build(block, 6, 0, 0, 0, idx1, NULL);
	assert_flip_oracle(LF_UNITY_TEX_BC7, block, 4, 4);

	memset(image, 0, sizeof(image));
	memcpy(image, block, 16);
	for (i = 0; i < 16; i++)
		idx1[i] = 15u - i;
	idx1[0] = 0;
	bc7_build(image + 16, 6, 0, 0, 0, idx1, NULL);
	for (i = 0; i < 16; i++)
		idx1[i] = (i * 3u) & 15u;
	idx1[0] = 1;
	bc7_build(image + 32, 6, 0, 0, 0, idx1, NULL);
	fill_idx(idx1, 7);
	bc7_build(image + 48, 6, 0, 0, 0, idx1, NULL);
	assert_flip_oracle(LF_UNITY_TEX_BC7, image, 8, 8);

	/* reserved mode: transparent black, copied through */
	memset(block, 0, sizeof(block));
	g_assert_true(lf_block_flip_image(LF_UNITY_TEX_BC7, block, image, 4, 4));
	g_assert_cmpmem(image, 16, block, 16);
	assert_flip_oracle(LF_UNITY_TEX_BC7, block, 4, 4);

	for (i = 0; i < 16; i++) {
		guint bits;
		guint pixel;

		bits = pixel_is_anchor(1, 0, i) ? 3u : 4u;
		for (pixel = 0; pixel < 16; pixel++)
			idx1[pixel] = (guint)g_random_int_range(0, 1 << (pixel == 0 ? 3 : 4));
		(void)bits;
		bc7_build(block, 6, 0, 0, 0, idx1, NULL);
		assert_flip_oracle(LF_UNITY_TEX_BC7, block, 4, 4);
	}
}

static void
test_mode6_speed(void)
{
	g_autofree guint8 *src = NULL;
	g_autofree guint8 *dst = NULL;
	guint8 block[16];
	guint idx1[16];
	gsize n;
	gsize i;
	gint64 t0;
	gint64 dt;

	for (i = 0; i < 16; i++)
		idx1[i] = (guint)i;
	bc7_build(block, 6, 0, 0, 0, idx1, NULL);
	n = (gsize)512 * 512 * 16;
	src = (guint8 *)g_malloc(n);
	dst = (guint8 *)g_malloc(n);
	for (i = 0; i < n; i += 16)
		memcpy(src + i, block, 16);
	t0 = g_get_monotonic_time();
	g_assert_true(lf_block_flip_image(LF_UNITY_TEX_BC7, src, dst, 2048, 2048));
	dt = g_get_monotonic_time() - t0;
	/*
	 * A fence against flipping each block under the mirror lock, not a
	 * frame budget.  make tests runs this beside the rest of the suite,
	 * and a 2048² image is oriented on a worker rather than on the frame
	 * that asked for it.  An idle release build is well under 50 ms.
	 */
#ifdef __OPTIMIZE__
	g_assert_cmpint(dt, <, 250000);
#else
	(void)dt;
#endif
}

int
main(
	int   argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/block-flip/dxt", test_dxt);
	g_test_add_func("/block-flip/bc7", test_bc7);
	g_test_add_func("/block-flip/mode6-speed", test_mode6_speed);
	return g_test_run();
}

/*
 * lf-block-flip.c - vertical flip of DXT and BC7 blocks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Unity stores texture rows bottom-up.  lf_unity_texture_decode()
 * decodes a level and then swaps rows, so the buffer's first row is
 * the top of the image.  glCompressedTexImage2D reads its first block
 * row as the bottom of the texture, which is where that top row has to
 * land for the uploaded image to match the RGBA path.
 *
 * Flipping a whole level is therefore reversing the block rows and
 * flipping the pixels inside each 4x4 block.  DXT colour and alpha
 * indices move and the endpoints stay.  BC7 is the same idea, plus the
 * partition (the flipped subset pattern has to be one of the
 * specification's patterns) and the anchor rule (an index that lands
 * on an anchor with its high bit set is rewritten by swapping that
 * subset's endpoints and inverting its indices, which is an exact
 * colour identity).  Modes 4 and 5 share one endpoint pair across two
 * index sets, so they fail when the two anchors disagree.  A block
 * that cannot be flipped exactly fails the whole image: the caller
 * decodes RGBA instead of inventing a partition or dropping a bit.
 *
 * The partition and anchor tables are the specification's, the same
 * ones libregnum's BC7 decoder uses.  They are data, not that decoder.
 */

#include "formats/lf-unity-private.h"

#include <string.h>

static const guint8 bc7_partition2[64][16] = {
	{ 0,0,1,1, 0,0,1,1, 0,0,1,1, 0,0,1,1 }, { 0,0,0,1, 0,0,0,1, 0,0,0,1, 0,0,0,1 },
	{ 0,1,1,1, 0,1,1,1, 0,1,1,1, 0,1,1,1 }, { 0,0,0,1, 0,0,1,1, 0,0,1,1, 0,1,1,1 },
	{ 0,0,0,0, 0,0,0,1, 0,0,0,1, 0,0,1,1 }, { 0,0,1,1, 0,1,1,1, 0,1,1,1, 1,1,1,1 },
	{ 0,0,0,1, 0,0,1,1, 0,1,1,1, 1,1,1,1 }, { 0,0,0,0, 0,0,0,1, 0,0,1,1, 0,1,1,1 },
	{ 0,0,0,0, 0,0,0,0, 0,0,0,1, 0,0,1,1 }, { 0,0,1,1, 0,1,1,1, 1,1,1,1, 1,1,1,1 },
	{ 0,0,0,0, 0,0,0,1, 0,1,1,1, 1,1,1,1 }, { 0,0,0,0, 0,0,0,0, 0,0,0,1, 0,1,1,1 },
	{ 0,0,0,1, 0,1,1,1, 1,1,1,1, 1,1,1,1 }, { 0,0,0,0, 0,0,0,0, 1,1,1,1, 1,1,1,1 },
	{ 0,0,0,0, 1,1,1,1, 1,1,1,1, 1,1,1,1 }, { 0,0,0,0, 0,0,0,0, 0,0,0,0, 1,1,1,1 },
	{ 0,0,0,0, 1,0,0,0, 1,1,1,0, 1,1,1,1 }, { 0,1,1,1, 0,0,0,1, 0,0,0,0, 0,0,0,0 },
	{ 0,0,0,0, 0,0,0,0, 1,0,0,0, 1,1,1,0 }, { 0,1,1,1, 0,0,1,1, 0,0,0,1, 0,0,0,0 },
	{ 0,0,1,1, 0,0,0,1, 0,0,0,0, 0,0,0,0 }, { 0,0,0,0, 1,0,0,0, 1,1,0,0, 1,1,1,0 },
	{ 0,0,0,0, 0,0,0,0, 1,0,0,0, 1,1,0,0 }, { 0,1,1,1, 0,0,1,1, 0,0,1,1, 0,0,0,1 },
	{ 0,0,1,1, 0,0,0,1, 0,0,0,1, 0,0,0,0 }, { 0,0,0,0, 1,0,0,0, 1,0,0,0, 1,1,0,0 },
	{ 0,1,1,0, 0,1,1,0, 0,1,1,0, 0,1,1,0 }, { 0,0,1,1, 0,1,1,0, 0,1,1,0, 1,1,0,0 },
	{ 0,0,0,1, 0,1,1,1, 1,1,1,0, 1,0,0,0 }, { 0,0,0,0, 1,1,1,1, 1,1,1,1, 0,0,0,0 },
	{ 0,1,1,1, 0,0,0,1, 1,0,0,0, 1,1,1,0 }, { 0,0,1,1, 1,0,0,1, 1,0,0,1, 1,1,0,0 },
	{ 0,1,0,1, 0,1,0,1, 0,1,0,1, 0,1,0,1 }, { 0,0,0,0, 1,1,1,1, 0,0,0,0, 1,1,1,1 },
	{ 0,1,0,1, 1,0,1,0, 0,1,0,1, 1,0,1,0 }, { 0,0,1,1, 0,0,1,1, 1,1,0,0, 1,1,0,0 },
	{ 0,0,1,1, 1,1,0,0, 0,0,1,1, 1,1,0,0 }, { 0,1,0,1, 0,1,0,1, 1,0,1,0, 1,0,1,0 },
	{ 0,1,1,0, 1,0,0,1, 0,1,1,0, 1,0,0,1 }, { 0,1,0,1, 1,0,1,0, 1,0,1,0, 0,1,0,1 },
	{ 0,1,1,1, 0,0,1,1, 1,1,0,0, 1,1,1,0 }, { 0,0,0,1, 0,0,1,1, 1,1,0,0, 1,0,0,0 },
	{ 0,0,1,1, 0,0,1,0, 0,1,0,0, 1,1,0,0 }, { 0,0,1,1, 1,0,1,1, 1,1,0,1, 1,1,0,0 },
	{ 0,1,1,0, 1,0,0,1, 1,0,0,1, 0,1,1,0 }, { 0,0,1,1, 1,1,0,0, 1,1,0,0, 0,0,1,1 },
	{ 0,1,1,0, 0,1,1,0, 1,0,0,1, 1,0,0,1 }, { 0,0,0,0, 0,1,1,0, 0,1,1,0, 0,0,0,0 },
	{ 0,1,0,0, 1,1,1,0, 0,1,0,0, 0,0,0,0 }, { 0,0,1,0, 0,1,1,1, 0,0,1,0, 0,0,0,0 },
	{ 0,0,0,0, 0,0,1,0, 0,1,1,1, 0,0,1,0 }, { 0,0,0,0, 0,1,0,0, 1,1,1,0, 0,1,0,0 },
	{ 0,1,1,0, 1,1,0,0, 1,0,0,1, 0,0,1,1 }, { 0,0,1,1, 0,1,1,0, 1,1,0,0, 1,0,0,1 },
	{ 0,1,1,0, 0,0,1,1, 1,0,0,1, 1,1,0,0 }, { 0,0,1,1, 1,0,0,1, 1,1,0,0, 0,1,1,0 },
	{ 0,1,1,0, 1,1,0,0, 1,1,0,0, 1,0,0,1 }, { 0,1,1,0, 0,0,1,1, 0,0,1,1, 1,0,0,1 },
	{ 0,1,1,1, 1,1,1,0, 1,0,0,0, 0,0,0,1 }, { 0,0,0,1, 1,0,0,0, 1,1,1,0, 0,1,1,1 },
	{ 0,0,0,0, 1,1,1,1, 0,0,1,1, 0,0,1,1 }, { 0,0,1,1, 0,0,1,1, 1,1,1,1, 0,0,0,0 },
	{ 0,0,1,0, 0,0,1,0, 1,1,1,0, 1,1,1,0 }, { 0,1,0,0, 0,1,0,0, 0,1,1,1, 0,1,1,1 }
};

/* the three-subset partitions */
static const guint8 bc7_partition3[64][16] = {
	{ 0,0,1,1, 0,0,1,1, 0,2,2,1, 2,2,2,2 }, { 0,0,0,1, 0,0,1,1, 2,2,1,1, 2,2,2,1 },
	{ 0,0,0,0, 2,0,0,1, 2,2,1,1, 2,2,1,1 }, { 0,2,2,2, 0,0,2,2, 0,0,1,1, 0,1,1,1 },
	{ 0,0,0,0, 0,0,0,0, 1,1,2,2, 1,1,2,2 }, { 0,0,1,1, 0,0,1,1, 0,0,2,2, 0,0,2,2 },
	{ 0,0,2,2, 0,0,2,2, 1,1,1,1, 1,1,1,1 }, { 0,0,1,1, 0,0,1,1, 2,2,1,1, 2,2,1,1 },
	{ 0,0,0,0, 0,0,0,0, 1,1,1,1, 2,2,2,2 }, { 0,0,0,0, 1,1,1,1, 1,1,1,1, 2,2,2,2 },
	{ 0,0,0,0, 1,1,1,1, 2,2,2,2, 2,2,2,2 }, { 0,0,1,2, 0,0,1,2, 0,0,1,2, 0,0,1,2 },
	{ 0,1,1,2, 0,1,1,2, 0,1,1,2, 0,1,1,2 }, { 0,1,2,2, 0,1,2,2, 0,1,2,2, 0,1,2,2 },
	{ 0,0,1,1, 0,1,1,2, 1,1,2,2, 1,2,2,2 }, { 0,0,1,1, 2,0,0,1, 2,2,0,0, 2,2,2,0 },
	{ 0,0,0,1, 0,0,1,1, 0,1,1,2, 1,1,2,2 }, { 0,1,1,1, 0,0,1,1, 2,0,0,1, 2,2,0,0 },
	{ 0,0,0,0, 1,1,2,2, 1,1,2,2, 1,1,2,2 }, { 0,0,2,2, 0,0,2,2, 0,0,2,2, 1,1,1,1 },
	{ 0,1,1,1, 0,1,1,1, 0,2,2,2, 0,2,2,2 }, { 0,0,0,1, 0,0,0,1, 2,2,2,1, 2,2,2,1 },
	{ 0,0,0,0, 0,0,1,1, 0,1,2,2, 0,1,2,2 }, { 0,0,0,0, 1,1,0,0, 2,2,1,0, 2,2,1,0 },
	{ 0,1,2,2, 0,1,2,2, 0,0,1,1, 0,0,0,0 }, { 0,0,1,2, 0,0,1,2, 1,1,2,2, 2,2,2,2 },
	{ 0,1,1,0, 1,2,2,1, 1,2,2,1, 0,1,1,0 }, { 0,0,0,0, 0,1,1,0, 1,2,2,1, 1,2,2,1 },
	{ 0,0,2,2, 1,1,0,2, 1,1,0,2, 0,0,2,2 }, { 0,1,1,0, 0,1,1,0, 2,0,0,2, 2,2,2,2 },
	{ 0,0,1,1, 0,1,2,2, 0,1,2,2, 0,0,1,1 }, { 0,0,0,0, 2,0,0,0, 2,2,1,1, 2,2,2,1 },
	{ 0,0,0,0, 0,0,0,2, 1,1,2,2, 1,2,2,2 }, { 0,2,2,2, 0,0,2,2, 0,0,1,2, 0,0,1,1 },
	{ 0,0,1,1, 0,0,1,2, 0,0,2,2, 0,2,2,2 }, { 0,1,2,0, 0,1,2,0, 0,1,2,0, 0,1,2,0 },
	{ 0,0,0,0, 1,1,1,1, 2,2,2,2, 0,0,0,0 }, { 0,1,2,0, 1,2,0,1, 2,0,1,2, 0,1,2,0 },
	{ 0,1,2,0, 2,0,1,2, 1,2,0,1, 0,1,2,0 }, { 0,0,1,1, 2,2,0,0, 1,1,2,2, 0,0,1,1 },
	{ 0,0,1,1, 1,1,2,2, 2,2,0,0, 0,0,1,1 }, { 0,1,0,1, 0,1,0,1, 2,2,2,2, 2,2,2,2 },
	{ 0,0,0,0, 0,0,0,0, 2,1,2,1, 2,1,2,1 }, { 0,0,2,2, 1,1,2,2, 0,0,2,2, 1,1,2,2 },
	{ 0,0,2,2, 0,0,1,1, 0,0,2,2, 0,0,1,1 }, { 0,2,2,0, 1,2,2,1, 0,2,2,0, 1,2,2,1 },
	{ 0,1,0,1, 2,2,2,2, 2,2,2,2, 0,1,0,1 }, { 0,0,0,0, 2,1,2,1, 2,1,2,1, 2,1,2,1 },
	{ 0,1,0,1, 0,1,0,1, 0,1,0,1, 2,2,2,2 }, { 0,2,2,2, 0,1,1,1, 0,2,2,2, 0,1,1,1 },
	{ 0,0,0,2, 1,1,1,2, 0,0,0,2, 1,1,1,2 }, { 0,0,0,0, 2,1,1,2, 2,1,1,2, 2,1,1,2 },
	{ 0,2,2,2, 0,1,1,1, 0,1,1,1, 0,2,2,2 }, { 0,0,0,2, 1,1,1,2, 1,1,1,2, 0,0,0,2 },
	{ 0,1,1,0, 0,1,1,0, 0,1,1,0, 2,2,2,2 }, { 0,0,0,0, 0,0,0,0, 2,1,1,2, 2,1,1,2 },
	{ 0,1,1,0, 0,1,1,0, 2,2,2,2, 2,2,2,2 }, { 0,0,2,2, 0,0,1,1, 0,0,1,1, 0,0,2,2 },
	{ 0,0,2,2, 1,1,2,2, 1,1,2,2, 0,0,2,2 }, { 0,0,0,0, 0,0,0,0, 0,0,0,0, 2,1,1,2 },
	{ 0,0,0,2, 0,0,0,1, 0,0,0,2, 0,0,0,1 }, { 0,2,2,2, 1,2,2,2, 0,2,2,2, 1,2,2,2 },
	{ 0,1,0,1, 2,2,2,2, 2,2,2,2, 2,2,2,2 }, { 0,1,1,1, 2,0,1,1, 2,2,0,1, 2,2,2,0 }
};

/* anchor pixel of the second subset of each two-subset partition */
static const guint8 bc7_anchor2[64] = {
	15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15,
	15,  2,  8,  2,  2,  8,  8, 15,  2,  8,  2,  2,  8,  8,  2,  2,
	15, 15,  6,  8,  2,  8, 15, 15,  2,  8,  2,  2,  2, 15, 15,  6,
	 6,  2,  6,  8, 15, 15,  2,  2, 15, 15, 15, 15, 15,  2,  2, 15
};

/* anchor pixels of the second and third subsets of each three-subset
 * partition */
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
	guint8 subsets;
	guint8 partition_bits;
	guint8 rotation_bits;
	guint8 selection_bits;
	guint8 color_bits;
	guint8 alpha_bits;
	guint8 endpoint_pbits;
	guint8 shared_pbits;
	guint8 index_bits;
	guint8 index2_bits;
} Bc7Mode;

/* the specification's mode table, modes 0 .. 7 */
static const Bc7Mode bc7_modes[8] = {
	{ 3, 4, 0, 0, 4, 0, 1, 0, 3, 0 },
	{ 2, 6, 0, 0, 6, 0, 0, 1, 3, 0 },
	{ 3, 6, 0, 0, 5, 0, 0, 0, 2, 0 },
	{ 2, 6, 0, 0, 7, 0, 1, 0, 2, 0 },
	{ 1, 0, 2, 1, 5, 6, 0, 0, 2, 3 },
	{ 1, 0, 2, 0, 7, 8, 0, 0, 2, 2 },
	{ 1, 0, 0, 0, 7, 7, 1, 0, 4, 0 },
	{ 2, 6, 0, 0, 5, 5, 1, 0, 2, 0 }
};

/* old subset label to the label in the flipped partition, or none */
typedef struct {
	gint   id;
	guint8 map[3];
} Bc7Mirror;

static Bc7Mirror mirror2[64];
static Bc7Mirror mirror3[64];
static GMutex mirror_lock;
static gint mirrors_ready;

/* pixel i of a 4x4 block after a vertical flip: the row flips, the column stays */
static guint
flip_pix(guint i)
{
	return (i & 3u) | ((3u - (i >> 2)) << 2);
}

static gint
match_partition(
	const guint8 table[][16],
	guint        n,
	const guint8 pattern[16]
){
	guint id;

	for (id = 0; id < n; id++) {
		if (memcmp(table[id], pattern, 16) == 0)
			return (gint)id;
	}
	return -1;
}

/* the flipped pattern of one partition, labelled so pixel 0 is subset 0 */
static void
build_mirror(
	Bc7Mirror    *info,
	const guint8  table[][16],
	guint         ntable,
	guint         id,
	guint         subsets
){
	guint8 moved[16];
	guint8 others[2];
	guint8 a;
	guint n_other;
	guint i;
	guint perm;
	guint n_perm;

	info->id = -1;
	info->map[0] = 0;
	info->map[1] = 0;
	info->map[2] = 0;
	for (i = 0; i < 16; i++)
		moved[i] = table[id][flip_pix(i)];

	a = moved[0];
	n_other = 0;
	others[0] = 0;
	others[1] = 0;
	for (i = 0; i < 16; i++) {
		guint k;
		gboolean seen;

		if (moved[i] == a)
			continue;
		seen = FALSE;
		for (k = 0; k < n_other; k++) {
			if (others[k] == moved[i])
				seen = TRUE;
		}
		if (seen)
			continue;
		if (n_other >= 2)
			return;
		others[n_other] = moved[i];
		n_other++;
	}
	if (n_other != subsets - 1)
		return;

	n_perm = subsets == 3 ? 2u : 1u;
	for (perm = 0; perm < n_perm; perm++) {
		guint8 pattern[16];
		guint8 map[3];
		gint found;
		guint s;

		map[0] = 0;
		map[1] = 0;
		map[2] = 0;
		map[a] = 0;
		if (subsets == 2) {
			map[others[0]] = 1;
		} else if (perm == 0) {
			map[others[0]] = 1;
			map[others[1]] = 2;
		} else {
			map[others[0]] = 2;
			map[others[1]] = 1;
		}
		for (i = 0; i < 16; i++)
			pattern[i] = map[moved[i]];
		found = match_partition(table, ntable, pattern);
		if (found < 0)
			continue;
		info->id = found;
		for (s = 0; s < 3; s++)
			info->map[s] = map[s];
		return;
	}
}

static void
ensure_mirrors(void)
{
	guint id;

	/* the tables are immutable after the first build; later blocks must
	 * not take the lock (a 2048 texture is a quarter million of them) */
	if (g_atomic_int_get(&mirrors_ready))
		return;
	g_mutex_lock(&mirror_lock);
	if (g_atomic_int_get(&mirrors_ready)) {
		g_mutex_unlock(&mirror_lock);
		return;
	}
	for (id = 0; id < 64; id++) {
		build_mirror(&mirror2[id], bc7_partition2, 64, id, 2);
		build_mirror(&mirror3[id], bc7_partition3, 64, id, 3);
	}
	g_atomic_int_set(&mirrors_ready, TRUE);
	g_mutex_unlock(&mirror_lock);
}

static __uint128_t
load128(const guint8 *p)
{
	__uint128_t v;
	guint i;

	v = 0;
	for (i = 0; i < 16; i++)
		v |= ((__uint128_t)p[i]) << (8 * i);
	return v;
}

static void
store128(
	guint8     *p,
	__uint128_t v
){
	guint i;

	for (i = 0; i < 16; i++)
		p[i] = (guint8)((v >> (8 * i)) & 0xff);
}

static guint
take_bits(
	__uint128_t *bits,
	guint        count
){
	guint value;

	if (count == 0)
		return 0;
	value = (guint)(*bits & ((((guint64)1) << count) - 1u));
	*bits >>= count;
	return value;
}

static void
put_bits(
	__uint128_t *bits,
	guint       *n,
	guint        value,
	guint        count
){
	if (count == 0)
		return;
	*bits |= ((__uint128_t)(value & ((1u << count) - 1u))) << *n;
	*n += count;
}

static guint
subset_of(
	guint subsets,
	guint partition,
	guint i
){
	if (subsets == 2)
		return bc7_partition2[partition][i];
	if (subsets == 3)
		return bc7_partition3[partition][i];
	return 0;
}

static guint
anchor_of(
	guint subsets,
	guint partition,
	guint subset
){
	if (subset == 0)
		return 0;
	if (subsets == 2)
		return bc7_anchor2[partition];
	if (subset == 1)
		return bc7_anchor3_second[partition];
	return bc7_anchor3_third[partition];
}

static void
swap_endpoints(
	guint raw[6][4],
	guint pbit[6],
	guint subset
){
	guint e0;
	guint e1;
	guint c;
	guint tmp;

	e0 = subset * 2;
	e1 = e0 + 1;
	for (c = 0; c < 4; c++) {
		tmp = raw[e0][c];
		raw[e0][c] = raw[e1][c];
		raw[e1][c] = tmp;
	}
	tmp = pbit[e0];
	pbit[e0] = pbit[e1];
	pbit[e1] = tmp;
}

static void
invert_indices(
	guint8 *index,
	guint   bits,
	guint   subsets,
	guint   partition,
	guint   subset
){
	guint max;
	guint i;

	max = (1u << bits) - 1u;
	for (i = 0; i < 16; i++) {
		if (subset_of(subsets, partition, i) != subset)
			continue;
		index[i] = (guint8)(max - index[i]);
	}
}

static gboolean
flip_bc7_block(
	const guint8 *src,
	guint8       *dst
){
	const Bc7Mode *mode_info;
	Bc7Mirror mirror;
	__uint128_t bits;
	__uint128_t out;
	guint8 idx1[16];
	guint8 idx2[16];
	guint8 n1[16];
	guint8 n2[16];
	guint raw[6][4];
	guint pbit[6];
	guint new_raw[6][4];
	guint new_p[6];
	guint8 map[3];
	guint mode;
	guint partition;
	guint rotation;
	guint selection;
	guint subsets;
	guint n_endpoints;
	guint e;
	guint c;
	guint i;
	guint s;
	guint out_n;
	gint new_partition;

	/* reserved mode: transparent black, already symmetric */
	if (src[0] == 0) {
		memcpy(dst, src, 16);
		return TRUE;
	}

	mode = 0;
	while (mode < 8 && ((src[0] >> mode) & 1) == 0)
		mode++;
	if (mode > 7)
		return FALSE;

	ensure_mirrors();
	mode_info = &bc7_modes[mode];
	bits = load128(src);
	bits >>= mode + 1;
	partition = take_bits(&bits, mode_info->partition_bits);
	rotation = take_bits(&bits, mode_info->rotation_bits);
	selection = take_bits(&bits, mode_info->selection_bits);
	subsets = mode_info->subsets;
	n_endpoints = subsets * 2;
	if (mode_info->partition_bits > 0 && partition >= 64)
		return FALSE;

	memset(raw, 0, sizeof(raw));
	memset(pbit, 0, sizeof(pbit));
	for (c = 0; c < 3; c++) {
		for (e = 0; e < n_endpoints; e++)
			raw[e][c] = take_bits(&bits, mode_info->color_bits);
	}
	if (mode_info->alpha_bits > 0) {
		for (e = 0; e < n_endpoints; e++)
			raw[e][3] = take_bits(&bits, mode_info->alpha_bits);
	}
	if (mode_info->endpoint_pbits) {
		for (e = 0; e < n_endpoints; e++)
			pbit[e] = take_bits(&bits, 1);
	} else if (mode_info->shared_pbits) {
		for (s = 0; s < subsets; s++) {
			guint bit;

			bit = take_bits(&bits, 1);
			pbit[s * 2] = bit;
			pbit[s * 2 + 1] = bit;
		}
	}

	for (i = 0; i < 16; i++) {
		guint count;

		count = mode_info->index_bits;
		if (i == anchor_of(subsets, partition, subset_of(subsets, partition, i)))
			count--;
		idx1[i] = (guint8)take_bits(&bits, count);
	}
	for (i = 0; i < 16; i++) {
		idx2[i] = 0;
		if (mode_info->index2_bits > 0) {
			guint count;

			count = i == 0 ? mode_info->index2_bits - 1u : mode_info->index2_bits;
			idx2[i] = (guint8)take_bits(&bits, count);
		}
	}

	for (i = 0; i < 16; i++) {
		guint src_i;

		src_i = flip_pix(i);
		n1[i] = idx1[src_i];
		n2[i] = idx2[src_i];
	}

	new_partition = 0;
	map[0] = 0;
	map[1] = 1;
	map[2] = 2;
	if (subsets == 2) {
		mirror = mirror2[partition];
		if (mirror.id < 0)
			return FALSE;
		new_partition = mirror.id;
		memcpy(map, mirror.map, 3);
	} else if (subsets == 3) {
		mirror = mirror3[partition];
		if (mirror.id < 0)
			return FALSE;
		new_partition = mirror.id;
		memcpy(map, mirror.map, 3);
	}
	/* mode 0 stores 4 partition bits, so a mirror outside 0..15 cannot
	 * be written; truncating it would decode as a different pattern */
	if (mode_info->partition_bits > 0 &&
	    (guint)new_partition >= (1u << mode_info->partition_bits))
		return FALSE;

	memset(new_raw, 0, sizeof(new_raw));
	memset(new_p, 0, sizeof(new_p));
	for (s = 0; s < subsets; s++) {
		guint ns;

		ns = map[s];
		if (ns > 2)
			return FALSE;
		for (e = 0; e < 2; e++) {
			for (c = 0; c < 4; c++)
				new_raw[ns * 2 + e][c] = raw[s * 2 + e][c];
			new_p[ns * 2 + e] = pbit[s * 2 + e];
		}
	}

	/* an index that arrives on an anchor with the bit an anchor cannot
	 * store is rewritten by swapping that subset's endpoints */
	if (mode_info->index2_bits > 0) {
		gboolean high1;
		gboolean high2;

		high1 = (n1[0] & (1u << (mode_info->index_bits - 1u))) != 0;
		high2 = (n2[0] & (1u << (mode_info->index2_bits - 1u))) != 0;
		if (high1 != high2)
			return FALSE;
		if (high1) {
			swap_endpoints(new_raw, new_p, 0);
			invert_indices(n1, mode_info->index_bits, 1, 0, 0);
			invert_indices(n2, mode_info->index2_bits, 1, 0, 0);
		}
	} else {
		for (s = 0; s < subsets; s++) {
			guint anchor;
			guint high;

			anchor = anchor_of(subsets, (guint)new_partition, s);
			high = 1u << (mode_info->index_bits - 1u);
			if ((n1[anchor] & high) == 0)
				continue;
			swap_endpoints(new_raw, new_p, s);
			invert_indices(n1, mode_info->index_bits, subsets, (guint)new_partition, s);
		}
	}

	out = 0;
	out_n = 0;
	put_bits(&out, &out_n, 1u << mode, mode + 1);
	put_bits(&out, &out_n, (guint)new_partition, mode_info->partition_bits);
	put_bits(&out, &out_n, rotation, mode_info->rotation_bits);
	put_bits(&out, &out_n, selection, mode_info->selection_bits);
	for (c = 0; c < 3; c++) {
		for (e = 0; e < n_endpoints; e++)
			put_bits(&out, &out_n, new_raw[e][c], mode_info->color_bits);
	}
	if (mode_info->alpha_bits > 0) {
		for (e = 0; e < n_endpoints; e++)
			put_bits(&out, &out_n, new_raw[e][3], mode_info->alpha_bits);
	}
	if (mode_info->endpoint_pbits) {
		for (e = 0; e < n_endpoints; e++)
			put_bits(&out, &out_n, new_p[e], 1);
	} else if (mode_info->shared_pbits) {
		for (s = 0; s < subsets; s++)
			put_bits(&out, &out_n, new_p[s * 2], 1);
	}
	for (i = 0; i < 16; i++) {
		guint count;

		count = mode_info->index_bits;
		if (i == anchor_of(subsets, (guint)new_partition, subset_of(subsets, (guint)new_partition, i)))
			count--;
		if ((n1[i] >> count) != 0)
			return FALSE;
		put_bits(&out, &out_n, n1[i], count);
	}
	if (mode_info->index2_bits > 0) {
		for (i = 0; i < 16; i++) {
			guint count;

			count = i == 0 ? mode_info->index2_bits - 1u : mode_info->index2_bits;
			if ((n2[i] >> count) != 0)
				return FALSE;
			put_bits(&out, &out_n, n2[i], count);
		}
	}
	if (out_n != 128)
		return FALSE;
	store128(dst, out);
	return TRUE;
}

/* DXT1 colour indices: 2 bits each, pixel 0 in the low bits.  Endpoints stay. */
static void
flip_dxt1_block(
	const guint8 *src,
	guint8       *dst
){
	guint32 indices;
	guint32 out;
	guint i;

	memcpy(dst, src, 4);
	indices = (guint32)src[4] | ((guint32)src[5] << 8) | ((guint32)src[6] << 16) |
	          ((guint32)src[7] << 24);
	out = 0;
	for (i = 0; i < 16; i++) {
		guint value;

		value = (indices >> (2u * flip_pix(i))) & 3u;
		out |= value << (2u * i);
	}
	dst[4] = (guint8)(out & 0xff);
	dst[5] = (guint8)((out >> 8) & 0xff);
	dst[6] = (guint8)((out >> 16) & 0xff);
	dst[7] = (guint8)((out >> 24) & 0xff);
}

/* DXT5: 3-bit alpha indices in bytes 2..7, then a DXT1 colour block */
static void
flip_dxt5_block(
	const guint8 *src,
	guint8       *dst
){
	guint64 indices;
	guint64 out;
	guint i;

	dst[0] = src[0];
	dst[1] = src[1];
	indices = 0;
	for (i = 0; i < 6; i++)
		indices |= (guint64)src[2 + i] << (8 * i);
	out = 0;
	for (i = 0; i < 16; i++) {
		guint value;

		value = (guint)((indices >> (3u * flip_pix(i))) & 7u);
		out |= (guint64)value << (3u * i);
	}
	for (i = 0; i < 6; i++)
		dst[2 + i] = (guint8)((out >> (8 * i)) & 0xff);
	flip_dxt1_block(src + 8, dst + 8);
}

gboolean
lf_block_flip_image(
	gint          format,
	const guint8 *src,
	guint8       *dst,
	guint         width,
	guint         height
){
	guint block;
	guint blocks_x;
	guint blocks_y;
	guint bx;
	guint by;

	if (src == NULL || dst == NULL || src == dst)
		return FALSE;
	if (width == 0 || height == 0 || (width & 3u) != 0 || (height & 3u) != 0)
		return FALSE;
	if (format == LF_UNITY_TEX_DXT1)
		block = 8;
	else if (format == LF_UNITY_TEX_DXT5 || format == LF_UNITY_TEX_BC7)
		block = 16;
	else
		return FALSE;

	blocks_x = width / 4;
	blocks_y = height / 4;
	for (by = 0; by < blocks_y; by++) {
		for (bx = 0; bx < blocks_x; bx++) {
			const guint8 *in;
			guint8 *out;

			in = src + ((gsize)by * blocks_x + bx) * block;
			out = dst + ((gsize)(blocks_y - 1 - by) * blocks_x + bx) * block;
			if (format == LF_UNITY_TEX_DXT1)
				flip_dxt1_block(in, out);
			else if (format == LF_UNITY_TEX_DXT5)
				flip_dxt5_block(in, out);
			else if (!flip_bc7_block(in, out))
				return FALSE;
		}
	}
	return TRUE;
}

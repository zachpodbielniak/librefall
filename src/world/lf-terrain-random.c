/*
 * lf-terrain-random.c - deterministic generators for terrain
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Stand-ins for the Unity facilities Daggerfall Unity's terrain code
 * uses; see lf-terrain-random-private.h for what is exact and what is
 * not.  The gradient noise is Ken Perlin's improved noise (2002)
 * evaluated in the z = 0 plane with his reference permutation.
 */

#include "librefall.h"
#include "world/lf-terrain-random-private.h"

#include <math.h>

/* --- Unity.Mathematics.Random --- */

/* Thomas Wang's 32-bit integer hash, as Unity.Mathematics uses it */
static guint32
wang_hash(guint32 n)
{
	n = (n ^ 61u) ^ (n >> 16);
	n *= 9u;
	n = n ^ (n >> 4);
	n *= 0x27d4eb2du;
	n = n ^ (n >> 15);
	return n;
}

/* Marsaglia xorshift32; returns the state before the step */
static guint32
math_random_next_state(LfMathRandom *self)
{
	guint32 t;

	t = self->state;
	self->state ^= self->state << 13;
	self->state ^= self->state >> 17;
	self->state ^= self->state << 5;
	return t;
}

/*
 * lf_math_random_init_from_index:
 * The +62 offset makes index 0xffffffff (not 61) hash to zero, which
 * Unity.Mathematics rejects; terrain indices never get there.
 */
void
lf_math_random_init_from_index(
	LfMathRandom *self,
	guint32       index
){
	g_return_if_fail(self != NULL);

	self->state = wang_hash(index + 62u);
	(void)math_random_next_state(self);
}

/*
 * lf_math_random_next_float_range:
 * The mantissa trick: 0x3f800000 | (bits >> 9) is a float in [1, 2).
 */
gfloat
lf_math_random_next_float_range(
	LfMathRandom *self,
	gfloat        min,
	gfloat        max
){
	union {
		guint32 u;
		gfloat  f;
	} bits;
	gfloat unit;

	g_return_val_if_fail(self != NULL, min);

	bits.u = 0x3f800000u | (math_random_next_state(self) >> 9);
	unit = bits.f - 1.0f;
	return unit * (max - min) + min;
}

/* --- UnityEngine.Random (xorshift128) --- */

void
lf_unity_random_init(
	LfUnityRandom *self,
	guint32        seed
){
	g_return_if_fail(self != NULL);

	self->s[0] = seed;
	self->s[1] = self->s[0] * 1812433253u + 1u;
	self->s[2] = self->s[1] * 1812433253u + 1u;
	self->s[3] = self->s[2] * 1812433253u + 1u;
}

guint32
lf_unity_random_next(LfUnityRandom *self)
{
	guint32 t;

	g_return_val_if_fail(self != NULL, 0);

	t = self->s[0] ^ (self->s[0] << 11);
	self->s[0] = self->s[1];
	self->s[1] = self->s[2];
	self->s[2] = self->s[3];
	self->s[3] = self->s[3] ^ (self->s[3] >> 19) ^ t ^ (t >> 8);
	return self->s[3];
}

gfloat
lf_unity_random_range_float(
	LfUnityRandom *self,
	gfloat         min,
	gfloat         max
){
	gfloat value;

	value = (gfloat)(lf_unity_random_next(self) & 0x7fffffu) / 8388607.0f;
	return min + (max - min) * value;
}

gint
lf_unity_random_range_int(
	LfUnityRandom *self,
	gint           min,
	gint           max
){
	guint32 raw;

	raw = lf_unity_random_next(self);
	if (max <= min)
		return min;
	return min + (gint)(raw % (guint32)(max - min));
}

/* --- gradient noise --- */

/* Ken Perlin's reference permutation (Improving Noise, 2002) */
static const guint8 perlin_permutation[256] = {
	151, 160, 137,  91,  90,  15, 131,  13, 201,  95,  96,  53, 194, 233,   7, 225,
	140,  36, 103,  30,  69, 142,   8,  99,  37, 240,  21,  10,  23, 190,   6, 148,
	247, 120, 234,  75,   0,  26, 197,  62,  94, 252, 219, 203, 117,  35,  11,  32,
	 57, 177,  33,  88, 237, 149,  56,  87, 174,  20, 125, 136, 171, 168,  68, 175,
	 74, 165,  71, 134, 139,  48,  27, 166,  77, 146, 158, 231,  83, 111, 229, 122,
	 60, 211, 133, 230, 220, 105,  92,  41,  55,  46, 245,  40, 244, 102, 143,  54,
	 65,  25,  63, 161,   1, 216,  80,  73, 209,  76, 132, 187, 208,  89,  18, 169,
	200, 196, 135, 130, 116, 188, 159,  86, 164, 100, 109, 198, 173, 186,   3,  64,
	 52, 217, 226, 250, 124, 123,   5, 202,  38, 147, 118, 126, 255,  82,  85, 212,
	207, 206,  59, 227,  47,  16,  58,  17, 182, 189,  28,  42, 223, 183, 170, 213,
	119, 248, 152,   2,  44, 154, 163,  70, 221, 153, 101, 155, 167,  43, 172,   9,
	129,  22,  39, 253,  19,  98, 108, 110,  79, 113, 224, 232, 178, 185, 112, 104,
	218, 246,  97, 228, 251,  34, 242, 193, 238, 210, 144,  12, 191, 179, 162, 241,
	 81,  51, 145, 235, 249,  14, 239, 107,  49, 192, 214,  31, 181, 199, 106, 157,
	184,  84, 204, 176, 115, 121,  50,  45, 127,   4, 150, 254, 138, 236, 205,  93,
	222, 114,  67,  29,  24,  72, 243, 141, 128, 195,  78,  66, 215,  61, 156, 180
};

static gdouble
fade(gdouble t)
{
	return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}

static gdouble
lerp_d(
	gdouble t,
	gdouble a,
	gdouble b
){
	return a + t * (b - a);
}

/* improved noise gradient selection with z = 0 */
static gdouble
grad(
	guint   hash,
	gdouble x,
	gdouble y
){
	guint h;
	gdouble u;
	gdouble v;

	h = hash & 15u;
	u = h < 8u ? x : y;
	if (h < 4u)
		v = y;
	else if (h == 12u || h == 14u)
		v = x;
	else
		v = 0.0;
	return ((h & 1u) == 0u ? u : -u) + ((h & 2u) == 0u ? v : -v);
}

static guint
perm(gint i)
{
	return perlin_permutation[(guint)i & 255u];
}

/*
 * lf_terrain_perlin_noise:
 * Noise at integer lattice points is 0, giving 0.5 there; the result
 * lies within about [0, 1] like Unity's.  Computed in double so very
 * large coordinates keep their fractional part.
 */
gfloat
lf_terrain_perlin_noise(
	gfloat x,
	gfloat y
){
	gdouble fx;
	gdouble fy;
	gdouble xf;
	gdouble yf;
	gdouble u;
	gdouble v;
	gint xi;
	gint yi;
	guint aa;
	guint ab;
	guint ba;
	guint bb;
	gdouble n;

	fx = floor((gdouble)x);
	fy = floor((gdouble)y);
	xi = (gint)((gint64)fx & 255);
	yi = (gint)((gint64)fy & 255);
	xf = (gdouble)x - fx;
	yf = (gdouble)y - fy;
	u = fade(xf);
	v = fade(yf);

	aa = perm((gint)perm(xi) + yi);
	ab = perm((gint)perm(xi) + yi + 1);
	ba = perm((gint)perm(xi + 1) + yi);
	bb = perm((gint)perm(xi + 1) + yi + 1);

	n = lerp_d(v,
	           lerp_d(u, grad(aa, xf, yf), grad(ba, xf - 1.0, yf)),
	           lerp_d(u, grad(ab, xf, yf - 1.0), grad(bb, xf - 1.0, yf - 1.0)));
	return (gfloat)((n + 1.0) * 0.5);
}

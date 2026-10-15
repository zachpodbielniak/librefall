/*
 * lf-random.c - seeded random source for gameplay rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.2 (rules).  Two streams:
 *
 * - gameplay: xoroshiro128** 1.0 (David Blackman and Sebastiano Vigna,
 *   public domain reference algorithm, re-implemented here), seeded
 *   through SplitMix64 so every 64-bit seed (0 included) gives a valid,
 *   well-mixed state;
 * - classic: the C library LCG Daggerfall used, ported from Daggerfall
 *   Unity's API/DFRandom.cs (Copyright (c) 2009-2023 Daggerfall Workshop,
 *   MIT License).  DFRandom keeps `next` in a 64-bit ulong, but the
 *   result only depends on bits 16..30 and the multiplication carries
 *   upwards only, so the low 32 bits stored here reproduce it exactly.
 *
 * Range semantics follow Unity's Random.Range and DFU's Dice100
 * (Game/Utility/Dice100.cs, MIT).  See docs/rules/random.org.
 */

#include "librefall.h"

struct _LfRandom {
	GObject  parent_instance;

	guint64  seed;
	guint64  state[2];     /* xoroshiro128** state, never both zero */
	guint32  classic;      /* DFRandom `next`, low 32 bits */
};

G_DEFINE_FINAL_TYPE(LfRandom, lf_random, G_TYPE_OBJECT)

/* the classic LCG constants (DFRandom.rand) */
#define CLASSIC_MULTIPLIER (1103515245u)
#define CLASSIC_INCREMENT  (12345u)

static void
lf_random_class_init(LfRandomClass *klass)
{
	(void)klass;
}

static void
lf_random_init(LfRandom *self)
{
	self->classic = 1;
	self->state[0] = 1;
	self->state[1] = 0;
}

/* rotate left, the xoroshiro building block */
static inline guint64
rotl64(
	guint64 x,
	gint    k
){
	return (x << k) | (x >> (64 - k));
}

/*
 * splitmix64: advances @x and returns the next mixed value.  Used only
 * to expand a seed into the generator state, as the xoroshiro authors
 * recommend.
 */
static guint64
splitmix64(guint64 *x)
{
	guint64 z;

	*x += G_GUINT64_CONSTANT(0x9E3779B97F4A7C15);
	z = *x;
	z = (z ^ (z >> 30)) * G_GUINT64_CONSTANT(0xBF58476D1CE4E5B9);
	z = (z ^ (z >> 27)) * G_GUINT64_CONSTANT(0x94D049BB133111EB);
	return z ^ (z >> 31);
}

/* xoroshiro128** 1.0: one 64-bit output, advances the state */
static guint64
next_u64(LfRandom *self)
{
	guint64 s0;
	guint64 s1;
	guint64 result;

	s0 = self->state[0];
	s1 = self->state[1];
	result = rotl64(s0 * 5, 7) * 9;

	s1 ^= s0;
	self->state[0] = rotl64(s0, 24) ^ s1 ^ (s1 << 16);
	self->state[1] = rotl64(s1, 37);
	return result;
}

/*
 * uniform in [0, @range) without modulo bias: values below
 * 2^32 mod @range are rejected (Lemire's threshold), so every result
 * has the same probability.  @range must be at least 1.
 */
static guint32
uniform_below(
	LfRandom *self,
	guint32   range
){
	guint32 threshold;
	guint32 value;

	threshold = (guint32)(-range) % range;
	do {
		value = (guint32)(next_u64(self) >> 32);
	} while (value < threshold);
	return value % range;
}

LfRandom *
lf_random_new(guint64 seed)
{
	LfRandom *self;

	self = (LfRandom *)g_object_new(LF_TYPE_RANDOM, NULL);
	lf_random_reseed(self, seed);
	return self;
}

guint64
lf_random_get_seed(LfRandom *self)
{
	g_return_val_if_fail(LF_IS_RANDOM(self), 0);

	return self->seed;
}

/*
 * Expands @seed with SplitMix64 into the two state words.  SplitMix64
 * is a bijection on its counter, so two consecutive outputs are never
 * both zero for a single seed; the guard below documents the invariant
 * xoroshiro needs anyway.
 */
void
lf_random_reseed(
	LfRandom *self,
	guint64   seed
){
	guint64 x;

	g_return_if_fail(LF_IS_RANDOM(self));

	self->seed = seed;
	x = seed;
	self->state[0] = splitmix64(&x);
	self->state[1] = splitmix64(&x);
	if (self->state[0] == 0 && self->state[1] == 0)
		self->state[0] = 1;
}

/* the high half of the 64-bit output: the better-mixed bits */
guint32
lf_random_next_u32(LfRandom *self)
{
	g_return_val_if_fail(LF_IS_RANDOM(self), 0);

	return (guint32)(next_u64(self) >> 32);
}

/*
 * Unity Random.Range(int, int): [min, max).  The width is computed in
 * 64 bits so ranges like [G_MININT, G_MAXINT) do not overflow.
 */
gint
lf_random_range(
	LfRandom *self,
	gint      min,
	gint      max
){
	gint64 width;

	g_return_val_if_fail(LF_IS_RANDOM(self), min);

	if (max <= min)
		return min;
	width = (gint64)max - (gint64)min;
	return (gint)((gint64)min + (gint64)uniform_below(self, (guint32)width));
}

/* [min, max]; the full 32-bit span draws one raw word */
gint
lf_random_range_inclusive(
	LfRandom *self,
	gint      min,
	gint      max
){
	gint64 width;

	g_return_val_if_fail(LF_IS_RANDOM(self), min);

	if (max < min)
		return min;
	width = (gint64)max - (gint64)min + 1;
	if (width > (gint64)G_MAXUINT32)
		return (gint)((gint64)min + (gint64)lf_random_next_u32(self));
	return (gint)((gint64)min + (gint64)uniform_below(self, (guint32)width));
}

/* 53 random bits scaled into [0, 1) */
gdouble
lf_random_double(LfRandom *self)
{
	g_return_val_if_fail(LF_IS_RANDOM(self), 0.0);

	return (gdouble)(next_u64(self) >> 11) * (1.0 / 9007199254740992.0);
}

/*
 * Unity Random.Range(float, float): both ends included, so the 32-bit
 * draw is divided by 2^32 - 1 (0 and the maximum are both reachable).
 */
gfloat
lf_random_float_range(
	LfRandom *self,
	gfloat    min,
	gfloat    max
){
	gdouble t;

	g_return_val_if_fail(LF_IS_RANDOM(self), min);

	t = (gdouble)lf_random_next_u32(self) / 4294967295.0;
	return (gfloat)((gdouble)min + ((gdouble)max - (gdouble)min) * t);
}

/* Dice100.Roll(): Random.Range(1, 101) */
gint
lf_random_dice100(LfRandom *self)
{
	g_return_val_if_fail(LF_IS_RANDOM(self), 1);

	return lf_random_range(self, 1, 101);
}

/* Dice100.SuccessRoll(): Random.Range(0, 100) < chance */
gboolean
lf_random_success_roll(
	LfRandom *self,
	gint      chance
){
	g_return_val_if_fail(LF_IS_RANDOM(self), FALSE);

	return lf_random_range(self, 0, 100) < chance;
}

/* (ttu): the two xoroshiro words, then the classic `next` */
GVariant *
lf_random_get_state(LfRandom *self)
{
	g_return_val_if_fail(LF_IS_RANDOM(self), NULL);

	return g_variant_ref_sink(g_variant_new("(ttu)",
	                                        self->state[0],
	                                        self->state[1],
	                                        self->classic));
}

/*
 * Validates the type and the xoroshiro invariant (a zero state would
 * output zeros forever) before changing anything.
 */
gboolean
lf_random_set_state(
	LfRandom  *self,
	GVariant  *state,
	GError   **error
){
	guint64 s0;
	guint64 s1;
	guint32 classic;

	g_return_val_if_fail(LF_IS_RANDOM(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (state == NULL || !g_variant_is_of_type(state, G_VARIANT_TYPE("(ttu)"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "random state must be of type (ttu), got %s",
		            state != NULL ? g_variant_get_type_string(state) : "nothing");
		return FALSE;
	}
	g_variant_get(state, "(ttu)", &s0, &s1, &classic);
	if (s0 == 0 && s1 == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "random state: the generator words are both zero");
		return FALSE;
	}
	self->state[0] = s0;
	self->state[1] = s1;
	self->classic = classic;
	return TRUE;
}

/* DFRandom.srand(uint) */
void
lf_random_classic_seed(
	LfRandom *self,
	guint32   seed
){
	g_return_if_fail(LF_IS_RANDOM(self));

	self->classic = seed;
}

/* DFRandom.rand(): next = next * 1103515245 + 12345; (next >> 16) & 0x7FFF */
guint
lf_random_classic_rand(LfRandom *self)
{
	g_return_val_if_fail(LF_IS_RANDOM(self), 0);

	self->classic = self->classic * CLASSIC_MULTIPLIER + CLASSIC_INCREMENT;
	return (guint)((self->classic >> 16) & 0x7FFFu);
}

/* DFRandom.random_range(min, max): rand() % (max - min) + min, biased */
gint
lf_random_classic_range(
	LfRandom *self,
	gint      min,
	gint      max
){
	gint64 width;

	g_return_val_if_fail(LF_IS_RANDOM(self), min);

	if (max <= min)
		return min;
	width = (gint64)max - (gint64)min;
	return (gint)((gint64)lf_random_classic_rand(self) % width + (gint64)min);
}

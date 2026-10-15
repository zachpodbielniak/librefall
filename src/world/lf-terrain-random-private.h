/*
 * lf-terrain-random-private.h - deterministic generators for terrain
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity's terrain code leans on three Unity facilities that
 * are not part of DFU itself:
 *
 *  - UnityEngine.Mathf.PerlinNoise (closed source): replaced by classic
 *    improved gradient noise remapped to roughly 0..1, see
 *    lf_terrain_perlin_noise() in lf-terrain-sampler.h.
 *  - Unity.Mathematics.Random: a xorshift32 generator seeded through a
 *    Wang hash; its algorithm is documented and reimplemented here.
 *  - UnityEngine.Random (closed source): reimplemented as the publicly
 *    documented xorshift128 with Unity's seeding.  Sequences are
 *    deterministic but not guaranteed identical to Unity's.
 *
 * Not installed and not scanned for introspection.
 */

#ifndef LF_TERRAIN_RANDOM_PRIVATE_H
#define LF_TERRAIN_RANDOM_PRIVATE_H

#include <glib.h>

G_BEGIN_DECLS

/*
 * LfMathRandom:
 * Unity.Mathematics.Random: a single 32-bit xorshift state.
 */
typedef struct {
	guint32 state;
} LfMathRandom;

/*
 * lf_math_random_init_from_index:
 * Random.CreateFromIndex(index): seeds with WangHash(index + 62) and
 * advances the state once, as the Unity.Mathematics constructor does.
 */
void
lf_math_random_init_from_index(
	LfMathRandom *self,
	guint32       index
);

/*
 * lf_math_random_next_float_range:
 * Random.NextFloat(min, max): NextFloat() * (max - min) + min where
 * NextFloat() builds a float in [1, 2) from the top 23 state bits and
 * subtracts 1.
 */
gfloat
lf_math_random_next_float_range(
	LfMathRandom *self,
	gfloat        min,
	gfloat        max
);

/*
 * LfUnityRandom:
 * UnityEngine.Random's xorshift128 state.
 */
typedef struct {
	guint32 s[4];
} LfUnityRandom;

/*
 * lf_unity_random_init:
 * Random.InitState(seed): s0 = seed, s(n+1) = s(n) * 1812433253 + 1.
 */
void
lf_unity_random_init(
	LfUnityRandom *self,
	guint32        seed
);

/* the next raw 32-bit value */
guint32
lf_unity_random_next(LfUnityRandom *self);

/*
 * lf_unity_random_range_float:
 * Random.Range(min, max) for floats: min + (max - min) * value with
 * value = (next & 0x7fffff) / 8388607, inclusive of both ends.
 */
gfloat
lf_unity_random_range_float(
	LfUnityRandom *self,
	gfloat         min,
	gfloat         max
);

/*
 * lf_unity_random_range_int:
 * Random.Range(min, max) for integers, max exclusive: min + next %
 * (max - min); returns min (still consuming a value) when max <= min.
 */
gint
lf_unity_random_range_int(
	LfUnityRandom *self,
	gint           min,
	gint           max
);

G_END_DECLS

#endif /* LF_TERRAIN_RANDOM_PRIVATE_H */

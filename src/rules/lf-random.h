/*
 * lf-random.h - seeded random source for gameplay rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0), implemented by U3.2 (rules).  The classic stream
 * reproduces Daggerfall Unity's DFRandom (MIT), itself the classic C
 * library generator Daggerfall used; see docs/rules/random.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_RANDOM_H
#define LF_RANDOM_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

#define LF_TYPE_RANDOM (lf_random_get_type())

G_DECLARE_FINAL_TYPE(LfRandom, lf_random, LF, RANDOM, GObject)

/**
 * LfRandom:
 *
 * The random source every gameplay rule draws from (combat rolls, loot,
 * enemy health, AI decisions).  It has two independent streams:
 *
 * - the gameplay stream: xoroshiro128** 1.0 seeded through SplitMix64
 *   (its output is pinned by tests/test-rules.c) so a run with
 *   `debug.seed` is reproducible on every machine and its state fits in
 *   a save game;
 * - the classic stream: `next = next * 1103515245 + 12345`, result
 *   `(next >> 16) & 0x7FFF` (DFU `DFRandom.rand()`), for places where
 *   Daggerfall derived content from a seed (building names, random
 *   dungeon contents seeded by location) and the result must match
 *   classic.
 *
 * Ranges follow Unity's `Random.Range`: integer ranges exclude the
 * maximum, float ranges include it.  The session owns one, seeded from
 * `debug.seed` (lf_session_get_random()).
 */

/**
 * lf_random_new:
 * @seed: the gameplay stream's seed; 0 is valid
 *
 * The classic stream starts at seed 1, as DFRandom does.
 *
 * Returns: (transfer full): a new random source
 */
LfRandom *
lf_random_new(guint64 seed);

/**
 * lf_random_get_seed:
 * @self: an #LfRandom
 *
 * Returns: the seed given to lf_random_new() or lf_random_reseed()
 */
guint64
lf_random_get_seed(LfRandom *self);

/**
 * lf_random_reseed:
 * @self: an #LfRandom
 * @seed: a new gameplay seed
 *
 * Restarts the gameplay stream; the classic stream is untouched.
 */
void
lf_random_reseed(
	LfRandom *self,
	guint64   seed
);

/**
 * lf_random_next_u32:
 * @self: an #LfRandom
 *
 * Returns: the next 32 random bits of the gameplay stream (the high
 *   half of one xoroshiro128** output)
 */
guint32
lf_random_next_u32(LfRandom *self);

/**
 * lf_random_range:
 * @self: an #LfRandom
 * @min: inclusive minimum
 * @max: exclusive maximum
 *
 * Unity's `Random.Range(int, int)`: uniform in [@min, @max), without
 * modulo bias; @min when @max <= @min.
 *
 * Returns: the number
 */
gint
lf_random_range(
	LfRandom *self,
	gint      min,
	gint      max
);

/**
 * lf_random_range_inclusive:
 * @self: an #LfRandom
 * @min: inclusive minimum
 * @max: inclusive maximum
 *
 * Without modulo bias, like lf_random_range().
 *
 * Returns: uniform in [@min, @max]; @min when @max < @min
 */
gint
lf_random_range_inclusive(
	LfRandom *self,
	gint      min,
	gint      max
);

/**
 * lf_random_double:
 * @self: an #LfRandom
 *
 * Returns: uniform in [0, 1), 53 random bits
 */
gdouble
lf_random_double(LfRandom *self);

/**
 * lf_random_float_range:
 * @self: an #LfRandom
 * @min: minimum
 * @max: maximum
 *
 * Unity's `Random.Range(float, float)`.
 *
 * Returns: uniform in [@min, @max]
 */
gfloat
lf_random_float_range(
	LfRandom *self,
	gfloat    min,
	gfloat    max
);

/**
 * lf_random_dice100:
 * @self: an #LfRandom
 *
 * Daggerfall Unity's `Dice100.Roll()`.
 *
 * Returns: uniform in [1, 100]
 */
gint
lf_random_dice100(LfRandom *self);

/**
 * lf_random_success_roll:
 * @self: an #LfRandom
 * @chance: success chance in percent
 *
 * Daggerfall Unity's `Dice100.SuccessRoll(chance)`: a d100 roll at or
 * below @chance.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_random_success_roll(
	LfRandom *self,
	gint      chance
);

/**
 * lf_random_get_state:
 * @self: an #LfRandom
 *
 * The complete state of both streams, for save games.
 *
 * Returns: (transfer full): the state as a #GVariant of type `(ttu)`:
 *   the two xoroshiro128** state words and the classic `next` (its low
 *   32 bits, all DFRandom's output depends on); readers check the type
 */
GVariant *
lf_random_get_state(LfRandom *self);

/**
 * lf_random_set_state:
 * @self: an #LfRandom
 * @state: a state from lf_random_get_state()
 * @error: return location for a #GError
 *
 * The seed reported by lf_random_get_seed() does not change.
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA for a state of the
 *   wrong type or with both generator words zero (nothing changes)
 */
gboolean
lf_random_set_state(
	LfRandom  *self,
	GVariant  *state,
	GError   **error
);

/**
 * lf_random_classic_seed:
 * @self: an #LfRandom
 * @seed: a classic seed
 *
 * DFU `DFRandom.srand(seed)`.
 */
void
lf_random_classic_seed(
	LfRandom *self,
	guint32   seed
);

/**
 * lf_random_classic_rand:
 * @self: an #LfRandom
 *
 * DFU `DFRandom.rand()`.
 *
 * Returns: the next classic value, 0 .. 0x7FFF
 */
guint
lf_random_classic_rand(LfRandom *self);

/**
 * lf_random_classic_range:
 * @self: an #LfRandom
 * @min: inclusive minimum
 * @max: exclusive maximum
 *
 * DFU `DFRandom.random_range(min, max)` (with its modulo bias).
 *
 * Returns: the number; @min when @max <= @min
 */
gint
lf_random_classic_range(
	LfRandom *self,
	gint      min,
	gint      max
);

G_END_DECLS

#endif /* LF_RANDOM_H */

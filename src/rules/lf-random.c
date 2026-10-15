/*
 * lf-random.c - seeded random source for gameplay rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.2's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

struct _LfRandom {
	GObject  parent_instance;

	guint64  seed;
	guint64  state[2];     /* gameplay stream (U3.2 picks the generator) */
	guint64  classic;      /* DFRandom `next` */
};

G_DEFINE_FINAL_TYPE(LfRandom, lf_random, G_TYPE_OBJECT)

static void
lf_random_class_init(LfRandomClass *klass)
{
	(void)klass;
}

static void
lf_random_init(LfRandom *self)
{
	self->classic = 1;
}

/*
 * lf_random_new:
 * Implemented by the contract (the session creates one); the stream
 * itself is U3.2's.
 */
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

/* records the seed; U3.2 derives the generator state from it */
void
lf_random_reseed(
	LfRandom *self,
	guint64   seed
){
	g_return_if_fail(LF_IS_RANDOM(self));

	self->seed = seed;
	self->state[0] = seed;
	self->state[1] = 0;
}

/* M3 contract stub: U3.2 implements it */
guint32
lf_random_next_u32(LfRandom *self)
{
	g_return_val_if_fail(LF_IS_RANDOM(self), 0);
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_random_range(
	LfRandom *self,
	gint      min,
	gint      max
){
	g_return_val_if_fail(LF_IS_RANDOM(self), min);
	(void)min;
	(void)max;
	return min;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_random_range_inclusive(
	LfRandom *self,
	gint      min,
	gint      max
){
	g_return_val_if_fail(LF_IS_RANDOM(self), min);
	(void)min;
	(void)max;
	return min;
}

/* M3 contract stub: U3.2 implements it */
gdouble
lf_random_double(LfRandom *self)
{
	g_return_val_if_fail(LF_IS_RANDOM(self), 0.0);
	return 0.0;
}

/* M3 contract stub: U3.2 implements it */
gfloat
lf_random_float_range(
	LfRandom *self,
	gfloat    min,
	gfloat    max
){
	g_return_val_if_fail(LF_IS_RANDOM(self), min);
	(void)min;
	(void)max;
	return min;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_random_dice100(LfRandom *self)
{
	g_return_val_if_fail(LF_IS_RANDOM(self), 1);
	return 1;
}

/* M3 contract stub: U3.2 implements it */
gboolean
lf_random_success_roll(
	LfRandom *self,
	gint      chance
){
	g_return_val_if_fail(LF_IS_RANDOM(self), FALSE);
	(void)chance;
	return FALSE;
}

/* M3 contract stub: U3.2 implements it */
GVariant *
lf_random_get_state(LfRandom *self)
{
	g_return_val_if_fail(LF_IS_RANDOM(self), NULL);
	return NULL;
}

/* M3 contract stub: U3.2 implements it */
gboolean
lf_random_set_state(
	LfRandom  *self,
	GVariant  *state,
	GError   **error
){
	g_return_val_if_fail(LF_IS_RANDOM(self), FALSE);
	(void)state;
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_random_set_state is not implemented yet (M3 unit U3.2)");
	return FALSE;
}

/* M3 contract stub: U3.2 implements it */
void
lf_random_classic_seed(
	LfRandom *self,
	guint32   seed
){
	g_return_if_fail(LF_IS_RANDOM(self));
	(void)seed;
}

/* M3 contract stub: U3.2 implements it */
guint
lf_random_classic_rand(LfRandom *self)
{
	g_return_val_if_fail(LF_IS_RANDOM(self), 0);
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_random_classic_range(
	LfRandom *self,
	gint      min,
	gint      max
){
	g_return_val_if_fail(LF_IS_RANDOM(self), min);
	(void)min;
	(void)max;
	return min;
}

/*
 * lf-hit-numbers.c - floating damage numbers and the damage flash
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  The numbers are an LrgFloatingText queue (kind 1 marks
 * a fatal hit); the flash is a strength that decays linearly over
 * LF_HIT_NUMBERS_FLASH_SECONDS.
 */

#include "librefall.h"

#include <libregnum.h>
#include <math.h>

#define KIND_HIT   (0)
#define KIND_FATAL (1)
#define KIND_MISS  (2)
#define KIND_HEAL  (3)
/* a fatal hit's number is this much larger */
#define FATAL_SCALE (1.35f)
/* hits of this share of the health flash at full strength */
#define FLASH_FULL_FRACTION (0.2f)
#define FLASH_MIN (0.25f)

struct _LfHitNumbers {
	GObject          parent_instance;

	LrgFloatingText *texts;   /* owned */
	gfloat           flash;   /* the flash's strength at its start */
	gdouble          flash_left;
};

G_DEFINE_FINAL_TYPE(LfHitNumbers, lf_hit_numbers, G_TYPE_OBJECT)

static void
lf_hit_numbers_dispose(GObject *object)
{
	g_clear_object(&LF_HIT_NUMBERS(object)->texts);
	G_OBJECT_CLASS(lf_hit_numbers_parent_class)->dispose(object);
}

static void
lf_hit_numbers_class_init(LfHitNumbersClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_hit_numbers_dispose;
}

static void
lf_hit_numbers_init(LfHitNumbers *self)
{
	self->texts = lrg_floating_text_new(LF_HIT_NUMBERS_MAX);
}

LfHitNumbers *
lf_hit_numbers_new(void)
{
	return (LfHitNumbers *)g_object_new(LF_TYPE_HIT_NUMBERS, NULL);
}

guint
lf_hit_numbers_add(
	LfHitNumbers *self,
	gint          amount,
	const gfloat *feet,
	gboolean      fatal
){
	/* gold for a hit, a hot orange for the killing blow */
	static const guint8 hit_color[4] = { 255, 226, 120, 255 };
	static const guint8 fatal_color[4] = { 255, 110, 60, 255 };
	g_autofree gchar *text = NULL;

	g_return_val_if_fail(LF_IS_HIT_NUMBERS(self), 0);
	g_return_val_if_fail(feet != NULL, 0);

	if (amount <= 0)
		return 0;
	text = g_strdup_printf("%d", amount);
	return lrg_floating_text_add(self->texts, text, feet[0], feet[1] + LF_HIT_NUMBERS_HEAD_HEIGHT,
	                             feet[2], fatal ? fatal_color : hit_color,
	                             fatal ? KIND_FATAL : KIND_HIT, (gfloat)LF_HIT_NUMBERS_LIFETIME);
}

guint
lf_hit_numbers_add_miss(
	LfHitNumbers *self,
	const gfloat *feet
){
	static const guint8 miss_color[4] = { 190, 190, 200, 255 };

	g_return_val_if_fail(LF_IS_HIT_NUMBERS(self), 0);
	g_return_val_if_fail(feet != NULL, 0);

	return lrg_floating_text_add(self->texts, "Miss", feet[0], feet[1] + LF_HIT_NUMBERS_HEAD_HEIGHT, feet[2],
	                             miss_color, KIND_MISS, (gfloat)LF_HIT_NUMBERS_LIFETIME);
}

guint
lf_hit_numbers_add_heal(
	LfHitNumbers *self,
	gint          amount,
	const gfloat *feet
){
	static const guint8 heal_color[4] = { 120, 235, 130, 255 };
	g_autofree gchar *text = NULL;

	g_return_val_if_fail(LF_IS_HIT_NUMBERS(self), 0);
	g_return_val_if_fail(feet != NULL, 0);

	if (amount <= 0)
		return 0;
	text = g_strdup_printf("+%d", amount);
	return lrg_floating_text_add(self->texts, text, feet[0], feet[1] + LF_HIT_NUMBERS_HEAD_HEIGHT, feet[2],
	                             heal_color, KIND_HEAL, (gfloat)LF_HIT_NUMBERS_LIFETIME);
}

void
lf_hit_numbers_flash(
	LfHitNumbers *self,
	gfloat        damage_fraction
){
	gfloat strength;

	g_return_if_fail(LF_IS_HIT_NUMBERS(self));

	if (!isfinite(damage_fraction) || damage_fraction <= 0.0f)
		return;
	strength = CLAMP(FLASH_MIN + (1.0f - FLASH_MIN) * damage_fraction / FLASH_FULL_FRACTION,
	                 FLASH_MIN, 1.0f);
	if (strength >= lf_hit_numbers_get_flash(self)) {
		self->flash = strength;
		self->flash_left = LF_HIT_NUMBERS_FLASH_SECONDS;
	}
}

void
lf_hit_numbers_update(
	LfHitNumbers *self,
	gdouble       delta
){
	g_return_if_fail(LF_IS_HIT_NUMBERS(self));

	if (!(delta > 0.0))
		return;
	lrg_floating_text_update(self->texts, (gfloat)delta);
	self->flash_left = MAX(self->flash_left - delta, 0.0);
}

guint
lf_hit_numbers_get_count(LfHitNumbers *self)
{
	g_return_val_if_fail(LF_IS_HIT_NUMBERS(self), 0);
	return lrg_floating_text_get_count(self->texts);
}

const gchar *
lf_hit_numbers_get_text(
	LfHitNumbers *self,
	guint         index
){
	const LrgFloatingTextEntry *entry;

	g_return_val_if_fail(LF_IS_HIT_NUMBERS(self), NULL);
	entry = lrg_floating_text_peek(self->texts, index);
	return entry != NULL ? entry->text : NULL;
}

gboolean
lf_hit_numbers_get_state(
	LfHitNumbers *self,
	guint         index,
	gfloat       *position,
	gfloat       *alpha,
	gfloat       *scale,
	gfloat       *rgba
){
	const LrgFloatingTextEntry *entry;
	guint i;

	g_return_val_if_fail(LF_IS_HIT_NUMBERS(self), FALSE);

	entry = lrg_floating_text_peek(self->texts, index);
	if (entry == NULL)
		return FALSE;
	if (position != NULL)
		lrg_floating_text_get_world_position(self->texts, index, position);
	if (alpha != NULL)
		*alpha = lrg_floating_text_entry_get_alpha(entry);
	if (scale != NULL)
		*scale = lrg_floating_text_entry_get_scale(entry) * (entry->kind == KIND_FATAL ? FATAL_SCALE : 1.0f);
	if (rgba != NULL) {
		for (i = 0; i < 4; i++)
			rgba[i] = (gfloat)entry->color[i] / 255.0f;
	}
	return TRUE;
}

gfloat
lf_hit_numbers_get_flash(LfHitNumbers *self)
{
	g_return_val_if_fail(LF_IS_HIT_NUMBERS(self), 0.0f);

	if (self->flash_left <= 0.0)
		return 0.0f;
	return self->flash * (gfloat)(self->flash_left / LF_HIT_NUMBERS_FLASH_SECONDS);
}

void
lf_hit_numbers_clear(LfHitNumbers *self)
{
	g_return_if_fail(LF_IS_HIT_NUMBERS(self));

	lrg_floating_text_clear(self->texts);
	self->flash = 0.0f;
	self->flash_left = 0.0;
}

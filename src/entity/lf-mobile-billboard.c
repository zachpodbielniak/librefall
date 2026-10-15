/*
 * lf-mobile-billboard.c - directional, animated enemy sprites
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.3's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

struct _LfMobileBillboard {
	GObject        parent_instance;

	LfMobileEnemy *definition;   /* owned copy */
	LfMobileGender gender;
	LfMobileState  state;
	gboolean       corpse;
};

G_DEFINE_FINAL_TYPE(LfMobileBillboard, lf_mobile_billboard, G_TYPE_OBJECT)

enum {
	SIGNAL_ATTACK_FRAME,
	SIGNAL_ANIMATION_DONE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_mobile_billboard_finalize(GObject *object)
{
	g_clear_pointer(&LF_MOBILE_BILLBOARD(object)->definition, lf_mobile_enemy_free);
	G_OBJECT_CLASS(lf_mobile_billboard_parent_class)->finalize(object);
}

static void
lf_mobile_billboard_class_init(LfMobileBillboardClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_mobile_billboard_finalize;

	/**
	 * LfMobileBillboard::attack-frame:
	 * @billboard: the billboard
	 * @state: the #LfMobileState playing
	 *
	 * The attack lands now.
	 */
	signals[SIGNAL_ATTACK_FRAME] = g_signal_new("attack-frame", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_MOBILE_STATE);

	/**
	 * LfMobileBillboard::animation-done:
	 * @billboard: the billboard
	 * @state: the one-shot #LfMobileState that ended
	 */
	signals[SIGNAL_ANIMATION_DONE] = g_signal_new("animation-done", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_MOBILE_STATE);
}

static void
lf_mobile_billboard_init(LfMobileBillboard *self)
{
	self->state = LF_MOBILE_STATE_IDLE;
}

/* implemented by the contract: the enemy's constructor needs one */
LfMobileBillboard *
lf_mobile_billboard_new(
	const LfMobileEnemy *definition,
	LfMobileGender       gender
){
	LfMobileBillboard *self;

	g_return_val_if_fail(definition != NULL, NULL);

	self = (LfMobileBillboard *)g_object_new(LF_TYPE_MOBILE_BILLBOARD, NULL);
	self->definition = lf_mobile_enemy_copy(definition);
	self->gender = gender;
	self->state = definition->has_idle ? LF_MOBILE_STATE_IDLE : LF_MOBILE_STATE_MOVE;
	return self;
}

gint
lf_mobile_billboard_get_archive(LfMobileBillboard *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), 0);

	if (self->gender == LF_MOBILE_GENDER_FEMALE && self->definition->female_texture > 0)
		return self->definition->female_texture;
	return self->definition->male_texture;
}

LfMobileState
lf_mobile_billboard_get_state(LfMobileBillboard *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), LF_MOBILE_STATE_IDLE);

	return self->state;
}

gboolean
lf_mobile_billboard_is_corpse(LfMobileBillboard *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), FALSE);

	return self->corpse;
}

/* M3 contract stub: U3.3 implements it */
gboolean
lf_mobile_billboard_set_state(
	LfMobileBillboard *self,
	LfMobileState      state,
	guint              attack_variant
){
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), FALSE);
	(void)state;
	(void)attack_variant;
	return FALSE;
}

/* M3 contract stub: U3.3 implements it */
gboolean
lf_mobile_billboard_is_playing_one_shot(LfMobileBillboard *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_BILLBOARD(self), FALSE);
	return FALSE;
}

/* M3 contract stub: U3.3 implements it */
void
lf_mobile_billboard_update(
	LfMobileBillboard *self,
	gfloat             delta,
	gboolean           moving
){
	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));
	(void)delta;
	(void)moving;
}

/* M3 contract stub: U3.3 implements it */
void
lf_mobile_billboard_get_frame(
	LfMobileBillboard *self,
	const gfloat      *entity_position,
	gfloat             entity_yaw,
	const gfloat      *viewer_position,
	gint              *out_record,
	gint              *out_frame,
	gboolean          *out_flip
){
	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));
	(void)entity_position;
	(void)entity_yaw;
	(void)viewer_position;
	(void)out_record;
	(void)out_frame;
	(void)out_flip;
}

/* M3 contract stub: U3.3 implements it */
void
lf_mobile_billboard_set_corpse(LfMobileBillboard *self)
{
	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));
}

/* M3 contract stub: U3.3 implements it */
void
lf_mobile_billboard_draw(
	LfMobileBillboard *self,
	LfAssets          *assets,
	const gfloat      *entity_position,
	gfloat             entity_yaw,
	const gfloat      *eye
){
	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));
	(void)assets;
	(void)entity_position;
	(void)entity_yaw;
	(void)eye;
}

/* M3 contract stub: U3.3 implements it */
void
lf_mobile_billboard_release_gpu(LfMobileBillboard *self)
{
	g_return_if_fail(LF_IS_MOBILE_BILLBOARD(self));
}

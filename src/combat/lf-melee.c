/*
 * lf-melee.c - the player's melee attacks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.5's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

struct _LfMelee {
	GObject    parent_instance;

	LfSession *session;   /* weak: the session owns the melee */
};

G_DEFINE_FINAL_TYPE(LfMelee, lf_melee, G_TYPE_OBJECT)

enum {
	SIGNAL_SWING,
	SIGNAL_HIT,
	SIGNAL_MISS,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_melee_dispose(GObject *object)
{
	g_clear_weak_pointer(&LF_MELEE(object)->session);
	G_OBJECT_CLASS(lf_melee_parent_class)->dispose(object);
}

static void
lf_melee_class_init(LfMeleeClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_melee_dispose;

	/**
	 * LfMelee::swing:
	 * @melee: the melee state
	 * @direction: the #LfSwingDirection
	 */
	signals[SIGNAL_SWING] = g_signal_new("swing", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_SWING_DIRECTION);

	/**
	 * LfMelee::hit:
	 * @melee: the melee state
	 * @target: the #LfEntity hit
	 * @damage: damage applied
	 */
	signals[SIGNAL_HIT] = g_signal_new("hit", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, LF_TYPE_ENTITY, G_TYPE_INT);

	/**
	 * LfMelee::miss:
	 * @melee: the melee state
	 * @target: (nullable): the #LfEntity missed, %NULL for thin air
	 */
	signals[SIGNAL_MISS] = g_signal_new("miss", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_ENTITY);
}

static void
lf_melee_init(LfMelee *self)
{
	(void)self;
}

/* implemented by the contract (the session owns one) */
LfMelee *
lf_melee_new(LfSession *session)
{
	LfMelee *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfMelee *)g_object_new(LF_TYPE_MELEE, NULL);
	g_set_weak_pointer(&self->session, session);
	return self;
}

/* M3 contract stub: U3.5 implements it */
gboolean
lf_melee_toggle_ready(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);
	return FALSE;
}

/* M3 contract stub: U3.5 implements it */
gboolean
lf_melee_is_ready(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);
	return FALSE;
}

/* M3 contract stub: U3.5 implements it */
void
lf_melee_set_attack_held(
	LfMelee  *self,
	gboolean  held
){
	g_return_if_fail(LF_IS_MELEE(self));
	(void)held;
}

/* M3 contract stub: U3.5 implements it */
void
lf_melee_add_gesture(
	LfMelee *self,
	gfloat   dx,
	gfloat   dy,
	gfloat   screen_size
){
	g_return_if_fail(LF_IS_MELEE(self));
	(void)dx;
	(void)dy;
	(void)screen_size;
}

/* M3 contract stub: U3.5 implements it */
gboolean
lf_melee_attack(
	LfMelee          *self,
	LfSwingDirection  direction
){
	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);
	(void)direction;
	return FALSE;
}

/* M3 contract stub: U3.5 implements it */
void
lf_melee_update(
	LfMelee *self,
	gfloat   delta
){
	g_return_if_fail(LF_IS_MELEE(self));
	(void)delta;
}

/* M3 contract stub: U3.5 implements it */
gboolean
lf_melee_is_swinging(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);
	return FALSE;
}

/* M3 contract stub: U3.5 implements it */
LfWeaponState
lf_melee_get_weapon_state(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), LF_WEAPON_STATE_IDLE);
	return LF_WEAPON_STATE_IDLE;
}

/* M3 contract stub: U3.5 implements it */
gint
lf_melee_get_frame(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), 0);
	return 0;
}

/* M3 contract stub: U3.5 implements it */
LfWeaponType
lf_melee_get_weapon_type(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), LF_WEAPON_TYPE_MELEE);
	return LF_WEAPON_TYPE_MELEE;
}

/* M3 contract stub: U3.5 implements it */
LfItem *
lf_melee_get_weapon(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), NULL);
	return NULL;
}

/* M3 contract stub: U3.5 implements it */
gboolean
lf_melee_is_left_hand(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);
	return FALSE;
}

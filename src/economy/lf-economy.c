/*
 * lf-economy.c - the game's commerce: shops, the bank, taverns, training
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the object, its bank and an empty save
 * state are real; the rules are stubs ("M6 contract stub: U6.5
 * implements it").  U6.5 ports Daggerfall Unity's tavern, training and
 * shop bookkeeping here (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop).
 */

#include "librefall.h"

struct _LfEconomy {
	GObject    parent_instance;

	LfSession *session;   /* weak */
	LfBank    *bank;      /* owned */
};

G_DEFINE_FINAL_TYPE(LfEconomy, lf_economy, G_TYPE_OBJECT)

static void
lf_economy_dispose(GObject *object)
{
	LfEconomy *self;

	self = LF_ECONOMY(object);
	g_clear_weak_pointer(&self->session);
	g_clear_object(&self->bank);
	G_OBJECT_CLASS(lf_economy_parent_class)->dispose(object);
}

static void
lf_economy_class_init(LfEconomyClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_economy_dispose;
}

static void
lf_economy_init(LfEconomy *self)
{
	self->bank = lf_bank_new();
}

LfEconomy *
lf_economy_new(LfSession *session)
{
	LfEconomy *self;

	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), NULL);

	self = (LfEconomy *)g_object_new(LF_TYPE_ECONOMY, NULL);
	g_set_weak_pointer(&self->session, session);
	return self;
}

LfBank *
lf_economy_get_bank(LfEconomy *self)
{
	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);

	return self->bank;
}

/* M6 contract stub: U6.5 implements it */
LfShop *
lf_economy_get_shop(
	LfEconomy *self,
	gint       key
){
	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);

	(void)key;
	return NULL;
}

/* M6 contract stub: U6.5 implements it */
gboolean
lf_economy_rent_room(
	LfEconomy  *self,
	gint        key,
	gint        days,
	GError    **error
){
	g_return_val_if_fail(LF_IS_ECONOMY(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)key;
	(void)days;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_economy_rent_room: not implemented yet (U6.5)");
	return FALSE;
}

/* M6 contract stub: U6.5 implements it */
gboolean
lf_economy_has_room(
	LfEconomy *self,
	gint       key
){
	g_return_val_if_fail(LF_IS_ECONOMY(self), FALSE);

	(void)key;
	return FALSE;
}

/* M6 contract stub: U6.5 implements it */
gboolean
lf_economy_buy_drink(
	LfEconomy  *self,
	gint        key,
	GError    **error
){
	g_return_val_if_fail(LF_IS_ECONOMY(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)key;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_economy_buy_drink: not implemented yet (U6.5)");
	return FALSE;
}

/* M6 contract stub: U6.5 implements it */
gint
lf_economy_get_training_price(
	LfEconomy *self,
	LfSkill    skill
){
	g_return_val_if_fail(LF_IS_ECONOMY(self), 0);

	(void)skill;
	return 0;
}

/* M6 contract stub: U6.5 implements it */
gboolean
lf_economy_train(
	LfEconomy  *self,
	LfSkill     skill,
	gint        trainer_faction,
	GError    **error
){
	g_return_val_if_fail(LF_IS_ECONOMY(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)skill;
	(void)trainer_faction;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_economy_train: not implemented yet (U6.5)");
	return FALSE;
}

/* M6 contract stub: U6.5 implements it */
void
lf_economy_update(
	LfEconomy *self,
	LfSession *session
){
	g_return_if_fail(LF_IS_ECONOMY(self));

	(void)session;
}

/* M6 contract stub: U6.5 implements it */
void
lf_economy_reset(LfEconomy *self)
{
	g_return_if_fail(LF_IS_ECONOMY(self));
}

/* M6 contract stub: U6.5 implements it (an empty, valid state) */
GVariant *
lf_economy_save_state(LfEconomy *self)
{
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_ECONOMY(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_ECONOMY_STATE_VERSION));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* M6 contract stub: U6.5 implements it (accepts any vardict) */
gboolean
lf_economy_restore_state(
	LfEconomy  *self,
	GVariant   *state,
	GError    **error
){
	g_return_val_if_fail(LF_IS_ECONOMY(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf_economy_restore_state: state is not a{sv}");
		return FALSE;
	}
	return TRUE;
}

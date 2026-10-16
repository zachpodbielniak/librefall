/*
 * lf-bank.c - accounts, letters of credit, loans, houses and ships
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the object is real, the accounts are
 * stubs ("M6 contract stub: U6.5 implements it").  U6.5 ports Daggerfall
 * Unity's DaggerfallBankManager here (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

struct _LfBank {
	GObject parent_instance;
};

G_DEFINE_FINAL_TYPE(LfBank, lf_bank, G_TYPE_OBJECT)

static void
lf_bank_class_init(LfBankClass *klass)
{
	(void)klass;
}

static void
lf_bank_init(LfBank *self)
{
	(void)self;
}

LfBank *
lf_bank_new(void)
{
	return (LfBank *)g_object_new(LF_TYPE_BANK, NULL);
}

/* M6 contract stub: U6.5 implements it */
gint
lf_bank_get_loan(
	LfBank  *self,
	gint     region,
	guint32 *due
){
	g_return_val_if_fail(LF_IS_BANK(self), 0);

	(void)region;
	if (due != NULL)
		*due = 0;
	return 0;
}

/* M6 contract stub: U6.5 implements it */
gint
lf_bank_get_balance(
	LfBank *self,
	gint    region
){
	g_return_val_if_fail(LF_IS_BANK(self), 0);

	(void)region;
	return 0;
}

/* M6 contract stub: U6.5 implements it */
gint
lf_bank_get_max_loan(
	LfBank    *self,
	LfSession *session,
	gint       region
){
	g_return_val_if_fail(LF_IS_BANK(self), 0);

	(void)session;
	(void)region;
	return 0;
}

/* M6 contract stub: U6.5 implements it */
gboolean
lf_bank_transact(
	LfBank             *self,
	LfSession          *session,
	LfBankTransaction   transaction,
	gint                region,
	gint                amount,
	GError            **error
){
	g_return_val_if_fail(LF_IS_BANK(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)session;
	(void)transaction;
	(void)region;
	(void)amount;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_bank_transact: not implemented yet (U6.5)");
	return FALSE;
}

/* M6 contract stub: U6.5 implements it */
gboolean
lf_bank_owns_house(
	LfBank *self,
	gint    region
){
	g_return_val_if_fail(LF_IS_BANK(self), FALSE);

	(void)region;
	return FALSE;
}

/* M6 contract stub: U6.5 implements it */
gboolean
lf_bank_owns_ship(LfBank *self)
{
	g_return_val_if_fail(LF_IS_BANK(self), FALSE);

	return FALSE;
}

/* M6 contract stub: U6.5 implements it */
guint
lf_bank_check_loans(
	LfBank    *self,
	LfSession *session
){
	g_return_val_if_fail(LF_IS_BANK(self), 0);

	(void)session;
	return 0;
}

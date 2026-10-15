/*
 * lf-race-template.c - what a race gives a character
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): the record is real; lf_race_template_lookup() is
 * a stub U4.2 (m4-chargen) replaces.
 */

#include "librefall.h"

G_DEFINE_BOXED_TYPE(LfRaceTemplate, lf_race_template, lf_race_template_ref,
                    lf_race_template_unref)

LfRaceTemplate *
lf_race_template_new(LfRace race)
{
	LfRaceTemplate *self;

	self = g_new0(LfRaceTemplate, 1);
	self->ref_count = 1;
	self->race = race;
	self->name_bank = LF_NAME_BANK_BRETON;
	return self;
}

LfRaceTemplate *
lf_race_template_ref(LfRaceTemplate *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(self->ref_count > 0, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_race_template_unref(LfRaceTemplate *self)
{
	if (self == NULL)
		return;
	g_return_if_fail(self->ref_count > 0);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->name);
	g_free(self);
}

/* M4 contract stub: U4.2 implements it */
LfRaceTemplate *
lf_race_template_lookup(
	LfTables  *tables,
	LfRace     race,
	GError   **error
){
	g_return_val_if_fail(LF_IS_TABLES(tables), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	(void)race;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_race_template_lookup: M4 contract stub (U4.2)");
	return NULL;
}

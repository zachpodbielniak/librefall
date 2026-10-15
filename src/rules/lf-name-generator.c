/*
 * lf-name-generator.c - random names from NAMEGEN.DAT
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): the object is real, the generation is a stub
 * U4.2 (m4-chargen) replaces with a port of Daggerfall Unity's
 * NameHelper (MIT).
 */

#include "librefall.h"

struct _LfNameGenerator {
	GObject        parent_instance;

	LfNamegenFile *namegen;
};

G_DEFINE_FINAL_TYPE(LfNameGenerator, lf_name_generator, G_TYPE_OBJECT)

static void
lf_name_generator_finalize(GObject *object)
{
	LfNameGenerator *self;

	self = LF_NAME_GENERATOR(object);
	g_clear_object(&self->namegen);

	G_OBJECT_CLASS(lf_name_generator_parent_class)->finalize(object);
}

static void
lf_name_generator_class_init(LfNameGeneratorClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_name_generator_finalize;
}

static void
lf_name_generator_init(LfNameGenerator *self)
{
	self->namegen = NULL;
}

LfNameGenerator *
lf_name_generator_new(LfNamegenFile *namegen)
{
	LfNameGenerator *self;

	g_return_val_if_fail(LF_IS_NAMEGEN_FILE(namegen), NULL);

	self = (LfNameGenerator *)g_object_new(LF_TYPE_NAME_GENERATOR, NULL);
	self->namegen = (LfNamegenFile *)g_object_ref(namegen);
	return self;
}

/* M4 contract stub: U4.2 implements it */
LfNameBank
lf_name_generator_bank_for_race(LfRace race)
{
	(void)race;
	return LF_NAME_BANK_BRETON;
}

/* M4 contract stub: U4.2 implements it */
gchar *
lf_name_generator_first_name(
	LfNameGenerator *self,
	LfNameBank       bank,
	LfMobileGender   gender,
	LfRandom        *random
){
	g_return_val_if_fail(LF_IS_NAME_GENERATOR(self), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	(void)bank;
	(void)gender;
	return NULL;
}

/* M4 contract stub: U4.2 implements it */
gchar *
lf_name_generator_full_name(
	LfNameGenerator *self,
	LfNameBank       bank,
	LfMobileGender   gender,
	LfRandom        *random
){
	g_return_val_if_fail(LF_IS_NAME_GENERATOR(self), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	(void)bank;
	(void)gender;
	return NULL;
}

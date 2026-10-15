/*
 * lf-name-generator.c - random names from NAMEGEN.DAT
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A port of Daggerfall Unity's NameHelper (FirstName, Surname,
 * FullName and their per-bank patterns) and MacroHelper.GetNameBank
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop), reading
 * the user's NAMEGEN.DAT through LfNamegenFile instead of DFU's
 * converted NameGen.txt.  See docs/rules/names.org and
 * docs/licenses.org.
 */

#include "librefall.h"

/* NameHelper.GetRandomNordSurname's fixed ending */
#define LF_NAME_NORD_SURNAME_SUFFIX "sen"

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

/* MacroHelper.GetNameBank: Argonians and anything unknown as listed */
LfNameBank
lf_name_generator_bank_for_race(LfRace race)
{
	switch (race) {
	case LF_RACE_REDGUARD:
		return LF_NAME_BANK_REDGUARD;
	case LF_RACE_NORD:
		return LF_NAME_BANK_NORD;
	case LF_RACE_DARK_ELF:
		return LF_NAME_BANK_DARK_ELF;
	case LF_RACE_HIGH_ELF:
		return LF_NAME_BANK_HIGH_ELF;
	case LF_RACE_WOOD_ELF:
		return LF_NAME_BANK_WOOD_ELF;
	case LF_RACE_KHAJIIT:
		return LF_NAME_BANK_KHAJIIT;
	case LF_RACE_ARGONIAN:
		return LF_NAME_BANK_IMPERIAL;
	case LF_RACE_BRETON:
	case LF_RACE_NONE:
	default:
		return LF_NAME_BANK_BRETON;
	}
}

/*
 * pick:
 * `parts[DFRandom.rand() % parts.Length]` of one set; FALSE (nothing
 * appended) when the set is empty, which makes the whole name fail.
 */
static gboolean
pick(
	LfNameGenerator *self,
	LfNameBank       bank,
	guint            set,
	LfRandom        *random,
	GString         *out
){
	const gchar * const *parts;
	guint count;

	parts = lf_namegen_file_get_parts(self->namegen, bank, set);
	count = lf_namegen_file_get_part_count(self->namegen, bank, set);
	if (parts == NULL || count == 0)
		return FALSE;
	g_string_append(out, parts[lf_random_classic_rand(random) % count]);
	return TRUE;
}

/*
 * first_name:
 * NameHelper.GetRandomFirstName and GetRandomRedguardName, appended to
 * @out.  Returns FALSE for the monster banks and empty sets.
 */
static gboolean
first_name(
	LfNameGenerator *self,
	LfNameBank       bank,
	LfMobileGender   gender,
	LfRandom        *random,
	GString         *out
){
	gboolean female;

	female = gender == LF_MOBILE_GENDER_FEMALE;
	switch (bank) {
	case LF_NAME_BANK_BRETON:
	case LF_NAME_BANK_NORD:
	case LF_NAME_BANK_DARK_ELF:
	case LF_NAME_BANK_HIGH_ELF:
	case LF_NAME_BANK_WOOD_ELF:
	case LF_NAME_BANK_KHAJIIT:
	case LF_NAME_BANK_IMPERIAL:
		/* 0 + 1 (male) or 2 + 3 (female) */
		return pick(self, bank, female ? 2 : 0, random, out) &&
		       pick(self, bank, female ? 3 : 1, random, out);
	case LF_NAME_BANK_REDGUARD:
		/* 0 + 1 + 2, then 3 for three men in four or 4 for every woman */
		if (!pick(self, bank, 0, random, out) || !pick(self, bank, 1, random, out) ||
		    !pick(self, bank, 2, random, out))
			return FALSE;
		if (female)
			return pick(self, bank, 4, random, out);
		if (lf_random_classic_rand(random) % 100 < 75)
			return pick(self, bank, 3, random, out);
		return TRUE;
	case LF_NAME_BANK_MONSTER1:
	case LF_NAME_BANK_MONSTER2:
	case LF_NAME_BANK_MONSTER3:
	case LF_NAME_BANK_COUNT:
	default:
		return FALSE;
	}
}

gchar *
lf_name_generator_first_name(
	LfNameGenerator *self,
	LfNameBank       bank,
	LfMobileGender   gender,
	LfRandom        *random
){
	g_autoptr(GString) name = NULL;

	g_return_val_if_fail(LF_IS_NAME_GENERATOR(self), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	name = g_string_new(NULL);
	if (!first_name(self, bank, gender, random, name) || name->len == 0)
		return NULL;
	return g_string_free(g_steal_pointer(&name), FALSE);
}

/*
 * lf_name_generator_full_name:
 * NameHelper.FullName: first name, then the surname when the bank has
 * one (Surname: sets 4 + 5, Nords 0 + 1 + "sen", Redguards none).
 */
gchar *
lf_name_generator_full_name(
	LfNameGenerator *self,
	LfNameBank       bank,
	LfMobileGender   gender,
	LfRandom        *random
){
	g_autoptr(GString) name = NULL;
	g_autoptr(GString) surname = NULL;
	gboolean ok;

	g_return_val_if_fail(LF_IS_NAME_GENERATOR(self), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	/* --- the first name --- */
	name = g_string_new(NULL);
	if (!first_name(self, bank, gender, random, name) || name->len == 0)
		return NULL;

	/* --- the surname of the bank's pattern --- */
	surname = g_string_new(NULL);
	switch (bank) {
	case LF_NAME_BANK_NORD:
		ok = pick(self, bank, 0, random, surname) && pick(self, bank, 1, random, surname);
		if (ok)
			g_string_append(surname, LF_NAME_NORD_SURNAME_SUFFIX);
		break;
	case LF_NAME_BANK_REDGUARD:
		ok = FALSE;
		break;
	default:
		ok = pick(self, bank, 4, random, surname) && pick(self, bank, 5, random, surname);
		break;
	}
	if (ok && surname->len > 0) {
		g_string_append_c(name, ' ');
		g_string_append(name, surname->str);
	}
	return g_string_free(g_steal_pointer(&name), FALSE);
}

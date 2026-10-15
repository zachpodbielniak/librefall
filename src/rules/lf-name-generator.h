/*
 * lf-name-generator.h - random names from NAMEGEN.DAT
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); implemented by U4.2 (m4-chargen), porting
 * Daggerfall Unity's NameHelper (MIT).  NPCs (M6) reuse it.  See
 * docs/design/m4-contract.org and docs/rules/names.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_NAME_GENERATOR_H
#define LF_NAME_GENERATOR_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-namegen-file.h"

G_BEGIN_DECLS

#define LF_TYPE_NAME_GENERATOR (lf_name_generator_get_type())
G_DECLARE_FINAL_TYPE(LfNameGenerator, lf_name_generator, LF, NAME_GENERATOR, GObject)

/**
 * lf_name_generator_new:
 * @namegen: the parsed NAMEGEN.DAT (a reference is taken)
 *
 * Returns: (transfer full): a new #LfNameGenerator
 */
LfNameGenerator *
lf_name_generator_new(LfNamegenFile *namegen);

/**
 * lf_name_generator_bank_for_race:
 * @race: a race
 *
 * The NAMEGEN bank Daggerfall Unity's MacroHelper.GetNameBank uses for
 * @race's names (Argonians use the Imperial bank).  (U4.2)
 *
 * Returns: the bank (%LF_NAME_BANK_BRETON for %LF_RACE_NONE)
 */
LfNameBank
lf_name_generator_bank_for_race(LfRace race);

/**
 * lf_name_generator_first_name:
 * @self: an #LfNameGenerator
 * @bank: a name bank
 * @gender: %LF_MOBILE_GENDER_MALE or %LF_MOBILE_GENDER_FEMALE
 * @random: the random source drawn from
 *
 * NameHelper.FirstName: two parts (sets 0 + 1 for men, 2 + 3 for
 * women) for most banks; Redguards get their single name from sets
 * 0 + 1 + 2 + 3 (men: the last part three times in four) or
 * 0 + 1 + 2 + 4 (women).  The monster banks have no first names.
 * Parts are drawn with the classic generator of @random
 * (lf_random_classic_rand(), DFU `DFRandom.rand()`), so a caller that
 * seeds it with lf_random_classic_seed() gets the classic names for
 * that seed.  (U4.2)
 *
 * Returns: (transfer full) (nullable): a first name, %NULL when the
 *   bank's sets are empty or the bank has no first names
 */
gchar *
lf_name_generator_first_name(
	LfNameGenerator *self,
	LfNameBank       bank,
	LfMobileGender   gender,
	LfRandom        *random
);

/**
 * lf_name_generator_full_name:
 * @self: an #LfNameGenerator
 * @bank: a name bank
 * @gender: %LF_MOBILE_GENDER_MALE or %LF_MOBILE_GENDER_FEMALE
 * @random: the random source drawn from
 *
 * A full name the way NameHelper.FullName builds it for the bank: the
 * first name, then a space and the surname (sets 4 + 5; Nords: sets
 * 0 + 1 + "sen"; Redguards have none).  Drawn like
 * lf_name_generator_first_name().  (U4.2)
 *
 * Returns: (transfer full) (nullable): the name, %NULL when the bank's
 *   sets are empty
 */
gchar *
lf_name_generator_full_name(
	LfNameGenerator *self,
	LfNameBank       bank,
	LfMobileGender   gender,
	LfRandom        *random
);

G_END_DECLS

#endif /* LF_NAME_GENERATOR_H */

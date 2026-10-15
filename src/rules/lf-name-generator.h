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
 * The NAMEGEN bank Daggerfall Unity's NameHelper uses for @race's
 * names.  (U4.2)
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
 * Returns: (transfer full) (nullable): a first name, %NULL when the
 *   bank's sets are empty  (U4.2)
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
 * A full name the way NameHelper.FullName builds it for the bank (first
 * name and surname, or the bank's own pattern).  (U4.2)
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

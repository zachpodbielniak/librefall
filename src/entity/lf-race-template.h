/*
 * lf-race-template.h - what a race gives a character
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); lf_race_template_lookup() and the art, record
 * and label fields are U4.2 (m4-chargen), from data/tables/races.yaml
 * (numbers, flags, file names and labels only, provenance Daggerfall
 * Unity's RaceTemplate and its race classes, MIT).  See
 * docs/design/m4-contract.org and docs/entity/races.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_RACE_TEMPLATE_H
#define LF_RACE_TEMPLATE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-namegen-file.h"

G_BEGIN_DECLS

/**
 * LfRaceTemplate:
 * @race: the race
 * @name: the race's name ("Breton", ...; a game mechanic label, not
 *   game text)
 * @name_bank: the NAMEGEN.DAT bank its names come from
 * @resistance_flags: resistances (bit 1 << #LfResistance)
 * @immunity_flags: immunities (bit 1 << #LfResistance)
 * @low_tolerance_flags: low tolerances (bit 1 << #LfResistance)
 * @critical_weakness_flags: critical weaknesses (bit 1 << #LfResistance)
 * @special_abilities: race abilities as Daggerfall Unity's
 *   `DFCareer.SpecialAbilityFlags` bits (none for the classic races)
 * @description_record: the TEXT.RSC record describing the race (shown
 *   when it is picked on the race map)
 * @clip: the DAGGER.SND clip played when the race is picked
 * @background: (nullable): the paper doll background IMG
 * @body_male: (nullable): the male paper doll body IMG
 * @body_female: (nullable): the female paper doll body IMG
 * @heads_male: (nullable): the CIF of the ten male faces (record =
 *   face index)
 * @heads_female: (nullable): the CIF of the ten female faces
 * @home_province: (nullable): the home province label (backstory
 *   macro `%hpn`)
 * @home_feature: (nullable): the home landscape label (backstory
 *   macro `%hpw`)
 *
 * The fixed traits of a playable race.  Reference counted; never
 * changed after lf_race_template_lookup() built it.  The labels and
 * file names are game mechanics (the windows load the art from the
 * user's ARENA2); descriptions come from TEXT.RSC at run time.
 */
struct _LfRaceTemplate {
	LfRace      race;
	gchar      *name;
	LfNameBank  name_bank;
	guint       resistance_flags;
	guint       immunity_flags;
	guint       low_tolerance_flags;
	guint       critical_weakness_flags;
	guint       special_abilities;
	gint        description_record;
	gint        clip;
	gchar      *background;
	gchar      *body_male;
	gchar      *body_female;
	gchar      *heads_male;
	gchar      *heads_female;
	gchar      *home_province;
	gchar      *home_feature;

	/*< private >*/
	gint        ref_count;
};

GType lf_race_template_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RACE_TEMPLATE (lf_race_template_get_type())

/**
 * lf_race_template_new:
 * @race: the race
 *
 * An empty template for @race (no name, %LF_NAME_BANK_BRETON, no flags,
 * no files, records and clips -1); readers fill it.
 *
 * Returns: (transfer full): a new #LfRaceTemplate
 */
LfRaceTemplate *
lf_race_template_new(LfRace race);

/**
 * lf_race_template_ref:
 * @self: an #LfRaceTemplate
 *
 * Returns: (transfer full): @self
 */
LfRaceTemplate *
lf_race_template_ref(LfRaceTemplate *self);

/**
 * lf_race_template_unref:
 * @self: (nullable): an #LfRaceTemplate
 */
void
lf_race_template_unref(LfRaceTemplate *self);

/**
 * lf_race_template_lookup:
 * @tables: the tables (data/tables/races.yaml)
 * @race: a playable race
 * @error: return location for a #GError
 *
 * The template of @race from the race table (`races/<nick>` of
 * data/tables/races.yaml, or a mod's replacement table).  (U4.2)
 *
 * Returns: (transfer full) (nullable): the template, or %NULL with
 *   %LF_ERROR_NOT_FOUND for %LF_RACE_NONE or a race the table lacks,
 *   %LF_ERROR_INVALID_DATA for a row with an unknown name bank,
 *   resistance or ability name
 */
LfRaceTemplate *
lf_race_template_lookup(
	LfTables  *tables,
	LfRace     race,
	GError   **error
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfRaceTemplate, lf_race_template_unref)

G_END_DECLS

#endif /* LF_RACE_TEMPLATE_H */

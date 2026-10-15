/*
 * lf-race-template.c - what a race gives a character
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The record (U4.0) and lf_race_template_lookup() (U4.2, m4-chargen),
 * which reads one row of data/tables/races.yaml.  The rows port the
 * race classes of Daggerfall Unity's RaceTemplate.cs and the name banks
 * of MacroHelper.GetNameBank (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop); see docs/licenses.org and docs/entity/races.org.
 */

#include "librefall.h"

/* the table the templates come from */
#define LF_RACE_TABLE "races"

/* DFU DFCareer.SpecialAbilityFlags names, bit i = 1 << i */
static const gchar * const ability_names[] = {
	"acute-hearing", "athleticism", "adrenaline-rush", "no-regen-spell-points",
	"sun-damage", "holy-damage"
};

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
	self->description_record = -1;
	self->clip = -1;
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
	g_free(self->background);
	g_free(self->body_male);
	g_free(self->body_female);
	g_free(self->heads_male);
	g_free(self->heads_female);
	g_free(self->home_province);
	g_free(self->home_feature);
	g_free(self);
}

/* a string field of the row, NULL when absent or not a string */
static gchar *
row_string(
	LfTables    *tables,
	const gchar *nick,
	const gchar *field
){
	g_autofree gchar *path = NULL;

	path = g_strdup_printf("races/%s/%s", nick, field);
	return lf_tables_lookup_string(tables, LF_RACE_TABLE, path);
}

/* an integer field of the row, @fallback when absent */
static gint
row_int(
	LfTables    *tables,
	const gchar *nick,
	const gchar *field,
	gint         fallback
){
	g_autofree gchar *path = NULL;
	gint64 value;

	path = g_strdup_printf("races/%s/%s", nick, field);
	if (!lf_tables_lookup_int(tables, LF_RACE_TABLE, path, &value))
		return fallback;
	return (gint)value;
}

/*
 * row_flags:
 * A list of names into bits: LfResistance nicks (@names NULL) as
 * 1 << resistance, or the names of @names as 1 << index.  An absent
 * field is no flags; a name that is not known fails.
 */
static gboolean
row_flags(
	LfTables            *tables,
	const gchar         *nick,
	const gchar         *field,
	const gchar * const *names,
	guint                n_names,
	guint               *out,
	GError             **error
){
	g_autofree gchar *path = NULL;
	g_autoptr(GVariant) list = NULL;
	GVariantIter iter;
	GVariant *child;
	guint flags;

	path = g_strdup_printf("races/%s/%s", nick, field);
	list = lf_tables_lookup(tables, LF_RACE_TABLE, path);
	flags = 0;
	if (list == NULL) {
		*out = 0;
		return TRUE;
	}
	if (!g_variant_is_of_type(list, G_VARIANT_TYPE("av"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "races.yaml: %s.%s is not a list",
		            nick, field);
		return FALSE;
	}
	g_variant_iter_init(&iter, list);
	while ((child = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) boxed = child;
		g_autoptr(GVariant) value = NULL;
		const gchar *name;
		gboolean found;
		gint resistance;
		guint i;

		value = g_variant_get_variant(boxed);
		if (!g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "races.yaml: %s.%s holds a non-string", nick, field);
			return FALSE;
		}
		name = g_variant_get_string(value, NULL);
		found = FALSE;
		if (names == NULL) {
			if (lf_enum_from_nick(LF_TYPE_RESISTANCE, name, &resistance)) {
				flags |= 1u << (guint)resistance;
				found = TRUE;
			}
		} else {
			for (i = 0; i < n_names; i++) {
				if (g_strcmp0(names[i], name) == 0) {
					flags |= 1u << i;
					found = TRUE;
				}
			}
		}
		if (!found) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "races.yaml: %s.%s: unknown name '%s'", nick, field, name);
			return FALSE;
		}
	}
	*out = flags;
	return TRUE;
}

/*
 * lf_race_template_lookup:
 * The row is found by the race's nick; everything is parsed into a new
 * template and only a complete one is returned.
 */
LfRaceTemplate *
lf_race_template_lookup(
	LfTables  *tables,
	LfRace     race,
	GError   **error
){
	g_autoptr(LfRaceTemplate) self = NULL;
	g_autofree gchar *bank = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GVariant) row = NULL;
	const gchar *nick;
	gint value;

	g_return_val_if_fail(LF_IS_TABLES(tables), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* --- the row --- */
	nick = race != LF_RACE_NONE ? lf_enum_to_nick(LF_TYPE_RACE, (gint)race) : NULL;
	if (nick != NULL) {
		path = g_strdup_printf("races/%s", nick);
		row = lf_tables_lookup(tables, LF_RACE_TABLE, path);
	}
	if (row == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no race template for race %d",
		            (gint)race);
		return NULL;
	}

	/* --- labels, records and files --- */
	self = lf_race_template_new(race);
	self->name = row_string(tables, nick, "name");
	if (self->name == NULL)
		self->name = g_strdup(nick);
	bank = row_string(tables, nick, "name-bank");
	if (bank != NULL) {
		if (!lf_enum_from_nick(LF_TYPE_NAME_BANK, bank, &value) || value < 0 ||
		    value >= LF_NAME_BANK_COUNT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "races.yaml: %s: unknown name bank '%s'", nick, bank);
			return NULL;
		}
		self->name_bank = (LfNameBank)value;
	} else {
		self->name_bank = lf_name_generator_bank_for_race(race);
	}
	self->description_record = row_int(tables, nick, "description-record", -1);
	self->clip = row_int(tables, nick, "clip", -1);
	self->background = row_string(tables, nick, "background");
	self->body_male = row_string(tables, nick, "body-male");
	self->body_female = row_string(tables, nick, "body-female");
	self->heads_male = row_string(tables, nick, "heads-male");
	self->heads_female = row_string(tables, nick, "heads-female");
	self->home_province = row_string(tables, nick, "home-province");
	self->home_feature = row_string(tables, nick, "home-feature");

	/* --- flags --- */
	if (!row_flags(tables, nick, "resistances", NULL, 0, &self->resistance_flags, error) ||
	    !row_flags(tables, nick, "immunities", NULL, 0, &self->immunity_flags, error) ||
	    !row_flags(tables, nick, "low-tolerances", NULL, 0, &self->low_tolerance_flags, error) ||
	    !row_flags(tables, nick, "critical-weaknesses", NULL, 0, &self->critical_weakness_flags,
	               error) ||
	    !row_flags(tables, nick, "special-abilities", ability_names, G_N_ELEMENTS(ability_names),
	               &self->special_abilities, error))
		return NULL;
	return (LfRaceTemplate *)g_steal_pointer(&self);
}

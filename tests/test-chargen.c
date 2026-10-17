/*
 * test-chargen.c - character creation (U4.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a full LfSession on lf-test-session's synthetic world plus
 * the synthetic M3 data (classes, CLASSES.DAT, FALL.EXE), the M4 data
 * (BIOG, NAMEGEN) and the chargen data (TEXT.RSC with invented text,
 * TAMRIEL2.IMG, a BIOG that uses every effect).  Covered: the race
 * table, NAMEGEN names, the class questionnaire's answer table (FALL.EXE
 * known offset, scan, fallback), TEXT.RSC questions and macros, every
 * step of the flow and its refusals, custom classes and their special
 * advantages, biographies, a random character, the document's checks,
 * the player it builds and a new game with it, the classic windows
 * driven through clicks and keys without a GPU, and lf.chargen from Lua.
 */

#include <librefall.h>
#include <libregnum.h>
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m4.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-writer.h"
#include "ui/windows/chargen/lf-chargen-private.h"

#include <glib/gstdio.h>
#include <string.h>

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	GPtrArray  *steps;      /* step nicks in the order step-changed reported */
	GPtrArray  *messages;
	guint       finished;
	guint       cancelled;
} Cg;

/* ------------------------------------------------------------------ */
/* fixture                                                             */
/* ------------------------------------------------------------------ */

static void
write_file(
	const gchar *dir,
	const gchar *name,
	const gchar *text
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, text, -1, &error));
	g_assert_no_error(error);
}

static void
remove_file(
	const gchar *dir,
	const gchar *name
){
	g_autofree gchar *path = NULL;

	path = g_build_filename(dir, name, NULL);
	g_assert_cmpint(g_remove(path), ==, 0);
}

/* the world with every chargen file; @prepare may remove some first */
static void
cg_setup_with(
	Cg   *t,
	void (*prepare)(const gchar *arena2)
){
	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm4_add_m4_data(t->world.arena2);
	lf_tm4_add_chargen_data(t->world.arena2);
	if (prepare != NULL)
		prepare(t->world.arena2);
	g_object_set(t->world.config, "debug-seed", (gint64)1234, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	t->steps = g_ptr_array_new_with_free_func(g_free);
	t->messages = g_ptr_array_new_with_free_func(g_free);
}

static void
cg_setup(
	Cg            *t,
	gconstpointer  data
){
	(void)data;
	cg_setup_with(t, NULL);
}

static void
cg_teardown(
	Cg            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	g_ptr_array_unref(t->steps);
	g_ptr_array_unref(t->messages);
	lf_ts_world_teardown(&t->world);
}

static void
on_step(
	LfChargen     *chargen,
	LfChargenStep  step,
	gpointer       user_data
){
	(void)chargen;
	g_ptr_array_add(((Cg *)user_data)->steps,
	                g_strdup(lf_enum_to_nick(LF_TYPE_CHARGEN_STEP, (gint)step)));
}

static void
on_message(
	LfChargen   *chargen,
	const gchar *text,
	gpointer     user_data
){
	(void)chargen;
	g_ptr_array_add(((Cg *)user_data)->messages, g_strdup(text));
}

static void
on_finished(
	LfChargen           *chargen,
	LfCharacterDocument *document,
	gpointer             user_data
){
	(void)chargen;
	g_assert_nonnull(document);
	((Cg *)user_data)->finished++;
}

static void
on_cancelled(
	LfChargen *chargen,
	gpointer   user_data
){
	(void)chargen;
	((Cg *)user_data)->cancelled++;
}

/* a creation for the session with every signal recorded */
static LfChargen *
new_chargen(Cg *t)
{
	g_autoptr(GError) error = NULL;
	LfChargen *chargen;

	chargen = lf_chargen_new(t->session);
	g_signal_connect(chargen, "step-changed", G_CALLBACK(on_step), t);
	g_signal_connect(chargen, "message", G_CALLBACK(on_message), t);
	g_signal_connect(chargen, "finished", G_CALLBACK(on_finished), t);
	g_signal_connect(chargen, "cancelled", G_CALLBACK(on_cancelled), t);
	g_assert_true(lf_chargen_load_data(chargen, &error));
	g_assert_no_error(error);
	return chargen;
}

static void
assert_step(
	LfChargen   *chargen,
	LfChargenStep step
){
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_CHARGEN_STEP, (gint)lf_chargen_get_step(chargen)), ==,
	                lf_enum_to_nick(LF_TYPE_CHARGEN_STEP, (gint)step));
}

/* spends every attribute point on the first attributes that take them */
static void
spend_attributes(LfChargen *chargen)
{
	LfCharacterDocument *doc;
	guint a;

	doc = lf_chargen_get_document(chargen);
	for (a = 0; a < LF_ATTRIBUTE_COUNT && doc->bonus_attribute_points > 0; a++) {
		gint room;

		room = MIN(doc->bonus_attribute_points, 100 - doc->working_attributes[a]);
		if (room > 0)
			g_assert_true(lf_chargen_add_attribute_points(chargen, (LfAttribute)a, room, NULL));
	}
	g_assert_cmpint(doc->bonus_attribute_points, ==, 0);
}

/* spends every skill point: primary on the first, major the 4th, minor the 7th */
static void
spend_skills(LfChargen *chargen)
{
	LfCareer *career;

	career = lf_chargen_get_document(chargen)->career;
	g_assert_true(lf_chargen_add_skill_points(chargen, career->primary_skills[0],
	                                          LF_CHARGEN_SKILL_POOL, NULL));
	g_assert_true(lf_chargen_add_skill_points(chargen, career->major_skills[0],
	                                          LF_CHARGEN_SKILL_POOL, NULL));
	g_assert_true(lf_chargen_add_skill_points(chargen, career->minor_skills[0],
	                                          LF_CHARGEN_SKILL_POOL, NULL));
}

/* race, gender and the list class @class_index: at the biography method */
static void
to_biography(
	LfChargen *chargen,
	LfRace     race,
	gint       class_index
){
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_chargen_select_race(chargen, race, &error));
	g_assert_true(lf_chargen_select_gender(chargen, LF_MOBILE_GENDER_FEMALE, &error));
	g_assert_true(lf_chargen_choose_class_method(chargen, FALSE, &error));
	g_assert_true(lf_chargen_select_class(chargen, class_index, &error));
	g_assert_no_error(error);
	assert_step(chargen, LF_CHARGEN_STEP_BIOGRAPHY_METHOD);
}

/* from the name to the summary with the given name and face */
static void
to_summary(
	LfChargen   *chargen,
	const gchar *name
){
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_chargen_set_name(chargen, name, &error));
	g_assert_true(lf_chargen_set_face(chargen, 3, &error));
	g_assert_no_error(error);
	spend_attributes(chargen);
	g_assert_true(lf_chargen_next(chargen, &error));
	spend_skills(chargen);
	g_assert_true(lf_chargen_next(chargen, &error));
	g_assert_true(lf_chargen_select_reflexes(chargen, LF_REFLEXES_HIGH, &error));
	g_assert_no_error(error);
	assert_step(chargen, LF_CHARGEN_STEP_SUMMARY);
}

/* ------------------------------------------------------------------ */
/* races and names                                                     */
/* ------------------------------------------------------------------ */

static void
test_race_templates(void)
{
	static const gint records[LF_RACE_COUNT + 1] = {
		0, 2003, 2002, 2000, 2007, 2006, 2005, 2001, 2004
	};
	g_autoptr(GError) error = NULL;
	g_autoptr(LfTables) broken = NULL;
	LfTables *tables;
	gint r;

	tables = lf_tables_get_default();
	for (r = LF_RACE_BRETON; r <= LF_RACE_ARGONIAN; r++) {
		g_autoptr(LfRaceTemplate) race = NULL;

		race = lf_race_template_lookup(tables, (LfRace)r, &error);
		g_assert_no_error(error);
		g_assert_nonnull(race);
		g_assert_cmpint(race->race, ==, r);
		g_assert_nonnull(race->name);
		g_assert_cmpint(race->description_record, ==, records[r]);
		g_assert_cmpint(race->clip, ==, 208 + r);
		g_assert_cmpint(race->name_bank, ==, lf_name_generator_bank_for_race((LfRace)r));
		g_assert_nonnull(race->heads_male);
		g_assert_nonnull(race->heads_female);
		g_assert_nonnull(race->home_province);
	}

	/* RaceTemplate's flags */
	{
		g_autoptr(LfRaceTemplate) breton = lf_race_template_lookup(tables, LF_RACE_BRETON, NULL);
		g_autoptr(LfRaceTemplate) nord = lf_race_template_lookup(tables, LF_RACE_NORD, NULL);
		g_autoptr(LfRaceTemplate) elf = lf_race_template_lookup(tables, LF_RACE_HIGH_ELF, NULL);
		g_autoptr(LfRaceTemplate) argonian = lf_race_template_lookup(tables, LF_RACE_ARGONIAN, NULL);

		g_assert_cmpuint(breton->resistance_flags, ==, 1u << LF_RESISTANCE_MAGIC);
		g_assert_cmpuint(nord->resistance_flags, ==, 1u << LF_RESISTANCE_FROST);
		g_assert_cmpuint(elf->immunity_flags, ==, 1u << LF_RESISTANCE_PARALYSIS);
		g_assert_cmpuint(argonian->name_bank, ==, LF_NAME_BANK_IMPERIAL);
		g_assert_cmpstr(breton->heads_female, ==, "FACE10I0.CIF");
		g_assert_cmpstr(breton->name, ==, "Breton");
	}

	/* no race, or a broken row */
	g_assert_null(lf_race_template_lookup(tables, LF_RACE_NONE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	broken = lf_tables_new();
	g_assert_true(lf_tables_load_data(broken, "races",
		"provenance:\n  source: \"test\"\n  license: \"test\"\n"
		"data:\n  races:\n    breton:\n      name-bank: nowhere\n"
		"    nord:\n      resistances: [cold]\n", &error));
	g_assert_no_error(error);
	g_assert_null(lf_race_template_lookup(broken, LF_RACE_BRETON, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_race_template_lookup(broken, LF_RACE_NORD, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_race_template_lookup(broken, LF_RACE_KHAJIIT, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_names(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfNamegenFile) namegen = NULL;
	g_autoptr(LfNameGenerator) names = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *first = NULL;
	g_autofree gchar *again = NULL;
	g_autofree gchar *nord = NULL;
	g_autofree gchar *redguard = NULL;
	g_autofree gchar *breton = NULL;
	gint r;

	/* MacroHelper.GetNameBank */
	g_assert_cmpint(lf_name_generator_bank_for_race(LF_RACE_NONE), ==, LF_NAME_BANK_BRETON);
	g_assert_cmpint(lf_name_generator_bank_for_race(LF_RACE_ARGONIAN), ==, LF_NAME_BANK_IMPERIAL);
	for (r = LF_RACE_BRETON; r <= LF_RACE_KHAJIIT; r++)
		g_assert_cmpint(lf_name_generator_bank_for_race((LfRace)r), ==, r - 1);

	bytes = lf_tm4_namegen();
	namegen = lf_namegen_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	names = lf_name_generator_new(namegen);
	random = lf_random_new(7);

	/* the classic generator: the same seed gives the same name */
	lf_random_classic_seed(random, 99);
	first = lf_name_generator_first_name(names, LF_NAME_BANK_BRETON, LF_MOBILE_GENDER_MALE, random);
	lf_random_classic_seed(random, 99);
	again = lf_name_generator_first_name(names, LF_NAME_BANK_BRETON, LF_MOBILE_GENDER_MALE, random);
	g_assert_nonnull(first);
	g_assert_cmpstr(first, ==, again);
	g_assert_cmpuint(strlen(first), ==, 4);     /* two 2-letter parts */

	/* surnames: Bretons sets 4 + 5, Nords 0 + 1 + "sen", Redguards none */
	breton = lf_name_generator_full_name(names, LF_NAME_BANK_BRETON, LF_MOBILE_GENDER_FEMALE, random);
	g_assert_nonnull(strchr(breton, ' '));
	nord = lf_name_generator_full_name(names, LF_NAME_BANK_NORD, LF_MOBILE_GENDER_MALE, random);
	g_assert_true(g_str_has_suffix(nord, "sen"));
	redguard = lf_name_generator_full_name(names, LF_NAME_BANK_REDGUARD, LF_MOBILE_GENDER_FEMALE,
	                                       random);
	g_assert_null(strchr(redguard, ' '));
	g_assert_cmpuint(strlen(redguard), ==, 8);  /* 0 + 1 + 2 + 4 */

	/* the monster banks have no first names */
	g_assert_null(lf_name_generator_first_name(names, LF_NAME_BANK_MONSTER1,
	                                           LF_MOBILE_GENDER_MALE, random));
	g_assert_null(lf_name_generator_full_name(names, LF_NAME_BANK_MONSTER3,
	                                          LF_MOBILE_GENDER_MALE, random));
}

/* a NAMEGEN.DAT whose sets are all empty: no names, no crash */
static void
test_names_empty(void)
{
	g_autoptr(LfNamegenFile) namegen = NULL;
	g_autoptr(LfNameGenerator) names = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	GByteArray *b;
	guint bank;
	guint set;

	b = g_byte_array_new();
	lf_tw_zeros(b, LF_NAME_BANK_COUNT * LF_NAMEGEN_SETS_PER_BANK * 8);
	for (bank = 0; bank < LF_NAME_BANK_COUNT; bank++) {
		for (set = 0; set < LF_NAMEGEN_SETS_PER_BANK; set++)
			lf_tw_patch_u32(b, bank * 48 + set * 4, (guint32)b->len);
	}
	bytes = g_byte_array_free_to_bytes(b);
	namegen = lf_namegen_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	names = lf_name_generator_new(namegen);
	random = lf_random_new(1);
	g_assert_null(lf_name_generator_first_name(names, LF_NAME_BANK_BRETON, LF_MOBILE_GENDER_MALE,
	                                           random));
	g_assert_null(lf_name_generator_full_name(names, LF_NAME_BANK_NORD, LF_MOBILE_GENDER_MALE,
	                                          random));
}

/* ------------------------------------------------------------------ */
/* the questionnaire's data                                            */
/* ------------------------------------------------------------------ */

static void
test_answer_table(void)
{
	g_autoptr(GBytes) good = NULL;
	g_autoptr(GBytes) twice = NULL;
	g_autoptr(GBytes) none = NULL;
	g_autoptr(LfTables) known = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *source = NULL;
	g_autofree gchar *yaml = NULL;
	guint8 table[120];
	guint8 *data;
	gsize size;

	/* --- the scan finds the one table --- */
	good = lf_tm4_fall_exe_with_answers(1000);
	g_assert_cmpint(lf_chargen_data_find_answer_table(good, lf_tables_get_default(), &source), ==,
	                1000);
	g_assert_cmpstr(source, ==, "fall-exe scan");
	g_clear_pointer(&source, g_free);

	/* --- a known size is read at its offset --- */
	yaml = g_strdup_printf("provenance:\n  source: \"test\"\n  license: \"test\"\n"
	                       "data:\n  fall-exe:\n    - name: \"synthetic\"\n      size: %"
	                       G_GSIZE_FORMAT "\n      offset: 1000\n", g_bytes_get_size(good));
	known = lf_tables_new();
	g_assert_true(lf_tables_load_data(known, "class-questions", yaml, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_chargen_data_find_answer_table(good, known, &source), ==, 1000);
	g_assert_cmpstr(source, ==, "fall-exe synthetic");
	g_clear_pointer(&source, g_free);

	/* --- two tables are ambiguous, none is none --- */
	data = (guint8 *)g_bytes_get_data(good, &size);
	data = (guint8 *)g_memdup2(data, size);
	memcpy(data + 2000, data + 1000, 120);
	twice = g_bytes_new_take(data, size);
	g_assert_cmpint(lf_chargen_data_find_answer_table(twice, lf_tables_get_default(), NULL), ==, -1);
	none = lf_tm_fall_exe();
	g_assert_cmpint(lf_chargen_data_find_answer_table(none, lf_tables_get_default(), NULL), ==, -1);

	/* --- without FALL.EXE the table's fallback, which is DFU's table --- */
	g_assert_true(lf_chargen_data_load_answer_table(NULL, lf_tables_get_default(), table, &source,
	                                                &error));
	g_assert_no_error(error);
	g_assert_cmpstr(source, ==, "table");
	g_assert_cmpmem(table, 120, (const guint8 *)g_bytes_get_data(good, NULL) + 1000, 120);

	/* --- a broken fallback is an error --- */
	g_assert_false(lf_chargen_data_load_answer_table(NULL, known, table, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_question_text(
	Cg            *t,
	gconstpointer  data
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfTextRsc) text = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) first = NULL;
	g_auto(GStrv) last = NULL;

	(void)data;
	bytes = lf_tm4_text_rsc();
	text = lf_text_rsc_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	first = lf_chargen_data_class_question_lines(text, 0);
	g_assert_nonnull(first);
	g_assert_cmpuint(g_strv_length(first), ==, 5);
	g_assert_cmpstr(first[0], ==, "Invented class question 1, which goes on");
	g_assert_true(g_str_has_prefix(g_strstrip(first[2]), "a) take the first"));
	last = lf_chargen_data_class_question_lines(text, 39);
	g_assert_nonnull(last);
	g_assert_cmpstr(last[0], ==, "Invented class question 40, which goes on");
	g_assert_cmpuint(g_strv_length(last), ==, 5);
	g_assert_null(lf_chargen_data_class_question_lines(text, 40));
	g_assert_null(lf_chargen_data_class_question_lines(NULL, 0));
	(void)t;
}

/* ------------------------------------------------------------------ */
/* the flow                                                            */
/* ------------------------------------------------------------------ */

/* list class, biography by hand with the rich questionnaire, accept */
static void
test_flow_list_class(
	Cg            *t,
	gconstpointer  data
){
	g_autoptr(LfChargen) chargen = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *random_name = NULL;
	LfCharacterDocument *doc;
	guint q;

	(void)data;
	chargen = new_chargen(t);
	assert_step(chargen, LF_CHARGEN_STEP_RACE);
	g_assert_true(lf_chargen_get_session(chargen) == t->session);
	doc = lf_chargen_get_document(chargen);

	/* --- wrong steps and values are refused --- */
	g_assert_false(lf_chargen_select_gender(chargen, LF_MOBILE_GENDER_MALE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_chargen_select_race(chargen, LF_RACE_NONE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	to_biography(chargen, LF_RACE_BRETON, LF_TM_QUICK_CLASS_INDEX);
	g_assert_cmpint(doc->race, ==, LF_RACE_BRETON);
	g_assert_cmpint(doc->gender, ==, LF_MOBILE_GENDER_FEMALE);
	g_assert_cmpint(doc->class_index, ==, LF_TM_QUICK_CLASS_INDEX);
	g_assert_cmpstr(doc->career->name, ==, LF_TM_QUICK_CLASS);
	g_assert_false(doc->is_custom);
	g_assert_cmpuint(t->steps->len, ==, 4);
	g_assert_cmpstr((const gchar *)g_ptr_array_index(t->steps, 0), ==, "gender");
	g_assert_cmpstr((const gchar *)g_ptr_array_index(t->steps, 2), ==, "class-list");

	/* --- the rich biography, every first answer --- */
	g_assert_true(lf_chargen_choose_biography_method(chargen, TRUE, &error));
	g_assert_no_error(error);
	assert_step(chargen, LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS);
	g_assert_false(lf_chargen_answer_biography_question(chargen, 5, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	for (q = 0; q < LF_BIOG_QUESTION_COUNT; q++) {
		g_assert_cmpuint(lf_chargen_get_biography_question(chargen), ==, q);
		g_assert_true(lf_chargen_answer_biography_question(chargen, 0, &error));
		g_assert_no_error(error);
	}
	assert_step(chargen, LF_CHARGEN_STEP_NAME);
	g_assert_cmpint(doc->biography_index, ==, 0);
	g_assert_true(g_strv_contains((const gchar * const *)doc->biography_effects, "#5001 0"));
	g_assert_true(g_strv_contains((const gchar * const *)doc->biography_effects, "!5002 0"));
	g_assert_true(g_strv_contains((const gchar * const *)doc->biography_effects, "GP + 100"));
	g_assert_true(g_strv_contains((const gchar * const *)doc->biography_effects, "r1 +5"));
	/* the BIOG file's own backstory with %ra and %q1 */
	g_assert_nonnull(doc->backstory);
	g_assert_cmpstr(doc->backstory[0], ==, "Own story of Breton: found a coin.");
	/* the reputation note: merchants (%r2) higher, the rest unchanged */
	g_assert_cmpuint(t->messages->len, ==, 1);
	g_assert_cmpstr((const gchar *)g_ptr_array_index(t->messages, 0), ==,
	                "Commoners unchanged, merchants higher, scholars unchanged,\n"
	                "nobility unchanged, underworld unchanged.");

	/* --- the name --- */
	random_name = lf_chargen_random_name(chargen);
	g_assert_nonnull(random_name);
	g_assert_cmpuint(strlen(random_name), >, 3);
	g_assert_false(lf_chargen_set_name(chargen, "   ", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_chargen_set_name(chargen, "Bad\x01Name", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_chargen_set_name(chargen, "An extremely long name that goes on", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	to_summary(chargen, "  Aria Test  ");
	g_assert_cmpstr(doc->name, ==, "Aria Test");
	g_assert_cmpint(doc->face_index, ==, 3);
	g_assert_cmpint(doc->reflexes, ==, LF_REFLEXES_HIGH);
	g_assert_cmpint(doc->max_health, ==, 25 + doc->career->hit_points_per_level);

	/* --- the summary edits, then accept --- */
	g_assert_true(lf_chargen_set_name(chargen, "Aria", &error));
	g_assert_true(lf_chargen_set_face(chargen, 9, &error));
	g_assert_true(lf_chargen_select_reflexes(chargen, LF_REFLEXES_LOW, &error));
	g_assert_no_error(error);
	assert_step(chargen, LF_CHARGEN_STEP_SUMMARY);
	g_assert_cmpstr(doc->name, ==, "Aria");
	g_assert_cmpint(doc->face_index, ==, 9);
	g_assert_true(lf_chargen_accept(chargen, &error));
	g_assert_no_error(error);
	assert_step(chargen, LF_CHARGEN_STEP_DONE);
	g_assert_cmpuint(t->finished, ==, 1);
	g_assert_true(lf_character_document_validate(doc, &error));
	g_assert_no_error(error);

	/* finished: nothing more moves */
	g_assert_false(lf_chargen_back(chargen));
	g_assert_false(lf_chargen_accept(chargen, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* the CLASSES.DAT questionnaire: ten answers pick the class */
static void
test_flow_questionnaire(
	Cg            *t,
	gconstpointer  data
){
	g_autoptr(LfChargen) chargen = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) dat_bytes = NULL;
	g_autoptr(LfClassesDat) dat = NULL;
	g_autofree gchar *expected_message = NULL;
	guint tallies[3];
	guint seen[LF_CHARGEN_QUESTION_POOL];
	guint q;
	gint expected;

	(void)data;
	chargen = new_chargen(t);
	g_assert_true(lf_chargen_select_race(chargen, LF_RACE_KHAJIIT, &error));
	g_assert_true(lf_chargen_select_gender(chargen, LF_MOBILE_GENDER_MALE, &error));
	g_assert_true(lf_chargen_choose_class_method(chargen, TRUE, &error));
	g_assert_no_error(error);
	assert_step(chargen, LF_CHARGEN_STEP_CLASS_QUESTIONS);
	g_assert_false(lf_chargen_answer_class_question(chargen, 3, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* ten distinct questions; the paths of the fallback table (FALL.EXE
	 * of the fixture has none) counted on the side */
	memset(tallies, 0, sizeof(tallies));
	memset(seen, 0, sizeof(seen));
	for (q = 0; q < LF_CHARGEN_CLASS_QUESTION_COUNT; q++) {
		g_autofree gchar *path = NULL;
		guint index;
		guint answer;
		gint64 value;

		index = lf_chargen_question_index(chargen, q);
		g_assert_cmpuint(index, <, LF_CHARGEN_QUESTION_POOL);
		g_assert_cmpuint(seen[index]++, ==, 0);
		answer = q % 3;
		path = g_strdup_printf("answers/%u/%u", index, answer);
		g_assert_true(lf_tables_lookup_int(lf_tables_get_default(), "class-questions", path, &value));
		tallies[value]++;
		g_assert_cmpuint(lf_chargen_get_class_question(chargen), ==, q);
		g_assert_true(lf_chargen_answer_class_question(chargen, answer, &error));
		g_assert_no_error(error);
	}
	g_assert_cmpuint(lf_chargen_get_class_tally(chargen, 0), ==, tallies[0]);
	g_assert_cmpuint(lf_chargen_get_class_tally(chargen, 1), ==, tallies[1]);
	g_assert_cmpuint(lf_chargen_get_class_tally(chargen, 2), ==, tallies[2]);

	dat_bytes = lf_tm_classes_dat();
	dat = lf_classes_dat_new_from_bytes(dat_bytes, &error);
	g_assert_no_error(error);
	expected = lf_classes_dat_find_class(dat, tallies[0], tallies[1], tallies[2]);
	g_assert_cmpint(expected, >=, 0);
	/* the class is suggested and waits for Yes / No (EndQuestions) */
	assert_step(chargen, LF_CHARGEN_STEP_CLASS_QUESTIONS);
	g_assert_cmpint(lf_chargen_get_suggested_class(chargen), ==, expected);
	expected_message = g_strdup_printf("Invented class description %d.", expected);
	g_assert_cmpuint(t->messages->len, ==, 1);
	g_assert_cmpstr((const gchar *)g_ptr_array_index(t->messages, 0), ==, expected_message);
	g_assert_false(lf_chargen_answer_class_question(chargen, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_chargen_get_suggested_class(chargen), ==, expected);

	/* "No" turns the class down: the class list (DFU noClassIndex) */
	g_assert_true(lf_chargen_confirm_suggested_class(chargen, FALSE, &error));
	g_assert_no_error(error);
	assert_step(chargen, LF_CHARGEN_STEP_CLASS_LIST);
	g_assert_cmpint(lf_chargen_get_suggested_class(chargen), ==, -1);
	g_assert_false(lf_chargen_confirm_suggested_class(chargen, TRUE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* the questionnaire again: "Yes" takes the suggested class */
	g_assert_true(lf_chargen_back(chargen));
	assert_step(chargen, LF_CHARGEN_STEP_RACE);
	g_assert_true(lf_chargen_select_race(chargen, LF_RACE_KHAJIIT, &error));
	g_assert_true(lf_chargen_select_gender(chargen, LF_MOBILE_GENDER_MALE, &error));
	g_assert_true(lf_chargen_choose_class_method(chargen, TRUE, &error));
	g_assert_cmpint(lf_chargen_get_suggested_class(chargen), ==, -1);
	for (q = 0; q < LF_CHARGEN_CLASS_QUESTION_COUNT; q++)
		g_assert_true(lf_chargen_answer_class_question(chargen, q % 3, &error));
	g_assert_no_error(error);
	expected = lf_chargen_get_suggested_class(chargen);
	g_assert_cmpint(expected, >=, 0);
	g_assert_true(lf_chargen_confirm_suggested_class(chargen, TRUE, &error));
	g_assert_no_error(error);
	assert_step(chargen, LF_CHARGEN_STEP_BIOGRAPHY_METHOD);
	g_assert_cmpint(lf_chargen_get_document(chargen)->class_index, ==, expected);
	g_assert_cmpint(lf_chargen_get_suggested_class(chargen), ==, -1);

	/* back from the biography method is the class list */
	g_assert_true(lf_chargen_back(chargen));
	assert_step(chargen, LF_CHARGEN_STEP_CLASS_LIST);
}

/* a custom class: every refusal with its classic note, then success */
static void
test_flow_custom_class(
	Cg            *t,
	gconstpointer  data
){
	g_autoptr(LfChargen) chargen = NULL;
	g_autoptr(LfCareer) career = NULL;
	g_autoptr(GError) error = NULL;
	LfCharacterDocument *doc;
	LfChargenAdvantage entry;
	gint reputation[LF_SOCIAL_GROUP_COUNT] = { 5, -5, 0, 0, 0 };
	gint unbalanced[LF_SOCIAL_GROUP_COUNT] = { 5, 0, 0, 0, 0 };
	guint i;

	(void)data;
	chargen = new_chargen(t);
	doc = lf_chargen_get_document(chargen);
	g_assert_true(lf_chargen_select_race(chargen, LF_RACE_NORD, &error));
	g_assert_true(lf_chargen_select_gender(chargen, LF_MOBILE_GENDER_MALE, &error));
	g_assert_true(lf_chargen_choose_class_method(chargen, FALSE, &error));
	g_assert_true(lf_chargen_select_class(chargen, -1, &error));
	g_assert_no_error(error);
	assert_step(chargen, LF_CHARGEN_STEP_CUSTOM_CLASS);
	g_assert_true(doc->is_custom);

	career = lf_chargen_custom_career_new();
	g_assert_cmpint(career->hit_points_per_level, ==, 8);
	g_assert_cmpfloat(career->spell_point_multiplier_value, ==, 0.5);
	for (i = 0; i < 3; i++) {
		career->primary_skills[i] = (LfSkill)(22 + i);
		career->major_skills[i] = (LfSkill)(25 + i);
	}
	for (i = 0; i < 6; i++)
		career->minor_skills[i] = (LfSkill)(28 + i);

	/* --- no name (record 301) --- */
	g_assert_false(lf_chargen_set_custom_class(chargen, career, reputation, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpstr((const gchar *)g_ptr_array_index(t->messages, t->messages->len - 1), ==,
	                "Invented: name the class.");
	career->name = g_strdup("Tester");

	/* --- a skill twice (record 300) --- */
	career->minor_skills[5] = career->primary_skills[0];
	g_assert_false(lf_chargen_set_custom_class(chargen, career, reputation, &error));
	g_clear_error(&error);
	g_assert_cmpstr((const gchar *)g_ptr_array_index(t->messages, t->messages->len - 1), ==,
	                "Invented: pick all skills.");
	career->minor_skills[5] = (LfSkill)33;

	/* --- attributes that do not add up (record 302), or out of range --- */
	career->attributes[0] = 51;
	g_assert_false(lf_chargen_set_custom_class(chargen, career, reputation, &error));
	g_clear_error(&error);
	g_assert_cmpstr((const gchar *)g_ptr_array_index(t->messages, t->messages->len - 1), ==,
	                "Invented: spread the points.");
	career->attributes[0] = 80;
	career->attributes[1] = 20;
	g_assert_false(lf_chargen_set_custom_class(chargen, career, reputation, &error));
	g_clear_error(&error);
	career->attributes[0] = 75;
	career->attributes[1] = 25;

	/* --- the dagger in the red (record 306): 30 hp and two immunities --- */
	career->hit_points_per_level = 30;
	entry.kind = LF_CHARGEN_ADV_IMMUNITY;
	entry.option = 0;
	lf_chargen_advantage_apply(career, &entry);
	entry.option = 1;
	lf_chargen_advantage_apply(career, &entry);
	g_assert_cmpint(lf_chargen_custom_difficulty(career), ==, 22 + 20);
	g_assert_false(lf_chargen_set_custom_class(chargen, career, reputation, &error));
	g_clear_error(&error);
	g_assert_cmpstr((const gchar *)g_ptr_array_index(t->messages, t->messages->len - 1), ==,
	                "Invented: the dagger is red.");
	career->tolerances[LF_RESISTANCE_DISEASE] = LF_TOLERANCE_NORMAL;
	career->tolerances[LF_RESISTANCE_FIRE] = LF_TOLERANCE_NORMAL;
	career->hit_points_per_level = 2;
	g_assert_false(lf_chargen_set_custom_class(chargen, career, reputation, &error));
	g_clear_error(&error);
	career->hit_points_per_level = 10;

	/* --- the reputation box must balance (record 303) --- */
	g_assert_false(lf_chargen_set_custom_class(chargen, career, unbalanced, &error));
	g_clear_error(&error);
	g_assert_cmpstr((const gchar *)g_ptr_array_index(t->messages, t->messages->len - 1), ==,
	                "Invented: balance the reputation.");
	assert_step(chargen, LF_CHARGEN_STEP_CUSTOM_CLASS);

	/* --- accepted: acute hearing, resistance to fire, no steel --- */
	g_assert_true(lf_chargen_advantage_parse("acute-hearing", &entry));
	lf_chargen_advantage_apply(career, &entry);
	g_assert_true(lf_chargen_advantage_parse("resistance:fire", &entry));
	lf_chargen_advantage_apply(career, &entry);
	g_assert_true(lf_chargen_advantage_parse("forbidden-material:steel", &entry));
	lf_chargen_advantage_apply(career, &entry);
	g_assert_cmpint(lf_chargen_custom_difficulty(career), ==, 2 + 1 + 5 - 10);
	g_assert_true(lf_chargen_set_custom_class(chargen, career, reputation, &error));
	g_assert_no_error(error);
	assert_step(chargen, LF_CHARGEN_STEP_BIOGRAPHY_METHOD);
	g_assert_true(doc->is_custom);
	g_assert_cmpstr(doc->career->name, ==, "Tester");
	g_assert_true(doc->career != career);
	g_assert_cmpfloat_with_epsilon(doc->career->advancement_multiplier,
	                               0.3 + 2.7 * 10.0 / 52.0, 0.0001);
	g_assert_cmpint(doc->class_index, ==, 0);   /* no classic class shares a skill */
	g_assert_cmpint(doc->reputation[LF_SOCIAL_GROUP_COMMONERS], ==, 5);
	g_assert_cmpint(doc->reputation[LF_SOCIAL_GROUP_MERCHANTS], ==, -5);

	/* --- on to the end: rolls use the custom attributes --- */
	g_assert_true(lf_chargen_choose_biography_method(chargen, FALSE, &error));
	g_assert_true(lf_chargen_set_name(chargen, "Custom Hero", &error));
	g_assert_true(lf_chargen_set_face(chargen, 0, &error));
	g_assert_no_error(error);
	g_assert_cmpint(doc->starting_attributes[0], >=, 75);
	g_assert_cmpint(doc->starting_attributes[0], <=, 85);
	g_assert_cmpint(doc->max_health, ==, 25 + 10);
}

/* special advantages: costs both ways, conflicts, limits, nicks */
static void
test_advantages(void)
{
	g_autoptr(GError) error = NULL;
	LfChargenAdvantage list[8];
	LfChargenAdvantage candidate;
	guint kind;
	guint n;

	/* every entry's cost is what the difficulty reads back from the class */
	for (kind = 0; kind < LF_CHARGEN_ADV_COUNT; kind++) {
		guint options;
		gint option;

		options = lf_chargen_advantage_option_count((LfChargenAdvantageKind)kind);
		g_assert_nonnull(lf_chargen_advantage_label((LfChargenAdvantageKind)kind));
		for (option = options == 0 ? -1 : 0; option < (gint)options; option++) {
			g_autoptr(LfCareer) career = NULL;
			g_autofree gchar *nick = NULL;
			LfChargenAdvantage entry;
			LfChargenAdvantage parsed;

			entry.kind = (LfChargenAdvantageKind)kind;
			entry.option = option;
			career = lf_chargen_custom_career_new();
			lf_chargen_advantage_apply(career, &entry);
			g_assert_cmpint(lf_chargen_custom_difficulty(career), ==,
			                lf_chargen_advantage_cost(&entry));
			nick = option < 0 ? g_strdup(lf_chargen_advantage_nick(entry.kind))
			     : g_strdup_printf("%s:%s", lf_chargen_advantage_nick(entry.kind),
			                       lf_chargen_advantage_option_nick(entry.kind, option));
			g_assert_true(lf_chargen_advantage_parse(nick, &parsed));
			g_assert_cmpint(parsed.kind, ==, entry.kind);
			g_assert_cmpint(parsed.option, ==, entry.option);
			g_assert_cmpint(lf_chargen_advantage_is_disadvantage(entry.kind), ==,
			                lf_chargen_advantage_cost(&entry) < 0);
		}
	}
	g_assert_false(lf_chargen_advantage_parse("resistance", &candidate));
	g_assert_false(lf_chargen_advantage_parse("resistance:lava", &candidate));
	g_assert_false(lf_chargen_advantage_parse("acute-hearing:loud", &candidate));
	g_assert_false(lf_chargen_advantage_parse("flying", &candidate));

	/* costs DFU lists */
	g_assert_true(lf_chargen_advantage_parse("bonus-to-hit:daedra", &candidate));
	g_assert_cmpint(lf_chargen_advantage_cost(&candidate), ==, 3);
	g_assert_true(lf_chargen_advantage_parse("increased-magery:3", &candidate));
	g_assert_cmpint(lf_chargen_advantage_cost(&candidate), ==, 10);
	g_assert_true(lf_chargen_advantage_parse("forbidden-material:elven", &candidate));
	g_assert_cmpint(lf_chargen_advantage_cost(&candidate), ==, -9);

	/* conflicts: the same effect, a second magery, duplicates */
	n = 0;
	g_assert_true(lf_chargen_advantage_parse("resistance:fire", &list[n++]));
	g_assert_true(lf_chargen_advantage_parse("increased-magery:2", &list[n++]));
	g_assert_true(lf_chargen_advantage_parse("immunity:fire", &candidate));
	g_assert_false(lf_chargen_advantage_can_add(list, n, &candidate, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_chargen_advantage_parse("immunity:frost", &candidate));
	g_assert_true(lf_chargen_advantage_can_add(list, n, &candidate, NULL));
	g_assert_true(lf_chargen_advantage_parse("low-tolerance:fire", &candidate));
	g_assert_false(lf_chargen_advantage_can_add(list, n, &candidate, NULL));
	g_assert_true(lf_chargen_advantage_parse("increased-magery:3", &candidate));
	g_assert_false(lf_chargen_advantage_can_add(list, n, &candidate, NULL));
	g_assert_true(lf_chargen_advantage_parse("resistance:fire", &candidate));
	g_assert_false(lf_chargen_advantage_can_add(list, n, &candidate, NULL));
	g_assert_true(lf_chargen_advantage_parse("phobia:undead", &candidate));
	g_assert_true(lf_chargen_advantage_can_add(list, n, &candidate, NULL));

	/* seven per side */
	n = 0;
	g_assert_true(lf_chargen_advantage_parse("acute-hearing", &list[n++]));
	g_assert_true(lf_chargen_advantage_parse("athleticism", &list[n++]));
	g_assert_true(lf_chargen_advantage_parse("adrenaline-rush", &list[n++]));
	g_assert_true(lf_chargen_advantage_parse("expertise:axe", &list[n++]));
	g_assert_true(lf_chargen_advantage_parse("expertise:archery", &list[n]) == FALSE);
	g_assert_true(lf_chargen_advantage_parse("expertise:short-blade", &list[n++]));
	g_assert_true(lf_chargen_advantage_parse("resistance:shock", &list[n++]));
	g_assert_true(lf_chargen_advantage_parse("resistance:poison", &list[n++]));
	g_assert_true(lf_chargen_advantage_parse("resistance:magic", &candidate));
	g_assert_false(lf_chargen_advantage_can_add(list, n, &candidate, NULL));
	g_assert_true(lf_chargen_advantage_parse("phobia:daedra", &candidate));
	g_assert_true(lf_chargen_advantage_can_add(list, n, &candidate, NULL));

	/* the dagger's gauge */
	g_assert_cmpint(lf_chargen_custom_dagger_y(0), ==, 115);
	g_assert_cmpint(lf_chargen_custom_dagger_y(40), ==, 78);
	g_assert_cmpint(lf_chargen_custom_dagger_y(-12), ==, 156);
	g_assert_cmpint(lf_chargen_custom_dagger_y(400), ==, 46);
	g_assert_cmpint(lf_chargen_custom_dagger_y(-400), ==, 186);
}

/* the bonus attribute and skill rules, save/load roll, back */
static void
test_flow_points(
	Cg            *t,
	gconstpointer  data
){
	g_autoptr(LfChargen) chargen = NULL;
	g_autoptr(GError) error = NULL;
	LfCharacterDocument *doc;
	gint saved[LF_ATTRIBUTE_COUNT];
	gint pool;
	gint value;
	LfSkill primary;

	(void)data;
	chargen = new_chargen(t);
	doc = lf_chargen_get_document(chargen);
	to_biography(chargen, LF_RACE_WOOD_ELF, 2);
	g_assert_true(lf_chargen_choose_biography_method(chargen, FALSE, &error));
	g_assert_true(lf_chargen_set_name(chargen, "Pointy", &error));
	g_assert_false(lf_chargen_set_face(chargen, 10, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_chargen_set_face(chargen, 1, &error));
	assert_step(chargen, LF_CHARGEN_STEP_BONUS_STATS);

	/* rolled: class 50 + 0 .. 10, a 6 .. 14 pool */
	pool = doc->bonus_attribute_points;
	g_assert_cmpint(pool, >=, 6);
	g_assert_cmpint(pool, <=, 14);
	g_assert_cmpint(doc->starting_attributes[LF_ATTRIBUTE_LUCK], >=, 50);
	g_assert_cmpint(doc->starting_attributes[LF_ATTRIBUTE_LUCK], <=, 60);

	/* more than the pool, below the roll: refused, nothing changes */
	value = doc->working_attributes[LF_ATTRIBUTE_SPEED];
	g_assert_false(lf_chargen_add_attribute_points(chargen, LF_ATTRIBUTE_SPEED, pool + 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_chargen_add_attribute_points(chargen, LF_ATTRIBUTE_SPEED, -1, NULL));
	g_assert_cmpint(doc->working_attributes[LF_ATTRIBUTE_SPEED], ==, value);
	g_assert_true(lf_chargen_add_attribute_points(chargen, LF_ATTRIBUTE_SPEED, 2, NULL));
	g_assert_cmpint(doc->bonus_attribute_points, ==, pool - 2);
	g_assert_true(lf_chargen_add_attribute_points(chargen, LF_ATTRIBUTE_SPEED, -1, NULL));
	g_assert_cmpint(doc->working_attributes[LF_ATTRIBUTE_SPEED], ==, value + 1);

	/* next with points left: the classic note (record 14) */
	g_assert_false(lf_chargen_next(chargen, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpstr((const gchar *)g_ptr_array_index(t->messages, t->messages->len - 1), ==,
	                "Invented: spend every bonus point.");

	/* save a roll, reroll, load it back */
	g_assert_false(lf_chargen_load_roll(chargen, NULL));
	g_assert_true(lf_chargen_save_roll(chargen, NULL));
	memcpy(saved, doc->working_attributes, sizeof(saved));
	g_assert_true(lf_chargen_reroll_attributes(chargen, NULL));
	g_assert_true(lf_chargen_load_roll(chargen, NULL));
	g_assert_cmpmem(saved, sizeof(saved), doc->working_attributes, sizeof(saved));

	/* back to the face keeps the roll; the same class is not rolled again */
	g_assert_true(lf_chargen_back(chargen));
	assert_step(chargen, LF_CHARGEN_STEP_FACE);
	g_assert_true(lf_chargen_set_face(chargen, 2, NULL));
	g_assert_cmpmem(saved, sizeof(saved), doc->working_attributes, sizeof(saved));

	/* --- skills --- */
	spend_attributes(chargen);
	g_assert_true(lf_chargen_next(chargen, &error));
	g_assert_no_error(error);
	assert_step(chargen, LF_CHARGEN_STEP_BONUS_SKILLS);
	primary = doc->career->primary_skills[0];
	g_assert_cmpint(doc->starting_skills[primary], >=, 28);
	g_assert_cmpint(doc->starting_skills[primary], <=, 31);
	g_assert_cmpint(doc->starting_skills[doc->career->minor_skills[5]], >=, 13);
	g_assert_cmpint(doc->starting_skills[LF_SKILL_RUNNING], >=, 3);
	g_assert_cmpint(doc->starting_skills[LF_SKILL_RUNNING], <=, 6);
	g_assert_cmpint(lf_chargen_get_skill_pool(chargen, LF_CHARGEN_GROUP_PRIMARY), ==, 6);
	g_assert_false(lf_chargen_add_skill_points(chargen, LF_SKILL_RUNNING, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_chargen_add_skill_points(chargen, primary, 7, NULL));
	g_assert_false(lf_chargen_add_skill_points(chargen, primary, -1, NULL));
	g_assert_true(lf_chargen_add_skill_points(chargen, primary, 6, NULL));
	g_assert_cmpint(lf_chargen_get_skill_pool(chargen, LF_CHARGEN_GROUP_PRIMARY), ==, 0);
	g_assert_cmpint(lf_chargen_skill_group(chargen, doc->career->minor_skills[2]), ==,
	                LF_CHARGEN_GROUP_MINOR);
	g_assert_false(lf_chargen_next(chargen, NULL));
	g_assert_true(lf_chargen_add_skill_points(chargen, doc->career->major_skills[2], 6, NULL));
	g_assert_true(lf_chargen_add_skill_points(chargen, doc->career->minor_skills[4], 6, NULL));
	g_assert_false(lf_chargen_add_skill_points(chargen, doc->career->major_skills[1], 1, NULL));

	/* back and forward keeps the skills (they were rolled already) */
	value = doc->working_skills[primary];
	g_assert_true(lf_chargen_next(chargen, NULL));
	g_assert_true(lf_chargen_back(chargen));
	g_assert_true(lf_chargen_back(chargen));
	g_assert_true(lf_chargen_next(chargen, NULL));
	assert_step(chargen, LF_CHARGEN_STEP_BONUS_SKILLS);
	g_assert_cmpint(doc->working_skills[primary], ==, value);
}

/* every cancel branch of the wizard */
static void
test_flow_back(
	Cg            *t,
	gconstpointer  data
){
	g_autoptr(LfChargen) chargen = NULL;

	(void)data;
	chargen = new_chargen(t);
	g_assert_false(lf_chargen_back(chargen));
	g_assert_cmpuint(t->cancelled, ==, 1);
	assert_step(chargen, LF_CHARGEN_STEP_RACE);

	g_assert_true(lf_chargen_select_race(chargen, LF_RACE_DARK_ELF, NULL));
	g_assert_true(lf_chargen_back(chargen));
	assert_step(chargen, LF_CHARGEN_STEP_RACE);
	g_assert_cmpint(lf_chargen_get_document(chargen)->race, ==, LF_RACE_NONE);

	to_biography(chargen, LF_RACE_DARK_ELF, 4);
	g_assert_true(lf_chargen_back(chargen));
	assert_step(chargen, LF_CHARGEN_STEP_CLASS_LIST);
	g_assert_true(lf_chargen_back(chargen));
	assert_step(chargen, LF_CHARGEN_STEP_RACE);

	to_biography(chargen, LF_RACE_DARK_ELF, 4);
	g_assert_true(lf_chargen_choose_biography_method(chargen, TRUE, NULL));
	g_assert_true(lf_chargen_back(chargen));
	assert_step(chargen, LF_CHARGEN_STEP_BIOGRAPHY_METHOD);
	g_assert_true(lf_chargen_choose_biography_method(chargen, FALSE, NULL));
	assert_step(chargen, LF_CHARGEN_STEP_NAME);
	g_assert_true(lf_chargen_back(chargen));
	assert_step(chargen, LF_CHARGEN_STEP_BIOGRAPHY_METHOD);
	g_assert_true(lf_chargen_choose_biography_method(chargen, FALSE, NULL));
	to_summary(chargen, "Back Tester");
	g_assert_true(lf_chargen_back(chargen));     /* the summary's restart */
	assert_step(chargen, LF_CHARGEN_STEP_RACE);

	/* gender -> race, class method -> gender, questions -> method */
	g_assert_true(lf_chargen_select_race(chargen, LF_RACE_REDGUARD, NULL));
	g_assert_true(lf_chargen_select_gender(chargen, LF_MOBILE_GENDER_MALE, NULL));
	g_assert_true(lf_chargen_choose_class_method(chargen, TRUE, NULL));
	g_assert_true(lf_chargen_back(chargen));
	assert_step(chargen, LF_CHARGEN_STEP_CLASS_METHOD);
	g_assert_true(lf_chargen_back(chargen));
	assert_step(chargen, LF_CHARGEN_STEP_GENDER);
	g_assert_true(lf_chargen_choose_class_method(chargen, FALSE, NULL) == FALSE);
	g_assert_true(lf_chargen_select_gender(chargen, LF_MOBILE_GENDER_FEMALE, NULL));
	g_assert_true(lf_chargen_choose_class_method(chargen, FALSE, NULL));
	g_assert_true(lf_chargen_select_class(chargen, -1, NULL));
	g_assert_true(lf_chargen_back(chargen));
	assert_step(chargen, LF_CHARGEN_STEP_CLASS_LIST);
	g_assert_false(lf_chargen_get_document(chargen)->is_custom);
	g_assert_false(lf_chargen_select_class(chargen, 99, NULL));
}

/* start.skip-chargen: deterministic per seed, valid, finished */
static void
test_roll_random(
	Cg            *t,
	gconstpointer  data
){
	g_autoptr(LfChargen) first = NULL;
	g_autoptr(LfChargen) second = NULL;
	g_autoptr(LfSession) other = NULL;
	g_autoptr(GError) error = NULL;
	LfCharacterDocument *a;
	LfCharacterDocument *b;

	(void)data;
	first = new_chargen(t);
	a = lf_chargen_roll_random(first, &error);
	g_assert_no_error(error);
	g_assert_nonnull(a);
	g_assert_true(a == lf_chargen_get_document(first));
	assert_step(first, LF_CHARGEN_STEP_DONE);
	g_assert_cmpuint(t->finished, ==, 1);
	g_assert_true(lf_character_document_validate(a, &error));
	g_assert_no_error(error);
	g_assert_cmpint(a->reflexes, ==, LF_REFLEXES_AVERAGE);
	g_assert_false(a->is_custom);

	/* the same seed, the same character */
	other = lf_ts_world_new_session(&t->world);
	second = lf_chargen_new(other);
	b = lf_chargen_roll_random(second, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(a->name, ==, b->name);
	g_assert_cmpint(a->race, ==, b->race);
	g_assert_cmpint(a->class_index, ==, b->class_index);
	g_assert_cmpmem(a->working_attributes, sizeof(a->working_attributes), b->working_attributes,
	                sizeof(b->working_attributes));
}

/* ------------------------------------------------------------------ */
/* the document and the player                                         */
/* ------------------------------------------------------------------ */

/* a finished document by hand */
static LfCharacterDocument *
make_document(Cg *t)
{
	LfCharacterDocument *doc;
	GPtrArray *classes;
	guint i;

	classes = lf_session_get_classes(t->session);
	doc = lf_character_document_new();
	doc->race = LF_RACE_HIGH_ELF;
	doc->gender = LF_MOBILE_GENDER_FEMALE;
	lf_character_document_set_career(doc, (LfCareer *)g_ptr_array_index(classes, 1), 1, FALSE);
	lf_character_document_set_name(doc, "Made By Hand");
	doc->face_index = 4;
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		doc->starting_attributes[i] = 50 + (gint)i;
		doc->working_attributes[i] = 52 + (gint)i;
	}
	for (i = 0; i < LF_SKILL_COUNT; i++) {
		doc->starting_skills[i] = 4;
		doc->working_skills[i] = 5 + (gint)(i % 7);
	}
	doc->reflexes = LF_REFLEXES_VERY_LOW;
	doc->max_health = 37;
	doc->reputation[LF_SOCIAL_GROUP_SCHOLARS] = 3;
	return doc;
}

static void
test_document_validate(
	Cg            *t,
	gconstpointer  data
){
	g_autoptr(LfCharacterDocument) doc = NULL;
	g_autoptr(LfCharacterDocument) empty = NULL;
	g_autoptr(GError) error = NULL;
	gint saved;

	(void)data;
	empty = lf_character_document_new();
	g_assert_false(lf_character_document_validate(empty, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	doc = make_document(t);
	g_assert_true(lf_character_document_validate(doc, &error));
	g_assert_no_error(error);

#define REFUSED(statement, restore) \
	G_STMT_START { \
		statement; \
		g_assert_false(lf_character_document_validate(doc, &error)); \
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA); \
		g_clear_error(&error); \
		restore; \
		g_assert_true(lf_character_document_validate(doc, NULL)); \
	} G_STMT_END

	REFUSED(doc->race = (LfRace)9, doc->race = LF_RACE_HIGH_ELF);
	REFUSED(doc->gender = LF_MOBILE_GENDER_UNSPECIFIED, doc->gender = LF_MOBILE_GENDER_FEMALE);
	REFUSED(doc->class_index = 18, doc->class_index = 1);
	REFUSED(lf_character_document_set_name(doc, ""), lf_character_document_set_name(doc, "A"));
	REFUSED(lf_character_document_set_name(doc, " padded"), lf_character_document_set_name(doc, "A"));
	REFUSED(doc->face_index = 10, doc->face_index = 0);
	saved = doc->working_attributes[3];
	REFUSED(doc->working_attributes[3] = 101, doc->working_attributes[3] = saved);
	REFUSED(doc->working_attributes[3] = 40, doc->working_attributes[3] = saved);
	REFUSED(doc->working_skills[5] = 101, doc->working_skills[5] = 10);
	REFUSED(doc->bonus_attribute_points = 2, doc->bonus_attribute_points = 0);
	REFUSED(doc->reflexes = (LfReflexes)5, doc->reflexes = LF_REFLEXES_AVERAGE);
	REFUSED(doc->max_health = -1, doc->max_health = 0);
	REFUSED(doc->reputation[0] = 101, doc->reputation[0] = 0);
	REFUSED(lf_character_document_set_career(doc, NULL, 1, FALSE),
	        lf_character_document_set_career(doc,
	            (LfCareer *)g_ptr_array_index(lf_session_get_classes(t->session), 1), 1, FALSE));
#undef REFUSED

	/* create_player refuses an unfinished record */
	doc->bonus_attribute_points = 1;
	g_assert_null(lf_character_document_create_player(doc, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* the count of items of @group in the player's inventory */
static guint
count_group(
	LfPlayer    *player,
	LfItemGroup  group
){
	LfItemCollection *items;
	guint count;
	guint i;

	items = lf_entity_get_items(LF_ENTITY(player));
	count = 0;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		if (lf_item_get_group(lf_item_collection_get_item(items, i)) == group)
			count++;
	}
	return count;
}

static void
test_create_player(
	Cg            *t,
	gconstpointer  data
){
	g_autoptr(LfCharacterDocument) doc = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfPlayer) torches = NULL;
	g_autoptr(GError) error = NULL;
	LfEntity *entity;
	const gchar *effects[] = {
		"GP + 100", "IT 3 0 1", "RP 5", "r1 +5", "rf12 +5", "FT 3", "MR 2", "TH 4", "RD 1",
		"RR 2", "AE 1", "#5001 0", "22 +6", "22 +6", "XX 9", "IT 99 0 0", NULL
	};
	guint i;
	guint weapons;

	(void)data;
	doc = make_document(t);
	lf_character_document_set_biography(doc, effects, NULL);
	player = lf_character_document_create_player(doc, t->session, &error);
	g_assert_no_error(error);
	g_assert_nonnull(player);
	entity = LF_ENTITY(player);

	/* AssignCharacter */
	g_assert_cmpstr(lf_entity_get_name(entity), ==, "Made By Hand");
	g_assert_cmpint(lf_entity_get_gender(entity), ==, LF_MOBILE_GENDER_FEMALE);
	g_assert_cmpint(lf_entity_get_level(entity), ==, 1);
	g_assert_cmpint(lf_entity_get_max_health(entity), ==, 37);
	g_assert_cmpint(lf_entity_get_health(entity), ==, 37);
	g_assert_cmpint(lf_entity_get_load_id(entity), ==, LF_ENTITY_PLAYER_LOAD_ID);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		g_assert_cmpint(lf_entity_get_permanent_attribute(entity, (LfAttribute)i), ==, 52 + (gint)i);
	g_assert_cmpint(lf_entity_get_max_fatigue(entity), ==, (52 + 56) * 64);
	g_assert_cmpint(lf_entity_get_fatigue(entity), ==, lf_entity_get_max_fatigue(entity));
	g_assert_cmpint(lf_entity_get_magicka(entity), ==, lf_entity_get_max_magicka(entity));
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_MEDICAL), ==, 5);
	g_assert_cmpint(lf_entity_get_skill(entity, (LfSkill)22), ==, 5 + 22 % 7 + 12);
	g_assert_cmpstr(lf_entity_get_career(entity)->name, ==, LF_TM_QUICK_CLASS);
	g_assert_true(lf_entity_get_career(entity) != doc->career);
	g_assert_cmpint(lf_player_get_race(player), ==, LF_RACE_HIGH_ELF);
	g_assert_cmpint(lf_player_get_face_index(player), ==, 4);
	g_assert_cmpint(lf_player_get_reflexes(player), ==, LF_REFLEXES_VERY_LOW);

	/* biography effects */
	g_assert_cmpint(lf_player_get_reputation(player, LF_SOCIAL_GROUP_SCHOLARS), ==, 3);
	g_assert_cmpint(lf_player_get_reputation(player, LF_SOCIAL_GROUP_MERCHANTS), ==, 5);
	g_assert_cmpint(lf_player_get_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_RESIST_POISON),
	                ==, 5);
	g_assert_cmpint(lf_player_get_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_FATIGUE), ==, 3);
	g_assert_cmpint(lf_player_get_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_RESIST_MAGIC),
	                ==, 2);
	g_assert_cmpint(lf_player_get_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_AVOID_HIT), ==,
	                4);
	g_assert_cmpint(lf_player_get_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_RESIST_DISEASE),
	                ==, 1);
	g_assert_cmpint(lf_player_get_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_REACTION), ==, 2);

	/* gold: the biography's 100, then the starting 100 */
	g_assert_cmpint(lf_entity_get_gold(entity), ==, 200);

	/* the class weapon (Spellsword: a saber) and the biography's steel dagger */
	weapons = count_group(player, LF_ITEM_GROUP_WEAPONS);
	g_assert_cmpuint(weapons, ==, 2);
	g_assert_cmpuint(count_group(player, LF_ITEM_GROUP_MISC_ITEMS), >=, 1);   /* spellbook */

	/* the starting level-up skill sum follows the final skills */
	g_assert_cmpint(lf_player_get_starting_level_up_skill_sum(player), ==,
	                lf_player_get_level_up_skill_sum(player));

	/* GP - clamps at zero before the starting gold; torches from items */
	{
		const gchar *poor[] = { "GP -1000", NULL };

		lf_character_document_set_biography(doc, poor, NULL);
		g_object_set(lf_session_get_config(t->session), "enhancements-player-torch-from-items",
		             TRUE, NULL);
		torches = lf_character_document_create_player(doc, t->session, &error);
		g_assert_no_error(error);
		g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(torches)), ==, 100);
		g_assert_cmpuint(count_group(torches, LF_ITEM_GROUP_USELESS_ITEMS2), ==, 5);
	}
}

/* character-created and the new game with the created character */
static gboolean
on_created(
	LfHookEvent *event,
	gpointer     user_data
){
	g_free(*(gchar **)user_data);
	*(gchar **)user_data = g_strdup_printf("%s/%s/%s",
		lf_hook_event_get_string(event, "name"),
		lf_hook_event_get_string(event, "race"),
		lf_hook_event_get_string(event, "class"));
	return FALSE;
}

static void
test_new_game(
	Cg            *t,
	gconstpointer  data
){
	g_autoptr(LfChargen) chargen = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *created = NULL;
	g_autofree gchar *expected = NULL;
	LfCharacterDocument *doc;
	LfPlayer *player;

	(void)data;
	chargen = new_chargen(t);
	doc = lf_chargen_roll_random(chargen, &error);
	g_assert_no_error(error);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_CHARACTER_CREATED, on_created, &created, NULL, 0);
	options = lf_new_game_options_new_from_config(t->world.config);
	lf_new_game_options_set_character(options, doc);
	g_assert_true(lf_new_game_start(t->session, options, &error));
	g_assert_no_error(error);
	player = lf_session_get_player(t->session);
	g_assert_nonnull(player);
	g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(player)), ==, doc->name);
	g_assert_cmpstr(lf_session_get_player_name(t->session), ==, doc->name);
	g_assert_cmpstr(lf_session_get_player_class(t->session), ==, doc->career->name);
	g_assert_cmpint(lf_player_get_race(player), ==, doc->race);
	expected = g_strdup_printf("%s/%s/%s", doc->name, lf_enum_to_nick(LF_TYPE_RACE, doc->race),
	                           doc->career->name);
	g_assert_cmpstr(created, ==, expected);
}

/*
 * test_path_page:
 * M11 (U11.4): the path page's choices.  Off by default (no page, only
 * the configured leveling); refused before the reflexes; with the
 * options the document takes them and the new game's character has
 * them (LfMastery).
 */
static void
test_path_page(
	Cg            *t,
	gconstpointer  data
){
	g_autoptr(LfChargen) chargen = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	LfCharacterDocument *doc;
	LfMastery *mastery;

	(void)data;
	chargen = new_chargen(t);
	g_assert_false(lf_chargen_has_path_page(chargen));
	doc = lf_chargen_get_document(chargen);
	g_assert_cmpint(doc->leveling, ==, LF_LEVELING_MODE_CLASSIC);
	g_assert_cmpint(doc->specialisation, ==, LF_SPECIALISATION_NONE);

	/* not before the reflexes */
	g_assert_false(lf_chargen_set_path(chargen, LF_LEVELING_MODE_CLASSIC, LF_SPECIALISATION_NONE,
	                                   &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	to_biography(chargen, LF_RACE_BRETON, LF_TM_QUICK_CLASS_INDEX);
	g_assert_true(lf_chargen_choose_biography_method(chargen, FALSE, &error));
	g_assert_no_error(error);
	to_summary(chargen, "Pathfinder");

	/* the options off: only the configured mode, no school */
	g_assert_true(lf_chargen_set_path(chargen, LF_LEVELING_MODE_CLASSIC, LF_SPECIALISATION_NONE,
	                                  &error));
	g_assert_no_error(error);
	g_assert_false(lf_chargen_set_path(chargen, LF_LEVELING_MODE_REMASTERED,
	                                   LF_SPECIALISATION_NONE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	g_assert_false(lf_chargen_set_path(chargen, LF_LEVELING_MODE_CLASSIC,
	                                   LF_SPECIALISATION_ILLUSION, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	g_assert_false(lf_chargen_set_path(chargen, (LfLevelingMode)7, LF_SPECIALISATION_NONE,
	                                   &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(doc->leveling, ==, LF_LEVELING_MODE_CLASSIC);

	/* the options on: the page and both choices */
	g_object_set(t->world.config, "progression-leveling-choice", TRUE,
	             "progression-specialisations", TRUE, NULL);
	g_assert_true(lf_chargen_has_path_page(chargen));
	g_assert_true(lf_chargen_set_path(chargen, LF_LEVELING_MODE_REMASTERED,
	                                  LF_SPECIALISATION_DESTRUCTION, &error));
	g_assert_no_error(error);
	g_assert_cmpint(doc->leveling, ==, LF_LEVELING_MODE_REMASTERED);
	g_assert_cmpint(doc->specialisation, ==, LF_SPECIALISATION_DESTRUCTION);
	g_assert_true(lf_chargen_accept(chargen, &error));
	g_assert_no_error(error);

	/* the new game's character */
	options = lf_new_game_options_new_from_config(t->world.config);
	lf_new_game_options_set_character(options, doc);
	g_assert_true(lf_new_game_start(t->session, options, &error));
	g_assert_no_error(error);
	mastery = lf_mastery_get_for_session(t->session);
	g_assert_nonnull(mastery);
	g_assert_cmpint(lf_mastery_get_leveling(mastery), ==, LF_LEVELING_MODE_REMASTERED);
	g_assert_cmpint(lf_mastery_get_specialisation(mastery), ==, LF_SPECIALISATION_DESTRUCTION);
	g_assert_cmpint(lf_player_get_leveling(lf_session_get_player(t->session)), ==,
	                LF_LEVELING_MODE_REMASTERED);
	g_assert_cmpint(lf_progression_get_leveling(lf_session_get_progression(t->session)), ==,
	                LF_LEVELING_MODE_REMASTERED);

	/* a quick start after it is the configured mode again */
	g_clear_pointer(&options, lf_new_game_options_free);
	g_object_set(t->world.config, "progression-leveling", LF_LEVELING_MODE_CLASSIC, NULL);
	options = lf_new_game_options_new_from_config(t->world.config);
	g_assert_true(lf_new_game_start(t->session, options, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_mastery_get_leveling(mastery), ==, LF_LEVELING_MODE_CLASSIC);
	g_assert_cmpint(lf_mastery_get_specialisation(mastery), ==, LF_SPECIALISATION_NONE);
}

/* ------------------------------------------------------------------ */
/* missing data                                                        */
/* ------------------------------------------------------------------ */

static void
drop_optional(const gchar *arena2)
{
	guint i;

	remove_file(arena2, "CLASSES.DAT");
	remove_file(arena2, "NAMEGEN.DAT");
	remove_file(arena2, "TEXT.RSC");
	for (i = 0; i < 18; i++) {
		g_autofree gchar *name = lf_biog_file_get_filename(i, 0);

		remove_file(arena2, name);
	}
}

static void
test_missing_optional(void)
{
	Cg t;
	g_autoptr(LfChargen) chargen = NULL;
	g_autoptr(GError) error = NULL;
	LfCharacterDocument *doc;

	memset(&t, 0, sizeof(t));
	cg_setup_with(&t, drop_optional);
	chargen = new_chargen(&t);
	doc = lf_chargen_get_document(chargen);
	g_assert_true(lf_chargen_select_race(chargen, LF_RACE_BRETON, NULL));
	g_assert_true(lf_chargen_select_gender(chargen, LF_MOBILE_GENDER_MALE, NULL));

	/* no CLASSES.DAT: no questionnaire */
	g_assert_false(lf_chargen_choose_class_method(chargen, TRUE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	assert_step(chargen, LF_CHARGEN_STEP_CLASS_METHOD);
	g_assert_true(lf_chargen_choose_class_method(chargen, FALSE, NULL));
	g_assert_true(lf_chargen_select_class(chargen, 3, NULL));

	/* no BIOG: not by hand; at random an empty biography */
	g_assert_false(lf_chargen_choose_biography_method(chargen, TRUE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_chargen_choose_biography_method(chargen, FALSE, &error));
	g_assert_no_error(error);
	g_assert_true(doc->biography_effects == NULL || doc->biography_effects[0] == NULL);
	g_assert_true(doc->backstory == NULL || doc->backstory[0] == NULL);

	/* no NAMEGEN: no random names, a random character still gets one */
	g_assert_null(lf_chargen_random_name(chargen));
	to_summary(chargen, "Plain");
	g_assert_true(lf_chargen_accept(chargen, &error));
	g_assert_no_error(error);
	{
		g_autoptr(LfChargen) random = lf_chargen_new(t.session);
		LfCharacterDocument *rolled;

		rolled = lf_chargen_roll_random(random, &error);
		g_assert_no_error(error);
		g_assert_true(g_str_has_suffix(rolled->name, "Adventurer"));
	}
	g_clear_object(&chargen);
	cg_teardown(&t, NULL);
}

static void
drop_classes(const gchar *arena2)
{
	guint i;

	for (i = 0; i < 19; i++) {
		g_autofree gchar *name = g_strdup_printf("CLASS%02u.CFG", i);

		remove_file(arena2, name);
	}
}

static void
test_missing_classes(void)
{
	Cg t;
	g_autoptr(LfChargen) chargen = NULL;
	g_autoptr(GError) error = NULL;

	memset(&t, 0, sizeof(t));
	cg_setup_with(&t, drop_classes);
	chargen = lf_chargen_new(t.session);
	g_assert_false(lf_chargen_load_data(chargen, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_chargen_roll_random(chargen, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_false(lf_chargen_select_race(chargen, LF_RACE_BRETON, &error));
	g_assert_nonnull(error);
	g_clear_object(&chargen);
	cg_teardown(&t, NULL);
}

/* two variants of the class's BIOG: one is picked, from the seed */
static void
test_biography_variants(
	Cg            *t,
	gconstpointer  data
){
	g_autoptr(LfChargen) chargen = NULL;
	g_autofree gchar *plain = NULL;
	g_autoptr(GArray) variants = NULL;

	(void)data;
	plain = lf_tm4_biog(1);
	write_file(t->world.arena2, "BIOG01T3.TXT", plain);
	chargen = new_chargen(t);
	variants = lf_chargen_data_biography_variants(chargen, 1);
	g_assert_cmpuint(variants->len, ==, 2);
	g_assert_cmpint(g_array_index(variants, gint, 1), ==, 3);
	to_biography(chargen, LF_RACE_BRETON, 1);
	g_assert_true(lf_chargen_choose_biography_method(chargen, FALSE, NULL));
	g_assert_true(lf_chargen_get_document(chargen)->biography_index == 0 ||
	              lf_chargen_get_document(chargen)->biography_index == 3);
}

/* ------------------------------------------------------------------ */
/* the windows                                                         */
/* ------------------------------------------------------------------ */

typedef struct {
	Cg           cg;
	LfUiManager *ui;
	LfChargen   *chargen;
} Win;

static void
win_setup(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	cg_setup(&t->cg, data);
	t->ui = lf_ui_manager_new(t->cg.world.config, t->cg.world.hooks);
	t->chargen = new_chargen(&t->cg);
	g_assert_nonnull(lf_chargen_windows_install(t->ui, t->chargen, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(t->ui, 320, 200);
}

static void
win_teardown(
	Win           *t,
	gconstpointer  data
){
	lf_chargen_windows_uninstall(t->ui);
	g_clear_object(&t->ui);
	g_clear_object(&t->chargen);
	cg_teardown(&t->cg, data);
}

static LfUiFrame *
frame_of(
	Win         *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	return frame;
}

static gboolean
visible(
	Win         *t,
	const gchar *name
){
	return lf_ui_frame_is_visible(frame_of(t, name));
}

static void
click(
	Win         *t,
	const gchar *name
){
	LfUiFrame *frame;

	lf_ui_manager_layout(t->ui, 320, 200);
	frame = frame_of(t, name);
	g_assert_true(LF_IS_UI_BUTTON(frame));
	if (!lf_ui_frame_is_visible(frame))
		g_error("%s is not visible", name);
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame), 0));
}

/* a pointer click at virtual coordinates (scale 1 without a skin) */
static void
click_at(
	Win    *t,
	gfloat  x,
	gfloat  y
){
	lf_ui_manager_layout(t->ui, 320, 200);
	lf_ui_manager_pointer_move(t->ui, x, y);
	g_assert_true(lf_ui_manager_pointer_button(t->ui, 0, TRUE, x, y));
	g_assert_true(lf_ui_manager_pointer_button(t->ui, 0, FALSE, x, y));
}

static const gchar *
text_of(
	Win         *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = frame_of(t, name);
	if (LF_IS_UI_BUTTON(frame))
		return lf_ui_button_get_text(LF_UI_BUTTON(frame));
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame));
}

static void
key(
	Win         *t,
	const gchar *name
){
	g_assert_true(lf_ui_manager_key(t->ui, name, TRUE));
	lf_ui_manager_key(t->ui, name, FALSE);
}

static void
count_sound(gpointer user_data)
{
	(*(guint *)user_data)++;
}

/* the message box is up: read it and close it with a click */
static gchar *
take_message(Win *t)
{
	gchar *text;

	g_assert_true(visible(t, "ChargenWindowMessage"));
	text = g_strdup(text_of(t, "ChargenWindowMessageText"));
	click(t, "ChargenWindowMessage");
	g_assert_false(visible(t, "ChargenWindowMessage"));
	return text;
}

static void
test_windows_install(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	static const gchar * const panes[] = {
		"ChargenWindowRace", "ChargenWindowGender", "ChargenWindowClassMethod",
		"ChargenWindowClassQuestions", "ChargenWindowClassList", "ChargenWindowCustomClass",
		"ChargenWindowBiographyMethod", "ChargenWindowBiographyQuestions", "ChargenWindowName",
		"ChargenWindowFace", "ChargenWindowBonusStats", "ChargenWindowBonusSkills",
		"ChargenWindowReflexes", "ChargenWindowSummary"
	};
	guint i;

	(void)data;
	g_assert_true(visible(t, LF_UI_CHARGEN_WINDOW_NAME));
	for (i = 0; i < G_N_ELEMENTS(panes); i++)
		g_assert_cmpint(visible(t, panes[i]), ==, i == 0);
	g_assert_cmpint(lf_ui_frame_get_strata(frame_of(t, LF_UI_CHARGEN_WINDOW_NAME)), ==,
	                LF_UI_STRATA_FULLSCREEN);
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(frame_of(t, "ChargenWindowRace"))), ==,
	                "classic:TMAP00I0.IMG");
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(frame_of(t, "ChargenWindowSummary"))),
	                ==, "classic:CHAR04I0.IMG");

	/* without art the provinces are buttons with the race names */
	g_assert_true(visible(t, "ChargenWindowRaceButton1"));
	g_assert_cmpstr(text_of(t, "ChargenWindowRaceButton1"), ==, "Breton");

	/* once per manager; uninstalling twice is fine */
	g_assert_null(lf_chargen_windows_install(t->ui, t->chargen, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	lf_chargen_windows_uninstall(t->ui);
	g_assert_null(lf_ui_manager_get_frame(t->ui, LF_UI_CHARGEN_WINDOW_NAME));
	lf_chargen_windows_uninstall(t->ui);
	g_clear_error(&error);
	g_assert_nonnull(lf_chargen_windows_install(t->ui, t->chargen, &error));
	g_assert_no_error(error);
}

/* the whole creation with clicks and keys */
static void
test_windows_flow(
	Win           *t,
	gconstpointer  data
){
	g_autofree gchar *message = NULL;
	LfCharacterDocument *doc;
	guint sounds;
	guint i;

	(void)data;
	doc = lf_chargen_get_document(t->chargen);
	sounds = 0;
	g_signal_connect_swapped(t->cg.session, "sound", G_CALLBACK(count_sound), &sounds);

	/* --- the race map: a click on the second band (Redguard), then No --- */
	click_at(t, 50.0f, 100.0f);
	g_assert_cmpuint(sounds, ==, 1);      /* the race's clip */
	g_assert_true(visible(t, "ChargenWindowConfirm"));
	g_assert_cmpstr(text_of(t, "ChargenWindowConfirmText"), ==, "Invented race description 2.");
	click(t, "ChargenWindowConfirmNo");
	g_assert_false(visible(t, "ChargenWindowConfirm"));
	assert_step(t->chargen, LF_CHARGEN_STEP_RACE);
	/* the sea row picks nothing */
	click_at(t, 50.0f, 5.0f);
	g_assert_false(visible(t, "ChargenWindowConfirm"));
	/* a province button, then Yes */
	click(t, "ChargenWindowRaceButton4");
	g_assert_cmpstr(text_of(t, "ChargenWindowConfirmText"), ==, "Invented race description 7.");
	click(t, "ChargenWindowConfirmYes");
	assert_step(t->chargen, LF_CHARGEN_STEP_GENDER);
	g_assert_cmpint(doc->race, ==, LF_RACE_DARK_ELF);
	g_assert_true(visible(t, "ChargenWindowGender"));
	g_assert_false(visible(t, "ChargenWindowRace"));
	g_assert_cmpstr(text_of(t, "ChargenWindowGenderText"), ==, "Invented gender prompt.");

	/* --- gender by key, class from the list --- */
	key(t, "M");
	assert_step(t->chargen, LF_CHARGEN_STEP_CLASS_METHOD);
	g_assert_cmpstr(text_of(t, "ChargenWindowClassMethodList"), ==, "Choose from a list");
	click(t, "ChargenWindowClassMethodList");
	assert_step(t->chargen, LF_CHARGEN_STEP_CLASS_LIST);
	g_assert_true(visible(t, "ChargenWindowPicker"));
	g_assert_cmpstr(text_of(t, "ChargenWindowPickerRow1"), ==, LF_TM_QUICK_CLASS);
	g_assert_false(visible(t, "ChargenWindowPickerCancel"));
	click(t, "ChargenWindowPickerDown");
	g_assert_cmpstr(text_of(t, "ChargenWindowPickerRow0"), ==, LF_TM_QUICK_CLASS);
	click(t, "ChargenWindowPickerUp");
	click(t, "ChargenWindowPickerRow1");
	g_assert_cmpstr(text_of(t, "ChargenWindowConfirmText"), ==, "Invented class description 1.");
	click(t, "ChargenWindowConfirmYes");
	assert_step(t->chargen, LF_CHARGEN_STEP_BIOGRAPHY_METHOD);
	g_assert_false(visible(t, "ChargenWindowPicker"));

	/* --- the biography by hand: answers by key and click --- */
	click(t, "ChargenWindowBiographyMethodQuestions");
	assert_step(t->chargen, LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS);
	g_assert_cmpstr(text_of(t, "ChargenWindowBiographyQuestionsLine0"), ==,
	                "What lay in the invented chest?");
	g_assert_cmpstr(text_of(t, "ChargenWindowBiographyQuestionsAnswerText0"), ==, "a) A coin");
	key(t, "A");
	g_assert_cmpstr(text_of(t, "ChargenWindowBiographyQuestionsLine0"), ==, "Who taught you?");
	for (i = 1; i < LF_BIOG_QUESTION_COUNT; i++)
		click(t, "ChargenWindowBiographyQuestionsAnswer1");
	assert_step(t->chargen, LF_CHARGEN_STEP_NAME);
	message = take_message(t);
	g_assert_true(g_str_has_prefix(message, "Commoners lower"));
	g_assert_cmpstr(doc->backstory[0], ==, "Own story of Dark Elf: found a coin.");

	/* --- the name: typed (focus is the field), Backspace, Enter --- */
	g_assert_true(lf_ui_manager_get_focus(t->ui) == frame_of(t, "ChargenWindowNameField"));
	key(t, "R");
	key(t, "O");
	key(t, "X");
	key(t, "Backspace");
	key(t, "N");
	key(t, "Space");
	key(t, "S");
	g_assert_cmpstr(text_of(t, "ChargenWindowNameText"), ==, "Ron S_");
	key(t, "Enter");
	assert_step(t->chargen, LF_CHARGEN_STEP_FACE);
	g_assert_cmpstr(doc->name, ==, "Ron S");

	/* --- the face: next twice, back once --- */
	click(t, "ChargenWindowFaceFaceNext");
	click(t, "ChargenWindowFaceFaceNext");
	click(t, "ChargenWindowFaceFacePrev");
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(frame_of(t, "ChargenWindowFaceFace"))),
	                ==, "cif:FACE03I0.CIF/1/0");
	click(t, "ChargenWindowFaceOk");
	assert_step(t->chargen, LF_CHARGEN_STEP_BONUS_STATS);
	g_assert_cmpint(doc->face_index, ==, 1);
	g_assert_cmpuint(sounds, ==, 3);      /* two race clips, the dice */

	/* --- bonus stats: OK too early, then spend with the spinner --- */
	click(t, "ChargenWindowBonusStatsOk");
	g_free(take_message(t));
	assert_step(t->chargen, LF_CHARGEN_STEP_BONUS_STATS);
	click(t, "ChargenWindowBonusStatsStat3");
	while (doc->bonus_attribute_points > 0)
		click(t, "ChargenWindowBonusStatsSpinnerUp");
	g_assert_cmpint(doc->working_attributes[3], >, doc->starting_attributes[3]);
	g_assert_cmpstr(text_of(t, "ChargenWindowBonusStatsSpinnerValue"), ==, "0");
	click(t, "ChargenWindowBonusStatsSpinnerDown");
	g_assert_cmpint(doc->bonus_attribute_points, ==, 1);
	click(t, "ChargenWindowBonusStatsSpinnerUp");
	key(t, "Enter");
	assert_step(t->chargen, LF_CHARGEN_STEP_BONUS_SKILLS);

	/* --- bonus skills: each group's spinner --- */
	g_assert_cmpstr(text_of(t, "ChargenWindowBonusSkillsSkill0"), ==, "Medical");
	click(t, "ChargenWindowBonusSkillsSkill1");
	for (i = 0; i < 6; i++) {
		click(t, "ChargenWindowBonusSkillsSpinner0Right");
		click(t, "ChargenWindowBonusSkillsSpinner1Right");
		click(t, "ChargenWindowBonusSkillsSpinner2Right");
	}
	g_assert_cmpint(doc->working_skills[1], ==, doc->starting_skills[1] + 6);
	click(t, "ChargenWindowBonusSkillsOk");
	assert_step(t->chargen, LF_CHARGEN_STEP_REFLEXES);

	/* --- reflexes: a row, then OK --- */
	g_assert_cmpstr(text_of(t, "ChargenWindowReflexesInfo"), ==, "Invented reflexes note.");
	click(t, "ChargenWindowReflexesRow0");
	click(t, "ChargenWindowReflexesOk");
	assert_step(t->chargen, LF_CHARGEN_STEP_SUMMARY);
	g_assert_cmpint(doc->reflexes, ==, LF_REFLEXES_VERY_HIGH);

	/* --- the summary: rename, a reflex, the face, accept --- */
	click(t, "ChargenWindowSummaryName");
	key(t, "Backspace");
	key(t, "Z");
	key(t, "Enter");
	g_assert_cmpstr(doc->name, ==, "Ron Z");
	click(t, "ChargenWindowSummaryReflexesRow4");
	g_assert_cmpint(doc->reflexes, ==, LF_REFLEXES_VERY_LOW);
	click(t, "ChargenWindowSummaryFaceNext");
	g_assert_cmpint(doc->face_index, ==, 2);
	click(t, "ChargenWindowSummaryOk");
	assert_step(t->chargen, LF_CHARGEN_STEP_DONE);
	g_assert_cmpuint(t->cg.finished, ==, 1);
	g_assert_false(visible(t, LF_UI_CHARGEN_WINDOW_NAME));
}

/*
 * A message box belongs to its step: the reputation note the biography
 * ends with shows over the name window, and a later step (driven here
 * by the flow itself, as a script does) does not keep it.
 */
static void
test_windows_message_follows_step(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	guint i;

	(void)data;
	to_biography(t->chargen, LF_RACE_DARK_ELF, 1);
	g_assert_true(lf_chargen_choose_biography_method(t->chargen, TRUE, &error));
	g_assert_true(lf_chargen_answer_biography_question(t->chargen, 0, &error));
	for (i = 1; i < LF_BIOG_QUESTION_COUNT; i++)
		g_assert_true(lf_chargen_answer_biography_question(t->chargen, 1, &error));
	g_assert_no_error(error);
	assert_step(t->chargen, LF_CHARGEN_STEP_NAME);
	g_assert_true(visible(t, "ChargenWindowMessage"));
	g_assert_true(g_str_has_prefix(text_of(t, "ChargenWindowMessageText"), "Commoners lower"));

	g_assert_true(lf_chargen_set_name(t->chargen, "Ron S", &error));
	g_assert_no_error(error);
	assert_step(t->chargen, LF_CHARGEN_STEP_FACE);
	g_assert_false(visible(t, "ChargenWindowMessage"));
	g_assert_true(visible(t, "ChargenWindowFace"));

	/* a refusal shown at a step goes with that step too */
	g_assert_true(lf_chargen_set_face(t->chargen, 2, &error));
	click(t, "ChargenWindowBonusStatsOk");
	g_assert_true(visible(t, "ChargenWindowMessage"));
	spend_attributes(t->chargen);
	g_assert_true(lf_chargen_next(t->chargen, &error));
	g_assert_no_error(error);
	assert_step(t->chargen, LF_CHARGEN_STEP_BONUS_SKILLS);
	g_assert_false(visible(t, "ChargenWindowMessage"));
}

/* the class questionnaire window and the custom class window */
static void
test_windows_classes(
	Win           *t,
	gconstpointer  data
){
	g_autofree gchar *message = NULL;
	LfCharacterDocument *doc;
	guint i;

	(void)data;
	doc = lf_chargen_get_document(t->chargen);
	click(t, "ChargenWindowRaceButton1");
	click(t, "ChargenWindowConfirmYes");
	click(t, "ChargenWindowGenderFemale");
	click(t, "ChargenWindowClassMethodGenerate");
	assert_step(t->chargen, LF_CHARGEN_STEP_CLASS_QUESTIONS);
	g_assert_true(g_str_has_prefix(text_of(t, "ChargenWindowClassQuestionsLine0"),
	                               "Invented class question"));
	g_assert_cmpstr(text_of(t, "ChargenWindowClassQuestionsNumber"), ==, "Question 1 of 10");
	for (i = 0; i < 9; i++)
		key(t, i % 2 == 0 ? "B" : "C");
	g_assert_cmpstr(text_of(t, "ChargenWindowClassQuestionsNumber"), ==, "Question 10 of 10");
	click(t, "ChargenWindowClassQuestionsAnswerA");

	/* --- the suggested class: its description as a Yes / No box --- */
	assert_step(t->chargen, LF_CHARGEN_STEP_CLASS_QUESTIONS);
	g_assert_cmpint(lf_chargen_get_suggested_class(t->chargen), >=, 0);
	g_assert_false(visible(t, "ChargenWindowMessage"));
	g_assert_true(visible(t, "ChargenWindowConfirm"));
	g_assert_true(visible(t, "ChargenWindowConfirmYes"));
	g_assert_true(visible(t, "ChargenWindowConfirmNo"));
	message = g_strdup(text_of(t, "ChargenWindowConfirmText"));
	g_assert_true(g_str_has_prefix(message, "Invented class description"));
	g_assert_cmpstr(text_of(t, "ChargenWindowClassQuestionsLine0"), ==, "");
	/* the box is modal: an answer key does nothing */
	key(t, "A");
	assert_step(t->chargen, LF_CHARGEN_STEP_CLASS_QUESTIONS);
	g_assert_true(visible(t, "ChargenWindowConfirm"));

	/* --- "No": the class list, then Custom --- */
	click(t, "ChargenWindowConfirmNo");
	assert_step(t->chargen, LF_CHARGEN_STEP_CLASS_LIST);
	g_assert_false(visible(t, "ChargenWindowConfirm"));
	{
		guint rows;

		/* scroll to "Custom", the last row */
		for (rows = 0; rows < 4; rows++)
			click(t, "ChargenWindowPickerDown");
		g_assert_cmpstr(text_of(t, "ChargenWindowPickerRow15"), ==, "Custom");
		click(t, "ChargenWindowPickerRow15");
	}
	assert_step(t->chargen, LF_CHARGEN_STEP_CUSTOM_CLASS);

	/* --- the name typed into the custom class --- */
	key(t, "H");
	key(t, "E");
	key(t, "R");
	key(t, "O");
	g_assert_cmpstr(text_of(t, "ChargenWindowCustomClassNameText"), ==, "Hero_");

	/* --- exit too early: the skills are missing (record 300) --- */
	click(t, "ChargenWindowCustomClassExit");
	g_free(message);
	message = take_message(t);
	g_assert_cmpstr(message, ==, "Invented: pick all skills.");

	/* --- twelve skills through the picker: always the first row --- */
	for (i = 0; i < 12; i++) {
		g_autofree gchar *slot = g_strdup_printf("ChargenWindowCustomClassSkill%u", i);

		click(t, slot);
		g_assert_true(visible(t, "ChargenWindowPicker"));
		click(t, "ChargenWindowPickerRow0");
	}
	g_assert_cmpstr(text_of(t, "ChargenWindowCustomClassSkill0"), ==, "Alteration");

	/* --- attributes: strength up 5, intelligence down 5 --- */
	click(t, "ChargenWindowCustomClassStat0");
	for (i = 0; i < 5; i++)
		click(t, "ChargenWindowCustomClassSpinnerUp");
	g_assert_cmpstr(text_of(t, "ChargenWindowCustomClassSpinnerValue"), ==, "-5");
	click(t, "ChargenWindowCustomClassStat1");
	for (i = 0; i < 5; i++)
		click(t, "ChargenWindowCustomClassSpinnerDown");

	/* --- an advantage, a disadvantage, the reputation box --- */
	click(t, "ChargenWindowCustomClassAdvantages");
	g_assert_true(visible(t, "ChargenWindowAdvantages"));
	click(t, "ChargenWindowAdvantagesAdd");
	g_assert_cmpstr(text_of(t, "ChargenWindowPickerRow0"), ==, "Acute Hearing");
	click(t, "ChargenWindowPickerRow9");         /* Resistance -> its options */
	g_assert_cmpstr(text_of(t, "ChargenWindowPickerTitle"), ==, "Resistance");
	click(t, "ChargenWindowPickerRow1");         /* to fire */
	g_assert_cmpstr(text_of(t, "ChargenWindowAdvantagesItem0"), ==, "Resistance\n  To Fire");
	click(t, "ChargenWindowAdvantagesExit");
	click(t, "ChargenWindowCustomClassDisadvantages");
	click(t, "ChargenWindowAdvantagesAdd");
	click(t, "ChargenWindowPickerRow8");         /* Light-Powered Magery */
	click(t, "ChargenWindowPickerRow0");         /* lower in darkness: -10 */
	click(t, "ChargenWindowAdvantagesExit");
	click(t, "ChargenWindowCustomClassReputation");
	click_at(t, 76.0f + 5.0f, 5.0f + 66.0f);     /* merchants: +2 */
	click_at(t, 76.0f + 38.0f, 5.0f + 86.0f);    /* commoners: -2 */
	g_assert_cmpstr(text_of(t, "ChargenWindowReputationDistribute"), ==, "0");
	click(t, "ChargenWindowReputationExit");
	g_assert_false(visible(t, "ChargenWindowReputation"));

	click(t, "ChargenWindowCustomClassExit");
	assert_step(t->chargen, LF_CHARGEN_STEP_BIOGRAPHY_METHOD);
	g_assert_true(doc->is_custom);
	g_assert_cmpstr(doc->career->name, ==, "Hero");
	g_assert_cmpint(doc->career->attributes[0], ==, 55);
	g_assert_cmpint(doc->career->attributes[1], ==, 45);
	g_assert_cmpint(doc->career->tolerances[LF_RESISTANCE_FIRE], ==, LF_TOLERANCE_RESISTANT);
	g_assert_cmpuint(doc->career->light_powered_magery, ==, 2);
	g_assert_cmpint(doc->reputation[LF_SOCIAL_GROUP_MERCHANTS], ==, 2);
	g_assert_cmpint(doc->reputation[LF_SOCIAL_GROUP_COMMONERS], ==, -2);
}

/* ------------------------------------------------------------------ */
/* lf.chargen                                                          */
/* ------------------------------------------------------------------ */

static const gchar script_chargen[] =
	"ATTRIBUTES = { 'strength', 'intelligence', 'willpower', 'agility', 'endurance',\n"
	"  'personality', 'speed', 'luck' }\n"
	"SKILLS = { 'medical', 'etiquette', 'streetwise', 'jumping', 'orcish', 'harpy',\n"
	"  'giantish', 'dragonish', 'nymph', 'daedric', 'spriggan', 'centaurian', 'impish',\n"
	"  'lockpicking', 'mercantile', 'pickpocket', 'stealth', 'swimming', 'climbing',\n"
	"  'backstabbing', 'dodging', 'running', 'destruction', 'restoration', 'illusion',\n"
	"  'alteration', 'thaumaturgy', 'mysticism', 'short-blade', 'long-blade',\n"
	"  'hand-to-hand', 'axe', 'blunt-weapon', 'archery', 'critical-strike' }\n"
	"steps = lf.chargen.begin()\n"
	"lf.chargen.race('nord')\n"
	"lf.chargen.gender('female')\n"
	"lf.chargen.class_method(false)\n"
	"lf.chargen.class('" LF_TM_QUICK_CLASS "')\n"
	"lf.chargen.biography_method(false)\n"
	"generated = lf.chargen.random_name()\n"
	"lf.chargen.name('Script Nord')\n"
	"lf.chargen.face(5)\n"
	"local points = lf.chargen.bonus_points()\n"
	"lf.chargen.add_attribute('luck', points)\n"
	"lf.chargen.next()\n"
	"lf.chargen.add_skill('medical', 6)\n"
	"lf.chargen.add_skill('jumping', 6)\n"
	"lf.chargen.add_skill('giantish', 6)\n"
	"lf.chargen.next()\n"
	"lf.chargen.reflexes('high')\n"
	"read_medical = lf.chargen.skill('medical') == lf.chargen.add_skill('medical', 0)\n"
	"read_luck = lf.chargen.attribute('luck') > 0\n"
	"bad_skill = not pcall(lf.chargen.skill, 'basket-weaving')\n"
	"local doc_a, doc_s, bio = {}, {}, {}\n"
	"bio_total = 0\n"
	"for _, a in ipairs(ATTRIBUTES) do doc_a[a] = lf.chargen.attribute(a) end\n"
	"for _, k in ipairs(SKILLS) do\n"
	"  doc_s[k] = lf.chargen.skill(k)\n"
	"  bio[k] = lf.chargen.biography_skill(k)\n"
	"  bio_total = bio_total + bio[k]\n"
	"end\n"
	"done = lf.chargen.accept()\n"
	"refused = not pcall(lf.chargen.race, 'breton')\n"
	"started = lf.chargen.start()\n"
	"mismatches = 0\n"
	"for _, a in ipairs(ATTRIBUTES) do\n"
	"  if lf.entity.attribute(a) ~= doc_a[a] then mismatches = mismatches + 1 end\n"
	"end\n"
	"for _, k in ipairs(SKILLS) do\n"
	"  local want = math.max(0, math.min(100, doc_s[k] + bio[k]))\n"
	"  if lf.entity.skill(k) ~= want then mismatches = mismatches + 1 end\n"
	"end\n"
	"bio_given = bio_total > 0\n"
	"matched = mismatches == 0\n"
	"lf.chargen.begin()\n"
	"lf.chargen.race('breton')\n"
	"lf.chargen.gender('male')\n"
	"lf.chargen.class_method(false)\n"
	"lf.chargen.class(-1)\n"
	"custom = lf.chargen.custom_class('Scripted', "
	"'destruction,restoration,illusion,alteration,thaumaturgy,mysticism,"
	"short-blade,long-blade,axe,archery,dodging,running', 8, "
	"'acute-hearing,phobia:undead', '1,-1,0,0,0')\n"
	"random_name = lf.chargen.random()\n";

static void
test_script(
	Cg            *t,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	LrgScripting *scripting;
	LfPlayer *player;
	GValue value = G_VALUE_INIT;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend");
		return;
	}
	host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
	lf_mod_host_set_session(host, t->session);
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "chargen.lua", NULL);
	g_assert_true(g_file_set_contents(path, script_chargen, -1, &error));
	owner = lf_mod_host_load_script_file(host, path, &error);
	if (owner == NULL)
		g_error("chargen.lua failed: %s", error->message);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));

	g_assert_true(lrg_scripting_get_global(scripting, "steps", &value, NULL));
	g_assert_cmpstr(g_value_get_string(&value), ==, "race");
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "done", &value, NULL));
	g_assert_cmpstr(g_value_get_string(&value), ==, "done");
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "refused", &value, NULL));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "started", &value, NULL));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "custom", &value, NULL));
	g_assert_cmpstr(g_value_get_string(&value), ==, "biography-method");
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "random_name", &value, NULL));
	g_assert_true(G_VALUE_HOLDS_STRING(&value));
	g_value_unset(&value);

	/*
	 * the document readers: skill() agrees with add_skill(), unknown
	 * nicks raise, the random biography gave skill effects (every
	 * question past the first carries one), and the started player has
	 * the document's attributes and its skills plus those effects
	 */
	g_assert_true(lrg_scripting_get_global(scripting, "read_medical", &value, NULL));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "bad_skill", &value, NULL));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "read_luck", &value, NULL));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "bio_given", &value, NULL));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "matched", &value, NULL));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);

	/* the game started with the scripted character */
	player = lf_session_get_player(t->session);
	g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(player)), ==, "Script Nord");
	g_assert_cmpint(lf_player_get_race(player), ==, LF_RACE_NORD);
	g_assert_cmpint(lf_player_get_reflexes(player), ==, LF_REFLEXES_HIGH);
	g_assert_cmpint(lf_player_get_face_index(player), ==, 5);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/chargen/races/templates", test_race_templates);
	g_test_add_func("/chargen/names/generator", test_names);
	g_test_add_func("/chargen/names/empty", test_names_empty);
	g_test_add_func("/chargen/data/answer-table", test_answer_table);
	g_test_add("/chargen/data/question-text", Cg, NULL, cg_setup, test_question_text, cg_teardown);
	g_test_add_func("/chargen/custom/advantages", test_advantages);
	g_test_add("/chargen/flow/list-class", Cg, NULL, cg_setup, test_flow_list_class, cg_teardown);
	g_test_add("/chargen/flow/questionnaire", Cg, NULL, cg_setup, test_flow_questionnaire,
	           cg_teardown);
	g_test_add("/chargen/flow/custom-class", Cg, NULL, cg_setup, test_flow_custom_class,
	           cg_teardown);
	g_test_add("/chargen/flow/points", Cg, NULL, cg_setup, test_flow_points, cg_teardown);
	g_test_add("/chargen/flow/back", Cg, NULL, cg_setup, test_flow_back, cg_teardown);
	g_test_add("/chargen/flow/random", Cg, NULL, cg_setup, test_roll_random, cg_teardown);
	g_test_add("/chargen/flow/path-page", Cg, NULL, cg_setup, test_path_page, cg_teardown);
	g_test_add("/chargen/flow/biography-variants", Cg, NULL, cg_setup, test_biography_variants,
	           cg_teardown);
	g_test_add("/chargen/document/validate", Cg, NULL, cg_setup, test_document_validate,
	           cg_teardown);
	g_test_add("/chargen/document/create-player", Cg, NULL, cg_setup, test_create_player,
	           cg_teardown);
	g_test_add("/chargen/document/new-game", Cg, NULL, cg_setup, test_new_game, cg_teardown);
	g_test_add_func("/chargen/missing/optional", test_missing_optional);
	g_test_add_func("/chargen/missing/classes", test_missing_classes);
	g_test_add("/chargen/windows/install", Win, NULL, win_setup, test_windows_install,
	           win_teardown);
	g_test_add("/chargen/windows/flow", Win, NULL, win_setup, test_windows_flow, win_teardown);
	g_test_add("/chargen/windows/message-follows-step", Win, NULL, win_setup,
	           test_windows_message_follows_step, win_teardown);
	g_test_add("/chargen/windows/classes", Win, NULL, win_setup, test_windows_classes,
	           win_teardown);
	g_test_add("/chargen/script/lua", Cg, NULL, cg_setup, test_script, cg_teardown);

	return g_test_run();
}

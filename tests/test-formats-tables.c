/*
 * test-formats-tables.c - BIOG, CLASSES.DAT, NAMEGEN.DAT, FACTION.TXT,
 * RUMOR.DAT, BOK*.TXT, SPELLS.STD and MAGIC.DEF reader tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every fixture is synthetic: invented questions, names and factions
 * built in memory, never game text or bytes.
 */

#include <librefall.h>
#include "fixtures/lf-test-writer.h"

#include <string.h>

/* --- helpers --- */

static GBytes *
text_bytes(const gchar *text)
{
	return g_bytes_new(text, strlen(text));
}

/* a copy of @good cut to @length bytes */
static GBytes *
truncated(
	GBytes *good,
	gsize   length
){
	return g_bytes_new(g_bytes_get_data(good, NULL), length);
}

/* --- BIOG --- */

/*
 * build_biog:
 * Twelve invented questions.  Question 1 has a two-line text and three
 * answers with effects, question 10 checks two-digit numbering, the
 * rest have a single answer.  @with_id prepends a "#id" line.
 */
static gchar *
build_biog(gboolean with_id)
{
	GString *s;
	guint i;

	s = g_string_new(NULL);
	if (with_id)
		g_string_append(s, "#4200\r\n\r\n");
	g_string_append(s,
		"1.\tWhich colour is the\r\n"
		"\tsky today?\r\n"
		"a.\tGrey\r\n"
		"\t#5000\r\n"
		"\t!5001\r\n"
		"\t22 +6\r\n"
		"\tGP + 100\r\n"
		"b.\tBlue. Very blue.\r\n"
		"\tIT 2 3 1\r\n"
		"\trf41 -5\r\n"
		"\tr2 +10\r\n"
		"c.\tGreen\r\n"
		"\tRP 25\r\n"
		"\tAE M 8 2 +4\r\n"
		"\t&\r\n"
		"\r\n");
	for (i = 2; i <= LF_BIOG_QUESTION_COUNT; i++) {
		g_string_append_printf(s, "%u.\tInvented question %u?\r\n"
		                          "a.\tAnswer %u\r\n"
		                          "\tTH %u\r\n"
		                          "\r\n", i, i, i, i);
	}
	g_string_append_c(s, 0x1a);
	return g_string_free(s, FALSE);
}

static void
test_biog_read(void)
{
	g_autofree gchar *text = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfBiogFile) biog = NULL;
	g_autoptr(GError) error = NULL;
	const gchar * const *effects;

	text = build_biog(FALSE);
	bytes = text_bytes(text);
	biog = lf_biog_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	g_assert_cmpint(lf_biog_file_get_backstory_id(biog), ==, -1);
	g_assert_cmpuint(lf_biog_file_get_question_count(biog), ==, 12);
	g_assert_cmpstr(lf_biog_file_get_question_line(biog, 0, 0), ==, "Which colour is the");
	g_assert_cmpstr(lf_biog_file_get_question_line(biog, 0, 1), ==, "sky today?");
	g_assert_cmpstr(lf_biog_file_get_question_line(biog, 9, 0), ==, "Invented question 10?");
	g_assert_cmpstr(lf_biog_file_get_question_line(biog, 9, 1), ==, "");
	g_assert_null(lf_biog_file_get_question_line(biog, 12, 0));
	g_assert_null(lf_biog_file_get_question_line(biog, 0, 2));

	g_assert_cmpuint(lf_biog_file_get_answer_count(biog, 0), ==, 3);
	g_assert_cmpstr(lf_biog_file_get_answer_text(biog, 0, 0), ==, "Grey");
	/* DFU keeps only the text between the first and second '.' */
	g_assert_cmpstr(lf_biog_file_get_answer_text(biog, 0, 1), ==, "Blue");
	effects = lf_biog_file_get_answer_effects(biog, 0, 0);
	g_assert_cmpuint(g_strv_length((gchar **)effects), ==, 4);
	g_assert_cmpstr(effects[2], ==, "22 +6");
	g_assert_cmpuint(lf_biog_file_get_answer_count(biog, 11), ==, 1);
	g_assert_cmpstr(lf_biog_file_get_answer_effects(biog, 11, 0)[0], ==, "TH 12");
	g_assert_null(lf_biog_file_get_answer_text(biog, 0, 3));
	g_assert_null(lf_biog_file_get_answer_effects(biog, 12, 0));
	g_assert_cmpuint(lf_biog_file_get_answer_count(biog, 99), ==, 0);
}

static void
test_biog_backstory_id(void)
{
	g_autofree gchar *text = NULL;
	g_autofree gchar *name = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfBiogFile) biog = NULL;
	g_autoptr(GError) error = NULL;

	text = build_biog(TRUE);
	bytes = text_bytes(text);
	biog = lf_biog_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_biog_file_get_backstory_id(biog), ==, 4200);
	g_assert_cmpstr(lf_biog_file_get_question_line(biog, 0, 0), ==, "Which colour is the");

	name = lf_biog_file_get_filename(3, 0);
	g_assert_cmpstr(name, ==, "BIOG03T0.TXT");
}

/* parses @line and checks kind, id, value and extra */
static void
check_effect(
	const gchar      *line,
	LfBiogEffectKind  kind,
	gint              id,
	gint              value,
	gint              extra
){
	g_autoptr(LfBiogEffect) e = NULL;
	g_autoptr(GError) error = NULL;

	e = lf_biog_effect_parse(line, &error);
	g_assert_no_error(error);
	g_assert_cmpint(e->kind, ==, kind);
	g_assert_cmpint(e->id, ==, id);
	g_assert_cmpint(e->value, ==, value);
	g_assert_cmpint(e->extra, ==, extra);
}

static void
test_biog_effects(void)
{
	g_autoptr(LfBiogEffect) text = NULL;
	g_autoptr(LfBiogEffect) copy = NULL;
	const gchar *bad[] = { "22", "22 x", "GP", "GP lots", "IT 1 2", "rf x 3", "r4", "RP", "#abc", "r" };
	guint i;

	check_effect("22 +6", LF_BIOG_EFFECT_SKILL, 22, 6, 0);
	check_effect("GP + 100", LF_BIOG_EFFECT_GOLD, 0, 100, 0);
	check_effect("GP -50", LF_BIOG_EFFECT_GOLD, 0, -50, 0);
	check_effect("IT 2 3 1", LF_BIOG_EFFECT_ITEM, 2, 3, 1);
	check_effect("rf41 -5", LF_BIOG_EFFECT_FACTION_REPUTATION, 41, -5, 0);
	check_effect("r2 +10", LF_BIOG_EFFECT_REPUTATION, 2, 10, 0);
	check_effect("RP 25", LF_BIOG_EFFECT_RESIST_POISON, 0, 25, 0);
	check_effect("FT 3", LF_BIOG_EFFECT_FATIGUE, 0, 3, 0);
	check_effect("RR -2", LF_BIOG_EFFECT_REACTION, 0, -2, 0);
	check_effect("RD 10", LF_BIOG_EFFECT_RESIST_DISEASE, 0, 10, 0);
	check_effect("MR 5", LF_BIOG_EFFECT_RESIST_MAGIC, 0, 5, 0);
	check_effect("TH -5", LF_BIOG_EFFECT_AVOID_HIT, 0, -5, 0);
	check_effect("AE M 8 2 +4", LF_BIOG_EFFECT_UNSUPPORTED, 0, 0, 0);
	check_effect("AF O 8 2 +1", LF_BIOG_EFFECT_UNSUPPORTED, 0, 0, 0);
	check_effect("AO x", LF_BIOG_EFFECT_UNSUPPORTED, 0, 0, 0);
	check_effect("&", LF_BIOG_EFFECT_UNKNOWN, 0, 0, 0);
	check_effect("ZZ 1", LF_BIOG_EFFECT_UNKNOWN, 0, 0, 0);

	text = lf_biog_effect_parse("  ?4512 ", NULL);
	g_assert_nonnull(text);
	g_assert_cmpint(text->kind, ==, LF_BIOG_EFFECT_TEXT);
	g_assert_cmpint(text->prefix, ==, '?');
	g_assert_cmpint(text->id, ==, 4512);
	g_assert_cmpstr(text->raw, ==, "?4512");
	copy = lf_biog_effect_copy(text);
	g_assert_cmpstr(copy->raw, ==, "?4512");
	g_assert_true(copy->raw != text->raw);

	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autoptr(LfBiogEffect) e = NULL;
		g_autoptr(GError) error = NULL;

		e = lf_biog_effect_parse(bad[i], &error);
		g_assert_null(e);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

static void
test_biog_malformed(void)
{
	const gchar *cases[] = {
		"",
		"1.\tOnly one question\r\na.\tYes\r\n\tTH 1\r\n",
		"#notanumber\r\n1.\tQ\r\n",
		"#4200\r\n\r\n",
		"No number here\r\n"
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfBiogFile) biog = NULL;
		g_autoptr(GError) error = NULL;

		bytes = text_bytes(cases[i]);
		biog = lf_biog_file_new_from_bytes(bytes, &error);
		g_assert_null(biog);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* --- CLASSES.DAT --- */

static GBytes *
build_classes(void)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	/* header: bytes 0-3 plain, 4+ with a flag nibble */
	for (i = 0; i < LF_CLASSES_DAT_HEADER_SIZE; i++)
		lf_tw_u8(b, (guint8)(i < 4 ? 17 - i : 0xa0 | (i & 0x0f)));
	for (i = 0; i < LF_CLASSES_DAT_RESULT_COUNT; i++) {
		/* tally i = (i / 10, i % 10, 7) -- all distinct */
		lf_tw_u8(b, (guint8)(i / 10));
		lf_tw_u8(b, (guint8)(i % 10));
		lf_tw_u8(b, 7);
	}
	return g_byte_array_free_to_bytes(b);
}

static void
test_classes_read(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfClassesDat) classes = NULL;
	g_autoptr(GError) error = NULL;
	guint w;
	guint r;
	guint m;

	bytes = build_classes();
	classes = lf_classes_dat_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	g_assert_cmpint(lf_classes_dat_get_header_byte(classes, 0), ==, 17);
	g_assert_cmpint(lf_classes_dat_get_header_byte(classes, 5), ==, 0xa5);
	g_assert_cmpint(lf_classes_dat_get_header_byte(classes, 18), ==, -1);
	g_assert_true(lf_classes_dat_get_result(classes, 23, &w, &r, &m));
	g_assert_cmpuint(w, ==, 2);
	g_assert_cmpuint(r, ==, 3);
	g_assert_cmpuint(m, ==, 7);
	g_assert_false(lf_classes_dat_get_result(classes, 66, NULL, NULL, NULL));

	/* header bytes 0-3 are used as is, 4+ lose the high nibble */
	g_assert_cmpint(lf_classes_dat_class_for_header(classes, 2), ==, 15);
	g_assert_cmpint(lf_classes_dat_class_for_header(classes, 5), ==, 5);
	g_assert_cmpint(lf_classes_dat_class_for_header(classes, 99), ==, -1);

	/* tally 3 -> header 0, tally 23 -> header 5, tally 65 -> header 16 */
	g_assert_cmpint(lf_classes_dat_find_class(classes, 0, 3, 7), ==, 17);
	g_assert_cmpint(lf_classes_dat_find_class(classes, 2, 3, 7), ==, 5);
	g_assert_cmpint(lf_classes_dat_find_class(classes, 6, 5, 7), ==, 0);
	g_assert_cmpint(lf_classes_dat_find_class(classes, 9, 9, 9), ==, -1);
}

static void
test_classes_malformed(void)
{
	g_autoptr(GBytes) good = NULL;
	g_autoptr(GBytes) bad = NULL;
	g_autoptr(LfClassesDat) classes = NULL;
	g_autoptr(GError) error = NULL;

	good = build_classes();
	bad = truncated(good, g_bytes_get_size(good) - 1);
	classes = lf_classes_dat_new_from_bytes(bad, &error);
	g_assert_null(classes);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* --- NAMEGEN.DAT --- */

#define NAMEGEN_HEADER (LF_NAME_BANK_COUNT * LF_NAMEGEN_SETS_PER_BANK * 8)

/*
 * build_namegen:
 * Bank 0 has sets 0 and 1 (two and one parts) and an empty set 2,
 * bank 2 has only set 3, every other bank is empty.  @bad_count makes
 * bank 0 set 1 claim more parts than the file holds.
 */
static GBytes *
build_namegen(gboolean bad_count)
{
	GByteArray *b;
	guint32 base;

	b = g_byte_array_new();
	lf_tw_zeros(b, NAMEGEN_HEADER);
	base = NAMEGEN_HEADER;
	/* bank 0: offsets then counts */
	lf_tw_patch_u32(b, 0, base);
	lf_tw_patch_u32(b, 4, base + 2 * LF_NAMEGEN_PART_SIZE);
	lf_tw_patch_u32(b, 24, 2);
	lf_tw_patch_u32(b, 28, bad_count ? 5 : 1);
	/* bank 2 set 3 */
	lf_tw_patch_u32(b, 2 * 48 + 12, base + 3 * LF_NAMEGEN_PART_SIZE);
	lf_tw_patch_u32(b, 2 * 48 + 24 + 12, 1);

	lf_tw_fixed(b, "Zor", LF_NAMEGEN_PART_SIZE);
	lf_tw_fixed(b, "Quillabeth", LF_NAMEGEN_PART_SIZE);   /* exactly 10, no NUL */
	lf_tw_fixed(b, "ix", LF_NAMEGEN_PART_SIZE);
	lf_tw_fixed(b, "Vel", LF_NAMEGEN_PART_SIZE);
	return g_byte_array_free_to_bytes(b);
}

static void
test_namegen_read(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfNamegenFile) namegen = NULL;
	g_autoptr(GError) error = NULL;
	const gchar * const *parts;

	bytes = build_namegen(FALSE);
	namegen = lf_namegen_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	g_assert_cmpuint(lf_namegen_file_get_set_count(namegen, LF_NAME_BANK_BRETON), ==, 2);
	g_assert_cmpuint(lf_namegen_file_get_set_count(namegen, LF_NAME_BANK_NORD), ==, 4);
	g_assert_cmpuint(lf_namegen_file_get_set_count(namegen, LF_NAME_BANK_MONSTER3), ==, 0);
	g_assert_cmpuint(lf_namegen_file_get_part_count(namegen, LF_NAME_BANK_BRETON, 0), ==, 2);
	g_assert_cmpuint(lf_namegen_file_get_part_count(namegen, LF_NAME_BANK_NORD, 0), ==, 0);
	parts = lf_namegen_file_get_parts(namegen, LF_NAME_BANK_BRETON, 0);
	g_assert_cmpstr(parts[0], ==, "Zor");
	g_assert_cmpstr(parts[1], ==, "Quillabeth");
	g_assert_null(parts[2]);
	g_assert_cmpstr(lf_namegen_file_get_parts(namegen, LF_NAME_BANK_BRETON, 1)[0], ==, "ix");
	g_assert_cmpstr(lf_namegen_file_get_parts(namegen, LF_NAME_BANK_NORD, 3)[0], ==, "Vel");
	g_assert_null(lf_namegen_file_get_parts(namegen, LF_NAME_BANK_BRETON, 6));
	g_assert_null(lf_namegen_file_get_parts(namegen, LF_NAME_BANK_COUNT, 0));
	g_assert_cmpuint(lf_namegen_file_get_set_count(namegen, LF_NAME_BANK_COUNT), ==, 0);
}

static void
test_namegen_malformed(void)
{
	g_autoptr(GBytes) good = NULL;
	g_autoptr(GBytes) bad = NULL;
	g_autoptr(GBytes) short_header = NULL;
	g_autoptr(LfNamegenFile) a = NULL;
	g_autoptr(LfNamegenFile) b = NULL;
	g_autoptr(GError) e1 = NULL;
	g_autoptr(GError) e2 = NULL;

	bad = build_namegen(TRUE);
	a = lf_namegen_file_new_from_bytes(bad, &e1);
	g_assert_null(a);
	g_assert_error(e1, LF_ERROR, LF_ERROR_INVALID_DATA);

	good = build_namegen(FALSE);
	short_header = truncated(good, NAMEGEN_HEADER - 4);
	b = lf_namegen_file_new_from_bytes(short_header, &e2);
	g_assert_null(b);
	g_assert_error(e2, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* --- FACTION.TXT --- */

static const gchar faction_text[] =
	"; invented factions for the reader test\r\n"
	";\r\n"
	"\r\n"
	"#90\r\n"
	"\tname: Realm of Testing\r\n"
	"\ttype: 2\r\n"
	"\tregion: -1\r\n"
	"\r\n"
	"\t#91\r\n"
	"\t\tname: Order of the Fixture\r\n"
	"\t\trep: 5\r\n"
	"\t\tregion 18\r\n"
	"\t\tflags: 1\r\n"
	"\t\tflags: 4\r\n"
	"\t\tally: 92\r\n"
	"\t\tally: 93\r\n"
	"\t\tenemy: 94\r\n"
	"\t\tflat: 182 3\r\n"
	"\t\tflat: 182 4\r\n"
	"\t\tFace: 7\r\n"
	"\t\tsgroup: 1\r\n"
	"\t\tggroup: 2\r\n"
	"\t\tminf: 3\r\n"
	"\t\tmaxf: 9\r\n"
	"\t\tvam: 150\r\n"
	"\t\trank: 12\r\n"
	"\t\trace: -1\r\n"
	"\t\tpower: 40\r\n"
	"\t\truler: 6\r\n"
	"\t\tsummon: -1\r\n"
	"\t\t\t#95\r\n"
	"\t\t\t\tname: Deep Cell\r\n"
	"\t\t\t\tflat: 0\r\n"
	"\t#92\r\n"
	"\t\tname: Guild of Mocks\r\n"
	"\t\tflat: 175 2\r\n"
	"#91\r\n"
	"\tname: Duplicate Id\r\n"
	"#96\r\n"
	"\tname: Realm of Testing\r\n";

static void
test_faction_read(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfFactionFile) factions = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GArray) children = NULL;
	g_autoptr(GArray) none = NULL;
	g_autoptr(LfFactionData) copy = NULL;
	const LfFactionData *f;

	bytes = text_bytes(faction_text);
	factions = lf_faction_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_faction_file_get_count(factions), ==, 6);

	f = lf_faction_file_lookup(factions, 90);
	g_assert_nonnull(f);
	g_assert_cmpint(f->parent, ==, 0);
	g_assert_cmpint(f->region, ==, -1);
	g_assert_cmpint(f->type, ==, 2);

	f = lf_faction_file_lookup(factions, 91);
	g_assert_cmpstr(f->name, ==, "Order of the Fixture");
	g_assert_cmpint(f->parent, ==, 90);
	g_assert_cmpint(f->rep, ==, 5);
	g_assert_cmpint(f->region, ==, 17);         /* "region 18": no colon, 1-based */
	g_assert_cmpint(f->flags, ==, 5);           /* OR-ed */
	g_assert_cmpint(f->ally1, ==, 92);
	g_assert_cmpint(f->ally2, ==, 93);
	g_assert_cmpint(f->ally3, ==, 0);
	g_assert_cmpint(f->enemy1, ==, 94);
	g_assert_cmpint(f->flat1, ==, (182 << 7) + 3);
	g_assert_cmpint(f->flat2, ==, (182 << 7) + 4);
	g_assert_cmpint(lf_faction_flat_archive(f->flat2), ==, 182);
	g_assert_cmpint(lf_faction_flat_record(f->flat2), ==, 4);
	g_assert_cmpint(f->face, ==, 7);            /* tags are case-insensitive */
	g_assert_cmpint(f->sgroup, ==, 1);
	g_assert_cmpint(f->ggroup, ==, 2);
	g_assert_cmpint(f->minf, ==, 3);
	g_assert_cmpint(f->maxf, ==, 9);
	g_assert_cmpint(f->vam, ==, 150);
	g_assert_cmpint(f->rank, ==, 12);
	g_assert_cmpint(f->race, ==, -1);
	g_assert_cmpint(f->power, ==, 40);
	g_assert_cmpint(f->ruler, ==, 6);
	g_assert_cmpint(f->summon, ==, -1);

	f = lf_faction_file_lookup(factions, 95);
	g_assert_cmpint(f->parent, ==, 91);
	g_assert_cmpint(f->flat1, ==, 0);            /* a single field is "no flat" */

	/* back from depth 3 to depth 1: the stack shrinks to one entry */
	f = lf_faction_file_lookup(factions, 92);
	g_assert_cmpint(f->parent, ==, 90);
	g_assert_cmpint(f->flat1, ==, f->flat2);

	/* the repeated id is renumbered from 980 */
	f = lf_faction_file_lookup(factions, LF_FACTION_FIRST_RESOLVED_ID);
	g_assert_nonnull(f);
	g_assert_cmpstr(f->name, ==, "Duplicate Id");
	g_assert_cmpint(f->parent, ==, 0);
	g_assert_cmpstr(lf_faction_file_lookup(factions, 91)->name, ==, "Order of the Fixture");

	/* names map to the first faction that used them */
	g_assert_cmpint(lf_faction_file_lookup_name(factions, "Realm of Testing"), ==, 90);
	g_assert_cmpint(lf_faction_file_lookup_name(factions, "Nobody"), ==, -1);

	children = lf_faction_file_get_children(factions, 90);
	g_assert_cmpuint(children->len, ==, 2);
	g_assert_cmpint(g_array_index(children, gint, 0), ==, 91);
	g_assert_cmpint(g_array_index(children, gint, 1), ==, 92);
	none = lf_faction_file_get_children(factions, 12345);
	g_assert_cmpuint(none->len, ==, 0);

	g_assert_cmpint(lf_faction_file_get_faction(factions, 0)->id, ==, 90);
	g_assert_null(lf_faction_file_get_faction(factions, 6));
	copy = lf_faction_data_copy(lf_faction_file_get_faction(factions, 1));
	g_assert_cmpstr(copy->name, ==, "Order of the Fixture");
}

static void
test_faction_malformed(void)
{
	const gchar *cases[] = {
		"#1\r\n\tname: A\r\n\tcolour: red\r\n",
		"#1\r\n\trep: lots\r\n",
		"#1\r\n\tally: 2\r\n\tally: 3\r\n\tally: 4\r\n\tally: 5\r\n",
		"#1\r\n\tenemy: 2\r\n\tenemy: 3\r\n\tenemy: 4\r\n\tenemy: 5\r\n",
		"#1\r\n\tflat: 1 2\r\n\tflat: 1 3\r\n\tflat: 1 4\r\n",
		"#1\r\n\tflat: 1 2 3\r\n",
		"#1\r\n\tname: a: b\r\n",
		"#x\r\n",
		"name: orphan\r\n#1\r\n"
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfFactionFile) factions = NULL;
		g_autoptr(GError) error = NULL;

		bytes = text_bytes(cases[i]);
		factions = lf_faction_file_new_from_bytes(bytes, &error);
		g_assert_null(factions);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* --- RUMOR.DAT --- */

static void
write_rumor(
	GByteArray  *b,
	guint32      type,
	const gchar *quest,
	const gchar *text,
	guint32      claimed_length
){
	lf_tw_u16(b, 11);
	lf_tw_u16(b, 22);
	lf_tw_u32(b, type);
	lf_tw_u8(b, 5);
	lf_tw_u8(b, 0x81);
	lf_tw_u8(b, 9);
	lf_tw_fixed(b, quest, 9);
	lf_tw_u16(b, 0xbeef);
	lf_tw_u32(b, 1234);
	lf_tw_u32(b, claimed_length);
	lf_tw_u32(b, 77);
	lf_tw_bytes(b, text, strlen(text));
}

static void
test_rumor_read(void)
{
	GByteArray *b;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRumorFile) rumors = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) tokens = NULL;
	g_autoptr(LfRumorRecord) copy = NULL;
	const LfRumorRecord *r;
	const gchar text[] = "Mock news\xfd" "End\xfe";

	b = g_byte_array_new();
	write_rumor(b, LF_RUMOR_TYPE_FAMINE, "Q0C00Y00", text, (guint32)strlen(text));
	write_rumor(b, 1, "", "", 0);
	bytes = g_byte_array_free_to_bytes(b);

	rumors = lf_rumor_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_rumor_file_get_count(rumors), ==, 2);

	r = lf_rumor_file_get_record(rumors, 0);
	g_assert_cmpuint(r->faction1, ==, 11);
	g_assert_cmpuint(r->faction2, ==, 22);
	g_assert_cmpuint(r->type, ==, LF_RUMOR_TYPE_FAMINE);
	g_assert_cmpuint(r->region, ==, 5);
	g_assert_cmpuint(r->flags, ==, 0x81);
	g_assert_cmpuint(r->quest_id, ==, 9);
	g_assert_cmpstr(r->quest_name, ==, "Q0C00Y00");
	g_assert_cmpuint(r->unknown, ==, 0xbeef);
	g_assert_cmpuint(r->npc_id, ==, 1234);
	g_assert_cmpuint(r->time_limit, ==, 77);
	g_assert_cmpuint(g_bytes_get_size(r->text), ==, strlen(text));

	tokens = lf_rumor_record_get_tokens(r, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(tokens->len, ==, 4);
	g_assert_cmpstr(((LfTextToken *)g_ptr_array_index(tokens, 0))->text, ==, "Mock news");
	g_assert_cmpint(((LfTextToken *)g_ptr_array_index(tokens, 1))->type, ==,
	                LF_TEXT_TOKEN_JUSTIFY_CENTER);
	g_assert_cmpint(((LfTextToken *)g_ptr_array_index(tokens, 3))->type, ==,
	                LF_TEXT_TOKEN_END_OF_RECORD);

	r = lf_rumor_file_get_record(rumors, 1);
	g_assert_cmpstr(r->quest_name, ==, "");
	g_assert_cmpuint(g_bytes_get_size(r->text), ==, 0);
	g_assert_null(lf_rumor_file_get_record(rumors, 2));

	copy = lf_rumor_record_copy(lf_rumor_file_get_record(rumors, 0));
	g_assert_cmpstr(copy->quest_name, ==, "Q0C00Y00");
	g_assert_true(copy->text == lf_rumor_file_get_record(rumors, 0)->text);
}

static void
test_rumor_malformed(void)
{
	GByteArray *b;
	g_autoptr(GBytes) long_text = NULL;
	g_autoptr(GBytes) short_header = NULL;
	g_autoptr(GBytes) empty = NULL;
	g_autoptr(LfRumorFile) a = NULL;
	g_autoptr(LfRumorFile) c = NULL;
	g_autoptr(LfRumorFile) d = NULL;
	g_autoptr(GError) e1 = NULL;
	g_autoptr(GError) e2 = NULL;
	g_autoptr(GError) e3 = NULL;

	/* text length beyond the end */
	b = g_byte_array_new();
	write_rumor(b, 4, "Q", "abc", 40);
	long_text = g_byte_array_free_to_bytes(b);
	a = lf_rumor_file_new_from_bytes(long_text, &e1);
	g_assert_null(a);
	g_assert_error(e1, LF_ERROR, LF_ERROR_INVALID_DATA);

	/* a header cut short */
	short_header = truncated(long_text, LF_RUMOR_HEADER_SIZE - 1);
	c = lf_rumor_file_new_from_bytes(short_header, &e2);
	g_assert_null(c);
	g_assert_error(e2, LF_ERROR, LF_ERROR_INVALID_DATA);

	/* an empty file is an empty rumor mill */
	empty = g_bytes_new(NULL, 0);
	d = lf_rumor_file_new_from_bytes(empty, &e3);
	g_assert_no_error(e3);
	g_assert_cmpuint(lf_rumor_file_get_count(d), ==, 0);
}

/* --- BOK*.TXT --- */

/*
 * build_book:
 * Two pages; @page_count_override claims a different count and
 * @bad_offset points the second page outside the file.
 */
static GBytes *
build_book(
	guint16  page_count,
	gboolean bad_offset
){
	GByteArray *b;
	const gchar page0[] = "Chapter One\x00" "Lines\xf6";
	const gchar page1[] = "\xfd" "Fin\xf6";
	guint32 offset0;
	guint32 offset1;

	b = g_byte_array_new();
	lf_tw_fixed(b, "An Invented Volume", 64);
	lf_tw_fixed(b, "Nobody", 64);
	lf_tw_fixed(b, "naughty", 8);
	lf_tw_zeros(b, 88);
	lf_tw_u32(b, 1000);
	lf_tw_zeros(b, 6);
	lf_tw_u16(b, page_count);
	offset0 = LF_BOOK_HEADER_SIZE + 2 * 4;
	offset1 = offset0 + sizeof(page0) - 1;
	lf_tw_u32(b, offset0);
	lf_tw_u32(b, bad_offset ? 100000 : offset1);
	lf_tw_bytes(b, page0, sizeof(page0) - 1);
	lf_tw_bytes(b, page1, sizeof(page1) - 1);
	return g_byte_array_free_to_bytes(b);
}

static void
test_book_read(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfBookFile) book = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) page0 = NULL;
	g_autoptr(GPtrArray) page1 = NULL;
	g_autoptr(GPtrArray) missing = NULL;
	g_autofree gchar *name = NULL;
	guint32 seed;
	guint32 next;

	bytes = build_book(2, FALSE);
	book = lf_book_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	g_assert_cmpstr(lf_book_file_get_title(book), ==, "An Invented Volume");
	g_assert_cmpstr(lf_book_file_get_author(book), ==, "Nobody");
	g_assert_true(lf_book_file_is_naughty(book));
	g_assert_cmpuint(lf_book_file_get_raw_price(book), ==, 1000);
	g_assert_cmpuint(lf_book_file_get_page_count(book), ==, 2);
	g_assert_cmpuint(lf_book_file_get_page_offset(book, 0), ==, LF_BOOK_HEADER_SIZE + 8);
	g_assert_cmpuint(lf_book_file_get_page_offset(book, 5), ==, 0);

	/* the price: one DFRandom step seeded with the first u32 ("An I") */
	seed = (guint32)'A' | ((guint32)'n' << 8) | ((guint32)' ' << 16) | ((guint32)'I' << 24);
	next = seed * 1103515245u + 12345u;
	g_assert_cmpuint(lf_book_file_get_price(book), ==, ((next >> 16) & 0x7fff) % 501 + 300);
	g_assert_cmpuint(lf_book_file_get_price(book), >=, 300);
	g_assert_cmpuint(lf_book_file_get_price(book), <=, 800);

	/* a page stops at its 0xf6 */
	page0 = lf_book_file_get_page_tokens(book, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(page0->len, ==, 3);
	g_assert_cmpstr(((LfTextToken *)g_ptr_array_index(page0, 0))->text, ==, "Chapter One");
	g_assert_cmpint(((LfTextToken *)g_ptr_array_index(page0, 1))->type, ==, LF_TEXT_TOKEN_NEW_LINE);
	page1 = lf_book_file_get_page_tokens(book, 1, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(page1->len, ==, 2);
	g_assert_cmpstr(((LfTextToken *)g_ptr_array_index(page1, 1))->text, ==, "Fin");

	missing = lf_book_file_get_page_tokens(book, 2, &error);
	g_assert_null(missing);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);

	name = lf_book_file_message_to_filename(0x1234);
	g_assert_cmpstr(name, ==, "BOK00052.TXT");
}

static void
test_book_malformed(void)
{
	g_autoptr(GBytes) good = NULL;
	g_autoptr(GBytes) short_header = NULL;
	g_autoptr(GBytes) bad_offset = NULL;
	g_autoptr(GBytes) too_many = NULL;
	GBytes *cases[3];
	guint i;

	good = build_book(2, FALSE);
	short_header = truncated(good, LF_BOOK_HEADER_SIZE - 1);
	bad_offset = build_book(2, TRUE);
	too_many = build_book(60000, FALSE);
	cases[0] = short_header;
	cases[1] = bad_offset;
	cases[2] = too_many;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(LfBookFile) book = NULL;
		g_autoptr(GError) error = NULL;

		book = lf_book_file_new_from_bytes(cases[i], &error);
		g_assert_null(book);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* --- SPELLS.STD --- */

static void
write_spell(
	GByteArray  *b,
	const gchar *name,
	guint8       index,
	gint8        type0,
	gint8        type2
){
	guint i;

	lf_tw_u8(b, (guint8)type0);
	lf_tw_u8(b, 0xff);
	lf_tw_u8(b, 0xff);
	lf_tw_u8(b, 0xff);
	lf_tw_u8(b, (guint8)type2);
	lf_tw_u8(b, 0x02);
	lf_tw_u8(b, 3);          /* element */
	lf_tw_u8(b, 1);          /* range */
	lf_tw_u16(b, 345);       /* cost */
	lf_tw_zeros(b, 4);
	for (i = 0; i < 9; i++)
		lf_tw_u8(b, (guint8)(10 + i));      /* durations */
	for (i = 0; i < 9; i++)
		lf_tw_u8(b, (guint8)(30 + i));      /* chances */
	for (i = 0; i < 15; i++)
		lf_tw_u8(b, (guint8)(50 + i));      /* magnitudes */
	lf_tw_fixed(b, name, 25);
	lf_tw_u8(b, 9);          /* icon */
	lf_tw_u8(b, index);
	lf_tw_zeros(b, 15);
}

static void
test_spells_read(void)
{
	GByteArray *b;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSpellRecord) copy = NULL;
	const LfSpellRecord *s;
	const LfSpellEffect *e;

	b = g_byte_array_new();
	write_spell(b, "Invented Bolt", 42, 4, 7);
	write_spell(b, "Empty Charm", 43, -1, -1);
	g_assert_cmpuint(b->len, ==, 2 * LF_SPELLS_STD_RECORD_SIZE);
	bytes = g_byte_array_free_to_bytes(b);

	spells = lf_spells_std_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_spells_std_get_count(spells), ==, 2);

	s = lf_spells_std_get_record(spells, 0);
	g_assert_cmpstr(s->name, ==, "Invented Bolt");
	g_assert_cmpuint(s->index, ==, 42);
	g_assert_cmpuint(s->icon, ==, 9);
	g_assert_cmpuint(s->element, ==, 3);
	g_assert_cmpuint(s->range_type, ==, 1);
	g_assert_cmpuint(s->cost, ==, 345);
	g_assert_true(lf_spell_record_has_effects(s));

	e = lf_spell_record_get_effect(s, 0);
	g_assert_cmpint(e->type, ==, 4);
	g_assert_cmpint(e->subtype, ==, -1);
	g_assert_cmpuint(e->duration_base, ==, 10);
	g_assert_cmpuint(e->chance_per_level, ==, 32);
	g_assert_cmpuint(e->magnitude_base_low, ==, 50);
	g_assert_cmpuint(e->magnitude_per_level, ==, 54);
	e = lf_spell_record_get_effect(s, 2);
	g_assert_cmpint(e->type, ==, 7);
	g_assert_cmpint(e->subtype, ==, 2);
	g_assert_cmpuint(e->duration_per_level, ==, 18);
	g_assert_cmpuint(e->magnitude_level_high, ==, 63);
	g_assert_null(lf_spell_record_get_effect(s, 3));

	/* a record without effects is kept and flagged */
	s = lf_spells_std_lookup(spells, 43);
	g_assert_nonnull(s);
	g_assert_false(lf_spell_record_has_effects(s));
	g_assert_null(lf_spells_std_lookup(spells, 99));
	g_assert_null(lf_spells_std_get_record(spells, 2));

	copy = lf_spell_record_copy(lf_spells_std_get_record(spells, 0));
	g_assert_cmpstr(copy->name, ==, "Invented Bolt");
	g_assert_cmpint(copy->effects[2].subtype, ==, 2);
}

static void
test_spells_malformed(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(GError) error = NULL;
	guint8 data[LF_SPELLS_STD_RECORD_SIZE + 3];

	memset(data, 0, sizeof(data));
	bytes = g_bytes_new(data, sizeof(data));
	spells = lf_spells_std_new_from_bytes(bytes, &error);
	g_assert_null(spells);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* the probe checks ARENA2 first, then its parent, ignoring case */
static void
test_spells_find(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *in_root = NULL;
	g_autofree gchar *in_arena2 = NULL;
	g_autofree gchar *none = NULL;
	g_autofree gchar *found_root = NULL;
	g_autofree gchar *found_arena2 = NULL;

	root = g_build_filename(g_get_user_data_dir(), "dagger", NULL);
	arena2 = g_build_filename(root, "ARENA2", NULL);
	g_assert_cmpint(g_mkdir_with_parents(arena2, 0755), ==, 0);

	none = lf_spells_std_find(arena2);
	g_assert_null(none);

	in_root = g_build_filename(root, "spells.std", NULL);
	g_assert_true(g_file_set_contents(in_root, "", 0, NULL));
	found_root = lf_spells_std_find(arena2);
	g_assert_cmpstr(found_root, ==, in_root);

	in_arena2 = g_build_filename(arena2, "SPELLS.STD", NULL);
	g_assert_true(g_file_set_contents(in_arena2, "", 0, NULL));
	found_arena2 = lf_spells_std_find(arena2);
	g_assert_cmpstr(found_arena2, ==, in_arena2);
}

/* --- MAGIC.DEF --- */

static void
write_magic_item(
	GByteArray  *b,
	const gchar *name,
	guint8       type
){
	guint i;

	lf_tw_fixed(b, name, 32);
	lf_tw_u8(b, type);
	lf_tw_u8(b, 3);
	lf_tw_u8(b, 11);
	for (i = 0; i < LF_MAGIC_ITEM_ENCHANTMENT_COUNT; i++) {
		lf_tw_u8(b, i == 0 ? 26 : 0xff);
		lf_tw_u8(b, i == 0 ? 0xfe : 0xff);
	}
	lf_tw_i16(b, -3);
	lf_tw_i32(b, 50000);
	lf_tw_u8(b, 8);
}

static void
test_magic_read(void)
{
	GByteArray *b;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfMagicDef) magic = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMagicItemTemplate) copy = NULL;
	const LfMagicItemTemplate *t;

	b = g_byte_array_new();
	lf_tw_i32(b, 2);
	write_magic_item(b, "Mock Mace", LF_MAGIC_ITEM_TYPE_ARTIFACT_CLASS1);
	write_magic_item(b, "Fake Ring", LF_MAGIC_ITEM_TYPE_REGULAR);
	lf_tw_u8(b, 0);   /* trailing byte, ignored */
	bytes = g_byte_array_free_to_bytes(b);

	magic = lf_magic_def_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_magic_def_get_count(magic), ==, 2);

	t = lf_magic_def_get_template(magic, 0);
	g_assert_cmpuint(t->offset, ==, 4);
	g_assert_cmpstr(t->name, ==, "Mock Mace");
	g_assert_cmpuint(t->type, ==, LF_MAGIC_ITEM_TYPE_ARTIFACT_CLASS1);
	g_assert_cmpuint(t->group, ==, 3);
	g_assert_cmpuint(t->group_index, ==, 11);
	g_assert_cmpint(t->enchantment_types[0], ==, 26);
	g_assert_cmpint(t->enchantment_params[0], ==, -2);
	g_assert_cmpint(t->enchantment_types[9], ==, -1);
	g_assert_cmpint(t->uses, ==, -3);
	g_assert_cmpint(t->value, ==, 50000);
	g_assert_cmpuint(t->material, ==, 8);

	t = lf_magic_def_get_template(magic, 1);
	g_assert_cmpuint(t->offset, ==, 4 + LF_MAGIC_DEF_RECORD_SIZE);
	g_assert_null(lf_magic_def_get_template(magic, 2));

	copy = lf_magic_item_template_copy(t);
	g_assert_cmpstr(copy->name, ==, "Fake Ring");
}

static void
test_magic_malformed(void)
{
	gint32 counts[] = { -1, 2 };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(counts); i++) {
		GByteArray *b;
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfMagicDef) magic = NULL;
		g_autoptr(GError) error = NULL;

		b = g_byte_array_new();
		lf_tw_i32(b, counts[i]);
		write_magic_item(b, "Only One", 0);
		bytes = g_byte_array_free_to_bytes(b);
		magic = lf_magic_def_new_from_bytes(bytes, &error);
		g_assert_null(magic);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/formats/biog/read", test_biog_read);
	g_test_add_func("/formats/biog/backstory-id", test_biog_backstory_id);
	g_test_add_func("/formats/biog/effects", test_biog_effects);
	g_test_add_func("/formats/biog/malformed", test_biog_malformed);
	g_test_add_func("/formats/classes/read", test_classes_read);
	g_test_add_func("/formats/classes/malformed", test_classes_malformed);
	g_test_add_func("/formats/namegen/read", test_namegen_read);
	g_test_add_func("/formats/namegen/malformed", test_namegen_malformed);
	g_test_add_func("/formats/faction/read", test_faction_read);
	g_test_add_func("/formats/faction/malformed", test_faction_malformed);
	g_test_add_func("/formats/rumor/read", test_rumor_read);
	g_test_add_func("/formats/rumor/malformed", test_rumor_malformed);
	g_test_add_func("/formats/book/read", test_book_read);
	g_test_add_func("/formats/book/malformed", test_book_malformed);
	g_test_add_func("/formats/spells/read", test_spells_read);
	g_test_add_func("/formats/spells/malformed", test_spells_malformed);
	g_test_add_func("/formats/spells/find", test_spells_find);
	g_test_add_func("/formats/magic/read", test_magic_read);
	g_test_add_func("/formats/magic/malformed", test_magic_malformed);

	return g_test_run();
}

/*
 * test-rules.c - LfRandom, LfTables and the formulas (U3.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic.  Golden values come from three places:
 *
 * - the random streams: SplitMix64 and xoroshiro128** reference
 *   outputs, and the ANSI C sample rand() (what DFU's DFRandom is);
 * - the formulas without randomness: numbers worked out by hand from
 *   Daggerfall Unity's FormulaHelper.cs (and its single-precision
 *   float arithmetic) for chosen inputs;
 * - the formulas with randomness: a second LfRandom with the same seed
 *   replays the draws in the order DFU's code makes them, and the test
 *   recomputes the DFU arithmetic from those draws.  This pins both the
 *   arithmetic and the order of draws (save games and seeded play
 *   depend on it).
 */

#include <librefall.h>

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

/* --- helpers --- */

/* a plain entity of @kind with every attribute @attributes and no skills */
static LfEntity *
make_entity(
	LfEntityKind kind,
	gint         attributes
){
	LfEntity *entity;
	gint i;

	entity = (LfEntity *)g_object_new(LF_TYPE_ENTITY, "kind", kind, NULL);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		lf_entity_set_permanent_attribute(entity, (LfAttribute)i, attributes);
	for (i = 0; i < LF_SKILL_COUNT; i++)
		lf_entity_set_skill(entity, (LfSkill)i, 0);
	lf_entity_set_max_health(entity, 100);
	lf_entity_set_health(entity, 100);
	return entity;
}

/* a zeroed mobile definition */
static void
mobile_init(
	LfMobileEnemy *mobile,
	gint           id
){
	memset(mobile, 0, sizeof(*mobile));
	mobile->id = id;
	mobile->affinity = LF_MOBILE_AFFINITY_NONE;
}

/* --- LfRandom --- */

static void
test_random_golden(void)
{
	/* xoroshiro128** seeded by SplitMix64; high 32 bits of each output */
	static const guint32 seed0[] = { 0xdec90d52u, 0x6d33ac6fu, 0xab21904eu, 0x87afdbc1u, 0x64c1fc97u };
	static const guint32 seed42[] = { 0x69e85b36u, 0x3bc32c54u, 0x3e35de64u, 0x106e3c00u, 0x03cca171u };
	/* the ANSI C sample rand() from seed 1, which DFRandom reproduces */
	static const guint classic[] = { 16838, 5758, 10113, 17515, 31051 };
	g_autoptr(LfRandom) a = NULL;
	g_autoptr(LfRandom) b = NULL;
	g_autoptr(GVariant) state = NULL;
	guint64 s0;
	guint64 s1;
	guint32 next;
	guint i;

	a = lf_random_new(0);
	b = lf_random_new(42);
	g_assert_cmpuint(lf_random_get_seed(b), ==, 42);

	/* the state words of seed 0 are the first two SplitMix64(0) outputs */
	state = lf_random_get_state(a);
	g_variant_get(state, "(ttu)", &s0, &s1, &next);
	g_assert_cmpuint(s0, ==, G_GUINT64_CONSTANT(0xe220a8397b1dcdaf));
	g_assert_cmpuint(s1, ==, G_GUINT64_CONSTANT(0x6e789e6aa1b965f4));
	g_assert_cmpuint(next, ==, 1);

	for (i = 0; i < G_N_ELEMENTS(seed0); i++) {
		g_assert_cmpuint(lf_random_next_u32(a), ==, seed0[i]);
		g_assert_cmpuint(lf_random_next_u32(b), ==, seed42[i]);
	}
	for (i = 0; i < G_N_ELEMENTS(classic); i++)
		g_assert_cmpuint(lf_random_classic_rand(a), ==, classic[i]);

	/* srand(1) restarts the classic sequence; random_range is rand() % w + min */
	lf_random_classic_seed(a, 1);
	g_assert_cmpint(lf_random_classic_range(a, 10, 20), ==, 16838 % 10 + 10);
	g_assert_cmpint(lf_random_classic_range(a, -5, 5), ==, 5758 % 10 - 5);
	g_assert_cmpint(lf_random_classic_range(a, 7, 7), ==, 7);
	g_assert_cmpint(lf_random_classic_range(a, 9, 3), ==, 9);
	g_assert_cmpuint(lf_random_classic_rand(a), ==, 10113);

	/* classic values never exceed 15 bits for any seed */
	lf_random_classic_seed(a, 0xFFFFFFFFu);
	for (i = 0; i < 1000; i++)
		g_assert_cmpuint(lf_random_classic_rand(a), <=, 0x7FFF);
}

static void
test_random_ranges(void)
{
	g_autoptr(LfRandom) random = NULL;
	gboolean seen[100];
	gint i;

	random = lf_random_new(1234);
	memset(seen, 0, sizeof(seen));
	for (i = 0; i < 20000; i++) {
		gint value;
		gdouble d;
		gfloat f;

		value = lf_random_range(random, -3, 4);
		g_assert_cmpint(value, >=, -3);
		g_assert_cmpint(value, <, 4);
		value = lf_random_range_inclusive(random, 5, 6);
		g_assert_cmpint(value, >=, 5);
		g_assert_cmpint(value, <=, 6);
		value = lf_random_dice100(random);
		g_assert_cmpint(value, >=, 1);
		g_assert_cmpint(value, <=, 100);
		seen[value - 1] = TRUE;
		d = lf_random_double(random);
		g_assert_cmpfloat(d, >=, 0.0);
		g_assert_cmpfloat(d, <, 1.0);
		f = lf_random_float_range(random, -2.0f, 2.0f);
		g_assert_cmpfloat(f, >=, -2.0f);
		g_assert_cmpfloat(f, <=, 2.0f);
	}
	for (i = 0; i < 100; i++)
		g_assert_true(seen[i]);

	/* degenerate ranges give the minimum and draw nothing */
	g_assert_cmpint(lf_random_range(random, 8, 8), ==, 8);
	g_assert_cmpint(lf_random_range(random, 8, 2), ==, 8);
	g_assert_cmpint(lf_random_range_inclusive(random, 8, 7), ==, 8);
	g_assert_cmpint(lf_random_range_inclusive(random, 8, 8), ==, 8);
	g_assert_cmpfloat(lf_random_float_range(random, 3.0f, 3.0f), ==, 3.0f);

	/* extreme spans do not overflow */
	for (i = 0; i < 100; i++) {
		gint value;

		value = lf_random_range(random, G_MININT, G_MAXINT);
		g_assert_cmpint(value, <, G_MAXINT);
		value = lf_random_range_inclusive(random, G_MININT, G_MAXINT);
		(void)value;
	}

	/* Dice100.SuccessRoll edges */
	for (i = 0; i < 1000; i++) {
		g_assert_false(lf_random_success_roll(random, 0));
		g_assert_false(lf_random_success_roll(random, -10));
		g_assert_true(lf_random_success_roll(random, 100));
		g_assert_true(lf_random_success_roll(random, 150));
	}
}

static void
test_random_unbiased(void)
{
	g_autoptr(LfRandom) random = NULL;
	gint counts[3];
	gint i;

	/* range 3 does not divide 2^32: rejection keeps the thirds even */
	random = lf_random_new(99);
	memset(counts, 0, sizeof(counts));
	for (i = 0; i < 30000; i++)
		counts[lf_random_range(random, 0, 3)]++;
	for (i = 0; i < 3; i++) {
		g_assert_cmpint(counts[i], >, 9500);
		g_assert_cmpint(counts[i], <, 10500);
	}
}

static void
test_random_state(void)
{
	g_autoptr(LfRandom) a = NULL;
	g_autoptr(LfRandom) b = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) zero = NULL;
	g_autoptr(GVariant) wrong = NULL;
	g_autoptr(GError) error = NULL;
	guint32 first[8];
	guint classic_first;
	guint i;

	a = lf_random_new(7);
	lf_random_next_u32(a);
	lf_random_classic_seed(a, 555);
	lf_random_classic_rand(a);
	state = lf_random_get_state(a);
	g_assert_false(g_variant_is_floating(state));
	g_assert_cmpstr(g_variant_get_type_string(state), ==, "(ttu)");
	for (i = 0; i < G_N_ELEMENTS(first); i++)
		first[i] = lf_random_next_u32(a);
	classic_first = lf_random_classic_rand(a);

	/* another instance restored from the state replays both streams */
	b = lf_random_new(1);
	g_assert_true(lf_random_set_state(b, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_random_get_seed(b), ==, 1);
	for (i = 0; i < G_N_ELEMENTS(first); i++)
		g_assert_cmpuint(lf_random_next_u32(b), ==, first[i]);
	g_assert_cmpuint(lf_random_classic_rand(b), ==, classic_first);

	/* bad states change nothing */
	wrong = g_variant_ref_sink(g_variant_new("(tt)", (guint64)1, (guint64)2));
	g_assert_false(lf_random_set_state(b, wrong, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	zero = g_variant_ref_sink(g_variant_new("(ttu)", (guint64)0, (guint64)0, (guint32)3));
	g_assert_false(lf_random_set_state(b, zero, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_random_set_state(b, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* reseed restarts the gameplay stream only */
	lf_random_reseed(a, 7);
	lf_random_reseed(b, 7);
	lf_random_classic_seed(a, 1);
	lf_random_classic_seed(b, 2);
	g_assert_cmpuint(lf_random_get_seed(a), ==, 7);
	for (i = 0; i < 16; i++)
		g_assert_cmpuint(lf_random_next_u32(a), ==, lf_random_next_u32(b));
	g_assert_cmpuint(lf_random_classic_rand(a), !=, lf_random_classic_rand(b));
}

/* --- LfTables --- */

#define PROVENANCE \
	"provenance:\n" \
	"  source: \"synthetic test table\"\n" \
	"  license: \"AGPL-3.0-or-later\"\n" \
	"  notes: \"numbers only\"\n"

static void
test_tables_builtin(void)
{
	g_autoptr(LfTables) tables = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) names = NULL;
	static const gchar *expected[] = { "fall-exe-versions", "materials", "mobiles", "skills", "weapons" };
	guint i;

	tables = lf_tables_new_builtin(&error);
	g_assert_no_error(error);
	g_assert_nonnull(tables);
	names = lf_tables_get_names(tables);
	for (i = 0; i < G_N_ELEMENTS(expected); i++) {
		g_assert_true(g_strv_contains((const gchar * const *)names, expected[i]));
		g_assert_nonnull(lf_tables_get_provenance(tables, expected[i]));
		g_assert_nonnull(lf_tables_get_data(tables, expected[i]));
	}
	/* the names are sorted */
	for (i = 1; names[i] != NULL; i++)
		g_assert_cmpint(g_strcmp0(names[i - 1], names[i]), <, 0);

	/* the shared default is the same content, loaded once */
	g_assert_true(lf_tables_get_default() == lf_tables_get_default());
	g_assert_true(lf_tables_has_table(lf_tables_get_default(), "weapons"));
	g_assert_true(g_str_has_prefix(lf_tables_get_provenance(lf_tables_get_default(), "weapons"),
	                               "Daggerfall Unity"));
}

static void
test_tables_parse(void)
{
	g_autoptr(LfTables) tables = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) node = NULL;
	g_autofree gchar *text = NULL;
	gint64 i64;
	gdouble d;

	tables = lf_tables_new();
	g_assert_false(lf_tables_has_table(tables, "t"));
	g_assert_null(lf_tables_get_data(tables, "t"));
	g_assert_null(lf_tables_lookup(tables, "t", "a"));
	g_assert_true(lf_tables_load_data(tables, "t",
		PROVENANCE
		"data:\n"
		"  int: 42\n"
		"  negative: -17\n"
		"  hex: 0x1F\n"
		"  octal: 0o17\n"
		"  float: 2.5\n"
		"  exp: 1e3\n"
		"  yes: true\n"
		"  no: False\n"
		"  nothing: ~\n"
		"  empty:\n"
		"  quoted: \"12\"\n"
		"  single: 'true'\n"
		"  word: dagger\n"
		"  mixed: 12abc\n"
		"  list: [1, two, {three: 3}]\n"
		"  nested:\n"
		"    deeper:\n"
		"      - a\n"
		"      - 7\n"
		"  113: {min: 1}\n"
		"  anchor: &a {x: 1}\n"
		"  alias: *a\n",
		&error));
	g_assert_no_error(error);
	g_assert_true(lf_tables_has_table(tables, "t"));
	g_assert_cmpstr(lf_tables_get_provenance(tables, "t"), ==, "synthetic test table");
	g_assert_null(lf_tables_get_provenance(tables, "missing"));

	/* scalars resolve by the core schema; quoting keeps strings */
	g_assert_true(lf_tables_lookup_int(tables, "t", "int", &i64));
	g_assert_cmpint(i64, ==, 42);
	g_assert_true(lf_tables_lookup_int(tables, "t", "negative", &i64));
	g_assert_cmpint(i64, ==, -17);
	g_assert_true(lf_tables_lookup_int(tables, "t", "hex", &i64));
	g_assert_cmpint(i64, ==, 31);
	g_assert_true(lf_tables_lookup_int(tables, "t", "octal", &i64));
	g_assert_cmpint(i64, ==, 15);
	g_assert_false(lf_tables_lookup_int(tables, "t", "float", &i64));
	g_assert_true(lf_tables_lookup_double(tables, "t", "float", &d));
	g_assert_cmpfloat(d, ==, 2.5);
	g_assert_true(lf_tables_lookup_double(tables, "t", "exp", &d));
	g_assert_cmpfloat(d, ==, 1000.0);
	g_assert_true(lf_tables_lookup_double(tables, "t", "int", &d));
	g_assert_cmpfloat(d, ==, 42.0);
	node = lf_tables_lookup(tables, "t", "yes");
	g_assert_true(g_variant_is_of_type(node, G_VARIANT_TYPE_BOOLEAN));
	g_assert_true(g_variant_get_boolean(node));
	g_clear_pointer(&node, g_variant_unref);
	node = lf_tables_lookup(tables, "t", "no");
	g_assert_false(g_variant_get_boolean(node));
	g_clear_pointer(&node, g_variant_unref);
	node = lf_tables_lookup(tables, "t", "nothing");
	g_assert_cmpstr(g_variant_get_type_string(node), ==, "mv");
	g_assert_null(g_variant_get_maybe(node));
	g_clear_pointer(&node, g_variant_unref);
	node = lf_tables_lookup(tables, "t", "empty");
	g_assert_cmpstr(g_variant_get_type_string(node), ==, "mv");
	g_clear_pointer(&node, g_variant_unref);
	text = lf_tables_lookup_string(tables, "t", "quoted");
	g_assert_cmpstr(text, ==, "12");
	g_clear_pointer(&text, g_free);
	g_assert_false(lf_tables_lookup_int(tables, "t", "quoted", &i64));
	text = lf_tables_lookup_string(tables, "t", "single");
	g_assert_cmpstr(text, ==, "true");
	g_clear_pointer(&text, g_free);
	text = lf_tables_lookup_string(tables, "t", "word");
	g_assert_cmpstr(text, ==, "dagger");
	g_clear_pointer(&text, g_free);
	text = lf_tables_lookup_string(tables, "t", "mixed");
	g_assert_cmpstr(text, ==, "12abc");
	g_clear_pointer(&text, g_free);
	g_assert_null(lf_tables_lookup_string(tables, "t", "int"));

	/* sequences by index, mappings by key, numeric keys as text */
	g_assert_true(lf_tables_lookup_int(tables, "t", "list/0", &i64));
	g_assert_cmpint(i64, ==, 1);
	text = lf_tables_lookup_string(tables, "t", "list/1");
	g_assert_cmpstr(text, ==, "two");
	g_clear_pointer(&text, g_free);
	g_assert_true(lf_tables_lookup_int(tables, "t", "list/2/three", &i64));
	g_assert_cmpint(i64, ==, 3);
	g_assert_true(lf_tables_lookup_int(tables, "t", "nested/deeper/1", &i64));
	g_assert_cmpint(i64, ==, 7);
	g_assert_true(lf_tables_lookup_int(tables, "t", "113/min", &i64));
	g_assert_cmpint(i64, ==, 1);
	g_assert_true(lf_tables_lookup_int(tables, "t", "alias/x", &i64));
	g_assert_cmpint(i64, ==, 1);

	/* whole-table and container nodes */
	node = lf_tables_lookup(tables, "t", NULL);
	g_assert_true(g_variant_is_of_type(node, G_VARIANT_TYPE_VARDICT));
	g_clear_pointer(&node, g_variant_unref);
	node = lf_tables_lookup(tables, "t", "list");
	g_assert_cmpstr(g_variant_get_type_string(node), ==, "av");
	g_assert_cmpuint(g_variant_n_children(node), ==, 3);
	g_clear_pointer(&node, g_variant_unref);

	/* missing paths */
	g_assert_null(lf_tables_lookup(tables, "t", "list/3"));
	g_assert_null(lf_tables_lookup(tables, "t", "list/x"));
	g_assert_null(lf_tables_lookup(tables, "t", "list/-1"));
	g_assert_null(lf_tables_lookup(tables, "t", "int/0"));
	g_assert_null(lf_tables_lookup(tables, "t", "absent"));
	g_assert_null(lf_tables_lookup(tables, "t", "nested//deeper"));
	g_assert_false(lf_tables_lookup_int(tables, "t", "absent", &i64));
	g_assert_false(lf_tables_lookup_double(tables, "t", "word", &d));

	/* a scalar data node is allowed */
	g_assert_true(lf_tables_load_data(tables, "scalar", PROVENANCE "data: 5\n", &error));
	g_assert_no_error(error);
	g_assert_true(lf_tables_lookup_int(tables, "scalar", "", &i64));
	g_assert_cmpint(i64, ==, 5);

	/* replacing a table */
	g_assert_true(lf_tables_load_data(tables, "t", PROVENANCE "data: {int: 1}\n", &error));
	g_assert_true(lf_tables_lookup_int(tables, "t", "int", &i64));
	g_assert_cmpint(i64, ==, 1);
	g_assert_false(lf_tables_lookup_int(tables, "t", "negative", &i64));
}

static void
test_tables_errors(void)
{
	static const struct {
		const gchar *name;
		const gchar *yaml;
	} bad[] = {
		{ "t", "data: {a: 1}\n" },
		{ "t", "provenance: {source: x}\ndata: 1\n" },
		{ "t", "provenance: {license: x}\ndata: 1\n" },
		{ "t", "provenance: {source: \"\", license: x}\ndata: 1\n" },
		{ "t", "provenance: {source: x, license: x, author: y}\ndata: 1\n" },
		{ "t", "provenance: {source: x, license: 3}\ndata: 1\n" },
		{ "t", "provenance: [source, license]\ndata: 1\n" },
		{ "t", PROVENANCE },
		{ "t", PROVENANCE "data: 1\nextra: 2\n" },
		{ "t", "- just\n- a list\n" },
		{ "t", "" },
		{ "t", PROVENANCE "data: {a: [1, 2}\n" },
		{ "t", PROVENANCE "data: {a: 1, a: 2}\n" },
		{ "t", PROVENANCE "data: {\"a/b\": 1}\n" },
		{ "t", PROVENANCE "data: {[1]: 1}\n" },
		{ "t", PROVENANCE "data: 99999999999999999999\n" },
		{ "t", PROVENANCE "data: -9999999999999999999\n" },
		{ "t", PROVENANCE "data: {text: \"one\\ntwo\"}\n" },
		{ "Bad", PROVENANCE "data: 1\n" },
		{ "bad name", PROVENANCE "data: 1\n" },
		{ "", PROVENANCE "data: 1\n" },
	};
	g_autoptr(LfTables) tables = NULL;
	g_autoptr(GString) deep = NULL;
	g_autofree gchar *id80 = NULL;
	g_autofree gchar *yaml = NULL;
	gint64 value;
	guint i;

	tables = lf_tables_new();
	g_assert_true(lf_tables_load_data(tables, "t", PROVENANCE "data: {a: 1}\n", NULL));
	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autoptr(GError) error = NULL;

		g_test_message("bad table %u", i);
		g_assert_false(lf_tables_load_data(tables, bad[i].name, bad[i].yaml, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		/* nothing changed */
		g_assert_true(lf_tables_lookup_int(tables, "t", "a", &value));
		g_assert_cmpint(value, ==, 1);
	}

	/* identifiers up to 80 bytes; one more is prose */
	id80 = g_strnfill(80, 'x');
	yaml = g_strdup_printf(PROVENANCE "data: {id: \"%sx\"}\n", id80);
	g_assert_false(lf_tables_load_data(tables, "long", yaml, NULL));
	g_clear_pointer(&yaml, g_free);

	/* the edge cases that are accepted: 80-byte identifiers, 64-bit ints */
	yaml = g_strdup_printf(PROVENANCE "data: {id: \"%s\", big: 9223372036854775807, "
	                       "small: -9223372036854775808, inf: .inf, nan: .nan}\n", id80);
	g_assert_true(lf_tables_load_data(tables, "edge", yaml, NULL));
	g_assert_true(lf_tables_lookup_int(tables, "edge", "big", &value));
	g_assert_cmpint(value, ==, G_MAXINT64);
	g_assert_true(lf_tables_lookup_int(tables, "edge", "small", &value));
	g_assert_cmpint(value, ==, G_MININT64);

	/* nesting is limited */
	deep = g_string_new(PROVENANCE "data: ");
	for (i = 0; i < 40; i++)
		g_string_append(deep, "[");
	for (i = 0; i < 40; i++)
		g_string_append(deep, "]");
	g_string_append(deep, "\n");
	g_assert_false(lf_tables_load_data(tables, "deep", deep->str, NULL));
	g_assert_false(lf_tables_has_table(tables, "deep"));
}

static void
test_tables_directory(void)
{
	g_autoptr(LfTables) tables = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *good = NULL;
	g_autofree gchar *bad = NULL;
	g_autofree gchar *ignored = NULL;
	g_autofree gchar *missing = NULL;
	gint64 value;

	dir = g_dir_make_tmp("lf-test-tables-XXXXXX", &error);
	g_assert_no_error(error);
	good = g_build_filename(dir, "good-table.yaml", NULL);
	bad = g_build_filename(dir, "zz-bad.yaml", NULL);
	ignored = g_build_filename(dir, "readme.txt", NULL);
	g_assert_true(g_file_set_contents(good, PROVENANCE "data: {a: 2}\n", -1, NULL));
	g_assert_true(g_file_set_contents(bad, "data: {a: 3}\n", -1, NULL));
	g_assert_true(g_file_set_contents(ignored, "not a table", -1, NULL));

	/* one broken file: nothing is applied */
	tables = lf_tables_new();
	g_assert_false(lf_tables_load_directory(tables, dir, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "zz-bad.yaml"));
	g_clear_error(&error);
	g_assert_false(lf_tables_has_table(tables, "good-table"));

	/* fixed: both applied by file name */
	g_assert_true(g_file_set_contents(bad, PROVENANCE "data: {a: 3}\n", -1, NULL));
	g_assert_true(lf_tables_load_directory(tables, dir, &error));
	g_assert_no_error(error);
	g_assert_true(lf_tables_lookup_int(tables, "good-table", "a", &value));
	g_assert_cmpint(value, ==, 2);
	g_assert_true(lf_tables_lookup_int(tables, "zz-bad", "a", &value));
	g_assert_cmpint(value, ==, 3);
	g_assert_false(lf_tables_has_table(tables, "readme"));

	/* a file name that is no table name */
	g_assert_true(g_rename(bad, ignored) == 0);
	g_clear_pointer(&bad, g_free);
	bad = g_build_filename(dir, "Upper.yaml", NULL);
	g_assert_true(g_file_set_contents(bad, PROVENANCE "data: 1\n", -1, NULL));
	g_assert_false(lf_tables_load_directory(tables, dir, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	missing = g_build_filename(dir, "missing", NULL);
	g_assert_false(lf_tables_load_directory(tables, missing, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);

	g_assert_true(g_remove(good) == 0);
	g_assert_true(g_remove(bad) == 0);
	g_assert_true(g_remove(ignored) == 0);
	g_assert_true(g_rmdir(dir) == 0);
}

/* the built-in tables are numbers and identifiers in the shapes the formulas read */
static void
test_tables_builtin_content(void)
{
	LfTables *tables;
	gint64 value;
	gint id;

	tables = lf_tables_get_default();
	for (id = 113; id <= 130; id++) {
		g_autofree gchar *path = NULL;
		g_autofree gchar *skill = NULL;
		gint skill_value;

		path = g_strdup_printf("weapons/%d/skill", id);
		skill = lf_tables_lookup_string(tables, "weapons", path);
		g_assert_nonnull(skill);
		g_assert_true(lf_enum_from_nick(LF_TYPE_SKILL, skill, &skill_value));
	}
	for (id = 0; id <= 42; id++) {
		g_autofree gchar *path = NULL;
		g_autofree gchar *group = NULL;
		gint group_value;

		path = g_strdup_printf("monsters/%d/group", id);
		group = lf_tables_lookup_string(tables, "mobiles", path);
		g_assert_nonnull(group);
		g_assert_true(lf_enum_from_nick(LF_TYPE_ENEMY_GROUP, group, &group_value));
	}
	for (id = 0; id < LF_SKILL_COUNT; id++) {
		g_autofree gchar *path = NULL;

		path = g_strdup_printf("advancement-multipliers/%s", lf_enum_to_nick(LF_TYPE_SKILL, id));
		g_assert_true(lf_tables_lookup_int(tables, "skills", path, &value));
		g_assert_cmpint(value, >, 0);
	}
}

/* --- formulas without randomness --- */

static void
test_formulas_attributes(void)
{
	/* DamageModifier: Mathf.Floor((strength - 50) / 5f) */
	g_assert_cmpint(lf_formulas_damage_modifier(50), ==, 0);
	g_assert_cmpint(lf_formulas_damage_modifier(54), ==, 0);
	g_assert_cmpint(lf_formulas_damage_modifier(55), ==, 1);
	g_assert_cmpint(lf_formulas_damage_modifier(100), ==, 10);
	g_assert_cmpint(lf_formulas_damage_modifier(49), ==, -1);
	g_assert_cmpint(lf_formulas_damage_modifier(45), ==, -1);
	g_assert_cmpint(lf_formulas_damage_modifier(44), ==, -2);
	g_assert_cmpint(lf_formulas_damage_modifier(1), ==, -10);
	g_assert_cmpint(lf_formulas_damage_modifier(0), ==, -10);

	g_assert_cmpint(lf_formulas_max_encumbrance(50), ==, 75);
	g_assert_cmpint(lf_formulas_max_encumbrance(51), ==, 76);
	g_assert_cmpint(lf_formulas_spell_points(50, 1.75), ==, 87);
	g_assert_cmpint(lf_formulas_spell_points(33, 0.5), ==, 16);
	g_assert_cmpint(lf_formulas_spell_points(60, 3.0), ==, 180);
	g_assert_cmpint(lf_formulas_magic_resist(55), ==, 5);
	g_assert_cmpint(lf_formulas_magic_resist(9), ==, 0);
	g_assert_cmpint(lf_formulas_to_hit_modifier(50), ==, 0);
	g_assert_cmpint(lf_formulas_to_hit_modifier(9), ==, -5);
	g_assert_cmpint(lf_formulas_to_hit_modifier(100), ==, 5);
	g_assert_cmpint(lf_formulas_hit_points_modifier(65), ==, 1);
	g_assert_cmpint(lf_formulas_hit_points_modifier(39), ==, -2);
	g_assert_cmpint(lf_formulas_healing_rate_modifier(70), ==, 2);

	/* vitals */
	g_assert_cmpint(lf_formulas_max_fatigue(50, 50), ==, 6400);
	g_assert_cmpint(lf_formulas_max_fatigue(72, 61), ==, 133 * 64);
	g_assert_cmpint(lf_formulas_fatigue_loss(LF_FORMULAS_FATIGUE_LOSS_RUNNING, FALSE, FALSE), ==, 88);
	g_assert_cmpint(lf_formulas_fatigue_loss(LF_FORMULAS_FATIGUE_LOSS_RUNNING, TRUE, FALSE), ==, 79);
	g_assert_cmpint(lf_formulas_fatigue_loss(LF_FORMULAS_FATIGUE_LOSS_RUNNING, TRUE, TRUE), ==, 70);
	g_assert_cmpint(lf_formulas_fatigue_loss(LF_FORMULAS_FATIGUE_LOSS_DEFAULT, TRUE, FALSE), ==, 9);
	g_assert_cmpint(lf_formulas_fatigue_loss(LF_FORMULAS_FATIGUE_LOSS_SWING, FALSE, FALSE), ==, 11);
	g_assert_cmpint(lf_formulas_health_recovery_rate(20, 50, 100, FALSE), ==, 8);
	g_assert_cmpint(lf_formulas_health_recovery_rate(20, 50, 100, TRUE), ==, 12);
	g_assert_cmpint(lf_formulas_health_recovery_rate(0, 10, 5, FALSE), ==, 1);
	g_assert_cmpint(lf_formulas_health_recovery_rate(40, 75, 230, FALSE), ==, 2 + 100 * 230 / 1000);
	g_assert_cmpint(lf_formulas_fatigue_recovery_rate(6400), ==, 800);
	g_assert_cmpint(lf_formulas_fatigue_recovery_rate(3), ==, 1);
	g_assert_cmpint(lf_formulas_spell_point_recovery_rate(100, FALSE), ==, 12);
	g_assert_cmpint(lf_formulas_spell_point_recovery_rate(100, TRUE), ==, 0);
	g_assert_cmpint(lf_formulas_spell_point_recovery_rate(0, FALSE), ==, 1);
}

static void
test_formulas_levels(void)
{
	g_autoptr(LfCareer) career = NULL;
	g_autoptr(LfEntity) entity = NULL;

	/* CalculateSkillUsesForAdvancement, single-precision product as DFU */
	g_assert_cmpint(lf_formulas_skill_uses_for_advancement(50, 2, 1.0, 1), ==, 42);
	g_assert_cmpint(lf_formulas_skill_uses_for_advancement(30, 12, 1.5, 5), ==, 263);
	g_assert_cmpint(lf_formulas_skill_uses_for_advancement(75, 2, 0.3, 10), ==, 27);
	g_assert_cmpint(lf_formulas_skill_uses_for_advancement(1, 50, 3.0, 30), ==, 195);
	g_assert_cmpint(lf_formulas_skill_uses_for_advancement(0, 2, 1.0, 1), ==, 1);

	/* DaggerfallSkills.GetAdvancementMultiplier */
	g_assert_cmpint(lf_formulas_skill_advancement_multiplier(LF_SKILL_MEDICAL), ==, 12);
	g_assert_cmpint(lf_formulas_skill_advancement_multiplier(LF_SKILL_RUNNING), ==, 50);
	g_assert_cmpint(lf_formulas_skill_advancement_multiplier(LF_SKILL_IMPISH), ==, 15);
	g_assert_cmpint(lf_formulas_skill_advancement_multiplier(LF_SKILL_DODGING), ==, 4);
	g_assert_cmpint(lf_formulas_skill_advancement_multiplier(LF_SKILL_JUMPING), ==, 5);
	g_assert_cmpint(lf_formulas_skill_advancement_multiplier(LF_SKILL_LONG_BLADE), ==, 2);
	g_assert_cmpint(lf_formulas_skill_advancement_multiplier(LF_SKILL_ARCHERY), ==, 1);
	g_assert_cmpint(lf_formulas_skill_advancement_multiplier(LF_SKILL_CRITICAL_STRIKE), ==, 8);
	g_assert_cmpint(lf_formulas_skill_advancement_multiplier(LF_SKILL_NONE), ==, 0);

	/* RaiseSkills reflexes scaling */
	g_assert_cmpint(lf_formulas_reflexes_skill_uses(100, LF_FORMULAS_REFLEXES_AVERAGE), ==, 100);
	g_assert_cmpint(lf_formulas_reflexes_skill_uses(100, 0), ==, 125);
	g_assert_cmpint(lf_formulas_reflexes_skill_uses(100, 4), ==, 75);
	g_assert_cmpint(lf_formulas_reflexes_skill_uses(LF_FORMULAS_MAX_SKILL_USES, 0), ==, 25000);

	/* CalculatePlayerLevel: (current - start + 28) / 15 */
	g_assert_cmpint(lf_formulas_player_level(100, 100), ==, 1);
	g_assert_cmpint(lf_formulas_player_level(100, 116), ==, 2);
	g_assert_cmpint(lf_formulas_player_level(100, 117), ==, 3);
	g_assert_cmpint(lf_formulas_player_level(100, 87), ==, 1);

	/* SetCurrentLevelUpSkillSum: primaries + majors - lowest major + best minor */
	career = lf_career_new();
	career->primary_skills[0] = LF_SKILL_LONG_BLADE;
	career->primary_skills[1] = LF_SKILL_AXE;
	career->primary_skills[2] = LF_SKILL_NONE;
	career->major_skills[0] = LF_SKILL_DODGING;
	career->major_skills[1] = LF_SKILL_RUNNING;
	career->major_skills[2] = LF_SKILL_ARCHERY;
	career->minor_skills[0] = LF_SKILL_STEALTH;
	career->minor_skills[1] = LF_SKILL_MEDICAL;
	entity = make_entity(LF_ENTITY_KIND_PLAYER, 50);
	g_assert_cmpint(lf_formulas_level_up_skill_sum(entity), ==, 0);
	lf_entity_set_career(entity, career);
	lf_entity_set_skill(entity, LF_SKILL_LONG_BLADE, 40);
	lf_entity_set_skill(entity, LF_SKILL_AXE, 30);
	lf_entity_set_skill(entity, LF_SKILL_DODGING, 25);
	lf_entity_set_skill(entity, LF_SKILL_RUNNING, 20);
	lf_entity_set_skill(entity, LF_SKILL_ARCHERY, 22);
	lf_entity_set_skill(entity, LF_SKILL_STEALTH, 11);
	lf_entity_set_skill(entity, LF_SKILL_MEDICAL, 15);
	g_assert_cmpint(lf_formulas_level_up_skill_sum(entity), ==, 40 + 30 + 25 + 22 + 15);

	/* enemy statistics */
	g_assert_cmpint(lf_formulas_enemy_skill_level(1), ==, 35);
	g_assert_cmpint(lf_formulas_enemy_skill_level(13), ==, 95);
	g_assert_cmpint(lf_formulas_enemy_skill_level(14), ==, 100);
	g_assert_cmpint(lf_formulas_enemy_skill_level(30), ==, 100);
	g_assert_cmpint(lf_formulas_monster_armor_value(6), ==, 30);
	g_assert_cmpint(lf_formulas_monster_armor_value(0), ==, 0);
}

static void
test_formulas_weapons_and_armor(void)
{
	static const struct {
		gint    template_index;
		gint    min;
		gint    max;
		LfSkill skill;
	} weapons[] = {
		{ 113, 1, 6, LF_SKILL_SHORT_BLADE },
		{ 114, 1, 8, LF_SKILL_SHORT_BLADE },
		{ 115, 1, 8, LF_SKILL_BLUNT_WEAPON },
		{ 116, 1, 8, LF_SKILL_SHORT_BLADE },
		{ 117, 1, 10, LF_SKILL_SHORT_BLADE },
		{ 118, 1, 12, LF_SKILL_LONG_BLADE },
		{ 119, 3, 12, LF_SKILL_LONG_BLADE },
		{ 120, 2, 16, LF_SKILL_LONG_BLADE },
		{ 121, 3, 16, LF_SKILL_LONG_BLADE },
		{ 122, 2, 18, LF_SKILL_LONG_BLADE },
		{ 123, 3, 21, LF_SKILL_LONG_BLADE },
		{ 124, 1, 12, LF_SKILL_BLUNT_WEAPON },
		{ 125, 2, 14, LF_SKILL_BLUNT_WEAPON },
		{ 126, 3, 18, LF_SKILL_BLUNT_WEAPON },
		{ 127, 2, 12, LF_SKILL_AXE },
		{ 128, 2, 16, LF_SKILL_AXE },
		{ 129, 4, 16, LF_SKILL_ARCHERY },
		{ 130, 4, 18, LF_SKILL_ARCHERY },
	};
	static const gint material_modifiers[] = { -1, 0, 0, 1, 2, 3, 3, 4, 5, 6 };
	static const gint plate_armor[] = { 7, 9, 9, 11, 13, 15, 15, 17, 19, 21 };
	g_autoptr(LfItem) bare = NULL;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(weapons); i++) {
		g_assert_cmpint(lf_formulas_weapon_template_min_damage(weapons[i].template_index), ==, weapons[i].min);
		g_assert_cmpint(lf_formulas_weapon_template_max_damage(weapons[i].template_index), ==, weapons[i].max);
		g_assert_cmpint(lf_formulas_weapon_template_skill(weapons[i].template_index), ==, weapons[i].skill);
	}
	g_assert_cmpint(lf_formulas_weapon_template_min_damage(131), ==, 0);
	g_assert_cmpint(lf_formulas_weapon_template_max_damage(102), ==, 0);
	g_assert_cmpint(lf_formulas_weapon_template_skill(-1), ==, LF_SKILL_NONE);
	g_assert_cmpuint(lf_formulas_weapon_template_proficiency(113), ==, 1u << LF_PROFICIENCY_GROUP_SHORT_BLADES);
	g_assert_cmpuint(lf_formulas_weapon_template_proficiency(122), ==, 1u << LF_PROFICIENCY_GROUP_LONG_BLADES);
	g_assert_cmpuint(lf_formulas_weapon_template_proficiency(128), ==, 1u << LF_PROFICIENCY_GROUP_AXES);
	g_assert_cmpuint(lf_formulas_weapon_template_proficiency(115), ==, 1u << LF_PROFICIENCY_GROUP_BLUNT_WEAPONS);
	g_assert_cmpuint(lf_formulas_weapon_template_proficiency(130), ==, 1u << LF_PROFICIENCY_GROUP_MISSILE_WEAPONS);
	g_assert_cmpuint(lf_formulas_weapon_template_proficiency(50), ==, 0);

	/* an item without a template (U3.4 fills items in) is no weapon */
	bare = (LfItem *)g_object_new(LF_TYPE_ITEM, NULL);
	g_assert_cmpint(lf_formulas_weapon_min_damage(bare), ==, 0);
	g_assert_cmpint(lf_formulas_weapon_max_damage(bare), ==, 0);
	g_assert_cmpint(lf_formulas_attack_skill(NULL), ==, LF_SKILL_HAND_TO_HAND);
	g_assert_cmpint(lf_formulas_attack_skill(bare), ==, LF_SKILL_NONE);
	g_assert_false(lf_formulas_is_item_stackable(bare));

	for (i = 0; i < G_N_ELEMENTS(material_modifiers); i++) {
		g_assert_cmpint(lf_formulas_weapon_material_modifier((gint)i), ==, material_modifiers[i]);
		g_assert_cmpint(lf_formulas_weapon_to_hit((gint)i), ==, material_modifiers[i] * 10);
		g_assert_cmpint(lf_formulas_armor_material_value(0x200 + (gint)i), ==, plate_armor[i]);
	}
	g_assert_cmpint(lf_formulas_weapon_material_modifier(-1), ==, 0);
	g_assert_cmpint(lf_formulas_weapon_material_modifier(10), ==, 0);
	g_assert_cmpint(lf_formulas_armor_material_value(0), ==, 3);
	g_assert_cmpint(lf_formulas_armor_material_value(0x100), ==, 6);
	g_assert_cmpint(lf_formulas_armor_material_value(0x103), ==, 6);
	g_assert_cmpint(lf_formulas_armor_material_value(0x101), ==, 0);
	g_assert_cmpint(lf_formulas_armor_material_value(-1), ==, 0);

	/* shields: value by template, covered body parts */
	g_assert_cmpint(lf_formulas_shield_armor_value(109), ==, 1);
	g_assert_cmpint(lf_formulas_shield_armor_value(110), ==, 2);
	g_assert_cmpint(lf_formulas_shield_armor_value(111), ==, 3);
	g_assert_cmpint(lf_formulas_shield_armor_value(112), ==, 4);
	g_assert_cmpint(lf_formulas_shield_armor_value(102), ==, 0);
	g_assert_true(lf_formulas_shield_protects(109, LF_BODY_PART_LEFT_ARM));
	g_assert_true(lf_formulas_shield_protects(109, LF_BODY_PART_HANDS));
	g_assert_false(lf_formulas_shield_protects(109, LF_BODY_PART_LEGS));
	g_assert_true(lf_formulas_shield_protects(111, LF_BODY_PART_LEGS));
	g_assert_false(lf_formulas_shield_protects(111, LF_BODY_PART_HEAD));
	g_assert_true(lf_formulas_shield_protects(112, LF_BODY_PART_HEAD));
	g_assert_false(lf_formulas_shield_protects(112, LF_BODY_PART_CHEST));
	g_assert_false(lf_formulas_shield_protects(113, LF_BODY_PART_HEAD));

	g_assert_cmpint(lf_formulas_body_part_equip_slot(LF_BODY_PART_HEAD), ==, LF_EQUIP_SLOT_HEAD);
	g_assert_cmpint(lf_formulas_body_part_equip_slot(LF_BODY_PART_RIGHT_ARM), ==, LF_EQUIP_SLOT_RIGHT_ARM);
	g_assert_cmpint(lf_formulas_body_part_equip_slot(LF_BODY_PART_LEFT_ARM), ==, LF_EQUIP_SLOT_LEFT_ARM);
	g_assert_cmpint(lf_formulas_body_part_equip_slot(LF_BODY_PART_CHEST), ==, LF_EQUIP_SLOT_CHEST_ARMOR);
	g_assert_cmpint(lf_formulas_body_part_equip_slot(LF_BODY_PART_HANDS), ==, LF_EQUIP_SLOT_GLOVES);
	g_assert_cmpint(lf_formulas_body_part_equip_slot(LF_BODY_PART_LEGS), ==, LF_EQUIP_SLOT_LEGS_ARMOR);
	g_assert_cmpint(lf_formulas_body_part_equip_slot(LF_BODY_PART_FEET), ==, LF_EQUIP_SLOT_FEET);
	g_assert_cmpint(lf_formulas_body_part_equip_slot((LfBodyPart)9), ==, LF_EQUIP_SLOT_NONE);

	/* stackability (FormulaHelper.IsItemStackable) */
	g_assert_true(lf_formulas_is_template_stackable(LF_ITEM_GROUP_PLANT_INGREDIENTS1, 60, TRUE));
	g_assert_true(lf_formulas_is_template_stackable(LF_ITEM_GROUP_USELESS_ITEMS1, 83, FALSE));
	g_assert_false(lf_formulas_is_template_stackable(LF_ITEM_GROUP_USELESS_ITEMS1, 82, FALSE));
	g_assert_true(lf_formulas_is_template_stackable(LF_ITEM_GROUP_BOOKS, 277, FALSE));
	g_assert_true(lf_formulas_is_template_stackable(LF_ITEM_GROUP_CURRENCY, 276, FALSE));
	g_assert_false(lf_formulas_is_template_stackable(LF_ITEM_GROUP_CURRENCY, 277, FALSE));
	g_assert_true(lf_formulas_is_template_stackable(LF_ITEM_GROUP_WEAPONS, 131, FALSE));
	g_assert_false(lf_formulas_is_template_stackable(LF_ITEM_GROUP_WEAPONS, 113, FALSE));
	g_assert_true(lf_formulas_is_template_stackable(LF_ITEM_GROUP_USELESS_ITEMS2, 252, FALSE));
	g_assert_false(lf_formulas_is_template_stackable(LF_ITEM_GROUP_ARMOR, 102, FALSE));
}

static void
test_formulas_combat_values(void)
{
	static const struct {
		LfSwingDirection direction;
		LfWeaponState    state;
		gint             to_hit;
		gint             damage;
	} swings[] = {
		{ LF_SWING_DIRECTION_NONE, LF_WEAPON_STATE_IDLE, 0, 0 },
		{ LF_SWING_DIRECTION_UP_LEFT, LF_WEAPON_STATE_STRIKE_UP, 10, -4 },
		{ LF_SWING_DIRECTION_UP, LF_WEAPON_STATE_STRIKE_UP, 10, -4 },
		{ LF_SWING_DIRECTION_UP_RIGHT, LF_WEAPON_STATE_STRIKE_UP, 10, -4 },
		{ LF_SWING_DIRECTION_LEFT, LF_WEAPON_STATE_STRIKE_LEFT, 0, 0 },
		{ LF_SWING_DIRECTION_RIGHT, LF_WEAPON_STATE_STRIKE_RIGHT, 0, 0 },
		{ LF_SWING_DIRECTION_DOWN_LEFT, LF_WEAPON_STATE_STRIKE_DOWN_LEFT, -5, 2 },
		{ LF_SWING_DIRECTION_DOWN, LF_WEAPON_STATE_STRIKE_DOWN, -10, 4 },
		{ LF_SWING_DIRECTION_DOWN_RIGHT, LF_WEAPON_STATE_STRIKE_DOWN_RIGHT, 5, -2 },
	};
	static const LfEnemyGroup groups[43] = {
		LF_ENEMY_GROUP_ANIMALS, LF_ENEMY_GROUP_HUMANOID, LF_ENEMY_GROUP_HUMANOID,
		LF_ENEMY_GROUP_ANIMALS, LF_ENEMY_GROUP_ANIMALS, LF_ENEMY_GROUP_ANIMALS,
		LF_ENEMY_GROUP_ANIMALS, LF_ENEMY_GROUP_HUMANOID, LF_ENEMY_GROUP_HUMANOID,
		LF_ENEMY_GROUP_HUMANOID, LF_ENEMY_GROUP_HUMANOID, LF_ENEMY_GROUP_ANIMALS,
		LF_ENEMY_GROUP_HUMANOID, LF_ENEMY_GROUP_HUMANOID, LF_ENEMY_GROUP_HUMANOID,
		LF_ENEMY_GROUP_UNDEAD, LF_ENEMY_GROUP_HUMANOID, LF_ENEMY_GROUP_UNDEAD,
		LF_ENEMY_GROUP_UNDEAD, LF_ENEMY_GROUP_UNDEAD, LF_ENEMY_GROUP_ANIMALS,
		LF_ENEMY_GROUP_HUMANOID, LF_ENEMY_GROUP_HUMANOID, LF_ENEMY_GROUP_UNDEAD,
		LF_ENEMY_GROUP_HUMANOID, LF_ENEMY_GROUP_DAEDRA, LF_ENEMY_GROUP_DAEDRA,
		LF_ENEMY_GROUP_DAEDRA, LF_ENEMY_GROUP_UNDEAD, LF_ENEMY_GROUP_DAEDRA,
		LF_ENEMY_GROUP_UNDEAD, LF_ENEMY_GROUP_DAEDRA, LF_ENEMY_GROUP_UNDEAD,
		LF_ENEMY_GROUP_UNDEAD, LF_ENEMY_GROUP_ANIMALS, LF_ENEMY_GROUP_NONE,
		LF_ENEMY_GROUP_NONE, LF_ENEMY_GROUP_NONE, LF_ENEMY_GROUP_NONE,
		LF_ENEMY_GROUP_ANIMALS, LF_ENEMY_GROUP_ANIMALS, LF_ENEMY_GROUP_HUMANOID,
		LF_ENEMY_GROUP_HUMANOID
	};
	guint i;

	g_assert_cmpint(lf_formulas_hand_to_hand_min_damage(35), ==, 4);
	g_assert_cmpint(lf_formulas_hand_to_hand_max_damage(35), ==, 8);
	g_assert_cmpint(lf_formulas_hand_to_hand_min_damage(0), ==, 1);
	g_assert_cmpint(lf_formulas_hand_to_hand_max_damage(100), ==, 21);

	for (i = 0; i < G_N_ELEMENTS(swings); i++) {
		gint to_hit;
		gint damage;

		g_assert_cmpint(lf_formulas_swing_weapon_state(swings[i].direction), ==, swings[i].state);
		lf_formulas_swing_modifiers(swings[i].direction, &to_hit, &damage);
		g_assert_cmpint(to_hit, ==, swings[i].to_hit);
		g_assert_cmpint(damage, ==, swings[i].damage);
	}
	lf_formulas_swing_modifiers(LF_SWING_DIRECTION_DOWN, NULL, NULL);

	/* GetMeleeWeaponAnimTime: 3 * (115 - speed) / 980 */
	g_assert_cmpfloat_with_epsilon(lf_formulas_melee_weapon_anim_time(50, LF_WEAPON_TYPE_DAGGER, FALSE),
	                               195.0f / 980.0f, 1e-7);
	g_assert_cmpfloat_with_epsilon(lf_formulas_melee_weapon_anim_time(100, LF_WEAPON_TYPE_BATTLEAXE, TRUE),
	                               45.0f / 980.0f, 1e-7);
	g_assert_cmpfloat_with_epsilon(lf_formulas_bow_cooldown_time(50), 1300.0f / 980.0f, 1e-6);

	g_assert_cmpint(lf_formulas_reflexes_chance(LF_FORMULAS_REFLEXES_AVERAGE), ==, 50);
	g_assert_cmpint(lf_formulas_reflexes_chance(0), ==, 70);
	g_assert_cmpint(lf_formulas_reflexes_chance(4), ==, 30);

	g_assert_cmpint(lf_formulas_backstab_chance(45, TRUE), ==, 45);
	g_assert_cmpint(lf_formulas_backstab_chance(45, FALSE), ==, 0);
	g_assert_cmpint(lf_formulas_backstab_damage(7, 45), ==, 21);
	g_assert_cmpint(lf_formulas_backstab_damage(7, 1), ==, 7);

	g_assert_cmpint(lf_formulas_fall_damage(4.9f), ==, 0);
	g_assert_cmpint(lf_formulas_fall_damage(5.0f), ==, 0);
	g_assert_cmpint(lf_formulas_fall_damage(5.1f), ==, 0);
	g_assert_cmpint(lf_formulas_fall_damage(7.5f), ==, 12);
	g_assert_cmpint(lf_formulas_fall_damage(25.0f), ==, 100);
	g_assert_cmpint(lf_formulas_fall_damage(NAN), ==, 0);

	g_assert_cmpint(lf_formulas_monster_fatigue_damage(3), ==, 384);

	for (i = 0; i < G_N_ELEMENTS(groups); i++)
		g_assert_cmpint(lf_formulas_monster_enemy_group((gint)i), ==, groups[i]);
	g_assert_cmpint(lf_formulas_monster_enemy_group(43), ==, LF_ENEMY_GROUP_NONE);
	g_assert_cmpint(lf_formulas_monster_enemy_group(128), ==, LF_ENEMY_GROUP_NONE);
	g_assert_cmpint(lf_formulas_monster_enemy_group(-1), ==, LF_ENEMY_GROUP_NONE);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_ENEMY_GROUP, LF_ENEMY_GROUP_ANIMALS), ==, "animals");

	g_assert_cmpuint(lf_formulas_tolerance_flag(LF_TOLERANCE_NORMAL), ==, 0);
	g_assert_cmpuint(lf_formulas_tolerance_flag(LF_TOLERANCE_IMMUNE), ==, 1);
	g_assert_cmpuint(lf_formulas_tolerance_flag(LF_TOLERANCE_RESISTANT), ==, 2);
	g_assert_cmpuint(lf_formulas_tolerance_flag(LF_TOLERANCE_LOW_TOLERANCE), ==, 4);
	g_assert_cmpuint(lf_formulas_tolerance_flag(LF_TOLERANCE_CRITICAL_WEAKNESS), ==, 8);
	g_assert_cmpuint(LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_PARALYSIS), ==, 1);
	g_assert_cmpuint(LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_DISEASE), ==, 64);
}

static void
test_formulas_to_hit_components(void)
{
	g_autoptr(LfEntity) attacker = NULL;
	g_autoptr(LfEntity) target = NULL;
	g_autoptr(LfEntity) player = NULL;
	g_autoptr(LfCareer) rush = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfRandom) replay = NULL;
	gboolean critical;
	gint to_hit;
	gint damage;
	gint i;

	attacker = make_entity(LF_ENTITY_KIND_CLASS, 50);
	target = make_entity(LF_ENTITY_KIND_MONSTER, 50);
	player = make_entity(LF_ENTITY_KIND_PLAYER, 50);

	/* armor value of the struck part */
	lf_entity_set_armor_value(target, LF_BODY_PART_CHEST, 70);
	g_assert_cmpint(lf_formulas_armor_to_hit(target, LF_BODY_PART_CHEST), ==, 70);
	g_assert_cmpint(lf_formulas_armor_to_hit(target, LF_BODY_PART_HEAD), ==, 100);
	g_assert_cmpint(lf_formulas_armor_to_hit(target, (LfBodyPart)12), ==, 0);

	/* luck and agility differences, truncated separately */
	lf_entity_set_permanent_attribute(attacker, LF_ATTRIBUTE_LUCK, 79);
	lf_entity_set_permanent_attribute(attacker, LF_ATTRIBUTE_AGILITY, 31);
	g_assert_cmpint(lf_formulas_stats_to_hit(attacker, target), ==, 2 + -1);

	/* +40 against monsters, -50 always */
	g_assert_cmpint(lf_formulas_adjustments_to_hit(attacker, target), ==, -10);
	g_assert_cmpint(lf_formulas_adjustments_to_hit(target, player), ==, -50);
	g_assert_cmpint(lf_formulas_adjustments_to_hit(target, attacker), ==, -50);

	/* adrenaline rush below an eighth of the health */
	rush = lf_career_new();
	rush->adrenaline_rush = TRUE;
	g_assert_cmpint(lf_formulas_adrenaline_rush_to_hit(attacker, target), ==, 0);
	lf_entity_set_career(attacker, rush);
	lf_entity_set_career(target, rush);
	lf_entity_set_health(attacker, 12);
	g_assert_cmpint(lf_formulas_adrenaline_rush_to_hit(attacker, target), ==, 0);
	lf_entity_set_health(attacker, 11);
	g_assert_cmpint(lf_formulas_adrenaline_rush_to_hit(attacker, target), ==, 5);
	lf_entity_set_health(target, 12);
	g_assert_cmpint(lf_formulas_adrenaline_rush_to_hit(attacker, target), ==, 5);
	lf_entity_set_health(target, 11);
	g_assert_cmpint(lf_formulas_adrenaline_rush_to_hit(attacker, target), ==, 0);
	lf_entity_set_health(attacker, 100);
	g_assert_cmpint(lf_formulas_adrenaline_rush_to_hit(attacker, target), ==, -5);

	/* dodging / 4 always, critical strike / 10 on a success roll */
	lf_entity_set_skill(target, LF_SKILL_DODGING, 43);
	lf_entity_set_skill(attacker, LF_SKILL_CRITICAL_STRIKE, 57);
	random = lf_random_new(5);
	replay = lf_random_new(5);
	for (i = 0; i < 200; i++) {
		gint expected;
		gboolean expected_critical;

		expected_critical = lf_random_success_roll(replay, 57);
		expected = -10 + (expected_critical ? 5 : 0);
		g_assert_cmpint(lf_formulas_skills_to_hit(attacker, target, random, &critical), ==, expected);
		g_assert_cmpint(critical, ==, expected_critical);
	}

	/* proficiency: expert in the weapon's group (or hand-to-hand) */
	lf_entity_set_level(attacker, 7);
	lf_formulas_proficiency_modifiers(attacker, 113, &to_hit, &damage);
	g_assert_cmpint(to_hit, ==, 0);
	g_assert_cmpint(damage, ==, 0);
	rush->expert_proficiencies = (1u << LF_PROFICIENCY_GROUP_SHORT_BLADES) |
	                             (1u << LF_PROFICIENCY_GROUP_HAND_TO_HAND);
	lf_formulas_proficiency_modifiers(attacker, 113, &to_hit, &damage);
	g_assert_cmpint(to_hit, ==, 7);
	g_assert_cmpint(damage, ==, 3);
	lf_formulas_proficiency_modifiers(attacker, -1, &to_hit, &damage);
	g_assert_cmpint(to_hit, ==, 7);
	g_assert_cmpint(damage, ==, 3);
	lf_formulas_proficiency_modifiers(attacker, 120, &to_hit, &damage);
	g_assert_cmpint(to_hit, ==, 0);
	g_assert_cmpint(damage, ==, 0);
}

static void
test_formulas_enemy_type_bonus(void)
{
	g_autoptr(LfEntity) attacker = NULL;
	g_autoptr(LfEntity) monster = NULL;
	g_autoptr(LfEntity) human = NULL;
	g_autoptr(LfEntity) player = NULL;
	g_autoptr(LfCareer) career = NULL;
	LfMobileEnemy skeleton;
	LfMobileEnemy rat;
	LfMobileEnemy daedroth;
	LfMobileEnemy atronach;
	LfMobileEnemy knight;

	attacker = make_entity(LF_ENTITY_KIND_PLAYER, 50);
	monster = make_entity(LF_ENTITY_KIND_MONSTER, 50);
	human = make_entity(LF_ENTITY_KIND_CLASS, 50);
	player = make_entity(LF_ENTITY_KIND_PLAYER, 50);
	mobile_init(&skeleton, 15);
	mobile_init(&rat, 0);
	mobile_init(&daedroth, 27);
	mobile_init(&atronach, 36);
	mobile_init(&knight, 145);
	knight.affinity = LF_MOBILE_AFFINITY_HUMAN;

	/* no career: nothing */
	g_assert_cmpint(lf_formulas_enemy_type_bonus(attacker, monster, &skeleton), ==, 0);

	career = lf_career_new();
	career->undead_attack_modifier = LF_ATTACK_MODIFIER_BONUS;
	career->animals_attack_modifier = LF_ATTACK_MODIFIER_PHOBIA;
	career->daedra_attack_modifier = LF_ATTACK_MODIFIER_BONUS;
	career->humanoid_attack_modifier = LF_ATTACK_MODIFIER_PHOBIA;
	lf_entity_set_career(attacker, career);
	lf_entity_set_level(attacker, 6);

	g_assert_cmpint(lf_formulas_enemy_type_bonus(attacker, monster, &skeleton), ==, 6);
	g_assert_cmpint(lf_formulas_enemy_type_bonus(attacker, monster, &rat), ==, -6);
	g_assert_cmpint(lf_formulas_enemy_type_bonus(attacker, monster, &daedroth), ==, 6);
	g_assert_cmpint(lf_formulas_enemy_type_bonus(attacker, monster, &atronach), ==, 0);
	g_assert_cmpint(lf_formulas_enemy_type_bonus(attacker, human, &knight), ==, -6);
	g_assert_cmpint(lf_formulas_enemy_type_bonus(attacker, monster, NULL), ==, 0);
	/* the player counts as humanoid */
	g_assert_cmpint(lf_formulas_enemy_type_bonus(attacker, player, NULL), ==, -6);
	career->humanoid_attack_modifier = LF_ATTACK_MODIFIER_NORMAL;
	g_assert_cmpint(lf_formulas_enemy_type_bonus(attacker, player, NULL), ==, 0);
}

/* --- formulas with randomness: replayed against DFU's order of draws --- */

static void
test_formulas_rolls(void)
{
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfRandom) replay = NULL;
	gint i;

	random = lf_random_new(2026);
	replay = lf_random_new(2026);

	/* RollMaxHealth: 25 + hppl at level 1, no draw */
	g_assert_cmpint(lf_formulas_roll_max_health(1, 50, 21, random), ==, 46);

	for (i = 0; i < 50; i++) {
		gint expected;
		gint level;
		gint j;

		/* RollMaxHealth at level 4, endurance 65 (+1), hppl 15 */
		expected = 25 + 15;
		for (level = 2; level <= 4; level++)
			expected += lf_random_range_inclusive(replay, 7, 15) + 1;
		g_assert_cmpint(lf_formulas_roll_max_health(4, 65, 15, random), ==, expected);

		/* CalculateHitPointsPerLevelUp clamps at 1 */
		/* (MAX() would evaluate the draw twice) */
		expected = lf_random_range_inclusive(replay, 1, 2) - 5;
		g_assert_cmpint(expected, <, 1);
		g_assert_cmpint(lf_formulas_hit_points_per_level_up(1, 2, random), ==, 1);

		/* RollEnemyClassMaxHealth: 10 + level * Range(1, hppl + 1) */
		expected = 10;
		for (j = 0; j < 5; j++)
			expected += lf_random_range(replay, 1, 13);
		g_assert_cmpint(lf_formulas_roll_enemy_class_max_health(5, 12, random), ==, expected);

		/* monsters: Range(min, max + 1) */
		expected = lf_random_range(replay, 4, 9);
		g_assert_cmpint(lf_formulas_roll_monster_max_health(4, 8, random), ==, expected);

		/* class enemies: the player's level, guards 3..6 above */
		g_assert_cmpint(lf_formulas_class_enemy_level(9, FALSE, random), ==, 9);
		expected = 9 + lf_random_range(replay, 3, 7);
		g_assert_cmpint(lf_formulas_class_enemy_level(9, TRUE, random), ==, expected);

		/* BonusPool 4..6 */
		expected = lf_random_range(replay, 4, 7);
		g_assert_cmpint(lf_formulas_bonus_pool(random), ==, expected);

		/* struck body part from the 20-entry table */
		expected = lf_random_range(replay, 0, 20);
		expected = expected < 2 ? 0 : expected < 5 ? 1 : expected < 8 ? 2 : expected < 12 ? 3 :
		           expected < 16 ? 4 : expected < 19 ? 5 : 6;
		g_assert_cmpint(lf_formulas_struck_body_part(random), ==, expected);

		/* condition damage: (10d + 50) / 100, or a 20% chance of 1 */
		g_assert_cmpint(lf_formulas_condition_damage(15, random), ==, 2);
		expected = lf_random_success_roll(replay, 20) ? 1 : 0;
		g_assert_cmpint(lf_formulas_condition_damage(4, random), ==, expected);
	}
	g_assert_cmpuint(lf_random_next_u32(random), ==, lf_random_next_u32(replay));
}

static void
test_formulas_materials(void)
{
	static const gint weights[] = { 64, 128, 10, 21, 13, 8, 5, 3, 2, 5 };
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfRandom) replay = NULL;
	gint counts[10];
	gint i;

	random = lf_random_new(77);
	replay = lf_random_new(77);
	memset(counts, 0, sizeof(counts));
	for (i = 0; i < 3000; i++) {
		gint level;
		gint modifier;
		gint combined;
		gint material;
		gint roll;
		gint got;

		/* RandomMaterial at levels below and above 10 */
		level = i % 25;
		modifier = level - 10;
		modifier *= modifier >= 0 ? 2 : 4;
		combined = modifier + lf_random_range(replay, 0, 256);
		combined = CLAMP(combined, 0, 256);
		material = 0;
		while (weights[material] < combined)
			combined -= weights[material++];
		g_assert_cmpint(material, <=, 9);
		got = lf_formulas_random_weapon_material(level, random);
		g_assert_cmpint(got, ==, material);
		counts[got]++;

		/* RandomArmorMaterial */
		roll = lf_random_dice100(replay);
		if (roll >= 90) {
			modifier = level - 10;
			modifier *= modifier >= 0 ? 2 : 4;
			combined = modifier + lf_random_range(replay, 0, 256);
		combined = CLAMP(combined, 0, 256);
			material = 0;
			while (weights[material] < combined)
				combined -= weights[material++];
			material += 0x200;
		} else {
			material = roll >= 70 ? 0x100 : 0;
		}
		g_assert_cmpint(lf_formulas_random_armor_material(level, random), ==, material);
	}
	/* iron and steel dominate at low levels */
	g_assert_cmpint(counts[0] + counts[1], >, counts[2] + counts[3] + counts[4]);

	/* level 1 can never pass steel by much; the clamp keeps rolls in range */
	for (i = 0; i < 500; i++)
		g_assert_cmpint(lf_formulas_random_weapon_material(-50, random), ==, 0);
	for (i = 0; i < 500; i++)
		g_assert_cmpint(lf_formulas_random_weapon_material(1000, random), ==, 9);
}

/* the DFU to-hit sum of CalculateSuccessfulHit, replayed */
static gboolean
replay_hit(
	LfEntity   *attacker,
	LfEntity   *target,
	gint        chance,
	LfBodyPart  part,
	LfRandom   *replay,
	gboolean   *out_critical
){
	gint crit;

	chance += lf_entity_get_armor_value(target, part);
	chance += lf_formulas_adrenaline_rush_to_hit(attacker, target);
	chance += lf_formulas_stats_to_hit(attacker, target);
	chance -= lf_entity_get_skill(target, LF_SKILL_DODGING) / 4;
	crit = lf_entity_get_skill(attacker, LF_SKILL_CRITICAL_STRIKE);
	*out_critical = lf_random_success_roll(replay, crit);
	if (*out_critical)
		chance += crit / 10;
	chance += lf_entity_get_kind(target) == LF_ENTITY_KIND_MONSTER ? 40 : 0;
	chance -= 50;
	chance = CLAMP(chance, 3, 97);
	return lf_random_success_roll(replay, chance);
}

/* replays the body part draw */
static LfBodyPart
replay_part(LfRandom *replay)
{
	static const gint parts[20] = { 0, 0, 1, 1, 1, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 6 };

	return (LfBodyPart)parts[lf_random_range(replay, 0, 20)];
}

static void
test_formulas_attack_player(void)
{
	g_autoptr(LfEntity) player = NULL;
	g_autoptr(LfEntity) monster = NULL;
	g_autoptr(LfCareer) career = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfRandom) replay = NULL;
	LfMobileEnemy rat;
	LfMobileEnemy skeleton;
	LfAttackResult result;
	gint hits;
	gint backstabs;
	gint i;

	player = make_entity(LF_ENTITY_KIND_PLAYER, 50);
	lf_entity_set_permanent_attribute(player, LF_ATTRIBUTE_STRENGTH, 70);
	lf_entity_set_skill(player, LF_SKILL_HAND_TO_HAND, 40);
	lf_entity_set_skill(player, LF_SKILL_SHORT_BLADE, 60);
	lf_entity_set_skill(player, LF_SKILL_CRITICAL_STRIKE, 30);
	lf_entity_set_skill(player, LF_SKILL_BACKSTABBING, 50);
	lf_entity_set_level(player, 4);
	career = lf_career_new();
	career->expert_proficiencies = 1u << LF_PROFICIENCY_GROUP_SHORT_BLADES;
	career->animals_attack_modifier = LF_ATTACK_MODIFIER_BONUS;
	lf_entity_set_career(player, career);

	monster = make_entity(LF_ENTITY_KIND_MONSTER, 40);
	lf_entity_set_skill(monster, LF_SKILL_DODGING, 35);
	mobile_init(&rat, 0);
	mobile_init(&skeleton, 15);

	random = lf_random_new(31337);
	replay = lf_random_new(31337);
	hits = 0;
	backstabs = 0;
	for (i = 0; i < 300; i++) {
		gboolean critical;
		gboolean hit;
		gint chance;
		gint damage;
		gint backstab;
		LfBodyPart part;
		LfSwingDirection swing;
		gint swing_hit;
		gint swing_damage;
		gboolean away;

		swing = (LfSwingDirection)(1 + i % 8);
		away = (i % 3) == 0;
		lf_formulas_swing_modifiers(swing, &swing_hit, &swing_damage);

		/* hand-to-hand: skill + swing + backstab chance; no proficiency */
		backstab = away ? 50 : 0;
		chance = 40 + swing_hit + backstab;
		part = replay_part(replay);
		hit = replay_hit(player, monster, chance, part, replay, &critical);
		damage = 0;
		if (hit) {
			damage = lf_random_range(replay, 5, 10) + swing_damage + 4 + 4;
			if (backstab > 1 && lf_random_success_roll(replay, backstab))
				damage *= 3;
		}
		lf_formulas_calculate_attack_full(player, NULL, monster, &rat, -1, -1, swing, away,
		                                  random, &result);
		g_assert_cmpint(result.body_part, ==, part);
		g_assert_cmpint(result.hit, ==, hit);
		g_assert_cmpint(result.damage, ==, MAX(damage, 0));
		if (hit)
			g_assert_cmpint(result.critical, ==, critical);

		/* steel dagger: skill + swing + proficiency (4, 4/3+1) + backstab + material */
		chance = 60 + swing_hit + 4 + backstab + 0;
		part = replay_part(replay);
		hit = replay_hit(player, monster, chance, part, replay, &critical);
		damage = 0;
		if (hit) {
			damage = lf_random_range(replay, 1, 7) + swing_damage + 2;
			damage += 4 + 0;
			if (damage < 1)
				damage = 0;
			damage += 4;
			if (backstab > 1 && lf_random_success_roll(replay, backstab)) {
				damage *= 3;
				g_assert_true(away);
			}
		}
		lf_formulas_calculate_attack_full(player, NULL, monster, &rat, 113, 1, swing, away,
		                                  random, &result);
		g_assert_cmpint(result.hit, ==, hit);
		g_assert_cmpint(result.damage, ==, damage);
		g_assert_false(result.ineffective);
		hits += hit ? 1 : 0;
		backstabs += result.backstab ? 1 : 0;

		/* the skeletal warrior halves edged weapons, doubles silver, and
		 * is undead (no animal bonus) */
		part = replay_part(replay);
		hit = replay_hit(player, monster, chance, part, replay, &critical);
		damage = 0;
		if (hit) {
			damage = lf_random_range(replay, 1, 7) + swing_damage + 2;
			damage /= 2;
			damage *= 2;
			damage += 4 + 0;
			if (damage < 1)
				damage = 0;
			if (backstab > 1 && lf_random_success_roll(replay, backstab))
				damage *= 3;
		}
		lf_formulas_calculate_attack_full(player, NULL, monster, &skeleton, 113, 2, swing, away,
		                                  random, &result);
		g_assert_cmpint(result.hit, ==, hit);
		g_assert_cmpint(result.damage, ==, damage);
	}
	g_assert_cmpint(hits, >, 0);
	g_assert_cmpint(hits, <, 300);
	g_assert_cmpint(backstabs, >, 0);
	g_assert_cmpuint(lf_random_next_u32(random), ==, lf_random_next_u32(replay));

	/* a weapon below the minimum metal draws nothing and does nothing */
	rat.min_metal_to_hit = 2;
	lf_formulas_calculate_attack_full(player, NULL, monster, &rat, 113, 1, LF_SWING_DIRECTION_DOWN,
	                                  FALSE, random, &result);
	g_assert_false(result.hit);
	g_assert_true(result.ineffective);
	g_assert_cmpint(result.damage, ==, 0);
	g_assert_cmpuint(lf_random_next_u32(random), ==, lf_random_next_u32(replay));
	/* silver passes a minimum of 2; no material counts as iron */
	lf_formulas_calculate_attack_full(player, NULL, monster, &rat, 113, 2, LF_SWING_DIRECTION_DOWN,
	                                  FALSE, random, &result);
	g_assert_false(result.ineffective);
	rat.min_metal_to_hit = 0;
	lf_formulas_calculate_attack_full(player, NULL, monster, &rat, 113, -1, LF_SWING_DIRECTION_DOWN,
	                                  FALSE, random, &result);
	g_assert_false(result.ineffective);

	/* the item wrapper with no weapon is the hand-to-hand path */
	lf_formulas_calculate_attack(player, monster, NULL, LF_SWING_DIRECTION_LEFT, FALSE,
	                             0.2f, random, &result);
	g_assert_cmpint(result.damage, >=, 0);
}

static void
test_formulas_attack_enemies(void)
{
	g_autoptr(LfEntity) monster = NULL;
	g_autoptr(LfEntity) fighter = NULL;
	g_autoptr(LfEntity) player = NULL;
	g_autoptr(LfCareer) career = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfRandom) replay = NULL;
	LfMobileEnemy beast;
	LfMobileEnemy class_mobile;
	LfAttackResult result;
	gint total;
	gint i;

	player = make_entity(LF_ENTITY_KIND_PLAYER, 55);
	lf_entity_set_skill(player, LF_SKILL_DODGING, 20);
	lf_entity_set_armor_value(player, LF_BODY_PART_CHEST, 80);

	/* a monster with three natural attacks (the third never used: 0) */
	monster = make_entity(LF_ENTITY_KIND_MONSTER, 60);
	lf_entity_set_level(monster, 5);
	lf_entity_set_skill(monster, LF_SKILL_HAND_TO_HAND, 55);
	lf_entity_set_skill(monster, LF_SKILL_CRITICAL_STRIKE, 55);
	career = lf_career_new();
	career->humanoid_attack_modifier = LF_ATTACK_MODIFIER_BONUS;
	lf_entity_set_career(monster, career);
	mobile_init(&beast, 4);
	beast.min_damage = 2;
	beast.max_damage = 9;
	beast.min_damage2 = 1;
	beast.max_damage2 = 3;

	random = lf_random_new(4242);
	replay = lf_random_new(4242);
	total = 0;
	for (i = 0; i < 300; i++) {
		gint damage;
		gboolean any;
		gint attack;
		LfBodyPart part;

		part = replay_part(replay);
		damage = 0;
		any = FALSE;
		for (attack = 0; attack < 3; attack++) {
			gint min_damage;
			gint max_damage;
			gint hit_damage;
			gboolean critical;

			min_damage = attack == 0 ? 2 : attack == 1 ? 1 : 0;
			max_damage = attack == 0 ? 9 : attack == 1 ? 3 : 0;
			hit_damage = 0;
			if (lf_random_range(replay, 0, 100) < 50 && min_damage > 0 &&
			    replay_hit(monster, player, 55, part, replay, &critical)) {
				any = TRUE;
				hit_damage = lf_random_range(replay, min_damage, max_damage + 1);
				damage += hit_damage;
			}
			/* bonus against humanoids: +level per landed attack */
			if (hit_damage > 0)
				damage += 5;
		}
		lf_formulas_calculate_attack_full(monster, &beast, player, NULL, -1, -1,
		                                  LF_SWING_DIRECTION_NONE, FALSE, random, &result);
		g_assert_cmpint(result.body_part, ==, part);
		g_assert_cmpint(result.hit, ==, any);
		g_assert_cmpint(result.damage, ==, damage);
		g_assert_false(result.backstab);
		total += damage;
	}
	g_assert_cmpint(total, >, 0);
	g_assert_cmpuint(lf_random_next_u32(random), ==, lf_random_next_u32(replay));

	/* a class enemy prefers its natural attack when it averages more,
	 * then fights hand-to-hand (no strength bonus for enemies) */
	fighter = make_entity(LF_ENTITY_KIND_CLASS, 50);
	lf_entity_set_skill(fighter, LF_SKILL_HAND_TO_HAND, 50);
	mobile_init(&class_mobile, 144);
	class_mobile.affinity = LF_MOBILE_AFFINITY_HUMAN;
	class_mobile.min_damage = 5;
	class_mobile.max_damage = 20;
	for (i = 0; i < 100; i++) {
		LfBodyPart part;
		gboolean critical;
		gint damage;

		part = replay_part(replay);
		damage = 0;
		if (replay_hit(fighter, player, 50, part, replay, &critical))
			damage = lf_random_range(replay, 6, 12);
		lf_formulas_calculate_attack_full(fighter, &class_mobile, player, NULL, 113, 1,
		                                  LF_SWING_DIRECTION_NONE, TRUE, random, &result);
		g_assert_cmpint(result.damage, ==, damage);
	}

	/* ...and its weapon when the weapon averages more (dai-katana 12 > 4) */
	class_mobile.min_damage = 1;
	class_mobile.max_damage = 8;
	lf_entity_set_skill(fighter, LF_SKILL_LONG_BLADE, 70);
	for (i = 0; i < 100; i++) {
		LfBodyPart part;
		gboolean critical;
		gint damage;

		part = replay_part(replay);
		damage = 0;
		if (replay_hit(fighter, player, 70 + 30, part, replay, &critical)) {
			damage = lf_random_range(replay, 3, 22) + 0 + 3;
			if (damage < 1)
				damage = 0;
		}
		lf_formulas_calculate_attack_full(fighter, &class_mobile, player, NULL, 123, 5,
		                                  LF_SWING_DIRECTION_NONE, FALSE, random, &result);
		g_assert_cmpint(result.damage, ==, damage);
	}
	g_assert_cmpuint(lf_random_next_u32(random), ==, lf_random_next_u32(replay));
}

static void
test_formulas_successful_hit_clamp(void)
{
	g_autoptr(LfEntity) attacker = NULL;
	g_autoptr(LfEntity) target = NULL;
	g_autoptr(LfRandom) random = NULL;
	gint hits;
	gint i;

	attacker = make_entity(LF_ENTITY_KIND_CLASS, 50);
	target = make_entity(LF_ENTITY_KIND_CLASS, 50);
	random = lf_random_new(8);

	/* the chance is clamped to 3 .. 97: never certain either way */
	hits = 0;
	for (i = 0; i < 4000; i++)
		hits += lf_formulas_calculate_successful_hit(attacker, target, 1000, LF_BODY_PART_HEAD, random);
	g_assert_cmpint(hits, >, 3700);
	g_assert_cmpint(hits, <, 4000);
	hits = 0;
	for (i = 0; i < 4000; i++)
		hits += lf_formulas_calculate_successful_hit(attacker, target, -1000, LF_BODY_PART_HEAD, random);
	g_assert_cmpint(hits, >, 0);
	g_assert_cmpint(hits, <, 300);
}

static void
test_formulas_saving_throws(void)
{
	g_autoptr(LfEntity) target = NULL;
	g_autoptr(LfCareer) career = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfRandom) replay = NULL;
	guint fire;
	guint frost;
	guint poison;
	gint i;

	target = make_entity(LF_ENTITY_KIND_PLAYER, 50);
	fire = LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_FIRE);
	frost = LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_FROST);
	poison = LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_POISON);

	/* 50 + Willpower / 10, clamped 5 .. 95 */
	g_assert_cmpint(lf_formulas_saving_throw_chance(target, fire, 0), ==, 55);
	g_assert_cmpint(lf_formulas_saving_throw_chance(target, fire, 20), ==, 75);
	g_assert_cmpint(lf_formulas_saving_throw_chance(target, fire, 45), ==, 95);
	g_assert_cmpint(lf_formulas_saving_throw_chance(target, fire, -80), ==, 5);
	g_assert_cmpint(lf_formulas_saving_throw_chance(target, fire, 50), ==, 100);

	career = lf_career_new();
	career->tolerances[LF_RESISTANCE_FIRE] = LF_TOLERANCE_IMMUNE;
	career->tolerances[LF_RESISTANCE_FROST] = LF_TOLERANCE_RESISTANT;
	career->tolerances[LF_RESISTANCE_POISON] = LF_TOLERANCE_CRITICAL_WEAKNESS;
	career->tolerances[LF_RESISTANCE_SHOCK] = LF_TOLERANCE_LOW_TOLERANCE;
	lf_entity_set_career(target, career);
	lf_entity_set_permanent_attribute(target, LF_ATTRIBUTE_WILLPOWER, 70);

	g_assert_cmpint(lf_formulas_saving_throw_chance(target, fire, 0), ==, 100);
	g_assert_cmpint(lf_formulas_saving_throw_chance(target, frost, 0), ==, 75 + 7);
	g_assert_cmpint(lf_formulas_saving_throw_chance(target, poison, 0), ==, 7);
	g_assert_cmpint(lf_formulas_saving_throw_chance(target, LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_SHOCK), 0),
	                ==, 25 + 7);
	/* mixed flags add once each: immune + critical weakness = 50 */
	g_assert_cmpint(lf_formulas_saving_throw_chance(target, fire | poison, 0), ==, 57);
	g_assert_cmpint(lf_formulas_saving_throw_chance(target, frost | poison, 0), ==, 32);
	g_assert_cmpint(lf_formulas_saving_throw_chance(target, 0, 0), ==, 57);

	/* SavingThrow: perfect immunity never lands, otherwise prorated */
	random = lf_random_new(11);
	replay = lf_random_new(11);
	for (i = 0; i < 500; i++) {
		gint roll;
		gint expected;
		gfloat scaled;

		g_assert_cmpint(lf_formulas_saving_throw(target, fire, 0, random), ==, 0);

		roll = lf_random_dice100(replay);
		expected = 100;
		if (roll <= 82)
			expected = 62 <= roll ? 100 - 5 * (82 - roll) : 0;
		g_assert_cmpint(lf_formulas_saving_throw(target, frost, 0, random), ==, expected);

		roll = lf_random_dice100(replay);
		expected = 100;
		if (roll <= 7)
			expected = 100 - 5 * (7 - roll);
		scaled = (gfloat)37 * ((gfloat)expected / 100.0f);
		g_assert_cmpint(lf_formulas_modify_effect_amount(target, poison, 37, random), ==, (gint)scaled);
	}
	g_assert_cmpuint(lf_random_next_u32(random), ==, lf_random_next_u32(replay));
}

/* the same seed gives the same fight, a different seed a different one */
static void
test_formulas_determinism(void)
{
	g_autoptr(LfEntity) player = NULL;
	g_autoptr(LfEntity) monster = NULL;
	LfMobileEnemy rat;
	gint run[3][64];
	guint64 seeds[3];
	guint s;
	gint i;

	player = make_entity(LF_ENTITY_KIND_PLAYER, 60);
	lf_entity_set_skill(player, LF_SKILL_LONG_BLADE, 70);
	monster = make_entity(LF_ENTITY_KIND_MONSTER, 40);
	mobile_init(&rat, 0);
	seeds[0] = 5;
	seeds[1] = 5;
	seeds[2] = 6;
	for (s = 0; s < 3; s++) {
		g_autoptr(LfRandom) random = NULL;

		random = lf_random_new(seeds[s]);
		for (i = 0; i < 64; i++) {
			LfAttackResult result;

			lf_formulas_calculate_attack_full(player, NULL, monster, &rat, 120, 3,
			                                  LF_SWING_DIRECTION_DOWN, FALSE, random, &result);
			run[s][i] = result.damage * 10 + (gint)result.body_part;
		}
	}
	g_assert_cmpmem(run[0], sizeof(run[0]), run[1], sizeof(run[1]));
	g_assert_true(memcmp(run[0], run[2], sizeof(run[0])) != 0);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/rules/random/golden", test_random_golden);
	g_test_add_func("/rules/random/ranges", test_random_ranges);
	g_test_add_func("/rules/random/unbiased", test_random_unbiased);
	g_test_add_func("/rules/random/state", test_random_state);
	g_test_add_func("/rules/tables/builtin", test_tables_builtin);
	g_test_add_func("/rules/tables/builtin-content", test_tables_builtin_content);
	g_test_add_func("/rules/tables/parse", test_tables_parse);
	g_test_add_func("/rules/tables/errors", test_tables_errors);
	g_test_add_func("/rules/tables/directory", test_tables_directory);
	g_test_add_func("/rules/formulas/attributes", test_formulas_attributes);
	g_test_add_func("/rules/formulas/levels", test_formulas_levels);
	g_test_add_func("/rules/formulas/weapons-armor", test_formulas_weapons_and_armor);
	g_test_add_func("/rules/formulas/combat-values", test_formulas_combat_values);
	g_test_add_func("/rules/formulas/to-hit", test_formulas_to_hit_components);
	g_test_add_func("/rules/formulas/enemy-type-bonus", test_formulas_enemy_type_bonus);
	g_test_add_func("/rules/formulas/rolls", test_formulas_rolls);
	g_test_add_func("/rules/formulas/materials", test_formulas_materials);
	g_test_add_func("/rules/formulas/attack-player", test_formulas_attack_player);
	g_test_add_func("/rules/formulas/attack-enemies", test_formulas_attack_enemies);
	g_test_add_func("/rules/formulas/hit-clamp", test_formulas_successful_hit_clamp);
	g_test_add_func("/rules/formulas/saving-throws", test_formulas_saving_throws);
	g_test_add_func("/rules/formulas/determinism", test_formulas_determinism);

	return g_test_run();
}

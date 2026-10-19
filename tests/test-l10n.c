/*
 * test-l10n.c - localization (M9, U9.6)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The built-in English table against the sources, engine string lookup
 * and fallback, printf safety, plural rules, CSV tables with quoted and
 * multiline values, translation pack discovery and errors, the
 * precedence of a pack's TEXT.RSC records, books, quests and name banks
 * over the classic data, Daggerfall Unity's RSC markup, switching the
 * language at run time through the configuration, and the classic
 * skin's fallback glyphs for characters its FNT fonts lack (built
 * headless).  Every pack is a tiny synthetic one written here, with our
 * own strings.
 */

#include <librefall.h>
#include <libregnum.h>

#include <glib/gstdio.h>
#include <string.h>

#include "fixtures/lf-test-m4.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-writer.h"

/* --- helpers --- */

/* writes @contents to @dir/@relative, creating the directories */
static void
write_file(
	const gchar *dir,
	const gchar *relative,
	const gchar *contents
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *parent = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(dir, relative, NULL);
	parent = g_path_get_dirname(path);
	g_assert_cmpint(g_mkdir_with_parents(parent, 0755), ==, 0);
	g_assert_true(g_file_set_contents(path, contents, -1, &error));
	g_assert_no_error(error);
}

/* a French pack: the engine table, TEXT.RSC records, a book, a quest, names */
static gchar *
make_pack(void)
{
	g_autoptr(GError) error = NULL;
	gchar *dir;

	dir = g_dir_make_tmp("lf-l10n-pack-XXXXXX", &error);
	g_assert_no_error(error);
	write_file(dir, "Text/Librefall_Strings.csv",
		"\xEF\xBB\xBFKey,Value\r\n"
		"Options,R\xC3\xA9glages\r\n"
		"Quit the game?,Quitter le jeu\xC2\xA0?\r\n"
		"You cannot rest for more than %d hours.,Repos limit\xC3\xA9 \xC3\xA0 %d heures.\r\n"
		"\"Your rank: %s (%d).\n\",\"Votre rang : %s (%d).\n\"\r\n"
		"Not saved: %s,Pas enregistr\xC3\xA9 : %d\r\n"
		"%d hour#one,%d heure\r\n"
		"%d hour#other,%d heures\r\n");
	write_file(dir, "Text/Internal_Strings.csv",
		"Key,Value\n"
		"multi,\"premi\xC3\xA8re ligne\nseconde \"\"ligne\"\", avec virgule\n\"\n"
		"plain,simple\n");
	write_file(dir, "Text/Internal_RSC.csv",
		"Key,Value\n"
		"2000,\"Description invent\xC3\xA9" "e[/center]\nsur deux lignes[/left]\n[/end]\"\n"
		"9999,\"Un enregistrement que TEXT.RSC n'a pas[/record]Second[/end]\"\n");
	write_file(dir, "Text/Books/BOK00001-LOC.txt",
		"Title: Le Livre Invent\xC3\xA9\n"
		"Author: Personne\n"
		"IsNaughty: False\n"
		"Price: 123\n"
		"IsUnique: False\n"
		"WhenVarSet:\n"
		"Content:\n"
		"[/font=2]\n"
		"[/center]Chapitre un\n"
		"Il \xC3\xA9tait une fois.\n");
	write_file(dir, "Text/Quests/TESTQ-LOC.txt",
		"-- a localized quest of our own\n"
		"Quest: TESTQ\n"
		"DisplayName: La Qu\xC3\xAAte d'essai\n"
		"QRC:\n"
		"\n"
		"QuestorOffer:  [1000]\n"
		"<ce>Voulez-vous m'aider ?\n"
		"\n"
		"Message:  1011\n"
		"Premi\xC3\xA8re ligne.\n"
		"\n"
		"Encore une ligne du m\xC3\xAAme message.\n"
		"\n"
		"QBN:\n"
		"ignored lines\n");
	write_file(dir, "Text/NameGen.txt",
		"{ \"Breton\": { \"setCount\": 2, \"sets\": ["
		" { \"setIndex\": 0, \"parts\": [ \"\xC3\x89lo\", \"Ma\" ] },"
		" { \"setIndex\": 1, \"parts\": [ \"\xC3\xAF" "se\" ] } ] } }\n");
	return dir;
}

static void
remove_tree(const gchar *dir)
{
	g_autoptr(GDir) d = NULL;
	const gchar *name;

	d = g_dir_open(dir, 0, NULL);
	while (d != NULL && (name = g_dir_read_name(d)) != NULL) {
		g_autofree gchar *path = g_build_filename(dir, name, NULL);

		if (g_file_test(path, G_FILE_TEST_IS_DIR))
			remove_tree(path);
		else
			g_unlink(path);
	}
	g_rmdir(dir);
}

/* --- the built-in table --- */

static void
collect_sources(
	const gchar *dir,
	GPtrArray   *out
){
	g_autoptr(GDir) d = NULL;
	const gchar *name;

	d = g_dir_open(dir, 0, NULL);
	g_assert_nonnull(d);
	while ((name = g_dir_read_name(d)) != NULL) {
		g_autofree gchar *path = g_build_filename(dir, name, NULL);

		if (g_file_test(path, G_FILE_TEST_IS_DIR))
			collect_sources(path, out);
		else if (g_str_has_suffix(name, ".c"))
			g_ptr_array_add(out, g_steal_pointer(&path));
	}
}

static gint
compare_paths(
	gconstpointer a,
	gconstpointer b
){
	return strcmp(*(const gchar * const *)a, *(const gchar * const *)b);
}

static void
test_builtin_table_current(void)
{
	g_autoptr(GPtrArray) files = NULL;
	g_autoptr(GPtrArray) table = NULL;
	g_autoptr(GHashTable) seen = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *src = NULL;
	guint row;
	guint i;

	files = g_ptr_array_new_with_free_func(g_free);
	src = g_build_filename(LF_DEV_PROJECT_DIR, "src", NULL);
	collect_sources(src, files);
	g_ptr_array_sort(files, compare_paths);

	table = lrg_csv_parse(lf_l10n_get_builtin_csv(), -1, ',', &error);
	g_assert_no_error(error);
	g_assert_cmpuint(table->len, >, 100);
	g_assert_cmpstr(((gchar **)g_ptr_array_index(table, 0))[0], ==, "Key");

	/* the table is the scan of every source, each key once, in order */
	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	row = 1;
	for (i = 0; i < files->len; i++) {
		g_autofree gchar *source = NULL;
		g_autoptr(GPtrArray) rows = NULL;
		guint r;

		g_assert_true(g_file_get_contents(g_ptr_array_index(files, i), &source, NULL, NULL));
		rows = lf_l10n_scan_source(source, &error);
		if (rows == NULL)
			g_error("%s: %s", (const gchar *)g_ptr_array_index(files, i), error->message);
		for (r = 0; r < rows->len; r++) {
			gchar **want;
			gchar **have;

			want = (gchar **)g_ptr_array_index(rows, r);
			if (g_hash_table_contains(seen, want[0]))
				continue;
			g_hash_table_add(seen, g_strdup(want[0]));
			if (row >= table->len)
				g_error("data/l10n/en.csv lacks \"%s\" (%s): run make regen",
				        want[0], (const gchar *)g_ptr_array_index(files, i));
			have = (gchar **)g_ptr_array_index(table, row);
			if (g_strcmp0(have[0], want[0]) != 0 || g_strcmp0(have[1], want[1]) != 0)
				g_error("data/l10n/en.csv row %u is \"%s\", the sources say \"%s\": "
				        "run make regen", row, have[0], want[0]);
			row++;
		}
	}
	g_assert_cmpuint(row, ==, table->len);

	/* some strings of the front end, options, HUD pieces and M8 windows */
	g_assert_true(lf_l10n_is_builtin_key("Options"));
	g_assert_true(lf_l10n_is_builtin_key("Quit the game?"));
	g_assert_true(lf_l10n_is_builtin_key("Interface scale"));
	g_assert_true(lf_l10n_is_builtin_key("Key bindings"));
	g_assert_false(lf_l10n_is_builtin_key("PauseMenuOptions"));
}

static void
test_scan_source(void)
{
	g_autoptr(GPtrArray) rows = NULL;
	g_autoptr(GError) error = NULL;
	gchar **row;

	rows = lf_l10n_scan_source(
		"#define LF_TR(s) lf_tr(s)\n"
		"/* LF_TR(\"in a comment\") */\n"
		"static const gchar *a = LF_N(\"Plain\");\n"
		"x = LF_TR(\"Two \" \"parts\\n\\t\\\"q\\\" \\x41\\101\");\n"
		"y = \"LF_TR(not a marker)\";\n"
		"z = LF_TRN(\"%d day\", \"%d days\", n);\n"
		"MY_LF_TR(\"not this one\");\n", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(rows->len, ==, 4);
	row = (gchar **)g_ptr_array_index(rows, 0);
	g_assert_cmpstr(row[0], ==, "Plain");
	row = (gchar **)g_ptr_array_index(rows, 1);
	g_assert_cmpstr(row[0], ==, "Two parts\n\t\"q\" AA");
	row = (gchar **)g_ptr_array_index(rows, 2);
	g_assert_cmpstr(row[0], ==, "%d day#one");
	g_assert_cmpstr(row[1], ==, "%d day");
	row = (gchar **)g_ptr_array_index(rows, 3);
	g_assert_cmpstr(row[0], ==, "%d day#other");
	g_assert_cmpstr(row[1], ==, "%d days");

	/* a marker must take a literal */
	g_clear_pointer(&rows, g_ptr_array_unref);
	rows = lf_l10n_scan_source("x = LF_TR(name);\n", &error);
	g_assert_null(rows);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	rows = lf_l10n_scan_source("x = LF_TR(\"open\n", &error);
	g_assert_null(rows);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* --- lookups --- */

static void
test_lookup_and_fallback(void)
{
	g_autoptr(LfL10n) l10n = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) names = NULL;
	g_autofree gchar *pack = NULL;
	const gchar *text;

	l10n = lf_l10n_new();
	/* English without a pack: every string is itself */
	g_assert_false(lf_l10n_has_pack(l10n));
	g_assert_cmpstr(lf_l10n_get_language(l10n), ==, "en");
	g_assert_cmpstr(lf_l10n_translate(l10n, "Options"), ==, "Options");
	g_assert_null(lf_l10n_lookup(l10n, "Internal_Strings", "plain"));

	pack = make_pack();
	g_assert_true(lf_l10n_load(l10n, "fr_FR.UTF-8", pack, &error));
	g_assert_no_error(error);
	g_assert_true(lf_l10n_has_pack(l10n));
	g_assert_cmpstr(lf_l10n_get_language(l10n), ==, "fr_FR");
	g_assert_cmpstr(lf_l10n_get_pack_path(l10n), ==, pack);

	names = lf_l10n_list_collections(l10n);
	g_assert_cmpuint(g_strv_length(names), ==, 3);
	g_assert_cmpstr(names[0], ==, "Internal_RSC");
	g_assert_cmpstr(names[2], ==, "Librefall_Strings");

	/* the engine table, interned, and English for what it lacks */
	text = lf_l10n_translate(l10n, "Options");
	g_assert_cmpstr(text, ==, "R\xC3\xA9glages");
	g_assert_true(text == g_intern_string("R\xC3\xA9glages"));
	g_assert_true(lf_l10n_translate(l10n, "Options") == text);
	g_assert_cmpstr(lf_l10n_translate(l10n, "Not translated"), ==, "Not translated");
	g_assert_cmpstr(lf_l10n_translate(l10n, "Your rank: %s (%d).\n"), ==, "Votre rang : %s (%d).\n");

	/* a translation with other conversions is refused once */
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*Not saved: %s*refused*");
	g_assert_cmpstr(lf_l10n_translate(l10n, "Not saved: %s"), ==, "Not saved: %s");
	g_test_assert_expected_messages();
	g_assert_cmpstr(lf_l10n_translate(l10n, "Not saved: %s"), ==, "Not saved: %s");

	/* French plurals: 0 and 1 are singular */
	g_assert_cmpstr(lf_l10n_translate_plural(l10n, "%d hour", "%d hours", 0), ==, "%d heure");
	g_assert_cmpstr(lf_l10n_translate_plural(l10n, "%d hour", "%d hours", 1), ==, "%d heure");
	g_assert_cmpstr(lf_l10n_translate_plural(l10n, "%d hour", "%d hours", 5), ==, "%d heures");
	g_assert_cmpstr(lf_l10n_translate_plural(l10n, "%d day", "%d days", 5), ==, "%d days");

	/* other collections: any case, quoted multiline values kept */
	g_assert_cmpstr(lf_l10n_lookup(l10n, "internal_strings", "plain"), ==, "simple");
	g_assert_cmpstr(lf_l10n_lookup(l10n, "Internal_Strings", "multi"), ==,
	                "premi\xC3\xA8re ligne\nseconde \"ligne\", avec virgule");
	g_assert_null(lf_l10n_lookup(l10n, "Internal_Strings", "missing"));
	g_assert_null(lf_l10n_lookup(l10n, "No_Such_Table", "plain"));

	/* reset: English again */
	lf_l10n_reset(l10n);
	g_assert_cmpstr(lf_l10n_translate(l10n, "Options"), ==, "Options");
	remove_tree(pack);
}

static void
test_format_compatible(void)
{
	g_assert_true(lf_l10n_format_compatible("%d of %s", "%3d de %-5s"));
	g_assert_true(lf_l10n_format_compatible("100%% done", "fini"));
	g_assert_true(lf_l10n_format_compatible("%lu items, %.1f kg", "%lu objets, %.2f kg"));
	g_assert_false(lf_l10n_format_compatible("%d of %s", "%s de %d"));
	g_assert_false(lf_l10n_format_compatible("%d", "%d %s"));
	g_assert_false(lf_l10n_format_compatible("%d", "%ld"));
	g_assert_false(lf_l10n_format_compatible("%d", "%n%d"));
	g_assert_false(lf_l10n_format_compatible("%d", "%*d"));
	g_assert_false(lf_l10n_format_compatible("%d %s", "%2$s %1$d"));
	g_assert_false(lf_l10n_format_compatible("plain", "trailing %"));
	g_assert_false(lf_l10n_format_compatible("plain", "%s"));
}

static void
test_pack_errors(void)
{
	g_autoptr(LfL10n) l10n = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *pack = NULL;
	g_autofree gchar *empty = NULL;
	g_autofree gchar *broken = NULL;

	l10n = lf_l10n_new();
	pack = make_pack();
	g_assert_true(lf_l10n_load(l10n, "fr", pack, &error));

	/* a missing explicit pack is an error and changes nothing */
	g_assert_false(lf_l10n_load(l10n, "de", "/nonexistent/pack", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_cmpstr(lf_l10n_get_language(l10n), ==, "fr");
	g_assert_cmpstr(lf_l10n_translate(l10n, "Options"), ==, "R\xC3\xA9glages");

	/* a directory with nothing of a pack */
	empty = g_dir_make_tmp("lf-l10n-empty-XXXXXX", NULL);
	g_assert_false(lf_l10n_load(l10n, "de", empty, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	write_file(empty, "Text/readme.txt", "nothing here\n");
	g_assert_false(lf_l10n_load(l10n, "de", empty, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);

	/* a table that does not parse */
	broken = g_dir_make_tmp("lf-l10n-broken-XXXXXX", NULL);
	write_file(broken, "Text/Librefall_Strings.csv", "Key,Value\nOptions,\"never closed\n");
	g_assert_false(lf_l10n_load(l10n, "de", broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	remove_tree(broken);
	g_free(broken);
	broken = g_dir_make_tmp("lf-l10n-broken-XXXXXX", NULL);
	write_file(broken, "Text/NameGen.txt", "{ \"Breton\": [ 1, 2 ] }");
	g_assert_false(lf_l10n_load(l10n, "de", broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a language that is not a code */
	g_assert_false(lf_l10n_load(l10n, "../../etc", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_cmpstr(lf_l10n_get_language(l10n), ==, "fr");

	/* a language without a pack runs in English */
	g_assert_true(lf_l10n_load(l10n, "en", NULL, &error));
	g_assert_false(lf_l10n_has_pack(l10n));
	g_assert_cmpstr(lf_l10n_translate(l10n, "Options"), ==, "Options");

	remove_tree(pack);
	remove_tree(empty);
	remove_tree(broken);
}

static void
test_installed_and_auto(void)
{
	g_autoptr(LfL10n) l10n = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *installed = NULL;

	l10n = lf_l10n_new();
	/* $XDG_DATA_HOME/librefall/translations/CODE (isolated by the test) */
	installed = g_build_filename(g_get_user_data_dir(), "librefall", "translations", "de", NULL);
	write_file(installed, "Text/Librefall_Strings.csv", "Key,Value\nOptions,Optionen\n");

	/* an explicit language finds its pack, a region its base language's */
	g_assert_true(lf_l10n_load(l10n, "de_AT", NULL, &error));
	g_assert_no_error(error);
	g_assert_true(lf_l10n_has_pack(l10n));
	g_assert_cmpstr(lf_l10n_translate(l10n, "Options"), ==, "Optionen");

	/* auto: the environment's languages, the first with a pack */
	g_setenv("LANGUAGE", "xx:de", TRUE);
	g_assert_true(lf_l10n_load(l10n, "auto", NULL, &error));
	g_assert_cmpstr(lf_l10n_get_language(l10n), ==, "de");
	g_assert_cmpstr(lf_l10n_translate(l10n, "Options"), ==, "Optionen");

	/* auto without an installed pack: the first language, in English */
	g_setenv("LANGUAGE", "xx", TRUE);
	g_assert_true(lf_l10n_load(l10n, NULL, NULL, &error));
	g_assert_cmpstr(lf_l10n_get_language(l10n), ==, "xx");
	g_assert_false(lf_l10n_has_pack(l10n));
	g_unsetenv("LANGUAGE");
	remove_tree(installed);
}

/* --- game text precedence --- */

static void
test_rsc_markup(void)
{
	g_autoptr(GPtrArray) tokens = NULL;
	const LfTextToken *t;

	tokens = lf_text_rsc_tokens_from_markup(
		"Line one[/center]\n[/pos:x=20,y=0]%dam [/font=4]x[/newline]"
		"[/input][/color=ff0000][/unknown]after[/record]next[/end]never");
	g_assert_cmpuint(tokens->len, ==, 13);
	t = g_ptr_array_index(tokens, 0);
	g_assert_cmpint(t->type, ==, LF_TEXT_TOKEN_TEXT);
	g_assert_cmpstr(t->text, ==, "Line one");
	t = g_ptr_array_index(tokens, 1);
	g_assert_cmpint(t->type, ==, LF_TEXT_TOKEN_JUSTIFY_CENTER);
	t = g_ptr_array_index(tokens, 2);
	g_assert_cmpint(t->type, ==, LF_TEXT_TOKEN_POSITION);
	g_assert_cmpint(t->x, ==, 20);
	t = g_ptr_array_index(tokens, 3);
	g_assert_cmpstr(t->text, ==, "%dam ");
	t = g_ptr_array_index(tokens, 4);
	g_assert_cmpint(t->type, ==, LF_TEXT_TOKEN_FONT);
	g_assert_cmpint(t->x, ==, 4);
	t = g_ptr_array_index(tokens, 6);
	g_assert_cmpint(t->type, ==, LF_TEXT_TOKEN_NEW_LINE);
	t = g_ptr_array_index(tokens, 7);
	g_assert_cmpint(t->type, ==, LF_TEXT_TOKEN_INPUT_CURSOR);
	t = g_ptr_array_index(tokens, 8);
	g_assert_cmpint(t->type, ==, LF_TEXT_TOKEN_OTHER);
	g_assert_cmpstr(t->text, ==, "[/color=ff0000]");
	t = g_ptr_array_index(tokens, 9);
	g_assert_cmpint(t->type, ==, LF_TEXT_TOKEN_TEXT);
	g_assert_cmpstr(t->text, ==, "[/unknown]");
	t = g_ptr_array_index(tokens, 11);
	g_assert_cmpint(t->type, ==, LF_TEXT_TOKEN_SUBRECORD_SEPARATOR);
	t = g_ptr_array_index(tokens, 12);
	g_assert_cmpstr(t->text, ==, "next");
}

static void
test_rsc_precedence(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfTextRsc) rsc = NULL;
	g_autoptr(GPtrArray) classic = NULL;
	g_autoptr(GPtrArray) translated = NULL;
	g_autoptr(GPtrArray) added = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *pack = NULL;
	LfL10n *l10n;
	const LfTextToken *t;

	bytes = lf_tm4_text_rsc();
	rsc = lf_text_rsc_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	l10n = lf_l10n_get_default();
	lf_l10n_reset(l10n);

	/* without a pack: the file's record */
	classic = lf_text_rsc_get_tokens(rsc, LF_TM4_TEXT_RACE_BASE, &error);
	g_assert_no_error(error);
	t = g_ptr_array_index(classic, 0);
	g_assert_cmpstr(t->text, ==, "Invented race description 0.");
	g_assert_null(lf_text_rsc_get_tokens(rsc, 9999, NULL));

	/* with one: the pack's record wins, and adds records */
	pack = make_pack();
	g_assert_true(lf_l10n_load(l10n, "fr", pack, &error));
	translated = lf_text_rsc_get_tokens(rsc, LF_TM4_TEXT_RACE_BASE, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(translated->len, ==, 4);
	t = g_ptr_array_index(translated, 0);
	g_assert_cmpstr(t->text, ==, "Description invent\xC3\xA9" "e");
	t = g_ptr_array_index(translated, 3);
	g_assert_cmpint(t->type, ==, LF_TEXT_TOKEN_JUSTIFY_LEFT);
	added = lf_text_rsc_get_tokens(rsc, 9999, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(added->len, ==, 3);
	/* records the pack leaves alone stay classic */
	g_clear_pointer(&classic, g_ptr_array_unref);
	classic = lf_text_rsc_get_tokens(rsc, LF_TM4_TEXT_RACE_BASE + 1, &error);
	g_assert_no_error(error);
	t = g_ptr_array_index(classic, 0);
	g_assert_cmpstr(t->text, ==, "Invented race description 1.");

	lf_l10n_reset(l10n);
	remove_tree(pack);
}

static void
test_book_precedence(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfBookFile) book = NULL;
	g_autoptr(GPtrArray) tokens = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *pack = NULL;
	LfL10n *l10n;
	const LfTextToken *t;

	arena2 = g_dir_make_tmp("lf-l10n-arena2-XXXXXX", NULL);
	vfs = lf_vfs_new(arena2);
	l10n = lf_l10n_get_default();
	lf_l10n_reset(l10n);

	/* no classic book and no pack: not found */
	book = lf_book_catalog_open(vfs, 1, &error);
	g_assert_null(book);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* the localized book comes first */
	pack = make_pack();
	g_assert_true(lf_l10n_load(l10n, "fr", pack, &error));
	book = lf_book_catalog_open(vfs, 1, &error);
	g_assert_no_error(error);
	g_assert_nonnull(book);
	g_assert_cmpstr(lf_book_file_get_title(book), ==, "Le Livre Invent\xC3\xA9");
	g_assert_cmpstr(lf_book_file_get_author(book), ==, "Personne");
	g_assert_false(lf_book_file_is_naughty(book));
	g_assert_cmpuint(lf_book_file_get_price(book), ==, 123);
	g_assert_cmpuint(lf_book_file_get_page_count(book), ==, 1);
	tokens = lf_book_file_get_page_tokens(book, 0, &error);
	g_assert_no_error(error);
	t = g_ptr_array_index(tokens, 0);
	g_assert_cmpint(t->type, ==, LF_TEXT_TOKEN_FONT);
	g_assert_cmpint(t->x, ==, 2);
	t = g_ptr_array_index(tokens, 3);
	g_assert_cmpint(t->type, ==, LF_TEXT_TOKEN_TEXT);
	g_assert_cmpstr(t->text, ==, "Chapitre un");
	g_assert_null(lf_book_file_get_page_tokens(book, 1, NULL));

	/* broken localized books */
	g_clear_object(&book);
	book = lf_book_file_new_from_localized("Title: x\nno content line\n", -1, &error);
	g_assert_null(book);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	book = lf_book_file_new_from_localized("Price: lots\nContent:\n", -1, &error);
	g_assert_null(book);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	book = lf_book_file_new_from_localized("IsNaughty: maybe\nContent:\n", -1, &error);
	g_assert_null(book);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	book = lf_book_file_new_from_localized("Content:\n\xC3\x28", -1, &error);
	g_assert_null(book);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	lf_l10n_reset(l10n);
	remove_tree(pack);
	remove_tree(arena2);
}

static void
test_quest_localized(void)
{
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *pack = NULL;
	g_autofree gchar *text = NULL;
	const gchar *offer[] = { "Will you help me?", NULL };
	const gchar *other[] = { "Kept in English.", NULL };
	const LfQuestMessage *message;
	LfL10n *l10n;

	l10n = lf_l10n_get_default();
	pack = make_pack();
	g_assert_true(lf_l10n_load(l10n, "fr", pack, &error));
	/* "TESTQ", "TESTQ.txt" and "TESTQ-LOC" name the same file */
	text = lf_l10n_get_quest_text(l10n, "TESTQ.txt");
	g_assert_nonnull(text);
	g_free(lf_l10n_get_quest_text(l10n, "TESTQ-LOC.txt"));
	g_assert_null(lf_l10n_get_quest_text(l10n, "OTHER"));

	quest = lf_quest_new("TESTQ", LF_QUEST_SOURCE_DFU);
	lf_quest_set_display_name(quest, "The Test Quest");
	g_assert_true(lf_quest_add_message(quest, 1000, offer));
	g_assert_true(lf_quest_add_message(quest, 1012, other));

	g_assert_cmpint(lf_quest_apply_localized(quest, text, NULL, &error), ==, 2);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_quest_get_display_name(quest), ==, "La Qu\xC3\xAAte d'essai");
	message = lf_quest_get_message(quest, 1000);
	g_assert_cmpstr(message->lines[0], ==, "<ce>Voulez-vous m'aider ?");
	g_assert_null(message->lines[1]);
	/* a blank line inside a message stays, a new message is added */
	message = lf_quest_get_message(quest, 1011);
	g_assert_nonnull(message);
	g_assert_cmpstr(message->lines[0], ==, "Premi\xC3\xA8re ligne.");
	g_assert_cmpstr(message->lines[1], ==, " ");
	g_assert_cmpstr(message->lines[2], ==, "Encore une ligne du m\xC3\xAAme message.");
	g_assert_null(message->lines[3]);
	message = lf_quest_get_message(quest, 1012);
	g_assert_cmpstr(message->lines[0], ==, "Kept in English.");

	/* broken files leave the quest alone */
	g_assert_cmpint(lf_quest_apply_localized(quest, "QRC:\nMessage:  1013\nx\n", NULL, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_quest_apply_localized(quest, "DisplayName: X\nQRC:\n", NULL, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_quest_apply_localized(quest,
		"DisplayName: X\nQRC:\nMessage:  ten\ntext\n", NULL, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_quest_get_message(quest, 1013));
	g_assert_cmpstr(lf_quest_get_display_name(quest), ==, "La Qu\xC3\xAAte d'essai");

	lf_l10n_reset(l10n);
	remove_tree(pack);
}

/* G7: translation packs inside mods (VFS overlays): merged under the player's pack, gone with the mod */
static void
test_vfs_packs(void)
{
	g_autoptr(LfL10n) l10n = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *mod_a = NULL;
	g_autofree gchar *mod_b = NULL;
	g_autofree gchar *player = NULL;

	arena2 = g_dir_make_tmp("lf-l10n-arena-XXXXXX", &error);
	mod_a = g_dir_make_tmp("lf-l10n-moda-XXXXXX", &error);
	mod_b = g_dir_make_tmp("lf-l10n-modb-XXXXXX", &error);
	player = g_dir_make_tmp("lf-l10n-player-XXXXXX", &error);
	g_assert_no_error(error);
	/* mod A translates two strings (a region's file: fr_CA over fr), mod B changes one */
	write_file(mod_a, "Translations/fr/Text/Librefall_Strings.csv",
		"Key,Value\nOptions,Options A\nQuit the game?,Quitter A\n");
	write_file(mod_a, "Translations/fr_CA/Text/Librefall_Strings.csv", "Key,Value\nQuit the game?,Quitter CA\n");
	write_file(mod_b, "Translations/fr/Text/Librefall_Strings.csv", "Key,Value\nOptions,Options B\n");
	/* the player's own pack changes "Options" again */
	write_file(player, "Text/Librefall_Strings.csv", "Key,Value\nOptions,Reglages\n");

	vfs = lf_vfs_new(arena2);
	l10n = lf_l10n_new();
	lf_l10n_attach_vfs(l10n, vfs);
	/* nothing mounted: nothing to translate */
	g_assert_true(lf_l10n_load(l10n, "fr", NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_l10n_translate(l10n, "Options"), ==, "Options");

	/* mod A mounts: a reload picks it up, with no pack of the player's */
	lf_vfs_add_overlay(vfs, mod_a, "mod-a");
	g_assert_true(lf_l10n_reload(l10n, &error));
	g_assert_cmpstr(lf_l10n_translate(l10n, "Options"), ==, "Options A");
	g_assert_cmpstr(lf_l10n_translate(l10n, "Quit the game?"), ==, "Quitter A");
	/* mod B above it: later wins */
	lf_vfs_add_overlay(vfs, mod_b, "mod-b");
	g_assert_true(lf_l10n_reload(l10n, &error));
	g_assert_cmpstr(lf_l10n_translate(l10n, "Options"), ==, "Options B");
	g_assert_cmpstr(lf_l10n_translate(l10n, "Quit the game?"), ==, "Quitter A");
	/* a regional language: its own file over the base's */
	g_assert_true(lf_l10n_load(l10n, "fr_CA", NULL, &error));
	g_assert_cmpstr(lf_l10n_translate(l10n, "Quit the game?"), ==, "Quitter CA");
	g_assert_cmpstr(lf_l10n_translate(l10n, "Options"), ==, "Options B");

	/* the player's pack wins over every mod */
	g_assert_true(lf_l10n_load(l10n, "fr", player, &error));
	g_assert_cmpstr(lf_l10n_translate(l10n, "Options"), ==, "Reglages");
	g_assert_cmpstr(lf_l10n_translate(l10n, "Quit the game?"), ==, "Quitter A");

	/* a mod unmounted: the reload forgets it (the last load, with the player's pack, repeats) */
	lf_vfs_remove_overlays(vfs, "mod-a");
	lf_vfs_remove_overlays(vfs, "mod-b");
	g_assert_true(lf_l10n_reload(l10n, &error));
	g_assert_cmpstr(lf_l10n_translate(l10n, "Quit the game?"), ==, "Quit the game?");
	g_assert_cmpstr(lf_l10n_translate(l10n, "Options"), ==, "Reglages");

	remove_tree(arena2);
	remove_tree(mod_a);
	remove_tree(mod_b);
	remove_tree(player);
}

/* G7: a language switch re-texts the quests a library already loaded (the pack's text, else the quest's own) */
static void
test_quests_follow_the_language(void)
{
	g_autoptr(LfQuestLibrary) library = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *pack = NULL;
	const LfQuestMessage *message;
	LfL10n *l10n;

	root = g_dir_make_tmp("lf-l10n-quests-XXXXXX", &error);
	g_assert_no_error(error);
	lf_tm6_write_quest_pack(root);
	library = lf_quest_library_new(NULL, root, LF_QUEST_SOURCE_MODE_DFU, &error);
	g_assert_no_error(error);
	pack = g_dir_make_tmp("lf-l10n-qpack-XXXXXX", &error);
	g_assert_no_error(error);
	write_file(pack, "Text/Librefall_Strings.csv", "Key,Value\nOptions,R\xC3\xA9glages\n");
	write_file(pack, "Text/Quests/TQTOWN-LOC.txt",
		"Quest: TQTOWN\n"
		"DisplayName: La Taverne d'essai\n"
		"QRC:\n"
		"\n"
		"QuestorOffer:  [1000]\n"
		"<ce>Portez ce mot.\n"
		"\n"
		"QBN:\n");

	l10n = lf_l10n_get_default();
	lf_l10n_reset(l10n);
	quest = lf_quest_library_load(library, "TQTOWN", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_quest_get_display_name(quest), ==, "The Tavern Test");
	g_assert_nonnull(strstr(lf_quest_get_message(quest, 1000)->lines[0], "Take this note"));

	/* the loaded object itself carries the new text */
	g_assert_true(lf_l10n_load(l10n, "fr", pack, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_quest_get_display_name(quest), ==, "La Taverne d'essai");
	message = lf_quest_get_message(quest, 1000);
	g_assert_nonnull(message);
	g_assert_cmpstr(message->lines[0], ==, "<ce>Portez ce mot.");
	/* the same object the library hands out again */
	{
		g_autoptr(LfQuest) again = lf_quest_library_load(library, "TQTOWN", &error);

		g_assert_true(again == quest);
	}
	/* and back to the quest's own text */
	lf_l10n_reset(l10n);
	g_assert_cmpstr(lf_quest_get_display_name(quest), ==, "The Tavern Test");
	g_assert_nonnull(strstr(lf_quest_get_message(quest, 1000)->lines[0], "Take this note"));
	remove_tree(pack);
	remove_tree(root);
}

/* G7: the template lists the configuration's enum nicks after the table */
static void
test_pack_names(void)
{
	/* the table itself stays the scan of the sources (test_builtin_table_current); enum nicks
	 * are not in it, so a pack can translate them only through the template */
	g_assert_false(lf_l10n_is_builtin_key("third-person"));
}

/* a NAMEGEN.DAT with one part per set ("B0S0", "B0S1", ...) */
static GBytes *
build_namegen(void)
{
	GByteArray *b;
	guint32 data;
	guint bank;
	guint set;

	b = g_byte_array_new();
	/* every bank's offsets and counts first, then the parts */
	data = LF_NAME_BANK_COUNT * LF_NAMEGEN_SETS_PER_BANK * 2 * 4;
	for (bank = 0; bank < LF_NAME_BANK_COUNT; bank++) {
		for (set = 0; set < LF_NAMEGEN_SETS_PER_BANK; set++)
			lf_tw_u32(b, data + (bank * LF_NAMEGEN_SETS_PER_BANK + set) * LF_NAMEGEN_PART_SIZE);
		for (set = 0; set < LF_NAMEGEN_SETS_PER_BANK; set++)
			lf_tw_u32(b, 1);
	}
	for (bank = 0; bank < LF_NAME_BANK_COUNT; bank++) {
		for (set = 0; set < LF_NAMEGEN_SETS_PER_BANK; set++) {
			gchar part[LF_NAMEGEN_PART_SIZE];

			memset(part, 0, sizeof(part));
			g_snprintf(part, sizeof(part), "B%uS%u", bank, set);
			g_byte_array_append(b, (const guint8 *)part, sizeof(part));
		}
	}
	return g_byte_array_free_to_bytes(b);
}

static void
test_namegen(void)
{
	g_autoptr(LfNamegenFile) json = NULL;
	g_autoptr(LfNamegenFile) merged = NULL;
	g_autoptr(LfNamegenFile) classic = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *pack = NULL;
	LfL10n *l10n;

	{
		static const gchar json_text[] =
			"\xEF\xBB\xBF{ \"Nord\": { \"sets\": [ { \"setIndex\": 2, "
			"\"parts\": [ \"Bj\xC3\xB6rn\" ] } ] }, \"Unknown\": 5 }";

		bytes = g_bytes_new_static(json_text, strlen(json_text));
	}
	json = lf_namegen_file_new_from_dfu_json(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_namegen_file_get_set_count(json, LF_NAME_BANK_NORD), ==, 3);
	g_assert_cmpuint(lf_namegen_file_get_part_count(json, LF_NAME_BANK_NORD, 0), ==, 0);
	g_assert_cmpstr(lf_namegen_file_get_parts(json, LF_NAME_BANK_NORD, 2)[0], ==, "Bj\xC3\xB6rn");
	g_assert_cmpuint(lf_namegen_file_get_set_count(json, LF_NAME_BANK_BRETON), ==, 0);

	/* malformed files */
	g_clear_pointer(&bytes, g_bytes_unref);
	bytes = g_bytes_new_static("[1]", 3);
	g_assert_null(lf_namegen_file_new_from_dfu_json(bytes, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&bytes, g_bytes_unref);
	{
		static const gchar bad_index[] =
			"{ \"Nord\": { \"sets\": [ { \"setIndex\": 9, \"parts\": [] } ] } }";

		bytes = g_bytes_new_static(bad_index, strlen(bad_index));
	}
	g_assert_null(lf_namegen_file_new_from_dfu_json(bytes, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* the pack's banks over NAMEGEN.DAT; the others stay classic */
	g_clear_pointer(&bytes, g_bytes_unref);
	bytes = build_namegen();
	classic = lf_namegen_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	l10n = lf_l10n_get_default();
	lf_l10n_reset(l10n);
	merged = lf_l10n_localize_namegen(l10n, classic);
	g_assert_true(merged == classic);
	g_clear_object(&merged);

	pack = make_pack();
	g_assert_true(lf_l10n_load(l10n, "fr", pack, &error));
	merged = lf_l10n_localize_namegen(l10n, classic);
	g_assert_cmpstr(lf_namegen_file_get_parts(merged, LF_NAME_BANK_BRETON, 0)[0], ==, "\xC3\x89lo");
	g_assert_cmpuint(lf_namegen_file_get_set_count(merged, LF_NAME_BANK_BRETON), ==, 2);
	g_assert_cmpstr(lf_namegen_file_get_parts(merged, LF_NAME_BANK_NORD, 0)[0], ==, "B2S0");
	g_clear_object(&merged);
	merged = lf_l10n_localize_namegen(l10n, NULL);
	g_assert_true(merged == lf_l10n_get_namegen(l10n));

	lf_l10n_reset(l10n);
	remove_tree(pack);
}

/* --- the language at run time --- */

static void
on_changed(
	LfL10n  *l10n,
	gpointer user_data
){
	(void)l10n;
	(*(guint *)user_data)++;
}

static void
test_runtime_switch(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfL10n) l10n = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *pack = NULL;
	guint changes;

	config = lf_config_new();
	l10n = lf_l10n_new();
	changes = 0;
	g_signal_connect(l10n, "changed", G_CALLBACK(on_changed), &changes);

	/* the defaults: auto, no pack (the isolated data directory has none) */
	g_setenv("LANGUAGE", "en", TRUE);
	g_assert_true(lf_l10n_apply_config(l10n, config, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_l10n_get_language(l10n), ==, "en");
	g_assert_cmpuint(changes, ==, 1);
	lf_l10n_bind_config(l10n, config);

	/* the options window (or a script) sets the pack: it applies at once */
	pack = make_pack();
	g_object_set(config, "ui-language", "fr", "ui-translation-pack", pack, NULL);
	g_assert_cmpuint(changes, >=, 2);
	g_assert_cmpstr(lf_l10n_get_language(l10n), ==, "fr");
	g_assert_cmpstr(lf_l10n_translate(l10n, "Quit the game?"), ==, "Quitter le jeu\xC2\xA0?");

	/* a broken pack keeps the current language */
	changes = 0;
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*keeping the current language*");
	g_object_set(config, "ui-translation-pack", "/nonexistent/pack", NULL);
	g_test_assert_expected_messages();
	g_assert_cmpuint(changes, ==, 0);
	g_assert_cmpstr(lf_l10n_translate(l10n, "Quit the game?"), ==, "Quitter le jeu\xC2\xA0?");

	/* back to English */
	g_object_set(config, "ui-translation-pack", NULL, "ui-language", "en", NULL);
	g_assert_cmpstr(lf_l10n_translate(l10n, "Quit the game?"), ==, "Quit the game?");

	/* an explicit fallback font that is not there */
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*ui.fallback-font*does not exist*");
	g_object_set(config, "ui-fallback-font", "/nonexistent/font.ttf", NULL);
	g_test_assert_expected_messages();
	g_clear_error(&error);
	g_assert_false(lf_l10n_apply_config(l10n, config, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);

	g_unsetenv("LANGUAGE");
	remove_tree(pack);
}

/* --- fallback glyphs in the classic skin --- */

#define FNT_DATA_START (4 + LF_FNT_GLYPH_COUNT * 4)

/* a 6x7 font: every glyph 3 wide, glyphs past 'z' empty */
static GBytes *
build_fnt(void)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_u16(b, 6);
	lf_tw_u16(b, 7);
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++) {
		lf_tw_u16(b, (guint16)(FNT_DATA_START + i * LF_FNT_GLYPH_DATA_LENGTH));
		lf_tw_u16(b, i + 33 < 127 ? 3 : 0);
	}
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++)
		lf_tw_zeros(b, LF_FNT_GLYPH_DATA_LENGTH);
	return g_byte_array_free_to_bytes(b);
}

static void
test_classic_fallback_glyphs(void)
{
	g_autoptr(LfUiSkinClassic) skin = NULL;
	g_autoptr(LfFntFile) fnt = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgFontAtlas) reference = NULL;
	g_autofree gchar *font = NULL;
	GrlRectangle cell;
	LfL10n *l10n;
	gfloat ascii_w;
	gfloat w;
	gfloat h;
	gint expected;

	bytes = build_fnt();
	fnt = lf_fnt_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	skin = lf_ui_skin_classic_new();
	lf_ui_skin_classic_add_font(skin, "FONT0003.FNT", fnt);
	l10n = lf_l10n_get_default();
	lf_l10n_reset(l10n);

	/* accented Latin letters are the FNT letter with our marks: no face needed */
	lf_l10n_set_fallback_font(l10n, "/nonexistent/face.ttf");
	g_assert_cmpint(lf_ui_skin_classic_get_char_advance(skin, NULL, 0xE9), ==, 4);
	g_assert_cmpint(lf_ui_skin_classic_get_char_advance(skin, NULL, 0x15C), ==, 4);
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "Caf", &ascii_w, &h));
	g_assert_cmpfloat(ascii_w, ==, 12.0f);
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "Caf\xC3\xA9", &w, &h));
	g_assert_cmpfloat(w, ==, 16.0f);

	/* what does not decompose needs the face; without one it is '?' */
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*fallback font*");
	g_assert_cmpint(lf_ui_skin_classic_get_char_advance(skin, NULL, 0xDF), ==, 4);
	g_test_assert_expected_messages();

	font = lrg_font_atlas_find_system_font(NULL, "\xC3\x9F");
	if (font == NULL) {
		lf_l10n_set_fallback_font(l10n, NULL);
		g_test_skip("no installed TTF/OTF font covers \xC3\x9F");
		return;
	}
	lf_l10n_set_fallback_font(l10n, font);

	/* the face's advance at the size the skin bakes it (fixed height 7) */
	reference = lrg_font_atlas_new_from_file(font, 7.0f * 1.4f, &error);
	g_assert_no_error(error);
	lrg_font_atlas_add_text(reference, "\xC3\x9F");
	g_assert_true(lrg_font_atlas_lookup(reference, 0xDF, &cell));
	expected = MAX(1, (gint)(cell.width + 0.5f));

	/* headless: measuring builds the atlas on the CPU */
	g_assert_cmpint(lf_ui_skin_classic_get_char_advance(skin, NULL, 0xDF), ==, expected);
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "Stra\xC3\x9F" "e", &w, &h));
	g_assert_cmpfloat(w, ==, 20.0f + (gfloat)expected);
	g_assert_cmpfloat(h, ==, 7.0f);
	/* two lines, the face's letter in both */
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "\xC3\x9F\n\xC3\x9F\xC3\x9F", &w, &h));
	g_assert_cmpfloat(w, ==, (gfloat)(2 * expected));
	g_assert_cmpfloat(h, ==, 15.0f);
	/* ASCII and composed letters stay the FNT's */
	g_assert_cmpint(lf_ui_skin_classic_get_char_advance(skin, NULL, 'C'), ==, 4);
	g_assert_cmpint(lf_ui_skin_classic_get_char_advance(skin, NULL, 0xE9), ==, 4);
	/* what the face lacks too is '?' */
	if (!lrg_font_atlas_font_has_glyph(reference, 0xF0000))
		g_assert_cmpint(lf_ui_skin_classic_get_char_advance(skin, NULL, 0xF0000), ==, 4);

	lf_l10n_set_fallback_font(l10n, NULL);
}

static void
test_skin_translates(void)
{
	g_autoptr(LfUiSkinClassic) skin = NULL;
	g_autoptr(LfFntFile) fnt = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *pack = NULL;
	LfL10n *l10n;
	gfloat english;
	gfloat french;
	gfloat h;

	bytes = build_fnt();
	fnt = lf_fnt_file_new_from_bytes(bytes, &error);
	skin = lf_ui_skin_classic_new();
	lf_ui_skin_classic_add_font(skin, "FONT0003.FNT", fnt);
	l10n = lf_l10n_get_default();
	lf_l10n_reset(l10n);

	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "Options", &english, &h));
	g_assert_cmpfloat(english, ==, 28.0f);
	pack = make_pack();
	g_assert_true(lf_l10n_load(l10n, "fr", pack, &error));
	/* "Options" is measured (and drawn) as "Réglages" */
	g_assert_true(lf_ui_skin_measure_text(LF_UI_SKIN(skin), NULL, "Options", &french, &h));
	g_assert_cmpfloat(french, !=, english);
	g_assert_cmpfloat(french, >=, 28.0f);

	lf_l10n_reset(l10n);
	remove_tree(pack);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/l10n/builtin-table-current", test_builtin_table_current);
	g_test_add_func("/l10n/scan-source", test_scan_source);
	g_test_add_func("/l10n/lookup-and-fallback", test_lookup_and_fallback);
	g_test_add_func("/l10n/format-compatible", test_format_compatible);
	g_test_add_func("/l10n/pack-errors", test_pack_errors);
	g_test_add_func("/l10n/installed-and-auto", test_installed_and_auto);
	g_test_add_func("/l10n/rsc-markup", test_rsc_markup);
	g_test_add_func("/l10n/rsc-precedence", test_rsc_precedence);
	g_test_add_func("/l10n/book-precedence", test_book_precedence);
	g_test_add_func("/l10n/quest-localized", test_quest_localized);
	g_test_add_func("/l10n/vfs-packs", test_vfs_packs);
	g_test_add_func("/l10n/quests-follow-the-language", test_quests_follow_the_language);
	g_test_add_func("/l10n/pack-names", test_pack_names);
	g_test_add_func("/l10n/namegen", test_namegen);
	g_test_add_func("/l10n/runtime-switch", test_runtime_switch);
	g_test_add_func("/l10n/classic-fallback-glyphs", test_classic_fallback_glyphs);
	g_test_add_func("/l10n/skin-translates", test_skin_translates);

	return g_test_run();
}

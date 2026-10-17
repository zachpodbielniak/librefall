/*
 * lf-l10n-scan.c - writes the built-in English string table
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 (U9.6).  Reads C sources, collects the strings marked with
 * LF_TR(), LF_TRN() and LF_N() (lf_l10n_scan_source()) and prints them
 * as a `Key,Value` CSV table: each key once, in the order the files and
 * their markers come, the English text as the value.  `make regen`
 * writes data/l10n/en.csv with it; translators copy that table to a
 * pack's Text/Librefall_Strings.csv.
 */

#include "librefall.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static gboolean opt_license = FALSE;

static GOptionEntry entries[] = {
	{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license,
	  "Print license information and exit", NULL },
	{ NULL, 0, 0, 0, NULL, NULL, NULL }
};

static const gchar description[] =
	"Prints the strings the sources mark for translation (LF_TR, LF_TRN,\n"
	"LF_N) as a Key,Value CSV string table on standard output.\n"
	"\n"
	"Examples:\n"
	"  lf-l10n-scan src/ui/windows/lf-ui-pause-menu.c\n"
	"  lf-l10n-scan src/**/*.c > data/l10n/en.csv\n";

static const gchar license_text[] =
	"lf-l10n-scan - part of librefall\n"
	"Copyright (C) 2026 Zach Podbielniak\n"
	"License AGPLv3+: GNU AGPL version 3 or later <https://www.gnu.org/licenses/agpl.html>\n"
	"This is free software: you are free to change and redistribute it.\n"
	"There is NO WARRANTY, to the extent permitted by law.\n";

/* one CSV field: quoted when it holds a comma, quote, line break or edge space */
static void
put_field(
	GString     *out,
	const gchar *field
){
	gsize len;
	const gchar *p;

	len = strlen(field);
	if (strpbrk(field, ",\"\r\n") == NULL &&
	    (len == 0 || (field[0] != ' ' && field[len - 1] != ' '))) {
		g_string_append(out, field);
		return;
	}
	g_string_append_c(out, '"');
	for (p = field; *p != '\0'; p++) {
		if (*p == '"')
			g_string_append_c(out, '"');
		g_string_append_c(out, *p);
	}
	g_string_append_c(out, '"');
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GHashTable) seen = NULL;
	g_autoptr(GString) out = NULL;
	gint i;

	context = g_option_context_new("FILE... - list the strings marked for translation");
	g_option_context_set_description(context, description);
	g_option_context_add_main_entries(context, entries, NULL);
	if (!g_option_context_parse(context, &argc, &argv, &error)) {
		g_printerr("lf-l10n-scan: %s\n", error->message);
		return EXIT_FAILURE;
	}
	if (opt_license) {
		g_print("%s", license_text);
		return EXIT_SUCCESS;
	}
	if (argc < 2) {
		g_autofree gchar *help = NULL;

		help = g_option_context_get_help(context, TRUE, NULL);
		g_printerr("%s", help);
		return EXIT_FAILURE;
	}

	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	out = g_string_new("Key,Value\n");
	for (i = 1; i < argc; i++) {
		g_autofree gchar *source = NULL;
		g_autoptr(GPtrArray) rows = NULL;
		guint r;

		if (!g_file_get_contents(argv[i], &source, NULL, &error)) {
			g_printerr("lf-l10n-scan: %s\n", error->message);
			return EXIT_FAILURE;
		}
		rows = lf_l10n_scan_source(source, &error);
		if (rows == NULL) {
			g_printerr("lf-l10n-scan: %s: %s\n", argv[i], error->message);
			return EXIT_FAILURE;
		}
		for (r = 0; r < rows->len; r++) {
			gchar **row;

			row = (gchar **)g_ptr_array_index(rows, r);
			if (g_hash_table_contains(seen, row[0]))
				continue;
			g_hash_table_add(seen, g_strdup(row[0]));
			put_field(out, row[0]);
			g_string_append_c(out, ',');
			put_field(out, row[1]);
			g_string_append_c(out, '\n');
		}
	}
	fwrite(out->str, 1, out->len, stdout);
	return EXIT_SUCCESS;
}

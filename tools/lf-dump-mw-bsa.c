/*
 * lf-dump-mw-bsa.c - lf-dump: list and extract a Morrowind .bsa
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h (M9 U9.4).
 */

#include "lf-dump.h"

#include <string.h>

/* writes one archive entry below @out, creating its directories */
static gboolean
extract_one(
	LfMwBsa     *bsa,
	guint        index,
	const gchar *out
){
	g_autoptr(GBytes) data = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *dir = NULL;
	const gchar *name;

	name = lf_mw_bsa_get_name(bsa, index);
	/* archive names are relative; never let one climb out of --out */
	if (strstr(name, "..") != NULL) {
		g_printerr("lf-dump: skipping unsafe name %s\n", name);
		return TRUE;
	}
	path = g_build_filename(out, name, NULL);
	dir = g_path_get_dirname(path);
	if (g_mkdir_with_parents(dir, 0755) != 0) {
		g_printerr("lf-dump: cannot create %s\n", dir);
		return FALSE;
	}
	data = lf_mw_bsa_get_data(bsa, index);
	if (!g_file_set_contents(path, g_bytes_get_data(data, NULL),
	                         (gssize)g_bytes_get_size(data), &error)) {
		g_printerr("lf-dump: %s\n", error->message);
		return FALSE;
	}
	g_print("wrote %s (%" G_GSIZE_FORMAT " bytes)\n", path, g_bytes_get_size(data));
	return TRUE;
}

gint
lf_dump_cmd_mw_bsa(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMwBsa) bsa = NULL;
	guint i;

	bsa = lf_mw_bsa_new_from_file(path, &error);
	if (bsa == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	if (opts->stats) {
		g_autoptr(GHashTable) counts = NULL;
		g_autoptr(GList) keys = NULL;
		GList *l;
		guint64 total;

		counts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		total = 0;
		for (i = 0; i < lf_mw_bsa_get_count(bsa); i++) {
			const gchar *name = lf_mw_bsa_get_name(bsa, i);
			const gchar *dot = strrchr(name, '.');
			const gchar *ext = dot != NULL ? dot + 1 : "(none)";

			g_hash_table_insert(counts, g_strdup(ext),
			                    GUINT_TO_POINTER(GPOINTER_TO_UINT(g_hash_table_lookup(counts, ext)) + 1));
			total += lf_mw_bsa_get_size(bsa, i);
		}
		g_print("%s: %u files, %" G_GUINT64_FORMAT " bytes\n", path, lf_mw_bsa_get_count(bsa), total);
		keys = g_hash_table_get_keys(counts);
		keys = g_list_sort(keys, (GCompareFunc)g_strcmp0);
		for (l = keys; l != NULL; l = l->next)
			g_print("  %-8s %u\n", (const gchar *)l->data,
			        GPOINTER_TO_UINT(g_hash_table_lookup(counts, l->data)));
		return LF_DUMP_EXIT_OK;
	}

	if (opts->name != NULL) {
		gint index = lf_mw_bsa_find(bsa, opts->name);

		if (index < 0) {
			g_printerr("lf-dump: %s has no file %s\n", path, opts->name);
			return LF_DUMP_EXIT_ERROR;
		}
		g_print("%6d %10u %s\n", index, lf_mw_bsa_get_size(bsa, (guint)index),
		        lf_mw_bsa_get_name(bsa, (guint)index));
		if (opts->out != NULL) {
			if (!lf_dump_prepare_out(opts->out) || !extract_one(bsa, (guint)index, opts->out))
				return LF_DUMP_EXIT_ERROR;
		}
		return LF_DUMP_EXIT_OK;
	}

	if (opts->out != NULL && !lf_dump_prepare_out(opts->out))
		return LF_DUMP_EXIT_ERROR;
	for (i = 0; i < lf_mw_bsa_get_count(bsa); i++) {
		if (opts->out != NULL) {
			if (!extract_one(bsa, i, opts->out))
				return LF_DUMP_EXIT_ERROR;
			continue;
		}
		g_print("%6u %10u %s\n", i, lf_mw_bsa_get_size(bsa, i), lf_mw_bsa_get_name(bsa, i));
	}
	return LF_DUMP_EXIT_OK;
}

/*
 * lf-dump-dfmod.c - lf-dump dfmod: Daggerfall Unity .dfmod bundles
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 (U9.2).  Prints a bundle's UnityFS header, its nodes, the ModInfo
 * manifest and every catalogued asset with the override path it is
 * exposed at (or why not); --record N details one asset; --out DIR
 * extracts the exposed assets (textures as PNG, sounds as WAV / MP3,
 * data as is) into DIR at their override paths, so DIR can be used as a
 * loose-file pack.  The usage line is in LF_DUMP_COMMANDS (lf-dump.h).
 */

#include "lf-dump.h"

static void
print_header(LfDfmod *mod)
{
	LfUnityBundle *bundle;
	const gchar * const *deps;
	guint i;

	bundle = lf_dfmod_get_bundle(mod);
	g_print("UnityFS %u, player %s, built with %s, %u block(s) (%s)\n",
	        lf_unity_bundle_get_format_version(bundle),
	        lf_unity_bundle_get_unity_version(bundle),
	        lf_unity_bundle_get_unity_revision(bundle),
	        lf_unity_bundle_get_block_count(bundle),
	        lf_unity_bundle_get_block_count(bundle) > 0 ?
	            lf_unity_bundle_get_block_compression(bundle, 0) : "-");
	for (i = 0; i < lf_unity_bundle_get_node_count(bundle); i++)
		g_print("  node %-48s %12" G_GUINT64_FORMAT " bytes%s\n",
		        lf_unity_bundle_get_node_path(bundle, i),
		        lf_unity_bundle_get_node_size(bundle, i),
		        (lf_unity_bundle_get_node_flags(bundle, i) & LF_UNITY_NODE_SERIALIZED) != 0 ?
		            " (serialized file)" : "");

	if (lf_dfmod_has_manifest(mod)) {
		g_print("mod   %s %s by %s (built for Daggerfall Unity %s)\n", lf_dfmod_get_title(mod),
		        lf_dfmod_get_version(mod) != NULL ? lf_dfmod_get_version(mod) : "-",
		        lf_dfmod_get_author(mod) != NULL ? lf_dfmod_get_author(mod) : "?",
		        lf_dfmod_get_dfu_version(mod) != NULL ? lf_dfmod_get_dfu_version(mod) : "?");
		if (lf_dfmod_get_description(mod) != NULL)
			g_print("      %s\n", lf_dfmod_get_description(mod));
		deps = lf_dfmod_get_dependencies(mod);
		for (i = 0; deps[i] != NULL; i++)
			g_print("      needs %s\n", deps[i]);
	} else {
		g_print("mod   %s (no ModInfo manifest)\n", lf_dfmod_get_name(mod));
	}
	g_print("%u asset(s), %u exposed\n\n", lf_dfmod_get_assets(mod)->len,
	        lf_dfmod_get_exposed_count(mod));
}

static void
print_asset(
	guint         index,
	LfDfmodAsset *a,
	gboolean      details
){
	const gchar *kind;

	kind = lf_enum_to_nick(LF_TYPE_DFMOD_ASSET_KIND, (gint)lf_dfmod_asset_get_kind(a));
	g_print("%4u  %-8s %-32s %-20s ", index, kind, lf_dfmod_asset_get_name(a),
	        lf_dfmod_asset_get_detail(a));
	if (lf_dfmod_asset_get_vfs_path(a) != NULL)
		g_print("-> %s\n", lf_dfmod_asset_get_vfs_path(a));
	else
		g_print("(%s)\n", lf_dfmod_asset_get_reason(a) != NULL ? lf_dfmod_asset_get_reason(a) : "-");
	if (details) {
		g_print("      class %d, path id %" G_GINT64_FORMAT "\n", lf_dfmod_asset_get_class_id(a),
		        lf_dfmod_asset_get_path_id(a));
		if (lf_dfmod_asset_get_container(a) != NULL)
			g_print("      container %s\n", lf_dfmod_asset_get_container(a));
	}
}

/* writes one exposed asset to <out>/<override path> */
static gboolean
extract_one(
	LfDfmod      *mod,
	LfDfmodAsset *a,
	const gchar  *out
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *file = NULL;

	if (lf_dfmod_asset_get_vfs_path(a) == NULL)
		return TRUE;
	file = g_build_filename(out, lf_dfmod_asset_get_vfs_path(a), NULL);
	if (!lf_dfmod_extract(mod, a, file, &error)) {
		g_printerr("lf-dump: %s: %s\n", lf_dfmod_asset_get_name(a), error->message);
		return FALSE;
	}
	g_print("wrote %s\n", file);
	return TRUE;
}

gint
lf_dump_cmd_dfmod(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *assets;
	gboolean ok;
	guint i;

	if (path == NULL) {
		g_printerr("lf-dump: dfmod needs a .dfmod file\n");
		return LF_DUMP_EXIT_USAGE;
	}
	mod = lf_dfmod_new_from_file(path, &error);
	if (mod == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	assets = lf_dfmod_get_assets(mod);
	if (opts->record >= 0 && (guint)opts->record >= assets->len) {
		g_printerr("lf-dump: asset %d out of range (0 .. %u)\n", opts->record, assets->len);
		return LF_DUMP_EXIT_USAGE;
	}

	print_header(mod);
	for (i = 0; i < assets->len; i++) {
		if (opts->record >= 0 && (guint)opts->record != i)
			continue;
		print_asset(i, (LfDfmodAsset *)g_ptr_array_index(assets, i), opts->record >= 0);
	}

	if (opts->out == NULL)
		return LF_DUMP_EXIT_OK;
	if (!lf_dump_prepare_out(opts->out))
		return LF_DUMP_EXIT_ERROR;
	ok = TRUE;
	for (i = 0; i < assets->len; i++) {
		if (opts->record >= 0 && (guint)opts->record != i)
			continue;
		ok = extract_one(mod, (LfDfmodAsset *)g_ptr_array_index(assets, i), opts->out) && ok;
	}
	return ok ? LF_DUMP_EXIT_OK : LF_DUMP_EXIT_ERROR;
}

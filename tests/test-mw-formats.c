/*
 * test-mw-formats.c - the opt-in Morrowind readers: install discovery,
 * TES3 BSA archives, ESM/ESP records and their typed views, the
 * Morrowind VFS and texture lookup (M9 U9.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: every file comes from tests/fixtures/lf-test-mw.c and every
 * install lives in a fake home directory; the real machine is never
 * consulted (LIBREFALL_MORROWIND and LIBREFALL_NO_AUTODETECT are reset
 * per test).
 */

#include <librefall.h>
#include <glib/gstdio.h>
#include <string.h>

#include "fixtures/lf-test-mw.h"

/* --- helpers --- */

static gchar *
make_root(void)
{
	return g_dir_make_tmp("lf-mw-XXXXXX", NULL);
}

static void
rm_rf(const gchar *path)
{
	g_autoptr(GFile) file = g_file_new_for_path(path);
	g_autoptr(GFileEnumerator) children = NULL;
	GFileInfo *info;

	children = g_file_enumerate_children(file, G_FILE_ATTRIBUTE_STANDARD_NAME,
	                                     G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
	while (children != NULL && (info = g_file_enumerator_next_file(children, NULL, NULL)) != NULL) {
		g_autofree gchar *child = g_build_filename(path, g_file_info_get_name(info), NULL);

		if (g_file_info_get_file_type(info) == G_FILE_TYPE_DIRECTORY)
			rm_rf(child);
		else
			g_unlink(child);
		g_object_unref(info);
	}
	g_rmdir(path);
}

static LfMwLocator *
locator_for(const gchar *home)
{
	g_autofree gchar *config = g_build_filename(home, ".config", NULL);
	g_autofree gchar *data = g_build_filename(home, ".local", "share", NULL);

	return (LfMwLocator *)g_object_new(LF_TYPE_MW_LOCATOR, "home-dir", home,
	                                   "config-dir", config, "data-dir", data, NULL);
}

static void
reset_env(void)
{
	g_unsetenv(LF_MW_INSTALL_ENV);
	g_unsetenv(LF_INSTALL_NO_AUTODETECT_ENV);
}

/* --- install discovery --- */

static void
test_install_layout(void)
{
	g_autofree gchar *root = make_root();
	g_autoptr(LfMwInstall) install = NULL;
	g_autoptr(LfMwInstall) direct = NULL;
	g_autofree gchar *line = NULL;
	const gchar * const *masters;
	const gchar * const *archives;

	lf_test_mw_write_install(root, TRUE);

	/* the install root and its Data Files are both accepted */
	install = lf_mw_install_new(LF_INSTALL_SOURCE_CLI, root, "test");
	g_assert_true(lf_mw_install_is_valid(install));
	g_assert_cmpint(lf_mw_install_get_status(install), ==, LF_INSTALL_STATUS_VALID);
	g_assert_true(g_str_has_suffix(lf_mw_install_get_data_path(install), "Data Files"));
	g_assert_cmpstr(lf_mw_install_get_detail(install), ==, "test");
	g_assert_cmpint(lf_mw_install_get_source(install), ==, LF_INSTALL_SOURCE_CLI);

	/* Morrowind.ini decides the load order; Morrowind.bsa is always first */
	masters = lf_mw_install_get_masters(install);
	g_assert_cmpuint(g_strv_length((gchar **)masters), ==, 2);
	g_assert_true(g_str_has_suffix(masters[0], "Morrowind.esm"));
	g_assert_true(g_str_has_suffix(masters[1], "Tribunal.esm"));
	archives = lf_mw_install_get_archives(install);
	g_assert_cmpuint(g_strv_length((gchar **)archives), ==, 2);
	g_assert_true(g_str_has_suffix(archives[0], "Morrowind.bsa"));
	g_assert_true(g_str_has_suffix(archives[1], "Tribunal.bsa"));
	g_assert_cmpuint(g_strv_length((gchar **)lf_mw_install_get_missing(install)), ==, 0);

	direct = lf_mw_install_new(LF_INSTALL_SOURCE_ENV, lf_mw_install_get_data_path(install), NULL);
	g_assert_true(lf_mw_install_is_valid(direct));
	g_assert_cmpstr(lf_mw_install_get_data_path(direct), ==, lf_mw_install_get_data_path(install));

	line = lf_mw_install_describe(install);
	g_assert_nonnull(strstr(line, "valid"));
	g_assert_nonnull(strstr(line, "cli"));
	rm_rf(root);
}

static void
test_install_incomplete(void)
{
	g_autofree gchar *root = make_root();
	g_autofree gchar *data = g_build_filename(root, "Data Files", NULL);
	g_autofree gchar *esm = g_build_filename(data, "Morrowind.esm", NULL);
	g_autoptr(LfMwInstall) install = NULL;
	g_autoptr(LfMwInstall) none = NULL;
	g_autofree gchar *line = NULL;
	const gchar * const *missing;

	g_assert_cmpint(g_mkdir_with_parents(data, 0700), ==, 0);
	g_assert_true(g_file_set_contents(esm, "x", 1, NULL));

	install = lf_mw_install_new(LF_INSTALL_SOURCE_YAML_CONFIG, root, NULL);
	g_assert_false(lf_mw_install_is_valid(install));
	g_assert_cmpint(lf_mw_install_get_status(install), ==, LF_INSTALL_STATUS_INCOMPLETE);
	missing = lf_mw_install_get_missing(install);
	g_assert_cmpuint(g_strv_length((gchar **)missing), ==, 1);
	g_assert_cmpstr(missing[0], ==, "Morrowind.bsa");
	line = lf_mw_install_describe(install);
	g_assert_nonnull(strstr(line, "missing Morrowind.bsa"));

	none = lf_mw_install_new(LF_INSTALL_SOURCE_YAML_CONFIG, "/nonexistent/morrowind", NULL);
	g_assert_cmpint(lf_mw_install_get_status(none), ==, LF_INSTALL_STATUS_NOT_FOUND);
	g_assert_null(lf_mw_install_get_data_path(none));
	g_assert_cmpuint(g_strv_length((gchar **)lf_mw_install_get_archives(none)), ==, 0);
	rm_rf(root);
}

static void
test_locator_steam(void)
{
	g_autofree gchar *home = make_root();
	g_autofree gchar *native = g_build_filename(home, ".local", "share", "Steam", "steamapps", NULL);
	g_autofree gchar *flatpak = g_build_filename(home, ".var", "app", "com.valvesoftware.Steam",
	                                             ".local", "share", "Steam", "steamapps", NULL);
	g_autofree gchar *game = g_build_filename(native, "common", "Elder Scrolls III", NULL);
	g_autofree gchar *manifest = g_build_filename(native, "appmanifest_22320.acf", NULL);
	g_autofree gchar *flatpak_game = g_build_filename(flatpak, "common", "Morrowind", NULL);
	g_autoptr(LfMwLocator) locator = NULL;
	g_autoptr(LfMwInstall) install = NULL;
	g_autoptr(GPtrArray) all = NULL;
	g_autoptr(GError) error = NULL;

	reset_env();
	/* native Steam: the manifest names an unusual install directory */
	lf_test_mw_write_install(game, FALSE);
	g_assert_true(g_file_set_contents(manifest,
		"\"AppState\"\n{\n\t\"appid\"\t\t\"22320\"\n\t\"name\"\t\t\"Morrowind\"\n"
		"\t\"installdir\"\t\t\"Elder Scrolls III\"\n}\n", -1, NULL));
	/* Flatpak Steam: no manifest, the conventional directory */
	lf_test_mw_write_install(flatpak_game, TRUE);

	locator = locator_for(home);
	install = lf_mw_locator_resolve(locator, &error);
	g_assert_no_error(error);
	g_assert_nonnull(install);
	g_assert_cmpint(lf_mw_install_get_source(install), ==, LF_INSTALL_SOURCE_STEAM);
	g_assert_nonnull(strstr(lf_mw_install_get_data_path(install), "Elder Scrolls III"));

	all = lf_mw_locator_scan(locator);
	g_assert_cmpuint(all->len, ==, 2);
	g_assert_cmpint(lf_mw_install_get_source((LfMwInstall *)g_ptr_array_index(all, 1)), ==,
	                LF_INSTALL_SOURCE_STEAM_FLATPAK);
	rm_rf(home);
}

static void
test_locator_wine_and_standard(void)
{
	g_autofree gchar *home = make_root();
	g_autofree gchar *wine = g_build_filename(home, ".wine", "drive_c", "GOG Games", "Morrowind", NULL);
	g_autofree gchar *games = g_build_filename(home, "Games", "Morrowind", NULL);
	g_autoptr(LfMwLocator) locator = NULL;
	g_autoptr(LfMwInstall) install = NULL;
	g_autoptr(GPtrArray) all = NULL;

	reset_env();
	lf_test_mw_write_install(wine, FALSE);
	lf_test_mw_write_install(games, FALSE);
	locator = locator_for(home);
	install = lf_mw_locator_resolve(locator, NULL);
	g_assert_nonnull(install);
	g_assert_cmpint(lf_mw_install_get_source(install), ==, LF_INSTALL_SOURCE_WINE);

	all = lf_mw_locator_scan(locator);
	g_assert_cmpuint(all->len, ==, 2);
	g_assert_cmpint(lf_mw_install_get_source((LfMwInstall *)g_ptr_array_index(all, 1)), ==,
	                LF_INSTALL_SOURCE_STANDARD);
	rm_rf(home);
}

static void
test_locator_explicit(void)
{
	g_autofree gchar *home = make_root();
	g_autofree gchar *good = g_build_filename(home, "mw", NULL);
	g_autofree gchar *steam = g_build_filename(home, ".local", "share", "Steam", "steamapps",
	                                           "common", "Morrowind", NULL);
	g_autoptr(LfMwLocator) locator = NULL;
	g_autoptr(LfConfig) config = NULL;

	reset_env();
	lf_test_mw_write_install(good, FALSE);
	lf_test_mw_write_install(steam, FALSE);
	locator = locator_for(home);

	/* a broken explicit path is an error, never a silent fallback */
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(LfMwInstall) install = NULL;

		lf_mw_locator_set_explicit(locator, LF_INSTALL_SOURCE_YAML_CONFIG, "/nonexistent/mw");
		install = lf_mw_locator_resolve(locator, &error);
		g_assert_null(install);
		g_assert_error(error, LF_ERROR, LF_ERROR_INSTALL_NOT_FOUND);
		g_assert_nonnull(strstr(error->message, "yaml-config"));
		g_assert_nonnull(strstr(error->message, LF_MW_INSTALL_ENV));
	}
	/* "~/" expands against the home directory */
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(LfMwInstall) install = NULL;

		lf_mw_locator_set_explicit(locator, LF_INSTALL_SOURCE_YAML_CONFIG, "~/mw");
		install = lf_mw_locator_resolve(locator, &error);
		g_assert_no_error(error);
		g_assert_cmpint(lf_mw_install_get_source(install), ==, LF_INSTALL_SOURCE_YAML_CONFIG);
	}
	/* the environment overrides the configuration, and is decisive */
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(LfMwInstall) install = NULL;

		g_setenv(LF_MW_INSTALL_ENV, "/nonexistent/a:/nonexistent/b", TRUE);
		install = lf_mw_locator_resolve(locator, &error);
		g_assert_null(install);
		g_assert_error(error, LF_ERROR, LF_ERROR_INSTALL_NOT_FOUND);
		g_assert_nonnull(strstr(error->message, "/nonexistent/b"));
		g_clear_error(&error);
		g_setenv(LF_MW_INSTALL_ENV, good, TRUE);
		install = lf_mw_locator_resolve(locator, &error);
		g_assert_no_error(error);
		g_assert_cmpint(lf_mw_install_get_source(install), ==, LF_INSTALL_SOURCE_ENV);
		g_unsetenv(LF_MW_INSTALL_ENV);
	}
	/* the configuration: morrowind.path empty, autodetection off */
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(LfMwInstall) install = NULL;

		config = lf_config_new();
		g_object_set(config, "morrowind-autodetect", FALSE, NULL);
		lf_mw_locator_apply_config(locator, config);
		install = lf_mw_locator_resolve(locator, &error);
		g_assert_null(install);
		g_assert_error(error, LF_ERROR, LF_ERROR_INSTALL_NOT_FOUND);
		{
			g_autoptr(GPtrArray) none = lf_mw_locator_scan(locator);

			g_assert_cmpuint(none->len, ==, 0);
		}
	}
	/* autodetection back on finds the Steam install; the hermetic
	 * environment switch turns it off again */
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(LfMwInstall) install = NULL;

		g_object_set(config, "morrowind-autodetect", TRUE, NULL);
		lf_mw_locator_apply_config(locator, config);
		install = lf_mw_locator_resolve(locator, &error);
		g_assert_no_error(error);
		g_assert_cmpint(lf_mw_install_get_source(install), ==, LF_INSTALL_SOURCE_STEAM);
		g_clear_pointer(&install, lf_mw_install_unref);

		g_setenv(LF_INSTALL_NO_AUTODETECT_ENV, "1", TRUE);
		install = lf_mw_locator_resolve(locator, &error);
		g_assert_null(install);
		g_assert_error(error, LF_ERROR, LF_ERROR_INSTALL_NOT_FOUND);
		reset_env();
	}
	/* an incomplete explicit install is INSTALL_INCOMPLETE */
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(LfMwInstall) install = NULL;
		g_autofree gchar *bsa = g_build_filename(good, "Data Files", "Morrowind.bsa", NULL);

		g_unlink(bsa);
		lf_mw_locator_set_explicit(locator, LF_INSTALL_SOURCE_YAML_CONFIG, good);
		install = lf_mw_locator_resolve(locator, &error);
		g_assert_null(install);
		g_assert_error(error, LF_ERROR, LF_ERROR_INSTALL_INCOMPLETE);
	}
	rm_rf(home);
}

/* --- BSA --- */

static void
test_bsa_read(void)
{
	static const gchar * const names[3] = {
		"meshes/r/test.nif", "Textures\\TX_Test.dds", "sound/a.wav"
	};
	GBytes *files[3];
	g_autoptr(GBytes) archive = NULL;
	g_autoptr(LfMwBsa) bsa = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) data = NULL;
	guint32 lo;
	guint32 hi;
	guint32 stored_lo;
	guint32 stored_hi;
	guint i;

	files[0] = g_bytes_new_static("mesh!", 5);
	files[1] = g_bytes_new_static("texture", 7);
	files[2] = g_bytes_new_static("", 0);
	archive = lf_test_mw_bsa(3, names, files);
	for (i = 0; i < 3; i++)
		g_bytes_unref(files[i]);

	bsa = lf_mw_bsa_new_from_bytes(archive, "test.bsa", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mw_bsa_get_count(bsa), ==, 3);
	g_assert_cmpstr(lf_mw_bsa_get_name(bsa, 1), ==, "textures/tx_test.dds");
	g_assert_cmpuint(lf_mw_bsa_get_size(bsa, 0), ==, 5);
	g_assert_null(lf_mw_bsa_get_name(bsa, 3));

	/* lookups: any case, either separator, leading slash */
	g_assert_cmpint(lf_mw_bsa_find(bsa, "MESHES\\R\\TEST.NIF"), ==, 0);
	g_assert_cmpint(lf_mw_bsa_find(bsa, "/textures/tx_test.dds"), ==, 1);
	g_assert_cmpint(lf_mw_bsa_find(bsa, "missing.nif"), ==, -1);
	data = lf_mw_bsa_extract(bsa, "textures/TX_TEST.DDS", &error);
	g_assert_no_error(error);
	g_assert_cmpmem(g_bytes_get_data(data, NULL), g_bytes_get_size(data), "texture", 7);
	g_assert_null(lf_mw_bsa_extract(bsa, "nope", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* the stored hashes are the name hashes */
	g_assert_true(lf_mw_bsa_get_hash(bsa, 2, &stored_lo, &stored_hi));
	lf_mw_bsa_hash_name("SOUND/A.WAV", &lo, &hi);
	g_assert_cmpuint(lo, ==, stored_lo);
	g_assert_cmpuint(hi, ==, stored_hi);
	g_assert_false(lf_mw_bsa_get_hash(bsa, 7, NULL, NULL));

	/* the hash itself: "ab" -> low word 'a', high word 'b' rotated */
	lf_mw_bsa_hash_name("ab", &lo, &hi);
	g_assert_cmpuint(lo, ==, 0x61);
	g_assert_cmpuint(hi, ==, (0x62u >> 2) | (0x62u << 30));
}

static void
test_bsa_malformed(void)
{
	static const gchar * const names[2] = { "a/b.nif", "c.dds" };
	GBytes *files[2];
	g_autoptr(GBytes) archive = NULL;
	const guint8 *data;
	gsize size;
	gsize cut;

	files[0] = g_bytes_new_static("0123456789", 10);
	files[1] = g_bytes_new_static("abc", 3);
	archive = lf_test_mw_bsa(2, names, files);
	g_bytes_unref(files[0]);
	g_bytes_unref(files[1]);
	data = (const guint8 *)g_bytes_get_data(archive, &size);

	/* every truncation fails cleanly (the last 13 bytes are file data) */
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = g_bytes_new_from_bytes(archive, 0, cut);
		g_autoptr(GError) error = NULL;
		g_autoptr(LfMwBsa) bsa = lf_mw_bsa_new_from_bytes(part, "cut.bsa", &error);

		g_assert_null(bsa);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}

	/* a wrong version, a file past the end, a name outside its block */
	{
		guint8 *copy = g_memdup2(data, size);
		g_autoptr(GBytes) bad = NULL;
		g_autoptr(GError) error = NULL;

		copy[1] = 2;
		bad = g_bytes_new_take(copy, size);
		g_assert_null(lf_mw_bsa_new_from_bytes(bad, "v.bsa", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_assert_nonnull(strstr(error->message, "version"));
	}
	{
		guint8 *copy = g_memdup2(data, size);
		g_autoptr(GBytes) bad = NULL;
		g_autoptr(GError) error = NULL;

		copy[12] = 200;  /* file 0's size */
		bad = g_bytes_new_take(copy, size);
		g_assert_null(lf_mw_bsa_new_from_bytes(bad, "s.bsa", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	{
		guint8 *copy = g_memdup2(data, size);
		g_autoptr(GBytes) bad = NULL;
		g_autoptr(GError) error = NULL;

		copy[12 + 16 + 4] = 250;  /* file 1's name offset */
		bad = g_bytes_new_take(copy, size);
		g_assert_null(lf_mw_bsa_new_from_bytes(bad, "n.bsa", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	{
		g_autoptr(GError) error = NULL;

		g_assert_null(lf_mw_bsa_new_from_file("/nonexistent/x.bsa", &error));
		g_assert_nonnull(error);
	}
}

/* --- ESM --- */

static LfMwEsm *
sample_esm(void)
{
	g_autoptr(GBytes) bytes = lf_test_mw_esm_sample();
	g_autoptr(GError) error = NULL;
	LfMwEsm *esm;

	esm = lf_mw_esm_new_from_bytes(bytes, "sample.esm", &error);
	g_assert_no_error(error);
	return esm;
}

static void
test_esm_records(void)
{
	g_autoptr(LfMwEsm) esm = sample_esm();
	g_autoptr(LfMwRecord) dagger = NULL;
	g_autoptr(LfMwRecord) deleted = NULL;
	g_autoptr(LfMwRecord) stat = NULL;
	g_autoptr(LfMwRecord) first = NULL;
	g_autoptr(GPtrArray) npcs = NULL;
	g_auto(GStrv) types = NULL;
	g_autofree gchar *model = NULL;
	g_autoptr(GBytes) modl = NULL;

	g_assert_cmpfloat_with_epsilon(lf_mw_esm_get_version(esm), 1.3, 1e-5);
	g_assert_cmpuint(lf_mw_esm_get_file_type(esm), ==, 1);
	g_assert_cmpstr(lf_mw_esm_get_author(esm), ==, "librefall tests");
	g_assert_cmpstr(lf_mw_esm_get_description(esm), ==, "synthetic master");
	g_assert_cmpuint(g_strv_length((gchar **)lf_mw_esm_get_masters(esm)), ==, 0);
	g_assert_cmpuint(lf_mw_esm_get_record_count(esm), ==, 12);

	types = lf_mw_esm_get_type_names(esm);
	g_assert_cmpstr(types[0], ==, "TES3");
	g_assert_cmpstr(types[1], ==, "RACE");
	g_assert_cmpuint(g_strv_length(types), ==, 10);
	g_assert_cmpuint(lf_mw_esm_count_type(esm, "WEAP"), ==, 2);
	g_assert_cmpuint(lf_mw_esm_count_type(esm, "LAND"), ==, 0);
	npcs = lf_mw_esm_get_records_of_type(esm, "NPC_");
	g_assert_cmpuint(npcs->len, ==, 2);

	/* lookup ignores case; the later definition wins */
	dagger = lf_mw_esm_find(esm, "WEAP", "TEST_DAGGER");
	g_assert_nonnull(dagger);
	first = lf_mw_esm_get_record(esm, 5);
	g_assert_cmpstr(lf_mw_record_get_type_name(first), ==, "WEAP");
	g_assert_cmpuint(lf_mw_record_get_offset(dagger), >, lf_mw_record_get_offset(first));
	g_assert_null(lf_mw_esm_find(esm, "ARMO", "test_dagger"));
	g_assert_null(lf_mw_esm_get_record(esm, 99));

	/* generic access */
	stat = lf_mw_esm_find(esm, "STAT", "test_static");
	g_assert_cmpstr(lf_mw_record_get_id(stat), ==, "test_static");
	g_assert_cmpuint(lf_mw_record_get_subrecord_count(stat), ==, 2);
	g_assert_cmpstr(lf_mw_record_get_subrecord_type(stat, 1), ==, "MODL");
	g_assert_cmpint(lf_mw_record_find_subrecord(stat, "MODL"), ==, 1);
	g_assert_cmpint(lf_mw_record_find_subrecord(stat, "FNAM"), ==, -1);
	model = lf_mw_record_dup_string(stat, "MODL");
	g_assert_cmpstr(model, ==, "s\\test.nif");
	modl = lf_mw_record_get_data(stat, "MODL");
	g_assert_cmpuint(g_bytes_get_size(modl), ==, strlen("s\\test.nif") + 1);
	g_assert_false(lf_mw_record_is_deleted(stat));
	g_assert_null(lf_mw_record_get_subrecord_type(stat, 5));

	deleted = lf_mw_esm_find(esm, "MISC", "test_deleted");
	g_assert_true(lf_mw_record_is_deleted(deleted));
}

static void
test_esm_typed(void)
{
	g_autoptr(LfMwEsm) esm = sample_esm();
	g_autoptr(GError) error = NULL;

	{
		g_autoptr(LfMwRecord) r = lf_mw_esm_find(esm, "RACE", "test race");
		g_autoptr(LfMwRace) race = lf_mw_race_new_from_record(r, &error);

		g_assert_no_error(error);
		g_assert_cmpstr(race->id, ==, "Test Race");
		g_assert_cmpstr(race->name, ==, "Testling");
		g_assert_cmpint(race->skill_ids[0], ==, 8);
		g_assert_cmpint(race->skill_bonuses[0], ==, 5);
		g_assert_cmpint(race->skill_ids[1], ==, -1);
		g_assert_cmpint(race->attributes_male[0], ==, 40);
		g_assert_cmpint(race->attributes_female[0], ==, 30);
		g_assert_cmpfloat_with_epsilon(race->height_female, 0.9, 1e-5);
		g_assert_cmpfloat_with_epsilon(race->weight_male, 1.2, 1e-5);
		g_assert_true((race->flags & LF_MW_RACE_PLAYABLE) != 0);
		g_assert_false((race->flags & LF_MW_RACE_BEAST) != 0);
		g_assert_cmpuint(g_strv_length(race->spells), ==, 1);
		g_assert_cmpstr(race->spells[0], ==, "test_ability");
		g_assert_nonnull(race->description);
		g_assert_true(lf_mw_race_ref(race) == race);
		lf_mw_race_unref(race);
	}
	{
		g_autoptr(LfMwRecord) r = lf_mw_esm_find(esm, "BODY", "b_test_head");
		g_autoptr(LfMwBodyPart) part = lf_mw_body_part_new_from_record(r, &error);

		g_assert_no_error(error);
		g_assert_cmpint(part->part, ==, LF_MW_BODY_PART_HEAD);
		g_assert_cmpint(part->kind, ==, LF_MW_BODY_PART_KIND_SKIN);
		g_assert_true((part->flags & LF_MW_BODY_PART_FEMALE) != 0);
		g_assert_false(part->vampire);
		g_assert_cmpstr(part->race, ==, "Test Race");
		g_assert_cmpstr(part->model, ==, "b\\b_test_head.nif");
	}
	{
		g_autoptr(LfMwRecord) r = lf_mw_esm_find(esm, "ARMO", "test_cuirass");
		g_autoptr(LfMwArmor) armor = lf_mw_armor_new_from_record(r, &error);

		g_assert_no_error(error);
		g_assert_cmpint(armor->type, ==, 1);
		g_assert_cmpint(armor->armor_rating, ==, 15);
		g_assert_cmpint(armor->health, ==, 300);
		g_assert_cmpint(armor->value, ==, 100);
		g_assert_cmpint(armor->enchant_points, ==, 10);
		g_assert_cmpfloat_with_epsilon(armor->weight, 25.0, 1e-5);
		g_assert_cmpstr(armor->icon, ==, "a\\tx_test_cuirass.tga");
		g_assert_cmpuint(armor->n_parts, ==, 2);
		g_assert_cmpint(armor->parts[0].slot, ==, LF_MW_PART_SLOT_CUIRASS);
		g_assert_cmpstr(armor->parts[0].male, ==, "a_test_m");
		g_assert_cmpstr(armor->parts[0].female, ==, "a_test_f");
		g_assert_cmpint(armor->parts[1].slot, ==, LF_MW_PART_SLOT_LEFT_PAULDRON);
		g_assert_null(armor->parts[1].female);
	}
	{
		g_autoptr(LfMwRecord) r = lf_mw_esm_find(esm, "CLOT", "test_shirt");
		g_autoptr(LfMwClothing) shirt = lf_mw_clothing_new_from_record(r, &error);

		g_assert_no_error(error);
		g_assert_cmpint(shirt->type, ==, 2);
		g_assert_cmpint(shirt->value, ==, 5);
		g_assert_cmpint(shirt->enchant_points, ==, 20);
		g_assert_cmpuint(shirt->n_parts, ==, 1);
		g_assert_cmpstr(shirt->parts[0].male, ==, "c_test_shirt");
	}
	{
		g_autoptr(LfMwRecord) r = lf_mw_esm_find(esm, "WEAP", "test_dagger");
		g_autoptr(LfMwWeapon) w = lf_mw_weapon_new_from_record(r, &error);

		g_assert_no_error(error);
		g_assert_cmpint(w->value, ==, 30);
		g_assert_cmpint(w->type, ==, 0);
		g_assert_cmpint(w->health, ==, 400);
		g_assert_cmpfloat_with_epsilon(w->speed, 2.5, 1e-5);
		g_assert_cmpint(w->enchant_points, ==, 50);
		g_assert_cmpint(w->chop[0], ==, 4);
		g_assert_cmpint(w->chop[1], ==, 5);
		g_assert_cmpint(w->slash[1], ==, 6);
		g_assert_cmpint(w->thrust[0], ==, 7);
		g_assert_cmpuint(w->flags, ==, 2);
		g_assert_cmpstr(w->model, ==, "w\\test_dagger.nif");
	}
	{
		g_autoptr(LfMwRecord) r = lf_mw_esm_find(esm, "CREA", "test_crab");
		g_autoptr(LfMwCreature) c = lf_mw_creature_new_from_record(r, &error);

		g_assert_no_error(error);
		g_assert_cmpint(c->level, ==, 3);
		g_assert_cmpint(c->health, ==, 20);
		g_assert_cmpint(c->attributes[7], ==, 17);
		g_assert_cmpint(c->attacks[0], ==, 1);
		g_assert_cmpint(c->attacks[5], ==, 6);
		g_assert_cmpint(c->gold, ==, 7);
		g_assert_cmpuint(c->flags, ==, 0x8);
		g_assert_cmpfloat_with_epsilon(c->scale, 1.5, 1e-5);
		g_assert_cmpuint(c->n_items, ==, 1);
		g_assert_cmpint(c->items[0].count, ==, 2);
		g_assert_cmpstr(c->items[0].id, ==, "test_meat");
	}
	{
		g_autoptr(LfMwRecord) r = lf_mw_esm_find(esm, "NPC_", "test_npc");
		g_autoptr(LfMwNpc) n = lf_mw_npc_new_from_record(r, &error);

		g_assert_no_error(error);
		g_assert_true(lf_mw_npc_is_female(n));
		g_assert_false(n->autocalc);
		g_assert_cmpstr(n->race, ==, "Test Race");
		g_assert_cmpstr(n->class_id, ==, "Guard");
		g_assert_cmpstr(n->head, ==, "b_test_head");
		g_assert_cmpstr(n->hair, ==, "b_test_hair");
		g_assert_cmpint(n->level, ==, 5);
		g_assert_cmpint(n->attributes[0], ==, 50);
		g_assert_cmpint(n->skills[0], ==, 30);
		g_assert_cmpint(n->skills[26], ==, 10);
		g_assert_cmpint(n->health, ==, 60);
		g_assert_cmpint(n->fatigue, ==, 80);
		g_assert_cmpint(n->disposition, ==, 50);
		g_assert_cmpint(n->rank, ==, 2);
		g_assert_cmpint(n->gold, ==, 12);
		g_assert_cmpuint(n->n_items, ==, 1);
	}
	{
		g_autoptr(LfMwRecord) r = lf_mw_esm_find(esm, "NPC_", "test_auto");
		g_autoptr(LfMwNpc) n = lf_mw_npc_new_from_record(r, &error);

		g_assert_no_error(error);
		g_assert_true(n->autocalc);
		g_assert_false(lf_mw_npc_is_female(n));
		g_assert_cmpint(n->level, ==, 9);
		g_assert_cmpint(n->disposition, ==, 40);
		g_assert_cmpint(n->gold, ==, 99);
		g_assert_cmpint(n->health, ==, 0);
		g_assert_cmpuint(n->n_items, ==, 0);
		g_assert_null(n->items);
	}
	/* the wrong record type and a record without its data */
	{
		g_autoptr(LfMwRecord) r = lf_mw_esm_find(esm, "STAT", "test_static");

		g_assert_null(lf_mw_weapon_new_from_record(r, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
}

static void
test_esm_malformed(void)
{
	g_autoptr(GBytes) bytes = lf_test_mw_esm_sample();
	const guint8 *data;
	gsize size;
	gsize cut;

	data = (const guint8 *)g_bytes_get_data(bytes, &size);

	/* any truncation that splits a record fails; one that ends on a
	 * record boundary is a shorter valid plugin */
	for (cut = 0; cut < size; cut += 3) {
		g_autoptr(GBytes) part = g_bytes_new_from_bytes(bytes, 0, cut);
		g_autoptr(GError) error = NULL;
		g_autoptr(LfMwEsm) esm = lf_mw_esm_new_from_bytes(part, "cut.esm", &error);

		if (esm == NULL)
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		else
			g_assert_cmpuint(lf_mw_esm_get_record_count(esm), <, 12);
	}

	/* not a plugin; a HEDR too short; a subrecord bigger than its record */
	{
		g_autoptr(GBytes) junk = g_bytes_new_static("GARBAGE GARBAGE GARBAGE", 23);
		g_autoptr(GError) error = NULL;

		g_assert_null(lf_mw_esm_new_from_bytes(junk, "junk", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	{
		LfTestMwEsm *w = lf_test_mw_esm_new(1, "a", "b", NULL);
		g_autoptr(GBytes) good = lf_test_mw_esm_finish(w);
		guint8 *copy = g_memdup2(g_bytes_get_data(good, NULL), g_bytes_get_size(good));
		g_autoptr(GBytes) bad = NULL;
		g_autoptr(GError) error = NULL;

		copy[16 + 4] = 10;  /* HEDR claims 10 bytes */
		copy[16 + 5] = 0;
		copy[4] = 18;       /* and the record shrinks to fit */
		copy[5] = 0;
		bad = g_bytes_new_take(copy, 16 + 18);
		g_assert_null(lf_mw_esm_new_from_bytes(bad, "hedr", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	{
		guint8 *copy = g_memdup2(data, size);
		g_autoptr(GBytes) bad = NULL;
		g_autoptr(GError) error = NULL;

		/* the first subrecord after the header record: make it huge */
		copy[16 + 8 + 300 + 16 + 4] = 0xff;
		copy[16 + 8 + 300 + 16 + 5] = 0x7f;
		bad = g_bytes_new_take(copy, size);
		g_assert_null(lf_mw_esm_new_from_bytes(bad, "sub", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	/* a RADT cut short is an error of the typed view, not a crash */
	{
		LfTestMwEsm *w = lf_test_mw_esm_new(1, "a", "b", NULL);
		g_autoptr(GBytes) b = NULL;
		g_autoptr(LfMwEsm) esm = NULL;
		g_autoptr(LfMwRecord) r = NULL;
		g_autoptr(GError) error = NULL;
		static const guint8 shorty[10] = { 0 };

		lf_test_mw_esm_record(w, "RACE", 0);
		lf_test_mw_esm_sub_string(w, "NAME", "short");
		lf_test_mw_esm_sub(w, "RADT", shorty, sizeof shorty);
		lf_test_mw_esm_record(w, "NPC_", 0);
		lf_test_mw_esm_sub_string(w, "NAME", "odd");
		lf_test_mw_esm_sub(w, "NPDT", shorty, sizeof shorty);
		lf_test_mw_esm_record(w, "BODY", 0);
		lf_test_mw_esm_sub_string(w, "NAME", "range");
		{
			static const guint8 bydt[4] = { 99, 0, 0, 0 };

			lf_test_mw_esm_sub(w, "BYDT", bydt, sizeof bydt);
		}
		b = lf_test_mw_esm_finish(w);
		esm = lf_mw_esm_new_from_bytes(b, "short", &error);
		g_assert_no_error(error);
		r = lf_mw_esm_find(esm, "RACE", "short");
		g_assert_null(lf_mw_race_new_from_record(r, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_clear_pointer(&r, lf_mw_record_unref);
		r = lf_mw_esm_find(esm, "NPC_", "odd");
		g_assert_null(lf_mw_npc_new_from_record(r, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_clear_pointer(&r, lf_mw_record_unref);
		r = lf_mw_esm_find(esm, "BODY", "range");
		g_assert_null(lf_mw_body_part_new_from_record(r, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

static void
test_esm_masters(void)
{
	static const gchar * const masters[3] = { "Morrowind.esm", "Tribunal.esm", NULL };
	LfTestMwEsm *w = lf_test_mw_esm_new(0, "x", "y", masters);
	g_autoptr(GBytes) bytes = lf_test_mw_esm_finish(w);
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMwEsm) esm = lf_mw_esm_new_from_bytes(bytes, "plugin.esp", &error);
	const gchar * const *list;

	g_assert_no_error(error);
	g_assert_cmpuint(lf_mw_esm_get_file_type(esm), ==, 0);
	list = lf_mw_esm_get_masters(esm);
	g_assert_cmpuint(g_strv_length((gchar **)list), ==, 2);
	g_assert_cmpstr(list[1], ==, "Tribunal.esm");
}

/* --- VFS and textures --- */

static void
test_vfs(void)
{
	g_autofree gchar *root = make_root();
	g_autofree gchar *loose_dir = NULL;
	g_autofree gchar *loose = NULL;
	g_autoptr(LfMwInstall) install = NULL;
	g_autoptr(LfMwVfs) vfs = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(LfMwNif) nif = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfVfs) game = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *where = NULL;
	g_auto(GStrv) list = NULL;
	guint8 *pixels;

	lf_test_mw_write_install(root, TRUE);
	install = lf_mw_install_new(LF_INSTALL_SOURCE_CLI, root, NULL);
	vfs = lf_mw_vfs_new_for_install(install, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mw_vfs_get_archive_count(vfs), ==, 2);
	g_assert_nonnull(lf_mw_vfs_get_archive(vfs, 1));
	g_assert_null(lf_mw_vfs_get_archive(vfs, 2));

	/* the stored .tga name finds the .dds; Tribunal's (blue) wins */
	path = lf_mw_texture_resolve(vfs, "TX_Test.tga");
	g_assert_cmpstr(path, ==, "textures/tx_test.dds");
	g_assert_null(lf_mw_texture_resolve(vfs, "tx_missing.tga"));
	where = lf_mw_vfs_describe(vfs, path);
	g_assert_cmpstr(where, ==, "archive 1");
	image = lf_mw_texture_load_image(vfs, "textures\\tx_test.tga", &error);
	g_assert_no_error(error);
	g_assert_cmpint(grl_image_get_width(image), ==, 4);
	pixels = grl_image_get_pixels(image, NULL);
	g_assert_nonnull(pixels);
	g_assert_cmpuint(pixels[0], ==, 0);
	g_assert_cmpuint(pixels[2], ==, 255);
	g_assert_null(lf_mw_texture_load_image(vfs, "tx_missing.tga", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* a loose file beats every archive */
	loose_dir = g_build_filename(lf_mw_install_get_data_path(install), "Textures", NULL);
	g_assert_cmpint(g_mkdir_with_parents(loose_dir, 0700), ==, 0);
	loose = g_build_filename(loose_dir, "TX_TEST.DDS", NULL);
	g_assert_true(g_file_set_contents(loose, "not really a dds", -1, NULL));
	g_clear_pointer(&where, g_free);
	where = lf_mw_vfs_describe(vfs, "textures/tx_test.dds");
	g_assert_true(g_str_has_prefix(where, "loose "));
	g_assert_null(lf_mw_texture_load_image(vfs, "tx_test.tga", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* meshes: "meshes/" is implied */
	nif = lf_mw_vfs_load_nif(vfs, "test\\quad.nif", &error);
	g_assert_no_error(error);
	g_assert_nonnull(nif);
	g_assert_true(lf_mw_vfs_exists(vfs, "MESHES/TEST/QUAD.NIF"));
	g_assert_false(lf_mw_vfs_exists(vfs, "meshes/none.nif"));
	bytes = lf_mw_vfs_open(vfs, "meshes/none.nif", &error);
	g_assert_null(bytes);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* the loose file shadows the archived texture of its name: listed once (gaps G8) */
	list = lf_mw_vfs_list(vfs, "textures/", ".dds");
	g_assert_cmpuint(g_strv_length(list), ==, 1);
	g_clear_pointer(&list, g_strfreev);
	/* a loose file no archive holds is listed too, in a subdirectory and in any case */
	{
		g_autofree gchar *sub = g_build_filename(loose_dir, "Sub", NULL);
		g_autofree gchar *only = g_build_filename(sub, "TX_ONLY.DDS", NULL);

		g_assert_cmpint(g_mkdir_with_parents(sub, 0700), ==, 0);
		g_assert_true(g_file_set_contents(only, "x", -1, NULL));
		list = lf_mw_vfs_list(vfs, "textures/", ".dds");
		g_assert_cmpuint(g_strv_length(list), ==, 2);
		g_assert_true(g_strv_contains((const gchar * const *)list, "textures/sub/tx_only.dds"));
		g_clear_pointer(&list, g_strfreev);
		list = lf_mw_vfs_list(vfs, "textures/sub/", NULL);
		g_assert_cmpuint(g_strv_length(list), ==, 1);
		g_clear_pointer(&list, g_strfreev);
		g_assert_true(lf_mw_vfs_exists(vfs, "textures/sub/tx_only.dds"));
		g_unlink(only);
		g_rmdir(sub);
	}
	/* a loose file that shadows an archived name is listed once */
	list = lf_mw_vfs_list(vfs, NULL, NULL);
	g_assert_cmpuint(g_strv_length(list), >=, 2);
	{
		guint hits;
		guint k;

		hits = 0;
		for (k = 0; list[k] != NULL; k++)
			hits += g_strcmp0(list[k], "textures/tx_test.dds") == 0;
		g_assert_cmpuint(hits, ==, 1);
	}
	g_clear_pointer(&list, g_strfreev);
	list = lf_mw_vfs_list(vfs, "meshes/", ".nif");
	g_assert_cmpuint(g_strv_length(list), ==, 1);
	g_clear_pointer(&list, g_strfreev);

	/* the game VFS carries the Morrowind layer */
	game = lf_vfs_new(root);
	g_assert_null(lf_mw_vfs_get_attached(game));
	lf_mw_vfs_attach(vfs, game);
	g_assert_true(lf_mw_vfs_get_attached(game) == vfs);
	lf_mw_vfs_attach(NULL, game);
	g_assert_null(lf_mw_vfs_get_attached(game));

	/* an invalid install is refused, a broken archive is an error */
	{
		g_autoptr(LfMwInstall) none = lf_mw_install_new(LF_INSTALL_SOURCE_CLI, "/nonexistent", NULL);
		g_autoptr(LfMwVfs) empty = lf_mw_vfs_new();

		g_assert_null(lf_mw_vfs_new_for_install(none, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INSTALL_INCOMPLETE);
		g_clear_error(&error);
		g_assert_false(lf_mw_vfs_add_archive(empty, loose, &error));
		g_assert_nonnull(error);
	}
	rm_rf(root);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/mw/install/layout", test_install_layout);
	g_test_add_func("/mw/install/incomplete", test_install_incomplete);
	g_test_add_func("/mw/locator/steam", test_locator_steam);
	g_test_add_func("/mw/locator/wine-and-standard", test_locator_wine_and_standard);
	g_test_add_func("/mw/locator/explicit", test_locator_explicit);
	g_test_add_func("/mw/bsa/read", test_bsa_read);
	g_test_add_func("/mw/bsa/malformed", test_bsa_malformed);
	g_test_add_func("/mw/esm/records", test_esm_records);
	g_test_add_func("/mw/esm/typed", test_esm_typed);
	g_test_add_func("/mw/esm/malformed", test_esm_malformed);
	g_test_add_func("/mw/esm/masters", test_esm_masters);
	g_test_add_func("/mw/vfs", test_vfs);

	return g_test_run();
}

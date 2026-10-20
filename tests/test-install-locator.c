/*
 * test-install-locator.c - Daggerfall install discovery tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every test builds a fake home directory in a temporary location and
 * points the locator at it through its home-dir/config-dir/data-dir/
 * system-dirs properties, so the real machine is never consulted.
 */

#include <librefall.h>

#include <glib/gstdio.h>
#include <stdlib.h>
#include <unistd.h>

typedef struct {
	gchar            *root;      /* temporary directory */
	gchar            *home;
	LfInstallLocator *locator;
} Fixture;

static const gchar * const no_system_dirs[] = { NULL };

static void
mkdirs(const gchar *path)
{
	g_assert_cmpint(g_mkdir_with_parents(path, 0700), ==, 0);
}

static void
touch(
	const gchar *dir,
	const gchar *name
){
	g_autofree gchar *path = NULL;

	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, "", 0, NULL));
}

static void
write_file(
	const gchar *path,
	const gchar *contents
){
	g_autofree gchar *dir = NULL;

	dir = g_path_get_dirname(path);
	mkdirs(dir);
	g_assert_true(g_file_set_contents(path, contents, -1, NULL));
}

/*
 * make_arena2:
 * Creates base/relative as an ARENA2 directory.  A complete one has
 * every required file and 472 TEXTURE.nnn files; an incomplete one only
 * has the marker archives.  @upper selects the file name case.
 */
static gchar *
make_arena2(
	const gchar *base,
	const gchar *relative,
	gboolean     complete,
	gboolean     upper
){
	gchar *dir;
	guint i;

	dir = g_build_filename(base, relative, NULL);
	mkdirs(dir);

	touch(dir, upper ? "ARCH3D.BSA" : "arch3d.bsa");
	touch(dir, upper ? "BLOCKS.BSA" : "blocks.bsa");
	touch(dir, upper ? "MAPS.BSA" : "maps.bsa");
	if (!complete)
		return dir;

	touch(dir, upper ? "DAGGER.SND" : "dagger.snd");
	touch(dir, upper ? "WOODS.WLD" : "woods.wld");
	for (i = 0; i < 472; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf(upper ? "TEXTURE.%03u" : "texture.%03u", i);
		touch(dir, name);
	}
	{
		g_autofree gchar *parent = NULL;

		/* FALL.EXE lives beside ARENA2, the way Steam and the CD ship it */
		parent = g_path_get_dirname(dir);
		touch(parent, upper ? "FALL.EXE" : "fall.exe");
	}
	return dir;
}

static void
rm_rf(const gchar *path)
{
	g_autoptr(GDir) dir = NULL;
	const gchar *entry;

	if (g_file_test(path, G_FILE_TEST_IS_SYMLINK) ||
	    !g_file_test(path, G_FILE_TEST_IS_DIR)) {
		g_unlink(path);
		return;
	}

	dir = g_dir_open(path, 0, NULL);
	while (dir != NULL && (entry = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *child = NULL;

		child = g_build_filename(path, entry, NULL);
		rm_rf(child);
	}
	g_rmdir(path);
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *config = NULL;
	g_autofree gchar *share = NULL;

	(void)data;

	/* the environment must not leak into the fake home */
	g_unsetenv(LF_INSTALL_ENV);
	g_unsetenv(LF_INSTALL_NO_AUTODETECT_ENV);

	f->root = g_dir_make_tmp("lf-locator-XXXXXX", NULL);
	g_assert_nonnull(f->root);
	f->home = g_build_filename(f->root, "home", NULL);
	config = g_build_filename(f->home, ".config", NULL);
	share = g_build_filename(f->home, ".local", "share", NULL);
	mkdirs(config);
	mkdirs(share);

	f->locator = (LfInstallLocator *)g_object_new(LF_TYPE_INSTALL_LOCATOR,
		"home-dir", f->home,
		"config-dir", config,
		"data-dir", share,
		"system-dirs", no_system_dirs,
		NULL);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	g_unsetenv(LF_INSTALL_ENV);
	g_unsetenv(LF_INSTALL_NO_AUTODETECT_ENV);
	g_clear_object(&f->locator);
	rm_rf(f->root);
	g_free(f->root);
	g_free(f->home);
}

/* resolves and checks the chosen source and ARENA2 path */
static void
assert_resolves(
	Fixture         *f,
	LfInstallSource  source,
	const gchar     *arena2
){
	g_autoptr(LfInstall) install = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *real_expected = NULL;
	g_autofree gchar *real_actual = NULL;

	install = lf_install_locator_resolve(f->locator, &error);
	g_assert_no_error(error);
	g_assert_nonnull(install);
	g_assert_cmpint(lf_install_get_source(install), ==, source);

	real_expected = realpath(arena2, NULL);
	real_actual = realpath(lf_install_get_arena2_path(install), NULL);
	g_assert_cmpstr(real_actual, ==, real_expected);
}

static void
test_nothing_found(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfInstall) install = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) all = NULL;

	(void)data;
	install = lf_install_locator_resolve(f->locator, &error);
	g_assert_null(install);
	g_assert_error(error, LF_ERROR, LF_ERROR_INSTALL_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, LF_INSTALL_ENV));

	all = lf_install_locator_scan(f->locator);
	g_assert_cmpuint(all->len, ==, 0);
}

static void
test_steam_native_library_folders(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *steam = NULL;
	g_autofree gchar *library = NULL;
	g_autofree gchar *vdf = NULL;
	g_autofree gchar *vdf_text = NULL;
	g_autofree gchar *manifest = NULL;
	g_autofree gchar *arena2 = NULL;

	(void)data;

	/* the game lives in a second library on another "drive", under a
	 * custom installdir taken from the app manifest */
	steam = g_build_filename(f->home, ".local", "share", "Steam", NULL);
	library = g_build_filename(f->root, "mnt", "games", "SteamLibrary", NULL);
	mkdirs(steam);

	vdf = g_build_filename(steam, "steamapps", "libraryfolders.vdf", NULL);
	vdf_text = g_strdup_printf(
		"\"libraryfolders\"\n{\n"
		"\t\"0\"\n\t{\n\t\t\"path\"\t\t\"%s\"\n\t\t\"apps\" { \"228980\" \"1\" }\n\t}\n"
		"\t\"1\"\n\t{\n\t\t\"path\"\t\t\"%s\"\n\t\t\"apps\" { \"275170\" \"1\" }\n\t}\n"
		"}\n", steam, library);
	write_file(vdf, vdf_text);

	manifest = g_build_filename(library, "steamapps", "appmanifest_275170.acf", NULL);
	write_file(manifest,
		"\"AppState\"\n{\n\t\"appid\"\t\t\"275170\"\n"
		"\t\"installdir\"\t\t\"Daggerfall Custom\"\n}\n");

	arena2 = make_arena2(library, "steamapps/common/Daggerfall Custom/DF/DAGGER/ARENA2",
	                     TRUE, TRUE);
	assert_resolves(f, LF_INSTALL_SOURCE_STEAM, arena2);
}

static void
test_steam_flatpak_fallback_dir(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *steam = NULL;
	g_autofree gchar *arena2 = NULL;

	(void)data;

	/* no manifest: the conventional directory name is used */
	steam = g_build_filename(f->home, ".var", "app", "com.valvesoftware.Steam",
	                         ".local", "share", "Steam", NULL);
	arena2 = make_arena2(steam,
	                     "steamapps/common/The Elder Scrolls II Daggerfall/DF/DAGGER/ARENA2",
	                     TRUE, TRUE);
	assert_resolves(f, LF_INSTALL_SOURCE_STEAM_FLATPAK, arena2);
}

/* the layout of Bethesda's free Steam release under Flatpak Steam */
static void
test_steam_flatpak_current_release(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *steam = NULL;
	g_autofree gchar *decoy = NULL;
	g_autofree gchar *manifest = NULL;
	g_autofree gchar *dfcd = NULL;
	g_autofree gchar *arena2 = NULL;

	(void)data;

	steam = g_build_filename(f->home, ".var", "app", "com.valvesoftware.Steam",
	                         ".local", "share", "Steam", NULL);

	/* another game's manifest must not be picked up */
	decoy = g_build_filename(steam, "steamapps", "appmanifest_294100.acf", NULL);
	write_file(decoy,
		"\"AppState\"\n{\n\t\"appid\"\t\t\"294100\"\n"
		"\t\"name\"\t\t\"RimWorld\"\n\t\"installdir\"\t\t\"RimWorld\"\n}\n");
	manifest = g_build_filename(steam, "steamapps",
	                            "appmanifest_" LF_INSTALL_STEAM_APP_ID ".acf", NULL);
	write_file(manifest,
		"\"AppState\"\n{\n\t\"appid\"\t\t\"" LF_INSTALL_STEAM_APP_ID "\"\n"
		"\t\"name\"\t\t\"The Elder Scrolls II: Daggerfall\"\n"
		"\t\"installdir\"\t\t\"The Elder Scrolls Daggerfall\"\n}\n");

	/* the release also ships the CD image directory next to DAGGER */
	dfcd = g_build_filename(steam, "steamapps", "common", "The Elder Scrolls Daggerfall",
	                        "DF", "DFCD", NULL);
	mkdirs(dfcd);
	arena2 = make_arena2(steam, "steamapps/common/The Elder Scrolls Daggerfall/DF/DAGGER/ARENA2",
	                     TRUE, TRUE);
	assert_resolves(f, LF_INSTALL_SOURCE_STEAM_FLATPAK, arena2);
}

/* an unknown app id is still found through the manifest's name */
static void
test_steam_manifest_name_scan(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *steam = NULL;
	g_autofree gchar *manifest = NULL;
	g_autofree gchar *arena2 = NULL;

	(void)data;

	steam = g_build_filename(f->home, ".local", "share", "Steam", NULL);
	manifest = g_build_filename(steam, "steamapps", "appmanifest_9999999.acf", NULL);
	write_file(manifest,
		"\"AppState\"\n{\n\t\"appid\"\t\t\"9999999\"\n"
		"\t\"name\"\t\t\"The Elder Scrolls II: DAGGERFALL Remaster\"\n"
		"\t\"installdir\"\t\t\"DF Remaster\"\n}\n");
	arena2 = make_arena2(steam, "steamapps/common/DF Remaster/DAGGER/ARENA2", TRUE, TRUE);
	assert_resolves(f, LF_INSTALL_SOURCE_STEAM, arena2);
}

static void
test_steam_symlinked_roots_deduplicated(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *steam = NULL;
	g_autofree gchar *dot_steam = NULL;
	g_autofree gchar *link = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autoptr(GPtrArray) all = NULL;

	(void)data;

	steam = g_build_filename(f->home, ".local", "share", "Steam", NULL);
	arena2 = make_arena2(steam,
	                     "steamapps/common/The Elder Scrolls II Daggerfall/DF/DAGGER/ARENA2",
	                     TRUE, TRUE);

	/* ~/.steam/steam -> ~/.local/share/Steam, as Steam sets it up */
	dot_steam = g_build_filename(f->home, ".steam", NULL);
	mkdirs(dot_steam);
	link = g_build_filename(dot_steam, "steam", NULL);
	g_assert_cmpint(symlink(steam, link), ==, 0);

	all = lf_install_locator_scan(f->locator);
	g_assert_cmpuint(all->len, ==, 1);
	g_assert_cmpint(lf_install_get_source((LfInstall *)g_ptr_array_index(all, 0)), ==,
	                LF_INSTALL_SOURCE_STEAM);
}

static void
test_heroic_gog(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *game = NULL;
	g_autofree gchar *other = NULL;
	g_autofree gchar *json = NULL;
	g_autofree gchar *json_path = NULL;
	g_autofree gchar *arena2 = NULL;

	(void)data;

	/* two installed GOG games; only one holds Daggerfall data */
	other = g_build_filename(f->root, "games", "Arena", NULL);
	mkdirs(other);
	game = g_build_filename(f->root, "games", "Daggerfall", NULL);
	arena2 = make_arena2(game, "DAGGER/ARENA2", TRUE, TRUE);

	json = g_strdup_printf(
		"{ \"installed\": [\n"
		"  { \"appName\": \"1\", \"install_path\": \"%s\", \"platform\": \"windows\" },\n"
		"  { \"appName\": \"2\", \"install_path\": \"%s\", \"platform\": \"windows\" }\n"
		"] }\n", other, game);
	json_path = g_build_filename(f->home, ".var", "app", "com.heroicgameslauncher.hgl",
	                             "config", "heroic", "gog_store", "installed.json", NULL);
	write_file(json_path, json);

	assert_resolves(f, LF_INSTALL_SOURCE_HEROIC_FLATPAK, arena2);
}

static void
test_heroic_malformed_json_ignored(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *json_path = NULL;
	g_autoptr(LfInstall) install = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;

	json_path = g_build_filename(f->home, ".config", "heroic", "gog_store",
	                             "installed.json", NULL);
	write_file(json_path, "{ \"installed\": [ { \"install_path\": 7 }, ");

	install = lf_install_locator_resolve(f->locator, &error);
	g_assert_null(install);
	g_assert_error(error, LF_ERROR, LF_ERROR_INSTALL_NOT_FOUND);
}

static void
test_wine_prefix_mixed_case(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *gog = NULL;
	g_autofree gchar *arena2 = NULL;

	(void)data;

	/* lower-case directories and files, as a manual copy may produce */
	gog = g_build_filename(f->home, ".wine", "drive_c", "GOG Games", "Daggerfall", NULL);
	arena2 = make_arena2(gog, "dagger/arena2", TRUE, FALSE);
	assert_resolves(f, LF_INSTALL_SOURCE_WINE, arena2);
}

static void
test_bottles_prefix(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *drive_c = NULL;
	g_autofree gchar *arena2 = NULL;

	(void)data;

	drive_c = g_build_filename(f->home, ".local", "share", "bottles", "bottles",
	                           "Gaming", "drive_c", NULL);
	arena2 = make_arena2(drive_c, "Program Files (x86)/GOG Galaxy/Games/Daggerfall/DAGGER/ARENA2",
	                     TRUE, TRUE);
	assert_resolves(f, LF_INSTALL_SOURCE_WINE, arena2);
}

static void
test_daggerfall_unity_settings(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *ini = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *arena2 = NULL;

	(void)data;

	arena2 = make_arena2(f->root, "dfu-data/ARENA2", TRUE, TRUE);
	text = g_strdup_printf("[Daggerfall]\nMyDaggerfallPath = %s\nSomething = 1\n", arena2);
	ini = g_build_filename(f->home, ".config", "unity3d", "Daggerfall Workshop",
	                       "Daggerfall Unity", "settings.ini", NULL);
	write_file(ini, text);

	assert_resolves(f, LF_INSTALL_SOURCE_DFU, arena2);
}

static void
test_search_paths_and_standard(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *custom = NULL;
	g_autofree gchar *standard = NULL;
	g_autofree gchar *search = NULL;
	const gchar *paths[2];

	(void)data;

	standard = make_arena2(f->home, "Games/Daggerfall/DAGGER/ARENA2", TRUE, TRUE);
	assert_resolves(f, LF_INSTALL_SOURCE_STANDARD, standard);

	/* a configured search path is tried before standard directories,
	 * and "~" expands to the locator's home */
	custom = make_arena2(f->home, "custom/ARENA2", TRUE, TRUE);
	search = g_strdup("~/custom");
	paths[0] = search;
	paths[1] = NULL;
	lf_install_locator_set_search_paths(f->locator, paths);
	assert_resolves(f, LF_INSTALL_SOURCE_SEARCH_PATH, custom);
}

static void
test_incomplete_reported(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *arena2 = NULL;
	g_autoptr(LfInstall) install = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) all = NULL;
	LfInstall *only;

	(void)data;

	arena2 = make_arena2(f->home, "Games/Daggerfall/ARENA2", FALSE, TRUE);
	install = lf_install_locator_resolve(f->locator, &error);
	g_assert_null(install);
	g_assert_error(error, LF_ERROR, LF_ERROR_INSTALL_INCOMPLETE);
	g_assert_nonnull(strstr(error->message, "WOODS.WLD"));

	all = lf_install_locator_scan(f->locator);
	g_assert_cmpuint(all->len, ==, 1);
	only = (LfInstall *)g_ptr_array_index(all, 0);
	g_assert_cmpint(lf_install_get_status(only), ==, LF_INSTALL_STATUS_INCOMPLETE);
	g_assert_true(g_strv_contains(lf_install_get_missing(only), "DAGGER.SND"));
	g_assert_true(g_strv_contains(lf_install_get_missing(only), "FALL.EXE"));
}

/* FALL.EXE beside ARENA2, or inside it; missing either way is incomplete */
static void
test_fall_exe_required(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *parent = NULL;
	g_autofree gchar *beside = NULL;
	g_autofree gchar *inside = NULL;
	g_autoptr(LfInstall) beside_ok = NULL;
	g_autoptr(LfInstall) inside_ok = NULL;
	g_autoptr(LfInstall) missing = NULL;
	g_autoptr(LfInstall) resolved = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;

	arena2 = make_arena2(f->root, "fall/ARENA2", TRUE, TRUE);
	beside_ok = lf_install_new(LF_INSTALL_SOURCE_CLI, arena2, NULL);
	g_assert_cmpint(lf_install_get_status(beside_ok), ==, LF_INSTALL_STATUS_VALID);

	parent = g_path_get_dirname(arena2);
	beside = g_build_filename(parent, "FALL.EXE", NULL);
	g_assert_cmpint(g_unlink(beside), ==, 0);
	touch(arena2, "FALL.EXE");
	inside_ok = lf_install_new(LF_INSTALL_SOURCE_CLI, arena2, NULL);
	g_assert_cmpint(lf_install_get_status(inside_ok), ==, LF_INSTALL_STATUS_VALID);

	inside = g_build_filename(arena2, "FALL.EXE", NULL);
	g_assert_cmpint(g_unlink(inside), ==, 0);
	missing = lf_install_new(LF_INSTALL_SOURCE_CLI, arena2, NULL);
	g_assert_cmpint(lf_install_get_status(missing), ==, LF_INSTALL_STATUS_INCOMPLETE);
	g_assert_true(g_strv_contains(lf_install_get_missing(missing), "FALL.EXE"));

	/* listed incomplete, and still the install the game starts */
	lf_install_locator_set_explicit(f->locator, LF_INSTALL_SOURCE_CLI, arena2);
	resolved = lf_install_locator_resolve(f->locator, &error);
	g_assert_no_error(error);
	g_assert_nonnull(resolved);
	g_assert_cmpint(lf_install_get_status(resolved), ==, LF_INSTALL_STATUS_INCOMPLETE);
	g_assert_true(g_strv_contains(lf_install_get_missing(resolved), "FALL.EXE"));
}

/* env beats CLI beats C config beats YAML beats autodetection */
static void
test_precedence(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *env = NULL;
	g_autofree gchar *cli = NULL;
	g_autofree gchar *c_cfg = NULL;
	g_autofree gchar *yaml = NULL;
	g_autofree gchar *steam = NULL;

	(void)data;

	env = make_arena2(f->root, "env/ARENA2", TRUE, TRUE);
	cli = make_arena2(f->root, "cli/ARENA2", TRUE, TRUE);
	c_cfg = make_arena2(f->root, "c/ARENA2", TRUE, TRUE);
	yaml = make_arena2(f->root, "yaml/ARENA2", TRUE, TRUE);
	steam = make_arena2(f->home,
	                    ".local/share/Steam/steamapps/common/The Elder Scrolls II Daggerfall/DF/DAGGER/ARENA2",
	                    TRUE, TRUE);

	assert_resolves(f, LF_INSTALL_SOURCE_STEAM, steam);

	lf_install_locator_set_explicit(f->locator, LF_INSTALL_SOURCE_YAML_CONFIG, yaml);
	assert_resolves(f, LF_INSTALL_SOURCE_YAML_CONFIG, yaml);

	lf_install_locator_set_explicit(f->locator, LF_INSTALL_SOURCE_C_CONFIG, c_cfg);
	assert_resolves(f, LF_INSTALL_SOURCE_C_CONFIG, c_cfg);

	lf_install_locator_set_explicit(f->locator, LF_INSTALL_SOURCE_CLI, cli);
	assert_resolves(f, LF_INSTALL_SOURCE_CLI, cli);

	g_setenv(LF_INSTALL_ENV, env, TRUE);
	assert_resolves(f, LF_INSTALL_SOURCE_ENV, env);
}

static void
test_env_list_fallthrough(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *good = NULL;
	g_autofree gchar *value = NULL;
	g_autoptr(GPtrArray) all = NULL;

	(void)data;

	good = make_arena2(f->root, "second/ARENA2", TRUE, TRUE);
	value = g_strdup_printf("%s/missing:%s", f->root, good);
	g_setenv(LF_INSTALL_ENV, value, TRUE);

	assert_resolves(f, LF_INSTALL_SOURCE_ENV, good);

	/* scan lists both env entries, the broken one included */
	all = lf_install_locator_scan(f->locator);
	g_assert_cmpuint(all->len, ==, 2);
	g_assert_cmpint(lf_install_get_status((LfInstall *)g_ptr_array_index(all, 0)), ==,
	                LF_INSTALL_STATUS_NOT_FOUND);
}

/* a broken explicit path is an error, never a silent fallback */
static void
test_explicit_invalid_does_not_fall_back(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *steam = NULL;
	g_autofree gchar *missing = NULL;
	g_autoptr(LfInstall) install = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;

	steam = make_arena2(f->home,
	                    ".local/share/Steam/steamapps/common/The Elder Scrolls II Daggerfall/DF/DAGGER/ARENA2",
	                    TRUE, TRUE);
	missing = g_build_filename(f->root, "typo", NULL);
	lf_install_locator_set_explicit(f->locator, LF_INSTALL_SOURCE_CLI, missing);

	install = lf_install_locator_resolve(f->locator, &error);
	g_assert_null(install);
	g_assert_error(error, LF_ERROR, LF_ERROR_INSTALL_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "cli"));
	g_assert_nonnull(strstr(error->message, "typo"));
}

static void
test_autodetect_disabled(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *standard = NULL;
	g_autoptr(LfInstall) install = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;

	standard = make_arena2(f->home, "Games/Daggerfall/ARENA2", TRUE, TRUE);

	lf_install_locator_set_autodetect(f->locator, FALSE);
	install = lf_install_locator_resolve(f->locator, &error);
	g_assert_null(install);
	g_assert_error(error, LF_ERROR, LF_ERROR_INSTALL_NOT_FOUND);
	g_clear_error(&error);

	/* the environment switch disables it too */
	lf_install_locator_set_autodetect(f->locator, TRUE);
	g_setenv(LF_INSTALL_NO_AUTODETECT_ENV, "1", TRUE);
	install = lf_install_locator_resolve(f->locator, &error);
	g_assert_null(install);
	g_clear_error(&error);

	g_setenv(LF_INSTALL_NO_AUTODETECT_ENV, "0", TRUE);
	assert_resolves(f, LF_INSTALL_SOURCE_STANDARD, standard);
}

static void
test_find_arena2_layouts(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *from_root = NULL;
	g_autofree gchar *from_dagger = NULL;
	g_autofree gchar *from_self = NULL;
	g_autofree gchar *dagger = NULL;

	root = g_dir_make_tmp("lf-layout-XXXXXX", NULL);
	arena2 = make_arena2(root, "DF/DAGGER/ARENA2", FALSE, TRUE);
	dagger = g_build_filename(root, "DF", "DAGGER", NULL);

	from_root = lf_install_find_arena2(root);
	from_dagger = lf_install_find_arena2(dagger);
	from_self = lf_install_find_arena2(arena2);
	g_assert_cmpstr(from_root, ==, arena2);
	g_assert_cmpstr(from_dagger, ==, arena2);
	g_assert_cmpstr(from_self, ==, arena2);
	g_assert_null(lf_install_find_arena2("/definitely/not/here"));

	rm_rf(root);
}

static void
test_fs_helpers(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *resolved = NULL;
	g_autofree gchar *expanded = NULL;
	g_autofree gchar *untouched = NULL;
	g_autofree gchar *dir = NULL;

	root = g_dir_make_tmp("lf-fs-XXXXXX", NULL);
	dir = g_build_filename(root, "Dagger", "Arena2", NULL);
	mkdirs(dir);
	touch(dir, "Texture.001");
	touch(dir, "TEXTURE.002");
	touch(dir, "texture.xyz1");

	resolved = lf_fs_resolve_ci(root, "DAGGER/ARENA2/texture.001");
	g_assert_nonnull(resolved);
	g_assert_true(g_str_has_suffix(resolved, "Dagger/Arena2/Texture.001"));
	g_assert_null(lf_fs_resolve_ci(root, "DAGGER/NOPE"));
	g_assert_cmpuint(lf_fs_count_matching_ci(dir, "TEXTURE.???"), ==, 2);

	expanded = lf_fs_expand_home("~/x", "/home/me");
	untouched = lf_fs_expand_home("/abs/~x", "/home/me");
	g_assert_cmpstr(expanded, ==, "/home/me/x");
	g_assert_cmpstr(untouched, ==, "/abs/~x");

	rm_rf(root);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) \
	g_test_add(path, Fixture, NULL, fixture_setup, func, fixture_teardown)

	ADD("/install-locator/nothing-found", test_nothing_found);
	ADD("/install-locator/steam-native-library-folders", test_steam_native_library_folders);
	ADD("/install-locator/steam-flatpak-fallback-dir", test_steam_flatpak_fallback_dir);
	ADD("/install-locator/steam-flatpak-current-release", test_steam_flatpak_current_release);
	ADD("/install-locator/steam-manifest-name-scan", test_steam_manifest_name_scan);
	ADD("/install-locator/steam-symlinked-roots", test_steam_symlinked_roots_deduplicated);
	ADD("/install-locator/heroic-gog", test_heroic_gog);
	ADD("/install-locator/heroic-malformed-json", test_heroic_malformed_json_ignored);
	ADD("/install-locator/wine-prefix-mixed-case", test_wine_prefix_mixed_case);
	ADD("/install-locator/bottles-prefix", test_bottles_prefix);
	ADD("/install-locator/daggerfall-unity-settings", test_daggerfall_unity_settings);
	ADD("/install-locator/search-paths-and-standard", test_search_paths_and_standard);
	ADD("/install-locator/incomplete-reported", test_incomplete_reported);
	ADD("/install-locator/fall-exe-required", test_fall_exe_required);
	ADD("/install-locator/precedence", test_precedence);
	ADD("/install-locator/env-list-fallthrough", test_env_list_fallthrough);
	ADD("/install-locator/explicit-invalid-no-fallback", test_explicit_invalid_does_not_fall_back);
	ADD("/install-locator/autodetect-disabled", test_autodetect_disabled);

#undef ADD

	g_test_add_func("/install/find-arena2-layouts", test_find_arena2_layouts);
	g_test_add_func("/fs/helpers", test_fs_helpers);

	return g_test_run();
}

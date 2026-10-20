/*
 * test-user-paths.c - ~/ expansion on the path options the help already shows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A path that is "~" or starts with "~/" is the account's home when it
 * is opened.  "~user" is left as written.  The value stored in the
 * configuration stays as written (YAML "~" is still null, not the home
 * directory).  The lookup-table cache stays keyed on that raw string.
 */

#include <librefall.h>

#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-session.h"
#include "formats/lf-unity-private.h"
#include "util/lf-perf-private.h"

/* the expanded form of ~/NAME under the isolated home */
static gchar *
home_child(const gchar *name)
{
	return g_build_filename(g_get_home_dir(), name, NULL);
}

/* GLib's per-test home is named before it is created */
static void
ensure_home(void)
{
	g_assert_cmpint(g_mkdir_with_parents(g_get_home_dir(), 0700), ==, 0);
}

static void
assert_no_tilde(const gchar *text)
{
	g_assert_nonnull(text);
	g_assert_null(strstr(text, "~"));
}

/* --- the helper --- */

static void
test_expand_helper(void)
{
	g_autofree gchar *child = NULL;
	g_autofree gchar *expanded = NULL;
	g_autofree gchar *bare = NULL;
	g_autofree gchar *user = NULL;
	g_autofree gchar *absolute = NULL;
	g_autofree gchar *stderr_path = NULL;
	g_autofree gchar *dash = NULL;
	g_autofree gchar *one = NULL;

	g_assert_null(lf_fs_expand_user_path(NULL));
	bare = lf_fs_expand_user_path("~");
	g_assert_cmpstr(bare, ==, g_get_home_dir());
	child = home_child("lf-tilde-helper");
	expanded = lf_fs_expand_user_path("~/lf-tilde-helper");
	g_assert_cmpstr(expanded, ==, child);
	user = lf_fs_expand_user_path("~nosuch/font.sf2");
	g_assert_cmpstr(user, ==, "~nosuch/font.sf2");
	absolute = lf_fs_expand_user_path("/tmp/lf-abs");
	g_assert_cmpstr(absolute, ==, "/tmp/lf-abs");
	/* perf's special targets are not paths */
	stderr_path = lf_fs_expand_user_path("stderr");
	dash = lf_fs_expand_user_path("-");
	one = lf_fs_expand_user_path("1");
	g_assert_cmpstr(stderr_path, ==, "stderr");
	g_assert_cmpstr(dash, ==, "-");
	g_assert_cmpstr(one, ==, "1");
}

/*
 * test_perf_log:
 * The first (and only) perf init in this process.  Registered first so
 * nothing else reads the target before it.
 */
static void
test_perf_log(void)
{
	g_autofree gchar *home_log = NULL;
	gboolean literal;

	g_unsetenv("LIBREFALL_PERF_LOG");
	ensure_home();
	home_log = home_child("lf-tilde-perf.log");
	g_unlink(home_log);
	g_unlink("~/lf-tilde-perf.log");
	lf_perf_set_log("~/lf-tilde-perf.log");
	g_assert_true(lf_perf_enabled());
	literal = g_file_test("~/lf-tilde-perf.log", G_FILE_TEST_EXISTS);
	g_unlink("~/lf-tilde-perf.log");
	g_assert_true(g_file_test(home_log, G_FILE_TEST_IS_REGULAR));
	g_assert_false(literal);
}

/* --- configuration files --- */

static void
test_yaml_null_stays_null(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *photo = NULL;
	const gchar *yaml =
		"saves:\n"
		"  dir: ~\n"
		"photo:\n"
		"  directory: ~/lf-tilde-photos\n";

	config = lf_config_new();
	g_assert_true(lf_config_load_yaml_data(config, yaml, -1, &error));
	g_assert_no_error(error);
	g_object_get(config, "saves-dir", &saves, "photo-directory", &photo, NULL);
	/* exact "~" is null; a "~/..." value is stored as written */
	g_assert_null(saves);
	g_assert_cmpstr(photo, ==, "~/lf-tilde-photos");
}

static void
test_find_config_files(void)
{
	g_autofree gchar *yaml_path = NULL;
	g_autofree gchar *c_path = NULL;
	g_autofree gchar *found_yaml = NULL;
	g_autofree gchar *found_c = NULL;
	g_autofree gchar *missing = NULL;

	ensure_home();
	yaml_path = home_child("lf-tilde.yaml");
	c_path = home_child("lf-tilde-config.c");
	g_assert_true(g_file_set_contents(yaml_path, "video:\n  width: 800\n", -1, NULL));
	g_assert_true(g_file_set_contents(c_path, "/* tilde */\n", -1, NULL));

	found_yaml = lf_config_find_yaml("~/lf-tilde.yaml");
	found_c = lf_config_compiler_find_source("~/lf-tilde-config.c");
	g_assert_cmpstr(found_yaml, ==, yaml_path);
	g_assert_cmpstr(found_c, ==, c_path);

	missing = lf_config_find_yaml("~/lf-tilde-missing.yaml");
	g_assert_null(missing);
	g_assert_null(lf_config_compiler_find_source("~/lf-tilde-missing.c"));
	/* an absolute path is unchanged */
	g_clear_pointer(&found_yaml, g_free);
	found_yaml = lf_config_find_yaml(yaml_path);
	g_assert_cmpstr(found_yaml, ==, yaml_path);
}

/* --- options opened by the library --- */

static void
test_soundfont(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *present = NULL;
	g_autofree gchar *missing = NULL;
	g_autofree gchar *found = NULL;

	ensure_home();
	config = lf_config_new();
	missing = home_child("lf-tilde-missing.sf2");
	g_object_set(config, "audio-soundfont", "~/lf-tilde-missing.sf2", NULL);
	g_assert_null(lf_music_player_find_soundfont(config, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, missing));
	assert_no_tilde(error->message);
	g_clear_error(&error);

	present = home_child("lf-tilde.sf2");
	g_assert_true(g_file_set_contents(present, "RIFF", 4, NULL));
	g_object_set(config, "audio-soundfont", "~/lf-tilde.sf2", NULL);
	found = lf_music_player_find_soundfont(config, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(found, ==, present);

	g_object_set(config, "audio-soundfont", "~nosuch/font.sf2", NULL);
	g_clear_pointer(&found, g_free);
	found = lf_music_player_find_soundfont(config, &error);
	g_assert_null(found);
	g_assert_nonnull(strstr(error->message, "~nosuch/font.sf2"));
}

static void
test_photo_directory(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfPhoto) photo = NULL;
	g_autofree gchar *stored = NULL;
	g_autofree gchar *chosen = NULL;
	g_autofree gchar *expected = NULL;

	config = lf_config_new();
	photo = lf_photo_new(config);
	expected = home_child("lf-tilde-photos");
	g_object_set(config, "photo-directory", "~/lf-tilde-photos", NULL);
	g_object_get(config, "photo-directory", &stored, NULL);
	g_assert_cmpstr(stored, ==, "~/lf-tilde-photos");
	chosen = lf_photo_get_directory(photo);
	g_assert_cmpstr(chosen, ==, expected);

	g_clear_pointer(&chosen, g_free);
	g_object_set(config, "photo-directory", "~", NULL);
	chosen = lf_photo_get_directory(photo);
	g_assert_cmpstr(chosen, ==, g_get_home_dir());

	g_clear_pointer(&chosen, g_free);
	g_object_set(config, "photo-directory", "~nosuch/photos", NULL);
	chosen = lf_photo_get_directory(photo);
	g_assert_cmpstr(chosen, ==, "~nosuch/photos");

	g_clear_pointer(&chosen, g_free);
	g_object_set(config, "photo-directory", "/tmp/lf-abs-photos", NULL);
	chosen = lf_photo_get_directory(photo);
	g_assert_cmpstr(chosen, ==, "/tmp/lf-abs-photos");
}

static void
test_spells(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfMagic) magic = NULL;
	g_autofree gchar *missing = NULL;
	g_autofree gchar *pattern = NULL;

	config = lf_config_new();
	missing = home_child("lf-tilde-missing.std");
	pattern = g_strdup_printf("*magic: %s:*", missing);
	g_object_set(config, "magic-spells-path", "~/lf-tilde-missing.std", NULL);
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, pattern);
	magic = lf_magic_new(config, NULL, NULL);
	g_test_assert_expected_messages();
	g_assert_null(lf_magic_get_spells(magic));
}

static void
test_quest_dfu_path(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *missing = NULL;

	missing = home_child("no-such-dfu");
	g_assert_null(lf_quest_library_new(NULL, "~/no-such-dfu", LF_QUEST_SOURCE_MODE_DFU, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_assert_nonnull(strstr(error->message, missing));
	g_assert_nonnull(strstr(error->message, "no Quests and Tables"));
	assert_no_tilde(error->message);
}

static void
test_colour_luts(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autofree gchar *missing = NULL;
	g_autofree gchar *pattern = NULL;
	g_autofree gchar *stored = NULL;
	LfLookLuts *luts;
	LfLookLuts *again;

	config = lf_config_new();
	missing = home_child("lf-tilde-luts");
	pattern = g_strdup_printf("*video.lut-dir: %s is not a directory*", missing);
	g_object_set(config, "video-lut-dir", "~/lf-tilde-luts", NULL);
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, pattern);
	luts = lf_look_luts_get_for_config(config);
	/* the raw option is the cache key: a second frame must not reload */
	again = lf_look_luts_get_for_config(config);
	g_test_assert_expected_messages();
	g_assert_nonnull(luts);
	g_assert_true(luts == again);
	g_object_get(config, "video-lut-dir", &stored, NULL);
	g_assert_cmpstr(stored, ==, "~/lf-tilde-luts");
}

static void
test_dfmod_paths(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *mods = NULL;
	g_autofree gchar *dfu = NULL;
	g_autofree gchar *vorbis = NULL;
	g_auto(GStrv) dirs = NULL;

	mods = home_child("lf-tilde-mods");
	g_assert_cmpint(g_mkdir_with_parents(mods, 0755), ==, 0);
	config = lf_config_new();
	g_object_set(config, "dfmod-mods-dir", "~/lf-tilde-mods", "dfmod-autodetect", FALSE, NULL);
	library = lf_dfmod_library_new();
	g_assert_true(lf_dfmod_library_configure(library, config, &error));
	g_assert_no_error(error);
	dirs = lf_dfmod_library_get_directories(library);
	g_assert_cmpstr(dirs[0], ==, mods);
	g_assert_null(dirs[1]);

	dfu = home_child("no-such-dfu");
	g_object_set(config, "dfmod-mods-dir", NULL, "dfmod-dfu-path", "~/no-such-dfu", NULL);
	g_clear_object(&library);
	library = lf_dfmod_library_new();
	g_assert_false(lf_dfmod_library_configure(library, config, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_assert_nonnull(strstr(error->message, dfu));
	assert_no_tilde(error->message);
	g_clear_error(&error);

	vorbis = home_child("lf-tilde-vorbis");
	g_object_set(config, "dfmod-dfu-path", NULL, "dfmod-vorbis-setups", "~/lf-tilde-vorbis", NULL);
	g_clear_object(&library);
	library = lf_dfmod_library_new();
	g_assert_true(lf_dfmod_library_configure(library, config, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_fsb5_get_vorbis_setup_dir(), ==, vorbis);
	lf_fsb5_set_vorbis_setup_dir(NULL);
}

static void
test_script_file(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *missing = NULL;

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	host = lf_mod_host_new(config, hooks, NULL);
	missing = home_child("lf-tilde-missing.lua");
	g_assert_null(lf_mod_host_load_script_file(host, "~/lf-tilde-missing.lua", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, missing));
	assert_no_tilde(error->message);
}

static void
test_save_directory_argument(void)
{
	g_autoptr(LfSaveGame) save = NULL;
	g_autofree gchar *expected = NULL;

	save = (LfSaveGame *)g_object_new(LF_TYPE_SAVE_GAME, NULL);
	expected = home_child("lf-tilde-saves-api");
	lf_save_game_set_directory(save, "~/lf-tilde-saves-api");
	g_assert_cmpstr(lf_save_game_get_directory(save), ==, expected);
	lf_save_game_set_directory(save, "/tmp/lf-abs-saves");
	g_assert_cmpstr(lf_save_game_get_directory(save), ==, "/tmp/lf-abs-saves");
}

/* saves.dir from the configuration, loose world data, and the MCP socket */
static void
test_session_paths(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfMcpServer) mcp = NULL;
	g_autoptr(LfMcpServer) mcp_env = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *wd = NULL;
	g_autofree gchar *bad = NULL;
	g_autofree gchar *wd_pattern = NULL;
	g_autofree gchar *sock = NULL;
	g_autofree gchar *sock_pattern = NULL;
	g_autofree gchar *env_sock = NULL;
	g_autofree gchar *env_pattern = NULL;

	saves = home_child("lf-tilde-saves");
	wd = home_child("lf-tilde-worlddata");
	bad = g_build_filename(wd, "location-0-1.json", NULL);
	g_assert_cmpint(g_mkdir_with_parents(wd, 0755), ==, 0);
	g_assert_true(g_file_set_contents(bad, "{ \"Name\": ", -1, NULL));

	lf_ts_world_setup(&world);
	g_object_set(world.config,
	             "saves-dir", "~/lf-tilde-saves",
	             "mods-world-data", TRUE,
	             "mods-world-data-path", "~/lf-tilde-worlddata",
	             NULL);
	wd_pattern = g_strdup_printf("*world data %s*ignored*", bad);
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_MESSAGE, wd_pattern);
	session = lf_ts_world_new_session(&world);
	g_test_assert_expected_messages();
	g_assert_cmpstr(lf_save_game_get_directory(lf_session_get_save_game(session)), ==, saves);

	sock = home_child("lf-tilde.sock");
	mcp = lf_mcp_server_new(session);
	if (strlen(sock) >= 100) {
		g_assert_false(lf_mcp_server_listen_socket(mcp, "~/lf-tilde.sock", &error));
		g_assert_nonnull(strstr(error->message, sock));
		assert_no_tilde(error->message);
	} else {
		sock_pattern = g_strdup_printf("*mcp: serving*%s*", sock);
		g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_MESSAGE, sock_pattern);
		g_assert_true(lf_mcp_server_listen_socket(mcp, "~/lf-tilde.sock", &error));
		g_assert_no_error(error);
		g_test_assert_expected_messages();
		g_assert_cmpstr(lf_mcp_server_get_socket_path(mcp), ==, sock);
	}

	g_clear_error(&error);
	env_sock = home_child("lf-tilde-env.sock");
	g_setenv("LIBREFALL_MCP_SOCKET", "~/lf-tilde-env.sock", TRUE);
	mcp_env = lf_mcp_server_new(session);
	if (strlen(env_sock) >= 100) {
		g_assert_false(lf_mcp_server_listen_socket(mcp_env, NULL, &error));
		g_assert_nonnull(strstr(error->message, env_sock));
		assert_no_tilde(error->message);
	} else {
		env_pattern = g_strdup_printf("*mcp: serving*%s*", env_sock);
		g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_MESSAGE, env_pattern);
		g_assert_true(lf_mcp_server_listen_socket(mcp_env, NULL, &error));
		g_assert_no_error(error);
		g_test_assert_expected_messages();
		g_assert_cmpstr(lf_mcp_server_get_socket_path(mcp_env), ==, env_sock);
	}
	g_unsetenv("LIBREFALL_MCP_SOCKET");

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* --list-saves and --upgrade-saves print the expanded directory */
static void
test_saves_cli(void)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	const gchar *list_args[] = { "--list-saves", "--saves-dir", "~/lf-tilde-saves", NULL };
	const gchar *upgrade_args[] = { "--upgrade-saves", "--saves-dir", "~/lf-tilde-saves", NULL };
	gint status;

	ensure_home();
	dir = home_child("lf-tilde-saves");
	g_assert_cmpint(g_mkdir_with_parents(dir, 0755), ==, 0);
	/* GLib's isolation points HOME at /dev/null for children */
	g_setenv("HOME", g_get_home_dir(), TRUE);
	status = lf_ts_run_librefall(g_get_tmp_dir(), list_args, &out, &err);
	g_assert_cmpint(status, ==, 0);
	g_assert_nonnull(strstr(out, dir));
	g_assert_null(strstr(out, "~/"));
	g_clear_pointer(&out, g_free);
	g_clear_pointer(&err, g_free);
	status = lf_ts_run_librefall(g_get_tmp_dir(), upgrade_args, &out, &err);
	g_assert_cmpint(status, ==, 0);
	g_assert_nonnull(strstr(out, dir));
	g_assert_null(strstr(out, "~/"));
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	/* perf init is process-global and sticks at the first read */
	g_test_add_func("/user-paths/perf-log", test_perf_log);
	g_test_add_func("/user-paths/expand-helper", test_expand_helper);
	g_test_add_func("/user-paths/yaml-null", test_yaml_null_stays_null);
	g_test_add_func("/user-paths/find-config-files", test_find_config_files);
	g_test_add_func("/user-paths/soundfont", test_soundfont);
	g_test_add_func("/user-paths/photo-directory", test_photo_directory);
	g_test_add_func("/user-paths/spells", test_spells);
	g_test_add_func("/user-paths/quest-dfu-path", test_quest_dfu_path);
	g_test_add_func("/user-paths/colour-luts", test_colour_luts);
	g_test_add_func("/user-paths/dfmod-paths", test_dfmod_paths);
	g_test_add_func("/user-paths/script-file", test_script_file);
	g_test_add_func("/user-paths/save-directory-argument", test_save_directory_argument);
	g_test_add_func("/user-paths/session-paths", test_session_paths);
	g_test_add_func("/user-paths/saves-cli", test_saves_cli);

	return g_test_run();
}

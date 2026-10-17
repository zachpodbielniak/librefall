/*
 * test-profile.c - player profiles: names, paths, isolation, the
 * profiles' life (create, list, delete aside, switch requests)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  Hermetic: G_TEST_OPTION_ISOLATE_DIRS gives every case
 * its own XDG directories; sessions use the synthetic world.
 */

#include "librefall.h"
#include "fixtures/lf-test-session.h"

#include <string.h>
#include <glib/gstdio.h>

/* every case leaves the default profile active */
static void
reset_active(void)
{
	lf_profile_set_active(NULL);
	lf_profile_request_switch(NULL, NULL);
}

static gchar *
config_path(const gchar *rest)
{
	return g_build_filename(g_get_user_config_dir(), "librefall", rest, NULL);
}

static gchar *
data_path(const gchar *rest)
{
	return g_build_filename(g_get_user_data_dir(), "librefall", rest, NULL);
}

/* valid names; every refusal names its reason */
static void
test_names(void)
{
	static const gchar *const good[] = { "default", "alt", "Wren-2", "a_b", "9lives",
	                                     "abcdefghijklmnopqrstuvwxyz012345", NULL };
	static const gchar *const bad[] = { "", "-alt", "_x", "a b", "a/b", "..", "a.b", "Default", "DEFAULT",
	                                    "abcdefghijklmnopqrstuvwxyz0123456", "caf\xc3\xa9", NULL };
	g_autoptr(GError) error = NULL;
	g_autoptr(LfProfile) refused = NULL;
	guint i;

	for (i = 0; good[i] != NULL; i++) {
		g_assert_true(lf_profile_name_is_valid(good[i], &error));
		g_assert_no_error(error);
	}
	for (i = 0; bad[i] != NULL; i++) {
		g_assert_false(lf_profile_name_is_valid(bad[i], &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	g_assert_false(lf_profile_name_is_valid(NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	refused = lf_profile_new("bad name", &error);
	g_assert_null(refused);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* the default profile is librefall's historic paths; another is under profiles/ */
static void
test_paths(void)
{
	g_autoptr(LfProfile) def = NULL;
	g_autoptr(LfProfile) alt = NULL;
	g_autofree gchar *config = NULL;
	g_autofree gchar *data = NULL;
	g_autofree gchar *alt_config = NULL;
	g_autofree gchar *alt_data = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *shots = NULL;
	g_autofree gchar *file = NULL;

	reset_active();
	def = lf_profile_new(NULL, NULL);
	g_assert_cmpstr(lf_profile_get_name(def), ==, LF_PROFILE_DEFAULT);
	g_assert_true(lf_profile_is_default(def));
	config = g_build_filename(g_get_user_config_dir(), "librefall", NULL);
	data = g_build_filename(g_get_user_data_dir(), "librefall", NULL);
	g_assert_cmpstr(lf_profile_get_config_dir(def), ==, config);
	g_assert_cmpstr(lf_profile_get_data_dir(def), ==, data);
	saves = lf_profile_get_saves_dir(def);
	g_free(file);
	file = data_path("saves");
	g_assert_cmpstr(saves, ==, file);
	g_assert_true(lf_profile_exists(def));

	alt = lf_profile_new("alt", NULL);
	g_assert_false(lf_profile_is_default(alt));
	alt_config = config_path("profiles/alt");
	alt_data = data_path("profiles/alt");
	g_assert_cmpstr(lf_profile_get_config_dir(alt), ==, alt_config);
	g_assert_cmpstr(lf_profile_get_data_dir(alt), ==, alt_data);
	shots = lf_profile_get_screenshots_dir(alt);
	g_free(file);
	file = data_path("profiles/alt/screenshots");
	g_assert_cmpstr(shots, ==, file);
	g_free(file);
	file = lf_profile_build_config_path(alt, "macros.yaml");
	g_assert_true(g_str_has_suffix(file, "profiles/alt/macros.yaml"));
	g_assert_false(lf_profile_exists(alt));
}

/* what the process resolves follows the active profile */
static void
test_active_paths(void)
{
	g_autoptr(LfProfile) alt = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *user = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *found = NULL;
	g_autofree gchar *default_yaml = NULL;
	g_autofree gchar *alt_yaml = NULL;
	g_autofree gchar *expect = NULL;

	reset_active();
	/* the default profile: the old paths */
	user = lf_config_get_user_yaml_path();
	expect = config_path("config.yaml");
	g_assert_cmpstr(user, ==, expect);
	g_free(user);
	g_free(expect);

	alt = lf_profile_new("alt", NULL);
	lf_profile_set_active(alt);
	g_assert_true(lf_profile_get_active() == alt);
	user = lf_config_get_user_yaml_path();
	expect = config_path("profiles/alt/config.yaml");
	g_assert_cmpstr(user, ==, expect);
	saves = lf_save_game_default_directory();
	g_assert_true(g_str_has_suffix(saves, "librefall/profiles/alt/saves"));

	/* a profile without its own config.yaml reads the default one ... */
	default_yaml = config_path("config.yaml");
	g_assert_cmpint(g_mkdir_with_parents(lf_profile_get_config_dir(lf_profile_get_active()), 0700), ==, 0);
	{
		g_autofree gchar *dir = g_path_get_dirname(default_yaml);

		g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	}
	g_assert_true(g_file_set_contents(default_yaml, "video:\n  fov: 70\n", -1, &error));
	g_assert_no_error(error);
	found = lf_config_find_yaml(NULL);
	g_assert_cmpstr(found, ==, default_yaml);
	g_free(found);

	/* ... until it has one */
	alt_yaml = lf_config_get_user_yaml_path();
	g_assert_true(g_file_set_contents(alt_yaml, "video:\n  fov: 80\n", -1, &error));
	g_assert_no_error(error);
	found = lf_config_find_yaml(NULL);
	g_assert_cmpstr(found, ==, alt_yaml);
	reset_active();
}

/* a session's account files and saves are the active profile's */
static void
test_isolation(void)
{
	g_autoptr(LfProfile) alt = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfSession) plain = NULL;
	LfTsWorld world;
	const gchar *path;

	reset_active();
	alt = lf_profile_new("alt", NULL);
	lf_profile_set_active(alt);
	lf_ts_world_setup(&world);
	/* saves.dir unset: the profile's own saves */
	g_object_set(world.config, "saves-dir", NULL, NULL);
	session = lf_ts_world_new_session(&world);

	path = lf_macro_runner_get_account_path(lf_macro_runner_get_for_session(session));
	g_assert_true(g_str_has_suffix(path, "librefall/profiles/alt/macros.yaml"));
	path = lf_hud_layout_get_path(lf_hud_get_layout(lf_hud_get_for_session(session)));
	g_assert_true(g_str_has_suffix(path, "librefall/profiles/alt/hud-layout.yaml"));
	path = lf_achievements_get_account_file(lf_achievements_get_for_session(session));
	g_assert_true(g_str_has_prefix(path, g_get_user_data_dir()));
	g_assert_true(g_str_has_suffix(path, "librefall/profiles/alt/achievements.yaml"));
	path = lf_save_game_get_directory(lf_session_get_save_game(session));
	g_assert_true(g_str_has_suffix(path, "librefall/profiles/alt/saves"));

	/* the default profile's session keeps the old files */
	reset_active();
	plain = lf_ts_world_new_session(&world);
	path = lf_macro_runner_get_account_path(lf_macro_runner_get_for_session(plain));
	g_assert_true(g_str_has_suffix(path, "librefall/macros.yaml"));
	g_assert_null(strstr(path, "profiles"));
	path = lf_save_game_get_directory(lf_session_get_save_game(plain));
	g_assert_true(g_str_has_suffix(path, "librefall/saves"));

	g_clear_object(&session);
	g_clear_object(&plain);
	lf_ts_world_teardown(&world);
}

/* create, list, delete (moved aside, never removed), refusals */
static void
test_lifecycle(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfProfile) made = NULL;
	g_autoptr(LfProfile) again = NULL;
	g_auto(GStrv) names = NULL;
	g_autofree gchar *save = NULL;
	g_autofree gchar *deleted = NULL;
	g_autoptr(GDir) dir = NULL;
	const gchar *entry;
	gboolean found;

	reset_active();
	names = lf_profile_list();
	g_assert_cmpuint(g_strv_length(names), ==, 1);
	g_assert_cmpstr(names[0], ==, LF_PROFILE_DEFAULT);
	g_strfreev(names);

	made = lf_profile_create("zeta", &error);
	g_assert_no_error(error);
	g_assert_nonnull(made);
	g_assert_true(lf_profile_exists(made));
	g_object_unref(lf_profile_create("alpha", &error));
	g_assert_no_error(error);
	again = lf_profile_create("zeta", &error);
	g_assert_null(again);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_null(lf_profile_create("no good", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a stray directory with a bad name is no profile */
	{
		g_autofree gchar *stray = config_path("profiles/not valid");

		g_assert_cmpint(g_mkdir_with_parents(stray, 0700), ==, 0);
	}
	names = lf_profile_list();
	g_assert_cmpuint(g_strv_length(names), ==, 3);
	g_assert_cmpstr(names[0], ==, "default");
	g_assert_cmpstr(names[1], ==, "alpha");
	g_assert_cmpstr(names[2], ==, "zeta");

	/* the player's save survives the delete */
	save = lf_profile_build_data_path(made, "saves/hero.yaml");
	{
		g_autofree gchar *parent = g_path_get_dirname(save);

		g_assert_cmpint(g_mkdir_with_parents(parent, 0700), ==, 0);
	}
	g_assert_true(g_file_set_contents(save, "kept", -1, &error));
	g_assert_true(lf_profile_delete("zeta", &error));
	g_assert_no_error(error);
	g_assert_false(lf_profile_exists(made));
	g_assert_false(g_file_test(save, G_FILE_TEST_EXISTS));
	deleted = data_path("deleted-profiles");
	dir = g_dir_open(deleted, 0, &error);
	g_assert_no_error(error);
	found = FALSE;
	while ((entry = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *kept = g_build_filename(deleted, entry, "data", "saves", "hero.yaml", NULL);
		g_autofree gchar *config = g_build_filename(deleted, entry, "config", NULL);

		if (g_str_has_prefix(entry, "zeta-") && g_file_test(kept, G_FILE_TEST_IS_REGULAR) &&
		    g_file_test(config, G_FILE_TEST_IS_DIR))
			found = TRUE;
	}
	g_assert_true(found);

	/* refusals: the default, the active one, a missing one */
	g_assert_false(lf_profile_delete(LF_PROFILE_DEFAULT, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_profile_delete("zeta", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	{
		g_autoptr(LfProfile) alpha = lf_profile_new("alpha", NULL);

		lf_profile_set_active(alpha);
		g_assert_false(lf_profile_delete("alpha", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
	}
	reset_active();
}

/* the profiles page's Use: a recorded restart into an existing profile */
static void
test_switch_request(void)
{
	g_autoptr(GError) error = NULL;

	reset_active();
	g_assert_null(lf_profile_get_requested_switch());
	g_assert_false(lf_profile_request_switch("ghost", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_profile_request_switch("../x", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_profile_get_requested_switch());

	g_object_unref(lf_profile_create("ghost", &error));
	g_assert_no_error(error);
	g_assert_true(lf_profile_request_switch("ghost", &error));
	g_assert_cmpstr(lf_profile_get_requested_switch(), ==, "ghost");
	g_assert_true(lf_profile_request_switch(LF_PROFILE_DEFAULT, &error));
	g_assert_cmpstr(lf_profile_get_requested_switch(), ==, LF_PROFILE_DEFAULT);
	g_assert_true(lf_profile_request_switch(NULL, &error));
	g_assert_null(lf_profile_get_requested_switch());
}

/* --profile on the real executable: a bad name is a usage error, a new
 * one is created (--list-saves needs no game data) */
static void
test_cli(void)
{
	static const gchar *const bad_args[] = { "--profile", "bad name", "--list-saves", NULL };
	static const gchar *const good_args[] = { "--profile", "cli", "--list-saves", NULL };
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	g_autofree gchar *made = NULL;
	gint status;

	/* GLib's isolation points the variables at /dev/null for children;
	 * the child gets this case's own directories */
	g_setenv("XDG_CONFIG_HOME", g_get_user_config_dir(), TRUE);
	g_setenv("XDG_DATA_HOME", g_get_user_data_dir(), TRUE);
	g_setenv("XDG_CACHE_HOME", g_get_user_cache_dir(), TRUE);
	g_setenv("HOME", g_get_home_dir(), TRUE);

	status = lf_ts_run_librefall(g_get_tmp_dir(), bad_args, &out, &err);
	g_assert_cmpint(status, ==, 1);
	g_assert_nonnull(strstr(err, "--profile"));
	g_clear_pointer(&out, g_free);
	g_clear_pointer(&err, g_free);

	status = lf_ts_run_librefall(g_get_tmp_dir(), good_args, &out, &err);
	if (status != 0)
		g_printerr("%s", err);
	g_assert_cmpint(status, ==, 0);
	g_assert_nonnull(strstr(out, "profiles/cli/saves"));
	made = config_path("profiles/cli");
	g_assert_true(g_file_test(made, G_FILE_TEST_IS_DIR));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/profile/names", test_names);
	g_test_add_func("/profile/paths", test_paths);
	g_test_add_func("/profile/active-paths", test_active_paths);
	g_test_add_func("/profile/isolation", test_isolation);
	g_test_add_func("/profile/lifecycle", test_lifecycle);
	g_test_add_func("/profile/switch-request", test_switch_request);
	g_test_add_func("/profile/cli", test_cli);

	return g_test_run();
}

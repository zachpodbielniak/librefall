/*
 * test-config.c - LfConfig schema, YAML loading and generation tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <librefall.h>

static void
test_defaults(void)
{
	g_autoptr(LfConfig) config = NULL;
	gint width;
	gdouble fov;
	gboolean autodetect;
	g_auto(GStrv) search = NULL;

	config = lf_config_new();
	g_object_get(config,
	             "video-width", &width,
	             "video-fov", &fov,
	             "arena2-autodetect", &autodetect,
	             "arena2-search-paths", &search,
	             NULL);

	g_assert_cmpint(width, ==, 1280);
	g_assert_cmpfloat(fov, ==, 65.0);
	g_assert_true(autodetect);
	g_assert_null(search);
	g_assert_null(lf_config_get_arena2_path(config));
	g_assert_cmpstr(lf_config_get_start_location(config), ==, "Daggerfall");
	g_assert_cmpint(lf_config_get_camera_mode(config), ==, LF_CAMERA_MODE_FIRST_PERSON);
	g_assert_cmpstr(lf_config_get_binding(config, "move-forward")[0], ==, "W");
	g_assert_null(lf_config_get_binding(config, "no-such-action"));
}

static void
test_load_yaml(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) search = NULL;
	gint width;
	gboolean fullscreen;
	const gchar *yaml =
		"arena2:\n"
		"  path: ~/games/DAGGER\n"
		"  search-paths: [/mnt/a, /mnt/b]\n"
		"video:\n"
		"  width: 1920\n"
		"  fullscreen: yes\n"
		"camera:\n"
		"  mode: third-person\n"
		"input:\n"
		"  jump: [Space, J]\n"
		"  crouch: LeftControl\n"
		"  automap: ~\n"
		"features:\n"
		"  quick-loot: true\n"
		"  travel-options:\n"
		"    enabled: false\n"
		"    max-speed: 60\n";

	config = lf_config_new();
	g_assert_true(lf_config_load_yaml_data(config, yaml, -1, &error));
	g_assert_no_error(error);

	g_object_get(config,
	             "video-width", &width,
	             "video-fullscreen", &fullscreen,
	             "arena2-search-paths", &search,
	             NULL);
	g_assert_cmpint(width, ==, 1920);
	g_assert_true(fullscreen);
	g_assert_cmpstr(lf_config_get_arena2_path(config), ==, "~/games/DAGGER");
	g_assert_cmpuint(g_strv_length(search), ==, 2);
	g_assert_cmpstr(search[1], ==, "/mnt/b");
	g_assert_cmpint(lf_config_get_camera_mode(config), ==, LF_CAMERA_MODE_THIRD_PERSON);

	/* absent keys keep defaults */
	g_assert_cmpstr(lf_config_get_start_location(config), ==, "Daggerfall");

	g_assert_cmpstr(lf_config_get_binding(config, "jump")[1], ==, "J");
	g_assert_cmpstr(lf_config_get_binding(config, "crouch")[0], ==, "LeftControl");
	g_assert_null(lf_config_get_binding(config, "automap")[0]);
	g_assert_cmpstr(lf_config_get_binding(config, "move-forward")[0], ==, "W");

	g_assert_true(lf_config_feature_is_enabled(config, "quick-loot", FALSE));
	g_assert_false(lf_config_feature_is_enabled(config, "travel-options", TRUE));
	g_assert_true(lf_config_feature_is_enabled(config, "unmentioned", TRUE));
	g_assert_cmpstr(lf_config_get_feature_option(config, "travel-options", "max-speed"), ==, "60");
}

/* a bad value anywhere leaves the whole configuration untouched */
static void
test_load_is_atomic(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	gint width;
	const gchar *yaml =
		"video:\n"
		"  width: 1920\n"
		"camera:\n"
		"  mode: sideways\n";

	config = lf_config_new();
	g_assert_false(lf_config_load_yaml_data(config, yaml, -1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_assert_nonnull(strstr(error->message, "camera.mode"));

	g_object_get(config, "video-width", &width, NULL);
	g_assert_cmpint(width, ==, 1280);
}

static void
test_rejects_bad_values(void)
{
	static const gchar * const bad[] = {
		"video:\n  width: wide\n",
		"video:\n  width: 99999999\n",
		"video:\n  width: 12px\n",
		"video:\n  fov: 500\n",
		"video:\n  fov: nan\n",
		"video:\n  fullscreen: maybe\n",
		"video:\n  width: [1, 2]\n",
		"video:\n  width: { a: 1 }\n",
		"video: 7\n",
		"arena2:\n  search-paths: /single/string\n",
		"input:\n  jump: { key: Space }\n",
		"features:\n  quick-loot: sometimes\n",
		"- just\n- a list\n",
		NULL
	};
	guint i;

	for (i = 0; bad[i] != NULL; i++) {
		g_autoptr(LfConfig) config = NULL;
		g_autoptr(GError) error = NULL;

		config = lf_config_new();
		if (lf_config_load_yaml_data(config, bad[i], -1, &error))
			g_error("accepted invalid configuration:\n%s", bad[i]);
		g_assert_nonnull(error);
	}
}

static void
test_unknown_keys_warn(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	gint width;

	config = lf_config_new();

	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*video.widht*");
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*unknown section 'vidoe'*");
	g_assert_true(lf_config_load_yaml_data(config,
		"video:\n  widht: 10\n  width: 800\nvidoe:\n  width: 1\n", -1, &error));
	g_test_assert_expected_messages();
	g_assert_no_error(error);

	g_object_get(config, "video-width", &width, NULL);
	g_assert_cmpint(width, ==, 800);
}

static void
test_empty_documents(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;

	config = lf_config_new();
	g_assert_true(lf_config_load_yaml_data(config, "", -1, &error));
	g_assert_no_error(error);
	g_assert_true(lf_config_load_yaml_data(config, "# only a comment\n", -1, &error));
	g_assert_no_error(error);
	g_assert_true(lf_config_load_yaml_data(config, "video:\n", -1, &error));
	g_assert_no_error(error);
}

static void
test_set_from_string(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *value = NULL;
	g_auto(GStrv) disabled = NULL;

	config = lf_config_new();

	g_assert_true(lf_config_set_from_string(config, "camera.mode", "third", &error));
	g_assert_cmpint(lf_config_get_camera_mode(config), ==, LF_CAMERA_MODE_THIRD_PERSON);

	g_assert_true(lf_config_set_from_string(config, "world.time-scale", "24.5", &error));
	value = lf_config_get_value_string(config, "world.time-scale");
	g_assert_cmpstr(value, ==, "24.5");

	g_assert_true(lf_config_set_from_string(config, "mods.disabled", "a, b ,c", &error));
	g_object_get(config, "mods-disabled", &disabled, NULL);
	g_assert_cmpuint(g_strv_length(disabled), ==, 3);
	g_assert_cmpstr(disabled[1], ==, "b");

	g_assert_true(lf_config_set_from_string(config, "arena2.path", "/x", &error));
	g_assert_true(lf_config_set_from_string(config, "arena2.path", "null", &error));
	g_assert_null(lf_config_get_arena2_path(config));

	g_assert_false(lf_config_set_from_string(config, "video.nope", "1", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_false(lf_config_set_from_string(config, "nodot", "1", &error));
	g_clear_error(&error);
	g_assert_false(lf_config_set_from_string(config, "video.width", "1", &error));
	g_clear_error(&error);
	g_assert_null(lf_config_get_value_string(config, "nope.nope"));

	/* features.ID switches a feature (M16: --set features.online=true) */
	g_assert_false(lf_config_feature_is_enabled(config, "online", FALSE));
	g_assert_true(lf_config_set_from_string(config, "features.online", "true", &error));
	g_assert_no_error(error);
	g_assert_true(lf_config_feature_is_enabled(config, "online", FALSE));
	g_assert_true(lf_config_set_from_string(config, "features.online.enabled", "off", &error));
	g_assert_false(lf_config_feature_is_enabled(config, "online", TRUE));
	g_assert_false(lf_config_set_from_string(config, "features.online", "maybe", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_false(lf_config_set_from_string(config, "features.", "true", &error));
	g_clear_error(&error);
	g_assert_false(lf_config_set_from_string(config, "features.a.b", "true", &error));
	g_clear_error(&error);
}

/* notify fires only on real changes */
static void
count_notify(
	GObject    *object,
	GParamSpec *pspec,
	gpointer    user_data
){
	(void)object;
	(void)pspec;
	(*(guint *)user_data)++;
}

static void
test_notify(void)
{
	g_autoptr(LfConfig) config = NULL;
	guint count;

	config = lf_config_new();
	count = 0;
	g_signal_connect(config, "notify::video-width", G_CALLBACK(count_notify), &count);

	g_object_set(config, "video-width", 1280, NULL);
	g_assert_cmpuint(count, ==, 0);
	g_object_set(config, "video-width", 1600, NULL);
	g_assert_cmpuint(count, ==, 1);
}

/* generated YAML is accepted and reproduces the same values */
static void
test_yaml_round_trip(void)
{
	g_autoptr(LfConfig) original = NULL;
	g_autoptr(LfConfig) reloaded = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	const gchar *keys[] = { "Q", "Tab", NULL };

	original = lf_config_new();
	lf_config_set_arena2_path(original, "/games/with \"quotes\"\\here");
	lf_config_set_camera_mode(original, LF_CAMERA_MODE_FREE);
	g_object_set(original, "video-fov", 72.25, NULL);
	lf_config_set_binding(original, "custom-action", keys);
	lf_config_set_feature_enabled(original, "quick-loot", TRUE);
	g_assert_true(lf_config_set_from_string(original, "mods.search-paths", "/a,/b", &error));

	first = lf_config_to_yaml(original);
	reloaded = lf_config_new();
	g_assert_true(lf_config_load_yaml_data(reloaded, first, -1, &error));
	g_assert_no_error(error);

	second = lf_config_to_yaml(reloaded);
	g_assert_cmpstr(first, ==, second);
	g_assert_cmpstr(lf_config_get_arena2_path(reloaded), ==, "/games/with \"quotes\"\\here");
}

/* data/default-config.yaml must match what the schema generates */
static void
test_shipped_yaml_matches_schema(void)
{
	g_autoptr(LfConfig) defaults = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *shipped = NULL;
	g_autofree gchar *generated = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "data", "default-config.yaml", NULL);
	g_assert_true(g_file_get_contents(path, &shipped, NULL, &error));
	g_assert_no_error(error);

	defaults = lf_config_new();
	generated = lf_config_to_yaml(defaults);
	if (g_strcmp0(shipped, generated) != 0)
		g_error("data/default-config.yaml is stale; run `make regen`");
}

static void
test_copy_assign(void)
{
	g_autoptr(LfConfig) a = NULL;
	g_autoptr(LfConfig) b = NULL;
	g_autofree gchar *ya = NULL;
	g_autofree gchar *yb = NULL;
	const gchar *keys[] = { "K", NULL };

	a = lf_config_new();
	g_object_set(a, "video-height", 1080, NULL);
	lf_config_set_binding(a, "kick", keys);
	lf_config_set_feature_enabled(a, "portal-stone", FALSE);

	b = lf_config_copy(a);
	ya = lf_config_to_yaml(a);
	yb = lf_config_to_yaml(b);
	g_assert_cmpstr(ya, ==, yb);

	/* the copy is independent */
	lf_config_set_binding(a, "kick", NULL);
	g_assert_nonnull(lf_config_get_binding(b, "kick"));

	/* assigning restores everything, including tables */
	lf_config_assign(a, b);
	g_assert_cmpstr(lf_config_get_binding(a, "kick")[0], ==, "K");
	g_assert_false(lf_config_feature_is_enabled(a, "portal-stone", TRUE));
}

static void
test_reference_and_keys(void)
{
	g_autofree gchar *org = NULL;
	g_auto(GStrv) keys = NULL;

	keys = lf_config_list_keys();
	g_assert_true(g_strv_contains((const gchar * const *)keys, "camera.mode"));
	g_assert_true(g_strv_contains((const gchar * const *)keys, "arena2.search-paths"));

	org = lf_config_to_org_reference();
	g_assert_nonnull(strstr(org, "| =camera.mode= | enum | =first-person= |"));
	g_assert_nonnull(strstr(org, "free, first-person, third-person"));
}

static void
test_default_c_source(void)
{
	const gchar *source;

	source = lf_config_get_default_c_source();
	g_assert_nonnull(strstr(source, "lf_config_init"));
	g_assert_nonnull(strstr(source, "#include <librefall/librefall.h>"));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/config/defaults", test_defaults);
	g_test_add_func("/config/load-yaml", test_load_yaml);
	g_test_add_func("/config/load-is-atomic", test_load_is_atomic);
	g_test_add_func("/config/rejects-bad-values", test_rejects_bad_values);
	g_test_add_func("/config/unknown-keys-warn", test_unknown_keys_warn);
	g_test_add_func("/config/empty-documents", test_empty_documents);
	g_test_add_func("/config/set-from-string", test_set_from_string);
	g_test_add_func("/config/notify", test_notify);
	g_test_add_func("/config/yaml-round-trip", test_yaml_round_trip);
	g_test_add_func("/config/shipped-yaml-matches-schema", test_shipped_yaml_matches_schema);
	g_test_add_func("/config/copy-assign", test_copy_assign);
	g_test_add_func("/config/reference-and-keys", test_reference_and_keys);
	g_test_add_func("/config/default-c-source", test_default_c_source);

	return g_test_run();
}

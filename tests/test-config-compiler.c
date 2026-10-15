/*
 * test-config-compiler.c - C configuration compile/load/rollback tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * These tests run gcc through crispy.  Directories are isolated by
 * G_TEST_OPTION_ISOLATE_DIRS so the compile cache lives in a temporary
 * XDG cache directory.
 */

#include <librefall.h>

static gchar *
write_source(
	const gchar *name,
	const gchar *contents
){
	g_autoptr(GError) error = NULL;
	gchar *path;

	/* the isolated XDG directories are not created in advance */
	g_assert_cmpint(g_mkdir_with_parents(g_get_user_config_dir(), 0700), ==, 0);
	path = g_build_filename(g_get_user_config_dir(), name, NULL);
	g_assert_true(g_file_set_contents(path, contents, -1, &error));
	g_assert_no_error(error);
	return path;
}

static const gchar good_config[] =
	"#include <librefall/librefall.h>\n"
	"static gboolean on_start(LfHookEvent *e, gpointer d)\n"
	"{ (void)e; (*(gint *)d)++; return FALSE; }\n"
	"static gint calls = 0;\n"
	"G_MODULE_EXPORT gint *lf_test_calls(void) { return &calls; }\n"
	"G_MODULE_EXPORT gboolean\n"
	"lf_config_init(LfConfig *config, LfHookBus *hooks)\n"
	"{\n"
	"\tlf_config_set_camera_mode(config, LF_CAMERA_MODE_THIRD_PERSON);\n"
	"\tg_object_set(config, \"video-width\", 1024, NULL);\n"
	"\tlf_hook_bus_connect(hooks, LF_HOOK_STARTUP, on_start, &calls, NULL, 0);\n"
	"\treturn TRUE;\n"
	"}\n";

static const gchar rejecting_config[] =
	"#include <librefall/librefall.h>\n"
	"static gboolean on_start(LfHookEvent *e, gpointer d)\n"
	"{ (void)e; (void)d; return FALSE; }\n"
	"G_MODULE_EXPORT gboolean\n"
	"lf_config_init(LfConfig *config, LfHookBus *hooks)\n"
	"{\n"
	"\tg_object_set(config, \"video-width\", 640, NULL);\n"
	"\tlf_config_set_feature_enabled(config, \"half-applied\", TRUE);\n"
	"\tlf_hook_bus_connect(hooks, LF_HOOK_STARTUP, on_start, NULL, NULL, 0);\n"
	"\treturn FALSE;\n"
	"}\n";

static const gchar no_entry_config[] =
	"#include <librefall/librefall.h>\n"
	"G_MODULE_EXPORT gint lf_something_else(void) { return 1; }\n";

static const gchar broken_config[] =
	"#include <librefall/librefall.h>\n"
	"G_MODULE_EXPORT gboolean lf_config_init(LfConfig *c, LfHookBus *h)\n"
	"{ this is not C; }\n";

static void
test_compile_and_load(void)
{
	g_autoptr(LfConfigCompiler) compiler = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) bus = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *source = NULL;
	g_autofree gchar *so_path = NULL;
	g_autofree gchar *cached = NULL;
	gint width;

	compiler = lf_config_compiler_new(&error);
	g_assert_no_error(error);

	source = write_source("good.c", good_config);
	so_path = lf_config_compiler_compile(compiler, source, FALSE, &error);
	g_assert_no_error(error);
	g_assert_true(g_file_test(so_path, G_FILE_TEST_IS_REGULAR));
	g_assert_true(g_str_has_prefix(so_path, g_get_user_cache_dir()));

	/* an unchanged source hits the cache and yields the same object */
	cached = lf_config_compiler_compile(compiler, source, FALSE, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(cached, ==, so_path);

	config = lf_config_new();
	bus = lf_hook_bus_new();
	g_assert_true(lf_config_compiler_load(compiler, so_path, config, bus, &error));
	g_assert_no_error(error);

	g_assert_cmpint(lf_config_get_camera_mode(config), ==, LF_CAMERA_MODE_THIRD_PERSON);
	g_object_get(config, "video-width", &width, NULL);
	g_assert_cmpint(width, ==, 1024);
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_STARTUP), ==, 1);

	/* the config's handler is tagged with the c-config owner */
	g_assert_cmpuint(lf_hook_bus_disconnect_owner(bus, LF_CONFIG_OWNER), ==, 1);
}

static void
test_rejecting_config_rolls_back(void)
{
	g_autoptr(LfConfigCompiler) compiler = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) bus = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *source = NULL;
	g_autofree gchar *so_path = NULL;
	gint width;

	compiler = lf_config_compiler_new(&error);
	g_assert_no_error(error);

	source = write_source("reject.c", rejecting_config);
	so_path = lf_config_compiler_compile(compiler, source, FALSE, &error);
	g_assert_no_error(error);

	config = lf_config_new();
	g_object_set(config, "video-width", 1600, NULL);
	bus = lf_hook_bus_new();

	g_assert_false(lf_config_compiler_load(compiler, so_path, config, bus, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);

	g_object_get(config, "video-width", &width, NULL);
	g_assert_cmpint(width, ==, 1600);
	g_assert_true(lf_config_feature_is_enabled(config, "half-applied", TRUE));
	g_assert_cmpuint(lf_hook_bus_get_handler_count(bus, LF_HOOK_STARTUP), ==, 0);
}

static void
test_missing_entry_point(void)
{
	g_autoptr(LfConfigCompiler) compiler = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) bus = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *source = NULL;
	g_autofree gchar *so_path = NULL;

	compiler = lf_config_compiler_new(&error);
	g_assert_no_error(error);

	source = write_source("noentry.c", no_entry_config);
	so_path = lf_config_compiler_compile(compiler, source, FALSE, &error);
	g_assert_no_error(error);

	config = lf_config_new();
	bus = lf_hook_bus_new();
	g_assert_false(lf_config_compiler_load(compiler, so_path, config, bus, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_compile_error(void)
{
	g_autoptr(LfConfigCompiler) compiler = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *source = NULL;
	g_autofree gchar *so_path = NULL;

	compiler = lf_config_compiler_new(&error);
	g_assert_no_error(error);

	source = write_source("broken.c", broken_config);
	so_path = lf_config_compiler_compile(compiler, source, FALSE, &error);
	g_assert_null(so_path);
	g_assert_error(error, LF_ERROR, LF_ERROR_COMPILE);
	g_assert_nonnull(strstr(error->message, "broken.c"));
}

/* the shipped template must compile and apply cleanly */
static void
test_shipped_templates_compile(void)
{
	static const gchar * const templates[] = {
		"default-config.c", "example-config.c", NULL
	};
	g_autoptr(LfConfigCompiler) compiler = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	compiler = lf_config_compiler_new(&error);
	g_assert_no_error(error);

	for (i = 0; templates[i] != NULL; i++) {
		g_autoptr(LfConfig) config = NULL;
		g_autoptr(LfHookBus) bus = NULL;
		g_autofree gchar *source = NULL;
		g_autofree gchar *so_path = NULL;

		source = g_build_filename(LF_DEV_PROJECT_DIR, "data", templates[i], NULL);
		so_path = lf_config_compiler_compile(compiler, source, FALSE, &error);
		g_assert_no_error(error);

		config = lf_config_new();
		bus = lf_hook_bus_new();
		g_assert_true(lf_config_compiler_load(compiler, so_path, config, bus, &error));
		g_assert_no_error(error);
	}
}

static void
test_find_source(void)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *expected = NULL;
	g_autofree gchar *found = NULL;
	g_autofree gchar *explicit_found = NULL;

	/* explicit path wins, and a missing explicit path is not replaced */
	g_assert_null(lf_config_compiler_find_source("/definitely/missing.c"));

	dir = g_build_filename(g_get_user_config_dir(), "librefall", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	expected = g_build_filename(dir, "config.c", NULL);
	g_assert_true(g_file_set_contents(expected, "/* empty */\n", -1, NULL));

	found = lf_config_compiler_find_source(NULL);
	g_assert_cmpstr(found, ==, expected);

	explicit_found = lf_config_compiler_find_source(expected);
	g_assert_cmpstr(explicit_found, ==, expected);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/config-compiler/compile-and-load", test_compile_and_load);
	g_test_add_func("/config-compiler/rejecting-config-rolls-back", test_rejecting_config_rolls_back);
	g_test_add_func("/config-compiler/missing-entry-point", test_missing_entry_point);
	g_test_add_func("/config-compiler/compile-error", test_compile_error);
	g_test_add_func("/config-compiler/shipped-templates-compile", test_shipped_templates_compile);
	g_test_add_func("/config-compiler/find-source", test_find_source);

	return g_test_run();
}

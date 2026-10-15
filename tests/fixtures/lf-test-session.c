/*
 * lf-test-session.c - a synthetic world ready for an LfSession
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <librefall.h>
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-data.h"

/*
 * add_winter_textures:
 * A new game starts on the 4th of Morning Star, in winter, and the
 * exterior then asks for the winter sets of the woodland climate:
 * ground TEXTURE.303 and nature TEXTURE.505 (base + 1).  They are
 * copies of the summer archives lf_tl_make_overworld() wrote.
 */
static void
add_winter_textures(const gchar *arena2)
{
	static const gchar *pairs[][2] = {
		{ "TEXTURE.302", "TEXTURE.303" },
		{ "TEXTURE.504", "TEXTURE.505" },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(pairs); i++) {
		g_autofree gchar *from = NULL;
		g_autofree gchar *to = NULL;
		g_autofree gchar *contents = NULL;
		gsize length;

		from = g_build_filename(arena2, pairs[i][0], NULL);
		to = g_build_filename(arena2, pairs[i][1], NULL);
		g_assert_true(g_file_get_contents(from, &contents, &length, NULL));
		g_assert_true(g_file_set_contents(to, contents, (gssize)length, NULL));
	}
}

void
lf_ts_world_setup(LfTsWorld *world)
{
	g_return_if_fail(world != NULL);

	world->root = g_dir_make_tmp("lf-session-XXXXXX", NULL);
	g_assert_nonnull(world->root);
	world->arena2 = lf_tl_make_overworld(world->root);
	add_winter_textures(world->arena2);

	world->config = lf_config_new();
	g_object_set(world->config,
	             "world-view-distance", 1,
	             "start-cell-x", LF_TS_DUNGEON_X,
	             "start-cell-y", LF_TS_DUNGEON_Y,
	             NULL);
	world->hooks = lf_hook_bus_new();
	world->vfs = lf_vfs_new(world->arena2);
}

void
lf_ts_world_teardown(LfTsWorld *world)
{
	g_return_if_fail(world != NULL);

	g_clear_object(&world->vfs);
	g_clear_object(&world->hooks);
	g_clear_object(&world->config);
	if (world->root != NULL)
		lf_td_rm_rf(world->root);
	g_clear_pointer(&world->arena2, g_free);
	g_clear_pointer(&world->root, g_free);
}

LfSession *
lf_ts_world_new_session(LfTsWorld *world)
{
	g_autoptr(GError) error = NULL;
	LfSession *session;

	session = lf_session_new(world->config, world->hooks, world->vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	return session;
}

/* build/<type>/librefall, from this test's build/<type>/tests/<name> */
static gchar *
binary_path(void)
{
	g_autofree gchar *self = NULL;
	g_autofree gchar *tests_dir = NULL;
	g_autofree gchar *out_dir = NULL;
	g_autoptr(GError) error = NULL;

	self = g_file_read_link("/proc/self/exe", &error);
	g_assert_no_error(error);
	tests_dir = g_path_get_dirname(self);
	out_dir = g_path_get_dirname(tests_dir);
	return g_build_filename(out_dir, "librefall", NULL);
}

gint
lf_ts_run_librefall(
	const gchar          *arena2,
	const gchar * const  *args,
	gchar               **out_stdout,
	gchar               **out_stderr
){
	g_autofree gchar *binary = NULL;
	g_auto(GStrv) envp = NULL;
	g_autoptr(GPtrArray) argv = NULL;
	g_autoptr(GError) error = NULL;
	gint wait_status;
	guint i;

	binary = binary_path();
	if (!g_file_test(binary, G_FILE_TEST_IS_EXECUTABLE))
		g_error("%s not built; run `make bin tests`", binary);

	argv = g_ptr_array_new();
	g_ptr_array_add(argv, binary);
	g_ptr_array_add(argv, (gpointer)"--no-c-config");
	g_ptr_array_add(argv, (gpointer)"--no-yaml-config");
	g_ptr_array_add(argv, (gpointer)"--no-mods");
	for (i = 0; args[i] != NULL; i++)
		g_ptr_array_add(argv, (gpointer)args[i]);
	g_ptr_array_add(argv, NULL);

	/* the isolated HOME/XDG dirs of the test are inherited */
	envp = g_get_environ();
	envp = g_environ_setenv(envp, LF_INSTALL_ENV, arena2, TRUE);
	envp = g_environ_setenv(envp, LF_INSTALL_NO_AUTODETECT_ENV, "1", TRUE);

	g_assert_true(g_spawn_sync(NULL, (gchar **)argv->pdata, envp, G_SPAWN_DEFAULT,
	                           NULL, NULL, out_stdout, out_stderr, &wait_status, &error));
	g_assert_no_error(error);

	if (g_spawn_check_wait_status(wait_status, &error))
		return 0;
	if (g_error_matches(error, G_SPAWN_EXIT_ERROR, error->code))
		return error->code;
	return -1;
}

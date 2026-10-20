/*
 * test-clean-owned-deps.c - make clean-all's walk of maintained submodules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * packaging/clean-owned-deps.sh is what `make clean-all` runs after it
 * removes librefall's build directory.  A fixture tree checks the remote
 * filter: maintained hosts are cleaned, third-party remotes are not, and
 * a maintained project that sits only under a third-party one is not
 * entered.  When this checkout has deps/libregnum/.gitmodules, the same
 * script's --print on the real tree must name the maintained submodules
 * and must not name raylib, Steamworks, manifold or solvespace.
 */

#include <librefall.h>

#include <string.h>

/* TRUE when @dir/cleaned exists (a fixture Makefile's clean target) */
static gboolean
has_stamp(const gchar *dir)
{
	g_autofree gchar *path = NULL;

	path = g_build_filename(dir, "cleaned", NULL);
	return g_file_test(path, G_FILE_TEST_EXISTS);
}

/* writes @path, creating parents.  @text is the whole file. */
static void
write_file(
	const gchar *path,
	const gchar *text
){
	g_autofree gchar *dir = NULL;
	g_autoptr(GError) error = NULL;

	dir = g_path_get_dirname(path);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0755), ==, 0);
	g_assert_true(g_file_set_contents(path, text, -1, &error));
	g_assert_no_error(error);
}

/* writes @dir/.gitmodules */
static void
write_modules(
	const gchar *dir,
	const gchar *text
){
	g_autofree gchar *path = NULL;

	path = g_build_filename(dir, ".gitmodules", NULL);
	write_file(path, text);
}

/* a Makefile whose `clean` touches @stamp inside its directory */
static void
write_clean_makefile(
	const gchar *dir,
	const gchar *stamp
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;

	path = g_build_filename(dir, "Makefile", NULL);
	text = g_strdup_printf("clean:\n\ttouch %s\n", stamp);
	write_file(path, text);
}

/*
 * The fixture's remotes.  ours nests a maintained project and a raylib.
 * theirs is third-party and nests a maintained project the walk must not
 * enter.  listed-only is maintained and has no checkout.
 */
static const gchar FIXTURE_MODULES[] =
	"[submodule \"deps/ours\"]\n"
	"	path = deps/ours\n"
	"	url = git@gitlab.com:copyleft-games/ours.git\n"
	"[submodule \"deps/theirs\"]\n"
	"	path = deps/theirs\n"
	"	url = https://github.com/raysan5/raylib\n"
	"[submodule \"deps/leaf\"]\n"
	"	path = deps/leaf\n"
	"	url = https://git.podbielniak.com/zachpodbielniak/leaf.git\n"
	"[submodule \"deps/zach\"]\n"
	"	path = deps/zach\n"
	"	url = https://gitlab.com/zachpodbielniak/leaf.git\n"
	"[submodule \"deps/ssh-plain\"]\n"
	"	path = deps/ssh-plain\n"
	"	url = ssh://git@git-ssh.podbielniak.com:2222/zachpodbielniak/plain.git\n"
	"[submodule \"deps/gitlab-other\"]\n"
	"	path = deps/gitlab-other\n"
	"	url = git@gitlab.com:other/copyleft-games.git\n"
	"[submodule \"deps/listed-only\"]\n"
	"	path = deps/listed-only\n"
	"	url = git@git-ssh.podbielniak.com:zachpodbielniak/listed.git\n";

static const gchar OURS_MODULES[] =
	"[submodule \"deps/nested\"]\n"
	"	path = deps/nested\n"
	"	url = git@git-ssh.podbielniak.com:zachpodbielniak/nested.git\n"
	"[submodule \"deps/raylib\"]\n"
	"	path = deps/raylib\n"
	"	url = https://github.com/raysan5/raylib.git\n";

static const gchar THEIRS_MODULES[] =
	"[submodule \"deps/hidden-ours\"]\n"
	"	path = deps/hidden-ours\n"
	"	url = https://git.podbielniak.com/zachpodbielniak/hidden.git\n";

/* runs the script.  @root may be NULL (the source tree).  stdout on success. */
static gchar *
run_script(
	const gchar *root,
	gboolean     print_only,
	gint        *status
){
	g_autoptr(GPtrArray) argv = NULL;
	g_autofree gchar *script = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *err = NULL;
	gchar *out = NULL;

	script = g_build_filename(LF_DEV_PROJECT_DIR, "packaging", "clean-owned-deps.sh", NULL);
	argv = g_ptr_array_new();
	g_ptr_array_add(argv, (gpointer)"bash");
	g_ptr_array_add(argv, script);
	if (print_only)
		g_ptr_array_add(argv, (gpointer)"--print");
	if (root != NULL) {
		g_ptr_array_add(argv, (gpointer)"--root");
		g_ptr_array_add(argv, (gpointer)root);
	}
	g_ptr_array_add(argv, NULL);
	g_assert_true(g_spawn_sync(NULL, (gchar **)argv->pdata, NULL, G_SPAWN_SEARCH_PATH,
	                           NULL, NULL, &out, &err, status, &error));
	g_assert_no_error(error);
	if (!g_spawn_check_wait_status(*status, &error))
		g_error("%s\n%s", error->message, err != NULL ? err : "");
	return out;
}

/* TRUE when some line of @text has a path component equal to @name.
 * A substring check is wrong here: "graylib" contains "raylib". */
static gboolean
has_component(
	const gchar *text,
	const gchar *name
){
	g_auto(GStrv) lines = NULL;
	guint i;

	lines = g_strsplit(text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++) {
		g_auto(GStrv) parts = NULL;
		guint p;

		if (lines[i][0] == '\0')
			continue;
		parts = g_strsplit(lines[i], "/", -1);
		for (p = 0; parts[p] != NULL; p++) {
			if (g_strcmp0(parts[p], name) == 0)
				return TRUE;
		}
	}
	return FALSE;
}

/* TRUE when @text has a line equal to @line */
static gboolean
has_line(
	const gchar *text,
	const gchar *line
){
	g_auto(GStrv) lines = NULL;
	guint i;

	lines = g_strsplit(text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++) {
		if (g_strcmp0(lines[i], line) == 0)
			return TRUE;
	}
	return FALSE;
}

static void
test_fixture(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *ours = NULL;
	g_autofree gchar *nested = NULL;
	g_autofree gchar *raylib = NULL;
	g_autofree gchar *theirs = NULL;
	g_autofree gchar *hidden = NULL;
	g_autofree gchar *leaf = NULL;
	g_autofree gchar *zach = NULL;
	g_autofree gchar *ssh_plain = NULL;
	g_autofree gchar *printed = NULL;
	g_autofree gchar *cleaned = NULL;
	gint status = -1;
	static const gchar * const kept[] = {
		"deps/ours",
		"deps/ours/deps/nested",
		"deps/leaf",
		"deps/zach",
		"deps/ssh-plain",
		"deps/listed-only",
		NULL
	};
	static const gchar * const dropped[] = {
		"deps/theirs",
		"deps/ours/deps/raylib",
		"deps/theirs/deps/hidden-ours",
		"deps/gitlab-other",
		NULL
	};
	guint i;

	root = g_dir_make_tmp("lf-clean-owned-XXXXXX", NULL);
	g_assert_nonnull(root);
	write_modules(root, FIXTURE_MODULES);

	ours = g_build_filename(root, "deps", "ours", NULL);
	nested = g_build_filename(ours, "deps", "nested", NULL);
	raylib = g_build_filename(ours, "deps", "raylib", NULL);
	theirs = g_build_filename(root, "deps", "theirs", NULL);
	hidden = g_build_filename(theirs, "deps", "hidden-ours", NULL);
	leaf = g_build_filename(root, "deps", "leaf", NULL);
	zach = g_build_filename(root, "deps", "zach", NULL);
	ssh_plain = g_build_filename(root, "deps", "ssh-plain", NULL);

	write_modules(ours, OURS_MODULES);
	write_modules(theirs, THEIRS_MODULES);
	write_clean_makefile(ours, "cleaned");
	write_clean_makefile(nested, "cleaned");
	write_clean_makefile(raylib, "cleaned");
	write_clean_makefile(theirs, "cleaned");
	write_clean_makefile(hidden, "cleaned");
	write_clean_makefile(leaf, "cleaned");
	write_clean_makefile(zach, "cleaned");
	write_clean_makefile(ssh_plain, "cleaned");

	printed = run_script(root, TRUE, &status);
	for (i = 0; kept[i] != NULL; i++)
		g_assert_true(has_line(printed, kept[i]));
	for (i = 0; dropped[i] != NULL; i++)
		g_assert_false(has_line(printed, dropped[i]));

	cleaned = run_script(root, FALSE, &status);
	g_assert_true(has_stamp(ours));
	g_assert_true(has_stamp(nested));
	g_assert_true(has_stamp(leaf));
	g_assert_true(has_stamp(zach));
	g_assert_true(has_stamp(ssh_plain));
	g_assert_false(has_stamp(raylib));
	g_assert_false(has_stamp(theirs));
	g_assert_false(has_stamp(hidden));
	g_assert_nonnull(strstr(cleaned, "CLEAN   deps/ours"));
	g_assert_null(strstr(cleaned, "raylib"));
}

/* the checkout's own .gitmodules, when libregnum is present */
static void
test_real_tree(void)
{
	g_autofree gchar *modules = NULL;
	g_autofree gchar *printed = NULL;
	gint status = -1;
	static const gchar * const kept[] = {
		"deps/libregnum",
		"deps/mcp-glib",
		"deps/libregnum/deps/graylib",
		"deps/libregnum/deps/yaml-glib",
		"deps/libregnum/deps/mcp-glib",
		"deps/libregnum/deps/crispy",
		"deps/libregnum/deps/cad-glib",
		NULL
	};
	static const gchar * const forbidden[] = {
		"raylib", "raudio", "raygui", "rpng", "rres",
		"steamworks_sdk", "manifold", "solvespace",
		NULL
	};
	guint i;

	modules = g_build_filename(LF_DEV_PROJECT_DIR, "deps", "libregnum", ".gitmodules", NULL);
	if (!g_file_test(modules, G_FILE_TEST_EXISTS)) {
		g_test_skip("deps/libregnum is not checked out");
		return;
	}
	printed = run_script(NULL, TRUE, &status);
	for (i = 0; kept[i] != NULL; i++)
		g_assert_true(has_line(printed, kept[i]));
	for (i = 0; forbidden[i] != NULL; i++)
		g_assert_false(has_component(printed, forbidden[i]));
}

/* clean-all in the makefile is this script, not only a local rm */
static void
test_recipe_wired(void)
{
	g_autofree gchar *rules = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *help_path = NULL;
	g_autofree gchar *help = NULL;

	rules = g_build_filename(LF_DEV_PROJECT_DIR, "rules.mk", NULL);
	g_assert_true(g_file_get_contents(rules, &text, NULL, NULL));
	g_assert_nonnull(strstr(text, "packaging/clean-owned-deps.sh"));
	help_path = g_build_filename(LF_DEV_PROJECT_DIR, "Makefile", NULL);
	g_assert_true(g_file_get_contents(help_path, &help, NULL, NULL));
	g_assert_nonnull(strstr(help, "make clean in maintained submodules"));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/clean-owned-deps/fixture", test_fixture);
	g_test_add_func("/clean-owned-deps/real-tree", test_real_tree);
	g_test_add_func("/clean-owned-deps/recipe", test_recipe_wired);
	return g_test_run();
}

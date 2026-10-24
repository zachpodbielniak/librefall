/*
 * test-packaging.c - tooling lane: the package map and its generated tables
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * packaging/deps.yaml is the one list of packages; README.org and
 * docs/building.org carry a table generated from it (make regen-deps).
 * These tests fail when a table drifts from the file, when a group lacks
 * a distribution or a valid kind, and check install-deps.sh's printing
 * modes (which never install anything).  They also keep the test
 * targets honest about the programs those suites spawn.  They read the
 * source tree only
 * (LF_DEV_PROJECT_DIR) and run the script with bash.
 */

#include <librefall.h>

#include <string.h>

/* runs packaging/install-deps.sh with @args; its stdout, NULL on failure */
static gchar *
run_install_deps(
	const gchar * const *args,
	gint                *out_status
){
	g_autoptr(GPtrArray) argv = NULL;
	g_autofree gchar *script = NULL;
	g_autoptr(GError) error = NULL;
	gchar *out = NULL;
	gint status = -1;
	guint i;

	script = g_build_filename(LF_DEV_PROJECT_DIR, "packaging", "install-deps.sh", NULL);
	argv = g_ptr_array_new();
	g_ptr_array_add(argv, (gpointer)"bash");
	g_ptr_array_add(argv, script);
	for (i = 0; args[i] != NULL; i++)
		g_ptr_array_add(argv, (gpointer)args[i]);
	g_ptr_array_add(argv, NULL);
	g_assert_true(g_spawn_sync(LF_DEV_PROJECT_DIR, (gchar **)argv->pdata, NULL,
	                           G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL,
	                           NULL, NULL, &out, NULL, &status, &error));
	g_assert_no_error(error);
	*out_status = status;
	return out;
}

/* the lines between "# BEGIN deps.yaml" and "# END deps.yaml" of @file */
static gchar *
generated_block(const gchar *file)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	const gchar *begin;
	const gchar *end;

	path = g_build_filename(LF_DEV_PROJECT_DIR, file, NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
	begin = strstr(text, "\n# BEGIN deps.yaml");
	g_assert_nonnull(begin);
	begin = strchr(begin + 1, '\n');
	g_assert_nonnull(begin);
	begin++;
	end = strstr(begin, "# END deps.yaml");
	g_assert_nonnull(end);
	return g_strndup(begin, (gsize)(end - begin));
}

static void
test_tables_match(void)
{
	static const gchar * const files[] = { "README.org", "docs/building.org", NULL };
	const gchar *args[] = { "--org", NULL };
	g_autofree gchar *org = NULL;
	gint status;
	guint i;

	org = run_install_deps(args, &status);
	g_assert_true(g_spawn_check_wait_status(status, NULL));
	g_assert_true(g_str_has_prefix(org, "| Purpose | Kind | Fedora | Arch | Ubuntu / Debian |\n"));
	for (i = 0; files[i] != NULL; i++) {
		g_autofree gchar *block = generated_block(files[i]);

		if (g_strcmp0(block, org) != 0)
			g_test_message("%s is stale: run make regen-deps", files[i]);
		g_assert_cmpstr(block, ==, org);
	}
}

/* every group names a purpose, a valid kind and all three distributions */
static void
test_groups_complete(void)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_auto(GStrv) lines = NULL;
	g_autoptr(GHashTable) keys = NULL;
	gchar *group = NULL;
	guint groups = 0;
	guint i;
	static const gchar * const required[] = { "purpose", "kind", "fedora", "arch", "ubuntu", NULL };
	static const gchar * const kinds[] = { "required", "recommended", "optional", "dev", NULL };

	path = g_build_filename(LF_DEV_PROJECT_DIR, "packaging", "deps.yaml", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
	lines = g_strsplit(text, "\n", -1);
	keys = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);

	for (i = 0; ; i++) {
		const gchar *line = lines[i];
		gboolean group_start = line != NULL && g_str_has_prefix(line, "  ") && line[2] != ' ' &&
		                       line[2] != '#' && g_str_has_suffix(line, ":");

		/* close the previous group at a new one or the end */
		if ((line == NULL || group_start) && group != NULL) {
			guint k;

			for (k = 0; required[k] != NULL; k++) {
				if (!g_hash_table_contains(keys, required[k]))
					g_test_message("group %s lacks %s", group, required[k]);
				g_assert_true(g_hash_table_contains(keys, required[k]));
			}
			g_assert_true(g_strv_contains(kinds, (const gchar *)g_hash_table_lookup(keys, "kind")));
			g_hash_table_remove_all(keys);
			g_clear_pointer(&group, g_free);
			groups++;
		}
		if (line == NULL)
			break;
		if (group_start) {
			group = g_strndup(line + 2, strlen(line) - 3);
			continue;
		}
		if (group != NULL && g_str_has_prefix(line, "    ") && strchr(line, ':') != NULL) {
			g_autofree gchar *key = g_strndup(line + 4, (gsize)(strchr(line, ':') - (line + 4)));
			g_autofree gchar *value = g_strstrip(g_strdup(strchr(line, ':') + 1));

			if (value[0] == '"' && strlen(value) >= 2) {
				gchar *unquoted = g_strndup(value + 1, strlen(value) - 2);

				g_free(value);
				value = unquoted;
			}
			g_hash_table_replace(keys, g_steal_pointer(&key), g_steal_pointer(&value));
		}
	}
	g_assert_cmpuint(groups, >=, 10);
}

static void
test_install_deps_modes(void)
{
	const gchar *fedora[] = { "--print", "--distro", "fedora", NULL };
	const gchar *ubuntu_minimal[] = { "--print", "--distro", "ubuntu", "--minimal", NULL };
	const gchar *arch_groups[] = { "--print", "--distro", "arch", "--groups", "toolchain,scripting-lua", NULL };
	const gchar *bad_group[] = { "--print", "--distro", "fedora", "--groups", "nope", NULL };
	const gchar *bad_distro[] = { "--print", "--distro", "beos", NULL };
	const gchar *help[] = { "--help", NULL };
	const gchar *license[] = { "--license", NULL };
	g_autofree gchar *out = NULL;
	gint status;

	/* everything but dev, deduplicated, one line */
	out = run_install_deps(fedora, &status);
	g_assert_true(g_spawn_check_wait_status(status, NULL));
	g_assert_nonnull(strstr(out, "gcc "));
	g_assert_nonnull(strstr(out, "glib2-devel"));
	g_assert_nonnull(strstr(out, "luajit-devel"));
	g_assert_null(strstr(out, "mutter"));
	g_assert_true(strchr(out, '\n') == strrchr(out, '\n'));
	g_clear_pointer(&out, g_free);

	/* required only, with Ubuntu's names */
	out = run_install_deps(ubuntu_minimal, &status);
	g_assert_true(g_spawn_check_wait_status(status, NULL));
	g_assert_nonnull(strstr(out, "libglib2.0-dev"));
	g_assert_null(strstr(out, "libluajit"));
	g_assert_null(strstr(out, "glib2-devel"));
	g_clear_pointer(&out, g_free);

	/* exactly the named groups */
	out = run_install_deps(arch_groups, &status);
	g_assert_true(g_spawn_check_wait_status(status, NULL));
	g_assert_cmpstr(out, ==, "gcc make pkgconf git luajit\n");
	g_clear_pointer(&out, g_free);

	/* refusals */
	out = run_install_deps(bad_group, &status);
	g_assert_false(g_spawn_check_wait_status(status, NULL));
	g_clear_pointer(&out, g_free);
	out = run_install_deps(bad_distro, &status);
	g_assert_false(g_spawn_check_wait_status(status, NULL));
	g_clear_pointer(&out, g_free);

	/* --help with examples, --license */
	out = run_install_deps(help, &status);
	g_assert_true(g_spawn_check_wait_status(status, NULL));
	g_assert_nonnull(strstr(out, "Examples:"));
	g_clear_pointer(&out, g_free);
	out = run_install_deps(license, &status);
	g_assert_true(g_spawn_check_wait_status(status, NULL));
	g_assert_nonnull(strstr(out, "GNU Affero General Public License"));
}

/*
 * test_suite_builds_spawned_programs:
 * make tests spawns librefallctl.  make test-arena2 spawns librefall,
 * librefall-server and lf-dump.  A fresh tree used to run those suites
 * without building the programs, so the first spawn failed.
 */
static void
test_suite_builds_spawned_programs(void)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "Makefile", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
	g_assert_nonnull(strstr(text, "tests: lib $(BIN) $(OUTDIR)/librefallctl $(TEST_BINS)"));
	g_assert_nonnull(strstr(text,
	                        "test-arena2: lib $(BIN) $(OUTDIR)/librefall-server $(OUTDIR)/lf-dump $(ARENA2_TEST_BINS)"));
}

/*
 * test_appimage_keeps_compiler_temps:
 * Release job 6157 aborted in gcc with ENOENT on /tmp inside the
 * AppImage container.  The podman run mounts an executable tmpfs there,
 * and the build script points TMPDIR at the source volume.
 * Job 6173 then aborted in g-ir-scanner: that TMPDIR and
 * ~/.cache/g-ir-scanner are different filesystems, and the scanner's
 * shutil.move is fatal.  The script sets GI_SCANNER_DISABLE_CACHE.
 */
static void
test_appimage_keeps_compiler_temps(void)
{
	g_autofree gchar *mk_path = NULL;
	g_autofree gchar *script_path = NULL;
	g_autofree gchar *container_path = NULL;
	g_autofree gchar *mk = NULL;
	g_autofree gchar *script = NULL;
	g_autofree gchar *container = NULL;

	mk_path = g_build_filename(LF_DEV_PROJECT_DIR, "packaging", "packaging.mk", NULL);
	script_path = g_build_filename(LF_DEV_PROJECT_DIR, "packaging", "appimage",
	                               "build-appimage.sh", NULL);
	container_path = g_build_filename(LF_DEV_PROJECT_DIR, "Containerfile", NULL);
	g_assert_true(g_file_get_contents(mk_path, &mk, NULL, NULL));
	g_assert_true(g_file_get_contents(script_path, &script, NULL, NULL));
	g_assert_true(g_file_get_contents(container_path, &container, NULL, NULL));
	g_assert_nonnull(strstr(mk, "--tmpfs /tmp:rw,exec,nosuid,nodev,size=1g,mode=1777"));
	g_assert_nonnull(strstr(script, "export TMPDIR=\"${tmp}\""));
	g_assert_nonnull(strstr(script, "export GI_SCANNER_DISABLE_CACHE=1"));
	g_assert_nonnull(strstr(container, "TMPDIR=/src/build/tmp"));
}

/*
 * test_appimage_finished_pack_is_success:
 * Release job 6180 packed the AppImage and the recipe still returned
 * 127.  The script writes appimage.ok only after the checksum, and the
 * recipe drops a stale stamp before podman and accepts that status when
 * the stamp is present.
 */
static void
test_appimage_finished_pack_is_success(void)
{
	g_autofree gchar *mk_path = NULL;
	g_autofree gchar *script_path = NULL;
	g_autofree gchar *mk = NULL;
	g_autofree gchar *script = NULL;

	mk_path = g_build_filename(LF_DEV_PROJECT_DIR, "packaging", "packaging.mk", NULL);
	script_path = g_build_filename(LF_DEV_PROJECT_DIR, "packaging", "appimage",
	                               "build-appimage.sh", NULL);
	g_assert_true(g_file_get_contents(mk_path, &mk, NULL, NULL));
	g_assert_true(g_file_get_contents(script_path, &script, NULL, NULL));
	g_assert_nonnull(strstr(mk, "rm -f $(APPIMAGE_DIR)/appimage.ok"));
	g_assert_nonnull(strstr(mk, "|| rc=$$?"));
	g_assert_nonnull(strstr(mk, "[ -s $(APPIMAGE_DIR)/appimage.ok ]"));
	g_assert_nonnull(strstr(script, "> \"${OUT}/appimage.ok\""));
	g_assert_nonnull(strstr(script, "exit 0"));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/packaging/tables-match", test_tables_match);
	g_test_add_func("/packaging/groups-complete", test_groups_complete);
	g_test_add_func("/packaging/install-deps-modes", test_install_deps_modes);
	g_test_add_func("/packaging/suite-builds-spawned-programs", test_suite_builds_spawned_programs);
	g_test_add_func("/packaging/appimage-keeps-compiler-temps", test_appimage_keeps_compiler_temps);
	g_test_add_func("/packaging/appimage-finished-pack-is-success", test_appimage_finished_pack_is_success);
	return g_test_run();
}

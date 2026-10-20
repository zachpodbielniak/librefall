/*
 * test-cli-bounds.c - --seed, --fixed-dt and --time-scale reject out-of-range values
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * debug.seed is 0 .. G_MAXINT, debug.fixed-dt is 0 .. 1 and the session
 * speed is 0.05 .. 64.  A value outside that range is a usage error.
 * It must not be dropped, leaving a clock seed, a frame-time step or
 * real time, and it must not be clamped after the game has started.
 */

#include <librefall.h>

#include <glib/gstdio.h>

#include "fixtures/lf-test-session.h"

static void
assert_usage(
	const gchar *dir,
	const gchar *flag,
	const gchar *value,
	const gchar *needle
){
	const gchar *args[] = {
		"--list-saves", "--saves-dir", dir, flag, value, NULL
	};
	g_autofree gchar *err = NULL;
	gint status;

	status = lf_ts_run_librefall(g_get_tmp_dir(), args, NULL, &err);
	g_assert_cmpint(status, ==, 1);
	g_assert_nonnull(err);
	g_assert_nonnull(strstr(err, needle));
}

static void
test_cli_bounds(void)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *out = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *ok_args[] = {
		"--list-saves", "--saves-dir", NULL, "--seed", "0",
		"--fixed-dt", "0.0166", "--time-scale", "0.05", NULL
	};
	gint status;

	dir = g_dir_make_tmp("lf-cli-bounds-XXXXXX", &error);
	g_assert_no_error(error);
	ok_args[2] = dir;

	assert_usage(dir, "--seed", "-1", "--seed must be");
	assert_usage(dir, "--seed", "-5", "--seed must be");
	assert_usage(dir, "--seed", "2147483648", "--seed must be");
	assert_usage(dir, "--fixed-dt", "-0.1", "--fixed-dt must be");
	assert_usage(dir, "--fixed-dt", "2", "--fixed-dt must be");
	assert_usage(dir, "--fixed-dt", "nan", "--fixed-dt must be");
	assert_usage(dir, "--time-scale", "0", "--time-scale must be");
	assert_usage(dir, "--time-scale", "0.01", "--time-scale must be");
	assert_usage(dir, "--time-scale", "100", "--time-scale must be");

	status = lf_ts_run_librefall(g_get_tmp_dir(), ok_args, &out, NULL);
	g_assert_cmpint(status, ==, 0);
	g_assert_nonnull(strstr(out, "Save slots"));
	g_assert_cmpint(g_rmdir(dir), ==, 0);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/cli/bounds", test_cli_bounds);
	return g_test_run();
}

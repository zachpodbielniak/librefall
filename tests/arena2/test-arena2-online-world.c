/*
 * test-arena2-online-world.c - the shared world's server-side room plans
 *                              against real data (M17, U17.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in: uses $LIBREFALL_ARENA2 or the autodetected install; every test
 * skips without data.  The session source librefall-server builds from
 * its own ARENA2 (lf_server_session_source_new_for_arena2()) plans
 * Privateer's Hold, the space its own new game started in, and Scourg
 * Barrow: real foes (with their inventories: the session has the item
 * templates of FALL.EXE), real doors, real treasure; every plan passes
 * the server's checks and planning the same room twice gives the same
 * foes.
 */

#include <librefall.h>
#include <string.h>

static gchar *arena2 = NULL;

static guint
plan_count(
	GVariant    *plan,
	const gchar *list
){
	g_autoptr(GVariant) entries = NULL;

	entries = g_variant_lookup_value(plan, list, G_VARIANT_TYPE("aa{sv}"));
	return entries != NULL ? (guint)g_variant_n_children(entries) : 0;
}

static void
test_privateers_hold(void)
{
	g_autoptr(LfServerSessionSource) source = NULL;
	g_autoptr(GVariant) plan = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GVariant) other = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *room = NULL;
	LfSession *session;
	guint foes;
	guint with_items;
	guint i;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}
	source = lf_server_session_source_new_for_arena2(arena2, &error);
	g_assert_no_error(error);
	session = lf_server_session_source_get_session(source);
	/* the session has FALL.EXE's item templates: foes keep their inventories */
	g_assert_nonnull(lf_session_get_item_templates(session));
	room = lf_online_room_key_for_world(lf_session_get_world(session));
	g_assert_true(g_str_has_prefix(room, "dungeon:"));

	/* the space the session's own new game started in */
	plan = lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(source), room, &error);
	g_assert_no_error(error);
	foes = plan_count(plan, "foes");
	g_printerr("# %s: %u foes, %u doors, %u containers\n", room, foes, plan_count(plan, "doors"),
	           plan_count(plan, "containers"));
	g_assert_cmpuint(foes, >, 5);
	g_assert_cmpuint(plan_count(plan, "doors"), >, 0);
	g_assert_cmpuint(plan_count(plan, "containers"), >, 0);
	g_assert_true(lf_server_world_check_plan(plan, &error));
	g_assert_no_error(error);
	{
		g_autoptr(GVariant) list = g_variant_lookup_value(plan, "foes", G_VARIANT_TYPE("aa{sv}"));

		with_items = 0;
		for (i = 0; i < g_variant_n_children(list); i++) {
			g_autoptr(GVariant) foe = g_variant_get_child_value(list, i);
			g_autoptr(GVariant) items = g_variant_lookup_value(foe, "items", NULL);

			if (items != NULL && g_variant_n_children(items) > 0)
				with_items++;
		}
		g_printerr("# %u foes carry items\n", with_items);
		g_assert_cmpuint(with_items, >, 0);
	}

	/* the same room again (the session re-enters the space it remembers) */
	again = lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(source), room, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(plan_count(again, "foes"), ==, foes);

	/* another real dungeon: Scourg Barrow (the server's session leaves
	 * the Hold for it, the Hold is remembered) */
	{
		g_autoptr(LfRegion) region = NULL;
		g_autofree gchar *key = NULL;
		const LfLocationSummary *summary;
		LfMapsFile *maps;
		guint region_index;
		guint location_index;

		maps = lf_world_get_maps(lf_session_get_world(session));
		g_assert_true(lf_maps_file_find_location(maps, NULL, "Scourg Barrow", &region_index,
		                                         &location_index, &error));
		g_assert_no_error(error);
		region = lf_maps_file_get_region(maps, region_index, &error);
		g_assert_no_error(error);
		summary = lf_region_get_location(region, location_index);
		g_assert_nonnull(summary);
		key = g_strdup_printf("dungeon:%d,%d", summary->map_pixel_x, summary->map_pixel_y);
		other = lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(source), key, &error);
		g_assert_no_error(error);
		g_printerr("# %s (Scourg Barrow): %u foes, %u doors, %u containers\n", key,
		           plan_count(other, "foes"), plan_count(other, "doors"),
		           plan_count(other, "containers"));
		g_assert_cmpuint(plan_count(other, "foes"), >, 0);
		g_assert_true(lf_server_world_check_plan(other, &error));
		g_assert_no_error(error);
	}
	/* and back: the Hold still plans its foes */
	g_clear_pointer(&again, g_variant_unref);
	again = lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(source), room, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(plan_count(again, "foes"), ==, foes);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/arena2/online-world/privateers-hold", test_privateers_hold);
	return g_test_run();
}

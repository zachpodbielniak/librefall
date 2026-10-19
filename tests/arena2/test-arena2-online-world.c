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
 *
 * U17.5: a realm runs the Hold with its walls (the plan's geometry baked
 * into a walk and sight mesh), the foes' classic definitions, spells and
 * bows, and a crew of the realm's bots (a tank, a healer, archers) that
 * fights the Hold's foes for a few simulated minutes: foes path round
 * walls and through doors and stay on the floor, archers and casters on
 * both sides shoot and cast, foes fall.
 */

#include <librefall.h>
#include <libregnum.h>
#include <string.h>
#include <glib/gstdio.h>

#include "online/lf-server-world-private.h"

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

	/* M18: the same dungeon as the realm's crafting world: its gather
	 * spots are the floors under the spawn points */
	{
		g_autoptr(GVariant) described = NULL;
		g_autoptr(GVariant) spots = NULL;
		const gchar *place;

		described = lf_server_crafting_world_describe_room(LF_SERVER_CRAFTING_WORLD(source), room, &error);
		g_assert_no_error(error);
		g_assert_nonnull(described);
		g_assert_true(lf_server_crafting_description_check(described, &error));
		g_assert_true(g_variant_lookup(described, "place", "&s", &place));
		g_assert_cmpstr(place, ==, "dungeon");
		spots = g_variant_lookup_value(described, "spots", G_VARIANT_TYPE("a(ddd)"));
		g_assert_nonnull(spots);
		g_printerr("# %s: %u gather spots\n", room, (guint)g_variant_n_children(spots));
		g_assert_cmpuint(g_variant_n_children(spots), >, 0);
	}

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


/* how many living foes of @key stand on the walk mesh (and how many live) */
static guint
foes_on_floor(
	LfServerWorld *world,
	const gchar   *key,
	guint         *out_alive
){
	g_autoptr(GVariant) room = NULL;
	g_autoptr(GVariant) foes = NULL;
	static const gfloat extents[3] = { 0.75f, 1.5f, 0.75f };
	LrgNavLevel *level;
	GVariantIter iter;
	const gchar *name;
	gboolean alive;
	guint32 id;
	guint32 health;
	gdouble x;
	gdouble y;
	gdouble z;
	guint on;

	on = 0;
	*out_alive = 0;
	level = lf_server_world_get_room_level(world, key);
	room = lf_server_world_describe_room(world, key);
	foes = g_variant_lookup_value(room, "foes", G_VARIANT_TYPE("a(usbuddd)"));
	g_variant_iter_init(&iter, foes);
	while (g_variant_iter_next(&iter, "(u&sbuddd)", &id, &name, &alive, &health, &x, &y, &z)) {
		gfloat point[3];

		if (!alive)
			continue;
		(*out_alive)++;
		point[0] = (gfloat)x;
		point[1] = (gfloat)y;
		point[2] = (gfloat)z;
		if (level != NULL &&
		    lrg_nav_poly_mesh_find_nearest(lrg_nav_level_get_nav_mesh(level), point, extents, NULL, NULL))
			on++;
	}
	return on;
}

static void
remove_tree(const gchar *dir)
{
	g_autoptr(GDir) handle = NULL;
	const gchar *name;

	handle = g_dir_open(dir, 0, NULL);
	while (handle != NULL && (name = g_dir_read_name(handle)) != NULL) {
		g_autofree gchar *path = g_build_filename(dir, name, NULL);

		if (g_file_test(path, G_FILE_TEST_IS_DIR))
			remove_tree(path);
		else
			g_unlink(path);
	}
	g_rmdir(dir);
}

/*
 * U17.5: the Hold run by a realm with its geometry, foes of the classic
 * rules and a crew of bots; a smoke of a few simulated minutes.
 */
static void
test_combat(void)
{
	g_autoptr(LfServerSessionSource) source = NULL;
	g_autoptr(LfServerConfig) config = NULL;
	g_autoptr(LfServer) server = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) bots = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *store = NULL;
	g_autofree gchar *room = NULL;
	LfServerCombatStats stats;
	LfServerWorld *world;
	LfSession *session;
	LrgNavLevel *level;
	gint64 deadline;
	guint shots;
	guint casts;
	guint paths;
	guint alive;
	guint on;
	guint i;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}
	source = lf_server_session_source_new_for_arena2(arena2, &error);
	g_assert_no_error(error);
	session = lf_server_session_source_get_session(source);
	room = lf_online_room_key_for_world(lf_session_get_world(session));

	dir = g_dir_make_tmp("lf-arena2-combat-XXXXXX", &error);
	g_assert_no_error(error);
	store = g_build_filename(dir, "realm.db", NULL);
	config = lf_server_config_new();
	g_object_set(config, "bind", "127.0.0.1", "port", 0u, "store", store, "allow-plaintext", TRUE,
	             "max-speed", 1000.0, "foe-respawn-seconds", 0u, "respawn-seconds", 3u,
	             "bots-enabled", TRUE, "bots-rooms", room, "bots-per-room", 5u, "bots-level", 10u,
	             "bots-difficulty", "expert", "foe-aggro-radius", 16.0, NULL);
	server = lf_server_new(config, &error);
	g_assert_no_error(error);
	world = lf_server_get_world(server);
	lf_server_world_set_room_source(world, LF_SERVER_ROOM_SOURCE(source));
	lf_server_world_set_item_templates(world, lf_session_get_item_templates(session));
	lf_server_world_set_enemies(world, lf_session_get_enemies(session));
	lf_server_world_set_magic(world, lf_session_get_magic(session));
	lf_server_world_set_seed(world, 5);
	g_assert_true(lf_server_start(server, &error));
	g_assert_no_error(error);

	/* --- the crew comes; the Hold's walk mesh bakes on a worker --- */
	lf_server_bots_fill_rooms(lf_server_get_bots(server));
	bots = lf_server_bots_list(lf_server_get_bots(server));
	g_assert_cmpuint(bots->len, ==, 5);
	deadline = g_get_monotonic_time() + 120 * G_USEC_PER_SEC;
	level = NULL;
	while (g_get_monotonic_time() < deadline) {
		g_main_context_iteration(NULL, FALSE);
		level = lf_server_world_get_room_level(world, room);
		if (level != NULL && lrg_nav_level_is_baked(level))
			break;
		g_usleep(2000);
	}
	g_assert_nonnull(level);
	g_assert_true(lrg_nav_level_is_baked(level));
	g_printerr("# %s: %u triangles, %u doors; walk mesh %u polygons, %u regions in %.2f s\n", room,
	           lrg_nav_level_get_triangle_count(level), lrg_nav_level_get_door_count(level),
	           lrg_nav_poly_mesh_get_polygon_count(lrg_nav_level_get_nav_mesh(level)),
	           lrg_nav_poly_mesh_get_region_count(lrg_nav_level_get_nav_mesh(level)),
	           lrg_nav_poly_mesh_get_bake_seconds(lrg_nav_level_get_nav_mesh(level)));
	g_assert_cmpuint(lrg_nav_poly_mesh_get_polygon_count(lrg_nav_level_get_nav_mesh(level)), >, 100);
	on = foes_on_floor(world, room, &alive);
	g_printerr("# at the start %u of %u living foes stand on the walk mesh\n", on, alive);
	/* --- ten simulated minutes of the crew against the Hold --- */
	for (i = 0; i < 600; i++) {
		lf_server_bots_advance(lf_server_get_bots(server), 1.0);
		g_main_context_iteration(NULL, FALSE);
	}
	lf_server_world_get_combat_stats(world, &stats);
	shots = 0;
	casts = 0;
	paths = 0;
	for (i = 0; i < bots->len; i++) {
		LfServerActor *actor;

		actor = lf_server_bots_get_actor(lf_server_get_bots(server),
		                                 (const gchar *)g_ptr_array_index(bots, i));
		if (actor == NULL)
			continue;
		shots += lf_server_actor_get_shots(actor);
		casts += lf_server_actor_get_casts(actor);
		paths += lf_server_actor_get_path_count(actor);
	}
	on = foes_on_floor(world, room, &alive);
	g_printerr("# after 600 s: %" G_GUINT64_FORMAT " foes slain, %u alive (%u on the walk mesh); foe "
	           "paths %" G_GUINT64_FORMAT " (%" G_GUINT64_FORMAT " without a way), %" G_GUINT64_FORMAT
	           " doors opened by foes; bots: %u paths, %u arrows, %u spells; foes: %" G_GUINT64_FORMAT
	           " arrows, %" G_GUINT64_FORMAT " spells; missiles %" G_GUINT64_FORMAT " struck, %"
	           G_GUINT64_FORMAT " missed; %" G_GUINT64_FORMAT " refusals\n",
	           stats.foe_kills, alive, on, stats.paths, stats.paths_failed, stats.doors_opened, paths,
	           shots, casts, stats.foe_shots, stats.foe_casts, stats.missile_hits,
	           stats.missile_misses, stats.refusals);
	g_assert_cmpuint(stats.levels, ==, 1);
	g_assert_cmpuint(stats.foe_kills, >, 0);
	g_assert_cmpuint(stats.paths + paths, >, 0);
	g_assert_cmpuint(stats.player_shots, >, 0);
	g_assert_cmpuint(stats.player_casts, >, 0);
	g_assert_cmpuint(stats.missile_hits, >, 0);
	/* foes walk the floor: hardly any stands off the walk mesh (in a wall) */
	g_assert_cmpuint(on * 10, >=, alive * 8);

	lf_server_stop(server);
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&server);
	remove_tree(dir);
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

	/* the isolated data dirs hold no GSettings schemas: no proxy resolver */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/arena2/online-world/privateers-hold", test_privateers_hold);
	g_test_add_func("/arena2/online-world/combat", test_combat);
	return g_test_run();
}

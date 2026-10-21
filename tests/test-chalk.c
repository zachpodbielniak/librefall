/*
 * test-chalk.c - unbound chalk actions, a sloped mark, the shop, the save
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is checked: chalk-place and chalk-remove are in the interface
 * group and bind no key (Y is not bound); items.chalk off stocks nothing
 * and refuses a mark; a general store stocks one piece and another shop
 * does not; a mark in a dungeon follows the floor and cycles; remove
 * clears it from the feet; the 3D automap keeps a mark already queued;
 * the chalk section round-trips; an old save with the section absent
 * stays classic.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-session.h"
#include "economy/lf-economy-private.h"
#include "save/lf-save-migrations-private.h"

static void
start_game(
	LfSession *session,
	LfConfig  *config
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
}

static LfSession *
open_session(
	LfTsWorld *world,
	gboolean   chalk
){
	g_autoptr(GError) error = NULL;
	LfSession *session;

	g_object_set(world->config, "items-chalk", chalk, "debug-fixed-dt", 0.0, NULL);
	session = lf_session_new(world->config, world->hooks, world->vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	return session;
}

static void
enter_dungeon(LfSession *session)
{
	g_autoptr(LfLocation) castle = NULL;
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;
	guint r;
	guint l;

	world = lf_session_get_world(session);
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_DUNGEON_NAME, &r, &l,
	                                         &error));
	castle = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_dungeon(world, castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(session, arrival.position);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
}

static guint
count_named(
	LfItemCollection *stock,
	const gchar      *name
){
	guint n;
	guint i;
	guint found;

	found = 0;
	n = lf_item_collection_get_count(stock);
	for (i = 0; i < n; i++) {
		LfItem *item;
		g_autofree gchar *got = NULL;

		item = lf_item_collection_get_item(stock, i);
		if (item != NULL)
			got = lf_item_get_name(item);
		if (got != NULL && g_strcmp0(got, name) == 0)
			found++;
	}
	return found;
}

static gboolean
cut_variant_key(
	gchar       *text,
	const gchar *key
){
	gchar *start;
	gchar *p;
	gint depth;

	start = strstr(text, key);
	if (start == NULL)
		return FALSE;
	p = strchr(start, '<');
	if (p == NULL)
		return FALSE;
	depth = 0;
	do {
		if (*p == '<')
			depth++;
		else if (*p == '>')
			depth--;
		p++;
	} while (*p != '\0' && depth > 0);
	if (*p == ',')
		p++;
	memmove(start, p, strlen(p) + 1);
	return TRUE;
}

static void
test_unbound_actions(void)
{
	LfTsWorld world;
	g_autoptr(LfKeyBindings) bindings = NULL;
	g_auto(GStrv) actions = NULL;
	const gchar * const *keys;
	gboolean found_place;
	gboolean found_remove;
	guint i;

	lf_ts_world_setup(&world);
	bindings = lf_key_bindings_new(world.config);
	actions = lf_key_bindings_get_actions(bindings, "interface");
	g_assert_nonnull(actions);
	found_place = FALSE;
	found_remove = FALSE;
	for (i = 0; actions[i] != NULL; i++) {
		if (g_strcmp0(actions[i], "chalk-place") == 0)
			found_place = TRUE;
		if (g_strcmp0(actions[i], "chalk-remove") == 0)
			found_remove = TRUE;
	}
	g_assert_true(found_place);
	g_assert_true(found_remove);
	g_assert_nonnull(lf_key_bindings_get_label(bindings, "chalk-place"));
	g_assert_nonnull(lf_key_bindings_get_label(bindings, "chalk-remove"));
	keys = lf_key_bindings_get_keys(bindings, "chalk-place");
	g_assert_true(keys == NULL || keys[0] == NULL);
	keys = lf_key_bindings_get_keys(bindings, "chalk-remove");
	g_assert_true(keys == NULL || keys[0] == NULL);
	g_assert_null(lf_key_bindings_get_label(bindings, "not-a-chalk-action"));
	lf_ts_world_teardown(&world);
}

static void
test_stock(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfItemCollection) store = NULL;
	g_autoptr(LfItemCollection) smith = NULL;

	lf_ts_world_setup(&world);
	session = open_session(&world, FALSE);
	random = lf_random_new(1);
	store = lf_item_collection_new();
	lf_economy_stock_shop(session, random, store, LF_BUILDING_TYPE_GENERAL_STORE, 1);
	g_assert_cmpuint(count_named(store, LF_CHALK_ITEM_NAME), ==, 0);

	g_object_set(world.config, "items-chalk", TRUE, NULL);
	lf_item_collection_clear(store);
	smith = lf_item_collection_new();
	lf_economy_stock_shop(session, random, store, LF_BUILDING_TYPE_GENERAL_STORE, 1);
	lf_economy_stock_shop(session, random, smith, LF_BUILDING_TYPE_WEAPON_SMITH, 1);
	g_assert_cmpuint(count_named(store, LF_CHALK_ITEM_NAME), ==, 1);
	g_assert_cmpuint(count_named(smith, LF_CHALK_ITEM_NAME), ==, 0);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
add_slope(
	LfSession *session,
	gfloat     x,
	gfloat     y,
	gfloat     z
){
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(GError) error = NULL;
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];
	guint chunk;

	a[0] = x;
	a[1] = y;
	a[2] = z;
	b[0] = x + 2.0f;
	b[1] = y;
	b[2] = z;
	c[0] = x;
	c[1] = y + 1.0f;
	c[2] = z + 2.0f;
	geometry = lf_collision_geometry_new();
	lf_collision_geometry_append_triangle(geometry, a, b, c, LF_COLLISION_TAG_STATIC);
	chunk = lf_collision_world_add_static(lf_world_get_collision(lf_session_get_world(session)),
	                                      geometry, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(chunk, !=, 0);
}

static void
test_slope_and_automap(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) chalk_item = NULL;
	g_autoptr(LfAutomapRenderer) renderer = NULL;
	g_autoptr(GArray) marks = NULL;
	LfChalk *chalk;
	gfloat here[3];
	gfloat stand[3];
	gfloat fake[3];
	gdouble xyz[3];
	gdouble normal[3];
	gint icon;

	lf_ts_world_setup(&world);
	session = open_session(&world, FALSE);
	start_game(session, world.config);
	enter_dungeon(session);
	chalk = lf_chalk_get_for_session(session);
	chalk_item = lf_chalk_make_item(chalk, &error);
	g_assert_no_error(error);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(lf_session_get_player(session))), chalk_item);
	g_assert_false(lf_chalk_place(session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	g_object_set(world.config, "items-chalk", TRUE, NULL);
	g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(session), LF_TS_TOWN_X, LF_TS_TOWN_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_false(lf_chalk_place(session, &error));
	g_clear_error(&error);

	enter_dungeon(session);
	lf_session_get_player_position(session, here);
	/*
	 * The slope sits just under a player raised clear of the dungeon's
	 * own floor, so the downward ray meets this triangle first. The
	 * shape is the same one the mark's normal is checked against.
	 */
	add_slope(session, here[0], here[1] + 18.0f, here[2]);
	stand[0] = here[0] + 0.3f;
	stand[1] = here[1] + 20.0f;
	stand[2] = here[2] + 0.3f;
	lf_session_teleport_player(session, stand);
	g_assert_true(lf_chalk_place(session, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_chalk_get_count(chalk), ==, 1);
	g_assert_true(lf_chalk_get_mark(chalk, 0, xyz, normal, &icon));
	g_assert_cmpint(icon, ==, LF_CHALK_ICON_ARROW);
	g_assert_cmpfloat(normal[1], >, 0.5);
	g_assert_cmpfloat(normal[1], <, 0.99);
	g_assert_cmpfloat(fabs(normal[2]), >, 0.2);

	g_assert_true(lf_chalk_place(session, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_chalk_get_count(chalk), ==, 1);
	g_assert_true(lf_chalk_get_mark(chalk, 0, xyz, normal, &icon));
	g_assert_cmpint(icon, ==, 1);

	stand[0] = (gfloat)xyz[0];
	stand[1] = (gfloat)xyz[1];
	stand[2] = (gfloat)xyz[2];
	lf_session_teleport_player(session, stand);
	g_assert_true(lf_chalk_remove(session));
	g_assert_cmpuint(lf_chalk_get_count(chalk), ==, 0);

	lf_session_teleport_player(session, stand);
	/* the remove left the player on the mark; step back up and place again */
	stand[0] = here[0] + 0.3f;
	stand[1] = here[1] + 20.0f;
	stand[2] = here[2] + 0.3f;
	lf_session_teleport_player(session, stand);
	g_assert_true(lf_chalk_place(session, &error));
	g_assert_no_error(error);

	renderer = lf_automap_renderer_new();
	marks = g_array_new(FALSE, FALSE, sizeof(gfloat));
	fake[0] = 1.0f;
	fake[1] = 2.0f;
	fake[2] = 3.0f;
	g_array_append_vals(marks, fake, 3);
	lf_chalk_append_automap_marks(chalk, marks);
	g_assert_cmpuint(marks->len, ==, 6);
	lf_automap_renderer_set_marks(renderer, (const gfloat *)(gpointer)marks->data, marks->len);
	g_assert_cmpuint(lf_automap_renderer_get_mark_count(renderer), ==, 2);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_save(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) chalk_item = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	LfChalk *chalk;
	LfItemCollection *items;
	LfSaveGame *save;
	gfloat here[3];
	gfloat stand[3];
	gdouble xyz[3];
	gdouble normal[3];
	gint icon;

	saves = g_build_filename(g_get_user_data_dir(), "chalk", NULL);
	g_assert_cmpint(g_mkdir_with_parents(saves, 0700), ==, 0);
	lf_ts_world_setup(&world);
	g_object_set(world.config, "saves-dir", saves, NULL);
	session = open_session(&world, TRUE);
	start_game(session, world.config);
	enter_dungeon(session);
	chalk = lf_chalk_get_for_session(session);
	g_assert_cmpuint(LF_SAVE_VERSION_CHALK, ==, 1);
	chalk_item = lf_chalk_make_item(chalk, &error);
	g_assert_no_error(error);
	items = lf_entity_get_items(LF_ENTITY(lf_session_get_player(session)));
	lf_item_collection_add(items, chalk_item);
	lf_session_get_player_position(session, here);
	add_slope(session, here[0], here[1] + 18.0f, here[2]);
	stand[0] = here[0] + 0.3f;
	stand[1] = here[1] + 20.0f;
	stand[2] = here[2] + 0.3f;
	lf_session_teleport_player(session, stand);
	g_assert_true(lf_chalk_place(session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_chalk_get_mark(chalk, 0, xyz, normal, &icon));
	/* the piece is on chalk's own table; the player section must stay classic */
	g_assert_true(lf_item_collection_remove(items, chalk_item));
	g_clear_object(&chalk_item);

	save = lf_session_get_save_game(session);
	g_assert_true(lf_save_game_save(save, "chalk", LF_SAVE_KIND_MANUAL, "Chalk", &error));
	g_assert_no_error(error);
	{
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_NEW_GAME);
		lf_hook_bus_emit(lf_session_get_hooks(session), event);
	}
	g_assert_cmpuint(lf_chalk_get_count(chalk), ==, 0);
	g_assert_true(lf_save_game_load(save, "chalk", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_chalk_get_count(chalk), ==, 1);
	g_assert_true(lf_chalk_get_mark(chalk, 0, xyz, normal, &icon));
	g_assert_cmpfloat(normal[1], >, 0.5);
	g_assert_cmpint(icon, ==, LF_CHALK_ICON_ARROW);

	g_assert_true(lf_save_game_save(save, "oldchalk", LF_SAVE_KIND_MANUAL, "Old", &error));
	g_assert_no_error(error);
	path = g_build_filename(lf_save_game_get_directory(save), "oldchalk.yaml", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	g_assert_true(cut_variant_key(text, "''chalk'':"));
	g_assert_null(strstr(text, "''chalk'': <"));
	g_assert_true(g_file_set_contents(path, text, -1, &error));
	{
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_NEW_GAME);
		lf_hook_bus_emit(lf_session_get_hooks(session), event);
	}
	g_assert_true(lf_save_game_load(save, "oldchalk", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_chalk_get_count(chalk), ==, 0);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/chalk/unbound-actions", test_unbound_actions);
	g_test_add_func("/chalk/stock", test_stock);
	g_test_add_func("/chalk/slope-and-automap", test_slope_and_automap);
	g_test_add_func("/chalk/save", test_save);

	return g_test_run();
}

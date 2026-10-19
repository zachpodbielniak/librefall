/*
 * test-explore.c - U8.8: map pins, the way out, the sense pulse and the
 * lever echo
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The pins' model and refusals, their save section through a real save
 * and load, the way out on a synthetic walk grid (the nearest exit to
 * walk, not as the crow flies), the sense pulse's refusals, reveal set,
 * fade and cooldown, the lever echo, and lf.explore in Lua
 * (docs/explore/00_index.org).
 */

#include <librefall.h>
#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-session.h"

#define EPS (0.01f)

/* --- the pins' model --- */

static guint changes;

static void
on_changed(
	LfMapPins *pins,
	gpointer   user_data
){
	(void)pins;
	(void)user_data;
	changes++;
}

static void
test_pins_model(void)
{
	g_autoptr(LfMapPins) pins = lf_map_pins_new();
	g_autoptr(LfMapPin) pin = NULL;
	g_autoptr(GPtrArray) list = NULL;
	g_autoptr(GError) error = NULL;
	gdouble spot[3] = { 1.0, 2.0, 3.0 };
	g_autofree gchar *long_name = NULL;
	guint a;
	guint b;
	guint c;
	guint i;

	changes = 0;
	g_signal_connect(pins, "changed", G_CALLBACK(on_changed), NULL);

	/* a location pin and a spot */
	a = lf_map_pins_add(pins, "  Daggerfall ", 200, 300, NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(a, ==, 1);
	b = lf_map_pins_add(pins, "Lever room", 201, 300, "dungeon:201,300", spot, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(b, ==, 2);
	g_assert_cmpuint(lf_map_pins_get_count(pins), ==, 2);
	pin = lf_map_pins_get(pins, a);
	g_assert_cmpstr(pin->name, ==, "Daggerfall");
	g_assert_null(pin->space);
	g_assert_false(pin->has_position);
	g_clear_pointer(&pin, lf_map_pin_unref);
	pin = lf_map_pins_get(pins, b);
	g_assert_cmpstr(pin->space, ==, "dungeon:201,300");
	g_assert_true(pin->has_position);
	g_assert_cmpfloat_with_epsilon(pin->position[2], 3.0, EPS);
	g_clear_pointer(&pin, lf_map_pin_unref);

	/* refusals: no name, a spot without a position, a location without a pixel */
	g_assert_cmpuint(lf_map_pins_add(pins, "   ", 1, 1, NULL, NULL, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_map_pins_add(pins, "x", 1, 1, "exterior", NULL, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_map_pins_add(pins, "x", -1, 1, NULL, NULL, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	/* a long name is cut */
	long_name = g_strnfill(LF_MAP_PIN_NAME_MAX + 20, 'n');
	c = lf_map_pins_add(pins, long_name, 5, 5, NULL, NULL, &error);
	g_assert_no_error(error);
	pin = lf_map_pins_get(pins, c);
	g_assert_cmpint(g_utf8_strlen(pin->name, -1), ==, LF_MAP_PIN_NAME_MAX);
	g_clear_pointer(&pin, lf_map_pin_unref);

	/* choosing, renaming, removing; ids are never reused */
	g_assert_true(lf_map_pins_set_chosen(pins, b));
	g_assert_false(lf_map_pins_set_chosen(pins, 99));
	g_assert_cmpuint(lf_map_pins_get_chosen(pins), ==, b);
	g_assert_true(lf_map_pins_rename(pins, b, "Bridge levers", &error));
	g_assert_false(lf_map_pins_rename(pins, 99, "x", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_map_pins_rename(pins, b, "", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_map_pins_remove(pins, b));
	g_assert_false(lf_map_pins_remove(pins, b));
	g_assert_cmpuint(lf_map_pins_get_chosen(pins), ==, 0);
	g_assert_cmpuint(lf_map_pins_add(pins, "Later", 7, 7, NULL, NULL, &error), ==, 4);

	/* the travel map's toggle */
	g_assert_cmpuint(lf_map_pins_find_location(pins, 200, 300), ==, a);
	g_assert_cmpuint(lf_map_pins_toggle_location(pins, 200, 300, "Daggerfall"), ==, 0);
	g_assert_cmpuint(lf_map_pins_find_location(pins, 200, 300), ==, 0);
	g_assert_cmpuint(lf_map_pins_toggle_location(pins, 200, 300, "Daggerfall"), ==, 5);
	list = lf_map_pins_list(pins);
	g_assert_cmpuint(list->len, ==, 3);
	g_assert_cmpuint(((LfMapPin *)g_ptr_array_index(list, 2))->id, ==, 5);
	g_assert_cmpuint(changes, >=, 9);

	/* the limit */
	lf_map_pins_clear(pins);
	for (i = 0; i < LF_MAP_PINS_MAX; i++)
		g_assert_cmpuint(lf_map_pins_add(pins, "p", (gint)i, 1, NULL, NULL, NULL), ==, i + 1);
	g_assert_cmpuint(lf_map_pins_add(pins, "p", 0, 2, NULL, NULL, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

static void
test_pins_state(void)
{
	g_autoptr(LfMapPins) pins = lf_map_pins_new();
	g_autoptr(LfMapPins) copy = lf_map_pins_new();
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GVariant) dup = NULL;
	g_autoptr(LfMapPin) pin = NULL;
	g_autoptr(GError) error = NULL;
	gdouble spot[3] = { -4.5, 1.25, 10.0 };
	guint b;

	lf_map_pins_add(pins, "Town", 10, 20, NULL, NULL, NULL);
	b = lf_map_pins_add(pins, "Spot", 10, 20, "exterior", spot, NULL);
	lf_map_pins_add(pins, "Gone", 11, 20, NULL, NULL, NULL);
	lf_map_pins_remove(pins, 3);
	lf_map_pins_set_chosen(pins, b);
	state = g_variant_ref_sink(lf_map_pins_save_state(pins));

	/* the round trip: the same pins, the next id, the chosen one */
	g_assert_true(lf_map_pins_restore_state(copy, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_map_pins_get_count(copy), ==, 2);
	g_assert_cmpuint(lf_map_pins_get_chosen(copy), ==, b);
	pin = lf_map_pins_get(copy, b);
	g_assert_cmpstr(pin->name, ==, "Spot");
	g_assert_cmpstr(pin->space, ==, "exterior");
	g_assert_cmpfloat_with_epsilon(pin->position[0], -4.5, EPS);
	g_assert_cmpfloat_with_epsilon(pin->position[1], 1.25, EPS);
	g_assert_cmpuint(lf_map_pins_add(copy, "Next", 1, 1, NULL, NULL, NULL), ==, 4);

	/* broken states change nothing */
	bad = g_variant_ref_sink(g_variant_new_string("pins"));
	g_assert_false(lf_map_pins_restore_state(copy, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	{
		GVariantBuilder list;
		GVariantBuilder root;

		g_variant_builder_init(&list, G_VARIANT_TYPE("a(usiisbddd)"));
		g_variant_builder_add(&list, "(usiisbddd)", 1, "a", 1, 1, "", FALSE, 0.0, 0.0, 0.0);
		g_variant_builder_add(&list, "(usiisbddd)", 1, "b", 2, 2, "", FALSE, 0.0, 0.0, 0.0);
		g_variant_builder_init(&root, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&root, "{sv}", "pins", g_variant_builder_end(&list));
		dup = g_variant_ref_sink(g_variant_builder_end(&root));
	}
	g_assert_false(lf_map_pins_restore_state(copy, dup, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_cmpuint(lf_map_pins_get_count(copy), ==, 3);
}

/* --- a session in the fixture's dungeon --- */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	gchar     *saves;
} Fixture;

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	lf_ts_world_setup(&f->world);
	f->saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "saves-dir", f->saves, NULL);
	f->session = lf_ts_world_new_session(&f->world);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	g_free(f->saves);
	lf_ts_world_teardown(&f->world);
}

static void
enter_dungeon(Fixture *f)
{
	g_autoptr(LfLocation) castle = NULL;
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;
	guint r;
	guint l;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_DUNGEON_NAME, &r, &l,
	                                         &error));
	castle = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_dungeon(world, castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
}

/*
 * the fixture's blocks carry no doors or actions: an exit door two
 * metres east of the player and a mechanism five metres east
 */
static guint64
add_objects(Fixture *f)
{
	g_autoptr(LfSceneObject) door = NULL;
	g_autoptr(LfSceneObject) lever = NULL;
	LfSceneObjectStaticDoor record;
	LfTransform at;
	LfScene *scene;
	gfloat feet[3];

	scene = lf_world_get_scene(lf_session_get_world(f->session));
	g_assert_nonnull(scene);
	lf_session_get_player_position(f->session, feet);
	lf_transform_identity(&at);
	at.m[12] = feet[0] + 2.0f;
	at.m[13] = feet[1];
	at.m[14] = feet[2];
	door = lf_scene_object_new(LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0,
	                           lf_scene_object_make_load_id("TEST.RDB", 90, 1), &at);
	memset(&record, 0, sizeof(record));
	record.type = LF_STATIC_DOOR_TYPE_DUNGEON_EXIT;
	record.centre[1] = 1.0f;
	record.normal[0] = -1.0f;
	record.size[1] = 2.0f;
	lf_scene_object_set_static_door(door, &record);
	lf_scene_add_object(scene, door);
	at.m[12] = feet[0] + 5.0f;
	at.m[13] = feet[1] + 1.0f;
	lever = lf_scene_object_new(LF_SCENE_OBJECT_KIND_ACTION, 0,
	                            lf_scene_object_make_load_id("TEST.RDB", 91, 2), &at);
	lf_scene_add_object(scene, lever);
	return lf_scene_object_get_load_id(lever);
}

static void
test_pins_session(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMapPin) pin = NULL;
	g_autofree gfloat *points = NULL;
	LfMapPins *pins;
	LfSaveGame *save;
	gfloat feet[3];
	gfloat where[3];
	guint n_floats;
	guint here;
	guint town;

	(void)data;
	pins = lf_map_pins_get_for_session(f->session);
	g_assert_nonnull(pins);
	g_assert_true(lf_map_pins_attach(f->session) == pins);
	save = lf_session_get_save_game(f->session);
	g_assert_cmpuint(lf_save_game_get_section_version(save, LF_MAP_PINS_SAVE_SECTION), ==, 1);

	/* a spot pin in the dungeon, where the player stands */
	enter_dungeon(f);
	here = lf_map_pins_add_here(pins, f->session, NULL, &error);
	g_assert_no_error(error);
	pin = lf_map_pins_get(pins, here);
	g_assert_cmpstr(pin->name, ==, "Pin 1");
	g_assert_true(g_str_has_prefix(pin->space, "dungeon:"));
	g_assert_cmpint(pin->map_x, ==, LF_TS_DUNGEON_X);
	g_assert_cmpint(pin->map_y, ==, LF_TS_DUNGEON_Y);
	lf_session_get_player_position(f->session, feet);
	g_assert_true(lf_map_pins_resolve(pins, f->session, here, where));
	g_assert_cmpfloat_with_epsilon(where[0], feet[0], EPS);
	g_assert_cmpfloat_with_epsilon(where[2], feet[2], EPS);
	g_assert_cmpuint(lf_map_pins_find_near(pins, f->session, 1.0f), ==, here);
	points = lf_map_pins_get_space_points(pins, f->session, &n_floats);
	g_assert_cmpuint(n_floats, ==, 3);
	/* a location pin does not stand inside */
	town = lf_map_pins_add(pins, LF_TS_TOWN_NAME, LF_TS_TOWN_X, LF_TS_TOWN_Y, NULL, NULL, &error);
	g_assert_false(lf_map_pins_resolve(pins, f->session, town, where));
	lf_map_pins_set_chosen(pins, here);

	/* through a save and a load */
	g_assert_true(lf_save_game_save(save, "pins", LF_SAVE_KIND_MANUAL, "pins", &error));
	g_assert_no_error(error);
	lf_map_pins_clear(pins);
	g_assert_cmpuint(lf_map_pins_get_count(pins), ==, 0);
	g_assert_true(lf_save_game_load(save, "pins", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_map_pins_get_count(pins), ==, 2);
	g_assert_cmpuint(lf_map_pins_get_chosen(pins), ==, here);
	g_clear_pointer(&pin, lf_map_pin_unref);
	pin = lf_map_pins_get(pins, town);
	g_assert_cmpstr(pin->name, ==, LF_TS_TOWN_NAME);
	g_assert_true(lf_map_pins_resolve(pins, f->session, here, where));

	/* a new game forgets them */
	lf_hook_bus_emit_simple(lf_session_get_hooks(f->session), LF_HOOK_NEW_GAME);
	g_assert_cmpuint(lf_map_pins_get_count(pins), ==, 0);
}

/* --- the way out on a synthetic walk grid --- */

static void
tri(
	LfCollisionGeometry *g,
	gfloat ax, gfloat ay, gfloat az,
	gfloat bx, gfloat by, gfloat bz,
	gfloat cx, gfloat cy, gfloat cz
){
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];

	a[0] = ax; a[1] = ay; a[2] = az;
	b[0] = bx; b[1] = by; b[2] = bz;
	c[0] = cx; c[1] = cy; c[2] = cz;
	lf_collision_geometry_append_triangle(g, a, b, c, LF_COLLISION_TAG_STATIC);
}

static void
box(
	LfCollisionGeometry *g,
	gfloat x0, gfloat y0, gfloat z0,
	gfloat x1, gfloat y1, gfloat z1
){
	tri(g, x0, y0, z0, x1, y0, z0, x1, y0, z1);
	tri(g, x0, y0, z0, x1, y0, z1, x0, y0, z1);
	tri(g, x0, y1, z0, x1, y1, z1, x1, y1, z0);
	tri(g, x0, y1, z0, x0, y1, z1, x1, y1, z1);
	tri(g, x0, y0, z0, x0, y1, z1, x0, y1, z0);
	tri(g, x0, y0, z0, x0, y0, z1, x0, y1, z1);
	tri(g, x1, y0, z0, x1, y1, z0, x1, y1, z1);
	tri(g, x1, y0, z0, x1, y1, z1, x1, y0, z1);
	tri(g, x0, y0, z0, x1, y1, z0, x1, y0, z0);
	tri(g, x0, y0, z0, x0, y1, z0, x1, y1, z0);
	tri(g, x0, y0, z1, x1, y0, z1, x1, y1, z1);
	tri(g, x0, y0, z1, x1, y1, z1, x0, y1, z1);
}

/*
 * A 20 x 20 m room split by two walls: one at z = -2 open at its +X end
 * (x 6 .. 10), one at z = +2 open at its -X end.  From (-8, -6) the
 * exit at (-8, 6) is 12 m as the crow flies but a long snake to walk;
 * the exit at (9, -9) is 17 m away in the same part of the room.
 */
static LfNavGrid *
maze_grid(void)
{
	g_autoptr(LfCollisionGeometry) g = NULL;
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(GError) error = NULL;
	LfNavGrid *grid;

	g = lf_collision_geometry_new();
	box(g, -10.0f, -1.0f, -10.0f, 10.0f, 0.0f, 10.0f);
	box(g, -10.0f, 4.0f, -10.0f, 10.0f, 5.0f, 10.0f);
	box(g, -11.0f, 0.0f, -10.0f, -10.0f, 4.0f, 10.0f);
	box(g, 10.0f, 0.0f, -10.0f, 11.0f, 4.0f, 10.0f);
	box(g, -10.0f, 0.0f, -11.0f, 10.0f, 4.0f, -10.0f);
	box(g, -10.0f, 0.0f, 10.0f, 10.0f, 4.0f, 11.0f);
	box(g, -10.0f, 0.0f, -2.25f, 6.0f, 4.0f, -1.75f);
	box(g, -6.0f, 0.0f, 1.75f, 10.0f, 4.0f, 2.25f);
	collision = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(collision, g, &error));
	g_assert_no_error(error);
	grid = lf_nav_grid_new();
	g_assert_true(lf_nav_grid_bake(grid, g, collision, NULL, &error));
	g_assert_no_error(error);
	return grid;
}

static void
test_way_out_grid(void)
{
	g_autoptr(LfNavGrid) grid = maze_grid();
	g_autoptr(LfNavGrid) empty = lf_nav_grid_new();
	const gfloat feet[3] = { -8.0f, 0.0f, -6.0f };
	const gfloat exits[6] = { -8.0f, 0.0f, 6.0f, 9.0f, 0.0f, -9.0f };
	LfWayOut way;
	gfloat bearing;

	/* the second exit: farther as the crow flies, nearer to walk */
	g_assert_true(lf_way_out_find(LF_NAVIGATOR(grid), feet, exits, 6, NULL, NULL, &way));
	g_assert_true(way.found);
	g_assert_true(way.walkable);
	g_assert_cmpuint(way.exit_index, ==, 1);
	g_assert_cmpfloat(way.distance, >=, 17.0f);
	g_assert_cmpfloat(way.distance, <, 22.0f);
	g_assert_cmpfloat_with_epsilon(way.exit[0], 9.0f, EPS);
	/* it points east and a little south: towards +X */
	bearing = atan2f(way.next[0] - feet[0], way.next[2] - feet[2]) * 180.0f / (gfloat)G_PI;
	g_assert_cmpfloat_with_epsilon(way.bearing, bearing, 0.01f);
	g_assert_cmpfloat(way.bearing, >, 90.0f);
	g_assert_cmpfloat(way.bearing, <, 135.0f);

	/* only the snake: it is found and longer than the straight 12 m */
	g_assert_true(lf_way_out_find(LF_NAVIGATOR(grid), feet, exits, 3, NULL, NULL, &way));
	g_assert_cmpuint(way.exit_index, ==, 0);
	g_assert_true(way.walkable);
	g_assert_cmpfloat(way.distance, >, 30.0f);
	/* and its first corner is not the exit (the wall is in the way) */
	g_assert_cmpfloat(fabsf(way.next[2] - 6.0f), >, 1.0f);

	/* without a grid: the nearest as the crow flies, not walkable */
	g_assert_true(lf_way_out_find(LF_NAVIGATOR(empty), feet, exits, 6, NULL, NULL, &way));
	g_assert_false(way.walkable);
	g_assert_cmpuint(way.exit_index, ==, 0);
	g_assert_cmpfloat_with_epsilon(way.distance, 12.0f, EPS);
	/* no exits: nothing */
	g_assert_false(lf_way_out_find(LF_NAVIGATOR(grid), feet, NULL, 0, NULL, NULL, &way));
	g_assert_false(way.found);
}

static void
test_way_out_session(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gfloat *exits = NULL;
	LfWayOut way;
	guint n_floats;

	(void)data;
	/* outside: nothing */
	exits = lf_way_out_collect_exits(f->session, &n_floats);
	g_assert_null(exits);
	g_assert_false(lf_way_out_for_session(f->session, &way));

	/* the dungeon's exit door */
	enter_dungeon(f);
	add_objects(f);
	exits = lf_way_out_collect_exits(f->session, &n_floats);
	g_assert_nonnull(exits);
	g_assert_cmpuint(n_floats, ==, 3);
	g_assert_true(lf_way_out_for_session(f->session, &way));
	g_assert_true(way.found);
	g_assert_cmpfloat(way.distance, >=, 0.0f);
	/* asked again near the same spot: the same answer from the cache */
	{
		LfWayOut again;

		g_assert_true(lf_way_out_for_session(f->session, &again));
		g_assert_cmpfloat_with_epsilon(again.distance, way.distance, EPS);
	}
}

/* --- the sense pulse and the lever echo --- */

static guint pulses;

static void
on_pulsed(
	LfDungeonSense *sense,
	guint           count,
	gpointer        user_data
){
	(void)sense;
	(void)count;
	(void)user_data;
	pulses++;
}

static void
test_sense(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) marks = NULL;
	g_autoptr(GPtrArray) all = NULL;
	LfDungeonSense *sense;
	LfConfig *config;
	guint i;

	(void)data;
	sense = lf_dungeon_sense_get_for_session(f->session);
	g_assert_nonnull(sense);
	config = lf_session_get_config(f->session);
	pulses = 0;
	g_signal_connect(sense, "pulsed", G_CALLBACK(on_pulsed), NULL);

	/* off by default (classic) */
	g_assert_false(lf_dungeon_sense_pulse(sense, f->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_object_set(config, "explore-sense-pulse", TRUE, "explore-sense-radius", 100.0,
	             "explore-sense-seconds", 4.0, "explore-sense-cooldown", 20.0, NULL);
	/* outside: nothing to sense */
	g_assert_false(lf_dungeon_sense_pulse(sense, f->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* in the dungeon: its doors and mechanisms, nearest first */
	enter_dungeon(f);
	add_objects(f);
	all = lf_dungeon_sense_collect(f->session, 1000.0f);
	g_assert_cmpuint(all->len, >=, 2);
	g_assert_cmpint(((LfSenseMark *)g_ptr_array_index(all, 0))->kind, ==, LF_SENSE_KIND_DOOR);
	g_assert_cmpint(((LfSenseMark *)g_ptr_array_index(all, 1))->kind, ==, LF_SENSE_KIND_MECHANISM);
	g_assert_true(lf_dungeon_sense_pulse(sense, f->session, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(pulses, ==, 1);
	marks = lf_dungeon_sense_get_marks(sense);
	g_assert_cmpuint(marks->len, >, 0);
	for (i = 1; i < marks->len; i++)
		g_assert_cmpfloat(((LfSenseMark *)g_ptr_array_index(marks, i - 1))->distance, <=,
		                  ((LfSenseMark *)g_ptr_array_index(marks, i))->distance);
	for (i = 0; i < marks->len; i++)
		g_assert_cmpfloat(((LfSenseMark *)g_ptr_array_index(marks, i))->distance, <=, 100.0f);
	g_assert_cmpfloat_with_epsilon(lf_dungeon_sense_get_reveal_left(sense), 4.0, EPS);
	g_assert_cmpfloat_with_epsilon(lf_dungeon_sense_get_cooldown_left(sense), 20.0, EPS);
	/* G7: what the player works by hand (a direct trigger) is a lever, a pad that is walked on a mechanism */
	{
		g_autoptr(LfSceneObject) hand = NULL;
		g_autoptr(LfSceneObject) pad = NULL;
		g_autoptr(GPtrArray) kinds = NULL;
		LfSceneObjectAction action;
		LfTransform at;
		LfScene *scene;
		gfloat feet[3];
		guint levers;
		guint mechanisms;

		scene = lf_world_get_scene(lf_session_get_world(f->session));
		lf_session_get_player_position(f->session, feet);
		lf_transform_identity(&at);
		at.m[12] = feet[0] + 4.0f;
		at.m[13] = feet[1];
		at.m[14] = feet[2];
		memset(&action, 0, sizeof(action));
		action.trigger_flags = LF_ACTION_TRIGGER_FLAG_DIRECT;
		hand = lf_scene_object_new(LF_SCENE_OBJECT_KIND_ACTION, 0,
		                           lf_scene_object_make_load_id("TEST.RDB", 92, 3), &at);
		lf_scene_object_set_action(hand, &action);
		lf_scene_add_object(scene, hand);
		at.m[12] = feet[0] + 6.0f;
		action.trigger_flags = LF_ACTION_TRIGGER_FLAG_WALK_ON;
		pad = lf_scene_object_new(LF_SCENE_OBJECT_KIND_ACTION, 0,
		                          lf_scene_object_make_load_id("TEST.RDB", 93, 4), &at);
		lf_scene_object_set_action(pad, &action);
		lf_scene_add_object(scene, pad);
		kinds = lf_dungeon_sense_collect(f->session, 1000.0f);
		levers = 0;
		mechanisms = 0;
		for (i = 0; i < kinds->len; i++) {
			LfSenseMark *mark = (LfSenseMark *)g_ptr_array_index(kinds, i);

			if (mark->kind == LF_SENSE_KIND_LEVER)
				levers++;
			if (mark->kind == LF_SENSE_KIND_MECHANISM)
				mechanisms++;
		}
		g_assert_cmpuint(levers, ==, 1);
		g_assert_cmpuint(mechanisms, ==, 2);
		g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SENSE_KIND, LF_SENSE_KIND_LEVER), ==, "lever");
	}
	/* a radius between the two finds the door only */
	{
		g_autoptr(GPtrArray) near = lf_dungeon_sense_collect(f->session, 3.5f);

		g_assert_cmpuint(near->len, ==, 1);
		g_assert_cmpint(((LfSenseMark *)g_ptr_array_index(near, 0))->kind, ==, LF_SENSE_KIND_DOOR);
	}

	/* cooling down: refused with the seconds left */
	g_assert_false(lf_dungeon_sense_pulse(sense, f->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "20"));
	g_clear_error(&error);

	/* the marks fade after their seconds, the cooldown runs on */
	lf_dungeon_sense_update(sense, f->session, 4.5);
	g_clear_pointer(&marks, g_ptr_array_unref);
	marks = lf_dungeon_sense_get_marks(sense);
	g_assert_cmpuint(marks->len, ==, 0);
	g_assert_cmpfloat_with_epsilon(lf_dungeon_sense_get_cooldown_left(sense), 15.5, EPS);
	lf_dungeon_sense_update(sense, f->session, 16.0);
	g_assert_cmpfloat_with_epsilon(lf_dungeon_sense_get_cooldown_left(sense), 0.0, EPS);
	g_assert_true(lf_dungeon_sense_pulse(sense, f->session, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(pulses, ==, 2);

	/* a new space clears the marks, not the cooldown */
	lf_hook_bus_emit_simple(lf_session_get_hooks(f->session), LF_HOOK_SPACE_CHANGED);
	g_clear_pointer(&marks, g_ptr_array_unref);
	marks = lf_dungeon_sense_get_marks(sense);
	g_assert_cmpuint(marks->len, ==, 0);
	g_assert_cmpfloat(lf_dungeon_sense_get_cooldown_left(sense), >, 0.0);
	/* a new game clears the cooldown too */
	lf_hook_bus_emit_simple(lf_session_get_hooks(f->session), LF_HOOK_NEW_GAME);
	g_assert_cmpfloat_with_epsilon(lf_dungeon_sense_get_cooldown_left(sense), 0.0, EPS);
}

static void
test_echo(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) echoes = NULL;
	g_autofree gchar *text = NULL;
	LfDungeonSense *sense;
	LfSceneObject *object;
	LfScene *scene;
	guint64 load_id;

	(void)data;
	enter_dungeon(f);
	load_id = add_objects(f);
	sense = lf_dungeon_sense_get_for_session(f->session);
	scene = lf_world_get_scene(lf_session_get_world(f->session));
	object = lf_scene_find_object(scene, load_id);
	g_assert_nonnull(object);

	/* off: the action system's links make no echo */
	{
		g_autoptr(LfHookEvent) event = lf_hook_event_new(LF_HOOK_ACTION_TRIGGERED);

		lf_hook_event_set_int(event, "load-id", (gint64)load_id);
		lf_hook_event_set_int(event, "chain-index", 1);
		lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
	}
	echoes = lf_dungeon_sense_get_echoes(sense);
	g_assert_cmpuint(echoes->len, ==, 0);
	g_clear_pointer(&echoes, g_ptr_array_unref);

	/* on: a link after the first marks what it moved; the first does not */
	g_object_set(lf_session_get_config(f->session), "explore-lever-echo", TRUE,
	             "explore-lever-echo-seconds", 3.0, NULL);
	{
		g_autoptr(LfHookEvent) first = lf_hook_event_new(LF_HOOK_ACTION_TRIGGERED);
		g_autoptr(LfHookEvent) moved = lf_hook_event_new(LF_HOOK_ACTION_TRIGGERED);

		lf_hook_event_set_int(first, "load-id", (gint64)load_id);
		lf_hook_event_set_int(first, "chain-index", 0);
		lf_hook_bus_emit(lf_session_get_hooks(f->session), first);
		echoes = lf_dungeon_sense_get_echoes(sense);
		g_assert_cmpuint(echoes->len, ==, 0);
		g_clear_pointer(&echoes, g_ptr_array_unref);
		lf_hook_event_set_int(moved, "load-id", (gint64)load_id);
		lf_hook_event_set_int(moved, "chain-index", 2);
		lf_hook_bus_emit(lf_session_get_hooks(f->session), moved);
		/* the same object again renews it */
		lf_hook_bus_emit(lf_session_get_hooks(f->session), moved);
	}
	echoes = lf_dungeon_sense_get_echoes(sense);
	g_assert_cmpuint(echoes->len, ==, 1);
	g_assert_cmpint(((LfSenseMark *)g_ptr_array_index(echoes, 0))->kind, ==, LF_SENSE_KIND_MOVED);
	g_assert_true(((LfSenseMark *)g_ptr_array_index(echoes, 0))->load_id == load_id);
	text = lf_dungeon_sense_describe_echo(sense, f->session);
	g_assert_nonnull(text);
	/* five metres east of the player */
	g_assert_true(g_str_has_prefix(text, "Something moved 5 m to the"));
	/* an unknown object makes none; the echo fades */
	g_assert_false(lf_dungeon_sense_echo(sense, f->session, G_GUINT64_CONSTANT(0xdead)));
	lf_dungeon_sense_update(sense, f->session, 3.5);
	g_clear_pointer(&echoes, g_ptr_array_unref);
	echoes = lf_dungeon_sense_get_echoes(sense);
	g_assert_cmpuint(echoes->len, ==, 0);
	g_clear_pointer(&text, g_free);
	text = lf_dungeon_sense_describe_echo(sense, f->session);
	g_assert_null(text);
}

/* --- lf.explore in Lua --- */

static void
test_script(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	static const gchar source[] =
		"local a = lf.explore.pin_add('Home', 100, 200)\n"
		"assert(a == 1)\n"
		"local b = lf.explore.pin_here('Entrance')\n"
		"assert(b == 2)\n"
		"assert(lf.explore.pins() == '1,2')\n"
		"assert(lf.explore.pin_count() == 2)\n"
		"assert(string.match(lf.explore.pin(b), '^Entrance\\t'))\n"
		"assert(lf.explore.pin_position(b) ~= nil)\n"
		"assert(lf.explore.pin_position(a) == nil)\n"
		"assert(lf.explore.pin_choose(b))\n"
		"assert(lf.explore.pin_chosen() == b)\n"
		"assert(lf.explore.pin_rename(a, 'Sentinel'))\n"
		"assert(lf.explore.pin_toggle(100, 200, 'x') == 0)\n"
		"assert(lf.explore.pin_count() == 1)\n"
		"assert(not pcall(lf.explore.pin_add, '', 1, 1))\n"
		"assert(not pcall(lf.explore.pin, 99))\n"
		"assert(lf.explore.way_out() ~= '')\n"
		"assert(lf.explore.pulse() ~= 'ok')\n"
		"lf.config_set('explore.sense-pulse', true)\n"
		"assert(lf.explore.pulse() == 'ok')\n"
		"assert(lf.explore.sense_marks() ~= '')\n"
		"assert(lf.explore.sense_left() > 0)\n"
		"assert(lf.explore.sense_cooldown() > 0)\n"
		"assert(lf.explore.echoes() == 0)\n"
		"assert(lf.explore.echo_text() == nil)\n"
		"assert(not pcall(lf.explore.pin_label))\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	enter_dungeon(f);
	add_objects(f);
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "explore.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(host, f->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/explore/pins/model", test_pins_model);
	g_test_add_func("/explore/pins/state", test_pins_state);
	g_test_add("/explore/pins/session", Fixture, NULL, fixture_setup, test_pins_session, fixture_teardown);
	g_test_add_func("/explore/way-out/grid", test_way_out_grid);
	g_test_add("/explore/way-out/session", Fixture, NULL, fixture_setup, test_way_out_session,
	           fixture_teardown);
	g_test_add("/explore/sense", Fixture, NULL, fixture_setup, test_sense, fixture_teardown);
	g_test_add("/explore/echo", Fixture, NULL, fixture_setup, test_echo, fixture_teardown);
	g_test_add("/explore/script", Fixture, NULL, fixture_setup, test_script, fixture_teardown);
	return g_test_run();
}

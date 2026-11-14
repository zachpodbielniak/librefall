/*
 * test-save.c - save games: LfSaveGame, world and action persistence,
 *               lf.save.*, --load and --list-saves (M3, U3.6)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a synthetic world (lf_ts_world_setup(), or the spaces world
 * with building interiors) and save directories inside the isolated
 * $XDG_DATA_HOME of each test.  The dungeon gets the interaction
 * fixture's action objects (lf_ti_fill_scene()) at every dungeon-enter,
 * so doors, locks and moving platforms are part of every round trip.
 *
 * The central check is the round trip: save A, change everything, load
 * A, save B; then A and B must hold the same state, section by section
 * (only what a session cannot rewind, its tick and wall clock, may
 * differ).  The comparison covers every subsystem: entities, loot, the
 * player entity, doors and actions, time and the world.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include <glib/gstdio.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-interact.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"

/* the tavern of lf_tb_rmb_interior(), building record 1 */
#define TAVERN (1)

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfSaveGame *save;      /* borrowed from the session */
	gchar      *dir;       /* saves.dir */
	guint       fill_id;   /* dungeon-enter handler adding the action objects */
} Fixture;

/* --- fixture --- */

/* dungeon-enter: the dungeon gets the interaction fixture's objects */
static gboolean
fill_dungeon(
	LfHookEvent *event,
	gpointer     user_data
){
	Fixture *f;
	LfScene *scene;

	(void)event;
	f = (Fixture *)user_data;
	if (f->session == NULL)
		return FALSE;
	scene = lf_world_get_scene(lf_session_get_world(f->session));
	if (scene != NULL && lf_scene_find_object(scene, lf_ti_load_id(LF_TI_DOOR)) == NULL)
		lf_ti_fill_scene(scene);
	return FALSE;
}

/* copies the summer archives as the winter ones (a new game is winter) */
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
		if (g_file_test(to, G_FILE_TEST_EXISTS))
			continue;
		g_assert_true(g_file_get_contents(from, &contents, &length, NULL));
		g_assert_true(g_file_set_contents(to, contents, (gssize)length, NULL));
	}
}

static void
fixture_init(
	Fixture  *f,
	gboolean  spaces
){
	f->dir = g_build_filename(g_get_user_data_dir(), "test-saves", NULL);
	lf_ts_world_setup(&f->world);
	if (spaces) {
		/* the spaces world: building interiors in the town */
		lf_td_rm_rf(f->world.arena2);
		g_clear_pointer(&f->world.arena2, g_free);
		f->world.arena2 = lf_tl_make_spaces_world(f->world.root);
		add_winter_textures(f->world.arena2);
		g_clear_object(&f->world.vfs);
		f->world.vfs = lf_vfs_new(f->world.arena2);
		g_object_set(f->world.config, "start-cell-x", LF_TS_TOWN_X,
		             "start-cell-y", LF_TS_TOWN_Y, NULL);
	}
	lf_tm_add_m3_data(f->world.arena2);
	g_object_set(f->world.config, "debug-seed", 7, "debug-fixed-dt", 1.0 / 60.0,
	             "saves-dir", f->dir, NULL);
	f->fill_id = lf_hook_bus_connect(f->world.hooks, LF_HOOK_DUNGEON_ENTER, fill_dungeon, f,
	                                 NULL, LF_HOOK_PRIORITY_DEFAULT);
	f->session = lf_ts_world_new_session(&f->world);
	f->save = lf_session_get_save_game(f->session);
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	fixture_init(f, FALSE);
}

static void
fixture_setup_spaces(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	fixture_init(f, TRUE);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	lf_hook_bus_disconnect(f->world.hooks, f->fill_id);
	lf_ts_world_teardown(&f->world);
	g_free(f->dir);
}

/* --- helpers --- */

/* a new game with the configured start (dungeon, or the town) */
static void
start_game(Fixture *f)
{
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
}

static LfWorld *
world_of(Fixture *f)
{
	return lf_session_get_world(f->session);
}

static LfActionSystem *
actions_of(Fixture *f)
{
	return lf_session_get_action_system(f->session);
}

/* the interaction fixture's object in the current dungeon scene */
static LfSceneObject *
ti(
	Fixture    *f,
	LfTiObject  which
){
	LfSceneObject *object;

	object = lf_ti_object(lf_world_get_scene(world_of(f)), which);
	g_assert_nonnull(object);
	return object;
}

static gchar *
slot_file(
	Fixture     *f,
	const gchar *slot
){
	g_autofree gchar *name = g_strconcat(slot, ".yaml", NULL);

	return g_build_filename(f->dir, name, NULL);
}

static void
save_ok(
	Fixture     *f,
	const gchar *slot
){
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_save_game_save(f->save, slot, LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
}

static void
load_ok(
	Fixture     *f,
	const gchar *slot
){
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_save_game_load(f->save, slot, &error));
	g_assert_no_error(error);
}

/* every section of a save file as name -> GVariant */
static GHashTable *
read_sections(const gchar *path)
{
	static const gchar * const names[] = {
		"header", "session", "time", "world", "player", "entities", "loot", "actions",
		"hooks", "sections", NULL
	};
	g_autoptr(LrgSaveContext) context = NULL;
	g_autoptr(GError) error = NULL;
	GHashTable *sections;
	guint i;

	context = lrg_save_context_new_from_file(path, &error);
	g_assert_no_error(error);
	sections = g_hash_table_new_full(g_str_hash, g_str_equal, NULL,
	                                 (GDestroyNotify)g_variant_unref);
	for (i = 0; names[i] != NULL; i++) {
		g_autoptr(GVariantType) type = NULL;
		const gchar *type_text;
		const gchar *text;
		GVariant *state;

		g_assert_true(lrg_save_context_enter_section(context, names[i]));
		type_text = lrg_save_context_read_string(context, "type", NULL);
		text = lrg_save_context_read_string(context, "state", NULL);
		g_assert_cmpstr(type_text, ==, "a{sv}");
		g_assert_nonnull(text);
		type = g_variant_type_new(type_text);
		state = g_variant_parse(type, text, NULL, NULL, &error);
		g_assert_no_error(error);
		g_hash_table_insert(sections, (gpointer)names[i], state);
		lrg_save_context_leave_section(context);
	}
	return sections;
}

static GVariant *
section(
	GHashTable  *sections,
	const gchar *name
){
	GVariant *state;

	state = (GVariant *)g_hash_table_lookup(sections, name);
	g_assert_nonnull(state);
	return state;
}

/* @dict without @keys (sorted, so equal dictionaries print equally) */
static GVariant *
without(
	GVariant            *dict,
	const gchar * const *keys
){
	GVariantBuilder builder;
	g_autoptr(GPtrArray) names = NULL;
	GVariantIter iter;
	const gchar *key;
	GVariant *value;
	guint i;

	names = g_ptr_array_new();
	g_variant_iter_init(&iter, dict);
	while (g_variant_iter_next(&iter, "{&sv}", &key, NULL))
		g_ptr_array_add(names, (gpointer)key);
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	for (i = 0; i < names->len; i++) {
		key = (const gchar *)g_ptr_array_index(names, i);
		if (keys != NULL && g_strv_contains(keys, key))
			continue;
		value = g_variant_lookup_value(dict, key, NULL);
		g_variant_builder_add(&builder, "{sv}", key, value);
		g_variant_unref(value);
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* asserts equal states, printing both on a mismatch */
static void
assert_same(
	const gchar         *what,
	GVariant            *a,
	GVariant            *b,
	const gchar * const *ignored
){
	g_autoptr(GVariant) x = NULL;
	g_autoptr(GVariant) y = NULL;

	x = without(a, ignored);
	y = without(b, ignored);
	if (!g_variant_equal(x, y)) {
		g_autofree gchar *px = g_variant_print(x, TRUE);
		g_autofree gchar *py = g_variant_print(y, TRUE);

		g_error("%s differs:\n  %s\n  %s", what, px, py);
	}
}

/*
 * assert_same_saves:
 * The round trip check.  The header's slot, kind, description and wall
 * clock and the session's tick and simulated time cannot match; with
 * @exterior the engine feet differ by the floating origin (the map
 * pixel offset is compared instead).
 */
static void
assert_same_saves(
	Fixture     *f,
	const gchar *slot_a,
	const gchar *slot_b,
	gboolean     exterior
){
	static const gchar * const header_volatile[] = {
		"slot", "kind", "description", "real-time", NULL
	};
	static const gchar * const session_volatile[] = { "tick", "time", NULL };
	static const gchar * const exterior_player[] = { "feet", NULL };
	static const gchar * const sections[] = {
		"time", "world", "entities", "loot", "actions", "hooks", "sections", NULL
	};
	g_autoptr(GHashTable) a = NULL;
	g_autoptr(GHashTable) b = NULL;
	g_autofree gchar *path_a = NULL;
	g_autofree gchar *path_b = NULL;
	guint i;

	path_a = slot_file(f, slot_a);
	path_b = slot_file(f, slot_b);
	a = read_sections(path_a);
	b = read_sections(path_b);

	assert_same("header", section(a, "header"), section(b, "header"), header_volatile);
	assert_same("session", section(a, "session"), section(b, "session"), session_volatile);
	assert_same("player", section(a, "player"), section(b, "player"),
	            exterior ? exterior_player : NULL);
	for (i = 0; sections[i] != NULL; i++)
		assert_same(sections[i], section(a, sections[i]), section(b, sections[i]), NULL);
}

static void
assert_vec3_near(
	const gfloat *a,
	const gfloat *b,
	gfloat        epsilon
){
	g_assert_cmpfloat_with_epsilon(a[0], b[0], epsilon);
	g_assert_cmpfloat_with_epsilon(a[1], b[1], epsilon);
	g_assert_cmpfloat_with_epsilon(a[2], b[2], epsilon);
}

/* the feet relative to the origin of the map pixel under them */
static void
exterior_offset(
	Fixture *f,
	gint    *map_x,
	gint    *map_y,
	gfloat  *offset
){
	LfStreamingPlan *plan;
	gfloat feet[3];
	gfloat origin[3];

	plan = lf_overworld_get_streaming_plan(lf_world_get_overworld(world_of(f)));
	lf_session_get_player_position(f->session, feet);
	lf_streaming_plan_engine_to_map_pixel(plan, feet, map_x, map_y);
	lf_streaming_plan_get_map_pixel_origin(plan, *map_x, *map_y, origin);
	offset[0] = feet[0] - origin[0];
	offset[1] = feet[1] - origin[1];
	offset[2] = feet[2] - origin[2];
}

/*
 * dungeon_actions:
 * Puts the dungeon's action objects into a state far from the built
 * one: DOOR open, LOCKED_DOOR relocked to 3 without being touched, the
 * LEVER chain running (PLATFORM and BRIDGE mid-move, VAULT_DOOR mid
 * swing), the RIDDLE untouched.
 */
static void
dungeon_actions(Fixture *f)
{
	g_autoptr(GError) error = NULL;
	LfActionSystem *actions;

	actions = actions_of(f);
	g_assert_true(lf_action_system_toggle_door(actions, ti(f, LF_TI_DOOR), &error));
	g_assert_no_error(error);
	lf_action_system_update(actions, 10.0f);
	g_assert_true(lf_action_system_is_open(actions, ti(f, LF_TI_DOOR)));

	lf_action_system_set_door_lock(actions, ti(f, LF_TI_LOCKED_DOOR), 3);

	g_assert_true(lf_action_system_receive(actions, ti(f, LF_TI_LEVER), LF_ACTION_TRIGGER_DIRECT,
	                                       &error));
	g_assert_no_error(error);
	lf_action_system_update(actions, 0.25f);
	g_assert_true(lf_action_system_is_moving(actions, ti(f, LF_TI_PLATFORM)));
}

/* the pose an object rests in at the end of its PLATFORM move: +1.6 Y */
static void
assert_platform_at_end(Fixture *f)
{
	LfTransform start;
	LfTransform now;

	lf_scene_object_get_start_transform(ti(f, LF_TI_PLATFORM), &start);
	lf_scene_object_get_transform(ti(f, LF_TI_PLATFORM), &now);
	g_assert_cmpfloat_with_epsilon(now.m[13] - start.m[13], 1.6f, 1e-4f);
	g_assert_false(lf_action_system_is_moving(actions_of(f), ti(f, LF_TI_PLATFORM)));
}

/* --- the round trips --- */

/*
 * A dungeon save: position, look, time, quests and the action objects
 * all come back after leaving the dungeon and changing everything.
 */
static void
test_round_trip_dungeon(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *key_after = NULL;
	const gchar * const *quests;
	LfWorldTime *clock;
	gfloat feet[3];
	gfloat feet_after[3];
	gfloat yaw;
	gfloat pitch;
	guint64 seconds;

	(void)data;
	start_game(f);
	g_assert_cmpint(lf_world_get_space(world_of(f)), ==, LF_SPACE_DUNGEON);
	g_assert_true(lf_session_run_headless(f->session, 5, &error));
	g_assert_no_error(error);

	/* --- a state worth saving --- */
	lf_session_get_player_position(f->session, feet);
	feet[0] += 1.25f;
	feet[2] -= 0.75f;
	lf_session_teleport_player(f->session, feet);
	lf_session_set_player_look(f->session, 33.0f, -12.5f);
	clock = lf_session_get_world_time(f->session);
	lf_world_time_from_seconds(clock, lf_world_time_to_seconds(clock) + 7 * 3600 + 17);
	seconds = lf_world_time_to_seconds(clock);
	lf_session_add_pending_quest(f->session, "_TESTQ_");
	dungeon_actions(f);
	key = lf_world_get_space_key(world_of(f));

	save_ok(f, "round-trip");
	path = slot_file(f, "round-trip");
	g_assert_true(g_file_test(path, G_FILE_TEST_IS_REGULAR));

	/* --- change everything: leave, move, turn, wait, forget --- */
	g_assert_true(lf_world_exit_interior(world_of(f), &error));
	g_assert_no_error(error);
	g_assert_true(lf_session_run_headless(f->session, 3, &error));
	lf_session_set_player_look(f->session, 200.0f, 40.0f);
	lf_world_time_from_seconds(clock, seconds + 99999);
	lf_session_clear_pending_quests(f->session);
	g_assert_cmpint(lf_world_get_space(world_of(f)), ==, LF_SPACE_EXTERIOR);

	/* --- back --- */
	load_ok(f, "round-trip");
	g_assert_false(lf_save_game_is_loading(f->save));
	g_assert_cmpint(lf_world_get_space(world_of(f)), ==, LF_SPACE_DUNGEON);
	key_after = lf_world_get_space_key(world_of(f));
	g_assert_cmpstr(key_after, ==, key);
	lf_session_get_player_position(f->session, feet_after);
	g_assert_cmpmem(feet_after, sizeof(feet_after), feet, sizeof(feet));
	lf_session_get_player_look(f->session, &yaw, &pitch);
	g_assert_cmpfloat(yaw, ==, 33.0f);
	g_assert_cmpfloat(pitch, ==, -12.5f);
	g_assert_cmpuint(lf_world_time_to_seconds(clock), ==, seconds);
	quests = lf_session_get_pending_quests(f->session);
	g_assert_true(g_strv_contains(quests, "_TESTQ_"));

	/* the doors and platforms as they were left, moves finished */
	g_assert_true(lf_action_system_is_open(actions_of(f), ti(f, LF_TI_DOOR)));
	g_assert_cmpint(lf_action_system_get_door_lock(actions_of(f), ti(f, LF_TI_LOCKED_DOOR)), ==, 3);
	g_assert_true(lf_action_system_is_open(actions_of(f), ti(f, LF_TI_VAULT_DOOR)));
	g_assert_cmpint(lf_action_system_get_door_lock(actions_of(f), ti(f, LF_TI_VAULT_DOOR)), ==, 0);
	g_assert_cmpuint(lf_action_system_get_activation_count(actions_of(f), ti(f, LF_TI_LEVER)), ==, 1);
	g_assert_cmpuint(lf_action_system_get_moving_count(actions_of(f)), ==, 0);
	assert_platform_at_end(f);
	g_assert_false(lf_action_system_is_open(actions_of(f), ti(f, LF_TI_EXIT_DOOR)));

	/* the riddle was never touched */
	g_assert_cmpuint(lf_action_system_get_activation_count(actions_of(f), ti(f, LF_TI_RIDDLE)), ==, 0);

	/* --- identical when saved again --- */
	save_ok(f, "round-trip-2");
	assert_same_saves(f, "round-trip", "round-trip-2", FALSE);

	/* and the game runs on from there */
	g_assert_true(lf_session_run_headless(f->session, 5, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world_of(f)), ==, LF_SPACE_DUNGEON);
}

/*
 * An exterior save: the floating origin differs between runs, so the
 * position comes back relative to the map pixel it was in.
 */
static void
test_round_trip_exterior(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gfloat feet[3];
	gfloat offset[3];
	gfloat offset_after[3];
	gint x;
	gint y;
	gint x_after;
	gint y_after;

	(void)data;
	start_game(f);
	g_assert_true(lf_world_exit_interior(world_of(f), &error));
	g_assert_no_error(error);
	g_assert_true(lf_session_run_headless(f->session, 3, &error));
	lf_session_get_player_position(f->session, feet);
	feet[0] += 6.5f;
	feet[2] += 3.0f;
	lf_session_teleport_player(f->session, feet);
	lf_session_set_player_look(f->session, 90.0f, 5.0f);
	exterior_offset(f, &x, &y, offset);

	save_ok(f, "outside");

	/* elsewhere: another pixel, then some streaming */
	g_assert_true(lf_world_teleport_map_pixel(world_of(f), LF_TS_TOWN_X, LF_TS_TOWN_Y - 3,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_session_run_headless(f->session, 3, &error));

	load_ok(f, "outside");
	g_assert_cmpint(lf_world_get_space(world_of(f)), ==, LF_SPACE_EXTERIOR);
	exterior_offset(f, &x_after, &y_after, offset_after);
	g_assert_cmpint(x_after, ==, x);
	g_assert_cmpint(y_after, ==, y);
	assert_vec3_near(offset_after, offset, 1e-3f);

	save_ok(f, "outside-2");
	assert_same_saves(f, "outside", "outside-2", TRUE);
}

/*
 * An interior save keeps the way back out: leaving the loaded interior
 * arrives where leaving the original one did.
 */
static void
test_round_trip_interior(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfLocation) town = NULL;
	LfBuildingKey key;
	LfArrivalPoint arrival;
	gfloat expected[3];
	gfloat got[3];
	gfloat inside[3];
	gfloat inside_after[3];
	gint x;
	gint y;
	gint x_after;
	gint y_after;
	gint building_type;

	(void)data;
	start_game(f);
	g_assert_cmpint(lf_world_get_space(world_of(f)), ==, LF_SPACE_EXTERIOR);
	g_assert_true(lf_session_run_headless(f->session, 2, &error));
	town = lf_location_ref(lf_world_get_location(world_of(f)));
	g_assert_cmpstr(lf_location_get_name(town), ==, LF_TS_TOWN_NAME);

	g_assert_true(lf_world_enter_building(world_of(f), town, 0, 0, TAVERN, -1, &error));
	g_assert_no_error(error);
	lf_session_get_player_position(f->session, inside);
	inside[0] += 0.5f;
	lf_session_teleport_player(f->session, inside);
	save_ok(f, "tavern");

	/* where leaving leads, in pixel terms */
	g_assert_true(lf_world_exit_interior(world_of(f), &error));
	g_assert_no_error(error);
	exterior_offset(f, &x, &y, expected);

	/* elsewhere, then the tavern again from the save */
	g_assert_true(lf_world_teleport_map_pixel(world_of(f), LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y + 2,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	load_ok(f, "tavern");
	g_assert_cmpint(lf_world_get_space(world_of(f)), ==, LF_SPACE_INTERIOR);
	g_assert_true(lf_world_get_interior(world_of(f), &key, &building_type));
	g_assert_cmpuint(key.block_x, ==, 0);
	g_assert_cmpuint(key.block_y, ==, 0);
	g_assert_cmpuint(key.record, ==, TAVERN);
	lf_session_get_player_position(f->session, inside_after);
	g_assert_cmpmem(inside_after, sizeof(inside_after), inside, sizeof(inside));

	save_ok(f, "tavern-2");
	assert_same_saves(f, "tavern", "tavern-2", FALSE);

	/* the saved way back out */
	g_assert_true(lf_world_exit_interior(world_of(f), &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world_of(f), &arrival));
	exterior_offset(f, &x_after, &y_after, got);
	g_assert_cmpint(x_after, ==, x);
	g_assert_cmpint(y_after, ==, y);
	assert_vec3_near(got, expected, 1e-3f);
}

/* --- hooks and signals --- */

typedef struct {
	guint  saves;
	guint  written;
	guint  loads;
	gchar *written_slot;
	gchar *written_kind;
	gchar *written_path;
	gchar *written_description;
	gchar *load_slot;
	gchar *load_kind;
	gchar *load_note;
	gint64 load_count;
	gboolean load_flag;
	gdouble load_ratio;
	guint  signal_saved;
	guint  signal_loaded;
} HookLog;

static gboolean
on_save_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	HookLog *log;

	log = (HookLog *)user_data;
	log->saves++;
	g_assert_nonnull(lf_hook_event_get_string(event, "slot"));
	lf_hook_event_set_string(event, "note", "remember me");
	lf_hook_event_set_int(event, "count", 42);
	lf_hook_event_set_boolean(event, "flag", TRUE);
	lf_hook_event_set_double(event, "ratio", 0.25);
	/* the save's own fields are not stored as handler fields */
	lf_hook_event_set_string(event, "kind", "tampered");
	return FALSE;
}

static gboolean
on_written_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	HookLog *log;

	log = (HookLog *)user_data;
	log->written++;
	g_free(log->written_slot);
	g_free(log->written_kind);
	g_free(log->written_path);
	g_free(log->written_description);
	log->written_slot = g_strdup(lf_hook_event_get_string(event, "slot"));
	log->written_kind = g_strdup(lf_hook_event_get_string(event, "kind"));
	log->written_path = g_strdup(lf_hook_event_get_string(event, "path"));
	log->written_description = g_strdup(lf_hook_event_get_string(event, "description"));
	return FALSE;
}

static gboolean
on_load_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	HookLog *log;

	log = (HookLog *)user_data;
	log->loads++;
	g_free(log->load_slot);
	g_free(log->load_kind);
	g_free(log->load_note);
	log->load_slot = g_strdup(lf_hook_event_get_string(event, "slot"));
	log->load_kind = g_strdup(lf_hook_event_get_string(event, "kind"));
	log->load_note = g_strdup(lf_hook_event_get_string(event, "note"));
	log->load_count = lf_hook_event_get_int(event, "count", -1);
	log->load_flag = lf_hook_event_get_boolean(event, "flag", FALSE);
	log->load_ratio = lf_hook_event_get_double(event, "ratio", -1.0);
	return FALSE;
}

static void
on_saved_signal(
	LfSaveGame  *save,
	const gchar *slot,
	gpointer     user_data
){
	(void)save;
	g_assert_cmpstr(slot, ==, "hooked");
	((HookLog *)user_data)->signal_saved++;
}

static void
on_loaded_signal(
	LfSaveGame  *save,
	const gchar *slot,
	gpointer     user_data
){
	(void)save;
	g_assert_cmpstr(slot, ==, "hooked");
	((HookLog *)user_data)->signal_loaded++;
}

static void
test_hooks(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	HookLog log;
	guint ids[3];
	guint i;

	(void)data;
	memset(&log, 0, sizeof(log));
	ids[0] = lf_hook_bus_connect(f->world.hooks, LF_HOOK_SAVE, on_save_hook, &log, NULL, 0);
	ids[1] = lf_hook_bus_connect(f->world.hooks, LF_HOOK_SAVE_SLOT_WRITTEN, on_written_hook,
	                             &log, NULL, 0);
	ids[2] = lf_hook_bus_connect(f->world.hooks, LF_HOOK_LOAD, on_load_hook, &log, NULL, 0);
	g_signal_connect(f->save, "saved", G_CALLBACK(on_saved_signal), &log);
	g_signal_connect(f->save, "loaded", G_CALLBACK(on_loaded_signal), &log);

	start_game(f);
	g_assert_true(lf_save_game_save(f->save, "hooked", LF_SAVE_KIND_MANUAL, "My Hooked Save",
	                                &error));
	g_assert_no_error(error);
	path = slot_file(f, "hooked");
	g_assert_cmpuint(log.saves, ==, 1);
	g_assert_cmpuint(log.written, ==, 1);
	g_assert_cmpstr(log.written_slot, ==, "hooked");
	g_assert_cmpstr(log.written_kind, ==, "manual");
	g_assert_cmpstr(log.written_path, ==, path);
	g_assert_cmpstr(log.written_description, ==, "My Hooked Save");
	g_assert_cmpuint(log.signal_saved, ==, 1);
	g_assert_cmpuint(log.loads, ==, 0);

	load_ok(f, "hooked");
	g_assert_cmpuint(log.loads, ==, 1);
	g_assert_cmpuint(log.signal_loaded, ==, 1);
	g_assert_cmpstr(log.load_slot, ==, "hooked");
	g_assert_cmpstr(log.load_kind, ==, "manual");
	g_assert_cmpstr(log.load_note, ==, "remember me");
	g_assert_cmpint(log.load_count, ==, 42);
	g_assert_true(log.load_flag);
	g_assert_cmpfloat(log.load_ratio, ==, 0.25);

	/* a failed load fires nothing */
	g_assert_false(lf_save_game_load(f->save, "missing", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_cmpuint(log.loads, ==, 1);
	g_assert_cmpuint(log.signal_loaded, ==, 1);

	for (i = 0; i < G_N_ELEMENTS(ids); i++)
		lf_hook_bus_disconnect(f->world.hooks, ids[i]);
	g_free(log.written_slot);
	g_free(log.written_kind);
	g_free(log.written_path);
	g_free(log.written_description);
	g_free(log.load_slot);
	g_free(log.load_kind);
	g_free(log.load_note);
}

/* --- quicksave, quickload, autosave --- */

/* counts space-changed hooks while a load runs */
static gboolean
count_while_loading(
	LfHookEvent *event,
	gpointer     user_data
){
	Fixture *f;

	(void)event;
	f = (Fixture *)user_data;
	g_assert_true(lf_save_game_is_loading(f->save));
	return FALSE;
}

static void
test_quick_and_auto(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) slots = NULL;
	g_autoptr(LfLocation) dungeon = NULL;
	gfloat feet[3];
	gfloat after[3];
	guint id;

	(void)data;

	/* nothing to load yet; nothing to save before a game */
	g_assert_false(lf_save_game_quickload(f->save, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_save_game_quicksave(f->save, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	/* a new game (from no space) does not autosave */
	start_game(f);
	g_assert_false(lf_save_game_slot_exists(f->save, LF_SAVE_AUTO_SLOT));
	dungeon = lf_location_ref(lf_world_get_location(world_of(f)));

	/* quicksave, wander, quickload */
	g_assert_true(lf_save_game_quicksave(f->save, &error));
	g_assert_no_error(error);
	g_assert_true(lf_save_game_slot_exists(f->save, LF_SAVE_QUICK_SLOT));
	lf_session_get_player_position(f->session, feet);
	after[0] = feet[0] + 3.0f;
	after[1] = feet[1];
	after[2] = feet[2];
	lf_session_teleport_player(f->session, after);
	g_assert_true(lf_save_game_quickload(f->save, &error));
	g_assert_no_error(error);
	lf_session_get_player_position(f->session, after);
	g_assert_cmpmem(after, sizeof(after), feet, sizeof(feet));

	/* a player-caused transition autosaves (not during a load) */
	g_assert_true(lf_world_exit_interior(world_of(f), &error));
	g_assert_no_error(error);
	g_assert_true(lf_save_game_slot_exists(f->save, LF_SAVE_AUTO_SLOT));
	slots = lf_save_game_list_slots(f->save, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(slots->len, ==, 2);
	g_assert_cmpstr(((LfSaveSlotInfo *)g_ptr_array_index(slots, 0))->slot, ==, LF_SAVE_AUTO_SLOT);
	g_assert_cmpint(((LfSaveSlotInfo *)g_ptr_array_index(slots, 0))->kind, ==, LF_SAVE_KIND_AUTO);
	g_assert_cmpint(((LfSaveSlotInfo *)g_ptr_array_index(slots, 0))->space, ==, LF_SPACE_EXTERIOR);
	g_assert_cmpstr(((LfSaveSlotInfo *)g_ptr_array_index(slots, 1))->description, ==, "Quicksave");

	/* loading (a transition) does not rewrite the autosave */
	g_assert_true(lf_save_game_delete_slot(f->save, LF_SAVE_AUTO_SLOT, &error));
	g_assert_no_error(error);
	id = lf_hook_bus_connect(f->world.hooks, LF_HOOK_SPACE_CHANGED, count_while_loading, f,
	                         NULL, 0);
	g_assert_true(lf_save_game_quickload(f->save, &error));
	g_assert_no_error(error);
	lf_hook_bus_disconnect(f->world.hooks, id);
	g_assert_false(lf_save_game_slot_exists(f->save, LF_SAVE_AUTO_SLOT));

	/* saves.autosave-on-transition off: transitions do not autosave */
	g_object_set(f->world.config, "saves-autosave-on-transition", FALSE, NULL);
	g_assert_true(lf_world_exit_interior(world_of(f), &error));
	g_assert_false(lf_save_game_slot_exists(f->save, LF_SAVE_AUTO_SLOT));

	/* saves.autosave off: autosave succeeds without writing */
	g_object_set(f->world.config, "saves-autosave-on-transition", TRUE, "saves-autosave", FALSE,
	             NULL);
	g_assert_true(lf_world_enter_dungeon(world_of(f), dungeon, TRUE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_save_game_autosave(f->save, &error));
	g_assert_no_error(error);
	g_assert_false(lf_save_game_slot_exists(f->save, LF_SAVE_AUTO_SLOT));

	/* on: written on demand */
	g_object_set(f->world.config, "saves-autosave", TRUE, NULL);
	g_assert_true(lf_save_game_autosave(f->save, &error));
	g_assert_true(lf_save_game_slot_exists(f->save, LF_SAVE_AUTO_SLOT));
}

/* --- the action system remembers spaces --- */

static void
test_actions_remembered_spaces(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfLocation) dungeon = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) records = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *door_id = NULL;
	g_autoptr(GVariant) door = NULL;
	LfTransform start;
	LfTransform now;
	gboolean open;
	gint32 lock;

	(void)data;
	start_game(f);
	dungeon = lf_location_ref(lf_world_get_location(world_of(f)));
	key = lf_world_get_space_key(world_of(f));
	dungeon_actions(f);

	/* leave and come back: the dungeon is as left (moves finished) */
	g_assert_true(lf_world_exit_interior(world_of(f), &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_dungeon(world_of(f), dungeon, TRUE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_action_system_is_open(actions_of(f), ti(f, LF_TI_DOOR)));
	g_assert_cmpint(lf_action_system_get_door_lock(actions_of(f), ti(f, LF_TI_LOCKED_DOOR)), ==, 3);
	assert_platform_at_end(f);

	/* the state: space key -> load id -> record */
	state = lf_action_system_save_state(actions_of(f), key);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));
	records = g_variant_lookup_value(state, key, G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(records);
	door_id = g_strdup_printf("%" G_GUINT64_FORMAT, lf_ti_load_id(LF_TI_DOOR));
	door = g_variant_lookup_value(records, door_id, G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(door);
	g_assert_true(g_variant_lookup(door, "door-open", "b", &open));
	g_assert_true(open);
	g_assert_true(g_variant_lookup(door, "lock-level", "i", &lock));
	g_assert_cmpint(lock, ==, 0);

	/* a bad state changes nothing */
	bad = g_variant_ref_sink(g_variant_new_parsed(
		"{%s: <{'not-a-load-id': <{'door-open': <true>}>}>}", key));
	g_assert_false(lf_action_system_restore_state(actions_of(f), bad, key, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new_parsed(
		"{%s: <{%s: <{'door-open': <'yes'>}>}>}", key, door_id));
	g_assert_false(lf_action_system_restore_state(actions_of(f), bad, key, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new_parsed("{%s: <42>}", key));
	g_assert_false(lf_action_system_restore_state(actions_of(f), bad, key, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new_int32(1));
	g_assert_false(lf_action_system_restore_state(actions_of(f), bad, key, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_action_system_is_open(actions_of(f), ti(f, LF_TI_DOOR)));
	assert_platform_at_end(f);

	/* an empty state reverts the scene to its built state and forgets */
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new("a{sv}", NULL));
	g_assert_true(lf_action_system_restore_state(actions_of(f), bad, key, &error));
	g_assert_no_error(error);
	g_assert_false(lf_action_system_is_open(actions_of(f), ti(f, LF_TI_DOOR)));
	g_assert_cmpint(lf_action_system_get_door_lock(actions_of(f), ti(f, LF_TI_LOCKED_DOOR)), ==, 7);
	lf_scene_object_get_start_transform(ti(f, LF_TI_PLATFORM), &start);
	lf_scene_object_get_transform(ti(f, LF_TI_PLATFORM), &now);
	g_assert_cmpmem(now.m, sizeof(now.m), start.m, sizeof(start.m));

	/* the full state again: back as saved */
	g_assert_true(lf_action_system_restore_state(actions_of(f), state, key, &error));
	g_assert_no_error(error);
	g_assert_true(lf_action_system_is_open(actions_of(f), ti(f, LF_TI_DOOR)));
	assert_platform_at_end(f);

	/* the doors can still be used afterwards */
	g_assert_true(lf_action_system_toggle_door(actions_of(f), ti(f, LF_TI_DOOR), &error));
	g_assert_no_error(error);
	lf_action_system_update(actions_of(f), 10.0f);
	g_assert_false(lf_action_system_is_open(actions_of(f), ti(f, LF_TI_DOOR)));
}

/* a trip to another map pixel forgets the dungeon (DFU PlayerGPS's
 * ClearSceneCache): it is built afresh on the next visit */
static void
test_actions_forgotten_after_trip(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfLocation) dungeon = NULL;
	LfTransform start;
	LfTransform now;

	(void)data;
	start_game(f);
	dungeon = lf_location_ref(lf_world_get_location(world_of(f)));
	dungeon_actions(f);

	/* out, a trip to another pixel and back: the dungeon as built */
	g_assert_true(lf_world_exit_interior(world_of(f), &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_teleport_map_pixel(world_of(f), LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y + 2,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_dungeon(world_of(f), dungeon, TRUE, &error));
	g_assert_no_error(error);
	g_assert_false(lf_action_system_is_open(actions_of(f), ti(f, LF_TI_DOOR)));
	g_assert_cmpint(lf_action_system_get_door_lock(actions_of(f), ti(f, LF_TI_LOCKED_DOOR)), ==, 7);
	lf_scene_object_get_start_transform(ti(f, LF_TI_PLATFORM), &start);
	lf_scene_object_get_transform(ti(f, LF_TI_PLATFORM), &now);
	g_assert_cmpmem(now.m, sizeof(now.m), start.m, sizeof(start.m));
}

/* --- world state --- */

static void
test_world_state(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	const gchar *text;
	LfScene *scene;
	gint32 x;
	gint32 y;
	gboolean has_return;
	guint i;
	const gchar *bad_states[] = {
		"{'space': <'none'>, 'map-x': <101>, 'map-y': <200>}",
		"{'space': <'sky'>, 'map-x': <101>, 'map-y': <200>}",
		"{'space': <'dungeon'>, 'map-y': <200>}",
		"{'space': <'dungeon'>, 'map-x': <'101'>, 'map-y': <200>}",
		"{'space': <'dungeon'>, 'map-x': <50>, 'map-y': <50>}",
		"{'space': <'interior'>, 'map-x': <101>, 'map-y': <200>}",
		"{'space': <'interior'>, 'map-x': <100>, 'map-y': <200>, 'block-x': <-1>, "
		"'block-y': <0>, 'record': <1>}",
		"{'space': <'interior'>, 'map-x': <100>, 'map-y': <200>, 'block-x': <0>, "
		"'block-y': <0>, 'record': <1>, 'has-return': <true>, 'return-map-x': <100>}",
		"{'space': <'dungeon'>, 'map-x': <100>, 'map-y': <200>}",
	};

	(void)data;
	start_game(f);
	state = lf_world_save_state(world_of(f));
	g_assert_true(g_variant_lookup(state, "space", "&s", &text));
	g_assert_cmpstr(text, ==, "dungeon");
	g_assert_true(g_variant_lookup(state, "space-key", "&s", &text));
	g_assert_cmpstr(text, ==, "dungeon:101,200");
	g_assert_true(g_variant_lookup(state, "map-x", "i", &x));
	g_assert_true(g_variant_lookup(state, "map-y", "i", &y));
	g_assert_cmpint(x, ==, LF_TS_DUNGEON_X);
	g_assert_cmpint(y, ==, LF_TS_DUNGEON_Y);
	g_assert_true(g_variant_lookup(state, "location-name", "&s", &text));
	g_assert_cmpstr(text, ==, LF_TS_DUNGEON_NAME);
	g_assert_true(g_variant_lookup(state, "has-return", "b", &has_return));
	g_assert_false(has_return);

	/* every bad state fails before anything changes */
	scene = lf_world_get_scene(world_of(f));
	for (i = 0; i < G_N_ELEMENTS(bad_states); i++) {
		bad = g_variant_ref_sink(g_variant_new_parsed(bad_states[i]));
		g_assert_false(lf_world_restore_state(world_of(f), bad, &error));
		g_assert_nonnull(error);
		g_assert_true(error->domain == LF_ERROR);
		g_clear_error(&error);
		g_clear_pointer(&bad, g_variant_unref);
		g_assert_true(lf_world_get_scene(world_of(f)) == scene);
		g_assert_cmpint(lf_world_get_space(world_of(f)), ==, LF_SPACE_DUNGEON);
	}
	bad = g_variant_ref_sink(g_variant_new_int32(3));
	g_assert_false(lf_world_restore_state(world_of(f), bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* the exterior through its own state */
	g_assert_true(lf_world_exit_interior(world_of(f), &error));
	g_assert_no_error(error);
	g_clear_pointer(&state, g_variant_unref);
	state = lf_world_save_state(world_of(f));
	g_assert_true(lf_world_teleport_map_pixel(world_of(f), LF_TS_TOWN_X, LF_TS_TOWN_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_true(lf_world_restore_state(world_of(f), state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world_of(f)), ==, LF_SPACE_EXTERIOR);
	g_assert_true(lf_world_get_map_pixel(world_of(f), (gint *)&x, (gint *)&y));
	g_assert_cmpint(x, ==, LF_TS_DUNGEON_X);
	g_assert_cmpint(y, ==, LF_TS_DUNGEON_Y);
}

/* --- refusals and failed loads --- */

/* writes a save file of the given sections (name -> GVariant text) */
static void
write_file(
	const gchar         *path,
	guint                version,
	const gchar * const *names,
	GVariant           **states
){
	g_autoptr(LrgSaveContext) context = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	context = lrg_save_context_new_for_save();
	lrg_save_context_set_version(context, version);
	for (i = 0; names[i] != NULL; i++) {
		g_autofree gchar *text = NULL;

		lrg_save_context_begin_section(context, names[i]);
		lrg_save_context_write_string(context, "type", g_variant_get_type_string(states[i]));
		text = g_variant_print(states[i], TRUE);
		lrg_save_context_write_string(context, "state", text);
		lrg_save_context_end_section(context);
	}
	g_assert_true(lrg_save_context_to_file(context, path, &error));
	g_assert_no_error(error);
}

/* a copy of @slot's sections with @section replaced, as slot @out */
static void
write_variant(
	Fixture     *f,
	const gchar *slot,
	const gchar *out,
	guint        version,
	const gchar *replace,
	GVariant    *with
){
	static const gchar * const names[] = {
		"header", "session", "time", "world", "player", "entities", "loot", "actions",
		"hooks", "sections", NULL
	};
	g_autoptr(GHashTable) sections = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *out_path = NULL;
	GVariant *states[G_N_ELEMENTS(names)];
	const gchar *kept[G_N_ELEMENTS(names)];
	guint n;
	guint i;

	path = slot_file(f, slot);
	out_path = slot_file(f, out);
	sections = read_sections(path);
	n = 0;
	for (i = 0; names[i] != NULL; i++) {
		if (g_strcmp0(names[i], replace) == 0) {
			if (with == NULL)
				continue;
			states[n] = with;
		} else {
			states[n] = section(sections, names[i]);
		}
		kept[n] = names[i];
		n++;
	}
	kept[n] = NULL;
	write_file(out_path, version, kept, states);
}

/* a mod section whose load fails, to make phase 2 fail */
static GVariant *
failing_save(
	gpointer   user_data,
	GError   **error
){
	(void)user_data;
	(void)error;
	return g_variant_new_string("payload");
}

static gboolean
failing_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	(void)state;
	(void)user_data;
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "refused on purpose");
	return FALSE;
}

static void
test_load_errors(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) header = NULL;
	g_autoptr(GVariant) world = NULL;
	g_autoptr(GVariant) typed = NULL;
	g_autofree gchar *garbage = NULL;
	g_autofree gchar *key_before = NULL;
	g_autofree gchar *key_after = NULL;
	gfloat before[3];
	gfloat moved[3];
	gfloat after[3];
	guint64 ticks;
	guint i;
	static const struct {
		const gchar *slot;
		gint         code;
	} broken[] = {
		{ "missing", LF_ERROR_NOT_FOUND },
		{ "garbage", LF_ERROR_INVALID_DATA },
		{ "newer-file", LF_ERROR_INCOMPATIBLE },
		{ "newer-header", LF_ERROR_INCOMPATIBLE },
		{ "no-world", LF_ERROR_INVALID_DATA },
		{ "typed-world", LF_ERROR_INVALID_DATA },
		{ "lost-world", LF_ERROR_NOT_FOUND },
		{ "bad-name/x", LF_ERROR_CONFIG }
	};

	(void)data;

	/* --- refusals of the save itself --- */
	g_assert_false(lf_save_game_save(f->save, "early", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	start_game(f);
	g_assert_false(lf_save_game_save(f->save, "../escape", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	save_ok(f, "good");

	/* --- broken files, built from the good one --- */
	garbage = slot_file(f, "garbage");
	g_assert_true(g_file_set_contents(garbage, "header: [this is: not\n  - a save", -1, NULL));
	write_variant(f, "good", "newer-file", LF_SAVE_FORMAT_VERSION + 1, NULL, NULL);
	header = g_variant_ref_sink(g_variant_new_parsed(
		"{'slot': <'newer-header'>, 'format-version': <@u 99>}"));
	write_variant(f, "good", "newer-header", LF_SAVE_FORMAT_VERSION, "header", header);
	write_variant(f, "good", "no-world", LF_SAVE_FORMAT_VERSION, "world", NULL);
	typed = g_variant_ref_sink(g_variant_new_parsed("[1, 2, 3]"));
	write_variant(f, "good", "typed-world", LF_SAVE_FORMAT_VERSION, "world", typed);
	world = g_variant_ref_sink(g_variant_new_parsed(
		"{'space': <'dungeon'>, 'map-x': <50>, 'map-y': <50>}"));
	write_variant(f, "good", "lost-world", LF_SAVE_FORMAT_VERSION, "world", world);

	/* --- every one fails and changes nothing --- */
	lf_session_get_player_position(f->session, before);
	moved[0] = before[0] + 2.0f;
	moved[1] = before[1];
	moved[2] = before[2];
	lf_session_teleport_player(f->session, moved);
	key_before = lf_world_get_space_key(world_of(f));
	ticks = lf_session_get_tick_count(f->session);
	for (i = 0; i < G_N_ELEMENTS(broken); i++) {
		g_assert_false(lf_save_game_load(f->save, broken[i].slot, &error));
		if (error == NULL || !g_error_matches(error, LF_ERROR, broken[i].code))
			g_error("%s: expected code %d, got %s", broken[i].slot, broken[i].code,
			        error != NULL ? error->message : "no error");
		g_clear_error(&error);
		lf_session_get_player_position(f->session, after);
		g_assert_cmpmem(after, sizeof(after), moved, sizeof(moved));
		key_after = lf_world_get_space_key(world_of(f));
		g_assert_cmpstr(key_after, ==, key_before);
		g_clear_pointer(&key_after, g_free);
		g_assert_false(lf_save_game_is_loading(f->save));
	}
	g_assert_cmpuint(lf_session_get_tick_count(f->session), ==, ticks);

	/* --- a failure after the world changed: the game comes back --- */
	g_assert_true(lf_save_game_register_section(f->save, "refuser", 1, failing_save, failing_load,
	                                            NULL, NULL));
	save_ok(f, "refused");
	g_assert_true(lf_world_exit_interior(world_of(f), &error));
	g_assert_no_error(error);
	lf_session_get_player_position(f->session, moved);
	g_clear_pointer(&key_before, g_free);
	key_before = lf_world_get_space_key(world_of(f));
	g_assert_false(lf_save_game_load(f->save, "refused", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "refused on purpose"));
	g_clear_error(&error);
	g_assert_false(lf_save_game_is_loading(f->save));
	key_after = lf_world_get_space_key(world_of(f));
	g_assert_cmpstr(key_after, ==, key_before);
	g_assert_cmpint(lf_world_get_space(world_of(f)), ==, LF_SPACE_EXTERIOR);

	/* without the refusing section the same file loads */
	g_assert_true(lf_save_game_unregister_section(f->save, "refuser"));
	load_ok(f, "refused");
	g_assert_cmpint(lf_world_get_space(world_of(f)), ==, LF_SPACE_DUNGEON);
}

/* --- registered sections --- */

typedef struct {
	gint   value;
	gint   loaded;
	guint  load_calls;
	gboolean fail_save;
} ModData;

static GVariant *
mod_save(
	gpointer   user_data,
	GError   **error
){
	ModData *mod;

	mod = (ModData *)user_data;
	if (mod->fail_save) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "mod cannot save");
		return NULL;
	}
	return g_variant_new_int32(mod->value);
}

static gboolean
mod_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	ModData *mod;

	mod = (ModData *)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_INT32)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an int32");
		return FALSE;
	}
	mod->loaded = g_variant_get_int32(state);
	mod->load_calls++;
	return TRUE;
}

static void
test_mod_sections(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	ModData mod;
	ModData late;

	(void)data;
	memset(&mod, 0, sizeof(mod));
	memset(&late, 0, sizeof(late));
	g_assert_false(lf_save_game_register_section(f->save, "bad name", 1, mod_save, mod_load,
	                                             &mod, NULL));
	g_assert_false(lf_save_game_register_section(f->save, "hooks", 1, mod_save, mod_load,
	                                             &mod, NULL));
	g_assert_true(lf_save_game_register_section(f->save, "my-mod", 1, mod_save, mod_load,
	                                            &mod, NULL));

	start_game(f);
	mod.value = 1234;
	save_ok(f, "modded");
	mod.value = -1;
	load_ok(f, "modded");
	g_assert_cmpuint(mod.load_calls, ==, 1);
	g_assert_cmpint(mod.loaded, ==, 1234);

	/* a section registered after the save is not called */
	g_assert_true(lf_save_game_register_section(f->save, "late-mod", 1, mod_save, mod_load,
	                                            &late, NULL));
	load_ok(f, "modded");
	g_assert_cmpuint(late.load_calls, ==, 0);
	g_assert_cmpuint(mod.load_calls, ==, 2);

	/* a failing section fails the save; nothing is written */
	late.fail_save = TRUE;
	g_assert_false(lf_save_game_save(f->save, "never", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "late-mod"));
	g_clear_error(&error);
	g_assert_false(lf_save_game_slot_exists(f->save, "never"));
}

/* --- slots: list, exists, delete, directories --- */

static void
test_slots(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) slots = NULL;
	g_autoptr(GPtrArray) empty = NULL;
	g_autofree gchar *missing = NULL;
	g_autofree gchar *junk = NULL;
	g_autofree gchar *notes = NULL;
	g_autofree gchar *shot = NULL;
	g_autofree gchar *other = NULL;
	LfSaveSlotInfo *info;
	LfSaveSlotInfo *copy;

	(void)data;

	/* saves.dir is the save directory, and it follows the option */
	g_assert_cmpstr(lf_save_game_get_directory(f->save), ==, f->dir);
	other = g_build_filename(g_get_user_data_dir(), "other-saves", NULL);
	g_object_set(f->world.config, "saves-dir", other, NULL);
	g_assert_cmpstr(lf_save_game_get_directory(f->save), ==, other);
	g_object_set(f->world.config, "saves-dir", f->dir, NULL);
	g_assert_cmpstr(lf_save_game_get_directory(f->save), ==, f->dir);

	/* a missing directory lists nothing */
	missing = g_build_filename(g_get_user_data_dir(), "nowhere", NULL);
	empty = lf_save_game_list_directory(missing, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(empty->len, ==, 0);

	start_game(f);
	lf_session_set_player_character(f->session, "Saver", "Spellsword");
	g_assert_true(lf_save_game_save(f->save, "first", LF_SAVE_KIND_MANUAL, "The First", &error));
	g_assert_no_error(error);
	g_usleep(2000);
	g_assert_true(lf_save_game_quicksave(f->save, &error));
	g_assert_no_error(error);

	/* junk beside the saves: other files ignored, broken saves warned about */
	junk = g_build_filename(f->dir, "broken.yaml", NULL);
	g_assert_true(g_file_set_contents(junk, "just: text\n", -1, NULL));
	notes = g_build_filename(f->dir, "notes.txt", NULL);
	g_assert_true(g_file_set_contents(notes, "not a save", -1, NULL));

	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*broken.yaml*");
	slots = lf_save_game_list_slots(f->save, &error);
	g_test_assert_expected_messages();
	g_assert_no_error(error);
	g_assert_cmpuint(slots->len, ==, 2);

	/* newest first, everything the window shows */
	info = (LfSaveSlotInfo *)g_ptr_array_index(slots, 0);
	g_assert_cmpstr(info->slot, ==, LF_SAVE_QUICK_SLOT);
	g_assert_cmpint(info->kind, ==, LF_SAVE_KIND_QUICK);
	info = (LfSaveSlotInfo *)g_ptr_array_index(slots, 1);
	g_assert_cmpstr(info->slot, ==, "first");
	g_assert_cmpint(info->kind, ==, LF_SAVE_KIND_MANUAL);
	g_assert_cmpstr(info->description, ==, "The First");
	g_assert_cmpstr(info->character_name, ==, "Saver");
	g_assert_cmpstr(info->location_name, ==, LF_TS_DUNGEON_NAME);
	g_assert_cmpint(info->space, ==, LF_SPACE_DUNGEON);
	g_assert_cmpint(info->level, ==, 1);
	g_assert_cmpint(info->game_time, ==,
	                (gint64)lf_world_time_to_seconds(lf_session_get_world_time(f->session)));
	g_assert_cmpint(info->real_time, >, 0);
	g_assert_cmpuint(info->format_version, ==, LF_SAVE_FORMAT_VERSION);
	g_assert_true(g_str_has_suffix(info->path, "first.yaml"));
	copy = lf_save_slot_info_copy(info);
	g_assert_cmpstr(copy->location_name, ==, info->location_name);
	lf_save_slot_info_free(copy);
	lf_save_slot_info_free(NULL);

	/* exists, delete (with the screenshot beside it) */
	g_assert_true(lf_save_game_slot_exists(f->save, "first"));
	g_assert_false(lf_save_game_slot_exists(f->save, "second"));
	g_assert_false(lf_save_game_slot_exists(f->save, "../first"));
	shot = g_build_filename(f->dir, "first.png", NULL);
	g_assert_true(g_file_set_contents(shot, "png", -1, NULL));
	g_assert_true(lf_save_game_delete_slot(f->save, "first", &error));
	g_assert_no_error(error);
	g_assert_false(lf_save_game_slot_exists(f->save, "first"));
	g_assert_false(g_file_test(shot, G_FILE_TEST_EXISTS));
	g_assert_false(lf_save_game_delete_slot(f->save, "first", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_save_game_delete_slot(f->save, "a b", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_true(g_file_test(notes, G_FILE_TEST_EXISTS));
}

/* the YAML survives names that need quoting */
static void
test_quoting(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) slots = NULL;
	static const gchar tricky[] =
		"It's \"quoted\": {not: a map}, [nor a list] # nor a comment\\ \xc3\xa9 \t end  ";
	LfSaveSlotInfo *info;

	(void)data;
	start_game(f);
	lf_session_set_player_character(f->session, tricky, "Spellsword");
	g_assert_true(lf_save_game_save(f->save, "tricky", LF_SAVE_KIND_MANUAL, tricky, &error));
	g_assert_no_error(error);
	slots = lf_save_game_list_slots(f->save, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(slots->len, ==, 1);
	info = (LfSaveSlotInfo *)g_ptr_array_index(slots, 0);
	g_assert_cmpstr(info->description, ==, tricky);
	g_assert_cmpstr(info->character_name, ==, tricky);

	lf_session_set_player_character(f->session, "Other", "Spellsword");
	load_ok(f, "tricky");
	g_assert_cmpstr(lf_session_get_player_name(f->session), ==, tricky);
}

/* --- the dead cannot save (needs U3.3's lf_entity_die()) --- */

static void
test_dead_player(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfPlayer *player;

	(void)data;
	start_game(f);
	player = lf_session_get_player(f->session);
	lf_player_set_god_mode(player, FALSE);
	lf_entity_die(LF_ENTITY(player), NULL);
	g_assert_true(lf_session_is_player_dead(f->session));
	g_assert_false(lf_save_game_quicksave(f->save, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
}

/* --- lf.save.* --- */

static gboolean
lua_available(void)
{
	return lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                          LRG_SCRIPT_LANGUAGE_LUA);
}

static void
test_script_api(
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
	gfloat feet[3];
	gfloat after[3];

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	start_game(f);
	lf_session_get_player_position(f->session, feet);

	host = lf_mod_host_new(f->world.config, f->world.hooks, f->world.vfs);
	lf_mod_host_set_session(host, f->session);
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "save.lua", NULL);
	g_assert_true(g_file_set_contents(path,
		"saved = lf.save.save('script_slot', 'From a script')\n"
		"exists = lf.save.exists('script_slot') and not lf.save.exists('nope')\n"
		"bad_name = not pcall(lf.save.save, 'no/slashes')\n"
		"bad_arity = not pcall(lf.save.save)\n"
		"missing = not pcall(lf.save.load, 'nope')\n"
		"quick = lf.save.quicksave()\n"
		"listed = lf.save.list()\n"
		"lf.player.teleport(lf.player.x() + 4, lf.player.y(), lf.player.z())\n"
		"loaded = lf.save.load('script_slot')\n"
		"quickloaded = lf.save.quickload()\n"
		"deleted = lf.save.delete('script_slot') and not lf.save.exists('script_slot')\n"
		"delete_missing = not pcall(lf.save.delete, 'script_slot')\n"
		"after = lf.save.list()\n", -1, &error));
	g_assert_no_error(error);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));

#define ASSERT_GLOBAL_TRUE(name) \
	G_STMT_START { \
		g_assert_true(lrg_scripting_get_global(scripting, name, &value, &error)); \
		g_assert_no_error(error); \
		g_assert_true(G_VALUE_HOLDS_BOOLEAN(&value)); \
		if (!g_value_get_boolean(&value)) \
			g_error("lua global %s is false", name); \
		g_value_unset(&value); \
	} G_STMT_END

	ASSERT_GLOBAL_TRUE("saved");
	ASSERT_GLOBAL_TRUE("exists");
	ASSERT_GLOBAL_TRUE("bad_name");
	ASSERT_GLOBAL_TRUE("bad_arity");
	ASSERT_GLOBAL_TRUE("missing");
	ASSERT_GLOBAL_TRUE("quick");
	ASSERT_GLOBAL_TRUE("loaded");
	ASSERT_GLOBAL_TRUE("quickloaded");
	ASSERT_GLOBAL_TRUE("deleted");
	ASSERT_GLOBAL_TRUE("delete_missing");
#undef ASSERT_GLOBAL_TRUE

	g_assert_true(lrg_scripting_get_global(scripting, "listed", &value, &error));
	g_assert_cmpstr(g_value_get_string(&value), ==, "quicksave,script_slot");
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "after", &value, &error));
	g_assert_cmpstr(g_value_get_string(&value), ==, "quicksave");
	g_value_unset(&value);

	/* the load put the player back */
	lf_session_get_player_position(f->session, after);
	g_assert_cmpmem(after, sizeof(after), feet, sizeof(feet));
}

/* --- the command line --- */

static void
test_cli(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	gint status;
	const gchar *list[] = { "--saves-dir", NULL, "--list-saves", NULL };
	const gchar *load[] = { "--saves-dir", NULL, "--load", "cli", "--no-window", "--frames", "3",
	                        NULL };
	const gchar *load_missing[] = { "--saves-dir", NULL, "--load", "nothing", "--no-window",
	                                "--frames", "1", NULL };

	(void)data;
	list[1] = f->dir;
	load[1] = f->dir;
	load_missing[1] = f->dir;

	start_game(f);
	lf_session_set_player_character(f->session, "Clio", "Spellsword");
	g_assert_true(lf_save_game_save(f->save, "cli", LF_SAVE_KIND_MANUAL, "CLI test", NULL));

	status = lf_ts_run_librefall(f->world.arena2, list, &out, &err);
	g_assert_cmpint(status, ==, 0);
	g_assert_nonnull(strstr(out, "Save slots in"));
	g_assert_nonnull(strstr(out, "cli"));
	g_assert_nonnull(strstr(out, "Clio"));
	g_assert_nonnull(strstr(out, LF_TS_DUNGEON_NAME));
	g_clear_pointer(&out, g_free);
	g_clear_pointer(&err, g_free);

	status = lf_ts_run_librefall(f->world.arena2, load, &out, &err);
	if (status != 0)
		g_error("--load cli failed (%d):\n%s", status, err);
	g_clear_pointer(&out, g_free);
	g_clear_pointer(&err, g_free);

	status = lf_ts_run_librefall(f->world.arena2, load_missing, &out, &err);
	g_assert_cmpint(status, ==, 7);
	g_assert_nonnull(strstr(err, "nothing"));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) \
	g_test_add(path, Fixture, NULL, fixture_setup, func, fixture_teardown)
#define ADD_SPACES(path, func) \
	g_test_add(path, Fixture, NULL, fixture_setup_spaces, func, fixture_teardown)

	ADD("/save/round-trip/dungeon", test_round_trip_dungeon);
	ADD("/save/round-trip/exterior", test_round_trip_exterior);
	ADD_SPACES("/save/round-trip/interior", test_round_trip_interior);
	ADD("/save/hooks", test_hooks);
	ADD("/save/quick-and-auto", test_quick_and_auto);
	ADD("/save/actions/remembered-spaces", test_actions_remembered_spaces);
	ADD("/save/actions/forgotten-after-trip", test_actions_forgotten_after_trip);
	ADD("/save/world-state", test_world_state);
	ADD("/save/load-errors", test_load_errors);
	ADD("/save/mod-sections", test_mod_sections);
	ADD("/save/slots", test_slots);
	ADD("/save/quoting", test_quoting);
	ADD("/save/dead-player", test_dead_player);
	ADD("/save/script-api", test_script_api);
	ADD("/save/cli", test_cli);

#undef ADD
#undef ADD_SPACES
	return g_test_run();
}

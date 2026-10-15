/*
 * test-m2-contract.c - the stable parts of the M2 contract
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Checks what every M2 unit codes against and must never drift: hook
 * nicks, numbering and reductions, enum nicks, the new configuration
 * keys and their defaults, the frozen scene object load id, and the
 * containers the contract implements completely (collision geometry,
 * scene objects, the scene's object registry, new game options and the
 * start rule).  Behaviour the units implement is tested in their own
 * test files, so nothing here asserts LF_ERROR_NOT_IMPLEMENTED.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-data.h"

/* --- hooks --- */

static void
test_hook_nicks_and_reductions(void)
{
	static const struct {
		LfHookPoint     point;
		const gchar    *nick;
		LfHookReduction reduction;
	} expected[] = {
		{ LF_HOOK_SPACE_CHANGED, "space-changed", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_NEW_GAME, "new-game", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_ACTIVATE, "activate", LF_HOOK_REDUCTION_CONSUMABLE },
		{ LF_HOOK_ACTION_TRIGGERED, "action-triggered", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_DOOR_OPENED, "door-opened", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_PLAYER_LANDED, "player-landed", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_UI_EVENT, "ui-event", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_UI_FRAME_CREATED, "ui-frame-created", LF_HOOK_REDUCTION_BROADCAST }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(expected); i++) {
		gint value;

		g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)expected[i].point), ==,
		                expected[i].nick);
		g_assert_true(lf_enum_from_nick(LF_TYPE_HOOK_POINT, expected[i].nick, &value));
		g_assert_cmpint(value, ==, (gint)expected[i].point);
		g_assert_cmpint(lf_hook_point_get_reduction(expected[i].point), ==,
		                expected[i].reduction);
	}

	/* append-only numbering: M2 points follow enter-building */
	g_assert_cmpint(LF_HOOK_SPACE_CHANGED, ==, LF_HOOK_ENTER_BUILDING + 1);
	/* (M3 appends after ui-frame-created; see test-m3-contract.c) */
	g_assert_cmpint(LF_HOOK_UI_FRAME_CREATED, ==, LF_HOOK_SPACE_CHANGED + 7);
}

/* a consumable activate handler stops the default behaviour */
static gboolean
consume_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	(*(guint *)user_data)++;
	return TRUE;
}

static void
test_activate_is_consumable(void)
{
	g_autoptr(LfHookBus) bus = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	guint calls;

	bus = lf_hook_bus_new();
	calls = 0;
	lf_hook_bus_connect(bus, LF_HOOK_ACTIVATE, consume_activate, &calls, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);
	lf_hook_bus_connect(bus, LF_HOOK_ACTIVATE, consume_activate, &calls, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);

	event = lf_hook_event_new(LF_HOOK_ACTIVATE);
	lf_hook_event_set_string(event, "mode", "grab");
	g_assert_true(lf_hook_bus_emit(bus, event));
	g_assert_cmpuint(calls, ==, 1);
}

/* --- enums --- */

static void
check_nick(
	GType        type,
	gint         value,
	const gchar *nick
){
	gint parsed;

	g_assert_cmpstr(lf_enum_to_nick(type, value), ==, nick);
	g_assert_true(lf_enum_from_nick(type, nick, &parsed));
	g_assert_cmpint(parsed, ==, value);
}

static void
test_enum_nicks(void)
{
	check_nick(LF_TYPE_SPACE, LF_SPACE_NONE, "none");
	check_nick(LF_TYPE_SPACE, LF_SPACE_EXTERIOR, "exterior");
	check_nick(LF_TYPE_SPACE, LF_SPACE_DUNGEON, "dungeon");
	check_nick(LF_TYPE_SPACE, LF_SPACE_INTERIOR, "interior");
	check_nick(LF_TYPE_ARRIVAL, LF_ARRIVAL_DUNGEON_ENTRANCE, "dungeon-entrance");
	check_nick(LF_TYPE_SCENE_OBJECT_KIND, LF_SCENE_OBJECT_KIND_STATIC_DOOR, "static-door");
	check_nick(LF_TYPE_ACTIVATION_MODE, LF_ACTIVATION_MODE_STEAL, "steal");
	check_nick(LF_TYPE_ACTIVATION_OUTCOME, LF_ACTIVATION_OUTCOME_ENTERED_BUILDING,
	           "entered-building");
	check_nick(LF_TYPE_MOTOR_STATE, LF_MOTOR_STATE_FALL, "fall");
	check_nick(LF_TYPE_UI_SKIN_KIND, LF_UI_SKIN_KIND_MODERN, "modern");
	check_nick(LF_TYPE_UI_STRATA, LF_UI_STRATA_FULLSCREEN_DIALOG, "fullscreen-dialog");
	check_nick(LF_TYPE_UI_POINT, LF_UI_POINT_BOTTOM_RIGHT, "bottom-right");
	check_nick(LF_TYPE_UI_SCRIPT, LF_UI_SCRIPT_ON_VALUE_CHANGED, "on-value-changed");
	check_nick(LF_TYPE_UI_JUSTIFY, LF_UI_JUSTIFY_CENTER, "center");

	/* action kinds keep the classic action byte as their value */
	check_nick(LF_TYPE_ACTION_KIND, LF_ACTION_KIND_ROTATION, "rotation");
	g_assert_cmpint(LF_ACTION_KIND_ROTATION, ==, 0x08);
	g_assert_cmpint(LF_ACTION_KIND_OPEN_DOOR, ==, 0x12);
	g_assert_cmpint(LF_ACTION_KIND_DOOR_TEXT, ==, 0x63);
}

/* --- configuration --- */

static void
check_option(
	LfConfig    *config,
	const gchar *key,
	const gchar *value
){
	g_autofree gchar *text = NULL;

	text = lf_config_get_value_string(config, key);
	g_assert_cmpstr(text, ==, value);
}

static void
test_config_defaults(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;

	config = lf_config_new();
	check_option(config, "start.cell-x", "109");
	check_option(config, "start.cell-y", "158");
	check_option(config, "start.in-dungeon", "true");
	check_option(config, "start.quick-character", "false");
	check_option(config, "start.quick-class", "\"Spellsword\"");
	check_option(config, "start.skip-intro", "false");
	check_option(config, "start.skip-chargen", "false");
	check_option(config, "start.tutorial", "true");
	check_option(config, "controls.head-bobbing", "true");
	check_option(config, "controls.toggle-sneak", "false");
	check_option(config, "ui.skin", "classic");
	check_option(config, "ui.scale", "0");
	check_option(config, "ui.crosshair", "true");
	check_option(config, "debug.seed", "0");
	check_option(config, "debug.god-mode", "false");
	check_option(config, "debug.noclip", "false");

	/* the CLI and scripts set them through the same path */
	g_assert_true(lf_config_set_from_string(config, "start.in-dungeon", "false", &error));
	g_assert_no_error(error);
	check_option(config, "start.in-dungeon", "false");
	g_assert_true(lf_config_set_from_string(config, "ui.skin", "modern", &error));
	g_assert_no_error(error);
	g_assert_false(lf_config_set_from_string(config, "start.cell-x", "1000", &error));
	g_assert_nonnull(error);
}

static void
test_new_game_options(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfNewGameOptions) defaults = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfNewGameOptions) copy = NULL;

	defaults = lf_new_game_options_new();
	g_assert_cmpint(defaults->cell_x, ==, LF_NEW_GAME_DEFAULT_CELL_X);
	g_assert_cmpint(defaults->cell_y, ==, LF_NEW_GAME_DEFAULT_CELL_Y);
	g_assert_true(defaults->in_dungeon);
	g_assert_cmpstr(defaults->quick_class, ==, "Spellsword");

	config = lf_config_new();
	g_object_set(config, "start-cell-x", 207, "start-in-dungeon", FALSE,
	             "start-location", "Wayrest", NULL);
	options = lf_new_game_options_new_from_config(config);
	g_assert_cmpint(options->cell_x, ==, 207);
	g_assert_cmpint(options->cell_y, ==, 158);
	g_assert_false(options->in_dungeon);
	g_assert_cmpstr(options->location, ==, "Wayrest");

	copy = lf_new_game_options_copy(options);
	g_assert_true(copy->location != options->location);
	g_assert_cmpstr(copy->location, ==, "Wayrest");

	/* the start rule without a location is always outside */
	g_assert_cmpint(lf_new_game_get_start_space(NULL, TRUE), ==, LF_SPACE_EXTERIOR);
	g_assert_cmpint(lf_new_game_get_start_space(NULL, FALSE), ==, LF_SPACE_EXTERIOR);
}

/* --- load ids --- */

static void
test_load_id_is_frozen(void)
{
	guint64 id;

	id = lf_scene_object_make_load_id("N0000004.RDB", 3, 0x1234);
	g_assert_cmpuint(id, ==, G_GUINT64_CONSTANT(0x224cb1e40eaac724));
	g_assert_cmpuint(lf_scene_object_make_load_id("n0000004.rdb", 3, 0x1234), ==, id);
	g_assert_cmpuint(lf_scene_object_make_load_id("N0000004.RDB", 4, 0x1234), !=, id);
	g_assert_cmpuint(lf_scene_object_make_load_id("N0000004.RDB", 3, 0x1235), !=, id);
}

/* --- containers --- */

static void
test_collision_geometry(void)
{
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(LfCollisionGeometry) copy = NULL;
	static const gfloat a[3] = { 0.0f, 0.0f, 0.0f };
	static const gfloat b[3] = { 1.0f, 0.0f, 0.0f };
	static const gfloat c[3] = { 0.0f, 0.0f, 1.0f };
	LfTransform shift;
	const gfloat *vertices;
	const guint32 *tags;
	gfloat min[3];
	gfloat max[3];
	guint n;

	geometry = lf_collision_geometry_new();
	g_assert_false(lf_collision_geometry_get_bounds(geometry, min, max));
	g_assert_null(lf_collision_geometry_get_vertices(geometry, &n));
	g_assert_cmpuint(n, ==, 0);

	lf_collision_geometry_append_triangle(geometry, a, b, c, LF_COLLISION_TAG_LADDER);
	/* degenerate: dropped */
	lf_collision_geometry_append_triangle(geometry, a, b, b, LF_COLLISION_TAG_STATIC);
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(geometry), ==, 1);

	vertices = lf_collision_geometry_get_vertices(geometry, &n);
	g_assert_cmpuint(n, ==, 9);
	g_assert_cmpfloat(vertices[3], ==, 1.0f);
	tags = lf_collision_geometry_get_tags(geometry, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpuint(tags[0], ==, LF_COLLISION_TAG_LADDER);

	/* appending another sink applies the transform and keeps tags */
	lf_transform_identity(&shift);
	shift.m[13] = 2.0f;
	copy = lf_collision_geometry_new();
	lf_collision_geometry_append_geometry(copy, geometry, &shift);
	g_assert_true(lf_collision_geometry_get_bounds(copy, min, max));
	g_assert_cmpfloat(min[1], ==, 2.0f);
	g_assert_cmpfloat(max[0], ==, 1.0f);
	g_assert_cmpuint(lf_collision_geometry_get_tags(copy, &n)[0], ==, LF_COLLISION_TAG_LADDER);

	lf_collision_geometry_clear(geometry);
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(geometry), ==, 0);
}

static void
test_scene_object(void)
{
	g_autoptr(LfSceneObject) object = NULL;
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	LfTransform transform;
	LfTransform out;
	LfSceneObjectAction action;
	LfSceneObjectDoor door;
	LfBuildingKey key;
	gfloat position[3];

	lf_transform_identity(&transform);
	transform.m[12] = 5.0f;
	object = lf_scene_object_new(LF_SCENE_OBJECT_KIND_DOOR, 55000, 42, &transform);
	g_assert_cmpint(lf_scene_object_get_kind(object), ==, LF_SCENE_OBJECT_KIND_DOOR);
	g_assert_cmpuint(lf_scene_object_get_model_id(object), ==, 55000);
	g_assert_cmpuint(lf_scene_object_get_load_id(object), ==, 42);
	lf_scene_object_get_position(object, position);
	g_assert_cmpfloat(position[0], ==, 5.0f);

	/* moving keeps the start transform */
	transform.m[12] = 6.0f;
	lf_scene_object_set_transform(object, &transform);
	lf_scene_object_get_start_transform(object, &out);
	g_assert_cmpfloat(out.m[12], ==, 5.0f);
	lf_scene_object_get_transform(object, &out);
	g_assert_cmpfloat(out.m[12], ==, 6.0f);

	g_assert_null(lf_scene_object_get_action(object));
	g_assert_null(lf_scene_object_get_door(object));
	g_assert_null(lf_scene_object_get_building(object));

	memset(&action, 0, sizeof(action));
	action.kind = LF_ACTION_KIND_ROTATION;
	action.next_load_id = 7;
	lf_scene_object_set_action(object, &action);
	g_assert_cmpint(lf_scene_object_get_action(object)->kind, ==, LF_ACTION_KIND_ROTATION);
	g_assert_cmpuint(lf_scene_object_get_action(object)->next_load_id, ==, 7);

	memset(&door, 0, sizeof(door));
	door.lock_level = 3;
	lf_scene_object_set_door(object, &door);
	g_assert_cmpint(lf_scene_object_get_door(object)->lock_level, ==, 3);

	memset(&key, 0, sizeof(key));
	key.block_x = 1;
	key.record = 4;
	lf_scene_object_set_building(object, &key);
	g_assert_cmpuint(lf_scene_object_get_building(object)->record, ==, 4);
	lf_scene_object_set_building(object, NULL);
	g_assert_null(lf_scene_object_get_building(object));

	geometry = lf_collision_geometry_new();
	lf_scene_object_set_collision(object, geometry);
	g_assert_true(lf_scene_object_get_collision(object) == geometry);

	g_assert_false(lf_scene_object_get_open(object));
	lf_scene_object_set_open(object, TRUE);
	g_assert_true(lf_scene_object_get_open(object));
}

static void
test_scene_registry(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfSceneObject) first = NULL;
	g_autoptr(LfSceneObject) second = NULL;
	g_autoptr(LfSceneObject) clash = NULL;
	LfTransform transform;

	root = g_dir_make_tmp("lf-m2-contract-XXXXXX", NULL);
	arena2 = lf_td_make_arena2(root);
	vfs = lf_vfs_new(arena2);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	scene = lf_scene_new(assets, hooks);

	g_assert_nonnull(lf_scene_get_collision_geometry(scene));
	g_assert_cmpuint(lf_scene_get_object_count(scene), ==, 0);

	lf_transform_identity(&transform);
	first = lf_scene_object_new(LF_SCENE_OBJECT_KIND_ACTION, 1, 100, &transform);
	second = lf_scene_object_new(LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0, 200, &transform);
	clash = lf_scene_object_new(LF_SCENE_OBJECT_KIND_DOOR, 2, 100, &transform);
	lf_scene_add_object(scene, first);
	lf_scene_add_object(scene, second);

	/* duplicate load ids are refused with a warning */
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*duplicate scene object*");
	lf_scene_add_object(scene, clash);
	g_test_assert_expected_messages();

	g_assert_cmpuint(lf_scene_get_object_count(scene), ==, 2);
	g_assert_true(lf_scene_get_object(scene, 1) == second);
	g_assert_null(lf_scene_get_object(scene, 2));
	g_assert_true(lf_scene_find_object(scene, 100) == first);
	g_assert_null(lf_scene_find_object(scene, 300));

	g_clear_object(&scene);
	lf_td_rm_rf(root);
}

/* --- the world's signal exists with its documented parameters --- */

static void
test_world_signal(void)
{
	g_autoptr(GTypeClass) world_class = NULL;
	g_autoptr(GTypeClass) session_class = NULL;
	g_autoptr(GTypeClass) activation_class = NULL;
	g_autoptr(GTypeClass) actions_class = NULL;
	guint id;
	GSignalQuery query;

	/* signals exist once their class is initialized */
	world_class = (GTypeClass *)g_type_class_ref(LF_TYPE_WORLD);
	session_class = (GTypeClass *)g_type_class_ref(LF_TYPE_SESSION);
	activation_class = (GTypeClass *)g_type_class_ref(LF_TYPE_ACTIVATION);
	actions_class = (GTypeClass *)g_type_class_ref(LF_TYPE_ACTION_SYSTEM);

	id = g_signal_lookup("space-changed", LF_TYPE_WORLD);
	g_assert_cmpuint(id, !=, 0);
	g_signal_query(id, &query);
	g_assert_cmpuint(query.n_params, ==, 2);
	g_assert_true(query.param_types[0] == LF_TYPE_SPACE);
	g_assert_true(query.param_types[1] == LF_TYPE_SPACE);

	g_assert_cmpuint(g_signal_lookup("message", LF_TYPE_SESSION), !=, 0);
	g_assert_cmpuint(g_signal_lookup("message", LF_TYPE_ACTIVATION), !=, 0);
	g_assert_cmpuint(g_signal_lookup("message", LF_TYPE_ACTION_SYSTEM), !=, 0);
	g_assert_true(G_TYPE_IS_INTERFACE(LF_TYPE_UI_SKIN));
	g_assert_true(g_type_is_a(LF_TYPE_UI_BUTTON, LF_TYPE_UI_FRAME));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/m2-contract/hooks/nicks-and-reductions", test_hook_nicks_and_reductions);
	g_test_add_func("/m2-contract/hooks/activate-consumable", test_activate_is_consumable);
	g_test_add_func("/m2-contract/enums/nicks", test_enum_nicks);
	g_test_add_func("/m2-contract/config/defaults", test_config_defaults);
	g_test_add_func("/m2-contract/new-game/options", test_new_game_options);
	g_test_add_func("/m2-contract/scene-object/load-id", test_load_id_is_frozen);
	g_test_add_func("/m2-contract/collision-geometry/container", test_collision_geometry);
	g_test_add_func("/m2-contract/scene-object/container", test_scene_object);
	g_test_add_func("/m2-contract/scene/registry", test_scene_registry);
	g_test_add_func("/m2-contract/types/signals", test_world_signal);

	return g_test_run();
}

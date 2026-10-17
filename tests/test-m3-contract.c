/*
 * test-m3-contract.c - the stable parts of the M3 contract
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Checks what every M3 unit codes against and must never drift: hook
 * nicks, numbering and reductions, the new enums, error codes,
 * configuration keys and bindings, the spawn records the dungeon builder
 * leaves for enemies and treasure, the frozen space keys, the session's
 * M3 objects and signals, the containers the contract implements
 * (careers, entities, the entity manager's registry, containers, save
 * slot names and sections), and the CLI checks of --load.  Behaviour
 * the units implement is tested in their own files, so nothing here
 * asserts LF_ERROR_NOT_IMPLEMENTED.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

/* --- hooks --- */

static void
test_hook_nicks_and_reductions(void)
{
	static const struct {
		LfHookPoint     point;
		const gchar    *nick;
		LfHookReduction reduction;
	} expected[] = {
		{ LF_HOOK_ENTITY_SPAWNED, "entity-spawned", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_ENTITY_DIED, "entity-died", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_DAMAGE, "damage", LF_HOOK_REDUCTION_TRANSFORM },
		{ LF_HOOK_ITEM_PICKED_UP, "item-picked-up", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_INVENTORY_CHANGED, "inventory-changed", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_PLAYER_DIED, "player-died", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_LEVEL_UP, "level-up", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_SAVE_SLOT_WRITTEN, "save-slot-written", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_SAVE, "save", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_LOAD, "load", LF_HOOK_REDUCTION_BROADCAST }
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

	/* append-only numbering: M3 points follow ui-frame-created */
	g_assert_cmpint(LF_HOOK_ENTITY_SPAWNED, ==, LF_HOOK_UI_FRAME_CREATED + 1);
	g_assert_cmpint(LF_HOOK_SAVE_SLOT_WRITTEN + 1, ==, LF_HOOK_CHARACTER_CREATED);
}

/* a damage handler halves the amount; the emitter reads it back */
static gboolean
halve_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	lf_hook_event_set_int(event, "amount", lf_hook_event_get_int(event, "amount", 0) / 2);
	return FALSE;
}

static void
test_damage_is_transform(void)
{
	g_autoptr(LfHookBus) bus = NULL;
	g_autoptr(LfHookEvent) event = NULL;

	bus = lf_hook_bus_new();
	lf_hook_bus_connect(bus, LF_HOOK_DAMAGE, halve_damage, NULL, NULL, LF_HOOK_PRIORITY_DEFAULT);
	lf_hook_bus_connect(bus, LF_HOOK_DAMAGE, halve_damage, NULL, NULL, LF_HOOK_PRIORITY_DEFAULT);
	event = lf_hook_event_new(LF_HOOK_DAMAGE);
	lf_hook_event_set_int(event, "amount", 20);
	lf_hook_bus_emit(bus, event);
	/* transform: every handler sees the previous one's result */
	g_assert_cmpint(lf_hook_event_get_int(event, "amount", 0), ==, 5);
}

/* --- enums and errors --- */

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
	/* values that are classic numbers (skills, slots, groups, DFU enums) */
	check_nick(LF_TYPE_ATTRIBUTE, LF_ATTRIBUTE_LUCK, "luck");
	check_nick(LF_TYPE_SKILL, LF_SKILL_NONE, "none");
	check_nick(LF_TYPE_SKILL, LF_SKILL_MEDICAL, "medical");
	check_nick(LF_TYPE_SKILL, LF_SKILL_CRITICAL_STRIKE, "critical-strike");
	g_assert_cmpint(LF_SKILL_CRITICAL_STRIKE, ==, LF_SKILL_COUNT - 1);
	g_assert_cmpint(LF_SKILL_HAND_TO_HAND, ==, 30);
	check_nick(LF_TYPE_RESISTANCE, LF_RESISTANCE_DISEASE, "disease");
	g_assert_cmpint(LF_RESISTANCE_DISEASE, ==, LF_RESISTANCE_COUNT - 1);
	check_nick(LF_TYPE_TOLERANCE, LF_TOLERANCE_CRITICAL_WEAKNESS, "critical-weakness");
	check_nick(LF_TYPE_PROFICIENCY_GROUP, LF_PROFICIENCY_GROUP_MISSILE_WEAPONS, "missile-weapons");
	check_nick(LF_TYPE_PROFICIENCY, LF_PROFICIENCY_EXPERT, "expert");
	check_nick(LF_TYPE_ATTACK_MODIFIER, LF_ATTACK_MODIFIER_PHOBIA, "phobia");
	check_nick(LF_TYPE_ENTITY_KIND, LF_ENTITY_KIND_CLASS, "class");
	check_nick(LF_TYPE_MOBILE_TEAM, LF_MOBILE_TEAM_CITY_WATCH, "city-watch");
	g_assert_cmpint(LF_MOBILE_TEAM_CITY_WATCH, ==, 21);
	check_nick(LF_TYPE_MOBILE_BEHAVIOUR, LF_MOBILE_BEHAVIOUR_SPECTRAL, "spectral");
	check_nick(LF_TYPE_MOBILE_AFFINITY, LF_MOBILE_AFFINITY_HUMAN, "human");
	check_nick(LF_TYPE_MOBILE_GENDER, LF_MOBILE_GENDER_MALE, "male");
	check_nick(LF_TYPE_MOBILE_STATE, LF_MOBILE_STATE_RANGED_ATTACK2, "ranged-attack2");
	check_nick(LF_TYPE_ENEMY_AI_STATE, LF_ENEMY_AI_STATE_DEAD, "dead");
	check_nick(LF_TYPE_SPAWN_KIND, LF_SPAWN_KIND_FIXED_TREASURE, "fixed-treasure");
	check_nick(LF_TYPE_ITEM_GROUP, LF_ITEM_GROUP_NONE, "none");
	check_nick(LF_TYPE_ITEM_GROUP, LF_ITEM_GROUP_CURRENCY, "currency");
	g_assert_cmpint(LF_ITEM_GROUP_CURRENCY, ==, 28);
	check_nick(LF_TYPE_EQUIP_SLOT, LF_EQUIP_SLOT_FEET, "feet");
	g_assert_cmpint(LF_EQUIP_SLOT_FEET, ==, LF_EQUIP_SLOT_COUNT - 1);
	g_assert_cmpint(LF_EQUIP_SLOT_RIGHT_HAND, ==, 19);
	check_nick(LF_TYPE_WEAPON_TYPE, LF_WEAPON_TYPE_MELEE, "melee");
	g_assert_cmpint(LF_WEAPON_TYPE_MELEE, ==, 15);
	check_nick(LF_TYPE_WEAPON_STATE, LF_WEAPON_STATE_STRIKE_UP, "strike-up");
	g_assert_cmpint(LF_WEAPON_STATE_STRIKE_UP, ==, 6);
	check_nick(LF_TYPE_SWING_DIRECTION, LF_SWING_DIRECTION_DOWN_RIGHT, "down-right");
	check_nick(LF_TYPE_WEAPON_SWING_MODE, LF_WEAPON_SWING_MODE_HOLD, "hold");
	check_nick(LF_TYPE_HANDEDNESS, LF_HANDEDNESS_DUAL_WIELD, "dual-wield");
	check_nick(LF_TYPE_CAMERA_RECOIL, LF_CAMERA_RECOIL_VERY_HIGH, "very-high");
	check_nick(LF_TYPE_DAMAGE_SOURCE, LF_DAMAGE_SOURCE_FALL, "fall");
	check_nick(LF_TYPE_CONTAINER_KIND, LF_CONTAINER_KIND_CORPSE, "corpse");
	check_nick(LF_TYPE_SAVE_KIND, LF_SAVE_KIND_QUICK, "quick");
	check_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_DEATH, "death");
	check_nick(LF_TYPE_BODY_PART, LF_BODY_PART_FEET, "feet");
	g_assert_cmpint(LF_BODY_PART_FEET, ==, LF_BODY_PART_COUNT - 1);

	/* appended to M2's outcome list */
	check_nick(LF_TYPE_ACTIVATION_OUTCOME, LF_ACTIVATION_OUTCOME_CONTAINER_OPENED,
	           "container-opened");
	g_assert_cmpint(LF_ACTIVATION_OUTCOME_CONTAINER_OPENED, ==, LF_ACTIVATION_OUTCOME_INFO + 1);

	/* error codes are append-only too */
	g_assert_cmpint(LF_ERROR_UNKNOWN_VERSION, ==, LF_ERROR_NOT_IMPLEMENTED + 1);
	g_assert_cmpint(LF_ERROR_INCOMPATIBLE, ==, LF_ERROR_UNKNOWN_VERSION + 1);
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
check_binding(
	LfConfig    *config,
	const gchar *action,
	const gchar *key
){
	const gchar * const *keys;

	keys = lf_config_get_binding(config, action);
	g_assert_nonnull(keys);
	g_assert_cmpstr(keys[0], ==, key);
}

static void
test_config_defaults(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;

	config = lf_config_new();
	check_option(config, "controls.handedness", "right");
	check_option(config, "controls.weapon-swing-mode", "vanilla");
	check_option(config, "controls.weapon-sensitivity", "1");
	check_option(config, "controls.camera-recoil", "high");
	check_option(config, "enhancements.enemy-infighting", "true");
	check_option(config, "enhancements.enhanced-combat-ai", "true");
	check_option(config, "saves.dir", "null");
	check_option(config, "saves.autosave", "true");
	check_option(config, "saves.autosave-on-transition", "true");
	check_option(config, "audio.positional-sfx", "true");

	g_assert_true(lf_config_set_from_string(config, "controls.handedness", "left", &error));
	g_assert_no_error(error);
	check_option(config, "controls.handedness", "left");
	g_assert_false(lf_config_set_from_string(config, "controls.weapon-swing-mode", "flail", &error));
	g_assert_nonnull(error);

	check_binding(config, "attack", "MouseLeft");
	check_binding(config, "ready-weapon", "Z");
	check_binding(config, "inventory", "I");
	check_binding(config, "quicksave", "F9");
	check_binding(config, "quickload", "F12");
	check_binding(config, "screenshot", "F11");
	check_binding(config, "pause", "Escape");
}

/* --- careers --- */

static void
test_career_container(void)
{
	g_autoptr(LfCareer) career = NULL;
	g_autoptr(LfCareer) copy = NULL;
	g_autoptr(GPtrArray) classes = NULL;

	career = lf_career_new();
	g_assert_cmpint(career->attributes[LF_ATTRIBUTE_SPEED], ==, 50);
	g_assert_cmpint(career->primary_skills[0], ==, LF_SKILL_NONE);
	g_assert_false(lf_career_has_skill(career, LF_SKILL_NONE));
	career->major_skills[1] = LF_SKILL_LONG_BLADE;
	career->name = g_strdup("Spellsword");
	g_assert_true(lf_career_has_skill(career, LF_SKILL_LONG_BLADE));
	g_assert_false(lf_career_has_skill(career, LF_SKILL_AXE));

	copy = lf_career_copy(career);
	g_free(copy->name);
	copy->name = g_strdup("Changed");
	g_assert_cmpstr(career->name, ==, "Spellsword");

	/* class lookup by name, case-insensitive, NULL holes allowed */
	classes = g_ptr_array_new_with_free_func((GDestroyNotify)lf_career_unref);
	g_ptr_array_add(classes, NULL);
	g_ptr_array_add(classes, lf_career_ref(career));
	g_assert_cmpint(lf_class_file_find_class(classes, "spellSWORD"), ==, 1);
	g_assert_cmpint(lf_class_file_find_class(classes, "Knight"), ==, -1);
	g_assert_cmpint(lf_class_file_find_class(NULL, "Knight"), ==, -1);
}

/* the synthetic data writers produce exact records */
static void
test_fixture_records(void)
{
	LfTmCareer career;
	g_autoptr(GBytes) record = NULL;
	g_autoptr(GBytes) bsa = NULL;
	g_autoptr(GBytes) exe = NULL;
	g_autoptr(LfBsaFile) archive = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *data;

	lf_tm_career_init(&career, "TestClass00");
	record = lf_tm_career_record(&career);
	g_assert_cmpuint(g_bytes_get_size(record), ==, LF_CAREER_RECORD_SIZE);
	data = (const guint8 *)g_bytes_get_data(record, NULL);
	g_assert_cmpstr((const gchar *)data + 28, ==, "TestClass00");
	g_assert_cmpuint(data[58], ==, 50);

	bsa = lf_tm_monster_bsa(LF_TM_MONSTER_COUNT);
	archive = lf_bsa_file_new_from_bytes(bsa, "MONSTER.BSA", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_bsa_file_get_count(archive), ==, LF_TM_MONSTER_COUNT);
	g_assert_cmpstr(lf_bsa_file_get_record_name(archive, 2), ==, "ENEMY002.CFG");

	exe = lf_tm_fall_exe();
	g_assert_cmpuint(g_bytes_get_size(exe), ==,
	                 LF_TM_FALL_EXE_ITEMS_OFFSET + LF_ITEMS_FILE_ITEM_COUNT * LF_ITEMS_FILE_RECORD_SIZE + 256);
}

/* --- spawn records of the dungeon builder --- */

static void
test_dungeon_spawns(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRdbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	const LfSceneSpawn *spawn;
	static const LfSpawnKind kinds[4] = {
		LF_SPAWN_KIND_FIXED_ENEMY, LF_SPAWN_KIND_RANDOM_ENEMY,
		LF_SPAWN_KIND_RANDOM_TREASURE, LF_SPAWN_KIND_FIXED_TREASURE
	};
	guint i;

	root = g_dir_make_tmp("lf-m3-contract-XXXXXX", NULL);
	arena2 = lf_td_make_arena2(root);
	lf_td_add_interior_data(arena2);
	vfs = lf_vfs_new(arena2);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	scene = lf_scene_new(assets, hooks);

	bytes = lf_tb_rdb_spawns();
	block = lf_rdb_block_new_from_bytes(bytes, "W0000005.RDB", -1, &error);
	g_assert_no_error(error);
	g_assert_true(lf_dungeon_builder_add_rdb(scene, block, 1, 2, TRUE, NULL, NULL, &error));
	g_assert_no_error(error);

	/* four markers in file order; the start marker is no spawn */
	g_assert_cmpuint(lf_scene_get_spawn_count(scene), ==, 4);
	for (i = 0; i < 4; i++) {
		spawn = lf_scene_get_spawn(scene, i);
		g_assert_nonnull(spawn);
		g_assert_cmpint(spawn->kind, ==, kinds[i]);
		g_assert_cmpint(spawn->block_x, ==, 1);
		g_assert_cmpint(spawn->block_z, ==, 2);
		g_assert_true(spawn->starting_block);
		/* the marker's object load id: the spawned thing's save id */
		g_assert_cmpuint(spawn->load_id, ==,
		                 lf_scene_object_make_load_id("W0000005.RDB", (1u << 16) | 2u,
		                                              (guint32)lf_tb_rdb_spawns_offset(i + 2)));
	}
	g_assert_null(lf_scene_get_spawn(scene, 4));

	/* fixed enemy: the low byte is the mobile id (1, an imp) */
	spawn = lf_scene_get_spawn(scene, 0);
	g_assert_cmpint(spawn->texture_archive, ==, 199);
	g_assert_cmpint(spawn->texture_record, ==, 16);
	g_assert_cmpuint(spawn->faction_or_mobile_id & 0xff, ==, 1);
	g_assert_cmpuint(spawn->sound_index, ==, 0x83);
	spawn = lf_scene_get_spawn(scene, 3);
	g_assert_cmpint(spawn->texture_archive, ==, 216);
	g_assert_cmpint(spawn->texture_record, ==, 2);

	g_clear_object(&scene);
	lf_td_rm_rf(root);
}

static void
test_scene_spawn_registry(void)
{
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfSceneSpawn) copy = NULL;
	LfSceneSpawn spawn;

	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new("/nonexistent");
	assets = lf_assets_new(vfs, hooks);
	scene = lf_scene_new(assets, hooks);
	g_assert_cmpuint(lf_scene_get_spawn_count(scene), ==, 0);

	memset(&spawn, 0, sizeof(spawn));
	spawn.kind = LF_SPAWN_KIND_RANDOM_TREASURE;
	spawn.load_id = 42;
	spawn.position[1] = 3.0f;
	lf_scene_add_spawn(scene, &spawn);
	spawn.load_id = 43;
	g_assert_cmpuint(lf_scene_get_spawn(scene, 0)->load_id, ==, 42);

	copy = lf_scene_spawn_copy(lf_scene_get_spawn(scene, 0));
	g_assert_cmpfloat(copy->position[1], ==, 3.0f);
}

/* --- the session's M3 objects --- */

typedef struct {
	gint     clip;
	gboolean positional;
	gdouble  x;
	gdouble  volume;
	guint    opened;
} SignalLog;

static void
on_sound(
	LfSession *session,
	gint       clip,
	gboolean   positional,
	gdouble    x,
	gdouble    y,
	gdouble    z,
	gdouble    volume,
	gpointer   user_data
){
	SignalLog *log;

	(void)session;
	(void)y;
	(void)z;
	log = (SignalLog *)user_data;
	log->clip = clip;
	log->positional = positional;
	log->x = x;
	log->volume = volume;
}

static void
on_container_opened(
	LfSession   *session,
	LfContainer *container,
	gpointer     user_data
){
	(void)session;
	g_assert_true(LF_IS_CONTAINER(container));
	((SignalLog *)user_data)->opened++;
}

static void
test_session_objects(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfContainer) container = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *key = NULL;
	SignalLog log;
	gfloat position[3] = { 1.0f, 2.0f, 3.0f };

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);

	/* every M3 subsystem exists; data-backed ones may be absent */
	g_assert_nonnull(lf_session_get_random(session));
	g_assert_nonnull(lf_session_get_tables(session));
	g_assert_nonnull(lf_session_get_player(session));
	g_assert_nonnull(lf_session_get_entities(session));
	g_assert_nonnull(lf_session_get_loot(session));
	g_assert_nonnull(lf_session_get_melee(session));
	g_assert_nonnull(lf_session_get_save_game(session));
	g_assert_null(lf_session_get_monsters(session));
	g_assert_null(lf_session_get_items_file(session));
	g_assert_false(lf_session_is_player_dead(session));
	g_assert_cmpuint(lf_random_get_seed(lf_session_get_random(session)), ==,
	                 lf_session_get_seed(session));
	g_assert_cmpuint(lf_entity_get_load_id(LF_ENTITY(lf_session_get_player(session))), ==,
	                 LF_ENTITY_PLAYER_LOAD_ID);
	g_assert_true(lf_entity_manager_get_player(lf_session_get_entities(session)) ==
	              lf_session_get_player(session));

	/* the frozen space keys */
	key = lf_world_get_space_key(lf_session_get_world(session));
	g_assert_cmpstr(key, ==, "none");
	g_clear_pointer(&key, g_free);
	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	key = lf_world_get_space_key(lf_session_get_world(session));
	g_assert_cmpstr(key, ==, "dungeon:101,200");

	/* the new game made a player entity with the quick character's name */
	g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(lf_session_get_player(session))), ==,
	                lf_session_get_player_name(session));

	/* sound requests and container openings are signals */
	memset(&log, 0, sizeof(log));
	log.clip = -1;
	g_signal_connect(session, "sound", G_CALLBACK(on_sound), &log);
	g_signal_connect(session, "container-opened", G_CALLBACK(on_container_opened), &log);
	lf_session_play_sound(session, LF_SOUND_CLIP_HIT1, position, 2.0f);
	g_assert_cmpint(log.clip, ==, LF_SOUND_CLIP_HIT1);
	g_assert_true(log.positional);
	g_assert_cmpfloat(log.x, ==, 1.0);
	g_assert_cmpfloat(log.volume, ==, 1.0);
	lf_session_play_sound(session, LF_SOUND_CLIP_PARRY1, NULL, 0.5f);
	g_assert_false(log.positional);
	container = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, 7, position);
	lf_session_open_container(session, container);
	g_assert_cmpuint(log.opened, ==, 1);

	/* debug.god-mode reaches the player live */
	g_assert_false(lf_player_get_god_mode(lf_session_get_player(session)));
	g_object_set(world.config, "debug-god-mode", TRUE, NULL);
	g_assert_true(lf_player_get_god_mode(lf_session_get_player(session)));

	/* the player follows the motor every tick */
	lf_session_step(session, 1.0 / 60.0);
	{
		gfloat feet[3];
		gfloat entity[3];

		lf_session_get_player_position(session, feet);
		lf_entity_get_position(LF_ENTITY(lf_session_get_player(session)), entity);
		g_assert_cmpfloat_with_epsilon(entity[0], feet[0], 1e-4);
		g_assert_cmpfloat_with_epsilon(entity[2], feet[2], 1e-4);
	}

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_session_signals(void)
{
	g_autoptr(GTypeClass) klass = NULL;
	GSignalQuery query;
	guint id;

	klass = (GTypeClass *)g_type_class_ref(LF_TYPE_SESSION);
	id = g_signal_lookup("sound", LF_TYPE_SESSION);
	g_assert_cmpuint(id, !=, 0);
	g_signal_query(id, &query);
	g_assert_cmpuint(query.n_params, ==, 6);
	g_assert_cmpuint(g_signal_lookup("container-opened", LF_TYPE_SESSION), !=, 0);
	g_assert_cmpuint(g_signal_lookup("player-died", LF_TYPE_SESSION), !=, 0);
}

/* --- entities --- */

static void
test_entity_container(void)
{
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfCareer) career = NULL;
	LfEntity *entity;
	gfloat health;
	gfloat fatigue;
	gfloat magicka;
	gfloat feet[3] = { 4.0f, 5.0f, 6.0f };
	gfloat out[3];

	career = lf_career_new();
	career->tolerances[LF_RESISTANCE_FIRE] = LF_TOLERANCE_IMMUNE;
	player = lf_player_new("Tester", career);
	entity = LF_ENTITY(player);

	g_assert_cmpint(lf_entity_get_kind(entity), ==, LF_ENTITY_KIND_PLAYER);
	g_assert_cmpstr(lf_entity_get_name(entity), ==, "Tester");
	g_assert_true(lf_entity_get_career(entity) == career);
	g_assert_cmpint(lf_entity_get_team(entity), ==, LF_MOBILE_TEAM_PLAYER_ALLY);
	g_assert_cmpint(lf_entity_get_tolerance(entity, LF_RESISTANCE_FIRE), ==, LF_TOLERANCE_IMMUNE);
	g_assert_cmpint(lf_entity_get_level(entity), ==, 1);
	g_assert_nonnull(lf_entity_get_items(entity));
	g_assert_nonnull(lf_entity_get_equipment(entity));
	g_assert_null(lf_equip_table_get_item(lf_entity_get_equipment(entity), LF_EQUIP_SLOT_RIGHT_HAND));

	/* vitals clamp and report fractions */
	lf_entity_set_max_health(entity, 40);
	lf_entity_set_health(entity, 100);
	g_assert_cmpint(lf_entity_get_health(entity), ==, 40);
	lf_entity_set_health(entity, 10);
	lf_entity_get_vital_fractions(entity, &health, &fatigue, &magicka);
	g_assert_cmpfloat_with_epsilon(health, 0.25f, 1e-6);
	g_assert_cmpfloat_with_epsilon(fatigue, 1.0f, 1e-6);
	/* the career's spell points give the player a full magicka pool */
	g_assert_cmpfloat(magicka, >=, 0.0f);
	g_assert_cmpfloat(magicka, <=, 1.0f);

	lf_entity_set_permanent_attribute(entity, LF_ATTRIBUTE_STRENGTH, 500);
	g_assert_cmpint(lf_entity_get_attribute(entity, LF_ATTRIBUTE_STRENGTH), ==,
	                LF_FORMULAS_MAX_STAT_VALUE);
	lf_entity_set_skill(entity, LF_SKILL_LONG_BLADE, 35);
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_LONG_BLADE), ==, 35);
	lf_entity_set_position(entity, feet);
	lf_entity_get_position(entity, out);
	g_assert_cmpfloat(out[2], ==, 6.0f);

	g_assert_false(lf_player_get_god_mode(player));
	lf_player_set_god_mode(player, TRUE);
	g_assert_true(lf_player_get_god_mode(player));
	g_assert_false(lf_player_is_weapon_ready(player));
}

static void
test_entity_manager_registry(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEntityManager) manager = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfPlayer) other = NULL;
	gfloat feet[3] = { 1.0f, 0.0f, 1.0f };
	gfloat offset[3] = { 10.0f, 0.0f, 0.0f };
	gfloat at[3] = { 0.0f, 0.0f, 0.0f };
	gfloat distance;

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	random = lf_random_new(7);
	manager = lf_entity_manager_new(config, hooks, NULL, NULL, random);
	player = lf_player_new("Me", NULL);
	lf_entity_manager_set_player(manager, player);

	/* a second player-like entity stands in for an enemy here */
	other = lf_player_new("Other", NULL);
	lf_entity_set_load_id(LF_ENTITY(other), 99);
	lf_entity_set_position(LF_ENTITY(other), feet);
	lf_entity_manager_add(manager, LF_ENTITY(other));
	g_assert_cmpuint(lf_entity_manager_get_count(manager), ==, 1);
	g_assert_true(lf_entity_manager_find(manager, 99) == LF_ENTITY(other));
	g_assert_true(lf_entity_manager_find(manager, LF_ENTITY_PLAYER_LOAD_ID) == LF_ENTITY(player));
	g_assert_cmpuint(lf_entity_manager_get_alive_count(manager), ==, 1);
	g_assert_true(lf_entity_manager_find_nearest(manager, at, 5.0f, TRUE, &distance) ==
	              LF_ENTITY(other));
	g_assert_cmpfloat_with_epsilon(distance, G_SQRT2, 1e-5);

	lf_entity_manager_translate(manager, offset);
	lf_entity_get_position(LF_ENTITY(other), feet);
	g_assert_cmpfloat(feet[0], ==, 11.0f);
	g_assert_null(lf_entity_manager_find_nearest(manager, at, 5.0f, TRUE, NULL));

	g_assert_true(lf_entity_manager_remove(manager, LF_ENTITY(other)));
	g_assert_false(lf_entity_manager_remove(manager, LF_ENTITY(other)));
	g_assert_cmpuint(lf_entity_manager_get_count(manager), ==, 0);
}

/* --- items and containers --- */

static void
test_container_record(void)
{
	g_autoptr(LfContainer) container = NULL;
	g_autoptr(LfPlayer) owner = NULL;
	gfloat position[3] = { 1.0f, 2.0f, 3.0f };
	gfloat out[3];
	gint archive;
	gint record;

	container = lf_container_new(LF_CONTAINER_KIND_CORPSE, 1234, position);
	g_assert_cmpint(lf_container_get_kind(container), ==, LF_CONTAINER_KIND_CORPSE);
	g_assert_cmpuint(lf_container_get_load_id(container), ==, 1234);
	lf_container_get_position(container, out);
	g_assert_cmpfloat(out[1], ==, 2.0f);
	g_assert_nonnull(lf_container_get_items(container));
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(container)), ==, 0);
	lf_container_get_texture(container, &archive, &record);
	g_assert_cmpint(archive, ==, -1);
	lf_container_set_texture(container, 216, 3);
	lf_container_get_texture(container, &archive, &record);
	g_assert_cmpint(record, ==, 3);
	lf_container_set_name(container, "TestMonster0");
	g_assert_cmpstr(lf_container_get_name(container), ==, "TestMonster0");

	/* the corpse's entity is a weak reference */
	owner = lf_player_new("Owner", NULL);
	lf_container_set_entity(container, LF_ENTITY(owner));
	g_assert_true(lf_container_get_entity(container) == LF_ENTITY(owner));
	g_clear_object(&owner);
	g_assert_null(lf_container_get_entity(container));
}

/* --- saves --- */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)user_data;
	(void)error;
	return g_variant_new_int32(1);
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	(void)state;
	(void)user_data;
	(void)error;
	return TRUE;
}

static void
test_save_slots_and_sections(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *expected = NULL;
	LfSaveGame *save;

	g_assert_true(lf_save_game_is_valid_slot_name(LF_SAVE_QUICK_SLOT));
	g_assert_true(lf_save_game_is_valid_slot_name("my_save-2"));
	g_assert_false(lf_save_game_is_valid_slot_name(""));
	g_assert_false(lf_save_game_is_valid_slot_name("../escape"));
	g_assert_false(lf_save_game_is_valid_slot_name("a b"));
	g_assert_false(lf_save_game_is_valid_slot_name(NULL));

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	save = lf_session_get_save_game(session);

	/* saves.dir null: $XDG_DATA_HOME/librefall/saves (isolated in tests) */
	expected = g_build_filename(g_get_user_data_dir(), "librefall", "saves", NULL);
	g_assert_cmpstr(lf_save_game_get_directory(save), ==, expected);
	lf_save_game_set_directory(save, "/tmp/elsewhere");
	g_assert_cmpstr(lf_save_game_get_directory(save), ==, "/tmp/elsewhere");

	/* mod sections: built-in and duplicate names are refused */
	g_assert_false(lf_save_game_register_section(save, "player", 1, section_save, section_load,
	                                             NULL, NULL));
	g_assert_true(lf_save_game_register_section(save, "my-mod", 1, section_save, section_load,
	                                            NULL, NULL));
	g_assert_false(lf_save_game_register_section(save, "my-mod", 1, section_save, section_load,
	                                             NULL, NULL));
	g_assert_true(lf_save_game_unregister_section(save, "my-mod"));
	g_assert_false(lf_save_game_unregister_section(save, "my-mod"));
	g_assert_false(lf_save_game_is_loading(save));

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* --- weapon files --- */

static void
test_weapon_cif_names(void)
{
	g_assert_cmpstr(lf_weapon_view_get_cif_name(LF_WEAPON_TYPE_MELEE), ==, "WEAPON10.CIF");
	g_assert_cmpstr(lf_weapon_view_get_cif_name(LF_WEAPON_TYPE_LONG_BLADE), ==, "WEAPON04.CIF");
	g_assert_cmpstr(lf_weapon_view_get_cif_name(LF_WEAPON_TYPE_DAGGER_MAGIC), ==, "WEAPO102.CIF");
	g_assert_cmpstr(lf_weapon_view_get_cif_name(LF_WEAPON_TYPE_BOW), ==, "WEAPON09.CIF");
	g_assert_null(lf_weapon_view_get_cif_name(LF_WEAPON_TYPE_NONE));
}

/* --- command line --- */

static void
test_cli_load_checks(void)
{
	LfTsWorld world;
	static const gchar * const bad_slot[] = { "--load", "../etc", NULL };
	static const gchar * const with_new_game[] = { "--load", "quicksave", "--new-game", NULL };
	static const gchar * const with_viewer[] = { "--load", "quicksave", "--dungeon", "Castle Test", NULL };
	gint status;

	lf_ts_world_setup(&world);
	status = lf_ts_run_librefall(world.arena2, bad_slot, NULL, NULL);
	g_assert_cmpint(status, ==, 1);
	status = lf_ts_run_librefall(world.arena2, with_new_game, NULL, NULL);
	g_assert_cmpint(status, ==, 1);
	status = lf_ts_run_librefall(world.arena2, with_viewer, NULL, NULL);
	g_assert_cmpint(status, ==, 1);
	lf_ts_world_teardown(&world);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/m3-contract/hooks/nicks-and-reductions", test_hook_nicks_and_reductions);
	g_test_add_func("/m3-contract/hooks/damage-transform", test_damage_is_transform);
	g_test_add_func("/m3-contract/enums/nicks", test_enum_nicks);
	g_test_add_func("/m3-contract/config/defaults", test_config_defaults);
	g_test_add_func("/m3-contract/careers/container", test_career_container);
	g_test_add_func("/m3-contract/fixtures/records", test_fixture_records);
	g_test_add_func("/m3-contract/scene/spawn-registry", test_scene_spawn_registry);
	g_test_add_func("/m3-contract/dungeon/spawns", test_dungeon_spawns);
	g_test_add_func("/m3-contract/session/objects", test_session_objects);
	g_test_add_func("/m3-contract/session/signals", test_session_signals);
	g_test_add_func("/m3-contract/entity/container", test_entity_container);
	g_test_add_func("/m3-contract/entity-manager/registry", test_entity_manager_registry);
	g_test_add_func("/m3-contract/items/container", test_container_record);
	g_test_add_func("/m3-contract/save/slots-and-sections", test_save_slots_and_sections);
	g_test_add_func("/m3-contract/combat/cif-names", test_weapon_cif_names);
	g_test_add_func("/m3-contract/cli/load-checks", test_cli_load_checks);

	return g_test_run();
}

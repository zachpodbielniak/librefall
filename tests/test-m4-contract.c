/*
 * test-m4-contract.c - the stable parts of the M4 contract
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Checks what every M4 unit codes against and must never drift: hook
 * nicks, numbering and reductions, the new enums and error codes, the
 * configuration keys and bindings, the front end's first stage and its
 * quick start, the SoundFont search, the session's M4 objects, the
 * character document record, the new windows' roots and actions, the
 * scene light records, the headless harness (always the quick start)
 * and the shared fixtures.  Behaviour the units implement is tested in
 * their own files, so nothing here asserts LF_ERROR_NOT_IMPLEMENTED.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m4.h"
#include "fixtures/lf-test-session.h"

/* --- hooks --- */

static void
test_hook_nicks_and_reductions(void)
{
	static const struct {
		LfHookPoint      point;
		const gchar     *nick;
		LfHookReduction  reduction;
	} expected[] = {
		{ LF_HOOK_CHARACTER_CREATED, "character-created", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_REST_START, "rest-start", LF_HOOK_REDUCTION_DECISION },
		{ LF_HOOK_REST_END, "rest-end", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_MUSIC_CHANGED, "music-changed", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_VIDEO_STARTED, "video-started", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_VIDEO_FINISHED, "video-finished", LF_HOOK_REDUCTION_BROADCAST },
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

	/* append-only numbering: M4 points follow save-slot-written, M5's
	 * follow video-finished */
	g_assert_cmpint(LF_HOOK_CHARACTER_CREATED, ==, LF_HOOK_SAVE_SLOT_WRITTEN + 1);
	g_assert_cmpint(LF_HOOK_VIDEO_FINISHED + 1, ==, LF_HOOK_SPELL_CAST);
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
	/* races keep Daggerfall Unity's numbers (the classic save ids) */
	check_nick(LF_TYPE_RACE, LF_RACE_BRETON, "breton");
	check_nick(LF_TYPE_RACE, LF_RACE_ARGONIAN, "argonian");
	g_assert_cmpint(LF_RACE_BRETON, ==, 1);
	g_assert_cmpint(LF_RACE_ARGONIAN, ==, 8);
	check_nick(LF_TYPE_REFLEXES, LF_REFLEXES_VERY_HIGH, "very-high");
	g_assert_cmpint(LF_REFLEXES_AVERAGE, ==, 2);
	check_nick(LF_TYPE_BIOGRAPHY_MODIFIER, LF_BIOGRAPHY_MODIFIER_REACTION, "reaction");
	check_nick(LF_TYPE_SOCIAL_GROUP, LF_SOCIAL_GROUP_UNDERWORLD, "underworld");
	check_nick(LF_TYPE_CHARGEN_STEP, LF_CHARGEN_STEP_BONUS_STATS, "bonus-stats");
	check_nick(LF_TYPE_CHARGEN_STEP, LF_CHARGEN_STEP_DONE, "done");
	check_nick(LF_TYPE_REST_MODE, LF_REST_MODE_LOITER, "loiter");
	check_nick(LF_TYPE_REST_END_REASON, LF_REST_END_REASON_LOITER_LIMIT, "loiter-limit");
	check_nick(LF_TYPE_MUSIC_ENVIRONMENT, LF_MUSIC_ENVIRONMENT_DUNGEON_INTERIOR,
	           "dungeon-interior");
	check_nick(LF_TYPE_MUSIC_WEATHER, LF_MUSIC_WEATHER_SNOW, "snow");
	check_nick(LF_TYPE_MUSIC_PLAYLIST, LF_MUSIC_PLAYLIST_KNIGHT, "knight");
	check_nick(LF_TYPE_AMBIENT_PRESET, LF_AMBIENT_PRESET_CLEAR_NIGHT, "clear-night");
	check_nick(LF_TYPE_FRONT_END_STAGE, LF_FRONT_END_STAGE_CHARGEN, "chargen");
	check_nick(LF_TYPE_SCENE_LIGHT_KIND, LF_SCENE_LIGHT_KIND_MARKER, "marker");
	check_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_CHARACTER_SHEET, "character-sheet");
	check_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_OPTIONS, "options");

	/* error codes are append-only too */
	g_assert_cmpint(LF_ERROR_NOT_ALLOWED, ==, LF_ERROR_INCOMPATIBLE + 1);
	g_assert_cmpint(LF_ERROR_CANCELLED, ==, LF_ERROR_NOT_ALLOWED + 1);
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
	g_auto(GStrv) keys = NULL;

	config = lf_config_new();
	check_option(config, "video.intro", "true");
	check_option(config, "start.skip-intro", "false");
	check_option(config, "start.skip-chargen", "false");
	check_option(config, "start.quick-character", "false");
	check_option(config, "audio.soundfont", "null");
	check_option(config, "audio.music-enabled", "true");
	check_option(config, "audio.alternate-music", "false");
	check_option(config, "enhancements.dungeon-ambient-light-scale", "1");
	check_option(config, "enhancements.night-ambient-light-scale", "1");
	check_option(config, "enhancements.player-torch-light-scale", "1");
	check_option(config, "enhancements.player-torch-from-items", "false");
	check_option(config, "enhancements.loiter-limit-hours", "3");
	check_option(config, "controls.head-bobbing", "true");

	/* ranges */
	g_assert_false(lf_config_set_from_string(config, "enhancements.loiter-limit-hours", "0",
	                                         &error));
	g_clear_error(&error);
	/* U8.7: the light scales reach 4 (brighter than classic) */
	g_assert_false(lf_config_set_from_string(config,
	                                         "enhancements.dungeon-ambient-light-scale", "5",
	                                         &error));
	g_clear_error(&error);

	/* the M4 bindings */
	{
		const gchar * const *sheet;
		const gchar * const *rest;

		sheet = lf_config_get_binding(config, "character-sheet");
		rest = lf_config_get_binding(config, "rest");
		g_assert_nonnull(sheet);
		g_assert_cmpstr(sheet[0], ==, "F7");
		g_assert_nonnull(rest);
		g_assert_cmpstr(rest[0], ==, "R");
	}

	keys = lf_config_list_keys();
	g_assert_true(g_strv_contains((const gchar * const *)keys, "audio.soundfont"));
	g_assert_true(g_strv_contains((const gchar * const *)keys, "video.intro"));
}

/* the options window saves through lf_config_save_yaml_file() */
static void
test_config_save_yaml(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfConfig) back = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *user = NULL;
	gboolean in_dungeon;

	config = lf_config_new();
	g_object_set(config, "start-in-dungeon", FALSE, NULL);
	path = g_build_filename(g_get_user_config_dir(), "nested", "dir", "config.yaml", NULL);
	g_assert_true(lf_config_save_yaml_file(config, path, &error));
	g_assert_no_error(error);

	back = lf_config_new();
	g_assert_true(lf_config_load_yaml_file(back, path, &error));
	g_assert_no_error(error);
	g_object_get(back, "start-in-dungeon", &in_dungeon, NULL);
	g_assert_false(in_dungeon);

	/* NULL is the user file (isolated by the test harness) */
	user = lf_config_get_user_yaml_path();
	g_assert_true(g_str_has_prefix(user, g_get_user_config_dir()));
	g_assert_true(g_str_has_suffix(user, "librefall/config.yaml"));
	g_assert_true(lf_config_save_yaml_file(config, NULL, &error));
	g_assert_no_error(error);
	g_assert_true(g_file_test(user, G_FILE_TEST_IS_REGULAR));
}

/* --- front end --- */

static void
test_front_end_first_stage(void)
{
	g_autoptr(LfConfig) config = NULL;

	config = lf_config_new();
	g_assert_cmpint(lf_front_end_resolve_first_stage(config), ==, LF_FRONT_END_STAGE_INTRO);
	g_object_set(config, "video-intro", FALSE, NULL);
	g_assert_cmpint(lf_front_end_resolve_first_stage(config), ==, LF_FRONT_END_STAGE_TITLE);
	g_object_set(config, "start-skip-intro", TRUE, NULL);
	g_assert_cmpint(lf_front_end_resolve_first_stage(config), ==, LF_FRONT_END_STAGE_CHARGEN);
	g_object_set(config, "start-skip-chargen", TRUE, NULL);
	g_assert_cmpint(lf_front_end_resolve_first_stage(config), ==, LF_FRONT_END_STAGE_GAME);
	g_object_set(config, "start-skip-chargen", FALSE, "start-quick-character", TRUE, NULL);
	g_assert_cmpint(lf_front_end_resolve_first_stage(config), ==, LF_FRONT_END_STAGE_GAME);

	g_assert_cmpstr(lf_front_end_get_intro_videos()[0], ==, "ANIM0000.VID");
	g_assert_cmpstr(lf_front_end_get_intro_videos()[2], ==, "DAG2.VID");
	g_assert_null(lf_front_end_get_intro_videos()[3]);
}

static void
count_signal(gpointer user_data)
{
	(*(guint *)user_data)++;
}

static void
test_front_end_quick_start(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfFrontEnd) front_end = NULL;
	g_autoptr(GError) error = NULL;
	guint started;
	guint stages;

	lf_ts_world_setup(&world);
	g_object_set(world.config, "start-skip-intro", TRUE, "start-quick-character", TRUE, NULL);
	session = lf_ts_world_new_session(&world);
	front_end = lf_front_end_new(session);
	g_assert_true(lf_front_end_get_session(front_end) == session);
	g_assert_null(lf_front_end_get_chargen(front_end));

	started = 0;
	stages = 0;
	g_signal_connect_swapped(front_end, "game-started", G_CALLBACK(count_signal), &started);
	g_signal_connect_swapped(front_end, "stage-changed", G_CALLBACK(count_signal), &stages);
	g_assert_true(lf_front_end_begin(front_end, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_front_end_get_stage(front_end), ==, LF_FRONT_END_STAGE_GAME);
	g_assert_cmpuint(started, ==, 1);
	g_assert_cmpuint(stages, ==, 1);
	g_assert_cmpstr(lf_session_get_player_name(session), ==, LF_NEW_GAME_QUICK_NAME);

	/* once playing, new game is refused; the title comes back only
	 * through lf_front_end_return_to_title() (the death screen) */
	g_assert_false(lf_front_end_new_game(front_end, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_front_end_return_to_title(front_end);
	g_assert_cmpint(lf_front_end_get_stage(front_end), ==, LF_FRONT_END_STAGE_TITLE);
	g_assert_cmpuint(stages, ==, 2);
	g_assert_true(lf_front_end_start_game(front_end, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_front_end_get_stage(front_end), ==, LF_FRONT_END_STAGE_GAME);
	g_assert_cmpuint(started, ==, 2);

	g_clear_object(&front_end);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_front_end_title(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfFrontEnd) front_end = NULL;
	g_autoptr(GError) error = NULL;
	gint exit_code;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	front_end = lf_front_end_new(session);
	g_assert_true(lf_front_end_begin(front_end, &error));
	g_assert_cmpint(lf_front_end_get_stage(front_end), ==, LF_FRONT_END_STAGE_INTRO);
	lf_front_end_intro_finished(front_end);
	g_assert_cmpint(lf_front_end_get_stage(front_end), ==, LF_FRONT_END_STAGE_TITLE);

	/* a missing slot keeps the title */
	g_assert_false(lf_front_end_load_game(front_end, "missing", &error));
	g_assert_nonnull(error);
	g_assert_cmpint(lf_front_end_get_stage(front_end), ==, LF_FRONT_END_STAGE_TITLE);

	lf_front_end_quit(front_end);
	g_assert_true(lf_session_get_quit_requested(session, &exit_code));
	g_assert_cmpint(exit_code, ==, 0);

	g_clear_object(&front_end);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* --- audio --- */

static void
test_soundfont_search(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *found = NULL;
	g_autofree gchar *path = NULL;
	const gchar * const *candidates;

	candidates = lf_music_player_get_soundfont_candidates();
	g_assert_cmpstr(candidates[0], ==, "/usr/share/soundfonts/default.sf2");
	g_assert_cmpstr(candidates[1], ==, "/usr/share/soundfonts/FluidR3_GM.sf2");
	g_assert_cmpstr(candidates[2], ==, "/usr/share/sounds/sf2/FluidR3_GM.sf2");
	g_assert_null(candidates[3]);

	/* an explicit but missing SoundFont is an error, not a fallback */
	config = lf_config_new();
	path = g_build_filename(g_get_user_data_dir(), "missing.sf2", NULL);
	g_object_set(config, "audio-soundfont", path, NULL);
	found = lf_music_player_find_soundfont(config, &error);
	g_assert_null(found);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* an existing explicit one wins */
	g_assert_true(g_mkdir_with_parents(g_get_user_data_dir(), 0755) == 0);
	g_assert_true(g_file_set_contents(path, "RIFF", 4, NULL));
	found = lf_music_player_find_soundfont(config, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(found, ==, path);
}

/* --- session wiring --- */

static void
test_session_objects(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	gfloat ambient[3];
	guint i;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);

	g_assert_true(LF_IS_PROGRESSION(lf_session_get_progression(session)));
	g_assert_true(LF_IS_REST(lf_session_get_rest(session)));
	g_assert_true(LF_IS_MUSIC(lf_session_get_music(session)));
	g_assert_true(LF_IS_AMBIENCE(lf_session_get_ambience(session)));
	g_assert_true(LF_IS_LIGHTING(lf_session_get_lighting(session)));

	/* the progression follows the session's player */
	g_assert_true(lf_progression_get_player(lf_session_get_progression(session)) ==
	              lf_session_get_player(session));
	{
		g_autoptr(LfPlayer) other = NULL;

		other = lf_player_new(NULL, NULL);
		lf_session_set_player(session, other);
		g_assert_true(lf_progression_get_player(lf_session_get_progression(session)) == other);
	}

	/* nothing rests, plays or lights before a new game */
	g_assert_false(lf_rest_is_resting(lf_session_get_rest(session)));
	g_assert_cmpint(lf_music_get_playlist(lf_session_get_music(session)), ==,
	                LF_MUSIC_PLAYLIST_NONE);
	g_assert_null(lf_music_get_song(lf_session_get_music(session)));
	lf_lighting_get_ambient(lf_session_get_lighting(session), ambient);
	for (i = 0; i < 3; i++)
		g_assert_cmpfloat(ambient[i], >, 0.0f);

	/* ticks run with every M4 subsystem */
	lf_session_step(session, 1.0 / 60.0);

	/* the progression is a save section */
	g_assert_true(lf_save_game_unregister_section(lf_session_get_save_game(session),
	                                              "progression"));

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* --- player record --- */

static void
test_player_record(void)
{
	g_autoptr(LfPlayer) player = NULL;

	player = lf_player_new(NULL, NULL);
	lf_player_set_race(player, LF_RACE_KHAJIIT);
	lf_player_set_face_index(player, 4);
	lf_player_set_reflexes(player, LF_REFLEXES_LOW);
	lf_player_set_reputation(player, LF_SOCIAL_GROUP_MERCHANTS, 150);
	lf_player_set_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_AVOID_HIT, 4);
	g_assert_cmpint(lf_player_get_race(player), ==, LF_RACE_KHAJIIT);
	g_assert_cmpint(lf_player_get_face_index(player), ==, 4);
	g_assert_cmpint(lf_player_get_reflexes(player), ==, LF_REFLEXES_LOW);
	g_assert_cmpint(lf_player_get_reputation(player, LF_SOCIAL_GROUP_MERCHANTS), ==, 100);
	g_assert_cmpint(lf_player_get_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_AVOID_HIT),
	                ==, 4);

	/* the record survives the player's save state */
	{
		g_autoptr(GVariant) state = NULL;
		g_autoptr(LfPlayer) back = NULL;
		g_autoptr(GError) error = NULL;

		state = lf_entity_save_state(LF_ENTITY(player));
		back = lf_player_new(NULL, NULL);
		g_assert_true(lf_entity_restore_state(LF_ENTITY(back), state, NULL, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_player_get_race(back), ==, LF_RACE_KHAJIIT);
		g_assert_cmpint(lf_player_get_reflexes(back), ==, LF_REFLEXES_LOW);
		g_assert_cmpint(lf_player_get_reputation(back, LF_SOCIAL_GROUP_MERCHANTS), ==, 100);
	}
}

/* --- character document --- */

static void
test_character_document(void)
{
	g_autoptr(LfCharacterDocument) doc = NULL;
	g_autoptr(LfCharacterDocument) copy = NULL;
	g_autoptr(LfCareer) career = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfNewGameOptions) options_copy = NULL;
	const gchar *effects[] = { "GP + 100", NULL };
	const gchar *story[] = { "line one", NULL };

	doc = lf_character_document_new();
	g_assert_cmpint(doc->race, ==, LF_RACE_NONE);
	g_assert_cmpint(doc->class_index, ==, LF_CHARACTER_DOCUMENT_NO_CLASS);
	g_assert_cmpint(doc->reflexes, ==, LF_REFLEXES_AVERAGE);
	g_assert_null(doc->name);

	career = lf_career_new();
	lf_character_document_set_career(doc, career, 3, FALSE);
	lf_character_document_set_name(doc, "Tester");
	lf_character_document_set_biography(doc, effects, story);
	doc->race = LF_RACE_NORD;

	/* deep copies: the career and the strings */
	copy = lf_character_document_copy(doc);
	g_assert_true(copy->career != doc->career);
	g_assert_cmpstr(copy->name, ==, "Tester");
	g_assert_cmpstr(copy->biography_effects[0], ==, "GP + 100");
	g_assert_cmpstr(copy->backstory[0], ==, "line one");
	g_assert_cmpint(copy->class_index, ==, 3);
	g_assert_cmpint(copy->race, ==, LF_RACE_NORD);
	lf_character_document_set_name(copy, NULL);
	g_assert_cmpstr(doc->name, ==, "Tester");

	/* new game options hold a reference */
	options = lf_new_game_options_new();
	lf_new_game_options_set_character(options, doc);
	g_assert_true(options->character == doc);
	options_copy = lf_new_game_options_copy(options);
	g_assert_true(options_copy->character == doc);
	lf_new_game_options_set_character(options, NULL);
	g_assert_null(options->character);
}

/* --- windows --- */

static void
test_windows_installed(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	ui = lf_ui_manager_new(world.config, world.hooks);
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);

	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_CHARACTER_SHEET_NAME));
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_REST_WINDOW_NAME));
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_OPTIONS_WINDOW_NAME));

	/* the actions toggle their windows; one replaces the other */
	g_assert_true(lf_ui_windows_handle_action(ui, "character-sheet"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
	g_assert_true(lf_ui_windows_handle_action(ui, "rest"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_REST));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
	g_assert_true(lf_ui_windows_handle_action(ui, "rest"));
	g_assert_false(lf_ui_windows_any_open(ui));
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_OPTIONS));
	g_assert_true(lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_OPTIONS));

	g_clear_object(&ui);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* --- scene lights --- */

static void
test_scene_lights(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfSceneLight) copy = NULL;
	LfSceneLight light;
	const LfSceneLight *got;

	vfs = lf_vfs_new(g_get_tmp_dir());
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	scene = lf_scene_new(assets, hooks);

	memset(&light, 0, sizeof(light));
	light.kind = LF_SCENE_LIGHT_KIND_FLAT;
	light.load_id = 42;
	light.position[1] = 2.0f;
	light.color[0] = 1.0f;
	light.radius = 5.0f;
	light.intensity = 1.0f;
	light.texture_archive = 210;
	light.texture_record = 3;
	lf_scene_add_light(scene, &light);
	g_assert_cmpuint(lf_scene_get_light_count(scene), ==, 1);
	got = lf_scene_get_light(scene, 0);
	g_assert_nonnull(got);
	g_assert_cmpuint(got->load_id, ==, 42);
	g_assert_cmpint(got->texture_archive, ==, 210);
	g_assert_null(lf_scene_get_light(scene, 1));
	copy = lf_scene_light_copy(got);
	g_assert_cmpfloat(copy->radius, ==, 5.0f);
}

/* --- headless harness and CLI --- */

static void
test_headless_quick_start(void)
{
	LfTsWorld world;
	g_autofree gchar *out = NULL;
	gint status;
	const gchar *defaults[] = { "--no-window", "--new-game", "--frames", "2", NULL };
	const gchar *quick[] = { "--no-window", "--new-game", "--quick-start", "--frames", "2",
	                         NULL };
	const gchar *chargen[] = { "--no-window", "--new-game", "-s", "start.skip-chargen=true",
	                           "--frames", "2", NULL };

	lf_ts_world_setup(&world);
	/* with the M4 defaults (no quick character) headless runs still use
	 * the quick start: no intro, title or character creation */
	status = lf_ts_run_librefall(world.arena2, defaults, &out, NULL);
	g_assert_cmpint(status, ==, 0);
	g_assert_nonnull(strstr(out, LF_NEW_GAME_QUICK_NAME));
	g_clear_pointer(&out, g_free);
	status = lf_ts_run_librefall(world.arena2, quick, NULL, NULL);
	g_assert_cmpint(status, ==, 0);
	status = lf_ts_run_librefall(world.arena2, chargen, &out, NULL);
	g_assert_cmpint(status, ==, 0);
	g_assert_nonnull(strstr(out, LF_NEW_GAME_QUICK_NAME));
	lf_ts_world_teardown(&world);
}

/* --- fixtures --- */

static void
test_fixtures(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *biog_text = NULL;
	g_autoptr(GBytes) biog_bytes = NULL;
	g_autoptr(LfBiogFile) biog = NULL;
	g_autoptr(GBytes) namegen_bytes = NULL;
	g_autoptr(LfNamegenFile) namegen = NULL;
	g_autoptr(GBytes) midi_bytes = NULL;
	g_autoptr(LfMidiBsa) midi = NULL;
	g_autoptr(GBytes) smf = NULL;
	g_autoptr(GBytes) vid_bytes = NULL;
	g_autoptr(LfVidFile) vid = NULL;
	guint bank;

	biog_text = lf_tm4_biog(1);
	biog_bytes = g_bytes_new(biog_text, strlen(biog_text));
	biog = lf_biog_file_new_from_bytes(biog_bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_biog_file_get_question_count(biog), ==, LF_BIOG_QUESTION_COUNT);

	namegen_bytes = lf_tm4_namegen();
	namegen = lf_namegen_file_new_from_bytes(namegen_bytes, &error);
	g_assert_no_error(error);
	for (bank = 0; bank < LF_NAME_BANK_COUNT; bank++)
		g_assert_cmpuint(lf_namegen_file_get_part_count(namegen, (LfNameBank)bank, 0), ==, 2);

	midi_bytes = lf_tm4_midi_bsa();
	midi = lf_midi_bsa_new_from_bytes(midi_bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_midi_bsa_get_count(midi), ==, LF_TM4_SONG_COUNT);
	smf = lf_midi_bsa_get_smf(midi, 0, &error);
	g_assert_no_error(error);
	g_assert_nonnull(smf);

	vid_bytes = lf_tm4_vid();
	vid = lf_vid_file_new_from_bytes(vid_bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_vid_file_get_frame_count(vid), ==, LF_TM4_VID_FRAMES);
	g_assert_cmpuint(lf_vid_file_get_width(vid), ==, LF_TM4_VID_WIDTH);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/m4-contract/hooks/nicks-and-reductions", test_hook_nicks_and_reductions);
	g_test_add_func("/m4-contract/enums/nicks", test_enum_nicks);
	g_test_add_func("/m4-contract/config/defaults", test_config_defaults);
	g_test_add_func("/m4-contract/config/save-yaml", test_config_save_yaml);
	g_test_add_func("/m4-contract/front-end/first-stage", test_front_end_first_stage);
	g_test_add_func("/m4-contract/front-end/quick-start", test_front_end_quick_start);
	g_test_add_func("/m4-contract/front-end/title", test_front_end_title);
	g_test_add_func("/m4-contract/audio/soundfont-search", test_soundfont_search);
	g_test_add_func("/m4-contract/session/objects", test_session_objects);
	g_test_add_func("/m4-contract/player/record", test_player_record);
	g_test_add_func("/m4-contract/chargen/document", test_character_document);
	g_test_add_func("/m4-contract/windows/installed", test_windows_installed);
	g_test_add_func("/m4-contract/scene/lights", test_scene_lights);
	g_test_add_func("/m4-contract/cli/headless-quick-start", test_headless_quick_start);
	g_test_add_func("/m4-contract/fixtures/readers", test_fixtures);

	return g_test_run();
}

/*
 * test-m7-contract.c - the M7 contract: lanes in the session, cinematics,
 * the main quest's real parts, the certification recorder, threaded
 * streaming, configuration and hooks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a synthetic ARENA2 (lf-test-session), isolated directories.
 * The stubs the units implement are checked only for their documented
 * empty answers (NOT_IMPLEMENTED), so the units replace those checks.
 * See docs/design/m7-contract.org.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m7.h"

typedef struct {
	LfTsWorld  world;
	LfSession *session;
} Fixture;

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	lf_ts_world_setup(&f->world);
	f->session = lf_ts_world_new_session(&f->world);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/* --- hooks, enums, configuration --- */

static void
test_hooks(void)
{
	static const struct {
		LfHookPoint      point;
		const gchar     *nick;
		LfHookReduction  reduction;
	} expected[] = {
		{ LF_HOOK_CURSE_CHANGED, "curse-changed", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_DAEDRA_SUMMONED, "daedra-summoned", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_ENEMY_SOUND, "enemy-sound", LF_HOOK_REDUCTION_CONSUMABLE },
		{ LF_HOOK_ENEMY_PACIFIED, "enemy-pacified", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_ENEMY_PATH, "enemy-path", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_QUEST_VIDEO, "quest-video", LF_HOOK_REDUCTION_CONSUMABLE },
		{ LF_HOOK_GAME_COMPLETED, "game-completed", LF_HOOK_REDUCTION_BROADCAST }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(expected); i++) {
		gint value;

		g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)expected[i].point), ==,
		                expected[i].nick);
		g_assert_true(lf_enum_from_nick(LF_TYPE_HOOK_POINT, expected[i].nick, &value));
		g_assert_cmpint(value, ==, (gint)expected[i].point);
		g_assert_cmpint(lf_hook_point_get_reduction(expected[i].point), ==, expected[i].reduction);
	}
	/* append-only: the M7 points follow building-locked */
	g_assert_cmpint(LF_HOOK_CURSE_CHANGED, ==, LF_HOOK_BUILDING_LOCKED + 1);
	/* the M8 points follow game-completed (tests/test-quest-guidance.c) */
	g_assert_cmpint(LF_HOOK_GAME_COMPLETED + 1, <=, LF_HOOK_LAST);
}

static void
test_enums(void)
{
	gint value;

	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_ENDING, LF_ENDING_KING_OF_WORMS), ==, "king-of-worms");
	g_assert_true(lf_enum_from_nick(LF_TYPE_ENDING, "blades", &value));
	g_assert_cmpint(value, ==, LF_ENDING_BLADES);
	g_assert_cmpint(LF_ENDING_BLADES, ==, LF_ENDING_COUNT);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_CINEMATIC_REASON, LF_CINEMATIC_REASON_CURSE), ==,
	                "curse");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_AFTER_ENDING, LF_AFTER_ENDING_CREDITS), ==, "credits");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_DAEDRA_SUMMONED), ==,
	                "daedra-summoned");
	g_assert_cmpint(LF_UI_WINDOW_KIND_DAEDRA_SUMMONED, ==, LF_UI_WINDOW_KIND_MESSAGE_BOX + 1);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_CREDITS), ==,
	                "credits");
}

static void
test_config(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autofree gchar *filter = NULL;
	g_autofree gchar *perf = NULL;
	gboolean climbing;
	gboolean pathfinding;
	gboolean voices;
	LfAfterEnding after;

	config = lf_config_new();
	g_object_get(config,
	             "video-texture-filter", &filter,
	             "enhancements-advanced-climbing", &climbing,
	             "enhancements-enemy-pathfinding", &pathfinding,
	             "enhancements-combat-voices", &voices,
	             "quests-after-ending", &after,
	             "debug-perf-log", &perf,
	             NULL);
	g_assert_cmpstr(filter, ==, "point-mipmapped");
	g_assert_false(climbing);
	g_assert_true(pathfinding);
	g_assert_true(voices);
	g_assert_cmpint(after, ==, LF_AFTER_ENDING_CONTINUE);
	g_assert_null(perf);
}

/* --- the session owns the lanes --- */

static void
test_session_owns_lanes(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_assert_nonnull(lf_session_get_movement(f->session));
	g_assert_nonnull(lf_session_get_curses(f->session));
	g_assert_nonnull(lf_session_get_daedra_summoning(f->session));
	g_assert_nonnull(lf_session_get_cinematics(f->session));
	g_assert_nonnull(lf_session_get_main_quest(f->session));
	/* the lanes' getters are the session's */
	g_assert_true(lf_movement_get_for_session(f->session) == lf_session_get_movement(f->session));
	g_assert_true(lf_curses_get_for_session(f->session) == lf_session_get_curses(f->session));
	g_assert_true(lf_daedra_summoning_get_for_session(f->session) ==
	              lf_session_get_daedra_summoning(f->session));
	/* the session ticks with all of them */
	g_assert_cmpuint(lf_session_step(f->session, 1.0 / 60.0), >=, 1u);
	/* no presenter: the cinematics finish on their own */
	g_assert_false(lf_cinematics_has_presenter(lf_session_get_cinematics(f->session)));
}

/* --- cinematics --- */

typedef struct {
	guint requested;
	guint finished;
	guint last_finished;
	gboolean last_skipped;
} CinematicLog;

static void
on_requested(
	LfCinematics *cinematics,
	guint         id,
	gpointer      user_data
){
	(void)cinematics;
	(void)id;
	((CinematicLog *)user_data)->requested++;
}

static void
on_finished(
	LfCinematics *cinematics,
	guint         id,
	gboolean      skipped,
	gpointer      user_data
){
	CinematicLog *log;

	(void)cinematics;
	log = (CinematicLog *)user_data;
	log->finished++;
	log->last_finished = id;
	log->last_skipped = skipped;
}

static gboolean
consume_video(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	g_assert_cmpstr(lf_hook_event_get_string(event, "reason"), ==, "script");
	return TRUE;
}

static void
test_cinematics(void)
{
	static const gchar *const pair[] = { "ANIM0001.VID", "ANIM0002.VID", NULL };
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfCinematics) cinematics = NULL;
	CinematicLog log;
	guint first;
	guint second;
	guint handler;

	memset(&log, 0, sizeof(log));
	hooks = lf_hook_bus_new();
	cinematics = lf_cinematics_new(hooks);
	g_signal_connect(cinematics, "requested", G_CALLBACK(on_requested), &log);
	g_signal_connect(cinematics, "finished", G_CALLBACK(on_finished), &log);

	/* queued in order; the head is current */
	first = lf_cinematics_request(cinematics, pair, LF_CINEMATIC_REASON_QUEST, FALSE, "S0000990");
	second = lf_cinematics_request_video(cinematics, 5, LF_CINEMATIC_REASON_ENDING, NULL);
	g_assert_cmpuint(first, >, 0u);
	g_assert_cmpuint(second, >, first);
	g_assert_cmpuint(log.requested, ==, 2u);
	g_assert_cmpuint(lf_cinematics_get_current(cinematics), ==, first);
	g_assert_cmpuint(lf_cinematics_get_pending_count(cinematics), ==, 2u);
	g_assert_cmpstr(lf_cinematics_get_names(cinematics, second)[0], ==, "ANIM0005.VID");
	g_assert_cmpstr(lf_cinematics_get_quest(cinematics, first), ==, "S0000990");
	g_assert_false(lf_cinematics_get_skippable(cinematics, second));
	g_assert_cmpint(lf_cinematics_get_reason(cinematics, second), ==, LF_CINEMATIC_REASON_ENDING);
	g_assert_cmpuint(lf_cinematics_request_video(cinematics, 10000, LF_CINEMATIC_REASON_QUEST, NULL),
	                 ==, 0u);

	/* a presenter holds them until it finishes the current one */
	lf_cinematics_set_presenter(cinematics, TRUE);
	g_assert_true(lf_cinematics_is_holding(cinematics));
	lf_cinematics_update(cinematics);
	g_assert_cmpuint(log.finished, ==, 0u);
	lf_cinematics_finish(cinematics, second, FALSE);  /* not current: ignored */
	g_assert_cmpuint(log.finished, ==, 0u);
	lf_cinematics_finish(cinematics, first, TRUE);
	g_assert_cmpuint(log.finished, ==, 1u);
	g_assert_true(log.last_skipped);
	g_assert_cmpuint(lf_cinematics_get_current(cinematics), ==, second);

	/* without one, the tick finishes the rest */
	lf_cinematics_set_presenter(cinematics, FALSE);
	g_assert_false(lf_cinematics_is_holding(cinematics));
	lf_cinematics_update(cinematics);
	g_assert_cmpuint(log.finished, ==, 2u);
	g_assert_cmpuint(log.last_finished, ==, second);
	g_assert_cmpuint(lf_cinematics_get_history(cinematics)->len, ==, 2u);
	g_assert_cmpstr(g_ptr_array_index(lf_cinematics_get_history(cinematics), 1), ==, "ANIM0005.VID");

	/* a quest-video handler that consumes skips the request */
	handler = lf_hook_bus_connect(hooks, LF_HOOK_QUEST_VIDEO, consume_video, NULL, NULL, 0);
	g_assert_cmpuint(lf_cinematics_request(cinematics, pair, LF_CINEMATIC_REASON_SCRIPT, TRUE, NULL),
	                 ==, 0u);
	g_assert_cmpuint(lf_cinematics_get_pending_count(cinematics), ==, 0u);
	g_assert_cmpuint(lf_cinematics_get_history(cinematics)->len, ==, 3u);
	lf_hook_bus_disconnect(hooks, handler);

	lf_cinematics_clear(cinematics);
	g_assert_cmpuint(lf_cinematics_get_history(cinematics)->len, ==, 0u);
}

/* --- the main quest --- */

typedef struct {
	gchar *ending;
	gchar *after;
	gint64 global;
	guint  count;
} CompletedLog;

static gboolean
on_completed_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	CompletedLog *log;

	log = (CompletedLog *)user_data;
	g_free(log->ending);
	g_free(log->after);
	log->ending = g_strdup(lf_hook_event_get_string(event, "ending"));
	log->after = g_strdup(lf_hook_event_get_string(event, "after"));
	log->global = lf_hook_event_get_int(event, "global", -1);
	log->count++;
	return FALSE;
}

static void
test_main_quest(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	LfMainQuest *main_quest;
	CompletedLog log;
	guint handler;
	gint i;

	(void)data;
	memset(&log, 0, sizeof(log));
	main_quest = lf_session_get_main_quest(f->session);
	g_assert_cmpint(lf_main_quest_get_ending(main_quest), ==, LF_ENDING_NONE);
	g_assert_false(lf_main_quest_is_completed(main_quest));

	/* the facts */
	g_assert_true(lf_main_quest_is_story_quest("S0000001"));
	g_assert_true(lf_main_quest_is_story_quest("s0000999"));
	g_assert_false(lf_main_quest_is_story_quest("_TUTOR__"));
	g_assert_true(lf_main_quest_is_protected_quest("_brisien"));
	g_assert_true(lf_main_quest_is_protected_quest("S0000977"));
	g_assert_false(lf_main_quest_is_protected_quest("S0000001"));
	for (i = LF_ENDING_DAGGERFALL; i <= LF_ENDING_BLADES; i++)
		g_assert_cmpint(lf_ending_from_global_var(lf_ending_get_global_var((LfEnding)i)), ==, i);
	g_assert_cmpint(lf_ending_get_global_var(LF_ENDING_BLADES), ==, 18);
	g_assert_cmpint(lf_ending_from_global_var(15), ==, LF_ENDING_NONE);

	/* completion: the hook, then the state */
	handler = lf_hook_bus_connect(f->world.hooks, LF_HOOK_GAME_COMPLETED, on_completed_hook, &log,
	                              NULL, 0);
	lf_main_quest_complete(main_quest, LF_ENDING_UNDERKING);
	g_assert_cmpuint(log.count, ==, 1u);
	g_assert_cmpstr(log.ending, ==, "underking");
	g_assert_cmpstr(log.after, ==, "continue");
	g_assert_cmpint(log.global, ==, 16);
	g_assert_true(lf_main_quest_is_completed(main_quest));
	lf_hook_bus_disconnect(f->world.hooks, handler);

	/* the save state round trip, and a bad one changes nothing */
	state = lf_main_quest_save_state(main_quest);
	lf_main_quest_reset(main_quest);
	g_assert_false(lf_main_quest_is_completed(main_quest));
	g_assert_true(lf_main_quest_restore_state(main_quest, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_main_quest_get_ending(main_quest), ==, LF_ENDING_UNDERKING);
	{
		g_autoptr(GVariant) bad = NULL;

		bad = g_variant_ref_sink(g_variant_new_string("nope"));
		g_assert_false(lf_main_quest_restore_state(main_quest, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_cmpint(lf_main_quest_get_ending(main_quest), ==, LF_ENDING_UNDERKING);
	}

	/* "play video" queues a cinematic; the headless tick plays it */
	g_assert_cmpuint(lf_main_quest_play_video(main_quest, 7, "S0000990"), >, 0u);
	g_assert_cmpuint(lf_cinematics_get_pending_count(lf_session_get_cinematics(f->session)), ==, 1u);
	lf_session_step(f->session, 1.0 / 60.0);
	g_assert_cmpuint(lf_cinematics_get_pending_count(lf_session_get_cinematics(f->session)), ==, 0u);

	/* U7.1: the synthetic ARENA2 has no MIDI.BSA */
	g_assert_false(lf_main_quest_play_song(main_quest, "song_d1", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_free(log.ending);
	g_free(log.after);
}

/* --- the certification recorder and the certify stubs --- */

static void
emit_quest_event(
	LfHookBus   *hooks,
	LfHookPoint  point,
	const gchar *quest,
	const gchar *key,
	gint64       value
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(point);
	lf_hook_event_set_string(event, "quest", quest);
	lf_hook_event_set_int(event, "uid", 3);
	if (g_strcmp0(key, "task") == 0) {
		lf_hook_event_set_string(event, "task", "S.05");
		lf_hook_event_set_boolean(event, "set", value != 0);
	} else if (key != NULL) {
		lf_hook_event_set_int(event, key, value);
	}
	lf_hook_bus_emit(hooks, event);
}

static void
test_recorder(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfQuestRecorder) recorder = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *log = NULL;
	gboolean success;

	(void)data;
	recorder = lf_quest_recorder_new(f->world.hooks);
	emit_quest_event(f->world.hooks, LF_HOOK_QUEST_STARTED, "S0000990", NULL, 0);
	emit_quest_event(f->world.hooks, LF_HOOK_QUEST_MESSAGE, "S0000990", "message", 1011);
	emit_quest_event(f->world.hooks, LF_HOOK_QUEST_TASK_SET, "S0000990", "task", 1);
	g_assert_true(lf_quest_recorder_has_message(recorder, "S0000990", 1011));
	g_assert_true(lf_quest_recorder_has_message(recorder, NULL, 1011));
	g_assert_false(lf_quest_recorder_has_message(recorder, NULL, 101));
	g_assert_true(lf_quest_recorder_has_task(recorder, "s0000990", "S.05"));
	g_assert_false(lf_quest_recorder_has_ended(recorder, "S0000990", &success));
	{
		g_autoptr(LfHookEvent) ended = NULL;

		ended = lf_hook_event_new(LF_HOOK_QUEST_ENDED);
		lf_hook_event_set_string(ended, "quest", "S0000990");
		lf_hook_event_set_boolean(ended, "success", TRUE);
		lf_hook_bus_emit(f->world.hooks, ended);
	}
	g_assert_true(lf_quest_recorder_has_ended(recorder, "S0000990", &success));
	g_assert_true(success);
	/* a cinematic and a completion are logged too */
	lf_main_quest_play_video(lf_session_get_main_quest(f->session), 5, NULL);
	lf_main_quest_complete(lf_session_get_main_quest(f->session), LF_ENDING_BLADES);
	log = lf_quest_recorder_get_log(recorder);
	g_assert_nonnull(strstr(log, "started:S0000990:3"));
	g_assert_nonnull(strstr(log, "video::ANIM0005.VID"));
	g_assert_nonnull(strstr(log, "completed:blades"));
	g_assert_cmpuint(lf_quest_recorder_get_line_count(recorder), ==, 6u);
	lf_quest_recorder_clear(recorder);
	g_assert_cmpuint(lf_quest_recorder_get_line_count(recorder), ==, 0u);

	/* the U7.2 actions (tests/test-certify.c): no run 1 here */
	g_assert_false(lf_quest_certify_goto(f->session, 1, "_dungeon_", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_quest_certify_describe(f->session, 1));
}

/* --- the quest world's media --- */

static void
test_quest_media(
	Fixture       *f,
	gconstpointer  data
){
	LfQuestWorld *world;
	LfCinematics *cinematics;
	guint id;

	(void)data;
	world = LF_QUEST_WORLD(lf_session_get_quest_world(f->session));
	cinematics = lf_session_get_cinematics(f->session);
	lf_quest_world_play_media(world, LF_QUEST_MEDIA_VIDEO, 12, NULL);
	id = lf_cinematics_get_current(cinematics);
	g_assert_cmpuint(id, >, 0u);
	g_assert_cmpstr(lf_cinematics_get_names(cinematics, id)[0], ==, "ANIM0012.VID");
	g_assert_cmpint(lf_cinematics_get_reason(cinematics, id), ==, LF_CINEMATIC_REASON_QUEST);
	g_assert_false(lf_cinematics_get_skippable(cinematics, id));
}

/* --- threaded streaming gives the synchronous result --- */

static GArray *
stream_pixels(
	LfTsWorld *world,
	gboolean   threaded
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfOverworld *overworld;
	gfloat position[3];
	guint i;

	session = lf_ts_world_new_session(world);
	/* the world creates its overworld on the first exterior arrival */
	if (!lf_world_teleport_map_pixel(lf_session_get_world(session), LF_TS_TOWN_X, LF_TS_TOWN_Y,
	                                 LF_ARRIVAL_ORIGIN, &error)) {
		g_test_message("no exterior: %s", error->message);
		return NULL;
	}
	overworld = lf_world_get_overworld(lf_session_get_world(session));
	if (overworld == NULL)
		return NULL;
	lf_overworld_set_threaded(overworld, threaded);
	g_assert_cmpint(lf_overworld_get_threaded(overworld), ==, threaded);
	g_assert_true(lf_overworld_start_at_map_pixel(overworld, LF_TS_TOWN_X, LF_TS_TOWN_Y, position,
	                                              &error));
	g_assert_no_error(error);
	/* the workers get time between updates; the queue empties */
	for (i = 0; i < 2000 && (i == 0 || lf_overworld_get_pending_count(overworld) > 0); i++) {
		lf_overworld_update(overworld, position, 0.0, NULL);
		if (threaded)
			g_usleep(1000);
	}
	g_assert_cmpuint(lf_overworld_get_pending_count(overworld), ==, 0u);
	lf_overworld_set_threaded(overworld, FALSE);
	return lf_overworld_list_pixels(overworld);
}

static gint
compare_pixels(
	gconstpointer a,
	gconstpointer b
){
	const LfMapPixel *x;
	const LfMapPixel *y;

	x = (const LfMapPixel *)a;
	y = (const LfMapPixel *)b;
	if (x->y != y->y)
		return x->y < y->y ? -1 : 1;
	return x->x < y->x ? -1 : (x->x > y->x ? 1 : 0);
}

static void
test_threaded_streaming(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GArray) sync_pixels = NULL;
	g_autoptr(GArray) thread_pixels = NULL;
	guint i;

	(void)data;
	sync_pixels = stream_pixels(&f->world, FALSE);
	if (sync_pixels == NULL) {
		g_test_skip("the synthetic world has no overworld");
		return;
	}
	thread_pixels = stream_pixels(&f->world, TRUE);
	g_assert_nonnull(thread_pixels);
	g_array_sort(sync_pixels, compare_pixels);
	g_array_sort(thread_pixels, compare_pixels);
	g_assert_cmpuint(sync_pixels->len, ==, thread_pixels->len);
	g_assert_cmpuint(sync_pixels->len, >, 1u);
	for (i = 0; i < sync_pixels->len; i++)
		g_assert_cmpint(compare_pixels(&g_array_index(sync_pixels, LfMapPixel, i),
		                               &g_array_index(thread_pixels, LfMapPixel, i)), ==, 0);
}

/* --- the shared fixture --- */

static void
test_story_pack(void)
{
	g_autofree gchar *dir = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfQuestLibrary) library = NULL;
	g_autoptr(LfQuest) quest = NULL;

	dir = g_build_filename(g_get_user_data_dir(), "story-pack", NULL);
	lf_tm7_write_story_pack(dir);
	library = lf_quest_library_new(NULL, dir, LF_QUEST_SOURCE_MODE_DFU, &error);
	g_assert_no_error(error);
	g_assert_nonnull(library);
	g_assert_true(lf_quest_library_has(library, LF_TM7_STORY_QUEST));
	quest = lf_quest_library_load(library, LF_TM7_ENDING_QUEST, &error);
	g_assert_no_error(error);
	g_assert_nonnull(quest);
	g_assert_true(lf_main_quest_is_story_quest(lf_quest_get_name(quest)));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/m7-contract/hooks", test_hooks);
	g_test_add_func("/m7-contract/enums", test_enums);
	g_test_add_func("/m7-contract/config", test_config);
	g_test_add_func("/m7-contract/cinematics", test_cinematics);
	g_test_add_func("/m7-contract/story-pack", test_story_pack);
	g_test_add("/m7-contract/session/lanes", Fixture, NULL, fixture_setup, test_session_owns_lanes,
	           fixture_teardown);
	g_test_add("/m7-contract/session/main-quest", Fixture, NULL, fixture_setup, test_main_quest,
	           fixture_teardown);
	g_test_add("/m7-contract/session/recorder", Fixture, NULL, fixture_setup, test_recorder,
	           fixture_teardown);
	g_test_add("/m7-contract/session/quest-media", Fixture, NULL, fixture_setup, test_quest_media,
	           fixture_teardown);
	g_test_add("/m7-contract/overworld/threaded", Fixture, NULL, fixture_setup,
	           test_threaded_streaming, fixture_teardown);
	return g_test_run();
}

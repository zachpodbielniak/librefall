/*
 * test-main-quest.c - the main quest's systems (M7, unit U7.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LfMainQuest on a session of the synthetic town (lf_tl_make_spaces_world)
 * with the invented story quests of tests/fixtures/lf-test-m7.c (U7.1
 * block): the story's facts (story dungeons, special areas, the
 * Mantellan Crux coding, song names), the ending detection (an ending
 * global and its cinematic, a global without a video, a story video that
 * is no ending, completion once, loads), the save section, "play song",
 * the "show text" actions and their riddles (an action chain in the
 * scene), the special quest items (artifacts, magic items), items given
 * to foes and their restraint, and the credits window.  Hermetic: every
 * file is invented.
 */

#include <librefall.h>
#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m5.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-m7.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "quest/special/lf-main-quest-private.h"

/* ------------------------------------------------------------------ */
/* the session fixture                                                 */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld       world;
	gchar          *dfu;         /* the quest pack */
	gchar          *saves;
	LfSession      *session;
	LfQuestMachine *machine;
	LfMainQuest    *main_quest;
	LfCinematics   *cinematics;
	GPtrArray      *videos;      /* "video:reason:quest" of quest-video */
	GPtrArray      *completions; /* "ending:global:after" of game-completed */
	GPtrArray      *songs;       /* "playlist:song" of music-changed */
	GPtrArray      *requests;    /* quest-request names */
	guint           completed;   /* LfMainQuest::completed */
	guint           texts;       /* LfMainQuest::text-shown */
	guint           questions;
} Fx;

static void
write_bytes(
	const gchar *arena2,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(arena2, name, NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), &error));
	g_assert_no_error(error);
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

static gboolean
on_video(
	LfHookEvent *event,
	gpointer     user_data
){
	g_ptr_array_add(((Fx *)user_data)->videos,
	                g_strdup_printf("%s:%s:%s", lf_hook_event_get_string(event, "video"),
	                                lf_hook_event_get_string(event, "reason"),
	                                lf_hook_event_get_string(event, "quest")));
	return FALSE;
}

static gboolean
on_game_completed(
	LfHookEvent *event,
	gpointer     user_data
){
	g_ptr_array_add(((Fx *)user_data)->completions,
	                g_strdup_printf("%s:%" G_GINT64_FORMAT ":%s",
	                                lf_hook_event_get_string(event, "ending"),
	                                lf_hook_event_get_int(event, "global", -1),
	                                lf_hook_event_get_string(event, "after")));
	return FALSE;
}

static gboolean
on_music(
	LfHookEvent *event,
	gpointer     user_data
){
	g_ptr_array_add(((Fx *)user_data)->songs,
	                g_strdup_printf("%s:%s", lf_hook_event_get_string(event, "playlist"),
	                                lf_hook_event_get_string(event, "song")));
	return FALSE;
}

static gboolean
on_request(
	LfHookEvent *event,
	gpointer     user_data
){
	g_ptr_array_add(((Fx *)user_data)->requests,
	                g_strdup(lf_hook_event_get_string(event, "request")));
	return FALSE;
}

static void
on_completed(
	LfMainQuest *main_quest,
	LfEnding     ending,
	gpointer     user_data
){
	(void)main_quest;
	(void)ending;
	((Fx *)user_data)->completed++;
}

static void
on_text_shown(
	LfMainQuest  *main_quest,
	gchar       **lines,
	gboolean      question,
	gpointer      user_data
){
	(void)main_quest;
	g_assert_nonnull(lines);
	((Fx *)user_data)->texts++;
	if (question)
		((Fx *)user_data)->questions++;
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) text = NULL;
	g_autoptr(GBytes) midi = NULL;
	g_autoptr(GBytes) magic = NULL;
	LfHookBus *hooks;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_td_rm_rf(f->world.arena2);
	g_clear_pointer(&f->world.arena2, g_free);
	f->world.arena2 = lf_tl_make_spaces_world(f->world.root);
	add_winter_textures(f->world.arena2);
	lf_tm_add_m3_data(f->world.arena2);
	lf_tm5_add_m5_data(f->world.arena2);
	lf_tm6_add_m6_data(f->world.arena2);
	text = lf_tm7_mainquest_text_rsc();
	write_bytes(f->world.arena2, "TEXT.RSC", text);
	midi = lf_tm7_midi_bsa();
	write_bytes(f->world.arena2, "MIDI.BSA", midi);
	magic = lf_tm7_magic_def();
	write_bytes(f->world.arena2, "MAGIC.DEF", magic);
	g_clear_object(&f->world.vfs);
	f->world.vfs = lf_vfs_new(f->world.arena2);

	f->dfu = g_build_filename(f->world.root, "dfu", NULL);
	lf_tm7_write_mainquest_pack(f->dfu);
	f->saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "start-cell-x", LF_TS_TOWN_X, "start-cell-y", LF_TS_TOWN_Y,
	             "start-in-dungeon", FALSE, "debug-seed", 7, "debug-fixed-dt", 1.0 / 60.0,
	             "saves-dir", f->saves, "quests-source", "dfu", "quests-dfu-path", f->dfu,
	             NULL);

	f->session = lf_ts_world_new_session(&f->world);
	f->machine = lf_session_get_quest_machine(f->session);
	f->main_quest = lf_session_get_main_quest(f->session);
	f->cinematics = lf_session_get_cinematics(f->session);
	g_assert_nonnull(f->machine);
	g_assert_nonnull(f->main_quest);
	g_assert_nonnull(f->cinematics);

	f->videos = g_ptr_array_new_with_free_func(g_free);
	f->completions = g_ptr_array_new_with_free_func(g_free);
	f->songs = g_ptr_array_new_with_free_func(g_free);
	f->requests = g_ptr_array_new_with_free_func(g_free);
	hooks = lf_session_get_hooks(f->session);
	lf_hook_bus_connect_full(hooks, LF_HOOK_QUEST_VIDEO, "test", on_video, f, NULL, 0);
	lf_hook_bus_connect_full(hooks, LF_HOOK_GAME_COMPLETED, "test", on_game_completed, f, NULL, 0);
	lf_hook_bus_connect_full(hooks, LF_HOOK_MUSIC_CHANGED, "test", on_music, f, NULL, 0);
	lf_hook_bus_connect_full(hooks, LF_HOOK_QUEST_REQUEST, "test", on_request, f, NULL, 0);
	g_signal_connect(f->main_quest, "completed", G_CALLBACK(on_completed), f);
	g_signal_connect(f->main_quest, "text-shown", G_CALLBACK(on_text_shown), f);

	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	g_assert_true(lf_session_run_headless(f->session, 2, &error));
	g_assert_no_error(error);
	/* the new game's own quests leave no trace in the logs */
	g_ptr_array_set_size(f->videos, 0);
	g_ptr_array_set_size(f->songs, 0);
	g_ptr_array_set_size(f->requests, 0);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	if (f->session != NULL) {
		lf_hook_bus_disconnect_owner(lf_session_get_hooks(f->session), "test");
		g_signal_handlers_disconnect_by_data(f->main_quest, f);
	}
	g_clear_object(&f->session);
	g_clear_pointer(&f->videos, g_ptr_array_unref);
	g_clear_pointer(&f->completions, g_ptr_array_unref);
	g_clear_pointer(&f->songs, g_ptr_array_unref);
	g_clear_pointer(&f->requests, g_ptr_array_unref);
	g_clear_pointer(&f->dfu, g_free);
	g_clear_pointer(&f->saves, g_free);
	lf_ts_world_teardown(&f->world);
}

/* runs the session for @frames ticks (quests tick at 10 Hz of 60) */
static void
run(
	Fx    *f,
	guint  frames
){
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_session_run_headless(f->session, frames, &error));
	g_assert_no_error(error);
}

static guint64
start(
	Fx          *f,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	guint64 uid;

	uid = lf_quest_machine_start_quest_by_name(f->machine, name, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(uid, >, 0);
	return uid;
}

/* TRUE when @list holds @text */
static gboolean
has(
	GPtrArray   *list,
	const gchar *text
){
	guint i;

	for (i = 0; i < list->len; i++) {
		if (g_strcmp0((const gchar *)g_ptr_array_index(list, i), text) == 0)
			return TRUE;
	}
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* the story's facts                                                   */
/* ------------------------------------------------------------------ */

static void
test_facts(void)
{
	g_autofree gchar *file = NULL;
	g_autofree gchar *fm = NULL;
	g_autofree gchar *none = NULL;
	g_autofree gchar *empty = NULL;
	g_autofree gchar *dotted = NULL;

	/* DaggerfallDungeon.IsMainStoryDungeon by map id */
	g_assert_true(lf_main_quest_is_story_dungeon(1001));
	g_assert_true(lf_main_quest_is_story_dungeon(1291010263u));
	g_assert_true(lf_main_quest_is_story_dungeon(43196334u));
	g_assert_false(lf_main_quest_is_story_dungeon(1002));
	g_assert_false(lf_main_quest_is_story_dungeon(0));

	/* M8: where the story's individuals hold court */
	{
		gint x;
		gint y;

		g_assert_true(lf_main_quest_get_court(365, &x, &y));
		g_assert_cmpint(x, ==, 207);
		g_assert_cmpint(y, ==, 213);
		g_assert_true(lf_main_quest_get_court(305, NULL, NULL));
		g_assert_false(lf_main_quest_get_court(201, &x, &y));
		g_assert_false(lf_main_quest_get_court(-1, NULL, NULL));
	}

	/* the Daggerfall treasure room, any case */
	g_assert_true(lf_main_quest_is_special_area("S0000161.RDB"));
	g_assert_true(lf_main_quest_is_special_area("s0000161.rdb"));
	g_assert_false(lf_main_quest_is_special_area("S0000162.RDB"));
	g_assert_false(lf_main_quest_is_special_area(NULL));

	/* the classic S0000016 coding of the Mantellan Crux */
	g_assert_cmpint(lf_main_quest_resolve_place(0xc352, -1535), ==, LF_MAIN_QUEST_MANTELLAN_CRUX_SITE);
	g_assert_cmpint(lf_main_quest_resolve_place(0xc352, 0xfa01), ==, LF_MAIN_QUEST_MANTELLAN_CRUX_SITE);
	g_assert_cmpint(lf_main_quest_resolve_place(0xc352, 1), ==, 0xc352);
	g_assert_cmpint(lf_main_quest_resolve_place(0xc355, -1535), ==, 0xc355);
	g_assert_cmpint(lf_main_quest_resolve_place(50000, -1535), ==, 50000);

	/* SongFiles names */
	file = lf_main_quest_song_to_file("song_d1");
	g_assert_cmpstr(file, ==, "D1.HMI");
	fm = lf_main_quest_song_to_file("Song_fm_sqr_2");
	g_assert_cmpstr(fm, ==, "FM_SQR_2.HMI");
	none = lf_main_quest_song_to_file("d1");
	g_assert_null(none);
	empty = lf_main_quest_song_to_file("song_");
	g_assert_null(empty);
	dotted = lf_main_quest_song_to_file("song_a.b");
	g_assert_null(dotted);
	g_assert_null(lf_main_quest_song_to_file(NULL));

	/* the endings' globals both ways */
	g_assert_cmpint(lf_ending_from_global_var(lf_ending_get_global_var(LF_ENDING_ORSINIUM)), ==,
	                LF_ENDING_ORSINIUM);
	g_assert_cmpint(lf_ending_from_global_var(15), ==, LF_ENDING_NONE);
	g_assert_cmpint(lf_ending_get_global_var(LF_ENDING_NONE), ==, -1);
}

/* ------------------------------------------------------------------ */
/* the ending detection                                                */
/* ------------------------------------------------------------------ */

/*
 * the fixture's ending quest: global 18 (Blades) sets its task, which
 * plays video 10 (the ending cinematic) and ends the quest; headless
 * the cinematic finishes at once and the game is completed
 */
static void
test_ending_quest(
	Fx            *f,
	gconstpointer  data
){
	GPtrArray *history;

	(void)data;
	start(f, LF_TM7_ENDING_QUEST);
	run(f, 12);
	g_assert_cmpuint(f->videos->len, ==, 0);
	g_assert_false(lf_main_quest_is_completed(f->main_quest));

	lf_quest_machine_set_global(f->machine, (guint)lf_ending_get_global_var(LF_ENDING_BLADES), TRUE);
	run(f, 12);
	g_assert_true(has(f->videos, "ANIM0010.VID:ending:" LF_TM7_ENDING_QUEST));
	g_assert_true(lf_main_quest_is_completed(f->main_quest));
	g_assert_cmpint(lf_main_quest_get_ending(f->main_quest), ==, LF_ENDING_BLADES);
	g_assert_cmpint(lf_main_quest_get_pending_ending(f->main_quest), ==, LF_ENDING_NONE);
	g_assert_cmpuint(f->completions->len, ==, 1);
	g_assert_cmpstr(g_ptr_array_index(f->completions, 0), ==, "blades:18:continue");
	g_assert_cmpuint(f->completed, ==, 1);
	history = lf_cinematics_get_history(f->cinematics);
	g_assert_cmpuint(history->len, >=, 1);

	/* once: the global stays set, the game is not completed again */
	run(f, 60);
	g_assert_cmpuint(f->completed, ==, 1);
	g_assert_cmpuint(f->completions->len, ==, 1);
}

/* a global set by a script, no quest plays its cinematic: the grace time */
static void
test_ending_without_video(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_object_set(lf_session_get_config(f->session), "quests-after-ending", LF_AFTER_ENDING_CREDITS,
	             NULL);
	lf_quest_machine_set_global(f->machine, (guint)lf_ending_get_global_var(LF_ENDING_DAGGERFALL),
	                            TRUE);
	run(f, 3);
	g_assert_cmpint(lf_main_quest_get_pending_ending(f->main_quest), ==, LF_ENDING_DAGGERFALL);
	g_assert_false(lf_main_quest_is_completed(f->main_quest));
	run(f, 40);
	g_assert_true(lf_main_quest_is_completed(f->main_quest));
	g_assert_cmpint(lf_main_quest_get_ending(f->main_quest), ==, LF_ENDING_DAGGERFALL);
	g_assert_cmpstr(g_ptr_array_index(f->completions, 0), ==, "daggerfall:11:credits");
	g_assert_cmpuint(f->videos->len, ==, 0);
}

/* a story video is a quest cinematic, not an ending */
static void
test_story_video(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	start(f, LF_TM7_STORY_QUEST);
	run(f, 30);
	g_assert_true(has(f->videos, "ANIM0005.VID:quest:"));
	run(f, 60);
	g_assert_false(lf_main_quest_is_completed(f->main_quest));
	g_assert_cmpint(lf_main_quest_get_pending_ending(f->main_quest), ==, LF_ENDING_NONE);
}

/* a cinematic held by a presenter keeps the ending pending */
static void
test_ending_waits_for_cinematic(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	start(f, LF_TM7_ENDING_QUEST);
	run(f, 12);
	lf_cinematics_set_presenter(f->cinematics, TRUE);
	lf_quest_machine_set_global(f->machine, 18, TRUE);
	run(f, 30);
	g_assert_cmpint(lf_main_quest_get_pending_ending(f->main_quest), ==, LF_ENDING_BLADES);
	g_assert_false(lf_main_quest_is_completed(f->main_quest));
	g_assert_cmpint(lf_cinematics_get_reason(f->cinematics, lf_cinematics_get_current(f->cinematics)),
	                ==, LF_CINEMATIC_REASON_ENDING);

	/* the window played it */
	lf_cinematics_finish(f->cinematics, lf_cinematics_get_current(f->cinematics), FALSE);
	run(f, 1);
	g_assert_true(lf_main_quest_is_completed(f->main_quest));
	g_assert_cmpint(lf_main_quest_get_ending(f->main_quest), ==, LF_ENDING_BLADES);
	lf_cinematics_set_presenter(f->cinematics, FALSE);
}

/* a consuming quest-video handler skips the ending cinematic: still completed */
static gboolean
consume_video(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	(void)user_data;
	return TRUE;
}

static void
test_ending_skipped_cinematic(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	lf_hook_bus_connect_full(lf_session_get_hooks(f->session), LF_HOOK_QUEST_VIDEO, "test",
	                         consume_video, NULL, NULL, -10);
	start(f, LF_TM7_ENDING_QUEST);
	run(f, 12);
	lf_quest_machine_set_global(f->machine, 18, TRUE);
	run(f, 12);
	g_assert_true(lf_main_quest_is_completed(f->main_quest));
	g_assert_cmpint(lf_main_quest_get_ending(f->main_quest), ==, LF_ENDING_BLADES);
}

/* a load: the globals of the loaded game were seen; nothing completes */
static void
test_load_sync(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfHookEvent) load = NULL;

	(void)data;
	lf_quest_machine_set_global(f->machine, (guint)lf_ending_get_global_var(LF_ENDING_ORSINIUM), TRUE);
	load = lf_hook_event_new(LF_HOOK_LOAD);
	lf_hook_bus_emit(lf_session_get_hooks(f->session), load);
	run(f, 60);
	g_assert_false(lf_main_quest_is_completed(f->main_quest));
	g_assert_cmpint(lf_main_quest_get_pending_ending(f->main_quest), ==, LF_ENDING_NONE);

	/* another ending's global after the load still counts */
	lf_quest_machine_set_global(f->machine, (guint)lf_ending_get_global_var(LF_ENDING_UNDERKING),
	                            TRUE);
	run(f, 60);
	g_assert_cmpint(lf_main_quest_get_ending(f->main_quest), ==, LF_ENDING_UNDERKING);
}

/* ------------------------------------------------------------------ */
/* the save section                                                    */
/* ------------------------------------------------------------------ */

static void
test_save_restore(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;

	(void)data;
	/* a pending ending with its cinematic held, and a quest song */
	g_assert_true(lf_main_quest_play_song(f->main_quest, LF_TM7_SONG_NAME, &error));
	g_assert_no_error(error);
	start(f, LF_TM7_ENDING_QUEST);
	run(f, 12);
	lf_cinematics_set_presenter(f->cinematics, TRUE);
	lf_quest_machine_set_global(f->machine, 18, TRUE);
	run(f, 12);
	g_assert_cmpint(lf_main_quest_get_pending_ending(f->main_quest), ==, LF_ENDING_BLADES);
	state = lf_main_quest_save_state(f->main_quest);

	/* restore into a reset object: pending again, the song back */
	lf_main_quest_reset(f->main_quest);
	g_assert_cmpint(lf_main_quest_get_pending_ending(f->main_quest), ==, LF_ENDING_NONE);
	g_assert_null(lf_main_quest_get_song(f->main_quest));
	g_assert_true(lf_main_quest_restore_state(f->main_quest, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_main_quest_get_pending_ending(f->main_quest), ==, LF_ENDING_BLADES);
	g_assert_cmpstr(lf_main_quest_get_song(f->main_quest), ==, LF_TM7_SONG_FILE);

	/* a load drops the queue: the ending completes on the next tick */
	lf_cinematics_clear(f->cinematics);
	lf_cinematics_set_presenter(f->cinematics, FALSE);
	run(f, 1);
	g_assert_true(lf_main_quest_is_completed(f->main_quest));
	g_assert_cmpint(lf_main_quest_get_ending(f->main_quest), ==, LF_ENDING_BLADES);

	/* malformed: nothing changes */
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "pending", "i", 42);
	bad = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_false(lf_main_quest_restore_state(f->main_quest, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_true(lf_main_quest_is_completed(f->main_quest));
	g_assert_cmpint(lf_main_quest_get_pending_ending(f->main_quest), ==, LF_ENDING_NONE);

	/* a contract save (no U7.1 keys) restores */
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "version", "i", 1);
	g_variant_dict_insert(&dict, "ending", "i", (gint)LF_ENDING_WAYREST);
	g_variant_dict_insert(&dict, "completed", "b", TRUE);
	bad = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_true(lf_main_quest_restore_state(f->main_quest, bad, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_main_quest_get_ending(f->main_quest), ==, LF_ENDING_WAYREST);
	g_assert_null(lf_main_quest_get_song(f->main_quest));
}

/* ------------------------------------------------------------------ */
/* songs                                                               */
/* ------------------------------------------------------------------ */

static void
on_song_changed(
	LfMusic         *music,
	const gchar     *song,
	LfMusicPlaylist  playlist,
	gpointer         user_data
){
	(void)music;
	(void)playlist;
	g_free(*(gchar **)user_data);
	*(gchar **)user_data = g_strdup(song);
}

static void
test_play_song(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *player_song = NULL;
	LfMusic *music;
	gulong id;
	guint i;

	(void)data;
	music = lf_session_get_music(f->session);
	g_assert_nonnull(music);
	id = g_signal_connect(music, "song-changed", G_CALLBACK(on_song_changed), &player_song);

	/* the quest's "play song": the player follows, no request */
	start(f, LF_TM7_SONG_QUEST);
	run(f, 12);
	g_assert_cmpstr(player_song, ==, LF_TM7_SONG_FILE);
	g_assert_cmpstr(lf_main_quest_get_song(f->main_quest), ==, LF_TM7_SONG_FILE);
	for (i = 0; i < f->songs->len; i++)
		if (g_str_has_suffix((const gchar *)g_ptr_array_index(f->songs, i), ":" LF_TM7_SONG_FILE))
			break;
	g_assert_cmpuint(i, <, f->songs->len);
	g_assert_false(has(f->requests, "media:song"));

	/* unknown songs */
	g_assert_false(lf_main_quest_play_song(f->main_quest, "song_d9", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_main_quest_play_song(f->main_quest, "dungeon", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_signal_handler_disconnect(music, id);
}

/* ------------------------------------------------------------------ */
/* "show text" actions and riddles                                     */
/* ------------------------------------------------------------------ */

/* an action object of the current scene */
static LfSceneObject *
add_action(
	Fx           *f,
	guint64       load_id,
	LfActionKind  kind,
	gint          index,
	guint64       next
){
	g_autoptr(LfSceneObject) object = NULL;
	LfSceneObjectAction action;
	LfTransform transform;

	lf_transform_identity(&transform);
	object = lf_scene_object_new(LF_SCENE_OBJECT_KIND_ACTION, 0, load_id, &transform);
	memset(&action, 0, sizeof(action));
	action.kind = kind;
	action.sound_index = index;
	action.next_load_id = next;
	lf_scene_object_set_action(object, &action);
	lf_scene_add_object(lf_world_get_scene(lf_session_get_world(f->session)), object);
	return object;
}

static void
test_show_text(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	const gchar * const *lines;
	LfActionSystem *actions;
	LfSceneObject *riddle;

	(void)data;
	/* directly: a show-text record */
	g_assert_true(lf_main_quest_show_text(f->main_quest, LF_TM7_TEXT_SHOW, FALSE, 0, &error));
	g_assert_no_error(error);
	lines = lf_main_quest_get_text(f->main_quest);
	g_assert_nonnull(lines);
	g_assert_cmpstr(lines[0], ==, "Invented: the gate is shut.");
	g_assert_null(lf_main_quest_get_question(f->main_quest));
	g_assert_cmpuint(f->texts, ==, 1);
	g_assert_false(lf_main_quest_show_text(f->main_quest, 77, FALSE, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* a riddle on an action chain inside (the spaces world's building 1
	 * of block 0 has an interior): question, then the next link */
	g_assert_true(lf_world_enter_building(lf_session_get_world(f->session),
	                                      lf_world_get_location(lf_session_get_world(f->session)),
	                                      0, 0, 1, -1, &error));
	g_assert_no_error(error);
	run(f, 2);
	g_assert_nonnull(lf_world_get_scene(lf_session_get_world(f->session)));
	actions = lf_session_get_action_system(f->session);
	g_assert_nonnull(actions);
	riddle = add_action(f, 0x7a01, LF_ACTION_KIND_SHOW_TEXT_WITH_INPUT, LF_TM7_TEXT_QUESTION, 0x7a02);
	add_action(f, 0x7a02, LF_ACTION_KIND_SHOW_TEXT, LF_TM7_TEXT_SHOW, 0);
	g_assert_true(lf_action_system_trigger(actions, riddle, &error));
	g_assert_no_error(error);
	lines = lf_main_quest_get_question(f->main_quest);
	g_assert_nonnull(lines);
	g_assert_true(g_str_has_prefix(lines[0], "Invented: who guards "));
	g_assert_null(strstr(lines[0], "%pcn"));
	g_assert_cmpuint(f->questions, ==, 1);
	g_assert_cmpuint(f->texts, ==, 2);       /* the chain stopped at the riddle */

	/* a wrong answer closes the question */
	g_assert_false(lf_main_quest_answer(f->main_quest, "a dragon"));
	g_assert_null(lf_main_quest_get_question(f->main_quest));
	g_assert_cmpuint(f->texts, ==, 2);
	g_assert_false(lf_main_quest_answer(f->main_quest, LF_TM7_TEXT_ANSWER));

	/* asked again, answered right (case and blanks do not matter) */
	g_assert_true(lf_action_system_trigger(actions, riddle, &error));
	g_assert_no_error(error);
	g_assert_true(lf_main_quest_answer(f->main_quest, "  THE Warden "));
	g_assert_null(lf_main_quest_get_question(f->main_quest));
	g_assert_cmpuint(f->texts, ==, 4);
	lines = lf_main_quest_get_text(f->main_quest);
	g_assert_cmpstr(lines[0], ==, "Invented: the gate is shut.");
}

/* ------------------------------------------------------------------ */
/* special quest items, items for foes                                  */
/* ------------------------------------------------------------------ */

/* the player's item named @name, or NULL */
static LfItem *
player_item(
	Fx          *f,
	const gchar *name
){
	LfItemCollection *items;
	guint i;

	items = lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session)));
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;
		g_autofree gchar *item_name = NULL;

		item = lf_item_collection_get_item(items, i);
		item_name = lf_item_get_name(item);
		if (g_strcmp0(item_name, name) == 0)
			return item;
	}
	return NULL;
}

static void
test_special_items(
	Fx            *f,
	gconstpointer  data
){
	const LfQuestBinding *relic;
	const LfQuestBinding *trinket;
	LfQuestResource probe;
	LfItem *artifact;
	LfItem *magic;
	guint64 uid;

	(void)data;
	uid = start(f, LF_TM7_RELIC_QUEST);
	relic = lf_quest_machine_get_binding(f->machine, uid, "relic");
	trinket = lf_quest_machine_get_binding(f->machine, uid, "trinket");
	g_assert_nonnull(relic);
	g_assert_nonnull(trinket);
	g_assert_cmpstr(relic->name, ==, "Invented Relic 6");
	run(f, 12);

	/* the artifact and the magic item the quest named */
	artifact = player_item(f, "Invented Relic 6");
	g_assert_nonnull(artifact);
	g_assert_true(lf_item_is_artifact(artifact));
	magic = player_item(f, trinket->name);
	g_assert_nonnull(magic);
	g_assert_cmpint((gint)lf_item_get_group(magic), !=, (gint)LF_ITEM_GROUP_ARTIFACTS);
	g_assert_false(has(f->requests, "give-item"));

	/* the helper's own rules */
	lf_quest_resource_init(&probe, LF_QUEST_RESOURCE_ITEM, "x");
	probe.item_group = (gint)LF_ITEM_GROUP_ARTIFACTS;
	probe.item_subgroup = LF_ARTIFACT_COUNT;
	g_assert_true(lf_main_quest_is_special_item(&probe));
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(LfItem) none = NULL;

		none = lf_main_quest_make_item(f->session, &probe, uid, 0, &error);
		g_assert_null(none);
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	}
	probe.item_group = 9;
	g_assert_false(lf_main_quest_is_special_item(&probe));
}

/* the live enemies of the active space */
static LfEnemy *
first_enemy(Fx *f)
{
	LfEntityManager *entities;
	guint i;

	entities = lf_session_get_entities(f->session);
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity))
			return LF_ENEMY(entity);
	}
	return NULL;
}

static void
test_foe_items(
	Fx            *f,
	gconstpointer  data
){
	LfQuestWorld *world;
	LfQuest *quest;
	LfEnemy *enemy;
	LfContainer *corpse;
	guint64 uid;
	guint frames;

	(void)data;
	uid = start(f, LF_TM7_RELIC_QUEST);
	run(f, 12);
	world = LF_QUEST_WORLD(lf_session_get_quest_world(f->session));
	quest = lf_quest_machine_get_quest(f->machine, uid);

	/* restrained, the letter queued, then the foe comes */
	g_assert_true(lf_quest_machine_set_task(f->machine, uid, "arm", TRUE));
	enemy = NULL;
	for (frames = 0; frames < 60 * 120 && enemy == NULL; frames += 30) {
		run(f, 30);
		enemy = first_enemy(f);
	}
	g_assert_nonnull(enemy);
	g_assert_false(lf_enemy_is_hostile(enemy));
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(enemy))), ==, 1u);
	g_assert_false(lf_quest_world_player_has_item(world, quest, uid,
	                                              (guint)lf_quest_find_resource(quest, "note")));
	g_assert_false(has(f->requests, "give-item"));
	g_assert_false(has(f->requests, "foe:restrain"));
	g_assert_false(has(f->requests, "foe:cast-spell"));
	/* the queued spell landed on the new enemy */
	g_assert_cmpuint(lf_effect_manager_get_bundle_count(lf_entity_get_effects(LF_ENTITY(enemy))), >=, 1u);

	/* unrestrained, it is hostile again */
	lf_quest_world_foe_command(world, quest, uid, (guint)lf_quest_find_resource(quest, "rats"),
	                           LF_QUEST_FOE_UNRESTRAIN, 0, NULL);
	g_assert_true(lf_enemy_is_hostile(enemy));

	/* killed: the corpse holds the letter; looted, the quest sees it */
	lf_entity_die(LF_ENTITY(enemy), NULL);
	run(f, 2);
	corpse = lf_enemy_get_corpse(enemy);
	g_assert_nonnull(corpse);
	lf_item_collection_transfer_all(lf_container_get_items(corpse),
	                                lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session))));
	g_assert_true(lf_quest_world_player_has_item(world, quest, uid,
	                                             (guint)lf_quest_find_resource(quest, "note")));
	run(f, 12);
	g_assert_true(lf_quest_machine_is_task_set(f->machine, uid, "carried"));
}

/* ------------------------------------------------------------------ */
/* the credits window                                                  */
/* ------------------------------------------------------------------ */

static void
test_credits_window(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	LfUiFrame *title;
	LfUiFrame *text;
	LfUiFrame *anywhere;

	(void)data;
	ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, f->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_CREDITS_WINDOW_NAME));
	title = lf_ui_manager_get_frame(ui, "CreditsWindowTitle");
	text = lf_ui_manager_get_frame(ui, "CreditsWindowText");
	anywhere = lf_ui_manager_get_frame(ui, "CreditsWindowAnywhere");
	g_assert_nonnull(title);
	g_assert_nonnull(text);
	g_assert_nonnull(anywhere);

	/* "continue": nothing opens */
	lf_main_quest_complete(f->main_quest, LF_ENDING_WAYREST);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CREDITS));

	/* "credits": the window names the ending and the character */
	g_object_set(lf_session_get_config(f->session), "quests-after-ending", LF_AFTER_ENDING_CREDITS,
	             NULL);
	lf_main_quest_complete(f->main_quest, LF_ENDING_KING_OF_WORMS);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CREDITS));
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(title)), ==,
	                "The King of Worms ending");
	g_assert_nonnull(strstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(text)), "King of Worms"));
	g_assert_nonnull(strstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(text)), "librefall"));
	lf_ui_button_click(LF_UI_BUTTON(anywhere), 0);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CREDITS));

	/* "title" without a front end: the game goes on, no window */
	g_object_set(lf_session_get_config(f->session), "quests-after-ending", LF_AFTER_ENDING_TITLE,
	             NULL);
	lf_main_quest_complete(f->main_quest, LF_ENDING_UNDERKING);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CREDITS));
	g_assert_cmpint(lf_main_quest_get_ending(f->main_quest), ==, LF_ENDING_UNDERKING);

	/* a "show text" action: its message box */
	g_assert_true(lf_main_quest_show_text(f->main_quest, LF_TM7_TEXT_SHOW, FALSE, 0, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
	g_assert_cmpuint(lf_ui_message_box_get_count(ui), ==, 1);
}

/* ------------------------------------------------------------------ */
/* a new game                                                          */
/* ------------------------------------------------------------------ */

static void
test_new_game_resets(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	lf_main_quest_complete(f->main_quest, LF_ENDING_SENTINEL);
	g_assert_true(lf_main_quest_play_song(f->main_quest, LF_TM7_SONG_NAME, &error));
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	g_assert_false(lf_main_quest_is_completed(f->main_quest));
	g_assert_cmpint(lf_main_quest_get_ending(f->main_quest), ==, LF_ENDING_NONE);
	g_assert_null(lf_main_quest_get_song(f->main_quest));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/main-quest/facts", test_facts);
	g_test_add("/main-quest/ending/quest", Fx, NULL, fx_setup, test_ending_quest, fx_teardown);
	g_test_add("/main-quest/ending/without-video", Fx, NULL, fx_setup, test_ending_without_video,
	           fx_teardown);
	g_test_add("/main-quest/ending/story-video", Fx, NULL, fx_setup, test_story_video, fx_teardown);
	g_test_add("/main-quest/ending/waits", Fx, NULL, fx_setup, test_ending_waits_for_cinematic,
	           fx_teardown);
	g_test_add("/main-quest/ending/skipped", Fx, NULL, fx_setup, test_ending_skipped_cinematic,
	           fx_teardown);
	g_test_add("/main-quest/ending/load", Fx, NULL, fx_setup, test_load_sync, fx_teardown);
	g_test_add("/main-quest/save", Fx, NULL, fx_setup, test_save_restore, fx_teardown);
	g_test_add("/main-quest/song", Fx, NULL, fx_setup, test_play_song, fx_teardown);
	g_test_add("/main-quest/show-text", Fx, NULL, fx_setup, test_show_text, fx_teardown);
	g_test_add("/main-quest/items/special", Fx, NULL, fx_setup, test_special_items, fx_teardown);
	g_test_add("/main-quest/items/foe", Fx, NULL, fx_setup, test_foe_items, fx_teardown);
	g_test_add("/main-quest/credits", Fx, NULL, fx_setup, test_credits_window, fx_teardown);
	g_test_add("/main-quest/new-game", Fx, NULL, fx_setup, test_new_game_resets, fx_teardown);
	return g_test_run();
}

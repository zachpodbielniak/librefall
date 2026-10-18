/*
 * test-base-leftovers.c - U8.8: the base game's leftovers: bulletin
 * boards and the animals' calls
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Synthetic data only: a board marker placed in the fixture town's
 * pixel scene, invented rumours, TEXTURE.201 animals added to the
 * fixture dungeon (docs/interact/bulletin-boards.org,
 * docs/audio/animals.org).  The bookshelf is tested with the economy
 * (tests/test-economy.c), the potion maker's units with the potions
 * (tests/test-magic-items.c), books named by their titles with the book
 * catalog (tests/test-parity-windows.c).
 */

#include <librefall.h>
#include <libregnum.h>
#include <string.h>

#include "talk/lf-talk-private.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-session.h"

#define EPS (0.01f)

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	GPtrArray *messages;
	GPtrArray *read;
	guint      sounds;
} Fixture;

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	g_ptr_array_add(((Fixture *)user_data)->messages, g_strdup(text));
}

static void
on_read(
	LfBulletinBoards *boards,
	gchar           **lines,
	gpointer          user_data
){
	(void)boards;
	g_ptr_array_add(((Fixture *)user_data)->read, g_strjoinv("|", lines));
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) animals = NULL;
	g_autofree gchar *path = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	/* twelve animal records of 8 x 8 */
	animals = lf_td_texture_archive(12, 8, 8);
	path = g_build_filename(f->world.arena2, "TEXTURE.201", NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(animals, NULL),
	                                  (gssize)g_bytes_get_size(animals), NULL));
	f->session = lf_ts_world_new_session(&f->world);
	f->messages = g_ptr_array_new_with_free_func(g_free);
	f->read = g_ptr_array_new_with_free_func(g_free);
	g_signal_connect(f->session, "message", G_CALLBACK(on_message), f);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	g_ptr_array_unref(f->messages);
	g_ptr_array_unref(f->read);
	lf_ts_world_teardown(&f->world);
}

static void
go_to_town(Fixture *f)
{
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN,
	                                          &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
}

/* --- bulletin boards --- */

static void
test_compose(void)
{
	g_auto(GStrv) bare = NULL;
	g_auto(GStrv) news = NULL;
	g_auto(GStrv) nameless = NULL;

	/* the town's name alone when nothing is posted */
	bare = lf_bulletin_board_compose("Sentinel", NULL);
	g_assert_cmpuint(g_strv_length(bare), ==, 1);
	g_assert_cmpstr(bare[0], ==, "<ce>Sentinel");
	/* with news: a blank line, then its lines */
	news = lf_bulletin_board_compose("Sentinel", "The harvest was good.\nPrices fall.");
	g_assert_cmpuint(g_strv_length(news), ==, 4);
	g_assert_cmpstr(news[1], ==, "");
	g_assert_cmpstr(news[2], ==, "The harvest was good.");
	g_assert_cmpstr(news[3], ==, "Prices fall.");
	nameless = lf_bulletin_board_compose(NULL, "");
	g_assert_cmpuint(g_strv_length(nameless), ==, 1);
	g_assert_cmpstr(nameless[0], ==, "<ce>");
}

static void
test_board(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfHookEvent) event = NULL;
	LfBulletinBoards *boards;
	LfOverworld *overworld;
	LfScene *scene;
	gfloat origin[3];
	gfloat local[3];
	gfloat board[3];
	gfloat found[3];
	gfloat beside[3];

	(void)data;
	boards = lf_bulletin_boards_get_for_session(f->session);
	g_assert_nonnull(boards);
	g_signal_connect(boards, "read", G_CALLBACK(on_read), f);

	/* inside nothing is a board */
	board[0] = board[1] = board[2] = 0.0f;
	g_assert_false(lf_bulletin_board_find(f->session, board, NULL));

	/* a board in the town's pixel scene, three metres from the player */
	go_to_town(f);
	overworld = lf_world_get_overworld(lf_session_get_world(f->session));
	scene = lf_overworld_get_pixel_scene(overworld, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_nonnull(scene);
	g_assert_true(lf_overworld_get_pixel_scene_origin(overworld, LF_TS_TOWN_X, LF_TS_TOWN_Y, origin));
	lf_session_get_player_position(f->session, board);
	board[0] += 3.0f;
	board[1] += 1.5f;
	local[0] = board[0] - origin[0];
	local[1] = board[1] - origin[1];
	local[2] = board[2] - origin[2];
	lf_scene_add_marker(scene, LF_SCENE_MARKER_BULLETIN_BOARD, local);
	g_assert_true(lf_bulletin_board_find(f->session, board, found));
	g_assert_cmpfloat_with_epsilon(found[0], board[0], EPS);
	g_assert_cmpfloat_with_epsilon(found[2], board[2], EPS);
	memcpy(beside, board, sizeof(beside));
	beside[0] += LF_BULLETIN_BOARD_REACH + 0.5f;
	g_assert_false(lf_bulletin_board_find(f->session, beside, NULL));

	/* in reach: the town's name, no news yet */
	g_assert_true(lf_bulletin_boards_read(boards, f->session, board, 3.0f));
	g_assert_cmpuint(f->read->len, ==, 1);
	g_assert_true(g_str_has_prefix(g_ptr_array_index(f->read, 0), "<ce>" LF_TS_TOWN_NAME));
	g_assert_cmpstr(lf_bulletin_boards_get_last_lines(boards)[0], ==, "<ce>" LF_TS_TOWN_NAME);

	/* with a general rumour of this region posted: the first one, as written */
	lf_rumor_mill_clear(lf_talk_manager_get_rumor_mill(lf_session_get_talk(f->session)));
	lf_rumor_mill_add_rumor(lf_talk_manager_get_rumor_mill(lf_session_get_talk(f->session)), 0, 0, 7,
	                        LF_TALK_RUMOR_TYPE_GENERAL, 8, 0, 0, "Another region's news.");
	lf_rumor_mill_add_rumor(lf_talk_manager_get_rumor_mill(lf_session_get_talk(f->session)), 0, 0, -1,
	                        LF_TALK_RUMOR_TYPE_GENERAL, 1, 0, 0, "A notice: the well is dry.");
	lf_rumor_mill_add_rumor(lf_talk_manager_get_rumor_mill(lf_session_get_talk(f->session)), 0, 0, -1,
	                        LF_TALK_RUMOR_TYPE_GENERAL, 8, 0, 0, "Second news.");
	g_assert_true(lf_bulletin_boards_read(boards, f->session, board, 2.0f));
	g_assert_cmpstr(g_ptr_array_index(f->read, 1), ==, "<ce>" LF_TS_TOWN_NAME "||A notice: the well is dry.");

	/* too far: the refusal, the click spent, no board read */
	g_ptr_array_set_size(f->messages, 0);
	g_assert_true(lf_bulletin_boards_read(boards, f->session, board, LF_ACTIVATION_NPC_DISTANCE + 1.0f));
	g_assert_cmpuint(f->read->len, ==, 2);
	g_assert_cmpuint(f->messages->len, ==, 1);
	g_assert_cmpstr(g_ptr_array_index(f->messages, 0), ==, LF_BULLETIN_BOARD_TOO_FAR);
	/* not a board: the activation goes on */
	g_assert_false(lf_bulletin_boards_read(boards, f->session, beside, 1.0f));

	/* through the activate hook: consumed on the board only */
	event = lf_hook_event_new(LF_HOOK_ACTIVATE);
	lf_hook_event_set_boolean(event, "hit", TRUE);
	lf_hook_event_set_double(event, "distance", 2.0);
	lf_hook_event_set_double(event, "x", board[0]);
	lf_hook_event_set_double(event, "y", board[1]);
	lf_hook_event_set_double(event, "z", board[2]);
	g_assert_true(lf_hook_bus_emit(lf_session_get_hooks(f->session), event));
	g_assert_cmpuint(f->read->len, ==, 3);
}

/* --- the animals' calls --- */

/* the session's "sound": clip, positional, x, y, z, volume */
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
	(void)session;
	(void)x;
	(void)y;
	(void)z;
	(void)volume;
	if (lf_animal_sound_is_animal_clip(clip)) {
		g_assert_true(positional);
		((Fixture *)user_data)->sounds++;
	}
}

static void
test_animal_table(void)
{
	/* AddAnimalAudioSource: horse, cow, pig, cat, dog; the rest mute */
	g_assert_cmpint(lf_animal_sound_for_record(0), ==, 99);
	g_assert_cmpint(lf_animal_sound_for_record(1), ==, 99);
	g_assert_cmpint(lf_animal_sound_for_record(2), ==, -1);
	g_assert_cmpint(lf_animal_sound_for_record(3), ==, 103);
	g_assert_cmpint(lf_animal_sound_for_record(6), ==, 102);
	g_assert_cmpint(lf_animal_sound_for_record(7), ==, 101);
	g_assert_cmpint(lf_animal_sound_for_record(10), ==, 100);
	g_assert_cmpint(lf_animal_sound_for_record(11), ==, -1);
	g_assert_true(lf_animal_sound_is_animal_clip(101));
	g_assert_false(lf_animal_sound_is_animal_clip(98));
	g_assert_false(lf_animal_sound_is_animal_clip(104));
}

static void
test_animals(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfLocation) castle = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *near = NULL;
	LfAnimalSounds *animals;
	LfArrivalPoint arrival;
	LfWorld *world;
	LfScene *scene;
	gfloat feet[3];
	gfloat at[3];
	guint n_floats;
	guint dog;
	guint played;
	guint r;
	guint l;

	(void)data;
	animals = lf_animal_sounds_get_for_session(f->session);
	g_assert_nonnull(animals);
	world = lf_session_get_world(f->session);
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_DUNGEON_NAME, &r, &l,
	                                         &error));
	castle = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	g_assert_true(lf_world_enter_dungeon(world, castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
	scene = lf_world_get_scene(world);

	/* nothing to hear yet */
	g_assert_null(lf_animal_sounds_collect(f->session, &n_floats));
	g_assert_cmpuint(lf_animal_sounds_update(animals, f->session, 60.0), ==, 0);

	/* a dog four metres off, a camel beside it (mute), a cat beyond reach */
	lf_session_get_player_position(f->session, feet);
	at[0] = feet[0] + 4.0f;
	at[1] = feet[1];
	at[2] = feet[2];
	dog = lf_scene_get_flat_count(scene);
	g_assert_true(lf_scene_add_flat(scene, LF_ANIMAL_SOUNDS_ARCHIVE, 9, at, &error));
	g_assert_true(lf_scene_add_flat(scene, LF_ANIMAL_SOUNDS_ARCHIVE, 2, at, &error));
	at[0] = feet[0] + LF_ANIMAL_SOUNDS_MAX_DISTANCE + 5.0f;
	g_assert_true(lf_scene_add_flat(scene, LF_ANIMAL_SOUNDS_ARCHIVE, 7, at, &error));
	g_assert_no_error(error);
	near = lf_animal_sounds_collect(f->session, &n_floats);
	g_assert_cmpuint(n_floats, ==, 4);
	g_assert_cmpfloat_with_epsilon(near[3], 100.0f, EPS);

	/* the scene's animals are found once and kept (U14.10): a moved flat,
	 * a hidden-then-shown one and a flat added later all show up in the
	 * next collect, and the same collect twice agrees */
	{
		g_autofree gfloat *again = NULL;
		gfloat far_away[3];
		gfloat back[3];

		again = lf_animal_sounds_collect(f->session, &n_floats);
		g_assert_cmpuint(n_floats, ==, 4);
		g_assert_cmpfloat_with_epsilon(again[0], near[0], EPS);
		g_assert_true(lf_scene_get_flat(scene, dog, NULL, NULL, back));
		far_away[0] = back[0] + 3.0f * LF_ANIMAL_SOUNDS_MAX_DISTANCE;
		far_away[1] = back[1];
		far_away[2] = back[2];
		lf_scene_set_flat_position(scene, dog, far_away);
		g_assert_null(lf_animal_sounds_collect(f->session, &n_floats));
		lf_scene_set_flat_position(scene, dog, back);
		g_free(again);
		again = lf_animal_sounds_collect(f->session, &n_floats);
		g_assert_cmpuint(n_floats, ==, 4);
		at[0] = feet[0] - 3.0f;
		at[1] = feet[1];
		at[2] = feet[2];
		g_assert_true(lf_scene_add_flat(scene, LF_ANIMAL_SOUNDS_ARCHIVE, 3, at, &error));
		g_free(again);
		again = lf_animal_sounds_collect(f->session, &n_floats);
		g_assert_cmpuint(n_floats, ==, 8);
	}
	g_free(near);
	near = lf_animal_sounds_collect(f->session, &n_floats);
	g_assert_cmpuint(n_floats, ==, 8);

	/* a call about every twenty seconds: in ten minutes a fair few, all the dog's */
	f->sounds = 0;
	g_signal_connect(f->session, "sound", G_CALLBACK(on_sound), f);
	played = lf_animal_sounds_update(animals, f->session, 600.0);
	g_assert_cmpuint(played, >, 5);
	g_assert_cmpuint(played, <, 120);
	g_assert_cmpuint(lf_animal_sounds_get_played_count(animals), ==, played);
	g_assert_cmpuint(f->sounds, ==, played);
	/* zero or negative time plays nothing */
	g_assert_cmpuint(lf_animal_sounds_update(animals, f->session, 0.0), ==, 0);
	g_assert_cmpuint(lf_animal_sounds_update(animals, f->session, -1.0), ==, 0);

	/* the same seed, the same calls: the stream is the animals' own */
	{
		g_autoptr(LfAnimalSounds) a = lf_animal_sounds_new(7);
		g_autoptr(LfAnimalSounds) b = lf_animal_sounds_new(7);

		g_assert_cmpuint(lf_animal_sounds_update(a, f->session, 120.0), ==,
		                 lf_animal_sounds_update(b, f->session, 120.0));
	}
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/base-leftovers/board/compose", test_compose);
	g_test_add("/base-leftovers/board/read", Fixture, NULL, fixture_setup, test_board, fixture_teardown);
	g_test_add_func("/base-leftovers/animals/table", test_animal_table);
	g_test_add("/base-leftovers/animals/calls", Fixture, NULL, fixture_setup, test_animals,
	           fixture_teardown);
	return g_test_run();
}

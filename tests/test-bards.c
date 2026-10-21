/*
 * test-bards.c - a performance pays from Personality, and an unused song
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is checked: the option off pays nothing, does not change the song
 * and refuses membership. On, tavern pay is lf_bards_pay() of the live
 * Personality, the street pays three quarters, and the song is D1.HMI,
 * which is not on a playlist. Joining stores rank 0. Jobs land on the
 * quest machine. The guild save writes "bards-rank" only when joined,
 * and a save without the key clears a member. No new guild kind.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-session.h"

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
	gboolean   bards
){
	g_autoptr(GError) error = NULL;
	LfSession *session;

	g_object_set(world->config, "guilds-bards", bards, "debug-fixed-dt", 0.0, NULL);
	session = lf_session_new(world->config, world->hooks, world->vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	return session;
}

static void
test_pay_formula(void)
{
	g_assert_cmpint(lf_bards_pay(40, 50), ==, 18);
	g_assert_cmpint(lf_bards_pay(0, 50), ==, (50 + 1) / 5);
	g_assert_cmpint(lf_bards_pay(200, 0), ==, 20);
	g_assert_cmpint(lf_bards_pay(1, -4), ==, 0);
}

static void
test_off(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfBards *bards;
	LfEntity *player;
	LfMusic *music;
	const gchar *before;
	gint gold;

	lf_ts_world_setup(&world);
	session = open_session(&world, FALSE);
	start_game(session, world.config);
	bards = lf_bards_get_for_session(session);
	player = LF_ENTITY(lf_session_get_player(session));
	music = lf_session_get_music(session);
	g_assert_nonnull(bards);
	g_assert_nonnull(player);
	g_assert_nonnull(music);
	gold = lf_entity_get_gold(player);
	before = lf_music_get_song(music);
	g_assert_cmpint(lf_bards_perform(bards, TRUE, 40, &error), ==, 0);
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player), ==, gold);
	if (before == NULL)
		g_assert_null(lf_music_get_song(music));
	else
		g_assert_cmpstr(lf_music_get_song(music), ==, before);
	g_assert_false(lf_bards_join(bards, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_false(lf_bards_is_member(bards));
	g_assert_cmpint(lf_guild_manager_get_bards_rank(lf_session_get_guilds(session)), ==, -1);
	g_assert_cmpuint(lf_bards_offer_job(bards, &error), ==, 0);
	g_assert_no_error(error);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_perform_and_jobs(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *playlist = NULL;
	g_autofree gchar *text = NULL;
	LfBards *bards;
	LfEntity *player;
	LfMusic *music;
	LfQuestMachine *machine;
	LfQuest *quest;
	gint personality;
	gint gold;
	gint pay;
	guint64 uid;

	lf_ts_world_setup(&world);
	session = open_session(&world, TRUE);
	start_game(session, world.config);
	bards = lf_bards_get_for_session(session);
	player = LF_ENTITY(lf_session_get_player(session));
	music = lf_session_get_music(session);
	machine = lf_session_get_quest_machine(session);
	g_assert_nonnull(bards);
	g_assert_nonnull(player);
	g_assert_nonnull(music);
	g_assert_nonnull(machine);
	personality = lf_entity_get_attribute(player, LF_ATTRIBUTE_PERSONALITY);
	gold = lf_entity_get_gold(player);
	pay = lf_bards_perform(bards, TRUE, 40, &error);
	g_assert_no_error(error);
	g_assert_cmpint(pay, ==, lf_bards_pay(40, personality));
	g_assert_cmpint(lf_entity_get_gold(player), ==, gold + pay);
	g_assert_cmpstr(lf_music_get_song(music), ==, "D1.HMI");
	gold = lf_entity_get_gold(player);
	pay = lf_bards_perform(bards, FALSE, 40, &error);
	g_assert_no_error(error);
	g_assert_cmpint(pay, ==, (lf_bards_pay(40, personality) * 3) / 4);
	g_assert_cmpint(lf_entity_get_gold(player), ==, gold + pay);

	playlist = g_build_filename(LF_DEV_PROJECT_DIR, "data", "tables", "music.yaml", NULL);
	g_assert_true(g_file_get_contents(playlist, &text, NULL, &error));
	g_assert_no_error(error);
	g_assert_null(strstr(text, "D1.HMI"));

	g_assert_false(lf_bards_is_member(bards));
	g_assert_cmpuint(lf_bards_offer_job(bards, &error), ==, 0);
	g_assert_no_error(error);
	g_assert_true(lf_bards_join(bards, &error));
	g_assert_no_error(error);
	g_assert_true(lf_bards_is_member(bards));
	g_assert_cmpint(lf_guild_manager_get_bards_rank(lf_session_get_guilds(session)), ==, 0);
	uid = lf_bards_offer_job(bards, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(uid, !=, 0);
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "laneballad"), ==, uid);
	quest = lf_quest_machine_get_quest(machine, uid);
	g_assert_nonnull(quest);
	g_assert_cmpstr(lf_quest_get_display_name(quest), ==, "A Lane Ballad");
	g_assert_cmpuint(lf_bards_offer_job(bards, &error), !=, 0);
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "hallrequest"), !=, 0);
	g_assert_cmpuint(lf_bards_offer_job(bards, &error), !=, 0);
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "streetverse"), !=, 0);
	g_assert_cmpuint(lf_bards_offer_job(bards, &error), ==, 0);
	g_assert_no_error(error);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_save_rank(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) joined = NULL;
	g_autoptr(GVariant) absent = NULL;
	LfGuildManager *guilds;
	gint rank;

	lf_ts_world_setup(&world);
	session = open_session(&world, TRUE);
	start_game(session, world.config);
	guilds = lf_session_get_guilds(session);
	g_assert_nonnull(guilds);
	g_assert_cmpint(lf_guild_manager_get_bards_rank(guilds), ==, -1);
	absent = lf_guild_manager_save_state(guilds);
	g_assert_false(g_variant_lookup(absent, "bards-rank", "i", &rank));
	lf_guild_manager_set_bards_rank(guilds, 2);
	joined = lf_guild_manager_save_state(guilds);
	g_assert_true(g_variant_lookup(joined, "bards-rank", "i", &rank));
	g_assert_cmpint(rank, ==, 2);
	lf_guild_manager_reset(guilds);
	g_assert_cmpint(lf_guild_manager_get_bards_rank(guilds), ==, -1);
	g_assert_true(lf_guild_manager_restore_state(guilds, joined, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_guild_manager_get_bards_rank(guilds), ==, 2);
	g_assert_true(lf_guild_manager_restore_state(guilds, absent, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_guild_manager_get_bards_rank(guilds), ==, -1);
	lf_guild_manager_set_bards_rank(guilds, -4);
	g_assert_cmpint(lf_guild_manager_get_bards_rank(guilds), ==, -1);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/bards/pay", test_pay_formula);
	g_test_add_func("/bards/off", test_off);
	g_test_add_func("/bards/perform", test_perform_and_jobs);
	g_test_add_func("/bards/save", test_save_rank);
	return g_test_run();
}

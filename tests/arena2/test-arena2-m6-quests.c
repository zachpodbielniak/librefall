/*
 * test-arena2-m6-quests.c - live quests in towns on real data (M6, U6.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in like the other tests/arena2 suites: uses $LIBREFALL_ARENA2 or
 * the autodetected install and skips without one.  Nothing is written;
 * names read from the data are compared with the data, never with text
 * kept here.
 *
 *   /arena2/m6-quests/lists      the classic quest names give guild and
 *                                social pools for every guild
 *   /arena2/m6-quests/sites      the city of Daggerfall's buildings carry
 *                                quest markers; the region has dungeons
 *                                with markers
 *   /arena2/m6-quests/new-game   _TUTOR__ and _BRISIEN start bound:
 *                                Privateer's Hold, a remote tavern,
 *                                Brisienna from FACTION.TXT
 *   /arena2/m6-quests/letter     Brisienna's letter arrives when the
 *                                quest's clock runs out; she waits in the
 *                                tavern and takes the player's click
 */

#include "librefall.h"
#include "quest/lf-quest-session-world-private.h"

#include <string.h>

/* Lady Brisienna's faction (FACTION.TXT id; Daggerfall Unity's FactionIDs) */
#define BRISIENNA_FACTION (352)

static gchar *arena2 = NULL;

static const gchar *
require_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2;
}

/* a new game in Privateer's Hold with the classic quests */
typedef struct {
	LfConfig  *config;
	LfHookBus *hooks;
	LfVfs     *vfs;
	LfSession *session;
	guint      popups;
} Game;

static void
on_message(
	LfQuestSessionWorld *world,
	guint64              uid,
	LfQuestMessageKind   kind,
	guint                message,
	gchar              **lines,
	gpointer             user_data
){
	(void)world;
	(void)uid;
	(void)message;
	(void)lines;
	if (kind == LF_QUEST_MESSAGE_POPUP)
		((Game *)user_data)->popups++;
}

static gboolean
game_start(Game *g)
{
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	memset(g, 0, sizeof(*g));
	if (require_arena2() == NULL)
		return FALSE;
	g->config = lf_config_new();
	g_object_set(g->config, "debug-seed", 1, "debug-fixed-dt", 1.0 / 60.0, NULL);
	g->hooks = lf_hook_bus_new();
	g->vfs = lf_vfs_new(arena2);
	g->session = lf_session_new(g->config, g->hooks, g->vfs, &error);
	g_assert_no_error(error);
	g_signal_connect(lf_session_get_quest_world(g->session), "show-message",
	                 G_CALLBACK(on_message), g);
	options = lf_new_game_options_new_from_config(g->config);
	g_assert_true(lf_new_game_start(g->session, options, &error));
	g_assert_no_error(error);
	return TRUE;
}

static void
game_end(Game *g)
{
	if (g->session != NULL)
		g_signal_handlers_disconnect_by_data(lf_session_get_quest_world(g->session), g);
	g_clear_object(&g->session);
	g_clear_object(&g->vfs);
	g_clear_object(&g->hooks);
	g_clear_object(&g->config);
}

static void
run(
	Game  *g,
	guint  frames
){
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_session_run_headless(g->session, frames, &error));
	g_assert_no_error(error);
}

/* the run of a quest by name, 0 when it is not running */
static guint64
run_of(
	LfQuestMachine *machine,
	const gchar    *name
){
	g_autofree guint64 *uids = NULL;
	guint n;
	guint i;

	uids = lf_quest_machine_get_quest_uids(machine, &n);
	for (i = 0; i < n; i++) {
		LfQuest *quest;

		quest = lf_quest_machine_get_quest(machine, uids[i]);
		if (quest != NULL && g_strcmp0(lf_quest_get_name(quest), name) == 0)
			return uids[i];
	}
	return 0;
}

static void
test_lists(void)
{
	g_autoptr(LfQuestLibrary) library = NULL;
	g_autoptr(LfQuestLists) lists = NULL;
	g_autoptr(GError) error = NULL;
	static const LfGuildGroup guilds[] = {
		LF_GUILD_GROUP_FIGHTERS_GUILD, LF_GUILD_GROUP_MAGES_GUILD, LF_GUILD_GROUP_KNIGHTLY_ORDER,
		LF_GUILD_GROUP_HOLY_ORDER
	};
	guint i;

	if (require_arena2() == NULL)
		return;
	library = lf_quest_library_new(arena2, NULL, LF_QUEST_SOURCE_MODE_QBN, &error);
	g_assert_no_error(error);
	lists = lf_quest_lists_new(library);
	g_printerr("# %u offerable classic quests\n", lf_quest_lists_get_count(lists));
	g_assert_cmpuint(lf_quest_lists_get_count(lists), >=, 100);
	for (i = 0; i < G_N_ELEMENTS(guilds); i++) {
		g_autoptr(GPtrArray) joining = NULL;
		g_autoptr(GPtrArray) members = NULL;

		joining = lf_quest_lists_get_guild_quests(lists, guilds[i], FALSE, 0);
		members = lf_quest_lists_get_guild_quests_ranked(lists, guilds[i], TRUE, 9, 100, -1);
		g_printerr("#   guild group %d: %u joining, %u members' quests\n", (gint)guilds[i],
		           joining->len, members->len);
		g_assert_cmpuint(joining->len, >, 0);
		g_assert_cmpuint(members->len, >, 0);
	}
	g_assert_nonnull(lf_quest_lists_pick_social_quest_leveled(lists, NULL, LF_SOCIAL_GROUP_NOBILITY,
	                                                         0, 20));
	g_assert_nonnull(lf_quest_lists_pick_social_quest_leveled(lists, NULL, LF_SOCIAL_GROUP_MERCHANTS,
	                                                         0, 20));
}

static void
test_sites(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) city = NULL;
	g_autoptr(LfRegion) region = NULL;
	g_autoptr(GPtrArray) buildings = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *blocks_path = NULL;
	guint region_index;
	guint location_index;
	guint taverns;
	guint houses;
	guint dungeons;
	guint i;

	if (require_arena2() == NULL)
		return;
	maps_path = lf_fs_find_child_ci(arena2, "MAPS.BSA");
	blocks_path = lf_fs_find_child_ci(arena2, "BLOCKS.BSA");
	maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);
	g_assert_true(lf_maps_file_find_location(maps, "Daggerfall", "Daggerfall", &region_index,
	                                         &location_index, &error));
	city = lf_maps_file_get_location(maps, region_index, location_index, &error);
	g_assert_no_error(error);

	buildings = lf_quest_sites_collect_buildings(city, blocks);
	taverns = 0;
	houses = 0;
	for (i = 0; i < buildings->len; i++) {
		const LfQuestSiteBuilding *b;

		b = (const LfQuestSiteBuilding *)g_ptr_array_index(buildings, i);
		if (!lf_quest_site_building_has_markers(b))
			continue;
		if (b->building_type == (gint)LF_BUILDING_TYPE_TAVERN)
			taverns++;
		if (lf_quest_sites_type_matches(b->building_type, LF_QUEST_SITES_ANY_HOUSE))
			houses++;
	}
	g_printerr("# Daggerfall: %u buildings, %u taverns and %u houses with quest markers\n",
	           buildings->len, taverns, houses);
	g_assert_cmpuint(buildings->len, >, 100);
	g_assert_cmpuint(taverns, >, 0);
	g_assert_cmpuint(houses, >, 0);

	/* dungeons of the region with quest markers */
	region = lf_maps_file_get_region(maps, region_index, &error);
	g_assert_no_error(error);
	dungeons = 0;
	for (i = 0; i < lf_region_get_location_count(region) && dungeons < 3; i++) {
		g_autoptr(LfLocation) location = NULL;
		g_autoptr(GArray) spawn = NULL;
		g_autoptr(GArray) item = NULL;

		if (!lf_quest_sites_dungeon_matches(lf_region_get_location(region, i), -1))
			continue;
		location = lf_maps_file_get_location(maps, region_index, i, &error);
		g_assert_no_error(error);
		spawn = g_array_new(FALSE, FALSE, sizeof(LfQuestMarker));
		item = g_array_new(FALSE, FALSE, sizeof(LfQuestMarker));
		g_assert_true(lf_quest_sites_collect_dungeon_markers(location, blocks, spawn, item));
		if (spawn->len + item->len > 0)
			dungeons++;
	}
	g_assert_cmpuint(dungeons, >, 0);
}

static void
test_new_game(void)
{
	g_autoptr(LfFactionFile) factions = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	const LfQuestBinding *b;
	const LfFactionData *brisienna;
	LfQuestMachine *machine;
	guint64 uid;
	Game g;

	if (!game_start(&g))
		return;
	machine = lf_session_get_quest_machine(g.session);
	g_assert_cmpuint(run_of(machine, "_TUTOR__"), >, 0);
	uid = run_of(machine, "_BRISIEN");
	g_assert_cmpuint(uid, >, 0);

	/* L.00: Privateer's Hold, where the game starts */
	b = lf_quest_machine_get_binding(machine, uid, "L.00");
	g_assert_nonnull(b);
	g_assert_cmpint(b->site_kind, ==, LF_QUEST_SITE_DUNGEON);
	g_assert_cmpint(b->map_x, ==, 109);
	g_assert_cmpint(b->map_y, ==, 158);

	/* dirtypit: a tavern of another town of the region */
	b = lf_quest_machine_get_binding(machine, uid, "dirtypit");
	g_assert_nonnull(b);
	g_assert_cmpint(b->site_kind, ==, LF_QUEST_SITE_BUILDING);
	g_assert_true(b->map_x != 109 || b->map_y != 158);
	g_assert_cmpstr(b->region_name, ==,
	                lf_location_get_region_name(lf_world_get_location(lf_session_get_world(g.session))));
	g_printerr("# _BRISIEN: the tavern %s in %s\n", b->name, b->location_name);

	/* P.00: the individual named in FACTION.TXT, placed later */
	bytes = lf_vfs_map_arena2(g.vfs, "FACTION.TXT", &error);
	g_assert_no_error(error);
	factions = lf_faction_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	brisienna = lf_faction_file_lookup(factions, BRISIENNA_FACTION);
	g_assert_nonnull(brisienna);
	b = lf_quest_machine_get_binding(machine, uid, "P.00");
	g_assert_nonnull(b);
	g_assert_cmpstr(b->name, ==, brisienna->name);
	g_assert_cmpint(b->faction_id, ==, BRISIENNA_FACTION);
	game_end(&g);
}

static void
test_letter(void)
{
	const LfQuestBinding *pit;
	LfQuestSessionWorld *world;
	LfQuestMachine *machine;
	LfQuest *quest;
	LfNpc *npc;
	guint64 uid;
	guint popups;
	guint day;
	Game g;

	if (!game_start(&g))
		return;
	machine = lf_session_get_quest_machine(g.session);
	world = lf_session_get_quest_world(g.session);
	uid = run_of(machine, "_BRISIEN");
	g_assert_cmpuint(uid, >, 0);
	quest = lf_quest_machine_get_quest(machine, uid);

	/* the player is at L.00: the letter's clock starts (S.05) */
	run(&g, 30);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "S.05"));
	g_assert_false(lf_quest_world_player_has_item(LF_QUEST_WORLD(world), quest, uid,
	                                              (guint)lf_quest_find_resource(quest, "I.00")));

	/* one to two weeks later the courier brings the letter */
	popups = g.popups;
	for (day = 0; day < 15 && !lf_quest_machine_is_task_set(machine, uid, "S.00"); day++) {
		lf_world_time_raise_time(lf_session_get_world_time(g.session), 86400.0);
		run(&g, 12);
	}
	g_printerr("# _BRISIEN: the courier set out after %u days\n", day);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "S.00"));

	/* he finds the player outside, by day (GivePc waits for a town and daylight) */
	{
		g_autoptr(GError) error = NULL;
		LfWorldTime *clock;
		guint frames;

		g_assert_true(lf_world_exit_interior(lf_session_get_world(g.session), &error));
		g_assert_no_error(error);
		clock = lf_session_get_world_time(g.session);
		while (lf_world_time_get_hour(clock) < 9 || lf_world_time_get_hour(clock) > 12)
			lf_world_time_raise_time(clock, 3600.0);
		for (frames = 0; frames < 6000 &&
		     !lf_quest_world_player_has_item(LF_QUEST_WORLD(world), quest, uid,
		                                     (guint)lf_quest_find_resource(quest, "I.00"));
		     frames += 60)
			run(&g, 60);
		g_printerr("# _BRISIEN: the letter came %u frames after leaving the hold\n", frames);
	}
	g_assert_true(lf_quest_world_player_has_item(LF_QUEST_WORLD(world), quest, uid,
	                                             (guint)lf_quest_find_resource(quest, "I.00")));
	g_assert_cmpuint(g.popups, >, popups);

	/* Brisienna waits in the tavern and takes the player's click */
	pit = lf_quest_machine_get_binding(machine, uid, "dirtypit");
	g_assert_true(lf_quest_world_teleport(LF_QUEST_WORLD(world), pit, -1));
	run(&g, 12);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(g.session)), ==, LF_SPACE_INTERIOR);
	npc = lf_npc_manager_find(lf_session_get_npcs(g.session),
	                          LF_QUEST_PERSON_LOAD_ID(uid, (guint)lf_quest_find_resource(quest, "P.00")));
	g_assert_nonnull(npc);
	g_assert_true(lf_quest_session_world_npc_clicked(world, npc));
	run(&g, 12);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "S.03"));
	game_end(&g);
}

int
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every case is skipped\n");

	/* the install is found first (the user's HOME); then every test runs
	 * with isolated directories, so saves and autosaves never reach the
	 * user's own */
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/m6-quests/lists", test_lists);
	g_test_add_func("/arena2/m6-quests/sites", test_sites);
	g_test_add_func("/arena2/m6-quests/new-game", test_new_game);
	g_test_add_func("/arena2/m6-quests/letter", test_letter);
	return g_test_run();
}

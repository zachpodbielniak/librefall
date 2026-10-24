/*
 * test-world-packs.c - world-pack switches at session start (M23 U23.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The switches do not read a second copy of a pack.  A switch that is
 * on requires the pack's published file name in the loose world-data
 * directory; the directory's locationnew file is what the existing
 * loader applies.  A switch that is off never looks.
 */

#include <librefall.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-session.h"

#include <json-glib/json-glib.h>
#include <string.h>

/* packs Beautiful Cities is built on, plus the cities pack and Windmills */
static const gchar * const city_files[] = {
	"BeautifulCities.dfmod",
	"RMB Resource Pack.dfmod",
	"FixedDesertArchitecture.dfmod",
	"DaggerfallExpandedTextures.dfmod",
	"DETHarvestableCrops.dfmod",
	"RosysResources.dfmod",
	"NewPaintings.dfmod",
	"Windmills.dfmod"
};

static void
touch(
	const gchar *dir,
	const gchar *name
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, "marker\n", -1, &error));
	g_assert_no_error(error);
}

/* Sentinel Docks, renamed, so the loader has a real new location to apply */
static gchar *
northwatch_json(const gchar *arena2)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonParser) parser = NULL;
	g_autofree gchar *dumped = NULL;
	JsonObject *root;
	JsonObject *table;
	guint region;
	guint index;

	path = g_build_filename(arena2, "MAPS.BSA", NULL);
	maps = lf_maps_file_new_from_file(path, &error);
	g_assert_no_error(error);
	g_assert_true(lf_maps_file_find_location(maps, NULL, LF_TS_TOWN_NAME, &region, &index, &error));
	g_assert_no_error(error);
	location = lf_maps_file_get_location(maps, region, index, &error);
	g_assert_no_error(error);
	dumped = lf_world_data_dump_location(location, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	parser = json_parser_new();
	g_assert_true(json_parser_load_from_data(parser, dumped, -1, &error));
	g_assert_no_error(error);
	root = json_node_get_object(json_parser_get_root(parser));
	json_object_set_string_member(root, "Name", "Northwatch");
	table = json_object_get_object_member(root, "MapTableData");
	g_assert_nonnull(table);
	json_object_set_int_member(table, "MapId", 1080513);
	json_object_set_int_member(table, "Longitude", 65600);
	json_object_set_int_member(table, "Latitude", 51264);
	return json_to_string(json_parser_get_root(parser), TRUE);
}

static gchar *
make_pack_dir(LfTsWorld *world)
{
	gchar *dir;
	g_autoptr(GError) error = NULL;

	dir = g_build_filename(world->root, "WorldData", NULL);
	g_assert_true(g_mkdir_with_parents(dir, 0700) == 0);
	g_object_set(world->config,
	             "mods-world-data", TRUE,
	             "mods-world-data-path", dir,
	             NULL);
	(void)error;
	return dir;
}

static void
write_northwatch(LfTsWorld *world)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *json = NULL;
	g_autoptr(GError) error = NULL;

	dir = make_pack_dir(world);
	json = northwatch_json(world->arena2);
	path = g_build_filename(dir, "locationnew-Northwatch-0.json", NULL);
	g_assert_true(g_file_set_contents(path, json, -1, &error));
	g_assert_no_error(error);
}

static void
write_city_files(
	const gchar *dir,
	gboolean     rmb,
	gboolean     textures,
	const gchar *extra
){
	guint i;

	for (i = 0; i < G_N_ELEMENTS(city_files); i++) {
		if (!rmb && g_strcmp0(city_files[i], "RMB Resource Pack.dfmod") == 0)
			continue;
		if (!textures && g_strcmp0(city_files[i], "DaggerfallExpandedTextures.dfmod") == 0)
			continue;
		touch(dir, city_files[i]);
	}
	if (!textures)
		touch(dir, "DET.dfmod");
	if (extra != NULL)
		touch(dir, extra);
}

static guint
new_location_count(LfSession *session)
{
	g_autoptr(GPtrArray) list = NULL;
	LfWorldData *world_data;

	world_data = lf_world_data_get_for_vfs(lf_session_get_vfs(session));
	g_assert_nonnull(world_data);
	list = lf_world_data_get_new_locations(world_data, 0);
	g_assert_nonnull(list);
	return list->len;
}

static void
test_defaults_off(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	gboolean wod;
	gboolean cities;
	gboolean villages;
	gboolean windmills;
	gboolean fishguard;
	gboolean dream;

	lf_ts_world_setup(&world);
	g_object_get(world.config,
	             "world-pack-world-of-daggerfall", &wod,
	             "world-pack-beautiful-cities", &cities,
	             "world-pack-beautiful-villages", &villages,
	             "world-pack-windmills", &windmills,
	             "world-pack-fishguard", &fishguard,
	             "world-pack-dream", &dream,
	             NULL);
	g_assert_false(wod);
	g_assert_false(cities);
	g_assert_false(villages);
	g_assert_false(windmills);
	g_assert_false(fishguard);
	/* DREAM is on until the player turns it off; no files is not an error */
	g_assert_true(dream);

	/* an empty directory and every switch off: the session still starts */
	g_free(make_pack_dir(&world));
	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	lf_ts_world_teardown(&world);
}

static void
test_present(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;

	lf_ts_world_setup(&world);
	write_northwatch(&world);
	dir = g_build_filename(world.root, "WorldData", NULL);
	touch(dir, "WorldOfDaggerfall.dfmod");
	g_object_set(world.config, "world-pack-world-of-daggerfall", TRUE, NULL);

	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	g_assert_cmpuint(new_location_count(session), >=, 1);
	lf_ts_world_teardown(&world);
}

static void
test_absent(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;

	lf_ts_world_setup(&world);
	dir = make_pack_dir(&world);
	g_object_set(world.config, "world-pack-world-of-daggerfall", TRUE, NULL);

	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_null(session);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "World of Daggerfall"));
	g_assert_nonnull(strstr(error->message, dir));
	lf_ts_world_teardown(&world);
}

static void
test_cities_turns_windmills_on(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	gboolean windmills;

	lf_ts_world_setup(&world);
	write_northwatch(&world);
	dir = g_build_filename(world.root, "WorldData", NULL);
	write_city_files(dir, TRUE, TRUE, NULL);
	g_object_get(world.config, "world-pack-windmills", &windmills, NULL);
	g_assert_false(windmills);
	g_object_set(world.config, "world-pack-beautiful-cities", TRUE, NULL);

	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	g_object_get(world.config, "world-pack-windmills", &windmills, NULL);
	g_assert_true(windmills);
	lf_ts_world_teardown(&world);
}

static void
test_missing_sibling(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;

	lf_ts_world_setup(&world);
	dir = make_pack_dir(&world);
	write_city_files(dir, FALSE, TRUE, NULL);
	g_object_set(world.config, "world-pack-beautiful-cities", TRUE, NULL);

	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_null(session);
	g_assert_nonnull(error);
	g_assert_nonnull(strstr(error->message, "RMB Resource Pack"));
	lf_ts_world_teardown(&world);
}

static void
test_det_alone_is_not_the_texture_pack(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;

	lf_ts_world_setup(&world);
	dir = make_pack_dir(&world);
	write_city_files(dir, TRUE, FALSE, NULL);
	g_object_set(world.config, "world-pack-beautiful-cities", TRUE, NULL);

	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_null(session);
	g_assert_nonnull(error);
	g_assert_nonnull(strstr(error->message, "Daggerfall Expanded Textures"));
	lf_ts_world_teardown(&world);
}

static void
test_crypt_refused(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;

	lf_ts_world_setup(&world);
	dir = make_pack_dir(&world);
	write_city_files(dir, TRUE, TRUE, "VisitableCrypts.dfmod");
	g_object_set(world.config, "world-pack-beautiful-cities", TRUE, NULL);

	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_null(session);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "Visitable Crypts"));
	g_assert_nonnull(strstr(error->message, "Beautiful Cities"));
	lf_ts_world_teardown(&world);
}

static void
test_graveyard_refused(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;

	lf_ts_world_setup(&world);
	dir = make_pack_dir(&world);
	write_city_files(dir, TRUE, TRUE, "TownGraveyardDungeons.dfmod");
	g_object_set(world.config, "world-pack-beautiful-cities", TRUE, NULL);

	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_null(session);
	g_assert_nonnull(error);
	g_assert_nonnull(strstr(error->message, "Town Graveyard Dungeons"));
	lf_ts_world_teardown(&world);
}

static void
test_dream_present(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;

	lf_ts_world_setup(&world);
	write_northwatch(&world);
	dir = g_build_filename(world.root, "WorldData", NULL);
	touch(dir, "DREAM.dfmod");
	g_object_set(world.config, "world-pack-dream", TRUE, NULL);

	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	lf_ts_world_teardown(&world);
}

static void
test_dream_absent(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	gboolean dream;

	lf_ts_world_setup(&world);
	dir = make_pack_dir(&world);
	g_assert_nonnull(dir);
	g_object_set(world.config, "world-pack-dream", TRUE, NULL);

	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	g_object_get(world.config, "world-pack-dream", &dream, NULL);
	g_assert_true(dream);
	lf_ts_world_teardown(&world);
}

/* an explicit off stays off when the files are there */
static void
test_dream_off(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	gboolean dream;

	lf_ts_world_setup(&world);
	dir = make_pack_dir(&world);
	touch(dir, "DREAM.dfmod");
	g_object_set(world.config, "world-pack-dream", FALSE, NULL);

	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	g_object_get(world.config, "world-pack-dream", &dream, NULL);
	g_assert_false(dream);
	lf_ts_world_teardown(&world);
}

static void
test_broken_directory(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *file = NULL;

	lf_ts_world_setup(&world);
	file = g_build_filename(world.root, "not-a-directory", NULL);
	g_assert_true(g_file_set_contents(file, "x\n", -1, &error));
	g_assert_no_error(error);
	g_object_set(world.config,
	             "mods-world-data", TRUE,
	             "mods-world-data-path", file,
	             "world-pack-fishguard", TRUE,
	             NULL);

	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_null(session);
	g_assert_nonnull(error);
	g_assert_cmpint(error->code, ==, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "could not be read"));
	lf_ts_world_teardown(&world);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/world-packs/defaults-off", test_defaults_off);
	g_test_add_func("/world-packs/present", test_present);
	g_test_add_func("/world-packs/absent", test_absent);
	g_test_add_func("/world-packs/cities-windmills", test_cities_turns_windmills_on);
	g_test_add_func("/world-packs/missing-sibling", test_missing_sibling);
	g_test_add_func("/world-packs/det-is-not-textures", test_det_alone_is_not_the_texture_pack);
	g_test_add_func("/world-packs/crypt-refused", test_crypt_refused);
	g_test_add_func("/world-packs/graveyard-refused", test_graveyard_refused);
	g_test_add_func("/world-packs/broken-directory", test_broken_directory);
	g_test_add_func("/world-packs/dream-present", test_dream_present);
	g_test_add_func("/world-packs/dream-absent", test_dream_absent);
	g_test_add_func("/world-packs/dream-off", test_dream_off);
	return g_test_run();
}

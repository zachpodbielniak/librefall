/*
 * test-arena2-parity.c - the M7 parity windows and systems on real data
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in (`make test-arena2`, U7.3): uses $LIBREFALL_ARENA2 or the
 * autodetected install and skips every case without one.  Checks that
 * every book of ARENA2/BOOKS opens and lays out in the book reader; that
 * the art of the new windows and HUD parts is there with Daggerfall
 * Unity's sizes; that the TEXT.RSC records they read exist; that the
 * townsfolk archives the third-person body uses have their walking
 * records; that location alerts speak for real towns and dungeons; and
 * that a real new game rides, keeps a wagon and refuses a horse
 * indoors.  Nothing is written; the user's directories are isolated.
 */

#include "librefall.h"
#include "entity/lf-npc-private.h"

#include <string.h>

static gchar *arena2 = NULL;

static const gchar *
require_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2;
}

/* a real session; @new_game starts at Privateer's Hold */
static LfSession *
real_session(gboolean new_game)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	LfSession *session;

	config = lf_config_new();
	saves = g_build_filename(g_get_user_data_dir(), "parity-saves", NULL);
	g_object_set(config, "debug-seed", 7, "debug-fixed-dt", 0.0166, "saves-dir", saves, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	if (new_game) {
		g_autoptr(LfNewGameOptions) options = NULL;

		options = lf_new_game_options_new_from_config(config);
		g_assert_true(lf_new_game_start(session, options, &error));
		g_assert_no_error(error);
	}
	return session;
}

/* --- books --- */

static void
test_books(void)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GArray) ids = NULL;
	g_autoptr(GError) error = NULL;
	LfVfs *vfs;
	guint pages_total;
	guint i;

	if (require_arena2() == NULL)
		return;
	session = real_session(FALSE);
	vfs = lf_session_get_vfs(session);
	ids = lf_book_catalog_list(vfs);
	g_test_message("%u books", ids->len);
	g_assert_cmpuint(ids->len, >, 50);
	ui = lf_ui_manager_new(lf_session_get_config(session), lf_session_get_hooks(session));
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);

	pages_total = 0;
	for (i = 0; i < ids->len; i++) {
		g_autoptr(LfBookFile) book = NULL;
		gint id;
		guint count;
		guint p;

		id = g_array_index(ids, gint, i);
		book = lf_book_catalog_open(vfs, id, &error);
		g_assert_no_error(error);
		g_assert_nonnull(book);
		g_assert_cmpuint(lf_book_file_get_page_count(book), >, 0);
		for (p = 0; p < lf_book_file_get_page_count(book); p++) {
			g_autoptr(GPtrArray) tokens = NULL;

			tokens = lf_book_file_get_page_tokens(book, p, &error);
			if (tokens == NULL)
				g_error("BOK%05d.TXT page %u: %s", id, p, error->message);
		}

		/* every book lays out and pages through to its end */
		if (!lf_ui_book_reader_window_open_id(ui, id, &error))
			g_error("BOK%05d.TXT: %s", id, error->message);
		g_assert_cmpint(lf_ui_book_reader_window_get_page(ui, &count), ==, 0);
		g_assert_cmpuint(count, >=, 1);
		g_assert_nonnull(lf_ui_book_reader_window_get_title(ui));
		while (lf_ui_book_reader_window_turn(ui, 1))
			;
		g_assert_cmpint(lf_ui_book_reader_window_get_page(ui, NULL), ==, (gint)count - 1);
		pages_total += count;
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_BOOK_READER);
	}
	g_test_message("%u shown pages", pages_total);

	/* a loot book item finds its book */
	{
		g_autoptr(LfItem) item = NULL;

		item = lf_item_new(lf_session_get_item_templates(session), LF_ITEM_GROUP_BOOKS, 0, &error);
		g_assert_no_error(error);
		g_assert_cmpint(lf_book_catalog_resolve_item(vfs, item), >=, 0);
		g_assert_true(lf_ui_book_reader_window_open_item(ui, item, &error));
		g_assert_no_error(error);
	}
}

/* --- art --- */

static void
check_img(
	const gchar *name,
	guint        width,
	guint        height
){
	g_autofree gchar *path = NULL;
	g_autoptr(LfImgFile) img = NULL;
	g_autoptr(GError) error = NULL;

	path = lf_fs_find_child_ci(arena2, name);
	if (path == NULL)
		g_error("%s is missing", name);
	img = lf_img_file_new_from_file(path, &error);
	if (img == NULL)
		g_error("%s: %s", name, error->message);
	g_test_message("%s: %u x %u", name, lf_img_file_get_width(img), lf_img_file_get_height(img));
	if (width > 0)
		g_assert_cmpuint(lf_img_file_get_width(img), ==, width);
	if (height > 0)
		g_assert_cmpuint(lf_img_file_get_height(img), ==, height);
}

static void
test_art(void)
{
	g_autofree gchar *cif = NULL;
	g_autoptr(LfCifRciFile) colours = NULL;
	g_autoptr(GError) error = NULL;

	if (require_arena2() == NULL)
		return;
	/* the windows (DFU's native sizes) */
	check_img("BOOK00I0.IMG", 320, 200);
	check_img("LGBK00I0.IMG", 320, 200);
	check_img("MOVE00I0.IMG", 0, 0);
	check_img("MOVE01I0.IMG", 0, 0);
	check_img("TELE00I0.IMG", 171, 57);
	/* the large HUD: the bar and the four interaction modes */
	check_img("MAIN00I0.IMG", 320, 46);
	check_img("MAIN01I0.IMG", 47, 92);
	/* the riding view */
	check_img("MRED00I0.IMG", 0, 0);
	check_img("MRED01I0.IMG", 0, 0);
	cif = lf_fs_find_child_ci(arena2, "MCOL00I0.CIF");
	g_assert_nonnull(cif);
	colours = lf_cif_rci_file_new_from_file(cif, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_cif_rci_file_get_record_count(colours), >=, 1);
}

/* --- TEXT.RSC records --- */

static void
test_text_records(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfTextRsc) text = NULL;
	g_autoptr(GError) error = NULL;
	guint found;
	guint i;

	if (require_arena2() == NULL)
		return;
	path = lf_fs_find_child_ci(arena2, "TEXT.RSC");
	g_assert_nonnull(path);
	text = lf_text_rsc_new_from_file(path, &error);
	g_assert_no_error(error);
	/* the dungeon exit's wagon question */
	g_assert_cmpint(lf_text_rsc_id_to_index(text, 38), >=, 0);
	/* the two flavour sets, one record per dungeon type */
	found = 0;
	for (i = 0; i < 19; i++) {
		if (lf_text_rsc_id_to_index(text, LF_LOCATION_ALERTS_FLAVOUR_FIRST + i) >= 0)
			found++;
		if (lf_text_rsc_id_to_index(text, LF_LOCATION_ALERTS_FLAVOUR_SECOND + i) >= 0)
			found++;
	}
	g_test_message("%u flavour records", found);
	g_assert_cmpuint(found, >=, 30);
}

/* --- the third-person body's archives --- */

static void
test_body_archives(void)
{
	static const LfRace races[] = { LF_RACE_BRETON, LF_RACE_REDGUARD, LF_RACE_NORD };
	g_autoptr(LfSession) session = NULL;
	LfAssets *assets;
	guint r;

	if (require_arena2() == NULL)
		return;
	session = real_session(FALSE);
	assets = lf_session_get_assets(session);
	for (r = 0; r < G_N_ELEMENTS(races); r++) {
		gint gender;

		for (gender = 0; gender < 2; gender++) {
			gint variant;

			for (variant = 0; variant < 4; variant++) {
				g_autoptr(LfPlayerBody) body = lf_player_body_new();
				LfTextureFile *file;
				gint archive;
				gint record;

				lf_player_body_set_character(body, races[r],
				                             gender == 0 ? LF_MOBILE_GENDER_MALE
				                                         : LF_MOBILE_GENDER_FEMALE, variant);
				archive = lf_player_body_get_archive(body);
				file = lf_assets_get_texture_file(assets, (guint)archive, NULL);
				if (file == NULL)
					g_error("TEXTURE.%03d is missing", archive);
				/* the five walking records of MoveAnims */
				g_assert_cmpuint(lf_texture_file_get_record_count(file), >=, 5);
				for (record = 0; record < 5; record++) {
					gfloat width;
					gfloat height;

					g_assert_cmpuint(lf_texture_file_get_frame_count(file, (guint)record), >=, 1);
					g_assert_true(lf_assets_get_billboard_size(assets, (guint)archive,
					                                           (guint)record, &width, &height,
					                                           NULL));
					g_assert_cmpfloat(height, >, 0.5f);
				}
			}
		}
	}
}

/* --- location alerts --- */

static void
test_location_alerts(void)
{
	g_autoptr(LfSession) session = NULL;
	g_auto(GStrv) town = NULL;
	g_auto(GStrv) dungeon = NULL;
	LfLocationAlerts *alerts;

	if (require_arena2() == NULL)
		return;
	session = real_session(FALSE);
	alerts = lf_location_alerts_get_for_session(session);
	g_assert_nonnull(alerts);
	/* the city of Daggerfall, and Privateer's Hold (a dungeon keep) */
	town = lf_location_alerts_describe(alerts, 207, 213);
	dungeon = lf_location_alerts_describe(alerts, 109, 158);
	if (town != NULL)
		g_test_message("(207, 213): %s", town[0]);
	g_assert_nonnull(dungeon);
	g_test_message("(109, 158): %s / %s", dungeon[0], dungeon[1] != NULL ? dungeon[1] : "-");
	g_assert_cmpuint(g_strv_length(dungeon), ==, 2);
	g_assert_cmpuint(strlen(dungeon[0]), >, 10);
	g_assert_null(strstr(dungeon[0], "You are entering"));
}

/* --- riding and the wagon on a real new game --- */

static void
test_transport_new_game(void)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) horse = NULL;
	g_autoptr(LfItem) cart = NULL;
	LfTransport *transport;
	LfPlayer *player;
	LfWorld *world;
	LfArrivalPoint arrival;

	if (require_arena2() == NULL)
		return;
	session = real_session(TRUE);
	transport = lf_transport_get_for_session(session);
	player = lf_session_get_player(session);
	g_assert_nonnull(transport);
	world = lf_session_get_world(session);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
	horse = lf_item_new(lf_session_get_item_templates(session), LF_ITEM_GROUP_TRANSPORTATION, 1,
	                    &error);
	g_assert_no_error(error);
	cart = lf_item_new(lf_session_get_item_templates(session), LF_ITEM_GROUP_TRANSPORTATION, 0,
	                   &error);
	g_assert_no_error(error);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), horse);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), cart);

	/* indoors: no riding; the wagon near the exit (the start is not) */
	g_assert_false(lf_transport_set_mode(transport, LF_TRANSPORT_MODE_HORSE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* outside: the horse, then a step of riding */
	g_assert_true(lf_world_teleport_map_pixel(world, 109, 158, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(session, arrival.position);
	g_assert_true(lf_transport_set_mode(transport, LF_TRANSPORT_MODE_HORSE, &error));
	g_assert_no_error(error);
	g_assert_cmpfloat(lf_player_motor_get_ride_base(lf_session_get_player_motor(session)), ==,
	                  LF_TRANSPORT_HORSE_RIDE_BASE);
	g_assert_true(lf_transport_can_access_wagon(transport, &error));
	g_assert_no_error(error);
	{
		LfMotorInput in;
		guint i;

		memset(&in, 0, sizeof(in));
		in.forward = 1.0f;
		lf_session_set_player_input(session, &in);
		for (i = 0; i < 60; i++)
			lf_session_step(session, 0.0166);
		lf_session_set_player_input(session, NULL);
	}
	g_assert_true(lf_transport_is_riding(transport));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	/* the install is found with the user's directories, then the tests
	 * run with isolated ones (M7 contract) */
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/parity/books", test_books);
	g_test_add_func("/arena2/parity/art", test_art);
	g_test_add_func("/arena2/parity/text-records", test_text_records);
	g_test_add_func("/arena2/parity/body-archives", test_body_archives);
	g_test_add_func("/arena2/parity/location-alerts", test_location_alerts);
	g_test_add_func("/arena2/parity/transport", test_transport_new_game);
	return g_test_run();
}

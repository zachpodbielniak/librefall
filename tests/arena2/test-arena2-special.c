/*
 * test-arena2-special.c - artifacts, Daedra and curses on real data
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in (M9 lane special; built by the tests/arena2 pattern rule, run
 * by `make test-arena2` once its recipe runs every tests/arena2 binary,
 * see docs/design/lane-requests/special.org): uses $LIBREFALL_ARENA2 or
 * the autodetected install and skips every case without one.  Checks
 * that the 23 artifacts resolve to MAGIC.DEF templates by subtype and by
 * name, carry their own power and become items; that the sixteen Daedra
 * FLCs open and play, the summoning's TEXT.RSC records exist and the
 * summoned window runs over them; that the curses' art and videos are
 * there, FACTION.TXT gives every region a clan and some regions a
 * cemetery; and that a vampirism infection on a real new game ends in a
 * vampire of a real clan.  Nothing is written.
 */

#include "librefall.h"
#include "items/lf-magic-items-private.h"

#include <string.h>

static gchar *arena2 = NULL;

/* skips the current test without data; returns the ARENA2 path */
static const gchar *
require_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2;
}

/* a session over the real data with a new game at Privateer's Hold */
static LfSession *
real_session(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	LfSession *session;

	config = lf_config_new();
	g_object_set(config, "debug-seed", 3, "debug-fixed-dt", 0.0166, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	return session;
}

/* --- artifacts --- */

static void
test_artifacts(void)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfMagicDef *magic_def;
	gint i;

	if (require_arena2() == NULL)
		return;
	session = real_session();
	magic_def = lf_magic_get_magic_def(lf_session_get_magic(session));
	if (magic_def == NULL) {
		g_test_skip("no MAGIC.DEF");
		return;
	}
	g_assert_cmpuint(lf_magic_items_get_artifact_count(magic_def), ==, LF_ARTIFACT_COUNT);
	for (i = 0; i < LF_ARTIFACT_COUNT; i++) {
		const LfMagicItemTemplate *template;
		g_autoptr(LfItem) item = NULL;
		const gchar *key;
		gint index;
		guint e;

		/* by subtype and back by MAGIC.DEF's own name */
		index = lf_artifacts_get_template_index(magic_def, (LfArtifact)i);
		g_assert_cmpint(index, >=, 0);
		template = lf_magic_def_get_template(magic_def, (guint)index);
		g_assert_nonnull(template);
		g_test_message("artifact %d %s: \"%s\"", i, lf_artifact_get_key((LfArtifact)i),
		               template->name);
		g_assert_cmpint(lf_artifact_from_name(template->name), ==, i);

		/* its own power, when it has one, is its special enchantment */
		key = lf_artifact_get_effect_key((LfArtifact)i);
		if (key != NULL || i == LF_ARTIFACT_HIRCINE_RING) {
			gboolean found;

			found = FALSE;
			for (e = 0; e < LF_MAGIC_ITEM_ENCHANTMENT_COUNT; e++) {
				if (template->enchantment_types[e] == LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT &&
				    template->enchantment_params[e] == i)
					found = TRUE;
			}
			g_assert_true(found);
		}
		if (key != NULL)
			g_assert_nonnull(lf_effect_registry_get_template(lf_effect_registry_get_default(),
			                                                 key));

		/* every enchantment resolves to an effect key */
		for (e = 0; e < LF_MAGIC_ITEM_ENCHANTMENT_COUNT; e++) {
			if (template->enchantment_types[e] < 0)
				continue;
			g_assert_nonnull(lf_enchant_classic_effect_key(template->enchantment_types[e],
			                                               template->enchantment_params[e]));
		}

		/* an item (needs FALL.EXE's templates) */
		if (lf_session_get_item_templates(session) == NULL)
			continue;
		item = lf_artifacts_create(session, (LfArtifact)i, &error);
		g_assert_no_error(error);
		g_assert_nonnull(item);
		g_assert_true(lf_item_is_artifact(item));
		g_assert_cmpint(lf_artifacts_get_item_artifact(magic_def, item), ==, i);
	}

	/* quest reward names */
	if (lf_session_get_item_templates(session) != NULL) {
		g_autoptr(LfItem) reward = NULL;

		reward = lf_artifacts_create_reward(session, "Oghma_Infinium", &error);
		g_assert_no_error(error);
		g_assert_cmpint(lf_artifacts_get_item_artifact(magic_def, reward), ==,
		                LF_ARTIFACT_OGHMA_INFINIUM);
	}
}

/* --- Daedra --- */

static void
test_daedra_flcs(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	guint i;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	for (i = 0; i < lf_daedra_get_count(); i++) {
		g_autoptr(LfVideoPlayer) player = NULL;
		g_autoptr(GError) error = NULL;
		const LfDaedra *daedra;
		guint width;
		guint height;

		daedra = lf_daedra_get(i);
		player = lf_video_player_new_from_vfs(vfs, daedra->video, &error);
		g_assert_no_error(error);
		g_assert_nonnull(player);
		lf_video_player_get_size(player, &width, &height);
		g_assert_cmpuint(width, >, 0);
		g_assert_cmpuint(height, >, 0);
		g_assert_cmpfloat(lf_video_player_get_duration(player), >, 0.0);
		lf_video_player_advance(player, 1.0);
		g_assert_nonnull(lf_video_player_get_frame_rgba(player));
		g_test_message("%s: %ux%u, %.2f s", daedra->video, width, height,
		               lf_video_player_get_duration(player));
	}
}

static void
test_daedra_window(void)
{
	static const guint records[] = {
		LF_DAEDRA_TEXT_NOT_TODAY, LF_DAEDRA_TEXT_ARE_YOU_SURE, LF_DAEDRA_TEXT_SUMMONED_BEFORE,
		LF_DAEDRA_TEXT_FAILED, LF_CURSES_TEXT_DEATH_IS_NOT_ETERNAL, LF_CURSES_TEXT_NOT_SATED
	};
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfUiDaedraWindow) window = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) before = NULL;
	guint i;

	if (require_arena2() == NULL)
		return;
	session = real_session();
	for (i = 0; i < G_N_ELEMENTS(records); i++) {
		g_auto(GStrv) lines = NULL;

		lines = lf_ui_daedra_window_record_lines(session, records[i],
		                                         lf_session_get_random(session), &error);
		g_assert_no_error(error);
		g_assert_nonnull(lines);
		g_assert_cmpuint(g_strv_length(lines), >, 0);
	}

	/* Hircine speaks record 482 over his animation */
	before = lf_ui_daedra_window_record_lines(session, LF_DAEDRA_TEXT_SUMMONED_BEFORE, NULL,
	                                          &error);
	g_assert_no_error(error);
	window = lf_ui_daedra_window_new_text(session, lf_daedra_get(0),
	                                      (const gchar * const *)before);
	ui = lf_ui_manager_new(lf_session_get_config(session), lf_session_get_hooks(session));
	g_assert_true(lf_ui_daedra_window_attach(window, ui, &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_ui_daedra_window_get_video(window));
	for (i = 0; i < 300; i++)
		lf_ui_manager_update(ui, 0.05);
	g_assert_nonnull(lf_ui_daedra_window_get_video(window));
	while (!lf_ui_daedra_window_is_closed(window))
		g_assert_true(lf_ui_daedra_window_click(window));
	g_assert_null(lf_ui_daedra_window_get_open(ui));
}

/* --- curses --- */

static void
test_curse_art(void)
{
	static const gchar * const images[] = {
		"WERE00I0.IMG", "WERE01I0.IMG", "SCBG08I0.IMG", "WOLF00I0.IMG", "BOAR00I0.IMG"
	};
	static const gchar * const videos[] = {
		LF_CURSES_VIDEO_VAMPIRE_DREAM, LF_CURSES_VIDEO_VAMPIRE_DEATH,
		LF_CURSES_VIDEO_LYCANTHROPE_DREAM
	};
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfCifRciFile) heads = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);

	/* one vampire head per birth race and gender */
	bytes = lf_vfs_map_arena2(vfs, "VAMP00I0.CIF", &error);
	g_assert_no_error(error);
	heads = lf_cif_rci_file_new_from_bytes(bytes, "VAMP00I0.CIF", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_cif_rci_file_get_record_count(heads), >=, 16);

	for (i = 0; i < G_N_ELEMENTS(images); i++) {
		g_autoptr(GBytes) image = NULL;

		image = lf_vfs_map_arena2(vfs, images[i], &error);
		g_assert_no_error(error);
		g_assert_cmpuint(g_bytes_get_size(image), >, 0);
	}
	for (i = 0; i < G_N_ELEMENTS(videos); i++) {
		g_autoptr(LfVideoPlayer) player = NULL;

		player = lf_video_player_new_from_vfs(vfs, videos[i], &error);
		g_assert_no_error(error);
		g_assert_cmpfloat(lf_video_player_get_duration(player), >, 0.0);
	}
}

static void
test_clans_and_cemeteries(void)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfFactionFile) factions = NULL;
	g_autoptr(GHashTable) clans = NULL;
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;
	guint cemeteries;
	guint r;

	if (require_arena2() == NULL)
		return;
	session = real_session();
	bytes = lf_vfs_map_arena2(lf_session_get_vfs(session), "FACTION.TXT", &error);
	g_assert_no_error(error);
	factions = lf_faction_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	maps = lf_world_get_maps(lf_session_get_world(session));
	clans = g_hash_table_new(g_direct_hash, g_direct_equal);
	cemeteries = 0;
	for (r = 0; r < lf_maps_file_get_region_count(maps); r++) {
		g_autoptr(LfLocation) cemetery = NULL;
		LfVampireClan clan;

		clan = lf_curses_clan_for_region(factions, (gint)r);
		g_assert_nonnull(lf_vampire_clan_get_name(clan));
		g_hash_table_add(clans, GINT_TO_POINTER(clan));
		cemetery = lf_curses_pick_cemetery(maps, (gint)r, lf_session_get_random(session));
		if (cemetery != NULL) {
			g_assert_true(lf_location_has_dungeon(cemetery));
			cemeteries++;
		}
	}
	g_test_message("%u vampire clans over %u regions, %u regions with a cemetery",
	               g_hash_table_size(clans), lf_maps_file_get_region_count(maps), cemeteries);
	g_assert_cmpuint(g_hash_table_size(clans), >=, 5);
	g_assert_cmpuint(cemeteries, >, 10);
}

/* a vampirism infection on a real new game ends in a vampire */
static void
test_vampire_run(void)
{
	g_autoptr(LfSession) session = NULL;
	LfEffectManager *manager;
	LfWorldTime *clock;
	LfCurses *curses;
	LfPlayer *player;
	guint i;

	if (require_arena2() == NULL)
		return;
	session = real_session();
	player = lf_session_get_player(session);
	lf_entity_set_level(LF_ENTITY(player), 5);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	clock = lf_session_get_world_time(session);
	curses = lf_curses_get_for_session(session);
	g_assert_true(lf_curses_infect(manager, LF_CURSE_VAMPIRE));
	lf_curses_update(curses);
	g_assert_cmpint(lf_curses_get_infection_region(curses), >=, 0);
	for (i = 0; i < 6 && lf_curses_get_curse(manager) == LF_CURSE_NONE; i++) {
		lf_world_time_raise_time(clock, 1440.0 * 60.0);
		lf_magic_update(lf_session_get_magic(session), session, 0.0);
		lf_curses_update(curses);
	}
	g_assert_cmpint(lf_curses_get_curse(manager), ==, LF_CURSE_VAMPIRE);
	g_assert_nonnull(lf_vampire_clan_get_name(lf_curses_get_vampire_clan(manager)));
	g_test_message("a %s vampire in %s", lf_vampire_clan_get_name(lf_curses_get_vampire_clan(manager)),
	               lf_world_get_location(lf_session_get_world(session)) != NULL
	               ? lf_location_get_name(lf_world_get_location(lf_session_get_world(session)))
	               : "the wilderness");
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	/* the install is found with the user's directories, then the tests
	 * run with isolated ones: saves, addons and caches never reach the
	 * user's (M7 contract) */
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/special/artifacts", test_artifacts);
	g_test_add_func("/arena2/special/daedra-flcs", test_daedra_flcs);
	g_test_add_func("/arena2/special/daedra-window", test_daedra_window);
	g_test_add_func("/arena2/special/curse-art", test_curse_art);
	g_test_add_func("/arena2/special/clans-and-cemeteries", test_clans_and_cemeteries);
	g_test_add_func("/arena2/special/vampire-run", test_vampire_run);
	return g_test_run();
}

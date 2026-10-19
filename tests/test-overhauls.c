/*
 * test-overhauls.c - replacement packs: scan, order, on/off, saving, the picker (U9.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the replacements directory, its packs and the configuration
 * files live in each test's isolated XDG directories; the picker runs
 * on a new game's session over the synthetic world of
 * lf-test-session.h.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

/* writes @text to @dir/@relative, creating directories */
static void
put(
	const gchar *dir,
	const gchar *relative,
	const gchar *text
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *parent = NULL;

	path = g_build_filename(dir, relative, NULL);
	parent = g_path_get_dirname(path);
	g_assert_cmpint(g_mkdir_with_parents(parent, 0700), ==, 0);
	g_assert_true(g_file_set_contents(path, text, -1, &error));
	g_assert_no_error(error);
}

/*
 * make_packs:
 * Under @dir: hd-textures (two textures, a sidecar), ui-pack (an IMG, a
 * CIF frame, a font), music (a song, a clip), empty (a readme only, no
 * pack), and loose clips straight in the directory (the loose pack).
 */
static void
make_packs(const gchar *dir)
{
	put(dir, "hd-textures/Textures/210_1-0.png", "png");
	put(dir, "hd-textures/Textures/TEXTURE.302_0-0.png", "png");
	put(dir, "hd-textures/Textures/504_1-0.xml", "<info/>");
	put(dir, "hd-textures/readme.txt", "not counted");
	put(dir, "ui-pack/Textures/Img/COMPASS.IMG.png", "png");
	put(dir, "ui-pack/textures/cifrci/WEAPON04.CIF_0-0.png", "png");
	put(dir, "ui-pack/Fonts/FONT0003.FNT", "fnt");
	put(dir, "music/Sound/song_16.ogg", "ogg");
	put(dir, "music/Sound/ArrowShoot.wav", "wav");
	put(dir, "empty/readme.txt", "nothing for us");
	put(dir, "Sound/SpookyHigh.wav", "wav");
}

static gchar *
packs_dir(void)
{
	return g_build_filename(g_get_user_data_dir(), "librefall", "replacements", NULL);
}

/* the ids in order, joined by spaces */
static gchar *
order_of(LfOverhauls *packs)
{
	GPtrArray *list;
	GString *out;
	guint i;

	list = lf_overhauls_get_packs(packs);
	out = g_string_new(NULL);
	for (i = 0; i < list->len; i++) {
		if (i > 0)
			g_string_append_c(out, ' ');
		g_string_append(out, lf_overhaul_pack_get_id((LfOverhaulPack *)g_ptr_array_index(list, i)));
	}
	return g_string_free(out, FALSE);
}

static void
count_change(
	LfOverhauls *packs,
	gpointer     user_data
){
	(void)packs;
	(*(guint *)user_data)++;
}

static void
test_contents_describe(void)
{
	g_autofree gchar *none = lf_pack_contents_describe(LF_PACK_CONTENT_NONE);
	g_autofree gchar *ui = lf_pack_contents_describe(LF_PACK_CONTENT_IMAGES | LF_PACK_CONTENT_FONTS);
	g_autofree gchar *all = lf_pack_contents_describe(LF_PACK_CONTENT_TEXTURES | LF_PACK_CONTENT_CIF |
	                                                  LF_PACK_CONTENT_SOUNDS | LF_PACK_CONTENT_MUSIC);
	GFlagsClass *flags;

	g_assert_cmpstr(none, ==, "nothing");
	g_assert_cmpstr(ui, ==, "UI");
	g_assert_cmpstr(all, ==, "textures, UI, sounds, music");
	flags = (GFlagsClass *)g_type_class_ref(LF_TYPE_PACK_CONTENTS);
	g_assert_cmpstr(g_flags_get_first_value(flags, LF_PACK_CONTENT_MUSIC)->value_nick, ==, "music");
	g_type_class_unref(flags);
}

static void
test_scan(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfOverhauls) packs = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *order = NULL;
	g_autofree gchar *default_dir = NULL;
	LfOverhaulPack *pack;
	guint changes;

	config = lf_config_new();
	packs = lf_overhauls_new(config);
	g_assert_true(lf_overhauls_get_config(packs) == config);

	/* the default directory may be missing: no packs, no error */
	changes = 0;
	g_signal_connect(packs, "changed", G_CALLBACK(count_change), &changes);
	default_dir = lf_overhauls_get_directory(packs);
	dir = packs_dir();
	g_assert_cmpstr(default_dir, ==, dir);
	g_assert_true(lf_overhauls_scan(packs, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_overhauls_get_packs(packs)->len, ==, 0);

	/* the packs, alphabetical by id until ordered */
	make_packs(dir);
	g_assert_true(lf_overhauls_scan(packs, &error));
	g_assert_no_error(error);
	order = order_of(packs);
	g_assert_cmpstr(order, ==, "hd-textures loose music ui-pack");
	g_assert_cmpuint(changes, ==, 2);

	pack = lf_overhauls_find(packs, "hd-textures");
	g_assert_nonnull(pack);
	g_assert_cmpuint(lf_overhaul_pack_get_contents(pack), ==, LF_PACK_CONTENT_TEXTURES);
	g_assert_cmpuint(lf_overhaul_pack_get_file_count(pack), ==, 3);
	g_assert_true(g_str_has_suffix(lf_overhaul_pack_get_path(pack), "hd-textures"));
	pack = lf_overhauls_find(packs, "ui-pack");
	g_assert_cmpuint(lf_overhaul_pack_get_contents(pack), ==,
	                 LF_PACK_CONTENT_IMAGES | LF_PACK_CONTENT_CIF | LF_PACK_CONTENT_FONTS);
	pack = lf_overhauls_find(packs, "music");
	g_assert_cmpuint(lf_overhaul_pack_get_contents(pack), ==,
	                 LF_PACK_CONTENT_MUSIC | LF_PACK_CONTENT_SOUNDS);
	pack = lf_overhauls_find(packs, LF_OVERHAULS_LOOSE_PACK_ID);
	g_assert_cmpuint(lf_overhaul_pack_get_contents(pack), ==, LF_PACK_CONTENT_SOUNDS);
	g_assert_cmpuint(lf_overhaul_pack_get_file_count(pack), ==, 1);
	g_assert_cmpstr(lf_overhaul_pack_get_path(pack), ==, dir);
	g_assert_null(lf_overhauls_find(packs, "empty"));
	g_assert_null(lf_overhauls_find(packs, "Sound"));

	/* the configured order: named first, the rest by id */
	{
		const gchar *wanted[] = { "ui-pack", "music", NULL };
		g_autofree gchar *ordered = NULL;

		g_object_set(config, "replacements-order", wanted, NULL);
		g_assert_true(lf_overhauls_scan(packs, &error));
		ordered = order_of(packs);
		g_assert_cmpstr(ordered, ==, "ui-pack music hd-textures loose");
	}

	/* an explicit directory must exist */
	g_object_set(config, "replacements-dir", "/nonexistent/librefall-packs", NULL);
	g_assert_false(lf_overhauls_scan(packs, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpuint(lf_overhauls_get_packs(packs)->len, ==, 0);

	/* "~" works in an explicit one */
	{
		g_autofree gchar *home_packs = g_build_filename(g_get_home_dir(), "packs", NULL);
		g_autofree gchar *got = NULL;

		put(home_packs, "solo/Sound/song_01.mid", "MThd");
		g_object_set(config, "replacements-dir", "~/packs", NULL);
		got = lf_overhauls_get_directory(packs);
		g_assert_cmpstr(got, ==, home_packs);
		g_assert_true(lf_overhauls_scan(packs, &error));
		g_assert_cmpuint(lf_overhauls_get_packs(packs)->len, ==, 1);
	}
}

static void
test_order_and_apply(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfOverhauls) packs = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *order = NULL;
	g_auto(GStrv) stored = NULL;
	g_auto(GStrv) disabled = NULL;
	g_autofree gchar *found = NULL;
	const gchar *owner;

	dir = packs_dir();
	make_packs(dir);
	/* two packs replacing the same texture */
	put(dir, "ui-pack/Textures/210_1-0.png", "png");

	config = lf_config_new();
	packs = lf_overhauls_new(config);
	g_assert_true(lf_overhauls_scan(packs, &error));
	vfs = lf_vfs_new(dir);

	/* every pack on: the first one wins */
	g_assert_true(lf_overhauls_is_enabled(packs, "hd-textures"));
	g_assert_false(lf_overhauls_is_enabled(packs, "nope"));
	g_assert_cmpuint(lf_overhauls_apply(packs, vfs), ==, 4);
	g_assert_cmpuint(lf_vfs_get_pack_count(vfs), ==, 4);
	found = lf_dfu_find_texture(vfs, 210, 1, 0, LF_DFU_TEXTURE_MAP_ALBEDO, &owner);
	g_assert_cmpstr(owner, ==, "pack:hd-textures");
	g_clear_pointer(&found, g_free);

	/* move ui-pack to the top (clamped), write the whole order */
	g_assert_true(lf_overhauls_move(packs, "ui-pack", -10));
	g_assert_false(lf_overhauls_move(packs, "ui-pack", -1));
	g_assert_false(lf_overhauls_move(packs, "ui-pack", 0));
	g_assert_false(lf_overhauls_move(packs, "nope", 1));
	order = order_of(packs);
	g_assert_cmpstr(order, ==, "ui-pack hd-textures loose music");
	g_object_get(config, "replacements-order", &stored, NULL);
	g_assert_cmpstr(stored[0], ==, "ui-pack");
	g_assert_cmpuint(g_strv_length(stored), ==, 4);
	g_assert_true(lf_overhauls_move(packs, "hd-textures", 2));
	g_clear_pointer(&order, g_free);
	order = order_of(packs);
	g_assert_cmpstr(order, ==, "ui-pack loose music hd-textures");

	lf_overhauls_apply(packs, vfs);
	found = lf_dfu_find_texture(vfs, 210, 1, 0, LF_DFU_TEXTURE_MAP_ALBEDO, &owner);
	g_assert_cmpstr(owner, ==, "pack:ui-pack");
	g_clear_pointer(&found, g_free);

	/* switch ui-pack off: hd-textures wins again */
	g_assert_true(lf_overhauls_set_enabled(packs, "ui-pack", FALSE));
	g_assert_true(lf_overhauls_set_enabled(packs, "ui-pack", FALSE));
	g_assert_false(lf_overhauls_set_enabled(packs, "nope", FALSE));
	g_object_get(config, "replacements-disabled", &disabled, NULL);
	g_assert_cmpuint(g_strv_length(disabled), ==, 1);
	g_assert_false(lf_overhauls_is_enabled(packs, "ui-pack"));
	g_assert_cmpuint(lf_overhauls_apply(packs, vfs), ==, 3);
	found = lf_dfu_find_texture(vfs, 210, 1, 0, LF_DFU_TEXTURE_MAP_ALBEDO, &owner);
	g_assert_cmpstr(owner, ==, "pack:hd-textures");
	g_clear_pointer(&found, g_free);
	g_assert_true(lf_overhauls_set_enabled(packs, "ui-pack", TRUE));
	g_assert_true(lf_overhauls_is_enabled(packs, "ui-pack"));

	/* replacements.enabled off: nothing is mounted */
	g_object_set(config, "replacements-enabled", FALSE, NULL);
	g_assert_cmpuint(lf_overhauls_apply(packs, vfs), ==, 0);
	g_assert_cmpuint(lf_vfs_get_pack_count(vfs), ==, 0);
	g_assert_null(lf_dfu_find_texture(vfs, 210, 1, 0, LF_DFU_TEXTURE_MAP_ALBEDO, NULL));

	/* the listing */
	{
		g_autofree gchar *text = lf_overhauls_describe(packs);

		g_assert_nonnull(strstr(text, "replacements.enabled is off"));
		g_assert_nonnull(strstr(text, "1. ui-pack [on] textures, UI (4 files)"));
		g_assert_nonnull(strstr(text, "2. loose [on] sounds (1 file)"));
	}
}

static void
test_save(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfConfig) reread = NULL;
	g_autoptr(LfOverhauls) packs = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *user = NULL;
	g_auto(GStrv) order = NULL;
	g_auto(GStrv) disabled = NULL;
	gdouble volume;

	dir = packs_dir();
	make_packs(dir);
	config = lf_config_new();
	packs = lf_overhauls_new(config);
	g_assert_true(lf_overhauls_scan(packs, &error));
	g_assert_true(lf_overhauls_move(packs, "music", -2));
	g_assert_true(lf_overhauls_set_enabled(packs, "loose", FALSE));

	/* an existing file keeps its other options; command line values of
	 * this run (here a volume set on @config) are not written */
	file = g_build_filename(g_get_user_config_dir(), "packs.yaml", NULL);
	put(g_get_user_config_dir(), "packs.yaml", "audio:\n  music-volume: 0.25\n");
	g_object_set(config, "audio-music-volume", 0.75, NULL);
	g_assert_true(lf_overhauls_save(packs, file, &error));
	g_assert_no_error(error);
	reread = lf_config_new();
	g_assert_true(lf_config_load_yaml_file(reread, file, &error));
	g_assert_no_error(error);
	g_object_get(reread, "replacements-order", &order, "replacements-disabled", &disabled,
	             "audio-music-volume", &volume, NULL);
	g_assert_cmpstr(order[0], ==, "music");
	g_assert_cmpstr(disabled[0], ==, "loose");
	g_assert_null(disabled[1]);
	g_assert_cmpfloat_with_epsilon(volume, 0.25, 1e-9);

	/* the default path: the user configuration */
	g_assert_true(lf_overhauls_save(packs, NULL, &error));
	g_assert_no_error(error);
	user = lf_config_get_user_yaml_path();
	g_assert_true(g_file_test(user, G_FILE_TEST_IS_REGULAR));

	/* a file that does not parse is not written over */
	put(g_get_user_config_dir(), "packs.yaml", "audio: [unclosed\n");
	g_assert_false(lf_overhauls_save(packs, file, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	{
		g_autofree gchar *text = NULL;

		g_assert_true(g_file_get_contents(file, &text, NULL, NULL));
		g_assert_cmpstr(text, ==, "audio: [unclosed\n");
	}
}

/* --- the picker --- */

static void
test_window(void)
{
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfOverhauls) packs = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *row = NULL;
	g_autofree gchar *save = NULL;
	LfTsWorld world;
	LfUiFrame *button;

	dir = packs_dir();
	make_packs(dir);

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	session = lf_ts_world_new_session(&world);
	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	ui = lf_ui_manager_new(world.config, world.hooks);
	packs = lf_overhauls_new(world.config);
	g_assert_true(lf_overhauls_scan(packs, &error));
	save = g_build_filename(g_get_user_config_dir(), "picker.yaml", NULL);

	/* no store, no windows: nothing opens */
	g_assert_cmpuint(lf_assets_get_generation(lf_session_get_assets(session)), ==, 0);
	g_assert_false(lf_ui_overhauls_window_open(ui));
	lf_ui_overhauls_window_set_store(ui, packs, save);
	g_assert_true(lf_ui_overhauls_window_get_store(ui) == packs);
	g_assert_false(lf_ui_overhauls_window_open(ui));
	g_assert_true(lf_ui_hud_create(ui, session, &error));
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);
	g_assert_null(lf_ui_overhauls_window_get_row(ui, 0));

	/* the options window's button opens it */
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_OPTIONS));
	button = lf_ui_manager_get_frame(ui, "OptionsWindowOverhauls");
	g_assert_nonnull(button);
	lf_ui_button_click(LF_UI_BUTTON(button), 0);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_OVERHAULS));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_OPTIONS));
	/* its Close brings the options window back */
	g_assert_true(lf_ui_overhauls_window_click(ui, "Close"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_OPTIONS));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_OVERHAULS));
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_OPTIONS);
	g_assert_true(lf_ui_overhauls_window_open(ui));

	row = lf_ui_overhauls_window_get_row(ui, 0);
	g_assert_cmpstr(row, ==, "1. hd-textures [on] textures");
	g_clear_pointer(&row, g_free);
	row = lf_ui_overhauls_window_get_row(ui, 3);
	g_assert_cmpstr(row, ==, "4. ui-pack [on] UI");
	g_clear_pointer(&row, g_free);
	g_assert_null(lf_ui_overhauls_window_get_row(ui, 4));
	g_assert_nonnull(strstr(lf_ui_overhauls_window_get_status(ui), "the top one wins"));

	/* the first row has no "^", the last no "v"; one page only */
	g_assert_false(lf_ui_overhauls_window_click(ui, "Row0Up"));
	g_assert_false(lf_ui_overhauls_window_click(ui, "Row3Down"));
	g_assert_false(lf_ui_overhauls_window_click(ui, "Row4Toggle"));
	g_assert_false(lf_ui_overhauls_window_click(ui, "Next"));

	/* switch the first off, move the last up: saved at once */
	g_assert_true(lf_ui_overhauls_window_click(ui, "Row0Toggle"));
	row = lf_ui_overhauls_window_get_row(ui, 0);
	g_assert_cmpstr(row, ==, "1. hd-textures [off] textures");
	g_clear_pointer(&row, g_free);
	/* G7: applied at once, the uploaded textures reloaded (a new asset generation) */
	g_assert_cmpstr(lf_ui_overhauls_window_get_status(ui), ==, "Saved and applied; the art on screen is reloaded.");
	g_assert_cmpuint(lf_assets_get_generation(lf_session_get_assets(session)), ==, 1);
	g_assert_true(lf_ui_overhauls_window_click(ui, "Row3Up"));
	row = lf_ui_overhauls_window_get_row(ui, 2);
	g_assert_cmpstr(row, ==, "3. ui-pack [on] UI");
	g_clear_pointer(&row, g_free);
	{
		g_autoptr(LfConfig) reread = lf_config_new();
		g_auto(GStrv) order = NULL;
		g_auto(GStrv) disabled = NULL;

		g_assert_true(lf_config_load_yaml_file(reread, save, &error));
		g_assert_no_error(error);
		g_object_get(reread, "replacements-order", &order, "replacements-disabled", &disabled, NULL);
		g_assert_cmpstr(order[2], ==, "ui-pack");
		g_assert_cmpstr(disabled[0], ==, "hd-textures");
	}

	/* close: opened on its own, nothing comes back */
	g_assert_true(lf_ui_overhauls_window_click(ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_OVERHAULS));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_OPTIONS));
	g_assert_null(lf_ui_overhauls_window_get_status(ui));
	g_assert_false(lf_ui_overhauls_window_click(ui, "Close"));

	g_clear_object(&ui);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/overhauls/contents", test_contents_describe);
	g_test_add_func("/overhauls/scan", test_scan);
	g_test_add_func("/overhauls/order-and-apply", test_order_and_apply);
	g_test_add_func("/overhauls/save", test_save);
	g_test_add_func("/overhauls/window", test_window);
	return g_test_run();
}

/*
 * test-arena2-loose.c - loose-file replacements over real Daggerfall data (opt-in)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 unit U9.1.  Run with real data only (LIBREFALL_ARENA2 or an
 * autodetected install); every test skips without it.  A synthetic pack
 * made here (solid-colour PNGs, the committed test tone) replaces a
 * real wall texture, a nature flat's size, the inventory screen, a
 * weapon frame and its iron variant, a sound clip and a song, and the
 * checks compare against the original data: sizes stay the original's,
 * pixels come from the pack.  Nothing from the data is printed beyond
 * sizes.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

static gchar *arena2 = NULL;

static gboolean
have_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2 != NULL;
}

/* a solid PNG at @dir/@relative */
static void
put_png(
	const gchar *dir,
	const gchar *relative,
	gint         w,
	gint         h,
	guint8       red
){
	g_autoptr(GrlImage) image = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *parent = NULL;
	GrlColor color;

	color.r = red;
	color.g = 1;
	color.b = 2;
	color.a = 255;
	image = grl_image_new_color(w, h, &color);
	path = g_build_filename(dir, relative, NULL);
	parent = g_path_get_dirname(path);
	g_assert_cmpint(g_mkdir_with_parents(parent, 0700), ==, 0);
	g_assert_true(grl_image_export(image, path));
}

static void
put_text(
	const gchar *dir,
	const gchar *relative,
	const gchar *text
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *parent = NULL;

	path = g_build_filename(dir, relative, NULL);
	parent = g_path_get_dirname(path);
	g_assert_cmpint(g_mkdir_with_parents(parent, 0700), ==, 0);
	g_assert_true(g_file_set_contents(path, text, -1, NULL));
}

/* copies the committed test tone to @dir/@relative */
static void
put_tone(
	const gchar *dir,
	const gchar *relative
){
	g_autofree gchar *source = NULL;
	g_autofree gchar *contents = NULL;
	gsize length;
	g_autofree gchar *path = NULL;
	g_autofree gchar *parent = NULL;

	source = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "audio", "tone.ogg", NULL);
	g_assert_true(g_file_get_contents(source, &contents, &length, NULL));
	path = g_build_filename(dir, relative, NULL);
	parent = g_path_get_dirname(path);
	g_assert_cmpint(g_mkdir_with_parents(parent, 0700), ==, 0);
	g_assert_true(g_file_set_contents(path, contents, (gssize)length, NULL));
}

static guint8
red_of(GrlImage *image)
{
	g_autoptr(GrlColor) color = grl_image_get_pixel(image, 0, 0);

	return color->r;
}

static void
test_art(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfAssets) plain = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfUiSkin) skin = NULL;
	g_autoptr(GrlImage) wall = NULL;
	g_autofree gchar *pack = NULL;
	gfloat flat_w;
	gfloat flat_h;
	gfloat w;
	gfloat h;
	guint tw;
	guint th;
	guint iw;
	guint ih;
	GrlImage *inventory;
	LfUiSkinClassic *classic;

	if (!have_arena2())
		return;

	vfs = lf_vfs_new(arena2);
	plain = lf_assets_new(vfs, NULL);
	g_assert_true(lf_assets_get_texture_size(plain, 301, 0, &tw, &th, &error));
	g_assert_no_error(error);
	g_assert_true(lf_assets_get_billboard_size(plain, 504, 0, &flat_w, &flat_h, &error));
	g_assert_no_error(error);

	/* --- the pack --- */
	pack = g_build_filename(g_get_user_data_dir(), "librefall", "replacements", "real-test", NULL);
	put_png(pack, "Textures/301_0-0.png", (gint)tw * 4, (gint)th * 4, 123);
	put_text(pack, "Textures/504_0-0.xml", "<info><scaleX>2</scaleX><scaleY>1.5</scaleY></info>");
	put_png(pack, "Textures/Img/INVE00I0.IMG.png", 640, 400, 45);
	put_png(pack, "Textures/CifRci/WEAPON04.CIF_0-0.png", 200, 160, 66);
	put_png(pack, "Textures/CifRci/WEAPON04.CIF_0-0_Iron.png", 200, 160, 67);
	lf_vfs_add_pack(vfs, pack, "real-test");
	assets = lf_assets_new(vfs, NULL);

	/* a wall texture: the pack's pixels, the original's UV size */
	wall = lf_assets_load_texture_image(assets, 301, 0, 0, FALSE, &error);
	g_assert_no_error(error);
	g_assert_cmpint(grl_image_get_width(wall), ==, (gint)tw * 4);
	g_assert_cmpuint(red_of(wall), ==, 123);
	g_assert_true(lf_assets_get_texture_size(assets, 301, 0, &iw, &ih, &error));
	g_assert_cmpuint(iw, ==, tw);
	g_assert_cmpuint(ih, ==, th);

	/* a nature flat grown by its sidecar */
	g_assert_true(lf_assets_get_billboard_size(assets, 504, 0, &w, &h, &error));
	g_assert_cmpfloat(fabsf(w - flat_w * 2.0f), <, 1e-4f);
	g_assert_cmpfloat(fabsf(h - flat_h * 1.5f), <, 1e-4f);

	/* the inventory screen: 640x400 pixels laid out at 320x200 */
	skin = lf_ui_skin_new(LF_UI_SKIN_KIND_CLASSIC, &error);
	g_assert_no_error(error);
	classic = LF_UI_SKIN_CLASSIC(skin);
	g_assert_true(lf_ui_skin_load(skin, assets, &error));
	g_assert_no_error(error);
	inventory = lf_ui_skin_classic_load_image(classic, "classic:INVE00I0.IMG", &error);
	g_assert_no_error(error);
	g_assert_cmpint(grl_image_get_width(inventory), ==, 640);
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "classic:INVE00I0.IMG", &iw, &ih, &error));
	g_assert_cmpuint(iw, ==, 320);
	g_assert_cmpuint(ih, ==, 200);

	/* a weapon frame and its iron variant */
	{
		g_autoptr(GrlImage) none = lf_assets_load_cif_replacement(assets, "WEAPON04.CIF", 0, 0, -1);
		g_autoptr(GrlImage) iron = lf_assets_load_cif_replacement(assets, "WEAPON04.CIF", 0, 0, 0);
		g_autoptr(GrlImage) steel = lf_assets_load_cif_replacement(assets, "WEAPON04.CIF", 0, 0, 1);

		g_assert_cmpuint(red_of(none), ==, 66);
		g_assert_cmpuint(red_of(iron), ==, 67);
		g_assert_null(steel);
	}
}

static void
test_audio(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSoundLibrary) library = NULL;
	g_autoptr(GBytes) original = NULL;
	g_autoptr(GBytes) replaced = NULL;
	g_autofree gchar *pack = NULL;
	gdouble before;

	if (!have_arena2())
		return;

	vfs = lf_vfs_new(arena2);
	library = lf_sound_library_new(vfs, &error);
	g_assert_no_error(error);
	original = lf_sound_library_get_wav(library, 3, &error);
	g_assert_no_error(error);
	before = lf_sound_wav_get_duration(original);

	/* ArrowShoot (clip 3) as an Ogg Vorbis clip */
	pack = g_build_filename(g_get_user_data_dir(), "librefall", "replacements", "real-audio", NULL);
	put_tone(pack, "Sound/ArrowShoot.ogg");
	put_tone(pack, "Sound/song_16.ogg");
	lf_vfs_add_pack(vfs, pack, "real-audio");
	lf_sound_library_clear_cache(library);
	g_assert_true(lf_sound_library_has_override(library, 3));
	replaced = lf_sound_library_get_wav(library, 3, &error);
	g_assert_no_error(error);
	g_assert_cmpfloat(fabs(lf_sound_wav_get_duration(replaced) - 0.5), <, 0.03);
	g_assert_cmpfloat(fabs(before - 0.5), >, 1e-6);

#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	{
		g_autoptr(LfConfig) config = lf_config_new();
		g_autoptr(LfMusicPlayer) player = NULL;
		g_autoptr(GError) local = NULL;

		/* the song plays from the pack when a SoundFont is installed */
		player = lf_music_player_new_full(config, vfs, FALSE, &local);
		if (player == NULL) {
			g_test_message("music skipped: %s", local->message);
			return;
		}
		g_assert_true(lf_music_player_play(player, "16.HMI", &error));
		g_assert_no_error(error);
		g_assert_true(g_str_has_suffix(lf_music_player_get_replacement(player), "song_16.ogg"));
		g_assert_true(lf_music_player_is_playing(player));
	}
#endif
}

gint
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
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	/* the install is found first (the user's HOME); the packs then live
	 * in the isolated directories of each test */
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/loose/art", test_art);
	g_test_add_func("/arena2/loose/audio", test_audio);
	return g_test_run();
}

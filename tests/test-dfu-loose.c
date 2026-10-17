/*
 * test-dfu-loose.c - Daggerfall Unity loose files: names, layers, consumers (U9.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a synthetic ARENA2 (lf_td_make_arena2() plus an IMG, a CIF,
 * a font, DAGGER.SND and MIDI.BSA written here), a "mod" overlay and
 * replacement packs in a temporary directory, PNGs drawn with graylib,
 * WAVs written by hand and the committed tests/fixtures/audio/tone.ogg
 * (half a second of a 440 Hz tone, made for these tests).  Every
 * replacement kind is checked against the original it replaces, and
 * every broken file falls back to the original with a warning.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-writer.h"
#include "fixtures/lf-test-m4.h"

/* ---------------------------------------------------------------- */
/* fixtures                                                           */
/* ---------------------------------------------------------------- */

typedef struct {
	gchar     *root;
	gchar     *arena2;
	gchar     *mod;     /* a mod's data/ overlay */
	gchar     *pack_a;  /* replacement packs */
	gchar     *pack_b;
	LfVfs     *vfs;
	LfAssets  *assets;
} Fixture;

/* writes @size bytes of @data to @dir/@relative, creating directories */
static gchar *
put_file(
	const gchar   *dir,
	const gchar   *relative,
	gconstpointer  data,
	gsize          size
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *parent = NULL;
	gchar *path;

	path = g_build_filename(dir, relative, NULL);
	parent = g_path_get_dirname(path);
	g_assert_cmpint(g_mkdir_with_parents(parent, 0700), ==, 0);
	g_assert_true(g_file_set_contents(path, (const gchar *)data, (gssize)size, &error));
	g_assert_no_error(error);
	return path;
}

static void
put_bytes(
	const gchar *dir,
	const gchar *relative,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;

	path = put_file(dir, relative, g_bytes_get_data(bytes, NULL), g_bytes_get_size(bytes));
}

/* a solid @w x @h PNG of red @red at @dir/@relative */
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
	color.g = 7;
	color.b = 9;
	color.a = 255;
	image = grl_image_new_color(w, h, &color);
	path = g_build_filename(dir, relative, NULL);
	parent = g_path_get_dirname(path);
	g_assert_cmpint(g_mkdir_with_parents(parent, 0700), ==, 0);
	g_assert_true(grl_image_export(image, path));
}

/* the red of pixel (0, 0) */
static guint8
red_of(GrlImage *image)
{
	g_autoptr(GrlColor) color = NULL;

	color = grl_image_get_pixel(image, 0, 0);
	return color->r;
}

/* a headered IMG of @w x @h, pixels 1, 2, 3, ... */
static GBytes *
build_img(
	gint16 w,
	gint16 h
){
	GByteArray *b;
	gint i;

	b = g_byte_array_new();
	lf_tw_img_header(b, 0, 0, w, h, 0, (guint16)(w * h));
	for (i = 0; i < w * h; i++)
		lf_tw_u8(b, (guint8)(1 + i % 250));
	return g_byte_array_free_to_bytes(b);
}

/* a FNT whose cells are @fixed wide */
static GBytes *
build_fnt(guint16 fixed)
{
	GByteArray *b;
	guint i;
	guint start;

	b = g_byte_array_new();
	start = 4 + LF_FNT_GLYPH_COUNT * 4;
	lf_tw_u16(b, fixed);
	lf_tw_u16(b, 7);
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++) {
		lf_tw_u16(b, (guint16)(start + i * LF_FNT_GLYPH_DATA_LENGTH));
		lf_tw_u16(b, 3);
	}
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++)
		lf_tw_zeros(b, LF_FNT_GLYPH_DATA_LENGTH);
	return g_byte_array_free_to_bytes(b);
}

/* a PCM WAV image: @rate Hz, 8-bit mono, @frames samples */
static GBytes *
build_wav(
	guint32 rate,
	guint32 frames
){
	GByteArray *b;

	b = g_byte_array_new();
	g_byte_array_append(b, (const guint8 *)"RIFF", 4);
	lf_tw_u32(b, 36 + frames);
	g_byte_array_append(b, (const guint8 *)"WAVEfmt ", 8);
	lf_tw_u32(b, 16);
	lf_tw_u16(b, 1);
	lf_tw_u16(b, 1);
	lf_tw_u32(b, rate);
	lf_tw_u32(b, rate);
	lf_tw_u16(b, 1);
	lf_tw_u16(b, 8);
	g_byte_array_append(b, (const guint8 *)"data", 4);
	lf_tw_u32(b, frames);
	lf_tw_zeros(b, frames);
	return g_byte_array_free_to_bytes(b);
}

/* the committed Ogg Vorbis fixture */
static GBytes *
tone_ogg(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	gchar *contents;
	gsize length;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "audio", "tone.ogg", NULL);
	g_assert_true(g_file_get_contents(path, &contents, &length, &error));
	g_assert_no_error(error);
	return g_bytes_new_take(contents, length);
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) img = NULL;
	g_autoptr(GBytes) fnt = NULL;
	g_autoptr(GBytes) snd = NULL;
	g_autoptr(GBytes) a = NULL;
	g_autoptr(GBytes) b = NULL;
	GByteArray *cif;
	GBytes *records[2];
	static const guint32 ids[2] = { 1, 2 };

	(void)data;
	f->root = g_dir_make_tmp("lf-dfu-XXXXXX", NULL);
	g_assert_nonnull(f->root);
	f->arena2 = lf_td_make_arena2(f->root);

	/* --- UI art: an IMG, a CIF of two records, the default font --- */
	img = build_img(9, 4);
	put_bytes(f->arena2, "COMPASS.IMG", img);
	a = build_img(2, 2);
	b = build_img(3, 1);
	cif = g_byte_array_new();
	g_byte_array_append(cif, g_bytes_get_data(a, NULL), (guint)g_bytes_get_size(a));
	g_byte_array_append(cif, g_bytes_get_data(b, NULL), (guint)g_bytes_get_size(b));
	{
		g_autoptr(GBytes) cif_bytes = g_byte_array_free_to_bytes(cif);

		put_bytes(f->arena2, "TEST.CIF", cif_bytes);
	}
	fnt = build_fnt(6);
	put_bytes(f->arena2, "FONT0003.FNT", fnt);

	/* --- DAGGER.SND: clips 0 and 1, 100 and 50 samples --- */
	{
		guint8 *s0 = (guint8 *)g_malloc(100);
		guint8 *s1 = (guint8 *)g_malloc(50);

		memset(s0, 0x80, 100);
		memset(s1, 0x80, 50);
		records[0] = g_bytes_new_take(s0, 100);
		records[1] = g_bytes_new_take(s1, 50);
	}
	snd = lf_tw_bsa_numbers(2, ids, records);
	g_bytes_unref(records[0]);
	g_bytes_unref(records[1]);
	put_bytes(f->arena2, "DAGGER.SND", snd);

	f->mod = g_build_filename(f->root, "mods", "art-mod", "data", NULL);
	f->pack_a = g_build_filename(f->root, "replacements", "pack-a", NULL);
	f->pack_b = g_build_filename(f->root, "replacements", "pack-b", NULL);
	g_assert_cmpint(g_mkdir_with_parents(f->mod, 0700), ==, 0);
	g_assert_cmpint(g_mkdir_with_parents(f->pack_a, 0700), ==, 0);
	g_assert_cmpint(g_mkdir_with_parents(f->pack_b, 0700), ==, 0);

	f->vfs = lf_vfs_new(f->arena2);
	f->assets = lf_assets_new(f->vfs, NULL);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->assets);
	g_clear_object(&f->vfs);
	lf_td_rm_rf(f->root);
	g_free(f->root);
	g_free(f->arena2);
	g_free(f->mod);
	g_free(f->pack_a);
	g_free(f->pack_b);
}

/* ---------------------------------------------------------------- */
/* names                                                              */
/* ---------------------------------------------------------------- */

static void
test_names(void)
{
	g_autofree gchar *albedo = NULL;
	g_autofree gchar *emission = NULL;
	g_autofree gchar *gloss = NULL;
	g_autofree gchar *spooky = NULL;
	g_autofree gchar *arrow = NULL;
	g_autofree gchar *footstep = NULL;
	g_autofree gchar *song = NULL;
	g_autofree gchar *fday = NULL;
	g_autofree gchar *path_song = NULL;
	GEnumClass *maps;

	/* TextureReplacement.GetName() */
	albedo = lf_dfu_texture_name(210, 3, 0, LF_DFU_TEXTURE_MAP_ALBEDO);
	g_assert_cmpstr(albedo, ==, "210_3-0");
	emission = lf_dfu_texture_name(9, 12, 2, LF_DFU_TEXTURE_MAP_EMISSION);
	g_assert_cmpstr(emission, ==, "009_12-2_Emission");
	gloss = lf_dfu_texture_name(301, 0, 0, LF_DFU_TEXTURE_MAP_METALLIC_GLOSS);
	g_assert_cmpstr(gloss, ==, "301_0-0_MetallicGloss");
	maps = (GEnumClass *)g_type_class_ref(LF_TYPE_DFU_TEXTURE_MAP);
	g_assert_cmpstr(g_enum_get_value(maps, LF_DFU_TEXTURE_MAP_METALLIC_GLOSS)->value_nick, ==,
	                "metallic-gloss");
	g_type_class_unref(maps);

	/* SoundClips member names */
	spooky = lf_dfu_sound_name(0);
	g_assert_cmpstr(spooky, ==, "SpookyHigh");
	arrow = lf_dfu_sound_name(3);
	g_assert_cmpstr(arrow, ==, "ArrowShoot");
	footstep = lf_dfu_sound_name(22);
	g_assert_cmpstr(footstep, ==, "ArenaFootstep1");
	g_assert_null(lf_dfu_sound_name(-1));
	g_assert_null(lf_dfu_sound_name(100000));

	/* SongFiles member names */
	song = lf_dfu_song_name("16.HMI");
	g_assert_cmpstr(song, ==, "song_16");
	fday = lf_dfu_song_name("FDAY___D.HMI");
	g_assert_cmpstr(fday, ==, "song_fday___d");
	path_song = lf_dfu_song_name("music/DUNGEON5.hmi");
	g_assert_cmpstr(path_song, ==, "song_dungeon5");

	/* MetalTypes in weapon material order */
	g_assert_cmpstr(lf_dfu_metal_name(0), ==, "Iron");
	g_assert_cmpstr(lf_dfu_metal_name(1), ==, "Steel");
	g_assert_cmpstr(lf_dfu_metal_name(9), ==, "Daedric");
	g_assert_null(lf_dfu_metal_name(-1));
	g_assert_null(lf_dfu_metal_name(10));
}

/* ---------------------------------------------------------------- */
/* layers and precedence                                              */
/* ---------------------------------------------------------------- */

static void
test_layers(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *found = NULL;
	g_autofree gchar *mod_texture = NULL;
	g_autofree gchar *pack_texture = NULL;
	const gchar *owner;
	const gchar *candidates[3];
	gint index;

	(void)data;

	/* nothing anywhere */
	g_assert_null(lf_dfu_find_texture(f->vfs, 210, 1, 0, LF_DFU_TEXTURE_MAP_ALBEDO, &owner));
	g_assert_null(owner);

	/* a mod with the older layout, then the DFU name in a pack */
	put_png(f->mod, "textures/TEXTURE.210/1-0.png", 4, 4, 10);
	lf_vfs_add_overlay(f->vfs, f->mod, "art-mod");
	found = lf_dfu_find_texture(f->vfs, 210, 1, 0, LF_DFU_TEXTURE_MAP_ALBEDO, &owner);
	g_assert_nonnull(found);
	g_assert_cmpstr(owner, ==, "art-mod");
	g_clear_pointer(&found, g_free);

	/* the mod's DFU name wins over its own older name */
	put_png(f->mod, "Textures/210_1-0.png", 4, 4, 11);
	mod_texture = g_build_filename(f->mod, "Textures", "210_1-0.png", NULL);
	found = lf_dfu_find_texture(f->vfs, 210, 1, 0, LF_DFU_TEXTURE_MAP_ALBEDO, &owner);
	g_assert_cmpstr(found, ==, mod_texture);
	g_clear_pointer(&found, g_free);

	/* a pack beats every mod, whatever the case of its names */
	put_png(f->pack_a, "TEXTURES/texture.210_1-0.PNG", 4, 4, 20);
	lf_vfs_add_pack(f->vfs, f->pack_a, "pack-a");
	g_assert_cmpuint(lf_vfs_get_pack_count(f->vfs), ==, 1);
	pack_texture = g_build_filename(f->pack_a, "TEXTURES", "texture.210_1-0.PNG", NULL);
	found = lf_dfu_find_texture(f->vfs, 210, 1, 0, LF_DFU_TEXTURE_MAP_ALBEDO, &owner);
	g_assert_cmpstr(found, ==, pack_texture);
	g_assert_cmpstr(owner, ==, "pack:pack-a");
	g_clear_pointer(&found, g_free);

	/* the pack added last wins */
	put_png(f->pack_b, "Textures/210_1-0.png", 4, 4, 30);
	lf_vfs_add_pack(f->vfs, f->pack_b, "pack-b");
	found = lf_dfu_find_texture(f->vfs, 210, 1, 0, LF_DFU_TEXTURE_MAP_ALBEDO, &owner);
	g_assert_cmpstr(owner, ==, "pack:pack-b");
	g_clear_pointer(&found, g_free);

	/* candidates: the layer decides first, then the name */
	candidates[0] = "Textures/210_2-0.png";
	candidates[1] = "textures/TEXTURE.210/1-0.png";
	candidates[2] = NULL;
	found = lf_vfs_find_override_first(f->vfs, candidates, &owner, &index);
	g_assert_cmpstr(owner, ==, "art-mod");
	g_assert_cmpint(index, ==, 1);
	g_clear_pointer(&found, g_free);

	/* without packs the mod is back on top; removing mods leaves nothing */
	g_assert_cmpuint(lf_vfs_remove_packs(f->vfs), ==, 2);
	g_assert_cmpuint(lf_vfs_get_pack_count(f->vfs), ==, 0);
	found = lf_dfu_find_texture(f->vfs, 210, 1, 0, LF_DFU_TEXTURE_MAP_ALBEDO, &owner);
	g_assert_cmpstr(owner, ==, "art-mod");
	g_clear_pointer(&found, g_free);
	g_assert_cmpuint(lf_vfs_remove_overlays(f->vfs, "art-mod"), ==, 1);
	g_assert_null(lf_dfu_find_texture(f->vfs, 210, 1, 0, LF_DFU_TEXTURE_MAP_ALBEDO, NULL));

	/* the other lookups' paths */
	put_png(f->pack_a, "Textures/Img/COMPASS.IMG.png", 2, 2, 1);
	put_png(f->pack_a, "Textures/CifRci/WEAPON04.CIF_3-2.png", 2, 2, 1);
	put_png(f->pack_a, "Textures/CifRci/WEAPON04.CIF_3-2_Ebony.png", 2, 2, 1);
	{
		g_autoptr(GBytes) fnt = build_fnt(5);
		g_autoptr(GBytes) wav = build_wav(22050, 10);

		put_bytes(f->pack_a, "Fonts/FONT0003.FNT", fnt);
		put_bytes(f->pack_a, "Sound/ArrowShoot.wav", wav);
		put_bytes(f->pack_a, "Sound/song_16.mid", wav);
	}
	lf_vfs_add_pack(f->vfs, f->pack_a, "pack-a");
	{
		g_autofree gchar *img = lf_dfu_find_image(f->vfs, "compass.img", NULL);
		g_autofree gchar *cif = lf_dfu_find_cif(f->vfs, "WEAPON04.CIF", 3, 2, NULL, NULL);
		g_autofree gchar *ebony = lf_dfu_find_cif(f->vfs, "WEAPON04.CIF", 3, 2, "Ebony", NULL);
		g_autofree gchar *iron = lf_dfu_find_cif(f->vfs, "WEAPON04.CIF", 3, 2, "Iron", NULL);
		g_autofree gchar *font = lf_dfu_find_font(f->vfs, "FONT0003.FNT", NULL);
		g_autofree gchar *sound = lf_dfu_find_sound(f->vfs, 3, NULL);
		g_autofree gchar *none = lf_dfu_find_sound(f->vfs, 0, NULL);
		g_autofree gchar *song = NULL;
		gboolean midi;

		g_assert_nonnull(img);
		g_assert_nonnull(cif);
		g_assert_true(g_str_has_suffix(ebony, "_Ebony.png"));
		g_assert_null(iron);   /* a metal looks only for its own file */
		g_assert_nonnull(font);
		g_assert_true(g_str_has_suffix(sound, "ArrowShoot.wav"));
		g_assert_null(none);
		g_assert_null(lf_dfu_find_sound(f->vfs, -4, NULL));
		song = lf_dfu_find_song(f->vfs, "16.HMI", &midi, NULL);
		g_assert_nonnull(song);
		g_assert_true(midi);
		g_assert_null(lf_dfu_find_song(f->vfs, "17.HMI", &midi, NULL));
		g_assert_false(midi);
	}
}

/* ---------------------------------------------------------------- */
/* billboard sidecars                                                 */
/* ---------------------------------------------------------------- */

static void
test_billboard_xml(void)
{
	g_autoptr(GError) error = NULL;
	gfloat x;
	gfloat y;
	guint i;
	static const gchar * const broken[] = {
		"<info><scaleX>abc</scaleX></info>",
		"<info><scaleX>-1</scaleX></info>",
		"<info><scaleY>0</scaleY></info>",
		"<info><scaleY>nan</scaleY></info>",
		"<info><scaleX>2</scaleX>",
		"not xml at all",
		"<?xml version=\"1.0\"",
		"<info><scaleX>1.5x</scaleX></info>"
	};

	/* both keys, a declaration, a BOM and keys we do not read */
	g_assert_true(lf_dfu_parse_billboard_xml(
		"\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
		"<info>\n  <renderMode>Cutout</renderMode>\n  <scaleX> 1.25 </scaleX>\n"
		"  <scaleY>2</scaleY>\n</info>\n", -1, &x, &y, &error));
	g_assert_no_error(error);
	g_assert_cmpfloat_with_epsilon(x, 1.25f, 1e-6f);
	g_assert_cmpfloat_with_epsilon(y, 2.0f, 1e-6f);

	/* one key; the other stays 1; a nested scaleX is not the root's */
	g_assert_true(lf_dfu_parse_billboard_xml("<a><scaleY>0.5</scaleY><b><scaleX>9</scaleX></b></a>",
	                                         -1, &x, &y, &error));
	g_assert_cmpfloat_with_epsilon(x, 1.0f, 1e-6f);
	g_assert_cmpfloat_with_epsilon(y, 0.5f, 1e-6f);

	/* keys are case-sensitive like XElement.Element() */
	g_assert_true(lf_dfu_parse_billboard_xml("<a><SCALEX>3</SCALEX></a>", -1, &x, &y, &error));
	g_assert_cmpfloat_with_epsilon(x, 1.0f, 1e-6f);

	for (i = 0; i < G_N_ELEMENTS(broken); i++) {
		g_assert_false(lf_dfu_parse_billboard_xml(broken[i], -1, &x, &y, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_cmpfloat(x, ==, 1.0f);
		g_assert_cmpfloat(y, ==, 1.0f);
	}
}

static void
test_billboard_scale(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfAssets) fresh = NULL;
	gfloat w0;
	gfloat h0;
	gfloat w;
	gfloat h;
	gfloat sx;
	gfloat sy;
	static const gchar sidecar[] = "<info><scaleX>2</scaleX><scaleY>0.5</scaleY></info>";
	static const gchar bad[] = "<info><scaleX>wide</scaleX></info>";

	(void)data;

	/* the plain size of TEXTURE.504 record 1 (a nature flat) */
	g_assert_true(lf_assets_get_billboard_size(f->assets, 504, 1, &w0, &h0, &error));
	g_assert_no_error(error);
	g_assert_false(lf_dfu_get_billboard_scale(f->vfs, 504, 1, &sx, &sy));
	g_assert_cmpfloat(sx, ==, 1.0f);

	/* a pack's sidecar scales it (a new store: sizes are read once) */
	{
		g_autofree gchar *path = put_file(f->pack_a, "Textures/504_1-0.xml", sidecar, strlen(sidecar));
	}
	lf_vfs_add_pack(f->vfs, f->pack_a, "pack-a");
	g_assert_true(lf_dfu_get_billboard_scale(f->vfs, 504, 1, &sx, &sy));
	g_assert_cmpfloat_with_epsilon(sx, 2.0f, 1e-6f);
	g_assert_cmpfloat_with_epsilon(sy, 0.5f, 1e-6f);
	fresh = lf_assets_new(f->vfs, NULL);
	g_assert_true(lf_assets_get_billboard_size(fresh, 504, 1, &w, &h, &error));
	g_assert_cmpfloat_with_epsilon(w, w0 * 2.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(h, h0 * 0.5f, 1e-5f);
	/* other records are untouched */
	g_assert_true(lf_assets_get_billboard_size(fresh, 504, 2, &w, &h, &error));
	g_assert_cmpfloat_with_epsilon(w, w0, 1e-5f);

	/* a broken sidecar warns and leaves the size alone */
	lf_vfs_remove_packs(f->vfs);
	{
		g_autofree gchar *path = put_file(f->pack_b, "Textures/504_1-0.xml", bad, strlen(bad));
	}
	lf_vfs_add_pack(f->vfs, f->pack_b, "pack-b");
	g_clear_object(&fresh);
	fresh = lf_assets_new(f->vfs, NULL);
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*504_1-0.xml*is ignored*");
	g_assert_true(lf_assets_get_billboard_size(fresh, 504, 1, &w, &h, &error));
	g_test_assert_expected_messages();
	g_assert_cmpfloat_with_epsilon(w, w0, 1e-5f);
	g_assert_cmpfloat_with_epsilon(h, h0, 1e-5f);
	/* read once: no second warning */
	g_assert_true(lf_assets_get_billboard_size(fresh, 504, 1, &w, &h, &error));
}

/* ---------------------------------------------------------------- */
/* world textures                                                     */
/* ---------------------------------------------------------------- */

static void
test_textures(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GrlImage) original = NULL;
	g_autoptr(GrlImage) replaced = NULL;
	g_autoptr(GrlImage) mask = NULL;
	g_autoptr(GrlImage) emission = NULL;
	guint w;
	guint h;

	(void)data;

	/* the original: 8x4 */
	original = lf_assets_load_texture_image(f->assets, 210, 1, 0, FALSE, &error);
	g_assert_no_error(error);
	g_assert_cmpint(grl_image_get_width(original), ==, 8);

	/* a 32x16 pack texture replaces it; UVs keep the original size */
	put_png(f->pack_a, "Textures/210_1-0.png", 32, 16, 77);
	lf_vfs_add_pack(f->vfs, f->pack_a, "pack-a");
	replaced = lf_assets_load_texture_image(f->assets, 210, 1, 0, FALSE, &error);
	g_assert_no_error(error);
	g_assert_cmpint(grl_image_get_width(replaced), ==, 32);
	g_assert_cmpint(grl_image_get_height(replaced), ==, 16);
	g_assert_cmpuint(red_of(replaced), ==, 77);
	g_assert_true(lf_assets_get_texture_size(f->assets, 210, 1, &w, &h, &error));
	g_assert_cmpuint(w, ==, 8);
	g_assert_cmpuint(h, ==, 4);
	g_clear_object(&replaced);

	/* a frame without a replacement decodes as before */
	replaced = lf_assets_load_texture_image(f->assets, 210, 2, 0, FALSE, &error);
	g_assert_cmpint(grl_image_get_width(replaced), ==, 8);
	g_clear_object(&replaced);

	/* the _Emission map takes the window mask's place */
	mask = lf_assets_load_window_mask(f->assets, 210, 2, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpint(grl_image_get_width(mask), ==, 8);
	put_png(f->pack_a, "Textures/210_2-0_Emission.png", 16, 8, 200);
	lf_vfs_remove_packs(f->vfs);
	lf_vfs_add_pack(f->vfs, f->pack_a, "pack-a");
	emission = lf_assets_load_window_mask(f->assets, 210, 2, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpint(grl_image_get_width(emission), ==, 16);
	g_assert_cmpuint(red_of(emission), ==, 200);

	/* a broken PNG in a higher pack: one warning, then the original */
	{
		g_autofree gchar *path = put_file(f->pack_b, "Textures/210_1-0.png", "junk", 4);
	}
	lf_vfs_add_pack(f->vfs, f->pack_b, "pack-b");
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*210_1-0.png*not a readable image*");
	replaced = lf_assets_load_texture_image(f->assets, 210, 1, 0, FALSE, &error);
	g_test_assert_expected_messages();
	g_assert_no_error(error);
	g_assert_cmpint(grl_image_get_width(replaced), ==, 8);
	g_clear_object(&replaced);
	replaced = lf_assets_load_texture_image(f->assets, 210, 1, 0, FALSE, &error);
	g_assert_cmpint(grl_image_get_width(replaced), ==, 8);
}

/* ---------------------------------------------------------------- */
/* UI art: IMG, CIF, fonts; weapon metals                             */
/* ---------------------------------------------------------------- */

static void
test_ui_art(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiSkin) skin = NULL;
	LfUiSkinClassic *classic;
	GrlImage *image;
	guint w;
	guint h;

	(void)data;

	/* a UI pack: a double-size COMPASS.IMG, a CIF frame, a missing IMG,
	 * a wider font */
	put_png(f->pack_a, "Textures/Img/COMPASS.IMG.png", 18, 8, 40);
	put_png(f->pack_a, "Textures/CifRci/TEST.CIF_1-0.png", 12, 4, 50);
	put_png(f->pack_a, "Textures/Img/EXTRA.IMG.png", 5, 6, 60);
	{
		g_autoptr(GBytes) fnt = build_fnt(9);

		put_bytes(f->pack_a, "Fonts/FONT0003.FNT", fnt);
	}
	lf_vfs_add_pack(f->vfs, f->pack_a, "pack-a");

	skin = lf_ui_skin_new(LF_UI_SKIN_KIND_CLASSIC, &error);
	g_assert_no_error(error);
	classic = LF_UI_SKIN_CLASSIC(skin);
	g_assert_true(lf_ui_skin_load(skin, f->assets, &error));
	g_assert_no_error(error);

	/* the font: the pack's cells */
	g_assert_cmpuint(lf_fnt_file_get_fixed_width(lf_ui_skin_classic_get_font(classic, "FONT0003.FNT")),
	                 ==, 9);

	/* the IMG: replaced pixels, the original's layout size */
	image = lf_ui_skin_classic_load_image(classic, "classic:COMPASS.IMG", &error);
	g_assert_no_error(error);
	g_assert_cmpint(grl_image_get_width(image), ==, 18);
	g_assert_cmpuint(red_of(image), ==, 40);
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "classic:COMPASS.IMG", &w, &h, &error));
	g_assert_cmpuint(w, ==, 9);
	g_assert_cmpuint(h, ==, 4);
	/* rectangles stay in the original's pixels */
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "classic:COMPASS.IMG#2,1,6,3", &w, &h,
	                                                &error));
	g_assert_cmpuint(w, ==, 6);
	g_assert_false(lf_ui_skin_classic_get_image_size(classic, "classic:COMPASS.IMG#10,0,4,4", &w, &h,
	                                                 &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a CIF record: replaced; the other record decodes */
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "cif:TEST.CIF/1/0", &w, &h, &error));
	g_assert_cmpuint(w, ==, 3);
	g_assert_cmpuint(h, ==, 1);
	image = lf_ui_skin_classic_load_image(classic, "cif:TEST.CIF/1/0", &error);
	g_assert_cmpint(grl_image_get_width(image), ==, 12);
	image = lf_ui_skin_classic_load_image(classic, "cif:TEST.CIF/0/0", &error);
	g_assert_cmpint(grl_image_get_width(image), ==, 2);

	/* an IMG ARENA2 lacks: the replacement's own size */
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "classic:EXTRA.IMG", &w, &h, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(w, ==, 5);
	g_assert_cmpuint(h, ==, 6);
	g_assert_null(lf_ui_skin_classic_load_image(classic, "classic:NOPE.IMG", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* weapon metals: only the metal's own file */
	put_png(f->pack_a, "Textures/CifRci/WEAPON04.CIF_0-1_Iron.png", 3, 3, 90);
	lf_vfs_remove_packs(f->vfs);
	lf_vfs_add_pack(f->vfs, f->pack_a, "pack-a");
	{
		g_autoptr(GrlImage) iron = lf_assets_load_cif_replacement(f->assets, "WEAPON04.CIF", 0, 1, 0);
		g_autoptr(GrlImage) steel = lf_assets_load_cif_replacement(f->assets, "WEAPON04.CIF", 0, 1, 1);
		g_autoptr(GrlImage) plain = lf_assets_load_cif_replacement(f->assets, "WEAPON04.CIF", 0, 1, -1);

		g_assert_nonnull(iron);
		g_assert_cmpuint(red_of(iron), ==, 90);
		g_assert_null(steel);
		g_assert_null(plain);
	}
}

static void
test_ui_art_broken(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiSkin) skin = NULL;
	LfUiSkinClassic *classic;
	GrlImage *image;

	(void)data;

	/* a broken IMG replacement and a broken font: the originals */
	{
		g_autofree gchar *png = put_file(f->pack_a, "Textures/Img/COMPASS.IMG.png", "nope", 4);
		g_autofree gchar *fnt = put_file(f->pack_a, "Fonts/FONT0003.FNT", "xx", 2);
	}
	lf_vfs_add_pack(f->vfs, f->pack_a, "pack-a");
	skin = lf_ui_skin_new(LF_UI_SKIN_KIND_CLASSIC, &error);
	classic = LF_UI_SKIN_CLASSIC(skin);
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*FONT0003.FNT*not a usable font*");
	g_assert_true(lf_ui_skin_load(skin, f->assets, &error));
	g_test_assert_expected_messages();
	g_assert_no_error(error);
	g_assert_cmpuint(lf_fnt_file_get_fixed_width(lf_ui_skin_classic_get_font(classic, NULL)), ==, 6);

	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*COMPASS.IMG.png*not a readable image*");
	image = lf_ui_skin_classic_load_image(classic, "classic:COMPASS.IMG", &error);
	g_test_assert_expected_messages();
	g_assert_no_error(error);
	g_assert_cmpint(grl_image_get_width(image), ==, 9);
}

/* ---------------------------------------------------------------- */
/* sounds and Ogg Vorbis                                              */
/* ---------------------------------------------------------------- */

/* the rate, channels and bits of a WAV image */
static void
wav_format(
	GBytes  *wav,
	guint32 *rate,
	guint   *channels,
	guint   *bits
){
	const guint8 *p;

	p = (const guint8 *)g_bytes_get_data(wav, NULL);
	g_assert_cmpmem(p, 4, "RIFF", 4);
	*channels = (guint)(p[22] | p[23] << 8);
	*rate = (guint32)p[24] | (guint32)p[25] << 8 | (guint32)p[26] << 16;
	*bits = (guint)(p[34] | p[35] << 8);
}

static void
test_ogg_probe(void)
{
	g_autoptr(GBytes) ogg = NULL;
	g_autoptr(GBytes) wav = NULL;
	g_autoptr(GError) error = NULL;
	guint rate;
	guint channels;
	guint bits;
	guint32 wav_rate;
	gdouble duration;
	gsize size;

	ogg = tone_ogg();
	g_assert_true(lf_ogg_vorbis_probe(ogg, &rate, &channels, &duration, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(rate, ==, 11025);
	g_assert_cmpuint(channels, ==, 1);
	g_assert_cmpfloat(fabs(duration - 0.5), <, 0.02);

	/* decoded to 16-bit PCM at the file's rate */
	wav = lf_ogg_vorbis_to_wav(ogg, &error);
	g_assert_no_error(error);
	g_assert_nonnull(wav);
	wav_format(wav, &wav_rate, &channels, &bits);
	g_assert_cmpuint(wav_rate, ==, 11025);
	g_assert_cmpuint(channels, ==, 1);
	g_assert_cmpuint(bits, ==, 16);
	g_assert_cmpfloat(fabs(lf_sound_wav_get_duration(wav) - 0.5), <, 0.03);

	/* not Ogg, truncated, not Vorbis, empty */
	{
		g_autoptr(GBytes) junk = g_bytes_new_static("RIFF0000WAVE", 12);
		g_autoptr(GBytes) empty = g_bytes_new_static("", 0);
		g_autoptr(GBytes) cut = NULL;
		g_autoptr(GBytes) other = NULL;
		guint8 *copy;

		g_assert_false(lf_ogg_vorbis_probe(junk, NULL, NULL, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_false(lf_ogg_vorbis_probe(empty, NULL, NULL, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);

		cut = g_bytes_new_from_bytes(ogg, 0, g_bytes_get_size(ogg) - 7);
		g_assert_false(lf_ogg_vorbis_probe(cut, NULL, NULL, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_null(lf_ogg_vorbis_to_wav(cut, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);

		/* the first packet's "vorbis" spoiled */
		{
			gconstpointer bytes = g_bytes_get_data(ogg, &size);

			copy = (guint8 *)g_memdup2(bytes, size);
		}
		copy[28 + copy[26] + 1] = 'X';
		other = g_bytes_new_take(copy, size);
		g_assert_false(lf_ogg_vorbis_probe(other, NULL, NULL, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
}

static void
test_sounds(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSoundLibrary) library = NULL;
	g_autoptr(GBytes) wav = NULL;
	g_autoptr(GBytes) ogg = NULL;
	guint32 rate;
	guint channels;
	guint bits;

	(void)data;
	library = lf_sound_library_new(f->vfs, &error);
	g_assert_no_error(error);

	/* the originals: 11025 Hz, 8-bit */
	wav = lf_sound_library_get_wav(library, 0, &error);
	g_assert_no_error(error);
	wav_format(wav, &rate, &channels, &bits);
	g_assert_cmpuint(rate, ==, 11025);
	g_assert_cmpuint(bits, ==, 8);
	g_clear_pointer(&wav, g_bytes_unref);
	g_assert_false(lf_sound_library_has_override(library, 0));

	/* a mod's older sound/0.wav, then the pack's DFU names: a .wav for
	 * SpookyHigh (0), an .ogg for SpookyMid (1) */
	{
		g_autoptr(GBytes) mod_wav = build_wav(8000, 40);
		g_autoptr(GBytes) pack_wav = build_wav(22050, 80);

		put_bytes(f->mod, "sound/0.wav", mod_wav);
		put_bytes(f->pack_a, "Sound/SpookyHigh.wav", pack_wav);
	}
	ogg = tone_ogg();
	put_bytes(f->pack_a, "Sound/SpookyMid.ogg", ogg);
	lf_vfs_add_overlay(f->vfs, f->mod, "art-mod");
	lf_sound_library_clear_cache(library);
	wav = lf_sound_library_get_wav(library, 0, &error);
	wav_format(wav, &rate, &channels, &bits);
	g_assert_cmpuint(rate, ==, 8000);
	g_clear_pointer(&wav, g_bytes_unref);

	lf_vfs_add_pack(f->vfs, f->pack_a, "pack-a");
	lf_sound_library_clear_cache(library);
	g_assert_true(lf_sound_library_has_override(library, 0));
	g_assert_true(lf_sound_library_has_override(library, 1));
	wav = lf_sound_library_get_wav(library, 0, &error);
	wav_format(wav, &rate, &channels, &bits);
	g_assert_cmpuint(rate, ==, 22050);
	g_clear_pointer(&wav, g_bytes_unref);
	wav = lf_sound_library_get_wav(library, 1, &error);
	g_assert_no_error(error);
	wav_format(wav, &rate, &channels, &bits);
	g_assert_cmpuint(rate, ==, 11025);
	g_assert_cmpuint(bits, ==, 16);
	g_assert_cmpfloat(fabs(lf_sound_library_get_duration(library, 1) - 0.5), <, 0.03);
	g_clear_pointer(&wav, g_bytes_unref);

	/* broken replacements in a higher pack: warnings, the originals */
	{
		g_autofree gchar *a = put_file(f->pack_b, "Sound/SpookyHigh.wav", "RIFFjunk", 8);
		g_autofree gchar *b = put_file(f->pack_b, "Sound/SpookyMid.ogg", "OggSjunk", 8);
	}
	lf_vfs_add_pack(f->vfs, f->pack_b, "pack-b");
	lf_sound_library_clear_cache(library);
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*SpookyHigh.wav*not a PCM WAV*");
	wav = lf_sound_library_get_wav(library, 0, &error);
	g_test_assert_expected_messages();
	wav_format(wav, &rate, &channels, &bits);
	g_assert_cmpuint(rate, ==, 11025);
	g_assert_cmpuint(bits, ==, 8);
	g_clear_pointer(&wav, g_bytes_unref);
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*SpookyMid.ogg*using the original*");
	wav = lf_sound_library_get_wav(library, 1, &error);
	g_test_assert_expected_messages();
	g_assert_no_error(error);
	wav_format(wav, &rate, &channels, &bits);
	g_assert_cmpuint(bits, ==, 8);
}

/* ---------------------------------------------------------------- */
/* songs                                                              */
/* ---------------------------------------------------------------- */

#ifdef LRG_AUDIO_HAS_MIDI_SYNTH

/* MIDI.BSA with "00.HMI" .. "02.HMI" and a usable SoundFont */
static LfConfig *
music_setup(
	Fixture  *f,
	gboolean  looped
){
	static const gchar * const names[] = { "00.HMI", "01.HMI", "02.HMI" };
	g_autoptr(GBytes) bsa = NULL;
	g_autoptr(GBytes) sf2 = NULL;
	g_autofree gchar *sf2_path = NULL;
	LfConfig *config;

	bsa = lf_tm4_midi_bsa_named(G_N_ELEMENTS(names), names, looped);
	put_bytes(f->arena2, "MIDI.BSA", bsa);
	sf2 = lf_tm4_sf2();
	sf2_path = put_file(f->root, "test.sf2", g_bytes_get_data(sf2, NULL), g_bytes_get_size(sf2));
	config = lf_config_new();
	g_object_set(config, "audio-soundfont", sf2_path, NULL);
	return config;
}

/* updates @player for @seconds at 60 frames a second */
static void
run_player(
	LfMusicPlayer *player,
	gdouble        seconds
){
	guint frames;
	guint i;

	frames = (guint)(seconds * 60.0);
	for (i = 0; i < frames; i++)
		lf_music_player_update(player, 1.0 / 60.0);
}

static void
test_songs(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfMusicPlayer) player = NULL;
	g_autoptr(GBytes) ogg = NULL;
	g_autoptr(GBytes) smf = NULL;
	g_autoptr(LfMidiBsa) bsa = NULL;
	g_autoptr(GBytes) bsa_bytes = NULL;

	(void)data;
	config = music_setup(f, FALSE);

	/* an .ogg for song 01, a .mid for song 02 (a converted MIDI.BSA song) */
	ogg = tone_ogg();
	put_bytes(f->pack_a, "Sound/song_01.ogg", ogg);
	bsa_bytes = lf_vfs_map_arena2(f->vfs, "MIDI.BSA", &error);
	bsa = lf_midi_bsa_new_from_bytes(bsa_bytes, &error);
	g_assert_no_error(error);
	smf = lf_midi_bsa_get_smf(bsa, 0, &error);
	g_assert_no_error(error);
	put_bytes(f->pack_a, "Sound/song_02.mid", smf);
	lf_vfs_add_pack(f->vfs, f->pack_a, "pack-a");

	player = lf_music_player_new_full(config, f->vfs, FALSE, &error);
	g_assert_no_error(error);
	g_assert_nonnull(player);

	/* MIDI.BSA's own song */
	g_assert_true(lf_music_player_play(player, "00.HMI", &error));
	g_assert_no_error(error);
	g_assert_null(lf_music_player_get_replacement(player));

	/* the .ogg: headless, timed by its length; the original plays once,
	 * so the replacement ends after half a second */
	g_assert_true(lf_music_player_play(player, "01.HMI", &error));
	g_assert_no_error(error);
	g_assert_true(g_str_has_suffix(lf_music_player_get_replacement(player), "song_01.ogg"));
	g_assert_cmpstr(lf_music_player_get_song(player), ==, "01.HMI");
	g_assert_true(lf_music_player_is_playing(player));
	run_player(player, 0.25);
	g_assert_cmpfloat(lf_music_player_get_position(player), >, 0.2);
	g_assert_true(lf_music_player_is_playing(player));
	run_player(player, 0.5);
	g_assert_false(lf_music_player_is_playing(player));

	/* the .mid through the synthesizer */
	g_assert_true(lf_music_player_play(player, "02.HMI", &error));
	g_assert_no_error(error);
	g_assert_true(g_str_has_suffix(lf_music_player_get_replacement(player), "song_02.mid"));
	g_assert_true(lf_music_player_is_playing(player));

	/* a replacement for a song MIDI.BSA lacks still plays (and loops) */
	put_bytes(f->pack_b, "Sound/song_dungeon5.ogg", ogg);
	lf_vfs_add_pack(f->vfs, f->pack_b, "pack-b");
	g_assert_true(lf_music_player_play(player, "DUNGEON5.HMI", &error));
	g_assert_no_error(error);
	run_player(player, 1.2);
	g_assert_true(lf_music_player_is_playing(player));
	g_assert_cmpfloat(lf_music_player_get_position(player), <, 0.5);

	/* stop clears the replacement */
	lf_music_player_stop(player);
	g_assert_null(lf_music_player_get_song(player));
	g_assert_null(lf_music_player_get_replacement(player));
	g_assert_false(lf_music_player_is_playing(player));
}

static void
test_songs_looped_and_broken(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfMusicPlayer) player = NULL;
	g_autoptr(GBytes) ogg = NULL;

	(void)data;
	config = music_setup(f, TRUE);
	ogg = tone_ogg();
	put_bytes(f->pack_a, "Sound/song_01.ogg", ogg);
	{
		g_autofree gchar *bad_ogg = put_file(f->pack_a, "Sound/song_00.ogg", "OggS", 4);
		g_autofree gchar *bad_mid = put_file(f->pack_a, "Sound/song_02.mid", "MThd", 4);
	}
	lf_vfs_add_pack(f->vfs, f->pack_a, "pack-a");
	player = lf_music_player_new_full(config, f->vfs, FALSE, &error);
	g_assert_no_error(error);

	/* the original loops, so its replacement does */
	g_assert_true(lf_music_player_play(player, "01.HMI", &error));
	run_player(player, 1.3);
	g_assert_true(lf_music_player_is_playing(player));
	g_assert_cmpfloat(lf_music_player_get_position(player), <, 0.5);

	/* broken replacements: a warning, then MIDI.BSA's song */
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*song_00.ogg*playing the original*");
	g_assert_true(lf_music_player_play(player, "00.HMI", &error));
	g_test_assert_expected_messages();
	g_assert_no_error(error);
	g_assert_null(lf_music_player_get_replacement(player));
	g_assert_true(lf_music_player_is_playing(player));

	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*song_02.mid*playing the original*");
	g_assert_true(lf_music_player_play(player, "02.HMI", &error));
	g_test_assert_expected_messages();
	g_assert_null(lf_music_player_get_replacement(player));
}

#endif /* LRG_AUDIO_HAS_MIDI_SYNTH */

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/dfu-loose/names", test_names);
	g_test_add_func("/dfu-loose/billboard-xml", test_billboard_xml);
	g_test_add_func("/dfu-loose/ogg-probe", test_ogg_probe);
	g_test_add("/dfu-loose/layers", Fixture, NULL, fixture_setup, test_layers, fixture_teardown);
	g_test_add("/dfu-loose/billboard-scale", Fixture, NULL, fixture_setup, test_billboard_scale,
	           fixture_teardown);
	g_test_add("/dfu-loose/textures", Fixture, NULL, fixture_setup, test_textures, fixture_teardown);
	g_test_add("/dfu-loose/ui-art", Fixture, NULL, fixture_setup, test_ui_art, fixture_teardown);
	g_test_add("/dfu-loose/ui-art-broken", Fixture, NULL, fixture_setup, test_ui_art_broken,
	           fixture_teardown);
	g_test_add("/dfu-loose/sounds", Fixture, NULL, fixture_setup, test_sounds, fixture_teardown);
#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	g_test_add("/dfu-loose/songs", Fixture, NULL, fixture_setup, test_songs, fixture_teardown);
	g_test_add("/dfu-loose/songs-looped-and-broken", Fixture, NULL, fixture_setup,
	           test_songs_looped_and_broken, fixture_teardown);
#endif
	return g_test_run();
}

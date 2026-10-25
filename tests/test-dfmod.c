/*
 * test-dfmod.c - the UnityFS / .dfmod reader, its VFS source and library
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every bundle is synthetic (tests/fixtures/lf-test-dfmod.c) and every
 * directory lives in the isolated test home (G_TEST_OPTION_ISOLATE_DIRS),
 * so the cache ($XDG_CACHE_HOME/librefall/dfmod) is per test too.
 */

#include <librefall.h>
#include <libregnum.h>
#include "formats/lf-unity-private.h"

#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-dfmod.h"

/* ------------------------------------------------------------------ */
/* helpers                                                            */
/* ------------------------------------------------------------------ */

static gchar *
temp_dir(const gchar *name)
{
	gchar *dir;

	dir = g_build_filename(g_get_user_data_dir(), "dfmod-tests", name, NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0755), ==, 0);
	return dir;
}

/* the asset with m_Name @name, asserted present */
static LfDfmodAsset *
asset(LfDfmod *mod, const gchar *name)
{
	LfDfmodAsset *a;

	a = lf_dfmod_find_asset_by_name(mod, name);
	g_assert_nonnull(a);
	return a;
}

/* the standard mod's contents, whatever the container options */
static void
check_standard(LfDfmod *mod)
{
	g_autoptr(GBytes) rgba = NULL;
	g_autoptr(GBytes) dxt = NULL;
	g_autoptr(GBytes) wav = NULL;
	g_autoptr(GBytes) json = NULL;
	g_autoptr(GError) error = NULL;
	const gchar * const *deps;
	const guint8 *p;
	LfDfmodAsset *a;
	gsize n;
	guint w;
	guint h;

	/* the manifest */
	g_assert_true(lf_dfmod_has_manifest(mod));
	g_assert_cmpstr(lf_dfmod_get_title(mod), ==, "Test Mod");
	g_assert_cmpstr(lf_dfmod_get_version(mod), ==, "1.2");
	g_assert_cmpstr(lf_dfmod_get_author(mod), ==, "librefall tests");
	g_assert_cmpstr(lf_dfmod_get_dfu_version(mod), ==, "0.10.25");
	g_assert_cmpstr(lf_dfmod_get_guid(mod), ==, "00000000-1111-2222-3333-444444444444");
	g_assert_cmpstr(lf_dfmod_get_description(mod), ==, "A synthetic bundle");
	deps = lf_dfmod_get_dependencies(mod);
	g_assert_cmpstr(deps[0], ==, "base-pack");
	g_assert_null(deps[1]);

	/* the catalogue: 9 assets, 5 exposed (2 textures, 2 texts, 1 sound) */
	g_assert_cmpuint(lf_dfmod_get_assets(mod)->len, ==, 9);
	g_assert_cmpuint(lf_dfmod_get_exposed_count(mod), ==, 5);
	a = asset(mod, "testmod.dfmod");
	g_assert_cmpint(lf_dfmod_asset_get_kind(a), ==, LF_DFMOD_ASSET_MANIFEST);
	g_assert_null(lf_dfmod_asset_get_vfs_path(a));

	/* inline RGBA32: rows flip, so the first row is the green one */
	a = asset(mod, "TEXTURE.210_3-0");
	g_assert_cmpint(lf_dfmod_asset_get_kind(a), ==, LF_DFMOD_ASSET_TEXTURE);
	g_assert_cmpint(lf_dfmod_asset_get_class_id(a), ==, 28);
	g_assert_cmpstr(lf_dfmod_asset_get_vfs_path(a), ==, "Textures/TEXTURE.210_3-0.png");
	g_assert_cmpstr(lf_dfmod_asset_get_detail(a), ==, "RGBA32 4x2");
	g_assert_cmpstr(lf_dfmod_asset_get_container(a), ==,
	                "assets/game/mods/testmod/textures/texture.210_3-0.png");
	g_assert_true(lf_dfmod_find_asset(mod, "textures/texture.210_3-0.PNG") == a);
	rgba = lf_dfmod_decode_texture(mod, a, &w, &h, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(w, ==, 4);
	g_assert_cmpuint(h, ==, 2);
	p = (const guint8 *)g_bytes_get_data(rgba, &n);
	g_assert_cmpuint(n, ==, 32);
	g_assert_cmpuint(p[0], ==, 0);
	g_assert_cmpuint(p[1], ==, 255);
	g_assert_cmpuint(p[3], ==, 128);
	g_assert_cmpuint(p[16], ==, 255);
	g_assert_cmpuint(p[17], ==, 0);
	g_assert_cmpuint(p[19], ==, 255);

	/* streamed DXT1 from the .resS node: left block blue, right white */
	a = asset(mod, "TEXTURE.302_1-0");
	g_assert_cmpstr(lf_dfmod_asset_get_detail(a), ==, "DXT1 8x4");
	dxt = lf_dfmod_decode_texture(mod, a, &w, &h, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(w, ==, 8);
	p = (const guint8 *)g_bytes_get_data(dxt, &n);
	g_assert_cmpuint(n, ==, 8 * 4 * 4);
	g_assert_cmpuint(p[0], ==, 0);
	g_assert_cmpuint(p[2], ==, 255);
	g_assert_cmpuint(p[3], ==, 255);
	g_assert_cmpuint(p[4 * 4 + 0], ==, 255);
	g_assert_cmpuint(p[4 * 4 + 1], ==, 255);
	g_assert_cmpuint(p[4 * 4 + 2], ==, 255);
	/* textures need decoding, not raw bytes */
	g_assert_null(lf_dfmod_load_bytes(mod, a, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);

	/* world data keeps its DFU directory; the CSV goes to Text/ */
	a = asset(mod, "location-1");
	g_assert_cmpint(lf_dfmod_asset_get_kind(a), ==, LF_DFMOD_ASSET_TEXT);
	g_assert_cmpstr(lf_dfmod_asset_get_vfs_path(a), ==, "WorldData/location-1.json");
	json = lf_dfmod_load_bytes(mod, a, &error);
	g_assert_no_error(error);
	p = (const guint8 *)g_bytes_get_data(json, &n);
	g_assert_true(n > 10 && memcmp(p, "{ \"Name\"", 8) == 0);
	a = asset(mod, "strings");
	g_assert_cmpstr(lf_dfmod_asset_get_vfs_path(a), ==, "Text/strings.csv");

	/* the PCM clip becomes a WAV file */
	a = asset(mod, "WATER");
	g_assert_cmpint(lf_dfmod_asset_get_kind(a), ==, LF_DFMOD_ASSET_AUDIO);
	g_assert_cmpstr(lf_dfmod_asset_get_vfs_path(a), ==, "Sound/WATER.wav");
	g_assert_cmpstr(lf_dfmod_asset_get_detail(a), ==, "pcm16 1 ch 22050 Hz");
	wav = lf_dfmod_load_bytes(mod, a, &error);
	g_assert_no_error(error);
	p = (const guint8 *)g_bytes_get_data(wav, &n);
	g_assert_cmpuint(n, ==, 44 + 128);
	g_assert_true(memcmp(p, "RIFF", 4) == 0 && memcmp(p + 8, "WAVE", 4) == 0);
	g_assert_cmpuint(p[22], ==, 1);                            /* channels */
	g_assert_cmpuint(p[24] | (p[25] << 8) | (p[26] << 16), ==, 22050);
	g_assert_cmpuint(p[44 + 2], ==, 100);                      /* second sample: 100 */

	/* Vorbis, scripts and meshes are listed with a reason */
	a = asset(mod, "MUSIC");
	g_assert_null(lf_dfmod_asset_get_vfs_path(a));
	g_assert_nonnull(strstr(lf_dfmod_asset_get_reason(a), "Vorbis"));
	a = asset(mod, "TestModLoader");
	g_assert_cmpint(lf_dfmod_asset_get_kind(a), ==, LF_DFMOD_ASSET_SCRIPT);
	g_assert_nonnull(lf_dfmod_asset_get_reason(a));
	/* a Mesh: read when a prefab draws it, never a file of its own */
	a = asset(mod, "Barrel");
	g_assert_cmpint(lf_dfmod_asset_get_kind(a), ==, LF_DFMOD_ASSET_MESH);
	g_assert_cmpstr(lf_dfmod_asset_get_detail(a), ==, "Mesh");
	g_assert_null(lf_dfmod_asset_get_vfs_path(a));
	g_assert_null(lf_dfmod_asset_get_reason(a));
}

static LfDfmod *
open_standard(const LfTestDfmodOptions *options)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfDfmod *mod;

	bytes = lf_test_dfmod_standard(options);
	mod = lf_dfmod_new_from_bytes(bytes, "testmod", &error);
	g_assert_no_error(error);
	g_assert_nonnull(mod);
	return mod;
}

/* ------------------------------------------------------------------ */
/* tests                                                              */
/* ------------------------------------------------------------------ */

/* the common string table matches Unity's published offsets */
static void
test_common_strings(void)
{
	g_assert_cmpint(lf_unity_common_string_offset("AABB"), ==, 0);
	g_assert_cmpint(lf_unity_common_string_offset("Array"), ==, 49);
	g_assert_cmpint(lf_unity_common_string_offset("int"), ==, 222);
	g_assert_cmpint(lf_unity_common_string_offset("m_Name"), ==, 427);
	g_assert_cmpint(lf_unity_common_string_offset("string"), ==, 840);
	g_assert_cmpint(lf_unity_common_string_offset("TypelessData"), ==, 894);
	g_assert_cmpint(lf_unity_common_string_offset("Hash128"), ==, 1161);
	g_assert_cmpstr(lf_unity_common_string(427), ==, "m_Name");
	g_assert_null(lf_unity_common_string(428));
	g_assert_null(lf_unity_common_string(99999));
}

/* the container of a stored bundle */
static void
test_bundle_stored(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfUnityBundle) bundle = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfDfmod) mod = NULL;
	gint ress;

	bytes = lf_test_dfmod_standard(NULL);
	bundle = lf_unity_bundle_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_unity_bundle_get_format_version(bundle), ==, 7);
	g_assert_cmpstr(lf_unity_bundle_get_unity_version(bundle), ==, "5.x.x");
	g_assert_cmpstr(lf_unity_bundle_get_unity_revision(bundle), ==, "2019.4.10f1");
	g_assert_cmpuint(lf_unity_bundle_get_block_count(bundle), ==, 1);
	g_assert_cmpstr(lf_unity_bundle_get_block_compression(bundle, 0), ==, "none");
	g_assert_cmpuint(lf_unity_bundle_get_node_count(bundle), ==, 3);
	g_assert_cmpuint(lf_unity_bundle_get_node_flags(bundle, 0), ==, LF_UNITY_NODE_SERIALIZED);
	ress = lf_unity_bundle_find_node(bundle,
		"archive:/CAB-0f1e2d3c4b5a69788796a5b4c3d2e1f0/CAB-0f1e2d3c4b5a69788796a5b4c3d2e1f0.resS");
	g_assert_cmpint(ress, ==, 1);
	g_assert_cmpint(lf_unity_bundle_find_node(bundle, "nope"), ==, -1);
	g_assert_null(lf_unity_bundle_read_node_range(bundle, 1, 8, 1000000, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	mod = open_standard(NULL);
	check_standard(mod);
}

/* every block codec, split blocks, info at the end, serialized versions */
static void
test_bundle_compressed(void)
{
	static const struct { guint comp; guint info; gboolean at_end; guint block; guint32 sf; } cases[] = {
		{ 2, 2, FALSE, 0, 21 },     /* LZ4, one block */
		{ 2, 0, FALSE, 64, 21 },    /* LZ4, many 64-byte blocks */
		{ 3, 3, TRUE, 100, 17 },    /* LZ4HC, info at the end, 2018-style file */
		{ 1, 1, FALSE, 0, 22 },     /* LZMA, 64-bit serialized offsets */
		{ 1, 2, TRUE, 300, 19 },    /* LZMA in blocks, LZ4 info */
		{ 0, 1, FALSE, 0, 20 }      /* stored, LZMA info */
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		LfTestDfmodOptions o;
		g_autoptr(LfDfmod) mod = NULL;

		if ((cases[i].comp == 1 || cases[i].info == 1) && !lf_unity_compression_available(1))
			continue;
		if ((cases[i].comp >= 2 || cases[i].info >= 2) && !lf_unity_compression_available(2))
			continue;
		memset(&o, 0, sizeof(o));
		o.compression = cases[i].comp;
		o.info_compression = cases[i].info;
		o.info_at_end = cases[i].at_end;
		o.block_size = cases[i].block;
		o.sf_version = cases[i].sf;
		mod = open_standard(&o);
		if (cases[i].block != 0)
			g_assert_cmpuint(lf_unity_bundle_get_block_count(lf_dfmod_get_bundle(mod)), >, 2);
		check_standard(mod);
	}
}

/* a bundle built without type trees still lists its named objects */
static void
test_no_type_trees(void)
{
	LfTestDfmodOptions o;
	g_autoptr(LfDfmod) mod = NULL;
	LfDfmodAsset *a;

	memset(&o, 0, sizeof(o));
	o.no_type_trees = TRUE;
	mod = open_standard(&o);
	g_assert_false(lf_dfmod_has_manifest(mod));
	g_assert_cmpstr(lf_dfmod_get_title(mod), ==, "testmod");
	g_assert_cmpuint(lf_dfmod_get_exposed_count(mod), ==, 0);
	a = asset(mod, "TEXTURE.210_3-0");
	g_assert_nonnull(strstr(lf_dfmod_asset_get_reason(a), "type trees"));
}

/* the VFS sees bundle assets as loose files, extracted once into the cache */
static void
test_vfs_source(void)
{
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GrlImage) image = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *texture = NULL;
	g_autofree gchar *again = NULL;
	g_autofree gchar *sound = NULL;
	g_autofree gchar *world = NULL;
	g_autofree gchar *loose = NULL;
	g_autofree gchar *loose_dir = NULL;
	g_autofree gchar *winner = NULL;
	g_autofree gchar *contents = NULL;
	g_autoptr(GrlColor) pixel = NULL;
	g_auto(GStrv) files = NULL;
	const gchar *owner;
	GStatBuf st1;
	GStatBuf st2;

	arena2 = temp_dir("ARENA2");
	vfs = lf_vfs_new(arena2);
	mod = open_standard(NULL);
	g_assert_true(g_str_has_prefix(lf_dfmod_get_cache_dir(mod), g_get_user_cache_dir()));
	lf_vfs_add_source(vfs, LF_VFS_SOURCE(mod), "dfmod:testmod");
	g_assert_cmpuint(lf_vfs_get_overlay_count(vfs), ==, 1);

	files = lf_vfs_source_list_files(LF_VFS_SOURCE(mod));
	g_assert_cmpuint(g_strv_length(files), ==, 5);
	g_assert_true(g_strv_contains((const gchar * const *)files, "Sound/WATER.wav"));

	/* any case resolves; the PNG decodes to the texture's pixels */
	owner = NULL;
	texture = lf_vfs_find_override(vfs, "textures/TEXTURE.210_3-0.png", &owner);
	g_assert_nonnull(texture);
	g_assert_cmpstr(owner, ==, "dfmod:testmod");
	g_assert_true(g_str_has_prefix(texture, lf_dfmod_get_cache_dir(mod)));
	image = grl_image_new_from_file(texture);
	g_assert_nonnull(image);
	g_assert_cmpint(grl_image_get_width(image), ==, 4);
	g_assert_cmpint(grl_image_get_height(image), ==, 2);
	pixel = grl_image_get_pixel(image, 0, 0);
	g_assert_cmpuint(pixel->g, ==, 255);
	g_assert_cmpuint(pixel->a, ==, 128);

	/* DXT1 8x4 comes back as blocks; RGBA 4x2 is not a multiple of 4 */
	{
		g_autoptr(GBytes) blocks = NULL;
		gint format;
		guint bw;
		guint bh;

		format = 0;
		bw = 0;
		bh = 0;
		blocks = lf_dfu_load_blocks(vfs, 302, 1, 0, LF_DFU_TEXTURE_MAP_ALBEDO,
		                            &format, &bw, &bh);
		g_assert_nonnull(blocks);
		g_assert_cmpuint(g_bytes_get_size(blocks), ==, 16);
		g_assert_cmpint(format, ==, LF_VFS_BLOCKS_DXT1);
		g_assert_cmpuint(bw, ==, 8);
		g_assert_cmpuint(bh, ==, 4);
		g_assert_null(lf_dfu_load_blocks(vfs, 210, 3, 0, LF_DFU_TEXTURE_MAP_ALBEDO,
		                                 &format, &bw, &bh));
	}

	/* a second lookup reuses the cached file */
	g_assert_cmpint(g_stat(texture, &st1), ==, 0);
	again = lf_vfs_find_override(vfs, "Textures/TEXTURE.210_3-0.png", NULL);
	g_assert_cmpstr(again, ==, texture);
	g_assert_cmpint(g_stat(again, &st2), ==, 0);
	g_assert_cmpint((gint64)st1.st_mtime, ==, (gint64)st2.st_mtime);

	sound = lf_vfs_find_override(vfs, "Sound/WATER.wav", NULL);
	g_assert_nonnull(sound);
	world = lf_vfs_find_override(vfs, "WorldData/location-1.json", NULL);
	g_assert_true(g_file_get_contents(world, &contents, NULL, NULL));
	g_assert_nonnull(strstr(contents, "Test Location"));
	g_assert_null(lf_vfs_find_override(vfs, "Sound/MUSIC.ogg", NULL));
	g_assert_null(lf_vfs_find_override(vfs, "Textures/TEXTURE.999_0-0.png", NULL));

	/* a directory overlay added later wins, as for any overlay */
	loose_dir = temp_dir("loose");
	loose = g_build_filename(loose_dir, "Sound", NULL);
	g_assert_cmpint(g_mkdir_with_parents(loose, 0755), ==, 0);
	g_free(loose);
	loose = g_build_filename(loose_dir, "Sound", "WATER.wav", NULL);
	g_assert_true(g_file_set_contents(loose, "loose", -1, NULL));
	{
		g_autofree gchar *tex_dir = NULL;
		g_autofree gchar *tex_file = NULL;

		tex_dir = g_build_filename(loose_dir, "Textures", NULL);
		g_assert_cmpint(g_mkdir_with_parents(tex_dir, 0755), ==, 0);
		tex_file = g_build_filename(tex_dir, "TEXTURE.302_1-0.png", NULL);
		g_assert_true(g_file_set_contents(tex_file, "not-a-texture", -1, NULL));
	}
	lf_vfs_add_overlay(vfs, loose_dir, "loose-pack");
	winner = lf_vfs_find_override(vfs, "Sound/WATER.wav", &owner);
	g_assert_cmpstr(owner, ==, "loose-pack");
	/* a loose file wins, so the bundle's blocks are not returned */
	{
		gint format;
		guint bw;
		guint bh;

		format = 0;
		bw = 0;
		bh = 0;
		g_assert_null(lf_dfu_load_blocks(vfs, 302, 1, 0, LF_DFU_TEXTURE_MAP_ALBEDO,
		                                 &format, &bw, &bh));
	}

	/* unmounting by owner */
	g_assert_cmpuint(lf_vfs_remove_overlays(vfs, "dfmod:testmod"), ==, 1);
	g_assert_null(lf_vfs_find_override(vfs, "WorldData/location-1.json", NULL));
}

/* extraction to arbitrary files (lf-dump dfmod --out) */
static void
test_extract(void)
{
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *png = NULL;
	g_autofree gchar *wav = NULL;
	g_autofree gchar *ogg = NULL;
	g_autoptr(GrlImage) image = NULL;
	gchar *data;
	gsize n;

	mod = open_standard(NULL);
	dir = temp_dir("extract");
	png = g_build_filename(dir, "deep", "TEXTURE.302_1-0.png", NULL);
	g_assert_true(lf_dfmod_extract(mod, asset(mod, "TEXTURE.302_1-0"), png, &error));
	g_assert_no_error(error);
	image = grl_image_new_from_file(png);
	g_assert_nonnull(image);
	g_assert_cmpint(grl_image_get_width(image), ==, 8);

	wav = g_build_filename(dir, "WATER.wav", NULL);
	g_assert_true(lf_dfmod_extract(mod, asset(mod, "WATER"), wav, &error));
	g_assert_true(g_file_get_contents(wav, &data, &n, NULL));
	g_assert_cmpuint(n, ==, 44 + 128);
	g_free(data);

	/* the Vorbis clip cannot be rebuilt: the fixture's bank has no
	 * VORBISDATA chunk naming a setup header (gaps G8) */
	ogg = g_build_filename(dir, "MUSIC.ogg", NULL);
	g_assert_false(lf_dfmod_extract(mod, asset(mod, "MUSIC"), ogg, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_false(g_file_test(ogg, G_FILE_TEST_EXISTS));
}

/* every pixel format the reader decodes */
/*
 * bc7_solid:
 * A BC7 mode 6 block (one subset, 7-bit colour and alpha, one p-bit per
 * endpoint, 4-bit indices) whose two endpoints are both (r, g, b, a)
 * with p-bit 0, so every pixel decodes to (2r, 2g, 2b, 2a).  Bits are
 * written least significant first: the mode (six 0 bits then a 1), the
 * endpoint fields R0 R1 G0 G1 B0 B1 A0 A1 (7 bits each), the two p-bits
 * and 63 index bits, all 0.
 */
static void
bc7_put(
	guint8 *block,
	guint  *pos,
	guint   value,
	guint   count
){
	guint i;

	for (i = 0; i < count; i++) {
		if ((value >> i) & 1)
			block[(*pos + i) / 8] |= (guint8)(1u << ((*pos + i) % 8));
	}
	*pos += count;
}

static void
bc7_solid(
	guint8 *block,
	guint   r,
	guint   g,
	guint   b,
	guint   a
){
	guint pos;

	memset(block, 0, 16);
	pos = 0;
	bc7_put(block, &pos, 1u << 6, 7);
	bc7_put(block, &pos, r, 7);
	bc7_put(block, &pos, r, 7);
	bc7_put(block, &pos, g, 7);
	bc7_put(block, &pos, g, 7);
	bc7_put(block, &pos, b, 7);
	bc7_put(block, &pos, b, 7);
	bc7_put(block, &pos, a, 7);
	bc7_put(block, &pos, a, 7);
}

static void
test_texture_formats(void)
{
	static const guint8 argb[] = { 10, 20, 30, 40 };
	static const guint8 bgra[] = { 30, 20, 10, 40 };
	static const guint8 rgb[] = { 20, 30, 40 };
	static const guint8 alpha[] = { 77 };
	static const guint8 r565[] = { 0x00, 0xf8 };          /* pure red */
	static const guint8 argb4444[] = { 0x21, 0xf3 };      /* B=1 G=2 R=3 A=f */
	static const guint8 rgba4444[] = { 0x4f, 0x12 };      /* A=f B=4 G=2 R=1 */
	guint8 dxt5[16];
	g_autoptr(GError) error = NULL;
	GBytes *out;
	const guint8 *p;

#define DECODE(fmt, data) \
	out = lf_unity_texture_decode(fmt, 1, 1, data, sizeof(data), &error); \
	g_assert_no_error(error); \
	p = (const guint8 *)g_bytes_get_data(out, NULL)

	DECODE(LF_UNITY_TEX_ARGB32, argb);
	g_assert_true(p[0] == 20 && p[1] == 30 && p[2] == 40 && p[3] == 10);
	g_bytes_unref(out);
	DECODE(LF_UNITY_TEX_BGRA32, bgra);
	g_assert_true(p[0] == 10 && p[1] == 20 && p[2] == 30 && p[3] == 40);
	g_bytes_unref(out);
	DECODE(LF_UNITY_TEX_RGB24, rgb);
	g_assert_true(p[0] == 20 && p[1] == 30 && p[2] == 40 && p[3] == 255);
	g_bytes_unref(out);
	DECODE(LF_UNITY_TEX_ALPHA8, alpha);
	g_assert_true(p[0] == 255 && p[3] == 77);
	g_bytes_unref(out);
	DECODE(LF_UNITY_TEX_RGB565, r565);
	g_assert_true(p[0] == 255 && p[1] == 0 && p[2] == 0);
	g_bytes_unref(out);
	DECODE(LF_UNITY_TEX_ARGB4444, argb4444);
	g_assert_true(p[0] == 0x33 && p[1] == 0x22 && p[2] == 0x11 && p[3] == 0xff);
	g_bytes_unref(out);
	DECODE(LF_UNITY_TEX_RGBA4444, rgba4444);
	g_assert_true(p[0] == 0x11 && p[1] == 0x22 && p[2] == 0x44 && p[3] == 0xff);
	g_bytes_unref(out);
#undef DECODE

	/* DXT5: alpha endpoints 255 / 0 with index 1 (= a1 = 0) for every pixel */
	memset(dxt5, 0, sizeof(dxt5));
	dxt5[0] = 255;
	dxt5[1] = 0;
	dxt5[2] = 0x49; dxt5[3] = 0x92; dxt5[4] = 0x24;   /* 3-bit 1s: 001 001 ... */
	dxt5[5] = 0x49; dxt5[6] = 0x92; dxt5[7] = 0x24;
	dxt5[8] = 0xff; dxt5[9] = 0xff;                    /* white */
	out = lf_unity_texture_decode(LF_UNITY_TEX_DXT5, 4, 4, dxt5, sizeof(dxt5), &error);
	g_assert_no_error(error);
	p = (const guint8 *)g_bytes_get_data(out, NULL);
	g_assert_true(p[0] == 255 && p[3] == 0 && p[15 * 4 + 3] == 0);
	g_bytes_unref(out);

	/* BC7 (format 25) at 5x3: two solid blocks side by side, red then
	 * blue, decoded by libregnum; the overhang is clipped to one column
	 * and three rows, and a level one byte short is refused */
	{
		guint8 bc7[32];

		bc7_solid(bc7, 127, 0, 0, 127);
		bc7_solid(bc7 + 16, 0, 0, 64, 32);
		g_assert_cmpuint(lf_unity_texture_level_size(LF_UNITY_TEX_BC7, 5, 3), ==, 32);
		g_assert_cmpuint(lf_unity_texture_level_size(LF_UNITY_TEX_BC7, 8, 8), ==, 64);
		g_assert_cmpstr(lf_unity_texture_format_name(LF_UNITY_TEX_BC7), ==, "BC7");
		out = lf_unity_texture_decode(LF_UNITY_TEX_BC7, 5, 3, bc7, sizeof(bc7), &error);
		g_assert_no_error(error);
		g_assert_cmpuint(g_bytes_get_size(out), ==, 5 * 3 * 4);
		p = (const guint8 *)g_bytes_get_data(out, NULL);
		g_assert_true(p[0] == 254 && p[1] == 0 && p[2] == 0 && p[3] == 254);
		g_assert_true(p[4 * 4 + 0] == 0 && p[4 * 4 + 2] == 128 && p[4 * 4 + 3] == 64);
		g_assert_true(p[(2 * 5 + 4) * 4 + 2] == 128);
		g_bytes_unref(out);
		g_assert_null(lf_unity_texture_decode(LF_UNITY_TEX_BC7, 5, 3, bc7, 31, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}

	/* crunched and unknown formats; truncated pixels; silly sizes */
	g_assert_null(lf_unity_texture_decode(LF_UNITY_TEX_DXT5_CRUNCHED, 4, 4, dxt5, 16, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	g_assert_null(lf_unity_texture_decode(LF_UNITY_TEX_RGBA32, 4, 4, dxt5, 16, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_unity_texture_decode(LF_UNITY_TEX_RGBA32, 0, 4, dxt5, 16, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* FSB5 banks: PCM, MPEG, Vorbis and broken ones */
static void
test_fsb5(void)
{
	static const guint8 frames[64] = { 0xff, 0xfb };
	g_autoptr(GError) error = NULL;
	GBytes *bank;
	GBytes *out;
	const gchar *ext;
	guint32 codec;
	const guint8 *p;
	gsize n;

	bank = lf_test_fsb5(LF_FSB5_MPEG, 2, 8, frames, sizeof(frames));
	p = (const guint8 *)g_bytes_get_data(bank, &n);
	out = lf_fsb5_extract(p, n, &ext, &codec, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(ext, ==, "mp3");
	g_assert_cmpuint(codec, ==, LF_FSB5_MPEG);
	g_assert_cmpuint(g_bytes_get_size(out), ==, 64);
	g_bytes_unref(out);

	/* every truncation fails cleanly */
	for (; n > 0; n--) {
		out = lf_fsb5_extract(p, n - 1, NULL, NULL, &error);
		if (out != NULL) {
			g_bytes_unref(out);
		} else {
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&error);
		}
	}
	g_bytes_unref(bank);

	bank = lf_test_fsb5(LF_FSB5_VORBIS, 2, 8, frames, sizeof(frames));
	p = (const guint8 *)g_bytes_get_data(bank, &n);
	g_assert_null(lf_fsb5_extract(p, n, NULL, &codec, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);   /* no VORBISDATA chunk (G8) */
	g_assert_cmpuint(codec, ==, LF_FSB5_VORBIS);
	g_clear_error(&error);
	g_bytes_unref(bank);

	g_assert_null(lf_fsb5_extract((const guint8 *)"RIFF", 4, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* other containers and versions are refused with the right error */
static void
test_unsupported(void)
{
	g_autoptr(GBytes) web = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GByteArray) copy = NULL;
	LfTestDfmodOptions o;

	web = g_bytes_new_static("UnityWeb\0\0\0\0\3", 14);
	g_assert_null(lf_unity_bundle_new_from_bytes(web, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);

	/* UnityFS format 9 */
	bytes = lf_test_dfmod_standard(NULL);
	copy = g_byte_array_new();
	g_byte_array_append(copy, g_bytes_get_data(bytes, NULL), (guint)g_bytes_get_size(bytes));
	copy->data[11] = 9;
	{
		g_autoptr(GBytes) changed = g_bytes_new(copy->data, copy->len);

		g_assert_null(lf_unity_bundle_new_from_bytes(changed, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION);
		g_clear_error(&error);
	}

	/* serialized file version 13 */
	memset(&o, 0, sizeof(o));
	o.sf_version = 13;
	g_bytes_unref(bytes);
	bytes = lf_test_dfmod_standard(&o);
	g_assert_null(lf_dfmod_new_from_bytes(bytes, "old", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION);
}

/* every truncation and thousands of corruptions: errors, never crashes */
static void
test_malformed(void)
{
	static const struct { guint comp; gboolean at_end; } variants[] = {
		{ 0, FALSE }, { 2, TRUE }
	};
	guint v;

	for (v = 0; v < G_N_ELEMENTS(variants); v++) {
		LfTestDfmodOptions o;
		g_autoptr(GBytes) bytes = NULL;
		const guint8 *p;
		gsize n;
		gsize cut;
		guint round;

		if (variants[v].comp != 0 && !lf_unity_compression_available(variants[v].comp))
			continue;
		memset(&o, 0, sizeof(o));
		o.compression = variants[v].comp;
		o.info_compression = variants[v].comp;
		o.info_at_end = variants[v].at_end;
		o.block_size = 256;
		bytes = lf_test_dfmod_standard(&o);
		p = (const guint8 *)g_bytes_get_data(bytes, &n);

		for (cut = 0; cut < n; cut++) {
			g_autoptr(GBytes) part = g_bytes_new(p, cut);
			g_autoptr(GError) error = NULL;
			g_autoptr(LfDfmod) mod = NULL;

			mod = lf_dfmod_new_from_bytes(part, "cut", &error);
			if (mod == NULL)
				g_assert_nonnull(error);
		}

		for (round = 0; round < 1500; round++) {
			g_autoptr(GByteArray) copy = g_byte_array_new();
			g_autoptr(GBytes) changed = NULL;
			g_autoptr(GError) error = NULL;
			g_autoptr(LfDfmod) mod = NULL;
			guint k;

			g_byte_array_append(copy, p, (guint)n);
			for (k = 0; k < 1 + round % 4; k++)
				copy->data[g_test_rand_int_range(0, (gint32)n)] = (guint8)g_test_rand_int_range(0, 256);
			changed = g_bytes_new(copy->data, copy->len);
			mod = lf_dfmod_new_from_bytes(changed, "corrupt", &error);
			if (mod == NULL) {
				g_assert_nonnull(error);
				continue;
			}
			/* whatever opened must decode or fail cleanly */
			for (k = 0; k < lf_dfmod_get_assets(mod)->len; k++) {
				LfDfmodAsset *a;
				g_autoptr(GError) decode_error = NULL;
				GBytes *out;

				a = (LfDfmodAsset *)g_ptr_array_index(lf_dfmod_get_assets(mod), k);
				if (lf_dfmod_asset_get_vfs_path(a) == NULL)
					continue;
				if (lf_dfmod_asset_get_kind(a) == LF_DFMOD_ASSET_TEXTURE)
					out = lf_dfmod_decode_texture(mod, a, NULL, NULL, &decode_error);
				else
					out = lf_dfmod_load_bytes(mod, a, &decode_error);
				if (out != NULL)
					g_bytes_unref(out);
				else
					g_assert_nonnull(decode_error);
			}
		}
	}
}

/* discovery, disabling, broken bundles, the configuration and mounting */
static void
test_library(void)
{
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *good = NULL;
	g_autofree gchar *second = NULL;
	g_autofree gchar *broken = NULL;
	g_autofree gchar *off = NULL;
	g_autofree gchar *found = NULL;
	g_autofree gchar *missing = NULL;
	const gchar *disabled[] = { "OFFMOD", NULL };
	const gchar * const *skipped;
	const gchar *owner;

	dir = temp_dir("Mods");
	bytes = lf_test_dfmod_standard(NULL);
	good = g_build_filename(dir, "testmod.dfmod", NULL);
	second = g_build_filename(dir, "zz-second.DFMOD", NULL);
	broken = g_build_filename(dir, "broken.dfmod", NULL);
	off = g_build_filename(dir, "offmod.dfmod", NULL);
	g_assert_true(g_file_set_contents(good, g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), NULL));
	g_assert_true(g_file_set_contents(second, g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), NULL));
	g_assert_true(g_file_set_contents(off, g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), NULL));
	g_assert_true(g_file_set_contents(broken, "UnityFS\0garbage", 15, NULL));

	/* dfmod.mods-dir and dfmod.disabled through the configuration */
	config = lf_config_new();
	g_object_set(config, "dfmod-mods-dir", dir, "dfmod-disabled", disabled, NULL);
	library = lf_dfmod_library_new();
	g_assert_true(lf_dfmod_library_configure(library, config, &error));
	g_assert_no_error(error);
	g_assert_false(lf_dfmod_library_discover(library, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_dfmod_library_get_failures(library)->len, ==, 1);
	g_assert_cmpuint(lf_dfmod_library_get_mods(library)->len, ==, 2);
	g_assert_cmpstr(lf_dfmod_get_name((LfDfmod *)g_ptr_array_index(
		lf_dfmod_library_get_mods(library), 0)), ==, "testmod");
	g_assert_cmpstr(lf_dfmod_get_name((LfDfmod *)g_ptr_array_index(
		lf_dfmod_library_get_mods(library), 1)), ==, "zz-second");
	skipped = lf_dfmod_library_get_skipped(library);
	g_assert_cmpstr(skipped[0], ==, "offmod");
	g_assert_null(skipped[1]);

	/* mounting: the later bundle wins */
	vfs = lf_vfs_new(dir);
	g_assert_cmpuint(lf_dfmod_library_mount(library, vfs), ==, 2);
	g_free(lf_vfs_find_override(vfs, "Sound/WATER.wav", &owner));
	g_assert_cmpstr(owner, ==, "dfmod:zz-second");
	g_assert_cmpuint(lf_dfmod_library_unmount(library, vfs), ==, 2);
	g_assert_cmpuint(lf_vfs_get_overlay_count(vfs), ==, 0);

	/* a missing explicit directory is a failure */
	g_clear_object(&library);
	library = lf_dfmod_library_new();
	missing = g_build_filename(dir, "nowhere", NULL);
	lf_dfmod_library_add_directory(library, missing, TRUE);
	lf_dfmod_library_add_directory(library, missing, TRUE);
	g_assert_false(lf_dfmod_library_discover(library, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);

	/* dfmod.dfu-path: a broken one is an error, a real layout is found */
	g_object_set(config, "dfmod-mods-dir", NULL, "dfmod-dfu-path", dir, NULL);
	g_clear_object(&library);
	library = lf_dfmod_library_new();
	g_assert_false(lf_dfmod_library_configure(library, config, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	{
		g_autofree gchar *home = temp_dir("home");
		g_autofree gchar *mods = g_build_filename(home, "Games", "DaggerfallUnity",
		                                          "DaggerfallUnity_Data", "StreamingAssets",
		                                          "Mods", NULL);
		g_autofree gchar *root = g_build_filename(home, "Games", "DaggerfallUnity", NULL);
		g_autofree gchar *streaming = g_path_get_dirname(mods);
		g_auto(GStrv) dirs = NULL;

		g_assert_null(lf_dfmod_library_autodetect(home));
		g_assert_cmpint(g_mkdir_with_parents(mods, 0755), ==, 0);
		found = lf_dfmod_library_autodetect(home);
		g_assert_cmpstr(found, ==, mods);
		g_free(found);
		found = lf_dfmod_library_find_dfu_mods_dir(streaming);
		g_assert_cmpstr(found, ==, mods);
		g_free(found);
		found = lf_dfmod_library_find_dfu_mods_dir(mods);
		g_assert_cmpstr(found, ==, mods);

		g_object_set(config, "dfmod-dfu-path", root, NULL);
		g_clear_object(&library);
		library = lf_dfmod_library_new();
		g_assert_true(lf_dfmod_library_configure(library, config, &error));
		dirs = lf_dfmod_library_get_directories(library);
		g_assert_cmpstr(dirs[0], ==, mods);
		g_assert_true(lf_dfmod_library_discover(library, &error));
		g_assert_cmpuint(lf_dfmod_library_get_mods(library)->len, ==, 0);
	}
}

/* world-pack.dream on (the default) mounts DREAM.dfmod; off skips it */
static void
test_dream_switch(void)
{
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *dream = NULL;
	g_autofree gchar *other = NULL;
	const gchar * const *skipped;

	dir = temp_dir("Mods");
	bytes = lf_test_dfmod_standard(NULL);
	dream = g_build_filename(dir, "DREAM.dfmod", NULL);
	other = g_build_filename(dir, "other.dfmod", NULL);
	g_assert_true(g_file_set_contents(dream, g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), NULL));
	g_assert_true(g_file_set_contents(other, g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), NULL));

	config = lf_config_new();
	g_object_set(config, "dfmod-mods-dir", dir, "dfmod-autodetect", FALSE, NULL);
	library = lf_dfmod_library_new();
	g_assert_true(lf_dfmod_library_configure(library, config, &error));
	g_assert_no_error(error);
	g_assert_true(lf_dfmod_library_discover(library, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_dfmod_library_get_mods(library)->len, ==, 2);

	g_object_set(config, "world-pack-dream", FALSE, NULL);
	g_clear_object(&library);
	library = lf_dfmod_library_new();
	g_assert_true(lf_dfmod_library_configure(library, config, &error));
	g_assert_no_error(error);
	g_assert_true(lf_dfmod_library_discover(library, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_dfmod_library_get_mods(library)->len, ==, 1);
	g_assert_cmpstr(lf_dfmod_get_name((LfDfmod *)g_ptr_array_index(
	                lf_dfmod_library_get_mods(library), 0)), ==, "other");
	skipped = lf_dfmod_library_get_skipped(library);
	g_assert_cmpstr(skipped[0], ==, "DREAM");
	g_assert_null(skipped[1]);
}

/* gaps G8: a Texture2DArray named "302-TexArray" is exposed layer by
 * layer as TEXTURE.302's records, each decoding to its own layer; an
 * array of another name or format is listed with a reason */
static void
test_texture_array(void)
{
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) layer_pixels = NULL;
	g_autoptr(GError) error = NULL;
	LfTestDfmodAsset a[3];
	LfDfmodAsset *layer;
	guint8 pixels[3 * 2 * 2 * 4];
	const guint8 *p;
	guint w;
	guint h;
	guint i;

	/* three 2x2 RGBA layers whose red is 10, 20, 30 */
	for (i = 0; i < sizeof(pixels); i++)
		pixels[i] = (i % 4 == 0) ? (guint8)(10 * (1 + i / 16)) : 255;
	memset(a, 0, sizeof(a));
	a[0].kind = LF_TEST_DFMOD_TEXTURE_ARRAY;
	a[0].name = "302-TexArray";
	a[0].container = "assets/game/mods/testmod/textures/302-texarray.asset";
	a[0].format = 8;                        /* GraphicsFormat R8G8B8A8_UNorm */
	a[0].width = 2;
	a[0].height = 2;
	a[0].depth = 3;
	a[0].data = g_bytes_new_static(pixels, sizeof(pixels));
	a[1] = a[0];
	a[1].name = "Clouds";
	a[1].container = "assets/game/mods/testmod/textures/clouds.asset";
	a[2] = a[0];
	a[2].name = "303-TexArray";
	a[2].container = "assets/game/mods/testmod/textures/303-texarray.asset";
	a[2].format = 140;                      /* a format the decoder does not read */
	bytes = lf_test_dfmod_build(NULL, a, 3);
	mod = lf_dfmod_new_from_bytes(bytes, "arrays", &error);
	g_assert_no_error(error);
	g_assert_nonnull(mod);

	layer = asset(mod, "302_1-0");
	g_assert_cmpint(lf_dfmod_asset_get_kind(layer), ==, LF_DFMOD_ASSET_TEXTURE);
	g_assert_cmpstr(lf_dfmod_asset_get_vfs_path(layer), ==, "Textures/302_1-0.png");
	layer_pixels = lf_dfmod_decode_texture(mod, layer, &w, &h, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(w, ==, 2);
	g_assert_cmpuint(h, ==, 2);
	p = (const guint8 *)g_bytes_get_data(layer_pixels, NULL);
	g_assert_cmpuint(p[0], ==, 20);
	g_assert_nonnull(lf_dfmod_find_asset_by_name(mod, "302_0-0"));
	g_assert_nonnull(lf_dfmod_find_asset_by_name(mod, "302_2-0"));
	g_assert_null(lf_dfmod_find_asset_by_name(mod, "302_3-0"));
	g_assert_null(lf_dfmod_asset_get_vfs_path(asset(mod, "302-TexArray")));

	/* another name, another format: listed with the reason */
	g_assert_nonnull(strstr(lf_dfmod_asset_get_reason(asset(mod, "Clouds")), "nnn-TexArray"));
	g_assert_nonnull(strstr(lf_dfmod_asset_get_reason(asset(mod, "303-TexArray")), "format"));
	g_bytes_unref(a[0].data);
}

/* format 25: a streamed BC7 Texture2D (a city flat's record) and a
 * BC7 texture array (GraphicsFormat RGBA_BC7_UNorm) decode through
 * libregnum's BC7 decoder */
static void
test_texture_bc7(void)
{
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) flat = NULL;
	g_autoptr(GBytes) layer = NULL;
	g_autoptr(GError) error = NULL;
	LfTestDfmodAsset a[2];
	LfDfmodAsset *t;
	guint8 blocks[2 * 16];
	const guint8 *p;
	guint w;
	guint h;

	/* 4x8: the first stored block holds Unity's bottom rows (green), the
	 * second the top rows (half-transparent red) */
	bc7_solid(blocks, 0, 100, 0, 127);
	bc7_solid(blocks + 16, 127, 0, 0, 64);
	memset(a, 0, sizeof(a));
	a[0].kind = LF_TEST_DFMOD_TEXTURE;
	a[0].name = "1210_13-0";
	a[0].container = "assets/game/mods/testmod/flats/1210_13-0.png";
	a[0].format = 25;
	a[0].width = 4;
	a[0].height = 8;
	a[0].streamed = TRUE;
	a[0].data = g_bytes_new_static(blocks, sizeof(blocks));
	a[1].kind = LF_TEST_DFMOD_TEXTURE_ARRAY;
	a[1].name = "305-TexArray";
	a[1].container = "assets/game/mods/testmod/textures/305-texarray.asset";
	a[1].format = 109;                      /* GraphicsFormat RGBA_BC7_UNorm */
	a[1].width = 4;
	a[1].height = 4;
	a[1].depth = 2;
	a[1].data = g_bytes_new_static(blocks, sizeof(blocks));
	bytes = lf_test_dfmod_build(NULL, a, 2);
	mod = lf_dfmod_new_from_bytes(bytes, "bc7", &error);
	g_assert_no_error(error);
	g_assert_nonnull(mod);

	t = asset(mod, "1210_13-0");
	g_assert_cmpint(lf_dfmod_asset_get_kind(t), ==, LF_DFMOD_ASSET_TEXTURE);
	g_assert_cmpstr(lf_dfmod_asset_get_detail(t), ==, "BC7 4x8");
	g_assert_null(lf_dfmod_asset_get_reason(t));
	g_assert_cmpstr(lf_dfmod_asset_get_vfs_path(t), ==, "Textures/1210_13-0.png");
	flat = lf_dfmod_decode_texture(mod, t, &w, &h, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(w, ==, 4);
	g_assert_cmpuint(h, ==, 8);
	p = (const guint8 *)g_bytes_get_data(flat, NULL);
	g_assert_true(p[0] == 254 && p[1] == 0 && p[2] == 0 && p[3] == 128);
	p += 7 * 4 * 4;                         /* the last row */
	g_assert_true(p[0] == 0 && p[1] == 200 && p[2] == 0 && p[3] == 254);

	/* layer 1 of the array is the second block */
	t = asset(mod, "305_1-0");
	g_assert_cmpint(lf_dfmod_asset_get_kind(t), ==, LF_DFMOD_ASSET_TEXTURE);
	layer = lf_dfmod_decode_texture(mod, t, &w, &h, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(w, ==, 4);
	p = (const guint8 *)g_bytes_get_data(layer, NULL);
	g_assert_true(p[0] == 254 && p[3] == 128);
	g_bytes_unref(a[0].data);
	g_bytes_unref(a[1].data);
}

int
main(int argc, char **argv)
{
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/dfmod/common-strings", test_common_strings);
	g_test_add_func("/dfmod/bundle-stored", test_bundle_stored);
	g_test_add_func("/dfmod/bundle-compressed", test_bundle_compressed);
	g_test_add_func("/dfmod/no-type-trees", test_no_type_trees);
	g_test_add_func("/dfmod/vfs-source", test_vfs_source);
	g_test_add_func("/dfmod/extract", test_extract);
	g_test_add_func("/dfmod/texture-formats", test_texture_formats);
	g_test_add_func("/dfmod/fsb5", test_fsb5);
	g_test_add_func("/dfmod/unsupported", test_unsupported);
	g_test_add_func("/dfmod/malformed", test_malformed);
	g_test_add_func("/dfmod/library", test_library);
	g_test_add_func("/dfmod/dream-switch", test_dream_switch);
	g_test_add_func("/dfmod/texture-array", test_texture_array);
	g_test_add_func("/dfmod/texture-bc7", test_texture_bc7);

	return g_test_run();
}

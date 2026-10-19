/*
 * test-dfu-sidecars.c - Daggerfall Unity's dyed paper-doll items, their
 * rectangles, UI image sizes and sky replacements (gaps G8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a synthetic ARENA2 with a pack mounted on its VFS.  The XML
 * reader (children, grandchildren, attributes, the declaration and BOM,
 * broken documents), the DyeColors names, a dyed texture found by its
 * dye's name and not by another's, a paper-doll rectangle with and without
 * a scale and for a dyed item, an IMG size sidecar, the day sky's east and
 * west pictures (both or nothing), the night sky's four names in Daggerfall
 * Unity's order, and LfSky drawing a replaced day and night sky.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-ttf.h"
#include "formats/lf-fnt-ttf-private.h"
#include "replace/lf-dfu-sidecars-private.h"
#include "world/lf-sky-private.h"

typedef struct {
	gchar *root;
	gchar *arena2;
	gchar *pack;
	LfVfs *vfs;
} Fixture;

static void
put_text(
	const gchar *dir,
	const gchar *relative,
	const gchar *text
){
	g_autofree gchar *path = g_build_filename(dir, relative, NULL);
	g_autofree gchar *parent = g_path_get_dirname(path);

	g_assert_cmpint(g_mkdir_with_parents(parent, 0700), ==, 0);
	g_assert_true(g_file_set_contents(path, text, -1, NULL));
}

/* a solid @w x @h PNG whose red is @red */
static void
put_png(
	const gchar *dir,
	const gchar *relative,
	gint         w,
	gint         h,
	guint8       red
){
	g_autoptr(GrlImage) image = NULL;
	g_autofree gchar *path = g_build_filename(dir, relative, NULL);
	g_autofree gchar *parent = g_path_get_dirname(path);
	GrlColor color;

	color.r = red;
	color.g = 20;
	color.b = 30;
	color.a = 255;
	image = grl_image_new_color(w, h, &color);
	g_assert_cmpint(g_mkdir_with_parents(parent, 0700), ==, 0);
	g_assert_true(grl_image_export(image, path));
}

/* the pack again, so files written since are seen (a pack is indexed
 * when it is added) */
static void
remount(Fixture *f)
{
	lf_vfs_remove_packs(f->vfs);
	lf_vfs_add_pack(f->vfs, f->pack, "pack");
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	f->root = g_dir_make_tmp("lf-sidecars-XXXXXX", NULL);
	g_assert_nonnull(f->root);
	f->arena2 = lf_td_make_arena2(f->root);
	f->pack = g_build_filename(f->root, "replacements", "pack", NULL);
	g_assert_cmpint(g_mkdir_with_parents(f->pack, 0700), ==, 0);
	f->vfs = lf_vfs_new(f->arena2);
	lf_vfs_add_pack(f->vfs, f->pack, "pack");
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->vfs);
	lf_td_rm_rf(f->root);
	g_free(f->root);
	g_free(f->arena2);
	g_free(f->pack);
}

static void
test_xml(void)
{
	static const gchar doc[] =
		"\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
		"<info>\n"
		"  <width>320</width>\n"
		"  <rect scale=\"2\"><x>10</x><y> 4.5 </y></rect>\n"
		"  <customtext>notext</customtext>\n"
		"</info>\n";
	g_autoptr(GHashTable) xml = NULL;
	g_autoptr(GError) error = NULL;
	gfloat v;

	xml = lf_dfu_xml_read(doc, -1, &error);
	g_assert_no_error(error);
	g_assert_nonnull(xml);
	g_assert_true(lf_dfu_xml_float(xml, "width", &v));
	g_assert_cmpfloat(v, ==, 320.0f);
	g_assert_true(lf_dfu_xml_float(xml, "rect/y", &v));
	g_assert_cmpfloat(v, ==, 4.5f);
	g_assert_true(lf_dfu_xml_float(xml, "rect@scale", &v));
	g_assert_cmpfloat(v, ==, 2.0f);
	g_assert_cmpstr(g_hash_table_lookup(xml, "customtext"), ==, "notext");
	g_assert_false(lf_dfu_xml_float(xml, "customtext", &v));
	g_assert_false(lf_dfu_xml_float(xml, "height", &v));
	g_assert_null(lf_dfu_xml_read("<info><width>3</info>", -1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_dye_names(void)
{
	g_assert_cmpstr(lf_dfu_dye_name(0), ==, "Blue");
	g_assert_cmpstr(lf_dfu_dye_name(9), ==, "Green");
	g_assert_null(lf_dfu_dye_name(12));
	g_assert_cmpstr(lf_dfu_dye_name(15), ==, "Iron");
	g_assert_cmpstr(lf_dfu_dye_name(16), ==, "Steel");
	g_assert_null(lf_dfu_dye_name(18));          /* unchanged (and silver) */
	g_assert_cmpstr(lf_dfu_dye_name(19), ==, "Elven");
	g_assert_cmpstr(lf_dfu_dye_name(25), ==, "Daedric");
	g_assert_null(lf_dfu_dye_name(26));
	g_assert_null(lf_dfu_dye_name(-1));
}

static void
test_dyed(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *blue = NULL;
	g_autofree gchar *red = NULL;
	g_autofree gchar *none = NULL;
	const gchar *owner = NULL;

	(void)data;
	put_png(f->pack, "Textures/233_5-0_Blue.png", 4, 4, 200);
	remount(f);
	blue = lf_dfu_find_texture_dyed(f->vfs, 233, 5, 0, 0, &owner);
	g_assert_nonnull(blue);
	g_assert_cmpstr(owner, ==, "pack:pack");
	red = lf_dfu_find_texture_dyed(f->vfs, 233, 5, 0, 2, NULL);
	g_assert_null(red);
	none = lf_dfu_find_texture_dyed(f->vfs, 233, 5, 0, 18, NULL);
	g_assert_null(none);
}

static void
test_paperdoll_rect(
	Fixture       *f,
	gconstpointer  data
){
	gfloat rect[4];

	(void)data;
	/* none: unchanged */
	rect[0] = 1; rect[1] = 2; rect[2] = 3; rect[3] = 4;
	g_assert_false(lf_dfu_get_paperdoll_rect(f->vfs, 233, 5, 0, 18, rect));
	g_assert_cmpfloat(rect[0], ==, 1.0f);

	/* the plain item's: x and width, at scale 2 */
	put_text(f->pack, "Textures/233_5-0.xml",
	         "<info><rect scale=\"2\"><x>40</x><width>60</width></rect></info>");
	         remount(f);
	g_assert_true(lf_dfu_get_paperdoll_rect(f->vfs, 233, 5, 0, 18, rect));
	g_assert_cmpfloat(rect[0], ==, 20.0f);
	g_assert_cmpfloat(rect[1], ==, 2.0f);
	g_assert_cmpfloat(rect[2], ==, 30.0f);
	g_assert_cmpfloat(rect[3], ==, 4.0f);

	/* a dyed item reads its dye's sidecar only */
	rect[0] = 1; rect[1] = 2; rect[2] = 3; rect[3] = 4;
	g_assert_false(lf_dfu_get_paperdoll_rect(f->vfs, 233, 5, 0, 0, rect));
	put_text(f->pack, "Textures/233_5-0_Blue.xml", "<info><rect><y>7</y></rect></info>");
	remount(f);
	g_assert_true(lf_dfu_get_paperdoll_rect(f->vfs, 233, 5, 0, 0, rect));
	g_assert_cmpfloat(rect[1], ==, 7.0f);
	g_assert_cmpfloat(rect[0], ==, 1.0f);

	/* a broken one changes nothing */
	put_text(f->pack, "Textures/233_6-0.xml", "<info><rect><x>7</rect>");
	remount(f);
	rect[0] = 1;
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*233_6-0.xml*ignored*");
	g_assert_false(lf_dfu_get_paperdoll_rect(f->vfs, 233, 6, 0, 18, rect));
	g_test_assert_expected_messages();
	g_assert_cmpfloat(rect[0], ==, 1.0f);
}

static void
test_image_size(
	Fixture       *f,
	gconstpointer  data
){
	gint w = 0;
	gint h = 0;

	(void)data;
	g_assert_false(lf_dfu_get_image_size(f->vfs, "INVE00I0.IMG", &w, &h));
	put_text(f->pack, "Textures/Img/INVE00I0.IMG.xml",
	         "<?xml version=\"1.0\"?><info><width>320</width><height>200</height></info>");
	         remount(f);
	g_assert_true(lf_dfu_get_image_size(f->vfs, "INVE00I0.IMG", &w, &h));
	g_assert_cmpint(w, ==, 320);
	g_assert_cmpint(h, ==, 200);
	/* a size without its height is not one */
	put_text(f->pack, "Textures/Img/MAIN.IMG.xml", "<info><width>10</width></info>");
	remount(f);
	g_assert_false(lf_dfu_get_image_size(f->vfs, "MAIN.IMG", &w, &h));
}

static void
test_skies(
	Fixture       *f,
	gconstpointer  data
){
	gchar *east = NULL;
	gchar *west = NULL;

	(void)data;
	/* day: both halves or nothing */
	put_png(f->pack, "Textures/SKY03_0-12.DAT.png", 8, 4, 10);
	remount(f);
	g_assert_false(lf_dfu_find_day_sky(f->vfs, 3, 12, &east, &west));
	g_assert_null(east);
	put_png(f->pack, "Textures/SKY03_1-12.DAT.png", 8, 4, 20);
	remount(f);
	g_assert_true(lf_dfu_find_day_sky(f->vfs, 3, 12, &east, &west));
	g_assert_true(g_str_has_suffix(east, "SKY03_0-12.DAT.png"));
	g_assert_true(g_str_has_suffix(west, "SKY03_1-12.DAT.png"));
	g_clear_pointer(&east, g_free);
	g_clear_pointer(&west, g_free);
	g_assert_false(lf_dfu_find_day_sky(f->vfs, 3, 13, &east, &west));

	/* night: the east / west pair of the set, then a whole picture wins */
	g_assert_false(lf_dfu_find_night_sky(f->vfs, 1, 9, &east, &west));
	put_png(f->pack, "Textures/NITEFULL09I0-0.IMG.png", 8, 4, 30);
	remount(f);
	put_png(f->pack, "Textures/NITEFULL09I0-1.IMG.png", 8, 4, 40);
	remount(f);
	g_assert_true(lf_dfu_find_night_sky(f->vfs, 1, 9, &east, &west));
	g_assert_true(g_str_has_suffix(east, "NITEFULL09I0-0.IMG.png"));
	g_clear_pointer(&east, g_free);
	g_clear_pointer(&west, g_free);
	put_png(f->pack, "Textures/NITEFULL09I0.IMG.png", 8, 4, 50);
	remount(f);
	g_assert_true(lf_dfu_find_night_sky(f->vfs, 1, 9, &east, &west));
	g_assert_cmpstr(east, ==, west);
	g_assert_true(g_str_has_suffix(east, "NITEFULL09I0.IMG.png"));
	g_clear_pointer(&east, g_free);
	g_clear_pointer(&west, g_free);
	put_png(f->pack, "Textures/NITE01I0.IMG.png", 8, 4, 60);
	remount(f);
	g_assert_true(lf_dfu_find_night_sky(f->vfs, 1, 9, &east, &west));
	g_assert_true(g_str_has_suffix(east, "NITE01I0.IMG.png"));
	g_clear_pointer(&east, g_free);
	g_clear_pointer(&west, g_free);
}

/* LfSky draws the pack's pictures: a day frame's two halves (the morning:
 * west on the left), and a night set's whole picture on both */
static void
test_sky_draws_replacement(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfSky) sky = NULL;
	g_autoptr(GError) error = NULL;
	LfSkySelection selection;
	GBytes *half;
	guint w = 0;
	guint h = 0;

	(void)data;
	put_png(f->pack, "Textures/SKY05_0-3.DAT.png", 16, 8, 70);
	remount(f);
	put_png(f->pack, "Textures/SKY05_1-3.DAT.png", 16, 8, 80);
	remount(f);
	put_png(f->pack, "Textures/NITE02I0.IMG.png", 12, 6, 90);
	remount(f);
	sky = lf_sky_new(f->vfs);
	memset(&selection, 0, sizeof(selection));
	selection.sky_index = 5;
	selection.night_sky = 2;
	selection.frame = 3;
	g_assert_true(lf_sky_set_selection(sky, &selection, &error));
	g_assert_no_error(error);
	half = lf_sky_get_half(sky, 0, &w, &h);
	g_assert_cmpuint(w, ==, 16);
	g_assert_cmpuint(h, ==, 8);
	g_assert_cmpuint(((const guint8 *)g_bytes_get_data(half, NULL))[0], ==, 80);   /* west */
	half = lf_sky_get_half(sky, 1, NULL, NULL);
	g_assert_cmpuint(((const guint8 *)g_bytes_get_data(half, NULL))[0], ==, 70);   /* east */

	selection.night = TRUE;
	g_assert_true(lf_sky_set_selection(sky, &selection, &error));
	g_assert_no_error(error);
	half = lf_sky_get_half(sky, 0, &w, &h);
	g_assert_cmpuint(w, ==, 12);
	g_assert_cmpuint(((const guint8 *)g_bytes_get_data(half, NULL))[0], ==, 90);
	half = lf_sky_get_half(sky, 1, NULL, NULL);
	g_assert_cmpuint(((const guint8 *)g_bytes_get_data(half, NULL))[0], ==, 90);
}

/* an outline font rasterised into the FNT layout: the box glyph and the
 * bar of 'A' at a 10-pixel line, their advances as widths, a codepoint
 * the font lacks empty at the space width; garbage is refused */
static void
test_ttf_font(void)
{
	g_autoptr(GBytes) ttf = lf_tt_box_font();
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) junk = g_bytes_new_static("not a font at all", 17);
	g_autoptr(LfFntFile) fnt = NULL;
	g_autoptr(GError) error = NULL;
	guint row;
	gboolean box_any;

	bytes = lf_fnt_bytes_from_ttf(ttf, 10, 4, &error);
	g_assert_no_error(error);
	g_assert_nonnull(bytes);
	fnt = lf_fnt_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_fnt_file_get_fixed_height(fnt), ==, 10);
	g_assert_cmpuint(lf_fnt_file_get_fixed_width(fnt), ==, 4);

	/* '!' (index 0): the box, x 1 .. 5, advance 6 */
	g_assert_cmpint(lf_fnt_file_get_glyph_width(fnt, 0), ==, 6);
	box_any = FALSE;
	for (row = 0; row < 16; row++) {
		guint16 mask = lf_fnt_file_get_glyph_row(fnt, 0, row);

		g_assert_cmpuint(mask & 0x8000u, ==, 0);   /* column 0 is left of the box */
		box_any = box_any || (mask & (0x8000u >> 2)) != 0;
	}
	g_assert_true(box_any);

	/* 'A' (index 32): the bar, columns 0 and 1, from the line's top, advance 3 */
	g_assert_cmpint(lf_fnt_file_get_glyph_width(fnt, 32), ==, 3);
	g_assert_cmpuint(lf_fnt_file_get_glyph_row(fnt, 32, 1) & 0x8000u, !=, 0);
	g_assert_cmpuint(lf_fnt_file_get_glyph_row(fnt, 32, 1) & (0x8000u >> 4), ==, 0);

	/* a character past 126 the font lacks: empty, the space's width */
	g_assert_cmpint(lf_fnt_file_get_glyph_width(fnt, 150), ==, 4);
	for (row = 0; row < 16; row++)
		g_assert_cmpuint(lf_fnt_file_get_glyph_row(fnt, 150, row), ==, 0);

	g_assert_null(lf_fnt_bytes_from_ttf(junk, 10, 4, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	/* the font cut short: a table runs past the end */
	{
		g_autoptr(GBytes) cut = g_bytes_new_from_bytes(ttf, 0, g_bytes_get_size(ttf) - 8);

		g_assert_null(lf_fnt_bytes_from_ttf(cut, 10, 4, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* a texture source's "?dye=N" (the paper doll's dyed items) */
static void
test_dye_source(void)
{
	g_autoptr(LfUiTextureSource) source = NULL;
	g_autoptr(LfUiTextureSource) plain = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *plain_key = NULL;

	source = lf_ui_texture_source_parse("texture:233/5/0?dye=2", &error);
	g_assert_no_error(error);
	g_assert_cmpint(source->dye, ==, 2);
	g_assert_cmpuint(source->archive, ==, 233);
	key = lf_ui_texture_source_get_key(source);
	g_assert_cmpstr(key, ==, "texture:233/5/0?dye=2");
	plain = lf_ui_texture_source_parse("texture:233/5/0", &error);
	g_assert_cmpint(plain->dye, ==, -1);
	plain_key = lf_ui_texture_source_get_key(plain);
	g_assert_cmpstr(plain_key, ==, "texture:233/5/0");
	g_assert_null(lf_ui_texture_source_parse("texture:233/5/0?dye=red", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_ui_texture_source_parse("classic:MAIN.IMG?dye=1", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/dfu-sidecars/xml", test_xml);
	g_test_add_func("/dfu-sidecars/dye-names", test_dye_names);
	g_test_add("/dfu-sidecars/dyed", Fixture, NULL, fixture_setup, test_dyed, fixture_teardown);
	g_test_add("/dfu-sidecars/paperdoll-rect", Fixture, NULL, fixture_setup, test_paperdoll_rect,
	           fixture_teardown);
	g_test_add("/dfu-sidecars/image-size", Fixture, NULL, fixture_setup, test_image_size,
	           fixture_teardown);
	g_test_add("/dfu-sidecars/skies", Fixture, NULL, fixture_setup, test_skies, fixture_teardown);
	g_test_add("/dfu-sidecars/sky-draws", Fixture, NULL, fixture_setup, test_sky_draws_replacement,
	           fixture_teardown);
	g_test_add_func("/dfu-sidecars/ttf-font", test_ttf_font);
	g_test_add_func("/dfu-sidecars/dye-source", test_dye_source);
	return g_test_run();
}

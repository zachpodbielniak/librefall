/*
 * test-assets.c - LfVfs, LfAssets and LfModelBatch tests (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <librefall.h>
#include <libregnum.h>
#include "fixtures/lf-test-data.h"

typedef struct {
	gchar     *root;
	gchar     *arena2;
	LfVfs     *vfs;
	LfHookBus *hooks;
	LfAssets  *assets;
} Fixture;

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	f->root = g_dir_make_tmp("lf-assets-XXXXXX", NULL);
	f->arena2 = lf_td_make_arena2(f->root);
	f->vfs = lf_vfs_new(f->arena2);
	f->hooks = lf_hook_bus_new();
	f->assets = lf_assets_new(f->vfs, f->hooks);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	g_clear_object(&f->assets);
	g_clear_object(&f->hooks);
	g_clear_object(&f->vfs);
	lf_td_rm_rf(f->root);
	g_free(f->root);
	g_free(f->arena2);
}

/* writes a solid-colour PNG override into an overlay directory */
static gchar *
make_override(
	const gchar *root,
	const gchar *name,
	guint        archive,
	guint        record,
	guint        frame,
	guint8       red
){
	g_autofree gchar *dir = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *texdir = NULL;
	g_autoptr(GrlImage) image = NULL;
	GrlColor color;

	dir = g_build_filename(root, name, NULL);
	texdir = g_strdup_printf("%s/textures/TEXTURE.%03u", dir, archive);
	g_assert_cmpint(g_mkdir_with_parents(texdir, 0700), ==, 0);

	color.r = red;
	color.g = 0;
	color.b = 0;
	color.a = 255;
	image = grl_image_new_color(16, 8, &color);
	file = g_strdup_printf("%s/%u-%u.png", texdir, record, frame);
	g_assert_true(grl_image_export(image, file));
	return g_steal_pointer(&dir);
}

static void
test_vfs_layers(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *a = NULL;
	g_autofree gchar *b = NULL;
	g_autofree gchar *found = NULL;
	g_autofree gchar *pal = NULL;
	g_autofree gchar *after = NULL;
	const gchar *owner;

	(void)data;

	/* ARENA2 lookups ignore case */
	pal = lf_vfs_find_arena2(f->vfs, "art_pal.col");
	g_assert_nonnull(pal);
	g_assert_null(lf_vfs_find_arena2(f->vfs, "NOPE.BSA"));

	a = make_override(f->root, "mod-a", 210, 1, 0, 10);
	b = make_override(f->root, "mod-b", 210, 1, 0, 20);
	lf_vfs_add_overlay(f->vfs, a, "mod-a");
	lf_vfs_add_overlay(f->vfs, b, "mod-b");
	lf_vfs_add_overlay(f->vfs, "/does/not/exist", "ghost");
	g_assert_cmpuint(lf_vfs_get_overlay_count(f->vfs), ==, 3);

	/* the most recently added overlay with the file wins */
	found = lf_vfs_find_override(f->vfs, "TEXTURES/texture.210/1-0.PNG", &owner);
	g_assert_nonnull(found);
	g_assert_cmpstr(owner, ==, "mod-b");

	g_assert_cmpuint(lf_vfs_remove_overlays(f->vfs, "mod-b"), ==, 1);
	after = lf_vfs_find_override(f->vfs, "textures/TEXTURE.210/1-0.png", &owner);
	g_assert_cmpstr(owner, ==, "mod-a");
	g_assert_null(lf_vfs_find_override(f->vfs, "textures/TEXTURE.211/0-0.png", NULL));
}

static void
test_texture_original(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GrlImage) opaque = NULL;
	g_autoptr(GrlImage) cutout = NULL;
	g_autoptr(GError) error = NULL;
	GrlColor *c;
	guint w;
	guint h;

	(void)data;

	g_assert_true(lf_assets_get_texture_size(f->assets, 210, 2, &w, &h, &error));
	g_assert_cmpuint(w, ==, 8);
	g_assert_cmpuint(h, ==, 4);

	/* record 0 texel (0,0) is index 0: opaque for models, clear for flats */
	opaque = lf_assets_load_texture_image(f->assets, 210, 0, 0, FALSE, &error);
	g_assert_no_error(error);
	g_assert_cmpint(grl_image_get_width(opaque), ==, 8);
	c = grl_image_get_pixel(opaque, 0, 0);
	g_assert_cmpuint(c->a, ==, 255);
	grl_color_free(c);

	cutout = lf_assets_load_texture_image(f->assets, 210, 0, 0, TRUE, &error);
	c = grl_image_get_pixel(cutout, 0, 0);
	g_assert_cmpuint(c->a, ==, 0);
	grl_color_free(c);

	/* texel (3, 1) of record 2 is index 6 -> palette (6, 249, 3) */
	g_clear_object(&opaque);
	opaque = lf_assets_load_texture_image(f->assets, 210, 2, 0, FALSE, &error);
	c = grl_image_get_pixel(opaque, 3, 1);
	g_assert_cmpuint(c->r, ==, 6);
	g_assert_cmpuint(c->g, ==, 249);
	g_assert_cmpuint(c->b, ==, 3);
	grl_color_free(c);

	g_assert_null(lf_assets_load_texture_image(f->assets, 999, 0, 0, FALSE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_texture_override(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *mod = NULL;
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GError) error = NULL;
	GrlColor *c;
	guint w;
	guint h;

	(void)data;

	mod = make_override(f->root, "hd-mod", 210, 1, 0, 200);
	lf_vfs_add_overlay(f->vfs, mod, "hd-mod");

	image = lf_assets_load_texture_image(f->assets, 210, 1, 0, FALSE, &error);
	g_assert_no_error(error);
	g_assert_cmpint(grl_image_get_width(image), ==, 16);
	c = grl_image_get_pixel(image, 0, 0);
	g_assert_cmpuint(c->r, ==, 200);
	grl_color_free(c);

	/* UV normalization still uses the original record size */
	g_assert_true(lf_assets_get_texture_size(f->assets, 210, 1, &w, &h, &error));
	g_assert_cmpuint(w, ==, 8);
}

static gboolean
tint_texture(
	LfHookEvent *event,
	gpointer     user_data
){
	GrlColor color;
	g_autoptr(GrlImage) replacement = NULL;

	*(gint *)user_data += 1;
	g_assert_cmpint(lf_hook_event_get_int(event, "archive", -1), ==, 210);
	g_assert_false(lf_hook_event_get_boolean(event, "override", TRUE));
	g_assert_true(GRL_IS_IMAGE(lf_hook_event_get_subject(event)));

	color.r = 1;
	color.g = 2;
	color.b = 3;
	color.a = 255;
	replacement = grl_image_new_color(2, 2, &color);
	lf_hook_event_set_subject(event, replacement);
	return FALSE;
}

static void
test_texture_hook(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GError) error = NULL;
	gint calls;
	GrlColor *c;

	(void)data;

	calls = 0;
	lf_hook_bus_connect(f->hooks, LF_HOOK_ASSET_TEXTURE, tint_texture, &calls, NULL, 0);

	image = lf_assets_load_texture_image(f->assets, 210, 3, 0, FALSE, &error);
	g_assert_no_error(error);
	g_assert_cmpint(calls, ==, 1);
	g_assert_cmpint(grl_image_get_width(image), ==, 2);
	c = grl_image_get_pixel(image, 1, 1);
	g_assert_cmpuint(c->b, ==, 3);
	grl_color_free(c);
}

static void
test_mesh_cache(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfMesh *a;
	LfMesh *b;

	(void)data;

	a = lf_assets_get_mesh(f->assets, 1000, &error);
	g_assert_no_error(error);
	b = lf_assets_get_mesh(f->assets, 1000, &error);
	g_assert_true(a == b);
	g_assert_cmpuint(lf_mesh_get_triangle_count(a), ==, 2);

	g_assert_null(lf_assets_get_mesh(f->assets, 4242, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* placement, axis conversion and UV normalization through the batch */
static void
test_model_batch(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfModelBatch) batch = NULL;
	g_autoptr(GrlMatrix) shift = NULL;
	g_autoptr(GError) error = NULL;
	LrgStaticBatch *sb;
	const gfloat *positions;
	guint n;
	gfloat min[3];
	gfloat max[3];

	(void)data;

	batch = lf_model_batch_new(f->assets);
	g_assert_true(lf_model_batch_add_model(batch, 1000, NULL, 0, &error));
	g_assert_no_error(error);

	shift = grl_matrix_new_translate(100.0f, 0.0f, 0.0f);
	g_assert_true(lf_model_batch_add_model(batch, 1000, shift, 1, &error));

	g_assert_cmpuint(lf_model_batch_get_material_count(batch), ==, 1);
	g_assert_cmpuint(lf_model_batch_get_triangle_count(batch), ==, 4);

	/* 10 Daggerfall units = 0.25 engine units; Daggerfall +Z (north)
	 * becomes engine -Z */
	sb = (LrgStaticBatch *)lf_model_batch_get_static_batch(batch);
	g_assert_cmpuint(lrg_static_batch_get_chunk_count(sb), ==, 2);
	lrg_static_batch_get_chunk_bounds(sb, 0, &min[0], &min[1], &min[2],
	                                  &max[0], &max[1], &max[2]);
	g_assert_cmpfloat_with_epsilon(max[0], 0.25f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(min[2], -0.25f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(max[2], 0.0f, 1e-5f);

	positions = lrg_static_batch_get_chunk_positions(sb, 1, &n);
	g_assert_nonnull(positions);
	g_assert_true(positions[0] >= 100.0f);

	/* a model whose texture cannot be found adds nothing */
	g_assert_false(lf_model_batch_add_model(batch, 4242, NULL, 0, &error));
	g_assert_cmpuint(lf_model_batch_get_triangle_count(batch), ==, 4);
}

/* one pixel of @image (r, a) */
static void
pixel_ra(
	GrlImage *image,
	gint      x,
	gint      y,
	guint8   *r,
	guint8   *a
){
	g_autoptr(GrlColor) c = NULL;

	c = grl_image_get_pixel(image, x, y);
	g_assert_nonnull(c);
	*r = c->r;
	*a = c->a;
}

/* ClimateSwaps.IsExteriorWindow and the window glass mask */
static void
test_window_mask(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) texture = NULL;
	g_autoptr(GrlImage) mask = NULL;
	g_autoptr(GrlImage) plain = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	guint8 r;
	guint8 a;

	(void)data;

	/* the window records of the DFU table */
	g_assert_true(lf_assets_is_exterior_window(9, 3));
	g_assert_true(lf_assets_is_exterior_window(309, 3));   /* climate variant */
	g_assert_false(lf_assets_is_exterior_window(9, 2));
	g_assert_true(lf_assets_is_exterior_window(75, 5));    /* gables */
	g_assert_true(lf_assets_is_exterior_window(179, 0));
	g_assert_true(lf_assets_is_exterior_window(180, 2));
	g_assert_false(lf_assets_is_exterior_window(180, 1));
	g_assert_true(lf_assets_is_exterior_window(183, 0));
	g_assert_true(lf_assets_is_exterior_window(36, 2));    /* special case */
	g_assert_true(lf_assets_is_exterior_window(151, 3));
	g_assert_false(lf_assets_is_exterior_window(210, 3));  /* lights */
	g_assert_false(lf_assets_is_exterior_window(377, 3));  /* spells */
	g_assert_false(lf_assets_is_exterior_window(280, 0));
	g_assert_false(lf_assets_is_exterior_window(1, 3));

	/* TEXTURE.009: one 256 x 1 record per index, texel x holds (r + x):
	 * record 3's texel 252 is 0xFF, glass */
	texture = lf_td_texture_archive(4, 256, 1);
	path = g_build_filename(f->arena2, "TEXTURE.009", NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(texture, NULL),
	                                  (gssize)g_bytes_get_size(texture), &error));
	mask = lf_assets_load_window_mask(f->assets, 9, 3, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpint(grl_image_get_width(mask), ==, 256);
	g_assert_cmpint(grl_image_get_height(mask), ==, 1);
	pixel_ra(mask, 252, 0, &r, &a);
	g_assert_cmpuint(r, ==, 255);
	g_assert_cmpuint(a, ==, 255);
	pixel_ra(mask, 251, 0, &r, &a);
	g_assert_cmpuint(r, ==, 0);
	g_assert_cmpuint(a, ==, 255);

	/* a record without glass is all black; a missing one an error */
	plain = lf_assets_load_window_mask(f->assets, 210, 0, 0, &error);
	g_assert_no_error(error);
	pixel_ra(plain, 0, 0, &r, &a);
	g_assert_cmpuint(r, ==, 0);
	g_assert_null(lf_assets_load_window_mask(f->assets, 210, 9, 0, &error));
	g_assert_nonnull(error);

	/* no window, no texture and no error (headless: nothing uploads) */
	g_clear_error(&error);
	g_assert_null(lf_assets_get_window_emission(f->assets, 210, 0, 0, &error));
	g_assert_no_error(error);
}

/* ghosts, wraiths and Lysandus: grey ramp, 70 % opaque, opaque eyes */
static void
test_spectral(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) texture = NULL;
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GrlImage) opaque = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	guint8 r;
	guint8 a;

	(void)data;
	g_assert_true(lf_assets_is_spectral_archive(273));
	g_assert_true(lf_assets_is_spectral_archive(278));
	g_assert_true(lf_assets_is_spectral_archive(473));
	g_assert_false(lf_assets_is_spectral_archive(274));

	/* TEXTURE.273 record 0: texel x holds index x; ART_PAL maps i to
	 * red i */
	texture = lf_td_texture_archive(1, 256, 1);
	path = g_build_filename(f->arena2, "TEXTURE.273", NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(texture, NULL),
	                                  (gssize)g_bytes_get_size(texture), &error));
	image = lf_assets_load_texture_image(f->assets, 273, 0, 0, TRUE, &error);
	g_assert_no_error(error);

	pixel_ra(image, 0, 0, &r, &a);      /* index 0: transparent */
	g_assert_cmpuint(a, ==, 0);
	pixel_ra(image, 10, 0, &r, &a);     /* 96 - 10 = 86, the shroud */
	g_assert_cmpuint(r, ==, 86);
	g_assert_cmpuint(a, ==, 180);
	pixel_ra(image, 14, 0, &r, &a);     /* eyes: 247, opaque */
	g_assert_cmpuint(r, ==, 247);
	g_assert_cmpuint(a, ==, 255);

	/* model surfaces (no cutout) of the archive are left alone */
	opaque = lf_assets_load_texture_image(f->assets, 273, 0, 0, FALSE, &error);
	g_assert_no_error(error);
	pixel_ra(opaque, 10, 0, &r, &a);
	g_assert_cmpuint(r, ==, 10);
	g_assert_cmpuint(a, ==, 255);
}

/* the texture filter names; mipmapped point by default (DFU) */
static void
test_texture_filter(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	g_assert_cmpstr(lf_assets_get_texture_filter(f->assets), ==, "point-mipmapped");
	g_assert_true(lf_assets_set_texture_filter(f->assets, "point"));
	g_assert_cmpstr(lf_assets_get_texture_filter(f->assets), ==, "point");
	g_assert_true(lf_assets_set_texture_filter(f->assets, "Trilinear"));
	g_assert_cmpstr(lf_assets_get_texture_filter(f->assets), ==, "trilinear");
	g_assert_true(lf_assets_set_texture_filter(f->assets, "bilinear"));
	g_assert_false(lf_assets_set_texture_filter(f->assets, "anisotropic"));
	g_assert_cmpstr(lf_assets_get_texture_filter(f->assets), ==, "bilinear");
}

static void
test_coords(void)
{
	const gfloat df[3] = { 40.0f, 80.0f, 120.0f };
	const gfloat dn[3] = { 0.0f, -2.0f, 0.0f };
	gfloat out[3];

	lf_coords_df_to_engine(df, out);
	g_assert_cmpfloat_with_epsilon(out[0], 1.0f, 1e-6f);
	g_assert_cmpfloat_with_epsilon(out[1], -2.0f, 1e-6f);
	g_assert_cmpfloat_with_epsilon(out[2], -3.0f, 1e-6f);

	lf_coords_df_normal_to_engine(dn, out);
	g_assert_cmpfloat_with_epsilon(out[1], 1.0f, 1e-6f);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) \
	g_test_add(path, Fixture, NULL, fixture_setup, func, fixture_teardown)

	ADD("/assets/vfs-layers", test_vfs_layers);
	ADD("/assets/texture-original", test_texture_original);
	ADD("/assets/texture-override", test_texture_override);
	ADD("/assets/texture-hook", test_texture_hook);
	ADD("/assets/mesh-cache", test_mesh_cache);
	ADD("/assets/model-batch", test_model_batch);
	ADD("/assets/window-mask", test_window_mask);
	ADD("/assets/texture-filter", test_texture_filter);
	ADD("/assets/spectral", test_spectral);

#undef ADD

	g_test_add_func("/world/coords", test_coords);

	return g_test_run();
}

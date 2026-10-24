/*
 * test-animal-frames.c - the animal-frame overlay and the tree-climate lock
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is checked: an empty path leaves the game's sprites; a directory
 * overlays horse, dog, pig, cow, cat, camel and seagull; a missing path
 * and a file path fail session start; a bundle with more frames for an
 * animal record than TEXTURE.201 has makes that flat animate through all
 * of them at Daggerfall Unity's rate (a record it does not replace keeps
 * its classic count); a loose look.animal-frames directory (or its
 * Textures directory) wins over the bundle frame by frame; an installed
 * pack published as a .dfmod needs no overlay and logs nothing; every
 * registered climate returns a real tree shape in summer and winter.
 * There is no steppe climate, so no mesh was added.
 */

#include <librefall.h>
#include <libregnum.h>
#include <glib/gstdio.h>

#include <string.h>

#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-packs.h"
#include "fixtures/lf-test-data.h"

static const gchar *const ANIMALS[] = {
	"horse", "dog", "pig", "cow", "cat", "camel", "seagull"
};

static void
test_names(void)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(ANIMALS); i++)
		g_assert_true(lf_animal_frames_names_animal(ANIMALS[i], ANIMALS[i]));
	g_assert_true(lf_animal_frames_names_animal("Horse.PNG", "horse"));
	g_assert_true(lf_animal_frames_names_animal("camel.png", "camel"));
	g_assert_true(lf_animal_frames_names_animal("seagull.img", "seagull"));
	g_assert_false(lf_animal_frames_names_animal("cathode", "cat"));
	g_assert_false(lf_animal_frames_names_animal("camelopard", "camel"));
	g_assert_false(lf_animal_frames_names_animal("seahorse", "horse"));
	g_assert_false(lf_animal_frames_names_animal(NULL, "horse"));
	g_assert_false(lf_animal_frames_names_animal("horse", NULL));
}

static void
test_empty_path(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *found = NULL;

	lf_ts_world_setup(&world);
	g_object_set(world.config, "look-animal-frames", "", NULL);
	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	found = lf_vfs_find_override(lf_session_get_vfs(session), "horse", NULL);
	g_assert_null(found);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_overlay(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	const gchar *owner;
	guint i;

	lf_ts_world_setup(&world);
	dir = g_dir_make_tmp("lf-animals-XXXXXX", &error);
	g_assert_no_error(error);
	for (i = 0; i < G_N_ELEMENTS(ANIMALS); i++) {
		g_autofree gchar *file = NULL;

		file = g_build_filename(dir, ANIMALS[i], NULL);
		g_assert_true(g_file_set_contents(file, "frame", 5, &error));
		g_assert_no_error(error);
	}
	g_object_set(world.config, "look-animal-frames", dir, NULL);
	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_no_error(error);
	for (i = 0; i < G_N_ELEMENTS(ANIMALS); i++) {
		g_autofree gchar *found = NULL;

		owner = NULL;
		found = lf_vfs_find_override(lf_session_get_vfs(session), ANIMALS[i], &owner);
		g_assert_nonnull(found);
		g_assert_cmpstr(owner, ==, "animal-frames");
		g_assert_true(lf_animal_frames_names_animal(ANIMALS[i], ANIMALS[i]));
	}
	g_clear_object(&session);
	for (i = 0; i < G_N_ELEMENTS(ANIMALS); i++) {
		g_autofree gchar *file = NULL;

		file = g_build_filename(dir, ANIMALS[i], NULL);
		g_unlink(file);
	}
	g_rmdir(dir);
	lf_ts_world_teardown(&world);
}

static void
test_broken_path(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *missing = NULL;
	g_autofree gchar *file = NULL;

	lf_ts_world_setup(&world);
	missing = g_build_filename(g_get_tmp_dir(), "lf-no-such-animal-frames", NULL);
	g_object_set(world.config, "look-animal-frames", missing, NULL);
	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_null(session);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "look.animal-frames"));
	g_assert_nonnull(strstr(error->message, missing));
	g_clear_error(&error);

	file = g_build_filename(g_get_tmp_dir(), "lf-animal-frames-file", NULL);
	g_assert_true(g_file_set_contents(file, "x", 1, &error));
	g_object_set(world.config, "look-animal-frames", file, NULL);
	session = lf_session_new(world.config, world.hooks, world.vfs, &error);
	g_assert_null(session);
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "is not a directory"));
	g_unlink(file);
	lf_ts_world_teardown(&world);
}

/* an ARENA2 with TEXTURE.201: 12 one-frame records of 8 x 8 */
typedef struct {
	gchar    *root;
	gchar    *arena2;
	LfVfs    *vfs;
	LfAssets *assets;
	LfDfmod  *mod;
	gchar    *bundle;
} Animals;

static void
animals_setup(
	Animals *a,
	guint    record,
	guint    frames
){
	g_autoptr(GBytes) texture = NULL;
	g_autoptr(GBytes) bundle = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *file = NULL;

	a->root = g_dir_make_tmp("lf-animal-bundle-XXXXXX", NULL);
	a->arena2 = lf_td_make_arena2(a->root);
	texture = lf_td_texture_archive(12, 8, 8);
	file = g_build_filename(a->arena2, "TEXTURE.201", NULL);
	g_assert_true(g_file_set_contents(file, g_bytes_get_data(texture, NULL),
	                                  (gssize)g_bytes_get_size(texture), NULL));
	a->vfs = lf_vfs_new(a->arena2);

	/* the bundle, mounted as the bundle loader does */
	bundle = lf_test_packs_animal_bundle(record, frames, 90);
	a->bundle = g_build_filename(a->root, "animals.dfmod", NULL);
	g_assert_true(g_file_set_contents(a->bundle, g_bytes_get_data(bundle, NULL),
	                                  (gssize)g_bytes_get_size(bundle), NULL));
	a->mod = lf_dfmod_new_from_file(a->bundle, &error);
	g_assert_no_error(error);
	lf_vfs_add_source(a->vfs, LF_VFS_SOURCE(a->mod), "dfmod:animals");
	a->assets = lf_assets_new(a->vfs, NULL);
}

static void
animals_teardown(Animals *a)
{
	g_clear_object(&a->assets);
	g_clear_object(&a->vfs);
	g_clear_object(&a->mod);
	lf_td_rm_rf(a->root);
	g_free(a->root);
	g_free(a->arena2);
	g_free(a->bundle);
}

/* PNGs under @dir.  A gameplay load of a bundle must not write any. */
static guint
count_pngs(const gchar *dir)
{
	GDir *handle;
	const gchar *name;
	guint n;

	if (dir == NULL)
		return 0;
	handle = g_dir_open(dir, 0, NULL);
	if (handle == NULL)
		return 0;
	n = 0;
	while ((name = g_dir_read_name(handle)) != NULL) {
		g_autofree gchar *full = NULL;

		full = g_build_filename(dir, name, NULL);
		if (g_file_test(full, G_FILE_TEST_IS_DIR))
			n += count_pngs(full);
		else if (g_str_has_suffix(name, ".png"))
			n++;
	}
	g_dir_close(handle);
	return n;
}

/* record 4 replaced with 8 frames: the flat runs through all 8 at 5 fps */
static void
test_replacement_frames(void)
{
	Animals a;
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(GrlImage) last = NULL;
	g_autoptr(GError) error = NULL;
	gfloat position[3] = { 0.0f, 0.0f, 0.0f };
	guint frame;
	guint frames;
	guint step;

	animals_setup(&a, 4, 8);
	g_assert_cmpuint(lf_assets_get_replacement_frame_count(a.assets, 201, 4), ==, 8);
	g_assert_cmpuint(lf_assets_get_flat_frame_count(a.assets, 201, 4), ==, 8);
	/* not replaced: the TEXTURE record's one frame */
	g_assert_cmpuint(lf_assets_get_replacement_frame_count(a.assets, 201, 3), ==, 0);
	g_assert_cmpuint(lf_assets_get_flat_frame_count(a.assets, 201, 3), ==, 1);
	/* a frame past the classic record's count comes from the bundle */
	last = lf_assets_load_texture_image(a.assets, 201, 4, 7, TRUE, &error);
	g_assert_no_error(error);
	g_assert_nonnull(last);
	g_assert_cmpint(grl_image_get_width(last), ==, 2);
	/* counting and decoding the bundle's frames must not export PNGs */
	{
		guint tw;
		guint th;

		tw = 0;
		th = 0;
		g_assert_true(lf_dfu_has_texture(a.vfs, 201, 4, 7, LF_DFU_TEXTURE_MAP_ALBEDO, NULL));
		g_assert_false(lf_dfu_has_texture(a.vfs, 201, 4, 8, LF_DFU_TEXTURE_MAP_ALBEDO, NULL));
		g_assert_true(lf_dfu_texture_size(a.vfs, 201, 4, 0, LF_DFU_TEXTURE_MAP_ALBEDO, &tw, &th));
		g_assert_cmpuint(tw, ==, 2);
		g_assert_cmpuint(th, ==, 2);
		g_assert_cmpuint(count_pngs(lf_dfmod_get_cache_dir(a.mod)), ==, 0);
	}

	scene = lf_scene_new(a.assets, NULL);
	g_assert_true(lf_scene_add_flat(scene, 201, 4, position, &error));
	g_assert_no_error(error);
	g_assert_true(lf_scene_add_flat(scene, 201, 3, position, &error));
	g_assert_true(lf_scene_get_flat_frame(scene, 0, &frame, &frames));
	g_assert_cmpuint(frames, ==, 8);
	g_assert_cmpuint(frame, ==, 0);
	for (step = 1; step <= 8; step++) {
		/* one frame per 1 / LF_SCENE_FLAT_FPS seconds (DFU animalFps 5) */
		lf_scene_update(scene, 1.0f / LF_SCENE_FLAT_FPS + 1e-4f);
		g_assert_true(lf_scene_get_flat_frame(scene, 0, &frame, NULL));
		g_assert_cmpuint(frame, ==, step % 8);
	}
	g_assert_true(lf_scene_get_flat_frame(scene, 1, &frame, &frames));
	g_assert_cmpuint(frames, ==, 1);
	g_assert_cmpuint(frame, ==, 0);
	g_clear_object(&scene);
	animals_teardown(&a);
}

/* look.animal-frames over the bundle: its frame 0 wins, the rest still
 * come from the bundle (lookups are per frame, as in Daggerfall Unity) */
static void
test_loose_wins(void)
{
	Animals a;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfAssets) fresh = NULL;
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *loose = NULL;
	g_autofree gchar *textures = NULL;
	g_autofree gchar *found = NULL;
	const gchar *owner;

	animals_setup(&a, 4, 6);
	loose = g_build_filename(a.root, "loose", NULL);
	lf_test_packs_write_png(loose, "Textures/201_4-0.png", 3, 5);

	/* the player names the Textures directory itself: its parent is pushed */
	textures = g_build_filename(loose, "Textures", NULL);
	config = lf_config_new();
	g_object_set(config, "look-animal-frames", textures, NULL);
	g_assert_true(lf_animal_frames_install(config, a.vfs, &error));
	g_assert_no_error(error);
	owner = NULL;
	found = lf_dfu_find_texture(a.vfs, 201, 4, 0, LF_DFU_TEXTURE_MAP_ALBEDO, &owner);
	g_assert_nonnull(found);
	g_assert_cmpstr(owner, ==, "animal-frames");
	g_clear_pointer(&found, g_free);
	g_assert_true(lf_dfu_has_texture(a.vfs, 201, 4, 1, LF_DFU_TEXTURE_MAP_ALBEDO, &owner));
	g_assert_cmpstr(owner, ==, "dfmod:animals");

	fresh = lf_assets_new(a.vfs, NULL);
	image = lf_assets_load_texture_image(fresh, 201, 4, 0, TRUE, &error);
	g_assert_no_error(error);
	g_assert_cmpint(grl_image_get_width(image), ==, 3);
	g_assert_cmpint(grl_image_get_height(image), ==, 5);
	g_assert_cmpuint(lf_assets_get_flat_frame_count(fresh, 201, 4), ==, 6);
	g_assert_cmpuint(count_pngs(lf_dfmod_get_cache_dir(a.mod)), ==, 0);
	g_clear_object(&fresh);
	animals_teardown(&a);
}

/* collects the Librefall messages of one call */
static GString *messages;

static void
on_message(
	const gchar    *domain,
	GLogLevelFlags  level,
	const gchar    *message,
	gpointer        user_data
){
	(void)domain;
	(void)level;
	(void)user_data;
	g_string_append_printf(messages, "%s\n", message);
}

/* the reanimated-animals pack installed as a .dfmod: nothing to overlay,
 * nothing to warn about; installed without one: the message says so */
static void
test_pack_bundle(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) bundle = NULL;
	g_autofree gchar *assets = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *readme = NULL;
	guint handler;

	assets = g_dir_make_tmp("lf-animal-pack-XXXXXX", NULL);
	lf_test_packs_install_manifest(assets, LF_ANIMAL_FRAMES_ASSET_PACK);
	readme = g_build_filename(assets, LF_ANIMAL_FRAMES_ASSET_PACK, "readme.txt", NULL);
	g_assert_true(g_file_set_contents(readme, "read me", -1, NULL));
	vfs = lf_vfs_new(assets);
	config = lf_config_new();
	g_object_set(config, "assets-dir", assets, "look-animal-frames", "", NULL);

	/* no frames at all: the message names what is missing */
	messages = g_string_new(NULL);
	handler = g_log_set_handler("Librefall", G_LOG_LEVEL_MESSAGE, on_message, NULL);
	g_assert_true(lf_animal_frames_install(config, vfs, &error));
	g_assert_no_error(error);
	g_assert_nonnull(strstr(messages->str, "no .dfmod bundle"));
	g_assert_cmpuint(lf_vfs_get_overlay_count(vfs), ==, 0);

	/* the bundle: applies through the bundle loader, no overlay, no message */
	g_string_truncate(messages, 0);
	bundle = lf_test_packs_animal_bundle(4, 6, 90);
	file = g_build_filename(assets, LF_ANIMAL_FRAMES_ASSET_PACK, "reanimated animals.dfmod", NULL);
	g_assert_true(g_file_set_contents(file, g_bytes_get_data(bundle, NULL),
	                                  (gssize)g_bytes_get_size(bundle), NULL));
	g_assert_true(lf_animal_frames_install(config, vfs, &error));
	g_assert_no_error(error);
	g_log_remove_handler("Librefall", handler);
	g_assert_cmpstr(messages->str, ==, "");
	g_assert_cmpuint(lf_vfs_get_overlay_count(vfs), ==, 0);
	g_string_free(messages, TRUE);
	messages = NULL;
	lf_td_rm_rf(assets);
}

/* every registered climate is a mesh; nothing falls through, and there is no steppe */
static void
test_tree_climates(void)
{
	GEnumClass *klass;
	static const guint32 seeds[] = { 0, 1, 50, 99 };
	guint i;
	guint s;

	klass = (GEnumClass *)g_type_class_ref(LF_TYPE_CLIMATE);
	g_assert_cmpuint(klass->n_values, ==, 10);
	for (i = 0; i < klass->n_values; i++) {
		g_assert_cmpstr(klass->values[i].value_nick, !=, "steppe");
		for (s = 0; s < G_N_ELEMENTS(seeds); s++) {
			LrgTreeShape summer;
			LrgTreeShape bare;

			summer = lf_world_look_tree_shape(klass->values[i].value, FALSE, seeds[s]);
			bare = lf_world_look_tree_shape(klass->values[i].value, TRUE, seeds[s]);
			g_assert_cmpint((gint)summer, >=, (gint)LRG_TREE_SHAPE_CONIFER);
			g_assert_cmpint((gint)summer, <=, (gint)LRG_TREE_SHAPE_SHRUB);
			g_assert_cmpint((gint)bare, >=, (gint)LRG_TREE_SHAPE_CONIFER);
			g_assert_cmpint((gint)bare, <=, (gint)LRG_TREE_SHAPE_SHRUB);
		}
	}
	g_assert_cmpint((gint)lf_world_look_tree_shape(LF_CLIMATE_DESERT, FALSE, 0), ==,
	                (gint)LRG_TREE_SHAPE_PALM);
	g_assert_cmpint((gint)lf_world_look_tree_shape(LF_CLIMATE_WOODLANDS, FALSE, 0), ==,
	                (gint)LRG_TREE_SHAPE_BROADLEAF);
	g_assert_cmpint((gint)lf_world_look_tree_shape(LF_CLIMATE_WOODLANDS, TRUE, 0), ==,
	                (gint)LRG_TREE_SHAPE_DEAD);
	g_assert_cmpint((gint)lf_world_look_tree_shape(LF_CLIMATE_OCEAN, FALSE, 0), ==,
	                (gint)LRG_TREE_SHAPE_BROADLEAF);
	g_type_class_unref(klass);
}

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/animal-frames/names", test_names);
	g_test_add_func("/animal-frames/empty", test_empty_path);
	g_test_add_func("/animal-frames/overlay", test_overlay);
	g_test_add_func("/animal-frames/broken-path", test_broken_path);
	g_test_add_func("/animal-frames/replacement-frames", test_replacement_frames);
	g_test_add_func("/animal-frames/loose-wins", test_loose_wins);
	g_test_add_func("/animal-frames/pack-bundle", test_pack_bundle);
	g_test_add_func("/animal-frames/tree-climates", test_tree_climates);

	return g_test_run();
}

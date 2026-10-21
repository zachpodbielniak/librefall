/*
 * test-animal-frames.c - the animal-frame overlay and the tree-climate lock
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is checked: an empty path leaves the game's sprites; a directory
 * overlays horse, dog, pig, cow, cat, camel and seagull; a missing path
 * and a file path fail session start; every registered climate returns a
 * real tree shape in summer and winter. There is no steppe climate, so
 * no mesh was added.
 */

#include <librefall.h>
#include <libregnum.h>
#include <glib/gstdio.h>

#include <string.h>

#include "fixtures/lf-test-session.h"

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
	g_test_add_func("/animal-frames/tree-climates", test_tree_climates);

	return g_test_run();
}

/*
 * test-front-end-media.c - graphics presets and the render scale,
 * screenshots, save thumbnails (written and shown), the file: texture
 * source and the features list's model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  Headless: graylib images are CPU side, so thumbnails
 * are written and read back without a window.
 */

#include "librefall.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"

#include <graylib.h>
#include <string.h>
#include <utime.h>
#include <glib/gstdio.h>

/* the presets name existing options; medium is the defaults */
static void
test_presets(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autofree gchar *filter = NULL;
	LfGraphicsPresetValues values;
	gint distance;
	gdouble scale;
	gint preset;
	gboolean distant;

	config = lf_config_new();
	g_assert_cmpint(lf_graphics_preset_detect(config), ==, LF_GRAPHICS_PRESET_MEDIUM);
	g_assert_false(lf_graphics_preset_get_values(LF_GRAPHICS_PRESET_CUSTOM, &values));
	g_assert_false(lf_graphics_preset_apply(config, LF_GRAPHICS_PRESET_CUSTOM));

	for (preset = LF_GRAPHICS_PRESET_LOW; preset <= LF_GRAPHICS_PRESET_ULTRA; preset++) {
		g_assert_true(lf_graphics_preset_get_values((LfGraphicsPreset)preset, &values));
		g_assert_true(lf_graphics_preset_apply(config, (LfGraphicsPreset)preset));
		g_object_get(config, "world-view-distance", &distance, "video-texture-filter", &filter,
		             "video-render-scale", &scale, NULL);
		g_assert_cmpint(distance, ==, values.view_distance);
		g_assert_cmpstr(filter, ==, values.texture_filter);
		g_assert_cmpfloat_with_epsilon(scale, values.render_scale, 0.0001);
		g_clear_pointer(&filter, g_free);
		g_assert_cmpint(lf_graphics_preset_detect(config), ==, preset);
	}
	g_assert_true(lf_graphics_preset_get_values(LF_GRAPHICS_PRESET_LOW, &values));
	g_assert_cmpint(values.view_distance, ==, 1);
	g_assert_cmpfloat_with_epsilon(values.render_scale, 0.5, 0.0001);
	g_assert_cmpstr(lf_graphics_preset_get_label(LF_GRAPHICS_PRESET_ULTRA), ==, "Ultra");

	/* an option of its own makes it custom; retro mode too, which a
	 * preset turns off */
	g_object_set(config, "world-view-distance", 7, NULL);
	g_assert_cmpint(lf_graphics_preset_detect(config), ==, LF_GRAPHICS_PRESET_CUSTOM);
	g_assert_cmpstr(lf_graphics_preset_get_label(LF_GRAPHICS_PRESET_CUSTOM), ==, "Custom");
	lf_graphics_preset_apply(config, LF_GRAPHICS_PRESET_HIGH);
	g_object_set(config, "video-retro-mode", LF_RETRO_MODE_320X200, NULL);
	g_assert_cmpint(lf_graphics_preset_detect(config), ==, LF_GRAPHICS_PRESET_CUSTOM);
	lf_graphics_preset_apply(config, LF_GRAPHICS_PRESET_HIGH);
	g_assert_cmpint(lf_graphics_preset_detect(config), ==, LF_GRAPHICS_PRESET_HIGH);

	/* low turns distant terrain off; medium and above leave it on */
	g_assert_true(lf_graphics_preset_apply(config, LF_GRAPHICS_PRESET_HIGH));
	g_object_get(config, "video-distant-terrain", &distant, NULL);
	g_assert_true(distant);
	g_assert_cmpint(lf_graphics_preset_detect(config), ==, LF_GRAPHICS_PRESET_HIGH);
	g_object_set(config, "video-distant-terrain", FALSE, NULL);
	g_assert_cmpint(lf_graphics_preset_detect(config), ==, LF_GRAPHICS_PRESET_CUSTOM);
	g_assert_true(lf_graphics_preset_apply(config, LF_GRAPHICS_PRESET_LOW));
	g_object_get(config, "video-distant-terrain", &distant, NULL);
	g_assert_false(distant);
	g_assert_cmpint(lf_graphics_preset_detect(config), ==, LF_GRAPHICS_PRESET_LOW);
}

/* the 3D target's size: retro mode first, then the render scale */
static void
test_render_size(void)
{
	gint w;
	gint h;
	gboolean point;

	g_assert_false(lf_render_target_size(LF_RETRO_MODE_OFF, 1.0, 1280, 720, &w, &h, &point));
	g_assert_cmpint(w, ==, 1280);
	g_assert_cmpint(h, ==, 720);
	g_assert_true(lf_render_target_size(LF_RETRO_MODE_OFF, 0.5, 1280, 720, &w, &h, &point));
	g_assert_cmpint(w, ==, 640);
	g_assert_cmpint(h, ==, 360);
	g_assert_false(point);
	/* below the option's range is clamped */
	g_assert_true(lf_render_target_size(LF_RETRO_MODE_OFF, 0.01, 1000, 1000, &w, &h, &point));
	g_assert_cmpint(w, ==, 250);
	g_assert_true(lf_render_target_size(LF_RETRO_MODE_OFF, 0.25, 2, 2, &w, &h, &point));
	g_assert_cmpint(w, ==, 1);
	g_assert_cmpint(h, ==, 1);
	/* retro mode wins, point sampled, the window's aspect */
	g_assert_true(lf_render_target_size(LF_RETRO_MODE_320X200, 0.5, 1280, 720, &w, &h, &point));
	g_assert_cmpint(h, ==, 200);
	g_assert_cmpint(w, ==, 356);
	g_assert_true(point);
	g_assert_true(lf_render_target_size(LF_RETRO_MODE_640X400, 1.0, 1920, 1200, &w, &h, &point));
	g_assert_cmpint(w, ==, 640);
	/* a window no taller than the retro target draws straight */
	g_assert_false(lf_render_target_size(LF_RETRO_MODE_640X400, 0.5, 640, 400, &w, &h, &point));
	g_assert_false(lf_render_target_size(LF_RETRO_MODE_OFF, 0.5, 0, 720, &w, &h, &point));
}

/* names by the time, never over an existing file; newest first */
static void
test_screenshots(void)
{
	g_autoptr(GDateTime) when = NULL;
	g_autoptr(GPtrArray) none = NULL;
	g_autoptr(GPtrArray) shots = NULL;
	g_autoptr(GRand) rng = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	g_autofree gchar *expect = NULL;
	g_autofree gchar *picked = NULL;
	g_autofree gchar *other = NULL;
	struct utimbuf times;

	dir = lf_screenshots_get_dir();
	g_assert_true(g_str_has_suffix(dir, "librefall/screenshots"));
	none = lf_screenshots_list(dir);
	g_assert_cmpuint(none->len, ==, 0);
	g_assert_null(lf_screenshots_pick(dir, NULL));
	g_assert_null(lf_screenshots_pick_for(dir, NULL));

	when = g_date_time_new_local(2026, 3, 4, 5, 6, 7.0);
	first = lf_screenshots_new_path(dir, when);
	expect = g_build_filename(dir, "librefall-20260304-050607.png", NULL);
	g_assert_cmpstr(first, ==, expect);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	g_assert_true(g_file_set_contents(first, "png", -1, NULL));
	second = lf_screenshots_new_path(dir, when);
	g_assert_true(g_str_has_suffix(second, "librefall-20260304-050607-2.png"));
	g_assert_true(g_file_set_contents(second, "png", -1, NULL));
	other = g_build_filename(dir, "notes.txt", NULL);
	g_assert_true(g_file_set_contents(other, "not a picture", -1, NULL));

	/* the second is older by its time on disk */
	times.actime = 1000;
	times.modtime = 1000;
	g_assert_cmpint(g_utime(second, &times), ==, 0);
	shots = lf_screenshots_list(dir);
	g_assert_cmpuint(shots->len, ==, 2);
	g_assert_cmpstr(g_ptr_array_index(shots, 0), ==, first);
	g_assert_cmpstr(g_ptr_array_index(shots, 1), ==, second);

	rng = g_rand_new_with_seed(7);
	picked = lf_screenshots_pick(dir, rng);
	g_assert_true(g_strcmp0(picked, first) == 0 || g_strcmp0(picked, second) == 0);

	/* G7: a loading screen's own picture: the loaded save's thumbnail, else the newest */
	{
		g_autofree gchar *thumb = g_build_filename(dir, "saves-hero.png", NULL);
		g_autofree gchar *newest = lf_screenshots_pick_for(dir, NULL);
		g_autofree gchar *missing = lf_screenshots_pick_for(dir, thumb);
		g_autofree gchar *own = NULL;

		g_assert_cmpstr(newest, ==, first);
		g_assert_cmpstr(missing, ==, first);
		g_assert_true(g_file_set_contents(thumb, "png", -1, NULL));
		own = lf_screenshots_pick_for(dir, thumb);
		g_assert_cmpstr(own, ==, thumb);
	}
}

/* a thumbnail is the middle of the frame at 16:10, 160 x 100 */
static void
test_thumbnail_write(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GrlColor) color = NULL;
	g_autoptr(GrlImage) wide = NULL;
	g_autoptr(GrlImage) tall = NULL;
	g_autoptr(GrlImage) back = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *temp = NULL;

	dir = g_dir_make_tmp("lf-thumb-XXXXXX", &error);
	g_assert_no_error(error);
	path = lf_save_thumbnail_path(dir, "hero");
	g_assert_true(g_str_has_suffix(path, "/hero.png"));

	color = grl_color_new(200, 100, 50, 255);
	wide = grl_image_new_color(1920, 1080, color);
	g_assert_true(lf_save_thumbnail_write(wide, path, &error));
	g_assert_no_error(error);
	back = grl_image_new_from_file(path);
	g_assert_nonnull(back);
	g_assert_cmpint(grl_image_get_width(back), ==, LF_SAVE_THUMBNAIL_WIDTH);
	g_assert_cmpint(grl_image_get_height(back), ==, LF_SAVE_THUMBNAIL_HEIGHT);
	/* the frame is not changed; no temporary file is left */
	g_assert_cmpint(grl_image_get_width(wide), ==, 1920);
	temp = g_strdup_printf("%s.tmp.png", path);
	g_assert_false(g_file_test(temp, G_FILE_TEST_EXISTS));

	/* a tall frame, rewritten over the old thumbnail */
	tall = grl_image_new_color(300, 900, color);
	g_assert_true(lf_save_thumbnail_write(tall, path, &error));
	g_clear_object(&back);
	back = grl_image_new_from_file(path);
	g_assert_cmpint(grl_image_get_width(back), ==, LF_SAVE_THUMBNAIL_WIDTH);

	/* a directory that cannot be made is an error */
	{
		g_autofree gchar *blocker = g_build_filename(dir, "file", NULL);
		g_autofree gchar *inside = g_build_filename(blocker, "x.png", NULL);

		g_assert_true(g_file_set_contents(blocker, "", -1, NULL));
		g_assert_false(lf_save_thumbnail_write(wide, inside, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_IO);
		g_clear_error(&error);
		g_unlink(blocker);
	}
	g_unlink(path);
	g_rmdir(dir);
}

/* file: sources: absolute PNGs only; the key follows the file's time */
static void
test_file_source(void)
{
	static const gchar *const bad[] = { "file:relative.png", "file:/a/../b.png", "file:/a/b.jpg", "file:", NULL };
	g_autoptr(LfUiTextureSource) source = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *spec = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *missing = NULL;
	guint i;

	for (i = 0; bad[i] != NULL; i++) {
		g_autoptr(LfUiTextureSource) refused = lf_ui_texture_source_parse(bad[i], &error);

		g_assert_null(refused);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	dir = g_dir_make_tmp("lf-src-XXXXXX", &error);
	path = g_build_filename(dir, "shot.png", NULL);
	spec = g_strdup_printf("file:%s", path);
	source = lf_ui_texture_source_parse(spec, &error);
	g_assert_no_error(error);
	g_assert_cmpint(source->kind, ==, LF_UI_TEXTURE_SOURCE_FILE);
	g_assert_cmpstr(source->file, ==, path);
	missing = lf_ui_texture_source_get_key(source);
	g_assert_cmpstr(missing, ==, spec);
	g_assert_true(g_file_set_contents(path, "x", -1, NULL));
	key = lf_ui_texture_source_get_key(source);
	g_assert_true(g_str_has_prefix(key, spec));
	g_assert_nonnull(strchr(key + strlen(spec), '@'));
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_TEXTURE_SOURCE_KIND, LF_UI_TEXTURE_SOURCE_FILE), ==, "file");
	g_unlink(path);
	g_rmdir(dir);
}

/* the load window shows a slot's thumbnail; deleting the slot takes it */
static void
test_load_window_thumbnail(void)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GrlColor) color = NULL;
	g_autoptr(GrlImage) frame = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *thumb = NULL;
	g_autofree gchar *source = NULL;
	LfUiFrame *texture;
	LfSaveGame *save;
	LfTsWorld world;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	saves = g_build_filename(world.root, "saves", NULL);
	g_object_set(world.config, "saves-dir", saves, NULL);
	session = lf_ts_world_new_session(&world);
	options = lf_new_game_options_new_from_config(world.config);
	options->quick_character = TRUE;
	g_assert_true(lf_new_game_start(session, options, &error));
	save = lf_session_get_save_game(session);
	g_assert_true(lf_save_game_save(save, "hero", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);

	ui = lf_ui_manager_new(world.config, world.hooks);
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);

	/* no thumbnail yet: none shown */
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_LOAD));
	texture = lf_ui_manager_get_frame(ui, "SaveLoadWindowThumbnail");
	g_assert_nonnull(texture);
	g_assert_false(lf_ui_frame_is_shown(texture));
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_LOAD);

	/* the presentation writes one beside the slot */
	thumb = lf_save_thumbnail_path(lf_save_game_get_directory(save), "hero");
	color = grl_color_new(10, 20, 30, 255);
	frame = grl_image_new_color(640, 400, color);
	g_assert_true(lf_save_thumbnail_write(frame, thumb, &error));
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_LOAD));
	g_assert_true(lf_ui_manager_get_frame(ui, "SaveLoadWindowSlot0") != NULL);
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(ui, "SaveLoadWindowSlot0")), 0));
	source = g_strdup_printf("file:%s", thumb);
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(texture)), ==, source);
	g_assert_true(lf_ui_frame_is_shown(texture));
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_LOAD);

	g_assert_true(lf_save_game_delete_slot(save, "hero", &error));
	g_assert_false(g_file_test(thumb, G_FILE_TEST_EXISTS));

	g_clear_object(&ui);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* the features list: rows, known keys, saving only what is named */
static void
test_feature_list(void)
{
	static const gchar *const unknown[] = { "no-such-option", NULL };
	static const gchar *const keys[] = { "ui-hit-numbers", NULL };
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfConfig) saved = NULL;
	g_autoptr(GPtrArray) rows = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	gboolean features;
	gboolean enhancements;
	gboolean value;
	guint i;

	config = lf_config_new();
	rows = lf_feature_list_collect(config);
	features = FALSE;
	enhancements = FALSE;
	for (i = 0; i < rows->len; i++) {
		const LfFeatureRow *row = (const LfFeatureRow *)g_ptr_array_index(rows, i);

		g_assert_true(lf_feature_list_is_known(row->key));
		g_assert_nonnull(row->name);
		g_assert_nonnull(row->description);
		g_assert_cmpint(row->enabled, ==, lf_feature_list_get(config, row->key));
		features |= g_str_has_prefix(row->key, LF_FEATURE_LIST_FEATURE_PREFIX);
		enhancements |= g_strcmp0(row->group, "Enhancements") == 0;
	}
	g_assert_true(features);
	g_assert_true(enhancements);
	g_assert_false(lf_feature_list_is_known("video-fov"));
	g_assert_false(lf_feature_list_is_known("feature:nope"));
	g_assert_false(lf_feature_list_set(config, "video-fov", TRUE));
	g_assert_true(lf_feature_list_is_known("enhancements-enemy-infighting"));

	/* a feature row toggles the features: section */
	for (i = 0; i < rows->len; i++) {
		const LfFeatureRow *row = (const LfFeatureRow *)g_ptr_array_index(rows, i);

		if (g_str_has_prefix(row->key, LF_FEATURE_LIST_FEATURE_PREFIX)) {
			g_assert_true(lf_feature_list_set(config, row->key, !row->enabled));
			g_assert_cmpint(lf_feature_list_get(config, row->key), ==, !row->enabled);
			break;
		}
	}

	/* saving: only the named setting, an unknown one refused */
	path = g_build_filename(g_get_user_config_dir(), "feature-test.yaml", NULL);
	g_assert_false(lf_feature_list_save(config, unknown, path, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(g_file_test(path, G_FILE_TEST_EXISTS));
	g_object_set(config, "ui-hit-numbers", TRUE, "video-fov", 99.0, NULL);
	g_assert_true(lf_feature_list_save(config, keys, path, &error));
	g_assert_no_error(error);
	saved = lf_config_new();
	g_assert_true(lf_config_load_yaml_file(saved, path, &error));
	g_object_get(saved, "ui-hit-numbers", &value, NULL);
	g_assert_true(value);
	{
		gdouble fov;

		g_object_get(saved, "video-fov", &fov, NULL);
		g_assert_cmpfloat(fov, !=, 99.0);
	}
	/* a file that does not parse is not written over */
	g_assert_true(g_file_set_contents(path, "video: [broken", -1, NULL));
	g_assert_false(lf_feature_list_save(config, keys, path, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	{
		g_autofree gchar *contents = NULL;

		g_assert_true(g_file_get_contents(path, &contents, NULL, NULL));
		g_assert_cmpstr(contents, ==, "video: [broken");
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/front-end-media/presets", test_presets);
	g_test_add_func("/front-end-media/render-size", test_render_size);
	g_test_add_func("/front-end-media/screenshots", test_screenshots);
	g_test_add_func("/front-end-media/thumbnail-write", test_thumbnail_write);
	g_test_add_func("/front-end-media/file-source", test_file_source);
	g_test_add_func("/front-end-media/load-window-thumbnail", test_load_window_thumbnail);
	g_test_add_func("/front-end-media/feature-list", test_feature_list);

	return g_test_run();
}

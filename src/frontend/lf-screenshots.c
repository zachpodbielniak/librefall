/*
 * lf-screenshots.c - the player's screenshots, the gallery, loading
 * screens and save thumbnails
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  File names and listings only; graylib images are CPU
 * side (raylib's Image), so thumbnails are written without a window.
 * See docs/frontend/screenshots.org.
 */

#include "librefall.h"

#include <errno.h>
#include <string.h>
#include <glib/gstdio.h>

gchar *
lf_screenshots_get_dir(void)
{
	return lf_profile_get_screenshots_dir(lf_profile_get_active());
}

gchar *
lf_screenshots_new_path(
	const gchar *dir,
	GDateTime   *when
){
	g_autoptr(GDateTime) now = NULL;
	g_autofree gchar *stamp = NULL;
	gchar *path;
	guint n;

	g_return_val_if_fail(dir != NULL, NULL);

	if (when == NULL)
		when = now = g_date_time_new_now_local();
	stamp = g_date_time_format(when, "%Y%m%d-%H%M%S");
	path = NULL;
	for (n = 1;; n++) {
		g_autofree gchar *name = n == 1 ? g_strdup_printf("librefall-%s.png", stamp) :
		                         g_strdup_printf("librefall-%s-%u.png", stamp, n);

		g_free(path);
		path = g_build_filename(dir, name, NULL);
		if (!g_file_test(path, G_FILE_TEST_EXISTS))
			return path;
	}
}

/* one listed screenshot */
typedef struct {
	gchar  *path;
	gint64  mtime;
} Shot;

static gint
compare_shots(
	gconstpointer a,
	gconstpointer b
){
	const Shot *x = (const Shot *)a;
	const Shot *y = (const Shot *)b;

	if (x->mtime != y->mtime)
		return x->mtime > y->mtime ? -1 : 1;
	return -g_strcmp0(x->path, y->path);
}

GPtrArray *
lf_screenshots_list(const gchar *dir)
{
	g_autoptr(GDir) handle = NULL;
	g_autoptr(GArray) shots = NULL;
	GPtrArray *out;
	const gchar *entry;
	guint i;

	g_return_val_if_fail(dir != NULL, NULL);

	out = g_ptr_array_new_with_free_func(g_free);
	handle = g_dir_open(dir, 0, NULL);
	if (handle == NULL)
		return out;
	shots = g_array_new(FALSE, FALSE, sizeof(Shot));
	while ((entry = g_dir_read_name(handle)) != NULL) {
		Shot shot;
		GStatBuf st;

		if (!g_str_has_suffix(entry, ".png") && !g_str_has_suffix(entry, ".PNG"))
			continue;
		shot.path = g_build_filename(dir, entry, NULL);
		if (g_stat(shot.path, &st) != 0 || !S_ISREG(st.st_mode)) {
			g_free(shot.path);
			continue;
		}
		shot.mtime = (gint64)st.st_mtime;
		g_array_append_val(shots, shot);
	}
	g_array_sort(shots, compare_shots);
	for (i = 0; i < shots->len; i++)
		g_ptr_array_add(out, g_array_index(shots, Shot, i).path);
	return out;
}

gchar *
lf_screenshots_pick(
	const gchar *dir,
	GRand       *rng
){
	g_autoptr(GPtrArray) shots = NULL;
	guint index;

	g_return_val_if_fail(dir != NULL, NULL);

	shots = lf_screenshots_list(dir);
	if (shots->len == 0)
		return NULL;
	index = rng != NULL ? (guint)g_rand_int_range(rng, 0, (gint32)shots->len) :
	        (guint)g_random_int_range(0, (gint32)shots->len);
	return g_strdup((const gchar *)g_ptr_array_index(shots, index));
}

/* the loaded save's thumbnail, else the newest screenshot (lf_screenshots_list() order) */
gchar *
lf_screenshots_pick_for(
	const gchar *dir,
	const gchar *save_thumbnail
){
	g_autoptr(GPtrArray) shots = NULL;

	g_return_val_if_fail(dir != NULL, NULL);

	if (save_thumbnail != NULL && g_file_test(save_thumbnail, G_FILE_TEST_IS_REGULAR))
		return g_strdup(save_thumbnail);
	shots = lf_screenshots_list(dir);
	if (shots->len == 0)
		return NULL;
	return g_strdup((const gchar *)g_ptr_array_index(shots, 0));
}

gchar *
lf_save_thumbnail_path(
	const gchar *save_dir,
	const gchar *slot
){
	g_autofree gchar *name = NULL;

	g_return_val_if_fail(save_dir != NULL && slot != NULL, NULL);

	name = g_strdup_printf("%s.png", slot);
	return g_build_filename(save_dir, name, NULL);
}

/*
 * lf_save_thumbnail_write:
 * The middle 16:10 part of the frame, scaled; raylib picks the format
 * by the extension, so the temporary file ends in ".png" too.
 */
gboolean
lf_save_thumbnail_write(
	GrlImage     *frame,
	const gchar  *path,
	GError      **error
){
	g_autoptr(GrlImage) copy = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *temp = NULL;
	GrlRectangle crop;
	gdouble aspect;
	gint width;
	gint height;
	gint saved;

	g_return_val_if_fail(GRL_IS_IMAGE(frame), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	width = grl_image_get_width(frame);
	height = grl_image_get_height(frame);
	if (!grl_image_is_valid(frame) || width <= 0 || height <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the frame for %s is empty", path);
		return FALSE;
	}

	/* --- the middle at 16:10 --- */
	aspect = (gdouble)LF_SAVE_THUMBNAIL_WIDTH / (gdouble)LF_SAVE_THUMBNAIL_HEIGHT;
	crop.x = 0.0f;
	crop.y = 0.0f;
	crop.width = (gfloat)width;
	crop.height = (gfloat)height;
	if ((gdouble)width / (gdouble)height > aspect) {
		crop.width = (gfloat)MAX((gint)((gdouble)height * aspect + 0.5), 1);
		crop.x = (gfloat)((width - (gint)crop.width) / 2);
	} else {
		crop.height = (gfloat)MAX((gint)((gdouble)width / aspect + 0.5), 1);
		crop.y = (gfloat)((height - (gint)crop.height) / 2);
	}
	copy = grl_image_copy(frame);
	if (copy == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot copy the frame for %s", path);
		return FALSE;
	}
	grl_image_crop(copy, &crop);
	grl_image_resize(copy, LF_SAVE_THUMBNAIL_WIDTH, LF_SAVE_THUMBNAIL_HEIGHT);

	/* --- written beside, then renamed over --- */
	dir = g_path_get_dirname(path);
	if (g_mkdir_with_parents(dir, 0755) != 0) {
		saved = errno;
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create %s: %s", dir, g_strerror(saved));
		return FALSE;
	}
	temp = g_strdup_printf("%s.tmp.png", path);
	if (!grl_image_export(copy, temp)) {
		g_unlink(temp);
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot write %s", temp);
		return FALSE;
	}
	if (g_rename(temp, path) != 0) {
		saved = errno;
		g_unlink(temp);
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot rename %s to %s: %s", temp, path,
		            g_strerror(saved));
		return FALSE;
	}
	return TRUE;
}

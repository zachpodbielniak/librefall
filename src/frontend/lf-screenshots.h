/*
 * lf-screenshots.h - the player's screenshots, the gallery, loading
 * screens and save thumbnails
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  The `screenshot` action (F11) writes the frame as a
 * PNG into the profile's screenshots directory
 * (lf_profile_get_screenshots_dir()); the gallery lists them newest
 * first, loading screens show one of them, and every save from the
 * windowed game gets a small `<slot>.png` thumbnail of the world beside
 * it (#LfSaveGame removes it with the slot), shown by the load window.
 * The capture is the presentation's (#LfGame); everything here is
 * GPU-free.  See docs/frontend/screenshots.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SCREENSHOTS_H
#define LF_SCREENSHOTS_H

#include <glib-object.h>
#include <graylib.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_SAVE_THUMBNAIL_WIDTH:
 *
 * A save thumbnail's width in pixels.
 */
#define LF_SAVE_THUMBNAIL_WIDTH (160)

/**
 * LF_SAVE_THUMBNAIL_HEIGHT:
 *
 * A save thumbnail's height in pixels (Daggerfall's 16:10).
 */
#define LF_SAVE_THUMBNAIL_HEIGHT (100)

/**
 * lf_screenshots_get_dir:
 *
 * Returns: (transfer full): the active profile's screenshots directory
 */
gchar *
lf_screenshots_get_dir(void);

/**
 * lf_screenshots_new_path:
 * @dir: a screenshots directory
 * @when: (nullable): the time to name it by, %NULL for now (local time)
 *
 * A free file name in @dir: `librefall-YYYYmmdd-HHMMSS.png`, with `-2`,
 * `-3` ... when that exists.  Nothing is created.
 *
 * Returns: (transfer full): the path
 */
gchar *
lf_screenshots_new_path(
	const gchar *dir,
	GDateTime   *when
);

/**
 * lf_screenshots_list:
 * @dir: a screenshots directory
 *
 * Every `.png` file in @dir (not its subdirectories), newest first (by
 * modification time, then name).  A missing directory has none.
 *
 * Returns: (transfer full) (element-type utf8): the paths
 */
GPtrArray *
lf_screenshots_list(const gchar *dir);

/**
 * lf_screenshots_pick:
 * @dir: a screenshots directory
 * @rng: (nullable): the random source, %NULL for g_random_int()
 *
 * One screenshot for a loading screen.
 *
 * Returns: (transfer full) (nullable): a path, %NULL when there are none
 */
gchar *
lf_screenshots_pick(
	const gchar *dir,
	GRand       *rng
);

/**
 * lf_screenshots_pick_for:
 * @dir: a screenshots directory
 * @save_thumbnail: (nullable): the thumbnail of the save being loaded
 *   (lf_save_thumbnail_path()), %NULL for a new game
 *
 * G7 (U8.6): the loading screen's picture, chosen for that screen rather
 * than at random: loading a save shows where that save was made (its
 * thumbnail, when the file exists); otherwise the newest screenshot.
 *
 * Returns: (transfer full) (nullable): a path, %NULL when there is none
 */
gchar *
lf_screenshots_pick_for(
	const gchar *dir,
	const gchar *save_thumbnail
);

/**
 * lf_save_thumbnail_path:
 * @save_dir: a save directory
 * @slot: a slot name
 *
 * Returns: (transfer full): `<save_dir>/<slot>.png`
 */
gchar *
lf_save_thumbnail_path(
	const gchar *save_dir,
	const gchar *slot
);

/**
 * lf_save_thumbnail_write:
 * @frame: the captured frame (any size; it is not changed)
 * @path: the thumbnail's path
 * @error: return location for a #GError
 *
 * Scales a copy of @frame to %LF_SAVE_THUMBNAIL_WIDTH x
 * %LF_SAVE_THUMBNAIL_HEIGHT (the middle of the frame at 16:10, cropped
 * from the sides or the top and bottom) and writes it as a PNG through
 * a temporary file renamed over @path.
 *
 * Returns: %TRUE on success; %FALSE with %LF_ERROR_INVALID_DATA for an
 *   empty frame or %LF_ERROR_IO
 */
gboolean
lf_save_thumbnail_write(
	GrlImage     *frame,
	const gchar  *path,
	GError      **error
);

G_END_DECLS

#endif /* LF_SCREENSHOTS_H */

/*
 * lf-photo.h - photo mode: libregnum's LrgPhotoMode over a session
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.5 (docs/photo/00_index.org).  #LfPhoto is the game's
 * side of #LrgPhotoMode: it implements #LrgPhotoHost for a session
 * (freeze the simulation, hide the HUD, override the hour of the day
 * and the weather, anchor the camera at the player, describe the world
 * in the photo's metadata), pushes the photo.* options into the mode,
 * answers the camera's collision query with the session's collision
 * world, and holds the panel's rows (what each shows, what a step
 * changes, what Enter does) so the window glue (lf-game-photo.c) only
 * draws them and maps keys, the pointer and the pad onto them.
 *
 * Freezing the world.  Offline, entering photo mode stops the session
 * (the game holds it as it does behind a window) and leaving resumes
 * it.  Online (the M16 servers: lf_photo_set_can_freeze (FALSE)) the
 * world cannot stop for one player: the freeze is refused, so photo
 * mode only detaches the camera from the player (who stands still,
 * the input is not his) and the world runs on.  Either way the hour
 * and the weather overrides are put back on exit.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PHOTO_H
#define LF_PHOTO_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "config/lf-config.h"
#include "session/lf-session.h"
#include "entity/lf-player-body.h"

G_BEGIN_DECLS

/**
 * LF_PHOTO_FILENAME_PREFIX:
 *
 * What the photos' file names start with: "librefall-photo_<time>_<n>.png"
 * (screenshots of the screenshot action are "librefall-<time>.png").
 */
#define LF_PHOTO_FILENAME_PREFIX "librefall-photo"

/**
 * LF_PHOTO_MAX_CAPTURE_SIDE:
 *
 * The longest side a photo may have in pixels: every GL implementation
 * the game runs on takes textures this big.
 */
#define LF_PHOTO_MAX_CAPTURE_SIDE (8192)

/**
 * LfPhotoRow:
 * @LF_PHOTO_ROW_CAMERA: free camera or orbit round the player
 * @LF_PHOTO_ROW_FOV: field of view
 * @LF_PHOTO_ROW_ROLL: camera roll
 * @LF_PHOTO_ROW_DOF: depth of field on or off
 * @LF_PHOTO_ROW_FOCUS: focus distance (Enter focuses on the player)
 * @LF_PHOTO_ROW_APERTURE: f-number
 * @LF_PHOTO_ROW_PRESET: colour grading preset
 * @LF_PHOTO_ROW_EXPOSURE: exposure in stops
 * @LF_PHOTO_ROW_CONTRAST: contrast
 * @LF_PHOTO_ROW_SATURATION: saturation
 * @LF_PHOTO_ROW_VIGNETTE: vignette
 * @LF_PHOTO_ROW_GRAIN: film grain
 * @LF_PHOTO_ROW_LUT: lookup table (none or one of M14's looks)
 * @LF_PHOTO_ROW_TIME: hour of the day (when the world has a clock)
 * @LF_PHOTO_ROW_WEATHER: weather (when the world offers a choice)
 * @LF_PHOTO_ROW_FRAME: frame baked into the photo
 * @LF_PHOTO_ROW_GRID: composition grid of the preview
 * @LF_PHOTO_ROW_HUD: the game's HUD shown or hidden
 * @LF_PHOTO_ROW_SCALE: supersampling of the photo
 * @LF_PHOTO_ROW_TIMER: self timer
 * @LF_PHOTO_ROW_RESET: reset the look and the lens (a button)
 * @LF_PHOTO_ROW_SHOOT: take the photo (a button)
 * @LF_PHOTO_ROW_EXIT: leave photo mode (a button)
 * @LF_PHOTO_ROW_POSE: the third-person body's pose (gaps G10; #LfBodyPose);
 *   appended (values are append-only) but listed after the weather row
 *
 * The rows of the photo panel.  lf_photo_list_rows() gives them in the
 * panel's order: the order of the values, except that the pose row comes
 * right after the weather row.
 */
typedef enum {
	LF_PHOTO_ROW_CAMERA,
	LF_PHOTO_ROW_FOV,
	LF_PHOTO_ROW_ROLL,
	LF_PHOTO_ROW_DOF,
	LF_PHOTO_ROW_FOCUS,
	LF_PHOTO_ROW_APERTURE,
	LF_PHOTO_ROW_PRESET,
	LF_PHOTO_ROW_EXPOSURE,
	LF_PHOTO_ROW_CONTRAST,
	LF_PHOTO_ROW_SATURATION,
	LF_PHOTO_ROW_VIGNETTE,
	LF_PHOTO_ROW_GRAIN,
	LF_PHOTO_ROW_LUT,
	LF_PHOTO_ROW_TIME,
	LF_PHOTO_ROW_WEATHER,
	LF_PHOTO_ROW_FRAME,
	LF_PHOTO_ROW_GRID,
	LF_PHOTO_ROW_HUD,
	LF_PHOTO_ROW_SCALE,
	LF_PHOTO_ROW_TIMER,
	LF_PHOTO_ROW_RESET,
	LF_PHOTO_ROW_SHOOT,
	LF_PHOTO_ROW_EXIT,
	/* gaps (G10) */
	LF_PHOTO_ROW_POSE
} LfPhotoRow;

/**
 * LF_PHOTO_ROW_COUNT:
 *
 * The number of #LfPhotoRow values.
 */
#define LF_PHOTO_ROW_COUNT (24)

GType lf_photo_row_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PHOTO_ROW (lf_photo_row_get_type())

#define LF_TYPE_PHOTO (lf_photo_get_type())

G_DECLARE_FINAL_TYPE(LfPhoto, lf_photo, LF, PHOTO, GObject)

/**
 * lf_photo_new:
 * @config: (nullable): the options (photo.*), %NULL for the defaults
 *
 * A photo mode over no session (tests, tools): the host methods find no
 * world, so only the camera, the look and the capture work.
 *
 * Returns: (transfer full): a new #LfPhoto
 */
LfPhoto *
lf_photo_new(LfConfig *config);

/**
 * lf_photo_new_for_session:
 * @session: the session
 *
 * The session's photo mode (made once, kept as the session's data, the
 * session's options).  It never changes anything until entered.
 *
 * Returns: (transfer none): the #LfPhoto of @session
 */
LfPhoto *
lf_photo_new_for_session(LfSession *session);

/**
 * lf_photo_get_for_session:
 * @session: the session
 *
 * Returns: (transfer none) (nullable): the #LfPhoto of @session, or
 *   %NULL when lf_photo_new_for_session() was not called for it
 */
LfPhoto *
lf_photo_get_for_session(LfSession *session);

/**
 * lf_photo_get_mode: (skip)
 * @self: an #LfPhoto
 *
 * Returns: (transfer none): the libregnum photo mode (look, lens,
 *   camera, capture, timer)
 */
LrgPhotoMode *
lf_photo_get_mode(LfPhoto *self);

/**
 * lf_photo_default_directory:
 *
 * Returns: (transfer full): the user's pictures directory plus
 *   "librefall" (the home directory's "Pictures" when the desktop names
 *   none)
 */
gchar *
lf_photo_default_directory(void);

/**
 * lf_photo_get_directory:
 * @self: an #LfPhoto
 *
 * Returns: (transfer full): where photos are written: photo.directory,
 *   or lf_photo_default_directory() when it is empty
 */
gchar *
lf_photo_get_directory(LfPhoto *self);

/**
 * lf_photo_apply_config:
 * @self: an #LfPhoto
 *
 * Pushes photo.directory, photo.capture-scale, photo.grid, photo.timer
 * and photo.freeze-world into the mode (done by lf_photo_enter(); call
 * it after changing an option while the mode is entered).
 */
void
lf_photo_apply_config(LfPhoto *self);

/**
 * lf_photo_get_choices_file:
 * @self: an #LfPhoto
 *
 * Returns: (nullable): the YAML file the panel's look, lens and frame
 *   are kept in between runs (the active profile's
 *   photo.yaml for a session's photo mode), %NULL for none
 */
const gchar *
lf_photo_get_choices_file(LfPhoto *self);

/**
 * lf_photo_set_choices_file:
 * @self: an #LfPhoto
 * @path: (nullable): the file, %NULL to keep nothing
 *
 * Sets where the panel's choices are kept: read on the next entering
 * (once per file), written on every leaving.  A missing file changes
 * nothing; a broken one is reported and changes nothing.
 */
void
lf_photo_set_choices_file(
	LfPhoto     *self,
	const gchar *path
);

/**
 * lf_photo_get_can_freeze:
 * @self: an #LfPhoto
 *
 * Returns: whether this world may be stopped (default %TRUE)
 */
gboolean
lf_photo_get_can_freeze(LfPhoto *self);

/**
 * lf_photo_set_can_freeze:
 * @self: an #LfPhoto
 * @can_freeze: %FALSE for a world that cannot stop (an online session)
 *
 * The online seam: a networked session sets %FALSE, then entering photo
 * mode only detaches the camera.  Also false when photo.freeze-world is
 * off.
 */
void
lf_photo_set_can_freeze(
	LfPhoto  *self,
	gboolean  can_freeze
);

/**
 * lf_photo_is_active:
 * @self: an #LfPhoto
 *
 * Returns: whether photo mode is entered
 */
gboolean
lf_photo_is_active(LfPhoto *self);

/**
 * lf_photo_is_frozen:
 * @self: an #LfPhoto
 *
 * Returns: whether photo mode holds the simulation (the game does not
 *   step the session)
 */
gboolean
lf_photo_is_frozen(LfPhoto *self);

/**
 * lf_photo_is_hud_hidden:
 * @self: an #LfPhoto
 *
 * Returns: whether the game's HUD is hidden (entered and photo.hide-hud,
 *   or the panel's HUD row, say so)
 */
gboolean
lf_photo_is_hud_hidden(LfPhoto *self);

/**
 * lf_photo_enter: (skip)
 * @self: an #LfPhoto
 * @camera: (nullable): the camera the player sees now: the photo camera
 *   starts there
 * @error: (nullable): a location for an error
 *
 * Enters photo mode: applies the options, starts the camera at
 * @camera, anchors it at the player with the photo.max-distance limit
 * and (with photo.collision) the session's collision world, asks the
 * session to freeze (see the top of this file), hides the HUD.
 *
 * Returns: %TRUE when entered; %FALSE with %LRG_PHOTO_MODE_ERROR_ALREADY_ACTIVE
 */
gboolean
lf_photo_enter(
	LfPhoto      *self,
	LrgCamera3D  *camera,
	GError      **error
);

/**
 * lf_photo_exit:
 * @self: an #LfPhoto
 *
 * Leaves photo mode: the world resumes, the HUD returns, the hour and
 * the weather are put back.  The look, lens, frame and grid stay for the
 * next time.
 */
void
lf_photo_exit(LfPhoto *self);

/**
 * lf_photo_update:
 * @self: an #LfPhoto
 * @delta: seconds of this presented frame
 *
 * The camera's smoothing, the self timer, the dissolving "photo taken"
 * flash.  Safe to call while not entered.
 */
void
lf_photo_update(
	LfPhoto *self,
	gdouble  delta
);

/**
 * lf_photo_get_flash:
 * @self: an #LfPhoto
 *
 * Returns: 0 to 1, the brightness of the shutter flash that fades after
 *   a photo
 */
gdouble
lf_photo_get_flash(LfPhoto *self);

/**
 * lf_photo_get_message:
 * @self: an #LfPhoto
 *
 * Returns: (transfer none) (nullable): the line the panel shows under
 *   the buttons (where the last photo was saved, or why it was not)
 */
const gchar *
lf_photo_get_message(LfPhoto *self);

/**
 * lf_photo_get_last_path:
 * @self: an #LfPhoto
 *
 * Gaps (G10): the last photo as it was written, after photo.format turned
 * libregnum's PNG into a JPEG or a WebP.
 *
 * Returns: (transfer none) (nullable): its path, %NULL before the first
 */
const gchar *
lf_photo_get_last_path(LfPhoto *self);

/**
 * lf_photo_finish_capture:
 * @self: an #LfPhoto
 * @image: the rendered photo
 * @error: (nullable): a location for an error
 *
 * Finishes the capture the mode asked for (see
 * lrg_photo_mode_finish_capture()): the frame is baked, the PNG
 * written under lf_photo_get_directory() (then turned into a JPEG or a
 * WebP by photo.format, gaps) and the panel's message set.
 * The look was already drawn through the shaders by the game window.
 *
 * Returns: (transfer full): the path, or %NULL with @error set
 */
gchar *
lf_photo_finish_capture(
	LfPhoto  *self,
	GrlImage *image,
	GError  **error
);

/**
 * lf_photo_abort_capture:
 * @self: an #LfPhoto
 * @why: what went wrong
 *
 * The window could not render the photo: the request is dropped and
 * @why becomes the panel's message.
 */
void
lf_photo_abort_capture(
	LfPhoto     *self,
	const gchar *why
);

/**
 * lf_photo_get_lut_count:
 *
 * Returns: the number of choices of the LUT row: none, then M14's eight
 *   built-in looks (dawn, day, dusk, night, rain, snow, fog, dungeon)
 */
guint
lf_photo_get_lut_count(void);

/**
 * lf_photo_get_lut_label:
 * @index: 0 for none, 1 and up for a look
 *
 * Returns: (transfer none): the label
 */
const gchar *
lf_photo_get_lut_label(guint index);

/**
 * lf_photo_get_lut_index:
 * @self: an #LfPhoto
 *
 * Returns: the index of the look's lookup table
 */
guint
lf_photo_get_lut_index(LfPhoto *self);

/**
 * lf_photo_set_lut_index:
 * @self: an #LfPhoto
 * @index: 0 for none, 1 and up for a look (taken modulo the count)
 *
 * Sets the look's lookup table to one of M14's built-in tables.
 */
void
lf_photo_set_lut_index(
	LfPhoto *self,
	guint    index
);

/**
 * lf_photo_get_pose:
 * @self: an #LfPhoto
 *
 * Gaps (G10): the pose the third-person body takes while photo mode is
 * active (the Pose row); %LF_BODY_POSE_STAND otherwise.  The body feature
 * reads it every frame (lf_player_body_set_pose()).
 *
 * Returns: the pose
 */
LfBodyPose
lf_photo_get_pose(LfPhoto *self);

/**
 * lf_photo_set_pose:
 * @self: an #LfPhoto
 * @pose: the pose
 */
void
lf_photo_set_pose(
	LfPhoto    *self,
	LfBodyPose  pose
);

/**
 * lf_photo_list_rows:
 * @self: an #LfPhoto
 * @out_rows: (out caller-allocates) (array fixed-size=23): the rows
 *   to show, in order
 *
 * The rows the panel offers now: the time row only when the world has a
 * clock, the weather row when it offers a choice, the focus and aperture
 * rows only with the depth of field on.
 *
 * Returns: the number of rows written
 */
guint
lf_photo_list_rows(
	LfPhoto    *self,
	LfPhotoRow *out_rows
);

/**
 * lf_photo_row_get_label:
 * @row: a row
 *
 * Returns: (transfer none): what the row is called
 */
const gchar *
lf_photo_row_get_label(LfPhotoRow row);

/**
 * lf_photo_row_is_button:
 * @row: a row
 *
 * Returns: whether the row is a button (Enter does something, there is
 *   no value to step)
 */
gboolean
lf_photo_row_is_button(LfPhotoRow row);

/**
 * lf_photo_row_get_value:
 * @self: an #LfPhoto
 * @row: a row
 *
 * Returns: (transfer full): the row's value as the panel shows it
 *   ("Noir", "+0.25 EV", "x2 (3840 x 2160)"; empty for a button)
 */
gchar *
lf_photo_row_get_value(
	LfPhoto    *self,
	LfPhotoRow  row
);

/**
 * lf_photo_row_step:
 * @self: an #LfPhoto
 * @row: a row
 * @direction: -1 for less (left), 1 for more (right)
 * @fast: a larger step (Run held)
 *
 * Steps the row's value; a row of choices cycles, a number is limited to
 * its range.
 *
 * Returns: %TRUE when the row changed (or is a toggle or a choice)
 */
gboolean
lf_photo_row_step(
	LfPhoto    *self,
	LfPhotoRow  row,
	gint        direction,
	gboolean    fast
);

/**
 * lf_photo_row_activate:
 * @self: an #LfPhoto
 * @row: a row
 *
 * Enter on a row: the buttons act (reset, take the photo, leave), the
 * focus row focuses on the player, a choice or a toggle steps on.
 *
 * Returns: %TRUE when something happened
 */
gboolean
lf_photo_row_activate(
	LfPhoto    *self,
	LfPhotoRow  row
);

G_END_DECLS

#endif /* LF_PHOTO_H */

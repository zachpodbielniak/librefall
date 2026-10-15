/*
 * lf-video-player.h - plays a VID cinematic or an FLC animation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); implemented by U4.8 (m4-video) on the VID and FLC
 * readers (lf-vid-file.h, lf-flc-file.h; Daggerfall Unity's VidFile and
 * FlcFile, MIT).  Decoding and timing are GPU-free (tests step it
 * headless); drawing uploads the current frame into a graylib texture
 * and the VID's 8-bit 11025 Hz PCM, laid out on the frame clock and
 * upsampled to 44100 Hz, plays through a graylib audio stream.  See
 * docs/design/m4-contract.org and docs/media/video.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_VIDEO_PLAYER_H
#define LF_VIDEO_PLAYER_H

#include <glib-object.h>

#include "lf-types.h"
#include "vfs/lf-vfs.h"

G_BEGIN_DECLS

#define LF_TYPE_VIDEO_PLAYER (lf_video_player_get_type())
G_DECLARE_FINAL_TYPE(LfVideoPlayer, lf_video_player, LF, VIDEO_PLAYER, GObject)

/**
 * lf_video_player_new_from_bytes:
 * @bytes: the file's bytes
 * @name: the file name; ".VID" or ".FLC"/".FLI" (any case) picks the
 *   decoder
 * @error: return location for a #GError
 *
 * Opens a cinematic at its first frame.  (U4.8)
 *
 * Returns: (transfer full) (nullable): the player, or %NULL with
 *   %LF_ERROR_INVALID_DATA (a malformed file) or %LF_ERROR_UNSUPPORTED
 *   (another extension)
 */
LfVideoPlayer *
lf_video_player_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
);

/**
 * lf_video_player_new_from_vfs:
 * @vfs: the data files (ARENA2 and mod overlays)
 * @name: a file name such as "ANIM0000.VID" (case-insensitive)
 * @error: return location for a #GError
 *
 * Reads @name through @vfs and opens it.  (U4.8)
 *
 * Returns: (transfer full) (nullable): the player, or %NULL with
 *   %LF_ERROR_NOT_FOUND when the file is missing
 */
LfVideoPlayer *
lf_video_player_new_from_vfs(
	LfVfs        *vfs,
	const gchar  *name,
	GError      **error
);

/**
 * lf_video_player_get_name:
 * @self: an #LfVideoPlayer
 *
 * Returns: (transfer none): the file name it was opened with
 */
const gchar *
lf_video_player_get_name(LfVideoPlayer *self);

/**
 * lf_video_player_get_size:
 * @self: an #LfVideoPlayer
 * @width: (out) (optional): frame width in pixels
 * @height: (out) (optional): frame height in pixels
 */
void
lf_video_player_get_size(
	LfVideoPlayer *self,
	guint         *width,
	guint         *height
);

/**
 * lf_video_player_get_duration:
 * @self: an #LfVideoPlayer
 *
 * Returns: the length in seconds  (U4.8)
 */
gdouble
lf_video_player_get_duration(LfVideoPlayer *self);

/**
 * lf_video_player_get_position:
 * @self: an #LfVideoPlayer
 *
 * Returns: seconds played
 */
gdouble
lf_video_player_get_position(LfVideoPlayer *self);

/**
 * lf_video_player_get_frame_index:
 * @self: an #LfVideoPlayer
 *
 * Returns: the frame shown, 0-based
 */
guint
lf_video_player_get_frame_index(LfVideoPlayer *self);

/**
 * lf_video_player_advance:
 * @self: an #LfVideoPlayer
 * @dt: seconds to play
 *
 * Moves the playback position, decoding every frame passed (VID frames
 * are deltas of the previous one).  GPU-free.  (U4.8)
 *
 * Returns: %TRUE when another frame became current
 */
gboolean
lf_video_player_advance(
	LfVideoPlayer *self,
	gdouble        dt
);

/**
 * lf_video_player_get_frame_rgba:
 * @self: an #LfVideoPlayer
 *
 * Returns: (transfer none) (nullable): the current frame as RGBA bytes
 *   (width x height x 4), %NULL before the first decode  (U4.8)
 */
GBytes *
lf_video_player_get_frame_rgba(LfVideoPlayer *self);

/**
 * lf_video_player_is_finished:
 * @self: an #LfVideoPlayer
 *
 * Returns: whether the last frame's time has passed or it was skipped
 */
gboolean
lf_video_player_is_finished(LfVideoPlayer *self);

/**
 * lf_video_player_skip:
 * @self: an #LfVideoPlayer
 *
 * Ends playback at once (any key or click in the intro).
 */
void
lf_video_player_skip(LfVideoPlayer *self);

/**
 * lf_video_player_was_skipped:
 * @self: an #LfVideoPlayer
 *
 * Returns: whether lf_video_player_skip() ended it
 */
gboolean
lf_video_player_was_skipped(LfVideoPlayer *self);

/**
 * lf_video_player_draw:
 * @self: an #LfVideoPlayer
 * @screen_width: the window's width in pixels
 * @screen_height: the window's height in pixels
 *
 * Presentation: uploads the current frame when it changed and draws it
 * centred with its aspect ratio kept on a black screen.  (U4.8)
 */
void
lf_video_player_draw(
	LfVideoPlayer *self,
	gint           screen_width,
	gint           screen_height
);

/**
 * lf_video_player_update_audio:
 * @self: an #LfVideoPlayer
 * @volume: 0 .. 1 (`audio.sfx-volume` x `audio.master-volume`)
 *
 * Presentation: keeps the VID's sound stream fed up to the playback
 * position and resynchronises it when it drifts from the picture
 * (silence for FLC; finished or skipped players close the stream);
 * without an audio device it does nothing.  (U4.8)
 */
void
lf_video_player_update_audio(
	LfVideoPlayer *self,
	gfloat         volume
);

/**
 * lf_video_player_release_gpu:
 * @self: an #LfVideoPlayer
 *
 * Presentation: drops the frame texture and the sound stream while the
 * window's context exists.  (U4.8)
 */
void
lf_video_player_release_gpu(LfVideoPlayer *self);

G_END_DECLS

#endif /* LF_VIDEO_PLAYER_H */

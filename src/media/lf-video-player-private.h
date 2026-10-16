/*
 * lf-video-player-private.h - LfVideoPlayer internals for tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U4.8 (m4-video).  The GPU- and device-free parts of the presentation
 * (the letterbox rectangle, the resampled sound timeline and the audio
 * resynchronisation rule), exposed so the hermetic tests can check them
 * without a window or an audio device.  Not installed, not introspected.
 */

#ifndef LF_VIDEO_PLAYER_PRIVATE_H
#define LF_VIDEO_PLAYER_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* output rate of the sound stream: 4x the VID's 11025 Hz */
#define LF_VIDEO_AUDIO_RATE     (44100)

/* output samples per VID sample (44100 / 11025) */
#define LF_VIDEO_AUDIO_UPSAMPLE (4)

/*
 * samples per stream buffer; LrgProceduralAudio's buffer size, so
 * raising raylib's default sub-buffer to it never starves the
 * procedural streams (they always write this many frames)
 */
#define LF_VIDEO_AUDIO_BUFFER   (4096)

/*
 * the drift (seconds) between the sound being heard and the picture
 * past which the sound cursor jumps back to the picture
 */
#define LF_VIDEO_AUDIO_MAX_DRIFT (0.25)

/*
 * lf_video_player_compute_rect:
 * The frame's rectangle on the screen, centred (the letterbox or
 * pillarbox).  @scale 0 (or less): the largest rectangle of the frame's
 * aspect ratio that fits; @scale > 0: the frame at that scale (screen
 * pixels per frame pixel), the UI's scale, so the cinematics match the
 * title and character creation art, shrunk to fit when larger than the
 * screen.  @rect receives x, y, width, height in screen pixels.
 * Returns FALSE (and a zero rect) for an empty frame or screen.
 */
gboolean
lf_video_player_compute_rect(
	guint   frame_width,
	guint   frame_height,
	gint    screen_width,
	gint    screen_height,
	gfloat  scale,
	gfloat *rect
);

/*
 * lf_video_player_draw_scaled:
 * lf_video_player_draw() at @scale (see lf_video_player_compute_rect()).
 */
void
lf_video_player_draw_scaled(
	LfVideoPlayer *self,
	gint           screen_width,
	gint           screen_height,
	gfloat         scale
);

/*
 * lf_video_player_get_audio_length:
 * Length of the sound timeline in output samples (LF_VIDEO_AUDIO_RATE):
 * 0 for FLC and silent VIDs.
 */
gsize
lf_video_player_get_audio_length(LfVideoPlayer *self);

/*
 * lf_video_player_read_audio:
 * Fills @out with @count signed 16-bit samples of the timeline starting
 * at output sample @offset (linear interpolation of the 8-bit 11025 Hz
 * PCM); past the end it writes silence.  Returns how many of the
 * samples lay inside the timeline.
 */
gsize
lf_video_player_read_audio(
	LfVideoPlayer *self,
	gsize          offset,
	gint16        *out,
	gsize          count
);

/*
 * lf_video_player_sync_audio_cursor:
 * The stream rule: @cursor is the next output sample to queue and
 * @queued how many samples sit in the stream's buffers ahead of the
 * one heard.  When what is heard drifts more than
 * LF_VIDEO_AUDIO_MAX_DRIFT from @position (a stall, a pause, a skipped
 * frame burst), returns the cursor that matches @position; otherwise
 * @cursor unchanged.
 */
gsize
lf_video_player_sync_audio_cursor(
	gsize   cursor,
	gsize   queued,
	gdouble position
);

/*
 * lf_video_player_get_frame_start:
 * Seconds from the start at which @frame becomes current; the frame
 * count gives the duration.
 */
gdouble
lf_video_player_get_frame_start(
	LfVideoPlayer *self,
	guint          frame
);

/*
 * lf_video_player_get_frame_count:
 * Frames played (FLC: without the ring frame).
 */
guint
lf_video_player_get_frame_count(LfVideoPlayer *self);

G_END_DECLS

#endif /* LF_VIDEO_PLAYER_PRIVATE_H */

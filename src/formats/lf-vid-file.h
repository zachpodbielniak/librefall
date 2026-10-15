/*
 * lf-vid-file.h - Daggerfall *.VID cinematic reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_VID_FILE_H
#define LF_VID_FILE_H

#include <gio/gio.h>
#include "lf-types.h"
#include "formats/lf-palette.h"
#include "formats/lf-indexed-image.h"

G_BEGIN_DECLS

/**
 * LF_VID_SAMPLE_RATE:
 *
 * Sample rate of the audio interleaved in every VID file, in Hz.
 * Samples are mono, unsigned 8-bit PCM.
 */
#define LF_VID_SAMPLE_RATE (11025)

/**
 * LF_VID_MIN_FRAME_SAMPLES:
 *
 * The shortest audio block Daggerfall plays alongside a frame.  A
 * frame's duration is the length of the audio block that precedes it,
 * but never less than this many samples (DFU's minFrameDelay, which
 * keeps the ends of ANIM0000.VID and ANIM0005.VID from speeding up).
 */
#define LF_VID_MIN_FRAME_SAMPLES (740)

#define LF_TYPE_VID_FILE (lf_vid_file_get_type())

G_DECLARE_FINAL_TYPE(LfVidFile, lf_vid_file, LF, VID_FILE, GObject)

/**
 * LfVidFile:
 *
 * A Daggerfall VID cinematic (ANIM0000.VID .. ANIM0015.VID, DAG2.VID):
 * a 15-byte header, a 6-bit palette and a stream of interleaved blocks
 * (RLE video key frames, RLE delta frames, unsigned 8-bit PCM audio and
 * occasional replacement palettes).
 *
 * The whole stream is walked and validated when the file is opened, so
 * a successfully opened file can decode every frame.  Frames are delta
 * coded: lf_vid_file_decode_frame() replays the stream from the start
 * (or continues from the last decoded frame when moving forward), so
 * sequential decoding is cheap and random access is linear.  The
 * decoder state lives in the object; an #LfVidFile must not be shared
 * between threads.
 *
 * Ported from Daggerfall Unity's VidFile (MIT).
 */

/**
 * lf_vid_file_new_from_bytes:
 * @bytes: the VID file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the cinematic, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the header, palette or any block is
 *   malformed
 */
LfVidFile *
lf_vid_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_vid_file_new_from_file:
 * @path: path to a VID file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the cinematic, or %NULL
 */
LfVidFile *
lf_vid_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_vid_file_get_width:
 * @self: an #LfVidFile
 *
 * Returns: frame width in pixels (320 or 256)
 */
guint
lf_vid_file_get_width(LfVidFile *self);

/**
 * lf_vid_file_get_height:
 * @self: an #LfVidFile
 *
 * Returns: frame height in pixels (200)
 */
guint
lf_vid_file_get_height(LfVidFile *self);

/**
 * lf_vid_file_get_frame_count:
 * @self: an #LfVidFile
 *
 * Returns: the number of video frames actually present in the stream
 */
guint
lf_vid_file_get_frame_count(LfVidFile *self);

/**
 * lf_vid_file_get_header_frame_count:
 * @self: an #LfVidFile
 *
 * Returns: the frame count stored in the header, which can differ from
 *   lf_vid_file_get_frame_count()
 */
guint
lf_vid_file_get_header_frame_count(LfVidFile *self);

/**
 * lf_vid_file_get_global_delay:
 * @self: an #LfVidFile
 *
 * Returns: the header's global delay field (unused for playback timing;
 *   see lf_vid_file_get_frame_duration())
 */
guint
lf_vid_file_get_global_delay(LfVidFile *self);

/**
 * lf_vid_file_get_frame_delay:
 * @self: an #LfVidFile
 * @frame: a frame index
 *
 * Returns: the raw delay field of the video block for @frame, or 0
 */
guint
lf_vid_file_get_frame_delay(
	LfVidFile *self,
	guint      frame
);

/**
 * lf_vid_file_get_frame_duration:
 * @self: an #LfVidFile
 * @frame: a frame index
 *
 * How long @frame stays on screen: the length of the most recent audio
 * block divided by %LF_VID_SAMPLE_RATE, but at least
 * %LF_VID_MIN_FRAME_SAMPLES samples (DFU's timing rule).
 *
 * Returns: the duration in seconds, or 0.0 for an invalid @frame
 */
gdouble
lf_vid_file_get_frame_duration(
	LfVidFile *self,
	guint      frame
);

/**
 * lf_vid_file_get_duration:
 * @self: an #LfVidFile
 *
 * Returns: the sum of every frame duration, in seconds
 */
gdouble
lf_vid_file_get_duration(LfVidFile *self);

/**
 * lf_vid_file_get_frame_palette:
 * @self: an #LfVidFile
 * @frame: a frame index
 *
 * Returns: (transfer none) (nullable): the palette in effect for
 *   @frame (the header palette unless a palette block replaced it), or
 *   %NULL for an invalid @frame
 */
LfPalette *
lf_vid_file_get_frame_palette(
	LfVidFile *self,
	guint      frame
);

/**
 * lf_vid_file_decode_frame:
 * @self: an #LfVidFile
 * @frame: a frame index
 * @error: return location for a #GError
 *
 * Decodes @frame into a top-down indexed image.  Delta frames are
 * applied on top of the previous frame; the first frame starts from an
 * all-zero buffer.
 *
 * Returns: (transfer full) (nullable): the frame, or %NULL with
 *   %LF_ERROR_NOT_FOUND for an invalid @frame
 */
LfIndexedImage *
lf_vid_file_decode_frame(
	LfVidFile  *self,
	guint       frame,
	GError    **error
);

/**
 * lf_vid_file_decode_frame_rgba:
 * @self: an #LfVidFile
 * @frame: a frame index
 * @error: return location for a #GError
 *
 * lf_vid_file_decode_frame() expanded through the frame's palette
 * (opaque; VID frames have no transparency).
 *
 * Returns: (transfer full) (nullable): width × height × 4 bytes of
 *   RGBA8, or %NULL with %LF_ERROR_NOT_FOUND
 */
GBytes *
lf_vid_file_decode_frame_rgba(
	LfVidFile  *self,
	guint       frame,
	GError    **error
);

/**
 * lf_vid_file_get_audio_block_count:
 * @self: an #LfVidFile
 *
 * Returns: the number of audio blocks in the stream
 */
guint
lf_vid_file_get_audio_block_count(LfVidFile *self);

/**
 * lf_vid_file_get_audio:
 * @self: an #LfVidFile
 *
 * Every audio block concatenated in stream order: mono, unsigned
 * 8-bit PCM at %LF_VID_SAMPLE_RATE Hz.
 *
 * Returns: (transfer full): the samples (possibly empty)
 */
GBytes *
lf_vid_file_get_audio(LfVidFile *self);

/**
 * lf_vid_file_get_frame_audio_offset:
 * @self: an #LfVidFile
 * @frame: a frame index
 *
 * Returns: the number of audio samples that precede @frame in the
 *   stream (an index into lf_vid_file_get_audio()), or 0
 */
gsize
lf_vid_file_get_frame_audio_offset(
	LfVidFile *self,
	guint      frame
);

G_END_DECLS

#endif /* LF_VID_FILE_H */

/*
 * lf-flc-file.h - Autodesk FLI/FLC animation reader (the Daedra *.FLC)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FLC_FILE_H
#define LF_FLC_FILE_H

#include <gio/gio.h>
#include "lf-types.h"
#include "formats/lf-palette.h"
#include "formats/lf-indexed-image.h"

G_BEGIN_DECLS

/**
 * LF_FLC_MAGIC_FLI:
 *
 * File type of an original FLI animation (speed in 1/70 s).
 */
#define LF_FLC_MAGIC_FLI (0xAF11)

/**
 * LF_FLC_MAGIC_FLC:
 *
 * File type of an FLC animation (speed in milliseconds); every
 * Daggerfall animation is one.
 */
#define LF_FLC_MAGIC_FLC (0xAF12)

#define LF_TYPE_FLC_FILE (lf_flc_file_get_type())

G_DECLARE_FINAL_TYPE(LfFlcFile, lf_flc_file, LF, FLC_FILE, GObject)

/**
 * LfFlcFile:
 *
 * An Autodesk Animator FLI/FLC animation: Daggerfall uses them for the
 * sixteen Daedra Princes summoned in the main quest (AZURA.FLC,
 * BOETHIAH.FLC, ...).
 *
 * Every frame header is located and validated at open time.  Frames
 * are deltas over the previous frame; lf_flc_file_decode_frame()
 * continues from the last decoded frame when moving forward and
 * replays from frame 0 otherwise.  The decoder state lives in the
 * object; an #LfFlcFile must not be shared between threads.
 *
 * Ported from Daggerfall Unity's FlcFile (MIT), with the chunk
 * decoders corrected against the published FLC specification.
 */

/**
 * lf_flc_file_new_from_bytes:
 * @bytes: the FLI/FLC file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the animation, or %NULL with
 *   %LF_ERROR_INVALID_DATA for a malformed header or frame table
 */
LfFlcFile *
lf_flc_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_flc_file_new_from_file:
 * @path: path to a FLI/FLC file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the animation, or %NULL
 */
LfFlcFile *
lf_flc_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_flc_file_get_file_type:
 * @self: an #LfFlcFile
 *
 * Returns: %LF_FLC_MAGIC_FLC or %LF_FLC_MAGIC_FLI
 */
guint
lf_flc_file_get_file_type(LfFlcFile *self);

/**
 * lf_flc_file_get_width:
 * @self: an #LfFlcFile
 *
 * Returns: frame width in pixels
 */
guint
lf_flc_file_get_width(LfFlcFile *self);

/**
 * lf_flc_file_get_height:
 * @self: an #LfFlcFile
 *
 * Returns: frame height in pixels
 */
guint
lf_flc_file_get_height(LfFlcFile *self);

/**
 * lf_flc_file_get_frame_count:
 * @self: an #LfFlcFile
 *
 * Returns: the number of animation frames, excluding the ring frame
 */
guint
lf_flc_file_get_frame_count(LfFlcFile *self);

/**
 * lf_flc_file_has_ring_frame:
 * @self: an #LfFlcFile
 *
 * The ring frame turns the last frame back into the first for looping
 * playback; it is decoded as frame lf_flc_file_get_frame_count().
 *
 * Returns: %TRUE when the file carries a ring frame
 */
gboolean
lf_flc_file_has_ring_frame(LfFlcFile *self);

/**
 * lf_flc_file_get_frame_delay:
 * @self: an #LfFlcFile
 *
 * Returns: the delay between frames in seconds (milliseconds for FLC,
 *   1/70 s for FLI)
 */
gdouble
lf_flc_file_get_frame_delay(LfFlcFile *self);

/**
 * lf_flc_file_decode_frame:
 * @self: an #LfFlcFile
 * @frame: a frame index, up to and including the ring frame
 * @error: return location for a #GError
 *
 * Decodes @frame into a top-down indexed image.  The palette in effect
 * afterwards is returned by lf_flc_file_get_palette().
 *
 * Returns: (transfer full) (nullable): the frame, or %NULL with
 *   %LF_ERROR_NOT_FOUND for an invalid @frame or %LF_ERROR_INVALID_DATA
 *   for a corrupt chunk
 */
LfIndexedImage *
lf_flc_file_decode_frame(
	LfFlcFile  *self,
	guint       frame,
	GError    **error
);

/**
 * lf_flc_file_decode_frame_rgba:
 * @self: an #LfFlcFile
 * @frame: a frame index
 * @error: return location for a #GError
 *
 * lf_flc_file_decode_frame() expanded through the frame's palette
 * (opaque).
 *
 * Returns: (transfer full) (nullable): width × height × 4 bytes of
 *   RGBA8, or %NULL
 */
GBytes *
lf_flc_file_decode_frame_rgba(
	LfFlcFile  *self,
	guint       frame,
	GError    **error
);

/**
 * lf_flc_file_get_palette:
 * @self: an #LfFlcFile
 *
 * Returns: (transfer full): a copy of the palette after the most
 *   recently decoded frame (all black before the first decode)
 */
LfPalette *
lf_flc_file_get_palette(LfFlcFile *self);

G_END_DECLS

#endif /* LF_FLC_FILE_H */

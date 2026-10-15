/*
 * lf-cif-rci-file.h - Daggerfall *.CIF / *.RCI reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CIF_RCI_FILE_H
#define LF_CIF_RCI_FILE_H

#include <gio/gio.h>
#include "lf-types.h"
#include "formats/lf-indexed-image.h"

G_BEGIN_DECLS

/**
 * LfCifRciLayout:
 * @LF_CIF_RCI_LAYOUT_IMAGES: a CIF that is a run of headered IMG records
 * @LF_CIF_RCI_LAYOUT_GRID: an RCI (or FACES.CIF): headerless images of a
 *   fixed, file-name dependent size, back to back
 * @LF_CIF_RCI_LAYOUT_WEAPON: a WEAPO*.CIF: an optional "wielding" IMG
 *   record followed by RLE weapon animation records
 *
 * How a CIF/RCI file is laid out; chosen from its file name.
 */
typedef enum {
	LF_CIF_RCI_LAYOUT_IMAGES,
	LF_CIF_RCI_LAYOUT_GRID,
	LF_CIF_RCI_LAYOUT_WEAPON
} LfCifRciLayout;

GType lf_cif_rci_layout_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CIF_RCI_LAYOUT (lf_cif_rci_layout_get_type())

/**
 * LfCifRecordType:
 * @LF_CIF_RECORD_IMAGE: a single-frame image record
 * @LF_CIF_RECORD_WEAPON_ANIM: a multi-frame weapon animation record
 *
 * The kind of one record.
 */
typedef enum {
	LF_CIF_RECORD_IMAGE,
	LF_CIF_RECORD_WEAPON_ANIM
} LfCifRecordType;

GType lf_cif_record_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CIF_RECORD_TYPE (lf_cif_record_type_get_type())

/**
 * LF_CIF_WEAPON_MAX_FRAMES:
 *
 * Slots in a weapon animation's frame offset table.
 */
#define LF_CIF_WEAPON_MAX_FRAMES (31)

#define LF_TYPE_CIF_RCI_FILE (lf_cif_rci_file_get_type())

G_DECLARE_FINAL_TYPE(LfCifRciFile, lf_cif_rci_file, LF, CIF_RCI_FILE, GObject)

/**
 * LfCifRciFile:
 *
 * One *.CIF or *.RCI file: a set of records, each one image or (in
 * WEAPON*.CIF) one RLE-compressed weapon animation.  All of them use
 * ART_PAL.COL.  Frames are decoded on request.
 *
 * Ported from Daggerfall Unity's CifRciFile (MIT).
 */

/**
 * lf_cif_rci_file_new_from_bytes:
 * @bytes: the file contents
 * @filename: the file name, e.g. "WEAPON04.CIF" (selects the layout and,
 *   for RCI files, the image size)
 * @error: return location for a #GError
 *
 * An RCI with an unknown name loads with zero records, as in DFU.
 *
 * Returns: (transfer full) (nullable): the file, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfCifRciFile *
lf_cif_rci_file_new_from_bytes(
	GBytes       *bytes,
	const gchar  *filename,
	GError      **error
);

/**
 * lf_cif_rci_file_new_from_file:
 * @path: path to a *.CIF or *.RCI file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the file, or %NULL
 */
LfCifRciFile *
lf_cif_rci_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_cif_rci_file_get_filename:
 * @self: an #LfCifRciFile
 *
 * Returns: (transfer none): the file's base name
 */
const gchar *
lf_cif_rci_file_get_filename(LfCifRciFile *self);

/**
 * lf_cif_rci_file_get_layout:
 * @self: an #LfCifRciFile
 *
 * Returns: the file layout
 */
LfCifRciLayout
lf_cif_rci_file_get_layout(LfCifRciFile *self);

/**
 * lf_cif_rci_file_get_record_count:
 * @self: an #LfCifRciFile
 *
 * Returns: the number of records
 */
guint
lf_cif_rci_file_get_record_count(LfCifRciFile *self);

/**
 * lf_cif_rci_file_get_record_type:
 * @self: an #LfCifRciFile
 * @record: a record index
 *
 * Returns: the record kind (%LF_CIF_RECORD_IMAGE when out of range)
 */
LfCifRecordType
lf_cif_rci_file_get_record_type(
	LfCifRciFile *self,
	guint         record
);

/**
 * lf_cif_rci_file_get_frame_count:
 * @self: an #LfCifRciFile
 * @record: a record index
 *
 * For weapon animations this is the number of non-zero entries in the
 * frame offset table.
 *
 * Returns: frames in @record, 0 when out of range
 */
guint
lf_cif_rci_file_get_frame_count(
	LfCifRciFile *self,
	guint         record
);

/**
 * lf_cif_rci_file_get_size:
 * @self: an #LfCifRciFile
 * @record: a record index
 * @width: (out) (optional): width in pixels
 * @height: (out) (optional): height in pixels
 *
 * Returns: %TRUE when @record exists
 */
gboolean
lf_cif_rci_file_get_size(
	LfCifRciFile *self,
	guint         record,
	guint        *width,
	guint        *height
);

/**
 * lf_cif_rci_file_get_offset:
 * @self: an #LfCifRciFile
 * @record: a record index
 * @x: (out) (optional): horizontal draw offset
 * @y: (out) (optional): vertical draw offset
 *
 * Weapon animation records report (0, 0); see
 * lf_cif_rci_file_get_weapon_info().
 *
 * Returns: %TRUE when @record exists
 */
gboolean
lf_cif_rci_file_get_offset(
	LfCifRciFile *self,
	guint         record,
	gint         *x,
	gint         *y
);

/**
 * lf_cif_rci_file_get_weapon_info:
 * @self: an #LfCifRciFile
 * @record: a record index
 * @last_frame_width: (out) (optional): width of the last frame
 * @x_offset: (out) (optional): animation x offset
 * @last_frame_y_offset: (out) (optional): y offset of the last frame
 *
 * The extra fields of a weapon animation header.
 *
 * Returns: %TRUE when @record is a weapon animation
 */
gboolean
lf_cif_rci_file_get_weapon_info(
	LfCifRciFile *self,
	guint         record,
	guint        *last_frame_width,
	gint         *x_offset,
	gint         *last_frame_y_offset
);

/**
 * lf_cif_rci_file_get_frame:
 * @self: an #LfCifRciFile
 * @record: a record index
 * @frame: a frame index
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the image, or %NULL with
 *   %LF_ERROR_NOT_FOUND (bad indices), %LF_ERROR_UNSUPPORTED (unknown
 *   compression) or %LF_ERROR_INVALID_DATA
 */
LfIndexedImage *
lf_cif_rci_file_get_frame(
	LfCifRciFile  *self,
	guint          record,
	guint          frame,
	GError       **error
);

G_END_DECLS

#endif /* LF_CIF_RCI_FILE_H */

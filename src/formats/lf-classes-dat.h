/*
 * lf-classes-dat.h - Daggerfall CLASSES.DAT class questionnaire results
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CLASSES_DAT_H
#define LF_CLASSES_DAT_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_CLASSES_DAT_HEADER_SIZE:
 *
 * Bytes of the class index header at the start of CLASSES.DAT.
 */
#define LF_CLASSES_DAT_HEADER_SIZE (18)

/**
 * LF_CLASSES_DAT_RESULT_COUNT:
 *
 * Number of (warrior, rogue, mage) answer tallies after the header.
 */
#define LF_CLASSES_DAT_RESULT_COUNT (66)

/**
 * LF_CLASSES_DAT_NO_CLASS:
 *
 * The class index the questionnaire reports when no tally matches.
 */
#define LF_CLASSES_DAT_NO_CLASS (255)

#define LF_TYPE_CLASSES_DAT (lf_classes_dat_get_type())

G_DECLARE_FINAL_TYPE(LfClassesDat, lf_classes_dat, LF, CLASSES_DAT, GObject)

/**
 * LfClassesDat:
 *
 * CLASSES.DAT maps the outcome of the ten-question class questionnaire
 * to a class: 18 header bytes (class indices) followed by 66 tallies of
 * (warrior, rogue, mage) answers.  Tally i selects header byte i / 4.
 * The questions themselves are TEXT.RSC records 9000+ and the
 * answer-to-path table lives in FALL.EXE, not here.
 *
 * Ported from Daggerfall Unity's CreateCharClassQuestions (MIT).
 */

/**
 * lf_classes_dat_new_from_bytes:
 * @bytes: the file contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the table, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the file is shorter than 216 bytes
 */
LfClassesDat *
lf_classes_dat_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_classes_dat_new_from_file:
 * @path: path to CLASSES.DAT
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the table, or %NULL
 */
LfClassesDat *
lf_classes_dat_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_classes_dat_get_header_byte:
 * @self: an #LfClassesDat
 * @index: 0 to %LF_CLASSES_DAT_HEADER_SIZE - 1
 *
 * Returns: the raw header byte, or -1 when out of range
 */
gint
lf_classes_dat_get_header_byte(
	LfClassesDat *self,
	guint         index
);

/**
 * lf_classes_dat_get_result:
 * @self: an #LfClassesDat
 * @index: 0 to %LF_CLASSES_DAT_RESULT_COUNT - 1
 * @warrior: (out) (optional): warrior answers
 * @rogue: (out) (optional): rogue answers
 * @mage: (out) (optional): mage answers
 *
 * Returns: %TRUE when @index is in range
 */
gboolean
lf_classes_dat_get_result(
	LfClassesDat *self,
	guint         index,
	guint        *warrior,
	guint        *rogue,
	guint        *mage
);

/**
 * lf_classes_dat_class_for_header:
 * @self: an #LfClassesDat
 * @header_index: a header index
 *
 * DFU's GetClassIndex(): header bytes 4 and up carry flags in their
 * high nibble, which is masked off (FALL.EXE holds the same table with
 * those nibbles already cleared).
 *
 * Returns: the class index, or -1 when out of range
 */
gint
lf_classes_dat_class_for_header(
	LfClassesDat *self,
	guint         header_index
);

/**
 * lf_classes_dat_find_class:
 * @self: an #LfClassesDat
 * @warrior: warrior answers
 * @rogue: rogue answers
 * @mage: mage answers
 *
 * Finds the first tally equal to the answers and maps it to a class
 * (DFU's GetHeaderIndex() then GetClassIndex()).
 *
 * Returns: the class index, or -1 when no tally matches
 */
gint
lf_classes_dat_find_class(
	LfClassesDat *self,
	guint         warrior,
	guint         rogue,
	guint         mage
);

G_END_DECLS

#endif /* LF_CLASSES_DAT_H */

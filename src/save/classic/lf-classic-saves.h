/*
 * lf-classic-saves.h - the classic Daggerfall SAVE0..SAVE5 directories
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 U11.1.  Finding and opening classic saves: each SAVEn directory
 * beside ARENA2 holds SAVENAME.TXT, IMAGE.RAW (an 80x50 ART_PAL.COL
 * picture), SAVETREE.DAT and SAVEVARS.DAT.  Ported from Daggerfall
 * Unity's API/Save/SaveGames.cs and SaveImage.cs (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop); see docs/save/classic.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CLASSIC_SAVES_H
#define LF_CLASSIC_SAVES_H

#include <glib-object.h>
#include "lf-types.h"
#include "save/classic/lf-classic-save-tree.h"
#include "save/classic/lf-classic-save-vars.h"

G_BEGIN_DECLS

/**
 * LF_CLASSIC_SAVE_SLOTS:
 *
 * Save slots the classic game offers (SAVE0 .. SAVE5).
 */
#define LF_CLASSIC_SAVE_SLOTS (6)

/**
 * LF_CLASSIC_SAVE_IMAGE_WIDTH:
 *
 * Width of IMAGE.RAW.
 */
#define LF_CLASSIC_SAVE_IMAGE_WIDTH (80)

/**
 * LF_CLASSIC_SAVE_IMAGE_HEIGHT:
 *
 * Height of IMAGE.RAW.
 */
#define LF_CLASSIC_SAVE_IMAGE_HEIGHT (50)

#define LF_TYPE_CLASSIC_SAVE (lf_classic_save_get_type())

G_DECLARE_FINAL_TYPE(LfClassicSave, lf_classic_save, LF, CLASSIC_SAVE, GObject)

/**
 * LfClassicSave:
 *
 * One opened classic save directory.  File names are matched without
 * regard to case (Linux installs mix SAVETREE.DAT and savetree.dat).
 */

/**
 * lf_classic_saves_find_dir:
 * @arena2: the ARENA2 directory of an install
 *
 * Classic saves live beside ARENA2 (in the Daggerfall directory); DFU
 * `SaveLoadManager.DaggerfallSavePath`.
 *
 * Returns: (transfer full) (nullable): the directory holding SAVE0..5,
 *   %NULL when there is no SAVE0..SAVE5 directory beside @arena2
 */
gchar *
lf_classic_saves_find_dir(const gchar *arena2);

/**
 * lf_classic_saves_list:
 * @saves_dir: the directory holding SAVE0 .. SAVE5
 *
 * DFU `SaveGames.EnumerateSaves`: the slots whose directory has both
 * SAVETREE.DAT and IMAGE.RAW (an empty slot has neither).
 *
 * Returns: (transfer full) (element-type guint): the usable slot
 *   numbers, ascending
 */
GArray *
lf_classic_saves_list(const gchar *saves_dir);

/**
 * lf_classic_save_open:
 * @saves_dir: the directory holding SAVE0 .. SAVE5
 * @slot: 0 .. %LF_CLASSIC_SAVE_SLOTS - 1
 * @error: return location for a #GError
 *
 * Opens SAVE@slot below @saves_dir (see lf_classic_save_open_dir()).
 *
 * Returns: (transfer full) (nullable): the save
 */
LfClassicSave *
lf_classic_save_open(
	const gchar  *saves_dir,
	guint         slot,
	GError      **error
);

/**
 * lf_classic_save_open_dir:
 * @save_dir: one SAVEn directory
 * @error: return location for a #GError
 *
 * Reads SAVETREE.DAT and SAVEVARS.DAT (both required), SAVENAME.TXT
 * and IMAGE.RAW (optional: a missing name is empty, a missing or short
 * picture is %NULL).
 *
 * Returns: (transfer full) (nullable): the save, or %NULL with
 *   %LF_ERROR_NOT_FOUND (an empty slot), %LF_ERROR_IO or
 *   %LF_ERROR_INVALID_DATA
 */
LfClassicSave *
lf_classic_save_open_dir(
	const gchar  *save_dir,
	GError      **error
);

/**
 * lf_classic_save_get_slot:
 * @self: an #LfClassicSave
 *
 * Returns: the slot number from the directory name, -1 when it is not
 *   SAVE<digit>
 */
gint
lf_classic_save_get_slot(LfClassicSave *self);

/**
 * lf_classic_save_get_dir:
 * @self: an #LfClassicSave
 *
 * Returns: (transfer none): the SAVEn directory
 */
const gchar *
lf_classic_save_get_dir(LfClassicSave *self);

/**
 * lf_classic_save_get_name:
 * @self: an #LfClassicSave
 *
 * Returns: (transfer none): the save's name from SAVENAME.TXT (empty
 *   when the file is missing)
 */
const gchar *
lf_classic_save_get_name(LfClassicSave *self);

/**
 * lf_classic_save_get_tree:
 * @self: an #LfClassicSave
 *
 * Returns: (transfer none): SAVETREE.DAT
 */
LfClassicSaveTree *
lf_classic_save_get_tree(LfClassicSave *self);

/**
 * lf_classic_save_get_vars:
 * @self: an #LfClassicSave
 *
 * Returns: (transfer none): SAVEVARS.DAT
 */
LfClassicSaveVars *
lf_classic_save_get_vars(LfClassicSave *self);

/**
 * lf_classic_save_get_image:
 * @self: an #LfClassicSave
 *
 * Returns: (transfer none) (nullable): the 80x50 palette-indexed
 *   picture (ART_PAL.COL indices, rows top down), %NULL without one
 */
GBytes *
lf_classic_save_get_image(LfClassicSave *self);

G_END_DECLS

#endif /* LF_CLASSIC_SAVES_H */

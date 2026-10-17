/*
 * lf-namegen-file.h - Daggerfall NAMEGEN.DAT name generator data
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_NAMEGEN_FILE_H
#define LF_NAMEGEN_FILE_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_NAMEGEN_SETS_PER_BANK:
 *
 * Every bank has room for this many part sets (unused ones are empty).
 */
#define LF_NAMEGEN_SETS_PER_BANK (6)

/**
 * LF_NAMEGEN_PART_SIZE:
 *
 * Each name part is a NUL-padded field of this many bytes.
 */
#define LF_NAMEGEN_PART_SIZE (10)

/**
 * LfNameBank:
 * @LF_NAME_BANK_BRETON: Breton names
 * @LF_NAME_BANK_REDGUARD: Redguard names (a single name, no surname)
 * @LF_NAME_BANK_NORD: Nord names
 * @LF_NAME_BANK_DARK_ELF: Dark Elf names
 * @LF_NAME_BANK_HIGH_ELF: High Elf names
 * @LF_NAME_BANK_WOOD_ELF: Wood Elf names
 * @LF_NAME_BANK_KHAJIIT: Khajiit names
 * @LF_NAME_BANK_IMPERIAL: Imperial names (used where Argonian names
 *   would be expected)
 * @LF_NAME_BANK_MONSTER1: monster names, bank 1
 * @LF_NAME_BANK_MONSTER2: monster names, bank 2
 * @LF_NAME_BANK_MONSTER3: monster names, bank 3
 * @LF_NAME_BANK_COUNT: the number of banks in the file
 *
 * The banks of NAMEGEN.DAT in file order (DFU's NameHelper.BankTypes).
 */
typedef enum {
	LF_NAME_BANK_BRETON,
	LF_NAME_BANK_REDGUARD,
	LF_NAME_BANK_NORD,
	LF_NAME_BANK_DARK_ELF,
	LF_NAME_BANK_HIGH_ELF,
	LF_NAME_BANK_WOOD_ELF,
	LF_NAME_BANK_KHAJIIT,
	LF_NAME_BANK_IMPERIAL,
	LF_NAME_BANK_MONSTER1,
	LF_NAME_BANK_MONSTER2,
	LF_NAME_BANK_MONSTER3,
	LF_NAME_BANK_COUNT
} LfNameBank;

GType lf_name_bank_get_type(void) G_GNUC_CONST;
#define LF_TYPE_NAME_BANK (lf_name_bank_get_type())

#define LF_TYPE_NAMEGEN_FILE (lf_namegen_file_get_type())

G_DECLARE_FINAL_TYPE(LfNamegenFile, lf_namegen_file, LF, NAMEGEN_FILE, GObject)

/**
 * LfNamegenFile:
 *
 * NAMEGEN.DAT: eleven banks of name-part sets.  The header holds, per
 * bank, six u32 set offsets followed by six u32 part counts; each part
 * is a fixed %LF_NAMEGEN_PART_SIZE byte string.  Daggerfall Unity ships
 * the same data pre-converted as Resources/NameGen.txt; this reads the
 * original.
 */

/**
 * lf_namegen_file_new_from_bytes:
 * @bytes: the file contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the data, or %NULL with
 *   %LF_ERROR_INVALID_DATA (truncated header, a set outside the file)
 */
LfNamegenFile *
lf_namegen_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_namegen_file_new_from_file:
 * @path: path to NAMEGEN.DAT
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the data, or %NULL
 */
LfNamegenFile *
lf_namegen_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_namegen_file_get_set_count:
 * @self: an #LfNamegenFile
 * @bank: a bank
 *
 * Returns: the number of sets in use: one past the last non-empty set
 *   (DFU's setCount), 0 for an invalid bank
 */
guint
lf_namegen_file_get_set_count(
	LfNamegenFile *self,
	LfNameBank     bank
);

/**
 * lf_namegen_file_get_part_count:
 * @self: an #LfNamegenFile
 * @bank: a bank
 * @set: a set index below %LF_NAMEGEN_SETS_PER_BANK
 *
 * Returns: the number of parts, 0 when out of range
 */
guint
lf_namegen_file_get_part_count(
	LfNamegenFile *self,
	LfNameBank     bank,
	guint          set
);

/**
 * lf_namegen_file_get_parts:
 * @self: an #LfNamegenFile
 * @bank: a bank
 * @set: a set index below %LF_NAMEGEN_SETS_PER_BANK
 *
 * Returns: (transfer none) (array zero-terminated=1) (nullable): the
 *   parts, %NULL when out of range
 */
const gchar * const *
lf_namegen_file_get_parts(
	LfNamegenFile *self,
	LfNameBank     bank,
	guint          set
);

/**
 * lf_namegen_file_new_from_dfu_json:
 * @bytes: Daggerfall Unity's `NameGen.txt` (JSON: bank name ->
 *   { "setCount", "sets": [ { "setIndex", "parts": [ strings ] } ] })
 * @error: return location for a #GError
 *
 * Reads the name banks a Daggerfall Unity translation pack ships
 * (NameHelper.LoadNameGenData()).  Banks are named as DFU's BankTypes
 * ("Breton", "DarkElf", "Monster1", ...); banks the file lacks have no
 * sets (lf_namegen_file_new_overlay() fills them from NAMEGEN.DAT).
 *
 * Returns: (transfer full) (nullable): the name banks, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfNamegenFile *
lf_namegen_file_new_from_dfu_json(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_namegen_file_new_overlay:
 * @base: name banks (NAMEGEN.DAT)
 * @top: replacing banks (a translation pack's)
 *
 * Returns: (transfer full): banks taken from @top where it has sets,
 *   from @base otherwise
 */
LfNamegenFile *
lf_namegen_file_new_overlay(
	LfNamegenFile *base,
	LfNamegenFile *top
);

G_END_DECLS

#endif /* LF_NAMEGEN_FILE_H */

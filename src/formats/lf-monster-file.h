/*
 * lf-monster-file.h - MONSTER.BSA: the monsters' ENEMYnnn.CFG careers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.1 (readers).  Ported from
 * Daggerfall Unity's MonsterFile.cs (MIT); see docs/formats/monster.org
 * and docs/licenses.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MONSTER_FILE_H
#define LF_MONSTER_FILE_H

#include <gio/gio.h>

#include "lf-types.h"
#include "formats/lf-bsa-file.h"
#include "formats/lf-class-file.h"

G_BEGIN_DECLS

/**
 * LF_MONSTER_FILE_MONSTER_COUNT:
 *
 * Monster ids are 0 (rat) .. 42 (lamia): Daggerfall Unity's
 * `MobileTypes`.  Humanoid enemies (128 ..) use class careers instead.
 */
#define LF_MONSTER_FILE_MONSTER_COUNT (43)

#define LF_TYPE_MONSTER_FILE (lf_monster_file_get_type())

G_DECLARE_FINAL_TYPE(LfMonsterFile, lf_monster_file, LF, MONSTER_FILE, GObject)

/**
 * LfMonsterFile:
 *
 * MONSTER.BSA, a name-directory BSA archive whose records named
 * `ENEMYnnn.CFG` are monster careers in the #LfCareer record format.
 * Every other record is kept but not interpreted.
 */

/**
 * lf_monster_file_new_from_bytes:
 * @bytes: the archive
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the archive, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfMonsterFile *
lf_monster_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_monster_file_new_from_file:
 * @path: path to MONSTER.BSA
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the archive, or %NULL
 */
LfMonsterFile *
lf_monster_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_monster_file_get_bsa_file:
 * @self: an #LfMonsterFile
 *
 * Returns: (transfer none): the underlying archive
 */
LfBsaFile *
lf_monster_file_get_bsa_file(LfMonsterFile *self);

/**
 * lf_monster_file_get_count:
 * @self: an #LfMonsterFile
 *
 * Returns: the number of records (all names, not only careers)
 */
guint
lf_monster_file_get_count(LfMonsterFile *self);

/**
 * lf_monster_file_has_monster:
 * @self: an #LfMonsterFile
 * @monster: a monster id
 *
 * Returns: %TRUE when `ENEMY<monster>.CFG` (three digits) exists
 */
gboolean
lf_monster_file_has_monster(
	LfMonsterFile *self,
	guint          monster
);

/**
 * lf_monster_file_get_career:
 * @self: an #LfMonsterFile
 * @monster: a monster id
 * @error: return location for a #GError
 *
 * Decodes `ENEMY<monster>.CFG`.  Results are cached: asking twice
 * returns the same career with another reference.
 *
 * Returns: (transfer full) (nullable): the career, or %NULL with
 *   %LF_ERROR_NOT_FOUND or %LF_ERROR_INVALID_DATA
 */
LfCareer *
lf_monster_file_get_career(
	LfMonsterFile  *self,
	guint           monster,
	GError        **error
);

G_END_DECLS

#endif /* LF_MONSTER_FILE_H */

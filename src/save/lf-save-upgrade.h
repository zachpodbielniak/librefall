/*
 * lf-save-upgrade.h - converting whole save directories and describing
 *                     a save's versions (--upgrade-saves, lf-dump save)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U8.1 (save conversion).  See docs/save/conversion.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SAVE_UPGRADE_H
#define LF_SAVE_UPGRADE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

#include <libregnum.h>

G_BEGIN_DECLS

/**
 * LfSaveUpgradeResult:
 * @slot: the slot name (file stem)
 * @path: the slot's file
 * @status: what was done
 * @from_format: the format version the file had (0 when unreadable)
 * @to_format: the format version it has now
 * @steps: conversion steps applied (0 unless converted)
 * @backup: (nullable): the kept original (`<slot>.v<N>.yaml`), when
 *   converted
 * @message: (nullable): why it failed
 *
 * One slot of lf_save_upgrade_directory().
 */
typedef struct {
	gchar               *slot;
	gchar               *path;
	LfSaveUpgradeStatus  status;
	guint                from_format;
	guint                to_format;
	guint                steps;
	gchar               *backup;
	gchar               *message;
} LfSaveUpgradeResult;

GType lf_save_upgrade_result_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SAVE_UPGRADE_RESULT (lf_save_upgrade_result_get_type())

/**
 * lf_save_upgrade_result_copy:
 * @self: a result
 *
 * Returns: (transfer full): a copy
 */
LfSaveUpgradeResult *
lf_save_upgrade_result_copy(const LfSaveUpgradeResult *self);

/**
 * lf_save_upgrade_result_free:
 * @self: (transfer full): a result
 */
void
lf_save_upgrade_result_free(LfSaveUpgradeResult *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSaveUpgradeResult, lf_save_upgrade_result_free)

/**
 * lf_save_upgrade_directory:
 * @directory: a save directory
 * @results: (out) (optional) (transfer full) (element-type LfSaveUpgradeResult):
 *   one result per slot, in slot name order
 * @error: return location for a #GError
 *
 * `librefall --upgrade-saves`: converts every slot (`<slot>.yaml` whose
 * stem is a slot name; backups are skipped) of @directory in place to
 * the current format and built-in section versions, without a running
 * game.  A converted slot keeps its original once as `<slot>.v<N>.yaml`.
 * A slot that cannot be converted (a gap, a failing step, a newer
 * release's save, a broken file) is left untouched and reported.
 * Sections of mods are kept at their stored versions (their steps run
 * when the game loads the save with the mod installed); see
 * lf_save_upgrade_directory_with() to convert them.  A missing
 * directory has no slots.
 *
 * Returns: %TRUE when no slot failed; %FALSE with @error set
 *   (%LF_ERROR_IO for an unreadable directory, %LF_ERROR_FAILED naming
 *   the failed slots)
 */
gboolean
lf_save_upgrade_directory(
	const gchar  *directory,
	GPtrArray   **results,
	GError      **error
);

/**
 * LfSaveUpgradeMigratorFunc: (skip)
 * @slot: the slot being converted
 * @mod_sections: (array zero-terminated=1): the slot's sections that no
 *   built-in subsystem owns (a mod's)
 * @user_data: the data given to lf_save_upgrade_directory_with()
 * @out_holder: (out): whatever must stay alive while the migrator is used
 *   (a headless session with its mods)
 * @out_release: (out): frees @out_holder; called after the slot is done
 * @error: return location for a #GError
 *
 * Makes the migrator for a slot that holds a mod's sections: the
 * built-in one plus the steps the mods register once loaded (a session
 * per slot, so one slot's mods never leak into the next).
 *
 * Returns: (transfer full) (nullable): the migrator, %NULL when the mods
 *   could not be loaded (the slot then converts with the built-in steps
 *   and its mod sections stay as they are)
 */
typedef LrgSaveMigrator *(*LfSaveUpgradeMigratorFunc)(
	const gchar         *slot,
	const gchar * const *mod_sections,
	gpointer             user_data,
	gpointer            *out_holder,
	GDestroyNotify      *out_release,
	GError             **error
);

/**
 * lf_save_upgrade_directory_with: (skip)
 * @directory: a save directory
 * @func: (scope call) (nullable): asked for a migrator with the mods'
 *   steps for each slot that holds a mod's section, %NULL for the
 *   built-in one only
 * @user_data: data for @func
 * @results: (out) (optional) (transfer full) (element-type LfSaveUpgradeResult):
 *   one result per slot, in slot name order
 * @error: return location for a #GError
 *
 * lf_save_upgrade_directory() that also converts the mods' sections:
 * `librefall --upgrade-saves` opens a headless session with the mods
 * loaded for each slot with such a section (they register sections and
 * steps with lf.save.register_section / register_step while they load).
 *
 * Returns: %TRUE when no slot failed
 */
gboolean
lf_save_upgrade_directory_with(
	const gchar               *directory,
	LfSaveUpgradeMigratorFunc  func,
	gpointer                   user_data,
	GPtrArray                **results,
	GError                   **error
);

/**
 * lf_save_describe_file:
 * @path: a save file
 * @error: return location for a #GError
 *
 * `lf-dump save FILE`: the slot, its format version, every section's
 * stored and current version and the conversion steps a load would
 * apply (or why it cannot be converted), as lines of text.  Converts a
 * copy in memory only.
 *
 * Returns: (transfer full) (nullable): the description, or %NULL with
 *   %LF_ERROR_NOT_FOUND, %LF_ERROR_IO or %LF_ERROR_INVALID_DATA for a
 *   file that is no readable save
 */
gchar *
lf_save_describe_file(
	const gchar  *path,
	GError      **error
);

G_END_DECLS

#endif /* LF_SAVE_UPGRADE_H */

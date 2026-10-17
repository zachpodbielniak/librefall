/*
 * lf-save-file-private.h - a save file as data: read, convert, write
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U8.1 (save conversion), from U3.6's lf-save-game.c.  Not installed and
 * not introspected (libregnum types).
 *
 * A save file is one YAML file per slot, written by LrgSaveManager: one
 * section per built-in name below, each a printed a{sv}
 * (LfSaveSection), the registered sections nested by name in
 * "sections".  The header holds "format-version" (LF_SAVE_FORMAT_VERSION)
 * and, from format 2, "section-versions" (a{su}, every section's
 * version).
 *
 * For conversion the file becomes an LrgSaveDocument: the built-in
 * sections and the nested ones side by side (names never collide: a
 * registered name may not be a built-in one), each with its version from
 * the header (0 for a format 1 file, which has none); the two version
 * fields leave the header and live in the document.  Going back puts
 * them into the header again.  Nothing here touches a running game.
 */

#ifndef LF_SAVE_FILE_PRIVATE_H
#define LF_SAVE_FILE_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>

G_BEGIN_DECLS

/* a save file's extension (LrgSaveManager writes <slot>.yaml) */
#define LF_SAVE_FILE_SUFFIX ".yaml"

/* the header fields that carry the versions */
#define LF_SAVE_FILE_FORMAT_KEY   "format-version"
#define LF_SAVE_FILE_VERSIONS_KEY "section-versions"

/* the built-in sections, in restore order after the reset */
typedef enum {
	LF_SAVE_FILE_HEADER,
	LF_SAVE_FILE_SESSION,
	LF_SAVE_FILE_TIME,
	LF_SAVE_FILE_WORLD,
	LF_SAVE_FILE_PLAYER,
	LF_SAVE_FILE_ENTITIES,
	LF_SAVE_FILE_LOOT,
	LF_SAVE_FILE_ACTIONS,
	LF_SAVE_FILE_HOOKS,
	LF_SAVE_FILE_SECTIONS,     /* the registered sections by name */
	LF_SAVE_FILE_N_SECTIONS
} LfSaveFileSection;

/* their YAML names, indexed by LfSaveFileSection, NULL-terminated */
G_GNUC_INTERNAL extern const gchar * const lf_save_file_sections[LF_SAVE_FILE_N_SECTIONS + 1];

/* the states of every built-in section (each an a{sv}, owned) */
typedef struct {
	GVariant *state[LF_SAVE_FILE_N_SECTIONS];
} LfSaveFileStates;

G_GNUC_INTERNAL void
lf_save_file_states_clear(LfSaveFileStates *states);

/* TRUE for a built-in name ("sections" included) */
G_GNUC_INTERNAL gboolean
lf_save_file_is_builtin(const gchar *name);

/* <directory>/<slot>.yaml */
G_GNUC_INTERNAL gchar *
lf_save_file_slot_path(
	const gchar *directory,
	const gchar *slot
);

/*
 * lf_save_file_read:
 * Every built-in section of @path parsed into @out (which must be
 * empty).  LF_ERROR_NOT_FOUND without the file, LF_ERROR_IO when it
 * cannot be read, LF_ERROR_INVALID_DATA for YAML or a section that does
 * not parse, LF_ERROR_INCOMPATIBLE for a file whose LrgSaveContext
 * version is newer than LF_SAVE_FORMAT_VERSION.
 */
G_GNUC_INTERNAL gboolean
lf_save_file_read(
	const gchar       *path,
	LfSaveFileStates  *out,
	GError           **error
);

/*
 * lf_save_file_to_document:
 * The document of @states (see above).  LF_ERROR_INVALID_DATA for a
 * header without a format version, malformed section versions or a
 * registered section named like a built-in one.
 */
G_GNUC_INTERNAL LrgSaveDocument *
lf_save_file_to_document(
	LfSaveFileStates  *states,
	GError           **error
);

/*
 * lf_save_file_from_document:
 * The states of @document (into the empty @out): every built-in section
 * must be there and an a{sv} (LF_ERROR_INVALID_DATA names the first that
 * is not); every other section goes into "sections"; the header gets the
 * document's format version and section versions.
 */
G_GNUC_INTERNAL gboolean
lf_save_file_from_document(
	LrgSaveDocument   *document,
	LfSaveFileStates  *out,
	GError           **error
);

/*
 * lf_save_file_set_versions:
 * Replaces the header of @states with one carrying @format and
 * @versions (an a{su}, a reference is taken).
 */
G_GNUC_INTERNAL void
lf_save_file_set_versions(
	LfSaveFileStates *states,
	guint             format,
	GVariant         *versions
);

/*
 * lf_save_file_convert:
 * lrg_save_migrator_migrate_document() with its errors in LF_ERROR:
 * newer data and gaps are LF_ERROR_INCOMPATIBLE, a failing step or an
 * unversioned section LF_ERROR_INVALID_DATA; the message says which
 * step.  @document is unchanged on failure.
 */
G_GNUC_INTERNAL gboolean
lf_save_file_convert(
	LrgSaveMigrator   *migrator,
	LrgSaveDocument   *document,
	GPtrArray        **applied,
	GError           **error
);

/*
 * lf_save_file_write:
 * Writes @states as <directory>/<slot>.yaml (atomically, through
 * LrgSaveManager) with @description in the file's metadata.
 * LF_ERROR_IO when it cannot.
 */
G_GNUC_INTERNAL gboolean
lf_save_file_write(
	const gchar       *directory,
	const gchar       *slot,
	const gchar       *description,
	LfSaveFileStates  *states,
	GError           **error
);

/*
 * lf_save_file_read_info:
 * Only the header of @path; LF_ERROR_INVALID_DATA for a file that is no
 * librefall save.  @versions (optional) receives the header's section
 * versions (an empty a{su} for a format 1 file).
 */
G_GNUC_INTERNAL LfSaveSlotInfo *
lf_save_file_read_info(
	const gchar  *path,
	GVariant    **versions,
	GError      **error
);

/*
 * lf_save_file_backup:
 * Before @path is overwritten: when it is a save whose format or any
 * section @migrator knows differs from the current versions (an older
 * release wrote it), it is copied once to <slot>.v<N>.yaml beside it (N
 * its format version); an existing backup is kept.  A file that is not
 * a readable save is not backed up.  @backup (optional) receives the
 * backup's path when one exists for the file now.  LF_ERROR_IO when the
 * copy fails (the caller must not overwrite @path then).
 */
G_GNUC_INTERNAL gboolean
lf_save_file_backup(
	const gchar      *path,
	LrgSaveMigrator  *migrator,
	gchar           **backup,
	GError          **error
);

G_END_DECLS

#endif /* LF_SAVE_FILE_PRIVATE_H */

/*
 * lf-qrc-file.h - Daggerfall compiled quest text (*.QRC) reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QRC_FILE_H
#define LF_QRC_FILE_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

#define LF_TYPE_QRC_FILE (lf_qrc_file_get_type())

G_DECLARE_FINAL_TYPE(LfQrcFile, lf_qrc_file, LF, QRC_FILE, GObject)

/**
 * LfQrcFile:
 *
 * A compiled quest's text: the TEXT.RSC layout (a u16 index length,
 * then id/offset pairs closed by a 0xffff entry whose offset is the
 * file length), each message a TEXT.RSC token stream ending at 0xfe.
 * Messages are addressed by the ids the QBN file names (1000 and up;
 * 1000-1009 have fixed roles, see docs/formats/qrc.org).
 *
 * Unlike TEXT.RSC, a QRC may list an id twice (17 shipped files do);
 * every entry is kept in file order and lookups by id return the
 * first.  Loading checks the index and that every message is
 * terminated; bytes between messages that no entry covers are counted
 * as slack.
 */

/**
 * lf_qrc_file_new_from_bytes:
 * @bytes: the file contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the quest text, or %NULL with
 *   %LF_ERROR_INVALID_DATA (truncated or unterminated index, an offset
 *   outside the file, a message without its 0xfe terminator)
 */
LfQrcFile *
lf_qrc_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_qrc_file_new_from_file:
 * @path: path to a .QRC file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the quest text, or %NULL
 */
LfQrcFile *
lf_qrc_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_qrc_file_get_record_count:
 * @self: an #LfQrcFile
 *
 * Returns: the number of index entries (duplicates included, the
 *   0xffff terminator excluded)
 */
guint
lf_qrc_file_get_record_count(LfQrcFile *self);

/**
 * lf_qrc_file_get_record_id:
 * @self: an #LfQrcFile
 * @index: an entry index
 *
 * Returns: the message id of entry @index, or -1 when out of range
 */
gint
lf_qrc_file_get_record_id(
	LfQrcFile *self,
	guint      index
);

/**
 * lf_qrc_file_find_record:
 * @self: an #LfQrcFile
 * @id: a message id
 *
 * Returns: the first entry with @id, or -1
 */
gint
lf_qrc_file_find_record(
	LfQrcFile *self,
	guint      id
);

/**
 * lf_qrc_file_get_duplicate_count:
 * @self: an #LfQrcFile
 *
 * Returns: the number of entries whose id an earlier entry already
 *   uses
 */
guint
lf_qrc_file_get_duplicate_count(LfQrcFile *self);

/**
 * lf_qrc_file_get_slack_bytes:
 * @self: an #LfQrcFile
 *
 * Returns: the number of bytes after the index that no message covers
 */
gsize
lf_qrc_file_get_slack_bytes(LfQrcFile *self);

/**
 * lf_qrc_file_get_record_bytes:
 * @self: an #LfQrcFile
 * @index: an entry index
 *
 * Returns: (transfer full) (nullable): the message up to and including
 *   its 0xfe terminator, or %NULL when @index is out of range
 */
GBytes *
lf_qrc_file_get_record_bytes(
	LfQrcFile *self,
	guint      index
);

/**
 * lf_qrc_file_get_tokens:
 * @self: an #LfQrcFile
 * @index: an entry index
 * @error: return location for a #GError
 *
 * Tokenizes a message with lf_text_rsc_parse_tokens().
 *
 * Returns: (transfer full) (element-type LfTextToken) (nullable): the
 *   tokens, or %NULL with %LF_ERROR_NOT_FOUND or
 *   %LF_ERROR_INVALID_DATA
 */
GPtrArray *
lf_qrc_file_get_tokens(
	LfQrcFile  *self,
	guint       index,
	GError    **error
);

/**
 * lf_qrc_file_get_tokens_by_id:
 * @self: an #LfQrcFile
 * @id: a message id
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (element-type LfTextToken) (nullable): the
 *   tokens of the first message with @id, or %NULL
 */
GPtrArray *
lf_qrc_file_get_tokens_by_id(
	LfQrcFile  *self,
	guint       id,
	GError    **error
);

/**
 * lf_qrc_file_get_variables:
 * @self: an #LfQrcFile
 * @index: an entry index
 *
 * The quest symbols a message names: "_name_", "__name_", "___name_",
 * "____name_" and "=name_" macros, reduced to the bare name (hash
 * them with lf_qbn_hash_symbol()).  "%" macros are not symbols and
 * are skipped.  Duplicates are kept once, in order of appearance.
 *
 * Returns: (transfer full) (array zero-terminated=1) (nullable): the
 *   names, or %NULL when @index is out of range
 */
gchar **
lf_qrc_file_get_variables(
	LfQrcFile *self,
	guint      index
);

G_END_DECLS

#endif /* LF_QRC_FILE_H */

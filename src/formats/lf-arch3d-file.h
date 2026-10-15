/*
 * lf-arch3d-file.h - ARCH3D.BSA 3D model archive reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ARCH3D_FILE_H
#define LF_ARCH3D_FILE_H

#include <gio/gio.h>
#include "lf-types.h"
#include "formats/lf-bsa-file.h"
#include "formats/lf-mesh.h"

G_BEGIN_DECLS

#define LF_TYPE_ARCH3D_FILE (lf_arch3d_file_get_type())

G_DECLARE_FINAL_TYPE(LfArch3dFile, lf_arch3d_file, LF, ARCH3D_FILE, GObject)

/**
 * LfArch3dFile:
 *
 * The model archive ARCH3D.BSA: a number-directory BSA whose records
 * are v2.5/v2.6/v2.7 meshes keyed by object id.  Models are decoded on
 * request into #LfMesh.
 *
 * Loading from a file applies Daggerfall Unity's table of byte patches
 * that fix broken UVs and geometry in the shipped archive.
 *
 * Ported from Daggerfall Unity's Arch3dFile and FaceUVTool (MIT).
 */

/**
 * lf_arch3d_file_new_from_bytes:
 * @bytes: the whole ARCH3D.BSA
 * @apply_patches: apply the model fix table (only patches that fit
 *   inside @bytes are applied)
 * @error: return location for a #GError
 *
 * When @apply_patches is set the archive is copied once so it can be
 * patched.
 *
 * Returns: (transfer full) (nullable): the archive, or %NULL
 */
LfArch3dFile *
lf_arch3d_file_new_from_bytes(
	GBytes    *bytes,
	gboolean   apply_patches,
	GError   **error
);

/**
 * lf_arch3d_file_new_from_file:
 * @path: path to ARCH3D.BSA
 * @error: return location for a #GError
 *
 * Reads the archive and applies the model fix table.
 *
 * Returns: (transfer full) (nullable): the archive, or %NULL
 */
LfArch3dFile *
lf_arch3d_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_arch3d_file_get_count:
 * @self: an #LfArch3dFile
 *
 * Returns: the number of models
 */
guint
lf_arch3d_file_get_count(LfArch3dFile *self);

/**
 * lf_arch3d_file_get_object_id:
 * @self: an #LfArch3dFile
 * @index: a record index
 *
 * Returns: the object id of record @index, or 0
 */
guint32
lf_arch3d_file_get_object_id(
	LfArch3dFile *self,
	guint         index
);

/**
 * lf_arch3d_file_find:
 * @self: an #LfArch3dFile
 * @object_id: a model id as referenced by blocks
 * @out_index: (out) (optional): the record index
 *
 * Returns: %TRUE when the model exists
 */
gboolean
lf_arch3d_file_find(
	LfArch3dFile *self,
	guint32       object_id,
	guint        *out_index
);

/**
 * lf_arch3d_file_get_mesh:
 * @self: an #LfArch3dFile
 * @index: a record index
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the decoded model, or %NULL
 */
LfMesh *
lf_arch3d_file_get_mesh(
	LfArch3dFile  *self,
	guint          index,
	GError       **error
);

/**
 * lf_arch3d_file_get_mesh_by_id:
 * @self: an #LfArch3dFile
 * @object_id: a model id
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the decoded model, or %NULL with
 *   %LF_ERROR_NOT_FOUND when no such model exists
 */
LfMesh *
lf_arch3d_file_get_mesh_by_id(
	LfArch3dFile  *self,
	guint32        object_id,
	GError       **error
);

/**
 * lf_arch3d_decode_mesh:
 * @bytes: one model record
 * @object_id: the record's id (selects UV unpacking for ids < 905)
 * @error: return location for a #GError
 *
 * Decodes a single model record without an archive.
 *
 * Returns: (transfer full) (nullable): the model, or %NULL
 */
LfMesh *
lf_arch3d_decode_mesh(
	GBytes   *bytes,
	guint32   object_id,
	GError  **error
);

G_END_DECLS

#endif /* LF_ARCH3D_FILE_H */

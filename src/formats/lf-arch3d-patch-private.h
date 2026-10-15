/*
 * lf-arch3d-patch-private.h - ARCH3D.BSA model fix table
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.
 */

#ifndef LF_ARCH3D_PATCH_PRIVATE_H
#define LF_ARCH3D_PATCH_PRIVATE_H

#include <glib.h>

G_BEGIN_DECLS

/* one byte patch: @count bytes of @data written at @offset */
typedef struct {
	guint32 offset;
	guint8  count;
	guint8  data[4];
} LfArch3dPatch;

extern const LfArch3dPatch lf_arch3d_patches[];
extern const guint lf_arch3d_patch_count;

G_END_DECLS

#endif /* LF_ARCH3D_PATCH_PRIVATE_H */

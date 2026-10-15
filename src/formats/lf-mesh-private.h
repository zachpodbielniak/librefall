/*
 * lf-mesh-private.h - LfMesh construction for format readers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.
 */

#ifndef LF_MESH_PRIVATE_H
#define LF_MESH_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

LfMesh *
lf_mesh_new(
	guint32 object_id,
	gfloat  radius
);

/* finds or creates the submesh for a texture; returns its index */
guint
lf_mesh_submesh_for_texture(
	LfMesh *self,
	guint   archive,
	guint   record
);

/* appends one face (n >= 3 points) to a submesh and grows the bounds */
void
lf_mesh_add_face(
	LfMesh            *self,
	guint              submesh,
	const LfMeshPoint *points,
	guint              n_points
);

G_END_DECLS

#endif /* LF_MESH_PRIVATE_H */

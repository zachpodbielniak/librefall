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

/*
 * lf_mesh_submesh_for_image:
 * Finds or creates the submesh of a replacement material that carries
 * its own texture: @material is its key (unique inside the mesh),
 * @image the decoded texture (referenced), @color the RGBA base colour
 * multiplied into it, @cutout whether texels with alpha below one half
 * are discarded.  Its archive and record read LF_MESH_NO_TEXTURE and
 * its UVs are normalized (0 .. 1), not texels.
 */
guint
lf_mesh_submesh_for_image(
	LfMesh       *self,
	const gchar  *material,
	GrlImage     *image,
	const guint8 *color,
	gboolean      cutout
);

/*
 * lf_mesh_set_replacement:
 * Marks a finished mesh as the replacement read from @source standing
 * for @original (nullable; referenced) and sets which geometry collides.
 * Recomputes the bounding radius from the bounds.
 */
void
lf_mesh_set_replacement(
	LfMesh          *self,
	LfMesh          *original,
	const gchar     *source,
	LfMeshCollision  collision
);

G_END_DECLS

#endif /* LF_MESH_PRIVATE_H */

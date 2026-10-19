/*
 * lf-mesh-rig-private.h - a glTF model that moves: skins, clips and morph targets
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps unit G8 (U9.3).  A glTF model with skins, animations or morph
 * targets is converted to an #LfMesh in its rest pose as always (collision
 * and the batch stand on it); the registry hangs an #LfMeshRig on that
 * mesh as well, and a scene prop whose mesh has one is drawn by the rig
 * instead, posed by its own clock: libregnum's #LrgGltfGeometry evaluates
 * the clip (lrg_gltf_geometry_pose()) and the rig emits the posed
 * triangles through rlgl under the lighting's shader, so the lights, the
 * fog and the shadow passes see them like any model.  Not installed and
 * not introspected.
 */

#ifndef LF_MESH_RIG_PRIVATE_H
#define LF_MESH_RIG_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>

G_BEGIN_DECLS

/* how one glTF material is drawn: a Daggerfall texture or an image */
typedef struct {
	gboolean  resolved;
	gboolean  df;          /* a TEXTURE.nnn [Index=r] material */
	guint     archive;
	guint     record;
	GrlImage *image;       /* referenced, NULL for a Daggerfall texture */
	gchar    *key;         /* the image texture's cache key */
	guint8    color[4];
	gboolean  cutout;
} LfRigMaterial;

typedef struct _LfMeshRig LfMeshRig;

struct _LfMeshRig {
	gint             ref_count;
	LrgGltfGeometry *geometry;
	gfloat           matrix[9];     /* the sidecar's placement: glTF to engine, row-major */
	gfloat           offset[3];
	gfloat           normal[9];
	gboolean         mirrored;      /* the placement flips the winding */
	LfRigMaterial   *materials;     /* per glTF material, one more for "none" */
	guint            n_materials;
	gint             clip;          /* the clip a prop plays, -1: the rest pose with its morph weights */
	gdouble          duration;
	LrgStaticBatch  *batch;         /* the posed triangles, rebuilt when the clock moves */
	gboolean         built;
	gdouble          built_time;
	gfloat          *positions;     /* scratch for the posed vertices */
	gfloat          *normals;
	gfloat          *texcoords;
	gsize            scratch;       /* floats allocated in each */
};

LfMeshRig *
lf_mesh_rig_new(
	LrgGltfGeometry *geometry,
	guint            n_materials
);

LfMeshRig *
lf_mesh_rig_ref(LfMeshRig *self);

void
lf_mesh_rig_unref(LfMeshRig *self);

/*
 * lf_mesh_rig_draw:
 * Poses the rig at @time seconds (the clip loops), rebuilds its batch
 * when @time changed since the last draw and draws it under the
 * lighting's draw shader if any (the caster shader of a shadow pass),
 * nested in the caller's rlgl matrix.  A graphics context is required.
 */
void
lf_mesh_rig_draw(
	LfMeshRig *self,
	LfAssets  *assets,
	gdouble    time
);

G_END_DECLS

#endif /* LF_MESH_RIG_PRIVATE_H */

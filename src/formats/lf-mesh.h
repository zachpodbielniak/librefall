/*
 * lf-mesh.h - a decoded Daggerfall 3D model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MESH_H
#define LF_MESH_H

#include <glib-object.h>
#include <graylib.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LfMeshPoint:
 * @x: position, Daggerfall units (1/256 of the raw fixed point value)
 * @y: position; Daggerfall's Y axis points down
 * @z: position
 * @nx: face normal (raw normal / 256)
 * @ny: face normal
 * @nz: face normal
 * @u: texture coordinate in texels (raw / 16)
 * @v: texture coordinate in texels
 *
 * One vertex of a model face, in Daggerfall's own space.  The asset
 * layer converts to engine space (flip Y, scale by 1/40) and divides
 * U/V by the texture size.
 */
typedef struct {
	gfloat x;
	gfloat y;
	gfloat z;
	gfloat nx;
	gfloat ny;
	gfloat nz;
	gfloat u;
	gfloat v;
} LfMeshPoint;

/**
 * LF_MESH_NO_TEXTURE:
 *
 * The archive and record lf_mesh_get_submesh_texture() reports for a
 * submesh that draws its own image (lf_mesh_get_submesh_image()) instead
 * of a Daggerfall texture.
 */
#define LF_MESH_NO_TEXTURE (G_MAXUINT)

/**
 * LfMeshCollision:
 * @LF_MESH_COLLISION_MODEL: the mesh's own triangles collide (every
 *   ARCH3D model, and replacements by default)
 * @LF_MESH_COLLISION_ORIGINAL: a replacement collides like the ARCH3D
 *   model it stands for (nothing when it replaces none)
 * @LF_MESH_COLLISION_NONE: nothing collides
 *
 * Which geometry lf_collision_geometry_append_mesh() takes for a mesh
 * (lf_mesh_get_collision_mesh()).  Nicks are the =collision= values of a
 * model sidecar (docs/mods/models.org).
 */
typedef enum {
	LF_MESH_COLLISION_MODEL,
	LF_MESH_COLLISION_ORIGINAL,
	LF_MESH_COLLISION_NONE
} LfMeshCollision;

GType
lf_mesh_collision_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MESH_COLLISION (lf_mesh_collision_get_type())

#define LF_TYPE_MESH (lf_mesh_get_type())

/**
 * LfMesh:
 *
 * A model from ARCH3D.BSA, grouped into one submesh per texture
 * (archive, record) in order of first use.  Each submesh is a list of
 * planar faces; each face is a convex polygon stored as consecutive
 * points and drawn as a triangle fan from its first point.
 *
 * Reference-counted and immutable.
 */
typedef struct _LfMesh LfMesh;

GType
lf_mesh_get_type(void) G_GNUC_CONST;

/**
 * lf_mesh_ref:
 * @self: an #LfMesh
 *
 * Returns: (transfer full): @self
 */
LfMesh *
lf_mesh_ref(LfMesh *self);

/**
 * lf_mesh_unref:
 * @self: an #LfMesh
 */
void
lf_mesh_unref(LfMesh *self);

/**
 * lf_mesh_get_object_id:
 * @self: an #LfMesh
 *
 * Returns: the ARCH3D record id
 */
guint32
lf_mesh_get_object_id(LfMesh *self);

/**
 * lf_mesh_get_radius:
 * @self: an #LfMesh
 *
 * Returns: the bounding radius in Daggerfall units
 */
gfloat
lf_mesh_get_radius(LfMesh *self);

/**
 * lf_mesh_get_bounds:
 * @self: an #LfMesh
 * @min: (out caller-allocates) (array fixed-size=3): minimum x, y, z
 * @max: (out caller-allocates) (array fixed-size=3): maximum x, y, z
 *
 * Axis-aligned bounds of all points, in Daggerfall units.
 */
void
lf_mesh_get_bounds(
	LfMesh *self,
	gfloat *min,
	gfloat *max
);

/**
 * lf_mesh_get_submesh_count:
 * @self: an #LfMesh
 *
 * Returns: the number of distinct textures
 */
guint
lf_mesh_get_submesh_count(LfMesh *self);

/**
 * lf_mesh_get_submesh_texture:
 * @self: an #LfMesh
 * @submesh: a submesh index
 * @archive: (out) (optional): TEXTURE archive number
 * @record: (out) (optional): record inside the archive
 *
 * Returns: %TRUE when @submesh exists
 */
gboolean
lf_mesh_get_submesh_texture(
	LfMesh *self,
	guint   submesh,
	guint  *archive,
	guint  *record
);

/**
 * lf_mesh_get_submesh_points:
 * @self: an #LfMesh
 * @submesh: a submesh index
 * @n_points: (out): number of points
 *
 * Returns: (transfer none) (array length=n_points): the points of every
 *   face of the submesh, face after face
 */
const LfMeshPoint *
lf_mesh_get_submesh_points(
	LfMesh *self,
	guint   submesh,
	guint  *n_points
);

/**
 * lf_mesh_get_submesh_faces:
 * @self: an #LfMesh
 * @submesh: a submesh index
 * @n_faces: (out): number of faces
 *
 * Returns: (transfer none) (array length=n_faces): point count of each
 *   face, in the order the points are stored
 */
const guint *
lf_mesh_get_submesh_faces(
	LfMesh *self,
	guint   submesh,
	guint  *n_faces
);

/**
 * lf_mesh_triangulate_submesh:
 * @self: an #LfMesh
 * @submesh: a submesh index
 * @n_indices: (out): number of indices (3 per triangle)
 *
 * Fans each face from its first point as (first, next, next + 1):
 * counter-clockwise around the stored face normal once the points go
 * through lf_coords_df_to_engine() (a rotation), so faces are
 * front-facing from the side they face in OpenGL.  This is the reverse
 * of Daggerfall Unity's order, which relies on Unity's mirrored axis
 * and clockwise front faces.
 *
 * Returns: (transfer full) (array length=n_indices): indices into the
 *   submesh's points; free with g_free()
 */
guint32 *
lf_mesh_triangulate_submesh(
	LfMesh *self,
	guint   submesh,
	guint  *n_indices
);

/**
 * lf_mesh_get_triangle_count:
 * @self: an #LfMesh
 *
 * Returns: total triangles over all submeshes
 */
guint
lf_mesh_get_triangle_count(LfMesh *self);

/**
 * lf_mesh_get_submesh_image:
 * @self: an #LfMesh
 * @submesh: a submesh index
 * @material: (out) (optional) (transfer none) (nullable): the material's
 *   key inside the mesh
 * @cutout: (out) (optional): whether texels with alpha below one half
 *   are discarded (glTF MASK and BLEND materials)
 *
 * The texture of a replacement material that brings its own image (a
 * glTF base colour texture, or its base colour alone): such a submesh
 * reports %LF_MESH_NO_TEXTURE from lf_mesh_get_submesh_texture() and
 * stores normalized UVs (0 .. 1) rather than texels.  Submeshes drawing
 * a Daggerfall texture return %NULL.
 *
 * Returns: (transfer none) (nullable): the CPU image, or %NULL
 */
GrlImage *
lf_mesh_get_submesh_image(
	LfMesh       *self,
	guint         submesh,
	const gchar **material,
	gboolean     *cutout
);

/**
 * lf_mesh_get_submesh_color:
 * @self: an #LfMesh
 * @submesh: a submesh index
 * @rgba: (out caller-allocates) (array fixed-size=4): the base colour
 *
 * The colour multiplied into the submesh's texture: white for ARCH3D
 * models and Daggerfall-textured replacement materials, the glTF base
 * colour factor for image submeshes.
 *
 * Returns: %FALSE (and white) when @submesh does not exist
 */
gboolean
lf_mesh_get_submesh_color(
	LfMesh *self,
	guint   submesh,
	guint8 *rgba
);

/**
 * lf_mesh_is_replacement:
 * @self: an #LfMesh
 *
 * Returns: %TRUE when the mesh was read from a replacement or added
 *   model file, or a mod bundle's prefab (docs/mods/models.org), rather
 *   than ARCH3D.BSA
 */
gboolean
lf_mesh_is_replacement(LfMesh *self);

/**
 * lf_mesh_get_source:
 * @self: an #LfMesh
 *
 * Returns: (transfer none) (nullable) (type filename): the model file a
 *   replacement was read from ("dfmod:<bundle>/<container path>" for a
 *   bundle's prefab), %NULL for ARCH3D models
 */
const gchar *
lf_mesh_get_source(LfMesh *self);

/**
 * lf_mesh_get_original:
 * @self: an #LfMesh
 *
 * The ARCH3D model a replacement stands for.  Builders read a model's
 * layout from it (static doors are the faces of its door textures, as
 * Daggerfall Unity keeps the original's doors for replaced models), so
 * a replacement never moves a door.
 *
 * Returns: (transfer none): the original, or @self when @self is not a
 *   replacement or replaces no ARCH3D model
 */
LfMesh *
lf_mesh_get_original(LfMesh *self);

/**
 * lf_mesh_get_collision:
 * @self: an #LfMesh
 *
 * Returns: which geometry collides for this mesh
 */
LfMeshCollision
lf_mesh_get_collision(LfMesh *self);

/**
 * lf_mesh_get_collision_mesh:
 * @self: an #LfMesh
 *
 * The mesh whose triangles collide in @self's place, following
 * lf_mesh_get_collision(); under %LF_MESH_COLLISION_MODEL a Daggerfall
 * Unity prefab with colliders (docs/mods/models.org) collides with
 * those shapes rather than its drawn triangles.
 *
 * Returns: (transfer none) (nullable): @self, its original, or %NULL
 *   when nothing collides
 */
LfMesh *
lf_mesh_get_collision_mesh(LfMesh *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMesh, lf_mesh_unref)

G_END_DECLS

#endif /* LF_MESH_H */

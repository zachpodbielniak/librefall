/*
 * lf-mw-mesh.h - renderable geometry from a Morrowind NIF
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_MESH_H
#define LF_MW_MESH_H

#include <glib-object.h>
#include <libregnum.h>
#include "lf-types.h"
#include "mw/lf-mw-nif.h"

G_BEGIN_DECLS

/**
 * LF_MW_UNITS_PER_METRE:
 *
 * Morrowind world units per metre (64 units to the yard).
 */
#define LF_MW_UNITS_PER_METRE (69.99125f)

/**
 * LF_MW_MESH_MAX_INFLUENCES:
 *
 * Bone influences kept per vertex (the strongest, renormalised).
 */
#define LF_MW_MESH_MAX_INFLUENCES (4)

/**
 * LfMwMaterial:
 * @diffuse: diffuse colour and the material alpha (RGBA, 0 .. 1)
 * @ambient: ambient colour
 * @specular: specular colour
 * @emissive: emissive colour
 * @glossiness: specular exponent
 * @alpha_blend: NiAlphaProperty blending is on
 * @src_blend: the blend source factor (NiAlphaProperty bits 1 .. 4)
 * @dst_blend: the blend destination factor (bits 5 .. 8)
 * @alpha_test: alpha testing is on
 * @alpha_test_function: the test function (bits 10 .. 12)
 * @alpha_threshold: the alpha test reference (0 .. 255)
 * @vertex_colors: the geometry has vertex colours to apply
 * @depth_test: z-buffer testing (on without a NiZBufferProperty)
 * @depth_write: z-buffer writing (on without a NiZBufferProperty)
 * @wireframe: NiWireframeProperty is on
 * @clamp_mode: the base texture's clamp mode (3 wraps both axes)
 * @filter_mode: the base texture's filter mode
 *
 * The effective render state of one submesh: the properties of the
 * geometry and every ancestor node, the nearest one winning.
 */
typedef struct {
	gfloat   diffuse[4];
	gfloat   ambient[3];
	gfloat   specular[3];
	gfloat   emissive[3];
	gfloat   glossiness;
	gboolean alpha_blend;
	guint    src_blend;
	guint    dst_blend;
	gboolean alpha_test;
	guint    alpha_test_function;
	guint    alpha_threshold;
	gboolean vertex_colors;
	gboolean depth_test;
	gboolean depth_write;
	gboolean wireframe;
	guint    clamp_mode;
	guint    filter_mode;
} LfMwMaterial;

#define LF_TYPE_MW_MESH (lf_mw_mesh_get_type())

/**
 * LfMwMesh:
 *
 * The drawable content of a NIF: one submesh per visible NiTriShape /
 * NiTriStrips (strips already converted to triangle lists), positions
 * and normals in the space of the file's root, the base texture's name
 * and UVs, vertex colours, the effective material, and for skinned
 * geometry the skin-space vertices, up to four bone influences per
 * vertex and each bone's inverse bind matrix (skinned positions are
 * posed by the skeleton the file stores).  The node hierarchy is kept as a skeleton
 * (names, parents, local and bind-pose world transforms) so
 * #LfMwAnimation tracks can drive it.
 *
 * Hidden geometry (AV flag 1), RootCollisionNode subtrees and particle
 * systems are not submeshes; the counts are kept.
 *
 * Coordinates stay in Morrowind's space: Z up, #LF_MW_UNITS_PER_METRE
 * units per metre.  lf_mw_mesh_get_engine_transform() gives the matrix
 * to the engine's Y-up metres.  Matrices are 16 floats, column-major
 * (the layout of #GrlMatrix and OpenGL).
 *
 * Reference-counted and immutable.
 */
typedef struct _LfMwMesh LfMwMesh;

GType
lf_mw_mesh_get_type(void) G_GNUC_CONST;

/**
 * lf_mw_mesh_new_from_nif:
 * @nif: a parsed NIF
 * @error: return location for a #GError
 *
 * Walks the scene graph from every root, composing transforms and
 * inheriting properties, and builds the submeshes.  Triangles or skin
 * weights that name vertices the geometry does not have, bones that
 * are not nodes, and node cycles are %LF_ERROR_INVALID_DATA.
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL
 */
LfMwMesh *
lf_mw_mesh_new_from_nif(
	LfMwNif  *nif,
	GError  **error
);

/**
 * lf_mw_mesh_ref:
 * @self: an #LfMwMesh
 *
 * Returns: (transfer full): @self
 */
LfMwMesh *
lf_mw_mesh_ref(LfMwMesh *self);

/**
 * lf_mw_mesh_unref:
 * @self: an #LfMwMesh
 */
void
lf_mw_mesh_unref(LfMwMesh *self);

/**
 * lf_mw_mesh_get_submesh_count:
 * @self: an #LfMwMesh
 *
 * Returns: the number of submeshes
 */
guint
lf_mw_mesh_get_submesh_count(LfMwMesh *self);

/**
 * lf_mw_mesh_get_vertex_count:
 * @self: an #LfMwMesh
 *
 * Returns: the vertices of every submesh
 */
guint
lf_mw_mesh_get_vertex_count(LfMwMesh *self);

/**
 * lf_mw_mesh_get_triangle_count:
 * @self: an #LfMwMesh
 *
 * Returns: the triangles of every submesh
 */
guint
lf_mw_mesh_get_triangle_count(LfMwMesh *self);

/**
 * lf_mw_mesh_get_skipped_counts:
 * @self: an #LfMwMesh
 * @out_hidden: (out) (optional): hidden shapes left out
 * @out_collision: (out) (optional): shapes under RootCollisionNode
 * @out_particles: (out) (optional): particle systems
 */
void
lf_mw_mesh_get_skipped_counts(
	LfMwMesh *self,
	guint    *out_hidden,
	guint    *out_collision,
	guint    *out_particles
);

/**
 * lf_mw_mesh_get_bounds:
 * @self: an #LfMwMesh
 * @out_min: (out caller-allocates) (array fixed-size=3): the minimum corner
 * @out_max: (out caller-allocates) (array fixed-size=3): the maximum corner
 *
 * Returns: %FALSE (and zero corners) when the mesh has no vertices
 */
gboolean
lf_mw_mesh_get_bounds(
	LfMwMesh *self,
	gfloat   *out_min,
	gfloat   *out_max
);

/**
 * lf_mw_mesh_get_submesh_name:
 * @self: an #LfMwMesh
 * @index: a submesh index
 *
 * Returns: (transfer none) (nullable): the shape's name
 */
const gchar *
lf_mw_mesh_get_submesh_name(
	LfMwMesh *self,
	guint     index
);

/**
 * lf_mw_mesh_get_submesh_texture:
 * @self: an #LfMwMesh
 * @index: a submesh index
 *
 * Returns: (transfer none) (nullable): the base texture's file name as
 *   the NIF stores it (resolve it with lf_mw_texture_resolve()), or
 *   %NULL for untextured geometry
 */
const gchar *
lf_mw_mesh_get_submesh_texture(
	LfMwMesh *self,
	guint     index
);

/**
 * lf_mw_mesh_get_submesh_material:
 * @self: an #LfMwMesh
 * @index: a submesh index
 * @out_material: (out caller-allocates): the effective material
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_mw_mesh_get_submesh_material(
	LfMwMesh     *self,
	guint         index,
	LfMwMaterial *out_material
);

/**
 * lf_mw_mesh_get_submesh_node:
 * @self: an #LfMwMesh
 * @index: a submesh index
 *
 * Returns: the skeleton node the shape hangs from, or -1
 */
gint
lf_mw_mesh_get_submesh_node(
	LfMwMesh *self,
	guint     index
);

/**
 * lf_mw_mesh_get_submesh_positions:
 * @self: an #LfMwMesh
 * @index: a submesh index
 * @out_n_vertices: (out): the vertex count
 *
 * Returns: (transfer none) (array length=out_n_vertices) (nullable):
 *   3 floats per vertex in root space; skinned shapes are posed by the
 *   skeleton as the file stores it
 */
const gfloat *
lf_mw_mesh_get_submesh_positions(
	LfMwMesh *self,
	guint     index,
	guint    *out_n_vertices
);

/**
 * lf_mw_mesh_get_submesh_normals:
 * @self: an #LfMwMesh
 * @index: a submesh index
 *
 * Returns: (transfer none) (nullable): 3 floats per vertex, unit length,
 *   or %NULL when the shape has no normals
 */
const gfloat *
lf_mw_mesh_get_submesh_normals(
	LfMwMesh *self,
	guint     index
);

/**
 * lf_mw_mesh_get_submesh_uvs:
 * @self: an #LfMwMesh
 * @index: a submesh index
 *
 * Returns: (transfer none) (nullable): 2 floats per vertex (the base
 *   texture's UV set), or %NULL
 */
const gfloat *
lf_mw_mesh_get_submesh_uvs(
	LfMwMesh *self,
	guint     index
);

/**
 * lf_mw_mesh_get_submesh_colors:
 * @self: an #LfMwMesh
 * @index: a submesh index
 *
 * Returns: (transfer none) (nullable): 4 bytes (RGBA) per vertex, or
 *   %NULL without vertex colours
 */
const guint8 *
lf_mw_mesh_get_submesh_colors(
	LfMwMesh *self,
	guint     index
);

/**
 * lf_mw_mesh_get_submesh_indices:
 * @self: an #LfMwMesh
 * @index: a submesh index
 * @out_n_indices: (out): the index count (3 per triangle)
 *
 * Returns: (transfer none) (array length=out_n_indices) (nullable): the
 *   triangle list
 */
const guint32 *
lf_mw_mesh_get_submesh_indices(
	LfMwMesh *self,
	guint     index,
	guint    *out_n_indices
);

/**
 * lf_mw_mesh_is_submesh_skinned:
 * @self: an #LfMwMesh
 * @index: a submesh index
 *
 * Returns: %TRUE when the shape has a NiSkinInstance
 */
gboolean
lf_mw_mesh_is_submesh_skinned(
	LfMwMesh *self,
	guint     index
);

/**
 * lf_mw_mesh_get_submesh_bones:
 * @self: an #LfMwMesh
 * @index: a submesh index
 * @out_n_bones: (out): the bone count
 *
 * Returns: (transfer none) (array length=out_n_bones) (nullable): the
 *   skeleton node of each bone
 */
const gint *
lf_mw_mesh_get_submesh_bones(
	LfMwMesh *self,
	guint     index,
	guint    *out_n_bones
);

/**
 * lf_mw_mesh_get_submesh_inverse_bind:
 * @self: an #LfMwMesh
 * @index: a submesh index
 * @bone: a bone of the submesh
 *
 * The matrix taking a skin-space position
 * (lf_mw_mesh_get_submesh_skin_positions()) into the bone's space: the
 * bone's NiSkinData offset times the skin's overall transform.  A
 * skinned vertex in any pose is the weighted sum of world(bone) *
 * inverse_bind(bone) * skin position.
 *
 * Returns: (transfer none) (array fixed-size=16) (nullable): 16 floats,
 *   column-major
 */
const gfloat *
lf_mw_mesh_get_submesh_inverse_bind(
	LfMwMesh *self,
	guint     index,
	guint     bone
);

/**
 * lf_mw_mesh_get_submesh_skin_positions:
 * @self: an #LfMwMesh
 * @index: a submesh index
 *
 * Returns: (transfer none) (nullable): the skinned shape's vertices as
 *   stored, in skin space (3 floats per vertex), or %NULL for rigid
 *   shapes
 */
const gfloat *
lf_mw_mesh_get_submesh_skin_positions(
	LfMwMesh *self,
	guint     index
);

/**
 * lf_mw_mesh_get_submesh_skin_normals:
 * @self: an #LfMwMesh
 * @index: a submesh index
 *
 * Returns: (transfer none) (nullable): the skinned shape's normals in
 *   skin space, or %NULL
 */
const gfloat *
lf_mw_mesh_get_submesh_skin_normals(
	LfMwMesh *self,
	guint     index
);

/**
 * lf_mw_mesh_get_submesh_weights:
 * @self: an #LfMwMesh
 * @index: a submesh index
 * @out_bone_indices: (out) (transfer none) (optional): 4 bone indices
 *   (into lf_mw_mesh_get_submesh_bones()) per vertex
 *
 * Returns: (transfer none) (nullable): 4 weights per vertex summing to
 *   1 (unused influences weigh 0), or %NULL for rigid shapes
 */
const gfloat *
lf_mw_mesh_get_submesh_weights(
	LfMwMesh      *self,
	guint          index,
	const guint8 **out_bone_indices
);

/**
 * lf_mw_mesh_get_node_count:
 * @self: an #LfMwMesh
 *
 * Returns: the skeleton's node count (every node reached from a root)
 */
guint
lf_mw_mesh_get_node_count(LfMwMesh *self);

/**
 * lf_mw_mesh_get_node_name:
 * @self: an #LfMwMesh
 * @node: a node index
 *
 * Returns: (transfer none) (nullable): the node's name
 */
const gchar *
lf_mw_mesh_get_node_name(
	LfMwMesh *self,
	guint     node
);

/**
 * lf_mw_mesh_get_node_parent:
 * @self: an #LfMwMesh
 * @node: a node index
 *
 * Returns: the parent node, or -1 for a root
 */
gint
lf_mw_mesh_get_node_parent(
	LfMwMesh *self,
	guint     node
);

/**
 * lf_mw_mesh_find_node:
 * @self: an #LfMwMesh
 * @name: a node name, any case
 *
 * Returns: the first node of that name, or -1
 */
gint
lf_mw_mesh_find_node(
	LfMwMesh    *self,
	const gchar *name
);

/**
 * lf_mw_mesh_get_node_local:
 * @self: an #LfMwMesh
 * @node: a node index
 *
 * Returns: (transfer none) (array fixed-size=16) (nullable): the node's
 *   transform relative to its parent, column-major
 */
const gfloat *
lf_mw_mesh_get_node_local(
	LfMwMesh *self,
	guint     node
);

/**
 * lf_mw_mesh_get_node_world:
 * @self: an #LfMwMesh
 * @node: a node index
 *
 * Returns: (transfer none) (array fixed-size=16) (nullable): the node's
 *   bind-pose transform in root space, column-major
 */
const gfloat *
lf_mw_mesh_get_node_world(
	LfMwMesh *self,
	guint     node
);

/**
 * lf_mw_mesh_get_engine_transform:
 * @out_matrix: (out caller-allocates): the matrix
 *
 * Fills the transform from Morrowind's Z-up units to the engine's
 * Y-up metres: x stays x, z becomes y, y becomes -z, scaled by
 * 1 / #LF_MW_UNITS_PER_METRE.
 */
void
lf_mw_mesh_get_engine_transform(GrlMatrix *out_matrix);

/**
 * lf_mw_mesh_add_to_batch: (skip)
 * @self: an #LfMwMesh
 * @batch: the batch to append to
 * @transform: (nullable): root space to world; %NULL uses
 *   lf_mw_mesh_get_engine_transform()
 * @material_base: submesh i uses material @material_base + i
 * @layer: the batch layer
 * @error: return location for a #GError
 *
 * Appends every submesh in its bind pose (CPU only; textures are set by
 * the caller with lrg_static_batch_set_material_texture(), e.g. from
 * lf_mw_texture_load()).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_mw_mesh_add_to_batch(
	LfMwMesh         *self,
	LrgStaticBatch   *batch,
	const GrlMatrix  *transform,
	guint             material_base,
	guint             layer,
	GError          **error
);

/**
 * lf_mw_mesh_write_obj:
 * @self: an #LfMwMesh
 * @obj_path: the .obj file to write
 * @mtl_name: (nullable): a material library to reference (written
 *   beside @obj_path, one material per submesh whose map_Kd is the
 *   texture's base name with a .png extension), or %NULL for none
 * @error: return location for a #GError
 *
 * Exports the bind pose as Wavefront OBJ in Morrowind units, Z up, one
 * group per submesh, for inspection in any modeller.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_mw_mesh_write_obj(
	LfMwMesh     *self,
	const gchar  *obj_path,
	const gchar  *mtl_name,
	GError      **error
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMwMesh, lf_mw_mesh_unref)

G_END_DECLS

#endif /* LF_MW_MESH_H */

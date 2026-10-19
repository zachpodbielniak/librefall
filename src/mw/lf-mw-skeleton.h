/*
 * lf-mw-skeleton.h - a posable Morrowind skeleton: the node tree of a
 * skeleton NIF (base_anim.nif, base_anim.1st.nif) with KF sampling,
 * blending, procedural rotations and world matrices
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_SKELETON_H
#define LF_MW_SKELETON_H

#include <glib-object.h>
#include "lf-types.h"
#include "mw/lf-mw-mesh.h"
#include "mw/lf-mw-animation.h"

G_BEGIN_DECLS

/**
 * LF_MW_SKELETON_ROOT_BONE:
 * The biped root whose horizontal translation is root motion.
 */
#define LF_MW_SKELETON_ROOT_BONE "Bip01"

#define LF_TYPE_MW_SKELETON (lf_mw_skeleton_get_type())

G_DECLARE_FINAL_TYPE(LfMwSkeleton, lf_mw_skeleton, LF, MW_SKELETON, GObject)

/**
 * LfMwSkeleton:
 * The nodes of a Morrowind mesh as a pose: each node keeps its bind
 * transform (translation, rotation quaternion, uniform scale) and a
 * current local pose; lf_mw_skeleton_update() turns the poses into
 * world (root-space, Morrowind units, Z up) matrices, 16 floats
 * column-major.  Animations (#LfMwAnimation, a KF) drive the nodes whose
 * names match their tracks, case-insensitively.
 */

/**
 * lf_mw_skeleton_new:
 * @mesh: the skeleton's mesh (its nodes are copied)
 * Returns: (transfer full): a skeleton in its bind pose
 */
LfMwSkeleton *
lf_mw_skeleton_new(LfMwMesh *mesh);

/**
 * lf_mw_skeleton_get_node_count:
 * @self: an #LfMwSkeleton
 * Returns: the number of nodes
 */
guint
lf_mw_skeleton_get_node_count(LfMwSkeleton *self);

/**
 * lf_mw_skeleton_find_node:
 * @self: an #LfMwSkeleton
 * @name: a node name, any case
 * Returns: the node, or -1
 */
gint
lf_mw_skeleton_find_node(
	LfMwSkeleton *self,
	const gchar  *name
);

/**
 * lf_mw_skeleton_get_node_name:
 * @self: an #LfMwSkeleton
 * @node: a node
 * Returns: (transfer none) (nullable): its name
 */
const gchar *
lf_mw_skeleton_get_node_name(
	LfMwSkeleton *self,
	guint         node
);

/**
 * lf_mw_skeleton_get_node_parent:
 * @self: an #LfMwSkeleton
 * @node: a node
 * Returns: the parent, or -1 for a root (or a bad @node)
 */
gint
lf_mw_skeleton_get_node_parent(
	LfMwSkeleton *self,
	guint         node
);

/**
 * lf_mw_skeleton_reset:
 * @self: an #LfMwSkeleton
 *
 * Puts every node back in its bind pose (call lf_mw_skeleton_update()).
 */
void
lf_mw_skeleton_reset(LfMwSkeleton *self);

/**
 * lf_mw_skeleton_apply_animation:
 * @self: an #LfMwSkeleton
 * @animation: a KF animation
 * @time: seconds on the animation's timeline
 * @weight: 1 replaces the animated channels, less blends from the
 *   current pose toward the sample (translation lerp, rotation nlerp)
 * @lock_root: keep %LF_MW_SKELETON_ROOT_BONE's horizontal (X, Y)
 *   translation at its bind value so walking plays in place
 *
 * Samples every track whose name is a node of the skeleton.
 *
 * Returns: the number of nodes driven
 */
guint
lf_mw_skeleton_apply_animation(
	LfMwSkeleton  *self,
	LfMwAnimation *animation,
	gfloat         time,
	gfloat         weight,
	gboolean       lock_root
);

/**
 * lf_mw_skeleton_apply_animation_branch:
 * @self: an #LfMwSkeleton
 * @animation: a KF animation
 * @time: seconds on the animation's timeline
 * @weight: as for lf_mw_skeleton_apply_animation()
 * @branch: the node whose subtree (itself included) is driven, such as
 *   "Bip01 Spine1" (the upper body) or "Bip01 L Clavicle" (the left arm)
 *
 * Samples the tracks of the nodes at or below @branch only, over
 * whatever pose the other nodes hold: one group layered over another
 * (gaps G8: a weapon held while walking, a shield raised).
 *
 * Returns: the number of nodes driven (0 when @branch is not a node)
 */
guint
lf_mw_skeleton_apply_animation_branch(
	LfMwSkeleton  *self,
	LfMwAnimation *animation,
	gfloat         time,
	gfloat         weight,
	const gchar   *branch
);

/**
 * lf_mw_skeleton_rotate_node:
 * @self: an #LfMwSkeleton
 * @node: a node
 * @axis: (array fixed-size=3): the rotation axis in the node's own space
 * @radians: the angle
 *
 * Turns the node's current local pose by the rotation (applied after the
 * pose's own rotation): procedural poses on top of an animation.
 *
 * Returns: %FALSE for a bad @node or a zero axis
 */
gboolean
lf_mw_skeleton_rotate_node(
	LfMwSkeleton *self,
	guint         node,
	const gfloat *axis,
	gfloat        radians
);

/**
 * lf_mw_skeleton_get_local_pose:
 * @self: an #LfMwSkeleton
 * @node: a node
 * @out_translation: (out caller-allocates) (array fixed-size=3) (optional): translation
 * @out_rotation: (out caller-allocates) (array fixed-size=4) (optional):
 *   rotation quaternion, w x y z
 * @out_scale: (out) (optional): uniform scale
 * Returns: %FALSE for a bad @node
 */
gboolean
lf_mw_skeleton_get_local_pose(
	LfMwSkeleton *self,
	guint         node,
	gfloat       *out_translation,
	gfloat       *out_rotation,
	gfloat       *out_scale
);

/**
 * lf_mw_skeleton_update:
 * @self: an #LfMwSkeleton
 *
 * Recomputes the world matrices from the local poses.
 */
void
lf_mw_skeleton_update(LfMwSkeleton *self);

/**
 * lf_mw_skeleton_get_world:
 * @self: an #LfMwSkeleton
 * @node: a node
 * Returns: (transfer none) (nullable) (array fixed-size=16): its world
 *   matrix as of the last lf_mw_skeleton_update()
 */
const gfloat *
lf_mw_skeleton_get_world(
	LfMwSkeleton *self,
	guint         node
);

/**
 * lf_mw_skeleton_get_bind_world:
 * @self: an #LfMwSkeleton
 * @node: a node
 * Returns: (transfer none) (nullable) (array fixed-size=16): its world
 *   matrix in the bind pose
 */
const gfloat *
lf_mw_skeleton_get_bind_world(
	LfMwSkeleton *self,
	guint         node
);

/**
 * lf_mw_skeleton_rotate_node_world:
 * @self: an #LfMwSkeleton, updated (lf_mw_skeleton_update())
 * @node: a node
 * @axis: (array fixed-size=3): the rotation axis in root space
 * @radians: the angle
 *
 * Turns the node (and with it its children) about its own origin by a
 * root-space rotation, then updates the worlds, so poses can be written
 * in the character's frame (Morrowind: X right, Y forward, Z up)
 * whatever the bones' own axes.
 *
 * Returns: %FALSE for a bad @node or a zero axis
 */
gboolean
lf_mw_skeleton_rotate_node_world(
	LfMwSkeleton *self,
	guint         node,
	const gfloat *axis,
	gfloat        radians
);

/**
 * lf_mw_matrix_multiply:
 * @a: (array fixed-size=16): left matrix
 * @b: (array fixed-size=16): right matrix
 * @out: (array fixed-size=16) (out caller-allocates): @a * @b (may not
 *   alias @a or @b)
 *
 * Column-major 4x4 product, the convention of every Morrowind matrix.
 */
void
lf_mw_matrix_multiply(
	const gfloat *a,
	const gfloat *b,
	gfloat       *out
);

/**
 * lf_mw_matrix_invert_rigid:
 * @m: (array fixed-size=16): a rotation, uniform scale and translation
 * @out: (array fixed-size=16) (out caller-allocates): its inverse (may
 *   not alias @m)
 */
void
lf_mw_matrix_invert_rigid(
	const gfloat *m,
	gfloat       *out
);

/**
 * lf_mw_matrix_compose:
 * @translation: (array fixed-size=3): translation
 * @rotation: (array fixed-size=4): unit quaternion, w x y z
 * @scale: uniform scale
 * @out: (array fixed-size=16) (out caller-allocates): T * R * S
 */
void
lf_mw_matrix_compose(
	const gfloat *translation,
	const gfloat *rotation,
	gfloat        scale,
	gfloat       *out
);

G_END_DECLS

#endif /* LF_MW_SKELETON_H */

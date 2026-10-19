/*
 * lf-mw-actor.h - a skinned Morrowind character: a skeleton, the body
 * parts of an #LfMwBodyPlan as GPU-skinned meshes, a weapon in the hand
 * or in its sheath, spell effects at the hands, KF playback and the
 * procedural poses
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_ACTOR_H
#define LF_MW_ACTOR_H

#include <glib-object.h>
#include <libregnum.h>
#include "lf-types.h"
#include "mw/lf-mw-vfs.h"
#include "mw/lf-mw-mesh.h"
#include "mw/lf-mw-animation.h"
#include "mw/lf-mw-skeleton.h"
#include "mw/lf-mw-body.h"
#include "mw/lf-mw-moves.h"

G_BEGIN_DECLS

#define LF_TYPE_MW_ACTOR (lf_mw_actor_get_type())

G_DECLARE_FINAL_TYPE(LfMwActor, lf_mw_actor, LF, MW_ACTOR, GObject)

/**
 * LfMwActor:
 * One Morrowind body.  Every dressed slot of the plan becomes one
 * #LrgSkinnedMesh per shape: skinned shapes follow the actor's
 * skeleton bones of the same names (a bone the skeleton lacks follows
 * the slot's attach node), rigid shapes ride their attach node, left
 * slots mirrored.  From a skins file ("Tri Chest", "Tri Left Hand 0",
 * ...) only the shapes named after the slot's node are taken.  Meshes
 * come from the #LfMwVfs (cached per VFS); textures are uploaded on the
 * first draw.  Everything but drawing runs headless.
 */

/**
 * lf_mw_actor_new:
 * @vfs: the Morrowind archives
 * @skeleton: the skeleton mesh (base_anim.nif or base_anim.1st.nif)
 * @plan: what the body wears
 * @error: return location for a #GError
 *
 * Parts whose mesh is missing or broken are skipped with a debug
 * message (lf_mw_actor_get_skipped_count()).
 *
 * Returns: (transfer full) (nullable): the actor, or %NULL with
 *   %LF_ERROR_NOT_FOUND when not one part could be built
 */
LfMwActor *
lf_mw_actor_new(
	LfMwVfs       *vfs,
	LfMwMesh      *skeleton,
	LfMwBodyPlan  *plan,
	GError       **error
);

/**
 * lf_mw_actor_load_mesh:
 * @vfs: the Morrowind archives
 * @model: a model path as records name it ("b\\B_N_Breton_M_Skins.NIF"),
 *   with or without the leading "meshes"
 * @error: return location for a #GError
 *
 * Loads and converts a NIF once per @vfs (the cache lives on the VFS).
 *
 * Returns: (transfer full) (nullable): the mesh
 */
LfMwMesh *
lf_mw_actor_load_mesh(
	LfMwVfs      *vfs,
	const gchar  *model,
	GError      **error
);

/**
 * lf_mw_actor_get_plan:
 * @self: an #LfMwActor
 * Returns: (transfer none): the plan it was built from
 */
LfMwBodyPlan *
lf_mw_actor_get_plan(LfMwActor *self);

/**
 * lf_mw_actor_get_skeleton:
 * @self: an #LfMwActor
 * Returns: (transfer none): the posed skeleton
 */
LfMwSkeleton *
lf_mw_actor_get_skeleton(LfMwActor *self);

/**
 * lf_mw_actor_get_part_count:
 * @self: an #LfMwActor
 * Returns: the number of skinned meshes (shapes of the parts)
 */
guint
lf_mw_actor_get_part_count(LfMwActor *self);

/**
 * lf_mw_actor_get_part_slot:
 * @self: an #LfMwActor
 * @index: a part
 * Returns: the slot it dresses
 */
LfMwPartSlot
lf_mw_actor_get_part_slot(
	LfMwActor *self,
	guint      index
);

/**
 * lf_mw_actor_get_part_mesh: (skip)
 * @self: an #LfMwActor
 * @index: a part
 * Returns: (transfer none) (nullable): its skinned mesh
 */
LrgSkinnedMesh *
lf_mw_actor_get_part_mesh(
	LfMwActor *self,
	guint      index
);

/**
 * lf_mw_actor_get_part_texture:
 * @self: an #LfMwActor
 * @index: a part
 * Returns: (transfer none) (nullable): its texture name
 */
const gchar *
lf_mw_actor_get_part_texture(
	LfMwActor *self,
	guint      index
);

/**
 * lf_mw_actor_is_part_skinned:
 * @self: an #LfMwActor
 * @index: a part
 * Returns: %TRUE when the shape follows several bones, %FALSE for a
 *   rigid shape riding its attach node
 */
gboolean
lf_mw_actor_is_part_skinned(
	LfMwActor *self,
	guint      index
);

/**
 * lf_mw_actor_get_skipped_count:
 * @self: an #LfMwActor
 * Returns: parts (and the weapon) whose mesh could not be built
 */
guint
lf_mw_actor_get_skipped_count(LfMwActor *self);

/**
 * lf_mw_actor_set_animation:
 * @self: an #LfMwActor
 * @animation: (nullable): the KF to play (xbase_anim.kf or
 *   xbase_anim.1st.kf)
 */
void
lf_mw_actor_set_animation(
	LfMwActor     *self,
	LfMwAnimation *animation
);

/**
 * lf_mw_actor_set_weapon:
 * @self: an #LfMwActor
 * @model: (nullable): the weapon mesh (a WEAP record's model), %NULL for
 *   none
 * @stance: how it is held
 * @error: return location for a #GError
 *
 * Returns: %FALSE when the mesh cannot be loaded (the old weapon stays)
 */
gboolean
lf_mw_actor_set_weapon(
	LfMwActor    *self,
	const gchar  *model,
	LfMwStance    stance,
	GError      **error
);

/**
 * lf_mw_actor_get_stance:
 * @self: an #LfMwActor
 * Returns: the weapon's stance (%LF_MW_STANCE_NONE without a weapon)
 */
LfMwStance
lf_mw_actor_get_stance(LfMwActor *self);

/**
 * lf_mw_actor_set_weapon_drawn:
 * @self: an #LfMwActor
 * @drawn: %TRUE in the hand, %FALSE in the sheath
 */
void
lf_mw_actor_set_weapon_drawn(
	LfMwActor *self,
	gboolean   drawn
);

/**
 * lf_mw_actor_get_weapon_drawn:
 * @self: an #LfMwActor
 * Returns: %TRUE when the weapon is in the hand
 */
gboolean
lf_mw_actor_get_weapon_drawn(LfMwActor *self);

/**
 * lf_mw_actor_set_sheathing:
 * @self: an #LfMwActor
 * @sheathing: show a put-away weapon in its sheath (else hide it)
 */
void
lf_mw_actor_set_sheathing(
	LfMwActor *self,
	gboolean   sheathing
);

/**
 * lf_mw_actor_get_weapon_matrix:
 * @self: an #LfMwActor, posed (lf_mw_actor_update_pose())
 * @out_matrix: (out caller-allocates) (array fixed-size=16): the weapon
 *   mesh's root-space matrix (the hand's weapon bone, or the sheath)
 * Returns: %FALSE without a visible weapon
 */
gboolean
lf_mw_actor_get_weapon_matrix(
	LfMwActor *self,
	gfloat    *out_matrix
);

/**
 * lf_mw_actor_play:
 * @self: an #LfMwActor
 * @motion: what the body does
 *
 * Plays lf_mw_motion_get_group() for the motion and the weapon's stance
 * (the weapon's stance only while drawn); a group the KF lacks falls
 * back to the plain group ("walkforward" for "walkforward2w"), then to
 * "idle".  Playing the motion already playing keeps its time.
 *
 * Returns: %TRUE when a group was found
 */
gboolean
lf_mw_actor_play(
	LfMwActor  *self,
	LfMwMotion  motion
);

/**
 * lf_mw_actor_attack:
 * @self: an #LfMwActor
 * @direction: the Daggerfall swing
 *
 * Plays the stance's attack for the swing (lf_mw_attack_for_swing(),
 * lf_mw_attack_get_markers()) once, then returns to the motion before.
 *
 * Returns: %TRUE when the KF has the attack
 */
gboolean
lf_mw_actor_attack(
	LfMwActor        *self,
	LfSwingDirection  direction
);

/**
 * lf_mw_actor_cast:
 * @self: an #LfMwActor
 * @effect_mesh: (nullable): an effect mesh to show at the hands
 *   (lf_mw_effect_get_mesh())
 *
 * Plays the spell cast once (with the spell stance) and shows the
 * effect for its length.
 *
 * Returns: %TRUE when the KF has the cast
 */
gboolean
lf_mw_actor_cast(
	LfMwActor   *self,
	const gchar *effect_mesh
);

/**
 * lf_mw_actor_show_effect:
 * @self: an #LfMwActor
 * @effect_mesh: an effect mesh path
 * @seconds: how long it shows (fading out)
 *
 * Shows the effect's shapes at the right hand; an effect made only of
 * particles shows its first texture on a camera-facing card instead.
 *
 * Returns: %FALSE when the mesh cannot be loaded
 */
gboolean
lf_mw_actor_show_effect(
	LfMwActor   *self,
	const gchar *effect_mesh,
	gfloat       seconds
);

/**
 * lf_mw_actor_get_effect_time:
 * @self: an #LfMwActor
 * Returns: the seconds the current effect still shows (0 without one)
 */
gfloat
lf_mw_actor_get_effect_time(LfMwActor *self);

/**
 * lf_mw_actor_get_motion:
 * @self: an #LfMwActor
 * Returns: the motion playing
 */
LfMwMotion
lf_mw_actor_get_motion(LfMwActor *self);

/**
 * lf_mw_actor_get_group:
 * @self: an #LfMwActor
 * Returns: (transfer none) (nullable): the KF group playing
 */
const gchar *
lf_mw_actor_get_group(LfMwActor *self);

/**
 * lf_mw_actor_get_time:
 * @self: an #LfMwActor
 * @out_start: (out) (optional): the range start
 * @out_stop: (out) (optional): the range stop
 * Returns: the KF time playing
 */
gfloat
lf_mw_actor_get_time(
	LfMwActor *self,
	gfloat    *out_start,
	gfloat    *out_stop
);

/**
 * lf_mw_actor_advance:
 * @self: an #LfMwActor
 * @delta: seconds
 *
 * Moves the animation on: loops wrap, a one-shot ends and returns to
 * the motion before it; the effect fades.
 */
void
lf_mw_actor_advance(
	LfMwActor *self,
	gfloat     delta
);

/**
 * lf_mw_actor_set_pose_phase:
 * @self: an #LfMwActor
 * @phase: 0 .. 1 through a procedural move (a parkour state's progress)
 */
void
lf_mw_actor_set_pose_phase(
	LfMwActor *self,
	gfloat     phase
);

/**
 * lf_mw_actor_set_body_pose:
 * @self: an #LfMwActor
 * @pose: photo mode's pose, %LF_BODY_POSE_STAND for none
 *
 * Gaps (G10): a pose turned over the playing group at the next
 * lf_mw_actor_update_pose() (lf_mw_body_pose_apply()).
 */
void
lf_mw_actor_set_body_pose(
	LfMwActor  *self,
	LfBodyPose  pose
);

/**
 * lf_mw_actor_get_body_pose:
 * @self: an #LfMwActor
 *
 * Returns: the pose set
 */
LfBodyPose
lf_mw_actor_get_body_pose(LfMwActor *self);

/**
 * lf_mw_actor_update_pose:
 * @self: an #LfMwActor
 *
 * Poses the skeleton (the KF at the current time, root locked, then the
 * motion's procedural pose) and every part's palette.
 */
void
lf_mw_actor_update_pose(LfMwActor *self);

/**
 * lf_mw_actor_get_bounds:
 * @self: an #LfMwActor, posed
 * @out_min: (out caller-allocates) (array fixed-size=3): minimum corner
 * @out_max: (out caller-allocates) (array fixed-size=3): maximum corner
 *
 * The posed parts' bounds in root space (Morrowind units, Z up).
 *
 * Returns: %FALSE without parts
 */
gboolean
lf_mw_actor_get_bounds(
	LfMwActor *self,
	gfloat    *out_min,
	gfloat    *out_max
);

/**
 * lf_mw_actor_draw:
 * @self: an #LfMwActor, posed
 * @transform: the model matrix from root space (Morrowind units, Z up)
 *   to the world, e.g. placement * lf_mw_mesh_get_engine_transform()
 *
 * Draws the parts, the weapon and the effect inside a 3D mode.
 */
void
lf_mw_actor_draw(
	LfMwActor       *self,
	const GrlMatrix *transform
);

/**
 * lf_mw_actor_release_gpu:
 * @self: an #LfMwActor
 *
 * Unloads the meshes from the GPU (they upload again when drawn).
 */
void
lf_mw_actor_release_gpu(LfMwActor *self);

/* --- gaps G8: arrows, the quiver and the shield --- */

/**
 * lf_mw_actor_set_ammo:
 * @self: an #LfMwActor
 * @model: (nullable): the ammunition's mesh (a Morrowind arrow, as the
 *   item map gives it), %NULL for none
 * @error: return location for a #GError
 *
 * The arrows a bow stance shows: fanned in our own quiver on the right
 * hip (Morrowind ships no quiver model) and nocked on the bow between
 * the shot's "shoot attach" and "shoot release" (on the bow's own
 * "ArrowBone", which the bow's controllers move).
 *
 * Returns: %FALSE when the mesh cannot be built
 */
gboolean
lf_mw_actor_set_ammo(
	LfMwActor    *self,
	const gchar  *model,
	GError      **error
);

/**
 * lf_mw_actor_set_ammo_count:
 * @self: an #LfMwActor
 * @count: the arrows carried (the quiver shows at most six; none: no
 *   nocked arrow)
 */
void
lf_mw_actor_set_ammo_count(
	LfMwActor *self,
	guint      count
);

/**
 * lf_mw_actor_get_quiver_count:
 * @self: an #LfMwActor
 *
 * Returns: the arrows drawn in the quiver (0 without a bow, ammunition
 *   or a third-person body)
 */
guint
lf_mw_actor_get_quiver_count(LfMwActor *self);

/**
 * lf_mw_actor_get_quiver_matrix:
 * @self: an #LfMwActor
 * @out_matrix: (out caller-allocates) (array fixed-size=16): the
 *   quiver's placement, root space (its bottom at the origin, its mouth
 *   up +Z)
 *
 * Returns: %TRUE while the quiver shows
 */
gboolean
lf_mw_actor_get_quiver_matrix(
	LfMwActor *self,
	gfloat    *out_matrix
);

/**
 * lf_mw_actor_get_arrow_matrix:
 * @self: an #LfMwActor
 * @out_matrix: (out caller-allocates) (array fixed-size=16): the nocked
 *   arrow's placement, root space
 *
 * Returns: %TRUE while an arrow is on the bow
 */
gboolean
lf_mw_actor_get_arrow_matrix(
	LfMwActor *self,
	gfloat    *out_matrix
);

/**
 * lf_mw_actor_block:
 * @self: an #LfMwActor
 *
 * Raises the shield once: the KF's "Shield: Block Start" .. "Block Stop"
 * over the left arm, on top of whatever the body plays.
 *
 * Returns: %FALSE without a shield or the group
 */
gboolean
lf_mw_actor_block(LfMwActor *self);

/**
 * lf_mw_actor_is_blocking:
 * @self: an #LfMwActor
 *
 * Returns: %TRUE while the shield is raised
 */
gboolean
lf_mw_actor_is_blocking(LfMwActor *self);

G_END_DECLS

#endif /* LF_MW_ACTOR_H */

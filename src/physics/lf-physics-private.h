/*
 * lf-physics-private.h - in-library helpers of the physics layer
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  Used by LfPlayerMotor (ground
 * snapping control, crouch clearance, moving platforms) and LfCameraRig
 * (spring arm rays that ignore trigger-only objects).
 */

#ifndef LF_PHYSICS_PRIVATE_H
#define LF_PHYSICS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * LF_PARKOUR_X_AIR_CLIMB:
 * Gaps (G10): parkour flag beyond LfParkourFlags (kept out of the public
 * enum): a free climb may also start from the air (Forward and Jump held
 * against a sheer wall in a fall or a jump), not only from the ground.
 */
#define LF_PARKOUR_X_AIR_CLIMB (1u << 7)

/*
 * LF_PARKOUR_X_CRACKS / _EAVE_SHIMMY / _WALL_RUN:
 * Gaps (G10, M10 U10.4): Parkour-Arc's crack scans (a free climber's hands
 * in a seam, a recess or an inside corner rest the grip and climb a
 * little faster), the shimmy along an eave's edge, and the wall run (a
 * running jump alongside a wall runs on along it for a moment).
 */
#define LF_PARKOUR_X_CRACKS      (1u << 8)
#define LF_PARKOUR_X_EAVE_SHIMMY (1u << 9)
#define LF_PARKOUR_X_WALL_RUN    (1u << 10)

/* every gaps flag beyond LfParkourFlags (what lf_player_motor_set_parkour() keeps) */
#define LF_PARKOUR_X_ALL (LF_PARKOUR_X_AIR_CLIMB | LF_PARKOUR_X_CRACKS | LF_PARKOUR_X_EAVE_SHIMMY | LF_PARKOUR_X_WALL_RUN)

/*
 * lf_player_motor_get_parkour_crack:
 * Gaps (G10): whether the free climber's hands found a crack this step.
 */
gboolean
lf_player_motor_get_parkour_crack(LfPlayerMotor *self);

/*
 * lf_player_motor_set_parkour_gate / _take_gate_refusal:
 * Gaps (G10): the climbing gate of Roleplay and Realism: the free climb
 * starts only with a Climbing skill of @gate or more (0: no gate).  The
 * refusal is reported once per attempt (TRUE once) so the session can say it.
 */
void
lf_player_motor_set_parkour_gate(
	LfPlayerMotor *self,
	gint           gate
);

gboolean
lf_player_motor_take_gate_refusal(LfPlayerMotor *self);

/*
 * LF_COLLISION_WORLD_MIN_GROUND_Y:
 * Smallest normal Y lf_collision_world_probe_ground() accepts as
 * walkable (cos 45 degrees, LF_PLAYER_MOTOR_MAX_SLOPE).
 */
#define LF_COLLISION_WORLD_MIN_GROUND_Y (0.70710678f)

/*
 * lf_collision_world_move_capsule_snap:
 * lf_collision_world_move_capsule() with explicit ground snapping (the
 * public call snaps whenever the motion does not go up).  The motor
 * snaps only while it walks, never at the end of a jump or a fall.
 */
gboolean
lf_collision_world_move_capsule_snap(
	LfCollisionWorld *self,
	const gfloat     *feet,
	gfloat            radius,
	gfloat            height,
	const gfloat     *motion,
	gfloat            step_height,
	gfloat            max_slope_degrees,
	gboolean          snap,
	LfCollisionMove  *out_move
);

/*
 * lf_collision_world_raycast_solid:
 * lf_collision_world_raycast() that ignores objects without collision
 * geometry (static door trigger boxes): what a camera or a missile
 * collides with.
 */
gboolean
lf_collision_world_raycast_solid(
	LfCollisionWorld *self,
	const gfloat     *origin,
	const gfloat     *direction,
	gfloat            max_distance,
	LfCollisionHit   *out_hit
);

/*
 * lf_collision_world_can_stand:
 * TRUE when a capsule of radius and height at feet overlaps no static
 * or object geometry (standing up from a crouch).  Terrain is ignored:
 * it only ever lies below the feet.
 */
gboolean
lf_collision_world_can_stand(
	LfCollisionWorld *self,
	const gfloat     *feet,
	gfloat            radius,
	gfloat            height
);

/*
 * lf_collision_world_get_object_transform:
 * The transform the collision world currently uses for the object with
 * load_id (its last lf_collision_world_add_object() or
 * lf_collision_world_update_object()).  FALSE when no such object.
 */
gboolean
lf_collision_world_get_object_transform(
	LfCollisionWorld *self,
	guint64           load_id,
	LfTransform      *out
);

/*
 * lf_physics_transform_inverse:
 * Inverse of an affine transform; FALSE (out untouched) when singular
 * or not finite.
 */
gboolean
lf_physics_transform_inverse(
	const LfTransform *transform,
	LfTransform       *out
);

/*
 * lf_collision_world_count_walls:
 * Gaps G8 (U14.6): how many separate solid surfaces the segment from
 * @from to @to crosses (each hit moves the next ray 0.2 m past it), at most
 * @max_walls: what an occluded sound passes through.  Objects without
 * collision geometry (door triggers) do not count.
 */
guint
lf_collision_world_count_walls(
	LfCollisionWorld *self,
	const gfloat     *from,
	const gfloat     *to,
	guint             max_walls
);

G_END_DECLS

#endif /* LF_PHYSICS_PRIVATE_H */

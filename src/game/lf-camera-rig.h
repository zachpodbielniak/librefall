/*
 * lf-camera-rig.h - free, first-person and third-person cameras
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CAMERA_RIG_H
#define LF_CAMERA_RIG_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"

G_BEGIN_DECLS

/**
 * LF_CAMERA_RIG_EYE_HEIGHT:
 *
 * Eye height above the player's feet, engine units.
 */
#define LF_CAMERA_RIG_EYE_HEIGHT (1.7f)

/**
 * LF_CAMERA_RIG_WALK_SPEED:
 *
 * Walking speed, engine units per second ("run" doubles it).
 */
#define LF_CAMERA_RIG_WALK_SPEED (5.0f)

/**
 * LF_CAMERA_RIG_FLY_SPEED:
 *
 * Free camera speed, engine units per second ("run" quadruples it).
 */
#define LF_CAMERA_RIG_FLY_SPEED (12.0f)

/**
 * LF_CAMERA_RIG_GRAVITY:
 *
 * Downward acceleration while airborne, units per second squared.
 */
#define LF_CAMERA_RIG_GRAVITY (19.6f)

/**
 * LF_CAMERA_RIG_CLEARANCE:
 *
 * Room, engine units, the third-person camera keeps around itself: a
 * wall closer than this would be cut by the near plane and fill the
 * view (see lf_camera_rig_get_clearance()).
 */
#define LF_CAMERA_RIG_CLEARANCE (0.3f)

/**
 * LF_CAMERA_RIG_JUMP_HEIGHT:
 *
 * Apex height of a jump, engine units.
 */
#define LF_CAMERA_RIG_JUMP_HEIGHT (1.0f)

/**
 * LfRigInput:
 * @forward: -1..1, positive moves forward
 * @right: -1..1, positive moves right
 * @up: -1..1, free camera only
 * @run: faster movement
 * @jump: start a jump (first/third person, on the ground)
 *
 * Movement intent for one update, decoupled from devices so tests and
 * scripts can drive the rig.
 */
typedef struct {
	gfloat   forward;
	gfloat   right;
	gfloat   up;
	gboolean run;
	gboolean jump;
} LfRigInput;

/**
 * LfGroundFunc:
 * @x: engine X
 * @z: engine Z
 * @height: (out): ground height under (@x, @z)
 * @user_data: (closure): data given to lf_camera_rig_set_ground_func()
 *
 * Returns: %TRUE when there is ground under the point
 */
typedef gboolean (*LfGroundFunc)(gfloat x, gfloat z, gfloat *height, gpointer user_data);

#define LF_TYPE_CAMERA_RIG (lf_camera_rig_get_type())

G_DECLARE_FINAL_TYPE(LfCameraRig, lf_camera_rig, LF, CAMERA_RIG, GObject)

/**
 * LfCameraRig:
 *
 * The player's point of view.  Holds the player's feet position and a
 * view direction (yaw, pitch in degrees; yaw 0 looks along engine +Z,
 * 180 looks north) and derives the camera:
 *
 * - %LF_CAMERA_MODE_FIRST_PERSON: eye at the player's eye height;
 * - %LF_CAMERA_MODE_THIRD_PERSON: orbiting behind the player at
 *   `camera.distance` (then the zoom's distance, lf_camera_rig_zoom()),
 *   offset sideways by `camera.shoulder-offset`;
 * - %LF_CAMERA_MODE_FREE: a detached camera with its own position.
 *
 * Without a ground function the player keeps its height; with one,
 * walking follows the ground, jumps fall back to it.  Mode changes emit
 * %LF_HOOK_CAMERA_MODE_CHANGED (fields "mode", "previous").
 */

/**
 * lf_camera_rig_new:
 * @config: supplies camera.mode, camera.distance, camera.shoulder-offset
 * @hooks: (nullable): bus for mode change notifications
 *
 * Returns: (transfer full): a rig at the origin
 */
LfCameraRig *
lf_camera_rig_new(
	LfConfig  *config,
	LfHookBus *hooks
);

/**
 * lf_camera_rig_get_mode:
 * @self: an #LfCameraRig
 *
 * Returns: the current mode
 */
LfCameraMode
lf_camera_rig_get_mode(LfCameraRig *self);

/**
 * lf_camera_rig_set_mode:
 * @self: an #LfCameraRig
 * @mode: the new mode
 *
 * Entering free mode starts the free camera at the current eye.
 */
void
lf_camera_rig_set_mode(
	LfCameraRig  *self,
	LfCameraMode  mode
);

/**
 * lf_camera_rig_toggle_person:
 * @self: an #LfCameraRig
 *
 * Switches between first and third person (from free mode, returns to
 * the last body mode).
 */
void
lf_camera_rig_toggle_person(LfCameraRig *self);

/**
 * lf_camera_rig_toggle_free:
 * @self: an #LfCameraRig
 *
 * Enters free mode, or leaves it for the last body mode.
 */
void
lf_camera_rig_toggle_free(LfCameraRig *self);

/**
 * lf_camera_rig_set_player_position:
 * @self: an #LfCameraRig
 * @position: (array fixed-size=3): feet position
 */
void
lf_camera_rig_set_player_position(
	LfCameraRig  *self,
	const gfloat *position
);

/**
 * lf_camera_rig_get_player_position:
 * @self: an #LfCameraRig
 * @position: (out caller-allocates) (array fixed-size=3): feet position
 */
void
lf_camera_rig_get_player_position(
	LfCameraRig *self,
	gfloat      *position
);

/**
 * lf_camera_rig_translate:
 * @self: an #LfCameraRig
 * @offset: (array fixed-size=3): engine offset
 *
 * Moves the body and the free camera by @offset without touching the
 * vertical speed or the mode (a floating origin shift).
 */
void
lf_camera_rig_translate(
	LfCameraRig  *self,
	const gfloat *offset
);

/**
 * lf_camera_rig_set_look:
 * @self: an #LfCameraRig
 * @yaw: degrees, 0 = +Z, 90 = +X
 * @pitch: degrees, positive up, clamped to +-89
 */
void
lf_camera_rig_set_look(
	LfCameraRig *self,
	gfloat       yaw,
	gfloat       pitch
);

/**
 * lf_camera_rig_get_look:
 * @self: an #LfCameraRig
 * @yaw: (out) (optional): degrees
 * @pitch: (out) (optional): degrees
 */
void
lf_camera_rig_get_look(
	LfCameraRig *self,
	gfloat      *yaw,
	gfloat      *pitch
);

/**
 * lf_camera_rig_set_ground_func:
 * @self: an #LfCameraRig
 * @func: (scope notified) (closure user_data) (destroy destroy) (nullable):
 *   ground sampler, %NULL for none
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 */
void
lf_camera_rig_set_ground_func(
	LfCameraRig    *self,
	LfGroundFunc    func,
	gpointer        user_data,
	GDestroyNotify  destroy
);

/**
 * lf_camera_rig_update:
 * @self: an #LfCameraRig
 * @input: movement intent
 * @delta: seconds
 *
 * Moves the player (body modes) or the free camera.
 */
void
lf_camera_rig_update(
	LfCameraRig      *self,
	const LfRigInput *input,
	gfloat            delta
);

/**
 * lf_camera_rig_get_eye:
 * @self: an #LfCameraRig
 * @eye: (out caller-allocates) (array fixed-size=3): camera position
 */
void
lf_camera_rig_get_eye(
	LfCameraRig *self,
	gfloat      *eye
);

/**
 * lf_camera_rig_get_clearance:
 * @self: an #LfCameraRig
 * @max_distance: how far to look, engine units
 *
 * How far the camera's eye (lf_camera_rig_get_eye()) is from the
 * nearest solid geometry of the rig's collision world: the shortest of
 * fourteen rays (the six axes and the eight diagonals) cast from the
 * eye.  The third-person spring arm keeps this at least
 * %LF_CAMERA_RIG_CLEARANCE so the near plane never cuts a wall beside
 * the camera (M7 acceptance); windowed checks assert it through
 * lf.test.camera_clearance().
 *
 * Returns: the distance, @max_distance when nothing is that close, or
 *   -1 without a collision world
 */
gfloat
lf_camera_rig_get_clearance(
	LfCameraRig *self,
	gfloat       max_distance
);

/**
 * lf_camera_rig_get_body_visible:
 * @self: an #LfCameraRig
 *
 * Whether the third-person body should be drawn: the rig is in third
 * person and its spring arm is long enough to frame the body.  When
 * walls squeeze the arm below a metre (a doorway, the trench of a
 * dungeon entrance) the eye moves into the head, looking ahead as in
 * first person, until the arm has room again (M7 acceptance).
 *
 * Returns: %TRUE when the body is in view
 */
gboolean
lf_camera_rig_get_body_visible(LfCameraRig *self);

/**
 * lf_camera_rig_set_force_body:
 * @self: an #LfCameraRig
 * @force: whether the body shows whatever the spring arm allows
 *
 * M21 (U21.5): photo mode's camera is not the rig's, so the squeezed
 * arm that would hide the body (a doorway) does not apply; in third
 * person lf_camera_rig_get_body_visible() is then always %TRUE.
 */
void
lf_camera_rig_set_force_body(
	LfCameraRig *self,
	gboolean     force
);

/**
 * lf_camera_rig_get_force_body:
 * @self: an #LfCameraRig
 *
 * Returns: whether the body is forced visible in third person
 */
gboolean
lf_camera_rig_get_force_body(LfCameraRig *self);

/**
 * lf_camera_rig_get_target:
 * @self: an #LfCameraRig
 * @target: (out caller-allocates) (array fixed-size=3): point looked at
 */
void
lf_camera_rig_get_target(
	LfCameraRig *self,
	gfloat      *target
);

/**
 * lf_camera_rig_set_body_driven:
 * @self: an #LfCameraRig
 * @driven: %TRUE when an #LfPlayerMotor owns the body
 *
 * M2: with a driven body, lf_camera_rig_update() moves only the free
 * camera; in first and third person the body stays where
 * lf_camera_rig_set_player_position() put it (the motor's feet each
 * frame), and the ground function is ignored.  Default %FALSE (the
 * viewer behaviour).
 */
void
lf_camera_rig_set_body_driven(
	LfCameraRig *self,
	gboolean     driven
);

/**
 * lf_camera_rig_set_eye_height:
 * @self: an #LfCameraRig
 * @height: eye height above the feet (crouching lowers it); the default
 *   is %LF_CAMERA_RIG_EYE_HEIGHT
 */
void
lf_camera_rig_set_eye_height(
	LfCameraRig *self,
	gfloat       height
);

/**
 * lf_camera_rig_set_view_offset:
 * @self: an #LfCameraRig
 * @side: eye offset along the view's right, engine units
 * @pitch: degrees added to the view's pitch
 * @yaw: degrees added to the view's yaw
 *
 * The first-person head bob (#LfHeadBobber): moves the eye sideways and
 * nods the view without changing the look (lf_camera_rig_get_look()).
 * The vertical part of the bob goes into the eye height.  Other camera
 * modes ignore it.  0, 0, 0 (the default) turns it off.
 */
void
lf_camera_rig_set_view_offset(
	LfCameraRig *self,
	gfloat       side,
	gfloat       pitch,
	gfloat       yaw
);

/**
 * lf_camera_rig_set_collision_world:
 * @self: an #LfCameraRig
 * @world: (nullable): geometry the third-person camera must not pass
 *   through, %NULL for none
 *
 * Third-person spring arm: the camera distance shrinks to the first
 * hit between the player's head and the desired camera position
 * (lf_collision_world_raycast()), and eases back out.
 */
void
lf_camera_rig_set_collision_world(
	LfCameraRig      *self,
	LfCollisionWorld *world
);

/**
 * lf_camera_rig_add_recoil:
 * @self: an #LfCameraRig
 * @strength: the configured strength (`controls.camera-recoil`)
 * @damage_fraction: damage taken as a fraction of maximum health
 *
 * Sways the first-person view when the player is hit (Daggerfall
 * Unity's CameraRecoiler): hits above 2% of maximum health start a
 * sinusoidal sway along a fresh axis whose amplitude (up to 50 degrees
 * times the strength's share: low 25%, medium 50%, high 75%, very high
 * 100%, scaled by the damage) decays linearly over 2.5 to 5 seconds
 * (longer for heavier hits); a new hit restarts it.
 * lf_camera_rig_update() advances it and lf_camera_rig_get_target()
 * applies it in first person; the look the motor uses never changes.
 * %LF_CAMERA_RECOIL_OFF does nothing.
 */
void
lf_camera_rig_add_recoil(
	LfCameraRig    *self,
	LfCameraRecoil  strength,
	gfloat          damage_fraction
);

/**
 * lf_camera_rig_zoom:
 * @self: an #LfCameraRig
 * @notches: mouse wheel notches; positive zooms in (towards first
 *   person), negative out
 *
 * M8 (U8.4): the third-person spring arm's zoom (libregnum's
 * #LrgCameraZoom, `camera.zoom-*`).  Each notch moves the arm's target
 * by `camera.zoom-step`; the arm eases there at `camera.zoom-speed` in
 * lf_camera_rig_update().  Zooming in past the near end
 * (`camera.zoom-min-distance`) lets the arm reach it and then crosses
 * into first person; zooming out of first person enters third person
 * with the arm at its near end.  Mode changes emit
 * %LF_HOOK_CAMERA_MODE_CHANGED as lf_camera_rig_set_mode() does.  The
 * free camera does not zoom.
 *
 * Returns: %TRUE when the zoom changed
 */
gboolean
lf_camera_rig_zoom(
	LfCameraRig *self,
	gfloat       notches
);

/**
 * lf_camera_rig_set_distance:
 * @self: an #LfCameraRig
 * @distance: the arm's length, engine units; 0 or less enters first
 *   person
 *
 * Jumps the zoom (no easing): a positive distance enters third person
 * at @distance within the zoom's limits and becomes the distance the
 * first / third person toggle returns to.  The free camera ignores it.
 */
void
lf_camera_rig_set_distance(
	LfCameraRig *self,
	gfloat       distance
);

/**
 * lf_camera_rig_get_distance:
 * @self: an #LfCameraRig
 *
 * The third-person arm's wanted length now (walls may shorten the arm
 * that is used, see lf_camera_rig_get_clearance()).
 *
 * Returns: the length, 0 outside third person
 */
gfloat
lf_camera_rig_get_distance(LfCameraRig *self);

/**
 * lf_camera_rig_get_zoom_target:
 * @self: an #LfCameraRig
 *
 * Returns: the length the arm eases to, 0 outside third person
 */
gfloat
lf_camera_rig_get_zoom_target(LfCameraRig *self);

/**
 * lf_camera_rig_is_zoom_crossing:
 * @self: an #LfCameraRig
 *
 * Returns: %TRUE while the arm eases to its near end to cross into
 *   first person
 */
gboolean
lf_camera_rig_is_zoom_crossing(LfCameraRig *self);

/**
 * lf_camera_rig_set_zoom_limits:
 * @self: an #LfCameraRig
 * @min_distance: the arm's near end, where zooming in crosses into first
 *   person (non-positive keeps it)
 * @max_distance: its far end (non-positive keeps it)
 * @step: distance per wheel notch (non-positive keeps it)
 * @speed: easing rate per second, 0 jumps (negative keeps it)
 *
 * lf_camera_rig_new() takes them from `camera.zoom-min-distance`,
 * `camera.zoom-max-distance`, `camera.zoom-step` and `camera.zoom-speed`.
 */
void
lf_camera_rig_set_zoom_limits(
	LfCameraRig *self,
	gfloat       min_distance,
	gfloat       max_distance,
	gfloat       step,
	gfloat       speed
);

/**
 * lf_camera_rig_get_zoom_limits:
 * @self: an #LfCameraRig
 * @min_distance: (out) (optional): the near end
 * @max_distance: (out) (optional): the far end
 */
void
lf_camera_rig_get_zoom_limits(
	LfCameraRig *self,
	gfloat      *min_distance,
	gfloat      *max_distance
);

G_END_DECLS


#endif /* LF_CAMERA_RIG_H */

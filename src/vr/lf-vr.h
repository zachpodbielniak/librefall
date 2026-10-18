/*
 * lf-vr.h - playing in a headset: the VR runtime, the input, the panel
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.7.  `--vr` (video.vr) starts the game in a headset
 * through libregnum's OpenXR service.  An #LfVr owns the service (any
 * #LrgVRService: #LrgOpenXRService in the game, a simulated #LrgVRStub in
 * tests), the #LfVrRig that maps tracking space into the world, a
 * gesture tracker per hand and the UI's #LfVrPanel.  Each frame
 * lf_vr_update() reads the headset and the controllers into an
 * #LfVrFrame (head look, movement, turning, aim rays, button presses,
 * swings, thrusts, the vignette), and lf_vr_apply() acts on the session
 * and the UI with it; the game draws both eyes from the rig
 * (src/game/lf-game-vr.c).  Without a runtime, --vr fails with a clear
 * message and exit status 9.  See docs/vr/00_index.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_VR_H
#define LF_VR_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "ui/lf-ui-manager.h"
#include "vr/lf-vr-rig.h"
#include "vr/lf-vr-gesture.h"
#include "vr/lf-vr-panel.h"

G_BEGIN_DECLS

/**
 * LF_VR_NEAR_CLIP:
 *
 * Near clip distance of the eyes, engine units (metres).
 */
#define LF_VR_NEAR_CLIP (0.05f)

/**
 * LF_VR_TRIGGER_DOWN:
 *
 * Trigger pull (0 .. 1) that counts as held.
 */
#define LF_VR_TRIGGER_DOWN (0.6f)

/**
 * LfVrFrame:
 * @head_tracked: the headset reported a pose this frame
 * @head: the head's engine position
 * @head_yaw: the head's heading, degrees (#LfCameraRig convention): the
 *   camera's look
 * @head_pitch: degrees, positive up
 * @move_forward: the movement stick, -1 .. 1 (forward positive)
 * @move_right: -1 .. 1 (right positive)
 * @run: the movement stick is clicked down
 * @turned: degrees the body turned to the right this frame
 * @aim_valid: the main hand is tracked and @aim_origin / @aim_direction
 *   hold its ray
 * @aim_origin: the main hand's ray origin, engine space
 * @aim_direction: its unit direction
 * @offhand_valid: the off hand is tracked
 * @offhand_origin: the off hand's position, engine space
 * @offhand_direction: the off hand's pointing direction
 * @trigger_held: the main hand's trigger is down
 * @trigger_pressed: it went down this frame
 * @activate: the main hand's A button went down (activate along the aim)
 * @jump: the main hand's B button went down
 * @ready_weapon: the off hand's A (X on Touch-style controllers) went
 *   down (draw or sheathe)
 * @cast: the off hand's trigger went down, or it thrust ahead
 * @menu: a menu button went down (Escape: the pause menu, or back out
 *   of a window)
 * @recenter: the main hand's stick was clicked (recentre and
 *   recalibrate)
 * @swing: a swing of the main hand, %LF_SWING_DIRECTION_NONE for none
 * @vignette: the comfort vignette, 0 (open) .. 1 (closed)
 *
 * One frame of headset input, as lf_vr_update() reads it.
 */
typedef struct {
	gboolean         head_tracked;
	gfloat           head[3];
	gfloat           head_yaw;
	gfloat           head_pitch;
	gfloat           move_forward;
	gfloat           move_right;
	gboolean         run;
	gfloat           turned;
	gboolean         aim_valid;
	gfloat           aim_origin[3];
	gfloat           aim_direction[3];
	gboolean         offhand_valid;
	gfloat           offhand_origin[3];
	gfloat           offhand_direction[3];
	gboolean         trigger_held;
	gboolean         trigger_pressed;
	gboolean         activate;
	gboolean         jump;
	gboolean         ready_weapon;
	gboolean         cast;
	gboolean         menu;
	gboolean         recenter;
	LfSwingDirection swing;
	gfloat           vignette;
} LfVrFrame;

#define LF_TYPE_VR (lf_vr_get_type())

G_DECLARE_FINAL_TYPE(LfVr, lf_vr, LF, VR, GObject)

/**
 * lf_vr_probe:
 * @runtime_name: (out) (optional) (transfer full) (nullable): the OpenXR
 *   runtime's name and version
 * @system_name: (out) (optional) (transfer full) (nullable): the
 *   headset's name
 * @error: return location for a #GError
 *
 * Whether `--vr` can start: an OpenXR build of libregnum, an active
 * runtime and a connected headset (lrg_openxr_service_probe()), checked
 * before any window opens.
 *
 * Returns: %TRUE when a headset is ready; otherwise %FALSE with an error
 *   in the %LRG_VR_ERROR domain
 */
gboolean
lf_vr_probe(
	gchar  **runtime_name,
	gchar  **system_name,
	GError **error
);

/**
 * lf_vr_new: (skip)
 * @config: the configuration (the vr.* options, followed live)
 * @service: (nullable): the VR service to use, %NULL for a new
 *   #LrgOpenXRService
 *
 * Returns: (transfer full): a VR layer, not started
 */
LfVr *
lf_vr_new(
	LfConfig     *config,
	LrgVRService *service
);

/**
 * lf_vr_get_service: (skip)
 * @self: an #LfVr
 *
 * Returns: (transfer none): the VR service
 */
LrgVRService *
lf_vr_get_service(LfVr *self);

/**
 * lf_vr_get_rig:
 * @self: an #LfVr
 *
 * Returns: (transfer none): the tracking-to-world rig
 */
LfVrRig *
lf_vr_get_rig(LfVr *self);

/**
 * lf_vr_get_panel:
 * @self: an #LfVr
 *
 * Returns: (transfer none): the UI panel
 */
LfVrPanel *
lf_vr_get_panel(LfVr *self);

/**
 * lf_vr_get_main_hand: (skip)
 * @self: an #LfVr
 *
 * Returns: the hand that aims, swings and activates (vr.main-hand)
 */
LrgVRHand
lf_vr_get_main_hand(LfVr *self);

/**
 * lf_vr_start:
 * @self: an #LfVr
 * @error: return location for a #GError
 *
 * Initializes the service (an OpenXR session bound to the current GL
 * context).  A failure leaves the layer stopped and reusable.
 *
 * Returns: %TRUE when the headset runs; otherwise %FALSE with an error
 *   in the %LRG_VR_ERROR domain
 */
gboolean
lf_vr_start(
	LfVr    *self,
	GError **error
);

/**
 * lf_vr_stop:
 * @self: an #LfVr
 *
 * Shuts the service down; does nothing when stopped.
 */
void
lf_vr_stop(LfVr *self);

/**
 * lf_vr_is_running:
 * @self: an #LfVr
 *
 * Returns: %TRUE between a successful lf_vr_start() and lf_vr_stop()
 */
gboolean
lf_vr_is_running(LfVr *self);

/**
 * lf_vr_should_quit:
 * @self: an #LfVr
 *
 * Returns: %TRUE once the runtime asked the game to exit (a quit from
 *   the headset's dashboard)
 */
gboolean
lf_vr_should_quit(LfVr *self);

/**
 * lf_vr_update:
 * @self: an #LfVr
 * @anchor: (array fixed-size=3): the camera rig's first-person eye this
 *   frame (lf_vr_rig_set_anchor())
 * @delta: seconds since the last update
 * @frame: (out caller-allocates): what the headset and the controllers
 *   did
 *
 * Polls the service, maps the head and the hands into the world, turns
 * the body with the turn stick (comfort turning), follows the hands'
 * gestures and moves the vignette with the anchor's speed and the
 * turning.  A stopped layer reports an empty frame.
 */
void
lf_vr_update(
	LfVr         *self,
	const gfloat *anchor,
	gfloat        delta,
	LfVrFrame    *frame
);

/**
 * lf_vr_apply:
 * @self: an #LfVr
 * @session: (nullable): the session to act on
 * @ui: (nullable): the UI
 * @ui_modal: a window (or the front end's menus) wants the pointer
 * @frame: a frame from lf_vr_update()
 *
 * Acts on @frame.  The session aims along the main hand's ray
 * (lf_session_set_aim_ray()).  While @ui_modal the panel stands where
 * the player looked when the window opened and the main hand points and
 * clicks on it with the trigger; otherwise the panel follows the head
 * (the HUD) and the frame plays: activate (lf_session_activate()), a
 * swing strikes in its direction (lf_melee_attack()), the trigger draws
 * a bow, cast releases the ready spell (or readies the last one),
 * ready-weapon draws or sheathes.  Swings and casts pulse the hand's
 * haptics.  Jump, menu and the movement itself are the game's (its
 * input and motor).
 *
 * Returns: %TRUE when the UI consumed a click this frame
 */
gboolean
lf_vr_apply(
	LfVr            *self,
	LfSession       *session,
	LfUiManager     *ui,
	gboolean         ui_modal,
	const LfVrFrame *frame
);

G_END_DECLS

#endif /* LF_VR_H */

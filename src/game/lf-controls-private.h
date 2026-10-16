/*
 * lf-controls-private.h - per-frame movement and look from the input
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed, not scanned.  LfGame turns the bound actions and the
 * gamepad's sticks into this frame's movement and look through
 * LfControls (M7 acceptance, the Daggerfall Unity controls the parity
 * audit listed as missing):
 *
 *   - auto-run (DFU AutoRun): a toggle that walks forwards and runs;
 *     moving backwards cancels it (InputManager.ToggleAutorun,
 *     PlayerSpeedChanger.CaptureInputSpeedAdjustment);
 *   - slide (DFU Slide, classic Daggerfall's side step modifier): while
 *     held the turn keys strafe instead of turning;
 *   - look-up, look-down and center-view (DFU LookUp, LookDown,
 *     CenterView): key look at the keyboard turn rate, and the view
 *     levelled;
 *   - the left stick walks with an analog speed (DFU
 *     FindInputAxisActions: the lean past the dead zone over
 *     controls.joystick-movement-threshold), the right stick looks
 *     (controls.joystick-look-sensitivity);
 *   - mouse look smoothing (DFU PlayerMouseLook.ApplySmoothing with
 *     controls.mouse-smoothing, scaled for the frame rate);
 *   - the gamepad's UI pointer (DFU's controller cursor): while a window
 *     has the pointer, the left stick moves it
 *     (controls.joystick-cursor-sensitivity) and the ui-click,
 *     ui-right-click, ui-middle-click and ui-back actions click and
 *     close (DFU JoystickUIActions).
 *
 * Ports Daggerfall Unity's InputManager, PlayerMouseLook and
 * PlayerSpeedChanger (Copyright (C) 2009-2023 Daggerfall Workshop, MIT
 * License; see docs/licenses.org).
 */

#ifndef LF_CONTROLS_PRIVATE_H
#define LF_CONTROLS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* degrees per second of the turn and key look keys */
#define LF_CONTROLS_KEY_TURN_RATE (90.0f)
/* degrees per second of the right stick at full lean and sensitivity 1 */
#define LF_CONTROLS_STICK_LOOK_RATE (120.0f)
/* pixels per second of the pad's UI pointer at full lean, sensitivity 1 */
#define LF_CONTROLS_STICK_CURSOR_RATE (600.0f)

typedef struct {
	gboolean auto_run;          /* the auto-run toggle */
	gfloat   look_pending[2];   /* mouse look not applied yet: yaw, pitch */
	gboolean cursor_active;     /* the pad moved the UI pointer last */
	gfloat   cursor[2];         /* the pad's UI pointer, screen pixels */
	gfloat   last_mouse[2];     /* the mouse pointer seen last */
	gboolean mouse_seen;
} LfControls;

typedef struct {
	gfloat   forward;   /* -1 .. 1 */
	gfloat   right;     /* -1 .. 1 */
	gfloat   up;        /* jump minus crouch, free camera and swimming */
	gboolean run;
	gfloat   turn;      /* degrees added to the yaw (left positive) */
	gfloat   pitch;     /* degrees added to the pitch (up positive) */
	gboolean center;    /* center-view: the pitch goes to 0 */
} LfControlsFrame;

/* a fresh state: no auto-run, nothing pending */
void
lf_controls_init(LfControls *self);

/*
 * this frame's movement and key / stick look from @input (polled this
 * frame) and @config, @delta seconds long
 */
void
lf_controls_frame(
	LfControls      *self,
	LfInput         *input,
	LfConfig        *config,
	gfloat           delta,
	LfControlsFrame *out
);

/* mouse look in degrees (left and up positive), applied with smoothing */
void
lf_controls_add_mouse_look(
	LfControls *self,
	gfloat      yaw,
	gfloat      pitch
);

/*
 * the share of the pending mouse look for this frame: all of it without
 * smoothing, else DFU's weighted average scaled to @delta (a 0 frame
 * applies nothing while smoothing)
 */
void
lf_controls_take_mouse_look(
	LfControls *self,
	gdouble     smoothing,
	gfloat      delta,
	gfloat     *yaw,
	gfloat     *pitch
);

/* drops the pending mouse look (a teleport, a window opened) */
void
lf_controls_clear_mouse_look(LfControls *self);

/*
 * The pointer a window gets this frame: the mouse at (@mouse_x,
 * @mouse_y), or once the left stick leans past the dead zone the pad's
 * pointer, starting from the mouse and moving at
 * controls.joystick-cursor-sensitivity, kept inside the @width x
 * @height window until the mouse moves again.  Returns TRUE while the
 * pad's pointer is the one used (the game draws it).
 */
gboolean
lf_controls_pointer(
	LfControls *self,
	LfInput    *input,
	LfConfig   *config,
	gfloat      delta,
	gfloat      mouse_x,
	gfloat      mouse_y,
	gint        width,
	gint        height,
	gfloat     *x,
	gfloat     *y
);

G_END_DECLS

#endif /* LF_CONTROLS_PRIVATE_H */

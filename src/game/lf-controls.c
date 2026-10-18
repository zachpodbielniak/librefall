/*
 * lf-controls.c - per-frame movement and look from the input
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 acceptance: auto-run, slide, key look, analog sticks, mouse look
 * smoothing and the gamepad's UI pointer (see lf-controls-private.h).
 * Ports Daggerfall Unity's InputManager, PlayerMouseLook and
 * PlayerSpeedChanger (Copyright (C) 2009-2023 Daggerfall Workshop, MIT
 * License; see docs/licenses.org).
 */

#include "librefall.h"
#include "game/lf-controls-private.h"

#include <math.h>
#include <string.h>

/* pending mouse look below this is dropped (degrees) */
#define LOOK_EPSILON (1e-4f)

void
lf_controls_init(LfControls *self)
{
	g_return_if_fail(self != NULL);

	memset(self, 0, sizeof(*self));
}

/* 1 while @action is held, else 0 */
static gfloat
held(
	LfInput     *input,
	const gchar *action
){
	return lf_input_is_down(input, action) ? 1.0f : 0.0f;
}

/*
 * stick_lean:
 * The stick pair (@x_axis, @x_axis + 1) as a direction and a lean past
 * the dead zone; FALSE when it rests inside it (DFU compares the
 * stick's whole lean, sqrt(x^2 + y^2), with JoystickDeadzone).
 */
static gboolean
stick_lean(
	LfInput *input,
	gint     x_axis,
	gfloat  *x,
	gfloat  *y,
	gfloat  *lean
){
	gfloat deadzone;

	*x = lf_input_get_stick(input, x_axis);
	*y = lf_input_get_stick(input, x_axis + 1);
	*lean = sqrtf(*x * *x + *y * *y);
	deadzone = lf_input_get_deadzone(input);
	return *lean > deadzone && *lean > 0.0f;
}

/*
 * lf_controls_frame:
 * 1. keys: forward and strafe, the turn keys (or with slide held, side
 *    steps), key look and center-view;
 * 2. auto-run: toggled by its key unless moving backwards, cancelled by
 *    a backward press or a backward stick, walks forwards and runs;
 * 3. the left stick adds an analog walk (its lean over the movement
 *    threshold, at most 1), the right stick looks;
 * 4. everything is clamped to the -1 .. 1 movement range.
 */
void
lf_controls_frame(
	LfControls      *self,
	LfInput         *input,
	LfConfig        *config,
	gfloat           delta,
	LfControlsFrame *out
){
	gdouble threshold;
	gdouble look_sensitivity;
	gdouble look_curve;
	gboolean invert;
	gboolean pad_invert;
	gfloat sx;
	gfloat sy;
	gfloat lean;
	gfloat rate;

	g_return_if_fail(self != NULL);
	g_return_if_fail(LF_IS_INPUT(input));
	g_return_if_fail(LF_IS_CONFIG(config));
	g_return_if_fail(out != NULL);

	memset(out, 0, sizeof(*out));
	if (!isfinite(delta) || delta < 0.0f)
		delta = 0.0f;
	g_object_get(config,
	             "controls-joystick-movement-threshold", &threshold,
	             "controls-joystick-look-sensitivity", &look_sensitivity,
	             "camera-invert-y", &invert,
	             "controller-look-curve", &look_curve,
	             "controller-invert-look-y", &pad_invert,
	             NULL);

	/* --- 1. keys --- */
	out->forward = held(input, "move-forward") - held(input, "move-backward");
	out->right = held(input, "strafe-right") - held(input, "strafe-left");
	out->up = held(input, "jump") - held(input, "crouch");
	out->run = lf_input_is_down(input, "run");
	rate = LF_CONTROLS_KEY_TURN_RATE * delta;
	if (lf_input_is_down(input, "slide")) {
		/* classic's side step: the turn keys strafe */
		out->right += held(input, "turn-right") - held(input, "turn-left");
	} else {
		out->turn += (held(input, "turn-left") - held(input, "turn-right")) * rate;
	}
	out->pitch += (held(input, "look-up") - held(input, "look-down")) * rate;
	out->center = lf_input_was_pressed(input, "center-view");

	/* --- 2. auto-run --- */
	if (lf_input_was_pressed(input, "auto-run") && !lf_input_is_down(input, "move-backward"))
		self->auto_run = !self->auto_run;
	if (lf_input_was_pressed(input, "move-backward"))
		self->auto_run = FALSE;

	/* --- 3. the sticks --- */
	if (stick_lean(input, 0, &sx, &sy, &lean)) {
		gfloat speed;

		speed = (gfloat)MIN(lean / MAX(threshold, 0.1), 1.0);
		/* graylib's Y grows downwards: pushing up walks forwards */
		out->forward += -sy / lean * speed;
		out->right += sx / lean * speed;
		/* a stick pulled back cancels auto-run as the key does */
		if (sy / lean > 0.5f)
			self->auto_run = FALSE;
	}
	if (stick_lean(input, 2, &sx, &sy, &lean)) {
		gfloat look;

		look = LF_CONTROLS_STICK_LOOK_RATE * (gfloat)look_sensitivity * delta;
		/* M21 (U21.1): controller.look-curve bends the response (1 is
		 * linear: small leans turn slowly, a full lean full speed) */
		if (look_curve > 1.0) {
			sx = copysignf(powf(fabsf(sx), (gfloat)look_curve), sx);
			sy = copysignf(powf(fabsf(sy), (gfloat)look_curve), sy);
		}
		out->turn -= sx * look;
		/* camera.invert-y and controller.invert-look-y both flip it; both flip it back */
		out->pitch += ((invert != pad_invert) ? sy : -sy) * look;
	}

	if (self->auto_run) {
		/* PlayerSpeedChanger: auto-run runs forwards */
		out->forward = MAX(out->forward, 1.0f);
		out->run = TRUE;
	}

	/* --- 4. the range --- */
	out->forward = CLAMP(out->forward, -1.0f, 1.0f);
	out->right = CLAMP(out->right, -1.0f, 1.0f);
	out->up = CLAMP(out->up, -1.0f, 1.0f);
}

void
lf_controls_add_mouse_look(
	LfControls *self,
	gfloat      yaw,
	gfloat      pitch
){
	g_return_if_fail(self != NULL);

	if (!isfinite(yaw) || !isfinite(pitch))
		return;
	self->look_pending[0] += yaw;
	self->look_pending[1] += pitch;
}

/*
 * lf_controls_take_mouse_look:
 * PlayerMouseLook.ApplySmoothing: current = current * s + target *
 * (1 - s) per 60 FPS frame, with s scaled for the real frame length
 * (GetFrameRateScaledFractionOfProgression): the share applied this
 * frame is 1 - c / (frames + c), c = s / (1 - s), frames = delta * 60.
 */
void
lf_controls_take_mouse_look(
	LfControls *self,
	gdouble     smoothing,
	gfloat      delta,
	gfloat     *yaw,
	gfloat     *pitch
){
	gfloat share;
	guint i;

	g_return_if_fail(self != NULL);
	g_return_if_fail(yaw != NULL && pitch != NULL);

	if (!isfinite(smoothing) || smoothing <= 0.0) {
		share = 1.0f;
	} else {
		gfloat s;
		gfloat c;
		gfloat frames;

		s = (gfloat)MIN(smoothing, 0.9);
		c = s / (1.0f - s);
		frames = isfinite(delta) && delta > 0.0f ? delta * 60.0f : 0.0f;
		share = 1.0f - c / (frames + c);
	}

	*yaw = self->look_pending[0] * share;
	*pitch = self->look_pending[1] * share;
	self->look_pending[0] -= *yaw;
	self->look_pending[1] -= *pitch;
	for (i = 0; i < 2; i++) {
		if (fabsf(self->look_pending[i]) < LOOK_EPSILON)
			self->look_pending[i] = 0.0f;
	}
}

void
lf_controls_clear_mouse_look(LfControls *self)
{
	g_return_if_fail(self != NULL);

	self->look_pending[0] = 0.0f;
	self->look_pending[1] = 0.0f;
}

/*
 * lf_controls_pointer:
 * InputManager's controller cursor: the pad takes the pointer over when
 * its left stick leans (starting where the mouse is) and gives it back
 * when the mouse moves.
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
){
	gdouble sensitivity;
	gfloat sx;
	gfloat sy;
	gfloat lean;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(LF_IS_INPUT(input), FALSE);
	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);
	g_return_val_if_fail(x != NULL && y != NULL, FALSE);

	/* the mouse moved: it has the pointer again */
	if (!self->mouse_seen || mouse_x != self->last_mouse[0] || mouse_y != self->last_mouse[1])
		self->cursor_active = FALSE;
	self->mouse_seen = TRUE;
	self->last_mouse[0] = mouse_x;
	self->last_mouse[1] = mouse_y;

	if (stick_lean(input, 0, &sx, &sy, &lean)) {
		gfloat step;

		if (!self->cursor_active) {
			self->cursor[0] = mouse_x;
			self->cursor[1] = mouse_y;
			self->cursor_active = TRUE;
		}
		g_object_get(config, "controls-joystick-cursor-sensitivity", &sensitivity, NULL);
		step = LF_CONTROLS_STICK_CURSOR_RATE * (gfloat)sensitivity *
		       (isfinite(delta) && delta > 0.0f ? delta : 0.0f);
		self->cursor[0] += sx * step;
		self->cursor[1] += sy * step;
	}
	if (self->cursor_active) {
		self->cursor[0] = CLAMP(self->cursor[0], 0.0f, (gfloat)MAX(width - 1, 0));
		self->cursor[1] = CLAMP(self->cursor[1], 0.0f, (gfloat)MAX(height - 1, 0));
		*x = self->cursor[0];
		*y = self->cursor[1];
		return TRUE;
	}
	*x = mouse_x;
	*y = mouse_y;
	return FALSE;
}

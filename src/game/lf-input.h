/*
 * lf-input.h - named input actions bound from the configuration
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_INPUT_H
#define LF_INPUT_H

#include <glib-object.h>
#include "lf-types.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"

G_BEGIN_DECLS

/**
 * LfInputDevice:
 * @LF_INPUT_DEVICE_KEY: a keyboard key
 * @LF_INPUT_DEVICE_MOUSE: a mouse button
 * @LF_INPUT_DEVICE_GAMEPAD: a button or a stick direction of the first
 *   gamepad (M7 parity, U7.3); the code is a graylib #GrlGamepadButton,
 *   or %LF_INPUT_GAMEPAD_AXIS_BASE + axis * 2 + (1 for the positive
 *   direction) for a stick or trigger leaning past the dead zone
 *
 * Kind of a physical input.
 */
typedef enum {
	LF_INPUT_DEVICE_KEY,
	LF_INPUT_DEVICE_MOUSE,
	LF_INPUT_DEVICE_GAMEPAD
} LfInputDevice;

/**
 * LF_INPUT_GAMEPAD_AXIS_BASE:
 *
 * The first gamepad code of a stick direction (see
 * %LF_INPUT_DEVICE_GAMEPAD).
 */
#define LF_INPUT_GAMEPAD_AXIS_BASE (100)

/**
 * lf_input_parse_key:
 * @name: a key name as written in config.yaml, e.g. "W", "LeftShift",
 *   "F5", "KP8", "Space", "MouseLeft", or a gamepad input (M7 parity):
 *   "PadA", "PadB", "PadX", "PadY", "PadLB", "PadRB", "PadLT", "PadRT",
 *   "PadBack", "PadGuide", "PadStart", "PadLeftStick", "PadRightStick",
 *   "PadUp", "PadDown", "PadLeft", "PadRight" (the d-pad) and the stick
 *   directions "PadLeftStickUp" .. "PadRightStickRight" (case-insensitive)
 * @device: (out): which device the name refers to
 * @code: (out): the raylib/graylib key or mouse button code
 *
 * Returns: %TRUE when @name is known
 */
gboolean
lf_input_parse_key(
	const gchar   *name,
	LfInputDevice *device,
	gint          *code
);

/**
 * lf_input_parse_binding:
 * @name: a key name as lf_input_parse_key() reads it, or (M21) a gamepad
 *   chord: two gamepad button names joined by "+", the button held first
 *   ("PadLB+PadA": A while the left bumper is held)
 * @device: (out): which device the input refers to
 * @code: (out): the key, mouse button or gamepad code of the input
 * @mod_code: (out) (optional): the #GrlGamepadButton held with it for a
 *   chord, -1 for a plain key
 *
 * What the key bindings of the `input:` section may contain.  A chord's
 * modifier must be a gamepad button (not a stick direction), the other
 * input a gamepad button or stick direction, and the two differ.
 *
 * Returns: %TRUE when @name is a key or a chord
 */
gboolean
lf_input_parse_binding(
	const gchar   *name,
	LfInputDevice *device,
	gint          *code,
	gint          *mod_code
);

/**
 * lf_input_key_name:
 * @code: a keyboard key code (graylib / raylib)
 *
 * The inverse of lf_input_parse_key() for keys: "W", "7", "F5", "KP8",
 * "LeftShift" (the first name of a key with two).  The game hands these
 * names to UI addon key bindings (M10).
 *
 * Returns: (transfer full) (nullable): the key's name, %NULL for a code
 *   without one
 */
gchar *
lf_input_key_name(gint code);

/**
 * lf_input_gamepad_name:
 * @code: a gamepad code (a #GrlGamepadButton, or a stick direction as
 *   %LF_INPUT_DEVICE_GAMEPAD describes)
 *
 * The inverse of lf_input_parse_key() for gamepad inputs ("PadA",
 * "PadLeftStickUp"); the key binding window names the button pressed
 * with it (M8, U8.3).
 *
 * Returns: (transfer full) (nullable): the name, %NULL for an unknown code
 */
gchar *
lf_input_gamepad_name(gint code);

#define LF_TYPE_INPUT (lf_input_get_type())

G_DECLARE_FINAL_TYPE(LfInput, lf_input, LF, INPUT, GObject)

/**
 * LfInput:
 *
 * Maps the `input:` section of the configuration (action -> key names)
 * to physical keys, mouse buttons and (M7 parity) the first gamepad's
 * buttons and stick directions, read while `controls.enable-controller`
 * is on with `controls.joystick-deadzone` as the stick's dead zone.
 *
 * Call lf_input_poll() once per frame: it samples the devices through
 * a pluggable reader (the real keyboard by default; tests install a
 * fake one) and emits %LF_HOOK_INPUT_ACTION (fields "action",
 * "pressed") for every action whose state changed.  The hook is
 * consumable: when a handler consumes a press, the action reads as not
 * pressed for this frame, so configs and mods can take over keys.
 */

/**
 * LfInputReader:
 * @device: device of the input
 * @code: key or button code
 * @user_data: (closure): data given to lf_input_set_reader()
 *
 * Reports whether an input is currently held.
 *
 * Returns: %TRUE when held
 */
typedef gboolean (*LfInputReader)(LfInputDevice device, gint code, gpointer user_data);

/**
 * lf_input_new:
 * @config: the configuration whose bindings to use
 * @hooks: (nullable): bus for %LF_HOOK_INPUT_ACTION
 *
 * Unknown key names are reported once with g_warning() and ignored.
 *
 * Returns: (transfer full): a new input map
 */
LfInput *
lf_input_new(
	LfConfig  *config,
	LfHookBus *hooks
);

/**
 * lf_input_reload_bindings:
 * @self: an #LfInput
 * @config: the configuration whose bindings to use
 *
 * Resolves every action's keys again (after the options window rebinds
 * one).  Known actions keep their held and pressed state; new actions
 * are added; actions @config no longer binds stop matching any key.
 * Unknown key names are reported with g_warning() and ignored.
 */
void
lf_input_reload_bindings(
	LfInput  *self,
	LfConfig *config
);

/**
 * lf_input_set_reader:
 * @self: an #LfInput
 * @reader: (scope notified) (closure user_data) (destroy destroy) (nullable):
 *   the reader, or %NULL for the real keyboard and mouse
 * @user_data: data for @reader
 * @destroy: (nullable): frees @user_data
 */
void
lf_input_set_reader(
	LfInput        *self,
	LfInputReader   reader,
	gpointer        user_data,
	GDestroyNotify  destroy
);

/**
 * lf_input_inject:
 * @self: an #LfInput
 * @device: device of the input
 * @code: key or button code (graylib / raylib)
 * @polls: how many lf_input_poll() calls see the input held (at least 1)
 *
 * Holds a physical input down for the next @polls polls on top of what
 * the reader reports, then lets it go: scripted and windowed tests press
 * keys through the same bindings, hook and routing as the keyboard
 * (M7, lf.test.press_key()).  Injecting an input already held extends
 * it to the longer of the two.
 */
void
lf_input_inject(
	LfInput       *self,
	LfInputDevice  device,
	gint           code,
	guint          polls
);

/**
 * lf_input_inject_key:
 * @self: an #LfInput
 * @name: a key name as lf_input_parse_key() reads it ("V", "F5",
 *   "Escape", "MouseLeft")
 * @polls: how many polls see it held (at least 1)
 *
 * lf_input_inject() by name.
 *
 * Returns: %FALSE when @name is not a key name
 */
gboolean
lf_input_inject_key(
	LfInput     *self,
	const gchar *name,
	guint        polls
);

/**
 * lf_input_get_injected_count:
 * @self: an #LfInput
 *
 * Returns: injected inputs still held
 */
guint
lf_input_get_injected_count(LfInput *self);

/**
 * lf_input_poll:
 * @self: an #LfInput
 *
 * Samples every bound input and updates action states.
 */
void
lf_input_poll(LfInput *self);

/**
 * lf_input_was_raw_pressed:
 * @self: an #LfInput
 *
 * G7: whether, at the last lf_input_poll(), a key or mouse button that no
 * action binds went down (Shift, Control, Alt and Super aside: they are
 * held, not pressed, for running and sneaking).  The bound ones make
 * their action's press (%LF_HOOK_INPUT_ACTION); "any key stops the
 * macros" reads both.
 *
 * Returns: %TRUE on the poll a raw key or button went down
 */
gboolean
lf_input_was_raw_pressed(LfInput *self);

/**
 * lf_input_is_down:
 * @self: an #LfInput
 * @action: an action name such as "move-forward"
 *
 * Returns: %TRUE while any key bound to @action is held
 */
gboolean
lf_input_is_down(
	LfInput     *self,
	const gchar *action
);

/**
 * lf_input_was_pressed:
 * @self: an #LfInput
 * @action: an action name
 *
 * Returns: %TRUE on the frame @action went down, unless a hook handler
 *   consumed it
 */
gboolean
lf_input_was_pressed(
	LfInput     *self,
	const gchar *action
);

/**
 * LF_INPUT_STICK_AXES:
 *
 * Analog axes lf_input_get_stick() reports: graylib's left X, left Y,
 * right X and right Y (#GrlGamepadAxis 0 .. 3).
 */
#define LF_INPUT_STICK_AXES (4)

/**
 * lf_input_get_stick:
 * @self: an #LfInput
 * @axis: a #GrlGamepadAxis from 0 (left X) to 3 (right Y)
 *
 * The first gamepad's stick on @axis as of the last lf_input_poll(),
 * -1 .. 1 (Y grows downwards, as graylib reports it), for analog
 * movement, look and the pad's UI pointer (M7 acceptance, Daggerfall
 * Unity's joystick axes; see #LfControls).  Reads 0 while
 * `controls.enable-controller` is off, without a gamepad, or with a
 * test reader installed (lf_input_set_reader()) unless
 * lf_input_inject_stick() holds a value.  The dead zone is the
 * caller's: it applies to the stick's whole lean, not to one axis.
 *
 * Returns: the axis value
 */
gfloat
lf_input_get_stick(
	LfInput *self,
	gint     axis
);

/**
 * lf_input_inject_stick:
 * @self: an #LfInput
 * @axis: a #GrlGamepadAxis from 0 (left X) to 3 (right Y)
 * @value: the lean, clamped to -1 .. 1
 * @polls: how many lf_input_poll() calls see it (at least 1)
 *
 * Holds a stick at @value for the next @polls polls instead of what the
 * gamepad reports (tests and scripts; ignored while the controller is
 * switched off).
 */
void
lf_input_inject_stick(
	LfInput *self,
	gint     axis,
	gfloat   value,
	guint    polls
);

/**
 * lf_input_get_gamepad_enabled:
 * @self: an #LfInput
 *
 * Returns: whether `controls.enable-controller` was on at the last
 *   lf_input_reload_bindings()
 */
gboolean
lf_input_get_gamepad_enabled(LfInput *self);

/**
 * lf_input_get_deadzone:
 * @self: an #LfInput
 *
 * Returns: `controls.joystick-deadzone` as of the last
 *   lf_input_reload_bindings()
 */
gfloat
lf_input_get_deadzone(LfInput *self);

/**
 * lf_input_get_binding_count:
 * @self: an #LfInput
 * @action: an action name
 *
 * Returns: valid physical inputs bound to @action
 */
guint
lf_input_get_binding_count(
	LfInput     *self,
	const gchar *action
);

/**
 * lf_input_trigger:
 * @self: an #LfInput
 * @action: an action name
 *
 * Makes @action read as pressed on the next lf_input_poll(), without a
 * key and without %LF_HOOK_INPUT_ACTION (M8, U8.3: an action bar slot or
 * a macro's `/action` doing what the key would; the hook stays silent so
 * a macro's own press does not cancel the macro).
 *
 * Returns: %FALSE for an action the input does not know
 */
gboolean
lf_input_trigger(
	LfInput     *self,
	const gchar *action
);

/**
 * lf_input_set_held:
 * @self: an #LfInput
 * @action: an action name
 * @down: whether another program holds it down
 *
 * The gaps unit: @action reads as held down at every lf_input_poll()
 * until it is let go, as if its key were (a multibox leader's movement
 * keys on a member; its edges fire %LF_HOOK_INPUT_ACTION like a key's).
 * Bindings play no part: an unbound action can be held.
 *
 * Returns: %FALSE for an action the input does not know
 */
gboolean
lf_input_set_held(
	LfInput     *self,
	const gchar *action,
	gboolean     down
);

/**
 * lf_input_is_held:
 * @self: an #LfInput
 * @action: an action name
 *
 * Returns: whether another program holds @action (lf_input_set_held())
 */
gboolean
lf_input_is_held(
	LfInput     *self,
	const gchar *action
);

/**
 * lf_input_release_held:
 * @self: an #LfInput
 *
 * Lets go of every action other programs held.
 */
void
lf_input_release_held(LfInput *self);

/**
 * lf_input_has_action:
 * @self: an #LfInput
 * @action: an action name
 *
 * Returns: %TRUE when the configuration lists @action
 */
gboolean
lf_input_has_action(
	LfInput     *self,
	const gchar *action
);

/**
 * lf_input_get_last_device:
 * @self: an #LfInput
 *
 * The device of the last press of a bound input, or the gamepad when a
 * stick leaned past the dead zone since (M8, U8.3: key labels show
 * gamepad glyphs while the gamepad is in use).
 *
 * Returns: the device
 */
LfInputDevice
lf_input_get_last_device(LfInput *self);

/**
 * lf_input_set_last_device:
 * @self: an #LfInput
 * @device: the device to report
 *
 * Overrides the last device (tests; the mouse moving makes the game set
 * the keyboard again).
 */
void
lf_input_set_last_device(
	LfInput       *self,
	LfInputDevice  device
);

/**
 * lf_input_set_pad_ui_mode:
 * @self: an #LfInput
 * @ui_mode: whether the pad navigates a window
 *
 * M21 (U21.1): while a window is open the pad's d-pad, face buttons and
 * bumpers move the focus ring through it, so every gamepad binding of an
 * action whose name does not start with "ui-" reads as not held (the
 * d-pad that opens the inventory in the world must not also close it
 * while it moves the focus).  Keyboard and mouse bindings are not
 * affected.  The game sets this every frame from whether a window is
 * open.
 */
void
lf_input_set_pad_ui_mode(
	LfInput  *self,
	gboolean  ui_mode
);

/**
 * lf_input_get_pad_ui_mode:
 * @self: an #LfInput
 *
 * Returns: the mode lf_input_set_pad_ui_mode() set
 */
gboolean
lf_input_get_pad_ui_mode(LfInput *self);

G_END_DECLS

#endif /* LF_INPUT_H */

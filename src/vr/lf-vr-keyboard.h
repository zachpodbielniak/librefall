/*
 * lf-vr-keyboard.h - the virtual keyboard of the headset
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps (G10, M14 U14.7).  A window that wants typing (the save window's
 * name) used to need the real keyboard in a headset.  An #LfVrKeyboard is
 * the layout of the on-screen one: rows of keys on a small canvas, which
 * key lies at a canvas point, and which UI key name pressing it sends
 * (the typed character as text, "Backspace", "Enter", "Escape").  Shift
 * is one-shot.  Pure data: the quad it is shown on is an #LfVrPanel, the
 * drawing is lf-game-vr.c's, the pointer is lf_vr_apply()'s.  See
 * docs/vr/ui.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_VR_KEYBOARD_H
#define LF_VR_KEYBOARD_H

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * LF_VR_KEYBOARD_WIDTH:
 *
 * The keyboard canvas' width in pixels.
 */
#define LF_VR_KEYBOARD_WIDTH (1000)

/**
 * LF_VR_KEYBOARD_HEIGHT:
 *
 * The keyboard canvas' height in pixels.
 */
#define LF_VR_KEYBOARD_HEIGHT (340)

#define LF_TYPE_VR_KEYBOARD (lf_vr_keyboard_get_type())

G_DECLARE_FINAL_TYPE(LfVrKeyboard, lf_vr_keyboard, LF, VR_KEYBOARD, GObject)

/**
 * lf_vr_keyboard_new:
 *
 * Returns: (transfer full): a keyboard with its keys laid out on the
 *   %LF_VR_KEYBOARD_WIDTH by %LF_VR_KEYBOARD_HEIGHT canvas, shift off
 */
LfVrKeyboard *
lf_vr_keyboard_new(void);

/**
 * lf_vr_keyboard_get_key_count:
 * @self: an #LfVrKeyboard
 *
 * Returns: the number of keys
 */
guint
lf_vr_keyboard_get_key_count(LfVrKeyboard *self);

/**
 * lf_vr_keyboard_get_key:
 * @self: an #LfVrKeyboard
 * @index: a key, 0 to lf_vr_keyboard_get_key_count() - 1
 * @x: (out) (optional): the key's left edge on the canvas
 * @y: (out) (optional): its top edge
 * @width: (out) (optional): its width
 * @height: (out) (optional): its height
 *
 * Returns: (transfer none) (nullable): the key's label as drawn now
 *   (shifted letters in capitals), %NULL for an index out of range
 */
const gchar *
lf_vr_keyboard_get_key(
	LfVrKeyboard *self,
	guint         index,
	gfloat       *x,
	gfloat       *y,
	gfloat       *width,
	gfloat       *height
);

/**
 * lf_vr_keyboard_key_at:
 * @self: an #LfVrKeyboard
 * @x: a canvas point
 * @y: a canvas point
 *
 * Returns: the key under the point, -1 for none
 */
gint
lf_vr_keyboard_key_at(
	LfVrKeyboard *self,
	gfloat        x,
	gfloat        y
);

/**
 * lf_vr_keyboard_press:
 * @self: an #LfVrKeyboard
 * @index: a key
 *
 * Presses a key.  Shift turns capitals on for the next character and
 * returns %NULL; any other key returns the UI key name to send to
 * lf_ui_manager_key(): the character as text (" " for the space bar),
 * "Backspace", "Enter" or "Escape", and puts shift back off.
 *
 * Returns: (transfer none) (nullable): the key name, valid until the
 *   next press; %NULL for shift or an index out of range
 */
const gchar *
lf_vr_keyboard_press(
	LfVrKeyboard *self,
	guint         index
);

/**
 * lf_vr_keyboard_get_shift:
 * @self: an #LfVrKeyboard
 *
 * Returns: whether the next character is a capital
 */
gboolean
lf_vr_keyboard_get_shift(LfVrKeyboard *self);

G_END_DECLS

#endif /* LF_VR_KEYBOARD_H */

/*
 * lf-interaction-wheel.h - Daggerfall's activation modes as a wheel
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  The interaction mode wheel: steal, grab, info and talk
 * (#LfActivationMode) around a circle (libregnum's #LrgRadialMenu),
 * opened with the current mode selected, pointed at with the mouse,
 * stepped with the wheel, chosen when let go.  See
 * docs/ui/hud-pieces.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_INTERACTION_WHEEL_H
#define LF_INTERACTION_WHEEL_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_INTERACTION_WHEEL_ITEMS:
 *
 * The modes on the wheel.
 */
#define LF_INTERACTION_WHEEL_ITEMS (4)

#define LF_TYPE_INTERACTION_WHEEL (lf_interaction_wheel_get_type())

G_DECLARE_FINAL_TYPE(LfInteractionWheel, lf_interaction_wheel, LF, INTERACTION_WHEEL, GObject)

/**
 * LfInteractionWheel:
 *
 * The modes in Daggerfall's order clockwise from the top: steal (up),
 * grab (right), info (down), talk (left).  Directions are screen vectors
 * (+Y down) in canvas units; inside the dead zone the selection stays.
 */

/**
 * lf_interaction_wheel_new:
 *
 * Returns: (transfer full): a closed wheel
 */
LfInteractionWheel *
lf_interaction_wheel_new(void);

/**
 * lf_interaction_wheel_get_mode_at:
 * @index: a position on the wheel, 0 .. %LF_INTERACTION_WHEEL_ITEMS - 1
 *
 * Returns: the mode there (%LF_ACTIVATION_MODE_GRAB out of range)
 */
LfActivationMode
lf_interaction_wheel_get_mode_at(guint index);

/**
 * lf_interaction_wheel_get_index_of:
 * @mode: a mode
 *
 * Returns: its position on the wheel, -1 for an unknown value
 */
gint
lf_interaction_wheel_get_index_of(LfActivationMode mode);

/**
 * lf_interaction_wheel_get_label:
 * @index: a position on the wheel
 *
 * Returns: (transfer none) (nullable): its label ("Steal", "Grab",
 *   "Info", "Talk")
 */
const gchar *
lf_interaction_wheel_get_label(guint index);

/**
 * lf_interaction_wheel_open:
 * @self: an #LfInteractionWheel
 * @current: the mode in use, selected at first
 */
void
lf_interaction_wheel_open(
	LfInteractionWheel *self,
	LfActivationMode    current
);

/**
 * lf_interaction_wheel_is_open:
 * @self: an #LfInteractionWheel
 *
 * Returns: %TRUE while open
 */
gboolean
lf_interaction_wheel_is_open(LfInteractionWheel *self);

/**
 * lf_interaction_wheel_point:
 * @self: an #LfInteractionWheel
 * @dx: the pointer's offset from the wheel's centre, + right
 * @dy: the pointer's offset, + down
 *
 * Returns: the selected position after the call, -1 for a closed wheel
 */
gint
lf_interaction_wheel_point(
	LfInteractionWheel *self,
	gfloat              dx,
	gfloat              dy
);

/**
 * lf_interaction_wheel_step:
 * @self: an #LfInteractionWheel
 * @steps: positions clockwise (negative: counter-clockwise)
 *
 * Returns: the selected position after the call, -1 for a closed wheel
 */
gint
lf_interaction_wheel_step(
	LfInteractionWheel *self,
	gint                steps
);

/**
 * lf_interaction_wheel_get_selected:
 * @self: an #LfInteractionWheel
 *
 * Returns: the selected position, -1 for none
 */
gint
lf_interaction_wheel_get_selected(LfInteractionWheel *self);

/**
 * lf_interaction_wheel_close:
 * @self: an #LfInteractionWheel
 * @apply: %TRUE to choose the selection (letting the key go), %FALSE to
 *   cancel
 * @out_mode: (out) (optional): the mode chosen
 *
 * Returns: %TRUE when a mode was chosen
 */
gboolean
lf_interaction_wheel_close(
	LfInteractionWheel *self,
	gboolean            apply,
	LfActivationMode   *out_mode
);

/**
 * lf_interaction_wheel_get_item_position:
 * @self: an #LfInteractionWheel
 * @index: a position
 * @radius: the wheel's radius
 * @out_x: (out): the item's centre from the wheel's centre
 * @out_y: (out): the item's centre, + down
 *
 * Returns: %TRUE for an index in range
 */
gboolean
lf_interaction_wheel_get_item_position(
	LfInteractionWheel *self,
	guint               index,
	gfloat              radius,
	gfloat             *out_x,
	gfloat             *out_y
);

G_END_DECLS

#endif /* LF_INTERACTION_WHEEL_H */

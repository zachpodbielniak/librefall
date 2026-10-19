/*
 * lf-vr-panel.h - the world-space UI quad and its controller pointer
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.7.  In a headset the HUD and the windows are drawn into a
 * texture of the UI's virtual canvas (the window's size) and shown on a
 * quad in front of the player.  An #LfVrPanel is that quad: where it
 * stands, how a controller ray meets it, the canvas point the ray
 * points at and the clicks a trigger makes there, fed to the
 * #LfUiManager like the mouse.  See docs/vr/ui.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_VR_PANEL_H
#define LF_VR_PANEL_H

#include <glib-object.h>

#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_VR_PANEL_DROP:
 *
 * How far (metres) the panel's centre sits below the eyes.
 */
#define LF_VR_PANEL_DROP (0.15f)

#define LF_TYPE_VR_PANEL (lf_vr_panel_get_type())

G_DECLARE_FINAL_TYPE(LfVrPanel, lf_vr_panel, LF, VR_PANEL, GObject)

/**
 * lf_vr_panel_new:
 * @canvas_width: the UI canvas width in pixels
 * @canvas_height: its height
 *
 * Returns: (transfer full): a panel, not placed yet
 */
LfVrPanel *
lf_vr_panel_new(
	gint canvas_width,
	gint canvas_height
);

/**
 * lf_vr_panel_set_canvas_size:
 * @self: an #LfVrPanel
 * @width: pixels (at least 1)
 * @height: pixels (at least 1)
 *
 * The canvas the quad shows; its aspect sets the quad's height.
 */
void
lf_vr_panel_set_canvas_size(
	LfVrPanel *self,
	gint       width,
	gint       height
);

/**
 * lf_vr_panel_place:
 * @self: an #LfVrPanel
 * @head: (array fixed-size=3): the head's engine position
 * @yaw: the heading to stand at, degrees (#LfCameraRig convention)
 * @distance: metres ahead of the head
 * @width: the quad's width, metres
 *
 * Stands the quad upright @distance ahead along @yaw, %LF_VR_PANEL_DROP
 * below the eyes, facing back at the head.
 */
void
lf_vr_panel_place(
	LfVrPanel    *self,
	const gfloat *head,
	gfloat        yaw,
	gfloat        distance,
	gfloat        width
);

/**
 * lf_vr_panel_set_drop:
 * @self: an #LfVrPanel
 * @drop: metres below the eyes (default %LF_VR_PANEL_DROP)
 *
 * Where the next lf_vr_panel_place() stands the quad vertically: the
 * virtual keyboard sits lower than the window panel.
 */
void
lf_vr_panel_set_drop(
	LfVrPanel *self,
	gfloat     drop
);

/**
 * lf_vr_panel_is_placed:
 * @self: an #LfVrPanel
 *
 * Returns: %TRUE once lf_vr_panel_place() ran
 */
gboolean
lf_vr_panel_is_placed(LfVrPanel *self);

/**
 * lf_vr_panel_get_yaw:
 * @self: an #LfVrPanel
 *
 * Returns: the heading the panel was placed at, degrees
 */
gfloat
lf_vr_panel_get_yaw(LfVrPanel *self);

/**
 * lf_vr_panel_get_frame:
 * @self: an #LfVrPanel
 * @centre: (out caller-allocates) (array fixed-size=3): the quad's centre
 * @right: (out caller-allocates) (array fixed-size=3): half its width
 *   along the viewer's right
 * @up: (out caller-allocates) (array fixed-size=3): half its height
 *   upwards
 *
 * The quad as drawn: corners at centre +- right +- up.
 */
void
lf_vr_panel_get_frame(
	LfVrPanel *self,
	gfloat    *centre,
	gfloat    *right,
	gfloat    *up
);

/**
 * lf_vr_panel_hit:
 * @self: an #LfVrPanel
 * @origin: (array fixed-size=3): ray origin, engine space
 * @direction: (array fixed-size=3): unit ray direction
 * @canvas_x: (out) (optional): the canvas x the ray meets (pixels, from
 *   the left)
 * @canvas_y: (out) (optional): the canvas y (pixels, from the top)
 * @distance: (out) (optional): along the ray to the quad
 *
 * Returns: %TRUE when the ray meets the quad's front inside its edges
 */
gboolean
lf_vr_panel_hit(
	LfVrPanel    *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat       *canvas_x,
	gfloat       *canvas_y,
	gfloat       *distance
);

/**
 * lf_vr_panel_pointer:
 * @self: an #LfVrPanel
 * @ui: (nullable): the UI to drive, %NULL to only track the pointer
 * @origin: (array fixed-size=3) (nullable): the pointing ray's origin,
 *   %NULL when no controller points
 * @direction: (array fixed-size=3) (nullable): its unit direction
 * @pressed: whether the click button (the trigger) is down
 *
 * One frame of the controller pointer: where the ray meets the quad the
 * UI's pointer moves there (lf_ui_manager_pointer_move()); a press
 * there is a left button press (lf_ui_manager_pointer_button()), and
 * the release that follows is released at the last point on the quad
 * even when the ray has left it, so no button stays down.
 *
 * Returns: %TRUE when the UI consumed a press or release this frame
 */
gboolean
lf_vr_panel_pointer(
	LfVrPanel    *self,
	LfUiManager  *ui,
	const gfloat *origin,
	const gfloat *direction,
	gboolean      pressed
);

/**
 * lf_vr_panel_get_pointer:
 * @self: an #LfVrPanel
 * @canvas_x: (out) (optional): the pointer's canvas x
 * @canvas_y: (out) (optional): its canvas y
 *
 * Returns: %TRUE when the last lf_vr_panel_pointer() ray met the quad
 */
gboolean
lf_vr_panel_get_pointer(
	LfVrPanel *self,
	gfloat    *canvas_x,
	gfloat    *canvas_y
);

G_END_DECLS

#endif /* LF_VR_PANEL_H */

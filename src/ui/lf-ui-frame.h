/*
 * lf-ui-frame.h - the frame of the WoW-style UI frame model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.7 (UI core + classic HUD).  See
 * docs/design/m2-contract.org and docs/ui/.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_FRAME_H
#define LF_UI_FRAME_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "hooks/lf-hook-event.h"

G_BEGIN_DECLS

/**
 * LfUiRect:
 * @x: left edge, virtual canvas units
 * @y: top edge (y grows downwards)
 * @width: width
 * @height: height
 *
 * A resolved frame rectangle on the skin's virtual canvas.  Plain value
 * type.
 */
typedef struct {
	gfloat x;
	gfloat y;
	gfloat width;
	gfloat height;
} LfUiRect;

/**
 * LfUiScriptFunc:
 * @frame: the frame whose script runs
 * @slot: which script slot
 * @args: (nullable): slot arguments as event fields (see #LfUiScript)
 * @user_data: (closure): data given to lf_ui_frame_set_script()
 *
 * A frame script handler.  Script mods attach theirs through the
 * `lf.ui` API (M10), which wraps this.
 */
typedef void (*LfUiScriptFunc)(LfUiFrame   *frame,
                               LfUiScript   slot,
                               LfHookEvent *args,
                               gpointer     user_data);

#define LF_TYPE_UI_FRAME (lf_ui_frame_get_type())

G_DECLARE_DERIVABLE_TYPE(LfUiFrame, lf_ui_frame, LF, UI_FRAME, GObject)

/**
 * LfUiFrameClass:
 * @parent_class: the parent class
 * @draw: draws the frame's own content (not its children) through the
 *   skin into @rect; the default draws nothing
 * @hit_test: whether a point (virtual canvas) is inside the frame; the
 *   default tests the resolved rectangle
 *
 * Widgets (#LfUiTexture, #LfUiFontString, #LfUiButton, and the M10
 * widgets) subclass #LfUiFrame and override @draw.
 */
struct _LfUiFrameClass {
	GObjectClass parent_class;

	void     (*draw)     (LfUiFrame      *self,
	                      LfUiSkin       *skin,
	                      const LfUiRect *rect);
	gboolean (*hit_test) (LfUiFrame      *self,
	                      gfloat          x,
	                      gfloat          y);

	/*< private >*/
	gpointer padding[8];
};

/**
 * LfUiFrame:
 *
 * A node of the UI tree, modelled on World of Warcraft frames so
 * built-in windows and UI addons share one API:
 *
 * - identity: an optional global name (unique per #LfUiManager), a
 *   widget type name ("Frame", "Texture", "FontString", "Button"), an
 *   owner tag (mod id; lf_ui_manager_destroy_owner() removes a mod's
 *   frames);
 * - tree: one parent, ordered children; hiding a parent hides its
 *   subtree;
 * - layering: #LfUiStrata, then level, then creation order;
 * - layout: anchors (point, relative frame, relative point, x, y
 *   offsets; a frame with two opposite anchors stretches), size, scale
 *   (multiplies the parent's), alpha (multiplies the parent's);
 * - state: shown flag (lf_ui_frame_is_visible() also checks ancestors),
 *   mouse and keyboard enable;
 * - scripts: one handler per #LfUiScript slot;
 * - events: per-frame event registration; lf_ui_manager_fire_event()
 *   runs %LF_UI_SCRIPT_ON_EVENT of every registered, visible-or-not
 *   frame.
 *
 * Frames are created and owned by #LfUiManager
 * (lf_ui_manager_create_frame()); every pointer handed out is borrowed.
 * Coordinates are on the skin's virtual canvas (320x200 for the
 * classic skin).  Single-threaded, presentation side only.
 */

/**
 * lf_ui_frame_get_name:
 * @self: an #LfUiFrame
 *
 * Returns: (transfer none) (nullable): the global name, or %NULL
 */
const gchar *
lf_ui_frame_get_name(LfUiFrame *self);

/**
 * lf_ui_frame_get_type_name:
 * @self: an #LfUiFrame
 *
 * Returns: (transfer none): the widget type name ("Frame", "Button", ...)
 */
const gchar *
lf_ui_frame_get_type_name(LfUiFrame *self);

/**
 * lf_ui_frame_get_owner:
 * @self: an #LfUiFrame
 *
 * Returns: (transfer none) (nullable): the owner tag (mod id), %NULL for
 *   the engine's own frames
 */
const gchar *
lf_ui_frame_get_owner(LfUiFrame *self);

/**
 * lf_ui_frame_get_manager:
 * @self: an #LfUiFrame
 *
 * Returns: (transfer none): the manager that created the frame
 */
LfUiManager *
lf_ui_frame_get_manager(LfUiFrame *self);

/**
 * lf_ui_frame_get_parent:
 * @self: an #LfUiFrame
 *
 * Returns: (transfer none) (nullable): the parent; %NULL only for the
 *   manager's root frame
 */
LfUiFrame *
lf_ui_frame_get_parent(LfUiFrame *self);

/**
 * lf_ui_frame_set_parent:
 * @self: an #LfUiFrame
 * @parent: (nullable): new parent, %NULL for the manager's root
 *
 * Re-parents the frame (appended last among the new siblings).  Making
 * a frame its own ancestor is refused with a warning.
 */
void
lf_ui_frame_set_parent(
	LfUiFrame *self,
	LfUiFrame *parent
);

/**
 * lf_ui_frame_get_child_count:
 * @self: an #LfUiFrame
 *
 * Returns: the number of children
 */
guint
lf_ui_frame_get_child_count(LfUiFrame *self);

/**
 * lf_ui_frame_get_child:
 * @self: an #LfUiFrame
 * @index: a child index
 *
 * Returns: (transfer none) (nullable): the child, %NULL out of range
 */
LfUiFrame *
lf_ui_frame_get_child(
	LfUiFrame *self,
	guint      index
);

/**
 * lf_ui_frame_get_strata:
 * @self: an #LfUiFrame
 *
 * Returns: the frame's stratum: its own when set, else its parent's;
 *   frames directly under the root default to %LF_UI_STRATA_MEDIUM (the
 *   root itself is %LF_UI_STRATA_BACKGROUND)
 */
LfUiStrata
lf_ui_frame_get_strata(LfUiFrame *self);

/**
 * lf_ui_frame_set_strata:
 * @self: an #LfUiFrame
 * @strata: the stratum
 */
void
lf_ui_frame_set_strata(
	LfUiFrame  *self,
	LfUiStrata  strata
);

/**
 * lf_ui_frame_get_level:
 * @self: an #LfUiFrame
 *
 * Returns: the level within the stratum (parent's level + 1 by default)
 */
gint
lf_ui_frame_get_level(LfUiFrame *self);

/**
 * lf_ui_frame_set_level:
 * @self: an #LfUiFrame
 * @level: the level
 *
 * Sets the frame's own level.  Descendants that have their own level
 * move by the same amount, so a subtree keeps its inner order relative
 * to the frame (descendants without one follow their parent anyway).
 */
void
lf_ui_frame_set_level(
	LfUiFrame *self,
	gint       level
);

/**
 * lf_ui_frame_set_point:
 * @self: an #LfUiFrame
 * @point: the point of this frame being anchored
 * @relative_to: (nullable): the frame anchored to, %NULL for the parent
 * @relative_point: the point of @relative_to
 * @x: horizontal offset, virtual units (positive right)
 * @y: vertical offset, virtual units (positive down)
 *
 * Adds an anchor, replacing an existing anchor of the same @point.
 */
void
lf_ui_frame_set_point(
	LfUiFrame *self,
	LfUiPoint  point,
	LfUiFrame *relative_to,
	LfUiPoint  relative_point,
	gfloat     x,
	gfloat     y
);

/**
 * lf_ui_frame_set_all_points:
 * @self: an #LfUiFrame
 * @relative_to: (nullable): frame to cover, %NULL for the parent
 *
 * Anchors top-left and bottom-right to the same points of @relative_to.
 */
void
lf_ui_frame_set_all_points(
	LfUiFrame *self,
	LfUiFrame *relative_to
);

/**
 * lf_ui_frame_clear_all_points:
 * @self: an #LfUiFrame
 */
void
lf_ui_frame_clear_all_points(LfUiFrame *self);

/**
 * lf_ui_frame_get_point_count:
 * @self: an #LfUiFrame
 *
 * Returns: the number of anchors
 */
guint
lf_ui_frame_get_point_count(LfUiFrame *self);

/**
 * lf_ui_frame_get_point:
 * @self: an #LfUiFrame
 * @index: an anchor index
 * @point: (out) (optional): this frame's point
 * @relative_to: (out) (transfer none) (optional) (nullable): the frame
 *   anchored to, %NULL for the parent
 * @relative_point: (out) (optional): the relative frame's point
 * @x: (out) (optional): horizontal offset
 * @y: (out) (optional): vertical offset
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_ui_frame_get_point(
	LfUiFrame  *self,
	guint       index,
	LfUiPoint  *point,
	LfUiFrame **relative_to,
	LfUiPoint  *relative_point,
	gfloat     *x,
	gfloat     *y
);

/**
 * lf_ui_frame_set_size:
 * @self: an #LfUiFrame
 * @width: width, virtual units
 * @height: height, virtual units
 */
void
lf_ui_frame_set_size(
	LfUiFrame *self,
	gfloat     width,
	gfloat     height
);

/**
 * lf_ui_frame_get_size:
 * @self: an #LfUiFrame
 * @width: (out) (optional): width
 * @height: (out) (optional): height
 */
void
lf_ui_frame_get_size(
	LfUiFrame *self,
	gfloat    *width,
	gfloat    *height
);

/**
 * lf_ui_frame_set_scale:
 * @self: an #LfUiFrame
 * @scale: own scale (> 0), multiplied with the parent's
 */
void
lf_ui_frame_set_scale(
	LfUiFrame *self,
	gfloat     scale
);

/**
 * lf_ui_frame_get_scale:
 * @self: an #LfUiFrame
 *
 * Returns: the frame's own scale
 */
gfloat
lf_ui_frame_get_scale(LfUiFrame *self);

/**
 * lf_ui_frame_set_alpha:
 * @self: an #LfUiFrame
 * @alpha: own opacity 0..1, multiplied with the parent's
 */
void
lf_ui_frame_set_alpha(
	LfUiFrame *self,
	gfloat     alpha
);

/**
 * lf_ui_frame_get_alpha:
 * @self: an #LfUiFrame
 *
 * Returns: the frame's own opacity
 */
gfloat
lf_ui_frame_get_alpha(LfUiFrame *self);

/**
 * lf_ui_frame_show:
 * @self: an #LfUiFrame
 *
 * Sets the shown flag; runs %LF_UI_SCRIPT_ON_SHOW when the frame
 * becomes visible.
 */
void
lf_ui_frame_show(LfUiFrame *self);

/**
 * lf_ui_frame_hide:
 * @self: an #LfUiFrame
 *
 * Clears the shown flag; runs %LF_UI_SCRIPT_ON_HIDE when the frame
 * stops being visible.
 */
void
lf_ui_frame_hide(LfUiFrame *self);

/**
 * lf_ui_frame_is_shown:
 * @self: an #LfUiFrame
 *
 * Returns: the frame's own shown flag (frames start shown)
 */
gboolean
lf_ui_frame_is_shown(LfUiFrame *self);

/**
 * lf_ui_frame_is_visible:
 * @self: an #LfUiFrame
 *
 * Returns: %TRUE when the frame and every ancestor are shown
 */
gboolean
lf_ui_frame_is_visible(LfUiFrame *self);

/**
 * lf_ui_frame_set_mouse_enabled:
 * @self: an #LfUiFrame
 * @enabled: whether the frame receives pointer input (default %FALSE;
 *   buttons enable it)
 */
void
lf_ui_frame_set_mouse_enabled(
	LfUiFrame *self,
	gboolean   enabled
);

/**
 * lf_ui_frame_get_mouse_enabled:
 * @self: an #LfUiFrame
 *
 * Returns: whether the frame receives pointer input
 */
gboolean
lf_ui_frame_get_mouse_enabled(LfUiFrame *self);

/**
 * lf_ui_frame_set_keyboard_enabled:
 * @self: an #LfUiFrame
 * @enabled: whether the frame takes keyboard focus when clicked
 */
void
lf_ui_frame_set_keyboard_enabled(
	LfUiFrame *self,
	gboolean   enabled
);

/**
 * lf_ui_frame_get_keyboard_enabled:
 * @self: an #LfUiFrame
 *
 * Returns: whether the frame can take keyboard focus
 */
gboolean
lf_ui_frame_get_keyboard_enabled(LfUiFrame *self);

/**
 * lf_ui_frame_get_rect:
 * @self: an #LfUiFrame
 * @out: (out caller-allocates): the rectangle resolved by the last
 *   lf_ui_manager_layout()
 *
 * Returns: %FALSE when the frame's anchors could not be resolved
 *   (no anchors and no parent, or an anchor cycle)
 */
gboolean
lf_ui_frame_get_rect(
	LfUiFrame *self,
	LfUiRect  *out
);

/**
 * lf_ui_frame_set_script:
 * @self: an #LfUiFrame
 * @slot: the script slot
 * @func: (scope notified) (closure user_data) (destroy destroy) (nullable):
 *   the handler, %NULL to clear the slot
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 */
void
lf_ui_frame_set_script(
	LfUiFrame      *self,
	LfUiScript      slot,
	LfUiScriptFunc  func,
	gpointer        user_data,
	GDestroyNotify  destroy
);

/**
 * lf_ui_frame_has_script:
 * @self: an #LfUiFrame
 * @slot: a script slot
 *
 * Returns: %TRUE when @slot has a handler
 */
gboolean
lf_ui_frame_has_script(
	LfUiFrame  *self,
	LfUiScript  slot
);

/**
 * lf_ui_frame_run_script:
 * @self: an #LfUiFrame
 * @slot: a script slot
 * @args: (nullable): slot arguments
 *
 * Runs the slot's handler, if any.
 *
 * Returns: %TRUE when a handler ran
 */
gboolean
lf_ui_frame_run_script(
	LfUiFrame   *self,
	LfUiScript   slot,
	LfHookEvent *args
);

/**
 * lf_ui_frame_register_event:
 * @self: an #LfUiFrame
 * @event: a UI event name (e.g. "PLAYER_ENTERING_WORLD"; see
 *   docs/ui/events.org)
 *
 * The frame's %LF_UI_SCRIPT_ON_EVENT runs whenever @event fires.
 */
void
lf_ui_frame_register_event(
	LfUiFrame   *self,
	const gchar *event
);

/**
 * lf_ui_frame_unregister_event:
 * @self: an #LfUiFrame
 * @event: a UI event name
 *
 * Returns: %TRUE when the frame was registered for @event
 */
gboolean
lf_ui_frame_unregister_event(
	LfUiFrame   *self,
	const gchar *event
);

/**
 * lf_ui_frame_unregister_all_events:
 * @self: an #LfUiFrame
 */
void
lf_ui_frame_unregister_all_events(LfUiFrame *self);

/**
 * lf_ui_frame_is_event_registered:
 * @self: an #LfUiFrame
 * @event: a UI event name
 *
 * Returns: %TRUE when the frame listens to @event
 */
gboolean
lf_ui_frame_is_event_registered(
	LfUiFrame   *self,
	const gchar *event
);

G_END_DECLS

#endif /* LF_UI_FRAME_H */

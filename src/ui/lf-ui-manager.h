/*
 * lf-ui-manager.h - owner of the UI frame tree
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.7 (UI core + classic HUD).  See
 * docs/design/m2-contract.org and docs/ui/frames.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_MANAGER_H
#define LF_UI_MANAGER_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"
#include "hooks/lf-hook-event.h"
#include "ui/lf-ui-frame.h"
#include "ui/lf-ui-skin.h"

G_BEGIN_DECLS

/**
 * LF_UI_ROOT_NAME:
 *
 * Global name of the root frame every top-level frame hangs from; it
 * covers the whole virtual canvas.
 */
#define LF_UI_ROOT_NAME "UIParent"

/**
 * LF_UI_HUD_NAME:
 *
 * Global name of the built-in HUD frame tree (compass, vitals, message
 * line, crosshair), created by the classic HUD (U2.7).
 */
#define LF_UI_HUD_NAME "HudFrame"

#define LF_TYPE_UI_MANAGER (lf_ui_manager_get_type())

G_DECLARE_FINAL_TYPE(LfUiManager, lf_ui_manager, LF, UI_MANAGER, GObject)

/**
 * LfUiManager:
 *
 * Owns every #LfUiFrame, the active #LfUiSkin and the UI event bus:
 *
 * - creation: lf_ui_manager_create_frame() by widget type name
 *   ("Frame", "Texture", "FontString", "Button"; more in M10); named
 *   frames are globally unique; %LF_HOOK_UI_FRAME_CREATED fires with
 *   "name" (string or absent), "type" (string), "owner" (string or
 *   absent) and the frame as the event's subject; %LF_UI_SCRIPT_ON_LOAD
 *   runs once the frame is in the tree;
 * - events: lf_ui_manager_fire_event() runs %LF_UI_SCRIPT_ON_EVENT on
 *   every frame registered for the event (registration order) with the
 *   given arguments plus "event", then emits %LF_HOOK_UI_EVENT with
 *   "event" and the same arguments (so non-UI mods can listen too);
 * - frame loop: lf_ui_manager_update() (%LF_UI_SCRIPT_ON_UPDATE on
 *   visible frames), lf_ui_manager_layout() (anchors to rectangles),
 *   lf_ui_manager_draw() (strata, level, creation order; needs a
 *   graphics context);
 * - input: pointer and key routing to the topmost mouse/keyboard
 *   enabled visible frame; consumed input does not reach the game.
 *
 * The skin follows `ui.skin` and `ui.scale`; a skin switch at runtime
 * keeps every frame (M14: changing `ui.skin` after the first
 * lf_ui_manager_load_skin() switches at once, see
 * lf_ui_manager_switch_skin()).  #LfGame owns the manager (presentation side);
 * headless sessions have none.  Single-threaded.
 */

/**
 * lf_ui_manager_new:
 * @config: `ui.skin`, `ui.scale`, `ui.crosshair`
 * @hooks: bus for the UI hooks
 *
 * Creates the manager with its root frame (%LF_UI_ROOT_NAME) and no
 * skin; frames can be created and laid out before a skin is set.
 *
 * Returns: (transfer full): a new manager
 */
LfUiManager *
lf_ui_manager_new(
	LfConfig  *config,
	LfHookBus *hooks
);

/**
 * lf_ui_manager_get_root:
 * @self: an #LfUiManager
 *
 * Returns: (transfer none): the root frame
 */
LfUiFrame *
lf_ui_manager_get_root(LfUiManager *self);

/**
 * lf_ui_manager_get_config:
 * @self: an #LfUiManager
 *
 * Returns: (transfer none): the configuration given at construction
 */
LfConfig *
lf_ui_manager_get_config(LfUiManager *self);

/**
 * lf_ui_manager_get_hooks:
 * @self: an #LfUiManager
 *
 * Returns: (transfer none): the hook bus given at construction
 */
LfHookBus *
lf_ui_manager_get_hooks(LfUiManager *self);

/**
 * lf_ui_manager_set_skin:
 * @self: an #LfUiManager
 * @skin: (nullable): the skin to draw with (loaded by the caller)
 */
void
lf_ui_manager_set_skin(
	LfUiManager *self,
	LfUiSkin    *skin
);

/**
 * lf_ui_manager_get_skin:
 * @self: an #LfUiManager
 *
 * Returns: (transfer none) (nullable): the active skin
 */
LfUiSkin *
lf_ui_manager_get_skin(LfUiManager *self);

/**
 * lf_ui_manager_create_frame:
 * @self: an #LfUiManager
 * @type_name: widget type name ("Frame", "Texture", "FontString", "Button")
 * @name: (nullable): global name, %NULL for an anonymous frame
 * @parent: (nullable): parent, %NULL for the root
 * @owner: (nullable): owner tag (mod id), %NULL for the engine
 * @error: return location for a #GError
 *
 * Returns: (transfer none) (nullable): the new frame, owned by the
 *   manager; %NULL with %LF_ERROR_NOT_FOUND for an unknown type or
 *   %LF_ERROR_FAILED for a duplicate name
 */
LfUiFrame *
lf_ui_manager_create_frame(
	LfUiManager  *self,
	const gchar  *type_name,
	const gchar  *name,
	LfUiFrame    *parent,
	const gchar  *owner,
	GError      **error
);

/**
 * lf_ui_manager_get_frame:
 * @self: an #LfUiManager
 * @name: a global frame name
 *
 * Returns: (transfer none) (nullable): the frame, or %NULL
 */
LfUiFrame *
lf_ui_manager_get_frame(
	LfUiManager *self,
	const gchar *name
);

/**
 * lf_ui_manager_destroy_frame:
 * @self: an #LfUiManager
 * @frame: a frame (not the root)
 *
 * Destroys @frame and its subtree; anchors pointing at them are dropped.
 */
void
lf_ui_manager_destroy_frame(
	LfUiManager *self,
	LfUiFrame   *frame
);

/**
 * lf_ui_manager_destroy_owner:
 * @self: an #LfUiManager
 * @owner: an owner tag (mod id)
 *
 * Destroys every frame created with @owner (mod unload).
 *
 * Returns: the number of frames destroyed (subtrees included)
 */
guint
lf_ui_manager_destroy_owner(
	LfUiManager *self,
	const gchar *owner
);

/**
 * lf_ui_manager_get_frame_count:
 * @self: an #LfUiManager
 *
 * Returns: frames alive, the root included
 */
guint
lf_ui_manager_get_frame_count(LfUiManager *self);

/**
 * lf_ui_manager_fire_event:
 * @self: an #LfUiManager
 * @event: UI event name (e.g. "PLAYER_ENTERING_WORLD")
 * @args: (nullable): event arguments as fields of an event (any hook
 *   point; only its fields are read)
 *
 * Returns: the number of frames whose OnEvent ran
 */
guint
lf_ui_manager_fire_event(
	LfUiManager *self,
	const gchar *event,
	LfHookEvent *args
);

/**
 * lf_ui_manager_update:
 * @self: an #LfUiManager
 * @delta: seconds since the last update
 */
void
lf_ui_manager_update(
	LfUiManager *self,
	gdouble      delta
);

/**
 * lf_ui_manager_layout:
 * @self: an #LfUiManager
 * @screen_width: window width in pixels
 * @screen_height: window height in pixels
 *
 * Resolves every frame's rectangle on the skin's virtual canvas (320x200
 * without a skin).
 */
void
lf_ui_manager_layout(
	LfUiManager *self,
	gint         screen_width,
	gint         screen_height
);

/**
 * lf_ui_manager_get_canvas_size:
 * @self: an #LfUiManager
 * @width: (out) (optional): virtual canvas width of the last layout
 * @height: (out) (optional): virtual canvas height
 */
void
lf_ui_manager_get_canvas_size(
	LfUiManager *self,
	gfloat      *width,
	gfloat      *height
);

/**
 * lf_ui_manager_draw:
 * @self: an #LfUiManager
 * @screen_width: window width in pixels
 * @screen_height: window height in pixels
 *
 * Draws every visible frame through the skin.  Needs a graphics context
 * and a skin; without a skin nothing is drawn.
 */
void
lf_ui_manager_draw(
	LfUiManager *self,
	gint         screen_width,
	gint         screen_height
);

/**
 * lf_ui_manager_pointer_move:
 * @self: an #LfUiManager
 * @x: pointer X, screen pixels
 * @y: pointer Y, screen pixels
 *
 * Updates hover (OnEnter / OnLeave).
 *
 * Returns: %TRUE when the pointer is over a mouse-enabled frame
 */
gboolean
lf_ui_manager_pointer_move(
	LfUiManager *self,
	gfloat       x,
	gfloat       y
);

/**
 * lf_ui_manager_pointer_button:
 * @self: an #LfUiManager
 * @button: pointer button (0 = left, 1 = right, 2 = middle)
 * @pressed: %TRUE on press, %FALSE on release
 * @x: pointer X, screen pixels
 * @y: pointer Y, screen pixels
 *
 * Returns: %TRUE when a frame consumed the button
 */
gboolean
lf_ui_manager_pointer_button(
	LfUiManager *self,
	gint         button,
	gboolean     pressed,
	gfloat       x,
	gfloat       y
);

/**
 * lf_ui_manager_key:
 * @self: an #LfUiManager
 * @key: key name as in the `input:` configuration ("Escape", "W", ...)
 * @pressed: %TRUE on press
 *
 * Returns: %TRUE when the focused frame consumed the key
 */
gboolean
lf_ui_manager_key(
	LfUiManager *self,
	const gchar *key,
	gboolean     pressed
);

/**
 * lf_ui_manager_get_focus:
 * @self: an #LfUiManager
 *
 * Returns: (transfer none) (nullable): the frame that receives keys (the
 *   last clicked keyboard-enabled frame), or %NULL
 */
LfUiFrame *
lf_ui_manager_get_focus(LfUiManager *self);

/**
 * lf_ui_manager_set_focus:
 * @self: an #LfUiManager
 * @frame: (nullable): a keyboard-enabled frame of @self, or %NULL
 *
 * Gives @frame the keyboard focus without a click, for windows that
 * take keys as soon as they open (the name field and the questionnaires
 * of character creation).  %NULL, or a frame that is not keyboard
 * enabled or belongs to another manager, clears the focus.
 */
void
lf_ui_manager_set_focus(
	LfUiManager *self,
	LfUiFrame   *frame
);

/**
 * lf_ui_manager_get_canvas_scale:
 * @self: an #LfUiManager
 *
 * Returns: screen pixels per virtual unit of the last layout (pointer
 *   coordinates are divided by it)
 */
gfloat
lf_ui_manager_get_canvas_scale(LfUiManager *self);

/**
 * lf_ui_manager_get_draw_order:
 * @self: an #LfUiManager
 *
 * The visible frames from bottom to top: by #LfUiStrata, then level,
 * then creation order (what lf_ui_manager_draw() walks and
 * lf_ui_manager_get_frame_at() searches backwards).
 *
 * Returns: (transfer container) (element-type LfUiFrame): the frames
 */
GPtrArray *
lf_ui_manager_get_draw_order(LfUiManager *self);

/**
 * lf_ui_manager_load_skin:
 * @self: an #LfUiManager
 * @assets: the asset store the skin loads fonts and art from
 * @error: return location for a #GError
 *
 * Creates the skin named by `ui.skin` (#LfUiSkinClassic or
 * #LfUiSkinModern; a kind that cannot be created falls back to the
 * classic skin with a message), loads it and makes it the active skin; `ui.scale` follows the
 * configuration from then on.  Fonts load at once and need no
 * graphics context; textures upload on first draw.
 *
 * Returns: %TRUE when a skin is active
 */
gboolean
lf_ui_manager_load_skin(
	LfUiManager  *self,
	LfAssets     *assets,
	GError      **error
);

/**
 * lf_ui_manager_switch_skin:
 * @self: an #LfUiManager
 * @kind: the skin wanted
 * @error: return location for a #GError
 *
 * M14 (U14.5): the live skin switch.  Creates and loads the skin of
 * @kind from the assets of the last lf_ui_manager_load_skin() and, once
 * it loaded, makes it the active skin: every frame stays, the layout
 * runs again at the last screen size, #LfUiManager::skin-changed is
 * emitted (the built-in windows rebuild their open contents) and the UI
 * event "SKIN_CHANGED" fires with "skin" (the kind's nick).  Changing
 * `ui.skin` calls it.  A kind already active does nothing.
 *
 * Returns: %TRUE when @kind is active; %FALSE with %LF_ERROR_FAILED
 *   before any skin was loaded, or the new skin's error (the current
 *   skin stays)
 */
gboolean
lf_ui_manager_switch_skin(
	LfUiManager   *self,
	LfUiSkinKind   kind,
	GError       **error
);

/**
 * lf_ui_manager_get_skin_switch_count:
 * @self: an #LfUiManager
 *
 * Returns: how many times the active skin was replaced (the first skin
 *   is not a switch)
 */
guint
lf_ui_manager_get_skin_switch_count(LfUiManager *self);

/**
 * lf_ui_manager_resolve:
 * @self: an #LfUiManager
 *
 * Resolves every frame's anchors again on the canvas of the last
 * lf_ui_manager_layout() (for a pass that moved frames after the layout,
 * such as the HUD layout's, #LfUiManager::laid-out).
 */
void
lf_ui_manager_resolve(LfUiManager *self);

/**
 * LfUiManager::laid-out:
 * @self: the manager
 *
 * Emitted at the end of every lf_ui_manager_layout(), every frame's
 * rectangle resolved: handlers may move frames by their measured
 * rectangles and call lf_ui_manager_resolve() (the HUD layout, see
 * docs/ui/hud-layout.org).
 */

/**
 * LfUiManager::skin-changed:
 * @self: the manager
 * @skin: the skin now active
 *
 * M14 (U14.5): another skin replaced the active one (after the new
 * layout, before "SKIN_CHANGED" fires).
 */

/**
 * lf_ui_manager_get_frame_at:
 * @self: an #LfUiManager
 * @x: X, virtual canvas units
 * @y: Y, virtual canvas units
 *
 * Returns: (transfer none) (nullable): the topmost visible,
 *   mouse-enabled frame at the point
 */
LfUiFrame *
lf_ui_manager_get_frame_at(
	LfUiManager *self,
	gfloat       x,
	gfloat       y
);

G_END_DECLS

#endif /* LF_UI_MANAGER_H */

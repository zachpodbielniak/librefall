/*
 * lf-ui-action-bars.h - the action bars on the HUD
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.3.  The presentation of #LfActionBars: the shown bars
 * centred at the bottom of the screen (the first lowest), each a row of
 * %LF_ACTION_BAR_SLOTS buttons with the content's icon (or its name's
 * first letters), the key bound to it (a gamepad glyph while the
 * gamepad is in use), the count, a cooldown shade that shrinks as it
 * runs out, a grey shade when it cannot be used and a gold glow when it
 * is on (an equipment set worn, a macro running); the first bar's page.
 * Content is dragged onto the bars from the spellbook, the inventory
 * and the macro window, moved between buttons, and dragged off to
 * remove it; a click uses a button.  Shift and the mouse wheel over a
 * bar turn its page.  With the gamepad's pointer the pointer snaps to
 * the nearest button (cursor assist).  Both skins draw it.  See
 * docs/ui/action-bars.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_ACTION_BARS_H
#define LF_UI_ACTION_BARS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"
#include "ui/lf-ui-frame.h"

G_BEGIN_DECLS

/**
 * LF_UI_ACTION_BARS_HUD_NAME:
 *
 * The HUD frame tree of the bars: "HudActionBar<B>" (B from 1) with its
 * buttons "HudActionBar<B>Slot<S>" (S from 1; parts ...Icon, ...Shade,
 * ...Cooldown, ...Glow, ...Glyph, ...Key, ...Count, ...Text), the first
 * bar's "HudActionBar1Page", the carried content "HudActionBarsCursor"
 * and the quick-keybind hint "HudActionBarsHint".
 */
#define LF_UI_ACTION_BARS_HUD_NAME "HudActionBars"

/**
 * LF_UI_ACTION_BARS_SLOT_SIZE:
 *
 * A button's side, canvas units.
 */
#define LF_UI_ACTION_BARS_SLOT_SIZE (14.0f)

/**
 * LF_UI_ACTION_BARS_ASSIST_RADIUS:
 *
 * How near (canvas units) the gamepad's pointer must come to a button
 * to snap onto its centre.
 */
#define LF_UI_ACTION_BARS_ASSIST_RADIUS (10.0f)

/**
 * lf_ui_action_bars_install:
 * @ui: the UI manager
 * @session: the session (its #LfActionBars)
 * @error: return location for a #GError
 *
 * Builds %LF_UI_ACTION_BARS_HUD_NAME, the macro window and the key
 * binding window, and makes the spellbook's and the inventory's rows
 * draggable onto the bars.  lf_ui_windows_install() calls it.
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED when installed already
 */
gboolean
lf_ui_action_bars_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_action_bars_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * `macros` toggles the macro window, `keybindings` the key binding
 * window (closing other windows first); `pause` while content is carried
 * lets it go.
 *
 * Returns: %TRUE when the action was taken
 */
gboolean
lf_ui_action_bars_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_action_bars_update:
 * @ui: the UI manager
 * @delta: seconds since the last update
 *
 * What the HUD frame's OnUpdate does: every shown button's icon, key,
 * count, cooldown and shades, the page, the carried content.
 *
 * Returns: %TRUE when the bars are installed
 */
gboolean
lf_ui_action_bars_update(
	LfUiManager *ui,
	gdouble      delta
);

/**
 * lf_ui_action_bars_set_input:
 * @ui: the UI manager
 * @input: (nullable): the game's input (weak), whose last device picks
 *   key labels or gamepad glyphs
 */
void
lf_ui_action_bars_set_input(
	LfUiManager *ui,
	LfInput     *input
);

/**
 * lf_ui_action_bars_set_pointer:
 * @ui: the UI manager
 * @x: the pointer, canvas units
 * @y: the pointer, canvas units
 *
 * Where carried content is drawn (the game sets it every frame).
 */
void
lf_ui_action_bars_set_pointer(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y
);

/**
 * lf_ui_action_bars_pick_up:
 * @ui: the UI manager
 * @kind: what to carry
 * @id: the content (as lf_action_bars_place() takes it)
 *
 * Puts content on the pointer: the bars show above every window until
 * it is dropped on a button (lf_ui_action_bars_drop_at(), or a click on
 * a button) or let go (lf_ui_action_bars_cancel_carry()).
 *
 * Returns: %TRUE when carried
 */
gboolean
lf_ui_action_bars_pick_up(
	LfUiManager      *ui,
	LfActionSlotKind  kind,
	const gchar      *id
);

/**
 * lf_ui_action_bars_pick_up_slot:
 * @ui: the UI manager
 * @bar: a bar
 * @index: a button of its current page
 *
 * Carries a button's content (a drag that moves or removes it).
 *
 * Returns: %TRUE when the button held something
 */
gboolean
lf_ui_action_bars_pick_up_slot(
	LfUiManager *ui,
	guint        bar,
	guint        index
);

/**
 * lf_ui_action_bars_is_carrying:
 * @ui: the UI manager
 *
 * Returns: %TRUE while content is on the pointer
 */
gboolean
lf_ui_action_bars_is_carrying(LfUiManager *ui);

/**
 * lf_ui_action_bars_cancel_carry:
 * @ui: the UI manager
 *
 * Lets the carried content go (a button it came from keeps it).
 */
void
lf_ui_action_bars_cancel_carry(LfUiManager *ui);

/**
 * lf_ui_action_bars_drop_at:
 * @ui: the UI manager
 * @x: canvas units
 * @y: canvas units
 *
 * Drops the carried content: on a button it is placed there (content
 * from another button swaps with it); elsewhere content from a button
 * is removed from the bars and other content is let go.
 *
 * Returns: %TRUE when it landed on a button
 */
gboolean
lf_ui_action_bars_drop_at(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y
);

/**
 * lf_ui_action_bars_slot_at:
 * @ui: the UI manager
 * @x: canvas units
 * @y: canvas units
 * @out_bar: (out) (optional): the bar
 * @out_index: (out) (optional): the button
 *
 * Returns: %TRUE when a shown button is at (@x, @y)
 */
gboolean
lf_ui_action_bars_slot_at(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y,
	guint       *out_bar,
	guint       *out_index
);

/**
 * lf_ui_action_bars_set_offset:
 * @ui: the UI manager
 * @dx: canvas units right
 * @dy: canvas units down
 *
 * M8 (U8.4): moves the bars (and the quick-bind hint) as one piece from
 * their place at the bottom; the HUD layout sets it.
 */
void
lf_ui_action_bars_set_offset(
	LfUiManager *ui,
	gfloat       dx,
	gfloat       dy
);

/**
 * lf_ui_action_bars_get_offset:
 * @ui: the UI manager
 * @dx: (out) (optional): canvas units right
 * @dy: (out) (optional): canvas units down
 */
void
lf_ui_action_bars_get_offset(
	LfUiManager *ui,
	gfloat      *dx,
	gfloat      *dy
);

/**
 * lf_ui_action_bars_get_bounds:
 * @ui: the UI manager
 * @out: (out caller-allocates): the union of the bars shown, canvas
 *   units (their last layout)
 *
 * Returns: %FALSE when no bar shows
 */
gboolean
lf_ui_action_bars_get_bounds(
	LfUiManager *ui,
	LfUiRect    *out
);

/**
 * lf_ui_action_bars_get_slot_rect:
 * @ui: the UI manager
 * @bar: a bar
 * @index: a button
 * @out: (out caller-allocates): its rectangle, canvas units
 *
 * Returns: %FALSE when the button is not shown
 */
gboolean
lf_ui_action_bars_get_slot_rect(
	LfUiManager *ui,
	guint        bar,
	guint        index,
	LfUiRect    *out
);

/**
 * lf_ui_action_bars_wheel:
 * @ui: the UI manager
 * @x: the pointer, canvas units
 * @y: the pointer, canvas units
 * @delta: the wheel's movement (positive: away from the player)
 *
 * Shift and the wheel over a bar: its previous (up) or next page.
 *
 * Returns: %TRUE when a bar turned
 */
gboolean
lf_ui_action_bars_wheel(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y,
	gfloat       delta
);

/**
 * lf_ui_action_bars_assist_pointer:
 * @ui: the UI manager
 * @x: the gamepad's pointer, canvas units
 * @y: the gamepad's pointer, canvas units
 * @out_x: (out): the pointer after the assist
 * @out_y: (out): the pointer after the assist
 *
 * Cursor assist: within %LF_UI_ACTION_BARS_ASSIST_RADIUS of a shown
 * button's centre the pointer snaps onto it.
 *
 * Returns: %TRUE when it snapped
 */
gboolean
lf_ui_action_bars_assist_pointer(
	LfUiManager *ui,
	gfloat       x,
	gfloat       y,
	gfloat      *out_x,
	gfloat      *out_y
);

/**
 * lf_ui_action_bars_set_raised:
 * @ui: the UI manager
 * @raised: show the bars above the windows (quick-keybind mode, the
 *   macro window)
 */
void
lf_ui_action_bars_set_raised(
	LfUiManager *ui,
	gboolean     raised
);

/**
 * lf_ui_action_bars_get_hover:
 * @ui: the UI manager
 * @out_bar: (out) (optional): the bar
 * @out_index: (out) (optional): the button
 *
 * Returns: %TRUE while the pointer is over a shown button
 */
gboolean
lf_ui_action_bars_get_hover(
	LfUiManager *ui,
	guint       *out_bar,
	guint       *out_index
);

/**
 * lf_ui_action_bars_set_hint:
 * @ui: the UI manager
 * @text: (nullable): a line above the bars, %NULL to hide it
 */
void
lf_ui_action_bars_set_hint(
	LfUiManager *ui,
	const gchar *text
);

/**
 * lf_ui_action_bars_describe_slot:
 * @ui: the UI manager
 * @bar: a bar
 * @index: a button
 *
 * What a button shows, for scripts and tests: "label|key|count|state"
 * with the label (or ""), the key label (or glyph), the count ("" for
 * none) and the state ("ready", "grey", "cooldown", "on", "missing",
 * "empty").
 *
 * Returns: (transfer full) (nullable): the text, %NULL when the button
 *   is not shown
 */
gchar *
lf_ui_action_bars_describe_slot(
	LfUiManager *ui,
	guint        bar,
	guint        index
);

G_END_DECLS

#endif /* LF_UI_ACTION_BARS_H */

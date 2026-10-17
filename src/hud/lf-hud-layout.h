/*
 * lf-hud-layout.h - where the HUD's pieces sit, and the file that keeps it
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  The HUD layout over libregnum's #LrgHudLayout: every
 * HUD piece (the classic compass, vitals and messages, the mode icon,
 * the quest tracker and herald, the action bars, the world tooltip, the
 * quick-loot plaque, the target frame, the pickup feed, the mode wheel,
 * and pieces mods add) can be moved, locked, hidden and reset by the
 * player; the layout is the account's, kept in
 * `$XDG_CONFIG_HOME/librefall/hud-layout.yaml`.  See
 * docs/ui/hud-layout.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_HUD_LAYOUT_H
#define LF_HUD_LAYOUT_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_HUD_LAYOUT_FILE_NAME:
 *
 * The layout file's name in the configuration directory.
 */
#define LF_HUD_LAYOUT_FILE_NAME "hud-layout.yaml"

#define LF_TYPE_HUD_LAYOUT (lf_hud_layout_get_type())

G_DECLARE_FINAL_TYPE(LfHudLayout, lf_hud_layout, LF, HUD_LAYOUT, GObject)

/**
 * LfHudLayout:
 *
 * The pieces by id ("compass", "quest-tracker", "quick-loot", ...), each
 * with the global name of its UI frame and whether the layout places it
 * (the pieces of U8.4, which have a default placement) or only moves the
 * placement its own module gives it (the older pieces: the HUD learns
 * where they are, lf_hud_layout_learn_default()).
 *
 * Changes the player makes through this object (set, move, place, lock,
 * hide, reset) are written to the layout file at once when it has a
 * path; a file that cannot be written logs a warning and the layout
 * keeps working.
 *
 * Signals: #LfHudLayout::changed (forwarded from the #LrgHudLayout).
 */

/**
 * LfHudLayout::changed:
 * @self: the layout
 * @piece_id: (nullable): the piece, %NULL for many
 */

/**
 * lf_hud_layout_new:
 *
 * Returns: (transfer full): a layout with the built-in pieces, no file
 */
LfHudLayout *
lf_hud_layout_new(void);

/**
 * lf_hud_layout_get_model:
 * @self: an #LfHudLayout
 *
 * Returns: (transfer none) (type GObject.Object): the libregnum
 *   #LrgHudLayout underneath
 */
gpointer
lf_hud_layout_get_model(LfHudLayout *self);

/**
 * lf_hud_layout_add_piece:
 * @self: an #LfHudLayout
 * @piece_id: the piece's id
 * @label: (nullable): its name in the editor
 * @frame_name: the global name of the UI frame that is the piece
 * @placed: %TRUE when the layout places the frame (with the default
 *   below), %FALSE when the frame's own anchors are moved
 * @anchor: the default anchor (placed pieces), an #LrgHudAnchor value
 * @x: the default horizontal offset
 * @y: the default vertical offset
 *
 * Adds a piece (mods and addons add theirs).
 *
 * Returns: %TRUE when added; %FALSE for a duplicate id or bad values
 */
gboolean
lf_hud_layout_add_piece(
	LfHudLayout  *self,
	const gchar  *piece_id,
	const gchar  *label,
	const gchar  *frame_name,
	gboolean      placed,
	gint          anchor,
	gfloat        x,
	gfloat        y
);

/**
 * lf_hud_layout_get_pieces:
 * @self: an #LfHudLayout
 *
 * Returns: (transfer full) (array zero-terminated=1): the piece ids
 */
gchar **
lf_hud_layout_get_pieces(LfHudLayout *self);

/**
 * lf_hud_layout_get_frame_name:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 *
 * Returns: (transfer none) (nullable): the piece's frame name
 */
const gchar *
lf_hud_layout_get_frame_name(
	LfHudLayout *self,
	const gchar *piece_id
);

/**
 * lf_hud_layout_find_by_frame:
 * @self: an #LfHudLayout
 * @frame_name: a frame's global name
 *
 * Returns: (transfer none) (nullable): the id of the piece that frame is
 */
const gchar *
lf_hud_layout_find_by_frame(
	LfHudLayout *self,
	const gchar *frame_name
);

/**
 * lf_hud_layout_is_placed:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 *
 * Returns: %TRUE when the layout places the piece (rather than moving
 *   its own placement)
 */
gboolean
lf_hud_layout_is_placed(
	LfHudLayout *self,
	const gchar *piece_id
);

/**
 * lf_hud_layout_learn_default:
 * @self: an #LfHudLayout
 * @piece_id: a piece that places itself
 * @left: where its module put it, canvas units
 * @top: its top
 * @width: its width
 * @height: its height
 * @canvas_width: the canvas
 * @canvas_height: the canvas
 *
 * Records where a piece that places itself is without the player's
 * placement, as a default anchored to the third of the canvas it lies
 * in.  Not written to the file.
 *
 * Returns: %TRUE for such a piece
 */
gboolean
lf_hud_layout_learn_default(
	LfHudLayout *self,
	const gchar *piece_id,
	gfloat       left,
	gfloat       top,
	gfloat       width,
	gfloat       height,
	gfloat       canvas_width,
	gfloat       canvas_height
);

/**
 * lf_hud_layout_get_position:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 * @anchor: (out) (optional): the anchor, an #LrgHudAnchor value
 * @x: (out) (optional): the horizontal offset
 * @y: (out) (optional): the vertical offset
 *
 * Returns: %TRUE for a known piece
 */
gboolean
lf_hud_layout_get_position(
	LfHudLayout  *self,
	const gchar  *piece_id,
	gint         *anchor,
	gfloat       *x,
	gfloat       *y
);

/**
 * lf_hud_layout_set_position:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 * @anchor: the anchor, an #LrgHudAnchor value
 * @x: the horizontal offset
 * @y: the vertical offset
 *
 * Returns: %TRUE when placed (%FALSE: unknown or locked)
 */
gboolean
lf_hud_layout_set_position(
	LfHudLayout  *self,
	const gchar  *piece_id,
	gint          anchor,
	gfloat        x,
	gfloat        y
);

/**
 * lf_hud_layout_move_by:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 * @dx: canvas units right
 * @dy: canvas units down
 *
 * Returns: %TRUE when moved (%FALSE: unknown or locked)
 */
gboolean
lf_hud_layout_move_by(
	LfHudLayout *self,
	const gchar *piece_id,
	gfloat       dx,
	gfloat       dy
);

/**
 * lf_hud_layout_place_rect:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 * @left: its new left edge
 * @top: its new top edge
 * @width: its width
 * @height: its height
 * @canvas_width: the canvas
 * @canvas_height: the canvas
 *
 * A drag (lrg_hud_layout_place_rect()).
 *
 * Returns: %TRUE when placed (%FALSE: unknown or locked)
 */
gboolean
lf_hud_layout_place_rect(
	LfHudLayout *self,
	const gchar *piece_id,
	gfloat       left,
	gfloat       top,
	gfloat       width,
	gfloat       height,
	gfloat       canvas_width,
	gfloat       canvas_height
);

/**
 * lf_hud_layout_is_modified:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 *
 * Returns: %TRUE when the player placed the piece
 */
gboolean
lf_hud_layout_is_modified(
	LfHudLayout *self,
	const gchar *piece_id
);

/**
 * lf_hud_layout_set_locked:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 * @locked: %TRUE to lock it in place
 *
 * Returns: %TRUE for a known piece
 */
gboolean
lf_hud_layout_set_locked(
	LfHudLayout *self,
	const gchar *piece_id,
	gboolean     locked
);

/**
 * lf_hud_layout_get_locked:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 *
 * Returns: %TRUE when locked
 */
gboolean
lf_hud_layout_get_locked(
	LfHudLayout *self,
	const gchar *piece_id
);

/**
 * lf_hud_layout_set_hidden:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 * @hidden: %TRUE to hide it
 *
 * Returns: %TRUE for a known piece
 */
gboolean
lf_hud_layout_set_hidden(
	LfHudLayout *self,
	const gchar *piece_id,
	gboolean     hidden
);

/**
 * lf_hud_layout_get_hidden:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 *
 * Returns: %TRUE when hidden
 */
gboolean
lf_hud_layout_get_hidden(
	LfHudLayout *self,
	const gchar *piece_id
);

/**
 * lf_hud_layout_reset:
 * @self: an #LfHudLayout
 * @piece_id: (nullable): a piece, %NULL for every piece
 *
 * Returns: %TRUE for a known piece (always with %NULL)
 */
gboolean
lf_hud_layout_reset(
	LfHudLayout *self,
	const gchar *piece_id
);

/**
 * lf_hud_layout_get_path:
 * @self: an #LfHudLayout
 *
 * Returns: (transfer none) (nullable): the layout file
 */
const gchar *
lf_hud_layout_get_path(LfHudLayout *self);

/**
 * lf_hud_layout_set_path:
 * @self: an #LfHudLayout
 * @path: (nullable): the layout file, %NULL to keep the layout in memory
 */
void
lf_hud_layout_set_path(
	LfHudLayout *self,
	const gchar *path
);

/**
 * lf_hud_layout_load:
 * @self: an #LfHudLayout
 * @error: return location for a #GError
 *
 * Reads the layout file (lrg_hud_layout_load_from_file(); a missing file
 * is the default layout).  A bad file fails with %LF_ERROR_INVALID_DATA
 * (%LF_ERROR_INCOMPATIBLE for a newer version) and changes nothing.
 * Without a path nothing happens.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_hud_layout_load(
	LfHudLayout  *self,
	GError      **error
);

/**
 * lf_hud_layout_save:
 * @self: an #LfHudLayout
 * @error: return location for a #GError
 *
 * Writes the layout file (changes made through this object do it
 * themselves).  Without a path nothing happens.
 *
 * Returns: %TRUE on success; %LF_ERROR_IO when the file cannot be written
 */
gboolean
lf_hud_layout_save(
	LfHudLayout  *self,
	GError      **error
);

G_END_DECLS

#endif /* LF_HUD_LAYOUT_H */

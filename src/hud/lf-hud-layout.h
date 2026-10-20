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

/**
 * LF_HUD_LAYOUT_MARGIN:
 *
 * Canvas units kept free between the pieces and the canvas's edges.
 */
#define LF_HUD_LAYOUT_MARGIN (2.0f)

/**
 * LF_HUD_LAYOUT_GAP:
 *
 * Canvas units kept free between two pieces that stack in one region.
 */
#define LF_HUD_LAYOUT_GAP (2.0f)

/**
 * LF_HUD_LAYOUT_ASIDE_GAP:
 *
 * Canvas units kept free beside a banner piece stepped aside from a piece
 * in its row (a long message beside the quest tracker): wider than
 * %LF_HUD_LAYOUT_GAP so a line of text does not run up to its neighbour.
 */
#define LF_HUD_LAYOUT_ASIDE_GAP (8.0f)

/**
 * LfHudRegion:
 * @LF_HUD_REGION_NONE: not laid out by regions: the piece sits at its
 *   anchor and offset (pieces mods add); the others keep clear of it
 * @LF_HUD_REGION_UNIT: top left, stacking down: the player's frame, the
 *   party and raid frames
 * @LF_HUD_REGION_TARGET: right of the player's frame, stacking down: the
 *   target frame, the target's target, the focus frame
 * @LF_HUD_REGION_RIGHT: top right, stacking down: the active effects,
 *   the status lines, then the quest and other trackers
 * @LF_HUD_REGION_BANNER: the central upper band, stacking down: the
 *   messages, the herald, toasts, banners and boss bars
 * @LF_HUD_REGION_CROSSHAIR: under the crosshair, stacking down: the world
 *   tooltip
 * @LF_HUD_REGION_CROSSHAIR_RIGHT: right of the crosshair, stacking down:
 *   the quick-loot plaque
 * @LF_HUD_REGION_BOTTOM: bottom centre, stacking up: the large HUD, the
 *   action bars, the controller's prompts, the breath and journey bars
 * @LF_HUD_REGION_BOTTOM_LEFT: bottom left, stacking up: the compass
 *   in the modern arrangement, the chat, the survival needs, the
 *   classic vitals and mode icon
 * @LF_HUD_REGION_BOTTOM_RIGHT: bottom right, stacking up: the pickup
 *   feed, the classic compass
 * @LF_HUD_REGION_LEFT: the left edge below the unit frames, stacking
 *   down: the escorted people's faces
 * @LF_HUD_REGION_OVERLAY: drawn over the whole view or at points of the
 *   world (the damage flash, hit numbers, the mode wheel, beacons): not
 *   laid out and not kept clear of
 *
 * Where a piece flows by default (lf_hud_layout_set_flow()).  The
 * regions' boxes and directions are in docs/ui/hud-layout.org.
 */
typedef enum {
	LF_HUD_REGION_NONE,
	LF_HUD_REGION_UNIT,
	LF_HUD_REGION_TARGET,
	LF_HUD_REGION_RIGHT,
	LF_HUD_REGION_BANNER,
	LF_HUD_REGION_CROSSHAIR,
	LF_HUD_REGION_CROSSHAIR_RIGHT,
	LF_HUD_REGION_BOTTOM,
	LF_HUD_REGION_BOTTOM_LEFT,
	LF_HUD_REGION_BOTTOM_RIGHT,
	LF_HUD_REGION_LEFT,
	LF_HUD_REGION_OVERLAY
} LfHudRegion;

#define LF_TYPE_HUD_REGION (lf_hud_region_get_type())
GType lf_hud_region_get_type(void);

/**
 * LfHudArrangement:
 * @LF_HUD_ARRANGEMENT_CLASSIC: Daggerfall's places for its own pieces
 *   (the compass bottom right, the vitals bottom left, the messages at
 *   the top), the modern pieces around them (the classic skin)
 * @LF_HUD_ARRANGEMENT_MODERN: an MMO's arrangement: unit frames top
 *   left, the target beside them, effects and trackers top right, the
 *   compass and the chat bottom left, the action bars bottom centre
 *   (the modern and plus skins)
 *
 * Which region table lf_hud_layout_solve() uses.
 */
typedef enum {
	LF_HUD_ARRANGEMENT_CLASSIC,
	LF_HUD_ARRANGEMENT_MODERN
} LfHudArrangement;

#define LF_TYPE_HUD_ARRANGEMENT (lf_hud_arrangement_get_type())
GType lf_hud_arrangement_get_type(void);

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
 * @piece_id: a piece
 * @left: where the HUD layout pass put it (lf_hud_layout_solve()),
 *   canvas units
 * @top: its top
 * @width: its width
 * @height: its height
 * @canvas_width: the canvas
 * @canvas_height: the canvas
 *
 * Records where a piece is without the player's placement (where the
 * regions put it), as a default anchored to the third of the canvas it
 * lies in, so a nudge in the editor starts from there.  Not written to
 * the file.
 *
 * Returns: %TRUE for a known piece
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

/**
 * lf_hud_layout_set_flow:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 * @classic_region: its region in %LF_HUD_ARRANGEMENT_CLASSIC
 * @modern_region: its region in %LF_HUD_ARRANGEMENT_MODERN
 * @order: its place in the region's stack (lower is nearer the region's
 *   start: the canvas edge)
 * @priority: what stays when space is short (higher stays; a piece of
 *   lower priority is shrunk to its least height, then hidden)
 *
 * Makes the piece flow: unless the player placed it, lf_hud_layout_solve()
 * stacks it in its region instead of its anchor.  Built-in pieces are
 * flowing; pieces of other modules call this once after
 * lf_hud_layout_add_piece().
 *
 * Returns: %TRUE when the piece exists
 */
gboolean
lf_hud_layout_set_flow(
	LfHudLayout  *self,
	const gchar  *piece_id,
	LfHudRegion   classic_region,
	LfHudRegion   modern_region,
	gint          order,
	gint          priority
);

/**
 * lf_hud_layout_get_region:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 * @arrangement: the arrangement
 *
 * Returns: the piece's region there, %LF_HUD_REGION_NONE for an unknown
 *   or anchored piece
 */
LfHudRegion
lf_hud_layout_get_region(
	LfHudLayout      *self,
	const gchar      *piece_id,
	LfHudArrangement  arrangement
);

/**
 * lf_hud_layout_get_priority:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 *
 * Returns: the piece's priority (0 for an unknown piece)
 */
gint
lf_hud_layout_get_priority(
	LfHudLayout *self,
	const gchar *piece_id
);

/**
 * lf_hud_layout_set_extent:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 * @shown: whether its module shows it now
 * @width: its width in canvas units
 * @height: its height in canvas units
 * @min_height: the least height it can shrink to (its @height when it
 *   cannot shrink)
 *
 * What the piece needs for the next lf_hud_layout_solve().  A piece
 * without an extent, or not @shown, takes no space.
 *
 * Returns: %TRUE when the piece exists and the sizes are usable
 */
gboolean
lf_hud_layout_set_extent(
	LfHudLayout *self,
	const gchar *piece_id,
	gboolean     shown,
	gfloat       width,
	gfloat       height,
	gfloat       min_height
);

/**
 * lf_hud_layout_set_extent_at:
 * @self: an #LfHudLayout
 * @piece_id: an anchored piece (%LF_HUD_REGION_NONE) its module places
 * @shown: whether its module shows it now
 * @x: its left edge, canvas units
 * @y: its top edge
 * @width: its width
 * @height: its height
 *
 * As lf_hud_layout_set_extent(), for a piece that stays where its module
 * put it (the crosshair, the large HUD): the flowing pieces keep clear.
 *
 * Returns: %TRUE when the piece exists and the values are usable
 */
gboolean
lf_hud_layout_set_extent_at(
	LfHudLayout *self,
	const gchar *piece_id,
	gboolean     shown,
	gfloat       x,
	gfloat       y,
	gfloat       width,
	gfloat       height
);

/**
 * lf_hud_layout_clear_extents:
 * @self: an #LfHudLayout
 *
 * Forgets every piece's extent (no piece takes space until set again).
 */
void
lf_hud_layout_clear_extents(LfHudLayout *self);

/**
 * lf_hud_layout_solve:
 * @self: an #LfHudLayout
 * @arrangement: the region table
 * @canvas_width: the canvas's width
 * @canvas_height: the canvas's height
 *
 * Lays out every shown piece: the player's placements and the anchored
 * pieces first, where they are; then each region's flowing pieces in
 * their order from the region's start, every piece sliding along the
 * region past whatever it would cover.  A piece that does not fit its
 * region makes room: of it, the pieces stacked before it and the pieces
 * it slid past, the one of lowest priority shrinks to its least height
 * or, already at it, is dropped, and the layout starts again.  So no two
 * laid-out pieces (other than the player's own placements and overlays)
 * overlap and all lie inside the canvas less %LF_HUD_LAYOUT_MARGIN.
 *
 * Returns: the number of pieces laid out
 */
guint
lf_hud_layout_solve(
	LfHudLayout      *self,
	LfHudArrangement  arrangement,
	gfloat            canvas_width,
	gfloat            canvas_height
);

/**
 * lf_hud_layout_get_solved:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 * @x: (out) (optional): left edge
 * @y: (out) (optional): top edge
 * @width: (out) (optional): width
 * @height: (out) (optional): height (less than asked when shrunk)
 *
 * Where the last lf_hud_layout_solve() put the piece.
 *
 * Returns: %TRUE when it was laid out; %FALSE when it was not shown,
 *   hidden by the player, an overlay or dropped for room
 */
gboolean
lf_hud_layout_get_solved(
	LfHudLayout *self,
	const gchar *piece_id,
	gfloat      *x,
	gfloat      *y,
	gfloat      *width,
	gfloat      *height
);

/**
 * lf_hud_layout_is_dropped:
 * @self: an #LfHudLayout
 * @piece_id: a piece
 *
 * Returns: %TRUE when the last solve hid the shown piece for lack of room
 */
gboolean
lf_hud_layout_is_dropped(
	LfHudLayout *self,
	const gchar *piece_id
);

G_END_DECLS

#endif /* LF_HUD_LAYOUT_H */

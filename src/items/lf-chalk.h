/*
 * lf-chalk.h - a piece of chalk that marks a dungeon floor
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.4). items.chalk. The behaviour is re-derived; no mod code,
 * icon or text is used. The actions chalk-place and chalk-remove stay
 * unbound (Y is not bound). See docs/items/chalk.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CHALK_H
#define LF_CHALK_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_CHALK_SAVE_SECTION:
 *
 * Save section for chalk marks, per interior. Version 1. Absent on an
 * older save, which is the classic state (no marks).
 */
#define LF_CHALK_SAVE_SECTION "chalk"

/**
 * LF_CHALK_ITEM_NAME:
 *
 * The shop template's name. Our words, no imported icon.
 */
#define LF_CHALK_ITEM_NAME "Piece of Chalk"

/**
 * LF_CHALK_ICON_COUNT:
 *
 * Arrow, cross, circle, square. Placing again on the same spot cycles them.
 */
#define LF_CHALK_ICON_COUNT (4)

/**
 * LF_CHALK_ICON_ARROW:
 *
 * The first mark.
 */
#define LF_CHALK_ICON_ARROW (0)

/**
 * LF_CHALK_CYCLE_RADIUS:
 *
 * Metres within which a new mark cycles the icon instead of adding one.
 */
#define LF_CHALK_CYCLE_RADIUS (0.35)

/**
 * LF_CHALK_REMOVE_RADIUS:
 *
 * Metres within which chalk-remove clears marks.
 */
#define LF_CHALK_REMOVE_RADIUS (0.50)

#define LF_TYPE_CHALK (lf_chalk_get_type())

G_DECLARE_FINAL_TYPE(LfChalk, lf_chalk, LF, CHALK, GObject)

/**
 * lf_chalk_attach:
 * @session: a session whose gameplay objects exist
 *
 * Attaches the chalk object (once) and registers the "chalk" save
 * section. The option is read on each stock and each mark.
 *
 * Returns: (transfer none): the session's object
 */
LfChalk *
lf_chalk_attach(LfSession *session);

/**
 * lf_chalk_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the object, or %NULL before attach
 */
LfChalk *
lf_chalk_get_for_session(LfSession *session);

/**
 * lf_chalk_add_to_stock:
 * @session: a session
 * @stock: the shelf being filled
 * @building_type: an #LfBuildingType
 *
 * When items.chalk is on and @building_type is a general store, adds one
 * piece of chalk. Other shops get none. Safe while the session has no
 * FALL.EXE templates: the piece comes from chalk's own table.
 */
void
lf_chalk_add_to_stock(
	LfSession        *session,
	LfItemCollection *stock,
	gint              building_type
);

/**
 * lf_chalk_make_item:
 * @self: an #LfChalk
 * @error: return location for a #GError
 *
 * Builds one piece of chalk. The player has to be carrying one before
 * a mark will take.
 *
 * Returns: (transfer full) (nullable): the item, or %NULL with @error
 */
LfItem *
lf_chalk_make_item(
	LfChalk  *self,
	GError  **error
);

/**
 * lf_chalk_place:
 * @session: a session
 * @error: return location for a #GError
 *
 * The chalk-place action. In a dungeon, with items.chalk on and a piece
 * of chalk in the inventory, writes a mark at the floor under the
 * player's feet. The normal follows the floor and is flipped to face up.
 * The same spot cycles the icon.
 *
 * Returns: %TRUE when a mark was written or cycled
 */
gboolean
lf_chalk_place(
	LfSession  *session,
	GError    **error
);

/**
 * lf_chalk_remove:
 * @session: a session
 *
 * The chalk-remove action. Clears marks within %LF_CHALK_REMOVE_RADIUS.
 *
 * Returns: %TRUE when at least one mark was cleared
 */
gboolean
lf_chalk_remove(LfSession *session);

/**
 * lf_chalk_get_count:
 * @self: an #LfChalk
 *
 * Returns: marks in the current space
 */
guint
lf_chalk_get_count(LfChalk *self);

/**
 * lf_chalk_get_mark:
 * @self: an #LfChalk
 * @index: a mark in the current space
 * @xyz: (out) (array fixed-size=3): the floor point
 * @normal: (out) (array fixed-size=3): the floor normal, facing up
 * @icon: (out): 0 .. %LF_CHALK_ICON_COUNT - 1
 *
 * Returns: %FALSE when @index is out of range
 */
gboolean
lf_chalk_get_mark(
	LfChalk *self,
	guint    index,
	gdouble  xyz[3],
	gdouble  normal[3],
	gint    *icon
);

/**
 * lf_chalk_append_automap_marks:
 * @self: an #LfChalk
 * @marks: (element-type gfloat): a growing array of engine positions, three floats each
 *
 * Appends the current space's marks. Quest marks already in @marks stay.
 */
void
lf_chalk_append_automap_marks(
	LfChalk *self,
	GArray  *marks
);

G_END_DECLS

#endif /* LF_CHALK_H */

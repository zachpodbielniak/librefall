/*
 * lf-way-out.h - the way-out compass: the nearest dungeon exit along the
 * walk grid's path
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.8.  The exit nearest *to walk* (not as the crow flies): the
 * walk grid's path to every exit door, the shortest one wins, and the
 * compass points at its next corner.  explore.way-out-compass shows it.
 * See docs/explore/way-out.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WAY_OUT_H
#define LF_WAY_OUT_H

#include <glib-object.h>

#include "lf-types.h"
#include "entity/lf-nav-grid.h"

G_BEGIN_DECLS

/**
 * LfWayOut:
 * @found: an exit was found
 * @walkable: the walk grid joins the player to it (else @next is the
 *   exit itself, as the crow flies)
 * @exit: (array fixed-size=3): the exit's standing point, engine space
 * @next: (array fixed-size=3): the next corner of the path (the exit
 *   when the path is straight)
 * @distance: metres along the path (straight for an unwalkable exit)
 * @bearing: degrees, the compass bearing from the player to @next
 *   (0 along +Z, clockwise, as the HUD compass)
 * @exit_index: which of the exits given (0-based)
 *
 * The answer of lf_way_out_find().  Plain value type.
 */
typedef struct {
	gboolean found;
	gboolean walkable;
	gfloat   exit[3];
	gfloat   next[3];
	gfloat   distance;
	gfloat   bearing;
	guint    exit_index;
} LfWayOut;

GType lf_way_out_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WAY_OUT (lf_way_out_get_type())

/**
 * lf_way_out_copy:
 * @self: a way out
 *
 * Returns: (transfer full): a copy
 */
LfWayOut *
lf_way_out_copy(const LfWayOut *self);

/**
 * lf_way_out_free:
 * @self: (transfer full): a way out
 */
void
lf_way_out_free(LfWayOut *self);

/**
 * lf_way_out_find:
 * @grid: the space's navigator (the walk grid or the navigation mesh)
 * @feet: (array fixed-size=3): the player's feet
 * @exits: (array length=n_floats): the exits' standing points, three
 *   floats each
 * @n_floats: the number of floats
 * @object_func: (scope call) (closure user_data) (nullable): which scene
 *   objects (doors) a path may cross, as lf_navigator_find_path()
 * @user_data: data for @object_func
 * @out: (out caller-allocates): the answer
 *
 * The exit with the shortest walk.  Exits the grid does not join are
 * used only when no exit is walkable (the nearest straight one then,
 * @walkable %FALSE).
 *
 * Returns: %TRUE when an exit was found
 */
gboolean
lf_way_out_find(
	LfNavigator     *grid,
	const gfloat    *feet,
	const gfloat    *exits,
	guint            n_floats,
	LfNavObjectFunc  object_func,
	gpointer         user_data,
	LfWayOut        *out
);

/**
 * lf_way_out_collect_exits:
 * @session: an #LfSession
 * @n_floats: (out): the number of floats
 *
 * The standing points in front of the dungeon's exit doors (static
 * doors of type %LF_STATIC_DOOR_TYPE_DUNGEON_EXIT), on the dungeon side.
 *
 * Returns: (transfer full) (array length=n_floats) (nullable): the
 *   points, %NULL outside dungeons or without exits
 */
gfloat *
lf_way_out_collect_exits(
	LfSession *session,
	guint     *n_floats
);

/**
 * lf_way_out_for_session:
 * @session: an #LfSession
 * @out: (out caller-allocates): the answer
 *
 * lf_way_out_find() for the player in the session's dungeon, over the
 * space's walk grid.  The paths are asked again only when the player
 * moved two metres or the space changed (cached on the session).
 *
 * Returns: %TRUE in a dungeon with an exit
 */
gboolean
lf_way_out_for_session(
	LfSession *session,
	LfWayOut  *out
);

G_END_DECLS

#endif /* LF_WAY_OUT_H */

/*
 * lf-server-room-source.h - where a server-run room's foes, doors and
 * containers come from (M17, U17.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.  When a room opens, #LfServerWorld asks its room
 * source for the room's *plan*: what stands in it when nobody has been
 * there (or its memory lapsed).  The server then runs the plan at its
 * fixed tick.  Two sources come with librefall: #LfServerSessionSource
 * (a headless #LfSession on the server's own ARENA2 install builds the
 * space and reads its foes, doors and loot) and #LfServerPlanSource
 * (plans given as data: tests, mods, hand-made event rooms).  See
 * docs/online/world.org, "Room plans".
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_ROOM_SOURCE_H
#define LF_SERVER_ROOM_SOURCE_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

#define LF_TYPE_SERVER_ROOM_SOURCE (lf_server_room_source_get_type())
G_DECLARE_INTERFACE(LfServerRoomSource, lf_server_room_source, LF, SERVER_ROOM_SOURCE, GObject)

/**
 * LfServerRoomSourceInterface:
 * @parent_iface: the parent interface
 * @build_plan: the plan of a room (see lf_server_room_source_build_plan())
 * The extension point of server-run rooms.
 */
struct _LfServerRoomSourceInterface {
	GTypeInterface parent_iface;

	GVariant * (*build_plan) (LfServerRoomSource  *self,
	                          const gchar         *key,
	                          GError             **error);
};

/**
 * lf_server_room_source_build_plan:
 * @self: an #LfServerRoomSource
 * @key: a valid room key
 * @error: return location for a #GError
 * The room's plan, an a{sv}:
 * - "foes" aa{sv}: "id" u (the object id within the room, e.g. the
 *   scene load id), "name" s, "mobile" i, "level" u, "health" u,
 *   "damage-min" u, "damage-max" u, "armor" u (0 .. 95: the chance in
 *   percent a blow misses), "speed" d, "x" "y" "z" d, "gold" u, "items"
 *   a(syuay) (name, #LfItemTier, value, item state);
 * - "doors" aa{sv}: "id" u, "x" "y" "z" d, "open" b, "locked" b,
 *   "lock" u, "box" (dddddd) (U17.5, optional: the doorway the closed
 *   door fills, minimum then maximum corner; without it a box of 1.2 x
 *   2.2 x 1.2 around the door's position);
 * - "containers" aa{sv}: "id" u, "name" s, "x" "y" "z" d, "gold" u,
 *   "items" a(syuay);
 * - "spawn" (ddd): where the dead stand again; "inn" b: rest heals
 *   faster here;
 * - "geometry" ay (U17.5, optional): the room's walls and floors,
 *   little-endian float32, nine per triangle (doors left out: they are
 *   their boxes); the server bakes a walk and sight mesh from it
 *   (#LfServerWorld, server key room-navigation): foes path round walls
 *   and through doors, shots and spells need a clear line.  A plan
 *   without it walks straight and sees everything, as before.
 * A room without anything is an empty plan.  The server checks every
 * field (lf_server_world_check_plan()) and refuses a malformed plan.
 * Returns: (transfer full) (nullable): the plan, or %NULL with @error
 */
GVariant *
lf_server_room_source_build_plan(
	LfServerRoomSource  *self,
	const gchar         *key,
	GError             **error
);

/* ------------------------------------------------------------------ */
/* LfServerPlanSource                                                 */

#define LF_TYPE_SERVER_PLAN_SOURCE (lf_server_plan_source_get_type())
G_DECLARE_FINAL_TYPE(LfServerPlanSource, lf_server_plan_source, LF, SERVER_PLAN_SOURCE, GObject)

/**
 * lf_server_plan_source_new:
 *
 * A room source of plans given as data; rooms without one are empty.
 *
 * Returns: (transfer full): the source
 */
LfServerPlanSource *
lf_server_plan_source_new(void);

/**
 * lf_server_plan_source_set_plan:
 * @self: an #LfServerPlanSource
 * @key: a valid room key
 * @plan: (transfer floating) (nullable): its plan (a{sv}), %NULL to
 *   forget it
 * @error: return location for a #GError
 * Returns: %FALSE with %LF_ERROR_INVALID_DATA for a bad key or a plan
 *   that is no dictionary
 */
gboolean
lf_server_plan_source_set_plan(
	LfServerPlanSource  *self,
	const gchar         *key,
	GVariant            *plan,
	GError             **error
);

G_END_DECLS

#endif /* LF_SERVER_ROOM_SOURCE_H */

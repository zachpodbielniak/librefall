/*
 * lf-pvp-map-private.h - the match maps: their halls and their points
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.2.  Not installed, not scanned.  The game lays a match
 * map out as a custom interior (prefix "pvp") from the player's own
 * BLOCKS.BSA; a server with world data (LfServerSessionSource's
 * session) lays out the same hall and reads its walkable floor for the
 * map's points.
 */

#ifndef LF_PVP_MAP_PRIVATE_H
#define LF_PVP_MAP_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* the most points a map's layout has */
#define LF_PVP_MAP_MAX_POINTS (8)

/* one point of a map: an objective, offset from the arrival */
typedef struct {
	LfPvpObjectiveKind kind;
	gint               team;      /* whose (-1: nobody's, a node) */
	gdouble            at[3];     /* offset from the arrival */
} LfPvpMapPoint;

/* a map's layout: the sides' spawns and the objectives */
typedef struct {
	gdouble       spawn[LF_PVP_TEAMS][3];
	LfPvpMapPoint points[LF_PVP_MAP_MAX_POINTS];
	guint         n_points;
	gboolean      walkable;      /* read from the hall's floor (else the fixed offsets) */
} LfPvpMapLayout;

/*
 * lf_pvp_map_build_block:
 * The RMB block of a match map: one building, the interior with the
 * most models among the blocks named for the map (arena: the fighters'
 * halls FIGH*, capture the flag: castles CAST*, resource control:
 * temples TEMP*, the Iliac Bay siege: palaces PALA*), else of any block,
 * without its people.
 */
LfRmbBlock *
lf_pvp_map_build_block(
	LfBlocksFile  *blocks,
	const gchar   *map,
	GError       **error
);

/* registers the custom interior builder "pvp" ("pvp:MAP:ID") on @world */
void
lf_pvp_map_register(LfWorld *world);

/*
 * lf_pvp_map_layout:
 * Lays @map out in @session's world (enters its hall, then goes back)
 * and places its points on the hall's walkable floor: the walk grid of
 * the hall (lf_nav_grid_ensure_for_world()), only floor connected to the
 * arrival.  The bases are the two connected places furthest apart; the
 * flags beside the bases, the wells in the middle and spread from the
 * bases and each other, the gates a third of the way from the attackers
 * and the banner by the defenders.  Offsets are from the arrival (the
 * hall's start marker, where every client arrives).  FALSE with @error
 * (the server then keeps the fixed offsets) when the hall cannot be
 * built or has too little floor.
 */
gboolean
lf_pvp_map_layout(
	LfSession       *session,
	const gchar     *map,
	LfPvpMapLayout  *out,
	gdouble         *out_arrival,
	GError         **error
);

G_END_DECLS

#endif /* LF_PVP_MAP_PRIVATE_H */

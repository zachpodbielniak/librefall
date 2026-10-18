/*
 * lf-super-wing.h - the layout of a super dungeon's wing
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4 (docs/bigcontent/super-dungeons.org).  A wing is a
 * custom dungeon grown from a seed out of the world's own RDB blocks,
 * as an Oblivion plane is, with the wing's roster as its enemies.  The
 * offline game, the realm's room source and the realm's clients all
 * make the wing with this one function, so they build the same walls
 * and the same markers (the server's foe ids are the scene's load ids).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SUPER_WING_H
#define LF_SUPER_WING_H

#include <glib-object.h>

#include "lf-types.h"
#include "bigcontent/lf-content-defs.h"
#include "world/lf-custom-dungeon.h"

G_BEGIN_DECLS

/**
 * lf_super_wing_make:
 * @world: (skip): the world whose BLOCKS.BSA supplies the blocks
 * @wing: (skip): the wing's definition (blocks, roster)
 * @tag: the custom dungeon's tag ("sd-3-1": 1 .. 48 letters, digits,
 *   '-', '_' or '.')
 * @seed: the layout's seed
 * @out_keep_x: (out) (optional): the keeper's block column in the grid
 * @out_keep_z: (out) (optional): its row
 * @error: return location for a #GError
 *
 * The same arguments make the same wing on every machine with the same
 * BLOCKS.BSA.
 *
 * Returns: (transfer full) (nullable): the layout with the roster
 *   added; %LF_ERROR_NOT_FOUND when BLOCKS.BSA has no dungeon blocks
 */
LfCustomDungeon *
lf_super_wing_make(
	LfWorld            *world,
	const LfSuperWing  *wing,
	const gchar        *tag,
	guint32             seed,
	gint               *out_keep_x,
	gint               *out_keep_z,
	GError            **error
);

/**
 * lf_super_wing_room_key:
 * @map_x: the map pixel X of the dungeon's location
 * @map_y: its Y
 * @tag: the wing's tag
 *
 * Returns: (transfer full): the realm's room key of the wing
 *   ("dungeon:X,Y:TAG")
 */
gchar *
lf_super_wing_room_key(
	gint         map_x,
	gint         map_y,
	const gchar *tag
);

/**
 * lf_elite_gate_make_wing:
 * @def: (skip): an Elite Gate grade
 * @level: the level of the group (picks the Daedra roster)
 *
 * The one wing of an Elite Gate's plane as a super dungeon wing: the
 * grade's blocks, the Oblivion roster of that level, the warden as the
 * keeper.  The realm and its clients make the plane the same way.
 *
 * Returns: (transfer full) (skip): the wing (free with
 *   lf_super_wing_free())
 */
LfSuperWing *
lf_elite_gate_make_wing(
	const LfEliteGateDef *def,
	gint                  level
);

/**
 * lf_super_wing_free:
 * @wing: (nullable) (skip): a wing made by lf_elite_gate_make_wing()
 */
void
lf_super_wing_free(LfSuperWing *wing);

G_END_DECLS

#endif /* LF_SUPER_WING_H */

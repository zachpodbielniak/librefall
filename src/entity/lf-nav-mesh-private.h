/*
 * lf-nav-mesh-private.h - the navigation mesh's bake cache and repairs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected (LrgNavPolyMeshCache is a libregnum
 * type, which librefall's GIR does not include).  Every LfWorld keeps an
 * LrgNavPolyMeshCache of the meshes baked in its spaces, keyed by the
 * digest of the bake's input (lrg_nav_poly_mesh_get_input_digest()), so
 * a space whose action models stand as they stood at an earlier bake
 * (a save loaded back, a lever pulled back, the certification's lever
 * search replaying from a save) loads that bake instead of baking again.
 * The mesh is the same either way.  Exported so tests/test-nav-mesh.c
 * can check the cache directly.  See docs/entity/navigation.org.
 */

#ifndef LF_NAV_MESH_PRIVATE_H
#define LF_NAV_MESH_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* how many bakes a world's cache keeps (the least recently used go) */
#define LF_NAV_MESH_CACHE_ENTRIES (8)

/*
 * lf_nav_mesh_bake_with_cache:
 * lf_nav_mesh_bake() through @cache (nullable: a plain bake): a cached
 * bake of the same input is loaded, a new bake stored.
 */
gboolean
lf_nav_mesh_bake_with_cache(
	LfNavMesh            *self,
	LfCollisionGeometry  *geometry,
	LfCollisionWorld     *collision,
	LfScene              *scene,
	LrgNavPolyMeshCache  *cache,
	GError              **error
);

/*
 * lf_nav_mesh_get_world_cache:
 * The bake cache of @world, made on first use and kept with the world.
 * Returns: (transfer none): the cache
 */
LrgNavPolyMeshCache *
lf_nav_mesh_get_world_cache(LfWorld *world);

/*
 * lf_nav_mesh_collect_ladders:
 * The gaps unit (G2): the ladders of a space's static triangles: the
 * triangles tagged LF_COLLISION_TAG_LADDER grouped into one box per
 * ladder (bounds overlapping within 0.2 m), six floats each (min, max).
 * The offline mesh and the realm's room plans (lf-server-session-source.c)
 * read ladders the same way.
 * Returns: (transfer full): the boxes (gfloat), possibly empty
 */
GArray *
lf_nav_mesh_collect_ladders(
	const gfloat  *vertices,
	guint          n_floats,
	const guint32 *tags,
	guint          n_tags
);

/*
 * lf_nav_mesh_ladder_ends:
 * A ladder box's foot (its bottom, in the middle of its X/Z bounds) and
 * top (its top there): the ends of its off-mesh link.
 */
void
lf_nav_mesh_ladder_ends(
	const gfloat *box,
	gfloat       *foot,
	gfloat       *top
);

/*
 * lf_nav_mesh_get_block_count:
 * M24: the portals lf_navigator_block() (the enemies' path repair)
 * removed since the last bake.  A repair is made for an enemy's capsule
 * and holds for every walker of the mesh, the player's agent too: the
 * agent bakes the mesh again when they leave it no route
 * (src/agent/lf-agent.c, plan()).
 */
guint
lf_nav_mesh_get_block_count(LfNavMesh *self);

/*
 * lf_nav_mesh_find_floor:
 * M24: the nearest point of the mesh's floor within @extents (half
 * sizes) of @point, into @out; FALSE without one.  The mechanism planner
 * asks for a mover's top this way (a hollow mover's inside is floor to
 * the heightfield too, and a wider projection finds that first).
 */
gboolean
lf_nav_mesh_find_floor(
	LfNavMesh    *self,
	const gfloat *point,
	const gfloat *extents,
	gfloat       *out
);

/*
 * lf_nav_mesh_get_floor_point:
 * M24: the middle of polygon @index's floor (its box's middle, at its
 * top), into @out; FALSE past the last polygon.  The agent's flights
 * choose landings among them.
 */
gboolean
lf_nav_mesh_get_floor_point(
	LfNavMesh *self,
	guint      index,
	gfloat    *out
);

G_END_DECLS

#endif /* LF_NAV_MESH_PRIVATE_H */

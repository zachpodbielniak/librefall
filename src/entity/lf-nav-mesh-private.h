/*
 * lf-nav-mesh-private.h - the navigation mesh's bake cache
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

G_END_DECLS

#endif /* LF_NAV_MESH_PRIVATE_H */

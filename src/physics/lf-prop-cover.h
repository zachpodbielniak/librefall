/*
 * lf-prop-cover.h - large billboard props as cover
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 (U12.2).  Daggerfall's flats (trees, statues, crates, standing
 * stones) are billboards without colliders: enemies see through them
 * and arrows fly through.  With `ai.prop-cover` every flat that reads as
 * solid stands an upright cylinder in this index, kept beside the
 * collision world, never in it (walking, the walk grid and ground
 * probes are unchanged); sight rays and missiles ask it after the
 * world.  Re-derived from Daggerfall Online's cover proxies
 * (src/ai/cover.js, MIT).  See docs/combat/tactics.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PROP_COVER_H
#define LF_PROP_COVER_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "physics/lf-collision-world.h"
#include "world/lf-scene.h"
#include "assets/lf-assets.h"

G_BEGIN_DECLS

/**
 * LF_PROP_COVER_MIN_HEIGHT:
 *
 * A flat lower than this many metres is clutter, not cover.
 */
#define LF_PROP_COVER_MIN_HEIGHT (1.2f)

/**
 * LF_PROP_COVER_MIN_WIDTH:
 *
 * ... as is one narrower than this.
 */
#define LF_PROP_COVER_MIN_WIDTH (0.5f)

/**
 * LF_PROP_COVER_RADIUS_SHARE:
 *
 * The cylinder's radius as a share of the drawn width (a sprite's
 * edges are mostly air).
 */
#define LF_PROP_COVER_RADIUS_SHARE (0.35f)

/**
 * LF_PROP_COVER_HEIGHT_SHARE:
 *
 * The cylinder's height as a share of the drawn height.
 */
#define LF_PROP_COVER_HEIGHT_SHARE (0.9f)

#define LF_TYPE_PROP_COVER (lf_prop_cover_get_type())

G_DECLARE_FINAL_TYPE(LfPropCover, lf_prop_cover, LF, PROP_COVER, GObject)

/**
 * LfPropCover:
 *
 * Upright cylinders (base, radius, height above a lift) in groups: 0
 * for an inside space, one group per exterior map pixel.  It rides its
 * #LfCollisionWorld (lf_prop_cover_get_for()): clearing the world
 * clears it and a floating origin shift moves it.  Ray queries walk a
 * 4 m grid, so thousands of trees stay cheap.
 *
 * A ray that starts inside a cylinder is not blocked by it, nor one
 * that ends inside it: a foe in a thicket still sees out and an arrow
 * loosed beside a trunk still flies, both ways.
 */

/**
 * lf_prop_cover_get_for:
 * @collision: a collision world
 *
 * Returns: (transfer none): its cover index, created on first use
 */
LfPropCover *
lf_prop_cover_get_for(LfCollisionWorld *collision);

/**
 * lf_prop_cover_peek:
 * @collision: a collision world
 *
 * Returns: (transfer none) (nullable): its cover index when one exists
 */
LfPropCover *
lf_prop_cover_peek(LfCollisionWorld *collision);

/**
 * lf_prop_cover_add:
 * @self: an #LfPropCover
 * @group: the group (0: the inside space)
 * @base: (array fixed-size=3): the centre of the cylinder's foot
 * @radius: metres, above 0
 * @height: metres, above 0
 *
 * Returns: %FALSE for a degenerate or non-finite cylinder (not added)
 */
gboolean
lf_prop_cover_add(
	LfPropCover  *self,
	guint         group,
	const gfloat *base,
	gfloat        radius,
	gfloat        height
);

/**
 * lf_prop_cover_is_cover_flat:
 * @archive: the flat's TEXTURE archive
 * @width: its drawn width in metres
 * @height: its drawn height
 *
 * Editor markers (199), town animals (201), lights (210) and treasure
 * (216) are never cover; anything else at least
 * %LF_PROP_COVER_MIN_HEIGHT tall and %LF_PROP_COVER_MIN_WIDTH wide is.
 *
 * Returns: %TRUE when the flat blocks sight and missiles
 */
gboolean
lf_prop_cover_is_cover_flat(
	guint  archive,
	gfloat width,
	gfloat height
);

/**
 * lf_prop_cover_add_scene:
 * @self: an #LfPropCover
 * @scene: a built scene
 * @assets: the asset store (flat sizes)
 * @origin: (array fixed-size=3) (nullable): the scene's engine origin
 * @group: the group
 *
 * Adds a cylinder for every visible flat of @scene that is cover.
 * Flats whose size is unknown are skipped.
 *
 * Returns: the number added
 */
guint
lf_prop_cover_add_scene(
	LfPropCover  *self,
	LfScene      *scene,
	LfAssets     *assets,
	const gfloat *origin,
	guint         group
);

/**
 * lf_prop_cover_remove_group:
 * @self: an #LfPropCover
 * @group: a group
 *
 * Drops every cylinder of @group (an exterior pixel unloaded).
 */
void
lf_prop_cover_remove_group(
	LfPropCover *self,
	guint        group
);

/**
 * lf_prop_cover_clear:
 * @self: an #LfPropCover
 */
void
lf_prop_cover_clear(LfPropCover *self);

/**
 * lf_prop_cover_translate:
 * @self: an #LfPropCover
 * @offset: (array fixed-size=3): a floating origin shift
 */
void
lf_prop_cover_translate(
	LfPropCover  *self,
	const gfloat *offset
);

/**
 * lf_prop_cover_get_count:
 * @self: an #LfPropCover
 *
 * Returns: the number of cylinders
 */
guint
lf_prop_cover_get_count(LfPropCover *self);

/**
 * lf_prop_cover_raycast:
 * @self: an #LfPropCover
 * @origin: (array fixed-size=3): ray origin
 * @direction: (array fixed-size=3): unit direction
 * @max_distance: length of the ray
 * @out_distance: (out) (optional): distance to the first cylinder hit
 *
 * Returns: %TRUE when a cylinder blocks the ray before @max_distance
 */
gboolean
lf_prop_cover_raycast(
	LfPropCover  *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        max_distance,
	gfloat       *out_distance
);

/**
 * lf_prop_cover_sweep_missile:
 * @self: an #LfPropCover
 * @origin: (array fixed-size=3): the missile's position
 * @direction: (array fixed-size=3): unit direction of flight
 * @max_distance: this step's length
 * @out_distance: (out) (optional): distance to the cylinder met
 *
 * As lf_prop_cover_raycast() for one step of a missile: a step that ends
 * inside a cylinder has entered it and is stopped (one starting inside,
 * a missile loosed beside a trunk, still flies).
 *
 * Returns: %TRUE when a cylinder stops the step
 */
gboolean
lf_prop_cover_sweep_missile(
	LfPropCover  *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        max_distance,
	gfloat       *out_distance
);

/**
 * lf_prop_cover_blocks_missile:
 * @config: (nullable): the configuration (`ai.prop-cover`)
 * @collision: (nullable): the collision world
 * @origin: (array fixed-size=3): the missile's position
 * @direction: (array fixed-size=3): unit direction
 * @max_distance: this step's length
 * @out_distance: (out) (optional): distance of the block
 *
 * The question every arrow and spell missile asks each step
 * (lf_prop_cover_sweep_missile()); %FALSE with the option off.
 *
 * Returns: %TRUE when a prop stops the missile
 */
gboolean
lf_prop_cover_blocks_missile(
	LfConfig         *config,
	LfCollisionWorld *collision,
	const gfloat     *origin,
	const gfloat     *direction,
	gfloat            max_distance,
	gfloat           *out_distance
);

/**
 * lf_prop_cover_blocks:
 * @config: (nullable): the configuration (`ai.prop-cover`)
 * @collision: (nullable): the collision world
 * @origin: (array fixed-size=3): ray origin
 * @direction: (array fixed-size=3): unit direction
 * @max_distance: length
 * @out_distance: (out) (optional): distance of the block
 *
 * The question every sight ray and missile asks: %FALSE when the option
 * is off or there is no index.
 *
 * Returns: %TRUE when a prop blocks the ray
 */
gboolean
lf_prop_cover_blocks(
	LfConfig         *config,
	LfCollisionWorld *collision,
	const gfloat     *origin,
	const gfloat     *direction,
	gfloat            max_distance,
	gfloat           *out_distance
);

G_END_DECLS

#endif /* LF_PROP_COVER_H */

/*
 * lf-water.c - dungeon water: per block water planes the player swims in
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Movement lane.  Ports Daggerfall Unity's water level handling
 * (DaggerfallBillboard's start marker summary, DaggerfallDungeon's
 * per block water, RDBLayout.AddWater, PlayerEnterExit's swimming and
 * submerged tests, UnderwaterFog; Copyright (c) Daggerfall Workshop,
 * MIT License, see docs/licenses.org).
 *
 * Classic water is not geometry: a block's start marker stores a level
 * and everything in the block below it is water.  The regions here are
 * therefore rectangles in X/Z with a surface height; nothing collides
 * with them.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* DaggerfallBillboard: TEXTURE.199 record 10 is the start marker */
#define EDITOR_ARCHIVE       (199)
#define EDITOR_START_MARKER  (10)
/* water level = -8 * sound index classic units */
#define LEVEL_PER_SOUND      (-8)

/* UnderwaterFog: the band the adjusted camera height is compared to */
#define FOG_EYE_OFFSET       (0.30f)    /* 50 classic units - 0.95 */
#define FOG_ENTRY_OFFSET     (0.38f)
#define FOG_BAND             (0.02f)

typedef struct {
	gfloat x0;
	gfloat z0;
	gfloat x1;
	gfloat z1;
	gfloat surface;
	gint   level;
} Region;

struct _LfWater {
	GObject  parent_instance;

	GArray  *regions;    /* Region */
};

G_DEFINE_FINAL_TYPE(LfWater, lf_water, G_TYPE_OBJECT)

static void
lf_water_finalize(GObject *object)
{
	LfWater *self;

	self = LF_WATER(object);
	g_array_unref(self->regions);

	G_OBJECT_CLASS(lf_water_parent_class)->finalize(object);
}

static void
lf_water_class_init(LfWaterClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_water_finalize;
}

static void
lf_water_init(LfWater *self)
{
	self->regions = g_array_new(FALSE, FALSE, sizeof(Region));
}

LfWater *
lf_water_new(void)
{
	return (LfWater *)g_object_new(LF_TYPE_WATER, NULL);
}

/*
 * lf_water_rdb_block_level:
 * Walks the block's objects for the start marker flat.  Daggerfall
 * Unity reads the level from the first start marker of the block;
 * blocks without one (or with sound index 0) have no water.
 */
gint
lf_water_rdb_block_level(LfRdbBlock *block)
{
	guint root;

	g_return_val_if_fail(block != NULL, LF_WATER_LEVEL_NONE);

	for (root = 0; root < lf_rdb_block_get_root_count(block); root++) {
		const LfRdbObject *objects;
		guint n;
		guint i;

		objects = lf_rdb_block_get_objects(block, root, &n);
		for (i = 0; i < n; i++) {
			const LfRdbFlatResource *flat;

			if (objects[i].type != LF_RDB_RESOURCE_TYPE_FLAT)
				continue;
			flat = &objects[i].resources.flat_resource;
			if (flat->texture_archive != EDITOR_ARCHIVE ||
			    flat->texture_record != EDITOR_START_MARKER)
				continue;
			if (flat->sound_index == 0)
				return LF_WATER_LEVEL_NONE;
			return LEVEL_PER_SOUND * (gint)flat->sound_index;
		}
	}
	return LF_WATER_LEVEL_NONE;
}

gfloat
lf_water_level_to_engine(gint level)
{
	return -(gfloat)level * LF_WORLD_SCALE;
}

/*
 * lf_water_new_for_dungeon:
 * DaggerfallDungeon.LayoutDungeon: every block reads its own start
 * marker's level (FindMarkers) and RDBLayout.AddWater puts a plane over
 * the whole block.  The block squares match lf_dungeon_builder_build().
 */
LfWater *
lf_water_new_for_dungeon(
	LfBlocksFile  *blocks,
	LfLocation    *location,
	GError       **error
){
	g_autoptr(LfWater) self = NULL;
	const LfDungeonBlock *list;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), NULL);
	g_return_val_if_fail(location != NULL, NULL);

	list = lf_location_get_dungeon_blocks(location, &n);
	if (n == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s has no dungeon", lf_location_get_name(location));
		return NULL;
	}

	self = lf_water_new();
	for (i = 0; i < n; i++) {
		g_autoptr(LfRdbBlock) block = NULL;
		guint index;
		gint level;
		gfloat x0;
		gfloat z0;

		if (list[i].block_name == NULL ||
		    !lf_blocks_file_find_block(blocks, list[i].block_name, &index)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "%s: dungeon block %s not found in BLOCKS.BSA",
			            lf_location_get_name(location),
			            list[i].block_name != NULL ? list[i].block_name : "?");
			return NULL;
		}
		block = lf_blocks_file_get_rdb(blocks, index, error);
		if (block == NULL)
			return NULL;

		level = lf_water_rdb_block_level(block);
		if (level == LF_WATER_LEVEL_NONE)
			continue;
		x0 = (gfloat)list[i].x * LF_RDB_SIDE;
		z0 = -(gfloat)(list[i].z + 1) * LF_RDB_SIDE;
		lf_water_add_region(self, x0, z0, x0 + LF_RDB_SIDE, z0 + LF_RDB_SIDE,
		                    lf_water_level_to_engine(level), level);
	}
	return (LfWater *)g_steal_pointer(&self);
}

void
lf_water_add_region(
	LfWater *self,
	gfloat   x0,
	gfloat   z0,
	gfloat   x1,
	gfloat   z1,
	gfloat   surface_y,
	gint     level
){
	Region region;

	g_return_if_fail(LF_IS_WATER(self));

	if (!isfinite(x0) || !isfinite(z0) || !isfinite(x1) || !isfinite(z1) ||
	    !isfinite(surface_y) || x1 <= x0 || z1 <= z0)
		return;
	region.x0 = x0;
	region.z0 = z0;
	region.x1 = x1;
	region.z1 = z1;
	region.surface = surface_y;
	region.level = level;
	g_array_append_val(self->regions, region);
}

void
lf_water_clear(LfWater *self)
{
	g_return_if_fail(LF_IS_WATER(self));

	g_array_set_size(self->regions, 0);
}

guint
lf_water_remove_level(
	LfWater *self,
	gint     level
){
	guint removed;
	guint i;

	g_return_val_if_fail(LF_IS_WATER(self), 0);

	removed = 0;
	for (i = self->regions->len; i > 0; i--) {
		if (g_array_index(self->regions, Region, i - 1).level == level) {
			g_array_remove_index(self->regions, i - 1);
			removed++;
		}
	}
	return removed;
}

guint
lf_water_count_level(
	LfWater *self,
	gint     level
){
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_WATER(self), 0);

	n = 0;
	for (i = 0; i < self->regions->len; i++)
		if (g_array_index(self->regions, Region, i).level == level)
			n++;
	return n;
}

guint
lf_water_get_region_count(LfWater *self)
{
	g_return_val_if_fail(LF_IS_WATER(self), 0);

	return self->regions->len;
}

gboolean
lf_water_get_region(
	LfWater *self,
	guint    index,
	gfloat  *bounds,
	gfloat  *surface_y,
	gint    *level
){
	const Region *region;

	g_return_val_if_fail(LF_IS_WATER(self), FALSE);

	if (index >= self->regions->len)
		return FALSE;
	region = &g_array_index(self->regions, Region, index);
	if (bounds != NULL) {
		bounds[0] = region->x0;
		bounds[1] = region->z0;
		bounds[2] = region->x1;
		bounds[3] = region->z1;
	}
	if (surface_y != NULL)
		*surface_y = region->surface;
	if (level != NULL)
		*level = region->level;
	return TRUE;
}

/* the highest surface over (x, z); regions are few (one per block) */
gboolean
lf_water_get_surface(
	LfWater      *self,
	const gfloat *position,
	gfloat       *surface_y
){
	gboolean found;
	gfloat best;
	guint i;

	g_return_val_if_fail(LF_IS_WATER(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	found = FALSE;
	best = 0.0f;
	if (!isfinite(position[0]) || !isfinite(position[2]))
		return FALSE;
	for (i = 0; i < self->regions->len; i++) {
		const Region *region;

		region = &g_array_index(self->regions, Region, i);
		if (position[0] < region->x0 || position[0] > region->x1 ||
		    position[2] < region->z0 || position[2] > region->z1)
			continue;
		if (!found || region->surface > best)
			best = region->surface;
		found = TRUE;
	}
	if (found && surface_y != NULL)
		*surface_y = best;
	return found;
}

/* PlayerEnterExit / PlayerFootsteps, on the capsule centre */
LfWaterDepth
lf_water_get_depth_at(
	LfWater      *self,
	const gfloat *feet,
	gfloat        height
){
	gfloat surface;

	g_return_val_if_fail(LF_IS_WATER(self), LF_WATER_DEPTH_NONE);
	g_return_val_if_fail(feet != NULL, LF_WATER_DEPTH_NONE);

	if (!lf_water_get_surface(self, feet, &surface))
		return LF_WATER_DEPTH_NONE;
	return lf_water_classify_depth(feet[1], height, surface);
}

LfWaterDepth
lf_water_classify_depth(
	gfloat feet_y,
	gfloat height,
	gfloat surface_y
){
	gfloat surface;
	gfloat centre;

	if (!isfinite(feet_y) || !isfinite(height) || !isfinite(surface_y))
		return LF_WATER_DEPTH_NONE;
	surface = surface_y;
	centre = feet_y + 0.5f * height;
	if (centre + LF_WATER_SUBMERGED_OFFSET < surface)
		return LF_WATER_DEPTH_SUBMERGED;
	if (centre + LF_WATER_SWIM_OFFSET < surface)
		return LF_WATER_DEPTH_SWIMMING;
	if (centre - LF_WATER_SHALLOW_OFFSET < surface)
		return LF_WATER_DEPTH_SHALLOW;
	return LF_WATER_DEPTH_NONE;
}

/* UnderwaterFog.UpdateFog's fogT */
gfloat
lf_water_get_fog_factor(
	LfWater      *self,
	const gfloat *eye
){
	gfloat surface;
	gfloat entry;
	gfloat exit_level;
	gfloat adjusted;

	g_return_val_if_fail(LF_IS_WATER(self), 0.0f);
	g_return_val_if_fail(eye != NULL, 0.0f);

	if (!isfinite(eye[1]) || !lf_water_get_surface(self, eye, &surface))
		return 0.0f;
	entry = surface + FOG_ENTRY_OFFSET;
	exit_level = entry - FOG_BAND;
	adjusted = eye[1] + FOG_EYE_OFFSET;
	if (adjusted >= entry)
		return 0.0f;
	if (adjusted <= exit_level)
		return 1.0f;
	return CLAMP(1.0f - (adjusted - exit_level) / FOG_BAND, 0.0f, 1.0f);
}

void
lf_water_translate(
	LfWater      *self,
	const gfloat *offset
){
	guint i;

	g_return_if_fail(LF_IS_WATER(self));
	g_return_if_fail(offset != NULL);

	if (!isfinite(offset[0]) || !isfinite(offset[1]) || !isfinite(offset[2]))
		return;
	for (i = 0; i < self->regions->len; i++) {
		Region *region;

		region = &g_array_index(self->regions, Region, i);
		region->x0 += offset[0];
		region->x1 += offset[0];
		region->z0 += offset[2];
		region->z1 += offset[2];
		region->surface += offset[1];
	}
}

/*
 * lf-city-navigation.c - the walkable grid of a town for mobile townsfolk
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.3 (m6-npcs).  Ports Daggerfall Unity's CityNavigation (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop): FormatNavigation and
 * SetRMBData (one cell per automap pixel, walkable where the automap is
 * empty, weighted by the ground tile under it), the occupied flag,
 * GetRandomSpawnPosition, and the conversions between cells and scene
 * positions (WorldToNavGridPosition, NavGridToWorldPosition,
 * WorldToScenePosition with refineY).  Positions are librefall engine
 * space: the grid's origin is the town's south-west corner (block 0, 0),
 * row 0 is the northern edge (engine -Z) as in Daggerfall Unity, and the
 * origin follows the floating origin.  See docs/entity/npcs.org.
 */

#include "librefall.h"
#include "entity/lf-npc-private.h"

#include <math.h>
#include <string.h>

/* the grid byte: weight in the high nibble, flags in the low one */
#define WEIGHT_SHIFT    (4)
#define FLAG_OCCUPIED   (0x01u)

/* GetRandomSpawnPosition gives up after this many tries */
#define SPAWN_ATTEMPTS  (24)

/* lf_city_navigation_keep_inside_walls(): a town is walled when less
 * than this percentage of its central walkable cells reach the edge */
#define LF_CITY_NAVIGATION_WALLED_SHARE (10u)

/* CityNavigation.FormatNavigation clamps towns to 8 x 8 blocks */
#define MAX_BLOCKS      (8)

/* CityNavigation.TileTypes (ground texture records) */
enum {
	TILE_WATER = 0,
	TILE_DIRT = 1,
	TILE_GRASS = 2,
	TILE_STONE = 3,
	TILE_WATER_DIRT_1 = 5,
	TILE_WATER_DIRT_2 = 6,
	TILE_WATER_GRASS_1 = 20,
	TILE_WATER_GRASS_2 = 21,
	TILE_WATER_STONE_1 = 30,
	TILE_WATER_STONE_2 = 31,
	TILE_ROAD = 46,
	TILE_ROAD_CORNER_DIRT = 47,
	TILE_ROAD_CORNER_GRASS = 55
};

struct _LfCityNavigation {
	GObject       parent_instance;

	guint         block_width;
	guint         block_height;
	guint         width;          /* cells, west to east */
	guint         height;         /* cells, north to south */
	guint8       *grid;           /* width * height, row-major from the north */
	gfloat        origin[3];      /* engine position of the south-west corner */
	LfGroundFunc  ground;
	gpointer      ground_data;
};

G_DEFINE_FINAL_TYPE(LfCityNavigation, lf_city_navigation, G_TYPE_OBJECT)

static void
lf_city_navigation_finalize(GObject *object)
{
	LfCityNavigation *self;

	self = LF_CITY_NAVIGATION(object);
	g_free(self->grid);
	G_OBJECT_CLASS(lf_city_navigation_parent_class)->finalize(object);
}

static void
lf_city_navigation_class_init(LfCityNavigationClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_city_navigation_finalize;
}

static void
lf_city_navigation_init(LfCityNavigation *self)
{
	(void)self;
}

/*
 * tile_weight:
 * CityNavigation.GetTileWeight: water never, stone 4, dirt 6, grass 12,
 * roads 15, anything else 7.
 */
static guint8
tile_weight(gint record)
{
	switch (record) {
	case TILE_WATER:
	case TILE_WATER_DIRT_1:
	case TILE_WATER_DIRT_2:
	case TILE_WATER_GRASS_1:
	case TILE_WATER_GRASS_2:
	case TILE_WATER_STONE_1:
	case TILE_WATER_STONE_2:
		return 0;
	case TILE_STONE:
		return 4;
	case TILE_DIRT:
		return 6;
	case TILE_GRASS:
		return 12;
	case TILE_ROAD:
	case TILE_ROAD_CORNER_DIRT:
	case TILE_ROAD_CORNER_GRASS:
		return 15;
	default:
		return 7;
	}
}

/*
 * lf_npc_load_rmb:
 * The RMB block of a town's grid cell, resolved as the location builder
 * does (BlocksFile.CheckName, then the BSA record).
 */
LfRmbBlock *
lf_npc_load_rmb(
	LfBlocksFile  *blocks,
	LfLocation    *location,
	guint          x,
	guint          y,
	GError       **error
){
	const gchar *raw;
	const gchar *name;
	guint index;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), NULL);
	g_return_val_if_fail(location != NULL, NULL);

	raw = lf_location_get_block_name(location, x, y);
	name = raw != NULL ? lf_blocks_file_check_name(blocks, raw) : NULL;
	if (name == NULL || !lf_blocks_file_find_block(blocks, name, &index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: block %s at (%u, %u) not found in BLOCKS.BSA",
		            lf_location_get_name(location), raw != NULL ? raw : "?", x, y);
		return NULL;
	}
	return lf_blocks_file_get_rmb(blocks, index, error);
}

/*
 * set_rmb_data:
 * CityNavigation.SetRMBData: every empty automap pixel of the block is
 * walkable with the weight of the 4 x 4-pixel ground tile under it.
 * Blocks are laid out from the south, the grid from the north, so block
 * row @by lands on grid rows (height - 1 - by) * 64 ...
 */
static gboolean
set_rmb_data(
	LfCityNavigation  *self,
	LfRmbBlock        *block,
	guint              bx,
	guint              by,
	GError           **error
){
	const guint8 *automap;
	const LfRmbGroundTile *tiles;
	guint n_automap;
	guint n_tiles;
	guint x;
	guint y;

	automap = lf_rmb_block_get_automap(block, &n_automap);
	tiles = lf_rmb_block_get_ground_tiles(block, &n_tiles);
	if (automap == NULL || tiles == NULL ||
	    n_automap < (guint)(LF_CITY_NAVIGATION_TILES_PER_BLOCK * LF_CITY_NAVIGATION_TILES_PER_BLOCK) ||
	    n_tiles < (guint)(LF_RMB_TILES_PER_BLOCK * LF_RMB_TILES_PER_BLOCK)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "city navigation: block %s has no automap or ground data",
		            lf_rmb_block_get_name(block) != NULL ? lf_rmb_block_get_name(block) : "?");
		return FALSE;
	}

	for (y = 0; y < LF_CITY_NAVIGATION_TILES_PER_BLOCK; y++) {
		for (x = 0; x < LF_CITY_NAVIGATION_TILES_PER_BLOCK; x++) {
			guint xpos;
			guint ypos;
			gint record;

			/* the inverse of the automap: anything drawn on it blocks */
			if (automap[y * LF_CITY_NAVIGATION_TILES_PER_BLOCK + x] != 0)
				continue;

			record = tiles[(y / 4) * LF_RMB_TILES_PER_BLOCK + x / 4].texture_record;
			xpos = bx * LF_CITY_NAVIGATION_TILES_PER_BLOCK + x;
			ypos = (self->block_height - 1 - by) * LF_CITY_NAVIGATION_TILES_PER_BLOCK + y;
			self->grid[ypos * self->width + xpos] = (guint8)(tile_weight(record) << WEIGHT_SHIFT);
		}
	}
	return TRUE;
}

/*
 * lf_city_navigation_keep_inside_walls:
 * Flood fill (an explicit stack, no recursion) from every walkable edge
 * cell marks the outside; the central half of the grid then tells a
 * walled town (its middle is unreachable from the edge) from an open
 * one.  Only a walled town loses its outside cells.
 */
guint
lf_city_navigation_keep_inside_walls(
	guint8 *grid,
	guint   width,
	guint   height
){
	g_autofree guint8 *outside = NULL;
	g_autoptr(GArray) stack = NULL;
	guint central;
	guint central_outside;
	guint blocked;
	guint x;
	guint y;
	guint i;

	g_return_val_if_fail(grid != NULL, 0);
	if (width < 4 || height < 4)
		return 0;

	/* --- seed the fill with the walkable cells of the edge --- */
	outside = (guint8 *)g_malloc0((gsize)width * height);
	stack = g_array_new(FALSE, FALSE, sizeof(guint));
	for (y = 0; y < height; y++) {
		for (x = 0; x < width; x++) {
			if (x != 0 && y != 0 && x != width - 1 && y != height - 1)
				continue;
			i = y * width + x;
			if ((grid[i] >> WEIGHT_SHIFT) == 0 || outside[i])
				continue;
			outside[i] = 1;
			g_array_append_val(stack, i);
		}
	}

	/* --- flood the walkable cells joined to the edge --- */
	while (stack->len > 0) {
		guint cell;
		guint cx;
		guint cy;
		guint next[4];
		guint n;
		guint k;

		cell = g_array_index(stack, guint, stack->len - 1);
		g_array_set_size(stack, stack->len - 1);
		cx = cell % width;
		cy = cell / width;
		n = 0;
		if (cx > 0)
			next[n++] = cell - 1;
		if (cx + 1 < width)
			next[n++] = cell + 1;
		if (cy > 0)
			next[n++] = cell - width;
		if (cy + 1 < height)
			next[n++] = cell + width;
		for (k = 0; k < n; k++) {
			if (outside[next[k]] || (grid[next[k]] >> WEIGHT_SHIFT) == 0)
				continue;
			outside[next[k]] = 1;
			g_array_append_val(stack, next[k]);
		}
	}

	/* --- walled when the middle of the town is cut off from the edge --- */
	central = 0;
	central_outside = 0;
	for (y = height / 4; y < height - height / 4; y++) {
		for (x = width / 4; x < width - width / 4; x++) {
			i = y * width + x;
			if ((grid[i] >> WEIGHT_SHIFT) == 0)
				continue;
			central++;
			if (outside[i])
				central_outside++;
		}
	}
	if (central == 0 || central_outside * 100u >= central * LF_CITY_NAVIGATION_WALLED_SHARE)
		return 0;

	/* --- a walled town: the land outside its walls is nobody's street --- */
	blocked = 0;
	for (i = 0; i < width * height; i++) {
		if (!outside[i])
			continue;
		grid[i] = 0;
		blocked++;
	}
	return blocked;
}

LfCityNavigation *
lf_city_navigation_new(
	LfLocation    *location,
	LfBlocksFile  *blocks,
	const gfloat  *origin,
	GError       **error
){
	g_autoptr(LfCityNavigation) self = NULL;
	guint location_width;
	guint location_height;
	guint bx;
	guint by;

	g_return_val_if_fail(location != NULL, NULL);
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), NULL);
	g_return_val_if_fail(origin != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	location_width = lf_location_get_width(location);
	location_height = lf_location_get_height(location);
	if (location_width == 0 || location_height == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "city navigation: %s has no RMB blocks", lf_location_get_name(location));
		return NULL;
	}

	/* --- FormatNavigation: at most 8 x 8 blocks of 64 x 64 cells --- */
	self = (LfCityNavigation *)g_object_new(LF_TYPE_CITY_NAVIGATION, NULL);
	self->block_width = CLAMP(location_width, 1u, (guint)MAX_BLOCKS);
	self->block_height = CLAMP(location_height, 1u, (guint)MAX_BLOCKS);
	self->width = self->block_width * LF_CITY_NAVIGATION_TILES_PER_BLOCK;
	self->height = self->block_height * LF_CITY_NAVIGATION_TILES_PER_BLOCK;
	self->grid = (guint8 *)g_malloc0((gsize)self->width * self->height);
	memcpy(self->origin, origin, sizeof(self->origin));

	/* --- SetRMBData for every block --- */
	for (by = 0; by < self->block_height; by++) {
		for (bx = 0; bx < self->block_width; bx++) {
			g_autoptr(LfRmbBlock) block = NULL;

			block = lf_npc_load_rmb(blocks, location, bx, by, error);
			if (block == NULL)
				return NULL;
			if (!set_rmb_data(self, block, bx, by, error))
				return NULL;
		}
	}

	/* --- walled towns keep their people inside the walls --- */
	lf_city_navigation_keep_inside_walls(self->grid, self->width, self->height);
	return (LfCityNavigation *)g_steal_pointer(&self);
}

void
lf_city_navigation_get_size(
	LfCityNavigation *self,
	guint            *width,
	guint            *height
){
	g_return_if_fail(LF_IS_CITY_NAVIGATION(self));

	if (width != NULL)
		*width = self->width;
	if (height != NULL)
		*height = self->height;
}

/* the grid byte of a cell, NULL outside */
static guint8 *
cell_at(
	LfCityNavigation *self,
	gint              x,
	gint              y
){
	if (x < 0 || y < 0 || (guint)x >= self->width || (guint)y >= self->height)
		return NULL;
	return &self->grid[(guint)y * self->width + (guint)x];
}

guint
lf_city_navigation_get_weight(
	LfCityNavigation *self,
	gint              x,
	gint              y
){
	guint8 *cell;

	g_return_val_if_fail(LF_IS_CITY_NAVIGATION(self), 0);

	cell = cell_at(self, x, y);
	return cell != NULL ? (guint)(*cell >> WEIGHT_SHIFT) : 0;
}

/*
 * lf_city_navigation_world_to_cell:
 * Columns grow east from the origin; rows grow south from the town's
 * northern edge (origin Z minus the grid's depth).
 */
gboolean
lf_city_navigation_world_to_cell(
	LfCityNavigation *self,
	const gfloat     *position,
	gint             *x,
	gint             *y
){
	gfloat north;
	gfloat fx;
	gfloat fy;

	g_return_val_if_fail(LF_IS_CITY_NAVIGATION(self), FALSE);
	g_return_val_if_fail(position != NULL && x != NULL && y != NULL, FALSE);

	north = self->origin[2] - (gfloat)self->height * LF_CITY_NAVIGATION_TILE_SIDE;
	fx = floorf((position[0] - self->origin[0]) / LF_CITY_NAVIGATION_TILE_SIDE);
	fy = floorf((position[2] - north) / LF_CITY_NAVIGATION_TILE_SIDE);
	*x = (gint)fx;
	*y = (gint)fy;
	return fx >= 0.0f && fy >= 0.0f && fx < (gfloat)self->width && fy < (gfloat)self->height;
}

/*
 * lf_city_navigation_cell_to_world:
 * The cell's centre (Daggerfall Unity moves mobiles half a tile into
 * the cell as well), on the ground when a ground function was given.
 */
void
lf_city_navigation_cell_to_world(
	LfCityNavigation *self,
	gint              x,
	gint              y,
	gfloat           *out
){
	gfloat height;

	g_return_if_fail(LF_IS_CITY_NAVIGATION(self));
	g_return_if_fail(out != NULL);

	out[0] = self->origin[0] + ((gfloat)x + 0.5f) * LF_CITY_NAVIGATION_TILE_SIDE;
	out[2] = self->origin[2] - (gfloat)self->height * LF_CITY_NAVIGATION_TILE_SIDE +
	         ((gfloat)y + 0.5f) * LF_CITY_NAVIGATION_TILE_SIDE;
	out[1] = self->origin[1];
	if (self->ground != NULL && self->ground(out[0], out[2], &height, self->ground_data))
		out[1] = height;
}

/*
 * lf_city_navigation_find_spawn_cell:
 * GetRandomSpawnPosition: random cells around @near (here an annulus in
 * metres) until one is walkable and free; gives up after a few tries so
 * a crowded or watery spot never stalls the population.
 */
gboolean
lf_city_navigation_find_spawn_cell(
	LfCityNavigation *self,
	LfRandom         *random,
	const gfloat     *near,
	gfloat            min_distance,
	gfloat            max_distance,
	gint             *x,
	gint             *y
){
	guint attempt;

	g_return_val_if_fail(LF_IS_CITY_NAVIGATION(self), FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);
	g_return_val_if_fail(near != NULL && x != NULL && y != NULL, FALSE);

	if (max_distance < min_distance)
		max_distance = min_distance;
	for (attempt = 0; attempt < SPAWN_ATTEMPTS; attempt++) {
		gfloat angle;
		gfloat distance;
		gfloat probe[3];
		gint cx;
		gint cy;

		angle = lf_random_float_range(random, 0.0f, 2.0f * (gfloat)G_PI);
		distance = lf_random_float_range(random, min_distance, max_distance);
		probe[0] = near[0] + sinf(angle) * distance;
		probe[1] = near[1];
		probe[2] = near[2] + cosf(angle) * distance;
		if (!lf_city_navigation_world_to_cell(self, probe, &cx, &cy))
			continue;
		if (lf_city_navigation_get_weight(self, cx, cy) == 0 ||
		    lf_city_navigation_is_occupied(self, cx, cy))
			continue;
		*x = cx;
		*y = cy;
		return TRUE;
	}
	return FALSE;
}

void
lf_city_navigation_translate(
	LfCityNavigation *self,
	const gfloat     *offset
){
	g_return_if_fail(LF_IS_CITY_NAVIGATION(self));
	g_return_if_fail(offset != NULL);

	self->origin[0] += offset[0];
	self->origin[1] += offset[1];
	self->origin[2] += offset[2];
}

/* --- private (lf-npc-private.h) --- */

void
lf_city_navigation_set_occupied(
	LfCityNavigation *self,
	gint              x,
	gint              y,
	gboolean          occupied
){
	guint8 *cell;

	g_return_if_fail(LF_IS_CITY_NAVIGATION(self));

	cell = cell_at(self, x, y);
	if (cell == NULL)
		return;
	if (occupied)
		*cell = (guint8)(*cell | FLAG_OCCUPIED);
	else
		*cell = (guint8)(*cell & (guint8)~FLAG_OCCUPIED);
}

gboolean
lf_city_navigation_is_occupied(
	LfCityNavigation *self,
	gint              x,
	gint              y
){
	guint8 *cell;

	g_return_val_if_fail(LF_IS_CITY_NAVIGATION(self), FALSE);

	cell = cell_at(self, x, y);
	return cell != NULL && (*cell & FLAG_OCCUPIED) != 0;
}

void
lf_city_navigation_set_ground_func(
	LfCityNavigation *self,
	LfGroundFunc      func,
	gpointer          user_data
){
	g_return_if_fail(LF_IS_CITY_NAVIGATION(self));

	self->ground = func;
	self->ground_data = user_data;
}

void
lf_city_navigation_get_origin(
	LfCityNavigation *self,
	gfloat           *out
){
	g_return_if_fail(LF_IS_CITY_NAVIGATION(self));
	g_return_if_fail(out != NULL);

	memcpy(out, self->origin, sizeof(self->origin));
}

guint
lf_city_navigation_get_block_count(LfCityNavigation *self)
{
	g_return_val_if_fail(LF_IS_CITY_NAVIGATION(self), 0);

	return self->block_width * self->block_height;
}

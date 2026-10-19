/*
 * lf-seabed.c - deep water: the seabed, the coastline and the sea regions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.1 (docs/sea/seabed.org).  Our own: Daggerfall has no
 * seabed.  The depth is the relief DefaultTerrainSampler's ocean clamp
 * hides, deepened by LF_SEABED_DEPTH_GAIN, so the coast's slope carries
 * on under the water and the same WOODS.WLD always gives the same
 * seabed.  Raw grids are cached per map pixel behind a lock (terrain
 * workers lower the sea through lf_seabed_lower_terrain(), which reads
 * nothing but its arguments).
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

#define HDIM          (LF_TERRAIN_HEIGHTMAP_DIM)
#define TDIM          (LF_TERRAIN_TILEMAP_DIM)
#define N_HEIGHTS     (HDIM * HDIM)
#define OCEAN_CLIMATE (223)
/* raw grids kept; the oldest goes past this */
#define CACHE_SIZE    (32)
/* metres between two height cells */
#define CELL_METRES   ((gdouble)LF_TERRAIN_SIZE / (gdouble)(HDIM - 1))
/* the stone tile of the seabed */
#define STONE_RECORD  (3u)

G_DEFINE_ENUM_TYPE(LfSeaRegion, lf_sea_region,
	G_DEFINE_ENUM_VALUE(LF_SEA_REGION_LAND, "land"),
	G_DEFINE_ENUM_VALUE(LF_SEA_REGION_SHORE, "shore"),
	G_DEFINE_ENUM_VALUE(LF_SEA_REGION_SHALLOWS, "shallows"),
	G_DEFINE_ENUM_VALUE(LF_SEA_REGION_DEEP, "deep"),
	G_DEFINE_ENUM_VALUE(LF_SEA_REGION_ABYSS, "abyss"))

G_DEFINE_ENUM_TYPE(LfCoastKind, lf_coast_kind,
	G_DEFINE_ENUM_VALUE(LF_COAST_INLAND, "inland"),
	G_DEFINE_ENUM_VALUE(LF_COAST_SHORE, "shore"),
	G_DEFINE_ENUM_VALUE(LF_COAST_COASTAL_SEA, "coastal-sea"),
	G_DEFINE_ENUM_VALUE(LF_COAST_OPEN_SEA, "open-sea"))

G_DEFINE_ENUM_TYPE(LfSeabedPropKind, lf_seabed_prop_kind,
	G_DEFINE_ENUM_VALUE(LF_SEABED_PROP_ROCK, "rock"),
	G_DEFINE_ENUM_VALUE(LF_SEABED_PROP_KELP, "kelp"))

G_DEFINE_BOXED_TYPE(LfSeabedProp, lf_seabed_prop, lf_seabed_prop_copy, lf_seabed_prop_free)

LfSeabedProp *
lf_seabed_prop_copy(const LfSeabedProp *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return (LfSeabedProp *)g_memdup2(self, sizeof(LfSeabedProp));
}

void
lf_seabed_prop_free(LfSeabedProp *self)
{
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfShorePoint, lf_shore_point, lf_shore_point_copy, lf_shore_point_free)

LfShorePoint *
lf_shore_point_copy(const LfShorePoint *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return (LfShorePoint *)g_memdup2(self, sizeof(LfShorePoint));
}

void
lf_shore_point_free(LfShorePoint *self)
{
	g_free(self);
}

typedef struct {
	gint    key;
	gfloat *raw;    /* N_HEIGHTS, owned */
} CacheEntry;

struct _LfSeabed {
	GObject      parent_instance;
	LfWoodsFile *woods;
	LfMapsFile  *maps;
	gfloat       terrain_scale;
	GMutex       lock;
	CacheEntry   cache[CACHE_SIZE];
	guint        next;     /* the slot replaced next */
};

G_DEFINE_FINAL_TYPE(LfSeabed, lf_seabed, G_TYPE_OBJECT)

static void
lf_seabed_finalize(GObject *object)
{
	LfSeabed *self;
	guint i;

	self = LF_SEABED(object);
	for (i = 0; i < CACHE_SIZE; i++)
		g_free(self->cache[i].raw);
	g_clear_object(&self->woods);
	g_clear_object(&self->maps);
	g_mutex_clear(&self->lock);
	G_OBJECT_CLASS(lf_seabed_parent_class)->finalize(object);
}

static void
lf_seabed_class_init(LfSeabedClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_seabed_finalize;
}

static void
lf_seabed_init(LfSeabed *self)
{
	guint i;

	g_mutex_init(&self->lock);
	for (i = 0; i < CACHE_SIZE; i++)
		self->cache[i].key = -1;
}

LfSeabed *
lf_seabed_new(
	LfWoodsFile *woods,
	LfMapsFile  *maps,
	gfloat       terrain_scale
){
	LfSeabed *self;

	g_return_val_if_fail(LF_IS_WOODS_FILE(woods), NULL);
	g_return_val_if_fail(maps == NULL || LF_IS_MAPS_FILE(maps), NULL);

	self = (LfSeabed *)g_object_new(LF_TYPE_SEABED, NULL);
	self->woods = (LfWoodsFile *)g_object_ref(woods);
	self->maps = maps != NULL ? (LfMapsFile *)g_object_ref(maps) : NULL;
	self->terrain_scale = isfinite(terrain_scale) && terrain_scale > 0.0f ? terrain_scale : LF_TERRAIN_DEFAULT_SCALE;
	return self;
}

gfloat
lf_seabed_get_terrain_scale(LfSeabed *self)
{
	g_return_val_if_fail(LF_IS_SEABED(self), LF_TERRAIN_DEFAULT_SCALE);
	return self->terrain_scale;
}

gdouble
lf_seabed_get_sea_level(LfSeabed *self)
{
	g_return_val_if_fail(LF_IS_SEABED(self), 0.0);
	return (gdouble)LF_TERRAIN_OCEAN_ELEVATION * (gdouble)self->terrain_scale;
}

gdouble
lf_seabed_depth_from_raw(
	gfloat raw,
	gfloat terrain_scale
){
	gdouble depth;

	if (!isfinite(raw) || !isfinite(terrain_scale) || terrain_scale <= 0.0f)
		return 0.0;
	depth = ((gdouble)LF_TERRAIN_OCEAN_ELEVATION - (gdouble)raw) * LF_SEABED_DEPTH_GAIN * (gdouble)terrain_scale;
	return CLAMP(depth, 0.0, (gdouble)LF_TERRAIN_OCEAN_ELEVATION * (gdouble)terrain_scale * 0.95);
}

/* --- the raw grids --- */

static gboolean
pixel_on_map(
	gint x,
	gint y
){
	return x >= 0 && x < LF_MAP_PIXEL_WIDTH && y >= 0 && y < LF_MAP_PIXEL_HEIGHT;
}

/*
 * copy_raw:
 * Copies the pixel's raw grid into @out (N_HEIGHTS floats), generating
 * and caching it when missing.  The lock is held only around the cache.
 */
static void
copy_raw(
	LfSeabed *self,
	gint      x,
	gint      y,
	gfloat   *out
){
	gfloat *made;
	gint key;
	guint i;

	key = y * LF_MAP_PIXEL_WIDTH + x;
	g_mutex_lock(&self->lock);
	for (i = 0; i < CACHE_SIZE; i++) {
		if (self->cache[i].key == key) {
			memcpy(out, self->cache[i].raw, sizeof(gfloat) * N_HEIGHTS);
			g_mutex_unlock(&self->lock);
			return;
		}
	}
	g_mutex_unlock(&self->lock);

	made = lf_terrain_generate_raw_heights(self->woods, x, y, NULL);
	memcpy(out, made, sizeof(gfloat) * N_HEIGHTS);

	g_mutex_lock(&self->lock);
	g_free(self->cache[self->next].raw);
	self->cache[self->next].key = key;
	self->cache[self->next].raw = made;
	self->next = (self->next + 1u) % CACHE_SIZE;
	g_mutex_unlock(&self->lock);
}

/* the cached grid of @key, or NULL (call with the lock held) */
static const gfloat *
cached_grid(
	LfSeabed *self,
	gint      key
){
	guint i;

	for (i = 0; i < CACHE_SIZE; i++) {
		if (self->cache[i].key == key)
			return self->cache[i].raw;
	}
	return NULL;
}

/* bilinear over a grid */
static gfloat
bilinear(
	const gfloat *raw,
	gdouble       u,
	gdouble       v
){
	gdouble gx;
	gdouble gy;
	gint x0;
	gint y0;
	gdouble fx;
	gdouble fy;
	gdouble h;

	gx = CLAMP(u, 0.0, 1.0) * (gdouble)(HDIM - 1);
	gy = CLAMP(v, 0.0, 1.0) * (gdouble)(HDIM - 1);
	x0 = MIN((gint)floor(gx), HDIM - 2);
	y0 = MIN((gint)floor(gy), HDIM - 2);
	fx = gx - (gdouble)x0;
	fy = gy - (gdouble)y0;
	h = ((gdouble)raw[y0 * HDIM + x0] * (1.0 - fx) + (gdouble)raw[y0 * HDIM + x0 + 1] * fx) * (1.0 - fy) +
	    ((gdouble)raw[(y0 + 1) * HDIM + x0] * (1.0 - fx) + (gdouble)raw[(y0 + 1) * HDIM + x0 + 1] * fx) * fy;
	return (gfloat)h;
}

/* the raw height at (u, v) of a pixel, bilinear, read under the lock */
static gfloat
raw_at(
	LfSeabed *self,
	gint      x,
	gint      y,
	gdouble   u,
	gdouble   v
){
	const gfloat *grid;
	gfloat h;

	g_mutex_lock(&self->lock);
	grid = cached_grid(self, y * LF_MAP_PIXEL_WIDTH + x);
	if (grid != NULL) {
		h = bilinear(grid, u, v);
		g_mutex_unlock(&self->lock);
		return h;
	}
	g_mutex_unlock(&self->lock);
	{
		g_autofree gfloat *raw = NULL;

		/* copy_raw() generates and caches it */
		raw = g_new(gfloat, N_HEIGHTS);
		copy_raw(self, x, y, raw);
		return bilinear(raw, u, v);
	}
}

/* world coordinates -> map pixel and its (u, v); FALSE off the map */
static gboolean
world_to_pixel(
	gdouble  world_x,
	gdouble  world_z,
	gint    *x,
	gint    *y,
	gdouble *u,
	gdouble *v
){
	gdouble cx;
	gdouble cz;

	if (!isfinite(world_x) || !isfinite(world_z))
		return FALSE;
	cx = world_x / (gdouble)LF_WORLD_MAP_TERRAIN_DIM;
	cz = world_z / (gdouble)LF_WORLD_MAP_TERRAIN_DIM;
	*x = (gint)floor(cx);
	*y = (LF_MAP_PIXEL_HEIGHT - 1) - (gint)floor(cz);
	*u = cx - floor(cx);
	*v = cz - floor(cz);
	return pixel_on_map(*x, *y);
}

gdouble
lf_seabed_get_depth_at_pixel(
	LfSeabed *self,
	gint      map_pixel_x,
	gint      map_pixel_y,
	gdouble   u,
	gdouble   v
){
	g_return_val_if_fail(LF_IS_SEABED(self), 0.0);

	if (!pixel_on_map(map_pixel_x, map_pixel_y) || !isfinite(u) || !isfinite(v))
		return 0.0;
	return lf_seabed_depth_from_raw(raw_at(self, map_pixel_x, map_pixel_y, u, v), self->terrain_scale);
}

gdouble
lf_seabed_get_depth(
	LfSeabed *self,
	gdouble   world_x,
	gdouble   world_z
){
	gint x;
	gint y;
	gdouble u;
	gdouble v;

	g_return_val_if_fail(LF_IS_SEABED(self), 0.0);

	if (!world_to_pixel(world_x, world_z, &x, &y, &u, &v))
		return 0.0;
	return lf_seabed_get_depth_at_pixel(self, x, y, u, v);
}

gdouble
lf_seabed_get_ground_height(
	LfSeabed *self,
	gdouble   world_x,
	gdouble   world_z
){
	gint x;
	gint y;
	gdouble u;
	gdouble v;
	gfloat raw;

	g_return_val_if_fail(LF_IS_SEABED(self), 0.0);

	if (!world_to_pixel(world_x, world_z, &x, &y, &u, &v))
		return lf_seabed_get_sea_level(self);
	raw = raw_at(self, x, y, u, v);
	if (raw >= LF_TERRAIN_OCEAN_ELEVATION)
		return (gdouble)MIN(raw, LF_TERRAIN_MAX_HEIGHT) * (gdouble)self->terrain_scale;
	return lf_seabed_get_sea_level(self) - lf_seabed_depth_from_raw(raw, self->terrain_scale);
}

LfSeaRegion
lf_seabed_region_for_depth(gdouble depth)
{
	if (!isfinite(depth) || depth <= 0.0)
		return LF_SEA_REGION_LAND;
	if (depth < LF_SEA_SHORE_DEPTH)
		return LF_SEA_REGION_SHORE;
	if (depth < LF_SEA_DEEP_DEPTH)
		return LF_SEA_REGION_SHALLOWS;
	if (depth < LF_SEA_ABYSS_DEPTH)
		return LF_SEA_REGION_DEEP;
	return LF_SEA_REGION_ABYSS;
}

LfSeaRegion
lf_seabed_get_region(
	LfSeabed *self,
	gdouble   world_x,
	gdouble   world_z
){
	g_return_val_if_fail(LF_IS_SEABED(self), LF_SEA_REGION_LAND);
	return lf_seabed_region_for_depth(lf_seabed_get_depth(self, world_x, world_z));
}

gboolean
lf_seabed_is_deep_water(
	LfSeabed *self,
	gdouble   world_x,
	gdouble   world_z
){
	return lf_seabed_get_region(self, world_x, world_z) >= LF_SEA_REGION_DEEP;
}

/* --- the coast --- */

/* the share of a pixel's heights under the sea level (every 8th cell) */
static gdouble
wet_share(
	LfSeabed *self,
	gint      x,
	gint      y
){
	g_autofree gfloat *raw = NULL;
	guint wet;
	guint all;
	gint i;
	gint j;

	raw = g_new(gfloat, N_HEIGHTS);
	copy_raw(self, x, y, raw);
	wet = 0;
	all = 0;
	for (j = 0; j < HDIM; j += 8) {
		for (i = 0; i < HDIM; i += 8) {
			all++;
			if (raw[j * HDIM + i] < LF_TERRAIN_OCEAN_ELEVATION)
				wet++;
		}
	}
	return all > 0 ? (gdouble)wet / (gdouble)all : 0.0;
}

gboolean
lf_seabed_is_sea_pixel(
	LfSeabed *self,
	gint      map_pixel_x,
	gint      map_pixel_y
){
	g_return_val_if_fail(LF_IS_SEABED(self), FALSE);

	if (!pixel_on_map(map_pixel_x, map_pixel_y))
		return TRUE;  /* past the map's edge is the open sea */
	if (self->maps != NULL)
		return lf_maps_file_get_climate_index(self->maps, map_pixel_x, map_pixel_y) == OCEAN_CLIMATE;
	return wet_share(self, map_pixel_x, map_pixel_y) > 0.5;
}

LfCoastKind
lf_seabed_classify_pixel(
	LfSeabed *self,
	gint      map_pixel_x,
	gint      map_pixel_y
){
	gboolean sea;
	gboolean other;
	gint dx;
	gint dy;

	g_return_val_if_fail(LF_IS_SEABED(self), LF_COAST_INLAND);

	sea = lf_seabed_is_sea_pixel(self, map_pixel_x, map_pixel_y);
	other = FALSE;
	for (dy = -1; dy <= 1 && !other; dy++) {
		for (dx = -1; dx <= 1 && !other; dx++) {
			if (dx == 0 && dy == 0)
				continue;
			if (lf_seabed_is_sea_pixel(self, map_pixel_x + dx, map_pixel_y + dy) != sea)
				other = TRUE;
		}
	}
	if (sea)
		return other ? LF_COAST_COASTAL_SEA : LF_COAST_OPEN_SEA;
	if (other)
		return LF_COAST_SHORE;
	/* a lake or an inlet inside the pixel: its own heights dip under */
	if (pixel_on_map(map_pixel_x, map_pixel_y) && wet_share(self, map_pixel_x, map_pixel_y) > 0.0)
		return LF_COAST_SHORE;
	return LF_COAST_INLAND;
}

GArray *
lf_seabed_find_shore(
	LfSeabed *self,
	gint      map_pixel_x,
	gint      map_pixel_y,
	guint     step
){
	static const gint dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
	g_autofree gfloat *raw = NULL;
	GArray *points;
	gint s;
	gint i;
	gint j;
	gint origin_x;
	gint origin_z;

	g_return_val_if_fail(LF_IS_SEABED(self), NULL);

	points = g_array_new(FALSE, FALSE, sizeof(LfShorePoint));
	if (!pixel_on_map(map_pixel_x, map_pixel_y))
		return points;
	s = (gint)CLAMP(step, 1u, 16u);
	raw = g_new(gfloat, N_HEIGHTS);
	copy_raw(self, map_pixel_x, map_pixel_y, raw);
	lf_map_coords_map_pixel_to_world_coord(map_pixel_x, map_pixel_y, &origin_x, &origin_z);

	for (j = 0; j < HDIM; j += s) {
		for (i = 0; i < HDIM; i += s) {
			gdouble sea_x;
			gdouble sea_y;
			gdouble rise;
			guint k;
			gboolean edge;

			if (raw[j * HDIM + i] < LF_TERRAIN_OCEAN_ELEVATION)
				continue;
			/* --- water on a side: the way to it --- */
			edge = FALSE;
			sea_x = 0.0;
			sea_y = 0.0;
			for (k = 0; k < 4; k++) {
				gint ni;
				gint nj;

				ni = i + dirs[k][0] * s;
				nj = j + dirs[k][1] * s;
				if (ni < 0 || nj < 0 || ni >= HDIM || nj >= HDIM)
					continue;
				if (raw[nj * HDIM + ni] < LF_TERRAIN_OCEAN_ELEVATION) {
					edge = TRUE;
					sea_x += (gdouble)dirs[k][0];
					sea_y += (gdouble)dirs[k][1];
				}
			}
			if (!edge)
				continue;
			/* --- the slope: the steepest rise to a neighbour --- */
			rise = 0.0;
			for (k = 0; k < 4; k++) {
				gint ni;
				gint nj;
				gdouble a;
				gdouble b;

				ni = CLAMP(i + dirs[k][0], 0, HDIM - 1);
				nj = CLAMP(j + dirs[k][1], 0, HDIM - 1);
				a = (gdouble)MAX(raw[j * HDIM + i], LF_TERRAIN_OCEAN_ELEVATION);
				b = (gdouble)MAX(raw[nj * HDIM + ni], LF_TERRAIN_OCEAN_ELEVATION);
				rise = MAX(rise, fabs(a - b) * (gdouble)self->terrain_scale / CELL_METRES);
			}
			{
				LfShorePoint point;

				point.world_x = (gdouble)origin_x + (gdouble)i / (gdouble)(HDIM - 1) * LF_WORLD_MAP_TERRAIN_DIM;
				point.world_z = (gdouble)origin_z + (gdouble)j / (gdouble)(HDIM - 1) * LF_WORLD_MAP_TERRAIN_DIM;
				/* the world's north is the engine's -Z: east (+x) is
				 * yaw 90, north (+y) yaw 180 */
				if (sea_x == 0.0 && sea_y == 0.0)
					sea_x = 1.0;
				point.toward_sea = fmod(atan2(sea_x, -sea_y) * 180.0 / G_PI + 360.0, 360.0);
				point.slope = rise;
				/* a beach: the ground stays in Daggerfall's beach band
				 * (its dirt tiles) for three cells inland */
				point.beach = TRUE;
				for (k = 1; k <= 3 && point.beach; k++) {
					gint li;
					gint lj;

					li = CLAMP(i - (gint)(sea_x * (gdouble)k), 0, HDIM - 1);
					lj = CLAMP(j - (gint)(sea_y * (gdouble)k), 0, HDIM - 1);
					if (raw[lj * HDIM + li] > LF_TERRAIN_BEACH_ELEVATION)
						point.beach = FALSE;
				}
				g_array_append_val(points, point);
			}
		}
	}
	return points;
}

/*
 * shape_shelf:
 * One sea cell (@i, @j) of a town's flattened rectangle @keep: flat at
 * the sea level within a cell of the rectangle's land (the quays and
 * the shallows the town was drawn for), then sloping down along a
 * smoothstep over %LF_SEABED_SHELF_CELLS cells to the cell's floor; a
 * cell farther from the land goes to its floor.  Land cells (the
 * clamp's, where Daggerfall's heights stand above the sea) are left.
 */
static void
shape_shelf(
	LfSeabed     *self,
	const gfloat *raw,
	gfloat       *heights,
	const gfloat *keep,
	gint          i,
	gint          j,
	gfloat        clamp_level
){
	gdouble nearest;
	gdouble depth;
	gdouble floor_units;
	gdouble floor_height;
	gdouble t;
	gint ni;
	gint nj;

	/* the distance (in cells) to the nearest land cell of the rectangle */
	nearest = (gdouble)(LF_SEABED_SHELF_CELLS + 2);
	for (nj = MAX(j - LF_SEABED_SHELF_CELLS - 1, (gint)keep[2]); nj <= MIN(j + LF_SEABED_SHELF_CELLS + 1, (gint)keep[3]); nj++) {
		for (ni = MAX(i - LF_SEABED_SHELF_CELLS - 1, (gint)keep[0]); ni <= MIN(i + LF_SEABED_SHELF_CELLS + 1, (gint)keep[1]); ni++) {
			gdouble d;

			if (nj < 0 || ni < 0 || nj >= HDIM || ni >= HDIM)
				continue;
			if (heights[nj * HDIM + ni] <= clamp_level && raw[nj * HDIM + ni] < LF_TERRAIN_OCEAN_ELEVATION)
				continue;
			d = hypot((gdouble)(ni - i), (gdouble)(nj - j));
			nearest = MIN(nearest, d);
		}
	}
	t = CLAMP((nearest - 1.0) / (gdouble)LF_SEABED_SHELF_CELLS, 0.0, 1.0);
	t = t * t * (3.0 - 2.0 * t);
	if (t <= 0.0)
		return;
	depth = lf_seabed_depth_from_raw(raw[j * HDIM + i], self->terrain_scale);
	floor_units = (gdouble)LF_TERRAIN_OCEAN_ELEVATION - depth / (gdouble)self->terrain_scale;
	floor_height = floor_units / (gdouble)LF_TERRAIN_MAX_HEIGHT;
	heights[j * HDIM + i] = (gfloat)((gdouble)clamp_level + ((gdouble)floor_height - (gdouble)clamp_level) * t);
}

/* --- the sampler's side --- */

void
lf_seabed_lower_terrain(
	LfSeabed     *self,
	const gfloat *raw,
	gfloat       *heights,
	guint8       *tilemap,
	const gfloat *keep
){
	gfloat clamp_level;
	gfloat ocean;
	gboolean rect_land;
	gint i;
	gint j;

	g_return_if_fail(LF_IS_SEABED(self));
	g_return_if_fail(raw != NULL && heights != NULL);

	ocean = LF_TERRAIN_OCEAN_ELEVATION / LF_TERRAIN_MAX_HEIGHT;
	clamp_level = ocean + 1e-6f;

	/* --- a flattened rectangle with land in it keeps a shelf; one that is
	 * all sea (no land to taper from) stays flat as Daggerfall left it --- */
	rect_land = FALSE;
	if (keep != NULL) {
		for (j = MAX((gint)keep[2], 0); j <= MIN((gint)keep[3], HDIM - 1) && !rect_land; j++) {
			for (i = MAX((gint)keep[0], 0); i <= MIN((gint)keep[1], HDIM - 1); i++) {
				if (heights[j * HDIM + i] > clamp_level || raw[j * HDIM + i] >= LF_TERRAIN_OCEAN_ELEVATION) {
					rect_land = TRUE;
					break;
				}
			}
		}
	}

	/* --- the heights the clamp raised go down to the floor --- */
	for (j = 0; j < HDIM; j++) {
		for (i = 0; i < HDIM; i++) {
			gdouble depth;
			gdouble floor_units;

			if (heights[j * HDIM + i] > clamp_level || raw[j * HDIM + i] >= LF_TERRAIN_OCEAN_ELEVATION)
				continue;
			if (keep != NULL && (gfloat)i >= keep[0] && (gfloat)i <= keep[1] &&
			    (gfloat)j >= keep[2] && (gfloat)j <= keep[3]) {
				/* the gaps unit: a town's flattened rectangle that reaches into
				 * the sea keeps a shelf at the sea level beside its land and
				 * slopes down from there to the floor */
				if (rect_land)
					shape_shelf(self, raw, heights, keep, i, j, clamp_level);
				continue;
			}
			depth = lf_seabed_depth_from_raw(raw[j * HDIM + i], self->terrain_scale);
			floor_units = (gdouble)LF_TERRAIN_OCEAN_ELEVATION - depth / (gdouble)self->terrain_scale;
			heights[j * HDIM + i] = (gfloat)(floor_units / (gdouble)LF_TERRAIN_MAX_HEIGHT);
		}
	}
	if (tilemap == NULL)
		return;

	/* --- deep tiles: stone instead of the water tile (rows of the
	 * tilemap run with the heights' rows, as in lf-terrain-tiles.c) --- */
	for (j = 0; j < TDIM; j++) {
		for (i = 0; i < TDIM; i++) {
			gdouble limit;
			gboolean deep;
			gint ci;
			gint cj;

			limit = (gdouble)(ocean * LF_TERRAIN_MAX_HEIGHT) -
			        LF_SEABED_STONE_DEPTH / (gdouble)self->terrain_scale;
			deep = TRUE;
			for (cj = j; cj <= j + 1 && deep; cj++) {
				for (ci = i; ci <= i + 1 && deep; ci++) {
					if ((gdouble)heights[cj * HDIM + ci] * LF_TERRAIN_MAX_HEIGHT > limit)
						deep = FALSE;
				}
			}
			if (deep && lf_terrain_tile_get_record(tilemap[j * TDIM + i]) == 0u)
				tilemap[j * TDIM + i] = lf_terrain_tile_make(STONE_RECORD, FALSE, FALSE);
		}
	}
}

/* ------------------------------------------------------------------ */
/* The floor's props (the gaps unit, G6)                              */
/* ------------------------------------------------------------------ */

/* a well-mixed 32-bit hash of a tile and a salt */
static guint32
tile_hash(
	gint    tile_x,
	gint    tile_z,
	guint32 salt
){
	guint32 h;

	h = (guint32)tile_x * 0x9e3779b1u ^ (guint32)tile_z * 0x85ebca77u ^ salt * 0xc2b2ae3du;
	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return h;
}

GPtrArray *
lf_seabed_get_props(
	LfSeabed *self,
	gint      tile_x,
	gint      tile_z
){
	GPtrArray *props;
	guint32 h;
	guint rocks;
	guint kelps;
	guint i;

	g_return_val_if_fail(LF_IS_SEABED(self), NULL);

	props = g_ptr_array_new_with_free_func((GDestroyNotify)lf_seabed_prop_free);
	h = tile_hash(tile_x, tile_z, 0x5ea8edu);
	/* most tiles hold a little: 0 .. 3 boulder clusters, 0 .. 2 kelp beds */
	rocks = (h & 0xffu) % 4u;
	kelps = ((h >> 8) & 0xffu) % 3u;
	for (i = 0; i < rocks + kelps; i++) {
		LfSeabedProp prop;
		guint32 ph;
		gdouble depth;
		gdouble margin;
		gboolean kelp;

		kelp = i >= rocks;
		ph = tile_hash(tile_x, tile_z, 0x1000u + i);
		margin = 120.0 / LF_SEABED_TILE;
		prop.world_x = ((gdouble)tile_x + margin + (1.0 - 2.0 * margin) * (gdouble)(ph & 0xffffu) / 65535.0) *
		               LF_SEABED_TILE;
		prop.world_z = ((gdouble)tile_z + margin + (1.0 - 2.0 * margin) * (gdouble)((ph >> 16) & 0xffffu) /
		                65535.0) * LF_SEABED_TILE;
		depth = lf_seabed_get_depth(self, prop.world_x, prop.world_z);
		if (kelp ? (depth < 2.5 || depth > 24.0) : depth < 1.5)
			continue;
		ph = tile_hash(tile_x, tile_z, 0x2000u + i);
		prop.kind = kelp ? LF_SEABED_PROP_KELP : LF_SEABED_PROP_ROCK;
		prop.depth = depth;
		prop.yaw = (gdouble)(ph & 0x1ffu) * 360.0 / 512.0;
		prop.variant = ph >> 9;
		if (kelp) {
			/* the bed reaches up 3 .. 8 m, never to the surface */
			prop.size = MIN(3.0 + 5.0 * (gdouble)((ph >> 9) & 0xffu) / 255.0, depth - 0.8);
		} else {
			prop.size = 0.6 + 2.4 * (gdouble)((ph >> 9) & 0xffu) / 255.0;
		}
		g_ptr_array_add(props, lf_seabed_prop_copy(&prop));
	}
	return props;
}

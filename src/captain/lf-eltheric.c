/*
 * lf-eltheric.c - the Eltheric Ocean past the map's edge
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/ocean.org).  Our own hashes and shapes: an
 * island is a low dome (height x (1 - (d / r)^2)) on a shelf falling
 * away at a third of a metre per metre to the ocean floor.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

#define PIXEL         ((gdouble)LF_WORLD_MAP_TERRAIN_DIM)
#define UNITS         (LF_SHIP_DF_UNITS_PER_METRE)
#define ISLAND_SALT   (0x15a1d0e7u)
#define WEATHER_SALT  (0x0ce4a11eu)
/* one cell in this many holds an island */
#define ISLAND_ODDS   (5u)
/* the shelf's fall, metres down per metre out */
#define SHELF_SLOPE   (0.33)

G_DEFINE_ENUM_TYPE(LfSeaIslandKind, lf_sea_island_kind,
	G_DEFINE_ENUM_VALUE(LF_SEA_ISLAND_CAMP, "camp"),
	G_DEFINE_ENUM_VALUE(LF_SEA_ISLAND_RUIN, "ruin"))

G_DEFINE_BOXED_TYPE(LfSeaIsland, lf_sea_island, lf_sea_island_ref, lf_sea_island_unref)

LfSeaIsland *
lf_sea_island_ref(LfSeaIsland *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_sea_island_unref(LfSeaIsland *self)
{
	g_return_if_fail(self != NULL);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->id);
	g_free(self->name);
	g_free(self);
}

gdouble
lf_sea_island_get_height_at(
	const LfSeaIsland *self,
	gdouble            metres
){
	gdouble t;

	g_return_val_if_fail(self != NULL, -LF_ELTHERIC_DEPTH);

	if (metres < self->radius) {
		t = metres / self->radius;
		return self->height * (1.0 - t * t);
	}
	return -MIN(LF_ELTHERIC_DEPTH, (metres - self->radius) * SHELF_SLOPE);
}

/* the map's extent in world units */
static gdouble
map_width(void)
{
	return (gdouble)LF_MAP_PIXEL_WIDTH * PIXEL;
}

static gdouble
map_height(void)
{
	return (gdouble)LF_MAP_PIXEL_HEIGHT * PIXEL;
}

gboolean
lf_eltheric_is_off_map(
	gdouble world_x,
	gdouble world_z
){
	if (!isfinite(world_x) || !isfinite(world_z))
		return FALSE;
	return world_x < 0.0 || world_z < 0.0 || world_x >= map_width() || world_z >= map_height();
}

gboolean
lf_eltheric_contains(
	gdouble world_x,
	gdouble world_z
){
	gdouble reach;

	if (!lf_eltheric_is_off_map(world_x, world_z))
		return FALSE;
	reach = (gdouble)LF_ELTHERIC_REACH * PIXEL;
	return world_x >= -reach && world_z >= -reach && world_x < map_width() + reach && world_z < map_height() + reach;
}

gboolean
lf_eltheric_clamp(
	gdouble *world_x,
	gdouble *world_z
){
	gdouble reach;
	gdouble x;
	gdouble z;

	g_return_val_if_fail(world_x != NULL && world_z != NULL, FALSE);

	reach = (gdouble)LF_ELTHERIC_REACH * PIXEL - UNITS;
	x = CLAMP(*world_x, -reach, map_width() + reach);
	z = CLAMP(*world_z, -reach, map_height() + reach);
	if (x == *world_x && z == *world_z)
		return FALSE;
	*world_x = x;
	*world_z = z;
	return TRUE;
}

void
lf_eltheric_get_cell(
	gdouble  world_x,
	gdouble  world_z,
	gint    *cell_x,
	gint    *cell_y
){
	g_return_if_fail(cell_x != NULL && cell_y != NULL);

	*cell_x = (gint)floor(world_x / (PIXEL * LF_ELTHERIC_CELL));
	*cell_y = (gint)floor(world_z / (PIXEL * LF_ELTHERIC_CELL));
}

static guint32
cell_hash(
	gint    cell_x,
	gint    cell_y,
	guint32 salt
){
	guint32 h;

	h = (guint32)cell_x * 0x27d4eb2du ^ (guint32)cell_y * 0x165667b1u ^ salt;
	h ^= h >> 15;
	h *= 0x2c1b3c6du;
	h ^= h >> 12;
	h *= 0x297a2d39u;
	h ^= h >> 15;
	return h;
}

LfSeaIsland *
lf_eltheric_get_island(
	gint cell_x,
	gint cell_y
){
	static const gchar * const first[] = { "Gull", "Driftwood", "Salt", "Lantern", "Widow's", "Kelp", "Storm",
	                                       "Little", "Grey", "Castaway" };
	static const gchar * const second[] = { "Isle", "Key", "Rock", "Holm", "Cay" };
	LfSeaIsland *island;
	gdouble x0;
	gdouble z0;
	gdouble side;
	guint32 h;

	side = PIXEL * LF_ELTHERIC_CELL;
	x0 = (gdouble)cell_x * side;
	z0 = (gdouble)cell_y * side;
	/* wholly off the map and inside the bound */
	if (!lf_eltheric_contains(x0, z0) || !lf_eltheric_contains(x0 + side - 1.0, z0) ||
	    !lf_eltheric_contains(x0, z0 + side - 1.0) || !lf_eltheric_contains(x0 + side - 1.0, z0 + side - 1.0))
		return NULL;
	h = cell_hash(cell_x, cell_y, ISLAND_SALT);
	if (h % ISLAND_ODDS != 0u)
		return NULL;

	island = g_new0(LfSeaIsland, 1);
	island->ref_count = 1;
	island->id = g_strdup_printf("isle:%d,%d", cell_x, cell_y);
	island->name = g_strdup_printf("%s %s", first[(h >> 4) % G_N_ELEMENTS(first)],
	                               second[(h >> 9) % G_N_ELEMENTS(second)]);
	island->cell_x = cell_x;
	island->cell_y = cell_y;
	island->seed = cell_hash(cell_x, cell_y, ISLAND_SALT ^ 0xa5a5a5a5u);
	/* its middle in the cell's middle three fifths */
	island->world_x = x0 + side * (0.2 + 0.6 * (gdouble)((h >> 12) & 0xffu) / 255.0);
	island->world_z = z0 + side * (0.2 + 0.6 * (gdouble)((h >> 20) & 0xffu) / 255.0);
	island->radius = 45.0 + (gdouble)(island->seed % 66u);
	island->height = 6.0 + (gdouble)((island->seed >> 8) % 9u);
	island->kind = ((island->seed >> 16) & 1u) == 0 ? LF_SEA_ISLAND_CAMP : LF_SEA_ISLAND_RUIN;
	return island;
}

static gint
by_distance(
	gconstpointer a,
	gconstpointer b,
	gpointer      user_data
){
	const gdouble *at;
	const LfSeaIsland *ia;
	const LfSeaIsland *ib;
	gdouble da;
	gdouble db;

	at = (const gdouble *)user_data;
	ia = *(LfSeaIsland * const *)a;
	ib = *(LfSeaIsland * const *)b;
	da = hypot(ia->world_x - at[0], ia->world_z - at[1]);
	db = hypot(ib->world_x - at[0], ib->world_z - at[1]);
	return da < db ? -1 : da > db ? 1 : 0;
}

GPtrArray *
lf_eltheric_get_islands_near(
	gdouble world_x,
	gdouble world_z,
	gdouble metres
){
	GPtrArray *islands;
	gdouble at[2];
	gint span;
	gint cx;
	gint cy;
	gint x;
	gint y;

	islands = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_island_unref);
	if (!isfinite(world_x) || !isfinite(world_z) || !(metres >= 0.0))
		return islands;
	metres = MIN(metres, 20000.0);
	lf_eltheric_get_cell(world_x, world_z, &cx, &cy);
	span = (gint)ceil(metres * UNITS / (PIXEL * LF_ELTHERIC_CELL)) + 1;
	for (y = cy - span; y <= cy + span; y++) {
		for (x = cx - span; x <= cx + span; x++) {
			LfSeaIsland *island;

			island = lf_eltheric_get_island(x, y);
			if (island == NULL)
				continue;
			if (hypot(island->world_x - world_x, island->world_z - world_z) / UNITS <= metres)
				g_ptr_array_add(islands, island);
			else
				lf_sea_island_unref(island);
		}
	}
	at[0] = world_x;
	at[1] = world_z;
	g_ptr_array_sort_with_data(islands, by_distance, at);
	return islands;
}

gdouble
lf_eltheric_get_depth(
	gdouble world_x,
	gdouble world_z
){
	gdouble depth;
	gint cx;
	gint cy;
	gint x;
	gint y;

	/* the islands of this cell and its neighbours shape the ground */
	depth = LF_ELTHERIC_DEPTH;
	lf_eltheric_get_cell(world_x, world_z, &cx, &cy);
	for (y = cy - 1; y <= cy + 1; y++) {
		for (x = cx - 1; x <= cx + 1; x++) {
			g_autoptr(LfSeaIsland) island = NULL;
			gdouble height;

			island = lf_eltheric_get_island(x, y);
			if (island == NULL)
				continue;
			height = lf_sea_island_get_height_at(island, hypot(island->world_x - world_x,
			                                                   island->world_z - world_z) / UNITS);
			depth = MIN(depth, -height);
		}
	}
	return depth;
}

LfWeatherType
lf_eltheric_get_weather(
	gdouble world_x,
	gdouble world_z,
	guint64 day
){
	guint32 h;
	gint wx;
	gint wy;

	wx = (gint)floor(world_x / (PIXEL * LF_ELTHERIC_WEATHER_CELL));
	wy = (gint)floor(world_z / (PIXEL * LF_ELTHERIC_WEATHER_CELL));
	h = cell_hash(wx, wy, WEATHER_SALT ^ (guint32)(day * 2654435761u));
	switch (h % 10u) {
	case 0:
	case 1:
	case 2:
		return LF_WEATHER_TYPE_SUNNY;
	case 3:
	case 4:
		return LF_WEATHER_TYPE_CLOUDY;
	case 5:
		return LF_WEATHER_TYPE_OVERCAST;
	case 6:
		return LF_WEATHER_TYPE_FOG;
	case 7:
	case 8:
		return LF_WEATHER_TYPE_RAIN;
	default:
		return LF_WEATHER_TYPE_THUNDER;
	}
}

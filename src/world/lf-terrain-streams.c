/*
 * lf-terrain-streams.c - streams across the map, painted into the terrain
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps unit G8 (U10.2 / U14.3): Basic Roads (Hazelnut, MIT) paints rivers
 * and streams as water tiles along per-pixel compass masks that ship with
 * the mod; those masks are hand-drawn data and are not used.  As with the
 * road network (lf-roads.c), the streams are ours, derived from the
 * player's WOODS.WLD at run time: from scattered sources in the uplands
 * each stream runs down the small height map by steepest descent until it
 * reaches the sea, joins another stream or ends in a hollow (a pond).  The
 * masks use the roads' compass bits (LF_ROAD_DIR_*), and the painter lays
 * water corners along the lines from a pixel's middle towards each edge
 * or corner its mask names (the roads' geometry), so the terrain's
 * marching squares draw them with their own shores.  See
 * docs/look/world-look.org ("Rivers and streams").
 */

#include "librefall.h"
#include "world/lf-terrain-rivers-private.h"

#include <math.h>
#include <string.h>

#define MAP_W         (LF_MAP_PIXEL_WIDTH)
#define MAP_H         (LF_MAP_PIXEL_HEIGHT)
#define TD_DIM        (LF_TERRAIN_TILE_DATA_DIM)
#define MID           (64.0f)
#define MAX_STEPS     (400)
#define MIN_LENGTH    (4)

/* the eight neighbours, clockwise from north, with their compass bits and
 * the bit seen from the other side */
static const gint DX[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
static const gint DY[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
static const guint8 BIT[8] = {
	LF_ROAD_DIR_N, LF_ROAD_DIR_NE, LF_ROAD_DIR_E, LF_ROAD_DIR_SE,
	LF_ROAD_DIR_S, LF_ROAD_DIR_SW, LF_ROAD_DIR_W, LF_ROAD_DIR_NW
};

/* a stable per-pixel hash (the source scatter) */
static guint32
pixel_hash(
	gint x,
	gint y
){
	guint32 h;

	h = (guint32)x * 0x9e3779b1u ^ (guint32)y * 0x85ebca77u ^ 0x5bd1e995u;
	h ^= h >> 15;
	h *= 0x2c1b3c6du;
	h ^= h >> 12;
	return h;
}

guint8 *
lf_terrain_streams_build(
	LfWoodsFile *woods,
	guint       *out_streams
){
	g_autofree guint8 *masks = NULL;
	g_autofree gint *path = NULL;
	guint streams;
	gint width;
	gint height;
	gint sx;
	gint sy;

	g_return_val_if_fail(LF_IS_WOODS_FILE(woods), NULL);

	/* the height map's own size (the game's is the map's; a smaller one
	 * has no streams past its edge) */
	width = MIN((gint)lf_woods_file_get_width(woods), MAP_W);
	height = MIN((gint)lf_woods_file_get_height(woods), MAP_H);

	masks = g_new0(guint8, (gsize)MAP_W * MAP_H);
	path = g_new(gint, MAX_STEPS + 1);
	streams = 0;
	for (sy = 1; sy < height - 1; sy++) {
		for (sx = 1; sx < width - 1; sx++) {
			gint x;
			gint y;
			gint n;
			gint k;
			gboolean ends_well;

			/* a source: one upland pixel in about LF_TERRAIN_STREAM_SPACING
			 * squared, not already on a stream */
			if (lf_woods_file_get_height_value(woods, sx, sy) < LF_TERRAIN_STREAM_SOURCE_HEIGHT ||
			    pixel_hash(sx, sy) % (LF_TERRAIN_STREAM_SPACING * LF_TERRAIN_STREAM_SPACING) != 0 ||
			    masks[(gsize)sy * MAP_W + sx] != 0)
				continue;

			/* down the steepest way */
			x = sx;
			y = sy;
			n = 0;
			path[n++] = y * MAP_W + x;
			ends_well = FALSE;
			while (n <= MAX_STEPS) {
				guint8 here;
				guint8 best;
				gint best_k;

				here = lf_woods_file_get_height_value(woods, x, y);
				if (here <= LF_ROADS_WATER_HEIGHT) {
					ends_well = TRUE;   /* the sea */
					break;
				}
				if (n > 1 && masks[(gsize)y * MAP_W + x] != 0) {
					ends_well = TRUE;   /* joined another stream */
					break;
				}
				best = here;
				best_k = -1;
				for (k = 0; k < 8; k++) {
					gint nx = x + DX[k];
					gint ny = y + DY[k];
					guint8 h;

					if (nx < 0 || nx >= width || ny < 0 || ny >= height)
						continue;
					h = lf_woods_file_get_height_value(woods, nx, ny);
					if (h < best) {
						best = h;
						best_k = k;
					}
				}
				if (best_k < 0) {
					ends_well = n >= MIN_LENGTH * 2;   /* a hollow: a long stream ends in a pond */
					break;
				}
				x += DX[best_k];
				y += DY[best_k];
				if (n == MAX_STEPS)
					break;
				path[n++] = y * MAP_W + x;
			}
			if (!ends_well || n < MIN_LENGTH)
				continue;

			/* the compass bits both ways along the path */
			for (k = 0; k + 1 < n; k++) {
				gint ax = path[k] % MAP_W;
				gint ay = path[k] / MAP_W;
				gint bx = path[k + 1] % MAP_W;
				gint by = path[k + 1] / MAP_W;
				gint d;

				for (d = 0; d < 8; d++) {
					if (ax + DX[d] == bx && ay + DY[d] == by) {
						masks[path[k]] |= BIT[d];
						masks[path[k + 1]] |= BIT[(d + 4) % 8];
						break;
					}
				}
			}
			streams++;
		}
	}
	if (out_streams != NULL)
		*out_streams = streams;
	return (guint8 *)g_steal_pointer(&masks);
}

/* the edge or corner point of a pixel's tile-corner grid a compass bit
 * leads to (y grows north in the grid, map y south) */
static void
bit_target(
	guint   d,
	gfloat *tx,
	gfloat *ty
){
	*tx = MID + (gfloat)DX[d] * MID;
	*ty = MID - (gfloat)DY[d] * MID;
}

/* the distance of (px, py) from the segment (MID, MID) .. (tx, ty) */
static gfloat
segment_distance(
	gfloat px,
	gfloat py,
	gfloat tx,
	gfloat ty
){
	gfloat vx;
	gfloat vy;
	gfloat t;
	gfloat dx;
	gfloat dy;

	vx = tx - MID;
	vy = ty - MID;
	t = ((px - MID) * vx + (py - MID) * vy) / (vx * vx + vy * vy);
	t = CLAMP(t, 0.0f, 1.0f);
	dx = px - (MID + vx * t);
	dy = py - (MID + vy * t);
	return sqrtf(dx * dx + dy * dy);
}

guint
lf_terrain_streams_paint(
	const guint8 *masks,
	gint          map_x,
	gint          map_y,
	guint8       *tile_data,
	gfloat       *heights,
	gfloat        dip,
	gboolean      has_rect,
	gfloat        rect_x_min,
	gfloat        rect_x_max,
	gfloat        rect_y_min,
	gfloat        rect_y_max
){
	guint8 mask;
	guint painted;
	gint x;
	gint y;

	g_return_val_if_fail(masks != NULL && tile_data != NULL, 0);

	if (map_x < 0 || map_x >= MAP_W || map_y < 0 || map_y >= MAP_H)
		return 0;
	mask = masks[(gsize)map_y * MAP_W + map_x];
	if (mask == 0)
		return 0;
	painted = 0;
	for (y = 0; y < TD_DIM; y++) {
		for (x = 0; x < TD_DIM; x++) {
			gfloat nearest;
			guint d;

			/* a town's ground stays its own */
			if (has_rect && (gfloat)x >= rect_x_min && (gfloat)x <= rect_x_max &&
			    (gfloat)y >= rect_y_min && (gfloat)y <= rect_y_max)
				continue;
			nearest = G_MAXFLOAT;
			for (d = 0; d < 8; d++) {
				gfloat tx;
				gfloat ty;

				if ((mask & BIT[d]) == 0)
					continue;
				bit_target(d, &tx, &ty);
				nearest = MIN(nearest, segment_distance((gfloat)x, (gfloat)y, tx, ty));
			}
			if (nearest > LF_TERRAIN_STREAM_HALF_WIDTH + 1.0f)
				continue;
			/* the bed: lowered under the water and its bank */
			if (heights != NULL && x < LF_TERRAIN_HEIGHTMAP_DIM && y < LF_TERRAIN_HEIGHTMAP_DIM) {
				gfloat k;

				k = 1.0f - nearest / (LF_TERRAIN_STREAM_HALF_WIDTH + 1.0f);
				heights[(gsize)y * LF_TERRAIN_HEIGHTMAP_DIM + x] -= dip * k;
			}
			if (nearest <= LF_TERRAIN_STREAM_HALF_WIDTH &&
			    tile_data[(gsize)y * TD_DIM + x] != LF_TERRAIN_TILE_WATER) {
				tile_data[(gsize)y * TD_DIM + x] = LF_TERRAIN_TILE_WATER;
				painted++;
			}
		}
	}
	return painted;
}

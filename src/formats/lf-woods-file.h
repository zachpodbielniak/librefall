/*
 * lf-woods-file.h - WOODS.WLD world height map reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WOODS_FILE_H
#define LF_WOODS_FILE_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_WOODS_LARGE_MAP_DIM:
 *
 * Side of the per-pixel "large map" sample grid (5 x 5).
 */
#define LF_WOODS_LARGE_MAP_DIM (5)

/**
 * LfWoodsPixelData:
 * @unknown1: 16-bit value of unknown purpose (offset 0)
 * @null_value1: 32-bit value, always zero in the shipped file (offset 2)
 * @file_index: 16-bit index of unknown meaning (offset 6)
 * @climate: an 8-bit climate value (offset 8); the game takes climate
 *   from CLIMATE.PAK instead
 * @climate_noise: 8-bit climate noise (offset 9)
 * @null_value2: three 32-bit values, zero in the shipped file (offset 10)
 * @elevation_noise: the 5 x 5 "large map" height samples (offset 22),
 *   row-major as stored: sample (x, y) is elevation_noise[y * 5 + x].
 *   Rows run north to south like the map pixel grid, which is why
 *   Daggerfall Unity flips them when it builds the large height map
 *   (see lf_woods_file_get_large_height_map_range())
 *
 * The 47-byte record each map pixel's data offset points at.  Daggerfall
 * Unity only reads @elevation_noise (WoodsFile.GetLargeMapData); the
 * other fields follow its commented-out PixelData structure and are
 * exposed raw for research.
 */
typedef struct {
	guint16 unknown1;
	guint32 null_value1;
	guint16 file_index;
	guint8  climate;
	guint8  climate_noise;
	guint32 null_value2[3];
	guint8  elevation_noise[LF_WOODS_LARGE_MAP_DIM * LF_WOODS_LARGE_MAP_DIM];
} LfWoodsPixelData;

#define LF_TYPE_WOODS_FILE (lf_woods_file_get_type())

G_DECLARE_FINAL_TYPE(LfWoodsFile, lf_woods_file, LF, WOODS_FILE, GObject)

/**
 * LfWoodsFile:
 *
 * WOODS.WLD: the world's coarse height data, one byte per map pixel
 * (the "small" height map, 1000 x 500 in the shipped file) plus a
 * 47-byte record per map pixel whose 5 x 5 samples drive the terrain
 * sampler's medium-scale relief.
 *
 * Layout: a 144-byte header (offset size, width, height, null, data
 * section 1 offset, two unknowns, height map offset, 28 nulls), then
 * width * height 32-bit pixel record offsets, and the height map as a
 * width * height byte block at the header's height map offset.
 *
 * Every pixel record offset is checked at load time so later reads
 * never fail.  The height map is copied so the terrain layer can smooth
 * it in place, as Daggerfall Unity's TerrainHelper does.
 * Ported from Daggerfall Unity's WoodsFile (MIT).
 */

/**
 * lf_woods_file_new_from_bytes:
 * @bytes: the whole WOODS.WLD file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the file, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the header, offset table, a pixel
 *   record or the height map is out of range
 */
LfWoodsFile *
lf_woods_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_woods_file_new_from_file:
 * @path: path to WOODS.WLD
 * @error: return location for a #GError
 *
 * Maps the file read-only.
 *
 * Returns: (transfer full) (nullable): the file, or %NULL
 */
LfWoodsFile *
lf_woods_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_woods_file_get_width:
 * @self: an #LfWoodsFile
 *
 * Returns: map pixel columns (1000 in the shipped file)
 */
guint
lf_woods_file_get_width(LfWoodsFile *self);

/**
 * lf_woods_file_get_height:
 * @self: an #LfWoodsFile
 *
 * Returns: map pixel rows (500 in the shipped file)
 */
guint
lf_woods_file_get_height(LfWoodsFile *self);

/**
 * lf_woods_file_get_height_value:
 * @self: an #LfWoodsFile
 * @map_pixel_x: map pixel X; clamped to the map
 * @map_pixel_y: map pixel Y; clamped to the map
 *
 * WoodsFile.GetHeightMapValue: the small height map byte for a map
 * pixel.  Coordinates outside the map are clamped to the nearest edge.
 *
 * Returns: the height byte
 */
guint8
lf_woods_file_get_height_value(
	LfWoodsFile *self,
	gint         map_pixel_x,
	gint         map_pixel_y
);

/**
 * lf_woods_file_set_height_value:
 * @self: an #LfWoodsFile
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 * @value: the new height
 *
 * Writes the in-memory height map (Daggerfall Unity's TerrainHelper
 * smooths location neighbourhoods this way).  Not clamped.
 *
 * Returns: %TRUE when the pixel is inside the map and was written
 */
gboolean
lf_woods_file_set_height_value(
	LfWoodsFile *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	guint8       value
);

/**
 * lf_woods_file_get_height_map:
 * @self: an #LfWoodsFile
 * @n_bytes: (out): width * height
 *
 * Returns: (transfer none) (array length=n_bytes): the small height
 *   map, row-major, row 0 at the north edge
 */
const guint8 *
lf_woods_file_get_height_map(
	LfWoodsFile *self,
	gsize       *n_bytes
);

/**
 * lf_woods_file_get_height_map_range:
 * @self: an #LfWoodsFile
 * @map_pixel_x: first map pixel X
 * @map_pixel_y: first map pixel Y
 * @dim: side of the square to read
 * @n_bytes: (out): @dim * @dim
 *
 * WoodsFile.GetHeightMapValuesRange1Dim: @dim x @dim clamped samples
 * starting at the given pixel; sample (x, y) is at index y * @dim + x.
 *
 * Returns: (transfer full) (array length=n_bytes): the samples; free
 *   with g_free()
 */
guint8 *
lf_woods_file_get_height_map_range(
	LfWoodsFile *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	guint        dim,
	gsize       *n_bytes
);

/**
 * lf_woods_file_get_pixel_data:
 * @self: an #LfWoodsFile
 * @map_pixel_x: map pixel X; clamped to the map
 * @map_pixel_y: map pixel Y; clamped to the map
 * @out_data: (out caller-allocates): the decoded record
 *
 * Decodes the 47-byte record of a map pixel.
 */
void
lf_woods_file_get_pixel_data(
	LfWoodsFile      *self,
	gint              map_pixel_x,
	gint              map_pixel_y,
	LfWoodsPixelData *out_data
);

/**
 * lf_woods_file_get_large_map_data:
 * @self: an #LfWoodsFile
 * @map_pixel_x: map pixel X; clamped to the map
 * @map_pixel_y: map pixel Y; clamped to the map
 * @out_samples: (out caller-allocates) (array fixed-size=25): the 5 x 5
 *   samples as stored, sample (x, y) at y * 5 + x
 *
 * WoodsFile.GetLargeMapData.
 */
void
lf_woods_file_get_large_map_data(
	LfWoodsFile *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	guint8      *out_samples
);

/**
 * lf_woods_file_get_large_height_map_range:
 * @self: an #LfWoodsFile
 * @map_pixel_x: first map pixel X
 * @map_pixel_y: first map pixel Y; later rows go NORTH (decreasing Y)
 * @dim: number of map pixels per side
 * @n_bytes: (out): (@dim * 3) squared
 *
 * WoodsFile.GetLargeHeightMapValuesRange: for each of @dim x @dim map
 * pixels (x from @map_pixel_x eastward, y from @map_pixel_y northward)
 * keeps the inner 3 x 3 of its 5 x 5 samples with the sample rows
 * flipped, giving a (@dim * 3) square whose row 0 is the south edge.
 * Output sample (X, Y) is at index Y * (@dim * 3) + X.
 *
 * Returns: (transfer full) (array length=n_bytes): the samples; free
 *   with g_free()
 */
guint8 *
lf_woods_file_get_large_height_map_range(
	LfWoodsFile *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	guint        dim,
	gsize       *n_bytes
);

G_END_DECLS

#endif /* LF_WOODS_FILE_H */

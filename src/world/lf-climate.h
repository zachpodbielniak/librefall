/*
 * lf-climate.h - climate and season texture swaps
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CLIMATE_H
#define LF_CLIMATE_H

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * LfClimateBase:
 * @LF_CLIMATE_BASE_DESERT: desert (texture sets 0..99)
 * @LF_CLIMATE_BASE_MOUNTAIN: mountain (100..199)
 * @LF_CLIMATE_BASE_TEMPERATE: temperate (300..399)
 * @LF_CLIMATE_BASE_SWAMP: swamp (400..499)
 *
 * The four climate texture families of Daggerfall.
 */
typedef enum {
	LF_CLIMATE_BASE_DESERT,
	LF_CLIMATE_BASE_MOUNTAIN,
	LF_CLIMATE_BASE_TEMPERATE,
	LF_CLIMATE_BASE_SWAMP
} LfClimateBase;

GType lf_climate_base_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CLIMATE_BASE (lf_climate_base_get_type())

/**
 * LfClimateSeason:
 * @LF_CLIMATE_SEASON_SUMMER: normal textures
 * @LF_CLIMATE_SEASON_WINTER: snow variants where they exist
 * @LF_CLIMATE_SEASON_RAIN: wet terrain variants
 *
 * Seasonal texture variant.
 */
typedef enum {
	LF_CLIMATE_SEASON_SUMMER,
	LF_CLIMATE_SEASON_WINTER,
	LF_CLIMATE_SEASON_RAIN
} LfClimateSeason;

GType lf_climate_season_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CLIMATE_SEASON (lf_climate_season_get_type())

/**
 * LfClimateNature:
 * @LF_CLIMATE_NATURE_RAIN_FOREST: TEXTURE.500
 * @LF_CLIMATE_NATURE_SUB_TROPICAL: TEXTURE.501
 * @LF_CLIMATE_NATURE_SWAMP: TEXTURE.502
 * @LF_CLIMATE_NATURE_DESERT: TEXTURE.503
 * @LF_CLIMATE_NATURE_TEMPERATE_WOODLAND: TEXTURE.504 (snow 505)
 * @LF_CLIMATE_NATURE_WOODLAND_HILLS: TEXTURE.506 (snow 507)
 * @LF_CLIMATE_NATURE_HAUNTED_WOODLANDS: TEXTURE.508 (snow 509)
 * @LF_CLIMATE_NATURE_MOUNTAINS: TEXTURE.510 (snow 511)
 *
 * Sets of nature billboards (trees, rocks, plants).
 */
typedef enum {
	LF_CLIMATE_NATURE_RAIN_FOREST,
	LF_CLIMATE_NATURE_SUB_TROPICAL,
	LF_CLIMATE_NATURE_SWAMP,
	LF_CLIMATE_NATURE_DESERT,
	LF_CLIMATE_NATURE_TEMPERATE_WOODLAND,
	LF_CLIMATE_NATURE_WOODLAND_HILLS,
	LF_CLIMATE_NATURE_HAUNTED_WOODLANDS,
	LF_CLIMATE_NATURE_MOUNTAINS
} LfClimateNature;

GType lf_climate_nature_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CLIMATE_NATURE (lf_climate_nature_get_type())

/**
 * LF_CLIMATE_ARCHIVE_EDITOR_FLATS:
 *
 * Editor marker flats; never drawn.
 */
#define LF_CLIMATE_ARCHIVE_EDITOR_FLATS (199)

/**
 * LF_CLIMATE_ARCHIVE_ANIMALS:
 *
 * Animal billboards (these also play sounds).
 */
#define LF_CLIMATE_ARCHIVE_ANIMALS (201)

/**
 * LF_CLIMATE_ARCHIVE_LIGHTS:
 *
 * Light source billboards (lamps, braziers).
 */
#define LF_CLIMATE_ARCHIVE_LIGHTS (210)

/**
 * LF_CLIMATE_ARCHIVE_NATURE_FIRST:
 *
 * First nature archive (rain forest); nature archives span 500..511.
 */
#define LF_CLIMATE_ARCHIVE_NATURE_FIRST (500)

/**
 * LF_CLIMATE_ARCHIVE_NATURE_LAST:
 *
 * Last nature archive (snowy mountains).
 */
#define LF_CLIMATE_ARCHIVE_NATURE_LAST (511)

/**
 * lf_climate_base_from_offset:
 * @offset: a texture climate offset (0, 100, 300 or 400), as stored in
 *   #LfClimateSettings.climate_type
 *
 * Returns: the climate; unknown offsets give temperate, as in DFU
 */
LfClimateBase
lf_climate_base_from_offset(gint offset);

/**
 * lf_climate_nature_from_archive:
 * @archive: a nature archive 500..511 (snow variants accepted)
 *
 * Returns: the nature set; unknown archives give temperate woodland
 */
LfClimateNature
lf_climate_nature_from_archive(gint archive);

/**
 * lf_climate_apply:
 * @archive: the texture archive a model references
 * @record: the texture record
 * @base: the location's climate
 * @season: the current season
 *
 * Maps a model texture to its climate/season variant exactly as
 * Daggerfall Unity's ClimateSwaps.ApplyClimate (which mirrors the
 * classic game), including its special cases.
 *
 * Returns: the archive to load
 */
gint
lf_climate_apply(
	gint            archive,
	gint            record,
	LfClimateBase   base,
	LfClimateSeason season
);

/**
 * lf_climate_get_nature_archive:
 * @nature: the nature set
 * @season: the season (only winter changes the archive)
 *
 * Returns: the TEXTURE archive of nature billboards
 */
gint
lf_climate_get_nature_archive(
	LfClimateNature nature,
	LfClimateSeason season
);

/**
 * lf_climate_get_ground_archive:
 * @base: the climate
 * @season: the season
 *
 * Returns: the TEXTURE archive of ground tiles (2, 102, 302, 402 plus
 *   1 for winter, 2 for rain)
 */
gint
lf_climate_get_ground_archive(
	LfClimateBase   base,
	LfClimateSeason season
);

/**
 * lf_climate_is_exterior_window:
 * @archive: a texture archive
 * @record: a texture record
 *
 * Returns: %TRUE for window textures that glow at night
 */
gboolean
lf_climate_is_exterior_window(
	gint archive,
	gint record
);

G_END_DECLS

#endif /* LF_CLIMATE_H */

/*
 * lf-climate.c - climate and season texture swaps
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/Utility/ClimateSwaps.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * Texture archives are numbered <climate base> + <set>: e.g. CityA is
 * set 12, so temperate CityA is 312 and its snow variant 313.  Models
 * reference one variant; the location's climate and the season pick
 * the archive actually loaded.
 */

#include "librefall.h"

/* DFLocation.ClimateTextureSet values used by the swap rules */
#define SET_NONE                 (-1)
#define SET_TERRAIN              (2)
#define SET_RUINS                (7)
#define SET_CASTLE               (9)
#define SET_CASTLE_INT           (11)
#define SET_CITY_A               (12)
#define SET_CITY_B               (14)
#define SET_CITY_INT             (16)
#define SET_CITY_WALLS           (17)
#define SET_CRYPT_A              (19)
#define SET_CRYPT_B              (20)
#define SET_DUNGEONS_A           (22)
#define SET_DUNGEONS_B           (23)
#define SET_DUNGEONS_C           (24)
#define SET_DUNGEONS_NEWCS       (25)
#define SET_FARM                 (26)
#define SET_FARM_INT             (28)
#define SET_FENCES               (29)
#define SET_MAGES_GUILD          (35)
#define SET_MAGES_GUILD_INT      (37)
#define SET_MANOR                (38)
#define SET_MANOR_INT            (40)
#define SET_MARBLE_FLOORS        (41)
#define SET_MERCHANT_HOMES       (42)
#define SET_MERCHANT_HOMES_INT   (44)
#define SET_MINES                (45)
#define SET_CAVES                (47)
#define SET_PAINTINGS            (48)
#define SET_TAVERN               (58)
#define SET_TAVERN_INT           (60)
#define SET_TEMPLE               (61)
#define SET_TEMPLE_INT           (63)
#define SET_VILLAGE              (64)
#define SET_VILLAGE_INT          (66)
#define SET_SEWER                (68)
#define SET_ROOFS                (69)
#define SET_DOORS                (74)
#define SET_CITY_SPEC            (79)
#define SET_CITY_SPEC_SNOW       (80)
#define SET_CITY_SPEC_B          (82)
#define SET_CITY_SPEC_B_SNOW     (83)

/* DFLocation.ClimateWeather offsets */
#define WEATHER_WINTER (1)
#define WEATHER_RAIN   (2)

G_DEFINE_ENUM_TYPE(LfClimateBase, lf_climate_base,
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_BASE_DESERT, "desert"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_BASE_MOUNTAIN, "mountain"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_BASE_TEMPERATE, "temperate"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_BASE_SWAMP, "swamp"))

G_DEFINE_ENUM_TYPE(LfClimateSeason, lf_climate_season,
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_SEASON_SUMMER, "summer"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_SEASON_WINTER, "winter"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_SEASON_RAIN, "rain"))

G_DEFINE_ENUM_TYPE(LfClimateNature, lf_climate_nature,
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_NATURE_RAIN_FOREST, "rain-forest"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_NATURE_SUB_TROPICAL, "sub-tropical"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_NATURE_SWAMP, "swamp"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_NATURE_DESERT, "desert"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_NATURE_TEMPERATE_WOODLAND, "temperate-woodland"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_NATURE_WOODLAND_HILLS, "woodland-hills"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_NATURE_HAUNTED_WOODLANDS, "haunted-woodlands"),
	G_DEFINE_ENUM_VALUE(LF_CLIMATE_NATURE_MOUNTAINS, "mountains"))

typedef struct {
	gint     set;
	gboolean supports_winter;
	gboolean supports_rain;
} TextureInfo;

static gint
base_offset(LfClimateBase base)
{
	switch (base) {
	case LF_CLIMATE_BASE_DESERT:
		return 0;
	case LF_CLIMATE_BASE_MOUNTAIN:
		return 100;
	case LF_CLIMATE_BASE_TEMPERATE:
		return 300;
	case LF_CLIMATE_BASE_SWAMP:
		return 400;
	default:
		return -1;
	}
}

/* GetClimateTextureInfo */
static TextureInfo
texture_info(gint archive)
{
	TextureInfo ci;

	ci.set = SET_NONE;
	ci.supports_winter = FALSE;
	ci.supports_rain = FALSE;

	/* nature sets: archives 500.. */
	if (archive > 499) {
		switch (archive) {
		case 500:
		case 501:
		case 502:
		case 503:
			ci.set = archive;
			break;
		case 504:
		case 506:
		case 508:
		case 510:
			ci.set = archive;
			ci.supports_winter = TRUE;
			break;
		default:
			break;
		}
		return ci;
	}

	ci.set = archive - (archive / 100) * 100;
	switch (ci.set) {
	case SET_TERRAIN:
		ci.supports_winter = TRUE;
		ci.supports_rain = TRUE;
		break;

	/* exterior sets with winter variants */
	case SET_RUINS:
	case SET_CASTLE:
	case SET_CITY_A:
	case SET_CITY_B:
	case SET_CITY_WALLS:
	case SET_FARM:
	case SET_FENCES:
	case SET_MAGES_GUILD:
	case SET_MANOR:
	case SET_MERCHANT_HOMES:
	case SET_TAVERN:
	case SET_TEMPLE:
	case SET_VILLAGE:
	case SET_ROOFS:
	case SET_CITY_SPEC:
	case SET_CITY_SPEC_SNOW:
	case SET_CITY_SPEC_B:
	case SET_CITY_SPEC_B_SNOW:
		ci.supports_winter = TRUE;
		break;

	case SET_DOORS:
		break;

	/* interiors: climate swapped, no seasonal variants */
	case SET_CASTLE_INT:
	case SET_CITY_INT:
	case SET_CRYPT_A:
	case SET_CRYPT_B:
	case SET_DUNGEONS_A:
	case SET_DUNGEONS_B:
	case SET_DUNGEONS_C:
	case SET_DUNGEONS_NEWCS:
	case SET_FARM_INT:
	case SET_MAGES_GUILD_INT:
	case SET_MANOR_INT:
	case SET_MARBLE_FLOORS:
	case SET_MERCHANT_HOMES_INT:
	case SET_MINES:
	case SET_CAVES:
	case SET_PAINTINGS:
	case SET_TAVERN_INT:
	case SET_TEMPLE_INT:
	case SET_VILLAGE_INT:
	case SET_SEWER:
		break;

	default:
		ci.set = SET_NONE;
		break;
	}
	return ci;
}

LfClimateBase
lf_climate_base_from_offset(gint offset)
{
	switch (offset) {
	case 0:
		return LF_CLIMATE_BASE_DESERT;
	case 100:
		return LF_CLIMATE_BASE_MOUNTAIN;
	case 400:
		return LF_CLIMATE_BASE_SWAMP;
	case 300:
	default:
		return LF_CLIMATE_BASE_TEMPERATE;
	}
}

LfClimateNature
lf_climate_nature_from_archive(gint archive)
{
	switch (archive) {
	case 500:
		return LF_CLIMATE_NATURE_RAIN_FOREST;
	case 501:
		return LF_CLIMATE_NATURE_SUB_TROPICAL;
	case 502:
		return LF_CLIMATE_NATURE_SWAMP;
	case 503:
		return LF_CLIMATE_NATURE_DESERT;
	case 506:
	case 507:
		return LF_CLIMATE_NATURE_WOODLAND_HILLS;
	case 508:
	case 509:
		return LF_CLIMATE_NATURE_HAUNTED_WOODLANDS;
	case 510:
	case 511:
		return LF_CLIMATE_NATURE_MOUNTAINS;
	case 504:
	case 505:
	default:
		return LF_CLIMATE_NATURE_TEMPERATE_WOODLAND;
	}
}

gint
lf_climate_apply(
	gint            archive,
	gint            record,
	LfClimateBase   base,
	LfClimateSeason season
){
	TextureInfo ci;
	gboolean suppress_climate_index;
	gint index;

	/* door record 3 is never swapped, as in classic */
	if ((archive % 100) == SET_DOORS && record == 3)
		return archive;

	ci = texture_info(archive);
	if (ci.set == SET_NONE)
		return archive;

	/* swamp has no marble floor set */
	if (base == LF_CLIMATE_BASE_SWAMP && ci.set == SET_MARBLE_FLOORS)
		return archive;

	/* desert winter variants are bad and never seen in game */
	if (base == LF_CLIMATE_BASE_DESERT)
		ci.supports_winter = FALSE;

	/* DFU's condition, precedence included:
	 * (swamp && mages guild) || (castle && record > 3) */
	if ((base == LF_CLIMATE_BASE_SWAMP && ci.set == SET_MAGES_GUILD) ||
	    (ci.set == SET_CASTLE && record > 3))
		ci.supports_winter = FALSE;

	/* archives with missing winter textures */
	if ((archive == 82 && record > 1) || archive == 77)
		ci.supports_winter = FALSE;

	/* climate-specific archives that still have winter variants */
	switch (archive) {
	case 75:
	case 76:
	case 77:
	case 79:
	case 80:
	case 82:
	case 83:
		suppress_climate_index = TRUE;
		break;
	default:
		suppress_climate_index = FALSE;
		break;
	}

	if (archive < 500 && !suppress_climate_index) {
		index = base_offset(base) + ci.set;
		if (season == LF_CLIMATE_SEASON_WINTER && ci.supports_winter)
			index += WEATHER_WINTER;
		else if (season == LF_CLIMATE_SEASON_RAIN && ci.supports_rain)
			index += WEATHER_RAIN;
	} else {
		index = archive;
		if (season == LF_CLIMATE_SEASON_WINTER && ci.supports_winter)
			index += WEATHER_WINTER;
	}
	return index;
}

gint
lf_climate_get_nature_archive(
	LfClimateNature nature,
	LfClimateSeason season
){
	gint archive;

	switch (nature) {
	case LF_CLIMATE_NATURE_RAIN_FOREST:
		archive = 500;
		break;
	case LF_CLIMATE_NATURE_SUB_TROPICAL:
		archive = 501;
		break;
	case LF_CLIMATE_NATURE_SWAMP:
		archive = 502;
		break;
	case LF_CLIMATE_NATURE_DESERT:
		archive = 503;
		break;
	case LF_CLIMATE_NATURE_WOODLAND_HILLS:
		archive = 506;
		break;
	case LF_CLIMATE_NATURE_HAUNTED_WOODLANDS:
		archive = 508;
		break;
	case LF_CLIMATE_NATURE_MOUNTAINS:
		archive = 510;
		break;
	case LF_CLIMATE_NATURE_TEMPERATE_WOODLAND:
	default:
		archive = 504;
		break;
	}

	/* only the four woodland/mountain sets have snow archives */
	if (season == LF_CLIMATE_SEASON_WINTER) {
		switch (nature) {
		case LF_CLIMATE_NATURE_TEMPERATE_WOODLAND:
		case LF_CLIMATE_NATURE_WOODLAND_HILLS:
		case LF_CLIMATE_NATURE_HAUNTED_WOODLANDS:
		case LF_CLIMATE_NATURE_MOUNTAINS:
			archive += 1;
			break;
		case LF_CLIMATE_NATURE_RAIN_FOREST:
		case LF_CLIMATE_NATURE_SUB_TROPICAL:
		case LF_CLIMATE_NATURE_SWAMP:
		case LF_CLIMATE_NATURE_DESERT:
		default:
			break;
		}
	}
	return archive;
}

gint
lf_climate_get_ground_archive(
	LfClimateBase   base,
	LfClimateSeason season
){
	gint archive;

	switch (base) {
	case LF_CLIMATE_BASE_DESERT:
		archive = 2;
		break;
	case LF_CLIMATE_BASE_MOUNTAIN:
		archive = 102;
		break;
	case LF_CLIMATE_BASE_SWAMP:
		archive = 402;
		break;
	case LF_CLIMATE_BASE_TEMPERATE:
	default:
		archive = 302;
		break;
	}

	if (season == LF_CLIMATE_SEASON_WINTER)
		archive += 1;
	else if (season == LF_CLIMATE_SEASON_RAIN)
		archive += 2;
	return archive;
}

gboolean
lf_climate_is_exterior_window(
	gint archive,
	gint record
){
	/* spells and lights look like windows but are not */
	if ((archive >= 375 && archive <= 379) || archive == 210 || archive == 280)
		return FALSE;

	if ((archive == 36 && record == 2) ||
	    (archive == 151 && record == 3) ||
	    (archive == 154 && record == 3) ||
	    (archive == 351 && record == 3) ||
	    (archive == 171 && record == 2) ||
	    (archive == 172 && record == 3) ||
	    (archive == 173 && record == 3))
		return TRUE;

	switch (archive % 100) {
	case 9:
	case 10:
	case 12:
	case 13:
	case 14:
	case 15:
	case 26:
	case 27:
	case 35:
	case 36:
	case 38:
	case 39:
	case 42:
	case 43:
	case 58:
	case 59:
	case 61:
	case 62:
	case 64:
	case 65:
		return record == 3;
	case 75:
	case 76:
	case 77:
		return TRUE;
	case 79:
	case 80:
		return record == 0 || record == 2;
	case 82:
	case 83:
		return record == 0;
	default:
		return FALSE;
	}
}

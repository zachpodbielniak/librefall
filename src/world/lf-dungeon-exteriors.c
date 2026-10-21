/*
 * lf-dungeon-exteriors.c - dungeon exteriors that match the dungeon
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The block names are the game's own RMB names: a four-letter prefix
 * (the same prefixes lf-maps-file.c already uses when it builds a name),
 * a letter D for a dungeon exterior or A for a town block, a climate
 * letter (A desert, L temperate, M mountain, S swamp; the same four
 * letters an RMB name already encodes) and a two-digit number.  The
 * rule only uses a name BLOCKS.BSA actually holds.  Privateer's Hold
 * stays on the block the map stored.  A ship does not draw the
 * Mantellan Crux entrance.
 */

#include "librefall.h"

#include <string.h>

/* map ids recorded in lf_dungeon_is_main_story() */
#define PRIVATEERS_HOLD_MAP_ID (187853213)
#define MANTELLAN_CRUX_MAP_ID  (1001)

/* the start cell documented for Privateer's Hold */
#define PRIVATEERS_HOLD_PIXEL_X (109)
#define PRIVATEERS_HOLD_PIXEL_Y (158)

/* climate letters of an RMB name, desert, temperate, mountain, swamp */
static const gchar climate_letters[4] = { 'A', 'L', 'M', 'S' };

G_DEFINE_ENUM_TYPE(LfDungeonExteriorChoice, lf_dungeon_exterior_choice,
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_EXTERIOR_KEEP, "keep"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_EXTERIOR_REPLACE, "replace"),
	G_DEFINE_ENUM_VALUE(LF_DUNGEON_EXTERIOR_HIDE, "hide"))

static gchar
letter_for_climate(LfClimateBase climate)
{
	switch (climate) {
	case LF_CLIMATE_BASE_DESERT:
		return 'A';
	case LF_CLIMATE_BASE_MOUNTAIN:
		return 'M';
	case LF_CLIMATE_BASE_SWAMP:
		return 'S';
	case LF_CLIMATE_BASE_TEMPERATE:
	default:
		return 'L';
	}
}

static gboolean
name_has(
	const gchar *lower,
	const gchar *word
){
	return lower != NULL && strstr(lower, word) != NULL;
}

/* the name wins over the dungeon type; castle-family words before "ruin" */
static const gchar *
prefix_from_name(const gchar *lower)
{
	if (lower == NULL)
		return NULL;
	if (name_has(lower, "castle") || name_has(lower, "fort") || name_has(lower, "keep") ||
	    name_has(lower, "palace") || name_has(lower, "stronghold") || name_has(lower, "tower"))
		return "CAST";
	if (name_has(lower, "crypt") || name_has(lower, "grave") || name_has(lower, "cemetery") ||
	    name_has(lower, "tomb"))
		return "GRVE";
	if (name_has(lower, "cave") || name_has(lower, "cavern") || name_has(lower, "mine") ||
	    name_has(lower, "den") || name_has(lower, "nest"))
		return "DUNG";
	if (name_has(lower, "temple") || name_has(lower, "shrine"))
		return "SHRI";
	if (name_has(lower, "ruin"))
		return "RUIN";
	if (name_has(lower, "coven") || name_has(lower, "witch"))
		return "WITC";
	if (name_has(lower, "manor") || name_has(lower, "hall") || name_has(lower, "laboratory") ||
	    name_has(lower, "lab"))
		return "MANR";
	return NULL;
}

static const gchar *
prefix_from_type(LfDungeonType type)
{
	switch (type) {
	case LF_DUNGEON_TYPE_CRYPT:
	case LF_DUNGEON_TYPE_CEMETERY:
		return "GRVE";
	case LF_DUNGEON_TYPE_ORC_STRONGHOLD:
	case LF_DUNGEON_TYPE_HUMAN_STRONGHOLD:
	case LF_DUNGEON_TYPE_GIANT_STRONGHOLD:
	case LF_DUNGEON_TYPE_BARBARIAN_STRONGHOLD:
	case LF_DUNGEON_TYPE_PRISON:
	case LF_DUNGEON_TYPE_RUINED_CASTLE:
		return "CAST";
	case LF_DUNGEON_TYPE_DESECRATED_TEMPLE:
		return "SHRI";
	case LF_DUNGEON_TYPE_MINE:
	case LF_DUNGEON_TYPE_NATURAL_CAVE:
	case LF_DUNGEON_TYPE_SPIDER_NEST:
	case LF_DUNGEON_TYPE_DRAGONS_DEN:
	case LF_DUNGEON_TYPE_VOLCANIC_CAVES:
	case LF_DUNGEON_TYPE_SCORPION_NEST:
	case LF_DUNGEON_TYPE_HARPY_NEST:
		return "DUNG";
	case LF_DUNGEON_TYPE_COVEN:
		return "WITC";
	case LF_DUNGEON_TYPE_VAMPIRE_HAUNT:
		return "RUIN";
	case LF_DUNGEON_TYPE_LABORATORY:
		return "MANR";
	case LF_DUNGEON_TYPE_NO_DUNGEON:
	default:
		return "DUNG";
	}
}

static gboolean
is_privateer(LfLocation *location)
{
	const LfLocationSummary *summary;
	const gchar *name;

	name = lf_location_get_name(location);
	if (name != NULL && (g_ascii_strcasecmp(name, "Privateer's Hold") == 0 ||
	                     g_ascii_strcasecmp(name, "Privateers Hold") == 0))
		return TRUE;
	summary = lf_location_get_summary(location);
	if (summary == NULL)
		return FALSE;
	if (summary->map_id == PRIVATEERS_HOLD_MAP_ID)
		return TRUE;
	return summary->map_pixel_x == PRIVATEERS_HOLD_PIXEL_X &&
	       summary->map_pixel_y == PRIVATEERS_HOLD_PIXEL_Y;
}

static gboolean
is_crux(LfLocation *location)
{
	const LfLocationSummary *summary;
	gchar *lower;
	gboolean found;
	const gchar *name;

	name = lf_location_get_name(location);
	lower = name != NULL ? g_ascii_strdown(name, -1) : NULL;
	found = lower != NULL && strstr(lower, "mantellan crux") != NULL;
	g_free(lower);
	if (found)
		return TRUE;
	summary = lf_location_get_summary(location);
	if (summary == NULL)
		return FALSE;
	return summary->map_id == MANTELLAN_CRUX_MAP_ID ||
	       summary->map_id == LF_MAIN_QUEST_MANTELLAN_CRUX_SITE;
}

/* index 5 of an 8-character RMB stem is the climate letter */
static gboolean
ground_disagrees(
	const gchar *block_name,
	gchar        letter
){
	const gchar *dot;
	gsize n;

	if (block_name == NULL)
		return FALSE;
	dot = strrchr(block_name, '.');
	n = dot != NULL ? (gsize)(dot - block_name) : strlen(block_name);
	if (n < 6)
		return FALSE;
	return g_ascii_toupper(block_name[5]) != g_ascii_toupper(letter);
}

gchar *
lf_dungeon_exterior_preferred_name(
	LfLocation     *location,
	LfClimateBase   climate
){
	const LfLocationSummary *summary;
	const gchar *prefix;
	gchar *lower;
	const gchar *name;

	g_return_val_if_fail(location != NULL, NULL);

	name = lf_location_get_name(location);
	lower = name != NULL ? g_ascii_strdown(name, -1) : NULL;
	prefix = prefix_from_name(lower);
	g_free(lower);
	if (prefix == NULL) {
		summary = lf_location_get_summary(location);
		prefix = prefix_from_type(summary != NULL ? summary->dungeon_type : LF_DUNGEON_TYPE_NO_DUNGEON);
	}
	return g_strdup_printf("%sD%c00.RMB", prefix, letter_for_climate(climate));
}

static gboolean
archive_has(
	LfBlocksFile *blocks,
	const gchar  *name
){
	return blocks != NULL && lf_blocks_file_find_block(blocks, name, NULL);
}

/*
 * Dungeon letter first, then the town letter; the location's climate
 * letter first, then the others; numbers 00 .. 09.  The first name the
 * archive holds wins.
 */
static gchar *
search_archive(
	LfBlocksFile *blocks,
	const gchar  *prefix,
	gchar         preferred
){
	gchar order[4];
	guint n_order;
	guint c;
	guint letter1;
	guint number;
	static const gchar letter1s[2] = { 'D', 'A' };

	if (blocks == NULL || prefix == NULL)
		return NULL;
	order[0] = preferred;
	n_order = 1;
	for (c = 0; c < G_N_ELEMENTS(climate_letters); c++) {
		if (climate_letters[c] != preferred)
			order[n_order++] = climate_letters[c];
	}
	for (c = 0; c < n_order; c++) {
		for (letter1 = 0; letter1 < G_N_ELEMENTS(letter1s); letter1++) {
			for (number = 0; number < 10; number++) {
				gchar *name;

				name = g_strdup_printf("%s%c%c%02u.RMB", prefix, letter1s[letter1],
				                       order[c], number);
				if (archive_has(blocks, name))
					return name;
				g_free(name);
			}
		}
	}
	return NULL;
}

/*
 * Only a place that is itself a dungeon gets a matched exterior: the
 * labyrinths, keeps, ruins, graveyards and covens.  A city, hamlet,
 * village, home, temple or tavern that also has a dungeon is drawn from
 * its own blocks, or its halls, shops and doors would be gone.
 */
static gboolean
is_dungeon_site(LfLocationType type)
{
	switch (type) {
	case LF_LOCATION_TYPE_DUNGEON_LABYRINTH:
	case LF_LOCATION_TYPE_DUNGEON_KEEP:
	case LF_LOCATION_TYPE_DUNGEON_RUIN:
	case LF_LOCATION_TYPE_GRAVEYARD:
	case LF_LOCATION_TYPE_COVEN:
		return TRUE;
	default:
		return FALSE;
	}
}

LfDungeonExteriorChoice
lf_dungeon_exteriors_select(
	LfLocation               *location,
	LfBlocksFile             *blocks,
	LfWorldData              *world_data,
	LfDungeonExteriorMode     mode,
	LfClimateBase             climate,
	gboolean                  from_ship,
	guint                     x,
	guint                     y,
	gchar                   **out_name
){
	const LfLocationSummary *summary;
	const gchar *classic;
	gchar *preferred;
	gchar *found;
	const gchar *prefix;

	if (out_name != NULL)
		*out_name = NULL;
	g_return_val_if_fail(location != NULL, LF_DUNGEON_EXTERIOR_KEEP);

	/* classic draws the archive's exterior, ship or not */
	if (mode != LF_DUNGEON_EXTERIOR_MODE_MATCHED)
		return LF_DUNGEON_EXTERIOR_KEEP;

	/* the entrance is the behaviour, so a pack does not put it back */
	if (from_ship && is_crux(location))
		return LF_DUNGEON_EXTERIOR_HIDE;

	if (is_privateer(location))
		return LF_DUNGEON_EXTERIOR_KEEP;

	summary = lf_location_get_summary(location);
	if (!lf_location_has_dungeon(location) || summary == NULL ||
	    summary->dungeon_type == LF_DUNGEON_TYPE_NO_DUNGEON)
		return LF_DUNGEON_EXTERIOR_KEEP;
	/* a town with a dungeon under it (Castle Daggerfall) keeps its streets */
	if (!is_dungeon_site(summary->location_type))
		return LF_DUNGEON_EXTERIOR_KEEP;

	classic = lf_location_get_block_name(location, x, y);
	if (world_data != NULL) {
		LfLocation *replaced;

		replaced = lf_world_data_lookup_location(world_data,
		                                         lf_location_get_region_index(location),
		                                         lf_location_get_location_index(location));
		if (replaced != NULL) {
			lf_location_unref(replaced);
			return LF_DUNGEON_EXTERIOR_KEEP;
		}
		if (classic != NULL && lf_world_data_has_block(world_data, classic))
			return LF_DUNGEON_EXTERIOR_KEEP;
	}

	preferred = lf_dungeon_exterior_preferred_name(location, climate);
	/* preferred is "PREFIXD?00.RMB"; the search wants those four letters */
	prefix = "DUNG";
	if (preferred != NULL && strlen(preferred) >= 4) {
		preferred[4] = '\0';
		prefix = preferred;
	}
	found = search_archive(blocks, prefix, letter_for_climate(climate));
	g_free(preferred);
	if (found == NULL)
		return LF_DUNGEON_EXTERIOR_KEEP;
	if (out_name != NULL)
		*out_name = found;
	else
		g_free(found);
	return LF_DUNGEON_EXTERIOR_REPLACE;
}

gboolean
lf_dungeon_exteriors_take_block(
	LfBlocksFile             *blocks,
	LfLocation               *location,
	guint                     x,
	guint                     y,
	LfDungeonExteriorMode     mode,
	LfClimateBase             climate,
	gboolean                  from_ship,
	LfRmbBlock              **out_block,
	gboolean                 *out_replace_ground,
	GError                  **error
){
	LfDungeonExteriorChoice choice;
	gchar *replacement;
	const gchar *raw;
	const gchar *name;
	guint index;
	LfRmbBlock *block;
	LfRmbBlock *local;
	LfWorldData *world_data;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), FALSE);
	g_return_val_if_fail(location != NULL, FALSE);
	g_return_val_if_fail(out_block != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	*out_block = NULL;
	if (out_replace_ground != NULL)
		*out_replace_ground = FALSE;

	/* borrowed; lf_blocks_file_get_world_data() does not return a ref */
	world_data = lf_blocks_file_get_world_data(blocks);
	replacement = NULL;
	raw = lf_location_get_block_name(location, x, y);
	choice = lf_dungeon_exteriors_select(location, blocks, world_data, mode, climate, from_ship,
	                                     x, y, &replacement);
	if (choice == LF_DUNGEON_EXTERIOR_HIDE) {
		g_free(replacement);
		return TRUE;
	}

	if (choice == LF_DUNGEON_EXTERIOR_REPLACE)
		name = replacement;
	else
		name = raw != NULL ? lf_blocks_file_check_name(blocks, raw) : NULL;
	if (name == NULL || !lf_blocks_file_find_block(blocks, name, &index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: block %s at (%u, %u) not found in BLOCKS.BSA",
		            lf_location_get_name(location),
		            name != NULL ? name : (raw != NULL ? raw : "?"), x, y);
		g_free(replacement);
		return FALSE;
	}

	/*
	 * Only a block the rule actually swapped can have the wrong climate
	 * letter.  The location's own block keeps the records it shipped with,
	 * including a custom block whose letter is not this climate's.
	 */
	if (out_replace_ground != NULL && choice == LF_DUNGEON_EXTERIOR_REPLACE)
		*out_replace_ground = ground_disagrees(name, letter_for_climate(climate));

	block = lf_blocks_file_get_rmb(blocks, index, error);
	if (block == NULL) {
		g_free(replacement);
		return FALSE;
	}

	/* a quest world update may have chosen a variant of this block */
	if (world_data != NULL) {
		local = lf_world_data_resolve_rmb_at(world_data, name, block,
		                                     lf_location_get_region_index(location),
		                                     lf_location_get_location_index(location));
		if (local != NULL) {
			lf_rmb_block_unref(block);
			block = local;
		}
	}
	g_free(replacement);
	*out_block = block;
	return TRUE;
}

void
lf_build_options_apply_exteriors(
	LfBuildOptions *options,
	LfConfig       *config,
	gboolean        from_ship
){
	LfDungeonExteriorMode mode;

	g_return_if_fail(options != NULL);

	mode = LF_DUNGEON_EXTERIOR_MODE_CLASSIC;
	if (config != NULL)
		g_object_get(config, "world-dungeon-exteriors", &mode, NULL);
	options->exterior_mode = mode;
	options->from_ship = from_ship;
}

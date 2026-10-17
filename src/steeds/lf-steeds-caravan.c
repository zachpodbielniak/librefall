/*
 * lf-steeds-caravan.c - the caravan's inside: an interior laid out from
 * Daggerfall's own ship's-hold models
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.3 (docs/steeds/caravan.org).  The large wagon has an
 * inside: a one-building RMB block whose interior is the small ship's
 * hold of SHIPAA00.RMB (a wooden room with its door, start marker and
 * lights) without its people, entered through LfWorld's custom
 * interiors (lf_world_enter_custom_interior(), key "caravan:ID").  The
 * block is built from the player's own BLOCKS.BSA at run time; nothing
 * is stored.
 */

#include "librefall.h"
#include "steeds/lf-steeds-private.h"
#include "formats/lf-block-private.h"

#include <string.h>

#define CARAVAN_BLOCK  "LFCARAVN.RMB"
#define CARAVAN_SOURCE "SHIPAA00.RMB"
#define CARAVAN_NAME   "Caravan"

/* the building of @block whose interior has the fewest models (> 0) */
static gint
smallest_interior(
	LfRmbBlock *block,
	gboolean    ships_only,
	guint      *out_models
){
	const LfRmbBuildingData *data;
	guint n_subs;
	guint n_data;
	guint best_models;
	gint best;
	guint s;

	(void)lf_rmb_block_get_subrecords(block, &n_subs);
	data = lf_rmb_block_get_building_data(block, &n_data);
	best = -1;
	best_models = G_MAXUINT;
	for (s = 0; s < n_subs; s++) {
		guint n_models;

		if (ships_only && (s >= n_data || data[s].building_type != LF_BUILDING_TYPE_SHIP))
			continue;
		(void)lf_rmb_block_get_models(block, s, LF_RMB_BLOCK_PART_INTERIOR, &n_models);
		if (n_models == 0 || n_models >= best_models)
			continue;
		best_models = n_models;
		best = (gint)s;
	}
	if (out_models != NULL)
		*out_models = best_models;
	return best;
}

/* the source building: the small ship's hold, else the smallest inside */
static LfRmbBlock *
find_source(
	LfBlocksFile  *blocks,
	guint         *out_record,
	GError       **error
){
	g_autoptr(LfRmbBlock) best_block = NULL;
	guint best_models;
	guint index;
	guint count;
	guint i;
	gint record;

	if (lf_blocks_file_find_block(blocks, CARAVAN_SOURCE, &index)) {
		g_autoptr(LfRmbBlock) ship = NULL;

		ship = lf_blocks_file_get_rmb(blocks, index, NULL);
		if (ship != NULL && (record = smallest_interior(ship, TRUE, NULL)) >= 0) {
			*out_record = (guint)record;
			return g_steal_pointer(&ship);
		}
	}

	/* an archive without the ship (a mod's world, the tests' data) */
	best_models = G_MAXUINT;
	count = lf_blocks_file_get_count(blocks);
	for (i = 0; i < count; i++) {
		g_autoptr(LfRmbBlock) block = NULL;
		guint models;

		if (lf_blocks_file_get_block_type(blocks, i) != LF_BLOCK_TYPE_RMB)
			continue;
		block = lf_blocks_file_get_rmb(blocks, i, NULL);
		if (block == NULL || (record = smallest_interior(block, FALSE, &models)) < 0 ||
		    models >= best_models)
			continue;
		best_models = models;
		*out_record = (guint)record;
		g_clear_pointer(&best_block, lf_rmb_block_unref);
		best_block = g_steal_pointer(&block);
	}
	if (best_block == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no building interior to build a caravan from");
	return g_steal_pointer(&best_block);
}

LfRmbBlock *
lf_steeds_build_caravan_block(
	LfBlocksFile  *blocks,
	GError       **error
){
	g_autoptr(LfRmbBlock) source = NULL;
	const LfRmbSubRecord *subs;
	LfRmbSubRecord *sub;
	LfRmbBlock *block;
	RmbPart *part;
	guint n_subs;
	guint record;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), NULL);

	record = 0;
	source = find_source(blocks, &record, error);
	if (source == NULL)
		return NULL;
	subs = lf_rmb_block_get_subrecords(source, &n_subs);

	/* one building at the block's origin: the hold, without its crew */
	block = lf_rmb_block_new_empty(CARAVAN_BLOCK);
	lf_rmb_block_set_subrecord_count(block, 1);
	sub = &g_array_index(block->subrecords, LfRmbSubRecord, 0);
	sub->interior_header = subs[record].interior_header;
	sub->interior_header.num_people_records = 0;
	block->building_data[0].building_type = LF_BUILDING_TYPE_SHIP;
	part = lf_rmb_block_get_part(block, 0, LF_RMB_BLOCK_PART_INTERIOR);
	lf_rmb_part_copy_into(part, lf_rmb_block_get_part(source, record, LF_RMB_BLOCK_PART_INTERIOR));
	g_array_set_size(part->people, 0);
	return block;
}

/* LfWorldCustomInteriorFunc for "caravan:ID" */
static LfRmbBlock *
build_caravan(
	LfWorld      *world,
	const gchar  *key,
	guint        *out_record,
	gchar       **out_name,
	GError      **error,
	gpointer      user_data
){
	LfBlocksFile *blocks;

	(void)key;
	(void)user_data;
	blocks = lf_world_get_blocks(world);
	if (blocks == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no blocks archive for the caravan");
		return NULL;
	}
	*out_record = 0;
	if (out_name != NULL)
		*out_name = g_strdup(CARAVAN_NAME);
	return lf_steeds_build_caravan_block(blocks, error);
}

void
lf_steeds_caravan_register(LfSteeds *self)
{
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world != NULL)
		lf_world_set_custom_interior_func(world, LF_STEEDS_CARAVAN, build_caravan, NULL, NULL);
}

gboolean
lf_steeds_enter_caravan(
	LfSteeds  *self,
	GError   **error
){
	g_autofree gchar *key = NULL;
	LfSteed *wagon;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_steeds_is_enabled(self) || self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "steeds.enabled is off");
		return FALSE;
	}
	wagon = lf_steeds_find(self, self->active_wagon);
	if (wagon == NULL || !lf_wagon_size_has_caravan(wagon->size)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You have no caravan.");
		return FALSE;
	}
	if (wagon->state == LF_STEED_STATE_RIDDEN) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Dismount first.");
		return FALSE;
	}
	if (!lf_steeds_player_outside(self, NULL) || !lf_steeds_is_near(self, wagon->id, LF_STEED_REACH)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Your caravan is too far away.");
		return FALSE;
	}
	key = g_strdup_printf("%s:%u", LF_STEEDS_CARAVAN, wagon->id);
	return lf_world_enter_custom_interior(lf_session_get_world(self->session), key, error);
}

gboolean
lf_steeds_in_caravan(LfSteeds *self)
{
	LfWorld *world;
	const gchar *custom;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	custom = world != NULL ? lf_world_get_custom_interior(world) : NULL;
	return custom != NULL && g_str_has_prefix(custom, LF_STEEDS_CARAVAN ":");
}

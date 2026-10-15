/*
 * lf-dungeon-builder.c - lay out RDB dungeon blocks and whole dungeons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/Utility/RDBLayout.cs,
 * Internal/DaggerfallDungeon.cs and DungeonTextureTables.cs.
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 */

#include "librefall.h"

/* editor flats in TEXTURE.199 */
#define EDITOR_ENTER_MARKER     (8)
#define EDITOR_START_MARKER     (10)
#define FIXED_TREASURE_ARCHIVE  (216)

static const gint default_texture_table[LF_DUNGEON_TEXTURE_TABLE_LENGTH] = {
	119, 120, 122, 123, 124, 168
};

const gint *
lf_dungeon_default_texture_table(void)
{
	return default_texture_table;
}

/*
 * model_matrix:
 * RDBLayout.GetModelMatrix: identity * T(position) * Rz * Rx * Ry, in
 * Unity space, with angles -rotation / RotationDivisor.
 */
static void
model_matrix(
	const LfRdbObject *obj,
	LfTransform       *out
){
	gfloat pos[3];
	const gfloat none[3] = { 0.0f, 0.0f, 0.0f };
	LfTransform rx;
	LfTransform ry;
	LfTransform rz;

	pos[0] = (gfloat)obj->x_pos * LF_WORLD_SCALE;
	pos[1] = -(gfloat)obj->y_pos * LF_WORLD_SCALE;
	pos[2] = (gfloat)obj->z_pos * LF_WORLD_SCALE;
	lf_transform_unity_trs(pos, none, NULL, out);

	lf_transform_rotation(0, -(gfloat)obj->resources.model_resource.x_rotation /
	                         LF_BLOCKS_ROTATION_DIVISOR, &rx);
	lf_transform_rotation(1, -(gfloat)obj->resources.model_resource.y_rotation /
	                         LF_BLOCKS_ROTATION_DIVISOR, &ry);
	lf_transform_rotation(2, -(gfloat)obj->resources.model_resource.z_rotation /
	                         LF_BLOCKS_ROTATION_DIVISOR, &rz);

	lf_transform_multiply(out, &rz, out);
	lf_transform_multiply(out, &rx, out);
	lf_transform_multiply(out, &ry, out);
}

static gboolean
add_model(
	LfScene            *scene,
	LfRdbBlock         *block,
	const LfRdbObject  *obj,
	const LfTransform  *origin,
	gboolean            starting_block,
	GError            **error
){
	const LfRdbModelReference *refs;
	guint n_refs;
	guint index;
	guint32 model_id;
	LfTransform local;
	LfTransform engine;
	g_autoptr(GrlMatrix) matrix = NULL;

	refs = lf_rdb_block_get_model_references(block, &n_refs);
	index = obj->resources.model_resource.model_index;
	if (index >= n_refs) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: model reference %u out of range",
		            lf_rdb_block_get_name(block), index);
		return FALSE;
	}

	model_id = refs[index].model_id_num;
	if (model_id == 0)
		return TRUE;
	if (model_id == LF_DUNGEON_EXIT_DOOR_MODEL && !starting_block)
		return TRUE;

	model_matrix(obj, &local);
	lf_transform_multiply(origin, &local, &local);
	lf_transform_from_unity(&local, &engine);
	matrix = lf_transform_to_grl(&engine);
	return lf_model_batch_add_model(lf_scene_get_models(scene), model_id, matrix, 0, error);
}

static gboolean
add_flat(
	LfScene            *scene,
	const LfRdbObject  *obj,
	const gfloat       *origin,
	gboolean            starting_block,
	GError            **error
){
	gint archive;
	gint record;
	gfloat engine[3];

	archive = obj->resources.flat_resource.texture_archive;
	record = obj->resources.flat_resource.texture_record;

	engine[0] = origin[0] + (gfloat)obj->x_pos * LF_WORLD_SCALE;
	engine[1] = origin[1] - (gfloat)obj->y_pos * LF_WORLD_SCALE;
	engine[2] = -(origin[2] + (gfloat)obj->z_pos * LF_WORLD_SCALE);

	/* editor flats are invisible markers in game */
	if (archive == LF_CLIMATE_ARCHIVE_EDITOR_FLATS) {
		/* DaggerfallDungeon.LayoutDungeon reads the start and enter markers of the
		 * starting block only; every other block's editor flats are inert */
		if (record == EDITOR_START_MARKER && starting_block)
			lf_scene_add_marker(scene, LF_SCENE_MARKER_START, engine);
		else if (record == EDITOR_ENTER_MARKER && starting_block)
			lf_scene_add_marker(scene, LF_SCENE_MARKER_ENTER, engine);
		return TRUE;
	}

	/* fixed treasure markers are replaced by loot piles later */
	if (archive == FIXED_TREASURE_ARCHIVE)
		return TRUE;

	if (archive == LF_CLIMATE_ARCHIVE_LIGHTS)
		lf_scene_add_marker(scene, LF_SCENE_MARKER_LIGHT, engine);

	return lf_scene_add_flat_centered(scene, (guint)archive, (guint)record, engine, error);
}

gboolean
lf_dungeon_builder_add_rdb(
	LfScene               *scene,
	LfRdbBlock            *block,
	gint                   block_x,
	gint                   block_z,
	gboolean               starting_block,
	const gint            *texture_table,
	const LfBuildOptions  *options,
	GError               **error
){
	LfBuildOptions defaults;
	LfTransform origin;
	gfloat origin_pos[3];
	const gfloat none[3] = { 0.0f, 0.0f, 0.0f };
	guint root;
	gint climate_offset;

	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(block != NULL, FALSE);

	if (options == NULL) {
		lf_build_options_init(&defaults);
		options = &defaults;
	}

	switch (options->climate) {
	case LF_CLIMATE_BASE_DESERT:
		climate_offset = 0;
		break;
	case LF_CLIMATE_BASE_MOUNTAIN:
		climate_offset = 100;
		break;
	case LF_CLIMATE_BASE_SWAMP:
		climate_offset = 400;
		break;
	case LF_CLIMATE_BASE_TEMPERATE:
	default:
		climate_offset = 300;
		break;
	}
	lf_model_batch_set_dungeon_textures(lf_scene_get_models(scene),
	                                    texture_table != NULL ? texture_table
	                                                          : default_texture_table,
	                                    climate_offset);

	/* DaggerfallDungeon.LayoutDungeon: block at (X, 0, Z) * RDBSide */
	origin_pos[0] = (gfloat)block_x * LF_RDB_SIDE;
	origin_pos[1] = 0.0f;
	origin_pos[2] = (gfloat)block_z * LF_RDB_SIDE;
	lf_transform_unity_trs(origin_pos, none, NULL, &origin);

	for (root = 0; root < lf_rdb_block_get_root_count(block); root++) {
		const LfRdbObject *objects;
		guint n;
		guint i;

		objects = lf_rdb_block_get_objects(block, root, &n);
		for (i = 0; i < n; i++) {
			gboolean ok;

			switch (objects[i].type) {
			case LF_RDB_RESOURCE_TYPE_MODEL:
				ok = add_model(scene, block, &objects[i], &origin, starting_block, error);
				break;
			case LF_RDB_RESOURCE_TYPE_FLAT:
				ok = add_flat(scene, &objects[i], origin_pos, starting_block, error);
				break;
			case LF_RDB_RESOURCE_TYPE_LIGHT: {
				gfloat engine[3];

				engine[0] = origin_pos[0] + (gfloat)objects[i].x_pos * LF_WORLD_SCALE;
				engine[1] = origin_pos[1] - (gfloat)objects[i].y_pos * LF_WORLD_SCALE;
				engine[2] = -(origin_pos[2] + (gfloat)objects[i].z_pos * LF_WORLD_SCALE);
				lf_scene_add_marker(scene, LF_SCENE_MARKER_LIGHT, engine);
				ok = TRUE;
				break;
			}
			default:
				ok = TRUE;
				break;
			}
			if (!ok)
				return FALSE;
		}
	}
	return TRUE;
}

gboolean
lf_dungeon_builder_build(
	LfScene               *scene,
	LfBlocksFile          *blocks,
	LfLocation            *location,
	const gint            *texture_table,
	const LfBuildOptions  *options,
	GError               **error
){
	const LfDungeonBlock *list;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), FALSE);
	g_return_val_if_fail(location != NULL, FALSE);

	list = lf_location_get_dungeon_blocks(location, &n);
	if (n == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s has no dungeon", lf_location_get_name(location));
		return FALSE;
	}

	for (i = 0; i < n; i++) {
		guint index;
		g_autoptr(LfRdbBlock) block = NULL;

		if (list[i].block_name == NULL ||
		    !lf_blocks_file_find_block(blocks, list[i].block_name, &index)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "%s: dungeon block %s not found in BLOCKS.BSA",
			            lf_location_get_name(location),
			            list[i].block_name != NULL ? list[i].block_name : "?");
			return FALSE;
		}

		block = lf_blocks_file_get_rdb(blocks, index, error);
		if (block == NULL)
			return FALSE;
		if (!lf_dungeon_builder_add_rdb(scene, block, list[i].x, list[i].z,
		                                list[i].is_starting_block, texture_table,
		                                options, error))
			return FALSE;
	}
	return TRUE;
}

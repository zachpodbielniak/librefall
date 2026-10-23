/*
 * lf-location-builder.c - lay out RMB city blocks and whole locations
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/Utility/RMBLayout.cs,
 * Internal/DaggerfallLocation.cs and MeshReader.GetSimpleGroundPlaneMesh.
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * All placement math is done in Unity space exactly as DFU writes it,
 * then converted once with lf_transform_from_unity() (models) or by
 * negating Z (points); see docs/world/coordinates.org.
 *
 * Scene geometry (M2, U2.2): every model and the ground plane also go
 * to the scene's collision sink, and every door face becomes an
 * LF_SCENE_OBJECT_KIND_STATIC_DOOR; building doors carry the
 * LfBuildingKey (layout x, layout y, record, door index) DFU builds with
 * BuildingDirectory.MakeBuildingKey (RMBLayout.CreateBaseGameObject).
 *
 * Lights (M4, U4.6; RMBLayout.AddLights / AddLight): every lit light flat
 * records a city light at the top of its billboard; #LfLighting switches
 * them with the city lights.  See docs/world/lighting.org.
 */

#include "librefall.h"
#include "formats/lf-mesh-private.h"
#include "world/lf-scene-geometry-private.h"
#include "world/lf-lighting-private.h"
#include "world/lf-location-builder-private.h"

#include <string.h>

/* RMBLayout offsets, Daggerfall units */
#define PROPS_OFFSET_Y          (-4.0f)
#define BLOCK_FLATS_OFFSET_Y    (-6.0f)
#define NATURE_FLATS_OFFSET_Y   (-2.0f)

/* DaggerfallGroundPlane */
#define GROUND_OFFSET           (-1.0f)
#define GROUND_TILE_SIZE        (256.0f)
#define GROUND_GRASS_RECORD     (8)
#define GROUND_MAX_RECORD       (56)

void
lf_build_options_init(LfBuildOptions *options)
{
	g_return_if_fail(options != NULL);

	options->climate = LF_CLIMATE_BASE_TEMPERATE;
	options->season = LF_CLIMATE_SEASON_SUMMER;
	options->nature = LF_CLIMATE_NATURE_TEMPERATE_WOODLAND;
	options->ground = TRUE;
	options->apply_climate = TRUE;
	options->location_name = NULL;
	options->building_tint = NULL;
	options->building_tint_data = NULL;
	options->exterior_mode = LF_DUNGEON_EXTERIOR_MODE_CLASSIC;
	options->from_ship = FALSE;
	options->replace_foreign_ground = FALSE;
}

void
lf_build_options_from_climate(
	LfBuildOptions          *options,
	const LfClimateSettings *settings,
	LfClimateSeason          season
){
	g_return_if_fail(options != NULL);
	g_return_if_fail(settings != NULL);

	lf_build_options_init(options);
	options->climate = lf_climate_base_from_offset((gint)settings->climate_type);
	options->nature = lf_climate_nature_from_archive(settings->nature_archive);
	options->season = season;
}

/* --- helpers --- */

/* Unity-space point (already scaled) -> engine point */
static void
unity_to_engine(
	const gfloat *unity,
	gfloat       *engine
){
	engine[0] = unity[0];
	engine[1] = unity[1];
	engine[2] = -unity[2];
}

/* RMB blocks hold at most 32 building records (BlocksFile) */
#define MAX_RECORDS (32)

/* record index of block props in load ids (buildings use their subrecord) */
#define PROPS_RECORD (0xffffu)

/*
 * BlockContext:
 * What load ids and building keys of one block need: the scope string
 * fed to lf_scene_object_make_load_id() (block name, prefixed with the
 * location when the whole location is built), the layout position, and
 * the running door index of every building record.
 */
typedef struct {
	const gchar *scope;
	gint         layout_x;
	gint         layout_y;
	guint        door_counters[MAX_RECORDS];
	guint        building_count;   /* the block's building records (M7) */
	const LfBuildOptions *options; /* gaps (G10): the building tint */
	gboolean     decorative;       /* no static doors, no editor markers
	                                * (lf_location_builder_add_rmb_at()) */
} BlockContext;

/* layout position and record packed into a load id record index */
static guint
load_record(
	const BlockContext *ctx,
	guint               record
){
	return (((guint)ctx->layout_x & 0xffu) << 24) | (((guint)ctx->layout_y & 0xffu) << 16) |
	       (record & 0xffffu);
}

/*
 * add_model:
 * Places a model whose Unity-space world matrix is @unity_world: drawn,
 * collided with, and its door faces turned into static doors.  Doors of
 * building record @record get its building key; props pass record 0
 * like DFU (RMBLayout.AddProps reads doors with record index 0).
 */
static gboolean
add_model(
	LfScene            *scene,
	BlockContext       *ctx,
	guint32             model_id,
	guint               record,
	guint               load_record_index,
	guint               model_index,
	const LfTransform  *unity_world,
	GError            **error
){
	g_autoptr(GError) failure = NULL;
	LfTransform engine;
	LfBuildingKey key;
	LfMesh *mesh;
	guint8 tint[3];
	gboolean tinted;

	/* gaps (G10): a wrecked building's models are drawn burnt (props, which
	 * pass the props record, never are) */
	tinted = FALSE;
	if (record < ctx->building_count && ctx->options != NULL && ctx->options->building_tint != NULL &&
	    ctx->options->location_name != NULL)
		tinted = ctx->options->building_tint(ctx->options->location_name, (guint)ctx->layout_x,
		                                     (guint)ctx->layout_y, record, tint,
		                                     ctx->options->building_tint_data);
	if (tinted)
		lf_model_batch_set_tint(lf_scene_get_models(scene), tint);
	lf_transform_from_unity(unity_world, &engine);
	mesh = lf_scene_geometry_add_static_model(scene, model_id, &engine, TRUE, &failure);
	if (tinted)
		lf_model_batch_set_tint(lf_scene_get_models(scene), NULL);
	if (mesh == NULL) {
		/* a mod's model no ARCH3D has is left out, not the town */
		if (lf_assets_skip_missing_model(lf_scene_get_assets(scene), model_id, failure))
			return TRUE;
		g_propagate_error(error, g_steal_pointer(&failure));
		return FALSE;
	}

	/* M8 (U8.8): RMBLayout's bulletin board model (DaggerfallBulletinBoard)
	 * is found again by its centre when the player activates it */
	if (model_id == LF_SCENE_BULLETIN_BOARD_MODEL_ID) {
		gfloat lo[3];
		gfloat hi[3];
		gfloat centre[3];
		gfloat at[3];
		guint k;

		lf_mesh_get_bounds(mesh, lo, hi);
		for (k = 0; k < 3; k++)
			centre[k] = (lo[k] + hi[k]) * 0.5f;
		lf_transform_apply(&engine, centre, at);
		lf_scene_add_marker(scene, LF_SCENE_MARKER_BULLETIN_BOARD, at);
	}

	key.block_x = (guint)ctx->layout_x;
	key.block_y = (guint)ctx->layout_y;
	key.record = record;
	key.door_index = 0;
	/* M7 (the render lane's finding): wall and gate blocks (WALLAA02)
	 * have door faces in records past the block's building records; DFU's
	 * PlayerActivate finds no building for them and does nothing, so
	 * they are no building doors here.  A decorative block (a World of
	 * Daggerfall farm) has no interiors to enter, so no doors at all */
	if (ctx->decorative)
		return TRUE;
	lf_scene_geometry_add_static_doors(scene, mesh, &engine, ctx->scope,
	                                   load_record(ctx, load_record_index),
	                                   (guint32)model_index << 8,
	                                   record < ctx->building_count ? &key : NULL,
	                                   &ctx->door_counters[record % MAX_RECORDS]);
	return TRUE;
}

/* scale vector of a model record: zero means 1 (RMBLayout.GetModelScaleVector) */
static void
model_scale(
	const LfRmbModelRecord *obj,
	gfloat                 *scale
){
	scale[0] = obj->x_scale == 0.0f ? 1.0f : obj->x_scale;
	scale[1] = obj->y_scale == 0.0f ? 1.0f : obj->y_scale;
	scale[2] = obj->z_scale == 0.0f ? 1.0f : obj->z_scale;
}

static void
model_rotation(
	const LfRmbModelRecord *obj,
	gfloat                 *euler
){
	euler[0] = -(gfloat)obj->x_rotation / LF_BLOCKS_ROTATION_DIVISOR;
	euler[1] = -(gfloat)obj->y_rotation / LF_BLOCKS_ROTATION_DIVISOR;
	euler[2] = -(gfloat)obj->z_rotation / LF_BLOCKS_ROTATION_DIVISOR;
}

/* --- models (RMBLayout.AddModels / AddProps) --- */

static gboolean
add_models(
	LfScene            *scene,
	LfRmbBlock         *block,
	BlockContext       *ctx,
	const LfTransform  *origin,
	GError            **error
){
	const LfRmbSubRecord *subs;
	guint n_subs;
	guint s;

	subs = lf_rmb_block_get_subrecords(block, &n_subs);
	for (s = 0; s < n_subs; s++) {
		const LfRmbModelRecord *models;
		gfloat sub_pos[3];
		gfloat sub_rot[3];
		LfTransform sub;
		guint n_models;
		guint m;

		sub_pos[0] = (gfloat)subs[s].x_pos * LF_WORLD_SCALE;
		sub_pos[1] = 0.0f;
		sub_pos[2] = (LF_BLOCKS_RMB_DIMENSION - (gfloat)subs[s].z_pos) * LF_WORLD_SCALE;
		sub_rot[0] = 0.0f;
		sub_rot[1] = -(gfloat)subs[s].y_rotation / LF_BLOCKS_ROTATION_DIVISOR;
		sub_rot[2] = 0.0f;
		lf_transform_unity_trs(sub_pos, sub_rot, NULL, &sub);
		lf_transform_multiply(origin, &sub, &sub);

		models = lf_rmb_block_get_models(block, s, LF_RMB_BLOCK_PART_EXTERIOR, &n_models);
		for (m = 0; m < n_models; m++) {
			gfloat pos[3];
			gfloat rot[3];
			gfloat scl[3];
			LfTransform local;

			pos[0] = (gfloat)models[m].x_pos * LF_WORLD_SCALE;
			pos[1] = -(gfloat)models[m].y_pos * LF_WORLD_SCALE;
			pos[2] = (gfloat)models[m].z_pos * LF_WORLD_SCALE;
			model_rotation(&models[m], rot);
			model_scale(&models[m], scl);
			lf_transform_unity_trs(pos, rot, scl, &local);
			lf_transform_multiply(&sub, &local, &local);

			if (!add_model(scene, ctx, models[m].model_id_num, s, s, m, &local, error))
				return FALSE;
		}
	}
	return TRUE;
}

static gboolean
add_props(
	LfScene            *scene,
	LfRmbBlock         *block,
	BlockContext       *ctx,
	const LfTransform  *origin,
	GError            **error
){
	const LfRmbModelRecord *props;
	guint n_props;
	guint i;

	props = lf_rmb_block_get_misc_models(block, &n_props);
	for (i = 0; i < n_props; i++) {
		gfloat pos[3];
		gfloat rot[3];
		gfloat scl[3];
		LfTransform local;

		pos[0] = (gfloat)props[i].x_pos * LF_WORLD_SCALE;
		pos[1] = (-(gfloat)props[i].y_pos + PROPS_OFFSET_Y) * LF_WORLD_SCALE;
		pos[2] = ((gfloat)props[i].z_pos + LF_BLOCKS_RMB_DIMENSION) * LF_WORLD_SCALE;
		model_rotation(&props[i], rot);
		model_scale(&props[i], scl);
		lf_transform_unity_trs(pos, rot, scl, &local);
		lf_transform_multiply(origin, &local, &local);

		if (!add_model(scene, ctx, props[i].model_id_num, 0, PROPS_RECORD, i, &local, error))
			return FALSE;
	}
	return TRUE;
}

/* --- flats (AddMiscBlockFlats, AddLights, AddExteriorBlockFlats, AddNatureFlats) --- */

/* TEXTURE.199 editor flat records (DFU MaterialReader.GetEditorFlatType) */
#define EDITOR_START_RECORD (10)
#define EDITOR_ENTER_RECORD (8)

/* start markers are eye-level points (the game lowers them to the feet) */
#define START_EYE_HEIGHT (1.8f)

static gboolean
place_flat(
	LfScene       *scene,
	guint          archive,
	guint          record,
	const gfloat  *unity,
	GError       **error
){
	gfloat engine[3];

	unity_to_engine(unity, engine);
	if (archive == LF_CLIMATE_ARCHIVE_LIGHTS) {
		LfSceneLight light;
		gfloat width;
		gfloat height;

		lf_scene_add_marker(scene, LF_SCENE_MARKER_LIGHT, engine);

		/* RMBLayout.AddLight: a city light at the top of the billboard
		 * (lit by LfLighting while the city lights are on) */
		if (lf_lighting_describe_flat(LF_LIGHTING_CONTEXT_EXTERIOR, (gint)record, &light) &&
		    lf_assets_get_billboard_size(lf_scene_get_assets(scene), archive, record,
		                                 &width, &height, NULL)) {
			memcpy(light.position, engine, sizeof(light.position));
			light.position[1] += height;
			light.load_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
			lf_scene_add_light(scene, &light);
		}
	}
	return lf_scene_add_flat(scene, archive, record, engine, error);
}

/*
 * nature_archive_of:
 * The location's nature archive, with an orange climate-map pixel's
 * subtropical set swapped to the Maquis archive.  @biomes NULL, or a
 * map pixel the wrappers do not have (-1), leaves the archive as the
 * climate named it.
 */
static guint
nature_archive_of(
	const LfBuildOptions *options,
	LfWodBiomes          *biomes,
	gint                  map_x,
	gint                  map_y
){
	gint archive;

	archive = lf_climate_get_nature_archive(options->nature, options->season);
	if (biomes == NULL)
		return (guint)archive;
	return (guint)lf_wod_biomes_swap_nature_archive(biomes, map_x, map_y, archive);
}

/*
 * swapped_archive:
 * A block-named archive after its winter variant, then the orange swap
 * when that result is subtropical nature.
 */
static guint
swapped_archive(
	guint        archive,
	LfWodBiomes *biomes,
	gint         map_x,
	gint         map_y
){
	if (biomes == NULL)
		return archive;
	return (guint)lf_wod_biomes_swap_nature_archive(biomes, map_x, map_y, (gint)archive);
}

/*
 * block_flat_archive:
 * pack-behaviours: a block-level flat of a nature set (a tree a block
 * places itself, as Beautiful Villages' blocks place TEXTURE.504's) takes
 * its set's winter variant in winter, as every other nature flat does;
 * the set itself stays the one the block names.  Anything else, and a
 * winter archive placed as such, is drawn as placed.
 */
static guint
block_flat_archive(
	gint                  archive,
	const LfBuildOptions *options
){
	LfClimateNature nature;

	if (archive < LF_CLIMATE_ARCHIVE_NATURE_FIRST || archive > LF_CLIMATE_ARCHIVE_NATURE_LAST)
		return (guint)archive;
	nature = lf_climate_nature_from_archive(archive);
	if (lf_climate_get_nature_archive(nature, LF_CLIMATE_SEASON_SUMMER) != archive)
		return (guint)archive;
	return (guint)lf_climate_get_nature_archive(nature, options->season);
}

static gboolean
add_flats(
	LfScene               *scene,
	LfRmbBlock            *block,
	const LfTransform     *origin,
	const LfBuildOptions  *options,
	gboolean               decorative,
	LfWodBiomes           *biomes,
	gint                   map_x,
	gint                   map_y,
	GError               **error
){
	const LfRmbFlatRecord *flats;
	const LfRmbSubRecord *subs;
	guint n_flats;
	guint n_subs;
	guint nature_archive;
	guint i;
	guint s;

	nature_archive = nature_archive_of(options, biomes, map_x, map_y);

	/* block-level flats, lights included (DFU adds lights as flats too) */
	flats = lf_rmb_block_get_misc_flats(block, &n_flats);
	for (i = 0; i < n_flats; i++) {
		gfloat pos[3];

		pos[0] = (gfloat)flats[i].x_pos * LF_WORLD_SCALE;
		pos[1] = (-(gfloat)flats[i].y_pos + BLOCK_FLATS_OFFSET_Y) * LF_WORLD_SCALE;
		pos[2] = ((gfloat)flats[i].z_pos + LF_BLOCKS_RMB_DIMENSION) * LF_WORLD_SCALE;
		lf_transform_apply(origin, pos, pos);

		/* editor flats are hidden markers (DFU: EditorFlatTypes, shown
		 * only with ShowEditorFlats); record 10 is a start marker and 8
		 * an enter marker, the town's own spawn points */
		if (flats[i].texture_archive == LF_CLIMATE_ARCHIVE_EDITOR_FLATS) {
			gfloat engine[3];

			if (decorative)
				continue;

			/* markers are eye-level points, like the fallback start */
			unity_to_engine(pos, engine);
			engine[1] += START_EYE_HEIGHT;
			if (flats[i].texture_record == EDITOR_START_RECORD)
				lf_scene_add_marker(scene, LF_SCENE_MARKER_START, engine);
			else if (flats[i].texture_record == EDITOR_ENTER_RECORD)
				lf_scene_add_marker(scene, LF_SCENE_MARKER_ENTER, engine);
			continue;
		}

		if (!place_flat(scene, swapped_archive(block_flat_archive(flats[i].texture_archive, options),
		                                     biomes, map_x, map_y),
		                (guint)flats[i].texture_record, pos, error))
			return FALSE;
	}

	/* building exterior flats, offset by the sub-record (unrotated) */
	subs = lf_rmb_block_get_subrecords(block, &n_subs);
	for (s = 0; s < n_subs; s++) {
		flats = lf_rmb_block_get_flats(block, s, LF_RMB_BLOCK_PART_EXTERIOR, &n_flats);
		for (i = 0; i < n_flats; i++) {
			gint archive;
			gfloat pos[3];

			archive = flats[i].texture_archive;
			if (archive == LF_CLIMATE_ARCHIVE_EDITOR_FLATS)
				continue;

			pos[0] = ((gfloat)flats[i].x_pos + (gfloat)subs[s].x_pos) * LF_WORLD_SCALE;
			pos[1] = (-(gfloat)flats[i].y_pos + BLOCK_FLATS_OFFSET_Y) * LF_WORLD_SCALE;
			pos[2] = ((gfloat)flats[i].z_pos + LF_BLOCKS_RMB_DIMENSION -
			          (gfloat)subs[s].z_pos) * LF_WORLD_SCALE;

			/* nature flats use the location's set.  DFU writes the
			 * nature offset to Z here, a typo; librefall applies it to
			 * Y as for every other nature flat */
			if (archive >= LF_CLIMATE_ARCHIVE_NATURE_FIRST &&
			    archive <= LF_CLIMATE_ARCHIVE_NATURE_LAST) {
				archive = (gint)nature_archive;
				pos[1] = NATURE_FLATS_OFFSET_Y * LF_WORLD_SCALE;
			}
			lf_transform_apply(origin, pos, pos);

			if (!place_flat(scene, (guint)archive, (guint)flats[i].texture_record, pos, error))
				return FALSE;
		}
	}
	return TRUE;
}

static gboolean
add_nature(
	LfScene               *scene,
	LfRmbBlock            *block,
	const LfTransform     *origin,
	const LfBuildOptions  *options,
	LfWodBiomes           *biomes,
	gint                   map_x,
	gint                   map_y,
	GError               **error
){
	const LfRmbGroundScenery *scenery;
	guint nature_archive;
	guint n;
	guint x;
	guint y;

	nature_archive = nature_archive_of(options, biomes, map_x, map_y);
	scenery = lf_rmb_block_get_ground_scenery(block, &n);
	if (n < LF_RMB_TILES_PER_BLOCK * LF_RMB_TILES_PER_BLOCK)
		return TRUE;

	for (y = 0; y < LF_RMB_TILES_PER_BLOCK; y++) {
		for (x = 0; x < LF_RMB_TILES_PER_BLOCK; x++) {
			const LfRmbGroundScenery *cell;
			gfloat pos[3];

			/* DFU GroundScenery[x, 15 - y]; record < 1 is empty or a marker */
			cell = &scenery[(LF_RMB_TILES_PER_BLOCK - 1 - y) * LF_RMB_TILES_PER_BLOCK + x];
			if (cell->texture_record < 1)
				continue;

			pos[0] = (gfloat)x * LF_RMB_TILE_SIDE;
			pos[1] = NATURE_FLATS_OFFSET_Y * LF_WORLD_SCALE;
			pos[2] = (gfloat)y * LF_RMB_TILE_SIDE + LF_RMB_TILE_SIDE;
			lf_transform_apply(origin, pos, pos);
			if (!place_flat(scene, nature_archive, (guint)cell->texture_record, pos, error))
				return FALSE;
		}
	}
	return TRUE;
}

/* --- ground (MeshReader.GetSimpleGroundPlaneMesh + tileset variants) --- */

/*
 * tile_uv:
 * UV of a tile corner for a rotate/flip variant.  DFU builds variants by
 * rotating 90 degrees counter-clockwise and/or flipping both axes; the
 * equivalent sampling of the source image is, in Unity texture space
 * (v up): rotate (u,v) <- (v, 1-u); flip (1-u, 1-v); both (1-v, u).
 * The result is converted to raylib's top-down V.
 */
static void
tile_uv(
	gboolean  rotated,
	gboolean  flipped,
	gfloat    u,
	gfloat    v,
	gfloat   *out_u,
	gfloat   *out_v
){
	gfloat su;
	gfloat sv;

	if (rotated && flipped) {
		su = 1.0f - v;
		sv = u;
	} else if (rotated) {
		su = v;
		sv = 1.0f - u;
	} else if (flipped) {
		su = 1.0f - u;
		sv = 1.0f - v;
	} else {
		su = u;
		sv = v;
	}
	*out_u = su;
	*out_v = 1.0f - sv;
}

static gboolean
add_ground(
	LfScene               *scene,
	LfRmbBlock            *block,
	const LfTransform     *origin,
	const LfBuildOptions  *options,
	GError               **error
){
	const LfRmbGroundTile *tiles;
	g_autoptr(LfMesh) mesh = NULL;
	LfTransform engine;
	guint archive;
	guint n;
	guint x;
	guint y;

	tiles = lf_rmb_block_get_ground_tiles(block, &n);
	if (n < LF_RMB_TILES_PER_BLOCK * LF_RMB_TILES_PER_BLOCK)
		return TRUE;

	archive = (guint)lf_climate_get_ground_archive(options->climate, options->season);
	mesh = lf_mesh_new(0, 0.0f);

	/* one quad per tile, built in Daggerfall space (Y down, 1 unit =
	 * 1/40 engine unit) so the model batch converts it like any model */
	for (y = 0; y < LF_RMB_TILES_PER_BLOCK; y++) {
		for (x = 0; x < LF_RMB_TILES_PER_BLOCK; x++) {
			const LfRmbGroundTile *tile;
			static const gfloat corner_u[4] = { 0, 1, 1, 0 };
			static const gfloat corner_v[4] = { 0, 0, 1, 1 };
			LfMeshPoint quad[4];
			guint record;
			guint w;
			guint h;
			guint c;

			tile = &tiles[(LF_RMB_TILES_PER_BLOCK - 1 - y) * LF_RMB_TILES_PER_BLOCK + x];
			record = (tile->texture_record >= 0 && tile->texture_record < GROUND_MAX_RECORD) ?
			         (guint)tile->texture_record : GROUND_GRASS_RECORD;
			/* a matched block from another climate keeps its shape and
			 * takes this climate's grass record */
			if (options->replace_foreign_ground)
				record = GROUND_GRASS_RECORD;
			if (!lf_assets_get_texture_size(lf_scene_get_assets(scene), archive, record,
			                                &w, &h, error))
				return FALSE;

			/* corners ordered so the fan (lf_mesh_triangulate_submesh)
			 * winds counter-clockwise around the up normal in engine
			 * space, i.e. the ground faces the sky */
			for (c = 0; c < 4; c++) {
				gfloat u;
				gfloat v;

				tile_uv(tile->is_rotated && record == (guint)tile->texture_record,
				        tile->is_flipped && record == (guint)tile->texture_record,
				        corner_u[c], corner_v[c], &u, &v);
				quad[c].x = ((gfloat)x + corner_u[c]) * GROUND_TILE_SIZE;
				quad[c].y = -GROUND_OFFSET;
				quad[c].z = ((gfloat)y + corner_v[c]) * GROUND_TILE_SIZE;
				quad[c].nx = 0.0f;
				quad[c].ny = -1.0f;
				quad[c].nz = 0.0f;
				quad[c].u = u * (gfloat)w;
				quad[c].v = v * (gfloat)h;
			}
			lf_mesh_add_face(mesh, lf_mesh_submesh_for_texture(mesh, archive, record), quad, 4);
		}
	}

	/* the ground plane sits at the block origin, Unity Z mapped to -Z
	 * (turned with a rotated block); it is walked on, so it collides too */
	lf_transform_from_unity(origin, &engine);
	return lf_scene_geometry_add_static_mesh(scene, mesh, 0, &engine, TRUE, error);
}

/* --- public --- */

/*
 * add_rmb:
 * lf_location_builder_add_rmb() with the load id scope chosen by the
 * caller (the block name alone, or prefixed with the location).
 */
static gboolean
add_rmb(
	LfScene               *scene,
	LfRmbBlock            *block,
	gint                   layout_x,
	gint                   layout_y,
	const LfTransform     *placed,
	guint                  flags,
	const LfBuildOptions  *options,
	const gchar           *scope,
	LfWodBiomes           *biomes,
	gint                   map_x,
	gint                   map_y,
	GError               **error
){
	LfBuildOptions defaults;
	LfTransform origin;
	BlockContext ctx;
	gfloat origin_pos[3];
	const gfloat no_rotation[3] = { 0.0f, 0.0f, 0.0f };

	if (options == NULL) {
		lf_build_options_init(&defaults);
		options = &defaults;
	}

	lf_model_batch_set_climate(lf_scene_get_models(scene), options->apply_climate,
	                           options->climate, options->season);

	/* DaggerfallLocation.LayoutLocation: block (x, y) at (x, 0, y) * RMBSide,
	 * unless the caller placed the block itself (Unity space) */
	if (placed != NULL) {
		origin = *placed;
	} else {
		origin_pos[0] = (gfloat)layout_x * LF_RMB_SIDE;
		origin_pos[1] = 0.0f;
		origin_pos[2] = (gfloat)layout_y * LF_RMB_SIDE;
		lf_transform_unity_trs(origin_pos, no_rotation, NULL, &origin);
	}

	memset(&ctx, 0, sizeof(ctx));
	ctx.scope = scope;
	ctx.layout_x = layout_x;
	ctx.layout_y = layout_y;
	ctx.options = options;
	ctx.decorative = (flags & LF_RMB_PLACE_DOORS) == 0;
	(void)lf_rmb_block_get_subrecords(block, &ctx.building_count);

	if (!add_models(scene, block, &ctx, &origin, error))
		return FALSE;
	if (!add_props(scene, block, &ctx, &origin, error))
		return FALSE;
	if (!add_flats(scene, block, &origin, options, (flags & LF_RMB_PLACE_MARKERS) == 0,
	               biomes, map_x, map_y, error))
		return FALSE;
	if (!add_nature(scene, block, &origin, options, biomes, map_x, map_y, error))
		return FALSE;
	if (options->ground && !add_ground(scene, block, &origin, options, error))
		return FALSE;
	/* pack-behaviours: the block's crop fields, once its models stand */
	(void)lf_scene_geometry_lay_crop_fields(scene);
	return TRUE;
}

gboolean
lf_location_builder_add_rmb(
	LfScene               *scene,
	LfRmbBlock            *block,
	gint                   layout_x,
	gint                   layout_y,
	const LfBuildOptions  *options,
	GError               **error
){
	const gchar *name;

	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(block != NULL, FALSE);

	name = lf_rmb_block_get_name(block);
	return add_rmb(scene, block, layout_x, layout_y, NULL, LF_RMB_PLACE_DOORS | LF_RMB_PLACE_MARKERS,
	               options, name != NULL ? name : "RMB", NULL, -1, -1, error);
}

gboolean
lf_location_builder_add_rmb_at(
	LfScene               *scene,
	LfRmbBlock            *block,
	const LfTransform     *unity_origin,
	const gchar           *scope,
	gboolean               decorative,
	const LfBuildOptions  *options,
	GError               **error
){
	const gchar *name;

	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(block != NULL, FALSE);
	g_return_val_if_fail(unity_origin != NULL, FALSE);

	name = lf_rmb_block_get_name(block);
	if (scope == NULL)
		scope = name != NULL ? name : "RMB";
	return add_rmb(scene, block, 0, 0, unity_origin,
	               decorative ? 0u : LF_RMB_PLACE_DOORS | LF_RMB_PLACE_MARKERS, options, scope,
	               NULL, -1, -1, error);
}

gboolean
lf_location_builder_add_rmb_placed(
	LfScene               *scene,
	LfRmbBlock            *block,
	const LfTransform     *unity_origin,
	const gchar           *scope,
	guint                  flags,
	const LfBuildOptions  *options,
	GError               **error
){
	const gchar *name;

	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(block != NULL, FALSE);
	g_return_val_if_fail(unity_origin != NULL, FALSE);

	name = lf_rmb_block_get_name(block);
	if (scope == NULL)
		scope = name != NULL ? name : "RMB";
	return add_rmb(scene, block, 0, 0, unity_origin, flags, options, scope, NULL, -1, -1, error);
}

gboolean
lf_location_builder_build(
	LfScene               *scene,
	LfBlocksFile          *blocks,
	LfLocation            *location,
	const LfBuildOptions  *options,
	GError               **error
){
	guint width;
	guint height;
	guint x;
	guint y;
	gfloat centre[3];
	guint starts_before;
	LfBuildOptions scoped;
	LfAssets *assets;
	LfVfs *vfs;
	LfWodBiomes *biomes;
	const LfLocationSummary *summary;
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), FALSE);
	g_return_val_if_fail(location != NULL, FALSE);

	starts_before = lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START);

	/* gaps (G10): the blocks learn the location's name for the building tint */
	if (options != NULL && options->building_tint != NULL) {
		scoped = *options;
		scoped.location_name = lf_location_get_name(location);
		options = &scoped;
	}

	width = lf_location_get_width(location);
	height = lf_location_get_height(location);
	if (width == 0 || height == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s has no exterior blocks", lf_location_get_name(location));
		return FALSE;
	}

	/* orange pixels swap a location's 501 nature, including RMB flats.
	 * The public single-block adds pass no pixel and do not swap. */
	assets = lf_scene_get_assets(scene);
	vfs = assets != NULL ? lf_assets_get_vfs(assets) : NULL;
	biomes = vfs != NULL ? lf_wod_biomes_get_for_vfs(vfs) : NULL;
	summary = lf_location_get_summary(location);
	map_x = summary != NULL ? summary->map_pixel_x : -1;
	map_y = summary != NULL ? summary->map_pixel_y : -1;

	for (y = 0; y < height; y++) {
		for (x = 0; x < width; x++) {
			g_autoptr(LfRmbBlock) block = NULL;
			g_autofree gchar *scope = NULL;
			const gchar *block_name;
			LfBuildOptions block_options;
			const LfBuildOptions *use;
			LfDungeonExteriorMode mode;
			LfClimateBase climate;
			gboolean from_ship;
			gboolean replace_ground;

			/* M23: classic keeps the map's block; matched may swap or hide it */
			mode = options != NULL ? options->exterior_mode : LF_DUNGEON_EXTERIOR_MODE_CLASSIC;
			climate = options != NULL ? options->climate : LF_CLIMATE_BASE_TEMPERATE;
			from_ship = options != NULL && options->from_ship;
			replace_ground = FALSE;
			if (!lf_dungeon_exteriors_take_block(blocks, location, x, y, mode, climate, from_ship,
			                                     &block, &replace_ground, error))
				return FALSE;
			if (block == NULL)
				continue;

			use = options;
			if (replace_ground) {
				if (options != NULL)
					block_options = *options;
				else
					lf_build_options_init(&block_options);
				block_options.replace_foreign_ground = TRUE;
				use = &block_options;
			}

			block_name = lf_rmb_block_get_name(block);
			/* the same block appears in many locations: the location
			 * scopes the load ids so streamed neighbours never share one */
			scope = g_strdup_printf("%u:%u:%s", lf_location_get_region_index(location),
			                        lf_location_get_location_index(location),
			                        block_name != NULL ? block_name : "RMB");
			if (!add_rmb(scene, block, (gint)x, (gint)y, NULL, LF_RMB_PLACE_DOORS | LF_RMB_PLACE_MARKERS,
			             use, scope, biomes, map_x, map_y, error))
				return FALSE;
		}
	}

	/*
	 * Towns carry their own start markers (block editor flats 199.10,
	 * added above); lf_scene_get_start() picks the most central.  Only
	 * without any does librefall fall back to DFU's
	 * PositionPlayerToLocation spot: centred on the south edge (engine
	 * +Z, north is -Z), a tenth of a block outside (buildings can touch
	 * the block edge).  DFU picks the edge at random; a fixed edge keeps
	 * starts reproducible.
	 */
	if (lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START) == starts_before) {
		centre[0] = (gfloat)width * LF_RMB_SIDE / 2.0f;
		centre[1] = START_EYE_HEIGHT;
		centre[2] = LF_RMB_SIDE * 0.1f;
		lf_scene_add_marker(scene, LF_SCENE_MARKER_START, centre);
	}
	return TRUE;
}

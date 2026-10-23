/*
 * lf-scene-geometry.c - collision, static doors and scene objects for the builders
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Door detection and static door records ported from Daggerfall Unity,
 * Assets/Scripts/MeshReader.cs (LoadVertices) and
 * Utility/GameObjectHelper.cs (GetStaticDoors).
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * Every helper converts points with lf_coords_df_to_engine() and places
 * them with the engine transform the builder hands to the model batch,
 * so collision, door triggers and drawn geometry always line up.
 */

#include "librefall.h"
#include "world/lf-scene-private.h"
#include "world/lf-scene-geometry-private.h"
#include "formats/lf-mesh-private.h"
#include "mod/lf-dfmod-private.h"

#include <math.h>
#include <string.h>

/* MeshReader.LoadVertices door archives */
#define DOORS_BUILDING          (74)
#define DOORS_DUNGEON_ENTER     (56)
#define DOORS_DUNGEON_RUIN      (331)
#define DOORS_SCOURG_EXTERIOR   (156)
#define DOORS_DUNGEON_EXIT      (95)

guint32
lf_scene_geometry_model_tag(guint32 model_id)
{
	return model_id == LF_SCENE_GEOMETRY_LADDER_MODEL ? LF_COLLISION_TAG_LADDER
	                                                  : LF_COLLISION_TAG_STATIC;
}

gboolean
lf_scene_geometry_door_type(
	guint             archive,
	guint             record,
	LfStaticDoorType *type
){
	guint base;

	base = archive;
	if (base > 100 && base != DOORS_DUNGEON_RUIN && base != DOORS_SCOURG_EXTERIOR)
		base = archive - (archive / 100) * 100;

	switch (base) {
	case DOORS_BUILDING:
		*type = LF_STATIC_DOOR_TYPE_BUILDING;
		return TRUE;
	case DOORS_DUNGEON_ENTER:
		*type = LF_STATIC_DOOR_TYPE_DUNGEON_ENTRANCE;
		return TRUE;
	case DOORS_DUNGEON_RUIN:
		*type = LF_STATIC_DOOR_TYPE_DUNGEON_ENTRANCE;
		return record > 0;
	case DOORS_DUNGEON_EXIT:
		*type = LF_STATIC_DOOR_TYPE_DUNGEON_EXIT;
		return TRUE;
	default:
		return FALSE;
	}
}

/* a field cannot walk forever if a setting makes the spacing tiny */
#define LF_CROP_FIELD_MAX_STEPS (256)

/* the winter picture of an RMB crop field (not DET's snowy plant) */
#define LF_CROP_WINTER_ARCHIVE (511u)
#define LF_CROP_WINTER_RECORD  (22u)

/*
 * crop_density:
 * The RMB Resource Pack's CropDensity ("Sets the density of crops in
 * cropfields", 1 .. 10, published default 6).  No bundle and no key
 * both use 6: that is the value the pack ships, not a factor of 1.
 * The player's value from the settings window applies to every field
 * laid after the change.
 */
gfloat
lf_scene_geometry_crop_density(const gchar *settings_mod)
{
	g_autoptr(LfDfmod) pack = NULL;
	LfModSetting *setting;
	GVariant *fallback;
	gdouble value;
	gdouble base;

	value = 6.0;
	if (settings_mod != NULL) {
		pack = lf_dfmod_lookup(settings_mod);
		setting = pack != NULL ? lf_dfmod_find_setting(pack, NULL, "CropDensity") : NULL;
		if (setting != NULL &&
		    (lf_mod_setting_get_kind(setting) == LF_MOD_SETTING_KIND_INT ||
		     lf_mod_setting_get_kind(setting) == LF_MOD_SETTING_KIND_FLOAT)) {
			fallback = lf_mod_setting_get_default(setting);
			if (g_variant_is_of_type(fallback, G_VARIANT_TYPE_INT64))
				base = (gdouble)g_variant_get_int64(fallback);
			else if (g_variant_is_of_type(fallback, G_VARIANT_TYPE_DOUBLE))
				base = g_variant_get_double(fallback);
			else
				base = 6.0;
			value = lf_dfmod_get_setting_double(pack, NULL, "CropDensity", base);
		}
	}
	if (!(value > 0.0))
		value = 6.0;
	return (gfloat)CLAMP(value, 1.0, 10.0);
}

/*
 * The climate's records in TEXTURE.301.  initialTextureRecord 0 draws
 * the pair; any other value draws only the second, except desert and
 * desert2 which have one record.  Winter (not desert, desert2 or
 * subtropical) draws 511/22 on top.  FALSE when the scene has no
 * climate: the caller keeps the component's own texture.
 */
gboolean
lf_scene_geometry_crop_records(
	gint      climate,
	guint     initial_record,
	guint    *archive,
	guint    *records,
	guint    *n_records,
	gboolean *winter_plant
){
	gboolean pair;

	g_return_val_if_fail(archive != NULL, FALSE);
	g_return_val_if_fail(records != NULL, FALSE);
	g_return_val_if_fail(n_records != NULL, FALSE);

	if (climate < 223 || climate > 232)
		return FALSE;
	*archive = 301;
	if (winter_plant != NULL)
		*winter_plant = climate != 224 && climate != 225 && climate != 229;
	pair = initial_record == 0;
	switch (climate) {
	case 226: /* mountain */
		records[0] = pair ? 0u : 1u;
		records[1] = 1;
		*n_records = pair ? 2u : 1u;
		break;
	case 224: /* desert */
		records[0] = 2;
		*n_records = 1;
		break;
	case 225: /* desert2 */
		records[0] = 20;
		*n_records = 1;
		break;
	case 229: /* subtropical */
		records[0] = pair ? 3u : 4u;
		records[1] = 4;
		*n_records = pair ? 2u : 1u;
		break;
	case 227: /* rainforest */
	case 228: /* swamp */
		records[0] = pair ? 7u : 8u;
		records[1] = 8;
		*n_records = pair ? 2u : 1u;
		break;
	default: /* temperate: woodlands, ocean, haunted, mountain woods */
		records[0] = pair ? 19u : 21u;
		records[1] = 21;
		*n_records = pair ? 2u : 1u;
		break;
	}
	return TRUE;
}

/*
 * lay_crop_field:
 * The RMB Resource Pack's RMBCropBillboardBatch.  Spacing is
 * 1 / (gridDensity * CropDensity * 0.1).  The grid runs from
 * -(int)range/2 to +(int)range/2 inclusive, stepping by that spacing.
 * Noise is ±noiseAmount metres (a stable hash; the pack's random is
 * global and is not reproduced).  A crop within the overlap radius of
 * a compact model already placed is left out.  The quads are scenery:
 * they are not harvestable.  With a climate set, the texture is the
 * climate's TEXTURE.301 record, and winter (outside the hot climates)
 * draws 511/22.
 */
static guint
lay_crop_field(
	LfScene               *scene,
	const LfMeshCropBatch *batch,
	const LfTransform     *engine
){
	gfloat density;
	gfloat spacing;
	gfloat half[2];
	gfloat x;
	gfloat z;
	guint placed;
	guint left_out;
	guint32 salt;
	guint k;
	gint sx;
	gint sz;
	guint archive;
	guint records[2];
	guint n_records;
	gboolean winter_plant;
	gint climate;

	density = lf_scene_geometry_crop_density(batch->settings_mod);
	if (!(batch->density > 0.0f))
		return 0;
	spacing = 1.0f / (batch->density * density * 0.1f);
	if (!(spacing > 1e-4f))
		return 0;
	half[0] = (gfloat)((gint)batch->range[0] / 2);
	half[1] = (gfloat)((gint)batch->range[1] / 2);
	climate = lf_scene_get_rmb_climate(scene);
	winter_plant = FALSE;
	if (!lf_scene_geometry_crop_records(climate, batch->record, &archive, records, &n_records,
	                                    &winter_plant)) {
		archive = batch->archive;
		records[0] = batch->record;
		n_records = 1;
		winter_plant = FALSE;
	}
	/* the field's salt: where it stands, to the centimetre */
	salt = 2166136261u;
	for (k = 0; k < 3; k++) {
		salt ^= (guint32)lrintf(engine->m[12 + k] * 100.0f);
		salt *= 16777619u;
	}
	placed = 0;
	left_out = 0;
	sx = 0;
	x = -half[0];
	while (x <= half[0] + 1e-3f && sx < LF_CROP_FIELD_MAX_STEPS) {
		sz = 0;
		z = -half[1];
		while (z <= half[1] + 1e-3f && sz < LF_CROP_FIELD_MAX_STEPS) {
			g_autoptr(GError) error = NULL;
			gfloat local[3];
			gfloat at[3];
			guint32 h;
			gfloat jx;
			gfloat jz;
			guint p;
			guint rec;
			guint index;
			gboolean clear;

			/* ±noiseAmount metres, from a hash of the cell */
			h = salt ^ ((guint32)sx * 73856093u) ^ ((guint32)sz * 19349663u);
			h ^= h >> 13;
			h *= 0x5bd1e995u;
			h ^= h >> 15;
			jx = ((gfloat)(h & 0xffffu) / 65535.0f * 2.0f - 1.0f) * batch->noise;
			jz = ((gfloat)((h >> 16) & 0xffffu) / 65535.0f * 2.0f - 1.0f) * batch->noise;
			local[0] = x + jx;
			local[1] = 0.0f;
			local[2] = -(z + jz);
			lf_transform_apply(engine, local, at);

			/* the overlap check against the models already standing */
			clear = TRUE;
			for (p = 0; batch->overlap > 0.0f && p < lf_scene_get_placement_count(scene) && clear; p++) {
				gfloat centre[3];
				gfloat radius;
				gfloat dx;
				gfloat dz;

				/* long models (fences, walls) do not clear a circle round
				 * their middle: only compact ones (a house, a well) count */
				if (!lf_scene_get_placement(scene, p, NULL, centre, &radius) ||
				    radius > LF_CROP_FIELD_MAX_CLEAR || radius < 0.01f)
					continue;   /* (a model drawing nothing: the field itself) */
				dx = centre[0] - at[0];
				dz = centre[2] - at[2];
				clear = dx * dx + dz * dz > (radius + batch->overlap) * (radius + batch->overlap);
			}
			if (!clear) {
				left_out++;
			} else {
				/* one record, or a stable pick among the climate's pair */
				rec = records[n_records <= 1 ? 0 : (h % n_records)];
				index = lf_scene_get_flat_count(scene);
				if (!lf_scene_add_flat(scene, archive, rec, at, &error)) {
					g_debug("crop field: TEXTURE.%03u %u: %s; the field stops", archive, rec,
					        error->message);
					return placed;
				}
				/* a plain quad: the harvest does not pick it */
				lf_scene_set_flat_scenery(scene, index, TRUE);
				if (winter_plant)
					lf_scene_set_flat_seasonal_look(scene, index, LF_WORLD_SEASON_WINTER,
					                                LF_CROP_WINTER_ARCHIVE, LF_CROP_WINTER_RECORD);
				placed++;
			}
			z += spacing;
			sz++;
		}
		x += spacing;
		sx++;
	}
	g_debug("crop field: %u crop(s) of TEXTURE.%03u laid, %u left out beside models", placed,
	        archive, left_out);
	return placed;
}

guint
lf_scene_geometry_lay_crop_fields(LfScene *scene)
{
	LfMeshCropBatch batch;
	LfTransform engine;
	guint placed;

	placed = 0;
	while (lf_scene_take_crop_field(scene, &batch, &engine))
		placed += lay_crop_field(scene, &batch, &engine);
	return placed;
}

gboolean
lf_scene_geometry_add_static_mesh(
	LfScene            *scene,
	LfMesh             *mesh,
	guint32             model_id,
	const LfTransform  *engine,
	gboolean            collide,
	GError            **error
){
	g_autoptr(GrlMatrix) matrix = NULL;
	gboolean winter_only;

	/* pack-behaviours: a prefab that exists in winter only is a model of
	 * its own (hidden out of winter, never colliding) with switchable
	 * particle systems, not part of the static batch */
	winter_only = lf_mesh_get_winter_only(mesh);
	if (winter_only) {
		if (lf_mesh_get_triangle_count(mesh) > 0) {
			gint prop;

			prop = lf_scene_add_model_mesh(scene, mesh, engine, FALSE, error);
			if (prop < 0)
				return FALSE;
			lf_scene_add_winter_only(scene, prop, -1);
		}
	} else {
		/* the batch validates textures first and adds nothing on failure;
		 * collision is appended only after it succeeded */
		matrix = lf_transform_to_grl(engine);
		if (!lf_model_batch_add_mesh(lf_scene_get_models(scene), mesh, matrix, 0, error))
			return FALSE;
		if (collide)
			lf_collision_geometry_append_mesh(lf_scene_get_collision_geometry(scene), mesh,
			                                  engine, lf_scene_geometry_model_tag(model_id));
	}
	/* pack gaps: a mod prefab's particle systems stand with it */
	if (lf_mesh_get_particles(mesh) != NULL) {
		GPtrArray *defs;
		guint i;

		defs = lf_mesh_get_particles(mesh);
		for (i = 0; i < defs->len; i++) {
			guint emitter;

			emitter = lf_scene_add_particles(scene, (LfParticleFxDef *)g_ptr_array_index(defs, i), engine);
			if (winter_only)
				lf_scene_add_winter_only(scene, -1, (gint)emitter);
		}
	}
	/* pack-behaviours: a crop field lays its billboards once the block's
	 * models stand (lf_scene_geometry_lay_crop_fields()), so its overlap
	 * check sees them all */
	if (lf_mesh_get_crop_batch(mesh) != NULL)
		lf_scene_add_crop_field(scene, lf_mesh_get_crop_batch(mesh), engine);
	/* pack-finish: a mod prefab's turning parts stand with it */
	if (lf_mesh_get_spinners(mesh) != NULL) {
		GPtrArray *spinners;
		guint i;

		spinners = lf_mesh_get_spinners(mesh);
		for (i = 0; i < spinners->len; i++)
			(void)lf_scene_add_spinner(scene, (LfMeshSpinner *)g_ptr_array_index(spinners, i), engine);
	}
	/* M13 (U13.9): where the model stands, for the searchables */
	if (model_id != 0) {
		gfloat lo[3];
		gfloat hi[3];
		gfloat centre[3];
		gfloat at[3];
		gfloat a[3];
		gfloat b[3];
		guint k;

		lf_mesh_get_bounds(mesh, lo, hi);
		for (k = 0; k < 3; k++)
			centre[k] = (lo[k] + hi[k]) * 0.5f;
		lf_transform_apply(engine, centre, at);
		lf_transform_apply(engine, lo, a);
		lf_transform_apply(engine, hi, b);
		lf_scene_add_placement(scene, model_id, at,
		                       0.5f * sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2])));
	}
	return TRUE;
}

LfMesh *
lf_scene_geometry_add_static_model(
	LfScene            *scene,
	guint32             model_id,
	const LfTransform  *engine,
	gboolean            collide,
	GError            **error
){
	LfMesh *mesh;

	mesh = lf_assets_get_mesh(lf_scene_get_assets(scene), model_id, error);
	if (mesh == NULL)
		return NULL;
	if (!lf_scene_geometry_add_static_mesh(scene, mesh, model_id, engine, collide, error))
		return NULL;
	return mesh;
}

LfSceneObject *
lf_scene_geometry_new_model_object(
	LfScene            *scene,
	LfSceneObjectKind   kind,
	guint32             model_id,
	guint64             load_id,
	const LfTransform  *engine,
	GError            **error
){
	LfCollisionGeometry *collision;
	LfSceneObject *object;
	gfloat min[3];
	gfloat max[3];

	collision = lf_scene_get_model_collision(scene, model_id, error);
	if (collision == NULL)
		return NULL;

	object = lf_scene_object_new(kind, model_id, load_id, engine);
	lf_scene_object_set_collision(object, collision);

	/* model-space bounds: the collision triangles are exactly the drawn
	 * model in engine axes; an empty model keeps a zero box */
	lf_collision_geometry_get_bounds(collision, min, max);
	lf_scene_object_set_local_bounds(object, min, max);
	return object;
}

/*
 * door_from_face:
 * GameObjectHelper.GetStaticDoors on one face (points p0 .. pn-1, n >= 3)
 * in engine model space.  DFU computes in Unity space, which differs by
 * the Z mirror S: centre and size carry over directly, and since
 * cross (S a, S b) = -S cross (a, b), the engine normal is the negated
 * engine cross product.  The trigger box spans every face point.
 */
static void
door_from_face(
	const LfMeshPoint       *pts,
	guint                    n,
	LfSceneObjectStaticDoor *door,
	gfloat                  *box_min,
	gfloat                  *box_max
){
	gfloat v[3][3];
	gfloat u[3];
	gfloat w[3];
	gfloat c[3];
	gfloat len;
	guint i;
	guint k;

	for (i = 0; i < 3; i++) {
		gfloat df[3];

		df[0] = pts[i].x;
		df[1] = pts[i].y;
		df[2] = pts[i].z;
		lf_coords_df_to_engine(df, v[i]);
	}

	for (k = 0; k < 3; k++) {
		door->centre[k] = (v[0][k] + v[2][k]) / 2.0f;
		door->size[k] = fabsf(v[2][k] - v[0][k]);
		u[k] = v[0][k] - v[2][k];
		w[k] = v[0][k] - v[1][k];
	}
	c[0] = u[1] * w[2] - u[2] * w[1];
	c[1] = u[2] * w[0] - u[0] * w[2];
	c[2] = u[0] * w[1] - u[1] * w[0];
	len = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
	for (k = 0; k < 3; k++)
		door->normal[k] = len > 0.0f ? -c[k] / len : 0.0f;

	/* --- trigger volume: the face's box, at least the trigger depth --- */
	for (i = 0; i < n; i++) {
		gfloat df[3];
		gfloat e[3];

		df[0] = pts[i].x;
		df[1] = pts[i].y;
		df[2] = pts[i].z;
		lf_coords_df_to_engine(df, e);
		for (k = 0; k < 3; k++) {
			if (i == 0 || e[k] < box_min[k])
				box_min[k] = e[k];
			if (i == 0 || e[k] > box_max[k])
				box_max[k] = e[k];
		}
	}
	for (k = 0; k < 3; k++) {
		gfloat pad;

		pad = (LF_SCENE_GEOMETRY_DOOR_TRIGGER_DEPTH - (box_max[k] - box_min[k])) / 2.0f;
		if (pad > 0.0f) {
			box_min[k] -= pad;
			box_max[k] += pad;
		}
	}
}

/*
 * add_custom_door:
 * CustomDoor.InitDoors() (Daggerfall Unity, MIT; TheLacus, Hazelnut):
 * one static door of the trigger box (centre,
 * size and normal in engine model space, lf_mesh_get_custom_doors()); a
 * building door takes the building's key, a linked one (StaticDoorCopied)
 * the index of the classic door it copies.
 */
static gboolean
add_custom_door(
	LfScene                *scene,
	const LfMeshCustomDoor *custom,
	const LfTransform      *engine,
	const gchar            *scope,
	guint                   record_index,
	guint32                 offset,
	const LfBuildingKey    *key,
	guint                  *door_counter
){
	g_autoptr(LfSceneObject) object = NULL;
	LfSceneObjectStaticDoor door;
	gfloat box_min[3];
	gfloat box_max[3];
	guint k;

	memset(&door, 0, sizeof(door));
	door.type = custom->type;
	for (k = 0; k < 3; k++) {
		gfloat half;

		door.centre[k] = custom->centre[k];
		/* InitDoorsInterior(): an interior's door faces the other way */
		door.normal[k] = key != NULL ? custom->normal[k] : -custom->normal[k];
		door.size[k] = custom->size[k];
		half = MAX(custom->size[k], LF_SCENE_GEOMETRY_DOOR_TRIGGER_DEPTH) * 0.5f;
		box_min[k] = custom->centre[k] - half;
		box_max[k] = custom->centre[k] + half;
	}
	object = lf_scene_object_new(LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0,
	                             lf_scene_object_make_load_id(scope, record_index, offset), engine);
	lf_scene_object_set_static_door(object, &door);
	lf_scene_object_set_local_bounds(object, box_min, box_max);
	if (key != NULL && custom->type == LF_STATIC_DOOR_TYPE_BUILDING) {
		LfBuildingKey with_index;

		with_index = *key;
		if (custom->copied >= 0)
			with_index.door_index = (guint)custom->copied;
		else
			with_index.door_index = door_counter != NULL ? (*door_counter)++ : 0;
		lf_scene_object_set_building(object, &with_index);
	}
	lf_scene_add_object(scene, object);
	return TRUE;
}

guint
lf_scene_geometry_add_static_doors(
	LfScene             *scene,
	LfMesh              *mesh,
	const LfTransform   *engine,
	const gchar         *scope,
	guint                record_index,
	guint32              offset_base,
	const LfBuildingKey *key,
	guint               *door_counter
){
	GArray *custom;
	gboolean classic;
	guint added;
	guint s;

	/* pack gaps: a replacement's CustomDoors (RMBLayout: they come
	 * besides the classic doors unless one of them switches those off) */
	custom = lf_mesh_get_custom_doors(mesh);
	classic = TRUE;
	for (s = 0; custom != NULL && s < custom->len; s++)
		if (g_array_index(custom, LfMeshCustomDoor, s).disable_classic)
			classic = FALSE;

	/* doors are the original model's door faces, even when a mod
	 * replaced its look (DFU keeps the original's doors too) */
	mesh = lf_mesh_get_original(mesh);
	added = 0;
	for (s = 0; classic && s < lf_mesh_get_submesh_count(mesh); s++) {
		const LfMeshPoint *pts;
		const guint *faces;
		LfStaticDoorType type;
		guint archive;
		guint record;
		guint n_points;
		guint n_faces;
		guint first;
		guint f;

		lf_mesh_get_submesh_texture(mesh, s, &archive, &record);
		if (!lf_scene_geometry_door_type(archive, record, &type))
			continue;

		/* MeshReader: every face (plane) of a door submesh is one door */
		pts = lf_mesh_get_submesh_points(mesh, s, &n_points);
		faces = lf_mesh_get_submesh_faces(mesh, s, &n_faces);
		first = 0;
		for (f = 0; f < n_faces; f++) {
			g_autoptr(LfSceneObject) object = NULL;
			LfSceneObjectStaticDoor door;
			gfloat box_min[3];
			gfloat box_max[3];
			guint64 load_id;

			if (faces[f] < 3 || first + faces[f] > n_points || added >= 256) {
				first += faces[f];
				continue;
			}

			door.type = type;
			door_from_face(&pts[first], faces[f], &door, box_min, box_max);
			first += faces[f];

			load_id = lf_scene_object_make_load_id(scope, record_index, offset_base + added);
			object = lf_scene_object_new(LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0, load_id, engine);
			lf_scene_object_set_static_door(object, &door);
			lf_scene_object_set_local_bounds(object, box_min, box_max);

			if (key != NULL && type == LF_STATIC_DOOR_TYPE_BUILDING) {
				LfBuildingKey with_index;

				with_index = *key;
				with_index.door_index = door_counter != NULL ? (*door_counter)++ : 0;
				lf_scene_object_set_building(object, &with_index);
			}
			lf_scene_add_object(scene, object);
			added++;
		}
	}
	for (s = 0; custom != NULL && s < custom->len && added < 256; s++)
		if (add_custom_door(scene, &g_array_index(custom, LfMeshCustomDoor, s), engine, scope,
		                    record_index, offset_base + added, key, door_counter))
			added++;
	return added;
}

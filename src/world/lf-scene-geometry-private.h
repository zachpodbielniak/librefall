/*
 * lf-scene-geometry-private.h - collision, static doors and scene objects for the builders
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Shared by the location, dungeon and interior builders (M2, U2.2).
 * Not installed and not introspected.  See docs/world/scene.org.
 */

#ifndef LF_SCENE_GEOMETRY_PRIVATE_H
#define LF_SCENE_GEOMETRY_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* interior ladder model (Daggerfall Unity DaggerfallInterior.ladderModelId) */
#define LF_SCENE_GEOMETRY_LADDER_MODEL (41409)

/*
 * thickness, in engine units, a static door trigger box has at least
 * along each axis (door faces are flat; the activation ray needs a
 * volume to hit)
 */
#define LF_SCENE_GEOMETRY_DOOR_TRIGGER_DEPTH (0.2f)

/* collision tag for every triangle of @model_id (ladders, else static) */
G_GNUC_INTERNAL guint32
lf_scene_geometry_model_tag(guint32 model_id);

/*
 * lf_scene_geometry_door_type:
 * MeshReader.LoadVertices: whether a submesh texture is a door and of
 * which kind.  Climate variants (> 100) are reduced to their base
 * archive, except the ruin entrance and Scourg exterior archives; ruin
 * entrances count from record 1 (record 0 is plain stone).
 */
G_GNUC_INTERNAL gboolean
lf_scene_geometry_door_type(
	guint             archive,
	guint             record,
	LfStaticDoorType *type
);

/*
 * lf_scene_geometry_add_static_mesh:
 * Adds a placed model to the scene's static batch and, when @collide,
 * the same triangles (same conversion and @engine transform) to the
 * scene's collision sink.  On failure nothing is added.
 */
G_GNUC_INTERNAL gboolean
lf_scene_geometry_add_static_mesh(
	LfScene            *scene,
	LfMesh             *mesh,
	guint32             model_id,
	const LfTransform  *engine,
	gboolean            collide,
	GError            **error
);

/*
 * lf_scene_geometry_add_static_model:
 * Loads @model_id through the scene's assets, then as
 * lf_scene_geometry_add_static_mesh().  Returns the (borrowed, cached)
 * mesh so the caller can look for its door faces, or NULL with @error.
 */
G_GNUC_INTERNAL LfMesh *
lf_scene_geometry_add_static_model(
	LfScene            *scene,
	guint32             model_id,
	const LfTransform  *engine,
	gboolean            collide,
	GError            **error
);

/*
 * lf_scene_geometry_new_model_object:
 * A new scene object drawing @model_id at @engine, with the model's
 * shared model-space collision (lf_scene_get_model_collision()) and its
 * bounds as local bounds.  Not added to the scene: the caller sets the
 * kind specific records first.  Returns NULL with @error when the model
 * cannot be loaded.
 */
G_GNUC_INTERNAL LfSceneObject *
lf_scene_geometry_new_model_object(
	LfScene            *scene,
	LfSceneObjectKind   kind,
	guint32             model_id,
	guint64             load_id,
	const LfTransform  *engine,
	GError            **error
);

/*
 * lf_scene_geometry_add_static_doors:
 * One LF_SCENE_OBJECT_KIND_STATIC_DOOR object (model id 0, no
 * collision) per door face of @mesh placed by @engine
 * (GameObjectHelper.GetStaticDoors): the static door record holds the
 * face centre, normal and size in model space and the local bounds are
 * the face's box, padded to LF_SCENE_GEOMETRY_DOOR_TRIGGER_DEPTH.
 *
 * Load ids are lf_scene_object_make_load_id(@scope, @record_index,
 * @offset_base + n) with n the door's index within @mesh (< 256).
 * Building doors (LF_STATIC_DOOR_TYPE_BUILDING) get @key, when given,
 * with door_index taken from (*@door_counter)++; other door types never
 * get a building key.  Returns the number of doors added.
 */
G_GNUC_INTERNAL guint
lf_scene_geometry_add_static_doors(
	LfScene             *scene,
	LfMesh              *mesh,
	const LfTransform   *engine,
	const gchar         *scope,
	guint                record_index,
	guint32              offset_base,
	const LfBuildingKey *key,
	guint               *door_counter
);

/*
 * LF_CROP_FIELD_MAX_CLEAR:
 * pack-behaviours: models wider than this (metres of half extent: fences,
 * walls) do not clear crops round their middle in a crop field's overlap
 * check.
 */
#define LF_CROP_FIELD_MAX_CLEAR (12.0f)

/*
 * lf_scene_geometry_lay_crop_fields:
 * pack-behaviours: lays the crop fields lf_scene_geometry_add_static_mesh()
 * queued (lf_mesh_get_crop_batch(), the RMB Resource Pack's
 * RMBCropBillboardBatch) as scene flats; the location builder calls it
 * after each block, World of Daggerfall's placements after a pixel.
 * Returns the crops laid.
 */
guint
lf_scene_geometry_lay_crop_fields(LfScene *scene);

/*
 * lf_scene_geometry_crop_density:
 * The RMB Resource Pack's CropDensity (1 .. 10).  6 when @settings_mod
 * is NULL, names no bundle, or the bundle has no CropDensity key: that
 * is the value the pack ships.
 */
gfloat
lf_scene_geometry_crop_density(const gchar *settings_mod);

/*
 * lf_scene_geometry_crop_records:
 * The TEXTURE.301 records an RMB crop field draws for CLIMATE.PAK
 * @climate (223 .. 232).  @initial_record 0 draws the climate's pair;
 * any other value draws only the second, except desert and desert2,
 * which have one record.  @winter_plant (nullable) is FALSE in desert,
 * desert2 and subtropical: those fields keep the summer picture in
 * winter.  FALSE outside 223 .. 232: the caller keeps the component's
 * own texture.
 */
gboolean
lf_scene_geometry_crop_records(
	gint      climate,
	guint     initial_record,
	guint    *archive,
	guint    *records,
	guint    *n_records,
	gboolean *winter_plant
);

G_END_DECLS

#endif /* LF_SCENE_GEOMETRY_PRIVATE_H */

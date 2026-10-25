/*
 * lf-model-batch.h - Daggerfall models merged into a static GPU batch
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MODEL_BATCH_H
#define LF_MODEL_BATCH_H

#include <glib-object.h>
#include <graylib.h>
#include "lf-types.h"
#include "assets/lf-assets.h"
#include "formats/lf-mesh.h"
#include "world/lf-climate.h"

G_BEGIN_DECLS

#define LF_TYPE_MODEL_BATCH (lf_model_batch_get_type())

G_DECLARE_FINAL_TYPE(LfModelBatch, lf_model_batch, LF, MODEL_BATCH, GObject)

/**
 * LfModelBatch:
 *
 * Collects placed ARCH3D models (a city block, a dungeon, an interior)
 * into a libregnum static batch: one material per Daggerfall texture
 * (archive, record), chunks of at most 65535 vertices, a few draw calls
 * per scene.  Replacement models (docs/mods/models.org) add one
 * material per glTF material that brings its own image, and their base
 * colour as vertex colours.
 *
 * Adding converts to engine space (see lf-coords.h): positions
 * (x, -y, -z) / 40, normals likewise, UVs divided by the texture's
 * original size so replacement textures of any resolution line up.
 * Adding works headlessly; lf_model_batch_upload() and
 * lf_model_batch_draw() need a graphics context.
 */

/**
 * lf_model_batch_new:
 * @assets: the asset store providing texture sizes and textures
 *
 * Returns: (transfer full): an empty batch
 */
LfModelBatch *
lf_model_batch_new(LfAssets *assets);

/**
 * lf_model_batch_set_climate:
 * @self: an #LfModelBatch
 * @apply: whether to swap textures for climate and season
 * @base: the location's climate
 * @season: the season
 *
 * Applies to models added afterwards.  UVs are still normalized with
 * the referenced texture's size; only the texture drawn changes (see
 * lf_climate_apply()).  Off by default.
 */
void
lf_model_batch_set_climate(
	LfModelBatch    *self,
	gboolean         apply,
	LfClimateBase    base,
	LfClimateSeason  season
);

/**
 * LF_DUNGEON_TEXTURE_TABLE_LENGTH:
 *
 * Entries of a dungeon texture table.
 */
#define LF_DUNGEON_TEXTURE_TABLE_LENGTH (6)

/**
 * lf_model_batch_set_dungeon_textures:
 * @self: an #LfModelBatch
 * @table: (nullable) (array fixed-size=6): replacement archives for 119,
 *   120, 122, 123, 124 and 168, or %NULL to stop remapping
 * @climate_offset: added to door archive 74 (0, 100, 300 or 400)
 *
 * Dungeon variant of the climate swap (DFU
 * DungeonTextureTables.ApplyTextureTable).  Takes precedence over
 * lf_model_batch_set_climate() for models added afterwards.
 */
void
lf_model_batch_set_dungeon_textures(
	LfModelBatch *self,
	const gint   *table,
	gint          climate_offset
);

/**
 * lf_model_batch_copy_texture_settings:
 * @self: an #LfModelBatch
 * @source: the batch whose climate and dungeon texture settings to copy
 *
 * Makes models added to @self afterwards draw the same textures they
 * would in @source (climate and season swap, dungeon texture table).
 * Scenes use it for the per-model batches of scene objects, which must
 * look like the static models around them.
 */
void
lf_model_batch_copy_texture_settings(
	LfModelBatch *self,
	LfModelBatch *source
);

/**
 * lf_model_batch_set_tint:
 * @self: an #LfModelBatch
 * @rgb: (nullable) (array fixed-size=3): a colour multiplied into the
 *   vertex colours of the meshes added afterwards; %NULL (or white)
 *   clears it
 *
 * Draws the next models darker or tinted (a wrecked building's char).
 * Always cleared again by the caller after the models it applies to.
 */
void
lf_model_batch_set_tint(
	LfModelBatch *self,
	const guint8 *rgb
);

/**
 * lf_model_batch_add_mesh:
 * @self: an #LfModelBatch
 * @mesh: a decoded model
 * @transform: (nullable): engine-space placement applied after the
 *   Daggerfall-to-engine conversion; %NULL places it at the origin
 * @layer: batch layer 0..31 (e.g. exterior, interior, props)
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; on failure nothing is added
 */
gboolean
lf_model_batch_add_mesh(
	LfModelBatch     *self,
	LfMesh           *mesh,
	const GrlMatrix  *transform,
	guint             layer,
	GError          **error
);

/**
 * lf_model_batch_add_model:
 * @self: an #LfModelBatch
 * @model_id: ARCH3D object id
 * @transform: (nullable): engine-space placement
 * @layer: batch layer 0..31
 * @error: return location for a #GError
 *
 * Loads the model through the asset store, then as
 * lf_model_batch_add_mesh().
 *
 * Returns: %TRUE on success
 */
gboolean
lf_model_batch_add_model(
	LfModelBatch     *self,
	guint32           model_id,
	const GrlMatrix  *transform,
	guint             layer,
	GError          **error
);

/**
 * lf_model_batch_get_material_count:
 * @self: an #LfModelBatch
 *
 * Returns: the number of distinct textures used
 */
guint
lf_model_batch_get_material_count(LfModelBatch *self);

/**
 * lf_model_batch_get_material_texture:
 * @self: an #LfModelBatch
 * @material: a material id, 0 to lf_model_batch_get_material_count() - 1
 * @archive: (out) (optional): TEXTURE archive drawn (after climate or
 *   dungeon swaps)
 * @record: (out) (optional): record inside the archive
 *
 * Which texture a material draws; material ids are the chunk materials
 * of the static batch.  A replacement model's own texture
 * (lf_model_batch_get_material_key()) reports %LF_MESH_NO_TEXTURE for
 * both.
 *
 * Returns: %TRUE when @material exists
 */
gboolean
lf_model_batch_get_material_texture(
	LfModelBatch *self,
	guint         material,
	guint        *archive,
	guint        *record
);

/**
 * lf_model_batch_get_material_key:
 * @self: an #LfModelBatch
 * @material: a material id
 *
 * The key of a replacement material that draws its own image (the
 * submesh's key, see lf_mesh_get_submesh_image()).  Such materials
 * upload through lf_assets_get_image_texture().
 *
 * Returns: (transfer none) (nullable): the key, or %NULL for a
 *   Daggerfall texture (or an unknown material)
 */
const gchar *
lf_model_batch_get_material_key(
	LfModelBatch *self,
	guint         material
);

/**
 * lf_model_batch_get_triangle_count:
 * @self: an #LfModelBatch
 *
 * Returns: triangles merged so far
 */
guint
lf_model_batch_get_triangle_count(LfModelBatch *self);

/**
 * lf_model_batch_get_static_batch:
 * @self: an #LfModelBatch
 *
 * Returns: (transfer none) (type GObject.Object): the underlying
 *   LrgStaticBatch, for culling and layer control
 */
gpointer
lf_model_batch_get_static_batch(LfModelBatch *self);

/**
 * lf_model_batch_upload:
 * @self: an #LfModelBatch
 * @error: return location for a #GError
 *
 * Loads every material's texture and uploads the geometry.  A texture
 * that fails to load is reported with g_warning() and drawn untextured;
 * only a geometry upload failure is an error.
 *
 * Returns: %TRUE when the geometry was uploaded
 */
gboolean
lf_model_batch_upload(
	LfModelBatch  *self,
	GError       **error
);

/**
 * lf_model_batch_refresh_textures:
 * @self: an #LfModelBatch
 *
 * Binds replacement textures that finished uploading after
 * lf_model_batch_upload().  The static batch copies the GPU handle at
 * set time, so a later texture is not visible until it is set again.
 * Does nothing until the batch has been uploaded, and nothing more
 * once every classic material has settled.
 */
void
lf_model_batch_refresh_textures(LfModelBatch *self);

/**
 * lf_model_batch_draw:
 * @self: an #LfModelBatch
 * @layer_mask: bit mask of layers to draw
 *
 * Draws the uploaded batch inside the active 3D camera.
 */
void
lf_model_batch_draw(
	LfModelBatch *self,
	guint32       layer_mask
);

G_END_DECLS

#endif /* LF_MODEL_BATCH_H */

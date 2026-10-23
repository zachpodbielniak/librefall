/*
 * lf-model-registry.h - replacement and added 3D models (glTF) by id and name
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 unit U9.3.  See docs/mods/models.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MODEL_REGISTRY_H
#define LF_MODEL_REGISTRY_H

#include <glib-object.h>
#include "lf-types.h"
#include "formats/lf-mesh.h"
#include "world/lf-world-time.h"

G_BEGIN_DECLS

/**
 * LF_MODEL_REGISTRY_DIRECTORY:
 *
 * The directory inside a mod's data overlay (and any #LfVfs overlay)
 * that holds model files: =models/<id>.glb= replaces ARCH3D model <id>,
 * =models/<archive>_<record>.glb= replaces a billboard, =models/<name>.glb=
 * is the added model <name>.  Lookups ignore case.
 */
#define LF_MODEL_REGISTRY_DIRECTORY "models"

#define LF_TYPE_MODEL_REGISTRY (lf_model_registry_get_type())

G_DECLARE_FINAL_TYPE(LfModelRegistry, lf_model_registry, LF, MODEL_REGISTRY, GObject)

/**
 * LfModelRegistry:
 *
 * Owned by #LfAssets (lf_assets_get_model_registry()).  It finds and
 * converts the model files mods bring, so every builder, batch and
 * collision sink takes them like ARCH3D models:
 *
 * - *replacements by model id*: lf_assets_get_mesh() returns the
 *   replacement in place of ARCH3D model <id> when a file
 *   =models/<id>.glb= or =models/<id>.gltf= exists in an overlay, or one
 *   was registered with lf_model_registry_set_replacement();
 * - *billboard replacements*: =models/<archive>_<record>.glb= (or the
 *   Daggerfall Unity flat name =<archive>_<record>-0=) turns the flat
 *   TEXTURE.<archive> record <record> into a 3D model standing on the
 *   flat's base (lf_scene_add_flat());
 * - *added models by name*: lf_model_registry_lookup() finds
 *   =models/<name>.glb= or a model registered with
 *   lf_model_registry_register(), for world-data overrides and scripts
 *   to place (lf_scene_add_named_model()).
 *
 * A file is read with libregnum's LrgGltfGeometry and converted into an
 * #LfMesh in Daggerfall units: glTF metres with +Y up are engine units
 * (lf-coords.h), so a point (x, y, z) of the file becomes the Daggerfall
 * point (x, -y, -z) * 40, the inverse of lf_coords_df_to_engine(); the
 * model faces the way the ARCH3D model it replaces does when it was
 * modelled over an `lf-dump model --out` export.  An optional sidecar
 * =<stem>.yaml= next to the file scales, rotates and offsets it and
 * picks the collision (docs/mods/models.org).
 *
 * Materials: a glTF material named after a Daggerfall texture
 * ("TEXTURE.210 [Index=3]" as Daggerfall Unity names them, or
 * "TEXTURE.210_3") draws that texture, with climate and season swaps and
 * texture packs, its UVs spanning the original record; any other
 * material draws its base colour texture (embedded, a data URI or a file
 * next to the model) times its base colour factor.
 *
 * - *Daggerfall Unity prefabs*: a GameObject of a mounted .dfmod bundle
 *   named after a model id replaces it, as Daggerfall Unity's
 *   MeshReplacement does (lf_model_registry_get_prefab()); ids ARCH3D
 *   lacks are drawn from their prefab.
 *
 * Failures (a malformed file, an unknown texture) are #GError for the
 * explicit calls; lf_assets_get_mesh() reports them with g_warning() and
 * falls back to the original model.  Results are cached until
 * lf_model_registry_clear_cache().
 */

/**
 * lf_model_registry_load_file:
 * @self: an #LfModelRegistry
 * @path: (type filename): a .glb or .gltf file
 * @object_id: id reported by lf_mesh_get_object_id()
 * @original: (nullable): the ARCH3D model it stands for
 * @error: return location for a #GError
 *
 * Reads and converts a model file (and its sidecar) without caching.
 *
 * Errors: %LRG_GLTF_ERROR or %G_FILE_ERROR from the reader,
 * %LF_ERROR_INVALID_DATA for a bad sidecar or a file without triangles,
 * %LF_ERROR_NOT_FOUND for a Daggerfall texture the data lacks.
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL with @error
 */
LfMesh *
lf_model_registry_load_file(
	LfModelRegistry  *self,
	const gchar      *path,
	guint32           object_id,
	LfMesh           *original,
	GError          **error
);

/**
 * lf_model_registry_find_file:
 * @self: an #LfModelRegistry
 * @stem: a file name without extension inside =models/=
 *
 * Searches the overlays for =models/<stem>.glb=, then
 * =models/<stem>.gltf=.
 *
 * Returns: (transfer full) (nullable) (type filename): the path, or
 *   %NULL
 */
gchar *
lf_model_registry_find_file(
	LfModelRegistry *self,
	const gchar     *stem
);

/**
 * lf_model_registry_get_replacement:
 * @self: an #LfModelRegistry
 * @model_id: ARCH3D object id
 * @original: (nullable): the ARCH3D model, kept for its layout
 * @error: return location for a #GError
 *
 * The replacement of @model_id: a registered file
 * (lf_model_registry_set_replacement()) or =models/<id>.glb|gltf=.
 *
 * Returns: (transfer full) (nullable): the mesh; %NULL without @error
 *   when nothing replaces @model_id
 */
LfMesh *
lf_model_registry_get_replacement(
	LfModelRegistry  *self,
	guint32           model_id,
	LfMesh           *original,
	GError          **error
);

/**
 * lf_model_registry_get_flat:
 * @self: an #LfModelRegistry
 * @archive: TEXTURE archive of the billboard
 * @record: record in the archive
 * @error: return location for a #GError
 *
 * The 3D model replacing a billboard: a registered file
 * (lf_model_registry_set_flat()), =models/<archive>_<record>.glb|gltf=
 * or =models/<archive>_<record>-0.glb|gltf=.  Cached, also when absent.
 *
 * Returns: (transfer none) (nullable): the mesh; %NULL without @error
 *   when the flat stays a billboard
 */
LfMesh *
lf_model_registry_get_flat(
	LfModelRegistry  *self,
	guint             archive,
	guint             record,
	GError          **error
);

/**
 * lf_model_registry_lookup:
 * @self: an #LfModelRegistry
 * @name: a model name: letters, digits, '-', '_' and '.', no path
 * @error: return location for a #GError
 *
 * An added model: one registered under @name, else
 * =models/<name>.glb|gltf= from the overlays.  Cached.
 *
 * Errors: %LF_ERROR_INVALID_DATA for a bad name,
 * %LF_ERROR_NOT_FOUND when no file has it, and the errors of
 * lf_model_registry_load_file().
 *
 * Returns: (transfer none) (nullable): the mesh
 */
LfMesh *
lf_model_registry_lookup(
	LfModelRegistry  *self,
	const gchar      *name,
	GError          **error
);

/**
 * lf_model_registry_register:
 * @self: an #LfModelRegistry
 * @name: model name (as for lf_model_registry_lookup())
 * @path: (type filename): its .glb or .gltf file
 * @error: return location for a #GError
 *
 * Names a model file for lf_model_registry_lookup(), winning over the
 * overlays' =models/<name>= files.  The file is read on first lookup.
 *
 * Returns: %FALSE for a bad name or a missing file
 */
gboolean
lf_model_registry_register(
	LfModelRegistry  *self,
	const gchar      *name,
	const gchar      *path,
	GError          **error
);

/**
 * lf_model_registry_set_replacement:
 * @self: an #LfModelRegistry
 * @model_id: ARCH3D object id
 * @path: (type filename) (nullable): the replacing file; %NULL removes
 *   the registration (overlay files still apply)
 * @error: return location for a #GError
 *
 * Registers a replacement for @model_id that wins over overlay files.
 * Takes effect for models loaded afterwards: call
 * lf_assets_clear_models() to reload ones already cached.
 *
 * Returns: %FALSE when @path does not exist
 */
gboolean
lf_model_registry_set_replacement(
	LfModelRegistry  *self,
	guint32           model_id,
	const gchar      *path,
	GError          **error
);

/**
 * lf_model_registry_set_flat:
 * @self: an #LfModelRegistry
 * @archive: TEXTURE archive of the billboard
 * @record: record in the archive
 * @path: (type filename) (nullable): the replacing file, %NULL to remove
 * @error: return location for a #GError
 *
 * As lf_model_registry_set_replacement() for a billboard.
 *
 * Returns: %FALSE when @path does not exist
 */
gboolean
lf_model_registry_set_flat(
	LfModelRegistry  *self,
	guint             archive,
	guint             record,
	const gchar      *path,
	GError          **error
);

/**
 * lf_model_registry_get_replaced_count:
 * @self: an #LfModelRegistry
 *
 * Returns: how many model ids, billboards and named models were loaded
 *   from model files since the last lf_model_registry_clear_cache()
 */
guint
lf_model_registry_get_replaced_count(LfModelRegistry *self);

/**
 * lf_model_registry_get_prefab:
 * @self: an #LfModelRegistry
 * @model_id: ARCH3D object id (or a new id a mod's world data places)
 * @original: (nullable): the ARCH3D model, kept for its layout (doors)
 * @error: return location for a #GError
 *
 * The Daggerfall Unity prefab drawn in place of @model_id
 * (MeshReplacement.ImportCustomGameobject()): the mounted .dfmod bundles
 * (lf_vfs_get_sources()) are searched from the one that wins down, each
 * for "<id>_<Climate><Season>" ("<id>_Desert" in the desert) under the
 * climate set with lf_model_registry_set_climate(), then "<id>"; a
 * prefab with nothing to draw (no mesh renderer with a mesh) is passed
 * over, unless nothing else stands for an id ARCH3D lacks: then the
 * model is an empty mesh that neither draws nor collides (Daggerfall
 * Unity places the empty object or the particle system).  The prefab's meshes, in its Transform hierarchy, become one
 * #LfMesh in Daggerfall units placed like the model (the prefab root's
 * position and rotation are the model's, its scale multiplies the
 * model's); its MeshCollider and BoxCollider shapes collide (its drawn
 * triangles when it has none).  Cached per prefab.
 *
 * Errors: %LF_ERROR_INVALID_DATA, %LF_ERROR_UNSUPPORTED or
 * %LF_ERROR_NOT_FOUND when the chosen prefab does not read.
 *
 * Returns: (transfer full) (nullable): the mesh; %NULL without @error
 *   when no bundle has a prefab for @model_id
 */
LfMesh *
lf_model_registry_get_prefab(
	LfModelRegistry  *self,
	guint32           model_id,
	LfMesh           *original,
	GError          **error
);

/**
 * lf_model_registry_get_named_prefab:
 * @self: an #LfModelRegistry
 * @name: a prefab name, any case ("WOD_Rock_Flat_l_2C_05")
 * @error: return location for a #GError
 *
 * A prefab of a mounted .dfmod bundle by its own name, as Daggerfall
 * Unity's ModManager.TryGetAsset() finds a GameObject (the bundle that
 * wins first; a prefab with nothing to draw is passed over), converted
 * like lf_model_registry_get_prefab() does for a model id and cached.
 * World of Daggerfall's location prefabs place these
 * (docs/world/wod-locations.org).
 *
 * Errors: as lf_model_registry_get_prefab().
 *
 * Returns: (transfer full) (nullable): the mesh; %NULL without @error
 *   when no bundle has a prefab of that name that draws something
 */
LfMesh *
lf_model_registry_get_named_prefab(
	LfModelRegistry  *self,
	const gchar      *name,
	GError          **error
);

/**
 * lf_model_registry_set_climate:
 * @self: an #LfModelRegistry
 * @known: whether @base and @season apply; %FALSE looks up "<id>" only
 *   (Daggerfall Unity without a game running)
 * @base: the player's climate
 * @season: the calendar season
 *
 * The climate and season prefab names are looked up for
 * (MeshReplacement.MakeModelKey()); the builders set it from the
 * location and the clock before building (#LfWorld does).
 */
void
lf_model_registry_set_climate(
	LfModelRegistry *self,
	gboolean         known,
	LfClimateBase    base,
	LfWorldSeason    season
);

/**
 * lf_model_registry_set_location:
 * @self: an #LfModelRegistry
 * @known: whether the other arguments apply; %FALSE draws every mod
 *   prefab with its own materials
 * @world_climate: the CLIMATE.PAK value where the next models stand
 *   (223 ocean .. 232 haunted woodlands)
 * @region: the region index there, -1 when unknown
 * @winter: whether it is winter (the calendar season)
 *
 * pack-behaviours: where the models built next stand, for the material
 * swaps of mod prefabs (the RMB Resource Pack's RMBRocksMaterials, World
 * of Daggerfall's WODRocksMaterials, Daggerfall Expanded Textures'
 * DETCustomRuntimeMaterials and DETCustomRegionMaterials; see
 * docs/mods/models.org, "Behaviours").  The builders set it from the
 * location or map pixel before building (#LfWorld and #LfOverworld do).
 */
void
lf_model_registry_set_location(
	LfModelRegistry *self,
	gboolean         known,
	gint             world_climate,
	gint             region,
	gboolean         winter
);

/**
 * lf_model_registry_get_swapped_count:
 * @self: an #LfModelRegistry
 *
 * Returns: how many prefab meshes were built with swapped materials
 *   since the last lf_model_registry_clear_cache()
 */
guint
lf_model_registry_get_swapped_count(LfModelRegistry *self);

/**
 * lf_model_registry_get_prefab_count:
 * @self: an #LfModelRegistry
 *
 * Returns: how many prefabs were converted into meshes since the last
 *   lf_model_registry_clear_cache()
 */
guint
lf_model_registry_get_prefab_count(LfModelRegistry *self);

/**
 * lf_model_registry_clear_cache:
 * @self: an #LfModelRegistry
 *
 * Forgets every converted model and every negative lookup, so files
 * added or removed (a mod switched on) are found again.  Registrations
 * stay.
 */
void
lf_model_registry_clear_cache(LfModelRegistry *self);

G_END_DECLS

#endif /* LF_MODEL_REGISTRY_H */

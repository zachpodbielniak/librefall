/*
 * lf-prefab-models-private.h - Daggerfall Unity prefabs as model replacements
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The model registry's prefab half
 * (lf_model_registry_get_prefab()): finding a model id's prefab in the
 * mounted .dfmod bundles under Daggerfall Unity's names, and converting
 * an LfDfmodPrefab into an LfMesh.  See docs/mods/models.org.
 */

#ifndef LF_PREFAB_MODELS_PRIVATE_H
#define LF_PREFAB_MODELS_PRIVATE_H

#include "librefall.h"
#include "mod/lf-dfmod-private.h"

G_BEGIN_DECLS

typedef struct _LfPrefabModels LfPrefabModels;

/* @assets is not referenced (it owns the registry that owns this) */
LfPrefabModels *lf_prefab_models_new(LfAssets *assets);
void            lf_prefab_models_free(LfPrefabModels *self);

void     lf_prefab_models_set_climate(LfPrefabModels *self, gboolean known, LfClimateBase base,
                                      LfWorldSeason season);
gchar   *lf_prefab_models_dup_climate_key(LfPrefabModels *self, guint32 model_id);
LfMesh  *lf_prefab_models_get(LfPrefabModels *self, guint32 model_id, LfMesh *original,
                              GError **error);
LfMesh  *lf_prefab_models_get_named(LfPrefabModels *self, const gchar *name, GError **error);
guint    lf_prefab_models_get_count(LfPrefabModels *self);
guint    lf_prefab_models_get_empty_count(LfPrefabModels *self);
void     lf_prefab_models_clear(LfPrefabModels *self);

/*
 * lf_prefab_models_variant_name:
 * MeshReplacement.GetName(): "<id>_Desert" in the desert,
 * "<id>_<Climate><Season>" elsewhere ("42077_TemperateWinter").
 */
gchar *lf_prefab_models_variant_name(guint32 model_id, LfClimateBase base, LfWorldSeason season);

/*
 * lf_prefab_models_build:
 * Converts @prefab into an LfMesh standing for model @object_id
 * (@original nullable): the parts in Daggerfall units ((x, -y, z) * 40
 * of the prefab root's Unity space, triangles turned round for the
 * mirror), one submesh per material (a Daggerfall texture, the
 * material's own decoded texture, or its colour), the colliders as the
 * mesh's collider (lf_mesh_set_collider()), its particle systems
 * (lf_mesh_set_particles()) and CustomDoors (lf_mesh_set_custom_doors()).
 * @images caches decoded textures by texture key (GrlImage*, owned by
 * the table).  Fails with LF_ERROR_INVALID_DATA when nothing is drawn:
 * no triangle and no particle system.
 */
LfMesh *
lf_prefab_models_build(
	LfAssets       *assets,
	LfDfmodPrefab  *prefab,
	guint32         object_id,
	LfMesh         *original,
	GHashTable     *images,
	GError        **error
);

/* whether @prefab shows anything: triangles or particle systems */
gboolean lf_prefab_models_draws(const LfDfmodPrefab *prefab);

G_END_DECLS

#endif /* LF_PREFAB_MODELS_PRIVATE_H */

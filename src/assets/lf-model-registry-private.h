/*
 * lf-model-registry-private.h - LfModelRegistry construction for LfAssets
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.
 */

#ifndef LF_MODEL_REGISTRY_PRIVATE_H
#define LF_MODEL_REGISTRY_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_model_registry_new:
 * @assets: the asset store providing the filesystem and texture sizes;
 *   not referenced (the store owns its registry and outlives it)
 */
LfModelRegistry *
lf_model_registry_new(LfAssets *assets);

/*
 * lf_model_registry_dup_climate_key:
 * NULL when what @model_id draws does not depend on the climate; else
 * (a mounted bundle has a climate or season prefab for it, "<id>_Desert"
 * ...) a key naming the model under the current climate
 * (lf_model_registry_set_climate()), for lf_assets_get_mesh()'s cache.
 */
gchar *
lf_model_registry_dup_climate_key(
	LfModelRegistry *self,
	guint32          model_id
);

G_END_DECLS

#endif /* LF_MODEL_REGISTRY_PRIVATE_H */

/*
 * lf-scene-private.h - LfScene internals shared with the scene builders
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.
 */

#ifndef LF_SCENE_PRIVATE_H
#define LF_SCENE_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_scene_get_model_collision:
 * The model-space collision triangles of an ARCH3D model (points
 * through lf_coords_df_to_engine(), no placement; ladder models tagged
 * LF_COLLISION_TAG_LADDER), loaded through the scene's assets and
 * cached for the scene's lifetime so every scene object of one model
 * shares them.  Returns a borrowed sink, or NULL with @error when the
 * model cannot be loaded.
 */
G_GNUC_INTERNAL LfCollisionGeometry *
lf_scene_get_model_collision(
	LfScene  *self,
	guint32   model_id,
	GError  **error
);

G_END_DECLS

#endif /* LF_SCENE_PRIVATE_H */

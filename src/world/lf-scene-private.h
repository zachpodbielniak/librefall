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

/*
 * lf_scene_get_draw_bounds:
 * The box everything the scene draws stays inside, in scene space:
 * lf_scene_get_bounds() widened by the flats' quads (half the width
 * around the base on X and Z, whatever way they turn, and the height
 * above it).  Returns %FALSE for a scene that draws nothing (the box is
 * then zero).  The overworld culls pixel scenes with it.
 */
gboolean
lf_scene_get_draw_bounds(
	LfScene *self,
	gfloat  *min,
	gfloat  *max
);

/*
 * lf_scene_get_content_serial:
 * Changes whenever flats or objects are added, moved or shown, so a
 * caller can cache lf_scene_get_draw_bounds().
 */
guint
lf_scene_get_content_serial(LfScene *self);

/*
 * lf_model_batch_has_windows / lf_model_batch_draw_windows:
 * M14 (U14.3): whether a model batch has window glass materials (their
 * masks set at upload), and its window chunks drawn again with @shader
 * (the world look's glass pass, docs/look/world-look.org).
 */
G_GNUC_INTERNAL gboolean
lf_model_batch_has_windows(LfModelBatch *self);

G_GNUC_INTERNAL void
lf_model_batch_draw_windows(
	LfModelBatch *self,
	GrlShader    *shader
);

/*
 * lf_scene_has_window_materials / lf_scene_draw_windows:
 * M14 (U14.3): whether anything of the scene's models has window
 * glass, and every model, object and prop's window chunks drawn with
 * @shader under their transforms, as lf_scene_draw() places them.
 */
G_GNUC_INTERNAL gboolean
lf_scene_has_window_materials(LfScene *self);

G_GNUC_INTERNAL void
lf_scene_draw_windows(
	LfScene   *self,
	GrlShader *shader
);

G_END_DECLS

#endif /* LF_SCENE_PRIVATE_H */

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
#include "world/lf-particle-fx-private.h"
#include "formats/lf-mesh-private.h"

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
 * lf_scene_set_spawn_enemy:
 * M13 (U13.4): turns spawn @index into a fixed enemy marker placing
 * @mobile_id (no gender flags), for custom dungeons
 * (lf_world_enter_custom_dungeon()).  FALSE for an index out of range
 * or a spawn that is not an enemy marker.
 */
gboolean
lf_scene_set_spawn_enemy(
	LfScene *self,
	guint    index,
	gint     mobile_id
);

/*
 * lf_scene_add_flat_scaled:
 * lf_scene_add_flat() with the billboard @scale times its texture's
 * size (a placement's own scale; World of Daggerfall's location
 * prefabs, docs/world/wod-locations.org).  @scale must be positive.
 */
gboolean
lf_scene_add_flat_scaled(
	LfScene       *self,
	guint          archive,
	guint          record,
	const gfloat  *position,
	gfloat         scale,
	GError       **error
);

/*
 * lf_scene_set_flat_sway:
 * M14 U14.2: how much flat @index bends in the scene's wind, 0 (rigid,
 * the default) .. 1 (lrg_billboard_batch_set_sway()).  Nature flats
 * sway (lf_world_nature_add_to_scene()), the location's flats do not.
 */
void
lf_scene_set_flat_sway(
	LfScene *self,
	guint    index,
	gfloat   weight
);

/*
 * lf_scene_set_flat_tint:
 * M14 U14.2: multiplies flat @index's colour by @rgba (4 bytes; %NULL:
 * white), the seasonal nature flats.
 */
void
lf_scene_set_flat_tint(
	LfScene      *self,
	guint         index,
	const guint8 *rgba
);

/*
 * lf_scene_set_wind:
 * M14 U14.2: the wind the swaying flats bend in
 * (lrg_billboard_batch_set_wind(), set_wind_time()); all zero is calm.
 */
void
lf_scene_set_wind(
	LfScene *self,
	gfloat   direction_x,
	gfloat   direction_z,
	gfloat   lean,
	gfloat   gust,
	gfloat   frequency,
	gdouble  time
);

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

/*
 * The pack-gaps unit: the particle systems of mod prefabs
 * (lf-particle-fx-private.h).  lf_scene_add_particles() places one
 * definition by @engine (the mesh's placement; lf_scene_geometry_add_static_mesh()
 * calls it for every particle system of the mesh it adds) and returns
 * the emitter's index; lf_scene_update() gathers the time and
 * lf_scene_draw_particles() steps the emitters from @eye (scene space;
 * those beyond LF_PARTICLE_FX_CULL_DISTANCE stop) and draws them, a pass
 * after the opaque world (none in a shadow pass).
 * lf_scene_step_particles() steps without drawing (headless tests).
 */
guint
lf_scene_add_particles(
	LfScene           *self,
	LfParticleFxDef   *def,
	const LfTransform *engine
);

/* (transfer none) (nullable): the scene's emitters, NULL before the first */
LfParticleFxSet *
lf_scene_get_particles(LfScene *self);

void
lf_scene_step_particles(
	LfScene      *self,
	gfloat        delta,
	const gfloat *eye
);

void
lf_scene_draw_particles(
	LfScene      *self,
	const gfloat *eye
);

/* frees the particle renderers' GPU objects while the context exists */
void
lf_scene_release_particles_gpu(LfScene *self);

/*
 * pack-finish: the turning parts of mod prefabs (a windmill's sails,
 * docs/mods/models.org "Spinning parts").  lf_scene_add_spinner() places
 * one (#LfMeshSpinner, referenced) with its owner's placement @engine
 * (lf_scene_geometry_add_static_mesh() calls it for every spinner of the
 * mesh it adds) and returns its index (G_MAXUINT when its textures do
 * not resolve; logged).  lf_scene_update() turns them while their clock
 * allows at the scene's hour (lf_scene_set_hour(), 0-23, noon until
 * set); the angle is the time turned times the speed, so it is the same
 * at any frame rate.  They draw with the models (and in shadow passes),
 * their pose kept within LF_SCENE_SPINNER_CULL_DISTANCE metres of the
 * eye and frozen farther out.  They never collide.
 * lf_scene_get_spinner() gives a spinner, its signed angle in degrees
 * and its current pose (each nullable), NULL past the end.
 * lf_scene_get_spinner_sound() is the looping clip at the pivot in
 * scene space, FALSE when that part is silent.
 */
#define LF_SCENE_SPINNER_CULL_DISTANCE (600.0f)

guint
lf_scene_add_spinner(
	LfScene           *self,
	LfMeshSpinner     *spinner,
	const LfTransform *engine
);

guint
lf_scene_get_spinner_count(LfScene *self);

LfMeshSpinner *
lf_scene_get_spinner(
	LfScene     *self,
	guint        index,
	gdouble     *out_degrees,
	LfTransform *out_pose
);

/* the looping clip of spinner @index, at its pivot in scene space */
gboolean
lf_scene_get_spinner_sound(
	LfScene *self,
	guint    index,
	gint    *out_clip,
	gfloat  *out_position,
	gfloat  *out_min,
	gfloat  *out_max,
	gfloat  *out_rolloff
);

void
lf_scene_set_hour(
	LfScene *self,
	gint     hour
);

/*
 * pack-behaviours: what exists in winter only (the RMB Resource Pack's
 * DisableOutsideWinter, lf_mesh_get_winter_only(); docs/mods/models.org
 * "Behaviours").  lf_scene_add_winter_only() registers a model placed
 * with lf_scene_add_model_mesh() (@prop, -1 none) and an emitter of
 * lf_scene_add_particles() (@emitter, -1 none); lf_scene_geometry_add_static_mesh()
 * calls it for a winter-only mesh.  They show while the scene's season
 * (lf_scene_set_season(), summer until set; the overworld and #LfWorld
 * set the calendar's season every frame, as the hour) is winter and the
 * scene's RMB climate snows (lf_scene_set_rmb_climate(), -1 until set,
 * which follows the calendar): desert, desert2 and subtropical never
 * show them.  The model is hidden and the emitter switched off
 * otherwise, at once when the calendar or the climate changes.  Such a
 * model never collides.
 */
void
lf_scene_add_winter_only(
	LfScene *self,
	gint     prop,
	gint     emitter
);

void
lf_scene_set_season(
	LfScene       *self,
	LfWorldSeason  season
);

/*
 * lf_scene_set_rmb_climate / lf_scene_get_rmb_climate:
 * The CLIMATE.PAK value of the map pixel this exterior scene was built
 * for (223 .. 232), or -1 when nobody has said (an interior, a scene
 * built before its pixel was known).  Winter-only props follow it
 * (lf_dfmod_rmb_climate_snows()): -1 shows them in calendar winter.
 * Crop fields laid afterwards read it for their texture records.
 */
void lf_scene_set_rmb_climate(LfScene *self, gint world_climate);
gint lf_scene_get_rmb_climate(LfScene *self);

/*
 * lf_scene_set_flat_scenery / lf_scene_flat_is_scenery:
 * An RMB crop-field quad (lf_scene_geometry_lay_crop_fields()).  It is
 * drawn like any flat and is not a harvestable crop, even when its
 * archive and record are ones DET Harvestable Crops names.
 */
void     lf_scene_set_flat_scenery(LfScene *self, guint index, gboolean scenery);
gboolean lf_scene_flat_is_scenery(LfScene *self, guint index);

/* the daylight and fog tint on this scene's pack smoke (1, 1, 1 until set) */
void lf_scene_set_particle_light(LfScene *self, const gfloat *rgb);

/*
 * crops-parity: a flat's look.  lf_scene_set_flat_look() draws flat
 * @index with the texture @archive / @record (its size, frames and, for
 * a centred placement, its centre kept; the placement's scale applied)
 * while lf_scene_get_flat() still names the flat's own archive and
 * record, so whoever keys flats by them (the harvest, the saves) is
 * unaffected; the flat's own archive and record restore it.  A flat a
 * mod's model replaces draws the billboard while it has another look.
 * Returns FALSE (nothing changed) when no installed pack or ARENA2
 * provides that texture.  lf_scene_get_flat_look() gives the texture
 * drawn.
 */
gboolean
lf_scene_set_flat_look(
	LfScene *self,
	guint    index,
	guint    archive,
	guint    record
);

gboolean
lf_scene_get_flat_look(
	LfScene *self,
	guint    index,
	guint   *archive,
	guint   *record
);

/*
 * crops-parity: seasonal looks.  lf_scene_set_flat_seasonal_look()
 * draws flat @index with @archive / @record while the scene's season
 * (lf_scene_set_season()) is @season, its own look in the seasons not
 * set; the look changes at once when the season turns, and at once for
 * the current season.  A season's look no pack provides falls back to
 * the flat's own.  lf_scene_clear_flat_seasonal_look() forgets every
 * season's look of the flat.  The scene itself gives the flats of DET's
 * seasonal crop archive 10035 the grown records the packs ship (10036
 * summer, 10037 fall, 10038 winter; docs/items/harvesting.org).
 */
void
lf_scene_set_flat_seasonal_look(
	LfScene       *self,
	guint          index,
	LfWorldSeason  season,
	guint          archive,
	guint          record
);

void
lf_scene_clear_flat_seasonal_look(
	LfScene *self,
	guint    index
);

LfWorldSeason
lf_scene_get_season(LfScene *self);

/*
 * pack-behaviours: crop fields queued by lf_scene_geometry_add_static_mesh()
 * until lf_scene_geometry_lay_crop_fields() lays them (FIFO).
 */
void     lf_scene_add_crop_field(LfScene *self, const LfMeshCropBatch *batch, const LfTransform *engine);
gboolean lf_scene_take_crop_field(LfScene *self, LfMeshCropBatch *batch, LfTransform *engine);

/* whether model @index (lf_scene_add_model_mesh()) draws */
gboolean lf_scene_get_model_visible(LfScene *self, guint index);

/* the models and emitters registered with lf_scene_add_winter_only() */
guint
lf_scene_get_winter_only_count(LfScene *self);

G_END_DECLS

#endif /* LF_SCENE_PRIVATE_H */

/*
 * lf-mesh-private.h - LfMesh construction for format readers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.
 */

#ifndef LF_MESH_PRIVATE_H
#define LF_MESH_PRIVATE_H

#include "librefall.h"
#include "world/lf-mesh-rig-private.h"
#include "world/lf-particle-fx-private.h"

G_BEGIN_DECLS

/* the material maps a submesh can carry (gaps G8) */
#define LF_MESH_MAP_NORMAL   (0)
#define LF_MESH_MAP_METALLIC (1)   /* metallic in red, smoothness in alpha */
#define LF_MESH_MAP_HEIGHT   (2)
#define LF_MESH_MAP_EMISSION (3)   /* glTF emissiveTexture; its colour is the submesh's emission */
#define LF_MESH_MAP_COUNT    (4)

LfMesh *
lf_mesh_new(
	guint32 object_id,
	gfloat  radius
);

/* finds or creates the submesh for a texture; returns its index */
guint
lf_mesh_submesh_for_texture(
	LfMesh *self,
	guint   archive,
	guint   record
);

/* appends one face (n >= 3 points) to a submesh and grows the bounds */
void
lf_mesh_add_face(
	LfMesh            *self,
	guint              submesh,
	const LfMeshPoint *points,
	guint              n_points
);

/*
 * lf_mesh_submesh_for_image:
 * Finds or creates the submesh of a replacement material that carries
 * its own texture: @material is its key (unique inside the mesh),
 * @image the decoded texture (referenced), @color the RGBA base colour
 * multiplied into it, @cutout whether texels with alpha below one half
 * are discarded.  Its archive and record read LF_MESH_NO_TEXTURE and
 * its UVs are normalized (0 .. 1), not texels.
 */
guint
lf_mesh_submesh_for_image(
	LfMesh       *self,
	const gchar  *material,
	GrlImage     *image,
	const guint8 *color,
	gboolean      cutout
);

/*
 * lf_mesh_set_replacement:
 * Marks a finished mesh as the replacement read from @source standing
 * for @original (nullable; referenced) and sets which geometry collides.
 * Recomputes the bounding radius from the bounds.
 */
void
lf_mesh_set_replacement(
	LfMesh          *self,
	LfMesh          *original,
	const gchar     *source,
	LfMeshCollision  collision
);

/*
 * lf_mesh_set_collider:
 * The geometry that collides in @self's place under
 * LF_MESH_COLLISION_MODEL (referenced; NULL clears): a Daggerfall Unity
 * prefab's MeshCollider and BoxCollider shapes (docs/mods/models.org).
 * lf_mesh_get_collision_mesh() returns it.
 */
void
lf_mesh_set_collider(
	LfMesh *self,
	LfMesh *collider
);

/* gaps G8: a submesh's normal, metallic-gloss or height image (referenced); NULL clears */
void
lf_mesh_set_submesh_map(
	LfMesh   *self,
	guint     submesh,
	guint     kind,
	GrlImage *image
);

GrlImage *
lf_mesh_get_submesh_map(
	LfMesh *self,
	guint   submesh,
	guint   kind
);

/*
 * lf_mesh_add_face_colored:
 * gaps G8: lf_mesh_add_face() with a colour per point (@colors: 4 bytes,
 * RGBA, per point; glTF COLOR_0).  The submesh keeps colours from then
 * on; points added before or without colours are white.  The colours
 * multiply the submesh's base colour and texture when drawn.
 */
void
lf_mesh_add_face_colored(
	LfMesh            *self,
	guint              submesh,
	const LfMeshPoint *points,
	const guint8      *colors,
	guint              n_points
);

/* the submesh's per-point colours (4 bytes a point), NULL when it has none */
const guint8 *
lf_mesh_get_submesh_colors(
	LfMesh *self,
	guint   submesh
);

/*
 * lf_mesh_set_submesh_emission:
 * gaps G8: the submesh's own emission colour (@rgb, linear 0 .. n; NULL or
 * black for none): with an emission map (LF_MESH_MAP_EMISSION) the map
 * times it glows, without one the whole submesh glows in it.
 */
void
lf_mesh_set_submesh_emission(
	LfMesh       *self,
	guint         submesh,
	const gfloat *rgb
);

/* whether the submesh emits; @out_rgb (3 floats, optional) gets the colour */
gboolean
lf_mesh_get_submesh_emission(
	LfMesh *self,
	guint   submesh,
	gfloat *out_rgb
);

/* gaps G8: the moving glTF behind a rest-pose mesh; the mesh owns @rig */
void
lf_mesh_set_rig(
	LfMesh    *self,
	LfMeshRig *rig
);

LfMeshRig *
lf_mesh_get_rig(LfMesh *self);

/*
 * The pack-gaps unit: what a mod prefab adds besides its triangles.
 *
 * Particle systems (#LfParticleFxDef, placed with the mesh by the scenes
 * that add it; docs/mods/models.org): @defs (LfParticleFxDef*, may be
 * NULL to clear) is referenced.
 */
void
lf_mesh_set_particles(
	LfMesh    *self,
	GPtrArray *defs
);

/* (transfer none) (nullable): the particle systems */
GPtrArray *
lf_mesh_get_particles(LfMesh *self);

/*
 * LfMeshCustomDoor:
 * Daggerfall Unity's CustomDoor on a prefab, in the mesh's engine model
 * space (Unity's (x, y, -z), as the batch places the mesh): the trigger
 * box's @centre and @size, the door's @normal (CustomDoor.InitDoors():
 * along the box's thinnest horizontal side, pointing away from the
 * model's centre), its @type, the classic door it links (@copied, -1
 * none) and whether the model's classic doors are switched off.
 */
typedef struct {
	LfStaticDoorType type;
	gint             copied;
	gboolean         disable_classic;
	gfloat           centre[3];
	gfloat           size[3];
	gfloat           normal[3];
} LfMeshCustomDoor;

/* @doors (LfMeshCustomDoor, may be NULL to clear) is referenced */
void
lf_mesh_set_custom_doors(
	LfMesh *self,
	GArray *doors
);

/* (transfer none) (nullable): the custom doors */
GArray *
lf_mesh_get_custom_doors(LfMesh *self);

/*
 * LfMeshSpinnerClock:
 * @LF_MESH_SPINNER_ALWAYS: turns at any hour
 * @LF_MESH_SPINNER_WORKDAY: turns from @work_start to @work_end o'clock
 *
 * When an #LfMeshSpinner turns.
 */
typedef enum {
	LF_MESH_SPINNER_ALWAYS,
	LF_MESH_SPINNER_WORKDAY
} LfMeshSpinnerClock;

/*
 * LfMeshSpinner:
 * pack-finish: a part of a mod prefab that turns (a windmill's sails,
 * docs/mods/models.org "Spinning parts"), kept out of its owner's
 * triangles.  @mesh is in the owner's Daggerfall model space (placed
 * with the owner's transform); it turns about @axis (unit) through
 * @pivot.  @rpm is turns a minute (right-handed about @axis; the sign
 * is the direction) while @clock allows.  When @world_axis is set,
 * @axis is a scene axis and the turn is applied outside the owner's
 * placement; otherwise @axis and @pivot are both in the owner's engine
 * model space and the turn is multiplied by that placement.  @pivot is
 * always in the owner's engine model space.  @sound_clip is a
 * DAGGER.SND index looped at the pivot, or -1; the distances are that
 * emitter's attenuation when a clip is set.  @name is "<prefab>/<node>"
 * for logs.  Reference counted through lf_mesh_spinner_ref() / unref().
 */
typedef struct {
	gint                ref_count;
	LfMesh             *mesh;
	gfloat              pivot[3];
	gfloat              axis[3];
	gfloat              rpm;
	LfMeshSpinnerClock  clock;
	gint                work_start;
	gint                work_end;
	gboolean            world_axis;
	gint                sound_clip;
	gfloat              sound_min;
	gfloat              sound_max;
	gfloat              sound_rolloff;
	gchar              *name;
} LfMeshSpinner;

/* a new spinner holding a reference to @mesh (axis +Y, always, no clip) */
LfMeshSpinner *lf_mesh_spinner_new(LfMesh *mesh, const gchar *name);
LfMeshSpinner *lf_mesh_spinner_ref(LfMeshSpinner *spinner);
void           lf_mesh_spinner_unref(LfMeshSpinner *spinner);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMeshSpinner, lf_mesh_spinner_unref)

/* whether @spinner turns at @hour (0-23) */
gboolean lf_mesh_spinner_turns_at(const LfMeshSpinner *spinner, gint hour);

/* @spinners (LfMeshSpinner*, may be NULL to clear) is referenced */
void
lf_mesh_set_spinners(
	LfMesh    *self,
	GPtrArray *spinners
);

/* (transfer none) (nullable): the spinning parts */
GPtrArray *
lf_mesh_get_spinners(LfMesh *self);

/*
 * pack-behaviours: a mod prefab that exists in winter only (the RMB
 * Resource Pack's DisableOutsideWinter): the scenes that place it draw
 * it, and run its particle systems, while their season is winter
 * (lf_scene_set_season(); docs/mods/models.org "Behaviours").
 */
void     lf_mesh_set_winter_only(LfMesh *self, gboolean winter_only);

/*
 * pack-behaviours: a submesh drawing Daggerfall texture @archive /
 * @record exactly, with no climate or season swap in the batch (a mod's
 * material swap names the variant itself), apart from the swapped ones
 * of the same texture.
 */
guint    lf_mesh_submesh_for_fixed_texture(LfMesh *self, guint archive, guint record);
gboolean lf_mesh_get_submesh_fixed(LfMesh *self, guint submesh);
gboolean lf_mesh_get_winter_only(LfMesh *self);

/*
 * LfMeshCropBatch:
 * pack-behaviours: a field of crop billboards a mod prefab lays (the RMB
 * Resource Pack's RMBCropBillboardBatch): TEXTURE.@archive record
 * @record (the component's own; a scene with a climate draws that
 * climate's TEXTURE.301 records instead) on a grid of spacing
 * 1 / (@density * CropDensity * 0.1) metres over @range metres (engine
 * model X and -Z, from -(int)range/2 to +(int)range/2), each moved by
 * ±@noise metres, none within @overlap metres of a compact model
 * standing in the field (lf_scene_geometry_add_static_mesh()).
 * @settings_mod is the settings id of the bundle the prefab came from
 * ("dfmod:NAME", interned, nullable): its CropDensity (default 6) is
 * read when the field is laid (dfmod-settings).
 */
typedef struct {
	guint        archive;
	guint        record;
	gfloat       density;
	gfloat       noise;
	gfloat       range[2];
	gfloat       overlap;
	const gchar *settings_mod;
} LfMeshCropBatch;

/* @batch is copied (NULL clears) */
void                   lf_mesh_set_crop_batch(LfMesh *self, const LfMeshCropBatch *batch);
const LfMeshCropBatch *lf_mesh_get_crop_batch(LfMesh *self);

G_END_DECLS

#endif /* LF_MESH_PRIVATE_H */

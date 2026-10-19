/*
 * lf-mw-nif-private.h - parsed NIF blocks, shared by the NIF reader,
 * the mesh builder and the animation builder
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One NifBlock per block of the file.  Only the fields of the block's
 * own kind are set; references are block indices (-1 for none) and are
 * range-checked by lf_mw_nif_new_from_bytes() so the builders can index
 * the block array directly.  Not installed and not introspected.
 */

#ifndef LF_MW_NIF_PRIVATE_H
#define LF_MW_NIF_PRIVATE_H

#include <glib.h>
#include "librefall.h"

G_BEGIN_DECLS

typedef enum {
	NIF_KIND_OTHER,
	NIF_KIND_NODE,
	NIF_KIND_TRI_SHAPE,        /* NiTriShape and NiTriStrips: geometry */
	NIF_KIND_PARTICLES,        /* NiParticles and subclasses: geometry, not drawn */
	NIF_KIND_LINES,
	NIF_KIND_GEOMETRY_DATA,    /* triangles filled for shapes and strips */
	NIF_KIND_TEXTURING,
	NIF_KIND_SOURCE_TEXTURE,
	NIF_KIND_MATERIAL,
	NIF_KIND_ALPHA,
	NIF_KIND_VERTEX_COLOR,
	NIF_KIND_ZBUFFER,
	NIF_KIND_WIREFRAME,
	NIF_KIND_STENCIL,
	NIF_KIND_PROPERTY,         /* other properties: flags only */
	NIF_KIND_SKIN_INSTANCE,
	NIF_KIND_SKIN_DATA,
	NIF_KIND_CONTROLLER,       /* any NiTimeController */
	NIF_KIND_KEYFRAME_DATA,
	NIF_KIND_TEXT_KEYS,
	NIF_KIND_STRING_EXTRA,
	NIF_KIND_EXTRA,            /* other extra data */
	NIF_KIND_SEQUENCE_HELPER,
	NIF_KIND_DYNAMIC_EFFECT,   /* lights, texture effects */
	NIF_KIND_CAMERA,
	NIF_KIND_DATA              /* controller data, palettes, pixel data, modifiers */
} NifKind;

/* NiTexturingProperty slots, in file order */
typedef enum {
	NIF_TEX_BASE,
	NIF_TEX_DARK,
	NIF_TEX_DETAIL,
	NIF_TEX_GLOSS,
	NIF_TEX_GLOW,
	NIF_TEX_BUMP,
	NIF_TEX_DECAL0,
	NIF_TEX_DECAL1,
	NIF_TEX_DECAL2,
	NIF_TEX_DECAL3,
	NIF_TEX_SLOTS
} NifTexSlot;

typedef struct {
	gboolean present;
	gint32   source;       /* NiSourceTexture */
	guint32  clamp_mode;
	guint32  filter_mode;
	guint32  uv_set;
} NifTexDesc;

/* one key: time and up to four components (quaternions are w x y z) */
typedef struct {
	gfloat time;
	gfloat value[4];
	gfloat forward[4];     /* quadratic tangents */
	gfloat backward[4];
	gfloat tbc[3];         /* tension, bias, continuity */
} NifKey;

typedef struct {
	guint32  interpolation;  /* LfMwKeyType */
	GArray  *keys;           /* NifKey, may be NULL when empty */
} NifKeyGroup;

typedef struct {
	guint32      rotation_type;
	GArray      *rotations;  /* NifKey quaternions, unless XYZ */
	NifKeyGroup  xyz[3];     /* XYZ rotation: Euler angle groups */
	NifKeyGroup  translations;
	NifKeyGroup  scales;
} NifKeyframe;

typedef struct {
	gfloat  rotation[9];
	gfloat  translation[3];
	gfloat  scale;
	guint   n_weights;
	guint16 *vertices;
	gfloat  *weights;
} NifBoneData;

typedef struct {
	gfloat       rotation[9];
	gfloat       translation[3];
	gfloat       scale;
	guint        n_bones;
	NifBoneData *bones;
} NifSkinData;

typedef struct {
	guint16  n_vertices;
	gfloat  *vertices;   /* 3 per vertex, NULL when absent */
	gfloat  *normals;    /* 3 per vertex */
	gfloat  *colors;     /* 4 per vertex */
	guint    n_uv_sets;
	gfloat  *uvs;        /* 2 per vertex per set, set-major */
	gfloat   center[3];
	gfloat   radius;
	guint    n_triangles;
	guint16 *triangles;  /* 3 per triangle (strips are converted) */
} NifGeomData;

typedef struct {
	gfloat  time;
	gchar  *text;
} NifTextKey;

/* gaps G8: one NiVisData key */
typedef struct {
	gfloat time;
	gboolean visible;
} NifVisKey;

/* gaps G8: one target of NiMorphData: its weight keys and vertex offsets */
typedef struct {
	NifKeyGroup  weights;
	gfloat      *offsets;   /* 3 per vertex */
} NifMorph;

/* gaps G8: a NiParticleSystemController's emitter */
typedef struct {
	gfloat  speed;
	gfloat  speed_variation;
	gfloat  declination;
	gfloat  declination_variation;
	gfloat  planar_angle;
	gfloat  planar_angle_variation;
	gfloat  initial_normal[3];
	gfloat  initial_color[4];
	gfloat  initial_size;
	gfloat  emit_start;
	gfloat  emit_stop;
	gfloat  birth_rate;
	gfloat  lifetime;
	gfloat  lifetime_variation;
	gboolean use_birth_rate;
	gboolean spawn_on_death;
	gfloat  emitter_dimensions[3];
	gint32  emitter;            /* the node particles are born at */
	guint16 max_particles;
	gint32  modifier;           /* the first particle modifier */
} NifEmitter;

typedef struct {
	gchar       *type_name;
	NifKind      kind;

	/* NiObjectNET */
	gchar       *name;
	gint32       extra_data;
	gint32       controller;

	/* NiAVObject (flags also hold NiProperty and controller flags) */
	guint16      flags;
	gfloat       translation[3];
	gfloat       rotation[9];
	gfloat       scale;
	GArray      *properties;   /* gint32 */

	/* NiNode */
	GArray      *children;     /* gint32 */
	GArray      *effects;      /* gint32 */

	/* NiGeometry; also the data reference of controllers */
	gint32       data;
	gint32       skin;

	NifGeomData *geom;

	/* NiTexturingProperty */
	guint32      apply_mode;
	NifTexDesc   textures[NIF_TEX_SLOTS];

	/* NiSourceTexture */
	gboolean     external;
	gchar       *file_name;
	gint32       pixel_data;

	/* NiPixelData and NiPalette (gaps G8): the first mip level, kept to decode */
	guint32      px_format;       /* 0 RGB, 1 RGBA, 2 palette, 3 palette with alpha, 4 .. 6 DXT1, 3, 5 */
	guint32      px_bpp;
	guint32      px_masks[4];     /* red, green, blue, alpha */
	gint32       px_palette;
	guint32      px_width;
	guint32      px_height;
	GBytes      *px_data;         /* the first mip's bytes */
	GBytes      *palette_data;    /* NiPalette: RGBA entries */

	/* NiMaterialProperty */
	gfloat       ambient[3];
	gfloat       diffuse[3];
	gfloat       specular[3];
	gfloat       emissive[3];
	gfloat       glossiness;
	gfloat       alpha;

	/* NiAlphaProperty */
	guint8       threshold;

	/* NiSkinInstance */
	gint32       skin_data;
	gint32       skeleton_root;
	GArray      *bones;        /* gint32 */

	NifSkinData *skin_info;

	/* NiTimeController */
	gint32       next_controller;
	gfloat       frequency;
	gfloat       phase;
	gfloat       start_time;
	gfloat       stop_time;
	gint32       target;

	NifKeyframe *keyframe;

	/* NiTextKeyExtraData (NifTextKey) */
	GArray      *text_keys;

	/* NiStringExtraData; the next extra data of any extra data */
	gchar       *string_value;
	gint32       next_extra;

	/* gaps G8: controller and particle data, kept for the effects */
	NifKeyGroup *float_keys;    /* NiFloatData (1), NiPosData (3), NiColorData (4) */
	guint        key_comps;
	NifKeyGroup *uv_groups;     /* NiUVData: u offset, v offset, u tiling, v tiling */
	GArray      *vis_keys;      /* NiVisData: NifVisKey */
	NifMorph    *morphs;        /* NiMorphData */
	guint        n_morphs;
	guint        morph_vertices;
	gboolean     morph_relative;
	NifEmitter  *emitter;       /* NiParticleSystemController, NiBSPArrayController */
	gfloat       modifier[10];  /* NiParticleGrowFade: grow, fade; NiGravity: decay,
	                             * force, type, position xyz, direction xyz */
} NifBlock;

/*
 * lf_mw_key_group_sample:
 * gaps G8: a key group of @ncomp components at @time (linear, quadratic
 * Hermite, TBC or constant, as the animation samples); FALSE without keys.
 */
gboolean
lf_mw_key_group_sample(
	const NifKeyGroup *group,
	guint              ncomp,
	gfloat             time,
	gfloat            *out
);

/* the parsed block @index (no range check beyond a g_return) */
const NifBlock *
lf_mw_nif_peek_block(
	LfMwNif *self,
	guint    index
);

G_END_DECLS

#endif /* LF_MW_NIF_PRIVATE_H */

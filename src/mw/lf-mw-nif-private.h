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
#include "mw/lf-mw-nif.h"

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
} NifBlock;

/* the parsed block @index (no range check beyond a g_return) */
const NifBlock *
lf_mw_nif_peek_block(
	LfMwNif *self,
	guint    index
);

G_END_DECLS

#endif /* LF_MW_NIF_PRIVATE_H */

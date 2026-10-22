/*
 * lf-test-dfmod.h - synthetic UnityFS / .dfmod bundles for the tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Writes minimal but structurally complete Daggerfall Unity mod bundles:
 * a UnityFS container (stored, LZ4, LZ4HC or LZMA blocks; blocks info
 * after the header or at the end), one serialized file with real type
 * trees (an AssetBundle with its m_Container, Texture2D, TextAsset,
 * AudioClip, MonoScript and Mesh objects, and the prefab classes:
 * GameObject, Transform, MeshFilter, MeshRenderer, Material,
 * MeshCollider, BoxCollider, SphereCollider, CapsuleCollider,
 * ParticleSystem (the modules librefall reads, plus a NoiseModule),
 * ParticleSystemRenderer, a RuntimeMaterials MonoBehaviour and a
 * CustomDoor MonoBehaviour, with Unity 2019's field layout and names),
 * the .resS node for streamed texture pixels
 * and the .resource node for FSB5 sound banks.  Only our own synthetic
 * content; no Unity or Daggerfall data.
 */

#ifndef LF_TEST_DFMOD_H
#define LF_TEST_DFMOD_H

#include <glib.h>

G_BEGIN_DECLS

typedef enum {
	LF_TEST_DFMOD_TEXTURE,   /* Texture2D: format, width, height, data, streamed */
	LF_TEST_DFMOD_TEXT,      /* TextAsset: data */
	LF_TEST_DFMOD_AUDIO,     /* AudioClip: data is the FSB5 bank */
	LF_TEST_DFMOD_SCRIPT,    /* MonoScript */
	LF_TEST_DFMOD_MESH,      /* Mesh: positions ... below (none: an empty mesh) */
	LF_TEST_DFMOD_TEXTURE_ARRAY, /* Texture2DArray (G8): format is the GraphicsFormat,
	                              * width, height, depth, data inline */
	LF_TEST_DFMOD_GAME_OBJECT,   /* refs: its components; inactive: m_IsActive 0 */
	LF_TEST_DFMOD_TRANSFORM,     /* owner, father, refs: children; v: position xyz,
	                              * rotation xyzw, scale xyz */
	LF_TEST_DFMOD_MESH_FILTER,   /* owner, refs[0]: the mesh */
	LF_TEST_DFMOD_MESH_RENDERER, /* owner, refs: the materials; inactive: disabled */
	LF_TEST_DFMOD_MATERIAL,      /* refs[0]: _MainTex; v: _Color rgba, then _MainTex
	                              * scale xy and offset xy at v[4 .. 7] (0 0 0 0: 1 1 0 0);
	                              * format: _Mode */
	LF_TEST_DFMOD_MESH_COLLIDER, /* owner, refs[0]: the mesh; inactive: disabled */
	LF_TEST_DFMOD_BOX_COLLIDER,  /* owner, v: centre xyz, size xyz; trigger: m_IsTrigger */
	LF_TEST_DFMOD_BEHAVIOUR,     /* RuntimeMaterials: owner, refs[0]: its MonoScript,
	                              * runtime: (slot, archive, record, climate) x n_runtime */
	/* the pack-gaps unit */
	LF_TEST_DFMOD_SPHERE_COLLIDER,   /* owner, v: centre xyz, radius; inactive: disabled */
	LF_TEST_DFMOD_CAPSULE_COLLIDER,  /* owner, v: centre xyz, radius, height; format: direction */
	LF_TEST_DFMOD_PARTICLE_SYSTEM,   /* owner, particles: the modules */
	LF_TEST_DFMOD_PARTICLE_RENDERER, /* owner, refs[0]: its material; format: render mode;
	                                  * inactive: disabled */
	LF_TEST_DFMOD_CUSTOM_DOOR        /* CustomDoor: owner, refs[0]: its MonoScript, refs[1]: the
	                                  * trigger BoxCollider (0: none); v: DoorType,
	                                  * StaticDoorCopied, DisableClassicDoors */
} LfTestDfmodKind;

/*
 * LfTestDfmodParticles:
 * A ParticleSystem's values (Unity units: metres, seconds, radians for
 * the start rotation, degrees for angles).  Curves are Hermite keys
 * (time, value, in slope, out slope); a zero key count writes a
 * constant.
 */
typedef struct {
	gfloat   duration;
	gfloat   simulation_speed;
	gboolean looping;
	gboolean prewarm;
	gboolean world;          /* moveWithTransform 1 */
	gfloat   lifetime;
	gfloat   speed;
	gfloat   size;
	gfloat   size_min;       /* > 0: start size random between size_min and size */
	gfloat   rate;
	gfloat   gravity;
	gfloat   start_color[4];
	gint     max_particles;
	gint     shape;          /* ParticleSystemShapeType; -1: the shape module off */
	gfloat   angle;
	gfloat   radius;
	gfloat   radius_thickness;
	gfloat   arc;
	gfloat   shape_rotation[3];
	gboolean size_enabled;
	guint    n_size_keys;
	gfloat   size_keys[4][4];
	gboolean color_enabled;
	guint    n_alpha;
	gfloat   alpha[4];
	gfloat   atime[4];       /* 0 .. 1 */
	gboolean velocity_enabled;
	gfloat   velocity[3];
	gboolean velocity_world;
	gboolean noise_enabled;  /* a module librefall does not simulate */
} LfTestDfmodParticles;

/* a reference to asset @i of the array (0 is a null reference) */
#define LF_TEST_DFMOD_REF(i) ((gint)(i) + 1)
/* a reference to an object the bundle does not have */
#define LF_TEST_DFMOD_DANGLING (-1)

typedef struct {
	LfTestDfmodKind  kind;
	const gchar     *name;       /* m_Name */
	const gchar     *container;  /* m_Container path, NULL to leave it out */
	gint             format;     /* textures: Unity TextureFormat */
	guint            width;
	guint            height;
	gboolean         streamed;   /* textures: pixels in the .resS node */
	GBytes          *data;       /* pixels / text / FSB5 bank */
	guint            depth;      /* texture arrays: layers */

	/* prefab objects: references are LF_TEST_DFMOD_REF(index), 0 none */
	gint             owner;      /* components: their GameObject */
	gint             father;     /* transforms */
	gint             refs[8];
	guint            n_refs;
	gfloat           v[10];
	gboolean         inactive;

	/* meshes: float positions (3), normals (3, nullable) and uvs (2,
	 * nullable) per vertex; indices in submeshes of the given counts, one
	 * after the other; wide: a 32-bit index buffer */
	const gfloat    *positions;
	const gfloat    *normals;
	const gfloat    *uvs;
	guint            n_vertices;
	guint            vertex_count;  /* written m_VertexCount when not 0 (malformed tests) */
	const guint32   *indices;
	const guint     *submesh_counts;
	guint            n_submeshes;
	gboolean         wide;
	const gint      *runtime;
	guint            n_runtime;

	/* the pack-gaps unit */
	gboolean         trigger;      /* box colliders: m_IsTrigger */
	gint             dst_blend;    /* materials: _DstBlend written when not 0 */
	gint             color_mode;   /* materials: _ColorMode written when not 0 */
	const LfTestDfmodParticles *particles;
} LfTestDfmodAsset;

typedef struct {
	guint32  sf_version;        /* serialized file version, 17 .. 22 (default 21) */
	guint    compression;       /* data blocks: 0 none, 1 lzma, 2 lz4, 3 lz4hc */
	guint    info_compression;  /* the blocks info, same codes */
	gboolean info_at_end;
	guint    block_size;        /* split the data into blocks this big (0: one) */
	gboolean no_type_trees;
} LfTestDfmodOptions;

/* the whole bundle file */
GBytes *lf_test_dfmod_build(const LfTestDfmodOptions *options,
                            const LfTestDfmodAsset *assets, guint n_assets);

/* writes the bundle to @path */
void lf_test_dfmod_write(const gchar *path, const LfTestDfmodOptions *options,
                         const LfTestDfmodAsset *assets, guint n_assets);

/* an FSB5 bank with one sample of @codec (2 = PCM16, 15 = Vorbis ...) */
GBytes *lf_test_fsb5(guint32 codec, guint channels, guint rate_index,
                     const guint8 *data, gsize length);

/*
 * The standard test mod: a ModInfo manifest (title "Test Mod", version
 * "1.2", author "librefall tests", one dependency "base-pack"), a 4x2
 * RGBA32 texture TEXTURE.210_3-0 stored inline, an 8x4 DXT1 texture
 * TEXTURE.302_1-0 streamed from .resS, a world-data JSON under
 * worlddata/, a CSV under a "text" folder, a PCM16 clip WATER and a
 * Vorbis clip MUSIC, a script and a mesh.  The pixel values are
 * documented in lf-test-dfmod.c.
 */
GBytes *lf_test_dfmod_standard(const LfTestDfmodOptions *options);

G_END_DECLS

#endif /* LF_TEST_DFMOD_H */

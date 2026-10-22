/*
 * lf-dfmod-private.h - .dfmod internals shared with the prefab reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not scanned.  LfDfmod (lf-dfmod.c) owns the
 * serialized files of a bundle; the prefab reader (lf-dfmod-prefab.c)
 * walks a prefab's GameObjects through them, and the model registry
 * (assets/lf-model-registry-prefab.c) turns the result into an LfMesh.
 * The tests poke at these directly.
 */

#ifndef LF_DFMOD_PRIVATE_H
#define LF_DFMOD_PRIVATE_H

#include "librefall.h"
#include "formats/lf-unity-private.h"

G_BEGIN_DECLS

/* ------------------------------------------------------------------ */
/* the bundle's objects                                               */
/* ------------------------------------------------------------------ */

/* the serialized files of @self, in node order (transfer none) */
guint             lf_dfmod_get_file_count(LfDfmod *self);
LfUnityAssetFile *lf_dfmod_get_file(LfDfmod *self, guint index);

/* the serialized file whose node an external reference names
 * ("archive:/CAB-x/CAB-x" or "CAB-x"), or -1 */
gint lf_dfmod_find_file_by_node(LfDfmod *self, const gchar *external);

/* which serialized file an asset lives in */
guint lf_dfmod_asset_get_file_index(LfDfmodAsset *asset);

/* the catalogued asset of object @path_id in file @file_index, or NULL */
LfDfmodAsset *lf_dfmod_find_object_asset(LfDfmod *self, guint file_index, gint64 path_id);

/* the bytes of a resource reference (m_StreamData / m_Resource) */
GBytes *lf_dfmod_read_resource(LfDfmod *self, const gchar *source, gint64 offset, gint64 size,
                               GError **error);

/* ------------------------------------------------------------------ */
/* prefabs (Daggerfall Unity's MeshReplacement)                       */
/* ------------------------------------------------------------------ */

/*
 * LfDfmodMaterial:
 * One Material of a prefab's renderers, as librefall draws it:
 * - @df_archive >= 0: a Daggerfall texture (the RuntimeMaterials
 *   component's entry for this slot);
 * - @named_archive >= 0: the material is named like a Daggerfall texture
 *   ("210_3-0", TextureReplacement.IsDaggerfallTexture()); the model
 *   registry draws that texture instead when a texture pack or mod
 *   replaces it, as MeshReplacement.FinaliseMaterials does;
 * - else @texture (a Texture2D of @texture_mod), scaled and offset like
 *   Unity's _MainTex_ST, times @color;
 * - else @color alone (no texture, or one that did not resolve: then
 *   @missing says why).
 */
typedef struct {
	gint          ref_count;
	gchar        *name;
	gchar        *key;           /* unique across bundles: "<mod>#<file>:<path id>" */
	LfDfmod      *texture_mod;   /* borrowed (the bundles stay mounted while prefabs are
	                              * read; a reference would cycle through the cache), nullable */
	LfDfmodAsset *texture;       /* referenced, nullable */
	gfloat        color[4];
	gfloat        scale[2];
	gfloat        offset[2];
	gboolean      cutout;        /* alpha tested or blended (_Mode, keywords, queue) */
	gint          df_archive;    /* -1 unless drawn with a Daggerfall texture */
	gint          df_record;
	gboolean      df_climate;    /* RuntimeMaterial.ApplyClimate */
	gint          named_archive; /* -1 unless named like a Daggerfall texture */
	gint          named_record;
	gchar        *missing;       /* why the texture reference did not resolve, nullable */
} LfDfmodMaterial;

LfDfmodMaterial *lf_dfmod_material_ref(LfDfmodMaterial *material);
void             lf_dfmod_material_unref(LfDfmodMaterial *material);

/*
 * LfDfmodPrefabPart:
 * One drawn mesh of a prefab: a MeshRenderer and the mesh of its
 * MeshFilter, with @matrix (column-major, Unity space) taking the
 * mesh's vertices into the prefab root's space.  The root's own position
 * and rotation are left out, its scale kept: MeshReplacement replaces
 * the root's position and rotation with the model's and multiplies its
 * scale.  @materials has one entry per material slot (NULL when the
 * slot is empty); submesh i draws slot i.
 */
typedef struct {
	gfloat       matrix[16];
	LfUnityMesh *mesh;
	GPtrArray   *materials;  /* LfDfmodMaterial* or NULL */
	gchar       *node;       /* the GameObject's path in the prefab, for logs */
} LfDfmodPrefabPart;

typedef enum {
	LF_DFMOD_COLLIDER_MESH,
	LF_DFMOD_COLLIDER_BOX
} LfDfmodColliderKind;

/* a MeshCollider (its mesh) or a BoxCollider (centre and size), in its
 * GameObject's space, @matrix to the prefab root as for parts */
typedef struct {
	LfDfmodColliderKind  kind;
	gfloat               matrix[16];
	LfUnityMesh         *mesh;
	gfloat               center[3];
	gfloat               size[3];
} LfDfmodPrefabCollider;

/*
 * LfDfmodPrefab:
 * A prefab read from its bundle: the drawn parts, the colliders, and
 * the components that were skipped (DFU scripts such as CustomDoor,
 * lights, particle systems, colliders librefall has no shape for) with
 * the references that did not resolve, for the logs.
 */
typedef struct {
	gint       ref_count;
	gchar     *name;
	gchar     *source;      /* "dfmod:<bundle>/<container or name>" */
	GPtrArray *parts;       /* LfDfmodPrefabPart* */
	GPtrArray *colliders;   /* LfDfmodPrefabCollider* */
	GPtrArray *skipped;     /* gchar*: "CustomDoor on 45000/door" ... */
	guint      n_nodes;     /* active GameObjects walked */
	guint      unresolved;  /* references that named nothing loadable */
	guint      n_triangles; /* drawn (submeshes with a material), over every part */
} LfDfmodPrefab;

LfDfmodPrefab *lf_dfmod_prefab_ref(LfDfmodPrefab *prefab);
void           lf_dfmod_prefab_unref(LfDfmodPrefab *prefab);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfDfmodPrefab, lf_dfmod_prefab_unref)

/*
 * lf_dfmod_load_prefab:
 * Reads the prefab @asset of @self: the Transform hierarchy from its
 * GameObject down (inactive GameObjects and disabled renderers and
 * colliders are left out, as Unity does), each MeshFilter's mesh with
 * its MeshRenderer's materials, the MeshCollider and BoxCollider
 * components, and the RuntimeMaterials component's Daggerfall textures.
 * References into another bundle (a serialized file listed among the
 * externals) are looked up in @mods (#LfDfmod, nullable); what still
 * does not resolve is logged and counted.  Meshes are decoded once per
 * bundle object and shared; the prefab is cached on @self.
 *
 * Fails with LF_ERROR_INVALID_DATA for a GameObject, Transform or Mesh
 * that does not read (malformed objects, broken hierarchies, cycles)
 * and with the mesh decoder's errors.
 */
LfDfmodPrefab *
lf_dfmod_load_prefab(
	LfDfmod       *self,
	LfDfmodAsset  *asset,
	GPtrArray     *mods,
	GError       **error
);

/* whether @self has a climate or season prefab ("<id>_Desert" ...) for @model_id */
gboolean lf_dfmod_has_prefab_variant(LfDfmod *self, guint32 model_id);

/* drops the cached prefabs and meshes of @self (lf_model_registry_clear_cache()) */
void lf_dfmod_clear_prefab_cache(LfDfmod *self);

/*
 * lf_dfmod_prefab_name_model:
 * What a prefab name stands for in MeshReplacement's naming:
 * "<id>" (a model id), "<id>_<Climate><Season>" or "<id>_Desert" (a
 * climate and season variant; @out_variant gets the part after '_'),
 * "<archive>_<record>" with a TEXTURE archive below 512 (a billboard).
 * Returns the model id, 0 for anything else (billboards included;
 * *@out_billboard tells them apart).
 */
guint32
lf_dfmod_prefab_name_model(
	const gchar  *name,
	const gchar **out_variant,
	gboolean     *out_billboard
);

G_END_DECLS

#endif /* LF_DFMOD_PRIVATE_H */

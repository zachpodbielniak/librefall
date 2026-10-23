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

#include <json-glib/json-glib.h>
#include "formats/lf-unity-private.h"
#include "world/lf-particle-fx-private.h"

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
	gboolean      df_fixed;      /* pack-behaviours: @df_archive as given, no climate swap */
	gint          named_archive; /* -1 unless named like a Daggerfall texture */
	gint          named_record;
	gchar        *missing;       /* why the texture reference did not resolve, nullable */
	gboolean      additive;      /* blends by adding (a particle shader's _Mode 4, _DstBlend One) */
	gboolean      has_tint;      /* @tint holds _TintColor (legacy particle shaders) */
	gboolean      color_mode_color; /* the Standard Particles shader's _ColorMode 4 (Color):
	                                 * the particle colour gives hue, not brightness */
	gfloat        tint[4];
} LfDfmodMaterial;

LfDfmodMaterial *lf_dfmod_material_ref(LfDfmodMaterial *material);
void             lf_dfmod_material_unref(LfDfmodMaterial *material);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfDfmodMaterial, lf_dfmod_material_unref)

/*
 * lf_dfmod_find_named_material:
 * pack-behaviours: the Material asset named @name ("10000_51-0", any
 * case) of the first bundle of @mods that has one, read as a prefab's
 * material (its _MainTex, colour and cutout); Daggerfall Unity's
 * TextureReplacement.TryImportMaterial() for a Daggerfall texture a mod
 * ships as a material.  NULL when none has it.
 */
LfDfmodMaterial *lf_dfmod_find_named_material(GPtrArray *mods, const gchar *name);

/*
 * LfDfmodSpinClock:
 * @LF_DFMOD_SPIN_CLOCK_ALWAYS: turns all day (sails in the wind)
 * @LF_DFMOD_SPIN_CLOCK_WORKDAY: turns while the mill works, from
 *   LF_DFMOD_SPIN_WORK_START to LF_DFMOD_SPIN_WORK_END o'clock, and
 *   stands still at night
 *
 * When a spin behaviour turns (docs/mods/models.org, "Spinning parts").
 */
typedef enum {
	LF_DFMOD_SPIN_CLOCK_ALWAYS,
	LF_DFMOD_SPIN_CLOCK_WORKDAY
} LfDfmodSpinClock;

#define LF_DFMOD_SPIN_WORK_START (6)
#define LF_DFMOD_SPIN_WORK_END   (20)

/*
 * Unity AudioSource defaults the windmill components leave in place:
 * 1 m min, 500 m max, rolloff 1 (inverse distance, the curve libregnum
 * documents as resembling Unity's logarithmic rolloff).
 */
#define LF_DFMOD_SPIN_SOUND_MIN      (1.0f)
#define LF_DFMOD_SPIN_SOUND_MAX      (500.0f)
#define LF_DFMOD_SPIN_SOUND_ROLLOFF  (1.0f)

/* DAGGER.SND index of ArenaFireDaemon (Daggerfall Unity's SoundClips, MIT) */
#define LF_DFMOD_SPIN_SOUND_CLIP     (11)

/*
 * LfDfmodSpinBehaviour:
 * A component a prefab's .imported text asset names that turns its
 * GameObject (Windmills of Daggerfall's Spin_Up, Spin_Desert and
 * SpinTime_Roller).  The components carry no fields.  The axis, the
 * speed, the clock and the clip are the behaviour of the pack's
 * unlicensed DLL, read as a behaviour reference and not copied
 * (docs/mods/models.org, "Spinning parts").  @axis is 0 X, 1 Y, 2 Z.
 * When @world is set it is a Unity world axis (Transform.Rotate
 * Space.World) and does not follow the GameObject's local matrix;
 * otherwise it is the GameObject's local axis.  @rpm is turns a minute,
 * right-handed about that axis after it is mapped into engine space
 * (the sign is the direction).  @sound_clip is a DAGGER.SND index looped
 * at the pivot, or -1.
 */
typedef struct {
	const gchar      *behaviour;
	gint              axis;
	gfloat            rpm;
	LfDfmodSpinClock  clock;
	gboolean          world;
	gint              sound_clip;
} LfDfmodSpinBehaviour;

/* the spin behaviour named @type ("$type" of an imported component), or NULL */
const LfDfmodSpinBehaviour *
lf_dfmod_spin_behaviour(const gchar *type);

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
	/* pack-finish: the spin behaviour turning this part (its own
	 * GameObject's or its nearest spinning ancestor's, from the prefab's
	 * .imported components; NULL for a still part), that GameObject's
	 * path and its matrix into the root's space (the turn is about one
	 * of its local axes, through its origin) */
	const LfDfmodSpinBehaviour *spin;
	gchar       *spin_node;
	gfloat       spin_matrix[16];
} LfDfmodPrefabPart;

typedef enum {
	LF_DFMOD_COLLIDER_MESH,
	LF_DFMOD_COLLIDER_BOX,
	LF_DFMOD_COLLIDER_SPHERE,
	LF_DFMOD_COLLIDER_CAPSULE
} LfDfmodColliderKind;

/* a MeshCollider (its mesh), a BoxCollider (centre and size), a
 * SphereCollider (centre, radius) or a CapsuleCollider (centre, radius,
 * height, direction 0 X, 1 Y, 2 Z), in its GameObject's space, @matrix to
 * the prefab root as for parts */
typedef struct {
	LfDfmodColliderKind  kind;
	gfloat               matrix[16];
	LfUnityMesh         *mesh;
	gfloat               center[3];
	gfloat               size[3];
	gfloat               radius;
	gfloat               height;
	gint                 direction;
	gboolean             spins;     /* on a spinning GameObject (or below one): not static */
} LfDfmodPrefabCollider;

/*
 * LfDfmodPrefabParticles:
 * A ParticleSystem with its ParticleSystemRenderer: what librefall
 * simulates of it (@params, lf-particle-fx-private.h), its GameObject's
 * @matrix to the prefab root as for parts, and the renderer's material
 * (referenced, nullable: no renderer or no material draws soft dots).
 */
typedef struct {
	gfloat              matrix[16];
	gchar              *node;
	LfParticleFxParams  params;
	LfDfmodMaterial    *material;
} LfDfmodPrefabParticles;

/*
 * LfDfmodCustomDoor:
 * Daggerfall Unity's CustomDoor component (Asset-Injection): a door
 * trigger box of the prefab.  @door_type is DFU's DoorTypes (0 none,
 * 1 building, 2 dungeon entrance, 3 dungeon exit), @copied
 * StaticDoorCopied (-1: a door of its own, else the classic door it
 * links), @disable_classic DisableClassicDoors.  @center and @size are
 * the trigger BoxCollider's, in the prefab root's Unity space as DFU
 * takes them (CustomDoor.InitDoors() reads them without the collider's
 * transform).
 */
typedef struct {
	gint     door_type;
	gint     copied;
	gboolean disable_classic;
	gfloat   center[3];
	gfloat   size[3];
} LfDfmodCustomDoor;

/* ------------------------------------------------------------------ */
/* pack-behaviours: the behaviour components the packs ship            */
/* (lf-dfmod-behaviours.c, docs/mods/models.org "Behaviours")          */
/* ------------------------------------------------------------------ */

/*
 * LfDfmodSwapTexture:
 * One material slot of a material swap document: a Daggerfall texture
 * (archive, record; @frame is read but every installed document says 0).
 */
typedef struct {
	gint archive;
	gint record;
	gint frame;
} LfDfmodSwapTexture;

/*
 * LfDfmodSwapSet:
 * The textures of one climate or region: @normal (defaultMaterials) out
 * of winter, @winter (winterMaterials) in it, slot by slot; @present is
 * FALSE for an empty entry ("ocean": {}), which keeps the prefab's own
 * materials.
 */
typedef struct {
	gboolean  present;
	GArray   *normal;   /* LfDfmodSwapTexture */
	GArray   *winter;   /* LfDfmodSwapTexture */
} LfDfmodSwapSet;

/* the climate entries of a document: CLIMATE.PAK 223 (ocean) .. 232
 * (haunted woodlands) at index value - 223, then "mountainHammerfell"
 * and "mountainBalfiera" (neither is a CLIMATE.PAK value) */
#define LF_DFMOD_SWAP_CLIMATES    (12)
#define LF_DFMOD_SWAP_HAMMERFELL  (10)
#define LF_DFMOD_SWAP_BALFIERA    (11)

typedef enum {
	LF_DFMOD_SWAP_BY_CLIMATE,
	LF_DFMOD_SWAP_BY_REGION
} LfDfmodSwapKind;

typedef struct {
	gchar          *name;     /* the region name as the document spells it */
	LfDfmodSwapSet  set;
} LfDfmodSwapRegion;

/*
 * LfDfmodMaterialSwap:
 * A material swap document: the text asset named like the prefab that
 * the RMB Resource Pack's RMBRocksMaterials, World of Daggerfall's
 * WODRocksMaterials and Daggerfall Expanded Textures'
 * DETCustomRuntimeMaterials (by climate) or DETCustomRegionMaterials
 * (by region, "regions": [...]) components stand for.  Reference counted,
 * immutable once read.
 */
typedef struct {
	gint             ref_count;
	LfDfmodSwapKind  kind;
	gchar           *behaviour;   /* the component's "$type" */
	LfDfmodSwapSet   climates[LF_DFMOD_SWAP_CLIMATES];
	GPtrArray       *regions;     /* LfDfmodSwapRegion*, by region kind */
} LfDfmodMaterialSwap;

LfDfmodMaterialSwap *lf_dfmod_material_swap_ref(LfDfmodMaterialSwap *swap);
void                 lf_dfmod_material_swap_unref(LfDfmodMaterialSwap *swap);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfDfmodMaterialSwap, lf_dfmod_material_swap_unref)

/*
 * lf_dfmod_material_swap_parse:
 * Reads a material swap document (JSON as Daggerfall Unity's mods write
 * it, read leniently: a comma before a closing bracket and integers with
 * leading zeros, both in the installed packs, are taken as meant).
 * Fails with LF_ERROR_INVALID_DATA for anything else that does not read
 * (not an object, a slot that is no {archive, record}, a negative
 * archive, more than 16 slots).
 */
LfDfmodMaterialSwap *
lf_dfmod_material_swap_parse(
	const gchar  *behaviour,
	const gchar  *data,
	gsize         size,
	GError      **error
);

/*
 * lf_dfmod_material_swap_pick:
 * The textures @swap gives a placement.  By region, the entry named
 * @region_name (any case).  By climate, for RMBRocksMaterials and
 * WODRocksMaterials: an empty entry (no defaultMaterials) falls back
 * once (desert2 to desert, swamp to rainforest, subtropical to desert,
 * mountainWoods to mountain, ocean and an empty hauntedWoodlands to
 * hauntedWoodlands then woodlands, an unknown climate to woodlands) and
 * stops if that entry is empty too; the "ocean" key is never used.
 * Mountain (226) then uses mountainBalfiera on the Isle of Balfiera,
 * mountainHammerfell in the seven Hammerfell regions while
 * @biomes_mounted, and mountainBalfiera in those regions when the biomes
 * bundle is not mounted, each only when that entry has any slot, else
 * the mountain entry.  Desert, desert2 and subtropical ignore @winter.
 * DETCustomRuntimeMaterials only redirects ocean to hauntedWoodlands
 * (else woodlands) and keeps @winter.  @winter picks winterMaterials
 * when that list is non-empty.  NULL keeps the prefab's own materials.
 */
const GArray *
lf_dfmod_material_swap_pick(
	const LfDfmodMaterialSwap *swap,
	gint                       world_climate,
	const gchar               *region_name,
	gboolean                   biomes_mounted,
	gboolean                   winter
);

/*
 * lf_dfmod_rmb_climate_snows:
 * Whether an RMB placement in @world_climate (CLIMATE.PAK, or -1 when
 * the scene has not been told) shows winter-only props.  Desert,
 * desert2 and subtropical never do.  Every other climate does, rainforest
 * and swamp included.  -1 does too: the caller treats "unset" as the
 * calendar alone.
 */
gboolean lf_dfmod_rmb_climate_snows(gint world_climate);

/* whether @type ("$type" of an imported component) names a material
 * swap behaviour (RMBRocksMaterials, WODRocksMaterials,
 * DETCustomRuntimeMaterials, DETCustomRegionMaterials) */
gboolean lf_dfmod_is_swap_behaviour(const gchar *type);

/*
 * LfDfmodCropBatch:
 * The RMB Resource Pack's RMBCropBillboardBatch: a field of crop
 * billboards of TEXTURE.@archive record @record laid in a grid over
 * @range (Unity units, metres; X and Z, centred on the prefab) with
 * @density points a metre, each moved by up to @noise of the spacing,
 * none within @overlap metres of a model standing in the field.
 */
typedef struct {
	gint   archive;
	gint   record;
	gfloat density;
	gfloat noise;
	gfloat range[2];
	gfloat overlap;
} LfDfmodCropBatch;

/*
 * LfDfmodCrop:
 * DET Harvestable Crops' DETHarvestableCrop on the billboard prefab
 * "<archive>_<record>": the crop flat, the seasons it yields in
 * (@seasons, a bit per LfWorldSeason), the ingredient group
 * (@group: LF_ITEM_GROUP_PLANT_INGREDIENTS1 or 2) with the ingredient of
 * each group (Daggerfall Unity's enum names, "Green_berries") and the
 * mod's own template index (@custom, 0 for none).
 */
typedef struct {
	gint    archive;
	gint    record;
	guint   seasons;
	gint    group;
	gchar  *ingredient[2];
	gint    custom;
} LfDfmodCrop;

void lf_dfmod_crop_clear(LfDfmodCrop *crop);

/*
 * lf_dfmod_read_crops:
 * Every DETHarvestableCrop of @self's "<archive>_<record>.imported" text
 * assets, appended to @out (LfDfmodCrop, its clear func set by the
 * caller).  A document that does not read, or a crop whose fields do
 * not (no season, an unknown group), is logged and skipped; returns how
 * many were skipped.
 */
guint
lf_dfmod_read_crops(
	LfDfmod *self,
	GArray  *out
);

/*
 * LfDfmodItemTemplate:
 * pack-close: one entry of a bundle's "ItemTemplates" text asset
 * (Daggerfall Unity's ItemTemplates.json of a mod: DET Harvestable Crops'
 * Cherries .. Tomato at 750 .. 760).
 */
typedef struct {
	gint      index;
	gchar    *name;
	gdouble   weight;
	gint      hit_points;
	gint      price;
	gint      enchantment;
	gint      rarity;
	gboolean  ingredient;
	gint      world_archive;
	gint      world_record;
	gint      player_archive;
	gint      player_record;
} LfDfmodItemTemplate;

void lf_dfmod_item_template_clear(LfDfmodItemTemplate *t);

/*
 * lf_dfmod_read_item_templates:
 * The entries of @self's "ItemTemplates" text asset appended to @out
 * (LfDfmodItemTemplate, its clear func set by the caller).  An entry
 * without an index, a name or sane numbers is logged and skipped; a
 * document that does not read is logged.  Returns the entries skipped.
 */
guint
lf_dfmod_read_item_templates(
	LfDfmod *self,
	GArray  *out
);

/*
 * lf_dfmod_parse_json_lenient:
 * A JSON document of a bundle read leniently (a comma before a closing
 * bracket, as Unity's serializers write it); NULL with @error.
 */
JsonNode *lf_dfmod_parse_json_lenient(const gchar *data, gsize size, GError **error);

/*
 * lf_dfmod_settings_class_init / lf_dfmod_settings_opened:
 * lf-dfmod-settings.c's part of LfDfmod: the "setting-changed" signal,
 * and a newly opened bundle joining the registry (and the default
 * settings store).
 */
void lf_dfmod_settings_class_init(GObjectClass *klass);
void lf_dfmod_settings_opened(LfDfmod *self);

/*
 * lf_dfmod_read_text:
 * crops-parity: the text of @key in @self's text database (the
 * "textdatabase" text asset, Daggerfall Unity's mod text table: a
 * "schema: *key, $text" header, then one `Key, "text"` row a line),
 * newly allocated; NULL when the bundle has no such table or key.  The
 * text is returned as written ("{0} acquired!": the caller fills the
 * placeholders).
 */
gchar *
lf_dfmod_read_text(
	LfDfmod     *self,
	const gchar *key
);

/* the text asset of @self named @name exactly (any case), or NULL */
LfDfmodAsset *lf_dfmod_find_text(LfDfmod *self, const gchar *name);

/*
 * LfDfmodPrefab:
 * A prefab read from its bundle: the drawn parts, the colliders, and
 * the particle systems, Daggerfall Unity's CustomDoor components, and the
 * components that were skipped (lights, other scripts, editor-only parts)
 * with the references that did not resolve, for the logs.
 */
typedef struct {
	gint       ref_count;
	gchar     *name;
	gchar     *source;      /* "dfmod:<bundle>/<container or name>" */
	GPtrArray *parts;       /* LfDfmodPrefabPart* */
	GPtrArray *colliders;   /* LfDfmodPrefabCollider* */
	GPtrArray *particles;   /* LfDfmodPrefabParticles* */
	GArray    *doors;       /* LfDfmodCustomDoor */
	GPtrArray *skipped;     /* gchar*: "Light on 45000/lamp" ... */
	GPtrArray *imported;    /* gchar*: every component of the prefab's .imported text asset,
	                         * "Spin_Up on 41600/Blade" (pack-finish) */
	guint      n_spinning;  /* GameObjects a spin behaviour turns */
	/* pack-behaviours: the root's behaviour components (lf-dfmod-behaviours.c) */
	LfDfmodMaterialSwap *swap;       /* a material swap document, nullable */
	gboolean             winter_only; /* DisableOutsideWinter */
	LfDfmodCropBatch    *crop_batch; /* RMBCropBillboardBatch, nullable */
	guint                n_behaviours; /* imported components acted on */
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
 * its MeshRenderer's materials, the MeshCollider, BoxCollider,
 * SphereCollider and CapsuleCollider components, the RuntimeMaterials
 * component's Daggerfall textures, every ParticleSystem with its
 * renderer's material, and the CustomDoor components.  The components
 * Daggerfall Unity's mod builder moved out of the prefab into the text
 * asset "<prefab>.imported" of the same bundle (ImportedComponent,
 * JSON keyed by child name) are listed in @imported; the spin behaviours
 * among them mark the parts they turn (a malformed .imported is logged
 * and counted unresolved, the prefab still reads).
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

/*
 * lf_dfmod_read_particle_system:
 * The ParticleSystem value @ps into @params (initialised here with
 * Unity's defaults; the caller clears it): the modules librefall
 * simulates, every other enabled module named in @params' skipped list
 * (lf-dfmod-particles.c).
 */
void
lf_dfmod_read_particle_system(
	LfUnityValue       *ps,
	LfParticleFxParams *params
);

/* the ParticleSystemRenderer value @renderer's render mode into @params */
void
lf_dfmod_read_particle_renderer(
	LfUnityValue       *renderer,
	LfParticleFxParams *params
);

/*
 * lf_dfmod_read_behaviours:
 * pack-behaviours: the root components of @prefab's "<name>.imported"
 * document that librefall acts on: a material swap (its document, the
 * text asset "<name>" of @self), DisableOutsideWinter, RMBCropBillboardBatch.
 * A swap document that does not read is logged and counted unresolved;
 * the prefab keeps its own materials.  lf_dfmod_load_prefab() calls it.
 */
void
lf_dfmod_read_behaviours(
	LfDfmod       *self,
	LfDfmodPrefab *prefab
);

/* whether the text assets "<id>" and "<id>.imported" of @self stand for a
 * material swap of prefab "<id>" (cheap: a name lookup, nothing parsed) */
gboolean lf_dfmod_has_material_swap(LfDfmod *self, const gchar *prefab_name);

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

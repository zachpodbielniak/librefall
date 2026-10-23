/*
 * lf-prefab-models.c - Daggerfall Unity prefabs as model replacements
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Parts ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop, http://www.dfworkshop.net):
 * Assets/Scripts/Utility/AssetInjection/MeshReplacement.cs (original
 * author Uncanny_Valley, contributor TheLacus): the lookup of
 * TryImportGameObject() / MakeModelKey() / GetName() (climate and season
 * names, then the id; mods searched by load order, highest priority
 * first, names in priority order within a mod), the placement of
 * ImportCustomGameobject() and the material swap of FinaliseMaterials().
 * See docs/licenses.org.
 *
 * CustomDoor.cs (TheLacus, Hazelnut): the door normal and size rule of
 * InitDoors() (the thinnest side of the trigger box, the normal's sign
 * the centre's on that axis).
 *
 * Where we differ (docs/mods/models.org): a prefab with nothing to draw
 * (Beautiful Cities and Beautiful Villages ship such empty placeholders
 * under the names of Rosy's Resources' models) is passed over instead of
 * hiding the model; a prefab without colliders collides with its drawn
 * triangles rather than not at all.  pack-finish: the parts a spin
 * behaviour turns are built into LfMeshSpinner meshes of their own
 * (lf_mesh_get_spinners()), out of the still triangles and the collision.
 *
 * Space: a prefab's vertices are in Unity's model space (left-handed,
 * Y up, Daggerfall Unity's MeshReader.GlobalScale of 0.025 per
 * Daggerfall unit).  DFU builds ARCH3D models as (x, -y, z) * 0.025 of
 * the Daggerfall points, so a Unity point becomes the Daggerfall point
 * (x, -y, z) * 40 and the builders place the LfMesh with the model
 * record's own transform, exactly as they place ARCH3D models.  Unity
 * points flip handedness on the way to the engine (lf-coords.h), so each
 * triangle is stored turned round (a, c, b) to stay front-facing; a
 * mirrored node (negative scale) turns it back.  Unity's texture rows
 * run bottom-up: v becomes 1 - v.
 */

#include "librefall.h"
#include "assets/lf-prefab-models-private.h"
#include "formats/lf-mesh-private.h"

#include <math.h>
#include <string.h>

/* Daggerfall units per Unity unit (1 / MeshReader.GlobalScale) */
#define DF_PER_UNITY (40.0f)

/* the shared material key of untextured prefab materials (their colour
 * rides on the points) */
#define WHITE_KEY        "prefab#white"
#define WHITE_CUTOUT_KEY "prefab#white-cutout"

struct _LfPrefabModels {
	LfAssets      *assets;       /* weak */
	gboolean       climate_known;
	LfClimateBase  climate;
	LfWorldSeason  season;
	GHashTable    *meshes;       /* LfDfmodAsset* -> LfMesh* (NULL: nothing drawn) */
	GHashTable    *empties;      /* LfDfmodAsset* -> empty LfMesh*, prefabs that draw nothing
	                              * standing for ids ARCH3D lacks */
	guint          converted_empty;
	GHashTable    *images;       /* material key -> GrlImage* */
	guint          converted;
	GPtrArray     *mods;         /* the mounted bundles, top first (mounted_mods()) */
	guint          mods_overlays; /* the VFS's overlay count when @mods was listed */
	/* pack-behaviours: where the next models stand, for material swaps */
	gboolean       location_known;
	gint           world_climate; /* CLIMATE.PAK 223 .. 232, -1 unknown */
	gint           region;        /* region index, -1 unknown */
	gboolean       winter;
	GHashTable    *swapped;      /* "<asset>|<swap key>" -> LfMesh* of a swapping prefab */
	guint          n_swapped;    /* meshes built with swapped materials */
};

static void
mesh_unref_nullable(gpointer data)
{
	if (data != NULL)
		lf_mesh_unref((LfMesh *)data);
}

LfPrefabModels *
lf_prefab_models_new(LfAssets *assets)
{
	LfPrefabModels *self;

	self = g_new0(LfPrefabModels, 1);
	self->assets = assets;
	self->meshes = g_hash_table_new_full(g_direct_hash, g_direct_equal,
	                                     (GDestroyNotify)lf_dfmod_asset_unref, mesh_unref_nullable);
	self->images = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->empties = g_hash_table_new_full(g_direct_hash, g_direct_equal,
	                                      (GDestroyNotify)lf_dfmod_asset_unref,
	                                      (GDestroyNotify)lf_mesh_unref);
	self->swapped = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)lf_mesh_unref);
	self->world_climate = -1;
	self->region = -1;
	return self;
}

void
lf_prefab_models_free(LfPrefabModels *self)
{
	if (self == NULL)
		return;
	g_hash_table_unref(self->meshes);
	g_hash_table_unref(self->images);
	g_hash_table_unref(self->empties);
	g_hash_table_unref(self->swapped);
	g_clear_pointer(&self->mods, g_ptr_array_unref);
	g_free(self);
}

void
lf_prefab_models_set_climate(
	LfPrefabModels *self,
	gboolean        known,
	LfClimateBase   base,
	LfWorldSeason   season
){
	self->climate_known = known;
	self->climate = base;
	self->season = season;
}

guint
lf_prefab_models_get_count(LfPrefabModels *self)
{
	return self->converted;
}

guint
lf_prefab_models_get_empty_count(LfPrefabModels *self)
{
	return self->converted_empty;
}

void
lf_prefab_models_clear(LfPrefabModels *self)
{
	g_hash_table_remove_all(self->meshes);
	g_hash_table_remove_all(self->images);
	g_hash_table_remove_all(self->empties);
	g_hash_table_remove_all(self->swapped);
	g_clear_pointer(&self->mods, g_ptr_array_unref);
	self->converted = 0;
	self->converted_empty = 0;
	self->n_swapped = 0;
}

void
lf_prefab_models_set_location(
	LfPrefabModels *self,
	gboolean        known,
	gint            world_climate,
	gint            region,
	gboolean        winter
){
	self->location_known = known;
	self->world_climate = known ? world_climate : -1;
	self->region = known ? region : -1;
	self->winter = known && winter;
}

guint
lf_prefab_models_get_swapped_count(LfPrefabModels *self)
{
	return self->n_swapped;
}

/*
 * swap_key:
 * What a material swap of @swap depends on where the models stand now:
 * the climate (and Hammerfell) and the season for a climate document,
 * the region and the season for a region document.  The textures a
 * placement draws are those of lf_prefab_models_pick_swap().
 */
static GPtrArray *mounted_mods(LfPrefabModels *self);

/* World of Daggerfall - Biomes is a bundle of its own (its GUID). */
static gboolean
wod_biomes_mounted(LfPrefabModels *self)
{
	g_autoptr(GPtrArray) mods = NULL;
	guint i;

	mods = mounted_mods(self);
	for (i = 0; i < mods->len; i++)
		if (lf_dfmod_is_wod_biomes((LfDfmod *)g_ptr_array_index(mods, i)))
			return TRUE;
	return FALSE;
}

static gchar *
swap_key(
	LfPrefabModels            *self,
	const LfDfmodMaterialSwap *swap
){
	if (swap->kind == LF_DFMOD_SWAP_BY_REGION)
		return g_strdup_printf("r%d:w%d", self->region, self->winter ? 1 : 0);
	/* the region (Balfiera, the seven Hammerfell names) and whether the
	 * biomes bundle is mounted, not the region race */
	return g_strdup_printf("c%d:r%d:b%d:w%d", self->world_climate, self->region,
	                       wod_biomes_mounted(self) ? 1 : 0, self->winter ? 1 : 0);
}

const GArray *
lf_prefab_models_pick_swap(
	LfPrefabModels            *self,
	const LfDfmodMaterialSwap *swap
){
	const gchar *region_name;

	if (swap == NULL || !self->location_known)
		return NULL;
	region_name = self->region >= 0 ? lf_maps_file_get_region_name((guint)self->region) : NULL;
	return lf_dfmod_material_swap_pick(swap, self->world_climate, region_name,
	                                   wod_biomes_mounted(self), self->winter);
}

/* ------------------------------------------------------------------ */
/* naming (MeshReplacement.GetName)                                   */
/* ------------------------------------------------------------------ */

gchar *
lf_prefab_models_variant_name(
	guint32        model_id,
	LfClimateBase  base,
	LfWorldSeason  season
){
	static const gchar *const climates[] = { "Desert", "Mountain", "Temperate", "Swamp" };
	static const gchar *const seasons[] = { "Fall", "Spring", "Summer", "Winter" };
	guint c;
	guint s;

	c = (guint)base < G_N_ELEMENTS(climates) ? (guint)base : (guint)LF_CLIMATE_BASE_TEMPERATE;
	s = (guint)season < G_N_ELEMENTS(seasons) ? (guint)season : (guint)LF_WORLD_SEASON_SUMMER;
	/* the desert has no seasons in Daggerfall Unity's names */
	if (base == LF_CLIMATE_BASE_DESERT)
		return g_strdup_printf("%u_%s", model_id, climates[c]);
	return g_strdup_printf("%u_%s%s", model_id, climates[c], seasons[s]);
}

/*
 * mounted_mods:
 * The mounted bundles, the one that wins first (transfer full).  Listed
 * again whenever the VFS's overlay stack changed size (a bundle mounted
 * or unmounted), since every model lookup asks.
 */
static GPtrArray *
mounted_mods(LfPrefabModels *self)
{
	LfVfs *vfs;
	guint count;
	guint i;

	vfs = lf_assets_get_vfs(self->assets);
	count = lf_vfs_get_overlay_count(vfs);
	if (self->mods == NULL || self->mods_overlays != count) {
		g_autoptr(GPtrArray) sources = NULL;

		g_clear_pointer(&self->mods, g_ptr_array_unref);
		self->mods = g_ptr_array_new_with_free_func(g_object_unref);
		self->mods_overlays = count;
		sources = lf_vfs_get_sources(vfs);
		for (i = 0; i < sources->len; i++) {
			GObject *source;

			source = (GObject *)g_ptr_array_index(sources, i);
			if (LF_IS_DFMOD(source))
				g_ptr_array_add(self->mods, g_object_ref(source));
		}
	}
	return g_ptr_array_ref(self->mods);
}

gchar *
lf_prefab_models_dup_climate_key(
	LfPrefabModels *self,
	guint32         model_id
){
	g_autoptr(GPtrArray) mods = NULL;
	g_autofree gchar *name = NULL;
	guint i;

	mods = mounted_mods(self);
	for (i = 0; i < mods->len; i++) {
		if (lf_dfmod_has_prefab_variant((LfDfmod *)g_ptr_array_index(mods, i), model_id)) {
			if (!self->climate_known)
				return g_strdup_printf("%u/-", model_id);
			return lf_prefab_models_variant_name(model_id, self->climate, self->season);
		}
	}
	/* pack-behaviours: a prefab whose materials follow the climate, the
	 * region and the season (its document beside it) is cached per place
	 * and season; the bundle that has the prefab first decides */
	name = g_strdup_printf("%u", model_id);
	for (i = 0; i < mods->len; i++) {
		LfDfmod *mod;

		mod = (LfDfmod *)g_ptr_array_index(mods, i);
		if (lf_dfmod_find_prefab(mod, name) == NULL)
			continue;
		if (!lf_dfmod_has_material_swap(mod, name))
			return NULL;
		return g_strdup_printf("%u/swap:c%d:r%d:b%d:w%d", model_id, self->world_climate, self->region,
		                       wod_biomes_mounted(self) ? 1 : 0, self->winter ? 1 : 0);
	}
	return NULL;
}

/*
 * swapped_mesh:
 * pack-behaviours: when @asset is a prefab with a material swap
 * document, its mesh for where the models stand now (the textures
 * lf_prefab_models_pick_swap() gives, the prefab's own where none),
 * built once per document entry and cached by it.  NULL without @error
 * for a prefab without a swap (the caller converts it as before).
 */
static LfMesh *
swapped_mesh(
	LfPrefabModels  *self,
	LfDfmod         *mod,
	LfDfmodAsset    *asset,
	GPtrArray       *mods,
	guint32          model_id,
	LfMesh          *original,
	GError         **error
){
	g_autoptr(LfDfmodPrefab) prefab = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *where = NULL;
	const GArray *textures;
	LfMesh *mesh;

	if (!lf_dfmod_has_material_swap(mod, lf_dfmod_asset_get_name(asset)))
		return NULL;
	prefab = lf_dfmod_load_prefab(mod, asset, mods, error);
	if (prefab == NULL) {
		g_prefix_error(error, "%s: ", lf_dfmod_get_name(mod));
		return NULL;
	}
	if (prefab->swap == NULL || !lf_prefab_models_draws(prefab))
		return NULL;
	where = swap_key(self, prefab->swap);
	key = g_strdup_printf("%p|%u|%s", (gpointer)asset, model_id, where);
	mesh = (LfMesh *)g_hash_table_lookup(self->swapped, key);
	if (mesh != NULL)
		return lf_mesh_ref(mesh);
	textures = lf_prefab_models_pick_swap(self, prefab->swap);
	mesh = lf_prefab_models_build(self->assets, prefab, model_id, original, self->images, textures, mods,
	                              error);
	if (mesh == NULL)
		return NULL;
	g_debug("models: prefab %s of %s drawn for %s with %s materials (%s)", prefab->name,
	        lf_dfmod_get_name(mod), where, textures != NULL ? "swapped" : "its own",
	        prefab->swap->behaviour);
	g_hash_table_insert(self->swapped, g_steal_pointer(&key), lf_mesh_ref(mesh));
	self->converted++;
	if (textures != NULL)
		self->n_swapped++;
	return mesh;
}

LfMesh *
lf_prefab_models_get(
	LfPrefabModels  *self,
	guint32          model_id,
	LfMesh          *original,
	GError         **error
){
	g_autoptr(GPtrArray) mods = NULL;
	g_autofree gchar *variant = NULL;
	g_autofree gchar *base = NULL;
	const gchar *names[2];
	LfDfmodAsset *empty;
	LfDfmod *empty_mod;
	guint n_names;
	guint i;
	guint j;
	guint k;

	mods = mounted_mods(self);
	if (mods->len == 0)
		return NULL;
	base = g_strdup_printf("%u", model_id);
	n_names = 0;
	if (self->climate_known) {
		variant = lf_prefab_models_variant_name(model_id, self->climate, self->season);
		names[n_names++] = variant;
	}
	names[n_names++] = base;

	/* TryImportGameObject: the mods by load order, the one that wins
	 * first; within a mod, the names by priority */
	empty = NULL;
	empty_mod = NULL;
	for (i = 0; i < mods->len; i++) {
		LfDfmod *mod;

		mod = (LfDfmod *)g_ptr_array_index(mods, i);
		for (k = 0; k < n_names; k++) {
			g_autoptr(LfDfmodPrefab) prefab = NULL;
			LfDfmodAsset *asset;
			gpointer cached;
			LfMesh *mesh;

			asset = lf_dfmod_find_prefab(mod, names[k]);
			if (asset == NULL)
				continue;
			if (g_hash_table_lookup_extended(self->meshes, asset, NULL, &cached)) {
				if (cached != NULL)
					return lf_mesh_ref((LfMesh *)cached);
				/* nothing to draw: passed over */
				if (empty == NULL) {
					empty = asset;
					empty_mod = mod;
				}
				continue;
			}

			/* pack-behaviours: a swapping prefab's mesh for this place */
			mesh = swapped_mesh(self, mod, asset, mods, model_id, original, error);
			if (mesh != NULL)
				return mesh;
			if (error != NULL && *error != NULL)
				return NULL;

			prefab = lf_dfmod_load_prefab(mod, asset, mods, error);
			if (prefab == NULL) {
				g_prefix_error(error, "%s: ", lf_dfmod_get_name(mod));
				return NULL;
			}
			if (!lf_prefab_models_draws(prefab)) {
				g_debug("models: prefab %s of %s draws nothing (%u node(s), %u unresolved "
				        "reference(s)); passed over for model %u", names[k],
				        lf_dfmod_get_name(mod), prefab->n_nodes, prefab->unresolved, model_id);
				g_hash_table_insert(self->meshes, lf_dfmod_asset_ref(asset), NULL);
				if (empty == NULL) {
					empty = asset;
					empty_mod = mod;
				}
				continue;
			}
			mesh = lf_prefab_models_build(self->assets, prefab, model_id, original, self->images,
			                              NULL, NULL, error);
			if (mesh == NULL)
				return NULL;
			for (j = 0; j < prefab->skipped->len; j++)
				g_debug("models: prefab %s of %s: %s skipped", names[k], lf_dfmod_get_name(mod),
				        (const gchar *)g_ptr_array_index(prefab->skipped, j));
			g_debug("models: model %u drawn from prefab %s (%u triangle(s), %u collider(s), "
			        "%u particle system(s))", model_id, prefab->source,
			        lf_mesh_get_triangle_count(mesh), prefab->colliders->len, prefab->particles->len);
			g_hash_table_insert(self->meshes, lf_dfmod_asset_ref(asset), lf_mesh_ref(mesh));
			self->converted++;
			return mesh;
		}
	}

	/* only prefabs with nothing to draw, and no ARCH3D model to fall back
	 * on: the prefab is what Daggerfall Unity places (an empty object, a
	 * particle system librefall does not draw), so the model is there but
	 * draws and collides with nothing, rather than missing */
	if (empty != NULL && original == NULL) {
		g_autofree gchar *source = NULL;
		LfMesh *mesh;

		mesh = (LfMesh *)g_hash_table_lookup(self->empties, empty);
		if (mesh != NULL)
			return lf_mesh_ref(mesh);
		source = g_strdup_printf("dfmod:%s/%s", lf_dfmod_get_name(empty_mod),
		                         lf_dfmod_asset_get_container(empty) != NULL ?
		                         lf_dfmod_asset_get_container(empty) :
		                         lf_dfmod_asset_get_name(empty));
		mesh = lf_mesh_new(model_id, 0.0f);
		lf_mesh_set_replacement(mesh, NULL, source, LF_MESH_COLLISION_NONE);
		g_debug("models: model %u is prefab %s, which draws nothing", model_id, source);
		g_hash_table_insert(self->empties, lf_dfmod_asset_ref(empty), lf_mesh_ref(mesh));
		self->converted++;
		self->converted_empty++;
		return mesh;
	}
	return NULL;
}

/*
 * lf_prefab_models_get_named:
 * ModManager.TryGetAsset<GameObject>(@name) over the mounted bundles,
 * the one that wins first: the first prefab of that name that draws
 * something, converted once and cached with the model-id prefabs.  A
 * prefab that draws nothing is passed over (logged once); NULL without
 * @error when no bundle has a drawable prefab of that name.
 */
LfMesh *
lf_prefab_models_get_named(
	LfPrefabModels  *self,
	const gchar     *name,
	GError         **error
){
	g_autoptr(GPtrArray) mods = NULL;
	guint i;
	guint j;

	mods = mounted_mods(self);
	for (i = 0; i < mods->len; i++) {
		g_autoptr(LfDfmodPrefab) prefab = NULL;
		LfDfmodAsset *asset;
		gpointer cached;
		LfDfmod *mod;
		LfMesh *mesh;

		mod = (LfDfmod *)g_ptr_array_index(mods, i);
		asset = lf_dfmod_find_prefab(mod, name);
		if (asset == NULL)
			continue;
		if (g_hash_table_lookup_extended(self->meshes, asset, NULL, &cached)) {
			if (cached != NULL)
				return lf_mesh_ref((LfMesh *)cached);
			continue;
		}
		/* pack-behaviours: a swapping prefab's mesh for this place */
		mesh = swapped_mesh(self, mod, asset, mods, 0, NULL, error);
		if (mesh != NULL)
			return mesh;
		if (error != NULL && *error != NULL)
			return NULL;
		prefab = lf_dfmod_load_prefab(mod, asset, mods, error);
		if (prefab == NULL) {
			g_prefix_error(error, "%s: ", lf_dfmod_get_name(mod));
			return NULL;
		}
		if (!lf_prefab_models_draws(prefab)) {
			g_debug("models: prefab %s of %s draws nothing (%u node(s), %u unresolved "
			        "reference(s)); passed over", name, lf_dfmod_get_name(mod),
			        prefab->n_nodes, prefab->unresolved);
			g_hash_table_insert(self->meshes, lf_dfmod_asset_ref(asset), NULL);
			continue;
		}
		mesh = lf_prefab_models_build(self->assets, prefab, 0, NULL, self->images, NULL, NULL, error);
		if (mesh == NULL)
			return NULL;
		for (j = 0; j < prefab->skipped->len; j++)
			g_debug("models: prefab %s of %s: %s skipped", name, lf_dfmod_get_name(mod),
			        (const gchar *)g_ptr_array_index(prefab->skipped, j));
		g_hash_table_insert(self->meshes, lf_dfmod_asset_ref(asset), lf_mesh_ref(mesh));
		self->converted++;
		return mesh;
	}
	return NULL;
}

/* ------------------------------------------------------------------ */
/* conversion                                                         */
/* ------------------------------------------------------------------ */

/* a column-major Unity matrix applied to a point */
static void
apply_point(
	const gfloat *m,
	const gfloat *in,
	gfloat       *out
){
	out[0] = m[0] * in[0] + m[4] * in[1] + m[8] * in[2] + m[12];
	out[1] = m[1] * in[0] + m[5] * in[1] + m[9] * in[2] + m[13];
	out[2] = m[2] * in[0] + m[6] * in[1] + m[10] * in[2] + m[14];
}

/* the inverse transpose of the upper 3x3 of @m (row-major @n), and its determinant */
static gfloat
normal_matrix(
	const gfloat *m,
	gfloat       *n
){
	gfloat a[9];
	gfloat det;
	guint r;
	guint c;

	/* a: row-major copy of the 3x3 */
	for (r = 0; r < 3; r++) {
		for (c = 0; c < 3; c++)
			a[r * 3 + c] = m[c * 4 + r];
	}
	det = a[0] * (a[4] * a[8] - a[5] * a[7]) -
	      a[1] * (a[3] * a[8] - a[5] * a[6]) +
	      a[2] * (a[3] * a[7] - a[4] * a[6]);
	/* the cofactor matrix over the determinant is the inverse transpose
	 * (the normals are normalized afterwards; the sign matters for a
	 * mirrored node) */
	{
		gfloat k;

		k = fabsf(det) > 1e-30f ? 1.0f / det : 1.0f;
		n[0] = (a[4] * a[8] - a[5] * a[7]) * k;
		n[1] = -(a[3] * a[8] - a[5] * a[6]) * k;
		n[2] = (a[3] * a[7] - a[4] * a[6]) * k;
		n[3] = -(a[1] * a[8] - a[2] * a[7]) * k;
		n[4] = (a[0] * a[8] - a[2] * a[6]) * k;
		n[5] = -(a[0] * a[7] - a[1] * a[6]) * k;
		n[6] = (a[1] * a[5] - a[2] * a[4]) * k;
		n[7] = -(a[0] * a[5] - a[2] * a[3]) * k;
		n[8] = (a[0] * a[4] - a[1] * a[3]) * k;
	}
	return det;
}

/* Unity root space -> Daggerfall units */
static void
unity_to_df(
	const gfloat *u,
	gfloat       *df
){
	df[0] = u[0] * DF_PER_UNITY;
	df[1] = -u[1] * DF_PER_UNITY;
	df[2] = u[2] * DF_PER_UNITY;
}

/* how a material slot is drawn */
typedef struct {
	guint    submesh;
	gboolean df;           /* a Daggerfall texture: UVs in texels */
	gboolean white;        /* the material's colour rides on the points */
	gfloat   width;
	gfloat   height;
	gfloat   scale[2];
	gfloat   offset[2];
	guint8   color[4];     /* the points' colour for white submeshes */
} Target;

static guint8
color_byte(gfloat v)
{
	return (guint8)(CLAMP(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

/* the Daggerfall texture a material draws, or FALSE */
static gboolean
material_df_texture(
	LfAssets              *assets,
	const LfDfmodMaterial *m,
	guint                 *archive,
	guint                 *record
){
	g_autofree gchar *loose = NULL;

	if (m->df_archive >= 0) {
		*archive = (guint)m->df_archive;
		*record = (guint)m->df_record;
		return TRUE;
	}
	/* FinaliseMaterials: a material named "AAA_R-0" draws the Daggerfall
	 * material when a replacement texture exists among the loose files
	 * (here: any texture override of the VFS) */
	if (m->named_archive < 0)
		return FALSE;
	loose = lf_dfu_find_texture(lf_assets_get_vfs(assets), (guint)m->named_archive,
	                            (guint)m->named_record, 0, LF_DFU_TEXTURE_MAP_ALBEDO, NULL);
	if (loose == NULL)
		return FALSE;
	*archive = (guint)m->named_archive;
	*record = (guint)m->named_record;
	return TRUE;
}

/*
 * resolve_target:
 * The submesh of @mesh a material draws into, creating it: a Daggerfall
 * texture (RuntimeMaterials, or FinaliseMaterials' swap), the material's
 * own texture (decoded once per texture, cached in @images), or the
 * shared white texture; the material's colour rides on the points.
 */
static void
resolve_target(
	LfAssets              *assets,
	LfMesh                *mesh,
	const LfDfmodPrefab   *prefab,
	const LfDfmodMaterial *m,
	GHashTable            *images,
	Target                *t
){
	GrlImage *image;
	guint archive;
	guint record;
	guint8 color[4];

	memset(t, 0, sizeof(*t));
	t->scale[0] = t->scale[1] = 1.0f;
	t->width = t->height = 1.0f;
	color[0] = color_byte(m->color[0]);
	color[1] = color_byte(m->color[1]);
	color[2] = color_byte(m->color[2]);
	color[3] = color_byte(m->color[3]);

	/* --- a Daggerfall texture (climate swaps and packs apply in the batch) --- */
	if (material_df_texture(assets, m, &archive, &record)) {
		g_autoptr(GError) error = NULL;
		guint w;
		guint h;

		if (lf_assets_get_texture_size(assets, archive, record, &w, &h, &error)) {
			t->df = TRUE;
			t->width = (gfloat)w;
			t->height = (gfloat)h;
			t->submesh = m->df_fixed ? lf_mesh_submesh_for_fixed_texture(mesh, archive, record) :
			             lf_mesh_submesh_for_texture(mesh, archive, record);
			memset(t->color, 0xff, sizeof(t->color));
			return;
		}
		g_debug("models: prefab %s: material %s: TEXTURE.%03u %u: %s; drawn untextured",
		        prefab->name, m->name, archive, record, error->message);
	}

	/* --- the material's own texture --- */
	/* keyed by the texture, not the material: materials sharing a
	 * texture share its GPU texture and its batch material (their colours
	 * ride on the points), so the static batch draws one call for them */
	if (m->texture != NULL) {
		g_autofree gchar *key = NULL;

		key = g_strdup_printf("%s#tex:%u:%" G_GINT64_FORMAT "%s", lf_dfmod_get_name(m->texture_mod),
		                      lf_dfmod_asset_get_file_index(m->texture),
		                      lf_dfmod_asset_get_path_id(m->texture), m->cutout ? "#cutout" : "");
		image = (GrlImage *)g_hash_table_lookup(images, key);
		if (image == NULL) {
			g_autoptr(GError) error = NULL;
			g_autoptr(GBytes) rgba = NULL;
			guint w;
			guint h;

			rgba = lf_dfmod_decode_texture(m->texture_mod, m->texture, &w, &h, &error);
			if (rgba != NULL && w > 0 && h > 0) {
				image = grl_image_new_from_pixels((gint)w, (gint)h,
				                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
				                                  (const guint8 *)g_bytes_get_data(rgba, NULL));
				if (image != NULL)
					g_hash_table_insert(images, g_strdup(key), image);
			} else {
				g_debug("models: prefab %s: material %s: %s; drawn untextured", prefab->name,
				        m->name, error != NULL ? error->message : "an empty texture");
			}
		}
		if (image != NULL) {
			static const guint8 white[4] = { 255, 255, 255, 255 };

			t->submesh = lf_mesh_submesh_for_image(mesh, key, image, white, m->cutout);
			t->white = TRUE;   /* the material's colour on the points */
			t->scale[0] = m->scale[0];
			t->scale[1] = m->scale[1];
			t->offset[0] = m->offset[0];
			t->offset[1] = m->offset[1];
			memcpy(t->color, color, sizeof(t->color));
			return;
		}
	}

	/* --- untextured: one white texture shared by every such material --- */
	if (m->missing != NULL)
		g_debug("models: prefab %s: material %s: %s; drawn untextured", prefab->name, m->name,
		        m->missing);
	{
		const gchar *key;
		static const guint8 white[4] = { 255, 255, 255, 255 };

		key = m->cutout ? WHITE_CUTOUT_KEY : WHITE_KEY;
		image = (GrlImage *)g_hash_table_lookup(images, key);
		if (image == NULL) {
			image = grl_image_new_from_pixels(1, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, white);
			g_hash_table_insert(images, g_strdup(key), image);
		}
		t->white = TRUE;
		t->submesh = lf_mesh_submesh_for_image(mesh, key, image, white, m->cutout);
		memcpy(t->color, color, sizeof(t->color));
	}
}

/* adds the triangles of one submesh of a part */
static void
add_triangles(
	LfMesh                  *mesh,
	const LfDfmodPrefabPart *part,
	const LfUnitySubmesh    *sub,
	const Target            *t,
	const gfloat            *nmat,
	gboolean                 mirrored
){
	const LfUnityMesh *um;
	guint i;

	um = part->mesh;
	for (i = 0; i + 2 < sub->n_indices; i += 3) {
		LfMeshPoint face[3];
		guint8 rgba[12];
		guint corner[3];
		gfloat e1[3];
		gfloat e2[3];
		gfloat flat[3];
		gfloat len;
		guint k;

		/* turned round for the mirror into the engine's handedness */
		corner[0] = sub->indices[i];
		corner[1] = mirrored ? sub->indices[i + 1] : sub->indices[i + 2];
		corner[2] = mirrored ? sub->indices[i + 2] : sub->indices[i + 1];

		for (k = 0; k < 3; k++) {
			gfloat root[3];
			gfloat df[3];

			apply_point(part->matrix, &um->positions[(gsize)corner[k] * 3], root);
			unity_to_df(root, df);
			face[k].x = df[0];
			face[k].y = df[1];
			face[k].z = df[2];
		}

		/* the face normal: front faces wind counter-clockwise in the
		 * engine, which the Daggerfall conversion keeps (a rotation) */
		for (k = 0; k < 3; k++) {
			e1[k] = (&face[1].x)[k] - (&face[0].x)[k];
			e2[k] = (&face[2].x)[k] - (&face[0].x)[k];
		}
		flat[0] = e1[1] * e2[2] - e1[2] * e2[1];
		flat[1] = e1[2] * e2[0] - e1[0] * e2[2];
		flat[2] = e1[0] * e2[1] - e1[1] * e2[0];
		len = sqrtf(flat[0] * flat[0] + flat[1] * flat[1] + flat[2] * flat[2]);
		if (len < 1e-9f || !isfinite(len))
			continue;   /* degenerate: nothing to draw or collide */

		for (k = 0; k < 3; k++) {
			gfloat n[3];

			if (um->normals != NULL) {
				const gfloat *src;
				gfloat nl;

				src = &um->normals[(gsize)corner[k] * 3];
				n[0] = nmat[0] * src[0] + nmat[1] * src[1] + nmat[2] * src[2];
				n[1] = -(nmat[3] * src[0] + nmat[4] * src[1] + nmat[5] * src[2]);
				n[2] = nmat[6] * src[0] + nmat[7] * src[1] + nmat[8] * src[2];
				nl = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
				if (nl > 1e-12f && isfinite(nl)) {
					n[0] /= nl;
					n[1] /= nl;
					n[2] /= nl;
				} else {
					n[0] = flat[0] / len;
					n[1] = flat[1] / len;
					n[2] = flat[2] / len;
				}
			} else {
				n[0] = flat[0] / len;
				n[1] = flat[1] / len;
				n[2] = flat[2] / len;
			}
			face[k].nx = n[0];
			face[k].ny = n[1];
			face[k].nz = n[2];

			/* UVs: _MainTex_ST, then Unity's bottom-up rows flipped */
			if (um->uvs != NULL) {
				gfloat u;
				gfloat v;

				u = um->uvs[(gsize)corner[k] * 2] * t->scale[0] + t->offset[0];
				v = um->uvs[(gsize)corner[k] * 2 + 1] * t->scale[1] + t->offset[1];
				face[k].u = u * t->width;
				face[k].v = (1.0f - v) * t->height;
			} else {
				face[k].u = 0.0f;
				face[k].v = 0.0f;
			}

			/* the points' colour: the mesh's own times a white
			 * submesh's material colour */
			if (um->colors != NULL) {
				guint c;

				for (c = 0; c < 4; c++)
					rgba[k * 4 + c] = (guint8)(((guint)um->colors[(gsize)corner[k] * 4 + c] *
					                            t->color[c] + 127u) / 255u);
			} else {
				memcpy(&rgba[k * 4], t->color, 4);
			}
		}
		if (um->colors != NULL || t->white)
			lf_mesh_add_face_colored(mesh, t->submesh, face, rgba, 3);
		else
			lf_mesh_add_face(mesh, t->submesh, face, 3);
	}
}

/* one triangle of a collider in root space, as a Daggerfall face */
static void
collider_triangle(
	LfMesh       *collider,
	guint         submesh,
	const gfloat *matrix,
	const gfloat *a,
	const gfloat *b,
	const gfloat *c
){
	LfMeshPoint face[3];
	const gfloat *corner[3];
	guint k;

	memset(face, 0, sizeof(face));
	/* the winding does not matter to collision; keep the drawn rule */
	corner[0] = a;
	corner[1] = c;
	corner[2] = b;
	for (k = 0; k < 3; k++) {
		gfloat root[3];
		gfloat df[3];

		apply_point(matrix, corner[k], root);
		unity_to_df(root, df);
		face[k].x = df[0];
		face[k].y = df[1];
		face[k].z = df[2];
	}
	lf_mesh_add_face(collider, submesh, face, 3);
}

/* a collider triangle unless it has no area (a pole's, a doubled ring's) */
static void
round_triangle(
	LfMesh       *collider,
	guint         submesh,
	const gfloat *matrix,
	const gfloat *a,
	const gfloat *b,
	const gfloat *c
){
	gfloat u[3];
	gfloat v[3];
	gfloat n[3];
	guint k;

	for (k = 0; k < 3; k++) {
		u[k] = b[k] - a[k];
		v[k] = c[k] - a[k];
	}
	n[0] = u[1] * v[2] - u[2] * v[1];
	n[1] = u[2] * v[0] - u[0] * v[2];
	n[2] = u[0] * v[1] - u[1] * v[0];
	if (n[0] * n[0] + n[1] * n[1] + n[2] * n[2] < 1e-14f)
		return;
	collider_triangle(collider, submesh, matrix, a, b, c);
}

/* rings and segments of a sphere's or a capsule's triangles */
#define ROUND_RINGS    (6)
#define ROUND_SEGMENTS (10)

/*
 * round_collider:
 * A SphereCollider or CapsuleCollider as triangles: a UV sphere of
 * ROUND_RINGS x ROUND_SEGMENTS (its two halves pulled apart along the
 * capsule's axis by its straight middle), about its centre, through its
 * GameObject's matrix.  Unity scales a sphere by the largest axis scale;
 * the matrix scales it per axis here (an ellipsoid when the node is
 * scaled unevenly), which only differs for such nodes.
 */
static void
round_collider(
	LfMesh                      *collider,
	guint                        submesh,
	const LfDfmodPrefabCollider *c
){
	gfloat ring[ROUND_RINGS + 2][ROUND_SEGMENTS][3];
	gfloat half;
	guint axis;
	guint r;
	guint s;

	axis = c->kind == LF_DFMOD_COLLIDER_CAPSULE ? (guint)CLAMP(c->direction, 0, 2) : 1;
	half = c->kind == LF_DFMOD_COLLIDER_CAPSULE ? MAX(c->height * 0.5f - c->radius, 0.0f) : 0.0f;

	/* --- the points: rings from one pole to the other along @axis; the
	 * equator twice, once with each half, so the capsule's straight
	 * middle is the band between them (no height for a sphere) --- */
	for (r = 0; r < ROUND_RINGS + 2; r++) {
		gfloat theta;
		gfloat along;
		gfloat across;
		gfloat shift;
		guint step;

		step = r <= ROUND_RINGS / 2 ? r : r - 1;
		theta = (gfloat)G_PI * (gfloat)step / (gfloat)ROUND_RINGS;
		along = cosf(theta) * c->radius;
		across = sinf(theta) * c->radius;
		shift = r <= ROUND_RINGS / 2 ? half : -half;
		for (s = 0; s < ROUND_SEGMENTS; s++) {
			gfloat phi;
			gfloat p[3];

			phi = 2.0f * (gfloat)G_PI * (gfloat)s / (gfloat)ROUND_SEGMENTS;
			p[axis] = along + shift;
			p[(axis + 1) % 3] = cosf(phi) * across;
			p[(axis + 2) % 3] = sinf(phi) * across;
			ring[r][s][0] = c->center[0] + p[0];
			ring[r][s][1] = c->center[1] + p[1];
			ring[r][s][2] = c->center[2] + p[2];
		}
	}

	/* --- quads between neighbouring rings (the poles' and a sphere's
	 * doubled equator's degenerate triangles add nothing to collide) --- */
	for (r = 0; r + 1 < ROUND_RINGS + 2; r++) {
		for (s = 0; s < ROUND_SEGMENTS; s++) {
			guint t;

			t = (s + 1) % ROUND_SEGMENTS;
			round_triangle(collider, submesh, c->matrix, ring[r][s], ring[r + 1][s], ring[r + 1][t]);
			round_triangle(collider, submesh, c->matrix, ring[r][s], ring[r + 1][t], ring[r][t]);
		}
	}
}

/* the colliders as one mesh, NULL when the prefab has none */
static LfMesh *
build_collider(
	const LfDfmodPrefab *prefab,
	guint32              object_id
){
	g_autoptr(LfMesh) collider = NULL;
	guint submesh;
	guint i;

	if (prefab->colliders->len == 0)
		return NULL;
	collider = lf_mesh_new(object_id, 0.0f);
	submesh = lf_mesh_submesh_for_texture(collider, 0, 0);
	for (i = 0; i < prefab->colliders->len; i++) {
		const LfDfmodPrefabCollider *c;

		c = (const LfDfmodPrefabCollider *)g_ptr_array_index(prefab->colliders, i);
		/* pack-finish: a spinning part does not stand in the static
		 * collision (the tower collides, the sails do not) */
		if (c->spins)
			continue;
		if (c->kind == LF_DFMOD_COLLIDER_MESH) {
			guint s;

			for (s = 0; s < c->mesh->n_submeshes; s++) {
				const LfUnitySubmesh *sub;
				guint t;

				sub = &c->mesh->submeshes[s];
				for (t = 0; t + 2 < sub->n_indices; t += 3)
					collider_triangle(collider, submesh, c->matrix,
					                  &c->mesh->positions[(gsize)sub->indices[t] * 3],
					                  &c->mesh->positions[(gsize)sub->indices[t + 1] * 3],
					                  &c->mesh->positions[(gsize)sub->indices[t + 2] * 3]);
			}
		} else if (c->kind == LF_DFMOD_COLLIDER_SPHERE || c->kind == LF_DFMOD_COLLIDER_CAPSULE) {
			round_collider(collider, submesh, c);
		} else {
			/* a BoxCollider: its eight corners, twelve triangles */
			static const guint quads[6][4] = {
				{ 0, 1, 3, 2 }, { 4, 6, 7, 5 }, { 0, 4, 5, 1 },
				{ 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 5, 7, 3 }
			};
			gfloat corner[8][3];
			guint q;

			for (q = 0; q < 8; q++) {
				corner[q][0] = c->center[0] + ((q & 1) ? 0.5f : -0.5f) * c->size[0];
				corner[q][1] = c->center[1] + ((q & 2) ? 0.5f : -0.5f) * c->size[1];
				corner[q][2] = c->center[2] + ((q & 4) ? 0.5f : -0.5f) * c->size[2];
			}
			for (q = 0; q < 6; q++) {
				collider_triangle(collider, submesh, c->matrix, corner[quads[q][0]],
				                  corner[quads[q][1]], corner[quads[q][2]]);
				collider_triangle(collider, submesh, c->matrix, corner[quads[q][0]],
				                  corner[quads[q][2]], corner[quads[q][3]]);
			}
		}
	}
	if (lf_mesh_get_triangle_count(collider) == 0)
		return NULL;
	return (LfMesh *)g_steal_pointer(&collider);
}

/*
 * particle_image:
 * The texture a particle material draws (decoded once per texture, kept
 * in @images under @key), or NULL: no texture, or one that does not
 * decode (logged; the particles draw as soft dots).
 */
static GrlImage *
particle_image(
	const LfDfmodPrefab   *prefab,
	const LfDfmodMaterial *m,
	GHashTable            *images,
	gchar                **key
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) rgba = NULL;
	GrlImage *image;
	guint w;
	guint h;

	*key = NULL;
	if (m == NULL || m->texture == NULL)
		return NULL;
	*key = g_strdup_printf("%s#tex:%u:%" G_GINT64_FORMAT "#particles", lf_dfmod_get_name(m->texture_mod),
	                       lf_dfmod_asset_get_file_index(m->texture), lf_dfmod_asset_get_path_id(m->texture));
	image = (GrlImage *)g_hash_table_lookup(images, *key);
	if (image != NULL)
		return image;
	rgba = lf_dfmod_decode_texture(m->texture_mod, m->texture, &w, &h, &error);
	if (rgba == NULL || w == 0 || h == 0) {
		g_debug("models: prefab %s: particle material %s: %s; drawn as dots", prefab->name, m->name,
		        error != NULL ? error->message : "an empty texture");
		g_clear_pointer(key, g_free);
		return NULL;
	}
	image = grl_image_new_from_pixels((gint)w, (gint)h, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
	                                  (const guint8 *)g_bytes_get_data(rgba, NULL));
	if (image == NULL) {
		g_clear_pointer(key, g_free);
		return NULL;
	}
	g_hash_table_insert(images, g_strdup(*key), image);
	return image;
}

/* the prefab's particle systems onto @mesh (lf_mesh_set_particles()) */
static void
build_particles(
	const LfDfmodPrefab *prefab,
	LfMesh              *mesh,
	GHashTable          *images
){
	g_autoptr(GPtrArray) defs = NULL;
	guint i;

	if (prefab->particles->len == 0)
		return;
	defs = g_ptr_array_new_with_free_func((GDestroyNotify)lf_particle_fx_def_unref);
	for (i = 0; i < prefab->particles->len; i++) {
		g_autofree gchar *key = NULL;
		g_autofree gchar *name = NULL;
		const LfDfmodPrefabParticles *rec;
		LfParticleFxParams params;
		GrlImage *image;
		guint c;

		rec = (const LfDfmodPrefabParticles *)g_ptr_array_index(prefab->particles, i);
		/* a copy the definition takes over (its skipped list duplicated) */
		params = rec->params;
		params.skipped = g_strdup(rec->params.skipped);
		image = particle_image(prefab, rec->material, images, &key);
		if (rec->material != NULL) {
			/* the material's colour (or a legacy shader's tint) and blend */
			for (c = 0; c < 4; c++)
				params.tint[c] = rec->material->has_tint ? rec->material->tint[c] : rec->material->color[c];
			params.additive = rec->material->additive;
			params.color_hue = rec->material->color_mode_color;
		}
		name = g_strdup_printf("%s/%s", prefab->name, rec->node);
		g_ptr_array_add(defs, lf_particle_fx_def_new(&params, rec->matrix, image, key, name));
		lf_particle_fx_params_clear(&params);
	}
	lf_mesh_set_particles(mesh, defs);
}

/*
 * build_doors:
 * CustomDoor.InitDoors() for a door of its own: the door faces the
 * trigger box's thinnest side (X, then Z, then Y, the first strictly
 * thinnest), its normal's sign that of the box centre on that axis,
 * and the box made as deep as it is wide on that axis so the hit test
 * finds it.  Engine model space is Unity's with Z flipped.
 */
static void
build_doors(
	const LfDfmodPrefab *prefab,
	LfMesh              *mesh
){
	g_autoptr(GArray) doors = NULL;
	guint i;

	if (prefab->doors->len == 0)
		return;
	doors = g_array_new(FALSE, TRUE, sizeof(LfMeshCustomDoor));
	for (i = 0; i < prefab->doors->len; i++) {
		const LfDfmodCustomDoor *d;
		LfMeshCustomDoor door;
		gfloat size[3];
		gfloat normal[3] = { 0.0f, 0.0f, 0.0f };
		guint k;

		d = &g_array_index(prefab->doors, LfDfmodCustomDoor, i);
		memset(&door, 0, sizeof(door));
		switch (d->door_type) {
		case 1:
			door.type = LF_STATIC_DOOR_TYPE_BUILDING;
			break;
		case 2:
			door.type = LF_STATIC_DOOR_TYPE_DUNGEON_ENTRANCE;
			break;
		case 3:
			door.type = LF_STATIC_DOOR_TYPE_DUNGEON_EXIT;
			break;
		default:
			g_debug("models: prefab %s: CustomDoor %u of type %d leads nowhere; left out",
			        prefab->name, i, d->door_type);
			continue;
		}
		for (k = 0; k < 3; k++)
			size[k] = fabsf(d->size[k]);
		if (size[0] < size[2] && size[0] < size[1]) {
			normal[0] = d->center[0] < 0.0f ? -1.0f : 1.0f;
			size[0] = size[2];
		} else if (size[2] < size[0] && size[2] < size[1]) {
			normal[2] = d->center[2] < 0.0f ? -1.0f : 1.0f;
			size[2] = size[0];
		} else if (size[1] < size[0] && size[1] < size[2]) {
			normal[1] = d->center[1] < 0.0f ? -1.0f : 1.0f;
		}
		door.copied = d->copied;
		door.disable_classic = d->disable_classic;
		door.centre[0] = d->center[0];
		door.centre[1] = d->center[1];
		door.centre[2] = -d->center[2];
		memcpy(door.size, size, sizeof(size));
		door.normal[0] = normal[0];
		door.normal[1] = normal[1];
		door.normal[2] = -normal[2];
		g_array_append_val(doors, door);
	}
	if (doors->len > 0)
		lf_mesh_set_custom_doors(mesh, doors);
}

/* the triangles of @part's submeshes that have a material into @mesh */
/* the temperate ground set (TEXTURE.302): the batch's climate swap
 * draws the location's own set and its winter or rain variant */
#define GROUND_TEMPERATE (302)

/*
 * ground_placeholder:
 * pack-behaviours: the RMB Resource Pack's rock and mound prefabs draw
 * materials named after the ground tiles' records, "Dirt_1-0",
 * "Grass_2-0", "Stone_3-0" (the terrain's record 1 dirt, 2 grass, 3
 * stone, as their documents' entries say: woodlands' Grass_2-0 is
 * TEXTURE.302 record 2).  TRUE with the record for such a name.
 */
static gboolean
ground_placeholder(
	const gchar *name,
	guint       *out_record
){
	static const gchar *const prefixes[] = { "Water_", "Dirt_", "Grass_", "Stone_" };
	guint i;

	if (name == NULL)
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS(prefixes); i++) {
		const gchar *rest;
		gchar *end;
		guint64 record;

		if (!g_str_has_prefix(name, prefixes[i]))
			continue;
		rest = name + strlen(prefixes[i]);
		record = g_ascii_strtoull(rest, &end, 10);
		if (end == rest || *end != '-' || record != i)
			return FALSE;
		*out_record = (guint)record;
		return TRUE;
	}
	return FALSE;
}

static void
add_part(
	LfAssets                *assets,
	LfMesh                  *mesh,
	LfDfmodPrefab           *prefab,
	const LfDfmodPrefabPart *part,
	GHashTable              *images,
	const GArray            *swap,
	GPtrArray               *mods
){
	gfloat nmat[9];
	gboolean mirrored;
	guint record;
	guint s;

	mirrored = normal_matrix(part->matrix, nmat) < 0.0f;
	for (s = 0; s < part->mesh->n_submeshes; s++) {
		const LfDfmodMaterial *m;
		Target t;

		if (part->mesh->submeshes[s].n_indices == 0)
			continue;
		/* Unity draws submesh i with material slot i; a submesh
		 * without a material is not drawn */
		m = s < part->materials->len ?
		    (const LfDfmodMaterial *)g_ptr_array_index(part->materials, s) : NULL;
		if (m == NULL) {
			g_debug("models: prefab %s: %s submesh %u has no material; not drawn",
			        prefab->name, part->node, s);
			continue;
		}
		/* pack-behaviours: slot s of a material swap draws its Daggerfall
		 * texture (climate swaps and texture packs apply in the batch);
		 * the rest of the material (cutout, colour) stays the slot's */
		if (swap != NULL && s < swap->len) {
			const LfDfmodSwapTexture *st;
			g_autoptr(LfDfmodMaterial) named = NULL;
			g_autofree gchar *name = NULL;
			LfDfmodMaterial swapped;

			/* TextureReplacement: a mod's material "<archive>_<record>-<frame>"
			 * first (Daggerfall Expanded Textures' 10000 and World of
			 * Daggerfall's 2000 .. 2005 are only that), else the Daggerfall
			 * texture as named, no climate swap on top */
			st = &g_array_index(swap, LfDfmodSwapTexture, s);
			name = g_strdup_printf("%d_%d-%d", st->archive, st->record, st->frame);
			named = mods != NULL ? lf_dfmod_find_named_material(mods, name) : NULL;
			if (named != NULL && named->texture != NULL) {
				swapped = *named;
				swapped.cutout = swapped.cutout || m->cutout;
			} else {
				swapped = *m;
				swapped.df_archive = st->archive;
				swapped.df_record = st->record;
				swapped.df_fixed = TRUE;
				swapped.named_archive = -1;
			}
			resolve_target(assets, mesh, prefab, &swapped, images, &t);
		} else if (prefab->swap != NULL && ground_placeholder(m->name, &record)) {
			LfDfmodMaterial ground;

			/* a swapping prefab's placeholder ("Grass_2-0") where its
			 * document names nothing (an empty entry, an unknown place):
			 * the ground set's record of that name, which the batch swaps
			 * for the climate and the season as it swaps the terrain */
			ground = *m;
			ground.df_archive = GROUND_TEMPERATE;
			ground.df_record = (gint)record;
			ground.df_fixed = FALSE;
			ground.named_archive = -1;
			resolve_target(assets, mesh, prefab, &ground, images, &t);
		} else {
			resolve_target(assets, mesh, prefab, m, images, &t);
		}
		add_triangles(mesh, part, &part->mesh->submeshes[s], &t, nmat, mirrored);
	}
}

/*
 * build_spinners:
 * pack-finish: the parts a spin behaviour turns, one LfMesh per spinning
 * GameObject (in the owner's Daggerfall model space).  The pivot is the
 * GameObject's origin in the engine's model space.  A world axis is the
 * Unity basis mapped the same way (it does not follow the matrix); a
 * local axis is that column.  Returns the spinners (NULL: none).
 */
static GPtrArray *
build_spinners(
	LfAssets      *assets,
	LfDfmodPrefab *prefab,
	guint32        object_id,
	GHashTable    *images,
	const GArray  *swap,
	GPtrArray     *mods
){
	g_autoptr(GPtrArray) spinners = NULL;
	guint p;

	for (p = 0; p < prefab->parts->len; p++) {
		const LfDfmodPrefabPart *part;
		g_autoptr(LfMesh) mesh = NULL;
		g_autofree gchar *name = NULL;
		LfMeshSpinner *spinner;
		const gfloat *sm;
		gfloat df[3];
		gfloat dir[3];
		gboolean seen;
		guint q;

		part = (const LfDfmodPrefabPart *)g_ptr_array_index(prefab->parts, p);
		if (part->spin == NULL)
			continue;
		/* every part of the same spinning GameObject in one mesh, built
		 * at the first of them */
		seen = FALSE;
		for (q = 0; q < p && !seen; q++) {
			const LfDfmodPrefabPart *other;

			other = (const LfDfmodPrefabPart *)g_ptr_array_index(prefab->parts, q);
			seen = other->spin != NULL && g_strcmp0(other->spin_node, part->spin_node) == 0;
		}
		if (seen)
			continue;
		mesh = lf_mesh_new(object_id, 0.0f);
		for (q = p; q < prefab->parts->len; q++) {
			const LfDfmodPrefabPart *other;

			other = (const LfDfmodPrefabPart *)g_ptr_array_index(prefab->parts, q);
			if (other->spin != NULL && g_strcmp0(other->spin_node, part->spin_node) == 0)
				add_part(assets, mesh, prefab, other, images, swap, mods);
		}
		if (lf_mesh_get_triangle_count(mesh) == 0)
			continue;
		lf_mesh_set_replacement(mesh, NULL, prefab->source, LF_MESH_COLLISION_MODEL);

		/* the GameObject's origin, and the spin axis: a world axis is
		 * the Unity basis (it does not follow this matrix); a local
		 * axis is that column.  Unity root space -> Daggerfall units
		 * -> engine model space.  (ux, uy, uz) becomes engine
		 * (ux, uy, -uz). */
		name = g_strdup_printf("%s/%s", prefab->name, part->spin_node);
		spinner = lf_mesh_spinner_new(mesh, name);
		sm = part->spin_matrix;
		df[0] = sm[12] * DF_PER_UNITY;
		df[1] = -sm[13] * DF_PER_UNITY;
		df[2] = sm[14] * DF_PER_UNITY;
		lf_coords_df_to_engine(df, spinner->pivot);
		if (part->spin->world && part->spin->axis >= 0 && part->spin->axis < 3) {
			gfloat u[3];

			memset(u, 0, sizeof(u));
			u[part->spin->axis] = 1.0f;
			dir[0] = u[0];
			dir[1] = -u[1];
			dir[2] = u[2];
			spinner->world_axis = TRUE;
		} else {
			dir[0] = sm[part->spin->axis * 4 + 0];
			dir[1] = -sm[part->spin->axis * 4 + 1];
			dir[2] = sm[part->spin->axis * 4 + 2];
		}
		lf_coords_df_normal_to_engine(dir, spinner->axis);
		if (spinner->axis[0] == 0.0f && spinner->axis[1] == 0.0f && spinner->axis[2] == 0.0f)
			spinner->axis[1] = 1.0f;   /* a zero-scaled GameObject: about up */
		spinner->rpm = part->spin->rpm;
		spinner->clock = part->spin->clock == LF_DFMOD_SPIN_CLOCK_WORKDAY ? LF_MESH_SPINNER_WORKDAY
		                                                                   : LF_MESH_SPINNER_ALWAYS;
		spinner->work_start = LF_DFMOD_SPIN_WORK_START;
		spinner->work_end = LF_DFMOD_SPIN_WORK_END;
		spinner->sound_clip = part->spin->sound_clip;
		if (part->spin->sound_clip >= 0) {
			spinner->sound_min = LF_DFMOD_SPIN_SOUND_MIN;
			spinner->sound_max = LF_DFMOD_SPIN_SOUND_MAX;
			spinner->sound_rolloff = LF_DFMOD_SPIN_SOUND_ROLLOFF;
		}
		if (spinners == NULL)
			spinners = g_ptr_array_new_with_free_func((GDestroyNotify)lf_mesh_spinner_unref);
		g_ptr_array_add(spinners, spinner);
	}
	return (GPtrArray *)g_steal_pointer(&spinners);
}

LfMesh *
lf_prefab_models_build(
	LfAssets       *assets,
	LfDfmodPrefab  *prefab,
	guint32         object_id,
	LfMesh         *original,
	GHashTable     *images,
	const GArray   *swap,
	GPtrArray      *mods,
	GError        **error
){
	g_autoptr(LfMesh) mesh = NULL;
	g_autoptr(LfMesh) collider = NULL;
	g_autoptr(GPtrArray) spinners = NULL;
	guint p;

	g_return_val_if_fail(LF_IS_ASSETS(assets), NULL);
	g_return_val_if_fail(prefab != NULL, NULL);
	g_return_val_if_fail(images != NULL, NULL);

	/* the still parts in the mesh, the spinning ones on their own */
	mesh = lf_mesh_new(object_id, 0.0f);
	for (p = 0; p < prefab->parts->len; p++) {
		const LfDfmodPrefabPart *part;

		part = (const LfDfmodPrefabPart *)g_ptr_array_index(prefab->parts, p);
		if (part->spin == NULL)
			add_part(assets, mesh, prefab, part, images, swap, mods);
	}
	spinners = build_spinners(assets, prefab, object_id, images, swap, mods);
	if (lf_mesh_get_triangle_count(mesh) == 0 && prefab->particles->len == 0 && spinners == NULL &&
	    prefab->crop_batch == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "prefab %s (%s) has no drawable triangle", prefab->name, prefab->source);
		return NULL;
	}

	/* its colliders collide; without any, its drawn triangles do */
	collider = build_collider(prefab, object_id);
	if (collider != NULL)
		lf_mesh_set_collider(mesh, collider);
	lf_mesh_set_replacement(mesh, original, prefab->source, LF_MESH_COLLISION_MODEL);
	build_particles(prefab, mesh, images);
	build_doors(prefab, mesh);
	if (spinners != NULL)
		lf_mesh_set_spinners(mesh, spinners);
	/* pack-behaviours: winter only (DisableOutsideWinter); a crop field
	 * (RMBCropBillboardBatch: Unity's X and Z are the engine's X and -Z) */
	lf_mesh_set_winter_only(mesh, prefab->winter_only);
	if (prefab->crop_batch != NULL) {
		LfMeshCropBatch batch;

		batch.archive = (guint)prefab->crop_batch->archive;
		batch.record = (guint)prefab->crop_batch->record;
		batch.density = prefab->crop_batch->density;
		batch.noise = prefab->crop_batch->noise;
		batch.range[0] = prefab->crop_batch->range[0];
		batch.range[1] = prefab->crop_batch->range[1];
		batch.overlap = prefab->crop_batch->overlap;
		/* dfmod-settings: "dfmod:<bundle>/<container>" -> the bundle's
		 * settings id, whose CropDensity scales the field when laid */
		batch.settings_mod = NULL;
		if (prefab->source != NULL && g_str_has_prefix(prefab->source, LF_DFMOD_SETTINGS_ID_PREFIX)) {
			g_autofree gchar *id = NULL;
			gchar *slash;

			id = g_strdup(prefab->source);
			slash = strchr(id + strlen(LF_DFMOD_SETTINGS_ID_PREFIX), '/');
			if (slash != NULL)
				*slash = '\0';
			batch.settings_mod = g_intern_string(id);
		}
		lf_mesh_set_crop_batch(mesh, &batch);
	}
	return (LfMesh *)g_steal_pointer(&mesh);
}

gboolean
lf_prefab_models_draws(const LfDfmodPrefab *prefab)
{
	g_return_val_if_fail(prefab != NULL, FALSE);

	/* pack-behaviours: a crop field draws its billboards */
	return prefab->n_triangles > 0 || prefab->particles->len > 0 || prefab->crop_batch != NULL;
}

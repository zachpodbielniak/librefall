/*
 * lf-dfmod-prefab.c - the prefabs of .dfmod bundles (MeshReplacement)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Parts ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop, http://www.dfworkshop.net):
 * Assets/Scripts/Utility/AssetInjection/MeshReplacement.cs (original
 * author Uncanny_Valley, contributor TheLacus): the prefab naming of
 * GetName() (lf_dfmod_prefab_name_model()) and the root transform rule
 * of ImportCustomGameobject(); RuntimeMaterials.cs (TheLacus): the
 * Daggerfall materials a prefab's renderer gets at run time;
 * TextureReplacement.IsDaggerfallTexture(): the material names
 * FinaliseMaterials() swaps for a replaced Daggerfall texture.  See
 * docs/licenses.org.
 *
 * A prefab in a mod bundle is a GameObject with components, built by
 * Unity's serializer: a Transform whose m_Children are more Transforms,
 * each with its GameObject.  This file walks that hierarchy through the
 * bundle's type trees and collects what librefall draws: each
 * MeshFilter's Mesh with its MeshRenderer's materials, placed by the
 * product of the Transforms down to it; the MeshCollider and BoxCollider
 * shapes (and the SphereCollider and CapsuleCollider ones); the
 * RuntimeMaterials component (a Daggerfall Unity script whose serialized
 * fields name Daggerfall textures per material slot); every
 * ParticleSystem with its renderer's material (lf-dfmod-particles.c reads
 * the modules); and Daggerfall Unity's CustomDoor components (their
 * trigger boxes).  Other scripts and lights are listed as skipped.  The
 * conversion into an LfMesh (Daggerfall units, textures, collision,
 * particles, doors) is the model registry's (assets/lf-prefab-models.c).
 *
 * pack-finish: the components Daggerfall Unity's mod builder moves out of
 * a prefab into the text asset "<prefab>.imported" (JSON, children by
 * name; its layout read from the installed bundles, no code copied) are
 * listed, and the spin behaviours among them (Windmills of Daggerfall's,
 * re-derived from their names and meshes: docs/mods/models.org,
 * "Spinning parts") mark the parts and colliders they turn.
 *
 * CustomDoor.cs (TheLacus, Hazelnut; Daggerfall Unity,
 * Assets/Scripts/Utility/AssetInjection/Components/CustomDoor.cs, MIT):
 * the trigger collider rule of Awake() (the DoorTrigger field, else the
 * GameObject's first BoxCollider) is ported here.
 */

#include "librefall.h"
#include "mod/lf-dfmod-private.h"

#include <json-glib/json-glib.h>
#include <math.h>
#include <string.h>

/* Transform hierarchies deeper than this are refused (real ones stay below 10) */
#define MAX_DEPTH (64)

/* the caches a bundle keeps for its prefabs (object data of the LfDfmod) */
typedef struct {
	GHashTable *meshes;    /* "file:path" -> LfUnityMesh* */
	GHashTable *materials; /* "file:path" -> LfDfmodMaterial* */
	GHashTable *prefabs;   /* LfDfmodAsset* -> LfDfmodPrefab* */
	GHashTable *scripts;   /* "file:path" -> class name */
} PrefabCache;

static GQuark
cache_quark(void)
{
	return g_quark_from_static_string("lf-dfmod-prefab-cache");
}

static void
cache_free(gpointer data)
{
	PrefabCache *c;

	c = (PrefabCache *)data;
	g_hash_table_unref(c->meshes);
	g_hash_table_unref(c->materials);
	g_hash_table_unref(c->prefabs);
	g_hash_table_unref(c->scripts);
	g_free(c);
}

static PrefabCache *
cache_of(LfDfmod *mod)
{
	PrefabCache *c;

	c = (PrefabCache *)g_object_get_qdata(G_OBJECT(mod), cache_quark());
	if (c != NULL)
		return c;
	c = g_new0(PrefabCache, 1);
	c->meshes = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                  (GDestroyNotify)lf_unity_mesh_unref);
	c->materials = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                     (GDestroyNotify)lf_dfmod_material_unref);
	c->prefabs = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                   (GDestroyNotify)lf_dfmod_prefab_unref);
	c->scripts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_object_set_qdata_full(G_OBJECT(mod), cache_quark(), c, cache_free);
	return c;
}

void
lf_dfmod_clear_prefab_cache(LfDfmod *self)
{
	g_return_if_fail(LF_IS_DFMOD(self));
	g_object_set_qdata(G_OBJECT(self), cache_quark(), NULL);
}

/* ------------------------------------------------------------------ */
/* records                                                            */
/* ------------------------------------------------------------------ */

LfDfmodMaterial *
lf_dfmod_material_ref(LfDfmodMaterial *material)
{
	g_return_val_if_fail(material != NULL, NULL);
	g_atomic_int_inc(&material->ref_count);
	return material;
}

void
lf_dfmod_material_unref(LfDfmodMaterial *material)
{
	if (material == NULL || !g_atomic_int_dec_and_test(&material->ref_count))
		return;
	g_free(material->name);
	g_free(material->key);
	g_clear_pointer(&material->texture, lf_dfmod_asset_unref);
	g_free(material->missing);
	g_free(material);
}

static LfDfmodMaterial *
material_new(
	const gchar *name,
	const gchar *key
){
	LfDfmodMaterial *m;

	m = g_new0(LfDfmodMaterial, 1);
	m->ref_count = 1;
	m->name = g_strdup(name != NULL ? name : "");
	m->key = g_strdup(key);
	m->color[0] = m->color[1] = m->color[2] = m->color[3] = 1.0f;
	m->scale[0] = m->scale[1] = 1.0f;
	m->df_archive = -1;
	m->df_record = -1;
	m->named_archive = -1;
	m->named_record = -1;
	return m;
}

static void
part_free(gpointer data)
{
	LfDfmodPrefabPart *p;

	p = (LfDfmodPrefabPart *)data;
	lf_unity_mesh_unref(p->mesh);
	g_ptr_array_unref(p->materials);
	g_free(p->node);
	g_free(p->spin_node);
	g_free(p);
}

static void
particles_free(gpointer data)
{
	LfDfmodPrefabParticles *p;

	p = (LfDfmodPrefabParticles *)data;
	lf_particle_fx_params_clear(&p->params);
	g_clear_pointer(&p->material, lf_dfmod_material_unref);
	g_free(p->node);
	g_free(p);
}

static void
collider_free(gpointer data)
{
	LfDfmodPrefabCollider *c;

	c = (LfDfmodPrefabCollider *)data;
	if (c->mesh != NULL)
		lf_unity_mesh_unref(c->mesh);
	g_free(c);
}

LfDfmodPrefab *
lf_dfmod_prefab_ref(LfDfmodPrefab *prefab)
{
	g_return_val_if_fail(prefab != NULL, NULL);
	g_atomic_int_inc(&prefab->ref_count);
	return prefab;
}

void
lf_dfmod_prefab_unref(LfDfmodPrefab *prefab)
{
	if (prefab == NULL || !g_atomic_int_dec_and_test(&prefab->ref_count))
		return;
	g_free(prefab->name);
	g_free(prefab->source);
	g_ptr_array_unref(prefab->parts);
	g_ptr_array_unref(prefab->colliders);
	g_ptr_array_unref(prefab->particles);
	g_array_unref(prefab->doors);
	g_ptr_array_unref(prefab->skipped);
	g_ptr_array_unref(prefab->imported);
	g_clear_pointer(&prefab->swap, lf_dfmod_material_swap_unref);
	g_free(prefab->crop_batch);
	g_free(prefab);
}

/* ------------------------------------------------------------------ */
/* naming (MeshReplacement.GetName)                                   */
/* ------------------------------------------------------------------ */

guint32
lf_dfmod_prefab_name_model(
	const gchar  *name,
	const gchar **out_variant,
	gboolean     *out_billboard
){
	static const gchar *const climates[] = { "Mountain", "Temperate", "Swamp" };
	static const gchar *const seasons[] = { "Fall", "Spring", "Summer", "Winter" };
	const gchar *p;
	const gchar *rest;
	guint64 id;
	guint c;
	guint k;

	if (out_variant != NULL)
		*out_variant = NULL;
	if (out_billboard != NULL)
		*out_billboard = FALSE;
	if (name == NULL || !g_ascii_isdigit(name[0]))
		return 0;

	/* --- the leading number --- */
	id = 0;
	for (p = name; g_ascii_isdigit(*p); p++) {
		id = id * 10 + (guint64)(*p - '0');
		if (id > G_MAXUINT32)
			return 0;
	}
	if (*p == '\0')
		return (guint32)id;
	if (*p != '_' || p[1] == '\0')
		return 0;
	rest = p + 1;

	/* --- "<archive>_<record>": a billboard (GetName(archive, record)) --- */
	for (p = rest; g_ascii_isdigit(*p); p++)
		;
	if (*p == '\0') {
		if (id < 512 && out_billboard != NULL)
			*out_billboard = TRUE;
		return 0;
	}

	/* --- "<id>_Desert" or "<id>_<Climate><Season>" --- */
	if (g_ascii_strcasecmp(rest, "Desert") == 0) {
		if (out_variant != NULL)
			*out_variant = rest;
		return (guint32)id;
	}
	for (c = 0; c < G_N_ELEMENTS(climates); c++) {
		gsize n;

		n = strlen(climates[c]);
		if (g_ascii_strncasecmp(rest, climates[c], n) != 0)
			continue;
		for (k = 0; k < G_N_ELEMENTS(seasons); k++) {
			if (g_ascii_strcasecmp(rest + n, seasons[k]) == 0) {
				if (out_variant != NULL)
					*out_variant = rest;
				return (guint32)id;
			}
		}
	}
	return 0;
}

/*
 * named_texture:
 * TextureReplacement.IsDaggerfallTexture(): "AAA_R-0" or "AAA_RR-0"
 * (three archive digits, one or two record digits, frame 0).
 */
static gboolean
named_texture(
	const gchar *name,
	gint        *archive,
	gint        *record
){
	gsize n;
	guint k;

	n = name != NULL ? strlen(name) : 0;
	if (n < 6 || name[3] != '_' || !g_str_has_suffix(name, "-0"))
		return FALSE;
	for (k = 0; k < 3; k++) {
		if (!g_ascii_isdigit(name[k]))
			return FALSE;
	}
	*archive = (name[0] - '0') * 100 + (name[1] - '0') * 10 + (name[2] - '0');
	if (name[5] == '-' && g_ascii_isdigit(name[4]) && n == 7) {
		*record = name[4] - '0';
		return TRUE;
	}
	if (n == 8 && name[6] == '-' && g_ascii_isdigit(name[4]) && g_ascii_isdigit(name[5])) {
		*record = (name[4] - '0') * 10 + (name[5] - '0');
		return TRUE;
	}
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* matrices (column-major, Unity space)                               */
/* ------------------------------------------------------------------ */

static void
mat_identity(gfloat *m)
{
	memset(m, 0, sizeof(gfloat) * 16);
	m[0] = m[5] = m[10] = m[15] = 1.0f;
}

/* out = a * b (out may not alias) */
static void
mat_mul(
	const gfloat *a,
	const gfloat *b,
	gfloat       *out
){
	guint c;
	guint r;
	guint k;

	for (c = 0; c < 4; c++) {
		for (r = 0; r < 4; r++) {
			gfloat sum;

			sum = 0.0f;
			for (k = 0; k < 4; k++)
				sum += a[k * 4 + r] * b[c * 4 + k];
			out[c * 4 + r] = sum;
		}
	}
}

/* T * R * S of a Transform (the quaternion normalized first) */
static void
mat_trs(
	const gfloat *t,
	const gfloat *q_in,
	const gfloat *s,
	gfloat       *m
){
	gfloat q[4];
	gfloat len;
	gfloat x;
	gfloat y;
	gfloat z;
	gfloat w;

	len = sqrtf(q_in[0] * q_in[0] + q_in[1] * q_in[1] + q_in[2] * q_in[2] + q_in[3] * q_in[3]);
	if (len < 1e-12f || !isfinite(len)) {
		q[0] = q[1] = q[2] = 0.0f;
		q[3] = 1.0f;
	} else {
		q[0] = q_in[0] / len;
		q[1] = q_in[1] / len;
		q[2] = q_in[2] / len;
		q[3] = q_in[3] / len;
	}
	x = q[0];
	y = q[1];
	z = q[2];
	w = q[3];

	/* the rotation's columns, each scaled */
	m[0] = (1.0f - 2.0f * (y * y + z * z)) * s[0];
	m[1] = (2.0f * (x * y + z * w)) * s[0];
	m[2] = (2.0f * (x * z - y * w)) * s[0];
	m[3] = 0.0f;
	m[4] = (2.0f * (x * y - z * w)) * s[1];
	m[5] = (1.0f - 2.0f * (x * x + z * z)) * s[1];
	m[6] = (2.0f * (y * z + x * w)) * s[1];
	m[7] = 0.0f;
	m[8] = (2.0f * (x * z + y * w)) * s[2];
	m[9] = (2.0f * (y * z - x * w)) * s[2];
	m[10] = (1.0f - 2.0f * (x * x + y * y)) * s[2];
	m[11] = 0.0f;
	m[12] = t[0];
	m[13] = t[1];
	m[14] = t[2];
	m[15] = 1.0f;
}

/* a Vector3f / Quaternionf / ColorRGBA field as floats; FALSE when absent */
static gboolean
read_floats(
	LfUnityValue *value,
	const gchar  *path,
	const gchar  *const *names,
	guint         n,
	gfloat       *out
){
	LfUnityValue *v;
	guint i;

	v = lf_unity_value_get(value, path);
	if (v == NULL || v->kind != LF_UNITY_VALUE_STRUCT)
		return FALSE;
	for (i = 0; i < n; i++) {
		LfUnityValue *c;

		c = lf_unity_value_get(v, names[i]);
		if (c == NULL || c->kind != LF_UNITY_VALUE_FLOAT || !isfinite(c->f))
			return FALSE;
		out[i] = (gfloat)c->f;
	}
	return TRUE;
}

static const gchar *const XYZ[] = { "x", "y", "z" };
static const gchar *const XYZW[] = { "x", "y", "z", "w" };
static const gchar *const RGBA[] = { "r", "g", "b", "a" };

/* ------------------------------------------------------------------ */
/* references                                                         */
/* ------------------------------------------------------------------ */

typedef struct {
	LfDfmod             *mod;   /* borrowed */
	guint                file;
	LfUnityAssetFile    *f;
	const LfUnityObject *o;
} Ref;

typedef struct {
	LfDfmod       *self;
	GPtrArray     *mods;
	LfDfmodPrefab *prefab;
	GHashTable    *visited;   /* "mod:file:path" of the Transforms walked */
	GHashTable    *imported;  /* node path below the root ("" the root, "Blade",
	                           * "A/B") -> GPtrArray of "$type" names; nullable */
} Walk;

/* the spinning GameObject a part or collider turns with (nearest first) */
typedef struct {
	const LfDfmodSpinBehaviour *behaviour;   /* NULL: still */
	const gchar                *path;
	const gfloat               *matrix;
} Spin;

static gchar *
ref_key(const Ref *r)
{
	return g_strdup_printf("%u:%" G_GINT64_FORMAT, r->file, r->o->path_id);
}

/*
 * resolve:
 * The object a PPtr (@pptr: m_FileID, m_PathID) of an object in
 * @from names.  A null reference (path id 0) is FALSE quietly; one that
 * names an external file no loaded bundle has, or a missing object, is
 * FALSE, logged and counted.  @what describes the reference for logs.
 */
static gboolean
resolve(
	Walk         *w,
	const Ref    *from,
	LfUnityValue *pptr,
	Ref          *out,
	const gchar  *what
){
	gint64 file_id;
	gint64 path_id;
	guint i;

	if (pptr == NULL)
		return FALSE;
	file_id = lf_unity_value_get_int(pptr, "m_FileID", 0);
	path_id = lf_unity_value_get_int(pptr, "m_PathID", 0);
	if (path_id == 0)
		return FALSE;

	out->mod = from->mod;
	out->file = from->file;
	out->f = from->f;
	if (file_id != 0) {
		const gchar *external;
		gboolean found;

		external = file_id > 0 && (guint64)file_id <= from->f->externals->len ?
		           (const gchar *)g_ptr_array_index(from->f->externals, file_id - 1) : NULL;
		found = FALSE;
		/* this bundle's other files first, then the other loaded bundles */
		if (external != NULL) {
			gint at;

			at = lf_dfmod_find_file_by_node(from->mod, external);
			if (at >= 0) {
				out->file = (guint)at;
				found = TRUE;
			}
			for (i = 0; !found && w->mods != NULL && i < w->mods->len; i++) {
				LfDfmod *m;

				m = (LfDfmod *)g_ptr_array_index(w->mods, i);
				if (m == from->mod)
					continue;
				at = lf_dfmod_find_file_by_node(m, external);
				if (at >= 0) {
					out->mod = m;
					out->file = (guint)at;
					found = TRUE;
				}
			}
		}
		if (!found) {
			w->prefab->unresolved++;
			g_debug("prefab %s: %s names %s, which no loaded bundle holds", w->prefab->name,
			        what, external != NULL ? external : "an unknown external file");
			return FALSE;
		}
		out->f = lf_dfmod_get_file(out->mod, out->file);
	}
	out->o = out->f != NULL ? lf_unity_asset_file_find_object(out->f, path_id) : NULL;
	if (out->o == NULL) {
		w->prefab->unresolved++;
		g_debug("prefab %s: %s names object %" G_GINT64_FORMAT ", which its file lacks",
		        w->prefab->name, what, path_id);
		return FALSE;
	}
	return TRUE;
}

/* reads a resolved object through its type tree */
static LfUnityValue *
read_ref(
	const Ref  *r,
	GError    **error
){
	return lf_unity_asset_file_read_object(r->f, r->o, error);
}

/* ------------------------------------------------------------------ */
/* meshes and materials                                               */
/* ------------------------------------------------------------------ */

/* the decoded Mesh @r (cached per bundle object); NULL with @error */
static LfUnityMesh *
load_mesh(
	const Ref  *r,
	GError    **error
){
	g_autoptr(LfUnityValue) v = NULL;
	g_autoptr(GBytes) stream = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *source = NULL;
	PrefabCache *cache;
	LfUnityMesh *mesh;
	GBytes *inline_data;

	if (r->o->class_id != LF_UNITY_CLASS_MESH) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "object %" G_GINT64_FORMAT " is class %d, not a Mesh", r->o->path_id,
		            r->o->class_id);
		return NULL;
	}
	cache = cache_of(r->mod);
	key = ref_key(r);
	mesh = (LfUnityMesh *)g_hash_table_lookup(cache->meshes, key);
	if (mesh != NULL)
		return lf_unity_mesh_ref(mesh);

	v = read_ref(r, error);
	if (v == NULL)
		return NULL;
	/* vertex data streamed from the .resS node when m_DataSize is empty */
	inline_data = lf_unity_value_get_bytes(v, "m_VertexData/m_DataSize");
	source = lf_unity_value_dup_string(v, "m_StreamData/path");
	if ((inline_data == NULL || g_bytes_get_size(inline_data) == 0) && source != NULL &&
	    source[0] != '\0') {
		stream = lf_dfmod_read_resource(r->mod, source,
		                                lf_unity_value_get_int(v, "m_StreamData/offset", -1),
		                                lf_unity_value_get_int(v, "m_StreamData/size", -1), error);
		if (stream == NULL)
			return NULL;
	}
	mesh = lf_unity_mesh_decode(v, r->f->unity_version, stream, error);
	if (mesh == NULL)
		return NULL;
	g_hash_table_insert(cache->meshes, g_steal_pointer(&key), lf_unity_mesh_ref(mesh));
	return mesh;
}

/* the pair named @key of a Unity map (m_TexEnvs, m_Floats, m_Colors), or NULL */
static LfUnityValue *
map_find(
	LfUnityValue *material,
	const gchar  *map,
	const gchar  *key
){
	LfUnityValue *list;
	gsize n;
	guint i;

	list = lf_unity_value_get(material, map);
	if (list == NULL || list->kind != LF_UNITY_VALUE_ARRAY)
		return NULL;
	n = strlen(key);
	for (i = 0; i < list->children->len; i++) {
		LfUnityValue *pair;
		GBytes *first;
		const gchar *p;
		gsize len;

		pair = (LfUnityValue *)g_ptr_array_index(list->children, i);
		first = lf_unity_value_get_bytes(pair, "first");
		if (first == NULL)
			continue;
		p = (const gchar *)g_bytes_get_data(first, &len);
		if (len == n && p != NULL && memcmp(p, key, n) == 0)
			return lf_unity_value_get(pair, "second");
	}
	return NULL;
}

/* whether the material is alpha tested or blended: the Standard shader's
 * _Mode, its keywords, or a render queue past the opaque ones */
static gboolean
material_cutout(LfUnityValue *v)
{
	g_autofree gchar *keywords = NULL;
	LfUnityValue *mode;

	mode = map_find(v, "m_SavedProperties/m_Floats", "_Mode");
	if (mode != NULL && mode->kind == LF_UNITY_VALUE_FLOAT && mode->f >= 0.5)
		return TRUE;
	keywords = lf_unity_value_dup_string(v, "m_ShaderKeywords");
	if (keywords != NULL && (strstr(keywords, "_ALPHATEST_ON") != NULL ||
	                         strstr(keywords, "_ALPHABLEND_ON") != NULL ||
	                         strstr(keywords, "_ALPHAPREMULTIPLY_ON") != NULL))
		return TRUE;
	return lf_unity_value_get_int(v, "m_CustomRenderQueue", -1) >= 2450;
}

/* whether a material adds rather than blends: the Standard Particles
 * shader's _Mode 4 (Additive), or a blend that adds the source
 * (_DstBlend One, as the legacy Additive shaders) */
static gboolean
material_additive(LfUnityValue *v)
{
	LfUnityValue *f;

	f = map_find(v, "m_SavedProperties/m_Floats", "_Mode");
	if (f != NULL && f->kind == LF_UNITY_VALUE_FLOAT && fabs(f->f - 4.0) < 0.5)
		return TRUE;
	f = map_find(v, "m_SavedProperties/m_Floats", "_DstBlend");
	return f != NULL && f->kind == LF_UNITY_VALUE_FLOAT && fabs(f->f - 1.0) < 0.5;
}

/*
 * load_material:
 * The Material @r (cached per bundle object): its name, _MainTex (or
 * _BaseMap) with scale and offset, _Color (or _BaseColor) and whether
 * it cuts out.  A texture reference that does not resolve to a
 * Texture2D asset leaves the material untextured with @missing set.
 */
static LfDfmodMaterial *
load_material(
	Walk       *w,
	const Ref  *r
){
	g_autoptr(LfUnityValue) v = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *full_key = NULL;
	LfDfmodMaterial *m;
	LfUnityValue *tex;
	LfUnityValue *color;
	PrefabCache *cache;
	Ref t;

	cache = cache_of(r->mod);
	key = ref_key(r);
	m = (LfDfmodMaterial *)g_hash_table_lookup(cache->materials, key);
	if (m != NULL)
		return lf_dfmod_material_ref(m);

	if (r->o->class_id != LF_UNITY_CLASS_MATERIAL) {
		w->prefab->unresolved++;
		g_debug("prefab %s: a material slot names class %d", w->prefab->name, r->o->class_id);
		return NULL;
	}
	v = read_ref(r, &error);
	if (v == NULL) {
		w->prefab->unresolved++;
		g_debug("prefab %s: material %" G_GINT64_FORMAT " unreadable: %s", w->prefab->name,
		        r->o->path_id, error->message);
		return NULL;
	}
	name = lf_unity_value_dup_string(v, "m_Name");
	full_key = g_strdup_printf("%s#%s", lf_dfmod_get_name(r->mod), key);
	m = material_new(name, full_key);
	(void)named_texture(m->name, &m->named_archive, &m->named_record);
	m->cutout = material_cutout(v);
	m->additive = material_additive(v);
	{
		LfUnityValue *mode;

		mode = map_find(v, "m_SavedProperties/m_Floats", "_ColorMode");
		m->color_mode_color = mode != NULL && mode->kind == LF_UNITY_VALUE_FLOAT && fabs(mode->f - 4.0) < 0.5;
	}

	/* --- colour --- */
	color = map_find(v, "m_SavedProperties/m_Colors", "_Color");
	if (color == NULL)
		color = map_find(v, "m_SavedProperties/m_Colors", "_BaseColor");
	if (color != NULL && !read_floats(color, "", RGBA, 4, m->color))
		m->color[0] = m->color[1] = m->color[2] = m->color[3] = 1.0f;
	/* the legacy particle shaders' tint (their colour is twice it) */
	color = map_find(v, "m_SavedProperties/m_Colors", "_TintColor");
	if (color != NULL && read_floats(color, "", RGBA, 4, m->tint)) {
		guint c;

		m->has_tint = TRUE;
		for (c = 0; c < 4; c++)
			m->tint[c] = CLAMP(m->tint[c] * 2.0f, 0.0f, 1.0f);
	}

	/* --- the main texture, its scale and offset --- */
	tex = map_find(v, "m_SavedProperties/m_TexEnvs", "_MainTex");
	if (tex == NULL)
		tex = map_find(v, "m_SavedProperties/m_TexEnvs", "_BaseMap");
	if (tex != NULL) {
		gfloat st[2];
		Ref from;

		if (read_floats(tex, "m_Scale", XYZ, 2, st)) {
			m->scale[0] = st[0];
			m->scale[1] = st[1];
		}
		if (read_floats(tex, "m_Offset", XYZ, 2, st)) {
			m->offset[0] = st[0];
			m->offset[1] = st[1];
		}
		from = *r;
		if (resolve(w, &from, lf_unity_value_get(tex, "m_Texture"), &t, "a material's _MainTex")) {
			LfDfmodAsset *asset;

			asset = lf_dfmod_find_object_asset(t.mod, t.file, t.o->path_id);
			if (asset != NULL && lf_dfmod_asset_get_kind(asset) == LF_DFMOD_ASSET_TEXTURE) {
				m->texture = lf_dfmod_asset_ref(asset);
				/* borrowed: a reference would make a cycle through the
				 * bundle's own material cache */
				m->texture_mod = t.mod;
			} else {
				m->missing = g_strdup_printf("its texture (object %" G_GINT64_FORMAT
				                             ", class %d) is not a texture librefall reads",
				                             t.o->path_id, t.o->class_id);
			}
		} else {
			gint64 path_id;

			path_id = lf_unity_value_get_int(tex, "m_Texture/m_PathID", 0);
			if (path_id != 0)
				m->missing = g_strdup_printf("its texture reference (object %" G_GINT64_FORMAT
				                             ") does not resolve", path_id);
		}
	}
	if (m->missing != NULL)
		g_debug("prefab %s: material %s: %s; drawn untextured", w->prefab->name, m->name,
		        m->missing);

	g_hash_table_insert(cache->materials, g_steal_pointer(&key), lf_dfmod_material_ref(m));
	return m;
}

/* the material assets of a bundle by name (lower case), made once */
static GQuark
materials_quark(void)
{
	return g_quark_from_static_string("lf-dfmod-named-materials");
}

static LfDfmodAsset *
find_material_asset(
	LfDfmod     *self,
	const gchar *name
){
	g_autofree gchar *key = NULL;
	GHashTable *table;

	table = (GHashTable *)g_object_get_qdata(G_OBJECT(self), materials_quark());
	if (table == NULL) {
		GPtrArray *assets;
		guint i;

		table = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)lf_dfmod_asset_unref);
		assets = lf_dfmod_get_assets(self);
		for (i = 0; assets != NULL && i < assets->len; i++) {
			LfDfmodAsset *asset;
			gchar *lower;

			asset = (LfDfmodAsset *)g_ptr_array_index(assets, i);
			if (lf_dfmod_asset_get_kind(asset) != LF_DFMOD_ASSET_MATERIAL ||
			    lf_dfmod_asset_get_name(asset) == NULL)
				continue;
			lower = g_ascii_strdown(lf_dfmod_asset_get_name(asset), -1);
			if (g_hash_table_contains(table, lower)) {
				g_free(lower);
				continue;
			}
			g_hash_table_insert(table, lower, lf_dfmod_asset_ref(asset));
		}
		g_object_set_qdata_full(G_OBJECT(self), materials_quark(), table, (GDestroyNotify)g_hash_table_unref);
	}
	key = g_ascii_strdown(name, -1);
	return (LfDfmodAsset *)g_hash_table_lookup(table, key);
}

LfDfmodMaterial *
lf_dfmod_find_named_material(
	GPtrArray   *mods,
	const gchar *name
){
	guint i;

	g_return_val_if_fail(mods != NULL, NULL);
	g_return_val_if_fail(name != NULL, NULL);

	for (i = 0; i < mods->len; i++) {
		LfDfmodPrefab context;
		LfDfmodAsset *asset;
		LfDfmod *mod;
		Walk w;
		Ref r;

		mod = (LfDfmod *)g_ptr_array_index(mods, i);
		asset = find_material_asset(mod, name);
		if (asset == NULL)
			continue;
		r.mod = mod;
		r.file = lf_dfmod_asset_get_file_index(asset);
		r.f = lf_dfmod_get_file(mod, r.file);
		r.o = r.f != NULL ? lf_unity_asset_file_find_object(r.f, lf_dfmod_asset_get_path_id(asset)) : NULL;
		if (r.o == NULL)
			continue;
		/* load_material() logs and counts against a prefab: a stand-in */
		memset(&context, 0, sizeof(context));
		context.name = (gchar *)name;
		memset(&w, 0, sizeof(w));
		w.self = mod;
		w.mods = mods;
		w.prefab = &context;
		return load_material(&w, &r);
	}
	return NULL;
}

/* a RuntimeMaterials entry as a material drawing a Daggerfall texture */
static LfDfmodMaterial *
runtime_material(
	gint     archive,
	gint     record,
	gboolean climate
){
	g_autofree gchar *key = NULL;
	g_autofree gchar *name = NULL;
	LfDfmodMaterial *m;

	key = g_strdup_printf("df#%d_%d", archive, record);
	name = g_strdup_printf("TEXTURE.%03d [Index=%d]", archive, record);
	m = material_new(name, key);
	m->df_archive = archive;
	m->df_record = record;
	m->df_climate = climate;
	return m;
}

/* the class name of a MonoBehaviour's script (cached), or NULL */
static const gchar *
script_name(
	Walk         *w,
	const Ref    *component,
	LfUnityValue *behaviour
){
	g_autoptr(LfUnityValue) v = NULL;
	g_autofree gchar *key = NULL;
	PrefabCache *cache;
	const gchar *name;
	Ref s;

	if (!resolve(w, component, lf_unity_value_get(behaviour, "m_Script"), &s, "a script"))
		return NULL;
	cache = cache_of(s.mod);
	key = ref_key(&s);
	name = (const gchar *)g_hash_table_lookup(cache->scripts, key);
	if (name != NULL)
		return name;
	v = read_ref(&s, NULL);
	if (v == NULL)
		return NULL;
	g_hash_table_insert(cache->scripts, g_strdup(key), lf_unity_value_dup_string(v, "m_ClassName"));
	return (const gchar *)g_hash_table_lookup(cache->scripts, key);
}

/* ------------------------------------------------------------------ */
/* imported components (pack-finish)                                  */
/* ------------------------------------------------------------------ */

/*
 * The spin behaviours librefall knows.  Windmills of Daggerfall ships
 * them as compiled code with no licence, never read: what they do is
 * re-derived from their names and the meshes they sit on
 * (docs/mods/models.org, "Spinning parts").  The components serialize
 * no field, so nothing in the data gives a speed or a direction.
 *
 * - Spin_Up: the sails of the farm windmill (41600, 41620: Blade) and the
 *   main shaft inside the mill (41601: Plank_Gear).  The models were made
 *   with Z up (Blender's "up" stays the GameObject's local Z through the
 *   import), and both meshes say so: the Blade is a disc of 34 x 34 x 3
 *   Unity units, thinnest along local Z (the hub, level, facing the
 *   wind), the Plank_Gear a beam 22.5 long along local Z (upright in the
 *   mill).  12 turns a minute, a working windmill's pace, all day.
 * - Spin_Desert: the desert windmill's sails (41600_Desert: 41623), a
 *   mesh round about its local Y (30 x 30 across X and Z), which stands
 *   upright: the vertical-axis windmill of hot countries.  The same pace.
 * - SpinTime_Roller: the mill's roller (Mill, 41601: Roller) and the
 *   desert sails as a model of their own (41623), every one round about
 *   local X.  "Time": the mill grinds by day, from
 *   LF_DFMOD_SPIN_WORK_START to LF_DFMOD_SPIN_WORK_END o'clock, at half
 *   the sails' pace, and stands still at night.
 */
static const LfDfmodSpinBehaviour SPIN_BEHAVIOURS[] = {
	{ "Spin_Up",         2, 12.0f, LF_DFMOD_SPIN_CLOCK_ALWAYS },
	{ "Spin_Desert",     1, 12.0f, LF_DFMOD_SPIN_CLOCK_ALWAYS },
	{ "SpinTime_Roller", 0,  6.0f, LF_DFMOD_SPIN_CLOCK_WORKDAY }
};

const LfDfmodSpinBehaviour *
lf_dfmod_spin_behaviour(const gchar *type)
{
	const gchar *dot;
	guint i;

	if (type == NULL)
		return NULL;
	/* a namespaced type ("Windmills.Spin_Up") names the same class */
	dot = strrchr(type, '.');
	if (dot != NULL)
		type = dot + 1;
	for (i = 0; i < G_N_ELEMENTS(SPIN_BEHAVIOURS); i++)
		if (g_strcmp0(type, SPIN_BEHAVIOURS[i].behaviour) == 0)
			return &SPIN_BEHAVIOURS[i];
	return NULL;
}

/*
 * imported_node:
 * One level of an .imported document: { "Components": [ { "$type": T,
 * ... } ] or null, "Children": { name: level } or null }, as Daggerfall
 * Unity's ImportedComponentAttribute writes it (children by GameObject
 * name).  Every component's type goes into @out under @path; FALSE for
 * a level that is not an object or nests deeper than MAX_DEPTH.
 */
static gboolean
imported_node(
	JsonNode    *node,
	const gchar *path,
	guint        depth,
	GHashTable  *out
){
	JsonObject *obj;
	JsonNode *components;
	JsonNode *children;

	if (depth > MAX_DEPTH || node == NULL || !JSON_NODE_HOLDS_OBJECT(node))
		return FALSE;
	obj = json_node_get_object(node);

	/* --- this GameObject's components --- */
	components = json_object_get_member(obj, "Components");
	if (components != NULL && JSON_NODE_HOLDS_ARRAY(components)) {
		JsonArray *list;
		guint i;

		list = json_node_get_array(components);
		for (i = 0; i < json_array_get_length(list); i++) {
			JsonNode *c;
			const gchar *type;
			GPtrArray *types;

			c = json_array_get_element(list, i);
			if (!JSON_NODE_HOLDS_OBJECT(c))
				return FALSE;
			type = json_object_get_string_member_with_default(json_node_get_object(c), "$type", NULL);
			if (type == NULL)
				continue;
			types = (GPtrArray *)g_hash_table_lookup(out, path);
			if (types == NULL) {
				types = g_ptr_array_new_with_free_func(g_free);
				g_hash_table_insert(out, g_strdup(path), types);
			}
			g_ptr_array_add(types, g_strdup(type));
		}
	} else if (components != NULL && !JSON_NODE_HOLDS_NULL(components)) {
		return FALSE;
	}

	/* --- its children, by name --- */
	children = json_object_get_member(obj, "Children");
	if (children != NULL && JSON_NODE_HOLDS_OBJECT(children)) {
		JsonObjectIter iter;
		const gchar *name;
		JsonNode *child;

		json_object_iter_init(&iter, json_node_get_object(children));
		while (json_object_iter_next(&iter, &name, &child)) {
			g_autofree gchar *sub = NULL;

			sub = path[0] == '\0' ? g_strdup(name) : g_strdup_printf("%s/%s", path, name);
			if (!imported_node(child, sub, depth + 1, out))
				return FALSE;
		}
	} else if (children != NULL && !JSON_NODE_HOLDS_NULL(children)) {
		return FALSE;
	}
	return TRUE;
}

/*
 * read_imported:
 * The components of @prefab's "<name>.imported" text asset in @self, by
 * node path below the root; NULL when the bundle has none.  A document
 * that does not parse is logged, counted unresolved and gives NULL.
 */
static GHashTable *
read_imported(
	LfDfmod       *self,
	LfDfmodPrefab *prefab
){
	g_autoptr(JsonParser) parser = NULL;
	g_autoptr(GHashTable) out = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	LfDfmodAsset *asset;
	const gchar *data;
	gsize size;

	name = g_strdup_printf("%s.imported", prefab->name);
	asset = lf_dfmod_find_asset_by_name(self, name);
	if (asset == NULL || lf_dfmod_asset_get_kind(asset) != LF_DFMOD_ASSET_TEXT)
		return NULL;
	bytes = lf_dfmod_load_bytes(self, asset, &error);
	if (bytes == NULL) {
		prefab->unresolved++;
		g_debug("prefab %s: %s does not read: %s", prefab->name, name, error->message);
		return NULL;
	}
	data = (const gchar *)g_bytes_get_data(bytes, &size);
	parser = json_parser_new();
	out = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_ptr_array_unref);
	if (data == NULL || size > (gsize)G_MAXSSIZE ||
	    !json_parser_load_from_data(parser, data, (gssize)size, &error) ||
	    !imported_node(json_parser_get_root(parser), "", 0, out)) {
		prefab->unresolved++;
		g_debug("prefab %s: %s is not an imported-components document%s%s", prefab->name, name,
		        error != NULL ? ": " : "", error != NULL ? error->message : "");
		return NULL;
	}
	return (GHashTable *)g_steal_pointer(&out);
}

/* ------------------------------------------------------------------ */
/* the hierarchy                                                      */
/* ------------------------------------------------------------------ */

/* what one GameObject carries, gathered from its components */
typedef struct {
	Ref           filter_mesh;
	gboolean      has_filter;
	LfUnityValue *renderer;     /* owned */
	Ref           renderer_ref;
	LfUnityValue *runtime;      /* the RuntimeMaterials component, owned */
	LfUnityValue *particles;    /* the ParticleSystem, owned */
	LfUnityValue *particle_renderer; /* its ParticleSystemRenderer, owned */
	Ref           particle_renderer_ref;
	GPtrArray    *doors;        /* the CustomDoor components (LfUnityValue*, owned) */
	GArray       *door_refs;    /* their Refs */
	Ref           first_box;    /* the GameObject's first BoxCollider */
	gboolean      has_box;
} Node;

static void
node_clear(Node *n)
{
	g_clear_pointer(&n->renderer, lf_unity_value_free);
	g_clear_pointer(&n->runtime, lf_unity_value_free);
	g_clear_pointer(&n->particles, lf_unity_value_free);
	g_clear_pointer(&n->particle_renderer, lf_unity_value_free);
	g_clear_pointer(&n->doors, g_ptr_array_unref);
	g_clear_pointer(&n->door_refs, g_array_unref);
}

static gboolean
component_enabled(LfUnityValue *v)
{
	return lf_unity_value_get_int(v, "m_Enabled", 1) != 0;
}

/* a collider of the GameObject at @path */
static void
add_collider(
	Walk         *w,
	const Ref    *component,
	LfUnityValue *v,
	const gfloat *matrix,
	const gchar  *path
){
	LfDfmodPrefabCollider *c;

	if (!component_enabled(v) || lf_unity_value_get_int(v, "m_IsTrigger", 0) != 0)
		return;
	c = g_new0(LfDfmodPrefabCollider, 1);
	memcpy(c->matrix, matrix, sizeof(c->matrix));
	if (component->o->class_id == LF_UNITY_CLASS_SPHERE_COLLIDER ||
	    component->o->class_id == LF_UNITY_CLASS_CAPSULE_COLLIDER) {
		LfUnityValue *r;

		/* m_Radius (and a capsule's m_Height, m_Direction) about m_Center */
		r = lf_unity_value_get(v, "m_Radius");
		if (r == NULL || r->kind != LF_UNITY_VALUE_FLOAT || !isfinite(r->f) || r->f <= 0.0 ||
		    !read_floats(v, "m_Center", XYZ, 3, c->center)) {
			g_debug("prefab %s: the %s on %s has no radius or centre; skipped", w->prefab->name,
			        lf_unity_class_name(component->o->class_id), path);
			g_free(c);
			return;
		}
		c->radius = (gfloat)r->f;
		if (component->o->class_id == LF_UNITY_CLASS_SPHERE_COLLIDER) {
			c->kind = LF_DFMOD_COLLIDER_SPHERE;
		} else {
			LfUnityValue *h;

			c->kind = LF_DFMOD_COLLIDER_CAPSULE;
			h = lf_unity_value_get(v, "m_Height");
			c->height = h != NULL && h->kind == LF_UNITY_VALUE_FLOAT && isfinite(h->f) ? (gfloat)h->f : 0.0f;
			/* a capsule never shorter than its two caps */
			c->height = MAX(c->height, 2.0f * c->radius);
			c->direction = (gint)CLAMP(lf_unity_value_get_int(v, "m_Direction", 1), 0, 2);
		}
	} else if (component->o->class_id == LF_UNITY_CLASS_BOX_COLLIDER) {
		c->kind = LF_DFMOD_COLLIDER_BOX;
		if (!read_floats(v, "m_Size", XYZ, 3, c->size) ||
		    !read_floats(v, "m_Center", XYZ, 3, c->center)) {
			g_debug("prefab %s: the BoxCollider on %s has no size; skipped", w->prefab->name, path);
			g_free(c);
			return;
		}
	} else {
		g_autoptr(GError) error = NULL;
		Ref mesh;

		c->kind = LF_DFMOD_COLLIDER_MESH;
		if (!resolve(w, component, lf_unity_value_get(v, "m_Mesh"), &mesh, "a MeshCollider")) {
			g_free(c);
			return;
		}
		c->mesh = load_mesh(&mesh, &error);
		if (c->mesh == NULL) {
			w->prefab->unresolved++;
			g_debug("prefab %s: the MeshCollider on %s: %s", w->prefab->name, path, error->message);
			g_free(c);
			return;
		}
	}
	g_ptr_array_add(w->prefab->colliders, c);
}

/* reads the components of GameObject @go into @node */
static gboolean
read_components(
	Walk          *w,
	const Ref     *go_ref,
	LfUnityValue  *go,
	const gfloat  *matrix,
	const gchar   *path,
	Node          *node,
	GError       **error
){
	LfUnityValue *list;
	guint i;

	list = lf_unity_value_get(go, "m_Component");
	if (list == NULL || list->kind != LF_UNITY_VALUE_ARRAY) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "prefab %s: GameObject %s has no component list", w->prefab->name, path);
		return FALSE;
	}
	for (i = 0; i < list->children->len; i++) {
		g_autoptr(LfUnityValue) v = NULL;
		g_autoptr(GError) local = NULL;
		LfUnityValue *pair;
		LfUnityValue *pptr;
		const gchar *cls;
		Ref c;

		pair = (LfUnityValue *)g_ptr_array_index(list->children, i);
		/* 2019: ComponentPair { component }; Unity 5: pair { first, second } */
		pptr = lf_unity_value_get(pair, "component");
		if (pptr == NULL)
			pptr = lf_unity_value_get(pair, "second");
		if (!resolve(w, go_ref, pptr, &c, "a component"))
			continue;

		switch (c.o->class_id) {
		case LF_UNITY_CLASS_TRANSFORM:
		case LF_UNITY_CLASS_RECT_TRANSFORM:
			break;   /* the walk's own */
		case LF_UNITY_CLASS_MESH_FILTER:
			v = read_ref(&c, &local);
			if (v == NULL)
				break;
			node->has_filter = resolve(w, &c, lf_unity_value_get(v, "m_Mesh"), &node->filter_mesh,
			                           "a MeshFilter");
			break;
		case LF_UNITY_CLASS_MESH_RENDERER:
			v = read_ref(&c, &local);
			if (v != NULL && node->renderer == NULL) {
				node->renderer = (LfUnityValue *)g_steal_pointer(&v);
				node->renderer_ref = c;
			}
			break;
		case LF_UNITY_CLASS_BOX_COLLIDER:
			if (!node->has_box) {
				node->first_box = c;
				node->has_box = TRUE;
			}
			v = read_ref(&c, &local);
			if (v != NULL)
				add_collider(w, &c, v, matrix, path);
			break;
		case LF_UNITY_CLASS_MESH_COLLIDER:
		case LF_UNITY_CLASS_SPHERE_COLLIDER:
		case LF_UNITY_CLASS_CAPSULE_COLLIDER:
			v = read_ref(&c, &local);
			if (v != NULL)
				add_collider(w, &c, v, matrix, path);
			break;
		case LF_UNITY_CLASS_PARTICLE_SYSTEM:
			v = read_ref(&c, &local);
			if (v != NULL && node->particles == NULL)
				node->particles = (LfUnityValue *)g_steal_pointer(&v);
			break;
		case LF_UNITY_CLASS_PARTICLE_SYSTEM_RENDERER:
			v = read_ref(&c, &local);
			if (v != NULL && node->particle_renderer == NULL) {
				node->particle_renderer = (LfUnityValue *)g_steal_pointer(&v);
				node->particle_renderer_ref = c;
			}
			break;
		case LF_UNITY_CLASS_MONO_BEHAVIOUR: {
			const gchar *script;

			v = read_ref(&c, &local);
			if (v == NULL)
				break;
			script = script_name(w, &c, v);
			if (g_strcmp0(script, "RuntimeMaterials") == 0 && component_enabled(v)) {
				if (node->runtime == NULL)
					node->runtime = (LfUnityValue *)g_steal_pointer(&v);
				break;
			}
			if (g_strcmp0(script, "CustomDoor") == 0) {
				/* DFU reads every CustomDoor of the model, enabled or not
				 * (GetComponentsInChildren() includes disabled ones) */
				if (node->doors == NULL) {
					node->doors = g_ptr_array_new_with_free_func((GDestroyNotify)lf_unity_value_free);
					node->door_refs = g_array_new(FALSE, FALSE, sizeof(Ref));
				}
				g_ptr_array_add(node->doors, g_steal_pointer(&v));
				g_array_append_val(node->door_refs, c);
				break;
			}
			g_ptr_array_add(w->prefab->skipped,
			                g_strdup_printf("%s on %s", script != NULL ? script : "a script", path));
			break;
		}
		default:
			cls = lf_unity_class_name(c.o->class_id);
			if (cls != NULL)
				g_ptr_array_add(w->prefab->skipped, g_strdup_printf("%s on %s", cls, path));
			else
				g_ptr_array_add(w->prefab->skipped,
				                g_strdup_printf("class %d on %s", c.o->class_id, path));
			break;
		}
		if (local != NULL) {
			w->prefab->unresolved++;
			g_debug("prefab %s: a component of %s does not read: %s", w->prefab->name, path,
			        local->message);
		}
	}
	return TRUE;
}

/* the drawn part of @node, when it has a mesh and an enabled renderer */
static gboolean
add_part(
	Walk          *w,
	Node          *node,
	const gfloat  *matrix,
	const gchar   *path,
	const Spin    *spin,
	GError       **error
){
	LfDfmodPrefabPart *part;
	LfUnityValue *slots;
	LfUnityMesh *mesh;
	guint i;

	if (!node->has_filter || node->renderer == NULL || !component_enabled(node->renderer))
		return TRUE;
	mesh = load_mesh(&node->filter_mesh, error);
	if (mesh == NULL) {
		g_prefix_error(error, "prefab %s, %s: ", w->prefab->name, path);
		return FALSE;
	}

	part = g_new0(LfDfmodPrefabPart, 1);
	memcpy(part->matrix, matrix, sizeof(part->matrix));
	part->mesh = mesh;
	part->node = g_strdup(path);
	part->materials = g_ptr_array_new_with_free_func((GDestroyNotify)lf_dfmod_material_unref);
	if (spin->behaviour != NULL) {
		part->spin = spin->behaviour;
		part->spin_node = g_strdup(spin->path);
		memcpy(part->spin_matrix, spin->matrix, sizeof(part->spin_matrix));
	}

	/* --- the renderer's material slots --- */
	slots = lf_unity_value_get(node->renderer, "m_Materials");
	for (i = 0; slots != NULL && slots->kind == LF_UNITY_VALUE_ARRAY && i < slots->children->len; i++) {
		LfDfmodMaterial *m;
		Ref r;

		m = NULL;
		if (resolve(w, &node->renderer_ref, (LfUnityValue *)g_ptr_array_index(slots->children, i), &r,
		            "a material slot"))
			m = load_material(w, &r);
		g_ptr_array_add(part->materials, m);
	}

	/* --- RuntimeMaterials: Daggerfall textures by slot (RuntimeMaterials.ApplyMaterials) --- */
	if (node->runtime != NULL) {
		LfUnityValue *entries;

		entries = lf_unity_value_get(node->runtime, "Materials");
		for (i = 0; entries != NULL && entries->kind == LF_UNITY_VALUE_ARRAY &&
		            i < entries->children->len; i++) {
			LfUnityValue *e;
			gint64 index;
			gint64 archive;
			gint64 record;

			e = (LfUnityValue *)g_ptr_array_index(entries->children, i);
			index = lf_unity_value_get_int(e, "Index", -1);
			archive = lf_unity_value_get_int(e, "Archive", -1);
			record = lf_unity_value_get_int(e, "Record", -1);
			if (index < 0 || index > 255 || archive < 0 || archive > 511 || record < 0 ||
			    record > 255) {
				g_debug("prefab %s: RuntimeMaterials on %s: entry %u (slot %" G_GINT64_FORMAT
				        ", TEXTURE.%" G_GINT64_FORMAT " %" G_GINT64_FORMAT ") ignored",
				        w->prefab->name, path, i, index, archive, record);
				continue;
			}
			while (part->materials->len <= (guint)index)
				g_ptr_array_add(part->materials, NULL);
			g_clear_pointer(&g_ptr_array_index(part->materials, (guint)index),
			                lf_dfmod_material_unref);
			g_ptr_array_index(part->materials, (guint)index) =
				runtime_material((gint)archive, (gint)record,
				                 lf_unity_value_get_int(e, "ApplyClimate", 0) != 0);
		}
	}

	/* what is drawn: submesh i with material slot i (Unity draws no
	 * submesh without a material) */
	for (i = 0; i < mesh->n_submeshes && i < part->materials->len; i++) {
		if (g_ptr_array_index(part->materials, i) != NULL)
			w->prefab->n_triangles += mesh->submeshes[i].n_indices / 3;
	}
	g_ptr_array_add(w->prefab->parts, part);
	return TRUE;
}

/*
 * add_particles:
 * The GameObject's ParticleSystem, drawn through its
 * ParticleSystemRenderer (Unity draws nothing without an enabled one, nor
 * with render mode None), with the renderer's first material.
 */
static void
add_particles(
	Walk         *w,
	Node         *node,
	const gfloat *matrix,
	const gchar  *path
){
	LfDfmodPrefabParticles *rec;
	LfUnityValue *slots;

	if (node->particles == NULL)
		return;
	if (node->particle_renderer == NULL || !component_enabled(node->particle_renderer) ||
	    lf_unity_value_get_int(node->particle_renderer, "m_RenderMode", 0) == 5) {
		g_debug("prefab %s: the ParticleSystem on %s has no renderer that draws; not drawn",
		        w->prefab->name, path);
		return;
	}
	rec = g_new0(LfDfmodPrefabParticles, 1);
	memcpy(rec->matrix, matrix, sizeof(rec->matrix));
	rec->node = g_strdup(path);
	lf_dfmod_read_particle_system(node->particles, &rec->params);
	lf_dfmod_read_particle_renderer(node->particle_renderer, &rec->params);
	slots = lf_unity_value_get(node->particle_renderer, "m_Materials");
	if (slots != NULL && slots->kind == LF_UNITY_VALUE_ARRAY && slots->children->len > 0) {
		Ref r;

		if (resolve(w, &node->particle_renderer_ref, (LfUnityValue *)g_ptr_array_index(slots->children, 0),
		            &r, "a particle material"))
			rec->material = load_material(w, &r);
	}
	if (rec->params.skipped != NULL)
		g_debug("prefab %s: the ParticleSystem on %s: %s not simulated", w->prefab->name, path,
		        rec->params.skipped);
	g_ptr_array_add(w->prefab->particles, rec);
}

/*
 * add_doors:
 * CustomDoor.Awake(): each door's trigger is its DoorTrigger field, else
 * the GameObject's first BoxCollider; a door without a box is left out
 * (DFU would throw).
 */
static void
add_doors(
	Walk        *w,
	Node        *node,
	const gchar *path
){
	guint i;

	for (i = 0; node->doors != NULL && i < node->doors->len; i++) {
		g_autoptr(LfUnityValue) box = NULL;
		LfUnityValue *door;
		LfDfmodCustomDoor d;
		Ref trigger;
		gboolean found;

		door = (LfUnityValue *)g_ptr_array_index(node->doors, i);
		found = resolve(w, &g_array_index(node->door_refs, Ref, i),
		                lf_unity_value_get(door, "DoorTrigger"), &trigger, "a CustomDoor's trigger") &&
		        trigger.o->class_id == LF_UNITY_CLASS_BOX_COLLIDER;
		if (!found && node->has_box) {
			trigger = node->first_box;
			found = TRUE;
		}
		if (found)
			box = read_ref(&trigger, NULL);
		memset(&d, 0, sizeof(d));
		if (box == NULL || !read_floats(box, "m_Center", XYZ, 3, d.center) ||
		    !read_floats(box, "m_Size", XYZ, 3, d.size)) {
			g_ptr_array_add(w->prefab->skipped, g_strdup_printf("CustomDoor without a trigger on %s", path));
			continue;
		}
		d.door_type = (gint)lf_unity_value_get_int(door, "DoorType", 1);
		d.copied = (gint)lf_unity_value_get_int(door, "StaticDoorCopied", -1);
		d.disable_classic = lf_unity_value_get_int(door, "DisableClassicDoors", 0) != 0;
		g_array_append_val(w->prefab->doors, d);
	}
}

/*
 * walk:
 * The GameObject of Transform @t and its subtree.  @parent is the matrix
 * of the parent into the prefab root's space; the root (@depth 0) keeps
 * only its scale (MeshReplacement.ImportCustomGameobject() overwrites
 * its position and rotation with the model's, multiplies its scale).
 */
static gboolean
walk(
	Walk          *w,
	const Ref     *t,
	const gfloat  *parent,
	const gchar   *parent_path,
	const gchar   *parent_rel,
	const Spin    *parent_spin,
	guint          depth,
	GError       **error
){
	g_autoptr(LfUnityValue) tv = NULL;
	g_autoptr(LfUnityValue) gv = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *rel = NULL;
	LfUnityValue *children;
	GPtrArray *types;
	Spin spin;
	guint first_collider;
	gfloat pos[3] = { 0.0f, 0.0f, 0.0f };
	gfloat rot[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat scale[3] = { 1.0f, 1.0f, 1.0f };
	gfloat local[16];
	gfloat matrix[16];
	Node node;
	Ref go;
	guint i;

	/* --- the Transform, guarded against cycles and depth --- */
	if (depth > MAX_DEPTH) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "prefab %s: the Transform hierarchy nests deeper than %u", w->prefab->name,
		            MAX_DEPTH);
		return FALSE;
	}
	if (t->o->class_id != LF_UNITY_CLASS_TRANSFORM && t->o->class_id != LF_UNITY_CLASS_RECT_TRANSFORM) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "prefab %s: a child of %s is class %d, not a Transform", w->prefab->name,
		            parent_path, t->o->class_id);
		return FALSE;
	}
	key = g_strdup_printf("%p:%u:%" G_GINT64_FORMAT, (gpointer)t->mod, t->file, t->o->path_id);
	if (g_hash_table_contains(w->visited, key)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "prefab %s: the Transform hierarchy loops back to %s", w->prefab->name,
		            parent_path);
		return FALSE;
	}
	g_hash_table_add(w->visited, g_steal_pointer(&key));
	tv = read_ref(t, error);
	if (tv == NULL) {
		g_prefix_error(error, "prefab %s: ", w->prefab->name);
		return FALSE;
	}

	/* --- its GameObject: inactive ones are left out with their subtree --- */
	if (!resolve(w, t, lf_unity_value_get(tv, "m_GameObject"), &go, "a Transform's GameObject") ||
	    go.o->class_id != LF_UNITY_CLASS_GAME_OBJECT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "prefab %s: a Transform under %s has no GameObject", w->prefab->name,
		            parent_path);
		return FALSE;
	}
	gv = read_ref(&go, error);
	if (gv == NULL) {
		g_prefix_error(error, "prefab %s: ", w->prefab->name);
		return FALSE;
	}
	name = lf_unity_value_dup_string(gv, "m_Name");
	path = depth == 0 ? g_strdup(name != NULL ? name : "") :
	       g_strdup_printf("%s/%s", parent_path, name != NULL ? name : "");
	/* the path below the root, as the .imported document keys it */
	rel = depth == 0 ? g_strdup("") :
	      depth == 1 ? g_strdup(name != NULL ? name : "") :
	      g_strdup_printf("%s/%s", parent_rel, name != NULL ? name : "");
	if (lf_unity_value_get_int(gv, "m_IsActive", 1) == 0)
		return TRUE;
	w->prefab->n_nodes++;

	/* --- its matrix into the root's space --- */
	if (!read_floats(tv, "m_LocalPosition", XYZ, 3, pos) ||
	    !read_floats(tv, "m_LocalRotation", XYZW, 4, rot) ||
	    !read_floats(tv, "m_LocalScale", XYZ, 3, scale)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "prefab %s: the Transform of %s lacks its position, rotation or scale",
		            w->prefab->name, path);
		return FALSE;
	}
	if (depth == 0) {
		static const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
		static const gfloat none[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

		mat_trs(zero, none, scale, local);
	} else {
		mat_trs(pos, rot, scale, local);
	}
	mat_mul(parent, local, matrix);

	/* --- pack-finish: its imported components; a spin behaviour turns
	 * it and everything below (the nearest spinning GameObject wins) --- */
	spin = *parent_spin;
	types = w->imported != NULL ? (GPtrArray *)g_hash_table_lookup(w->imported, rel) : NULL;
	for (i = 0; types != NULL && i < types->len; i++) {
		const gchar *type;
		const LfDfmodSpinBehaviour *b;

		type = (const gchar *)g_ptr_array_index(types, i);
		g_ptr_array_add(w->prefab->imported, g_strdup_printf("%s on %s", type, path));
		b = lf_dfmod_spin_behaviour(type);
		if (b != NULL && (spin.behaviour == NULL || spin.path != path)) {
			spin.behaviour = b;
			spin.path = path;
			spin.matrix = matrix;
			w->prefab->n_spinning++;
		}
	}

	/* --- components: mesh, renderer, colliders, scripts --- */
	memset(&node, 0, sizeof(node));
	first_collider = w->prefab->colliders->len;
	if (!read_components(w, &go, gv, matrix, path, &node, error) ||
	    !add_part(w, &node, matrix, path, &spin, error)) {
		node_clear(&node);
		return FALSE;
	}
	/* a spinning GameObject's colliders do not stand still with the rest */
	for (i = first_collider; spin.behaviour != NULL && i < w->prefab->colliders->len; i++)
		((LfDfmodPrefabCollider *)g_ptr_array_index(w->prefab->colliders, i))->spins = TRUE;
	add_particles(w, &node, matrix, path);
	add_doors(w, &node, path);
	node_clear(&node);

	/* --- the children --- */
	children = lf_unity_value_get(tv, "m_Children");
	for (i = 0; children != NULL && children->kind == LF_UNITY_VALUE_ARRAY &&
	            i < children->children->len; i++) {
		Ref child;

		if (!resolve(w, t, (LfUnityValue *)g_ptr_array_index(children->children, i), &child,
		             "a child Transform"))
			continue;
		if (!walk(w, &child, matrix, path, rel, &spin, depth + 1, error))
			return FALSE;
	}
	return TRUE;
}

/* the Transform among a GameObject's components */
static gboolean
find_transform(
	Walk         *w,
	const Ref    *go_ref,
	LfUnityValue *go,
	Ref          *out
){
	LfUnityValue *list;
	guint i;

	list = lf_unity_value_get(go, "m_Component");
	for (i = 0; list != NULL && list->kind == LF_UNITY_VALUE_ARRAY && i < list->children->len; i++) {
		LfUnityValue *pair;
		LfUnityValue *pptr;

		pair = (LfUnityValue *)g_ptr_array_index(list->children, i);
		pptr = lf_unity_value_get(pair, "component");
		if (pptr == NULL)
			pptr = lf_unity_value_get(pair, "second");
		if (resolve(w, go_ref, pptr, out, "a component") &&
		    (out->o->class_id == LF_UNITY_CLASS_TRANSFORM ||
		     out->o->class_id == LF_UNITY_CLASS_RECT_TRANSFORM))
			return TRUE;
	}
	return FALSE;
}

LfDfmodPrefab *
lf_dfmod_load_prefab(
	LfDfmod       *self,
	LfDfmodAsset  *asset,
	GPtrArray     *mods,
	GError       **error
){
	g_autoptr(LfDfmodPrefab) prefab = NULL;
	g_autoptr(LfUnityValue) go = NULL;
	g_autoptr(GHashTable) visited = NULL;
	g_autoptr(GHashTable) imported = NULL;
	PrefabCache *cache;
	Spin still;
	LfDfmodPrefab *cached;
	gfloat identity[16];
	Walk w;
	Ref root;
	Ref transform;

	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	g_return_val_if_fail(asset != NULL, NULL);

	cache = cache_of(self);
	cached = (LfDfmodPrefab *)g_hash_table_lookup(cache->prefabs, asset);
	if (cached != NULL)
		return lf_dfmod_prefab_ref(cached);

	/* --- the prefab record --- */
	prefab = g_new0(LfDfmodPrefab, 1);
	prefab->ref_count = 1;
	prefab->name = g_strdup(lf_dfmod_asset_get_name(asset));
	prefab->source = g_strdup_printf("dfmod:%s/%s", lf_dfmod_get_name(self),
	                                 lf_dfmod_asset_get_container(asset) != NULL ?
	                                 lf_dfmod_asset_get_container(asset) : prefab->name);
	prefab->parts = g_ptr_array_new_with_free_func(part_free);
	prefab->colliders = g_ptr_array_new_with_free_func(collider_free);
	prefab->particles = g_ptr_array_new_with_free_func(particles_free);
	prefab->doors = g_array_new(FALSE, FALSE, sizeof(LfDfmodCustomDoor));
	prefab->skipped = g_ptr_array_new_with_free_func(g_free);
	prefab->imported = g_ptr_array_new_with_free_func(g_free);

	/* --- the root GameObject and its Transform --- */
	root.mod = self;
	root.file = lf_dfmod_asset_get_file_index(asset);
	root.f = lf_dfmod_get_file(self, root.file);
	root.o = root.f != NULL ? lf_unity_asset_file_find_object(root.f, lf_dfmod_asset_get_path_id(asset))
	                        : NULL;
	if (root.o == NULL || root.o->class_id != LF_UNITY_CLASS_GAME_OBJECT) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s is not a GameObject of %s",
		            prefab->name, lf_dfmod_get_name(self));
		return NULL;
	}
	go = read_ref(&root, error);
	if (go == NULL) {
		g_prefix_error(error, "prefab %s: ", prefab->name);
		return NULL;
	}

	visited = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	w.self = self;
	w.mods = mods;
	w.prefab = prefab;
	w.visited = visited;
	/* pack-finish: the components the mod builder moved out of the prefab */
	imported = read_imported(self, prefab);
	w.imported = imported;
	if (!find_transform(&w, &root, go, &transform)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "prefab %s has no Transform",
		            prefab->name);
		return NULL;
	}
	mat_identity(identity);
	memset(&still, 0, sizeof(still));
	if (!walk(&w, &transform, identity, "", "", &still, 0, error))
		return NULL;
	/* pack-behaviours: the root's material swap, season and crop field */
	if (imported != NULL)
		lf_dfmod_read_behaviours(self, prefab);

	g_debug("prefab %s (%s): %u node(s), %u mesh part(s), %u triangle(s), %u collider(s), "
	        "%u particle system(s), %u custom door(s), %u component(s) skipped, "
	        "%u imported component(s), %u spinning, %u reference(s) unresolved", prefab->name,
	        prefab->source, prefab->n_nodes, prefab->parts->len, prefab->n_triangles,
	        prefab->colliders->len, prefab->particles->len, prefab->doors->len,
	        prefab->skipped->len, prefab->imported->len, prefab->n_spinning, prefab->unresolved);
	g_hash_table_insert(cache->prefabs, asset, lf_dfmod_prefab_ref(prefab));
	return (LfDfmodPrefab *)g_steal_pointer(&prefab);
}

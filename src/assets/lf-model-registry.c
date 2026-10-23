/*
 * lf-model-registry.c - replacement and added 3D models (glTF) by id and name
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 unit U9.3 (docs/mods/models.org).  The glTF reading is libregnum's
 * LrgGltfGeometry (headless, validated); this file finds the files in
 * the VFS overlays, applies the optional YAML sidecar, and converts the
 * scene-space triangles into an LfMesh in Daggerfall units so the
 * existing batch and collision code takes them unchanged.
 *
 * The naming of Daggerfall-textured materials ("TEXTURE.210 [Index=3]")
 * follows Daggerfall Unity's (MIT) material names; the file layout
 * (models/<id>, models/<archive>_<record>) is our own, with DFU's flat
 * prefab name (<archive>_<record>-0) accepted too.
 */

#include "librefall.h"
#include "assets/lf-model-registry-private.h"
#include "assets/lf-prefab-models-private.h"
#include "formats/lf-mesh-private.h"
#include "world/lf-mesh-rig-private.h"

#include <libregnum.h>
#include <yaml-glib.h>
#include <math.h>
#include <string.h>

/* engine units per Daggerfall unit, inverted */
#define DF_UNITS_PER_ENGINE (1.0f / LF_WORLD_SCALE)

struct _LfModelRegistry {
	GObject     parent_instance;

	LfAssets   *assets;        /* weak: the store owns us */
	GHashTable *named_paths;   /* name -> path (registered) */
	GHashTable *id_paths;      /* GUINT_TO_POINTER(model id + 1) -> path */
	GHashTable *flat_paths;    /* GUINT_TO_POINTER(flat key) -> path */
	GHashTable *named;         /* name -> LfMesh* */
	GHashTable *flats;         /* GUINT_TO_POINTER(flat key) -> LfMesh* or NULL (absent) */
	guint       replaced;
	LfPrefabModels *prefabs;   /* the bundles' prefabs (lf-prefab-models.c) */
};

G_DEFINE_FINAL_TYPE(LfModelRegistry, lf_model_registry, G_TYPE_OBJECT)

static void
lf_model_registry_finalize(GObject *object)
{
	LfModelRegistry *self;

	self = LF_MODEL_REGISTRY(object);
	g_hash_table_unref(self->named_paths);
	g_hash_table_unref(self->id_paths);
	g_hash_table_unref(self->flat_paths);
	g_hash_table_unref(self->named);
	g_hash_table_unref(self->flats);
	lf_prefab_models_free(self->prefabs);

	G_OBJECT_CLASS(lf_model_registry_parent_class)->finalize(object);
}

static void
lf_model_registry_class_init(LfModelRegistryClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_model_registry_finalize;
}

static void
mesh_unref_nullable(gpointer data)
{
	if (data != NULL)
		lf_mesh_unref((LfMesh *)data);
}

static void
lf_model_registry_init(LfModelRegistry *self)
{
	self->named_paths = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->id_paths = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	self->flat_paths = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	self->named = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                    (GDestroyNotify)lf_mesh_unref);
	self->flats = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                    mesh_unref_nullable);
}

LfModelRegistry *
lf_model_registry_new(LfAssets *assets)
{
	LfModelRegistry *self;

	g_return_val_if_fail(LF_IS_ASSETS(assets), NULL);

	self = (LfModelRegistry *)g_object_new(LF_TYPE_MODEL_REGISTRY, NULL);
	self->assets = assets;
	self->prefabs = lf_prefab_models_new(assets);
	return self;
}

static guint
flat_key(
	guint archive,
	guint record
){
	return (archive << 8) | (record & 0xff);
}

/* ------------------------------------------------------------------ */
/* Sidecar                                                             */
/* ------------------------------------------------------------------ */

/*
 * Placement:
 * The sidecar's transform from file space to engine space:
 * engine = R * (scale * point) + offset, R = Rz * Ry * Rx (degrees about
 * the engine axes, X first), and the collision choice.
 */
typedef struct {
	gfloat          scale[3];
	gfloat          rotation[3];
	gfloat          offset[3];
	LfMeshCollision collision;
	gfloat          matrix[9];   /* row-major R * diag(scale) */
	gfloat          normal[9];   /* row-major inverse transpose */
	gboolean        mirrored;
} Placement;

static gboolean
scalar_number(
	YamlNode     *node,
	gfloat       *out
){
	const gchar *text;
	gchar *end;
	gdouble value;

	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_SCALAR)
		return FALSE;
	text = yaml_node_get_scalar(node);
	if (text == NULL)
		return FALSE;
	value = g_ascii_strtod(text, &end);
	if (end == text || *end != '\0' || !isfinite(value))
		return FALSE;
	*out = (gfloat)value;
	return TRUE;
}

/* a number, or a sequence of exactly three numbers; @broadcast fills
 * all three from one number */
static gboolean
read_vector(
	YamlMapping  *mapping,
	const gchar  *key,
	gboolean      broadcast,
	gfloat       *out,
	const gchar  *path,
	GError      **error
){
	YamlNode *node;
	gfloat one;

	if (!yaml_mapping_has_member(mapping, key))
		return TRUE;
	node = yaml_mapping_get_member(mapping, key);
	if (broadcast && scalar_number(node, &one)) {
		out[0] = out[1] = out[2] = one;
		return TRUE;
	}
	if (node != NULL && yaml_node_get_node_type(node) == YAML_NODE_SEQUENCE) {
		YamlSequence *seq;
		guint i;

		seq = yaml_node_get_sequence(node);
		if (yaml_sequence_get_length(seq) == 3) {
			for (i = 0; i < 3; i++) {
				if (!scalar_number(yaml_sequence_get_element(seq, i), &out[i]))
					break;
			}
			if (i == 3)
				return TRUE;
		}
	}
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "%s: \"%s\" must be %s three numbers", path, key,
	            broadcast ? "a number or" : "");
	return FALSE;
}

/* fills the matrices from scale and rotation */
static void
placement_finish(Placement *p)
{
	gfloat rx;
	gfloat ry;
	gfloat rz;
	gfloat r[9];
	gfloat det;
	guint i;
	guint j;

	rx = p->rotation[0] * (gfloat)G_PI / 180.0f;
	ry = p->rotation[1] * (gfloat)G_PI / 180.0f;
	rz = p->rotation[2] * (gfloat)G_PI / 180.0f;

	/* Rz * Ry * Rx, row-major */
	r[0] = cosf(rz) * cosf(ry);
	r[1] = cosf(rz) * sinf(ry) * sinf(rx) - sinf(rz) * cosf(rx);
	r[2] = cosf(rz) * sinf(ry) * cosf(rx) + sinf(rz) * sinf(rx);
	r[3] = sinf(rz) * cosf(ry);
	r[4] = sinf(rz) * sinf(ry) * sinf(rx) + cosf(rz) * cosf(rx);
	r[5] = sinf(rz) * sinf(ry) * cosf(rx) - cosf(rz) * sinf(rx);
	r[6] = -sinf(ry);
	r[7] = cosf(ry) * sinf(rx);
	r[8] = cosf(ry) * cosf(rx);

	/* M = R * diag(s); its inverse transpose is R * diag(1 / s) */
	for (i = 0; i < 3; i++) {
		for (j = 0; j < 3; j++) {
			p->matrix[i * 3 + j] = r[i * 3 + j] * p->scale[j];
			p->normal[i * 3 + j] = r[i * 3 + j] / p->scale[j];
		}
	}
	det = p->scale[0] * p->scale[1] * p->scale[2];
	p->mirrored = det < 0.0f;
}

static void
placement_init(Placement *p)
{
	p->scale[0] = p->scale[1] = p->scale[2] = 1.0f;
	memset(p->rotation, 0, sizeof(p->rotation));
	memset(p->offset, 0, sizeof(p->offset));
	p->collision = LF_MESH_COLLISION_MODEL;
	placement_finish(p);
}

/*
 * read_sidecar:
 * <stem>.yaml next to the model, when present:
 *
 *   scale: 1.5            # or [x, y, z]
 *   rotation: [0, 90, 0]  # degrees about engine X, Y, Z
 *   offset: [0, 0.2, 0]   # engine units (metres), after scale and rotation
 *   collision: model      # model | original | none
 *
 * A missing sidecar is fine; a broken one is an error (the model then
 * falls back to the original rather than drawing misplaced).
 */
static gboolean
read_sidecar(
	const gchar  *model_path,
	Placement    *p,
	GError      **error
){
	g_autofree gchar *stem = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *sidecar = NULL;
	g_autofree gchar *wanted = NULL;
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GError) local = NULL;
	YamlNode *root;
	YamlMapping *mapping;
	const gchar *dot;
	guint axis;

	placement_init(p);

	dir = g_path_get_dirname(model_path);
	stem = g_path_get_basename(model_path);
	dot = strrchr(stem, '.');
	if (dot != NULL)
		stem[dot - stem] = '\0';
	wanted = g_strconcat(stem, ".yaml", NULL);
	sidecar = lf_fs_find_child_ci(dir, wanted);
	if (sidecar == NULL || !g_file_test(sidecar, G_FILE_TEST_IS_REGULAR))
		return TRUE;

	parser = yaml_parser_new();
	if (!yaml_parser_load_from_file(parser, sidecar, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", sidecar, local->message);
		return FALSE;
	}
	root = yaml_parser_get_root(parser);
	if (root == NULL || yaml_node_get_node_type(root) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type(root) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: not a mapping", sidecar);
		return FALSE;
	}
	mapping = yaml_node_get_mapping(root);

	if (!read_vector(mapping, "scale", TRUE, p->scale, sidecar, error) ||
	    !read_vector(mapping, "rotation", FALSE, p->rotation, sidecar, error) ||
	    !read_vector(mapping, "offset", FALSE, p->offset, sidecar, error))
		return FALSE;
	for (axis = 0; axis < 3; axis++) {
		if (fabsf(p->scale[axis]) < 1e-6f) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: a scale of zero flattens the model", sidecar);
			return FALSE;
		}
	}

	if (yaml_mapping_has_member(mapping, "collision")) {
		YamlNode *node;
		const gchar *nick;
		gint value;

		node = yaml_mapping_get_member(mapping, "collision");
		nick = node != NULL && yaml_node_get_node_type(node) == YAML_NODE_SCALAR ?
		       yaml_node_get_scalar(node) : NULL;
		if (nick == NULL || !lf_enum_from_nick(LF_TYPE_MESH_COLLISION, nick, &value)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: collision must be model, original or none", sidecar);
			return FALSE;
		}
		p->collision = (LfMeshCollision)value;
	}

	placement_finish(p);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Materials                                                           */
/* ------------------------------------------------------------------ */

/*
 * parse_df_texture:
 * "TEXTURE.210 [Index=3]" (DFU), "TEXTURE.210_3" or "TEXTURE.210/3",
 * any case, optionally followed by an exporter's ".001"-style suffix.
 */
static gboolean
parse_df_texture(
	const gchar *name,
	guint       *archive,
	guint       *record
){
	g_autofree gchar *lower = NULL;
	const gchar *p;
	gchar *end;
	guint64 a;
	guint64 r;

	if (name == NULL)
		return FALSE;
	lower = g_ascii_strdown(name, -1);
	if (!g_str_has_prefix(lower, "texture."))
		return FALSE;
	p = lower + strlen("texture.");
	if (!g_ascii_isdigit(*p))
		return FALSE;
	a = g_ascii_strtoull(p, &end, 10);
	p = end;
	if (g_str_has_prefix(p, " [index=")) {
		p += strlen(" [index=");
		if (!g_ascii_isdigit(*p))
			return FALSE;
		r = g_ascii_strtoull(p, &end, 10);
		if (*end != ']')
			return FALSE;
		p = end + 1;
	} else if (*p == '_' || *p == '/') {
		p++;
		if (!g_ascii_isdigit(*p))
			return FALSE;
		r = g_ascii_strtoull(p, &end, 10);
		p = end;
	} else {
		return FALSE;
	}
	if (*p != '\0' && *p != '.')
		return FALSE;
	if (a > 511 || r > 255)
		return FALSE;
	*archive = (guint)a;
	*record = (guint)r;
	return TRUE;
}

/*
 * Material:
 * How one glTF material (or none, index -1) is drawn: a Daggerfall
 * texture (UVs scaled to its texels) or an image submesh.
 */
typedef struct {
	gboolean resolved;
	gboolean df;
	guint    archive;
	guint    record;
	guint    width;
	guint    height;
	guint    submesh;
	gchar   *key;           /* the image material's key, NULL for a Daggerfall texture */
	GrlImage *image;        /* its base colour image (not referenced) */
	guint8   color[4];
	gboolean cutout;
	gfloat   uv[6];         /* KHR_texture_transform: u' = m0 u + m1 v + m2, v' = m3 u + m4 v + m5 */
} Material;

/*
 * map_image:
 * The glTF image @index (cached in @images by index), NULL when it
 * cannot be decoded (the slot is then skipped with a debug line).
 */
static GrlImage *
map_image(
	LrgGltfGeometry *geometry,
	GHashTable      *images,
	gint             index,
	const gchar     *path
){
	g_autoptr(GError) error = NULL;
	GrlImage *image;

	if (index < 0)
		return NULL;
	image = (GrlImage *)g_hash_table_lookup(images, GINT_TO_POINTER(index));
	if (image != NULL)
		return image;
	image = lrg_gltf_geometry_load_image(geometry, (guint)index, &error);
	if (image == NULL) {
		g_debug("models: %s: image %d: %s", path, index, error->message);
		return NULL;
	}
	g_hash_table_insert(images, GINT_TO_POINTER(index), image);
	return image;
}

/*
 * metallic_gloss_image:
 * glTF's metallic-roughness texture (green roughness, blue metallic) as
 * the lit shader reads metallic maps (Unity's MetallicGloss: metallic in
 * red, smoothness in alpha), the factors multiplied in.  A new image.
 */
static GrlImage *
metallic_gloss_image(
	GrlImage *source,
	gfloat    metallic,
	gfloat    roughness
){
	g_autoptr(GrlImage) copy = NULL;
	guint8 *pixels;
	gint width;
	gint height;
	gsize n;
	gsize i;
	gsize size;
	GrlImage *out;

	copy = grl_image_copy(source);
	width = grl_image_get_width(copy);
	height = grl_image_get_height(copy);
	n = (gsize)width * (gsize)height;
	pixels = (guint8 *)g_malloc(n * 4);
	{
		const guint8 *src;

		size = 0;
		src = grl_image_get_pixels(copy, &size);
		if (src == NULL || size < n * 4) {
			g_free(pixels);
			return NULL;
		}
		for (i = 0; i < n; i++) {
			gfloat rough;
			gfloat metal;

			rough = CLAMP((gfloat)src[i * 4 + 1] / 255.0f * roughness, 0.0f, 1.0f);
			metal = CLAMP((gfloat)src[i * 4 + 2] / 255.0f * metallic, 0.0f, 1.0f);
			pixels[i * 4 + 0] = (guint8)(metal * 255.0f + 0.5f);
			pixels[i * 4 + 1] = 0;
			pixels[i * 4 + 2] = 0;
			pixels[i * 4 + 3] = (guint8)((1.0f - rough) * 255.0f + 0.5f);
		}
	}
	out = grl_image_new_from_pixels(width, height, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
	g_free(pixels);
	return out;
}

static guint8
color_byte(gfloat v)
{
	return (guint8)(CLAMP(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

static gboolean
resolve_material(
	LfModelRegistry  *self,
	LfMesh           *mesh,
	LrgGltfGeometry  *geometry,
	const gchar      *path,
	gint              index,
	Material         *m,
	GHashTable       *images,
	GError          **error
){
	g_autofree gchar *key = NULL;
	GrlImage *image;
	gfloat rgba[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	guint8 color[4];
	gboolean cutout;
	gint image_index;
	const gchar *name;

	if (m->resolved)
		return TRUE;
	m->resolved = TRUE;
	m->uv[0] = m->uv[4] = 1.0f;
	if (index >= 0)
		(void)lrg_gltf_geometry_get_material_uv_transform(geometry, (guint)index, m->uv);

	name = index >= 0 ? lrg_gltf_geometry_get_material_name(geometry, (guint)index) : NULL;
	if (parse_df_texture(name, &m->archive, &m->record)) {
		if (!lf_assets_get_texture_size(self->assets, m->archive, m->record,
		                                &m->width, &m->height, error)) {
			g_prefix_error(error, "%s: material \"%s\": ", path, name);
			return FALSE;
		}
		m->df = TRUE;
		m->submesh = lf_mesh_submesh_for_texture(mesh, m->archive, m->record);
		return TRUE;
	}

	/* the material's own image, decoded once per glTF image; none is a
	 * white texel tinted by the base colour */
	image_index = index >= 0 ? lrg_gltf_geometry_get_material_image(geometry, (guint)index) : -1;
	image = (GrlImage *)g_hash_table_lookup(images, GINT_TO_POINTER(image_index));
	if (image == NULL) {
		if (image_index >= 0) {
			image = lrg_gltf_geometry_load_image(geometry, (guint)image_index, error);
			if (image == NULL) {
				g_prefix_error(error, "%s: ", path);
				return FALSE;
			}
		} else {
			static const guint8 white[4] = { 255, 255, 255, 255 };

			image = grl_image_new_from_pixels(1, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
			                                  white);
		}
		g_hash_table_insert(images, GINT_TO_POINTER(image_index), image);
	}

	if (index >= 0)
		lrg_gltf_geometry_get_material_color(geometry, (guint)index, rgba);
	color[0] = color_byte(rgba[0]);
	color[1] = color_byte(rgba[1]);
	color[2] = color_byte(rgba[2]);
	color[3] = color_byte(rgba[3]);
	cutout = index >= 0 &&
	         lrg_gltf_geometry_get_material_alpha_mode(geometry, (guint)index, NULL) !=
	         LRG_GLTF_ALPHA_MODE_OPAQUE;
	/* the occlusion map darkens a copy of the base colour (same size only) */
	if (index >= 0 && image_index >= 0) {
		gfloat strength;
		gint slot;
		GrlImage *occlusion;

		slot = lrg_gltf_geometry_get_material_occlusion_image(geometry, (guint)index, &strength);
		occlusion = map_image(geometry, images, slot, path);
		if (occlusion != NULL && grl_image_get_width(occlusion) == grl_image_get_width(image) &&
		    grl_image_get_height(occlusion) == grl_image_get_height(image)) {
			GrlImage *baked;
			guint8 *dst;
			const guint8 *occ;
			gsize size_dst;
			gsize size_occ;
			gsize q;

			baked = grl_image_copy(image);
			size_dst = 0;
			size_occ = 0;
			dst = grl_image_get_pixels(baked, &size_dst);
			occ = grl_image_get_pixels(occlusion, &size_occ);
			if (dst != NULL && occ != NULL && size_occ >= size_dst) {
				for (q = 0; q < size_dst / 4; q++) {
					gfloat a;

					a = 1.0f - strength * (1.0f - (gfloat)occ[q * 4] / 255.0f);
					dst[q * 4 + 0] = (guint8)((gfloat)dst[q * 4 + 0] * a);
					dst[q * 4 + 1] = (guint8)((gfloat)dst[q * 4 + 1] * a);
					dst[q * 4 + 2] = (guint8)((gfloat)dst[q * 4 + 2] * a);
				}
				/* kept by the table under a key of its own; the submesh draws it */
				g_hash_table_insert(images, GINT_TO_POINTER(-1000 - index), baked);
				image = baked;
			} else {
				g_object_unref(baked);
			}
		}
	}

	key = g_strdup_printf("%s#%d", path, index);
	m->df = FALSE;
	m->width = 1;
	m->height = 1;
	m->submesh = lf_mesh_submesh_for_image(mesh, key, image, color, cutout);
	m->key = g_strdup(key);
	m->image = image;
	memcpy(m->color, color, sizeof(color));
	m->cutout = cutout;

	/* the other PBR slots (gaps G8): the normal map and the metallic-roughness
	 * map (as metallic-gloss) go to the lit shader's material slots; the
	 * occlusion map darkens a copy of the base colour; the emissive map and
	 * factor glow in the material's own colour (the static batch's own
	 * emission colour, not the windows' shared glow). */
	if (index >= 0) {
		GrlImage *map;
		gfloat metallic;
		gfloat roughness;
		gint slot;

		slot = lrg_gltf_geometry_get_material_normal_image(geometry, (guint)index, NULL);
		map = map_image(geometry, images, slot, path);
		if (map != NULL)
			lf_mesh_set_submesh_map(mesh, m->submesh, LF_MESH_MAP_NORMAL, map);
		slot = lrg_gltf_geometry_get_material_metallic_image(geometry, (guint)index, &metallic,
		                                                     &roughness);
		map = map_image(geometry, images, slot, path);
		if (map != NULL) {
			g_autoptr(GrlImage) gloss = NULL;

			gloss = metallic_gloss_image(map, metallic, roughness);
			if (gloss != NULL)
				lf_mesh_set_submesh_map(mesh, m->submesh, LF_MESH_MAP_METALLIC, gloss);
		}
		{
			gfloat emissive[3];

			slot = lrg_gltf_geometry_get_material_emissive_image(geometry, (guint)index, emissive);
			if (emissive[0] > 0.0f || emissive[1] > 0.0f || emissive[2] > 0.0f) {
				map = map_image(geometry, images, slot, path);
				if (map != NULL)
					lf_mesh_set_submesh_map(mesh, m->submesh, LF_MESH_MAP_EMISSION, map);
				lf_mesh_set_submesh_emission(mesh, m->submesh, emissive);
			}
		}
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Conversion                                                          */
/* ------------------------------------------------------------------ */

static void
apply_placement(
	const Placement *p,
	const gfloat    *in,
	gfloat          *out
){
	out[0] = p->matrix[0] * in[0] + p->matrix[1] * in[1] + p->matrix[2] * in[2] + p->offset[0];
	out[1] = p->matrix[3] * in[0] + p->matrix[4] * in[1] + p->matrix[5] * in[2] + p->offset[1];
	out[2] = p->matrix[6] * in[0] + p->matrix[7] * in[1] + p->matrix[8] * in[2] + p->offset[2];
}

static void
apply_normal(
	const Placement *p,
	const gfloat    *in,
	gfloat          *out
){
	gfloat length;

	out[0] = p->normal[0] * in[0] + p->normal[1] * in[1] + p->normal[2] * in[2];
	out[1] = p->normal[3] * in[0] + p->normal[4] * in[1] + p->normal[5] * in[2];
	out[2] = p->normal[6] * in[0] + p->normal[7] * in[1] + p->normal[8] * in[2];
	length = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
	if (length > 1e-20f) {
		out[0] /= length;
		out[1] /= length;
		out[2] /= length;
	}
}

/* engine position -> Daggerfall units: the inverse of
 * lf_coords_df_to_engine(), (x, -y, -z) * 40 */
static void
engine_to_df(
	const gfloat *engine,
	gfloat       *df
){
	df[0] = engine[0] * DF_UNITS_PER_ENGINE;
	df[1] = -engine[1] * DF_UNITS_PER_ENGINE;
	df[2] = -engine[2] * DF_UNITS_PER_ENGINE;
}

static void
materials_free(
	Material *materials,
	guint     n_materials,
	Material *none
){
	guint i;

	for (i = 0; i < n_materials; i++)
		g_free(materials[i].key);
	g_free(none->key);
}

LfMesh *
lf_model_registry_load_file(
	LfModelRegistry  *self,
	const gchar      *path,
	guint32           object_id,
	LfMesh           *original,
	GError          **error
){
	g_autoptr(LrgGltfGeometry) geometry = NULL;
	g_autoptr(LfMesh) mesh = NULL;
	g_autoptr(GHashTable) images = NULL;
	g_autofree Material *materials = NULL;
	Material none;
	Placement placement;
	guint n_materials;
	guint p;

	g_return_val_if_fail(LF_IS_MODEL_REGISTRY(self), NULL);
	g_return_val_if_fail(path != NULL, NULL);

	geometry = lrg_gltf_geometry_new_from_file(path, error);
	if (geometry == NULL)
		return NULL;
	if (!read_sidecar(path, &placement, error))
		return NULL;
	if (lrg_gltf_geometry_get_triangle_count(geometry) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: the model has no triangles", path);
		return NULL;
	}

	mesh = lf_mesh_new(object_id, 0.0f);
	images = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_object_unref);
	n_materials = lrg_gltf_geometry_get_material_count(geometry);
	materials = g_new0(Material, MAX(n_materials, 1u));
	memset(&none, 0, sizeof(none));

	for (p = 0; p < lrg_gltf_geometry_get_primitive_count(geometry); p++) {
		const gfloat *positions;
		const gfloat *normals;
		const gfloat *uvs;
		const guint8 *colors;
		const guint32 *indices;
		Material *m;
		guint n_vertices;
		guint n_indices;
		gint material;
		guint t;

		positions = lrg_gltf_geometry_get_positions(geometry, p, &n_vertices);
		normals = lrg_gltf_geometry_get_normals(geometry, p);
		uvs = lrg_gltf_geometry_get_texcoords(geometry, p);
		colors = lrg_gltf_geometry_get_colors(geometry, p);   /* COLOR_0 (gaps G8) */
		indices = lrg_gltf_geometry_get_indices(geometry, p, &n_indices);
		material = lrg_gltf_geometry_get_primitive_material(geometry, p);
		m = material >= 0 ? &materials[material] : &none;
		if (!resolve_material(self, mesh, geometry, path, material, m, images, error)) {
			materials_free(materials, n_materials, &none);
			return NULL;
		}

		/* every triangle becomes a three-point face; glTF's
		 * counter-clockwise front faces stay front faces because the
		 * Daggerfall conversion is a rotation (lf-coords.h) */
		for (t = 0; t + 2 < n_indices; t += 3) {
			LfMeshPoint face[3];
			gfloat engine[3][3];
			gfloat flat_normal[3];
			gfloat e1[3];
			gfloat e2[3];
			guint corner[3];
			guint k;

			corner[0] = indices[t];
			corner[1] = placement.mirrored ? indices[t + 2] : indices[t + 1];
			corner[2] = placement.mirrored ? indices[t + 1] : indices[t + 2];
			for (k = 0; k < 3; k++)
				apply_placement(&placement, &positions[corner[k] * 3], engine[k]);

			/* the face normal, for files without NORMAL */
			for (k = 0; k < 3; k++) {
				e1[k] = engine[1][k] - engine[0][k];
				e2[k] = engine[2][k] - engine[0][k];
			}
			flat_normal[0] = e1[1] * e2[2] - e1[2] * e2[1];
			flat_normal[1] = e1[2] * e2[0] - e1[0] * e2[2];
			flat_normal[2] = e1[0] * e2[1] - e1[1] * e2[0];
			{
				gfloat length;

				length = sqrtf(flat_normal[0] * flat_normal[0] +
				               flat_normal[1] * flat_normal[1] +
				               flat_normal[2] * flat_normal[2]);
				if (length < 1e-12f)
					continue;   /* degenerate: nothing to draw or collide */
				flat_normal[0] /= length;
				flat_normal[1] /= length;
				flat_normal[2] /= length;
			}

			for (k = 0; k < 3; k++) {
				gfloat df[3];
				gfloat n[3];

				engine_to_df(engine[k], df);
				face[k].x = df[0];
				face[k].y = df[1];
				face[k].z = df[2];
				if (normals != NULL)
					apply_normal(&placement, &normals[corner[k] * 3], n);
				else
					memcpy(n, flat_normal, sizeof(n));
				/* normals rotate like positions, without the scale */
				face[k].nx = n[0];
				face[k].ny = -n[1];
				face[k].nz = -n[2];
				if (uvs != NULL) {
					gfloat tu;
					gfloat tv;

					/* KHR_texture_transform of the base colour texture */
					tu = m->uv[0] * uvs[corner[k] * 2] + m->uv[1] * uvs[corner[k] * 2 + 1] + m->uv[2];
					tv = m->uv[3] * uvs[corner[k] * 2] + m->uv[4] * uvs[corner[k] * 2 + 1] + m->uv[5];
					face[k].u = tu * (gfloat)m->width;
					face[k].v = tv * (gfloat)m->height;
				} else {
					face[k].u = 0.0f;
					face[k].v = 0.0f;
				}
			}
			if (colors != NULL) {
				guint8 rgba[12];

				for (k = 0; k < 3; k++)
					memcpy(&rgba[k * 4], &colors[corner[k] * 4], 4);
				lf_mesh_add_face_colored(mesh, m->submesh, face, rgba, 3);
			} else {
				lf_mesh_add_face(mesh, m->submesh, face, 3);
			}
		}
	}

	if (lf_mesh_get_triangle_count(mesh) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: every triangle of the model is degenerate", path);
		materials_free(materials, n_materials, &none);
		return NULL;
	}

	/* gaps G8: a model with skins, clips or morph targets also gets its rig;
	 * the mesh above is its rest pose (collision, the batch's fallback) */
	if (lrg_gltf_geometry_is_animated(geometry)) {
		LfMeshRig *rig;
		guint i;

		rig = lf_mesh_rig_new(geometry, n_materials);
		memcpy(rig->matrix, placement.matrix, sizeof(rig->matrix));
		memcpy(rig->offset, placement.offset, sizeof(rig->offset));
		memcpy(rig->normal, placement.normal, sizeof(rig->normal));
		rig->mirrored = placement.mirrored;
		for (i = 0; i <= n_materials; i++) {
			const Material *src;
			LfRigMaterial *dst;

			src = i < n_materials ? &materials[i] : &none;
			dst = &rig->materials[i];
			dst->resolved = src->resolved;
			dst->df = src->df;
			dst->archive = src->archive;
			dst->record = src->record;
			dst->key = g_strdup(src->key);
			if (src->image != NULL)
				dst->image = (GrlImage *)g_object_ref(src->image);
			memcpy(dst->color, src->color, sizeof(dst->color));
			if (dst->df)
				memset(dst->color, 0xff, sizeof(dst->color));
			dst->cutout = src->cutout;
		}
		lf_mesh_set_rig(mesh, rig);
	}
	materials_free(materials, n_materials, &none);
	lf_mesh_set_replacement(mesh, original, path, placement.collision);
	return g_steal_pointer(&mesh);
}

gchar *
lf_model_registry_find_file(
	LfModelRegistry *self,
	const gchar     *stem
){
	static const gchar *const extensions[] = { ".glb", ".gltf" };
	guint i;

	g_return_val_if_fail(LF_IS_MODEL_REGISTRY(self), NULL);
	g_return_val_if_fail(stem != NULL, NULL);

	for (i = 0; i < G_N_ELEMENTS(extensions); i++) {
		g_autofree gchar *relative = NULL;
		gchar *found;

		relative = g_strconcat(LF_MODEL_REGISTRY_DIRECTORY "/", stem, extensions[i], NULL);
		found = lf_vfs_find_override(lf_assets_get_vfs(self->assets), relative, NULL);
		if (found != NULL)
			return found;
	}
	return NULL;
}

LfMesh *
lf_model_registry_get_replacement(
	LfModelRegistry  *self,
	guint32           model_id,
	LfMesh           *original,
	GError          **error
){
	g_autofree gchar *found = NULL;
	g_autofree gchar *stem = NULL;
	const gchar *path;
	LfMesh *mesh;

	g_return_val_if_fail(LF_IS_MODEL_REGISTRY(self), NULL);

	path = (const gchar *)g_hash_table_lookup(self->id_paths,
	                                          GUINT_TO_POINTER((guint)model_id + 1u));
	if (path == NULL) {
		stem = g_strdup_printf("%u", model_id);
		found = lf_model_registry_find_file(self, stem);
		path = found;
	}
	if (path == NULL)
		return NULL;

	mesh = lf_model_registry_load_file(self, path, model_id, original, error);
	if (mesh != NULL)
		self->replaced++;
	return mesh;
}

LfMesh *
lf_model_registry_get_flat(
	LfModelRegistry  *self,
	guint             archive,
	guint             record,
	GError          **error
){
	g_autofree gchar *found = NULL;
	const gchar *path;
	gpointer stored;
	LfMesh *mesh;
	guint key;

	g_return_val_if_fail(LF_IS_MODEL_REGISTRY(self), NULL);

	key = flat_key(archive, record);
	if (g_hash_table_lookup_extended(self->flats, GUINT_TO_POINTER(key), NULL, &stored))
		return (LfMesh *)stored;

	path = (const gchar *)g_hash_table_lookup(self->flat_paths, GUINT_TO_POINTER(key));
	if (path == NULL) {
		g_autofree gchar *ours = g_strdup_printf("%u_%u", archive, record);
		g_autofree gchar *dfu = g_strdup_printf("%03u_%u-0", archive, record);

		found = lf_model_registry_find_file(self, ours);
		if (found == NULL)
			found = lf_model_registry_find_file(self, dfu);
		path = found;
	}

	mesh = NULL;
	if (path != NULL) {
		mesh = lf_model_registry_load_file(self, path, 0, NULL, error);
		if (mesh == NULL)
			return NULL;   /* not cached: the error is reported once per call */
		self->replaced++;
	}
	g_hash_table_insert(self->flats, GUINT_TO_POINTER(key), mesh);
	return mesh;
}

static gboolean
valid_name(
	const gchar  *name,
	GError      **error
){
	const gchar *p;

	if (name != NULL && name[0] != '\0' && name[0] != '.' && strlen(name) <= 128) {
		for (p = name; *p != '\0'; p++) {
			if (!g_ascii_isalnum(*p) && *p != '-' && *p != '_' && *p != '.')
				break;
		}
		if (*p == '\0' && strstr(name, "..") == NULL)
			return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "\"%s\" is not a model name (letters, digits, '-', '_' and '.')",
	            name != NULL ? name : "(null)");
	return FALSE;
}

LfMesh *
lf_model_registry_lookup(
	LfModelRegistry  *self,
	const gchar      *name,
	GError          **error
){
	g_autofree gchar *found = NULL;
	const gchar *path;
	LfMesh *mesh;

	g_return_val_if_fail(LF_IS_MODEL_REGISTRY(self), NULL);

	if (!valid_name(name, error))
		return NULL;
	mesh = (LfMesh *)g_hash_table_lookup(self->named, name);
	if (mesh != NULL)
		return mesh;

	path = (const gchar *)g_hash_table_lookup(self->named_paths, name);
	if (path == NULL) {
		found = lf_model_registry_find_file(self, name);
		path = found;
	}
	if (path == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no model named \"%s\" (" LF_MODEL_REGISTRY_DIRECTORY "/%s.glb or .gltf)",
		            name, name);
		return NULL;
	}

	mesh = lf_model_registry_load_file(self, path, 0, NULL, error);
	if (mesh == NULL)
		return NULL;
	self->replaced++;
	g_hash_table_insert(self->named, g_strdup(name), mesh);
	return mesh;
}

static gboolean
check_file(
	const gchar  *path,
	GError      **error
){
	if (path != NULL && g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "model file %s does not exist",
	            path != NULL ? path : "(null)");
	return FALSE;
}

gboolean
lf_model_registry_register(
	LfModelRegistry  *self,
	const gchar      *name,
	const gchar      *path,
	GError          **error
){
	g_return_val_if_fail(LF_IS_MODEL_REGISTRY(self), FALSE);

	if (!valid_name(name, error) || !check_file(path, error))
		return FALSE;
	g_hash_table_replace(self->named_paths, g_strdup(name), g_strdup(path));
	g_hash_table_remove(self->named, name);
	return TRUE;
}

gboolean
lf_model_registry_set_replacement(
	LfModelRegistry  *self,
	guint32           model_id,
	const gchar      *path,
	GError          **error
){
	gpointer key;

	g_return_val_if_fail(LF_IS_MODEL_REGISTRY(self), FALSE);

	key = GUINT_TO_POINTER((guint)model_id + 1u);
	if (path == NULL) {
		g_hash_table_remove(self->id_paths, key);
		return TRUE;
	}
	if (!check_file(path, error))
		return FALSE;
	g_hash_table_replace(self->id_paths, key, g_strdup(path));
	return TRUE;
}

gboolean
lf_model_registry_set_flat(
	LfModelRegistry  *self,
	guint             archive,
	guint             record,
	const gchar      *path,
	GError          **error
){
	gpointer key;

	g_return_val_if_fail(LF_IS_MODEL_REGISTRY(self), FALSE);

	key = GUINT_TO_POINTER(flat_key(archive, record));
	if (path != NULL && !check_file(path, error))
		return FALSE;
	if (path == NULL)
		g_hash_table_remove(self->flat_paths, key);
	else
		g_hash_table_replace(self->flat_paths, key, g_strdup(path));
	g_hash_table_remove(self->flats, key);
	return TRUE;
}

guint
lf_model_registry_get_replaced_count(LfModelRegistry *self)
{
	g_return_val_if_fail(LF_IS_MODEL_REGISTRY(self), 0);
	return self->replaced;
}

void
lf_model_registry_clear_cache(LfModelRegistry *self)
{
	g_return_if_fail(LF_IS_MODEL_REGISTRY(self));

	g_hash_table_remove_all(self->named);
	g_hash_table_remove_all(self->flats);
	lf_prefab_models_clear(self->prefabs);
	self->replaced = 0;
}

/* --- Daggerfall Unity prefabs (lf-prefab-models.c) --- */

LfMesh *
lf_model_registry_get_prefab(
	LfModelRegistry  *self,
	guint32           model_id,
	LfMesh           *original,
	GError          **error
){
	g_return_val_if_fail(LF_IS_MODEL_REGISTRY(self), NULL);
	return lf_prefab_models_get(self->prefabs, model_id, original, error);
}

void
lf_model_registry_set_climate(
	LfModelRegistry *self,
	gboolean         known,
	LfClimateBase    base,
	LfWorldSeason    season
){
	g_return_if_fail(LF_IS_MODEL_REGISTRY(self));
	lf_prefab_models_set_climate(self->prefabs, known, base, season);
}

void
lf_model_registry_set_location(
	LfModelRegistry *self,
	gboolean         known,
	gint             world_climate,
	gint             region,
	gboolean         winter
){
	g_return_if_fail(LF_IS_MODEL_REGISTRY(self));
	lf_prefab_models_set_location(self->prefabs, known, world_climate, region, winter);
}

guint
lf_model_registry_get_swapped_count(LfModelRegistry *self)
{
	g_return_val_if_fail(LF_IS_MODEL_REGISTRY(self), 0);
	return lf_prefab_models_get_swapped_count(self->prefabs);
}

gchar *
lf_model_registry_dup_climate_key(
	LfModelRegistry *self,
	guint32          model_id
){
	g_return_val_if_fail(LF_IS_MODEL_REGISTRY(self), NULL);
	return lf_prefab_models_dup_climate_key(self->prefabs, model_id);
}

LfMesh *
lf_model_registry_get_named_prefab(
	LfModelRegistry  *self,
	const gchar      *name,
	GError          **error
){
	g_return_val_if_fail(LF_IS_MODEL_REGISTRY(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	return lf_prefab_models_get_named(self->prefabs, name, error);
}

guint
lf_model_registry_get_prefab_count(LfModelRegistry *self)
{
	g_return_val_if_fail(LF_IS_MODEL_REGISTRY(self), 0);
	return lf_prefab_models_get_count(self->prefabs);
}

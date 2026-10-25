/*
 * lf-model-batch.c - Daggerfall models merged into a static GPU batch
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * UV normalization follows Daggerfall Unity's MeshReader (MIT): texel
 * coordinates are divided by the texture record's size.  DFU negates V
 * because Unity textures are stored bottom-up; raylib uploads images
 * top-down, so V is used as is.
 *
 * Lighting (M4, U4.6): between lf_lighting_begin_draw() and
 * lf_lighting_end_draw() every batch draws with the lighting shader
 * (lf_lighting_get_draw_shader()); outside, with raylib's default.  The
 * batch holds the shader only for the duration of one draw, so no GPU
 * object outlives the window through a batch.  See
 * docs/world/lighting.org.
 */

#include "librefall.h"
#include "formats/lf-mesh-private.h"
#include "world/lf-lighting-private.h"
#include "world/lf-frustum-private.h"
#include "world/lf-scene-private.h"

#include <libregnum.h>
#include <rlgl.h>
#include <string.h>

typedef struct {
	guint     archive;
	guint     record;
	GrlImage *image;     /* own texture of a replacement material, nullable */
	GrlImage *maps[LF_MESH_MAP_COUNT];  /* its normal, metallic-gloss, height and emission maps (G8) */
	gboolean  emits;     /* its own emission colour (glTF emissiveFactor, G8) */
	gfloat    emission[3];
	gchar    *material;  /* its key */
	gboolean  cutout;
	gboolean  window;    /* M14 (U14.3): window glass with its mask set */
	gboolean  burnt;     /* gaps (G10): a tinted (burnt) building's copy: its glass does not glow */
	GrlTexture *shown;          /* not owned: last albedo bound */
	GrlTexture *shown_normal;   /* not owned */
	GrlTexture *shown_metallic; /* not owned */
	GrlTexture *shown_height;   /* not owned */
	gboolean   albedo_warned;
} MaterialKey;

struct _LfModelBatch {
	GObject         parent_instance;

	LfAssets       *assets;
	LrgStaticBatch *batch;
	GHashTable     *materials;   /* guint key (archive << 8 | record) -> material id + 1 */
	GHashTable     *image_materials; /* material key -> material id + 1 */
	GArray         *keys;        /* MaterialKey, indexed by material id */
	guint           triangles;
	gboolean        climate_apply;
	LfClimateBase   climate_base;
	LfClimateSeason climate_season;
	gboolean        dungeon;
	gint            dungeon_table[LF_DUNGEON_TEXTURE_TABLE_LENGTH];
	gint            dungeon_climate_offset;
	gboolean        tinted;      /* gaps (G10): lf_model_batch_set_tint() */
	guint8          tint[3];
	gboolean        textures_settled;
	guint           texture_generation;
};

G_DEFINE_FINAL_TYPE(LfModelBatch, lf_model_batch, G_TYPE_OBJECT)

static void
material_key_clear(gpointer data)
{
	MaterialKey *mk;

	mk = (MaterialKey *)data;
	g_clear_object(&mk->image);
	{
		guint k;

		for (k = 0; k < LF_MESH_MAP_COUNT; k++)
			g_clear_object(&mk->maps[k]);
	}
	g_clear_pointer(&mk->material, g_free);
}

static void
lf_model_batch_dispose(GObject *object)
{
	LfModelBatch *self;

	self = LF_MODEL_BATCH(object);
	g_clear_object(&self->batch);
	g_clear_object(&self->assets);

	G_OBJECT_CLASS(lf_model_batch_parent_class)->dispose(object);
}

static void
lf_model_batch_finalize(GObject *object)
{
	LfModelBatch *self;

	self = LF_MODEL_BATCH(object);
	g_hash_table_unref(self->materials);
	g_hash_table_unref(self->image_materials);
	g_array_unref(self->keys);

	G_OBJECT_CLASS(lf_model_batch_parent_class)->finalize(object);
}

static void
lf_model_batch_class_init(LfModelBatchClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_model_batch_dispose;
	object_class->finalize = lf_model_batch_finalize;
}

static void
lf_model_batch_init(LfModelBatch *self)
{
	self->batch = lrg_static_batch_new();
	self->materials = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->keys = g_array_new(FALSE, TRUE, sizeof(MaterialKey));
	g_array_set_clear_func(self->keys, material_key_clear);
	self->image_materials = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->triangles = 0;
	self->climate_apply = FALSE;
	self->climate_base = LF_CLIMATE_BASE_TEMPERATE;
	self->climate_season = LF_CLIMATE_SEASON_SUMMER;
}

LfModelBatch *
lf_model_batch_new(LfAssets *assets)
{
	LfModelBatch *self;

	g_return_val_if_fail(LF_IS_ASSETS(assets), NULL);

	self = (LfModelBatch *)g_object_new(LF_TYPE_MODEL_BATCH, NULL);
	self->assets = (LfAssets *)g_object_ref(assets);
	return self;
}

void
lf_model_batch_set_climate(
	LfModelBatch    *self,
	gboolean         apply,
	LfClimateBase    base,
	LfClimateSeason  season
){
	g_return_if_fail(LF_IS_MODEL_BATCH(self));

	self->climate_apply = apply;
	self->climate_base = base;
	self->climate_season = season;
}

void
lf_model_batch_set_tint(
	LfModelBatch *self,
	const guint8 *rgb
){
	g_return_if_fail(LF_IS_MODEL_BATCH(self));

	self->tinted = rgb != NULL && (rgb[0] != 255 || rgb[1] != 255 || rgb[2] != 255);
	if (self->tinted)
		memcpy(self->tint, rgb, sizeof(self->tint));
}

void
lf_model_batch_set_dungeon_textures(
	LfModelBatch *self,
	const gint   *table,
	gint          climate_offset
){
	g_return_if_fail(LF_IS_MODEL_BATCH(self));

	self->dungeon = table != NULL;
	if (table != NULL)
		memcpy(self->dungeon_table, table, sizeof(self->dungeon_table));
	self->dungeon_climate_offset = climate_offset;
}

void
lf_model_batch_copy_texture_settings(
	LfModelBatch *self,
	LfModelBatch *source
){
	g_return_if_fail(LF_IS_MODEL_BATCH(self));
	g_return_if_fail(LF_IS_MODEL_BATCH(source));

	self->climate_apply = source->climate_apply;
	self->climate_base = source->climate_base;
	self->climate_season = source->climate_season;
	self->dungeon = source->dungeon;
	memcpy(self->dungeon_table, source->dungeon_table, sizeof(self->dungeon_table));
	self->dungeon_climate_offset = source->dungeon_climate_offset;
}

/* DFU DungeonTextureTables.ApplyTextureTable */
static guint
dungeon_archive(
	LfModelBatch *self,
	guint         archive
){
	switch (archive) {
	case 74:
		return archive + (guint)self->dungeon_climate_offset;
	case 119:
		return (guint)self->dungeon_table[0];
	case 120:
		return (guint)self->dungeon_table[1];
	case 122:
		return (guint)self->dungeon_table[2];
	case 123:
		return (guint)self->dungeon_table[3];
	case 124:
		return (guint)self->dungeon_table[4];
	case 168:
		return (guint)self->dungeon_table[5];
	default:
		return archive;
	}
}

/* the archive actually drawn for a referenced texture */
static guint
drawn_archive(
	LfModelBatch *self,
	guint         archive,
	guint         record
){
	if (self->dungeon)
		return dungeon_archive(self, archive);
	if (!self->climate_apply)
		return archive;
	return (guint)lf_climate_apply((gint)archive, (gint)record,
	                               self->climate_base, self->climate_season);
}

/* stable material id for a texture, assigned in order of first use */
static guint
material_for(
	LfModelBatch *self,
	guint         archive,
	guint         record,
	gboolean      burnt
){
	guint key;
	gpointer stored;
	MaterialKey mk;

	/* gaps (G10): a burnt building's textures are materials of their own
	 * (the top bit), so its window glass is not drawn again by the glowing
	 * glass pass, which knows nothing of the tint */
	key = (archive << 8) | (record & 0xff) | (burnt ? 0x80000000u : 0u);
	stored = g_hash_table_lookup(self->materials, GUINT_TO_POINTER(key));
	if (stored != NULL)
		return GPOINTER_TO_UINT(stored) - 1;

	memset(&mk, 0, sizeof(mk));
	mk.archive = archive;
	mk.record = record;
	mk.burnt = burnt;
	g_array_append_val(self->keys, mk);
	g_hash_table_insert(self->materials, GUINT_TO_POINTER(key),
	                    GUINT_TO_POINTER(self->keys->len));
	return self->keys->len - 1;
}

/* the material of a replacement submesh that brings its own image */
static guint
image_material_for(
	LfModelBatch *self,
	const gchar  *material,
	GrlImage     *image,
	gboolean      cutout,
	LfMesh       *mesh,
	guint         submesh
){
	gpointer stored;
	MaterialKey mk;
	guint k;

	stored = g_hash_table_lookup(self->image_materials, material);
	if (stored != NULL)
		return GPOINTER_TO_UINT(stored) - 1;

	memset(&mk, 0, sizeof(mk));
	mk.archive = LF_MESH_NO_TEXTURE;
	mk.record = LF_MESH_NO_TEXTURE;
	mk.image = (GrlImage *)g_object_ref(image);
	for (k = 0; k < LF_MESH_MAP_COUNT; k++) {
		GrlImage *map;

		map = lf_mesh_get_submesh_map(mesh, submesh, k);
		if (map != NULL)
			mk.maps[k] = (GrlImage *)g_object_ref(map);
	}
	mk.emits = lf_mesh_get_submesh_emission(mesh, submesh, mk.emission);
	mk.material = g_strdup(material);
	mk.cutout = cutout;
	g_array_append_val(self->keys, mk);
	g_hash_table_insert(self->image_materials, g_strdup(material),
	                    GUINT_TO_POINTER(self->keys->len));
	return self->keys->len - 1;
}

gboolean
lf_model_batch_add_mesh(
	LfModelBatch     *self,
	LfMesh           *mesh,
	const GrlMatrix  *transform,
	guint             layer,
	GError          **error
){
	guint s;

	g_return_val_if_fail(LF_IS_MODEL_BATCH(self), FALSE);
	g_return_val_if_fail(mesh != NULL, FALSE);

	/* resolve every texture size first so a failure adds nothing */
	for (s = 0; s < lf_mesh_get_submesh_count(mesh); s++) {
		guint archive;
		guint record;
		guint w;
		guint h;

		if (lf_mesh_get_submesh_image(mesh, s, NULL, NULL) != NULL)
			continue;   /* normalized UVs, its own texture */
		lf_mesh_get_submesh_texture(mesh, s, &archive, &record);
		if (!lf_assets_get_texture_size(self->assets, archive, record, &w, &h, error))
			return FALSE;
	}

	for (s = 0; s < lf_mesh_get_submesh_count(mesh); s++) {
		const LfMeshPoint *pts;
		g_autofree guint32 *indices = NULL;
		g_autofree gfloat *positions = NULL;
		g_autofree gfloat *normals = NULL;
		g_autofree gfloat *texcoords = NULL;
		g_autofree guint8 *colors = NULL;
		const guint8 *point_colors;
		GrlImage *image;
		const gchar *material_key;
		gboolean cutout;
		guint8 rgba[4];
		guint material;
		guint archive;
		guint record;
		guint w;
		guint h;
		guint n_points;
		guint n_indices;
		guint i;

		lf_mesh_get_submesh_texture(mesh, s, &archive, &record);
		image = lf_mesh_get_submesh_image(mesh, s, &material_key, &cutout);
		if (image != NULL) {
			/* a replacement's own texture: UVs are already 0 .. 1 */
			w = 1;
			h = 1;
			material = image_material_for(self, material_key, image, cutout, mesh, s);
		} else {
			lf_assets_get_texture_size(self->assets, archive, record, &w, &h, NULL);
			/* pack-behaviours: a mod's material swap names its variant itself */
			material = material_for(self, lf_mesh_get_submesh_fixed(mesh, s) ? archive :
			                        drawn_archive(self, archive, record), record, self->tinted);
		}
		pts = lf_mesh_get_submesh_points(mesh, s, &n_points);
		indices = lf_mesh_triangulate_submesh(mesh, s, &n_indices);
		if (n_points == 0 || n_indices == 0)
			continue;

		positions = g_new(gfloat, (gsize)n_points * 3);
		normals = g_new(gfloat, (gsize)n_points * 3);
		texcoords = g_new(gfloat, (gsize)n_points * 2);
		for (i = 0; i < n_points; i++) {
			gfloat df_pos[3];
			gfloat df_nrm[3];

			df_pos[0] = pts[i].x;
			df_pos[1] = pts[i].y;
			df_pos[2] = pts[i].z;
			df_nrm[0] = pts[i].nx;
			df_nrm[1] = pts[i].ny;
			df_nrm[2] = pts[i].nz;
			lf_coords_df_to_engine(df_pos, &positions[i * 3]);
			lf_coords_df_normal_to_engine(df_nrm, &normals[i * 3]);
			texcoords[i * 2 + 0] = pts[i].u / (gfloat)w;
			texcoords[i * 2 + 1] = pts[i].v / (gfloat)h;
		}

		/* a replacement material's base colour, as vertex colours (the
		 * batch keys chunks by texture alone), times the points' own
		 * colours (glTF COLOR_0, gaps G8) */
		lf_mesh_get_submesh_color(mesh, s, rgba);
		/* gaps (G10): the batch's tint (a burnt building) multiplies in */
		if (self->tinted) {
			rgba[0] = (guint8)((guint)rgba[0] * self->tint[0] / 255u);
			rgba[1] = (guint8)((guint)rgba[1] * self->tint[1] / 255u);
			rgba[2] = (guint8)((guint)rgba[2] * self->tint[2] / 255u);
		}
		point_colors = lf_mesh_get_submesh_colors(mesh, s);
		if (point_colors != NULL || rgba[0] != 255 || rgba[1] != 255 || rgba[2] != 255 ||
		    rgba[3] != 255) {
			colors = g_new(guint8, (gsize)n_points * 4);
			for (i = 0; i < n_points; i++) {
				guint c;

				for (c = 0; c < 4; c++)
					colors[i * 4 + c] = point_colors == NULL ? rgba[c] :
					                    (guint8)(((guint)point_colors[i * 4 + c] * rgba[c] + 127u) / 255u);
			}
		}

		if (!lrg_static_batch_add_mesh(self->batch, positions, normals, texcoords, colors,
		                               n_points, indices, n_indices, transform,
		                               material, layer, error))
			return FALSE;
		self->triangles += n_indices / 3;
	}

	return TRUE;
}

gboolean
lf_model_batch_add_model(
	LfModelBatch     *self,
	guint32           model_id,
	const GrlMatrix  *transform,
	guint             layer,
	GError          **error
){
	LfMesh *mesh;

	g_return_val_if_fail(LF_IS_MODEL_BATCH(self), FALSE);

	mesh = lf_assets_get_mesh(self->assets, model_id, error);
	if (mesh == NULL)
		return FALSE;
	return lf_model_batch_add_mesh(self, mesh, transform, layer, error);
}

guint
lf_model_batch_get_material_count(LfModelBatch *self)
{
	g_return_val_if_fail(LF_IS_MODEL_BATCH(self), 0);
	return self->keys->len;
}

gboolean
lf_model_batch_get_material_texture(
	LfModelBatch *self,
	guint         material,
	guint        *archive,
	guint        *record
){
	const MaterialKey *key;

	g_return_val_if_fail(LF_IS_MODEL_BATCH(self), FALSE);

	if (material >= self->keys->len)
		return FALSE;

	key = &g_array_index(self->keys, MaterialKey, material);
	if (archive != NULL)
		*archive = key->archive;
	if (record != NULL)
		*record = key->record;
	return TRUE;
}

const gchar *
lf_model_batch_get_material_key(
	LfModelBatch *self,
	guint         material
){
	g_return_val_if_fail(LF_IS_MODEL_BATCH(self), NULL);

	if (material >= self->keys->len)
		return NULL;
	return g_array_index(self->keys, MaterialKey, material).material;
}

guint
lf_model_batch_get_triangle_count(LfModelBatch *self)
{
	g_return_val_if_fail(LF_IS_MODEL_BATCH(self), 0);
	return self->triangles;
}

gpointer
lf_model_batch_get_static_batch(LfModelBatch *self)
{
	g_return_val_if_fail(LF_IS_MODEL_BATCH(self), NULL);
	return self->batch;
}

gboolean
lf_model_batch_upload(
	LfModelBatch  *self,
	GError       **error
){
	guint m;

	g_return_val_if_fail(LF_IS_MODEL_BATCH(self), FALSE);

	for (m = 0; m < self->keys->len; m++) {
		MaterialKey *mk;
		GrlTexture *texture;
		g_autoptr(GError) tex_error = NULL;
		guint k;

		mk = &g_array_index(self->keys, MaterialKey, m);
		if (mk->image != NULL) {
			texture = lf_assets_get_image_texture(self->assets, mk->material, mk->image,
			                                      mk->cutout, &tex_error);
			if (texture == NULL)
				g_warning("model batch: %s: %s", mk->material, tex_error->message);
			else
				lrg_static_batch_set_material_texture(self->batch, m, texture);

			/* gaps G8: the material's normal, metallic-gloss and height maps are
			 * the lit shader's slots (bilinear: they are not pixel art) */
			for (k = 0; k < LF_MESH_MAP_COUNT; k++) {
				g_autofree gchar *map_key = NULL;
				g_autoptr(GError) map_error = NULL;
				GrlTexture *map;

				if (mk->maps[k] == NULL)
					continue;
				map_key = g_strdup_printf("%s#map%u", mk->material, k);
				map = lf_assets_get_image_texture(self->assets, map_key, mk->maps[k], FALSE,
				                                  &map_error);
				if (map == NULL) {
					g_warning("model batch: %s: %s", map_key, map_error->message);
					continue;
				}
				grl_texture_set_filter(map, GRL_TEXTURE_FILTER_BILINEAR);
				if (k == LF_MESH_MAP_NORMAL)
					lrg_static_batch_set_material_normal(self->batch, m, map);
				else if (k == LF_MESH_MAP_METALLIC)
					lrg_static_batch_set_material_metallic(self->batch, m, map);
				else if (k == LF_MESH_MAP_EMISSION)
					lrg_static_batch_set_material_emission(self->batch, m, map);
				else
					lrg_static_batch_set_material_height(self->batch, m, map);
			}
			/* glTF emission glows in its own colour (the map, or the
			 * whole material without one, times emissiveFactor) */
			if (mk->emits) {
				GrlColor colour;
				gfloat peak;

				/* the colour's bytes carry the hue, the strength its peak */
				peak = MAX(mk->emission[0], MAX(mk->emission[1], mk->emission[2]));
				colour.r = (guint8)CLAMP(mk->emission[0] / peak * 255.0f + 0.5f, 0.0f, 255.0f);
				colour.g = (guint8)CLAMP(mk->emission[1] / peak * 255.0f + 0.5f, 0.0f, 255.0f);
				colour.b = (guint8)CLAMP(mk->emission[2] / peak * 255.0f + 0.5f, 0.0f, 255.0f);
				colour.a = 255;
				lrg_static_batch_set_material_emission_color(self->batch, m, &colour, peak);
			}
			continue;
		}
		texture = lf_assets_get_texture(self->assets, mk->archive, mk->record, 0,
		                                FALSE, &tex_error);
		if (texture == NULL) {
			/* still streaming: classic art arrives later, this is not a failure */
			if (!lf_assets_texture_is_pending(self->assets, mk->archive, mk->record, 0, FALSE))
				g_warning("model batch: TEXTURE.%03u record %u: %s",
				          mk->archive, mk->record,
				          tex_error != NULL ? tex_error->message : "no texture");
			continue;
		}
		mk->shown = texture;
		lrg_static_batch_set_material_texture(self->batch, m, texture);

		/* a pack's normal, height and metallic-gloss maps (U9.1) are the
		 * lit shader's material slots */
		{
			GrlTexture *map;

			map = lf_assets_get_material_map(self->assets, mk->archive, mk->record, 0,
			                                 LF_DFU_TEXTURE_MAP_NORMAL);
			if (map != NULL)
				lrg_static_batch_set_material_normal(self->batch, m, map);
			map = lf_assets_get_material_map(self->assets, mk->archive, mk->record, 0,
			                                 LF_DFU_TEXTURE_MAP_METALLIC_GLOSS);
			if (map != NULL)
				lrg_static_batch_set_material_metallic(self->batch, m, map);
			map = lf_assets_get_material_map(self->assets, mk->archive, mk->record, 0,
			                                 LF_DFU_TEXTURE_MAP_HEIGHT);
			if (map != NULL)
				lrg_static_batch_set_material_height(self->batch, m, map);
		}

		/* window glass glows (MaterialReader window emission); the
		 * lighting sets the colour by day, night and space */
		if (!mk->burnt && lf_assets_is_exterior_window(mk->archive, mk->record)) {
			GrlTexture *emission;
			g_autoptr(GError) emission_error = NULL;

			emission = lf_assets_get_window_emission(self->assets, mk->archive, mk->record,
			                                         0, &emission_error);
			if (emission != NULL) {
				lrg_static_batch_set_material_emission(self->batch, m, emission);
				mk->window = TRUE;
			} else if (emission_error != NULL)
				g_warning("model batch: window mask TEXTURE.%03u record %u: %s",
				          mk->archive, mk->record, emission_error->message);
		}
	}

	return lrg_static_batch_upload(self->batch, error);
}

/*
 * lf_model_batch_refresh_textures:
 * The static batch copies Texture2D when a material is set, so a
 * replacement that arrives after the upload has to be set again.  A
 * prefab image is already final and is left alone.  Once nothing is
 * pending the walk stops until a texture reload bumps the generation.
 */
void
lf_model_batch_refresh_textures(LfModelBatch *self)
{
	guint generation;
	guint m;
	gboolean pending_any;

	g_return_if_fail(LF_IS_MODEL_BATCH(self));

	if (self->batch == NULL ||
	    !lrg_static_batch_is_uploaded((LrgStaticBatch *)self->batch))
		return;

	generation = lf_assets_get_generation(self->assets);
	if (generation != self->texture_generation) {
		self->texture_generation = generation;
		self->textures_settled = FALSE;
		for (m = 0; m < self->keys->len; m++) {
			MaterialKey *mk;

			mk = &g_array_index(self->keys, MaterialKey, m);
			mk->shown = NULL;
			mk->shown_normal = NULL;
			mk->shown_metallic = NULL;
			mk->shown_height = NULL;
		}
	}
	if (self->textures_settled)
		return;

	pending_any = FALSE;
	for (m = 0; m < self->keys->len; m++) {
		MaterialKey *mk;
		GrlTexture *texture;
		g_autoptr(GError) tex_error = NULL;
		gboolean pending;

		mk = &g_array_index(self->keys, MaterialKey, m);
		if (mk->image != NULL)
			continue;

		texture = lf_assets_get_texture(self->assets, mk->archive, mk->record, 0,
		                                FALSE, &tex_error);
		pending = lf_assets_texture_is_pending(self->assets, mk->archive, mk->record, 0, FALSE);
		if (pending)
			pending_any = TRUE;
		if (texture == NULL) {
			if (!pending && !mk->albedo_warned) {
				g_warning("model batch: TEXTURE.%03u record %u: %s",
				          mk->archive, mk->record,
				          tex_error != NULL ? tex_error->message : "no texture");
				mk->albedo_warned = TRUE;
			}
		} else if (texture != mk->shown) {
			lrg_static_batch_set_material_texture(self->batch, m, texture);
			mk->shown = texture;
		}

		texture = lf_assets_get_material_map(self->assets, mk->archive, mk->record, 0,
		                                     LF_DFU_TEXTURE_MAP_NORMAL);
		if (lf_assets_material_map_is_pending(self->assets, mk->archive, mk->record, 0,
		                                      LF_DFU_TEXTURE_MAP_NORMAL))
			pending_any = TRUE;
		else if (texture != NULL && texture != mk->shown_normal) {
			lrg_static_batch_set_material_normal(self->batch, m, texture);
			mk->shown_normal = texture;
		}

		texture = lf_assets_get_material_map(self->assets, mk->archive, mk->record, 0,
		                                     LF_DFU_TEXTURE_MAP_METALLIC_GLOSS);
		if (lf_assets_material_map_is_pending(self->assets, mk->archive, mk->record, 0,
		                                      LF_DFU_TEXTURE_MAP_METALLIC_GLOSS))
			pending_any = TRUE;
		else if (texture != NULL && texture != mk->shown_metallic) {
			lrg_static_batch_set_material_metallic(self->batch, m, texture);
			mk->shown_metallic = texture;
		}

		texture = lf_assets_get_material_map(self->assets, mk->archive, mk->record, 0,
		                                     LF_DFU_TEXTURE_MAP_HEIGHT);
		if (lf_assets_material_map_is_pending(self->assets, mk->archive, mk->record, 0,
		                                      LF_DFU_TEXTURE_MAP_HEIGHT))
			pending_any = TRUE;
		else if (texture != NULL && texture != mk->shown_height) {
			lrg_static_batch_set_material_height(self->batch, m, texture);
			mk->shown_height = texture;
		}
	}

	if (!pending_any)
		self->textures_settled = TRUE;
}

/* raylib's Matrix by element number (OpenGL column-major) */
static void
matrix_floats(
	Matrix  m,
	gfloat *out
){
	out[0] = m.m0;   out[1] = m.m1;   out[2] = m.m2;   out[3] = m.m3;
	out[4] = m.m4;   out[5] = m.m5;   out[6] = m.m6;   out[7] = m.m7;
	out[8] = m.m8;   out[9] = m.m9;   out[10] = m.m10; out[11] = m.m11;
	out[12] = m.m12; out[13] = m.m13; out[14] = m.m14; out[15] = m.m15;
}

/*
 * draw_casters:
 * M14 (U14.1): in a shadow pass only the chunks inside the pass's
 * frustum (a cube face reaches the light's radius, a cascade its box)
 * are drawn: the frustum of rlgl's projection x view x the current
 * transform (props and objects push one), against each chunk's
 * batch-space bounds.  A cube face of a torch sees a few chunks of a
 * whole dungeon.
 */
static void
draw_casters(LfModelBatch *self)
{
	LrgStaticBatch *batch;
	LfFrustum frustum;
	gfloat view[16];
	gfloat model[16];
	gfloat proj[16];
	gfloat view_model[16];
	guint count;
	guint i;
	guint c;
	guint r;
	guint k;

	batch = self->batch;
	matrix_floats(rlGetMatrixModelview(), view);
	matrix_floats(rlGetMatrixTransform(), model);
	matrix_floats(rlGetMatrixProjection(), proj);
	for (c = 0; c < 4; c++) {
		for (r = 0; r < 4; r++) {
			gfloat sum;

			sum = 0.0f;
			for (k = 0; k < 4; k++)
				sum += view[k * 4 + r] * model[c * 4 + k];
			view_model[c * 4 + r] = sum;
		}
	}
	lf_frustum_init(&frustum, view_model, proj);
	count = lrg_static_batch_get_chunk_count(batch);
	for (i = 0; i < count; i++) {
		gfloat min[3];
		gfloat max[3];

		if (!lrg_static_batch_get_chunk_bounds(batch, i, &min[0], &min[1], &min[2],
		                                       &max[0], &max[1], &max[2]) ||
		    !lf_frustum_test_box(&frustum, min, max))
			continue;
		lrg_static_batch_draw_chunk(batch, i);
	}
}

gboolean
lf_model_batch_has_windows(LfModelBatch *self)
{
	guint m;

	g_return_val_if_fail(LF_IS_MODEL_BATCH(self), FALSE);
	for (m = 0; m < self->keys->len; m++)
		if (g_array_index(self->keys, MaterialKey, m).window)
			return TRUE;
	return FALSE;
}

/*
 * lf_model_batch_draw_windows:
 * M14 (U14.3): the chunks whose material is window glass (its mask
 * set at upload), again, with @shader (the world look's glass pass).
 */
void
lf_model_batch_draw_windows(
	LfModelBatch *self,
	GrlShader    *shader
){
	guint n;
	guint c;

	g_return_if_fail(LF_IS_MODEL_BATCH(self));
	g_return_if_fail(GRL_IS_SHADER(shader));

	if (!lrg_static_batch_is_uploaded(self->batch))
		return;
	n = lrg_static_batch_get_chunk_count(self->batch);
	lrg_static_batch_set_shader(self->batch, shader);
	for (c = 0; c < n; c++) {
		guint m;

		m = lrg_static_batch_get_chunk_material(self->batch, c);
		if (m < self->keys->len && g_array_index(self->keys, MaterialKey, m).window)
			lrg_static_batch_draw_chunk(self->batch, c);
	}
	lrg_static_batch_set_shader(self->batch, NULL);
}

void
lf_model_batch_draw(
	LfModelBatch *self,
	guint32       layer_mask
){
	GrlShader *shader;

	g_return_if_fail(LF_IS_MODEL_BATCH(self));

	/* lit while a lighting is drawing; the reference is dropped again
	 * right after so the batch never keeps the shader alive */
	shader = lf_lighting_get_draw_shader();
	if (shader != NULL)
		lrg_static_batch_set_shader(self->batch, shader);
	if (lf_lighting_is_shadow_pass() && layer_mask == LRG_STATIC_BATCH_ALL_LAYERS)
		draw_casters(self);
	else
		lrg_static_batch_draw(self->batch, layer_mask);
	if (shader != NULL)
		lrg_static_batch_set_shader(self->batch, NULL);
}

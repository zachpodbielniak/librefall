/*
 * lf-assets.c - cached access to Daggerfall assets with mod overrides
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"
#include "assets/lf-model-registry-private.h"
#include "assets/lf-compressed-upload-private.h"
#include "formats/lf-unity-private.h"

#include <libregnum.h>
#include <raylib.h>

/* the palette index of window glass (BaseImageFile.GetWindowColors32) */
#define WINDOW_INDEX (0xFF)

/* TextureReader.SetSpectral(): eyes, the grey ramp and the shroud alpha */
#define SPECTRAL_EYES_RESERVED (14)
#define SPECTRAL_EYES_PATCHED  (247)
#define SPECTRAL_GRAY_START    (96)
#define SPECTRAL_ALPHA         (180)

/* window emission masks share the texture cache under this key bit */
#define EMISSION_KEY_BIT ((guint64)1 << 63)

#define TEXTURE_KEY(archive, record, frame, cutout) \
	((guint64)(archive) << 40 | (guint64)(record) << 24 | \
	 (guint64)(frame) << 1 | (guint64)((cutout) ? 1 : 0))

/* texture_value_free: the texture cache's value destroy; material maps cache a
 * miss as NULL */
static void
texture_value_free(gpointer data)
{
	if (data != NULL)
		g_object_unref(data);
}

struct _LfAssets {
	GObject       parent_instance;

	LfVfs        *vfs;
	LfHookBus    *hooks;          /* nullable */
	LfPalette    *palette;        /* lazily loaded */
	LfArch3dFile *arch3d;         /* lazily loaded */
	GHashTable   *texture_files;  /* GUINT_TO_POINTER(archive) -> LfTextureFile* */
	GHashTable   *meshes;         /* GUINT_TO_POINTER(model id) -> LfMesh* */
	GHashTable   *climate_meshes; /* climate key -> LfMesh*, models whose prefab depends
	                               * on the climate (lf_model_registry_dup_climate_key()) */
	GHashTable   *textures;       /* guint64* key -> GrlTexture* */
	GHashTable   *billboard_scales; /* archive << 16 | record -> gfloat[2] */
	GHashTable   *archive_kinds;  /* archive -> ARCHIVE_CLASSIC / ARCHIVE_CUSTOM */
	GHashTable   *custom_records; /* guint64* archive << 32 | record -> CustomRecord* */
	GHashTable   *replaced_frames; /* guint64* archive << 32 | record -> frames + 1 of a
	                                * classic record's replacement set (1: none) */
	GHashTable   *custom_counts;  /* archive -> records + 1 of a custom archive */
	GHashTable   *missing_models; /* model ids reported missing (skipped) */
	GHashTable   *broken;         /* replacement paths reported unreadable */
	gint          sampling;       /* LrgTextureSampling of opaque textures */
	LfModelRegistry *models;      /* replacement and added models (U9.3) */
	GHashTable   *image_textures; /* material key -> GrlTexture* (U9.3) */
	GPtrArray    *retired;        /* G7: textures replaced by a reload at another size,
	                               * kept alive for what still draws them */
	guint         generation;     /* G7: lf_assets_reload_textures() runs */

	/* compressed replacements uploaded across frames (lf_assets_texture_stream_tick) */
	GHashTable   *stream_jobs;    /* guint64* key -> StreamJob* */
	GThreadPool  *stream_pool;    /* exclusive, created on the first queued decode */
	guint         stream_starts;  /* disk reads left in this tick; 0 until the tick */
	gsize         stream_uploaded;
	gboolean      stream_uploaded_any;
	gboolean      stream_failed;  /* the pool could not be created */
	gboolean      stream_warned;
};

/* whether TEXTURE.nnn exists (custom archives only have pack images) */
#define ARCHIVE_CLASSIC (1)
#define ARCHIVE_CUSTOM  (2)

/* frames probed for a custom record (DFU imports until one is missing) */
#define CUSTOM_MAX_FRAMES (64)

/* records probed for a custom mobile archive (a bound, not a DFU limit) */
#define CUSTOM_MAX_RECORDS (1024)

/*
 * CustomRecord:
 * A record of a custom archive as the packs provide it: the size of its
 * first frame's image and the number of consecutive frames
 * (`<archive>_<record>-<frame>.png`), or found FALSE when no pack has
 * frame 0 (reported once).
 */
typedef struct {
	gboolean found;
	guint    width;
	guint    height;
	guint    frames;
} CustomRecord;

/* the texture filter names (LrgTextureSampling nicks) */
static const struct {
	const gchar *name;
	gint         sampling;
} filter_names[] = {
	{ "point", LRG_TEXTURE_SAMPLING_POINT },
	{ "point-mipmapped", LRG_TEXTURE_SAMPLING_POINT_MIPMAPPED },
	{ "bilinear", LRG_TEXTURE_SAMPLING_BILINEAR },
	{ "trilinear", LRG_TEXTURE_SAMPLING_TRILINEAR }
};

G_DEFINE_FINAL_TYPE(LfAssets, lf_assets, G_TYPE_OBJECT)

static void texture_sampling(LfAssets *self, GrlTexture *texture, gboolean cutout);
static const CustomRecord *custom_record(LfAssets *self, guint archive, guint record);
static void stream_job_free(gpointer data);
static void stream_shutdown(LfAssets *self);

static void
lf_assets_dispose(GObject *object)
{
	LfAssets *self;

	self = LF_ASSETS(object);
	stream_shutdown(self);
	g_clear_object(&self->vfs);
	g_clear_object(&self->hooks);
	g_clear_object(&self->arch3d);
	g_clear_pointer(&self->palette, lf_palette_unref);
	if (self->texture_files != NULL)
		g_hash_table_remove_all(self->texture_files);
	if (self->meshes != NULL)
		g_hash_table_remove_all(self->meshes);
	if (self->climate_meshes != NULL)
		g_hash_table_remove_all(self->climate_meshes);
	if (self->textures != NULL)
		g_hash_table_remove_all(self->textures);
	if (self->image_textures != NULL)
		g_hash_table_remove_all(self->image_textures);
	if (self->retired != NULL)
		g_ptr_array_set_size(self->retired, 0);
	g_clear_object(&self->models);

	G_OBJECT_CLASS(lf_assets_parent_class)->dispose(object);
}

static void
lf_assets_finalize(GObject *object)
{
	LfAssets *self;

	self = LF_ASSETS(object);
	g_hash_table_unref(self->texture_files);
	g_hash_table_unref(self->meshes);
	g_hash_table_unref(self->climate_meshes);
	g_hash_table_unref(self->textures);
	g_hash_table_unref(self->billboard_scales);
	g_hash_table_unref(self->archive_kinds);
	g_hash_table_unref(self->custom_records);
	g_hash_table_unref(self->replaced_frames);
	g_hash_table_unref(self->custom_counts);
	g_hash_table_unref(self->missing_models);
	g_hash_table_unref(self->broken);
	g_hash_table_unref(self->image_textures);
	g_hash_table_unref(self->stream_jobs);
	g_ptr_array_unref(self->retired);

	G_OBJECT_CLASS(lf_assets_parent_class)->finalize(object);
}

static void
lf_assets_class_init(LfAssetsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_assets_dispose;
	object_class->finalize = lf_assets_finalize;
}

static void
lf_assets_init(LfAssets *self)
{
	self->texture_files = g_hash_table_new_full(g_direct_hash, g_direct_equal,
	                                            NULL, g_object_unref);
	self->meshes = g_hash_table_new_full(g_direct_hash, g_direct_equal,
	                                     NULL, (GDestroyNotify)lf_mesh_unref);
	self->climate_meshes = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                             (GDestroyNotify)lf_mesh_unref);
	self->textures = g_hash_table_new_full(g_int64_hash, g_int64_equal,
	                                       g_free, texture_value_free);
	self->billboard_scales = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	self->archive_kinds = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->custom_records = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
	self->replaced_frames = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->custom_counts = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->missing_models = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->broken = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	/* DFU MaterialReader: MainFilterMode Point, MipMaps true */
	self->sampling = LRG_TEXTURE_SAMPLING_POINT_MIPMAPPED;
	self->image_textures = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                             g_object_unref);
	self->models = lf_model_registry_new(self);
	self->retired = g_ptr_array_new_with_free_func(g_object_unref);
	self->stream_jobs = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, stream_job_free);
	/* nothing is read until the frame tick grants a budget */
	self->stream_starts = 0;
}

LfAssets *
lf_assets_new(
	LfVfs     *vfs,
	LfHookBus *hooks
){
	LfAssets *self;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfAssets *)g_object_new(LF_TYPE_ASSETS, NULL);
	self->vfs = (LfVfs *)g_object_ref(vfs);
	self->hooks = hooks != NULL ? (LfHookBus *)g_object_ref(hooks) : NULL;
	return self;
}

LfVfs *
lf_assets_get_vfs(LfAssets *self)
{
	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);
	return self->vfs;
}

LfPalette *
lf_assets_get_palette(
	LfAssets  *self,
	GError   **error
){
	g_autoptr(GBytes) bytes = NULL;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);

	if (self->palette != NULL)
		return self->palette;

	bytes = lf_vfs_map_arena2(self->vfs, "ART_PAL.COL", error);
	if (bytes == NULL)
		return NULL;
	self->palette = lf_palette_new_from_bytes(bytes, 1, error);
	return self->palette;
}

LfTextureFile *
lf_assets_get_texture_file(
	LfAssets  *self,
	guint      archive,
	GError   **error
){
	LfTextureFile *file;
	g_autofree gchar *name = NULL;
	g_autoptr(GBytes) bytes = NULL;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);

	file = (LfTextureFile *)g_hash_table_lookup(self->texture_files,
	                                            GUINT_TO_POINTER(archive));
	if (file != NULL)
		return file;

	name = g_strdup_printf("TEXTURE.%03u", archive);
	bytes = lf_vfs_map_arena2(self->vfs, name, error);
	if (bytes == NULL)
		return NULL;

	file = lf_texture_file_new_from_bytes(bytes, name, error);
	if (file == NULL)
		return NULL;

	g_hash_table_insert(self->texture_files, GUINT_TO_POINTER(archive), file);
	return file;
}

gboolean
lf_assets_get_texture_size(
	LfAssets  *self,
	guint      archive,
	guint      record,
	guint     *width,
	guint     *height,
	GError   **error
){
	LfTextureFile *file;

	g_return_val_if_fail(LF_IS_ASSETS(self), FALSE);
	g_return_val_if_fail(width != NULL && height != NULL, FALSE);

	/* a custom archive's texels are its pack image's pixels */
	if (lf_assets_is_custom_archive(self, archive)) {
		const CustomRecord *custom;

		custom = custom_record(self, archive, record);
		if (!custom->found) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "custom flat archive %u record %u has no image (Textures/%u_%u-0.png)",
			            archive, record, archive, record);
			return FALSE;
		}
		*width = custom->width;
		*height = custom->height;
		return TRUE;
	}

	file = lf_assets_get_texture_file(self, archive, error);
	if (file == NULL)
		return FALSE;

	if (!lf_texture_file_get_size(file, record, width, height) ||
	    *width == 0 || *height == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "TEXTURE.%03u has no usable record %u", archive, record);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_assets_get_billboard_size(
	LfAssets  *self,
	guint      archive,
	guint      record,
	gfloat    *width,
	gfloat    *height,
	GError   **error
){
	LfTextureFile *file;
	guint w;
	guint h;
	gint sx;
	gint sy;
	gint grown_w;
	gint grown_h;

	g_return_val_if_fail(LF_IS_ASSETS(self), FALSE);
	g_return_val_if_fail(width != NULL && height != NULL, FALSE);

	if (!lf_assets_get_texture_size(self, archive, record, &w, &h, error))
		return FALSE;

	if (lf_assets_is_custom_archive(self, archive)) {
		/* MaterialReader.GetMaterial for a texture without a
		 * TextureFile: the albedo's size and a record scale of 1, so
		 * GetBillboardMesh still adds (int)(size * 1 / 256) */
		grown_w = (gint)w + (gint)((gfloat)w * (1.0f / 256.0f));
		grown_h = (gint)h + (gint)((gfloat)h * (1.0f / 256.0f));
	} else {
		file = lf_assets_get_texture_file(self, archive, NULL);
		lf_texture_file_get_scale(file, record, &sx, &sy);

		/* DFU truncates the change to an int before adding it */
		grown_w = (gint)w + (gint)((gfloat)w * ((gfloat)sx / 256.0f));
		grown_h = (gint)h + (gint)((gfloat)h * ((gfloat)sy / 256.0f));
	}

	*width = (gfloat)MAX(grown_w, 1) * LF_WORLD_SCALE;
	*height = (gfloat)MAX(grown_h, 1) * LF_WORLD_SCALE;

	/* a pack's sidecar (TextureReplacement.SetBillboardScale), read once */
	{
		gpointer key;
		gfloat *scale;

		key = GUINT_TO_POINTER((archive & 0xffffu) << 16 | (record & 0xffffu));
		scale = (gfloat *)g_hash_table_lookup(self->billboard_scales, key);
		if (scale == NULL) {
			scale = g_new(gfloat, 2);
			lf_dfu_get_billboard_scale(self->vfs, archive, record, &scale[0], &scale[1]);
			g_hash_table_insert(self->billboard_scales, key, scale);
		}
		*width *= scale[0];
		*height *= scale[1];
	}
	return TRUE;
}

/*
 * decode_spectral:
 * Daggerfall Unity's spectral look (TextureReader.SetSpectral() and
 * GetColor32(..., spectralEyesPatched, 180); MIT, Copyright (C)
 * 2009-2023 Daggerfall Workshop): ghosts, wraiths and Lysandus are drawn
 * through a grey ramp (index i becomes 96 - i, so bones are brighter
 * than the shroud) at alpha 180 (about 70 percent), their eyes (index
 * 14) as index 247 fully opaque; index 0 stays transparent.
 */
static GrlImage *
decode_spectral(
	LfIndexedImage *indexed,
	LfPalette      *palette
){
	g_autoptr(LfIndexedImage) remapped = NULL;
	g_autoptr(GBytes) pixels = NULL;
	g_autoptr(GBytes) rgba = NULL;
	const guint8 *src;
	guint8 *dst;
	guint8 *out;
	gsize n;
	gsize i;

	n = (gsize)lf_indexed_image_get_width(indexed) * lf_indexed_image_get_height(indexed);
	src = (const guint8 *)g_bytes_get_data(lf_indexed_image_get_pixels(indexed), NULL);
	dst = (guint8 *)g_malloc(n);
	for (i = 0; i < n; i++) {
		if (src[i] == SPECTRAL_EYES_RESERVED)
			dst[i] = SPECTRAL_EYES_PATCHED;
		else if (src[i] > 0)
			dst[i] = (guint8)(SPECTRAL_GRAY_START - src[i]);
		else
			dst[i] = 0;
	}
	pixels = g_bytes_new_take(dst, n);
	remapped = lf_indexed_image_new(lf_indexed_image_get_width(indexed),
	                                lf_indexed_image_get_height(indexed), pixels);
	rgba = lf_indexed_image_to_rgba(remapped, palette, LF_TRANSPARENT_INDEX);

	/* the shroud is see-through, the eyes are not */
	out = (guint8 *)g_bytes_unref_to_data(g_steal_pointer(&rgba), &n);
	for (i = 0; i * 4 < n; i++) {
		guint8 index;

		index = ((const guint8 *)g_bytes_get_data(pixels, NULL))[i];
		if (index != 0 && index != SPECTRAL_EYES_PATCHED)
			out[i * 4 + 3] = SPECTRAL_ALPHA;
	}
	rgba = g_bytes_new_take(out, n);
	return grl_image_new_from_pixels((gint)lf_indexed_image_get_width(remapped),
	                                 (gint)lf_indexed_image_get_height(remapped),
	                                 GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
	                                 (const guint8 *)g_bytes_get_data(rgba, NULL));
}

gboolean
lf_assets_is_spectral_archive(guint archive)
{
	/* TextureFile.IsSpectralArchive: ghost, wraith, Lysandus */
	return archive == 273 || archive == 278 || archive == 473;
}

/*
 * decode_original:
 * Decodes a frame from the game data through ART_PAL.COL.  Model
 * surfaces are opaque; billboards treat index 0 as transparent.
 */
static GrlImage *
decode_original(
	LfAssets  *self,
	guint      archive,
	guint      record,
	guint      frame,
	gboolean   cutout,
	GError   **error
){
	LfTextureFile *file;
	LfPalette *palette;
	g_autoptr(LfIndexedImage) indexed = NULL;
	g_autoptr(GBytes) rgba = NULL;

	file = lf_assets_get_texture_file(self, archive, error);
	if (file == NULL)
		return NULL;
	palette = lf_assets_get_palette(self, error);
	if (palette == NULL)
		return NULL;

	indexed = lf_texture_file_get_frame(file, record, frame, error);
	if (indexed == NULL)
		return NULL;

	if (cutout && lf_assets_is_spectral_archive(archive))
		return decode_spectral(indexed, palette);

	rgba = lf_indexed_image_to_rgba(indexed, palette, cutout ? LF_TRANSPARENT_INDEX : -1);
	return grl_image_new_from_pixels((gint)lf_indexed_image_get_width(indexed),
	                                 (gint)lf_indexed_image_get_height(indexed),
	                                 GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
	                                 (const guint8 *)g_bytes_get_data(rgba, NULL));
}

GrlImage *
lf_assets_load_replacement_png(
	const gchar  *path,
	const gchar  *owner,
	GError      **error
){
	GrlImage *image;

	g_return_val_if_fail(path != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	image = grl_image_new_from_file(path);
	if (image == NULL || !grl_image_is_valid(image) || grl_image_get_width(image) <= 0 ||
	    grl_image_get_height(image) <= 0) {
		g_clear_object(&image);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s (from %s) is not a readable image", path, owner != NULL ? owner : "?");
		return NULL;
	}
	/* draws and uploads expect RGBA8, whatever the PNG stored */
	if (grl_image_get_format(image) != GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)
		grl_image_set_format(image, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
	return image;
}

/*
 * load_replacement_once:
 * A replacement image; a broken one warns once (the caller falls back
 * to the original every time it asks).
 */
static GrlImage *
load_replacement_once(
	LfAssets    *self,
	const gchar *path,
	const gchar *owner
){
	g_autoptr(GError) error = NULL;
	GrlImage *image;

	if (g_hash_table_contains(self->broken, path))
		return NULL;
	image = lf_assets_load_replacement_png(path, owner, &error);
	if (image == NULL) {
		g_warning("replacements: %s; using the original", error->message);
		g_hash_table_add(self->broken, g_strdup(path));
	}
	return image;
}

/*
 * image_from_hit:
 * A replacement lf_dfu_open_texture() (or lf_vfs_open_override()) already
 * resolved.  Bundle pixels become a #GrlImage with no PNG in between.
 * A loose file is read as before.  @error NULL warns once and returns
 * NULL; a set @error is filled and the caller warns.
 */
static GrlImage *
image_from_hit(
	LfAssets    *self,
	GBytes      *rgba,
	guint        width,
	guint        height,
	const gchar *path,
	const gchar *owner,
	GError     **error
){
	GrlImage *image;

	if (rgba != NULL) {
		image = grl_image_new_from_pixels((gint)width, (gint)height,
		                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
		                                  (const guint8 *)g_bytes_get_data(rgba, NULL));
		if (image == NULL) {
			if (error != NULL && *error == NULL)
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "%s: cannot build the replacement image",
				            owner != NULL ? owner : "bundle");
			else if (error == NULL)
				g_warning("replacements: %s: cannot build the replacement image; "
				          "using the original", owner != NULL ? owner : "bundle");
		}
		return image;
	}
	if (path == NULL)
		return NULL;
	if (error != NULL)
		return lf_assets_load_replacement_png(path, owner, error);
	return load_replacement_once(self, path, owner);
}

/*
 * open_texture_map:
 * The pack or mod image for one TEXTURE frame and map.  Probes that
 * only need to know the frame exists use lf_dfu_has_texture() instead,
 * so counting frames does not decode them.
 */
static GrlImage *
open_texture_map(
	LfAssets        *self,
	guint            archive,
	guint            record,
	guint            frame,
	LfDfuTextureMap  map,
	const gchar    **out_owner,
	GError         **error
){
	g_autoptr(GBytes) rgba = NULL;
	g_autofree gchar *path = NULL;
	const gchar *owner;
	guint width;
	guint height;

	owner = NULL;
	width = 0;
	height = 0;
	if (!lf_dfu_open_texture(self->vfs, archive, record, frame, map, &rgba, &width, &height,
	                         &path, &owner))
		return NULL;
	if (out_owner != NULL)
		*out_owner = owner;
	return image_from_hit(self, rgba, width, height, path, owner, error);
}

/*
 * custom_record:
 * What the packs provide for @record of custom archive @archive
 * (TextureReplacement.LoadFromCacheOrImport and the frame loop of
 * GetStaticBillboardMaterial, Daggerfall Unity, MIT, Copyright (C)
 * 2009-2023 Daggerfall Workshop): the size is the bundle header when
 * it has one, otherwise frame 0's image, and the frames run while
 * `<archive>_<record>-<frame>.png` exists.  Existence does not decode.
 * Probed once; a record no pack has is reported once and remembered
 * as missing.
 */
static const CustomRecord *
custom_record(
	LfAssets *self,
	guint     archive,
	guint     record
){
	g_autoptr(GrlImage) image = NULL;
	CustomRecord *custom;
	const gchar *owner;
	guint64 *key;
	guint64 k;
	guint width;
	guint height;

	k = (guint64)archive << 32 | (guint64)record;
	custom = (CustomRecord *)g_hash_table_lookup(self->custom_records, &k);
	if (custom != NULL)
		return custom;

	custom = g_new0(CustomRecord, 1);
	owner = NULL;
	width = 0;
	height = 0;
	if (lf_dfu_texture_size(self->vfs, archive, record, 0, LF_DFU_TEXTURE_MAP_ALBEDO, &width,
	                        &height)) {
		custom->found = TRUE;
		custom->width = width;
		custom->height = height;
		(void)lf_dfu_has_texture(self->vfs, archive, record, 0, LF_DFU_TEXTURE_MAP_ALBEDO, &owner);
	} else if (lf_dfu_has_texture(self->vfs, archive, record, 0, LF_DFU_TEXTURE_MAP_ALBEDO,
	                              &owner)) {
		/* a loose PNG (or a bundle image with no header size) */
		image = open_texture_map(self, archive, record, 0, LF_DFU_TEXTURE_MAP_ALBEDO, &owner,
		                         NULL);
		if (image != NULL) {
			custom->found = TRUE;
			custom->width = (guint)grl_image_get_width(image);
			custom->height = (guint)grl_image_get_height(image);
		}
	}
	if (custom->found) {
		custom->frames = 1;
		while (custom->frames < CUSTOM_MAX_FRAMES) {
			if (!lf_dfu_has_texture(self->vfs, archive, record, custom->frames,
			                        LF_DFU_TEXTURE_MAP_ALBEDO, NULL))
				break;
			custom->frames++;
		}
		g_debug("assets: custom flat %u-%u from %s (%ux%u, %u frame(s))", archive, record,
		        owner != NULL ? owner : "pack", custom->width, custom->height, custom->frames);
	} else {
		g_message("assets: custom flat archive %u record %u: no pack or mod provides a readable "
		          "Textures/%u_%u-0.png; its flats are skipped", archive, record, archive, record);
	}

	key = g_new(guint64, 1);
	*key = k;
	g_hash_table_insert(self->custom_records, key, custom);
	return custom;
}

gboolean
lf_assets_is_custom_archive(
	LfAssets *self,
	guint     archive
){
	g_autoptr(GError) local = NULL;
	gint kind;

	g_return_val_if_fail(LF_IS_ASSETS(self), FALSE);

	kind = GPOINTER_TO_INT(g_hash_table_lookup(self->archive_kinds, GUINT_TO_POINTER(archive)));
	if (kind == 0) {
		/* TextureFile.Load failing is what makes DFU treat an
		 * archive as non-classic.  Here only past the 9 bits classic
		 * records hold: a missing archive of the classic range is a
		 * broken install and stays an error, as is a broken file */
		kind = ARCHIVE_CLASSIC;
		if (archive > LF_ASSETS_MAX_CLASSIC_ARCHIVE &&
		    lf_assets_get_texture_file(self, archive, &local) == NULL &&
		    g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND))
			kind = ARCHIVE_CUSTOM;
		g_hash_table_insert(self->archive_kinds, GUINT_TO_POINTER(archive), GINT_TO_POINTER(kind));
	}
	return kind == ARCHIVE_CUSTOM;
}

guint
lf_assets_get_flat_frame_count(
	LfAssets *self,
	guint     archive,
	guint     record
){
	LfTextureFile *file;
	guint replaced;

	g_return_val_if_fail(LF_IS_ASSETS(self), 0);

	if (lf_assets_is_custom_archive(self, archive))
		return custom_record(self, archive, record)->frames;
	file = lf_assets_get_texture_file(self, archive, NULL);
	if (file == NULL || record >= lf_texture_file_get_record_count(file))
		return 0;
	/* a pack's set replaces the record's frames, however many it has */
	replaced = lf_assets_get_replacement_frame_count(self, archive, record);
	if (replaced > 0)
		return replaced;
	return lf_texture_file_get_frame_count(file, record);
}

/*
 * lf_assets_get_replacement_frame_count:
 * TextureReplacement.GetStaticBillboardMaterial (Daggerfall Unity, MIT,
 * Copyright (C) 2009-2023 Daggerfall Workshop): when frame 0 of a
 * record has a replacement image, the frames are imported while the
 * next one exists, "even if they are less or more than vanilla frames"
 * (DaggerfallBillboard.AnimateBillboard).  Probed once per record.
 */
guint
lf_assets_get_replacement_frame_count(
	LfAssets *self,
	guint     archive,
	guint     record
){
	guint64 k;
	guint64 *key;
	gpointer stored;
	guint frames;

	g_return_val_if_fail(LF_IS_ASSETS(self), 0);

	k = (guint64)archive << 32 | (guint64)record;
	stored = g_hash_table_lookup(self->replaced_frames, &k);
	if (stored != NULL)
		return GPOINTER_TO_UINT(stored) - 1;

	frames = 0;
	while (frames < CUSTOM_MAX_FRAMES) {
		const gchar *owner;

		owner = NULL;
		if (!lf_dfu_has_texture(self->vfs, archive, record, frames, LF_DFU_TEXTURE_MAP_ALBEDO,
		                        &owner))
			break;
		if (frames == 0)
			g_debug("assets: TEXTURE.%03u record %u frames come from %s", archive, record,
			        owner != NULL ? owner : "pack");
		frames++;
	}
	key = g_new(guint64, 1);
	*key = k;
	g_hash_table_insert(self->replaced_frames, key, GUINT_TO_POINTER(frames + 1));
	return frames;
}

/*
 * lf_assets_get_custom_record_count:
 * TextureReplacement.GetMobileBillboardMaterial for an archive without a
 * TEXTURE file (Daggerfall Unity, MIT): the records are imported while
 * `<archive>_<record>-0.png` exists.  Probed once per archive.
 */
guint
lf_assets_get_custom_record_count(
	LfAssets *self,
	guint     archive
){
	gpointer stored;
	guint records;

	g_return_val_if_fail(LF_IS_ASSETS(self), 0);

	if (!lf_assets_is_custom_archive(self, archive))
		return 0;
	stored = g_hash_table_lookup(self->custom_counts, GUINT_TO_POINTER(archive));
	if (stored != NULL)
		return GPOINTER_TO_UINT(stored) - 1;
	records = 0;
	while (records < CUSTOM_MAX_RECORDS) {
		if (!lf_dfu_has_texture(self->vfs, archive, records, 0, LF_DFU_TEXTURE_MAP_ALBEDO, NULL))
			break;
		records++;
	}
	g_hash_table_insert(self->custom_counts, GUINT_TO_POINTER(archive), GUINT_TO_POINTER(records + 1));
	return records;
}

GrlImage *
lf_assets_load_img_replacement(
	LfAssets    *self,
	const gchar *file
){
	g_autofree gchar *path = NULL;
	const gchar *owner;

	g_autofree gchar *relative = NULL;
	g_autoptr(GBytes) rgba = NULL;
	const gchar *candidates[2];
	guint width;
	guint height;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);
	g_return_val_if_fail(file != NULL, NULL);

	relative = g_strdup_printf(LF_DFU_IMG_DIR "/%s.png", file);
	candidates[0] = relative;
	candidates[1] = NULL;
	owner = NULL;
	width = 0;
	height = 0;
	if (!lf_vfs_open_override(self->vfs, candidates, &rgba, &width, &height, &path, &owner))
		return NULL;
	return image_from_hit(self, rgba, width, height, path, owner, NULL);
}

GrlImage *
lf_assets_load_cif_replacement(
	LfAssets    *self,
	const gchar *file,
	guint        record,
	guint        frame,
	gint         material
){
	g_autofree gchar *path = NULL;
	const gchar *owner;

	g_autofree gchar *relative = NULL;
	g_autoptr(GBytes) rgba = NULL;
	const gchar *metal;
	const gchar *candidates[2];
	guint width;
	guint height;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);
	g_return_val_if_fail(file != NULL, NULL);

	metal = lf_dfu_metal_name(material);
	if (metal != NULL)
		relative = g_strdup_printf(LF_DFU_CIFRCI_DIR "/%s_%u-%u_%s.png", file, record, frame, metal);
	else
		relative = g_strdup_printf(LF_DFU_CIFRCI_DIR "/%s_%u-%u.png", file, record, frame);
	candidates[0] = relative;
	candidates[1] = NULL;
	owner = NULL;
	width = 0;
	height = 0;
	if (!lf_vfs_open_override(self->vfs, candidates, &rgba, &width, &height, &path, &owner))
		return NULL;
	return image_from_hit(self, rgba, width, height, path, owner, NULL);
}

GrlImage *
lf_assets_load_texture_image(
	LfAssets  *self,
	guint      archive,
	guint      record,
	guint      frame,
	gboolean   cutout,
	GError   **error
){
	g_autoptr(GrlImage) image = NULL;
	const gchar *owner;
	gboolean replaced;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);

	/* 1. a pack's or mod's replacement (DFU names first).  A bundle
	 * decodes in memory; find_texture() would also write a cache PNG. */
	owner = NULL;
	replaced = FALSE;
	image = open_texture_map(self, archive, record, frame, LF_DFU_TEXTURE_MAP_ALBEDO, &owner, NULL);
	if (image != NULL) {
		replaced = TRUE;
		g_debug("assets: TEXTURE.%03u %u-%u replaced by %s", archive, record, frame,
		        owner != NULL ? owner : "pack");
	}

	/* 2. the original data */
	if (image == NULL) {
		image = decode_original(self, archive, record, frame, cutout, error);
		if (image == NULL)
			return NULL;
	}

	/* 3. transform hook: handlers may replace the subject */
	if (self->hooks != NULL &&
	    lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_ASSET_TEXTURE) > 0) {
		g_autoptr(LfHookEvent) event = NULL;
		gpointer subject;

		event = lf_hook_event_new(LF_HOOK_ASSET_TEXTURE);
		lf_hook_event_set_int(event, "archive", archive);
		lf_hook_event_set_int(event, "record", record);
		lf_hook_event_set_int(event, "frame", frame);
		lf_hook_event_set_boolean(event, "cutout", cutout);
		lf_hook_event_set_boolean(event, "override", replaced);
		lf_hook_event_set_subject(event, image);
		lf_hook_bus_emit(self->hooks, event);

		subject = lf_hook_event_get_subject(event);
		if (subject != NULL && GRL_IS_IMAGE(subject) && subject != (gpointer)image) {
			g_object_unref(image);
			image = (GrlImage *)g_object_ref(subject);
		}
	}

	return (GrlImage *)g_steal_pointer(&image);
}

/* a large replacement is read and uploaded a little at a time, so one
 * location does not decode every BC7 wall on the frame that enters it */
#define STREAM_UPLOAD_BYTES ((gsize)8u * 1024u * 1024u)
#define STREAM_STARTS       (2u)
#define STREAM_IN_FLIGHT    (6u)
#define STREAM_THREADS      (4)
#define STREAM_LARGE_TEXELS ((guint64)512 * 512)

typedef enum {
	TEX_DEFERRED = 0,   /* known large, bytes not read yet */
	TEX_COMPRESSED,     /* flipped blocks, waiting for an upload slot */
	TEX_READY,          /* original blocks, waiting for a decode slot */
	TEX_QUEUED,         /* a worker is decoding RGBA */
	TEX_DONE,           /* RGBA ready, waiting for an upload slot */
	TEX_FAILED
} TexState;

typedef struct {
	GMutex           lock;
	gint             state;
	guint64          key;
	guint            archive;
	guint            record;
	guint            frame;
	gboolean         cutout;
	LfDfuTextureMap  map;
	gboolean         albedo;
	gboolean         flip_first;    /* worker orients blocks before RGBA */
	gint             unity_format;
	guint            width;
	guint            height;
	GBytes          *blocks;       /* original top mip, bottom-up */
	GBytes          *flipped;      /* oriented for glCompressedTexImage2D */
	GBytes          *rgba;         /* worker output, top row first */
	GError          *error;
	GrlTexture      *provisional;  /* classic art, owned, not cached */
} StreamJob;

static void
stream_job_free(gpointer data)
{
	StreamJob *job;

	job = (StreamJob *)data;
	g_mutex_clear(&job->lock);
	g_clear_pointer(&job->blocks, g_bytes_unref);
	g_clear_pointer(&job->flipped, g_bytes_unref);
	g_clear_pointer(&job->rgba, g_bytes_unref);
	g_clear_error(&job->error);
	g_clear_object(&job->provisional);
	g_free(job);
}

static void
stream_shutdown(LfAssets *self)
{
	if (self->stream_pool != NULL) {
		/* finish queued decodes; they only write their own job */
		g_thread_pool_free(self->stream_pool, FALSE, TRUE);
		self->stream_pool = NULL;
	}
	if (self->stream_jobs != NULL)
		g_hash_table_remove_all(self->stream_jobs);
}

static gint
stream_job_state(StreamJob *job)
{
	gint state;

	g_mutex_lock(&job->lock);
	state = job->state;
	g_mutex_unlock(&job->lock);
	return state;
}

static void
stream_cache(LfAssets *self, guint64 key, GrlTexture *texture)
{
	guint64 *stored;

	stored = g_new(guint64, 1);
	*stored = key;
	g_hash_table_insert(self->textures, stored, texture);
}

static gboolean
stream_can_upload(LfAssets *self, gsize nbytes)
{
	if (!self->stream_uploaded_any)
		return TRUE;
	return self->stream_uploaded + nbytes <= STREAM_UPLOAD_BYTES;
}

static void
stream_note_upload(LfAssets *self, gsize nbytes)
{
	self->stream_uploaded_any = TRUE;
	self->stream_uploaded += nbytes;
}

/*
 * The worker only touches bytes the caller already read.  It does not
 * touch the VFS or GL.  A large image is oriented here: a 2048² BC7
 * flip is tens of milliseconds, which is the hitch the caller is
 * avoiding.  A flip that matches every block leaves those blocks for
 * the caller to upload; any other image is decoded to RGBA.
 */
static void
stream_worker(
	gpointer data,
	gpointer user_data
){
	StreamJob *job;
	g_autoptr(GError) error = NULL;
	g_autofree guint8 *flipped = NULL;
	GBytes *rgba;
	const guint8 *p;
	gsize n;

	(void)user_data;
	job = (StreamJob *)data;
	p = (const guint8 *)g_bytes_get_data(job->blocks, &n);
	if (job->flip_first) {
		flipped = (guint8 *)g_malloc(n);
		if (lf_block_flip_image(job->unity_format, p, flipped, job->width, job->height)) {
			g_mutex_lock(&job->lock);
			job->flipped = g_bytes_new_take((guint8 *)g_steal_pointer(&flipped), n);
			job->flip_first = FALSE;
			job->state = TEX_COMPRESSED;
			g_mutex_unlock(&job->lock);
			return;
		}
	}
	rgba = lf_unity_texture_decode(job->unity_format, job->width, job->height, p, n, &error);
	g_mutex_lock(&job->lock);
	job->flip_first = FALSE;
	if (rgba != NULL) {
		job->rgba = rgba;
		job->state = TEX_DONE;
	} else {
		job->error = (GError *)g_steal_pointer(&error);
		job->state = TEX_FAILED;
	}
	g_mutex_unlock(&job->lock);
}

static GThreadPool *
stream_pool_get(LfAssets *self)
{
	g_autoptr(GError) error = NULL;

	if (self->stream_failed)
		return NULL;
	if (self->stream_pool != NULL)
		return self->stream_pool;
	self->stream_pool = g_thread_pool_new(stream_worker, NULL, STREAM_THREADS, TRUE, &error);
	if (self->stream_pool == NULL) {
		self->stream_failed = TRUE;
		if (!self->stream_warned) {
			self->stream_warned = TRUE;
			g_warning("assets: texture decode threads: %s; decoding on the caller",
			          error != NULL ? error->message : "no pool");
		}
	}
	return self->stream_pool;
}

static guint
stream_queued(LfAssets *self)
{
	GHashTableIter iter;
	gpointer value;
	guint n;

	n = 0;
	g_hash_table_iter_init(&iter, self->stream_jobs);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (stream_job_state((StreamJob *)value) == TEX_QUEUED)
			n++;
	}
	return n;
}

/* 1 queued, 0 no slot (state unchanged), -1 the pool rejected it */
static gint
stream_try_queue(
	LfAssets  *self,
	StreamJob *job
){
	GThreadPool *pool;
	g_autoptr(GError) error = NULL;

	if (job->blocks == NULL)
		return -1;
	if (stream_queued(self) >= STREAM_IN_FLIGHT)
		return 0;
	pool = stream_pool_get(self);
	if (pool == NULL)
		return -1;
	g_mutex_lock(&job->lock);
	job->state = TEX_QUEUED;
	g_mutex_unlock(&job->lock);
	if (!g_thread_pool_push(pool, job, &error)) {
		g_mutex_lock(&job->lock);
		job->state = TEX_FAILED;
		if (job->error == NULL && error != NULL)
			job->error = (GError *)g_steal_pointer(&error);
		g_mutex_unlock(&job->lock);
		return -1;
	}
	return 1;
}

static void
stream_ensure_provisional(
	LfAssets  *self,
	StreamJob *job
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GrlImage) image = NULL;

	if (!job->albedo || job->provisional != NULL)
		return;
	image = decode_original(self, job->archive, job->record, job->frame, job->cutout, &error);
	if (image == NULL)
		return;
	job->provisional = grl_texture_new_from_image(image);
	if (job->provisional != NULL)
		texture_sampling(self, job->provisional, job->cutout);
}

static StreamJob *
stream_job_new(
	LfAssets        *self,
	guint64          key,
	guint            archive,
	guint            record,
	guint            frame,
	gboolean         cutout,
	LfDfuTextureMap  map,
	gboolean         albedo
){
	StreamJob *job;
	guint64 *stored;

	job = g_new0(StreamJob, 1);
	g_mutex_init(&job->lock);
	job->state = TEX_DEFERRED;
	job->key = key;
	job->archive = archive;
	job->record = record;
	job->frame = frame;
	job->cutout = cutout;
	job->map = map;
	job->albedo = albedo;
	stored = g_new(guint64, 1);
	*stored = key;
	g_hash_table_insert(self->stream_jobs, stored, job);
	return job;
}

/* a terminal failure: keep the classic texture when there is one */
static GrlTexture *
stream_finish_failed(
	LfAssets   *self,
	StreamJob  *job,
	gboolean   *pending,
	GError    **error
){
	GrlTexture *provisional;
	guint64 key;
	GError *copy;

	key = job->key;
	provisional = job->provisional;
	copy = NULL;
	if (provisional != NULL)
		g_object_ref(provisional);
	else if (job->error != NULL)
		copy = g_error_copy(job->error);
	g_hash_table_remove(self->stream_jobs, &key);
	if (provisional != NULL) {
		stream_cache(self, key, provisional);
		*pending = FALSE;
		return provisional;
	}
	if (error != NULL && copy != NULL)
		g_propagate_error(error, copy);
	else
		g_clear_error(&copy);
	*pending = FALSE;
	return NULL;
}

static GrlTexture *
stream_upload_rgba(
	LfAssets   *self,
	StreamJob  *job,
	gboolean   *pending,
	GError    **error
){
	g_autoptr(GBytes) rgba = NULL;
	g_autoptr(GrlImage) image = NULL;
	GrlTexture *texture;
	const guint8 *p;
	gsize n;
	gint state;

	g_mutex_lock(&job->lock);
	state = job->state;
	if (state == TEX_DONE)
		rgba = g_bytes_ref(job->rgba);
	g_mutex_unlock(&job->lock);

	if (state == TEX_FAILED)
		return stream_finish_failed(self, job, pending, error);
	if (state != TEX_DONE || rgba == NULL) {
		*pending = TRUE;
		return job->provisional;
	}
	p = (const guint8 *)g_bytes_get_data(rgba, &n);
	if (!stream_can_upload(self, n)) {
		*pending = TRUE;
		return job->provisional;
	}
	image = grl_image_new_from_pixels((gint)job->width, (gint)job->height,
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, p);
	if (image == NULL)
		return stream_finish_failed(self, job, pending, error);
	texture = grl_texture_new_from_image(image);
	if (texture == NULL) {
		*pending = TRUE;
		return job->provisional;
	}
	if (job->albedo)
		texture_sampling(self, texture, job->cutout);
	else {
		grl_texture_set_filter(texture, GRL_TEXTURE_FILTER_BILINEAR);
		grl_texture_set_wrap(texture, GRL_TEXTURE_WRAP_REPEAT);
	}
	stream_note_upload(self, n);
	stream_cache(self, job->key, texture);
	g_hash_table_remove(self->stream_jobs, &job->key);
	*pending = FALSE;
	return texture;
}

/*
 * stream_apply_blocks:
 * A large image is handed to a worker, which flips it and, when that
 * cannot be exact, decodes RGBA.  The caller only reads the bytes.
 * A small image flips here: success uploads or waits for a byte slot,
 * and a GPU reject or a failed flip returns NULL so the caller decodes
 * on this thread, as it did before.
 */
static GrlTexture *
stream_apply_blocks(
	LfAssets  *self,
	StreamJob *job,
	GBytes    *blocks,
	gint       vfs_format,
	guint      width,
	guint      height,
	gboolean   large,
	gboolean  *pending,
	GError   **error
){
	g_autofree guint8 *flipped = NULL;
	GrlTexture *texture;
	const guint8 *p;
	gsize n;
	gint unity;
	gint queued;

	(void)error;

	if (vfs_format == LF_VFS_BLOCKS_DXT1)
		unity = LF_UNITY_TEX_DXT1;
	else if (vfs_format == LF_VFS_BLOCKS_DXT5)
		unity = LF_UNITY_TEX_DXT5;
	else if (vfs_format == LF_VFS_BLOCKS_BC7)
		unity = LF_UNITY_TEX_BC7;
	else
		unity = 0;
	if (unity == 0) {
		g_hash_table_remove(self->stream_jobs, &job->key);
		*pending = FALSE;
		return NULL;
	}

	job->unity_format = unity;
	job->width = width;
	job->height = height;
	p = (const guint8 *)g_bytes_get_data(blocks, &n);

	/* the flip of a 2048² BC7 image is the frame hitch; do it off-thread */
	if (large) {
		job->blocks = g_bytes_ref(blocks);
		job->flip_first = TRUE;
		queued = stream_try_queue(self, job);
		if (queued == 1) {
			stream_ensure_provisional(self, job);
			*pending = TRUE;
			return job->provisional;
		}
		if (queued < 0) {
			g_hash_table_remove(self->stream_jobs, &job->key);
			*pending = FALSE;
			return NULL;
		}
		g_mutex_lock(&job->lock);
		job->state = TEX_READY;
		g_mutex_unlock(&job->lock);
		stream_ensure_provisional(self, job);
		*pending = TRUE;
		return job->provisional;
	}

	flipped = (guint8 *)g_malloc(n);
	if (lf_block_flip_image(unity, p, flipped, width, height)) {
		if (stream_can_upload(self, n)) {
			texture = lf_compressed_upload(unity, flipped, n, width, height,
			                               job->cutout, self->sampling);
			if (texture != NULL) {
				stream_note_upload(self, n);
				stream_cache(self, job->key, texture);
				g_hash_table_remove(self->stream_jobs, &job->key);
				*pending = FALSE;
				return texture;
			}
			/* the GPU rejected the blocks; the caller decodes RGBA */
		} else {
			job->flipped = g_bytes_new_take((guint8 *)g_steal_pointer(&flipped), n);
			job->blocks = g_bytes_ref(blocks);
			g_mutex_lock(&job->lock);
			job->state = TEX_COMPRESSED;
			g_mutex_unlock(&job->lock);
			stream_ensure_provisional(self, job);
			*pending = TRUE;
			return job->provisional;
		}
	}

	g_hash_table_remove(self->stream_jobs, &job->key);
	*pending = FALSE;
	return NULL;
}

static GrlTexture *
stream_promote(
	LfAssets   *self,
	StreamJob  *job,
	gboolean   *pending,
	GError    **error
){
	g_autoptr(GBytes) blocks = NULL;
	GrlTexture *texture;
	const guint8 *p;
	gsize n;
	gint format;
	gint state;
	guint width;
	guint height;
	gboolean large;

	state = stream_job_state(job);
	if (state == TEX_FAILED)
		return stream_finish_failed(self, job, pending, error);

	if (state == TEX_COMPRESSED) {
		if (job->flipped == NULL) {
			*pending = TRUE;
			return job->provisional;
		}
		p = (const guint8 *)g_bytes_get_data(job->flipped, &n);
		if (!stream_can_upload(self, n)) {
			*pending = TRUE;
			return job->provisional;
		}
		texture = lf_compressed_upload(job->unity_format, p, n, job->width, job->height,
		                               job->cutout, self->sampling);
		if (texture != NULL) {
			stream_note_upload(self, n);
			stream_cache(self, job->key, texture);
			g_hash_table_remove(self->stream_jobs, &job->key);
			*pending = FALSE;
			return texture;
		}
		/* rejected: decode the original.  flip_first stays clear so
		 * the worker does not orient the same blocks again */
		g_clear_pointer(&job->flipped, g_bytes_unref);
		job->flip_first = FALSE;
		state = TEX_READY;
		g_mutex_lock(&job->lock);
		job->state = TEX_READY;
		g_mutex_unlock(&job->lock);
	}

	if (state == TEX_READY) {
		if (stream_try_queue(self, job) < 0) {
			g_hash_table_remove(self->stream_jobs, &job->key);
			*pending = FALSE;
			return NULL;
		}
		stream_ensure_provisional(self, job);
		*pending = TRUE;
		return job->provisional;
	}

	if (state == TEX_QUEUED || state == TEX_DONE)
		return stream_upload_rgba(self, job, pending, error);

	/* DEFERRED: a later tick may spend a disk read */
	if (self->stream_starts == 0) {
		stream_ensure_provisional(self, job);
		*pending = TRUE;
		return job->provisional;
	}
	self->stream_starts--;
	format = 0;
	width = 0;
	height = 0;
	blocks = lf_dfu_load_blocks(self->vfs, job->archive, job->record, job->frame, job->map,
	                            &format, &width, &height);
	if (blocks == NULL) {
		g_hash_table_remove(self->stream_jobs, &job->key);
		*pending = FALSE;
		return NULL;
	}
	large = (guint64)width * (guint64)height >= STREAM_LARGE_TEXELS;
	return stream_apply_blocks(self, job, blocks, format, width, height, large, pending, error);
}

/*
 * stream_take:
 * The replacement, if it is DXT or BC7 and a window can upload it.
 * *pending is TRUE when the caller should draw @job's provisional (or
 * nothing, for a material map) and ask again.  NULL with *pending FALSE
 * means there is no compressed replacement: the caller uses RGBA.
 */
static GrlTexture *
stream_take(
	LfAssets        *self,
	guint64          key,
	guint            archive,
	guint            record,
	guint            frame,
	gboolean         cutout,
	LfDfuTextureMap  map,
	gboolean         albedo,
	gboolean        *pending,
	GError         **error
){
	g_autoptr(GBytes) blocks = NULL;
	StreamJob *job;
	gint format;
	guint width;
	guint height;
	gboolean large;

	*pending = FALSE;
	if (!IsWindowReady())
		return NULL;

	job = (StreamJob *)g_hash_table_lookup(self->stream_jobs, &key);
	if (job != NULL)
		return stream_promote(self, job, pending, error);

	width = 0;
	height = 0;
	if (!lf_dfu_texture_size(self->vfs, archive, record, frame, map, &width, &height))
		return NULL;
	large = (guint64)width * (guint64)height >= STREAM_LARGE_TEXELS;
	/* a small image flips or decodes on the caller, as it always has;
	 * trying the flip first reads the blocks twice when it cannot */
	if (!large)
		return NULL;
	if (large && self->stream_starts == 0) {
		job = stream_job_new(self, key, archive, record, frame, cutout, map, albedo);
		job->width = width;
		job->height = height;
		stream_ensure_provisional(self, job);
		*pending = TRUE;
		return job->provisional;
	}
	if (large && self->stream_starts > 0)
		self->stream_starts--;

	format = 0;
	blocks = lf_dfu_load_blocks(self->vfs, archive, record, frame, map, &format, &width, &height);
	if (blocks == NULL)
		return NULL;
	job = stream_job_new(self, key, archive, record, frame, cutout, map, albedo);
	return stream_apply_blocks(self, job, blocks, format, width, height, large, pending, error);
}

void
lf_assets_texture_stream_tick(LfAssets *self)
{
	g_return_if_fail(LF_IS_ASSETS(self));

	self->stream_starts = STREAM_STARTS;
	self->stream_uploaded = 0;
	self->stream_uploaded_any = FALSE;
}

gboolean
lf_assets_texture_is_pending(
	LfAssets *self,
	guint     archive,
	guint     record,
	guint     frame,
	gboolean  cutout
){
	StreamJob *job;
	guint64 key;

	g_return_val_if_fail(LF_IS_ASSETS(self), FALSE);

	key = TEXTURE_KEY(archive, record, frame, cutout);
	job = (StreamJob *)g_hash_table_lookup(self->stream_jobs, &key);
	if (job == NULL)
		return FALSE;
	return stream_job_state(job) != TEX_FAILED;
}

gboolean
lf_assets_material_map_is_pending(
	LfAssets        *self,
	guint            archive,
	guint            record,
	guint            frame,
	LfDfuTextureMap  map
){
	StreamJob *job;
	guint64 key;

	g_return_val_if_fail(LF_IS_ASSETS(self), FALSE);

	key = ((guint64)(map + 1) << 56) | TEXTURE_KEY(archive, record, frame, FALSE);
	job = (StreamJob *)g_hash_table_lookup(self->stream_jobs, &key);
	if (job == NULL)
		return FALSE;
	return stream_job_state(job) != TEX_FAILED;
}


GrlTexture *
lf_assets_get_texture(
	LfAssets  *self,
	guint      archive,
	guint      record,
	guint      frame,
	gboolean   cutout,
	GError   **error
){
	guint64 key;
	GrlTexture *texture;
	g_autoptr(GrlImage) image = NULL;
	guint64 *stored_key;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);

	key = TEXTURE_KEY(archive, record, frame, cutout);
	texture = (GrlTexture *)g_hash_table_lookup(self->textures, &key);
	if (texture != NULL)
		return texture;

	/* a DXT/BC7 replacement uploads compressed, or decodes off this
	 * thread.  A handler of the texture hook still sees the RGBA image,
	 * which is the synchronous path below.  Headless builds have no
	 * window, so they take that path too. */
	if (IsWindowReady() && (self->hooks == NULL ||
	    lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_ASSET_TEXTURE) == 0)) {
		gboolean pending;

		pending = FALSE;
		texture = stream_take(self, key, archive, record, frame, cutout,
		                      LF_DFU_TEXTURE_MAP_ALBEDO, TRUE, &pending, error);
		if (pending || texture != NULL)
			return texture;
		if (error != NULL && *error != NULL)
			return NULL;
	}

	image = lf_assets_load_texture_image(self, archive, record, frame, cutout, error);
	if (image == NULL)
		return NULL;

	texture = grl_texture_new_from_image(image);
	if (texture == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "cannot upload TEXTURE.%03u %u-%u (no graphics context?)",
		            archive, record, frame);
		return NULL;
	}

	/* Daggerfall art is low resolution: keep texels crisp; opaque
	 * surfaces get the configured sampling (mipmapped point by default,
	 * which stops distant ground and walls from shimmering), cut-out
	 * billboards plain point (mipmaps would erode their edges) */
	texture_sampling(self, texture, cutout);

	stored_key = g_new(guint64, 1);
	*stored_key = key;
	g_hash_table_insert(self->textures, stored_key, texture);
	return texture;
}

gboolean
lf_assets_set_texture_filter(
	LfAssets    *self,
	const gchar *filter
){
	guint i;

	g_return_val_if_fail(LF_IS_ASSETS(self), FALSE);
	g_return_val_if_fail(filter != NULL, FALSE);

	for (i = 0; i < G_N_ELEMENTS(filter_names); i++) {
		if (g_ascii_strcasecmp(filter, filter_names[i].name) == 0) {
			self->sampling = filter_names[i].sampling;
			return TRUE;
		}
	}
	return FALSE;
}

const gchar *
lf_assets_get_texture_filter(LfAssets *self)
{
	guint i;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);

	for (i = 0; i < G_N_ELEMENTS(filter_names); i++) {
		if (filter_names[i].sampling == self->sampling)
			return filter_names[i].name;
	}
	return filter_names[0].name;
}

/*
 * lf_assets_is_exterior_window:
 * Port of ClimateSwaps.IsExteriorWindow() (Daggerfall Unity, MIT,
 * Copyright (C) 2009-2023 Daggerfall Workshop).
 */
gboolean
lf_assets_is_exterior_window(
	guint archive,
	guint record
){
	guint set;

	/* spells and lights use normal emission */
	if ((archive >= 375 && archive <= 379) || archive == 210 || archive == 280)
		return FALSE;

	/* special cases before the climate set is normalised away */
	if ((archive == 36 && record == 2) || (archive == 151 && record == 3) ||
	    (archive == 154 && record == 3) || (archive == 351 && record == 3) ||
	    (archive == 171 && record == 2) || (archive == 172 && record == 3) ||
	    (archive == 173 && record == 3))
		return TRUE;

	set = archive % 100;
	switch (set) {
	/* general texture sets: the window is record 3 */
	case 9: case 10: case 12: case 13: case 14: case 15: case 26: case 27:
	case 35: case 36: case 38: case 39: case 42: case 43: case 58: case 59:
	case 61: case 62: case 64: case 65:
		return record == 3;
	/* gable sets are all windows */
	case 75: case 76: case 77:
		return TRUE;
	/* CitySpecA: records 0 and 2 */
	case 79: case 80:
		return record == 0 || record == 2;
	/* CitySpecB: record 0 */
	case 82: case 83:
		return record == 0;
	default:
		return FALSE;
	}
}

GrlImage *
lf_assets_load_window_mask(
	LfAssets  *self,
	guint      archive,
	guint      record,
	guint      frame,
	GError   **error
){
	g_autoptr(LfIndexedImage) indexed = NULL;
	LfTextureFile *file;
	const guint8 *src;
	guint8 *rgba;
	GrlImage *image;
	gsize n;
	gsize i;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);

	/* a pack's _Emission map takes the mask's place */
	image = open_texture_map(self, archive, record, frame, LF_DFU_TEXTURE_MAP_EMISSION, NULL, NULL);
	if (image != NULL)
		return image;

	file = lf_assets_get_texture_file(self, archive, error);
	if (file == NULL)
		return NULL;
	indexed = lf_texture_file_get_frame(file, record, frame, error);
	if (indexed == NULL)
		return NULL;

	/* white glass, black everything else, rows as the texture */
	n = (gsize)lf_indexed_image_get_width(indexed) * lf_indexed_image_get_height(indexed);
	src = (const guint8 *)g_bytes_get_data(lf_indexed_image_get_pixels(indexed), NULL);
	rgba = (guint8 *)g_malloc(n * 4);
	for (i = 0; i < n; i++) {
		guint8 v;

		v = src[i] == WINDOW_INDEX ? 255 : 0;
		rgba[i * 4 + 0] = v;
		rgba[i * 4 + 1] = v;
		rgba[i * 4 + 2] = v;
		rgba[i * 4 + 3] = 255;
	}
	image = grl_image_new_from_pixels((gint)lf_indexed_image_get_width(indexed),
	                                  (gint)lf_indexed_image_get_height(indexed),
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, rgba);
	g_free(rgba);
	return image;
}

GrlTexture *
lf_assets_get_window_emission(
	LfAssets  *self,
	guint      archive,
	guint      record,
	guint      frame,
	GError   **error
){
	g_autoptr(GrlImage) image = NULL;
	GrlTexture *texture;
	guint64 key;
	guint64 *stored_key;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);

	if (!lf_assets_is_exterior_window(archive, record))
		return NULL;

	key = EMISSION_KEY_BIT | TEXTURE_KEY(archive, record, frame, FALSE);
	texture = (GrlTexture *)g_hash_table_lookup(self->textures, &key);
	if (texture != NULL)
		return texture;

	image = lf_assets_load_window_mask(self, archive, record, frame, error);
	if (image == NULL)
		return NULL;
	texture = grl_texture_new_from_image(image);
	if (texture == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "cannot upload the window mask of TEXTURE.%03u %u-%u (no graphics context?)",
		            archive, record, frame);
		return NULL;
	}
	grl_texture_set_filter(texture, GRL_TEXTURE_FILTER_POINT);
	grl_texture_set_wrap(texture, GRL_TEXTURE_WRAP_REPEAT);
	lrg_texture_set_sampling(texture, (LrgTextureSampling)self->sampling);

	stored_key = g_new(guint64, 1);
	*stored_key = key;
	g_hash_table_insert(self->textures, stored_key, texture);
	return texture;
}

GrlTexture *
lf_assets_get_material_map(
	LfAssets         *self,
	guint             archive,
	guint             record,
	guint             frame,
	LfDfuTextureMap   map
){
	g_autoptr(GrlImage) image = NULL;
	GrlTexture *texture;
	guint64 key;
	guint64 *stored_key;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);
	g_return_val_if_fail(map == LF_DFU_TEXTURE_MAP_NORMAL || map == LF_DFU_TEXTURE_MAP_HEIGHT ||
	                     map == LF_DFU_TEXTURE_MAP_METALLIC_GLOSS, NULL);

	/* a miss is cached too (a NULL under the key), the probe walks the VFS.
	 * A compressed map that is still decoding is not a miss: caching NULL
	 * would hide it when the worker finishes. */
	key = ((guint64)(map + 1) << 56) | TEXTURE_KEY(archive, record, frame, FALSE);
	if (g_hash_table_lookup_extended(self->textures, &key, NULL, (gpointer *)&texture))
		return texture;

	if (IsWindowReady()) {
		gboolean pending;

		pending = FALSE;
		texture = stream_take(self, key, archive, record, frame, FALSE, map, FALSE,
		                      &pending, NULL);
		if (pending)
			return NULL;
		if (texture != NULL)
			return texture;
	}

	image = open_texture_map(self, archive, record, frame, map, NULL, NULL);
	texture = NULL;
	if (image != NULL) {
		texture = grl_texture_new_from_image(image);
		if (texture != NULL) {
			grl_texture_set_filter(texture, GRL_TEXTURE_FILTER_BILINEAR);
			grl_texture_set_wrap(texture, GRL_TEXTURE_WRAP_REPEAT);
		}
	}
	stored_key = g_new(guint64, 1);
	*stored_key = key;
	g_hash_table_insert(self->textures, stored_key, texture);
	return texture;
}

/*
 * lf_assets_load_sprite_glow:
 * Daggerfall Unity lights a sprite with an `_Emission` map normally and
 * adds the map on top (TextureReplacement's mobile billboard material:
 * the emission keyword on, EmissionColor white, the map per record and
 * frame).  The billboard batch has no emission slot, so the map becomes
 * an unlit layer drawn over the lit sprite: colour the map's colour
 * divided by its brightest channel, alpha that channel (0 where the map
 * is transparent, as the pack's maps are outside the sprite).  Blended
 * over the lit sprite this gives map + lit x (1 - alpha): the map's
 * light added where it is bright, the lit sprite where it is black.
 */
GrlImage *
lf_assets_load_sprite_glow(
	LfAssets  *self,
	guint      archive,
	guint      record,
	guint      frame,
	GError   **error
){
	g_autoptr(GrlImage) map = NULL;
	const gchar *owner;
	const guint8 *src;
	guint8 *rgba;
	GrlImage *image;
	gsize size;
	gsize n;
	gsize i;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);

	owner = NULL;
	map = open_texture_map(self, archive, record, frame, LF_DFU_TEXTURE_MAP_EMISSION, &owner, error);
	if (map == NULL)
		return NULL;
	n = (gsize)grl_image_get_width(map) * (gsize)grl_image_get_height(map);
	size = 0;
	src = grl_image_get_pixels(map, &size);
	if (src == NULL || size < n * 4) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: no RGBA pixels",
		            owner != NULL ? owner : "emission map");
		return NULL;
	}
	rgba = (guint8 *)g_malloc(n * 4);
	for (i = 0; i < n; i++) {
		guint peak;
		guint c;

		peak = 0;
		if (src[i * 4 + 3] > 0)
			peak = MAX(src[i * 4 + 0], MAX(src[i * 4 + 1], src[i * 4 + 2]));
		for (c = 0; c < 3; c++)
			rgba[i * 4 + c] = peak > 0 ? (guint8)MIN(255u, (src[i * 4 + c] * 255u + peak / 2u) / peak) : 0;
		rgba[i * 4 + 3] = (guint8)peak;
	}
	image = grl_image_new_from_pixels(grl_image_get_width(map), grl_image_get_height(map),
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, rgba);
	g_free(rgba);
	return image;
}

GrlTexture *
lf_assets_get_sprite_glow(
	LfAssets *self,
	guint     archive,
	guint     record,
	guint     frame
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GrlImage) image = NULL;
	GrlTexture *texture;
	guint64 key;
	guint64 *stored_key;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);

	/* a miss is cached too: most sprites have no map */
	key = ((guint64)(LF_DFU_TEXTURE_MAP_EMISSION + 1) << 56) | TEXTURE_KEY(archive, record, frame, FALSE);
	if (g_hash_table_lookup_extended(self->textures, &key, NULL, (gpointer *)&texture))
		return texture;
	image = lf_assets_load_sprite_glow(self, archive, record, frame, &error);
	if (image == NULL && error != NULL)
		g_warning("replacements: %s; the sprite is drawn without its glow", error->message);
	texture = image != NULL ? grl_texture_new_from_image(image) : NULL;
	if (texture != NULL) {
		grl_texture_set_filter(texture, GRL_TEXTURE_FILTER_POINT);
		grl_texture_set_wrap(texture, GRL_TEXTURE_WRAP_CLAMP);
		lrg_texture_set_sampling(texture, (LrgTextureSampling)self->sampling);
	}
	stored_key = g_new(guint64, 1);
	*stored_key = key;
	g_hash_table_insert(self->textures, stored_key, texture);
	return texture;
}

LfArch3dFile *
lf_assets_get_arch3d(
	LfAssets  *self,
	GError   **error
){
	g_autofree gchar *path = NULL;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);

	if (self->arch3d != NULL)
		return self->arch3d;

	path = lf_vfs_find_arena2(self->vfs, "ARCH3D.BSA");
	if (path == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "ARCH3D.BSA not found");
		return NULL;
	}
	self->arch3d = lf_arch3d_file_new_from_file(path, error);
	return self->arch3d;
}

LfMesh *
lf_assets_get_mesh(
	LfAssets  *self,
	guint32    model_id,
	GError   **error
){
	g_autoptr(GError) arch_error = NULL;
	g_autoptr(GError) replace_error = NULL;
	g_autoptr(LfMesh) original = NULL;
	g_autofree gchar *climate_key = NULL;
	LfMesh *mesh;
	LfArch3dFile *arch;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);

	/* a model a bundle has climate prefabs for ("<id>_Desert" ...) is
	 * cached per climate (MeshReplacement.MakeModelKey) */
	climate_key = lf_model_registry_dup_climate_key(self->models, model_id);
	if (climate_key != NULL)
		mesh = (LfMesh *)g_hash_table_lookup(self->climate_meshes, climate_key);
	else
		mesh = (LfMesh *)g_hash_table_lookup(self->meshes, GUINT_TO_POINTER(model_id));
	if (mesh != NULL)
		return mesh;

	/* the original first: a replacement keeps it for its layout, and it
	 * is the fallback when the replacement fails to load */
	arch = lf_assets_get_arch3d(self, &arch_error);
	if (arch != NULL)
		original = lf_arch3d_file_get_mesh_by_id(arch, model_id, &arch_error);

	/* a mod's model file wins (docs/mods/models.org) */
	mesh = lf_model_registry_get_replacement(self->models, model_id, original, &replace_error);
	if (mesh == NULL && replace_error != NULL)
		g_warning("assets: replacement for model %u: %s; using the original",
		          model_id, replace_error->message);

	/* then a Daggerfall Unity prefab of a mounted bundle
	 * (MeshReplacement.ImportCustomGameobject), also for ids ARCH3D lacks */
	if (mesh == NULL && replace_error == NULL) {
		mesh = lf_model_registry_get_prefab(self->models, model_id, original, &replace_error);
		if (mesh == NULL && replace_error != NULL)
			g_warning("assets: prefab for model %u: %s; using the original", model_id,
			          replace_error->message);
	}
	if (mesh == NULL)
		mesh = g_steal_pointer(&original);
	if (mesh == NULL) {
		g_propagate_error(error, g_steal_pointer(&arch_error));
		return NULL;
	}

	if (climate_key != NULL)
		g_hash_table_insert(self->climate_meshes, g_steal_pointer(&climate_key), mesh);
	else
		g_hash_table_insert(self->meshes, GUINT_TO_POINTER(model_id), mesh);
	return mesh;
}

gboolean
lf_assets_skip_missing_model(
	LfAssets     *self,
	guint32       model_id,
	const GError *failure
){
	g_return_val_if_fail(LF_IS_ASSETS(self), FALSE);

	if (failure == NULL || !g_error_matches(failure, LF_ERROR, LF_ERROR_NOT_FOUND))
		return FALSE;
	if (!g_hash_table_contains(self->missing_models, GUINT_TO_POINTER(model_id))) {
		g_hash_table_add(self->missing_models, GUINT_TO_POINTER(model_id));
		g_message("assets: model %u: %s; skipped (no mounted bundle has its prefab)", model_id,
		          failure->message);
	}
	return TRUE;
}

void
lf_assets_clear_gpu(LfAssets *self)
{
	g_return_if_fail(LF_IS_ASSETS(self));
	stream_shutdown(self);
	g_hash_table_remove_all(self->textures);
	g_hash_table_remove_all(self->image_textures);
	g_ptr_array_set_size(self->retired, 0);
}

/* the sampling an uploaded texture of the store gets (lf_assets_get_texture()) */
static void
texture_sampling(
	LfAssets   *self,
	GrlTexture *texture,
	gboolean    cutout
){
	grl_texture_set_filter(texture, GRL_TEXTURE_FILTER_POINT);
	grl_texture_set_wrap(texture, GRL_TEXTURE_WRAP_REPEAT);
	if (!cutout)
		lrg_texture_set_sampling(texture, (LrgTextureSampling)self->sampling);
}

guint
lf_assets_reload_textures(LfAssets *self)
{
	g_autoptr(GPtrArray) keys = NULL;
	GHashTableIter iter;
	gpointer key;
	guint replaced;
	guint i;

	g_return_val_if_fail(LF_IS_ASSETS(self), 0);

	/* in-flight decodes belong to the packs that were just replaced */
	stream_shutdown(self);

	/* a file reported broken may be fixed or gone with the new packs,
	 * and custom flats may have gained or lost their images */
	g_hash_table_remove_all(self->broken);
	g_hash_table_remove_all(self->custom_records);
	g_hash_table_remove_all(self->replaced_frames);
	g_hash_table_remove_all(self->custom_counts);
	self->generation++;

	/* the keys first: a resized texture is put back under its key */
	keys = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->textures);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(keys, key);

	replaced = 0;
	for (i = 0; i < keys->len; i++) {
		g_autoptr(GrlImage) image = NULL;
		g_autoptr(GError) error = NULL;
		GrlTexture *texture;
		guint64 k;
		guint archive;
		guint record;
		guint frame;
		gboolean cutout;
		gint width;
		gint height;

		/* --- decode the key's art again, as the layers now stand --- */
		k = *(guint64 *)g_ptr_array_index(keys, i);
		archive = (guint)(k >> 40);
		record = (guint)((k >> 24) & 0xFFFF);
		frame = (guint)((k >> 1) & 0x7FFFFF);
		cutout = (k & 1) != 0;
		texture = (GrlTexture *)g_hash_table_lookup(self->textures, &k);
		if (texture == NULL)
			continue;
		image = lf_assets_load_texture_image(self, archive, record, frame, cutout, &error);
		if (image == NULL) {
			g_warning("assets: reloading TEXTURE.%03u %u-%u: %s", archive, record, frame,
			          error->message);
			continue;
		}
		if (grl_image_get_format(image) != GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)
			grl_image_set_format(image, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);

		/* --- the same size: new pixels in the same GPU texture --- */
		width = grl_texture_get_width(texture);
		height = grl_texture_get_height(texture);
		if (grl_image_get_width(image) == width && grl_image_get_height(image) == height) {
			grl_texture_update(texture, image);
			if (grl_texture_get_mipmaps(texture) > 1)
				grl_texture_gen_mipmaps(texture);
			replaced++;
			continue;
		}

		/* --- another size: what drew the old texture gets the new art at
		 * the old size, later uploads a texture of the new size --- */
		{
			g_autoptr(GrlImage) scaled = grl_image_copy(image);
			GrlTexture *fresh;
			guint64 *stored_key;

			grl_image_resize(scaled, width, height);
			grl_texture_update(texture, scaled);
			if (grl_texture_get_mipmaps(texture) > 1)
				grl_texture_gen_mipmaps(texture);
			replaced++;
			fresh = grl_texture_new_from_image(image);
			if (fresh == NULL)
				continue;
			texture_sampling(self, fresh, cutout);
			g_ptr_array_add(self->retired, g_object_ref(texture));
			stored_key = g_new(guint64, 1);
			*stored_key = k;
			g_hash_table_replace(self->textures, stored_key, fresh);
		}
	}
	g_debug("assets: %u textures reloaded (generation %u)", replaced, self->generation);
	return replaced;
}

guint
lf_assets_get_generation(LfAssets *self)
{
	g_return_val_if_fail(LF_IS_ASSETS(self), 0);
	return self->generation;
}

/* --- U9.3: replacement and added models (docs/mods/models.org) --- */

LfModelRegistry *
lf_assets_get_model_registry(LfAssets *self)
{
	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);
	return self->models;
}

LfMesh *
lf_assets_get_flat_model(
	LfAssets *self,
	guint     archive,
	guint     record
){
	g_autoptr(GError) error = NULL;
	LfMesh *mesh;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);

	mesh = lf_model_registry_get_flat(self->models, archive, record, &error);
	if (mesh == NULL && error != NULL)
		g_warning("assets: model for flat TEXTURE.%03u record %u: %s; drawing the billboard",
		          archive, record, error->message);
	return mesh;
}

LfMesh *
lf_assets_get_named_model(
	LfAssets     *self,
	const gchar  *name,
	GError      **error
){
	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);
	return lf_model_registry_lookup(self->models, name, error);
}

void
lf_assets_clear_models(LfAssets *self)
{
	g_return_if_fail(LF_IS_ASSETS(self));
	g_hash_table_remove_all(self->meshes);
	g_hash_table_remove_all(self->climate_meshes);
	lf_model_registry_clear_cache(self->models);
}

GrlTexture *
lf_assets_get_image_texture(
	LfAssets     *self,
	const gchar  *key,
	GrlImage     *image,
	gboolean      cutout,
	GError      **error
){
	GrlTexture *texture;

	g_return_val_if_fail(LF_IS_ASSETS(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);
	g_return_val_if_fail(GRL_IS_IMAGE(image), NULL);

	texture = (GrlTexture *)g_hash_table_lookup(self->image_textures, key);
	if (texture != NULL)
		return texture;

	texture = grl_texture_new_from_image(image);
	if (texture == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "cannot upload the texture of %s (no graphics context?)", key);
		return NULL;
	}
	/* sampled like the surfaces they sit among; cut-outs stay point
	 * sampled as billboards do, so their edges do not bleed */
	grl_texture_set_wrap(texture, GRL_TEXTURE_WRAP_REPEAT);
	if (cutout)
		grl_texture_set_filter(texture, GRL_TEXTURE_FILTER_POINT);
	else
		lrg_texture_set_sampling(texture, (LrgTextureSampling)self->sampling);
	g_hash_table_insert(self->image_textures, g_strdup(key), texture);
	return texture;
}

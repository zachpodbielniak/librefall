/*
 * lf-dfmod.c - Daggerfall Unity .dfmod bundles as VFS overlay sources
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opening a bundle:
 *   1. the UnityFS container (LfUnityBundle);
 *   2. every serialized file node, through its type trees;
 *   3. the AssetBundle object's m_Container, which maps the asset paths
 *      the mod's author used ("assets/game/mods/x/foo.png") to objects;
 *   4. one LfDfmodAsset per Texture2D, AudioClip, TextAsset, MonoScript
 *      and per other contained object, with the override path it is
 *      exposed at (the naming rules are in docs/mods/dfmod.org);
 *   5. the ModInfo manifest (a TextAsset "<mod>.dfmod.json");
 *   6. the prefab index: the GameObjects of the container by the name
 *      Daggerfall Unity's AssetBundle lookup finds them under (read by
 *      lf-dfmod-prefab.c when a model id asks for one).
 * Nothing is decoded until an asset is read.  contains() and image_size()
 * answer from the catalogue.  load_blocks() copies a DXT or BC7 top mip
 * without decoding it.  load_rgba() decodes a texture to memory.
 * find_file() still decodes and writes the cache PNG, for a caller that
 * wants a file.
 */

#include "librefall.h"
#include "formats/lf-unity-private.h"
#include "mod/lf-dfmod-private.h"

#include <json-glib/json-glib.h>
#include <string.h>
#include <glib/gstdio.h>

/* ------------------------------------------------------------------ */
/* the asset kind enum and the asset record                           */
/* ------------------------------------------------------------------ */

G_DEFINE_ENUM_TYPE(LfDfmodAssetKind, lf_dfmod_asset_kind,
	G_DEFINE_ENUM_VALUE(LF_DFMOD_ASSET_TEXTURE, "texture"),
	G_DEFINE_ENUM_VALUE(LF_DFMOD_ASSET_AUDIO, "audio"),
	G_DEFINE_ENUM_VALUE(LF_DFMOD_ASSET_TEXT, "text"),
	G_DEFINE_ENUM_VALUE(LF_DFMOD_ASSET_MANIFEST, "manifest"),
	G_DEFINE_ENUM_VALUE(LF_DFMOD_ASSET_SCRIPT, "script"),
	G_DEFINE_ENUM_VALUE(LF_DFMOD_ASSET_OTHER, "other"),
	G_DEFINE_ENUM_VALUE(LF_DFMOD_ASSET_PREFAB, "prefab"),
	G_DEFINE_ENUM_VALUE(LF_DFMOD_ASSET_MESH, "mesh"),
	G_DEFINE_ENUM_VALUE(LF_DFMOD_ASSET_MATERIAL, "material"))

struct _LfDfmodAsset {
	gint              ref_count;

	gchar            *name;
	LfDfmodAssetKind  kind;
	gint              class_id;
	gint64            path_id;
	gchar            *container;
	gchar            *vfs_path;
	gchar            *detail;
	gchar            *reason;

	/* private: how to decode it again */
	guint             file_index;     /* into LfDfmod.files */
	gboolean          from_bytes;     /* a TextAsset holding a PNG / sound file */
	gint              tex_format;
	guint             width;
	guint             height;
	gint              slice;          /* gaps G8: a Texture2DArray's layer, -1 otherwise */
	guint             depth;          /* its array's layer count */
};

G_DEFINE_BOXED_TYPE(LfDfmodAsset, lf_dfmod_asset, lf_dfmod_asset_ref, lf_dfmod_asset_unref)

LfDfmodAsset *
lf_dfmod_asset_ref(LfDfmodAsset *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_dfmod_asset_unref(LfDfmodAsset *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->name);
	g_free(self->container);
	g_free(self->vfs_path);
	g_free(self->detail);
	g_free(self->reason);
	g_free(self);
}

const gchar *
lf_dfmod_asset_get_name(LfDfmodAsset *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->name;
}

LfDfmodAssetKind
lf_dfmod_asset_get_kind(LfDfmodAsset *self)
{
	g_return_val_if_fail(self != NULL, LF_DFMOD_ASSET_OTHER);
	return self->kind;
}

gint
lf_dfmod_asset_get_class_id(LfDfmodAsset *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->class_id;
}

gint64
lf_dfmod_asset_get_path_id(LfDfmodAsset *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->path_id;
}

const gchar *
lf_dfmod_asset_get_container(LfDfmodAsset *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->container;
}

const gchar *
lf_dfmod_asset_get_vfs_path(LfDfmodAsset *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->vfs_path;
}

const gchar *
lf_dfmod_asset_get_detail(LfDfmodAsset *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->detail != NULL ? self->detail : "";
}

const gchar *
lf_dfmod_asset_get_reason(LfDfmodAsset *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->reason;
}

/* ------------------------------------------------------------------ */
/* the mod                                                            */
/* ------------------------------------------------------------------ */

struct _LfDfmod {
	GObject           parent_instance;

	gchar            *name;
	gchar            *path;
	gchar            *stamp;      /* identifies this build of the file, for the cache */
	gchar            *cache_dir;
	LfUnityBundle    *bundle;
	GPtrArray        *files;      /* LfUnityAssetFile* */
	GPtrArray        *assets;     /* LfDfmodAsset* */
	GHashTable       *exposed;    /* lower-case vfs path -> LfDfmodAsset* (borrowed) */
	GHashTable       *decode_failed; /* vfs paths that already warned */
	GHashTable       *objects;    /* "file:path id" -> LfDfmodAsset* (borrowed) */
	GHashTable       *prefabs;    /* lower-case prefab name -> LfDfmodAsset* (borrowed) */
	GHashTable       *variants;   /* model ids with a climate / season prefab */
	guint             n_prefabs;

	gboolean          has_manifest;
	gchar            *title;
	gchar            *version;
	gchar            *author;
	gchar            *description;
	gchar            *guid;
	gchar            *dfu_version;
	GStrv             dependencies;
};

static void lf_dfmod_source_init(LfVfsSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfDfmod, lf_dfmod, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_VFS_SOURCE, lf_dfmod_source_init))

static void
lf_dfmod_finalize(GObject *object)
{
	LfDfmod *self;

	self = LF_DFMOD(object);
	g_free(self->name);
	g_free(self->path);
	g_free(self->stamp);
	g_free(self->cache_dir);
	g_clear_object(&self->bundle);
	g_ptr_array_unref(self->files);
	g_ptr_array_unref(self->assets);
	g_hash_table_unref(self->exposed);
	g_hash_table_unref(self->decode_failed);
	g_hash_table_unref(self->objects);
	g_hash_table_unref(self->prefabs);
	g_hash_table_unref(self->variants);
	g_free(self->title);
	g_free(self->version);
	g_free(self->author);
	g_free(self->description);
	g_free(self->guid);
	g_free(self->dfu_version);
	g_strfreev(self->dependencies);

	G_OBJECT_CLASS(lf_dfmod_parent_class)->finalize(object);
}

static void
lf_dfmod_class_init(LfDfmodClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_dfmod_finalize;
	/* dfmod-settings: LfDfmod::setting-changed */
	lf_dfmod_settings_class_init(G_OBJECT_CLASS(klass));
}

static void
lf_dfmod_init(LfDfmod *self)
{
	self->files = g_ptr_array_new_with_free_func((GDestroyNotify)lf_unity_asset_file_free);
	self->assets = g_ptr_array_new_with_free_func((GDestroyNotify)lf_dfmod_asset_unref);
	self->exposed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->decode_failed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->objects = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->prefabs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->variants = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->dependencies = g_new0(gchar *, 1);
}

/* ------------------------------------------------------------------ */
/* naming: Daggerfall Unity's loose-file layout                       */
/* ------------------------------------------------------------------ */

/* the StreamingAssets directories a container path may name, as spelled by DFU */
static const gchar * const known_dirs[] = {
	"Textures", "Sound", "Models", "WorldData", "Quests", "Text", "Books",
	"Factions", "Fonts", "SoundFonts", NULL
};

/* a file name made safe as one path component */
static gchar *
safe_component(const gchar *s)
{
	GString *out;
	const gchar *p;

	out = g_string_new(NULL);
	for (p = s; *p != '\0'; p++) {
		if (*p == '/' || *p == '\\' || *p == ':' || (guchar)*p < 0x20)
			g_string_append_c(out, '_');
		else
			g_string_append_c(out, *p);
	}
	if (out->len == 0 || strcmp(out->str, ".") == 0 || strcmp(out->str, "..") == 0)
		g_string_assign(out, "_");
	return g_string_free(out, FALSE);
}

/* the last extension of @file (lower case, without the dot), or "" */
static gchar *
extension_of(const gchar *file)
{
	const gchar *dot;

	dot = strrchr(file, '.');
	if (dot == NULL || dot == file)
		return g_strdup("");
	return g_ascii_strdown(dot + 1, -1);
}

/* the basename of a '/'-separated container path */
static const gchar *
container_basename(const gchar *container)
{
	const gchar *slash;

	slash = strrchr(container, '/');
	return slash != NULL ? slash + 1 : container;
}

/* where a texture named @base (without ".png") lives in DFU's layout */
static gchar *
texture_path(const gchar *file)
{
	g_autofree gchar *upper = NULL;

	upper = g_ascii_strup(file, -1);
	if (g_str_has_prefix(upper, "TEXTURE."))
		return g_strconcat("Textures/", file, NULL);
	if (strstr(upper, ".IMG") != NULL)
		return g_strconcat("Textures/Img/", file, NULL);
	if (strstr(upper, ".CIF") != NULL || strstr(upper, ".RCI") != NULL)
		return g_strconcat("Textures/CifRci/", file, NULL);
	return g_strconcat("Textures/", file, NULL);
}

/*
 * text_path:
 * A text asset keeps the part of its container path from a known DFU
 * directory on ("assets/game/mods/x/worlddata/a.json" ->
 * "WorldData/a.json"), with @file (its own spelling) as the last part;
 * otherwise CSV files go to Text/ and the rest to the root.
 */
static gchar *
text_path(
	const gchar *container,
	const gchar *file
){
	g_auto(GStrv) parts = NULL;
	guint n;
	guint i;
	guint k;

	if (container != NULL) {
		parts = g_strsplit(container, "/", -1);
		n = g_strv_length(parts);
		for (i = 0; i + 1 < n; i++) {
			for (k = 0; known_dirs[k] != NULL; k++) {
				if (g_ascii_strcasecmp(parts[i], known_dirs[k]) == 0) {
					GString *out;
					guint j;

					out = g_string_new(known_dirs[k]);
					for (j = i + 1; j + 1 < n; j++) {
						g_autofree gchar *safe = NULL;

						if (parts[j][0] == '\0' || strcmp(parts[j], ".") == 0)
							continue;
						safe = safe_component(parts[j]);
						g_string_append_printf(out, "/%s", safe);
					}
					g_string_append_printf(out, "/%s", file);
					return g_string_free(out, FALSE);
				}
			}
		}
	}

	{
		g_autofree gchar *ext = NULL;

		ext = extension_of(file);
		if (strcmp(ext, "csv") == 0)
			return g_strconcat("Text/", file, NULL);
	}
	return g_strdup(file);
}

/* ------------------------------------------------------------------ */
/* cataloguing                                                        */
/* ------------------------------------------------------------------ */

static LfDfmodAsset *
asset_new(
	const gchar         *name,
	const LfUnityObject *object,
	guint                file_index,
	const gchar         *container
){
	LfDfmodAsset *a;

	a = g_new0(LfDfmodAsset, 1);
	a->ref_count = 1;
	a->name = g_strdup(name != NULL ? name : "");
	a->class_id = object->class_id;
	a->path_id = object->path_id;
	a->file_index = file_index;
	a->container = g_strdup(container);
	a->kind = LF_DFMOD_ASSET_OTHER;
	a->slice = -1;
	return a;
}

/* the m_Container map: path id -> container path (this file only) */
static GHashTable *
read_container(
	LfUnityAssetFile *file
){
	GHashTable *map;
	guint i;

	map = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
	for (i = 0; i < file->objects->len; i++) {
		const LfUnityObject *o;
		g_autoptr(LfUnityValue) v = NULL;
		g_autoptr(GError) error = NULL;
		LfUnityValue *entries;
		guint k;

		o = &g_array_index(file->objects, LfUnityObject, i);
		if (o->class_id != LF_UNITY_CLASS_ASSET_BUNDLE)
			continue;
		v = lf_unity_asset_file_read_object(file, o, &error);
		if (v == NULL) {
			g_debug("dfmod: AssetBundle object unreadable: %s", error->message);
			continue;
		}
		entries = lf_unity_value_get(v, "m_Container");
		if (entries == NULL || entries->kind != LF_UNITY_VALUE_ARRAY)
			continue;
		for (k = 0; k < entries->children->len; k++) {
			LfUnityValue *pair;
			gchar *path;
			gint64 *key;

			pair = (LfUnityValue *)g_ptr_array_index(entries->children, k);
			if (lf_unity_value_get_int(pair, "second/asset/m_FileID", -1) != 0)
				continue;
			path = lf_unity_value_dup_string(pair, "first");
			if (path == NULL)
				continue;
			key = g_new(gint64, 1);
			*key = lf_unity_value_get_int(pair, "second/asset/m_PathID", 0);
			/* the first path wins (Unity lists sub-assets under the same path) */
			if (g_hash_table_contains(map, key)) {
				g_free(key);
				g_free(path);
				continue;
			}
			g_hash_table_insert(map, key, path);
		}
	}
	return map;
}

/* classifies a Texture2D */
static void
classify_texture(
	LfDfmodAsset *a,
	LfUnityValue *v
){
	g_autofree gchar *file = NULL;
	g_autofree gchar *safe = NULL;
	const gchar *format_name;
	gint64 w;
	gint64 h;

	a->kind = LF_DFMOD_ASSET_TEXTURE;
	w = lf_unity_value_get_int(v, "m_Width", 0);
	h = lf_unity_value_get_int(v, "m_Height", 0);
	a->tex_format = (gint)lf_unity_value_get_int(v, "m_TextureFormat", -1);
	a->width = (guint)CLAMP(w, 0, G_MAXUINT);
	a->height = (guint)CLAMP(h, 0, G_MAXUINT);
	format_name = lf_unity_texture_format_name(a->tex_format);
	a->detail = g_strdup_printf("%s %ux%u", format_name != NULL ? format_name : "format",
	                            a->width, a->height);

	if (lf_unity_texture_level_size(a->tex_format, a->width, a->height) == 0) {
		if (a->tex_format == LF_UNITY_TEX_DXT1_CRUNCHED || a->tex_format == LF_UNITY_TEX_DXT5_CRUNCHED)
			a->reason = g_strdup("crunch-compressed textures are not decoded; "
			                     "rebuild the bundle without Crunch Compression");
		else if (format_name == NULL)
			a->reason = g_strdup_printf("texture format %d is not decoded", a->tex_format);
		else
			a->reason = g_strdup_printf("texture size %ux%u is not plausible", a->width, a->height);
		return;
	}

	safe = safe_component(a->name);
	file = g_strconcat(safe, ".png", NULL);
	a->vfs_path = texture_path(file);
}

/*
 * array_format:
 * gaps G8: a Texture2DArray's m_Format is a GraphicsFormat (Unity 2019);
 * the TextureFormat the decoder reads for it, -1 for one it does not.
 */
static gint
array_format(gint64 graphics)
{
	switch (graphics) {
	case 4:   /* R8G8B8A8_SRGB */
	case 8:   /* R8G8B8A8_UNorm */
		return LF_UNITY_TEX_RGBA32;
	case 3:   /* R8G8B8_SRGB */
	case 7:   /* R8G8B8_UNorm */
		return LF_UNITY_TEX_RGB24;
	case 57:  /* B8G8R8A8_SRGB */
	case 59:  /* B8G8R8A8_UNorm */
		return LF_UNITY_TEX_BGRA32;
	case 66:  /* R4G4B4A4_UNormPack16 */
		return LF_UNITY_TEX_RGBA4444;
	case 68:  /* R5G6B5_UNormPack16 */
		return LF_UNITY_TEX_RGB565;
	case 96:  /* RGBA_DXT1_SRGB */
	case 97:  /* RGBA_DXT1_UNorm */
		return LF_UNITY_TEX_DXT1;
	case 100: /* RGBA_DXT5_SRGB */
	case 101: /* RGBA_DXT5_UNorm */
		return LF_UNITY_TEX_DXT5;
	case 108: /* RGBA_BC7_SRGB */
	case 109: /* RGBA_BC7_UNorm */
		return LF_UNITY_TEX_BC7;
	default:
		return -1;
	}
}

/*
 * classify_texture_array:
 * gaps G8: Daggerfall Unity's terrain and model texture arrays
 * (TextureReplacement.GetNameTexArray(): "nnn-TexArray", and
 * "nnn-TexArray_Normal" ... for the other maps) are exposed layer by
 * layer as the archive's records, Textures/nnn_r-0[_Map].png, so every
 * consumer of single textures finds them.  Returns the layers as new
 * assets (the array itself stays listed with its detail); NULL when the
 * name or the format is not one.
 */
static GPtrArray *
classify_texture_array(
	LfDfmodAsset        *a,
	LfUnityValue        *v,
	const LfUnityObject *object
){
	g_autoptr(GPtrArray) layers = NULL;
	const gchar *suffix;
	gchar *end;
	guint64 archive;
	gint64 graphics;
	gint64 depth;
	gint format;
	guint w;
	guint h;
	guint r;

	a->kind = LF_DFMOD_ASSET_OTHER;
	w = (guint)CLAMP(lf_unity_value_get_int(v, "m_Width", 0), 0, G_MAXINT);
	h = (guint)CLAMP(lf_unity_value_get_int(v, "m_Height", 0), 0, G_MAXINT);
	depth = lf_unity_value_get_int(v, "m_Depth", 0);
	graphics = lf_unity_value_get_int(v, "m_Format", -1);
	format = array_format(graphics);
	a->detail = g_strdup_printf("texture array %ux%u x %" G_GINT64_FORMAT, w, h, depth);

	/* "nnn-TexArray" [ "_Map" ] */
	end = NULL;
	archive = g_ascii_strtoull(a->name, &end, 10);
	if (end == a->name || end == NULL || g_ascii_strncasecmp(end, "-TexArray", 9) != 0 ||
	    archive > 999) {
		a->reason = g_strdup("texture arrays are read when named nnn-TexArray (Daggerfall "
		                     "Unity's GetNameTexArray())");
		return NULL;
	}
	suffix = end + 9;
	if (*suffix != '\0' && *suffix != '_') {
		a->reason = g_strdup_printf("%s is not a texture array name", a->name);
		return NULL;
	}
	if (format < 0 || depth <= 0 || depth > 512 ||
	    lf_unity_texture_level_size(format, w, h) == 0) {
		a->reason = g_strdup_printf("texture array format %" G_GINT64_FORMAT " (%ux%u x %"
		                            G_GINT64_FORMAT ") is not decoded", graphics, w, h, depth);
		return NULL;
	}

	layers = g_ptr_array_new_with_free_func((GDestroyNotify)lf_dfmod_asset_unref);
	for (r = 0; r < (guint)depth; r++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *file = NULL;
		LfDfmodAsset *layer;

		name = g_strdup_printf("%03u_%u-0%s", (guint)archive, r, suffix);
		file = g_strconcat(name, ".png", NULL);
		layer = asset_new(name, object, a->file_index, a->container);
		layer->kind = LF_DFMOD_ASSET_TEXTURE;
		layer->tex_format = format;
		layer->width = w;
		layer->height = h;
		layer->slice = (gint)r;
		layer->depth = (guint)depth;
		layer->detail = g_strdup_printf("layer %u of %s", r, a->name);
		layer->vfs_path = g_strconcat("Textures/", file, NULL);
		g_ptr_array_add(layers, layer);
	}
	return (GPtrArray *)g_steal_pointer(&layers);
}

/* classifies an AudioClip; peeks its FSB5 codec through @self's bundle */
static void
classify_audio(
	LfDfmod      *self,
	LfDfmodAsset *a,
	LfUnityValue *v
){
	g_autofree gchar *source = NULL;
	g_autofree gchar *safe = NULL;
	g_autoptr(GBytes) head = NULL;
	gint64 offset;
	gint64 size;
	gint node;
	guint32 codec;
	const guint8 *p;
	gsize n;

	a->kind = LF_DFMOD_ASSET_AUDIO;
	source = lf_unity_value_dup_string(v, "m_Resource/m_Source");
	offset = lf_unity_value_get_int(v, "m_Resource/m_Offset", 0);
	size = lf_unity_value_get_int(v, "m_Resource/m_Size", 0);
	a->detail = g_strdup_printf("%" G_GINT64_FORMAT " ch %" G_GINT64_FORMAT " Hz",
	                            lf_unity_value_get_int(v, "m_Channels", 0),
	                            lf_unity_value_get_int(v, "m_Frequency", 0));

	if (source == NULL || source[0] == '\0' || size <= 0) {
		a->reason = g_strdup("the clip has no streamed resource (Unity 4 style "
		                     "embedded audio is not read)");
		return;
	}
	node = lf_unity_bundle_find_node(self->bundle, source);
	if (node < 0) {
		a->reason = g_strdup_printf("resource %s is not in the bundle", source);
		return;
	}
	head = lf_unity_bundle_read_node_range(self->bundle, (guint)node, (guint64)offset,
	                                       (guint64)MIN(size, 0x40), NULL);
	p = head != NULL ? (const guint8 *)g_bytes_get_data(head, &n) : NULL;
	if (p == NULL || n < 0x1c || memcmp(p, "FSB5", 4) != 0) {
		a->reason = g_strdup("the clip's resource is not an FSB5 bank");
		return;
	}
	codec = (guint32)p[0x18] | ((guint32)p[0x19] << 8) | ((guint32)p[0x1a] << 16) |
	        ((guint32)p[0x1b] << 24);
	g_free(a->detail);
	a->detail = g_strdup_printf("%s %" G_GINT64_FORMAT " ch %" G_GINT64_FORMAT " Hz",
	                            lf_fsb5_codec_name(codec),
	                            lf_unity_value_get_int(v, "m_Channels", 0),
	                            lf_unity_value_get_int(v, "m_Frequency", 0));

	safe = safe_component(a->name);
	if (codec >= LF_FSB5_PCM8 && codec <= LF_FSB5_PCMFLOAT) {
		g_autofree gchar *file = g_strconcat(safe, ".wav", NULL);

		a->vfs_path = g_strconcat("Sound/", file, NULL);
	} else if (codec == LF_FSB5_MPEG) {
		g_autofree gchar *file = g_strconcat(safe, ".mp3", NULL);

		a->vfs_path = g_strconcat("Sound/", file, NULL);
	} else if (codec >= LF_FSB5_GCADPCM && codec <= LF_FSB5_HEVAG) {
		/* gaps G8: the ADPCM codecs are decoded to PCM WAV */
		g_autofree gchar *file = g_strconcat(safe, ".wav", NULL);

		a->vfs_path = g_strconcat("Sound/", file, NULL);
	} else if (codec == LF_FSB5_VORBIS) {
		g_autoptr(GBytes) headers = NULL;
		g_autofree gchar *setup = NULL;

		/* gaps G8: rebuilt when the setup header FMOD names is at hand */
		headers = lf_unity_bundle_read_node_range(self->bundle, (guint)node, (guint64)offset,
		                                          (guint64)MIN(size, 0x1000), NULL);
		if (headers != NULL)
			setup = lf_fsb5_vorbis_setup_path((const guint8 *)g_bytes_get_data(headers, NULL),
			                                  g_bytes_get_size(headers));
		if (setup != NULL && g_file_test(setup, G_FILE_TEST_IS_REGULAR)) {
			g_autofree gchar *file = g_strconcat(safe, ".wav", NULL);

			a->vfs_path = g_strconcat("Sound/", file, NULL);
		} else {
			a->reason = g_strdup_printf("Vorbis AudioClips are rebuilt with the Vorbis setup header "
			                            "FMOD strips (it keeps the header's CRC); %s is not there "
			                            "(dfmod.vorbis-setups); import the clip as PCM or ship it "
			                            "as a loose file",
			                            setup != NULL ? setup : "the clip's VORBISDATA chunk");
		}
	} else {
		a->reason = g_strdup_printf("AudioClip codec %s is not extracted", lf_fsb5_codec_name(codec));
	}
}

/* whether a container path runs through a Textures directory */
static gboolean
container_in_textures(const gchar *container)
{
	g_auto(GStrv) parts = NULL;
	guint i;

	if (container == NULL)
		return FALSE;
	parts = g_strsplit(container, "/", -1);
	for (i = 0; parts[i] != NULL && parts[i + 1] != NULL; i++) {
		if (g_ascii_strcasecmp(parts[i], "Textures") == 0)
			return TRUE;
	}
	return FALSE;
}

/* "<archive>_<record>-<frame>..." (TextureReplacement.GetName) */
static gboolean
looks_like_texture_name(const gchar *file)
{
	const gchar *p;

	p = file;
	if (!g_ascii_isdigit(*p))
		return FALSE;
	while (g_ascii_isdigit(*p))
		p++;
	if (*p++ != '_' || !g_ascii_isdigit(*p))
		return FALSE;
	while (g_ascii_isdigit(*p))
		p++;
	if (*p++ != '-' || !g_ascii_isdigit(*p))
		return FALSE;
	return TRUE;
}

/* classifies a TextAsset by its container name */
static void
classify_text(
	LfDfmodAsset *a,
	LfUnityValue *v
){
	g_autofree gchar *file = NULL;
	g_autofree gchar *ext = NULL;
	g_autofree gchar *lower = NULL;
	g_autofree gchar *safe = NULL;
	GBytes *script;
	gsize size;

	script = lf_unity_value_get_bytes(v, "m_Script");
	size = script != NULL ? g_bytes_get_size(script) : 0;
	a->detail = g_strdup_printf("%" G_GSIZE_FORMAT " bytes", size);
	a->kind = LF_DFMOD_ASSET_TEXT;

	/*
	 * the file name: m_Name lacks the last extension, the container has
	 * it; ".bytes" (Unity's raw-data TextAsset suffix) is dropped, the
	 * name then carries the real one ("song.ogg.bytes" is "song.ogg")
	 */
	safe = safe_component(a->name);
	ext = a->container != NULL ? extension_of(container_basename(a->container)) : g_strdup("txt");
	if (strcmp(ext, "bytes") == 0 || ext[0] == '\0')
		file = g_strdup(safe);
	else
		file = g_strconcat(safe, ".", ext, NULL);
	g_free(ext);
	ext = extension_of(file);
	lower = g_ascii_strdown(file, -1);

	if (g_str_has_suffix(lower, ".dfmod.json")) {
		a->kind = LF_DFMOD_ASSET_MANIFEST;
		return;
	}
	if (strcmp(ext, "cs") == 0 || strcmp(ext, "dll") == 0 || g_str_has_suffix(lower, ".cs.txt")) {
		a->kind = LF_DFMOD_ASSET_SCRIPT;
		a->reason = g_strdup("C# mod code is not run by librefall");
		return;
	}
	if (strcmp(ext, "png") == 0 || strcmp(ext, "jpg") == 0 || strcmp(ext, "jpeg") == 0) {
		a->kind = LF_DFMOD_ASSET_TEXTURE;
		a->from_bytes = TRUE;
		a->vfs_path = texture_path(file);
		return;
	}
	if (strcmp(ext, "wav") == 0 || strcmp(ext, "ogg") == 0 || strcmp(ext, "mp3") == 0) {
		a->kind = LF_DFMOD_ASSET_AUDIO;
		a->from_bytes = TRUE;
		a->vfs_path = g_strconcat("Sound/", file, NULL);
		return;
	}
	/*
	 * a billboard or image sidecar (XMLManager.TryReadXml): Daggerfall
	 * Unity asks a bundle for "<name>.xml" by name alone, so one kept in
	 * a folder of its own (Textures/<enemy>/1611_1-0.xml) is found as
	 * Textures/1611_1-0.xml, where the loose lookups read it
	 */
	if (strcmp(ext, "xml") == 0 && (looks_like_texture_name(file) || container_in_textures(a->container))) {
		a->vfs_path = texture_path(file);
		return;
	}
	a->vfs_path = text_path(a->container, file);
}

/* ModInfo: the members DFU's ModInfo class defines */
static void
parse_manifest(
	LfDfmod      *self,
	GBytes       *json
){
	g_autoptr(JsonParser) parser = NULL;
	g_autoptr(GError) error = NULL;
	JsonNode *root;
	JsonObject *obj;
	const gchar *data;
	gsize n;
	GPtrArray *deps;

	if (json == NULL)
		return;
	data = (const gchar *)g_bytes_get_data(json, &n);
	parser = json_parser_new();
	/* a UTF-8 byte order mark is common in files saved by Windows editors */
	if (n >= 3 && (guchar)data[0] == 0xef && (guchar)data[1] == 0xbb && (guchar)data[2] == 0xbf) {
		data += 3;
		n -= 3;
	}
	if (!json_parser_load_from_data(parser, data, (gssize)n, &error)) {
		g_debug("dfmod %s: unreadable ModInfo: %s", self->name, error->message);
		return;
	}
	root = json_parser_get_root(parser);
	if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
		return;
	obj = json_node_get_object(root);

#define TAKE(field, member) \
	do { \
		if (json_object_has_member(obj, member) && \
		    JSON_NODE_HOLDS_VALUE(json_object_get_member(obj, member))) { \
			g_free(self->field); \
			self->field = g_strdup(json_object_get_string_member(obj, member)); \
		} \
	} while (0)
	TAKE(title, "ModTitle");
	TAKE(version, "ModVersion");
	TAKE(author, "ModAuthor");
	TAKE(description, "ModDescription");
	TAKE(guid, "GUID");
	TAKE(dfu_version, "DFUnity_Version");
#undef TAKE

	deps = g_ptr_array_new();
	if (json_object_has_member(obj, "Dependencies") &&
	    JSON_NODE_HOLDS_ARRAY(json_object_get_member(obj, "Dependencies"))) {
		JsonArray *array;
		guint i;

		array = json_object_get_array_member(obj, "Dependencies");
		for (i = 0; i < json_array_get_length(array); i++) {
			JsonNode *e;

			e = json_array_get_element(array, i);
			if (JSON_NODE_HOLDS_OBJECT(e) &&
			    json_object_has_member(json_node_get_object(e), "Name"))
				g_ptr_array_add(deps, g_strdup(json_object_get_string_member(
					json_node_get_object(e), "Name")));
		}
	}
	g_ptr_array_add(deps, NULL);
	g_strfreev(self->dependencies);
	self->dependencies = (GStrv)g_ptr_array_free(deps, FALSE);
	self->has_manifest = TRUE;
}

/* the name AssetBundle.Contains() finds a container asset under: its
 * file name without extension, lower case (else its m_Name) */
static gchar *
prefab_key(const LfDfmodAsset *a)
{
	g_autofree gchar *base = NULL;
	gchar *dot;

	if (a->container == NULL)
		return g_utf8_strdown(a->name, -1);
	base = g_strdup(container_basename(a->container));
	dot = strrchr(base, '.');
	if (dot != NULL && dot != base)
		*dot = '\0';
	return g_utf8_strdown(base, -1);
}

/*
 * classify_prefab:
 * A GameObject of the container: indexed under its name (a ".prefab"
 * wins over an imported model file of the same name, which has no
 * components of its own), and described by what MeshReplacement does
 * with the name (lf_dfmod_prefab_name_model()).
 */
static void
classify_prefab(
	LfDfmod      *self,
	LfDfmodAsset *a
){
	g_autofree gchar *key = NULL;
	LfDfmodAsset *existing;
	const gchar *variant;
	gboolean billboard;
	guint32 model;

	a->kind = LF_DFMOD_ASSET_PREFAB;
	self->n_prefabs++;
	key = prefab_key(a);
	model = lf_dfmod_prefab_name_model(key, &variant, &billboard);
	if (model != 0 && variant != NULL)
		g_hash_table_add(self->variants, GUINT_TO_POINTER(model));
	if (model != 0)
		a->detail = g_strdup_printf("prefab for model %u", model);
	else
		a->detail = g_strdup("prefab");
	if (billboard)
		a->reason = g_strdup("billboard prefabs (<archive>_<record>) are not drawn by librefall");
	else if (model == 0)
		a->reason = g_strdup("not named after a model id; only the mod's own scripts place it");

	existing = (LfDfmodAsset *)g_hash_table_lookup(self->prefabs, key);
	if (existing != NULL &&
	    (existing->container == NULL || g_str_has_suffix(existing->container, ".prefab") ||
	     a->container == NULL || !g_str_has_suffix(a->container, ".prefab")))
		return;
	g_hash_table_replace(self->prefabs, g_steal_pointer(&key), a);
}

/* catalogues every interesting object of serialized file @index */
static void
catalogue_file(
	LfDfmod *self,
	guint    index
){
	LfUnityAssetFile *file;
	g_autoptr(GHashTable) container = NULL;
	guint i;

	file = (LfUnityAssetFile *)g_ptr_array_index(self->files, index);
	container = read_container(file);

	for (i = 0; i < file->objects->len; i++) {
		const LfUnityObject *o;
		g_autoptr(LfUnityValue) v = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *name = NULL;
		const gchar *path;
		LfDfmodAsset *a;
		GPtrArray *layers;
		gboolean decoded;

		layers = NULL;
		o = &g_array_index(file->objects, LfUnityObject, i);
		path = (const gchar *)g_hash_table_lookup(container, &o->path_id);
		decoded = o->class_id == LF_UNITY_CLASS_TEXTURE2D ||
		          o->class_id == LF_UNITY_CLASS_TEXT_ASSET ||
		          o->class_id == LF_UNITY_CLASS_AUDIO_CLIP ||
		          o->class_id == LF_UNITY_CLASS_MONO_SCRIPT ||
		          o->class_id == LF_UNITY_CLASS_TEXTURE2D_ARRAY;
		/* listed: what we decode, plus whatever the author put in the container */
		if (!decoded && path == NULL)
			continue;

		if (decoded)
			v = lf_unity_asset_file_read_object(file, o, &error);
		else if (o->class_id == LF_UNITY_CLASS_GAME_OBJECT)
			/* m_Name is not a GameObject's first field: read it (small) */
			v = lf_unity_asset_file_read_object(file, o, NULL);
		if (v != NULL)
			name = lf_unity_value_dup_string(v, "m_Name");
		if (name == NULL)
			name = lf_unity_asset_file_peek_name(file, o);
		if (name == NULL && path != NULL) {
			g_autofree gchar *base = g_strdup(container_basename(path));
			gchar *dot = strrchr(base, '.');

			if (dot != NULL && dot != base)
				*dot = '\0';
			name = g_strdup(base);
		}
		a = asset_new(name, o, index, path);

		if (decoded && v == NULL) {
			a->kind = o->class_id == LF_UNITY_CLASS_MONO_SCRIPT ? LF_DFMOD_ASSET_SCRIPT :
			          o->class_id == LF_UNITY_CLASS_TEXTURE2D ? LF_DFMOD_ASSET_TEXTURE :
			          o->class_id == LF_UNITY_CLASS_AUDIO_CLIP ? LF_DFMOD_ASSET_AUDIO :
			          o->class_id == LF_UNITY_CLASS_TEXTURE2D_ARRAY ? LF_DFMOD_ASSET_OTHER :
			          LF_DFMOD_ASSET_TEXT;
			a->reason = g_strdup(error->message);
		} else {
			switch (o->class_id) {
			case LF_UNITY_CLASS_TEXTURE2D:
				classify_texture(a, v);
				break;
			case LF_UNITY_CLASS_AUDIO_CLIP:
				classify_audio(self, a, v);
				break;
			case LF_UNITY_CLASS_TEXTURE2D_ARRAY:
				layers = classify_texture_array(a, v, o);
				break;
			case LF_UNITY_CLASS_TEXT_ASSET:
				classify_text(a, v);
				if (a->kind == LF_DFMOD_ASSET_MANIFEST && !self->has_manifest)
					parse_manifest(self, lf_unity_value_get_bytes(v, "m_Script"));
				break;
			case LF_UNITY_CLASS_MONO_SCRIPT:
				a->kind = LF_DFMOD_ASSET_SCRIPT;
				a->reason = g_strdup("C# mod code is not run by librefall");
				break;
			case LF_UNITY_CLASS_GAME_OBJECT:
				classify_prefab(self, a);
				break;
			case LF_UNITY_CLASS_MESH:
				a->kind = LF_DFMOD_ASSET_MESH;
				a->detail = g_strdup("Mesh");
				break;
			case LF_UNITY_CLASS_MATERIAL:
				a->kind = LF_DFMOD_ASSET_MATERIAL;
				a->detail = g_strdup("Material");
				break;
			default: {
				const gchar *cls;

				cls = lf_unity_class_name(o->class_id);
				a->detail = cls != NULL ? g_strdup(cls) : g_strdup_printf("class %d", o->class_id);
				a->reason = g_strdup_printf("%s assets are not read from bundles",
				                            cls != NULL ? cls : "this class of");
				break;
			}
			}
		}

		/* the first asset at a path wins */
		if (a->vfs_path != NULL) {
			g_autofree gchar *key = g_utf8_strdown(a->vfs_path, -1);

			if (g_hash_table_contains(self->exposed, key)) {
				a->reason = g_strdup_printf("%s is already provided by another asset", a->vfs_path);
				g_clear_pointer(&a->vfs_path, g_free);
			} else {
				g_hash_table_insert(self->exposed, g_steal_pointer(&key), a);
			}
		}
		g_ptr_array_add(self->assets, a);
		g_hash_table_insert(self->objects,
		                    g_strdup_printf("%u:%" G_GINT64_FORMAT, index, o->path_id), a);

		/* gaps G8: a texture array's layers, each at its record's path */
		if (layers != NULL) {
			guint k;

			for (k = 0; k < layers->len; k++) {
				LfDfmodAsset *layer = lf_dfmod_asset_ref(g_ptr_array_index(layers, k));
				g_autofree gchar *key = g_utf8_strdown(layer->vfs_path, -1);

				if (g_hash_table_contains(self->exposed, key)) {
					layer->reason = g_strdup_printf("%s is already provided by another asset",
					                                layer->vfs_path);
					g_clear_pointer(&layer->vfs_path, g_free);
				} else {
					g_hash_table_insert(self->exposed, g_steal_pointer(&key), layer);
				}
				g_ptr_array_add(self->assets, layer);
			}
			g_clear_pointer(&layers, g_ptr_array_unref);
		}
	}
}

/* the default cache: one directory per build of the file */
static void
reset_cache_dir(LfDfmod *self)
{
	g_autofree gchar *leaf = NULL;
	g_autofree gchar *safe = NULL;

	safe = safe_component(self->name);
	leaf = g_strdup_printf("%s-%s", safe, self->stamp);
	g_free(self->cache_dir);
	self->cache_dir = g_build_filename(g_get_user_cache_dir(), "librefall", "dfmod", leaf, NULL);
}

static LfDfmod *
open_bundle(
	LfUnityBundle  *bundle,
	const gchar    *name,
	const gchar    *path,
	const gchar    *stamp,
	GError        **error
){
	g_autoptr(LfDfmod) self = NULL;
	guint serialized;
	guint i;

	self = (LfDfmod *)g_object_new(LF_TYPE_DFMOD, NULL);
	self->bundle = (LfUnityBundle *)g_object_ref(bundle);
	self->name = g_strdup(name);
	self->path = g_strdup(path);
	self->stamp = g_strdup(stamp);
	reset_cache_dir(self);

	serialized = 0;
	for (i = 0; i < lf_unity_bundle_get_node_count(bundle); i++) {
		g_autoptr(GBytes) data = NULL;
		LfUnityAssetFile *file;
		const gchar *node;

		node = lf_unity_bundle_get_node_path(bundle, i);
		if ((lf_unity_bundle_get_node_flags(bundle, i) & LF_UNITY_NODE_SERIALIZED) == 0 ||
		    g_str_has_suffix(node, ".resS") || g_str_has_suffix(node, ".resource"))
			continue;
		data = lf_unity_bundle_read_node(bundle, i, error);
		if (data == NULL)
			return NULL;
		file = lf_unity_asset_file_new(data, error);
		if (file == NULL) {
			g_prefix_error(error, "%s: ", node);
			return NULL;
		}
		g_ptr_array_add(self->files, file);
		serialized++;
	}
	if (serialized == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the bundle holds no serialized file");
		return NULL;
	}

	for (i = 0; i < self->files->len; i++)
		catalogue_file(self, i);
	if (self->title == NULL)
		self->title = g_strdup(self->name);
	/* dfmod-settings: the registry and the player's settings store */
	lf_dfmod_settings_opened(self);
	return (LfDfmod *)g_steal_pointer(&self);
}

/* "foo.dfmod" -> "foo" */
static gchar *
name_from_path(const gchar *path)
{
	g_autofree gchar *base = NULL;
	gsize n;

	base = g_path_get_basename(path);
	n = strlen(base);
	if (n > 6 && g_ascii_strcasecmp(base + n - 6, ".dfmod") == 0)
		base[n - 6] = '\0';
	return g_strdup(base);
}

LfDfmod *
lf_dfmod_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(LfUnityBundle) bundle = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *stamp = NULL;
	GStatBuf st;
	LfDfmod *mod;

	g_return_val_if_fail(path != NULL, NULL);

	if (g_stat(path, &st) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no such file", path);
		return NULL;
	}
	bundle = lf_unity_bundle_new_from_file(path, error);
	if (bundle == NULL)
		return NULL;
	name = name_from_path(path);
	stamp = g_strdup_printf("%" G_GINT64_MODIFIER "x-%" G_GINT64_MODIFIER "x",
	                        (gint64)st.st_size, (gint64)st.st_mtime);
	mod = open_bundle(bundle, name, path, stamp, error);
	if (mod == NULL)
		g_prefix_error(error, "%s: ", path);
	return mod;
}

LfDfmod *
lf_dfmod_new_from_bytes(
	GBytes       *data,
	const gchar  *name,
	GError      **error
){
	g_autoptr(LfUnityBundle) bundle = NULL;
	g_autofree gchar *stamp = NULL;

	g_return_val_if_fail(data != NULL, NULL);
	g_return_val_if_fail(name != NULL, NULL);

	bundle = lf_unity_bundle_new_from_bytes(data, error);
	if (bundle == NULL)
		return NULL;
	stamp = g_compute_checksum_for_bytes(G_CHECKSUM_SHA1, data);
	return open_bundle(bundle, name, NULL, stamp, error);
}

const gchar *
lf_dfmod_get_name(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return self->name;
}

const gchar *
lf_dfmod_get_path(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return self->path;
}

LfUnityBundle *
lf_dfmod_get_bundle(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return self->bundle;
}

gboolean
lf_dfmod_has_manifest(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), FALSE);
	return self->has_manifest;
}

const gchar *
lf_dfmod_get_title(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return self->title;
}

const gchar *
lf_dfmod_get_version(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return self->version;
}

const gchar *
lf_dfmod_get_author(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return self->author;
}

const gchar *
lf_dfmod_get_description(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return self->description;
}

const gchar *
lf_dfmod_get_guid(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return self->guid;
}

/* the biomes bundle's ModInfo GUID (behaviour reference only; docs/licenses.org) */
#define WOD_BIOMES_GUID "3b4319ac-34bb-411d-aa2c-d52b7b9eb69d"

static gboolean
text_is(
	const gchar *value,
	const gchar *want
){
	return value != NULL && g_ascii_strcasecmp(value, want) == 0;
}

gboolean
lf_dfmod_is_fixed_desert_architecture(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), FALSE);

	if (text_is(self->title, "Fixed Desert Architecture"))
		return TRUE;
	return text_is(self->name, "fixed desert architecture") ||
	       text_is(self->name, "fixed-desert-architecture");
}

gboolean
lf_dfmod_is_wod_biomes(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), FALSE);

	if (text_is(self->guid, WOD_BIOMES_GUID))
		return TRUE;
	return text_is(self->title, "World of Daggerfall - Biomes");
}

gboolean
lf_dfmod_is_rosy(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), FALSE);

	if (text_is(self->title, "DIEP - Rosy's Resources"))
		return TRUE;
	return text_is(self->name, "rosys-resources") ||
	       text_is(self->name, "diep - rosy's resources");
}

const gchar *
lf_dfmod_get_dfu_version(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return self->dfu_version;
}

const gchar * const *
lf_dfmod_get_dependencies(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return (const gchar * const *)self->dependencies;
}

GPtrArray *
lf_dfmod_get_assets(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return self->assets;
}

guint
lf_dfmod_get_exposed_count(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), 0);
	return g_hash_table_size(self->exposed);
}

LfDfmodAsset *
lf_dfmod_find_asset(
	LfDfmod     *self,
	const gchar *vfs_path
){
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	g_return_val_if_fail(vfs_path != NULL, NULL);

	key = g_utf8_strdown(vfs_path, -1);
	return (LfDfmodAsset *)g_hash_table_lookup(self->exposed, key);
}

LfDfmodAsset *
lf_dfmod_find_asset_by_name(
	LfDfmod     *self,
	const gchar *name
){
	guint i;

	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	for (i = 0; i < self->assets->len; i++) {
		LfDfmodAsset *a;

		a = (LfDfmodAsset *)g_ptr_array_index(self->assets, i);
		if (g_ascii_strcasecmp(a->name, name) == 0)
			return a;
	}
	return NULL;
}

LfDfmodAsset *
lf_dfmod_find_prefab(
	LfDfmod     *self,
	const gchar *name
){
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	key = g_utf8_strdown(name, -1);
	return (LfDfmodAsset *)g_hash_table_lookup(self->prefabs, key);
}

gboolean
lf_dfmod_has_prefab_variant(
	LfDfmod *self,
	guint32  model_id
){
	g_return_val_if_fail(LF_IS_DFMOD(self), FALSE);
	return g_hash_table_contains(self->variants, GUINT_TO_POINTER(model_id));
}

guint
lf_dfmod_get_prefab_count(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), 0);
	return self->n_prefabs;
}

/* --- private: the prefab reader's view of the bundle --- */

guint
lf_dfmod_get_file_count(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), 0);
	return self->files->len;
}

LfUnityAssetFile *
lf_dfmod_get_file(
	LfDfmod *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	if (index >= self->files->len)
		return NULL;
	return (LfUnityAssetFile *)g_ptr_array_index(self->files, index);
}

gint
lf_dfmod_find_file_by_node(
	LfDfmod     *self,
	const gchar *external
){
	const gchar *want;
	guint serialized;
	guint i;

	g_return_val_if_fail(LF_IS_DFMOD(self), -1);
	if (external == NULL)
		return -1;
	/* "archive:/CAB-x/CAB-x" names the node by its last part */
	want = strrchr(external, '/');
	want = want != NULL ? want + 1 : external;

	/* the serialized nodes in the order open_bundle() read them */
	serialized = 0;
	for (i = 0; i < lf_unity_bundle_get_node_count(self->bundle); i++) {
		const gchar *node;

		node = lf_unity_bundle_get_node_path(self->bundle, i);
		if ((lf_unity_bundle_get_node_flags(self->bundle, i) & LF_UNITY_NODE_SERIALIZED) == 0 ||
		    g_str_has_suffix(node, ".resS") || g_str_has_suffix(node, ".resource"))
			continue;
		if (g_ascii_strcasecmp(node, want) == 0)
			return serialized < self->files->len ? (gint)serialized : -1;
		serialized++;
	}
	return -1;
}

guint
lf_dfmod_asset_get_file_index(LfDfmodAsset *asset)
{
	g_return_val_if_fail(asset != NULL, 0);
	return asset->file_index;
}

LfDfmodAsset *
lf_dfmod_find_object_asset(
	LfDfmod *self,
	guint    file_index,
	gint64   path_id
){
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	key = g_strdup_printf("%u:%" G_GINT64_FORMAT, file_index, path_id);
	return (LfDfmodAsset *)g_hash_table_lookup(self->objects, key);
}

/* ------------------------------------------------------------------ */
/* decoding                                                           */
/* ------------------------------------------------------------------ */

/* re-reads @asset's object */
static LfUnityValue *
read_asset(
	LfDfmod       *self,
	LfDfmodAsset  *asset,
	GError       **error
){
	LfUnityAssetFile *file;
	const LfUnityObject *o;

	if (asset->file_index >= self->files->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "asset %s is not from this mod", asset->name);
		return NULL;
	}
	file = (LfUnityAssetFile *)g_ptr_array_index(self->files, asset->file_index);
	o = lf_unity_asset_file_find_object(file, asset->path_id);
	if (o == NULL || o->class_id != asset->class_id) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "asset %s is not from this mod", asset->name);
		return NULL;
	}
	return lf_unity_asset_file_read_object(file, o, error);
}

/* the bytes of a resource reference (m_StreamData / m_Resource) */
static GBytes *
read_resource(
	LfDfmod       *self,
	const gchar   *source,
	gint64         offset,
	gint64         size,
	GError       **error
){
	gint node;

	if (source == NULL || source[0] == '\0' || offset < 0 || size < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "asset has no resource data");
		return NULL;
	}
	node = lf_unity_bundle_find_node(self->bundle, source);
	if (node < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "resource %s is not in the bundle", source);
		return NULL;
	}
	return lf_unity_bundle_read_node_range(self->bundle, (guint)node, (guint64)offset,
	                                       (guint64)size, error);
}

/*
 * read_texture_pixels:
 * The top mip of a Texture2D, still in the bundle's layout (bottom-up).
 * A texture array contributes one layer.  The caller decodes or copies.
 */
static GBytes *
read_texture_pixels(
	LfDfmod       *self,
	LfDfmodAsset  *asset,
	GError       **error
){
	g_autoptr(LfUnityValue) v = NULL;
	g_autoptr(GBytes) pixels = NULL;
	GBytes *inline_data;
	const guint8 *p;
	gsize n;
	gsize level;

	v = read_asset(self, asset, error);
	if (v == NULL)
		return NULL;

	inline_data = lf_unity_value_get_bytes(v, "image data");
	if (inline_data != NULL && g_bytes_get_size(inline_data) > 0) {
		pixels = g_bytes_ref(inline_data);
	} else {
		g_autofree gchar *source = NULL;

		source = lf_unity_value_dup_string(v, "m_StreamData/path");
		pixels = read_resource(self, source, lf_unity_value_get_int(v, "m_StreamData/offset", -1),
		                       lf_unity_value_get_int(v, "m_StreamData/size", -1), error);
		if (pixels == NULL) {
			g_prefix_error(error, "texture %s: ", asset->name);
			return NULL;
		}
	}

	p = (const guint8 *)g_bytes_get_data(pixels, &n);
	if (asset->slice >= 0) {
		gsize layer;

		layer = asset->depth > 0 ? n / asset->depth : 0;
		if (layer == 0 || (gsize)asset->slice * layer + layer > n) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "texture %s: %" G_GSIZE_FORMAT " bytes for %u layers",
			            asset->name, n, asset->depth);
			return NULL;
		}
		p += (gsize)asset->slice * layer;
		n = layer;
	}

	level = lf_unity_texture_level_size(asset->tex_format, asset->width, asset->height);
	if (level == 0 || n < level) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "texture %s: %" G_GSIZE_FORMAT " of %" G_GSIZE_FORMAT " bytes",
		            asset->name, n, level);
		return NULL;
	}
	return g_bytes_new(p, level);
}

GBytes *
lf_dfmod_read_resource(
	LfDfmod      *self,
	const gchar  *source,
	gint64        offset,
	gint64        size,
	GError      **error
){
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return read_resource(self, source, offset, size, error);
}

GBytes *
lf_dfmod_decode_texture(
	LfDfmod       *self,
	LfDfmodAsset  *asset,
	guint         *out_width,
	guint         *out_height,
	GError       **error
){
	g_autoptr(GBytes) pixels = NULL;
	const guint8 *p;
	gsize n;

	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	g_return_val_if_fail(asset != NULL, NULL);

	if (out_width != NULL)
		*out_width = 0;
	if (out_height != NULL)
		*out_height = 0;
	if (asset->kind != LF_DFMOD_ASSET_TEXTURE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s is not a texture", asset->name);
		return NULL;
	}

	/* a PNG / JPEG stored as a TextAsset: graylib decodes it */
	if (asset->from_bytes) {
		g_autoptr(GBytes) file = NULL;
		g_autoptr(GrlImage) image = NULL;
		g_autofree gchar *ext = NULL;
		g_autofree gchar *type = NULL;
		guint8 *rgba;
		gsize size;

		file = lf_dfmod_load_bytes(self, asset, error);
		if (file == NULL)
			return NULL;
		ext = extension_of(asset->vfs_path != NULL ? asset->vfs_path : "x.png");
		type = g_strconcat(".", ext, NULL);
		p = (const guint8 *)g_bytes_get_data(file, &n);
		image = grl_image_new_from_memory(type, p, n);
		if (image == NULL || grl_image_get_width(image) <= 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s is not a readable image", asset->name);
			return NULL;
		}
		rgba = grl_image_get_pixels(image, &size);
		if (rgba == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s is not a readable image", asset->name);
			return NULL;
		}
		if (out_width != NULL)
			*out_width = (guint)grl_image_get_width(image);
		if (out_height != NULL)
			*out_height = (guint)grl_image_get_height(image);
		return g_bytes_new(rgba, size);
	}

	pixels = read_texture_pixels(self, asset, error);
	if (pixels == NULL)
		return NULL;
	p = (const guint8 *)g_bytes_get_data(pixels, &n);
	if (out_width != NULL)
		*out_width = asset->width;
	if (out_height != NULL)
		*out_height = asset->height;
	{
		GBytes *rgba;

		rgba = lf_unity_texture_decode(asset->tex_format, asset->width, asset->height, p, n, error);
		if (rgba == NULL)
			g_prefix_error(error, "texture %s: ", asset->name);
		return rgba;
	}
}

GBytes *
lf_dfmod_load_bytes(
	LfDfmod       *self,
	LfDfmodAsset  *asset,
	GError       **error
){
	g_autoptr(LfUnityValue) v = NULL;

	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	g_return_val_if_fail(asset != NULL, NULL);

	if (asset->kind == LF_DFMOD_ASSET_TEXTURE && !asset->from_bytes) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "texture %s needs decoding (lf_dfmod_decode_texture)", asset->name);
		return NULL;
	}

	v = read_asset(self, asset, error);
	if (v == NULL)
		return NULL;

	switch (asset->class_id) {
	case LF_UNITY_CLASS_TEXT_ASSET: {
		GBytes *script;

		script = lf_unity_value_get_bytes(v, "m_Script");
		if (script == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "text asset %s has no m_Script",
			            asset->name);
			return NULL;
		}
		return g_bytes_ref(script);
	}
	case LF_UNITY_CLASS_AUDIO_CLIP: {
		g_autofree gchar *source = NULL;
		g_autoptr(GBytes) bank = NULL;
		const guint8 *p;
		gsize n;
		GBytes *out;

		source = lf_unity_value_dup_string(v, "m_Resource/m_Source");
		bank = read_resource(self, source, lf_unity_value_get_int(v, "m_Resource/m_Offset", -1),
		                     lf_unity_value_get_int(v, "m_Resource/m_Size", -1), error);
		if (bank == NULL) {
			g_prefix_error(error, "sound %s: ", asset->name);
			return NULL;
		}
		p = (const guint8 *)g_bytes_get_data(bank, &n);
		out = lf_fsb5_extract(p, n, NULL, NULL, error);
		if (out == NULL)
			g_prefix_error(error, "sound %s: ", asset->name);
		return out;
	}
	default:
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s (class %d) has no file form", asset->name, asset->class_id);
		return NULL;
	}
}

gboolean
lf_dfmod_extract(
	LfDfmod       *self,
	LfDfmodAsset  *asset,
	const gchar   *path,
	GError       **error
){
	g_autofree gchar *dir = NULL;

	g_return_val_if_fail(LF_IS_DFMOD(self), FALSE);
	g_return_val_if_fail(asset != NULL, FALSE);
	g_return_val_if_fail(path != NULL, FALSE);

	dir = g_path_get_dirname(path);
	if (g_mkdir_with_parents(dir, 0755) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create %s", dir);
		return FALSE;
	}

	if (asset->kind == LF_DFMOD_ASSET_TEXTURE && !asset->from_bytes) {
		g_autoptr(GBytes) rgba = NULL;
		g_autoptr(GrlImage) image = NULL;
		g_autofree gchar *partial = NULL;
		guint w;
		guint h;

		rgba = lf_dfmod_decode_texture(self, asset, &w, &h, error);
		if (rgba == NULL)
			return FALSE;
		image = grl_image_new_from_pixels((gint)w, (gint)h, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
		                                  (const guint8 *)g_bytes_get_data(rgba, NULL));
		/* written beside, then renamed: a reader never sees half a PNG */
		partial = g_strdup_printf("%s.%d.partial.png", path, (gint)getpid());
		if (image == NULL || !grl_image_export(image, partial)) {
			g_unlink(partial);
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot write %s", path);
			return FALSE;
		}
		if (g_rename(partial, path) != 0) {
			g_unlink(partial);
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot write %s", path);
			return FALSE;
		}
		return TRUE;
	}

	{
		g_autoptr(GBytes) bytes = NULL;
		const gchar *p;
		gsize n;

		bytes = lf_dfmod_load_bytes(self, asset, error);
		if (bytes == NULL)
			return FALSE;
		p = (const gchar *)g_bytes_get_data(bytes, &n);
		return g_file_set_contents(path, p != NULL ? p : "", (gssize)n, error);
	}
}

void
lf_dfmod_set_cache_dir(
	LfDfmod     *self,
	const gchar *directory
){
	g_return_if_fail(LF_IS_DFMOD(self));

	if (directory == NULL) {
		reset_cache_dir(self);
		return;
	}
	g_free(self->cache_dir);
	self->cache_dir = g_strdup(directory);
}

const gchar *
lf_dfmod_get_cache_dir(LfDfmod *self)
{
	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	return self->cache_dir;
}

/* ------------------------------------------------------------------ */
/* LfVfsSource                                                        */
/* ------------------------------------------------------------------ */

static gchar *
lf_dfmod_find_file(
	LfVfsSource *source,
	const gchar *relative
){
	LfDfmod *self;
	LfDfmodAsset *asset;
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	self = LF_DFMOD(source);
	asset = lf_dfmod_find_asset(self, relative);
	if (asset == NULL)
		return NULL;

	path = g_build_filename(self->cache_dir, asset->vfs_path, NULL);
	if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return (gchar *)g_steal_pointer(&path);

	if (!lf_dfmod_extract(self, asset, path, &error)) {
		g_warning("dfmod %s: %s cannot be extracted: %s; using the original",
		          self->name, asset->vfs_path, error->message);
		return NULL;
	}
	g_debug("dfmod %s: extracted %s", self->name, path);
	return (gchar *)g_steal_pointer(&path);
}

static gboolean
lf_dfmod_contains(
	LfVfsSource *source,
	const gchar *relative
){
	return lf_dfmod_find_asset(LF_DFMOD(source), relative) != NULL;
}

static gboolean
lf_dfmod_image_size(
	LfVfsSource *source,
	const gchar *relative,
	guint       *width,
	guint       *height
){
	LfDfmodAsset *asset;

	asset = lf_dfmod_find_asset(LF_DFMOD(source), relative);
	if (asset == NULL || asset->kind != LF_DFMOD_ASSET_TEXTURE)
		return FALSE;
	/* a PNG stored as bytes learns its size when it is decoded */
	if (asset->width == 0 || asset->height == 0)
		return FALSE;
	*width = asset->width;
	*height = asset->height;
	return TRUE;
}

static void
warn_decode_once(
	LfDfmod     *self,
	const gchar *path,
	const gchar *message
){
	if (g_hash_table_contains(self->decode_failed, path))
		return;
	g_warning("dfmod %s: %s cannot be decoded: %s; using the original",
	          self->name, path, message);
	g_hash_table_add(self->decode_failed, g_strdup(path));
}

static GBytes *
lf_dfmod_load_rgba(
	LfVfsSource *source,
	const gchar *relative,
	guint       *width,
	guint       *height,
	GError     **error
){
	LfDfmod *self;
	LfDfmodAsset *asset;
	g_autoptr(GError) local = NULL;
	GBytes *rgba;

	self = LF_DFMOD(source);
	asset = lf_dfmod_find_asset(self, relative);
	if (asset == NULL)
		return NULL;
	if (asset->kind != LF_DFMOD_ASSET_TEXTURE) {
		warn_decode_once(self, asset->vfs_path != NULL ? asset->vfs_path : relative,
		                 "not a texture");
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s is not a texture", asset->name);
		return NULL;
	}

	rgba = lf_dfmod_decode_texture(self, asset, width, height, &local);
	if (rgba == NULL) {
		warn_decode_once(self, asset->vfs_path != NULL ? asset->vfs_path : relative,
		                 local != NULL ? local->message : "no pixels");
		if (error != NULL && local != NULL)
			g_propagate_error(error, (GError *)g_steal_pointer(&local));
		else if (error != NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s has no pixels", asset->name);
		return NULL;
	}
	return rgba;
}

/* compressed top mip, or NULL with no error when RGBA is the path */
static GBytes *
lf_dfmod_load_blocks(
	LfVfsSource *source,
	const gchar *relative,
	gint        *format,
	guint       *width,
	guint       *height
){
	LfDfmod *self;
	LfDfmodAsset *asset;
	g_autoptr(GError) local = NULL;
	g_autoptr(GBytes) pixels = NULL;
	gint code;

	self = LF_DFMOD(source);
	asset = lf_dfmod_find_asset(self, relative);
	if (asset == NULL || asset->kind != LF_DFMOD_ASSET_TEXTURE || asset->from_bytes)
		return NULL;
	if (asset->tex_format == LF_UNITY_TEX_DXT1)
		code = LF_VFS_BLOCKS_DXT1;
	else if (asset->tex_format == LF_UNITY_TEX_DXT5)
		code = LF_VFS_BLOCKS_DXT5;
	else if (asset->tex_format == LF_UNITY_TEX_BC7)
		code = LF_VFS_BLOCKS_BC7;
	else
		return NULL;
	if (asset->width == 0 || asset->height == 0 ||
	    (asset->width & 3u) != 0 || (asset->height & 3u) != 0)
		return NULL;

	pixels = read_texture_pixels(self, asset, &local);
	if (pixels == NULL)
		return NULL;
	*format = code;
	*width = asset->width;
	*height = asset->height;
	return (GBytes *)g_steal_pointer(&pixels);
}

static gchar **
lf_dfmod_list_files(LfVfsSource *source)
{
	LfDfmod *self;
	GPtrArray *out;
	guint i;

	self = LF_DFMOD(source);
	out = g_ptr_array_new();
	for (i = 0; i < self->assets->len; i++) {
		LfDfmodAsset *a;

		a = (LfDfmodAsset *)g_ptr_array_index(self->assets, i);
		if (a->vfs_path != NULL)
			g_ptr_array_add(out, g_strdup(a->vfs_path));
	}
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

static void
lf_dfmod_source_init(LfVfsSourceInterface *iface)
{
	iface->find_file = lf_dfmod_find_file;
	iface->list_files = lf_dfmod_list_files;
	iface->contains = lf_dfmod_contains;
	iface->image_size = lf_dfmod_image_size;
	iface->load_rgba = lf_dfmod_load_rgba;
	iface->load_blocks = lf_dfmod_load_blocks;
}

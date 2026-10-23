/*
 * lf-dfmod.h - Daggerfall Unity .dfmod bundles as VFS overlay sources
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DFMOD_H
#define LF_DFMOD_H

#include <gio/gio.h>
#include "lf-types.h"
#include "formats/lf-unity-bundle.h"
#include "vfs/lf-vfs-source.h"

G_BEGIN_DECLS

/**
 * LfDfmodAssetKind:
 * @LF_DFMOD_ASSET_TEXTURE: a Texture2D (or an image stored as bytes),
 *   exposed as a PNG
 * @LF_DFMOD_ASSET_AUDIO: an AudioClip (or a sound stored as bytes),
 *   exposed as WAV, MP3 or OGG
 * @LF_DFMOD_ASSET_TEXT: a TextAsset (JSON, CSV, TXT, XML ...), exposed
 *   as is
 * @LF_DFMOD_ASSET_MANIFEST: the mod's ModInfo (.dfmod.json)
 * @LF_DFMOD_ASSET_SCRIPT: C# code (MonoScript, .cs or .dll), never run
 * @LF_DFMOD_ASSET_OTHER: anything else (sprites, shaders ...), listed
 *   but not exposed
 * @LF_DFMOD_ASSET_PREFAB: a GameObject (a prefab or an imported model's
 *   root); not exposed as a file, but drawn in place of the model id it
 *   is named after (Daggerfall Unity's MeshReplacement,
 *   docs/mods/models.org)
 * @LF_DFMOD_ASSET_MESH: a Mesh, read when a prefab draws it
 * @LF_DFMOD_ASSET_MATERIAL: a Material, read when a prefab draws it
 *
 * What an asset of a .dfmod bundle is.  The nicks are stable names.
 */
typedef enum {
	LF_DFMOD_ASSET_TEXTURE,
	LF_DFMOD_ASSET_AUDIO,
	LF_DFMOD_ASSET_TEXT,
	LF_DFMOD_ASSET_MANIFEST,
	LF_DFMOD_ASSET_SCRIPT,
	LF_DFMOD_ASSET_OTHER,
	LF_DFMOD_ASSET_PREFAB,
	LF_DFMOD_ASSET_MESH,
	LF_DFMOD_ASSET_MATERIAL
} LfDfmodAssetKind;

GType lf_dfmod_asset_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DFMOD_ASSET_KIND (lf_dfmod_asset_kind_get_type())

/**
 * LfDfmodAsset:
 *
 * One asset of a bundle: its Unity identity (class and path id, the
 * container path the mod's author gave it), what librefall makes of it
 * (kind, the override path it is exposed at, a detail line) and, when it
 * is not exposed, why.  Reference counted; immutable.
 */
typedef struct _LfDfmodAsset LfDfmodAsset;

GType lf_dfmod_asset_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DFMOD_ASSET (lf_dfmod_asset_get_type())

/**
 * lf_dfmod_asset_ref:
 * @self: an #LfDfmodAsset
 *
 * Returns: (transfer full): @self
 */
LfDfmodAsset *
lf_dfmod_asset_ref(LfDfmodAsset *self);

/**
 * lf_dfmod_asset_unref:
 * @self: (transfer full): an #LfDfmodAsset
 */
void
lf_dfmod_asset_unref(LfDfmodAsset *self);

/**
 * lf_dfmod_asset_get_name:
 * @self: an #LfDfmodAsset
 *
 * Returns: (transfer none): the asset's m_Name, e.g. "TEXTURE.210_3-0"
 */
const gchar *
lf_dfmod_asset_get_name(LfDfmodAsset *self);

/**
 * lf_dfmod_asset_get_kind:
 * @self: an #LfDfmodAsset
 *
 * Returns: the kind
 */
LfDfmodAssetKind
lf_dfmod_asset_get_kind(LfDfmodAsset *self);

/**
 * lf_dfmod_asset_get_class_id:
 * @self: an #LfDfmodAsset
 *
 * Returns: the Unity class id (28 Texture2D, 49 TextAsset, 83 AudioClip ...)
 */
gint
lf_dfmod_asset_get_class_id(LfDfmodAsset *self);

/**
 * lf_dfmod_asset_get_path_id:
 * @self: an #LfDfmodAsset
 *
 * Returns: the object's path id inside its serialized file
 */
gint64
lf_dfmod_asset_get_path_id(LfDfmodAsset *self);

/**
 * lf_dfmod_asset_get_container:
 * @self: an #LfDfmodAsset
 *
 * Returns: (transfer none) (nullable): the bundle's container path, e.g.
 *   "assets/game/mods/mymod/textures/texture.210_3-0.png"
 */
const gchar *
lf_dfmod_asset_get_container(LfDfmodAsset *self);

/**
 * lf_dfmod_asset_get_vfs_path:
 * @self: an #LfDfmodAsset
 *
 * Returns: (transfer none) (nullable): the override path the asset is
 *   exposed at, in Daggerfall Unity's loose-file layout (e.g.
 *   "Textures/TEXTURE.210_3-0.png", "Sound/WATER.wav",
 *   "WorldData/location-1.json"), or %NULL when it is not exposed
 */
const gchar *
lf_dfmod_asset_get_vfs_path(LfDfmodAsset *self);

/**
 * lf_dfmod_asset_get_detail:
 * @self: an #LfDfmodAsset
 *
 * Returns: (transfer none): a short description ("DXT5 64x64",
 *   "pcm16 2 ch 22050 Hz", "1834 bytes")
 */
const gchar *
lf_dfmod_asset_get_detail(LfDfmodAsset *self);

/**
 * lf_dfmod_asset_get_reason:
 * @self: an #LfDfmodAsset
 *
 * Returns: (transfer none) (nullable): why the asset is not exposed, or
 *   %NULL when it is
 */
const gchar *
lf_dfmod_asset_get_reason(LfDfmodAsset *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfDfmodAsset, lf_dfmod_asset_unref)

#define LF_TYPE_DFMOD (lf_dfmod_get_type())

G_DECLARE_FINAL_TYPE(LfDfmod, lf_dfmod, LF, DFMOD, GObject)

/**
 * LfDfmod:
 *
 * A Daggerfall Unity mod bundle (.dfmod, a UnityFS asset bundle) opened
 * for its texture, sound, data and prefab assets (prefabs replace models
 * by id through #LfModelRegistry).  Implements #LfVfsSource: once
 * added to an #LfVfs (lf_vfs_add_source()), its assets resolve through
 * lf_vfs_find_override() as if they were loose files in Daggerfall
 * Unity's StreamingAssets layout, so every replacement rule written for
 * loose files applies to bundles too.  An asset is decoded and written
 * to the cache directory the first time it is looked up.  The mod's C#
 * code is never run.  See docs/mods/dfmod.org and
 * docs/formats/dfmod.org.
 */

/**
 * lf_dfmod_new_from_file:
 * @path: a .dfmod file
 * @error: return location for a #GError
 *
 * Opens the bundle, reads its serialized files and catalogues the
 * assets.  A broken bundle fails (%LF_ERROR_INVALID_DATA,
 * %LF_ERROR_UNSUPPORTED, %LF_ERROR_UNKNOWN_VERSION); an asset that
 * cannot be decoded is only listed with its reason.
 *
 * Returns: (transfer full) (nullable): the mod, or %NULL
 */
LfDfmod *
lf_dfmod_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_dfmod_new_from_bytes:
 * @data: a whole .dfmod file
 * @name: the mod's name (its file name without ".dfmod")
 * @error: return location for a #GError
 *
 * As lf_dfmod_new_from_file() for a bundle in memory.
 *
 * Returns: (transfer full) (nullable): the mod, or %NULL
 */
LfDfmod *
lf_dfmod_new_from_bytes(
	GBytes       *data,
	const gchar  *name,
	GError      **error
);

/**
 * lf_dfmod_get_name:
 * @self: an #LfDfmod
 *
 * Returns: (transfer none): the file name without ".dfmod"
 */
const gchar *
lf_dfmod_get_name(LfDfmod *self);

/**
 * lf_dfmod_get_path:
 * @self: an #LfDfmod
 *
 * Returns: (transfer none) (nullable): the file, %NULL for a bundle
 *   opened from memory
 */
const gchar *
lf_dfmod_get_path(LfDfmod *self);

/**
 * lf_dfmod_get_bundle:
 * @self: an #LfDfmod
 *
 * Returns: (transfer none): the UnityFS container
 */
LfUnityBundle *
lf_dfmod_get_bundle(LfDfmod *self);

/**
 * lf_dfmod_has_manifest:
 * @self: an #LfDfmod
 *
 * Returns: whether the bundle carries a readable ModInfo (.dfmod.json)
 */
gboolean
lf_dfmod_has_manifest(LfDfmod *self);

/**
 * lf_dfmod_get_title:
 * @self: an #LfDfmod
 *
 * Returns: (transfer none): ModInfo's ModTitle, or the mod's name
 */
const gchar *
lf_dfmod_get_title(LfDfmod *self);

/**
 * lf_dfmod_get_version:
 * @self: an #LfDfmod
 *
 * Returns: (transfer none) (nullable): ModInfo's ModVersion
 */
const gchar *
lf_dfmod_get_version(LfDfmod *self);

/**
 * lf_dfmod_get_author:
 * @self: an #LfDfmod
 *
 * Returns: (transfer none) (nullable): ModInfo's ModAuthor
 */
const gchar *
lf_dfmod_get_author(LfDfmod *self);

/**
 * lf_dfmod_get_description:
 * @self: an #LfDfmod
 *
 * Returns: (transfer none) (nullable): ModInfo's ModDescription
 */
const gchar *
lf_dfmod_get_description(LfDfmod *self);

/**
 * lf_dfmod_get_guid:
 * @self: an #LfDfmod
 *
 * Returns: (transfer none) (nullable): ModInfo's GUID
 */
const gchar *
lf_dfmod_get_guid(LfDfmod *self);

/**
 * lf_dfmod_is_fixed_desert_architecture:
 * @self: a #LfDfmod
 *
 * Whether @self is Fixed Desert Architecture: its title, or the bundle
 * name the asset store mounts (`fixed desert architecture` or
 * `fixed-desert-architecture`).
 *
 * Returns: %TRUE when it is that pack
 */
gboolean lf_dfmod_is_fixed_desert_architecture(LfDfmod *self);

/**
 * lf_dfmod_is_wod_biomes:
 * @self: a #LfDfmod
 *
 * Whether @self is the World of Daggerfall - Biomes bundle (its GUID
 * `3b4319ac-34bb-411d-aa2c-d52b7b9eb69d`, or that title).  The terrain
 * bundle is not this one.  The packs' rock swaps use it to choose the
 * Hammerfell mountain entry (docs/mods/models.org).
 *
 * Returns: %TRUE when it is that bundle
 */
gboolean lf_dfmod_is_wod_biomes(LfDfmod *self);

/**
 * lf_dfmod_is_rosy:
 * @self: a #LfDfmod
 *
 * Whether @self is DIEP - Rosy's Resources: its title, or the bundle
 * name the asset store mounts (`rosys-resources` or
 * `diep - rosy's resources`).
 *
 * Returns: %TRUE when it is that pack
 */
gboolean lf_dfmod_is_rosy(LfDfmod *self);

/**
 * lf_dfmod_get_dfu_version:
 * @self: an #LfDfmod
 *
 * Returns: (transfer none) (nullable): ModInfo's DFUnity_Version, the
 *   Daggerfall Unity version the mod was built for
 */
const gchar *
lf_dfmod_get_dfu_version(LfDfmod *self);

/**
 * lf_dfmod_get_dependencies:
 * @self: an #LfDfmod
 *
 * Returns: (transfer none) (array zero-terminated=1): the names of the
 *   mods ModInfo's Dependencies lists (possibly empty)
 */
const gchar * const *
lf_dfmod_get_dependencies(LfDfmod *self);

/**
 * lf_dfmod_get_assets:
 * @self: an #LfDfmod
 *
 * Returns: (transfer none) (element-type LfDfmodAsset): every catalogued
 *   asset, in bundle order
 */
GPtrArray *
lf_dfmod_get_assets(LfDfmod *self);

/**
 * lf_dfmod_get_exposed_count:
 * @self: an #LfDfmod
 *
 * Returns: the number of assets with an override path
 */
guint
lf_dfmod_get_exposed_count(LfDfmod *self);

/**
 * lf_dfmod_find_asset:
 * @self: an #LfDfmod
 * @vfs_path: an override path, any case
 *
 * Returns: (transfer none) (nullable): the asset exposed at @vfs_path
 */
LfDfmodAsset *
lf_dfmod_find_asset(
	LfDfmod     *self,
	const gchar *vfs_path
);

/**
 * lf_dfmod_find_asset_by_name:
 * @self: an #LfDfmod
 * @name: an asset name (m_Name), any case
 *
 * Returns: (transfer none) (nullable): the first asset with that name
 */
LfDfmodAsset *
lf_dfmod_find_asset_by_name(
	LfDfmod     *self,
	const gchar *name
);

/**
 * lf_dfmod_find_prefab:
 * @self: an #LfDfmod
 * @name: a prefab name, e.g. "42077" or "41600_Desert", any case
 *
 * The GameObject asset Daggerfall Unity's ModManager.TryGetAsset() finds
 * under @name: one whose container file name without extension (or,
 * outside the container, whose m_Name) is @name, a ".prefab" winning
 * over a model file (".dae", ".fbx" ...) of the same name.  A hash
 * lookup.
 *
 * Returns: (transfer none) (nullable): the prefab asset, or %NULL
 */
LfDfmodAsset *
lf_dfmod_find_prefab(
	LfDfmod     *self,
	const gchar *name
);

/**
 * lf_dfmod_get_prefab_count:
 * @self: an #LfDfmod
 *
 * Returns: the number of prefab assets (%LF_DFMOD_ASSET_PREFAB)
 */
guint
lf_dfmod_get_prefab_count(LfDfmod *self);

/**
 * lf_dfmod_decode_texture:
 * @self: an #LfDfmod
 * @asset: a texture asset of @self
 * @out_width: (out): the width
 * @out_height: (out): the height
 * @error: return location for a #GError
 *
 * Decodes a Texture2D's top mip level (or an embedded PNG / JPEG) to
 * RGBA8, top row first.
 *
 * Returns: (transfer full) (nullable): the pixels
 */
GBytes *
lf_dfmod_decode_texture(
	LfDfmod       *self,
	LfDfmodAsset  *asset,
	guint         *out_width,
	guint         *out_height,
	GError       **error
);

/**
 * lf_dfmod_load_bytes:
 * @self: an #LfDfmod
 * @asset: an asset of @self
 * @error: return location for a #GError
 *
 * The bytes of the file the asset is exposed as: a sound's WAV / MP3 /
 * OGG file, a text asset's contents.  Textures need pixel decoding
 * (lf_dfmod_decode_texture()) except those stored as PNG / JPEG bytes,
 * which are returned as is; other textures fail with
 * %LF_ERROR_UNSUPPORTED.
 *
 * Returns: (transfer full) (nullable): the bytes
 */
GBytes *
lf_dfmod_load_bytes(
	LfDfmod       *self,
	LfDfmodAsset  *asset,
	GError       **error
);

/**
 * lf_dfmod_extract:
 * @self: an #LfDfmod
 * @asset: an asset of @self
 * @path: the file to write (textures become PNG)
 * @error: return location for a #GError
 *
 * Writes the asset as the file it is exposed as, creating parent
 * directories.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_dfmod_extract(
	LfDfmod       *self,
	LfDfmodAsset  *asset,
	const gchar   *path,
	GError       **error
);

/**
 * lf_dfmod_set_cache_dir:
 * @self: an #LfDfmod
 * @directory: (nullable): where looked-up assets are written, %NULL for
 *   the default ($XDG_CACHE_HOME/librefall/dfmod/NAME-SIZE-MTIME)
 */
void
lf_dfmod_set_cache_dir(
	LfDfmod     *self,
	const gchar *directory
);

/**
 * lf_dfmod_get_cache_dir:
 * @self: an #LfDfmod
 *
 * Returns: (transfer none): the cache directory
 */
const gchar *
lf_dfmod_get_cache_dir(LfDfmod *self);

G_END_DECLS

#endif /* LF_DFMOD_H */

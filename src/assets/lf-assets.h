/*
 * lf-assets.h - cached access to Daggerfall assets with mod overrides
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ASSETS_H
#define LF_ASSETS_H

#include <glib-object.h>
#include <graylib.h>
#include "lf-types.h"
#include "vfs/lf-vfs.h"
#include "hooks/lf-hook-bus.h"
#include "formats/lf-palette.h"
#include "formats/lf-texture-file.h"
#include "formats/lf-arch3d-file.h"
#include "assets/lf-model-registry.h"
#include "replace/lf-dfu-loose.h"

G_BEGIN_DECLS

#define LF_TYPE_ASSETS (lf_assets_get_type())

G_DECLARE_FINAL_TYPE(LfAssets, lf_assets, LF, ASSETS, GObject)

/**
 * LfAssets:
 *
 * The single owner of decoded game assets.  Archives open lazily on
 * first use and stay open; decoded models, images and GPU textures are
 * cached by key.
 *
 * Texture loading order for (archive, record, frame):
 *
 * 1. a replacement found through the #LfVfs layers (replacement
 *    packs, then mods): Daggerfall Unity's `Textures/nnn_<record>-<frame>.png`,
 *    `Textures/TEXTURE.nnn_<record>-<frame>.png` or the older
 *    `textures/TEXTURE.nnn/<record>-<frame>.png` (lf_dfu_open_texture());
 *    a bundle decodes in memory, a loose file is the PNG, and an
 *    unreadable image is a warning and the original is used;
 * 2. otherwise the original frame decoded with ART_PAL.COL;
 * 3. then the %LF_HOOK_ASSET_TEXTURE transform hook runs with the
 *    #GrlImage as subject and fields "archive", "record", "frame",
 *    "cutout" and "override", so code can replace or edit it.
 *
 * UV coordinates always use the *original* record size (see
 * lf_assets_get_texture_size()), so replacement textures of any
 * resolution map identically.
 *
 * GPU textures (lf_assets_get_texture()) need a graphics context;
 * everything else works headlessly.
 */

/**
 * lf_assets_new:
 * @vfs: the filesystem to read from
 * @hooks: (nullable): bus for asset hooks; %NULL disables them
 *
 * Returns: (transfer full): a new asset store
 */
LfAssets *
lf_assets_new(
	LfVfs     *vfs,
	LfHookBus *hooks
);

/**
 * lf_assets_get_vfs:
 * @self: an #LfAssets
 *
 * Returns: (transfer none): the filesystem
 */
LfVfs *
lf_assets_get_vfs(LfAssets *self);

/**
 * lf_assets_get_palette:
 * @self: an #LfAssets
 * @error: return location for a #GError
 *
 * Returns: (transfer none) (nullable): ART_PAL.COL
 */
LfPalette *
lf_assets_get_palette(
	LfAssets  *self,
	GError   **error
);

/**
 * lf_assets_get_texture_file:
 * @self: an #LfAssets
 * @archive: TEXTURE archive number
 * @error: return location for a #GError
 *
 * Returns: (transfer none) (nullable): TEXTURE.nnn
 */
LfTextureFile *
lf_assets_get_texture_file(
	LfAssets  *self,
	guint      archive,
	GError   **error
);

/**
 * lf_assets_get_texture_size:
 * @self: an #LfAssets
 * @archive: TEXTURE archive number
 * @record: record index
 * @width: (out): original width in texels
 * @height: (out): original height in texels
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success
 */
gboolean
lf_assets_get_texture_size(
	LfAssets  *self,
	guint      archive,
	guint      record,
	guint     *width,
	guint     *height,
	GError   **error
);

/**
 * lf_assets_get_billboard_size:
 * @self: an #LfAssets
 * @archive: TEXTURE archive number
 * @record: record index
 * @width: (out): width in engine units
 * @height: (out): height in engine units
 * @error: return location for a #GError
 *
 * The world size of a billboard ("flat"): the record size grown by its
 * stored scale, size + (gint)(size * scale / 256) texels, at
 * %LF_WORLD_SCALE units per texel (Daggerfall Unity
 * MeshReader.GetScaledBillboardSize), then multiplied by the
 * `scaleX` / `scaleY` of a Daggerfall Unity sidecar
 * `Textures/nnn_<record>-0.xml` when a pack or mod has one
 * (lf_dfu_get_billboard_scale(); read once per record).
 *
 * A custom archive (lf_assets_is_custom_archive()) takes its size from
 * the pack image `Textures/<archive>_<record>-0.png` and a record scale
 * of 1 (Daggerfall Unity's MaterialReader for a texture without a
 * TextureFile), so it grows by (gint)(size / 256) texels; the sidecar
 * scale applies the same way.  A custom record no pack provides is
 * %LF_ERROR_NOT_FOUND.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_assets_get_billboard_size(
	LfAssets  *self,
	guint      archive,
	guint      record,
	gfloat    *width,
	gfloat    *height,
	GError   **error
);

/**
 * LF_ASSETS_MAX_CLASSIC_ARCHIVE:
 *
 * The highest archive a classic record can name (9 bits).  Archives
 * past it are custom when the game data has no TEXTURE file for them
 * (lf_assets_is_custom_archive()).
 */
#define LF_ASSETS_MAX_CLASSIC_ARCHIVE (511)

/**
 * lf_assets_is_custom_archive:
 * @self: an #LfAssets
 * @archive: a flat texture archive number
 *
 * Whether @archive is a custom archive: world data may name archives
 * the game data has no TEXTURE.nnn for (Daggerfall Unity mods use 1010,
 * 10021, 56790 ...), whose images only packs and mods provide as
 * `Textures/<archive>_<record>-<frame>.png` (Daggerfall Unity's
 * TextureReplacement).  lf_assets_get_texture_size(),
 * lf_assets_get_billboard_size(), lf_assets_get_flat_frame_count() and
 * lf_assets_get_texture() then read those images.  Decided once per
 * archive; a TEXTURE file that exists but is broken is not custom.
 *
 * Only archives past %LF_ASSETS_MAX_CLASSIC_ARCHIVE can be custom: a
 * missing archive of the classic range is a broken install and stays an
 * error wherever it is read.
 *
 * Returns: %TRUE when @archive is past the classic range and no
 *   TEXTURE.nnn exists for it
 */
gboolean
lf_assets_is_custom_archive(
	LfAssets *self,
	guint     archive
);

/**
 * lf_assets_get_replacement_frame_count:
 * @self: an #LfAssets
 * @archive: a texture archive number
 * @record: record index
 *
 * The frames a pack or mod provides for a record as Daggerfall Unity's
 * static billboards import them (TextureReplacement.
 * GetStaticBillboardMaterial): none unless frame 0 has a replacement
 * image (lf_dfu_has_texture()), then frames 0, 1, ... while the next
 * one exists, up to 64.  Each frame is looked up on its own, so a loose
 * file above a bundle wins frame by frame.  Probed once per record.
 *
 * Returns: the replacement set's frame count, 0 when frame 0 is not
 *   replaced
 */
guint
lf_assets_get_replacement_frame_count(
	LfAssets *self,
	guint     archive,
	guint     record
);

/**
 * lf_assets_get_custom_record_count:
 * @self: an #LfAssets
 * @archive: a texture archive number
 *
 * The records of a custom archive (lf_assets_is_custom_archive()) as
 * Daggerfall Unity imports a mobile sprite archive without a TEXTURE
 * file (TextureReplacement.GetMobileBillboardMaterial): records 0, 1,
 * ... while `<archive>_<record>-0.png` exists.  Probed once per archive.
 *
 * Returns: the record count; 0 for a classic archive or when no pack
 *   provides record 0
 */
guint
lf_assets_get_custom_record_count(
	LfAssets *self,
	guint     archive
);

/**
 * lf_assets_get_flat_frame_count:
 * @self: an #LfAssets
 * @archive: a flat texture archive number
 * @record: record index
 *
 * The animation frames of a flat: the TEXTURE record's frame count, or
 * for a custom archive the consecutive frames its pack images provide
 * (`<archive>_<record>-0.png`, `-1.png`, ... up to 64; Daggerfall Unity
 * imports until one is missing).  A custom record with no image is
 * reported once (a message) and has 0 frames.  A classic record whose
 * frame 0 a pack or mod replaces takes the replacement set's count
 * instead (lf_assets_get_replacement_frame_count()), fewer or more than
 * the TEXTURE record has.
 *
 * Returns: the frame count, 0 when the record does not exist
 */
guint
lf_assets_get_flat_frame_count(
	LfAssets *self,
	guint     archive,
	guint     record
);

/**
 * lf_assets_load_texture_image:
 * @self: an #LfAssets
 * @archive: TEXTURE archive number
 * @record: record index
 * @frame: frame index
 * @cutout: make palette index 0 transparent (billboards) instead of
 *   opaque (model surfaces)
 * @error: return location for a #GError
 *
 * Builds the RGBA image following the override and hook order above.
 * Not cached; see lf_assets_get_texture().
 *
 * Returns: (transfer full) (nullable): the image
 */
GrlImage *
lf_assets_load_texture_image(
	LfAssets  *self,
	guint      archive,
	guint      record,
	guint      frame,
	gboolean   cutout,
	GError   **error
);

/**
 * lf_assets_get_texture:
 * @self: an #LfAssets
 * @archive: TEXTURE archive number
 * @record: record index
 * @frame: frame index
 * @cutout: as for lf_assets_load_texture_image()
 * @error: return location for a #GError
 *
 * Uploads (once) and returns the GPU texture, point-filtered and
 * repeating.  Requires a graphics context.  A DXT or BC7 replacement
 * that is still being uploaded may return the classic texture first;
 * lf_assets_texture_is_pending() stays %TRUE until the replacement is
 * the one returned.
 *
 * Returns: (transfer none) (nullable): the cached texture, or a
 *   provisional classic texture while a replacement is pending
 */
GrlTexture *
lf_assets_get_texture(
	LfAssets  *self,
	guint      archive,
	guint      record,
	guint      frame,
	gboolean   cutout,
	GError   **error
);

/**
 * lf_assets_texture_is_pending:
 * @self: an #LfAssets
 * @archive: TEXTURE archive number
 * @record: record index
 * @frame: frame index
 * @cutout: as for lf_assets_get_texture()
 *
 * Whether a replacement for this frame has been started and not yet
 * cached.  lf_assets_get_texture() may already be returning classic art.
 *
 * Returns: %TRUE while the replacement is outstanding
 */
gboolean
lf_assets_texture_is_pending(
	LfAssets *self,
	guint     archive,
	guint     record,
	guint     frame,
	gboolean  cutout
);

/**
 * lf_assets_material_map_is_pending:
 * @self: an #LfAssets
 * @archive: TEXTURE archive number
 * @record: record index
 * @frame: frame index
 * @map: normal, height or metallic-gloss
 *
 * Whether that material map is being decoded off the caller thread.
 * lf_assets_get_material_map() returns %NULL until it is uploaded, and
 * does not cache that %NULL.
 *
 * Returns: %TRUE while the map is outstanding
 */
gboolean
lf_assets_material_map_is_pending(
	LfAssets        *self,
	guint            archive,
	guint            record,
	guint            frame,
	LfDfuTextureMap  map
);

/**
 * lf_assets_texture_stream_tick:
 * @self: an #LfAssets
 *
 * Grants this frame's budget for reading and uploading replacement
 * textures.  One call per frame: a scene update runs once per streamed
 * map pixel, and each of those must share the budget rather than reset it.
 */
void
lf_assets_texture_stream_tick(LfAssets *self);

/**
 * lf_assets_set_texture_filter:
 * @self: an #LfAssets
 * @filter: "point", "point-mipmapped" (the default), "bilinear" or
 *   "trilinear"
 *
 * How opaque surface textures (models, terrain tiles and their window
 * emission maps) are sampled from the next upload on; cut-out textures
 * (billboards) always stay point sampled.  Daggerfall Unity's default
 * is point sampling with mipmaps: crisp up close, no shimmer at a
 * distance.  Already uploaded textures keep their filter until
 * lf_assets_clear_gpu().
 *
 * Returns: %FALSE (and no change) for an unknown @filter
 */
gboolean
lf_assets_set_texture_filter(
	LfAssets    *self,
	const gchar *filter
);

/**
 * lf_assets_get_texture_filter:
 * @self: an #LfAssets
 *
 * Returns: (transfer none): the current filter name
 */
const gchar *
lf_assets_get_texture_filter(LfAssets *self);

/**
 * lf_assets_is_spectral_archive:
 * @archive: TEXTURE archive number
 *
 * Daggerfall Unity's TextureFile.IsSpectralArchive(): the ghost (273),
 * the wraith (278) and Lysandus (473).  Their cut-out frames
 * (lf_assets_load_texture_image() with @cutout) decode through the
 * spectral grey ramp at about 70 percent opacity, eyes opaque.
 *
 * Returns: %TRUE for a spectral archive
 */
gboolean
lf_assets_is_spectral_archive(guint archive);

/**
 * lf_assets_is_exterior_window:
 * @archive: TEXTURE archive number
 * @record: record index
 *
 * Daggerfall Unity's ClimateSwaps.IsExteriorWindow(): the wall, gable
 * and city texture records whose palette index 0xFF texels are window
 * glass (lit at night).  Spells and lights never are.
 *
 * Returns: %TRUE for a window texture
 */
gboolean
lf_assets_is_exterior_window(
	guint archive,
	guint record
);

/**
 * lf_assets_load_window_mask:
 * @self: an #LfAssets
 * @archive: TEXTURE archive number
 * @record: record index
 * @frame: frame index
 * @error: return location for a #GError
 *
 * The emission mask of a window texture (BaseImageFile.GetWindowColors32):
 * opaque white where the original frame has palette index 0xFF, opaque
 * black elsewhere, the same size and orientation as the texture.  Works
 * for any record (lf_assets_is_exterior_window() decides which get
 * one).  A replacement `_Emission` map (lf_dfu_find_texture() with
 * %LF_DFU_TEXTURE_MAP_EMISSION) is used instead when a pack or mod has
 * one, at its own size.
 *
 * Returns: (transfer full) (nullable): the mask, or %NULL with @error
 */
GrlImage *
lf_assets_load_window_mask(
	LfAssets  *self,
	guint      archive,
	guint      record,
	guint      frame,
	GError   **error
);

/**
 * lf_assets_get_material_map:
 * @self: an #LfAssets
 * @archive: texture archive number
 * @record: record index
 * @frame: frame index
 * @map: %LF_DFU_TEXTURE_MAP_NORMAL, %LF_DFU_TEXTURE_MAP_HEIGHT or
 *   %LF_DFU_TEXTURE_MAP_METALLIC_GLOSS
 *
 * The DFU loose-file material map (`<archive>_<record>-<frame>_Normal.png`
 * and so on) of a texture, uploaded once and cached (a missing one is
 * cached too).  The lit shader draws the three as material slots.
 * Requires a graphics context.
 *
 * Returns: (transfer none) (nullable): the map texture, or %NULL when no
 *   pack or loose file carries one
 */
GrlTexture *
lf_assets_get_material_map(
	LfAssets         *self,
	guint             archive,
	guint             record,
	guint             frame,
	LfDfuTextureMap   map
);

/**
 * lf_assets_get_window_emission:
 * @self: an #LfAssets
 * @archive: TEXTURE archive number
 * @record: record index
 * @frame: frame index
 * @error: return location for a #GError
 *
 * Uploads (once) the window mask of lf_assets_load_window_mask() for
 * an exterior window texture, sampled like the surface textures.
 * Requires a graphics context.
 *
 * Returns: (transfer none) (nullable): the cached mask texture, or
 *   %NULL (without @error) when the record is not a window
 */
GrlTexture *
lf_assets_get_window_emission(
	LfAssets  *self,
	guint      archive,
	guint      record,
	guint      frame,
	GError   **error
);

/**
 * lf_assets_load_sprite_glow:
 * @self: an #LfAssets
 * @archive: a sprite archive (classic or a pack's custom one)
 * @record: record index
 * @frame: frame index
 * @error: return location for a #GError
 *
 * The glow layer of a sprite frame that a pack gives an `_Emission`
 * map (`<archive>_<record>-<frame>_Emission.png`, Daggerfall Enemy
 * Expansion's will-o'-wisp and hell hound): the map's colour at full
 * strength with its brightness as alpha, drawn unlit over the lit
 * sprite so only what the map lights glows (docs/entity/billboards.org).
 *
 * Returns: (transfer full) (nullable): the layer, or %NULL (without
 *   @error) when no pack has a map for the frame, or with @error when
 *   the map cannot be read
 */
GrlImage *
lf_assets_load_sprite_glow(
	LfAssets  *self,
	guint      archive,
	guint      record,
	guint      frame,
	GError   **error
);

/**
 * lf_assets_get_sprite_glow:
 * @self: an #LfAssets
 * @archive: a sprite archive
 * @record: record index
 * @frame: frame index
 *
 * lf_assets_load_sprite_glow() uploaded once and cached (a frame
 * without a map is cached too).  Requires a graphics context.
 *
 * Returns: (transfer none) (nullable): the glow texture, or %NULL
 */
GrlTexture *
lf_assets_get_sprite_glow(
	LfAssets *self,
	guint     archive,
	guint     record,
	guint     frame
);

/**
 * lf_assets_get_arch3d:
 * @self: an #LfAssets
 * @error: return location for a #GError
 *
 * Returns: (transfer none) (nullable): ARCH3D.BSA with model fixes applied
 */
LfArch3dFile *
lf_assets_get_arch3d(
	LfAssets  *self,
	GError   **error
);

/**
 * lf_assets_get_mesh:
 * @self: an #LfAssets
 * @model_id: ARCH3D object id
 * @error: return location for a #GError
 *
 * A mod's replacement file for @model_id (=models/<id>.glb= or
 * =.gltf= in an overlay, or one registered with
 * lf_model_registry_set_replacement()) is returned in place of the
 * ARCH3D model; else a Daggerfall Unity prefab of a mounted .dfmod
 * bundle named after @model_id (lf_model_registry_get_prefab()), which
 * also provides ids ARCH3D lacks.  A replacement that fails to load is
 * reported with g_warning() and the original is used
 * (docs/mods/models.org).  Models a bundle has climate prefabs for are
 * cached per climate (lf_model_registry_set_climate()).
 *
 * Returns: (transfer none) (nullable): the cached decoded model
 */
LfMesh *
lf_assets_get_mesh(
	LfAssets  *self,
	guint32    model_id,
	GError   **error
);

/**
 * lf_assets_skip_missing_model:
 * @self: an #LfAssets
 * @model_id: the model a build asked for
 * @failure: (nullable): the error lf_assets_get_mesh() gave
 *
 * Whether a builder skips a model it cannot load instead of failing:
 * world data from Daggerfall Unity mods names models that are in no
 * ARCH3D.BSA, which Daggerfall Unity takes from the mods' prefabs
 * (MeshReplacement.ImportCustomGameobject, as lf_assets_get_mesh() does)
 * and otherwise leaves out, so one such model no mounted bundle has
 * must not fail a whole town.  %TRUE for a not-found failure
 * (%LF_ERROR_NOT_FOUND), reported once per model id as a message;
 * %FALSE for anything else (a broken ARCH3D stays an error).
 *
 * Returns: %TRUE when the model is skipped
 */
gboolean
lf_assets_skip_missing_model(
	LfAssets     *self,
	guint32       model_id,
	const GError *failure
);

/**
 * lf_assets_load_replacement_png:
 * @path: a replacement file found through the #LfVfs
 * @owner: (nullable): the pack or mod it came from, for the message
 * @error: return location for a #GError
 *
 * Reads a replacement image.  Every consumer of replacement art uses
 * it, so a broken file reads the same everywhere.
 *
 * Returns: (transfer full) (nullable): the image; %NULL with
 *   %LF_ERROR_INVALID_DATA when the file is not a readable image
 */
GrlImage *
lf_assets_load_replacement_png(
	const gchar  *path,
	const gchar  *owner,
	GError      **error
);

/**
 * lf_assets_load_img_replacement:
 * @self: an #LfAssets
 * @file: an ARENA2 image such as "INVE00I0.IMG"
 *
 * The UI image replacement `Textures/Img/<file>.png` from a pack or mod
 * (lf_dfu_find_image()).  A file that does not read is a warning (once
 * per file) and counts as none, so the caller falls back to the
 * original.
 *
 * Returns: (transfer full) (nullable): the image, %NULL when there is
 *   none
 */
GrlImage *
lf_assets_load_img_replacement(
	LfAssets    *self,
	const gchar *file
);

/**
 * lf_assets_load_cif_replacement:
 * @self: an #LfAssets
 * @file: a CIF or RCI file such as "WEAPON04.CIF"
 * @record: record index
 * @frame: frame index
 * @material: a weapon material 0 (iron) .. 9 (daedric) for the metal
 *   variant `..._Iron.png` (lf_dfu_metal_name()), or -1
 *
 * The replacement `Textures/CifRci/<file>_<record>-<frame>.png` of a CIF
 * or RCI record, as lf_assets_load_img_replacement().
 *
 * Returns: (transfer full) (nullable): the image, %NULL when there is
 *   none
 */
GrlImage *
lf_assets_load_cif_replacement(
	LfAssets    *self,
	const gchar *file,
	guint        record,
	guint        frame,
	gint         material
);

/**
 * lf_assets_clear_gpu:
 * @self: an #LfAssets
 *
 * Drops every cached GPU texture (e.g. before the graphics context is
 * destroyed).  Decoded data stays cached.
 */
void
lf_assets_clear_gpu(LfAssets *self);

/**
 * lf_assets_reload_textures:
 * @self: an #LfAssets
 *
 * G7 (U9.1 / U9.7): the replacement packs or mods changed while the game
 * runs (the Overhauls picker, lf.overhauls.apply()).  Every texture
 * already uploaded is decoded again through the #LfVfs layers as they
 * now stand (a pack switched off gives back the original, a pack switched
 * on its art; replacement files reported unreadable are tried again) and
 * its pixels replace the old ones on the GPU in place, so the surfaces
 * already on screen (scene batches, terrain materials, billboards) show
 * the new art at once.  A texture whose new image has another size keeps
 * its GPU texture for what already drew it (the new pixels scaled to the
 * old size) and a new texture at the new size serves every later upload;
 * the old one stays alive until lf_assets_clear_gpu().  The generation
 * (lf_assets_get_generation()) grows by one so the owners of their own
 * caches (the UI skin, the weapon and spell sprites) drop them.
 *
 * Returns: the number of textures whose pixels were replaced
 */
guint
lf_assets_reload_textures(LfAssets *self);

/**
 * lf_assets_get_generation:
 * @self: an #LfAssets
 *
 * Returns: how many times lf_assets_reload_textures() ran; a cache of
 *   decoded art compares it to the value it was filled at
 */
guint
lf_assets_get_generation(LfAssets *self);

/**
 * lf_assets_get_model_registry:
 * @self: an #LfAssets
 *
 * Returns: (transfer none): the registry of replacement and added
 *   models (M9, U9.3)
 */
LfModelRegistry *
lf_assets_get_model_registry(LfAssets *self);

/**
 * lf_assets_get_flat_model:
 * @self: an #LfAssets
 * @archive: TEXTURE archive of a billboard
 * @record: record in the archive
 *
 * The 3D model a mod puts in place of a billboard
 * (lf_model_registry_get_flat()); a file that fails to load is reported
 * with g_warning() and the flat stays a billboard.
 *
 * Returns: (transfer none) (nullable): the model, or %NULL
 */
LfMesh *
lf_assets_get_flat_model(
	LfAssets *self,
	guint     archive,
	guint     record
);

/**
 * lf_assets_get_named_model:
 * @self: an #LfAssets
 * @name: an added model's name
 * @error: return location for a #GError
 *
 * As lf_model_registry_lookup().
 *
 * Returns: (transfer none) (nullable): the model
 */
LfMesh *
lf_assets_get_named_model(
	LfAssets     *self,
	const gchar  *name,
	GError      **error
);

/**
 * lf_assets_clear_models:
 * @self: an #LfAssets
 *
 * Drops every cached model (ARCH3D and replacement) and the registry's
 * cache, so scenes built afterwards pick up model files and
 * registrations that changed.
 */
void
lf_assets_clear_models(LfAssets *self);

/**
 * lf_assets_get_image_texture:
 * @self: an #LfAssets
 * @key: cache key, e.g. a replacement submesh's material key
 * @image: the image to upload on first use
 * @cutout: point sample (cut-out materials) instead of the surface filter
 * @error: return location for a #GError
 *
 * Uploads (once per @key) the own texture of a replacement material
 * (lf_mesh_get_submesh_image()).  Requires a graphics context; dropped
 * by lf_assets_clear_gpu().
 *
 * Returns: (transfer none) (nullable): the cached texture
 */
GrlTexture *
lf_assets_get_image_texture(
	LfAssets     *self,
	const gchar  *key,
	GrlImage     *image,
	gboolean      cutout,
	GError      **error
);

G_END_DECLS

#endif /* LF_ASSETS_H */

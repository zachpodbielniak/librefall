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
 * 1. a mod override `textures/TEXTURE.nnn/<record>-<frame>.png` found
 *    through the #LfVfs overlays;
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
 * MeshReader.GetScaledBillboardSize).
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
 * repeating.  Requires a graphics context.
 *
 * Returns: (transfer none) (nullable): the cached texture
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
 * one).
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
 * Returns: (transfer none) (nullable): the cached decoded model
 */
LfMesh *
lf_assets_get_mesh(
	LfAssets  *self,
	guint32    model_id,
	GError   **error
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

G_END_DECLS

#endif /* LF_ASSETS_H */

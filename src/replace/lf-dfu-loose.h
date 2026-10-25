/*
 * lf-dfu-loose.h - Daggerfall Unity's loose-file names and lookups
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 unit U9.1.  The file names Daggerfall Unity's asset injection
 * looks for (TextureReplacement, SoundReplacement, DaggerfallFont;
 * MIT, ported naming rules only), resolved through the #LfVfs layers
 * (replacement packs, then mods, each with the latest one on top).  The
 * asset consumers (#LfAssets, the classic UI skin, the first-person
 * weapon and spell hands, #LfSoundLibrary, #LfMusicPlayer) look here
 * before decoding ARENA2.  See docs/mods/loose-files.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DFU_LOOSE_H
#define LF_DFU_LOOSE_H

#include <glib-object.h>

#include "lf-types.h"
#include "vfs/lf-vfs.h"

G_BEGIN_DECLS

/**
 * LF_DFU_TEXTURES_DIR:
 * The directory of world textures and billboard sidecars in a pack or a
 * mod's data/ (StreamingAssets/Textures in Daggerfall Unity).
 */
#define LF_DFU_TEXTURES_DIR "Textures"

/**
 * LF_DFU_IMG_DIR:
 * The directory of UI image (IMG) replacements: `Textures/Img`.
 */
#define LF_DFU_IMG_DIR "Textures/Img"

/**
 * LF_DFU_CIFRCI_DIR:
 * The directory of CIF and RCI record replacements: `Textures/CifRci`.
 */
#define LF_DFU_CIFRCI_DIR "Textures/CifRci"

/**
 * LF_DFU_SOUND_DIR:
 * The directory of sound clip and song replacements: `Sound`.
 */
#define LF_DFU_SOUND_DIR "Sound"

/**
 * LF_DFU_FONTS_DIR:
 * The directory of font replacements: `Fonts`.
 */
#define LF_DFU_FONTS_DIR "Fonts"

/**
 * LfDfuTextureMap:
 * @LF_DFU_TEXTURE_MAP_ALBEDO: the colour texture (no suffix)
 * @LF_DFU_TEXTURE_MAP_NORMAL: `_Normal` (not drawn: no normal mapping yet)
 * @LF_DFU_TEXTURE_MAP_HEIGHT: `_Height` (not drawn)
 * @LF_DFU_TEXTURE_MAP_EMISSION: `_Emission`: replaces the night window
 *   mask of exterior window textures
 * @LF_DFU_TEXTURE_MAP_METALLIC_GLOSS: `_MetallicGloss` (not drawn)
 * @LF_DFU_TEXTURE_MAP_MASK: `_Mask`, the dye mask of paperdoll items
 *   (not drawn)
 *
 * Daggerfall Unity's TextureMap: the suffix of a texture file.  The
 * nicks are "albedo", "normal", "height", "emission", "metallic-gloss"
 * and "mask".
 */
typedef enum {
	LF_DFU_TEXTURE_MAP_ALBEDO,
	LF_DFU_TEXTURE_MAP_NORMAL,
	LF_DFU_TEXTURE_MAP_HEIGHT,
	LF_DFU_TEXTURE_MAP_EMISSION,
	LF_DFU_TEXTURE_MAP_METALLIC_GLOSS,
	LF_DFU_TEXTURE_MAP_MASK
} LfDfuTextureMap;

GType lf_dfu_texture_map_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DFU_TEXTURE_MAP (lf_dfu_texture_map_get_type())

/**
 * lf_dfu_texture_name:
 * @archive: TEXTURE archive number
 * @record: record index
 * @frame: frame index
 * @map: which map
 *
 * TextureReplacement.GetName(): "210_3-0", "210_3-0_Emission".
 *
 * Returns: (transfer full): the name, without directory or extension
 */
gchar *
lf_dfu_texture_name(
	guint           archive,
	guint           record,
	guint           frame,
	LfDfuTextureMap map
);

/**
 * lf_dfu_find_texture:
 * @vfs: the filesystem
 * @archive: TEXTURE archive number
 * @record: record index
 * @frame: frame index
 * @map: which map
 * @out_owner: (out) (optional) (transfer none): the pack or mod it
 *   came from
 *
 * The replacement of a TEXTURE frame: `Textures/210_3-0.png` (the name
 * Daggerfall Unity uses), `Textures/TEXTURE.210_3-0.png`, and for the
 * albedo map librefall's older `textures/TEXTURE.210/3-0.png`.
 *
 * Returns: (transfer full) (nullable): the file, or %NULL
 */
gchar *
lf_dfu_find_texture(
	LfVfs            *vfs,
	guint             archive,
	guint             record,
	guint             frame,
	LfDfuTextureMap   map,
	const gchar     **out_owner
);

/**
 * lf_dfu_has_texture:
 * @vfs: the filesystem
 * @archive: TEXTURE archive number
 * @record: record index
 * @frame: frame index
 * @map: which map
 * @out_owner: (out) (optional) (transfer none): the pack or mod it
 *   came from
 *
 * Whether lf_dfu_find_texture() would find a file.  Does not decode
 * pixels and does not write a cache file: a frame count can walk every
 * frame of a bundle this way.
 *
 * Returns: %TRUE when a pack or mod provides the frame
 */
gboolean
lf_dfu_has_texture(
	LfVfs            *vfs,
	guint             archive,
	guint             record,
	guint             frame,
	LfDfuTextureMap   map,
	const gchar     **out_owner
);

/**
 * lf_dfu_texture_size:
 * @vfs: the filesystem
 * @archive: TEXTURE archive number
 * @record: record index
 * @frame: frame index
 * @map: which map
 * @width: (out): the texture width
 * @height: (out): the texture height
 *
 * The winning override's size when it is known without reading pixels
 * (a .dfmod texture's Unity header).  A loose PNG returns %FALSE; the
 * caller reads the image.
 *
 * Returns: %TRUE when @width and @height were set
 */
gboolean
lf_dfu_texture_size(
	LfVfs            *vfs,
	guint             archive,
	guint             record,
	guint             frame,
	LfDfuTextureMap   map,
	guint            *width,
	guint            *height
);

/**
 * lf_dfu_open_texture:
 * @vfs: the filesystem
 * @archive: TEXTURE archive number
 * @record: record index
 * @frame: frame index
 * @map: which map
 * @out_rgba: (out) (transfer full) (nullable): RGBA8 pixels when a
 *   bundle decodes the winner
 * @out_width: (out): width of @out_rgba, otherwise 0
 * @out_height: (out): height of @out_rgba, otherwise 0
 * @out_path: (out) (transfer full) (nullable): the loose file, when the
 *   winner is a file on disk
 * @out_owner: (out) (optional) (transfer none): the pack or mod
 *
 * The replacement image, without writing a cache PNG.  Exactly one of
 * @out_rgba and @out_path is set when this returns %TRUE.
 *
 * Returns: %TRUE when a pack or mod provides the frame
 */
gboolean
lf_dfu_open_texture(
	LfVfs            *vfs,
	guint             archive,
	guint             record,
	guint             frame,
	LfDfuTextureMap   map,
	GBytes          **out_rgba,
	guint            *out_width,
	guint            *out_height,
	gchar           **out_path,
	const gchar     **out_owner
);

/**
 * lf_dfu_load_blocks:
 * @vfs: the filesystem
 * @archive: TEXTURE archive number
 * @record: record index
 * @frame: frame index
 * @map: which map
 * @out_format: (out): #LF_VFS_BLOCKS_DXT1, #LF_VFS_BLOCKS_DXT5 or
 *   #LF_VFS_BLOCKS_BC7
 * @out_width: (out): the texture width
 * @out_height: (out): the texture height
 *
 * The replacement's compressed top mip, when the winning pack stores
 * the frame as DXT1, DXT5 or BC7.  A loose file, an uncompressed
 * texture and a size that is not a multiple of 4 return %NULL; the
 * caller uses lf_dfu_open_texture().
 *
 * Returns: (transfer full) (nullable): the blocks
 */
GBytes *
lf_dfu_load_blocks(
	LfVfs            *vfs,
	guint             archive,
	guint             record,
	guint             frame,
	LfDfuTextureMap   map,
	gint             *out_format,
	guint            *out_width,
	guint            *out_height
);

/**
 * lf_dfu_find_image:
 * @vfs: the filesystem
 * @file: an ARENA2 image name such as "INVE00I0.IMG"
 * @out_owner: (out) (optional) (transfer none): the pack or mod
 *
 * `Textures/Img/INVE00I0.IMG.png` (TextureReplacement.TryImportImage).
 *
 * Returns: (transfer full) (nullable): the file, or %NULL
 */
gchar *
lf_dfu_find_image(
	LfVfs        *vfs,
	const gchar  *file,
	const gchar **out_owner
);

/**
 * lf_dfu_metal_name:
 * @material: a weapon material, 0 (iron) .. 9 (daedric), as the
 *   first-person weapon uses them
 *
 * Daggerfall Unity's MetalTypes name of a weapon material ("Iron" ..
 * "Daedric").
 *
 * Returns: (transfer none) (nullable): the name, %NULL out of range
 */
const gchar *
lf_dfu_metal_name(gint material);

/**
 * lf_dfu_find_cif:
 * @vfs: the filesystem
 * @file: a CIF or RCI name such as "WEAPON04.CIF"
 * @record: record index
 * @frame: frame index
 * @metal: (nullable): a lf_dfu_metal_name(), or %NULL
 * @out_owner: (out) (optional) (transfer none): the pack or mod
 *
 * `Textures/CifRci/WEAPON04.CIF_3-2.png`, with a metal
 * `WEAPON04.CIF_3-2_Iron.png` (GetNameCifRci; as in Daggerfall Unity a
 * metal looks only for its own file).
 *
 * Returns: (transfer full) (nullable): the file, or %NULL
 */
gchar *
lf_dfu_find_cif(
	LfVfs        *vfs,
	const gchar  *file,
	guint         record,
	guint         frame,
	const gchar  *metal,
	const gchar **out_owner
);

/**
 * lf_dfu_sound_name:
 * @clip: a DAGGER.SND clip index
 *
 * The SoundClips member name of a clip ("SpookyHigh", "ArrowShoot"):
 * lf_sound_clip_get_name() in Pascal case.
 *
 * Returns: (transfer full) (nullable): the name, %NULL for a clip
 *   without one
 */
gchar *
lf_dfu_sound_name(gint clip);

/**
 * lf_dfu_find_sound:
 * @vfs: the filesystem
 * @clip: a DAGGER.SND clip index
 * @out_owner: (out) (optional) (transfer none): the pack or mod
 *
 * `Sound/SpookyHigh.wav`, then `Sound/SpookyHigh.ogg`, then librefall's
 * older `sound/<clip>.wav`.
 *
 * Returns: (transfer full) (nullable): the file, or %NULL
 */
gchar *
lf_dfu_find_sound(
	LfVfs        *vfs,
	gint          clip,
	const gchar **out_owner
);

/**
 * lf_dfu_song_name:
 * @song: a MIDI.BSA song file name such as "16.HMI" or "FDAY___D.HMI"
 *
 * The SongFiles member name: "song_" and the lower-case base name
 * ("song_16", "song_fday___d").
 *
 * Returns: (transfer full): the name
 */
gchar *
lf_dfu_song_name(const gchar *song);

/**
 * lf_dfu_find_song:
 * @vfs: the filesystem
 * @song: a MIDI.BSA song file name
 * @out_is_midi: (out) (optional): %TRUE for a MIDI file
 * @out_owner: (out) (optional) (transfer none): the pack or mod
 *
 * `Sound/song_16.ogg` (streamed), then `Sound/song_16.mid` (a Standard
 * MIDI File played by the synthesizer), as DaggerfallSongPlayer.
 *
 * Returns: (transfer full) (nullable): the file, or %NULL
 */
gchar *
lf_dfu_find_song(
	LfVfs        *vfs,
	const gchar  *song,
	gboolean     *out_is_midi,
	const gchar **out_owner
);

/**
 * lf_dfu_find_font:
 * @vfs: the filesystem
 * @font: an ARENA2 font such as "FONT0003.FNT"
 * @out_owner: (out) (optional) (transfer none): the pack or mod
 *
 * `Fonts/FONT0003.FNT`: a replacement classic bitmap font; also any other
 * file of `Fonts/` by name (gaps G8: the classic skin asks for Daggerfall
 * Unity's `FONT0003-SDF.ttf` outline fonts through it).
 *
 * Returns: (transfer full) (nullable): the file, or %NULL
 */
gchar *
lf_dfu_find_font(
	LfVfs        *vfs,
	const gchar  *font,
	const gchar **out_owner
);

/**
 * lf_dfu_parse_billboard_xml:
 * @text: the XML document
 * @length: its length, or -1 when nul-terminated
 * @out_scale_x: (out): the width factor (1 when absent)
 * @out_scale_y: (out): the height factor (1 when absent)
 * @error: return location for a #GError
 *
 * A billboard sidecar (XMLManager): any root element whose children
 * `<scaleX>` and `<scaleY>` hold invariant-culture numbers; other
 * children are ignored.
 *
 * Returns: %TRUE on success; %FALSE with %LF_ERROR_INVALID_DATA for
 *   broken XML or a scale that is not a positive finite number
 */
gboolean
lf_dfu_parse_billboard_xml(
	const gchar  *text,
	gssize        length,
	gfloat       *out_scale_x,
	gfloat       *out_scale_y,
	GError      **error
);

/**
 * lf_dfu_get_billboard_scale:
 * @vfs: the filesystem
 * @archive: TEXTURE archive number
 * @record: record index
 * @out_scale_x: (out): the width factor
 * @out_scale_y: (out): the height factor
 *
 * The sidecar `Textures/210_3-0.xml` of a billboard
 * (TextureReplacement.SetBillboardScale).  A broken sidecar is a
 * warning and counts as none.
 *
 * Returns: %TRUE when a valid sidecar was found (else both factors 1)
 */
gboolean
lf_dfu_get_billboard_scale(
	LfVfs  *vfs,
	guint   archive,
	guint   record,
	gfloat *out_scale_x,
	gfloat *out_scale_y
);

G_END_DECLS

#endif /* LF_DFU_LOOSE_H */

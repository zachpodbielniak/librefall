/*
 * lf-ui-texture.h - an image region of the UI frame model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.7 (UI core + classic HUD).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_TEXTURE_H
#define LF_UI_TEXTURE_H

#include <glib-object.h>
#include "lf-types.h"
#include "ui/lf-ui-frame.h"

G_BEGIN_DECLS

/**
 * LfUiTextureSourceKind:
 * @LF_UI_TEXTURE_SOURCE_CLASSIC: `classic:FILE.IMG`, an ARENA2 IMG
 * @LF_UI_TEXTURE_SOURCE_CIF: `cif:FILE.CIF/record/frame` (or `.RCI`)
 * @LF_UI_TEXTURE_SOURCE_TEXTURE: `texture:archive/record/frame`, a
 *   TEXTURE.nnn frame through #LfAssets (mod overrides apply)
 * @LF_UI_TEXTURE_SOURCE_MOD: `mod:<mod-id>/path.png`, an image a mod ships
 * @LF_UI_TEXTURE_SOURCE_FILE: `file:/absolute/path.png`, a PNG on disk (the
 *   player's screenshots and save thumbnails, M8 U8.6)
 *
 * Where a texture source's pixels come from.  The nicks ("classic",
 * "cif", "texture", "mod", "file") are the prefixes of the source strings.
 */
typedef enum {
	LF_UI_TEXTURE_SOURCE_CLASSIC,
	LF_UI_TEXTURE_SOURCE_CIF,
	LF_UI_TEXTURE_SOURCE_TEXTURE,
	LF_UI_TEXTURE_SOURCE_MOD,
	LF_UI_TEXTURE_SOURCE_FILE
} LfUiTextureSourceKind;

GType lf_ui_texture_source_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_TEXTURE_SOURCE_KIND (lf_ui_texture_source_kind_get_type())

/**
 * LfUiTextureSource:
 * @kind: where the pixels come from
 * @file: the file: an upper-case ARENA2 name ("COMPASS.IMG",
 *   "WEAPON04.CIF"), the overlay path of a mod image ("icons/x.png"),
 *   %NULL for %LF_UI_TEXTURE_SOURCE_TEXTURE
 * @mod_id: (nullable): the mod of a %LF_UI_TEXTURE_SOURCE_MOD source
 * @archive: TEXTURE archive number (%LF_UI_TEXTURE_SOURCE_TEXTURE)
 * @record: record index (CIF/RCI and TEXTURE sources)
 * @frame: frame index (CIF/RCI and TEXTURE sources)
 * @has_rect: whether a sub-rectangle was given
 * @x: sub-rectangle left, source pixels
 * @y: sub-rectangle top, source pixels
 * @width: sub-rectangle width (> 0)
 * @height: sub-rectangle height (> 0)
 * @alpha_index: the palette index decoded fully transparent
 *   (%LF_TRANSPARENT_INDEX unless the source names another one)
 * @dye: the Daggerfall Unity DyeColors value of a texture source drawn
 *   for a dyed item (`?dye=N`), -1 for none (gaps G8)
 *
 * A parsed texture source string.  Every kind accepts an optional
 * `#x,y,w,h` suffix selecting a sub-rectangle of the image in its
 * original pixels:
 *
 * - `classic:COMPASS.IMG#64,0,64,14`
 * - `cif:WEAPON04.CIF/0/2` (frame defaults to 0 when omitted)
 * - `texture:210/3/0`
 * - `mod:my-mod/icons/compass.png` (a file under the mod's `data/`
 *   overlay; `..` components are refused)
 * - `file:/home/me/.local/share/librefall/screenshots/a.png` (an absolute
 *   path to a `.png` without `..` components; its key holds the file's
 *   modification time, so a rewritten file is decoded again)
 *
 * The palette-indexed kinds (classic and cif) also accept `?alpha=N`
 * before the rectangle: palette index N (0 .. 255) becomes the
 * transparent one instead of index 0, which is then opaque.  Daggerfall
 * Unity's `alternateAlphaIndex`, e.g. `classic:INFO01I0.IMG?alpha=12`
 * for the spellmaker.  Texture sources accept `?dye=N` (0 .. 255): a
 * pack's `Textures/nnn_r-f_Dye.png` for that dye is drawn when there is
 * one (a paper-doll item of a dye colour).
 *
 * Boxed; copy with lf_ui_texture_source_copy().
 */
typedef struct {
	LfUiTextureSourceKind  kind;
	gchar                 *file;
	gchar                 *mod_id;
	guint                  archive;
	guint                  record;
	guint                  frame;
	gboolean               has_rect;
	gint                   x;
	gint                   y;
	gint                   width;
	gint                   height;
	gint                   alpha_index;
	gint                   dye;
} LfUiTextureSource;

GType lf_ui_texture_source_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_TEXTURE_SOURCE (lf_ui_texture_source_get_type())

/**
 * lf_ui_texture_source_parse:
 * @spec: a texture source string
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the parsed source, or %NULL with
 *   %LF_ERROR_INVALID_DATA (unknown prefix, malformed numbers or
 *   rectangle, empty or unsafe path)
 */
LfUiTextureSource *
lf_ui_texture_source_parse(
	const gchar  *spec,
	GError      **error
);

/**
 * lf_ui_texture_source_copy:
 * @source: an #LfUiTextureSource
 *
 * Returns: (transfer full): a deep copy
 */
LfUiTextureSource *
lf_ui_texture_source_copy(const LfUiTextureSource *source);

/**
 * lf_ui_texture_source_free:
 * @source: (nullable): an #LfUiTextureSource
 */
void
lf_ui_texture_source_free(LfUiTextureSource *source);

/**
 * lf_ui_texture_source_get_key:
 * @source: an #LfUiTextureSource
 *
 * The canonical spec of the whole image, without the sub-rectangle
 * ("classic:COMPASS.IMG", "cif:WEAPON04.CIF/0/2", with "?alpha=N" for
 * another transparent index): what skins cache decoded images and GPU
 * textures by.
 *
 * Returns: (transfer full): the key
 */
gchar *
lf_ui_texture_source_get_key(const LfUiTextureSource *source);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfUiTextureSource, lf_ui_texture_source_free)

#define LF_TYPE_UI_TEXTURE (lf_ui_texture_get_type())

G_DECLARE_FINAL_TYPE(LfUiTexture, lf_ui_texture, LF, UI_TEXTURE, LfUiFrame)

/**
 * LfUiTexture:
 *
 * A frame that draws one image (widget type name "Texture").  Sources
 * are strings the skin resolves:
 *
 * - `classic:INVE00I0.IMG` or `classic:INVE00I0.IMG#x,y,w,h` (a
 *   sub-rectangle in source pixels): an ARENA2 IMG through the VFS;
 * - `cif:WEAPON04.CIF/record/frame`: a CIF/RCI frame;
 * - `texture:archive/record/frame`: a TEXTURE.nnn frame;
 * - `mod:<mod-id>/path.png`: an image shipped by a mod;
 * - `file:/absolute/path.png`: a PNG on disk (screenshots, thumbnails).
 *
 * Every source may end with `#x,y,w,h` and the indexed ones may name
 * another transparent palette index with `?alpha=N` (see
 * #LfUiTextureSource).  The image is stretched over the frame's
 * rectangle and multiplied by the tint and the frame's effective alpha.
 * A texture without a source draws nothing unless it was given a solid
 * colour (lf_ui_texture_set_color()).  A backdrop colour
 * (lf_ui_texture_set_backdrop()) fills the rectangle under the image,
 * so its transparent pixels show that colour.
 *
 * Created with lf_ui_manager_create_frame(manager, "Texture", ...).
 */

/**
 * lf_ui_texture_set_source:
 * @self: an #LfUiTexture
 * @source: (nullable): the source specification, %NULL for none
 */
void
lf_ui_texture_set_source(
	LfUiTexture *self,
	const gchar *source
);

/**
 * lf_ui_texture_get_source:
 * @self: an #LfUiTexture
 *
 * Returns: (transfer none) (nullable): the source specification
 */
const gchar *
lf_ui_texture_get_source(LfUiTexture *self);

/**
 * lf_ui_texture_set_tint:
 * @self: an #LfUiTexture
 * @red: 0..1
 * @green: 0..1
 * @blue: 0..1
 * @alpha: 0..1
 */
void
lf_ui_texture_set_tint(
	LfUiTexture *self,
	gfloat       red,
	gfloat       green,
	gfloat       blue,
	gfloat       alpha
);

/**
 * lf_ui_texture_get_tint:
 * @self: an #LfUiTexture
 * @rgba: (out caller-allocates) (array fixed-size=4): the tint
 */
void
lf_ui_texture_get_tint(
	LfUiTexture *self,
	gfloat      *rgba
);

/**
 * lf_ui_texture_set_color:
 * @self: an #LfUiTexture
 * @red: 0..1
 * @green: 0..1
 * @blue: 0..1
 * @alpha: 0..1
 *
 * Makes the texture a solid colour (WoW's `SetColorTexture`): it fills
 * its rectangle through lf_ui_skin_draw_fill() and the source is
 * cleared.  lf_ui_texture_set_source() with a source turns it back
 * into an image.
 */
void
lf_ui_texture_set_color(
	LfUiTexture *self,
	gfloat       red,
	gfloat       green,
	gfloat       blue,
	gfloat       alpha
);

/**
 * lf_ui_texture_get_color:
 * @self: an #LfUiTexture
 * @rgba: (out caller-allocates) (array fixed-size=4): the fill colour
 *
 * Returns: %TRUE when the texture is a solid colour
 */
gboolean
lf_ui_texture_get_color(
	LfUiTexture *self,
	gfloat      *rgba
);

/**
 * lf_ui_texture_set_backdrop:
 * @self: an #LfUiTexture
 * @red: 0..1
 * @green: 0..1
 * @blue: 0..1
 * @alpha: 0..1; 0 removes the backdrop
 *
 * A colour filled over the texture's rectangle before its image is
 * drawn (multiplied by the frame's effective alpha, not by the tint),
 * as a Daggerfall Unity panel draws its `BackgroundColor` under its
 * `BackgroundTexture`: the transparent pixels of the image (index 0,
 * or the `?alpha=N` index) show the backdrop and whatever lies below
 * it.  Kept when the source changes; a solid colour texture
 * (lf_ui_texture_set_color()) draws no backdrop.
 */
void
lf_ui_texture_set_backdrop(
	LfUiTexture *self,
	gfloat       red,
	gfloat       green,
	gfloat       blue,
	gfloat       alpha
);

/**
 * lf_ui_texture_get_backdrop:
 * @self: an #LfUiTexture
 * @rgba: (out caller-allocates) (array fixed-size=4): the backdrop colour
 *
 * Returns: %TRUE when the texture has a backdrop (alpha above 0)
 */
gboolean
lf_ui_texture_get_backdrop(
	LfUiTexture *self,
	gfloat      *rgba
);

G_END_DECLS

#endif /* LF_UI_TEXTURE_H */

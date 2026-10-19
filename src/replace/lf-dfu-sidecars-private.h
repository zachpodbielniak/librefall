/*
 * lf-dfu-sidecars-private.h - more of Daggerfall Unity's loose files: dyed
 * paper-doll items and their rectangles, UI image size sidecars, sky
 * replacements (gaps G8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The names follow Daggerfall Unity's TextureReplacement (GetName() with a
 * DyeColors suffix, OverridePaperdollItemRect(), GetSize()) and
 * DaggerfallSky (TryLoadDayTextures(), TryLoadNightSkyTextures()), MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop; the readers are
 * our own.  Not installed and not introspected.  See
 * docs/mods/loose-files.org.
 */

#ifndef LF_DFU_SIDECARS_PRIVATE_H
#define LF_DFU_SIDECARS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_dfu_xml_read:
 * A Daggerfall Unity sidecar (XMLManager's documents: a root element whose
 * children hold values): the root's children by name ("width"), their
 * children as "parent/child" ("rect/x") and the children's attributes as
 * "child@attribute" ("rect@scale"), each to its trimmed text.  The XML
 * declaration and a UTF-8 byte order mark are accepted.  NULL with
 * LF_ERROR_INVALID_DATA when the document does not parse.
 */
GHashTable *
lf_dfu_xml_read(
	const gchar  *text,
	gssize        length,
	GError      **error
);

/*
 * lf_dfu_xml_float:
 * The invariant-culture number at @key of a read sidecar; FALSE when
 * absent or not a finite number.
 */
gboolean
lf_dfu_xml_float(
	GHashTable  *xml,
	const gchar *key,
	gfloat      *out
);

/*
 * lf_dfu_dye_name:
 * Daggerfall Unity's DyeColors name of @dye (0 Blue .. 9 Green, 15 Iron,
 * 16 Steel, 19 Elven .. 25 Daedric); NULL for the unchanged dye (18) and
 * values DyeColors has no name for.
 */
const gchar *
lf_dfu_dye_name(gint dye);

/*
 * lf_dfu_find_texture_dyed:
 * `Textures/nnn_r-f_Dye.png`: a texture frame for one dye
 * (TextureReplacement.GetName(archive, record, frame, dye)); NULL when
 * none or the dye has no name.  Free with g_free().
 */
gchar *
lf_dfu_find_texture_dyed(
	LfVfs        *vfs,
	guint         archive,
	guint         record,
	guint         frame,
	gint          dye,
	const gchar **out_owner
);

/*
 * lf_dfu_get_paperdoll_rect:
 * OverridePaperdollItemRect(): `Textures/nnn_r-f[_Dye].xml` with a
 * `<rect>` element (`<x>`, `<y>`, `<width>`, `<height>`, an optional
 * `scale` attribute the values are divided by) replaces the parts it
 * names of @rect (x, y, width, height in the paper doll's classic
 * pixels).  A broken sidecar is a warning and changes nothing.  Returns
 * whether a `<rect>` was applied.
 */
gboolean
lf_dfu_get_paperdoll_rect(
	LfVfs  *vfs,
	guint   archive,
	guint   record,
	guint   frame,
	gint    dye,
	gfloat *rect
);

/*
 * lf_dfu_get_image_size:
 * TextureReplacement.GetSize(): `Textures/Img/NAME.IMG.xml` with
 * `<width>` and `<height>`: the size a replaced UI image is laid out at.
 * FALSE (outputs untouched) without a valid sidecar.
 */
gboolean
lf_dfu_get_image_size(
	LfVfs       *vfs,
	const gchar *file,
	gint        *out_width,
	gint        *out_height
);

/*
 * lf_dfu_find_day_sky:
 * DaggerfallSky.TryLoadDayTextures(): `Textures/SKYnn_0-f.DAT.png` (east)
 * and `Textures/SKYnn_1-f.DAT.png` (west) for sky set @sky_index and
 * frame @frame; both or nothing.  Free the paths with g_free().
 */
gboolean
lf_dfu_find_day_sky(
	LfVfs  *vfs,
	gint    sky_index,
	gint    frame,
	gchar **out_east,
	gchar **out_west
);

/*
 * lf_dfu_find_night_sky:
 * DaggerfallSky.TryLoadNightSkyTextures(), in its order: the set's
 * `NITEnnI0.IMG.png` (one picture on both halves), the sky index's
 * `NITEFULLnnI0.IMG.png`, then the east / west pairs
 * `NITEnnI0-0.IMG.png` / `-1` and `NITEFULLnnI0-0.IMG.png` / `-1`.
 * @out_east and @out_west may be the same file.  FALSE when none.
 */
gboolean
lf_dfu_find_night_sky(
	LfVfs  *vfs,
	gint    night_sky,
	gint    sky_index,
	gchar **out_east,
	gchar **out_west
);

G_END_DECLS

#endif /* LF_DFU_SIDECARS_PRIVATE_H */

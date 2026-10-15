/*
 * lf-test-data.h - synthetic Daggerfall files and ARENA2 trees for tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef LF_TEST_DATA_H
#define LF_TEST_DATA_H

#include <glib.h>

G_BEGIN_DECLS

/* 776-byte ART_PAL.COL: index i maps to (i, 255 - i, i / 2) */
GBytes *
lf_td_palette_col(void);

/*
 * lf_td_texture_archive:
 * A TEXTURE file with @n_records uncompressed single-frame records of
 * @width x @height; texel (x, y) of record r holds index (r + x + y) % 256.
 */
GBytes *
lf_td_texture_archive(
	guint n_records,
	guint width,
	guint height
);

/*
 * lf_td_quad_model:
 * A v2.7 ARCH3D model: one square face of side 10 Daggerfall units in
 * the XZ plane textured with (archive, record), UVs spanning the
 * texture size in texels (texture_w x texture_h).
 */
GBytes *
lf_td_quad_model(
	guint archive,
	guint record,
	guint texture_w,
	guint texture_h
);

/*
 * lf_td_make_arena2:
 * Creates <root>/ARENA2 with ART_PAL.COL, TEXTURE.210 (4 records of 8x4),
 * TEXTURE.302 (56 ground tiles of 4x4), TEXTURE.504 (4 nature flats of
 * 8x16) and ARCH3D.BSA holding model 1000 (a quad using TEXTURE.210
 * record 1).
 * Returns the ARENA2 path; free with g_free().
 */
gchar *
lf_td_make_arena2(const gchar *root);

/* recursive delete of a test directory */
void
lf_td_rm_rf(const gchar *path);

G_END_DECLS

#endif /* LF_TEST_DATA_H */

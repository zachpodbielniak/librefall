/*
 * lf-test-gltf.h - tiny glTF / GLB model files for the model replacement tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 unit U9.3.  Everything is generated: a cube with normals, UVs and
 * indices in an embedded binary buffer, optionally textured with an
 * embedded 2x2 PNG.  No file outside the test's temporary tree is read.
 */

#ifndef LF_TEST_GLTF_H
#define LF_TEST_GLTF_H

#include <glib.h>

G_BEGIN_DECLS

/* triangles of lf_tg_cube_glb() */
#define LF_TG_CUBE_TRIANGLES (12)

/*
 * lf_tg_cube_glb:
 * @size: edge length in metres (engine units)
 * @material_name: (nullable): name of the cube's material ("TEXTURE.210
 *   [Index=3]" draws a Daggerfall texture); NULL for an unnamed one
 * @rgba: (nullable): the material's base colour factor
 * @with_image: give the material an embedded 2x2 PNG base colour
 *   texture (MASK alpha mode)
 *
 * A GLB cube standing on the origin: x and z from -size / 2 to
 * size / 2, y from 0 to size, 24 vertices (4 per face with the face's
 * normal), UVs 0 .. 1 per face, 36 u16 indices counter-clockwise from
 * outside.
 */
GBytes *
lf_tg_cube_glb(
	gfloat        size,
	const gchar  *material_name,
	const gfloat *rgba,
	gboolean      with_image
);

/*
 * lf_tg_rigged_glb:
 *
 * Gaps G8.  A 2 x 2 m quad standing on the origin with one morph target
 * (its top-left corner moves up a metre), a one-second clip "wave" that
 * drives the target's weight from 0 to 1, and a material whose base
 * colour, metallic-roughness and normal textures are one embedded 2x2 PNG,
 * with a KHR_texture_transform that shifts the base colour's U by 0.5.
 */
GBytes *
lf_tg_rigged_glb(void);

/*
 * lf_tg_colored_glb:
 *
 * Gaps G8.  A 2 x 2 m quad with COLOR_0 (normalized u8 RGBA: red, green,
 * blue, white at half alpha on its four corners), no texture coordinates,
 * a white base colour and an emissive texture (an embedded 2x2 PNG) with
 * emissiveFactor (1, 0.5, 0) at KHR_materials_emissive_strength 2.
 */
GBytes *
lf_tg_colored_glb(void);

/* writes @bytes to @dir/@name (creating @dir), asserting success */
void
lf_tg_write(
	const gchar *dir,
	const gchar *name,
	GBytes      *bytes
);

/* writes a text file (a sidecar, a broken model) the same way */
void
lf_tg_write_text(
	const gchar *dir,
	const gchar *name,
	const gchar *text
);

G_END_DECLS

#endif /* LF_TEST_GLTF_H */

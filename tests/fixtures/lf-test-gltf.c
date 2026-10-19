/*
 * lf-test-gltf.c - tiny glTF / GLB model files for the model replacement tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * GLB layout (glTF 2.0 specification): a 12-byte header, a JSON chunk
 * padded with spaces, a BIN chunk padded with zeros.  The cube's binary
 * buffer holds positions (24 x VEC3), normals (24 x VEC3), UVs
 * (24 x VEC2), indices (36 x u16) and, with an image, the PNG.
 */

#include "fixtures/lf-test-gltf.h"

#include <glib/gstdio.h>
#include <graylib.h>
#include <string.h>

#define GLB_MAGIC      (0x46546C67u)
#define GLB_CHUNK_JSON (0x4E4F534Au)
#define GLB_CHUNK_BIN  (0x004E4942u)

static void
put_u32(
	GByteArray *out,
	guint32     value
){
	guint8 b[4];

	b[0] = (guint8)(value & 0xff);
	b[1] = (guint8)((value >> 8) & 0xff);
	b[2] = (guint8)((value >> 16) & 0xff);
	b[3] = (guint8)((value >> 24) & 0xff);
	g_byte_array_append(out, b, 4);
}

static void
put_f32(
	GByteArray *out,
	gfloat      value
){
	guint32 bits;

	memcpy(&bits, &value, 4);
	put_u32(out, bits);
}

static void
pad(
	GByteArray *out,
	guint8      with
){
	while (out->len % 4 != 0)
		g_byte_array_append(out, &with, 1);
}

/* the six faces: normal and one in-plane axis; the other is n x u */
static const gfloat face_normal[6][3] = {
	{ 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }
};
static const gfloat face_u[6][3] = {
	{ 0, 1, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 1 }, { 1, 0, 0 }, { 1, 0, 0 }
};

GBytes *
lf_tg_cube_glb(
	gfloat        size,
	const gchar  *material_name,
	const gfloat *rgba,
	gboolean      with_image
){
	static const gfloat corner[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
	static const gfloat uv[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
	g_autoptr(GByteArray) bin = NULL;
	g_autoptr(GString) json = NULL;
	g_autofree guint8 *png = NULL;
	GByteArray *glb;
	gsize png_size;
	gsize png_offset;
	gfloat h;
	guint f;
	guint k;
	guint pass;

	h = size / 2.0f;
	bin = g_byte_array_new();

	/* positions, then normals, then UVs */
	for (pass = 0; pass < 3; pass++) {
		for (f = 0; f < 6; f++) {
			const gfloat *n = face_normal[f];
			const gfloat *u = face_u[f];
			gfloat v[3];

			v[0] = n[1] * u[2] - n[2] * u[1];
			v[1] = n[2] * u[0] - n[0] * u[2];
			v[2] = n[0] * u[1] - n[1] * u[0];
			for (k = 0; k < 4; k++) {
				guint axis;

				if (pass == 2) {
					put_f32(bin, uv[k][0]);
					put_f32(bin, uv[k][1]);
					continue;
				}
				for (axis = 0; axis < 3; axis++) {
					gfloat value;

					if (pass == 1) {
						value = n[axis];
					} else {
						value = (n[axis] + corner[k][0] * u[axis] + corner[k][1] * v[axis]) * h;
						if (axis == 1)
							value += h;   /* stands on the origin */
					}
					put_f32(bin, value);
				}
			}
		}
	}
	/* indices: two counter-clockwise triangles per face */
	for (f = 0; f < 6; f++) {
		guint16 base = (guint16)(f * 4);
		guint16 tri[6];

		tri[0] = base;
		tri[1] = (guint16)(base + 1);
		tri[2] = (guint16)(base + 2);
		tri[3] = base;
		tri[4] = (guint16)(base + 2);
		tri[5] = (guint16)(base + 3);
		for (k = 0; k < 6; k++) {
			guint8 b[2];

			b[0] = (guint8)(tri[k] & 0xff);
			b[1] = (guint8)(tri[k] >> 8);
			g_byte_array_append(bin, b, 2);
		}
	}
	pad(bin, 0);

	png_offset = bin->len;
	png_size = 0;
	if (with_image) {
		static const guint8 pixels[16] = { 255, 0, 0, 255, 0, 255, 0, 255,
		                                   0, 0, 255, 255, 255, 255, 255, 0 };
		g_autoptr(GrlImage) image = NULL;

		image = grl_image_new_from_pixels(2, 2, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
		png = grl_image_export_to_memory(image, ".png", &png_size);
		g_assert_nonnull(png);
		g_byte_array_append(bin, png, (guint)png_size);
		pad(bin, 0);
	}

	json = g_string_new(NULL);
	g_string_append_printf(json,
		"{\"asset\":{\"version\":\"2.0\",\"generator\":\"librefall tests\"},"
		"\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
		"\"nodes\":[{\"name\":\"Cube\",\"mesh\":0}],"
		"\"buffers\":[{\"byteLength\":%u}],"
		"\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":768},"
		"{\"buffer\":0,\"byteOffset\":768,\"byteLength\":72}",
		bin->len);
	if (with_image)
		g_string_append_printf(json, ",{\"buffer\":0,\"byteOffset\":%" G_GSIZE_FORMAT
		                       ",\"byteLength\":%" G_GSIZE_FORMAT "}", png_offset, png_size);
	g_string_append(json, "],\"accessors\":["
		"{\"bufferView\":0,\"byteOffset\":0,\"componentType\":5126,\"count\":24,\"type\":\"VEC3\"},"
		"{\"bufferView\":0,\"byteOffset\":288,\"componentType\":5126,\"count\":24,\"type\":\"VEC3\"},"
		"{\"bufferView\":0,\"byteOffset\":576,\"componentType\":5126,\"count\":24,\"type\":\"VEC2\"},"
		"{\"bufferView\":1,\"componentType\":5123,\"count\":36,\"type\":\"SCALAR\"}],"
		"\"meshes\":[{\"name\":\"Cube\",\"primitives\":[{\"attributes\":"
		"{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},\"indices\":3,\"material\":0}]}],"
		"\"materials\":[{");
	if (material_name != NULL)
		g_string_append_printf(json, "\"name\":\"%s\",", material_name);
	g_string_append(json, "\"pbrMetallicRoughness\":{");
	if (rgba != NULL)
		g_string_append_printf(json, "\"baseColorFactor\":[%g,%g,%g,%g]%s",
		                       (gdouble)rgba[0], (gdouble)rgba[1], (gdouble)rgba[2],
		                       (gdouble)rgba[3], with_image ? "," : "");
	if (with_image)
		g_string_append(json, "\"baseColorTexture\":{\"index\":0}");
	g_string_append(json, "}");
	if (with_image)
		g_string_append(json, ",\"alphaMode\":\"MASK\"");
	g_string_append(json, "}]");
	if (with_image)
		g_string_append(json, ",\"images\":[{\"bufferView\":2,\"mimeType\":\"image/png\"}],"
		                "\"textures\":[{\"source\":0}]");
	g_string_append(json, "}");
	while (json->len % 4 != 0)
		g_string_append_c(json, ' ');

	glb = g_byte_array_new();
	put_u32(glb, GLB_MAGIC);
	put_u32(glb, 2);
	put_u32(glb, (guint32)(12 + 8 + json->len + 8 + bin->len));
	put_u32(glb, (guint32)json->len);
	put_u32(glb, GLB_CHUNK_JSON);
	g_byte_array_append(glb, (const guint8 *)json->str, (guint)json->len);
	put_u32(glb, bin->len);
	put_u32(glb, GLB_CHUNK_BIN);
	g_byte_array_append(glb, bin->data, bin->len);
	return g_byte_array_free_to_bytes(glb);
}

GBytes *
lf_tg_rigged_glb(void)
{
	static const gfloat positions[12] = { -1, 0, 0, 1, 0, 0, 1, 2, 0, -1, 2, 0 };
	static const gfloat normals[12] = { 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1 };
	static const gfloat uvs[8] = { 0, 1, 1, 1, 1, 0, 0, 0 };
	static const gfloat delta[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0 };
	static const gfloat times[2] = { 0, 1 };
	static const gfloat weights[2] = { 0, 1 };
	static const guint8 pixels[16] = { 255, 0, 0, 255, 0, 255, 0, 255,
	                                   0, 0, 255, 255, 255, 255, 255, 255 };
	g_autoptr(GByteArray) bin = NULL;
	g_autoptr(GString) json = NULL;
	g_autoptr(GrlImage) image = NULL;
	g_autofree guint8 *png = NULL;
	GByteArray *glb;
	gsize png_size;
	gsize png_offset;
	guint k;

	bin = g_byte_array_new();
	for (k = 0; k < 12; k++)
		put_f32(bin, positions[k]);            /* 0 .. 48 */
	for (k = 0; k < 12; k++)
		put_f32(bin, normals[k]);              /* 48 .. 96 */
	for (k = 0; k < 8; k++)
		put_f32(bin, uvs[k]);                  /* 96 .. 128 */
	for (k = 0; k < 12; k++)
		put_f32(bin, delta[k]);                /* 128 .. 176 */
	for (k = 0; k < 2; k++)
		put_f32(bin, times[k]);                /* 176 .. 184 */
	for (k = 0; k < 2; k++)
		put_f32(bin, weights[k]);              /* 184 .. 192 */
	{
		static const guint16 indices[6] = { 0, 1, 2, 0, 2, 3 };

		for (k = 0; k < 6; k++) {
			guint8 b[2];

			b[0] = (guint8)(indices[k] & 0xff);
			b[1] = (guint8)(indices[k] >> 8);
			g_byte_array_append(bin, b, 2);        /* 192 .. 204 */
		}
	}
	pad(bin, 0);
	png_offset = bin->len;
	image = grl_image_new_from_pixels(2, 2, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
	png = grl_image_export_to_memory(image, ".png", &png_size);
	g_assert_nonnull(png);
	g_byte_array_append(bin, png, (guint)png_size);
	pad(bin, 0);

	json = g_string_new(NULL);
	g_string_append_printf(json,
		"{\"asset\":{\"version\":\"2.0\",\"generator\":\"librefall tests\"},"
		"\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
		"\"nodes\":[{\"name\":\"Flag\",\"mesh\":0}],"
		"\"buffers\":[{\"byteLength\":%u}],"
		"\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":192},"
		"{\"buffer\":0,\"byteOffset\":192,\"byteLength\":12},"
		"{\"buffer\":0,\"byteOffset\":%" G_GSIZE_FORMAT ",\"byteLength\":%" G_GSIZE_FORMAT "}],"
		"\"accessors\":["
		"{\"bufferView\":0,\"byteOffset\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
		"{\"bufferView\":0,\"byteOffset\":48,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
		"{\"bufferView\":0,\"byteOffset\":96,\"componentType\":5126,\"count\":4,\"type\":\"VEC2\"},"
		"{\"bufferView\":0,\"byteOffset\":128,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
		"{\"bufferView\":0,\"byteOffset\":176,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\"},"
		"{\"bufferView\":0,\"byteOffset\":184,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\"},"
		"{\"bufferView\":1,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}],"
		"\"meshes\":[{\"name\":\"Flag\",\"weights\":[0],\"primitives\":[{\"attributes\":"
		"{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},\"indices\":6,\"material\":0,"
		"\"targets\":[{\"POSITION\":3}]}]}],"
		"\"animations\":[{\"name\":\"wave\",\"samplers\":[{\"input\":4,\"output\":5}],"
		"\"channels\":[{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"weights\"}}]}],"
		"\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0,"
		"\"extensions\":{\"KHR_texture_transform\":{\"offset\":[0.5,0]}}},"
		"\"metallicRoughnessTexture\":{\"index\":0},\"metallicFactor\":1,\"roughnessFactor\":0.5},"
		"\"normalTexture\":{\"index\":0},\"alphaMode\":\"MASK\"}],"
		"\"images\":[{\"bufferView\":2,\"mimeType\":\"image/png\"}],"
		"\"textures\":[{\"source\":0}]}",
		bin->len, png_offset, png_size);
	while (json->len % 4 != 0)
		g_string_append_c(json, ' ');

	glb = g_byte_array_new();
	put_u32(glb, GLB_MAGIC);
	put_u32(glb, 2);
	put_u32(glb, (guint32)(12 + 8 + json->len + 8 + bin->len));
	put_u32(glb, (guint32)json->len);
	put_u32(glb, GLB_CHUNK_JSON);
	g_byte_array_append(glb, (const guint8 *)json->str, (guint)json->len);
	put_u32(glb, bin->len);
	put_u32(glb, GLB_CHUNK_BIN);
	g_byte_array_append(glb, bin->data, bin->len);
	return g_byte_array_free_to_bytes(glb);
}

GBytes *
lf_tg_colored_glb(void)
{
	static const gfloat positions[12] = { -1, 0, 0, 1, 0, 0, 1, 2, 0, -1, 2, 0 };
	static const guint8 colors[16] = { 255, 0, 0, 255, 0, 255, 0, 255,
	                                   0, 0, 255, 255, 255, 255, 255, 128 };
	static const guint16 indices[6] = { 0, 1, 2, 0, 2, 3 };
	static const guint8 pixels[16] = { 255, 255, 255, 255, 0, 0, 0, 255,
	                                   0, 0, 0, 255, 255, 255, 255, 255 };
	g_autoptr(GByteArray) bin = NULL;
	g_autoptr(GString) json = NULL;
	g_autoptr(GrlImage) image = NULL;
	g_autofree guint8 *png = NULL;
	GByteArray *glb;
	gsize png_size;
	gsize png_offset;
	guint k;

	bin = g_byte_array_new();
	for (k = 0; k < 12; k++)
		put_f32(bin, positions[k]);              /* 0 .. 48 */
	g_byte_array_append(bin, colors, 16);        /* 48 .. 64 */
	for (k = 0; k < 6; k++) {
		guint8 b[2];

		b[0] = (guint8)(indices[k] & 0xff);
		b[1] = (guint8)(indices[k] >> 8);
		g_byte_array_append(bin, b, 2);          /* 64 .. 76 */
	}
	pad(bin, 0);
	png_offset = bin->len;
	image = grl_image_new_from_pixels(2, 2, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
	png = grl_image_export_to_memory(image, ".png", &png_size);
	g_assert_nonnull(png);
	g_byte_array_append(bin, png, (guint)png_size);
	pad(bin, 0);

	json = g_string_new(NULL);
	g_string_append_printf(json,
		"{\"asset\":{\"version\":\"2.0\",\"generator\":\"librefall tests\"},"
		"\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
		"\"nodes\":[{\"name\":\"Sign\",\"mesh\":0}],"
		"\"buffers\":[{\"byteLength\":%u}],"
		"\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":64},"
		"{\"buffer\":0,\"byteOffset\":64,\"byteLength\":12},"
		"{\"buffer\":0,\"byteOffset\":%" G_GSIZE_FORMAT ",\"byteLength\":%" G_GSIZE_FORMAT "}],"
		"\"accessors\":["
		"{\"bufferView\":0,\"byteOffset\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
		"{\"bufferView\":0,\"byteOffset\":48,\"componentType\":5121,\"normalized\":true,"
		"\"count\":4,\"type\":\"VEC4\"},"
		"{\"bufferView\":1,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}],"
		"\"meshes\":[{\"name\":\"Sign\",\"primitives\":[{\"attributes\":"
		"{\"POSITION\":0,\"COLOR_0\":1},\"indices\":2,\"material\":0}]}],"
		"\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,1,1,1]},"
		"\"emissiveTexture\":{\"index\":0},\"emissiveFactor\":[1,0.5,0],"
		"\"extensions\":{\"KHR_materials_emissive_strength\":{\"emissiveStrength\":2}}}],"
		"\"extensionsUsed\":[\"KHR_materials_emissive_strength\"],"
		"\"images\":[{\"bufferView\":2,\"mimeType\":\"image/png\"}],"
		"\"textures\":[{\"source\":0}]}",
		bin->len, png_offset, png_size);
	while (json->len % 4 != 0)
		g_string_append_c(json, ' ');

	glb = g_byte_array_new();
	put_u32(glb, GLB_MAGIC);
	put_u32(glb, 2);
	put_u32(glb, (guint32)(12 + 8 + json->len + 8 + bin->len));
	put_u32(glb, (guint32)json->len);
	put_u32(glb, GLB_CHUNK_JSON);
	g_byte_array_append(glb, (const guint8 *)json->str, (guint)json->len);
	put_u32(glb, bin->len);
	put_u32(glb, GLB_CHUNK_BIN);
	g_byte_array_append(glb, bin->data, bin->len);
	return g_byte_array_free_to_bytes(glb);
}

void
lf_tg_write(
	const gchar *dir,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;

	g_assert_cmpint(g_mkdir_with_parents(dir, 0755), ==, 0);
	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), NULL));
}

void
lf_tg_write_text(
	const gchar *dir,
	const gchar *name,
	const gchar *text
){
	g_autoptr(GBytes) bytes = NULL;

	bytes = g_bytes_new(text, strlen(text));
	lf_tg_write(dir, name, bytes);
}

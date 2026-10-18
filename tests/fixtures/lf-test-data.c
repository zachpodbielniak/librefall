/*
 * lf-test-data.c - synthetic Daggerfall files and ARENA2 trees for tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-writer.h"

#include <glib/gstdio.h>

GBytes *
lf_td_palette_col(void)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_zeros(b, 8);
	for (i = 0; i < 256; i++) {
		lf_tw_u8(b, (guint8)i);
		lf_tw_u8(b, (guint8)(255 - i));
		lf_tw_u8(b, (guint8)(i / 2));
	}
	return g_byte_array_free_to_bytes(b);
}

GBytes *
lf_td_texture_archive(
	guint n_records,
	guint width,
	guint height
){
	GByteArray *b;
	guint r;

	g_assert(width <= 256);

	b = g_byte_array_new();
	lf_tw_i16(b, (gint16)n_records);
	lf_tw_fixed(b, "synthetic", 24);
	for (r = 0; r < n_records; r++) {
		lf_tw_i16(b, 0);
		lf_tw_i32(b, 0);
		lf_tw_i16(b, 0);
		lf_tw_i32(b, 0);
		lf_tw_zeros(b, 8);
	}

	for (r = 0; r < n_records; r++) {
		gsize pos;
		guint y;

		pos = b->len;
		lf_tw_patch_u32(b, 26 + r * 20 + 2, (guint32)pos);
		lf_tw_i16(b, 0);
		lf_tw_i16(b, 0);
		lf_tw_i16(b, (gint16)width);
		lf_tw_i16(b, (gint16)height);
		lf_tw_u16(b, 0);          /* uncompressed */
		lf_tw_u32(b, 0);
		lf_tw_u32(b, 28);         /* data follows the header */
		lf_tw_i16(b, 1);
		lf_tw_u16(b, 1);          /* one frame */
		lf_tw_i16(b, 0);
		lf_tw_i16(b, 0);
		lf_tw_i16(b, 0);

		for (y = 0; y < height; y++) {
			guint x;

			for (x = 0; x < width; x++)
				lf_tw_u8(b, (guint8)((r + x + y) % 256));
			lf_tw_zeros(b, 256 - width);
		}
	}
	return g_byte_array_free_to_bytes(b);
}

/* model_from_points: a v2.7 ARCH3D model of one face through @pts (raw
 * units, 256 to a Daggerfall unit) with the plane normal @normal */
static GBytes *
model_from_points(
	guint        archive,
	guint        record,
	guint        texture_w,
	guint        texture_h,
	const gint32 pts[4][3],
	const gint32 *normal
){
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_fixed(b, "v2.7", 4);
	lf_tw_i32(b, 4);
	lf_tw_i32(b, 1);
	lf_tw_u32(b, 256 * 8);
	lf_tw_zeros(b, 8);
	lf_tw_i32(b, 0);
	lf_tw_i32(b, 0);
	lf_tw_i32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_zeros(b, 8);
	lf_tw_i32(b, 64);                 /* points */
	lf_tw_i32(b, 64 + 48);            /* normals */
	lf_tw_u32(b, 0);
	lf_tw_i32(b, 64 + 48 + 12);       /* planes */

	for (i = 0; i < 4; i++) {
		lf_tw_i32(b, pts[i][0]);
		lf_tw_i32(b, pts[i][1]);
		lf_tw_i32(b, pts[i][2]);
	}
	lf_tw_i32(b, normal[0]);
	lf_tw_i32(b, normal[1]);
	lf_tw_i32(b, normal[2]);

	lf_tw_u8(b, 4);
	lf_tw_u8(b, 0);
	lf_tw_u16(b, (guint16)((archive << 7) | (record & 0x7f)));
	lf_tw_u32(b, 0);
	/* UVs in 1/16 texels: corner 0 absolute, then deltas */
	lf_tw_i32(b, 0);
	lf_tw_i16(b, 0);
	lf_tw_i16(b, 0);
	lf_tw_i32(b, 12);
	lf_tw_i16(b, (gint16)(texture_w * 16));
	lf_tw_i16(b, 0);
	lf_tw_i32(b, 24);
	lf_tw_i16(b, 0);
	lf_tw_i16(b, (gint16)(texture_h * 16));
	lf_tw_i32(b, 36);
	lf_tw_i16(b, 0);
	lf_tw_i16(b, 0);

	return g_byte_array_free_to_bytes(b);
}

/* quad_model: lf_td_quad_model() with the face at raw height @raw_y */
static GBytes *
quad_model(
	guint  archive,
	guint  record,
	guint  texture_w,
	guint  texture_h,
	gint32 raw_y
){
	gint32 pts[4][3] = {
		{ 0, 0, 0 }, { 2560, 0, 0 }, { 2560, 0, 2560 }, { 0, 0, 2560 }
	};
	static const gint32 normal[3] = { 0, -256, 0 };
	guint i;

	for (i = 0; i < 4; i++)
		pts[i][1] += raw_y;
	return model_from_points(archive, record, texture_w, texture_h, pts, normal);
}

GBytes *
lf_td_wall_model(
	guint archive,
	guint record,
	guint texture_w,
	guint texture_h,
	guint width_units,
	guint height_units
){
	gint32 w;
	gint32 h;
	gint32 pts[4][3];
	static const gint32 normal[3] = { 0, 0, 256 };
	/* a vertical face in the XY plane, rising from the origin (Daggerfall Y points down) */
	w = (gint32)width_units * 256;
	h = (gint32)height_units * 256;
	pts[0][0] = 0;  pts[0][1] = 0;  pts[0][2] = 0;
	pts[1][0] = w;  pts[1][1] = 0;  pts[1][2] = 0;
	pts[2][0] = w;  pts[2][1] = -h; pts[2][2] = 0;
	pts[3][0] = 0;  pts[3][1] = -h; pts[3][2] = 0;
	return model_from_points(archive, record, texture_w, texture_h, pts, normal);
}

GBytes *
lf_td_quad_model(
	guint archive,
	guint record,
	guint texture_w,
	guint texture_h
){
	return quad_model(archive, record, texture_w, texture_h, 0);
}

GBytes *
lf_td_quad_model_at(
	guint  archive,
	guint  record,
	guint  texture_w,
	guint  texture_h,
	gfloat y
){
	return quad_model(archive, record, texture_w, texture_h, (gint32)(y * 256.0f));
}

static void
write_bytes(
	const gchar *dir,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;

	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), NULL));
}

gchar *
lf_td_make_arena2(const gchar *root)
{
	gchar *arena2;
	g_autoptr(GBytes) palette = NULL;
	g_autoptr(GBytes) texture = NULL;
	g_autoptr(GBytes) model = NULL;
	g_autoptr(GBytes) arch3d = NULL;
	guint32 ids[1];
	GBytes *records[1];

	arena2 = g_build_filename(root, "ARENA2", NULL);
	g_assert_cmpint(g_mkdir_with_parents(arena2, 0700), ==, 0);

	palette = lf_td_palette_col();
	texture = lf_td_texture_archive(4, 8, 4);
	model = lf_td_quad_model(210, 1, 8, 4);
	ids[0] = 1000;
	records[0] = model;
	arch3d = lf_tw_bsa_numbers(1, ids, records);

	write_bytes(arena2, "ART_PAL.COL", palette);
	write_bytes(arena2, "TEXTURE.210", texture);
	write_bytes(arena2, "ARCH3D.BSA", arch3d);

	/* ground (temperate) and nature (temperate woodland) archives */
	{
		g_autoptr(GBytes) ground = NULL;
		g_autoptr(GBytes) nature = NULL;

		ground = lf_td_texture_archive(56, 4, 4);
		nature = lf_td_texture_archive(4, 8, 16);
		write_bytes(arena2, "TEXTURE.302", ground);
		write_bytes(arena2, "TEXTURE.504", nature);
	}
	return arena2;
}

void
lf_td_rm_rf(const gchar *path)
{
	g_autoptr(GDir) dir = NULL;
	const gchar *entry;

	if (g_file_test(path, G_FILE_TEST_IS_SYMLINK) ||
	    !g_file_test(path, G_FILE_TEST_IS_DIR)) {
		g_unlink(path);
		return;
	}

	dir = g_dir_open(path, 0, NULL);
	while (dir != NULL && (entry = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *child = NULL;

		child = g_build_filename(path, entry, NULL);
		lf_td_rm_rf(child);
	}
	g_rmdir(path);
}

void
lf_td_add_interior_data(const gchar *arena2)
{
	g_autoptr(GBytes) door_tex = NULL;
	g_autoptr(GBytes) village_tex = NULL;
	g_autoptr(GBytes) editor_tex = NULL;
	g_autoptr(GBytes) furniture_tex = NULL;
	g_autoptr(GBytes) people_tex = NULL;
	g_autoptr(GBytes) arch3d = NULL;
	g_autoptr(GBytes) plain = NULL;
	g_autoptr(GBytes) door = NULL;
	g_autoptr(GBytes) prop = NULL;
	g_autoptr(GBytes) action_door = NULL;
	guint32 ids[4];
	GBytes *records[4];

	door_tex = lf_td_texture_archive(4, 8, 8);
	village_tex = lf_td_texture_archive(4, 8, 8);
	editor_tex = lf_td_texture_archive(23, 8, 16);
	furniture_tex = lf_td_texture_archive(4, 8, 8);
	people_tex = lf_td_texture_archive(4, 8, 32);
	write_bytes(arena2, "TEXTURE.074", door_tex);
	write_bytes(arena2, "TEXTURE.064", village_tex);
	write_bytes(arena2, "TEXTURE.199", editor_tex);
	write_bytes(arena2, "TEXTURE.205", furniture_tex);
	write_bytes(arena2, "TEXTURE.182", people_tex);

	/* same model 1000 as lf_td_make_arena2(), plus the interior ones */
	plain = lf_td_quad_model(210, 1, 8, 4);
	door = lf_td_quad_model(74, 0, 8, 8);
	prop = lf_td_quad_model_at(64, 0, 8, 8, 5.0f);
	action_door = lf_td_quad_model(210, 2, 8, 4);
	ids[0] = 1000;
	ids[1] = 2000;
	ids[2] = 3000;
	ids[3] = 9001;
	records[0] = plain;
	records[1] = door;
	records[2] = prop;
	records[3] = action_door;
	arch3d = lf_tw_bsa_numbers(4, ids, records);
	write_bytes(arena2, "ARCH3D.BSA", arch3d);
}

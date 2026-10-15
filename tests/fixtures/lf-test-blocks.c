/*
 * lf-test-blocks.c - minimal synthetic RMB and RDB blocks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Layouts follow Daggerfall Unity's BlocksFile readers; see
 * docs/formats/blocks.org.
 */

#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-writer.h"

#define RDB_ROOTS_OFFSET (20 + 750 * 8 + 750 * 4 + 512)

/* 66-byte RmbBlock3dObjectRecord; model id = id1 * 100 + id2 */
static void
write_model(
	GByteArray *b,
	guint32     model_id,
	gint32      x,
	gint32      y,
	gint32      z
){
	lf_tw_i16(b, (gint16)(model_id / 100));
	lf_tw_u8(b, (guint8)(model_id % 100));
	lf_tw_u8(b, 3);
	lf_tw_zeros(b, 12 + 8);
	lf_tw_i32(b, x);
	lf_tw_i32(b, y);
	lf_tw_i32(b, z);
	lf_tw_i32(b, x);
	lf_tw_i32(b, y);
	lf_tw_i32(b, z);
	lf_tw_u32(b, 0);
	lf_tw_i16(b, 0);
	lf_tw_u16(b, 0);
	lf_tw_zeros(b, 4 + 4 + 2);
}

static void
write_flat(
	GByteArray *b,
	gint32      x,
	gint32      y,
	gint32      z,
	guint16     archive,
	guint16     record
){
	lf_tw_i32(b, x);
	lf_tw_i32(b, y);
	lf_tw_i32(b, z);
	lf_tw_u16(b, (guint16)(archive << 7 | record));
	lf_tw_i16(b, 0);
	lf_tw_u8(b, 0);
}

static void
write_part_header(
	GByteArray *b,
	guint8      models
){
	lf_tw_u8(b, models);
	lf_tw_zeros(b, 4 + 12);
}

GBytes *
lf_tb_rmb(
	guint32 model_id,
	gint32  building_x,
	gint32  building_z,
	gint32  building_rotation
){
	GByteArray *b;
	gsize sizes;
	gsize start;
	guint i;

	b = g_byte_array_new();
	lf_tw_u8(b, 1);     /* buildings */
	lf_tw_u8(b, 0);     /* misc models */
	lf_tw_u8(b, 1);     /* misc flats */

	for (i = 0; i < 32; i++) {
		lf_tw_u32(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_i32(b, i == 0 ? building_x : 0);
		lf_tw_i32(b, i == 0 ? building_z : 0);
		lf_tw_i32(b, i == 0 ? building_rotation : 0);
	}
	lf_tw_zeros(b, 32 * 26);   /* building data */
	lf_tw_zeros(b, 32 * 4);    /* section 2 */
	sizes = b->len;
	lf_tw_zeros(b, 32 * 4);

	lf_tw_zeros(b, 8);
	for (i = 0; i < 256; i++)
		lf_tw_u8(b, i == 2 * 16 + 3 ? 0xc5 : 0x02);
	for (i = 0; i < 256; i++)
		lf_tw_u8(b, i == 0 ? 4 * (1 + 1) : 0xff);
	lf_tw_zeros(b, 4096);
	lf_tw_fixed(b, "TEST.RMB", 13);
	lf_tw_zeros(b, 32 * 13);

	start = b->len;
	write_part_header(b, 1);
	write_model(b, model_id, 0, 0, 0);
	write_part_header(b, 0);
	lf_tw_patch_u32(b, sizes, (guint32)(b->len - start));

	write_flat(b, 100, 0, 200, 210, 1);
	return g_byte_array_free_to_bytes(b);
}

GBytes *
lf_tb_rdb(
	guint32 model_id,
	gint32  y_rotation
){
	GByteArray *b;
	gchar id[8];
	gsize objects;
	gsize resources;
	gsize unknown_header;
	gsize unknown;
	guint i;

	b = g_byte_array_new();
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 1);
	lf_tw_u32(b, 1);
	lf_tw_u32(b, RDB_ROOTS_OFFSET);
	lf_tw_u32(b, 0);

	g_snprintf(id, sizeof(id), "%05u", model_id);
	for (i = 0; i < 750; i++) {
		lf_tw_fixed(b, i == 0 ? id : "", 5);
		lf_tw_fixed(b, "", 3);
	}
	lf_tw_zeros(b, 750 * 4);

	/* object header; the unknown list follows the resources */
	unknown_header = b->len;
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 1);
	lf_tw_u32(b, 2);
	lf_tw_u32(b, 3);
	lf_tw_u32(b, 4);
	lf_tw_zeros(b, 32);
	lf_tw_fixed(b, "DAGR", 4);
	lf_tw_zeros(b, 456);
	g_assert(b->len == RDB_ROOTS_OFFSET);

	objects = RDB_ROOTS_OFFSET + 4;
	resources = objects + 4 * 25;
	lf_tw_i32(b, (gint32)objects);

	/* four objects, doubly linked: model, start flat, light flat, light */
	{
		static const guint8 types[4] = { 1, 3, 3, 2 };
		static const gint32 pos[4][3] = {
			{ 0, 0, 0 }, { 256, -64, 512 }, { 0, -128, 0 }, { 16, 0, 16 }
		};
		static const gsize sizes[4] = { 23, 11, 11, 10 };
		gsize res;

		res = resources;
		for (i = 0; i < 4; i++) {
			lf_tw_i32(b, i < 3 ? (gint32)(objects + (i + 1) * 25) : -1);
			lf_tw_i32(b, i > 0 ? (gint32)(objects + (i - 1) * 25) : -1);
			lf_tw_i32(b, pos[i][0]);
			lf_tw_i32(b, pos[i][1]);
			lf_tw_i32(b, pos[i][2]);
			lf_tw_u8(b, types[i]);
			lf_tw_u32(b, (guint32)res);
			res += sizes[i];
		}
	}

	/* model resource (23 bytes) */
	lf_tw_i32(b, 0);
	lf_tw_i32(b, y_rotation);
	lf_tw_i32(b, 0);
	lf_tw_u16(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_i32(b, 0);

	/* flat resources (11 bytes each) */
	lf_tw_u16(b, (guint16)(199 << 7 | 10));
	lf_tw_zeros(b, 4);
	lf_tw_i32(b, -1);
	lf_tw_u8(b, 0);
	lf_tw_u16(b, (guint16)(210 << 7 | 1));
	lf_tw_zeros(b, 4);
	lf_tw_i32(b, -1);
	lf_tw_u8(b, 0);

	/* light resource (10 bytes) */
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u16(b, 512);

	/* unknown list: one stored entry and a terminator */
	unknown = b->len;
	lf_tw_patch_u32(b, unknown_header, (guint32)unknown);
	lf_tw_i32(b, (gint32)(unknown + 10));
	lf_tw_i16(b, 1);
	lf_tw_i32(b, 0);
	lf_tw_i32(b, -1);
	lf_tw_i16(b, 0);
	lf_tw_i32(b, 0);

	return g_byte_array_free_to_bytes(b);
}

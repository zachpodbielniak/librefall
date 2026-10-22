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

static GBytes *
build_rmb(
	guint32  model_id,
	gint32   building_x,
	gint32   building_z,
	gint32   building_rotation,
	gboolean editor_markers
){
	GByteArray *b;
	gsize sizes;
	gsize start;
	guint i;

	b = g_byte_array_new();
	lf_tw_u8(b, 1);     /* buildings */
	lf_tw_u8(b, 0);     /* misc models */
	lf_tw_u8(b, editor_markers ? 3 : 1);     /* misc flats */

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
	if (editor_markers) {
		write_flat(b, 300, 0, 400, 199, 10);   /* start marker */
		write_flat(b, 500, 0, 600, 199, 8);    /* enter marker */
	}
	return g_byte_array_free_to_bytes(b);
}

GBytes *
lf_tb_rmb(
	guint32 model_id,
	gint32  building_x,
	gint32  building_z,
	gint32  building_rotation
){
	return build_rmb(model_id, building_x, building_z, building_rotation, FALSE);
}

GBytes *
lf_tb_rmb_with_markers(guint32 model_id)
{
	return build_rmb(model_id, 0, 0, 0, TRUE);
}

/* RmbBlock3dObjectRecord with an object type and Y rotation */
static void
write_model_full(
	GByteArray *b,
	guint32     model_id,
	guint8      object_type,
	gint32      x,
	gint32      y,
	gint32      z,
	gint16      y_rotation
){
	lf_tw_i16(b, (gint16)(model_id / 100));
	lf_tw_u8(b, (guint8)(model_id % 100));
	lf_tw_u8(b, object_type);
	lf_tw_zeros(b, 12 + 8);
	lf_tw_i32(b, x);
	lf_tw_i32(b, y);
	lf_tw_i32(b, z);
	lf_tw_i32(b, x);
	lf_tw_i32(b, y);
	lf_tw_i32(b, z);
	lf_tw_u32(b, 0);
	lf_tw_i16(b, y_rotation);
	lf_tw_u16(b, 0);
	lf_tw_zeros(b, 4 + 4 + 2);
}

/* RmbBlockHeader with every record count */
static void
write_full_header(
	GByteArray *b,
	guint8      models,
	guint8      flats,
	guint8      section3,
	guint8      people,
	guint8      doors
){
	lf_tw_u8(b, models);
	lf_tw_u8(b, flats);
	lf_tw_u8(b, section3);
	lf_tw_u8(b, people);
	lf_tw_u8(b, doors);
	lf_tw_zeros(b, 12);
}

GBytes *
lf_tb_rmb_interior(gboolean enter_marker)
{
	return lf_tb_rmb_interior_exterior(enter_marker, 1000);
}

GBytes *
lf_tb_rmb_interior_exterior(
	gboolean enter_marker,
	guint32  exterior_model
){
	GByteArray *b;
	gsize sizes;
	gsize start;
	guint i;

	b = g_byte_array_new();
	lf_tw_u8(b, 2);     /* buildings */
	lf_tw_u8(b, 0);     /* misc models */
	lf_tw_u8(b, 0);     /* misc flats */

	for (i = 0; i < 32; i++) {
		lf_tw_u32(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_i32(b, i == 1 ? 2048 : 0);
		lf_tw_i32(b, i == 1 ? 1024 : 0);
		lf_tw_i32(b, 0);
	}

	/* building data: 24 bytes, then type and quality */
	for (i = 0; i < 32; i++) {
		lf_tw_zeros(b, 24);
		lf_tw_u8(b, i == 1 ? 15 : 17);
		lf_tw_u8(b, 0);
	}
	lf_tw_zeros(b, 32 * 4);    /* section 2 */
	sizes = b->len;
	lf_tw_zeros(b, 32 * 4);

	lf_tw_zeros(b, 8);
	lf_tw_zeros(b, 256);       /* ground tiles */
	for (i = 0; i < 256; i++)
		lf_tw_u8(b, 0xff);
	lf_tw_zeros(b, 4096);
	lf_tw_fixed(b, "TEST.RMB", 13);
	lf_tw_zeros(b, 32 * 13);

	/* building 0: exterior model, empty interior */
	start = b->len;
	write_full_header(b, 1, 0, 0, 0, 0);
	write_model_full(b, 1000, 0, 0, 0, 0, 0);
	write_full_header(b, 0, 0, 0, 0, 0);
	lf_tw_patch_u32(b, sizes, (guint32)(b->len - start));

	/* building 1 */
	start = b->len;
	write_full_header(b, 1, 0, 0, 0, 0);
	write_model_full(b, exterior_model, 0, 0, 0, 0, 0);

	write_full_header(b, 4, 7, 1, 1, 1);
	write_model_full(b, 1000, 0, 100, -40, 200, 0);
	write_model_full(b, 2000, 0, 0, 0, 0, 512);
	write_model_full(b, 3000, 3, 300, -40, 400, 0);
	write_model_full(b, 31000, 0, 0, 0, 0, 0);

	write_flat(b, 64, -32, 128, 199, enter_marker ? 8 : 4);
	write_flat(b, 500, 0, 500, 199, 4);
	write_flat(b, 10, 0, 10, 199, 19);
	write_flat(b, 20, 0, 20, 199, 21);
	write_flat(b, 20, -100, 20, 199, 22);
	write_flat(b, 256, -128, 256, 210, 3);
	write_flat(b, 32, 0, 64, 205, 0);

	/* section 3 */
	lf_tw_i32(b, 16);
	lf_tw_i32(b, -8);
	lf_tw_i32(b, 24);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_i16(b, 0);

	/* people: same layout as flats */
	write_flat(b, 400, 0, 300, 182, 2);

	/* door */
	lf_tw_i32(b, 128);
	lf_tw_i32(b, 0);
	lf_tw_i32(b, 256);
	lf_tw_i16(b, 256);
	lf_tw_i16(b, 0);
	lf_tw_u8(b, 6);
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_patch_u32(b, sizes + 4, (guint32)(b->len - start));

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

/* --- lf_tb_rdb_actions (M2 scene geometry) --- */

typedef struct {
	guint8  type;           /* 1 model, 3 flat */
	gint32  pos[3];
	guint16 model_index;    /* models */
	gint32  y_rotation;
	guint32 trigger_lock;
	guint8  sound;
	gboolean action;        /* models: has an action record */
	guint8  axis;
	guint16 duration;
	guint16 magnitude;
	gint    next;           /* object index, -1 none */
	guint8  flags;
	guint16 archive;        /* flats */
	guint16 record;
	guint16 flat_flags;
	guint8  flat_action;
} ActionObject;

static const ActionObject action_objects[LF_TB_RDB_N_OBJECTS] = {
	/* type pos             mi  yrot  trig  snd act  axis dur mag next flags arch rec fflags fact */
	{ 1, { 0, 0, 0 },        0, 0,    0,    0, FALSE, 0, 0,  0,   -1, 0,    0,   0,  0, 0 },
	{ 1, { 100, 0, 0 },      1, 512,  0x30, 0, FALSE, 0, 0,  0,   -1, 0,    0,   0,  0, 0 },
	{ 1, { 0, 0, 0 },        2, 0,    2,    5, TRUE,  1, 40, 64,  3,  0x01, 0,   0,  0, 0 },
	{ 1, { 0, -64, 300 },    2, 512,  0,    0, TRUE,  6, 20, 512, 4,  0x08, 0,   0,  0, 0 },
	{ 3, { 50, -20, 60 },    0, 0,    0,    0, FALSE, 0, 0,  0,   -1, 0,    199, 11, 0, 0 },
	{ 3, { 10, -30, 10 },    0, 0,    0,    0, FALSE, 0, 0,  0,   -1, 0,    210, 1,  2, 0x0B },
	{ 1, { 0, 0, 200 },      3, 0,    0,    0, FALSE, 0, 0,  0,   -1, 0,    0,   0,  0, 0 },
	{ 1, { 400, 0, 0 },      4, 0,    0,    0, FALSE, 0, 0,  0,   -1, 0,    0,   0,  0, 0 },
	{ 1, { 600, 0, 0 },      5, 0,    0,    0, FALSE, 0, 0,  0,   -1, 0,    0,   0,  0, 0 },
	{ 1, { 800, 0, 0 },      1, 0,    0x10, 0, TRUE,  0, 0,  0,   -1, 0x12, 0,   0,  0, 0 }
};

#define ACTION_OBJECTS_START (RDB_ROOTS_OFFSET + 4)

gint32
lf_tb_rdb_actions_offset(guint index)
{
	return (gint32)(ACTION_OBJECTS_START + index * 25);
}

GBytes *
lf_tb_rdb_actions(void)
{
	static const guint32 refs[6] = { 1000, 9001, 1000, 70300, 42500, 41409 };
	static const gchar * const descs[6] = { "", "DOR", "", "", "", "" };
	GByteArray *b;
	gsize unknown_header;
	gsize resources;
	gsize actions;
	gsize res;
	gsize act;
	gsize unknown;
	guint i;

	b = g_byte_array_new();
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 1);
	lf_tw_u32(b, 1);
	lf_tw_u32(b, RDB_ROOTS_OFFSET);
	lf_tw_u32(b, 0);

	for (i = 0; i < 750; i++) {
		gchar id[8];

		if (i < G_N_ELEMENTS(refs))
			g_snprintf(id, sizeof(id), "%05u", refs[i]);
		else
			id[0] = '\0';
		lf_tw_fixed(b, id, 5);
		lf_tw_fixed(b, i < G_N_ELEMENTS(descs) ? descs[i] : "", 3);
	}
	lf_tw_zeros(b, 750 * 4);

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

	lf_tw_i32(b, ACTION_OBJECTS_START);

	/* resources follow the objects; action records follow the resources */
	resources = ACTION_OBJECTS_START + LF_TB_RDB_N_OBJECTS * 25;
	actions = resources;
	for (i = 0; i < LF_TB_RDB_N_OBJECTS; i++)
		actions += action_objects[i].type == 1 ? 23 : 11;

	/* objects: doubly linked list in index order */
	res = resources;
	for (i = 0; i < LF_TB_RDB_N_OBJECTS; i++) {
		const ActionObject *o;

		o = &action_objects[i];
		lf_tw_i32(b, i + 1 < LF_TB_RDB_N_OBJECTS ? lf_tb_rdb_actions_offset(i + 1) : -1);
		lf_tw_i32(b, i > 0 ? lf_tb_rdb_actions_offset(i - 1) : -1);
		lf_tw_i32(b, o->pos[0]);
		lf_tw_i32(b, o->pos[1]);
		lf_tw_i32(b, o->pos[2]);
		lf_tw_u8(b, o->type);
		lf_tw_u32(b, (guint32)res);
		res += o->type == 1 ? 23 : 11;
	}
	g_assert(b->len == resources);

	/* resources */
	act = actions;
	for (i = 0; i < LF_TB_RDB_N_OBJECTS; i++) {
		const ActionObject *o;

		o = &action_objects[i];
		if (o->type == 1) {
			lf_tw_i32(b, 0);
			lf_tw_i32(b, o->y_rotation);
			lf_tw_i32(b, 0);
			lf_tw_u16(b, o->model_index);
			lf_tw_u32(b, o->trigger_lock);
			lf_tw_u8(b, o->sound);
			lf_tw_i32(b, o->action ? (gint32)act : 0);
			if (o->action)
				act += 10;
		} else {
			lf_tw_u16(b, (guint16)(o->archive << 7 | o->record));
			lf_tw_u16(b, o->flat_flags);
			lf_tw_u8(b, 0);
			lf_tw_u8(b, 0);
			lf_tw_i32(b, -1);
			lf_tw_u8(b, o->flat_action);
		}
	}
	g_assert(b->len == actions);

	/* action records */
	for (i = 0; i < LF_TB_RDB_N_OBJECTS; i++) {
		const ActionObject *o;

		o = &action_objects[i];
		if (o->type != 1 || !o->action)
			continue;
		lf_tw_u8(b, o->axis);
		lf_tw_u16(b, o->duration);
		lf_tw_u16(b, o->magnitude);
		lf_tw_i32(b, o->next >= 0 ? lf_tb_rdb_actions_offset((guint)o->next) : -1);
		lf_tw_u8(b, o->flags);
	}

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

/* --- lf_tb_rdb_spawns (M3 contract: enemy and treasure markers) --- */

typedef struct {
	guint8  type;        /* 1 model, 3 flat */
	gint32  pos[3];
	guint16 archive;     /* flats */
	guint16 record;
	guint8  magnitude;
	guint8  sound_index;
} SpawnObject;

static const SpawnObject spawn_objects[LF_TB_SPAWN_N_OBJECTS] = {
	{ 1, { 0, 0, 0 },       0,   0,  0, 0 },
	{ 3, { 0, -64, 0 },     199, 10, 0, 0 },
	{ 3, { 100, 0, 100 },   199, 16, 1, 0x83 },
	{ 3, { 200, 0, 100 },   199, 15, 0, 0 },
	{ 3, { 300, 0, 100 },   199, 19, 0, 0 },
	{ 3, { 400, 0, 100 },   216, 2,  0, 0 }
};

gint32
lf_tb_rdb_spawns_offset(guint index)
{
	return (gint32)(ACTION_OBJECTS_START + index * 25);
}

GBytes *
lf_tb_rdb_spawns(void)
{
	GByteArray *b;
	gsize unknown_header;
	gsize resources;
	gsize res;
	gsize unknown;
	guint i;

	b = g_byte_array_new();
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 1);
	lf_tw_u32(b, 1);
	lf_tw_u32(b, RDB_ROOTS_OFFSET);
	lf_tw_u32(b, 0);

	/* model references: 0 = 1000 */
	for (i = 0; i < 750; i++) {
		lf_tw_fixed(b, i == 0 ? "01000" : "", 5);
		lf_tw_fixed(b, "", 3);
	}
	lf_tw_zeros(b, 750 * 4);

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

	lf_tw_i32(b, ACTION_OBJECTS_START);

	/* objects: doubly linked list in index order */
	resources = ACTION_OBJECTS_START + LF_TB_SPAWN_N_OBJECTS * 25;
	res = resources;
	for (i = 0; i < LF_TB_SPAWN_N_OBJECTS; i++) {
		const SpawnObject *o;

		o = &spawn_objects[i];
		lf_tw_i32(b, i + 1 < LF_TB_SPAWN_N_OBJECTS ? lf_tb_rdb_spawns_offset(i + 1) : -1);
		lf_tw_i32(b, i > 0 ? lf_tb_rdb_spawns_offset(i - 1) : -1);
		lf_tw_i32(b, o->pos[0]);
		lf_tw_i32(b, o->pos[1]);
		lf_tw_i32(b, o->pos[2]);
		lf_tw_u8(b, o->type);
		lf_tw_u32(b, (guint32)res);
		res += o->type == 1 ? 23 : 11;
	}
	g_assert(b->len == resources);

	/* resources: the floor model, then flats (magnitude, sound index) */
	for (i = 0; i < LF_TB_SPAWN_N_OBJECTS; i++) {
		const SpawnObject *o;

		o = &spawn_objects[i];
		if (o->type == 1) {
			lf_tw_i32(b, 0);
			lf_tw_i32(b, 0);
			lf_tw_i32(b, 0);
			lf_tw_u16(b, 0);
			lf_tw_u32(b, 0);
			lf_tw_u8(b, 0);
			lf_tw_i32(b, 0);
		} else {
			lf_tw_u16(b, (guint16)(o->archive << 7 | o->record));
			lf_tw_u16(b, 0);
			lf_tw_u8(b, o->magnitude);
			lf_tw_u8(b, o->sound_index);
			lf_tw_i32(b, -1);
			lf_tw_u8(b, 0);
		}
	}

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

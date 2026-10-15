/*
 * test-formats-blocks.c - BLOCKS.BSA (RMB, RDB, RDI) reader tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every record here is synthesized byte by byte following Daggerfall
 * Unity's BlocksFile.cs readers; no game data is used.
 */

#include <librefall.h>
#include "fixtures/lf-test-writer.h"

#include <string.h>

/* ================================================================== */
/* RMB builder                                                         */
/* ================================================================== */

#define RMB_FLD_SIZE   (6776)
#define RMB_PAD_BYTES  (3)

/* offsets of interesting fields inside the synthetic RMB */
typedef struct {
	gsize sizes_offset;        /* BlockDataSizes[0] */
	gsize subrecord_offset;    /* first building's exterior header */
	gsize exterior_model;      /* first exterior model record */
	gsize misc_offset;         /* first misc model record */
} RmbLayout;

/* 66-byte RmbBlock3dObjectRecord */
static void
write_model(
	GByteArray *b,
	gint16      id1,
	guint8      id2,
	guint8      type,
	gint32      x,
	gint32      y,
	gint32      z,
	gint16      y_rotation
){
	lf_tw_i16(b, id1);
	lf_tw_u8(b, id2);
	lf_tw_u8(b, type);
	lf_tw_u32(b, 0x11111111);      /* unknown1 */
	lf_tw_u32(b, 0x22222222);      /* unknown2 */
	lf_tw_u32(b, 0x33333333);      /* unknown3 */
	lf_tw_u32(b, 0);               /* null value 1 (u64) */
	lf_tw_u32(b, 0);
	lf_tw_i32(b, x + 1);           /* x/y/z pos 1 */
	lf_tw_i32(b, y + 1);
	lf_tw_i32(b, z + 1);
	lf_tw_i32(b, x);
	lf_tw_i32(b, y);
	lf_tw_i32(b, z);
	lf_tw_u32(b, 0);               /* null value 2 */
	lf_tw_i16(b, y_rotation);
	lf_tw_u16(b, 0x4444);          /* unknown4 */
	lf_tw_u32(b, 0);               /* null value 3 */
	lf_tw_u32(b, 0x55555555);      /* unknown5 */
	lf_tw_u16(b, 0);               /* null value 4 */
}

/* 17-byte flat / people record */
static void
write_flat(
	GByteArray *b,
	gint32      x,
	gint32      y,
	gint32      z,
	guint16     archive,
	guint16     record,
	gint16      faction,
	guint8      flags
){
	lf_tw_i32(b, x);
	lf_tw_i32(b, y);
	lf_tw_i32(b, z);
	lf_tw_u16(b, (guint16)(archive << 7 | record));
	lf_tw_i16(b, faction);
	lf_tw_u8(b, flags);
}

/* 17-byte RmbBlockHeader */
static void
write_part_header(
	GByteArray *b,
	guint8      models,
	guint8      flats,
	guint8      section3,
	guint8      people,
	guint8      doors
){
	guint i;

	lf_tw_u8(b, models);
	lf_tw_u8(b, flats);
	lf_tw_u8(b, section3);
	lf_tw_u8(b, people);
	lf_tw_u8(b, doors);
	for (i = 0; i < 6; i++)
		lf_tw_i16(b, (gint16)(i + 1));
}

/*
 * build_rmb:
 * One building whose exterior holds a model, a flat, a section 3
 * record, a person and a door, and whose interior holds one model;
 * three padding bytes after the building; one misc model and one misc
 * flat.  Ground tiles, scenery and the automap carry marker values.
 */
static GBytes *
build_rmb(RmbLayout *layout)
{
	GByteArray *b;
	gsize sub_start;
	guint i;

	b = g_byte_array_new();

	/* record counts */
	lf_tw_u8(b, 1);
	lf_tw_u8(b, 1);
	lf_tw_u8(b, 1);

	/* block positions */
	for (i = 0; i < 32; i++) {
		lf_tw_u32(b, i == 0 ? 0xaaaa : 0);
		lf_tw_u32(b, i == 0 ? 0xbbbb : 0);
		lf_tw_i32(b, i == 0 ? 1024 : 0);
		lf_tw_i32(b, i == 0 ? -2048 : 0);
		lf_tw_i32(b, i == 0 ? 512 : 0);
	}

	/* building data */
	for (i = 0; i < 32; i++) {
		lf_tw_u16(b, i == 0 ? 0x1234 : 0);   /* name seed */
		lf_tw_u32(b, i == 0 ? 5 : 0);        /* service time limit */
		lf_tw_u16(b, 0);
		lf_tw_u16(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_u16(b, i == 0 ? 42 : 0);       /* faction */
		lf_tw_i16(b, i == 0 ? -3 : 0);       /* sector */
		lf_tw_u16(b, i == 0 ? 77 : 0);       /* location id */
		lf_tw_u8(b, i == 0 ? 15 : 0);        /* building type (tavern) */
		lf_tw_u8(b, i == 0 ? 9 : 0);         /* quality */
	}

	/* section 2 */
	for (i = 0; i < 32; i++)
		lf_tw_u32(b, i == 0 ? 0xdeadbeef : 0);

	/* block data sizes, patched below */
	layout->sizes_offset = b->len;
	for (i = 0; i < 32; i++)
		lf_tw_i32(b, 0);

	/* ground header + tiles + scenery */
	for (i = 0; i < 8; i++)
		lf_tw_u8(b, (guint8)(i + 1));
	for (i = 0; i < 256; i++)
		lf_tw_u8(b, i == 2 * 16 + 3 ? 0xc5 : 0);
	for (i = 0; i < 256; i++) {
		guint8 v;

		v = 0;
		if (i == 1)
			v = 0xff;
		else if (i == 2)
			v = 4 * 7 + 2;
		lf_tw_u8(b, v);
	}

	/* automap */
	for (i = 0; i < 4096; i++) {
		guint8 v;

		v = 0;
		if (i == 0)
			v = 0xfb;
		else if (i == 4095)
			v = 0x11;
		lf_tw_u8(b, v);
	}

	/* names */
	lf_tw_fixed(b, "TEST.RMB", 13);
	for (i = 0; i < 32; i++)
		lf_tw_fixed(b, i == 0 ? "OTHER0" : "", 13);
	g_assert_cmpuint(b->len, ==, RMB_FLD_SIZE);

	/* building 0: exterior */
	sub_start = b->len;
	layout->subrecord_offset = sub_start;
	write_part_header(b, 1, 1, 1, 1, 1);
	layout->exterior_model = b->len;
	write_model(b, 4, 5, 3, 10, 20, 30, 1024);
	write_flat(b, 1, 2, 3, 210, 4, -7, 0x81);
	lf_tw_i32(b, 7);                           /* section 3 */
	lf_tw_i32(b, 8);
	lf_tw_i32(b, 9);
	lf_tw_u8(b, 0x12);
	lf_tw_u8(b, 0x34);
	lf_tw_i16(b, -5);
	write_flat(b, 40, 50, 60, 182, 3, 99, 0x02);  /* person */
	lf_tw_i32(b, 100);                         /* door */
	lf_tw_i32(b, 200);
	lf_tw_i32(b, 300);
	lf_tw_i16(b, -512);
	lf_tw_i16(b, 256);
	lf_tw_u8(b, 2);
	lf_tw_u8(b, 0x77);
	lf_tw_u8(b, 0);

	/* building 0: interior */
	write_part_header(b, 1, 0, 0, 0, 0);
	write_model(b, 310, 0, 1, -1, -2, -3, -256);

	/* padding skipped by the declared size */
	lf_tw_zeros(b, RMB_PAD_BYTES);
	lf_tw_patch_u32(b, layout->sizes_offset, (guint32)(b->len - sub_start));

	/* misc model + misc flat */
	layout->misc_offset = b->len;
	write_model(b, 0, 99, 0, 5, 6, 7, 0);
	write_flat(b, 11, 12, 13, 175, 1, 0, 0);

	return g_byte_array_free_to_bytes(b);
}

/* copies @bytes into a byte array for corruption */
static GByteArray *
mutable_copy(GBytes *bytes)
{
	GByteArray *copy;

	copy = g_byte_array_new();
	g_byte_array_append(copy, (const guint8 *)g_bytes_get_data(bytes, NULL),
	                    (guint)g_bytes_get_size(bytes));
	return copy;
}

static void
test_rmb_decode(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree guint8 *automap_copy = NULL;
	const LfRmbBlockPosition *positions;
	const LfRmbBuildingData *buildings;
	const LfRmbGroundTile *tiles;
	const LfRmbGroundScenery *scenery;
	const LfRmbSubRecord *subs;
	const LfRmbModelRecord *models;
	const LfRmbFlatRecord *flats;
	const LfRmbSection3Record *section3;
	const LfRmbPeopleRecord *people;
	const LfRmbDoorRecord *doors;
	const guint8 *automap;
	const guint8 *ground_header;
	const gint32 *sizes;
	const guint32 *section2;
	RmbLayout layout;
	guint n;

	bytes = build_rmb(&layout);
	block = lf_rmb_block_new_from_bytes(bytes, "TEST.RMB", &error);
	g_assert_no_error(error);
	g_assert_nonnull(block);

	g_assert_cmpstr(lf_rmb_block_get_name(block), ==, "TEST.RMB");
	g_assert_cmpstr(lf_rmb_block_get_fld_name(block), ==, "TEST.RMB");
	g_assert_cmpstr(lf_rmb_block_get_other_name(block, 0), ==, "OTHER0");
	g_assert_cmpstr(lf_rmb_block_get_other_name(block, 31), ==, "");
	g_assert_null(lf_rmb_block_get_other_name(block, 32));

	/* header tables */
	positions = lf_rmb_block_get_block_positions(block, &n);
	g_assert_cmpuint(n, ==, 32);
	g_assert_cmpuint(positions[0].unknown1, ==, 0xaaaa);
	g_assert_cmpint(positions[0].x_pos, ==, 1024);
	g_assert_cmpint(positions[0].z_pos, ==, -2048);
	g_assert_cmpint(positions[0].y_rotation, ==, 512);

	buildings = lf_rmb_block_get_building_data(block, &n);
	g_assert_cmpuint(n, ==, 32);
	g_assert_cmpuint(buildings[0].name_seed, ==, 0x1234);
	g_assert_cmpuint(buildings[0].service_time_limit, ==, 5);
	g_assert_cmpuint(buildings[0].faction_id, ==, 42);
	g_assert_cmpint(buildings[0].sector, ==, -3);
	g_assert_cmpuint(buildings[0].location_id, ==, 77);
	g_assert_cmpuint(buildings[0].building_type, ==, 15);
	g_assert_cmpuint(buildings[0].quality, ==, 9);

	section2 = lf_rmb_block_get_section2_unknown_data(block, &n);
	g_assert_cmpuint(n, ==, 32);
	g_assert_cmphex(section2[0], ==, 0xdeadbeef);

	sizes = lf_rmb_block_get_block_data_sizes(block, &n);
	g_assert_cmpuint(n, ==, 32);
	g_assert_cmpint(sizes[0], ==, (gint32)(layout.misc_offset - layout.subrecord_offset));

	/* ground */
	ground_header = lf_rmb_block_get_ground_header(block);
	g_assert_cmpuint(ground_header[0], ==, 1);
	g_assert_cmpuint(ground_header[7], ==, 8);

	tiles = lf_rmb_block_get_ground_tiles(block, &n);
	g_assert_cmpuint(n, ==, 256);
	g_assert_cmpuint(tiles[2 * 16 + 3].tile_bitfield, ==, 0xc5);
	g_assert_cmpint(tiles[2 * 16 + 3].texture_record, ==, 5);
	g_assert_true(tiles[2 * 16 + 3].is_rotated);
	g_assert_true(tiles[2 * 16 + 3].is_flipped);
	g_assert_cmpint(tiles[0].texture_record, ==, 0);
	g_assert_false(tiles[0].is_rotated);

	scenery = lf_rmb_block_get_ground_scenery(block, &n);
	g_assert_cmpuint(n, ==, 256);
	g_assert_cmpint(scenery[0].texture_record, ==, -1);   /* 0 / 4 - 1 */
	g_assert_cmpint(scenery[1].texture_record, ==, -1);   /* 0xff */
	g_assert_cmpint(scenery[1].unknown1, ==, 0);
	g_assert_cmpint(scenery[2].texture_record, ==, 6);
	g_assert_cmpint(scenery[2].unknown1, ==, 2);

	/* automap, raw and filtered */
	automap = lf_rmb_block_get_automap(block, &n);
	g_assert_cmpuint(n, ==, 4096);
	g_assert_cmpuint(automap[0], ==, 0xfb);
	g_assert_cmpuint(automap[4095], ==, 0x11);
	automap_copy = lf_rmb_block_copy_automap(block, TRUE, &n);
	g_assert_cmpuint(n, ==, 4096);
	g_assert_cmpuint(automap_copy[0], ==, 0);
	g_assert_cmpuint(automap_copy[4095], ==, 0x11);
	g_assert_cmpuint(automap[0], ==, 0xfb);

	/* building subrecord */
	subs = lf_rmb_block_get_subrecords(block, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpint(subs[0].x_pos, ==, 1024);
	g_assert_cmpint(subs[0].z_pos, ==, -2048);
	g_assert_cmpint(subs[0].y_rotation, ==, 512);
	g_assert_cmpint(subs[0].exterior_header.position, ==, (gint64)layout.subrecord_offset);
	g_assert_cmpuint(subs[0].exterior_header.num_door_records, ==, 1);
	g_assert_cmpint(subs[0].exterior_header.unknown6, ==, 6);
	g_assert_cmpuint(subs[0].interior_header.num_3d_object_records, ==, 1);

	models = lf_rmb_block_get_models(block, 0, LF_RMB_BLOCK_PART_EXTERIOR, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpuint(models[0].model_id_num, ==, 405);
	g_assert_cmpint(models[0].object_id1, ==, 4);
	g_assert_cmpuint(models[0].object_id2, ==, 5);
	g_assert_cmpuint(models[0].object_type, ==, 3);
	g_assert_cmpuint(models[0].unknown3, ==, 0x33333333);
	g_assert_cmpint(models[0].x_pos1, ==, 11);
	g_assert_cmpint(models[0].x_pos, ==, 10);
	g_assert_cmpint(models[0].y_pos, ==, 20);
	g_assert_cmpint(models[0].z_pos, ==, 30);
	g_assert_cmpint(models[0].x_rotation, ==, 0);
	g_assert_cmpint(models[0].y_rotation, ==, 1024);
	g_assert_cmpint(models[0].z_rotation, ==, 0);
	g_assert_cmpuint(models[0].unknown4, ==, 0x4444);
	g_assert_cmpuint(models[0].unknown5, ==, 0x55555555);
	g_assert_cmpfloat(models[0].x_scale, ==, 0.0f);

	flats = lf_rmb_block_get_flats(block, 0, LF_RMB_BLOCK_PART_EXTERIOR, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpint(flats[0].position, ==, (gint64)(layout.exterior_model + 66));
	g_assert_cmpint(flats[0].z_pos, ==, 3);
	g_assert_cmpint(flats[0].texture_archive, ==, 210);
	g_assert_cmpint(flats[0].texture_record, ==, 4);
	g_assert_cmpint(flats[0].faction_id, ==, -7);
	g_assert_cmpuint(flats[0].flags, ==, 0x81);

	section3 = lf_rmb_block_get_section3(block, 0, LF_RMB_BLOCK_PART_EXTERIOR, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpint(section3[0].y_pos, ==, 8);
	g_assert_cmpuint(section3[0].unknown2, ==, 0x34);
	g_assert_cmpint(section3[0].unknown3, ==, -5);

	people = lf_rmb_block_get_people(block, 0, LF_RMB_BLOCK_PART_EXTERIOR, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpint(people[0].x_pos, ==, 40);
	g_assert_cmpint(people[0].texture_archive, ==, 182);
	g_assert_cmpint(people[0].texture_record, ==, 3);
	g_assert_cmpint(people[0].faction_id, ==, 99);

	doors = lf_rmb_block_get_doors(block, 0, LF_RMB_BLOCK_PART_EXTERIOR, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpint(doors[0].position, ==, (gint32)(layout.exterior_model + 66 + 17 + 16 + 17));
	g_assert_cmpint(doors[0].z_pos, ==, 300);
	g_assert_cmpint(doors[0].y_rotation, ==, -512);
	g_assert_cmpint(doors[0].open_rotation, ==, 256);
	g_assert_cmpuint(doors[0].door_model_index, ==, 2);
	g_assert_cmpuint(doors[0].unknown, ==, 0x77);

	models = lf_rmb_block_get_models(block, 0, LF_RMB_BLOCK_PART_INTERIOR, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpuint(models[0].model_id_num, ==, 31000);
	g_assert_cmpint(models[0].y_rotation, ==, -256);
	g_assert_null(lf_rmb_block_get_doors(block, 0, LF_RMB_BLOCK_PART_INTERIOR, &n));
	g_assert_cmpuint(n, ==, 0);

	/* out of range subrecord */
	g_assert_null(lf_rmb_block_get_models(block, 1, LF_RMB_BLOCK_PART_EXTERIOR, &n));
	g_assert_cmpuint(n, ==, 0);

	/* block-level records, read after skipping the padding */
	models = lf_rmb_block_get_misc_models(block, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpuint(models[0].model_id_num, ==, 99);
	g_assert_cmpint(models[0].z_pos, ==, 7);
	flats = lf_rmb_block_get_misc_flats(block, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpint(flats[0].texture_archive, ==, 175);
	g_assert_cmpint(flats[0].texture_record, ==, 1);
	g_assert_cmpint(flats[0].position, ==, (gint64)(layout.misc_offset + 66));
}

/* decodes @bytes as RMB and asserts INVALID_DATA */
static void
assert_rmb_invalid(GByteArray *copy)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;

	bytes = g_bytes_new(copy->data, copy->len);
	block = lf_rmb_block_new_from_bytes(bytes, "BAD.RMB", &error);
	g_assert_null(block);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_rmb_malformed(void)
{
	g_autoptr(GBytes) good = NULL;
	RmbLayout layout;
	GByteArray *copy;
	gsize size;
	gsize cut;
	guint failures;

	good = build_rmb(&layout);
	size = g_bytes_get_size(good);

	/* every prefix fails cleanly or decodes */
	failures = 0;
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfRmbBlock) block = NULL;
		g_autoptr(GError) local = NULL;

		part = g_bytes_new_from_bytes(good, 0, cut);
		block = lf_rmb_block_new_from_bytes(part, "CUT.RMB", &local);
		if (block == NULL) {
			g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
			failures++;
		} else {
			g_assert_no_error(local);
		}
	}
	/* nothing in this record is optional, so every prefix is short */
	g_assert_cmpuint(failures, ==, size);

	/* more buildings than the 32-entry tables */
	copy = mutable_copy(good);
	copy->data[0] = 33;
	assert_rmb_invalid(copy);
	g_byte_array_unref(copy);

	/* negative building size */
	copy = mutable_copy(good);
	lf_tw_patch_u32(copy, layout.sizes_offset, (guint32)-1);
	assert_rmb_invalid(copy);
	g_byte_array_unref(copy);

	/* building size past the end */
	copy = mutable_copy(good);
	lf_tw_patch_u32(copy, layout.sizes_offset, 0x7fffffff);
	assert_rmb_invalid(copy);
	g_byte_array_unref(copy);

	/* exterior model count overruns the record */
	copy = mutable_copy(good);
	copy->data[layout.subrecord_offset] = 255;
	assert_rmb_invalid(copy);
	g_byte_array_unref(copy);

	/* negative model id (DFU UInt32.Parse throws) */
	copy = mutable_copy(good);
	lf_tw_patch_u16(copy, layout.exterior_model, (guint16)-1);
	assert_rmb_invalid(copy);
	g_byte_array_unref(copy);

	/* misc model count overruns the record */
	copy = mutable_copy(good);
	copy->data[1] = 200;
	assert_rmb_invalid(copy);
	g_byte_array_unref(copy);
}

/* ================================================================== */
/* RDB builder                                                         */
/* ================================================================== */

#define RDB_ROOTS_OFFSET (9532)
#define RDB_MAX_OBJECTS  (256)

typedef struct {
	guint8  type;
	gint32  x;
	gint32  y;
	gint32  z;
	guint16 model_index;       /* model */
	gint32  y_rotation;        /* model */
	gint    action_target;     /* model: target object index in root, -1 none */
	guint16 texture;           /* flat: archive << 7 | record */
	guint16 flags;             /* flat */
	guint8  magnitude;         /* flat */
	guint8  sound_index;       /* flat */
	guint16 radius;            /* light */
} TObj;

typedef struct {
	guint        n;            /* 0 writes root offset -1 */
	const TObj  *objs;
} TRoot;

typedef struct {
	gsize n_objects;
	gsize object_offset[RDB_MAX_OBJECTS];     /* flattened over roots */
	gsize resource_offset[RDB_MAX_OBJECTS];
	gsize action_offset[RDB_MAX_OBJECTS];     /* 0 when none */
	gsize unknown_offset;
	gsize objects_end;
} RdbLayout;

static gsize
resource_size(guint8 type)
{
	switch (type) {
	case 1:
		return 23;
	case 2:
		return 10;
	default:
		return 11;
	}
}

/*
 * build_rdb:
 * Header, model references (12345/ABC, " 042"/XYZ, "abc"/QQQ, rest
 * empty), model data, object header with "DAGR", the root list, the
 * objects (doubly linked per root), their resources, the action
 * records, and a two-entry unknown list at the end (one stored entry).
 */
static GBytes *
build_rdb(
	const TRoot *roots,
	guint        width,
	guint        height,
	RdbLayout   *layout
){
	GByteArray *b;
	gsize first_object[64];
	gsize offset;
	guint n_roots;
	guint r;
	guint i;
	gsize k;

	n_roots = width * height;
	g_assert_cmpuint(n_roots, <=, G_N_ELEMENTS(first_object));
	memset(layout, 0, sizeof(*layout));

	/* plan: objects, then resources, then actions, then unknown list */
	offset = RDB_ROOTS_OFFSET + 4 * (gsize)n_roots;
	k = 0;
	for (r = 0; r < n_roots; r++) {
		first_object[r] = k;
		for (i = 0; i < roots[r].n; i++) {
			g_assert_cmpuint(k, <, RDB_MAX_OBJECTS);
			layout->object_offset[k++] = offset;
			offset += 25;
		}
	}
	layout->n_objects = k;
	layout->objects_end = offset;
	k = 0;
	for (r = 0; r < n_roots; r++) {
		for (i = 0; i < roots[r].n; i++) {
			layout->resource_offset[k++] = offset;
			offset += resource_size(roots[r].objs[i].type);
		}
	}
	k = 0;
	for (r = 0; r < n_roots; r++) {
		for (i = 0; i < roots[r].n; i++) {
			if (roots[r].objs[i].type == 1 && roots[r].objs[i].action_target >= 0) {
				layout->action_offset[k] = offset;
				offset += 10;
			}
			k++;
		}
	}
	layout->unknown_offset = offset;

	b = g_byte_array_new();

	/* header */
	lf_tw_u32(b, 0x0badf00d);
	lf_tw_u32(b, width);
	lf_tw_u32(b, height);
	lf_tw_u32(b, RDB_ROOTS_OFFSET);
	lf_tw_u32(b, 0);

	/* model references */
	for (i = 0; i < 750; i++) {
		const gchar *id;
		const gchar *desc;

		id = "";
		desc = "";
		if (i == 0) {
			id = "12345";
			desc = "ABC";
		} else if (i == 1) {
			id = " 042";
			desc = "XYZ";
		} else if (i == 2) {
			id = "abc";
			desc = "QQQ";
		}
		lf_tw_fixed(b, id, 5);
		lf_tw_fixed(b, desc, 3);
	}

	/* model data */
	for (i = 0; i < 750; i++)
		lf_tw_u32(b, i == 0 ? 7 : 0);

	/* object header */
	lf_tw_u32(b, (guint32)layout->unknown_offset);
	lf_tw_u32(b, 1);
	lf_tw_u32(b, 2);
	lf_tw_u32(b, 3);
	lf_tw_u32(b, 4);
	lf_tw_zeros(b, 32);
	lf_tw_fixed(b, "DAGR", 4);
	lf_tw_zeros(b, 456);
	g_assert_cmpuint(b->len, ==, RDB_ROOTS_OFFSET);

	/* root list */
	for (r = 0; r < n_roots; r++) {
		if (roots[r].n == 0)
			lf_tw_i32(b, -1);
		else
			lf_tw_i32(b, (gint32)layout->object_offset[first_object[r]]);
	}

	/* objects */
	for (r = 0; r < n_roots; r++) {
		for (i = 0; i < roots[r].n; i++) {
			const TObj *o;

			k = first_object[r] + i;
			o = &roots[r].objs[i];
			g_assert_cmpuint(b->len, ==, layout->object_offset[k]);
			lf_tw_i32(b, i + 1 < roots[r].n ? (gint32)layout->object_offset[k + 1] : -1);
			lf_tw_i32(b, i > 0 ? (gint32)layout->object_offset[k - 1] : -1);
			lf_tw_i32(b, o->x);
			lf_tw_i32(b, o->y);
			lf_tw_i32(b, o->z);
			lf_tw_u8(b, o->type);
			lf_tw_u32(b, (guint32)layout->resource_offset[k]);
		}
	}

	/* resources */
	for (r = 0; r < n_roots; r++) {
		for (i = 0; i < roots[r].n; i++) {
			const TObj *o;

			k = first_object[r] + i;
			o = &roots[r].objs[i];
			g_assert_cmpuint(b->len, ==, layout->resource_offset[k]);
			if (o->type == 1) {
				lf_tw_i32(b, 0);
				lf_tw_i32(b, o->y_rotation);
				lf_tw_i32(b, 0);
				lf_tw_u16(b, o->model_index);
				lf_tw_u32(b, 0x00010002);
				lf_tw_u8(b, 4);
				lf_tw_i32(b, layout->action_offset[k] != 0 ? (gint32)layout->action_offset[k] : 0);
			} else if (o->type == 2) {
				lf_tw_u32(b, 0xa);
				lf_tw_u32(b, 0xb);
				lf_tw_u16(b, o->radius);
			} else {
				lf_tw_u16(b, o->texture);
				lf_tw_u16(b, o->flags);
				lf_tw_u8(b, o->magnitude);
				lf_tw_u8(b, o->sound_index);
				lf_tw_i32(b, -1);
				lf_tw_u8(b, 0x3c);
			}
		}
	}

	/* actions */
	for (r = 0; r < n_roots; r++) {
		for (i = 0; i < roots[r].n; i++) {
			const TObj *o;

			k = first_object[r] + i;
			o = &roots[r].objs[i];
			if (layout->action_offset[k] == 0)
				continue;
			g_assert_cmpuint(b->len, ==, layout->action_offset[k]);
			lf_tw_u8(b, 0x04);                  /* axis */
			lf_tw_u16(b, 30);                   /* duration */
			lf_tw_u16(b, 128);                  /* magnitude */
			lf_tw_i32(b, (gint32)layout->object_offset[first_object[r] + (guint)o->action_target]);
			lf_tw_u8(b, 0x01);                  /* flags: translation */
		}
	}

	/* unknown list: one stored entry and a terminator */
	g_assert_cmpuint(b->len, ==, layout->unknown_offset);
	lf_tw_i32(b, (gint32)(layout->unknown_offset + 10));
	lf_tw_i16(b, 1);
	lf_tw_i32(b, 0x99);
	lf_tw_i32(b, -1);
	lf_tw_i16(b, 0);
	lf_tw_i32(b, 0);

	return g_byte_array_free_to_bytes(b);
}

static TObj
tobj(
	guint8 type,
	gint32 x,
	gint32 y,
	gint32 z
){
	TObj o;

	memset(&o, 0, sizeof(o));
	o.type = type;
	o.x = x;
	o.y = y;
	o.z = z;
	o.action_target = -1;
	return o;
}

/*
 * standard_rdb:
 * 2 x 2 roots: root 0 = model A (action -> B) and model B, root 1 empty,
 * root 2 = light then flat, root 3 empty.
 */
static GBytes *
standard_rdb(RdbLayout *layout)
{
	TObj root0[2];
	TObj root2[2];
	TRoot roots[4];

	root0[0] = tobj(1, 100, -200, 300);
	root0[0].model_index = 1;
	root0[0].y_rotation = -512;
	root0[0].action_target = 1;
	root0[1] = tobj(1, 400, 500, 600);
	root0[1].model_index = 0;

	root2[0] = tobj(2, 7, 8, 9);
	root2[0].radius = 640;
	root2[1] = tobj(3, -1, -2, -3);
	root2[1].texture = (guint16)(199 << 7 | 16);
	root2[1].flags = 0x1200;
	root2[1].magnitude = 0x34;
	root2[1].sound_index = 0x12;

	roots[0].n = 2;
	roots[0].objs = root0;
	roots[1].n = 0;
	roots[1].objs = NULL;
	roots[2].n = 2;
	roots[2].objs = root2;
	roots[3].n = 0;
	roots[3].objs = NULL;

	return build_rdb(roots, 2, 2, layout);
}

static void
test_rdb_decode(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRdbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	const LfRdbBlockHeader *header;
	const LfRdbObjectHeader *object_header;
	const LfRdbModelReference *refs;
	const LfRdbUnknownObject *unknown;
	const LfRdbObject *objs;
	const guint32 *model_data;
	RdbLayout layout;
	guint n;

	bytes = standard_rdb(&layout);
	block = lf_rdb_block_new_from_bytes(bytes, "N0000001.RDB", -1, &error);
	g_assert_no_error(error);
	g_assert_nonnull(block);
	g_assert_cmpstr(lf_rdb_block_get_name(block), ==, "N0000001.RDB");

	header = lf_rdb_block_get_header(block);
	g_assert_cmphex(header->unknown1, ==, 0x0badf00d);
	g_assert_cmpuint(header->width, ==, 2);
	g_assert_cmpuint(header->height, ==, 2);
	g_assert_cmpuint(header->object_root_offset, ==, RDB_ROOTS_OFFSET);

	object_header = lf_rdb_block_get_object_header(block);
	g_assert_cmpuint(object_header->unknown_offset, ==, layout.unknown_offset);
	g_assert_cmpuint(object_header->length, ==, 4);
	g_assert_cmpstr(object_header->dagr, ==, "DAGR");

	/* model references: TryParse semantics */
	refs = lf_rdb_block_get_model_references(block, &n);
	g_assert_cmpuint(n, ==, 750);
	g_assert_cmpstr(refs[0].model_id, ==, "12345");
	g_assert_cmpuint(refs[0].model_id_num, ==, 12345);
	g_assert_cmpstr(refs[0].description, ==, "ABC");
	g_assert_cmpuint(refs[1].model_id_num, ==, 42);
	g_assert_cmpstr(refs[2].model_id, ==, "abc");
	g_assert_cmpuint(refs[2].model_id_num, ==, 0);
	g_assert_cmpstr(refs[749].model_id, ==, "");
	g_assert_cmpuint(refs[749].model_id_num, ==, 0);

	model_data = lf_rdb_block_get_model_data(block, &n);
	g_assert_cmpuint(n, ==, 750);
	g_assert_cmpuint(model_data[0], ==, 7);

	unknown = lf_rdb_block_get_unknown_objects(block, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpint(unknown[0].position, ==, (gint32)layout.unknown_offset);
	g_assert_cmpint(unknown[0].index, ==, 1);
	g_assert_cmpuint(unknown[0].unknown_offset, ==, 0x99);

	/* roots */
	g_assert_cmpuint(lf_rdb_block_get_root_count(block), ==, 4);
	g_assert_cmpint(lf_rdb_block_get_root_offset(block, 0), ==, (gint32)layout.object_offset[0]);
	g_assert_cmpint(lf_rdb_block_get_root_offset(block, 1), ==, -1);
	g_assert_cmpint(lf_rdb_block_get_root_offset(block, 4), ==, -1);
	g_assert_null(lf_rdb_block_get_objects(block, 1, &n));
	g_assert_cmpuint(n, ==, 0);
	g_assert_null(lf_rdb_block_get_objects(block, 99, &n));
	g_assert_cmpuint(n, ==, 0);

	/* root 0: two models, A's action links to B */
	objs = lf_rdb_block_get_objects(block, 0, &n);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpint(objs[0].position, ==, (gint32)layout.object_offset[0]);
	g_assert_cmpint(objs[0].index, ==, 0);
	g_assert_cmpint(objs[0].previous, ==, -1);
	g_assert_cmpint(objs[0].next, ==, (gint32)layout.object_offset[1]);
	g_assert_cmpint(objs[0].x_pos, ==, 100);
	g_assert_cmpint(objs[0].y_pos, ==, -200);
	g_assert_cmpint(objs[0].type, ==, LF_RDB_RESOURCE_TYPE_MODEL);
	g_assert_cmpuint(objs[0].resource_offset, ==, layout.resource_offset[0]);
	g_assert_cmpuint(objs[0].resources.model_resource.model_index, ==, 1);
	g_assert_cmpint(objs[0].resources.model_resource.y_rotation, ==, -512);
	g_assert_cmphex(objs[0].resources.model_resource.trigger_flag_starting_lock, ==, 0x00010002);
	g_assert_cmpuint(objs[0].resources.model_resource.sound_index, ==, 4);
	g_assert_cmpint(objs[0].resources.model_resource.action_offset, ==, (gint32)layout.action_offset[0]);
	g_assert_cmpint(objs[0].resources.model_resource.action_resource.position, ==, (gint64)layout.action_offset[0]);
	g_assert_cmpuint(objs[0].resources.model_resource.action_resource.axis, ==, 4);
	g_assert_cmpuint(objs[0].resources.model_resource.action_resource.duration, ==, 30);
	g_assert_cmpuint(objs[0].resources.model_resource.action_resource.magnitude, ==, 128);
	g_assert_cmpint(objs[0].resources.model_resource.action_resource.flags, ==, 1);
	g_assert_cmpint(objs[0].resources.model_resource.action_resource.next_object_offset, ==, (gint32)layout.object_offset[1]);
	g_assert_cmpint(objs[0].resources.model_resource.action_resource.next_object_index, ==, 1);
	g_assert_cmpint(objs[0].resources.model_resource.action_resource.previous_object_offset, ==, -1);

	g_assert_cmpint(objs[1].index, ==, 1);
	g_assert_cmpint(objs[1].next, ==, -1);
	g_assert_cmpint(objs[1].previous, ==, (gint32)layout.object_offset[0]);
	g_assert_cmpint(objs[1].resources.model_resource.action_offset, ==, 0);
	g_assert_cmpint(objs[1].resources.model_resource.action_resource.next_object_index, ==, -1);
	g_assert_cmpint(objs[1].resources.model_resource.action_resource.previous_object_offset, ==, (gint32)layout.object_offset[0]);

	/* root 2: light, flat */
	objs = lf_rdb_block_get_objects(block, 2, &n);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpint(objs[0].type, ==, LF_RDB_RESOURCE_TYPE_LIGHT);
	g_assert_cmpuint(objs[0].resources.light_resource.unknown1, ==, 0xa);
	g_assert_cmpuint(objs[0].resources.light_resource.radius, ==, 640);
	g_assert_cmpint(objs[1].type, ==, LF_RDB_RESOURCE_TYPE_FLAT);
	g_assert_cmpint(objs[1].z_pos, ==, -3);
	g_assert_cmpint(objs[1].resources.flat_resource.position, ==, (gint64)layout.resource_offset[3]);
	g_assert_cmpint(objs[1].resources.flat_resource.texture_archive, ==, 199);
	g_assert_cmpint(objs[1].resources.flat_resource.texture_record, ==, 16);
	g_assert_cmphex(objs[1].resources.flat_resource.flags, ==, 0x1200);
	g_assert_cmpuint(objs[1].resources.flat_resource.magnitude, ==, 0x34);
	g_assert_cmpuint(objs[1].resources.flat_resource.sound_index, ==, 0x12);
	g_assert_cmphex(objs[1].resources.flat_resource.faction_or_mobile_id, ==, 0x1234);
	g_assert_cmpint(objs[1].resources.flat_resource.next_object_offset, ==, -1);
	g_assert_cmpuint(objs[1].resources.flat_resource.action, ==, 0x3c);
}

static void
assert_rdb_invalid(GByteArray *copy)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRdbBlock) block = NULL;
	g_autoptr(GError) error = NULL;

	bytes = g_bytes_new(copy->data, copy->len);
	block = lf_rdb_block_new_from_bytes(bytes, "BAD.RDB", -1, &error);
	g_assert_null(block);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_rdb_malformed(void)
{
	g_autoptr(GBytes) good = NULL;
	RdbLayout layout;
	GByteArray *copy;
	gsize size;
	gsize cut;
	guint failures;

	good = standard_rdb(&layout);
	size = g_bytes_get_size(good);

	/* every prefix fails cleanly or decodes */
	failures = 0;
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfRdbBlock) block = NULL;
		g_autoptr(GError) local = NULL;

		part = g_bytes_new_from_bytes(good, 0, cut);
		block = lf_rdb_block_new_from_bytes(part, "CUT.RDB", -1, &local);
		if (block == NULL) {
			g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
			failures++;
		} else {
			g_assert_no_error(local);
		}
	}
	/* the unknown list sits at the very end, so every prefix is short */
	g_assert_cmpuint(failures, ==, size);

	/* root list not where the header says */
	copy = mutable_copy(good);
	lf_tw_patch_u32(copy, 12, RDB_ROOTS_OFFSET + 4);
	assert_rdb_invalid(copy);
	g_byte_array_unref(copy);

	/* a root grid far larger than the record */
	copy = mutable_copy(good);
	lf_tw_patch_u32(copy, 4, 0xffffffff);
	lf_tw_patch_u32(copy, 8, 0xffffffff);
	assert_rdb_invalid(copy);
	g_byte_array_unref(copy);

	/* root offset past the end */
	copy = mutable_copy(good);
	lf_tw_patch_u32(copy, RDB_ROOTS_OFFSET, 0x7ffffff0);
	assert_rdb_invalid(copy);
	g_byte_array_unref(copy);

	/* object list cycle: B.next -> A (DFU would hang) */
	copy = mutable_copy(good);
	lf_tw_patch_u32(copy, layout.object_offset[1], (guint32)layout.object_offset[0]);
	assert_rdb_invalid(copy);
	g_byte_array_unref(copy);

	/* self-referencing object */
	copy = mutable_copy(good);
	lf_tw_patch_u32(copy, layout.object_offset[2], (guint32)layout.object_offset[2]);
	assert_rdb_invalid(copy);
	g_byte_array_unref(copy);

	/* unknown resource type */
	copy = mutable_copy(good);
	copy->data[layout.object_offset[0] + 20] = 7;
	assert_rdb_invalid(copy);
	g_byte_array_unref(copy);

	/* resource offset past the end */
	copy = mutable_copy(good);
	lf_tw_patch_u32(copy, layout.object_offset[3] + 21, 0xfffffff0);
	assert_rdb_invalid(copy);
	g_byte_array_unref(copy);

	/* action offset past the end */
	copy = mutable_copy(good);
	lf_tw_patch_u32(copy, layout.resource_offset[0] + 19, 0x7ffffff0);
	assert_rdb_invalid(copy);
	g_byte_array_unref(copy);

	/* unknown list offset past the end */
	copy = mutable_copy(good);
	lf_tw_patch_u32(copy, 9020, 0x7ffffff0);
	assert_rdb_invalid(copy);
	g_byte_array_unref(copy);

	/* unknown list with a negative length */
	copy = mutable_copy(good);
	lf_tw_patch_u16(copy, layout.unknown_offset + 4, (guint16)-2);
	assert_rdb_invalid(copy);
	g_byte_array_unref(copy);

	/* unknown list longer than its declared length (0) */
	copy = mutable_copy(good);
	lf_tw_patch_u16(copy, layout.unknown_offset + 4, 0);
	assert_rdb_invalid(copy);
	g_byte_array_unref(copy);

	/* unknown list cycle: bounded by its declared length */
	copy = mutable_copy(good);
	lf_tw_patch_u16(copy, layout.unknown_offset + 4, 3);
	lf_tw_patch_u32(copy, layout.unknown_offset + 10, (guint32)layout.unknown_offset);
	assert_rdb_invalid(copy);
	g_byte_array_unref(copy);
}

/* ================================================================== */
/* DFU FixRdbData                                                      */
/* ================================================================== */

/* fills @objs with @n plain models at x = i */
static void
fill_models(
	TObj  *objs,
	guint  n
){
	guint i;

	for (i = 0; i < n; i++) {
		objs[i] = tobj(1, (gint32)i, 0, (gint32)i * 2);
		objs[i].model_index = 1;
	}
}

static void
test_rdb_fixes(void)
{
	TObj root4[6];
	TObj root5[40];
	TObj root8[1];
	TRoot roots[9];
	RdbLayout layout;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRdbBlock) raw = NULL;
	g_autoptr(LfRdbBlock) fixed = NULL;
	g_autoptr(LfRdbBlock) wrong_name = NULL;
	g_autoptr(GError) error = NULL;
	const LfRdbModelReference *refs;
	const LfRdbObject *objs;
	guint n;
	guint i;

	/* W0000009 needs roots 4 (>= 6 objects), 5 (>= 40) and 8 (>= 1) */
	fill_models(root4, G_N_ELEMENTS(root4));
	fill_models(root5, G_N_ELEMENTS(root5));
	fill_models(root8, G_N_ELEMENTS(root8));
	for (i = 0; i < 9; i++) {
		roots[i].n = 0;
		roots[i].objs = NULL;
	}
	roots[4].n = G_N_ELEMENTS(root4);
	roots[4].objs = root4;
	roots[5].n = G_N_ELEMENTS(root5);
	roots[5].objs = root5;
	roots[8].n = G_N_ELEMENTS(root8);
	roots[8].objs = root8;
	bytes = build_rdb(roots, 3, 3, &layout);

	raw = lf_rdb_block_new_from_bytes(bytes, "W0000009.RDB", -1, &error);
	g_assert_no_error(error);
	objs = lf_rdb_block_get_objects(raw, 8, &n);
	g_assert_cmpuint(n, ==, 1);

	/* the fix needs both the shipped index and the name */
	wrong_name = lf_rdb_block_new_from_bytes(bytes, "W0000010.RDB", 1025, &error);
	g_assert_no_error(error);
	objs = lf_rdb_block_get_objects(wrong_name, 8, &n);
	g_assert_cmpuint(n, ==, 1);

	fixed = lf_rdb_block_new_from_bytes(bytes, "W0000009.RDB", 1025, &error);
	g_assert_no_error(error);

	/* first model reference with id 0 ("abc" fails to parse) */
	refs = lf_rdb_block_get_model_references(fixed, &n);
	g_assert_cmpstr(refs[2].model_id, ==, "72100");
	g_assert_cmpuint(refs[2].model_id_num, ==, 72100);
	g_assert_cmpstr(refs[2].description, ==, "DOR");

	/* corner moved by (+64, -64) and swapped to model 35 */
	objs = lf_rdb_block_get_objects(fixed, 5, &n);
	g_assert_cmpuint(n, ==, 40);
	g_assert_cmpint(objs[39].x_pos, ==, 39 + 64);
	g_assert_cmpint(objs[39].z_pos, ==, 78 - 64);
	g_assert_cmpuint(objs[39].resources.model_resource.model_index, ==, 35);
	g_assert_cmpint(objs[39].resources.model_resource.y_rotation, ==, -512);

	/* start marker moved to the corner */
	objs = lf_rdb_block_get_objects(fixed, 4, &n);
	g_assert_cmpint(objs[5].x_pos, ==, 103);
	g_assert_cmpint(objs[5].z_pos, ==, 14);

	/* exit moved, wall appended with default (zero) link fields */
	objs = lf_rdb_block_get_objects(fixed, 8, &n);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpint(objs[0].x_pos, ==, 103);
	g_assert_cmpint(objs[0].z_pos, ==, 14 + 126);
	g_assert_cmpint(objs[1].index, ==, 1);
	g_assert_cmpint(objs[1].type, ==, LF_RDB_RESOURCE_TYPE_MODEL);
	g_assert_cmpint(objs[1].x_pos, ==, 103);
	g_assert_cmpint(objs[1].z_pos, ==, 14 + 128);
	g_assert_cmpuint(objs[1].resources.model_resource.model_index, ==, 2);
	g_assert_cmpint(objs[1].resources.model_resource.y_rotation, ==, -512);
	g_assert_cmpint(objs[1].resources.model_resource.action_resource.previous_object_offset, ==, 0);

	/* the raw decode is untouched */
	objs = lf_rdb_block_get_objects(raw, 5, &n);
	g_assert_cmpint(objs[39].x_pos, ==, 39);
}

static void
test_rdb_fix_skipped(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRdbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	RdbLayout layout;
	guint n;

	/* N0000022 removes root 2; the standard block has one */
	bytes = standard_rdb(&layout);
	block = lf_rdb_block_new_from_bytes(bytes, "N0000022.RDB", 945, &error);
	g_assert_no_error(error);
	g_assert_null(lf_rdb_block_get_objects(block, 2, &n));
	g_assert_cmpuint(n, ==, 0);
	g_clear_pointer(&block, lf_rdb_block_unref);

	/* W0000018 needs objects the standard block lacks: skipped, no crash */
	block = lf_rdb_block_new_from_bytes(bytes, "W0000018.RDB", 1034, &error);
	g_assert_no_error(error);
	lf_rdb_block_get_objects(block, 0, &n);
	g_assert_cmpuint(n, ==, 2);
}

/* ================================================================== */
/* BLOCKS.BSA                                                          */
/* ================================================================== */

static void
test_type_from_name(void)
{
	GEnumClass *klass;
	GEnumValue *value;

	g_assert_cmpint(lf_block_type_from_name("GEMSAA01.RMB"), ==, LF_BLOCK_TYPE_RMB);
	g_assert_cmpint(lf_block_type_from_name("n0000001.rdb"), ==, LF_BLOCK_TYPE_RDB);
	g_assert_cmpint(lf_block_type_from_name("X.Rdi"), ==, LF_BLOCK_TYPE_RDI);
	g_assert_cmpint(lf_block_type_from_name("README.TXT"), ==, LF_BLOCK_TYPE_UNKNOWN);
	g_assert_cmpint(lf_block_type_from_name("RMB"), ==, LF_BLOCK_TYPE_UNKNOWN);
	g_assert_cmpint(lf_block_type_from_name(""), ==, LF_BLOCK_TYPE_UNKNOWN);

	g_assert_cmpint(lf_rdb_type_from_name("B0000001.RDB"), ==, LF_RDB_TYPE_BORDER);
	g_assert_cmpint(lf_rdb_type_from_name("N0000001.RDB"), ==, LF_RDB_TYPE_NORMAL);
	g_assert_cmpint(lf_rdb_type_from_name("W0000001.RDB"), ==, LF_RDB_TYPE_WET);
	g_assert_cmpint(lf_rdb_type_from_name("S0000001.RDB"), ==, LF_RDB_TYPE_QUEST);
	g_assert_cmpint(lf_rdb_type_from_name("M0000001.RDB"), ==, LF_RDB_TYPE_MAUSOLEUM);
	g_assert_cmpint(lf_rdb_type_from_name("n0000001.RDB"), ==, LF_RDB_TYPE_UNKNOWN);

	/* enum nicks are the stable names */
	klass = (GEnumClass *)g_type_class_ref(LF_TYPE_BLOCK_TYPE);
	value = g_enum_get_value(klass, LF_BLOCK_TYPE_RDB);
	g_assert_cmpstr(value->value_nick, ==, "rdb");
	g_type_class_unref(klass);

	klass = (GEnumClass *)g_type_class_ref(LF_TYPE_RDB_RESOURCE_TYPE);
	value = g_enum_get_value(klass, LF_RDB_RESOURCE_TYPE_FLAT);
	g_assert_cmpstr(value->value_nick, ==, "flat");
	g_type_class_unref(klass);
}

/*
 * build_blocks_bsa:
 * TEST.RMB, n0000001.rdb (lower case on purpose), LONG.RDI (600 bytes),
 * SHORT.RDI (100 bytes), README.TXT, ABCDXX01.RMB (a broken RMB).
 */
static GBytes *
build_blocks_bsa(void)
{
	const gchar *names[6];
	GBytes *records[6];
	g_autofree guint8 *long_rdi = NULL;
	g_autofree guint8 *short_rdi = NULL;
	RmbLayout rmb_layout;
	RdbLayout rdb_layout;
	GBytes *bsa;
	guint i;

	long_rdi = g_new0(guint8, 600);
	for (i = 0; i < 600; i++)
		long_rdi[i] = (guint8)i;
	short_rdi = g_new0(guint8, 100);

	names[0] = "TEST.RMB";
	records[0] = build_rmb(&rmb_layout);
	names[1] = "n0000001.rdb";
	records[1] = standard_rdb(&rdb_layout);
	names[2] = "LONG.RDI";
	records[2] = g_bytes_new(long_rdi, 600);
	names[3] = "SHORT.RDI";
	records[3] = g_bytes_new(short_rdi, 100);
	names[4] = "README.TXT";
	records[4] = g_bytes_new("hello", 5);
	names[5] = "ABCDXX01.RMB";
	records[5] = g_bytes_new("short", 5);

	bsa = lf_tw_bsa_names(6, names, records);
	for (i = 0; i < 6; i++)
		g_bytes_unref(records[i]);
	return bsa;
}

static void
test_blocks_file(void)
{
	g_autoptr(GBytes) bsa = NULL;
	g_autoptr(LfBlocksFile) file = NULL;
	g_autoptr(LfRmbBlock) rmb = NULL;
	g_autoptr(LfRmbBlock) rmb_again = NULL;
	g_autoptr(LfRdbBlock) rdb = NULL;
	g_autoptr(LfRdbBlock) rdb_again = NULL;
	g_autoptr(GBytes) rdi = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *data;
	guint index;
	guint n;

	bsa = build_blocks_bsa();
	file = lf_blocks_file_new_from_bytes(bsa, &error);
	g_assert_no_error(error);
	g_assert_nonnull(file);
	g_assert_nonnull(lf_blocks_file_get_bsa(file));
	g_assert_cmpuint(lf_blocks_file_get_count(file), ==, 6);
	g_assert_cmpstr(lf_blocks_file_get_block_name(file, 1), ==, "n0000001.rdb");
	g_assert_null(lf_blocks_file_get_block_name(file, 6));

	/* types by name suffix, any case */
	g_assert_cmpint(lf_blocks_file_get_block_type(file, 0), ==, LF_BLOCK_TYPE_RMB);
	g_assert_cmpint(lf_blocks_file_get_block_type(file, 1), ==, LF_BLOCK_TYPE_RDB);
	g_assert_cmpint(lf_blocks_file_get_block_type(file, 2), ==, LF_BLOCK_TYPE_RDI);
	g_assert_cmpint(lf_blocks_file_get_block_type(file, 4), ==, LF_BLOCK_TYPE_UNKNOWN);
	g_assert_cmpint(lf_blocks_file_get_block_type(file, 99), ==, LF_BLOCK_TYPE_UNKNOWN);

	/* case-insensitive find */
	g_assert_true(lf_blocks_file_find_block(file, "test.rmb", &index));
	g_assert_cmpuint(index, ==, 0);
	g_assert_true(lf_blocks_file_find_block(file, "N0000001.RDB", &index));
	g_assert_cmpuint(index, ==, 1);
	g_assert_true(lf_blocks_file_find_block(file, "readme.txt", NULL));
	g_assert_false(lf_blocks_file_find_block(file, "MISSING.RMB", &index));

	/* CheckName: exact, alternate (prefix 4 + suffix 6), none */
	g_assert_cmpstr(lf_blocks_file_check_name(file, "test.RMB"), ==, "TEST.RMB");
	g_assert_cmpstr(lf_blocks_file_check_name(file, "ABCDYY01.RMB"), ==, "ABCDXX01.RMB");
	g_assert_null(lf_blocks_file_check_name(file, "ABCDYY02.RMB"));
	g_assert_null(lf_blocks_file_check_name(file, "AB"));

	/* decode and cache */
	rmb = lf_blocks_file_get_rmb(file, 0, &error);
	g_assert_no_error(error);
	g_assert_nonnull(rmb);
	g_assert_cmpstr(lf_rmb_block_get_name(rmb), ==, "TEST.RMB");
	lf_rmb_block_get_subrecords(rmb, &n);
	g_assert_cmpuint(n, ==, 1);
	rmb_again = lf_blocks_file_get_rmb(file, 0, &error);
	g_assert_no_error(error);
	g_assert_true(rmb == rmb_again);

	rdb = lf_blocks_file_get_rdb(file, 1, &error);
	g_assert_no_error(error);
	g_assert_nonnull(rdb);
	g_assert_cmpuint(lf_rdb_block_get_root_count(rdb), ==, 4);
	rdb_again = lf_blocks_file_get_rdb(file, 1, &error);
	g_assert_true(rdb == rdb_again);

	/* RDI: first 512 bytes, or the whole shorter record */
	rdi = lf_blocks_file_get_rdi(file, 2, &error);
	g_assert_no_error(error);
	data = (const guint8 *)g_bytes_get_data(rdi, NULL);
	g_assert_cmpuint(g_bytes_get_size(rdi), ==, LF_BLOCKS_RDI_SIZE);
	g_assert_cmpuint(data[511], ==, 511 & 0xff);
	g_clear_pointer(&rdi, g_bytes_unref);
	rdi = lf_blocks_file_get_rdi(file, 3, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(g_bytes_get_size(rdi), ==, 100);
}

static void
test_blocks_file_errors(void)
{
	g_autoptr(GBytes) bsa = NULL;
	g_autoptr(LfBlocksFile) file = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) numbers = NULL;
	g_autoptr(GBytes) record = NULL;
	g_autoptr(LfBlocksFile) bad = NULL;
	guint32 id;

	bsa = build_blocks_bsa();
	file = lf_blocks_file_new_from_bytes(bsa, &error);
	g_assert_no_error(error);

	/* wrong type */
	g_assert_null(lf_blocks_file_get_rmb(file, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	g_assert_null(lf_blocks_file_get_rdb(file, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	g_assert_null(lf_blocks_file_get_rdi(file, 4, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);

	/* out of range */
	g_assert_null(lf_blocks_file_get_rmb(file, 6, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_blocks_file_get_rdb(file, 600, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* malformed RMB inside the archive; failures are not cached */
	g_assert_null(lf_blocks_file_get_rmb(file, 5, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_blocks_file_get_rmb(file, 5, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a number-directory BSA is not BLOCKS.BSA */
	id = 1;
	record = g_bytes_new("x", 1);
	numbers = lf_tw_bsa_numbers(1, &id, &record);
	bad = lf_blocks_file_new_from_bytes(numbers, &error);
	g_assert_null(bad);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* missing file */
	g_assert_null(lf_blocks_file_new_from_file("/nonexistent/BLOCKS.BSA", &error));
	g_assert_nonnull(error);
}

/*
 * test_blocks_file_fix_by_index:
 * The archive path passes the record index: put N0000035.RDB at its
 * shipped index 958 (padding with empty RDI records) and check that
 * object 36 of root 0 gets DFU's corrected door height.
 */
static void
test_blocks_file_fix_by_index(void)
{
	TObj root0[37];
	TRoot roots[1];
	RdbLayout layout;
	g_autoptr(GBytes) rdb = NULL;
	g_autoptr(GBytes) empty = NULL;
	g_autoptr(GBytes) bsa = NULL;
	g_autoptr(LfBlocksFile) file = NULL;
	g_autoptr(LfRdbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GPtrArray) records = NULL;
	const LfRdbObject *objs;
	guint n;
	guint i;

	fill_models(root0, G_N_ELEMENTS(root0));
	roots[0].n = G_N_ELEMENTS(root0);
	roots[0].objs = root0;
	rdb = build_rdb(roots, 1, 1, &layout);
	empty = g_bytes_new(NULL, 0);

	names = g_ptr_array_new_with_free_func(g_free);
	records = g_ptr_array_new();
	for (i = 0; i < 959; i++) {
		if (i == 958) {
			g_ptr_array_add(names, g_strdup("N0000035.RDB"));
			g_ptr_array_add(records, rdb);
		} else {
			g_ptr_array_add(names, g_strdup_printf("R%04u.RDI", i));
			g_ptr_array_add(records, empty);
		}
	}
	bsa = lf_tw_bsa_names(959, (const gchar * const *)names->pdata,
	                      (GBytes * const *)records->pdata);

	file = lf_blocks_file_new_from_bytes(bsa, &error);
	g_assert_no_error(error);
	block = lf_blocks_file_get_rdb(file, 958, &error);
	g_assert_no_error(error);
	objs = lf_rdb_block_get_objects(block, 0, &n);
	g_assert_cmpuint(n, ==, 37);
	g_assert_cmpint(objs[36].y_pos, ==, -300);
	g_assert_cmpint(objs[35].y_pos, ==, 0);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/formats/blocks/rmb-decode", test_rmb_decode);
	g_test_add_func("/formats/blocks/rmb-malformed", test_rmb_malformed);
	g_test_add_func("/formats/blocks/rdb-decode", test_rdb_decode);
	g_test_add_func("/formats/blocks/rdb-malformed", test_rdb_malformed);
	g_test_add_func("/formats/blocks/rdb-fixes", test_rdb_fixes);
	g_test_add_func("/formats/blocks/rdb-fix-skipped", test_rdb_fix_skipped);
	g_test_add_func("/formats/blocks/type-from-name", test_type_from_name);
	g_test_add_func("/formats/blocks/archive", test_blocks_file);
	g_test_add_func("/formats/blocks/archive-errors", test_blocks_file_errors);
	g_test_add_func("/formats/blocks/archive-fix-by-index", test_blocks_file_fix_by_index);

	return g_test_run();
}

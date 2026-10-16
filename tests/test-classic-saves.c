/*
 * test-classic-saves.c - classic Daggerfall save import (M11 U11.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a synthetic classic save (SAVETREE.DAT, SAVEVARS.DAT,
 * SAVENAME.TXT, IMAGE.RAW) is written by this file field by field
 * following DFU's layout; no game data or text.  The apply test imports
 * it into the synthetic session world of lf-test-session (with the M3
 * item templates) and round-trips the result through an LfSaveGame slot.
 */

#include <librefall.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-writer.h"

#include <glib/gstdio.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* the synthetic save                                                  */
/* ------------------------------------------------------------------ */

/* record ids */
#define ID_CHARACTER   (100)
#define ID_INVENTORY   (200)
#define ID_WAGON       (201)
#define ID_SWORD       (300)
#define ID_HACKED      (301)
#define ID_WAGON_ITEM  (302)
#define ID_UNKNOWN     (303)
#define ID_ARROWS      (304)
#define ID_POSITION    (400)
#define ID_QUEST       (500)
#define ID_LOOP_A      (600)
#define ID_LOOP_B      (601)
#define ID_LIGHT       (700)
#define ID_SHORT       (800)

/* where the character stands: map pixel (101, 200) of the session world */
#define SAVE_WORLD_X   (101 * 32768 + 16384)
#define SAVE_WORLD_Z   ((499 - 200) * 32768 + 16384)
#define SAVE_TIME      (123456789u)
#define SAVE_GOLD      (1234u)

/*
 * the 71-byte record root; @extra bytes of data follow (zero unless the
 * caller patches them)
 */
static gsize
record_begin(
	GByteArray *b,
	guint8      type,
	guint32     id,
	guint32     parent,
	guint16     sprite,
	gint32      x,
	gint32      z
){
	gsize start;

	start = b->len;
	lf_tw_u8(b, type);
	lf_tw_i16(b, 64);       /* pitch */
	lf_tw_i16(b, 512);      /* yaw: a quarter turn, east */
	lf_tw_i16(b, 0);        /* roll */
	lf_tw_i32(b, x);
	lf_tw_i32(b, -128);
	lf_tw_i32(b, z);
	lf_tw_zeros(b, 27 - b->len + start);
	lf_tw_u16(b, sprite);
	lf_tw_u16(b, 0);        /* picture 2 */
	lf_tw_u32(b, id);
	lf_tw_zeros(b, 38 - (b->len - start));
	lf_tw_u8(b, 0);         /* quest id */
	lf_tw_u32(b, parent);
	lf_tw_u32(b, 4321);     /* time */
	lf_tw_zeros(b, 67 - (b->len - start));
	lf_tw_u32(b, 0);        /* parent record type */
	g_assert_cmpuint(b->len - start, ==, LF_CLASSIC_RECORD_ROOT_SIZE);
	return start;
}

/* appends a length-prefixed record from @record */
static void
add_record(
	GByteArray *file,
	GByteArray *record,
	gint32      stored_length
){
	lf_tw_i32(file, stored_length);
	lf_tw_bytes(file, record->data, record->len);
}

/* the character record data (after the root) */
static void
character_data(
	GByteArray *b,
	guint8      race_byte,
	guint8      race2_byte
){
	g_autoptr(GBytes) career = NULL;
	LfTmCareer fields;
	gsize start;
	guint i;

	start = b->len;
	lf_tw_fixed(b, "Test Hero", 32);
	for (i = 0; i < 8; i++)
		lf_tw_i16(b, (gint16)(40 + i));         /* current stats */
	for (i = 0; i < 8; i++)
		lf_tw_i16(b, (gint16)(30 + i));         /* base stats */
	lf_tw_u8(b, 0x03);                          /* female (low bit) */
	lf_tw_u8(b, 1);                             /* on foot */
	lf_tw_u8(b, 0);
	lf_tw_u8(b, race_byte);
	for (i = 0; i < 7; i++)
		lf_tw_u8(b, (guint8)(i + 1));          /* armour values */
	lf_tw_zeros(b, 0x50 - (b->len - start));
	lf_tw_u32(b, 0x5);                          /* skills raised */
	lf_tw_u32(b, 0x1);
	lf_tw_i32(b, 120);                          /* starting level-up sum */
	lf_tw_i16(b, 60);                           /* base health: the maximum */
	lf_tw_zeros(b, 0x74 - (b->len - start));
	lf_tw_u32(b, 0);                            /* house */
	lf_tw_u32(b, 0);                            /* ship */
	lf_tw_i16(b, 45);                           /* current health */
	lf_tw_i16(b, 61);                           /* the other maximum */
	lf_tw_u8(b, 3);                             /* face */
	lf_tw_u8(b, 7);                             /* level */
	lf_tw_zeros(b, 0x83 - (b->len - start));
	lf_tw_u8(b, 1);                             /* reflexes: high */
	lf_tw_u8(b, 0);
	lf_tw_u32(b, SAVE_GOLD);
	lf_tw_zeros(b, 4);                          /* magic effects */
	lf_tw_i16(b, 33);                           /* magicka */
	lf_tw_i16(b, 80);
	for (i = 0; i < 5; i++)
		lf_tw_i16(b, (gint16)(i * 2 - 3));     /* reputation */
	lf_tw_u16(b, 64 * 50);                      /* fatigue */
	for (i = 0; i < 35; i++) {
		lf_tw_i16(b, (gint16)(10 + i));         /* skill */
		lf_tw_i16(b, (gint16)i);                /* uses */
		lf_tw_i16(b, 0);
	}
	for (i = 0; i < LF_CLASSIC_EQUIPPED_COUNT; i++)
		lf_tw_u32(b, i == 0 ? ID_SWORD : 0);    /* the sword in the first slot */
	lf_tw_zeros(b, 0x1f2 - (b->len - start));
	lf_tw_u8(b, race2_byte);
	lf_tw_zeros(b, 0x21d - (b->len - start));
	lf_tw_u8(b, 150);                           /* vampire clan (not Anthotis) */
	lf_tw_zeros(b, 0x224 - (b->len - start));
	lf_tw_u8(b, (guint8)(gint8)-2);             /* biography reaction modifier */
	for (i = 0; i < 5; i++)
		lf_tw_u8(b, (guint8)(10 + i));
	lf_tw_zeros(b, 0x230 - (b->len - start));
	lf_tm_career_init(&fields, LF_TM_QUICK_CLASS);
	career = lf_tm_career_record(&fields);
	lf_tw_bytes(b, g_bytes_get_data(career, NULL), g_bytes_get_size(career));
	g_assert_cmpuint(b->len - start, ==, LF_CLASSIC_CHARACTER_DATA_SIZE);
}

/* an item record's data */
static void
item_data(
	GByteArray  *b,
	const gchar *name,
	guint16      group,
	guint16      index,
	guint16      image1,
	guint16      material,
	guint8       type_dependent
){
	guint i;

	lf_tw_fixed(b, name, 32);
	lf_tw_u16(b, group);
	lf_tw_u16(b, index);
	lf_tw_u32(b, 77);          /* value */
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 0);           /* flags */
	lf_tw_u16(b, 40);          /* condition */
	lf_tw_u16(b, 50);          /* max condition */
	lf_tw_u8(b, 0);
	lf_tw_u8(b, type_dependent);
	lf_tw_u16(b, image1);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, material);
	lf_tw_u8(b, 2);            /* dye */
	lf_tw_u32(b, 8);           /* two kilograms */
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 0);           /* message */
	lf_tw_u8(b, 0);
	lf_tw_u8(b, 0);
	for (i = 0; i < 10; i++) {
		lf_tw_i16(b, i == 0 ? 5 : -1);   /* one enchantment */
		lf_tw_i16(b, i == 0 ? 9 : -1);
	}
}

/* one item record under @parent */
static void
add_item(
	GByteArray  *file,
	guint32      id,
	guint32      parent,
	const gchar *name,
	guint16      group,
	guint16      index,
	guint16      image1,
	guint16      material,
	guint8       type_dependent
){
	g_autoptr(GByteArray) r = NULL;

	r = g_byte_array_new();
	record_begin(r, LF_CLASSIC_RECORD_ITEM, id, parent, 0, 0, 0);
	item_data(r, name, group, index, image1, material, type_dependent);
	add_record(file, r, (gint32)r->len);
}

/* a bare record of @type with @extra data bytes */
static void
add_plain(
	GByteArray *file,
	guint8      type,
	guint32     id,
	guint32     parent,
	guint16     sprite,
	guint       extra
){
	g_autoptr(GByteArray) r = NULL;

	r = g_byte_array_new();
	record_begin(r, type, id, parent, sprite, SAVE_WORLD_X, SAVE_WORLD_Z);
	lf_tw_zeros(r, extra);
	add_record(file, r, (gint32)r->len);
}

/*
 * savetree:
 * Header, two buildings, then: the character, its inventory and wagon
 * containers, items (a sword equipped, a hacked one, a wagon item, an
 * unknown template, arrows), the position record, a quest record and a
 * duplicate of it, a parent cycle, a light record (length / 39), a
 * zero-length record, a too-short record and a trailing empty record.
 */
static GBytes *
savetree(
	guint8  environment,
	guint8  race_byte,
	guint8  race2_byte
){
	GByteArray *b;
	g_autoptr(GByteArray) r = NULL;
	guint i;

	b = g_byte_array_new();
	lf_tw_i32(b, LF_CLASSIC_SAVE_TREE_VERSION);
	lf_tw_i32(b, 1);
	lf_tw_i32(b, 2);
	lf_tw_i32(b, 3);
	lf_tw_u16(b, 0x1234);
	lf_tw_u8(b, environment);

	/* --- two building records --- */
	lf_tw_i32(b, 2 * LF_CLASSIC_BUILDING_RECORD_SIZE);
	for (i = 0; i < 2; i++) {
		lf_tw_u16(b, (guint16)(500 + i));   /* name seed */
		lf_tw_zeros(b, 16);
		lf_tw_u16(b, (guint16)(40 + i));    /* faction */
		lf_tw_i16(b, (gint16)(i + 1));      /* sector */
		lf_tw_u16(b, 0x77);                 /* location id */
		lf_tw_u8(b, (guint8)(i + 2));       /* building type */
		lf_tw_u8(b, 9);                     /* quality */
	}

	/* --- the character and its containers --- */
	r = g_byte_array_new();
	record_begin(r, LF_CLASSIC_RECORD_CHARACTER, ID_CHARACTER, 0, 0, 0, 0);
	character_data(r, race_byte, race2_byte);
	add_record(b, r, (gint32)r->len);
	add_plain(b, LF_CLASSIC_RECORD_CONTAINER, ID_INVENTORY, ID_CHARACTER, 0, 8);
	add_plain(b, LF_CLASSIC_RECORD_CONTAINER, ID_WAGON, ID_CHARACTER, 4, 8);

	/* --- items: a dagger (weapons 0), arrows (weapons 18) --- */
	add_item(b, ID_SWORD, ID_INVENTORY, "Test Dagger", LF_ITEM_GROUP_WEAPONS, 0,
	         (guint16)((210 << 7) | 3), 1, 0);
	add_item(b, ID_HACKED, ID_INVENTORY, "Hacked", LF_ITEM_GROUP_WEAPONS, 0, 0, 1, 0);
	add_item(b, ID_WAGON_ITEM, ID_WAGON, "Wagon Thing", LF_ITEM_GROUP_WEAPONS, 0,
	         (guint16)((210 << 7) | 4), 1, 0);
	add_item(b, ID_UNKNOWN, ID_INVENTORY, "Unknown", LF_ITEM_GROUP_MISC_ITEMS, 99,
	         (guint16)((210 << 7) | 5), 0, 0);
	add_item(b, ID_ARROWS, ID_INVENTORY, "Arrows", LF_ITEM_GROUP_WEAPONS, 18,
	         (guint16)((210 << 7) | 6), 0, 30);

	/* --- the place, quests, oddities --- */
	add_plain(b, LF_CLASSIC_RECORD_CHARACTER_POSITION, ID_POSITION, 0, 0, 4);
	add_plain(b, LF_CLASSIC_RECORD_QBN_DATA, ID_QUEST, 0, 0, 12);
	add_plain(b, LF_CLASSIC_RECORD_QBN_DATA, ID_QUEST, 0, 0, 3);       /* duplicate id */
	add_plain(b, LF_CLASSIC_RECORD_MARKER, ID_LOOP_A, ID_LOOP_B, 0, 0);
	add_plain(b, LF_CLASSIC_RECORD_MARKER, ID_LOOP_B, ID_LOOP_A, 0, 0);
	g_clear_pointer(&r, g_byte_array_unref);
	r = g_byte_array_new();
	record_begin(r, LF_CLASSIC_RECORD_LIGHT, ID_LIGHT, 0, 0, 0, 0);
	lf_tw_zeros(r, 39 * 2 - LF_CLASSIC_RECORD_ROOT_SIZE);
	add_record(b, r, 2);                                               /* 78 / 39 */
	lf_tw_i32(b, 0);                                                   /* empty */
	lf_tw_i32(b, 5);                                                   /* too short */
	lf_tw_u8(b, LF_CLASSIC_RECORD_DOOR);
	lf_tw_zeros(b, 4);
	lf_tw_i32(b, 0);                                                   /* trailing */
	return g_byte_array_free_to_bytes(b);
}

/* SAVEVARS.DAT with every parsed field set */
static GBytes *
savevars(void)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_zeros(b, LF_CLASSIC_SAVE_VARS_MIN_SIZE + 2 * LF_CLASSIC_FACTION_RECORD_SIZE);
	for (i = 0; i < 5; i++)
		lf_tw_patch_u32(b, 0x30 + i * 4, (guint32)(i + 1));   /* biography modifiers */
	b->data[0x7c] = 2;                                         /* emperor's son */
	lf_tw_patch_u16(b, 0xf5, 0x11);                            /* cautious, inns */
	for (i = 0; i < LF_CLASSIC_GLOBAL_VAR_COUNT; i++)
		b->data[0x34f + i] = (guint8)(i % 3);
	lf_tw_patch_u16(b, 0x38f, 12);                             /* last spell cost */
	b->data[0x391] = 1;                                        /* day */
	b->data[0x3a3] = 4;                                        /* crime */
	lf_tw_patch_u32(b, 0x3ab, 99);                             /* breath */
	b->data[0x3bf] = 0x40;                                     /* weapon drawn */
	lf_tw_patch_u32(b, 0x3c9, SAVE_TIME);
	b->data[0x3d9] = 1;                                        /* left hand */
	lf_tw_patch_u16(b, 0x3da + 74, (guint16)(gint16)-7);       /* region 0 legal rep */
	b->data[0x173b] = 0x48;                                    /* god mode, all maps */
	lf_tw_patch_u32(b, 0x1750, 25600000);                      /* small ship */
	lf_tw_patch_u32(b, 0x179a, 777);                           /* last skill check */
	for (i = 0; i < 6; i++)
		b->data[0x17a2 + i] = (guint8)(i + 1);                 /* weathers */
	for (i = 0; i < 2; i++) {
		gsize base;

		base = 0x17d0 + i * LF_CLASSIC_FACTION_RECORD_SIZE;
		b->data[base] = 3;                                     /* type */
		memcpy(b->data + base + 3, i == 0 ? "Faction A" : "Faction B", 9);
		lf_tw_patch_u16(b, base + 29, (guint16)(10 * (i + 1)));  /* reputation */
		lf_tw_patch_u16(b, base + 33, (guint16)(200 + i));      /* id */
	}
	return g_byte_array_free_to_bytes(b);
}

/* writes a save into @saves_dir/@dir_name (mixed case on purpose) */
static void
write_save(
	const gchar *saves_dir,
	const gchar *dir_name,
	guint8       environment,
	guint8       race_byte,
	guint8       race2_byte
){
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GBytes) tree = NULL;
	g_autoptr(GBytes) vars = NULL;
	g_autofree guint8 *image = NULL;

	dir = g_build_filename(saves_dir, dir_name, NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	tree = savetree(environment, race_byte, race2_byte);
	vars = savevars();
	path = g_build_filename(dir, "SAVETREE.DAT", NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(tree, NULL),
	                                  (gssize)g_bytes_get_size(tree), NULL));
	g_free(path);
	path = g_build_filename(dir, "savevars.dat", NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(vars, NULL),
	                                  (gssize)g_bytes_get_size(vars), NULL));
	g_free(path);
	path = g_build_filename(dir, "SAVENAME.TXT", NULL);
	g_assert_true(g_file_set_contents(path, "Before the Hold\0junk", 20, NULL));
	g_free(path);
	path = g_build_filename(dir, "IMAGE.RAW", NULL);
	image = g_malloc0(80 * 50);
	image[0] = 7;
	g_assert_true(g_file_set_contents(path, (const gchar *)image, 80 * 50, NULL));
}

/* ------------------------------------------------------------------ */
/* tests                                                               */
/* ------------------------------------------------------------------ */

static void
test_tree(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfClassicSaveTree) tree = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) items = NULL;
	g_autoptr(GBytes) light = NULL;
	LfClassicRecord *character;
	LfClassicRecord *record;
	gint32 x;
	gint32 z;
	gint16 yaw;
	guint16 seed;
	gint16 sector;
	guint8 type;

	bytes = savetree(LF_CLASSIC_ENVIRONMENT_DUNGEON, 0, 0);
	tree = lf_classic_save_tree_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	/* header and buildings */
	lf_classic_save_tree_get_header_position(tree, &x, NULL, &z);
	g_assert_cmpint(x, ==, 1);
	g_assert_cmpint(z, ==, 3);
	g_assert_cmpuint(lf_classic_save_tree_get_map_id(tree), ==, 0x1234);
	g_assert_cmpint(lf_classic_save_tree_get_environment(tree), ==,
	                LF_CLASSIC_ENVIRONMENT_DUNGEON);
	g_assert_cmpuint(lf_classic_save_tree_get_building_count(tree), ==, 2);
	g_assert_true(lf_classic_save_tree_get_building(tree, 1, &seed, NULL, &sector, NULL, &type,
	                                                NULL));
	g_assert_cmpuint(seed, ==, 501);
	g_assert_cmpint(sector, ==, 2);
	g_assert_cmpuint(type, ==, 3);
	g_assert_false(lf_classic_save_tree_get_building(tree, 2, NULL, NULL, NULL, NULL, NULL, NULL));

	/* records: 14 written, one duplicate dropped, the short one kept as failed */
	g_assert_cmpuint(lf_classic_save_tree_get_duplicate_count(tree), ==, 1);
	g_assert_cmpuint(lf_classic_save_tree_get_record_count(tree), ==, 14);
	character = lf_classic_save_tree_find_record(tree, LF_CLASSIC_RECORD_CHARACTER, NULL);
	g_assert_nonnull(character);
	g_assert_true(lf_classic_save_tree_lookup(tree, ID_CHARACTER) == character);
	g_assert_null(lf_classic_record_get_parent(character));
	g_assert_cmpuint(lf_classic_record_get_child_count(character), ==, 2);
	record = lf_classic_save_tree_lookup(tree, ID_SWORD);
	g_assert_cmpuint(lf_classic_record_get_id(lf_classic_record_get_parent(record)), ==,
	                 ID_INVENTORY);
	g_assert_cmpuint(lf_classic_record_get_parent_id(record), ==, ID_INVENTORY);
	g_assert_cmpuint(lf_classic_record_get_time(record), ==, 4321);
	lf_classic_record_get_orientation(record, NULL, &yaw, NULL);
	g_assert_cmpint(yaw, ==, 512);
	items = lf_classic_save_tree_find_records(tree, LF_CLASSIC_RECORD_ITEM, NULL);
	g_assert_cmpuint(items->len, ==, 5);
	g_assert_cmpuint(lf_classic_record_get_sprite_index(lf_classic_save_tree_lookup(tree,
	                 ID_WAGON)), ==, 4);

	/* the light record's length is stored divided by 39 */
	record = lf_classic_save_tree_lookup(tree, ID_LIGHT);
	g_assert_nonnull(record);
	light = lf_classic_record_get_stream(record);
	g_assert_cmpuint(g_bytes_get_size(light), ==, 78);

	/* the cycle is cut: both records are reachable from the top */
	g_assert_true(lf_classic_record_get_parent(lf_classic_save_tree_lookup(tree, ID_LOOP_A)) ==
	              NULL ||
	              lf_classic_record_get_parent(lf_classic_save_tree_lookup(tree, ID_LOOP_B)) ==
	              NULL);
	{
		g_autoptr(GPtrArray) markers = NULL;

		markers = lf_classic_save_tree_find_records(tree, LF_CLASSIC_RECORD_MARKER, NULL);
		g_assert_cmpuint(markers->len, ==, 2);
	}

	/* the short record failed but was kept (id 0) */
	record = lf_classic_save_tree_lookup(tree, 0);
	g_assert_nonnull(record);
	g_assert_true(lf_classic_record_is_failed(record));
	g_assert_cmpuint(lf_classic_record_get_type_id(record), ==, LF_CLASSIC_RECORD_DOOR);
	{
		g_autoptr(GBytes) data = NULL;

		data = lf_classic_record_get_data(record);
		g_assert_cmpuint(g_bytes_get_size(data), ==, 0);
	}

	/* a record that would end exactly at the end of the file stops reading (DFU) */
	{
		g_autoptr(GBytes) cut = NULL;
		g_autoptr(LfClassicSaveTree) shorter = NULL;

		cut = g_bytes_new_from_bytes(bytes, 0, g_bytes_get_size(bytes) - 4);
		shorter = lf_classic_save_tree_new_from_bytes(cut, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(lf_classic_save_tree_get_record_count(shorter), ==, 13);
	}
}

static void
test_tree_errors(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfClassicSaveTree) tree = NULL;
	g_autofree guint8 *copy = NULL;
	const guint8 *data;
	gsize length;
	gsize cut;

	bytes = savetree(LF_CLASSIC_ENVIRONMENT_OUTSIDE, 0, 0);
	data = (const guint8 *)g_bytes_get_data(bytes, &length);

	/* wrong version */
	copy = g_memdup2(data, length);
	copy[0] = 0x27;
	{
		g_autoptr(GBytes) wrong = NULL;

		wrong = g_bytes_new(copy, length);
		tree = lf_classic_save_tree_new_from_bytes(wrong, &error);
		g_assert_null(tree);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}

	/* building block larger than the file */
	memcpy(copy, data, length);
	copy[19] = 0xff;
	copy[20] = 0xff;
	copy[21] = 0x0f;
	{
		g_autoptr(GBytes) wrong = NULL;

		wrong = g_bytes_new(copy, length);
		tree = lf_classic_save_tree_new_from_bytes(wrong, &error);
		g_assert_null(tree);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}

	/* every truncation either fails cleanly or parses (never crashes) */
	for (cut = 0; cut < length; cut += 7) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfClassicSaveTree) partial = NULL;
		g_autoptr(GError) local = NULL;

		part = g_bytes_new(data, cut);
		partial = lf_classic_save_tree_new_from_bytes(part, &local);
		g_assert_true((partial == NULL) == (local != NULL));
		if (cut < LF_CLASSIC_SAVE_TREE_HEADER_SIZE + 4)
			g_assert_null(partial);
	}

	/* a missing file is an IO error */
	tree = lf_classic_save_tree_new_from_file("/nonexistent/SAVETREE.DAT", &error);
	g_assert_null(tree);
	g_assert_error(error, LF_ERROR, LF_ERROR_IO);
}

static void
test_vars(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) globals = NULL;
	g_autoptr(GBytes) weathers = NULL;
	g_autoptr(GBytes) region = NULL;
	g_autoptr(GBytes) part = NULL;
	g_autoptr(LfClassicSaveVars) vars = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	gint resist_disease;
	gint fatigue;
	gint id;
	gint reputation;

	bytes = savevars();
	vars = lf_classic_save_vars_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_classic_save_vars_get_game_time(vars), ==, SAVE_TIME);
	lf_classic_save_vars_get_biography_modifiers(vars, &resist_disease, NULL, NULL, NULL,
	                                             &fatigue);
	g_assert_cmpint(resist_disease, ==, 1);
	g_assert_cmpint(fatigue, ==, 5);
	g_assert_cmpuint(lf_classic_save_vars_get_emperor_son_index(vars), ==, 2);
	g_assert_cmpuint(lf_classic_save_vars_get_travel_flags(vars), ==, 0x11);
	globals = lf_classic_save_vars_get_global_vars(vars);
	g_assert_cmpuint(g_bytes_get_size(globals), ==, LF_CLASSIC_GLOBAL_VAR_COUNT);
	g_assert_cmpuint(lf_classic_save_vars_get_global_var(vars, 5), ==, 2);
	g_assert_cmpuint(lf_classic_save_vars_get_global_var(vars, 64), ==, 0);
	g_assert_cmpint(lf_classic_save_vars_get_last_spell_cost(vars), ==, 12);
	g_assert_true(lf_classic_save_vars_is_day(vars));
	g_assert_cmpuint(lf_classic_save_vars_get_crime_committed(vars), ==, 4);
	g_assert_false(lf_classic_save_vars_is_in_dungeon_water(vars));
	g_assert_cmpint(lf_classic_save_vars_get_breath_remaining(vars), ==, 99);
	weathers = lf_classic_save_vars_get_climate_weathers(vars);
	g_assert_cmpuint(((const guint8 *)g_bytes_get_data(weathers, NULL))[5], ==, 6);
	g_assert_true(lf_classic_save_vars_is_weapon_drawn(vars));
	g_assert_true(lf_classic_save_vars_is_using_left_hand_weapon(vars));
	g_assert_cmpint(lf_classic_save_vars_get_ship(vars), ==, LF_CLASSIC_SHIP_SMALL);
	g_assert_true(lf_classic_save_vars_get_god_mode(vars));
	g_assert_true(lf_classic_save_vars_get_all_maps_revealed(vars));
	g_assert_cmpuint(lf_classic_save_vars_get_last_skill_check_time(vars), ==, 777);
	region = lf_classic_save_vars_get_region_data(vars, 0);
	g_assert_cmpuint(g_bytes_get_size(region), ==, LF_CLASSIC_REGION_RECORD_SIZE);
	g_assert_null(lf_classic_save_vars_get_region_data(vars, LF_CLASSIC_REGION_COUNT));
	g_assert_cmpint(lf_classic_save_vars_get_region_legal_reputation(vars, 0), ==, -7);
	g_assert_cmpuint(lf_classic_save_vars_get_faction_count(vars), ==, 2);
	g_assert_true(lf_classic_save_vars_get_faction(vars, 1, &id, &reputation, NULL, &name));
	g_assert_cmpint(id, ==, 201);
	g_assert_cmpint(reputation, ==, 20);
	g_assert_cmpstr(name, ==, "Faction B");
	g_assert_false(lf_classic_save_vars_get_faction(vars, 2, NULL, NULL, NULL, NULL));

	/* a short file is refused */
	part = g_bytes_new_from_bytes(bytes, 0, LF_CLASSIC_SAVE_VARS_MIN_SIZE - 1);
	g_assert_null(lf_classic_save_vars_new_from_bytes(part, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_records(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfClassicSaveTree) tree = NULL;
	g_autoptr(LfClassicCharacter) character = NULL;
	g_autoptr(LfClassicCharacter) copy = NULL;
	g_autoptr(LfClassicItem) item = NULL;
	g_autoptr(GPtrArray) inventory = NULL;
	g_autoptr(GError) error = NULL;
	LfClassicRecord *record;
	guint i;
	gboolean saw_wagon;

	bytes = savetree(LF_CLASSIC_ENVIRONMENT_OUTSIDE, 4, 0);
	tree = lf_classic_save_tree_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	record = lf_classic_save_tree_find_record(tree, LF_CLASSIC_RECORD_CHARACTER, NULL);
	character = lf_classic_character_new_from_record(record, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(character->name, ==, "Test Hero");
	g_assert_cmpint(character->current_stats[2], ==, 42);
	g_assert_cmpint(character->base_stats[7], ==, 37);
	g_assert_true(character->female);
	g_assert_cmpint(character->race, ==, 5);
	g_assert_cmpint(character->armor_values[6], ==, 7);
	g_assert_cmpuint(character->skills_raised, ==, G_GUINT64_CONSTANT(0x100000005));
	g_assert_cmpint(character->starting_level_up_skill_sum, ==, 120);
	g_assert_cmpint(character->base_health, ==, 60);
	g_assert_cmpint(character->current_health, ==, 45);
	g_assert_cmpint(character->max_health, ==, 61);
	g_assert_cmpint(character->face_index, ==, 3);
	g_assert_cmpint(character->level, ==, 7);
	g_assert_cmpint(character->reflexes, ==, 1);
	g_assert_cmpuint(character->gold, ==, SAVE_GOLD);
	g_assert_cmpint(character->current_spell_points, ==, 33);
	g_assert_cmpint(character->reputation[0], ==, -3);
	g_assert_cmpint(character->reputation[4], ==, 5);
	g_assert_cmpint(character->current_fatigue, ==, 64 * 50);
	g_assert_cmpint(character->skills[34], ==, 44);
	g_assert_cmpint(character->skill_uses[34], ==, 34);
	g_assert_cmpuint(character->equipped[0], ==, ID_SWORD);
	g_assert_cmpint(character->biography_reaction_mod, ==, -2);
	g_assert_cmpint(character->resistances[4], ==, 14);
	g_assert_nonnull(character->career);
	g_assert_cmpstr(character->career->name, ==, LF_TM_QUICK_CLASS);
	g_assert_false(lf_classic_character_is_transformed(character));
	g_assert_cmpint(lf_classic_character_strip_transformation(character), ==, 0);
	copy = lf_classic_character_copy(character);
	g_assert_cmpstr(copy->name, ==, "Test Hero");

	/* a wrong record type and a short record are errors */
	g_assert_null(lf_classic_character_new_from_record(lf_classic_save_tree_lookup(tree,
	              ID_SWORD), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_classic_item_new_from_record(lf_classic_save_tree_lookup(tree,
	              ID_POSITION), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* items */
	item = lf_classic_item_new_from_record(lf_classic_save_tree_lookup(tree, ID_SWORD), &error);
	g_assert_no_error(error);
	g_assert_cmpstr(item->name, ==, "Test Dagger");
	g_assert_cmpint(item->group, ==, LF_ITEM_GROUP_WEAPONS);
	g_assert_cmpint(item->condition, ==, 40);
	g_assert_cmpint(item->max_condition, ==, 50);
	g_assert_cmpuint(item->image1 >> 7, ==, 210);
	g_assert_cmpint(item->material, ==, 1);
	g_assert_cmpuint(item->weight, ==, 8);
	g_assert_cmpint(item->magic_types[0], ==, 5);
	g_assert_cmpint(item->magic_types[1], ==, -1);

	/* the inventory: the hacked item dropped, the wagon marked */
	inventory = lf_classic_save_tree_get_inventory(tree);
	g_assert_cmpuint(inventory->len, ==, 4);
	saw_wagon = FALSE;
	for (i = 0; i < inventory->len; i++) {
		LfClassicItem *entry;

		entry = (LfClassicItem *)g_ptr_array_index(inventory, i);
		g_assert_cmpuint(entry->record_id, !=, ID_HACKED);
		if (entry->record_id == ID_WAGON_ITEM) {
			g_assert_true(entry->wagon);
			saw_wagon = TRUE;
		} else {
			g_assert_false(entry->wagon);
		}
	}
	g_assert_true(saw_wagon);
}

static void
test_transformation(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfClassicSaveTree) tree = NULL;
	g_autoptr(LfClassicCharacter) character = NULL;
	g_autoptr(GError) error = NULL;

	/* a vampire (race byte 8 = DFU 9) whose original race is a Nord (byte 2) */
	bytes = savetree(LF_CLASSIC_ENVIRONMENT_OUTSIDE, 8, 2);
	tree = lf_classic_save_tree_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	character = lf_classic_character_new_from_record(
		lf_classic_save_tree_find_record(tree, LF_CLASSIC_RECORD_CHARACTER, NULL), &error);
	g_assert_no_error(error);
	g_assert_true(lf_classic_character_is_transformed(character));
	g_assert_cmpint(lf_classic_character_strip_transformation(character), ==,
	                LF_CLASSIC_RACE_VAMPIRE);
	g_assert_cmpint(character->race, ==, LF_RACE_NORD);
	/* +20 removed from everything but intelligence (clan 150 is not Anthotis) */
	g_assert_cmpint(character->current_stats[LF_ATTRIBUTE_STRENGTH], ==, 20);
	g_assert_cmpint(character->current_stats[LF_ATTRIBUTE_INTELLIGENCE], ==, 41);
	/* +30 removed from the vampire skills, never below zero */
	g_assert_cmpint(character->skills[LF_SKILL_JUMPING], ==, 0);
	g_assert_cmpint(character->skills[LF_SKILL_CRITICAL_STRIKE], ==, 14);
	g_assert_cmpint(character->skills[LF_SKILL_MEDICAL], ==, 10);
}

/* a saves directory with SAVE0 used, save1 empty, SAVE3 used */
static gchar *
make_saves_dir(guint8 environment)
{
	gchar *root;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *empty = NULL;

	root = g_dir_make_tmp("lf-classic-XXXXXX", NULL);
	g_assert_nonnull(root);
	arena2 = g_build_filename(root, "ARENA2", NULL);
	g_assert_cmpint(g_mkdir_with_parents(arena2, 0700), ==, 0);
	write_save(root, "SAVE0", environment, 0, 0);
	empty = g_build_filename(root, "save1", NULL);
	g_assert_cmpint(g_mkdir_with_parents(empty, 0700), ==, 0);
	write_save(root, "Save3", environment, 0, 0);
	return root;
}

static void
test_saves(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *found = NULL;
	g_autoptr(GArray) slots = NULL;
	g_autoptr(LfClassicSave) save = NULL;
	g_autoptr(GError) error = NULL;

	root = make_saves_dir(LF_CLASSIC_ENVIRONMENT_OUTSIDE);
	arena2 = g_build_filename(root, "ARENA2", NULL);
	found = lf_classic_saves_find_dir(arena2);
	g_assert_cmpstr(found, ==, root);

	slots = lf_classic_saves_list(root);
	g_assert_cmpuint(slots->len, ==, 2);
	g_assert_cmpuint(g_array_index(slots, guint, 0), ==, 0);
	g_assert_cmpuint(g_array_index(slots, guint, 1), ==, 3);

	save = lf_classic_save_open(root, 3, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_classic_save_get_slot(save), ==, 3);
	g_assert_cmpstr(lf_classic_save_get_name(save), ==, "Before the Hold");
	g_assert_nonnull(lf_classic_save_get_tree(save));
	g_assert_nonnull(lf_classic_save_get_vars(save));
	g_assert_cmpuint(g_bytes_get_size(lf_classic_save_get_image(save)), ==, 80 * 50);

	/* an empty slot, a missing slot, a slot out of range */
	g_assert_null(lf_classic_save_open(root, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_classic_save_open(root, 2, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_classic_save_open(root, 6, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_null(lf_classic_saves_find_dir("/nonexistent/ARENA2"));

	lf_td_rm_rf(root);
}

static void
test_import_variant(void)
{
	g_autofree gchar *root = NULL;
	g_autoptr(LfClassicSave) save = NULL;
	g_autoptr(LfClassicImport) import = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) character = NULL;
	g_autoptr(GVariant) items = NULL;
	g_autoptr(GVariant) position = NULL;
	g_autoptr(GVariant) quests = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *text;
	gint map_x;
	gint map_y;
	gint value;
	guint32 time;
	gfloat yaw;
	gfloat pitch;
	guint i;
	guint equipped;

	root = make_saves_dir(LF_CLASSIC_ENVIRONMENT_DUNGEON);
	save = lf_classic_save_open(root, 0, &error);
	g_assert_no_error(error);
	import = lf_classic_import_new(save, &error);
	g_assert_no_error(error);
	g_assert_true(lf_classic_import_get_save(import) == save);
	g_assert_cmpstr(lf_classic_import_get_character(import)->name, ==, "Test Hero");
	g_assert_cmpuint(lf_classic_import_get_item_count(import), ==, 4);
	g_assert_cmpuint(lf_classic_import_get_quest_record_count(import), ==, 1);
	g_assert_cmpuint(lf_classic_import_get_game_time(import), ==, SAVE_TIME);
	g_assert_cmpint(lf_classic_import_get_environment(import), ==,
	                LF_CLASSIC_ENVIRONMENT_DUNGEON);
	lf_classic_import_get_map_pixel(import, &map_x, &map_y);
	g_assert_cmpint(map_x, ==, 101);
	g_assert_cmpint(map_y, ==, 200);
	/* yaw 512 is a quarter turn clockwise from north: east, librefall yaw 90 */
	lf_classic_import_get_look(import, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon(yaw, 90.0f, 0.001f);
	g_assert_cmpfloat_with_epsilon(pitch, -11.25f, 0.001f);

	state = lf_classic_import_to_variant(import);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));
	g_assert_true(g_variant_lookup(state, "save-name", "&s", &text));
	g_assert_cmpstr(text, ==, "Before the Hold");
	g_assert_true(g_variant_lookup(state, "time", "u", &time));
	g_assert_cmpuint(time, ==, SAVE_TIME);
	character = g_variant_lookup_value(state, "character", G_VARIANT_TYPE_VARDICT);
	g_assert_true(g_variant_lookup(character, "max-health", "i", &value));
	g_assert_cmpint(value, ==, 60);
	g_assert_true(g_variant_lookup(character, "class", "&s", &text));
	g_assert_cmpstr(text, ==, LF_TM_QUICK_CLASS);
	items = g_variant_lookup_value(state, "items", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(items), ==, 4);
	equipped = 0;
	for (i = 0; i < g_variant_n_children(items); i++) {
		g_autoptr(GVariant) item = NULL;
		gboolean on;
		gint stack;
		gint group_index;

		item = g_variant_get_child_value(items, i);
		g_assert_true(g_variant_lookup(item, "equipped", "b", &on));
		equipped += on ? 1 : 0;
		g_assert_true(g_variant_lookup(item, "stack", "i", &stack));
		g_assert_true(g_variant_lookup(item, "group-index", "i", &group_index));
		g_assert_cmpint(stack, ==, group_index == 18 ? 30 : 1);
	}
	g_assert_cmpuint(equipped, ==, 1);
	position = g_variant_lookup_value(state, "position", G_VARIANT_TYPE_VARDICT);
	g_assert_true(g_variant_lookup(position, "environment", "&s", &text));
	g_assert_cmpstr(text, ==, "dungeon");
	g_assert_true(g_variant_lookup(position, "map-x", "i", &value));
	g_assert_cmpint(value, ==, 101);
	quests = g_variant_lookup_value(state, "quests", G_VARIANT_TYPE("a(uuay)"));
	g_assert_cmpuint(g_variant_n_children(quests), ==, 1);
	{
		g_autoptr(GVariant) globals = NULL;

		globals = g_variant_lookup_value(state, "globals", G_VARIANT_TYPE_BYTESTRING);
		g_assert_cmpuint(g_variant_n_children(globals), ==, LF_CLASSIC_GLOBAL_VAR_COUNT);
	}

	lf_td_rm_rf(root);
}

static void
test_import_apply(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfClassicSave) save = NULL;
	g_autoptr(LfClassicImport) import = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *saves = NULL;
	LfPlayer *player;
	LfEntity *entity;
	LfItemCollection *items;
	LfWorld *game_world;
	GVariant *state;
	gfloat yaw;
	gfloat pitch;
	gint map_x;
	gint map_y;
	guint i;
	guint equipped;

	/* --- a started game on the synthetic world --- */
	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	saves = g_build_filename(world.root, "saves", NULL);
	g_object_set(world.config, "debug-seed", 7, "saves-dir", saves, NULL);
	g_object_set(world.config, "start-cell-x", LF_TS_TOWN_X, "start-cell-y", LF_TS_TOWN_Y,
	             NULL);
	session = lf_ts_world_new_session(&world);
	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);

	/* --- the classic save of a character in the dungeon at (101, 200) --- */
	root = make_saves_dir(LF_CLASSIC_ENVIRONMENT_DUNGEON);
	save = lf_classic_save_open(root, 0, &error);
	g_assert_no_error(error);
	import = lf_classic_import_new(save, &error);
	g_assert_no_error(error);
	g_assert_true(lf_classic_import_apply(import, session, &error));
	g_assert_no_error(error);

	/* the player */
	player = lf_session_get_player(session);
	entity = LF_ENTITY(player);
	g_assert_cmpstr(lf_entity_get_name(entity), ==, "Test Hero");
	g_assert_cmpint(lf_entity_get_gender(entity), ==, LF_MOBILE_GENDER_FEMALE);
	g_assert_cmpint(lf_player_get_race(player), ==, LF_RACE_BRETON);
	g_assert_cmpint(lf_entity_get_level(entity), ==, 7);
	g_assert_cmpint(lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_LUCK), ==, 47);
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_ARCHERY), ==, 43);
	g_assert_cmpint(lf_player_get_skill_uses(player, LF_SKILL_ARCHERY), ==, 33);
	g_assert_cmpint(lf_entity_get_max_health(entity), ==, 60);
	g_assert_cmpint(lf_entity_get_health(entity), ==, 45);
	g_assert_cmpint(lf_entity_get_gold(entity), ==, (gint)SAVE_GOLD);
	g_assert_cmpint(lf_player_get_reflexes(player), ==, LF_REFLEXES_HIGH);
	g_assert_cmpint(lf_player_get_face_index(player), ==, 3);
	g_assert_cmpint(lf_player_get_reputation(player, LF_SOCIAL_GROUP_UNDERWORLD), ==, 5);
	g_assert_cmpint(lf_player_get_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_REACTION),
	                ==, -2);
	g_assert_cmpstr(lf_session_get_player_name(session), ==, "Test Hero");

	/* the inventory: dagger (equipped) and arrows; wagon and unknown left out */
	items = lf_entity_get_items(entity);
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, 2);
	equipped = 0;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_equip_table_get_slot(lf_entity_get_equipment(entity), item) != LF_EQUIP_SLOT_NONE) {
			equipped++;
			g_assert_cmpint(lf_item_get_condition(item), ==, 40);
			g_assert_cmpint(lf_item_get_max_condition(item), ==, 50);
			g_assert_cmpint(lf_item_get_enchantment_count(item), ==, 1);
		}
		if (lf_item_get_group_index(item) == 18)
			g_assert_cmpint(lf_item_get_stack_count(item), ==, 30);
	}
	g_assert_cmpuint(equipped, ==, 1);

	/* the time, the place and the look */
	g_assert_cmpuint(lf_world_time_to_classic(lf_session_get_world_time(session)), ==,
	                 SAVE_TIME);
	game_world = lf_session_get_world(session);
	g_assert_cmpint(lf_world_get_space(game_world), ==, LF_SPACE_DUNGEON);
	lf_world_get_map_pixel(game_world, &map_x, &map_y);
	g_assert_cmpint(map_x, ==, LF_TS_DUNGEON_X);
	g_assert_cmpint(map_y, ==, LF_TS_DUNGEON_Y);
	lf_session_get_player_look(session, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon(yaw, 90.0f, 0.01f);

	/* the raw state rides along: save, forget, load */
	state = lf_classic_import_get_session_state(session);
	g_assert_nonnull(state);
	g_assert_true(lf_save_game_save(lf_session_get_save_game(session), "imported",
	                                LF_SAVE_KIND_MANUAL, "classic", &error));
	g_assert_no_error(error);
	g_object_set_data(G_OBJECT(session), "lf-classic-import-state", NULL);
	g_assert_null(lf_classic_import_get_session_state(session));
	g_assert_true(lf_save_game_load(lf_session_get_save_game(session), "imported", &error));
	g_assert_no_error(error);
	state = lf_classic_import_get_session_state(session);
	g_assert_nonnull(state);
	{
		const gchar *name;

		g_assert_true(g_variant_lookup(state, "save-name", "&s", &name));
		g_assert_cmpstr(name, ==, "Before the Hold");
	}
	g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(lf_session_get_player(session))), ==,
	                "Test Hero");

	g_clear_object(&import);
	g_clear_object(&save);
	g_clear_object(&session);
	lf_td_rm_rf(root);
	lf_ts_world_teardown(&world);
}

static void
test_import_errors(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(LfClassicSave) save = NULL;
	g_autoptr(LfClassicImport) import = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GByteArray) b = NULL;

	/* a SAVETREE.DAT without a character record */
	root = make_saves_dir(LF_CLASSIC_ENVIRONMENT_OUTSIDE);
	dir = g_build_filename(root, "SAVE0", NULL);
	path = g_build_filename(dir, "SAVETREE.DAT", NULL);
	b = g_byte_array_new();
	lf_tw_i32(b, LF_CLASSIC_SAVE_TREE_VERSION);
	lf_tw_zeros(b, 15);
	lf_tw_i32(b, 0);
	g_assert_true(g_file_set_contents(path, (const gchar *)b->data, (gssize)b->len, NULL));
	save = lf_classic_save_open_dir(dir, &error);
	g_assert_no_error(error);
	import = lf_classic_import_new(save, &error);
	g_assert_null(import);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a missing SAVEVARS.DAT */
	g_clear_object(&save);
	g_free(path);
	path = g_build_filename(root, "Save3", "savevars.dat", NULL);
	g_assert_cmpint(g_unlink(path), ==, 0);
	save = lf_classic_save_open(root, 3, &error);
	g_assert_null(save);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);

	lf_td_rm_rf(root);
}

/* ------------------------------------------------------------------ */
/* the command line: --list-classic-saves, --new-game --import-classic */

/* build/<type>/librefall beside build/<type>/tests/<this test> */
static gchar *
binary_path(void)
{
	g_autofree gchar *self = NULL;
	g_autofree gchar *tests_dir = NULL;
	g_autofree gchar *out_dir = NULL;
	g_autoptr(GError) error = NULL;

	self = g_file_read_link("/proc/self/exe", &error);
	g_assert_no_error(error);
	tests_dir = g_path_get_dirname(self);
	out_dir = g_path_get_dirname(tests_dir);
	return g_build_filename(out_dir, "librefall", NULL);
}

/*
 * The binary on @arena2 (LIBREFALL_ARENA2, no autodetection, no
 * configuration files, no mods) with @args; the exit status, -1 when it
 * did not exit normally.  The test's isolated HOME and XDG dirs are
 * inherited.
 */
static gint
run_librefall(
	const gchar          *arena2,
	const gchar * const  *args,
	gchar               **out_stdout,
	gchar               **out_stderr
){
	g_autofree gchar *binary = NULL;
	g_auto(GStrv) envp = NULL;
	g_autoptr(GPtrArray) argv = NULL;
	g_autoptr(GError) error = NULL;
	gint wait_status;
	guint i;

	binary = binary_path();
	if (!g_file_test(binary, G_FILE_TEST_IS_EXECUTABLE))
		g_error("%s not built; run `make bin tests`", binary);
	argv = g_ptr_array_new();
	g_ptr_array_add(argv, binary);
	g_ptr_array_add(argv, (gpointer)"--no-c-config");
	g_ptr_array_add(argv, (gpointer)"--no-yaml-config");
	g_ptr_array_add(argv, (gpointer)"--no-mods");
	for (i = 0; args[i] != NULL; i++)
		g_ptr_array_add(argv, (gpointer)args[i]);
	g_ptr_array_add(argv, NULL);

	envp = g_get_environ();
	envp = g_environ_setenv(envp, LF_INSTALL_ENV, arena2, TRUE);
	envp = g_environ_setenv(envp, "LIBREFALL_NO_AUTODETECT", "1", TRUE);
	g_assert_true(g_spawn_sync(NULL, (gchar **)argv->pdata, envp, G_SPAWN_DEFAULT, NULL, NULL,
	                           out_stdout, out_stderr, &wait_status, &error));
	g_assert_no_error(error);
	if (g_spawn_check_wait_status(wait_status, &error))
		return 0;
	if (g_error_matches(error, G_SPAWN_EXIT_ERROR, error->code))
		return error->code;
	return -1;
}

/*
 * --list-classic-saves and --new-game --import-classic N on a synthetic
 * install with SAVE0 beside ARENA2: the listing names the save, the
 * import brings the classic character, place and time into the new
 * game (the session's summary), and a slot without a save fails with
 * LF_EXIT_NO_DATA (2) and its reason.
 */
static void
test_import_cli(void)
{
	LfTsWorld world;
	g_autofree gchar *parent = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	g_autofree gchar *place = NULL;
	gint status;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	parent = g_path_get_dirname(world.arena2);
	write_save(parent, "SAVE0", LF_CLASSIC_ENVIRONMENT_DUNGEON, 0, 0);
	saves = g_build_filename(world.root, "saves", NULL);

	/* --- the listing --- */
	{
		static const gchar * const args[] = { "--list-classic-saves", NULL };

		status = run_librefall(world.arena2, args, &out, &err);
		if (status != 0)
			g_test_message("librefall stderr:\n%s", err);
		g_assert_cmpint(status, ==, 0);
		g_assert_nonnull(strstr(out, "SAVE0"));
		g_assert_nonnull(strstr(out, "Before the Hold"));
		g_clear_pointer(&out, g_free);
		g_clear_pointer(&err, g_free);
	}

	/* --- the import onto a new game --- */
	{
		const gchar *args[] = {
			"--no-window", "--new-game", "--seed", "7", "--frames", "3",
			"-s", "world.view-distance=1", "--saves-dir", saves,
			"--import-classic", "0", NULL
		};

		status = run_librefall(world.arena2, args, &out, &err);
		if (status != 0)
			g_test_message("librefall stderr:\n%s", err);
		g_assert_cmpint(status, ==, 0);
		g_assert_nonnull(strstr(out, "character  Test Hero"));
		place = g_strdup_printf("map pixel  %d, %d", LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y);
		g_assert_nonnull(strstr(out, place));
		g_assert_nonnull(strstr(out, "space      dungeon"));
		g_clear_pointer(&out, g_free);
		g_clear_pointer(&err, g_free);
	}

	/* --- a slot without a save --- */
	{
		const gchar *args[] = {
			"--no-window", "--new-game", "--seed", "7", "--frames", "3",
			"-s", "world.view-distance=1", "--saves-dir", saves,
			"--import-classic", "1", NULL
		};

		status = run_librefall(world.arena2, args, &out, &err);
		g_assert_cmpint(status, ==, 2);
		g_assert_nonnull(strstr(err, "--import-classic 1"));
		g_assert_nonnull(strstr(err, "SAVE1"));
	}

	lf_ts_world_teardown(&world);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/classic/tree/parse", test_tree);
	g_test_add_func("/classic/tree/errors", test_tree_errors);
	g_test_add_func("/classic/vars", test_vars);
	g_test_add_func("/classic/records", test_records);
	g_test_add_func("/classic/records/transformation", test_transformation);
	g_test_add_func("/classic/saves", test_saves);
	g_test_add_func("/classic/import/variant", test_import_variant);
	g_test_add_func("/classic/import/apply", test_import_apply);
	g_test_add_func("/classic/import/errors", test_import_errors);
	g_test_add_func("/classic/import/cli", test_import_cli);
	return g_test_run();
}

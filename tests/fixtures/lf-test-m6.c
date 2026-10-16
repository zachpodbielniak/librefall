/*
 * lf-test-m6.c - synthetic M6 game data: FACTION.TXT
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-test-m6.h.  The FACTION.TXT layout follows the reader's own
 * test (test-formats-tables.c).
 */

#include <librefall.h>
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-m4.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-writer.h"

#include <string.h>

/* invented factions; ids and fields chosen for the M6 rules */
static const gchar faction_text[] =
	"; invented factions for the M6 fixture\r\n"
	";\r\n"
	"\r\n"
	"#201\r\n"
	"\tname: Realm of Fixtures\r\n"
	"\ttype: 7\r\n"
	"\tregion: 1\r\n"
	"\tsgroup: 0\r\n"
	"\tggroup: 15\r\n"
	"\r\n"
	"\t#202\r\n"
	"\t\tname: Guild of Swords\r\n"
	"\t\ttype: 2\r\n"
	"\t\tsgroup: 7\r\n"
	"\t\tggroup: 11\r\n"
	"\t\tenemy: 207\r\n"
	"\t\tflat: 182 3\r\n"
	"\t#203\r\n"
	"\t\tname: Guild of Sparks\r\n"
	"\t\ttype: 2\r\n"
	"\t\tsgroup: 7\r\n"
	"\t\tggroup: 10\r\n"
	"\t\tflat: 182 4\r\n"
	"\t#204\r\n"
	"\t\tname: Temple of Testing\r\n"
	"\t\ttype: 9\r\n"
	"\t\trep: 5\r\n"
	"\t\tsgroup: 7\r\n"
	"\t\tggroup: 17\r\n"
	"\t#205\r\n"
	"\t\tname: Merchants of Mock\r\n"
	"\t\ttype: 12\r\n"
	"\t\tsgroup: 1\r\n"
	"\t\tggroup: 4\r\n"
	"\t#206\r\n"
	"\t\tname: Lord Fixture\r\n"
	"\t\ttype: 4\r\n"
	"\t\tsgroup: 3\r\n"
	"\t\tggroup: 15\r\n"
	"\t\tally: 201\r\n"
	"\t#207\r\n"
	"\t\tname: Shadows of Stubs\r\n"
	"\t\ttype: 13\r\n"
	"\t\tsgroup: 4\r\n"
	"\t\tggroup: 4\r\n"
	"\t\tenemy: 202\r\n";

GBytes *
lf_tm6_faction_txt(void)
{
	return g_bytes_new_static(faction_text, strlen(faction_text));
}

void
lf_tm6_add_m6_data(const gchar *arena2)
{
	g_autoptr(GBytes) factions = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	factions = lf_tm6_faction_txt();
	path = g_build_filename(arena2, "FACTION.TXT", NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(factions, NULL),
	                                  (gssize)g_bytes_get_size(factions), &error));
	g_assert_no_error(error);
}

/* --- U6.2 (society) block --- */

/* --- U6.3 (npcs) block --- */

#define PEOPLE_RDB_ROOTS_OFFSET (20 + 750 * 8 + 750 * 4 + 512)

/* RmbBlockFlatObjectRecord / RmbBlockPeopleRecord, 17 bytes */
static void
people_flat(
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

/* RmbBlock3dObjectRecord, 66 bytes */
static void
people_model(
	GByteArray *b,
	guint32     model_id,
	gint32      x,
	gint32      y,
	gint32      z,
	gint16      y_rotation
){
	lf_tw_i16(b, (gint16)(model_id / 100));
	lf_tw_u8(b, (guint8)(model_id % 100));
	lf_tw_u8(b, 0);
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
people_header(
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
lf_tm6_people_rmb(void)
{
	GByteArray *b;
	gsize sizes;
	gsize start;
	guint i;

	b = g_byte_array_new();
	lf_tw_u8(b, 2);     /* buildings */
	lf_tw_u8(b, 0);     /* misc models */
	lf_tw_u8(b, 2);     /* misc flats */

	/* building positions */
	for (i = 0; i < 32; i++) {
		lf_tw_u32(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_i32(b, i == 0 ? 1024 : (i == 1 ? 2048 : 0));
		lf_tw_i32(b, i == 0 ? 2048 : (i == 1 ? 1024 : 0));
		lf_tw_i32(b, 0);
	}

	/* building data (26 bytes): name seed, ..., faction at 18, type, quality */
	for (i = 0; i < 32; i++) {
		lf_tw_u16(b, (guint16)(i == LF_TM6_PEOPLE_STORE ? 77 : 0));
		lf_tw_zeros(b, 16);
		lf_tw_u16(b, (guint16)(i == LF_TM6_PEOPLE_STORE ? LF_TM6_FACTION_MERCHANTS : 0));
		lf_tw_i16(b, 0);
		lf_tw_u16(b, 0);
		lf_tw_u8(b, (guint8)(i == LF_TM6_PEOPLE_STORE ? LF_TM6_PEOPLE_STORE_TYPE : 17));
		lf_tw_u8(b, (guint8)(i == LF_TM6_PEOPLE_STORE ? 12 : 1));
	}
	lf_tw_zeros(b, 32 * 4);    /* section 2 */
	sizes = b->len;
	lf_tw_zeros(b, 32 * 4);

	/* ground: roads, the northern tile row water; no scenery */
	lf_tw_zeros(b, 8);
	for (i = 0; i < 256; i++)
		lf_tw_u8(b, (guint8)(i < 16 ? 0 : 46));
	for (i = 0; i < 256; i++)
		lf_tw_u8(b, 0xff);
	/* automap: a building square */
	for (i = 0; i < 4096; i++) {
		guint x;
		guint y;

		x = i % 64;
		y = i / 64;
		lf_tw_u8(b, (guint8)(x >= LF_TM6_PEOPLE_BLOCKED_MIN && x <= LF_TM6_PEOPLE_BLOCKED_MAX &&
		                     y >= LF_TM6_PEOPLE_BLOCKED_MIN && y <= LF_TM6_PEOPLE_BLOCKED_MAX ? 1 : 0));
	}
	lf_tw_fixed(b, "PEOPLE.RMB", 13);
	lf_tw_zeros(b, 32 * 13);

	/* building 0: a house with a person by its door */
	start = b->len;
	people_header(b, 1, 1, 0, 0, 0);
	people_model(b, 1000, 0, 0, 0, 0);
	people_flat(b, 64, 0, 64, 182, 1, LF_TM6_FACTION_LORD, 0);
	people_header(b, 0, 0, 0, 0, 0);
	lf_tw_patch_u32(b, sizes, (guint32)(b->len - start));

	/* building 1: the store and its people */
	start = b->len;
	people_header(b, 1, 0, 0, 0, 0);
	people_model(b, 1000, 0, 0, 0, 0);
	people_header(b, 2, 1, 0, 2, 0);
	people_model(b, 1000, 100, -40, 200, 0);
	people_model(b, 2000, 0, 0, 0, 512);
	people_flat(b, 64, -32, 128, 199, 8, 0, 0);
	people_flat(b, 400, 0, 300, 182, 2, LF_TM6_FACTION_MERCHANTS, 0);
	people_flat(b, 600, 0, 300, 182, 3, 0, 32);
	lf_tw_patch_u32(b, sizes + 4, (guint32)(b->len - start));

	/* block flats */
	people_flat(b, 100, 0, 200, 210, 1, 0, 0);
	people_flat(b, 2000, 0, -1000, 182, 0, LF_TM6_FACTION_MERCHANTS, 0);
	return g_byte_array_free_to_bytes(b);
}

GBytes *
lf_tm6_people_rdb(void)
{
	static const guint8 types[5] = { 1, 3, 3, 3, 2 };
	static const gint32 pos[5][3] = {
		{ 0, 0, 0 }, { 256, -64, 512 }, { 0, -128, 0 }, { 512, -32, 256 }, { 16, 0, 16 }
	};
	static const gsize res_sizes[5] = { 23, 11, 11, 11, 10 };
	GByteArray *b;
	gsize objects;
	gsize resources;
	gsize unknown_header;
	gsize unknown;
	gsize res;
	guint i;

	b = g_byte_array_new();
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 1);
	lf_tw_u32(b, 1);
	lf_tw_u32(b, PEOPLE_RDB_ROOTS_OFFSET);
	lf_tw_u32(b, 0);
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
	g_assert(b->len == PEOPLE_RDB_ROOTS_OFFSET);

	objects = PEOPLE_RDB_ROOTS_OFFSET + 4;
	resources = objects + 5 * 25;
	lf_tw_i32(b, (gint32)objects);

	/* five objects, doubly linked */
	res = resources;
	for (i = 0; i < 5; i++) {
		lf_tw_i32(b, i < 4 ? (gint32)(objects + (i + 1) * 25) : -1);
		lf_tw_i32(b, i > 0 ? (gint32)(objects + (i - 1) * 25) : -1);
		lf_tw_i32(b, pos[i][0]);
		lf_tw_i32(b, pos[i][1]);
		lf_tw_i32(b, pos[i][2]);
		lf_tw_u8(b, types[i]);
		lf_tw_u32(b, (guint32)res);
		res += res_sizes[i];
	}

	/* model resource (23 bytes) */
	lf_tw_i32(b, 0);
	lf_tw_i32(b, 0);
	lf_tw_i32(b, 0);
	lf_tw_u16(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_i32(b, 0);

	/* flat resources (11 bytes): texture, flags, magnitude, sound, next, action */
	lf_tw_u16(b, (guint16)(199 << 7 | 10));
	lf_tw_zeros(b, 4);
	lf_tw_i32(b, -1);
	lf_tw_u8(b, 0);
	lf_tw_u16(b, (guint16)(210 << 7 | 1));
	lf_tw_zeros(b, 4);
	lf_tw_i32(b, -1);
	lf_tw_u8(b, 0);
	lf_tw_u16(b, (guint16)(182 << 7 | 1));
	lf_tw_u16(b, 32);
	lf_tw_u8(b, (guint8)(LF_TM6_FACTION_LORD & 0xff));
	lf_tw_u8(b, (guint8)(LF_TM6_FACTION_LORD >> 8));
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

static const gchar flats_cfg_text[] =
	"182 1\r\n"
	"an invented lord\r\n"
	"2\r\n"
	"0\r\n"
	"0\r\n"
	"7\r\n"
	"\r\n"
	"182 2\r\n"
	"an invented trader\r\n"
	"1\r\n"
	"0\r\n"
	"0\r\n"
	"9\r\n";

GBytes *
lf_tm6_flats_cfg(void)
{
	return g_bytes_new_static(flats_cfg_text, strlen(flats_cfg_text));
}

/* writes @bytes as ARENA2/@name */
static void
people_write(
	const gchar *arena2,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(arena2, name, NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), &error));
	g_assert_no_error(error);
}

/* adds @name once, with the record @make() returns */
static void
people_add_block(
	GPtrArray   *names,
	GPtrArray   *records,
	const gchar *name,
	gboolean     dungeon
){
	guint i;

	for (i = 0; i < names->len; i++) {
		if (g_ascii_strcasecmp((const gchar *)g_ptr_array_index(names, i), name) == 0)
			return;
	}
	g_ptr_array_add(names, g_strdup(name));
	g_ptr_array_add(records, dungeon ? lf_tm6_people_rdb() : lf_tm6_people_rmb());
}

void
lf_tm6_add_people_data(const gchar *arena2)
{
	g_autoptr(GBytes) namegen = NULL;
	g_autoptr(GBytes) flats = NULL;
	g_autoptr(GBytes) maps_bytes = NULL;
	g_autoptr(GBytes) blocks = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GPtrArray) records = NULL;
	g_autoptr(GError) error = NULL;
	guint r;

	lf_tm6_add_m6_data(arena2);
	lf_td_add_interior_data(arena2);
	namegen = lf_tm4_namegen();
	people_write(arena2, "NAMEGEN.DAT", namegen);
	flats = lf_tm6_flats_cfg();
	people_write(arena2, "FLATS.CFG", flats);

	/* every block the fixture's locations name */
	maps_bytes = lf_tm_build_maps(LF_TM_CORRUPT_NONE);
	maps = lf_maps_file_new_from_bytes(maps_bytes, &error);
	g_assert_no_error(error);
	names = g_ptr_array_new_with_free_func(g_free);
	records = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	for (r = 0; r < lf_maps_file_get_region_count(maps); r++) {
		g_autoptr(LfRegion) region = NULL;
		guint l;

		region = lf_maps_file_get_region(maps, r, &error);
		g_assert_no_error(error);
		for (l = 0; l < lf_region_get_location_count(region); l++) {
			g_autoptr(LfLocation) location = NULL;
			const gchar * const *exterior;
			const LfDungeonBlock *dungeon;
			guint n;
			guint i;

			location = lf_maps_file_get_location(maps, r, l, &error);
			g_assert_no_error(error);
			exterior = lf_location_get_block_names(location, &n);
			for (i = 0; i < n; i++)
				people_add_block(names, records, exterior[i], FALSE);
			dungeon = lf_location_get_dungeon_blocks(location, &n);
			for (i = 0; i < n; i++)
				people_add_block(names, records, dungeon[i].block_name, TRUE);
		}
	}
	blocks = lf_tw_bsa_names(names->len, (const gchar * const *)names->pdata,
	                         (GBytes * const *)records->pdata);
	people_write(arena2, "BLOCKS.BSA", blocks);
}

/* --- U6.4 (talk) block --- */

/* --- U6.5 (economy) block --- */

/* --- U6.6 (crime) block --- */

/* --- U6.7 (quests) block --- */

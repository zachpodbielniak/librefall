/*
 * lf-test-maps.c - synthetic MAPS.BSA and CLIMATE/POLITIC.PAK files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Shared by test-formats-maps.c (which checks every decoded field
 * against Daggerfall Unity's MapsFile formulas) and test-world-load.c
 * (which loads a whole synthetic world through the real readers and
 * builders).  The layout of every record is documented in
 * lf-test-maps.h.
 */

#include <librefall.h>
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-writer.h"

#include <string.h>

/*
 * write_record_element:
 * Doors, then the 112-byte LocationRecordElementHeader.
 */
static void
write_record_element(
	GByteArray  *b,
	guint32      n_doors,
	guint        real_doors,
	gint32       x,
	gint32       y,
	guint16      location_id,
	guint16      is_interior,
	guint32      exterior_location_id,
	const gchar *name
){
	guint i;

	lf_tw_u32(b, n_doors);
	for (i = 0; i < real_doors; i++) {
		lf_tw_u16(b, (guint16)i);        /* building data index */
		lf_tw_u8(b, 0);                  /* null */
		lf_tw_u8(b, (guint8)(0x10 + i)); /* mask */
		lf_tw_u8(b, 7);
		lf_tw_u8(b, 9);
	}

	lf_tw_u32(b, 1);                     /* AlwaysOne1 */
	lf_tw_u16(b, 0);
	lf_tw_u8(b, 0);
	lf_tw_i32(b, x);
	lf_tw_u32(b, 0);
	lf_tw_i32(b, y);
	lf_tw_u16(b, is_interior ? 0 : 0x8000);   /* IsExterior */
	lf_tw_u16(b, 0);
	lf_tw_u32(b, 0x11111111);            /* Unknown1 */
	lf_tw_u32(b, 0x22222222);            /* Unknown2 */
	lf_tw_u16(b, 1);                     /* AlwaysOne2 */
	lf_tw_u16(b, location_id);
	lf_tw_u32(b, 0);
	lf_tw_u16(b, is_interior);
	lf_tw_u32(b, exterior_location_id);
	lf_tw_zeros(b, 26);
	lf_tw_fixed(b, name, 32);
	lf_tw_zeros(b, 9);
}

typedef struct {
	guint8 index;
	guint8 number;
	guint8 character;
} RawBlock;

/*
 * write_exterior:
 * Building list header + buildings + the 416-byte ExteriorData.
 */
static void
write_exterior(
	GByteArray     *b,
	guint16         building_count,
	guint           real_buildings,
	const gchar    *another_name,
	gint32          map_id,
	guint8          width,
	guint8          height,
	guint8          letter1,
	guint8          port_town,
	const RawBlock *blocks,
	guint           n_blocks
){
	guint8 index[64];
	guint8 number[64];
	guint8 character[64];
	guint i;

	lf_tw_u16(b, building_count);
	lf_tw_zeros(b, 5);
	for (i = 0; i < real_buildings; i++) {
		lf_tw_u16(b, (guint16)(500 + i));   /* name seed */
		lf_tw_u32(b, 77);                   /* service time limit */
		lf_tw_u16(b, 0);
		lf_tw_u16(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_u32(b, 0);
		lf_tw_u16(b, 42);                   /* faction */
		lf_tw_i16(b, -3);                   /* sector */
		lf_tw_u16(b, 99);                   /* location id */
		lf_tw_u8(b, 0x0f);                  /* tavern */
		lf_tw_u8(b, 17);                    /* quality */
	}

	memset(index, 0, sizeof(index));
	memset(number, 0, sizeof(number));
	memset(character, 0, sizeof(character));
	for (i = 0; i < n_blocks; i++) {
		index[i] = blocks[i].index;
		number[i] = blocks[i].number;
		character[i] = blocks[i].character;
	}

	lf_tw_fixed(b, another_name, 32);
	lf_tw_i32(b, map_id);
	lf_tw_u32(b, 0xABCD);                   /* ExteriorData.LocationId */
	lf_tw_u8(b, width);
	lf_tw_u8(b, height);
	lf_tw_zeros(b, 4);
	lf_tw_u8(b, letter1);
	lf_tw_u8(b, port_town);
	lf_tw_u8(b, 0);
	lf_tw_bytes(b, index, 64);
	lf_tw_bytes(b, number, 64);
	lf_tw_bytes(b, character, 64);
	lf_tw_zeros(b, 34 + 8 + 1 + 22 * 4 + 40 + 4);
}

/*
 * map_table_entry:
 * Packs a 17-byte MAPTABLE entry with junk in the bits DFU masks off,
 * so the decoder must mask exactly as DFU does.
 */
static void
map_table_entry(
	GByteArray *b,
	gint32      map_id,
	gint32      longitude,
	gint32      latitude,
	guint       type,
	gboolean    discovered,
	guint8      dungeon_type,
	guint32     key
){
	guint32 bitfield;

	bitfield = ((guint32)longitude << 8) | 0x5A | ((guint32)type << 25) | 0x80000000u;
	if (discovered)
		bitfield |= 0x40000000u;
	lf_tw_i32(b, map_id);
	lf_tw_u32(b, bitfield);
	lf_tw_i32(b, (gint32)(((guint32)latitude << 8) | 0x7F000000u | 0x33));
	lf_tw_u8(b, dungeon_type);
	lf_tw_u32(b, key);
}

static GBytes *
names_record(
	guint32             count,
	guint               real,
	const gchar * const *names
){
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_u32(b, count);
	for (i = 0; i < real; i++)
		lf_tw_fixed(b, names[i], 32);
	return g_byte_array_free_to_bytes(b);
}

/*
 * lf_tm_region0:
 * Two locations.  0: "Sentinel Docks", a 3 x 1 port town, 2 doors,
 * 1 building, no dungeon.  1: "Castle Test", a 1 x 1 CUST location
 * with a 14-block dungeon tagged as Orsinium (location id 50015).
 * @loc0_end receives the end offset of location 0's MAPPITEM record.
 */
void
lf_tm_region0(
	LfTmCorrupt   corrupt,
	GBytes      **pitem_out,
	GBytes      **ditem_out,
	GBytes      **table_out,
	GBytes      **names_out,
	gsize        *loc0_end
){
	static const gchar * const names[] = { "Sentinel Docks", "Castle Test" };
	static const RawBlock blocks0[] = {
		{ 1, 5, 0x80 },                  /* bit 7 dropped by the byte cast */
		{ 13, 7, 0x53 },                 /* temple, letter1, 'M', 'D' */
		{ 24, 105, 0xC0 }                /* three digit number */
	};
	static const RawBlock blocks1[] = { { 40, 1, 0x00 } };
	GByteArray *b;
	gsize rec0;
	gsize rec1;
	guint i;

	*names_out = names_record(corrupt == LF_TM_CORRUPT_NAME_COUNT ? 0x10000000u : 2, 2, names);

	b = g_byte_array_new();
	map_table_entry(b, 200100 | (3 << 20), LF_TM_LOC0_LONGITUDE, LF_TM_LOC0_LATITUDE, 0, TRUE, 255, 0xDEADBEEF);
	if (corrupt != LF_TM_CORRUPT_TABLE_SHORT)
		map_table_entry(b, 200101, LF_TM_LOC1_LONGITUDE, LF_TM_LOC1_LATITUDE, 7, FALSE, 11, 5);
	*table_out = g_byte_array_free_to_bytes(b);

	/* MAPPITEM: two offsets relative to the end of the table */
	b = g_byte_array_new();
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	rec0 = b->len;
	if (corrupt == LF_TM_CORRUPT_DOOR_COUNT)
		write_record_element(b, 0x40000000u, 2, 1000, 2000, LF_TM_LOC0_ID, 0, 0, "Sentinel Docks");
	else
		write_record_element(b, 2, 2, 1000, 2000, LF_TM_LOC0_ID, 0, 0, "Sentinel Docks");
	write_exterior(b, corrupt == LF_TM_CORRUPT_BUILDING_COUNT ? 0xffff : 1, 1, "Another Sentinel",
	               200100, corrupt == LF_TM_CORRUPT_GRID_SIZE ? 9 : 3,
	               corrupt == LF_TM_CORRUPT_GRID_SIZE ? 8 : 1, 'B', 1, blocks0, 3);
	if (corrupt == LF_TM_CORRUPT_BLOCK_INDEX)
		b->data[b->len - 416 + 49] = 45;
	*loc0_end = b->len;
	rec1 = b->len;
	write_record_element(b, 0, 0, 3000, 4000, LF_TM_LOC1_ID, 0, 0, "Castle Test");
	write_exterior(b, 0, 0, "", 200101, 1, 1, 0, 0, blocks1, 1);
	lf_tw_patch_u32(b, 0, (guint32)(rec0 - 8));
	lf_tw_patch_u32(b, 4, corrupt == LF_TM_CORRUPT_PITEM_OFFSET ? (guint32)b->len : (guint32)(rec1 - 8));
	*pitem_out = g_byte_array_free_to_bytes(b);

	/* MAPDITEM: an unmatched entry with a wild offset (never followed),
	 * then the entry for location 1 */
	b = g_byte_array_new();
	lf_tw_u32(b, corrupt == LF_TM_CORRUPT_DUNGEON_COUNT ? 0x7fffffffu : 2);
	lf_tw_u32(b, 0xFFFFFF00u);
	lf_tw_u16(b, 1);
	lf_tw_u16(b, 9999);
	lf_tw_u32(b, corrupt == LF_TM_CORRUPT_DUNGEON_OFFSET ? 0x1000u : 0);
	lf_tw_u16(b, 1);
	lf_tw_u16(b, LF_TM_LOC1_ID);
	write_record_element(b, 1, 1, 3000, 4000, 50015, 1, LF_TM_LOC1_ID, "Castle Test Dungeon");
	lf_tw_u16(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u16(b, corrupt == LF_TM_CORRUPT_DUNGEON_BLOCKS ? 0xffff : 14);
	lf_tw_zeros(b, 5);
	for (i = 0; i < 14; i++) {
		guint16 bitfield;
		gint8 x;
		gint8 z;

		if (i == 0) {
			x = 0; z = 0;
			bitfield = (guint16)(5 | 0x400 | (1 << 11));         /* W, start */
		} else if (i == 1) {
			x = -1; z = 0;
			bitfield = (guint16)(12 | (4 << 11));                /* B */
		} else if (i == 2) {
			x = 1; z = -1;
			bitfield = (guint16)(1023 | (5 << 11));              /* M */
		} else {
			x = (gint8)i; z = 5;
			bitfield = (guint16)(i | (2 << 11));                 /* L */
		}
		if (corrupt == LF_TM_CORRUPT_RDB_LETTER && i == 3)
			bitfield = (guint16)(1 | (6 << 11));
		lf_tw_u8(b, (guint8)x);
		lf_tw_u8(b, (guint8)z);
		lf_tw_u16(b, bitfield);
	}
	*ditem_out = g_byte_array_free_to_bytes(b);
}

/* region 2: one location, "castle TEST" at map pixel (5, 5), no dungeons */
static void
region2(
	GBytes **pitem_out,
	GBytes **ditem_out,
	GBytes **table_out,
	GBytes **names_out
){
	static const gchar * const names[] = { "castle TEST" };
	static const RawBlock blocks[] = { { 2, 3, 0x00 } };
	GByteArray *b;

	*names_out = names_record(1, 1, names);

	b = g_byte_array_new();
	map_table_entry(b, 5005, 5 * 128, (499 - 5) * 128, 2, FALSE, 255, 0);
	*table_out = g_byte_array_free_to_bytes(b);

	b = g_byte_array_new();
	lf_tw_u32(b, 0);
	write_record_element(b, 0, 0, 0, 0, 77, 0, 0, "castle TEST");
	write_exterior(b, 0, 0, "", 5005, 1, 1, 0, 0, blocks, 1);
	*pitem_out = g_byte_array_free_to_bytes(b);

	b = g_byte_array_new();
	lf_tw_u32(b, 0);
	*ditem_out = g_byte_array_free_to_bytes(b);
}

/*
 * lf_tm_build_maps_with:
 * Region 0 from its four records (any may be replaced), region 1 with
 * an empty MAPNAMES (so it has no locations), region 2 as above.
 */
GBytes *
lf_tm_build_maps_with(
	GBytes *r0_pitem,
	GBytes *r0_ditem,
	GBytes *r0_table,
	GBytes *r0_names
){
	static const gchar * const names[12] = {
		"MAPPITEM.000", "MAPDITEM.000", "MAPTABLE.000", "MAPNAMES.000",
		"MAPPITEM.001", "MAPDITEM.001", "MAPTABLE.001", "MAPNAMES.001",
		"MAPPITEM.002", "MAPDITEM.002", "MAPTABLE.002", "MAPNAMES.002"
	};
	GBytes *records[12];
	GBytes *result;
	guint i;

	records[0] = g_bytes_ref(r0_pitem);
	records[1] = g_bytes_ref(r0_ditem);
	records[2] = g_bytes_ref(r0_table);
	records[3] = g_bytes_ref(r0_names);
	records[4] = g_bytes_new("\0\0\0\0", 4);
	records[5] = g_bytes_new("\0\0\0\0", 4);
	records[6] = g_bytes_new("\0", 1);
	records[7] = g_bytes_new(NULL, 0);
	region2(&records[8], &records[9], &records[10], &records[11]);

	result = lf_tw_bsa_names(12, names, records);
	for (i = 0; i < 12; i++)
		g_bytes_unref(records[i]);
	return result;
}

GBytes *
lf_tm_build_maps(LfTmCorrupt corrupt)
{
	g_autoptr(GBytes) pitem = NULL;
	g_autoptr(GBytes) ditem = NULL;
	g_autoptr(GBytes) table = NULL;
	g_autoptr(GBytes) names = NULL;
	gsize loc0_end;

	lf_tm_region0(corrupt, &pitem, &ditem, &table, &names, &loc0_end);
	return lf_tm_build_maps_with(pitem, ditem, table, names);
}
/* ------------------------------------------------------------------ */
/* PAK fixture                                                          */


/*
 * lf_tm_build_pak:
 * Fills a 1001 x 500 grid with @base, sets @points, and run-length
 * encodes each row into (u16 count, u8 value) runs.
 */
GBytes *
lf_tm_build_pak(
	guint8              base,
	const LfTmPakPoint *points,
	guint               n_points
){
	GByteArray *b;
	guint8 row[LF_PAK_WIDTH];
	guint y;
	guint i;

	b = g_byte_array_new();
	lf_tw_zeros(b, LF_PAK_HEIGHT * 4);
	for (y = 0; y < LF_PAK_HEIGHT; y++) {
		guint x;

		lf_tw_patch_u32(b, y * 4, b->len);
		memset(row, base, sizeof(row));
		for (i = 0; i < n_points; i++) {
			if ((guint)points[i].y == y)
				row[points[i].x] = points[i].value;
		}
		x = 0;
		while (x < LF_PAK_WIDTH) {
			guint run;

			run = 1;
			while (x + run < LF_PAK_WIDTH && row[x + run] == row[x])
				run++;
			lf_tw_u16(b, (guint16)run);
			lf_tw_u8(b, row[x]);
			x += run;
		}
	}
	return g_byte_array_free_to_bytes(b);
}

const LfTmPakPoint lf_tm_climate_points[LF_TM_N_CLIMATE_POINTS] = {
	{ 100, 200, LF_CLIMATE_DESERT },     /* location 0, unshifted */
	{ 101, 200, LF_CLIMATE_MOUNTAIN },   /* pixel (100, 200) shifted; location 1 */
	{ 0, 0, LF_CLIMATE_OCEAN }
};

const LfTmPakPoint lf_tm_politic_points[LF_TM_N_POLITIC_POINTS] = {
	{ 100, 200, 130 },                   /* location 0 unshifted */
	{ 101, 200, 128 },                   /* region 0 at pixel (100, 200) */
	{ 3, 7, 128 + 61 }                   /* region 61, past the 3 regions */
};

LfMapsFile *
lf_tm_open_fixture(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) climate_bytes = NULL;
	g_autoptr(GBytes) politic_bytes = NULL;
	g_autoptr(LfPakFile) climate = NULL;
	g_autoptr(LfPakFile) politic = NULL;
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;

	bytes = lf_tm_build_maps(LF_TM_CORRUPT_NONE);
	maps = lf_maps_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	climate_bytes = lf_tm_build_pak(LF_CLIMATE_WOODLANDS,
	                lf_tm_climate_points, G_N_ELEMENTS(lf_tm_climate_points));
	politic_bytes = lf_tm_build_pak(64,
	                lf_tm_politic_points, G_N_ELEMENTS(lf_tm_politic_points));
	climate = lf_pak_file_new_from_bytes(climate_bytes, "CLIMATE.PAK", &error);
	g_assert_no_error(error);
	politic = lf_pak_file_new_from_bytes(politic_bytes, "POLITIC.PAK", &error);
	g_assert_no_error(error);
	lf_maps_file_set_climate_pak(maps, climate);
	lf_maps_file_set_politic_pak(maps, politic);
	return maps;
}

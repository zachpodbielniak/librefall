/*
 * test-formats-maps.c - MAPS.BSA, CLIMATE/POLITIC.PAK, WOODS.WLD and
 * map coordinate tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every file is synthesized byte by byte; expected values are derived
 * by hand from Daggerfall Unity's MapsFile/WoodsFile/PakFile formulas.
 */

#include <librefall.h>
#include "fixtures/lf-test-writer.h"

#include <glib/gstdio.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* MAPS.BSA fixture                                                     */

typedef enum {
	CORRUPT_NONE,
	CORRUPT_NAME_COUNT,       /* MAPNAMES count far past the record */
	CORRUPT_TABLE_SHORT,      /* MAPTABLE one entry short */
	CORRUPT_PITEM_OFFSET,     /* location 1 record offset past the end */
	CORRUPT_DOOR_COUNT,       /* location 0 door count huge */
	CORRUPT_BUILDING_COUNT,   /* location 0 building count 0xffff */
	CORRUPT_GRID_SIZE,        /* location 0 is 9 x 8 blocks */
	CORRUPT_BLOCK_INDEX,      /* location 0 block 0 index 45 */
	CORRUPT_DUNGEON_COUNT,    /* MAPDITEM count huge */
	CORRUPT_DUNGEON_OFFSET,   /* matched dungeon offset past the end */
	CORRUPT_DUNGEON_BLOCKS,   /* dungeon block count 0xffff */
	CORRUPT_RDB_LETTER        /* dungeon block letter index 6 */
} Corrupt;

/* location ids linking exteriors and dungeons */
#define LOC0_ID   (1234)
#define LOC1_ID   (4321)

/* location 0 sits in map pixel (100, 200), location 1 in (101, 200) */
#define LOC0_LONGITUDE (100 * 128 + 64)
#define LOC0_LATITUDE  ((499 - 200) * 128 + 100)
#define LOC1_LONGITUDE (101 * 128)
#define LOC1_LATITUDE  ((499 - 200) * 128)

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
 * region0:
 * Two locations.  0: "Sentinel Docks", a 3 x 1 port town, 2 doors,
 * 1 building, no dungeon.  1: "Castle Test", a 1 x 1 CUST location
 * with a 14-block dungeon tagged as Orsinium (location id 50015).
 * @loc0_end receives the end offset of location 0's MAPPITEM record.
 */
static void
region0(
	Corrupt  corrupt,
	GBytes **pitem_out,
	GBytes **ditem_out,
	GBytes **table_out,
	GBytes **names_out,
	gsize   *loc0_end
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

	*names_out = names_record(corrupt == CORRUPT_NAME_COUNT ? 0x10000000u : 2, 2, names);

	b = g_byte_array_new();
	map_table_entry(b, 200100 | (3 << 20), LOC0_LONGITUDE, LOC0_LATITUDE, 0, TRUE, 255, 0xDEADBEEF);
	if (corrupt != CORRUPT_TABLE_SHORT)
		map_table_entry(b, 200101, LOC1_LONGITUDE, LOC1_LATITUDE, 7, FALSE, 11, 5);
	*table_out = g_byte_array_free_to_bytes(b);

	/* MAPPITEM: two offsets relative to the end of the table */
	b = g_byte_array_new();
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	rec0 = b->len;
	if (corrupt == CORRUPT_DOOR_COUNT)
		write_record_element(b, 0x40000000u, 2, 1000, 2000, LOC0_ID, 0, 0, "Sentinel Docks");
	else
		write_record_element(b, 2, 2, 1000, 2000, LOC0_ID, 0, 0, "Sentinel Docks");
	write_exterior(b, corrupt == CORRUPT_BUILDING_COUNT ? 0xffff : 1, 1, "Another Sentinel",
	               200100, corrupt == CORRUPT_GRID_SIZE ? 9 : 3,
	               corrupt == CORRUPT_GRID_SIZE ? 8 : 1, 'B', 1, blocks0, 3);
	if (corrupt == CORRUPT_BLOCK_INDEX)
		b->data[b->len - 416 + 49] = 45;
	*loc0_end = b->len;
	rec1 = b->len;
	write_record_element(b, 0, 0, 3000, 4000, LOC1_ID, 0, 0, "Castle Test");
	write_exterior(b, 0, 0, "", 200101, 1, 1, 0, 0, blocks1, 1);
	lf_tw_patch_u32(b, 0, (guint32)(rec0 - 8));
	lf_tw_patch_u32(b, 4, corrupt == CORRUPT_PITEM_OFFSET ? (guint32)b->len : (guint32)(rec1 - 8));
	*pitem_out = g_byte_array_free_to_bytes(b);

	/* MAPDITEM: an unmatched entry with a wild offset (never followed),
	 * then the entry for location 1 */
	b = g_byte_array_new();
	lf_tw_u32(b, corrupt == CORRUPT_DUNGEON_COUNT ? 0x7fffffffu : 2);
	lf_tw_u32(b, 0xFFFFFF00u);
	lf_tw_u16(b, 1);
	lf_tw_u16(b, 9999);
	lf_tw_u32(b, corrupt == CORRUPT_DUNGEON_OFFSET ? 0x1000u : 0);
	lf_tw_u16(b, 1);
	lf_tw_u16(b, LOC1_ID);
	write_record_element(b, 1, 1, 3000, 4000, 50015, 1, LOC1_ID, "Castle Test Dungeon");
	lf_tw_u16(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u16(b, corrupt == CORRUPT_DUNGEON_BLOCKS ? 0xffff : 14);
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
		if (corrupt == CORRUPT_RDB_LETTER && i == 3)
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
 * build_maps_with:
 * Region 0 from its four records (any may be replaced), region 1 with
 * an empty MAPNAMES (so it has no locations), region 2 as above.
 */
static GBytes *
build_maps_with(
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

static GBytes *
build_maps(Corrupt corrupt)
{
	g_autoptr(GBytes) pitem = NULL;
	g_autoptr(GBytes) ditem = NULL;
	g_autoptr(GBytes) table = NULL;
	g_autoptr(GBytes) names = NULL;
	gsize loc0_end;

	region0(corrupt, &pitem, &ditem, &table, &names, &loc0_end);
	return build_maps_with(pitem, ditem, table, names);
}

/* ------------------------------------------------------------------ */
/* PAK fixture                                                          */

typedef struct {
	gint   x;
	gint   y;
	guint8 value;
} PakPoint;

/*
 * build_pak:
 * Fills a 1001 x 500 grid with @base, sets @points, and run-length
 * encodes each row into (u16 count, u8 value) runs.
 */
static GBytes *
build_pak(
	guint8          base,
	const PakPoint *points,
	guint           n_points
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

static const PakPoint climate_points[] = {
	{ 100, 200, LF_CLIMATE_DESERT },     /* location 0, unshifted */
	{ 101, 200, LF_CLIMATE_MOUNTAIN },   /* pixel (100, 200) shifted; location 1 */
	{ 0, 0, LF_CLIMATE_OCEAN }
};

static const PakPoint politic_points[] = {
	{ 100, 200, 130 },                   /* location 0 unshifted */
	{ 101, 200, 128 },                   /* region 0 at pixel (100, 200) */
	{ 3, 7, 128 + 61 }                   /* region 61, past the 3 regions */
};

static LfMapsFile *
open_fixture(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) climate_bytes = NULL;
	g_autoptr(GBytes) politic_bytes = NULL;
	g_autoptr(LfPakFile) climate = NULL;
	g_autoptr(LfPakFile) politic = NULL;
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;

	bytes = build_maps(CORRUPT_NONE);
	maps = lf_maps_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	climate_bytes = build_pak(LF_CLIMATE_WOODLANDS, climate_points, G_N_ELEMENTS(climate_points));
	politic_bytes = build_pak(64, politic_points, G_N_ELEMENTS(politic_points));
	climate = lf_pak_file_new_from_bytes(climate_bytes, "CLIMATE.PAK", &error);
	g_assert_no_error(error);
	politic = lf_pak_file_new_from_bytes(politic_bytes, "POLITIC.PAK", &error);
	g_assert_no_error(error);
	lf_maps_file_set_climate_pak(maps, climate);
	lf_maps_file_set_politic_pak(maps, politic);
	return maps;
}

/* ------------------------------------------------------------------ */
/* Tests: coordinates                                                   */

static void
test_coords(void)
{
	gint a;
	gint b;

	/* MapsFile.LongitudeLatitudeToMapPixel / MapPixelToLongitudeLatitude */
	lf_map_coords_longitude_latitude_to_map_pixel(LOC0_LONGITUDE, LOC0_LATITUDE, &a, &b);
	g_assert_cmpint(a, ==, 100);
	g_assert_cmpint(b, ==, 200);
	lf_map_coords_map_pixel_to_longitude_latitude(100, 200, &a, &b);
	g_assert_cmpint(a, ==, 12800);
	g_assert_cmpint(b, ==, 38272);
	lf_map_coords_longitude_latitude_to_map_pixel(0, 0, &a, &b);
	g_assert_cmpint(a, ==, 0);
	g_assert_cmpint(b, ==, 499);

	/* GetMapPixelID / GetPixelFromPixelID */
	g_assert_cmpint(lf_map_coords_get_map_pixel_id(100, 200), ==, 200100);
	g_assert_cmpint(lf_map_coords_get_map_pixel_id(999, 499), ==, 499999);
	lf_map_coords_get_pixel_from_pixel_id(200100, &a, &b);
	g_assert_cmpint(a, ==, 100);
	g_assert_cmpint(b, ==, 200);
	/* C# % and / truncate toward zero */
	lf_map_coords_get_pixel_from_pixel_id(-1, &a, &b);
	g_assert_cmpint(a, ==, -1);
	g_assert_cmpint(b, ==, 0);
	g_assert_cmpint(lf_map_coords_get_map_pixel_id_from_longitude_latitude(LOC0_LONGITUDE,
	                LOC0_LATITUDE), ==, 200100);

	/* MapPixelToWorldCoord / WorldCoordToMapPixel */
	lf_map_coords_map_pixel_to_world_coord(100, 200, &a, &b);
	g_assert_cmpint(a, ==, 3276800);
	g_assert_cmpint(b, ==, 299 * 32768);
	lf_map_coords_world_coord_to_map_pixel(3276800 + 5000, 299 * 32768 + 100, &a, &b);
	g_assert_cmpint(a, ==, 100);
	g_assert_cmpint(b, ==, 200);
	lf_map_coords_world_coord_to_map_pixel(-1, -1, &a, &b);
	g_assert_cmpint(a, ==, 0);
	g_assert_cmpint(b, ==, 499);
	lf_map_coords_world_coord_to_map_pixel(LF_MAX_WORLD_COORD_X - 1, 0, &a, NULL);
	g_assert_cmpint(a, ==, 999);

	/* WorldCoordToLongitudeLatitude snaps to the map pixel */
	lf_map_coords_world_coord_to_longitude_latitude(3276800 + 5000, 299 * 32768 + 100, &a, &b);
	g_assert_cmpint(a, ==, 12800);
	g_assert_cmpint(b, ==, 38272);

	/* unchecked C# arithmetic wraps: 70000 * 32768 = 2293760000 */
	lf_map_coords_map_pixel_to_world_coord(70000, 499, &a, &b);
	g_assert_cmpint(a, ==, (gint)(2293760000LL - 4294967296LL));
	g_assert_cmpint(b, ==, 0);
}

/* ------------------------------------------------------------------ */
/* Tests: PAK                                                           */

static void
test_pak(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfPakFile) pak = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *data;
	gsize n;
	gsize size;
	gsize cut;
	GByteArray *b;
	g_autoptr(GBytes) overshoot = NULL;
	g_autoptr(LfPakFile) over = NULL;
	guint y;

	bytes = build_pak(LF_CLIMATE_WOODLANDS, climate_points, G_N_ELEMENTS(climate_points));
	pak = lf_pak_file_new_from_bytes(bytes, "CLIMATE.PAK", &error);
	g_assert_no_error(error);

	g_assert_cmpint(lf_pak_file_get_value(pak, 100, 200), ==, LF_CLIMATE_DESERT);
	g_assert_cmpint(lf_pak_file_get_value(pak, 101, 200), ==, LF_CLIMATE_MOUNTAIN);
	g_assert_cmpint(lf_pak_file_get_value(pak, 0, 0), ==, LF_CLIMATE_OCEAN);
	g_assert_cmpint(lf_pak_file_get_value(pak, 1000, 499), ==, LF_CLIMATE_WOODLANDS);
	g_assert_cmpint(lf_pak_file_get_value(pak, 1001, 0), ==, -1);
	g_assert_cmpint(lf_pak_file_get_value(pak, -1, 0), ==, -1);
	g_assert_cmpint(lf_pak_file_get_value(pak, 0, 500), ==, -1);

	data = lf_pak_file_get_data(pak, &n);
	g_assert_cmpuint(n, ==, 1001 * 500);
	g_assert_cmpuint(data[200 * 1001 + 100], ==, LF_CLIMATE_DESERT);

	g_assert_true(lf_pak_file_set_value(pak, 5, 6, 99));
	g_assert_cmpint(lf_pak_file_get_value(pak, 5, 6), ==, 99);
	g_assert_false(lf_pak_file_set_value(pak, 1001, 6, 99));

	/* every truncation fails cleanly */
	size = g_bytes_get_size(bytes);
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfPakFile) p = NULL;
		g_autoptr(GError) local = NULL;

		part = g_bytes_new_from_bytes(bytes, 0, cut);
		p = lf_pak_file_new_from_bytes(part, NULL, &local);
		g_assert_null(p);
		g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
	}

	/* a run overshooting the row end is clipped, not spilled; the
	 * last row's overshoot does not fail */
	b = g_byte_array_new();
	lf_tw_zeros(b, LF_PAK_HEIGHT * 4);
	for (y = 0; y < LF_PAK_HEIGHT; y++) {
		lf_tw_patch_u32(b, y * 4, b->len);
		lf_tw_u16(b, 0);                       /* empty run */
		lf_tw_u8(b, 1);
		lf_tw_u16(b, 2000);
		lf_tw_u8(b, (guint8)(y & 0xff));
	}
	overshoot = g_byte_array_free_to_bytes(b);
	over = lf_pak_file_new_from_bytes(overshoot, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_pak_file_get_value(over, 1000, 499), ==, 499 & 0xff);
	g_assert_cmpint(lf_pak_file_get_value(over, 0, 3), ==, 3);
}

/* ------------------------------------------------------------------ */
/* Tests: MAPS.BSA                                                      */

static void
test_regions(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfRegion) r0 = NULL;
	g_autoptr(LfRegion) r0_again = NULL;
	g_autoptr(LfRegion) r1 = NULL;
	g_autoptr(GError) error = NULL;
	const LfLocationSummary *locs;
	guint n;
	guint index;
	gint value;

	maps = open_fixture();
	g_assert_cmpuint(lf_maps_file_get_region_count(maps), ==, 3);
	g_assert_cmpuint(lf_bsa_file_get_count(lf_maps_file_get_bsa(maps)), ==, 12);

	/* built-in tables */
	g_assert_cmpstr(lf_maps_file_get_region_name(0), ==, "Alik'r Desert");
	g_assert_cmpstr(lf_maps_file_get_region_name(61), ==, "Cybiades");
	g_assert_null(lf_maps_file_get_region_name(62));
	g_assert_cmpint(lf_maps_file_get_region_index("daggerfall"), ==, 17);
	g_assert_cmpint(lf_maps_file_get_region_index("Nowhere"), ==, -1);
	g_assert_cmpint(lf_maps_file_get_region_race(0), ==, 1);
	g_assert_cmpint(lf_maps_file_get_region_race(2), ==, 0);
	g_assert_cmpint(lf_maps_file_get_region_temple(0), ==, 106);
	g_assert_cmpint(lf_maps_file_get_region_temple(61), ==, 94);
	g_assert_cmpint(lf_maps_file_get_region_temple(62), ==, -1);

	r0 = lf_maps_file_get_region(maps, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_region_get_index(r0), ==, 0);
	g_assert_cmpstr(lf_region_get_name(r0), ==, "Alik'r Desert");
	g_assert_cmpuint(lf_region_get_location_count(r0), ==, 2);

	/* the region is decoded once and cached */
	r0_again = lf_maps_file_get_region(maps, 0, &error);
	g_assert_true(r0 == r0_again);

	locs = lf_region_get_locations(r0, &n);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpstr(locs[0].name, ==, "Sentinel Docks");
	g_assert_cmpint(locs[0].map_id, ==, 200100 | (3 << 20));
	g_assert_cmpint(locs[0].longitude, ==, LOC0_LONGITUDE);
	g_assert_cmpint(locs[0].latitude, ==, LOC0_LATITUDE);
	g_assert_cmpint(locs[0].location_type, ==, LF_LOCATION_TYPE_TOWN_CITY);
	g_assert_true(locs[0].discovered);
	g_assert_cmpint(locs[0].dungeon_type, ==, LF_DUNGEON_TYPE_NO_DUNGEON);
	g_assert_cmpuint(locs[0].key, ==, 0xDEADBEEF);
	g_assert_cmpint(locs[0].map_pixel_x, ==, 100);
	g_assert_cmpint(locs[0].map_pixel_y, ==, 200);

	g_assert_cmpstr(locs[1].name, ==, "Castle Test");
	g_assert_cmpint(locs[1].location_type, ==, LF_LOCATION_TYPE_DUNGEON_KEEP);
	g_assert_false(locs[1].discovered);
	g_assert_cmpint(locs[1].dungeon_type, ==, LF_DUNGEON_TYPE_RUINED_CASTLE);
	g_assert_cmpint(locs[1].map_pixel_x, ==, 101);

	g_assert_true(lf_region_get_location(r0, 1) == &locs[1]);
	g_assert_null(lf_region_get_location(r0, 2));
	g_assert_true(lf_region_find_location(r0, "SENTINEL docks", &index));
	g_assert_cmpuint(index, ==, 0);
	g_assert_false(lf_region_find_location(r0, "Sentinel", NULL));
	g_assert_true(lf_region_find_location_by_map_id(r0, 200101, &index));
	g_assert_cmpuint(index, ==, 1);
	g_assert_false(lf_region_find_location_by_map_id(r0, 200100, NULL));

	/* a region with an empty record has no locations, as in DFU */
	r1 = lf_maps_file_get_region(maps, 1, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_region_get_location_count(r1), ==, 0);
	g_assert_cmpstr(lf_region_get_name(r1), ==, "Dragontail Mountains");

	g_assert_null(lf_maps_file_get_region(maps, 3, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);

	/* enum nicks are registered */
	g_assert_true(lf_enum_from_nick(LF_TYPE_LOCATION_TYPE, "dungeon-keep", &value));
	g_assert_cmpint(value, ==, LF_LOCATION_TYPE_DUNGEON_KEEP);
	g_assert_true(lf_enum_from_nick(LF_TYPE_DUNGEON_TYPE, "dragons-den", &value));
	g_assert_cmpint(value, ==, LF_DUNGEON_TYPE_DRAGONS_DEN);
	g_assert_true(lf_enum_from_nick(LF_TYPE_CLIMATE, "mountain-woods", &value));
	g_assert_cmpint(value, ==, LF_CLIMATE_MOUNTAIN_WOODS);
	g_assert_true(lf_enum_from_nick(LF_TYPE_CLIMATE_BASE_TYPE, "swamp", &value));
	g_assert_cmpint(value, ==, LF_CLIMATE_BASE_TYPE_SWAMP);
}

static void
test_location_exterior(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfLocation) loc = NULL;
	g_autoptr(GError) error = NULL;
	const LfLocationRecordHeader *h;
	const LfLocationDoor *doors;
	const LfLocationBuilding *buildings;
	const gchar * const *names;
	LfClimateSettings settings;
	guint n;
	guint8 bi;
	guint8 bn;
	guint8 bc;

	maps = open_fixture();
	loc = lf_maps_file_get_location(maps, 0, 0, &error);
	g_assert_no_error(error);

	g_assert_cmpstr(lf_location_get_name(loc), ==, "Sentinel Docks");
	g_assert_cmpstr(lf_location_get_region_name(loc), ==, "Alik'r Desert");
	g_assert_cmpuint(lf_location_get_region_index(loc), ==, 0);
	g_assert_cmpuint(lf_location_get_location_index(loc), ==, 0);
	g_assert_cmpstr(lf_location_get_summary(loc)->name, ==, "Sentinel Docks");
	g_assert_cmpint(lf_location_get_summary(loc)->map_pixel_y, ==, 200);

	h = lf_location_get_exterior_header(loc);
	g_assert_cmpint(h->x, ==, 1000);
	g_assert_cmpint(h->y, ==, 2000);
	g_assert_cmpuint(h->is_exterior, ==, 0x8000);
	g_assert_cmpuint(h->unknown1, ==, 0x11111111);
	g_assert_cmpuint(h->unknown2, ==, 0x22222222);
	g_assert_cmpuint(h->location_id, ==, LOC0_ID);
	g_assert_cmpuint(h->is_interior, ==, 0);
	g_assert_cmpstr(h->location_name, ==, "Sentinel Docks");

	doors = lf_location_get_exterior_doors(loc, &n);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpuint(doors[1].building_data_index, ==, 1);
	g_assert_cmpuint(doors[1].mask, ==, 0x11);
	g_assert_cmpuint(doors[1].unknown1, ==, 7);
	g_assert_cmpuint(doors[1].unknown2, ==, 9);

	buildings = lf_location_get_buildings(loc, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpuint(buildings[0].name_seed, ==, 500);
	g_assert_cmpuint(buildings[0].service_time_limit, ==, 77);
	g_assert_cmpuint(buildings[0].faction_id, ==, 42);
	g_assert_cmpint(buildings[0].sector, ==, -3);
	g_assert_cmpuint(buildings[0].location_id, ==, 99);
	g_assert_cmpuint(buildings[0].building_type, ==, 0x0f);
	g_assert_cmpuint(buildings[0].quality, ==, 17);

	g_assert_cmpstr(lf_location_get_another_name(loc), ==, "Another Sentinel");
	g_assert_cmpint(lf_location_get_exterior_map_id(loc), ==, 200100);
	g_assert_cmpuint(lf_location_get_exterior_location_id(loc), ==, 0xABCD);
	g_assert_cmpuint(lf_location_get_width(loc), ==, 3);
	g_assert_cmpuint(lf_location_get_height(loc), ==, 1);
	g_assert_cmpuint(lf_location_get_letter1(loc), ==, 'B');
	g_assert_cmpuint(lf_location_get_port_town_and_unknown(loc), ==, 1);
	g_assert_true(lf_location_is_port_town(loc));

	/* ResolveRmbBlockName:
	 *  GENR, char 0x80: letter1 'A', (byte)(2 * 0x80) >> 6 = 0 -> 'A', "05"
	 *  TEMP, char 0x53: letter1 'B', 0xA6 >> 6 = 2 -> 'M', 'A' + 3, "7"
	 *  FILL, char 0xC0: 'A', 0x80 >> 6 = 2 -> 'M', "105" */
	names = lf_location_get_block_names(loc, &n);
	g_assert_cmpuint(n, ==, 3);
	g_assert_cmpstr(names[0], ==, "GENRAA05.RMB");
	g_assert_cmpstr(names[1], ==, "TEMPBMD7.RMB");
	g_assert_cmpstr(names[2], ==, "FILLAM105.RMB");
	g_assert_cmpstr(lf_location_get_block_name(loc, 1, 0), ==, "TEMPBMD7.RMB");
	g_assert_null(lf_location_get_block_name(loc, 3, 0));
	g_assert_null(lf_location_get_block_name(loc, 0, 1));
	g_assert_true(lf_location_get_block_raw(loc, 1, 0, &bi, &bn, &bc));
	g_assert_cmpuint(bi, ==, 13);
	g_assert_cmpuint(bn, ==, 7);
	g_assert_cmpuint(bc, ==, 0x53);
	g_assert_false(lf_location_get_block_raw(loc, 0, 1, NULL, NULL, NULL));
	g_assert_false(lf_location_has_custom_position(loc));

	/* no MAPDITEM entry for location id 1234 */
	g_assert_false(lf_location_has_dungeon(loc));
	g_assert_null(lf_location_get_dungeon_header(loc));
	lf_location_get_dungeon_blocks(loc, &n);
	g_assert_cmpuint(n, ==, 0);

	/* ReadClimatePoliticData samples the PAKs WITHOUT the +1 shift */
	g_assert_cmpint(lf_location_get_climate_index(loc), ==, LF_CLIMATE_DESERT);
	g_assert_cmpint(lf_location_get_politic_index(loc), ==, 130);
	lf_location_get_climate_settings(loc, &settings);
	g_assert_cmpint(settings.world_climate, ==, LF_CLIMATE_DESERT);
	g_assert_cmpint(settings.climate_type, ==, LF_CLIMATE_BASE_TYPE_DESERT);
	g_assert_cmpint(settings.ground_archive, ==, 2);
	g_assert_cmpint(settings.nature_archive, ==, 503);
	g_assert_cmpint(settings.sky_base, ==, 8);
	g_assert_cmpint(settings.people, ==, 2);
}

static void
test_location_dungeon(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfLocation) loc = NULL;
	g_autoptr(GError) error = NULL;
	const LfLocationRecordHeader *h;
	const LfDungeonBlock *blocks;
	guint n;

	maps = open_fixture();
	loc = lf_maps_file_get_location(maps, 0, 1, &error);
	g_assert_no_error(error);

	g_assert_cmpstr(lf_location_get_name(loc), ==, "Castle Test");
	g_assert_true(lf_location_has_custom_position(loc));
	g_assert_cmpstr(lf_location_get_block_name(loc, 0, 0), ==, "CUSTAA01.RMB");
	g_assert_false(lf_location_is_port_town(loc));
	g_assert_cmpint(lf_location_get_climate_index(loc), ==, LF_CLIMATE_MOUNTAIN);

	/* matched by ExteriorLocationId == exterior LocationId; the wild
	 * unmatched entry before it is never followed */
	g_assert_true(lf_location_has_dungeon(loc));
	h = lf_location_get_dungeon_header(loc);
	g_assert_nonnull(h);
	g_assert_cmpuint(h->location_id, ==, 50015);
	g_assert_cmpuint(h->is_interior, ==, 1);
	g_assert_cmpuint(h->exterior_location_id, ==, LOC1_ID);
	g_assert_cmpstr(h->location_name, ==, "Castle Test Dungeon");

	blocks = lf_location_get_dungeon_blocks(loc, &n);
	g_assert_cmpuint(n, ==, 14);
	g_assert_cmpint(blocks[0].x, ==, 0);
	g_assert_true(blocks[0].is_starting_block);
	g_assert_cmpuint(blocks[0].block_index, ==, 1);
	g_assert_cmpuint(blocks[0].block_number, ==, 5);
	g_assert_cmpstr(blocks[0].block_name, ==, "W0000005.RDB");
	g_assert_cmpint(blocks[1].x, ==, -1);
	g_assert_false(blocks[1].is_starting_block);
	g_assert_cmpstr(blocks[1].block_name, ==, "B0000012.RDB");
	g_assert_cmpint(blocks[2].z, ==, -1);
	g_assert_cmpstr(blocks[2].block_name, ==, "M0001023.RDB");
	g_assert_cmpstr(blocks[3].block_name, ==, "L0000003.RDB");
	g_assert_cmpint(blocks[12].z, ==, 5);
	/* Orsinium (dungeon location id 50015): block 13 moved to Z = -2 */
	g_assert_cmpint(blocks[13].z, ==, -2);

	/* bad indices */
	g_assert_null(lf_maps_file_get_location(maps, 0, 2, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_maps_file_get_location(maps, 1, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_maps_file_get_location(maps, 7, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_find_and_pixels(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfMapsFile) bare = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfClimateSettings settings;
	guint region;
	guint location;

	maps = open_fixture();

	/* first match over all regions in index order */
	g_assert_true(lf_maps_file_find_location(maps, NULL, "CASTLE test", &region, &location, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(region, ==, 0);
	g_assert_cmpuint(location, ==, 1);

	g_assert_true(lf_maps_file_find_location(maps, "glenpoint FOOTHILLS", "castle test",
	                                         &region, &location, &error));
	g_assert_cmpuint(region, ==, 2);
	g_assert_cmpuint(location, ==, 0);

	g_assert_false(lf_maps_file_find_location(maps, "Dragontail Mountains", "Castle Test",
	                                          NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_maps_file_find_location(maps, "Nowhere", "Castle Test", NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	/* Daggerfall (17) exists in the name table but not in this file */
	g_assert_false(lf_maps_file_find_location(maps, "Daggerfall", "Castle Test", NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* ContentReader.HasLocation: MapId & 0xfffff == pixel id */
	g_assert_true(lf_maps_file_find_location_at_map_pixel(maps, 100, 200, &region, &location, &error));
	g_assert_cmpuint(region, ==, 0);
	g_assert_cmpuint(location, ==, 0);
	g_assert_true(lf_maps_file_find_location_at_map_pixel(maps, 5, 5, &region, &location, &error));
	g_assert_cmpuint(region, ==, 2);
	g_assert_false(lf_maps_file_find_location_at_map_pixel(maps, 0, 0, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* GetClimateIndex / GetPoliticIndex add 1 to X */
	g_assert_cmpint(lf_maps_file_get_climate_index(maps, 100, 200), ==, LF_CLIMATE_MOUNTAIN);
	g_assert_cmpint(lf_maps_file_get_climate_index(maps, 99, 200), ==, LF_CLIMATE_DESERT);
	g_assert_cmpint(lf_maps_file_get_climate_index(maps, -1, 0), ==, LF_CLIMATE_OCEAN);
	g_assert_cmpint(lf_maps_file_get_climate_index(maps, 999, 499), ==, LF_CLIMATE_WOODLANDS);
	g_assert_cmpint(lf_maps_file_get_climate_index(maps, 1000, 0), ==, -1);
	g_assert_cmpint(lf_maps_file_get_politic_index(maps, 100, 200), ==, 128);
	g_assert_cmpint(lf_maps_file_get_region_for_map_pixel(maps, 100, 200), ==, 0);
	g_assert_cmpint(lf_maps_file_get_region_for_map_pixel(maps, 99, 200), ==, 2);
	g_assert_cmpint(lf_maps_file_get_region_for_map_pixel(maps, 50, 50), ==, -1);   /* water */
	g_assert_cmpint(lf_maps_file_get_region_for_map_pixel(maps, 2, 7), ==, -1);     /* 61 >= 3 */
	g_assert_cmpint(lf_maps_file_get_region_for_map_pixel(maps, 0, 600), ==, -1);

	/* without PAKs every lookup is -1 */
	bytes = build_maps(CORRUPT_NONE);
	bare = lf_maps_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_null(lf_maps_file_get_climate_pak(bare));
	g_assert_null(lf_maps_file_get_politic_pak(bare));
	g_assert_cmpint(lf_maps_file_get_climate_index(bare, 1, 1), ==, -1);
	g_assert_cmpint(lf_maps_file_get_region_for_map_pixel(bare, 1, 1), ==, -1);
	{
		g_autoptr(LfLocation) loc = NULL;

		loc = lf_maps_file_get_location(bare, 0, 0, &error);
		g_assert_no_error(error);
		g_assert_cmpint(lf_location_get_climate_index(loc), ==, -1);
		/* unknown climates fall back to temperate woodland */
		lf_location_get_climate_settings(loc, &settings);
		g_assert_cmpint(settings.world_climate, ==, -1);
		g_assert_cmpint(settings.climate_type, ==, LF_CLIMATE_BASE_TYPE_TEMPERATE);
		g_assert_cmpint(settings.ground_archive, ==, 302);
	}

	/* GetWorldClimateSettings spot checks */
	lf_maps_file_get_world_climate_settings(LF_CLIMATE_OCEAN, &settings);
	g_assert_cmpint(settings.climate_type, ==, LF_CLIMATE_BASE_TYPE_SWAMP);
	g_assert_cmpint(settings.ground_archive, ==, 402);
	g_assert_cmpint(settings.nature_archive, ==, 504);
	g_assert_cmpint(settings.sky_base, ==, 24);
	g_assert_cmpint(settings.people, ==, 3);
	lf_maps_file_get_world_climate_settings(LF_CLIMATE_MOUNTAIN, &settings);
	g_assert_cmpint(settings.climate_type, ==, LF_CLIMATE_BASE_TYPE_MOUNTAIN);
	g_assert_cmpint(settings.nature_archive, ==, 510);
	g_assert_cmpint(settings.people, ==, 0);
	lf_maps_file_get_world_climate_settings(LF_CLIMATE_MOUNTAIN_WOODS, &settings);
	g_assert_cmpint(settings.climate_type, ==, LF_CLIMATE_BASE_TYPE_TEMPERATE);
	g_assert_cmpint(settings.ground_archive, ==, 102);
	g_assert_cmpint(settings.nature_archive, ==, 506);
	lf_maps_file_get_world_climate_settings(LF_CLIMATE_HAUNTED_WOODLANDS, &settings);
	g_assert_cmpint(settings.nature_archive, ==, 508);
	lf_maps_file_get_world_climate_settings(LF_CLIMATE_SUBTROPICAL, &settings);
	g_assert_cmpint(settings.climate_type, ==, LF_CLIMATE_BASE_TYPE_DESERT);
	g_assert_cmpint(settings.nature_archive, ==, 501);
	lf_maps_file_get_world_climate_settings(LF_CLIMATE_RAINFOREST, &settings);
	g_assert_cmpint(settings.nature_archive, ==, 500);
	g_assert_cmpint(settings.people, ==, 2);
	lf_maps_file_get_world_climate_settings(LF_CLIMATE_SWAMP, &settings);
	g_assert_cmpint(settings.nature_archive, ==, 502);
}

static void
test_from_file(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) climate = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfMapsFile) broken = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *climate_path = NULL;

	dir = g_dir_make_tmp("lf-maps-XXXXXX", &error);
	g_assert_no_error(error);
	maps_path = g_build_filename(dir, "MAPS.BSA", NULL);
	climate_path = g_build_filename(dir, "climate.pak", NULL);

	bytes = build_maps(CORRUPT_NONE);
	climate = build_pak(LF_CLIMATE_WOODLANDS, climate_points, G_N_ELEMENTS(climate_points));
	g_assert_true(g_file_set_contents(maps_path, g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), &error));
	g_assert_true(g_file_set_contents(climate_path, g_bytes_get_data(climate, NULL),
	                                  (gssize)g_bytes_get_size(climate), &error));

	/* CLIMATE.PAK found case-insensitively, POLITIC.PAK absent */
	maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(lf_maps_file_get_climate_pak(maps));
	g_assert_null(lf_maps_file_get_politic_pak(maps));
	g_assert_cmpint(lf_maps_file_get_climate_index(maps, 100, 200), ==, LF_CLIMATE_MOUNTAIN);
	g_assert_cmpint(lf_maps_file_get_politic_index(maps, 100, 200), ==, -1);

	/* a present but malformed PAK is an error */
	g_assert_true(g_file_set_contents(climate_path, "junk", 4, &error));
	broken = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_null(broken);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	g_assert_null(lf_maps_file_new_from_file("/nonexistent/MAPS.BSA", &error));
	g_assert_nonnull(error);

	g_unlink(climate_path);
	g_unlink(maps_path);
	g_rmdir(dir);
}

/*
 * expect_location:
 * Asserts get_location(@region, @location) either succeeds or fails
 * with @code.
 */
static void
expect_location(
	LfMapsFile *maps,
	guint       region,
	guint       location,
	gboolean    ok,
	gint        code
){
	g_autoptr(LfLocation) loc = NULL;
	g_autoptr(GError) error = NULL;

	loc = lf_maps_file_get_location(maps, region, location, &error);
	if (ok) {
		g_assert_no_error(error);
		g_assert_nonnull(loc);
	} else {
		g_assert_null(loc);
		g_assert_error(error, LF_ERROR, code);
	}
}

/*
 * test_truncation:
 * Every prefix of each of region 0's four records, rebuilt into a
 * valid BSA, must fail cleanly (or legitimately succeed for the parts
 * that do not need the cut bytes).
 */
static void
test_truncation(void)
{
	g_autoptr(GBytes) pitem = NULL;
	g_autoptr(GBytes) ditem = NULL;
	g_autoptr(GBytes) table = NULL;
	g_autoptr(GBytes) names = NULL;
	g_autoptr(GBytes) whole = NULL;
	gsize loc0_end;
	gsize size;
	gsize cut;

	region0(CORRUPT_NONE, &pitem, &ditem, &table, &names, &loc0_end);

	/* the archive itself: a prefix loses the trailing directory, so the
	 * BSA layer rejects it; if a garbage directory ever happened to
	 * validate, decoding must still fail cleanly rather than crash */
	whole = build_maps_with(pitem, ditem, table, names);
	size = g_bytes_get_size(whole);
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfMapsFile) m = NULL;
		g_autoptr(GError) error = NULL;
		guint r;

		part = g_bytes_new_from_bytes(whole, 0, cut);
		m = lf_maps_file_new_from_bytes(part, &error);
		if (m == NULL) {
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			continue;
		}
		for (r = 0; r < lf_maps_file_get_region_count(m); r++) {
			g_autoptr(LfLocation) loc = NULL;

			loc = lf_maps_file_get_location(m, r, 0, NULL);
		}
	}

	/* MAPNAMES and MAPTABLE: empty -> no locations, short -> error */
	size = g_bytes_get_size(names);
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfMapsFile) m = NULL;
		g_autoptr(LfRegion) r = NULL;
		g_autoptr(GError) error = NULL;

		part = g_bytes_new_from_bytes(names, 0, cut);
		bytes = build_maps_with(pitem, ditem, table, part);
		m = lf_maps_file_new_from_bytes(bytes, NULL);
		r = lf_maps_file_get_region(m, 0, &error);
		if (cut == 0) {
			g_assert_no_error(error);
			g_assert_cmpuint(lf_region_get_location_count(r), ==, 0);
		} else {
			g_assert_null(r);
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		}
	}
	size = g_bytes_get_size(table);
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfMapsFile) m = NULL;
		g_autoptr(LfRegion) r = NULL;
		g_autoptr(GError) error = NULL;

		part = g_bytes_new_from_bytes(table, 0, cut);
		bytes = build_maps_with(pitem, ditem, part, names);
		m = lf_maps_file_new_from_bytes(bytes, NULL);
		r = lf_maps_file_get_region(m, 0, &error);
		if (cut == 0) {
			g_assert_no_error(error);
			g_assert_cmpuint(lf_region_get_location_count(r), ==, 0);
		} else {
			g_assert_null(r);
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		}
	}

	/* MAPPITEM: location 1's record is last, location 0's ends at
	 * loc0_end */
	size = g_bytes_get_size(pitem);
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfMapsFile) m = NULL;

		part = g_bytes_new_from_bytes(pitem, 0, cut);
		bytes = build_maps_with(part, ditem, table, names);
		m = lf_maps_file_new_from_bytes(bytes, NULL);
		if (cut == 0) {
			expect_location(m, 0, 0, FALSE, LF_ERROR_NOT_FOUND);
			continue;
		}
		expect_location(m, 0, 0, cut >= loc0_end, LF_ERROR_INVALID_DATA);
		expect_location(m, 0, 1, FALSE, LF_ERROR_INVALID_DATA);
	}

	/* MAPDITEM: location 1 needs the whole record; location 0 only
	 * needs the 20-byte offset table to know it has no dungeon */
	size = g_bytes_get_size(ditem);
	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfMapsFile) m = NULL;

		part = g_bytes_new_from_bytes(ditem, 0, cut);
		bytes = build_maps_with(pitem, part, table, names);
		m = lf_maps_file_new_from_bytes(bytes, NULL);
		if (cut == 0) {
			expect_location(m, 0, 1, FALSE, LF_ERROR_NOT_FOUND);
			continue;
		}
		expect_location(m, 0, 0, cut >= 4 + 2 * 8, LF_ERROR_INVALID_DATA);
		expect_location(m, 0, 1, FALSE, LF_ERROR_INVALID_DATA);
	}
}

static void
test_corrupt(void)
{
	static const struct {
		Corrupt  corrupt;
		guint    location;     /* G_MAXUINT: the region itself fails */
	} cases[] = {
		{ CORRUPT_NAME_COUNT, G_MAXUINT },
		{ CORRUPT_TABLE_SHORT, G_MAXUINT },
		{ CORRUPT_PITEM_OFFSET, 1 },
		{ CORRUPT_DOOR_COUNT, 0 },
		{ CORRUPT_BUILDING_COUNT, 0 },
		{ CORRUPT_GRID_SIZE, 0 },
		{ CORRUPT_BLOCK_INDEX, 0 },
		{ CORRUPT_DUNGEON_COUNT, 1 },
		{ CORRUPT_DUNGEON_OFFSET, 1 },
		{ CORRUPT_DUNGEON_BLOCKS, 1 },
		{ CORRUPT_RDB_LETTER, 1 }
	};
	guint i;
	g_autoptr(GBytes) record = NULL;
	g_autoptr(GBytes) numbered = NULL;
	g_autoptr(GError) error = NULL;
	guint32 id;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfMapsFile) m = NULL;
		g_autoptr(GError) local = NULL;

		bytes = build_maps(cases[i].corrupt);
		m = lf_maps_file_new_from_bytes(bytes, &local);
		g_assert_no_error(local);

		if (cases[i].location == G_MAXUINT) {
			g_autoptr(LfRegion) r = NULL;
			guint found;

			r = lf_maps_file_get_region(m, 0, &local);
			g_assert_null(r);
			g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&local);
			/* the search propagates the decode error */
			g_assert_false(lf_maps_file_find_location(m, NULL, "castle test", NULL, &found, &local));
			g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
			/* other regions are unaffected */
			expect_location(m, 2, 0, TRUE, 0);
		} else {
			expect_location(m, 0, cases[i].location, FALSE, LF_ERROR_INVALID_DATA);
			/* the other location of the region still decodes, except
			 * when the shared MAPDITEM table itself is broken */
			if (cases[i].corrupt != CORRUPT_DUNGEON_COUNT)
				expect_location(m, 0, 1 - cases[i].location, TRUE, 0);
		}
	}

	/* MAPS.BSA must be a name directory */
	record = g_bytes_new("abcd", 4);
	id = 1;
	numbered = lf_tw_bsa_numbers(1, &id, &record);
	g_assert_null(lf_maps_file_new_from_bytes(numbered, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* ------------------------------------------------------------------ */
/* WOODS.WLD                                                            */

#define WW (4)
#define WH (3)

/*
 * build_woods:
 * A 4 x 3 world: header, 12 pixel offsets, 12 47-byte records, then
 * the height map (value 10 * y + x).  Pixel i's record has unknown1 i,
 * file index 100 + i, climate 200 + i, noise i and elevation samples
 * i * 16 + k.
 */
static GBytes *
build_woods(
	guint32 width,
	guint32 height,
	guint32 bad_pixel_offset,
	guint32 height_map_offset_override
){
	GByteArray *b;
	gsize records;
	gsize height_map;
	guint i;
	guint k;

	b = g_byte_array_new();
	lf_tw_u32(b, WW * WH * 4);       /* offset size */
	lf_tw_u32(b, width);
	lf_tw_u32(b, height);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);                 /* data section 1 */
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);                 /* height map offset, patched */
	lf_tw_zeros(b, 28 * 4);
	g_assert_cmpuint(b->len, ==, 144);

	records = 144 + WW * WH * 4;
	for (i = 0; i < WW * WH; i++)
		lf_tw_u32(b, (guint32)(records + i * 47));
	if (bad_pixel_offset != 0)
		lf_tw_patch_u32(b, 144 + 5 * 4, bad_pixel_offset);

	for (i = 0; i < WW * WH; i++) {
		lf_tw_u16(b, (guint16)i);
		lf_tw_u32(b, 0);
		lf_tw_u16(b, (guint16)(100 + i));
		lf_tw_u8(b, (guint8)(200 + i));
		lf_tw_u8(b, (guint8)i);
		lf_tw_zeros(b, 12);
		for (k = 0; k < 25; k++)
			lf_tw_u8(b, (guint8)(i * 16 + k));
	}

	height_map = b->len;
	for (i = 0; i < WW * WH; i++)
		lf_tw_u8(b, (guint8)(10 * (i / WW) + (i % WW)));
	lf_tw_patch_u32(b, 28, height_map_offset_override != 0 ?
	                height_map_offset_override : (guint32)height_map);
	return g_byte_array_free_to_bytes(b);
}

static void
test_woods(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree guint8 *range = NULL;
	g_autofree guint8 *large = NULL;
	LfWoodsPixelData pd;
	guint8 samples[25];
	const guint8 *map;
	gsize n;
	guint k;

	bytes = build_woods(WW, WH, 0, 0);
	woods = lf_woods_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_woods_file_get_width(woods), ==, 4);
	g_assert_cmpuint(lf_woods_file_get_height(woods), ==, 3);

	/* GetHeightMapValue clamps both axes */
	g_assert_cmpuint(lf_woods_file_get_height_value(woods, 1, 2), ==, 21);
	g_assert_cmpuint(lf_woods_file_get_height_value(woods, -5, 99), ==, 20);
	g_assert_cmpuint(lf_woods_file_get_height_value(woods, 99, -1), ==, 3);

	map = lf_woods_file_get_height_map(woods, &n);
	g_assert_cmpuint(n, ==, 12);
	g_assert_cmpuint(map[4 * 2 + 3], ==, 23);

	g_assert_true(lf_woods_file_set_height_value(woods, 3, 2, 77));
	g_assert_false(lf_woods_file_set_height_value(woods, 4, 0, 1));
	g_assert_false(lf_woods_file_set_height_value(woods, 0, -1, 1));
	g_assert_cmpuint(lf_woods_file_get_height_value(woods, 3, 2), ==, 77);

	/* GetHeightMapValuesRange1Dim: index x + y * dim, clamped */
	range = lf_woods_file_get_height_map_range(woods, 2, 1, 3, &n);
	g_assert_cmpuint(n, ==, 9);
	g_assert_cmpuint(range[0], ==, 12);
	g_assert_cmpuint(range[1], ==, 13);
	g_assert_cmpuint(range[2], ==, 13);          /* x 4 clamps to 3 */
	g_assert_cmpuint(range[3], ==, 22);
	g_assert_cmpuint(range[8], ==, 77);          /* (3, 2) after the write */

	/* the 47-byte pixel record */
	lf_woods_file_get_pixel_data(woods, 2, 1, &pd);
	g_assert_cmpuint(pd.unknown1, ==, 6);
	g_assert_cmpuint(pd.null_value1, ==, 0);
	g_assert_cmpuint(pd.file_index, ==, 106);
	g_assert_cmpuint(pd.climate, ==, 206);
	g_assert_cmpuint(pd.climate_noise, ==, 6);
	g_assert_cmpuint(pd.null_value2[2], ==, 0);
	g_assert_cmpuint(pd.elevation_noise[0], ==, 96);
	g_assert_cmpuint(pd.elevation_noise[24], ==, 120);

	/* GetLargeMapData: 25 bytes at offset + 22, clamped */
	lf_woods_file_get_large_map_data(woods, 2, 1, samples);
	for (k = 0; k < 25; k++)
		g_assert_cmpuint(samples[k], ==, 96 + k);
	lf_woods_file_get_large_map_data(woods, 50, 50, samples);
	g_assert_cmpuint(samples[0], ==, 11 * 16);

	/* GetLargeHeightMapValuesRange(1, 2, 2): pixels (1,2) (2,2) then
	 * (1,1) (2,1); out[X, Y] = src[ix + 1, 4 - (iy + 1)] */
	large = lf_woods_file_get_large_height_map_range(woods, 1, 2, 2, &n);
	g_assert_cmpuint(n, ==, 36);
	g_assert_cmpuint(large[0], ==, 9 * 16 + 16);           /* i 9, src[3 * 5 + 1] */
	g_assert_cmpuint(large[5], ==, 10 * 16 + 18);          /* i 10, src[3 * 5 + 3] */
	g_assert_cmpuint(large[2 * 6 + 0], ==, 9 * 16 + 6);    /* i 9, src[1 * 5 + 1] */
	g_assert_cmpuint(large[3 * 6 + 0], ==, 5 * 16 + 16);   /* i 5 */
	g_assert_cmpuint(large[35], ==, 6 * 16 + 8);           /* i 6, src[1 * 5 + 3] */
}

static void
test_woods_malformed(void)
{
	g_autoptr(GBytes) good = NULL;
	gsize size;
	gsize cut;
	guint i;
	struct {
		guint32 width;
		guint32 height;
		guint32 bad_pixel;
		guint32 height_map;
	} cases[] = {
		{ 0, WH, 0, 0 },                   /* zero width */
		{ WW, 0, 0, 0 },                   /* zero height */
		{ 0x7fffffffu, WH, 0, 0 },         /* offset table cannot fit */
		{ 0x80000000u, 2, 0, 0 },          /* product overflows 32 bits */
		{ WW, WH, 0xfffffff0u, 0 },        /* pixel record past the end */
		{ WW, WH, 760, 0 },                /* record straddles the end */
		{ WW, WH, 0, 0xffffffffu }         /* height map past the end */
	};

	good = build_woods(WW, WH, 0, 0);
	size = g_bytes_get_size(good);
	g_assert_cmpuint(size, ==, 144 + 48 + 12 * 47 + 12);

	for (cut = 0; cut < size; cut++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfWoodsFile) w = NULL;
		g_autoptr(GError) error = NULL;

		part = g_bytes_new_from_bytes(good, 0, cut);
		w = lf_woods_file_new_from_bytes(part, &error);
		g_assert_null(w);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfWoodsFile) w = NULL;
		g_autoptr(GError) error = NULL;

		bytes = build_woods(cases[i].width, cases[i].height, cases[i].bad_pixel,
		                    cases[i].height_map);
		w = lf_woods_file_new_from_bytes(bytes, &error);
		g_assert_null(w);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/formats/maps/coords", test_coords);
	g_test_add_func("/formats/maps/pak", test_pak);
	g_test_add_func("/formats/maps/regions", test_regions);
	g_test_add_func("/formats/maps/location-exterior", test_location_exterior);
	g_test_add_func("/formats/maps/location-dungeon", test_location_dungeon);
	g_test_add_func("/formats/maps/find-and-pixels", test_find_and_pixels);
	g_test_add_func("/formats/maps/from-file", test_from_file);
	g_test_add_func("/formats/maps/truncation", test_truncation);
	g_test_add_func("/formats/maps/corrupt", test_corrupt);
	g_test_add_func("/formats/woods/read", test_woods);
	g_test_add_func("/formats/woods/malformed", test_woods_malformed);

	return g_test_run();
}

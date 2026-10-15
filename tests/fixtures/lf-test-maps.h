/*
 * lf-test-maps.h - synthetic MAPS.BSA and CLIMATE/POLITIC.PAK files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The MAPS.BSA fixture holds three regions:
 *
 *   region 0  "Sentinel Docks": 3 x 1 port town at map pixel (100, 200),
 *             blocks GENRAA05.RMB, TEMPBMD7.RMB, FILLAM105.RMB, 2 doors,
 *             1 building, no dungeon.
 *             "Castle Test": 1 x 1 at map pixel (101, 200), block
 *             CUSTAA01.RMB, and a 14-block dungeon (W0000005.RDB is the
 *             starting block at (0, 0), then B0000012.RDB, M0001023.RDB
 *             and L00000nn.RDB for nn = 3..13).
 *   region 1  no locations (empty MAPNAMES).
 *   region 2  "castle TEST": 1 x 1 at map pixel (5, 5), no dungeon.
 *
 * Every LF_TM_CORRUPT_* value damages exactly one field of region 0.
 */

#ifndef LF_TEST_MAPS_H
#define LF_TEST_MAPS_H

#include <librefall.h>

G_BEGIN_DECLS

typedef enum {
	LF_TM_CORRUPT_NONE,
	LF_TM_CORRUPT_NAME_COUNT,       /* MAPNAMES count far past the record */
	LF_TM_CORRUPT_TABLE_SHORT,      /* MAPTABLE one entry short */
	LF_TM_CORRUPT_PITEM_OFFSET,     /* location 1 record offset past the end */
	LF_TM_CORRUPT_DOOR_COUNT,       /* location 0 door count huge */
	LF_TM_CORRUPT_BUILDING_COUNT,   /* location 0 building count 0xffff */
	LF_TM_CORRUPT_GRID_SIZE,        /* location 0 is 9 x 8 blocks */
	LF_TM_CORRUPT_BLOCK_INDEX,      /* location 0 block 0 index 45 */
	LF_TM_CORRUPT_DUNGEON_COUNT,    /* MAPDITEM count huge */
	LF_TM_CORRUPT_DUNGEON_OFFSET,   /* matched dungeon offset past the end */
	LF_TM_CORRUPT_DUNGEON_BLOCKS,   /* dungeon block count 0xffff */
	LF_TM_CORRUPT_RDB_LETTER        /* dungeon block letter index 6 */
} LfTmCorrupt;

/* location ids linking exteriors and dungeons */
#define LF_TM_LOC0_ID   (1234)
#define LF_TM_LOC1_ID   (4321)

/* location 0 sits in map pixel (100, 200), location 1 in (101, 200) */
#define LF_TM_LOC0_LONGITUDE (100 * 128 + 64)
#define LF_TM_LOC0_LATITUDE  ((499 - 200) * 128 + 100)
#define LF_TM_LOC1_LONGITUDE (101 * 128)
#define LF_TM_LOC1_LATITUDE  ((499 - 200) * 128)

/* a point of a PAK grid with a value different from the base */
typedef struct {
	gint   x;
	gint   y;
	guint8 value;
} LfTmPakPoint;

#define LF_TM_N_CLIMATE_POINTS (3)
#define LF_TM_N_POLITIC_POINTS (3)

/* climate points: desert at (100, 200), mountain at (101, 200), ocean at (0, 0) */
extern const LfTmPakPoint lf_tm_climate_points[LF_TM_N_CLIMATE_POINTS];

/* politic points: 130 at (100, 200), 128 at (101, 200), region 61 at (3, 7) */
extern const LfTmPakPoint lf_tm_politic_points[LF_TM_N_POLITIC_POINTS];

/*
 * lf_tm_region0:
 * The four records of region 0 with @corrupt applied.  @loc0_end
 * receives the end offset of location 0's MAPPITEM record.
 */
void
lf_tm_region0(
	LfTmCorrupt   corrupt,
	GBytes      **pitem_out,
	GBytes      **ditem_out,
	GBytes      **table_out,
	GBytes      **names_out,
	gsize        *loc0_end
);

/*
 * lf_tm_build_maps_with:
 * MAPS.BSA with region 0 built from the given records, region 1 empty
 * and region 2 as described above.
 */
GBytes *
lf_tm_build_maps_with(
	GBytes *r0_pitem,
	GBytes *r0_ditem,
	GBytes *r0_table,
	GBytes *r0_names
);

/* the whole MAPS.BSA with @corrupt applied to region 0 */
GBytes *
lf_tm_build_maps(LfTmCorrupt corrupt);

/*
 * lf_tm_build_pak:
 * A 1001 x 500 PAK file filled with @base, @points overriding single
 * cells, each row run-length encoded.
 */
GBytes *
lf_tm_build_pak(
	guint8              base,
	const LfTmPakPoint *points,
	guint               n_points
);

/*
 * lf_tm_open_fixture:
 * The uncorrupted MAPS.BSA with the climate PAK (woodlands base +
 * lf_tm_climate_points) and politic PAK (base 64 +
 * lf_tm_politic_points) attached.  Asserts on failure.
 */
LfMapsFile *
lf_tm_open_fixture(void);

G_END_DECLS

#endif /* LF_TEST_MAPS_H */

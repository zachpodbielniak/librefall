/*
 * lf-test-blocks.h - minimal synthetic RMB and RDB blocks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef LF_TEST_BLOCKS_H
#define LF_TEST_BLOCKS_H

#include <glib.h>

G_BEGIN_DECLS

/*
 * lf_tb_rmb:
 * One building placed at (building_x, building_z) rotated by
 * @building_rotation (raw units) whose exterior holds model @model_id at
 * the building origin; one block flat (TEXTURE.210 record 1, a light) at
 * (100, 0, 200); ground tiles all record 2 except tile (3, 2) = record 5
 * rotated and flipped; one nature scenery cell at (0, 0) = record 1.
 */
GBytes *
lf_tb_rmb(
	guint32 model_id,
	gint32  building_x,
	gint32  building_z,
	gint32  building_rotation
);

/*
 * lf_tb_rmb_with_markers:
 * As lf_tb_rmb(@model_id, 0, 0, 0) plus two block-level editor flats:
 * a start marker (TEXTURE.199 record 10) at (300, 0, 400) and an enter
 * marker (record 8) at (500, 0, 600).
 */
GBytes *
lf_tb_rmb_with_markers(guint32 model_id);

/*
 * lf_tb_rdb:
 * One root: model reference 0 = @model_id placed at (0, 0, 0) rotated
 * @y_rotation; a start marker flat (TEXTURE.199 record 10) at
 * (256, -64, 512); a light flat (TEXTURE.210 record 1) at (0, -128, 0);
 * a light object at (16, 0, 16).
 */
GBytes *
lf_tb_rdb(
	guint32 model_id,
	gint32  y_rotation
);

/*
 * lf_tb_rmb_interior:
 * Two buildings, both with model 1000 as their exterior.  Building 0 has
 * an empty interior.  Building 1 (building type 15, a tavern) has an
 * interior holding, in file order:
 *   models  1000 type 0 at (100, -40, 200);
 *           2000 (door face) type 0 at (0, 0, 0) rotated 512 (-90 deg);
 *           3000 type 3 (prop) at (300, -40, 400);
 *           31000 type 0 at (0, 0, 0) (absent from the synthetic
 *           ARCH3D; DFU filters it in ARMRGL01.RMB building 1)
 *   flats   199.8 enter at (64, -32, 128), or 199.4 rest there when
 *           @enter_marker is FALSE; 199.4 rest at (500, 0, 500);
 *           199.19 treasure at (10, 0, 10); 199.21 ladder bottom at
 *           (20, 0, 20); 199.22 ladder top at (20, -100, 20); 210.3
 *           light at (256, -128, 256); 205.0 furniture at (32, 0, 64)
 *   section 3  (16, -8, 24)
 *   people  182.2 at (400, 0, 300)
 *   doors   at (128, 0, 256), y rotation 256 (-45 deg), model index 6
 *           (model 9001)
 */
GBytes *
lf_tb_rmb_interior(gboolean enter_marker);

/*
 * lf_tb_rmb_interior_exterior:
 * lf_tb_rmb_interior() with building 1's exterior model @exterior_model
 * (2000, the door face, makes the tavern enterable from the street; the
 * pack-gaps unit's World of Daggerfall farms).
 */
GBytes *
lf_tb_rmb_interior_exterior(
	gboolean enter_marker,
	guint32  exterior_model
);

/*
 * LfTbRdbObject:
 * Indices of the objects lf_tb_rdb_actions() writes, in list order (one
 * root, offsets in object order).
 */
typedef enum {
	LF_TB_RDB_FLOOR,          /* model 1000, static, at the origin */
	LF_TB_RDB_DOOR,           /* "DOR" 9001 at (100, 0, 0), y rot 512, lock nibble 3 */
	LF_TB_RDB_MOVER,          /* 1000, translation axis 1 (classic -X), magnitude 64,
	                           * duration 40, sound 5, trigger 2, next = SPINNER */
	LF_TB_RDB_SPINNER,        /* 1000 at (0, -64, 300), y rot 512, rotation axis 6
	                           * (+Z), magnitude 512, duration 20, next = TARGET */
	LF_TB_RDB_TARGET,         /* editor flat 199.11 at (50, -20, 60), only a target */
	LF_TB_RDB_TEXT_FLAT,      /* flat 210.1 at (10, -30, 10), action 0x0B, flags 2 */
	LF_TB_RDB_EXIT,           /* 70300 (door face TEXTURE.095) at (0, 0, 200) */
	LF_TB_RDB_TAPESTRY,       /* 42500 at (400, 0, 0) */
	LF_TB_RDB_LADDER,         /* 41409 at (600, 0, 0) */
	LF_TB_RDB_LOCKED_ACTION,  /* "DOR" 9001 at (800, 0, 0) with action 0x12 (open
	                           * door), no target */
	LF_TB_RDB_N_OBJECTS
} LfTbRdbObject;

/*
 * lf_tb_rdb_actions:
 * One root holding the LfTbRdbObject list.  Model references: 0 = 1000,
 * 1 = 9001 "DOR", 2 = 1000 (for actions), 3 = 70300, 4 = 42500,
 * 5 = 41409.  Object i sits at block offset lf_tb_rdb_actions_offset(i).
 */
GBytes *
lf_tb_rdb_actions(void);

/* block offset of object @index of lf_tb_rdb_actions() */
gint32
lf_tb_rdb_actions_offset(guint index);

/*
 * LfTbRdbSpawn:
 * Objects of lf_tb_rdb_spawns() (M3 contract), in list order (one root,
 * object i at block offset lf_tb_rdb_spawns_offset(i)).
 */
typedef enum {
	LF_TB_SPAWN_FLOOR,           /* model 1000 at the origin */
	LF_TB_SPAWN_START,           /* editor flat 199.10 at (0, -64, 0) */
	LF_TB_SPAWN_FIXED_ENEMY,     /* 199.16 at (100, 0, 100); magnitude 1 (imp),
	                              * sound index 0x83 (high byte garbage), flags 0 */
	LF_TB_SPAWN_RANDOM_ENEMY,    /* 199.15 at (200, 0, 100) */
	LF_TB_SPAWN_RANDOM_TREASURE, /* 199.19 at (300, 0, 100) */
	LF_TB_SPAWN_FIXED_TREASURE,  /* 216.2 at (400, 0, 100) */
	LF_TB_SPAWN_N_OBJECTS
} LfTbRdbSpawn;

/*
 * lf_tb_rdb_spawns:
 * One root holding the LfTbRdbSpawn list; model reference 0 = 1000.
 */
GBytes *
lf_tb_rdb_spawns(void);

/* block offset of object @index of lf_tb_rdb_spawns() */
gint32
lf_tb_rdb_spawns_offset(guint index);

G_END_DECLS

#endif /* LF_TEST_BLOCKS_H */

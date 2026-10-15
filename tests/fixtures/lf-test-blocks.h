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

G_END_DECLS

#endif /* LF_TEST_BLOCKS_H */

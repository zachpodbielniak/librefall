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

G_END_DECLS

#endif /* LF_TEST_BLOCKS_H */

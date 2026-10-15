/*
 * lf-test-interact.h - a synthetic RDB room of action objects and doors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U2.5 (interaction) fixture.  The objects are what the RDB builder
 * (U2.2) makes of a dungeon block: scene objects with load ids from
 * lf_scene_object_make_load_id(LF_TI_BLOCK, 0, offset), action records
 * resolved to engine space and load ids, door records and static doors.
 * Built by hand so the interaction tests do not depend on the builder.
 *
 * Layout (engine units, player eye at (0, 1.7, 0) unless a test says
 * otherwise):
 *
 *   LEVER         action at (0, 1.7, 2): activate (0x1E), trigger
 *                 direct, next PLATFORM; box 0.4 x 0.4 x 0.1
 *   PLATFORM      action at (10, 0, 0): translation +Y, magnitude 64
 *                 (1.6 units), 1 s, trigger none, next BRIDGE
 *   BRIDGE        action at (20, 0, 0): rotation about +Y, magnitude 512
 *                 (90 degrees), 0.5 s, trigger none, next VAULT_DOOR
 *   VAULT_DOOR    door at (30, 0, 0), lock 5, hinge (29.5, 0, 0),
 *                 action open-door, trigger none (the chain's end)
 *   DOOR          door at (0, 0, -3), unlocked, hinge (-0.5, 0, -3),
 *                 box (-0.5, 0, -0.05) .. (0.5, 2, 0.05)
 *   LOCKED_DOOR   door at (3, 0, 0), lock 7, hinge (3, 0, -0.5), box
 *                 (-0.05, 0, -0.5) .. (0.05, 2, 0.5)
 *   EXIT_DOOR     static door at (-3, 0, 0), no building key, box
 *                 (-0.1, 0, -0.5) .. (0.1, 2, 0.5)
 *   SHOP_DOOR     static door at (0, 0, 40), building key 1, 2, 3, 0,
 *                 box (-0.5, 0, -0.1) .. (0.5, 2, 0.1)
 *   TELEPORTER    action at (50, 0, 0): teleport, trigger direct, next
 *                 TELEPORT_TARGET
 *   TELEPORT_TARGET  action object without a record at (60, 2, 5),
 *                 turned to face +X (yaw 90)
 *   RIDDLE        action at (70, 0, 0): show-text-with-input, trigger
 *                 direct, next PLATFORM (the chain waits for an answer)
 *
 * Ladder markers (LfScene markers): bottom (0, 0, 10), top (0, 3, 10).
 */

#ifndef LF_TEST_INTERACT_H
#define LF_TEST_INTERACT_H

#include <librefall.h>

G_BEGIN_DECLS

#define LF_TI_BLOCK "LFTEST01.RDB"

typedef enum {
	LF_TI_LEVER,
	LF_TI_PLATFORM,
	LF_TI_BRIDGE,
	LF_TI_VAULT_DOOR,
	LF_TI_DOOR,
	LF_TI_LOCKED_DOOR,
	LF_TI_EXIT_DOOR,
	LF_TI_SHOP_DOOR,
	LF_TI_TELEPORTER,
	LF_TI_TELEPORT_TARGET,
	LF_TI_RIDDLE,
	LF_TI_COUNT
} LfTiObject;

/* the load id of @which (offset 100 * (which + 1) in record 0) */
guint64
lf_ti_load_id(LfTiObject which);

/*
 * lf_ti_fill_scene:
 * Adds every LF_TI_* object and the two ladder markers to @scene.
 */
void
lf_ti_fill_scene(LfScene *scene);

/* the object @which of a filled scene (borrowed) */
LfSceneObject *
lf_ti_object(
	LfScene    *scene,
	LfTiObject  which
);

G_END_DECLS

#endif /* LF_TEST_INTERACT_H */

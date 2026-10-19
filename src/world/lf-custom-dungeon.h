/*
 * lf-custom-dungeon.h - a dungeon laid out from RDB blocks by the game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.4 (docs/world/custom-dungeons.org).  An #LfCustomDungeon
 * describes a dungeon that is not a location's own: a grid of existing
 * Daggerfall RDB blocks (one of them the starting block), the enemies
 * its enemy markers place (a roster, and single markers overridden) and
 * a tag naming it.  lf_world_enter_custom_dungeon() builds and enters
 * it; the world saves it with its state, so a save made inside comes
 * back without the system that made it.  The Oblivion planes of
 * #LfGates are custom dungeons.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CUSTOM_DUNGEON_H
#define LF_CUSTOM_DUNGEON_H

#include <glib-object.h>

#include "lf-types.h"
#include "formats/lf-maps-file.h"
#include "formats/lf-blocks-file.h"

G_BEGIN_DECLS

/**
 * LF_CUSTOM_DUNGEON_MAX_BLOCKS:
 *
 * The most blocks a custom dungeon holds (a classic dungeon has at most
 * a few dozen).
 */
#define LF_CUSTOM_DUNGEON_MAX_BLOCKS (64)

/**
 * LfCustomDungeon:
 *
 * A custom dungeon's layout and enemies.  Reference counted; filled
 * before it is entered and not changed afterwards (the world keeps a
 * reference while the player is inside).
 */
typedef struct _LfCustomDungeon LfCustomDungeon;

GType lf_custom_dungeon_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CUSTOM_DUNGEON (lf_custom_dungeon_get_type())

/**
 * lf_custom_dungeon_new:
 * @tag: the dungeon's name in space keys ("plane-3"): letters, digits,
 *   '-' and '_' only
 *
 * Returns: (transfer full) (nullable): an empty dungeon, %NULL for an
 *   empty or malformed @tag
 */
LfCustomDungeon *
lf_custom_dungeon_new(const gchar *tag);

/**
 * lf_custom_dungeon_ref:
 * @self: a custom dungeon
 *
 * Returns: (transfer full): @self
 */
LfCustomDungeon *
lf_custom_dungeon_ref(LfCustomDungeon *self);

/**
 * lf_custom_dungeon_unref:
 * @self: (transfer full): a custom dungeon
 */
void
lf_custom_dungeon_unref(LfCustomDungeon *self);

/**
 * lf_custom_dungeon_get_tag:
 * @self: a custom dungeon
 *
 * Returns: (transfer none): its tag
 */
const gchar *
lf_custom_dungeon_get_tag(LfCustomDungeon *self);

/**
 * lf_custom_dungeon_add_block:
 * @self: a custom dungeon
 * @x: the block's column in the dungeon grid
 * @z: the block's row
 * @starting: the entrance block (keeps exit doors and start markers)
 * @block_name: an RDB block of BLOCKS.BSA ("N0000004.RDB")
 *
 * Returns: %FALSE when the cell is taken, the dungeon is full
 *   (%LF_CUSTOM_DUNGEON_MAX_BLOCKS), @block_name is empty or a second
 *   starting block is asked for
 */
gboolean
lf_custom_dungeon_add_block(
	LfCustomDungeon *self,
	gint             x,
	gint             z,
	gboolean         starting,
	const gchar     *block_name
);

/**
 * lf_custom_dungeon_get_blocks:
 * @self: a custom dungeon
 * @n_blocks: (out): the number of blocks
 *
 * Returns: (transfer none) (array length=n_blocks) (nullable): the
 *   layout in the order added; names point into @self
 */
const LfDungeonBlock *
lf_custom_dungeon_get_blocks(
	LfCustomDungeon *self,
	guint           *n_blocks
);

/**
 * lf_custom_dungeon_find_block:
 * @self: a custom dungeon
 * @x: a grid column
 * @z: a grid row
 *
 * Returns: the index of the block at (@x, @z), -1 for an empty cell
 */
gint
lf_custom_dungeon_find_block(
	LfCustomDungeon *self,
	gint             x,
	gint             z
);

/**
 * lf_custom_dungeon_add_roster:
 * @self: a custom dungeon
 * @mobile_id: a mobile id (enemies.yaml)
 *
 * Adds an enemy the dungeon's enemy markers (fixed and random) are
 * drawn from.  Without a roster every marker keeps its own enemy.
 */
void
lf_custom_dungeon_add_roster(
	LfCustomDungeon *self,
	gint             mobile_id
);

/**
 * lf_custom_dungeon_get_roster:
 * @self: a custom dungeon
 * @n_mobiles: (out): the roster's length
 *
 * Returns: (transfer none) (array length=n_mobiles) (nullable): the
 *   roster
 */
const gint *
lf_custom_dungeon_get_roster(
	LfCustomDungeon *self,
	guint           *n_mobiles
);

/**
 * lf_custom_dungeon_set_override:
 * @self: a custom dungeon
 * @load_id: an enemy marker's load id (lf_scene_object_make_load_id()
 *   of its block, grid position and record offset)
 * @mobile_id: the enemy it places, -1 to drop the override
 *
 * One marker's enemy, whatever the roster says (a keep's warden).
 */
void
lf_custom_dungeon_set_override(
	LfCustomDungeon *self,
	guint64          load_id,
	gint             mobile_id
);

/**
 * lf_custom_dungeon_pick_enemy:
 * @self: a custom dungeon
 * @load_id: an enemy marker's load id
 *
 * The marker's override, else a roster entry chosen by a hash of
 * @load_id (the same marker always places the same enemy).
 *
 * Returns: a mobile id, or -1 when the marker keeps its own enemy (no
 *   override, no roster)
 */
gint
lf_custom_dungeon_pick_enemy(
	LfCustomDungeon *self,
	guint64          load_id
);

/**
 * lf_custom_dungeon_validate:
 * @self: a custom dungeon
 * @blocks: (nullable): BLOCKS.BSA to check the block names against
 * @error: return location for a #GError
 *
 * Returns: %TRUE when the dungeon has blocks, exactly one starting block
 *   and (with @blocks) every block is an RDB block of @blocks; else
 *   %LF_ERROR_INVALID_DATA or %LF_ERROR_NOT_FOUND naming the problem
 */
gboolean
lf_custom_dungeon_validate(
	LfCustomDungeon  *self,
	LfBlocksFile     *blocks,
	GError          **error
);

/**
 * lf_custom_dungeon_to_variant:
 * @self: a custom dungeon
 *
 * `a{sv}`: "tag" (s), "blocks" (a(iibs): x, z, starting, name),
 * "roster" (ai), "overrides" (a(ti)).
 *
 * Returns: (transfer full): the state
 */
GVariant *
lf_custom_dungeon_to_variant(LfCustomDungeon *self);

/**
 * lf_custom_dungeon_new_from_variant:
 * @state: a state from lf_custom_dungeon_to_variant()
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the dungeon, %NULL with
 *   %LF_ERROR_INVALID_DATA for a malformed state (a missing field, a bad
 *   tag, taken cells, not exactly one starting block)
 */
LfCustomDungeon *
lf_custom_dungeon_new_from_variant(
	GVariant  *state,
	GError   **error
);

/**
 * lf_custom_dungeon_to_text:
 * @self: a custom dungeon
 *
 * M19 (U19.3): the short text form a realm sends its players (an online
 * gate's Oblivion plane): "TAG|x,z,s,NAME;...|mobile,...|load=mobile,..."
 * (s: 1 for the starting block).  A plane of a dozen blocks fits a world
 * event's text.
 *
 * Returns: (transfer full): the text
 */
gchar *
lf_custom_dungeon_to_text(LfCustomDungeon *self);

/**
 * lf_custom_dungeon_new_from_text:
 * @text: a text of lf_custom_dungeon_to_text()
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the dungeon, %NULL with
 *   %LF_ERROR_INVALID_DATA for a malformed text (any field, a taken
 *   cell, not exactly one starting block)
 */
LfCustomDungeon *
lf_custom_dungeon_new_from_text(
	const gchar  *text,
	GError      **error
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfCustomDungeon, lf_custom_dungeon_unref)

G_END_DECLS

#endif /* LF_CUSTOM_DUNGEON_H */

/*
 * lf-super-wing.c - the layout of a super dungeon's wing
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4.  See lf-super-wing.h.
 */

#include "librefall.h"

/* BLOCKS.BSA's plain interior blocks and its borders, as the planes use:
 * "N", "L" and "S" blocks when there are any (else every block but the
 * borders), "B" blocks close the open edges */
static void
collect_rdb_names(
	LfBlocksFile  *blocks,
	GPtrArray    **out_interior,
	GPtrArray    **out_borders
){
	GPtrArray *plain;
	GPtrArray *other;
	GPtrArray *borders;
	guint i;

	plain = g_ptr_array_new();
	other = g_ptr_array_new();
	borders = g_ptr_array_new();
	for (i = 0; i < lf_blocks_file_get_count(blocks); i++) {
		const gchar *name;
		gchar letter;

		if (lf_blocks_file_get_block_type(blocks, i) != LF_BLOCK_TYPE_RDB)
			continue;
		name = lf_blocks_file_get_block_name(blocks, i);
		if (name == NULL)
			continue;
		letter = g_ascii_toupper(name[0]);
		if (letter == 'B')
			g_ptr_array_add(borders, (gpointer)name);
		else if (letter == 'N' || letter == 'L' || letter == 'S')
			g_ptr_array_add(plain, (gpointer)name);
		else
			g_ptr_array_add(other, (gpointer)name);
	}
	if (plain->len > 0) {
		g_ptr_array_unref(other);
	} else {
		g_ptr_array_unref(plain);
		plain = other;
	}
	g_ptr_array_add(plain, NULL);
	g_ptr_array_add(borders, NULL);
	*out_interior = plain;
	*out_borders = borders;
}

LfCustomDungeon *
lf_super_wing_make(
	LfWorld            *world,
	const LfSuperWing  *wing,
	const gchar        *tag,
	guint32             seed,
	gint               *out_keep_x,
	gint               *out_keep_z,
	GError            **error
){
	g_autoptr(GPtrArray) interior = NULL;
	g_autoptr(GPtrArray) borders = NULL;
	LfCustomDungeon *plane;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD(world), NULL);
	g_return_val_if_fail(wing != NULL && tag != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_world_get_blocks(world) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the world has no BLOCKS.BSA");
		return NULL;
	}
	collect_rdb_names(lf_world_get_blocks(world), &interior, &borders);
	plane = lf_gates_generate_plane(seed, tag, (const gchar * const *)interior->pdata,
	                                (const gchar * const *)borders->pdata, wing->blocks, out_keep_x, out_keep_z);
	if (plane == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "BLOCKS.BSA has no dungeon blocks for a wing");
		return NULL;
	}
	for (i = 0; i < wing->roster->len; i++)
		lf_custom_dungeon_add_roster(plane, g_array_index(wing->roster, gint, i));
	return plane;
}

gchar *
lf_super_wing_room_key(
	gint         map_x,
	gint         map_y,
	const gchar *tag
){
	g_return_val_if_fail(tag != NULL, NULL);
	return g_strdup_printf("dungeon:%d,%d:%s", map_x, map_y, tag);
}

void
lf_super_wing_free(LfSuperWing *wing)
{
	if (wing == NULL)
		return;
	g_free(wing->name);
	g_free(wing->keeper_name);
	if (wing->roster != NULL)
		g_array_unref(wing->roster);
	g_free(wing);
}

LfSuperWing *
lf_elite_gate_make_wing(
	const LfEliteGateDef *def,
	gint                  level
){
	LfSuperWing *wing;
	const gint *roster;
	guint n_roster;
	guint i;

	g_return_val_if_fail(def != NULL, NULL);

	wing = g_new0(LfSuperWing, 1);
	wing->name = g_strdup(def->name);
	wing->blocks = def->blocks;
	wing->roster = g_array_new(FALSE, FALSE, sizeof(gint));
	roster = lf_gates_roster_for_level(MAX(level, 1), &n_roster);
	for (i = 0; i < n_roster; i++)
		g_array_append_val(wing->roster, roster[i]);
	wing->keeper_name = g_strdup_printf("%s Warden", def->name);
	wing->keeper_mobile = def->warden_mobile;
	/* a warden is a boss: several times the health of its kind, the grade on top */
	wing->keeper_health = CLAMP(6.0 * def->health, 1.0, 100.0);
	wing->keeper_damage = CLAMP(1.3 * def->damage, 0.5, 10.0);
	wing->foes_extra = 1;
	return wing;
}

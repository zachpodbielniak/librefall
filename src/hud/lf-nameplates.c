/*
 * lf-nameplates.c - who gets a nameplate, and the V cycle
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The HUD pieces project the records this file collects.  Selection
 * stays here so a test can run it without a window: hostile foes,
 * then those plus friendlies, then nothing.  Neutrals stay hidden in
 * every step.  Range is a fixed metre cull, not an option.
 */

#include "librefall.h"

#include <string.h>

G_DEFINE_BOXED_TYPE(LfNameplate, lf_nameplate, lf_nameplate_copy, lf_nameplate_free)

LfNameplate *
lf_nameplate_copy(const LfNameplate *plate)
{
	LfNameplate *copy;

	g_return_val_if_fail(plate != NULL, NULL);

	copy = g_new0(LfNameplate, 1);
	*copy = *plate;
	copy->name = g_strdup(plate->name);
	return copy;
}

void
lf_nameplate_free(LfNameplate *plate)
{
	if (plate == NULL)
		return;
	g_free(plate->name);
	g_free(plate);
}

void
lf_nameplates_clear(
	LfNameplate *plates,
	guint        count
){
	guint i;

	if (plates == NULL)
		return;
	for (i = 0; i < count; i++) {
		g_free(plates[i].name);
		plates[i].name = NULL;
	}
}

LfNameplateMode
lf_nameplate_mode_next(LfNameplateMode mode)
{
	switch (mode) {
	case LF_NAMEPLATE_MODE_OFF:
		return LF_NAMEPLATE_MODE_ENEMIES;
	case LF_NAMEPLATE_MODE_ENEMIES:
		return LF_NAMEPLATE_MODE_ALL;
	default:
		return LF_NAMEPLATE_MODE_OFF;
	}
}

LfNameplateSide
lf_nameplate_classify_entity(LfEntity *entity)
{
	if (entity == NULL || lf_entity_is_dead(entity) || LF_IS_PLAYER(entity))
		return LF_NAMEPLATE_SIDE_NONE;

	/* a guard who fights monsters, and anyone on the player's team,
	 * is friendly even if the hostile flag is still set */
	if (LF_IS_ENEMY(entity) && (lf_enemy_is_defender(LF_ENEMY(entity)) ||
	    lf_entity_get_team(entity) == LF_MOBILE_TEAM_PLAYER_ALLY))
		return LF_NAMEPLATE_SIDE_FRIENDLY;
	if (lf_entity_get_team(entity) == LF_MOBILE_TEAM_PLAYER_ALLY)
		return LF_NAMEPLATE_SIDE_FRIENDLY;
	if (LF_IS_ENEMY(entity) && lf_enemy_is_hostile(LF_ENEMY(entity)))
		return LF_NAMEPLATE_SIDE_ENEMY;
	return LF_NAMEPLATE_SIDE_NONE;
}

LfNameplateSide
lf_nameplate_classify_npc(LfNpc *npc)
{
	if (npc == NULL || lf_npc_is_dead(npc))
		return LF_NAMEPLATE_SIDE_NONE;
	return LF_NAMEPLATE_SIDE_FRIENDLY;
}

gboolean
lf_nameplate_mode_shows(
	LfNameplateMode mode,
	LfNameplateSide side
){
	if (side == LF_NAMEPLATE_SIDE_NONE || mode == LF_NAMEPLATE_MODE_OFF)
		return FALSE;
	if (side == LF_NAMEPLATE_SIDE_ENEMY)
		return mode == LF_NAMEPLATE_MODE_ENEMIES || mode == LF_NAMEPLATE_MODE_ALL;
	if (side == LF_NAMEPLATE_SIDE_FRIENDLY)
		return mode == LF_NAMEPLATE_MODE_ALL;
	return FALSE;
}

/* squared metres between two points */
static gfloat
distance2(
	const gfloat *a,
	const gfloat *b
){
	gfloat dx;
	gfloat dy;
	gfloat dz;

	dx = a[0] - b[0];
	dy = a[1] - b[1];
	dz = a[2] - b[2];
	return dx * dx + dy * dy + dz * dz;
}

/* current health over maximum, 0 .. 1 */
static gfloat
health_fraction(LfEntity *entity)
{
	gint max_health;
	gint health;

	max_health = lf_entity_get_max_health(entity);
	health = lf_entity_get_health(entity);
	if (max_health <= 0 || health <= 0)
		return 0.0f;
	if (health >= max_health)
		return 1.0f;
	return (gfloat)health / (gfloat)max_health;
}

/* keep a character inside range; the array owns the copied name */
static void
consider(
	GArray       *found,
	const gfloat *origin,
	const gfloat *feet,
	const gchar  *name,
	gfloat        health,
	gboolean      hostile
){
	LfNameplate plate;
	gfloat range2;

	range2 = LF_NAMEPLATES_RANGE * LF_NAMEPLATES_RANGE;
	memset(&plate, 0, sizeof(plate));
	plate.distance2 = distance2(origin, feet);
	if (plate.distance2 > range2)
		return;
	plate.name = g_strdup(name);
	plate.feet[0] = feet[0];
	plate.feet[1] = feet[1];
	plate.feet[2] = feet[2];
	plate.health = health;
	plate.hostile = hostile;
	g_array_append_val(found, plate);
}

/* nearest first; equal distances keep their collected order */
static gint
plate_nearer(
	gconstpointer a,
	gconstpointer b
){
	const LfNameplate *pa;
	const LfNameplate *pb;

	pa = (const LfNameplate *)a;
	pb = (const LfNameplate *)b;
	if (pa->distance2 < pb->distance2)
		return -1;
	if (pa->distance2 > pb->distance2)
		return 1;
	return 0;
}

guint
lf_nameplates_collect(
	LfEntityManager *entities,
	LfNpcManager    *npcs,
	const gfloat    *origin,
	LfNameplateMode  mode,
	LfNameplate     *out_plates,
	guint            max_out
){
	GArray *found;
	guint n;
	guint i;

	g_return_val_if_fail(origin != NULL, 0);
	g_return_val_if_fail(out_plates != NULL || max_out == 0, 0);

	if (max_out == 0 || mode == LF_NAMEPLATE_MODE_OFF)
		return 0;

	found = g_array_new(FALSE, FALSE, sizeof(LfNameplate));

	if (entities != NULL) {
		guint count;

		count = lf_entity_manager_get_count(entities);
		for (i = 0; i < count; i++) {
			LfEntity *entity;
			LfNameplateSide side;
			gfloat feet[3];

			entity = lf_entity_manager_get_entity(entities, i);
			side = lf_nameplate_classify_entity(entity);
			if (!lf_nameplate_mode_shows(mode, side))
				continue;
			lf_entity_get_position(entity, feet);
			consider(found, origin, feet, lf_entity_get_name(entity),
			         health_fraction(entity), side == LF_NAMEPLATE_SIDE_ENEMY);
		}
	}

	if (npcs != NULL && lf_nameplate_mode_shows(mode, LF_NAMEPLATE_SIDE_FRIENDLY)) {
		guint count;

		count = lf_npc_manager_get_count(npcs);
		for (i = 0; i < count; i++) {
			LfNpc *npc;
			gfloat feet[3];

			npc = lf_npc_manager_get_npc(npcs, i);
			if (lf_nameplate_classify_npc(npc) != LF_NAMEPLATE_SIDE_FRIENDLY)
				continue;
			lf_npc_get_position(npc, feet);
			/* no combat health: the plate is the name alone */
			consider(found, origin, feet, lf_npc_get_name(npc), -1.0f, FALSE);
		}
	}

	g_array_sort(found, plate_nearer);
	n = MIN(found->len, max_out);
	for (i = 0; i < n; i++) {
		out_plates[i] = g_array_index(found, LfNameplate, i);
		g_array_index(found, LfNameplate, i).name = NULL;
	}
	for (i = 0; i < found->len; i++)
		g_free(g_array_index(found, LfNameplate, i).name);
	g_array_free(found, TRUE);
	return n;
}

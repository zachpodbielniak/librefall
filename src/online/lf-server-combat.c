/*
 * lf-server-combat.c - the pieces of the server's combat that need no
 * world state
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.5.  A room's plan may carry its walls and floors
 * ("geometry": little-endian float32, nine per triangle) and boxes for
 * its doors; lf_server_combat_level_new() stages both in an
 * LrgNavLevel (libregnum) that LfServerWorld bakes and then asks for
 * paths and sight lines.  The bodies the classic formulas take are made
 * here too: an LfEnemy of the enemy catalog for a foe (its career,
 * armour and spells), bows and arrows from the item templates.
 */

#include "librefall.h"
#include "online/lf-server-combat-private.h"
#include "items/lf-items-private.h"

#include <math.h>
#include <string.h>

/* DFU WeaponMaterialTypes.Iron */
#define MATERIAL_IRON (0)

gdouble
lf_server_combat_distance(
	const gdouble *a,
	const gdouble *b
){
	return sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
	            (a[2] - b[2]) * (a[2] - b[2]));
}

/* ------------------------------------------------------------------ */
/* Geometry                                                           */

gboolean
lf_server_combat_plan_has_geometry(GVariant *plan)
{
	g_autoptr(GVariant) geometry = NULL;

	geometry = g_variant_lookup_value(plan, "geometry", G_VARIANT_TYPE_BYTESTRING);
	return geometry != NULL && g_variant_get_size(geometry) >= 36;
}

/* the float at @index of a little-endian float32 array */
static gfloat
soup_float(
	const guint8 *data,
	gsize         index
){
	union {
		gfloat  f;
		guint32 u;
	} bits;

	memcpy(&bits.u, data + index * 4, 4);
	bits.u = GUINT32_FROM_LE(bits.u);
	return bits.f;
}

gboolean
lf_server_combat_check_geometry(
	GVariant  *plan,
	GError   **error
){
	g_autoptr(GVariant) geometry = NULL;
	const guint8 *data;
	gsize size;
	gsize i;

	geometry = g_variant_lookup_value(plan, "geometry", NULL);
	if (geometry == NULL)
		return TRUE;
	if (!g_variant_is_of_type(geometry, G_VARIANT_TYPE_BYTESTRING)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "room plan: geometry is not ay");
		return FALSE;
	}
	size = g_variant_get_size(geometry);
	if (size % 36 != 0 || size / 36 > LF_SERVER_COMBAT_MAX_TRIANGLES) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "room plan: geometry is not whole triangles or holds more than %u",
		            LF_SERVER_COMBAT_MAX_TRIANGLES);
		return FALSE;
	}
	data = (const guint8 *)g_variant_get_data(geometry);
	for (i = 0; i < size / 4; i++) {
		gfloat v;

		v = soup_float(data, i);
		if (!isfinite(v) || fabsf(v) > 1.0e7f) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "room plan: geometry has a corner that is not finite");
			return FALSE;
		}
	}
	return TRUE;
}

void
lf_server_combat_door_box(
	GVariant      *entry,
	const gdouble *pos,
	gfloat        *min,
	gfloat        *max
){
	gdouble b[6];
	guint i;

	if (entry != NULL &&
	    g_variant_lookup(entry, "box", "(dddddd)", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) &&
	    isfinite(b[0]) && isfinite(b[1]) && isfinite(b[2]) && isfinite(b[3]) && isfinite(b[4]) &&
	    isfinite(b[5]) && b[0] <= b[3] && b[1] <= b[4] && b[2] <= b[5]) {
		for (i = 0; i < 3; i++) {
			min[i] = (gfloat)b[i];
			max[i] = (gfloat)b[i + 3];
		}
		return;
	}
	min[0] = (gfloat)(pos[0] - LF_SERVER_COMBAT_DOOR_HALF);
	min[1] = (gfloat)pos[1];
	min[2] = (gfloat)(pos[2] - LF_SERVER_COMBAT_DOOR_HALF);
	max[0] = (gfloat)(pos[0] + LF_SERVER_COMBAT_DOOR_HALF);
	max[1] = (gfloat)(pos[1] + LF_SERVER_COMBAT_DOOR_HEIGHT);
	max[2] = (gfloat)(pos[2] + LF_SERVER_COMBAT_DOOR_HALF);
}

/* the gaps unit (G2): one list of the terrain keys, each entry checked by @check */
static gboolean
check_terrain_list(
	GVariant     *plan,
	const gchar  *key,
	guint         limit,
	gboolean    (*check)(GVariant *entry),
	GError      **error
){
	g_autoptr(GVariant) list = NULL;
	GVariantIter iter;
	GVariant *entry;

	list = g_variant_lookup_value(plan, key, NULL);
	if (list == NULL)
		return TRUE;
	if (!g_variant_is_of_type(list, G_VARIANT_TYPE("aa{sv}"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "room plan: %s is not aa{sv}", key);
		return FALSE;
	}
	if (g_variant_n_children(list) > limit) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "room plan: more than %u %s", limit, key);
		return FALSE;
	}
	g_variant_iter_init(&iter, list);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned = entry;

		if (!check(owned)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "room plan: a malformed entry in %s", key);
			return FALSE;
		}
	}
	return TRUE;
}

/* a ladder entry: foot and top, finite, the top above the foot */
static gboolean
ladder_ends(
	GVariant *entry,
	gfloat   *foot,
	gfloat   *top
){
	gdouble f[3];
	gdouble t[3];
	guint i;

	if (!g_variant_lookup(entry, "foot", "(ddd)", &f[0], &f[1], &f[2]) ||
	    !g_variant_lookup(entry, "top", "(ddd)", &t[0], &t[1], &t[2]))
		return FALSE;
	for (i = 0; i < 3; i++) {
		if (!isfinite(f[i]) || !isfinite(t[i]) || fabs(f[i]) > 1.0e7 || fabs(t[i]) > 1.0e7)
			return FALSE;
		foot[i] = (gfloat)f[i];
		top[i] = (gfloat)t[i];
	}
	return top[1] > foot[1];
}

static gboolean
ladder_ok(GVariant *entry)
{
	gfloat foot[3];
	gfloat top[3];

	return ladder_ends(entry, foot, top);
}

/* a water entry: its box, finite and not empty */
static gboolean
water_box(
	GVariant *entry,
	gfloat   *min,
	gfloat   *max
){
	gdouble b[6];
	guint i;

	if (!g_variant_lookup(entry, "box", "(dddddd)", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]))
		return FALSE;
	for (i = 0; i < 3; i++) {
		if (!isfinite(b[i]) || !isfinite(b[i + 3]) || fabs(b[i]) > 1.0e7 || fabs(b[i + 3]) > 1.0e7 ||
		    !(b[i] < b[i + 3]))
			return FALSE;
		min[i] = (gfloat)b[i];
		max[i] = (gfloat)b[i + 3];
	}
	return TRUE;
}

static gboolean
water_ok(GVariant *entry)
{
	gfloat min[3];
	gfloat max[3];

	return water_box(entry, min, max);
}

gboolean
lf_server_combat_check_terrain(
	GVariant  *plan,
	GError   **error
){
	return check_terrain_list(plan, "ladders", LF_SERVER_COMBAT_MAX_LADDERS, ladder_ok, error) &&
	       check_terrain_list(plan, "water", LF_SERVER_COMBAT_MAX_WATER, water_ok, error);
}

gdouble
lf_server_combat_leg_factor(
	LrgNavLevel  *level,
	const gfloat *from,
	const gfloat *to
){
	if (level == NULL)
		return 1.0;
	if (lrg_nav_level_is_ladder_leg(level, from, to))
		return LF_SERVER_COMBAT_CLIMB_FACTOR;
	if (lrg_nav_level_in_water(level, from, NULL) || lrg_nav_level_in_water(level, to, NULL))
		return LF_SERVER_COMBAT_SWIM_FACTOR;
	return 1.0;
}

LrgNavDoorState
lf_server_combat_door_state(
	gboolean open,
	guint    lock
){
	if (open)
		return LRG_NAV_DOOR_STATE_OPEN;
	if (lock >= LF_ACTION_DOOR_MAGIC_LOCK)
		return LRG_NAV_DOOR_STATE_SEALED;
	return lock > 0 ? LRG_NAV_DOOR_STATE_LOCKED : LRG_NAV_DOOR_STATE_CLOSED;
}

LrgNavLevel *
lf_server_combat_level_new(GVariant *plan)
{
	g_autoptr(GVariant) geometry = NULL;
	g_autoptr(GVariant) doors = NULL;
	g_autoptr(GVariant) ladders = NULL;
	g_autoptr(GVariant) water = NULL;
	g_autofree gfloat *floats = NULL;
	LrgNavLevel *level;
	const guint8 *data;
	gsize n;
	gsize i;

	geometry = g_variant_lookup_value(plan, "geometry", G_VARIANT_TYPE_BYTESTRING);
	if (geometry == NULL || g_variant_get_size(geometry) < 36)
		return NULL;
	data = (const guint8 *)g_variant_get_data(geometry);
	n = g_variant_get_size(geometry) / 4;
	n -= n % 9;
	floats = g_new(gfloat, n);
	for (i = 0; i < n; i++)
		floats[i] = soup_float(data, i);

	level = lrg_nav_level_new();
	/* the agent of M12's dungeon navigation mesh (LfNavMesh's constants,
	 * shared since the M17 integration): cells of 0.2 m, a one-cell radius
	 * so Daggerfall's doorways stay open (the corner margin keeps paths
	 * off corners for the rest of a foe's capsule), a metre of head room,
	 * the grid's 0.42 m step and 50 degree slope, ledges of up to 2.5 m
	 * dropped down */
	g_object_set(lrg_nav_level_get_nav_mesh(level),
	             "cell-size", (gfloat)LF_NAV_MESH_CELL_SIZE,
	             "cell-height", (gfloat)LF_NAV_MESH_CELL_HEIGHT,
	             "agent-radius", (gfloat)LF_NAV_MESH_AGENT_RADIUS,
	             "agent-height", (gfloat)LF_NAV_MESH_AGENT_HEIGHT,
	             "max-climb", (gfloat)LF_NAV_MESH_MAX_CLIMB,
	             "max-slope", (gfloat)LF_NAV_MESH_MAX_SLOPE,
	             "max-drop", (gfloat)LF_NAV_MESH_MAX_DROP,
	             "corner-margin", (gfloat)LF_NAV_MESH_CORNER_MARGIN, NULL);
	lrg_nav_level_add_triangles(level, floats, (guint)n);

	doors = g_variant_lookup_value(plan, "doors", G_VARIANT_TYPE("aa{sv}"));
	if (doors != NULL) {
		GVariantIter iter;
		GVariant *entry;

		g_variant_iter_init(&iter, doors);
		while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = entry;
			gdouble pos[3];
			gfloat min[3];
			gfloat max[3];
			guint32 id;
			guint32 lock;
			gboolean open;
			gboolean locked;

			if (!g_variant_lookup(owned, "id", "u", &id) ||
			    !g_variant_lookup(owned, "x", "d", &pos[0]) ||
			    !g_variant_lookup(owned, "y", "d", &pos[1]) ||
			    !g_variant_lookup(owned, "z", "d", &pos[2]))
				continue;
			open = FALSE;
			locked = FALSE;
			(void)g_variant_lookup(owned, "open", "b", &open);
			(void)g_variant_lookup(owned, "locked", "b", &locked);
			/* as the world reads it: a locked door without a level is 1 */
			if (!g_variant_lookup(owned, "lock", "u", &lock))
				lock = locked ? 1u : 0u;
			lf_server_combat_door_box(owned, pos, min, max);
			lrg_nav_level_add_door(level, id, min, max, lf_server_combat_door_state(open, lock));
		}
	}

	/* --- the gaps unit (G2): ladders and swim volumes --- */
	ladders = g_variant_lookup_value(plan, "ladders", G_VARIANT_TYPE("aa{sv}"));
	if (ladders != NULL) {
		GVariantIter iter;
		GVariant *entry;

		g_variant_iter_init(&iter, ladders);
		while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = entry;
			gfloat foot[3];
			gfloat top[3];

			if (ladder_ends(owned, foot, top))
				lrg_nav_level_add_ladder(level, foot, top);
		}
	}
	water = g_variant_lookup_value(plan, "water", G_VARIANT_TYPE("aa{sv}"));
	if (water != NULL) {
		GVariantIter iter;
		GVariant *entry;

		g_variant_iter_init(&iter, water);
		while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = entry;
			gfloat min[3];
			gfloat max[3];

			if (water_box(owned, min, max))
				lrg_nav_level_add_water(level, min, max);
		}
	}
	return level;
}

/* ------------------------------------------------------------------ */
/* Bodies and gear                                                    */

LfEnemy *
lf_server_combat_new_foe_body(
	LfEnemyCatalog *catalog,
	gint            mobile,
	guint           level,
	guint           max_health,
	LfRandom       *random
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;

	if (catalog == NULL || mobile < 0 || lf_enemy_catalog_lookup(catalog, mobile) == NULL)
		return NULL;
	/* humanoids scale with the level they are given (the plan's) */
	enemy = lf_enemy_new(catalog, mobile, LF_MOBILE_GENDER_UNSPECIFIED, (gint)MAX(level, 1u), random,
	                     &error);
	if (enemy == NULL) {
		g_debug("online server: no body for mobile %d: %s", mobile, error->message);
		return NULL;
	}
	/* the plan's numbers are the room's: the level and health it was planned with */
	lf_entity_set_level(LF_ENTITY(enemy), (gint)MAX(level, 1u));
	lf_entity_set_max_health(LF_ENTITY(enemy), (gint)max_health);
	lf_entity_set_health(LF_ENTITY(enemy), (gint)max_health);
	lf_entity_set_saved(LF_ENTITY(enemy), FALSE);
	return enemy;
}

LfItem *
lf_server_combat_new_bow(
	LfItemTemplateTable *templates,
	LfRandom            *random
){
	if (templates == NULL)
		return NULL;
	return lf_item_builder_create_weapon(templates, LF_ITEM_TEMPLATE_LONG_BOW, MATERIAL_IRON,
	                                     LF_MOBILE_GENDER_MALE, random, NULL);
}

LfItem *
lf_server_combat_new_arrows(
	LfItemTemplateTable *templates,
	guint                count,
	LfRandom            *random
){
	LfItem *arrows;

	if (templates == NULL)
		return NULL;
	arrows = lf_item_builder_create_weapon(templates, LF_ITEM_TEMPLATE_ARROW, MATERIAL_IRON,
	                                       LF_MOBILE_GENDER_MALE, random, NULL);
	if (arrows != NULL)
		lf_item_set_stack_count(arrows, (gint)MAX(count, 1u));
	return arrows;
}

gboolean
lf_server_combat_item_is_bow(LfItem *item)
{
	gint index;

	if (item == NULL)
		return FALSE;
	index = lf_item_get_template_index(item);
	return index == LF_ITEM_TEMPLATE_SHORT_BOW || index == LF_ITEM_TEMPLATE_LONG_BOW;
}

gboolean
lf_server_combat_item_is_arrow(LfItem *item)
{
	return item != NULL && lf_item_get_template_index(item) == LF_ITEM_TEMPLATE_ARROW;
}

LfItem *
lf_server_combat_item_from_state(
	LfItemTemplateTable *templates,
	GBytes              *state
){
	g_autoptr(GVariant) dict = NULL;

	if (templates == NULL || state == NULL || g_bytes_get_size(state) == 0)
		return NULL;
	dict = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, state, FALSE));
	if (!g_variant_is_normal_form(dict))
		return NULL;
	return lf_item_new_from_state(templates, dict, NULL);
}

GBytes *
lf_server_combat_item_state(LfItem *item)
{
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) normal = NULL;

	state = lf_item_save_state(item);
	normal = g_variant_get_normal_form(state);
	return g_variant_get_data_as_bytes(normal);
}

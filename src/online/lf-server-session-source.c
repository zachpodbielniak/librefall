/*
 * lf-server-session-source.c - room plans from a headless session
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.  For each room the source's session enters the space
 * through lf_world_restore_state() (the same transitions a saved game
 * uses) and reads it back as a plan; the session is the source's alone,
 * so the plans are as deterministic as the session's seed.  Object ids
 * are Daggerfall's load ids folded to 32 bits (take_id()).
 *
 * M18 (the U18.4 integration): the source is also the estate's
 * authority (#LfServerEstateAuthority): a building a player wants to
 * claim is looked up in the town the session builds at its map pixel
 * (the location's building directory and M13's economy buildings, the
 * facts lf_online_estate_town_buildings() reads on the client) and its
 * type, quality, region and town size are the world's, not the client's.
 */

#include "librefall.h"
#include "entity/lf-nav-mesh-private.h"
#include "online/lf-server-combat-private.h"
#include "online/lf-walk-grid-private.h"
#include "online/lf-server-world-private.h"
#include "society/lf-guild-private.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

struct _LfServerSessionSource {
	GObject     parent_instance;
	LfSession  *session;
	GHashTable *customs;    /* M19: room key -> LfCustomDungeon* (an online gate's plane) */
};

static void lf_server_session_source_iface_init(LfServerRoomSourceInterface *iface);
static GVariant *plan_walk(LfOverworld *overworld, gint x, gint y, const gfloat *frame, guint *out_blocked);
static void lf_server_session_source_crafting_init(LfServerCraftingWorldInterface *iface);
static void lf_server_session_source_estate_init(LfServerEstateAuthorityInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfServerSessionSource, lf_server_session_source, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_SERVER_ROOM_SOURCE, lf_server_session_source_iface_init)
	G_IMPLEMENT_INTERFACE(LF_TYPE_SERVER_CRAFTING_WORLD, lf_server_session_source_crafting_init)
	G_IMPLEMENT_INTERFACE(LF_TYPE_SERVER_ESTATE_AUTHORITY, lf_server_session_source_estate_init))

/* the items of an entity or a container as a(syuay) */
static GVariant *
plan_items(LfItemCollection *items)
{
	GVariantBuilder builder;
	guint count;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a(syuay)"));
	count = items != NULL ? MIN(lf_item_collection_get_count(items), 64u) : 0;
	for (i = 0; i < count; i++) {
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) normal = NULL;
		g_autofree gchar *name = NULL;
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		state = lf_item_save_state(item);
		normal = g_variant_get_normal_form(state);
		if (g_variant_get_size(normal) > LF_PARTY_ITEM_STATE_LIMIT)
			continue;
		name = lf_item_get_name(item);
		g_variant_builder_add(&builder, "(syu@ay)",
		                      name != NULL && name[0] != '\0' && strlen(name) <= 64 ? name : "item",
		                      (guint8)lf_item_get_tier(item), (guint32)MAX(lf_item_get_value(item), 0),
		                      g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING,
		                                              g_variant_get_data(normal),
		                                              g_variant_get_size(normal), TRUE,
		                                              (GDestroyNotify)g_variant_unref,
		                                              g_variant_ref(normal)));
	}
	return g_variant_builder_end(&builder);
}

/*
 * take_id:
 * The plan's 32-bit id of an object.  Daggerfall's load ids are 64-bit
 * (block, record and object packed together): a small one is used as it
 * is; a larger one is folded (its high half into its low half) and, when
 * that collides with an id already taken, the next free one is used.
 * The objects are walked in the scene's order, so a space plans the same
 * ids every time.  Clients never name objects by these ids: they match
 * the realm's doors by position and stand puppets for its foes.  M19
 * (U19.4): a custom dungeon's (a super dungeon wing's) ids are 64-bit
 * hashes of the block and the marker and are folded the same way.
 */
static gboolean
take_id(
	GHashTable *ids,
	guint64     load_id,
	guint32    *out
){
	guint32 id;

	if (load_id == 0)
		return FALSE;
	id = load_id <= G_MAXUINT32 ? (guint32)load_id
	                            : (guint32)(load_id ^ (load_id >> 32));
	while (id == 0 || g_hash_table_contains(ids, GUINT_TO_POINTER(id)))
		id++;
	g_hash_table_add(ids, GUINT_TO_POINTER(id));
	*out = id;
	return TRUE;
}

/* appends the nine floats of a triangle to @soup as little-endian float32 */
static void
soup_add(
	GByteArray   *soup,
	const gfloat *v
){
	guint i;

	for (i = 0; i < 9; i++) {
		union {
			gfloat  f;
			guint32 u;
		} bits;

		bits.f = v[i];
		bits.u = GUINT32_TO_LE(bits.u);
		g_byte_array_append(soup, (const guint8 *)&bits.u, 4);
	}
}

/* @object's collision triangles at its start (closed) transform into
 * @soup (when given) and their bounds into @min / @max; FALSE without any */
static gboolean
object_triangles(
	LfSceneObject *object,
	GByteArray    *soup,
	gfloat        *min,
	gfloat        *max
){
	LfCollisionGeometry *collision;
	LfTransform transform;
	const gfloat *vertices;
	guint n_floats;
	guint t;
	guint k;

	collision = lf_scene_object_get_collision(object);
	vertices = collision != NULL ? lf_collision_geometry_get_vertices(collision, &n_floats) : NULL;
	if (vertices == NULL || n_floats < 9)
		return FALSE;
	lf_scene_object_get_start_transform(object, &transform);
	for (k = 0; k < 3; k++) {
		min[k] = G_MAXFLOAT;
		max[k] = -G_MAXFLOAT;
	}
	for (t = 0; t + 9u <= n_floats; t += 9u) {
		gfloat world[9];

		lf_transform_apply(&transform, vertices + t, world);
		lf_transform_apply(&transform, vertices + t + 3, world + 3);
		lf_transform_apply(&transform, vertices + t + 6, world + 6);
		for (k = 0; k < 9; k++) {
			min[k % 3] = MIN(min[k % 3], world[k]);
			max[k % 3] = MAX(max[k % 3], world[k]);
		}
		if (soup != NULL)
			soup_add(soup, world);
	}
	return TRUE;
}

/*
 * plan_geometry:
 * U17.5: the space's walls and floors for the server's walk and sight
 * mesh: the static collision triangles (water planes left out: nobody
 * walks on them and they hide nothing) and every movable model that is
 * not a door at its start transform; doors are their boxes (plan_session
 * gives each door its "box").  Little-endian float32, nine per triangle.
 */
static GVariant *
plan_geometry(LfScene *scene)
{
	g_autoptr(GByteArray) soup = NULL;
	LfCollisionGeometry *geometry;
	gpointer copy;
	const gfloat *vertices;
	const guint32 *tags;
	guint n_floats;
	guint n_tags;
	guint t;
	guint i;

	soup = g_byte_array_new();
	geometry = lf_scene_get_collision_geometry(scene);
	vertices = lf_collision_geometry_get_vertices(geometry, &n_floats);
	tags = lf_collision_geometry_get_tags(geometry, &n_tags);
	for (t = 0; vertices != NULL && t + 9u <= n_floats; t += 9u) {
		if (tags != NULL && t / 9u < n_tags && tags[t / 9u] == LF_COLLISION_TAG_WATER)
			continue;
		soup_add(soup, vertices + t);
	}
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		gfloat min[3];
		gfloat max[3];

		object = lf_scene_get_object(scene, i);
		if (object == NULL || lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_DOOR)
			continue;
		object_triangles(object, soup, min, max);
	}
	/* the copy is freed with the variant (g_free gets it as user data) */
	copy = g_memdup2(soup->data, soup->len);
	return g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, copy, soup->len, TRUE, g_free, copy);
}

/*
 * plan_ladders:
 * The gaps unit (G2): the space's ladders (its ladder-tagged collision
 * triangles grouped as the offline navigation mesh groups them), each a
 * foot and a top for an off-mesh link of the realm's walk mesh.
 */
static GVariant *
plan_ladders(LfScene *scene)
{
	g_autoptr(GArray) boxes = NULL;
	GVariantBuilder ladders;
	LfCollisionGeometry *geometry;
	const gfloat *vertices;
	const guint32 *tags;
	guint n_floats;
	guint n_tags;
	guint i;

	g_variant_builder_init(&ladders, G_VARIANT_TYPE("aa{sv}"));
	geometry = lf_scene_get_collision_geometry(scene);
	vertices = lf_collision_geometry_get_vertices(geometry, &n_floats);
	tags = lf_collision_geometry_get_tags(geometry, &n_tags);
	boxes = lf_nav_mesh_collect_ladders(vertices, n_floats, tags, n_tags);
	for (i = 0; i + 6 <= boxes->len && i / 6 < LF_SERVER_COMBAT_MAX_LADDERS; i += 6) {
		GVariantDict ladder;
		gfloat foot[3];
		gfloat top[3];

		lf_nav_mesh_ladder_ends(&g_array_index(boxes, gfloat, i), foot, top);
		if (!(top[1] > foot[1]))
			continue;
		g_variant_dict_init(&ladder, NULL);
		g_variant_dict_insert(&ladder, "foot", "(ddd)", (gdouble)foot[0], (gdouble)foot[1],
		                      (gdouble)foot[2]);
		g_variant_dict_insert(&ladder, "top", "(ddd)", (gdouble)top[0], (gdouble)top[1],
		                      (gdouble)top[2]);
		g_variant_builder_add_value(&ladders, g_variant_dict_end(&ladder));
	}
	return g_variant_builder_end(&ladders);
}

/*
 * plan_water:
 * The gaps unit (G2): the space's water (Daggerfall's water level of a
 * block: a pair of water-tagged triangles over the block square, see
 * docs/physics/water.org) as swim volumes: the triangles' X/Z bounds
 * up to their surface, down to below the lowest triangle of the space.
 */
static GVariant *
plan_water(LfScene *scene)
{
	g_autoptr(GArray) boxes = NULL;
	GVariantBuilder water;
	LfCollisionGeometry *geometry;
	const gfloat *vertices;
	const guint32 *tags;
	gfloat bottom;
	guint n_floats;
	guint n_tags;
	guint t;
	guint i;

	g_variant_builder_init(&water, G_VARIANT_TYPE("aa{sv}"));
	geometry = lf_scene_get_collision_geometry(scene);
	vertices = lf_collision_geometry_get_vertices(geometry, &n_floats);
	tags = lf_collision_geometry_get_tags(geometry, &n_tags);
	boxes = g_array_new(FALSE, FALSE, sizeof(gfloat));
	bottom = G_MAXFLOAT;
	for (t = 0; vertices != NULL && t + 9u <= n_floats; t += 9u) {
		gfloat lo[3];
		gfloat hi[3];
		gboolean merged;
		guint k;

		for (k = 0; k < 3; k++) {
			lo[k] = MIN(vertices[t + k], MIN(vertices[t + 3 + k], vertices[t + 6 + k]));
			hi[k] = MAX(vertices[t + k], MAX(vertices[t + 3 + k], vertices[t + 6 + k]));
		}
		bottom = MIN(bottom, lo[1]);
		if (tags == NULL || t / 9u >= n_tags || tags[t / 9u] != LF_COLLISION_TAG_WATER)
			continue;
		/* the two halves of a block's quad are one volume */
		merged = FALSE;
		for (i = 0; i + 6 <= boxes->len && !merged; i += 6) {
			gfloat *b;

			b = &g_array_index(boxes, gfloat, i);
			if (fabsf(b[4] - hi[1]) < 0.01f && lo[0] <= b[3] + 0.01f && b[0] <= hi[0] + 0.01f &&
			    lo[2] <= b[5] + 0.01f && b[2] <= hi[2] + 0.01f) {
				b[0] = MIN(b[0], lo[0]);
				b[2] = MIN(b[2], lo[2]);
				b[3] = MAX(b[3], hi[0]);
				b[5] = MAX(b[5], hi[2]);
				merged = TRUE;
			}
		}
		if (!merged) {
			g_array_append_vals(boxes, lo, 3);
			g_array_append_vals(boxes, hi, 3);
		}
	}
	for (i = 0; i + 6 <= boxes->len && i / 6 < LF_SERVER_COMBAT_MAX_WATER; i += 6) {
		const gfloat *b;
		GVariantDict volume;

		b = &g_array_index(boxes, gfloat, i);
		if (!(b[0] < b[3]) || !(b[2] < b[5]) || !(bottom < b[4]))
			continue;
		g_variant_dict_init(&volume, NULL);
		g_variant_dict_insert(&volume, "box", "(dddddd)", (gdouble)b[0], (gdouble)(bottom - 1.0f),
		                      (gdouble)b[2], (gdouble)b[3], (gdouble)b[4], (gdouble)b[5]);
		g_variant_builder_add_value(&water, g_variant_dict_end(&volume));
	}
	return g_variant_builder_end(&water);
}

static void
add_position(
	GVariantDict *dict,
	const gfloat *at
){
	g_variant_dict_insert(dict, "x", "d", (gdouble)at[0]);
	g_variant_dict_insert(dict, "y", "d", (gdouble)at[1]);
	g_variant_dict_insert(dict, "z", "d", (gdouble)at[2]);
}

/* one plan entry of a living enemy with Daggerfall's numbers (floating a{sv}) */
static GVariant *
foe_entry(
	LfEntity      *entity,
	guint32        id,
	const gdouble *at
){
	const LfMobileEnemy *mobile;
	GVariantDict foe;
	gint armor;

	mobile = lf_enemy_get_definition(LF_ENEMY(entity));
	g_variant_dict_init(&foe, NULL);
	g_variant_dict_insert(&foe, "id", "u", id);
	g_variant_dict_insert(&foe, "name", "s", lf_entity_get_name(entity));
	g_variant_dict_insert(&foe, "mobile", "i", (gint32)lf_enemy_get_mobile_id(LF_ENEMY(entity)));
	g_variant_dict_insert(&foe, "level", "u", (guint32)MAX(lf_entity_get_level(entity), 1));
	g_variant_dict_insert(&foe, "health", "u",
	                      (guint32)CLAMP(lf_entity_get_max_health(entity), 1, 100000));
	g_variant_dict_insert(&foe, "damage-min", "u",
	                      (guint32)CLAMP(mobile != NULL ? mobile->min_damage : 1, 1, 1000));
	g_variant_dict_insert(&foe, "damage-max", "u",
	                      (guint32)CLAMP(mobile != NULL ? MAX(mobile->max_damage,
	                                                          mobile->min_damage) : 2, 1, 1000));
	/* Daggerfall's armor value (lower is better, 0 .. 10ish) as a miss chance */
	armor = mobile != NULL ? CLAMP((10 - mobile->armor_value) * 5, 0, 60) : 0;
	g_variant_dict_insert(&foe, "armor", "u", (guint32)armor);
	g_variant_dict_insert(&foe, "x", "d", at[0]);
	g_variant_dict_insert(&foe, "y", "d", at[1]);
	g_variant_dict_insert(&foe, "z", "d", at[2]);
	g_variant_dict_insert(&foe, "gold", "u", (guint32)MAX(lf_entity_get_gold(entity), 0));
	g_variant_dict_insert_value(&foe, "items", plan_items(lf_entity_get_items(entity)));
	return g_variant_dict_end(&foe);
}

GVariant *
lf_server_session_source_plan_session(LfSession *session)
{
	g_autoptr(GHashTable) ids = NULL;
	GVariantBuilder foes;
	GVariantBuilder doors;
	GVariantBuilder containers;
	GVariantDict plan;
	LfEntityManager *entities;
	LfLootSystem *loot;
	LfActionSystem *actions;
	LfScene *scene;
	gfloat start[3];
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	ids = g_hash_table_new(g_direct_hash, g_direct_equal);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_init(&doors, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_init(&containers, G_VARIANT_TYPE("aa{sv}"));

	/* --- the living enemies, with Daggerfall's numbers --- */
	entities = lf_session_get_entities(session);
	for (i = 0; entities != NULL && i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		gfloat at[3];
		gdouble where[3];
		guint32 id;

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || !LF_IS_ENEMY(entity) || lf_entity_is_dead(entity) ||
		    !take_id(ids, lf_entity_get_load_id(entity), &id))
			continue;
		lf_entity_get_position(entity, at);
		where[0] = (gdouble)at[0];
		where[1] = (gdouble)at[1];
		where[2] = (gdouble)at[2];
		g_variant_builder_add_value(&foes, foe_entry(entity, id, where));
	}

	/* --- the action doors --- */
	scene = lf_world_get_scene(lf_session_get_world(session));
	actions = lf_session_get_action_system(session);
	for (i = 0; scene != NULL && i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		GVariantDict door;
		gfloat at[3];
		guint32 id;

		object = lf_scene_get_object(scene, i);
		if (object == NULL || lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_DOOR ||
		    !take_id(ids, lf_scene_object_get_load_id(object), &id))
			continue;
		lf_scene_object_get_position(object, at);
		g_variant_dict_init(&door, NULL);
		g_variant_dict_insert(&door, "id", "u", id);
		add_position(&door, at);
		g_variant_dict_insert(&door, "open", "b", lf_scene_object_get_open(object));
		/* the door's classic lock level: picks and bashes are the server's */
		g_variant_dict_insert(&door, "lock", "u",
		                      (guint32)(actions != NULL
		                                ? MAX(lf_action_system_get_door_lock(actions, object), 0) : 0));
		g_variant_dict_insert(&door, "locked", "b",
		                      actions != NULL && lf_action_system_get_door_lock(actions, object) > 0);
		/* U17.5: the doorway the closed door fills, for the walk and sight mesh */
		{
			gfloat min[3];
			gfloat max[3];

			if (object_triangles(object, NULL, min, max))
				g_variant_dict_insert(&door, "box", "(dddddd)", (gdouble)min[0], (gdouble)min[1],
				                      (gdouble)min[2], (gdouble)max[0], (gdouble)max[1],
				                      (gdouble)max[2]);
		}
		g_variant_builder_add_value(&doors, g_variant_dict_end(&door));
	}

	/* --- the loot containers (not bodies: the server makes its own) --- */
	loot = lf_session_get_loot(session);
	for (i = 0; loot != NULL && i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container;
		GVariantDict entry;
		gfloat at[3];
		guint32 id;
		const gchar *name;

		container = lf_loot_system_get_container(loot, i);
		if (container == NULL || lf_container_get_entity(container) != NULL ||
		    !take_id(ids, lf_container_get_load_id(container), &id))
			continue;
		lf_container_get_position(container, at);
		name = lf_container_get_name(container);
		g_variant_dict_init(&entry, NULL);
		g_variant_dict_insert(&entry, "id", "u", id);
		g_variant_dict_insert(&entry, "name", "s",
		                      name != NULL && name[0] != '\0' && strlen(name) <= 64 ? name : "loot");
		add_position(&entry, at);
		g_variant_dict_insert_value(&entry, "items", plan_items(lf_container_get_items(container)));
		g_variant_builder_add_value(&containers, g_variant_dict_end(&entry));
	}

	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "foes", g_variant_builder_end(&foes));
	g_variant_dict_insert_value(&plan, "doors", g_variant_builder_end(&doors));
	g_variant_dict_insert_value(&plan, "containers", g_variant_builder_end(&containers));
	/* U17.5: walls and floors for the realm's walk and sight mesh */
	if (scene != NULL) {
		g_variant_dict_insert_value(&plan, "geometry", plan_geometry(scene));
		/* the gaps unit (G2): ladders and water for climbing and swimming */
		g_variant_dict_insert_value(&plan, "ladders", plan_ladders(scene));
		g_variant_dict_insert_value(&plan, "water", plan_water(scene));
	}
	/* G1 (U16.1): where a player may come in: the start and enter markers
	 * (eye height: the feet are checked loosely in height) and the arrival */
	{
		GVariantBuilder entrances;
		LfSceneMarker kinds[2] = { LF_SCENE_MARKER_START, LF_SCENE_MARKER_ENTER };
		guint k;
		guint m;

		g_variant_builder_init(&entrances, G_VARIANT_TYPE("a(ddd)"));
		for (k = 0; scene != NULL && k < G_N_ELEMENTS(kinds); k++) {
			for (m = 0; m < lf_scene_get_marker_count(scene, kinds[k]) && m < 512; m++) {
				gfloat at[3];

				if (lf_scene_get_marker(scene, kinds[k], m, at))
					g_variant_builder_add(&entrances, "(ddd)", (gdouble)at[0], (gdouble)at[1], (gdouble)at[2]);
			}
		}
		lf_session_get_player_position(session, start);
		g_variant_builder_add(&entrances, "(ddd)", (gdouble)start[0], (gdouble)start[1], (gdouble)start[2]);
		g_variant_dict_insert_value(&plan, "entrances", g_variant_builder_end(&entrances));
	}
	/* the dead stand again where the space's arrival puts a player */
	lf_session_get_player_position(session, start);
	g_variant_dict_insert_value(&plan, "spawn",
	                            g_variant_new("(ddd)", (gdouble)start[0], (gdouble)start[1],
	                                          (gdouble)start[2]));
	return g_variant_ref_sink(g_variant_dict_end(&plan));
}

/*
 * plan_exterior:
 * G1: the plan of an exterior room, the session standing outside at the
 * pixel: in the pixel's fixed frame (lf_overworld_get_pixel_frame_origin())
 * its ground as a grid of LF_SERVER_SESSION_SOURCE_HEIGHTS squared
 * heights ("heights"), what the realm needs to roll its encounters
 * ("exterior": the pixel's climate and its location's area) and the
 * arrival as the spawn.  The overworld's foes are the realm's random
 * encounters (LfServerWorld rolls them); nothing else of the pixel runs
 * on the realm.
 */
static GVariant *
plan_exterior(
	LfServerSessionSource *self,
	gint                   x,
	gint                   y
){
	GVariantBuilder heights;
	GVariantDict exterior;
	GVariantDict plan;
	LfOverworld *overworld;
	LfWorld *world;
	gfloat frame[3];
	gfloat rect[4];
	gfloat start[3];
	gfloat step;
	gint climate;
	guint i;
	guint j;

	world = lf_session_get_world(self->session);
	overworld = lf_world_get_overworld(world);
	g_variant_dict_init(&plan, NULL);
	if (overworld == NULL)
		return g_variant_ref_sink(g_variant_dict_end(&plan));
	lf_overworld_load_pending(overworld);
	lf_overworld_get_pixel_frame_origin(overworld, x, y, frame);

	/* the ground, sampled just inside the pixel's edges (the neighbours may not be loaded) */
	step = LF_TERRAIN_SIZE / (gfloat)(LF_SERVER_SESSION_SOURCE_HEIGHTS - 1);
	g_variant_builder_init(&heights, G_VARIANT_TYPE("ad"));
	for (j = 0; j < LF_SERVER_SESSION_SOURCE_HEIGHTS; j++) {
		for (i = 0; i < LF_SERVER_SESSION_SOURCE_HEIGHTS; i++) {
			gfloat ex;
			gfloat ez;
			gfloat height;

			ex = frame[0] + CLAMP((gfloat)i * step, 0.05f, LF_TERRAIN_SIZE - 0.05f);
			ez = frame[2] - CLAMP((gfloat)j * step, 0.05f, LF_TERRAIN_SIZE - 0.05f);
			if (!lf_overworld_get_ground_height(overworld, ex, ez, &height))
				height = frame[1];
			g_variant_builder_add(&heights, "d", (gdouble)(height - frame[1]));
		}
	}
	g_variant_dict_insert_value(&plan, "heights", g_variant_builder_end(&heights));
	/* G1: the walk grid round the buildings, through the gates */
	g_variant_dict_insert_value(&plan, "walk", plan_walk(overworld, x, y, frame, NULL));

	g_variant_dict_init(&exterior, NULL);
	climate = lf_world_get_maps(world) != NULL ? lf_maps_file_get_climate_index(lf_world_get_maps(world), x, y)
	                                          : -1;
	g_variant_dict_insert(&exterior, "climate", "i", (gint32)(climate >= 0 ? climate : LF_CLIMATE_DEFAULT));
	if (lf_overworld_get_pixel_location_rect(overworld, x, y, 2.0f * LF_RMB_TILE_SIDE, rect))
		g_variant_dict_insert(&exterior, "location", "(dddd)", (gdouble)(rect[0] - frame[0]),
		                      (gdouble)(rect[1] - frame[2]), (gdouble)(rect[2] - frame[0]),
		                      (gdouble)(rect[3] - frame[2]));
	g_variant_dict_insert_value(&plan, "exterior", g_variant_dict_end(&exterior));
	g_variant_dict_insert_value(&plan, "foes", g_variant_new_array(G_VARIANT_TYPE_VARDICT, NULL, 0));
	/* the dead stand again where a player arriving at the pixel would */
	if (lf_overworld_get_map_pixel_start(overworld, x, y, start))
		g_variant_dict_insert_value(&plan, "spawn",
		                            g_variant_new("(ddd)", (gdouble)(start[0] - frame[0]),
		                                          (gdouble)(start[1] - frame[1]),
		                                          (gdouble)(start[2] - frame[2])));
	return g_variant_ref_sink(g_variant_dict_end(&plan));
}

/*
 * plan_walk:
 * G1: the exterior's walk grid ("walk"): cells of LF_WALK_GRID_CELL in
 * the pixel's fixed frame; a cell is blocked where a wall of the pixel
 * scene (its static collision: buildings, town walls, fences; a triangle
 * steeper than 60 degrees) stands between knee and head height over the
 * ground there, water where the ground tile is water, open elsewhere.
 * A town's gates are gaps in its walls, so they stay open.
 */
static GVariant *
plan_walk(
	LfOverworld *overworld,
	gint         x,
	gint         y,
	const gfloat *frame,
	guint       *out_blocked
){
	g_autofree guint8 *cells = NULL;
	GVariantDict walk;
	LfScene *scene;
	gfloat origin[3];
	gpointer copy;
	guint size;
	guint blocked;
	guint i;
	guint j;

	size = (guint)ceil((gdouble)LF_TERRAIN_SIZE / LF_WALK_GRID_CELL);
	cells = g_new0(guint8, (gsize)size * size);
	scene = lf_overworld_get_pixel_scene(overworld, x, y);
	if (scene != NULL && lf_overworld_get_pixel_scene_origin(overworld, x, y, origin)) {
		LfCollisionGeometry *geometry;
		const gfloat *vertices;
		guint n_floats;
		guint t;

		geometry = lf_scene_get_collision_geometry(scene);
		vertices = geometry != NULL ? lf_collision_geometry_get_vertices(geometry, &n_floats) : NULL;
		for (t = 0; vertices != NULL && t + 9u <= n_floats; t += 9u) {
			gfloat tri[9];
			gfloat e1[3];
			gfloat e2[3];
			gfloat normal[3];
			gfloat length;
			gfloat low;
			gfloat high;
			gfloat ground;
			guint k;

			/* the scene is anchored at the town's origin: into the pixel's frame */
			for (k = 0; k < 9; k++)
				tri[k] = vertices[t + k] + origin[k % 3] - frame[k % 3];
			for (k = 0; k < 3; k++) {
				e1[k] = tri[3 + k] - tri[k];
				e2[k] = tri[6 + k] - tri[k];
			}
			normal[0] = e1[1] * e2[2] - e1[2] * e2[1];
			normal[1] = e1[2] * e2[0] - e1[0] * e2[2];
			normal[2] = e1[0] * e2[1] - e1[1] * e2[0];
			length = sqrtf(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
			/* floors, roofs and slopes one walks on are no walls */
			if (length < 1e-6f || fabsf(normal[1]) / length > 0.5f)
				continue;
			low = MIN(MIN(tri[1], tri[4]), tri[7]);
			high = MAX(MAX(tri[1], tri[4]), tri[7]);
			if (!lf_overworld_get_ground_height(overworld, frame[0] + (tri[0] + tri[3] + tri[6]) / 3.0f,
			                                    frame[2] + (tri[2] + tri[5] + tri[8]) / 3.0f, &ground))
				continue;
			ground -= frame[1];
			/* a wall a walker runs into: across knee to head height */
			if (high < ground + 0.4f || low > ground + 1.8f)
				continue;
			lf_walk_grid_mark_triangle(cells, size, LF_WALK_GRID_CELL, tri, LF_WALK_GRID_BLOCKED);
		}
	}
	/* water: the ground tile 0 under the cell's middle */
	blocked = 0;
	for (j = 0; j < size; j++) {
		for (i = 0; i < size; i++) {
			guint record;
			guint8 *cell;

			cell = &cells[(gsize)j * size + i];
			if (*cell == LF_WALK_GRID_OPEN &&
			    lf_overworld_get_tile_at(overworld, frame[0] + ((gfloat)i + 0.5f) * (gfloat)LF_WALK_GRID_CELL,
			                             frame[2] - ((gfloat)j + 0.5f) * (gfloat)LF_WALK_GRID_CELL, &record) &&
			    record == 0)
				*cell = LF_WALK_GRID_WATER;
			if (*cell == LF_WALK_GRID_BLOCKED)
				blocked++;
		}
	}
	if (out_blocked != NULL)
		*out_blocked = blocked;
	g_variant_dict_init(&walk, NULL);
	g_variant_dict_insert(&walk, "cell", "d", LF_WALK_GRID_CELL);
	g_variant_dict_insert(&walk, "size", "u", (guint32)size);
	copy = g_steal_pointer(&cells);
	g_variant_dict_insert_value(&walk, "cells", g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, copy,
	                                                                     (gsize)size * size, TRUE, g_free,
	                                                                     copy));
	return g_variant_dict_end(&walk);
}

/* puts the source's session outside at the map pixel (x, y) */
static gboolean
enter_exterior(
	LfServerSessionSource  *self,
	gint                    x,
	gint                    y,
	GError                **error
){
	g_autoptr(GVariant) restored = NULL;
	GVariantDict state;
	LfWorld *world;
	gint at_x;
	gint at_y;

	world = lf_session_get_world(self->session);
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR && lf_world_get_map_pixel(world, &at_x, &at_y) &&
	    at_x == x && at_y == y)
		return TRUE;
	g_variant_dict_init(&state, NULL);
	g_variant_dict_insert(&state, "space", "s", "exterior");
	g_variant_dict_insert(&state, "map-x", "i", (gint32)x);
	g_variant_dict_insert(&state, "map-y", "i", (gint32)y);
	restored = g_variant_ref_sink(g_variant_dict_end(&state));
	return lf_world_restore_state(world, restored, error);
}

/*
 * enter_room:
 * Puts the source's session into a dungeon or building room (the same
 * transitions a saved game uses).  An exterior or a custom interior is
 * not entered: *@entered stays FALSE.
 */
static gboolean
enter_room(
	LfServerSessionSource  *self,
	const gchar            *key,
	LfOnlineSpaceKind      *out_kind,
	gboolean               *entered,
	GError                **error
){
	g_autoptr(GVariant) restored = NULL;
	LfOnlineSpaceKind kind;
	LfCustomDungeon *custom;
	GVariantDict state;
	gint x;
	gint y;

	*entered = FALSE;
	if (!lf_online_room_key_parse(key, &kind, &x, &y)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a room key: %s", key);
		return FALSE;
	}
	*out_kind = kind;
	if (kind == LF_ONLINE_SPACE_EXTERIOR || g_str_has_prefix(key, "interior:custom:"))
		return TRUE;
	/*
	 * M19: "dungeon:X,Y:TAG" registered as a custom dungeon (U19.3's
	 * Oblivion planes, U19.4's super dungeon wings) is built from its
	 * description; the group finder's tags (U19.1) are the dungeon at the
	 * pixel (a delve's layout follows in session_source_build_plan());
	 * any other tag nobody registered (a plane that closed, a wing of a
	 * run that ended) plans nothing and stays the players' own.
	 */
	custom = NULL;
	if (kind == LF_ONLINE_SPACE_DUNGEON && lf_online_room_key_get_instance(key) != NULL) {
		custom = (LfCustomDungeon *)g_hash_table_lookup(self->customs, key);
		if (custom == NULL && !lf_finder_tag_is_finder(lf_online_room_key_get_instance(key)))
			return TRUE;
	}

	g_variant_dict_init(&state, NULL);
	g_variant_dict_insert(&state, "space", "s", kind == LF_ONLINE_SPACE_DUNGEON ? "dungeon"
	                                                                           : "interior");
	g_variant_dict_insert(&state, "map-x", "i", (gint32)x);
	g_variant_dict_insert(&state, "map-y", "i", (gint32)y);
	if (kind == LF_ONLINE_SPACE_INTERIOR) {
		const gchar *building;
		gint bx;
		gint by;
		gint record;

		/* "interior:X,Y:BX,BY:R": the grammar was checked above */
		building = strchr(key + strlen("interior:"), ':');
		if (building == NULL || sscanf(building + 1, "%d,%d:%d", &bx, &by, &record) != 3) {
			g_variant_dict_clear(&state);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a building: %s", key);
			return FALSE;
		}
		g_variant_dict_insert(&state, "block-x", "i", (gint32)bx);
		g_variant_dict_insert(&state, "block-y", "i", (gint32)by);
		g_variant_dict_insert(&state, "record", "i", (gint32)record);
	}
	if (custom != NULL) {
		/* a full reference: the dictionary takes its own */
		g_autoptr(GVariant) plan = lf_custom_dungeon_to_variant(custom);

		g_variant_dict_insert_value(&state, "custom-dungeon", plan);
	}
	g_variant_dict_insert(&state, "has-return", "b", FALSE);
	restored = g_variant_ref_sink(g_variant_dict_end(&state));
	if (!lf_world_restore_state(lf_session_get_world(self->session), restored, error))
		return FALSE;
	*entered = TRUE;
	return TRUE;
}

static GVariant *
session_source_build_plan(
	LfServerRoomSource  *source,
	const gchar         *key,
	GError             **error
){
	LfServerSessionSource *self;
	LfOnlineSpaceKind kind;
	gboolean entered;
	guint32 seed;
	guint size;
	gint x;
	gint y;

	self = LF_SERVER_SESSION_SOURCE(source);
	if (!enter_room(self, key, &kind, &entered, error))
		return NULL;
	x = 0;
	y = 0;
	lf_online_room_key_parse(key, NULL, &x, &y);
	/* G1: an exterior is the realm's: its ground, encounters and spots */
	if (kind == LF_ONLINE_SPACE_EXTERIOR) {
		if (!enter_exterior(self, x, y, error))
			return NULL;
		return plan_exterior(self, x, y);
	}
	/* a custom interior (the large wagon) stays each game's own */
	if (!entered)
		return g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0));
	/* U19.1: a finder delve's room is the delve layout its tag names (the
	 * layout every member's game builds from the same tag) */
	if (kind == LF_ONLINE_SPACE_DUNGEON &&
	    lf_finder_parse_delve_tag(lf_online_room_key_get_instance(key), NULL, NULL, &seed, &size)) {
		g_autofree LfDungeonBlock *layout = NULL;
		const LfDungeonBlock *blocks;
		LfLocation *location;
		LfWorld *world;
		guint n;
		guint built;

		world = lf_session_get_world(self->session);
		/* our own reference: entering the layout replaces the world's */
		location = lf_world_get_location(world);
		if (location != NULL)
			location = lf_location_ref(location);
		if (location == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no dungeon at %d,%d for %s", x, y, key);
			return NULL;
		}
		blocks = lf_location_get_dungeon_blocks(location, &n);
		layout = lf_delve_layout_build(blocks, n, LF_DELVE_LAYOUT_KIND_SUBSET, size, seed, &built, error);
		if (layout == NULL ||
		    !lf_world_enter_dungeon_layout(world, location, layout, built,
		                                   lf_online_room_key_get_instance(key), TRUE, error)) {
			lf_location_unref(location);
			return NULL;
		}
		lf_location_unref(location);
	}
	return lf_server_session_source_plan_session(self->session);
}

/*
 * session_source_describe_room:
 * The crafting world of the server's own install: a dungeon's gather
 * spots are the floors under its foes' spawn points (where the game
 * places its veins, lf-professions.c place_dungeon()), an interior is
 * its building type, an exterior is known by its place only (the game
 * places herbs around the player), a custom interior is unknown.
 */
static GVariant *
session_source_describe_room(
	LfServerCraftingWorld  *world,
	const gchar            *key,
	GError                **error
){
	LfServerSessionSource *self;
	LfOnlineSpaceKind kind;
	GVariantDict description;
	gboolean entered;
	LfWorld *space;
	gint building;

	self = LF_SERVER_SESSION_SOURCE(world);
	if (!enter_room(self, key, &kind, &entered, error))
		return NULL;
	g_variant_dict_init(&description, NULL);
	if (kind == LF_ONLINE_SPACE_EXTERIOR) {
		g_autoptr(GArray) found = NULL;
		GVariantBuilder spots;
		LfOverworld *overworld;
		gint x;
		gint y;
		guint i;

		/* G1 (M18, U13.1): the pixel's gather spots, the game's own placement */
		g_variant_dict_insert(&description, "place", "s", "exterior");
		g_variant_dict_insert(&description, "building", "i", (gint32)-1);
		lf_online_room_key_parse(key, NULL, &x, &y);
		overworld = enter_exterior(self, x, y, NULL)
		            ? lf_world_get_overworld(lf_session_get_world(self->session)) : NULL;
		if (overworld != NULL) {
			lf_overworld_load_pending(overworld);
			found = lf_professions_exterior_spots(overworld, x, y);
			g_variant_builder_init(&spots, G_VARIANT_TYPE("a(ddd)"));
			for (i = 0; i + 3 <= found->len; i += 3)
				g_variant_builder_add(&spots, "(ddd)", (gdouble)g_array_index(found, gfloat, i),
				                      (gdouble)g_array_index(found, gfloat, i + 1),
				                      (gdouble)g_array_index(found, gfloat, i + 2));
			if (found->len > 0)
				g_variant_dict_insert_value(&description, "spots", g_variant_builder_end(&spots));
			else
				g_variant_builder_clear(&spots);
		}
		return g_variant_ref_sink(g_variant_dict_end(&description));
	}
	if (!entered) {
		g_variant_dict_clear(&description);
		return NULL;
	}
	space = lf_session_get_world(self->session);
	if (kind == LF_ONLINE_SPACE_INTERIOR) {
		building = -1;
		if (!lf_world_get_interior(space, NULL, &building))
			building = -1;
		g_variant_dict_insert(&description, "place", "s", "interior");
		g_variant_dict_insert(&description, "building", "i", (gint32)building);
	} else {
		GVariantBuilder spots;
		LfCollisionWorld *collision;
		LfScene *scene;
		guint count;
		guint i;

		scene = lf_world_get_scene(space);
		collision = lf_world_get_collision(space);
		count = scene != NULL ? lf_scene_get_spawn_count(scene) : 0;
		g_variant_builder_init(&spots, G_VARIANT_TYPE("a(ddd)"));
		for (i = 0; i < count; i++) {
			const LfSceneSpawn *spawn;
			gfloat at[3];
			gfloat ground;

			/* the same floor probe as the game's placement */
			spawn = lf_scene_get_spawn(scene, i);
			if (spawn == NULL)
				continue;
			memcpy(at, spawn->position, sizeof(at));
			at[1] += 0.5f;
			if (collision != NULL && lf_collision_world_probe_ground(collision, at, 4.0f, &ground))
				at[1] = ground;
			else
				at[1] -= 0.5f;
			g_variant_builder_add(&spots, "(ddd)", (gdouble)at[0], (gdouble)at[1], (gdouble)at[2]);
		}
		g_variant_dict_insert(&description, "place", "s", "dungeon");
		g_variant_dict_insert(&description, "building", "i", (gint32)-1);
		g_variant_dict_insert_value(&description, "spots", g_variant_builder_end(&spots));
	}
	return g_variant_ref_sink(g_variant_dict_end(&description));
}

static void
lf_server_session_source_crafting_init(LfServerCraftingWorldInterface *iface)
{
	iface->describe_room = session_source_describe_room;
}

static void
lf_server_session_source_iface_init(LfServerRoomSourceInterface *iface)
{
	iface->build_plan = session_source_build_plan;
}

/* ------------------------------------------------------------------ */
/* M18: the estate's authority                                        */

/*
 * session_source_verify_building:
 * The session stands in the town at the building's map pixel (it is
 * taken there when it is elsewhere: the next room plan restores its own
 * space anyway), the building is found by its key among the town's
 * buildings, and the world's facts replace the client's.  A pixel
 * without a town, or a key the town does not have, is refused
 * (%LF_ERROR_NOT_FOUND); what is left is the structural rules' check
 * (a building that is never for sale is still %LF_ERROR_NOT_ALLOWED).
 */
static gboolean
session_source_verify_building(
	LfServerEstateAuthority  *authority,
	const gchar              *account,
	LfServerBuilding         *building,
	GError                  **error
){
	g_autoptr(GPtrArray) buildings = NULL;
	g_autoptr(LfServerEstateRules) rules = NULL;
	LfServerSessionSource *self;
	const LfBuildingInfo *found;
	LfLocation *location;
	LfWorld *world;
	gint x;
	gint y;
	guint i;

	self = LF_SERVER_SESSION_SOURCE(authority);
	world = lf_session_get_world(self->session);
	if (building->map_x < 0 || building->map_x >= 1000 || building->map_y < 0 || building->map_y >= 500) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "that is not a place of this world");
		return FALSE;
	}
	x = -1;
	y = -1;
	lf_world_get_map_pixel(world, &x, &y);
	if (lf_world_get_space(world) != LF_SPACE_EXTERIOR || x != building->map_x || y != building->map_y) {
		g_autoptr(GError) local = NULL;

		if (!lf_world_teleport_map_pixel(world, building->map_x, building->map_y, LF_ARRIVAL_ORIGIN,
		                                 &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no town there: %s",
			            local->message);
			return FALSE;
		}
	}
	location = lf_world_get_location(world);
	if (location == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no town there");
		return FALSE;
	}
	found = NULL;
	buildings = lf_online_estate_town_buildings(self->session);
	for (i = 0; i < buildings->len && found == NULL; i++) {
		const LfBuildingInfo *info;

		info = (const LfBuildingInfo *)g_ptr_array_index(buildings, i);
		if (info != NULL && info->key == building->building_key)
			found = info;
	}
	if (found == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the town has no such building");
		return FALSE;
	}
	/* the world's facts win; the name is the world's when it has one */
	building->building_type = (gint)found->building_type;
	building->quality = found->quality;
	building->region = (gint)lf_location_get_region_index(location);
	building->town_type = (gint)lf_location_get_summary(location)->location_type;
	if (found->name != NULL && found->name[0] != '\0' && g_utf8_validate(found->name, -1, NULL) &&
	    strlen(found->name) <= 64) {
		g_free(building->name);
		building->name = g_strdup(found->name);
	}
	rules = lf_server_estate_rules_new();
	return lf_server_estate_authority_verify_building(LF_SERVER_ESTATE_AUTHORITY(rules), account,
	                                                  building, error);
}

static void
lf_server_session_source_estate_init(LfServerEstateAuthorityInterface *iface)
{
	iface->verify_building = session_source_verify_building;
}

static void
lf_server_session_source_dispose(GObject *object)
{
	g_clear_pointer(&LF_SERVER_SESSION_SOURCE(object)->customs, g_hash_table_unref);
	g_clear_object(&LF_SERVER_SESSION_SOURCE(object)->session);
	G_OBJECT_CLASS(lf_server_session_source_parent_class)->dispose(object);
}

static void
lf_server_session_source_class_init(LfServerSessionSourceClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_server_session_source_dispose;
}

static void
lf_server_session_source_init(LfServerSessionSource *self)
{
	self->customs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                      (GDestroyNotify)lf_custom_dungeon_unref);
}

LfMapsFile *
lf_server_session_source_get_maps(LfServerSessionSource *self)
{
	g_return_val_if_fail(LF_IS_SERVER_SESSION_SOURCE(self), NULL);
	return lf_world_get_maps(lf_session_get_world(self->session));
}

GVariant *
lf_server_session_source_roll_item(
	LfServerSessionSource *self,
	gint                   tier,
	gint                   level,
	guint64                seed
){
	g_autoptr(LfItem) item = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfItemCollection) one = NULL;
	LfItemTemplateTable *templates;
	LfItemGroup group;
	LfGear *gear;
	gint count;

	g_return_val_if_fail(LF_IS_SERVER_SESSION_SOURCE(self), NULL);

	templates = lf_session_get_item_templates(self->session);
	if (templates == NULL)
		return NULL;
	random = lf_random_new(seed);
	group = lf_random_range(random, 0, 2) == 0 ? LF_ITEM_GROUP_WEAPONS : LF_ITEM_GROUP_ARMOR;
	count = (gint)lf_item_template_table_get_group_count(templates, group);
	if (count <= 0)
		return NULL;
	item = lf_item_new(templates, group, lf_random_range(random, 0, count), NULL);
	if (item == NULL)
		return NULL;
	gear = lf_gear_get_for_session(self->session);
	if (gear != NULL && lf_gear_is_eligible(gear, item))
		lf_gear_apply_tier(gear, item, (LfItemTier)tier, MAX(level, 1), random);
	one = lf_item_collection_new();
	lf_item_collection_add(one, item);
	return plan_items(one);
}

GVariant *
lf_server_session_source_make_foe(
	LfServerSessionSource *self,
	gint                   mobile,
	guint                  level,
	guint32                id,
	const gdouble         *at
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfEnemy) held = NULL;
	LfEntityManager *entities;
	LfPlayer *player;
	LfEnemy *enemy;
	GVariantDict dict;
	GVariant *entry;
	gfloat feet[3];
	gint saved;

	g_return_val_if_fail(LF_IS_SERVER_SESSION_SOURCE(self), NULL);
	g_return_val_if_fail(at != NULL, NULL);

	entities = lf_session_get_entities(self->session);
	if (entities == NULL || id == 0)
		return NULL;
	/*
	 * The session's own spawn of the mobile (its equipment and spells, a
	 * humanoid at the player's level): the session's player stands in for
	 * the realm's for the moment, and the foe leaves the session at once.
	 */
	player = lf_session_get_player(self->session);
	saved = player != NULL ? lf_entity_get_level(LF_ENTITY(player)) : 1;
	if (player != NULL)
		lf_entity_set_level(LF_ENTITY(player), (gint)CLAMP(level, 1u, 100u));
	lf_session_get_player_position(self->session, feet);
	enemy = lf_entity_manager_spawn_enemy(entities, mobile, feet, &error);
	if (player != NULL)
		lf_entity_set_level(LF_ENTITY(player), saved);
	if (enemy == NULL) {
		g_debug("online server: no encounter of mobile %d: %s", mobile, error->message);
		return NULL;
	}
	held = (LfEnemy *)g_object_ref(enemy);
	lf_entity_manager_remove(entities, LF_ENTITY(enemy));
	entry = g_variant_ref_sink(foe_entry(LF_ENTITY(held), id, at));
	g_variant_dict_init(&dict, entry);
	g_variant_unref(entry);
	g_variant_dict_insert(&dict, "transient", "b", TRUE);
	return g_variant_dict_end(&dict);
}

/* lf_server_world_set_foe_maker()'s callback on a source */
GVariant *
lf_server_session_source_foe_maker(
	gint           mobile,
	guint          level,
	guint32        id,
	const gdouble *at,
	gpointer       user_data
){
	return lf_server_session_source_make_foe(LF_SERVER_SESSION_SOURCE(user_data), mobile, level, id, at);
}

LfServerSessionSource *
lf_server_session_source_new(LfSession *session)
{
	LfServerSessionSource *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfServerSessionSource *)g_object_new(LF_TYPE_SERVER_SESSION_SOURCE, NULL);
	self->session = (LfSession *)g_object_ref(session);
	return self;
}

LfServerSessionSource *
lf_server_session_source_new_for_arena2(
	const gchar  *arena2,
	GError      **error
){
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;

	g_return_val_if_fail(arena2 != NULL, NULL);

	if (!g_file_test(arena2, G_FILE_TEST_IS_DIR)) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "arena2 %s is no directory", arena2);
		return NULL;
	}
	/* the smallest world: the server reads spaces, it never draws them */
	config = lf_config_new();
	/* it never saves: an autosave would land in the server user's data */
	g_object_set(config, "world-view-distance", 1, "saves-autosave", FALSE,
	             "saves-autosave-on-transition", FALSE, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, error);
	if (session == NULL)
		return NULL;
	options = lf_new_game_options_new_from_config(config);
	if (!lf_new_game_start(session, options, error))
		return NULL;
	return lf_server_session_source_new(session);
}

LfSession *
lf_server_session_source_get_session(LfServerSessionSource *self)
{
	g_return_val_if_fail(LF_IS_SERVER_SESSION_SOURCE(self), NULL);
	return self->session;
}

gboolean
lf_server_session_source_add_custom_dungeon(
	LfServerSessionSource  *self,
	const gchar            *key,
	LfCustomDungeon        *dungeon,
	GError                **error
){
	LfOnlineSpaceKind kind;
	g_autofree gchar *expected = NULL;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_SERVER_SESSION_SOURCE(self), FALSE);
	g_return_val_if_fail(key != NULL && dungeon != NULL, FALSE);

	if (!lf_online_room_key_parse(key, &kind, &x, &y) || kind != LF_ONLINE_SPACE_DUNGEON) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a dungeon room key: %s", key);
		return FALSE;
	}
	/* the key a player's game makes of the dungeon (lf_world_get_space_key()) */
	expected = g_strdup_printf("dungeon:%d,%d:%s", x, y, lf_custom_dungeon_get_tag(dungeon));
	if (g_strcmp0(expected, key) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the room %s is not %s", key, expected);
		return FALSE;
	}
	if (!lf_custom_dungeon_validate(dungeon, lf_world_get_blocks(lf_session_get_world(self->session)), error))
		return FALSE;
	g_hash_table_replace(self->customs, g_strdup(key), lf_custom_dungeon_ref(dungeon));
	return TRUE;
}

gboolean
lf_server_session_source_remove_custom_dungeon(
	LfServerSessionSource *self,
	const gchar           *key
){
	g_return_val_if_fail(LF_IS_SERVER_SESSION_SOURCE(self), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	return g_hash_table_remove(self->customs, key);
}

gint
lf_server_session_source_guild_travel(
	GVariant        *guilds,
	gint             region,
	LfTravelOptions *options,
	gint             minutes,
	gpointer         user_data
){
	LfServerSessionSource *self;
	LfFactionTable *factions;
	LfGuildManager *manager;
	GVariantIter iter;
	const gchar *name;
	const gchar *title;
	guint32 rank;

	self = LF_SERVER_SESSION_SOURCE(user_data);
	factions = lf_session_get_factions(self->session);
	manager = lf_session_get_guilds(self->session);
	if (guilds == NULL || factions == NULL || manager == NULL)
		return minutes;
	/*
	 * Each guild by its faction's name, made fresh with the realm
	 * character's rank (the session's own guilds stay untouched): the
	 * benefits the game's travel takes (lf-travel.c guild_benefits()).
	 */
	g_variant_iter_init(&iter, guilds);
	while (g_variant_iter_next(&iter, "(&su&s)", &name, &rank, &title)) {
		g_autoptr(LfGuild) guild = NULL;
		const LfFactionData *data;
		LfGuild *shape;
		gint faction;

		faction = lf_faction_table_find(factions, name);
		shape = faction >= 0 ? lf_guild_manager_get_guild(manager, faction) : NULL;
		if (shape == NULL)
			continue;
		guild = lf_guild_new(lf_guild_get_kind(shape), lf_guild_get_faction_id(shape));
		data = lf_faction_table_get_faction(factions, lf_guild_get_faction_id(shape));
		if (data != NULL)
			lf_guild_set_region(guild, data->region);
		lf_guild_set_membership(guild, (gint)MIN(rank, 9u), 0);
		if (options != NULL) {
			if (lf_guild_free_ship_travel(guild))
				options->has_ship = TRUE;
			if (lf_guild_get_kind(guild) == LF_GUILD_KIND_KNIGHTLY_ORDER &&
			    lf_guild_free_tavern_rooms(guild, region))
				options->free_tavern_rooms = TRUE;
		}
		if (minutes >= 0)
			minutes = lf_guild_fast_travel(guild, minutes);
	}
	return minutes;
}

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
 */

#include "librefall.h"

#include <stdio.h>
#include <string.h>

struct _LfServerSessionSource {
	GObject     parent_instance;
	LfSession  *session;
	GHashTable *customs;     /* room key -> LfCustomDungeon (ref) */
};

static void lf_server_session_source_iface_init(LfServerRoomSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfServerSessionSource, lf_server_session_source, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_SERVER_ROOM_SOURCE, lf_server_session_source_iface_init))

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
		LfItem *item;
		const gchar *name;

		item = lf_item_collection_get_item(items, i);
		state = g_variant_ref_sink(lf_item_save_state(item));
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

static void
add_position(
	GVariantDict *dict,
	const gfloat *at
){
	g_variant_dict_insert(dict, "x", "d", (gdouble)at[0]);
	g_variant_dict_insert(dict, "y", "d", (gdouble)at[1]);
	g_variant_dict_insert(dict, "z", "d", (gdouble)at[2]);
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
		const LfMobileEnemy *mobile;
		GVariantDict foe;
		gfloat at[3];
		guint32 id;
		gint armor;

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || !LF_IS_ENEMY(entity) || lf_entity_is_dead(entity) ||
		    !take_id(ids, lf_entity_get_load_id(entity), &id))
			continue;
		mobile = lf_enemy_get_definition(LF_ENEMY(entity));
		lf_entity_get_position(entity, at);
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
		add_position(&foe, at);
		g_variant_dict_insert(&foe, "gold", "u", (guint32)MAX(lf_entity_get_gold(entity), 0));
		g_variant_dict_insert_value(&foe, "items", plan_items(lf_entity_get_items(entity)));
		g_variant_builder_add_value(&foes, g_variant_dict_end(&foe));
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
	/* the dead stand again where the space's arrival puts a player */
	lf_session_get_player_position(session, start);
	g_variant_dict_insert_value(&plan, "spawn",
	                            g_variant_new("(ddd)", (gdouble)start[0], (gdouble)start[1],
	                                          (gdouble)start[2]));
	return g_variant_ref_sink(g_variant_dict_end(&plan));
}

static GVariant *
session_source_build_plan(
	LfServerRoomSource  *source,
	const gchar         *key,
	GError             **error
){
	LfServerSessionSource *self;
	LfOnlineSpaceKind kind;
	LfCustomDungeon *custom;
	GVariantDict state;
	gint x;
	gint y;

	self = LF_SERVER_SESSION_SOURCE(source);
	if (!lf_online_room_key_parse(key, &kind, &x, &y)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a room key: %s", key);
		return NULL;
	}
	/* the overworld's foes are each game's own encounters */
	if (kind == LF_ONLINE_SPACE_EXTERIOR || g_str_has_prefix(key, "interior:custom:"))
		return g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0));
	/* M19 (U19.4): a tagged dungeon is a custom dungeon; one nobody registered is empty */
	custom = NULL;
	if (kind == LF_ONLINE_SPACE_DUNGEON && strchr(key + strlen("dungeon:"), ':') != NULL) {
		custom = (LfCustomDungeon *)g_hash_table_lookup(self->customs, key);
		if (custom == NULL)
			return g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0));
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
			return NULL;
		}
		g_variant_dict_insert(&state, "block-x", "i", (gint32)bx);
		g_variant_dict_insert(&state, "block-y", "i", (gint32)by);
		g_variant_dict_insert(&state, "record", "i", (gint32)record);
	}
	if (custom != NULL)
		g_variant_dict_insert_value(&state, "custom-dungeon", lf_custom_dungeon_to_variant(custom));
	g_variant_dict_insert(&state, "has-return", "b", FALSE);
	if (!lf_world_restore_state(lf_session_get_world(self->session), g_variant_dict_end(&state),
	                            error))
		return NULL;
	return lf_server_session_source_plan_session(self->session);
}

static void
lf_server_session_source_iface_init(LfServerRoomSourceInterface *iface)
{
	iface->build_plan = session_source_build_plan;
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

gboolean
lf_server_session_source_add_custom_dungeon(
	LfServerSessionSource *self,
	const gchar           *key,
	LfCustomDungeon       *dungeon
){
	LfOnlineSpaceKind kind;

	g_return_val_if_fail(LF_IS_SERVER_SESSION_SOURCE(self), FALSE);
	g_return_val_if_fail(dungeon != NULL, FALSE);

	if (!lf_online_room_key_parse(key, &kind, NULL, NULL) || kind != LF_ONLINE_SPACE_DUNGEON ||
	    strchr(key + strlen("dungeon:"), ':') == NULL)
		return FALSE;
	g_hash_table_insert(self->customs, g_strdup(key), lf_custom_dungeon_ref(dungeon));
	return TRUE;
}

gboolean
lf_server_session_source_remove_custom_dungeon(
	LfServerSessionSource *self,
	const gchar           *key
){
	g_return_val_if_fail(LF_IS_SERVER_SESSION_SOURCE(self), FALSE);
	return key != NULL && g_hash_table_remove(self->customs, key);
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

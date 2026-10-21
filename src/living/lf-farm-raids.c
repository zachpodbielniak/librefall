/*
 * lf-farm-raids.c - a raid or a recruiting visit on entering a farm
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.3). Re-derived from the described behaviour of a farm visit:
 * a criminal is recruited, anyone else defends a roll that can be
 * bandits, orcs or a giant, and a lost fight shuts that farm's doors.
 * Town raids are LfLiving's and are not touched. No mod number is used.
 * The party sizes, the classic mobile ids and the save key are ours.
 *
 * The object lives on the session (qdata "lf-farm-raids"), the same way
 * LfLiving does, so the session struct does not grow. Hooks:
 *   location-enter   a farm rolls a visit (or remembers a shut farm)
 *   location-exit    a hostile party still alive shuts the farm
 *   player-died      the same, while the player is still inside
 *   building-locked  a shut farm's doors stay shut
 *   new-game         no farm is shut
 *
 * See docs/living/farm-raids.org.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"

#include <string.h>

#define FARM_RAIDS_DATA_KEY "lf-farm-raids"
#define FARM_RAIDS_OWNER    "farm-raids"
/* own stream, so a visit does not move the session's rolls */
#define FARM_RAIDS_STREAM   (G_GUINT64_CONSTANT(0x5a17f00d))

struct _LfFarmRaids {
	GObject          parent_instance;

	LfSession       *session;        /* weak */
	LfHookBus       *hooks;          /* owned */
	gchar           *owner;
	GHashTable      *destroyed;      /* "region:x:y" (owned) */
	GArray          *members;        /* guint64 load ids of the open visit */
	LfRandom        *random;         /* owned */
	gboolean         inside;
	gboolean         hostile_visit;
	gchar           *key;            /* the farm currently entered */
	LfFarmVisitKind  last_kind;
};

G_DEFINE_FINAL_TYPE(LfFarmRaids, lf_farm_raids, G_TYPE_OBJECT)

static gboolean
option_on(LfFarmRaids *self)
{
	gboolean on;

	on = FALSE;
	if (self->session == NULL || lf_session_get_config(self->session) == NULL)
		return FALSE;
	g_object_get(lf_session_get_config(self->session), "living-farm-raids", &on, NULL);
	return on;
}

static gchar *
farm_key(
	const gchar *region,
	gint         x,
	gint         y
){
	return g_strdup_printf("%s:%d:%d", region != NULL ? region : "", x, y);
}

/* a hostile member still standing: the visit is lost */
static gboolean
any_member_alive(LfFarmRaids *self)
{
	LfEntityManager *entities;
	guint i;

	if (self->session == NULL)
		return FALSE;
	entities = lf_session_get_entities(self->session);
	if (entities == NULL)
		return FALSE;
	for (i = 0; i < self->members->len; i++) {
		LfEntity *entity;

		entity = lf_entity_manager_find(entities, g_array_index(self->members, guint64, i));
		if (entity != NULL && !lf_entity_is_dead(entity))
			return TRUE;
	}
	return FALSE;
}

/*
 * resolve_visit:
 * The player left, or died, during an open visit. A hostile party that
 * still has a living member shuts the farm. A second resolve sees no
 * members and does not shut it again.
 */
static void
resolve_visit(LfFarmRaids *self)
{
	if (!self->inside)
		return;
	if (self->hostile_visit && self->members->len > 0 && any_member_alive(self) &&
	    self->key != NULL && !g_hash_table_contains(self->destroyed, self->key))
		g_hash_table_add(self->destroyed, g_strdup(self->key));
	g_array_set_size(self->members, 0);
	self->hostile_visit = FALSE;
}

static void
spawn_member(
	LfFarmRaids *self,
	gint         mobile_id,
	gboolean     hostile,
	const gfloat *feet
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;
	guint64 load_id;

	if (self->session == NULL || lf_session_get_entities(self->session) == NULL)
		return;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(self->session), mobile_id, feet,
	                                      &error);
	if (enemy == NULL) {
		g_debug("farm raids: mobile %d did not spawn: %s", mobile_id,
		        error != NULL ? error->message : "unknown");
		return;
	}
	lf_enemy_set_hostile(enemy, hostile);
	load_id = lf_entity_get_load_id(LF_ENTITY(enemy));
	g_array_append_val(self->members, load_id);
}

static gint
newcomer_id(LfFarmRaids *self)
{
	if (self->session == NULL || lf_session_get_tables(self->session) == NULL)
		return -1;
	return lf_enemy_expansion_newcomer_id(lf_session_get_tables(self->session));
}

static gboolean
newcomer_in_catalog(
	LfFarmRaids *self,
	gint         id
){
	LfEnemyCatalog *catalog;

	if (id < 0 || self->session == NULL)
		return FALSE;
	catalog = lf_session_get_enemies(self->session);
	return catalog != NULL && lf_enemy_catalog_lookup(catalog, id) != NULL;
}

/* ------------------------------------------------------------------ */
/* Hooks                                                                */

static gboolean
on_location_enter(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFarmRaids *self;
	LfWorld *world;
	LfLocation *location;
	const gchar *type;
	const gchar *region;
	gboolean criminal;
	gboolean expansion;
	gint defend;
	gint x;
	gint y;
	gint region_index;
	gint nid;

	self = LF_FARM_RAIDS(user_data);
	if (!option_on(self))
		return FALSE;

	/* the event carries the type when the emitter set it; a test emits
	 * the same fields the overworld does, and a fixture map has no farm */
	type = lf_hook_event_get_string(event, "location-type");
	if (type == NULL && self->session != NULL) {
		world = lf_session_get_world(self->session);
		location = world != NULL ? lf_world_get_location(world) : NULL;
		if (location != NULL)
			type = lf_enum_to_nick(LF_TYPE_LOCATION_TYPE,
			                       (gint)lf_location_get_summary(location)->location_type);
	}
	if (g_strcmp0(type, "home-farms") != 0)
		return FALSE;

	region = lf_hook_event_get_string(event, "region-name");
	if (region == NULL)
		region = "";
	x = (gint)lf_hook_event_get_int(event, "map-x", 0);
	y = (gint)lf_hook_event_get_int(event, "map-y", 0);
	region_index = (gint)lf_hook_event_get_int(event, "region-index", 0);
	criminal = FALSE;
	if (self->session != NULL && lf_session_get_crime(self->session) != NULL &&
	    lf_crime_system_get_legal_reputation(lf_session_get_crime(self->session), region_index) < 0)
		criminal = TRUE;
	defend = lf_random_range(self->random, 0, 3);
	expansion = FALSE;
	if (!criminal) {
		nid = newcomer_id(self);
		if (newcomer_in_catalog(self, nid) && lf_random_range(self->random, 0, 4) == 0)
			expansion = TRUE;
	}
	lf_farm_raids_begin(self, region, region_index, x, y, criminal, defend, expansion);
	return FALSE;
}

static gboolean
on_location_exit(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFarmRaids *self;

	(void)event;
	self = LF_FARM_RAIDS(user_data);
	resolve_visit(self);
	self->inside = FALSE;
	return FALSE;
}

static gboolean
on_player_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFarmRaids *self;

	(void)event;
	self = LF_FARM_RAIDS(user_data);
	/* still inside: the doors stay shut if the raid was lost */
	resolve_visit(self);
	return FALSE;
}

static gboolean
on_building_locked(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFarmRaids *self;

	self = LF_FARM_RAIDS(user_data);
	if (!option_on(self) || !self->inside || self->key == NULL)
		return FALSE;
	if (g_hash_table_contains(self->destroyed, self->key))
		lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFarmRaids *self;

	(void)event;
	self = LF_FARM_RAIDS(user_data);
	g_hash_table_remove_all(self->destroyed);
	g_array_set_size(self->members, 0);
	self->inside = FALSE;
	self->hostile_visit = FALSE;
	self->last_kind = LF_FARM_VISIT_NONE;
	g_clear_pointer(&self->key, g_free);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Save                                                                 */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_farm_raids_save_state(LF_FARM_RAIDS(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	return lf_farm_raids_restore_state(LF_FARM_RAIDS(user_data), state, error);
}

/* ------------------------------------------------------------------ */
/* Type                                                                 */

static void
lf_farm_raids_dispose(GObject *object)
{
	LfFarmRaids *self;

	self = LF_FARM_RAIDS(object);
	if (self->hooks != NULL && self->owner != NULL)
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_farm_raids_parent_class)->dispose(object);
}

static void
lf_farm_raids_finalize(GObject *object)
{
	LfFarmRaids *self;

	self = LF_FARM_RAIDS(object);
	g_free(self->owner);
	g_free(self->key);
	g_clear_pointer(&self->destroyed, g_hash_table_unref);
	g_clear_pointer(&self->members, g_array_unref);
	g_clear_object(&self->random);
	G_OBJECT_CLASS(lf_farm_raids_parent_class)->finalize(object);
}

static void
lf_farm_raids_class_init(LfFarmRaidsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_farm_raids_dispose;
	object_class->finalize = lf_farm_raids_finalize;
}

static void
lf_farm_raids_init(LfFarmRaids *self)
{
	self->destroyed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->members = g_array_new(FALSE, FALSE, sizeof(guint64));
	self->random = lf_random_new(1);
	self->last_kind = LF_FARM_VISIT_NONE;
}

/* ------------------------------------------------------------------ */
/* Public                                                               */

gboolean
lf_farm_raids_ensure_catalog(
	LfConfig        *config,
	LfTables        *tables,
	LfEnemyCatalog **catalog,
	GError         **error
){
	gboolean on;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);
	g_return_val_if_fail(catalog != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	on = FALSE;
	g_object_get(config, "living-farm-raids", &on, NULL);
	if (!on || *catalog != NULL)
		return TRUE;
	if (!LF_IS_TABLES(tables)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "living.farm-raids: no enemy tables");
		return FALSE;
	}
	*catalog = lf_enemy_catalog_new(tables, NULL, NULL, error);
	return *catalog != NULL;
}

gboolean
lf_farm_raids_begin(
	LfFarmRaids *self,
	const gchar *region,
	gint         region_index,
	gint         x,
	gint         y,
	gboolean     criminal,
	gint         defend_roll,
	gboolean     expansion_member
){
	gfloat feet[3];
	gint ids[3];
	gint extra;
	guint count;
	guint i;
	gboolean hostile;

	g_return_val_if_fail(LF_IS_FARM_RAIDS(self), FALSE);
	(void)region_index;

	if (!option_on(self) || region == NULL)
		return FALSE;

	g_free(self->key);
	self->key = farm_key(region, x, y);
	self->inside = TRUE;
	g_array_set_size(self->members, 0);
	self->hostile_visit = FALSE;
	if (g_hash_table_contains(self->destroyed, self->key)) {
		self->last_kind = LF_FARM_VISIT_NONE;
		return FALSE;
	}

	feet[0] = 0.0f;
	feet[1] = 0.0f;
	feet[2] = 0.0f;
	if (self->session != NULL && lf_session_get_player(self->session) != NULL)
		lf_entity_get_position(LF_ENTITY(lf_session_get_player(self->session)), feet);

	hostile = !criminal;
	count = 3;
	ids[0] = LF_FARM_RAID_THIEF;
	ids[1] = LF_FARM_RAID_THIEF;
	ids[2] = LF_FARM_RAID_THIEF;
	self->last_kind = LF_FARM_VISIT_RECRUIT;
	if (hostile) {
		if (defend_roll == 1) {
			count = 2;
			ids[0] = LF_FARM_RAID_ORC;
			ids[1] = LF_FARM_RAID_ORC;
			self->last_kind = LF_FARM_VISIT_ORCS;
		} else if (defend_roll == 2) {
			count = 1;
			ids[0] = LF_FARM_RAID_GIANT;
			self->last_kind = LF_FARM_VISIT_GIANT;
		} else {
			self->last_kind = LF_FARM_VISIT_BANDITS;
		}
		extra = newcomer_id(self);
		if (expansion_member && newcomer_in_catalog(self, extra))
			ids[count - 1] = extra;
	}
	self->hostile_visit = hostile;
	for (i = 0; i < count; i++)
		spawn_member(self, ids[i], hostile, feet);
	return TRUE;
}

gboolean
lf_farm_raids_is_destroyed(
	LfFarmRaids *self,
	const gchar *region,
	gint         x,
	gint         y
){
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_FARM_RAIDS(self), FALSE);

	key = farm_key(region, x, y);
	return g_hash_table_contains(self->destroyed, key);
}

LfFarmVisitKind
lf_farm_raids_get_last_kind(LfFarmRaids *self)
{
	g_return_val_if_fail(LF_IS_FARM_RAIDS(self), LF_FARM_VISIT_NONE);

	return self->last_kind;
}

guint
lf_farm_raids_get_member_count(LfFarmRaids *self)
{
	g_return_val_if_fail(LF_IS_FARM_RAIDS(self), 0);

	return self->members->len;
}

guint64
lf_farm_raids_get_member(
	LfFarmRaids *self,
	guint        index
){
	g_return_val_if_fail(LF_IS_FARM_RAIDS(self), 0);

	if (index >= self->members->len)
		return 0;
	return g_array_index(self->members, guint64, index);
}

GVariant *
lf_farm_raids_save_state(LfFarmRaids *self)
{
	GVariantBuilder root;
	GVariantBuilder destroyed;
	GHashTableIter iter;
	gpointer key;

	g_return_val_if_fail(LF_IS_FARM_RAIDS(self), NULL);

	g_variant_builder_init(&destroyed, G_VARIANT_TYPE_STRING_ARRAY);
	g_hash_table_iter_init(&iter, self->destroyed);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_variant_builder_add(&destroyed, "s", (const gchar *)key);
	g_variant_builder_init(&root, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&root, "{sv}", "destroyed", g_variant_builder_end(&destroyed));
	return g_variant_ref_sink(g_variant_builder_end(&root));
}

gboolean
lf_farm_raids_restore_state(
	LfFarmRaids *self,
	GVariant    *state,
	GError     **error
){
	g_autoptr(GVariant) destroyed = NULL;
	g_autoptr(GHashTable) next = NULL;
	GVariantIter iter;
	const gchar *key;

	g_return_val_if_fail(LF_IS_FARM_RAIDS(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "farms: state is not a mapping");
		return FALSE;
	}
	destroyed = g_variant_lookup_value(state, "destroyed", NULL);
	next = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	if (destroyed == NULL) {
		g_hash_table_unref(self->destroyed);
		self->destroyed = (GHashTable *)g_steal_pointer(&next);
		return TRUE;
	}
	if (!g_variant_is_of_type(destroyed, G_VARIANT_TYPE_STRING_ARRAY)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "farms: \"destroyed\" must be a list of strings");
		return FALSE;
	}
	g_variant_iter_init(&iter, destroyed);
	while (g_variant_iter_next(&iter, "&s", &key)) {
		if (key != NULL)
			g_hash_table_add(next, g_strdup(key));
	}
	g_hash_table_unref(self->destroyed);
	self->destroyed = (GHashTable *)g_steal_pointer(&next);
	return TRUE;
}

LfFarmRaids *
lf_farm_raids_attach(LfSession *session)
{
	LfFarmRaids *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_farm_raids_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfFarmRaids *)g_object_new(LF_TYPE_FARM_RAIDS, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), FARM_RAIDS_DATA_KEY, self, g_object_unref);
	lf_random_reseed(self->random, (guint64)lf_session_get_seed(session) ^ FARM_RAIDS_STREAM);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", FARM_RAIDS_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOCATION_ENTER, self->owner,
		                         on_location_enter, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOCATION_EXIT, self->owner,
		                         on_location_exit, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_PLAYER_DIED, self->owner,
		                         on_player_died, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_BUILDING_LOCKED, self->owner,
		                         on_building_locked, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner,
		                         on_new_game, self, NULL, 0);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_FARM_RAIDS_SAVE_SECTION, LF_SAVE_VERSION_FARMS,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfFarmRaids *
lf_farm_raids_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfFarmRaids *)g_object_get_data(G_OBJECT(session), FARM_RAIDS_DATA_KEY);
}

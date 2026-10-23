/*
 * lf-entity-manager.c - the entities of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Spawning ports Daggerfall Unity's RDBLayout (MIT): AddFixedRDBEnemy
 * (the low byte of the marker's mobile id, 99 none, the gender flags of
 * humanoids), AddRandomRDBEnemyClassic (the dungeon's 256 slots drawn
 * from its location id, a marker's flags naming its slot) or, with
 * `enhancements.alternate-random-enemy-selection`, AddRandomRDBEnemy
 * (the dungeon type's list, the water list below the water surface) and
 * AddEnemy (aquatic enemies only in water, walkers put on the ground).
 * Per-space persistence follows the scene cache of SaveLoadManager: the
 * records of a space left are kept by load id and applied when it is
 * entered again.  Trap and fall damage port DaggerfallAction
 * DrainHealth21 / DrainHealth and the player's fall damage.
 *
 * Portions ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop); see docs/licenses.org
 * and docs/entity/manager.org.
 */

#include "librefall.h"
#include "entity/lf-entity-private.h"

#include <math.h>
#include <string.h>

/* RDB fixed enemy markers with this mobile id place nothing */
#define FIXED_ENEMY_NONE (99)

/* humanoid gender flags of RDB markers (DFU DFBlock.EnemyGenders) */
#define MARKER_FEMALE (1)
#define MARKER_MALE   (2)

/* DFU AddEnemy applies the gender flag above this mobile id */
#define GENDERED_FIRST_ID (43)

/* how far below a marker walkers look for the floor */
#define GROUND_PROBE_DROP (8.0f)

/* LfEntityManager.wild_table outside the spawning of a streamed pixel */
#define NOT_WILD (-2)

/* the owner tag of the manager's hook handlers */
#define HOOK_OWNER "entity-manager"

struct _LfEntityManager {
	GObject           parent_instance;

	LfConfig         *config;      /* owned */
	LfHookBus        *hooks;       /* owned */
	LfWorld          *world;       /* weak */
	LfCollisionWorld *collision;   /* owned, nullable */
	LfEnemyCatalog   *catalog;     /* owned, nullable */
	LfRandom         *random;      /* owned */
	LfPlayer         *player;      /* owned, nullable */
	LfItemTemplateTable *templates; /* owned, nullable: remembered inventories */
	GPtrArray        *entities;    /* LfEntity (owned), active space */

	/* per-space records: space key -> GVariant a{sv} (load id string ->
	 * lf_entity_save_state()); the active space's are refreshed when it
	 * is left or saved */
	GHashTable       *spaces;
	gchar            *space_key;   /* the space whose entities are active, NULL none */
	guint64           next_dynamic_id;
	LfEntitySpawnFilter spawn_filter;   /* the gaps unit: may change a marker's enemy */
	gpointer          spawn_filter_data;
	gulong            space_handler;
	guint             landed_hook;
	guint             action_hook;
	GHashTable       *hurt21;      /* load id -> GUINT_TO_POINTER(activations) */

	/* classic's per-dungeon random enemy slots, for the dungeon (location
	 * id), dungeon type and player level they were drawn for */
	gboolean          slots_valid;
	gboolean          tables_valid;   /* enemy packs: the dungeon whose tables are selected */
	guint32           tables_unknown2;
	gint              tables_region;
	gint              tables_type;
	guint16           slots_seed;
	gint              slots_type;
	gint              slots_level;
	gint              slots_dry[LF_ENEMY_CATALOG_CLASSIC_SLOTS];
	gint              slots_water[LF_ENEMY_CATALOG_CLASSIC_SLOTS];

	/* the streamed overworld's markers (World of Daggerfall's camps):
	 * spawned as their map pixel loads, despawned as it unloads */
	LfOverworld      *overworld;      /* weak: whose pixel signals are connected */
	gulong            pixel_loaded_handler;
	gulong            pixel_unloaded_handler;
	GHashTable       *wild;           /* LfEntity -> pixel key + 1 */
	GHashTable       *wild_pixels;    /* pixel key + 1 of the pixels spawned */
	GHashTable       *wild_records;   /* load id string -> GVariant a{sv} of a pixel left */
	gint              wild_table;     /* the encounter table of the pixel being spawned:
	                                   * -1 none there, NOT_WILD outside spawn_pixel() */
};

G_DEFINE_FINAL_TYPE(LfEntityManager, lf_entity_manager, G_TYPE_OBJECT)

enum {
	SIGNAL_ENTITY_ADDED,
	SIGNAL_ENTITY_REMOVED,
	SIGNAL_SOUND,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_entity_manager_dispose(GObject *object)
{
	LfEntityManager *self;

	self = LF_ENTITY_MANAGER(object);
	if (self->entities != NULL)
		g_ptr_array_set_size(self->entities, 0);
	g_hash_table_remove_all(self->wild);
	if (self->world != NULL && self->space_handler != 0)
		g_signal_handler_disconnect(self->world, self->space_handler);
	self->space_handler = 0;
	if (self->overworld != NULL) {
		g_signal_handler_disconnect(self->overworld, self->pixel_loaded_handler);
		g_signal_handler_disconnect(self->overworld, self->pixel_unloaded_handler);
	}
	g_clear_weak_pointer(&self->overworld);
	if (self->hooks != NULL) {
		if (self->landed_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->landed_hook);
		if (self->action_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->action_hook);
	}
	self->landed_hook = 0;
	self->action_hook = 0;
	g_clear_weak_pointer(&self->world);
	g_clear_object(&self->collision);
	g_clear_object(&self->catalog);
	g_clear_object(&self->random);
	g_clear_object(&self->player);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_entity_manager_parent_class)->dispose(object);
}

static void
lf_entity_manager_finalize(GObject *object)
{
	LfEntityManager *self;

	self = LF_ENTITY_MANAGER(object);
	g_ptr_array_unref(self->entities);
	g_hash_table_unref(self->spaces);
	g_hash_table_unref(self->hurt21);
	g_hash_table_unref(self->wild);
	g_hash_table_unref(self->wild_pixels);
	g_hash_table_unref(self->wild_records);
	g_free(self->space_key);
	g_clear_object(&self->templates);
	G_OBJECT_CLASS(lf_entity_manager_parent_class)->finalize(object);
}

static void
lf_entity_manager_class_init(LfEntityManagerClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_entity_manager_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_entity_manager_finalize;

	/**
	 * LfEntityManager::entity-added:
	 * @manager: the manager
	 * @entity: the #LfEntity added to the active space
	 */
	signals[SIGNAL_ENTITY_ADDED] = g_signal_new("entity-added", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_ENTITY);

	/**
	 * LfEntityManager::entity-removed:
	 * @manager: the manager
	 * @entity: the #LfEntity removed
	 */
	signals[SIGNAL_ENTITY_REMOVED] = g_signal_new("entity-removed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_ENTITY);

	/**
	 * LfEntityManager::sound:
	 * @manager: the manager
	 * @clip: a DAGGER.SND clip index (DFU SoundClips)
	 * @x: engine X of the source
	 * @y: engine Y
	 * @z: engine Z
	 *
	 * An enemy asks for a sound (bark, attack).
	 */
	signals[SIGNAL_SOUND] = g_signal_new("sound", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 4,
		G_TYPE_INT, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
}

static void
lf_entity_manager_init(LfEntityManager *self)
{
	self->entities = g_ptr_array_new_with_free_func(g_object_unref);
	self->spaces = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                     (GDestroyNotify)g_variant_unref);
	self->hurt21 = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->wild = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->wild_table = NOT_WILD;
	self->wild_pixels = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->wild_records = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                           (GDestroyNotify)g_variant_unref);
	self->next_dynamic_id = LF_ENTITY_DYNAMIC_LOAD_ID_BASE + 1;
}

/* forward declarations of the handlers the constructor connects */
static void
on_space_changed(
	LfWorld  *world,
	LfSpace   space,
	LfSpace   previous,
	gpointer  user_data
);

static gboolean
on_player_landed(
	LfHookEvent *event,
	gpointer     user_data
);

static gboolean
on_action_triggered(
	LfHookEvent *event,
	gpointer     user_data
);

/*
 * lf_entity_manager_new:
 * Follows the world's space-changed (spawning) and connects the fall
 * and trap damage hooks.
 */
LfEntityManager *
lf_entity_manager_new(
	LfConfig       *config,
	LfHookBus      *hooks,
	LfWorld        *world,
	LfEnemyCatalog *catalog,
	LfRandom       *random
){
	LfEntityManager *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(world == NULL || LF_IS_WORLD(world), NULL);
	g_return_val_if_fail(catalog == NULL || LF_IS_ENEMY_CATALOG(catalog), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	self = (LfEntityManager *)g_object_new(LF_TYPE_ENTITY_MANAGER, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->random = (LfRandom *)g_object_ref(random);
	if (catalog != NULL)
		self->catalog = (LfEnemyCatalog *)g_object_ref(catalog);
	if (world != NULL) {
		g_set_weak_pointer(&self->world, world);
		self->collision = (LfCollisionWorld *)g_object_ref(lf_world_get_collision(world));
		self->space_handler = g_signal_connect(world, "space-changed",
		                                       G_CALLBACK(on_space_changed), self);
	}
	self->landed_hook = lf_hook_bus_connect_full(hooks, LF_HOOK_PLAYER_LANDED, HOOK_OWNER,
	                                             on_player_landed, self, NULL, 0);
	self->action_hook = lf_hook_bus_connect_full(hooks, LF_HOOK_ACTION_TRIGGERED, HOOK_OWNER,
	                                             on_action_triggered, self, NULL, 0);
	return self;
}

void
lf_entity_manager_set_player(
	LfEntityManager *self,
	LfPlayer        *player
){
	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));
	g_return_if_fail(player == NULL || LF_IS_PLAYER(player));

	g_set_object(&self->player, player);
}

LfPlayer *
lf_entity_manager_get_player(LfEntityManager *self)
{
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);

	return self->player;
}

LfWorld *
lf_entity_manager_get_world(LfEntityManager *self)
{
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);

	return self->world;
}

LfCollisionWorld *
lf_entity_manager_get_collision_world(LfEntityManager *self)
{
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);

	return self->collision;
}

void
lf_entity_manager_set_collision_world(
	LfEntityManager  *self,
	LfCollisionWorld *collision
){
	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));

	g_set_object(&self->collision, collision);
}

LfConfig *
lf_entity_manager_get_config(LfEntityManager *self)
{
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);

	return self->config;
}

LfHookBus *
lf_entity_manager_get_hooks(LfEntityManager *self)
{
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);

	return self->hooks;
}

LfRandom *
lf_entity_manager_get_random(LfEntityManager *self)
{
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);

	return self->random;
}

LfEnemyCatalog *
lf_entity_manager_get_catalog(LfEntityManager *self)
{
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);

	return self->catalog;
}

/*
 * emit_spawned:
 * The entity-spawned hook of one entity.
 */
static void
emit_spawned(
	LfEntityManager *self,
	LfEntity        *entity,
	gboolean         restored
){
	g_autoptr(LfHookEvent) event = NULL;
	gfloat feet[3];

	event = lf_hook_event_new(LF_HOOK_ENTITY_SPAWNED);
	lf_hook_event_set_int(event, "load-id", (gint64)lf_entity_get_load_id(entity));
	lf_hook_event_set_int(event, "mobile-id",
	                      LF_IS_ENEMY(entity) ? lf_enemy_get_mobile_id(LF_ENEMY(entity)) : -1);
	lf_hook_event_set_string(event, "kind",
	                         lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)lf_entity_get_kind(entity)));
	lf_hook_event_set_string(event, "name", lf_entity_get_name(entity));
	lf_entity_get_position(entity, feet);
	lf_hook_event_set_double(event, "x", (gdouble)feet[0]);
	lf_hook_event_set_double(event, "y", (gdouble)feet[1]);
	lf_hook_event_set_double(event, "z", (gdouble)feet[2]);
	lf_hook_event_set_boolean(event, "restored", restored);
	lf_hook_event_set_subject(event, entity);
	lf_hook_bus_emit(self->hooks, event);
}

/* adds @entity to the active space: hook bus, list, signal, hook */
static void
add_full(
	LfEntityManager *self,
	LfEntity        *entity,
	gboolean         restored
){
	lf_entity_set_hook_bus(entity, self->hooks);
	g_ptr_array_add(self->entities, g_object_ref(entity));
	g_signal_emit(self, signals[SIGNAL_ENTITY_ADDED], 0, entity);
	emit_spawned(self, entity, restored);
}

void
lf_entity_manager_add(
	LfEntityManager *self,
	LfEntity        *entity
){
	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));
	g_return_if_fail(LF_IS_ENTITY(entity));

	add_full(self, entity, FALSE);
}

gboolean
lf_entity_manager_remove(
	LfEntityManager *self,
	LfEntity        *entity
){
	g_autoptr(LfEntity) held = NULL;
	guint index;

	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(entity), FALSE);

	if (!g_ptr_array_find(self->entities, entity, &index))
		return FALSE;
	held = (LfEntity *)g_object_ref(entity);
	g_ptr_array_remove_index(self->entities, index);
	g_hash_table_remove(self->wild, held);
	g_signal_emit(self, signals[SIGNAL_ENTITY_REMOVED], 0, held);
	return TRUE;
}

guint
lf_entity_manager_get_count(LfEntityManager *self)
{
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), 0);

	return self->entities->len;
}

LfEntity *
lf_entity_manager_get_entity(
	LfEntityManager *self,
	guint            index
){
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);

	if (index >= self->entities->len)
		return NULL;
	return (LfEntity *)g_ptr_array_index(self->entities, index);
}

LfEntity *
lf_entity_manager_find(
	LfEntityManager *self,
	guint64          load_id
){
	guint i;

	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);

	if (self->player != NULL && load_id == lf_entity_get_load_id(LF_ENTITY(self->player)))
		return LF_ENTITY(self->player);
	for (i = 0; i < self->entities->len; i++) {
		LfEntity *entity;

		entity = (LfEntity *)g_ptr_array_index(self->entities, i);
		if (lf_entity_get_load_id(entity) == load_id)
			return entity;
	}
	return NULL;
}

guint
lf_entity_manager_get_alive_count(LfEntityManager *self)
{
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), 0);

	count = 0;
	for (i = 0; i < self->entities->len; i++) {
		if (!lf_entity_is_dead((LfEntity *)g_ptr_array_index(self->entities, i)))
			count++;
	}
	return count;
}

/*
 * lf_entity_manager_find_nearest:
 * Implemented by the contract: a plain distance scan.
 */
LfEntity *
lf_entity_manager_find_nearest(
	LfEntityManager *self,
	const gfloat    *position,
	gfloat           max_distance,
	gboolean         alive_only,
	gfloat          *out_distance
){
	LfEntity *best;
	gfloat best_distance;
	guint i;

	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);
	g_return_val_if_fail(position != NULL, NULL);

	best = NULL;
	best_distance = max_distance;
	for (i = 0; i < self->entities->len; i++) {
		LfEntity *entity;
		gfloat feet[3];
		gfloat distance;

		entity = (LfEntity *)g_ptr_array_index(self->entities, i);
		if (alive_only && lf_entity_is_dead(entity))
			continue;
		lf_entity_get_position(entity, feet);
		distance = sqrtf((feet[0] - position[0]) * (feet[0] - position[0]) +
		                 (feet[1] - position[1]) * (feet[1] - position[1]) +
		                 (feet[2] - position[2]) * (feet[2] - position[2]));
		if (distance <= best_distance) {
			best = entity;
			best_distance = distance;
		}
	}
	if (best != NULL && out_distance != NULL)
		*out_distance = best_distance;
	return best;
}

/* moves every entity of the space with the floating origin */
void
lf_entity_manager_translate(
	LfEntityManager *self,
	const gfloat    *offset
){
	guint i;

	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));
	g_return_if_fail(offset != NULL);

	for (i = 0; i < self->entities->len; i++) {
		LfEntity *entity;
		gfloat feet[3];

		entity = (LfEntity *)g_ptr_array_index(self->entities, i);
		lf_entity_get_position(entity, feet);
		feet[0] += offset[0];
		feet[1] += offset[1];
		feet[2] += offset[2];
		lf_entity_set_position(entity, feet);
	}
}


/* ------------------------------------------------------------------ */
/* Private helpers                                                      */

void
lf_entity_manager_emit_sound_private(
	LfEntityManager *self,
	gint             clip,
	const gfloat    *position
){
	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));

	if (clip < 0 || position == NULL)
		return;
	g_signal_emit(self, signals[SIGNAL_SOUND], 0, clip, (gdouble)position[0],
	              (gdouble)position[1], (gdouble)position[2]);
}

/* the player's level (1 without a player) */
static gint
player_level(LfEntityManager *self)
{
	return self->player != NULL ? lf_entity_get_level(LF_ENTITY(self->player)) : 1;
}

/* the decimal key of a load id in the per-space records */
static gchar *
load_id_key(guint64 load_id)
{
	return g_strdup_printf("%" G_GUINT64_FORMAT, load_id);
}

/* the asset store of the world's scene, NULL without one */
static LfAssets *
scene_assets(LfEntityManager *self)
{
	LfScene *scene;

	if (self->world == NULL)
		return NULL;
	scene = lf_world_get_scene(self->world);
	if (scene != NULL)
		return lf_scene_get_assets(scene);
	/* outside the streamed overworld has no single scene: its assets
	 * (an enemy spawned in the street needs its sprite too) */
	if (lf_world_get_overworld(self->world) != NULL)
		return lf_overworld_get_assets(lf_world_get_overworld(self->world));
	return NULL;
}

/* sprite frame counts and sizes from the user's TEXTURE files, when there */
static void
load_sprite(
	LfEntityManager *self,
	LfEnemy         *enemy
){
	g_autoptr(GError) error = NULL;
	LfAssets *assets;

	assets = scene_assets(self);
	if (assets == NULL)
		return;
	if (!lf_mobile_billboard_load_records(lf_enemy_get_billboard(enemy), assets, &error))
		g_debug("entity manager: sprite of %s: %s", lf_entity_get_name(LF_ENTITY(enemy)),
		        error->message);
}

/*
 * place_on_ground:
 * DFU AlignControllerToGround: walkers stand on the first floor below
 * the marker (flyers and swimmers stay where they were placed).
 */
static void
place_on_ground(
	LfEntityManager *self,
	LfEnemy         *enemy,
	gfloat          *feet
){
	const LfMobileEnemy *definition;
	gfloat probe[3];
	gfloat height;

	definition = lf_enemy_get_definition(enemy);
	if (self->collision == NULL || definition->behaviour == LF_MOBILE_BEHAVIOUR_FLYING ||
	    definition->behaviour == LF_MOBILE_BEHAVIOUR_SPECTRAL ||
	    definition->behaviour == LF_MOBILE_BEHAVIOUR_AQUATIC)
		return;
	probe[0] = feet[0];
	probe[1] = feet[1] + 0.5f;
	probe[2] = feet[2];
	if (lf_collision_world_probe_ground(self->collision, probe, GROUND_PROBE_DROP, &height))
		feet[1] = height;
}

/*
 * in_water:
 * Whether @position is below a dungeon water surface (RDBLayout.AddEnemy
 * compares the marker with the block's water level).  The water planes
 * are the dungeon builder's water-tagged triangles, which the collision
 * world keeps as water rectangles (movement lane).
 */
static gboolean
in_water(
	LfEntityManager *self,
	const gfloat    *position
){
	gfloat surface;

	if (self->collision == NULL)
		return FALSE;
	return lf_collision_world_get_water_surface(self->collision, position, &surface) &&
	       surface > position[1];
}

/* the dungeon type of the world's location (DFU DungeonTypes), -1 none */
static gint
dungeon_type(LfEntityManager *self)
{
	LfLocation *location;
	const LfLocationSummary *summary;

	if (self->world == NULL)
		return -1;
	location = lf_world_get_location(self->world);
	if (location == NULL)
		return -1;
	summary = lf_location_get_summary(location);
	return summary != NULL ? (gint)summary->dungeon_type : -1;
}

/*
 * spawn_random_for:
 * The random stream of one marker: the session seed mixed with the
 * marker's load id, so the same marker always yields the same enemy for
 * a given seed (and a save restores it exactly).
 */
static LfRandom *
spawn_random_for(
	LfEntityManager *self,
	guint64          load_id
){
	guint64 seed;

	seed = lf_random_get_seed(self->random) ^ (load_id * G_GUINT64_CONSTANT(0x9E3779B97F4A7C15));
	return lf_random_new(seed);
}

/*
 * select_dungeon_tables:
 * An enemy pack giving the dungeon's type (and the underwater list)
 * several encounter tables picks one per dungeon, seeded by the dungeon
 * record (lf_enemy_catalog_select_dungeon_encounters(): Daggerfall Enemy
 * Expansion at the dungeon's entry), before its markers draw; once per
 * dungeon, the classic slots drawn again after it.
 */
static void
select_dungeon_tables(
	LfEntityManager              *self,
	gint                          type,
	gint                          region,
	const LfLocationRecordHeader *header
){
	if (self->tables_valid && self->tables_unknown2 == header->unknown2 &&
	    self->tables_region == region && self->tables_type == type)
		return;
	self->tables_valid = TRUE;
	self->tables_unknown2 = header->unknown2;
	self->tables_region = region;
	self->tables_type = type;
	if (type < 0 || type >= LF_ENCOUNTERS_TABLE_UNDERWATER)
		return;
	if (lf_enemy_catalog_select_dungeon_encounters(self->catalog, (guint)type, header->unknown2, region) >= 0)
		self->slots_valid = FALSE;
	if (lf_enemy_catalog_select_dungeon_encounters(self->catalog, LF_ENCOUNTERS_TABLE_UNDERWATER,
	                                               header->unknown2, region) >= 0)
		self->slots_valid = FALSE;
}

/*
 * random_marker_enemy:
 * The enemy of a random RDB enemy marker.  Classic (DFU RDBLayout
 * AddRandomRDBEnemyClassic): the dungeon's 256 slots drawn once from its
 * location id (lf_enemy_catalog_classic_dungeon_slots()), the marker's
 * flags naming the slot (0: a slot of 1 .. 6 at random), so every marker
 * of a slot spawns the same enemy.  With
 * `enhancements.alternate-random-enemy-selection` (AddRandomRDBEnemy)
 * each marker picks its own around the player's level.  Outside a
 * dungeon record (no location id) the travel encounters' choice.
 */
static gint
random_marker_enemy(
	LfEntityManager    *self,
	const LfSceneSpawn *spawn,
	gboolean            water,
	LfRandom           *random
){
	const LfLocationRecordHeader *header;
	LfLocation *location;
	gboolean alternate;
	gint type;
	gint level;
	guint slot;

	type = dungeon_type(self);
	level = player_level(self);
	location = self->world != NULL && self->wild_table == NOT_WILD ? lf_world_get_location(self->world)
	                                                               : NULL;
	header = location != NULL && lf_location_has_dungeon(location)
	         ? lf_location_get_dungeon_header(location) : NULL;
	if (header != NULL)
		select_dungeon_tables(self, type, lf_location_get_region_index(location), header);

	alternate = FALSE;
	if (self->config != NULL)
		g_object_get(self->config, "enhancements-alternate-random-enemy-selection", &alternate, NULL);
	if (alternate)
		return lf_enemy_catalog_pick_alternate(self->catalog, type, level, water, random);

	/* a streamed pixel's marker: the wilderness encounter table of its
	 * climate and the hour (lf_encounters_choose_table()) */
	if (self->wild_table != NOT_WILD)
		return self->wild_table < 0 ? -1 :
		       lf_enemy_catalog_pick_random_encounter(self->catalog, self->wild_table, level, water,
		                                              random);
	if (header == NULL)
		return lf_enemy_catalog_pick_random_encounter(self->catalog, type, level, water, random);

	/* the dungeon's slots, drawn again for another dungeon or level */
	if (!self->slots_valid || self->slots_seed != header->location_id || self->slots_type != type ||
	    self->slots_level != level) {
		lf_enemy_catalog_classic_dungeon_slots(self->catalog, type, level, header->location_id,
		                                       self->slots_dry, self->slots_water);
		self->slots_valid = TRUE;
		self->slots_seed = header->location_id;
		self->slots_type = type;
		self->slots_level = level;
	}
	slot = spawn->flags & 0xffu;
	if (slot == 0)
		slot = (guint)lf_random_range(random, 1, 7);
	return water ? self->slots_water[slot] : self->slots_dry[slot];
}

/*
 * enemy_from_spawn:
 * DFU AddFixedRDBEnemy / AddRandomRDBEnemy / AddEnemy for one marker:
 * NULL when the marker places nothing (fixed id 99, an empty encounter
 * list, an aquatic enemy out of water, an id the catalog lacks).
 */
static LfEnemy *
enemy_from_spawn(
	LfEntityManager    *self,
	const LfSceneSpawn *spawn
){
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	const LfMobileEnemy *definition;
	LfMobileGender gender;
	LfEnemy *enemy;
	gfloat feet[3];
	gboolean water;
	gint mobile_id;

	random = spawn_random_for(self, spawn->load_id);
	water = in_water(self, spawn->position);
	gender = LF_MOBILE_GENDER_UNSPECIFIED;

	/* --- which enemy --- */
	if (spawn->kind == LF_SPAWN_KIND_FIXED_ENEMY) {
		mobile_id = (gint)(spawn->faction_or_mobile_id & 0xff);
		if (mobile_id == FIXED_ENEMY_NONE)
			return NULL;
		if (mobile_id > GENDERED_FIRST_ID) {
			if ((spawn->flags & MARKER_FEMALE) == MARKER_FEMALE)
				gender = LF_MOBILE_GENDER_FEMALE;
			if ((spawn->flags & MARKER_MALE) == MARKER_MALE)
				gender = LF_MOBILE_GENDER_MALE;
		}
	} else if (spawn->kind == LF_SPAWN_KIND_RANDOM_ENEMY) {
		mobile_id = random_marker_enemy(self, spawn, water, random);
		if (mobile_id < 0)
			return NULL;
	} else {
		return NULL;
	}

	/* the gaps unit: a feature may change the marker's enemy (a drowned
	 * dungeon's water monsters); the water it puts them in is its own */
	if (self->spawn_filter != NULL) {
		gint changed;

		changed = self->spawn_filter(self, spawn, mobile_id, self->spawn_filter_data);
		if (changed != mobile_id && changed >= 0) {
			mobile_id = changed;
			water = TRUE;
		}
	}
	definition = lf_enemy_catalog_lookup(self->catalog, mobile_id);
	if (definition == NULL) {
		g_debug("entity manager: marker %" G_GUINT64_FORMAT " names unknown mobile id %d",
		        spawn->load_id, mobile_id);
		return NULL;
	}
	/* water creatures only where there is water (classic's own check) */
	if (definition->behaviour == LF_MOBILE_BEHAVIOUR_AQUATIC && !water)
		return NULL;

	/* --- the enemy --- */
	enemy = lf_enemy_new(self->catalog, mobile_id, gender, player_level(self), random, &error);
	if (enemy == NULL) {
		g_debug("entity manager: no enemy for marker %" G_GUINT64_FORMAT ": %s",
		        spawn->load_id, error->message);
		return NULL;
	}
	lf_entity_set_load_id(LF_ENTITY(enemy), spawn->load_id);
	/* DFU RDBLayout passes the flat's sound index as the classic spawn
	 * distance type of fixed and random enemies (M7 contract) */
	if (lf_enemy_get_ai(enemy) != NULL)
		lf_enemy_ai_set_spawn_distance_type(lf_enemy_get_ai(enemy), spawn->sound_index);
	/* M7 (enemy AI lane request 4): an enemy placed in water knows the
	 * block's water level at once (RDBLayout.AddEnemy's WaterLevel) */
	if (water && lf_enemy_get_ai(enemy) != NULL && self->collision != NULL) {
		gfloat surface;

		if (lf_collision_world_get_water_surface(self->collision, spawn->position, &surface))
			lf_enemy_ai_set_water_level(lf_enemy_get_ai(enemy), surface);
	}
	load_sprite(self, enemy);
	feet[0] = spawn->position[0];
	feet[1] = spawn->position[1];
	feet[2] = spawn->position[2];
	place_on_ground(self, enemy, feet);
	lf_entity_set_position(LF_ENTITY(enemy), feet);
	return enemy;
}

/*
 * apply_record:
 * A remembered state onto a freshly built enemy; the dead come back as
 * corpses.  A record that does not fit is logged and ignored (the enemy
 * stays fresh).
 */
static gboolean
apply_record(
	LfEntityManager *self,
	LfEnemy         *enemy,
	GVariant        *record
){
	g_autoptr(GError) error = NULL;

	/* the templates restore a remembered inventory (without them a foe
	 * that carries anything came back fresh: M17 found it on real data) */
	if (!lf_entity_restore_state(LF_ENTITY(enemy), record, self->templates, &error)) {
		g_debug("entity manager: record of %s ignored: %s",
		        lf_entity_get_name(LF_ENTITY(enemy)), error->message);
		return FALSE;
	}
	if (lf_entity_is_dead(LF_ENTITY(enemy)) && lf_enemy_get_billboard(enemy) != NULL)
		lf_mobile_billboard_set_corpse(lf_enemy_get_billboard(enemy));
	return TRUE;
}

/* the mobile id stored in a record, -1 when absent */
static gint
record_mobile_id(GVariant *record)
{
	gint mobile_id;

	if (!g_variant_lookup(record, "mobile-id", "i", &mobile_id))
		return -1;
	return mobile_id;
}

/* the record's key, load id and mobile id agree; a bad shape fails the whole restore */
static gboolean
record_shape_ok(
	const gchar *key,
	GVariant    *record
){
	guint64 load_id;
	guint64 stored;

	if (!g_ascii_string_to_unsigned(key, 10, 0, G_MAXUINT64, &load_id, NULL))
		return FALSE;
	if (!g_variant_is_of_type(record, G_VARIANT_TYPE_VARDICT))
		return FALSE;
	if (!g_variant_lookup(record, "load-id", "t", &stored) || stored != load_id)
		return FALSE;
	return record_mobile_id(record) >= 0;
}

/*
 * record_unknown_enemy:
 * A well-formed record whose mobile id the catalog does not have.
 * Without a catalog the shape check is the whole validation (a hermetic
 * session that never built one), so that is not "unknown".
 */
static gboolean
record_unknown_enemy(
	LfEntityManager *self,
	GVariant        *record
){
	gint id;

	if (self->catalog == NULL)
		return FALSE;
	id = record_mobile_id(record);
	if (id < 0)
		return FALSE;
	return lf_enemy_catalog_lookup(self->catalog, id) == NULL;
}

/* the gender stored in a record (humanoid sprites) */
static LfMobileGender
record_gender(GVariant *record)
{
	const gchar *nick;
	gint value;

	if (g_variant_lookup(record, "gender", "&s", &nick) &&
	    lf_enum_from_nick(LF_TYPE_MOBILE_GENDER, nick, &value))
		return (LfMobileGender)value;
	return LF_MOBILE_GENDER_UNSPECIFIED;
}

/*
 * enemy_from_record:
 * Rebuilds an enemy that has no marker (spawned at run time) from its
 * record alone.
 */
static LfEnemy *
enemy_from_record(
	LfEntityManager *self,
	guint64          load_id,
	GVariant        *record
){
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEnemy) enemy = NULL;
	g_autoptr(GError) error = NULL;

	random = spawn_random_for(self, load_id);
	enemy = lf_enemy_new(self->catalog, record_mobile_id(record), record_gender(record),
	                     player_level(self), random, &error);
	if (enemy == NULL) {
		g_debug("entity manager: record %" G_GUINT64_FORMAT " ignored: %s", load_id,
		        error->message);
		return NULL;
	}
	load_sprite(self, enemy);
	if (!apply_record(self, enemy, record))
		return NULL;
	return (LfEnemy *)g_steal_pointer(&enemy);
}

/* ------------------------------------------------------------------ */
/* Spaces                                                               */

/* the records of the active entities, a{sv} by load id */
static GVariant *
snapshot_active(LfEntityManager *self)
{
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	for (i = 0; i < self->entities->len; i++) {
		g_autofree gchar *key = NULL;
		g_autoptr(GVariant) record = NULL;
		LfEntity *entity;

		entity = (LfEntity *)g_ptr_array_index(self->entities, i);
		/* M17: bot companions are saved by their own section */
		if (!LF_IS_ENEMY(entity) || !lf_entity_get_saved(entity))
			continue;
		/* a streamed pixel's enemies are remembered by their pixel */
		if (g_hash_table_contains(self->wild, entity))
			continue;
		key = load_id_key(lf_entity_get_load_id(entity));
		record = lf_entity_save_state(entity);
		g_variant_builder_add(&builder, "{sv}", key, record);
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* remembers a streamed pixel's enemy by its load id */
static void
store_wild(
	LfEntityManager *self,
	LfEntity        *entity
){
	if (!LF_IS_ENEMY(entity) || !lf_entity_get_saved(entity))
		return;
	g_hash_table_replace(self->wild_records, load_id_key(lf_entity_get_load_id(entity)),
	                     lf_entity_save_state(entity));
}

/* keeps the active space's records under its key */
static void
store_active(LfEntityManager *self)
{
	GHashTableIter iter;
	gpointer entity;

	g_hash_table_iter_init(&iter, self->wild);
	while (g_hash_table_iter_next(&iter, &entity, NULL))
		store_wild(self, LF_ENTITY(entity));
	if (self->space_key == NULL)
		return;
	g_hash_table_replace(self->spaces, g_strdup(self->space_key), snapshot_active(self));
}

/* drops every active entity (entity-removed each) */
static void
drop_active(LfEntityManager *self)
{
	while (self->entities->len > 0) {
		g_autoptr(LfEntity) entity = NULL;

		entity = (LfEntity *)g_object_ref(g_ptr_array_index(self->entities,
		                                                     self->entities->len - 1));
		g_ptr_array_remove_index(self->entities, self->entities->len - 1);
		g_hash_table_remove(self->wild, entity);
		g_signal_emit(self, signals[SIGNAL_ENTITY_REMOVED], 0, entity);
	}
	g_hash_table_remove_all(self->wild);
	g_hash_table_remove_all(self->wild_pixels);
}

/*
 * populate:
 * The active space's enemies: every enemy marker of the world's scene
 * (records of an earlier visit applied), then the remembered enemies
 * without a marker (script spawns).
 */
static void
populate(LfEntityManager *self)
{
	g_autoptr(GHashTable) used = NULL;
	LfScene *scene;
	GVariant *records;
	guint count;
	guint i;

	if (self->world == NULL || self->catalog == NULL || self->space_key == NULL)
		return;
	scene = lf_world_get_scene(self->world);
	records = (GVariant *)g_hash_table_lookup(self->spaces, self->space_key);
	used = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

	/* --- the markers --- */
	count = scene != NULL ? lf_scene_get_spawn_count(scene) : 0;
	for (i = 0; i < count; i++) {
		g_autoptr(LfEnemy) enemy = NULL;
		g_autoptr(GVariant) record = NULL;
		g_autofree gchar *key = NULL;
		const LfSceneSpawn *spawn;
		gboolean restored;

		spawn = lf_scene_get_spawn(scene, i);
		if (spawn->kind != LF_SPAWN_KIND_FIXED_ENEMY && spawn->kind != LF_SPAWN_KIND_RANDOM_ENEMY)
			continue;
		enemy = enemy_from_spawn(self, spawn);
		if (enemy == NULL)
			continue;
		key = load_id_key(spawn->load_id);
		restored = FALSE;
		if (records != NULL) {
			record = g_variant_lookup_value(records, key, G_VARIANT_TYPE_VARDICT);
			if (record != NULL)
				restored = apply_record(self, enemy, record);
		}
		g_hash_table_add(used, g_steal_pointer(&key));
		add_full(self, LF_ENTITY(enemy), restored);
	}

	/* --- remembered enemies without a marker --- */
	if (records != NULL) {
		GVariantIter iter;
		const gchar *key;
		GVariant *value;

		g_variant_iter_init(&iter, records);
		while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
			g_autoptr(GVariant) record = value;
			g_autoptr(LfEnemy) enemy = NULL;
			guint64 load_id;

			if (g_hash_table_contains(used, key) ||
			    !g_ascii_string_to_unsigned(key, 10, 0, G_MAXUINT64, &load_id, NULL) ||
			    !g_variant_is_of_type(record, G_VARIANT_TYPE_VARDICT))
				continue;
			enemy = enemy_from_record(self, load_id, record);
			if (enemy != NULL)
				add_full(self, LF_ENTITY(enemy), TRUE);
		}
	}
}

/* ------------------------------------------------------------------ */
/* The streamed overworld's markers                                     */

#define EXTERIOR_KEY "exterior"

/* a map pixel's key in the wild tables (never 0: + 1) */
static gpointer
pixel_key(
	gint x,
	gint y
){
	return GINT_TO_POINTER(y * LF_MAP_PIXEL_WIDTH + x + 1);
}

/*
 * spawn_pixel:
 * The enemy markers of a loaded map pixel's scene (World of Daggerfall's
 * camps, forts and towers: lf_wod_locations_instantiate()) become
 * enemies, as a dungeon's markers do when it is entered: the same
 * choice of enemy (fixed, random by the travel encounters' tables,
 * aquatic only in water, the spawn filter), placed on the ground at the
 * marker, the marker's team when it names one.  An enemy met before (its
 * pixel left and come back) keeps its record: the dead stay dead, the
 * hurt stay hurt, all back at their marker.
 */
static void
spawn_pixel(
	LfEntityManager *self,
	LfOverworld     *overworld,
	gint             x,
	gint             y
){
	LfScene *scene;
	gfloat origin[3];
	guint count;
	guint i;

	if (self->catalog == NULL || g_hash_table_contains(self->wild_pixels, pixel_key(x, y)))
		return;
	scene = lf_overworld_get_pixel_scene(overworld, x, y);
	if (scene == NULL || !lf_overworld_get_pixel_scene_origin(overworld, x, y, origin))
		return;
	g_hash_table_add(self->wild_pixels, pixel_key(x, y));

	/* random markers draw from the wilderness table of the pixel */
	{
		LfEncounterContext context;
		LfWorldTime *clock;

		memset(&context, 0, sizeof(context));
		context.space = LF_SPACE_EXTERIOR;
		context.dungeon_type = -1;
		context.building_type = -1;
		context.world_climate = lf_maps_file_get_climate_index(lf_overworld_get_maps(overworld), x, y);
		if (context.world_climate < 0)
			context.world_climate = LF_CLIMATE_DEFAULT;
		clock = lf_world_get_clock(self->world);
		context.is_day = clock != NULL ? lf_world_time_is_day(clock) : TRUE;
		self->wild_table = lf_encounters_choose_table(&context);
	}

	count = lf_scene_get_spawn_count(scene);
	for (i = 0; i < count; i++) {
		g_autoptr(LfEnemy) enemy = NULL;
		g_autofree gchar *key = NULL;
		const LfSceneSpawn *marker;
		LfSceneSpawn spawn;
		GVariant *record;
		gboolean restored;

		marker = lf_scene_get_spawn(scene, i);
		if (marker->kind != LF_SPAWN_KIND_FIXED_ENEMY && marker->kind != LF_SPAWN_KIND_RANDOM_ENEMY)
			continue;
		/* scene positions are relative to the pixel's anchor */
		spawn = *marker;
		spawn.position[0] += origin[0];
		spawn.position[1] += origin[1];
		spawn.position[2] += origin[2];
		enemy = enemy_from_spawn(self, &spawn);
		if (enemy == NULL)
			continue;
		if (spawn.team_override > 0)
			lf_entity_set_team(LF_ENTITY(enemy), (LfMobileTeam)(spawn.team_override - 1));

		key = load_id_key(spawn.load_id);
		restored = FALSE;
		record = (GVariant *)g_hash_table_lookup(self->wild_records, key);
		if (record != NULL) {
			gfloat feet[3];

			/* the record's position is in an older frame: back to the marker */
			lf_entity_get_position(LF_ENTITY(enemy), feet);
			restored = apply_record(self, enemy, record);
			lf_entity_set_position(LF_ENTITY(enemy), feet);
		}
		g_hash_table_insert(self->wild, enemy, pixel_key(x, y));
		add_full(self, LF_ENTITY(enemy), restored);
	}
	self->wild_table = NOT_WILD;
}

/* a map pixel unloaded: its enemies are remembered and removed */
static void
despawn_pixel(
	LfEntityManager *self,
	gint             x,
	gint             y
){
	gpointer key;
	guint i;

	key = pixel_key(x, y);
	if (!g_hash_table_remove(self->wild_pixels, key))
		return;
	for (i = self->entities->len; i > 0; i--) {
		g_autoptr(LfEntity) entity = NULL;

		entity = (LfEntity *)g_object_ref(g_ptr_array_index(self->entities, i - 1));
		if (g_hash_table_lookup(self->wild, entity) != key)
			continue;
		store_wild(self, entity);
		g_hash_table_remove(self->wild, entity);
		g_ptr_array_remove_index(self->entities, i - 1);
		g_signal_emit(self, signals[SIGNAL_ENTITY_REMOVED], 0, entity);
	}
}

static gboolean
in_exterior(LfEntityManager *self)
{
	return g_strcmp0(self->space_key, EXTERIOR_KEY) == 0;
}

/* LfOverworld::pixel-loaded while the exterior is the active space */
static void
on_pixel_loaded(
	LfOverworld *overworld,
	gint         x,
	gint         y,
	gpointer     user_data
){
	LfEntityManager *self;

	self = LF_ENTITY_MANAGER(user_data);
	if (in_exterior(self))
		spawn_pixel(self, overworld, x, y);
}

/* LfOverworld::pixel-unloaded */
static void
on_pixel_unloaded(
	LfOverworld *overworld,
	gint         x,
	gint         y,
	gpointer     user_data
){
	(void)overworld;
	despawn_pixel(LF_ENTITY_MANAGER(user_data), x, y);
}

/*
 * populate_pixels:
 * Entering the exterior: follows the world's overworld (connected once)
 * and spawns the markers of every pixel already loaded; later pixels
 * spawn as they load.
 */
static void
populate_pixels(LfEntityManager *self)
{
	g_autoptr(GArray) pixels = NULL;
	LfOverworld *overworld;
	guint i;

	if (self->world == NULL || !in_exterior(self))
		return;
	overworld = lf_world_get_overworld(self->world);
	if (overworld == NULL)
		return;
	if (overworld != self->overworld) {
		if (self->overworld != NULL) {
			g_signal_handler_disconnect(self->overworld, self->pixel_loaded_handler);
			g_signal_handler_disconnect(self->overworld, self->pixel_unloaded_handler);
		}
		g_set_weak_pointer(&self->overworld, overworld);
		self->pixel_loaded_handler = g_signal_connect(overworld, "pixel-loaded",
		                                              G_CALLBACK(on_pixel_loaded), self);
		self->pixel_unloaded_handler = g_signal_connect(overworld, "pixel-unloaded",
		                                                G_CALLBACK(on_pixel_unloaded), self);
	}
	pixels = lf_overworld_list_pixels(overworld);
	for (i = 0; i < pixels->len; i++)
		spawn_pixel(self, overworld, g_array_index(pixels, LfMapPixel, i).x,
		            g_array_index(pixels, LfMapPixel, i).y);
}

/*
 * on_space_changed:
 * The old space's records are kept and its entities dropped; the new
 * space is populated.  The space left is the one this manager knew.
 */
static void
on_space_changed(
	LfWorld  *world,
	LfSpace   space,
	LfSpace   previous,
	gpointer  user_data
){
	LfEntityManager *self;

	(void)previous;
	self = LF_ENTITY_MANAGER(user_data);
	store_active(self);
	drop_active(self);
	g_free(self->space_key);
	self->space_key = lf_world_get_space_key(world);
	g_hash_table_remove_all(self->hurt21);
	populate(self);
	populate_pixels(self);
	/* M7 (enemy AI lane request 4): the navigator of a dungeon or an
	 * interior (the walk grid or, M12, the navigation mesh, as
	 * ai.navigation says) is baked during the transition, not at the
	 * first pursuit */
	if ((space == LF_SPACE_DUNGEON || space == LF_SPACE_INTERIOR) && self->config != NULL) {
		g_autoptr(GError) error = NULL;
		gboolean pathfinding;

		pathfinding = TRUE;
		g_object_get(self->config, "enhancements-enemy-pathfinding", &pathfinding, NULL);
		if (pathfinding && lf_navigator_ensure_for_world(world, &error) == NULL && error != NULL)
			g_debug("entity manager: no navigator: %s", error->message);
	}
}

/* ------------------------------------------------------------------ */
/* Fall and trap damage                                                 */

/* player-landed: the motor's classic fall damage hurts the player */
static gboolean
on_player_landed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfEntityManager *self;
	gint64 damage;

	self = LF_ENTITY_MANAGER(user_data);
	damage = lf_hook_event_get_int(event, "damage", 0);
	if (self->player != NULL && damage > 0)
		lf_entity_damage(LF_ENTITY(self->player), (gint)MIN(damage, (gint64)G_MAXINT),
		                 LF_DAMAGE_SOURCE_FALL, NULL);
	return FALSE;
}

/*
 * on_action_triggered:
 * DFU DaggerfallAction.DrainHealth21 (a random range times the level,
 * every twentieth trigger, the first included) and DrainHealth for
 * hurt22 .. hurt25 (magnitude times the level).
 */
static gboolean
on_action_triggered(
	LfHookEvent *event,
	gpointer     user_data
){
	LfEntityManager *self;
	const gchar *action;
	gint64 magnitude;
	gint64 index;
	gint level;
	gint damage;

	self = LF_ENTITY_MANAGER(user_data);
	action = lf_hook_event_get_string(event, "action");
	if (self->player == NULL || action == NULL || !g_str_has_prefix(action, "hurt2"))
		return FALSE;
	magnitude = lf_hook_event_get_int(event, "magnitude", 0);
	index = lf_hook_event_get_int(event, "index", 0);
	level = MAX(player_level(self), 1);

	if (g_strcmp0(action, "hurt21") == 0) {
		gint64 load_id;
		guint count;
		gint low;
		gint high;

		load_id = lf_hook_event_get_int(event, "load-id", 0);
		count = GPOINTER_TO_UINT(g_hash_table_lookup(self->hurt21, &load_id));
		g_hash_table_replace(self->hurt21, g_memdup2(&load_id, sizeof(load_id)),
		                     GUINT_TO_POINTER(count + 1));
		if (count % 20 != 0)
			return FALSE;
		low = (gint)MAX(magnitude, 1);
		high = (gint)MAX(index, 1);
		damage = lf_random_range(self->random, low, MAX(high, low + 1)) * level;
	} else if (g_strcmp0(action, "hurt22") == 0 || g_strcmp0(action, "hurt23") == 0 ||
	           g_strcmp0(action, "hurt24") == 0 || g_strcmp0(action, "hurt25") == 0) {
		damage = (gint)CLAMP(magnitude, 0, 100000) * level;
	} else {
		return FALSE;
	}
	if (damage > 0)
		lf_entity_damage(LF_ENTITY(self->player), damage, LF_DAMAGE_SOURCE_ACTION, NULL);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Public                                                               */

/*
 * lf_entity_manager_spawn_enemy:
 * A run-time enemy with the next dynamic load id, on the ground below
 * @feet for walkers.
 */
LfEnemy *
lf_entity_manager_spawn_enemy(
	LfEntityManager  *self,
	gint              mobile_id,
	const gfloat     *feet,
	GError          **error
){
	g_autoptr(LfEnemy) enemy = NULL;
	gfloat position[3];

	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);
	g_return_val_if_fail(feet != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (self->catalog == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no enemy catalog (MONSTER.BSA and the enemy tables are needed)");
		return NULL;
	}
	enemy = lf_enemy_new(self->catalog, mobile_id, LF_MOBILE_GENDER_UNSPECIFIED,
	                     player_level(self), self->random, error);
	if (enemy == NULL)
		return NULL;
	lf_entity_set_load_id(LF_ENTITY(enemy), self->next_dynamic_id++);
	load_sprite(self, enemy);
	position[0] = feet[0];
	position[1] = feet[1];
	position[2] = feet[2];
	place_on_ground(self, enemy, position);
	lf_entity_set_position(LF_ENTITY(enemy), position);
	add_full(self, LF_ENTITY(enemy), FALSE);
	return enemy;
}

/*
 * ray_cylinder:
 * Distance along the ray (origin @o, unit direction @d) to the upright
 * cylinder at @base of @radius and @height, or a negative value for a
 * miss.  A ray starting inside hits at 0.
 */
static gfloat
ray_cylinder(
	const gfloat *o,
	const gfloat *d,
	const gfloat *base,
	gfloat        radius,
	gfloat        height
){
	gfloat ox;
	gfloat oz;
	gfloat a;
	gfloat b;
	gfloat c;
	gfloat disc;
	gfloat best;
	gfloat t;
	gfloat y;
	gint i;

	ox = o[0] - base[0];
	oz = o[2] - base[2];

	/* inside already */
	if (ox * ox + oz * oz <= radius * radius && o[1] >= base[1] && o[1] <= base[1] + height)
		return 0.0f;

	best = -1.0f;

	/* --- the side --- */
	a = d[0] * d[0] + d[2] * d[2];
	if (a > 1e-8f) {
		b = 2.0f * (ox * d[0] + oz * d[2]);
		c = ox * ox + oz * oz - radius * radius;
		disc = b * b - 4.0f * a * c;
		if (disc >= 0.0f) {
			t = (-b - sqrtf(disc)) / (2.0f * a);
			y = o[1] + d[1] * t;
			if (t >= 0.0f && y >= base[1] && y <= base[1] + height)
				best = t;
		}
	}

	/* --- the caps --- */
	if (fabsf(d[1]) > 1e-8f) {
		for (i = 0; i < 2; i++) {
			gfloat cap;
			gfloat x;
			gfloat z;

			cap = base[1] + (i == 0 ? 0.0f : height);
			t = (cap - o[1]) / d[1];
			if (t < 0.0f)
				continue;
			x = ox + d[0] * t;
			z = oz + d[2] * t;
			if (x * x + z * z <= radius * radius && (best < 0.0f || t < best))
				best = t;
		}
	}
	return best;
}

LfEntity *
lf_entity_manager_raycast(
	LfEntityManager *self,
	const gfloat    *origin,
	const gfloat    *direction,
	gfloat           max_distance,
	gboolean         alive_only,
	gfloat          *out_distance
){
	LfEntity *best;
	gfloat best_distance;
	gfloat unit[3];
	gfloat length;
	guint i;

	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);
	g_return_val_if_fail(origin != NULL && direction != NULL, NULL);

	length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	               direction[2] * direction[2]);
	if (length < 1e-6f || !(max_distance > 0.0f))
		return NULL;
	unit[0] = direction[0] / length;
	unit[1] = direction[1] / length;
	unit[2] = direction[2] / length;

	best = NULL;
	best_distance = max_distance;
	for (i = 0; i < self->entities->len; i++) {
		LfEntity *entity;
		gfloat feet[3];
		gfloat height;
		gfloat t;

		entity = (LfEntity *)g_ptr_array_index(self->entities, i);
		if (alive_only && lf_entity_is_dead(entity))
			continue;
		lf_entity_get_position(entity, feet);
		height = LF_PLAYER_MOTOR_STANDING_HEIGHT;
		/* an enemy built without a sprite keeps the standing height */
		if (LF_IS_ENEMY(entity) && lf_enemy_get_billboard(LF_ENEMY(entity)) != NULL)
			lf_mobile_billboard_get_size(lf_enemy_get_billboard(LF_ENEMY(entity)), NULL, &height);
		t = ray_cylinder(origin, unit, feet, LF_ENEMY_AI_RADIUS, MAX(height, 0.1f));
		if (t >= 0.0f && t <= best_distance) {
			best = entity;
			best_distance = t;
		}
	}
	if (best != NULL && out_distance != NULL)
		*out_distance = best_distance;
	return best;
}

/* every enemy's AI (with its animation) in list order */
void
lf_entity_manager_update(
	LfEntityManager *self,
	gfloat           delta
){
	g_autoptr(GPtrArray) snapshot = NULL;
	guint i;

	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));

	if (!isfinite(delta) || delta <= 0.0f)
		return;
	/* handlers (deaths, scripts) may change the list while it runs */
	snapshot = g_ptr_array_new_full(self->entities->len, g_object_unref);
	for (i = 0; i < self->entities->len; i++)
		g_ptr_array_add(snapshot, g_object_ref(g_ptr_array_index(self->entities, i)));
	for (i = 0; i < snapshot->len; i++) {
		LfEntity *entity;

		entity = (LfEntity *)g_ptr_array_index(snapshot, i);
		if (LF_IS_ENEMY(entity) && lf_enemy_get_ai(LF_ENEMY(entity)) != NULL &&
		    g_ptr_array_find(self->entities, entity, NULL))
			lf_enemy_ai_update(lf_enemy_get_ai(LF_ENEMY(entity)), self, delta);
	}
}

/* a new game or a load: nothing active, nothing remembered */
void
lf_entity_manager_clear(LfEntityManager *self)
{
	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));

	drop_active(self);
	g_hash_table_remove_all(self->spaces);
	g_hash_table_remove_all(self->hurt21);
	g_hash_table_remove_all(self->wild_records);
	g_clear_pointer(&self->space_key, g_free);
	self->next_dynamic_id = LF_ENTITY_DYNAMIC_LOAD_ID_BASE + 1;
}

/* g_ptr_array_sort() order of string keys */
static gint
compare_key_strings(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar *const *)a, *(const gchar *const *)b);
}

GVariant *
lf_entity_manager_save_state(LfEntityManager *self)
{
	GVariantBuilder spaces;
	GVariantDict dict;
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);

	store_active(self);
	g_variant_builder_init(&spaces, G_VARIANT_TYPE_VARDICT);
	g_hash_table_iter_init(&iter, self->spaces);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&spaces, "{sv}", (const gchar *)key, (GVariant *)value);

	/* pack gaps: the streamed pixels' enemies (World of Daggerfall's
	 * camps), active and remembered, by load id; store_active() put the
	 * active ones among the remembered */
	{
		g_autoptr(GPtrArray) keys = NULL;
		GVariantBuilder wild;
		guint i;

		keys = g_hash_table_get_keys_as_ptr_array(self->wild_records);
		g_ptr_array_sort(keys, compare_key_strings);
		g_variant_builder_init(&wild, G_VARIANT_TYPE_VARDICT);
		for (i = 0; i < keys->len; i++)
			g_variant_builder_add(&wild, "{sv}", (const gchar *)g_ptr_array_index(keys, i),
			                      (GVariant *)g_hash_table_lookup(self->wild_records,
			                                                      g_ptr_array_index(keys, i)));
		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert_value(&dict, "wild", g_variant_builder_end(&wild));
	}
	g_variant_dict_insert_value(&dict, "spaces", g_variant_builder_end(&spaces));
	g_variant_dict_insert(&dict, "next-dynamic-id", "t", self->next_dynamic_id);
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/*
 * validate_record:
 * One saved enemy: an a{sv} with a known mobile id whose state restores
 * onto a scratch enemy (with a catalog; without one only the shape is
 * checked).
 */
static gboolean
validate_record(
	LfEntityManager      *self,
	const gchar          *space,
	const gchar          *key,
	GVariant             *record,
	LfItemTemplateTable  *templates,
	GError              **error
){
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEnemy) scratch = NULL;
	g_autoptr(GError) local = NULL;
	guint64 load_id;
	guint64 stored;

	if (!g_ascii_string_to_unsigned(key, 10, 0, G_MAXUINT64, &load_id, NULL) ||
	    !g_variant_is_of_type(record, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(record, "load-id", "t", &stored) || stored != load_id ||
	    record_mobile_id(record) < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity manager state: space \"%s\": record \"%s\" is malformed", space, key);
		return FALSE;
	}
	if (self->catalog == NULL)
		return TRUE;
	random = lf_random_new(0);
	scratch = lf_enemy_new(self->catalog, record_mobile_id(record), record_gender(record), 1,
	                       random, &local);
	if (scratch == NULL ||
	    !lf_entity_restore_state(LF_ENTITY(scratch), record, templates, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity manager state: space \"%s\": record \"%s\": %s", space, key,
		            local != NULL ? local->message : "unknown enemy");
		return FALSE;
	}
	return TRUE;
}

/*
 * lf_entity_manager_restore_state:
 * Validates every record first, then replaces the remembered spaces and
 * rebuilds the active one from them.
 */
gboolean
lf_entity_manager_restore_state(
	LfEntityManager      *self,
	GVariant             *state,
	LfItemTemplateTable  *templates,
	GError              **error
){
	g_autoptr(GVariant) spaces = NULL;
	g_autoptr(GVariant) wild = NULL;
	g_autoptr(GHashTable) table = NULL;
	g_autoptr(GHashTable) wild_table = NULL;
	GVariantIter iter;
	const gchar *space;
	GVariant *records;
	guint64 next_id;

	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- shape --- */
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(state, "next-dynamic-id", "t", &next_id) ||
	    next_id <= LF_ENTITY_DYNAMIC_LOAD_ID_BASE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity manager state: \"next-dynamic-id\" missing or invalid");
		return FALSE;
	}
	spaces = g_variant_lookup_value(state, "spaces", G_VARIANT_TYPE_VARDICT);
	if (spaces == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity manager state: \"spaces\" missing");
		return FALSE;
	}

	/* --- every record, before anything changes --- */
	table = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_variant_unref);
	g_variant_iter_init(&iter, spaces);
	while (g_variant_iter_next(&iter, "{&sv}", &space, &records)) {
		g_autoptr(GVariant) owned = records;
		GVariantBuilder kept;
		GVariantIter inner;
		const gchar *key;
		GVariant *record;

		if (!g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "entity manager state: space \"%s\" is not a dictionary", space);
			return FALSE;
		}
		/*
		 * An unknown mobile id is omitted and logged. The rest of the
		 * space still loads. A malformed record still fails the restore.
		 * The stored variant is rebuilt so a later populate does not
		 * meet the skipped record again.
		 */
		g_variant_builder_init(&kept, G_VARIANT_TYPE_VARDICT);
		g_variant_iter_init(&inner, owned);
		while (g_variant_iter_next(&inner, "{&sv}", &key, &record)) {
			g_autoptr(GVariant) owned_record = record;

			if (!record_shape_ok(key, owned_record)) {
				g_variant_builder_clear(&kept);
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "entity manager state: space \"%s\": record \"%s\" is malformed",
				            space, key);
				return FALSE;
			}
			if (record_unknown_enemy(self, owned_record)) {
				g_warning("entity manager: space \"%s\": record \"%s\": unknown enemy id %d skipped",
				          space, key, record_mobile_id(owned_record));
				continue;
			}
			if (!validate_record(self, space, key, owned_record, templates, error)) {
				g_variant_builder_clear(&kept);
				return FALSE;
			}
			g_variant_builder_add(&kept, "{sv}", key, owned_record);
		}
		g_hash_table_replace(table, g_strdup(space),
		                     g_variant_ref_sink(g_variant_builder_end(&kept)));
	}

	/* --- pack gaps: the streamed pixels' enemies (optional: a state
	 * written by hand or before the section's version 6 has none) --- */
	wild_table = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_variant_unref);
	wild = g_variant_lookup_value(state, "wild", NULL);
	if (wild != NULL && !g_variant_is_of_type(wild, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity manager state: \"wild\" is not a dictionary");
		return FALSE;
	}
	if (wild != NULL) {
		const gchar *key;
		GVariant *record;

		g_variant_iter_init(&iter, wild);
		while (g_variant_iter_next(&iter, "{&sv}", &key, &record)) {
			g_autoptr(GVariant) owned_record = record;

			if (!record_shape_ok(key, owned_record)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "entity manager state: wild record \"%s\" is malformed", key);
				return FALSE;
			}
			if (record_unknown_enemy(self, owned_record)) {
				g_warning("entity manager: wild record \"%s\": unknown enemy id %d skipped", key,
				          record_mobile_id(owned_record));
				continue;
			}
			if (!validate_record(self, "wild", key, owned_record, templates, error))
				return FALSE;
			g_hash_table_replace(wild_table, g_strdup(key), g_variant_ref(owned_record));
		}
	}

	/* --- apply --- */
	drop_active(self);
	g_hash_table_unref(self->spaces);
	self->spaces = (GHashTable *)g_steal_pointer(&table);
	self->next_dynamic_id = next_id;
	g_hash_table_remove_all(self->hurt21);
	g_free(self->space_key);
	self->space_key = self->world != NULL ? lf_world_get_space_key(self->world) : NULL;
	/* the streamed pixels' enemies come back as saved when their pixels
	 * load: the dead stay dead (pack gaps) */
	g_hash_table_unref(self->wild_records);
	self->wild_records = (GHashTable *)g_steal_pointer(&wild_table);
	populate(self);
	populate_pixels(self);
	return TRUE;
}

/* presentation: every billboard, corpses included */
void
lf_entity_manager_draw(
	LfEntityManager *self,
	LfAssets        *assets,
	const gfloat    *eye
){
	guint i;

	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));
	g_return_if_fail(LF_IS_ASSETS(assets));
	g_return_if_fail(eye != NULL);

	for (i = 0; i < self->entities->len; i++) {
		LfEntity *entity;
		gfloat feet[3];

		entity = (LfEntity *)g_ptr_array_index(self->entities, i);
		if (!LF_IS_ENEMY(entity))
			continue;
		if (lf_enemy_get_billboard(LF_ENEMY(entity)) == NULL || !lf_enemy_is_drawn(LF_ENEMY(entity)))
			continue;
		lf_entity_get_position(entity, feet);
		lf_mobile_billboard_draw(lf_enemy_get_billboard(LF_ENEMY(entity)), assets, feet,
		                         lf_entity_get_yaw(entity), eye);
	}
}

void
lf_entity_manager_release_gpu(LfEntityManager *self)
{
	guint i;

	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));

	for (i = 0; i < self->entities->len; i++) {
		LfEntity *entity;

		entity = (LfEntity *)g_ptr_array_index(self->entities, i);
		if (LF_IS_ENEMY(entity) && lf_enemy_get_billboard(LF_ENEMY(entity)) != NULL)
			lf_mobile_billboard_release_gpu(lf_enemy_get_billboard(LF_ENEMY(entity)));
	}
}

/* M12 (U12.5): a delve run's instance starts afresh */
void
lf_entity_manager_set_spawn_filter(
	LfEntityManager     *self,
	LfEntitySpawnFilter  filter,
	gpointer             user_data
){
	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));

	self->spawn_filter = filter;
	self->spawn_filter_data = filter != NULL ? user_data : NULL;
}

gboolean
lf_entity_manager_forget_space(
	LfEntityManager *self,
	const gchar     *space_key
){
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), FALSE);
	g_return_val_if_fail(space_key != NULL, FALSE);

	if (g_strcmp0(self->space_key, space_key) == 0)
		return FALSE;
	return g_hash_table_remove(self->spaces, space_key);
}

/* M17 (U17.1): remembered inventories need the session's item templates */
void
lf_entity_manager_set_item_templates(
	LfEntityManager     *self,
	LfItemTemplateTable *templates
){
	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));

	g_set_object(&self->templates, templates);
}

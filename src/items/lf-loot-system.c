/*
 * lf-loot-system.c - the containers of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.4 (items).  The registry (constructor, accessors, add, translate,
 * signals) is the M3 contract's (U3.0); U3.4 adds following the world,
 * treasure piles, corpses, drops, picking, taking, state and drawing.
 * Treasure placement ports Daggerfall Unity's RDBLayout.
 * AddRandomTreasure / AssignFixedTreasure, corpses EnemyDeath and
 * GameObjectHelper.CreateLootableCorpseMarker, drops
 * GameObjectHelper.CreateDroppedLootContainer (MIT, Copyright (c)
 * 2009-2023 Daggerfall Workshop).  See docs/items/loot.org and
 * docs/items/containers.org.
 *
 * Space records: the containers of the active space are live objects
 * in `containers`; leaving a space moves them (all kinds) into
 * `spaces[key]`, entering takes them back.  A treasure pile that was
 * emptied is removed and its load id goes into `removed[key]`, so the
 * marker never spawns it again.  First visits create the piles of the
 * scene's treasure spawns and roll their contents once.
 */

#include "librefall.h"
#include "items/lf-items-private.h"
#include "feel/lf-arrow-sprite-private.h"
#include "world/lf-lighting-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

/* pick boxes around a container's bottom centre, in metres */
/* a stuck arrow's sprite, metres (G9; the pile is its centre) */
#define STUCK_ARROW_WIDTH  (0.5f)
#define STUCK_ARROW_HEIGHT (0.25f)
#define PILE_HALF_WIDTH   (0.45f)
#define PILE_HEIGHT       (0.9f)
#define CORPSE_HALF_WIDTH (0.7f)
#define CORPSE_HEIGHT     (0.7f)

struct _LfLootSystem {
	GObject              parent_instance;

	LfHookBus           *hooks;       /* owned */
	LfWorld             *world;       /* weak */
	LfItemTemplateTable *templates;   /* owned, nullable */
	LfLootGenerator     *generator;   /* owned, nullable */
	LfRandom            *random;      /* owned */
	LfPlayer            *player;      /* owned, nullable */
	GPtrArray           *containers;  /* LfContainer (owned), active space */

	gchar               *active_key;  /* nullable before the first space */
	GHashTable          *spaces;      /* key -> GPtrArray of LfContainer */
	GHashTable          *removed;     /* key -> GArray of guint64 */
	guint64              next_drop;   /* counter below DROP_LOAD_ID_BASE */
	gulong               space_handler;
	gint                 gold_limit;  /* M11 (U11.5): -1 none */
	LfLootFilter        *filter;      /* M21 (U21.4): owned, never NULL after new */
	gboolean             auto_take;   /* M21 (U21.4): take on opening */

	/* the streamed overworld's treasure markers (World of Daggerfall's
	 * camps): placed as their map pixel loads, kept aside as it unloads */
	LfOverworld         *overworld;   /* weak: whose pixel signals are connected */
	gulong               pixel_loaded_handler;
	gulong               pixel_unloaded_handler;
	GHashTable          *wild;        /* LfContainer -> pixel key + 1 (active) */
	GHashTable          *wild_pixels; /* pixel key + 1 of the pixels placed */
	GHashTable          *wild_kept;   /* guint64 load id -> LfContainer of a pixel left */

	/* presentation */
	LrgBillboardBatch   *batch;       /* owned, nullable */
	GHashTable          *materials;   /* (archive << 8 | record) -> material + 1 */
	gboolean             dirty;
};

G_DEFINE_FINAL_TYPE(LfLootSystem, lf_loot_system, G_TYPE_OBJECT)

enum {
	SIGNAL_CONTAINER_ADDED,
	SIGNAL_CONTAINER_REMOVED,
	SIGNAL_REMOTE_TAKE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_loot_system_dispose(GObject *object)
{
	LfLootSystem *self;

	self = LF_LOOT_SYSTEM(object);
	if (self->world != NULL && self->space_handler != 0)
		g_signal_handler_disconnect(self->world, self->space_handler);
	self->space_handler = 0;
	if (self->overworld != NULL) {
		g_signal_handler_disconnect(self->overworld, self->pixel_loaded_handler);
		g_signal_handler_disconnect(self->overworld, self->pixel_unloaded_handler);
	}
	g_clear_weak_pointer(&self->overworld);
	if (self->containers != NULL)
		g_ptr_array_set_size(self->containers, 0);
	g_hash_table_remove_all(self->wild);
	g_hash_table_remove_all(self->wild_kept);
	if (self->spaces != NULL)
		g_hash_table_remove_all(self->spaces);
	g_clear_weak_pointer(&self->world);
	g_clear_object(&self->templates);
	g_clear_object(&self->generator);
	g_clear_object(&self->random);
	g_clear_object(&self->player);
	g_clear_object(&self->hooks);
	g_clear_object(&self->batch);
	g_clear_object(&self->filter);
	G_OBJECT_CLASS(lf_loot_system_parent_class)->dispose(object);
}

static void
lf_loot_system_finalize(GObject *object)
{
	LfLootSystem *self;

	self = LF_LOOT_SYSTEM(object);
	g_ptr_array_unref(self->containers);
	g_hash_table_unref(self->spaces);
	g_hash_table_unref(self->removed);
	g_hash_table_unref(self->materials);
	g_hash_table_unref(self->wild);
	g_hash_table_unref(self->wild_pixels);
	g_hash_table_unref(self->wild_kept);
	g_free(self->active_key);
	G_OBJECT_CLASS(lf_loot_system_parent_class)->finalize(object);
}

static void
lf_loot_system_class_init(LfLootSystemClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_loot_system_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_loot_system_finalize;

	/**
	 * LfLootSystem::container-added:
	 * @loot: the loot system
	 * @container: the #LfContainer
	 */
	signals[SIGNAL_CONTAINER_ADDED] = g_signal_new("container-added", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_CONTAINER);

	/**
	 * LfLootSystem::container-removed:
	 * @loot: the loot system
	 * @container: the #LfContainer
	 */
	signals[SIGNAL_CONTAINER_REMOVED] = g_signal_new("container-removed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_CONTAINER);

	/**
	 * LfLootSystem::remote-take:
	 * @loot: the loot system
	 * @container: the remote #LfContainer
	 * @item: the #LfItem asked for
	 *
	 * The player takes from a remote container (M17): a handler sends
	 * the request and returns %TRUE; nothing moves here.
	 *
	 * Returns: %TRUE when a handler took care of it
	 */
	signals[SIGNAL_REMOTE_TAKE] = g_signal_new("remote-take", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, g_signal_accumulator_true_handled, NULL, NULL, G_TYPE_BOOLEAN, 2,
		LF_TYPE_CONTAINER, LF_TYPE_ITEM);
}

static void
lf_loot_system_init(LfLootSystem *self)
{
	self->containers = g_ptr_array_new_with_free_func(g_object_unref);
	self->gold_limit = -1;
	self->filter = lf_loot_filter_new("classic");
	self->auto_take = TRUE;
	self->spaces = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                     (GDestroyNotify)g_ptr_array_unref);
	self->removed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                      (GDestroyNotify)g_array_unref);
	self->materials = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->wild = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->wild_pixels = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->wild_kept = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
	self->dirty = TRUE;
}

/* =========================================================================
 * Following the world
 * ========================================================================= */

static void
place_pixels(LfLootSystem *self);

/*
 * on_space_changed:
 * The world finished a transition: hand its key, the scene's spawns and
 * the location's dungeon type to lf_loot_system_enter_space().
 */
static void
on_space_changed(
	LfWorld  *world,
	LfSpace   space,
	LfSpace   previous,
	gpointer  user_data
){
	g_autofree gchar *key = NULL;
	g_autoptr(GArray) spawns = NULL;
	LfLocation *location;
	LfScene *scene;
	gint dungeon_type;
	guint count;
	guint i;

	(void)previous;
	key = lf_world_get_space_key(world);
	spawns = g_array_new(FALSE, FALSE, sizeof(LfSceneSpawn));
	scene = lf_world_get_scene(world);
	if (scene != NULL) {
		count = lf_scene_get_spawn_count(scene);
		for (i = 0; i < count; i++) {
			const LfSceneSpawn *spawn;

			spawn = lf_scene_get_spawn(scene, i);
			if (spawn != NULL)
				g_array_append_val(spawns, *spawn);
		}
	}
	dungeon_type = -1;
	location = lf_world_get_location(world);
	if (space == LF_SPACE_DUNGEON && location != NULL)
		dungeon_type = (gint)lf_location_get_summary(location)->dungeon_type;

	lf_loot_system_enter_space(LF_LOOT_SYSTEM(user_data), key,
	                           (const LfSceneSpawn *)(gpointer)spawns->data, spawns->len, dungeon_type);
	place_pixels(LF_LOOT_SYSTEM(user_data));
}

LfLootSystem *
lf_loot_system_new(
	LfHookBus           *hooks,
	LfWorld             *world,
	LfItemTemplateTable *templates,
	LfLootGenerator     *generator,
	LfRandom            *random
){
	LfLootSystem *self;

	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(world == NULL || LF_IS_WORLD(world), NULL);
	g_return_val_if_fail(templates == NULL || LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(generator == NULL || LF_IS_LOOT_GENERATOR(generator), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	self = (LfLootSystem *)g_object_new(LF_TYPE_LOOT_SYSTEM, NULL);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->random = (LfRandom *)g_object_ref(random);
	lf_loot_filter_set_hooks(self->filter, hooks);
	if (templates != NULL)
		self->templates = (LfItemTemplateTable *)g_object_ref(templates);
	if (generator != NULL)
		self->generator = (LfLootGenerator *)g_object_ref(generator);
	if (world != NULL) {
		g_set_weak_pointer(&self->world, world);
		self->space_handler = g_signal_connect(world, "space-changed",
		                                       G_CALLBACK(on_space_changed), self);
	}
	return self;
}

void
lf_loot_system_set_player(
	LfLootSystem *self,
	LfPlayer     *player
){
	g_return_if_fail(LF_IS_LOOT_SYSTEM(self));
	g_return_if_fail(player == NULL || LF_IS_PLAYER(player));

	g_set_object(&self->player, player);

	/* M21 (U21.4): the career of the player decides what is usable */
	lf_loot_filter_set_usable_func(self->filter, player != NULL ? lf_loot_item_default_usable : NULL,
	                               player != NULL ? g_object_ref(player) : NULL,
	                               player != NULL ? g_object_unref : NULL);
}

guint
lf_loot_system_get_count(LfLootSystem *self)
{
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), 0);

	return self->containers->len;
}

LfContainer *
lf_loot_system_get_container(
	LfLootSystem *self,
	guint         index
){
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), NULL);

	if (index >= self->containers->len)
		return NULL;
	return (LfContainer *)g_ptr_array_index(self->containers, index);
}

LfContainer *
lf_loot_system_find(
	LfLootSystem *self,
	guint64       load_id
){
	guint i;

	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), NULL);

	for (i = 0; i < self->containers->len; i++) {
		LfContainer *container;

		container = (LfContainer *)g_ptr_array_index(self->containers, i);
		if (lf_container_get_load_id(container) == load_id)
			return container;
	}
	return NULL;
}

void
lf_loot_system_add(
	LfLootSystem *self,
	LfContainer  *container
){
	g_return_if_fail(LF_IS_LOOT_SYSTEM(self));
	g_return_if_fail(LF_IS_CONTAINER(container));

	g_ptr_array_add(self->containers, g_object_ref(container));
	self->dirty = TRUE;
	g_signal_emit(self, signals[SIGNAL_CONTAINER_ADDED], 0, container);
}

/* moves every container of the space with the floating origin */
void
lf_loot_system_translate(
	LfLootSystem *self,
	const gfloat *offset
){
	guint i;

	g_return_if_fail(LF_IS_LOOT_SYSTEM(self));
	g_return_if_fail(offset != NULL);

	for (i = 0; i < self->containers->len; i++) {
		LfContainer *container;
		gfloat position[3];

		container = (LfContainer *)g_ptr_array_index(self->containers, i);
		lf_container_get_position(container, position);
		position[0] += offset[0];
		position[1] += offset[1];
		position[2] += offset[2];
		lf_container_set_position(container, position);
	}
	self->dirty = TRUE;
}

/* the player's level (1 without a player) */
static gint
player_level(LfLootSystem *self)
{
	if (self->player == NULL)
		return 1;
	return MAX(lf_entity_get_level(LF_ENTITY(self->player)), 1);
}

/*
 * emit_generated:
 * M11 (U11.1): LF_HOOK_LOOT_GENERATED, a transform over a freshly filled
 * container (subject): gear tiers roll there, mods may change the items.
 * Fields: "kind" (the container kind's nick), "load-id", "level" (the
 * player's), "dungeon-type" (piles, -1 else), "mobile-id" and
 * "enemy-level" (bodies, -1 else); M11 (U11.2): "rank" (the foe's
 * LfFoeRank nick, bodies; "" for piles).
 */
static void
emit_generated(
	LfLootSystem *self,
	LfContainer  *container,
	gint          dungeon_type,
	LfEnemy      *enemy
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->hooks == NULL)
		return;
	event = lf_hook_event_new(LF_HOOK_LOOT_GENERATED);
	lf_hook_event_set_subject(event, G_OBJECT(container));
	lf_hook_event_set_string(event, "kind",
	                         lf_enum_to_nick(LF_TYPE_CONTAINER_KIND, (gint)lf_container_get_kind(container)));
	lf_hook_event_set_int(event, "load-id", (gint64)lf_container_get_load_id(container));
	lf_hook_event_set_int(event, "level", player_level(self));
	lf_hook_event_set_int(event, "dungeon-type", dungeon_type);
	lf_hook_event_set_int(event, "mobile-id", enemy != NULL ? lf_enemy_get_mobile_id(enemy) : -1);
	lf_hook_event_set_int(event, "enemy-level",
	                      enemy != NULL ? lf_entity_get_level(LF_ENTITY(enemy)) : -1);
	lf_hook_event_set_string(event, "rank",
	                         enemy != NULL ? lf_enum_to_nick(LF_TYPE_FOE_RANK, (gint)lf_enemy_get_rank(enemy))
	                                       : "");
	lf_hook_bus_emit(self->hooks, event);
}

/* loot follows the player's gender before every roll */
static void
sync_gender(LfLootSystem *self)
{
	if (self->generator != NULL && self->player != NULL)
		lf_loot_generator_set_player_gender(self->generator,
		                                    lf_entity_get_gender(LF_ENTITY(self->player)));
}

/* removes every active container, reporting each */
static void
drop_active(LfLootSystem *self)
{
	g_autoptr(GPtrArray) old = NULL;
	guint i;

	old = self->containers;
	self->containers = g_ptr_array_new_with_free_func(g_object_unref);
	g_hash_table_remove_all(self->wild);
	g_hash_table_remove_all(self->wild_pixels);
	for (i = 0; i < old->len; i++)
		g_signal_emit(self, signals[SIGNAL_CONTAINER_REMOVED], 0, g_ptr_array_index(old, i));
	self->dirty = TRUE;
}

/* the removed-pile list of @key, created on demand */
static GArray *
removed_for(
	LfLootSystem *self,
	const gchar  *key
){
	GArray *list;

	list = (GArray *)g_hash_table_lookup(self->removed, key);
	if (list == NULL) {
		list = g_array_new(FALSE, FALSE, sizeof(guint64));
		g_hash_table_insert(self->removed, g_strdup(key), list);
	}
	return list;
}

/* TRUE when @load_id was emptied and removed in @key */
static gboolean
was_removed(
	LfLootSystem *self,
	const gchar  *key,
	guint64       load_id
){
	GArray *list;
	guint i;

	list = (GArray *)g_hash_table_lookup(self->removed, key);
	for (i = 0; list != NULL && i < list->len; i++)
		if (g_array_index(list, guint64, i) == load_id)
			return TRUE;
	return FALSE;
}

/*
 * place_treasure:
 * One pile at a treasure spawn (DFU AddRandomTreasure): random piles
 * draw an icon from the treasure icons, fixed piles keep their own
 * TEXTURE.216 record; both roll the dungeon's treasure.
 */
static LfContainer *
place_treasure(
	LfLootSystem       *self,
	const LfSceneSpawn *spawn,
	gint                dungeon_type
){
	g_autoptr(LfContainer) pile = NULL;
	gint archive;
	gint record;

	pile = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, spawn->load_id, spawn->position);
	archive = 216;
	record = 0;
	if (spawn->kind == LF_SPAWN_KIND_FIXED_TREASURE) {
		archive = spawn->texture_archive;
		record = spawn->texture_record;
	} else if (self->generator != NULL) {
		lf_loot_generator_pick_treasure_icon(self->generator, self->random, &archive, &record);
	}
	lf_container_set_texture(pile, archive, record);

	if (self->generator != NULL) {
		sync_gender(self);
		lf_loot_generator_generate_treasure(self->generator, dungeon_type, player_level(self),
		                                    self->random, lf_container_get_items(pile));
		emit_generated(self, pile, dungeon_type, NULL);
	}
	lf_container_set_generated(pile, TRUE);
	lf_loot_system_add(self, pile);
	return pile;
}

/* takes @key's remembered containers out of the records (transfer full), or NULL */
static GPtrArray *
take_space(
	LfLootSystem *self,
	const gchar  *key
){
	gpointer stolen_key;
	gpointer stored;

	if (!g_hash_table_steal_extended(self->spaces, key, &stolen_key, &stored))
		return NULL;
	g_free(stolen_key);
	return (GPtrArray *)stored;
}

/*
 * lf_loot_system_enter_space:
 * Stores the active containers under the old key, then brings back the
 * new key's containers or, on a first visit, creates its piles.
 */
void
lf_loot_system_enter_space(
	LfLootSystem       *self,
	const gchar        *key,
	const LfSceneSpawn *spawns,
	guint               n_spawns,
	gint                dungeon_type
){
	GPtrArray *stored;
	guint i;

	g_return_if_fail(LF_IS_LOOT_SYSTEM(self));
	g_return_if_fail(key != NULL);
	g_return_if_fail(spawns != NULL || n_spawns == 0);

	/* --- remember what the space left holds --- */
	if (self->active_key != NULL) {
		GPtrArray *keep;

		keep = g_ptr_array_new_with_free_func(g_object_unref);
		for (i = 0; i < self->containers->len; i++) {
			LfContainer *container;

			container = (LfContainer *)g_ptr_array_index(self->containers, i);
			/* a streamed pixel's pile waits for its pixel */
			if (g_hash_table_contains(self->wild, container)) {
				guint64 *id;

				id = g_new(guint64, 1);
				*id = lf_container_get_load_id(container);
				g_hash_table_replace(self->wild_kept, id, g_object_ref(container));
				continue;
			}
			if (!lf_container_get_remote(container))
				g_ptr_array_add(keep, g_object_ref(container));
		}
		g_hash_table_replace(self->spaces, g_strdup(self->active_key), keep);
	}
	drop_active(self);
	g_free(self->active_key);
	self->active_key = g_strdup(key);

	/* --- a known space comes back as it was left --- */
	stored = take_space(self, key);
	if (stored != NULL) {
		for (i = 0; i < stored->len; i++)
			lf_loot_system_add(self, (LfContainer *)g_ptr_array_index(stored, i));
		g_ptr_array_unref(stored);
		return;
	}

	/* --- first visit: the scene's treasure piles --- */
	for (i = 0; i < n_spawns; i++) {
		if (spawns[i].kind != LF_SPAWN_KIND_RANDOM_TREASURE &&
		    spawns[i].kind != LF_SPAWN_KIND_FIXED_TREASURE)
			continue;
		if (was_removed(self, key, spawns[i].load_id))
			continue;
		(void)place_treasure(self, &spawns[i], dungeon_type);
	}
}

/* ------------------------------------------------------------------ */
/* The streamed overworld's treasure                                    */

#define EXTERIOR_KEY "exterior"
#define LOCAL_KEY    "lf-loot-wild-local"

static gpointer
pixel_key(
	gint x,
	gint y
){
	return GINT_TO_POINTER(y * LF_MAP_PIXEL_WIDTH + x + 1);
}

/*
 * place_pixel:
 * The treasure markers of a loaded map pixel's scene (World of
 * Daggerfall's camps: lf_wod_locations_instantiate()) become piles, as a
 * dungeon's do on a first visit; a pile met before comes back as it was
 * left (where its pixel is now), an emptied one stays gone.
 */
static void
place_pixel(
	LfLootSystem *self,
	LfOverworld  *overworld,
	gint          x,
	gint          y
){
	LfScene *scene;
	gfloat origin[3];
	guint count;
	guint i;

	if (g_hash_table_contains(self->wild_pixels, pixel_key(x, y)))
		return;
	scene = lf_overworld_get_pixel_scene(overworld, x, y);
	if (scene == NULL || !lf_overworld_get_pixel_scene_origin(overworld, x, y, origin))
		return;
	g_hash_table_add(self->wild_pixels, pixel_key(x, y));

	count = lf_scene_get_spawn_count(scene);
	for (i = 0; i < count; i++) {
		const LfSceneSpawn *marker;
		LfSceneSpawn spawn;
		LfContainer *pile;
		gpointer kept;
		gpointer stolen;
		guint64 load_id;

		marker = lf_scene_get_spawn(scene, i);
		if (marker->kind != LF_SPAWN_KIND_RANDOM_TREASURE && marker->kind != LF_SPAWN_KIND_FIXED_TREASURE)
			continue;
		spawn = *marker;
		spawn.position[0] += origin[0];
		spawn.position[1] += origin[1];
		spawn.position[2] += origin[2];
		load_id = spawn.load_id;
		if (g_hash_table_steal_extended(self->wild_kept, &load_id, &stolen, &kept)) {
			g_autoptr(LfContainer) back = (LfContainer *)kept;

			g_free(stolen);
			lf_container_set_position(back, spawn.position);
			lf_loot_system_add(self, back);
			g_hash_table_insert(self->wild, back, pixel_key(x, y));
			continue;
		}
		if (was_removed(self, EXTERIOR_KEY, load_id))
			continue;
		pile = place_treasure(self, &spawn, -1);
		g_hash_table_insert(self->wild, pile, pixel_key(x, y));
	}
}

/* a map pixel unloaded: its piles wait for it */
static void
keep_pixel(
	LfLootSystem *self,
	gint          x,
	gint          y
){
	gpointer key;
	guint i;

	key = pixel_key(x, y);
	if (!g_hash_table_remove(self->wild_pixels, key))
		return;
	for (i = self->containers->len; i > 0; i--) {
		g_autoptr(LfContainer) container = NULL;
		guint64 *id;

		container = (LfContainer *)g_object_ref(g_ptr_array_index(self->containers, i - 1));
		if (g_hash_table_lookup(self->wild, container) != key)
			continue;
		id = g_new(guint64, 1);
		*id = lf_container_get_load_id(container);
		g_hash_table_replace(self->wild_kept, id, g_object_ref(container));
		g_hash_table_remove(self->wild, container);
		g_ptr_array_remove_index(self->containers, i - 1);
		self->dirty = TRUE;
		g_signal_emit(self, signals[SIGNAL_CONTAINER_REMOVED], 0, container);
	}
}

static void
on_pixel_loaded(
	LfOverworld *overworld,
	gint         x,
	gint         y,
	gpointer     user_data
){
	LfLootSystem *self;

	self = LF_LOOT_SYSTEM(user_data);
	if (g_strcmp0(self->active_key, EXTERIOR_KEY) == 0)
		place_pixel(self, overworld, x, y);
}

static void
on_pixel_unloaded(
	LfOverworld *overworld,
	gint         x,
	gint         y,
	gpointer     user_data
){
	(void)overworld;
	keep_pixel(LF_LOOT_SYSTEM(user_data), x, y);
}

/* entering the exterior: follow the overworld, place the loaded pixels' piles */
static void
place_pixels(LfLootSystem *self)
{
	g_autoptr(GArray) pixels = NULL;
	LfOverworld *overworld;
	guint i;

	if (self->world == NULL || g_strcmp0(self->active_key, EXTERIOR_KEY) != 0)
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
		place_pixel(self, overworld, g_array_index(pixels, LfMapPixel, i).x,
		            g_array_index(pixels, LfMapPixel, i).y);
}

const gchar *
lf_loot_system_get_space_key(LfLootSystem *self)
{
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), NULL);

	return self->active_key;
}

/* =========================================================================
 * Corpses and drops
 * ========================================================================= */

/*
 * lf_loot_system_add_corpse:
 * DFU EnemyDeath + CreateLootableCorpseMarker: the corpse keeps the
 * enemy's load id and name, its loot is rolled now, then what the enemy
 * carried (equipment and gold) moves in.  The enemy's billboard draws
 * the corpse, so the container has no texture of its own.
 */
LfContainer *
lf_loot_system_add_corpse(
	LfLootSystem *self,
	LfEnemy      *enemy
){
	g_autoptr(LfContainer) corpse = NULL;
	LfItemCollection *items;
	LfEntity *entity;
	gfloat position[3];
	gint gold;

	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), NULL);
	g_return_val_if_fail(LF_IS_ENEMY(enemy), NULL);

	if (lf_enemy_get_corpse(enemy) != NULL)
		return lf_enemy_get_corpse(enemy);

	/*
	 * A corpse restored from a previous visit or a save does not store
	 * its link to the enemy: the enemy's own load id finds it again.
	 */
	entity = LF_ENTITY(enemy);
	{
		LfContainer *existing;

		existing = lf_loot_system_find(self, lf_entity_get_load_id(entity));
		if (existing != NULL && lf_container_get_kind(existing) == LF_CONTAINER_KIND_CORPSE) {
			lf_container_set_entity(existing, entity);
			lf_enemy_set_corpse(enemy, existing);
			return existing;
		}
	}
	lf_entity_get_position(entity, position);
	corpse = lf_container_new(LF_CONTAINER_KIND_CORPSE, lf_entity_get_load_id(entity), position);
	lf_container_set_name(corpse, lf_entity_get_name(entity));
	lf_container_set_texture(corpse, -1, 0);
	lf_container_set_entity(corpse, entity);
	items = lf_container_get_items(corpse);

	/* --- loot table, map (and equipment when it had none) --- */
	if (self->generator != NULL) {
		sync_gender(self);
		lf_loot_generator_generate_for_enemy(self->generator, enemy, player_level(self),
		                                     self->random, items);
		/* M11: before what it carried joins: its worn kit never rolls */
		emit_generated(self, corpse, -1, enemy);
	}

	/* --- what it carried --- */
	lf_equip_table_clear(lf_entity_get_equipment(entity));
	lf_item_collection_transfer_all(lf_entity_get_items(entity), items);
	gold = lf_entity_get_gold(entity);
	if (gold > 0 && self->templates != NULL) {
		g_autoptr(LfItem) coins = NULL;

		coins = lf_item_new_gold(self->templates, gold);
		if (coins != NULL) {
			lf_item_collection_add(items, coins);
			lf_entity_set_gold(entity, 0);
		}
	}
	lf_container_set_generated(corpse, TRUE);

	lf_enemy_set_corpse(enemy, corpse);
	lf_loot_system_add(self, corpse);
	return corpse;
}

/* emits inventory-changed for the player */
static void
emit_inventory_changed(
	LfLootSystem *self,
	const gchar  *reason,
	LfItem       *item
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
	lf_hook_event_set_subject(event, G_OBJECT(self->player));
	lf_hook_event_set_int(event, "load-id", (gint64)lf_entity_get_load_id(LF_ENTITY(self->player)));
	lf_hook_event_set_string(event, "reason", reason);
	if (item != NULL)
		lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
	lf_hook_bus_emit(self->hooks, event);
}

/*
 * lf_loot_system_drop:
 * DFU CreateDroppedLootContainer: a new pile at @position (random
 * treasure icon) holding @item, which leaves the player's hands first.
 */
LfContainer *
lf_loot_system_drop(
	LfLootSystem *self,
	LfItem       *item,
	const gfloat *position
){
	g_autoptr(LfContainer) pile = NULL;
	g_autoptr(LfItem) held = NULL;
	LfItemCollection *inventory;
	gint archive;
	gint record;

	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), NULL);
	g_return_val_if_fail(LF_IS_ITEM(item), NULL);
	g_return_val_if_fail(position != NULL, NULL);

	if (self->player == NULL)
		return NULL;
	inventory = lf_entity_get_items(LF_ENTITY(self->player));
	if (!lf_item_collection_contains(inventory, item))
		return NULL;
	/* M11: a locked item is never dropped */
	if (lf_item_is_locked(item))
		return NULL;

	/* G9: a cursed piece that binds cannot be dropped off the body */
	if (lf_equip_table_is_stuck(lf_entity_get_equipment(LF_ENTITY(self->player)), item))
		return NULL;

	held = (LfItem *)g_object_ref(item);
	lf_equip_table_unequip(lf_entity_get_equipment(LF_ENTITY(self->player)), item);

	self->next_drop++;
	pile = lf_container_new(LF_CONTAINER_KIND_DROPPED_LOOT,
	                        LF_LOOT_SYSTEM_DROP_LOAD_ID_BASE + self->next_drop, position);
	archive = 216;
	record = 0;
	if (self->generator != NULL)
		lf_loot_generator_pick_treasure_icon(self->generator, self->random, &archive, &record);
	lf_container_set_texture(pile, archive, record);
	lf_container_set_generated(pile, TRUE);
	if (!lf_item_collection_transfer(inventory, item, lf_container_get_items(pile)))
		return NULL;

	lf_loot_system_add(self, pile);
	emit_inventory_changed(self, "drop", held);
	return pile;
}

/* ray against an axis-aligned box; the entry distance or -1 */
static gfloat
ray_box(
	const gfloat *origin,
	const gfloat *direction,
	const gfloat *lo,
	const gfloat *hi
){
	gfloat t_near;
	gfloat t_far;
	gint axis;

	t_near = -G_MAXFLOAT;
	t_far = G_MAXFLOAT;
	for (axis = 0; axis < 3; axis++) {
		gfloat t1;
		gfloat t2;

		if (fabsf(direction[axis]) < 1e-8f) {
			if (origin[axis] < lo[axis] || origin[axis] > hi[axis])
				return -1.0f;
			continue;
		}
		t1 = (lo[axis] - origin[axis]) / direction[axis];
		t2 = (hi[axis] - origin[axis]) / direction[axis];
		if (t1 > t2) {
			gfloat swap;

			swap = t1;
			t1 = t2;
			t2 = swap;
		}
		t_near = MAX(t_near, t1);
		t_far = MIN(t_far, t2);
		if (t_near > t_far || t_far < 0.0f)
			return -1.0f;
	}
	return MAX(t_near, 0.0f);
}

/*
 * lf_loot_system_pick:
 * Containers are boxes standing on their bottom centre (corpses wider
 * and lower); the nearest one the ray enters within @max_distance.
 */
LfContainer *
lf_loot_system_pick(
	LfLootSystem *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        max_distance,
	gfloat       *out_distance
){
	LfContainer *best;
	gfloat best_t;
	guint i;

	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), NULL);
	g_return_val_if_fail(origin != NULL, NULL);
	g_return_val_if_fail(direction != NULL, NULL);

	best = NULL;
	best_t = max_distance;
	for (i = 0; i < self->containers->len; i++) {
		LfContainer *container;
		gfloat position[3];
		gfloat lo[3];
		gfloat hi[3];
		gfloat half;
		gfloat height;
		gfloat t;

		container = (LfContainer *)g_ptr_array_index(self->containers, i);
		lf_container_get_position(container, position);
		if (lf_container_get_kind(container) == LF_CONTAINER_KIND_CORPSE) {
			half = CORPSE_HALF_WIDTH;
			height = CORPSE_HEIGHT;
		} else {
			half = PILE_HALF_WIDTH;
			height = PILE_HEIGHT;
		}
		lo[0] = position[0] - half;
		lo[1] = position[1];
		lo[2] = position[2] - half;
		hi[0] = position[0] + half;
		hi[1] = position[1] + height;
		hi[2] = position[2] + half;
		t = ray_box(origin, direction, lo, hi);
		if (t >= 0.0f && t <= best_t) {
			best = container;
			best_t = t;
		}
	}
	if (best != NULL && out_distance != NULL)
		*out_distance = best_t;
	return best;
}

/* removes @container from the active space; emptied treasure stays gone */
static void
remove_container(
	LfLootSystem *self,
	LfContainer  *container
){
	g_autoptr(LfContainer) held = NULL;
	GArray *list;
	guint64 load_id;

	held = (LfContainer *)g_object_ref(container);
	if (!g_ptr_array_remove(self->containers, container))
		return;
	g_hash_table_remove(self->wild, container);
	if (lf_container_get_kind(container) == LF_CONTAINER_KIND_RANDOM_TREASURE &&
	    !lf_container_get_remote(container) && self->active_key != NULL) {
		list = removed_for(self, self->active_key);
		load_id = lf_container_get_load_id(container);
		g_array_append_val(list, load_id);
	}
	self->dirty = TRUE;
	g_signal_emit(self, signals[SIGNAL_CONTAINER_REMOVED], 0, held);
}

void
lf_loot_system_remove(
	LfLootSystem *self,
	LfContainer  *container
){
	g_return_if_fail(LF_IS_LOOT_SYSTEM(self));
	g_return_if_fail(LF_IS_CONTAINER(container));

	remove_container(self, container);
}

/*
 * lf_loot_system_take:
 * Gold pieces become the player's gold (DFU adds picked-up gold to
 * GoldPieces); anything else moves into the inventory, merging into a
 * stack there.  Then item-picked-up and inventory-changed fire, and an
 * emptied pile or drop disappears.
 */
gboolean
lf_loot_system_take(
	LfLootSystem *self,
	LfContainer  *container,
	LfItem       *item
){
	g_autoptr(LfItem) held = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *name = NULL;
	LfItemCollection *source;
	LfEntity *player;
	gint count;

	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_CONTAINER(container), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (self->player == NULL)
		return FALSE;
	source = lf_container_get_items(container);
	if (!lf_item_collection_contains(source, item))
		return FALSE;
	/* M17: another authority's container: a request, nothing moves */
	if (lf_container_get_remote(container)) {
		gboolean handled;

		handled = FALSE;
		g_signal_emit(self, signals[SIGNAL_REMOTE_TAKE], 0, container, item, &handled);
		return handled;
	}

	player = LF_ENTITY(self->player);
	/*
	 * M23: a house container is a pickpocket roll by weight when
	 * rules.skulduggery is on. The option off returns TRUE and draws
	 * nothing. A quest drop, a corpse, a dungeon pile and a shop
	 * shelf are not that roll: the main quest's parchment is a drop,
	 * and a shelf is the shop's own sale.
	 */
	if (lf_container_get_kind(container) == LF_CONTAINER_KIND_HOUSE_CONTAINER &&
	    !lf_thief_gear_container_allowed(player, item, 0))
		return FALSE;
	held = (LfItem *)g_object_ref(item);
	count = lf_item_get_stack_count(item);
	name = lf_item_get_name(item);

	/* --- move it --- */
	if (lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY &&
	    lf_item_get_template_index(item) == LF_ITEM_TEMPLATE_GOLD) {
		/* M11 (U11.5): the wallet takes what fits, the rest stays.
		 * With no wallet the ceiling is still G_MAXINT: a gint sum
		 * used to wrap and wipe the purse. */
		{
			gint64 purse;
			gint64 cap;
			gint64 room64;

			purse = lf_entity_get_gold(player);
			cap = self->gold_limit >= 0 ? (gint64)self->gold_limit : (gint64)G_MAXINT;
			room64 = cap - purse;
			if ((gint64)count > room64) {
				gint room;

				if (room64 <= 0)
					return FALSE;
				room = (gint)room64;
				lf_item_set_stack_count(item, count - room);
				lf_entity_set_gold(player, (gint)(purse + room));
				count = room;
			} else {
				lf_item_collection_remove(source, item);
				lf_entity_set_gold(player, (gint)(purse + (gint64)count));
			}
		}
	} else if (!lf_item_collection_transfer(source, item, lf_entity_get_items(player))) {
		return FALSE;
	}

	/* --- tell scripts --- */
	event = lf_hook_event_new(LF_HOOK_ITEM_PICKED_UP);
	lf_hook_event_set_subject(event, G_OBJECT(held));
	lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(held));
	lf_hook_event_set_int(event, "template", lf_item_get_template_index(held));
	lf_hook_event_set_string(event, "group", lf_enum_to_nick(LF_TYPE_ITEM_GROUP,
	                                                         (gint)lf_item_get_group(held)));
	lf_hook_event_set_int(event, "group-index", lf_item_get_group_index(held));
	lf_hook_event_set_string(event, "name", name);
	lf_hook_event_set_int(event, "count", count);
	lf_hook_event_set_int(event, "container-load-id", (gint64)lf_container_get_load_id(container));
	lf_hook_bus_emit(self->hooks, event);
	emit_inventory_changed(self, "take", held);

	/* --- empty piles and drops vanish; corpses stay --- */
	if (lf_item_collection_get_count(source) == 0 &&
	    lf_container_get_kind(container) != LF_CONTAINER_KIND_CORPSE)
		remove_container(self, container);
	return TRUE;
}

/*
 * take_items:
 * Takes the items of @container the filter allows (@all: every one).  Works
 * on a snapshot, since taking can remove the container.
 */
static guint
take_items(
	LfLootSystem *self,
	LfContainer  *container,
	gboolean      all
){
	g_autoptr(LfContainer) held = NULL;
	g_autoptr(GPtrArray) items = NULL;
	LfItemCollection *source;
	gboolean filtered;
	guint taken;
	guint i;

	if (self->player == NULL)
		return 0;

	/* the container may be removed when it empties: keep it alive */
	held = (LfContainer *)g_object_ref(container);
	source = lf_container_get_items(container);
	items = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < lf_item_collection_get_count(source); i++)
		g_ptr_array_add(items, g_object_ref(lf_item_collection_get_item(source, i)));

	filtered = !all && lf_loot_system_filter_active(self, container);
	taken = 0;
	for (i = 0; i < items->len; i++) {
		g_autoptr(LfLootDecision) decision = NULL;
		LfItem *item;

		item = (LfItem *)g_ptr_array_index(items, i);
		if (filtered) {
			/* M21 (U21.4): hidden and left items stay (never quest items or gold) */
			decision = lf_loot_filter_evaluate(self->filter, item);
			if (decision->action == LF_LOOT_ACTION_HIDE || decision->action == LF_LOOT_ACTION_LEAVE)
				continue;
		}
		if (lf_loot_system_take(self, container, item))
			taken++;
	}
	return taken;
}

guint
lf_loot_system_take_all(
	LfLootSystem *self,
	LfContainer  *container
){
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), 0);
	g_return_val_if_fail(LF_IS_CONTAINER(container), 0);

	return take_items(self, container, FALSE);
}

guint
lf_loot_system_take_everything(
	LfLootSystem *self,
	LfContainer  *container
){
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), 0);
	g_return_val_if_fail(LF_IS_CONTAINER(container), 0);

	return take_items(self, container, TRUE);
}

LfLootFilter *
lf_loot_system_get_filter(LfLootSystem *self)
{
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), NULL);

	return self->filter;
}

gboolean
lf_loot_system_filter_active(
	LfLootSystem *self,
	LfContainer  *container
){
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_CONTAINER(container), FALSE);

	/* M21 integration: a realm's container (M17: a chest or a slain foe
	 * the server shows, a request per take) is found loot too, whatever
	 * kind the client gave it */
	return lf_loot_filter_get_enabled(self->filter) &&
	       (lf_loot_filter_applies_to(lf_container_get_kind(container)) ||
	        lf_container_get_remote(container));
}

LfLootDecision *
lf_loot_system_get_decision(
	LfLootSystem *self,
	LfContainer  *container,
	LfItem       *item
){
	LfLootDecision *decision;

	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), NULL);
	g_return_val_if_fail(LF_IS_CONTAINER(container), NULL);
	g_return_val_if_fail(LF_IS_ITEM(item), NULL);

	if (lf_loot_system_filter_active(self, container))
		return lf_loot_filter_evaluate(self->filter, item);

	/* the classic game: everything shown, nothing highlighted */
	decision = g_new0(LfLootDecision, 1);
	decision->action = LF_LOOT_ACTION_SHOW;
	decision->rule_index = -1;
	decision->sound = -1;
	return decision;
}

GPtrArray *
lf_loot_system_get_visible_items(
	LfLootSystem *self,
	LfContainer  *container
){
	GPtrArray *visible;
	LfItemCollection *source;
	gboolean filtered;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), NULL);
	g_return_val_if_fail(LF_IS_CONTAINER(container), NULL);

	visible = g_ptr_array_new_with_free_func(g_object_unref);
	source = lf_container_get_items(container);
	count = lf_item_collection_get_count(source);
	filtered = lf_loot_system_filter_active(self, container) &&
	           !lf_loot_filter_get_show_hidden(self->filter);
	for (i = 0; i < count; i++) {
		g_autoptr(LfLootDecision) decision = NULL;
		LfItem *item;

		item = lf_item_collection_get_item(source, i);
		if (item == NULL)
			continue;
		if (filtered) {
			decision = lf_loot_filter_evaluate(self->filter, item);
			if (decision->action == LF_LOOT_ACTION_HIDE)
				continue;
		}
		g_ptr_array_add(visible, g_object_ref(item));
	}
	return visible;
}

guint
lf_loot_system_count_hidden(
	LfLootSystem *self,
	LfContainer  *container
){
	LfItemCollection *source;
	guint hidden;
	guint i;

	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), 0);
	g_return_val_if_fail(LF_IS_CONTAINER(container), 0);

	if (!lf_loot_system_filter_active(self, container))
		return 0;
	source = lf_container_get_items(container);
	hidden = 0;
	for (i = 0; i < lf_item_collection_get_count(source); i++) {
		g_autoptr(LfLootDecision) decision = NULL;

		decision = lf_loot_filter_evaluate(self->filter, lf_item_collection_get_item(source, i));
		if (decision->action == LF_LOOT_ACTION_HIDE)
			hidden++;
	}
	return hidden;
}

void
lf_loot_system_set_auto_take(
	LfLootSystem *self,
	gboolean      auto_take
){
	g_return_if_fail(LF_IS_LOOT_SYSTEM(self));

	self->auto_take = auto_take != FALSE;
}

guint
lf_loot_system_apply_open(
	LfLootSystem *self,
	LfContainer  *container,
	gint         *out_sound
){
	g_autoptr(LfContainer) held = NULL;
	g_autoptr(GPtrArray) to_take = NULL;
	LfItemCollection *source;
	guint taken;
	guint i;

	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), 0);
	g_return_val_if_fail(LF_IS_CONTAINER(container), 0);

	if (out_sound != NULL)
		*out_sound = -1;
	if (!lf_loot_system_filter_active(self, container))
		return 0;

	/* decide first (the first sound wins), take after: taking edits the list */
	held = (LfContainer *)g_object_ref(container);
	source = lf_container_get_items(container);
	to_take = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < lf_item_collection_get_count(source); i++) {
		g_autoptr(LfLootDecision) decision = NULL;
		LfItem *item;

		item = lf_item_collection_get_item(source, i);
		decision = lf_loot_filter_evaluate(self->filter, item);
		if (out_sound != NULL && *out_sound < 0 && decision->sound >= 0 &&
		    decision->action != LF_LOOT_ACTION_HIDE)
			*out_sound = decision->sound;
		if (decision->action == LF_LOOT_ACTION_TAKE && self->auto_take)
			g_ptr_array_add(to_take, g_object_ref(item));
	}
	taken = 0;
	for (i = 0; i < to_take->len; i++)
		if (lf_loot_system_take(self, container, (LfItem *)g_ptr_array_index(to_take, i)))
			taken++;
	return taken;
}

void
lf_loot_system_clear(LfLootSystem *self)
{
	g_return_if_fail(LF_IS_LOOT_SYSTEM(self));

	drop_active(self);
	g_hash_table_remove_all(self->spaces);
	g_hash_table_remove_all(self->removed);
	g_hash_table_remove_all(self->wild_kept);
	g_clear_pointer(&self->active_key, g_free);
	self->next_drop = 0;
}

/* =========================================================================
 * State
 * ========================================================================= */

/* `av` of the states of @containers */
static GVariant *
containers_state(GPtrArray *containers)
{
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("av"));
	for (i = 0; i < containers->len; i++) {
		g_autoptr(GVariant) state = NULL;

		/* the realm's containers are never the save's (M17) */
		if (lf_container_get_remote((LfContainer *)g_ptr_array_index(containers, i)))
			continue;
		state = lf_container_save_state((LfContainer *)g_ptr_array_index(containers, i));
		g_variant_builder_add(&builder, "v", state);
	}
	return g_variant_builder_end(&builder);
}

/* g_ptr_array_sort comparator for key strings */
static gint
compare_keys(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

/* load id order of the streamed piles, so equal records give equal states */
static gint
compare_load_ids(
	gconstpointer a,
	gconstpointer b
){
	guint64 x;
	guint64 y;

	x = lf_container_get_load_id(*(LfContainer *const *)a);
	y = lf_container_get_load_id(*(LfContainer *const *)b);
	return x < y ? -1 : x > y ? 1 : 0;
}

/*
 * wild_state:
 * Pack gaps: the streamed pixels' piles (World of Daggerfall's camps),
 * those in the loaded pixels and those kept aside, as "wild" (av).
 */
static GVariant *
wild_state(LfLootSystem *self)
{
	g_autoptr(GPtrArray) piles = NULL;
	GHashTableIter iter;
	gpointer value;
	guint i;

	piles = g_ptr_array_new();
	for (i = 0; i < self->containers->len; i++)
		if (g_hash_table_contains(self->wild, g_ptr_array_index(self->containers, i)))
			g_ptr_array_add(piles, g_ptr_array_index(self->containers, i));
	g_hash_table_iter_init(&iter, self->wild_kept);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_ptr_array_add(piles, value);
	g_ptr_array_sort(piles, compare_load_ids);
	return containers_state(piles);
}

/*
 * lf_loot_system_save_state:
 * Keys are written sorted so equal records give equal states (saves
 * diff cleanly and tests can compare).
 */
GVariant *
lf_loot_system_save_state(LfLootSystem *self)
{
	g_autoptr(GPtrArray) keys = NULL;
	GVariantBuilder spaces;
	GVariantBuilder removed;
	GVariantBuilder builder;
	GHashTableIter iter;
	gpointer key;
	guint i;

	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), NULL);

	/* --- every remembered space plus the active one --- */
	keys = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->spaces);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(keys, key);
	if (self->active_key != NULL)
		g_ptr_array_add(keys, self->active_key);
	g_ptr_array_sort(keys, compare_keys);
	g_variant_builder_init(&spaces, G_VARIANT_TYPE_VARDICT);
	for (i = 0; i < keys->len; i++) {
		g_autoptr(GPtrArray) active = NULL;
		const gchar *name;
		GPtrArray *containers;

		name = (const gchar *)g_ptr_array_index(keys, i);
		if (self->active_key != NULL && g_strcmp0(name, self->active_key) == 0) {
			guint j;

			/* a streamed pixel's piles are not part of the save */
			active = g_ptr_array_new();
			for (j = 0; j < self->containers->len; j++)
				if (!g_hash_table_contains(self->wild, g_ptr_array_index(self->containers, j)))
					g_ptr_array_add(active, g_ptr_array_index(self->containers, j));
			containers = active;
		} else {
			containers = (GPtrArray *)g_hash_table_lookup(self->spaces, name);
		}
		g_variant_builder_add(&spaces, "{sv}", name, containers_state(containers));
	}

	/* --- emptied piles per space --- */
	g_ptr_array_set_size(keys, 0);
	g_hash_table_iter_init(&iter, self->removed);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(keys, key);
	g_ptr_array_sort(keys, compare_keys);
	g_variant_builder_init(&removed, G_VARIANT_TYPE_VARDICT);
	for (i = 0; i < keys->len; i++) {
		GArray *list;

		list = (GArray *)g_hash_table_lookup(self->removed, g_ptr_array_index(keys, i));
		g_variant_builder_add(&removed, "{sv}", (const gchar *)g_ptr_array_index(keys, i),
		                      g_variant_new_fixed_array(G_VARIANT_TYPE_UINT64, list->data,
		                                                list->len, sizeof(guint64)));
	}

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "spaces", g_variant_builder_end(&spaces));
	g_variant_builder_add(&builder, "{sv}", "removed", g_variant_builder_end(&removed));
	g_variant_builder_add(&builder, "{sv}", "wild", wild_state(self));
	g_variant_builder_add(&builder, "{sv}", "next-drop-id", g_variant_new_uint64(self->next_drop));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * lf_loot_system_restore_state:
 * Rebuilds every container of every space into temporaries first; only
 * then are the old records replaced.  The active space is the world's
 * (or, without a world, the one active before), taken from the restored
 * records.
 */
gboolean
lf_loot_system_restore_state(
	LfLootSystem  *self,
	GVariant      *state,
	GError       **error
){
	g_autoptr(GVariant) spaces = NULL;
	g_autoptr(GVariant) removed = NULL;
	g_autoptr(GVariant) wild = NULL;
	g_autoptr(GHashTable) new_spaces = NULL;
	g_autoptr(GHashTable) new_removed = NULL;
	g_autoptr(GHashTable) new_wild = NULL;
	g_autofree gchar *active = NULL;
	GPtrArray *stored;
	GVariantIter iter;
	const gchar *key;
	GVariant *value;
	guint64 next_drop;
	guint i;

	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "loot state: expected a{sv}, got %s", g_variant_get_type_string(state));
		return FALSE;
	}
	spaces = g_variant_lookup_value(state, "spaces", G_VARIANT_TYPE_VARDICT);
	removed = g_variant_lookup_value(state, "removed", G_VARIANT_TYPE_VARDICT);
	if (spaces == NULL || removed == NULL ||
	    !g_variant_lookup(state, "next-drop-id", "t", &next_drop)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "loot state: spaces, removed or next-drop-id missing");
		return FALSE;
	}

	/* --- build everything aside --- */
	new_spaces = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                   (GDestroyNotify)g_ptr_array_unref);
	g_variant_iter_init(&iter, spaces);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		g_autoptr(GVariant) list = NULL;
		g_autoptr(GPtrArray) containers = NULL;
		gsize n;
		gsize j;

		list = value;
		if (!g_variant_is_of_type(list, G_VARIANT_TYPE("av"))) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "loot state: space %s is not av", key);
			return FALSE;
		}
		containers = g_ptr_array_new_with_free_func(g_object_unref);
		n = g_variant_n_children(list);
		for (j = 0; j < n; j++) {
			g_autoptr(GVariant) boxed = NULL;
			g_autoptr(GVariant) record = NULL;
			LfContainer *container;

			boxed = g_variant_get_child_value(list, j);
			record = g_variant_get_variant(boxed);
			container = lf_container_new_from_state(self->templates, record, error);
			if (container == NULL) {
				g_prefix_error(error, "loot state: space %s: ", key);
				return FALSE;
			}
			g_ptr_array_add(containers, container);
		}
		g_hash_table_insert(new_spaces, g_strdup(key), g_steal_pointer(&containers));
	}

	new_removed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                    (GDestroyNotify)g_array_unref);
	g_variant_iter_init(&iter, removed);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		g_autoptr(GVariant) list = NULL;
		const guint64 *ids;
		GArray *array;
		gsize n;

		list = value;
		if (!g_variant_is_of_type(list, G_VARIANT_TYPE("at"))) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "loot state: removed %s is not at", key);
			return FALSE;
		}
		ids = (const guint64 *)g_variant_get_fixed_array(list, &n, sizeof(guint64));
		array = g_array_sized_new(FALSE, FALSE, sizeof(guint64), (guint)n);
		g_array_append_vals(array, ids, (guint)n);
		g_hash_table_insert(new_removed, g_strdup(key), array);
	}

	/* --- pack gaps: the streamed pixels' piles, waiting for their pixels
	 * (optional: a state before the section's version 4 has none) --- */
	new_wild = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
	wild = g_variant_lookup_value(state, "wild", NULL);
	if (wild != NULL && !g_variant_is_of_type(wild, G_VARIANT_TYPE("av"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "loot state: wild is not av");
		return FALSE;
	}
	for (i = 0; wild != NULL && i < g_variant_n_children(wild); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) record = NULL;
		LfContainer *container;
		guint64 *id;

		boxed = g_variant_get_child_value(wild, i);
		record = g_variant_get_variant(boxed);
		container = lf_container_new_from_state(self->templates, record, error);
		if (container == NULL) {
			g_prefix_error(error, "loot state: wild pile %u: ", i);
			return FALSE;
		}
		id = g_new(guint64, 1);
		*id = lf_container_get_load_id(container);
		g_hash_table_replace(new_wild, id, container);
	}

	/* --- apply --- */
	drop_active(self);
	g_hash_table_unref(self->spaces);
	self->spaces = (GHashTable *)g_steal_pointer(&new_spaces);
	g_hash_table_unref(self->removed);
	self->removed = (GHashTable *)g_steal_pointer(&new_removed);
	self->next_drop = next_drop;
	/* the streamed pixels' piles come back as saved when their pixels
	 * load (pack gaps); emptied ones stay gone ("removed") */
	g_hash_table_unref(self->wild_kept);
	self->wild_kept = (GHashTable *)g_steal_pointer(&new_wild);

	if (self->world != NULL)
		active = lf_world_get_space_key(self->world);
	else
		active = g_strdup(self->active_key);
	g_free(self->active_key);
	self->active_key = (gchar *)g_steal_pointer(&active);
	if (self->active_key == NULL)
		return TRUE;

	stored = take_space(self, self->active_key);
	if (stored != NULL) {
		for (i = 0; i < stored->len; i++)
			lf_loot_system_add(self, (LfContainer *)g_ptr_array_index(stored, i));
		g_ptr_array_unref(stored);
	}
	place_pixels(self);
	return TRUE;
}

/* =========================================================================
 * Presentation
 * ========================================================================= */

/*
 * material_for:
 * The batch material of a TEXTURE archive/record, uploading its first
 * frame the first time (cut-out, as every billboard).  -1 when the
 * texture cannot be loaded (logged once per material).
 */
static gint
material_for(
	LfLootSystem *self,
	LfAssets     *assets,
	gint          archive,
	gint          record
){
	g_autoptr(GError) error = NULL;
	GrlTexture *texture;
	gpointer stored;
	guint key;
	guint material;

	key = ((guint)archive << 8) | ((guint)record & 0xff);
	stored = g_hash_table_lookup(self->materials, GUINT_TO_POINTER(key));
	if (stored != NULL)
		return MAX(GPOINTER_TO_INT(stored) - 1, -1);

	/* ids only need to be unique: failed lookups take one too */
	material = g_hash_table_size(self->materials);
	texture = lf_assets_get_texture(assets, (guint)archive, (guint)record, 0, TRUE, &error);
	if (texture == NULL) {
		g_warning("loot: TEXTURE.%03d record %d: %s", archive, record, error->message);
		g_hash_table_insert(self->materials, GUINT_TO_POINTER(key), GINT_TO_POINTER(-1));
		return -1;
	}
	lrg_billboard_batch_set_material_texture(self->batch, material, texture);
	g_hash_table_insert(self->materials, GUINT_TO_POINTER(key), GINT_TO_POINTER((gint)material + 1));
	return (gint)material;
}

/* G9: the material of the stuck arrow sprite (lf-arrow-sprite.c), made on
 * first use; -1 when there is no render context for it */
static gint
arrow_material(LfLootSystem *self)
{
	g_autoptr(GrlTexture) texture = NULL;
	guint key;
	gint material;
	gpointer stored;

	key = 0xffffff00u;
	stored = g_hash_table_lookup(self->materials, GUINT_TO_POINTER(key));
	if (stored != NULL)
		return MAX(GPOINTER_TO_INT(stored) - 1, -1);
	material = (gint)g_hash_table_size(self->materials);
	texture = lf_arrow_sprite_new_texture();
	if (texture == NULL) {
		g_hash_table_insert(self->materials, GUINT_TO_POINTER(key), GINT_TO_POINTER(-1));
		return -1;
	}
	lrg_billboard_batch_set_material_texture(self->batch, (guint)material, texture);
	g_hash_table_insert(self->materials, GUINT_TO_POINTER(key), GINT_TO_POINTER(material + 1));
	return material;
}

/* rebuilds the billboards of every pile and drop (corpses draw themselves) */
static void
rebuild_batch(
	LfLootSystem *self,
	LfAssets     *assets
){
	guint i;

	lrg_billboard_batch_clear(self->batch);
	for (i = 0; i < self->containers->len; i++) {
		g_autoptr(GError) error = NULL;
		LfContainer *container;
		GrlVector3 position;
		gfloat feet[3];
		gfloat width;
		gfloat height;
		gint archive;
		gint record;
		gint material;

		container = (LfContainer *)g_ptr_array_index(self->containers, i);
		lf_container_get_texture(container, &archive, &record);
		if (archive < 0 || lf_container_get_kind(container) == LF_CONTAINER_KIND_CORPSE)
			continue;
		/* G9: stuck arrows are drawn as arrows, with our own sprite */
		if (lf_container_get_kind(container) == LF_CONTAINER_KIND_DROPPED_LOOT &&
		    g_strcmp0(lf_container_get_name(container), LF_COMBAT_FEEL_STUCK_ARROWS_NAME) == 0 &&
		    arrow_material(self) >= 0) {
			lf_container_get_position(container, feet);
			position.x = feet[0];
			position.y = feet[1] - STUCK_ARROW_HEIGHT * 0.5f;
			position.z = feet[2];
			lrg_billboard_batch_add(self->batch, (guint)arrow_material(self), &position, STUCK_ARROW_WIDTH,
			                        STUCK_ARROW_HEIGHT);
			continue;
		}
		material = material_for(self, assets, archive, record);
		if (material < 0)
			continue;
		if (!lf_assets_get_billboard_size(assets, (guint)archive, (guint)record, &width, &height,
		                                  &error)) {
			g_debug("loot: no billboard size for %d-%d: %s", archive, record, error->message);
			continue;
		}
		lf_container_get_position(container, feet);
		position.x = feet[0];
		position.y = feet[1];
		position.z = feet[2];
		lrg_billboard_batch_add(self->batch, (guint)material, &position, width, height);
	}
	self->dirty = FALSE;
}

/* presentation only: piles and drops as camera-facing billboards */
void
lf_loot_system_draw(
	LfLootSystem *self,
	LfAssets     *assets,
	const gfloat *eye
){
	GrlVector3 camera;

	g_return_if_fail(LF_IS_LOOT_SYSTEM(self));
	g_return_if_fail(LF_IS_ASSETS(assets));
	g_return_if_fail(eye != NULL);

	if (self->batch == NULL) {
		self->batch = lrg_billboard_batch_new();
		g_hash_table_remove_all(self->materials);
		self->dirty = TRUE;
	}
	if (self->dirty)
		rebuild_batch(self, assets);
	camera.x = eye[0];
	camera.y = eye[1];
	camera.z = eye[2];
	/* gaps G8: receives the sun's shadows and casts next frame */
	lf_lighting_billboard_actor(self->batch);
	lrg_billboard_batch_draw(self->batch, &camera);
}

/* presentation only: the batch holds texture references; drop them */
void
lf_loot_system_release_gpu(LfLootSystem *self)
{
	g_return_if_fail(LF_IS_LOOT_SYSTEM(self));

	g_clear_object(&self->batch);
	g_hash_table_remove_all(self->materials);
	self->dirty = TRUE;
}

/* =========================================================================
 * M11 (U11.5): stuck arrows and the wallet
 * ========================================================================= */

LfContainer *
lf_loot_system_add_pile(
	LfLootSystem *self,
	LfItem       *item,
	const gfloat *position,
	const gchar  *name
){
	g_autoptr(LfContainer) pile = NULL;
	gint archive;
	gint record;

	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), NULL);
	g_return_val_if_fail(LF_IS_ITEM(item), NULL);
	g_return_val_if_fail(position != NULL, NULL);

	/* the drops' load ids, so the pile saves and restores as a drop */
	self->next_drop++;
	pile = lf_container_new(LF_CONTAINER_KIND_DROPPED_LOOT,
	                        LF_LOOT_SYSTEM_DROP_LOAD_ID_BASE + self->next_drop, position);
	archive = 216;
	record = 0;
	if (self->generator != NULL)
		lf_loot_generator_pick_treasure_icon(self->generator, self->random, &archive, &record);
	lf_container_set_texture(pile, archive, record);
	lf_container_set_generated(pile, TRUE);
	if (name != NULL)
		lf_container_set_name(pile, name);
	lf_item_collection_add(lf_container_get_items(pile), item);
	lf_loot_system_add(self, pile);
	return pile;
}

void
lf_loot_system_set_gold_limit(
	LfLootSystem *self,
	gint          limit
){
	g_return_if_fail(LF_IS_LOOT_SYSTEM(self));

	self->gold_limit = limit < 0 ? -1 : limit;
}

gint
lf_loot_system_get_gold_limit(LfLootSystem *self)
{
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), -1);

	return self->gold_limit;
}

/* M12 (U12.5): a delve run's instance starts afresh */
gboolean
lf_loot_system_forget_space(
	LfLootSystem *self,
	const gchar  *space_key
){
	gboolean dropped;

	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), FALSE);
	g_return_val_if_fail(space_key != NULL, FALSE);

	if (g_strcmp0(self->active_key, space_key) == 0)
		return FALSE;
	dropped = g_hash_table_remove(self->spaces, space_key);
	if (g_hash_table_remove(self->removed, space_key))
		dropped = TRUE;
	return dropped;
}

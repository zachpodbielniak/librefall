/*
 * lf-entity-manager.c - the entities of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.3's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

#include <math.h>

struct _LfEntityManager {
	GObject           parent_instance;

	LfConfig         *config;      /* owned */
	LfHookBus        *hooks;       /* owned */
	LfWorld          *world;       /* weak */
	LfCollisionWorld *collision;   /* owned, nullable */
	LfEnemyCatalog   *catalog;     /* owned, nullable */
	LfRandom         *random;      /* owned */
	LfPlayer         *player;      /* owned, nullable */
	GPtrArray        *entities;    /* LfEntity (owned), active space */
};

G_DEFINE_FINAL_TYPE(LfEntityManager, lf_entity_manager, G_TYPE_OBJECT)

enum {
	SIGNAL_ENTITY_ADDED,
	SIGNAL_ENTITY_REMOVED,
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
	g_ptr_array_unref(LF_ENTITY_MANAGER(object)->entities);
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
}

static void
lf_entity_manager_init(LfEntityManager *self)
{
	self->entities = g_ptr_array_new_with_free_func(g_object_unref);
}

/*
 * lf_entity_manager_new:
 * Implemented by the contract (the session owns one).  U3.3 connects
 * the world's space-changed here.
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
	}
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
 * lf_entity_manager_add:
 * The container is the contract's; U3.3 adds the entity-spawned hook.
 */
void
lf_entity_manager_add(
	LfEntityManager *self,
	LfEntity        *entity
){
	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));
	g_return_if_fail(LF_IS_ENTITY(entity));

	lf_entity_set_hook_bus(entity, self->hooks);
	g_ptr_array_add(self->entities, g_object_ref(entity));
	g_signal_emit(self, signals[SIGNAL_ENTITY_ADDED], 0, entity);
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

/* M3 contract stub: U3.3 implements it */
LfEnemy *
lf_entity_manager_spawn_enemy(
	LfEntityManager  *self,
	gint              mobile_id,
	const gfloat     *feet,
	GError          **error
){
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);
	(void)mobile_id;
	(void)feet;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_entity_manager_spawn_enemy is not implemented yet (M3 unit U3.3)");
	return NULL;
}

/* M3 contract stub: U3.3 implements it */
LfEntity *
lf_entity_manager_raycast(
	LfEntityManager *self,
	const gfloat    *origin,
	const gfloat    *direction,
	gfloat           max_distance,
	gboolean         alive_only,
	gfloat          *out_distance
){
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), NULL);
	(void)origin;
	(void)direction;
	(void)max_distance;
	(void)alive_only;
	(void)out_distance;
	return NULL;
}

/* M3 contract stub: U3.3 implements it */
void
lf_entity_manager_update(
	LfEntityManager *self,
	gfloat           delta
){
	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));
	(void)delta;
}

/* M3 contract stub: U3.3 implements it */
void
lf_entity_manager_clear(LfEntityManager *self)
{
	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));
}

/* M3 contract stub: U3.3 implements it */
GVariant *
lf_entity_manager_save_state(LfEntityManager *self)
{
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), g_variant_ref_sink(g_variant_new("a{sv}", NULL)));
	return g_variant_ref_sink(g_variant_new("a{sv}", NULL));
}

/* M3 contract stub: U3.3 implements it */
gboolean
lf_entity_manager_restore_state(
	LfEntityManager      *self,
	GVariant             *state,
	LfItemTemplateTable  *templates,
	GError              **error
){
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(self), FALSE);
	(void)state;
	(void)templates;
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_entity_manager_restore_state is not implemented yet (M3 unit U3.3)");
	return FALSE;
}

/* M3 contract stub: U3.3 implements it */
void
lf_entity_manager_draw(
	LfEntityManager *self,
	LfAssets        *assets,
	const gfloat    *eye
){
	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));
	(void)assets;
	(void)eye;
}

/* M3 contract stub: U3.3 implements it */
void
lf_entity_manager_release_gpu(LfEntityManager *self)
{
	g_return_if_fail(LF_IS_ENTITY_MANAGER(self));
}

/*
 * lf-loot-system.c - the containers of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.4's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

#include <math.h>

struct _LfLootSystem {
	GObject              parent_instance;

	LfHookBus           *hooks;       /* owned */
	LfWorld             *world;       /* weak */
	LfItemTemplateTable *templates;   /* owned, nullable */
	LfLootGenerator     *generator;   /* owned, nullable */
	LfRandom            *random;      /* owned */
	LfPlayer            *player;      /* owned, nullable */
	GPtrArray           *containers;  /* LfContainer (owned), active space */
};

G_DEFINE_FINAL_TYPE(LfLootSystem, lf_loot_system, G_TYPE_OBJECT)

enum {
	SIGNAL_CONTAINER_ADDED,
	SIGNAL_CONTAINER_REMOVED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_loot_system_dispose(GObject *object)
{
	LfLootSystem *self;

	self = LF_LOOT_SYSTEM(object);
	if (self->containers != NULL)
		g_ptr_array_set_size(self->containers, 0);
	g_clear_weak_pointer(&self->world);
	g_clear_object(&self->templates);
	g_clear_object(&self->generator);
	g_clear_object(&self->random);
	g_clear_object(&self->player);
	g_clear_object(&self->hooks);
	G_OBJECT_CLASS(lf_loot_system_parent_class)->dispose(object);
}

static void
lf_loot_system_finalize(GObject *object)
{
	g_ptr_array_unref(LF_LOOT_SYSTEM(object)->containers);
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
}

static void
lf_loot_system_init(LfLootSystem *self)
{
	self->containers = g_ptr_array_new_with_free_func(g_object_unref);
}

/* implemented by the contract (the session owns one); U3.4 follows the world */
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
	if (templates != NULL)
		self->templates = (LfItemTemplateTable *)g_object_ref(templates);
	if (generator != NULL)
		self->generator = (LfLootGenerator *)g_object_ref(generator);
	if (world != NULL)
		g_set_weak_pointer(&self->world, world);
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
}

/* M3 contract stub: U3.4 implements it */
LfContainer *
lf_loot_system_add_corpse(
	LfLootSystem *self,
	LfEnemy      *enemy
){
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), NULL);
	(void)enemy;
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
LfContainer *
lf_loot_system_drop(
	LfLootSystem *self,
	LfItem       *item,
	const gfloat *position
){
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), NULL);
	(void)item;
	(void)position;
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
LfContainer *
lf_loot_system_pick(
	LfLootSystem *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        max_distance,
	gfloat       *out_distance
){
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), NULL);
	(void)origin;
	(void)direction;
	(void)max_distance;
	(void)out_distance;
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
gboolean
lf_loot_system_take(
	LfLootSystem *self,
	LfContainer  *container,
	LfItem       *item
){
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), FALSE);
	(void)container;
	(void)item;
	return FALSE;
}

/* M3 contract stub: U3.4 implements it */
guint
lf_loot_system_take_all(
	LfLootSystem *self,
	LfContainer  *container
){
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), 0);
	(void)container;
	return 0;
}

/* M3 contract stub: U3.4 implements it */
void
lf_loot_system_clear(LfLootSystem *self)
{
	g_return_if_fail(LF_IS_LOOT_SYSTEM(self));
}

/* M3 contract stub: U3.4 implements it */
GVariant *
lf_loot_system_save_state(LfLootSystem *self)
{
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), g_variant_ref_sink(g_variant_new("a{sv}", NULL)));
	return g_variant_ref_sink(g_variant_new("a{sv}", NULL));
}

/* M3 contract stub: U3.4 implements it */
gboolean
lf_loot_system_restore_state(
	LfLootSystem  *self,
	GVariant      *state,
	GError       **error
){
	g_return_val_if_fail(LF_IS_LOOT_SYSTEM(self), FALSE);
	(void)state;
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_loot_system_restore_state is not implemented yet (M3 unit U3.4)");
	return FALSE;
}

/* M3 contract stub: U3.4 implements it */
void
lf_loot_system_draw(
	LfLootSystem *self,
	LfAssets     *assets,
	const gfloat *eye
){
	g_return_if_fail(LF_IS_LOOT_SYSTEM(self));
	(void)assets;
	(void)eye;
}

/* M3 contract stub: U3.4 implements it */
void
lf_loot_system_release_gpu(LfLootSystem *self)
{
	g_return_if_fail(LF_IS_LOOT_SYSTEM(self));
}

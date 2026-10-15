/*
 * lf-world.c - the space switcher: exterior, dungeon, interior
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract stub (U2.0).  U2.4 ports Daggerfall Unity's
 * PlayerEnterExit (MIT) here.  The stub holds its collaborators, owns
 * an (empty) collision world, registers the space-changed signal and
 * stays in LF_SPACE_NONE: every transition reports
 * LF_ERROR_NOT_IMPLEMENTED.
 */

#include "librefall.h"

enum {
	SIGNAL_SPACE_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfWorld {
	GObject           parent_instance;

	LfConfig         *config;     /* owned */
	LfHookBus        *hooks;      /* owned */
	LfAssets         *assets;     /* owned */
	LfMapsFile       *maps;       /* owned */
	LfBlocksFile     *blocks;     /* owned */
	LfWoodsFile      *woods;      /* owned, nullable */
	LfWorldTime      *clock;      /* owned */
	LfCollisionWorld *collision;  /* owned */
	LfSpace           space;
};

G_DEFINE_FINAL_TYPE(LfWorld, lf_world, G_TYPE_OBJECT)

static void
lf_world_dispose(GObject *object)
{
	LfWorld *self;

	self = LF_WORLD(object);
	g_clear_object(&self->collision);
	g_clear_object(&self->clock);
	g_clear_object(&self->woods);
	g_clear_object(&self->blocks);
	g_clear_object(&self->maps);
	g_clear_object(&self->assets);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_world_parent_class)->dispose(object);
}

static void
lf_world_class_init(LfWorldClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_world_dispose;

	/* documented in lf-world.h (LfWorld::space-changed) */
	signals[SIGNAL_SPACE_CHANGED] = g_signal_new("space-changed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, LF_TYPE_SPACE, LF_TYPE_SPACE);
}

static void
lf_world_init(LfWorld *self)
{
	self->space = LF_SPACE_NONE;
	self->collision = lf_collision_world_new();
}

LfWorld *
lf_world_new(
	LfConfig     *config,
	LfHookBus    *hooks,
	LfAssets     *assets,
	LfMapsFile   *maps,
	LfBlocksFile *blocks,
	LfWoodsFile  *woods,
	LfWorldTime  *clock
){
	LfWorld *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_ASSETS(assets), NULL);
	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), NULL);
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), NULL);
	g_return_val_if_fail(woods == NULL || LF_IS_WOODS_FILE(woods), NULL);
	g_return_val_if_fail(LF_IS_WORLD_TIME(clock), NULL);

	self = (LfWorld *)g_object_new(LF_TYPE_WORLD, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->assets = (LfAssets *)g_object_ref(assets);
	self->maps = (LfMapsFile *)g_object_ref(maps);
	self->blocks = (LfBlocksFile *)g_object_ref(blocks);
	self->woods = woods != NULL ? (LfWoodsFile *)g_object_ref(woods) : NULL;
	self->clock = (LfWorldTime *)g_object_ref(clock);
	return self;
}

LfSpace
lf_world_get_space(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), LF_SPACE_NONE);

	return self->space;
}

/* stub: U2.4 */
gboolean
lf_world_enter_dungeon(
	LfWorld     *self,
	LfLocation  *location,
	gboolean     prefer_enter_marker,
	GError     **error
){
	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);
	g_return_val_if_fail(location != NULL, FALSE);

	(void)prefer_enter_marker;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.4)", G_STRFUNC);
	return FALSE;
}

/* stub: U2.4 */
gboolean
lf_world_enter_building(
	LfWorld     *self,
	LfLocation  *location,
	guint        block_x,
	guint        block_y,
	guint        record,
	gint         door_index,
	GError     **error
){
	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);
	g_return_val_if_fail(location != NULL, FALSE);

	(void)block_x;
	(void)block_y;
	(void)record;
	(void)door_index;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.4)", G_STRFUNC);
	return FALSE;
}

/* stub: U2.4 */
gboolean
lf_world_exit_interior(
	LfWorld  *self,
	GError  **error
){
	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.4)", G_STRFUNC);
	return FALSE;
}

/* stub: U2.4 */
gboolean
lf_world_teleport_map_pixel(
	LfWorld    *self,
	gint        map_x,
	gint        map_y,
	LfArrival   arrival,
	GError    **error
){
	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);

	(void)map_x;
	(void)map_y;
	(void)arrival;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.4)", G_STRFUNC);
	return FALSE;
}

/* stub: nothing streams, the origin never moves */
gboolean
lf_world_update(
	LfWorld      *self,
	const gfloat *player_feet,
	gdouble       delta,
	gfloat       *out_offset
){
	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);
	g_return_val_if_fail(player_feet != NULL, FALSE);

	(void)delta;
	if (out_offset != NULL) {
		out_offset[0] = 0.0f;
		out_offset[1] = 0.0f;
		out_offset[2] = 0.0f;
	}
	return FALSE;
}

/* stub: no transition ever happened */
gboolean
lf_world_get_arrival(
	LfWorld        *self,
	LfArrivalPoint *out
){
	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	out->position[0] = 0.0f;
	out->position[1] = 0.0f;
	out->position[2] = 0.0f;
	out->yaw = 0.0f;
	return FALSE;
}

LfScene *
lf_world_get_scene(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return NULL;
}

LfOverworld *
lf_world_get_overworld(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return NULL;
}

LfCollisionWorld *
lf_world_get_collision(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return self->collision;
}

LfLocation *
lf_world_get_location(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return NULL;
}

gboolean
lf_world_get_interior(
	LfWorld       *self,
	LfBuildingKey *out_key,
	gint          *out_building_type
){
	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);

	(void)out_key;
	(void)out_building_type;
	return FALSE;
}

gboolean
lf_world_get_map_pixel(
	LfWorld *self,
	gint    *map_x,
	gint    *map_y
){
	g_return_val_if_fail(LF_IS_WORLD(self), FALSE);

	if (map_x != NULL)
		*map_x = 0;
	if (map_y != NULL)
		*map_y = 0;
	return FALSE;
}

LfSceneObject *
lf_world_find_object(
	LfWorld *self,
	guint64  load_id
){
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	(void)load_id;
	return NULL;
}

LfWorldTime *
lf_world_get_clock(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return self->clock;
}

LfMapsFile *
lf_world_get_maps(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return self->maps;
}

LfBlocksFile *
lf_world_get_blocks(LfWorld *self)
{
	g_return_val_if_fail(LF_IS_WORLD(self), NULL);

	return self->blocks;
}

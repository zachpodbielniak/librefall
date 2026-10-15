/*
 * lf-streaming-plan.c - which map pixels to keep loaded, floating origin
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/Terrain/StreamingWorld.cs
 * (InitWorld, UpdateWorld, PlaceTerrain, CollectTerrains, IsInRange,
 * GetTerrainDist, the worldX/worldZ tracking) and
 * Assets/Scripts/Utility/FloatingOrigin.cs.
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * Daggerfall Unity recycles a fixed pool of terrain objects and marks
 * them active or inactive; librefall only computes the set difference
 * and leaves pooling to the renderer.
 */

#include "librefall.h"

#include <math.h>

/* Daggerfall units per engine unit (StreamingWorld.SceneMapRatio,
 * 1f / GlobalScale, exactly 40 in single precision) */
#define SCENE_MAP_RATIO   ((gdouble)(1.0f / LF_WORLD_SCALE))

/* one map pixel in engine units, in double precision */
#define TERRAIN_SIZE_D    ((gdouble)LF_WORLD_MAP_TERRAIN_DIM / SCENE_MAP_RATIO)

#define DEFAULT_VIEW_DISTANCE (2)

enum {
	PROP_0,
	PROP_VIEW_DISTANCE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

struct _LfStreamingPlan {
	GObject     parent_instance;
	gint        view_distance;

	/* floating origin: engine (0, origin_height, 0) is the south-west
	 * corner of map pixel (origin_x, origin_y) */
	gint        origin_x;
	gint        origin_y;
	gfloat      origin_height;

	gint        current_x;
	gint        current_y;
	gint        previous_x;
	gint        previous_y;
	gboolean    dirty;
	gboolean    reset_pending;

	GArray     *loaded;      /* LfMapPixel */
	GHashTable *loaded_set;  /* pixel id + 1 */
	GArray     *loads;
	GArray     *unloads;
};

G_DEFINE_FINAL_TYPE(LfStreamingPlan, lf_streaming_plan, G_TYPE_OBJECT)

static gpointer
pixel_key(
	gint x,
	gint y
){
	return GINT_TO_POINTER(lf_map_coords_get_map_pixel_id(x, y) + 1);
}

/* --- GObject --- */

static void
lf_streaming_plan_get_property(
	GObject    *object,
	guint       prop_id,
	GValue     *value,
	GParamSpec *pspec
){
	LfStreamingPlan *self;

	self = LF_STREAMING_PLAN(object);
	switch (prop_id) {
	case PROP_VIEW_DISTANCE:
		g_value_set_int(value, self->view_distance);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
lf_streaming_plan_set_property(
	GObject      *object,
	guint         prop_id,
	const GValue *value,
	GParamSpec   *pspec
){
	LfStreamingPlan *self;

	self = LF_STREAMING_PLAN(object);
	switch (prop_id) {
	case PROP_VIEW_DISTANCE:
		lf_streaming_plan_set_view_distance(self, g_value_get_int(value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
lf_streaming_plan_finalize(GObject *object)
{
	LfStreamingPlan *self;

	self = LF_STREAMING_PLAN(object);
	g_clear_pointer(&self->loaded, g_array_unref);
	g_clear_pointer(&self->loaded_set, g_hash_table_unref);
	g_clear_pointer(&self->loads, g_array_unref);
	g_clear_pointer(&self->unloads, g_array_unref);
	G_OBJECT_CLASS(lf_streaming_plan_parent_class)->finalize(object);
}

static void
lf_streaming_plan_class_init(LfStreamingPlanClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->get_property = lf_streaming_plan_get_property;
	object_class->set_property = lf_streaming_plan_set_property;
	object_class->finalize = lf_streaming_plan_finalize;

	/**
	 * LfStreamingPlan:view-distance:
	 *
	 * Streaming radius in map pixels.
	 */
	properties[PROP_VIEW_DISTANCE] = g_param_spec_int("view-distance", NULL,
		"Streaming radius in map pixels", LF_STREAMING_MIN_VIEW_DISTANCE,
		LF_STREAMING_MAX_VIEW_DISTANCE, DEFAULT_VIEW_DISTANCE,
		G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties(object_class, N_PROPS, properties);
}

static void
lf_streaming_plan_init(LfStreamingPlan *self)
{
	self->view_distance = DEFAULT_VIEW_DISTANCE;
	self->loaded = g_array_new(FALSE, FALSE, sizeof(LfMapPixel));
	self->loaded_set = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->loads = g_array_new(FALSE, FALSE, sizeof(LfMapPixel));
	self->unloads = g_array_new(FALSE, FALSE, sizeof(LfMapPixel));
	self->dirty = TRUE;
	self->reset_pending = TRUE;
}

LfStreamingPlan *
lf_streaming_plan_new(gint view_distance)
{
	LfStreamingPlan *self;

	self = (LfStreamingPlan *)g_object_new(LF_TYPE_STREAMING_PLAN, NULL);
	lf_streaming_plan_set_view_distance(self, view_distance);
	return self;
}

LfStreamingPlan *
lf_streaming_plan_new_from_config(LfConfig *config)
{
	LfStreamingPlan *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	self = (LfStreamingPlan *)g_object_new(LF_TYPE_STREAMING_PLAN, NULL);
	g_object_bind_property(config, "world-view-distance", self, "view-distance",
	                       G_BINDING_SYNC_CREATE);
	return self;
}

gint
lf_streaming_plan_get_view_distance(LfStreamingPlan *self)
{
	g_return_val_if_fail(LF_IS_STREAMING_PLAN(self), DEFAULT_VIEW_DISTANCE);
	return self->view_distance;
}

void
lf_streaming_plan_set_view_distance(
	LfStreamingPlan *self,
	gint             view_distance
){
	g_return_if_fail(LF_IS_STREAMING_PLAN(self));

	view_distance = CLAMP(view_distance, LF_STREAMING_MIN_VIEW_DISTANCE,
	                      LF_STREAMING_MAX_VIEW_DISTANCE);
	if (view_distance == self->view_distance)
		return;
	self->view_distance = view_distance;
	self->dirty = TRUE;
	g_object_notify_by_pspec(G_OBJECT(self), properties[PROP_VIEW_DISTANCE]);
}

/*
 * lf_streaming_plan_reset:
 * Everything loaded becomes an unload at the next update (DFU's
 * CollectTerrains(true) after a teleport).
 */
void
lf_streaming_plan_reset(
	LfStreamingPlan *self,
	gint             map_pixel_x,
	gint             map_pixel_y
){
	g_return_if_fail(LF_IS_STREAMING_PLAN(self));

	map_pixel_x = CLAMP(map_pixel_x, 0, LF_MAP_PIXEL_WIDTH - 1);
	map_pixel_y = CLAMP(map_pixel_y, 0, LF_MAP_PIXEL_HEIGHT - 1);
	self->origin_x = map_pixel_x;
	self->origin_y = map_pixel_y;
	self->current_x = map_pixel_x;
	self->current_y = map_pixel_y;
	self->previous_x = map_pixel_x;
	self->previous_y = map_pixel_y;
	self->dirty = TRUE;
	self->reset_pending = TRUE;
}

/* --- coordinates --- */

void
lf_streaming_plan_engine_to_world(
	LfStreamingPlan *self,
	const gfloat    *position,
	gdouble         *world_x,
	gdouble         *world_z
){
	gint origin_world_x;
	gint origin_world_z;

	g_return_if_fail(LF_IS_STREAMING_PLAN(self));
	g_return_if_fail(position != NULL);

	lf_map_coords_map_pixel_to_world_coord(self->origin_x, self->origin_y,
	                                       &origin_world_x, &origin_world_z);
	if (world_x != NULL)
		*world_x = (gdouble)origin_world_x + (gdouble)position[0] * SCENE_MAP_RATIO;
	if (world_z != NULL)
		*world_z = (gdouble)origin_world_z - (gdouble)position[2] * SCENE_MAP_RATIO;
}

void
lf_streaming_plan_world_to_engine(
	LfStreamingPlan *self,
	gdouble          world_x,
	gdouble          world_z,
	gfloat          *out_position
){
	gint origin_world_x;
	gint origin_world_z;

	g_return_if_fail(LF_IS_STREAMING_PLAN(self));
	g_return_if_fail(out_position != NULL);

	lf_map_coords_map_pixel_to_world_coord(self->origin_x, self->origin_y,
	                                       &origin_world_x, &origin_world_z);
	out_position[0] = (gfloat)((world_x - (gdouble)origin_world_x) / SCENE_MAP_RATIO);
	out_position[1] = self->origin_height;
	out_position[2] = (gfloat)(-(world_z - (gdouble)origin_world_z) / SCENE_MAP_RATIO);
}

/*
 * lf_streaming_plan_engine_to_map_pixel:
 * WorldCoordToMapPixel divides with truncation; floor keeps positions
 * just west or north of the map on the right side.
 */
gboolean
lf_streaming_plan_engine_to_map_pixel(
	LfStreamingPlan *self,
	const gfloat    *position,
	gint            *map_pixel_x,
	gint            *map_pixel_y
){
	gdouble world_x;
	gdouble world_z;
	gint64 x;
	gint64 y;
	gboolean inside;

	g_return_val_if_fail(LF_IS_STREAMING_PLAN(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	lf_streaming_plan_engine_to_world(self, position, &world_x, &world_z);
	x = (gint64)floor(world_x / (gdouble)LF_WORLD_MAP_TERRAIN_DIM);
	y = (gint64)(LF_MAP_PIXEL_HEIGHT - 1) - (gint64)floor(world_z / (gdouble)LF_WORLD_MAP_TERRAIN_DIM);
	inside = x >= 0 && x < LF_MAP_PIXEL_WIDTH && y >= 0 && y < LF_MAP_PIXEL_HEIGHT;
	if (map_pixel_x != NULL)
		*map_pixel_x = (gint)CLAMP(x, 0, LF_MAP_PIXEL_WIDTH - 1);
	if (map_pixel_y != NULL)
		*map_pixel_y = (gint)CLAMP(y, 0, LF_MAP_PIXEL_HEIGHT - 1);
	return inside;
}

void
lf_streaming_plan_get_map_pixel_origin(
	LfStreamingPlan *self,
	gint             map_pixel_x,
	gint             map_pixel_y,
	gfloat          *out_origin
){
	g_return_if_fail(LF_IS_STREAMING_PLAN(self));
	g_return_if_fail(out_origin != NULL);

	/* xdif * scale, -ydif * scale in Unity; Z mirrored for the engine */
	out_origin[0] = (gfloat)(map_pixel_x - self->origin_x) * LF_TERRAIN_SIZE;
	out_origin[1] = self->origin_height;
	out_origin[2] = (gfloat)(map_pixel_y - self->origin_y) * LF_TERRAIN_SIZE;
}

void
lf_streaming_plan_get_absolute_origin(
	LfStreamingPlan *self,
	gdouble         *out_origin
){
	g_return_if_fail(LF_IS_STREAMING_PLAN(self));
	g_return_if_fail(out_origin != NULL);

	out_origin[0] = (gdouble)self->origin_x * TERRAIN_SIZE_D;
	out_origin[1] = -(gdouble)self->origin_height;
	out_origin[2] = (gdouble)(self->origin_y + 1) * TERRAIN_SIZE_D;
}

void
lf_streaming_plan_get_origin_map_pixel(
	LfStreamingPlan *self,
	gint            *map_pixel_x,
	gint            *map_pixel_y
){
	g_return_if_fail(LF_IS_STREAMING_PLAN(self));
	if (map_pixel_x != NULL)
		*map_pixel_x = self->origin_x;
	if (map_pixel_y != NULL)
		*map_pixel_y = self->origin_y;
}

gfloat
lf_streaming_plan_get_origin_height(LfStreamingPlan *self)
{
	g_return_val_if_fail(LF_IS_STREAMING_PLAN(self), 0.0f);
	return self->origin_height;
}

/* --- the loaded set --- */

static gboolean
in_range(
	LfStreamingPlan *self,
	gint             x,
	gint             y
){
	return ABS(x - self->current_x) <= self->view_distance &&
	       ABS(y - self->current_y) <= self->view_distance;
}

/*
 * rebuild:
 * New set = the square around the current pixel clipped to the map
 * (PlaceTerrain refuses pixels outside 0-999 x 0-499).  Loads are
 * emitted ring by ring outward, each ring in UpdateWorld's y-then-x
 * scan order; unloads keep the old set's order.
 */
static void
rebuild(LfStreamingPlan *self)
{
	g_autoptr(GArray) next = NULL;
	g_autoptr(GHashTable) next_set = NULL;
	gint ring;
	guint i;

	next = g_array_new(FALSE, FALSE, sizeof(LfMapPixel));
	next_set = g_hash_table_new(g_direct_hash, g_direct_equal);

	for (ring = 0; ring <= self->view_distance; ring++) {
		gint y;

		for (y = self->current_y - ring; y <= self->current_y + ring; y++) {
			gint x;

			for (x = self->current_x - ring; x <= self->current_x + ring; x++) {
				LfMapPixel pixel;

				if (MAX(ABS(x - self->current_x), ABS(y - self->current_y)) != ring)
					continue;
				if (x < 0 || x >= LF_MAP_PIXEL_WIDTH || y < 0 || y >= LF_MAP_PIXEL_HEIGHT)
					continue;
				pixel.x = x;
				pixel.y = y;
				g_array_append_val(next, pixel);
				g_hash_table_add(next_set, pixel_key(x, y));
				if (!g_hash_table_contains(self->loaded_set, pixel_key(x, y)))
					g_array_append_val(self->loads, pixel);
			}
		}
	}

	for (i = 0; i < self->loaded->len; i++) {
		LfMapPixel *old;

		old = &g_array_index(self->loaded, LfMapPixel, i);
		if (!g_hash_table_contains(next_set, pixel_key(old->x, old->y)))
			g_array_append_val(self->unloads, *old);
	}

	g_array_unref(self->loaded);
	g_hash_table_unref(self->loaded_set);
	self->loaded = (GArray *)g_steal_pointer(&next);
	self->loaded_set = (GHashTable *)g_steal_pointer(&next_set);
}

gboolean
lf_streaming_plan_update(
	LfStreamingPlan *self,
	const gfloat    *player_position
){
	gint x;
	gint y;
	gboolean changed;

	g_return_val_if_fail(LF_IS_STREAMING_PLAN(self), FALSE);
	g_return_val_if_fail(player_position != NULL, FALSE);

	g_array_set_size(self->loads, 0);
	g_array_set_size(self->unloads, 0);

	/* a reset forgets the old set: everything loaded goes away */
	if (self->reset_pending) {
		g_array_append_vals(self->unloads, self->loaded->data, self->loaded->len);
		g_array_set_size(self->loaded, 0);
		g_hash_table_remove_all(self->loaded_set);
	}

	lf_streaming_plan_engine_to_map_pixel(self, player_position, &x, &y);
	changed = x != self->current_x || y != self->current_y;
	if (changed) {
		self->previous_x = self->current_x;
		self->previous_y = self->current_y;
		self->current_x = x;
		self->current_y = y;
	}

	if (changed || self->dirty)
		rebuild(self);

	changed = changed || self->reset_pending;
	self->dirty = FALSE;
	self->reset_pending = FALSE;
	return changed;
}

const LfMapPixel *
lf_streaming_plan_get_loads(
	LfStreamingPlan *self,
	guint           *n_pixels
){
	g_return_val_if_fail(LF_IS_STREAMING_PLAN(self), NULL);
	g_return_val_if_fail(n_pixels != NULL, NULL);
	*n_pixels = self->loads->len;
	return (const LfMapPixel *)self->loads->data;
}

const LfMapPixel *
lf_streaming_plan_get_unloads(
	LfStreamingPlan *self,
	guint           *n_pixels
){
	g_return_val_if_fail(LF_IS_STREAMING_PLAN(self), NULL);
	g_return_val_if_fail(n_pixels != NULL, NULL);
	*n_pixels = self->unloads->len;
	return (const LfMapPixel *)self->unloads->data;
}

const LfMapPixel *
lf_streaming_plan_get_loaded(
	LfStreamingPlan *self,
	guint           *n_pixels
){
	g_return_val_if_fail(LF_IS_STREAMING_PLAN(self), NULL);
	g_return_val_if_fail(n_pixels != NULL, NULL);
	*n_pixels = self->loaded->len;
	return (const LfMapPixel *)self->loaded->data;
}

gboolean
lf_streaming_plan_is_loaded(
	LfStreamingPlan *self,
	gint             map_pixel_x,
	gint             map_pixel_y
){
	g_return_val_if_fail(LF_IS_STREAMING_PLAN(self), FALSE);

	if (map_pixel_x < 0 || map_pixel_x >= LF_MAP_PIXEL_WIDTH ||
	    map_pixel_y < 0 || map_pixel_y >= LF_MAP_PIXEL_HEIGHT)
		return FALSE;
	return g_hash_table_contains(self->loaded_set, pixel_key(map_pixel_x, map_pixel_y)) &&
	       in_range(self, map_pixel_x, map_pixel_y);
}

void
lf_streaming_plan_get_current_map_pixel(
	LfStreamingPlan *self,
	gint            *map_pixel_x,
	gint            *map_pixel_y
){
	g_return_if_fail(LF_IS_STREAMING_PLAN(self));
	if (map_pixel_x != NULL)
		*map_pixel_x = self->current_x;
	if (map_pixel_y != NULL)
		*map_pixel_y = self->current_y;
}

void
lf_streaming_plan_get_previous_map_pixel(
	LfStreamingPlan *self,
	gint            *map_pixel_x,
	gint            *map_pixel_y
){
	g_return_if_fail(LF_IS_STREAMING_PLAN(self));
	if (map_pixel_x != NULL)
		*map_pixel_x = self->previous_x;
	if (map_pixel_y != NULL)
		*map_pixel_y = self->previous_y;
}

gint
lf_streaming_plan_get_terrain_distance(
	LfStreamingPlan *self,
	gint             map_pixel_x,
	gint             map_pixel_y
){
	g_return_val_if_fail(LF_IS_STREAMING_PLAN(self), 0);
	return MAX(ABS(map_pixel_x - self->current_x), ABS(map_pixel_y - self->current_y));
}

/* --- floating origin --- */

gboolean
lf_streaming_plan_rebase(
	LfStreamingPlan *self,
	const gfloat    *player_position,
	gfloat          *out_offset
){
	gint dx;
	gint dy;
	gfloat y_change;

	g_return_val_if_fail(LF_IS_STREAMING_PLAN(self), FALSE);
	g_return_val_if_fail(player_position != NULL, FALSE);
	g_return_val_if_fail(out_offset != NULL, FALSE);

	y_change = 0.0f;
	if (player_position[1] < -LF_FLOATING_ORIGIN_VERTICAL_THRESHOLD ||
	    player_position[1] > LF_FLOATING_ORIGIN_VERTICAL_THRESHOLD)
		y_change = -player_position[1];

	dx = self->current_x - self->origin_x;
	dy = self->current_y - self->origin_y;

	/* Unity offset (-dx * S, y, +dy * S) with Z mirrored */
	out_offset[0] = -(gfloat)dx * LF_TERRAIN_SIZE;
	out_offset[1] = y_change;
	out_offset[2] = -(gfloat)dy * LF_TERRAIN_SIZE;
	if (dx == 0 && dy == 0 && y_change == 0.0f)
		return FALSE;

	self->origin_x = self->current_x;
	self->origin_y = self->current_y;
	self->origin_height += y_change;
	return TRUE;
}

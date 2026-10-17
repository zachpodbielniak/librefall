/*
 * lf-portal-stone.c - the Portal Stone: a stone that binds places and returns to them
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Our own variation on Daggerfall Online's Portal Stone (MIT License,
 * Copyright (c) 2026 Lattymoy): its holds (alive, the open sky, no foe
 * near, no journey) are kept; the portal anywhere on the map becomes a
 * return to bound places, and the stone is not spent.  See
 * docs/travel/portal-stone.org.
 */

#include "librefall.h"
#include "travel/lf-portal-stone-private.h"
#include "entity/lf-progression-private.h"

#include <math.h>
#include <string.h>

#define STONE_DATA_KEY "lf-portal-stone"
#define STONE_OWNER    "portal-stone"
#define BINDS_TYPE     "a(siidd)"

/* the stone's look: the Diamond (gems, index 3) */
#define STONE_GROUP    (LF_ITEM_GROUP_GEMS)
#define STONE_INDEX    (3)

typedef struct {
	gchar   *name;
	gint     map_x;
	gint     map_y;
	gdouble  world_x;   /* Daggerfall world units */
	gdouble  world_z;
} Bind;

struct _LfPortalStone {
	GObject     parent_instance;

	LfSession  *session;   /* weak */
	LfHookBus  *hooks;
	gchar      *owner;
	GPtrArray  *binds;     /* Bind */
};

enum {
	SIGNAL_USE_REQUESTED,
	SIGNAL_TRAVELLED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfPortalStone, lf_portal_stone, G_TYPE_OBJECT)

static void
bind_free(gpointer data)
{
	Bind *b;

	b = (Bind *)data;
	g_free(b->name);
	g_free(b);
}

static void
lf_portal_stone_dispose(GObject *object)
{
	LfPortalStone *self;

	self = LF_PORTAL_STONE(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_portal_stone_parent_class)->dispose(object);
}

static void
lf_portal_stone_finalize(GObject *object)
{
	LfPortalStone *self;

	self = LF_PORTAL_STONE(object);
	g_free(self->owner);
	g_ptr_array_unref(self->binds);
	G_OBJECT_CLASS(lf_portal_stone_parent_class)->finalize(object);
}

static void
lf_portal_stone_class_init(LfPortalStoneClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_portal_stone_dispose;
	object_class->finalize = lf_portal_stone_finalize;

	signals[SIGNAL_USE_REQUESTED] = g_signal_new("use-requested", G_TYPE_FROM_CLASS(klass),
	                                             G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                             G_TYPE_NONE, 0);
	signals[SIGNAL_TRAVELLED] = g_signal_new("travelled", G_TYPE_FROM_CLASS(klass),
	                                         G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                         G_TYPE_NONE, 1, G_TYPE_UINT);
}

static void
lf_portal_stone_init(LfPortalStone *self)
{
	self->binds = g_ptr_array_new_with_free_func(bind_free);
}

/* =========================================================================
 * The stone's magic effect: "used" asks the stone for a place
 * ========================================================================= */

#define LF_TYPE_PORTAL_STONE_EFFECT (lf_portal_stone_effect_get_type())
G_DECLARE_FINAL_TYPE(LfPortalStoneEffect, lf_portal_stone_effect, LF, PORTAL_STONE_EFFECT, LfEffect)

struct _LfPortalStoneEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfPortalStoneEffect, lf_portal_stone_effect, LF_TYPE_EFFECT)

static gboolean
stone_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	LfEffectManager *manager;
	LfSession *session;
	LfPortalStone *stone;

	(void)effect;
	(void)param;
	(void)target;
	(void)item;
	(void)source_damage;
	if (context != LF_PAYLOAD_FLAGS_USED || source == NULL)
		return FALSE;
	manager = lf_entity_get_effects(source);
	session = manager != NULL ? lf_effect_manager_get_session(manager) : NULL;
	stone = session != NULL ? lf_portal_stone_get_for_session(session) : NULL;
	if (stone == NULL)
		return FALSE;
	/* the stone is not spent and does not wear */
	result->durability_loss = 0;
	lf_portal_stone_request_use(stone);
	return TRUE;
}

static void
lf_portal_stone_effect_class_init(LfPortalStoneEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->enchantment_payload = stone_payload;
}

static void
lf_portal_stone_effect_init(LfPortalStoneEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, LF_PORTAL_STONE_EFFECT_KEY);
	props->show_spell_icon = FALSE;
	props->payload_flags = LF_PAYLOAD_FLAGS_USED;
}

/* =========================================================================
 * The stone
 * ========================================================================= */

guint
lf_portal_stone_get_count(LfPortalStone *self)
{
	g_return_val_if_fail(LF_IS_PORTAL_STONE(self), 0);
	return self->binds->len;
}

const gchar *
lf_portal_stone_get_bind(
	LfPortalStone *self,
	guint          index,
	gint          *out_map_x,
	gint          *out_map_y
){
	const Bind *b;

	g_return_val_if_fail(LF_IS_PORTAL_STONE(self), NULL);

	if (index >= self->binds->len)
		return NULL;
	b = (const Bind *)g_ptr_array_index(self->binds, index);
	if (out_map_x != NULL)
		*out_map_x = b->map_x;
	if (out_map_y != NULL)
		*out_map_y = b->map_y;
	return b->name;
}

gboolean
lf_portal_stone_check_holds(
	LfPortalStone  *self,
	GError        **error
){
	LfWorld *world;
	LfJourney *journey;

	g_return_val_if_fail(LF_IS_PORTAL_STONE(self), FALSE);

	if (self->session == NULL || lf_session_is_player_dead(self->session)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You cannot use this now.");
		return FALSE;
	}
	world = lf_session_get_world(self->session);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "The Portal Stone only answers under the open sky.");
		return FALSE;
	}
	if (lf_progression_enemy_near(self->session, LF_TRAVEL_ENEMY_RANGE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "You cannot use the Portal Stone with enemies nearby.");
		return FALSE;
	}
	journey = lf_journey_get_for_session(self->session);
	if (journey != NULL && lf_journey_get_state(journey) == LF_JOURNEY_STATE_TRAVELLING) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "You cannot use the Portal Stone on a journey.");
		return FALSE;
	}
	return TRUE;
}

/* the player's world position and pixel */
static gboolean
player_spot(
	LfPortalStone *self,
	gdouble       *wx,
	gdouble       *wz,
	gint          *x,
	gint          *y
){
	LfOverworld *ov;
	gfloat feet[3];

	ov = lf_world_get_overworld(lf_session_get_world(self->session));
	if (ov == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	lf_streaming_plan_engine_to_world(lf_overworld_get_streaming_plan(ov), feet, wx, wz);
	return lf_streaming_plan_engine_to_map_pixel(lf_overworld_get_streaming_plan(ov), feet, x, y);
}

gint
lf_portal_stone_bind_here(
	LfPortalStone  *self,
	GError        **error
){
	LfMapsFile *maps;
	Bind *b;
	gdouble wx;
	gdouble wz;
	gint x;
	gint y;
	guint region;
	guint location;
	guint i;

	g_return_val_if_fail(LF_IS_PORTAL_STONE(self), -1);

	if (!lf_portal_stone_check_holds(self, error))
		return -1;
	if (!player_spot(self, &wx, &wz, &x, &y)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The Portal Stone finds no ground here.");
		return -1;
	}
	if (self->binds->len >= LF_PORTAL_STONE_MAX_BINDS) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "The Portal Stone already holds %d places.", LF_PORTAL_STONE_MAX_BINDS);
		return -1;
	}
	for (i = 0; i < self->binds->len; i++) {
		const Bind *o;

		o = (const Bind *)g_ptr_array_index(self->binds, i);
		if (o->map_x == x && o->map_y == y) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "The Portal Stone already holds %s.", o->name);
			return -1;
		}
	}

	/* the name: the pixel's location, or the wilds of its region */
	b = g_new0(Bind, 1);
	b->map_x = x;
	b->map_y = y;
	b->world_x = wx;
	b->world_z = wz;
	maps = lf_world_get_maps(lf_session_get_world(self->session));
	if (lf_maps_file_find_location_at_map_pixel(maps, x, y, &region, &location, NULL)) {
		g_autoptr(LfRegion) r = NULL;
		const LfLocationSummary *s;

		r = lf_maps_file_get_region(maps, region, NULL);
		s = r != NULL ? lf_region_get_location(r, location) : NULL;
		if (s != NULL)
			b->name = g_strdup(s->name);
	}
	if (b->name == NULL) {
		gint ri;

		ri = lf_maps_file_get_region_for_map_pixel(maps, x, y);
		b->name = ri >= 0 && lf_maps_file_get_region_name((guint)ri) != NULL
		          ? g_strdup_printf("the wilds of %s", lf_maps_file_get_region_name((guint)ri))
		          : g_strdup_printf("the wilds at %d, %d", x, y);
	}
	g_ptr_array_add(self->binds, b);
	{
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("The Portal Stone remembers %s.", b->name);
		lf_session_post_message(self->session, text);
	}
	return (gint)self->binds->len - 1;
}

gboolean
lf_portal_stone_unbind(
	LfPortalStone *self,
	guint          index
){
	g_return_val_if_fail(LF_IS_PORTAL_STONE(self), FALSE);

	if (index >= self->binds->len)
		return FALSE;
	g_ptr_array_remove_index(self->binds, index);
	return TRUE;
}

gboolean
lf_portal_stone_travel(
	LfPortalStone  *self,
	guint           index,
	GError        **error
){
	LfWorld *world;
	LfOverworld *ov;
	const Bind *b;
	gfloat pos[3];
	gfloat ground;

	g_return_val_if_fail(LF_IS_PORTAL_STONE(self), FALSE);

	if (index >= self->binds->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "The Portal Stone holds no such place.");
		return FALSE;
	}
	if (!lf_portal_stone_check_holds(self, error))
		return FALSE;
	b = (const Bind *)g_ptr_array_index(self->binds, index);
	world = lf_session_get_world(self->session);
	if (!lf_world_teleport_map_pixel(world, b->map_x, b->map_y, LF_ARRIVAL_ORIGIN, error))
		return FALSE;
	/* then the bound spot itself, on its ground once the pixel stands */
	ov = lf_world_get_overworld(world);
	if (ov != NULL) {
		lf_streaming_plan_world_to_engine(lf_overworld_get_streaming_plan(ov), b->world_x, b->world_z, pos);
		if (lf_overworld_get_ground_height(ov, pos[0], pos[2], &ground)) {
			pos[1] = ground;
			lf_session_teleport_player(self->session, pos);
		}
	}
	if (lf_session_get_encounters(self->session) != NULL)
		lf_encounters_prevent_spawns(lf_session_get_encounters(self->session), self->session);
	{
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("The Portal Stone carries you to %s.", b->name);
		lf_session_post_message(self->session, text);
	}
	g_signal_emit(self, signals[SIGNAL_TRAVELLED], 0, index);
	return TRUE;
}

gboolean
lf_portal_stone_is_item(LfItem *item)
{
	guint i;

	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	for (i = 0; i < lf_item_get_custom_enchantment_count(item); i++) {
		const gchar *key;

		if (lf_item_get_custom_enchantment(item, i, &key, NULL) && key != NULL &&
		    strcmp(key, LF_PORTAL_STONE_EFFECT_KEY) == 0)
			return TRUE;
	}
	return FALSE;
}

LfItem *
lf_portal_stone_give(
	LfPortalStone  *self,
	GError        **error
){
	g_autoptr(LfItem) item = NULL;
	LfItemCollection *items;
	LfItemTemplateTable *templates;
	guint i;

	g_return_val_if_fail(LF_IS_PORTAL_STONE(self), NULL);

	if (self->session == NULL || lf_session_get_player(self->session) == NULL ||
	    (templates = lf_session_get_item_templates(self->session)) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "portal stone: no player or item templates");
		return NULL;
	}
	items = lf_entity_get_items(LF_ENTITY(lf_session_get_player(self->session)));
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *have;

		have = lf_item_collection_get_item(items, i);
		if (have != NULL && lf_portal_stone_is_item(have))
			return have;
	}
	item = lf_item_new(templates, STONE_GROUP, STONE_INDEX, error);
	if (item == NULL)
		return NULL;
	lf_item_set_custom_name(item, LF_PORTAL_STONE_NAME);
	lf_item_add_custom_enchantment(item, LF_PORTAL_STONE_EFFECT_KEY, NULL);
	lf_item_set_identified(item, TRUE);
	return lf_item_collection_add(items, item);
}

void
lf_portal_stone_clear(LfPortalStone *self)
{
	g_return_if_fail(LF_IS_PORTAL_STONE(self));
	g_ptr_array_set_size(self->binds, 0);
}

void
lf_portal_stone_request_use(LfPortalStone *self)
{
	g_autoptr(GError) error = NULL;

	g_return_if_fail(LF_IS_PORTAL_STONE(self));

	if (!lf_portal_stone_check_holds(self, &error)) {
		lf_session_post_message(self->session, error->message);
		return;
	}
	g_signal_emit(self, signals[SIGNAL_USE_REQUESTED], 0);
}

/* =========================================================================
 * Saves (in the journey's section)
 * ========================================================================= */

GVariant *
lf_portal_stone_save_binds(LfPortalStone *self)
{
	GVariantBuilder b;
	guint i;

	g_return_val_if_fail(LF_IS_PORTAL_STONE(self), NULL);

	g_variant_builder_init(&b, G_VARIANT_TYPE(BINDS_TYPE));
	for (i = 0; i < self->binds->len; i++) {
		const Bind *o;

		o = (const Bind *)g_ptr_array_index(self->binds, i);
		g_variant_builder_add(&b, "(siidd)", o->name, o->map_x, o->map_y, o->world_x, o->world_z);
	}
	return g_variant_builder_end(&b);
}

gboolean
lf_portal_stone_check_binds(
	GVariant  *binds,
	GError   **error
){
	GVariantIter iter;
	const gchar *name;
	gint x;
	gint y;
	gdouble wx;
	gdouble wz;

	if (binds == NULL || !g_variant_is_of_type(binds, G_VARIANT_TYPE(BINDS_TYPE)) ||
	    g_variant_n_children(binds) > LF_PORTAL_STONE_MAX_BINDS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "portal stone: the places are broken");
		return FALSE;
	}
	g_variant_iter_init(&iter, binds);
	while (g_variant_iter_next(&iter, "(&siidd)", &name, &x, &y, &wx, &wz)) {
		if (x < 0 || x >= LF_MAP_PIXEL_WIDTH || y < 0 || y >= LF_MAP_PIXEL_HEIGHT ||
		    !isfinite(wx) || !isfinite(wz) || name[0] == '\0') {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "portal stone: a place is off the map");
			return FALSE;
		}
	}
	return TRUE;
}

void
lf_portal_stone_restore_binds(
	LfPortalStone *self,
	GVariant      *binds
){
	GVariantIter iter;
	const gchar *name;
	gint x;
	gint y;
	gdouble wx;
	gdouble wz;

	g_return_if_fail(LF_IS_PORTAL_STONE(self));

	g_ptr_array_set_size(self->binds, 0);
	g_variant_iter_init(&iter, binds);
	while (g_variant_iter_next(&iter, "(&siidd)", &name, &x, &y, &wx, &wz)) {
		Bind *b;

		b = g_new0(Bind, 1);
		b->name = g_strdup(name);
		b->map_x = x;
		b->map_y = y;
		b->world_x = wx;
		b->world_z = wz;
		g_ptr_array_add(self->binds, b);
	}
}

/* =========================================================================
 * Attached to a session
 * ========================================================================= */

static void
register_effect(LfPortalStone *self)
{
	g_autoptr(GError) error = NULL;
	LfMagic *magic;
	LfEffectRegistry *registry;

	magic = self->session != NULL ? lf_session_get_magic(self->session) : NULL;
	registry = magic != NULL ? lf_magic_get_registry(magic) : lf_effect_registry_get_default();
	if (registry == NULL || lf_effect_registry_has_key(registry, LF_PORTAL_STONE_EFFECT_KEY))
		return;
	if (!lf_effect_registry_register_type(registry, LF_TYPE_PORTAL_STONE_EFFECT, STONE_OWNER, FALSE, &error))
		g_message("portal stone: the effect is not registered: %s", error->message);
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfPortalStone *self;
	gboolean on;

	(void)event;
	self = LF_PORTAL_STONE(user_data);
	lf_portal_stone_clear(self);
	register_effect(self);
	on = FALSE;
	if (self->session != NULL)
		g_object_get(lf_session_get_config(self->session), "travel-portal-stone", &on, NULL);
	if (on) {
		g_autoptr(GError) error = NULL;

		if (lf_portal_stone_give(self, &error) == NULL)
			g_debug("portal stone: not given: %s", error->message);
	}
	return FALSE;
}

LfPortalStone *
lf_portal_stone_attach(LfSession *session)
{
	LfPortalStone *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_portal_stone_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfPortalStone *)g_object_new(LF_TYPE_PORTAL_STONE, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), STONE_DATA_KEY, self, g_object_unref);
	register_effect(self);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", STONE_OWNER, (gpointer)self);
		/* late: the new character's inventory exists by then */
		(void)lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner, on_new_game, self,
		                               NULL, LF_HOOK_PRIORITY_LATE);
	}
	return self;
}

LfPortalStone *
lf_portal_stone_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfPortalStone *)g_object_get_data(G_OBJECT(session), STONE_DATA_KEY);
}

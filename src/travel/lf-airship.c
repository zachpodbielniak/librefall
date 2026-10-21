/*
 * lf-airship.c - one flyable airship, sold and chartered in the major cities
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.4). Re-derived. No Kaedius code, number, mesh or text.
 *
 * The object lives on the session (qdata "lf-airship", a weak pointer
 * back). travel-request while aboard votes deny, so fast travel does
 * not also run, and a real-time leg starts from the event's from-x /
 * from-y toward map-x / map-y. pre-update flies that leg at
 * LF_AIRSHIP_SPEED. The deck slab exists only during the leg. A charter
 * is not saved. The owned ship, its city, its map pixel and its hold
 * are section "airship" version 1. NEW_GAME clears ownership so the
 * next character does not keep the ship. LOAD drops a half-finished
 * flight (the player is back on the ground at the stored pixel).
 */

#include "librefall.h"

#include "items/lf-items-private.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <string.h>

#define AIRSHIP_DATA_KEY "lf-airship"
#define AIRSHIP_OWNER    "airship"
#define AIRSHIP_HOLD_ID  (0xA1954101ULL)

struct _LfAirship {
	GObject parent_instance;

	LfSession   *session;     /* weak */
	LfHookBus   *hooks;       /* owned, nullable */
	gchar       *owner;       /* the hook owner tag */

	gboolean     owned;
	gboolean     aboard;
	gboolean     passage;     /* a charter; not saved */
	gboolean     in_transit;
	gchar       *city;        /* owned, nullable */
	gint         map_x;
	gint         map_y;

	gint         from_x;
	gint         from_y;
	gint         to_x;
	gint         to_y;
	gdouble      distance;
	gdouble      traveled;

	guint        deck_chunk;  /* 0 when the slab is not in the world */
	gdouble      traffic_phase;

	LfContainer         *hold;     /* owned */
	LfItemTemplateTable *table;    /* owned, nullable, lazy */
};

G_DEFINE_FINAL_TYPE(LfAirship, lf_airship, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* Options and the private item table                                   */

static gboolean
option_on(
	LfAirship   *self,
	const gchar *name
){
	gboolean on;

	if (self->session == NULL || lf_session_get_config(self->session) == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(lf_session_get_config(self->session), name, &on, NULL);
	return on;
}

/*
 * misc_table:
 * One misc-items template on its own table. A failure is returned to
 * the caller; it is not a g_warning (the test harness treats those as
 * fatal). The name is copied by the table.
 */
static LfItemTemplateTable *
misc_table(
	const gchar  *name,
	gint          price,
	gdouble       weight,
	GError      **error
){
	LfItemTemplate tmpl;
	GVariantBuilder root;
	GVariantBuilder groups;
	GVariantBuilder entry;
	GVariantBuilder list;
	GVariantBuilder materials;
	GVariantBuilder textures;
	GVariantBuilder column;
	g_autoptr(GVariant) data = NULL;
	guint i;
	const gchar *columns[] = { "weight", "value", "condition", "plate-armor" };

	memset(&tmpl, 0, sizeof(tmpl));
	tmpl.index = 0;
	tmpl.name = (gchar *)name;
	tmpl.base_price = price;
	tmpl.base_weight = weight;
	tmpl.hit_points = 1;

	g_variant_builder_init(&list, G_VARIANT_TYPE("av"));
	g_variant_builder_add(&list, "v", g_variant_new_int64(0));
	g_variant_builder_init(&entry, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&entry, "{sv}", "group", g_variant_new_string("misc-items"));
	g_variant_builder_add(&entry, "{sv}", "templates", g_variant_builder_end(&list));
	g_variant_builder_init(&groups, G_VARIANT_TYPE("av"));
	g_variant_builder_add(&groups, "v", g_variant_builder_end(&entry));

	g_variant_builder_init(&materials, G_VARIANT_TYPE_VARDICT);
	for (i = 0; i < G_N_ELEMENTS(columns); i++) {
		guint n;

		g_variant_builder_init(&column, G_VARIANT_TYPE("av"));
		for (n = 0; n < LF_ITEM_MATERIAL_COUNT; n++)
			g_variant_builder_add(&column, "v", g_variant_new_int64(0));
		g_variant_builder_add(&materials, "{sv}", columns[i], g_variant_builder_end(&column));
	}
	g_variant_builder_add(&materials, "{sv}", "leather-armor", g_variant_new_int64(0));
	g_variant_builder_add(&materials, "{sv}", "chain-armor", g_variant_new_int64(0));

	g_variant_builder_init(&textures, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&textures, "{sv}", "armor-archive-female", g_variant_new_int64(0));
	g_variant_builder_add(&textures, "{sv}", "armor-archive-male", g_variant_new_int64(0));

	g_variant_builder_init(&root, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&root, "{sv}", "groups", g_variant_builder_end(&groups));
	g_variant_builder_add(&root, "{sv}", "materials", g_variant_builder_end(&materials));
	g_variant_builder_add(&root, "{sv}", "textures", g_variant_builder_end(&textures));
	data = g_variant_ref_sink(g_variant_builder_end(&root));
	return lf_item_template_table_new_from_data(NULL, &tmpl, 1, data, error);
}

static gboolean
ensure_table(
	LfAirship  *self,
	GError    **error
){
	g_autoptr(GError) local = NULL;

	if (self->table != NULL)
		return TRUE;
	self->table = misc_table(LF_AIRSHIP_HOLD_ITEM, 1, 1.0, &local);
	if (self->table == NULL) {
		g_debug("airship: hold table was not built (%s)",
		        local != NULL ? local->message : "no table");
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	return TRUE;
}

/* Daggerfall, Wayrest and Sentinel. "Sentinel Docks" is not one of them. */
static const gchar *
major_city(const gchar *name)
{
	if (name == NULL)
		return NULL;
	if (g_ascii_strcasecmp(name, "Daggerfall") == 0)
		return "Daggerfall";
	if (g_ascii_strcasecmp(name, "Wayrest") == 0)
		return "Wayrest";
	if (g_ascii_strcasecmp(name, "Sentinel") == 0)
		return "Sentinel";
	return NULL;
}

static gint
player_gold(LfAirship *self)
{
	LfPlayer *player;

	if (self->session == NULL)
		return 0;
	player = lf_session_get_player(self->session);
	if (player == NULL)
		return 0;
	return lf_entity_get_gold(LF_ENTITY(player));
}

static void
set_gold(
	LfAirship *self,
	gint       gold
){
	LfPlayer *player;

	if (self->session == NULL)
		return;
	player = lf_session_get_player(self->session);
	if (player != NULL)
		lf_entity_set_gold(LF_ENTITY(player), gold);
}

/* ------------------------------------------------------------------ */
/* Deck slab                                                            */

static void
unmount_deck(LfAirship *self)
{
	LfWorld *world;
	LfCollisionWorld *collision;

	if (self->deck_chunk == 0 || self->session == NULL)
		return;
	world = lf_session_get_world(self->session);
	collision = world != NULL ? lf_world_get_collision(world) : NULL;
	if (collision != NULL)
		lf_collision_world_remove_static(collision, self->deck_chunk);
	self->deck_chunk = 0;
}

static void
mount_deck(LfAirship *self)
{
	LfWorld *world;
	LfCollisionWorld *collision;
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(GError) error = NULL;
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];
	gfloat d[3];
	guint chunk;

	unmount_deck(self);
	if (self->session == NULL)
		return;
	world = lf_session_get_world(self->session);
	collision = world != NULL ? lf_world_get_collision(world) : NULL;
	if (collision == NULL)
		return;
	/* two triangles, y = 0, covering the deck rectangle */
	a[0] = (gfloat)-LF_AIRSHIP_DECK_HALF_X;
	a[1] = 0.0f;
	a[2] = (gfloat)-LF_AIRSHIP_DECK_HALF_Z;
	b[0] = (gfloat)LF_AIRSHIP_DECK_HALF_X;
	b[1] = 0.0f;
	b[2] = (gfloat)-LF_AIRSHIP_DECK_HALF_Z;
	c[0] = (gfloat)LF_AIRSHIP_DECK_HALF_X;
	c[1] = 0.0f;
	c[2] = (gfloat)LF_AIRSHIP_DECK_HALF_Z;
	d[0] = (gfloat)-LF_AIRSHIP_DECK_HALF_X;
	d[1] = 0.0f;
	d[2] = (gfloat)LF_AIRSHIP_DECK_HALF_Z;
	geometry = lf_collision_geometry_new();
	lf_collision_geometry_append_triangle(geometry, a, b, c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(geometry, a, c, d, LF_COLLISION_TAG_STATIC);
	chunk = lf_collision_world_add_static(collision, geometry, NULL, &error);
	if (chunk == 0)
		g_debug("airship: deck slab was not added (%s)",
		        error != NULL ? error->message : "no chunk");
	self->deck_chunk = chunk;
}

static void
arrive(LfAirship *self)
{
	LfWorld *world;
	g_autoptr(GError) error = NULL;

	self->in_transit = FALSE;
	self->traveled = 0.0;
	self->map_x = self->to_x;
	self->map_y = self->to_y;
	unmount_deck(self);
	/* a charter ends on the ground; the owned ship stays boarded */
	if (!self->owned)
		self->aboard = FALSE;
	self->passage = FALSE;
	if (self->session == NULL)
		return;
	world = lf_session_get_world(self->session);
	if (world == NULL)
		return;
	/*
	 * The pixel may be one this fixture cannot build. The ship still
	 * records the destination; the player stays where the world left them.
	 */
	if (!lf_world_teleport_map_pixel(world, self->map_x, self->map_y, LF_ARRIVAL_ORIGIN, &error))
		g_debug("airship: arrival at %d,%d kept the stored map (%s)",
		        self->map_x, self->map_y,
		        error != NULL ? error->message : "no world");
}

static void
abort_flight(LfAirship *self)
{
	self->in_transit = FALSE;
	self->aboard = FALSE;
	self->passage = FALSE;
	self->traveled = 0.0;
	unmount_deck(self);
}

static void
clear_ownership(LfAirship *self)
{
	abort_flight(self);
	self->owned = FALSE;
	self->map_x = 0;
	self->map_y = 0;
	g_clear_pointer(&self->city, g_free);
	if (self->hold != NULL)
		lf_item_collection_clear(lf_container_get_items(self->hold));
}

/* ------------------------------------------------------------------ */
/* Hooks                                                                */

static gboolean
on_travel(
	LfHookEvent *event,
	gpointer     user_data
){
	LfAirship *self;
	gint from_x;
	gint from_y;
	gint to_x;
	gint to_y;
	gdouble dx;
	gdouble dy;

	self = LF_AIRSHIP(user_data);
	if (!option_on(self, "travel-airships") || !self->aboard)
		return FALSE;
	/* deny stops lf_travel_execute; the flight is this object's own clock */
	lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	if (self->in_transit)
		return FALSE;
	from_x = (gint)lf_hook_event_get_int(event, "from-x", 0);
	from_y = (gint)lf_hook_event_get_int(event, "from-y", 0);
	to_x = (gint)lf_hook_event_get_int(event, "map-x", from_x);
	to_y = (gint)lf_hook_event_get_int(event, "map-y", from_y);
	self->from_x = from_x;
	self->from_y = from_y;
	self->to_x = to_x;
	self->to_y = to_y;
	dx = (gdouble)(to_x - from_x);
	dy = (gdouble)(to_y - from_y);
	self->distance = sqrt(dx * dx + dy * dy);
	self->traveled = 0.0;
	self->in_transit = TRUE;
	mount_deck(self);
	if (self->distance <= 0.0)
		arrive(self);
	return FALSE;
}

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfAirship *self;
	gdouble delta;
	gdouble step;

	self = LF_AIRSHIP(user_data);
	delta = lf_hook_event_get_double(event, "delta", 0.0);
	if (!(delta > 0.0))
		delta = 0.0;
	if (option_on(self, "travel-air-traffic")) {
		self->traffic_phase += delta * 0.01;
		if (self->traffic_phase >= 1.0)
			self->traffic_phase -= floor(self->traffic_phase);
	}
	if (!option_on(self, "travel-airships")) {
		if (self->in_transit || self->aboard)
			abort_flight(self);
		return FALSE;
	}
	if (!self->in_transit)
		return FALSE;
	step = LF_AIRSHIP_SPEED * delta;
	self->traveled += step;
	if (self->traveled >= self->distance)
		arrive(self);
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	clear_ownership(LF_AIRSHIP(user_data));
	return FALSE;
}

/* a half-finished flight is not in the save; the pixel already stored is */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfAirship *self;

	(void)event;
	self = LF_AIRSHIP(user_data);
	self->in_transit = FALSE;
	self->aboard = FALSE;
	self->passage = FALSE;
	self->traveled = 0.0;
	unmount_deck(self);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Save                                                                 */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	LfAirship *self;
	GVariantBuilder root;
	g_autoptr(GVariant) hold = NULL;

	(void)error;
	self = LF_AIRSHIP(user_data);
	g_variant_builder_init(&root, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&root, "{sv}", "owned", g_variant_new_boolean(self->owned));
	g_variant_builder_add(&root, "{sv}", "city",
	                      g_variant_new_string(self->city != NULL ? self->city : ""));
	g_variant_builder_add(&root, "{sv}", "map-x", g_variant_new_int32(self->map_x));
	g_variant_builder_add(&root, "{sv}", "map-y", g_variant_new_int32(self->map_y));
	hold = lf_container_save_state(self->hold);
	g_variant_builder_add(&root, "{sv}", "hold", hold);
	return g_variant_ref_sink(g_variant_builder_end(&root));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	LfAirship *self;
	g_autoptr(GVariant) hold_state = NULL;
	g_autoptr(LfContainer) hold = NULL;
	g_autofree gchar *city = NULL;
	gboolean owned;
	gint32 map_x;
	gint32 map_y;

	self = LF_AIRSHIP(user_data);
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "airship: state is not a mapping");
		return FALSE;
	}
	owned = FALSE;
	map_x = 0;
	map_y = 0;
	if (!g_variant_lookup(state, "owned", "b", &owned)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "airship: \"owned\" is missing");
		return FALSE;
	}
	if (!g_variant_lookup(state, "city", "s", &city)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "airship: \"city\" is missing");
		return FALSE;
	}
	if (!g_variant_lookup(state, "map-x", "i", &map_x) ||
	    !g_variant_lookup(state, "map-y", "i", &map_y)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "airship: the map pixel is missing");
		return FALSE;
	}
	hold_state = g_variant_lookup_value(state, "hold", NULL);
	if (hold_state == NULL || !g_variant_is_of_type(hold_state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "airship: \"hold\" is missing");
		return FALSE;
	}
	if (!ensure_table(self, error))
		return FALSE;
	hold = lf_container_new_from_state(self->table, hold_state, error);
	if (hold == NULL)
		return FALSE;
	/* swap only once the whole record parsed */
	g_clear_pointer(&self->city, g_free);
	self->city = (gchar *)g_steal_pointer(&city);
	self->owned = owned;
	self->map_x = map_x;
	self->map_y = map_y;
	g_clear_object(&self->hold);
	self->hold = (LfContainer *)g_steal_pointer(&hold);
	self->in_transit = FALSE;
	self->aboard = FALSE;
	self->passage = FALSE;
	self->traveled = 0.0;
	unmount_deck(self);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Type                                                                 */

static void
lf_airship_dispose(GObject *object)
{
	LfAirship *self;

	self = LF_AIRSHIP(object);
	unmount_deck(self);
	if (self->hooks != NULL && self->owner != NULL)
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->hold);
	g_clear_object(&self->table);
	G_OBJECT_CLASS(lf_airship_parent_class)->dispose(object);
}

static void
lf_airship_finalize(GObject *object)
{
	LfAirship *self;

	self = LF_AIRSHIP(object);
	g_free(self->owner);
	g_free(self->city);
	G_OBJECT_CLASS(lf_airship_parent_class)->finalize(object);
}

static void
lf_airship_class_init(LfAirshipClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_airship_dispose;
	object_class->finalize = lf_airship_finalize;
}

static void
lf_airship_init(LfAirship *self)
{
	gfloat origin[3];

	origin[0] = 0.0f;
	origin[1] = 0.0f;
	origin[2] = 0.0f;
	self->hold = lf_container_new(LF_CONTAINER_KIND_HOUSE_CONTAINER, AIRSHIP_HOLD_ID, origin);
}

/* ------------------------------------------------------------------ */
/* Public                                                               */

LfAirship *
lf_airship_attach(LfSession *session)
{
	LfAirship *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_airship_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfAirship *)g_object_new(LF_TYPE_AIRSHIP, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), AIRSHIP_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", AIRSHIP_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_TRAVEL_REQUEST, self->owner,
		                         on_travel, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE, self->owner,
		                         on_pre_update, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner,
		                         on_new_game, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, self->owner,
		                         on_load, self, NULL, 0);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_AIRSHIP_SAVE_SECTION, LF_SAVE_VERSION_AIRSHIP,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfAirship *
lf_airship_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfAirship *)g_object_get_data(G_OBJECT(session), AIRSHIP_DATA_KEY);
}

gboolean
lf_airship_buy(
	LfAirship    *self,
	const gchar  *city,
	GError      **error
){
	const gchar *major;
	gint gold;
	LfWorld *world;

	g_return_val_if_fail(LF_IS_AIRSHIP(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!option_on(self, "travel-airships")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "airship: travel.airships is off");
		return FALSE;
	}
	major = major_city(city);
	if (major == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "airship: %s has no shipwright", city != NULL ? city : "(none)");
		return FALSE;
	}
	if (self->owned) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "airship: you already own one");
		return FALSE;
	}
	gold = player_gold(self);
	if (gold < LF_AIRSHIP_PRICE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "airship: %d gold is short of %d", gold, LF_AIRSHIP_PRICE);
		return FALSE;
	}
	set_gold(self, gold - LF_AIRSHIP_PRICE);
	self->owned = TRUE;
	g_free(self->city);
	self->city = g_strdup(major);
	self->map_x = 0;
	self->map_y = 0;
	if (self->session != NULL) {
		world = lf_session_get_world(self->session);
		if (world != NULL)
			lf_world_get_map_pixel(world, &self->map_x, &self->map_y);
	}
	return TRUE;
}

gboolean
lf_airship_charter(
	LfAirship    *self,
	const gchar  *city,
	GError      **error
){
	gint gold;

	g_return_val_if_fail(LF_IS_AIRSHIP(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!option_on(self, "travel-airships")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "airship: travel.airships is off");
		return FALSE;
	}
	if (major_city(city) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "airship: %s has no charter desk", city != NULL ? city : "(none)");
		return FALSE;
	}
	if (self->owned || self->aboard) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "airship: a charter is for someone without a ship aboard");
		return FALSE;
	}
	gold = player_gold(self);
	if (gold < LF_AIRSHIP_CHARTER) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "airship: %d gold is short of a %d passage", gold, LF_AIRSHIP_CHARTER);
		return FALSE;
	}
	set_gold(self, gold - LF_AIRSHIP_CHARTER);
	self->aboard = TRUE;
	self->passage = TRUE;
	return TRUE;
}

gboolean
lf_airship_board(LfAirship *self)
{
	g_return_val_if_fail(LF_IS_AIRSHIP(self), FALSE);

	if (!option_on(self, "travel-airships") || !self->owned)
		return FALSE;
	self->aboard = TRUE;
	self->passage = FALSE;
	return TRUE;
}

gboolean
lf_airship_get_owned(LfAirship *self)
{
	g_return_val_if_fail(LF_IS_AIRSHIP(self), FALSE);

	return self->owned;
}

gboolean
lf_airship_get_aboard(LfAirship *self)
{
	g_return_val_if_fail(LF_IS_AIRSHIP(self), FALSE);

	return self->aboard;
}

gboolean
lf_airship_get_in_transit(LfAirship *self)
{
	g_return_val_if_fail(LF_IS_AIRSHIP(self), FALSE);

	return self->in_transit;
}

gdouble
lf_airship_get_progress(LfAirship *self)
{
	g_return_val_if_fail(LF_IS_AIRSHIP(self), 0.0);

	if (!self->in_transit || self->distance <= 0.0)
		return 0.0;
	if (self->traveled >= self->distance)
		return 1.0;
	return self->traveled / self->distance;
}

const gchar *
lf_airship_get_city(LfAirship *self)
{
	g_return_val_if_fail(LF_IS_AIRSHIP(self), NULL);

	return self->city;
}

void
lf_airship_get_map(
	LfAirship *self,
	gint      *map_x,
	gint      *map_y
){
	g_return_if_fail(LF_IS_AIRSHIP(self));

	if (map_x != NULL)
		*map_x = self->map_x;
	if (map_y != NULL)
		*map_y = self->map_y;
}

gboolean
lf_airship_deck_contains(
	LfAirship *self,
	gfloat     x,
	gfloat     y,
	gfloat     z
){
	g_return_val_if_fail(LF_IS_AIRSHIP(self), FALSE);

	if (!self->in_transit)
		return FALSE;
	if (x < (gfloat)-LF_AIRSHIP_DECK_HALF_X || x > (gfloat)LF_AIRSHIP_DECK_HALF_X)
		return FALSE;
	if (z < (gfloat)-LF_AIRSHIP_DECK_HALF_Z || z > (gfloat)LF_AIRSHIP_DECK_HALF_Z)
		return FALSE;
	if (y < 0.0f || y > (gfloat)LF_AIRSHIP_DECK_HEIGHT)
		return FALSE;
	return TRUE;
}

LfContainer *
lf_airship_get_hold(LfAirship *self)
{
	g_return_val_if_fail(LF_IS_AIRSHIP(self), NULL);

	return self->hold;
}

LfItem *
lf_airship_make_hold_item(
	LfAirship  *self,
	GError    **error
){
	g_return_val_if_fail(LF_IS_AIRSHIP(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!ensure_table(self, error))
		return NULL;
	return lf_item_new(self->table, LF_ITEM_GROUP_MISC_ITEMS, 0, error);
}

guint
lf_airship_get_traffic_count(LfAirship *self)
{
	g_return_val_if_fail(LF_IS_AIRSHIP(self), 0);

	if (!option_on(self, "travel-air-traffic"))
		return 0;
	return LF_AIRSHIP_TRAFFIC_COUNT;
}

gboolean
lf_airship_traffic_boardable(
	LfAirship *self,
	guint      index
){
	g_return_val_if_fail(LF_IS_AIRSHIP(self), FALSE);

	(void)index;
	return FALSE;
}

gboolean
lf_airship_get_traffic_position(
	LfAirship *self,
	guint      index,
	gint      *map_x,
	gint      *map_y
){
	gdouble along;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_AIRSHIP(self), FALSE);
	g_return_val_if_fail(map_x != NULL && map_y != NULL, FALSE);

	if (!option_on(self, "travel-air-traffic") || index >= LF_AIRSHIP_TRAFFIC_COUNT)
		return FALSE;
	along = self->traffic_phase;
	/* three crossings of the bay; none is the player's ship */
	if (index == 0) {
		x = 200 + (gint)(80.0 * along);
		y = 220;
	} else if (index == 1) {
		x = 400;
		y = 180 + (gint)(60.0 * along);
	} else {
		x = 300 + (gint)(40.0 * along);
		y = 250;
	}
	*map_x = x;
	*map_y = y;
	return TRUE;
}

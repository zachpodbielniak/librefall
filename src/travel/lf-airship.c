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

/* Exterior deck placement: probed from this height, this far above the ground. */
#define DECK_PROBE_TOP   (4096.0f)
#define DECK_CLEARANCE   (0.05f)

enum {
	TRADE_BUY = 0,
	TRADE_CHARTER,
	TRADE_BOARD,
	TRADE_COUNT
};

struct _LfAirship {
	GObject parent_instance;

	LfSession   *session;     /* weak */
	LfHookBus   *hooks;       /* owned, nullable */
	gchar       *owner;       /* the hook owner tag */

	gboolean     owned;
	gboolean     aboard;
	gboolean     passage;     /* a charter; not saved */
	gboolean     in_transit;
	gchar       *city;        /* owned, nullable: where the ship was bought */
	gchar       *here;        /* owned, nullable: location-enter city */
	gint         map_x;
	gint         map_y;

	gint         from_x;
	gint         from_y;
	gint         to_x;
	gint         to_y;
	gdouble      distance;
	gdouble      traveled;

	guint        deck_chunk;  /* 0 when the slab is not in the world */
	gfloat       deck_base;   /* engine Y of the slab, 0 off the exterior */
	gdouble      traffic_phase;
	gint         traffic_drawn_x[LF_AIRSHIP_TRAFFIC_COUNT];
	gint         traffic_drawn_y[LF_AIRSHIP_TRAFFIC_COUNT];
	guint        traffic_drawn; /* 0 until pre-update stores crossings */

	LfContainer         *hold;              /* owned */
	LfItemTemplateTable *table;             /* owned, nullable, lazy */
	LfItemTemplateTable *trade[TRADE_COUNT]; /* owned, nullable, lazy */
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

static const gchar *const TRADE_NAMES[TRADE_COUNT] = {
	LF_AIRSHIP_TRADE_BUY,
	LF_AIRSHIP_TRADE_CHARTER,
	LF_AIRSHIP_TRADE_BOARD
};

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

/*
 * live_city:
 * The location the world says the player is in. Hermetic sessions often
 * have none, which is why location-enter is remembered separately.
 */
static const gchar *
live_city(LfSession *session)
{
	LfWorld *world;
	LfLocation *location;
	LfOverworld *overworld;

	if (session == NULL)
		return NULL;
	world = lf_session_get_world(session);
	if (world == NULL)
		return NULL;
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR) {
		overworld = lf_world_get_overworld(world);
		location = overworld != NULL ? lf_overworld_get_current_location(overworld) : NULL;
	} else {
		location = lf_world_get_location(world);
	}
	if (location == NULL)
		return NULL;
	return lf_location_get_name(location);
}

/* the remembered city, else the live one */
static const gchar *
place_name(LfAirship *self)
{
	if (self->here != NULL && self->here[0] != '\0')
		return self->here;
	return live_city(self->session);
}

static void
remember_place(
	LfAirship   *self,
	const gchar *name
){
	g_free(self->here);
	self->here = g_strdup(name);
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
	self->deck_base = 0.0f;
}

/*
 * The exterior's terrain is a height field: everything below it is
 * solid, so a slab at y = 0 under a hill would push the player back up
 * onto the ground and the leg would be a timer again. Outside, the slab
 * floats just above the highest ground (terrain or a roof) under its
 * centre and corners. Dungeons and interiors keep it at y = 0: probing
 * from above there would find a ceiling.
 */
static gfloat
deck_base_over_ground(
	LfWorld          *world,
	LfCollisionWorld *collision
){
	static const gfloat corners[5][2] = {
		{ 0.0f, 0.0f }, { -1.0f, -1.0f }, { 1.0f, -1.0f }, { 1.0f, 1.0f }, { -1.0f, 1.0f }
	};
	gfloat base;
	gboolean found;
	guint i;

	if (lf_world_get_space(world) != LF_SPACE_EXTERIOR)
		return 0.0f;
	base = 0.0f;
	found = FALSE;
	for (i = 0; i < G_N_ELEMENTS(corners); i++) {
		gfloat from[3];
		gfloat ground;

		from[0] = corners[i][0] * (gfloat)LF_AIRSHIP_DECK_HALF_X;
		from[1] = DECK_PROBE_TOP;
		from[2] = corners[i][1] * (gfloat)LF_AIRSHIP_DECK_HALF_Z;
		if (!lf_collision_world_probe_ground(collision, from, DECK_PROBE_TOP * 2.0f, &ground))
			continue;
		if (!found || ground > base)
			base = ground;
		found = TRUE;
	}
	return found ? base + DECK_CLEARANCE : 0.0f;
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
	self->deck_base = deck_base_over_ground(world, collision);
	/* two triangles at the base, covering the deck rectangle */
	a[0] = (gfloat)-LF_AIRSHIP_DECK_HALF_X;
	a[1] = self->deck_base;
	a[2] = (gfloat)-LF_AIRSHIP_DECK_HALF_Z;
	b[0] = (gfloat)LF_AIRSHIP_DECK_HALF_X;
	b[1] = self->deck_base;
	b[2] = (gfloat)-LF_AIRSHIP_DECK_HALF_Z;
	c[0] = (gfloat)LF_AIRSHIP_DECK_HALF_X;
	c[1] = self->deck_base;
	c[2] = (gfloat)LF_AIRSHIP_DECK_HALF_Z;
	d[0] = (gfloat)-LF_AIRSHIP_DECK_HALF_X;
	d[1] = self->deck_base;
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

/*
 * The slab is at the collision origin. A play position out in a city is
 * outside that box, so the leg would be a timer unless the player is
 * moved onto it. Feet sit inside the volume, just above the triangles,
 * and the motor stands on the mesh. A failed mount leaves them where
 * they were: there is no deck to stand on. Arrival's map teleport, not
 * this, is what puts them down at the destination.
 */
static void
stand_on_deck(LfAirship *self)
{
	gfloat feet[3];

	if (self->session == NULL || self->deck_chunk == 0)
		return;
	if (lf_session_get_player_motor(self->session) == NULL)
		return;
	feet[0] = 0.0f;
	feet[1] = self->deck_base + (gfloat)LF_AIRSHIP_DECK_HEIGHT * 0.5f;
	feet[2] = 0.0f;
	lf_session_teleport_player(self->session, feet);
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

/* what pre-update last placed; empty while the option is off */
static void
store_traffic(LfAirship *self)
{
	guint i;

	self->traffic_drawn = 0;
	if (!option_on(self, "travel-air-traffic"))
		return;
	for (i = 0; i < LF_AIRSHIP_TRAFFIC_COUNT; i++) {
		gint x;
		gint y;

		if (!lf_airship_get_traffic_position(self, i, &x, &y))
			break;
		self->traffic_drawn_x[i] = x;
		self->traffic_drawn_y[i] = y;
		self->traffic_drawn++;
	}
}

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
	stand_on_deck(self);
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
	/* the map paints these stored pixels, not the formula on its own */
	store_traffic(self);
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
	LfAirship *self;

	self = LF_AIRSHIP(user_data);
	clear_ownership(self);
	/* new-game carries the start's name and runs after location-enter */
	remember_place(self, lf_hook_event_get_string(event, "location-name"));
	return FALSE;
}

static gboolean
on_location_enter(
	LfHookEvent *event,
	gpointer     user_data
){
	remember_place(LF_AIRSHIP(user_data), lf_hook_event_get_string(event, "location-name"));
	return FALSE;
}

static gboolean
on_location_exit(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	remember_place(LF_AIRSHIP(user_data), NULL);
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
	{
		guint i;

		for (i = 0; i < TRADE_COUNT; i++)
			g_clear_object(&self->trade[i]);
	}
	G_OBJECT_CLASS(lf_airship_parent_class)->dispose(object);
}

static void
lf_airship_finalize(GObject *object)
{
	LfAirship *self;

	self = LF_AIRSHIP(object);
	g_free(self->owner);
	g_free(self->city);
	g_free(self->here);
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
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOCATION_ENTER, self->owner,
		                         on_location_enter, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOCATION_EXIT, self->owner,
		                         on_location_exit, self, NULL, 0);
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
	if (y < self->deck_base || y > self->deck_base + (gfloat)LF_AIRSHIP_DECK_HEIGHT)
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

gboolean
lf_airship_shipwright_here(LfAirship *self)
{
	g_return_val_if_fail(LF_IS_AIRSHIP(self), FALSE);

	if (!option_on(self, "travel-airships"))
		return FALSE;
	return major_city(place_name(self)) != NULL;
}

static gint
trade_kind(LfItem *item)
{
	g_autofree gchar *name = NULL;
	guint i;

	name = lf_item_get_name(item);
	for (i = 0; i < TRADE_COUNT; i++)
		if (g_strcmp0(name, TRADE_NAMES[i]) == 0)
			return (gint)i;
	return -1;
}

static gboolean
token_wanted(
	LfAirship *self,
	guint      which
){
	if (which == TRADE_BUY)
		return !self->owned;
	if (which == TRADE_CHARTER)
		return !self->owned && !self->aboard;
	return self->owned && !self->aboard;
}

static void
drop_trade_tokens(LfItemCollection *stock)
{
	guint i;

	i = lf_item_collection_get_count(stock);
	while (i > 0) {
		LfItem *item;
		gint kind;

		i--;
		item = lf_item_collection_get_item(stock, i);
		kind = trade_kind(item);
		if (kind >= 0)
			lf_item_collection_remove(stock, item);
	}
}

static LfItem *
make_trade_item(
	LfAirship  *self,
	guint       which,
	GError    **error
){
	if (self->trade[which] == NULL) {
		self->trade[which] = misc_table(TRADE_NAMES[which], 0, 0.0, error);
		if (self->trade[which] == NULL)
			return NULL;
	}
	return lf_item_new(self->trade[which], LF_ITEM_GROUP_MISC_ITEMS, 0, error);
}

void
lf_airship_add_to_stock(
	LfSession        *session,
	LfItemCollection *stock,
	gint              building_type
){
	LfAirship *self;
	guint i;

	g_return_if_fail(stock == NULL || LF_IS_ITEM_COLLECTION(stock));

	if (session == NULL || stock == NULL || building_type != (gint)LF_BUILDING_TYPE_SHIP)
		return;
	self = lf_airship_get_for_session(session);
	if (self == NULL || !option_on(self, "travel-airships"))
		return;
	/* replace the service row so a purchase the same day offers the next one */
	drop_trade_tokens(stock);
	for (i = 0; i < TRADE_COUNT; i++) {
		g_autoptr(LfItem) item = NULL;
		g_autoptr(GError) error = NULL;

		if (!token_wanted(self, i))
			continue;
		item = make_trade_item(self, i, &error);
		if (item == NULL) {
			g_debug("airship: %s was not stocked (%s)", TRADE_NAMES[i],
			        error != NULL ? error->message : "no item");
			continue;
		}
		lf_item_collection_add(stock, item);
	}
}

gint
lf_airship_fulfill_purchase(
	LfSession         *session,
	LfItemCollection  *stock,
	GPtrArray         *items,
	GError           **error
){
	LfAirship *self;
	LfItem *token;
	gint which;
	guint i;
	gboolean ok;

	g_return_val_if_fail(LF_IS_SESSION(session), -1);
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(stock), -1);
	g_return_val_if_fail(items != NULL, -1);
	g_return_val_if_fail(error == NULL || *error == NULL, -1);

	self = lf_airship_get_for_session(session);
	if (self == NULL || items->len == 0)
		return -1;
	which = -1;
	token = NULL;
	for (i = 0; i < items->len; i++) {
		gint kind;

		kind = trade_kind(LF_ITEM(g_ptr_array_index(items, i)));
		if (kind < 0)
			continue;
		if (which >= 0 || items->len != 1) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Buy that on its own.");
			return 0;
		}
		which = kind;
		token = LF_ITEM(g_ptr_array_index(items, i));
	}
	if (which < 0)
		return -1;
	ok = FALSE;
	if (which == TRADE_BUY)
		ok = lf_airship_buy(self, place_name(self), error);
	else if (which == TRADE_CHARTER)
		ok = lf_airship_charter(self, place_name(self), error);
	else {
		ok = lf_airship_board(self);
		if (!ok && (error == NULL || *error == NULL))
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			                    "airship: you cannot board");
	}
	if (!ok)
		return 0;
	lf_item_collection_remove(stock, token);
	lf_airship_add_to_stock(session, stock, (gint)LF_BUILDING_TYPE_SHIP);
	return 1;
}

gboolean
lf_airship_get_drawn_traffic(
	LfAirship *self,
	guint      index,
	gint      *map_x,
	gint      *map_y
){
	g_return_val_if_fail(LF_IS_AIRSHIP(self), FALSE);

	if (index >= self->traffic_drawn)
		return FALSE;
	if (map_x != NULL)
		*map_x = self->traffic_drawn_x[index];
	if (map_y != NULL)
		*map_y = self->traffic_drawn_y[index];
	return TRUE;
}

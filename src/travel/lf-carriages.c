/*
 * lf-carriages.c - gate carriages: a driver at every walled city's gate sells fares
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Re-derived from Immersive Travel's behaviour (nothing of it is
 * ported; see lf-carriages.h): the records, their places, the fare and
 * the destinations are our own.  See docs/travel/carriages.org.
 */

#include "librefall.h"
#include "formats/lf-block-private.h"

#include <math.h>
#include <string.h>

#define CARRIAGES_DATA_KEY "lf-carriages"

/* the person flat of the driver and the horse of the team */
#define DRIVER_ARCHIVE (182)
#define DRIVER_RECORD  (2)
#define HORSE_ARCHIVE  (201)
#define HORSE_RECORD   (0)

/* outside the gate: this far out of the block, this far to the side
 * of the gate's middle, Daggerfall units (40 a metre) */
#define OUT_OF_GATE    (320)
#define BESIDE_GATE    (360)
#define TEAM_BESIDE    (640)

/* the priority the patched gates are served at: over the loose files */
#define CARRIAGE_PRIORITY (LF_WORLD_DATA_PRIORITY_LOOSE + 1)

static const gchar *const GATE_BLOCKS[] = {
	"WALLAA08.RMB", "WALLAA09.RMB", "WALLAA10.RMB", "WALLAA11.RMB", NULL
};

/* which side of the city a gate block stands on */
typedef enum {
	SIDE_UNKNOWN,
	SIDE_SOUTH,
	SIDE_NORTH,
	SIDE_WEST,
	SIDE_EAST
} Side;

struct _LfCarriages {
	GObject      parent_instance;

	LfSession   *session;   /* weak */
	LfHookBus   *hooks;
	gchar       *owner;
	LfWorldData *world_data;
	guint        installed;
};

enum {
	SIGNAL_FARE_REQUESTED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_BOXED_TYPE(LfCarriageFare, lf_carriage_fare, lf_carriage_fare_copy, lf_carriage_fare_free)

G_DEFINE_FINAL_TYPE(LfCarriages, lf_carriages, G_TYPE_OBJECT)

LfCarriageFare *
lf_carriage_fare_copy(const LfCarriageFare *fare)
{
	LfCarriageFare *copy;

	g_return_val_if_fail(fare != NULL, NULL);

	copy = g_new(LfCarriageFare, 1);
	*copy = *fare;
	copy->name = g_strdup(fare->name);
	return copy;
}

void
lf_carriage_fare_free(LfCarriageFare *fare)
{
	if (fare == NULL)
		return;
	g_free(fare->name);
	g_free(fare);
}

static void
lf_carriages_dispose(GObject *object)
{
	LfCarriages *self;

	self = LF_CARRIAGES(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->world_data);
	G_OBJECT_CLASS(lf_carriages_parent_class)->dispose(object);
}

static void
lf_carriages_finalize(GObject *object)
{
	g_free(LF_CARRIAGES(object)->owner);
	G_OBJECT_CLASS(lf_carriages_parent_class)->finalize(object);
}

static void
lf_carriages_class_init(LfCarriagesClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_carriages_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_carriages_finalize;

	signals[SIGNAL_FARE_REQUESTED] = g_signal_new("fare-requested", G_TYPE_FROM_CLASS(klass),
	                                              G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                              G_TYPE_NONE, 0);
}

static void
lf_carriages_init(LfCarriages *self)
{
	(void)self;
}

gboolean
lf_carriages_is_gate_block(const gchar *name)
{
	guint i;

	if (name == NULL)
		return FALSE;
	for (i = 0; GATE_BLOCKS[i] != NULL; i++) {
		if (g_ascii_strcasecmp(name, GATE_BLOCKS[i]) == 0)
			return TRUE;
	}
	return FALSE;
}

/* =========================================================================
 * The gates
 * ========================================================================= */

/*
 * gate_sides:
 * The side each gate block stands on, read off the first city that
 * uses it on its edge (a gate block always faces out of the walls).
 */
static void
gate_sides(
	LfMapsFile *maps,
	Side       *sides
){
	guint found;
	guint r;

	found = 0;
	for (r = 0; r < lf_maps_file_get_region_count(maps) && found < 4; r++) {
		g_autoptr(LfRegion) region = NULL;
		const LfLocationSummary *list;
		guint n;
		guint i;

		region = lf_maps_file_get_region(maps, r, NULL);
		if (region == NULL)
			continue;
		list = lf_region_get_locations(region, &n);
		for (i = 0; i < n && found < 4; i++) {
			g_autoptr(LfLocation) location = NULL;
			guint w;
			guint h;
			guint bx;
			guint by;

			if (list[i].location_type != LF_LOCATION_TYPE_TOWN_CITY)
				continue;
			location = lf_maps_file_get_location(maps, r, i, NULL);
			if (location == NULL)
				continue;
			w = lf_location_get_width(location);
			h = lf_location_get_height(location);
			for (by = 0; by < h; by++) {
				for (bx = 0; bx < w; bx++) {
					const gchar *name;
					guint g;
					Side side;

					name = lf_location_get_block_name(location, bx, by);
					if (name == NULL)
						continue;
					for (g = 0; GATE_BLOCKS[g] != NULL; g++) {
						if (g_ascii_strcasecmp(name, GATE_BLOCKS[g]) == 0)
							break;
					}
					if (GATE_BLOCKS[g] == NULL || sides[g] != SIDE_UNKNOWN)
						continue;
					/* block rows grow north: row 0 is the south edge */
					side = by == 0 ? SIDE_SOUTH : by == h - 1 ? SIDE_NORTH
					     : bx == 0 ? SIDE_WEST : bx == w - 1 ? SIDE_EAST : SIDE_UNKNOWN;
					if (side == SIDE_UNKNOWN)
						continue;
					sides[g] = side;
					found++;
				}
			}
		}
	}
}

/* a misc flat at (east, north) of the block, in Daggerfall units */
static LfRmbFlatRecord
make_flat(
	gint    archive,
	gint    record,
	gint16  faction,
	gint    east,
	gint    north
){
	LfRmbFlatRecord f;

	memset(&f, 0, sizeof(f));
	f.position = -1;
	f.x_pos = east;
	f.y_pos = 0;
	/* the record's Z counts from the block's north edge (z + 4096) */
	f.z_pos = north - (gint)LF_BLOCKS_RMB_DIMENSION;
	f.texture_archive = archive;
	f.texture_record = record;
	f.texture_bitfield = (guint16)((archive << 7) | record);
	f.faction_id = faction;
	f.flags = 0;
	return f;
}

/* the driver and the horse outside the gate of a block on @side */
static void
lay_carriage(
	LfRmbBlock *block,
	Side        side
){
	LfRmbFlatRecord driver;
	LfRmbFlatRecord horse;
	gint dim;
	gint mid;

	dim = (gint)LF_BLOCKS_RMB_DIMENSION;
	mid = dim / 2;
	switch (side) {
	case SIDE_SOUTH:
		driver = make_flat(DRIVER_ARCHIVE, DRIVER_RECORD, LF_CARRIAGE_DRIVER_FACTION, mid + BESIDE_GATE, -OUT_OF_GATE);
		horse = make_flat(HORSE_ARCHIVE, HORSE_RECORD, 0, mid + TEAM_BESIDE, -OUT_OF_GATE);
		break;
	case SIDE_NORTH:
		driver = make_flat(DRIVER_ARCHIVE, DRIVER_RECORD, LF_CARRIAGE_DRIVER_FACTION, mid + BESIDE_GATE, dim + OUT_OF_GATE);
		horse = make_flat(HORSE_ARCHIVE, HORSE_RECORD, 0, mid + TEAM_BESIDE, dim + OUT_OF_GATE);
		break;
	case SIDE_WEST:
		driver = make_flat(DRIVER_ARCHIVE, DRIVER_RECORD, LF_CARRIAGE_DRIVER_FACTION, -OUT_OF_GATE, mid + BESIDE_GATE);
		horse = make_flat(HORSE_ARCHIVE, HORSE_RECORD, 0, -OUT_OF_GATE, mid + TEAM_BESIDE);
		break;
	case SIDE_EAST:
	case SIDE_UNKNOWN:
	default:
		driver = make_flat(DRIVER_ARCHIVE, DRIVER_RECORD, LF_CARRIAGE_DRIVER_FACTION, dim + OUT_OF_GATE, mid + BESIDE_GATE);
		horse = make_flat(HORSE_ARCHIVE, HORSE_RECORD, 0, dim + OUT_OF_GATE, mid + TEAM_BESIDE);
		break;
	}
	g_array_append_val(block->misc_flats, driver);
	g_array_append_val(block->misc_flats, horse);
	/* the header's count stays the classic one, as the editors leave it:
	 * readers lay out by the arrays */
}

static LfWorldData *
world_data_of(LfCarriages *self)
{
	LfWorld *world;
	LfBlocksFile *blocks;

	if (self->world_data != NULL)
		return self->world_data;
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	blocks = world != NULL ? lf_world_get_blocks(world) : NULL;
	if (blocks == NULL)
		return NULL;
	/* the session's layer; with mods.world-data off the blocks get one of
	 * their own so the carriages still stand */
	if (lf_blocks_file_get_world_data(blocks) == NULL)
		lf_blocks_file_set_world_data(blocks, lf_world_data_get_for_vfs(lf_session_get_vfs(self->session)));
	self->world_data = (LfWorldData *)g_object_ref(lf_blocks_file_get_world_data(blocks));
	return self->world_data;
}

gint
lf_carriages_install(
	LfCarriages  *self,
	GError      **error
){
	LfWorld *world;
	LfWorldData *wd;
	LfBlocksFile *blocks;
	Side sides[4] = { SIDE_UNKNOWN, SIDE_UNKNOWN, SIDE_UNKNOWN, SIDE_UNKNOWN };
	guint g;
	gint patched;

	g_return_val_if_fail(LF_IS_CARRIAGES(self), -1);

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	wd = world_data_of(self);
	if (world == NULL || wd == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "carriages: no world");
		return -1;
	}
	blocks = lf_world_get_blocks(world);
	/* the blocks as served without our records */
	lf_world_data_remove_owner(wd, LF_CARRIAGE_OWNER);
	self->installed = 0;
	gate_sides(lf_world_get_maps(world), sides);
	patched = 0;
	for (g = 0; GATE_BLOCKS[g] != NULL; g++) {
		g_autoptr(LfRmbBlock) served = NULL;
		g_autoptr(LfRmbBlock) patch = NULL;
		guint index;

		if (!lf_blocks_file_find_block(blocks, GATE_BLOCKS[g], &index))
			continue;
		served = lf_blocks_file_get_rmb(blocks, index, NULL);
		if (served == NULL)
			continue;
		patch = lf_rmb_block_copy(served, NULL);
		lay_carriage(patch, sides[g]);
		lf_world_data_add_rmb_block(wd, patch, LF_CARRIAGE_OWNER, CARRIAGE_PRIORITY);
		patched++;
	}
	if (patched == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "carriages: no gate block in BLOCKS.BSA");
		return -1;
	}
	self->installed = (guint)patched;
	return patched;
}

void
lf_carriages_uninstall(LfCarriages *self)
{
	g_return_if_fail(LF_IS_CARRIAGES(self));

	if (self->world_data != NULL)
		lf_world_data_remove_owner(self->world_data, LF_CARRIAGE_OWNER);
	self->installed = 0;
}

guint
lf_carriages_get_installed(LfCarriages *self)
{
	g_return_val_if_fail(LF_IS_CARRIAGES(self), 0);
	return self->installed;
}

/* =========================================================================
 * Fares
 * ========================================================================= */

static gint
fare_compare(
	gconstpointer a,
	gconstpointer b
){
	const LfCarriageFare *fa;
	const LfCarriageFare *fb;

	fa = *(const LfCarriageFare *const *)a;
	fb = *(const LfCarriageFare *const *)b;
	if (fa->minutes != fb->minutes)
		return fa->minutes < fb->minutes ? -1 : 1;
	return g_strcmp0(fa->name, fb->name);
}

GPtrArray *
lf_carriages_list_fares(
	LfCarriages  *self,
	GError      **error
){
	g_autoptr(GPtrArray) all = NULL;
	LfMapsFile *maps;
	LfTravel *travel;
	LfTravelOptions options;
	GPtrArray *out;
	gint px;
	gint py;
	guint r;
	guint i;

	g_return_val_if_fail(LF_IS_CARRIAGES(self), NULL);

	travel = self->session != NULL ? lf_session_get_travel(self->session) : NULL;
	if (travel == NULL || !lf_travel_get_player_pixel(self->session, &px, &py) ||
	    lf_world_get_space(lf_session_get_world(self->session)) != LF_SPACE_EXTERIOR) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The driver only works outside the gate.");
		return NULL;
	}
	maps = lf_world_get_maps(lf_session_get_world(self->session));
	/* a cautious trip over land, staying at inns */
	lf_travel_options_init(&options);
	options.speed_cautious = TRUE;
	options.sleep_inn = TRUE;
	options.travel_ship = FALSE;
	all = g_ptr_array_new_with_free_func((GDestroyNotify)lf_carriage_fare_free);
	for (r = 0; r < lf_maps_file_get_region_count(maps); r++) {
		g_autoptr(LfRegion) region = NULL;
		const LfLocationSummary *list;
		guint n;

		region = lf_maps_file_get_region(maps, r, NULL);
		if (region == NULL)
			continue;
		list = lf_region_get_locations(region, &n);
		for (i = 0; i < n; i++) {
			LfTravelPlan plan;
			LfCarriageFare *fare;

			if (list[i].location_type != LF_LOCATION_TYPE_TOWN_CITY ||
			    (list[i].map_pixel_x == px && list[i].map_pixel_y == py))
				continue;
			if (!lf_travel_plan(travel, self->session, list[i].map_pixel_x, list[i].map_pixel_y,
			                    &options, &plan, NULL))
				continue;
			fare = g_new0(LfCarriageFare, 1);
			fare->name = g_strdup(list[i].name);
			fare->map_x = list[i].map_pixel_x;
			fare->map_y = list[i].map_pixel_y;
			fare->days = plan.days;
			fare->minutes = plan.minutes;
			fare->gold = plan.total_cost + LF_CARRIAGE_DAILY_FEE * (plan.days + 1);
			g_ptr_array_add(all, fare);
		}
	}
	g_ptr_array_sort(all, fare_compare);
	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_carriage_fare_free);
	for (i = 0; i < all->len && i < LF_CARRIAGE_MAX_FARES; i++)
		g_ptr_array_add(out, lf_carriage_fare_copy((const LfCarriageFare *)g_ptr_array_index(all, i)));
	return out;
}

gboolean
lf_carriages_ride(
	LfCarriages           *self,
	const LfCarriageFare  *fare,
	gboolean               realtime,
	GError               **error
){
	LfEntity *player;
	LfTravel *travel;
	gint gold;

	g_return_val_if_fail(LF_IS_CARRIAGES(self), FALSE);
	g_return_val_if_fail(fare != NULL, FALSE);

	player = self->session != NULL && lf_session_get_player(self->session) != NULL
	         ? LF_ENTITY(lf_session_get_player(self->session)) : NULL;
	travel = self->session != NULL ? lf_session_get_travel(self->session) : NULL;
	if (player == NULL || travel == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "carriages: no traveller");
		return FALSE;
	}
	gold = lf_entity_get_gold(player);
	if (gold < fare->gold) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You do not have enough gold for the fare.");
		return FALSE;
	}
	if (!lf_travel_check_can_travel(self->session, error))
		return FALSE;

	if (realtime) {
		LfJourney *journey;

		journey = lf_journey_get_for_session(self->session);
		if (journey == NULL || !lf_journey_travel_to(journey, fare->map_x, fare->map_y,
		                                            LF_JOURNEY_MODE_CARRIAGE, error))
			return FALSE;
		lf_entity_set_gold(player, gold - fare->gold);
	} else {
		LfTravelOptions options;
		LfTravelPlan plan;
		gint fee;

		lf_travel_options_init(&options);
		options.speed_cautious = TRUE;
		options.sleep_inn = TRUE;
		options.travel_ship = FALSE;
		if (!lf_travel_plan(travel, self->session, fare->map_x, fare->map_y, &options, &plan, error))
			return FALSE;
		/* the trip pays its own inns; the driver takes the rest first */
		fee = MAX(0, fare->gold - plan.total_cost);
		lf_entity_set_gold(player, gold - fee);
		if (!lf_travel_execute(travel, self->session, &plan, NULL, error)) {
			lf_entity_set_gold(player, gold);
			return FALSE;
		}
	}
	{
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("You pay the driver %d gold for %s.", fare->gold, fare->name);
		lf_session_post_message(self->session, text);
	}
	return TRUE;
}

void
lf_carriages_request_fare(LfCarriages *self)
{
	g_return_if_fail(LF_IS_CARRIAGES(self));
	g_signal_emit(self, signals[SIGNAL_FARE_REQUESTED], 0);
}

/* =========================================================================
 * Attached to a session
 * ========================================================================= */

/* a driver's click: the fare menu instead of the person's default */
static gboolean
on_npc_clicked(
	LfHookEvent *event,
	gpointer     user_data
){
	LfCarriages *self;
	const gchar *mode;

	self = LF_CARRIAGES(user_data);
	if (lf_hook_event_get_int(event, "faction", 0) != LF_CARRIAGE_DRIVER_FACTION)
		return FALSE;
	mode = lf_hook_event_get_string(event, "mode");
	if (mode != NULL && strcmp(mode, "steal") == 0)
		return FALSE;
	lf_carriages_request_fare(self);
	return TRUE;
}

static void
apply_option(LfCarriages *self)
{
	g_autoptr(GError) error = NULL;
	gboolean on;

	g_object_get(lf_session_get_config(self->session), "travel-carriages", &on, NULL);
	if (!on) {
		lf_carriages_uninstall(self);
		return;
	}
	if (lf_carriages_install(self, &error) < 0)
		g_message("carriages: %s", error->message);
}

static void
on_option_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	(void)config;
	(void)pspec;
	apply_option(LF_CARRIAGES(user_data));
}

LfCarriages *
lf_carriages_attach(LfSession *session)
{
	LfCarriages *self;
	gboolean on;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_carriages_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfCarriages *)g_object_new(LF_TYPE_CARRIAGES, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), CARRIAGES_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("carriages:%p", (gpointer)self);
		(void)lf_hook_bus_connect_full(self->hooks, LF_HOOK_NPC_CLICKED, self->owner, on_npc_clicked,
		                               self, NULL, LF_HOOK_PRIORITY_EARLY);
	}
	g_signal_connect_object(lf_session_get_config(session), "notify::travel-carriages",
	                        G_CALLBACK(on_option_changed), self, (GConnectFlags)0);
	g_object_get(lf_session_get_config(session), "travel-carriages", &on, NULL);
	if (on)
		apply_option(self);
	return self;
}

LfCarriages *
lf_carriages_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfCarriages *)g_object_get_data(G_OBJECT(session), CARRIAGES_DATA_KEY);
}

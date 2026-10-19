/*
 * lf-captain-world.c - Captain's Sea in the world: sailing cabins, ocean
 * holes down to drowned dungeons, wrecks to search, and the Eltheric
 * Ocean past the map's edge
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/ocean.org, docs/sea/captain.org "Cabins").
 * Re-derived from the described behaviour of the sailing cabins and
 * ocean holes mods (none of their code):
 *
 *  - a cabin is a custom interior (lf_world_enter_custom_interior(),
 *    key "cabin:SHIP") laid out from Daggerfall's own ship's hold, the
 *    block the caravan uses (lf_steeds_build_caravan_block()); its door
 *    leads back to the helm, where the player takes her again;
 *  - an ocean hole leads into the nearest dungeon of the map, whose
 *    water is raised to the top of the dungeon with one more region of
 *    the player's LfWater (the dungeons' own water mechanism);
 *  - past the map's edge the sea's open-water function
 *    (lf_sea_set_open_water_func()) answers with the Eltheric Ocean's
 *    depth, so ships float, run aground on islands and wade ashore by
 *    the sea's own rules; the islands get collision chunks of their own
 *    in the exterior's collision world so the player walks on them.
 */

#include "captain/lf-captain-private.h"
#include "economy/lf-economy-private.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define UNITS           (LF_CAPTAIN_UNITS)
/* islands get ground within this many metres of the player */
#define ISLAND_REACH    (900.0)
/* the gaps unit: the ocean floor's square (metres), its cells, and how far
 * the player goes before it is laid again */
#define OCEAN_FLOOR_SPAN  (480.0)
#define OCEAN_FLOOR_GRID  (24)
#define OCEAN_FLOOR_STEP  (120.0)
/* an island's collision grid: cells a side, and its extent past the waterline */
#define ISLAND_GRID     (20)
#define ISLAND_SPAN     (1.35)
/* a ship counts as still below this speed (m/s) */
#define STILL_SPEED     (0.5)
/* a diver is near the seabed within this many metres of it */
#define SEABED_NEAR     (4.0)

/* ================================================================== */
/* Sailing cabins                                                     */
/* ================================================================== */

gboolean
lf_captain_has_cabin(
	LfCaptain *self,
	guint      ship_id
){
	LfShip *ship;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);

	ship = self->sea != NULL ? lf_sea_find_ship(self->sea, ship_id) : NULL;
	return ship != NULL && ship->klass >= LF_SHIP_CLASS_COG;
}

guint
lf_captain_get_cabin_ship(LfCaptain *self)
{
	g_autofree gchar *key = NULL;
	LfWorld *world;
	const gchar *custom;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), 0u);

	if (self->cabin_ship == 0 || self->session == NULL)
		return 0u;
	world = lf_session_get_world(self->session);
	custom = world != NULL ? lf_world_get_custom_interior(world) : NULL;
	key = g_strdup_printf("%s:%u", LF_CAPTAIN_CABIN, self->cabin_ship);
	return custom != NULL && strcmp(custom, key) == 0 ? self->cabin_ship : 0u;
}

/* LfWorldCustomInteriorFunc for "cabin:SHIP": the ship's hold block */
static LfRmbBlock *
build_cabin(
	LfWorld      *world,
	const gchar  *key,
	guint        *out_record,
	gchar       **out_name,
	GError      **error,
	gpointer      user_data
){
	LfBlocksFile *blocks;

	(void)key;
	(void)user_data;
	blocks = lf_world_get_blocks(world);
	if (blocks == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no blocks archive for the cabin");
		return NULL;
	}
	*out_record = 0;
	if (out_name != NULL)
		*out_name = g_strdup("Cabin");
	return lf_steeds_build_caravan_block(blocks, error);
}

void
lf_captain_register_cabins(LfCaptain *self)
{
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world != NULL)
		lf_world_set_custom_interior_func(world, LF_CAPTAIN_CABIN, build_cabin, NULL, NULL);
}

gboolean
lf_captain_enter_cabin(
	LfCaptain  *self,
	GError    **error
){
	g_autofree gchar *key = NULL;
	gboolean on_deck;
	LfShip *ship;
	guint id;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_captain_is_enabled(self, "sea-cabins")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Sailing cabins are off (sea.cabins in the options).");
		return FALSE;
	}
	id = lf_sea_get_helm_ship(self->sea);
	on_deck = FALSE;
	if (id == 0 && self->deck_ship != 0) {
		/* U15.3: from her deck (the cabin's door), not only her helm */
		id = self->deck_ship;
		on_deck = TRUE;
	}
	ship = id != 0 ? lf_sea_find_ship(self->sea, id) : NULL;
	if (ship == NULL || lf_sea_plan(self->sea) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Take the helm of your ship first.");
		return FALSE;
	}
	if (!lf_captain_has_cabin(self, id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The %s has no cabin.", ship->name);
		return FALSE;
	}
	if ((on_deck ? ship->state == LF_SHIP_STATE_SAILING : !lf_sea_get_anchor(self->sea)) &&
	    fabs(ship->speed) > STILL_SPEED) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Drop the anchor before you go below.");
		return FALSE;
	}

	/* --- below: the sea anchors her and leaves the helm (its hook) --- */
	if (on_deck && ship->state != LF_SHIP_STATE_BERTHED) {
		/* from the deck: the mate drops her anchor first */
		ship->state = LF_SHIP_STATE_ANCHORED;
		ship->speed = 0.0;
		ship->sail = 0.0;
	}
	self->deck_ship = 0;
	self->cabin_ship = id;
	self->cabin_anchored = TRUE;
	key = g_strdup_printf("%s:%u", LF_CAPTAIN_CABIN, id);
	if (!lf_world_enter_custom_interior(lf_session_get_world(self->session), key, error)) {
		self->cabin_ship = 0;
		return FALSE;
	}
	lf_captain_say(self, "You go below to your cabin.");
	lf_captain_emit_changed(self);
	return TRUE;
}

gboolean
lf_captain_leave_cabin(
	LfCaptain  *self,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);

	if (lf_captain_get_cabin_ship(self) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are not in a cabin.");
		return FALSE;
	}
	return lf_world_exit_interior(lf_session_get_world(self->session), error);
}

LfContainer *
lf_captain_get_locker(
	LfCaptain *self,
	guint      ship
){
	LfContainer *locker;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);

	if (!lf_captain_has_cabin(self, ship))
		return NULL;
	locker = (LfContainer *)g_hash_table_lookup(self->lockers, GUINT_TO_POINTER(ship));
	if (locker == NULL) {
		/* items the player put down: no owner to steal from */
		locker = lf_container_new(LF_CONTAINER_KIND_DROPPED_LOOT, LF_CAPTAIN_LOCKER_LOAD_ID + ship, nowhere);
		lf_container_set_name(locker, "Sea chest");
		g_hash_table_insert(self->lockers, GUINT_TO_POINTER(ship), locker);
	}
	return locker;
}

gboolean
lf_captain_open_locker(
	LfCaptain  *self,
	GError    **error
){
	guint ship;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);

	ship = lf_captain_get_cabin_ship(self);
	if (ship == 0 || lf_captain_get_locker(self, ship) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no locker here.");
		return FALSE;
	}
	g_signal_emit_by_name(self, "locker-opened", ship);
	return TRUE;
}

/* ================================================================== */
/* Ocean holes and wrecks                                             */
/* ================================================================== */

/* the hole's dungeon: the nearest of the map's */
static void
resolve_hole(
	LfCaptain    *self,
	LfSeaFeature *hole
){
	gint best;
	gint best_d;
	guint i;

	if (hole->kind != LF_SEA_FEATURE_HOLE || hole->location >= 0)
		return;
	lf_captain_load_places(self);
	if (self->dungeons == NULL)
		return;
	best = -1;
	best_d = G_MAXINT;
	for (i = 0; i < self->dungeons->len; i++) {
		const LfCaptainPlace *place;
		gint d;

		place = &g_array_index(self->dungeons, LfCaptainPlace, i);
		d = (place->map_x - hole->map_x) * (place->map_x - hole->map_x) +
		    (place->map_y - hole->map_y) * (place->map_y - hole->map_y);
		if (d < best_d) {
			best_d = d;
			best = (gint)i;
		}
	}
	if (best >= 0) {
		hole->region = g_array_index(self->dungeons, LfCaptainPlace, best).region;
		hole->location = g_array_index(self->dungeons, LfCaptainPlace, best).index;
	}
}

/* the world point's map pixel (rows south) */
static void
pixel_of(
	gdouble  world_x,
	gdouble  world_z,
	gint    *map_x,
	gint    *map_y
){
	*map_x = (gint)floor(world_x / (gdouble)LF_WORLD_MAP_TERRAIN_DIM);
	*map_y = LF_MAP_PIXEL_HEIGHT - 1 - (gint)floor(world_z / (gdouble)LF_WORLD_MAP_TERRAIN_DIM);
}

/* the features of a point's pixel and its neighbours of one kind */
static GPtrArray *
features_near(
	LfCaptain        *self,
	gdouble           world_x,
	gdouble           world_z,
	LfSeaFeatureKind  kind
){
	GPtrArray *out;
	LfSeabed *seabed;
	gint px;
	gint py;
	gint x;
	gint y;

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_feature_unref);
	seabed = self->sea != NULL ? lf_sea_get_seabed(self->sea) : NULL;
	if (seabed == NULL || !isfinite(world_x) || !isfinite(world_z))
		return out;
	pixel_of(world_x, world_z, &px, &py);
	for (y = py - 1; y <= py + 1; y++) {
		for (x = px - 1; x <= px + 1; x++) {
			LfSeaFeature *feature;

			feature = lf_sea_chart_feature_at_pixel(seabed, x, y);
			if (feature == NULL)
				continue;
			if (feature->kind == kind)
				g_ptr_array_add(out, feature);
			else
				lf_sea_feature_unref(feature);
		}
	}
	return out;
}

GPtrArray *
lf_captain_get_holes_near(
	LfCaptain *self,
	gdouble    world_x,
	gdouble    world_z
){
	GPtrArray *holes;
	guint i;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);

	holes = features_near(self, world_x, world_z, LF_SEA_FEATURE_HOLE);
	for (i = 0; i < holes->len; i++)
		resolve_hole(self, (LfSeaFeature *)g_ptr_array_index(holes, i));
	return holes;
}

gboolean
lf_captain_is_flooded(LfCaptain *self)
{
	LfWorld *world;
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);

	if (self->flooded == NULL || self->session == NULL)
		return FALSE;
	world = lf_session_get_world(self->session);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_DUNGEON)
		return FALSE;
	key = lf_world_get_space_key(world);
	return key != NULL && strcmp(key, self->flooded) == 0;
}

/* the drowned dungeon's water: one region over all of it, at its top */
static void
flood(LfCaptain *self)
{
	LfMovement *movement;
	LfWater *water;
	LfScene *scene;
	gfloat min[3];
	gfloat max[3];
	guint i;

	movement = lf_session_get_movement(self->session);
	water = movement != NULL ? lf_movement_get_water(movement) : NULL;
	scene = lf_world_get_scene(lf_session_get_world(self->session));
	if (water == NULL || scene == NULL)
		return;
	for (i = 0; i < lf_water_get_region_count(water); i++) {
		gint level;

		if (lf_water_get_region(water, i, NULL, NULL, &level) && level == LF_CAPTAIN_FLOOD_LEVEL)
			return;
	}
	lf_scene_get_bounds(scene, min, max);
	if (max[0] <= min[0] || max[2] <= min[2])
		return;
	/* half a metre under the highest vault: the topmost rooms keep a breath of air */
	lf_water_add_region(water, min[0] - 10.0f, min[2] - 10.0f, max[0] + 10.0f, max[2] + 10.0f, max[1] - 0.5f,
	                    LF_CAPTAIN_FLOOD_LEVEL);
	self->flood_pending = FALSE;
	self->flood_y = max[1] - 0.5f;
	self->flood_y_valid = TRUE;
}

/* ------------------------------------------------------------------ */
/* The drowned dungeons' water monsters (the gaps unit, G6)           */
/* ------------------------------------------------------------------ */

/* DFU MobileTypes of Daggerfall's water monsters */
#define MOBILE_SLAUGHTERFISH (11)
#define MOBILE_DREUGH        (41)
#define MOBILE_LAMIA         (42)

/*
 * flood_spawn_filter:
 * With sea.water-monsters, every dry enemy marker of a dungeon being
 * dived into (or already drowned) builds a water monster instead: half
 * slaughterfish, three in ten dreugh, two in ten lamia, by the marker's
 * load id (so a load builds the same ones).  Aquatic markers keep their
 * kind, and quest foes (placed at run time) are not markers at all.
 */
static gint
flood_spawn_filter(
	LfEntityManager    *manager,
	const LfSceneSpawn *spawn,
	gint                mobile_id,
	gpointer            user_data
){
	LfCaptain *self;
	const LfMobileEnemy *definition;
	guint32 roll;

	self = LF_CAPTAIN(user_data);
	if (!lf_captain_is_enabled(self, "sea-water-monsters") || !lf_captain_is_enabled(self, "sea-ocean-holes"))
		return mobile_id;
	if (!self->flood_entering && !(self->flooded != NULL && lf_captain_is_flooded(self)))
		return mobile_id;
	definition = lf_enemy_catalog_lookup(lf_entity_manager_get_catalog(manager), mobile_id);
	if (definition == NULL || definition->behaviour == LF_MOBILE_BEHAVIOUR_AQUATIC)
		return mobile_id;
	roll = (guint32)(spawn->load_id * G_GUINT64_CONSTANT(0x9e3779b97f4a7c15) >> 40) % 10u;
	if (roll < 5u)
		return MOBILE_SLAUGHTERFISH;
	return roll < 8u ? MOBILE_DREUGH : MOBILE_LAMIA;
}

void
lf_captain_watch_spawns(LfCaptain *self)
{
	LfEntityManager *entities;

	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	if (entities == NULL || entities == self->spawn_filtered)
		return;
	if (self->spawn_filtered != NULL)
		lf_entity_manager_set_spawn_filter(self->spawn_filtered, NULL, NULL);
	g_clear_weak_pointer(&self->spawn_filtered);
	lf_entity_manager_set_spawn_filter(entities, flood_spawn_filter, self);
	g_set_weak_pointer(&self->spawn_filtered, entities);
}

void
lf_captain_unwatch_spawns(LfCaptain *self)
{
	if (self->spawn_filtered != NULL)
		lf_entity_manager_set_spawn_filter(self->spawn_filtered, NULL, NULL);
	g_clear_weak_pointer(&self->spawn_filtered);
}

/* the flood is water to the monsters in it: they know its surface */
void
lf_captain_wet_aquatics(LfCaptain *self)
{
	LfEntityManager *entities;
	guint i;

	if (!self->flood_y_valid || self->session == NULL || !lf_captain_is_enabled(self, "sea-water-monsters"))
		return;
	entities = lf_session_get_entities(self->session);
	for (i = 0; entities != NULL && i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		LfEnemyAi *ai;

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || !LF_IS_ENEMY(entity) || lf_entity_is_dead(entity))
			continue;
		if (lf_enemy_get_definition(LF_ENEMY(entity))->behaviour != LF_MOBILE_BEHAVIOUR_AQUATIC)
			continue;
		ai = lf_enemy_get_ai(LF_ENEMY(entity));
		if (ai != NULL && lf_enemy_ai_get_water_level(ai) == LF_ENEMY_AI_NO_WATER)
			lf_enemy_ai_set_water_level(ai, self->flood_y);
	}
}

gboolean
lf_captain_dive_hole(
	LfCaptain     *self,
	LfSeaFeature  *hole,
	GError       **error
){
	g_autoptr(LfLocation) location = NULL;
	g_autofree gchar *line = NULL;
	LfWorld *world;
	LfMapsFile *maps;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	g_return_val_if_fail(hole != NULL, FALSE);

	if (!lf_captain_is_enabled(self, "sea-ocean-holes")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Ocean holes are off (sea.ocean-holes in the options).");
		return FALSE;
	}
	if (hole->kind != LF_SEA_FEATURE_HOLE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s is not an ocean hole.", hole->id);
		return FALSE;
	}
	resolve_hole(self, hole);
	world = lf_session_get_world(self->session);
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (maps == NULL || hole->region < 0 || hole->location < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "The hole leads nowhere.");
		return FALSE;
	}
	location = lf_maps_file_get_location(maps, (guint)hole->region, (guint)hole->location, error);
	if (location == NULL)
		return FALSE;
	if (!lf_location_has_dungeon(location)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no dungeon.", lf_location_get_name(location));
		return FALSE;
	}
	g_clear_pointer(&self->flooded, g_free);
	/* the gaps unit: the dungeon's markers build water monsters as it is built */
	lf_captain_watch_spawns(self);
	self->flood_entering = TRUE;
	self->flood_y_valid = FALSE;
	if (!lf_world_enter_dungeon(world, location, FALSE, error)) {
		self->flood_entering = FALSE;
		return FALSE;
	}
	self->flood_entering = FALSE;
	self->flooded = lf_world_get_space_key(world);
	self->flood_pending = TRUE;
	flood(self);
	if (!g_hash_table_contains(self->found, hole->id))
		g_hash_table_insert(self->found, g_strdup(hole->id), lf_sea_feature_ref(hole));
	line = g_strdup_printf("You swim down the hole into the drowned halls of %s.", lf_location_get_name(location));
	lf_captain_say(self, line);
	lf_captain_emit_changed(self);
	return TRUE;
}

/* a wreck searched: its chart and a little gold */
static void
search_wreck(
	LfCaptain    *self,
	LfSeaFeature *wreck
){
	g_autofree gchar *line = NULL;
	g_autofree gchar *chart = NULL;
	gint gold;
	gboolean new_chart;

	g_hash_table_insert(self->found, g_strdup(wreck->id), lf_sea_feature_ref(wreck));
	gold = 20 + (gint)((guint)(wreck->map_x * 31 + wreck->map_y * 17) % 80u);
	if (self->session != NULL && lf_session_get_player(self->session) != NULL)
		(void)lf_economy_pay_player(self->session, gold);
	new_chart = !lf_captain_knows_chart(self, wreck->area);
	if (new_chart) {
		g_hash_table_add(self->charts, GINT_TO_POINTER(wreck->area + 1));
		chart = lf_sea_chart_area_get_name(wreck->area);
	}
	line = new_chart ? g_strdup_printf("You search %s: %d gold and a sea chart (%s).", wreck->name, gold, chart) :
	       g_strdup_printf("You search %s and find %d gold.", wreck->name, gold);
	lf_captain_say(self, line);
	lf_captain_emit_changed(self);
}

/* a diver near the seabed at a wreck or an ocean hole */
static void
check_dive(
	LfCaptain *self,
	gdouble    px,
	gdouble    pz
){
	gfloat feet[3];
	gfloat sea_y;
	gfloat ground;
	guint i;

	if (lf_sea_get_helm_ship(self->sea) != 0 || !lf_sea_get_sea_level(self->sea, &sea_y))
		return;
	lf_session_get_player_position(self->session, feet);
	ground = lf_sea_ground_engine_y(self->sea, px, pz);
	if (feet[1] > sea_y - 1.5f || feet[1] - ground > SEABED_NEAR)
		return;

	/* --- a wreck (Captain's Sea's charts, or the seabed's lootable wrecks) --- */
	if (lf_captain_is_enabled(self, "sea-captain") ||
	    (lf_captain_is_enabled(self, "sea-seabed-life") && lf_captain_is_enabled(self, "sea-wreck-loot"))) {
		g_autoptr(GPtrArray) wrecks = NULL;

		wrecks = features_near(self, px, pz, LF_SEA_FEATURE_WRECK);
		for (i = 0; i < wrecks->len; i++) {
			LfSeaFeature *wreck;

			wreck = (LfSeaFeature *)g_ptr_array_index(wrecks, i);
			if (!g_hash_table_contains(self->found, wreck->id) &&
			    hypot(wreck->world_x - px, wreck->world_z - pz) / UNITS <= LF_CAPTAIN_DIVE_REACH)
				search_wreck(self, wreck);
		}
	}

	/* --- an ocean hole --- */
	if (lf_captain_is_enabled(self, "sea-ocean-holes")) {
		g_autoptr(GPtrArray) holes = NULL;

		holes = lf_captain_get_holes_near(self, px, pz);
		for (i = 0; i < holes->len; i++) {
			g_autoptr(GError) error = NULL;
			LfSeaFeature *hole;

			hole = (LfSeaFeature *)g_ptr_array_index(holes, i);
			if (hypot(hole->world_x - px, hole->world_z - pz) / UNITS > LF_CAPTAIN_DIVE_REACH)
				continue;
			if (!lf_captain_dive_hole(self, hole, &error))
				g_debug("captain: the hole: %s", error->message);
			return;
		}
	}
}

/* ================================================================== */
/* The Eltheric Ocean                                                 */
/* ================================================================== */

static gboolean
open_water(
	gdouble   world_x,
	gdouble   world_z,
	gdouble  *out_depth,
	gpointer  user_data
){
	LfCaptain *self;

	self = LF_CAPTAIN(user_data);
	if (!lf_eltheric_is_off_map(world_x, world_z) || !lf_captain_is_enabled(self, "sea-open-ocean"))
		return FALSE;
	*out_depth = lf_eltheric_get_depth(world_x, world_z);
	return TRUE;
}

void
lf_captain_register_open_water(LfCaptain *self)
{
	if (self->sea != NULL)
		lf_sea_set_open_water_func(self->sea, open_water, self, NULL);
}

gboolean
lf_captain_in_open_ocean(LfCaptain *self)
{
	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	return self->in_ocean;
}

gboolean
lf_captain_island_visited(
	LfCaptain   *self,
	const gchar *island
){
	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	return island != NULL && g_hash_table_contains(self->visited, island);
}

static int
compare_strings(
	const void *a,
	const void *b
){
	return strcmp(*(gchar * const *)a, *(gchar * const *)b);
}

gchar **
lf_captain_get_visited_islands(LfCaptain *self)
{
	GHashTableIter iter;
	gpointer key;
	gchar **out;
	guint n;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);

	out = g_new0(gchar *, g_hash_table_size(self->visited) + 1u);
	n = 0;
	g_hash_table_iter_init(&iter, self->visited);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		out[n++] = g_strdup((const gchar *)key);
	qsort(out, n, sizeof(gchar *), compare_strings);
	return out;
}

void
lf_captain_drop_islands(
	LfCaptain *self,
	gboolean   remove
){
	LfCollisionWorld *collision;
	GHashTableIter iter;
	gpointer value;

	collision = self->session != NULL && lf_session_get_world(self->session) != NULL ?
	            lf_world_get_collision(lf_session_get_world(self->session)) : NULL;
	if (remove && collision != NULL) {
		g_hash_table_iter_init(&iter, self->island_chunks);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			(void)lf_collision_world_remove_static(collision, ((LfCaptainIslandChunk *)value)->chunk);
		/* the gaps unit: the ocean floor goes with them */
		if (self->floor_chunk != 0)
			(void)lf_collision_world_remove_static(collision, self->floor_chunk);
	}
	g_hash_table_remove_all(self->island_chunks);
	self->floor_chunk = 0;
}

/* the island's ground as static triangles around @origin (its middle at the sea) */
static LfCollisionGeometry *
island_geometry(
	LfCaptain         *self,
	const LfSeaIsland *island,
	const gfloat      *origin,
	gfloat             sea_y
){
	LfCollisionGeometry *geometry;
	gfloat grid[(ISLAND_GRID + 1) * (ISLAND_GRID + 1)][3];
	gdouble half;
	gint i;
	gint j;

	half = island->radius * ISLAND_SPAN;
	for (j = 0; j <= ISLAND_GRID; j++) {
		for (i = 0; i <= ISLAND_GRID; i++) {
			gfloat at[3];
			gdouble dx;
			gdouble dz;

			dx = -half + 2.0 * half * (gdouble)i / ISLAND_GRID;
			dz = -half + 2.0 * half * (gdouble)j / ISLAND_GRID;
			(void)lf_sea_world_to_engine(self->sea, island->world_x + dx * UNITS, island->world_z + dz * UNITS,
			                             sea_y, at);
			grid[j * (ISLAND_GRID + 1) + i][0] = at[0] - origin[0];
			grid[j * (ISLAND_GRID + 1) + i][1] = (gfloat)lf_sea_island_get_height_at(island, hypot(dx, dz));
			grid[j * (ISLAND_GRID + 1) + i][2] = at[2] - origin[2];
		}
	}
	geometry = lf_collision_geometry_new();
	for (j = 0; j < ISLAND_GRID; j++) {
		for (i = 0; i < ISLAND_GRID; i++) {
			const gfloat *a;
			const gfloat *b;
			const gfloat *c;
			const gfloat *d;

			a = grid[j * (ISLAND_GRID + 1) + i];
			b = grid[j * (ISLAND_GRID + 1) + i + 1];
			c = grid[(j + 1) * (ISLAND_GRID + 1) + i + 1];
			d = grid[(j + 1) * (ISLAND_GRID + 1) + i];
			/* both windings: the ground holds from above whichever way it faces */
			lf_collision_geometry_append_triangle(geometry, a, b, c, LF_COLLISION_TAG_STATIC);
			lf_collision_geometry_append_triangle(geometry, a, c, d, LF_COLLISION_TAG_STATIC);
			lf_collision_geometry_append_triangle(geometry, a, c, b, LF_COLLISION_TAG_STATIC);
			lf_collision_geometry_append_triangle(geometry, a, d, c, LF_COLLISION_TAG_STATIC);
		}
	}
	return geometry;
}

/* the islands near the player get ground; the far ones lose it */
static void
keep_island_ground(
	LfCaptain *self,
	GPtrArray *islands,
	gfloat     sea_y
){
	g_autoptr(GHashTable) keep = NULL;
	LfCollisionWorld *collision;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	collision = lf_world_get_collision(lf_session_get_world(self->session));
	if (collision == NULL)
		return;
	keep = g_hash_table_new(g_str_hash, g_str_equal);
	for (i = 0; i < islands->len; i++) {
		g_autoptr(LfCollisionGeometry) geometry = NULL;
		g_autoptr(GError) error = NULL;
		LfCaptainIslandChunk *chunk;
		LfSeaIsland *island;
		gfloat origin[3];

		island = (LfSeaIsland *)g_ptr_array_index(islands, i);
		g_hash_table_add(keep, island->id);
		if (!lf_sea_world_to_engine(self->sea, island->world_x, island->world_z, sea_y, origin))
			continue;
		chunk = (LfCaptainIslandChunk *)g_hash_table_lookup(self->island_chunks, island->id);
		/* the world's origin moved the chunk with it: still in place */
		if (chunk != NULL && fabsf(chunk->origin[0] - origin[0]) < 0.05f && fabsf(chunk->origin[1] - origin[1]) < 0.05f &&
		    fabsf(chunk->origin[2] - origin[2]) < 0.05f)
			continue;
		if (chunk != NULL)
			(void)lf_collision_world_remove_static(collision, chunk->chunk);
		geometry = island_geometry(self, island, origin, sea_y);
		chunk = g_new0(LfCaptainIslandChunk, 1);
		chunk->chunk = lf_collision_world_add_static(collision, geometry, origin, &error);
		memcpy(chunk->origin, origin, sizeof(chunk->origin));
		if (chunk->chunk == 0) {
			g_debug("captain: island ground: %s", error != NULL ? error->message : "refused");
			g_free(chunk);
			continue;
		}
		g_hash_table_replace(self->island_chunks, g_strdup(island->id), chunk);
	}
	g_hash_table_iter_init(&iter, self->island_chunks);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		if (g_hash_table_contains(keep, key))
			continue;
		(void)lf_collision_world_remove_static(collision, ((LfCaptainIslandChunk *)value)->chunk);
		g_hash_table_iter_remove(&iter);
	}
}

/*
 * keep_ocean_floor:
 * The gaps unit (U15.3 left no terrain under the open ocean but the
 * islands: a diver sank for ever).  The Eltheric Ocean has a floor at its
 * depth (lf_eltheric_get_depth(): LF_ELTHERIC_DEPTH, rising into the
 * islands' shelves): a square of OCEAN_FLOOR_SPAN metres of static
 * triangles under the player, laid again when the player is
 * OCEAN_FLOOR_STEP metres from its middle or the world's origin moved.
 * It is collision only: down there the underwater tint hides any ground.
 */
static void
keep_ocean_floor(
	LfCaptain *self,
	gdouble    px,
	gdouble    pz,
	gfloat     sea_y
){
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *collision;
	gfloat grid[(OCEAN_FLOOR_GRID + 1) * (OCEAN_FLOOR_GRID + 1)][3];
	gdouble cx;
	gdouble cz;
	gfloat origin[3];
	gint i;
	gint j;

	collision = lf_world_get_collision(lf_session_get_world(self->session));
	if (collision == NULL)
		return;
	/* the middle on a grid of steps, so a ship's wake does not re-lay it */
	cx = floor(px / (OCEAN_FLOOR_STEP * UNITS) + 0.5) * OCEAN_FLOOR_STEP * UNITS;
	cz = floor(pz / (OCEAN_FLOOR_STEP * UNITS) + 0.5) * OCEAN_FLOOR_STEP * UNITS;
	if (!lf_sea_world_to_engine(self->sea, cx, cz, sea_y, origin))
		return;
	if (self->floor_chunk != 0 && self->floor_world[0] == cx && self->floor_world[1] == cz &&
	    fabsf(self->floor_origin[0] - origin[0]) < 0.05f && fabsf(self->floor_origin[1] - origin[1]) < 0.05f &&
	    fabsf(self->floor_origin[2] - origin[2]) < 0.05f)
		return;
	if (self->floor_chunk != 0)
		(void)lf_collision_world_remove_static(collision, self->floor_chunk);
	self->floor_chunk = 0;
	for (j = 0; j <= OCEAN_FLOOR_GRID; j++) {
		for (i = 0; i <= OCEAN_FLOOR_GRID; i++) {
			gfloat at[3];
			gdouble wx;
			gdouble wz;

			wx = cx + (-0.5 + (gdouble)i / OCEAN_FLOOR_GRID) * OCEAN_FLOOR_SPAN * UNITS;
			wz = cz + (-0.5 + (gdouble)j / OCEAN_FLOOR_GRID) * OCEAN_FLOOR_SPAN * UNITS;
			(void)lf_sea_world_to_engine(self->sea, wx, wz, sea_y, at);
			grid[j * (OCEAN_FLOOR_GRID + 1) + i][0] = at[0] - origin[0];
			grid[j * (OCEAN_FLOOR_GRID + 1) + i][1] = -(gfloat)lf_eltheric_get_depth(wx, wz);
			grid[j * (OCEAN_FLOOR_GRID + 1) + i][2] = at[2] - origin[2];
		}
	}
	geometry = lf_collision_geometry_new();
	for (j = 0; j < OCEAN_FLOOR_GRID; j++) {
		for (i = 0; i < OCEAN_FLOOR_GRID; i++) {
			const gfloat *a;
			const gfloat *b;
			const gfloat *c;
			const gfloat *d;

			a = grid[j * (OCEAN_FLOOR_GRID + 1) + i];
			b = grid[j * (OCEAN_FLOOR_GRID + 1) + i + 1];
			c = grid[(j + 1) * (OCEAN_FLOOR_GRID + 1) + i + 1];
			d = grid[(j + 1) * (OCEAN_FLOOR_GRID + 1) + i];
			lf_collision_geometry_append_triangle(geometry, a, b, c, LF_COLLISION_TAG_STATIC);
			lf_collision_geometry_append_triangle(geometry, a, c, d, LF_COLLISION_TAG_STATIC);
			lf_collision_geometry_append_triangle(geometry, a, c, b, LF_COLLISION_TAG_STATIC);
			lf_collision_geometry_append_triangle(geometry, a, d, c, LF_COLLISION_TAG_STATIC);
		}
	}
	self->floor_chunk = lf_collision_world_add_static(collision, geometry, origin, &error);
	if (self->floor_chunk == 0) {
		g_debug("captain: the ocean floor: %s", error != NULL ? error->message : "refused");
		return;
	}
	memcpy(self->floor_origin, origin, sizeof(self->floor_origin));
	self->floor_world[0] = cx;
	self->floor_world[1] = cz;
}

/* takes the ocean floor away */
static void
drop_ocean_floor(LfCaptain *self)
{
	LfCollisionWorld *collision;

	if (self->floor_chunk == 0)
		return;
	collision = self->session != NULL && lf_session_get_world(self->session) != NULL ?
	            lf_world_get_collision(lf_session_get_world(self->session)) : NULL;
	if (collision != NULL)
		(void)lf_collision_world_remove_static(collision, self->floor_chunk);
	self->floor_chunk = 0;
}

gboolean
lf_captain_get_ocean_floor(
	LfCaptain *self,
	gfloat    *out_origin
){
	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);

	if (self->floor_chunk == 0)
		return FALSE;
	if (out_origin != NULL)
		memcpy(out_origin, self->floor_origin, sizeof(self->floor_origin));
	return TRUE;
}

/* the player sets foot on an island: its cache, once */
static void
visit_islands(
	LfCaptain *self,
	GPtrArray *islands,
	gdouble    px,
	gdouble    pz,
	gfloat     sea_y
){
	gfloat feet[3];
	guint i;

	if (lf_sea_get_helm_ship(self->sea) != 0)
		return;
	lf_session_get_player_position(self->session, feet);
	if (feet[1] < sea_y - 0.3f)
		return;
	for (i = 0; i < islands->len; i++) {
		g_autofree gchar *line = NULL;
		g_autofree gchar *chart = NULL;
		LfSeaIsland *island;
		gdouble cx;
		gdouble cz;
		gint gold;
		gint area;
		gint mx;
		gint my;

		island = (LfSeaIsland *)g_ptr_array_index(islands, i);
		if (hypot(island->world_x - px, island->world_z - pz) / UNITS > island->radius ||
		    g_hash_table_contains(self->visited, island->id))
			continue;
		g_hash_table_add(self->visited, g_strdup(island->id));
		gold = island->kind == LF_SEA_ISLAND_CAMP ? 40 + (gint)(island->seed % 160u) :
		       80 + (gint)(island->seed % 240u);
		if (lf_session_get_player(self->session) != NULL)
			(void)lf_economy_pay_player(self->session, gold);
		/* the chart of the nearest charted waters, if the player lacks it */
		cx = CLAMP(island->world_x, 0.0, (gdouble)LF_MAP_PIXEL_WIDTH * LF_WORLD_MAP_TERRAIN_DIM - 1.0);
		cz = CLAMP(island->world_z, 0.0, (gdouble)LF_MAP_PIXEL_HEIGHT * LF_WORLD_MAP_TERRAIN_DIM - 1.0);
		pixel_of(cx, cz, &mx, &my);
		area = lf_sea_chart_area_for_pixel(mx, my);
		if (area >= 0 && lf_captain_is_enabled(self, "sea-captain") && !lf_captain_knows_chart(self, area)) {
			g_hash_table_add(self->charts, GINT_TO_POINTER(area + 1));
			chart = lf_sea_chart_area_get_name(area);
		}
		line = g_strdup_printf("You come ashore on %s. In %s you find %d gold%s%s%s.", island->name,
		                       island->kind == LF_SEA_ISLAND_CAMP ? "the castaways' camp" : "the ruin's old chest",
		                       gold, chart != NULL ? " and a sea chart (" : "", chart != NULL ? chart : "",
		                       chart != NULL ? ")" : "");
		lf_captain_say(self, line);
		lf_captain_emit_changed(self);
	}
}

static void
update_ocean(
	LfCaptain *self,
	gdouble    px,
	gdouble    pz
){
	g_autoptr(GPtrArray) islands = NULL;
	LfWeather *weather;
	LfShip *helm;
	gboolean inside;
	gfloat sea_y;

	if (!lf_captain_is_enabled(self, "sea-open-ocean") || !lf_sea_get_sea_level(self->sea, &sea_y)) {
		if (g_hash_table_size(self->island_chunks) > 0 || self->floor_chunk != 0)
			lf_captain_drop_islands(self, TRUE);
		self->in_ocean = FALSE;
		return;
	}

	/* --- over the edge and back --- */
	inside = lf_eltheric_is_off_map(px, pz);
	if (inside != self->in_ocean) {
		self->in_ocean = inside;
		self->bound_said = FALSE;
		lf_captain_say(self, inside ? "You sail out past the last charted waters into the Eltheric Ocean." :
		                              "The coasts of the Iliac Bay rise out of the sea again.");
		lf_captain_emit_changed(self);
	}

	/* --- the bound: the endless ocean turns her back --- */
	helm = lf_sea_get_helm_ship(self->sea) != 0 ? lf_sea_find_ship(self->sea, lf_sea_get_helm_ship(self->sea)) :
	       NULL;
	if (helm != NULL && lf_eltheric_clamp(&helm->world_x, &helm->world_z)) {
		helm->speed = 0.0;
		if (!self->bound_said)
			lf_captain_say(self, "Beyond lies only the endless ocean; she will sail no farther.");
		self->bound_said = TRUE;
	}

	/* --- the ocean's own weather --- */
	weather = lf_session_get_weather(self->session);
	if (inside && weather != NULL) {
		LfWeatherType wanted;

		wanted = lf_eltheric_get_weather(px, pz, lf_captain_get_day(self));
		if (lf_weather_get_weather(weather) != wanted)
			lf_weather_set_weather(weather, wanted, lf_session_get_random(self->session));
	}

	/* --- the gaps unit: the floor under the open ocean --- */
	if (inside)
		keep_ocean_floor(self, px, pz, sea_y);
	else
		drop_ocean_floor(self);

	/* --- the islands: ground near the player, and setting foot --- */
	islands = lf_eltheric_get_islands_near(px, pz, ISLAND_REACH);
	keep_island_ground(self, islands, sea_y);
	visit_islands(self, islands, px, pz, sea_y);
}

/* ================================================================== */
/* The tick and the space                                             */
/* ================================================================== */

void
lf_captain_space_changed(LfCaptain *self)
{
	LfWorld *world;
	gboolean exterior;

	g_return_if_fail(LF_IS_CAPTAIN(self));

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	exterior = world != NULL && lf_world_get_space(world) == LF_SPACE_EXTERIOR;

	/* --- the islands' ground belongs to the exterior --- */
	if (!exterior) {
		lf_captain_drop_islands(self, TRUE);
		/* U15.3: and the decks */
		lf_captain_drop_decks(self);
		self->deck_ship = 0;
	}

	/* --- out of the cabin: back at her helm --- */
	if (self->cabin_ship != 0 && lf_captain_get_cabin_ship(self) == 0) {
		guint ship;

		ship = self->cabin_ship;
		self->cabin_ship = 0;
		if (exterior && self->sea != NULL && lf_sea_find_ship(self->sea, ship) != NULL) {
			g_autoptr(GError) error = NULL;
			gfloat deck[3];

			/* up the ladder: on her deck first (the world puts the player
			 * back after this hook), then her helm carries the player */
			if (lf_sea_get_deck_position(self->sea, ship, deck))
				lf_session_teleport_player(self->session, deck);
			if (lf_sea_board(self->sea, ship, &error)) {
				if (self->cabin_anchored)
					(void)lf_sea_set_anchor(self->sea, TRUE);
			} else {
				g_debug("captain: back from the cabin: %s", error->message);
			}
		}
		self->cabin_anchored = FALSE;
		lf_captain_emit_changed(self);
	}

	/* --- out of the drowned dungeon --- */
	if (self->flooded != NULL && !self->flood_pending && !lf_captain_is_flooded(self)) {
		g_clear_pointer(&self->flooded, g_free);
		self->flood_y_valid = FALSE;
		lf_captain_say(self, "You leave the drowned halls behind.");
		lf_captain_emit_changed(self);
	} else if (self->flooded != NULL && lf_captain_is_flooded(self)) {
		/* the dungeon is built again (a load): flood it again */
		self->flood_pending = TRUE;
	}
}

void
lf_captain_update(LfCaptain *self)
{
	gdouble px;
	gdouble pz;

	g_return_if_fail(LF_IS_CAPTAIN(self));

	if (self->sea == NULL || self->session == NULL || lf_sea_get_table(self->sea) == NULL)
		return;

	/* --- the drowned dungeon keeps its water --- */
	lf_captain_watch_spawns(self);
	if (self->flooded != NULL) {
		if (lf_captain_is_flooded(self)) {
			flood(self);
			lf_captain_wet_aquatics(self);
		}
		return;
	}
	if (!lf_sea_is_enabled(self->sea))
		return;
	if (lf_captain_is_enabled(self, "sea-captain"))
		lf_captain_update_contracts(self);
	if (lf_sea_plan(self->sea) == NULL || !lf_sea_get_player_world(self->sea, &px, &pz))
		return;
	update_ocean(self, px, pz);
	check_dive(self, px, pz);
}

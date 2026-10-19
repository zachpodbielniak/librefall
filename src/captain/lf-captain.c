/*
 * lf-captain.c - Captain's Sea: the harbourmasters, contracts, letters
 * of marque, charts, trade goods, the save section and the session's
 * hooks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/captain.org).  Re-derived from the described
 * behaviour of the Captain's Sea mod: a harbourmaster at every harbour
 * posts contracts, sells letters of marque and charts and keeps the
 * harbour's market; contracts are paid at their return point once met;
 * a letter makes a kingdom's enemies lawful prizes.  None of the mod's
 * code, numbers or text.  The cabins, ocean holes and the open ocean
 * are in lf-captain-world.c, the shapes in lf-captain-draw.c.
 */

#include "captain/lf-captain-private.h"
#include "economy/lf-economy-private.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CAPTAIN_DATA_KEY   "lf-captain"
#define CAPTAIN_HOOK_OWNER "captain"
#define UNITS              (LF_CAPTAIN_UNITS)
/* the escorted merchantman's speed (m/s) and her arrival reach */
#define ESCORT_SPEED       (3.0)
#define ESCORT_ARRIVAL     (40.0)
/* the gaps unit: how near the player must be for her to be put to sea */
#define ESCORT_SPAWN       (1200.0)
/* map pixels a voyage's destination may lie from its origin */
#define DESTINATION_SPAN   (40)
/* finished contracts kept for the log */
#define FINISHED_KEPT      (12)
/* the letters' prices */
#define LETTER_PRICE       (1500)
#define LETTER_PRICE_MIN   (750)
/* the harbourmaster's post: metres from the quay's foot, away from the shipyard */
#define POST_OFFSET        (9.0)

G_DEFINE_ENUM_TYPE(LfCaptainOfferAction, lf_captain_offer_action,
	G_DEFINE_ENUM_VALUE(LF_CAPTAIN_OFFER_CONTRACT, "contract"),
	G_DEFINE_ENUM_VALUE(LF_CAPTAIN_OFFER_LETTER, "letter"),
	G_DEFINE_ENUM_VALUE(LF_CAPTAIN_OFFER_CHART, "chart"),
	G_DEFINE_ENUM_VALUE(LF_CAPTAIN_OFFER_BUY, "buy"),
	G_DEFINE_ENUM_VALUE(LF_CAPTAIN_OFFER_SELL, "sell"))

G_DEFINE_ENUM_TYPE(LfMarqueVerdict, lf_marque_verdict,
	G_DEFINE_ENUM_VALUE(LF_MARQUE_FAIR_GAME, "fair-game"),
	G_DEFINE_ENUM_VALUE(LF_MARQUE_LICENSED, "licensed"),
	G_DEFINE_ENUM_VALUE(LF_MARQUE_PIRACY, "piracy"))

G_DEFINE_BOXED_TYPE(LfCaptainOffer, lf_captain_offer, lf_captain_offer_ref, lf_captain_offer_unref)

LfCaptainOffer *
lf_captain_offer_ref(LfCaptainOffer *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_captain_offer_unref(LfCaptainOffer *self)
{
	g_return_if_fail(self != NULL);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->label);
	g_free(self->contract);
	g_free(self);
}

G_DEFINE_FINAL_TYPE(LfCaptain, lf_captain, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	SIGNAL_BOARD_ACTIVATED,
	SIGNAL_LOCKER_OPENED,
	SIGNAL_CONTRACT_FINISHED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void source_free(gpointer data);

static void
lf_captain_dispose(GObject *object)
{
	LfCaptain *self;

	self = LF_CAPTAIN(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	if (self->config != NULL) {
		g_clear_signal_handler(&self->config_id, self->config);
		g_clear_object(&self->config);
	}
	if (self->sea != NULL) {
		g_clear_signal_handler(&self->sea_changed_id, self->sea);
		lf_sea_set_open_water_func(self->sea, NULL, NULL, NULL);
		g_clear_object(&self->sea);
	}
	{
		LfMapModel *model;

		model = (LfMapModel *)g_weak_ref_get(&self->map_model);
		if (model != NULL) {
			(void)lf_map_model_remove_source(model, CAPTAIN_HOOK_OWNER);
			g_object_unref(model);
		}
		g_weak_ref_set(&self->map_model, NULL);
	}
	lf_captain_unwatch_spawns(self);
	if (self->sources != NULL)
		g_ptr_array_set_size(self->sources, 0);
	/* U15.3 detailed ships: the decks leave the collision world */
	if (self->decks != NULL)
		lf_captain_drop_decks(self);
	lf_captain_forget_ship_models(self);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	if (self->view != NULL && self->view_free != NULL)
		self->view_free(self->view);
	self->view = NULL;
	G_OBJECT_CLASS(lf_captain_parent_class)->dispose(object);
}

static void
lf_captain_finalize(GObject *object)
{
	LfCaptain *self;

	self = LF_CAPTAIN(object);
	g_clear_object(&self->market);
	g_clear_pointer(&self->contracts, g_ptr_array_unref);
	g_clear_pointer(&self->letters, g_hash_table_unref);
	g_clear_pointer(&self->charts, g_hash_table_unref);
	g_clear_pointer(&self->found, g_hash_table_unref);
	g_clear_pointer(&self->holds, g_hash_table_unref);
	g_clear_pointer(&self->lockers, g_hash_table_unref);
	g_clear_pointer(&self->visited, g_hash_table_unref);
	g_clear_pointer(&self->chart_cache, g_hash_table_unref);
	g_clear_pointer(&self->island_chunks, g_hash_table_unref);
	g_clear_pointer(&self->decks, g_hash_table_unref);
	g_clear_pointer(&self->dungeons, g_array_unref);
	g_clear_pointer(&self->towns, g_array_unref);
	g_clear_pointer(&self->sources, g_ptr_array_unref);
	g_weak_ref_clear(&self->map_model);
	g_free(self->flooded);
	g_free(self->owner);
	G_OBJECT_CLASS(lf_captain_parent_class)->finalize(object);
}

static void
lf_captain_class_init(LfCaptainClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_captain_dispose;
	object_class->finalize = lf_captain_finalize;

	/**
	 * LfCaptain::changed:
	 * @captain: the captain
	 *
	 * The contracts, letters, charts, holds or lockers changed.
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                       NULL, NULL, G_TYPE_NONE, 0);

	/**
	 * LfCaptain::board-activated:
	 * @captain: the captain
	 * @harbour: the harbour's id
	 *
	 * The player activated a harbourmaster's post.
	 */
	signals[SIGNAL_BOARD_ACTIVATED] = g_signal_new("board-activated", G_TYPE_FROM_CLASS(klass),
	                                               G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1,
	                                               G_TYPE_STRING);

	/**
	 * LfCaptain::locker-opened:
	 * @captain: the captain
	 * @ship: the ship whose locker it is
	 *
	 * The player opened the cabin's locker.
	 */
	signals[SIGNAL_LOCKER_OPENED] = g_signal_new("locker-opened", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                             0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);

	/**
	 * LfCaptain::contract-finished:
	 * @captain: the captain
	 * @contract: the contract, paid (done) or failed
	 *
	 * A contract ended.
	 */
	signals[SIGNAL_CONTRACT_FINISHED] = g_signal_new("contract-finished", G_TYPE_FROM_CLASS(klass),
	                                                 G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1,
	                                                 LF_TYPE_SEA_CONTRACT);
}

static void
lf_captain_init(LfCaptain *self)
{
	self->market = lf_sea_market_new(0u);
	self->contracts = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_contract_unref);
	self->letters = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->charts = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->found = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)lf_sea_feature_unref);
	self->holds = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	self->lockers = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_object_unref);
	self->visited = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->chart_cache = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                          (GDestroyNotify)g_ptr_array_unref);
	self->island_chunks = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->decks = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, lf_captain_deck_free);
	self->sources = g_ptr_array_new_with_free_func(source_free);
	g_weak_ref_init(&self->map_model, NULL);
	self->last_delta = 1.0 / 60.0;
}

/* ================================================================== */
/* Small helpers                                                      */
/* ================================================================== */

void
lf_captain_emit_changed(LfCaptain *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

void
lf_captain_say(
	LfCaptain   *self,
	const gchar *text
){
	if (self->session != NULL && text != NULL)
		lf_session_post_message(self->session, text);
}

LfSea *
lf_captain_get_sea(LfCaptain *self)
{
	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);
	return self->sea;
}

gboolean
lf_captain_is_enabled(
	LfCaptain   *self,
	const gchar *option
){
	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	g_return_val_if_fail(option != NULL, FALSE);

	if (self->sea == NULL || lf_sea_get_table(self->sea) == NULL || !lf_sea_is_enabled(self->sea) ||
	    self->config == NULL)
		return FALSE;
	/* a name that is no option (a script's typo) is simply off */
	if (g_object_class_find_property(G_OBJECT_GET_CLASS(self->config), option) == NULL)
		return FALSE;
	return lf_sea_config_bool(self->sea, option);
}

LfSeaMarket *
lf_captain_get_market(LfCaptain *self)
{
	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);
	return self->market;
}

static guint64
now_seconds(LfCaptain *self)
{
	LfWorldTime *clock;

	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	return clock != NULL ? lf_world_time_to_seconds(clock) : 0u;
}

guint64
lf_captain_get_day(LfCaptain *self)
{
	g_return_val_if_fail(LF_IS_CAPTAIN(self), 0u);
	return now_seconds(self) / (guint64)LF_SEA_CONTRACT_DAY;
}

static gint
gold_of(LfCaptain *self)
{
	if (self->session == NULL || lf_session_get_player(self->session) == NULL)
		return 0;
	return lf_economy_gold_amount(self->session);
}

static gboolean
pay(
	LfCaptain *self,
	gint       price,
	GError   **error
){
	if (price <= 0)
		return TRUE;
	if (gold_of(self) < price) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You do not have enough gold.");
		return FALSE;
	}
	(void)lf_economy_deduct_gold(self->session, price);
	return TRUE;
}

static void
earn(
	LfCaptain *self,
	gint       amount
){
	if (amount > 0 && self->session != NULL && lf_session_get_player(self->session) != NULL)
		(void)lf_economy_pay_player(self->session, amount);
}

/* the compass point of a bearing (degrees clockwise from north) */
static const gchar *
compass_of(gdouble bearing)
{
	static const gchar * const points[] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
	gint i;

	i = (gint)floor(fmod(fmod(bearing, 360.0) + 360.0 + 22.5, 360.0) / 45.0);
	return points[CLAMP(i, 0, 7)];
}

gboolean
lf_captain_reference_point(
	LfCaptain *self,
	gdouble   *world_x,
	gdouble   *world_z
){
	LfShip *ship;

	if (self->sea == NULL)
		return FALSE;
	ship = lf_sea_get_helm_ship(self->sea) != 0 ? lf_sea_find_ship(self->sea, lf_sea_get_helm_ship(self->sea)) :
	       NULL;
	if (ship != NULL && lf_sea_plan(self->sea) != NULL) {
		*world_x = ship->world_x;
		*world_z = ship->world_z;
		return TRUE;
	}
	return lf_sea_get_player_world(self->sea, world_x, world_z);
}

static gdouble
metres(
	gdouble ax,
	gdouble az,
	gdouble bx,
	gdouble bz
){
	return hypot(ax - bx, az - bz) / UNITS;
}

/* ================================================================== */
/* Harbours and places                                                */
/* ================================================================== */

LfHarbour *
lf_captain_resolve_harbour(
	LfCaptain   *self,
	const gchar *id
){
	LfHarbour *harbour;
	gint x;
	gint y;

	if (self->sea == NULL || id == NULL)
		return NULL;
	harbour = lf_sea_find_harbour(self->sea, id);
	if (harbour != NULL)
		return harbour;
	if (sscanf(id, "%d,%d", &x, &y) != 2)
		return NULL;
	return lf_sea_get_harbour(self->sea, x, y);
}

void
lf_captain_load_places(LfCaptain *self)
{
	LfWorld *world;
	LfMapsFile *maps;
	guint regions;
	guint r;

	if (self->places_tried)
		return;
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (maps == NULL)
		return;
	self->places_tried = TRUE;
	self->dungeons = g_array_new(FALSE, FALSE, sizeof(LfCaptainPlace));
	self->towns = g_array_new(FALSE, FALSE, sizeof(LfCaptainPlace));
	regions = lf_maps_file_get_region_count(maps);
	for (r = 0; r < regions; r++) {
		g_autoptr(LfRegion) region = NULL;
		const LfLocationSummary *summaries;
		guint n;
		guint i;

		region = lf_maps_file_get_region(maps, r, NULL);
		if (region == NULL)
			continue;
		summaries = lf_region_get_locations(region, &n);
		for (i = 0; i < n; i++) {
			LfCaptainPlace place;

			place.region = (gint)r;
			place.index = (gint)i;
			place.map_x = summaries[i].map_pixel_x;
			place.map_y = summaries[i].map_pixel_y;
			switch (summaries[i].location_type) {
			case LF_LOCATION_TYPE_DUNGEON_LABYRINTH:
			case LF_LOCATION_TYPE_DUNGEON_KEEP:
			case LF_LOCATION_TYPE_DUNGEON_RUIN:
				g_array_append_val(self->dungeons, place);
				break;
			case LF_LOCATION_TYPE_TOWN_CITY:
			case LF_LOCATION_TYPE_TOWN_HAMLET:
			case LF_LOCATION_TYPE_TOWN_VILLAGE:
				g_array_append_val(self->towns, place);
				break;
			default:
				break;
			}
		}
	}
}

void
lf_captain_get_post(
	LfCaptain       *self,
	const LfHarbour *harbour,
	gdouble         *world_x,
	gdouble         *world_z
){
	gdouble dx;
	gdouble dz;
	gdouble d;

	g_return_if_fail(LF_IS_CAPTAIN(self));
	g_return_if_fail(harbour != NULL && world_x != NULL && world_z != NULL);

	/* the quay's foot, mirrored away from the shipyard */
	dx = harbour->quay[0] - harbour->shipyard[0];
	dz = harbour->quay[1] - harbour->shipyard[1];
	d = hypot(dx, dz);
	if (d < 1.0) {
		dx = UNITS;
		dz = 0.0;
		d = UNITS;
	}
	*world_x = harbour->quay[0] + dx / d * POST_OFFSET * UNITS;
	*world_z = harbour->quay[1] + dz / d * POST_OFFSET * UNITS;
}

LfHarbour *
lf_captain_find_post(
	LfCaptain *self,
	gdouble    reach
){
	g_autoptr(GPtrArray) near = NULL;
	LfHarbour *best;
	gdouble best_d;
	gdouble px;
	gdouble pz;
	guint i;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);

	if (self->sea == NULL || !lf_sea_get_player_world(self->sea, &px, &pz))
		return NULL;
	near = lf_sea_get_harbours_near(self->sea, px, pz);
	best = NULL;
	best_d = reach;
	for (i = 0; i < near->len; i++) {
		LfHarbour *harbour;
		gdouble x;
		gdouble z;
		gdouble d;

		harbour = (LfHarbour *)g_ptr_array_index(near, i);
		lf_captain_get_post(self, harbour, &x, &z);
		d = metres(x, z, px, pz);
		if (d <= best_d) {
			best_d = d;
			best = lf_sea_find_harbour(self->sea, harbour->id);
		}
	}
	return best;
}

/* the harbour id the player is at: a post near, else the sea's */
static LfHarbour *
harbour_here(
	LfCaptain   *self,
	const gchar *id
){
	LfHarbour *harbour;

	if (id != NULL)
		return lf_captain_resolve_harbour(self, id);
	harbour = lf_captain_find_post(self, 90.0);
	if (harbour == NULL && self->sea != NULL)
		(void)lf_sea_find_place(self->sea, 90.0, &harbour, NULL, NULL);
	return harbour;
}

GPtrArray *
lf_captain_get_destinations(
	LfCaptain       *self,
	const LfHarbour *harbour
){
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);
	g_return_val_if_fail(harbour != NULL, NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_harbour_unref);
	lf_captain_load_places(self);
	if (self->towns == NULL || self->sea == NULL)
		return out;
	for (i = 0; i < self->towns->len; i++) {
		const LfCaptainPlace *town;
		LfHarbour *other;

		town = &g_array_index(self->towns, LfCaptainPlace, i);
		if (ABS(town->map_x - harbour->map_x) > DESTINATION_SPAN ||
		    ABS(town->map_y - harbour->map_y) > DESTINATION_SPAN ||
		    (town->map_x == harbour->map_x && town->map_y == harbour->map_y))
			continue;
		other = lf_sea_get_harbour(self->sea, town->map_x, town->map_y);
		if (other != NULL && strcmp(other->id, harbour->id) != 0)
			g_ptr_array_add(out, lf_harbour_ref(other));
	}
	return out;
}

/* ================================================================== */
/* Contracts                                                          */
/* ================================================================== */

static gdouble
depth_func(
	gdouble  world_x,
	gdouble  world_z,
	gpointer user_data
){
	return lf_sea_get_depth(LF_SEA(user_data), world_x, world_z);
}

LfSeaContract *
lf_captain_find_contract(
	LfCaptain   *self,
	const gchar *id
){
	guint i;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);

	for (i = 0; id != NULL && i < self->contracts->len; i++) {
		LfSeaContract *contract;

		contract = (LfSeaContract *)g_ptr_array_index(self->contracts, i);
		if (strcmp(contract->id, id) == 0)
			return contract;
	}
	return NULL;
}

GPtrArray *
lf_captain_get_board(
	LfCaptain   *self,
	const gchar *harbour_id
){
	g_autoptr(GPtrArray) destinations = NULL;
	g_autoptr(GPtrArray) board = NULL;
	LfHarbour *harbour;
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_contract_unref);
	harbour = lf_captain_resolve_harbour(self, harbour_id);
	if (harbour == NULL || self->session == NULL)
		return out;
	destinations = lf_captain_get_destinations(self, harbour);
	board = lf_sea_contract_generate_board(lf_session_get_seed(self->session), harbour, destinations,
	                                       now_seconds(self), depth_func, self->sea);
	for (i = 0; i < board->len; i++) {
		LfSeaContract *contract;

		contract = (LfSeaContract *)g_ptr_array_index(board, i);
		if (lf_captain_find_contract(self, contract->id) == NULL)
			g_ptr_array_add(out, lf_sea_contract_ref(contract));
	}
	return out;
}

GPtrArray *
lf_captain_get_contracts(LfCaptain *self)
{
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_contract_unref);
	for (i = 0; i < self->contracts->len; i++)
		g_ptr_array_add(out, lf_sea_contract_ref((LfSeaContract *)g_ptr_array_index(self->contracts, i)));
	return out;
}

/* kilograms of consignments aboard @ship */
static gdouble
consignments_of(
	LfCaptain *self,
	guint      ship
){
	gdouble mass;
	guint i;

	mass = 0.0;
	for (i = 0; i < self->contracts->len; i++) {
		LfSeaContract *contract;

		contract = (LfSeaContract *)g_ptr_array_index(self->contracts, i);
		if (contract->state == LF_SEA_CONTRACT_ACTIVE && contract->kind == LF_SEA_CONTRACT_DELIVER &&
		    contract->ship == ship)
			mass += lf_sea_contract_get_mass(contract);
	}
	return mass;
}

/* the ship's room left in kilograms */
static gdouble
room_in(
	LfCaptain *self,
	LfShip    *ship
){
	return lf_ship_get_capacity(lf_sea_get_table(self->sea), ship) - ship->cargo;
}

/* the ship's cargo less @kilograms (never below nothing) */
static void
unload(
	LfShip  *ship,
	gdouble  kilograms
){
	if (ship != NULL)
		ship->cargo = MAX(ship->cargo - kilograms, 0.0);
}

gboolean
lf_captain_accept_contract(
	LfCaptain      *self,
	LfSeaContract  *contract,
	GError        **error
){
	g_autoptr(LfSeaContract) taken = NULL;
	g_autofree gchar *line = NULL;
	LfShip *ship;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	g_return_val_if_fail(contract != NULL, FALSE);

	if (!lf_captain_is_enabled(self, "sea-captain")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Captain's Sea is off (sea.captain in the options).");
		return FALSE;
	}
	if (lf_captain_find_contract(self, contract->id) != NULL || contract->state != LF_SEA_CONTRACT_OFFERED) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That contract is taken already.");
		return FALSE;
	}
	if (contract->deadline != 0 && contract->deadline <= now_seconds(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That contract has run out.");
		return FALSE;
	}
	taken = lf_sea_contract_copy(contract);

	/* --- a delivery: the consignment into the ship lying here --- */
	if (taken->kind == LF_SEA_CONTRACT_DELIVER) {
		gdouble mass;
		guint id;

		id = lf_captain_get_trade_ship(self, taken->origin);
		ship = id != 0 ? lf_sea_find_ship(self->sea, id) : NULL;
		if (ship == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You need a ship of yours at %s's quay.",
			            taken->origin_name != NULL ? taken->origin_name : "this harbour");
			return FALSE;
		}
		mass = lf_sea_contract_get_mass(taken);
		if (room_in(self, ship) < mass) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The %s has no room for %.0f kg more.", ship->name,
			            mass);
			return FALSE;
		}
		ship->cargo += mass;
		taken->ship = ship->id;
	}
	taken->state = LF_SEA_CONTRACT_ACTIVE;
	taken->progress = 0;
	taken->visited = 0;
	taken->escort_x = taken->origin_x;
	taken->escort_z = taken->origin_z;
	/* active contracts first */
	g_ptr_array_insert(self->contracts, 0, g_steal_pointer(&taken));
	line = g_strdup_printf("Contract taken: %s.", contract->title != NULL ? contract->title : contract->id);
	lf_captain_say(self, line);
	lf_captain_emit_changed(self);
	return TRUE;
}

/* the contract ends: paid or failed; its consignment comes off */
/*
 * escort_ship:
 * The gaps unit: the naval ship that is the escorted merchantman of
 * @contract (her lane tag LF_NAVAL_ESCORT_PREFIX + the contract's id), or
 * NULL (naval combat off, or she is not at sea near the player).
 */
static LfNavalShip *
escort_ship(
	LfCaptain     *self,
	LfSeaContract *contract
){
	g_autofree gchar *tag = NULL;
	g_autoptr(GPtrArray) ships = NULL;
	LfNaval *naval;
	guint i;

	naval = self->session != NULL ? lf_naval_get_for_session(self->session) : NULL;
	if (naval == NULL || !lf_naval_is_enabled(naval) || contract->kind != LF_SEA_CONTRACT_ESCORT)
		return NULL;
	tag = g_strconcat(LF_NAVAL_ESCORT_PREFIX, contract->id, NULL);
	ships = lf_naval_get_ships(naval);
	for (i = 0; ships != NULL && i < ships->len; i++) {
		LfNavalShip *ns;

		ns = (LfNavalShip *)g_ptr_array_index(ships, i);
		if (g_strcmp0(ns->lane, tag) == 0)
			return ns;
	}
	return NULL;
}

gboolean
lf_captain_escort_at_sea(
	LfCaptain     *self,
	LfSeaContract *contract
){
	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	g_return_val_if_fail(contract != NULL, FALSE);
	return escort_ship(self, contract) != NULL;
}

/*
 * escort_step:
 * The gaps unit (U15.3's merchantman sailed a straight line and could not
 * be attacked): with naval combat on she is a real merchant of the sea,
 * spawned where the contract keeps her once the player is near: she sails
 * for her harbour with the wind (lf_naval_set_course()) while the player
 * keeps her company and waits at anchor when left behind; pirates and
 * privateers go for her, shots and rams hurt her, and when she goes down
 * the contract fails.  The contract keeps her place (escort-x, -z), so a
 * save or a long absence puts her back where she was.  Until she can be
 * spawned (the quay head is shallow) she makes her way as before.
 * Returns TRUE when it changed the contract.
 */
static gboolean
escort_step(
	LfCaptain     *self,
	LfSeaContract *contract,
	gboolean       have_point,
	gdouble        rx,
	gdouble        rz,
	gboolean      *out_done
){
	LfNavalShip *ns;
	LfNaval *naval;
	gdouble left;
	gboolean near;

	*out_done = FALSE;
	naval = lf_naval_get_for_session(self->session);
	ns = escort_ship(self, contract);
	near = have_point && metres(rx, rz, contract->escort_x, contract->escort_z) <= LF_CAPTAIN_ESCORT_REACH;
	if (ns == NULL && have_point && metres(rx, rz, contract->escort_x, contract->escort_z) <= ESCORT_SPAWN) {
		g_autoptr(GError) error = NULL;
		gdouble heading;
		guint id;

		heading = atan2(contract->destination_x - contract->escort_x,
		                -(contract->destination_z - contract->escort_z)) * 180.0 / G_PI;
		id = lf_naval_spawn_ship(naval, LF_NAVAL_FACTION_MERCHANT, LF_SHIP_CLASS_COG, contract->escort_x,
		                         contract->escort_z, heading, &error);
		ns = id != 0 ? lf_naval_find_ship(naval, id) : NULL;
		if (ns != NULL) {
			g_free(ns->lane);
			ns->lane = g_strconcat(LF_NAVAL_ESCORT_PREFIX, contract->id, NULL);
		}
	}
	if (ns == NULL)
		return FALSE;
	if (ns->state == LF_NAVAL_STATE_SUNK || ns->ship->state == LF_SHIP_STATE_WRECKED) {
		lf_captain_say(self, "The merchantman in your charge goes down.");
		lf_naval_clear_course(naval, ns->id);
		g_free(ns->lane);
		ns->lane = NULL;
		*out_done = TRUE;
		return TRUE;
	}
	contract->escort_x = ns->ship->world_x;
	contract->escort_z = ns->ship->world_z;
	left = metres(contract->escort_x, contract->escort_z, contract->destination_x, contract->destination_z);
	if (left <= ESCORT_ARRIVAL) {
		lf_sea_contract_set_arrived(contract);
		lf_captain_say(self, "The merchantman reaches her harbour safely.");
		(void)lf_naval_remove_ship(naval, ns->id);
		return TRUE;
	}
	(void)lf_naval_set_course(naval, ns->id, contract->destination_x, contract->destination_z, !near);
	return FALSE;
}

static void
finish(
	LfCaptain     *self,
	LfSeaContract *contract,
	gboolean       paid
){
	g_autofree gchar *line = NULL;
	LfNavalShip *escort;

	/* the gaps unit: an escort ended either way takes her off the sea */
	escort = escort_ship(self, contract);
	if (escort != NULL)
		(void)lf_naval_remove_ship(lf_naval_get_for_session(self->session), escort->id);

	if (contract->kind == LF_SEA_CONTRACT_DELIVER && contract->ship != 0)
		unload(lf_sea_find_ship(self->sea, contract->ship), lf_sea_contract_get_mass(contract));
	contract->state = paid ? LF_SEA_CONTRACT_DONE : LF_SEA_CONTRACT_FAILED;
	if (paid) {
		LfFactionTable *factions;
		LfHarbour *origin;

		earn(self, contract->reward);
		line = g_strdup_printf("Contract met: %s. You are paid %d gold.",
		                       contract->title != NULL ? contract->title : contract->id, contract->reward);
		/* the origin's kingdom thinks a little better of a reliable captain */
		factions = self->session != NULL ? lf_session_get_factions(self->session) : NULL;
		origin = lf_captain_resolve_harbour(self, contract->origin);
		if (factions != NULL && origin != NULL) {
			gint faction;

			faction = lf_faction_table_get_region_faction(factions, (gint)origin->region);
			if (faction >= 0)
				(void)lf_faction_table_change_reputation(factions, faction, 1, FALSE, "contract");
		}
	} else {
		line = g_strdup_printf("Contract failed: %s.", contract->title != NULL ? contract->title : contract->id);
	}
	lf_captain_say(self, line);
	g_signal_emit(self, signals[SIGNAL_CONTRACT_FINISHED], 0, contract);
}

/* active first, then the last finished ones */
static void
sort_contracts(LfCaptain *self)
{
	g_autoptr(GPtrArray) sorted = NULL;
	guint finished;
	guint pass;
	guint i;

	sorted = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_contract_unref);
	finished = 0;
	for (pass = 0; pass < 2; pass++) {
		for (i = 0; i < self->contracts->len; i++) {
			LfSeaContract *contract;
			gboolean active;

			contract = (LfSeaContract *)g_ptr_array_index(self->contracts, i);
			active = contract->state == LF_SEA_CONTRACT_ACTIVE;
			if ((pass == 0) != active)
				continue;
			if (!active && finished++ >= FINISHED_KEPT)
				continue;
			g_ptr_array_add(sorted, lf_sea_contract_ref(contract));
		}
	}
	g_ptr_array_unref(self->contracts);
	self->contracts = g_steal_pointer(&sorted);
}

gboolean
lf_captain_abandon_contract(
	LfCaptain    *self,
	const gchar  *id,
	GError      **error
){
	LfSeaContract *contract;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);

	contract = lf_captain_find_contract(self, id);
	if (contract == NULL || contract->state != LF_SEA_CONTRACT_ACTIVE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "No active contract '%s'.", id != NULL ? id : "");
		return FALSE;
	}
	finish(self, contract, FALSE);
	sort_contracts(self);
	lf_captain_emit_changed(self);
	return TRUE;
}

void
lf_captain_update_contracts(LfCaptain *self)
{
	gboolean changed;
	gboolean have_point;
	guint64 now;
	gdouble rx;
	gdouble rz;
	guint i;

	g_return_if_fail(LF_IS_CAPTAIN(self));

	if (self->contracts->len == 0 || self->sea == NULL)
		return;
	now = now_seconds(self);
	have_point = lf_captain_reference_point(self, &rx, &rz);
	changed = FALSE;
	for (i = 0; i < self->contracts->len; i++) {
		LfSeaContract *contract;
		gdouble x;
		gdouble z;

		contract = (LfSeaContract *)g_ptr_array_index(self->contracts, i);
		if (contract->state != LF_SEA_CONTRACT_ACTIVE)
			continue;

		/* --- the deadline --- */
		if (contract->deadline != 0 && now > contract->deadline) {
			finish(self, contract, FALSE);
			changed = TRUE;
			continue;
		}

		/* --- the objectives --- */
		if (!lf_sea_contract_is_met(contract)) {
			switch (contract->kind) {
			case LF_SEA_CONTRACT_DELIVER: {
				LfShip *ship;

				ship = lf_sea_find_ship(self->sea, contract->ship);
				if (ship == NULL || ship->state == LF_SHIP_STATE_WRECKED) {
					/* the ship and the consignment are lost */
					contract->ship = ship != NULL ? contract->ship : 0u;
					finish(self, contract, FALSE);
					changed = TRUE;
					continue;
				}
				if (metres(ship->world_x, ship->world_z, contract->destination_x, contract->destination_z) <=
				    LF_CAPTAIN_TURN_IN_REACH) {
					lf_sea_contract_set_arrived(contract);
					changed = TRUE;
				}
				break;
			}
			case LF_SEA_CONTRACT_ESCORT: {
				gdouble left;
				gdouble step;
				gboolean lost;

				/* the gaps unit: a real merchant of the sea with naval combat on */
				if (escort_step(self, contract, have_point, rx, rz, &lost)) {
					changed = TRUE;
					if (lost) {
						finish(self, contract, FALSE);
						continue;
					}
					break;
				}
				if (escort_ship(self, contract) != NULL)
					break;
				if (!have_point || metres(rx, rz, contract->escort_x, contract->escort_z) > LF_CAPTAIN_ESCORT_REACH)
					break;
				/* she sails on while the player keeps her company */
				left = metres(contract->escort_x, contract->escort_z, contract->destination_x,
				              contract->destination_z);
				step = MIN(ESCORT_SPEED * self->last_delta, left);
				if (left > 0.01) {
					contract->escort_x += (contract->destination_x - contract->escort_x) / left * step;
					contract->escort_z += (contract->destination_z - contract->escort_z) / left * step;
				}
				if (left - step <= ESCORT_ARRIVAL) {
					lf_sea_contract_set_arrived(contract);
					lf_captain_say(self, "The merchantman reaches her harbour safely.");
					changed = TRUE;
				}
				break;
			}
			case LF_SEA_CONTRACT_SURVEY: {
				guint p;

				for (p = 0; have_point && p < contract->n_points; p++) {
					g_autofree gchar *line = NULL;

					if ((contract->visited & (1u << p)) != 0 ||
					    metres(rx, rz, contract->points[p * 2], contract->points[p * 2 + 1]) > LF_CAPTAIN_SURVEY_REACH)
						continue;
					contract->visited |= 1u << p;
					contract->progress++;
					line = g_strdup_printf("You sound the point: %.0f metres of water (%u of %u).",
					                       lf_sea_get_depth(self->sea, contract->points[p * 2],
					                                        contract->points[p * 2 + 1]),
					                       contract->progress, contract->n_points);
					lf_captain_say(self, line);
					changed = TRUE;
				}
				break;
			}
			case LF_SEA_CONTRACT_HUNT:
			default:
				break;
			}
		}

		/* --- met: paid at the return point --- */
		if (lf_sea_contract_is_met(contract) && have_point) {
			lf_sea_contract_get_return_point(contract, &x, &z);
			if (metres(rx, rz, x, z) <= LF_CAPTAIN_TURN_IN_REACH) {
				finish(self, contract, TRUE);
				changed = TRUE;
			}
		}
	}
	if (changed) {
		sort_contracts(self);
		lf_captain_emit_changed(self);
	}
}

gchar *
lf_captain_describe_objective(LfCaptain *self)
{
	LfSeaContract *contract;
	const gchar *what;
	g_autofree gchar *head = NULL;
	gdouble rx;
	gdouble rz;
	gdouble tx;
	gdouble tz;
	gdouble days;
	guint i;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);

	if (!lf_captain_is_enabled(self, "sea-captain") || !lf_captain_reference_point(self, &rx, &rz))
		return NULL;
	contract = NULL;
	for (i = 0; i < self->contracts->len && contract == NULL; i++) {
		if (((LfSeaContract *)g_ptr_array_index(self->contracts, i))->state == LF_SEA_CONTRACT_ACTIVE)
			contract = (LfSeaContract *)g_ptr_array_index(self->contracts, i);
	}
	if (contract == NULL)
		return NULL;

	/* --- where to next --- */
	what = contract->title != NULL ? contract->title : contract->id;
	lf_sea_contract_get_return_point(contract, &tx, &tz);
	if (!lf_sea_contract_is_met(contract)) {
		if (contract->kind == LF_SEA_CONTRACT_ESCORT) {
			tx = contract->escort_x;
			tz = contract->escort_z;
			head = g_strdup_printf("%s: the merchantman", what);
		} else if (contract->kind == LF_SEA_CONTRACT_SURVEY) {
			guint p;

			for (p = 0; p < contract->n_points; p++) {
				if ((contract->visited & (1u << p)) == 0) {
					tx = contract->points[p * 2];
					tz = contract->points[p * 2 + 1];
					break;
				}
			}
			head = g_strdup_printf("%s: point %u of %u", what, contract->progress + 1u, contract->n_points);
		} else if (contract->kind == LF_SEA_CONTRACT_HUNT) {
			head = g_strdup_printf("%s: %u of %u sunk", what, contract->progress, contract->target);
		}
	} else {
		head = g_strdup_printf("%s: collect your pay", what);
	}
	if (head == NULL)
		head = g_strdup(what);
	days = contract->deadline > now_seconds(self) ?
	       (gdouble)(contract->deadline - now_seconds(self)) / (gdouble)LF_SEA_CONTRACT_DAY : 0.0;
	if (contract->kind == LF_SEA_CONTRACT_HUNT && !lf_sea_contract_is_met(contract))
		return g_strdup_printf("%s, %.1f days left", head, days);
	return g_strdup_printf("%s, %.1f km %s, %.1f days left", head, metres(rx, rz, tx, tz) / 1000.0,
	                       compass_of(atan2(tx - rx, tz - rz) * 180.0 / G_PI), days);
}

/* ================================================================== */
/* Letters of marque and the objective sources                        */
/* ================================================================== */

static LfFactionTable *
factions_of(LfCaptain *self)
{
	return self->session != NULL ? lf_session_get_factions(self->session) : NULL;
}

static gint
kingdom_of(
	LfCaptain *self,
	gint       region
){
	LfFactionTable *factions;

	factions = factions_of(self);
	if (factions == NULL || region < 0)
		return -1;
	return lf_faction_table_get_region_faction(factions, region);
}

gboolean
lf_captain_has_letter(
	LfCaptain *self,
	gint       region
){
	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	return g_hash_table_contains(self->letters, GINT_TO_POINTER(region + 1));
}

static gint
compare_ints(
	gconstpointer a,
	gconstpointer b
){
	return *(const gint *)a - *(const gint *)b;
}

GArray *
lf_captain_get_letters(LfCaptain *self)
{
	GHashTableIter iter;
	gpointer key;
	GArray *out;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);

	out = g_array_new(FALSE, FALSE, sizeof(gint));
	g_hash_table_iter_init(&iter, self->letters);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		gint region;

		region = GPOINTER_TO_INT(key) - 1;
		g_array_append_val(out, region);
	}
	g_array_sort(out, compare_ints);
	return out;
}

gint
lf_captain_get_letter_price(
	LfCaptain *self,
	gint       region
){
	LfFactionTable *factions;
	gint kingdom;
	gint standing;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), LETTER_PRICE);

	factions = factions_of(self);
	kingdom = kingdom_of(self, region);
	standing = factions != NULL && kingdom >= 0 ? lf_faction_table_get_reputation(factions, kingdom) : 0;
	return MAX(LETTER_PRICE_MIN, LETTER_PRICE - 10 * MAX(standing, 0));
}

gboolean
lf_captain_grant_letter(
	LfCaptain  *self,
	gint        region,
	GError    **error
){
	g_autofree gchar *line = NULL;
	LfFactionTable *factions;
	gint kingdom;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);

	kingdom = kingdom_of(self, region);
	if (kingdom < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "Region %d has no kingdom to license you.", region);
		return FALSE;
	}
	if (lf_captain_has_letter(self, region)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You hold that letter of marque already.");
		return FALSE;
	}
	factions = factions_of(self);
	if (lf_faction_table_get_reputation(factions, kingdom) < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s will not license you.",
		            lf_faction_table_get_name(factions, kingdom));
		return FALSE;
	}
	g_hash_table_add(self->letters, GINT_TO_POINTER(region + 1));
	line = g_strdup_printf("You hold a letter of marque of %s: its enemies' ships are your lawful prizes.",
	                       lf_faction_table_get_name(factions, kingdom));
	lf_captain_say(self, line);
	lf_captain_emit_changed(self);
	return TRUE;
}

gboolean
lf_captain_revoke_letter(
	LfCaptain *self,
	gint       region
){
	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);

	if (!g_hash_table_remove(self->letters, GINT_TO_POINTER(region + 1)))
		return FALSE;
	lf_captain_emit_changed(self);
	return TRUE;
}

LfMarqueVerdict
lf_captain_judge_attack(
	LfCaptain   *self,
	LfSeaVessel  vessel,
	gint         region
){
	g_autoptr(GArray) letters = NULL;
	LfFactionTable *factions;
	gint target;
	guint i;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), LF_MARQUE_PIRACY);

	if (vessel == LF_SEA_VESSEL_PIRATE)
		return LF_MARQUE_FAIR_GAME;
	factions = factions_of(self);
	target = kingdom_of(self, region);
	if (factions == NULL || target < 0)
		return LF_MARQUE_PIRACY;
	letters = lf_captain_get_letters(self);
	for (i = 0; i < letters->len; i++) {
		gint issuer;

		issuer = kingdom_of(self, g_array_index(letters, gint, i));
		if (issuer < 0 || issuer == target)
			continue;
		if (lf_faction_table_is_enemy(factions, issuer, target) || lf_faction_table_is_enemy(factions, target, issuer))
			return LF_MARQUE_LICENSED;
	}
	return LF_MARQUE_PIRACY;
}

LfMarqueVerdict
lf_captain_notify_ship_attacked(
	LfCaptain   *self,
	LfSeaVessel  vessel,
	gint         region,
	gdouble      world_x,
	gdouble      world_z,
	gboolean     by_player
){
	g_autoptr(GArray) letters = NULL;
	LfFactionTable *factions;
	LfMarqueVerdict verdict;
	gint target;
	guint i;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), LF_MARQUE_FAIR_GAME);

	(void)world_x;
	(void)world_z;
	if (!by_player)
		return LF_MARQUE_FAIR_GAME;
	verdict = lf_captain_judge_attack(self, vessel, region);
	factions = factions_of(self);
	target = kingdom_of(self, region);
	if (factions == NULL)
		return verdict;
	switch (verdict) {
	case LF_MARQUE_LICENSED:
		/* privateering: the issuers are pleased, her kingdom is not */
		letters = lf_captain_get_letters(self);
		for (i = 0; i < letters->len; i++) {
			gint issuer;

			issuer = kingdom_of(self, g_array_index(letters, gint, i));
			if (issuer >= 0 && issuer != target &&
			    (lf_faction_table_is_enemy(factions, issuer, target) ||
			     lf_faction_table_is_enemy(factions, target, issuer)))
				(void)lf_faction_table_change_reputation(factions, issuer, 2, FALSE, "marque");
		}
		if (target >= 0)
			(void)lf_faction_table_change_reputation(factions, target, -3, FALSE, "marque");
		break;
	case LF_MARQUE_PIRACY:
		/* piracy: a crime in her kingdom's waters */
		if (region >= 0)
			(void)lf_faction_table_change_legal_reputation(factions, region, -5, "piracy");
		if (target >= 0)
			(void)lf_faction_table_change_reputation(factions, target, -5, FALSE, "piracy");
		lf_captain_say(self, "Piracy! No letter of marque covers that ship.");
		break;
	case LF_MARQUE_FAIR_GAME:
	default:
		break;
	}
	return verdict;
}

void
lf_captain_notify_ship_sunk(
	LfCaptain   *self,
	LfSeaVessel  vessel,
	gint         region,
	gdouble      world_x,
	gdouble      world_z,
	gboolean     by_player
){
	gboolean changed;
	guint i;

	g_return_if_fail(LF_IS_CAPTAIN(self));

	if (!by_player)
		return;
	(void)lf_captain_notify_ship_attacked(self, vessel, region, world_x, world_z, TRUE);
	if (vessel != LF_SEA_VESSEL_PIRATE)
		return;
	changed = FALSE;
	for (i = 0; i < self->contracts->len; i++) {
		LfSeaContract *contract;

		contract = (LfSeaContract *)g_ptr_array_index(self->contracts, i);
		if (contract->state != LF_SEA_CONTRACT_ACTIVE || contract->kind != LF_SEA_CONTRACT_HUNT ||
		    contract->progress >= contract->target)
			continue;
		contract->progress++;
		changed = TRUE;
	}
	if (changed)
		lf_captain_emit_changed(self);
}

static void
on_source_attacked(
	LfSeaObjectiveSource *source,
	LfSeaVessel           vessel,
	gint                  region,
	gdouble               world_x,
	gdouble               world_z,
	gboolean              by_player,
	gpointer              user_data
){
	(void)source;
	/* a source's fights matter only with Captain's Sea on (U15.4: with
	 * sea.combat alone an attack is not judged) */
	if (!lf_captain_is_enabled(LF_CAPTAIN(user_data), "sea-captain"))
		return;
	(void)lf_captain_notify_ship_attacked(LF_CAPTAIN(user_data), vessel, region, world_x, world_z, by_player);
}

static void
on_source_sunk(
	LfSeaObjectiveSource *source,
	LfSeaVessel           vessel,
	gint                  region,
	gdouble               world_x,
	gdouble               world_z,
	gboolean              by_player,
	gpointer              user_data
){
	(void)source;
	if (!lf_captain_is_enabled(LF_CAPTAIN(user_data), "sea-captain"))
		return;
	lf_captain_notify_ship_sunk(LF_CAPTAIN(user_data), vessel, region, world_x, world_z, by_player);
}

static void
source_free(gpointer data)
{
	LfCaptainSource *entry;
	GObject *source;

	entry = (LfCaptainSource *)data;
	source = (GObject *)g_weak_ref_get(&entry->source);
	if (source != NULL) {
		g_clear_signal_handler(&entry->sunk_id, source);
		g_clear_signal_handler(&entry->attacked_id, source);
		g_object_unref(source);
	}
	g_weak_ref_clear(&entry->source);
	g_free(entry);
}

void
lf_captain_add_objective_source(
	LfCaptain            *self,
	LfSeaObjectiveSource *source
){
	LfCaptainSource *entry;
	guint i;

	g_return_if_fail(LF_IS_CAPTAIN(self));
	g_return_if_fail(LF_IS_SEA_OBJECTIVE_SOURCE(source));

	for (i = 0; i < self->sources->len; i++) {
		g_autoptr(GObject) known = NULL;

		known = (GObject *)g_weak_ref_get(&((LfCaptainSource *)g_ptr_array_index(self->sources, i))->source);
		if (known == (GObject *)source)
			return;
	}
	entry = g_new0(LfCaptainSource, 1);
	g_weak_ref_init(&entry->source, source);
	entry->sunk_id = g_signal_connect(source, "ship-sunk", G_CALLBACK(on_source_sunk), self);
	entry->attacked_id = g_signal_connect(source, "ship-attacked", G_CALLBACK(on_source_attacked), self);
	g_ptr_array_add(self->sources, entry);
}

void
lf_captain_remove_objective_source(
	LfCaptain            *self,
	LfSeaObjectiveSource *source
){
	guint i;

	g_return_if_fail(LF_IS_CAPTAIN(self));

	for (i = 0; i < self->sources->len; i++) {
		g_autoptr(GObject) known = NULL;

		known = (GObject *)g_weak_ref_get(&((LfCaptainSource *)g_ptr_array_index(self->sources, i))->source);
		if (known == (GObject *)source || known == NULL) {
			g_clear_object(&known);
			g_ptr_array_remove_index(self->sources, i);
			i--;
		}
	}
}

/* ================================================================== */
/* Charts                                                             */
/* ================================================================== */

gboolean
lf_captain_knows_chart(
	LfCaptain *self,
	gint       area
){
	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	return g_hash_table_contains(self->charts, GINT_TO_POINTER(area + 1));
}

/* the area's reefs, wrecks and holes (cached) */
static GPtrArray *
area_features(
	LfCaptain *self,
	gint       area
){
	GPtrArray *features;
	LfSeabed *seabed;

	features = (GPtrArray *)g_hash_table_lookup(self->chart_cache, GINT_TO_POINTER(area + 1));
	if (features != NULL)
		return features;
	seabed = self->sea != NULL ? lf_sea_get_seabed(self->sea) : NULL;
	if (seabed == NULL)
		return NULL;
	features = lf_sea_chart_scan_area(seabed, area);
	g_hash_table_insert(self->chart_cache, GINT_TO_POINTER(area + 1), features);
	return features;
}

GPtrArray *
lf_captain_get_chart_features(
	LfCaptain *self,
	gint       area
){
	g_autoptr(GPtrArray) harbours = NULL;
	GPtrArray *features;
	GPtrArray *out;
	GHashTableIter iter;
	gpointer value;
	guint i;
	guint j;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_feature_unref);
	features = area >= 0 && area < LF_SEA_CHART_AREA_COUNT ? area_features(self, area) : NULL;
	for (i = 0; features != NULL && i < features->len; i++)
		g_ptr_array_add(out, lf_sea_feature_ref((LfSeaFeature *)g_ptr_array_index(features, i)));
	if (self->sea == NULL || self->sea->harbours == NULL)
		return out;

	/* --- the lanes: each harbour of the area to its nearest neighbour --- */
	harbours = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->sea->harbours);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		LfHarbour *harbour;

		harbour = (LfHarbour *)value;
		if (lf_sea_chart_area_for_pixel(harbour->map_x, harbour->map_y) == area)
			g_ptr_array_add(harbours, harbour);
	}
	for (i = 0; i < harbours->len; i++) {
		g_autofree gchar *id = NULL;
		g_autofree gchar *name = NULL;
		LfHarbour *a;
		LfHarbour *b;
		LfHarbour *first;
		LfHarbour *second;
		LfSeaFeature *lane;
		gdouble best;

		a = (LfHarbour *)g_ptr_array_index(harbours, i);
		b = NULL;
		best = G_MAXDOUBLE;
		for (j = 0; j < harbours->len; j++) {
			LfHarbour *other;
			gdouble d;

			other = (LfHarbour *)g_ptr_array_index(harbours, j);
			if (other == a)
				continue;
			d = metres(a->quay[2], a->quay[3], other->quay[2], other->quay[3]);
			if (d < best) {
				best = d;
				b = other;
			}
		}
		if (b == NULL)
			continue;
		first = strcmp(a->id, b->id) < 0 ? a : b;
		second = first == a ? b : a;
		id = g_strdup_printf("lane:%s>%s", first->id, second->id);
		for (j = 0; j < out->len; j++) {
			if (strcmp(((LfSeaFeature *)g_ptr_array_index(out, j))->id, id) == 0)
				break;
		}
		if (j < out->len)
			continue;
		name = g_strdup_printf("the lane from %s to %s", first->name, second->name);
		lane = lf_sea_feature_new(LF_SEA_FEATURE_LANE, id, name);
		lane->area = area;
		lane->map_x = first->map_x;
		lane->map_y = first->map_y;
		lane->world_x = first->quay[2];
		lane->world_z = first->quay[3];
		lane->end_x = second->quay[2];
		lane->end_z = second->quay[3];
		lane->depth = lf_sea_get_depth(self->sea, (lane->world_x + lane->end_x) * 0.5,
		                               (lane->world_z + lane->end_z) * 0.5);
		g_ptr_array_add(out, lane);
	}
	return out;
}

gint
lf_captain_get_chart_price(
	LfCaptain *self,
	gint       area
){
	GPtrArray *features;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), 0);

	features = area >= 0 && area < LF_SEA_CHART_AREA_COUNT ? area_features(self, area) : NULL;
	return 200 + 40 * (gint)(features != NULL ? features->len : 0u);
}

/* the map's markers: every charted or found feature */
static void
map_source(
	LfMapModel *model,
	LfSession  *session,
	gpointer    user_data
){
	g_autoptr(GPtrArray) known = NULL;
	LfCaptain *self;
	guint i;

	(void)session;
	self = LF_CAPTAIN(user_data);
	if (!lf_captain_is_enabled(self, "sea-captain"))
		return;
	known = lf_captain_get_known_features(self);
	for (i = 0; i < known->len; i++) {
		g_autoptr(LfMapMarker) marker = NULL;
		LfSeaFeature *feature;

		feature = (LfSeaFeature *)g_ptr_array_index(known, i);
		marker = lf_map_marker_new(LF_MAP_MARKER_CUSTOM, feature->name);
		/* a lane is marked at its middle */
		lf_map_marker_set_map_point(marker, (feature->world_x + feature->end_x) * 0.5 / LF_WORLD_MAP_TERRAIN_DIM,
		                            (gdouble)LF_MAP_PIXEL_HEIGHT -
		                            (feature->world_z + feature->end_z) * 0.5 / LF_WORLD_MAP_TERRAIN_DIM);
		lf_map_model_add_marker(model, marker);
	}
}

static void
ensure_map_source(LfCaptain *self)
{
	LfMapModel *model;

	model = (LfMapModel *)g_weak_ref_get(&self->map_model);
	if (model != NULL) {
		g_object_unref(model);
		return;
	}
	if (self->session == NULL)
		return;
	model = lf_map_model_attach(self->session);
	lf_map_model_add_source(model, CAPTAIN_HOOK_OWNER, map_source, self, NULL);
	g_weak_ref_set(&self->map_model, model);
}

gboolean
lf_captain_reveal_chart(
	LfCaptain  *self,
	gint        area,
	GError    **error
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *line = NULL;
	GPtrArray *features;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);

	if (area < 0 || area >= LF_SEA_CHART_AREA_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "No chart covers area %d.", area);
		return FALSE;
	}
	if (lf_captain_knows_chart(self, area)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You have that chart already.");
		return FALSE;
	}
	g_hash_table_add(self->charts, GINT_TO_POINTER(area + 1));
	ensure_map_source(self);
	features = area_features(self, area);
	name = lf_sea_chart_area_get_name(area);
	line = g_strdup_printf("%s: %u marks of reefs, wrecks and holes.", name, features != NULL ? features->len : 0u);
	lf_captain_say(self, line);
	lf_captain_emit_changed(self);
	return TRUE;
}

GPtrArray *
lf_captain_get_known_features(LfCaptain *self)
{
	g_autoptr(GList) areas = NULL;
	g_autoptr(GHashTable) seen = NULL;
	GHashTableIter iter;
	gpointer value;
	GPtrArray *out;
	GList *l;
	guint i;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_feature_unref);
	seen = g_hash_table_new(g_str_hash, g_str_equal);
	areas = g_list_sort(g_hash_table_get_keys(self->charts), (GCompareFunc)compare_ints);
	for (l = areas; l != NULL; l = l->next) {
		g_autoptr(GPtrArray) features = NULL;

		features = lf_captain_get_chart_features(self, GPOINTER_TO_INT(l->data) - 1);
		for (i = 0; i < features->len; i++) {
			LfSeaFeature *feature;

			feature = (LfSeaFeature *)g_ptr_array_index(features, i);
			if (g_hash_table_contains(seen, feature->id))
				continue;
			g_ptr_array_add(out, lf_sea_feature_ref(feature));
			g_hash_table_add(seen, feature->id);
		}
	}
	g_hash_table_iter_init(&iter, self->found);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		LfSeaFeature *feature;

		feature = (LfSeaFeature *)value;
		if (!g_hash_table_contains(seen, feature->id)) {
			g_ptr_array_add(out, lf_sea_feature_ref(feature));
			g_hash_table_add(seen, feature->id);
		}
	}
	return out;
}

/* ================================================================== */
/* Trade                                                              */
/* ================================================================== */

guint
lf_captain_get_trade_ship(
	LfCaptain   *self,
	const gchar *harbour_id
){
	g_autoptr(GPtrArray) ships = NULL;
	LfHarbour *harbour;
	LfShip *helm;
	guint i;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), 0u);

	if (self->sea == NULL || harbour_id == NULL)
		return 0u;
	ships = lf_sea_get_ships(self->sea);
	for (i = 0; i < ships->len; i++) {
		LfShip *ship;

		ship = (LfShip *)g_ptr_array_index(ships, i);
		if (ship->state == LF_SHIP_STATE_BERTHED && ship->harbour != NULL && strcmp(ship->harbour, harbour_id) == 0)
			return ship->id;
	}
	harbour = lf_captain_resolve_harbour(self, harbour_id);
	helm = lf_sea_get_helm_ship(self->sea) != 0 ? lf_sea_find_ship(self->sea, lf_sea_get_helm_ship(self->sea)) :
	       NULL;
	if (harbour != NULL && helm != NULL &&
	    metres(helm->world_x, helm->world_z, harbour->quay[2], harbour->quay[3]) <= LF_CAPTAIN_TURN_IN_REACH)
		return helm->id;
	return 0u;
}

static guint *
hold_of(
	LfCaptain *self,
	guint      ship,
	gboolean   create
){
	guint *hold;

	hold = (guint *)g_hash_table_lookup(self->holds, GUINT_TO_POINTER(ship));
	if (hold == NULL && create) {
		hold = g_new0(guint, LF_SEA_GOOD_COUNT);
		g_hash_table_insert(self->holds, GUINT_TO_POINTER(ship), hold);
	}
	return hold;
}

guint
lf_captain_get_hold(
	LfCaptain *self,
	guint      ship,
	LfSeaGood  good
){
	guint *hold;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), 0u);
	g_return_val_if_fail((guint)good < LF_SEA_GOOD_COUNT, 0u);

	hold = hold_of(self, ship, FALSE);
	return hold != NULL ? hold[good] : 0u;
}

gdouble
lf_captain_get_hold_mass(
	LfCaptain *self,
	guint      ship
){
	guint *hold;
	gdouble mass;
	guint g;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), 0.0);

	mass = consignments_of(self, ship);
	hold = hold_of(self, ship, FALSE);
	for (g = 0; hold != NULL && g < LF_SEA_GOOD_COUNT; g++)
		mass += (gdouble)hold[g] * lf_sea_good_get_mass((LfSeaGood)g);
	return mass;
}

/* the ship to trade with at the harbour, or an error */
static LfShip *
trade_ship(
	LfCaptain    *self,
	LfHarbour    *harbour,
	GError      **error
){
	LfShip *ship;
	guint id;

	if (!lf_captain_is_enabled(self, "sea-captain")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Captain's Sea is off (sea.captain in the options).");
		return NULL;
	}
	if (harbour == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no harbour here.");
		return NULL;
	}
	id = lf_captain_get_trade_ship(self, harbour->id);
	ship = id != 0 ? lf_sea_find_ship(self->sea, id) : NULL;
	if (ship == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "No ship of yours lies at %s's quay.", harbour->name);
	return ship;
}

gboolean
lf_captain_buy_goods(
	LfCaptain    *self,
	const gchar  *harbour_id,
	LfSeaGood     good,
	guint         units,
	GError      **error
){
	g_autofree gchar *line = NULL;
	LfHarbour *harbour;
	LfShip *ship;
	gdouble mass;
	gint price;
	guint64 day;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	g_return_val_if_fail((guint)good < LF_SEA_GOOD_COUNT, FALSE);

	harbour = harbour_here(self, harbour_id);
	ship = trade_ship(self, harbour, error);
	if (ship == NULL)
		return FALSE;
	if (units == 0 || units > 1000u) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "Buy 1 to 1000 units.");
		return FALSE;
	}
	mass = (gdouble)units * lf_sea_good_get_mass(good);
	if (room_in(self, ship) < mass) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The %s has no room for %.0f kg more.", ship->name, mass);
		return FALSE;
	}
	day = lf_captain_get_day(self);
	price = lf_sea_market_quote(self->market, harbour->id, good, -(gint)units, day);
	if (!pay(self, price, error))
		return FALSE;
	lf_sea_market_record(self->market, harbour->id, good, -(gint)units, day);
	hold_of(self, ship->id, TRUE)[good] += units;
	ship->cargo += mass;
	line = g_strdup_printf("You load %u units of %s into the %s for %d gold.", units, lf_sea_good_get_name(good),
	                       ship->name, price);
	lf_captain_say(self, line);
	lf_captain_emit_changed(self);
	return TRUE;
}

gboolean
lf_captain_sell_goods(
	LfCaptain    *self,
	const gchar  *harbour_id,
	LfSeaGood     good,
	guint         units,
	GError      **error
){
	g_autofree gchar *line = NULL;
	LfHarbour *harbour;
	LfShip *ship;
	guint *hold;
	gint price;
	guint64 day;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	g_return_val_if_fail((guint)good < LF_SEA_GOOD_COUNT, FALSE);

	harbour = harbour_here(self, harbour_id);
	ship = trade_ship(self, harbour, error);
	if (ship == NULL)
		return FALSE;
	hold = hold_of(self, ship->id, FALSE);
	if (units == 0 || hold == NULL || hold[good] < units) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The %s does not carry %u units of %s.", ship->name,
		            units, lf_sea_good_get_name(good));
		return FALSE;
	}
	day = lf_captain_get_day(self);
	price = lf_sea_market_quote(self->market, harbour->id, good, (gint)units, day);
	lf_sea_market_record(self->market, harbour->id, good, (gint)units, day);
	hold[good] -= units;
	unload(ship, (gdouble)units * lf_sea_good_get_mass(good));
	earn(self, price);
	line = g_strdup_printf("You sell %u units of %s for %d gold.", units, lf_sea_good_get_name(good), price);
	lf_captain_say(self, line);
	lf_captain_emit_changed(self);
	return TRUE;
}

/* ================================================================== */
/* The harbourmaster's window                                         */
/* ================================================================== */

static LfCaptainOffer *
offer_new(
	LfCaptainOfferAction  action,
	gchar                *label,
	gint                  price,
	gboolean              available
){
	LfCaptainOffer *offer;

	offer = g_new0(LfCaptainOffer, 1);
	offer->ref_count = 1;
	offer->action = action;
	offer->label = label;
	offer->price = price;
	offer->available = available;
	offer->region = -1;
	offer->area = -1;
	return offer;
}

GPtrArray *
lf_captain_get_offers(
	LfCaptain   *self,
	const gchar *harbour_id
){
	static const gint around[][2] = { { 0, 0 }, { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
	g_autoptr(GPtrArray) board = NULL;
	LfHarbour *harbour;
	LfShip *ship;
	GPtrArray *offers;
	guint64 day;
	gint gold;
	gint area;
	guint i;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);

	offers = g_ptr_array_new_with_free_func((GDestroyNotify)lf_captain_offer_unref);
	harbour = lf_captain_is_enabled(self, "sea-captain") ? harbour_here(self, harbour_id) : NULL;
	if (harbour == NULL)
		return offers;
	gold = gold_of(self);
	ship = lf_captain_get_trade_ship(self, harbour->id) != 0 ?
	       lf_sea_find_ship(self->sea, lf_captain_get_trade_ship(self, harbour->id)) : NULL;

	/* --- the board --- */
	board = lf_captain_get_board(self, harbour->id);
	for (i = 0; i < board->len; i++) {
		LfSeaContract *contract;
		LfCaptainOffer *offer;
		gboolean ok;

		contract = (LfSeaContract *)g_ptr_array_index(board, i);
		ok = contract->kind != LF_SEA_CONTRACT_DELIVER ||
		     (ship != NULL && room_in(self, ship) >= lf_sea_contract_get_mass(contract));
		offer = offer_new(LF_CAPTAIN_OFFER_CONTRACT, g_strdup_printf("%s (%d gold)", contract->title, contract->reward),
		                  0, ok);
		offer->contract = g_strdup(contract->id);
		g_ptr_array_add(offers, offer);
	}

	/* --- the kingdom's letter of marque --- */
	if (kingdom_of(self, (gint)harbour->region) >= 0 && !lf_captain_has_letter(self, (gint)harbour->region)) {
		LfCaptainOffer *offer;
		gint price;

		price = lf_captain_get_letter_price(self, (gint)harbour->region);
		offer = offer_new(LF_CAPTAIN_OFFER_LETTER,
		                  g_strdup_printf("A letter of marque of %s (%d gold)",
		                                  lf_faction_table_get_name(factions_of(self),
		                                                            kingdom_of(self, (gint)harbour->region)),
		                                  price),
		                  price, gold >= price &&
		                  lf_faction_table_get_reputation(factions_of(self), kingdom_of(self, (gint)harbour->region)) >= 0);
		offer->region = (gint)harbour->region;
		g_ptr_array_add(offers, offer);
	}

	/* --- the charts of these waters --- */
	for (i = 0; i < G_N_ELEMENTS(around); i++) {
		g_autofree gchar *name = NULL;
		LfCaptainOffer *offer;
		gint price;
		gint ax;
		gint ay;

		ax = harbour->map_x / LF_SEA_CHART_AREA_SIZE + around[i][0];
		ay = harbour->map_y / LF_SEA_CHART_AREA_SIZE + around[i][1];
		if (ax < 0 || ay < 0 || ax >= LF_SEA_CHART_AREAS_X || ay >= LF_SEA_CHART_AREAS_Y)
			continue;
		area = ay * LF_SEA_CHART_AREAS_X + ax;
		if (lf_captain_knows_chart(self, area))
			continue;
		/* a chart of dry land is not sold */
		if (i > 0 && (area_features(self, area) == NULL || area_features(self, area)->len == 0))
			continue;
		price = lf_captain_get_chart_price(self, area);
		name = lf_sea_chart_area_get_name(area);
		offer = offer_new(LF_CAPTAIN_OFFER_CHART, g_strdup_printf("%s (%d gold)", name, price), price, gold >= price);
		offer->area = area;
		g_ptr_array_add(offers, offer);
	}

	/* --- the market --- */
	day = lf_captain_get_day(self);
	for (i = 0; i < LF_SEA_GOOD_COUNT; i++) {
		LfCaptainOffer *offer;
		gint buy;
		gint sell;
		guint have;

		buy = lf_sea_market_get_buy_price(self->market, harbour->id, (LfSeaGood)i, day);
		sell = lf_sea_market_get_sell_price(self->market, harbour->id, (LfSeaGood)i, day);
		have = ship != NULL ? lf_captain_get_hold(self, ship->id, (LfSeaGood)i) : 0u;
		offer = offer_new(LF_CAPTAIN_OFFER_BUY,
		                  g_strdup_printf("Buy %s: %d gold (%u aboard)", lf_sea_good_get_name((LfSeaGood)i), buy, have),
		                  buy, ship != NULL && gold >= buy && room_in(self, ship) >= lf_sea_good_get_mass((LfSeaGood)i));
		offer->good = (LfSeaGood)i;
		g_ptr_array_add(offers, offer);
		offer = offer_new(LF_CAPTAIN_OFFER_SELL,
		                  g_strdup_printf("Sell %s: %d gold", lf_sea_good_get_name((LfSeaGood)i), sell), -sell,
		                  have > 0);
		offer->good = (LfSeaGood)i;
		g_ptr_array_add(offers, offer);
	}
	return offers;
}

gboolean
lf_captain_take_offer(
	LfCaptain    *self,
	const gchar  *harbour_id,
	guint         index,
	GError      **error
){
	g_autoptr(GPtrArray) offers = NULL;
	LfCaptainOffer *offer;
	LfHarbour *harbour;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);

	harbour = lf_captain_is_enabled(self, "sea-captain") ? harbour_here(self, harbour_id) : NULL;
	offers = lf_captain_get_offers(self, harbour != NULL ? harbour->id : harbour_id);
	if (index >= offers->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "No such line at the harbourmaster's.");
		return FALSE;
	}
	offer = (LfCaptainOffer *)g_ptr_array_index(offers, index);
	switch (offer->action) {
	case LF_CAPTAIN_OFFER_CONTRACT: {
		g_autoptr(GPtrArray) board = NULL;
		guint i;

		board = lf_captain_get_board(self, harbour->id);
		for (i = 0; i < board->len; i++) {
			LfSeaContract *contract;

			contract = (LfSeaContract *)g_ptr_array_index(board, i);
			if (strcmp(contract->id, offer->contract) == 0)
				return lf_captain_accept_contract(self, contract, error);
		}
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "That contract is gone from the board.");
		return FALSE;
	}
	case LF_CAPTAIN_OFFER_LETTER:
		if (!offer->available) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            gold_of(self) < offer->price ? "You do not have enough gold." : "The kingdom will not license you.");
			return FALSE;
		}
		if (!pay(self, offer->price, error))
			return FALSE;
		return lf_captain_grant_letter(self, offer->region, error);
	case LF_CAPTAIN_OFFER_CHART:
		if (!pay(self, offer->price, error))
			return FALSE;
		return lf_captain_reveal_chart(self, offer->area, error);
	case LF_CAPTAIN_OFFER_BUY:
		return lf_captain_buy_goods(self, harbour->id, offer->good, 1u, error);
	case LF_CAPTAIN_OFFER_SELL:
	default:
		return lf_captain_sell_goods(self, harbour->id, offer->good, 1u, error);
	}
}

/* ================================================================== */
/* Saves                                                              */
/* ================================================================== */

/* qsort over gchar * */
static int
compare_strings(
	const void *a,
	const void *b
){
	return strcmp(*(gchar * const *)a, *(gchar * const *)b);
}

GVariant *
lf_captain_save_state(LfCaptain *self)
{
	g_autoptr(GArray) letters = NULL;
	g_autoptr(GList) keys = NULL;
	g_autofree gchar **islands = NULL;
	GVariantBuilder contracts;
	GVariantBuilder charts;
	GVariantBuilder found;
	GVariantBuilder holds;
	GVariantBuilder lockers;
	GVariantDict dict;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	GList *l;
	guint i;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);

	g_variant_builder_init(&contracts, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->contracts->len; i++)
		g_variant_builder_add_value(&contracts,
		                            lf_sea_contract_save_state((LfSeaContract *)g_ptr_array_index(self->contracts, i)));

	g_variant_builder_init(&charts, G_VARIANT_TYPE("ai"));
	keys = g_list_sort(g_hash_table_get_keys(self->charts), (GCompareFunc)compare_ints);
	for (l = keys; l != NULL; l = l->next)
		g_variant_builder_add(&charts, "i", GPOINTER_TO_INT(l->data) - 1);

	/* the wrecks searched and holes dived: by id (they follow from it) */
	g_variant_builder_init(&found, G_VARIANT_TYPE("as"));
	g_clear_pointer(&keys, g_list_free);
	keys = g_list_sort(g_hash_table_get_keys(self->found), (GCompareFunc)strcmp);
	for (l = keys; l != NULL; l = l->next)
		g_variant_builder_add(&found, "s", (const gchar *)l->data);

	g_variant_builder_init(&holds, G_VARIANT_TYPE("a{ua{su}}"));
	g_hash_table_iter_init(&iter, self->holds);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		GVariantBuilder goods;
		const guint *hold;
		guint g;

		hold = (const guint *)value;
		g_variant_builder_init(&goods, G_VARIANT_TYPE("a{su}"));
		for (g = 0; g < LF_SEA_GOOD_COUNT; g++) {
			if (hold[g] > 0)
				g_variant_builder_add(&goods, "{su}", lf_enum_to_nick(LF_TYPE_SEA_GOOD, (gint)g), hold[g]);
		}
		g_variant_builder_add(&holds, "{u@a{su}}", GPOINTER_TO_UINT(key), g_variant_builder_end(&goods));
	}

	g_variant_builder_init(&lockers, G_VARIANT_TYPE("a{uv}"));
	g_hash_table_iter_init(&iter, self->lockers);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		g_autoptr(GVariant) items = NULL;

		if (lf_item_collection_get_count(lf_container_get_items((LfContainer *)value)) == 0)
			continue;
		items = lf_item_collection_save_state(lf_container_get_items((LfContainer *)value));
		g_variant_builder_add(&lockers, "{uv}", GPOINTER_TO_UINT(key), items);
	}

	letters = lf_captain_get_letters(self);
	islands = (gchar **)g_hash_table_get_keys_as_array(self->visited, NULL);
	qsort(islands, g_strv_length(islands), sizeof(gchar *), compare_strings);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "contracts", g_variant_builder_end(&contracts));
	g_variant_dict_insert_value(&dict, "letters", g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, letters->data,
	                                                                         letters->len, sizeof(gint)));
	g_variant_dict_insert_value(&dict, "charts", g_variant_builder_end(&charts));
	g_variant_dict_insert_value(&dict, "found", g_variant_builder_end(&found));
	g_variant_dict_insert_value(&dict, "holds", g_variant_builder_end(&holds));
	g_variant_dict_insert_value(&dict, "lockers", g_variant_builder_end(&lockers));
	g_variant_dict_insert_value(&dict, "market", lf_sea_market_save_state(self->market));
	g_variant_dict_insert_value(&dict, "islands", g_variant_new_strv((const gchar * const *)islands, -1));
	g_variant_dict_insert(&dict, "cabin", "u", self->cabin_ship);
	g_variant_dict_insert(&dict, "cabin-anchored", "b", self->cabin_anchored);
	if (self->flooded != NULL)
		g_variant_dict_insert(&dict, "flooded", "s", self->flooded);
	return g_variant_dict_end(&dict);
}

/* a found feature back from its id ("wreck:X,Y", "hole:X,Y") */
static LfSeaFeature *
feature_from_id(
	LfCaptain   *self,
	const gchar *id
){
	LfSeabed *seabed;
	LfSeaFeature *feature;
	gint x;
	gint y;

	seabed = self->sea != NULL ? lf_sea_get_seabed(self->sea) : NULL;
	if (seabed == NULL || (sscanf(id, "wreck:%d,%d", &x, &y) != 2 && sscanf(id, "hole:%d,%d", &x, &y) != 2))
		return NULL;
	feature = lf_sea_chart_feature_at_pixel(seabed, x, y);
	if (feature != NULL && strcmp(feature->id, id) != 0)
		g_clear_pointer(&feature, lf_sea_feature_unref);
	return feature;
}

gboolean
lf_captain_restore_state(
	LfCaptain  *self,
	GVariant   *state,
	GError    **error
){
	g_autoptr(GPtrArray) contracts = NULL;
	g_autoptr(GHashTable) letters = NULL;
	g_autoptr(GHashTable) charts = NULL;
	g_autoptr(GHashTable) found = NULL;
	g_autoptr(GHashTable) holds = NULL;
	g_autoptr(GHashTable) lockers = NULL;
	g_autoptr(GHashTable) visited = NULL;
	g_autoptr(GVariant) value = NULL;
	g_autoptr(LfSeaMarket) market = NULL;
	GVariantIter iter;
	GVariant *child;
	const gchar *text;
	guint cabin;
	gboolean anchored;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "captain: the section is not a dictionary");
		return FALSE;
	}

	/* --- everything read and checked before anything changes --- */
	contracts = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_contract_unref);
	value = g_variant_lookup_value(state, "contracts", G_VARIANT_TYPE("aa{sv}"));
	if (value != NULL) {
		g_variant_iter_init(&iter, value);
		while ((child = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = child;
			LfSeaContract *contract;
			guint i;

			contract = lf_sea_contract_new_from_state(owned, error);
			if (contract == NULL)
				return FALSE;
			for (i = 0; i < contracts->len; i++) {
				if (strcmp(((LfSeaContract *)g_ptr_array_index(contracts, i))->id, contract->id) == 0)
					break;
			}
			if (i < contracts->len) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "captain: contract '%s' twice", contract->id);
				lf_sea_contract_unref(contract);
				return FALSE;
			}
			g_ptr_array_add(contracts, contract);
		}
	}
	g_clear_pointer(&value, g_variant_unref);

	letters = g_hash_table_new(g_direct_hash, g_direct_equal);
	value = g_variant_lookup_value(state, "letters", G_VARIANT_TYPE("ai"));
	if (value != NULL) {
		const gint32 *regions;
		gsize n;
		gsize i;

		regions = (const gint32 *)g_variant_get_fixed_array(value, &n, sizeof(gint32));
		for (i = 0; i < n; i++) {
			if (regions[i] < 0 || regions[i] > 1000) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "captain: letter of region %d", regions[i]);
				return FALSE;
			}
			g_hash_table_add(letters, GINT_TO_POINTER(regions[i] + 1));
		}
	}
	g_clear_pointer(&value, g_variant_unref);

	charts = g_hash_table_new(g_direct_hash, g_direct_equal);
	value = g_variant_lookup_value(state, "charts", G_VARIANT_TYPE("ai"));
	if (value != NULL) {
		const gint32 *areas;
		gsize n;
		gsize i;

		areas = (const gint32 *)g_variant_get_fixed_array(value, &n, sizeof(gint32));
		for (i = 0; i < n; i++) {
			if (areas[i] < 0 || areas[i] >= LF_SEA_CHART_AREA_COUNT) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "captain: chart of area %d", areas[i]);
				return FALSE;
			}
			g_hash_table_add(charts, GINT_TO_POINTER(areas[i] + 1));
		}
	}
	g_clear_pointer(&value, g_variant_unref);

	found = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)lf_sea_feature_unref);
	value = g_variant_lookup_value(state, "found", G_VARIANT_TYPE("as"));
	if (value != NULL) {
		g_variant_iter_init(&iter, value);
		while (g_variant_iter_next(&iter, "&s", &text)) {
			LfSeaFeature *feature;

			/* a feature the seabed no longer has (other data) is dropped */
			feature = feature_from_id(self, text);
			if (feature != NULL)
				g_hash_table_replace(found, g_strdup(text), feature);
		}
	}
	g_clear_pointer(&value, g_variant_unref);

	holds = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	value = g_variant_lookup_value(state, "holds", G_VARIANT_TYPE("a{ua{su}}"));
	if (value != NULL) {
		GVariantIter *goods;
		guint ship;

		g_variant_iter_init(&iter, value);
		while (g_variant_iter_next(&iter, "{ua{su}}", &ship, &goods)) {
			guint *hold;
			const gchar *nick;
			guint units;

			hold = g_new0(guint, LF_SEA_GOOD_COUNT);
			g_hash_table_replace(holds, GUINT_TO_POINTER(ship), hold);
			while (g_variant_iter_next(goods, "{&su}", &nick, &units)) {
				gint good;

				if (!lf_enum_from_nick(LF_TYPE_SEA_GOOD, nick, &good)) {
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "captain: unknown good '%s'", nick);
					g_variant_iter_free(goods);
					return FALSE;
				}
				hold[good] = MIN(units, 100000u);
			}
			g_variant_iter_free(goods);
		}
	}
	g_clear_pointer(&value, g_variant_unref);

	lockers = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_object_unref);
	value = g_variant_lookup_value(state, "lockers", G_VARIANT_TYPE("a{uv}"));
	if (value != NULL) {
		LfItemTemplateTable *templates;
		GVariant *items;
		guint ship;

		templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
		g_variant_iter_init(&iter, value);
		while (g_variant_iter_next(&iter, "{uv}", &ship, &items)) {
			g_autoptr(GVariant) owned = items;
			g_autoptr(LfContainer) locker = NULL;

			locker = lf_container_new(LF_CONTAINER_KIND_DROPPED_LOOT, LF_CAPTAIN_LOCKER_LOAD_ID + ship, nowhere);
			lf_container_set_name(locker, "Sea chest");
			if (templates == NULL ||
			    !lf_item_collection_restore_state(lf_container_get_items(locker), templates, owned, error)) {
				if (error != NULL && *error == NULL)
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "captain: no item templates for a locker");
				return FALSE;
			}
			g_hash_table_replace(lockers, GUINT_TO_POINTER(ship), g_steal_pointer(&locker));
		}
	}
	g_clear_pointer(&value, g_variant_unref);

	market = lf_sea_market_new(lf_sea_market_get_seed(self->market));
	value = g_variant_lookup_value(state, "market", NULL);
	if (value != NULL && !lf_sea_market_restore_state(market, value, error))
		return FALSE;
	g_clear_pointer(&value, g_variant_unref);

	visited = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	value = g_variant_lookup_value(state, "islands", G_VARIANT_TYPE_STRING_ARRAY);
	if (value != NULL) {
		g_variant_iter_init(&iter, value);
		while (g_variant_iter_next(&iter, "&s", &text)) {
			if (!g_str_has_prefix(text, "isle:")) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "captain: bad island '%s'", text);
				return FALSE;
			}
			g_hash_table_add(visited, g_strdup(text));
		}
	}
	g_clear_pointer(&value, g_variant_unref);

	if (!g_variant_lookup(state, "cabin", "u", &cabin))
		cabin = 0;
	if (!g_variant_lookup(state, "cabin-anchored", "b", &anchored))
		anchored = FALSE;

	/* --- commit --- */
	g_ptr_array_unref(self->contracts);
	self->contracts = g_steal_pointer(&contracts);
	sort_contracts(self);
	g_hash_table_unref(self->letters);
	self->letters = g_steal_pointer(&letters);
	g_hash_table_unref(self->charts);
	self->charts = g_steal_pointer(&charts);
	g_hash_table_unref(self->found);
	self->found = g_steal_pointer(&found);
	g_hash_table_unref(self->holds);
	self->holds = g_steal_pointer(&holds);
	g_hash_table_unref(self->lockers);
	self->lockers = g_steal_pointer(&lockers);
	g_hash_table_unref(self->visited);
	self->visited = g_steal_pointer(&visited);
	g_object_unref(self->market);
	self->market = g_steal_pointer(&market);
	self->cabin_ship = cabin;
	self->cabin_anchored = anchored;
	g_free(self->flooded);
	self->flooded = g_variant_lookup(state, "flooded", "&s", &text) && text[0] != '\0' ? g_strdup(text) : NULL;
	self->flood_pending = FALSE;
	if (g_hash_table_size(self->charts) > 0 || g_hash_table_size(self->found) > 0)
		ensure_map_source(self);
	lf_captain_emit_changed(self);
	return TRUE;
}

void
lf_captain_reset(LfCaptain *self)
{
	g_return_if_fail(LF_IS_CAPTAIN(self));

	g_ptr_array_set_size(self->contracts, 0);
	g_hash_table_remove_all(self->letters);
	g_hash_table_remove_all(self->charts);
	g_hash_table_remove_all(self->found);
	g_hash_table_remove_all(self->holds);
	g_hash_table_remove_all(self->lockers);
	g_hash_table_remove_all(self->visited);
	lf_sea_market_reset(self->market);
	if (self->session != NULL)
		lf_sea_market_set_seed(self->market, lf_session_get_seed(self->session));
	self->cabin_ship = 0;
	self->cabin_anchored = FALSE;
	g_clear_pointer(&self->flooded, g_free);
	self->flood_pending = FALSE;
	self->in_ocean = FALSE;
	/* the detailed ships: models resolved again (a mod may have come), no deck */
	lf_captain_drop_decks(self);
	self->deck_ship = 0;
	lf_captain_forget_ship_models(self);
	lf_captain_emit_changed(self);
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_captain_save_state(LF_CAPTAIN(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;
	LfCaptain *self;

	(void)error;
	self = LF_CAPTAIN(user_data);
	/* a broken section costs the contracts and charts, never the character */
	if (!lf_captain_restore_state(self, state, &local))
		g_message("captain: save section skipped: %s", local->message);
	else
		self->restored = TRUE;
	return TRUE;
}

/* ================================================================== */
/* The hooks                                                          */
/* ================================================================== */

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfCaptain *self;
	gdouble delta;

	self = LF_CAPTAIN(user_data);
	delta = lf_hook_event_get_double(event, "delta", 1.0 / 60.0);
	self->last_delta = isfinite(delta) && delta > 0.0 ? MIN(delta, 1.0) : 1.0 / 60.0;
	lf_captain_update(self);
	/* U15.3: the decks move with their ships before the player moves */
	lf_captain_update_decks(self);
	return FALSE;
}

/*
 * on_activate_deck:
 * Before the sea's helm (-5): with the walkable decks, Activate at the
 * helm steps onto her deck (unless a free berth is near: she docks as
 * always), and on her deck at the cabin's door goes below.
 */
static gboolean
on_activate_deck(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	LfCaptain *self;

	(void)event;
	self = LF_CAPTAIN(user_data);
	if (self->sea == NULL || !lf_sea_is_enabled(self->sea) || !lf_captain_is_enabled(self, "sea-detailed-ships") ||
	    lf_sea_plan(self->sea) == NULL)
		return FALSE;
	if (lf_sea_get_helm_ship(self->sea) != 0) {
		if (lf_sea_helm_can_dock(self->sea))
			return FALSE;
		/* without a deck to stand on, the sea's way (over the side) */
		return lf_captain_step_on_deck(self, NULL);
	}
	if (lf_captain_near_cabin_door(self) != 0) {
		if (!lf_captain_enter_cabin(self, &error))
			lf_captain_say(self, error->message);
		return TRUE;
	}
	return FALSE;
}

static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	LfCaptain *self;
	LfHarbour *harbour;
	const gchar *kind;

	self = LF_CAPTAIN(user_data);

	/* --- in a cabin: anything but its door opens the locker --- */
	if (self->cabin_ship != 0 && lf_captain_get_cabin_ship(self) != 0) {
		kind = lf_hook_event_get_string(event, "object-kind");
		if (kind != NULL && (strcmp(kind, "static-door") == 0 || strcmp(kind, "door") == 0))
			return FALSE;
		if (!lf_captain_open_locker(self, &error))
			lf_captain_say(self, error->message);
		return TRUE;
	}

	/* --- a harbourmaster's post --- */
	if (!lf_captain_is_enabled(self, "sea-captain") || lf_sea_plan(self->sea) == NULL ||
	    lf_sea_get_helm_ship(self->sea) != 0)
		return FALSE;
	harbour = lf_captain_find_post(self, LF_CAPTAIN_REACH);
	if (harbour == NULL)
		return FALSE;
	g_signal_emit(self, signals[SIGNAL_BOARD_ACTIVATED], 0, harbour->id);
	return TRUE;
}

static gboolean
on_space_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_captain_space_changed(LF_CAPTAIN(user_data));
	return FALSE;
}

static gboolean
on_rest_start(
	LfHookEvent *event,
	gpointer     user_data
){
	/* a cabin is the captain's own: rest needs no rented room */
	if (lf_captain_get_cabin_ship(LF_CAPTAIN(user_data)) != 0)
		lf_hook_event_vote(event, LF_HOOK_DECISION_ALLOW);
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_captain_reset(LF_CAPTAIN(user_data));
	return FALSE;
}

static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfCaptain *self;

	(void)event;
	self = LF_CAPTAIN(user_data);
	if (!self->restored)
		lf_captain_reset(self);
	self->restored = FALSE;
	/* the world was put back (a cabin, a drowned dungeon): check it */
	lf_captain_space_changed(self);
	return FALSE;
}

/* the fleet changed: what belonged to a ship that is gone */
static void
on_sea_changed(
	LfSea    *sea,
	gpointer  user_data
){
	g_autoptr(GList) ids = NULL;
	LfCaptain *self;
	GList *l;

	self = LF_CAPTAIN(user_data);
	ids = g_hash_table_get_keys(self->lockers);
	for (l = ids; l != NULL; l = l->next) {
		LfItemCollection *locker;
		LfPlayer *player;

		if (lf_sea_find_ship(sea, GPOINTER_TO_UINT(l->data)) != NULL)
			continue;
		/* her locker's things come ashore with the player, never lost */
		locker = lf_container_get_items((LfContainer *)g_hash_table_lookup(self->lockers, l->data));
		player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
		if (player == NULL || lf_item_collection_get_count(locker) == 0) {
			if (lf_item_collection_get_count(locker) == 0)
				g_hash_table_remove(self->lockers, l->data);
			continue;
		}
		lf_item_collection_transfer_all(locker, lf_entity_get_items(LF_ENTITY(player)));
		g_hash_table_remove(self->lockers, l->data);
		lf_captain_say(self, "The things in her locker are brought to you.");
	}
	g_clear_pointer(&ids, g_list_free);
	ids = g_hash_table_get_keys(self->holds);
	for (l = ids; l != NULL; l = l->next) {
		if (lf_sea_find_ship(sea, GPOINTER_TO_UINT(l->data)) == NULL)
			g_hash_table_remove(self->holds, l->data);
	}
}

static void
on_config_notify(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	(void)config;
	if (g_str_has_prefix(g_param_spec_get_name(pspec), "sea-"))
		lf_captain_emit_changed(LF_CAPTAIN(user_data));
}

static void
connect_hook(
	LfCaptain   *self,
	LfHookPoint  point,
	LfHookFunc   func,
	gint         priority
){
	lf_hook_bus_connect_full(self->hooks, point, self->owner, func, self, NULL, priority);
}

LfCaptain *
lf_captain_attach(LfSession *session)
{
	LfCaptain *self;
	LfSaveGame *save;
	LfSea *sea;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_captain_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfCaptain *)g_object_new(LF_TYPE_CAPTAIN, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), CAPTAIN_DATA_KEY, self, g_object_unref);
	self->owner = g_strdup_printf("%s:%p", CAPTAIN_HOOK_OWNER, (gpointer)self);
	lf_sea_market_set_seed(self->market, lf_session_get_seed(session));
	sea = lf_sea_attach(session);
	if (sea != NULL) {
		self->sea = (LfSea *)g_object_ref(sea);
		self->sea_changed_id = g_signal_connect(sea, "changed", G_CALLBACK(on_sea_changed), self);
	}
	if (lf_session_get_config(session) != NULL) {
		self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
		self->config_id = g_signal_connect(self->config, "notify", G_CALLBACK(on_config_notify), self);
	}
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		connect_hook(self, LF_HOOK_NEW_GAME, on_new_game, -41);
		connect_hook(self, LF_HOOK_LOAD, on_load, -41);
		connect_hook(self, LF_HOOK_PRE_UPDATE, on_pre_update, -1);
		connect_hook(self, LF_HOOK_SPACE_CHANGED, on_space_changed, -1);
		/* before the sea's posts (-5): the harbourmaster and the locker */
		connect_hook(self, LF_HOOK_ACTIVATE, on_activate, -4);
		/* before the sea's helm (-5): the walkable decks and the cabin's door */
		connect_hook(self, LF_HOOK_ACTIVATE, on_activate_deck, -6);
		connect_hook(self, LF_HOOK_REST_START, on_rest_start, 0);
	}
	lf_captain_register_cabins(self);
	lf_captain_register_open_water(self);
	lf_captain_watch_spawns(self);
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_CAPTAIN_SAVE_SECTION, LF_SAVE_VERSION_CAPTAIN, section_save,
		                              section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfCaptain *
lf_captain_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfCaptain *)g_object_get_data(G_OBJECT(session), CAPTAIN_DATA_KEY);
}

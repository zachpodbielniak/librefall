/*
 * lf-sea-contract.c - the harbourmasters' contracts and their boards
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/captain.org, "Contracts").  Re-derived from
 * the described behaviour of Captain's Sea: our own kinds, rewards,
 * deadlines and words.  The board is drawn with a small xorshift of
 * our own seeded from the seed, the harbour and the period, so it is
 * the same on every machine and every GLib.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

#define UNITS (LF_SHIP_DF_UNITS_PER_METRE)

G_DEFINE_ENUM_TYPE(LfSeaContractKind, lf_sea_contract_kind,
	G_DEFINE_ENUM_VALUE(LF_SEA_CONTRACT_DELIVER, "deliver"),
	G_DEFINE_ENUM_VALUE(LF_SEA_CONTRACT_ESCORT, "escort"),
	G_DEFINE_ENUM_VALUE(LF_SEA_CONTRACT_HUNT, "hunt"),
	G_DEFINE_ENUM_VALUE(LF_SEA_CONTRACT_SURVEY, "survey"))

G_DEFINE_ENUM_TYPE(LfSeaContractState, lf_sea_contract_state,
	G_DEFINE_ENUM_VALUE(LF_SEA_CONTRACT_OFFERED, "offered"),
	G_DEFINE_ENUM_VALUE(LF_SEA_CONTRACT_ACTIVE, "active"),
	G_DEFINE_ENUM_VALUE(LF_SEA_CONTRACT_DONE, "done"),
	G_DEFINE_ENUM_VALUE(LF_SEA_CONTRACT_FAILED, "failed"))

G_DEFINE_BOXED_TYPE(LfSeaContract, lf_sea_contract, lf_sea_contract_ref, lf_sea_contract_unref)

LfSeaContract *
lf_sea_contract_new(
	const gchar       *id,
	LfSeaContractKind  kind
){
	LfSeaContract *self;

	g_return_val_if_fail(id != NULL, NULL);

	self = g_new0(LfSeaContract, 1);
	self->ref_count = 1;
	self->id = g_strdup(id);
	self->kind = kind;
	self->state = LF_SEA_CONTRACT_OFFERED;
	return self;
}

LfSeaContract *
lf_sea_contract_copy(const LfSeaContract *self)
{
	LfSeaContract *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = g_new0(LfSeaContract, 1);
	*copy = *self;
	copy->ref_count = 1;
	copy->id = g_strdup(self->id);
	copy->title = g_strdup(self->title);
	copy->origin = g_strdup(self->origin);
	copy->origin_name = g_strdup(self->origin_name);
	copy->destination = g_strdup(self->destination);
	copy->destination_name = g_strdup(self->destination_name);
	return copy;
}

LfSeaContract *
lf_sea_contract_ref(LfSeaContract *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_sea_contract_unref(LfSeaContract *self)
{
	g_return_if_fail(self != NULL);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->id);
	g_free(self->title);
	g_free(self->origin);
	g_free(self->origin_name);
	g_free(self->destination);
	g_free(self->destination_name);
	g_free(self);
}

gboolean
lf_sea_contract_is_met(const LfSeaContract *self)
{
	g_return_val_if_fail(self != NULL, FALSE);

	switch (self->kind) {
	case LF_SEA_CONTRACT_DELIVER:
	case LF_SEA_CONTRACT_ESCORT:
		return self->progress >= 1u;
	case LF_SEA_CONTRACT_HUNT:
		return self->progress >= MAX(self->target, 1u);
	case LF_SEA_CONTRACT_SURVEY:
		return self->n_points > 0 && self->progress >= self->n_points;
	default:
		return FALSE;
	}
}

void
lf_sea_contract_set_arrived(LfSeaContract *self)
{
	g_return_if_fail(self != NULL);
	self->progress = 1u;
}

void
lf_sea_contract_get_return_point(
	const LfSeaContract *self,
	gdouble             *world_x,
	gdouble             *world_z
){
	g_return_if_fail(self != NULL);
	g_return_if_fail(world_x != NULL && world_z != NULL);

	if ((self->kind == LF_SEA_CONTRACT_DELIVER || self->kind == LF_SEA_CONTRACT_ESCORT) &&
	    self->destination != NULL) {
		*world_x = self->destination_x;
		*world_z = self->destination_z;
	} else {
		*world_x = self->origin_x;
		*world_z = self->origin_z;
	}
}

gdouble
lf_sea_contract_get_mass(const LfSeaContract *self)
{
	g_return_val_if_fail(self != NULL, 0.0);

	if (self->kind != LF_SEA_CONTRACT_DELIVER || (guint)self->good >= LF_SEA_GOOD_COUNT)
		return 0.0;
	return (gdouble)self->units * lf_sea_good_get_mass(self->good);
}

/* ------------------------------------------------------------------ */
/* The board                                                           */
/* ------------------------------------------------------------------ */

typedef struct {
	guint64 state;
} Dice;

static void
dice_seed(
	Dice        *dice,
	guint32      seed,
	const gchar *harbour,
	guint64      period
){
	const guchar *p;
	guint64 h;

	/* FNV-1a 64 over the seed, the harbour and the period */
	h = 14695981039346656037ull;
	h = (h ^ seed) * 1099511628211ull;
	for (p = (const guchar *)harbour; *p != '\0'; p++)
		h = (h ^ *p) * 1099511628211ull;
	h = (h ^ period) * 1099511628211ull;
	dice->state = h != 0 ? h : 0x9e3779b97f4a7c15ull;
}

/* xorshift64*: the next 32 random bits */
static guint32
dice_next(Dice *dice)
{
	dice->state ^= dice->state >> 12;
	dice->state ^= dice->state << 25;
	dice->state ^= dice->state >> 27;
	return (guint32)((dice->state * 2685821657736338717ull) >> 32);
}

/* a whole number in [lo, hi] */
static guint
dice_range(
	Dice  *dice,
	guint  lo,
	guint  hi
){
	return hi <= lo ? lo : lo + dice_next(dice) % (hi - lo + 1u);
}

/* 0 .. 1 */
static gdouble
dice_unit(Dice *dice)
{
	return (gdouble)dice_next(dice) / 4294967296.0;
}

static gdouble
metres_between(
	gdouble ax,
	gdouble az,
	gdouble bx,
	gdouble bz
){
	return hypot(ax - bx, az - bz) / UNITS;
}

/* the quay head of a harbour: where its contracts start and end */
static void
quay_head(
	const LfHarbour *harbour,
	gdouble         *x,
	gdouble         *z
){
	*x = harbour->quay[2];
	*z = harbour->quay[3];
}

/* the contract's common fields from its harbour */
static LfSeaContract *
contract_at(
	const LfHarbour   *origin,
	guint64            period,
	guint              slot,
	LfSeaContractKind  kind,
	guint64            start
){
	g_autofree gchar *id = NULL;
	LfSeaContract *contract;

	id = g_strdup_printf("%s:%" G_GUINT64_FORMAT ":%u", origin->id, period, slot);
	contract = lf_sea_contract_new(id, kind);
	contract->origin = g_strdup(origin->id);
	contract->origin_name = g_strdup(origin->name);
	quay_head(origin, &contract->origin_x, &contract->origin_z);
	contract->escort_x = contract->origin_x;
	contract->escort_z = contract->origin_z;
	contract->deadline = start;
	return contract;
}

static void
set_destination(
	LfSeaContract   *contract,
	const LfHarbour *destination
){
	contract->destination = g_strdup(destination->id);
	contract->destination_name = g_strdup(destination->name);
	quay_head(destination, &contract->destination_x, &contract->destination_z);
}

/* survey points lie at least this far apart (metres): three times the
 * captain's sounding reach (LF_CAPTAIN_SURVEY_REACH, 80 m), so standing at
 * one point never sounds another as well */
#define SURVEY_SPACING (240.0)

/* a survey's points: off the origin, in 3 m of water or more, apart */
static guint
survey_points(
	LfSeaContract   *contract,
	Dice            *dice,
	guint            wanted,
	LfShipDepthFunc  depth_func,
	gpointer         user_data
){
	guint n;
	guint tries;

	n = 0;
	for (tries = 0; tries < wanted * 12u && n < wanted; tries++) {
		gdouble bearing;
		gdouble metres;
		gdouble x;
		gdouble z;

		bearing = dice_unit(dice) * 2.0 * G_PI;
		metres = 500.0 + dice_unit(dice) * 1300.0;
		x = contract->origin_x + sin(bearing) * metres * UNITS;
		z = contract->origin_z + cos(bearing) * metres * UNITS;
		if (depth_func(x, z, user_data) < 3.0)
			continue;
		{
			gboolean near;
			guint k;

			near = FALSE;
			for (k = 0; k < n && !near; k++)
				near = hypot(x - contract->points[k * 2], z - contract->points[k * 2 + 1]) / UNITS <
				       SURVEY_SPACING;
			if (near)
				continue;
		}
		contract->points[n * 2] = x;
		contract->points[n * 2 + 1] = z;
		n++;
	}
	contract->n_points = n;
	return n;
}

/* GCompareFunc over LfHarbour ** by id */
static gint
compare_harbours(
	gconstpointer a,
	gconstpointer b
){
	return strcmp((*(LfHarbour * const *)a)->id, (*(LfHarbour * const *)b)->id);
}

GPtrArray *
lf_sea_contract_generate_board(
	guint32          seed,
	const LfHarbour *origin,
	GPtrArray       *destinations,
	guint64          now,
	LfShipDepthFunc  depth_func,
	gpointer         user_data
){
	g_autoptr(GPtrArray) places = NULL;
	GPtrArray *board;
	guint64 period;
	guint64 start;
	Dice dice;
	guint slot;
	guint i;

	g_return_val_if_fail(origin != NULL && origin->id != NULL, NULL);

	board = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_contract_unref);
	period = now / ((guint64)LF_SEA_CONTRACT_DAY * LF_SEA_CONTRACT_BOARD_DAYS);
	start = period * (guint64)LF_SEA_CONTRACT_DAY * LF_SEA_CONTRACT_BOARD_DAYS;
	dice_seed(&dice, seed, origin->id, period);

	/* the other harbours, sorted by id so the order is the dice's alone */
	places = g_ptr_array_new();
	for (i = 0; destinations != NULL && i < destinations->len; i++) {
		LfHarbour *other;

		other = (LfHarbour *)g_ptr_array_index(destinations, i);
		if (other != NULL && other->id != NULL && strcmp(other->id, origin->id) != 0)
			g_ptr_array_add(places, other);
	}
	g_ptr_array_sort(places, compare_harbours);

	for (slot = 0; slot < LF_SEA_CONTRACT_BOARD_SIZE; slot++) {
		LfSeaContractKind kind;
		LfSeaContract *contract;
		LfHarbour *to;
		gdouble metres;

		/* --- the kind: a voyage when there is somewhere to go --- */
		kind = (LfSeaContractKind)(dice_next(&dice) % LF_SEA_CONTRACT_KIND_COUNT);
		if ((kind == LF_SEA_CONTRACT_DELIVER || kind == LF_SEA_CONTRACT_ESCORT) && places->len == 0)
			kind = (slot % 2u) == 0 ? LF_SEA_CONTRACT_HUNT : LF_SEA_CONTRACT_SURVEY;
		if (kind == LF_SEA_CONTRACT_SURVEY && depth_func == NULL)
			kind = LF_SEA_CONTRACT_HUNT;
		contract = contract_at(origin, period, slot, kind, start);

		switch (kind) {
		case LF_SEA_CONTRACT_DELIVER:
			to = (LfHarbour *)g_ptr_array_index(places, dice_next(&dice) % places->len);
			set_destination(contract, to);
			contract->good = (LfSeaGood)(dice_next(&dice) % LF_SEA_GOOD_COUNT);
			contract->units = dice_range(&dice, 4u, 16u);
			metres = metres_between(contract->origin_x, contract->origin_z, contract->destination_x,
			                        contract->destination_z);
			/* a day's grace and the voyage at 4 m/s, the clock's ten-fold */
			contract->deadline = start + LF_SEA_CONTRACT_DAY * 2u + (guint64)(metres / 4.0 * 10.0);
			contract->reward = (gint)((gdouble)contract->units * lf_sea_good_get_base_price(contract->good) * 0.4 +
			                          metres / 40.0) + 50;
			contract->title = g_strdup_printf("Carry %u units of %s to %s", contract->units,
			                                  lf_sea_good_get_name(contract->good), to->name);
			break;
		case LF_SEA_CONTRACT_ESCORT:
			to = (LfHarbour *)g_ptr_array_index(places, dice_next(&dice) % places->len);
			set_destination(contract, to);
			metres = metres_between(contract->origin_x, contract->origin_z, contract->destination_x,
			                        contract->destination_z);
			contract->deadline = start + LF_SEA_CONTRACT_DAY * 3u + (guint64)(metres / 3.0 * 10.0);
			contract->reward = (gint)(metres / 25.0) + 150;
			contract->title = g_strdup_printf("See a merchantman safe to %s", to->name);
			break;
		case LF_SEA_CONTRACT_HUNT:
			contract->target = dice_range(&dice, 1u, 3u);
			contract->deadline = start + LF_SEA_CONTRACT_DAY * 7u;
			contract->reward = 350 * (gint)contract->target;
			contract->title = g_strdup_printf("Sink %u pirate ship%s", contract->target,
			                                  contract->target == 1u ? "" : "s");
			break;
		case LF_SEA_CONTRACT_SURVEY:
		default:
			if (survey_points(contract, &dice, dice_range(&dice, 2u, 3u), depth_func, user_data) == 0) {
				/* no water to sound off this coast: a hunt instead */
				contract->kind = LF_SEA_CONTRACT_HUNT;
				contract->target = 1u;
				contract->deadline = start + LF_SEA_CONTRACT_DAY * 7u;
				contract->reward = 350;
				contract->title = g_strdup("Sink 1 pirate ship");
				break;
			}
			contract->target = contract->n_points;
			contract->deadline = start + LF_SEA_CONTRACT_DAY * 4u;
			contract->reward = 120 + 60 * (gint)contract->n_points;
			contract->title = g_strdup_printf("Sound %u points off the coast of %s", contract->n_points,
			                                  origin->name);
			break;
		}
		g_ptr_array_add(board, contract);
	}
	return board;
}

/* ------------------------------------------------------------------ */
/* Saves                                                               */
/* ------------------------------------------------------------------ */

GVariant *
lf_sea_contract_save_state(const LfSeaContract *self)
{
	GVariantBuilder builder;
	GVariantBuilder points;
	guint i;

	g_return_val_if_fail(self != NULL, NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "id", g_variant_new_string(self->id));
	g_variant_builder_add(&builder, "{sv}", "kind",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_SEA_CONTRACT_KIND, self->kind)));
	g_variant_builder_add(&builder, "{sv}", "state",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_SEA_CONTRACT_STATE, self->state)));
	if (self->title != NULL)
		g_variant_builder_add(&builder, "{sv}", "title", g_variant_new_string(self->title));
	if (self->origin != NULL)
		g_variant_builder_add(&builder, "{sv}", "origin", g_variant_new_string(self->origin));
	if (self->origin_name != NULL)
		g_variant_builder_add(&builder, "{sv}", "origin-name", g_variant_new_string(self->origin_name));
	g_variant_builder_add(&builder, "{sv}", "origin-x", g_variant_new_double(self->origin_x));
	g_variant_builder_add(&builder, "{sv}", "origin-z", g_variant_new_double(self->origin_z));
	if (self->destination != NULL)
		g_variant_builder_add(&builder, "{sv}", "destination", g_variant_new_string(self->destination));
	if (self->destination_name != NULL)
		g_variant_builder_add(&builder, "{sv}", "destination-name", g_variant_new_string(self->destination_name));
	g_variant_builder_add(&builder, "{sv}", "destination-x", g_variant_new_double(self->destination_x));
	g_variant_builder_add(&builder, "{sv}", "destination-z", g_variant_new_double(self->destination_z));
	g_variant_builder_add(&builder, "{sv}", "good",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_SEA_GOOD, self->good)));
	g_variant_builder_add(&builder, "{sv}", "units", g_variant_new_uint32(self->units));
	g_variant_builder_add(&builder, "{sv}", "ship", g_variant_new_uint32(self->ship));
	g_variant_builder_add(&builder, "{sv}", "target", g_variant_new_uint32(self->target));
	g_variant_builder_add(&builder, "{sv}", "progress", g_variant_new_uint32(self->progress));
	g_variant_builder_init(&points, G_VARIANT_TYPE("ad"));
	for (i = 0; i < MIN(self->n_points, (guint)LF_SEA_CONTRACT_MAX_POINTS) * 2u; i++)
		g_variant_builder_add(&points, "d", self->points[i]);
	g_variant_builder_add(&builder, "{sv}", "points", g_variant_builder_end(&points));
	g_variant_builder_add(&builder, "{sv}", "visited", g_variant_new_uint32(self->visited));
	g_variant_builder_add(&builder, "{sv}", "escort-x", g_variant_new_double(self->escort_x));
	g_variant_builder_add(&builder, "{sv}", "escort-z", g_variant_new_double(self->escort_z));
	g_variant_builder_add(&builder, "{sv}", "deadline", g_variant_new_uint64(self->deadline));
	g_variant_builder_add(&builder, "{sv}", "reward", g_variant_new_int32(self->reward));
	return g_variant_builder_end(&builder);
}

/* a finite double field, else @fallback */
static gdouble
lookup_double(
	GVariant    *state,
	const gchar *key,
	gdouble      fallback
){
	gdouble value;

	if (!g_variant_lookup(state, key, "d", &value) || !isfinite(value))
		return fallback;
	return value;
}

static gchar *
lookup_string(
	GVariant    *state,
	const gchar *key
){
	const gchar *text;

	if (!g_variant_lookup(state, key, "&s", &text) || text[0] == '\0')
		return NULL;
	return g_strdup(text);
}

LfSeaContract *
lf_sea_contract_new_from_state(
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) points = NULL;
	LfSeaContract *self;
	const gchar *id;
	const gchar *nick;
	gint kind;
	gint value;
	gsize n;
	gsize i;

	g_return_val_if_fail(state != NULL, NULL);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) || !g_variant_lookup(state, "id", "&s", &id) ||
	    id[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "contract: no id");
		return NULL;
	}
	if (!g_variant_lookup(state, "kind", "&s", &nick) || !lf_enum_from_nick(LF_TYPE_SEA_CONTRACT_KIND, nick, &kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "contract %s: unknown kind", id);
		return NULL;
	}
	self = lf_sea_contract_new(id, (LfSeaContractKind)kind);
	if (!g_variant_lookup(state, "state", "&s", &nick) ||
	    !lf_enum_from_nick(LF_TYPE_SEA_CONTRACT_STATE, nick, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "contract %s: unknown state", id);
		lf_sea_contract_unref(self);
		return NULL;
	}
	self->state = (LfSeaContractState)value;
	value = LF_SEA_GOOD_FISH;
	if (g_variant_lookup(state, "good", "&s", &nick) && !lf_enum_from_nick(LF_TYPE_SEA_GOOD, nick, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "contract %s: unknown good '%s'", id, nick);
		lf_sea_contract_unref(self);
		return NULL;
	}
	self->good = (LfSeaGood)value;
	self->title = lookup_string(state, "title");
	self->origin = lookup_string(state, "origin");
	self->origin_name = lookup_string(state, "origin-name");
	self->destination = lookup_string(state, "destination");
	self->destination_name = lookup_string(state, "destination-name");
	self->origin_x = lookup_double(state, "origin-x", 0.0);
	self->origin_z = lookup_double(state, "origin-z", 0.0);
	self->destination_x = lookup_double(state, "destination-x", self->origin_x);
	self->destination_z = lookup_double(state, "destination-z", self->origin_z);
	self->escort_x = lookup_double(state, "escort-x", self->origin_x);
	self->escort_z = lookup_double(state, "escort-z", self->origin_z);
	(void)g_variant_lookup(state, "units", "u", &self->units);
	(void)g_variant_lookup(state, "ship", "u", &self->ship);
	(void)g_variant_lookup(state, "target", "u", &self->target);
	(void)g_variant_lookup(state, "progress", "u", &self->progress);
	(void)g_variant_lookup(state, "visited", "u", &self->visited);
	(void)g_variant_lookup(state, "deadline", "t", &self->deadline);
	(void)g_variant_lookup(state, "reward", "i", &self->reward);
	self->units = MIN(self->units, 10000u);
	self->reward = CLAMP(self->reward, 0, 1000000);
	points = g_variant_lookup_value(state, "points", G_VARIANT_TYPE("ad"));
	if (points != NULL) {
		const gdouble *values;

		values = (const gdouble *)g_variant_get_fixed_array(points, &n, sizeof(gdouble));
		n = MIN(n / 2u, (gsize)LF_SEA_CONTRACT_MAX_POINTS);
		for (i = 0; i < n * 2u; i++)
			self->points[i] = isfinite(values[i]) ? values[i] : 0.0;
		self->n_points = (guint)n;
	}
	if ((self->kind == LF_SEA_CONTRACT_DELIVER || self->kind == LF_SEA_CONTRACT_ESCORT) &&
	    self->destination == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "contract %s: a voyage without a destination", id);
		lf_sea_contract_unref(self);
		return NULL;
	}
	return self;
}

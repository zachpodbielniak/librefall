/*
 * lf-steeds.c - owned horses and wagons: the laws, the owned steeds,
 * care on game time, following, the transport's rules, saves
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.3 (docs/steeds/steeds.org).  Re-derived from the
 * described behaviour of the "Horse Cart and Cargo" mod (no code or art
 * of it is used).  The steeds live in an array in the order they were
 * owned; ids grow and are never reused while the character lives.
 *
 * Hooks (owner "steeds:<pointer>"):
 *
 *   new-game          nothing owned;
 *   load              reset unless the section was restored; the clock
 *                     restarts; the transport's rules are applied;
 *   post-update       care from the game clock, the rider's distance,
 *                     following outside;
 *   space-changed     following steeds far away come along (travel);
 *   inventory-changed the horse and cart items and the owned steeds
 *                     agree (an item bought elsewhere becomes a steed, a
 *                     steed whose item left is gone);
 *   travel-request    a fast-travel journey starts (no vote);
 *   activate          a yard's post or the caravan's door
 *                     (lf-steeds-yards.c).
 */

#include "librefall.h"
#include "steeds/lf-steeds-private.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <string.h>

#define STEEDS_HOOK_OWNER "steeds"

/* Transportation item indices (TransportManager) */
#define ITEM_CART  (0)
#define ITEM_HORSE (1)

/* where a dismounted or bought steed stands: units to the player's right
 * (the horse) and behind (the wagon) */
#define BESIDE_SIDE   (2.0f)
#define BESIDE_BEHIND (4.0f)

/* a rider's step longer than this in one tick is a teleport */
#define RIDE_TELEPORT (50.0)

/* following: the gap between two steeds of the same leader */
#define FOLLOW_SPACING (2.5f)

enum {
	SIGNAL_CHANGED,
	SIGNAL_YARD_ACTIVATED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfSteeds, lf_steeds, G_TYPE_OBJECT)

G_DEFINE_ENUM_TYPE(LfSteedKind, lf_steed_kind,
	G_DEFINE_ENUM_VALUE(LF_STEED_KIND_HORSE, "horse"),
	G_DEFINE_ENUM_VALUE(LF_STEED_KIND_WAGON, "wagon"))

G_DEFINE_ENUM_TYPE(LfHorseCoat, lf_horse_coat,
	G_DEFINE_ENUM_VALUE(LF_HORSE_COAT_BAY, "bay"),
	G_DEFINE_ENUM_VALUE(LF_HORSE_COAT_CHESTNUT, "chestnut"),
	G_DEFINE_ENUM_VALUE(LF_HORSE_COAT_BLACK, "black"),
	G_DEFINE_ENUM_VALUE(LF_HORSE_COAT_GREY, "grey"),
	G_DEFINE_ENUM_VALUE(LF_HORSE_COAT_WHITE, "white"),
	G_DEFINE_ENUM_VALUE(LF_HORSE_COAT_DUN, "dun"),
	G_DEFINE_ENUM_VALUE(LF_HORSE_COAT_PALOMINO, "palomino"))

G_DEFINE_ENUM_TYPE(LfSteedRarity, lf_steed_rarity,
	G_DEFINE_ENUM_VALUE(LF_STEED_RARITY_COMMON, "common"),
	G_DEFINE_ENUM_VALUE(LF_STEED_RARITY_RARE, "rare"))

G_DEFINE_ENUM_TYPE(LfWagonSize, lf_wagon_size,
	G_DEFINE_ENUM_VALUE(LF_WAGON_SIZE_SMALL, "small"),
	G_DEFINE_ENUM_VALUE(LF_WAGON_SIZE_MEDIUM, "medium"),
	G_DEFINE_ENUM_VALUE(LF_WAGON_SIZE_LARGE, "large"))

G_DEFINE_ENUM_TYPE(LfSteedState, lf_steed_state,
	G_DEFINE_ENUM_VALUE(LF_STEED_STATE_FOLLOWING, "following"),
	G_DEFINE_ENUM_VALUE(LF_STEED_STATE_PARKED, "parked"),
	G_DEFINE_ENUM_VALUE(LF_STEED_STATE_RIDDEN, "ridden"),
	G_DEFINE_ENUM_VALUE(LF_STEED_STATE_STABLED, "stabled"))

G_DEFINE_ENUM_TYPE(LfSteedYardKind, lf_steed_yard_kind,
	G_DEFINE_ENUM_VALUE(LF_STEED_YARD_STABLE, "stable"),
	G_DEFINE_ENUM_VALUE(LF_STEED_YARD_WAGON, "wagon-yard"))

G_DEFINE_ENUM_TYPE(LfSteedOfferAction, lf_steed_offer_action,
	G_DEFINE_ENUM_VALUE(LF_STEED_OFFER_BUY_HORSE, "buy-horse"),
	G_DEFINE_ENUM_VALUE(LF_STEED_OFFER_BUY_WAGON, "buy-wagon"),
	G_DEFINE_ENUM_VALUE(LF_STEED_OFFER_FEED, "feed"),
	G_DEFINE_ENUM_VALUE(LF_STEED_OFFER_STABLE, "stable"),
	G_DEFINE_ENUM_VALUE(LF_STEED_OFFER_FETCH, "fetch"),
	G_DEFINE_ENUM_VALUE(LF_STEED_OFFER_REPAIR, "repair"),
	G_DEFINE_ENUM_VALUE(LF_STEED_OFFER_SELL, "sell"))

G_DEFINE_ENUM_TYPE(LfSteedStep, lf_steed_step,
	G_DEFINE_ENUM_VALUE(LF_STEED_STEP_IDLE, "idle"),
	G_DEFINE_ENUM_VALUE(LF_STEED_STEP_MOVED, "moved"),
	G_DEFINE_ENUM_VALUE(LF_STEED_STEP_BLOCKED, "blocked"),
	G_DEFINE_ENUM_VALUE(LF_STEED_STEP_SNAPPED, "snapped"))

/* ================================================================== */
/* LfSteed                                                            */
/* ================================================================== */

G_DEFINE_BOXED_TYPE(LfSteed, lf_steed, lf_steed_ref, lf_steed_unref)

/* a name trimmed and cut to the limit, NULL when empty */
static gchar *
clean_name(const gchar *name)
{
	g_autofree gchar *trimmed = NULL;

	if (name == NULL || !g_utf8_validate(name, -1, NULL))
		return NULL;
	trimmed = g_strstrip(g_strdup(name));
	if (trimmed[0] == '\0')
		return NULL;
	if (g_utf8_strlen(trimmed, -1) > LF_STEED_NAME_MAX)
		return g_utf8_substring(trimmed, 0, LF_STEED_NAME_MAX);
	return g_steal_pointer(&trimmed);
}

static LfSteed *
steed_alloc(LfSteedKind kind)
{
	LfSteed *steed;

	steed = g_new0(LfSteed, 1);
	steed->ref_count = 1;
	steed->kind = kind;
	steed->state = LF_STEED_STATE_FOLLOWING;
	steed->stamina = 100.0;
	steed->condition = 100.0;
	steed->health = 100.0;
	steed->map_x = -1;
	steed->map_y = -1;
	return steed;
}

LfSteed *
lf_steed_new_horse(
	const gchar *name,
	LfHorseCoat  coat
){
	LfSteed *steed;
	gchar *clean;

	steed = steed_alloc(LF_STEED_KIND_HORSE);
	clean = clean_name(name);
	steed->name = clean != NULL ? clean : g_strdup("Horse");
	steed->coat = (gint)coat >= 0 && (gint)coat < LF_HORSE_COAT_COUNT ? coat : LF_HORSE_COAT_BAY;
	steed->bond = 25.0;
	return steed;
}

/* the coats the known rare mounts wear (any other id is hashed) */
static const struct {
	const gchar *id;
	LfHorseCoat  coat;
} rare_coats[] = {
	{ "ash-courser", LF_HORSE_COAT_GREY },
	{ "ember-stallion", LF_HORSE_COAT_CHESTNUT },
	{ "night-palfrey", LF_HORSE_COAT_BLACK },
	{ "frost-charger", LF_HORSE_COAT_WHITE },
	{ "sun-mare", LF_HORSE_COAT_PALOMINO }
};

LfSteed *
lf_steed_new_rare(const gchar *id)
{
	g_autoptr(GString) name = NULL;
	LfSteed *steed;
	LfHorseCoat coat;
	gboolean word_start;
	guint32 hash;
	guint i;

	g_return_val_if_fail(id != NULL && id[0] != '\0', NULL);

	/* --- the coat: a known id's own, else a stable pick from a hash --- */
	hash = 5381;
	for (i = 0; id[i] != '\0'; i++)
		hash = hash * 33u + (guint32)(guchar)id[i];
	coat = (LfHorseCoat)(hash % LF_HORSE_COAT_COUNT);
	for (i = 0; i < G_N_ELEMENTS(rare_coats); i++)
		if (g_strcmp0(rare_coats[i].id, id) == 0)
			coat = rare_coats[i].coat;

	/* --- the name: the id's words, each capitalised --- */
	name = g_string_new(NULL);
	word_start = TRUE;
	for (i = 0; id[i] != '\0'; i++) {
		if (id[i] == '-' || id[i] == '_' || id[i] == ' ') {
			g_string_append_c(name, ' ');
			word_start = TRUE;
			continue;
		}
		g_string_append_c(name, word_start ? g_ascii_toupper(id[i]) : id[i]);
		word_start = FALSE;
	}
	steed = lf_steed_new_horse(name->str, coat);
	steed->bond = 100.0;
	steed->rarity = LF_STEED_RARITY_RARE;
	return steed;
}

LfSteed *
lf_steed_new_wagon(LfWagonSize size)
{
	LfSteed *steed;

	steed = steed_alloc(LF_STEED_KIND_WAGON);
	steed->size = size <= LF_WAGON_SIZE_LARGE ? size : LF_WAGON_SIZE_MEDIUM;
	steed->name = g_strdup(lf_wagon_size_get_name(steed->size));
	return steed;
}

LfSteed *
lf_steed_copy(const LfSteed *self)
{
	LfSteed *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = g_new(LfSteed, 1);
	memcpy(copy, self, sizeof(*copy));
	copy->ref_count = 1;
	copy->name = g_strdup(self->name);
	copy->place = g_strdup(self->place);
	return copy;
}

LfSteed *
lf_steed_ref(LfSteed *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_steed_unref(LfSteed *self)
{
	g_return_if_fail(self != NULL);
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->name);
		g_free(self->place);
		g_free(self);
	}
}

/* ================================================================== */
/* The laws                                                           */
/* ================================================================== */

static gdouble
clamp100(gdouble value)
{
	if (!isfinite(value))
		return 0.0;
	return CLAMP(value, 0.0, 100.0);
}

/*
 * lf_steed_care_advance:
 * Riding drains, standing restores; the stable feeds.  Hunger comes
 * first so a long step's neglect is judged on the hunger it ends with.
 */
void
lf_steed_care_advance(
	LfSteed *steed,
	gdouble  hours,
	gdouble  ridden_km
){
	gdouble rest;

	g_return_if_fail(steed != NULL);

	if (steed->kind != LF_STEED_KIND_HORSE)
		return;
	if (!(hours > 0.0))
		hours = 0.0;
	if (!(ridden_km > 0.0))
		ridden_km = 0.0;

	/* --- G2: wounds mend (faster in a stable) --- */
	steed->health = clamp100(steed->health + LF_STEED_HEAL_PER_HOUR * hours *
	                         (steed->state == LF_STEED_STATE_STABLED ? 4.0 : 1.0));

	/* --- the stable: fed and rested --- */
	if (steed->state == LF_STEED_STATE_STABLED) {
		steed->hunger = 0.0;
		steed->stamina = clamp100(steed->stamina + 2.0 * LF_STEED_STAMINA_REST_PER_HOUR * hours);
		return;
	}

	/* --- hunger, and neglect past the threshold --- */
	steed->hunger = clamp100(steed->hunger + LF_STEED_HUNGER_PER_HOUR * hours);
	if (steed->hunger >= LF_STEED_NEGLECT_HUNGER)
		steed->bond = clamp100(steed->bond - LF_STEED_NEGLECT_BOND_PER_HOUR * hours);

	/* --- riding spends, standing restores --- */
	if (ridden_km > 0.0) {
		steed->stamina = clamp100(steed->stamina - LF_STEED_STAMINA_PER_KM * ridden_km *
		                          (steed->hunger > 75.0 ? 1.5 : 1.0));
		steed->bond = clamp100(steed->bond + LF_STEED_BOND_PER_KM * ridden_km);
		steed->distance += ridden_km * 1000.0;
	} else {
		rest = LF_STEED_STAMINA_REST_PER_HOUR;
		if (steed->hunger >= LF_STEED_NEGLECT_HUNGER)
			rest *= 0.25;
		else if (steed->hunger >= 60.0)
			rest *= 0.5;
		steed->stamina = clamp100(steed->stamina + rest * hours);
	}
}

gdouble
lf_steed_get_speed_factor(const LfSteed *steed)
{
	gdouble stamina;
	gdouble hunger;
	gdouble bond;

	g_return_val_if_fail(steed != NULL, 1.0);

	if (steed->kind != LF_STEED_KIND_HORSE)
		return 1.0;
	stamina = steed->stamina >= 25.0 ? 1.0 : 0.6 + 0.4 * clamp100(steed->stamina) / 25.0;
	hunger = steed->hunger <= 50.0 ? 1.0 : 1.0 - 0.3 * (clamp100(steed->hunger) - 50.0) / 50.0;
	bond = 0.95 + 0.1 * clamp100(steed->bond) / 100.0;
	/* G2: a hurt horse goes slower: from half its health down to half its pace */
	return stamina * hunger * bond * (steed->health >= 50.0 ? 1.0 : 0.5 + clamp100(steed->health) / 100.0);
}

void
lf_steed_feed(
	LfSteed *steed,
	gdouble  amount,
	gdouble  bond
){
	g_return_if_fail(steed != NULL);

	if (steed->kind != LF_STEED_KIND_HORSE)
		return;
	steed->hunger = clamp100(steed->hunger - MAX(amount, 0.0));
	steed->bond = clamp100(steed->bond + MAX(bond, 0.0));
}

gdouble
lf_steed_item_feed_value(LfItem *item)
{
	LfItemGroup group;

	if (item == NULL || !LF_IS_ITEM(item))
		return 0.0;
	group = lf_item_get_group(item);
	/* fodder: the plant ingredients (roots, leaves, grain, berries) */
	if (group == LF_ITEM_GROUP_PLANT_INGREDIENTS1 || group == LF_ITEM_GROUP_PLANT_INGREDIENTS2)
		return 20.0;
	return 0.0;
}

/* capacity, pace, price, wear per km, repair per point, name */
typedef struct {
	gdouble      capacity;
	gdouble      speed;
	gint         price;
	gdouble      wear;
	gdouble      repair;
	const gchar *name;
} WagonRow;

static const WagonRow wagon_rows[] = {
	{ 400.0, 1.15, 1500, 1.5, 3.0, "Cart" },
	{ LF_TRANSPORT_WAGON_KG_LIMIT, 1.0, 3000, 1.0, 5.0, "Wagon" },
	{ 1500.0, 0.8, 8000, 0.8, 9.0, "Caravan" }
};

static const WagonRow *
wagon_row(LfWagonSize size)
{
	return &wagon_rows[(guint)size <= (guint)LF_WAGON_SIZE_LARGE ? (guint)size : 1u];
}

gdouble
lf_wagon_size_get_capacity(LfWagonSize size)
{
	return wagon_row(size)->capacity;
}

gdouble
lf_wagon_size_get_speed(LfWagonSize size)
{
	return wagon_row(size)->speed;
}

gint
lf_wagon_size_get_price(LfWagonSize size)
{
	return wagon_row(size)->price;
}

gdouble
lf_wagon_size_get_wear(LfWagonSize size)
{
	return wagon_row(size)->wear;
}

const gchar *
lf_wagon_size_get_name(LfWagonSize size)
{
	return wagon_row(size)->name;
}

gboolean
lf_wagon_size_has_caravan(LfWagonSize size)
{
	return size == LF_WAGON_SIZE_LARGE;
}

gdouble
lf_wagon_get_speed_factor(
	LfWagonSize size,
	gdouble     condition
){
	gdouble state;

	condition = clamp100(condition);
	if (condition <= 0.0)
		return 0.0;
	state = condition >= 50.0 ? 1.0 : 0.75 + 0.25 * condition / 50.0;
	return lf_wagon_size_get_speed(size) * state;
}

void
lf_wagon_wear(
	LfSteed *steed,
	gdouble  km
){
	g_return_if_fail(steed != NULL);

	if (steed->kind != LF_STEED_KIND_WAGON || !(km > 0.0))
		return;
	steed->condition = clamp100(steed->condition - lf_wagon_size_get_wear(steed->size) * km);
	steed->distance += km * 1000.0;
}

gint
lf_wagon_get_repair_cost(
	LfWagonSize size,
	gdouble     condition
){
	gdouble missing;

	missing = 100.0 - clamp100(condition);
	if (missing <= 0.0)
		return 0;
	return (gint)ceil(missing * wagon_row(size)->repair);
}

/* name, price, dark and light ends of the ramp */
typedef struct {
	const gchar *name;
	gint         price;
	guint8       dark[3];
	guint8       light[3];
} CoatRow;

static const CoatRow coat_rows[LF_HORSE_COAT_COUNT] = {
	{ "Bay", 3000, { 0, 0, 0 }, { 0, 0, 0 } },
	{ "Chestnut", 3000, { 60, 20, 8 }, { 225, 115, 60 } },
	{ "Black", 3500, { 8, 8, 10 }, { 95, 90, 96 } },
	{ "Grey", 3500, { 40, 40, 44 }, { 218, 218, 222 } },
	{ "White", 4000, { 120, 118, 112 }, { 255, 255, 250 } },
	{ "Dun", 3000, { 70, 55, 30 }, { 236, 205, 150 } },
	{ "Palomino", 4000, { 90, 60, 15 }, { 255, 218, 125 } }
};

static const CoatRow *
coat_row(LfHorseCoat coat)
{
	return &coat_rows[(guint)coat < LF_HORSE_COAT_COUNT ? (guint)coat : 0u];
}

const gchar *
lf_horse_coat_get_name(LfHorseCoat coat)
{
	return coat_row(coat)->name;
}

gint
lf_horse_coat_get_price(LfHorseCoat coat)
{
	return coat_row(coat)->price;
}

/*
 * lf_horse_coat_recolour_palette:
 * A warm brown is a colour whose red leads blue by a clear margin (hue
 * between red and yellow) and that is not near grey; its luminance
 * picks the place on the coat's ramp, so the art's shading stays.
 */
LfPalette *
lf_horse_coat_recolour_palette(
	LfPalette   *palette,
	LfHorseCoat  coat
){
	g_autoptr(GBytes) bytes = NULL;
	const CoatRow *row;
	const guint8 *src;
	guint8 *dst;
	guint i;

	g_return_val_if_fail(palette != NULL, NULL);

	src = lf_palette_get_data(palette);
	dst = (guint8 *)g_malloc(768);
	memcpy(dst, src, 768);
	row = coat_row(coat);
	if (coat != LF_HORSE_COAT_BAY) {
		/* index 0 is the transparent colour of billboards */
		for (i = 1; i < 256; i++) {
			gint r;
			gint g;
			gint b;
			gint top;
			gint bottom;
			gdouble y;
			gdouble t;
			guint c;

			r = src[i * 3];
			g = src[i * 3 + 1];
			b = src[i * 3 + 2];
			top = MAX(r, MAX(g, b));
			bottom = MIN(r, MIN(g, b));
			if (top < 12 || top - bottom < 18 || r < g || r - b < 18)
				continue;
			y = 0.299 * r + 0.587 * g + 0.114 * b;
			t = CLAMP(y / 190.0, 0.0, 1.0);
			for (c = 0; c < 3; c++)
				dst[i * 3 + c] = (guint8)CLAMP((gdouble)row->dark[c] +
				                               ((gdouble)row->light[c] - (gdouble)row->dark[c]) * t,
				                               0.0, 255.0);
		}
	}
	bytes = g_bytes_new_take(dst, 768);
	return lf_palette_new_from_bytes(bytes, 1, NULL);
}

/* the yaw (degrees) of a direction, 0 towards +Z */
static gfloat
yaw_of(
	gfloat dx,
	gfloat dz
){
	if (fabsf(dx) < 1e-5f && fabsf(dz) < 1e-5f)
		return 0.0f;
	return atan2f(dx, dz) * (gfloat)(180.0 / G_PI);
}

/* the height at (x, z), or FALSE */
static gboolean
ground_at(
	LfSteedGroundFunc  ground,
	gpointer           user_data,
	gfloat             x,
	gfloat             z,
	gfloat            *out
){
	return ground != NULL && ground(x, z, out, user_data);
}

/* a step from @from by (@dx, @dz): FALSE when the rise is too steep */
static gboolean
try_step(
	const gfloat      *from,
	gfloat             dx,
	gfloat             dz,
	LfSteedGroundFunc  ground,
	gpointer           user_data,
	gfloat             fallback_y,
	gfloat            *out
){
	gfloat length;
	gfloat height;

	out[0] = from[0] + dx;
	out[2] = from[2] + dz;
	length = sqrtf(dx * dx + dz * dz);
	if (!ground_at(ground, user_data, out[0], out[2], &height)) {
		out[1] = ground != NULL ? from[1] : fallback_y;
		return TRUE;
	}
	if (length > 1e-5f && (height - from[1]) / length > LF_STEED_MAX_SLOPE)
		return FALSE;
	out[1] = height;
	return TRUE;
}

/*
 * lf_steed_follow_step:
 * Straight at the leader; a blocked direct step tries its X and Z parts
 * alone (sliding along a wall of rock); farther than the snap distance
 * it lands behind the leader.
 */
LfSteedStep
lf_steed_follow_step(
	gfloat             *position,
	gfloat             *heading,
	const gfloat       *leader,
	gfloat              leader_heading,
	gfloat              distance,
	gdouble             delta,
	LfSteedGroundFunc   ground,
	gpointer            user_data
){
	gfloat dx;
	gfloat dz;
	gfloat d;
	gfloat excess;
	gfloat speed;
	gfloat step;
	gfloat ux;
	gfloat uz;
	gfloat next[3];
	gfloat rad;
	gfloat height;

	g_return_val_if_fail(position != NULL && heading != NULL && leader != NULL, LF_STEED_STEP_IDLE);

	if (!(distance >= 0.0f))
		distance = 0.0f;
	dx = leader[0] - position[0];
	dz = leader[2] - position[2];
	d = sqrtf(dx * dx + dz * dz);

	/* --- too far: behind the leader --- */
	if (!isfinite(d) || d > LF_STEED_SNAP_DISTANCE) {
		rad = leader_heading * (gfloat)(G_PI / 180.0);
		position[0] = leader[0] - sinf(rad) * distance;
		position[2] = leader[2] - cosf(rad) * distance;
		position[1] = leader[1];
		if (ground_at(ground, user_data, position[0], position[2], &height))
			position[1] = height;
		*heading = leader_heading;
		return LF_STEED_STEP_SNAPPED;
	}

	/* --- close enough --- */
	excess = d - distance;
	if (excess <= LF_STEED_FOLLOW_SLACK || !(delta > 0.0))
		return LF_STEED_STEP_IDLE;

	/* --- walk: faster the farther, never past the stop point --- */
	speed = MIN(1.5f + excess * 1.2f, LF_STEED_RUN_SPEED);
	step = MIN(speed * (gfloat)delta, excess);
	ux = dx / d;
	uz = dz / d;
	if (!try_step(position, ux * step, uz * step, ground, user_data, leader[1], next) &&
	    !(fabsf(ux) > 1e-3f &&
	      try_step(position, (ux > 0.0f ? 1.0f : -1.0f) * step * fabsf(ux), 0.0f, ground, user_data,
	               leader[1], next)) &&
	    !(fabsf(uz) > 1e-3f &&
	      try_step(position, 0.0f, (uz > 0.0f ? 1.0f : -1.0f) * step * fabsf(uz), ground, user_data,
	               leader[1], next)))
		return LF_STEED_STEP_BLOCKED;
	*heading = yaw_of(next[0] - position[0], next[2] - position[2]);
	memcpy(position, next, sizeof(next));
	return LF_STEED_STEP_MOVED;
}

/* ================================================================== */
/* LfSteedOffer                                                       */
/* ================================================================== */

G_DEFINE_BOXED_TYPE(LfSteedOffer, lf_steed_offer, lf_steed_offer_ref, lf_steed_offer_unref)

LfSteedOffer *
lf_steed_offer_ref(LfSteedOffer *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_steed_offer_unref(LfSteedOffer *self)
{
	g_return_if_fail(self != NULL);
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->label);
		g_free(self);
	}
}

/* ================================================================== */
/* The object                                                         */
/* ================================================================== */

static void
lf_steeds_dispose(GObject *object)
{
	LfSteeds *self;

	self = LF_STEEDS(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	if (self->config != NULL) {
		g_clear_signal_handler(&self->config_id, self->config);
		g_clear_object(&self->config);
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	if (self->view != NULL && self->view_free != NULL)
		self->view_free(self->view);
	self->view = NULL;
	G_OBJECT_CLASS(lf_steeds_parent_class)->dispose(object);
}

static void
lf_steeds_finalize(GObject *object)
{
	LfSteeds *self;

	self = LF_STEEDS(object);
	g_ptr_array_unref(self->steeds);
	g_hash_table_unref(self->cargo);
	g_free(self->owner);
	G_OBJECT_CLASS(lf_steeds_parent_class)->finalize(object);
}

static void
lf_steeds_class_init(LfSteedsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_steeds_dispose;
	object_class->finalize = lf_steeds_finalize;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	/**
	 * LfSteeds::yard-activated:
	 * @steeds: the #LfSteeds
	 * @kind: the #LfSteedYardKind of the post
	 *
	 * The player activated a yard's post (the windowed game opens the
	 * yard's window).
	 */
	signals[SIGNAL_YARD_ACTIVATED] = g_signal_new("yard-activated", G_TYPE_FROM_CLASS(klass),
	                                              G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                              G_TYPE_NONE, 1, LF_TYPE_STEED_YARD_KIND);
}

static void
lf_steeds_init(LfSteeds *self)
{
	self->steeds = g_ptr_array_new_with_free_func((GDestroyNotify)lf_steed_unref);
	self->cargo = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_object_unref);
	self->next_id = 1;
}

void
lf_steeds_emit_changed(LfSteeds *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

static gboolean
config_bool(
	LfSteeds    *self,
	const gchar *name
){
	gboolean value;

	if (self->config == NULL)
		return FALSE;
	value = FALSE;
	g_object_get(self->config, name, &value, NULL);
	return value;
}

static gdouble
config_double(
	LfSteeds    *self,
	const gchar *name,
	gdouble      fallback
){
	gdouble value;

	if (self->config == NULL)
		return fallback;
	value = fallback;
	g_object_get(self->config, name, &value, NULL);
	return value;
}

gboolean
lf_steeds_is_enabled(LfSteeds *self)
{
	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);
	return config_bool(self, "steeds-enabled");
}

LfSteed *
lf_steeds_find(
	LfSteeds *self,
	guint     id
){
	guint i;

	for (i = 0; id != 0 && i < self->steeds->len; i++) {
		LfSteed *steed;

		steed = (LfSteed *)g_ptr_array_index(self->steeds, i);
		if (steed->id == id)
			return steed;
	}
	return NULL;
}

static LfTransport *
transport_of(LfSteeds *self)
{
	return self->session != NULL ? lf_transport_get_for_session(self->session) : NULL;
}

static LfWorld *
world_of(LfSteeds *self)
{
	return self->session != NULL ? lf_session_get_world(self->session) : NULL;
}

static LfStreamingPlan *
plan_of(LfSteeds *self)
{
	LfWorld *world;

	world = world_of(self);
	if (world == NULL || lf_world_get_overworld(world) == NULL)
		return NULL;
	return lf_overworld_get_streaming_plan(lf_world_get_overworld(world));
}

gboolean
lf_steeds_player_outside(
	LfSteeds *self,
	gfloat   *out_feet
){
	LfWorld *world;

	world = world_of(self);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR || plan_of(self) == NULL)
		return FALSE;
	if (out_feet != NULL)
		lf_session_get_player_position(self->session, out_feet);
	return TRUE;
}

gboolean
lf_steeds_resolve(
	LfSteeds      *self,
	const LfSteed *steed,
	gfloat        *out_feet
){
	LfStreamingPlan *plan;

	if (steed->state == LF_STEED_STATE_RIDDEN)
		return lf_steeds_player_outside(self, out_feet);
	if (steed->state == LF_STEED_STATE_STABLED || !steed->has_position ||
	    !lf_steeds_player_outside(self, NULL))
		return FALSE;
	plan = plan_of(self);
	lf_streaming_plan_world_to_engine(plan, steed->position[0], steed->position[2], out_feet);
	out_feet[1] = (gfloat)steed->position[1];
	return TRUE;
}

void
lf_steeds_store(
	LfSteeds     *self,
	LfSteed      *steed,
	const gfloat *feet
){
	LfStreamingPlan *plan;
	gint map_x;
	gint map_y;

	plan = plan_of(self);
	if (plan == NULL)
		return;
	lf_streaming_plan_engine_to_world(plan, feet, &steed->position[0], &steed->position[2]);
	steed->position[1] = feet[1];
	steed->has_position = TRUE;
	lf_streaming_plan_engine_to_map_pixel(plan, feet, &map_x, &map_y);
	steed->map_x = map_x;
	steed->map_y = map_y;
}

gchar *
lf_steeds_place_name(LfSteeds *self)
{
	LfWorld *world;
	LfOverworld *overworld;
	LfLocation *location;

	world = world_of(self);
	if (world == NULL)
		return NULL;
	location = lf_world_get_location(world);
	if (location == NULL && (overworld = lf_world_get_overworld(world)) != NULL)
		location = lf_overworld_get_current_location(overworld);
	return location != NULL ? g_strdup(lf_location_get_name(location)) : NULL;
}

/* the ground of the streamed world */
static gboolean
world_ground(
	gfloat    x,
	gfloat    z,
	gfloat   *out_height,
	gpointer  user_data
){
	return lf_overworld_get_ground_height(LF_OVERWORLD(user_data), x, z, out_height);
}

/* places @steed by the player: the horse to one side, a wagon behind */
static gboolean
place_beside(
	LfSteeds *self,
	LfSteed  *steed,
	guint     slot
){
	LfOverworld *overworld;
	gfloat feet[3];
	gfloat yaw;
	gfloat rad;
	gfloat side;
	gfloat behind;
	gfloat height;

	if (!lf_steeds_player_outside(self, feet))
		return FALSE;
	yaw = 0.0f;
	lf_session_get_player_look(self->session, &yaw, NULL);
	rad = yaw * (gfloat)(G_PI / 180.0);
	side = steed->kind == LF_STEED_KIND_HORSE ? BESIDE_SIDE + (gfloat)slot * FOLLOW_SPACING : 0.0f;
	behind = steed->kind == LF_STEED_KIND_WAGON ? BESIDE_BEHIND + (gfloat)slot * FOLLOW_SPACING * 2.0f : 0.0f;
	/* beside the facing (90 degrees off it), behind it */
	feet[0] += cosf(rad) * side - sinf(rad) * behind;
	feet[2] += -sinf(rad) * side - cosf(rad) * behind;
	overworld = lf_world_get_overworld(world_of(self));
	if (overworld != NULL && lf_overworld_get_ground_height(overworld, feet[0], feet[2], &height))
		feet[1] = height;
	steed->heading = yaw;
	lf_steeds_store(self, steed, feet);
	return TRUE;
}

gboolean
lf_steeds_place_beside(
	LfSteeds  *self,
	guint      id,
	GError   **error
){
	LfSteed *steed;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);

	steed = lf_steeds_find(self, id);
	if (steed == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no steed %u", id);
		return FALSE;
	}
	if (!place_beside(self, steed, 0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Your steeds wait outside.");
		return FALSE;
	}
	lf_steeds_emit_changed(self);
	return TRUE;
}

/* --- the items --- */

static LfItemCollection *
player_items(LfSteeds *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? lf_entity_get_items(LF_ENTITY(player)) : NULL;
}

static LfItem *
find_transport_item(
	LfSteeds *self,
	gint      index
){
	LfItemCollection *items;
	guint i;

	items = player_items(self);
	for (i = 0; items != NULL && i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_item_get_group(item) == LF_ITEM_GROUP_TRANSPORTATION &&
		    lf_item_get_group_index(item) == index)
			return item;
	}
	return NULL;
}

/* gives (or takes) the horse or cart item without reconciling */
static void
set_transport_item(
	LfSteeds *self,
	gint      index,
	gboolean  present
){
	g_autoptr(LfItem) item = NULL;
	LfItemCollection *items;
	LfItem *held;

	items = player_items(self);
	if (items == NULL)
		return;
	held = find_transport_item(self, index);
	self->reconciling = TRUE;
	if (present && held == NULL) {
		item = lf_item_new(lf_session_get_item_templates(self->session), LF_ITEM_GROUP_TRANSPORTATION,
		                   index, NULL);
		if (item != NULL)
			lf_item_collection_add(items, item);
	} else if (!present && held != NULL) {
		lf_item_collection_remove(items, held);
	}
	self->reconciling = FALSE;
}

void
lf_steeds_set_item(
	LfSteeds    *self,
	LfSteedKind  kind,
	gboolean     present
){
	set_transport_item(self, kind == LF_STEED_KIND_HORSE ? ITEM_HORSE : ITEM_CART, present);
}

/* the next owned steed of @kind that may become active, 0 for none */
static guint
next_of_kind(
	LfSteeds    *self,
	LfSteedKind  kind,
	guint        skip
){
	guint i;

	for (i = 0; i < self->steeds->len; i++) {
		LfSteed *steed;

		steed = (LfSteed *)g_ptr_array_index(self->steeds, i);
		if (steed->kind == kind && steed->id != skip && steed->state != LF_STEED_STATE_STABLED)
			return steed->id;
	}
	return 0;
}

/* --- the transport's rules --- */

gdouble
lf_steeds_get_ride_factor(
	LfSteeds        *self,
	LfTransportMode  mode
){
	LfSteed *horse;
	LfSteed *wagon;
	gdouble factor;

	g_return_val_if_fail(LF_IS_STEEDS(self), 1.0);

	if (!lf_steeds_is_enabled(self))
		return 1.0;
	factor = 1.0;
	horse = lf_steeds_find(self, self->active_horse);
	if (horse != NULL && config_bool(self, "steeds-care"))
		factor = lf_steed_get_speed_factor(horse);
	/* gaps (G10): a rare mount's gait (steeds.rare-edge percent, 0 = the bond only) */
	if (horse != NULL && horse->rarity == LF_STEED_RARITY_RARE && self->config != NULL) {
		gint edge;

		edge = 0;
		g_object_get(self->config, "steeds-rare-edge", &edge, NULL);
		factor *= 1.0 + (gdouble)CLAMP(edge, 0, 50) / 100.0;
	}
	if (mode == LF_TRANSPORT_MODE_CART) {
		wagon = lf_steeds_find(self, self->active_wagon);
		if (wagon != NULL)
			factor *= MAX(lf_wagon_get_speed_factor(wagon->size, wagon->condition), 0.05);
	}
	return factor;
}

/* the transport follows the active steeds */
static void
apply_transport(LfSteeds *self)
{
	LfTransport *transport;
	LfSteed *wagon;

	transport = transport_of(self);
	if (transport == NULL)
		return;
	lf_transport_set_ride_scale(transport, LF_TRANSPORT_MODE_HORSE,
	                            (gfloat)lf_steeds_get_ride_factor(self, LF_TRANSPORT_MODE_HORSE));
	lf_transport_set_ride_scale(transport, LF_TRANSPORT_MODE_CART,
	                            (gfloat)lf_steeds_get_ride_factor(self, LF_TRANSPORT_MODE_CART));
	wagon = lf_steeds_is_enabled(self) ? lf_steeds_find(self, self->active_wagon) : NULL;
	lf_transport_set_wagon_kg_limit(transport, wagon != NULL ? lf_wagon_size_get_capacity(wagon->size) :
	                                LF_TRANSPORT_WAGON_KG_LIMIT);
}

/* the steed's state as the refusal names it */
static gboolean
steed_with_player(
	LfSteeds  *self,
	LfSteed   *steed,
	GError   **error
){
	LfWorld *world;

	if (steed->state == LF_STEED_STATE_STABLED) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is stabled in %s.", steed->name,
		            steed->place != NULL ? steed->place : "a town");
		return FALSE;
	}
	world = world_of(self);
	if (world != NULL && lf_world_get_space(world) == LF_SPACE_EXTERIOR && steed->has_position &&
	    !lf_steeds_is_near(self, steed->id, LF_STEED_REACH)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is too far away.", steed->name);
		return FALSE;
	}
	return TRUE;
}

static LfHookDecision
transport_check(
	LfTransport  *transport,
	const gchar  *what,
	GError      **error,
	gpointer      user_data
){
	LfSteeds *self;
	LfSteed *horse;
	LfSteed *wagon;
	LfWorld *world;
	const gchar *custom;

	(void)transport;
	self = LF_STEEDS(user_data);
	if (!lf_steeds_is_enabled(self))
		return LF_HOOK_DECISION_NO_OPINION;
	horse = lf_steeds_find(self, self->active_horse);
	wagon = lf_steeds_find(self, self->active_wagon);
	world = world_of(self);

	if (g_strcmp0(what, "wagon") == 0) {
		custom = world != NULL ? lf_world_get_custom_interior(world) : NULL;
		if (custom != NULL && g_str_has_prefix(custom, LF_STEEDS_CARAVAN ":"))
			return LF_HOOK_DECISION_ALLOW;
		if (wagon == NULL || world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR)
			return LF_HOOK_DECISION_NO_OPINION;
		if (wagon->state == LF_STEED_STATE_STABLED || !lf_steeds_is_near(self, wagon->id, LF_STEED_REACH)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Your %s is too far away.",
			            lf_wagon_size_get_name(wagon->size));
			return LF_HOOK_DECISION_DENY;
		}
		return LF_HOOK_DECISION_ALLOW;
	}

	/* mounting: the horse (and the cart's wagon) must be here */
	if (horse != NULL && !steed_with_player(self, horse, error))
		return LF_HOOK_DECISION_DENY;
	if (horse == NULL && self->steeds->len > 0 && lf_steeds_get_count(self, LF_STEED_KIND_HORSE) > 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Your horses are stabled.");
		return LF_HOOK_DECISION_DENY;
	}
	if (g_strcmp0(what, "cart") == 0 && wagon != NULL) {
		if (!steed_with_player(self, wagon, error))
			return LF_HOOK_DECISION_DENY;
		if (wagon->condition <= 0.0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "Your %s is broken; a wagon yard can mend it.",
			            lf_wagon_size_get_name(wagon->size));
			return LF_HOOK_DECISION_DENY;
		}
	}
	return LF_HOOK_DECISION_NO_OPINION;
}

/* --- owning --- */

guint
lf_steeds_get_count(
	LfSteeds    *self,
	LfSteedKind  kind
){
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_STEEDS(self), 0);

	count = 0;
	for (i = 0; i < self->steeds->len; i++)
		if (((LfSteed *)g_ptr_array_index(self->steeds, i))->kind == kind)
			count++;
	return count;
}

guint
lf_steeds_own(
	LfSteeds  *self,
	LfSteed   *steed,
	GError   **error
){
	LfSteed *owned;
	guint slot;

	if (steed->kind != LF_STEED_KIND_HORSE && steed->kind != LF_STEED_KIND_WAGON) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a steed");
		return 0;
	}
	if (self->steeds->len >= LF_STEEDS_MAX) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You cannot keep more than %d steeds.",
		            LF_STEEDS_MAX);
		return 0;
	}
	owned = lf_steed_copy(steed);
	owned->id = self->next_id++;
	if (owned->name == NULL || owned->name[0] == '\0') {
		g_free(owned->name);
		owned->name = g_strdup(owned->kind == LF_STEED_KIND_HORSE ? "Horse" :
		                       lf_wagon_size_get_name(owned->size));
	}
	owned->stamina = clamp100(owned->stamina);
	owned->hunger = clamp100(owned->hunger);
	owned->bond = clamp100(owned->bond);
	owned->condition = clamp100(owned->condition);
	if (owned->state == LF_STEED_STATE_RIDDEN)
		owned->state = LF_STEED_STATE_FOLLOWING;
	slot = lf_steeds_get_count(self, owned->kind);
	g_ptr_array_add(self->steeds, owned);
	if (owned->state != LF_STEED_STATE_STABLED && !owned->has_position)
		place_beside(self, owned, slot);

	/* the first of its kind: active, with its item */
	if (owned->kind == LF_STEED_KIND_HORSE && self->active_horse == 0 &&
	    owned->state != LF_STEED_STATE_STABLED) {
		self->active_horse = owned->id;
		set_transport_item(self, ITEM_HORSE, TRUE);
	} else if (owned->kind == LF_STEED_KIND_WAGON && self->active_wagon == 0 &&
	           owned->state != LF_STEED_STATE_STABLED) {
		self->active_wagon = owned->id;
		set_transport_item(self, ITEM_CART, TRUE);
	} else if (owned->kind == LF_STEED_KIND_WAGON) {
		g_hash_table_insert(self->cargo, GUINT_TO_POINTER(owned->id), lf_item_collection_new());
	}
	apply_transport(self);
	lf_steeds_emit_changed(self);
	return owned->id;
}

guint
lf_steeds_add(
	LfSteeds  *self,
	LfSteed   *steed,
	GError   **error
){
	g_return_val_if_fail(LF_IS_STEEDS(self), 0);
	g_return_val_if_fail(steed != NULL, 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	if (!lf_steeds_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "steeds.enabled is off");
		return 0;
	}
	return lf_steeds_own(self, steed, error);
}

/* the cargo collection of an owned wagon */
LfItemCollection *
lf_steeds_get_cargo(
	LfSteeds *self,
	guint     id
){
	LfSteed *steed;
	LfTransport *transport;

	g_return_val_if_fail(LF_IS_STEEDS(self), NULL);

	steed = lf_steeds_find(self, id);
	if (steed == NULL || steed->kind != LF_STEED_KIND_WAGON)
		return NULL;
	if (id == self->active_wagon) {
		transport = transport_of(self);
		return transport != NULL ? lf_container_get_items(lf_transport_get_wagon(transport)) : NULL;
	}
	if (!g_hash_table_contains(self->cargo, GUINT_TO_POINTER(id)))
		g_hash_table_insert(self->cargo, GUINT_TO_POINTER(id), lf_item_collection_new());
	return (LfItemCollection *)g_hash_table_lookup(self->cargo, GUINT_TO_POINTER(id));
}

/* moves the active wagon's cargo out and @id's in */
static void
swap_wagon(
	LfSteeds *self,
	guint     id
){
	LfTransport *transport;
	LfItemCollection *wagon;
	LfItemCollection *kept;

	transport = transport_of(self);
	if (transport == NULL || id == self->active_wagon)
		return;
	wagon = lf_container_get_items(lf_transport_get_wagon(transport));
	if (self->active_wagon != 0) {
		kept = lf_item_collection_new();
		lf_item_collection_transfer_all(wagon, kept);
		g_hash_table_replace(self->cargo, GUINT_TO_POINTER(self->active_wagon), kept);
	}
	if (id != 0) {
		kept = (LfItemCollection *)g_hash_table_lookup(self->cargo, GUINT_TO_POINTER(id));
		if (kept != NULL)
			lf_item_collection_transfer_all(kept, wagon);
		g_hash_table_remove(self->cargo, GUINT_TO_POINTER(id));
	}
	self->active_wagon = id;
}

gboolean
lf_steeds_set_active(
	LfSteeds  *self,
	guint      id,
	GError   **error
){
	LfTransport *transport;
	LfSteed *steed;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);

	steed = lf_steeds_find(self, id);
	if (steed == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no steed %u", id);
		return FALSE;
	}
	if (steed->state == LF_STEED_STATE_STABLED) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is stabled in %s.", steed->name,
		            steed->place != NULL ? steed->place : "a town");
		return FALSE;
	}
	transport = transport_of(self);
	if (transport != NULL && lf_transport_is_riding(transport)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Dismount first.");
		return FALSE;
	}
	if (steed->kind == LF_STEED_KIND_HORSE) {
		self->active_horse = id;
		set_transport_item(self, ITEM_HORSE, TRUE);
	} else {
		swap_wagon(self, id);
		set_transport_item(self, ITEM_CART, TRUE);
	}
	apply_transport(self);
	lf_steeds_emit_changed(self);
	return TRUE;
}

gboolean
lf_steeds_remove(
	LfSteeds  *self,
	guint      id,
	GError   **error
){
	LfItemCollection *cargo;
	LfSteed *steed;
	guint next;
	guint i;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);

	steed = lf_steeds_find(self, id);
	if (steed == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no steed %u", id);
		return FALSE;
	}
	if (steed->state == LF_STEED_STATE_RIDDEN) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Dismount first.");
		return FALSE;
	}
	if (steed->kind == LF_STEED_KIND_WAGON) {
		cargo = lf_steeds_get_cargo(self, id);
		next = next_of_kind(self, LF_STEED_KIND_WAGON, id);
		if (cargo != NULL && lf_item_collection_get_count(cargo) > 0 && next == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Empty the %s first.", steed->name);
			return FALSE;
		}
		if (id == self->active_wagon) {
			swap_wagon(self, next);
			/* the old wagon's load rides on in the next one */
			if (next != 0 && g_hash_table_contains(self->cargo, GUINT_TO_POINTER(id))) {
				lf_item_collection_transfer_all(
					(LfItemCollection *)g_hash_table_lookup(self->cargo, GUINT_TO_POINTER(id)),
					lf_steeds_get_cargo(self, next));
			}
			set_transport_item(self, ITEM_CART, next != 0);
		} else if (cargo != NULL && next != 0 && lf_item_collection_get_count(cargo) > 0) {
			lf_item_collection_transfer_all(cargo, lf_steeds_get_cargo(self, self->active_wagon != 0 ?
			                                                            self->active_wagon : next));
		}
		g_hash_table_remove(self->cargo, GUINT_TO_POINTER(id));
	} else if (id == self->active_horse) {
		next = next_of_kind(self, LF_STEED_KIND_HORSE, id);
		self->active_horse = next;
		set_transport_item(self, ITEM_HORSE, next != 0);
	}
	for (i = 0; i < self->steeds->len; i++) {
		if (g_ptr_array_index(self->steeds, i) == (gpointer)steed) {
			g_ptr_array_remove_index(self->steeds, i);
			break;
		}
	}
	apply_transport(self);
	lf_steeds_emit_changed(self);
	return TRUE;
}

LfSteed *
lf_steeds_get(
	LfSteeds *self,
	guint     id
){
	LfSteed *steed;

	g_return_val_if_fail(LF_IS_STEEDS(self), NULL);

	steed = lf_steeds_find(self, id);
	return steed != NULL ? lf_steed_copy(steed) : NULL;
}

GPtrArray *
lf_steeds_list(LfSteeds *self)
{
	GPtrArray *list;
	guint i;

	g_return_val_if_fail(LF_IS_STEEDS(self), NULL);

	list = g_ptr_array_new_with_free_func((GDestroyNotify)lf_steed_unref);
	for (i = 0; i < self->steeds->len; i++)
		g_ptr_array_add(list, lf_steed_copy((LfSteed *)g_ptr_array_index(self->steeds, i)));
	return list;
}

guint
lf_steeds_get_active(
	LfSteeds    *self,
	LfSteedKind  kind
){
	g_return_val_if_fail(LF_IS_STEEDS(self), 0);
	return kind == LF_STEED_KIND_HORSE ? self->active_horse : self->active_wagon;
}

gboolean
lf_steeds_rename(
	LfSteeds     *self,
	guint         id,
	const gchar  *name,
	GError      **error
){
	g_autofree gchar *clean = NULL;
	LfSteed *steed;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);

	steed = lf_steeds_find(self, id);
	if (steed == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no steed %u", id);
		return FALSE;
	}
	clean = clean_name(name);
	if (clean == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a steed needs a name");
		return FALSE;
	}
	g_free(steed->name);
	steed->name = g_steal_pointer(&clean);
	lf_steeds_emit_changed(self);
	return TRUE;
}

gboolean
lf_steeds_set_care(
	LfSteeds *self,
	guint     id,
	gdouble   stamina,
	gdouble   hunger,
	gdouble   bond
){
	LfSteed *steed;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);

	steed = lf_steeds_find(self, id);
	if (steed == NULL || steed->kind != LF_STEED_KIND_HORSE)
		return FALSE;
	steed->stamina = clamp100(stamina);
	steed->hunger = clamp100(hunger);
	steed->bond = clamp100(bond);
	apply_transport(self);
	lf_steeds_emit_changed(self);
	return TRUE;
}

gboolean
lf_steeds_set_condition(
	LfSteeds *self,
	guint     id,
	gdouble   condition
){
	LfSteed *steed;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);

	steed = lf_steeds_find(self, id);
	if (steed == NULL || steed->kind != LF_STEED_KIND_WAGON)
		return FALSE;
	steed->condition = clamp100(condition);
	apply_transport(self);
	lf_steeds_emit_changed(self);
	return TRUE;
}

gboolean
lf_steeds_feed_item(
	LfSteeds  *self,
	guint      id,
	LfItem    *item,
	GError   **error
){
	LfItemCollection *items;
	LfSteed *steed;
	gdouble value;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	steed = lf_steeds_find(self, id);
	if (steed == NULL || steed->kind != LF_STEED_KIND_HORSE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no horse %u", id);
		return FALSE;
	}
	items = player_items(self);
	if (items == NULL || !lf_item_collection_contains(items, item)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the item is not carried");
		return FALSE;
	}
	value = lf_steed_item_feed_value(item);
	if (value <= 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s will not eat that.", steed->name);
		return FALSE;
	}
	if (!lf_steeds_is_near(self, id, LF_STEED_REACH)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is too far away.", steed->name);
		return FALSE;
	}
	lf_steed_feed(steed, value, 1.0);
	if (lf_item_get_stack_count(item) > 1)
		lf_item_set_stack_count(item, lf_item_get_stack_count(item) - 1);
	else
		lf_item_collection_remove(items, item);
	apply_transport(self);
	lf_steeds_emit_changed(self);
	return TRUE;
}

/* --- where --- */

gboolean
lf_steeds_get_position(
	LfSteeds *self,
	guint     id,
	gfloat   *out_position
){
	LfSteed *steed;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);
	g_return_val_if_fail(out_position != NULL, FALSE);

	steed = lf_steeds_find(self, id);
	return steed != NULL && lf_steeds_resolve(self, steed, out_position);
}

gboolean
lf_steeds_is_near(
	LfSteeds *self,
	guint     id,
	gfloat    reach
){
	LfSteed *steed;
	gfloat feet[3];
	gfloat where[3];
	gfloat dx;
	gfloat dz;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);

	steed = lf_steeds_find(self, id);
	if (steed == NULL)
		return FALSE;
	if (steed->state == LF_STEED_STATE_RIDDEN)
		return TRUE;
	if (!lf_steeds_player_outside(self, feet) || !lf_steeds_resolve(self, steed, where))
		return FALSE;
	dx = where[0] - feet[0];
	dz = where[2] - feet[2];
	return dx * dx + dz * dz <= reach * reach;
}

gboolean
lf_steeds_park(
	LfSteeds  *self,
	guint      id,
	GError   **error
){
	LfSteed *steed;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);

	steed = lf_steeds_find(self, id);
	if (steed == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no steed %u", id);
		return FALSE;
	}
	if (steed->state != LF_STEED_STATE_FOLLOWING && steed->state != LF_STEED_STATE_PARKED) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is %s.", steed->name,
		            steed->state == LF_STEED_STATE_RIDDEN ? "ridden" : "stabled");
		return FALSE;
	}
	if (steed->state != LF_STEED_STATE_PARKED) {
		steed->state = LF_STEED_STATE_PARKED;
		lf_steeds_emit_changed(self);
	}
	return TRUE;
}

gboolean
lf_steeds_follow(
	LfSteeds  *self,
	guint      id,
	GError   **error
){
	LfSteed *steed;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);

	steed = lf_steeds_find(self, id);
	if (steed == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no steed %u", id);
		return FALSE;
	}
	if (steed->state == LF_STEED_STATE_FOLLOWING)
		return TRUE;
	if (steed->state != LF_STEED_STATE_PARKED) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is %s.", steed->name,
		            steed->state == LF_STEED_STATE_RIDDEN ? "ridden" : "stabled");
		return FALSE;
	}
	if (steed->has_position && !lf_steeds_is_near(self, id, LF_STEED_CALL_DISTANCE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s cannot hear you.", steed->name);
		return FALSE;
	}
	/* G2: a horse beaten down mends first */
	if (steed->kind == LF_STEED_KIND_HORSE && steed->health < LF_STEED_LAME_HEALTH) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is too badly hurt to go on.", steed->name);
		return FALSE;
	}
	steed->state = LF_STEED_STATE_FOLLOWING;
	lf_steeds_emit_changed(self);
	return TRUE;
}

guint
lf_steeds_call(LfSteeds *self)
{
	guint answered;
	guint i;

	g_return_val_if_fail(LF_IS_STEEDS(self), 0);

	answered = 0;
	if (!lf_steeds_is_enabled(self) || !lf_steeds_player_outside(self, NULL))
		return 0;
	for (i = 0; i < self->steeds->len; i++) {
		LfSteed *steed;

		steed = (LfSteed *)g_ptr_array_index(self->steeds, i);
		if (steed->state == LF_STEED_STATE_PARKED &&
		    !(steed->kind == LF_STEED_KIND_HORSE && steed->health < LF_STEED_LAME_HEALTH) &&
		    lf_steeds_is_near(self, steed->id, LF_STEED_CALL_DISTANCE)) {
			steed->state = LF_STEED_STATE_FOLLOWING;
			answered++;
		}
	}
	if (answered > 0)
		lf_steeds_emit_changed(self);
	return answered;
}

/* --- the riding states --- */

/* the transport changed mode: who carries the player */
static void
on_mode_changed(
	LfTransport     *transport,
	LfTransportMode  mode,
	LfTransportMode  previous,
	gpointer         user_data
){
	LfSteeds *self;
	LfSteedState left;
	guint i;

	(void)transport;
	(void)previous;
	self = LF_STEEDS(user_data);
	if (!lf_steeds_is_enabled(self))
		return;
	left = config_bool(self, "steeds-follow") ? LF_STEED_STATE_FOLLOWING : LF_STEED_STATE_PARKED;
	for (i = 0; i < self->steeds->len; i++) {
		LfSteed *steed;
		gboolean rides;

		steed = (LfSteed *)g_ptr_array_index(self->steeds, i);
		rides = (steed->id == self->active_horse &&
		         (mode == LF_TRANSPORT_MODE_HORSE || mode == LF_TRANSPORT_MODE_CART)) ||
		        (steed->id == self->active_wagon && mode == LF_TRANSPORT_MODE_CART);
		if (rides) {
			steed->state = LF_STEED_STATE_RIDDEN;
		} else if (steed->state == LF_STEED_STATE_RIDDEN) {
			/* dismounted: beside the player; going inside, it keeps the
			 * last place it carried the player to (the door) */
			steed->state = left;
			(void)place_beside(self, steed, 0);
		}
	}
	self->have_ride = FALSE;
	lf_steeds_emit_changed(self);
}

/* --- care on game time --- */

void
lf_steeds_simulate(
	LfSteeds *self,
	gdouble   hours,
	gdouble   ridden_km
){
	LfTransport *transport;
	gboolean care;
	gboolean cart;
	guint i;

	g_return_if_fail(LF_IS_STEEDS(self));

	if (!lf_steeds_is_enabled(self))
		return;
	transport = transport_of(self);
	cart = transport != NULL && lf_transport_get_mode(transport) == LF_TRANSPORT_MODE_CART;
	care = config_bool(self, "steeds-care");
	for (i = 0; i < self->steeds->len; i++) {
		LfSteed *steed;
		gdouble km;

		steed = (LfSteed *)g_ptr_array_index(self->steeds, i);
		km = steed->state == LF_STEED_STATE_RIDDEN ? ridden_km : 0.0;
		/* a script's ride (no transport) counts for the active ones */
		if (transport == NULL || !lf_transport_is_riding(transport))
			km = (steed->id == self->active_horse || (cart && steed->id == self->active_wagon)) ?
			     ridden_km : 0.0;
		if (steed->kind == LF_STEED_KIND_HORSE) {
			if (care)
				lf_steed_care_advance(steed, hours, km);
			else if (km > 0.0)
				steed->distance += km * 1000.0;
		} else if (km > 0.0 && (steed->state == LF_STEED_STATE_RIDDEN || steed->id == self->active_wagon)) {
			lf_wagon_wear(steed, km);
		}
	}
	apply_transport(self);
	self->changed_minutes += hours * 60.0;
	if (self->changed_minutes >= 1.0 || ridden_km > 0.05) {
		self->changed_minutes = 0.0;
		lf_steeds_emit_changed(self);
	}
}

/* the rider's way since the last tick, kilometres */
static gdouble
ride_distance(LfSteeds *self)
{
	LfTransport *transport;
	LfStreamingPlan *plan;
	gfloat feet[3];
	gdouble world[2];
	gdouble dx;
	gdouble dz;
	gdouble units;

	transport = transport_of(self);
	plan = plan_of(self);
	if (transport == NULL || !lf_transport_is_riding(transport) || plan == NULL ||
	    !lf_steeds_player_outside(self, feet)) {
		self->have_ride = FALSE;
		return 0.0;
	}
	lf_streaming_plan_engine_to_world(plan, feet, &world[0], &world[1]);
	units = 0.0;
	if (self->have_ride) {
		/* world coordinates are 40 to the unit */
		dx = (world[0] - self->ride_world[0]) / 40.0;
		dz = (world[1] - self->ride_world[1]) / 40.0;
		units = sqrt(dx * dx + dz * dz);
		if (units > RIDE_TELEPORT)
			units = 0.0;
	}
	self->ride_world[0] = world[0];
	self->ride_world[1] = world[1];
	self->have_ride = TRUE;
	return units / 1000.0;
}

/* G2: the hostile, living foes within reach of @at (engine), nearest first */
static GPtrArray *
foes_near(
	LfSteeds     *self,
	const gfloat *at,
	gfloat        reach
){
	LfEntityManager *entities;
	GPtrArray *near;
	guint i;

	near = g_ptr_array_new();
	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	for (i = 0; entities != NULL && i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		gfloat p[3];

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || !LF_IS_ENEMY(entity) || lf_entity_is_dead(entity) ||
		    !lf_enemy_is_hostile(LF_ENEMY(entity)))
			continue;
		lf_entity_get_position(entity, p);
		if ((p[0] - at[0]) * (p[0] - at[0]) + (p[2] - at[2]) * (p[2] - at[2]) <= reach * reach &&
		    fabsf(p[1] - at[1]) <= 2.0f)
			g_ptr_array_add(near, entity);
	}
	return near;
}

/*
 * steed_fight:
 * G2 (steeds.combat): one round of a following horse's fight: it kicks
 * the nearest hostile foe within LF_STEED_KICK_REACH (2 .. 8, a point
 * more per 25 bond, a horse's hooves: a blunt blow), and every such foe
 * strikes back, landing one blow in two for its classic damage roll.  A
 * horse beaten to 0 health stops (parked, "will not go on") until it
 * mended back to LF_STEED_LAME_HEALTH.  Returns the damage it took.
 */
gdouble
lf_steeds_fight_round(
	LfSteeds *self,
	guint     id,
	LfRandom *random
){
	g_autoptr(GPtrArray) near = NULL;
	LfSteed *steed;
	gfloat at[3];
	gdouble taken;
	guint i;

	g_return_val_if_fail(LF_IS_STEEDS(self), 0.0);
	g_return_val_if_fail(random != NULL, 0.0);

	steed = lf_steeds_find(self, id);
	if (steed == NULL || steed->kind != LF_STEED_KIND_HORSE || steed->state != LF_STEED_STATE_FOLLOWING ||
	    !lf_steeds_resolve(self, steed, at))
		return 0.0;
	near = foes_near(self, at, LF_STEED_KICK_REACH);
	if (near->len == 0)
		return 0.0;

	/* --- the kick --- */
	{
		LfEntity *target;
		gfloat best;

		target = NULL;
		best = G_MAXFLOAT;
		for (i = 0; i < near->len; i++) {
			LfEntity *foe;
			gfloat p[3];
			gfloat d;

			foe = (LfEntity *)g_ptr_array_index(near, i);
			lf_entity_get_position(foe, p);
			d = (p[0] - at[0]) * (p[0] - at[0]) + (p[2] - at[2]) * (p[2] - at[2]);
			if (d < best) {
				best = d;
				target = foe;
			}
		}
		if (target != NULL) {
			gint damage;

			damage = lf_random_range_inclusive(random, 2, 8) + (gint)(steed->bond / 25.0);
			(void)lf_entity_damage(target, damage, LF_DAMAGE_SOURCE_HAND_TO_HAND, NULL);
			self->kicks++;
		}
	}

	/* --- the foes strike back --- */
	taken = 0.0;
	for (i = 0; i < near->len; i++) {
		const LfMobileEnemy *mobile;
		LfEntity *foe;
		gint low;
		gint high;

		foe = (LfEntity *)g_ptr_array_index(near, i);
		if (lf_entity_is_dead(foe) || lf_random_range(random, 0, 2) != 0)
			continue;
		mobile = lf_enemy_get_definition(LF_ENEMY(foe));
		low = mobile != NULL ? MAX(mobile->min_damage, 1) : 1;
		high = mobile != NULL ? MAX(mobile->max_damage, low) : 4;
		taken += (gdouble)lf_random_range_inclusive(random, low, high);
	}
	if (taken > 0.0) {
		steed->health = clamp100(steed->health - taken);
		if (steed->health <= 0.0) {
			g_autofree gchar *text = NULL;

			steed->state = LF_STEED_STATE_PARKED;
			text = g_strdup_printf(LF_TR("%s is badly hurt and will not go on."), steed->name);
			lf_session_post_message(self->session, text);
		}
		lf_steeds_emit_changed(self);
	}
	return taken;
}

/* G2: steeds.combat: a round for every following horse every few seconds */
static void
combat_round(
	LfSteeds *self,
	gdouble   delta
){
	LfRandom *random;
	guint i;

	self->combat_clock += delta;
	if (self->combat_clock < LF_STEED_COMBAT_SECONDS)
		return;
	self->combat_clock = 0.0;
	random = lf_session_get_random(self->session);
	if (random == NULL)
		return;
	for (i = 0; i < self->steeds->len; i++)
		(void)lf_steeds_fight_round(self, ((LfSteed *)g_ptr_array_index(self->steeds, i))->id, random);
}

guint
lf_steeds_get_kicks(LfSteeds *self)
{
	g_return_val_if_fail(LF_IS_STEEDS(self), 0);
	return self->kicks;
}

/* G2: a following steed's body: its half width and the height of its chest */
#define STEED_RADIUS (0.7f)
#define STEED_CHEST  (1.1f)

/* G2: whether the walk from @from to @to keeps the steed's body clear of
 * the space's collision (houses, walls, fences, trees with bodies) */
static gboolean
steed_way_clear(
	LfCollisionWorld *collision,
	const gfloat     *from,
	const gfloat     *to
){
	gfloat origin[3];
	gfloat direction[3];
	gfloat length;

	if (collision == NULL)
		return TRUE;
	direction[0] = to[0] - from[0];
	direction[1] = 0.0f;
	direction[2] = to[2] - from[2];
	length = sqrtf(direction[0] * direction[0] + direction[2] * direction[2]);
	if (length < 1e-4f)
		return TRUE;
	direction[0] /= length;
	direction[2] /= length;
	origin[0] = from[0];
	origin[1] = MAX(from[1], to[1]) + STEED_CHEST;
	origin[2] = from[2];
	return !lf_collision_world_raycast(collision, origin, direction, length + STEED_RADIUS, NULL);
}

/*
 * lf_steed_avoid:
 * G2: a follow step into something solid is taken round it at the same
 * length, turned 45, 90 and 135 degrees to either side, on the ground
 * (no steeper than LF_STEED_MAX_SLOPE) and clear; else the steed stays.
 */
gboolean
lf_steed_avoid(
	LfCollisionWorld  *collision,
	const gfloat      *before,
	gfloat            *where,
	gfloat            *heading,
	LfSteedGroundFunc  ground,
	gpointer           user_data
){
	static const gfloat turns[] = { 0.785f, -0.785f, 1.571f, -1.571f, 2.356f, -2.356f };
	gfloat dx;
	gfloat dz;
	gfloat step;
	guint t;

	g_return_val_if_fail(collision == NULL || LF_IS_COLLISION_WORLD(collision), FALSE);
	g_return_val_if_fail(before != NULL && where != NULL && heading != NULL, FALSE);

	if (steed_way_clear(collision, before, where))
		return TRUE;
	dx = where[0] - before[0];
	dz = where[2] - before[2];
	step = sqrtf(dx * dx + dz * dz);
	if (step < 1e-4f) {
		memcpy(where, before, sizeof(gfloat) * 3);
		return FALSE;
	}
	dx /= step;
	dz /= step;
	for (t = 0; t < G_N_ELEMENTS(turns); t++) {
		gfloat next[3];
		gfloat height;

		next[0] = before[0] + (dx * cosf(turns[t]) - dz * sinf(turns[t])) * step;
		next[2] = before[2] + (dx * sinf(turns[t]) + dz * cosf(turns[t])) * step;
		next[1] = before[1];
		if (ground != NULL && ground(next[0], next[2], &height, user_data)) {
			if (fabsf(height - before[1]) > LF_STEED_MAX_SLOPE * step + 0.05f)
				continue;
			next[1] = height;
		}
		if (!steed_way_clear(collision, before, next))
			continue;
		memcpy(where, next, sizeof(next));
		*heading = yaw_of(next[0] - before[0], next[2] - before[2]);
		return TRUE;
	}
	memcpy(where, before, sizeof(gfloat) * 3);
	return FALSE;
}

/* outside: the ridden steeds go with the player, the others follow */
static void
follow_player(
	LfSteeds *self,
	gdouble   delta
){
	LfOverworld *overworld;
	LfSteed *horse;
	gfloat feet[3];
	gfloat lead[3];
	gfloat yaw;
	gfloat distance;
	guint horses;
	guint wagons;
	guint i;
	gboolean horse_leads;
	gboolean hurried;
	LfJourney *journey;

	if (!lf_steeds_player_outside(self, feet))
		return;
	overworld = lf_world_get_overworld(world_of(self));
	/* G2: steeds.combat: the following horses fight the foes near them */
	if (config_bool(self, "steeds-combat"))
		combat_round(self, delta);
	/* M10 (U10.5): an accelerated real-time journey (U10.2) carries the
	 * player faster than a steed can walk: the following steeds keep
	 * their place behind the player every tick instead of trotting
	 * after it and snapping from far behind */
	journey = lf_journey_get_for_session(self->session);
	hurried = journey != NULL && lf_journey_get_state(journey) == LF_JOURNEY_STATE_TRAVELLING &&
	          lf_journey_is_accelerated(journey);
	yaw = 0.0f;
	lf_session_get_player_look(self->session, &yaw, NULL);
	distance = (gfloat)config_double(self, "steeds-follow-distance", 3.5);

	/* the active horse leads the wagons when it is with the player */
	horse = lf_steeds_find(self, self->active_horse);
	horse_leads = horse != NULL && (horse->state == LF_STEED_STATE_RIDDEN ||
	                                horse->state == LF_STEED_STATE_FOLLOWING) &&
	              lf_steeds_resolve(self, horse, lead);

	horses = 0;
	wagons = 0;
	for (i = 0; i < self->steeds->len; i++) {
		LfSteed *steed;
		gfloat where[3];
		gfloat heading;
		const gfloat *leader;
		gfloat gap;

		steed = (LfSteed *)g_ptr_array_index(self->steeds, i);
		if (steed->state == LF_STEED_STATE_RIDDEN) {
			steed->heading = yaw;
			lf_steeds_store(self, steed, feet);
			continue;
		}
		if (steed->state != LF_STEED_STATE_FOLLOWING)
			continue;
		if (!steed->has_position && !place_beside(self, steed, 0))
			continue;
		lf_steeds_resolve(self, steed, where);
		heading = (gfloat)steed->heading;
		if (steed->kind == LF_STEED_KIND_WAGON) {
			/* a cart behind the horse, else behind the player */
			leader = horse_leads && horse->state != LF_STEED_STATE_RIDDEN ? lead : feet;
			gap = distance + 1.5f + (gfloat)wagons * FOLLOW_SPACING * 2.0f;
			wagons++;
		} else {
			leader = feet;
			gap = distance + (gfloat)horses * FOLLOW_SPACING;
			horses++;
		}
		if (hurried) {
			gfloat rad;
			gfloat height;

			rad = yaw * (gfloat)(G_PI / 180.0);
			where[0] = leader[0] - sinf(rad) * gap;
			where[2] = leader[2] - cosf(rad) * gap;
			where[1] = leader[1];
			if (overworld != NULL && world_ground(where[0], where[2], &height, overworld))
				where[1] = height;
			heading = yaw;
		} else {
			gfloat before[3];
			LfSteedStep step;

			memcpy(before, where, sizeof(before));
			step = lf_steed_follow_step(where, &heading, leader, yaw, gap, delta,
			                            overworld != NULL ? world_ground : NULL, overworld);
			/* G2: never through a house or a wall: round it, or it waits */
			if (step == LF_STEED_STEP_MOVED) {
				LfWorld *world;

				world = world_of(self);
				(void)lf_steed_avoid(world != NULL ? lf_world_get_collision(world) : NULL, before, where,
				                     &heading, overworld != NULL ? world_ground : NULL, overworld);
			}
		}
		steed->heading = heading;
		lf_steeds_store(self, steed, where);
	}
}

static void
tick(
	LfSteeds *self,
	gdouble   delta
){
	LfWorldTime *clock;
	guint64 seconds;
	gdouble hours;

	if (!lf_steeds_is_enabled(self) || self->session == NULL)
		return;
	clock = lf_session_get_world_time(self->session);
	hours = 0.0;
	if (clock != NULL) {
		seconds = lf_world_time_to_seconds(clock);
		if (self->have_clock && seconds > self->last_seconds)
			hours = (gdouble)(seconds - self->last_seconds) / 3600.0;
		self->last_seconds = seconds;
		self->have_clock = TRUE;
	}
	lf_steeds_simulate(self, hours, ride_distance(self));
	follow_player(self, delta);
}

/* --- the hooks --- */

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	tick(LF_STEEDS(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

/* the horse and cart items and the owned steeds agree */
static void
reconcile(LfSteeds *self)
{
	g_autoptr(LfSteed) adopted = NULL;
	LfItem *horse_item;
	LfItem *cart_item;

	if (!lf_steeds_is_enabled(self) || self->reconciling || player_items(self) == NULL)
		return;
	horse_item = find_transport_item(self, ITEM_HORSE);
	cart_item = find_transport_item(self, ITEM_CART);

	/* --- horses --- */
	if (horse_item != NULL && self->active_horse == 0) {
		self->active_horse = next_of_kind(self, LF_STEED_KIND_HORSE, 0);
		if (self->active_horse == 0) {
			adopted = lf_steed_new_horse("Horse", LF_HORSE_COAT_BAY);
			(void)lf_steeds_own(self, adopted, NULL);
			g_clear_pointer(&adopted, lf_steed_unref);
		}
	} else if (horse_item == NULL && self->active_horse != 0) {
		/* the horse left the inventory (sold): it is gone */
		LfSteed *gone;

		gone = lf_steeds_find(self, self->active_horse);
		if (gone != NULL && gone->state != LF_STEED_STATE_RIDDEN)
			(void)lf_steeds_remove(self, gone->id, NULL);
	}

	/* --- wagons --- */
	if (cart_item != NULL && self->active_wagon == 0) {
		guint next;

		next = next_of_kind(self, LF_STEED_KIND_WAGON, 0);
		if (next != 0) {
			swap_wagon(self, next);
		} else {
			adopted = lf_steed_new_wagon(LF_WAGON_SIZE_MEDIUM);
			(void)lf_steeds_own(self, adopted, NULL);
		}
	} else if (cart_item == NULL && self->active_wagon != 0) {
		LfSteed *gone;
		LfItemCollection *cargo;

		gone = lf_steeds_find(self, self->active_wagon);
		cargo = lf_steeds_get_cargo(self, self->active_wagon);
		/* Daggerfall keeps the wagon's load without a cart: so do we */
		if (gone != NULL && gone->state != LF_STEED_STATE_RIDDEN &&
		    (cargo == NULL || lf_item_collection_get_count(cargo) == 0 ||
		     next_of_kind(self, LF_STEED_KIND_WAGON, gone->id) != 0)) {
			(void)lf_steeds_remove(self, gone->id, NULL);
		} else if (gone != NULL && gone->state != LF_STEED_STATE_RIDDEN) {
			/* the load stays in Daggerfall's wagon; the cart is gone */
			guint i;

			for (i = 0; i < self->steeds->len; i++) {
				if (g_ptr_array_index(self->steeds, i) == (gpointer)gone) {
					g_ptr_array_remove_index(self->steeds, i);
					break;
				}
			}
			self->active_wagon = 0;
			apply_transport(self);
			lf_steeds_emit_changed(self);
		}
	}
	apply_transport(self);
}

static gboolean
on_inventory_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSteeds *self;
	GObject *subject;

	self = LF_STEEDS(user_data);
	subject = lf_hook_event_get_subject(event);
	if (subject != NULL && self->session != NULL &&
	    subject != (GObject *)lf_session_get_player(self->session))
		return FALSE;
	reconcile(self);
	return FALSE;
}

/* fast travel: no vote; the journey is remembered for the arrival */
static gboolean
on_travel_request(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSteeds *self;
	const gchar *mode;
	const gchar *transport;
	gdouble dx;
	gdouble dy;

	self = LF_STEEDS(user_data);
	mode = lf_hook_event_get_string(event, "mode");
	if (!lf_steeds_is_enabled(self) || (mode != NULL && g_strcmp0(mode, "fast") != 0))
		return FALSE;
	transport = lf_hook_event_get_string(event, "transport");
	self->journey = TRUE;
	self->journey_to[0] = (gint)lf_hook_event_get_int(event, "map-x", -1);
	self->journey_to[1] = (gint)lf_hook_event_get_int(event, "map-y", -1);
	dx = (gdouble)(self->journey_to[0] - lf_hook_event_get_int(event, "from-x", self->journey_to[0]));
	dy = (gdouble)(self->journey_to[1] - lf_hook_event_get_int(event, "from-y", self->journey_to[1]));
	self->journey_km = sqrt(dx * dx + dy * dy) * LF_STEEDS_PIXEL_UNITS / 1000.0;
	self->journey_cart = g_strcmp0(transport, "cart") == 0;
	return FALSE;
}

/*
 * an arrival outside: a journey's end (the horses grazed at the camps,
 * the cart wore by the road), and following steeds far away come along
 */
static gboolean
on_space_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSteeds *self;
	LfWorld *world;
	guint slots[2];
	gint map_x;
	gint map_y;
	guint i;

	(void)event;
	self = LF_STEEDS(user_data);
	world = world_of(self);
	if (!lf_steeds_is_enabled(self) || world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR)
		return FALSE;

	if (self->journey && lf_world_get_map_pixel(world, &map_x, &map_y) &&
	    map_x == self->journey_to[0] && map_y == self->journey_to[1]) {
		LfSteed *wagon;

		self->journey = FALSE;
		/* the trip's hours were spent at camps and inns */
		self->have_clock = FALSE;
		for (i = 0; i < self->steeds->len; i++) {
			LfSteed *steed;

			steed = (LfSteed *)g_ptr_array_index(self->steeds, i);
			if (steed->kind == LF_STEED_KIND_HORSE &&
			    (steed->state == LF_STEED_STATE_FOLLOWING || steed->state == LF_STEED_STATE_RIDDEN))
				steed->distance += self->journey_km * 1000.0;
		}
		wagon = lf_steeds_find(self, self->active_wagon);
		if (wagon != NULL && self->journey_cart)
			lf_wagon_wear(wagon, self->journey_km);
	}

	slots[0] = 0;
	slots[1] = 0;
	for (i = 0; i < self->steeds->len; i++) {
		LfSteed *steed;
		guint *slot;

		steed = (LfSteed *)g_ptr_array_index(self->steeds, i);
		if (steed->state != LF_STEED_STATE_FOLLOWING)
			continue;
		slot = &slots[steed->kind == LF_STEED_KIND_HORSE ? 0 : 1];
		if (!steed->has_position || !lf_steeds_is_near(self, steed->id, LF_STEED_CALL_DISTANCE))
			place_beside(self, steed, (*slot)++);
	}
	self->have_ride = FALSE;
	apply_transport(self);
	lf_steeds_emit_changed(self);
	return FALSE;
}

static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSteeds *self;

	self = LF_STEEDS(user_data);
	if (!lf_steeds_is_enabled(self))
		return FALSE;
	return lf_steeds_yards_activate(self, event);
}

void
lf_steeds_reset(LfSteeds *self)
{
	g_return_if_fail(LF_IS_STEEDS(self));

	g_ptr_array_set_size(self->steeds, 0);
	g_hash_table_remove_all(self->cargo);
	self->next_id = 1;
	self->active_horse = 0;
	self->active_wagon = 0;
	self->have_clock = FALSE;
	self->have_ride = FALSE;
	self->journey = FALSE;
	apply_transport(self);
	lf_steeds_emit_changed(self);
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSteeds *self;

	(void)event;
	self = LF_STEEDS(user_data);
	lf_steeds_reset(self);
	reconcile(self);
	return FALSE;
}

static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSteeds *self;

	(void)event;
	self = LF_STEEDS(user_data);
	if (!self->restored)
		lf_steeds_reset(self);
	self->restored = FALSE;
	self->have_clock = FALSE;
	self->have_ride = FALSE;
	self->journey = FALSE;
	reconcile(self);
	apply_transport(self);
	return FALSE;
}

/* steeds.* changed: the rules, the yards and the items follow */
static void
on_config_notify(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfSteeds *self;

	(void)config;
	self = LF_STEEDS(user_data);
	if (!g_str_has_prefix(g_param_spec_get_name(pspec), "steeds-"))
		return;
	self->have_clock = FALSE;
	reconcile(self);
	apply_transport(self);
	lf_steeds_yards_update(self);
}

/* ================================================================== */
/* Saves                                                              */
/* ================================================================== */

static GVariant *
steed_save(const LfSteed *steed)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "id", "u", steed->id);
	g_variant_dict_insert(&dict, "kind", "s", lf_enum_to_nick(LF_TYPE_STEED_KIND, (gint)steed->kind));
	g_variant_dict_insert(&dict, "name", "s", steed->name);
	g_variant_dict_insert(&dict, "coat", "s", lf_enum_to_nick(LF_TYPE_HORSE_COAT, (gint)steed->coat));
	g_variant_dict_insert(&dict, "size", "s", lf_enum_to_nick(LF_TYPE_WAGON_SIZE, (gint)steed->size));
	g_variant_dict_insert(&dict, "state", "s", lf_enum_to_nick(LF_TYPE_STEED_STATE, (gint)steed->state));
	g_variant_dict_insert(&dict, "stamina", "d", steed->stamina);
	g_variant_dict_insert(&dict, "hunger", "d", steed->hunger);
	g_variant_dict_insert(&dict, "bond", "d", steed->bond);
	g_variant_dict_insert(&dict, "rarity", "s", lf_enum_to_nick(LF_TYPE_STEED_RARITY, (gint)steed->rarity));
	g_variant_dict_insert(&dict, "condition", "d", steed->condition);
	g_variant_dict_insert(&dict, "distance", "d", steed->distance);
	g_variant_dict_insert(&dict, "map-x", "i", (gint32)steed->map_x);
	g_variant_dict_insert(&dict, "map-y", "i", (gint32)steed->map_y);
	if (steed->place != NULL)
		g_variant_dict_insert(&dict, "place", "s", steed->place);
	if (steed->has_position)
		g_variant_dict_insert(&dict, "position", "(ddd)", steed->position[0], steed->position[1],
		                      steed->position[2]);
	g_variant_dict_insert(&dict, "heading", "d", steed->heading);
	/* G2 (version 4): the horse's health */
	g_variant_dict_insert(&dict, "health", "d", steed->health);
	return g_variant_dict_end(&dict);
}

GVariant *
lf_steeds_save_state(LfSteeds *self)
{
	GVariantBuilder state;
	GVariantBuilder steeds;
	GVariantBuilder cargo;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_val_if_fail(LF_IS_STEEDS(self), NULL);

	g_variant_builder_init(&steeds, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->steeds->len; i++)
		g_variant_builder_add_value(&steeds, steed_save((LfSteed *)g_ptr_array_index(self->steeds, i)));
	g_variant_builder_init(&cargo, G_VARIANT_TYPE("a{uv}"));
	g_hash_table_iter_init(&iter, self->cargo);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		g_autoptr(GVariant) items = NULL;

		if (lf_item_collection_get_count((LfItemCollection *)value) == 0)
			continue;
		/* the collection's state is a full reference: "v" takes its own */
		items = lf_item_collection_save_state((LfItemCollection *)value);
		g_variant_builder_add(&cargo, "{uv}", GPOINTER_TO_UINT(key), items);
	}
	g_variant_builder_init(&state, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&state, "{sv}", "next-id", g_variant_new_uint32(self->next_id));
	g_variant_builder_add(&state, "{sv}", "active-horse", g_variant_new_uint32(self->active_horse));
	g_variant_builder_add(&state, "{sv}", "active-wagon", g_variant_new_uint32(self->active_wagon));
	g_variant_builder_add(&state, "{sv}", "steeds", g_variant_builder_end(&steeds));
	g_variant_builder_add(&state, "{sv}", "cargo", g_variant_builder_end(&cargo));
	return g_variant_ref_sink(g_variant_builder_end(&state));
}

/* an enum field by nick */
static gboolean
lookup_nick(
	GVariant    *dict,
	const gchar *key,
	GType        type,
	gint        *out
){
	const gchar *nick;

	return g_variant_lookup(dict, key, "&s", &nick) && lf_enum_from_nick(type, nick, out);
}

static LfSteed *
steed_restore(
	GVariant  *dict,
	GError   **error
){
	g_autoptr(LfSteed) steed = NULL;
	g_autofree gchar *name = NULL;
	const gchar *text;
	gint kind;
	gint coat;
	gint size;
	gint state;
	gint rarity;
	gint32 map_x;
	gint32 map_y;
	guint id;

	if (!g_variant_lookup(dict, "id", "u", &id) || id == 0 ||
	    !lookup_nick(dict, "kind", LF_TYPE_STEED_KIND, &kind) ||
	    !lookup_nick(dict, "state", LF_TYPE_STEED_STATE, &state)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "steeds: a steed lacks its id, kind or state");
		return NULL;
	}
	if (!lookup_nick(dict, "coat", LF_TYPE_HORSE_COAT, &coat))
		coat = LF_HORSE_COAT_BAY;
	if (!lookup_nick(dict, "size", LF_TYPE_WAGON_SIZE, &size))
		size = LF_WAGON_SIZE_MEDIUM;
	steed = kind == LF_STEED_KIND_HORSE ? lf_steed_new_horse(NULL, (LfHorseCoat)coat) :
	        lf_steed_new_wagon((LfWagonSize)size);
	steed->id = id;
	if (g_variant_lookup(dict, "name", "&s", &text) && (name = clean_name(text)) != NULL) {
		g_free(steed->name);
		steed->name = g_steal_pointer(&name);
	}
	steed->state = (LfSteedState)state;
	if (lookup_nick(dict, "rarity", LF_TYPE_STEED_RARITY, &rarity))
		steed->rarity = (LfSteedRarity)rarity;
	if (g_variant_lookup(dict, "stamina", "d", &steed->stamina))
		steed->stamina = clamp100(steed->stamina);
	if (g_variant_lookup(dict, "hunger", "d", &steed->hunger))
		steed->hunger = clamp100(steed->hunger);
	if (g_variant_lookup(dict, "bond", "d", &steed->bond))
		steed->bond = clamp100(steed->bond);
	if (g_variant_lookup(dict, "condition", "d", &steed->condition))
		steed->condition = clamp100(steed->condition);
	if (!g_variant_lookup(dict, "distance", "d", &steed->distance) || !isfinite(steed->distance) ||
	    steed->distance < 0.0)
		steed->distance = 0.0;
	if (g_variant_lookup(dict, "map-x", "i", &map_x) && g_variant_lookup(dict, "map-y", "i", &map_y)) {
		steed->map_x = map_x;
		steed->map_y = map_y;
	}
	if (g_variant_lookup(dict, "place", "&s", &text) && text[0] != '\0')
		steed->place = g_strdup(text);
	steed->has_position = g_variant_lookup(dict, "position", "(ddd)", &steed->position[0],
	                                       &steed->position[1], &steed->position[2]) &&
	                      isfinite(steed->position[0]) && isfinite(steed->position[1]) &&
	                      isfinite(steed->position[2]);
	if (!g_variant_lookup(dict, "heading", "d", &steed->heading) || !isfinite(steed->heading))
		steed->heading = 0.0;
	/* version 4 (G2): its health; the 3 -> 4 step gives every steed 100 */
	if (!g_variant_lookup(dict, "health", "d", &steed->health) || !isfinite(steed->health))
		steed->health = 100.0;
	steed->health = clamp100(steed->health);
	return g_steal_pointer(&steed);
}

gboolean
lf_steeds_restore_state(
	LfSteeds  *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GVariant) cargo = NULL;
	g_autoptr(GPtrArray) steeds = NULL;
	g_autoptr(GHashTable) loads = NULL;
	g_autoptr(GHashTable) ids = NULL;
	LfItemTemplateTable *templates;
	GVariantIter iter;
	GVariant *child;
	guint next_id;
	guint active_horse;
	guint active_wagon;
	guint i;

	g_return_val_if_fail(LF_IS_STEEDS(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	/* --- everything is read and checked before anything changes --- */
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "steeds: not an a{sv}");
		return FALSE;
	}
	list = g_variant_lookup_value(state, "steeds", G_VARIANT_TYPE("aa{sv}"));
	if (list == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "steeds: no aa{sv} \"steeds\"");
		return FALSE;
	}
	if (!g_variant_lookup(state, "next-id", "u", &next_id))
		next_id = 1;
	if (!g_variant_lookup(state, "active-horse", "u", &active_horse))
		active_horse = 0;
	if (!g_variant_lookup(state, "active-wagon", "u", &active_wagon))
		active_wagon = 0;
	steeds = g_ptr_array_new_with_free_func((GDestroyNotify)lf_steed_unref);
	ids = g_hash_table_new(g_direct_hash, g_direct_equal);
	g_variant_iter_init(&iter, list);
	while ((child = g_variant_iter_next_value(&iter)) != NULL) {
		LfSteed *steed;

		steed = steed_restore(child, error);
		g_variant_unref(child);
		if (steed == NULL)
			return FALSE;
		if (g_hash_table_contains(ids, GUINT_TO_POINTER(steed->id)) || steeds->len >= LF_STEEDS_MAX) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "steeds: steed %u is not valid", steed->id);
			lf_steed_unref(steed);
			return FALSE;
		}
		g_hash_table_add(ids, GUINT_TO_POINTER(steed->id));
		next_id = MAX(next_id, steed->id + 1);
		g_ptr_array_add(steeds, steed);
	}

	/* the active ones must be owned, of their kind and not stabled */
	for (i = 0; i < steeds->len; i++) {
		LfSteed *steed;

		steed = (LfSteed *)g_ptr_array_index(steeds, i);
		if (steed->id == active_horse && (steed->kind != LF_STEED_KIND_HORSE ||
		                                  steed->state == LF_STEED_STATE_STABLED))
			active_horse = 0;
		if (steed->id == active_wagon && (steed->kind != LF_STEED_KIND_WAGON ||
		                                  steed->state == LF_STEED_STATE_STABLED))
			active_wagon = 0;
	}
	if (!g_hash_table_contains(ids, GUINT_TO_POINTER(active_horse)))
		active_horse = 0;
	if (!g_hash_table_contains(ids, GUINT_TO_POINTER(active_wagon)))
		active_wagon = 0;

	/* the wagons' loads */
	loads = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_object_unref);
	cargo = g_variant_lookup_value(state, "cargo", G_VARIANT_TYPE("a{uv}"));
	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	if (cargo != NULL) {
		GVariant *items;
		guint id;

		g_variant_iter_init(&iter, cargo);
		while (g_variant_iter_next(&iter, "{uv}", &id, &items)) {
			g_autoptr(GVariant) owned_items = items;
			g_autoptr(LfItemCollection) load = NULL;

			if (!g_hash_table_contains(ids, GUINT_TO_POINTER(id)) || id == active_wagon)
				continue;
			if (templates == NULL)
				continue;
			load = lf_item_collection_new();
			if (!lf_item_collection_restore_state(load, templates, owned_items, error))
				return FALSE;
			g_hash_table_insert(loads, GUINT_TO_POINTER(id), g_steal_pointer(&load));
		}
	}

	/* --- commit --- */
	g_ptr_array_unref(self->steeds);
	self->steeds = g_steal_pointer(&steeds);
	g_hash_table_unref(self->cargo);
	self->cargo = g_steal_pointer(&loads);
	self->next_id = next_id;
	self->active_horse = active_horse;
	self->active_wagon = active_wagon;
	self->have_clock = FALSE;
	self->have_ride = FALSE;
	/* a save never rides: the transport's own section says on foot or not */
	for (i = 0; i < self->steeds->len; i++) {
		LfSteed *steed;

		steed = (LfSteed *)g_ptr_array_index(self->steeds, i);
		if (steed->state == LF_STEED_STATE_RIDDEN) {
			LfTransport *transport;

			transport = transport_of(self);
			if (transport == NULL || !lf_transport_is_riding(transport))
				steed->state = LF_STEED_STATE_FOLLOWING;
		}
	}
	apply_transport(self);
	lf_steeds_emit_changed(self);
	return TRUE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_steeds_save_state(LF_STEEDS(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;
	LfSteeds *self;

	(void)error;
	self = LF_STEEDS(user_data);
	/* a broken section costs the steeds, never the character */
	if (!lf_steeds_restore_state(self, state, &local))
		g_message("steeds: save section skipped: %s", local->message);
	else
		self->restored = TRUE;
	return TRUE;
}

/* ================================================================== */
/* Attached to a session                                              */
/* ================================================================== */

static void
connect_hook(
	LfSteeds    *self,
	LfHookPoint  point,
	LfHookFunc   func,
	gint         priority
){
	lf_hook_bus_connect_full(self->hooks, point, self->owner, func, self, NULL, priority);
}

LfSteeds *
lf_steeds_attach(LfSession *session)
{
	LfSteeds *self;
	LfSaveGame *save;
	LfTransport *transport;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_steeds_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfSteeds *)g_object_new(LF_TYPE_STEEDS, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), LF_STEEDS_DATA_KEY, self, g_object_unref);
	self->owner = g_strdup_printf("%s:%p", STEEDS_HOOK_OWNER, (gpointer)self);
	if (lf_session_get_config(session) != NULL) {
		self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
		self->config_id = g_signal_connect(self->config, "notify", G_CALLBACK(on_config_notify), self);
	}
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		/* after the transport (-50): the items are settled */
		connect_hook(self, LF_HOOK_NEW_GAME, on_new_game, -40);
		connect_hook(self, LF_HOOK_LOAD, on_load, -40);
		connect_hook(self, LF_HOOK_POST_UPDATE, on_post_update, 10);
		connect_hook(self, LF_HOOK_SPACE_CHANGED, on_space_changed, 0);
		connect_hook(self, LF_HOOK_INVENTORY_CHANGED, on_inventory_changed, 60);
		connect_hook(self, LF_HOOK_TRAVEL_REQUEST, on_travel_request, 100);
		connect_hook(self, LF_HOOK_ACTIVATE, on_activate, -10);
	}
	transport = lf_transport_get_for_session(session);
	if (transport != NULL) {
		/* the transport keeps us alive while it may ask */
		lf_transport_set_check_func(transport, transport_check, g_object_ref(self), g_object_unref);
		g_signal_connect_object(transport, "mode-changed", G_CALLBACK(on_mode_changed), self, 0);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_STEEDS_SAVE_SECTION, LF_SAVE_VERSION_STEEDS,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	lf_steeds_caravan_register(self);
	lf_steeds_yards_update(self);
	apply_transport(self);
	return self;
}

LfSteeds *
lf_steeds_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfSteeds *)g_object_get_data(G_OBJECT(session), LF_STEEDS_DATA_KEY);
}

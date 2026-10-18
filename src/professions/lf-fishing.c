/*
 * lf-fishing.c - fishing (M13, U13.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A small state machine (idle -> casting -> waiting -> bite -> caught /
 * escaped -> idle or the next repeated cast) driven by the session's
 * pre-update.  Water is found around the player: a dungeon's water
 * planes (#LfWater of the player motor) or the exterior's water terrain
 * tiles; many water tiles in a wide ring make the coast.  See
 * docs/professions/fishing.org.
 */

#include "librefall.h"
#include "professions/lf-professions-private.h"

#include <math.h>
#include <string.h>

#define FISHING_DATA_KEY   "lf-fishing"
#define FISHING_HOOK_OWNER "fishing"
#define MOVE_CANCEL        (1.0f)   /* metres from the cast point */
#define BITE_SPEED         (1.3)
#define BITE_ZONE_WIDTH    (0.26)
#define BITE_PERFECT_WIDTH (0.07)
#define COAST_RADIUS       (30.0f)
#define COAST_SAMPLES      (16)
#define COAST_SHARE        (7)      /* of COAST_SAMPLES water tiles: the coast */

G_DEFINE_ENUM_TYPE(LfFishingState, lf_fishing_state,
	G_DEFINE_ENUM_VALUE(LF_FISHING_STATE_IDLE, "idle"),
	G_DEFINE_ENUM_VALUE(LF_FISHING_STATE_CASTING, "casting"),
	G_DEFINE_ENUM_VALUE(LF_FISHING_STATE_WAITING, "waiting"),
	G_DEFINE_ENUM_VALUE(LF_FISHING_STATE_BITE, "bite"),
	G_DEFINE_ENUM_VALUE(LF_FISHING_STATE_CAUGHT, "caught"),
	G_DEFINE_ENUM_VALUE(LF_FISHING_STATE_ESCAPED, "escaped"))

G_DEFINE_ENUM_TYPE(LfFishingWater, lf_fishing_water,
	G_DEFINE_ENUM_VALUE(LF_FISHING_WATER_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_FISHING_WATER_RIVER, "river"),
	G_DEFINE_ENUM_VALUE(LF_FISHING_WATER_COAST, "coast"),
	G_DEFINE_ENUM_VALUE(LF_FISHING_WATER_DUNGEON, "dungeon"),
	G_DEFINE_ENUM_VALUE(LF_FISHING_WATER_DEEP, "deep"))

G_DEFINE_ENUM_TYPE(LfFishingRepeat, lf_fishing_repeat,
	G_DEFINE_ENUM_VALUE(LF_FISHING_REPEAT_OFF, "off"),
	G_DEFINE_ENUM_VALUE(LF_FISHING_REPEAT_HOLD, "hold"),
	G_DEFINE_ENUM_VALUE(LF_FISHING_REPEAT_TOGGLE, "toggle"))

enum {
	HOOK_PRE_UPDATE,
	HOOK_SPACE,
	HOOK_NEW_GAME,
	HOOK_LOAD,
	N_HOOKS
};

enum {
	SIGNAL_STATE_CHANGED,
	SIGNAL_CAUGHT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfFishing {
	GObject          parent_instance;

	LfProfessions   *professions;     /* owned */
	LfSession       *session;         /* weak pointer */
	LfHookBus       *hooks;           /* owned, nullable */
	guint            hook_ids[N_HOOKS];

	/* without a session */
	gboolean         enabled;
	LfFishingRepeat  mode;
	LfRandom        *random;          /* owned, nullable */
	gint             water_override;  /* -1: detect */
	gint             climate_override;
	gint             hour_override;

	LfFishingState   state;
	gdouble          timer;           /* seconds left in this state */
	gdouble          bite_delay;
	LfTimingAct     *act;
	LfFishingWater   water;           /* of the cast */
	gchar           *bait;            /* on the hook (taken from the bag) */
	gfloat           cast_point[3];
	gboolean         has_cast_point;
	gboolean         repeat;
	gboolean         held;

	gchar           *last_catch;
	LfItemTier       last_tier;
	LfTimingGrade    last_grade;
	guint            catches;
	gchar           *status;
};

G_DEFINE_FINAL_TYPE(LfFishing, lf_fishing, G_TYPE_OBJECT)

static void
lf_fishing_dispose(GObject *object)
{
	LfFishing *self;
	guint i;

	self = LF_FISHING(object);
	if (self->hooks != NULL)
		for (i = 0; i < N_HOOKS; i++)
			if (self->hook_ids[i] != 0)
				lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
	memset(self->hook_ids, 0, sizeof(self->hook_ids));
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->act);
	g_clear_object(&self->random);
	g_clear_object(&self->professions);
	G_OBJECT_CLASS(lf_fishing_parent_class)->dispose(object);
}

static void
lf_fishing_finalize(GObject *object)
{
	LfFishing *self;

	self = LF_FISHING(object);
	g_free(self->bait);
	g_free(self->last_catch);
	g_free(self->status);
	G_OBJECT_CLASS(lf_fishing_parent_class)->finalize(object);
}

static void
lf_fishing_class_init(LfFishingClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_fishing_dispose;
	object_class->finalize = lf_fishing_finalize;

	signals[SIGNAL_STATE_CHANGED] = g_signal_new("state-changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                             NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_FISHING_STATE);
	signals[SIGNAL_CAUGHT] = g_signal_new("caught", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
	                                      NULL, G_TYPE_NONE, 3, G_TYPE_STRING, G_TYPE_INT, G_TYPE_INT);
}

static void
lf_fishing_init(LfFishing *self)
{
	self->enabled = TRUE;
	self->mode = LF_FISHING_REPEAT_TOGGLE;
	self->water_override = -1;
	self->climate_override = -1;
	self->hour_override = -1;
	self->state = LF_FISHING_STATE_IDLE;
	self->status = g_strdup("");
}

LfFishing *
lf_fishing_new(LfProfessions *professions)
{
	LfFishing *self;

	g_return_val_if_fail(LF_IS_PROFESSIONS(professions), NULL);

	self = (LfFishing *)g_object_new(LF_TYPE_FISHING, NULL);
	self->professions = (LfProfessions *)g_object_ref(professions);
	return self;
}

/* =========================================================================
 * Helpers
 * ========================================================================= */

static const LfPtData *
data_of(LfFishing *self)
{
	return lf_professions_table_get_data(lf_professions_get_table(self->professions));
}

static gboolean
option_bool(
	LfFishing   *self,
	const gchar *name,
	gboolean     fallback
){
	LfConfig *config;
	gboolean value;

	config = self->session != NULL ? lf_session_get_config(self->session) : NULL;
	if (config == NULL)
		return fallback;
	value = fallback;
	g_object_get(config, name, &value, NULL);
	return value;
}

static LfFishingRepeat
mode_of(LfFishing *self)
{
	LfConfig *config;
	gint mode;

	config = self->session != NULL ? lf_session_get_config(self->session) : NULL;
	if (config == NULL)
		return self->mode;
	mode = LF_FISHING_REPEAT_TOGGLE;
	g_object_get(config, "fishing-repeat", &mode, NULL);
	return (LfFishingRepeat)mode;
}

static LfRandom *
random_of(LfFishing *self)
{
	if (self->random != NULL)
		return self->random;
	if (self->session != NULL && lf_session_get_random(self->session) != NULL)
		return lf_session_get_random(self->session);
	self->random = lf_random_new(29);
	return self->random;
}

static void
set_status(
	LfFishing   *self,
	const gchar *text
){
	g_free(self->status);
	self->status = g_strdup(text != NULL ? text : "");
}

static void
set_state(
	LfFishing      *self,
	LfFishingState  state
){
	if (self->state == state)
		return;
	self->state = state;
	g_signal_emit(self, signals[SIGNAL_STATE_CHANGED], 0, (gint)state);
}

static void
post(
	LfFishing   *self,
	const gchar *text
){
	set_status(self, text);
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

/* =========================================================================
 * Options
 * ========================================================================= */

gboolean
lf_fishing_is_enabled(LfFishing *self)
{
	g_return_val_if_fail(LF_IS_FISHING(self), FALSE);

	if (self->session != NULL)
		return option_bool(self, "fishing-enabled", FALSE);
	return self->enabled;
}

void
lf_fishing_set_enabled(
	LfFishing *self,
	gboolean   enabled
){
	g_return_if_fail(LF_IS_FISHING(self));
	self->enabled = enabled;
}

void
lf_fishing_set_random(
	LfFishing *self,
	LfRandom  *random
){
	g_return_if_fail(LF_IS_FISHING(self));

	if (random != NULL)
		g_object_ref(random);
	g_clear_object(&self->random);
	self->random = random;
}

void
lf_fishing_set_water(
	LfFishing *self,
	gint       water
){
	g_return_if_fail(LF_IS_FISHING(self));
	self->water_override = water < 0 || water > LF_FISHING_WATER_DUNGEON ? -1 : water;
}

void
lf_fishing_set_conditions(
	LfFishing *self,
	gint       climate,
	gint       hour
){
	g_return_if_fail(LF_IS_FISHING(self));
	self->climate_override = climate;
	self->hour_override = hour < 0 ? -1 : hour % 24;
}

void
lf_fishing_set_repeat_mode(
	LfFishing       *self,
	LfFishingRepeat  mode
){
	g_return_if_fail(LF_IS_FISHING(self));
	self->mode = mode;
}

/* =========================================================================
 * Water and conditions
 * ========================================================================= */

/* the player's feet (FALSE without a session or a player) */
static gboolean
player_feet(
	LfFishing *self,
	gfloat    *feet
){
	if (self->session == NULL || lf_session_get_player(self->session) == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	return TRUE;
}

/* a dungeon's water within reach: a surface below the feet (at most a
 * few metres down) or around them */
static gboolean
dungeon_water(
	LfWater      *water,
	const gfloat *feet
){
	static const gfloat ring[][2] = {
		{ 0.0f, 0.0f }, { 1.0f, 0.0f }, { -1.0f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, -1.0f },
		{ 0.7f, 0.7f }, { -0.7f, 0.7f }, { 0.7f, -0.7f }, { -0.7f, -0.7f }
	};
	gfloat radius;
	guint i;

	if (water == NULL || lf_water_get_region_count(water) == 0)
		return FALSE;
	for (radius = 0.0f; radius <= LF_FISHING_REACH; radius += 2.0f) {
		for (i = 0; i < G_N_ELEMENTS(ring); i++) {
			gfloat at[3];
			gfloat surface;

			at[0] = feet[0] + ring[i][0] * radius;
			at[1] = feet[1];
			at[2] = feet[2] + ring[i][1] * radius;
			if (lf_water_get_surface(water, at, &surface) && surface <= feet[1] + 2.0f &&
			    surface >= feet[1] - LF_FISHING_REACH)
				return TRUE;
		}
	}
	return FALSE;
}

/* the water tiles among @samples points on a ring of @radius */
static guint
water_tiles(
	LfOverworld  *overworld,
	const gfloat *feet,
	gfloat        radius,
	guint         samples
){
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < samples; i++) {
		gfloat angle = 6.2831853f * (gfloat)i / (gfloat)samples;
		guint record;

		if (lf_overworld_get_tile_at(overworld, feet[0] + cosf(angle) * radius, feet[2] + sinf(angle) * radius,
		                             &record) && record == 0)
			count++;
	}
	return count;
}

LfFishingWater
lf_fishing_get_water(LfFishing *self)
{
	LfWorld *world;
	LfPlayerMotor *motor;
	gfloat feet[3];
	gfloat radius;
	guint near;

	g_return_val_if_fail(LF_IS_FISHING(self), LF_FISHING_WATER_NONE);

	if (self->water_override >= 0)
		return (LfFishingWater)self->water_override;
	if (!player_feet(self, feet))
		return LF_FISHING_WATER_NONE;
	world = lf_session_get_world(self->session);
	if (world == NULL)
		return LF_FISHING_WATER_NONE;
	switch (lf_world_get_space(world)) {
	case LF_SPACE_DUNGEON:
		motor = lf_session_get_player_motor(self->session);
		return motor != NULL && dungeon_water(lf_player_motor_get_water(motor), feet)
		       ? LF_FISHING_WATER_DUNGEON : LF_FISHING_WATER_NONE;
	case LF_SPACE_EXTERIOR:
		/* M15 (U15.4): out at sea over deep water, the deep-sea grounds
		 * (the sea's region API; nothing with sea.enabled off) */
		if (lf_sea_get_for_session(self->session) != NULL &&
		    lf_sea_is_enabled(lf_sea_get_for_session(self->session)) &&
		    lf_sea_get_player_region(lf_sea_get_for_session(self->session)) >= LF_SEA_REGION_DEEP)
			return LF_FISHING_WATER_DEEP;
		if (lf_world_get_overworld(world) == NULL)
			return LF_FISHING_WATER_NONE;
		near = 0;
		for (radius = 1.0f; radius <= LF_FISHING_REACH && near == 0; radius += 1.5f)
			near += water_tiles(lf_world_get_overworld(world), feet, radius, 8);
		if (near == 0)
			return LF_FISHING_WATER_NONE;
		return water_tiles(lf_world_get_overworld(world), feet, COAST_RADIUS, COAST_SAMPLES) >= COAST_SHARE
		       ? LF_FISHING_WATER_COAST : LF_FISHING_WATER_RIVER;
	case LF_SPACE_NONE:
	case LF_SPACE_INTERIOR:
	default:
		return LF_FISHING_WATER_NONE;
	}
}

static gint
climate_now(LfFishing *self)
{
	LfWorld *world;
	gint map_x;
	gint map_y;
	gint climate;

	if (self->climate_override >= 0 || self->session == NULL)
		return self->climate_override >= 0 ? self->climate_override : LF_WEATHER_CLIMATE_WOODLANDS;
	world = lf_session_get_world(self->session);
	if (world == NULL || !lf_world_get_map_pixel(world, &map_x, &map_y) || lf_world_get_maps(world) == NULL)
		return LF_WEATHER_CLIMATE_WOODLANDS;
	climate = lf_maps_file_get_climate_index(lf_world_get_maps(world), map_x, map_y);
	return climate < 0 ? LF_WEATHER_CLIMATE_WOODLANDS : (gint)lf_weather_climate_from_world(climate);
}

static gint
hour_now(LfFishing *self)
{
	if (self->hour_override >= 0 || self->session == NULL || lf_session_get_world_time(self->session) == NULL)
		return self->hour_override >= 0 ? self->hour_override : 12;
	return lf_world_time_get_hour(lf_session_get_world_time(self->session));
}

/* TRUE when @hour lies in [from, to), wrapping past midnight */
static gboolean
in_hours(
	gint hour,
	gint from,
	gint to
){
	if (from < to)
		return hour >= from && hour < to;
	return hour >= from || hour < to;
}

const gchar *
lf_fishing_pick_catch(
	LfFishing      *self,
	LfFishingWater  water,
	gint            climate,
	gint            hour,
	const gchar    *bait,
	guint           skill,
	gdouble         roll
){
	const LfPtData *d;
	gint64 total;
	gint64 pick;
	guint i;

	g_return_val_if_fail(LF_IS_FISHING(self), NULL);

	if (water == LF_FISHING_WATER_NONE || !isfinite(roll) || roll < 0.0 || roll >= 1.0)
		return NULL;
	d = data_of(self);
	/* two passes: the weights of what bites, then the draw */
	total = 0;
	for (i = 0; i < d->catches->len; i++) {
		const LfPtCatch *c = (const LfPtCatch *)g_ptr_array_index(d->catches, i);

		if ((c->waters & (1u << water)) == 0 || (c->climates != 0 && (climate < 0 || climate > 31 ||
		    (c->climates & (1u << climate)) == 0)) || !in_hours(hour, c->from, c->to) ||
		    (guint)c->skill > skill || (c->bait != NULL && g_strcmp0(c->bait, bait) != 0))
			continue;
		total += c->weight;
	}
	if (total == 0)
		return NULL;
	pick = (gint64)(roll * (gdouble)total);
	for (i = 0; i < d->catches->len; i++) {
		const LfPtCatch *c = (const LfPtCatch *)g_ptr_array_index(d->catches, i);

		if ((c->waters & (1u << water)) == 0 || (c->climates != 0 && (climate < 0 || climate > 31 ||
		    (c->climates & (1u << climate)) == 0)) || !in_hours(hour, c->from, c->to) ||
		    (guint)c->skill > skill || (c->bait != NULL && g_strcmp0(c->bait, bait) != 0))
			continue;
		if (pick < c->weight)
			return c->material;
		pick -= c->weight;
	}
	return NULL;
}

/* =========================================================================
 * The cast
 * ========================================================================= */


gboolean
lf_fishing_cast(
	LfFishing  *self,
	GError    **error
){
	const LfPtData *d;
	const gchar *bait;
	LfFishingWater water;
	LfRandom *random;

	g_return_val_if_fail(LF_IS_FISHING(self), FALSE);

	if (!lf_fishing_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "fishing is off (fishing.enabled)");
		return FALSE;
	}
	if (self->state == LF_FISHING_STATE_CASTING || self->state == LF_FISHING_STATE_WAITING ||
	    self->state == LF_FISHING_STATE_BITE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "your line is already out");
		return FALSE;
	}
	d = data_of(self);
	if (!lf_professions_knows(self->professions, d->fish_profession)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you have not learned %s",
		            lf_professions_table_get_name(lf_professions_get_table(self->professions), d->fish_profession));
		return FALSE;
	}
	water = lf_fishing_get_water(self);
	if (water == LF_FISHING_WATER_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "there is no water to fish in here");
		return FALSE;
	}
	random = random_of(self);

	/* --- the bait goes on the hook while the bag holds it --- */
	g_clear_pointer(&self->bait, g_free);
	bait = lf_professions_get_bait(self->professions);
	if (bait != NULL && lf_materials_bag_take(lf_professions_get_bag(self->professions), bait, 1, NULL))
		self->bait = g_strdup(bait);

	self->water = water;
	self->has_cast_point = player_feet(self, self->cast_point);
	self->bite_delay = d->fish_bite_lo + lf_random_double(random) * (d->fish_bite_hi - d->fish_bite_lo);
	if (self->bait != NULL)
		self->bite_delay = self->bite_delay * d->fish_bait_bite / 100.0;
	self->timer = d->fish_cast;
	g_clear_object(&self->act);
	set_status(self, "You cast your line.");
	set_state(self, LF_FISHING_STATE_CASTING);
	return TRUE;
}

/* the catch of a bite (grade NONE: resolved on the skill) */
static void
resolve(
	LfFishing     *self,
	LfTimingGrade  grade
){
	g_autofree gchar *text = NULL;
	const LfPtData *d;
	const LfPtCatch *c;
	const gchar *material;
	LfRandom *random;
	LfItemTier tier;
	gboolean landed;
	guint skill;
	gint chance;
	gint over;
	guint i;

	d = data_of(self);
	random = random_of(self);
	skill = lf_professions_get_skill(self->professions, d->fish_profession);
	g_clear_object(&self->act);
	self->timer = LF_FISHING_RESULT_SECONDS;

	/* --- landed? the act decides, else the skill --- */
	if (grade == LF_TIMING_GRADE_NONE) {
		chance = MIN(d->fish_catch_cap, d->fish_catch_base + (gint)skill * d->fish_catch_per_skill);
		landed = lf_random_double(random) * 1000.0 < (gdouble)chance;
	} else {
		landed = grade != LF_TIMING_GRADE_MISS;
	}
	material = landed ? lf_fishing_pick_catch(self, self->water, climate_now(self), hour_now(self), self->bait,
	                                          skill, lf_random_double(random)) : NULL;
	g_clear_pointer(&self->bait, g_free);
	if (material == NULL) {
		post(self, landed ? "Nothing bites here." : "The fish got away.");
		set_state(self, LF_FISHING_STATE_ESCAPED);
		return;
	}

	/* --- the catch: a tier like a gathered yield, perfect lifts it --- */
	c = NULL;
	for (i = 0; i < d->catches->len && c == NULL; i++)
		if (g_strcmp0(((const LfPtCatch *)g_ptr_array_index(d->catches, i))->material, material) == 0)
			c = (const LfPtCatch *)g_ptr_array_index(d->catches, i);
	over = (gint)skill - (c != NULL ? c->skill : 1);
	{
		gdouble scale = 1.0 + (gdouble)MAX(over, 0) / 25.0;
		gdouble rare = MIN(1000.0, d->gather_rare * scale);
		gdouble uncommon = MIN(1000.0 - rare, d->gather_uncommon * scale);
		gdouble roll = lf_random_double(random) * 1000.0;

		tier = roll < rare ? LF_ITEM_TIER_RARE : roll < rare + uncommon ? LF_ITEM_TIER_UNCOMMON
		                                                               : LF_ITEM_TIER_COMMON;
	}
	if (grade == LF_TIMING_GRADE_PERFECT && tier < LF_ITEM_TIER_EPIC)
		tier++;
	lf_materials_bag_add(lf_professions_get_bag(self->professions), material, tier, 1);
	g_free(self->last_catch);
	self->last_catch = g_strdup(material);
	self->last_tier = tier;
	self->last_grade = grade;
	self->catches++;
	lf_professions_note_practice(self->professions, d->fish_profession, c != NULL ? (guint)c->skill : 1u,
	                             random);

	text = g_strdup_printf("You caught a %s (%s)!",
	                       lf_professions_table_get_name(lf_professions_get_table(self->professions), material),
	                       lf_item_tier_get_label(tier));
	post(self, text);
	if (self->hooks != NULL) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_FISH_CAUGHT);
		lf_hook_event_set_string(event, "material", material);
		lf_hook_event_set_string(event, "tier", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier));
		lf_hook_event_set_string(event, "water", lf_enum_to_nick(LF_TYPE_FISHING_WATER, (gint)self->water));
		lf_hook_event_set_string(event, "grade", lf_enum_to_nick(LF_TYPE_TIMING_GRADE, (gint)grade));
		lf_hook_event_set_int(event, "count", 1);
		lf_hook_bus_emit(self->hooks, event);
	}
	g_signal_emit(self, signals[SIGNAL_CAUGHT], 0, material, (gint)tier, 1);
	set_state(self, LF_FISHING_STATE_CAUGHT);
}

/* the line comes in empty; nothing is caught */
static void
pull_in(
	LfFishing   *self,
	const gchar *why
){
	g_clear_object(&self->act);
	g_clear_pointer(&self->bait, g_free);
	self->timer = 0.0;
	if (why != NULL)
		set_status(self, why);
	set_state(self, LF_FISHING_STATE_IDLE);
}

LfTimingGrade
lf_fishing_reel(LfFishing *self)
{
	LfTimingGrade grade;

	g_return_val_if_fail(LF_IS_FISHING(self), LF_TIMING_GRADE_NONE);

	switch (self->state) {
	case LF_FISHING_STATE_BITE:
		grade = self->act != NULL ? lf_timing_act_strike(self->act) : LF_TIMING_GRADE_GOOD;
		resolve(self, grade);
		return grade;
	case LF_FISHING_STATE_CASTING:
	case LF_FISHING_STATE_WAITING:
		pull_in(self, "You reel in an empty line.");
		return LF_TIMING_GRADE_NONE;
	case LF_FISHING_STATE_IDLE:
	case LF_FISHING_STATE_CAUGHT:
	case LF_FISHING_STATE_ESCAPED:
	default:
		return LF_TIMING_GRADE_NONE;
	}
}

void
lf_fishing_cancel(LfFishing *self)
{
	g_return_if_fail(LF_IS_FISHING(self));

	self->repeat = FALSE;
	self->held = FALSE;
	if (self->state != LF_FISHING_STATE_IDLE)
		pull_in(self, "You stop fishing.");
}

gboolean
lf_fishing_is_repeating(LfFishing *self)
{
	g_return_val_if_fail(LF_IS_FISHING(self), FALSE);
	return self->repeat || (mode_of(self) == LF_FISHING_REPEAT_HOLD && self->held);
}

void
lf_fishing_set_repeat(
	LfFishing *self,
	gboolean   repeat
){
	g_return_if_fail(LF_IS_FISHING(self));
	self->repeat = repeat;
}

void
lf_fishing_press(LfFishing *self)
{
	g_autoptr(GError) error = NULL;
	LfFishingRepeat mode;

	g_return_if_fail(LF_IS_FISHING(self));

	if (!lf_fishing_is_enabled(self))
		return;
	mode = mode_of(self);
	switch (self->state) {
	case LF_FISHING_STATE_BITE:
		lf_fishing_reel(self);
		return;
	case LF_FISHING_STATE_CASTING:
	case LF_FISHING_STATE_WAITING:
		/* toggled on: this press stops it; otherwise reel in empty */
		if (mode == LF_FISHING_REPEAT_TOGGLE && self->repeat)
			lf_fishing_cancel(self);
		else
			lf_fishing_reel(self);
		return;
	case LF_FISHING_STATE_CAUGHT:
	case LF_FISHING_STATE_ESCAPED:
		if (mode == LF_FISHING_REPEAT_TOGGLE && self->repeat) {
			lf_fishing_cancel(self);
			return;
		}
		break;
	case LF_FISHING_STATE_IDLE:
	default:
		break;
	}
	if (!lf_fishing_cast(self, &error)) {
		post(self, error->message);
		self->repeat = FALSE;
		return;
	}
	self->repeat = mode == LF_FISHING_REPEAT_TOGGLE;
	self->held = mode == LF_FISHING_REPEAT_HOLD;
}

void
lf_fishing_set_held(
	LfFishing *self,
	gboolean   held
){
	g_return_if_fail(LF_IS_FISHING(self));
	self->held = held;
}

void
lf_fishing_update(
	LfFishing *self,
	gdouble    delta
){
	const LfPtData *d;
	gfloat feet[3];

	g_return_if_fail(LF_IS_FISHING(self));

	if (self->state == LF_FISHING_STATE_IDLE || !isfinite(delta) || delta <= 0.0)
		return;
	if (!lf_fishing_is_enabled(self)) {
		lf_fishing_cancel(self);
		return;
	}
	/* --- walking away pulls the line in and stops the repeat --- */
	if (self->has_cast_point && self->state != LF_FISHING_STATE_CAUGHT && self->state != LF_FISHING_STATE_ESCAPED &&
	    player_feet(self, feet)) {
		gfloat dx = feet[0] - self->cast_point[0];
		gfloat dz = feet[2] - self->cast_point[2];

		if (dx * dx + dz * dz > MOVE_CANCEL * MOVE_CANCEL) {
			lf_fishing_cancel(self);
			return;
		}
	}
	d = data_of(self);
	switch (self->state) {
	case LF_FISHING_STATE_CASTING:
		self->timer -= delta;
		if (self->timer <= 0.0) {
			self->timer = self->bite_delay;
			set_status(self, "Waiting for a bite...");
			set_state(self, LF_FISHING_STATE_WAITING);
		}
		break;
	case LF_FISHING_STATE_WAITING:
		self->timer -= delta;
		if (self->timer <= 0.0) {
			LfRandom *random = random_of(self);
			gdouble start = 0.15 + lf_random_double(random) * (0.85 - BITE_ZONE_WIDTH - 0.15);

			/* the act is the reel: without it the bite resolves on the skill */
			if (option_bool(self, "fishing-timing-act", TRUE))
				self->act = lf_timing_act_new(BITE_SPEED, start, BITE_ZONE_WIDTH, BITE_PERFECT_WIDTH, d->fish_window);
			self->timer = d->fish_window;
			set_status(self, "A bite! Reel in!");
			set_state(self, LF_FISHING_STATE_BITE);
		}
		break;
	case LF_FISHING_STATE_BITE:
		self->timer -= delta;
		if (self->act != NULL)
			lf_timing_act_update(self->act, delta);
		/* the act ran out unreeled: the skill decides */
		if (self->timer <= 0.0 || (self->act != NULL && lf_timing_act_is_finished(self->act)))
			resolve(self, LF_TIMING_GRADE_NONE);
		break;
	case LF_FISHING_STATE_CAUGHT:
	case LF_FISHING_STATE_ESCAPED:
		self->timer -= delta;
		if (self->timer > 0.0)
			break;
		if (lf_fishing_is_repeating(self)) {
			g_autoptr(GError) error = NULL;

			if (!lf_fishing_cast(self, &error)) {
				post(self, error->message);
				self->repeat = FALSE;
				self->held = FALSE;
				set_state(self, LF_FISHING_STATE_IDLE);
			}
		} else {
			set_state(self, LF_FISHING_STATE_IDLE);
		}
		break;
	case LF_FISHING_STATE_IDLE:
	default:
		break;
	}
}

LfFishingState
lf_fishing_get_state(LfFishing *self)
{
	g_return_val_if_fail(LF_IS_FISHING(self), LF_FISHING_STATE_IDLE);
	return self->state;
}

LfTimingAct *
lf_fishing_get_act(LfFishing *self)
{
	g_return_val_if_fail(LF_IS_FISHING(self), NULL);
	return self->act;
}

gdouble
lf_fishing_get_time_left(LfFishing *self)
{
	g_return_val_if_fail(LF_IS_FISHING(self), 0.0);
	return self->state == LF_FISHING_STATE_IDLE ? 0.0 : MAX(self->timer, 0.0);
}

const gchar *
lf_fishing_get_last_catch(
	LfFishing     *self,
	LfItemTier    *out_tier,
	LfTimingGrade *out_grade
){
	g_return_val_if_fail(LF_IS_FISHING(self), NULL);

	if (out_tier != NULL)
		*out_tier = self->last_catch != NULL ? self->last_tier : LF_ITEM_TIER_NONE;
	if (out_grade != NULL)
		*out_grade = self->last_grade;
	return self->last_catch;
}

guint
lf_fishing_get_catch_count(LfFishing *self)
{
	g_return_val_if_fail(LF_IS_FISHING(self), 0);
	return self->catches;
}

const gchar *
lf_fishing_get_status(LfFishing *self)
{
	g_return_val_if_fail(LF_IS_FISHING(self), "");
	return self->status;
}

/* =========================================================================
 * The session
 * ========================================================================= */

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFishing *self;
	gdouble delta;

	self = LF_FISHING(user_data);
	delta = lf_hook_event_get_double(event, "delta", 0.0);
	lf_fishing_update(self, delta);
	return FALSE;
}

static gboolean
on_reset(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_fishing_cancel(LF_FISHING(user_data));
	return FALSE;
}

LfFishing *
lf_fishing_attach(LfSession *session)
{
	LfProfessions *professions;
	LfFishing *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_fishing_get_for_session(session);
	if (self != NULL)
		return self;
	professions = lf_professions_attach(session);
	if (professions == NULL)
		return NULL;
	self = lf_fishing_new(professions);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), FISHING_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->hook_ids[HOOK_PRE_UPDATE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE,
		                                                           FISHING_HOOK_OWNER, on_pre_update, self, NULL, 0);
		self->hook_ids[HOOK_SPACE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_SPACE_CHANGED, FISHING_HOOK_OWNER,
		                                                      on_reset, self, NULL, 0);
		self->hook_ids[HOOK_NEW_GAME] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, FISHING_HOOK_OWNER,
		                                                         on_reset, self, NULL, 0);
		self->hook_ids[HOOK_LOAD] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, FISHING_HOOK_OWNER, on_reset,
		                                                     self, NULL, 0);
	}
	return self;
}

LfFishing *
lf_fishing_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfFishing *)g_object_get_data(G_OBJECT(session), FISHING_DATA_KEY);
}

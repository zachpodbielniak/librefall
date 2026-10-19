/*
 * lf-survival.c - hunger, thirst, sleep, wetness and the felt temperature (M13, U13.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Re-derived from the documented behaviour of a Daggerfall Unity mod
 * (Climates & Calories); no code or text of it is used, every number is
 * in data/tables/survival.yaml and data/tables/tavern-menus.yaml and
 * every message is ours.  The state is plain numbers advanced a game
 * minute at a time (lf_survival_advance()); a session's survival reads
 * where the player is every tick (lf_survival_sample_env()) and settles
 * the minutes the clock moved, asleep while #LfRest runs (the kind of
 * rest decides what an hour pays back), and merges the stages'
 * attribute penalties into the player's live attributes on every magic
 * round.  See docs/survival/survival.org.
 */

#include "librefall.h"
#include "survival/lf-survival-private.h"
#include "save/lf-save-migrations-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define SURVIVAL_DATA_KEY   "lf-survival"
#define SURVIVAL_HOOK_OWNER "survival"
#define SECONDS_PER_HOUR    (3600)
#define MINUTES_PER_HOUR    (60.0)
#define MEAL_WARMTH_MINUTES (180.0)
#define HUNGER_MAX          (100000.0)
#define TRAVEL_JUMP_MINUTES (360)      /* an awake jump longer than this is travel */
#define ADVANCE_CAP_MINUTES (2880)     /* most minutes one settling charges */
#define CAMP_FIRE_WARD      (25)       /* a fire beside a camp turns away this much more */
#define WARD_MAX            (90)

G_DEFINE_ENUM_TYPE(LfSurvivalNeed, lf_survival_need,
	G_DEFINE_ENUM_VALUE(LF_SURVIVAL_NEED_HUNGER, "hunger"),
	G_DEFINE_ENUM_VALUE(LF_SURVIVAL_NEED_THIRST, "thirst"),
	G_DEFINE_ENUM_VALUE(LF_SURVIVAL_NEED_SLEEP, "sleep"),
	G_DEFINE_ENUM_VALUE(LF_SURVIVAL_NEED_WETNESS, "wetness"),
	G_DEFINE_ENUM_VALUE(LF_SURVIVAL_NEED_TEMPERATURE, "temperature"))

G_DEFINE_ENUM_TYPE(LfSurvivalRestKind, lf_survival_rest_kind,
	G_DEFINE_ENUM_VALUE(LF_SURVIVAL_REST_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_SURVIVAL_REST_BED, "bed"),
	G_DEFINE_ENUM_VALUE(LF_SURVIVAL_REST_CAMP, "camp"),
	G_DEFINE_ENUM_VALUE(LF_SURVIVAL_REST_FIRE, "fire"),
	G_DEFINE_ENUM_VALUE(LF_SURVIVAL_REST_ROUGH, "rough"))

G_DEFINE_BOXED_TYPE(LfSurvivalEnv, lf_survival_env, lf_survival_env_copy, lf_survival_env_free)

/* the stage names, by need (temperature: -3 .. 3 stored at + 3) */
static const gchar *const hunger_nicks[] = { "sated", "peckish", "hungry", "starving", NULL };
static const gchar *const thirst_nicks[] = { "quenched", "thirsty", "parched", "dehydrated", NULL };
static const gchar *const sleep_nicks[] = { "rested", "tired", "drowsy", "exhausted", NULL };
static const gchar *const wetness_nicks[] = { "dry", "damp", "wet", "soaked", "drenched", NULL };
static const gchar *const temperature_nicks[] = {
	"freezing", "cold", "chilly", "comfortable", "warm", "hot", "scorching", NULL
};

/* what a stage says when the need gets there (worse); NULL says nothing */
static const gchar *const hunger_words[] = {
	NULL, "You could eat something.", "You are hungry.", "You are starving!"
};
static const gchar *const thirst_words[] = {
	NULL, "You are thirsty.", "Your throat is parched.", "You are badly dehydrated!"
};
static const gchar *const sleep_words[] = {
	NULL, "You are getting tired.", "You can barely keep your eyes open.", "You are exhausted!"
};
static const gchar *const wetness_words[] = {
	NULL, NULL, "You are wet.", "You are soaked through.", "You are drenched to the bone."
};
static const gchar *const temperature_words[] = {
	"You are freezing!", "You are cold.", "It is chilly.", "You feel comfortable.",
	"It is warm.", "You are hot.", "The heat is unbearable!"
};

/*
 * The attribute penalties of the stages (our own numbers, see
 * docs/survival/survival.org): need, stage, then the eight attributes
 * (Strength, Intelligence, Willpower, Agility, Endurance, Personality,
 * Speed, Luck).  Temperature stages are -3 .. 3.
 */
typedef struct {
	LfSurvivalNeed need;
	gint           stage;
	gint           mods[LF_ATTRIBUTE_COUNT];
} Penalty;

static const Penalty penalties[] = {
	{ LF_SURVIVAL_NEED_HUNGER, 2, { -2, 0, 0, 0, -2, 0, 0, 0 } },
	{ LF_SURVIVAL_NEED_HUNGER, 3, { -5, 0, -3, -3, -5, 0, -3, 0 } },
	{ LF_SURVIVAL_NEED_THIRST, 2, { 0, -2, 0, -3, 0, 0, -3, 0 } },
	{ LF_SURVIVAL_NEED_THIRST, 3, { 0, -5, 0, -6, -4, 0, -6, 0 } },
	{ LF_SURVIVAL_NEED_SLEEP, 1, { 0, -1, -1, 0, 0, 0, 0, 0 } },
	{ LF_SURVIVAL_NEED_SLEEP, 2, { 0, -4, -4, -2, 0, 0, 0, 0 } },
	{ LF_SURVIVAL_NEED_SLEEP, 3, { 0, -8, -8, -5, 0, 0, -5, 0 } },
	{ LF_SURVIVAL_NEED_WETNESS, 3, { 0, 0, 0, 0, 0, 0, -1, 0 } },
	{ LF_SURVIVAL_NEED_WETNESS, 4, { 0, 0, 0, -2, 0, 0, -3, 0 } },
	{ LF_SURVIVAL_NEED_TEMPERATURE, -2, { 0, 0, 0, -3, 0, 0, -3, 0 } },
	{ LF_SURVIVAL_NEED_TEMPERATURE, -3, { -4, 0, 0, -8, 0, 0, -8, 0 } },
	{ LF_SURVIVAL_NEED_TEMPERATURE, 2, { 0, 0, -2, 0, -3, 0, 0, 0 } },
	{ LF_SURVIVAL_NEED_TEMPERATURE, 3, { -4, 0, -5, 0, -8, 0, 0, 0 } }
};

enum {
	HOOK_PRE_UPDATE,
	HOOK_MAGIC_ROUND,
	HOOK_REST_START,
	HOOK_REST_END,
	HOOK_NEW_GAME,
	HOOK_LOAD,
	N_HOOKS
};

enum {
	SIGNAL_CHANGED,
	SIGNAL_THRESHOLD,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* a burning campfire */
typedef struct {
	gchar   *space;        /* the space key it burns in */
	gfloat   position[3];
	guint64  until;        /* world seconds it burns out */
} Fire;

struct _LfSurvival {
	GObject             parent_instance;

	LfSvData            data;
	/* gaps (G10): each region's dominant climate and centre row (region_profiles()) */
	gboolean            profiles_done;
	gboolean            profiles_ok;
	gint                region_climate[LF_SV_REGIONS];
	gint                region_row[LF_SV_REGIONS];

	/* the needs */
	gdouble             hunger;       /* minutes */
	gdouble             thirst;
	gdouble             sleep;        /* hours of debt */
	gdouble             wetness;
	gdouble             felt;         /* the last computed temperature */
	gdouble             awake;        /* minutes awake */
	gdouble             meal_warmth;
	gdouble             meal_minutes;
	gdouble             hurt_clock;   /* minutes at an extreme since the last hurt */
	gint                stages[LF_SURVIVAL_NEED_COUNT];
	gint                penalty[LF_ATTRIBUTE_COUNT];
	GHashTable         *pack;         /* provision id (table's) -> count */
	GPtrArray          *fires;        /* Fire* */

	/* the running rest */
	LfSurvivalRestKind  rest_kind;
	gboolean            camp_pending;
	const LfSvItem     *camp_gear;
	gboolean            draught;
	gboolean            rest_warned;
	guint64             rest_warned_hour;

	/* attachment */
	LfSession          *session;      /* weak pointer */
	LfHookBus          *hooks;        /* owned, nullable */
	guint               hook_ids[N_HOOKS];
	LfWorld            *world;        /* weak pointer while connected */
	gulong              origin_handler;
	guint32             last_minute;  /* the classic minute settled */
	gboolean            clock_set;
	gboolean            restored;

	/* without a session */
	gboolean            enabled;
	LfEntity           *player;       /* owned, nullable */
	guint64             now;          /* seconds */
};

G_DEFINE_FINAL_TYPE(LfSurvival, lf_survival, G_TYPE_OBJECT)

/* =========================================================================
 * The environment record
 * ========================================================================= */

void
lf_survival_env_init(LfSurvivalEnv *env)
{
	g_return_if_fail(env != NULL);

	memset(env, 0, sizeof(*env));
	env->climate = 231;
	env->region = -1;
	env->month = 5;
	env->hour = 12.0;
	env->weather = LF_WEATHER_TYPE_SUNNY;
	env->space = LF_SPACE_EXTERIOR;
	env->water = LF_WATER_DEPTH_NONE;
}

LfSurvivalEnv *
lf_survival_env_copy(const LfSurvivalEnv *env)
{
	g_return_val_if_fail(env != NULL, NULL);
	return (LfSurvivalEnv *)g_memdup2(env, sizeof(*env));
}

void
lf_survival_env_free(LfSurvivalEnv *env)
{
	g_free(env);
}

/* =========================================================================
 * GObject
 * ========================================================================= */

static void
fire_free(gpointer data)
{
	g_free(((Fire *)data)->space);
	g_free(data);
}

static void
on_origin_shifted(
	LfWorld  *world,
	gfloat    x,
	gfloat    y,
	gfloat    z,
	gpointer  user_data
);

static void
lf_survival_dispose(GObject *object)
{
	LfSurvival *self;
	guint i;

	self = LF_SURVIVAL(object);
	if (self->hooks != NULL) {
		for (i = 0; i < N_HOOKS; i++)
			if (self->hook_ids[i] != 0)
				lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
		memset(self->hook_ids, 0, sizeof(self->hook_ids));
	}
	g_clear_object(&self->hooks);
	if (self->world != NULL) {
		g_signal_handler_disconnect(self->world, self->origin_handler);
		g_object_remove_weak_pointer(G_OBJECT(self->world), (gpointer *)&self->world);
		self->world = NULL;
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->player);
	G_OBJECT_CLASS(lf_survival_parent_class)->dispose(object);
}

static void
lf_survival_finalize(GObject *object)
{
	LfSurvival *self;

	self = LF_SURVIVAL(object);
	lf_sv_data_clear(&self->data);
	g_hash_table_unref(self->pack);
	g_ptr_array_unref(self->fires);
	G_OBJECT_CLASS(lf_survival_parent_class)->finalize(object);
}

static void
lf_survival_class_init(LfSurvivalClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_survival_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_survival_finalize;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                       NULL, NULL, NULL, G_TYPE_NONE, 0);
	signals[SIGNAL_THRESHOLD] = g_signal_new("threshold", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                         NULL, NULL, NULL, G_TYPE_NONE, 3, LF_TYPE_SURVIVAL_NEED,
	                                         G_TYPE_INT, G_TYPE_INT);
}

static void
lf_survival_init(LfSurvival *self)
{
	self->pack = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->fires = g_ptr_array_new_with_free_func(fire_free);
	self->enabled = TRUE;
	self->felt = 0.0;
}

LfSurvival *
lf_survival_new_from_tables(
	GVariant  *survival,
	GVariant  *menus,
	GError   **error
){
	g_autoptr(LfSurvival) self = NULL;

	g_return_val_if_fail(survival != NULL && menus != NULL, NULL);

	self = (LfSurvival *)g_object_new(LF_TYPE_SURVIVAL, NULL);
	if (!lf_sv_data_parse(&self->data, survival, menus, error))
		return NULL;
	return g_steal_pointer(&self);
}

LfSurvival *
lf_survival_new(GError **error)
{
	GVariant *survival;
	GVariant *menus;

	survival = lf_tables_get_data(lf_tables_get_default(), "survival");
	menus = lf_tables_get_data(lf_tables_get_default(), "tavern-menus");
	if (survival == NULL || menus == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "survival: the built-in tables lack \"survival\" or \"tavern-menus\"");
		return NULL;
	}
	return lf_survival_new_from_tables(survival, menus, error);
}

/* =========================================================================
 * Helpers
 * ========================================================================= */

static LfConfig *
config_of(LfSurvival *self)
{
	return self->session != NULL ? lf_session_get_config(self->session) : NULL;
}

static gboolean
option_bool(
	LfSurvival  *self,
	const gchar *name,
	gboolean     fallback
){
	LfConfig *config;
	gboolean value;

	config = config_of(self);
	if (config == NULL)
		return fallback;
	value = fallback;
	g_object_get(config, name, &value, NULL);
	return value;
}

static gdouble
option_double(
	LfSurvival  *self,
	const gchar *name,
	gdouble      fallback
){
	LfConfig *config;
	gdouble value;

	config = config_of(self);
	if (config == NULL)
		return fallback;
	value = fallback;
	g_object_get(config, name, &value, NULL);
	return value;
}

static LfEntity *
player_of(LfSurvival *self)
{
	LfPlayer *player;

	if (self->session == NULL)
		return self->player;
	player = lf_session_get_player(self->session);
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static void
changed(LfSurvival *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

static void
message(
	LfSurvival  *self,
	const gchar *text
){
	if (self->session != NULL && text != NULL)
		lf_session_post_message(self->session, text);
}

static guint64
now_seconds(LfSurvival *self)
{
	if (self->session != NULL && lf_session_get_world_time(self->session) != NULL)
		return lf_world_time_to_seconds(lf_session_get_world_time(self->session));
	return self->now;
}

/* the key of the active space ("" without a world) */
static gchar *
space_key(LfSurvival *self)
{
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	return world != NULL ? lf_world_get_space_key(world) : g_strdup("");
}

static const gchar *const *
nicks_of(LfSurvivalNeed need)
{
	switch (need) {
	case LF_SURVIVAL_NEED_HUNGER:
		return hunger_nicks;
	case LF_SURVIVAL_NEED_THIRST:
		return thirst_nicks;
	case LF_SURVIVAL_NEED_SLEEP:
		return sleep_nicks;
	case LF_SURVIVAL_NEED_WETNESS:
		return wetness_nicks;
	case LF_SURVIVAL_NEED_TEMPERATURE:
	default:
		return temperature_nicks;
	}
}

const gchar *
lf_survival_stage_nick(
	LfSurvivalNeed need,
	gint           stage
){
	const gchar *const *nicks;
	gint index;
	gint count;

	nicks = nicks_of(need);
	index = need == LF_SURVIVAL_NEED_TEMPERATURE ? stage + 3 : stage;
	for (count = 0; nicks[count] != NULL; count++)
		;
	if (index < 0 || index >= count)
		return NULL;
	return nicks[index];
}

/* the stage of each need from its value */
static gint
stage_of(
	LfSurvival     *self,
	LfSurvivalNeed  need
){
	const LfSvData *d;
	const gdouble *edges;
	gdouble value;
	guint count;
	guint i;
	gint stage;

	d = &self->data;
	switch (need) {
	case LF_SURVIVAL_NEED_HUNGER:
		edges = d->hunger_stages;
		count = 3;
		value = self->hunger;
		break;
	case LF_SURVIVAL_NEED_THIRST:
		edges = d->thirst_stages;
		count = 3;
		value = self->thirst;
		break;
	case LF_SURVIVAL_NEED_SLEEP:
		edges = d->sleep_stages;
		count = 3;
		value = self->sleep;
		break;
	case LF_SURVIVAL_NEED_WETNESS:
		edges = d->wetness_stages;
		count = 4;
		value = self->wetness;
		break;
	case LF_SURVIVAL_NEED_TEMPERATURE:
	default:
		/* bands: strictly past an edge is the next band */
		stage = 0;
		for (i = 0; i < 3; i++)
			if (fabs(self->felt) > d->bands[i])
				stage = (gint)i + 1;
		return self->felt < 0.0 ? -stage : stage;
	}
	stage = 0;
	for (i = 0; i < count; i++)
		if (value >= edges[i])
			stage = (gint)i + 1;
	return stage;
}

static void
recompute_penalties(LfSurvival *self)
{
	guint i;
	guint a;

	memset(self->penalty, 0, sizeof(self->penalty));
	for (i = 0; i < G_N_ELEMENTS(penalties); i++) {
		if (self->stages[penalties[i].need] != penalties[i].stage)
			continue;
		for (a = 0; a < LF_ATTRIBUTE_COUNT; a++)
			self->penalty[a] += penalties[i].mods[a];
	}
}

/* the words of a stage reached, NULL for none */
static const gchar *
words_of(
	LfSurvivalNeed need,
	gint           stage,
	gint           previous
){
	switch (need) {
	case LF_SURVIVAL_NEED_HUNGER:
		return stage > previous && stage < 4 ? hunger_words[stage] : NULL;
	case LF_SURVIVAL_NEED_THIRST:
		return stage > previous && stage < 4 ? thirst_words[stage] : NULL;
	case LF_SURVIVAL_NEED_SLEEP:
		return stage > previous && stage < 4 ? sleep_words[stage] : NULL;
	case LF_SURVIVAL_NEED_WETNESS:
		return stage > previous && stage < 5 ? wetness_words[stage] : NULL;
	case LF_SURVIVAL_NEED_TEMPERATURE:
	default:
		/* away from comfort says the band; back to comfort from cold or
		 * hot says so too */
		if (stage < -3 || stage > 3)
			return NULL;
		if (abs(stage) > abs(previous) || (stage == 0 && abs(previous) >= 2))
			return temperature_words[stage + 3];
		return NULL;
	}
}

/*
 * tell:
 * The stages after a change: every need whose stage moved emits the
 * signal and the hook and says its words; the penalties follow.
 */
static void
tell(LfSurvival *self)
{
	guint n;

	for (n = 0; n < LF_SURVIVAL_NEED_COUNT; n++) {
		gint previous;
		gint stage;

		previous = self->stages[n];
		stage = stage_of(self, (LfSurvivalNeed)n);
		if (stage == previous)
			continue;
		self->stages[n] = stage;
		g_signal_emit(self, signals[SIGNAL_THRESHOLD], 0, (LfSurvivalNeed)n, stage, previous);
		if (self->hooks != NULL) {
			g_autoptr(LfHookEvent) event = NULL;

			event = lf_hook_event_new(LF_HOOK_SURVIVAL_THRESHOLD);
			lf_hook_event_set_string(event, "need", lf_enum_to_nick(LF_TYPE_SURVIVAL_NEED, (gint)n));
			lf_hook_event_set_string(event, "stage", lf_survival_stage_nick((LfSurvivalNeed)n, stage));
			lf_hook_event_set_string(event, "previous", lf_survival_stage_nick((LfSurvivalNeed)n, previous));
			lf_hook_event_set_int(event, "level", stage);
			lf_hook_event_set_double(event, "value", lf_survival_get_value(self, (LfSurvivalNeed)n));
			lf_hook_event_set_boolean(event, "worse", abs(stage) > abs(previous));
			lf_hook_bus_emit(self->hooks, event);
		}
		message(self, words_of((LfSurvivalNeed)n, stage, previous));
	}
	recompute_penalties(self);
}

/* =========================================================================
 * Switches
 * ========================================================================= */

gboolean
lf_survival_is_enabled(LfSurvival *self)
{
	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);

	if (self->session != NULL)
		return option_bool(self, "survival-enabled", FALSE);
	return self->enabled;
}

void
lf_survival_set_enabled(
	LfSurvival *self,
	gboolean    enabled
){
	g_return_if_fail(LF_IS_SURVIVAL(self));

	if (config_of(self) != NULL)
		g_object_set(config_of(self), "survival-enabled", enabled, NULL);
	else
		self->enabled = enabled;
	recompute_penalties(self);
	changed(self);
}

void
lf_survival_set_player(
	LfSurvival *self,
	LfEntity   *player
){
	g_return_if_fail(LF_IS_SURVIVAL(self));
	g_return_if_fail(player == NULL || LF_IS_ENTITY(player));

	g_set_object(&self->player, player);
}

/* =========================================================================
 * The felt temperature
 * ========================================================================= */

/* the table index of a CLIMATE.PAK value (woodlands for anything else) */
static guint
climate_index(gint climate)
{
	if (climate < LF_SV_CLIMATE_FIRST || climate >= LF_SV_CLIMATE_FIRST + LF_SV_CLIMATES)
		return 231 - LF_SV_CLIMATE_FIRST;
	return (guint)(climate - LF_SV_CLIMATE_FIRST);
}

gdouble
lf_survival_get_natural_temperature(
	LfSurvival          *self,
	const LfSurvivalEnv *env
){
	const LfSvData *d;
	guint c;
	guint month;
	guint hour;
	guint weather;
	gdouble street;
	gdouble value;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0.0);
	g_return_val_if_fail(env != NULL, 0.0);

	d = &self->data;
	c = climate_index(env->climate);
	month = env->month % LF_SV_MONTHS;
	hour = (guint)CLAMP(env->hour, 0.0, 23.999) % LF_SV_HOURS;
	weather = MIN((guint)env->weather, LF_SV_WEATHERS - 1);

	/* the street: climate, month, the hour by the climate's swing, the sky */
	street = d->climate_base[c] + d->month[month] + d->hour[hour] * d->hour_scale[c] + d->weather[weather];
	switch (env->space) {
	case LF_SPACE_INTERIOR:
		/* under a roof: softened toward comfort, a little warmer */
		value = street * d->interior_scale + d->interior_offset;
		break;
	case LF_SPACE_DUNGEON:
		/* underground: no hour or sky, the season barely, its own chill */
		value = (d->climate_base[c] + d->month[month]) * d->dungeon_scale + d->dungeon_offset;
		break;
	case LF_SPACE_EXTERIOR:
	case LF_SPACE_NONE:
	default:
		value = street;
		if (env->altitude > d->altitude_start)
			value -= (env->altitude - d->altitude_start) / d->altitude_per_degree;
		break;
	}
	return value;
}

gdouble
lf_survival_compute_temperature(
	LfSurvival          *self,
	const LfSurvivalEnv *env
){
	const LfSvData *d;
	gdouble natural;
	gdouble world;
	gdouble warmth;
	gint resist;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0.0);
	g_return_val_if_fail(env != NULL, 0.0);

	d = &self->data;
	natural = lf_survival_get_natural_temperature(self, env);

	/* resistances take the world's reading toward comfort (never the
	 * body's own warmth) */
	world = natural;
	resist = CLAMP(world < 0.0 ? env->frost_resist : env->fire_resist, 0, 100);
	world *= 1.0 - (gdouble)resist / 100.0;

	/* the clothes: half above breathe-above, the wet eats them */
	warmth = MAX(env->warmth, 0.0);
	if (natural > d->breathe_above)
		warmth *= 0.5;
	warmth = MAX(0.0, warmth - self->wetness / d->wet_per_warmth);

	return world + warmth + MAX(env->fire, 0.0) + self->meal_warmth - self->wetness / d->wet_per_degree;
}

gdouble
lf_survival_get_worn_warmth(
	LfSurvival *self,
	LfEntity   *player
){
	LfEquipTable *equipment;
	gdouble warmth;
	guint slot;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0.0);
	g_return_val_if_fail(LF_IS_ENTITY(player), 0.0);

	equipment = lf_entity_get_equipment(player);
	if (equipment == NULL)
		return 0.0;
	warmth = 0.0;
	for (slot = 0; slot < LF_EQUIP_SLOT_COUNT; slot++)
		if (self->data.warmth[slot] > 0.0 && lf_equip_table_get_item(equipment, (LfEquipSlot)slot) != NULL)
			warmth += self->data.warmth[slot];
	return warmth;
}

/* =========================================================================
 * The pack
 * ========================================================================= */

static const LfSvItem *
provision(
	LfSurvival  *self,
	const gchar *id
){
	return id != NULL ? (const LfSvItem *)g_hash_table_lookup(self->data.by_provision, id) : NULL;
}

gint
lf_survival_get_count(
	LfSurvival  *self,
	const gchar *id
){
	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0);

	return id != NULL ? GPOINTER_TO_INT(g_hash_table_lookup(self->pack, id)) : 0;
}

/* how many draughts the pack's skins hold */
static gint
water_capacity(LfSurvival *self)
{
	gint capacity;
	guint i;

	capacity = 0;
	for (i = 0; i < self->data.provisions->len; i++) {
		const LfSvItem *item = (const LfSvItem *)g_ptr_array_index(self->data.provisions, i);

		if (item->kind == LF_SV_KIND_SKIN)
			capacity += item->capacity * lf_survival_get_count(self, item->id);
	}
	return capacity;
}

/* the water provision's id (the first of kind water) */
static const LfSvItem *
water_item(LfSurvival *self)
{
	guint i;

	for (i = 0; i < self->data.provisions->len; i++) {
		const LfSvItem *item = (const LfSvItem *)g_ptr_array_index(self->data.provisions, i);

		if (item->kind == LF_SV_KIND_WATER)
			return item;
	}
	return NULL;
}

/* sets a count without checks (0 removes) */
static void
set_count(
	LfSurvival  *self,
	const gchar *id,
	gint         count
){
	if (count <= 0)
		g_hash_table_remove(self->pack, id);
	else
		g_hash_table_replace(self->pack, g_strdup(id), GINT_TO_POINTER(count));
}

/* water never exceeds what the skins hold */
static void
clamp_water(LfSurvival *self)
{
	const LfSvItem *water;
	gint capacity;

	water = water_item(self);
	if (water == NULL)
		return;
	capacity = water_capacity(self);
	if (lf_survival_get_count(self, water->id) > capacity)
		set_count(self, water->id, capacity);
}

gint
lf_survival_add(
	LfSurvival   *self,
	const gchar  *id,
	gint          count,
	GError      **error
){
	const LfSvItem *item;
	gint have;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), -1);

	item = provision(self, id);
	if (item == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "survival: no provision \"%s\"", id != NULL ? id : "");
		return -1;
	}
	have = lf_survival_get_count(self, item->id);
	if (have + count < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "survival: you have only %d %s", have, item->name);
		return -1;
	}
	set_count(self, item->id, MIN(have + count, 9999));
	clamp_water(self);
	changed(self);
	return lf_survival_get_count(self, item->id);
}

gchar **
lf_survival_get_provisions(LfSurvival *self)
{
	GStrvBuilder *builder;
	guint i;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), NULL);

	builder = g_strv_builder_new();
	for (i = 0; i < self->data.provisions->len; i++)
		g_strv_builder_add(builder, ((const LfSvItem *)g_ptr_array_index(self->data.provisions, i))->id);
	/* g_strv_builder_end() + unref, not g_strv_builder_unref_to_strv()
	 * (GLib 2.82): the AppImage builds against GLib 2.80 (tooling lane) */
	{
		gchar **strv = g_strv_builder_end(builder);

		g_strv_builder_unref(builder);
		return strv;
	}
}

const gchar *
lf_survival_get_provision_name(
	LfSurvival  *self,
	const gchar *id
){
	const LfSvItem *item;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), NULL);

	item = lf_sv_data_find_item(&self->data, id);
	return item != NULL ? item->name : NULL;
}

gdouble
lf_survival_get_pack_weight(LfSurvival *self)
{
	gdouble weight;
	guint i;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0.0);

	weight = 0.0;
	for (i = 0; i < self->data.provisions->len; i++) {
		const LfSvItem *item = (const LfSvItem *)g_ptr_array_index(self->data.provisions, i);

		weight += item->weight * (gdouble)lf_survival_get_count(self, item->id);
	}
	return weight;
}

void
lf_survival_give_starting_pack(LfSurvival *self)
{
	guint i;

	g_return_if_fail(LF_IS_SURVIVAL(self));

	/* skins first, so the water fits */
	for (i = 0; i < self->data.starting->len; i++) {
		const LfSvRow *row = (const LfSvRow *)g_ptr_array_index(self->data.starting, i);

		if (provision(self, row->item)->kind != LF_SV_KIND_WATER)
			set_count(self, row->item, lf_survival_get_count(self, row->item) + row->price);
	}
	for (i = 0; i < self->data.starting->len; i++) {
		const LfSvRow *row = (const LfSvRow *)g_ptr_array_index(self->data.starting, i);

		if (provision(self, row->item)->kind == LF_SV_KIND_WATER)
			set_count(self, row->item, lf_survival_get_count(self, row->item) + row->price);
	}
	clamp_water(self);
	changed(self);
}

/* the best food the pack has for @hunger: the largest portion that the
 * hunger takes whole, else the smallest */
static const LfSvItem *
pick_food(LfSurvival *self)
{
	const LfSvItem *best;
	const LfSvItem *smallest;
	guint i;

	best = NULL;
	smallest = NULL;
	for (i = 0; i < self->data.provisions->len; i++) {
		const LfSvItem *item = (const LfSvItem *)g_ptr_array_index(self->data.provisions, i);

		if (item->kind != LF_SV_KIND_FOOD || lf_survival_get_count(self, item->id) <= 0)
			continue;
		if (item->hunger <= self->hunger && (best == NULL || item->hunger > best->hunger))
			best = item;
		if (smallest == NULL || item->hunger < smallest->hunger)
			smallest = item;
	}
	return best != NULL ? best : smallest;
}

/* =========================================================================
 * Eating and drinking
 * ========================================================================= */

void
lf_survival_eat_food(
	LfSurvival *self,
	gdouble     hunger,
	gdouble     thirst,
	gdouble     warmth
){
	g_return_if_fail(LF_IS_SURVIVAL(self));

	self->hunger = MAX(0.0, self->hunger - MAX(hunger, 0.0));
	self->thirst = CLAMP(self->thirst - thirst, 0.0, self->data.thirst_max);
	if (warmth > 0.0) {
		self->meal_warmth = MAX(self->meal_warmth, warmth);
		self->meal_minutes = MEAL_WARMTH_MINUTES;
	}
	tell(self);
	changed(self);
}

/* eats @item from the pack; the checks are the caller's */
static void
consume(
	LfSurvival     *self,
	const LfSvItem *item
){
	set_count(self, item->id, lf_survival_get_count(self, item->id) - 1);
	lf_survival_eat_food(self, item->hunger, item->thirst, item->warmth);
}

gboolean
lf_survival_eat(
	LfSurvival   *self,
	const gchar  *id,
	GError      **error
){
	const LfSvItem *item;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);

	if (!lf_survival_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "survival: survival is off");
		return FALSE;
	}
	item = provision(self, id);
	if (item == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "survival: no provision \"%s\"", id != NULL ? id : "");
		return FALSE;
	}
	if (item->kind != LF_SV_KIND_FOOD && item->kind != LF_SV_KIND_WATER) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "survival: %s is not food or drink", item->name);
		return FALSE;
	}
	if (lf_survival_get_count(self, item->id) <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "survival: you have no %s", item->name);
		return FALSE;
	}
	if (item->kind == LF_SV_KIND_FOOD && self->hunger < item->hunger / 2.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are not hungry.");
		return FALSE;
	}
	if (item->kind == LF_SV_KIND_WATER && self->thirst < 1.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are not thirsty.");
		return FALSE;
	}
	consume(self, item);
	return TRUE;
}

gboolean
lf_survival_get_bag_food(
	LfSurvival  *self,
	const gchar *material,
	gdouble     *hunger,
	gdouble     *thirst
){
	const LfSvItem *food;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);

	food = material != NULL ? (const LfSvItem *)g_hash_table_lookup(self->data.bag_foods, material) : NULL;
	if (food == NULL)
		return FALSE;
	if (hunger != NULL)
		*hunger = food->hunger;
	if (thirst != NULL)
		*thirst = food->thirst;
	return TRUE;
}

gboolean
lf_survival_eat_bag_food(
	LfSurvival  *self,
	const gchar *material
){
	gdouble hunger;
	gdouble thirst;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);

	if (!lf_survival_is_enabled(self) || !lf_survival_get_bag_food(self, material, &hunger, &thirst))
		return FALSE;
	lf_survival_eat_food(self, hunger, thirst, 0.0);
	return TRUE;
}

gint
lf_survival_fill_skins(LfSurvival *self)
{
	const LfSvItem *water;
	gint before;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0);

	water = water_item(self);
	if (water == NULL)
		return 0;
	before = lf_survival_get_count(self, water->id);
	set_count(self, water->id, water_capacity(self));
	if (lf_survival_get_count(self, water->id) != before)
		changed(self);
	return lf_survival_get_count(self, water->id) - before;
}

/* =========================================================================
 * The active space: flats, water, heat
 * ========================================================================= */

static gboolean
flat_listed(
	GArray *flats,
	guint   archive,
	guint   record
){
	guint i;

	for (i = 0; i < flats->len; i++) {
		const LfSvFlat *flat = &g_array_index(flats, LfSvFlat, i);

		if ((guint)flat->archive == archive && (guint)flat->record == record)
			return TRUE;
	}
	return FALSE;
}

static gdouble
distance3(
	const gfloat *a,
	const gfloat *b
){
	gdouble dx;
	gdouble dy;
	gdouble dz;

	dx = (gdouble)a[0] - (gdouble)b[0];
	dy = (gdouble)a[1] - (gdouble)b[1];
	dz = (gdouble)a[2] - (gdouble)b[2];
	return sqrt(dx * dx + dy * dy + dz * dz);
}

/* a flat of @flats within @radius of @position in @scene (offset by @origin) */
static gboolean
scene_flat_near(
	LfScene      *scene,
	const gfloat *origin,
	GArray       *flats,
	const gfloat *position,
	gdouble       radius
){
	guint i;

	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		gfloat at[3];
		guint archive;
		guint record;

		if (!lf_scene_get_flat(scene, i, &archive, &record, at) || !flat_listed(flats, archive, record))
			continue;
		at[0] += origin[0];
		at[1] += origin[1];
		at[2] += origin[2];
		if (distance3(at, position) <= radius)
			return TRUE;
	}
	return FALSE;
}

/* a flat of @flats within @radius of @position in the active space */
static gboolean
flat_near(
	LfSurvival   *self,
	GArray       *flats,
	const gfloat *position,
	gdouble       radius
){
	static const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
	LfWorld *world;
	LfScene *scene;
	LfOverworld *overworld;
	g_autoptr(GArray) pixels = NULL;
	guint i;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL || flats->len == 0)
		return FALSE;
	scene = lf_world_get_scene(world);
	if (lf_world_get_space(world) != LF_SPACE_EXTERIOR)
		return scene != NULL && scene_flat_near(scene, zero, flats, position, radius);
	overworld = lf_world_get_overworld(world);
	if (overworld == NULL)
		return FALSE;
	pixels = lf_overworld_list_pixels(overworld);
	for (i = 0; pixels != NULL && i < pixels->len; i++) {
		const LfMapPixel *pixel = &g_array_index(pixels, LfMapPixel, i);
		LfScene *pixel_scene;
		gfloat origin[3];

		pixel_scene = lf_overworld_get_pixel_scene(overworld, pixel->x, pixel->y);
		if (pixel_scene == NULL ||
		    !lf_overworld_get_pixel_scene_origin(overworld, pixel->x, pixel->y, origin))
			continue;
		if (scene_flat_near(pixel_scene, origin, flats, position, radius))
			return TRUE;
	}
	return FALSE;
}

/* gaps (G10): a placed model of @models within @radius of @position in @scene (offset by @origin) */
static gboolean
scene_model_near(
	LfScene      *scene,
	const gfloat *origin,
	GArray       *models,
	const gfloat *position,
	gdouble       radius
){
	guint i;
	guint k;

	for (i = 0; i < lf_scene_get_placement_count(scene); i++) {
		guint32 id;
		gfloat at[3];
		gfloat extent;

		if (!lf_scene_get_placement(scene, i, &id, at, &extent))
			continue;
		for (k = 0; k < models->len; k++) {
			if (g_array_index(models, guint32, k) != id)
				continue;
			at[0] += origin[0];
			at[1] += origin[1];
			at[2] += origin[2];
			/* from the hearth's face, not its middle: its half width more */
			if (distance3(at, position) <= radius + (gdouble)extent)
				return TRUE;
			break;
		}
	}
	return FALSE;
}

/* gaps (G10): a fireplace model in the active space (interiors; exterior pixels' too) */
static gboolean
model_near(
	LfSurvival   *self,
	GArray       *models,
	const gfloat *position,
	gdouble       radius
){
	static const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
	g_autoptr(GArray) pixels = NULL;
	LfOverworld *overworld;
	LfWorld *world;
	LfScene *scene;
	guint i;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL || models == NULL || models->len == 0)
		return FALSE;
	scene = lf_world_get_scene(world);
	if (lf_world_get_space(world) != LF_SPACE_EXTERIOR)
		return scene != NULL && scene_model_near(scene, zero, models, position, radius);
	overworld = lf_world_get_overworld(world);
	if (overworld == NULL)
		return FALSE;
	pixels = lf_overworld_list_pixels(overworld);
	for (i = 0; pixels != NULL && i < pixels->len; i++) {
		const LfMapPixel *pixel = &g_array_index(pixels, LfMapPixel, i);
		LfScene *pixel_scene;
		gfloat origin[3];

		pixel_scene = lf_overworld_get_pixel_scene(overworld, pixel->x, pixel->y);
		if (pixel_scene == NULL || !lf_overworld_get_pixel_scene_origin(overworld, pixel->x, pixel->y, origin))
			continue;
		if (scene_model_near(pixel_scene, origin, models, position, radius))
			return TRUE;
	}
	return FALSE;
}

gdouble
lf_survival_get_heat_at(
	LfSurvival   *self,
	const gfloat *position
){
	g_autofree gchar *key = NULL;
	guint64 now;
	guint i;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0.0);
	g_return_val_if_fail(position != NULL, 0.0);

	/* the campfires that burn in this space */
	key = space_key(self);
	now = now_seconds(self);
	for (i = 0; i < self->fires->len; i++) {
		const Fire *fire = (const Fire *)g_ptr_array_index(self->fires, i);

		if (fire->until > now && g_strcmp0(fire->space, key) == 0 &&
		    distance3(fire->position, position) <= self->data.fire_radius)
			return self->data.fire_warmth;
	}
	/* the world's own fires: braziers, fire bowls, campfire flats */
	if (flat_near(self, self->data.fire_flats, position, self->data.fire_radius))
		return self->data.fire_warmth;
	/* gaps (G10): and the fireplaces that are models */
	if (model_near(self, self->data.fire_models, position, self->data.fire_radius))
		return self->data.fire_warmth;
	return 0.0;
}

gboolean
lf_survival_find_water(LfSurvival *self)
{
	LfPlayerMotor *motor;
	gfloat feet[3];

	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);

	if (self->session == NULL)
		return FALSE;
	motor = lf_session_get_player_motor(self->session);
	if (motor != NULL && lf_player_motor_get_water_depth(motor) != LF_WATER_DEPTH_NONE)
		return TRUE;
	lf_session_get_player_position(self->session, feet);
	return flat_near(self, self->data.water_flats, feet, self->data.water_radius);
}

gboolean
lf_survival_drink(
	LfSurvival  *self,
	GError     **error
){
	const LfSvItem *water;
	gint filled;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);

	if (!lf_survival_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "survival: survival is off");
		return FALSE;
	}
	if (lf_survival_find_water(self)) {
		/* drink your fill, then fill the skins */
		filled = lf_survival_fill_skins(self);
		if (self->thirst < 1.0 && filled == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are not thirsty.");
			return FALSE;
		}
		self->thirst = 0.0;
		tell(self);
		changed(self);
		message(self, filled > 0 ? "You drink your fill and fill your waterskins." : "You drink your fill.");
		return TRUE;
	}
	water = water_item(self);
	if (water == NULL || lf_survival_get_count(self, water->id) <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "You have no water.");
		return FALSE;
	}
	return lf_survival_eat(self, water->id, error);
}

gboolean
lf_survival_use(
	LfSurvival  *self,
	GError     **error
){
	const LfSvItem *food;
	const LfSvItem *water;
	gboolean thirst_first;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);

	if (!lf_survival_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "survival: survival is off");
		return FALSE;
	}
	if (lf_survival_find_water(self))
		return lf_survival_drink(self, error);
	water = water_item(self);
	food = pick_food(self);
	/* the worse need first; thirst on a tie */
	thirst_first = lf_survival_get_stage(self, LF_SURVIVAL_NEED_THIRST) >=
	               lf_survival_get_stage(self, LF_SURVIVAL_NEED_HUNGER);
	if (thirst_first && self->thirst >= 1.0 && water != NULL && lf_survival_get_count(self, water->id) > 0)
		return lf_survival_eat(self, water->id, error);
	if (food != NULL && self->hunger >= food->hunger / 2.0)
		return lf_survival_eat(self, food->id, error);
	if (self->thirst >= 1.0 && water != NULL && lf_survival_get_count(self, water->id) > 0)
		return lf_survival_eat(self, water->id, error);
	if (food == NULL && (water == NULL || lf_survival_get_count(self, water->id) <= 0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "You have nothing to eat or drink.");
		return FALSE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are neither hungry nor thirsty.");
	return FALSE;
}

/* =========================================================================
 * The needs, minute by minute
 * ========================================================================= */

gdouble
lf_survival_get_rest_pay(
	LfSurvival         *self,
	LfSurvivalRestKind  kind
){
	const LfSvData *d;
	const LfSvItem *draught;
	gdouble pay;
	guint i;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0.0);

	d = &self->data;
	switch (kind) {
	case LF_SURVIVAL_REST_BED:
		pay = d->rest_bed;
		break;
	case LF_SURVIVAL_REST_CAMP:
		pay = d->rest_bed * (gdouble)(self->camp_gear != NULL ? self->camp_gear->sleep : 85) / 100.0;
		break;
	case LF_SURVIVAL_REST_FIRE:
		pay = d->rest_fire;
		break;
	case LF_SURVIVAL_REST_ROUGH:
		pay = d->rest_rough;
		break;
	case LF_SURVIVAL_REST_NONE:
	default:
		return 0.0;
	}
	/* a sleeping draught makes any rest at least its share of a bed */
	if (self->draught) {
		draught = NULL;
		for (i = 0; i < d->provisions->len; i++) {
			const LfSvItem *item = (const LfSvItem *)g_ptr_array_index(d->provisions, i);

			if (item->kind == LF_SV_KIND_REST)
				draught = item;
		}
		if (draught != NULL)
			pay = MAX(pay, d->rest_bed * (gdouble)draught->sleep / 100.0);
	}
	return pay;
}

/* auto-consume: the pack answers hunger at hungry and thirst at thirsty */
static void
auto_consume(LfSurvival *self)
{
	const LfSvData *d;
	const LfSvItem *food;
	const LfSvItem *water;

	d = &self->data;
	if (self->hunger >= d->hunger_stages[1]) {
		food = pick_food(self);
		if (food != NULL) {
			consume(self, food);
			message(self, "You eat from your pack.");
		}
	}
	if (self->thirst >= d->thirst_stages[0]) {
		water = water_item(self);
		if (water != NULL && lf_survival_get_count(self, water->id) > 0) {
			consume(self, water);
			message(self, "You drink from your waterskin.");
		}
	}
}

/* one game minute */
static void
step_minute(
	LfSurvival          *self,
	const LfSurvivalEnv *env,
	LfSurvivalRestKind   rest,
	gdouble              rate,
	gboolean             damage,
	gboolean             eat
){
	const LfSvData *d;
	LfEntity *player;
	gdouble share;
	gdouble heat;
	gdouble felt;
	gboolean wetting;
	gboolean extreme;

	d = &self->data;
	share = rest != LF_SURVIVAL_REST_NONE ? d->asleep_rate : 1.0;
	felt = lf_survival_compute_temperature(self, env);
	self->felt = felt;

	/* --- hunger and thirst (thirst faster in heat) --- */
	self->hunger = MIN(self->hunger + rate * share, HUNGER_MAX);
	heat = MAX(0.0, felt - d->bands[0]) / 10.0;
	self->thirst = CLAMP(self->thirst + rate * share * d->thirst_per_hour / MINUTES_PER_HOUR *
	                     (1.0 + heat * d->thirst_heat_per_ten), 0.0, d->thirst_max);

	/* --- sleep: debt after the free hours awake, paid back asleep --- */
	if (rest != LF_SURVIVAL_REST_NONE) {
		gdouble floor;

		floor = rest == LF_SURVIVAL_REST_ROUGH && !self->draught ? d->rough_floor : 0.0;
		if (self->sleep > floor)
			self->sleep = MAX(floor, self->sleep - lf_survival_get_rest_pay(self, rest) / MINUTES_PER_HOUR);
		self->awake = 0.0;
	} else {
		self->awake += 1.0;
		if (self->awake > d->awake_free_hours * MINUTES_PER_HOUR)
			self->sleep = MIN(d->sleep_debt_max, self->sleep + rate * d->sleep_debt_per_hour / MINUTES_PER_HOUR);
	}

	/* --- wetness: water and weather wet, everything else dries --- */
	wetting = FALSE;
	switch (env->water) {
	case LF_WATER_DEPTH_SUBMERGED:
		self->wetness = d->wet_max;
		wetting = TRUE;
		break;
	case LF_WATER_DEPTH_SWIMMING:
		self->wetness = MAX(self->wetness, d->wet_swim_floor) + d->wet_wading;
		wetting = TRUE;
		break;
	case LF_WATER_DEPTH_SHALLOW:
		self->wetness += d->wet_wading;
		wetting = TRUE;
		break;
	case LF_WATER_DEPTH_NONE:
	default:
		break;
	}
	if (env->space == LF_SPACE_EXTERIOR && !env->sheltered) {
		if (env->weather == LF_WEATHER_TYPE_RAIN) {
			self->wetness += d->wet_rain;
			wetting = TRUE;
		} else if (env->weather == LF_WEATHER_TYPE_THUNDER) {
			self->wetness += d->wet_thunder;
			wetting = TRUE;
		} else if (env->weather == LF_WEATHER_TYPE_SNOW) {
			self->wetness += d->wet_snow;
			wetting = TRUE;
		}
	}
	if (!wetting) {
		gdouble dry;

		dry = d->dry_base;
		if (env->space != LF_SPACE_EXTERIOR || env->sheltered)
			dry += d->dry_interior;
		if (env->fire > 0.0)
			dry += d->dry_fire;
		if (felt > d->bands[0])
			dry += d->dry_warm;
		self->wetness = MAX(0.0, self->wetness - dry);
	}
	self->wetness = CLAMP(self->wetness, 0.0, d->wet_max);

	/* --- a hot meal's warmth fades --- */
	if (self->meal_minutes > 0.0) {
		self->meal_minutes -= 1.0;
		if (self->meal_minutes <= 0.0) {
			self->meal_minutes = 0.0;
			self->meal_warmth = 0.0;
		}
	}

	/* --- the pack answers --- */
	if (eat)
		auto_consume(self);

	/* --- exposure costs fatigue; the extremes hurt --- */
	player = player_of(self);
	if (player == NULL || lf_entity_is_dead(player))
		return;
	if (fabs(felt) > d->bands[1] && d->exposure_fatigue > 0.0) {
		gint drain;

		drain = (gint)(d->exposure_fatigue * (fabs(felt) - d->bands[0]) / 10.0 * 64.0);
		lf_entity_set_fatigue(player, MAX(0, lf_entity_get_fatigue(player) - drain));
	}
	extreme = self->hunger >= d->hunger_stages[2] || self->thirst >= d->thirst_stages[2] ||
	          fabs(felt) > d->bands[2];
	if (!extreme || !damage) {
		self->hurt_clock = 0.0;
		return;
	}
	self->hurt_clock += 1.0;
	if (self->hurt_clock >= d->hurt_minutes) {
		gint hurt;

		self->hurt_clock = 0.0;
		hurt = (self->hunger >= d->hunger_stages[2] ? 1 : 0) + (self->thirst >= d->thirst_stages[2] ? 1 : 0) +
		       (fabs(felt) > d->bands[2] ? 2 : 0);
		lf_entity_damage(player, hurt, LF_DAMAGE_SOURCE_EXPOSURE, NULL);
	}
}

/* the minutes, with the hurts unless @travel (a journey never kills) */
static void
advance(
	LfSurvival          *self,
	const LfSurvivalEnv *env,
	guint                minutes,
	LfSurvivalRestKind   rest,
	gboolean             travel
){
	gdouble rate;
	gboolean damage;
	gboolean eat;
	guint i;

	if (self->session == NULL)
		self->now += (guint64)minutes * 60;
	if (!lf_survival_is_enabled(self) || minutes == 0)
		return;
	rate = option_double(self, "survival-rate", 1.0);
	damage = !travel && option_bool(self, "survival-damage", TRUE);
	eat = option_bool(self, "survival-auto-consume", TRUE);
	for (i = 0; i < minutes; i++) {
		step_minute(self, env, rest, rate, damage, eat);
		/* stage changes are told as they happen */
		tell(self);
	}
	changed(self);
}

void
lf_survival_advance(
	LfSurvival          *self,
	const LfSurvivalEnv *env,
	guint                minutes,
	LfSurvivalRestKind   rest
){
	g_return_if_fail(LF_IS_SURVIVAL(self));
	g_return_if_fail(env != NULL);

	advance(self, env, minutes, rest, FALSE);
}

gdouble
lf_survival_get_value(
	LfSurvival     *self,
	LfSurvivalNeed  need
){
	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0.0);

	switch (need) {
	case LF_SURVIVAL_NEED_HUNGER:
		return self->hunger;
	case LF_SURVIVAL_NEED_THIRST:
		return self->thirst;
	case LF_SURVIVAL_NEED_SLEEP:
		return self->sleep;
	case LF_SURVIVAL_NEED_WETNESS:
		return self->wetness;
	case LF_SURVIVAL_NEED_TEMPERATURE:
	default:
		return self->felt;
	}
}

void
lf_survival_set_value(
	LfSurvival     *self,
	LfSurvivalNeed  need,
	gdouble         value
){
	const LfSvData *d;

	g_return_if_fail(LF_IS_SURVIVAL(self));

	d = &self->data;
	if (!isfinite(value))
		return;
	switch (need) {
	case LF_SURVIVAL_NEED_HUNGER:
		self->hunger = CLAMP(value, 0.0, HUNGER_MAX);
		break;
	case LF_SURVIVAL_NEED_THIRST:
		self->thirst = CLAMP(value, 0.0, d->thirst_max);
		break;
	case LF_SURVIVAL_NEED_SLEEP:
		self->sleep = CLAMP(value, 0.0, d->sleep_debt_max);
		break;
	case LF_SURVIVAL_NEED_WETNESS:
		self->wetness = CLAMP(value, 0.0, d->wet_max);
		break;
	case LF_SURVIVAL_NEED_TEMPERATURE:
	default:
		self->felt = CLAMP(value, -200.0, 200.0);
		break;
	}
	tell(self);
	changed(self);
}

gint
lf_survival_get_stage(
	LfSurvival     *self,
	LfSurvivalNeed  need
){
	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0);
	g_return_val_if_fail((guint)need < LF_SURVIVAL_NEED_COUNT, 0);

	return stage_of(self, need);
}

gdouble
lf_survival_get_awake_hours(LfSurvival *self)
{
	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0.0);
	return self->awake / MINUTES_PER_HOUR;
}

gint
lf_survival_get_attribute_penalty(
	LfSurvival  *self,
	LfAttribute  attribute
){
	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0);
	g_return_val_if_fail((guint)attribute < LF_ATTRIBUTE_COUNT, 0);

	if (!lf_survival_is_enabled(self))
		return 0;
	return self->penalty[attribute];
}

gchar *
lf_survival_get_status(LfSurvival *self)
{
	GString *out;
	guint n;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), NULL);

	out = g_string_new(NULL);
	for (n = 0; n < LF_SURVIVAL_NEED_COUNT; n++) {
		g_string_append_printf(out, "%s%s %s %.0f", n > 0 ? ", " : "",
		                       lf_enum_to_nick(LF_TYPE_SURVIVAL_NEED, (gint)n),
		                       lf_survival_stage_nick((LfSurvivalNeed)n, stage_of(self, (LfSurvivalNeed)n)),
		                       lf_survival_get_value(self, (LfSurvivalNeed)n));
	}
	return g_string_free(out, FALSE);
}

/* =========================================================================
 * Fires
 * ========================================================================= */

guint
lf_survival_add_fire(
	LfSurvival   *self,
	const gfloat *position,
	gdouble       hours
){
	Fire *fire;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0);
	g_return_val_if_fail(position != NULL, 0);

	if (self->fires->len >= LF_SURVIVAL_MAX_FIRES)
		g_ptr_array_remove_index(self->fires, 0);
	fire = g_new0(Fire, 1);
	fire->space = space_key(self);
	memcpy(fire->position, position, sizeof(fire->position));
	fire->until = now_seconds(self) + (guint64)(MAX(hours, 0.0) * SECONDS_PER_HOUR);
	g_ptr_array_add(self->fires, fire);
	changed(self);
	return self->fires->len - 1;
}

/* the fires of the active space that burn, in order */
static GPtrArray *
burning(LfSurvival *self)
{
	g_autofree gchar *key = NULL;
	GPtrArray *out;
	guint64 now;
	guint i;

	key = space_key(self);
	now = now_seconds(self);
	out = g_ptr_array_new();
	for (i = 0; i < self->fires->len; i++) {
		Fire *fire = (Fire *)g_ptr_array_index(self->fires, i);

		if (fire->until > now && g_strcmp0(fire->space, key) == 0)
			g_ptr_array_add(out, fire);
	}
	return out;
}

guint
lf_survival_get_fire_count(LfSurvival *self)
{
	g_autoptr(GPtrArray) fires = NULL;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0);

	fires = burning(self);
	return fires->len;
}

gboolean
lf_survival_get_fire(
	LfSurvival *self,
	guint       index,
	gfloat     *position,
	gdouble    *hours_left
){
	g_autoptr(GPtrArray) fires = NULL;
	const Fire *fire;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);

	fires = burning(self);
	if (index >= fires->len)
		return FALSE;
	fire = (const Fire *)g_ptr_array_index(fires, index);
	if (position != NULL)
		memcpy(position, fire->position, sizeof(fire->position));
	if (hours_left != NULL)
		*hours_left = (gdouble)(fire->until - now_seconds(self)) / (gdouble)SECONDS_PER_HOUR;
	return TRUE;
}

void
lf_survival_clear_fires(LfSurvival *self)
{
	g_return_if_fail(LF_IS_SURVIVAL(self));

	g_ptr_array_set_size(self->fires, 0);
	changed(self);
}

gboolean
lf_survival_place_campfire(
	LfSurvival  *self,
	GError     **error
){
	LfWorld *world;
	LfPlayerMotor *motor;
	const LfSvItem *fuel;
	const LfSvItem *tinder;
	gfloat feet[3];
	gfloat eye[3];
	gfloat direction[3];
	gfloat at[3];
	gdouble length;
	guint i;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);

	if (!lf_survival_is_enabled(self) || self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "survival: survival is off");
		return FALSE;
	}
	world = lf_session_get_world(self->session);
	if (world == NULL || lf_world_get_space(world) == LF_SPACE_INTERIOR ||
	    lf_world_get_space(world) == LF_SPACE_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You cannot light a fire here.");
		return FALSE;
	}
	motor = lf_session_get_player_motor(self->session);
	if (motor != NULL && lf_player_motor_get_water_depth(motor) != LF_WATER_DEPTH_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You cannot light a fire in water.");
		return FALSE;
	}
	fuel = NULL;
	tinder = NULL;
	for (i = 0; i < self->data.provisions->len; i++) {
		const LfSvItem *item = (const LfSvItem *)g_ptr_array_index(self->data.provisions, i);

		if (item->kind == LF_SV_KIND_FUEL && fuel == NULL && lf_survival_get_count(self, item->id) > 0)
			fuel = item;
		if (item->kind == LF_SV_KIND_TINDER && tinder == NULL && lf_survival_get_count(self, item->id) > 0)
			tinder = item;
	}
	if (fuel == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "You have no firewood.");
		return FALSE;
	}
	if (tinder == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "You have nothing to light a fire with.");
		return FALSE;
	}

	/* a pace ahead of the feet, along the level of the look */
	lf_session_get_player_position(self->session, feet);
	memcpy(at, feet, sizeof(at));
	if (lf_session_get_player_ray(self->session, eye, direction)) {
		length = sqrt((gdouble)direction[0] * direction[0] + (gdouble)direction[2] * direction[2]);
		if (length > 1e-4) {
			at[0] += (gfloat)(direction[0] / length * 1.5);
			at[2] += (gfloat)(direction[2] / length * 1.5);
		}
	}
	set_count(self, fuel->id, lf_survival_get_count(self, fuel->id) - 1);
	lf_survival_add_fire(self, at, self->data.fire_hours);
	message(self, "You light a campfire.");
	return TRUE;
}

/* =========================================================================
 * Rest and camping
 * ========================================================================= */

/* the camp gear the pack holds: the one that pays most */
static const LfSvItem *
best_camp_gear(LfSurvival *self)
{
	const LfSvItem *best;
	guint i;

	best = NULL;
	for (i = 0; i < self->data.provisions->len; i++) {
		const LfSvItem *item = (const LfSvItem *)g_ptr_array_index(self->data.provisions, i);

		if (item->kind == LF_SV_KIND_CAMP && lf_survival_get_count(self, item->id) > 0 &&
		    (best == NULL || item->sleep > best->sleep || (item->sleep == best->sleep && item->ward > best->ward)))
			best = item;
	}
	return best;
}

gboolean
lf_survival_camp(
	LfSurvival  *self,
	gint         hours,
	GError     **error
){
	LfWorld *world;
	LfPlayerMotor *motor;
	LfRest *rest;
	const LfSvItem *gear;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);

	if (!lf_survival_is_enabled(self) || self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "survival: survival is off");
		return FALSE;
	}
	world = lf_session_get_world(self->session);
	motor = lf_session_get_player_motor(self->session);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR ||
	    lf_crime_is_player_in_town(self->session, TRUE, TRUE) ||
	    (motor != NULL && lf_player_motor_get_water_depth(motor) != LF_WATER_DEPTH_NONE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You can only make camp in the wilderness.");
		return FALSE;
	}
	gear = best_camp_gear(self);
	if (gear == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "You have no bedroll or tent.");
		return FALSE;
	}
	rest = lf_session_get_rest(self->session);
	if (rest == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "survival: the session cannot rest");
		return FALSE;
	}
	self->camp_pending = TRUE;
	self->camp_gear = gear;
	if (!lf_rest_start(rest, self->session, LF_REST_MODE_FOR_HOURS, hours, error)) {
		self->camp_pending = FALSE;
		self->camp_gear = NULL;
		return FALSE;
	}
	return TRUE;
}

LfSurvivalRestKind
lf_survival_get_rest_kind(LfSurvival *self)
{
	g_return_val_if_fail(LF_IS_SURVIVAL(self), LF_SURVIVAL_REST_NONE);
	return self->rest_kind;
}

/* the player's feet (the origin without a session) */
static void
feet_of(
	LfSurvival *self,
	gfloat     *feet
){
	feet[0] = feet[1] = feet[2] = 0.0f;
	if (self->session != NULL)
		lf_session_get_player_position(self->session, feet);
}

/*
 * decide_rest:
 * How the starting rest sleeps: a camp the camp key pitched, a bed
 * under a roof (#LfRest allows a building's rest only where it is
 * legal), by a fire, or rough.  A rough or fireside rest takes a
 * sleeping draught from the pack (survival.auto-consume).
 */
static void
decide_rest(
	LfSurvival *self,
	LfRestMode  mode
){
	LfWorld *world;
	gfloat feet[3];
	guint i;

	self->draught = FALSE;
	if (mode == LF_REST_MODE_LOITER) {
		self->rest_kind = LF_SURVIVAL_REST_NONE;
		return;
	}
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	feet_of(self, feet);
	if (self->camp_pending && self->camp_gear != NULL)
		self->rest_kind = LF_SURVIVAL_REST_CAMP;
	else if (world != NULL && lf_world_get_space(world) == LF_SPACE_INTERIOR)
		self->rest_kind = LF_SURVIVAL_REST_BED;
	else if (lf_survival_get_heat_at(self, feet) > 0.0)
		self->rest_kind = LF_SURVIVAL_REST_FIRE;
	else
		self->rest_kind = LF_SURVIVAL_REST_ROUGH;
	self->camp_pending = FALSE;
	if (self->rest_kind == LF_SURVIVAL_REST_CAMP)
		message(self, self->camp_gear->shelter ? "You pitch your tent." : "You lay out your bedroll.");
	if ((self->rest_kind == LF_SURVIVAL_REST_ROUGH || self->rest_kind == LF_SURVIVAL_REST_FIRE) &&
	    lf_survival_is_enabled(self) && option_bool(self, "survival-auto-consume", TRUE)) {
		for (i = 0; i < self->data.provisions->len; i++) {
			const LfSvItem *item = (const LfSvItem *)g_ptr_array_index(self->data.provisions, i);

			if (item->kind == LF_SV_KIND_REST && lf_survival_get_count(self, item->id) > 0) {
				set_count(self, item->id, lf_survival_get_count(self, item->id) - 1);
				self->draught = TRUE;
				message(self, "You drink a sleeping draught.");
				break;
			}
		}
	}
	changed(self);
}

static void
end_rest(LfSurvival *self)
{
	self->rest_kind = LF_SURVIVAL_REST_NONE;
	self->camp_pending = FALSE;
	self->camp_gear = NULL;
	self->draught = FALSE;
}

guint
lf_survival_get_rest_ward(LfSurvival *self)
{
	gfloat feet[3];
	gint ward;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), 0);

	if (self->rest_kind != LF_SURVIVAL_REST_CAMP || self->camp_gear == NULL ||
	    !lf_survival_is_enabled(self))
		return 0;
	ward = self->camp_gear->ward;
	feet_of(self, feet);
	if (lf_survival_get_heat_at(self, feet) > 0.0)
		ward += CAMP_FIRE_WARD;
	return (guint)MIN(ward, WARD_MAX);
}

gboolean
lf_survival_check_rest(
	LfSession   *session,
	LfRestMode   mode,
	GError     **error
){
	LfSurvival *self;
	LfPlayer *player;
	LfEffectManager *effects;
	gboolean poisoned;
	gboolean diseased;
	guint64 hour;

	g_return_val_if_fail(LF_IS_SESSION(session), TRUE);

	(void)mode;
	self = lf_survival_get_for_session(session);
	if (self == NULL || !option_bool(self, "survival-rest-warning", FALSE))
		return TRUE;
	player = lf_session_get_player(session);
	effects = player != NULL ? lf_entity_get_effects(LF_ENTITY(player)) : NULL;
	if (effects == NULL)
		return TRUE;
	poisoned = lf_effect_manager_count_bundles(effects, LF_BUNDLE_TYPE_POISON) > 0;
	diseased = lf_effect_manager_count_bundles(effects, LF_BUNDLE_TYPE_DISEASE) > 0;
	if (!poisoned && !diseased) {
		self->rest_warned = FALSE;
		return TRUE;
	}
	/* the warning; a second try within the game hour is the "yes" */
	hour = now_seconds(self) / SECONDS_PER_HOUR;
	if (self->rest_warned && self->rest_warned_hour == hour) {
		self->rest_warned = FALSE;
		return TRUE;
	}
	self->rest_warned = TRUE;
	self->rest_warned_hour = hour;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "rest: %s",
	            poisoned && diseased ? "You are poisoned and diseased; rest will not cure you. Rest again to rest anyway."
	            : poisoned ? "You are poisoned; rest will not cure it. Rest again to rest anyway."
	            : "You are diseased; rest will not cure it. Rest again to rest anyway.");
	return FALSE;
}

/* =========================================================================
 * The taverns
 * ========================================================================= */

static const LfSvMenu *
find_menu(
	LfSurvival  *self,
	const gchar *id
){
	guint i;

	for (i = 0; id != NULL && i < self->data.menus->len; i++) {
		const LfSvMenu *menu = (const LfSvMenu *)g_ptr_array_index(self->data.menus, i);

		if (strcmp(menu->id, id) == 0)
			return menu;
	}
	return NULL;
}

static gboolean
int_listed(
	GArray *list,
	gint    value
){
	guint i;

	for (i = 0; i < list->len; i++)
		if (g_array_index(list, gint, i) == value)
			return TRUE;
	return FALSE;
}

/*
 * region_profiles:
 * Gaps (G10): each region's dominant land climate and the map row of its
 * centre, counted once from CLIMATE.PAK and POLITIC.PAK (a land pixel of
 * POLITIC.PAK holds its region + 128).  FALSE without both maps (the
 * menus then go by the regions' lists and the pixel's climate).
 */
static gboolean
region_profiles(LfSurvival *self)
{
	LfWorld *world;
	LfMapsFile *maps;
	LfPakFile *climate;
	LfPakFile *politic;
	guint counts[LF_SV_REGIONS][LF_SV_CLIMATES];
	guint64 row_sum[LF_SV_REGIONS];
	guint pixels[LF_SV_REGIONS];
	guint x;
	guint y;
	guint r;

	if (self->profiles_done)
		return self->profiles_ok;
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	climate = maps != NULL ? lf_maps_file_get_climate_pak(maps) : NULL;
	politic = maps != NULL ? lf_maps_file_get_politic_pak(maps) : NULL;
	if (climate == NULL || politic == NULL)
		return FALSE;   /* asked again once the maps are there */
	memset(counts, 0, sizeof(counts));
	memset(row_sum, 0, sizeof(row_sum));
	memset(pixels, 0, sizeof(pixels));
	for (y = 0; y < LF_PAK_HEIGHT; y++) {
		for (x = 0; x < LF_PAK_WIDTH; x++) {
			guint8 p = lf_pak_file_get_value(politic, (gint)x, (gint)y);
			guint8 c = lf_pak_file_get_value(climate, (gint)x, (gint)y);

			if (p < 128 || (guint)(p - 128) >= LF_SV_REGIONS)
				continue;
			r = (guint)(p - 128);
			pixels[r]++;
			row_sum[r] += y;
			if (c >= LF_SV_CLIMATE_FIRST && c < LF_SV_CLIMATE_FIRST + LF_SV_CLIMATES)
				counts[r][c - LF_SV_CLIMATE_FIRST]++;
		}
	}
	for (r = 0; r < LF_SV_REGIONS; r++) {
		guint best;
		guint c;

		self->region_climate[r] = -1;
		self->region_row[r] = -1;
		if (pixels[r] == 0)
			continue;
		best = 0;
		for (c = 1; c < LF_SV_CLIMATES; c++)
			if (counts[r][c] > counts[r][best])
				best = c;
		if (counts[r][best] > 0)
			self->region_climate[r] = (gint)(LF_SV_CLIMATE_FIRST + best);
		self->region_row[r] = (gint)(row_sum[r] / pixels[r]);
	}
	self->profiles_done = TRUE;
	self->profiles_ok = TRUE;
	return TRUE;
}

void
lf_survival_set_region_profile(
	LfSurvival *self,
	gint        region,
	gint        climate,
	gint        map_row
){
	g_return_if_fail(LF_IS_SURVIVAL(self));
	g_return_if_fail(region >= 0 && region < LF_SV_REGIONS);

	if (!self->profiles_done) {
		guint r;

		/* a profile set first: the others stay unknown until set */
		for (r = 0; r < LF_SV_REGIONS; r++) {
			self->region_climate[r] = -1;
			self->region_row[r] = -1;
		}
		self->profiles_done = TRUE;
		self->profiles_ok = TRUE;
	}
	self->region_climate[region] = climate;
	self->region_row[region] = map_row;
}

gboolean
lf_survival_get_region_profile(
	LfSurvival *self,
	gint        region,
	gint       *out_climate,
	gint       *out_map_row
){
	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);

	if (region < 0 || region >= LF_SV_REGIONS || !region_profiles(self) || self->region_climate[region] < 0)
		return FALSE;
	if (out_climate != NULL)
		*out_climate = self->region_climate[region];
	if (out_map_row != NULL)
		*out_map_row = self->region_row[region];
	return TRUE;
}

const gchar *
lf_survival_get_menu_id(
	LfSurvival *self,
	gint        region,
	gint        climate
){
	guint i;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), "default");

	for (i = 0; region >= 0 && i < self->data.menus->len; i++) {
		const LfSvMenu *menu = (const LfSvMenu *)g_ptr_array_index(self->data.menus, i);

		if (int_listed(menu->regions, region))
			return menu->id;
	}
	/* gaps (G10): the region's own geography, counted from the world maps */
	{
		gint region_climate;
		gint row;

		if (lf_survival_get_region_profile(self, region, &region_climate, &row)) {
			for (i = 0; i < self->data.menus->len; i++) {
				const LfSvMenu *menu = (const LfSvMenu *)g_ptr_array_index(self->data.menus, i);

				if (int_listed(menu->region_climates, region_climate) && row >= menu->map_rows[0] &&
				    row <= menu->map_rows[1])
					return menu->id;
			}
		}
	}
	for (i = 0; i < self->data.menus->len; i++) {
		const LfSvMenu *menu = (const LfSvMenu *)g_ptr_array_index(self->data.menus, i);

		if (int_listed(menu->climates, climate))
			return menu->id;
	}
	return "default";
}

const gchar *
lf_survival_get_local_menu_id(LfSurvival *self)
{
	LfSurvivalEnv env;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), "default");

	if (!lf_survival_sample_env(self, &env))
		return "default";
	return lf_survival_get_menu_id(self, env.region, env.climate);
}

gchar **
lf_survival_get_menu_rows(
	LfSurvival  *self,
	const gchar *id
){
	const LfSvMenu *menu;
	GStrvBuilder *builder;
	guint i;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), NULL);

	menu = find_menu(self, id);
	if (menu == NULL)
		return NULL;
	builder = g_strv_builder_new();
	for (i = 0; i < menu->rows->len; i++) {
		const LfSvRow *row = (const LfSvRow *)g_ptr_array_index(menu->rows, i);
		const LfSvItem *item = lf_sv_data_find_item(&self->data, row->item);

		g_strv_builder_take(builder, g_strdup_printf("%s (%d)", item->name, row->price));
	}
	/* g_strv_builder_end() + unref, not g_strv_builder_unref_to_strv()
	 * (GLib 2.82): the AppImage builds against GLib 2.80 (tooling lane) */
	{
		gchar **strv = g_strv_builder_end(builder);

		g_strv_builder_unref(builder);
		return strv;
	}
}

gboolean
lf_survival_get_menu_row(
	LfSurvival   *self,
	const gchar  *id,
	guint         row,
	const gchar **item,
	gint         *price
){
	const LfSvMenu *menu;
	const LfSvRow *r;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);

	menu = find_menu(self, id);
	if (menu == NULL || row >= menu->rows->len)
		return FALSE;
	r = (const LfSvRow *)g_ptr_array_index(menu->rows, row);
	if (item != NULL)
		*item = r->item;
	if (price != NULL)
		*price = r->price;
	return TRUE;
}

gboolean
lf_survival_buy(
	LfSurvival   *self,
	const gchar  *id,
	guint         row,
	LfEntity     *buyer,
	GError      **error
){
	const LfSvMenu *menu;
	const LfSvRow *r;
	const LfSvItem *item;
	gboolean dish;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);
	g_return_val_if_fail(buyer == NULL || LF_IS_ENTITY(buyer), FALSE);

	if (!lf_survival_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "survival: survival is off");
		return FALSE;
	}
	menu = find_menu(self, id);
	if (menu == NULL || row >= menu->rows->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "survival: no row %u on the menu \"%s\"", row,
		            id != NULL ? id : "");
		return FALSE;
	}
	r = (const LfSvRow *)g_ptr_array_index(menu->rows, row);
	item = lf_sv_data_find_item(&self->data, r->item);
	if (buyer == NULL)
		buyer = player_of(self);
	if (r->price > 0 && (buyer == NULL || lf_entity_get_gold(buyer) < r->price)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You do not have enough gold.");
		return FALSE;
	}
	dish = item->kind == LF_SV_KIND_MEAL || item->kind == LF_SV_KIND_DRINK;
	if (dish) {
		/* eaten at the table: refused when it would answer nothing */
		if (item->kind == LF_SV_KIND_MEAL && self->hunger < item->hunger / 4.0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are not hungry.");
			return FALSE;
		}
		if (item->kind == LF_SV_KIND_DRINK && self->thirst < 1.0 && item->warmth <= 0.0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are not thirsty.");
			return FALSE;
		}
	}
	if (r->price > 0)
		lf_entity_set_gold(buyer, lf_entity_get_gold(buyer) - r->price);
	if (dish) {
		lf_survival_eat_food(self, item->hunger, item->thirst, item->warmth);
	} else {
		set_count(self, item->id, lf_survival_get_count(self, item->id) + 1);
		/* a skin bought at a tavern comes full */
		if (item->kind == LF_SV_KIND_SKIN)
			lf_survival_fill_skins(self);
		clamp_water(self);
		changed(self);
	}
	return TRUE;
}

/* =========================================================================
 * The session's view
 * ========================================================================= */

gboolean
lf_survival_sample_env(
	LfSurvival    *self,
	LfSurvivalEnv *env
){
	LfWorld *world;
	LfWorldTime *clock;
	LfWeather *weather;
	LfPlayerMotor *motor;
	LfEntity *player;
	LfEffectManager *effects;
	gfloat feet[3];
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);
	g_return_val_if_fail(env != NULL, FALSE);

	lf_survival_env_init(env);
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL)
		return FALSE;
	env->space = lf_world_get_space(world);
	if (lf_world_get_map_pixel(world, &map_x, &map_y) && lf_world_get_maps(world) != NULL) {
		gint climate;

		climate = lf_maps_file_get_climate_index(lf_world_get_maps(world), map_x, map_y);
		if (climate >= LF_SV_CLIMATE_FIRST && climate < LF_SV_CLIMATE_FIRST + LF_SV_CLIMATES)
			env->climate = climate;
		env->region = lf_maps_file_get_region_for_map_pixel(lf_world_get_maps(world), map_x, map_y);
	}
	clock = lf_session_get_world_time(self->session);
	if (clock != NULL) {
		env->month = (guint)CLAMP(lf_world_time_get_month(clock), 0, 11);
		env->hour = (gdouble)lf_world_time_get_hour(clock) + (gdouble)lf_world_time_get_minute(clock) / 60.0;
	}
	weather = lf_session_get_weather(self->session);
	if (weather != NULL)
		env->weather = lf_weather_get_weather(weather);
	lf_session_get_player_position(self->session, feet);
	env->altitude = env->space == LF_SPACE_EXTERIOR ? (gdouble)feet[1] : 0.0;
	motor = lf_session_get_player_motor(self->session);
	if (motor != NULL)
		env->water = lf_player_motor_get_water_depth(motor);
	player = player_of(self);
	if (player != NULL) {
		env->warmth = lf_survival_get_worn_warmth(self, player);
		effects = lf_entity_get_effects(player);
		if (effects != NULL) {
			env->frost_resist = CLAMP(lf_effect_manager_get_resistance_mod(effects, LF_RESIST_ELEMENT_FROST), 0, 100);
			env->fire_resist = CLAMP(lf_effect_manager_get_resistance_mod(effects, LF_RESIST_ELEMENT_FIRE), 0, 100);
		}
	}
	env->fire = lf_survival_get_heat_at(self, feet);
	env->sheltered = self->rest_kind == LF_SURVIVAL_REST_CAMP && self->camp_gear != NULL && self->camp_gear->shelter;
	return TRUE;
}

/*
 * settle:
 * Charges the game minutes since the last settling: asleep as @kind,
 * awake otherwise.  An awake jump of more than six hours is fast travel
 * (or a prison term): it counts as nights at inns on the road (the
 * bed's pay, hunger and thirst at the sleeper's share, the pack eaten
 * from, no hurts: a journey never kills), at most two days.
 */
static void
settle(
	LfSurvival         *self,
	LfSurvivalRestKind  kind
){
	LfSurvivalEnv env;
	LfWorldTime *clock;
	guint32 now;
	guint32 minutes;
	gboolean travel;

	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	if (clock == NULL)
		return;
	now = lf_world_time_to_classic(clock);
	if (!self->clock_set || now < self->last_minute) {
		self->clock_set = TRUE;
		self->last_minute = now;
		return;
	}
	if (now == self->last_minute)
		return;
	minutes = now - self->last_minute;
	self->last_minute = now;
	if (!lf_survival_is_enabled(self))
		return;
	lf_survival_sample_env(self, &env);
	travel = kind == LF_SURVIVAL_REST_NONE && minutes > TRAVEL_JUMP_MINUTES;
	if (travel) {
		env.water = LF_WATER_DEPTH_NONE;
		env.sheltered = TRUE;
		kind = LF_SURVIVAL_REST_BED;
	}
	advance(self, &env, MIN(minutes, (guint32)ADVANCE_CAP_MINUTES), kind, travel);
}

/* =========================================================================
 * State
 * ========================================================================= */

GVariant *
lf_survival_save_state(LfSurvival *self)
{
	GVariantBuilder builder;
	GVariantBuilder pack;
	GVariantBuilder fires;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), NULL);

	g_variant_builder_init(&pack, G_VARIANT_TYPE("a{si}"));
	g_hash_table_iter_init(&iter, self->pack);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&pack, "{si}", (const gchar *)key, GPOINTER_TO_INT(value));
	g_variant_builder_init(&fires, G_VARIANT_TYPE("a(sdddt)"));
	for (i = 0; i < self->fires->len; i++) {
		const Fire *fire = (const Fire *)g_ptr_array_index(self->fires, i);

		g_variant_builder_add(&fires, "(sdddt)", fire->space, (gdouble)fire->position[0],
		                      (gdouble)fire->position[1], (gdouble)fire->position[2], fire->until);
	}
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "hunger", g_variant_new_double(self->hunger));
	g_variant_builder_add(&builder, "{sv}", "thirst", g_variant_new_double(self->thirst));
	g_variant_builder_add(&builder, "{sv}", "sleep", g_variant_new_double(self->sleep));
	g_variant_builder_add(&builder, "{sv}", "wetness", g_variant_new_double(self->wetness));
	g_variant_builder_add(&builder, "{sv}", "felt", g_variant_new_double(self->felt));
	g_variant_builder_add(&builder, "{sv}", "awake", g_variant_new_double(self->awake));
	g_variant_builder_add(&builder, "{sv}", "meal-warmth", g_variant_new_double(self->meal_warmth));
	g_variant_builder_add(&builder, "{sv}", "meal-minutes", g_variant_new_double(self->meal_minutes));
	g_variant_builder_add(&builder, "{sv}", "pack", g_variant_builder_end(&pack));
	g_variant_builder_add(&builder, "{sv}", "fires", g_variant_builder_end(&fires));
	return g_variant_builder_end(&builder);
}

/* a finite double member in [lo, hi] */
static gboolean
state_double(
	GVariant     *state,
	const gchar  *key,
	gdouble       lo,
	gdouble       hi,
	gdouble      *out,
	GError      **error
){
	if (!g_variant_lookup(state, key, "d", out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "survival state: %s missing or not a number", key);
		return FALSE;
	}
	if (!isfinite(*out) || *out < lo || *out > hi) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "survival state: %s %g is outside %g .. %g", key,
		            *out, lo, hi);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_survival_restore_state(
	LfSurvival  *self,
	GVariant    *state,
	GError     **error
){
	g_autoptr(GVariant) pack = NULL;
	g_autoptr(GVariant) fires = NULL;
	g_autoptr(GPtrArray) new_fires = NULL;
	g_autoptr(GHashTable) new_pack = NULL;
	const LfSvData *d;
	GVariantIter iter;
	const gchar *id;
	gint count;
	gdouble hunger;
	gdouble thirst;
	gdouble sleep;
	gdouble wetness;
	gdouble felt;
	gdouble awake;
	gdouble meal_warmth;
	gdouble meal_minutes;
	const gchar *fire_space;
	gdouble x;
	gdouble y;
	gdouble z;
	guint64 until;

	g_return_val_if_fail(LF_IS_SURVIVAL(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	d = &self->data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "survival state: not an a{sv}");
		return FALSE;
	}
	if (!state_double(state, "hunger", 0.0, HUNGER_MAX, &hunger, error) ||
	    !state_double(state, "thirst", 0.0, d->thirst_max, &thirst, error) ||
	    !state_double(state, "sleep", 0.0, d->sleep_debt_max, &sleep, error) ||
	    !state_double(state, "wetness", 0.0, d->wet_max, &wetness, error) ||
	    !state_double(state, "felt", -200.0, 200.0, &felt, error) ||
	    !state_double(state, "awake", 0.0, 1e7, &awake, error) ||
	    !state_double(state, "meal-warmth", 0.0, 100.0, &meal_warmth, error) ||
	    !state_double(state, "meal-minutes", 0.0, 1e5, &meal_minutes, error))
		return FALSE;

	/* the pack: unknown provisions are dropped (a table that lost one) */
	pack = g_variant_lookup_value(state, "pack", G_VARIANT_TYPE("a{si}"));
	if (pack == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "survival state: no pack");
		return FALSE;
	}
	new_pack = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_variant_iter_init(&iter, pack);
	while (g_variant_iter_next(&iter, "{&si}", &id, &count)) {
		if (count < 0 || count > 9999) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "survival state: %s count %d", id, count);
			return FALSE;
		}
		if (provision(self, id) != NULL && count > 0)
			g_hash_table_replace(new_pack, g_strdup(id), GINT_TO_POINTER(count));
	}

	fires = g_variant_lookup_value(state, "fires", G_VARIANT_TYPE("a(sdddt)"));
	if (fires == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "survival state: no fires");
		return FALSE;
	}
	new_fires = g_ptr_array_new_with_free_func(fire_free);
	g_variant_iter_init(&iter, fires);
	while (g_variant_iter_next(&iter, "(&sdddt)", &fire_space, &x, &y, &z, &until)) {
		Fire *fire;

		if (!isfinite(x) || !isfinite(y) || !isfinite(z)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "survival state: a fire is nowhere");
			return FALSE;
		}
		if (new_fires->len >= LF_SURVIVAL_MAX_FIRES)
			continue;
		fire = g_new0(Fire, 1);
		fire->space = g_strdup(fire_space);
		fire->position[0] = (gfloat)x;
		fire->position[1] = (gfloat)y;
		fire->position[2] = (gfloat)z;
		fire->until = until;
		g_ptr_array_add(new_fires, fire);
	}

	/* --- everything checked: apply --- */
	self->hunger = hunger;
	self->thirst = thirst;
	self->sleep = sleep;
	self->wetness = wetness;
	self->felt = felt;
	self->awake = awake;
	self->meal_warmth = meal_warmth;
	self->meal_minutes = meal_minutes;
	self->hurt_clock = 0.0;
	g_hash_table_unref(self->pack);
	self->pack = g_steal_pointer(&new_pack);
	g_ptr_array_unref(self->fires);
	self->fires = g_steal_pointer(&new_fires);
	clamp_water(self);
	end_rest(self);
	/* the stages are as stored: no words for a load */
	{
		guint n;

		for (n = 0; n < LF_SURVIVAL_NEED_COUNT; n++)
			self->stages[n] = stage_of(self, (LfSurvivalNeed)n);
	}
	recompute_penalties(self);
	changed(self);
	return TRUE;
}

void
lf_survival_reset(LfSurvival *self)
{
	g_return_if_fail(LF_IS_SURVIVAL(self));

	self->hunger = 0.0;
	self->thirst = 0.0;
	self->sleep = 0.0;
	self->wetness = 0.0;
	self->felt = 0.0;
	self->awake = 0.0;
	self->meal_warmth = 0.0;
	self->meal_minutes = 0.0;
	self->hurt_clock = 0.0;
	memset(self->stages, 0, sizeof(self->stages));
	memset(self->penalty, 0, sizeof(self->penalty));
	g_hash_table_remove_all(self->pack);
	g_ptr_array_set_size(self->fires, 0);
	self->rest_warned = FALSE;
	end_rest(self);
	self->clock_set = FALSE;
	changed(self);
}

/* =========================================================================
 * The session
 * ========================================================================= */

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSurvival *self;
	LfRest *rest;
	gboolean resting;

	(void)event;
	self = LF_SURVIVAL(user_data);
	if (self->session == NULL)
		return FALSE;
	rest = lf_session_get_rest(self->session);
	resting = rest != NULL && lf_rest_is_resting(rest);
	if (resting && self->rest_kind == LF_SURVIVAL_REST_NONE && lf_rest_get_mode(rest) != LF_REST_MODE_LOITER)
		decide_rest(self, lf_rest_get_mode(rest));
	settle(self, resting ? self->rest_kind : LF_SURVIVAL_REST_NONE);
	if (!resting && self->rest_kind != LF_SURVIVAL_REST_NONE)
		end_rest(self);
	return FALSE;
}

/* the penalties into the player's live attributes (cleared every round) */
static gboolean
on_magic_round(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSurvival *self;
	LfEntity *player;
	LfEffectManager *effects;
	gint mods[LF_ATTRIBUTE_COUNT];
	guint i;
	gboolean any;

	(void)event;
	self = LF_SURVIVAL(user_data);
	player = player_of(self);
	if (player == NULL || !lf_survival_is_enabled(self))
		return FALSE;
	effects = lf_entity_get_effects(player);
	if (effects == NULL)
		return FALSE;
	any = FALSE;
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		mods[i] = self->penalty[i];
		any = any || mods[i] != 0;
	}
	if (any)
		lf_effect_manager_merge_direct_stat_mods(effects, mods);
	return FALSE;
}

static gboolean
on_rest_start(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSurvival *self;
	LfRestMode mode;
	const gchar *nick;
	gint value;

	self = LF_SURVIVAL(user_data);
	/* the awake minutes up to now, then how this rest sleeps */
	settle(self, LF_SURVIVAL_REST_NONE);
	nick = lf_hook_event_get_string(event, "mode");
	mode = nick != NULL && lf_enum_from_nick(LF_TYPE_REST_MODE, nick, &value) ? (LfRestMode)value
	                                                                          : LF_REST_MODE_FOR_HOURS;
	decide_rest(self, mode);
	return FALSE;
}

static gboolean
on_rest_end(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSurvival *self;

	(void)event;
	self = LF_SURVIVAL(user_data);
	/* the last hour was slept too */
	settle(self, self->rest_kind);
	end_rest(self);
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSurvival *self;

	(void)event;
	self = LF_SURVIVAL(user_data);
	lf_survival_reset(self);
	if (lf_survival_is_enabled(self))
		lf_survival_give_starting_pack(self);
	return FALSE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_survival_save_state(LF_SURVIVAL(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	/* a broken section costs the survival state, never the character */
	LF_SURVIVAL(user_data)->restored = TRUE;
	if (!lf_survival_restore_state(LF_SURVIVAL(user_data), state, &local)) {
		g_message("survival: save section skipped: %s", local->message);
		lf_survival_reset(LF_SURVIVAL(user_data));
	}
	return TRUE;
}

/* a save without the section (older than M13) loads fed and rested */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSurvival *self;

	(void)event;
	self = LF_SURVIVAL(user_data);
	if (!self->restored)
		lf_survival_reset(self);
	self->restored = FALSE;
	/* the loaded clock is the new mark: a load charges nothing */
	self->clock_set = FALSE;
	settle(self, LF_SURVIVAL_REST_NONE);
	return FALSE;
}

static void
on_origin_shifted(
	LfWorld  *world,
	gfloat    x,
	gfloat    y,
	gfloat    z,
	gpointer  user_data
){
	LfSurvival *self;
	g_autofree gchar *key = NULL;
	guint i;

	(void)world;
	self = LF_SURVIVAL(user_data);
	key = space_key(self);
	for (i = 0; i < self->fires->len; i++) {
		Fire *fire = (Fire *)g_ptr_array_index(self->fires, i);

		if (g_strcmp0(fire->space, key) != 0)
			continue;
		fire->position[0] += x;
		fire->position[1] += y;
		fire->position[2] += z;
	}
	changed(self);
}

LfSurvival *
lf_survival_attach(LfSession *session)
{
	g_autoptr(GError) error = NULL;
	LfSurvival *self;
	LfSaveGame *save;
	LfWorld *world;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_survival_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_survival_new(&error);
	if (self == NULL) {
		g_warning("survival: %s", error->message);
		return NULL;
	}
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), SURVIVAL_DATA_KEY, self, g_object_unref);

	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->hook_ids[HOOK_PRE_UPDATE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE,
		                                                           SURVIVAL_HOOK_OWNER, on_pre_update, self, NULL, 0);
		self->hook_ids[HOOK_MAGIC_ROUND] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_MAGIC_ROUND,
		                                                            SURVIVAL_HOOK_OWNER, on_magic_round, self,
		                                                            NULL, 0);
		self->hook_ids[HOOK_REST_START] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_REST_START,
		                                                           SURVIVAL_HOOK_OWNER, on_rest_start, self, NULL, 0);
		self->hook_ids[HOOK_REST_END] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_REST_END,
		                                                         SURVIVAL_HOOK_OWNER, on_rest_end, self, NULL, 0);
		self->hook_ids[HOOK_NEW_GAME] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME,
		                                                         SURVIVAL_HOOK_OWNER, on_new_game, self, NULL, 0);
		self->hook_ids[HOOK_LOAD] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, SURVIVAL_HOOK_OWNER,
		                                                     on_load, self, NULL, 0);
	}
	world = lf_session_get_world(session);
	if (world != NULL) {
		self->world = world;
		g_object_add_weak_pointer(G_OBJECT(world), (gpointer *)&self->world);
		self->origin_handler = g_signal_connect(world, "origin-shifted", G_CALLBACK(on_origin_shifted), self);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_SURVIVAL_SAVE_SECTION, LF_SAVE_VERSION_SURVIVAL, section_save,
		                              section_load, g_object_ref(self), g_object_unref);
	return self;
}

const LfSvData *
lf_survival_get_data(LfSurvival *self)
{
	return &self->data;
}

LfSurvival *
lf_survival_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfSurvival *)g_object_get_data(G_OBJECT(session), SURVIVAL_DATA_KEY);
}

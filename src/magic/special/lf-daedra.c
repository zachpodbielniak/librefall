/*
 * lf-daedra.c - the Daedra Princes and the Daedra summoning service
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 lane special (U9.3).  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop):
 * DaggerfallQuestPopupWindow.DaedraSummoningService and
 * ConfirmSummon_OnButtonClick, DaggerfallDaedraSummonedWindow.Update
 * (the refused quest), FormulaHelper.CalculateDaedraSummoningCost /
 * CalculateDaedraSummoningChance.  The numbers come from
 * data/tables/daedra.yaml.  See docs/magic/daedra.org.
 */

#include "librefall.h"
#include "magic/special/lf-daedra.h"

#include <math.h>
#include <string.h>

#define TABLE "daedra"

G_DEFINE_ENUM_TYPE(LfDaedraWeather, lf_daedra_weather,
	G_DEFINE_ENUM_VALUE(LF_DAEDRA_WEATHER_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_DAEDRA_WEATHER_RAIN, "rain"),
	G_DEFINE_ENUM_VALUE(LF_DAEDRA_WEATHER_THUNDER, "thunder"))

G_DEFINE_ENUM_TYPE(LfDaedraSummonResult, lf_daedra_summon_result,
	G_DEFINE_ENUM_VALUE(LF_DAEDRA_SUMMON_NOT_TODAY, "not-today"),
	G_DEFINE_ENUM_VALUE(LF_DAEDRA_SUMMON_NOT_ENOUGH_GOLD, "not-enough-gold"),
	G_DEFINE_ENUM_VALUE(LF_DAEDRA_SUMMON_FAILED, "failed"),
	G_DEFINE_ENUM_VALUE(LF_DAEDRA_SUMMON_SUMMONED_BEFORE, "summoned-before"),
	G_DEFINE_ENUM_VALUE(LF_DAEDRA_SUMMON_OFFERED, "offered"))

G_DEFINE_BOXED_TYPE(LfDaedra, lf_daedra, lf_daedra_copy, lf_daedra_free)

LfDaedra *
lf_daedra_copy(const LfDaedra *daedra)
{
	LfDaedra *copy;

	g_return_val_if_fail(daedra != NULL, NULL);

	copy = g_new0(LfDaedra, 1);
	*copy = *daedra;
	copy->quest = g_strdup(daedra->quest);
	copy->video = g_strdup(daedra->video);
	return copy;
}

void
lf_daedra_free(LfDaedra *daedra)
{
	if (daedra == NULL)
		return;
	g_free(daedra->quest);
	g_free(daedra->video);
	g_free(daedra);
}

/* ------------------------------------------------------------------ */
/* the table                                                            */

/* an integer of the table, @fallback when missing */
static gint
table_int(
	const gchar *path,
	gint         fallback
){
	gint64 value;

	if (!lf_tables_lookup_int(lf_tables_get_default(), TABLE, path, &value))
		return fallback;
	return (gint)value;
}

/* the weather nick of the table */
static LfDaedraWeather
weather_from_nick(const gchar *nick)
{
	if (g_strcmp0(nick, "rain") == 0)
		return LF_DAEDRA_WEATHER_RAIN;
	if (g_strcmp0(nick, "thunder") == 0)
		return LF_DAEDRA_WEATHER_THUNDER;
	return LF_DAEDRA_WEATHER_NONE;
}

/*
 * the Daedra of the built-in table, read once (the table is embedded in
 * the library; a broken row is skipped with a warning)
 */
static GPtrArray *
daedra_rows(void)
{
	static gsize once = 0;
	static GPtrArray *rows = NULL;

	if (g_once_init_enter(&once)) {
		GPtrArray *loaded;
		guint i;

		loaded = g_ptr_array_new_with_free_func((GDestroyNotify)lf_daedra_free);
		for (i = 0;; i++) {
			g_autofree gchar *path = NULL;
			g_autoptr(GVariant) node = NULL;
			g_autofree gchar *bonus = NULL;
			LfDaedra *daedra;
			gint64 faction;
			gint64 day;

			path = g_strdup_printf("daedra/%u", i);
			node = lf_tables_lookup(lf_tables_get_default(), TABLE, path);
			if (node == NULL)
				break;
			g_free(path);
			path = g_strdup_printf("daedra/%u/faction", i);
			if (!lf_tables_lookup_int(lf_tables_get_default(), TABLE, path, &faction)) {
				g_warning("daedra: table row %u has no faction", i);
				continue;
			}
			g_free(path);
			path = g_strdup_printf("daedra/%u/day", i);
			if (!lf_tables_lookup_int(lf_tables_get_default(), TABLE, path, &day))
				day = 0;
			daedra = g_new0(LfDaedra, 1);
			daedra->index = loaded->len;
			daedra->faction_id = (gint)faction;
			daedra->day_of_year = (gint)day;
			g_free(path);
			path = g_strdup_printf("daedra/%u/quest", i);
			daedra->quest = lf_tables_lookup_string(lf_tables_get_default(), TABLE, path);
			g_free(path);
			path = g_strdup_printf("daedra/%u/video", i);
			daedra->video = lf_tables_lookup_string(lf_tables_get_default(), TABLE, path);
			g_free(path);
			path = g_strdup_printf("daedra/%u/bonus", i);
			bonus = lf_tables_lookup_string(lf_tables_get_default(), TABLE, path);
			daedra->bonus = weather_from_nick(bonus);
			g_ptr_array_add(loaded, daedra);
		}
		rows = loaded;
		g_once_init_leave(&once, 1);
	}
	return rows;
}

guint
lf_daedra_get_count(void)
{
	return daedra_rows()->len;
}

const LfDaedra *
lf_daedra_get(guint index)
{
	GPtrArray *rows;

	rows = daedra_rows();
	return index < rows->len ? (const LfDaedra *)g_ptr_array_index(rows, index) : NULL;
}

const LfDaedra *
lf_daedra_find_by_faction(gint faction_id)
{
	guint i;

	for (i = 0; i < lf_daedra_get_count(); i++) {
		if (lf_daedra_get(i)->faction_id == faction_id)
			return lf_daedra_get(i);
	}
	return NULL;
}

/* DFU takes the first Daedra of the day in table order */
const LfDaedra *
lf_daedra_find_by_day(gint day_of_year)
{
	guint i;

	for (i = 0; i < lf_daedra_get_count(); i++) {
		if (lf_daedra_get(i)->day_of_year == day_of_year)
			return lf_daedra_get(i);
	}
	return NULL;
}

gint
lf_daedra_summoning_cost(gint summoner_reputation)
{
	return table_int("cost/base", 200000) -
	       summoner_reputation * table_int("cost/per-reputation", 1000);
}

gint
lf_daedra_summoning_chance(
	gint daedra_reputation,
	gint bonus
){
	return table_int("chance/base", 30) + daedra_reputation + bonus;
}

gint
lf_daedra_weather_bonus(
	const LfDaedra  *daedra,
	LfDaedraWeather  weather
){
	gboolean holds;

	g_return_val_if_fail(daedra != NULL, 0);

	switch (daedra->bonus) {
	case LF_DAEDRA_WEATHER_RAIN:
		/* IsRaining is also true in a storm */
		holds = weather == LF_DAEDRA_WEATHER_RAIN || weather == LF_DAEDRA_WEATHER_THUNDER;
		break;
	case LF_DAEDRA_WEATHER_THUNDER:
		holds = weather == LF_DAEDRA_WEATHER_THUNDER;
		break;
	case LF_DAEDRA_WEATHER_NONE:
	default:
		holds = TRUE;
		break;
	}
	return holds ? table_int("chance/weather-bonus", 30) : 0;
}

gint
lf_daedra_get_foe(guint index)
{
	g_autofree gchar *path = NULL;

	path = g_strdup_printf("foes/%u", index);
	return table_int(path, -1);
}

guint
lf_daedra_get_foe_count(void)
{
	guint count;

	for (count = 0; lf_daedra_get_foe(count) >= 0; count++)
		;
	return count;
}

/* ------------------------------------------------------------------ */
/* the service                                                          */

struct _LfDaedraSummoning {
	GObject                 parent_instance;

	LfSession              *session;       /* weak */
	gint                    summon_day;    /* DFU DaedraSummonDay, 0 none */
	gint                    summon_index;  /* DFU DaedraSummonIndex, 0 none */
	GHashTable             *summoned;      /* faction id set */
	GHashTable             *reputations;   /* faction id -> reputation */

	LfDaedraReputationFunc  rep_func;
	gpointer                rep_data;
	GDestroyNotify          rep_destroy;
};

enum {
	SIGNAL_SUMMONED,
	SIGNAL_QUEST_REQUESTED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfDaedraSummoning, lf_daedra_summoning, G_TYPE_OBJECT)

static void
lf_daedra_summoning_dispose(GObject *object)
{
	LfDaedraSummoning *self;

	self = LF_DAEDRA_SUMMONING(object);
	g_clear_weak_pointer(&self->session);
	lf_daedra_summoning_set_reputation_func(self, NULL, NULL, NULL);

	G_OBJECT_CLASS(lf_daedra_summoning_parent_class)->dispose(object);
}

static void
lf_daedra_summoning_finalize(GObject *object)
{
	LfDaedraSummoning *self;

	self = LF_DAEDRA_SUMMONING(object);
	g_hash_table_unref(self->summoned);
	g_hash_table_unref(self->reputations);

	G_OBJECT_CLASS(lf_daedra_summoning_parent_class)->finalize(object);
}

static void
lf_daedra_summoning_class_init(LfDaedraSummoningClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_daedra_summoning_dispose;
	object_class->finalize = lf_daedra_summoning_finalize;

	/**
	 * LfDaedraSummoning::summoned:
	 * @summoning: the service
	 * @daedra: the Daedra (an #LfDaedra)
	 * @result: what happened (an #LfDaedraSummonResult)
	 *
	 * A paid summoning ended.
	 */
	signals[SIGNAL_SUMMONED] = g_signal_new("summoned", G_TYPE_FROM_CLASS(klass),
	                                        G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                        G_TYPE_NONE, 2,
	                                        LF_TYPE_DAEDRA | G_SIGNAL_TYPE_STATIC_SCOPE,
	                                        LF_TYPE_DAEDRA_SUMMON_RESULT);

	/**
	 * LfDaedraSummoning::quest-requested:
	 * @summoning: the service
	 * @quest: the quest name
	 * @faction_id: the summoner's faction
	 *
	 * The player accepted a Daedra's quest.
	 */
	signals[SIGNAL_QUEST_REQUESTED] = g_signal_new("quest-requested", G_TYPE_FROM_CLASS(klass),
	                                               G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                               G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_INT);
}

static void
lf_daedra_summoning_init(LfDaedraSummoning *self)
{
	self->summoned = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->reputations = g_hash_table_new(g_direct_hash, g_direct_equal);
}

LfDaedraSummoning *
lf_daedra_summoning_new(LfSession *session)
{
	LfDaedraSummoning *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfDaedraSummoning *)g_object_new(LF_TYPE_DAEDRA_SUMMONING, NULL);
	g_set_weak_pointer(&self->session, session);
	return self;
}

void
lf_daedra_summoning_set_reputation_func(
	LfDaedraSummoning      *self,
	LfDaedraReputationFunc  func,
	gpointer                user_data,
	GDestroyNotify          destroy
){
	g_return_if_fail(LF_IS_DAEDRA_SUMMONING(self));

	if (self->rep_destroy != NULL)
		self->rep_destroy(self->rep_data);
	self->rep_func = func;
	self->rep_data = user_data;
	self->rep_destroy = destroy;
}

gint
lf_daedra_summoning_get_reputation(
	LfDaedraSummoning *self,
	gint               faction_id
){
	g_return_val_if_fail(LF_IS_DAEDRA_SUMMONING(self), 0);

	if (self->rep_func != NULL)
		return self->rep_func(faction_id, self->rep_data);
	return GPOINTER_TO_INT(g_hash_table_lookup(self->reputations, GINT_TO_POINTER(faction_id)));
}

void
lf_daedra_summoning_set_reputation(
	LfDaedraSummoning *self,
	gint               faction_id,
	gint               reputation
){
	g_return_if_fail(LF_IS_DAEDRA_SUMMONING(self));

	if (reputation == 0)
		g_hash_table_remove(self->reputations, GINT_TO_POINTER(faction_id));
	else
		g_hash_table_insert(self->reputations, GINT_TO_POINTER(faction_id),
		                    GINT_TO_POINTER(reputation));
}

gboolean
lf_daedra_summoning_was_summoned(
	LfDaedraSummoning *self,
	gint               faction_id
){
	g_return_val_if_fail(LF_IS_DAEDRA_SUMMONING(self), FALSE);

	return g_hash_table_contains(self->summoned, GINT_TO_POINTER(faction_id));
}

void
lf_daedra_summoning_set_summoned(
	LfDaedraSummoning *self,
	gint               faction_id,
	gboolean           summoned
){
	g_return_if_fail(LF_IS_DAEDRA_SUMMONING(self));

	if (summoned)
		g_hash_table_add(self->summoned, GINT_TO_POINTER(faction_id));
	else
		g_hash_table_remove(self->summoned, GINT_TO_POINTER(faction_id));
}

/* the session's random source, or the default one of a test */
static LfRandom *
random_source(LfDaedraSummoning *self)
{
	return self->session != NULL ? lf_session_get_random(self->session) : NULL;
}

/*
 * lf_daedra_summoning_select:
 * The Glenmoril witches (faction 419) always summon Hircine (reversed
 * from classic on purpose, as DFU); witches covens (faction type 8) roll
 * a Daedra once a day, never Hircine (Random.Range(1, 16)); everyone
 * else waits for a summoning day.
 */
const LfDaedra *
lf_daedra_summoning_select(
	LfDaedraSummoning      *self,
	const LfDaedraSummoner *summoner,
	gint                    day_of_year
){
	LfRandom *random;
	guint count;

	g_return_val_if_fail(LF_IS_DAEDRA_SUMMONING(self), NULL);
	g_return_val_if_fail(summoner != NULL, NULL);

	count = lf_daedra_get_count();
	if (count == 0)
		return NULL;
	if (summoner->faction_id == table_int("witches/glenmoril-faction", 419))
		return lf_daedra_get((guint)table_int("witches/hircine-index", 0));
	if (summoner->faction_type == table_int("witches/coven-faction-type", 8)) {
		random = random_source(self);
		if ((self->summon_day != day_of_year || self->summon_index == 0) && random != NULL &&
		    count > 1) {
			self->summon_index = lf_random_range(random, 1, (gint)count);
			self->summon_day = day_of_year;
		}
		return self->summon_index > 0 ? lf_daedra_get((guint)self->summon_index) : NULL;
	}
	return lf_daedra_find_by_day(day_of_year);
}

/* the player, or NULL */
static LfEntity *
player_entity(LfDaedraSummoning *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

/* a random daedric foe's mobile id */
static gint
random_foe(LfRandom *random)
{
	guint count;

	count = lf_daedra_get_foe_count();
	if (count == 0)
		return -1;
	return lf_daedra_get_foe((guint)lf_random_range(random, 0, (gint)count));
}

/* @min .. @max of the table's foe group @group */
static void
spawn_group(
	LfDaedraSummoning *self,
	const gchar       *group,
	guint             *out_count
){
	g_autofree gchar *min_count = NULL;
	g_autofree gchar *max_count = NULL;
	g_autofree gchar *min_distance = NULL;
	g_autofree gchar *max_distance = NULL;
	LfRandom *random;
	gint count;
	gint foe;

	random = random_source(self);
	*out_count = 0;
	if (random == NULL)
		return;
	min_count = g_strdup_printf("%s/min-count", group);
	max_count = g_strdup_printf("%s/max-count", group);
	min_distance = g_strdup_printf("%s/min-distance", group);
	max_distance = g_strdup_printf("%s/max-distance", group);
	foe = random_foe(random);
	count = lf_random_range_inclusive(random, table_int(min_count, 1), table_int(max_count, 1));
	if (foe < 0 || count <= 0)
		return;
	*out_count = lf_daedra_summoning_spawn_foes(self, foe, (guint)count,
	                                            (gfloat)table_int(min_distance, 4),
	                                            (gfloat)table_int(max_distance, 64));
}

LfDaedraSummonResult
lf_daedra_summoning_summon(
	LfDaedraSummoning       *self,
	const LfDaedraSummoner  *summoner,
	gint                     day_of_year,
	LfDaedraWeather          weather,
	const LfDaedra         **out_daedra,
	gint                    *out_cost
){
	const LfDaedra *daedra;
	LfDaedraSummonResult result;
	LfEntity *player;
	LfRandom *random;
	gint sheogorath;
	gint chance;
	gint cost;
	gint roll;

	g_return_val_if_fail(LF_IS_DAEDRA_SUMMONING(self), LF_DAEDRA_SUMMON_NOT_TODAY);
	g_return_val_if_fail(summoner != NULL, LF_DAEDRA_SUMMON_NOT_TODAY);

	if (out_daedra != NULL)
		*out_daedra = NULL;
	cost = lf_daedra_summoning_cost(summoner->reputation);
	if (out_cost != NULL)
		*out_cost = cost;

	/* --- 1. a Daedra for today --- */
	daedra = lf_daedra_summoning_select(self, summoner, day_of_year);
	if (daedra == NULL)
		return LF_DAEDRA_SUMMON_NOT_TODAY;

	/* --- 2. the cost --- */
	player = player_entity(self);
	random = random_source(self);
	if (player == NULL || random == NULL)
		return LF_DAEDRA_SUMMON_NOT_TODAY;
	if (lf_entity_get_gold(player) < cost)
		return LF_DAEDRA_SUMMON_NOT_ENOUGH_GOLD;
	lf_entity_set_gold(player, lf_entity_get_gold(player) - cost);

	/* --- 3. Sheogorath may answer instead --- */
	sheogorath = weather == LF_DAEDRA_WEATHER_THUNDER ? table_int("sheogorath/storm-chance", 15)
	                                                  : table_int("sheogorath/chance", 5);
	if (lf_random_dice100(random) <= sheogorath &&
	    lf_daedra_get((guint)table_int("sheogorath/index", 8)) != NULL)
		daedra = lf_daedra_get((guint)table_int("sheogorath/index", 8));
	if (out_daedra != NULL)
		*out_daedra = daedra;

	/* --- 4. the roll --- */
	chance = lf_daedra_summoning_chance(lf_daedra_summoning_get_reputation(self, daedra->faction_id),
	                                    lf_daedra_weather_bonus(daedra, weather));
	roll = lf_random_dice100(random);
	g_debug("daedra: summoning %s with chance %d%%, Sheogorath %d%%, roll %d, cost %d",
	        daedra->video, chance, sheogorath, roll, cost);
	if (roll > chance) {
		guint foes;

		/* stood up: a witches coven's failure brings daedric foes */
		if (summoner->guild_group == table_int("witches/guild-group", 22))
			spawn_group(self, "failed-foes", &foes);
		result = LF_DAEDRA_SUMMON_FAILED;
	} else if (lf_daedra_summoning_was_summoned(self, daedra->faction_id)) {
		result = LF_DAEDRA_SUMMON_SUMMONED_BEFORE;
	} else {
		lf_daedra_summoning_set_summoned(self, daedra->faction_id, TRUE);
		result = LF_DAEDRA_SUMMON_OFFERED;
	}
	g_signal_emit(self, signals[SIGNAL_SUMMONED], 0, daedra, result);
	return result;
}

guint
lf_daedra_summoning_answer(
	LfDaedraSummoning *self,
	const LfDaedra    *daedra,
	gint               summoner_faction_id,
	gboolean           accept
){
	guint foes;

	g_return_val_if_fail(LF_IS_DAEDRA_SUMMONING(self), 0);
	g_return_val_if_fail(daedra != NULL, 0);

	if (accept) {
		g_signal_emit(self, signals[SIGNAL_QUEST_REQUESTED], 0, daedra->quest,
		              summoner_faction_id);
		return 0;
	}
	spawn_group(self, "refused-foes", &foes);
	return foes;
}

/*
 * lf_daedra_summoning_spawn_foes:
 * FoeSpawner places its foes out of sight at the given distances; the
 * engine has no spawn search yet, so the foes stand on a ring around the
 * player's feet (headings spread evenly from a random start, distances
 * random in [min, min(max, 2 min + 4)]) and are hostile at once.
 */
guint
lf_daedra_summoning_spawn_foes(
	LfDaedraSummoning *self,
	gint               mobile_id,
	guint              count,
	gfloat             min_distance,
	gfloat             max_distance
){
	LfEntityManager *entities;
	LfEntity *player;
	LfRandom *random;
	gfloat feet[3];
	gfloat start;
	gfloat far;
	guint spawned;
	guint i;

	g_return_val_if_fail(LF_IS_DAEDRA_SUMMONING(self), 0);

	player = player_entity(self);
	random = random_source(self);
	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	if (player == NULL || random == NULL || entities == NULL || count == 0)
		return 0;
	far = MIN(max_distance, 2.0f * min_distance + 4.0f);
	if (far < min_distance)
		far = min_distance;
	start = lf_random_float_range(random, 0.0f, (gfloat)(2.0 * G_PI));
	spawned = 0;
	for (i = 0; i < count; i++) {
		g_autoptr(GError) error = NULL;
		LfEnemy *enemy;
		gfloat at[3];
		gfloat angle;
		gfloat distance;

		lf_entity_get_position(player, feet);
		angle = start + (gfloat)(2.0 * G_PI) * (gfloat)i / (gfloat)count;
		distance = lf_random_float_range(random, min_distance, far);
		at[0] = feet[0] + cosf(angle) * distance;
		at[1] = feet[1];
		at[2] = feet[2] + sinf(angle) * distance;
		enemy = lf_entity_manager_spawn_enemy(entities, mobile_id, at, &error);
		if (enemy == NULL) {
			g_debug("daedra: cannot spawn foe %d: %s", mobile_id, error->message);
			continue;
		}
		lf_enemy_set_hostile(enemy, TRUE);
		spawned++;
	}
	return spawned;
}

/* --- state --- */

/* GCompareFunc of GINT_TO_POINTER keys (the saved summoned flags) */
static gint
compare_ints(
	gconstpointer a,
	gconstpointer b
){
	gint x;
	gint y;

	x = GPOINTER_TO_INT(a);
	y = GPOINTER_TO_INT(b);
	return x < y ? -1 : (x > y ? 1 : 0);
}

/* the session's service (M7 contract: the session owns it) */
LfDaedraSummoning *
lf_daedra_summoning_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return lf_session_get_daedra_summoning(session);
}

GVariant *
lf_daedra_summoning_save_state(LfDaedraSummoning *self)
{
	GVariantBuilder builder;
	GVariantBuilder ids;
	GVariantBuilder reps;
	GList *keys;
	GList *l;

	g_return_val_if_fail(LF_IS_DAEDRA_SUMMONING(self), NULL);

	/* sorted for stable saves */
	g_variant_builder_init(&ids, G_VARIANT_TYPE("ai"));
	keys = g_list_sort(g_hash_table_get_keys(self->summoned), (GCompareFunc)compare_ints);
	for (l = keys; l != NULL; l = l->next)
		g_variant_builder_add(&ids, "i", GPOINTER_TO_INT(l->data));
	g_list_free(keys);

	g_variant_builder_init(&reps, G_VARIANT_TYPE("a{ii}"));
	keys = g_list_sort(g_hash_table_get_keys(self->reputations),
	                   (GCompareFunc)compare_ints);
	for (l = keys; l != NULL; l = l->next)
		g_variant_builder_add(&reps, "{ii}", GPOINTER_TO_INT(l->data),
		                      GPOINTER_TO_INT(g_hash_table_lookup(self->reputations, l->data)));
	g_list_free(keys);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "summon-day", g_variant_new_int32(self->summon_day));
	g_variant_builder_add(&builder, "{sv}", "summon-index", g_variant_new_int32(self->summon_index));
	g_variant_builder_add(&builder, "{sv}", "summoned", g_variant_builder_end(&ids));
	g_variant_builder_add(&builder, "{sv}", "reputations", g_variant_builder_end(&reps));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

gboolean
lf_daedra_summoning_restore_state(
	LfDaedraSummoning  *self,
	GVariant           *state,
	GError            **error
){
	g_autoptr(GVariant) summoned = NULL;
	g_autoptr(GVariant) reputations = NULL;
	g_autoptr(GVariant) day_value = NULL;
	g_autoptr(GVariant) index_value = NULL;
	GVariantIter iter;
	gint32 day;
	gint32 index;
	gint32 id;
	gint32 rep;

	g_return_val_if_fail(LF_IS_DAEDRA_SUMMONING(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "daedra state is not a{sv}");
		return FALSE;
	}
	/* validate everything before changing anything */
	day_value = g_variant_lookup_value(state, "summon-day", NULL);
	index_value = g_variant_lookup_value(state, "summon-index", NULL);
	summoned = g_variant_lookup_value(state, "summoned", NULL);
	reputations = g_variant_lookup_value(state, "reputations", NULL);
	if ((day_value != NULL && !g_variant_is_of_type(day_value, G_VARIANT_TYPE_INT32)) ||
	    (index_value != NULL && !g_variant_is_of_type(index_value, G_VARIANT_TYPE_INT32)) ||
	    (summoned != NULL && !g_variant_is_of_type(summoned, G_VARIANT_TYPE("ai"))) ||
	    (reputations != NULL && !g_variant_is_of_type(reputations, G_VARIANT_TYPE("a{ii}")))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "daedra state: a key has the wrong type (summon-day i, summon-index i, "
		            "summoned ai, reputations a{ii})");
		return FALSE;
	}
	day = day_value != NULL ? g_variant_get_int32(day_value) : 0;
	index = index_value != NULL ? g_variant_get_int32(index_value) : 0;
	if (index < 0 || (guint)index >= MAX(lf_daedra_get_count(), 1u)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "daedra state: index %d", index);
		return FALSE;
	}

	lf_daedra_summoning_reset(self);
	self->summon_day = day;
	self->summon_index = index;
	if (summoned != NULL) {
		g_variant_iter_init(&iter, summoned);
		while (g_variant_iter_next(&iter, "i", &id))
			lf_daedra_summoning_set_summoned(self, id, TRUE);
	}
	if (reputations != NULL) {
		g_variant_iter_init(&iter, reputations);
		while (g_variant_iter_next(&iter, "{ii}", &id, &rep))
			lf_daedra_summoning_set_reputation(self, id, rep);
	}
	return TRUE;
}

void
lf_daedra_summoning_reset(LfDaedraSummoning *self)
{
	g_return_if_fail(LF_IS_DAEDRA_SUMMONING(self));

	self->summon_day = 0;
	self->summon_index = 0;
	g_hash_table_remove_all(self->summoned);
	g_hash_table_remove_all(self->reputations);
}

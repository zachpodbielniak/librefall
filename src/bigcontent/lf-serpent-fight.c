/*
 * lf-serpent-fight.c - one sea serpent's fight
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4.  See lf-serpent-fight.h and
 * docs/bigcontent/sea-serpent.org.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* the most taggers one fight keeps, and strikes one update may make:
 * bound a hostile owner's input */
#define TAGGER_LIMIT (256u)
#define STRIKES_PER_UPDATE (8u)

G_DEFINE_ENUM_TYPE(LfSerpentPhase, lf_serpent_phase,
	G_DEFINE_ENUM_VALUE(LF_SERPENT_PHASE_RISING, "rising"),
	G_DEFINE_ENUM_VALUE(LF_SERPENT_PHASE_SURFACED, "surfaced"),
	G_DEFINE_ENUM_VALUE(LF_SERPENT_PHASE_THRASHING, "thrashing"),
	G_DEFINE_ENUM_VALUE(LF_SERPENT_PHASE_ENRAGED, "enraged"),
	G_DEFINE_ENUM_VALUE(LF_SERPENT_PHASE_SLAIN, "slain"),
	G_DEFINE_ENUM_VALUE(LF_SERPENT_PHASE_GONE, "gone"))

struct _LfSerpentFight {
	GObject      parent_instance;

	gchar       *id;
	gchar       *name;
	guint        max_health;
	guint        health;
	guint        strike_hull;
	gdouble      strike_seconds;
	gdouble      reach;
	gdouble      rise_left;
	gdouble      strike_timer;
	guint        strikes;
	gdouble      x;
	gdouble      z;
	guint64      expires_at;
	gboolean     slain;
	gboolean     gone;
	GHashTable  *taggers;     /* who -> GUINT_TO_POINTER(damage) */
};

G_DEFINE_FINAL_TYPE(LfSerpentFight, lf_serpent_fight, G_TYPE_OBJECT)

static void
lf_serpent_fight_finalize(GObject *object)
{
	LfSerpentFight *self;

	self = LF_SERPENT_FIGHT(object);
	g_free(self->id);
	g_free(self->name);
	g_clear_pointer(&self->taggers, g_hash_table_unref);
	G_OBJECT_CLASS(lf_serpent_fight_parent_class)->finalize(object);
}

static void
lf_serpent_fight_class_init(LfSerpentFightClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_serpent_fight_finalize;
}

static void
lf_serpent_fight_init(LfSerpentFight *self)
{
	self->taggers = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->rise_left = LF_SERPENT_RISE_SECONDS;
}

LfSerpentFight *
lf_serpent_fight_new(
	const LfSerpentDef  *def,
	const LfGroupScale  *scale,
	guint64              expires_at
){
	LfSerpentFight *self;
	gdouble health;

	g_return_val_if_fail(def != NULL, NULL);

	self = (LfSerpentFight *)g_object_new(LF_TYPE_SERPENT_FIGHT, NULL);
	health = (gdouble)def->health * (scale != NULL ? scale->health : 1.0);
	self->id = g_strdup(def->id);
	self->name = g_strdup(def->name);
	self->max_health = (guint)CLAMP(round(health), 1.0, 100000000.0);
	self->health = self->max_health;
	self->strike_hull = def->strike_hull;
	self->strike_seconds = def->strike_seconds;
	self->reach = def->reach;
	self->strike_timer = def->strike_seconds;
	self->expires_at = expires_at;
	return self;
}

const gchar *
lf_serpent_fight_get_id(LfSerpentFight *self)
{
	g_return_val_if_fail(LF_IS_SERPENT_FIGHT(self), NULL);
	return self->id;
}

const gchar *
lf_serpent_fight_get_name(LfSerpentFight *self)
{
	g_return_val_if_fail(LF_IS_SERPENT_FIGHT(self), NULL);
	return self->name;
}

guint
lf_serpent_fight_get_health(LfSerpentFight *self)
{
	g_return_val_if_fail(LF_IS_SERPENT_FIGHT(self), 0);
	return self->health;
}

guint
lf_serpent_fight_get_max_health(LfSerpentFight *self)
{
	g_return_val_if_fail(LF_IS_SERPENT_FIGHT(self), 0);
	return self->max_health;
}

LfSerpentPhase
lf_serpent_fight_get_phase(LfSerpentFight *self)
{
	g_return_val_if_fail(LF_IS_SERPENT_FIGHT(self), LF_SERPENT_PHASE_GONE);

	if (self->slain)
		return LF_SERPENT_PHASE_SLAIN;
	if (self->gone)
		return LF_SERPENT_PHASE_GONE;
	if (self->rise_left > 0.0)
		return LF_SERPENT_PHASE_RISING;
	/* thirds of the health: 3 * health against the maximum */
	if (self->health * 3 <= self->max_health)
		return LF_SERPENT_PHASE_ENRAGED;
	if (self->health * 3 <= self->max_health * 2)
		return LF_SERPENT_PHASE_THRASHING;
	return LF_SERPENT_PHASE_SURFACED;
}

gdouble
lf_serpent_fight_get_reach(LfSerpentFight *self)
{
	g_return_val_if_fail(LF_IS_SERPENT_FIGHT(self), 0.0);
	return self->reach;
}

guint64
lf_serpent_fight_get_expires_at(LfSerpentFight *self)
{
	g_return_val_if_fail(LF_IS_SERPENT_FIGHT(self), 0);
	return self->expires_at;
}

gboolean
lf_serpent_fight_is_over(LfSerpentFight *self)
{
	g_return_val_if_fail(LF_IS_SERPENT_FIGHT(self), TRUE);
	return self->slain || self->gone;
}

void
lf_serpent_fight_set_position(
	LfSerpentFight *self,
	gdouble         x,
	gdouble         z
){
	g_return_if_fail(LF_IS_SERPENT_FIGHT(self));
	g_return_if_fail(isfinite(x) && isfinite(z));

	self->x = x;
	self->z = z;
}

void
lf_serpent_fight_get_position(
	LfSerpentFight *self,
	gdouble        *out_x,
	gdouble        *out_z
){
	g_return_if_fail(LF_IS_SERPENT_FIGHT(self));

	if (out_x != NULL)
		*out_x = self->x;
	if (out_z != NULL)
		*out_z = self->z;
}

guint
lf_serpent_fight_damage(
	LfSerpentFight  *self,
	const gchar     *who,
	guint            amount,
	gdouble          distance
){
	guint dealt;
	guint have;

	g_return_val_if_fail(LF_IS_SERPENT_FIGHT(self), 0);
	g_return_val_if_fail(who != NULL && who[0] != '\0' && strlen(who) <= 64, 0);

	if (amount == 0 || !isfinite(distance) || distance > self->reach || self->slain || self->gone ||
	    self->rise_left > 0.0 || self->health == 0)
		return 0;
	have = GPOINTER_TO_UINT(g_hash_table_lookup(self->taggers, who));
	/* a crowd past the limit cannot tag (they could not be paid) */
	if (have == 0 && g_hash_table_size(self->taggers) >= TAGGER_LIMIT)
		return 0;
	dealt = MIN(amount, self->health);
	self->health -= dealt;
	g_hash_table_insert(self->taggers, g_strdup(who), GUINT_TO_POINTER(have + dealt));
	if (self->health == 0)
		self->slain = TRUE;
	return dealt;
}

void
lf_serpent_strike_free(LfSerpentStrike *strike)
{
	if (strike == NULL)
		return;
	g_free(strike->who);
	g_free(strike);
}

/* the seconds between strikes in the current phase */
static gdouble
strike_interval(LfSerpentFight *self)
{
	switch (lf_serpent_fight_get_phase(self)) {
	case LF_SERPENT_PHASE_ENRAGED:
		return self->strike_seconds * 0.5;
	case LF_SERPENT_PHASE_THRASHING:
		return self->strike_seconds * 0.75;
	case LF_SERPENT_PHASE_RISING:
	case LF_SERPENT_PHASE_SURFACED:
	case LF_SERPENT_PHASE_SLAIN:
	case LF_SERPENT_PHASE_GONE:
	default:
		return self->strike_seconds;
	}
}

static gint
compare_target_index(
	gconstpointer a,
	gconstpointer b,
	gpointer      user_data
){
	const LfSerpentTarget *targets;
	guint x;
	guint y;

	targets = (const LfSerpentTarget *)user_data;
	x = GPOINTER_TO_UINT(*(const gpointer *)a);
	y = GPOINTER_TO_UINT(*(const gpointer *)b);
	if (targets[x].distance < targets[y].distance)
		return -1;
	return targets[x].distance > targets[y].distance ? 1 : 0;
}

GPtrArray *
lf_serpent_fight_update(
	LfSerpentFight        *self,
	gdouble                delta,
	const LfSerpentTarget *targets,
	guint                  n_targets
){
	GPtrArray *strikes;
	g_autoptr(GPtrArray) near = NULL;
	guint made;
	guint i;

	g_return_val_if_fail(LF_IS_SERPENT_FIGHT(self), NULL);
	g_return_val_if_fail(targets != NULL || n_targets == 0, NULL);

	strikes = g_ptr_array_new_with_free_func((GDestroyNotify)lf_serpent_strike_free);
	if (self->slain || self->gone || !isfinite(delta) || delta <= 0.0)
		return strikes;
	delta = MIN(delta, 60.0);

	/* the rise first: nothing strikes while it breaks the surface */
	if (self->rise_left > 0.0) {
		self->rise_left -= delta;
		if (self->rise_left > 0.0)
			return strikes;
		delta = -self->rise_left;
		self->rise_left = 0.0;
		self->strike_timer = self->strike_seconds;
	}

	/* the targets in reach, nearest first */
	near = g_ptr_array_new();
	for (i = 0; i < n_targets; i++) {
		if (targets[i].who != NULL && targets[i].who[0] != '\0' && isfinite(targets[i].distance) &&
		    targets[i].distance <= self->reach)
			g_ptr_array_add(near, GUINT_TO_POINTER(i));
	}
	if (near->len == 0) {
		/* nobody to strike: the timer waits, so a ship that sails in
		 * is struck a whole interval after it arrived */
		self->strike_timer = strike_interval(self);
		return strikes;
	}
	g_ptr_array_sort_with_data(near, compare_target_index, (gpointer)targets);

	self->strike_timer -= delta;
	made = 0;
	while (self->strike_timer <= 0.0 && made < STRIKES_PER_UPDATE) {
		LfSerpentPhase phase;
		guint hull;
		guint count;

		phase = lf_serpent_fight_get_phase(self);
		hull = phase == LF_SERPENT_PHASE_ENRAGED ? self->strike_hull * 4 / 3 : self->strike_hull;
		count = phase == LF_SERPENT_PHASE_ENRAGED ? MIN(2u, near->len) : 1u;
		for (i = 0; i < count; i++) {
			LfSerpentStrike *strike;

			strike = g_new0(LfSerpentStrike, 1);
			strike->who = g_strdup(targets[GPOINTER_TO_UINT(g_ptr_array_index(near, i))].who);
			strike->hull = hull;
			g_ptr_array_add(strikes, strike);
		}
		self->strikes++;
		self->strike_timer += strike_interval(self);
		made++;
	}
	/* a long pause does not owe the sea a volley */
	if (self->strike_timer < 0.0)
		self->strike_timer = 0.0;
	return strikes;
}

gboolean
lf_serpent_fight_expire(
	LfSerpentFight *self,
	guint64         now
){
	g_return_val_if_fail(LF_IS_SERPENT_FIGHT(self), FALSE);

	if (self->slain || self->gone || now < self->expires_at)
		return FALSE;
	self->gone = TRUE;
	return TRUE;
}

void
lf_serpent_contribution_free(LfSerpentContribution *contribution)
{
	if (contribution == NULL)
		return;
	g_free(contribution->who);
	g_free(contribution);
}

static gint
compare_contributions(
	gconstpointer a,
	gconstpointer b
){
	const LfSerpentContribution *x;
	const LfSerpentContribution *y;

	x = *(const LfSerpentContribution * const *)a;
	y = *(const LfSerpentContribution * const *)b;
	if (x->damage != y->damage)
		return x->damage > y->damage ? -1 : 1;
	return g_strcmp0(x->who, y->who);
}

GPtrArray *
lf_serpent_fight_get_contributions(LfSerpentFight *self)
{
	GPtrArray *list;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint64 total;

	g_return_val_if_fail(LF_IS_SERPENT_FIGHT(self), NULL);

	list = g_ptr_array_new_with_free_func((GDestroyNotify)lf_serpent_contribution_free);
	total = 0;
	g_hash_table_iter_init(&iter, self->taggers);
	while (g_hash_table_iter_next(&iter, &key, &value))
		total += GPOINTER_TO_UINT(value);
	g_hash_table_iter_init(&iter, self->taggers);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		LfSerpentContribution *entry;
		guint damage;

		damage = GPOINTER_TO_UINT(value);
		entry = g_new0(LfSerpentContribution, 1);
		entry->who = g_strdup((const gchar *)key);
		entry->damage = damage;
		entry->share = total > 0 ? (gdouble)damage / (gdouble)total : 0.0;
		/* per mille of the serpent's whole health */
		entry->paid = (guint64)damage * 1000 >= (guint64)self->max_health * LF_SERPENT_MIN_SHARE;
		g_ptr_array_add(list, entry);
	}
	g_ptr_array_sort(list, compare_contributions);
	return list;
}

guint
lf_serpent_fight_get_strikes(LfSerpentFight *self)
{
	g_return_val_if_fail(LF_IS_SERPENT_FIGHT(self), 0);
	return self->strikes;
}

GVariant *
lf_serpent_fight_save_state(LfSerpentFight *self)
{
	GVariantBuilder taggers;
	GVariantDict dict;
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	g_return_val_if_fail(LF_IS_SERPENT_FIGHT(self), NULL);

	g_variant_builder_init(&taggers, G_VARIANT_TYPE("a{su}"));
	g_hash_table_iter_init(&iter, self->taggers);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&taggers, "{su}", (const gchar *)key, (guint32)GPOINTER_TO_UINT(value));
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "id", "s", self->id);
	g_variant_dict_insert(&dict, "name", "s", self->name);
	g_variant_dict_insert(&dict, "max-health", "u", (guint32)self->max_health);
	g_variant_dict_insert(&dict, "health", "u", (guint32)self->health);
	g_variant_dict_insert(&dict, "strike-hull", "u", (guint32)self->strike_hull);
	g_variant_dict_insert(&dict, "strike-seconds", "d", self->strike_seconds);
	g_variant_dict_insert(&dict, "reach", "d", self->reach);
	g_variant_dict_insert(&dict, "rise-left", "d", self->rise_left);
	g_variant_dict_insert(&dict, "strike-timer", "d", self->strike_timer);
	g_variant_dict_insert(&dict, "strikes", "u", (guint32)self->strikes);
	g_variant_dict_insert(&dict, "x", "d", self->x);
	g_variant_dict_insert(&dict, "z", "d", self->z);
	g_variant_dict_insert(&dict, "expires-at", "t", self->expires_at);
	g_variant_dict_insert(&dict, "slain", "b", self->slain);
	g_variant_dict_insert(&dict, "gone", "b", self->gone);
	g_variant_dict_insert_value(&dict, "taggers", g_variant_builder_end(&taggers));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

LfSerpentFight *
lf_serpent_fight_new_from_state(
	LfContentCatalogue  *catalogue,
	GVariant            *state,
	GError             **error
){
	g_autoptr(LfSerpentFight) self = NULL;
	g_autoptr(GVariant) taggers = NULL;
	GVariantDict dict;
	GVariantIter iter;
	const gchar *id;
	const gchar *name;
	const gchar *key;
	guint32 value;
	guint32 u_health;
	guint32 u_max;
	guint32 u_hull;
	guint32 u_strikes;
	gdouble seconds;
	gdouble reach;
	gdouble rise;
	gdouble timer;
	gdouble x;
	gdouble z;
	guint64 expires;
	gboolean slain;
	gboolean gone;
	gboolean ok;

	g_return_val_if_fail(catalogue != NULL && state != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "sea serpent: the state is not an a{sv}");
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	ok = g_variant_dict_lookup(&dict, "id", "&s", &id) &&
	     g_variant_dict_lookup(&dict, "name", "&s", &name) &&
	     g_variant_dict_lookup(&dict, "max-health", "u", &u_max) &&
	     g_variant_dict_lookup(&dict, "health", "u", &u_health) &&
	     g_variant_dict_lookup(&dict, "strike-hull", "u", &u_hull) &&
	     g_variant_dict_lookup(&dict, "strike-seconds", "d", &seconds) &&
	     g_variant_dict_lookup(&dict, "reach", "d", &reach) &&
	     g_variant_dict_lookup(&dict, "rise-left", "d", &rise) &&
	     g_variant_dict_lookup(&dict, "strike-timer", "d", &timer) &&
	     g_variant_dict_lookup(&dict, "strikes", "u", &u_strikes) &&
	     g_variant_dict_lookup(&dict, "x", "d", &x) &&
	     g_variant_dict_lookup(&dict, "z", "d", &z) &&
	     g_variant_dict_lookup(&dict, "expires-at", "t", &expires) &&
	     g_variant_dict_lookup(&dict, "slain", "b", &slain) &&
	     g_variant_dict_lookup(&dict, "gone", "b", &gone);
	taggers = ok ? g_variant_dict_lookup_value(&dict, "taggers", G_VARIANT_TYPE("a{su}")) : NULL;
	if (!ok || taggers == NULL || lf_content_catalogue_find_serpent(catalogue, id) == NULL ||
	    u_max == 0 || u_health > u_max || !isfinite(seconds) || seconds <= 0.0 || !isfinite(reach) ||
	    reach <= 0.0 || !isfinite(rise) || rise < 0.0 || rise > 60.0 || !isfinite(timer) || timer < 0.0 ||
	    timer > 3600.0 || !isfinite(x) || !isfinite(z) || strlen(name) == 0 || strlen(name) > 96 ||
	    g_variant_n_children(taggers) > TAGGER_LIMIT || (slain && u_health != 0) || (slain && gone)) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "sea serpent: the state is incomplete or out of range");
		return NULL;
	}
	g_variant_dict_clear(&dict);

	self = (LfSerpentFight *)g_object_new(LF_TYPE_SERPENT_FIGHT, NULL);
	self->id = g_strdup(id);
	self->name = g_strdup(name);
	self->max_health = u_max;
	self->health = u_health;
	self->strike_hull = u_hull;
	self->strike_seconds = seconds;
	self->reach = reach;
	self->rise_left = rise;
	self->strike_timer = timer;
	self->strikes = u_strikes;
	self->x = x;
	self->z = z;
	self->expires_at = expires;
	self->slain = slain;
	self->gone = gone;
	g_variant_iter_init(&iter, taggers);
	while (g_variant_iter_next(&iter, "{&su}", &key, &value)) {
		if (key[0] == '\0' || strlen(key) > 64 || value == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "sea serpent: a tagger's name or damage is wrong");
			return NULL;
		}
		g_hash_table_insert(self->taggers, g_strdup(key), GUINT_TO_POINTER(value));
	}
	return (LfSerpentFight *)g_steal_pointer(&self);
}

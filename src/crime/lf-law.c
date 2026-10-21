/*
 * lf-law.c - law and standing: bounties, challenges, sentences that pay the debt, timed banishment, pardons, penance, guild probation, stolen goods and fences
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.8 (m13-law).  Ported in part from Daggerfall Online
 * (daggerfall-js-source, MIT License, Copyright (c) 2026 Lattymoy,
 * see docs/licenses.org): src/systems/standing.js (the watch's stop
 * of a known criminal below -10 or banished, the two hours between
 * stops and the day of grace once the law is answered, the fine on
 * the spot as the court's criminal conspiracy penalty doubled for the
 * banished, a fine that mends the name by a penance's step to the
 * line, thirty days of banishment lifting by itself, pardons at 2500
 * gold times the pardons bought, penance of five points at 200 gold
 * times the penances done), src/scenes/standingHost.js (the pay / come
 * quietly / refuse box) and src/systems/stolenGoods.js (the stolen
 * mark, merchants who will not shelve stolen goods, the court that
 * takes them).  The bounty as a debt in gold, the call of the watch
 * as the challenge's trigger, community service, deeds of penance,
 * fences, guild probation and pardons earned by quests are librefall's
 * own (re-derived from their descriptions, no vendor code).
 *
 * The law follows the classic crime system through its hooks:
 * crime-committed adds to the region's bounty and checks the guilds'
 * rules, sentenced clears the bounty (and times a banishment, takes
 * the stolen goods), reputation-changed with reason "quest" pardons,
 * guild-expelling becomes probation, item-picked-up marks what was
 * taken from private property, post-update ticks it.  Its own state
 * is the save section "law".  With law.enabled off every handler
 * returns at once, so a plain run is Daggerfall's.
 */

#include "librefall.h"
#include "crime/lf-crime-private.h"
#include "crime/lf-law-private.h"
#include "save/lf-save-migrations-private.h"
#include "society/lf-guild-private.h"

#include <math.h>
#include <string.h>

#define LAW_DATA_KEY      "lf-law"
#define LAW_HOOK_OWNER    "law"
#define SECONDS_PER_DAY   (86400.0)
#define SECONDS_PER_HOUR  (3600.0)

/* a guard this close sees the player (metres) */
#define CHALLENGE_SIGHT   (20.0f)
/* an unanswered challenge counts as resisting after a game hour */
#define CHALLENGE_TIMEOUT (3600)
/* the classic call of the watch the challenge replaces: per game minute */
#define CALL_CHANCE       (5)
#define CALL_CHANCE_BANISHED (10)
/* minutes rolled at most after a long jump of the clock (rest, travel) */
#define MAX_CATCH_UP_MINUTES (60)
/* a guild breach costs this much of the guild's reputation */
#define BREACH_REPUTATION (5)
/* a deed of penance: eight hours of work, once a day per region */
#define DEED_SECONDS      (8 * 3600)

G_DEFINE_ENUM_TYPE(LfLawAnswer, lf_law_answer,
	G_DEFINE_ENUM_VALUE(LF_LAW_ANSWER_PAY, "pay"),
	G_DEFINE_ENUM_VALUE(LF_LAW_ANSWER_SURRENDER, "surrender"),
	G_DEFINE_ENUM_VALUE(LF_LAW_ANSWER_RESIST, "resist"))

G_DEFINE_ENUM_TYPE(LfLawVenue, lf_law_venue,
	G_DEFINE_ENUM_VALUE(LF_LAW_VENUE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_LAW_VENUE_TEMPLE, "temple"),
	G_DEFINE_ENUM_VALUE(LF_LAW_VENUE_PALACE, "palace"),
	G_DEFINE_ENUM_VALUE(LF_LAW_VENUE_FENCE, "fence"))

G_DEFINE_ENUM_TYPE(LfLawPenance, lf_law_penance,
	G_DEFINE_ENUM_VALUE(LF_LAW_PENANCE_GOLD, "gold"),
	G_DEFINE_ENUM_VALUE(LF_LAW_PENANCE_DEED, "deed"))

/* one region's standing beyond the crime system's reputation */
typedef struct {
	gint     bounty;          /* gold owed */
	LfCrime  crime;           /* the bounty's worst crime */
	guint64  banished_until;  /* the term's end, 0: none recorded (for ever) */
	guint64  last_challenge;  /* the last stop, 0 never */
	guint64  grace_until;     /* no stop before this */
	gint     penances;
	gint     pardons;
	guint64  last_deed;       /* the last deed of penance, 0 never */
} LawRegion;

struct _LfLaw {
	GObject      parent_instance;

	LfSession   *session;     /* weak pointer: the session owns us */
	LfConfig    *config;      /* owned */
	LfHookBus   *hooks;       /* owned */
	guint        hook_ids[7];

	LawRegion    regions[LF_REGION_COUNT];
	GHashTable  *probation;   /* faction id -> guint64 * end */
	GHashTable  *stolen;      /* guint64 * uid -> region */
	GPtrArray   *stock;       /* gaps (G10): LfItem the fences bought, oldest first, at most LF_LAW_FENCE_STOCK */
	GArray      *stock_paid;  /* gint: what the fence paid for each */
	/* M23: five tools, not stolen goods. Cached so the stock list is stable. */
	LfItem      *gear[LF_THIEF_GEAR_COUNT];

	/* the community service (at most one) */
	gboolean     serving;
	gint         service_region;
	LfCrime      service_crime;
	gdouble      service_hours;   /* hours left */
	guint64      service_deadline;
	gint         service_days;    /* the prison days it replaced */

	/* the pending challenge */
	gboolean     challenged;
	gint         challenge_region;
	gint         challenge_fine;
	guint64      challenge_since;

	/* the tick */
	gboolean     have_tick;
	guint64      last_seconds;
	guint64      last_minute;
	gboolean     was_in_town;
	gint         was_region;

	/* the save: whether the load now running had the section */
	gboolean     section_loaded;
};

G_DEFINE_FINAL_TYPE(LfLaw, lf_law, G_TYPE_OBJECT)

enum {
	SIGNAL_CHALLENGED,
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */

static gint
valid_region(gint region)
{
	return region >= 0 && region < LF_REGION_COUNT ? region : -1;
}

static gboolean
config_bool(
	LfLaw       *self,
	const gchar *name
){
	gboolean value;

	if (self->config == NULL)
		return FALSE;
	g_object_get(self->config, name, &value, NULL);
	return value;
}

static gint
config_int(
	LfLaw       *self,
	const gchar *name
){
	gint value;

	if (self->config == NULL)
		return 0;
	g_object_get(self->config, name, &value, NULL);
	return value;
}

/* law.enabled and @name (another boolean of the section), NULL: only the first */
static gboolean
law_on(
	LfLaw       *self,
	const gchar *name
){
	if (!config_bool(self, "law-enabled"))
		return FALSE;
	return name == NULL || config_bool(self, name);
}

static void
emit_changed(LfLaw *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

/* the game second now, 0 without a clock */
static guint64
now_seconds(LfSession *session)
{
	LfWorldTime *clock;

	clock = session != NULL ? lf_session_get_world_time(session) : NULL;
	return clock != NULL ? lf_world_time_to_seconds(clock) : 0;
}

static LfEntity *
player_of(LfSession *session)
{
	LfPlayer *player;

	player = session != NULL ? lf_session_get_player(session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static LfCrimeSystem *
crime_of(LfLaw *self)
{
	return self->session != NULL ? lf_session_get_crime(self->session) : NULL;
}

static gint
legal_of(
	LfLaw *self,
	gint   region
){
	LfCrimeSystem *crime;

	crime = crime_of(self);
	return crime != NULL ? lf_crime_system_get_legal_reputation(crime, region) : 0;
}

static gboolean
banished_in(
	LfLaw *self,
	gint   region
){
	LfCrimeSystem *crime;

	crime = crime_of(self);
	return crime != NULL && valid_region(region) >= 0 && lf_crime_system_is_banished(crime, region);
}

static void
post(
	LfSession   *session,
	const gchar *text
){
	if (session != NULL)
		lf_session_post_message(session, text);
}

static const gchar *
region_name(gint region)
{
	const gchar *name;

	name = region >= 0 ? lf_maps_file_get_region_name((guint)region) : NULL;
	return name != NULL ? name : "this region";
}

static gboolean
refuse(
	GError      **error,
	const gchar  *message
){
	g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, message);
	return FALSE;
}

/* worn items are never sold, fenced or taken by the court */
static gboolean
carried_loose(
	LfEntity *player,
	LfItem   *item
){
	return lf_item_collection_contains(lf_entity_get_items(player), item) &&
	       lf_equip_table_get_slot(lf_entity_get_equipment(player), item) == LF_EQUIP_SLOT_NONE;
}

/* ------------------------------------------------------------------ */
/* object                                                              */
/* ------------------------------------------------------------------ */

static void
disconnect_hooks(LfLaw *self)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(self->hook_ids); i++) {
		if (self->hook_ids[i] != 0 && self->hooks != NULL)
			lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
		self->hook_ids[i] = 0;
	}
}

/* the cached tool for a gear slot, built once */
static LfItem *
gear_item(
	LfLaw *self,
	guint  slot
){
	g_autoptr(GError) error = NULL;

	if (slot >= LF_THIEF_GEAR_COUNT)
		return NULL;
	if (self->gear[slot] == NULL)
		self->gear[slot] = lf_thief_gear_make((LfThiefGearKind)slot, &error);
	if (self->gear[slot] == NULL)
		g_debug("law: thief tool %u was not made: %s", slot,
		        error != NULL ? error->message : "?");
	return self->gear[slot];
}

static void
lf_law_dispose(GObject *object)
{
	LfLaw *self;
	guint i;

	self = LF_LAW(object);
	for (i = 0; i < LF_THIEF_GEAR_COUNT; i++)
		g_clear_object(&self->gear[i]);
	disconnect_hooks(self);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_law_parent_class)->dispose(object);
}

static void
lf_law_finalize(GObject *object)
{
	LfLaw *self;

	self = LF_LAW(object);
	g_hash_table_unref(self->probation);
	g_hash_table_unref(self->stolen);
	g_ptr_array_unref(self->stock);
	g_array_unref(self->stock_paid);
	G_OBJECT_CLASS(lf_law_parent_class)->finalize(object);
}

static void
lf_law_class_init(LfLawClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_law_dispose;
	object_class->finalize = lf_law_finalize;

	signals[SIGNAL_CHALLENGED] = g_signal_new("challenged", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_INT);
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
clear_regions(LfLaw *self)
{
	guint i;

	memset(self->regions, 0, sizeof(self->regions));
	for (i = 0; i < LF_REGION_COUNT; i++)
		self->regions[i].crime = LF_CRIME_NONE;
}

static void
lf_law_init(LfLaw *self)
{
	self->probation = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	self->stolen = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->stock = g_ptr_array_new_with_free_func(g_object_unref);
	self->stock_paid = g_array_new(FALSE, FALSE, sizeof(gint));
	clear_regions(self);
	self->was_region = -1;
}

void
lf_law_reset(LfLaw *self)
{
	g_return_if_fail(LF_IS_LAW(self));

	clear_regions(self);
	g_hash_table_remove_all(self->probation);
	g_hash_table_remove_all(self->stolen);
	g_ptr_array_set_size(self->stock, 0);
	g_array_set_size(self->stock_paid, 0);
	self->serving = FALSE;
	self->service_region = -1;
	self->service_hours = 0.0;
	self->service_deadline = 0;
	self->service_days = 0;
	self->challenged = FALSE;
	self->have_tick = FALSE;
	self->was_in_town = FALSE;
	self->was_region = -1;
	emit_changed(self);
}

gboolean
lf_law_is_enabled(LfLaw *self)
{
	g_return_val_if_fail(LF_IS_LAW(self), FALSE);
	return law_on(self, NULL);
}

/* ------------------------------------------------------------------ */
/* bounties                                                            */
/* ------------------------------------------------------------------ */

gint
lf_law_get_bounty(
	LfLaw *self,
	gint   region
){
	g_return_val_if_fail(LF_IS_LAW(self), 0);
	return valid_region(region) >= 0 ? self->regions[region].bounty : 0;
}

LfCrime
lf_law_get_bounty_crime(
	LfLaw *self,
	gint   region
){
	g_return_val_if_fail(LF_IS_LAW(self), LF_CRIME_NONE);
	return valid_region(region) >= 0 ? self->regions[region].crime : LF_CRIME_NONE;
}

static void
emit_bounty(
	LfLaw       *self,
	gint         region,
	gint         delta,
	const gchar *reason
){
	g_autoptr(LfHookEvent) event = NULL;
	LawRegion *r;

	r = &self->regions[region];
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_BOUNTY_CHANGED);
		lf_hook_event_set_int(event, "region", region);
		lf_hook_event_set_int(event, "bounty", r->bounty);
		lf_hook_event_set_int(event, "delta", delta);
		lf_hook_event_set_string(event, "crime", lf_enum_to_nick(LF_TYPE_CRIME, (gint)r->crime));
		lf_hook_event_set_string(event, "reason", reason != NULL ? reason : "");
		lf_hook_bus_emit(self->hooks, event);
	}
	emit_changed(self);
}

void
lf_law_add_bounty(
	LfLaw       *self,
	gint         region,
	gint         gold,
	LfCrime      crime,
	const gchar *reason
){
	LawRegion *r;

	g_return_if_fail(LF_IS_LAW(self));

	if (valid_region(region) < 0 || gold <= 0)
		return;
	r = &self->regions[region];
	r->bounty = (gint)MIN((gint64)r->bounty + gold, (gint64)G_MAXINT / 2);
	/* the worse crime names the bounty (classic reputation loss) */
	if (crime != LF_CRIME_NONE && lf_enum_to_nick(LF_TYPE_CRIME, (gint)crime) != NULL &&
	    (r->crime == LF_CRIME_NONE ||
	     lf_crime_get_reputation_loss(crime) >= lf_crime_get_reputation_loss(r->crime)))
		r->crime = crime;
	emit_bounty(self, region, gold, reason);
}

void
lf_law_clear_bounty(
	LfLaw       *self,
	gint         region,
	const gchar *reason
){
	LawRegion *r;
	gint before;

	g_return_if_fail(LF_IS_LAW(self));

	if (valid_region(region) < 0)
		return;
	r = &self->regions[region];
	if (r->bounty == 0 && r->crime == LF_CRIME_NONE)
		return;
	before = r->bounty;
	r->bounty = 0;
	r->crime = LF_CRIME_NONE;
	emit_bounty(self, region, -before, reason);
}

gboolean
lf_law_is_known(
	LfLaw *self,
	gint   region
){
	g_return_val_if_fail(LF_IS_LAW(self), FALSE);

	if (valid_region(region) < 0)
		return FALSE;
	return self->regions[region].bounty > 0 || banished_in(self, region) ||
	       legal_of(self, region) < LF_LAW_KNOWN_BELOW;
}

/* ------------------------------------------------------------------ */
/* challenged on sight                                                 */
/* ------------------------------------------------------------------ */

gint
lf_law_get_challenge_fine(
	LfLaw *self,
	gint   region
){
	gint fine;

	g_return_val_if_fail(LF_IS_LAW(self), 0);

	if (valid_region(region) < 0)
		return 0;
	fine = self->regions[region].bounty;
	/* standing.js challengeFine: the conspiracy penalty, whole 40s */
	if (fine <= 0)
		fine = 40 * lf_crime_get_penalty(LF_CRIME_CRIMINAL_CONSPIRACY, MIN(0, legal_of(self, region)));
	return banished_in(self, region) ? fine * 2 : fine;
}

/* a stop may be made now in @region (cooldown and grace) */
static gboolean
challenge_due(
	LfLaw   *self,
	gint     region,
	guint64  now,
	gboolean ignore_cooldown
){
	LawRegion *r;

	if (valid_region(region) < 0 || !lf_law_is_known(self, region))
		return FALSE;
	r = &self->regions[region];
	if (now < r->grace_until)
		return FALSE;
	if (!ignore_cooldown && r->last_challenge != 0 &&
	    now < r->last_challenge + (guint64)LF_LAW_CHALLENGE_COOLDOWN)
		return FALSE;
	return TRUE;
}

gboolean
lf_law_challenge(
	LfLaw        *self,
	LfSession    *session,
	const gchar  *reason,
	GError      **error
){
	g_autoptr(LfHookEvent) event = NULL;
	LfCrimeSystem *crime;
	gint region;

	g_return_val_if_fail(LF_IS_LAW(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!law_on(self, "law-challenge"))
		return refuse(error, "law: challenges are off (law.enabled, law.challenge)");
	if (self->challenged)
		return refuse(error, "law: a challenge waits for its answer");
	crime = lf_session_get_crime(session);
	if (crime != NULL && (lf_crime_system_get_crime(crime) != LF_CRIME_NONE ||
	                      lf_crime_system_is_arrested(crime)))
		return refuse(error, "law: the watch is already after the player");
	region = valid_region(lf_crime_get_player_region(session));
	if (region < 0 || !lf_law_is_known(self, region))
		return refuse(error, "law: the watch here does not know the player");

	self->challenged = TRUE;
	self->challenge_region = region;
	self->challenge_fine = lf_law_get_challenge_fine(self, region);
	self->challenge_since = now_seconds(session);
	self->regions[region].last_challenge = MAX(self->challenge_since, 1);
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_LAW_CHALLENGED);
		lf_hook_event_set_int(event, "region", region);
		lf_hook_event_set_int(event, "fine", self->challenge_fine);
		lf_hook_event_set_int(event, "bounty", self->regions[region].bounty);
		lf_hook_event_set_boolean(event, "banished", banished_in(self, region));
		lf_hook_event_set_string(event, "reason", reason != NULL ? reason : "script");
		lf_hook_bus_emit(self->hooks, event);
	}
	g_debug("law: challenged in region %d (%s), fine %d", region,
	        reason != NULL ? reason : "script", self->challenge_fine);
	g_signal_emit(self, signals[SIGNAL_CHALLENGED], 0, region, self->challenge_fine);
	emit_changed(self);
	return TRUE;
}

gboolean
lf_law_get_challenge(
	LfLaw *self,
	gint  *out_region,
	gint  *out_fine
){
	g_return_val_if_fail(LF_IS_LAW(self), FALSE);

	if (out_region != NULL)
		*out_region = self->challenged ? self->challenge_region : -1;
	if (out_fine != NULL)
		*out_fine = self->challenged ? self->challenge_fine : 0;
	return self->challenged;
}

/* the law was answered in @region: a day nobody stops the player */
static void
grant_grace(
	LfLaw     *self,
	LfSession *session,
	gint       region
){
	if (valid_region(region) >= 0)
		self->regions[region].grace_until = now_seconds(session) + (guint64)LF_LAW_GRACE;
}

gboolean
lf_law_answer_challenge(
	LfLaw        *self,
	LfSession    *session,
	LfLawAnswer   answer,
	GError      **error
){
	g_autoptr(LfHookEvent) event = NULL;
	LfCrimeSystem *crime;
	LfEntity *player;
	gint region;
	gint fine;

	g_return_val_if_fail(LF_IS_LAW(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!self->challenged)
		return refuse(error, "law: no guard is asking");
	if (lf_enum_to_nick(LF_TYPE_LAW_ANSWER, (gint)answer) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: not an answer: %d", (gint)answer);
		return FALSE;
	}
	region = self->challenge_region;
	fine = self->challenge_fine;
	player = player_of(session);
	crime = lf_session_get_crime(session);
	if (answer == LF_LAW_ANSWER_PAY && (player == NULL || lf_entity_get_gold(player) < fine))
		return refuse(error, "You do not have the gold to pay the fine.");
	self->challenged = FALSE;

	switch (answer) {
	case LF_LAW_ANSWER_PAY: {
		gint rep;

		/* the fine pays the debt and mends the name a penance's step,
		 * never past the watch's line (standing.js settleChallenge) */
		lf_entity_set_gold(player, lf_entity_get_gold(player) - fine);
		lf_law_clear_bounty(self, region, "fine");
		rep = legal_of(self, region);
		if (crime != NULL && rep < LF_LAW_KNOWN_BELOW)
			lf_crime_system_change_legal_reputation(crime, region,
				MIN(LF_LAW_PENANCE_POINTS, LF_LAW_KNOWN_BELOW - rep), "fine");
		grant_grace(self, session, region);
		{
			g_autofree gchar *text = NULL;

			text = g_strdup_printf("You pay the watch %d gold.", fine);
			post(session, text);
		}
		break;
	}
	case LF_LAW_ANSWER_SURRENDER: {
		g_autoptr(GError) local = NULL;
		LfCrime charge;

		charge = self->regions[region].crime != LF_CRIME_NONE
		         ? self->regions[region].crime : LF_CRIME_CRIMINAL_CONSPIRACY;
		if (crime != NULL) {
			lf_crime_system_charge(crime, session, charge, region);
			if (!lf_crime_system_arrest(crime, session, &local) && local != NULL)
				g_debug("law: surrender: %s", local->message);
		}
		break;
	}
	case LF_LAW_ANSWER_RESIST:
	default:
		post(session, "The watch will not be refused.");
		if (crime != NULL)
			lf_crime_system_commit(crime, session, LF_CRIME_CRIMINAL_CONSPIRACY, TRUE);
		break;
	}

	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_LAW_ANSWERED);
		lf_hook_event_set_string(event, "answer", lf_enum_to_nick(LF_TYPE_LAW_ANSWER, (gint)answer));
		lf_hook_event_set_int(event, "region", region);
		lf_hook_event_set_int(event, "fine", fine);
		lf_hook_bus_emit(self->hooks, event);
	}
	emit_changed(self);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* community service                                                   */
/* ------------------------------------------------------------------ */

static void
emit_service(
	LfLaw       *self,
	const gchar *state
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_COMMUNITY_SERVICE);
		lf_hook_event_set_int(event, "region", self->service_region);
		lf_hook_event_set_string(event, "state", state);
		lf_hook_event_set_double(event, "hours", MAX(self->service_hours, 0.0));
		lf_hook_bus_emit(self->hooks, event);
	}
	emit_changed(self);
}

gboolean
lf_law_offers_service(
	LfLaw            *self,
	const LfSentence *sentence
){
	g_return_val_if_fail(LF_IS_LAW(self), FALSE);

	return sentence != NULL && law_on(self, "law-community-service") && !self->serving &&
	       sentence->punishment == LF_PUNISHMENT_PRISON && sentence->days > 0 &&
	       valid_region(sentence->region) >= 0;
}

gboolean
lf_law_serve_by_service(
	LfLaw             *self,
	LfSession         *session,
	const LfSentence  *sentence,
	GError           **error
){
	LfSentence rest;
	guint64 now;

	g_return_val_if_fail(LF_IS_LAW(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_law_offers_service(self, sentence))
		return refuse(error, "law: the court offers no community service for this sentence");

	/* the court applies the rest: the fine, the release, the debt paid */
	rest = *sentence;
	rest.days = 0;
	rest.punishment = rest.fine > 0 ? LF_PUNISHMENT_FINE : LF_PUNISHMENT_NONE;
	if (!lf_court_apply(session, &rest, error))
		return FALSE;

	now = now_seconds(session);
	self->serving = TRUE;
	self->service_region = sentence->region;
	self->service_crime = sentence->crime;
	self->service_days = sentence->days;
	self->service_hours = (gdouble)(sentence->days * LF_LAW_SERVICE_HOURS_PER_DAY);
	self->service_deadline = now + (guint64)sentence->days * 2u * 86400u;
	{
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("You are to work %d hours for %s within %d days.",
		                       sentence->days * LF_LAW_SERVICE_HOURS_PER_DAY,
		                       region_name(sentence->region), sentence->days * 2);
		post(session, text);
	}
	emit_service(self, "started");
	return TRUE;
}

gboolean
lf_law_get_service(
	LfLaw   *self,
	gint    *out_region,
	gdouble *out_hours_left,
	gdouble *out_days_left
){
	guint64 now;

	g_return_val_if_fail(LF_IS_LAW(self), FALSE);

	now = now_seconds(self->session);
	if (out_region != NULL)
		*out_region = self->serving ? self->service_region : -1;
	if (out_hours_left != NULL)
		*out_hours_left = self->serving ? MAX(self->service_hours, 0.0) : 0.0;
	if (out_days_left != NULL)
		*out_days_left = self->serving && self->service_deadline > now
		                 ? (gdouble)(self->service_deadline - now) / SECONDS_PER_DAY : 0.0;
	return self->serving;
}

/* the service's hours pass while the player stays in its region */
static void
follow_service(
	LfLaw     *self,
	LfSession *session,
	guint64    now,
	guint64    passed
){
	LfCrimeSystem *crime;

	if (!self->serving)
		return;
	if (passed > 0 && lf_crime_get_player_region(session) == self->service_region)
		self->service_hours -= (gdouble)passed / SECONDS_PER_HOUR;
	crime = lf_session_get_crime(session);
	if (self->service_hours <= 0.0) {
		self->serving = FALSE;
		self->service_hours = 0.0;
		if (crime != NULL)
			lf_crime_system_change_legal_reputation(crime, self->service_region,
			                                        self->service_days, "service");
		post(session, "Your community service is done.");
		emit_service(self, "done");
		return;
	}
	if (now >= self->service_deadline) {
		gint gold;

		/* the debt comes back: the prison days' share of the penalty */
		self->serving = FALSE;
		gold = MAX(40, 40 * ((self->service_days * 2 + 2) / 3));
		lf_law_add_bounty(self, self->service_region, gold, self->service_crime, "service");
		post(session, "You did not finish your community service. The watch wants you again.");
		emit_service(self, "failed");
	}
}

/* ------------------------------------------------------------------ */
/* banishment and pardons                                              */
/* ------------------------------------------------------------------ */

static void
emit_banishment(
	LfLaw       *self,
	gint         region,
	gboolean     banished,
	gdouble      days,
	const gchar *reason
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_BANISHMENT_CHANGED);
		lf_hook_event_set_int(event, "region", region);
		lf_hook_event_set_boolean(event, "banished", banished);
		lf_hook_event_set_double(event, "days", days);
		lf_hook_event_set_string(event, "reason", reason != NULL ? reason : "");
		lf_hook_bus_emit(self->hooks, event);
	}
	emit_changed(self);
}

gdouble
lf_law_get_banishment_days(
	LfLaw *self,
	gint   region
){
	guint64 now;
	guint64 until;

	g_return_val_if_fail(LF_IS_LAW(self), 0.0);

	if (!banished_in(self, region))
		return 0.0;
	until = self->regions[region].banished_until;
	if (until == 0)
		return -1.0;
	now = now_seconds(self->session);
	return until > now ? (gdouble)(until - now) / SECONDS_PER_DAY : 0.0;
}

void
lf_law_banish(
	LfLaw       *self,
	gint         region,
	gdouble      days,
	const gchar *reason
){
	LfCrimeSystem *crime;
	guint64 now;

	g_return_if_fail(LF_IS_LAW(self));

	if (valid_region(region) < 0 || !isfinite(days) || days < 0.0)
		return;
	crime = crime_of(self);
	if (crime != NULL)
		lf_crime_system_set_banished(crime, region, TRUE);
	now = now_seconds(self->session);
	self->regions[region].banished_until = days > 0.0
		? now + (guint64)(days * SECONDS_PER_DAY) : 0;
	emit_banishment(self, region, TRUE, days, reason);
}

/* lifts a banishment (the term ran out, a pardon) */
static void
lift_banishment(
	LfLaw       *self,
	gint         region,
	const gchar *reason
){
	LfCrimeSystem *crime;

	crime = crime_of(self);
	if (crime != NULL)
		lf_crime_system_set_banished(crime, region, FALSE);
	self->regions[region].banished_until = 0;
	emit_banishment(self, region, FALSE, 0.0, reason);
}

gboolean
lf_law_pardon(
	LfLaw       *self,
	gint         region,
	const gchar *reason
){
	g_return_val_if_fail(LF_IS_LAW(self), FALSE);

	if (!banished_in(self, region))
		return FALSE;
	lift_banishment(self, region, reason != NULL ? reason : "pardon");
	lf_law_clear_bounty(self, region, "pardon");
	grant_grace(self, self->session, region);
	{
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("You are pardoned: %s lifts your banishment.", region_name(region));
		post(self->session, text);
	}
	return TRUE;
}

gint
lf_law_get_pardon_price(
	LfLaw *self,
	gint   region
){
	g_return_val_if_fail(LF_IS_LAW(self), 0);

	if (valid_region(region) < 0)
		return 0;
	return LF_LAW_PARDON_PRICE * (self->regions[region].pardons + 1);
}

gboolean
lf_law_buy_pardon(
	LfLaw      *self,
	LfSession  *session,
	gint        region,
	GError    **error
){
	LfEntity *player;
	LfLawVenue venue;
	gint price;

	g_return_val_if_fail(LF_IS_LAW(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!law_on(self, NULL))
		return refuse(error, "law: pardons need law.enabled");
	venue = lf_law_get_venue(self, session);
	if (venue != LF_LAW_VENUE_TEMPLE && venue != LF_LAW_VENUE_PALACE &&
	    !config_bool(self, "law-services-anywhere"))
		return refuse(error, "Pardons are granted in temples and palaces.");
	if (valid_region(region) < 0 || !banished_in(self, region))
		return refuse(error, "You are not banished from there.");
	player = player_of(session);
	price = lf_law_get_pardon_price(self, region);
	if (player == NULL || lf_entity_get_gold(player) < price)
		return refuse(error, "You do not have the gold for a pardon.");
	lf_entity_set_gold(player, lf_entity_get_gold(player) - price);
	self->regions[region].pardons++;
	lf_law_pardon(self, region, "pardon");
	return TRUE;
}

/* the court's banishment gets its term; a classic one gets it on first sight */
static void
follow_banishments(
	LfLaw     *self,
	LfSession *session,
	guint64    now
){
	gint days;
	gint region;

	days = config_int(self, "law-banish-days");
	for (region = 0; region < LF_REGION_COUNT; region++) {
		LawRegion *r;

		r = &self->regions[region];
		if (!banished_in(self, region)) {
			r->banished_until = 0;
			continue;
		}
		if (r->banished_until == 0) {
			/* standing.js isBanished: a banishment from before the law
			 * (or its option) is given its term from the first look */
			if (days > 0)
				r->banished_until = now + (guint64)days * 86400u;
			continue;
		}
		if (now >= r->banished_until) {
			g_autofree gchar *text = NULL;

			lift_banishment(self, region, "expired");
			text = g_strdup_printf("Your banishment from %s is over.", region_name(region));
			post(session, text);
		}
	}
}

/* ------------------------------------------------------------------ */
/* penance                                                             */
/* ------------------------------------------------------------------ */

gint
lf_law_get_penance_price(
	LfLaw *self,
	gint   region
){
	g_return_val_if_fail(LF_IS_LAW(self), 0);

	if (valid_region(region) < 0)
		return 0;
	return LF_LAW_PENANCE_PRICE * (self->regions[region].penances + 1);
}

gboolean
lf_law_do_penance(
	LfLaw         *self,
	LfSession     *session,
	gint           region,
	LfLawPenance   kind,
	GError       **error
){
	g_autoptr(LfHookEvent) event = NULL;
	LfCrimeSystem *crime;
	LfEntity *player;
	LawRegion *r;
	guint64 now;
	gint price;
	gint rep;
	gint points;

	g_return_val_if_fail(LF_IS_LAW(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!law_on(self, NULL))
		return refuse(error, "law: penance needs law.enabled");
	if (lf_enum_to_nick(LF_TYPE_LAW_PENANCE, (gint)kind) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: not a penance: %d", (gint)kind);
		return FALSE;
	}
	if (lf_law_get_venue(self, session) != LF_LAW_VENUE_TEMPLE &&
	    !config_bool(self, "law-services-anywhere"))
		return refuse(error, "Penance is done in a temple.");
	if (valid_region(region) < 0)
		return refuse(error, "law: not a region");
	r = &self->regions[region];
	rep = legal_of(self, region);
	if (rep >= 0 && r->bounty == 0)
		return refuse(error, "You have nothing to atone for there.");
	player = player_of(session);
	now = now_seconds(session);
	price = 0;
	if (kind == LF_LAW_PENANCE_GOLD) {
		price = lf_law_get_penance_price(self, region);
		if (player == NULL || lf_entity_get_gold(player) < price)
			return refuse(error, "You do not have the gold for the offering.");
		lf_entity_set_gold(player, lf_entity_get_gold(player) - price);
		r->penances++;
	} else {
		if (r->last_deed != 0 && now < r->last_deed + 86400u)
			return refuse(error, "You have served the temple today already.");
		lf_world_time_raise_time(lf_session_get_world_time(session), (gdouble)DEED_SECONDS);
		now = now_seconds(session);
		r->last_deed = MAX(now, 1);
	}

	/* the name toward 0, the debt halved */
	points = rep < 0 ? MIN(LF_LAW_PENANCE_POINTS, -rep) : 0;
	crime = lf_session_get_crime(session);
	if (points > 0 && crime != NULL)
		lf_crime_system_change_legal_reputation(crime, region, points, "penance");
	if (r->bounty > 0) {
		gint half;

		half = r->bounty / 2;
		r->bounty -= half;
		if (r->bounty <= 0) {
			r->bounty = 0;
			r->crime = LF_CRIME_NONE;
		}
		emit_bounty(self, region, -half, "penance");
	}
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_PENANCE_DONE);
		lf_hook_event_set_int(event, "region", region);
		lf_hook_event_set_string(event, "kind", lf_enum_to_nick(LF_TYPE_LAW_PENANCE, (gint)kind));
		lf_hook_event_set_int(event, "price", price);
		lf_hook_event_set_int(event, "points", points);
		lf_hook_bus_emit(self->hooks, event);
	}
	post(session, "Your penance is accepted.");
	emit_changed(self);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* venues                                                              */
/* ------------------------------------------------------------------ */

LfLawVenue
lf_law_venue_for_building(
	gint         building_type,
	gint         quality,
	LfGuildKind  guild
){
	switch (building_type) {
	case LF_BUILDING_TYPE_TEMPLE:
		return LF_LAW_VENUE_TEMPLE;
	case LF_BUILDING_TYPE_PALACE:
		return LF_LAW_VENUE_PALACE;
	case LF_BUILDING_TYPE_GUILD_HALL:
		return guild == LF_GUILD_KIND_THIEVES_GUILD ? LF_LAW_VENUE_FENCE : LF_LAW_VENUE_NONE;
	case LF_BUILDING_TYPE_TAVERN:
		return quality <= LF_LAW_FENCE_TAVERN_QUALITY ? LF_LAW_VENUE_FENCE : LF_LAW_VENUE_NONE;
	default:
		return guild == LF_GUILD_KIND_TEMPLE ? LF_LAW_VENUE_TEMPLE : LF_LAW_VENUE_NONE;
	}
}

/* the building the player is in, NULL outside */
static const LfBuildingInfo *
current_building(LfSession *session)
{
	LfBuildingDirectory *buildings;
	LfBuildingKey key;
	LfWorld *world;

	world = lf_session_get_world(session);
	if (world == NULL || !lf_world_get_interior(world, &key, NULL))
		return NULL;
	buildings = lf_session_get_buildings(session);
	if (buildings == NULL)
		return NULL;
	return lf_building_directory_lookup(buildings,
		lf_building_directory_make_key(key.block_x, key.block_y, key.record));
}

LfLawVenue
lf_law_get_venue(
	LfLaw     *self,
	LfSession *session
){
	const LfBuildingInfo *info;
	LfGuildManager *guilds;
	LfGuildKind kind;

	g_return_val_if_fail(LF_IS_LAW(self), LF_LAW_VENUE_NONE);
	g_return_val_if_fail(LF_IS_SESSION(session), LF_LAW_VENUE_NONE);

	info = current_building(session);
	if (info == NULL)
		return LF_LAW_VENUE_NONE;
	guilds = lf_session_get_guilds(session);
	kind = guilds != NULL && info->faction_id > 0
	       ? lf_guild_manager_get_guild_kind(guilds, info->faction_id) : LF_GUILD_KIND_NONE;
	return lf_law_venue_for_building((gint)info->building_type, info->quality, kind);
}

/* ------------------------------------------------------------------ */
/* guild probation                                                     */
/* ------------------------------------------------------------------ */

gboolean
lf_law_guild_forbids(
	LfGuildKind guild,
	LfCrime     crime
){
	switch (guild) {
	case LF_GUILD_KIND_FIGHTERS_GUILD:
	case LF_GUILD_KIND_MAGES_GUILD:
		return crime == LF_CRIME_MURDER || crime == LF_CRIME_HIGH_TREASON ||
		       crime == LF_CRIME_TREASON;
	case LF_GUILD_KIND_TEMPLE:
		return crime == LF_CRIME_MURDER || crime == LF_CRIME_HIGH_TREASON ||
		       crime == LF_CRIME_TREASON || crime == LF_CRIME_ASSAULT ||
		       crime == LF_CRIME_THEFT || crime == LF_CRIME_PICKPOCKETING ||
		       crime == LF_CRIME_BREAKING_AND_ENTERING;
	case LF_GUILD_KIND_KNIGHTLY_ORDER:
		return crime != LF_CRIME_NONE && crime != LF_CRIME_VAGRANCY &&
		       crime != LF_CRIME_TRESPASSING &&
		       crime != LF_CRIME_ATTEMPTED_BREAKING_AND_ENTERING &&
		       crime != LF_CRIME_LOAN_DEFAULT;
	case LF_GUILD_KIND_THIEVES_GUILD:
	case LF_GUILD_KIND_DARK_BROTHERHOOD:
	case LF_GUILD_KIND_WITCHES_COVEN:
	case LF_GUILD_KIND_NONE:
	default:
		return FALSE;
	}
}

gdouble
lf_law_get_probation(
	LfLaw *self,
	gint   faction_id
){
	guint64 *end;
	guint64 now;

	g_return_val_if_fail(LF_IS_LAW(self), 0.0);

	end = (guint64 *)g_hash_table_lookup(self->probation, GINT_TO_POINTER(faction_id));
	if (end == NULL)
		return 0.0;
	now = now_seconds(self->session);
	/* a probation whose end has come but not been ticked still counts */
	return *end > now ? (gdouble)(*end - now) / SECONDS_PER_DAY : 1.0 / SECONDS_PER_DAY;
}

static gint
compare_ints(
	gconstpointer a,
	gconstpointer b
){
	return *(const gint *)a - *(const gint *)b;
}

GArray *
lf_law_get_probations(LfLaw *self)
{
	GHashTableIter iter;
	gpointer key;
	GArray *out;

	g_return_val_if_fail(LF_IS_LAW(self), NULL);

	out = g_array_new(FALSE, FALSE, sizeof(gint));
	g_hash_table_iter_init(&iter, self->probation);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		gint id;

		id = GPOINTER_TO_INT(key);
		g_array_append_val(out, id);
	}
	g_array_sort(out, compare_ints);
	return out;
}

static void
emit_probation(
	LfLaw       *self,
	LfGuild     *guild,
	gint         faction_id,
	const gchar *state,
	gdouble      days,
	const gchar *reason
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_GUILD_PROBATION);
		lf_hook_event_set_int(event, "faction", faction_id);
		lf_hook_event_set_string(event, "guild", guild != NULL
			? lf_enum_to_nick(LF_TYPE_GUILD_KIND, (gint)lf_guild_get_kind(guild)) : "none");
		lf_hook_event_set_string(event, "state", state);
		lf_hook_event_set_double(event, "days", days);
		lf_hook_event_set_string(event, "reason", reason != NULL ? reason : "");
		lf_hook_bus_emit(self->hooks, event);
	}
	emit_changed(self);
}

/* the guild's membership ends on the law's word */
static void
expel(
	LfLaw       *self,
	LfSession   *session,
	LfGuild     *guild,
	gint         faction_id,
	const gchar *reason
){
	LfGuildManager *guilds;

	g_hash_table_remove(self->probation, GINT_TO_POINTER(faction_id));
	guilds = lf_session_get_guilds(session);
	if (guilds != NULL)
		lf_guild_manager_leave(guilds, faction_id, TRUE);
	post(session, "You have been expelled from the guild.");
	emit_probation(self, guild, faction_id, "expelled", 0.0, reason);
}

/* @faction_id's guild, when the player is a member of one that keeps rules */
static LfGuild *
member_guild(
	LfSession *session,
	gint       faction_id
){
	LfGuildManager *guilds;
	LfGuild *guild;

	guilds = session != NULL ? lf_session_get_guilds(session) : NULL;
	guild = guilds != NULL ? lf_guild_manager_get_guild(guilds, faction_id) : NULL;
	if (guild == NULL || !lf_guild_is_member(guild) || lf_guild_never_expels(guild))
		return NULL;
	return guild;
}

gboolean
lf_law_breach_guild(
	LfLaw       *self,
	LfSession   *session,
	gint         faction_id,
	const gchar *reason
){
	LfFactionTable *factions;
	LfGuild *guild;
	guint64 *end;
	gint days;

	g_return_val_if_fail(LF_IS_LAW(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	if (!law_on(self, "law-guild-probation"))
		return FALSE;
	guild = member_guild(session, faction_id);
	if (guild == NULL)
		return FALSE;
	factions = lf_session_get_factions(session);
	if (factions != NULL)
		lf_faction_table_change_reputation(factions, faction_id, -BREACH_REPUTATION, FALSE,
		                                   "guild-breach");
	if (g_hash_table_contains(self->probation, GINT_TO_POINTER(faction_id))) {
		expel(self, session, guild, faction_id, reason);
		return TRUE;
	}
	days = MAX(config_int(self, "law-probation-days"), 1);
	end = g_new(guint64, 1);
	*end = now_seconds(session) + (guint64)days * 86400u;
	g_hash_table_replace(self->probation, GINT_TO_POINTER(faction_id), end);
	{
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("The guild puts you on probation for %d days.", days);
		post(session, text);
	}
	emit_probation(self, guild, faction_id, "started", (gdouble)days, reason);
	return TRUE;
}

/* probations that ended: the rank decides */
static void
follow_probations(
	LfLaw     *self,
	LfSession *session,
	guint64    now
){
	g_autoptr(GArray) ended = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	ended = g_array_new(FALSE, FALSE, sizeof(gint));
	g_hash_table_iter_init(&iter, self->probation);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		gint id;

		if (*(guint64 *)value > now)
			continue;
		id = GPOINTER_TO_INT(key);
		g_array_append_val(ended, id);
	}
	for (i = 0; i < ended->len; i++) {
		LfFactionTable *factions;
		LfGuild *guild;
		gint id;
		gint rank;

		id = g_array_index(ended, gint, i);
		guild = member_guild(session, id);
		if (guild == NULL) {
			/* left or expelled meanwhile */
			g_hash_table_remove(self->probation, GINT_TO_POINTER(id));
			emit_changed(self);
			continue;
		}
		factions = lf_session_get_factions(session);
		rank = lf_guild_calculate_rank(guild, player_of(session),
			factions != NULL ? lf_faction_table_get_reputation(factions, id) : 0);
		if (rank < 0) {
			expel(self, session, guild, id, "probation");
			continue;
		}
		g_hash_table_remove(self->probation, GINT_TO_POINTER(id));
		post(session, "Your probation with the guild is over.");
		emit_probation(self, guild, id, "cleared", 0.0, "probation");
	}
}

/* ------------------------------------------------------------------ */
/* stolen goods and fences                                             */
/* ------------------------------------------------------------------ */

gboolean
lf_law_is_stolen(
	LfLaw  *self,
	LfItem *item
){
	guint64 uid;

	g_return_val_if_fail(LF_IS_LAW(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	uid = lf_item_get_uid(item);
	return g_hash_table_contains(self->stolen, &uid);
}

void
lf_law_mark_stolen(
	LfLaw  *self,
	LfItem *item,
	gint    region
){
	guint64 *uid;

	g_return_if_fail(LF_IS_LAW(self));
	g_return_if_fail(LF_IS_ITEM(item));

	uid = g_new(guint64, 1);
	*uid = lf_item_get_uid(item);
	g_hash_table_replace(self->stolen, uid, GINT_TO_POINTER(valid_region(region)));
	emit_changed(self);
}

void
lf_law_clear_stolen(
	LfLaw  *self,
	LfItem *item
){
	guint64 uid;

	g_return_if_fail(LF_IS_LAW(self));
	g_return_if_fail(LF_IS_ITEM(item));

	uid = lf_item_get_uid(item);
	if (g_hash_table_remove(self->stolen, &uid))
		emit_changed(self);
}

guint
lf_law_get_stolen_count(LfLaw *self)
{
	g_return_val_if_fail(LF_IS_LAW(self), 0);
	return g_hash_table_size(self->stolen);
}

void
lf_law_note_taken(
	LfSession        *session,
	LfItem           *item,
	LfItemCollection *into
){
	LfLaw *self;
	guint count;
	guint i;

	g_return_if_fail(LF_IS_SESSION(session));
	g_return_if_fail(LF_IS_ITEM(item));

	self = lf_law_get_for_session(session);
	if (self == NULL || into == NULL || !law_on(self, "law-stolen-goods"))
		return;
	if (lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY)
		return;
	if (lf_item_collection_contains(into, item)) {
		lf_law_mark_stolen(self, item, lf_crime_get_player_region(session));
		return;
	}
	/* it merged: the first stack it stacks with holds it (the
	 * collection's own rule), and the stack is marked */
	count = lf_item_collection_get_count(into);
	for (i = 0; i < count; i++) {
		LfItem *stack;

		stack = lf_item_collection_get_item(into, i);
		if (stack != NULL && lf_item_is_stackable_with(stack, item)) {
			lf_law_mark_stolen(self, stack, lf_crime_get_player_region(session));
			return;
		}
	}
}

gboolean
lf_law_check_sale(
	LfSession  *session,
	GPtrArray  *items,
	GError    **error
){
	LfRandom *random;
	LfLaw *self;
	gboolean stolen;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(items != NULL, FALSE);

	self = lf_law_get_for_session(session);
	if (self == NULL || !law_on(self, "law-stolen-goods"))
		return TRUE;
	stolen = FALSE;
	for (i = 0; i < items->len && !stolen; i++)
		stolen = lf_law_is_stolen(self, LF_ITEM(g_ptr_array_index(items, i)));
	if (!stolen)
		return TRUE;
	random = lf_session_get_random(session);
	if (random != NULL && lf_random_success_roll(random, config_int(self, "law-report-chance"))) {
		LfCrimeSystem *crime;

		post(session, "The merchant calls the watch on you.");
		crime = lf_session_get_crime(session);
		if (crime != NULL)
			lf_crime_system_commit(crime, session, LF_CRIME_THEFT, TRUE);
	}
	return refuse(error, "The merchant will not touch stolen goods.");
}

gint
lf_law_get_fence_price(
	LfLaw     *self,
	LfSession *session,
	LfItem    *item
){
	const LfBuildingInfo *info;
	gint quality;
	gint price;

	g_return_val_if_fail(LF_IS_LAW(self), 0);
	g_return_val_if_fail(LF_IS_SESSION(session), 0);
	g_return_val_if_fail(LF_IS_ITEM(item), 0);

	info = current_building(session);
	quality = info != NULL && info->quality > 0 ? info->quality : 10;
	price = lf_trade_get_price(session, item, LF_TRADE_MODE_SELL, quality, 0);
	return MAX(0, (gint)(((gint64)price * config_int(self, "law-fence-rate")) / 100));
}

gboolean
lf_law_fence(
	LfLaw      *self,
	LfSession  *session,
	GPtrArray  *items,
	gint       *out_gold,
	GError    **error
){
	g_autoptr(GPtrArray) held = NULL;
	LfEntity *player;
	gint total;
	guint i;

	g_return_val_if_fail(LF_IS_LAW(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(items != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (out_gold != NULL)
		*out_gold = 0;
	if (!law_on(self, "law-stolen-goods"))
		return refuse(error, "law: fences need law.enabled and law.stolen-goods");
	if (lf_law_get_venue(self, session) != LF_LAW_VENUE_FENCE &&
	    !config_bool(self, "law-services-anywhere"))
		return refuse(error, "There is no fence here.");
	player = player_of(session);
	if (player == NULL)
		return refuse(error, "law: there is no player");
	if (items->len == 0)
		return refuse(error, "Nothing was chosen.");
	for (i = 0; i < items->len; i++) {
		LfItem *item;

		item = LF_ITEM(g_ptr_array_index(items, i));
		if (!carried_loose(player, item))
			return refuse(error, "You can only fence what you carry and do not wear.");
		if (!lf_law_is_stolen(self, item))
			return refuse(error, "The fence only buys stolen goods.");
	}

	/* everything checked: the prices first, then the goods go */
	held = g_ptr_array_new_with_free_func(g_object_unref);
	total = 0;
	for (i = 0; i < items->len; i++) {
		g_autoptr(LfHookEvent) event = NULL;
		LfItem *item;
		gint price;

		item = LF_ITEM(g_ptr_array_index(items, i));
		price = lf_law_get_fence_price(self, session, item);
		total += price;
		g_ptr_array_add(held, g_object_ref(item));
		if (self->hooks != NULL) {
			g_autofree gchar *item_name = lf_item_get_name(item);   /* (transfer full) */

			event = lf_hook_event_new(LF_HOOK_ITEM_FENCED);
			lf_hook_event_set_subject(event, G_OBJECT(item));
			lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
			lf_hook_event_set_string(event, "name", item_name);
			lf_hook_event_set_int(event, "price", price);
			lf_hook_bus_emit(self->hooks, event);
		}
	}
	for (i = 0; i < held->len; i++) {
		LfItem *item;
		gint paid;

		item = LF_ITEM(g_ptr_array_index(held, i));
		paid = lf_law_get_fence_price(self, session, item);
		lf_law_clear_stolen(self, item);
		lf_item_collection_remove(lf_entity_get_items(player), item);
		/* gaps (G10): the fence keeps what it bought, for sale (the oldest goes) */
		g_ptr_array_add(self->stock, g_object_ref(item));
		g_array_append_val(self->stock_paid, paid);
		while (self->stock->len > LF_LAW_FENCE_STOCK) {
			g_ptr_array_remove_index(self->stock, 0);
			g_array_remove_index(self->stock_paid, 0);
		}
	}
	lf_entity_set_gold(player, lf_entity_get_gold(player) + total);
	{
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("The fence pays you %d gold.", total);
		post(session, text);
	}
	if (out_gold != NULL)
		*out_gold = total;
	emit_changed(self);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* the fence's stock (gaps, G10)                                        */
/* ------------------------------------------------------------------ */

guint
lf_law_get_fence_stock_count(LfLaw *self)
{
	guint n;

	g_return_val_if_fail(LF_IS_LAW(self), 0);
	n = self->stock->len;
	if (lf_thief_gear_option_on(self->session))
		n += LF_THIEF_GEAR_COUNT;
	return n;
}

LfItem *
lf_law_get_fence_stock_item(
	LfLaw *self,
	guint  index
){
	g_return_val_if_fail(LF_IS_LAW(self), NULL);
	if (index < self->stock->len)
		return LF_ITEM(g_ptr_array_index(self->stock, index));
	if (lf_thief_gear_option_on(self->session) &&
	    index < self->stock->len + LF_THIEF_GEAR_COUNT)
		return gear_item(self, index - self->stock->len);
	return NULL;
}

gint
lf_law_get_fence_stock_price(
	LfLaw *self,
	guint  index
){
	gint markup;
	gint paid;

	g_return_val_if_fail(LF_IS_LAW(self), -1);
	if (lf_thief_gear_option_on(self->session) &&
	    index >= self->stock->len &&
	    index < self->stock->len + LF_THIEF_GEAR_COUNT)
		return lf_thief_gear_price((LfThiefGearKind)(index - self->stock->len));
	if (index >= self->stock->len)
		return -1;
	markup = 200;
	if (self->config != NULL)
		g_object_get(self->config, "law-fence-markup", &markup, NULL);
	paid = g_array_index(self->stock_paid, gint, index);
	return MAX(1, (gint)(((gint64)paid * markup + 99) / 100));
}

gboolean
lf_law_buy_fenced(
	LfLaw      *self,
	LfSession  *session,
	guint       index,
	GError    **error
){
	g_autoptr(LfItem) item = NULL;
	LfEntity *player;
	LfItem *held;
	gint price;
	gint region;

	g_return_val_if_fail(LF_IS_LAW(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* tools are not stolen goods, so they sell with stolen-goods off */
	if (lf_thief_gear_option_on(self->session) &&
	    index >= self->stock->len &&
	    index < self->stock->len + LF_THIEF_GEAR_COUNT) {
		LfThiefGearKind kind;
		g_autoptr(LfItem) fresh = NULL;
		g_autoptr(GError) made = NULL;

		kind = (LfThiefGearKind)(index - self->stock->len);
		if (lf_law_get_venue(self, session) != LF_LAW_VENUE_FENCE &&
		    !config_bool(self, "law-services-anywhere"))
			return refuse(error, "There is no fence here.");
		price = lf_thief_gear_price(kind);
		player = player_of(session);
		if (player == NULL || lf_entity_get_gold(player) < price)
			return refuse(error, "You do not have the gold for that.");
		if (lf_entity_get_items(player) == NULL)
			return refuse(error, "You cannot carry that.");
		fresh = lf_thief_gear_make(kind, &made);
		if (fresh == NULL)
			return refuse(error, "The fence has nothing like that.");
		lf_entity_set_gold(player, lf_entity_get_gold(player) - price);
		lf_item_collection_add(lf_entity_get_items(player), fresh);
		{
			g_autofree gchar *name = NULL;
			g_autofree gchar *text = NULL;

			name = lf_item_get_name(fresh);
			text = g_strdup_printf("You buy %s from the fence for %d gold.", name, price);
			post(session, text);
		}
		emit_changed(self);
		return TRUE;
	}

	if (!law_on(self, "law-stolen-goods"))
		return refuse(error, "law: fences need law.enabled and law.stolen-goods");
	if (lf_law_get_venue(self, session) != LF_LAW_VENUE_FENCE && !config_bool(self, "law-services-anywhere"))
		return refuse(error, "There is no fence here.");
	if (index >= self->stock->len)
		return refuse(error, "The fence has nothing like that.");
	player = player_of(session);
	price = lf_law_get_fence_stock_price(self, index);
	if (player == NULL || lf_entity_get_gold(player) < price)
		return refuse(error, "You do not have the gold for that.");
	if (lf_entity_get_items(player) == NULL)
		return refuse(error, "You cannot carry that.");
	item = (LfItem *)g_object_ref(g_ptr_array_index(self->stock, index));
	g_ptr_array_remove_index(self->stock, index);
	g_array_remove_index(self->stock_paid, index);
	lf_entity_set_gold(player, lf_entity_get_gold(player) - price);
	held = lf_item_collection_add(lf_entity_get_items(player), item);
	/* fenced goods are still somebody's: marked stolen where they were bought */
	region = lf_crime_get_player_region(session);
	lf_law_mark_stolen(self, held != NULL ? held : item, region >= 0 ? region : 0);
	{
		g_autofree gchar *name = lf_item_get_name(item);
		g_autofree gchar *text = g_strdup_printf("You buy %s from the fence for %d gold.", name, price);

		post(session, text);
	}
	emit_changed(self);
	return TRUE;
}

guint
lf_law_confiscate(
	LfLaw     *self,
	LfSession *session
){
	g_autoptr(GPtrArray) taken = NULL;
	LfItemCollection *items;
	LfEntity *player;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_LAW(self), 0);
	g_return_val_if_fail(LF_IS_SESSION(session), 0);

	player = player_of(session);
	if (player == NULL)
		return 0;
	items = lf_entity_get_items(player);
	taken = g_ptr_array_new_with_free_func(g_object_unref);
	count = lf_item_collection_get_count(items);
	for (i = 0; i < count; i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (item != NULL && lf_law_is_stolen(self, item) && carried_loose(player, item))
			g_ptr_array_add(taken, g_object_ref(item));
	}
	for (i = 0; i < taken->len; i++) {
		LfItem *item;

		item = LF_ITEM(g_ptr_array_index(taken, i));
		lf_law_clear_stolen(self, item);
		lf_item_collection_remove(items, item);
	}
	if (taken->len > 0) {
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("The guards take the stolen goods you carried (%u).", taken->len);
		post(session, text);
		emit_changed(self);
	}
	return taken->len;
}

/* ------------------------------------------------------------------ */
/* the page                                                            */
/* ------------------------------------------------------------------ */

/* the region is worth a section of the page */
static gboolean
has_dealings(
	LfLaw *self,
	gint   region,
	gint   here
){
	return region == here || self->regions[region].bounty > 0 || banished_in(self, region) ||
	       legal_of(self, region) != 0 || (self->serving && self->service_region == region);
}

gchar **
lf_law_describe(
	LfLaw     *self,
	LfSession *session
){
	static const LfCrime laws[] = {
		LF_CRIME_THEFT, LF_CRIME_PICKPOCKETING, LF_CRIME_BREAKING_AND_ENTERING,
		LF_CRIME_ASSAULT, LF_CRIME_MURDER, LF_CRIME_VAGRANCY
	};
	g_autoptr(GArray) probations = NULL;
	GPtrArray *lines;
	LfGuildManager *guilds;
	gint here;
	gint region;
	gint carried;
	guint i;

	g_return_val_if_fail(LF_IS_LAW(self), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	lines = g_ptr_array_new();
	if (!law_on(self, NULL))
		g_ptr_array_add(lines, g_strdup("The law keeps Daggerfall's ways (law.enabled is off)."));
	here = valid_region(lf_crime_get_player_region(session));

	/* --- the regions: the one the player stands in first --- */
	for (i = 0; i <= LF_REGION_COUNT; i++) {
		g_autoptr(GString) fines = NULL;
		LawRegion *r;
		gint legal;
		gdouble days;
		guint law_index;

		region = i == 0 ? here : (gint)i - 1;
		if (region < 0 || (i > 0 && region == here) || !has_dealings(self, region, here))
			continue;
		r = &self->regions[region];
		legal = legal_of(self, region);
		g_ptr_array_add(lines, g_strdup_printf("%s%s: %s (%d)", region_name(region),
			region == here ? " (here)" : "", lf_crime_get_legal_term(legal), legal));
		/* the fines its law sets at this standing, three to a line */
		for (law_index = 0; law_index < G_N_ELEMENTS(laws); law_index++) {
			if (law_index % 3 == 0)
				fines = g_string_new(law_index == 0 ? "  Laws:" : "       ");
			g_string_append_printf(fines, "%s %s %d", law_index % 3 == 0 ? "" : ",",
			                       lf_crime_get_name(laws[law_index]),
			                       40 * lf_crime_get_penalty(laws[law_index], legal));
			if (law_index % 3 == 2 || law_index + 1 == G_N_ELEMENTS(laws))
				g_ptr_array_add(lines, g_string_free(g_steal_pointer(&fines), FALSE));
		}
		if (r->bounty > 0)
			g_ptr_array_add(lines, g_strdup_printf("  Bounty: %d gold (%s)", r->bounty,
			                                       lf_crime_get_name(r->crime)));
		days = lf_law_get_banishment_days(self, region);
		if (days < 0.0)
			g_ptr_array_add(lines, g_strdup("  Banished for ever"));
		else if (days > 0.0)
			g_ptr_array_add(lines, g_strdup_printf("  Banished: %d more days (pardon %d gold)",
			                                       (gint)ceil(days),
			                                       lf_law_get_pardon_price(self, region)));
		if (legal < 0 || r->bounty > 0)
			g_ptr_array_add(lines, g_strdup_printf("  Penance: %d gold or a deed",
			                                       lf_law_get_penance_price(self, region)));
	}

	/* --- the service --- */
	if (self->serving) {
		gdouble hours;
		gdouble days;

		lf_law_get_service(self, NULL, &hours, &days);
		g_ptr_array_add(lines, g_strdup_printf("Community service in %s: %.1f hours left, %.1f days",
		                                       region_name(self->service_region), hours, days));
	}

	/* --- the guilds --- */
	guilds = lf_session_get_guilds(session);
	probations = lf_law_get_probations(self);
	for (i = 0; i < probations->len; i++) {
		LfGuild *guild;
		gint id;

		id = g_array_index(probations, gint, i);
		guild = guilds != NULL ? lf_guild_manager_get_guild(guilds, id) : NULL;
		g_ptr_array_add(lines, g_strdup_printf("Probation with the %s: %d more days",
			guild != NULL ? lf_enum_to_nick(LF_TYPE_GUILD_KIND, (gint)lf_guild_get_kind(guild))
			              : "guild",
			(gint)ceil(lf_law_get_probation(self, id))));
	}

	/* --- the stolen goods carried --- */
	carried = 0;
	if (player_of(session) != NULL) {
		LfItemCollection *items;
		guint count;

		items = lf_entity_get_items(player_of(session));
		count = lf_item_collection_get_count(items);
		for (i = 0; i < count; i++)
			if (lf_law_is_stolen(self, lf_item_collection_get_item(items, i)))
				carried++;
	}
	if (carried > 0)
		g_ptr_array_add(lines, g_strdup_printf("Stolen goods carried: %d", carried));

	/* --- where the player stands --- */
	switch (lf_law_get_venue(self, session)) {
	case LF_LAW_VENUE_TEMPLE:
		g_ptr_array_add(lines, g_strdup("Here: penance and pardons"));
		break;
	case LF_LAW_VENUE_PALACE:
		g_ptr_array_add(lines, g_strdup("Here: pardons"));
		break;
	case LF_LAW_VENUE_FENCE:
		g_ptr_array_add(lines, g_strdup_printf("Here: a fence (%d%% of a shop's price)",
		                                       config_int(self, "law-fence-rate")));
		break;
	case LF_LAW_VENUE_NONE:
	default:
		break;
	}
	g_ptr_array_add(lines, NULL);
	return (gchar **)g_ptr_array_free(lines, FALSE);
}

/* ------------------------------------------------------------------ */
/* the tick                                                            */
/* ------------------------------------------------------------------ */

/* the watch looks the player over (law.challenge) */
static void
watch_player(
	LfLaw     *self,
	LfSession *session,
	guint64    now,
	guint64    minutes
){
	g_autoptr(GError) error = NULL;
	LfCrimeSystem *crime;
	LfRandom *random;
	gboolean in_town;
	gboolean entered;
	gint region;
	guint64 i;

	crime = lf_session_get_crime(session);
	region = valid_region(lf_crime_get_player_region(session));
	in_town = region >= 0 && lf_crime_is_player_in_town(session, TRUE, TRUE);
	entered = in_town && (!self->was_in_town || self->was_region != region);
	self->was_in_town = in_town;
	self->was_region = region;
	if (!in_town || self->challenged || crime == NULL ||
	    lf_crime_system_get_crime(crime) != LF_CRIME_NONE || lf_crime_system_is_arrested(crime))
		return;

	/* --- a banished player entering a town of the region --- */
	if (entered && banished_in(self, region)) {
		if (!law_on(self, "law-challenge")) {
			post(session, "You are banished from this region!");
			lf_crime_system_commit(crime, session, LF_CRIME_CRIMINAL_CONSPIRACY, TRUE);
			return;
		}
		if (challenge_due(self, region, now, TRUE)) {
			(void)lf_law_challenge(self, session, "entered", &error);
			return;
		}
	}
	if (!law_on(self, "law-challenge") || !challenge_due(self, region, now, FALSE))
		return;

	/* --- a guard who sees the player --- */
	if (lf_crime_system_guard_within(session, CHALLENGE_SIGHT) != NULL) {
		(void)lf_law_challenge(self, session, "seen", &error);
		return;
	}

	/* --- the call of the watch: the classic roll, per game minute --- */
	random = lf_session_get_random(session);
	if (random == NULL || minutes == 0)
		return;
	for (i = 0; i < MIN(minutes, (guint64)MAX_CATCH_UP_MINUTES); i++) {
		gboolean called;

		called = legal_of(self, region) < LF_LAW_KNOWN_BELOW || self->regions[region].bounty > 0
		         ? lf_random_success_roll(random, CALL_CHANCE) : FALSE;
		if (banished_in(self, region) && lf_random_success_roll(random, CALL_CHANCE_BANISHED))
			called = TRUE;
		if (called && lf_crime_system_seen_by_person(session)) {
			(void)lf_law_challenge(self, session, "seen", &error);
			return;
		}
	}
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfLaw *self;
	LfSession *session;
	guint64 now;
	guint64 passed;
	guint64 minute;
	guint64 minutes;
	gboolean first;

	(void)event;
	self = LF_LAW(user_data);
	session = self->session;
	if (session == NULL || !law_on(self, NULL) || lf_session_is_player_dead(session))
		return FALSE;
	now = now_seconds(session);
	first = !self->have_tick || now < self->last_seconds;
	if (first) {
		self->have_tick = TRUE;
		self->last_seconds = now;
		self->last_minute = now / 60u;
		self->was_in_town = FALSE;
		self->was_region = -1;
	}
	passed = now - self->last_seconds;
	self->last_seconds = now;
	minute = now / 60u;
	minutes = minute > self->last_minute ? minute - self->last_minute : 0;
	self->last_minute = minute;

	/* the clocks: terms, probations, the service, an unanswered stop */
	if (first || minutes > 0 || passed > 60) {
		follow_banishments(self, session, now);
		follow_probations(self, session, now);
	}
	follow_service(self, session, now, passed);
	if (self->challenged && now >= self->challenge_since + (guint64)CHALLENGE_TIMEOUT) {
		g_autoptr(GError) error = NULL;

		if (!lf_law_answer_challenge(self, session, LF_LAW_ANSWER_RESIST, &error))
			g_debug("law: the unanswered challenge: %s", error->message);
	}
	watch_player(self, session, now, minutes);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* the crime system's hooks                                            */
/* ------------------------------------------------------------------ */

static gboolean
on_crime_committed(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GArray) memberships = NULL;
	LfGuildManager *guilds;
	const gchar *nick;
	LfLaw *self;
	LfCrime crime;
	gint value;
	gint region;
	guint i;

	self = LF_LAW(user_data);
	if (!law_on(self, NULL) || !lf_hook_event_get_boolean(event, "witnessed", FALSE))
		return FALSE;
	nick = lf_hook_event_get_string(event, "crime");
	if (nick == NULL || !lf_enum_from_nick(LF_TYPE_CRIME, nick, &value))
		return FALSE;
	crime = (LfCrime)value;
	if (crime == LF_CRIME_NONE || crime == LF_CRIME_LOAN_DEFAULT)
		return FALSE;
	region = valid_region((gint)lf_hook_event_get_int(event, "region", -1));

	/* --- the bounty: the court's penalty in gold --- */
	if (region >= 0)
		lf_law_add_bounty(self, region,
			40 * lf_crime_get_penalty(crime, (gint)lf_hook_event_get_int(event, "legal-reputation", 0)),
			crime, "crime");

	/* --- the guilds' rules --- */
	if (self->session == NULL || !law_on(self, "law-guild-probation"))
		return FALSE;
	guilds = lf_session_get_guilds(self->session);
	if (guilds == NULL)
		return FALSE;
	memberships = lf_guild_manager_get_memberships(guilds);
	for (i = 0; memberships != NULL && i < memberships->len; i++) {
		gint id;

		id = g_array_index(memberships, gint, i);
		if (lf_law_guild_forbids(lf_guild_manager_get_guild_kind(guilds, id), crime))
			lf_law_breach_guild(self, self->session, id, lf_enum_to_nick(LF_TYPE_CRIME, (gint)crime));
	}
	return FALSE;
}

static gboolean
on_sentenced(
	LfHookEvent *event,
	gpointer     user_data
){
	LfLaw *self;
	const gchar *punishment;
	gint region;

	self = LF_LAW(user_data);
	if (!law_on(self, NULL))
		return FALSE;
	region = valid_region((gint)lf_hook_event_get_int(event, "region", -1));
	punishment = lf_hook_event_get_string(event, "punishment");
	if (region < 0 || punishment == NULL)
		return FALSE;

	/* the sentence pays the debt */
	lf_law_clear_bounty(self, region, "sentence");
	grant_grace(self, self->session, region);
	if (strcmp(punishment, "banishment") == 0)
		lf_law_banish(self, region, (gdouble)config_int(self, "law-banish-days"), "court");
	/* a guilty verdict takes the stolen goods */
	if (self->session != NULL && law_on(self, "law-stolen-goods") &&
	    strcmp(punishment, "none") != 0 && strcmp(punishment, "execution") != 0)
		lf_law_confiscate(self, self->session);
	return FALSE;
}

static gboolean
on_reputation_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfLaw *self;
	const gchar *kind;
	const gchar *reason;
	gint region;

	self = LF_LAW(user_data);
	if (!law_on(self, NULL))
		return FALSE;
	kind = lf_hook_event_get_string(event, "kind");
	reason = lf_hook_event_get_string(event, "reason");
	region = valid_region((gint)lf_hook_event_get_int(event, "region", -1));
	/* a quest done for the region's law earns a pardon */
	if (g_strcmp0(kind, "legal") == 0 && g_strcmp0(reason, "quest") == 0 && region >= 0 &&
	    lf_hook_event_get_int(event, "delta", 0) > 0 && banished_in(self, region))
		lf_law_pardon(self, region, "quest");
	return FALSE;
}

static gboolean
on_guild_expelling(
	LfHookEvent *event,
	gpointer     user_data
){
	LfLaw *self;
	gint faction;

	self = LF_LAW(user_data);
	if (self->session == NULL || !law_on(self, "law-guild-probation"))
		return FALSE;
	faction = (gint)lf_hook_event_get_int(event, "faction", 0);
	/* the first breach is probation; one on probation expels */
	if (g_hash_table_contains(self->probation, GINT_TO_POINTER(faction)))
		return FALSE;
	if (lf_law_breach_guild(self, self->session, faction,
	                        lf_hook_event_get_string(event, "reason")))
		lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	return FALSE;
}

static gboolean
on_item_picked_up(
	LfHookEvent *event,
	gpointer     user_data
){
	LfContainer *container;
	LfLootSystem *loot;
	LfEconomy *economy;
	LfContainerKind kind;
	GObject *subject;
	LfEntity *player;
	LfLaw *self;
	gint region;

	self = LF_LAW(user_data);
	if (self->session == NULL || !law_on(self, "law-stolen-goods"))
		return FALSE;
	subject = lf_hook_event_get_subject(event);
	player = player_of(self->session);
	loot = lf_session_get_loot(self->session);
	if (subject == NULL || !LF_IS_ITEM(subject) || player == NULL || loot == NULL)
		return FALSE;
	container = lf_loot_system_find(loot, (guint64)lf_hook_event_get_int(event, "container-load-id", 0));
	if (container == NULL)
		return FALSE;
	kind = lf_container_get_kind(container);
	if (kind != LF_CONTAINER_KIND_HOUSE_CONTAINER && kind != LF_CONTAINER_KIND_SHOP_SHELVES)
		return FALSE;
	/* the player's own house is no theft */
	economy = lf_session_get_economy(self->session);
	region = lf_crime_get_player_region(self->session);
	if (kind == LF_CONTAINER_KIND_HOUSE_CONTAINER && economy != NULL && region >= 0 &&
	    lf_bank_owns_house(lf_economy_get_bank(economy), region))
		return FALSE;
	lf_law_note_taken(self->session, LF_ITEM(subject), lf_entity_get_items(player));
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_law_reset(LF_LAW(user_data));
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* state                                                               */
/* ------------------------------------------------------------------ */

GVariant *
lf_law_save_state(LfLaw *self)
{
	GVariantBuilder builder;
	GVariantBuilder bounties;
	GVariantBuilder banished;
	GVariantBuilder regions;
	GVariantBuilder deeds;
	GVariantBuilder service;
	GVariantBuilder probation;
	GVariantBuilder stolen;
	GVariantBuilder stock;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	gint region;
	guint i;

	g_return_val_if_fail(LF_IS_LAW(self), NULL);

	g_variant_builder_init(&bounties, G_VARIANT_TYPE("a(iii)"));
	g_variant_builder_init(&banished, G_VARIANT_TYPE("a(it)"));
	g_variant_builder_init(&regions, G_VARIANT_TYPE("a(ittii)"));
	g_variant_builder_init(&deeds, G_VARIANT_TYPE("a(it)"));
	g_variant_builder_init(&service, G_VARIANT_TYPE("a(iidt)"));
	g_variant_builder_init(&probation, G_VARIANT_TYPE("a(it)"));
	g_variant_builder_init(&stolen, G_VARIANT_TYPE("a(ti)"));
	for (region = 0; region < LF_REGION_COUNT; region++) {
		LawRegion *r;

		r = &self->regions[region];
		if (r->bounty > 0 || r->crime != LF_CRIME_NONE)
			g_variant_builder_add(&bounties, "(iii)", region, r->bounty, (gint)r->crime);
		if (r->banished_until != 0)
			g_variant_builder_add(&banished, "(it)", region, r->banished_until);
		if (r->last_challenge != 0 || r->grace_until != 0 || r->penances != 0 || r->pardons != 0)
			g_variant_builder_add(&regions, "(ittii)", region, r->last_challenge, r->grace_until,
			                      r->penances, r->pardons);
		if (r->last_deed != 0)
			g_variant_builder_add(&deeds, "(it)", region, r->last_deed);
	}
	if (self->serving)
		g_variant_builder_add(&service, "(iidt)", self->service_region, (gint)self->service_crime,
		                      self->service_hours, self->service_deadline);
	g_hash_table_iter_init(&iter, self->probation);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&probation, "(it)", GPOINTER_TO_INT(key), *(guint64 *)value);
	g_hash_table_iter_init(&iter, self->stolen);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&stolen, "(ti)", *(guint64 *)key, GPOINTER_TO_INT(value));

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(LF_LAW_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "bounties", g_variant_builder_end(&bounties));
	g_variant_builder_add(&builder, "{sv}", "banished", g_variant_builder_end(&banished));
	g_variant_builder_add(&builder, "{sv}", "regions", g_variant_builder_end(&regions));
	g_variant_builder_add(&builder, "{sv}", "deeds", g_variant_builder_end(&deeds));
	g_variant_builder_add(&builder, "{sv}", "service", g_variant_builder_end(&service));
	g_variant_builder_add(&builder, "{sv}", "probation", g_variant_builder_end(&probation));
	g_variant_builder_add(&builder, "{sv}", "stolen", g_variant_builder_end(&stolen));
	/* gaps (G10, version 2): the fences' stock, the item states with what was paid */
	g_variant_builder_init(&stock, G_VARIANT_TYPE("a(vi)"));
	for (i = 0; i < self->stock->len; i++) {
		g_autoptr(GVariant) item = lf_item_save_state(LF_ITEM(g_ptr_array_index(self->stock, i)));

		g_variant_builder_add(&stock, "(vi)", item, g_array_index(self->stock_paid, gint, i));
	}
	g_variant_builder_add(&builder, "{sv}", "stock", g_variant_builder_end(&stock));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* a list of @type under @key, an empty one when absent; FALSE when mistyped */
static gboolean
lookup_list(
	GVariant     *state,
	const gchar  *key,
	const gchar  *type,
	GVariant    **out,
	GError      **error
){
	g_autoptr(GVariant) any = NULL;

	any = g_variant_lookup_value(state, key, NULL);
	if (any == NULL) {
		*out = g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE(type + 1), NULL, 0));
		return TRUE;
	}
	if (!g_variant_is_of_type(any, G_VARIANT_TYPE(type))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: \"%s\" is not %s", key, type);
		return FALSE;
	}
	*out = g_steal_pointer(&any);
	return TRUE;
}

gboolean
lf_law_restore_state(
	LfLaw     *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) bounties = NULL;
	g_autoptr(GVariant) banished = NULL;
	g_autoptr(GVariant) regions = NULL;
	g_autoptr(GVariant) deeds = NULL;
	g_autoptr(GVariant) service = NULL;
	g_autoptr(GVariant) probation = NULL;
	g_autoptr(GVariant) stolen = NULL;
	g_autoptr(GHashTable) probation_table = NULL;
	g_autoptr(GHashTable) stolen_table = NULL;
	g_autoptr(GVariant) stock = NULL;
	g_autoptr(GPtrArray) stock_items = NULL;
	g_autoptr(GArray) stock_paid = NULL;
	LawRegion fresh[LF_REGION_COUNT];
	GVariantIter iter;
	guint32 version;
	gint region;
	gint a;
	gint b;
	gint c;
	gint d;
	guint64 t1;
	guint64 t2;
	gdouble hours;
	gboolean serving;
	gint service_region;
	gint service_crime;
	gdouble service_hours;
	guint64 service_deadline;
	guint i;

	g_return_val_if_fail(LF_IS_LAW(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- everything is read and checked first --- */
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: not an a{sv}");
		return FALSE;
	}
	if (!g_variant_lookup(state, "version", "u", &version) || version == 0 ||
	    version > LF_LAW_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: no known \"version\"");
		return FALSE;
	}
	if (!lookup_list(state, "bounties", "a(iii)", &bounties, error) ||
	    !lookup_list(state, "banished", "a(it)", &banished, error) ||
	    !lookup_list(state, "regions", "a(ittii)", &regions, error) ||
	    !lookup_list(state, "deeds", "a(it)", &deeds, error) ||
	    !lookup_list(state, "service", "a(iidt)", &service, error) ||
	    !lookup_list(state, "probation", "a(it)", &probation, error) ||
	    !lookup_list(state, "stolen", "a(ti)", &stolen, error) ||
	    !lookup_list(state, "stock", "a(vi)", &stock, error))
		return FALSE;

	memset(fresh, 0, sizeof(fresh));
	for (i = 0; i < LF_REGION_COUNT; i++)
		fresh[i].crime = LF_CRIME_NONE;
	g_variant_iter_init(&iter, bounties);
	while (g_variant_iter_next(&iter, "(iii)", &region, &a, &b)) {
		if (valid_region(region) < 0 || a < 0 || lf_enum_to_nick(LF_TYPE_CRIME, b) == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: a bounty of region %d is not valid",
			            region);
			return FALSE;
		}
		fresh[region].bounty = a;
		fresh[region].crime = (LfCrime)b;
	}
	g_variant_iter_init(&iter, banished);
	while (g_variant_iter_next(&iter, "(it)", &region, &t1)) {
		if (valid_region(region) < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: a banishment of region %d", region);
			return FALSE;
		}
		fresh[region].banished_until = t1;
	}
	g_variant_iter_init(&iter, regions);
	while (g_variant_iter_next(&iter, "(ittii)", &region, &t1, &t2, &c, &d)) {
		if (valid_region(region) < 0 || c < 0 || d < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: region %d is not valid", region);
			return FALSE;
		}
		fresh[region].last_challenge = t1;
		fresh[region].grace_until = t2;
		fresh[region].penances = c;
		fresh[region].pardons = d;
	}
	g_variant_iter_init(&iter, deeds);
	while (g_variant_iter_next(&iter, "(it)", &region, &t1)) {
		if (valid_region(region) < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: a deed of region %d", region);
			return FALSE;
		}
		fresh[region].last_deed = t1;
	}
	serving = FALSE;
	service_region = -1;
	service_crime = LF_CRIME_NONE;
	service_hours = 0.0;
	service_deadline = 0;
	if (g_variant_n_children(service) > 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: more than one service");
		return FALSE;
	}
	g_variant_iter_init(&iter, service);
	while (g_variant_iter_next(&iter, "(iidt)", &region, &a, &hours, &t1)) {
		if (valid_region(region) < 0 || lf_enum_to_nick(LF_TYPE_CRIME, a) == NULL ||
		    !isfinite(hours) || hours < 0.0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: the service is not valid");
			return FALSE;
		}
		serving = TRUE;
		service_region = region;
		service_crime = a;
		service_hours = hours;
		service_deadline = t1;
	}
	probation_table = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	g_variant_iter_init(&iter, probation);
	while (g_variant_iter_next(&iter, "(it)", &a, &t1)) {
		guint64 *end;

		if (a <= 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: probation of faction %d", a);
			return FALSE;
		}
		end = g_new(guint64, 1);
		*end = t1;
		g_hash_table_replace(probation_table, GINT_TO_POINTER(a), end);
	}
	stolen_table = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	g_variant_iter_init(&iter, stolen);
	while (g_variant_iter_next(&iter, "(ti)", &t1, &region)) {
		guint64 *uid;

		if (t1 == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: a stolen item without a uid");
			return FALSE;
		}
		uid = g_new(guint64, 1);
		*uid = t1;
		g_hash_table_replace(stolen_table, uid, GINT_TO_POINTER(valid_region(region)));
	}

	/* gaps (G10): the fences' stock (items need the session's templates) */
	stock_items = g_ptr_array_new_with_free_func(g_object_unref);
	stock_paid = g_array_new(FALSE, FALSE, sizeof(gint));
	if (g_variant_n_children(stock) > LF_LAW_FENCE_STOCK) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: more than %d pieces in the fences' stock",
		            LF_LAW_FENCE_STOCK);
		return FALSE;
	}
	g_variant_iter_init(&iter, stock);
	{
		GVariant *item_state;
		gint paid;

		while (g_variant_iter_next(&iter, "(vi)", &item_state, &paid)) {
			g_autoptr(GVariant) owned = item_state;
			LfItemTemplateTable *templates;
			LfItem *item;

			templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
			if (templates == NULL || paid < 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "law: the fences' stock cannot be read here");
				return FALSE;
			}
			item = lf_item_new_from_state(templates, owned, error);
			if (item == NULL)
				return FALSE;
			g_ptr_array_add(stock_items, item);
			g_array_append_val(stock_paid, paid);
		}
	}

	/* --- then applied --- */
	memcpy(self->regions, fresh, sizeof(fresh));
	g_ptr_array_unref(self->stock);
	self->stock = g_steal_pointer(&stock_items);
	g_array_unref(self->stock_paid);
	self->stock_paid = g_steal_pointer(&stock_paid);
	g_hash_table_unref(self->probation);
	self->probation = g_steal_pointer(&probation_table);
	g_hash_table_unref(self->stolen);
	self->stolen = g_steal_pointer(&stolen_table);
	self->serving = serving;
	self->service_region = service_region;
	self->service_crime = (LfCrime)service_crime;
	self->service_hours = service_hours;
	self->service_deadline = service_deadline;
	self->service_days = (gint)ceil(service_hours / LF_LAW_SERVICE_HOURS_PER_DAY);
	self->challenged = FALSE;
	self->have_tick = FALSE;
	emit_changed(self);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* attached to a session                                               */
/* ------------------------------------------------------------------ */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_law_save_state(LF_LAW(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	LF_LAW(user_data)->section_loaded = TRUE;
	/* a broken section costs the law's state, never the character */
	if (!lf_law_restore_state(LF_LAW(user_data), state, &local)) {
		g_message("law: save section skipped: %s", local->message);
		lf_law_reset(LF_LAW(user_data));
	}
	return TRUE;
}

/* a save without the section (older than U13.8) loads the empty law */
static void
on_save_loaded(
	LfSaveGame  *save,
	const gchar *slot,
	gpointer     user_data
){
	LfLaw *self;

	(void)save;
	(void)slot;
	self = LF_LAW(user_data);
	if (!self->section_loaded)
		lf_law_reset(self);
	self->section_loaded = FALSE;
}

LfLaw *
lf_law_attach(LfSession *session)
{
	static const struct {
		LfHookPoint point;
		LfHookFunc  func;
		gint        priority;
	} handlers[] = {
		{ LF_HOOK_CRIME_COMMITTED, on_crime_committed, LF_HOOK_PRIORITY_DEFAULT },
		{ LF_HOOK_SENTENCED, on_sentenced, LF_HOOK_PRIORITY_DEFAULT },
		{ LF_HOOK_REPUTATION_CHANGED, on_reputation_changed, LF_HOOK_PRIORITY_LATE },
		{ LF_HOOK_GUILD_EXPELLING, on_guild_expelling, LF_HOOK_PRIORITY_DEFAULT },
		{ LF_HOOK_ITEM_PICKED_UP, on_item_picked_up, LF_HOOK_PRIORITY_DEFAULT },
		{ LF_HOOK_POST_UPDATE, on_post_update, LF_HOOK_PRIORITY_DEFAULT },
		{ LF_HOOK_NEW_GAME, on_new_game, LF_HOOK_PRIORITY_DEFAULT }
	};
	LfSaveGame *save;
	LfLaw *self;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_law_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfLaw *)g_object_new(LF_TYPE_LAW, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	if (lf_session_get_config(session) != NULL)
		self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
	g_object_set_data_full(G_OBJECT(session), LAW_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		for (i = 0; i < G_N_ELEMENTS(handlers); i++)
			self->hook_ids[i] = lf_hook_bus_connect_full(self->hooks, handlers[i].point,
				LAW_HOOK_OWNER, handlers[i].func, self, NULL, handlers[i].priority);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL) {
		lf_save_game_register_section(save, LF_LAW_SAVE_SECTION, LF_SAVE_VERSION_LAW,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
		g_signal_connect_object(save, "loaded", G_CALLBACK(on_save_loaded), self, (GConnectFlags)0);
	}
	return self;
}

LfLaw *
lf_law_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfLaw *)g_object_get_data(G_OBJECT(session), LAW_DATA_KEY);
}

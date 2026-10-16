/*
 * lf-court.c - sentencing: fines, prison, banishment
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.6 (m6-crime).  Ports Daggerfall Unity's DaggerfallCourtWindow
 * rules (HandleCourtLogic: the guilds' rescue, the severe roll, the
 * penalty split into fine and prison, the gold limit;
 * GuiltyNotGuilty_OnButtonClick and DebateLie_OnButtonClick: the pleas;
 * UpdatePrisonScreen and ReleaseFromPrison: serving the sentence) and
 * PlayerEntity.RaiseReputationForDoingSentence (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop; original author Allofich).
 *
 * Differences from DFU: the "lie" plea is librefall's bribe
 * (Mercantile instead of Streetwise, and it costs half the penalty's
 * gold when it works); a not-guilty plea that fails also pays its fine
 * (DFU only takes the gold of a guilty plea); the court of a pursued
 * crime is the region the crime was committed in.  The windowed game
 * shows these steps in the court window; headless runs and scripts call
 * lf_court_sentence() and lf_court_apply().  See docs/crime/court.org.
 */

#include "librefall.h"
#include "crime/lf-crime-private.h"

#include <string.h>

/* game seconds in a day, and ReleaseFromPrison's four hours */
#define SECONDS_PER_DAY      (86400.0)
#define RELEASE_SECONDS      (240.0 * 60.0)

/* gold of one fine unit, days of one prison unit */
#define FINE_UNIT            (40)
#define PRISON_UNIT          (3)

G_DEFINE_BOXED_TYPE(LfSentence, lf_sentence, lf_sentence_copy, lf_sentence_free)

LfSentence *
lf_sentence_copy(const LfSentence *sentence)
{
	g_return_val_if_fail(sentence != NULL, NULL);

	return (LfSentence *)g_memdup2(sentence, sizeof(LfSentence));
}

void
lf_sentence_free(LfSentence *sentence)
{
	g_free(sentence);
}

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */

/* the player as an entity, or NULL */
static LfEntity *
court_player(LfSession *session)
{
	LfPlayer *player;

	player = lf_session_get_player(session);
	return player != NULL ? LF_ENTITY(player) : NULL;
}

/* the court's region: the pursued crime's, else where the player is */
static gint
court_region(
	LfSession     *session,
	LfCrimeSystem *crime
){
	gint region;

	region = lf_crime_system_get_region(crime);
	if (region < 0)
		region = lf_crime_get_player_region(session);
	return region;
}

/* the punishment a fine and prison days amount to */
static LfPunishment
punishment_for(
	gint fine,
	gint days
){
	if (days > 0)
		return LF_PUNISHMENT_PRISON;
	if (fine > 0)
		return LF_PUNISHMENT_FINE;
	return LF_PUNISHMENT_NONE;
}

/* DaggerfallCourtWindow's crime groups for the rescues */
static gboolean
is_thieves_crime(LfCrime crime)
{
	return crime == LF_CRIME_ATTEMPTED_BREAKING_AND_ENTERING || crime == LF_CRIME_TRESPASSING ||
	       crime == LF_CRIME_BREAKING_AND_ENTERING || crime == LF_CRIME_PICKPOCKETING;
}

static gboolean
is_violent_crime(LfCrime crime)
{
	return crime == LF_CRIME_ASSAULT || crime == LF_CRIME_MURDER;
}

/* ------------------------------------------------------------------ */
/* the court in steps                                                  */
/* ------------------------------------------------------------------ */

/*
 * lf_court_try_rescue:
 * The guild the player belongs to of the right kind; its rank against
 * UnityEngine.Random.Range(0, 20).
 */
gboolean
lf_court_try_rescue(
	LfSession  *session,
	LfSentence *out
){
	g_autoptr(GArray) memberships = NULL;
	LfCrimeSystem *crime_system;
	LfGuildManager *guilds;
	LfRandom *random;
	LfGuildKind wanted;
	LfGuildKind kind;
	LfCrime crime;
	gint faction;
	gint rank;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	crime_system = lf_session_get_crime(session);
	guilds = lf_session_get_guilds(session);
	random = lf_session_get_random(session);
	if (crime_system == NULL || guilds == NULL || random == NULL)
		return FALSE;
	crime = lf_crime_system_get_crime(crime_system);
	if (is_violent_crime(crime))
		wanted = LF_GUILD_KIND_DARK_BROTHERHOOD;
	else if (is_thieves_crime(crime))
		wanted = LF_GUILD_KIND_THIEVES_GUILD;
	else
		return FALSE;

	memberships = lf_guild_manager_get_memberships(guilds);
	if (memberships == NULL)
		return FALSE;
	for (i = 0; i < memberships->len; i++) {
		faction = g_array_index(memberships, gint, i);
		kind = lf_guild_manager_get_guild_kind(guilds, faction);
		if (kind != wanted)
			continue;
		rank = lf_guild_manager_get_rank(guilds, faction);
		if (rank < lf_random_range(random, 0, 20))
			return FALSE;
		memset(out, 0, sizeof(*out));
		out->crime = crime;
		out->region = court_region(session, crime_system);
		out->punishment = LF_PUNISHMENT_NONE;
		out->rescued_by = kind;
		return TRUE;
	}
	return FALSE;
}

/*
 * lf_court_charge:
 * HandleCourtLogic's state 0 after the rescues.
 */
gboolean
lf_court_charge(
	LfSession   *session,
	LfSentence  *out,
	GError     **error
){
	LfCrimeSystem *crime_system;
	LfRandom *random;
	LfEntity *player;
	LfCrime crime;
	gboolean severe;
	gint threshold1;
	gint threshold2;
	gint legal;
	gint units;
	gint gold;
	gint i;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	crime_system = lf_session_get_crime(session);
	random = lf_session_get_random(session);
	crime = crime_system != NULL ? lf_crime_system_get_crime(crime_system) : LF_CRIME_NONE;
	if (crime == LF_CRIME_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "court: there is no crime to judge");
		return FALSE;
	}
	if (random == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "court: the session has no random source");
		return FALSE;
	}

	memset(out, 0, sizeof(*out));
	out->crime = crime;
	out->region = court_region(session, crime_system);
	out->rescued_by = LF_GUILD_KIND_NONE;
	legal = lf_crime_system_get_legal_reputation(crime_system, out->region);

	/* --- fine and prison, or banishment and execution --- */
	threshold1 = 0;
	threshold2 = 0;
	if (legal < 0) {
		threshold1 = MIN(-legal, 75);
		threshold2 = MIN(-legal / 2, 75);
	}
	severe = !(!lf_random_success_roll(random, threshold2) &&
	           !lf_random_success_roll(random, threshold1));

	/* --- the penalty, split unit by unit --- */
	units = lf_crime_get_penalty(crime, legal);
	for (i = 0; i < units; i++) {
		if (lf_random_range(random, 0, 2) != 0)
			out->fine += FINE_UNIT;
		else
			out->days += PRISON_UNIT;
	}

	/* --- a fine the player cannot pay is prison --- */
	player = court_player(session);
	gold = player != NULL ? lf_entity_get_gold(player) : 0;
	if (gold < out->fine) {
		out->days += (out->fine - gold) / FINE_UNIT;
		out->fine = gold;
	}
	out->punishment = severe ? LF_PUNISHMENT_BANISHMENT : punishment_for(out->fine, out->days);
	return TRUE;
}

gint
lf_court_get_bribe(const LfSentence *charge)
{
	g_return_val_if_fail(charge != NULL, 0);

	return MAX((charge->fine + charge->days * FINE_UNIT / PRISON_UNIT) / 2, FINE_UNIT);
}

/*
 * lf_court_plead:
 * GuiltyNotGuilty_OnButtonClick and DebateLie_OnButtonClick.  A
 * banishment drops the fine and the days from the verdict.
 */
void
lf_court_plead(
	LfSession        *session,
	LfCourtPlea       plea,
	const LfSentence *charge,
	LfSentence       *out
){
	LfCrimeSystem *crime_system;
	LfPlayer *player;
	LfRandom *random;
	LfSentence verdict;
	LfSkill skill;
	gboolean severe;
	gint chance;
	gint legal;
	gint bribe;
	gint roll;

	g_return_if_fail(LF_IS_SESSION(session));
	g_return_if_fail(charge != NULL && out != NULL);

	verdict = *charge;
	crime_system = lf_session_get_crime(session);
	random = lf_session_get_random(session);
	player = lf_session_get_player(session);
	severe = charge->punishment == LF_PUNISHMENT_BANISHMENT ||
	         charge->punishment == LF_PUNISHMENT_EXECUTION;
	legal = crime_system != NULL ? lf_crime_system_get_legal_reputation(crime_system, charge->region) : 0;

	if (plea == LF_COURT_PLEA_GUILTY) {
		/* --- guilty: half the fine, half the days --- */
		if (!severe) {
			verdict.fine >>= 1;
			verdict.days >>= 1;
			verdict.punishment = punishment_for(verdict.fine, verdict.days);
		}
	} else {
		/* --- not guilty: the debate or the bribe --- */
		skill = plea == LF_COURT_PLEA_NOT_GUILTY_DEBATE ? LF_SKILL_ETIQUETTE : LF_SKILL_MERCANTILE;
		bribe = plea == LF_COURT_PLEA_NOT_GUILTY_BRIBE ? lf_court_get_bribe(charge) : 0;
		chance = LF_CRIME_CHANCE_MIN;
		if (player != NULL) {
			lf_player_tally_skill(player, skill, 1);
			if (bribe == 0 || lf_entity_get_gold(LF_ENTITY(player)) >= bribe)
				chance = lf_crime_court_chance(legal, lf_entity_get_skill(LF_ENTITY(player), skill),
				                               lf_entity_get_attribute(LF_ENTITY(player),
				                                                       LF_ATTRIBUTE_PERSONALITY));
		}
		if (random == NULL || !lf_random_success_roll(random, chance)) {
			/* found guilty */
			if (!severe && random != NULL) {
				roll = legal + lf_random_dice100(random);
				if (roll < 25)
					verdict.fine *= 2;
				else if (roll > 75)
					verdict.fine >>= 1;
				verdict.punishment = punishment_for(verdict.fine, verdict.days);
			}
		} else {
			/* free to go (with the judge's purse a little heavier) */
			verdict.punishment = LF_PUNISHMENT_NONE;
			verdict.fine = bribe;
			verdict.days = 0;
		}
	}
	if (verdict.punishment == LF_PUNISHMENT_BANISHMENT || verdict.punishment == LF_PUNISHMENT_EXECUTION) {
		verdict.fine = 0;
		verdict.days = 0;
	}
	*out = verdict;
}

/* ------------------------------------------------------------------ */
/* public                                                              */
/* ------------------------------------------------------------------ */

gboolean
lf_court_sentence(
	LfSession    *session,
	LfCourtPlea   plea,
	LfSentence   *out,
	GError      **error
){
	LfSentence charge;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (lf_enum_to_nick(LF_TYPE_COURT_PLEA, (gint)plea) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "court: unknown plea %d", (gint)plea);
		return FALSE;
	}
	if (lf_session_get_crime(session) == NULL ||
	    lf_crime_system_get_crime(lf_session_get_crime(session)) == LF_CRIME_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "court: there is no crime to judge");
		return FALSE;
	}
	if (lf_court_try_rescue(session, out))
		return TRUE;
	if (!lf_court_charge(session, &charge, error))
		return FALSE;
	lf_court_plead(session, plea, &charge, out);
	return TRUE;
}

/* PlayerEntity.FillVitalSigns */
static void
fill_vitals(LfEntity *player)
{
	lf_entity_set_health(player, lf_entity_get_max_health(player));
	lf_entity_set_fatigue(player, lf_entity_get_max_fatigue(player));
	lf_entity_set_magicka(player, lf_entity_get_max_magicka(player));
}

/* PlayerEntity.RaiseReputationForDoingSentence */
static void
raise_reputation(
	LfSession     *session,
	LfCrimeSystem *crime_system,
	gint           region,
	LfCrime        crime
){
	g_autoptr(GArray) ids = NULL;
	LfFactionTable *factions;
	const LfFactionData *data;
	gint half;
	guint i;

	half = lf_crime_system_is_arrested(crime_system) ? lf_crime_system_get_half_lost(crime_system)
	                                                 : lf_crime_get_reputation_loss(crime) / 2;
	if (region < 0)
		return;
	lf_crime_system_change_legal_reputation(crime_system, region, half - 1, "court");

	/* the region's people faction gets half of it */
	factions = lf_session_get_factions(session);
	if (factions == NULL || (half - 1) / 2 == 0)
		return;
	ids = lf_faction_table_get_ids(factions);
	for (i = 0; ids != NULL && i < ids->len; i++) {
		data = lf_faction_table_get_faction(factions, g_array_index(ids, gint, i));
		if (data != NULL && data->type == (gint)LF_FACTION_TYPE_PEOPLE && data->region == region) {
			lf_faction_table_change_reputation(factions, data->id, (half - 1) / 2, TRUE, "court");
			break;
		}
	}
}

/* PositionPlayerAtLocationEntrance: the map pixel again, a random start marker */
static void
reposition(LfSession *session)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	gint map_x;
	gint map_y;

	world = lf_session_get_world(session);
	if (world == NULL || !lf_world_get_map_pixel(world, &map_x, &map_y))
		return;
	if (!lf_world_teleport_map_pixel(world, map_x, map_y, LF_ARRIVAL_RANDOM_START_MARKER, &error))
		g_debug("court: the player stays where they are: %s", error->message);
}

gboolean
lf_court_apply(
	LfSession         *session,
	const LfSentence  *sentence,
	GError           **error
){
	g_autoptr(LfHookEvent) event = NULL;
	LfCrimeSystem *crime_system;
	LfEncounters *encounters;
	LfWorldTime *clock;
	LfEntity *player;
	gint fine;
	gint days;
	gint gold;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(sentence != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (sentence->crime == LF_CRIME_NONE || lf_enum_to_nick(LF_TYPE_CRIME, (gint)sentence->crime) == NULL ||
	    lf_enum_to_nick(LF_TYPE_PUNISHMENT, (gint)sentence->punishment) == NULL ||
	    sentence->fine < 0 || sentence->days < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "court: not a sentence");
		return FALSE;
	}
	crime_system = lf_session_get_crime(session);
	if (crime_system == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "court: the session has no law");
		return FALSE;
	}
	player = court_player(session);
	clock = lf_session_get_world_time(session);
	fine = sentence->fine;
	days = sentence->days;

	if (sentence->punishment == LF_PUNISHMENT_EXECUTION) {
		/* --- the end --- */
		if (sentence->region >= 0)
			lf_crime_system_set_banished(crime_system, sentence->region, TRUE);
		lf_crime_system_finish_sentence(crime_system, session);
		if (player != NULL && !lf_entity_is_dead(player))
			lf_entity_die(player, NULL);
	} else {
		/* --- the gold: the fine, or the bribe of an acquittal --- */
		if (sentence->punishment != LF_PUNISHMENT_BANISHMENT && player != NULL && fine > 0) {
			gold = lf_entity_get_gold(player);
			if (gold < fine) {
				days += (fine - gold) / FINE_UNIT;
				fine = gold;
			}
			lf_entity_set_gold(player, gold - fine);
		}
		if (sentence->punishment == LF_PUNISHMENT_BANISHMENT)
			days = 0;

		/* --- prison, then the release --- */
		if (clock != NULL) {
			if (days > 0)
				lf_world_time_raise_time(clock, (gdouble)days * SECONDS_PER_DAY);
			lf_world_time_raise_time(clock, RELEASE_SECONDS);
		}
		if (sentence->punishment == LF_PUNISHMENT_BANISHMENT && sentence->region >= 0)
			lf_crime_system_set_banished(crime_system, sentence->region, TRUE);
		else
			raise_reputation(session, crime_system, sentence->region, sentence->crime);
		if (player != NULL && !lf_entity_is_dead(player))
			fill_vitals(player);
		lf_crime_system_finish_sentence(crime_system, session);
		if (sentence->rescued_by == LF_GUILD_KIND_NONE)
			reposition(session);
		encounters = lf_session_get_encounters(session);
		if (encounters != NULL)
			lf_encounters_prevent_spawns(encounters, session);
	}

	event = lf_hook_event_new(LF_HOOK_SENTENCED);
	lf_hook_event_set_string(event, "crime", lf_enum_to_nick(LF_TYPE_CRIME, (gint)sentence->crime));
	lf_hook_event_set_string(event, "punishment",
	                         lf_enum_to_nick(LF_TYPE_PUNISHMENT, (gint)sentence->punishment));
	lf_hook_event_set_int(event, "fine", fine);
	lf_hook_event_set_int(event, "days", days);
	lf_hook_event_set_int(event, "region", sentence->region);
	lf_hook_bus_emit(lf_session_get_hooks(session), event);
	return TRUE;
}

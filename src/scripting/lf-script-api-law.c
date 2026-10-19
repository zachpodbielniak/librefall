/*
 * lf-script-api-law.c - lf.law.*: bounties, challenges, banishment, pardons, penance, community service, guild probation, stolen goods and fences
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M13 unit U13.8,
 * docs/crime/law.org).  Regions default to the player's.  Item ids are
 * the uids of items the player carries (lf.items).  The services that
 * the law refuses (no gold, the wrong place, nothing to atone for)
 * return false and post the reason as a message; bad arguments raise.
 *
 *   enabled() -> bool                 law.enabled
 *   bounty([region]) -> int           the gold the region wants
 *   bounty_crime([region]) -> string  the bounty's worst crime ("none")
 *   add_bounty(gold[, crime[, region]]) -> int  the new bounty
 *   clear_bounty([region]) -> true
 *   known([region]) -> bool           the watch knows the player
 *   fine([region]) -> int             the fine a challenge asks
 *   challenge() -> bool               a guard stops the player now
 *   challenged() -> int               the pending challenge's region, -1
 *   answer(answer) -> bool            "pay", "surrender" or "resist"
 *   banished([region]) -> number      days left, -1 for ever, 0 none
 *   banish(days[, region]) -> true    0 days: for ever
 *   pardon([region]) -> bool          lifts a banishment (reason "script")
 *   pardon_price([region]) -> int
 *   buy_pardon([region]) -> bool      at a temple or palace
 *   penance(kind[, region]) -> bool   "gold" or "deed", at a temple
 *   penance_price([region]) -> int
 *   serve([plea]) -> string           judges the pursued crime and serves
 *                                     it, prison as community service when
 *                                     offered: "service" or the punishment
 *   service() -> string               "region,hours,days" or nil
 *   probation(faction) -> number      days left, 0 none
 *   probations() -> string            the factions on probation: "1,2"
 *   breach(faction) -> bool           a breach of the guild's rules
 *   stolen(uid) -> bool
 *   mark_stolen(uid) -> bool          false when the player lacks it
 *   stolen_count() -> int
 *   fence_price(uid) -> int
 *   fence(uid) -> int                 the gold paid, -1 when refused
 *   wares() -> string                 gaps: the fences' stock, one
 *                                     "name<TAB>price" line a piece
 *   buy_ware(index) -> bool           gaps: buys piece @index (0-based);
 *                                     false (and the reason said) when refused
 *   confiscate() -> int               stacks the court takes
 *   venue() -> string                 "none", "temple", "palace", "fence"
 *   lines() -> string                 the law page's lines, "\n" joined
 *   open() -> bool                    the law page (windowed game)
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "scripting/lf-script-api-m6-private.h"

#include <math.h>

/* the session's law after the arity check, or an error */
static LfLaw *
require_law(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	LfSession   **out_session,
	GError      **error
){
	LfSession *session;
	LfLaw *law;

	session = lf_script_m6_session(user_data, name, n_args, min_args, max_args, error);
	if (session == NULL)
		return NULL;
	law = lf_law_get_for_session(session);
	if (law == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no law in this session", name);
	if (out_session != NULL)
		*out_session = session;
	return law;
}

/* the region argument at @index, else the player's */
static gboolean
optional_region(
	const gchar   *name,
	LfSession     *session,
	const GValue  *args,
	guint          n_args,
	guint          index,
	gint          *out,
	GError       **error
){
	*out = lf_crime_get_player_region(session);
	if (n_args > index && G_IS_VALUE(&args[index]) &&
	    !(G_VALUE_HOLDS_POINTER(&args[index]) && g_value_get_pointer(&args[index]) == NULL))
		return lf_script_m6_require_int(name, args, index, out, error);
	return TRUE;
}

/* a refusal of the law is false and a message; anything else raises */
static gboolean
refused(
	LfSession  *session,
	GError    **local,
	GValue     *return_value,
	GError    **error
){
	if (*local != NULL && g_error_matches(*local, LF_ERROR, LF_ERROR_NOT_ALLOWED)) {
		lf_session_post_message(session, (*local)->message);
		g_clear_error(local);
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	g_propagate_error(error, g_steal_pointer(local));
	return FALSE;
}

/* the player's item of the uid argument at @index */
static LfItem *
require_item(
	const gchar   *name,
	LfSession     *session,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfPlayer *player;
	guint64 uid;

	if (!lf_script_require_load_id(name, args, index, &uid, error))
		return NULL;
	player = lf_session_get_player(session);
	return player != NULL ? lf_item_collection_find(lf_entity_get_items(LF_ENTITY(player)), uid) : NULL;
}

#define HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

HOST(host_enabled)
{
	LfLaw *law;

	(void)scripting;
	(void)args;
	law = require_law(user_data, "lf.law.enabled", n_args, 0, 0, NULL, error);
	if (law == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_law_is_enabled(law));
	return TRUE;
}

HOST(host_bounty)
{
	LfSession *session;
	LfLaw *law;
	gint region;

	(void)scripting;
	law = require_law(user_data, "lf.law.bounty", n_args, 0, 1, &session, error);
	if (law == NULL || !optional_region("lf.law.bounty", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value, lf_law_get_bounty(law, region));
	return TRUE;
}

HOST(host_bounty_crime)
{
	LfSession *session;
	LfLaw *law;
	gint region;

	(void)scripting;
	law = require_law(user_data, "lf.law.bounty_crime", n_args, 0, 1, &session, error);
	if (law == NULL || !optional_region("lf.law.bounty_crime", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_string(return_value,
		lf_enum_to_nick(LF_TYPE_CRIME, (gint)lf_law_get_bounty_crime(law, region)));
	return TRUE;
}

HOST(host_add_bounty)
{
	LfSession *session;
	LfLaw *law;
	gint gold;
	gint crime;
	gint region;

	(void)scripting;
	law = require_law(user_data, "lf.law.add_bounty", n_args, 1, 3, &session, error);
	if (law == NULL || !lf_script_m6_require_int("lf.law.add_bounty", args, 0, &gold, error) ||
	    !lf_script_optional_nick("lf.law.add_bounty", LF_TYPE_CRIME, args, n_args, 1,
	                             LF_CRIME_CRIMINAL_CONSPIRACY, &crime, error) ||
	    !optional_region("lf.law.add_bounty", session, args, n_args, 2, &region, error))
		return FALSE;
	if (gold <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.law.add_bounty: gold must be above 0");
		return FALSE;
	}
	lf_law_add_bounty(law, region, gold, (LfCrime)crime, "script");
	lf_script_return_int(return_value, lf_law_get_bounty(law, region));
	return TRUE;
}

HOST(host_clear_bounty)
{
	LfSession *session;
	LfLaw *law;
	gint region;

	(void)scripting;
	law = require_law(user_data, "lf.law.clear_bounty", n_args, 0, 1, &session, error);
	if (law == NULL || !optional_region("lf.law.clear_bounty", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_law_clear_bounty(law, region, "script");
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_known)
{
	LfSession *session;
	LfLaw *law;
	gint region;

	(void)scripting;
	law = require_law(user_data, "lf.law.known", n_args, 0, 1, &session, error);
	if (law == NULL || !optional_region("lf.law.known", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_law_is_known(law, region));
	return TRUE;
}

HOST(host_fine)
{
	LfSession *session;
	LfLaw *law;
	gint region;

	(void)scripting;
	law = require_law(user_data, "lf.law.fine", n_args, 0, 1, &session, error);
	if (law == NULL || !optional_region("lf.law.fine", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value, lf_law_get_challenge_fine(law, region));
	return TRUE;
}

HOST(host_challenge)
{
	g_autoptr(GError) local = NULL;
	LfSession *session;
	LfLaw *law;

	(void)scripting;
	(void)args;
	law = require_law(user_data, "lf.law.challenge", n_args, 0, 0, &session, error);
	if (law == NULL)
		return FALSE;
	if (!lf_law_challenge(law, session, "script", &local))
		return refused(session, &local, return_value, error);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_challenged)
{
	LfLaw *law;
	gint region;

	(void)scripting;
	(void)args;
	law = require_law(user_data, "lf.law.challenged", n_args, 0, 0, NULL, error);
	if (law == NULL)
		return FALSE;
	lf_law_get_challenge(law, &region, NULL);
	lf_script_return_int(return_value, region);
	return TRUE;
}

HOST(host_answer)
{
	g_autoptr(GError) local = NULL;
	LfSession *session;
	LfLaw *law;
	gint answer;

	(void)scripting;
	law = require_law(user_data, "lf.law.answer", n_args, 1, 1, &session, error);
	if (law == NULL || !lf_script_optional_nick("lf.law.answer", LF_TYPE_LAW_ANSWER, args, n_args, 0,
	                                            -1, &answer, error))
		return FALSE;
	if (answer < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.law.answer: pay, surrender or resist");
		return FALSE;
	}
	if (!lf_law_answer_challenge(law, session, (LfLawAnswer)answer, &local))
		return refused(session, &local, return_value, error);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_banished)
{
	LfSession *session;
	LfLaw *law;
	gint region;

	(void)scripting;
	law = require_law(user_data, "lf.law.banished", n_args, 0, 1, &session, error);
	if (law == NULL || !optional_region("lf.law.banished", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_double(return_value, lf_law_get_banishment_days(law, region));
	return TRUE;
}

HOST(host_banish)
{
	LfSession *session;
	LfLaw *law;
	gdouble days;
	gint region;

	(void)scripting;
	law = require_law(user_data, "lf.law.banish", n_args, 1, 2, &session, error);
	if (law == NULL || !lf_script_require_number("lf.law.banish", args, 0, &days, error) ||
	    !optional_region("lf.law.banish", session, args, n_args, 1, &region, error))
		return FALSE;
	if (!isfinite(days) || days < 0.0 || region < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.law.banish: days 0 or more, in a region");
		return FALSE;
	}
	lf_law_banish(law, region, days, "script");
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_pardon)
{
	LfSession *session;
	LfLaw *law;
	gint region;

	(void)scripting;
	law = require_law(user_data, "lf.law.pardon", n_args, 0, 1, &session, error);
	if (law == NULL || !optional_region("lf.law.pardon", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_law_pardon(law, region, "script"));
	return TRUE;
}

HOST(host_pardon_price)
{
	LfSession *session;
	LfLaw *law;
	gint region;

	(void)scripting;
	law = require_law(user_data, "lf.law.pardon_price", n_args, 0, 1, &session, error);
	if (law == NULL || !optional_region("lf.law.pardon_price", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value, lf_law_get_pardon_price(law, region));
	return TRUE;
}

HOST(host_buy_pardon)
{
	g_autoptr(GError) local = NULL;
	LfSession *session;
	LfLaw *law;
	gint region;

	(void)scripting;
	law = require_law(user_data, "lf.law.buy_pardon", n_args, 0, 1, &session, error);
	if (law == NULL || !optional_region("lf.law.buy_pardon", session, args, n_args, 0, &region, error))
		return FALSE;
	if (!lf_law_buy_pardon(law, session, region, &local))
		return refused(session, &local, return_value, error);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_penance)
{
	g_autoptr(GError) local = NULL;
	LfSession *session;
	LfLaw *law;
	gint kind;
	gint region;

	(void)scripting;
	law = require_law(user_data, "lf.law.penance", n_args, 1, 2, &session, error);
	if (law == NULL || !lf_script_optional_nick("lf.law.penance", LF_TYPE_LAW_PENANCE, args, n_args, 0,
	                                            LF_LAW_PENANCE_GOLD, &kind, error) ||
	    !optional_region("lf.law.penance", session, args, n_args, 1, &region, error))
		return FALSE;
	if (!lf_law_do_penance(law, session, region, (LfLawPenance)kind, &local))
		return refused(session, &local, return_value, error);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_penance_price)
{
	LfSession *session;
	LfLaw *law;
	gint region;

	(void)scripting;
	law = require_law(user_data, "lf.law.penance_price", n_args, 0, 1, &session, error);
	if (law == NULL || !optional_region("lf.law.penance_price", session, args, n_args, 0, &region, error))
		return FALSE;
	lf_script_return_int(return_value, lf_law_get_penance_price(law, region));
	return TRUE;
}

HOST(host_serve)
{
	LfSentence sentence;
	LfSession *session;
	LfLaw *law;
	gint plea;

	(void)scripting;
	law = require_law(user_data, "lf.law.serve", n_args, 0, 1, &session, error);
	if (law == NULL || !lf_script_optional_nick("lf.law.serve", LF_TYPE_COURT_PLEA, args, n_args, 0,
	                                            LF_COURT_PLEA_GUILTY, &plea, error))
		return FALSE;
	if (!lf_court_sentence(session, (LfCourtPlea)plea, &sentence, error))
		return FALSE;
	if (lf_law_offers_service(law, &sentence)) {
		if (!lf_law_serve_by_service(law, session, &sentence, error))
			return FALSE;
		lf_script_return_string(return_value, "service");
		return TRUE;
	}
	if (!lf_court_apply(session, &sentence, error))
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_PUNISHMENT, (gint)sentence.punishment));
	return TRUE;
}

HOST(host_service)
{
	g_autofree gchar *text = NULL;
	LfLaw *law;
	gdouble hours;
	gdouble days;
	gint region;

	(void)scripting;
	(void)args;
	law = require_law(user_data, "lf.law.service", n_args, 0, 0, NULL, error);
	if (law == NULL)
		return FALSE;
	if (!lf_law_get_service(law, &region, &hours, &days))
		return TRUE;
	text = g_strdup_printf("%d,%.2f,%.2f", region, hours, days);
	lf_script_return_string(return_value, text);
	return TRUE;
}

HOST(host_probation)
{
	LfLaw *law;
	gint faction;

	(void)scripting;
	law = require_law(user_data, "lf.law.probation", n_args, 1, 1, NULL, error);
	if (law == NULL || !lf_script_m6_require_int("lf.law.probation", args, 0, &faction, error))
		return FALSE;
	lf_script_return_double(return_value, lf_law_get_probation(law, faction));
	return TRUE;
}

HOST(host_probations)
{
	g_autoptr(GArray) ids = NULL;
	g_autoptr(GString) text = NULL;
	LfLaw *law;
	guint i;

	(void)scripting;
	(void)args;
	law = require_law(user_data, "lf.law.probations", n_args, 0, 0, NULL, error);
	if (law == NULL)
		return FALSE;
	ids = lf_law_get_probations(law);
	text = g_string_new(NULL);
	for (i = 0; i < ids->len; i++)
		g_string_append_printf(text, "%s%d", i > 0 ? "," : "", g_array_index(ids, gint, i));
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

HOST(host_breach)
{
	LfSession *session;
	LfLaw *law;
	gint faction;

	(void)scripting;
	law = require_law(user_data, "lf.law.breach", n_args, 1, 1, &session, error);
	if (law == NULL || !lf_script_m6_require_int("lf.law.breach", args, 0, &faction, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_law_breach_guild(law, session, faction, "script"));
	return TRUE;
}

HOST(host_stolen)
{
	LfSession *session;
	LfItem *item;
	LfLaw *law;

	(void)scripting;
	law = require_law(user_data, "lf.law.stolen", n_args, 1, 1, &session, error);
	if (law == NULL)
		return FALSE;
	item = require_item("lf.law.stolen", session, args, 0, error);
	if (item == NULL && error != NULL && *error != NULL)
		return FALSE;
	lf_script_return_boolean(return_value, item != NULL && lf_law_is_stolen(law, item));
	return TRUE;
}

HOST(host_mark_stolen)
{
	LfSession *session;
	LfItem *item;
	LfLaw *law;

	(void)scripting;
	law = require_law(user_data, "lf.law.mark_stolen", n_args, 1, 1, &session, error);
	if (law == NULL)
		return FALSE;
	item = require_item("lf.law.mark_stolen", session, args, 0, error);
	if (item == NULL && error != NULL && *error != NULL)
		return FALSE;
	if (item != NULL)
		lf_law_mark_stolen(law, item, lf_crime_get_player_region(session));
	lf_script_return_boolean(return_value, item != NULL);
	return TRUE;
}

HOST(host_stolen_count)
{
	LfLaw *law;

	(void)scripting;
	(void)args;
	law = require_law(user_data, "lf.law.stolen_count", n_args, 0, 0, NULL, error);
	if (law == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_law_get_stolen_count(law));
	return TRUE;
}

HOST(host_fence_price)
{
	LfSession *session;
	LfItem *item;
	LfLaw *law;

	(void)scripting;
	law = require_law(user_data, "lf.law.fence_price", n_args, 1, 1, &session, error);
	if (law == NULL)
		return FALSE;
	item = require_item("lf.law.fence_price", session, args, 0, error);
	if (item == NULL && error != NULL && *error != NULL)
		return FALSE;
	lf_script_return_int(return_value, item != NULL ? lf_law_get_fence_price(law, session, item) : 0);
	return TRUE;
}

/* gaps (G10): lf.law.wares() -> "name\tprice" lines */
HOST(host_wares)
{
	g_autoptr(GString) out = NULL;
	LfSession *session;
	LfLaw *law;
	guint i;

	(void)scripting;
	(void)args;
	law = require_law(user_data, "lf.law.wares", n_args, 0, 0, &session, error);
	if (law == NULL)
		return FALSE;
	out = g_string_new(NULL);
	for (i = 0; i < lf_law_get_fence_stock_count(law); i++) {
		g_autofree gchar *name = lf_item_get_name(lf_law_get_fence_stock_item(law, i));

		g_string_append_printf(out, "%s%s\t%d", i > 0 ? "\n" : "", name, lf_law_get_fence_stock_price(law, i));
	}
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

/* gaps (G10): lf.law.buy_ware(index) -> bool */
HOST(host_buy_ware)
{
	g_autoptr(GError) local = NULL;
	LfSession *session;
	gdouble index;
	LfLaw *law;

	(void)scripting;
	law = require_law(user_data, "lf.law.buy_ware", n_args, 1, 1, &session, error);
	if (law == NULL || !lf_script_require_number("lf.law.buy_ware", args, 0, &index, error))
		return FALSE;
	if (index < 0.0 || !lf_law_buy_fenced(law, session, (guint)index, &local)) {
		if (local != NULL && !g_error_matches(local, LF_ERROR, LF_ERROR_NOT_ALLOWED)) {
			g_propagate_error(error, g_steal_pointer(&local));
			return FALSE;
		}
		if (local != NULL)
			lf_session_post_message(session, local->message);
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_fence)
{
	g_autoptr(GPtrArray) items = NULL;
	g_autoptr(GError) local = NULL;
	LfSession *session;
	LfItem *item;
	LfLaw *law;
	gint gold;

	(void)scripting;
	law = require_law(user_data, "lf.law.fence", n_args, 1, 1, &session, error);
	if (law == NULL)
		return FALSE;
	item = require_item("lf.law.fence", session, args, 0, error);
	if (item == NULL && error != NULL && *error != NULL)
		return FALSE;
	if (item == NULL) {
		lf_script_return_int(return_value, -1);
		return TRUE;
	}
	items = g_ptr_array_new();
	g_ptr_array_add(items, item);
	if (!lf_law_fence(law, session, items, &gold, &local)) {
		if (!g_error_matches(local, LF_ERROR, LF_ERROR_NOT_ALLOWED)) {
			g_propagate_error(error, g_steal_pointer(&local));
			return FALSE;
		}
		lf_session_post_message(session, local->message);
		gold = -1;
	}
	lf_script_return_int(return_value, gold);
	return TRUE;
}

HOST(host_confiscate)
{
	LfSession *session;
	LfLaw *law;

	(void)scripting;
	(void)args;
	law = require_law(user_data, "lf.law.confiscate", n_args, 0, 0, &session, error);
	if (law == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_law_confiscate(law, session));
	return TRUE;
}

HOST(host_venue)
{
	LfSession *session;
	LfLaw *law;

	(void)scripting;
	(void)args;
	law = require_law(user_data, "lf.law.venue", n_args, 0, 0, &session, error);
	if (law == NULL)
		return FALSE;
	lf_script_return_string(return_value,
		lf_enum_to_nick(LF_TYPE_LAW_VENUE, (gint)lf_law_get_venue(law, session)));
	return TRUE;
}

HOST(host_lines)
{
	g_auto(GStrv) lines = NULL;
	g_autofree gchar *text = NULL;
	LfSession *session;
	LfLaw *law;

	(void)scripting;
	(void)args;
	law = require_law(user_data, "lf.law.lines", n_args, 0, 0, &session, error);
	if (law == NULL)
		return FALSE;
	lines = lf_law_describe(law, session);
	text = g_strjoinv("\n", lines);
	lf_script_return_string(return_value, text);
	return TRUE;
}

HOST(host_open)
{
	LfGame *game;
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.law.open", n_args, 0, 0, error))
		return FALSE;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), "lf.law.open", error);
	if (game == NULL)
		return FALSE;
	ui = lf_game_get_ui(game);
	if (ui == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.law.open: this game has no windows");
		return FALSE;
	}
	lf_script_return_boolean(return_value, lf_ui_law_window_open(ui));
	return TRUE;
}

#undef HOST

const LfHostFunction lf_script_api_law_functions[] = {
	{ "lf_law_enabled", host_enabled },
	{ "lf_law_bounty", host_bounty },
	{ "lf_law_bounty_crime", host_bounty_crime },
	{ "lf_law_add_bounty", host_add_bounty },
	{ "lf_law_clear_bounty", host_clear_bounty },
	{ "lf_law_known", host_known },
	{ "lf_law_fine", host_fine },
	{ "lf_law_challenge", host_challenge },
	{ "lf_law_challenged", host_challenged },
	{ "lf_law_answer", host_answer },
	{ "lf_law_banished", host_banished },
	{ "lf_law_banish", host_banish },
	{ "lf_law_pardon", host_pardon },
	{ "lf_law_pardon_price", host_pardon_price },
	{ "lf_law_buy_pardon", host_buy_pardon },
	{ "lf_law_penance", host_penance },
	{ "lf_law_penance_price", host_penance_price },
	{ "lf_law_serve", host_serve },
	{ "lf_law_service", host_service },
	{ "lf_law_probation", host_probation },
	{ "lf_law_probations", host_probations },
	{ "lf_law_breach", host_breach },
	{ "lf_law_stolen", host_stolen },
	{ "lf_law_mark_stolen", host_mark_stolen },
	{ "lf_law_stolen_count", host_stolen_count },
	{ "lf_law_fence_price", host_fence_price },
	{ "lf_law_fence", host_fence },
	{ "lf_law_wares", host_wares },
	{ "lf_law_buy_ware", host_buy_ware },
	{ "lf_law_confiscate", host_confiscate },
	{ "lf_law_venue", host_venue },
	{ "lf_law_lines", host_lines },
	{ "lf_law_open", host_open },
	{ NULL, NULL }
};

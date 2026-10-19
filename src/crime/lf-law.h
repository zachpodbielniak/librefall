/*
 * lf-law.h - law and standing: bounties, challenges, sentences that pay the debt, timed banishment, pardons, penance, guild probation, stolen goods and fences
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.8 (m13-law).  The watch's stop on sight, the timed
 * banishment, the pardon and penance prices and the stolen goods'
 * mark follow Daggerfall Online's standing and stolen-goods systems
 * (daggerfall-js-source src/systems/standing.js and stolenGoods.js,
 * src/scenes/standingHost.js; MIT License, Copyright (c) 2026
 * Lattymoy); bounties as a debt, community service, deeds of penance
 * and guild probation are librefall's own.  Everything is off by
 * default (law.enabled): the classic crime system (#LfCrimeSystem)
 * stays as it is.  See docs/crime/law.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_LAW_H
#define LF_LAW_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "crime/lf-court.h"
#include "items/lf-item.h"

G_BEGIN_DECLS

/**
 * LF_LAW_SAVE_SECTION:
 *
 * The save section of the law ("law", version 1).
 */
#define LF_LAW_SAVE_SECTION "law"

/**
 * LF_LAW_STATE_VERSION:
 *
 * Version of lf_law_save_state()'s layout (2: the fences' stock, gaps).
 */
#define LF_LAW_STATE_VERSION (2u)

/**
 * LF_LAW_FENCE_STOCK:
 *
 * Gaps (G10): the pieces the fences keep for sale; a sale past it lets
 * the oldest go.
 */
#define LF_LAW_FENCE_STOCK (24)

/**
 * LfLawAnswer:
 * @LF_LAW_ANSWER_PAY: pay the fine on the spot (the region's bounty,
 *   twice it when banished)
 * @LF_LAW_ANSWER_SURRENDER: come quietly: the court judges the bounty's
 *   worst crime
 * @LF_LAW_ANSWER_RESIST: refuse: a witnessed criminal conspiracy, the
 *   watch attacks
 *
 * The answers to a guard's challenge (lf_law_answer_challenge()).
 * Value nicks ("pay", "surrender", "resist") are the names scripts use.
 */
typedef enum {
	LF_LAW_ANSWER_PAY,
	LF_LAW_ANSWER_SURRENDER,
	LF_LAW_ANSWER_RESIST
} LfLawAnswer;

GType lf_law_answer_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LAW_ANSWER (lf_law_answer_get_type())

/**
 * LfLawVenue:
 * @LF_LAW_VENUE_NONE: nowhere the law's services are offered
 * @LF_LAW_VENUE_TEMPLE: a temple: penance and pardons
 * @LF_LAW_VENUE_PALACE: a palace: pardons from the nobles
 * @LF_LAW_VENUE_FENCE: a Thieves Guild hall or a shady tavern: a fence
 *
 * Where the player stands, for the law's services
 * (lf_law_get_venue()).  Nicks: "none", "temple", "palace", "fence".
 */
typedef enum {
	LF_LAW_VENUE_NONE,
	LF_LAW_VENUE_TEMPLE,
	LF_LAW_VENUE_PALACE,
	LF_LAW_VENUE_FENCE
} LfLawVenue;

GType lf_law_venue_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LAW_VENUE (lf_law_venue_get_type())

/**
 * LfLawPenance:
 * @LF_LAW_PENANCE_GOLD: an offering of gold (the price rises with
 *   every penance done in the region)
 * @LF_LAW_PENANCE_DEED: a deed of service at the temple: eight hours
 *   of work, no gold
 *
 * How the player atones at a temple (lf_law_do_penance()).  Nicks:
 * "gold", "deed".
 */
typedef enum {
	LF_LAW_PENANCE_GOLD,
	LF_LAW_PENANCE_DEED
} LfLawPenance;

GType lf_law_penance_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LAW_PENANCE (lf_law_penance_get_type())

/**
 * LF_LAW_KNOWN_BELOW:
 *
 * A legal reputation below this makes the watch know the player's face
 * even without a bounty (Daggerfall Unity's line, PlayerEntity's
 * LegalRep &lt; -10).
 */
#define LF_LAW_KNOWN_BELOW (-10)

/**
 * LF_LAW_CHALLENGE_COOLDOWN:
 *
 * Game seconds between two challenges in one region (two hours).
 */
#define LF_LAW_CHALLENGE_COOLDOWN (2 * 3600)

/**
 * LF_LAW_GRACE:
 *
 * Game seconds of grace after the law was answered (a fine paid, a
 * sentence served, a pardon): nobody stops the player (one day).
 */
#define LF_LAW_GRACE (86400)

/**
 * LF_LAW_PENANCE_POINTS:
 *
 * Legal reputation one penance gives back, never past 0.
 */
#define LF_LAW_PENANCE_POINTS (5)

/**
 * LF_LAW_PENANCE_PRICE:
 *
 * The first gold penance's price in a region; the nth costs n times it.
 */
#define LF_LAW_PENANCE_PRICE (200)

/**
 * LF_LAW_PARDON_PRICE:
 *
 * The first pardon's price in a region; the nth costs n times it.
 */
#define LF_LAW_PARDON_PRICE (2500)

/**
 * LF_LAW_SERVICE_HOURS_PER_DAY:
 *
 * Hours of community service one day of prison becomes.
 */
#define LF_LAW_SERVICE_HOURS_PER_DAY (8)

/**
 * LF_LAW_FENCE_TAVERN_QUALITY:
 *
 * A tavern of this quality or lower keeps a fence.
 */
#define LF_LAW_FENCE_TAVERN_QUALITY (7)

#define LF_TYPE_LAW (lf_law_get_type())

G_DECLARE_FINAL_TYPE(LfLaw, lf_law, LF, LAW, GObject)

/**
 * LfLaw:
 *
 * The player's standing beyond the classic crime system: a bounty per
 * region (the gold the law wants for the crimes it saw), the watch
 * challenging a known criminal on sight, sentences and fines that pay
 * the bounty, community service instead of prison, timed banishment,
 * pardons, temple penance, guild probation and stolen goods.  It
 * follows the crime system through its hooks; with law.enabled off it
 * records nothing.  Attached to a session as object data
 * (lf_law_attach()); saved as section %LF_LAW_SAVE_SECTION.
 */

/**
 * LfLaw::challenged:
 * @law: the law
 * @region: the region whose watch stops the player
 * @fine: the fine the guard asks on the spot (0: the player cannot pay
 *   it, only surrender or resist)
 *
 * A guard stops the player.  The windowed game shows the pay / come
 * quietly / resist box; the answer comes through
 * lf_law_answer_challenge().  Without a handler the challenge waits
 * for a script's answer and, unanswered for a game hour, counts as
 * resisting.
 */

/**
 * LfLaw::changed:
 * @law: the law
 *
 * Bounties, banishments, probations, the service or the stolen goods
 * changed (the law page refreshes).
 */

/**
 * lf_law_attach:
 * @session: a session
 *
 * Creates the session's law (once): it follows the crime system's
 * hooks (crimes, sentences, legal reputation), the guild manager's
 * expulsions, the loot and the shops, ticks with the session and
 * registers its save section.  Idempotent.
 *
 * Returns: (transfer none): the session's law
 */
LfLaw *
lf_law_attach(LfSession *session);

/**
 * lf_law_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's law, %NULL before
 *   lf_law_attach()
 */
LfLaw *
lf_law_get_for_session(LfSession *session);

/**
 * lf_law_is_enabled:
 * @self: an #LfLaw
 *
 * Returns: the law.enabled option
 */
gboolean
lf_law_is_enabled(LfLaw *self);

/* --- bounties --- */

/**
 * lf_law_get_bounty:
 * @self: an #LfLaw
 * @region: a region index
 *
 * Returns: the gold the region's law wants from the player, 0 none
 */
gint
lf_law_get_bounty(
	LfLaw *self,
	gint   region
);

/**
 * lf_law_get_bounty_crime:
 * @self: an #LfLaw
 * @region: a region index
 *
 * Returns: the worst crime of the region's bounty (by classic
 *   reputation loss), %LF_CRIME_NONE without one
 */
LfCrime
lf_law_get_bounty_crime(
	LfLaw *self,
	gint   region
);

/**
 * lf_law_add_bounty:
 * @self: an #LfLaw
 * @region: a region index
 * @gold: gold to add (more than 0)
 * @crime: the crime it is for (kept when worse than the bounty's)
 * @reason: (nullable): why ("crime", "service", "script")
 *
 * Emits %LF_HOOK_BOUNTY_CHANGED.  A witnessed crime adds its court
 * penalty in gold (lf_crime_get_penalty() x 40) by itself.
 */
void
lf_law_add_bounty(
	LfLaw       *self,
	gint         region,
	gint         gold,
	LfCrime      crime,
	const gchar *reason
);

/**
 * lf_law_clear_bounty:
 * @self: an #LfLaw
 * @region: a region index
 * @reason: (nullable): why ("sentence", "fine", "pardon", "script")
 *
 * The debt is paid: the bounty and its crime are gone
 * (%LF_HOOK_BOUNTY_CHANGED when there was one).
 */
void
lf_law_clear_bounty(
	LfLaw       *self,
	gint         region,
	const gchar *reason
);

/**
 * lf_law_is_known:
 * @self: an #LfLaw
 * @region: a region index
 *
 * Returns: %TRUE when the region's watch knows the player: a bounty, a
 *   banishment, or a legal reputation below %LF_LAW_KNOWN_BELOW
 */
gboolean
lf_law_is_known(
	LfLaw *self,
	gint   region
);

/* --- challenged on sight --- */

/**
 * lf_law_get_challenge_fine:
 * @self: an #LfLaw
 * @region: a region index
 *
 * The fine a guard asks on the spot: the bounty, or the court's
 * criminal conspiracy penalty at the region's legal reputation for a
 * player known without one; twice that when banished.
 *
 * Returns: the fine in gold
 */
gint
lf_law_get_challenge_fine(
	LfLaw *self,
	gint   region
);

/**
 * lf_law_challenge:
 * @self: an #LfLaw
 * @session: the session
 * @reason: (nullable): why ("seen", "entered", "script")
 * @error: return location for a #GError
 *
 * A guard of the player's region stops them now: %LF_HOOK_LAW_CHALLENGED
 * (fields "region", "fine", "bounty", "banished", "reason") and
 * #LfLaw::challenged.  The session's tick calls it when a city watch
 * guard is within 20 metres, when a person who sees the player calls
 * the watch (a game minute's 5% roll, 10% when banished, as the
 * classic criminal conspiracy roll the challenge replaces) or when the
 * player enters a town of a region that banished them.
 *
 * Returns: %TRUE when a challenge is pending; %LF_ERROR_NOT_ALLOWED
 *   with law.enabled or law.challenge off, a pursuit or a challenge
 *   under way, outside a known region
 */
gboolean
lf_law_challenge(
	LfLaw        *self,
	LfSession    *session,
	const gchar  *reason,
	GError      **error
);

/**
 * lf_law_get_challenge:
 * @self: an #LfLaw
 * @out_region: (out) (optional): the challenge's region
 * @out_fine: (out) (optional): the fine asked
 *
 * Returns: %TRUE while a challenge waits for its answer
 */
gboolean
lf_law_get_challenge(
	LfLaw *self,
	gint  *out_region,
	gint  *out_fine
);

/**
 * lf_law_answer_challenge:
 * @self: an #LfLaw
 * @session: the session
 * @answer: the answer
 * @error: return location for a #GError
 *
 * Pay: the fine is taken, the bounty cleared, the legal reputation
 * mended by up to %LF_LAW_PENANCE_POINTS toward %LF_LAW_KNOWN_BELOW and
 * a day of grace given.  Surrender: the crime system is charged with
 * the bounty's crime (criminal conspiracy without one) and the player
 * arrested; the court's sentence then clears the bounty.  Resist: a
 * witnessed %LF_CRIME_CRIMINAL_CONSPIRACY (the watch comes).  Emits
 * %LF_HOOK_LAW_ANSWERED (fields "answer", "region", "fine").
 *
 * Returns: %TRUE when answered; %LF_ERROR_NOT_ALLOWED without a
 *   challenge or, for pay, without the gold
 */
gboolean
lf_law_answer_challenge(
	LfLaw        *self,
	LfSession    *session,
	LfLawAnswer   answer,
	GError      **error
);

/* --- sentences: community service --- */

/**
 * lf_law_offers_service:
 * @self: an #LfLaw
 * @sentence: a verdict
 *
 * Returns: %TRUE when law.enabled and law.community-service are on, no
 *   service is running and @sentence holds prison days
 */
gboolean
lf_law_offers_service(
	LfLaw            *self,
	const LfSentence *sentence
);

/**
 * lf_law_serve_by_service:
 * @self: an #LfLaw
 * @session: the session
 * @sentence: a verdict with prison days (lf_law_offers_service())
 * @error: return location for a #GError
 *
 * Serves @sentence with community service instead of prison: the
 * court applies the rest of it (the fine, the release; lf_court_apply()
 * without the days, which clears the bounty), then a timed task of
 * %LF_LAW_SERVICE_HOURS_PER_DAY hours per prison day starts: its hours
 * count while the player stays in the region, within twice the prison
 * days.  Done, the legal reputation rises by a point per day; missed,
 * the bounty comes back.  %LF_HOOK_COMMUNITY_SERVICE (fields "region",
 * "state" "started", "done" or "failed", "hours").
 *
 * Returns: %TRUE when the service started; %LF_ERROR_NOT_ALLOWED when
 *   not offered, or the errors of lf_court_apply()
 */
gboolean
lf_law_serve_by_service(
	LfLaw             *self,
	LfSession         *session,
	const LfSentence  *sentence,
	GError           **error
);

/**
 * lf_law_get_service:
 * @self: an #LfLaw
 * @out_region: (out) (optional): the service's region
 * @out_hours_left: (out) (optional): hours still to work
 * @out_days_left: (out) (optional): days before the deadline
 *
 * Returns: %TRUE while a community service runs
 */
gboolean
lf_law_get_service(
	LfLaw   *self,
	gint    *out_region,
	gdouble *out_hours_left,
	gdouble *out_days_left
);

/* --- banishment and pardons --- */

/**
 * lf_law_get_banishment_days:
 * @self: an #LfLaw
 * @region: a region index
 *
 * Returns: the days a banishment from @region still lasts, 0 when not
 *   banished, -1 for one without an end (law.banish-days 0, or law off)
 */
gdouble
lf_law_get_banishment_days(
	LfLaw *self,
	gint   region
);

/**
 * lf_law_banish:
 * @self: an #LfLaw
 * @region: a region index
 * @days: days, 0 for ever
 * @reason: (nullable): why ("court", "script")
 *
 * Banishes the player (lf_crime_system_set_banished()) for @days; emits
 * %LF_HOOK_BANISHMENT_CHANGED (fields "region", "banished", "days",
 * "reason").  The court's banishments come here by themselves with
 * law.banish-days.
 */
void
lf_law_banish(
	LfLaw       *self,
	gint         region,
	gdouble      days,
	const gchar *reason
);

/**
 * lf_law_pardon:
 * @self: an #LfLaw
 * @region: a region index
 * @reason: (nullable): why ("pardon", "quest", "expired", "script")
 *
 * Lifts the banishment, clears the bounty and gives a day of grace;
 * %LF_HOOK_BANISHMENT_CHANGED.  A quest that raises the region's legal
 * reputation pardons by itself.
 *
 * Returns: %TRUE when the player was banished
 */
gboolean
lf_law_pardon(
	LfLaw       *self,
	gint         region,
	const gchar *reason
);

/**
 * lf_law_get_pardon_price:
 * @self: an #LfLaw
 * @region: a region index
 *
 * Returns: %LF_LAW_PARDON_PRICE x (pardons bought there + 1)
 */
gint
lf_law_get_pardon_price(
	LfLaw *self,
	gint   region
);

/**
 * lf_law_buy_pardon:
 * @self: an #LfLaw
 * @session: the session (the venue, the player's gold)
 * @region: the region whose banishment is lifted
 * @error: return location for a #GError
 *
 * At a temple or a palace (or anywhere with law.services-anywhere):
 * pays lf_law_get_pardon_price() and lf_law_pardon().
 *
 * Returns: %TRUE when pardoned; %LF_ERROR_NOT_ALLOWED with the reason
 */
gboolean
lf_law_buy_pardon(
	LfLaw      *self,
	LfSession  *session,
	gint        region,
	GError    **error
);

/* --- temple penance --- */

/**
 * lf_law_get_penance_price:
 * @self: an #LfLaw
 * @region: a region index
 *
 * Returns: %LF_LAW_PENANCE_PRICE x (penances done there + 1)
 */
gint
lf_law_get_penance_price(
	LfLaw *self,
	gint   region
);

/**
 * lf_law_do_penance:
 * @self: an #LfLaw
 * @session: the session
 * @region: the region whose law the player atones to
 * @kind: gold or a deed
 * @error: return location for a #GError
 *
 * At a temple (or anywhere with law.services-anywhere), for a region
 * with a bounty or a legal reputation below 0: gold pays
 * lf_law_get_penance_price(), a deed passes eight hours on the clock
 * (once a day per region).  The legal reputation rises by up to
 * %LF_LAW_PENANCE_POINTS (never past 0), the bounty halves.
 * %LF_HOOK_PENANCE_DONE (fields "region", "kind", "price", "points").
 *
 * Returns: %TRUE when done; %LF_ERROR_NOT_ALLOWED with the reason
 */
gboolean
lf_law_do_penance(
	LfLaw         *self,
	LfSession     *session,
	gint           region,
	LfLawPenance   kind,
	GError       **error
);

/* --- venues --- */

/**
 * lf_law_venue_for_building:
 * @building_type: an #LfBuildingType
 * @quality: the building's quality (1 .. 20)
 * @guild: the guild kind of the building's faction
 *
 * Temples are %LF_LAW_VENUE_TEMPLE, palaces %LF_LAW_VENUE_PALACE, the
 * Thieves Guild's halls and taverns of quality
 * %LF_LAW_FENCE_TAVERN_QUALITY or lower %LF_LAW_VENUE_FENCE.
 *
 * Returns: the venue
 */
LfLawVenue
lf_law_venue_for_building(
	gint         building_type,
	gint         quality,
	LfGuildKind  guild
);

/**
 * lf_law_get_venue:
 * @self: an #LfLaw
 * @session: the session
 *
 * Returns: the venue of the building the player is in,
 *   %LF_LAW_VENUE_NONE outside
 */
LfLawVenue
lf_law_get_venue(
	LfLaw     *self,
	LfSession *session
);

/* --- guild probation --- */

/**
 * lf_law_get_probation:
 * @self: an #LfLaw
 * @faction_id: a guild's faction id
 *
 * Returns: the days the guild's probation still lasts, 0 when not on
 *   probation
 */
gdouble
lf_law_get_probation(
	LfLaw *self,
	gint   faction_id
);

/**
 * lf_law_get_probations:
 * @self: an #LfLaw
 *
 * Returns: (transfer full) (element-type gint): the faction ids of the
 *   guilds the player is on probation with
 */
GArray *
lf_law_get_probations(LfLaw *self);

/**
 * lf_law_breach_guild:
 * @self: an #LfLaw
 * @session: the session
 * @faction_id: a guild the player belongs to
 * @reason: (nullable): what broke the rules ("murder", "rank", "script")
 *
 * A breach of a guild's rules with law.guild-probation: the guild's
 * reputation drops 5 and the player goes on probation for
 * law.probation-days; a breach while on probation expels them
 * (lf_guild_manager_leave()).  A witnessed crime the guild forbids is
 * a breach by itself, and the rank check's expulsion becomes probation
 * first (%LF_HOOK_GUILD_EXPELLING).  When the probation ends the
 * guild's rank is checked again: still below its lowest rank, the
 * player is expelled.  %LF_HOOK_GUILD_PROBATION (fields "faction",
 * "guild", "state" "started", "cleared" or "expelled", "days",
 * "reason").
 *
 * Returns: %TRUE when the breach counted (law.guild-probation on, a
 *   member of a guild that keeps rules)
 */
gboolean
lf_law_breach_guild(
	LfLaw       *self,
	LfSession   *session,
	gint         faction_id,
	const gchar *reason
);

/**
 * lf_law_guild_forbids:
 * @guild: a guild kind
 * @crime: a crime
 *
 * The guilds' rules: the Fighters and Mages Guilds forbid murder and
 * treason; the temples also assault, theft, pickpocketing and breaking
 * in; the knightly orders every crime but vagrancy, trespassing and a
 * failed lock pick; the Thieves Guild, the Dark Brotherhood and the
 * covens none.
 *
 * Returns: %TRUE when a member's @crime breaks the rules
 */
gboolean
lf_law_guild_forbids(
	LfGuildKind guild,
	LfCrime     crime
);

/* --- stolen goods and fences --- */

/**
 * lf_law_is_stolen:
 * @self: an #LfLaw
 * @item: an item
 *
 * Returns: %TRUE when @item (its uid) carries the stolen mark
 */
gboolean
lf_law_is_stolen(
	LfLaw  *self,
	LfItem *item
);

/**
 * lf_law_mark_stolen:
 * @self: an #LfLaw
 * @item: an item
 * @region: the region it was stolen in
 *
 * Marks @item stolen (by uid).  With law.stolen-goods every piece
 * taken from house furniture or a closed shop's shelves and every piece
 * shoplifted unseen is marked by itself; a piece that merges into a
 * stack marks the stack.
 */
void
lf_law_mark_stolen(
	LfLaw  *self,
	LfItem *item,
	gint    region
);

/**
 * lf_law_clear_stolen:
 * @self: an #LfLaw
 * @item: an item
 */
void
lf_law_clear_stolen(
	LfLaw  *self,
	LfItem *item
);

/**
 * lf_law_get_stolen_count:
 * @self: an #LfLaw
 *
 * Returns: how many items carry the mark
 */
guint
lf_law_get_stolen_count(LfLaw *self);

/**
 * lf_law_get_fence_price:
 * @self: an #LfLaw
 * @session: the session
 * @item: a stolen item
 *
 * Returns: law.fence-rate percent of what a shop of the venue's quality
 *   (10 outside) would pay
 */
gint
lf_law_get_fence_price(
	LfLaw     *self,
	LfSession *session,
	LfItem    *item
);

/**
 * lf_law_fence:
 * @self: an #LfLaw
 * @session: the session
 * @items: (element-type LfItem): stolen items the player carries
 * @out_gold: (out) (optional): the gold paid
 * @error: return location for a #GError
 *
 * Sells stolen goods to a fence (lf_law_get_venue() %LF_LAW_VENUE_FENCE,
 * or anywhere with law.services-anywhere): the items leave the
 * inventory for good, the player gets their lf_law_get_fence_price()s;
 * %LF_HOOK_ITEM_FENCED per item (fields "uid", "name", "price").
 *
 * Returns: %TRUE when sold; %LF_ERROR_NOT_ALLOWED (no fence here, an
 *   item not stolen or not carried, law.stolen-goods off)
 */
gboolean
lf_law_fence(
	LfLaw      *self,
	LfSession  *session,
	GPtrArray  *items,
	gint       *out_gold,
	GError    **error
);

/**
 * lf_law_get_fence_stock_count:
 * @self: an #LfLaw
 *
 * Gaps (G10): the fences keep what they buy (lf_law_fence()), at most
 * %LF_LAW_FENCE_STOCK pieces, for sale again.
 *
 * Returns: the pieces for sale
 */
guint
lf_law_get_fence_stock_count(LfLaw *self);

/**
 * lf_law_get_fence_stock_item:
 * @self: an #LfLaw
 * @index: a piece, oldest first
 *
 * Returns: (transfer none) (nullable): the piece
 */
LfItem *
lf_law_get_fence_stock_item(
	LfLaw *self,
	guint  index
);

/**
 * lf_law_get_fence_stock_price:
 * @self: an #LfLaw
 * @index: a piece
 *
 * Returns: law.fence-markup percent of what the fence paid (at least 1),
 *   -1 for no such piece
 */
gint
lf_law_get_fence_stock_price(
	LfLaw *self,
	guint  index
);

/**
 * lf_law_buy_fenced:
 * @self: an #LfLaw
 * @session: the session (the player, the venue)
 * @index: a piece of the stock
 * @error: (nullable): a location for an error
 *
 * Buys a piece from a fence (lf_law_get_venue() %LF_LAW_VENUE_FENCE, or
 * law.services-anywhere): the gold goes, the piece comes into the pack
 * marked stolen in the region (fenced goods are still somebody's).
 *
 * Returns: %TRUE when bought; %LF_ERROR_NOT_ALLOWED with the reason (no
 *   fence here, no such piece, the gold, the pack)
 */
gboolean
lf_law_buy_fenced(
	LfLaw      *self,
	LfSession  *session,
	guint       index,
	GError    **error
);

/**
 * lf_law_confiscate:
 * @self: an #LfLaw
 * @session: the session
 *
 * The court takes every stolen piece the player carries (a guilty
 * verdict calls it by itself).
 *
 * Returns: the number of stacks taken
 */
guint
lf_law_confiscate(
	LfLaw     *self,
	LfSession *session
);

/* --- the page --- */

/**
 * lf_law_describe:
 * @self: an #LfLaw
 * @session: the session (region names, legal reputations, guilds)
 *
 * The visible-law page's lines: every region the player has dealings
 * with (a bounty, a banishment, a legal reputation other than 0, the
 * region they stand in) with its laws, the standing, the bounty and the
 * banishment; the community service; the guild probations; the stolen
 * goods carried; the services where the player stands.
 *
 * Returns: (transfer full) (array zero-terminated=1): the lines
 */
gchar **
lf_law_describe(
	LfLaw     *self,
	LfSession *session
);

/* --- state --- */

/**
 * lf_law_reset:
 * @self: an #LfLaw
 *
 * Nothing owed, no banishment terms, no probation, nothing stolen.
 */
void
lf_law_reset(LfLaw *self);

/**
 * lf_law_save_state:
 * @self: an #LfLaw
 *
 * `a{sv}`: "version" (u), "bounties" (`a(iii)`: region, gold, crime),
 * "banished" (`a(it)`: region, the game second the term ends, 0 for
 * ever), "regions" (`a(ittii)`: region, last challenge, grace until,
 * penances, pardons), "deeds" (`a(it)`: region, the last deed's game
 * second), "service" (`a(iidt)`: region, crime, hours left, deadline;
 * at most one), "probation" (`a(it)`: faction, end) and "stolen"
 * (`a(ti)`: item uid, region).
 *
 * Returns: (transfer full): the state (not floating)
 */
GVariant *
lf_law_save_state(LfLaw *self);

/**
 * lf_law_restore_state:
 * @self: an #LfLaw
 * @state: a state of lf_law_save_state()
 * @error: return location for a #GError
 *
 * Everything is checked before anything changes.
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA leaves the law as
 *   it was
 */
gboolean
lf_law_restore_state(
	LfLaw     *self,
	GVariant  *state,
	GError   **error
);

G_END_DECLS

#endif /* LF_LAW_H */

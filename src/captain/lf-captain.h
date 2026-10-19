/*
 * lf-captain.h - Captain's Sea: the harbourmasters' contracts, letters
 * of marque, sea charts, trade goods, sailing cabins, detailed ships,
 * ocean holes and the Eltheric Ocean
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/captain.org, docs/sea/ocean.org).  Re-derived
 * from the described behaviour of the Captain's Sea, sailing cabins,
 * detailed ships and ocean holes mods (none of their code, numbers,
 * meshes or words).  The session's #LfCaptain rides on #LfSea's fleet
 * and harbours and adds, each behind an option (all off by default and
 * inert while sea.enabled is off):
 *
 *  - sea.captain: a harbourmaster's post at every harbour with a board
 *    of contracts (deliver, escort, hunt, survey), letters of marque, sea
 *    charts and the harbour's market of trade goods carried in the hold;
 *  - sea.cabins: the cog, the caravel and the carrack have a cabin to
 *    rest, save and keep things in (a custom interior);
 *  - sea.detailed-ships: rigging, shrouds, gun ports, a bowsprit, a
 *    crow's nest, pennants and lanterns lit at night, by distance;
 *  - sea.ocean-holes: diving into an ocean hole leads into a drowned
 *    dungeon, flooded to its roof;
 *  - sea.open-ocean: the Eltheric Ocean past the map's edge.
 *
 * Saved in its own section "captain" (version 1).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CAPTAIN_H
#define LF_CAPTAIN_H

#include <glib-object.h>
#include "lf-types.h"
#include "session/lf-session.h"
#include "assets/lf-assets.h"
#include "items/lf-container.h"
#include "sea/lf-sea.h"
#include "captain/lf-sea-objective.h"
#include "captain/lf-sea-trade.h"
#include "captain/lf-sea-contract.h"
#include "captain/lf-sea-chart.h"
#include "captain/lf-eltheric.h"

G_BEGIN_DECLS

/**
 * LF_CAPTAIN_SAVE_SECTION:
 *
 * The save section of Captain's Sea (version 1): contracts, letters,
 * charts known, the holds' goods, the markets' pressure, the lockers,
 * the islands visited, the wrecks searched and the drowned dungeon.
 */
#define LF_CAPTAIN_SAVE_SECTION "captain"

/**
 * LF_CAPTAIN_CABIN:
 *
 * The custom interiors' prefix of the cabins ("cabin:SHIP").
 */
#define LF_CAPTAIN_CABIN "cabin"

/**
 * LF_CAPTAIN_REACH:
 *
 * Metres from a harbourmaster's post the player activates it from.
 */
#define LF_CAPTAIN_REACH (5.0)

/**
 * LF_CAPTAIN_TURN_IN_REACH:
 *
 * Metres from a contract's return point (a quay head) it is paid at.
 */
#define LF_CAPTAIN_TURN_IN_REACH (150.0)

/**
 * LF_CAPTAIN_ESCORT_REACH:
 *
 * Metres the escorted merchantman keeps sailing while the player's ship
 * is this near; farther, she waits.
 */
#define LF_CAPTAIN_ESCORT_REACH (300.0)

/**
 * LF_CAPTAIN_SURVEY_REACH:
 *
 * Metres from a survey's point it is sounded at.
 */
#define LF_CAPTAIN_SURVEY_REACH (80.0)

/**
 * LF_CAPTAIN_DIVE_REACH:
 *
 * Metres from an ocean hole or a wreck a diver near the seabed finds it.
 */
#define LF_CAPTAIN_DIVE_REACH (14.0)

/**
 * LF_CAPTAIN_FLOOD_LEVEL:
 *
 * The classic level marking the drowned dungeon's water region (as
 * %LF_SEA_SURFACE_LEVEL marks the sea's).
 */
#define LF_CAPTAIN_FLOOD_LEVEL (-24001)

/**
 * LfCaptainOfferAction:
 * @LF_CAPTAIN_OFFER_CONTRACT: take a contract off the board
 * @LF_CAPTAIN_OFFER_LETTER: buy the kingdom's letter of marque
 * @LF_CAPTAIN_OFFER_CHART: buy a sea chart
 * @LF_CAPTAIN_OFFER_BUY: buy a unit of a good into the ship here
 * @LF_CAPTAIN_OFFER_SELL: sell a unit of a good from the ship here
 *
 * A line of the harbourmaster's window.  Nicks "contract", "letter",
 * "chart", "buy", "sell".
 */
typedef enum {
	LF_CAPTAIN_OFFER_CONTRACT,
	LF_CAPTAIN_OFFER_LETTER,
	LF_CAPTAIN_OFFER_CHART,
	LF_CAPTAIN_OFFER_BUY,
	LF_CAPTAIN_OFFER_SELL
} LfCaptainOfferAction;

GType lf_captain_offer_action_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CAPTAIN_OFFER_ACTION (lf_captain_offer_action_get_type())

/**
 * LfMarqueVerdict:
 * @LF_MARQUE_FAIR_GAME: a pirate: anyone may attack her
 * @LF_MARQUE_LICENSED: a letter of marque of a kingdom at odds with her
 *   flag covers the attack (privateering)
 * @LF_MARQUE_PIRACY: no letter covers it: piracy, a crime in her
 *   kingdom's waters
 *
 * Whether an attack on a ship is lawful.  Nicks "fair-game",
 * "licensed", "piracy".
 */
typedef enum {
	LF_MARQUE_FAIR_GAME,
	LF_MARQUE_LICENSED,
	LF_MARQUE_PIRACY
} LfMarqueVerdict;

GType lf_marque_verdict_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MARQUE_VERDICT (lf_marque_verdict_get_type())

#define LF_TYPE_CAPTAIN_OFFER (lf_captain_offer_get_type())

/**
 * LfCaptainOffer:
 * @action: what taking it does
 * @label: its line
 * @price: gold paid (negative: earned)
 * @available: whether it can be taken now
 * @contract: (nullable): a contract's id
 * @region: a letter's region
 * @area: a chart's area
 * @good: a trade's good
 *
 * One line of the harbourmaster's window.  Reference counted.
 */
typedef struct {
	LfCaptainOfferAction  action;
	gchar                *label;
	gint                  price;
	gboolean              available;
	gchar                *contract;
	gint                  region;
	gint                  area;
	LfSeaGood             good;

	/*< private >*/
	gint                  ref_count;
} LfCaptainOffer;

GType
lf_captain_offer_get_type(void) G_GNUC_CONST;

/**
 * lf_captain_offer_ref:
 * @self: an offer
 *
 * Returns: (transfer full): @self
 */
LfCaptainOffer *
lf_captain_offer_ref(LfCaptainOffer *self);

/**
 * lf_captain_offer_unref:
 * @self: (transfer full): an offer
 */
void
lf_captain_offer_unref(LfCaptainOffer *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfCaptainOffer, lf_captain_offer_unref)

#define LF_TYPE_CAPTAIN (lf_captain_get_type())

G_DECLARE_FINAL_TYPE(LfCaptain, lf_captain, LF, CAPTAIN, GObject)

/**
 * LfCaptain:
 *
 * The session's Captain's Sea (see the file comment).  Signals:
 * #LfCaptain::changed (contracts, letters, charts, holds or lockers
 * changed), #LfCaptain::board-activated (a harbourmaster's post was
 * activated: the window opens on it), #LfCaptain::locker-opened (the
 * cabin's locker was opened: the loot window shows it) and
 * #LfCaptain::contract-finished (a contract was paid or failed).
 */

/**
 * lf_captain_attach:
 * @session: a session
 *
 * Creates the session's Captain's Sea once (the session calls it after
 * #LfSea): connects the hooks, the cabins' interior builder, the open
 * water, registers the save section and the map's markers.
 *
 * Returns: (transfer none): the session's captain
 */
LfCaptain *
lf_captain_attach(LfSession *session);

/**
 * lf_captain_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's captain
 */
LfCaptain *
lf_captain_get_for_session(LfSession *session);

/**
 * lf_captain_get_sea:
 * @self: the captain
 *
 * Returns: (transfer none) (nullable): the sea it rides on
 */
LfSea *
lf_captain_get_sea(LfCaptain *self);

/**
 * lf_captain_is_enabled:
 * @self: the captain
 * @option: a boolean option of the sea section ("sea-captain",
 *   "sea-cabins", "sea-detailed-ships", "sea-ocean-holes",
 *   "sea-open-ocean")
 *
 * Returns: %TRUE when sea.enabled and @option are both on
 */
gboolean
lf_captain_is_enabled(
	LfCaptain   *self,
	const gchar *option
);

/**
 * lf_captain_get_market:
 * @self: the captain
 *
 * Returns: (transfer none): the harbours' markets
 */
LfSeaMarket *
lf_captain_get_market(LfCaptain *self);

/**
 * lf_captain_get_day:
 * @self: the captain
 *
 * Returns: the absolute day of the session's clock (game seconds / 86400)
 */
guint64
lf_captain_get_day(LfCaptain *self);

/**
 * lf_captain_reset:
 * @self: the captain
 *
 * Forgets everything (a new game).
 */
void
lf_captain_reset(LfCaptain *self);

/* --- harbourmasters --- */

/**
 * lf_captain_get_post:
 * @self: the captain
 * @harbour: a harbour
 * @world_x: (out): world X of its harbourmaster's post
 * @world_z: (out): world Z
 *
 * The post stands at the quay's foot, across from the shipyard.
 */
void
lf_captain_get_post(
	LfCaptain       *self,
	const LfHarbour *harbour,
	gdouble         *world_x,
	gdouble         *world_z
);

/**
 * lf_captain_resolve_harbour:
 * @self: the captain
 * @id: (nullable): a harbour id ("X,Y", its map pixel)
 *
 * Returns: (transfer none) (nullable): the harbour, laid out by the sea
 *   on demand when not yet seen
 */
LfHarbour *
lf_captain_resolve_harbour(
	LfCaptain   *self,
	const gchar *id
);

/**
 * lf_captain_find_post:
 * @self: the captain
 * @reach: metres
 *
 * Returns: (transfer none) (nullable): the harbour whose harbourmaster's
 *   post is within @reach of the player
 */
LfHarbour *
lf_captain_find_post(
	LfCaptain *self,
	gdouble    reach
);

/**
 * lf_captain_get_destinations:
 * @self: the captain
 * @harbour: a harbour
 *
 * The other harbours a delivery or an escort from @harbour may go to:
 * the coastal towns within 40 map pixels.
 *
 * Returns: (transfer full) (element-type LfHarbour): the harbours
 */
GPtrArray *
lf_captain_get_destinations(
	LfCaptain       *self,
	const LfHarbour *harbour
);

/**
 * lf_captain_get_offers:
 * @self: the captain
 * @harbour: (nullable): a harbour id, %NULL for the one the player is at
 *
 * The harbourmaster's window: the board's contracts not yet taken, the
 * kingdom's letter of marque, the charts of the waters here and the
 * market (a unit of each good to buy into, and to sell from, the ship
 * lying here).  Empty with sea.captain off or away from a harbour.
 *
 * Returns: (transfer full) (element-type LfCaptainOffer): the lines
 */
GPtrArray *
lf_captain_get_offers(
	LfCaptain   *self,
	const gchar *harbour
);

/**
 * lf_captain_take_offer:
 * @self: the captain
 * @harbour: (nullable): a harbour id, %NULL for the one the player is at
 * @index: a line of lf_captain_get_offers()
 * @error: return location for a #GError
 *
 * Returns: %TRUE when taken; %LF_ERROR_NOT_FOUND for no such line,
 *   %LF_ERROR_NOT_ALLOWED when it cannot be taken (gold, room, a ship)
 */
gboolean
lf_captain_take_offer(
	LfCaptain    *self,
	const gchar  *harbour,
	guint         index,
	GError      **error
);

/* --- contracts --- */

/**
 * lf_captain_get_board:
 * @self: the captain
 * @harbour: a harbour id
 *
 * Returns: (transfer full) (element-type LfSeaContract): the harbour's
 *   board this period, without the contracts already taken
 */
GPtrArray *
lf_captain_get_board(
	LfCaptain   *self,
	const gchar *harbour
);

/**
 * lf_captain_get_contracts:
 * @self: the captain
 *
 * Returns: (transfer full) (element-type LfSeaContract): the player's
 *   contracts (active, then the last ones paid or failed)
 */
GPtrArray *
lf_captain_get_contracts(LfCaptain *self);

/**
 * lf_captain_find_contract:
 * @self: the captain
 * @id: a contract id
 *
 * Returns: (transfer none) (nullable): the player's contract
 */
LfSeaContract *
lf_captain_find_contract(
	LfCaptain   *self,
	const gchar *id
);

/**
 * lf_captain_accept_contract:
 * @self: the captain
 * @contract: an offered contract (from a board, or made by a script)
 * @error: return location for a #GError
 *
 * Takes it: a copy becomes the player's, active.  A delivery's
 * consignment is loaded into the player's ship at the contract's
 * origin (lf_captain_get_trade_ship()) and weighs her down until it is
 * delivered.
 *
 * Returns: %TRUE when taken; %LF_ERROR_NOT_ALLOWED when sea.captain is
 *   off, it is taken already, the deadline has passed, or a delivery has
 *   no ship there or no room in her
 */
gboolean
lf_captain_accept_contract(
	LfCaptain      *self,
	LfSeaContract  *contract,
	GError        **error
);

/**
 * lf_captain_abandon_contract:
 * @self: the captain
 * @id: an active contract's id
 * @error: return location for a #GError
 *
 * Gives it up: it fails (a consignment is handed back).
 *
 * Returns: %TRUE when given up; %LF_ERROR_NOT_FOUND otherwise
 */
gboolean
lf_captain_abandon_contract(
	LfCaptain    *self,
	const gchar  *id,
	GError      **error
);

/**
 * lf_captain_update_contracts:
 * @self: the captain
 *
 * One look at the active contracts (the session does it every tick):
 * deadlines, a consignment's ship at the destination, the escorted
 * merchantman's sailing, a survey's points, the turn-in at the return
 * point.
 */
void
lf_captain_update_contracts(LfCaptain *self);

/**
 * lf_captain_add_objective_source:
 * @self: the captain
 * @source: something that sinks ships (U15.2's naval combat)
 *
 * Listens to @source's #LfSeaObjectiveSource::ship-sunk and
 * #LfSeaObjectiveSource::ship-attacked (lf_captain_notify_ship_sunk(),
 * lf_captain_notify_ship_attacked()) until it is removed or finalized.
 */
void
lf_captain_add_objective_source(
	LfCaptain            *self,
	LfSeaObjectiveSource *source
);

/**
 * lf_captain_remove_objective_source:
 * @self: the captain
 * @source: a source added before
 */
void
lf_captain_remove_objective_source(
	LfCaptain            *self,
	LfSeaObjectiveSource *source
);

/**
 * lf_captain_notify_ship_attacked:
 * @self: the captain
 * @vessel: whose ship
 * @region: her flag's region, -1 for none
 * @world_x: world X
 * @world_z: world Z
 * @by_player: the player attacked her
 *
 * An attack by the player is judged (lf_captain_judge_attack()) and its
 * reputation applied: privateering under a letter raises the issuing
 * kingdom's regard and lowers her kingdom's; piracy costs the legal
 * reputation of her region and her kingdom's regard.
 *
 * Returns: the verdict (%LF_MARQUE_FAIR_GAME when not by the player)
 */
LfMarqueVerdict
lf_captain_notify_ship_attacked(
	LfCaptain   *self,
	LfSeaVessel  vessel,
	gint         region,
	gdouble      world_x,
	gdouble      world_z,
	gboolean     by_player
);

/**
 * lf_captain_notify_ship_sunk:
 * @self: the captain
 * @vessel: whose ship
 * @region: her flag's region, -1 for none
 * @world_x: world X
 * @world_z: world Z
 * @by_player: the player sank her
 *
 * A pirate sunk by the player counts for every active hunt; a sinking
 * by the player is judged as an attack too (once more, for the kill).
 */
void
lf_captain_notify_ship_sunk(
	LfCaptain   *self,
	LfSeaVessel  vessel,
	gint         region,
	gdouble      world_x,
	gdouble      world_z,
	gboolean     by_player
);

/**
 * lf_captain_describe_objective:
 * @self: the captain
 *
 * Returns: (transfer full) (nullable): the first active contract's line
 *   for the HUD (what is left, the bearing and distance, the days left),
 *   %NULL without one
 */
gchar *
lf_captain_describe_objective(LfCaptain *self);

/* --- letters of marque --- */

/**
 * lf_captain_has_letter:
 * @self: the captain
 * @region: a region index
 *
 * Returns: %TRUE when the player holds that kingdom's letter of marque
 */
gboolean
lf_captain_has_letter(
	LfCaptain *self,
	gint       region
);

/**
 * lf_captain_get_letters:
 * @self: the captain
 *
 * Returns: (transfer full) (element-type gint): the regions whose letters
 *   the player holds, ascending
 */
GArray *
lf_captain_get_letters(LfCaptain *self);

/**
 * lf_captain_get_letter_price:
 * @self: the captain
 * @region: a region index
 *
 * Returns: the gold a letter costs: 1500, less with a better standing
 *   with the kingdom (down to 750)
 */
gint
lf_captain_get_letter_price(
	LfCaptain *self,
	gint       region
);

/**
 * lf_captain_grant_letter:
 * @self: the captain
 * @region: a region index
 * @error: return location for a #GError
 *
 * The kingdom's letter of marque, without paying (scripts, the window
 * after paying).
 *
 * Returns: %TRUE when granted; %LF_ERROR_NOT_ALLOWED when held already
 *   or the kingdom thinks too ill of the player (standing below 0);
 *   %LF_ERROR_NOT_FOUND for a region without a kingdom
 */
gboolean
lf_captain_grant_letter(
	LfCaptain  *self,
	gint        region,
	GError    **error
);

/**
 * lf_captain_revoke_letter:
 * @self: the captain
 * @region: a region index
 *
 * Returns: %TRUE when a letter was held
 */
gboolean
lf_captain_revoke_letter(
	LfCaptain *self,
	gint       region
);

/**
 * lf_captain_judge_attack:
 * @self: the captain
 * @vessel: whose ship
 * @region: her flag's region, -1 for none
 *
 * Pirates are fair game; a kingdom's ship is a lawful prize under a
 * letter of a kingdom that counts hers an enemy (FACTION.TXT's
 * enemies), else her attack is piracy.  A letter of her own kingdom
 * never covers her.
 *
 * Returns: the verdict
 */
LfMarqueVerdict
lf_captain_judge_attack(
	LfCaptain   *self,
	LfSeaVessel  vessel,
	gint         region
);

/* --- charts --- */

/**
 * lf_captain_knows_chart:
 * @self: the captain
 * @area: an area (lf_sea_chart_area_for_pixel())
 *
 * Returns: %TRUE when the player has its chart
 */
gboolean
lf_captain_knows_chart(
	LfCaptain *self,
	gint       area
);

/**
 * lf_captain_get_chart_features:
 * @self: the captain
 * @area: an area
 *
 * Returns: (transfer full) (element-type LfSeaFeature): every feature of
 *   the area (its reefs, wrecks and holes, then the lanes between its
 *   harbours that are laid out), whether charted or not
 */
GPtrArray *
lf_captain_get_chart_features(
	LfCaptain *self,
	gint       area
);

/**
 * lf_captain_reveal_chart:
 * @self: the captain
 * @area: an area
 * @error: return location for a #GError
 *
 * The player has the area's chart: its features are known and marked
 * on the map (#LfMapModel's source "captain").
 *
 * Returns: %TRUE when newly revealed; %LF_ERROR_NOT_ALLOWED when known
 *   already, %LF_ERROR_NOT_FOUND for an area off the map
 */
gboolean
lf_captain_reveal_chart(
	LfCaptain  *self,
	gint        area,
	GError    **error
);

/**
 * lf_captain_get_known_features:
 * @self: the captain
 *
 * Returns: (transfer full) (element-type LfSeaFeature): the features of
 *   every chart the player has, plus the wrecks and holes found by
 *   diving
 */
GPtrArray *
lf_captain_get_known_features(LfCaptain *self);

/**
 * lf_captain_get_chart_price:
 * @self: the captain
 * @area: an area
 *
 * Returns: the gold its chart costs (200, and 40 a feature)
 */
gint
lf_captain_get_chart_price(
	LfCaptain *self,
	gint       area
);

/* --- trade --- */

/**
 * lf_captain_get_trade_ship:
 * @self: the captain
 * @harbour: a harbour id
 *
 * Returns: the player's ship goods are loaded into at @harbour: one
 *   berthed there, else the one at the helm within
 *   %LF_CAPTAIN_TURN_IN_REACH of its quay head; 0 for none
 */
guint
lf_captain_get_trade_ship(
	LfCaptain   *self,
	const gchar *harbour
);

/**
 * lf_captain_get_hold:
 * @self: the captain
 * @ship: an owned ship's id
 * @good: a good
 *
 * Returns: the units of @good in her hold (trade goods; a consignment
 *   is the contract's)
 */
guint
lf_captain_get_hold(
	LfCaptain *self,
	guint      ship,
	LfSeaGood  good
);

/**
 * lf_captain_get_hold_mass:
 * @self: the captain
 * @ship: an owned ship's id
 *
 * Returns: kilograms of trade goods and consignments aboard her
 */
gdouble
lf_captain_get_hold_mass(
	LfCaptain *self,
	guint      ship
);

/**
 * lf_captain_buy_goods:
 * @self: the captain
 * @harbour: (nullable): a harbour id, %NULL for the one the player is at
 * @good: a good
 * @units: how many (at least 1)
 * @error: return location for a #GError
 *
 * Buys at the harbour's price (lf_sea_market_quote()) into the trade
 * ship's hold; her cargo grows by the goods' weight; the market
 * remembers the want.
 *
 * Returns: %TRUE when bought; %LF_ERROR_NOT_ALLOWED without a ship
 *   here, room in her or the gold
 */
gboolean
lf_captain_buy_goods(
	LfCaptain    *self,
	const gchar  *harbour,
	LfSeaGood     good,
	guint         units,
	GError      **error
);

/**
 * lf_captain_sell_goods:
 * @self: the captain
 * @harbour: (nullable): a harbour id, %NULL for the one the player is at
 * @good: a good
 * @units: how many (at least 1)
 * @error: return location for a #GError
 *
 * Sells from the trade ship's hold at the harbour's price; the market
 * remembers the glut.
 *
 * Returns: %TRUE when sold; %LF_ERROR_NOT_ALLOWED without a ship here
 *   or those goods aboard
 */
gboolean
lf_captain_sell_goods(
	LfCaptain    *self,
	const gchar  *harbour,
	LfSeaGood     good,
	guint         units,
	GError      **error
);

/* --- cabins --- */

/**
 * lf_captain_has_cabin:
 * @self: the captain
 * @ship: an owned ship's id
 *
 * Returns: %TRUE for a cog, a caravel or a carrack (the boats and the
 *   sloop have no cabin)
 */
gboolean
lf_captain_has_cabin(
	LfCaptain *self,
	guint      ship
);

/**
 * lf_captain_enter_cabin:
 * @self: the captain
 * @error: return location for a #GError
 *
 * Steps into the cabin of the ship at the helm (or within reach): she
 * must lie at anchor or at a berth, or be all but still.  Inside the
 * player rests (no rented room needed), saves, and keeps things in the
 * ship's locker; the cabin's door leads back to her helm.
 *
 * Returns: %TRUE when inside; %LF_ERROR_NOT_ALLOWED with sea.cabins off,
 *   no ship with a cabin in reach, or a ship under way
 */
gboolean
lf_captain_enter_cabin(
	LfCaptain  *self,
	GError    **error
);

/**
 * lf_captain_leave_cabin:
 * @self: the captain
 * @error: return location for a #GError
 *
 * Back up on deck at the helm (as the cabin's door).
 *
 * Returns: %TRUE when out; %LF_ERROR_NOT_ALLOWED outside a cabin
 */
gboolean
lf_captain_leave_cabin(
	LfCaptain  *self,
	GError    **error
);

/**
 * lf_captain_get_cabin_ship:
 * @self: the captain
 *
 * Returns: the ship whose cabin the player is in, 0 elsewhere
 */
guint
lf_captain_get_cabin_ship(LfCaptain *self);

/**
 * lf_captain_get_locker:
 * @self: the captain
 * @ship: an owned ship's id
 *
 * Returns: (transfer none) (nullable): her locker, a sea chest the loot
 *   window opens (made on first use), %NULL for a ship without a cabin
 */
LfContainer *
lf_captain_get_locker(
	LfCaptain *self,
	guint      ship
);

/**
 * lf_captain_open_locker:
 * @self: the captain
 * @error: return location for a #GError
 *
 * Opens the locker of the cabin the player is in
 * (#LfCaptain::locker-opened; the windowed game shows it in the loot
 * window).
 *
 * Returns: %TRUE when opened; %LF_ERROR_NOT_ALLOWED outside a cabin
 */
gboolean
lf_captain_open_locker(
	LfCaptain  *self,
	GError    **error
);

/* --- ocean holes --- */

/**
 * lf_captain_get_holes_near:
 * @self: the captain
 * @world_x: world X
 * @world_z: world Z
 *
 * Returns: (transfer full) (element-type LfSeaFeature): the ocean holes
 *   of the point's map pixel and its eight neighbours, their dungeons
 *   resolved
 */
GPtrArray *
lf_captain_get_holes_near(
	LfCaptain *self,
	gdouble    world_x,
	gdouble    world_z
);

/**
 * lf_captain_dive_hole:
 * @self: the captain
 * @hole: an ocean hole
 * @error: return location for a #GError
 *
 * Down the hole into its drowned dungeon: the player arrives at the
 * dungeon's start, the whole dungeon flooded to its roof (its water
 * region at the top of the dungeon's bounds, %LF_CAPTAIN_FLOOD_LEVEL),
 * until the player leaves it.  The hole is known from then on.
 *
 * Returns: %TRUE when inside; %LF_ERROR_NOT_ALLOWED with
 *   sea.ocean-holes off; %LF_ERROR_NOT_FOUND for a hole without a
 *   dungeon; the world's error otherwise
 */
gboolean
lf_captain_dive_hole(
	LfCaptain     *self,
	LfSeaFeature  *hole,
	GError       **error
);

/**
 * lf_captain_is_flooded:
 * @self: the captain
 *
 * Returns: %TRUE in a dungeon entered through an ocean hole
 */
gboolean
lf_captain_is_flooded(LfCaptain *self);

/* --- the Eltheric Ocean --- */

/**
 * lf_captain_get_ocean_floor:
 * @self: the captain
 * @out_origin: (out caller-allocates) (optional) (array fixed-size=3):
 *   the engine point of its middle at the sea level
 *
 * The gaps unit: whether the floor under the open ocean stands in the
 * exterior's collision (sea.open-ocean, the player past the map's edge):
 * a square of static ground at the ocean's depth under the player.
 *
 * Returns: %TRUE while it does
 */
gboolean
lf_captain_get_ocean_floor(
	LfCaptain *self,
	gfloat    *out_origin
);

/**
 * lf_captain_in_open_ocean:
 * @self: the captain
 *
 * Returns: %TRUE while the player is out on the Eltheric Ocean
 */
gboolean
lf_captain_in_open_ocean(LfCaptain *self);

/**
 * lf_captain_island_visited:
 * @self: the captain
 * @island: an island id
 *
 * Returns: %TRUE when the player has set foot on it
 */
gboolean
lf_captain_island_visited(
	LfCaptain   *self,
	const gchar *island
);

/**
 * lf_captain_get_visited_islands:
 * @self: the captain
 *
 * Returns: (transfer full) (array zero-terminated=1): the islands set
 *   foot on, sorted
 */
gchar **
lf_captain_get_visited_islands(LfCaptain *self);

/**
 * lf_captain_update:
 * @self: the captain
 *
 * One tick's look (the session's pre-update hook): the contracts, the
 * open ocean (crossing the edge, its bound, its weather, the islands'
 * ground and shores, setting foot on one), a diver at a wreck or an
 * ocean hole, the drowned dungeon's water.
 */
void
lf_captain_update(LfCaptain *self);

/* --- saves --- */

/**
 * lf_captain_save_state:
 * @self: the captain
 *
 * Returns: (transfer floating): the section's `a{sv}`
 */
GVariant *
lf_captain_save_state(LfCaptain *self);

/**
 * lf_captain_restore_state:
 * @self: the captain
 * @state: a lf_captain_save_state() value
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; nothing changes on %LF_ERROR_INVALID_DATA
 */
gboolean
lf_captain_restore_state(
	LfCaptain  *self,
	GVariant   *state,
	GError    **error
);

/* --- presentation --- */

/**
 * lf_captain_draw:
 * @self: the captain
 * @assets: (nullable): the session's assets
 * @eye: (array fixed-size=3): the camera's engine position
 * @time: seconds, for the motion
 *
 * The 3D pass (after #LfSea's shapes): the harbourmasters' posts, the
 * escorted merchantman, the detailed ships' rigging and lanterns
 * (sea.detailed-ships), the islands of the open ocean with their camp
 * or ruin.  Needs the GPU.
 */
void
lf_captain_draw(
	LfCaptain    *self,
	LfAssets     *assets,
	const gfloat *eye,
	gdouble       time
);

/**
 * lf_captain_get_detail_level:
 * @metres: a ship's distance from the eye
 *
 * The detailed ships' levels of detail: 3 (everything: rigging lines,
 * shrouds, ratlines, gun ports, lanterns, pennants) within 120 m, 2 (the
 * stays, gun ports and lanterns) within 400 m, 1 (the lanterns) within
 * 1200 m, 0 beyond.
 *
 * Returns: the level
 */
guint
lf_captain_get_detail_level(gdouble metres);

/**
 * lf_captain_release_gpu:
 * @self: the captain
 */
void
lf_captain_release_gpu(LfCaptain *self);

/* --- detailed ships: models and walkable decks --- */

/**
 * LF_CAPTAIN_SHIP_MODEL_PREFIX:
 *
 * The added-model names of the ships (docs/mods/models.org): a mod's
 * =models/ship-sloop.glb= (the class's nick after the prefix) replaces
 * the built-in sloop through the asset store's #LfModelRegistry.
 */
#define LF_CAPTAIN_SHIP_MODEL_PREFIX "ship-"

/**
 * LF_CAPTAIN_DECK_REACH:
 *
 * Metres from the player within which ships have walkable decks in the
 * collision world.
 */
#define LF_CAPTAIN_DECK_REACH (150.0)

/**
 * LF_CAPTAIN_DECK_LOAD_ID:
 *
 * The load ids of the decks' collision objects: this plus the ship's
 * id (far above the scenes' FNV ids' usual values and the lockers').
 */
#define LF_CAPTAIN_DECK_LOAD_ID (G_GUINT64_CONSTANT(0xdec0000000000000))

/**
 * LF_CAPTAIN_NAVAL_DECK_FLAG:
 *
 * Or'd into a naval id to name an AI ship's deck where a deck key is
 * wanted (lf_captain_get_deck_transform(), lf_captain_deck_to_engine()):
 * the gaps unit gives the AI ships near the player decks in the
 * collision world too, the ones a deck boarding fights on.
 */
#define LF_CAPTAIN_NAVAL_DECK_FLAG (0x40000000u)

/**
 * lf_captain_build_ship_model:
 * @table: the ship table
 * @klass: the ship's class
 *
 * The built-in model of a class, our own: the hull's planking in two
 * strakes over a painted wale, the flat deck with the deck's origin at
 * the model's origin (engine metres, +Z towards the bow, the keel at
 * minus the type's depth), the transom, bulwarks with their rail (a
 * gunwale on the rowboat), the cargo hatch and the mast steps, and on
 * the cog, the caravel and the carrack a raised quarterdeck with steps
 * up to it, a rail round it and the cabin's door under it.  The mesh is
 * in Daggerfall units like every model (docs/mods/models.org): colour
 * materials, collision its own triangles.
 *
 * Returns: (transfer full): the model
 */
LfMesh *
lf_captain_build_ship_model(
	LfShipTable *table,
	LfShipClass  klass
);

/**
 * lf_captain_get_ship_model:
 * @self: the captain
 * @klass: the ship's class
 *
 * The model a class draws and walks on: the added model named
 * %LF_CAPTAIN_SHIP_MODEL_PREFIX and the class's nick (a registration
 * or a mod's =models/ship-NICK.glb= through the asset store's model
 * registry; a broken file is a warning), else the built-in
 * (lf_captain_build_ship_model()).  Resolved once per class until a new
 * game or a load.
 *
 * Returns: (transfer none) (nullable): the model, %NULL without a ship
 *   table
 */
LfMesh *
lf_captain_get_ship_model(
	LfCaptain   *self,
	LfShipClass  klass
);

/**
 * lf_captain_get_deck_geometry:
 * @self: the captain
 * @klass: a ship class
 *
 * The collision triangles a ship of @klass puts into the world (in her
 * deck's frame): her model's, and with the built-in model a post round
 * each mast to its height (the gaps unit: the masts collide).
 *
 * Returns: (transfer none) (nullable): the triangles, %NULL for none
 */
LfCollisionGeometry *
lf_captain_get_deck_geometry(
	LfCaptain   *self,
	LfShipClass  klass
);

/**
 * lf_captain_get_deck_transform:
 * @self: the captain
 * @ship: a ship's id
 * @out: (out caller-allocates): the engine transform of her deck's
 *   frame (the model's origin)
 *
 * Her place at sea level plus her freeboard, turned to her heading (the
 * sea's bob and heel are left out: the deck one walks on stays level).
 *
 * Returns: %TRUE outside, for a ship of the fleet
 */
gboolean
lf_captain_get_deck_transform(
	LfCaptain   *self,
	guint        ship,
	LfTransform *out
);

/**
 * lf_captain_get_deck_count:
 * @self: the captain
 *
 * Returns: the ships whose decks are in the exterior's collision world
 *   now (those within %LF_CAPTAIN_DECK_REACH of the player, not wrecked,
 *   while sea.detailed-ships is on)
 */
guint
lf_captain_get_deck_count(LfCaptain *self);

/**
 * lf_captain_get_deck_ship:
 * @self: the captain
 *
 * Returns: the ship whose deck the player stands on (not at her helm),
 *   0 for none
 */
guint
lf_captain_get_deck_ship(LfCaptain *self);

/**
 * lf_captain_step_on_deck:
 * @self: the captain
 * @error: return location for a #GError
 *
 * Leaves the helm onto her deck, beside it (the Activate at the helm
 * with sea.detailed-ships on, unless a free berth is near: then she
 * docks as always).  Under way with hands aboard, the mate holds her
 * course and her sails while the player walks; without hands she
 * drifts.  The player away from her deck, the mate drops her anchor.
 *
 * Returns: %TRUE when the player stands on her deck; %FALSE with
 *   %LF_ERROR_NOT_ALLOWED (detailed ships off, not at a helm, a wreck,
 *   no deck in the collision world)
 */
gboolean
lf_captain_step_on_deck(
	LfCaptain  *self,
	GError    **error
);

/**
 * lf_captain_deck_to_engine:
 * @self: the captain
 * @key: a fleet ship's id, or a naval id with %LF_CAPTAIN_NAVAL_DECK_FLAG
 * @local: (array fixed-size=3): a point of her deck's frame (metres, +Z
 *   to the bow)
 * @out: (out caller-allocates) (array fixed-size=3): the engine point
 *
 * Returns: %TRUE outside for a ship that exists
 */
gboolean
lf_captain_deck_to_engine(
	LfCaptain    *self,
	guint         key,
	const gfloat *local,
	gfloat       *out
);

/**
 * lf_captain_deck_from_engine:
 * @self: the captain
 * @key: a fleet ship's id, or a naval id with %LF_CAPTAIN_NAVAL_DECK_FLAG
 * @engine: (array fixed-size=3): an engine point
 * @local: (out caller-allocates) (array fixed-size=3): the point in her
 *   deck's frame
 *
 * Returns: %TRUE outside for a ship that exists
 */
gboolean
lf_captain_deck_from_engine(
	LfCaptain    *self,
	guint         key,
	const gfloat *engine,
	gfloat       *local
);

/**
 * lf_captain_has_deck:
 * @self: the captain
 * @key: a fleet ship's id, or a naval id with %LF_CAPTAIN_NAVAL_DECK_FLAG
 *
 * Returns: %TRUE when her deck is in the exterior's collision world now
 */
gboolean
lf_captain_has_deck(
	LfCaptain *self,
	guint      key
);

/**
 * lf_captain_get_deck_span:
 * @self: the captain
 * @klass: a ship class
 * @out_z_min: (out) (optional): the main deck's after end (metres along
 *   her length, clear of a quarterdeck and its steps)
 * @out_z_max: (out) (optional): its forward end
 * @out_half: (out) (optional): the walkable half width at the entry
 *   ports (clear of the bulwarks)
 * @out_port_z: (out) (optional): where the entry ports are along her
 *   length (an opening in each bulwark)
 *
 * Where a crew can stand and cross: the deck fight's places.
 *
 * Returns: %TRUE for a class of the table
 */
gboolean
lf_captain_get_deck_span(
	LfCaptain   *self,
	LfShipClass  klass,
	gfloat      *out_z_min,
	gfloat      *out_z_max,
	gfloat      *out_half,
	gfloat      *out_port_z
);

/**
 * lf_captain_get_naval_deck:
 * @self: the captain
 *
 * Returns: the naval id of the AI ship whose deck the player's feet are
 *   on, 0 for none
 */
guint
lf_captain_get_naval_deck(LfCaptain *self);

/**
 * lf_captain_near_cabin_door:
 * @self: the captain
 *
 * Returns: the ship whose cabin door the player stands at on her deck
 *   (within 2 m, sea.cabins on), 0 for none
 */
guint
lf_captain_near_cabin_door(LfCaptain *self);

G_END_DECLS

#endif /* LF_CAPTAIN_H */

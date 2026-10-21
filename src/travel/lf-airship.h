/*
 * lf-airship.h - one flyable airship, sold and chartered in the major cities
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.4). travel.airships and travel.air-traffic. The behaviour is
 * re-derived; no mod code, number, mesh or text is used. Come Sail Away
 * stays in LfSea. See docs/travel/airships.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_AIRSHIP_H
#define LF_AIRSHIP_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_AIRSHIP_SAVE_SECTION:
 *
 * Save section for the owned airship. Version 1. Absent on an older
 * save, which is the classic state (no airship). Does not bump
 * transport or sea.
 */
#define LF_AIRSHIP_SAVE_SECTION "airship"

/**
 * LF_AIRSHIP_PRICE:
 *
 * Gold a shipwright charges for the one airship. Our price.
 */
#define LF_AIRSHIP_PRICE (50000)

/**
 * LF_AIRSHIP_CHARTER:
 *
 * Gold a charter desk charges for one passage. Our price.
 */
#define LF_AIRSHIP_CHARTER (800)

/**
 * LF_AIRSHIP_SPEED:
 *
 * Map pixels per second of a flight chosen on the travel map.
 */
#define LF_AIRSHIP_SPEED (16.0)

/**
 * LF_AIRSHIP_DECK_HALF_X:
 *
 * Half the walkable deck's width, in metres, while a flight is underway.
 */
#define LF_AIRSHIP_DECK_HALF_X (3.0)

/**
 * LF_AIRSHIP_DECK_HALF_Z:
 *
 * Half the walkable deck's length, in metres, while a flight is underway.
 */
#define LF_AIRSHIP_DECK_HALF_Z (6.0)

/**
 * LF_AIRSHIP_DECK_HEIGHT:
 *
 * Height of the walkable deck volume, in metres.
 */
#define LF_AIRSHIP_DECK_HEIGHT (0.4)

/**
 * LF_AIRSHIP_TRAFFIC_COUNT:
 *
 * How many other airships cross the bay while travel.air-traffic is on.
 * None of them can be boarded.
 */
#define LF_AIRSHIP_TRAFFIC_COUNT (3)

/**
 * LF_AIRSHIP_HOLD_ITEM:
 *
 * Name of a piece of cargo the hold stores. Our name, no imported icon.
 */
#define LF_AIRSHIP_HOLD_ITEM "Stowed Goods"

/**
 * LF_AIRSHIP_TRADE_BUY:
 *
 * The shipwright's buy-window token for the ship itself. Price 0: the
 * sale charges %LF_AIRSHIP_PRICE inside lf_airship_buy().
 */
#define LF_AIRSHIP_TRADE_BUY "Airship"

/**
 * LF_AIRSHIP_TRADE_CHARTER:
 *
 * The shipwright's token for one passage. The sale charges
 * %LF_AIRSHIP_CHARTER inside lf_airship_charter().
 */
#define LF_AIRSHIP_TRADE_CHARTER "Charter Passage"

/**
 * LF_AIRSHIP_TRADE_BOARD:
 *
 * The shipwright's token for stepping aboard the owned ship. It spends
 * nothing; lf_airship_board() does the step.
 */
#define LF_AIRSHIP_TRADE_BOARD "Board the Airship"

#define LF_TYPE_AIRSHIP (lf_airship_get_type())

G_DECLARE_FINAL_TYPE(LfAirship, lf_airship, LF, AIRSHIP, GObject)

/**
 * lf_airship_attach:
 * @session: a session whose gameplay objects exist
 *
 * Attaches the airship object (once) and registers the "airship" save
 * section. The options are read on each sale and each tick, so attaching
 * while they are off changes nothing until one is turned on.
 *
 * Returns: (transfer none): the session's object
 */
LfAirship *
lf_airship_attach(LfSession *session);

/**
 * lf_airship_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the object, or %NULL before attach
 */
LfAirship *
lf_airship_get_for_session(LfSession *session);

/**
 * lf_airship_buy:
 * @self: an #LfAirship
 * @city: the city whose shipwright is selling
 * @error: return location for a #GError
 *
 * Buys the one airship in Daggerfall, Wayrest or Sentinel when
 * travel.airships is on and the player can pay. Does not board.
 * "Sentinel Docks" is not a major city. A second purchase does not
 * spend the gold.
 *
 * Returns: %TRUE when the player now owns the ship
 */
gboolean
lf_airship_buy(
	LfAirship    *self,
	const gchar  *city,
	GError      **error
);

/**
 * lf_airship_charter:
 * @self: an #LfAirship
 * @city: the city whose charter desk is selling
 * @error: return location for a #GError
 *
 * Pays for one passage and steps aboard. Does not set ownership. Refuses
 * when the player already owns the ship or is already aboard. The passage
 * is not saved.
 *
 * Returns: %TRUE when the player is aboard a chartered passage
 */
gboolean
lf_airship_charter(
	LfAirship    *self,
	const gchar  *city,
	GError      **error
);

/**
 * lf_airship_board:
 * @self: an #LfAirship
 *
 * Steps aboard the owned ship when travel.airships is on.
 *
 * Returns: %TRUE when the player is aboard
 */
gboolean
lf_airship_board(LfAirship *self);

/**
 * lf_airship_get_owned:
 * @self: an #LfAirship
 *
 * Returns: %TRUE when the player owns the ship
 */
gboolean
lf_airship_get_owned(LfAirship *self);

/**
 * lf_airship_get_aboard:
 * @self: an #LfAirship
 *
 * Returns: %TRUE while the player is aboard for a flight
 */
gboolean
lf_airship_get_aboard(LfAirship *self);

/**
 * lf_airship_get_in_transit:
 * @self: an #LfAirship
 *
 * Returns: %TRUE while a real-time flight is underway
 */
gboolean
lf_airship_get_in_transit(LfAirship *self);

/**
 * lf_airship_get_progress:
 * @self: an #LfAirship
 *
 * Returns: 0 while no flight is underway, else the fraction of the
 *   current leg already flown (0..1)
 */
gdouble
lf_airship_get_progress(LfAirship *self);

/**
 * lf_airship_get_city:
 * @self: an #LfAirship
 *
 * Returns: (transfer none) (nullable): the city the ship was bought in
 */
const gchar *
lf_airship_get_city(LfAirship *self);

/**
 * lf_airship_get_map:
 * @self: an #LfAirship
 * @map_x: (out) (optional): map pixel X where the ship is
 * @map_y: (out) (optional): map pixel Y
 */
void
lf_airship_get_map(
	LfAirship *self,
	gint      *map_x,
	gint      *map_y
);

/**
 * lf_airship_deck_contains:
 * @self: an #LfAirship
 * @x: engine X
 * @y: engine Y
 * @z: engine Z
 *
 * The deck volume is walkable only while a flight is underway:
 * |x| <= %LF_AIRSHIP_DECK_HALF_X, |z| <= %LF_AIRSHIP_DECK_HALF_Z, and y
 * from the deck's base up to %LF_AIRSHIP_DECK_HEIGHT above it. The base
 * is 0 in dungeons and interiors; outside it sits just above the highest
 * ground under the deck. The same slab is added to the collision world
 * for that transit, the player is placed on it, and it is removed on
 * arrival.
 *
 * Returns: %TRUE when that point is on the deck during a flight
 */
gboolean
lf_airship_deck_contains(
	LfAirship *self,
	gfloat     x,
	gfloat     y,
	gfloat     z
);

/**
 * lf_airship_get_hold:
 * @self: an #LfAirship
 *
 * Returns: (transfer none): the loot hold, an ordinary container
 */
LfContainer *
lf_airship_get_hold(LfAirship *self);

/**
 * lf_airship_make_hold_item:
 * @self: an #LfAirship
 * @error: return location for a #GError
 *
 * Builds one piece of hold cargo on the airship's own item table.
 *
 * Returns: (transfer full) (nullable): the item, or %NULL with @error
 */
LfItem *
lf_airship_make_hold_item(
	LfAirship  *self,
	GError    **error
);

/**
 * lf_airship_get_traffic_count:
 * @self: an #LfAirship
 *
 * Returns: %LF_AIRSHIP_TRAFFIC_COUNT when travel.air-traffic is on, else 0
 */
guint
lf_airship_get_traffic_count(LfAirship *self);

/**
 * lf_airship_traffic_boardable:
 * @self: an #LfAirship
 * @index: a traffic index
 *
 * Other airships are never boarded.
 *
 * Returns: %FALSE
 */
gboolean
lf_airship_traffic_boardable(
	LfAirship *self,
	guint      index
);

/**
 * lf_airship_get_traffic_position:
 * @self: an #LfAirship
 * @index: a traffic index
 * @map_x: (out): map pixel X
 * @map_y: (out): map pixel Y
 *
 * Where one of the crossing airships is. They move while the option is on.
 *
 * Returns: %FALSE when the option is off or @index is out of range
 */
gboolean
lf_airship_get_traffic_position(
	LfAirship *self,
	guint      index,
	gint      *map_x,
	gint      *map_y
);

/**
 * lf_airship_shipwright_here:
 * @self: an #LfAirship
 *
 * %TRUE when travel.airships is on and the city remembered from
 * location-enter (or the live location, when none was remembered) is
 * Daggerfall, Wayrest or Sentinel. "Sentinel Docks" is not one of them.
 *
 * Returns: whether a shipwright sells here
 */
gboolean
lf_airship_shipwright_here(LfAirship *self);

/**
 * lf_airship_add_to_stock:
 * @session: the session
 * @stock: a shop's stock
 * @building_type: the building's type
 *
 * A ship building, while travel.airships is on, gains the service tokens
 * the player can use: the ship when they do not own one, a charter when
 * they own none and are not aboard, boarding when they own one and are
 * not aboard. Any other building is left alone. The tokens cost nothing
 * on the shelf; the sale functions charge the real price.
 */
void
lf_airship_add_to_stock(
	LfSession        *session,
	LfItemCollection *stock,
	gint              building_type
);

/**
 * lf_airship_fulfill_purchase:
 * @session: the session
 * @stock: the shop stock the token came from
 * @items: (element-type LfItem): the basket
 * @error: return location for a #GError
 *
 * The trade window's buy path. A basket that is not one airship token
 * is left to the shop. One token is removed and lf_airship_buy(),
 * lf_airship_charter() or lf_airship_board() does the real work. A mixed
 * basket is refused.
 *
 * Returns: -1 when the basket is not ours, 0 when the sale failed, 1
 *   when this function handled it
 */
gint
lf_airship_fulfill_purchase(
	LfSession         *session,
	LfItemCollection  *stock,
	GPtrArray         *items,
	GError           **error
);

/**
 * lf_airship_get_drawn_traffic:
 * @self: an #LfAirship
 * @index: a traffic index
 * @map_x: (out) (optional): map pixel X the pre-update hook stored
 * @map_y: (out) (optional): map pixel Y
 *
 * Only what the pre-update hook stored for the travel map. Empty until
 * that hook has run with travel.air-traffic on. The formula in
 * lf_airship_get_traffic_position() is unchanged.
 *
 * Returns: %FALSE when the hook has stored nothing at @index
 */
gboolean
lf_airship_get_drawn_traffic(
	LfAirship *self,
	guint      index,
	gint      *map_x,
	gint      *map_y
);

G_END_DECLS

#endif /* LF_AIRSHIP_H */

/*
 * lf-server-crafting.h - online professions, the notice board and
 * crafting orders on the realm server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.2.  #LfServerCrafting runs on the server's thread beside
 * #LfServerMarket and shares its ledger store and clock.  Each account's
 * realm professions are an #LfProfessions kept in a crafter record
 * (skills, ranks, specialisations, recipes); the realm materials are
 * fungible balances in the ledger ("m-MATERIAL-TIER", beside the coins
 * of the purse).  The server rolls every gather and every craft
 * (lf_professions_gather(), lf_professions_roll_craft()); an item product
 * is a product ticket minted in the ledger and delivered through the
 * market's mailbox.  Crafting orders are libregnum work orders
 * (lrg_mmo_market_order_create() .. _settle()): the reagents and the fee
 * are escrowed when posted, exactly one crafter holds an order at a
 * time, fulfilling it is one ledger commit.  The board record indexes
 * the open orders.  Every change of the ledger is planned in the
 * crafter's journal first and finished at the start after a crash.
 * See docs/online/crafting.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_CRAFTING_H
#define LF_SERVER_CRAFTING_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-online-crafting.h"
#include "online/lf-server-market.h"

G_BEGIN_DECLS

/**
 * LF_SERVER_CRAFTING_HOUSE:
 *
 * The ledger account that collects the cut of crafting orders' fees.
 */
#define LF_SERVER_CRAFTING_HOUSE "house-crafting"

/**
 * LF_SERVER_CRAFTING_JOURNAL_SIZE:
 *
 * Finished results a crafter record keeps per account (for RESOLVE).
 */
#define LF_SERVER_CRAFTING_JOURNAL_SIZE (32)

#define LF_TYPE_SERVER_CRAFTING (lf_server_crafting_get_type())
G_DECLARE_FINAL_TYPE(LfServerCrafting, lf_server_crafting, LF, SERVER_CRAFTING, GObject)

/**
 * lf_server_crafting_new:
 * @server: the server (not referenced: the server owns it)
 * @store: the server's store
 * @config: the server's configuration (the crafting-* keys)
 * @market: the server's market (its clock, authority and mailboxes)
 * @error: return location for a #GError
 *
 * Loads the board and finishes what a crash left half done: planned
 * crafts of the accounts the realm's "crafting" section names, orders
 * written but never created, orders closed in the ledger but still on
 * the board.
 *
 * Returns: (transfer full) (nullable): the crafting service
 */
LfServerCrafting *
lf_server_crafting_new(
	LfServer        *server,
	LfServerStore   *store,
	LfServerConfig  *config,
	LfServerMarket  *market,
	GError         **error
);

/**
 * lf_server_crafting_handle:
 * @self: an #LfServerCrafting
 * @account: the verified sender
 * @payload: a validated %LF_ONLINE_OPCODE_CRAFT payload
 *
 * Acts on one craft request and answers it.
 */
void
lf_server_crafting_handle(
	LfServerCrafting *self,
	const gchar      *account,
	GVariant         *payload
);

/**
 * lf_server_crafting_set_world:
 * @self: an #LfServerCrafting
 * @world: (nullable): what the realm knows of its rooms' gather spots
 *   and stations, %NULL for nothing (gathers bounded by the cool-down,
 *   stations not required)
 *
 * From now on a gather of a placed node is checked against the player's
 * room (the spot, its reach from the authoritative position, the place
 * the node grows in, the server's own respawn timer) and a craft, an
 * order's fulfilment or a writ that needs a station against the room's
 * building (docs/online/crafting.org, "Where").  Rooms are described
 * once and remembered.
 */
void
lf_server_crafting_set_world(
	LfServerCrafting      *self,
	LfServerCraftingWorld *world
);

/**
 * lf_server_crafting_sweep:
 * @self: an #LfServerCrafting
 *
 * Settles orders whose time ran out (escrow and fee back to the
 * requester), at most once a second of the market clock.
 *
 * Returns: the orders settled
 */
guint
lf_server_crafting_sweep(LfServerCrafting *self);

/**
 * lf_server_crafting_get_materials:
 * @self: an #LfServerCrafting
 * @account: an account
 * @material: a material id
 * @tier: its tier
 *
 * Returns: the units in the account's realm materials, -1 on an error
 */
gint64
lf_server_crafting_get_materials(
	LfServerCrafting *self,
	const gchar      *account,
	const gchar      *material,
	LfItemTier        tier
);

/**
 * lf_server_crafting_grant_materials:
 * @self: an #LfServerCrafting
 * @account: an account
 * @material: a known material id
 * @tier: its tier
 * @count: positive units
 * @operation: a durable operation id (a repeat is a no-op)
 * @error: return location for a #GError
 *
 * The administrator's grant (and the tests'): materials straight into an
 * account's realm materials.
 *
 * Returns: %TRUE when granted (or already)
 */
gboolean
lf_server_crafting_grant_materials(
	LfServerCrafting  *self,
	const gchar       *account,
	const gchar       *material,
	LfItemTier         tier,
	gint64             count,
	const gchar       *operation,
	GError           **error
);

/**
 * lf_server_crafting_get_professions:
 * @self: an #LfServerCrafting
 * @account: an account
 * @error: return location for a #GError
 *
 * The account's realm professions (loaded from its crafter record, or new
 * and empty).  The server owns them; change them only through requests.
 *
 * Returns: (transfer none) (nullable): the professions
 */
LfProfessions *
lf_server_crafting_get_professions(
	LfServerCrafting  *self,
	const gchar       *account,
	GError           **error
);

/**
 * lf_server_crafting_get_order_count:
 * @self: an #LfServerCrafting
 *
 * Returns: the open orders on the board
 */
guint
lf_server_crafting_get_order_count(LfServerCrafting *self);

/**
 * lf_server_crafting_get_order:
 * @self: an #LfServerCrafting
 * @order: an order id
 *
 * Returns: (transfer full) (nullable): the board entry (a{sv}), %NULL
 *   when the board has no such order
 */
GVariant *
lf_server_crafting_get_order(
	LfServerCrafting *self,
	const gchar      *order
);

/**
 * lf_server_crafting_writ_recipe:
 * @professions: the account's realm professions
 * @profession: a profession id
 * @day: the realm day (Unix seconds / 86400)
 *
 * The recipe of a profession's writ on @day for this crafter: one of the
 * profession's recipes the crafter can reach, chosen by the day.
 *
 * Returns: (transfer none) (nullable): the recipe id, %NULL when the
 *   crafter knows no recipe of it
 */
const gchar *
lf_server_crafting_writ_recipe(
	LfProfessions *professions,
	const gchar   *profession,
	gint64         day
);

/**
 * lf_server_get_crafting:
 * @server: an #LfServer
 *
 * Returns: (transfer none) (nullable): the server's crafting service (an
 *   #LfServer method declared here, beside the type it returns)
 */
LfServerCrafting *
lf_server_get_crafting(LfServer *server);

/**
 * lf_server_crafting_place_station:
 * @self: an #LfServerCrafting
 * @room: a room key
 * @station: a station of the professions table (an anvil, a forge ...)
 * @position: (array fixed-size=3): where it stands, the room's frame
 * @error: return location for a #GError
 *
 * The gaps unit (M18 knew no stations scripts place): a station stands in
 * @room on the realm, as a server mod puts one there
 * (lf.server.place_station()).  A craft needing it is allowed within reach
 * of it in a room the crafting world describes, as in a building that
 * holds it.  Runtime only: a mod places its stations again at start.
 *
 * Returns: %TRUE when placed; %LF_ERROR_NOT_FOUND for an unknown
 *   station, %LF_ERROR_INVALID_DATA for a bad room or place,
 *   %LF_ERROR_NOT_ALLOWED past %LF_SERVER_CRAFTING_MAX_STATIONS
 */
gboolean
lf_server_crafting_place_station(
	LfServerCrafting  *self,
	const gchar       *room,
	const gchar       *station,
	const gdouble     *position,
	GError           **error
);

/**
 * lf_server_crafting_clear_stations:
 * @self: an #LfServerCrafting
 * @room: a room key
 *
 * Takes the stations placed in @room away.
 *
 * Returns: how many there were
 */
guint
lf_server_crafting_clear_stations(
	LfServerCrafting *self,
	const gchar      *room
);

G_END_DECLS

#endif /* LF_SERVER_CRAFTING_H */

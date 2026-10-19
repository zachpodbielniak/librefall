/*
 * lf-server-estate.h - online real estate, player businesses, investments
 * between players and the wagon warden on the realm server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.3.  The server is the only authority over who owns a
 * building, who rents it, which businesses run in it and who holds a
 * share of them: deeds, sales, leases and ventures are libregnum's
 * LrgMmoHoldings on the server's store (one transaction per change, the
 * purses shared with the market), the businesses and the warden's wagons
 * are versioned server records (docs/online/state.org).  A sweep run by
 * the server collects rent, runs the businesses' weeks with M13's demand
 * model and pays their owners and shareholders, and tows wagons left too
 * long, whether the players are online or not; what an offline player
 * earned waits in the inbox of its account and is told at its next
 * log-in.  See docs/online/estate.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_ESTATE_H
#define LF_SERVER_ESTATE_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-server.h"

G_BEGIN_DECLS

/**
 * LF_SERVER_ESTATE_TREASURY:
 * The purse that receives the realm's prices, fees, wages and tow fees.
 */
#define LF_SERVER_ESTATE_TREASURY "realm-treasury"

/**
 * LF_SERVER_ESTATE_MAX_WAGONS:
 * Wagons one account may leave in the warden's care at once.
 */
#define LF_SERVER_ESTATE_MAX_WAGONS (3)

/**
 * LF_SERVER_ESTATE_MAX_BUSINESSES:
 * Businesses one realm runs at most.
 */
#define LF_SERVER_ESTATE_MAX_BUSINESSES (4096)

/**
 * LfServerBuilding:
 * @map_x: the town's world map pixel X
 * @map_y: its Y
 * @building_key: the building's packed key in the town
 * @building_type: its #LfBuildingType
 * @quality: its quality (1 .. 20)
 * @region: the region (0 .. %LF_REGION_COUNT - 1)
 * @town_type: the town's #LfLocationType (its size)
 * @name: (nullable): the name the client knows it by
 *
 * What a client says about a building it wants to claim.  An
 * #LfServerEstateAuthority checks (and may correct) it before the realm
 * prices and issues the deed; the first claim fixes the facts for good.
 */
typedef struct {
	gint   map_x;
	gint   map_y;
	gint   building_key;
	gint   building_type;
	gint   quality;
	gint   region;
	gint   town_type;
	gchar *name;
} LfServerBuilding;

/* ------------------------------------------------------------------ */
/* LfServerEstateAuthority                                            */

#define LF_TYPE_SERVER_ESTATE_AUTHORITY (lf_server_estate_authority_get_type())
G_DECLARE_INTERFACE(LfServerEstateAuthority, lf_server_estate_authority, LF,
                    SERVER_ESTATE_AUTHORITY, GObject)

/**
 * LfServerEstateAuthorityInterface:
 * @parent_iface: the parent interface
 * @verify_building: checks a building a client wants to claim (see
 *   lf_server_estate_authority_verify_building())
 *
 * Who decides that a building exists as a client describes it.  M18's
 * server has no world data, so its default (#LfServerEstateRules) checks
 * the description's form and ranges only; a server that runs the world
 * (M17's server-run rooms) implements it against the real blocks.
 */
struct _LfServerEstateAuthorityInterface {
	GTypeInterface parent_iface;

	gboolean (*verify_building) (LfServerEstateAuthority  *self,
	                             const gchar              *account,
	                             LfServerBuilding         *building,
	                             GError                  **error);
};

/**
 * lf_server_estate_authority_verify_building:
 * @self: an #LfServerEstateAuthority
 * @account: the verified account claiming it
 * @building: (inout): the untrusted description; the authority may
 *   correct its fields
 * @error: return location for a #GError
 *
 * Returns: %TRUE when the building may be claimed as described
 */
gboolean
lf_server_estate_authority_verify_building(
	LfServerEstateAuthority  *self,
	const gchar              *account,
	LfServerBuilding         *building,
	GError                  **error
);

/* ------------------------------------------------------------------ */
/* LfServerEstateRules                                                */

#define LF_TYPE_SERVER_ESTATE_RULES (lf_server_estate_rules_get_type())
G_DECLARE_FINAL_TYPE(LfServerEstateRules, lf_server_estate_rules, LF, SERVER_ESTATE_RULES, GObject)

/**
 * lf_server_estate_rules_new:
 *
 * The structural authority: a map pixel inside the world, a building key,
 * a building type a property can be (a residence, a shop, a tavern, a
 * guild hall's kind is refused), quality 1 .. 20, a region and a town
 * type in range, a name of at most 64 bytes.
 *
 * Returns: (transfer full): the rules
 */
LfServerEstateRules *
lf_server_estate_rules_new(void);

/* ------------------------------------------------------------------ */
/* LfServerEstate                                                     */

#define LF_TYPE_SERVER_ESTATE (lf_server_estate_get_type())
G_DECLARE_FINAL_TYPE(LfServerEstate, lf_server_estate, LF, SERVER_ESTATE, GObject)

/**
 * lf_server_estate_new:
 * @server: the server (borrowed: it owns the estate)
 * @error: return location for a #GError
 *
 * Opens the holdings on the server's store, reads the realm's estate
 * section, the businesses and the warden's wagons.
 *
 * Returns: (transfer full) (nullable): the estate
 */
LfServerEstate *
lf_server_estate_new(
	LfServer  *server,
	GError   **error
);

/**
 * lf_server_estate_set_authority:
 * @self: an #LfServerEstate
 * @authority: (nullable): the authority, %NULL for #LfServerEstateRules
 */
void
lf_server_estate_set_authority(
	LfServerEstate          *self,
	LfServerEstateAuthority *authority
);

/**
 * lf_server_estate_handle:
 * @self: an #LfServerEstate
 * @account: the verified account of the sender
 * @payload: a validated ESTATE payload ("(tua{sv})")
 *
 * Carries out one request and answers it with an ESTATE_REPLY.
 */
void
lf_server_estate_handle(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *payload
);

/**
 * lf_server_estate_call:
 * @self: an #LfServerEstate
 * @account: the verified account
 * @action: an #LfOnlineEstateAction
 * @args: (transfer floating) (nullable): its arguments (a{sv})
 * @result: (out) (transfer full) (optional): the result (a{sv})
 *
 * lf_server_estate_handle() without the wire (tests, server mods).
 *
 * Returns: the #LfOnlineEstateStatus
 */
gint
lf_server_estate_call(
	LfServerEstate  *self,
	const gchar     *account,
	guint            action,
	GVariant        *args,
	GVariant       **result
);

/**
 * lf_server_estate_sweep:
 * @self: an #LfServerEstate
 *
 * The due work, at most once per second of the estate clock unless the
 * clock jumped: rent of every lease, every business's due weeks (up to a
 * year of catching up), the warden's tows and the wagons shown in rooms
 * where players are.  The server calls it from every iteration.
 */
void
lf_server_estate_sweep(LfServerEstate *self);

/**
 * lf_server_estate_set_clock:
 * @self: an #LfServerEstate
 * @now: Unix seconds the estate takes as "now", 0 for the real time
 *
 * Fixes the estate's clock (tests, simulated time).
 */
void
lf_server_estate_set_clock(
	LfServerEstate *self,
	gint64          now
);

/**
 * lf_server_estate_get_time:
 * @self: an #LfServerEstate
 *
 * Returns: the estate's "now" in Unix seconds
 */
gint64
lf_server_estate_get_time(LfServerEstate *self);

/**
 * lf_server_estate_get_week:
 * @self: an #LfServerEstate
 *
 * Returns: the estate week now (the time over estate-week-seconds)
 */
guint64
lf_server_estate_get_week(LfServerEstate *self);

/**
 * lf_server_estate_grant:
 * @self: an #LfServerEstate
 * @account: an account
 * @coins: positive coins
 * @operation: a unique operation id (1 to 64 letters, digits, '_', '-')
 * @error: return location for a #GError
 *
 * Trusted administration: puts coins into a purse once per operation id
 * (U18.1's market deposits are how players fill their purses).
 *
 * Returns: %TRUE when granted or already granted
 */
gboolean
lf_server_estate_grant(
	LfServerEstate  *self,
	const gchar     *account,
	gint64           coins,
	const gchar     *operation,
	GError         **error
);

/**
 * lf_server_estate_get_purse:
 * @self: an #LfServerEstate
 * @account: an account
 *
 * Returns: the coins in its realm purse, -1 on a store error
 */
gint64
lf_server_estate_get_purse(
	LfServerEstate *self,
	const gchar    *account
);

/**
 * lf_server_estate_get_business_count:
 * @self: an #LfServerEstate
 *
 * Returns: the open businesses
 */
guint
lf_server_estate_get_business_count(LfServerEstate *self);

/**
 * lf_server_estate_get_staff_shown:
 * @self: an #LfServerEstate
 * @room: a room key
 *
 * The gaps unit (G2): the hires of the business in @room's building
 * standing there now (published while players are in the room).
 *
 * Returns: how many stand in @room
 */
guint
lf_server_estate_get_staff_shown(
	LfServerEstate *self,
	const gchar    *room
);

/**
 * lf_server_estate_get_wagon_count:
 * @self: an #LfServerEstate
 *
 * Returns: the wagons in the warden's care (parked or towed)
 */
guint
lf_server_estate_get_wagon_count(LfServerEstate *self);

/**
 * lf_server_get_estate:
 * @server: an #LfServer
 *
 * Returns: (transfer none): the server's estate (M18)
 */
LfServerEstate *
lf_server_get_estate(LfServer *server);

G_END_DECLS

#endif /* LF_SERVER_ESTATE_H */

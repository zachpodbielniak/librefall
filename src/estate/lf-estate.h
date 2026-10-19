/*
 * lf-estate.h - real estate: the property market, owned and rented
 *   properties, tenants, upkeep, furniture and storage
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  #LfEstate is the session's holdings hub: it lists the
 * current town's buildings for sale and for rent (residences and some
 * shops of the building directory, drawn per town per month), prices
 * them with the region's market (lf-estate-market.h) and the player's
 * renown, buys, sells, rents and lets them, runs tenants and upkeep
 * every week, places furniture in owned interiors (chests store items)
 * and owns the ledger, the businesses (lf-business.h) and the
 * investments (lf-investments.h).  Holdings carry an owner id ("player"
 * offline) so the online estate of M18 can use the same records.  Off
 * by default (estate.enabled).  Saved as the section "estate" (version
 * 1).  See docs/economy/estate.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ESTATE_H
#define LF_ESTATE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "estate/lf-estate-market.h"
#include "estate/lf-ledger.h"
#include "items/lf-container.h"

G_BEGIN_DECLS

/**
 * LF_ESTATE_SAVE_SECTION:
 * The save section of the estate (version 1).
 */
#define LF_ESTATE_SAVE_SECTION "estate"

/**
 * LF_ESTATE_HOOK_OWNER:
 * The owner tag of the hook handlers the estate connects.
 */
#define LF_ESTATE_HOOK_OWNER "estate"

/**
 * LF_ESTATE_PLAYER:
 * The owner id of the offline player's holdings.
 */
#define LF_ESTATE_PLAYER "player"

/**
 * LF_ESTATE_CARRY_REACH:
 *
 * Metres within which lf_estate_carry_furniture() picks up the piece the
 * player aims at.
 */
#define LF_ESTATE_CARRY_REACH (4.5)

/**
 * LfPropertyState:
 * @LF_PROPERTY_STATE_VACANT: owned, empty
 * @LF_PROPERTY_STATE_HOME: owned, the player lives there
 * @LF_PROPERTY_STATE_LET: owned, let to a tenant
 * @LF_PROPERTY_STATE_BUSINESS: owned, a business runs there
 * @LF_PROPERTY_STATE_RENTED: rented by the player from its owner
 *
 * What a property is used for.  Nicks "vacant", "home", "let",
 * "business", "rented".
 */
typedef enum {
	LF_PROPERTY_STATE_VACANT,
	LF_PROPERTY_STATE_HOME,
	LF_PROPERTY_STATE_LET,
	LF_PROPERTY_STATE_BUSINESS,
	LF_PROPERTY_STATE_RENTED
} LfPropertyState;

GType lf_property_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PROPERTY_STATE (lf_property_state_get_type())

/**
 * LfPropertyListing:
 * @building_key: the packed building key in the current town
 * @building_type: its type
 * @quality: its quality
 * @name: its name ("Cottage on the square" for residences)
 * @for_rent: %TRUE for a rental (the price is a week's rent), %FALSE
 *   for a sale
 * @value: the market value now
 * @price: what the player pays: the asking price, or a week's rent
 *
 * A building of the current town on the market this month.  Reference
 * counted.
 */
typedef struct {
	/*< private >*/
	gint            ref_count;
	/*< public >*/
	gint            building_key;
	LfBuildingType  building_type;
	gint            quality;
	gchar          *name;
	gboolean        for_rent;
	gint            value;
	gint            price;
} LfPropertyListing;

GType lf_property_listing_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PROPERTY_LISTING (lf_property_listing_get_type())

/**
 * lf_property_listing_ref:
 * @self: a listing
 *
 * Returns: (transfer full): @self
 */
LfPropertyListing *
lf_property_listing_ref(LfPropertyListing *self);

/**
 * lf_property_listing_unref:
 * @self: (transfer full): a listing
 */
void
lf_property_listing_unref(LfPropertyListing *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfPropertyListing, lf_property_listing_unref)

/**
 * LfProperty:
 * @id: the property's id, from 1, never reused
 * @owner: the owner id (%LF_ESTATE_PLAYER offline)
 * @region: the region
 * @map_x: the world map pixel of its town
 * @map_y: the world map pixel's Y
 * @town: the town's name
 * @town_type: the town's location type (its size)
 * @building_key: the packed building key in the town
 * @building_type: the building's type
 * @quality: its quality
 * @name: its name
 * @state: what it is used for
 * @paid: what the player paid (0 for a rental)
 * @acquired: the classic minute it was bought or rented
 * @condition: 0 .. 100; tenants' damage lowers it, repairs restore it,
 *   the value follows it
 * @rent: a week's rent: what the player pays (rented) or the tenant pays
 *   (let), else 0
 * @tenant: (nullable): the tenant's name (let)
 * @reliability: the tenant's chance in percent to pay on time
 * @arrears: rent the tenant owes
 * @late_weeks: weeks in a row the tenant paid late
 * @owed: upkeep (or rent, for a rental) the player owes
 * @owed_weeks: weeks in a row something was owed
 * @business: the id of the business that runs there, 0 none
 *
 * One property of the player.  Reference counted; the estate's own
 * records are handed out borrowed.
 */
typedef struct {
	/*< private >*/
	gint             ref_count;
	/*< public >*/
	guint            id;
	gchar           *owner;
	gint             region;
	gint             map_x;
	gint             map_y;
	gchar           *town;
	LfLocationType   town_type;
	gint             building_key;
	LfBuildingType   building_type;
	gint             quality;
	gchar           *name;
	LfPropertyState  state;
	gint             paid;
	guint32          acquired;
	gint             condition;
	gint             rent;
	gchar           *tenant;
	gint             reliability;
	gint             arrears;
	guint            late_weeks;
	gint             owed;
	guint            owed_weeks;
	guint            business;
} LfProperty;

GType lf_property_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PROPERTY (lf_property_get_type())

/**
 * lf_property_ref:
 * @self: a property
 *
 * Returns: (transfer full): @self
 */
LfProperty *
lf_property_ref(LfProperty *self);

/**
 * lf_property_unref:
 * @self: (transfer full): a property
 */
void
lf_property_unref(LfProperty *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfProperty, lf_property_unref)

/**
 * LfFurniture:
 * @id: the piece's id, from 1
 * @property: the property it stands in
 * @kind: its catalog id ("bed", "chest"; data/tables/estate.yaml)
 * @model: the Daggerfall model id it is drawn with
 * @position: (array fixed-size=3): engine position in the interior
 *   (where its foot stands)
 * @yaw: its turn about the vertical axis, degrees
 * @storage: (nullable): the items a chest holds
 *
 * One placed piece of furniture.  Reference counted; borrowed records.
 */
typedef struct {
	/*< private >*/
	gint          ref_count;
	/*< public >*/
	guint         id;
	guint         property;
	gchar        *kind;
	guint32       model;
	gdouble       position[3];
	gdouble       yaw;
	LfContainer  *storage;
} LfFurniture;

GType lf_furniture_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FURNITURE (lf_furniture_get_type())

/**
 * lf_furniture_ref:
 * @self: a piece
 *
 * Returns: (transfer full): @self
 */
LfFurniture *
lf_furniture_ref(LfFurniture *self);

/**
 * lf_furniture_unref:
 * @self: (transfer full): a piece
 */
void
lf_furniture_unref(LfFurniture *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfFurniture, lf_furniture_unref)

#define LF_TYPE_ESTATE (lf_estate_get_type())

G_DECLARE_FINAL_TYPE(LfEstate, lf_estate, LF, ESTATE, GObject)

/**
 * LfEstate:
 *
 * A session's real estate (object data of the session, made once by
 * lf_estate_attach()).  #LfEstate::changed after every change to the
 * properties, furniture or conditions.  Events (bought, sold, rented,
 * let, tenant-late, tenant-paid, tenant-damage, tenant-left, evicted,
 * upkeep-owed, repossessed, repaired, furnished) go out on
 * %LF_HOOK_ESTATE_EVENT and the ledger books their gold.
 */

/**
 * LfEstate::changed:
 * @estate: the #LfEstate
 */

/**
 * lf_estate_new:
 * @seed: the dice's seed (the session seed)
 *
 * A detached estate: no session, no hooks, no save section (tests and
 * tools); the session's is lf_estate_attach().
 *
 * Returns: (transfer full): no properties
 */
LfEstate *
lf_estate_new(guint64 seed);

/**
 * lf_estate_attach:
 * @session: an #LfSession
 *
 * The session's estate, created once: registers the save sections
 * "estate", "estate-businesses" and "estate-investments" (in that load
 * order), clears everything on a new
 * game, steps the weeks after each update (%LF_HOOK_POST_UPDATE) and
 * draws placed furniture when an owned interior is entered.
 *
 * Returns: (transfer none): the estate
 */
LfEstate *
lf_estate_attach(LfSession *session);

/**
 * lf_estate_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's estate
 */
LfEstate *
lf_estate_get_for_session(LfSession *session);

/**
 * lf_estate_get_session:
 * @self: an #LfEstate
 *
 * Returns: (transfer none) (nullable): its session
 */
LfSession *
lf_estate_get_session(LfEstate *self);

/**
 * lf_estate_get_seed:
 * @self: an #LfEstate
 *
 * Returns: the seed of its dice
 */
guint64
lf_estate_get_seed(LfEstate *self);

/**
 * lf_estate_is_enabled:
 * @self: an #LfEstate
 *
 * Returns: %TRUE when estate.enabled is on (a detached estate is always
 *   on)
 */
gboolean
lf_estate_is_enabled(LfEstate *self);

/**
 * lf_estate_get_ledger:
 * @self: an #LfEstate
 *
 * Returns: (transfer none): the ledger of every holding
 */
LfLedger *
lf_estate_get_ledger(LfEstate *self);

/**
 * lf_estate_now:
 * @self: an #LfEstate
 *
 * Returns: the classic minute of the session's clock, or of the last
 *   lf_estate_advance_to() for a detached estate
 */
guint32
lf_estate_now(LfEstate *self);

/* --- the market --- */

/**
 * lf_estate_get_conditions:
 * @self: an #LfEstate
 * @region: a region index
 * @month: a month (classic day / 30)
 *
 * The region's conditions that month: an override set with
 * lf_estate_set_conditions() for that month, else the month's roll
 * (lf_estate_market_roll_conditions()).
 *
 * Returns: the conditions
 */
LfRegionCondition
lf_estate_get_conditions(
	LfEstate *self,
	gint      region,
	guint     month
);

/**
 * lf_estate_set_conditions:
 * @self: an #LfEstate
 * @region: a region index (0 .. %LF_REGION_COUNT - 1)
 * @month: the month it holds for
 * @conditions: the conditions
 *
 * Overrides a region's conditions for a month (quests, scripts, the
 * console).  Saved.
 */
void
lf_estate_set_conditions(
	LfEstate          *self,
	gint               region,
	guint              month,
	LfRegionCondition  conditions
);

/**
 * lf_estate_get_index:
 * @self: an #LfEstate
 * @region: a region index
 * @month: a month
 *
 * Returns: the region's market index that month, per mille
 */
gint
lf_estate_get_index(
	LfEstate *self,
	gint      region,
	guint     month
);

/**
 * lf_estate_get_value:
 * @self: an #LfEstate
 * @building_type: a building type
 * @quality: its quality
 * @town_type: its town's type
 * @region: its region
 * @month: the month
 *
 * The market value: the base value times the region's index, through
 * %LF_HOOK_ESTATE_PRICE (field "value"; a mod may change it).
 *
 * Returns: the value in gold, 0 for buildings never on the market
 */
gint
lf_estate_get_value(
	LfEstate       *self,
	LfBuildingType  building_type,
	gint            quality,
	LfLocationType  town_type,
	gint            region,
	guint           month
);

/**
 * lf_estate_get_reputation:
 * @self: an #LfEstate
 * @region: a region index
 *
 * Returns: the player's legal reputation in the region (0 without a
 *   session)
 */
gint
lf_estate_get_reputation(
	LfEstate *self,
	gint      region
);

/**
 * lf_estate_get_asking_price:
 * @self: an #LfEstate
 * @value: a market value
 * @region: the region
 *
 * Returns: what the player pays for a property of @value: the value
 *   less the renown effect
 */
gint
lf_estate_get_asking_price(
	LfEstate *self,
	gint      value,
	gint      region
);

/**
 * lf_estate_get_weekly_rent:
 * @self: an #LfEstate
 * @value: a market value
 *
 * Returns: a week's market rent of a property of @value (`rent-rate`)
 */
gint
lf_estate_get_weekly_rent(
	LfEstate *self,
	gint      value
);

/**
 * lf_estate_get_listings:
 * @self: an #LfEstate
 *
 * The current town's buildings on the market this month: the
 * residences, houses for sale and shops of the building directory (and
 * of lf_economy_add_building()) drawn per town per month by the listing
 * chances, the player's own properties left out.
 *
 * Returns: (transfer container) (element-type LfPropertyListing): the
 *   listings, sales first
 */
GPtrArray *
lf_estate_get_listings(LfEstate *self);

/* --- properties --- */

/**
 * lf_estate_get_properties:
 * @self: an #LfEstate
 *
 * Returns: (transfer none) (element-type LfProperty): the player's
 *   properties, oldest first
 */
GPtrArray *
lf_estate_get_properties(LfEstate *self);

/**
 * lf_estate_get_property:
 * @self: an #LfEstate
 * @id: a property id
 *
 * Returns: (transfer none) (nullable): the property
 */
LfProperty *
lf_estate_get_property(
	LfEstate *self,
	guint     id
);

/**
 * lf_estate_find_here:
 * @self: an #LfEstate
 * @building_key: a building key of the current town
 *
 * Returns: (transfer none) (nullable): the player's property at that
 *   building of the current town
 */
LfProperty *
lf_estate_find_here(
	LfEstate *self,
	gint      building_key
);

/**
 * lf_estate_get_property_value:
 * @self: an #LfEstate
 * @property: a property
 *
 * Returns: its value this month: the market value scaled by its
 *   condition (half the value at condition 0)
 */
gint
lf_estate_get_property_value(
	LfEstate         *self,
	const LfProperty *property
);

/**
 * lf_estate_get_sale_price:
 * @self: an #LfEstate
 * @property: an owned property
 *
 * Returns: what selling it pays: its value less the agent's fee
 *   (`sale-fee`), plus the renown effect; 0 for a rental
 */
gint
lf_estate_get_sale_price(
	LfEstate         *self,
	const LfProperty *property
);

/**
 * lf_estate_get_upkeep:
 * @self: an #LfEstate
 * @property: a property
 *
 * Returns: a week's upkeep (`upkeep-rate`, at least `upkeep-min`); a
 *   rental's rent
 */
gint
lf_estate_get_upkeep(
	LfEstate         *self,
	const LfProperty *property
);

/**
 * lf_estate_buy:
 * @self: an #LfEstate
 * @building_key: a building of the current town listed for sale
 * @error: return location for a #GError
 *
 * Buys it at the asking price: the purse pays, then the region's bank
 * account.
 *
 * Returns: the new property's id; 0 with %LF_ERROR_NOT_ALLOWED (off, not
 *   for sale, gold)
 */
guint
lf_estate_buy(
	LfEstate  *self,
	gint       building_key,
	GError   **error
);

/**
 * lf_estate_rent:
 * @self: an #LfEstate
 * @building_key: a building of the current town listed for rent
 * @error: return location for a #GError
 *
 * Rents it: the first week is paid now, the next from the region's bank
 * account every week (lf_estate_end_rent() gives it up).
 *
 * Returns: the new property's id; 0 with %LF_ERROR_NOT_ALLOWED
 */
guint
lf_estate_rent(
	LfEstate  *self,
	gint       building_key,
	GError   **error
);

/**
 * lf_estate_sell:
 * @self: an #LfEstate
 * @id: an owned property
 * @error: return location for a #GError
 *
 * Sells it at lf_estate_get_sale_price() into the region's bank account
 * (anything owed is taken first).  Its furniture goes with it; a chest
 * that still holds items refuses.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND, %LF_ERROR_NOT_ALLOWED
 *   (a rental, a business still open, a full chest)
 */
gboolean
lf_estate_sell(
	LfEstate  *self,
	guint      id,
	GError   **error
);

/**
 * lf_estate_end_rent:
 * @self: an #LfEstate
 * @id: a rented property
 * @error: return location for a #GError
 *
 * Returns: %TRUE when the rental ended (as for lf_estate_sell(), a full
 *   chest refuses)
 */
gboolean
lf_estate_end_rent(
	LfEstate  *self,
	guint      id,
	GError   **error
);

/**
 * lf_estate_set_home:
 * @self: an #LfEstate
 * @id: an owned vacant property
 * @error: return location for a #GError
 *
 * The player lives there (rest is legal in every property the player
 * owns or rents but those let; this marks it).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_estate_set_home(
	LfEstate  *self,
	guint      id,
	GError   **error
);

/**
 * lf_estate_let:
 * @self: an #LfEstate
 * @id: an owned vacant or home property
 * @error: return location for a #GError
 *
 * Finds a tenant (drawn per property per week: a name of our own lists,
 * the reliability and rent of `tenant-reliability` and `tenant-rent`).
 *
 * Returns: %TRUE when let
 */
gboolean
lf_estate_let(
	LfEstate  *self,
	guint      id,
	GError   **error
);

/**
 * lf_estate_evict:
 * @self: an #LfEstate
 * @id: a let property
 * @error: return location for a #GError
 *
 * The tenant leaves (rent owed is written off).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_estate_evict(
	LfEstate  *self,
	guint      id,
	GError   **error
);

/**
 * lf_estate_repair:
 * @self: an #LfEstate
 * @id: an owned property
 * @error: return location for a #GError
 *
 * Repairs it to condition 100 (`repair-rate` per point; the purse, then
 * the account pays).
 *
 * Returns: %TRUE on success (nothing to repair is an error)
 */
gboolean
lf_estate_repair(
	LfEstate  *self,
	guint      id,
	GError   **error
);

/**
 * lf_estate_get_repair_cost:
 * @self: an #LfEstate
 * @property: a property
 *
 * Returns: what a repair costs now
 */
gint
lf_estate_get_repair_cost(
	LfEstate         *self,
	const LfProperty *property
);

/**
 * lf_estate_pay_owed:
 * @self: an #LfEstate
 * @id: a property
 * @error: return location for a #GError
 *
 * Pays what the player owes on it from the purse and the account.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_estate_pay_owed(
	LfEstate  *self,
	guint      id,
	GError   **error
);

/**
 * lf_estate_player_may_use:
 * @self: an #LfEstate
 * @building_key: a building key of the current town
 *
 * Returns: %TRUE when the player owns (not let) or rents the building:
 *   resting there is legal and its containers are the player's
 */
gboolean
lf_estate_player_may_use(
	LfEstate *self,
	gint      building_key
);

/* --- furniture --- */

/**
 * lf_estate_get_furniture_kinds:
 *
 * Returns: (transfer full): the catalog ids of furniture
 *   (data/tables/estate.yaml), %NULL-terminated
 */
GStrv
lf_estate_get_furniture_kinds(void);

/**
 * lf_estate_check_furniture_models:
 * @assets: the #LfAssets of an install (ARCH3D)
 *
 * Checks the catalog against the data: every kind's model id must load
 * from ARCH3D (or a replacement) and have a body (a non-empty bound).
 * `make test-arena2` runs it against the real install; a session logs
 * the kinds that fail when the first piece is drawn.
 *
 * Returns: (transfer full): the catalog ids whose model cannot be
 *   loaded or has no extent, %NULL-terminated (empty when the whole
 *   catalog is sound)
 */
GStrv
lf_estate_check_furniture_models(LfAssets *assets);

/**
 * lf_estate_get_furniture_price:
 * @kind: a catalog id
 *
 * Returns: its price, 0 for an unknown kind
 */
gint
lf_estate_get_furniture_price(const gchar *kind);

/**
 * lf_estate_place_furniture:
 * @self: an #LfEstate
 * @property: an owned or rented property (not let)
 * @kind: a catalog id
 * @position: (array fixed-size=3): engine position in its interior
 * @yaw: degrees
 * @error: return location for a #GError
 *
 * Buys and places a piece (`furniture-max` a property).  Chests,
 * wardrobes and cupboards hold items.  A piece placed in the interior
 * the player stands in is drawn at once.
 *
 * Returns: the piece's id; 0 with %LF_ERROR_NOT_ALLOWED or
 *   %LF_ERROR_INVALID_DATA (an unknown kind)
 */
guint
lf_estate_place_furniture(
	LfEstate       *self,
	guint           property,
	const gchar    *kind,
	const gdouble  *position,
	gdouble         yaw,
	GError        **error
);

/**
 * lf_estate_place_furniture_here:
 * @self: an #LfEstate
 * @kind: a catalog id
 * @error: return location for a #GError
 *
 * The placement mode's "place": a piece 1.5 m before the player, turned
 * to face them, in the property the player stands in.
 *
 * Returns: the piece's id; 0 with %LF_ERROR_NOT_ALLOWED outside an
 *   owned interior
 */
guint
lf_estate_place_furniture_here(
	LfEstate     *self,
	const gchar  *kind,
	GError      **error
);

/**
 * lf_estate_move_furniture:
 * @self: an #LfEstate
 * @id: a piece
 * @position: (array fixed-size=3): its new position
 * @yaw: degrees
 *
 * Returns: %TRUE when it exists
 */
gboolean
lf_estate_move_furniture(
	LfEstate      *self,
	guint          id,
	const gdouble *position,
	gdouble        yaw
);

/**
 * lf_estate_carry_furniture:
 * @self: an #LfEstate
 * @error: return location for a #GError
 *
 * The move mode (the %furniture-move action, the properties window's
 * Carry button, lf.estate.carry()).  Inside a property of the player's
 * the first call picks up the piece the player aims at (the one nearest
 * the view ray within %LF_ESTATE_CARRY_REACH): it stops being solid and
 * follows the player, ahead of them and turned to face them, every
 * tick.  The second call sets it down where it hangs, solid again, and
 * the move is kept (the section "estate").  A carried piece the player
 * walks out with stays where it was last put.
 *
 * Returns: %TRUE when a piece was picked up or set down;
 *   %LF_ERROR_NOT_ALLOWED when the player is not inside an owned or
 *   rented property or aims at nothing
 */
gboolean
lf_estate_carry_furniture(
	LfEstate  *self,
	GError   **error
);

/**
 * lf_estate_get_held_furniture:
 * @self: an #LfEstate
 *
 * Returns: the id of the piece being carried, 0 for none
 */
guint
lf_estate_get_held_furniture(LfEstate *self);

/**
 * lf_estate_remove_furniture:
 * @self: an #LfEstate
 * @id: a piece
 * @error: return location for a #GError
 *
 * Takes it away for `furniture-refund` of its price; a chest that still
 * holds items refuses.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_estate_remove_furniture(
	LfEstate  *self,
	guint      id,
	GError   **error
);

/**
 * lf_estate_get_furniture:
 * @self: an #LfEstate
 * @property: a property id, 0 for every piece
 *
 * Returns: (transfer container) (element-type LfFurniture): the pieces
 *   (borrowed records), oldest first
 */
GPtrArray *
lf_estate_get_furniture(
	LfEstate *self,
	guint     property
);

/**
 * lf_estate_get_furniture_piece:
 * @self: an #LfEstate
 * @id: a piece id
 *
 * Returns: (transfer none) (nullable): the piece
 */
LfFurniture *
lf_estate_get_furniture_piece(
	LfEstate *self,
	guint     id
);

/**
 * lf_estate_open_storage:
 * @self: an #LfEstate
 * @id: a chest's piece id, 0 for the first chest of the property the
 *   player stands in
 * @error: return location for a #GError
 *
 * Opens the chest's items in the loot window (lf_session_open_container()).
 *
 * Returns: %TRUE when opened; %LF_ERROR_NOT_FOUND, %LF_ERROR_NOT_ALLOWED
 *   (not a chest, no session)
 */
gboolean
lf_estate_open_storage(
	LfEstate  *self,
	guint      id,
	GError   **error
);

/**
 * lf_estate_get_drawn_count:
 * @self: an #LfEstate
 *
 * Returns: the pieces drawn in the interior the player stands in
 */
guint
lf_estate_get_drawn_count(LfEstate *self);

/* --- time --- */

/**
 * lf_estate_advance_to:
 * @self: an #LfEstate
 * @now: a classic minute
 *
 * Runs every week boundary (classic day divisible by 7) passed since the
 * last call, at most a year of them: rent, tenants, upkeep, then the
 * businesses' weeks and the investments' weeks and months.  The first
 * call only remembers @now.  The session's estate calls it after each
 * update with the clock.
 */
void
lf_estate_advance_to(
	LfEstate *self,
	guint32   now
);

/**
 * lf_estate_get_week:
 * @self: an #LfEstate
 *
 * Returns: the last week run (classic day / 7)
 */
guint
lf_estate_get_week(LfEstate *self);

/**
 * lf_estate_reset:
 * @self: an #LfEstate
 *
 * No properties, furniture, overrides, businesses, investments or
 * ledger entries (a new game).
 */
void
lf_estate_reset(LfEstate *self);

/**
 * lf_estate_save_state:
 * @self: an #LfEstate
 *
 * Returns: (transfer full): the section "estate" (layout in
 *   docs/economy/estate.org)
 */
GVariant *
lf_estate_save_state(LfEstate *self);

/**
 * lf_estate_restore_state:
 * @self: an #LfEstate
 * @state: a state from lf_estate_save_state()
 * @error: return location for a #GError
 *
 * Checks everything first; on error nothing changes.
 *
 * Returns: %TRUE on success, %LF_ERROR_INVALID_DATA otherwise
 */
gboolean
lf_estate_restore_state(
	LfEstate  *self,
	GVariant  *state,
	GError   **error
);

G_END_DECLS

#endif /* LF_ESTATE_H */

/*
 * lf-online-estate.h - online real estate, player businesses, investments
 * between players and the wagon warden: the wire's actions and the
 * client's service
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.3.  The client asks with one ESTATE message (a request
 * id, an #LfOnlineEstateAction and its arguments) and the server answers
 * with one ESTATE_REPLY (the same id, an #LfOnlineEstateStatus and the
 * result).  Everything that moves coins or a deed carries an intent id
 * the client chose, so a request repeated after a lost answer is carried
 * out once (lf_online_estate_retry()).  The server is the only authority:
 * the client shows what the replies say.  See docs/online/estate.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ONLINE_ESTATE_H
#define LF_ONLINE_ESTATE_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-online-client.h"

G_BEGIN_DECLS

/**
 * LfOnlineEstateAction:
 * @LF_ONLINE_ESTATE_ACTION_SUMMARY: the purse, deeds, leases, businesses,
 *   ventures, wagons and the income inbox of the player (nick "summary")
 * @LF_ONLINE_ESTATE_ACTION_MARKET: deeds for sale and for lease and open
 *   ventures, optionally of one region (nick "market")
 * @LF_ONLINE_ESTATE_ACTION_APPRAISE: the realm's price of a building and
 *   whether someone owns it (nick "appraise")
 * @LF_ONLINE_ESTATE_ACTION_CLAIM: buy an unowned building from the realm
 *   (nick "claim")
 * @LF_ONLINE_ESTATE_ACTION_SELL: offer a deed for sale (nick "sell")
 * @LF_ONLINE_ESTATE_ACTION_CANCEL_SALE: withdraw a sale (nick "cancel-sale")
 * @LF_ONLINE_ESTATE_ACTION_BUY: buy a deed from a player, by the
 *   "terms" its view had (nick "buy")
 * @LF_ONLINE_ESTATE_ACTION_OFFER_LEASE: offer a deed for rent
 *   (nick "offer-lease")
 * @LF_ONLINE_ESTATE_ACTION_TAKE_LEASE: rent a deed, by the
 *   "lease-terms" its view had (nick "take-lease")
 * @LF_ONLINE_ESTATE_ACTION_END_LEASE: leave, withdraw or evict
 *   (nick "end-lease")
 * @LF_ONLINE_ESTATE_ACTION_OPEN_BUSINESS: open a business on an owned
 *   deed (nick "open-business")
 * @LF_ONLINE_ESTATE_ACTION_HIRE: hire staff (nick "hire")
 * @LF_ONLINE_ESTATE_ACTION_FIRE: dismiss staff (nick "fire")
 * @LF_ONLINE_ESTATE_ACTION_SET_BUSINESS: prices, restocking and the
 *   investors' share of the profit (nick "set-business")
 * @LF_ONLINE_ESTATE_ACTION_CLOSE_BUSINESS: close it (nick "close-business")
 * @LF_ONLINE_ESTATE_ACTION_OPEN_VENTURE: offer shares of a business to
 *   other players (nick "open-venture")
 * @LF_ONLINE_ESTATE_ACTION_INVEST: buy shares (nick "invest")
 * @LF_ONLINE_ESTATE_ACTION_PAY_DIVIDEND: pay the shareholders
 *   (nick "pay-dividend")
 * @LF_ONLINE_ESTATE_ACTION_CLOSE_VENTURE: buy the shares back and close
 *   (nick "close-venture")
 * @LF_ONLINE_ESTATE_ACTION_PARK_WAGON: leave a wagon in the warden's care
 *   where the player stands (nick "park-wagon")
 * @LF_ONLINE_ESTATE_ACTION_WAGON_KEY: give or take back another player's
 *   key to a parked wagon (nick "wagon-key")
 * @LF_ONLINE_ESTATE_ACTION_OPEN_WAGON: ask the warden to open a parked
 *   wagon (nick "open-wagon")
 * @LF_ONLINE_ESTATE_ACTION_UNPARK_WAGON: take a parked wagon back
 *   (nick "unpark-wagon")
 * @LF_ONLINE_ESTATE_ACTION_RETRIEVE_WAGON: pay the tow fee for a wagon
 *   the warden took to the yard (nick "retrieve-wagon")
 * @LF_ONLINE_ESTATE_ACTION_LOAD_WAGON: put an item into a parked wagon,
 *   held by the realm from then on (nick "load-wagon"; the M18
 *   integration)
 * @LF_ONLINE_ESTATE_ACTION_TAKE_CARGO: take an item out of a parked
 *   wagon, as its owner or a key holder (nick "take-cargo"; the M18
 *   integration)
 *
 * What an estate request asks for; the arguments and results of each are
 * in docs/online/estate.org.  Values are append-only.
 */
typedef enum {
	LF_ONLINE_ESTATE_ACTION_SUMMARY,
	LF_ONLINE_ESTATE_ACTION_MARKET,
	LF_ONLINE_ESTATE_ACTION_APPRAISE,
	LF_ONLINE_ESTATE_ACTION_CLAIM,
	LF_ONLINE_ESTATE_ACTION_SELL,
	LF_ONLINE_ESTATE_ACTION_CANCEL_SALE,
	LF_ONLINE_ESTATE_ACTION_BUY,
	LF_ONLINE_ESTATE_ACTION_OFFER_LEASE,
	LF_ONLINE_ESTATE_ACTION_TAKE_LEASE,
	LF_ONLINE_ESTATE_ACTION_END_LEASE,
	LF_ONLINE_ESTATE_ACTION_OPEN_BUSINESS,
	LF_ONLINE_ESTATE_ACTION_HIRE,
	LF_ONLINE_ESTATE_ACTION_FIRE,
	LF_ONLINE_ESTATE_ACTION_SET_BUSINESS,
	LF_ONLINE_ESTATE_ACTION_CLOSE_BUSINESS,
	LF_ONLINE_ESTATE_ACTION_OPEN_VENTURE,
	LF_ONLINE_ESTATE_ACTION_INVEST,
	LF_ONLINE_ESTATE_ACTION_PAY_DIVIDEND,
	LF_ONLINE_ESTATE_ACTION_CLOSE_VENTURE,
	LF_ONLINE_ESTATE_ACTION_PARK_WAGON,
	LF_ONLINE_ESTATE_ACTION_WAGON_KEY,
	LF_ONLINE_ESTATE_ACTION_OPEN_WAGON,
	LF_ONLINE_ESTATE_ACTION_UNPARK_WAGON,
	LF_ONLINE_ESTATE_ACTION_RETRIEVE_WAGON,
	LF_ONLINE_ESTATE_ACTION_LOAD_WAGON,
	LF_ONLINE_ESTATE_ACTION_TAKE_CARGO
} LfOnlineEstateAction;

/**
 * LF_ONLINE_ESTATE_ACTION_LAST:
 * The highest #LfOnlineEstateAction value.
 */
#define LF_ONLINE_ESTATE_ACTION_LAST (LF_ONLINE_ESTATE_ACTION_TAKE_CARGO)

GType lf_online_estate_action_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_ESTATE_ACTION (lf_online_estate_action_get_type())

/**
 * LfOnlineEstateStatus:
 * @LF_ONLINE_ESTATE_STATUS_OK: done (nick "ok")
 * @LF_ONLINE_ESTATE_STATUS_REFUSED: not allowed: not the owner, not for
 *   sale to this player, too far away (nick "refused")
 * @LF_ONLINE_ESTATE_STATUS_INVALID: malformed arguments (nick "invalid")
 * @LF_ONLINE_ESTATE_STATUS_NO_FUNDS: not enough coins in the purse
 *   (nick "no-funds")
 * @LF_ONLINE_ESTATE_STATUS_NOT_FOUND: no such deed, venture or wagon
 *   (nick "not-found")
 * @LF_ONLINE_ESTATE_STATUS_CONFLICT: someone else changed it at the same
 *   moment; nothing happened, ask again (nick "conflict")
 * @LF_ONLINE_ESTATE_STATUS_EXISTS: it exists already, e.g. a building
 *   someone else claimed (nick "exists")
 * @LF_ONLINE_ESTATE_STATUS_UNAVAILABLE: not for guests, or switched off
 *   on this realm (nick "unavailable")
 * @LF_ONLINE_ESTATE_STATUS_FAILED: the server failed; nothing happened
 *   (nick "failed")
 *
 * How an estate request ended.  Every status but ok leaves every purse,
 * deed and record as it was.
 */
typedef enum {
	LF_ONLINE_ESTATE_STATUS_OK,
	LF_ONLINE_ESTATE_STATUS_REFUSED,
	LF_ONLINE_ESTATE_STATUS_INVALID,
	LF_ONLINE_ESTATE_STATUS_NO_FUNDS,
	LF_ONLINE_ESTATE_STATUS_NOT_FOUND,
	LF_ONLINE_ESTATE_STATUS_CONFLICT,
	LF_ONLINE_ESTATE_STATUS_EXISTS,
	LF_ONLINE_ESTATE_STATUS_UNAVAILABLE,
	LF_ONLINE_ESTATE_STATUS_FAILED
} LfOnlineEstateStatus;

/**
 * LF_ONLINE_ESTATE_STATUS_LAST:
 * The highest #LfOnlineEstateStatus value.
 */
#define LF_ONLINE_ESTATE_STATUS_LAST (LF_ONLINE_ESTATE_STATUS_FAILED)

GType lf_online_estate_status_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_ESTATE_STATUS (lf_online_estate_status_get_type())

/**
 * lf_online_estate_args_valid:
 * @args: an a{sv} dictionary of a request or a reply
 * @from_client: %TRUE for a request: at most 24 entries whose values are
 *   booleans, integers, doubles or strings of at most 256 bytes, and
 *   under "item" one item state (load-wagon, checked by
 *   lf_server_item_rules_check_state()); %FALSE
 *   for a reply (any value types)
 *
 * The wire's check of a request's arguments or a reply's result: every
 * key is 1 to 32 bytes of lowercase letters, digits and '-'.
 *
 * Returns: %TRUE when acceptable
 */
gboolean
lf_online_estate_args_valid(
	GVariant *args,
	gboolean  from_client
);

/**
 * lf_online_estate_deed_id:
 * @map_x: the town's world map pixel X (0 .. 999)
 * @map_y: its Y (0 .. 499)
 * @building_key: the building's packed key in the town (0 or more)
 *
 * The realm-wide id of a building's deed: "b<X>-<Y>-<KEY>".
 *
 * Returns: (transfer full) (nullable): the id, %NULL out of range
 */
gchar *
lf_online_estate_deed_id(
	gint map_x,
	gint map_y,
	gint building_key
);

/**
 * lf_online_estate_town_buildings:
 * @session: the session
 *
 * The buildings of the current town: the session's building directory,
 * then those the economy added (as the M13 estate sees them).
 *
 * Returns: (transfer container) (element-type LfBuildingInfo): the
 *   buildings, borrowed from the session
 */
GPtrArray *
lf_online_estate_town_buildings(LfSession *session);

/**
 * lf_online_estate_building_here:
 * @session: the session
 * @building_key: a building key of the current town
 *
 * The facts of a building of the current town as a claim or an
 * appraisal sends them: the map pixel, the key, the building's type,
 * quality and name from the session's building directory, the
 * location's region and size.
 *
 * Returns: (transfer floating) (nullable): an a{sv} of the facts,
 *   %NULL outside a town or for an unknown building
 */
GVariant *
lf_online_estate_building_here(
	LfSession *session,
	gint       building_key
);

/* ------------------------------------------------------------------ */
/* LfOnlineEstate: the client's service                               */

#define LF_TYPE_ONLINE_ESTATE (lf_online_estate_get_type())
G_DECLARE_FINAL_TYPE(LfOnlineEstate, lf_online_estate, LF, ONLINE_ESTATE, GObject)

/**
 * lf_online_estate_new:
 * @client: the online client (kept by reference)
 *
 * Returns: (transfer full): the service, listening to @client's replies
 */
LfOnlineEstate *
lf_online_estate_new(LfOnlineClient *client);

/**
 * lf_online_estate_get_client:
 * @self: an #LfOnlineEstate
 *
 * Returns: (transfer none): the client
 */
LfOnlineClient *
lf_online_estate_get_client(LfOnlineEstate *self);

/**
 * lf_online_estate_request:
 * @self: an #LfOnlineEstate
 * @action: what to ask
 * @args: (transfer floating) (nullable): its arguments (a{sv}); an
 *   "intent" is added for the actions that move coins or deeds
 *
 * Sends a request while online.
 *
 * Returns: the request id (nonzero), or 0 when not online or @args are
 *   not valid
 */
guint64
lf_online_estate_request(
	LfOnlineEstate       *self,
	LfOnlineEstateAction  action,
	GVariant             *args
);

/**
 * LF_ONLINE_ESTATE_JOURNAL_VERSION:
 *
 * The layout version of the wagon journal file
 * ("estate-REALM-ACCOUNT.journal" in the journal directory: a GVariant
 * a{sv} in normal form, "version" u and "carries" aa{sv}, each with
 * "action" u, "args" a{sv} (the request with its intent), "steed" u and
 * "uid" t).  The gaps unit.
 */
#define LF_ONLINE_ESTATE_JOURNAL_VERSION (1)

/**
 * lf_online_estate_set_journal_dir:
 * @self: an #LfOnlineEstate
 * @dir: (nullable): the directory of the wagon journals (the online
 *   feature passes "online" beside the saves, as the market's)
 *
 * The gaps unit: wagon loads and takes (lf_online_estate_load_wagon(),
 * lf_online_estate_take_cargo()) are journaled there, per realm and
 * account, before they are sent, and applied to the game once when
 * answered; what a stopped game left is sent again (same intent) at the
 * next log-in.
 */
void
lf_online_estate_set_journal_dir(
	LfOnlineEstate *self,
	const gchar    *dir
);

/**
 * lf_online_estate_get_journal_path:
 * @self: an #LfOnlineEstate
 *
 * Returns: (transfer none) (nullable): the journal of the account logged
 *   in, %NULL without a directory or before a log-in
 */
const gchar *
lf_online_estate_get_journal_path(LfOnlineEstate *self);

/**
 * lf_online_estate_set_session:
 * @self: an #LfOnlineEstate
 * @session: (nullable): the game the wagon loads and takes apply to
 *   (kept weakly)
 */
void
lf_online_estate_set_session(
	LfOnlineEstate *self,
	LfSession      *session
);

/**
 * lf_online_estate_load_wagon:
 * @self: an #LfOnlineEstate
 * @steed: the player's M10 wagon, parked with the warden
 *
 * The gaps unit (M18's window did this unjournaled, and left the gold):
 * sends each item of the wagon's cargo with load-wagon (at most 64, one
 * intent each, journaled first), its gold pieces as coins ("gold");
 * when the warden answers that it holds one, it leaves the wagon's
 * cargo.  An item already on its way is not sent again.
 *
 * Returns: how many loads were sent or kept for the next log-in
 */
guint
lf_online_estate_load_wagon(
	LfOnlineEstate *self,
	guint           steed
);

/**
 * lf_online_estate_is_loading:
 * @self: an #LfOnlineEstate
 * @steed: an M10 wagon
 * @uid: an item of its cargo
 *
 * Returns: whether a load of that item awaits its answer
 */
gboolean
lf_online_estate_is_loading(
	LfOnlineEstate *self,
	guint           steed,
	guint64         uid
);

/**
 * lf_online_estate_take_cargo:
 * @self: an #LfOnlineEstate
 * @owner: the wagon's owner
 * @wagon: the owner's wagon number
 * @cargo: the cargo entry's id (an item, or coins)
 *
 * The gaps unit: take-cargo, journaled; the answer's item joins the
 * player's pack, its coins the player's gold, once.
 *
 * Returns: the request id, 0 when not sent now (kept for the next log-in
 *   when journaled)
 */
guint64
lf_online_estate_take_cargo(
	LfOnlineEstate *self,
	const gchar    *owner,
	guint           wagon,
	guint64         cargo
);

/**
 * lf_online_estate_poll:
 * @self: an #LfOnlineEstate
 *
 * Sends the journaled loads and takes waiting for the player to stand in
 * a room (after a log-in); the online feature calls it every frame, and
 * any message from the realm does it too.
 */
void
lf_online_estate_poll(LfOnlineEstate *self);

/**
 * lf_online_estate_get_pending_carries:
 * @self: an #LfOnlineEstate
 *
 * Returns: the journaled loads and takes not answered yet
 */
guint
lf_online_estate_get_pending_carries(LfOnlineEstate *self);

/**
 * lf_online_estate_retry:
 * @self: an #LfOnlineEstate
 * @request: an earlier request id of this service
 *
 * Sends the request again with its original intent (after a lost answer
 * or a reconnect): the server carries it out at most once and answers
 * with what happened.
 *
 * Returns: the new request id, or 0
 */
guint64
lf_online_estate_retry(
	LfOnlineEstate *self,
	guint64         request
);

/**
 * lf_online_estate_get_reply:
 * @self: an #LfOnlineEstate
 * @request: a request id
 * @status: (out) (optional): its status
 * @result: (out) (optional) (transfer full): its result (a{sv})
 *
 * The answer of one of the last 64 requests.
 *
 * Returns: %TRUE when it was answered
 */
gboolean
lf_online_estate_get_reply(
	LfOnlineEstate        *self,
	guint64                request,
	LfOnlineEstateStatus  *status,
	GVariant             **result
);

/**
 * lf_online_estate_get_summary:
 * @self: an #LfOnlineEstate
 *
 * Returns: (transfer full) (nullable): the result of the last summary
 */
GVariant *
lf_online_estate_get_summary(LfOnlineEstate *self);

/**
 * lf_online_estate_get_purse:
 * @self: an #LfOnlineEstate
 *
 * Returns: the coins in the realm purse as the last reply said, -1
 *   before any
 */
gint64
lf_online_estate_get_purse(LfOnlineEstate *self);

/**
 * lf_online_estate_get_for_session:
 * @session: the session
 *
 * Returns: (transfer none) (nullable): the online feature's estate
 *   service while the feature runs
 */
LfOnlineEstate *
lf_online_estate_get_for_session(LfSession *session);

/**
 * lf_online_estate_receive_item:
 * @session: the game's session (its item templates)
 * @record: a market item record (a{sv} with its "state"), as the warden's
 *   answers carry them (take-cargo, unpark-wagon, retrieve-wagon)
 * @into: the collection that receives it (the pack, a wagon's cargo)
 *
 * Makes the item the realm handed over and puts it into @into with a
 * fresh uid (the stored one may be another game's).  The M18
 * integration: the warden holds a wagon's cargo.
 *
 * Returns: %TRUE when the item fits this game and went in
 */
gboolean
lf_online_estate_receive_item(
	LfSession        *session,
	GVariant         *record,
	LfItemCollection *into
);

/**
 * LfOnlineEstate::reply:
 * @estate: the #LfOnlineEstate
 * @request: the request id
 * @action: the #LfOnlineEstateAction (as an integer)
 * @status: the #LfOnlineEstateStatus (as an integer)
 * @result: the result (a{sv})
 *
 * Emitted for every answer of the server.
 */

G_END_DECLS

#endif /* LF_ONLINE_ESTATE_H */

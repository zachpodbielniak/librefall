/*
 * lf-online-crafting.h - online professions and crafting orders: the
 * shared vocabulary of the wire and the client's end
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.2.  On a realm the account's professions (skills, ranks,
 * specialisations, recipes) live on the server, with the realm's
 * materials (fungible balances in the market's ledger, beside the
 * purse).  The server rolls every gather and every craft; the game only
 * asks and shows.  Players post crafting orders on the notice board: a
 * recipe, its reagents from the realm materials and a fee from the purse
 * held in escrow; a crafter claims the order, the server crafts it and
 * the product reaches the requester (materials into their realm
 * materials, an item through the mailbox).  Writs are the realm's own
 * daily orders.  The enums here are the values of the craft messages
 * (%LF_ONLINE_OPCODE_CRAFT and %LF_ONLINE_OPCODE_CRAFT_REPLY);
 * #LfOnlineCrafting is the client's end.  See docs/online/crafting.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ONLINE_CRAFTING_H
#define LF_ONLINE_CRAFTING_H

#include <glib-object.h>

#include "lf-types.h"
#include "items/lf-item-tier.h"
#include "online/lf-online-client.h"
#include "online/lf-online-market.h"
#include "online/lf-online-goods.h"
#include "professions/lf-professions.h"

G_BEGIN_DECLS

/**
 * LF_CRAFT_MAX_DURATION_HOURS:
 *
 * The longest a crafting order runs (a week).
 */
#define LF_CRAFT_MAX_DURATION_HOURS (168)

/**
 * LF_CRAFT_JOURNAL_VERSION:
 *
 * The layout version of the crafting journal file
 * ("crafting-REALM-ACCOUNT.journal": a GVariant a{sv} in normal form,
 * "version" u and "pending" aa{sv}: the material moves still unanswered).
 */
#define LF_CRAFT_JOURNAL_VERSION (1)

/**
 * LfCraftAction:
 * @LF_CRAFT_ACTION_STATE: the realm character's professions: body "known"
 *   aa{sv} ("id" s, "name" s, "skill" u, "max" u, "rank" s,
 *   "specialisation" s), "recipes" as, "bag" aa{sv} ("material" s,
 *   "tier" s, "count" x), "coins" x (nick "state")
 * @LF_CRAFT_ACTION_LEARN: learn a profession: args "profession" s
 *   (nick "learn")
 * @LF_CRAFT_ACTION_UNLEARN: forget one: args "profession" s
 *   (nick "unlearn")
 * @LF_CRAFT_ACTION_TRAIN: the next rank, paid from the purse: args
 *   "profession" s, "intent" s (nick "train")
 * @LF_CRAFT_ACTION_SPECIALISE: args "profession" s, "specialisation" s
 *   (nick "specialise")
 * @LF_CRAFT_ACTION_LEARN_RECIPE: a trainer's recipe, paid from the
 *   purse: args "recipe" s, "intent" s (nick "learn-recipe")
 * @LF_CRAFT_ACTION_DEPOSIT: materials from the game's bag into the realm
 *   materials: args "material" s, "tier" s, "count" x, "intent" s
 *   (nick "deposit")
 * @LF_CRAFT_ACTION_WITHDRAW: realm materials into the game's bag: args
 *   as deposit; body "material" s, "tier" s, "count" x (nick "withdraw")
 * @LF_CRAFT_ACTION_GATHER: gather a node kind; the server rolls the yield
 *   into the realm materials: args "node" s, "intent" s; body "yields"
 *   aa{sv} ("material" s, "tier" s, "count" x), "text" s (nick "gather")
 * @LF_CRAFT_ACTION_CRAFT: craft from the realm materials: args "recipe"
 *   s, "grade" u (#LfTimingGrade), "intent" s; body "tier" s, "count" i,
 *   "masterwork" b, "item" b (an item waits in the mailbox), "text" s
 *   (nick "craft")
 * @LF_CRAFT_ACTION_BOARD: the notice board: optional args "profession"
 *   s, "mine" b; body "orders" aa{sv} (nick "board")
 * @LF_CRAFT_ACTION_POST: post an order: args "recipe" s, "fee" x,
 *   "hours" u (1 .. %LF_CRAFT_MAX_DURATION_HOURS), optional "crafter" s
 *   (only this account may claim), "note" s, "materials" a{sx} (the
 *   realm materials to escrow; the best tiers when absent), "intent" s;
 *   body "order" s (nick "post")
 * @LF_CRAFT_ACTION_CLAIM: take an order: args "order" s (nick "claim")
 * @LF_CRAFT_ACTION_RELEASE: give a claimed order up: args "order" s
 *   (nick "release")
 * @LF_CRAFT_ACTION_FULFIL: craft a claimed order: args "order" s,
 *   "grade" u, "intent" s; body as craft plus "fee" x (nick "fulfil")
 * @LF_CRAFT_ACTION_CANCEL: withdraw an own order no one holds: args
 *   "order" s (nick "cancel")
 * @LF_CRAFT_ACTION_WRITS: today's writs: body "writs" aa{sv} ("writ" s,
 *   "recipe" s, "name" s, "profession" s, "reward" x, "done" b)
 *   (nick "writs")
 * @LF_CRAFT_ACTION_WRIT: craft a writ from the realm materials for its
 *   reward: args "writ" s, "grade" u, "intent" s (nick "writ")
 * @LF_CRAFT_ACTION_NOTIFY: a pushed event, from the server only: body
 *   "kind" s ("claimed", "released", "fulfilled", "crafted", "cancelled",
 *   "expired"), "order" s, "text" s (nick "notify")
 * @LF_CRAFT_ACTION_RESOLVE: after a lost connection or a stopped game:
 *   args "pending" a(us) (action, intent); body "resolved" aa{sv}
 *   ("action" u, "intent" s, "applied" b, "text" s) (nick "resolve")
 * @LF_CRAFT_ACTION_IMPORT: the game's professions and materials bag,
 *   once per account, into the realm (M18 integration): args
 *   "professions" a{sv} (lf_professions_save_state()); body as
 *   %LF_CRAFT_ACTION_STATE's, "text" naming the materials received
 *   (nick "import")
 *
 * What a craft request asks for; the reply echoes it.  Requests that
 * change realm goods carry an "intent": a client-chosen id of 1 .. 32
 * letters, digits, "-" or "_"; the server derives the ledger operation
 * from the account and the intent, so each is carried out at most once.
 */
typedef enum {
	LF_CRAFT_ACTION_STATE,
	LF_CRAFT_ACTION_LEARN,
	LF_CRAFT_ACTION_UNLEARN,
	LF_CRAFT_ACTION_TRAIN,
	LF_CRAFT_ACTION_SPECIALISE,
	LF_CRAFT_ACTION_LEARN_RECIPE,
	LF_CRAFT_ACTION_DEPOSIT,
	LF_CRAFT_ACTION_WITHDRAW,
	LF_CRAFT_ACTION_GATHER,
	LF_CRAFT_ACTION_CRAFT,
	LF_CRAFT_ACTION_BOARD,
	LF_CRAFT_ACTION_POST,
	LF_CRAFT_ACTION_CLAIM,
	LF_CRAFT_ACTION_RELEASE,
	LF_CRAFT_ACTION_FULFIL,
	LF_CRAFT_ACTION_CANCEL,
	LF_CRAFT_ACTION_WRITS,
	LF_CRAFT_ACTION_WRIT,
	LF_CRAFT_ACTION_NOTIFY,
	LF_CRAFT_ACTION_RESOLVE,
	LF_CRAFT_ACTION_IMPORT
} LfCraftAction;

GType lf_craft_action_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CRAFT_ACTION (lf_craft_action_get_type())

/**
 * lf_craft_material_resource:
 * @material: a material id
 * @tier: its tier (poor .. legendary)
 *
 * The ledger resource of a realm material: "m-MATERIAL-TIER" (the tier's
 * number).
 *
 * Returns: (transfer full) (nullable): the resource id, %NULL when too
 *   long or not a valid id
 */
gchar *
lf_craft_material_resource(
	const gchar *material,
	LfItemTier   tier
);

/**
 * lf_craft_resource_parse:
 * @resource: a ledger resource id
 * @out_material: (out) (optional) (transfer full): the material id
 * @out_tier: (out) (optional): its tier
 *
 * Returns: %TRUE for a realm material resource
 */
gboolean
lf_craft_resource_parse(
	const gchar  *resource,
	gchar       **out_material,
	LfItemTier   *out_tier
);

/**
 * lf_craft_ticket_new:
 * @recipe: the recipe
 * @tier: the decided tier
 * @count: the units
 * @masterwork: whether a masterwork
 * @seed: the affix seed
 * @crafter: the crafter's display name
 *
 * The item state of a product ticket: what the realm decided for an item
 * product, made into the item by the receiving game
 * (lf_professions_make_product()).  It has a "product" key, which no
 * real item state has.
 *
 * Returns: (transfer floating): the ticket, an a{sv}
 */
GVariant *
lf_craft_ticket_new(
	const gchar *recipe,
	LfItemTier   tier,
	gint         count,
	gboolean     masterwork,
	guint64      seed,
	const gchar *crafter
);

/**
 * lf_craft_ticket_parse:
 * @state: an item state from the market
 * @out_recipe: (out) (optional) (transfer none): the recipe
 * @out_tier: (out) (optional): the tier
 * @out_count: (out) (optional): the units
 * @out_seed: (out) (optional): the seed
 *
 * Returns: %TRUE when @state is a well-formed product ticket
 */
gboolean
lf_craft_ticket_parse(
	GVariant     *state,
	const gchar **out_recipe,
	LfItemTier   *out_tier,
	gint         *out_count,
	guint64      *out_seed
);

/* ------------------------------------------------------------------ */
/* LfOnlineCrafting                                                   */

#define LF_TYPE_ONLINE_CRAFTING (lf_online_crafting_get_type())
G_DECLARE_FINAL_TYPE(LfOnlineCrafting, lf_online_crafting, LF, ONLINE_CRAFTING, GObject)

/**
 * LfOnlineCrafting::reply:
 * @crafting: the crafting end
 * @request: the request id (0 for a pushed notice)
 * @action: the #LfCraftAction
 * @status: the #LfMarketStatus
 * @body: the reply's a{sv}
 *
 * The server answered (or pushed a notice).
 */

/**
 * lf_online_crafting_new:
 * @client: the client (kept by reference)
 * @session: (nullable): the session whose materials bag deposits and
 *   withdrawals move (not referenced; the online feature makes one per
 *   session)
 *
 * Returns: (transfer full): the client's crafting end
 */
LfOnlineCrafting *
lf_online_crafting_new(
	LfOnlineClient *client,
	LfSession      *session
);

/**
 * lf_online_crafting_get_session:
 * @self: an #LfOnlineCrafting
 *
 * Returns: (transfer none) (nullable): the session
 */
LfSession *
lf_online_crafting_get_session(LfOnlineCrafting *self);

/**
 * lf_online_crafting_get_client:
 * @self: an #LfOnlineCrafting
 *
 * Returns: (transfer none): the client
 */
LfOnlineClient *
lf_online_crafting_get_client(LfOnlineCrafting *self);

/**
 * lf_online_crafting_set_goods:
 * @self: an #LfOnlineCrafting
 * @goods: (nullable): the session's goods: a crafted item waits in the
 *   mailbox, and the goods collect it (and make it from its ticket)
 */
void
lf_online_crafting_set_goods(
	LfOnlineCrafting *self,
	LfOnlineGoods    *goods
);

/**
 * lf_online_crafting_set_journal_dir:
 * @self: an #LfOnlineCrafting
 * @dir: (nullable): where the crafting journals are kept, %NULL for none
 *
 * Material deposits and withdrawals still unanswered are journalled per
 * realm and account (written before the request is sent) and resolved
 * at the account's next log-in, like the market's goods.
 */
void
lf_online_crafting_set_journal_dir(
	LfOnlineCrafting *self,
	const gchar      *dir
);

/**
 * lf_online_crafting_get_journal_path:
 * @self: an #LfOnlineCrafting
 *
 * Returns: (transfer none) (nullable): the journal of the account logged
 *   in last
 */
const gchar *
lf_online_crafting_get_journal_path(LfOnlineCrafting *self);

/**
 * lf_online_crafting_request:
 * @self: an #LfOnlineCrafting
 * @action: what to ask (not %LF_CRAFT_ACTION_NOTIFY)
 * @args: (transfer floating) (nullable): the arguments, an a{sv}
 *
 * Sends a request; goods-moving ones (deposit, withdraw) go through
 * lf_online_crafting_deposit() and lf_online_crafting_withdraw() so the
 * bag stays right.
 *
 * Returns: the request id, 0 when not online or malformed
 */
guint64
lf_online_crafting_request(
	LfOnlineCrafting *self,
	LfCraftAction     action,
	GVariant         *args
);

/**
 * lf_online_crafting_new_intent:
 *
 * Returns: (transfer full): a fresh intent id (32 hex digits)
 */
gchar *
lf_online_crafting_new_intent(void);

/**
 * lf_online_crafting_deposit:
 * @self: an #LfOnlineCrafting
 * @material: a material in the game's bag
 * @tier: its tier
 * @count: units, positive
 * @error: return location for a #GError
 *
 * Takes the units out of the game's bag now and sends them to the realm
 * materials; a refusal puts them back.
 *
 * Returns: the request id, 0 with @error
 */
guint64
lf_online_crafting_deposit(
	LfOnlineCrafting  *self,
	const gchar       *material,
	LfItemTier         tier,
	gint64             count,
	GError           **error
);

/**
 * lf_online_crafting_withdraw:
 * @self: an #LfOnlineCrafting
 * @material: a realm material
 * @tier: its tier
 * @count: units, positive
 *
 * Asks for realm materials; the answer puts them into the game's bag.
 *
 * Returns: the request id, 0 when not sent
 */
guint64
lf_online_crafting_withdraw(
	LfOnlineCrafting *self,
	const gchar      *material,
	LfItemTier        tier,
	gint64            count
);

/**
 * lf_online_crafting_simple:
 * @self: an #LfOnlineCrafting
 * @action: a request taking one string argument and, for train,
 *   learn-recipe, gather, craft, post, fulfil and writ, an intent
 * @key: the argument's key ("profession", "recipe", "node", "order",
 *   "writ")
 * @value: its value
 * @grade: the timing grade for craft, fulfil and writ
 *
 * The one-argument requests in one call (scripts and the window).
 *
 * Returns: the request id, 0 when not sent
 */
guint64
lf_online_crafting_simple(
	LfOnlineCrafting *self,
	LfCraftAction     action,
	const gchar      *key,
	const gchar      *value,
	gint              grade
);

/**
 * lf_online_crafting_post:
 * @self: an #LfOnlineCrafting
 * @recipe: the recipe to order
 * @fee: the crafter's fee from the purse
 * @hours: how long the order runs
 * @crafter: (nullable): the only account that may claim it
 * @note: (nullable): a line for the crafter
 *
 * Returns: the request id, 0 when not sent
 */
guint64
lf_online_crafting_post(
	LfOnlineCrafting *self,
	const gchar      *recipe,
	gint64            fee,
	guint             hours,
	const gchar      *crafter,
	const gchar      *note
);

/**
 * lf_online_crafting_get_pending_count:
 * @self: an #LfOnlineCrafting
 *
 * Returns: material moves still unanswered (including unresolved ones)
 */
guint
lf_online_crafting_get_pending_count(LfOnlineCrafting *self);

/**
 * lf_online_crafting_import:
 * @self: an #LfOnlineCrafting
 * @professions: the game's professions (the session's)
 *
 * Sends the game's professions (skills, ranks, recipes, specialisations)
 * and its materials bag to the realm, once per account: the realm
 * checks every field and refuses the whole import on any lie, a guest
 * or a second import (docs/online/crafting.org, "Importing the crafts").
 *
 * Returns: the request id, 0 when not sent
 */
guint64
lf_online_crafting_import(
	LfOnlineCrafting *self,
	LfProfessions    *professions
);

/**
 * lf_online_crafting_get_state:
 * @self: an #LfOnlineCrafting
 *
 * Returns: (transfer none) (nullable): the last state body the server
 *   sent (%LF_CRAFT_ACTION_STATE)
 */
GVariant *
lf_online_crafting_get_state(LfOnlineCrafting *self);

/**
 * lf_online_crafting_get_board:
 * @self: an #LfOnlineCrafting
 *
 * Returns: (transfer none) (nullable): the orders of the last board
 *   reply (aa{sv})
 */
GVariant *
lf_online_crafting_get_board(LfOnlineCrafting *self);

/**
 * lf_online_crafting_get_writs:
 * @self: an #LfOnlineCrafting
 *
 * Returns: (transfer none) (nullable): the writs of the last writs
 *   reply (aa{sv})
 */
GVariant *
lf_online_crafting_get_writs(LfOnlineCrafting *self);

/**
 * lf_online_crafting_get_last_text:
 * @self: an #LfOnlineCrafting
 *
 * Returns: (transfer none) (nullable): the last line the server said
 *   (a result, a refusal, a notice)
 */
const gchar *
lf_online_crafting_get_last_text(LfOnlineCrafting *self);

/**
 * lf_online_crafting_gather_handler:
 * @professions: the session's professions
 * @node: the node kind
 * @user_data: an #LfOnlineCrafting
 *
 * An #LfProfessionsGatherFunc: while online with online professions on,
 * every gather goes to the realm.
 *
 * Returns: %TRUE when sent
 */
gboolean
lf_online_crafting_gather_handler(
	LfProfessions *professions,
	const gchar   *node,
	gpointer       user_data
);

G_END_DECLS

#endif /* LF_ONLINE_CRAFTING_H */

/*
 * lf-script-api-market.c - lf.market: player trade and the auction houses
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.1.  Scripts reach the market through the session's
 * #LfOnlineGoods (left by the "online" feature): the purse, deposits and
 * withdrawals, listings, collecting, the trade with another player, and
 * the auction house and trade windows (window and play tests).  Every
 * request is answered by the server later; the functions return the
 * request id (0 when it could not be sent) or whether the action was
 * sent.  Without the feature everything reports "disabled", 0 or FALSE.
 * See docs/mods/scripting-api.org and docs/online/market.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "online/lf-feature-online-private.h"

/* the session's goods, NULL when the feature is off */
static LfOnlineGoods *
market_goods(LfScriptApi *self)
{
	if (self->session == NULL)
		return NULL;
	return (LfOnlineGoods *)g_object_get_data(G_OBJECT(self->session), LF_FEATURE_ONLINE_GOODS_KEY);
}

static LfOnlineMarket *
market_end(LfScriptApi *self)
{
	LfOnlineGoods *goods;

	goods = market_goods(self);
	return goods != NULL ? lf_online_goods_get_market(goods) : NULL;
}

static LfUiManager *
market_ui(LfScriptApi *self)
{
	return self->game != NULL ? lf_game_get_ui(self->game) : NULL;
}

/* an item of the player's pack by its uid */
static LfItem *
pack_item(
	LfScriptApi *self,
	gdouble      uid
){
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	if (player == NULL || uid < 1.0)
		return NULL;
	return lf_item_collection_find(lf_entity_get_items(LF_ENTITY(player)), (guint64)uid);
}

static void
return_int(
	GValue *return_value,
	gint64  value
){
	g_value_init(return_value, G_TYPE_INT64);
	g_value_set_int64(return_value, value);
}

static void
return_bool(
	GValue   *return_value,
	gboolean  value
){
	g_value_init(return_value, G_TYPE_BOOLEAN);
	g_value_set_boolean(return_value, value);
}

static void
return_string(
	GValue      *return_value,
	const gchar *value
){
	g_value_init(return_value, G_TYPE_STRING);
	g_value_set_string(return_value, value != NULL ? value : "");
}

/* lf.market.state() -> "disabled" | the client's state nick */
static gboolean
host_market_state(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineMarket *market;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.market.state", n_args, 0, 0, error))
		return FALSE;
	market = market_end(LF_SCRIPT_API(user_data));
	return_string(return_value, market != NULL
	              ? lf_enum_to_nick(LF_TYPE_ONLINE_STATE,
	                                (gint)lf_online_client_get_state(lf_online_market_get_client(market)))
	              : "disabled");
	return TRUE;
}

/* lf.market.purse() -> the gold in the purse as last reported, -1 unknown */
static gboolean
host_market_purse(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineMarket *market;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.market.purse", n_args, 0, 0, error))
		return FALSE;
	market = market_end(LF_SCRIPT_API(user_data));
	return_int(return_value, market != NULL ? lf_online_market_get_purse(market) : -1);
	return TRUE;
}

/* lf.market.pending() -> requests the server has not answered yet */
static gboolean
host_market_pending(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineGoods *goods;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.market.pending", n_args, 0, 0, error))
		return FALSE;
	goods = market_goods(LF_SCRIPT_API(user_data));
	return_int(return_value, goods != NULL ? (gint64)lf_online_goods_get_pending_count(goods) : 0);
	return TRUE;
}

/* lf.market.deposit(gold) / lf.market.withdraw(gold) -> request id */
static gboolean
coins_call(
	const gchar   *name,
	gboolean       deposit,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineGoods *goods;
	gdouble coins;
	guint64 request;

	if (!lf_script_check_arity(name, n_args, 1, 1, error) ||
	    !lf_script_require_number(name, args, 0, &coins, error))
		return FALSE;
	goods = market_goods(LF_SCRIPT_API(user_data));
	request = 0;
	if (goods != NULL && coins >= 1.0 && coins <= (gdouble)G_MAXINT)
		request = deposit ? lf_online_goods_deposit(goods, (gint64)coins, NULL)
		                  : lf_online_goods_withdraw(goods, (gint64)coins);
	return_int(return_value, (gint64)request);
	return TRUE;
}

static gboolean
host_market_deposit(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return coins_call("lf.market.deposit", TRUE, n_args, args, return_value, user_data, error);
}

static gboolean
host_market_withdraw(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return coins_call("lf.market.withdraw", FALSE, n_args, args, return_value, user_data, error);
}

/* lf.market.sell(uid, house, minimum[, buyout[, duration]]) -> request id */
static gboolean
host_market_sell(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfOnlineGoods *goods;
	const gchar *house;
	LfItem *item;
	gdouble uid;
	gdouble minimum;
	gdouble buyout;
	gint duration;
	guint64 request;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.market.sell", n_args, 3, 5, error) ||
	    !lf_script_require_number("lf.market.sell", args, 0, &uid, error))
		return FALSE;
	house = lf_script_require_string("lf.market.sell", args, 1, error);
	if (house == NULL || !lf_script_require_number("lf.market.sell", args, 2, &minimum, error))
		return FALSE;
	buyout = 0.0;
	if (n_args > 3 && !lf_script_require_number("lf.market.sell", args, 3, &buyout, error))
		return FALSE;
	if (!lf_script_optional_nick("lf.market.sell", LF_TYPE_MARKET_DURATION, args, n_args, 4,
	                             LF_MARKET_DURATION_SHORT, &duration, error))
		return FALSE;
	goods = market_goods(self);
	item = pack_item(self, uid);
	request = 0;
	if (goods != NULL && item != NULL && lf_market_house_is_valid(house, NULL) && minimum >= 0.0 &&
	    buyout >= 0.0)
		request = lf_online_goods_sell(goods, item, house, (gint64)minimum, (gint64)buyout,
		                               (LfMarketDuration)duration, NULL);
	return_int(return_value, (gint64)request);
	return TRUE;
}

/* lf.market.collect_all() -> request id of the mailbox request */
static gboolean
host_market_collect_all(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineGoods *goods;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.market.collect_all", n_args, 0, 0, error))
		return FALSE;
	goods = market_goods(LF_SCRIPT_API(user_data));
	return_int(return_value, goods != NULL ? (gint64)lf_online_goods_collect_all(goods) : 0);
	return TRUE;
}

static const gchar *const trade_actions[] = {
	"invite", "accept", "decline", "gold", "remove", "confirm", "cancel", NULL
};

/* lf.market.trade(action[, target|gold|index]) -> whether it was sent:
 * "invite" [account, "" for the nearest], "accept", "decline", "gold"
 * amount, "remove" index, "confirm", "cancel" */
static gboolean
host_market_trade(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineMarket *market;
	const gchar *what;
	const gchar *target;
	gdouble number;
	gboolean sent;

	(void)scripting;
	if (!lf_script_check_arity("lf.market.trade", n_args, 1, 2, error))
		return FALSE;
	what = lf_script_require_string("lf.market.trade", args, 0, error);
	if (what == NULL)
		return FALSE;
	if (!g_strv_contains(trade_actions, what)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.market.trade: unknown action \"%s\"", what);
		return FALSE;
	}
	market = market_end(LF_SCRIPT_API(user_data));
	target = NULL;
	number = 0.0;
	if (n_args > 1 && G_VALUE_HOLDS_STRING(&args[1]))
		target = g_value_get_string(&args[1]);
	else if (n_args > 1 && !lf_script_require_number("lf.market.trade", args, 1, &number, error))
		return FALSE;
	sent = FALSE;
	if (market != NULL && number >= 0.0 && number <= (gdouble)LF_ONLINE_MAX_COINS) {
		GVariant *trade;
		const gchar *partner;

		/* accept and decline answer the partner of the current trade */
		partner = "";
		trade = lf_online_market_get_trade(market);
		if (trade != NULL)
			g_variant_get_child(trade, 2, "&s", &partner);
		if (g_strcmp0(what, "invite") == 0)
			sent = lf_online_market_trade(market, LF_TRADE_ACTION_INVITE, target, 0, NULL);
		else if (g_strcmp0(what, "accept") == 0)
			sent = lf_online_market_trade(market, LF_TRADE_ACTION_ACCEPT, partner, 0, NULL);
		else if (g_strcmp0(what, "decline") == 0)
			sent = lf_online_market_trade(market, LF_TRADE_ACTION_DECLINE, partner, 0, NULL);
		else if (g_strcmp0(what, "gold") == 0)
			sent = lf_online_market_trade(market, LF_TRADE_ACTION_SET_GOLD, NULL, (gint64)number, NULL);
		else if (g_strcmp0(what, "remove") == 0)
			sent = lf_online_market_trade(market, LF_TRADE_ACTION_REMOVE_ITEM, NULL, (gint64)number, NULL);
		else if (g_strcmp0(what, "confirm") == 0)
			sent = lf_online_market_trade(market, LF_TRADE_ACTION_CONFIRM, NULL, 0, NULL);
		else
			sent = lf_online_market_trade(market, LF_TRADE_ACTION_CANCEL, NULL, 0, NULL);
	}
	return_bool(return_value, sent);
	return TRUE;
}

/* lf.market.offer(uid) -> whether the item left the pack into the offer */
static gboolean
host_market_offer(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfScriptApi *self;
	LfOnlineGoods *goods;
	LfItem *item;
	gdouble uid;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (!lf_script_check_arity("lf.market.offer", n_args, 1, 1, error) ||
	    !lf_script_require_number("lf.market.offer", args, 0, &uid, error))
		return FALSE;
	goods = market_goods(self);
	item = pack_item(self, uid);
	return_bool(return_value, goods != NULL && item != NULL && lf_online_goods_offer(goods, item, NULL));
	return TRUE;
}

/* lf.market.trade_state() -> the trade's state nick ("none" without one) */
static gboolean
host_market_trade_state(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfOnlineMarket *market;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.market.trade_state", n_args, 0, 0, error))
		return FALSE;
	market = market_end(LF_SCRIPT_API(user_data));
	return_string(return_value, lf_enum_to_nick(LF_TYPE_TRADE_STATE, market != NULL
	              ? (gint)lf_online_market_get_trade_state(market) : (gint)LF_TRADE_STATE_NONE));
	return TRUE;
}

/*
 * The gaps unit: lf.market.trade_items() -> the items on both sides of
 * the last trade the server described ("(tussxa(sa{sv})xa(sa{sv})bbs)"),
 * 0 without one: a window script's sign that an offer arrived
 */
static gboolean
host_market_trade_items(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GVariant) first = NULL;
	g_autoptr(GVariant) second = NULL;
	LfOnlineMarket *market;
	GVariant *trade;
	gint64 count;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.market.trade_items", n_args, 0, 0, error))
		return FALSE;
	market = market_end(LF_SCRIPT_API(user_data));
	trade = market != NULL ? lf_online_market_get_trade(market) : NULL;
	count = 0;
	if (trade != NULL && g_variant_is_of_type(trade, G_VARIANT_TYPE("(tussxa(sa{sv})xa(sa{sv})bbs)"))) {
		first = g_variant_get_child_value(trade, 5);
		second = g_variant_get_child_value(trade, 7);
		count = (gint64)(g_variant_n_children(first) + g_variant_n_children(second));
	}
	return_int(return_value, count);
	return TRUE;
}

/* lf.market.open([region]) -> whether the auction house window opened on
 * that region's house (-1 or nothing: the realm's) */
static gboolean
host_market_open(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	gdouble region;

	(void)scripting;
	if (!lf_script_check_arity("lf.market.open", n_args, 0, 1, error))
		return FALSE;
	region = -1.0;
	if (n_args > 0 && !lf_script_require_number("lf.market.open", args, 0, &region, error))
		return FALSE;
	ui = market_ui(LF_SCRIPT_API(user_data));
	return_bool(return_value, ui != NULL && lf_ui_market_window_open(ui, (gint)region,
	            region >= 0.0 && region < (gdouble)LF_MARKET_MAX_REGIONS
	            ? lf_maps_file_get_region_name((guint)region) : NULL));
	return TRUE;
}

/* lf.market.click(part) / lf.market.trade_click(part) -> whether a shown
 * button of the auction house (trade) window was clicked */
static gboolean
host_market_click(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	const gchar *part;

	(void)scripting;
	if (!lf_script_check_arity("lf.market.click", n_args, 1, 1, error))
		return FALSE;
	part = lf_script_require_string("lf.market.click", args, 0, error);
	if (part == NULL)
		return FALSE;
	ui = market_ui(LF_SCRIPT_API(user_data));
	return_bool(return_value, ui != NULL && lf_ui_market_window_click(ui, part));
	return TRUE;
}

static gboolean
host_market_trade_click(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	const gchar *part;

	(void)scripting;
	if (!lf_script_check_arity("lf.market.trade_click", n_args, 1, 1, error))
		return FALSE;
	part = lf_script_require_string("lf.market.trade_click", args, 0, error);
	if (part == NULL)
		return FALSE;
	ui = market_ui(LF_SCRIPT_API(user_data));
	return_bool(return_value, ui != NULL && lf_ui_player_trade_window_click(ui, part));
	return TRUE;
}

/* lf.market.row(i) -> the text of a row of the auction house window, "" */
static gboolean
host_market_row(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;
	gdouble row;

	(void)scripting;
	if (!lf_script_check_arity("lf.market.row", n_args, 1, 1, error) ||
	    !lf_script_require_number("lf.market.row", args, 0, &row, error))
		return FALSE;
	ui = market_ui(LF_SCRIPT_API(user_data));
	return_string(return_value, ui != NULL && row >= 0.0 && row < (gdouble)LF_UI_MARKET_WINDOW_ROWS
	              ? lf_ui_market_window_get_row(ui, (guint)row) : NULL);
	return TRUE;
}

/* lf.market.status() -> the auction house window's status line, "" */
static gboolean
host_market_status(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfUiManager *ui;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.market.status", n_args, 0, 0, error))
		return FALSE;
	ui = market_ui(LF_SCRIPT_API(user_data));
	return_string(return_value, ui != NULL ? lf_ui_market_window_get_status(ui) : NULL);
	return TRUE;
}

const LfHostFunction lf_script_api_market_functions[] = {
	{ "lf_market_state", host_market_state },
	{ "lf_market_purse", host_market_purse },
	{ "lf_market_pending", host_market_pending },
	{ "lf_market_deposit", host_market_deposit },
	{ "lf_market_withdraw", host_market_withdraw },
	{ "lf_market_sell", host_market_sell },
	{ "lf_market_collect_all", host_market_collect_all },
	{ "lf_market_trade", host_market_trade },
	{ "lf_market_offer", host_market_offer },
	{ "lf_market_trade_state", host_market_trade_state },
	{ "lf_market_open", host_market_open },
	{ "lf_market_click", host_market_click },
	{ "lf_market_trade_click", host_market_trade_click },
	{ "lf_market_row", host_market_row },
	{ "lf_market_status", host_market_status },
	/* the gaps unit */
	{ "lf_market_trade_items", host_market_trade_items },
	{ NULL, NULL }
};

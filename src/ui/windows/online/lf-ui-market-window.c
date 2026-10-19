/*
 * lf-ui-market-window.c - the auction house window and the trade window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.1.  Two 320x200 panels built the first time they open,
 * like the online window, so they need no line in
 * lf_ui_windows_install().  Both act only through the player's
 * #LfOnlineGoods (lf_ui_market_window_set_goods()): the windows send
 * requests and show what the server answered; the goods move items and
 * gold between the pack and the market.
 *
 * The auction house window keeps one page of rows for its tab (Browse:
 * the house's lots; Sell: the pack's tradable items; Mine: the player's
 * lots and leading bids; Mailbox: the deliveries), reloads the tab after
 * every answer that changed something, and asks amounts through the
 * input box.  The trade window follows the market's trade state.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define MW_GOODS_KEY  "lf-ui-market-window-goods"
#define MW_STATE_KEY  "lf-ui-market-window"
#define TW_STATE_KEY  "lf-ui-trade-window"

#define ROW_TOP     (36.0f)
#define ROW_H       (12.0f)
#define BUTTON_H    (11.0f)
#define ROW_CHARS   (60)
#define TRADE_ROWS  (6)

typedef enum {
	TAB_BROWSE,
	TAB_SELL,
	TAB_MINE,
	TAB_MAILBOX,
	TAB_ORDERS        /* the gaps unit: the house's buy orders */
} MwTab;

enum {
	MW_TAB_BROWSE,
	MW_TAB_SELL,
	MW_TAB_MINE,
	MW_TAB_MAILBOX,
	MW_TAB_ORDERS,
	MW_HOUSE,
	MW_SEARCH,
	MW_TIER,
	MW_SLOT,
	MW_SORT,
	MW_PREV,
	MW_NEXT,
	MW_ACTION0,
	MW_ACTION1,
	MW_ACTION2,
	MW_DEPOSIT,
	MW_WITHDRAW,
	MW_BANK,
	MW_CLOSE,
	MW_ROW0        /* .. MW_ROW0 + LF_UI_MARKET_WINDOW_ROWS - 1 */
};

enum {
	TW_OFFER,
	TW_GOLD,
	TW_CONFIRM,
	TW_CANCEL,
	TW_ACCEPT,
	TW_DECLINE,
	TW_CLOSE,
	TW_MINE0,      /* .. TW_MINE0 + TRADE_ROWS - 1 */
	TW_THEIRS0 = TW_MINE0 + TRADE_ROWS
};

typedef struct {
	gint              region;       /* the auctioneer's region, -1 for none */
	gchar            *region_name;
	gboolean          realm;        /* showing the realm-wide house */
	MwTab             tab;
	gchar            *text;         /* the search words */
	gint              tier;         /* an LfItemTier, -1 for any */
	gint              slot;         /* an index into the slot classes, -1 for any */
	LfMarketSort      sort;
	guint             page;
	guint             pages;
	gint              selected;     /* a row, -1 for none */
	LfMarketDuration  duration;     /* of the next listing */
	GVariant         *rows;         /* aa{sv} of the shown tab (not Sell) */
	GPtrArray        *items;        /* LfItem*: the Sell tab's candidates */
	guint64           loading;      /* the request that fills the rows */
	gchar            *status;
	gint64            minimum;      /* a listing being asked: its minimum */
	/* the gaps unit: bulk listings and buy orders */
	gboolean          bulk;         /* the next listing sells the stack by the unit */
	gchar            *want_kind;    /* the kind last selected in Browse ("GROUP:INDEX") */
	gchar            *want_name;
	guint             want_units;   /* a buy order being asked: its units */
	gulong            reply_id;
	gulong            trade_id;
} MwState;

typedef struct {
	gboolean picking;               /* the Mine rows list the pack */
	guint    pick_page;
	gchar   *note;
} TwState;

static const gchar *const durations[] = { "12 h", "24 h", "48 h" };

/* ------------------------------------------------------------------ */
/* State                                                              */

static void
mw_state_free(gpointer data)
{
	MwState *state;

	state = (MwState *)data;
	g_free(state->region_name);
	g_free(state->text);
	g_clear_pointer(&state->rows, g_variant_unref);
	g_clear_pointer(&state->items, g_ptr_array_unref);
	g_free(state->status);
	g_free(state->want_kind);
	g_free(state->want_name);
	g_free(state);
}

static MwState *
mw_state(LfUiManager *ui)
{
	MwState *state;

	state = (MwState *)g_object_get_data(G_OBJECT(ui), MW_STATE_KEY);
	if (state == NULL) {
		state = g_new0(MwState, 1);
		state->region = -1;
		state->tier = -1;
		state->slot = -1;
		state->selected = -1;
		g_object_set_data_full(G_OBJECT(ui), MW_STATE_KEY, state, mw_state_free);
	}
	return state;
}

static void
tw_state_free(gpointer data)
{
	TwState *state;

	state = (TwState *)data;
	g_free(state->note);
	g_free(state);
}

static TwState *
tw_state(LfUiManager *ui)
{
	TwState *state;

	state = (TwState *)g_object_get_data(G_OBJECT(ui), TW_STATE_KEY);
	if (state == NULL) {
		state = g_new0(TwState, 1);
		g_object_set_data_full(G_OBJECT(ui), TW_STATE_KEY, state, tw_state_free);
	}
	return state;
}

LfOnlineGoods *
lf_ui_market_window_get_goods(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	return (LfOnlineGoods *)g_object_get_data(G_OBJECT(ui), MW_GOODS_KEY);
}

static LfOnlineMarket *
get_market(LfUiManager *ui)
{
	LfOnlineGoods *goods;

	goods = lf_ui_market_window_get_goods(ui);
	return goods != NULL ? lf_online_goods_get_market(goods) : NULL;
}

static LfEntity *
get_player(LfUiManager *ui)
{
	LfOnlineGoods *goods;
	LfPlayer *player;

	goods = lf_ui_market_window_get_goods(ui);
	player = goods != NULL ? lf_session_get_player(lf_online_goods_get_session(goods)) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static void
set_status(
	LfUiManager *ui,
	const gchar *text
){
	MwState *state;

	state = mw_state(ui);
	g_free(state->status);
	state->status = g_strdup(text);
}

/* the filterable slot classes, from LfEquipSlot's nicks */
static GPtrArray *
slot_classes(void)
{
	static GPtrArray *classes;

	if (g_once_init_enter(&classes)) {
		GPtrArray *list;
		GEnumClass *enum_class;
		guint i;

		list = g_ptr_array_new();
		enum_class = (GEnumClass *)g_type_class_ref(LF_TYPE_EQUIP_SLOT);
		for (i = 0; i < enum_class->n_values; i++) {
			gchar *slot_class;
			gboolean known;
			guint j;

			slot_class = lf_market_slot_class(enum_class->values[i].value_nick);
			known = g_strcmp0(slot_class, "none") == 0 || g_str_has_prefix(slot_class, "unknown");
			for (j = 0; !known && j < list->len; j++)
				known = g_strcmp0((const gchar *)g_ptr_array_index(list, j), slot_class) == 0;
			if (known)
				g_free(slot_class);
			else
				g_ptr_array_add(list, slot_class);
		}
		g_type_class_unref(enum_class);
		g_once_init_leave(&classes, list);
	}
	return classes;
}

static const gchar *
house_id(MwState *state)
{
	static gchar region_house[32];

	if (state->realm || state->region < 0)
		return LF_MARKET_REALM_HOUSE;
	g_snprintf(region_house, sizeof(region_house), "region-%d", state->region);
	return region_house;
}

/* ------------------------------------------------------------------ */
/* The capital                                                        */

gint
lf_market_capital_index(
	const LfLocationSummary *locations,
	guint                    n_locations,
	const gchar             *region_name
){
	gint first;
	guint i;

	g_return_val_if_fail(locations != NULL || n_locations == 0, -1);

	first = -1;
	for (i = 0; i < n_locations; i++) {
		if (locations[i].location_type != LF_LOCATION_TYPE_TOWN_CITY)
			continue;
		if (region_name != NULL && g_ascii_strcasecmp(locations[i].name, region_name) == 0)
			return (gint)i;
		if (first < 0)
			first = (gint)i;
	}
	return first;
}

/* the region whose capital the player stands in, -1 elsewhere */
static gint
capital_region(
	LfSession    *session,
	const gchar **region_name
){
	g_autoptr(LfRegion) region = NULL;
	const LfLocationSummary *locations;
	LfLocation *location;
	LfWorld *world;
	LfMapsFile *maps;
	guint n_locations;
	guint index;

	world = session != NULL ? lf_session_get_world(session) : NULL;
	location = world != NULL ? lf_world_get_location(world) : NULL;
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (location == NULL || maps == NULL)
		return -1;
	index = lf_location_get_region_index(location);
	region = lf_maps_file_get_region(maps, index, NULL);
	if (region == NULL)
		return -1;
	locations = lf_region_get_locations(region, &n_locations);
	if (lf_market_capital_index(locations, n_locations, lf_location_get_region_name(location)) !=
	    (gint)lf_location_get_location_index(location))
		return -1;
	if (region_name != NULL)
		*region_name = lf_location_get_region_name(location);
	return (gint)index;
}

/* ------------------------------------------------------------------ */
/* Rows                                                               */

static gchar *
coins_text(gint64 coins)
{
	return g_strdup_printf("%" G_GINT64_FORMAT, coins);
}

static gchar *
time_text(gint64 seconds)
{
	if (seconds >= 3600)
		return g_strdup_printf("%" G_GINT64_FORMAT " h", seconds / 3600);
	if (seconds >= 60)
		return g_strdup_printf("%" G_GINT64_FORMAT " min", seconds / 60);
	return g_strdup(LF_TR("ending"));
}

static gchar *
listing_text(GVariant *listing)
{
	g_autofree gchar *price = NULL;
	g_autofree gchar *left = NULL;
	const gchar *name;
	const gchar *tier;
	const gchar *seller;
	gint64 value;
	gint64 buyout;
	gint64 time_left;
	gboolean mine;
	gboolean leading;
	guint32 units;
	GString *text;

	if (!g_variant_lookup(listing, "name", "&s", &name))
		name = "?";
	if (!g_variant_lookup(listing, "tier", "&s", &tier))
		tier = "none";
	if (!g_variant_lookup(listing, "seller-name", "&s", &seller))
		seller = "";
	if (!g_variant_lookup(listing, "price", "x", &value))
		value = 0;
	if (!g_variant_lookup(listing, "buyout", "x", &buyout))
		buyout = 0;
	if (!g_variant_lookup(listing, "time-left", "x", &time_left))
		time_left = 0;
	if (!g_variant_lookup(listing, "mine", "b", &mine))
		mine = FALSE;
	if (!g_variant_lookup(listing, "leading", "b", &leading))
		leading = FALSE;
	if (!g_variant_lookup(listing, "units", "u", &units))
		units = 0;
	price = coins_text(value);
	left = time_text(time_left);
	text = g_string_new(name);
	if (g_strcmp0(tier, "none") != 0)
		g_string_append_printf(text, " [%s]", tier);
	/* the gaps unit: a bulk listing shows its units and one unit's price */
	if (units > 0) {
		g_autofree gchar *count = g_strdup_printf("%u", units);

		g_string_append_printf(text, LF_TR("  %s left at %s g each"), count, price);
	} else {
		g_string_append_printf(text, "  %s g", price);
	}
	if (buyout > 0) {
		g_autofree gchar *amount = coins_text(buyout);

		/* a marked string holds no format macro: numbers go in as text */
		g_string_append_printf(text, LF_TR("  buy %s g"), amount);
	}
	g_string_append_printf(text, "  %s", left);
	if (mine)
		g_string_append(text, LF_TR("  (yours)"));
	else if (leading)
		g_string_append(text, LF_TR("  (leading)"));
	else if (seller[0] != '\0')
		g_string_append_printf(text, "  %s", seller);
	return g_string_free(text, FALSE);
}

/* the gaps unit: a buy order's row */
static gchar *
order_text(GVariant *order)
{
	g_autofree gchar *price = NULL;
	g_autofree gchar *left = NULL;
	g_autofree gchar *count = NULL;
	const gchar *name;
	const gchar *buyer;
	gint64 unit_price;
	gint64 time_left;
	guint32 units;
	gboolean mine;

	if (!g_variant_lookup(order, "name", "&s", &name))
		name = "?";
	if (!g_variant_lookup(order, "buyer-name", "&s", &buyer))
		buyer = "";
	if (!g_variant_lookup(order, "unit-price", "x", &unit_price))
		unit_price = 0;
	if (!g_variant_lookup(order, "units", "u", &units))
		units = 0;
	if (!g_variant_lookup(order, "time-left", "x", &time_left))
		time_left = 0;
	if (!g_variant_lookup(order, "mine", "b", &mine))
		mine = FALSE;
	price = coins_text(unit_price);
	left = time_text(time_left);
	count = g_strdup_printf("%u", units);
	return g_strdup_printf(LF_TR("Wanted: %s x%s at %s g each  %s  %s"), name, count, price, left,
	                       mine ? LF_TR("(yours)") : buyer);
}

/* whether a row's record is a buy order (Orders, Mine) */
static gboolean
is_order(GVariant *record)
{
	return record != NULL && g_variant_lookup(record, "order", "&s", NULL);
}

static gchar *
entry_text(GVariant *entry)
{
	const gchar *name;
	const gchar *note;
	guint32 kind;
	gint64 coins;

	if (!g_variant_lookup(entry, "name", "&s", &name))
		name = "";
	if (!g_variant_lookup(entry, "note", "&s", &note))
		note = "";
	if (!g_variant_lookup(entry, "kind", "u", &kind))
		kind = LF_MARKET_DELIVERY_RETURNED;
	if (!g_variant_lookup(entry, "coins", "x", &coins))
		coins = 0;
	switch ((LfMarketDeliveryKind)kind) {
	case LF_MARKET_DELIVERY_WON:
		return g_strdup_printf(LF_TR("Won: %s"), name);
	case LF_MARKET_DELIVERY_TRADE:
		return g_strdup_printf(LF_TR("Traded: %s"), name);
	case LF_MARKET_DELIVERY_RETURNED:
		return g_strdup_printf(LF_TR("Returned: %s"), name);
	case LF_MARKET_DELIVERY_ESCROW:
		return g_strdup_printf(LF_TR("In a trade: %s"), name);
	case LF_MARKET_DELIVERY_CRAFTED:
		return g_strdup_printf(LF_TR("Crafted: %s"), name);
	case LF_MARKET_DELIVERY_BOUGHT:
		return g_strdup_printf(LF_TR("Bought: %s"), name);
	case LF_MARKET_DELIVERY_LOOT:
		return g_strdup_printf(LF_TR("Loot: %s"), name);
	case LF_MARKET_DELIVERY_SOLD:
	case LF_MARKET_DELIVERY_OUTBID:
	default:
		return g_strdup(note[0] != '\0' ? note : name);
	}
}

static gchar *
item_text(LfItem *item)
{
	g_autofree gchar *name = NULL;

	name = lf_item_get_name(item);
	if (lf_item_get_tier(item) != LF_ITEM_TIER_NONE)
		return g_strdup_printf(LF_TR("%s [%s]  worth %d g"), name,
		                       lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)lf_item_get_tier(item)),
		                       lf_item_get_value(item));
	return g_strdup_printf(LF_TR("%s  worth %d g"), name, lf_item_get_value(item));
}

/* the pack's items that may be listed or offered */
static GPtrArray *
tradable_items(LfUiManager *ui)
{
	LfOnlineGoods *goods;
	LfEntity *player;
	GPtrArray *items;
	LfItemCollection *pack;
	guint i;

	items = g_ptr_array_new_with_free_func(g_object_unref);
	goods = lf_ui_market_window_get_goods(ui);
	player = get_player(ui);
	if (goods == NULL || player == NULL)
		return items;
	pack = lf_entity_get_items(player);
	for (i = 0; i < lf_item_collection_get_count(pack); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(pack, i);
		if (item != NULL && lf_online_goods_can_trade(goods, item, NULL))
			g_ptr_array_add(items, g_object_ref(item));
	}
	return items;
}

/* the selected row's record (Browse, Mine, Mailbox): a full reference */
static GVariant *
selected_record(MwState *state)
{
	if (state->rows == NULL || state->selected < 0 ||
	    (gsize)state->selected >= g_variant_n_children(state->rows))
		return NULL;
	return g_variant_get_child_value(state->rows, (gsize)state->selected);
}

static LfItem *
selected_item(MwState *state)
{
	guint index;

	if (state->items == NULL || state->selected < 0)
		return NULL;
	index = state->page * LF_UI_MARKET_WINDOW_ROWS + (guint)state->selected;
	return index < state->items->len ? (LfItem *)g_ptr_array_index(state->items, index) : NULL;
}

/* ------------------------------------------------------------------ */
/* Requests                                                           */

static void
load_tab(LfUiManager *ui)
{
	LfOnlineMarket *market;
	MwState *state;

	state = mw_state(ui);
	market = get_market(ui);
	state->selected = -1;
	state->loading = 0;
	if (market == NULL)
		return;
	switch (state->tab) {
	case TAB_BROWSE: {
		GPtrArray *classes;
		const gchar *tier;
		const gchar *slot;

		classes = slot_classes();
		tier = state->tier >= 0 ? lf_enum_to_nick(LF_TYPE_ITEM_TIER, state->tier) : NULL;
		slot = state->slot >= 0 && (guint)state->slot < classes->len
		       ? (const gchar *)g_ptr_array_index(classes, state->slot) : NULL;
		state->loading = lf_online_market_browse(market, house_id(state), state->text, tier, slot,
		                                         state->sort, FALSE, state->page,
		                                         LF_UI_MARKET_WINDOW_ROWS);
		break;
	}
	case TAB_MINE: {
		GVariantDict args;

		g_variant_dict_init(&args, NULL);
		state->loading = lf_online_market_request(market, LF_MARKET_ACTION_MINE, g_variant_dict_end(&args));
		break;
	}
	case TAB_MAILBOX:
		state->loading = lf_online_market_request(market, LF_MARKET_ACTION_MAILBOX, NULL);
		break;
	case TAB_ORDERS:
		state->loading = lf_online_market_orders(market, house_id(state), NULL, state->page);
		break;
	case TAB_SELL:
	default:
		g_clear_pointer(&state->items, g_ptr_array_unref);
		state->items = tradable_items(ui);
		state->pages = MAX((state->items->len + LF_UI_MARKET_WINDOW_ROWS - 1) / LF_UI_MARKET_WINDOW_ROWS,
		                   1u);
		if (state->page >= state->pages)
			state->page = state->pages - 1;
		break;
	}
	/* the purse comes with every answer; ask once when unknown */
	if (lf_online_market_get_purse(market) < 0)
		lf_online_market_request(market, LF_MARKET_ACTION_PURSE, NULL);
}

/* ------------------------------------------------------------------ */
/* Refresh                                                            */

static void
set_button(
	LfUiWindows *w,
	const gchar *name,
	const gchar *text,
	gboolean     shown
){
	LfUiFrame *frame;

	frame = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
	if (frame == NULL)
		return;
	lf_ui_button_set_text(LF_UI_BUTTON(frame), text != NULL ? text : "");
	lf_ui_win_set_shown(w, name, shown);
}

/* ------------------------------------------------------------------ */
/* M21 integration (U21.3): the item tooltips on the rows              */

/*
 * record_item:
 * The item a listing, a mailbox entry or a trade offer carries: its
 * "state" (lf_item_save_state()), directly or under "item"
 * (lf_market_item_to_variant()), built with the session's templates.
 * NULL when the record has none or the state does not load.
 */
static LfItem *
record_item(
	LfUiManager *ui,
	GVariant    *record
){
	g_autoptr(GVariant) inner = NULL;
	g_autoptr(GVariant) state = NULL;
	LfOnlineGoods *goods;
	LfSession *session;

	goods = lf_ui_market_window_get_goods(ui);
	session = goods != NULL ? lf_online_goods_get_session(goods) : NULL;
	if (session == NULL || record == NULL || lf_session_get_item_templates(session) == NULL)
		return NULL;
	inner = g_variant_lookup_value(record, "item", G_VARIANT_TYPE_VARDICT);
	state = g_variant_lookup_value(inner != NULL ? inner : record, "state", G_VARIANT_TYPE_VARDICT);
	if (state == NULL)
		return NULL;
	return lf_item_new_from_state(lf_session_get_item_templates(session), state, NULL);
}

/* binds row @name to @item's tooltip (@price < 0: the item's value), or unbinds it */
static void
bind_row(
	LfUiWindows     *w,
	const gchar     *name,
	LfItem          *item,
	LfTooltipSource  source,
	const gchar     *price_label,
	gint64           price
){
	LfUiFrame *frame;

	frame = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
	if (frame == NULL)
		return;
	if (item == NULL)
		lf_ui_item_tooltip_unbind(frame);
	else
		lf_ui_item_tooltip_bind(frame, item, source, price_label, (gint)CLAMP(price, -1, (gint64)G_MAXINT));
}

static void
mw_refresh(LfUiWindows *w)
{
	g_autofree gchar *title = NULL;
	g_autofree gchar *purse = NULL;
	LfOnlineMarket *market;
	LfEntity *player;
	MwState *state;
	GPtrArray *classes;
	gboolean browse;
	guint i;

	state = mw_state(w->ui);
	market = get_market(w->ui);
	player = get_player(w->ui);
	classes = slot_classes();

	if (state->realm || state->region < 0)
		title = g_strdup(LF_TR("The realm's auction house"));
	else
		title = g_strdup_printf(LF_TR("Auction house of %s"),
		                        state->region_name != NULL ? state->region_name : "");
	lf_ui_win_set_text(w, LF_UI_MARKET_WINDOW_NAME "Title", title);
	{
		g_autofree gchar *amount = coins_text(market != NULL ? MAX(lf_online_market_get_purse(market), (gint64)0)
		                                                      : 0);

		purse = g_strdup_printf(LF_TR("Purse %s g   Pack %d g"), amount,
		                        player != NULL ? lf_entity_get_gold(player) : 0);
	}
	lf_ui_win_set_text(w, LF_UI_MARKET_WINDOW_NAME "Purse", purse);
	set_button(w, LF_UI_MARKET_WINDOW_NAME "House",
	           state->realm || state->region < 0 ? LF_TR("Realm") : LF_TR("Region"), state->region >= 0);

	/* the filters belong to Browse */
	browse = state->tab == TAB_BROWSE;
	{
		g_autofree gchar *search = NULL;
		g_autofree gchar *tier = NULL;
		g_autofree gchar *slot = NULL;
		g_autofree gchar *sort = NULL;

		search = g_strdup_printf(LF_TR("Find: %s"), state->text != NULL && state->text[0] != '\0'
		                                            ? state->text : LF_TR("all"));
		tier = g_strdup_printf(LF_TR("Tier: %s"), state->tier >= 0
		                       ? lf_enum_to_nick(LF_TYPE_ITEM_TIER, state->tier) : LF_TR("any"));
		slot = g_strdup_printf(LF_TR("Slot: %s"), state->slot >= 0 && (guint)state->slot < classes->len
		                       ? (const gchar *)g_ptr_array_index(classes, state->slot) : LF_TR("any"));
		sort = g_strdup_printf(LF_TR("By: %s"), lf_enum_to_nick(LF_TYPE_MARKET_SORT, (gint)state->sort));
		set_button(w, LF_UI_MARKET_WINDOW_NAME "Search", search, browse);
		set_button(w, LF_UI_MARKET_WINDOW_NAME "Tier", tier, browse);
		set_button(w, LF_UI_MARKET_WINDOW_NAME "Slot", slot, browse);
		set_button(w, LF_UI_MARKET_WINDOW_NAME "Sort", sort, browse);
	}
	set_button(w, LF_UI_MARKET_WINDOW_NAME "Prev", "<",
	           (browse || state->tab == TAB_SELL || state->tab == TAB_ORDERS) && state->page > 0);
	set_button(w, LF_UI_MARKET_WINDOW_NAME "Next", ">",
	           (browse || state->tab == TAB_SELL || state->tab == TAB_ORDERS) && state->page + 1 < state->pages);

	/* the rows */
	for (i = 0; i < LF_UI_MARKET_WINDOW_ROWS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *text = NULL;
		g_autofree gchar *shown = NULL;

		name = g_strdup_printf(LF_UI_MARKET_WINDOW_NAME "Row%u", i);
		if (state->tab == TAB_SELL) {
			guint index;
			LfItem *item;

			index = state->page * LF_UI_MARKET_WINDOW_ROWS + i;
			item = state->items != NULL && index < state->items->len
			       ? (LfItem *)g_ptr_array_index(state->items, index) : NULL;
			if (item != NULL)
				text = item_text(item);
			bind_row(w, name, item, LF_TOOLTIP_SOURCE_MARKET, NULL, -1);
		} else if (state->rows != NULL && i < g_variant_n_children(state->rows)) {
			g_autoptr(GVariant) record = g_variant_get_child_value(state->rows, i);
			g_autoptr(LfItem) item = NULL;
			gint64 price;

			text = state->tab == TAB_MAILBOX ? entry_text(record)
			       : is_order(record) ? order_text(record) : listing_text(record);
			item = record_item(w->ui, record);
			if (state->tab == TAB_MAILBOX || !g_variant_lookup(record, "price", "x", &price))
				price = -1;
			bind_row(w, name, item, LF_TOOLTIP_SOURCE_MARKET,
			         price >= 0 ? LF_TR("Current Bid") : NULL, price);
		} else {
			bind_row(w, name, NULL, LF_TOOLTIP_SOURCE_MARKET, NULL, -1);
		}
		if (text != NULL) {
			if (g_utf8_strlen(text, -1) > ROW_CHARS) {
				gchar *cut;

				cut = g_utf8_substring(text, 0, ROW_CHARS);
				g_free(text);
				text = cut;
			}
			shown = g_strconcat((gint)i == state->selected ? "> " : "  ", text, NULL);
		}
		set_button(w, name, shown, shown != NULL);
	}

	/* the actions of the tab */
	{
		g_autoptr(GVariant) record = NULL;
		gint64 buyout;
		gboolean has_bid;
		gboolean mine;
		guint32 units;

		record = selected_record(state);
		units = 0;
		buyout = 0;
		has_bid = FALSE;
		mine = FALSE;
		if (record != NULL) {
			(void)g_variant_lookup(record, "buyout", "x", &buyout);
			(void)g_variant_lookup(record, "has-bid", "b", &has_bid);
			(void)g_variant_lookup(record, "mine", "b", &mine);
		}
		if (record != NULL)
			(void)g_variant_lookup(record, "units", "u", &units);
		switch (state->tab) {
		case TAB_BROWSE:
			/* the gaps unit: a bulk listing is bought by the unit */
			set_button(w, LF_UI_MARKET_WINDOW_NAME "Action0", LF_TR("Bid"), record != NULL && !mine && units == 0);
			set_button(w, LF_UI_MARKET_WINDOW_NAME "Action1", units > 0 ? LF_TR("Buy units") : LF_TR("Buy out"),
			           record != NULL && !mine && (buyout > 0 || units > 0));
			set_button(w, LF_UI_MARKET_WINDOW_NAME "Action2", LF_TR("Prices"), record != NULL);
			break;
		case TAB_SELL:
			set_button(w, LF_UI_MARKET_WINDOW_NAME "Action0", LF_TR("List"), selected_item(state) != NULL);
			{
				g_autofree gchar *length = NULL;

				length = g_strdup_printf(LF_TR("Runs %s"), durations[CLAMP((gint)state->duration, 0, 2)]);
				set_button(w, LF_UI_MARKET_WINDOW_NAME "Action1", length, TRUE);
			}
			set_button(w, LF_UI_MARKET_WINDOW_NAME "Action2", state->bulk ? LF_TR("By the unit") : LF_TR("As one lot"),
			           TRUE);
			break;
		case TAB_MINE:
			set_button(w, LF_UI_MARKET_WINDOW_NAME "Action0",
			           is_order(record) ? LF_TR("Withdraw order") : LF_TR("Withdraw lot"),
			           record != NULL && mine && !has_bid);
			set_button(w, LF_UI_MARKET_WINDOW_NAME "Action1", NULL, FALSE);
			set_button(w, LF_UI_MARKET_WINDOW_NAME "Action2", NULL, FALSE);
			break;
		case TAB_ORDERS: {
			g_autofree gchar *want = NULL;

			set_button(w, LF_UI_MARKET_WINDOW_NAME "Action0", LF_TR("Sell into"), record != NULL && !mine);
			set_button(w, LF_UI_MARKET_WINDOW_NAME "Action1", LF_TR("Withdraw order"), record != NULL && mine);
			want = state->want_name != NULL ? g_strdup_printf(LF_TR("Want %s"), state->want_name) : NULL;
			set_button(w, LF_UI_MARKET_WINDOW_NAME "Action2", want, want != NULL);
			break;
		}
		case TAB_MAILBOX:
		default:
			set_button(w, LF_UI_MARKET_WINDOW_NAME "Action0", LF_TR("Collect"), record != NULL);
			set_button(w, LF_UI_MARKET_WINDOW_NAME "Action1", LF_TR("Collect all"),
			           state->rows != NULL && g_variant_n_children(state->rows) > 0);
			set_button(w, LF_UI_MARKET_WINDOW_NAME "Action2", NULL, FALSE);
			break;
		}
	}
	lf_ui_win_set_text(w, LF_UI_MARKET_WINDOW_NAME "Status", state->status != NULL ? state->status : "");
}

static void
mw_refresh_open(LfUiManager *ui)
{
	LfUiWindows *w;

	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MARKET))
		mw_refresh(w);
}

/* ------------------------------------------------------------------ */
/* Answers                                                            */

static void
on_market_reply(
	LfOnlineMarket *market,
	guint64         request,
	gint            action,
	gint            status,
	GVariant       *body,
	gpointer        user_data
){
	LfUiManager *ui;
	MwState *state;
	const gchar *message;

	(void)market;
	ui = LF_UI_MANAGER(user_data);
	state = mw_state(ui);
	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MARKET))
		return;
	if (!g_variant_lookup(body, "message", "&s", &message))
		message = NULL;

	/* the rows of the shown tab */
	if (request != 0 && request == state->loading) {
		state->loading = 0;
		g_clear_pointer(&state->rows, g_variant_unref);
		if (status == LF_MARKET_STATUS_OK) {
			if (action == LF_MARKET_ACTION_BROWSE) {
				state->rows = g_variant_lookup_value(body, "listings", G_VARIANT_TYPE("aa{sv}"));
				if (!g_variant_lookup(body, "pages", "u", &state->pages))
					state->pages = 1;
			} else if (action == LF_MARKET_ACTION_MINE) {
				g_autoptr(GVariant) selling = NULL;
				g_autoptr(GVariant) bidding = NULL;
				GVariantBuilder both;
				GVariantIter iter;
				GVariant *child;

				/* the player's lots, then the lots they lead on */
				selling = g_variant_lookup_value(body, "selling", G_VARIANT_TYPE("aa{sv}"));
				bidding = g_variant_lookup_value(body, "bidding", G_VARIANT_TYPE("aa{sv}"));
				g_variant_builder_init(&both, G_VARIANT_TYPE("aa{sv}"));
				if (selling != NULL) {
					g_variant_iter_init(&iter, selling);
					while ((child = g_variant_iter_next_value(&iter)) != NULL) {
						g_variant_builder_add_value(&both, child);
						g_variant_unref(child);
					}
				}
				if (bidding != NULL) {
					g_variant_iter_init(&iter, bidding);
					while ((child = g_variant_iter_next_value(&iter)) != NULL) {
						g_variant_builder_add_value(&both, child);
						g_variant_unref(child);
					}
				}
				/* the gaps unit: then the player's buy orders */
				{
					g_autoptr(GVariant) orders = NULL;

					orders = g_variant_lookup_value(body, "orders", G_VARIANT_TYPE("aa{sv}"));
					if (orders != NULL) {
						g_variant_iter_init(&iter, orders);
						while ((child = g_variant_iter_next_value(&iter)) != NULL) {
							g_variant_builder_add_value(&both, child);
							g_variant_unref(child);
						}
					}
				}
				state->rows = g_variant_ref_sink(g_variant_builder_end(&both));
			} else if (action == LF_MARKET_ACTION_ORDERS) {
				state->rows = g_variant_lookup_value(body, "orders", G_VARIANT_TYPE("aa{sv}"));
				if (!g_variant_lookup(body, "pages", "u", &state->pages))
					state->pages = 1;
			} else if (action == LF_MARKET_ACTION_MAILBOX) {
				state->rows = g_variant_lookup_value(body, "entries", G_VARIANT_TYPE("aa{sv}"));
			}
		} else {
			set_status(ui, message);
		}
		mw_refresh_open(ui);
		return;
	}

	switch ((LfMarketAction)action) {
	case LF_MARKET_ACTION_HISTORY:
		if (status == LF_MARKET_STATUS_OK) {
			g_autofree gchar *text = NULL;
			guint32 count;
			gint64 average;
			gint64 low;
			gint64 high;

			if (g_variant_lookup(body, "count", "u", &count) && count > 0 &&
			    g_variant_lookup(body, "average", "x", &average) && g_variant_lookup(body, "low", "x", &low) &&
			    g_variant_lookup(body, "high", "x", &high))
			{
				g_autofree gchar *mean = coins_text(average);
				g_autofree gchar *lowest = coins_text(low);
				g_autofree gchar *highest = coins_text(high);

				g_autoptr(GVariant) buyers = NULL;
				const gchar *last;

				/* the gaps unit: the last buyer, when the house knows it */
				last = "";
				buyers = g_variant_lookup_value(body, "buyers", G_VARIANT_TYPE_STRING_ARRAY);
				if (buyers != NULL && g_variant_n_children(buyers) > 0)
					g_variant_get_child(buyers, g_variant_n_children(buyers) - 1, "&s", &last);
				if (last[0] != '\0')
					text = g_strdup_printf(LF_TR("%u sold here: %s g on average, %s .. %s g; last to %s"), count,
					                       mean, lowest, highest, last);
				else
					text = g_strdup_printf(LF_TR("%u sold here: %s g on average, %s .. %s g"), count, mean,
					                       lowest, highest);
			}
			else
				text = g_strdup(LF_TR("None sold here yet."));
			set_status(ui, text);
		} else {
			set_status(ui, message);
		}
		mw_refresh_open(ui);
		return;
	case LF_MARKET_ACTION_BROWSE:
	case LF_MARKET_ACTION_MINE:
	case LF_MARKET_ACTION_MAILBOX:
	case LF_MARKET_ACTION_PURSE:
	case LF_MARKET_ACTION_RESOLVE:
	case LF_MARKET_ACTION_ORDERS:
		/* someone else's request, or the purse: only the line above */
		mw_refresh_open(ui);
		return;
	case LF_MARKET_ACTION_NOTIFY: {
		const gchar *text;

		if (g_variant_lookup(body, "text", "&s", &text))
			set_status(ui, text);
		break;
	}
	case LF_MARKET_ACTION_ORDER: {
		guint32 bought;
		const gchar *order;

		/* the gaps unit: what the order bought at once, and whether it stands */
		if (status == LF_MARKET_STATUS_OK && g_variant_lookup(body, "bought", "u", &bought) &&
		    g_variant_lookup(body, "order", "&s", &order)) {
			g_autofree gchar *count = g_strdup_printf("%u", bought);
			g_autofree gchar *text = NULL;

			text = order[0] != '\0'
			       ? g_strdup_printf(LF_TR("Bought %s at once; the order stands for the rest."), count)
			       : g_strdup_printf(LF_TR("Bought %s at once; nothing is left to order."), count);
			set_status(ui, text);
		} else {
			set_status(ui, status == LF_MARKET_STATUS_OK ? LF_TR("Done.") : message);
		}
		break;
	}
	case LF_MARKET_ACTION_SELL:
	case LF_MARKET_ACTION_BID:
	case LF_MARKET_ACTION_BUYOUT:
	case LF_MARKET_ACTION_CANCEL:
	case LF_MARKET_ACTION_ORDER_CANCEL:
	case LF_MARKET_ACTION_FILL:
	case LF_MARKET_ACTION_DEPOSIT:
	case LF_MARKET_ACTION_WITHDRAW:
	case LF_MARKET_ACTION_COLLECT:
	default:
		set_status(ui, status == LF_MARKET_STATUS_OK ? LF_TR("Done.") : message);
		break;
	}
	/* something changed: the tab again */
	load_tab(ui);
	mw_refresh_open(ui);
}

/* ------------------------------------------------------------------ */
/* Amounts through the input box                                      */

typedef void (*AmountFunc) (LfUiManager *ui, gint64 amount);

static void
on_amount(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	AmountFunc func;
	gint64 amount;
	gchar *end;

	func = (AmountFunc)user_data;
	if (text == NULL)
		return;
	amount = g_ascii_strtoll(text, &end, 10);
	if (end == text || *end != '\0' || amount < 0) {
		set_status(ui, LF_TR("That is no amount of gold."));
		mw_refresh_open(ui);
		return;
	}
	func(ui, amount);
	mw_refresh_open(ui);
}

static void
ask_amount(
	LfUiManager *ui,
	const gchar *label,
	gint64       suggestion,
	AmountFunc   func
){
	g_autofree gchar *text = NULL;

	text = suggestion > 0 ? g_strdup_printf("%" G_GINT64_FORMAT, suggestion) : NULL;
	lf_ui_input_box_open(ui, label, text, 12, on_amount, (gpointer)func, NULL);
}

static void
do_deposit(
	LfUiManager *ui,
	gint64       amount
){
	g_autoptr(GError) error = NULL;

	if (lf_online_goods_deposit(lf_ui_market_window_get_goods(ui), amount, &error) == 0)
		set_status(ui, error->message);
}

static void
do_withdraw(
	LfUiManager *ui,
	gint64       amount
){
	if (amount <= 0 || lf_online_goods_withdraw(lf_ui_market_window_get_goods(ui), amount) == 0)
		set_status(ui, LF_TR("Nothing was asked."));
}

static void
do_bid(
	LfUiManager *ui,
	gint64       amount
){
	g_autoptr(GVariant) record = NULL;
	MwState *state;
	const gchar *lot;

	state = mw_state(ui);
	record = selected_record(state);
	if (record == NULL || !g_variant_lookup(record, "lot", "&s", &lot))
		return;
	if (lf_online_market_bid(get_market(ui), house_id(state), lot, amount) == 0)
		set_status(ui, LF_TR("You are not online."));
}

static void
do_list_buyout(
	LfUiManager *ui,
	gint64       buyout
){
	g_autoptr(GError) error = NULL;
	MwState *state;
	LfItem *item;

	state = mw_state(ui);
	item = selected_item(state);
	if (item == NULL)
		return;
	if (lf_online_goods_sell(lf_ui_market_window_get_goods(ui), item, house_id(state), state->minimum, buyout,
	                         state->duration, &error) == 0) {
		set_status(ui, error->message);
		return;
	}
	/* the item left the pack: the candidates again */
	set_status(ui, LF_TR("The auctioneer looks it over..."));
	load_tab(ui);
}

/* the gaps unit: a stack listed by the unit */
static void
do_list_bulk(
	LfUiManager *ui,
	gint64       unit_price
){
	g_autoptr(GError) error = NULL;
	MwState *state;
	LfItem *item;

	state = mw_state(ui);
	item = selected_item(state);
	if (item == NULL)
		return;
	if (unit_price <= 0) {
		set_status(ui, LF_TR("A unit must cost at least 1 gold."));
		return;
	}
	if (lf_online_goods_sell_bulk(lf_ui_market_window_get_goods(ui), item, house_id(state), unit_price,
	                              state->duration, &error) == 0) {
		set_status(ui, error->message);
		return;
	}
	set_status(ui, LF_TR("The auctioneer counts the stack..."));
	load_tab(ui);
}

static void
do_buy_units(
	LfUiManager *ui,
	gint64       units
){
	g_autoptr(GVariant) record = NULL;
	MwState *state;
	const gchar *lot;

	state = mw_state(ui);
	record = selected_record(state);
	if (record == NULL || !g_variant_lookup(record, "lot", "&s", &lot))
		return;
	if (units <= 0 || units > LF_MARKET_MAX_ORDER_UNITS * 10) {
		set_status(ui, LF_TR("That is no number of units."));
		return;
	}
	if (lf_online_market_buy_units(get_market(ui), house_id(state), lot, (guint)units) == 0)
		set_status(ui, LF_TR("You are not online."));
}

static void
do_order_price(
	LfUiManager *ui,
	gint64       unit_price
){
	MwState *state;

	state = mw_state(ui);
	if (state->want_kind == NULL)
		return;
	if (unit_price <= 0) {
		set_status(ui, LF_TR("A unit must cost at least 1 gold."));
		return;
	}
	if (lf_online_market_post_order(get_market(ui), house_id(state), state->want_kind, state->want_name,
	                                unit_price, state->want_units, state->duration) == 0)
		set_status(ui, LF_TR("You are not online."));
}

static void
do_order_units(
	LfUiManager *ui,
	gint64       units
){
	MwState *state;

	state = mw_state(ui);
	if (units <= 0 || units > LF_MARKET_MAX_ORDER_UNITS) {
		set_status(ui, LF_TR("That is no number of units."));
		return;
	}
	state->want_units = (guint)units;
	ask_amount(ui, LF_TR("Price of one unit in gold"), 0, do_order_price);
}

/* the first item of the pack an order takes: its kind, no more units */
static LfItem *
item_for_order(
	LfUiManager *ui,
	GVariant    *order
){
	g_autoptr(GPtrArray) items = NULL;
	const gchar *kind;
	guint32 units;
	guint i;

	if (!g_variant_lookup(order, "kind", "&s", &kind) || !g_variant_lookup(order, "units", "u", &units))
		return NULL;
	items = tradable_items(ui);
	for (i = 0; i < items->len; i++) {
		g_autofree gchar *item_kind = NULL;
		LfItem *item;

		item = (LfItem *)g_ptr_array_index(items, i);
		item_kind = g_strdup_printf("%d:%d", lf_item_get_group(item), lf_item_get_group_index(item));
		if (g_strcmp0(item_kind, kind) == 0 && (guint)MAX(lf_item_get_stack_count(item), 1) <= units)
			return (LfItem *)g_object_ref(item);
	}
	return NULL;
}

static void
do_list_minimum(
	LfUiManager *ui,
	gint64       minimum
){
	MwState *state;

	state = mw_state(ui);
	if (minimum <= 0) {
		set_status(ui, LF_TR("The first bid must be at least 1 gold."));
		return;
	}
	state->minimum = minimum;
	ask_amount(ui, LF_TR("Buy-out price (0: none)"), 0, do_list_buyout);
}

/* ------------------------------------------------------------------ */
/* Clicks                                                             */

static void
switch_tab(
	LfUiWindows *w,
	MwTab        tab
){
	MwState *state;

	state = mw_state(w->ui);
	state->tab = tab;
	state->page = 0;
	state->pages = 1;
	g_clear_pointer(&state->rows, g_variant_unref);
	set_status(w->ui, NULL);
	load_tab(w->ui);
	mw_refresh(w);
}

static void
on_search(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	MwState *state;

	(void)user_data;
	if (text == NULL)
		return;
	state = mw_state(ui);
	g_free(state->text);
	state->text = g_strdup(text);
	state->page = 0;
	load_tab(ui);
	mw_refresh_open(ui);
}

static void
mw_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	LfOnlineMarket *market;
	MwState *state;
	g_autoptr(GVariant) record = NULL;
	const gchar *lot;

	(void)args;
	state = mw_state(w->ui);
	market = get_market(w->ui);
	if (id >= MW_ROW0 && id < MW_ROW0 + LF_UI_MARKET_WINDOW_ROWS) {
		state->selected = id - MW_ROW0;
		/* the gaps unit: what a buy order would want, from Browse */
		if (state->tab == TAB_BROWSE) {
			g_autoptr(GVariant) chosen = selected_record(state);
			g_autoptr(GVariant) item = NULL;
			const gchar *kind;
			const gchar *name;

			item = chosen != NULL ? g_variant_lookup_value(chosen, "item", G_VARIANT_TYPE_VARDICT) : NULL;
			if (item != NULL && g_variant_lookup(item, "kind", "&s", &kind) &&
			    g_variant_lookup(item, "name", "&s", &name)) {
				g_free(state->want_kind);
				g_free(state->want_name);
				state->want_kind = g_strdup(kind);
				state->want_name = g_strdup(name);
			}
		}
		mw_refresh(w);
		return;
	}
	switch (id) {
	case MW_TAB_BROWSE:
		switch_tab(w, TAB_BROWSE);
		return;
	case MW_TAB_SELL:
		switch_tab(w, TAB_SELL);
		return;
	case MW_TAB_MINE:
		switch_tab(w, TAB_MINE);
		return;
	case MW_TAB_MAILBOX:
		switch_tab(w, TAB_MAILBOX);
		return;
	case MW_TAB_ORDERS:
		switch_tab(w, TAB_ORDERS);
		return;
	case MW_HOUSE:
		state->realm = !state->realm;
		state->page = 0;
		load_tab(w->ui);
		break;
	case MW_SEARCH:
		lf_ui_input_box_open(w->ui, LF_TR("Words in the name (empty: all)"), state->text, 32, on_search,
		                     NULL, NULL);
		return;
	case MW_TIER:
		/* any -> poor .. artifact -> any */
		state->tier = state->tier < 0 ? (gint)LF_ITEM_TIER_POOR
		              : state->tier >= (gint)LF_ITEM_TIER_ARTIFACT ? -1 : state->tier + 1;
		state->page = 0;
		load_tab(w->ui);
		break;
	case MW_SLOT:
		state->slot = state->slot + 1 >= (gint)slot_classes()->len ? -1 : state->slot + 1;
		state->page = 0;
		load_tab(w->ui);
		break;
	case MW_SORT:
		state->sort = state->sort >= LF_MARKET_SORT_TIER ? LF_MARKET_SORT_PRICE
		              : (LfMarketSort)(state->sort + 1);
		state->page = 0;
		load_tab(w->ui);
		break;
	case MW_PREV:
		if (state->page > 0)
			state->page--;
		load_tab(w->ui);
		break;
	case MW_NEXT:
		if (state->page + 1 < state->pages)
			state->page++;
		load_tab(w->ui);
		break;
	case MW_ACTION0:
		record = selected_record(state);
		switch (state->tab) {
		case TAB_BROWSE: {
			gint64 price;
			gboolean has_bid;

			if (record == NULL)
				break;
			if (!g_variant_lookup(record, "price", "x", &price))
				price = 1;
			if (!g_variant_lookup(record, "has-bid", "b", &has_bid))
				has_bid = FALSE;
			ask_amount(w->ui, LF_TR("Your bid in gold"), has_bid ? price + 1 : price, do_bid);
			return;
		}
		case TAB_SELL: {
			LfItem *item;

			item = selected_item(state);
			if (item != NULL && state->bulk)
				ask_amount(w->ui, LF_TR("Price of one unit in gold"), MAX(lf_item_get_value(item), 1),
				           do_list_bulk);
			else if (item != NULL)
				ask_amount(w->ui, LF_TR("Lowest first bid in gold"), MAX(lf_item_get_value(item), 1),
				           do_list_minimum);
			return;
		}
		case TAB_ORDERS: {
			g_autoptr(LfItem) item = NULL;
			g_autoptr(GError) error = NULL;
			const gchar *order;

			if (record == NULL || !g_variant_lookup(record, "order", "&s", &order))
				break;
			item = item_for_order(w->ui, record);
			if (item == NULL)
				set_status(w->ui, LF_TR("You carry nothing this order takes."));
			else if (lf_online_goods_fill(lf_ui_market_window_get_goods(w->ui), item, house_id(state), order,
			                              &error) == 0)
				set_status(w->ui, error->message);
			else
				load_tab(w->ui);
			break;
		}
		case TAB_MINE:
			if (record != NULL && is_order(record)) {
				const gchar *order;
				const gchar *house;

				(void)g_variant_lookup(record, "order", "&s", &order);
				if (!g_variant_lookup(record, "house", "&s", &house))
					house = house_id(state);
				lf_online_market_cancel_order(market, house, order);
			} else if (record != NULL && g_variant_lookup(record, "lot", "&s", &lot)) {
				const gchar *house;

				if (!g_variant_lookup(record, "house", "&s", &house))
					house = house_id(state);
				lf_online_market_lot_request(market, LF_MARKET_ACTION_CANCEL, house, lot);
			}
			break;
		case TAB_MAILBOX:
		default: {
			guint64 entry;

			if (record != NULL && g_variant_lookup(record, "id", "t", &entry))
				lf_online_goods_collect(lf_ui_market_window_get_goods(w->ui), entry);
			break;
		}
		}
		break;
	case MW_ACTION1:
		g_clear_pointer(&record, g_variant_unref);
		record = selected_record(state);
		if (state->tab == TAB_BROWSE && record != NULL && g_variant_lookup(record, "lot", "&s", &lot)) {
			guint32 units;

			/* the gaps unit: a bulk listing asks how many */
			if (g_variant_lookup(record, "units", "u", &units) && units > 0) {
				ask_amount(w->ui, LF_TR("Units to buy"), units, do_buy_units);
				return;
			}
			lf_online_market_lot_request(market, LF_MARKET_ACTION_BUYOUT, house_id(state), lot);
		} else if (state->tab == TAB_ORDERS && record != NULL) {
			const gchar *order;

			if (g_variant_lookup(record, "order", "&s", &order))
				lf_online_market_cancel_order(market, house_id(state), order);
		}
		else if (state->tab == TAB_SELL)
			state->duration = state->duration >= LF_MARKET_DURATION_LONG ? LF_MARKET_DURATION_SHORT
			                  : (LfMarketDuration)(state->duration + 1);
		else if (state->tab == TAB_MAILBOX)
			lf_online_goods_collect_all(lf_ui_market_window_get_goods(w->ui));
		break;
	case MW_ACTION2:
		g_clear_pointer(&record, g_variant_unref);
		record = selected_record(state);
		/* the gaps unit: the Sell tab's bulk switch, the Orders tab's "Want" */
		if (state->tab == TAB_SELL) {
			state->bulk = !state->bulk;
			break;
		}
		if (state->tab == TAB_ORDERS && state->want_kind != NULL) {
			ask_amount(w->ui, LF_TR("Units wanted"), 1, do_order_units);
			return;
		}
		if (state->tab == TAB_BROWSE && record != NULL) {
			g_autoptr(GVariant) item = NULL;
			const gchar *kind;
			GVariantDict history;

			item = g_variant_lookup_value(record, "item", G_VARIANT_TYPE_VARDICT);
			if (item != NULL && g_variant_lookup(item, "kind", "&s", &kind)) {
				g_variant_dict_init(&history, NULL);
				g_variant_dict_insert(&history, "house", "s", house_id(state));
				g_variant_dict_insert(&history, "kind", "s", kind);
				lf_online_market_request(market, LF_MARKET_ACTION_HISTORY, g_variant_dict_end(&history));
			}
		}
		break;
	case MW_DEPOSIT:
		ask_amount(w->ui, LF_TR("Gold to put into the purse"), 0, do_deposit);
		return;
	case MW_WITHDRAW:
		ask_amount(w->ui, LF_TR("Gold to take from the purse"), 0, do_withdraw);
		return;
	case MW_BANK: {
		g_autoptr(GError) error = NULL;

		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_MARKET);
		if (!lf_ui_bank_window_open(w->ui, state->region, &error))
			g_debug("market window: bank: %s", error->message);
		return;
	}
	case MW_CLOSE:
	default:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_MARKET);
		return;
	}
	mw_refresh(w);
}

/* ------------------------------------------------------------------ */
/* Building                                                           */

static LfUiFrame *
make_button(
	LfUiWindows    *w,
	LfUiFrame      *parent,
	const gchar    *name,
	const gchar    *text,
	gfloat          x,
	gfloat          y,
	gfloat          width,
	LfUiWinAction   action,
	gint            id,
	GError        **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, BUTTON_H);
	lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	lf_ui_win_on_click(frame, w, action, id);
	return frame;
}

static LfUiFrame *
make_label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *text,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, 9.0f);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), LF_UI_JUSTIFY_LEFT);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 4);
	if (text != NULL)
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), text);
	return frame;
}

static void
make_back(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	const gchar  *name,
	GError      **error
){
	LfUiFrame *back;

	back = lf_ui_win_make(w, "Texture", name, panel, error);
	if (back == NULL)
		return;
	lf_ui_frame_set_all_points(back, NULL);
	lf_ui_texture_set_color(LF_UI_TEXTURE(back), 0.07f, 0.06f, 0.05f, 0.95f);
	lf_ui_frame_set_mouse_enabled(back, FALSE);
}

static void
on_market_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	mw_refresh(w);
	lf_ui_windows_state_unref(w);
}

/* drops a half-built root and says why */
static gboolean
build_failed(
	LfUiWindows  *w,
	const gchar  *root_name,
	GError       *local,
	GError      **error
){
	LfUiFrame *root;

	root = lf_ui_manager_get_frame(w->ui, root_name);
	if (root != NULL)
		lf_ui_manager_destroy_frame(w->ui, root);
	if (local != NULL)
		g_propagate_error(error, local);
	else
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s was not built", root_name);
	return FALSE;
}

static gboolean
build_market(
	LfUiWindows  *w,
	GError      **error
){
	static const gchar *const tabs[] = { LF_N("Browse"), LF_N("Sell"), LF_N("Mine"), LF_N("Mailbox"),
	                                     LF_N("Orders") };
	static const gchar *const tab_parts[] = { "Browse", "Sell", "Mine", "Mailbox", "Orders" };
	GError *local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint i;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_MARKET_WINDOW_NAME, 0.5f, &panel, &local);
	if (root == NULL || panel == NULL)
		return build_failed(w, LF_UI_MARKET_WINDOW_NAME, local, error);
	make_back(w, panel, LF_UI_MARKET_WINDOW_NAME "Back", &local);
	child = make_label(w, panel, LF_UI_MARKET_WINDOW_NAME "Title", "", 8.0f, 5.0f, 200.0f, &local);
	if (child != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
	make_label(w, panel, LF_UI_MARKET_WINDOW_NAME "Purse", "", 200.0f, 5.0f, 116.0f, &local);
	for (i = 0; i < G_N_ELEMENTS(tabs); i++) {
		g_autofree gchar *name = g_strconcat(LF_UI_MARKET_WINDOW_NAME, tab_parts[i], NULL);

		make_button(w, panel, name, lf_tr(tabs[i]), 8.0f + 50.0f * (gfloat)i, 16.0f, 47.0f, mw_action,
		            MW_TAB_BROWSE + (gint)i, &local);
	}
	make_button(w, panel, LF_UI_MARKET_WINDOW_NAME "House", "", 262.0f, 16.0f, 50.0f, mw_action, MW_HOUSE,
	            &local);
	make_button(w, panel, LF_UI_MARKET_WINDOW_NAME "Search", "", 8.0f, 26.0f + 1.0f, 86.0f, mw_action,
	            MW_SEARCH, &local);
	make_button(w, panel, LF_UI_MARKET_WINDOW_NAME "Tier", "", 96.0f, 27.0f, 66.0f, mw_action, MW_TIER,
	            &local);
	make_button(w, panel, LF_UI_MARKET_WINDOW_NAME "Slot", "", 164.0f, 27.0f, 66.0f, mw_action, MW_SLOT,
	            &local);
	make_button(w, panel, LF_UI_MARKET_WINDOW_NAME "Sort", "", 232.0f, 27.0f, 80.0f, mw_action, MW_SORT,
	            &local);
	for (i = 0; i < LF_UI_MARKET_WINDOW_ROWS; i++) {
		g_autofree gchar *name = g_strdup_printf(LF_UI_MARKET_WINDOW_NAME "Row%u", i);

		make_button(w, panel, name, "", 8.0f, ROW_TOP + 3.0f + ROW_H * (gfloat)i, 304.0f, mw_action,
		            MW_ROW0 + (gint)i, &local);
	}
	make_button(w, panel, LF_UI_MARKET_WINDOW_NAME "Prev", "<", 8.0f, 137.0f, 20.0f, mw_action, MW_PREV,
	            &local);
	make_button(w, panel, LF_UI_MARKET_WINDOW_NAME "Next", ">", 292.0f, 137.0f, 20.0f, mw_action, MW_NEXT,
	            &local);
	child = make_label(w, panel, LF_UI_MARKET_WINDOW_NAME "Status", "", 32.0f, 138.0f, 256.0f, &local);
	if (child != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.80f, 0.78f, 0.70f, 1.0f);
	make_button(w, panel, LF_UI_MARKET_WINDOW_NAME "Action0", "", 8.0f, 152.0f, 96.0f, mw_action, MW_ACTION0,
	            &local);
	make_button(w, panel, LF_UI_MARKET_WINDOW_NAME "Action1", "", 112.0f, 152.0f, 96.0f, mw_action,
	            MW_ACTION1, &local);
	make_button(w, panel, LF_UI_MARKET_WINDOW_NAME "Action2", "", 216.0f, 152.0f, 96.0f, mw_action,
	            MW_ACTION2, &local);
	make_button(w, panel, LF_UI_MARKET_WINDOW_NAME "Deposit", LF_TR("Deposit"), 8.0f, 180.0f, 70.0f, mw_action,
	            MW_DEPOSIT, &local);
	make_button(w, panel, LF_UI_MARKET_WINDOW_NAME "Withdraw", LF_TR("Withdraw"), 84.0f, 180.0f, 70.0f,
	            mw_action, MW_WITHDRAW, &local);
	make_button(w, panel, LF_UI_MARKET_WINDOW_NAME "Bank", LF_TR("Bank"), 160.0f, 180.0f, 70.0f, mw_action,
	            MW_BANK, &local);
	make_button(w, panel, LF_UI_MARKET_WINDOW_NAME "Close", LF_TR("Close"), 242.0f, 180.0f, 70.0f, mw_action,
	            MW_CLOSE, &local);
	if (local != NULL)
		return build_failed(w, LF_UI_MARKET_WINDOW_NAME, local, error);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_market_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* The trade window                                                   */

static void
tw_refresh(LfUiWindows *w);

static void
tw_refresh_open(LfUiManager *ui)
{
	LfUiWindows *w;

	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PLAYER_TRADE))
		tw_refresh(w);
}

/* fills the rows of one side from a trade state's offered items */
static void
show_offer(
	LfUiWindows *w,
	const gchar *prefix,
	GVariant    *items
){
	guint i;

	for (i = 0; i < TRADE_ROWS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *text = NULL;

		name = g_strdup_printf("%s%u", prefix, i);
		if (items != NULL && i < g_variant_n_children(items)) {
			g_autoptr(GVariant) record = NULL;
			g_autoptr(LfItem) item = NULL;
			const gchar *item_name;

			g_variant_get_child(items, i, "(&s@a{sv})", NULL, &record);
			if (!g_variant_lookup(record, "name", "&s", &item_name))
				item_name = "?";
			/* M21 integration: the offered item's tooltip */
			item = record_item(w->ui, record);
			/*
			 * the gaps unit: a realm without item templates names an offer
			 * "item" (the trade sends the state, not a name); the game's own
			 * templates name it as the inventory does
			 */
			text = item != NULL ? lf_item_get_name(item) : g_strdup(item_name);
			bind_row(w, name, item, LF_TOOLTIP_SOURCE_TRADE, NULL, -1);
		} else {
			bind_row(w, name, NULL, LF_TOOLTIP_SOURCE_TRADE, NULL, -1);
		}
		set_button(w, name, text, text != NULL);
	}
}

static void
tw_refresh(LfUiWindows *w)
{
	g_autoptr(GVariant) mine = NULL;
	g_autoptr(GVariant) theirs = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *mine_line = NULL;
	g_autofree gchar *theirs_line = NULL;
	LfOnlineMarket *market;
	TwState *tw;
	GVariant *trade;
	LfTradeState state;
	const gchar *partner;
	const gchar *message;
	gint64 my_gold;
	gint64 their_gold;
	gboolean my_ok;
	gboolean their_ok;
	gboolean open;

	tw = tw_state(w->ui);
	market = get_market(w->ui);
	trade = market != NULL ? lf_online_market_get_trade(market) : NULL;
	state = market != NULL ? lf_online_market_get_trade_state(market) : LF_TRADE_STATE_NONE;
	partner = "";
	message = "";
	my_gold = 0;
	their_gold = 0;
	my_ok = FALSE;
	their_ok = FALSE;
	if (trade != NULL)
		g_variant_get(trade, "(tu&s&sx@a(sa{sv})x@a(sa{sv})bb&s)", NULL, NULL, NULL, &partner, &my_gold, &mine,
		              &their_gold, &theirs, &my_ok, &their_ok, &message);
	open = state == LF_TRADE_STATE_OPEN;
	if (!open)
		tw->picking = FALSE;

	title = partner[0] != '\0' ? g_strdup_printf(LF_TR("Trade with %s"), partner)
	                           : g_strdup(LF_TR("Trade"));
	lf_ui_win_set_text(w, LF_UI_PLAYER_TRADE_WINDOW_NAME "Title", title);
	{
		g_autofree gchar *mine_gold = coins_text(my_gold);
		g_autofree gchar *their_amount = coins_text(their_gold);

		mine_line = g_strdup_printf(LF_TR("You give %s g%s"), mine_gold, my_ok ? LF_TR(" - agreed") : "");
		theirs_line = g_strdup_printf(LF_TR("They give %s g%s"), their_amount,
		                              their_ok ? LF_TR(" - agreed") : "");
	}
	lf_ui_win_set_text(w, LF_UI_PLAYER_TRADE_WINDOW_NAME "Mine", tw->picking ? LF_TR("Pick an item to offer")
	                                                                  : mine_line);
	lf_ui_win_set_text(w, LF_UI_PLAYER_TRADE_WINDOW_NAME "Theirs", theirs_line);

	if (tw->picking) {
		g_autoptr(GPtrArray) items = NULL;
		guint i;

		items = tradable_items(w->ui);
		if (tw->pick_page * TRADE_ROWS >= items->len)
			tw->pick_page = 0;
		for (i = 0; i < TRADE_ROWS; i++) {
			g_autofree gchar *name = g_strdup_printf(LF_UI_PLAYER_TRADE_WINDOW_NAME "Mine%u", i);
			g_autofree gchar *text = NULL;
			guint index;

			index = tw->pick_page * TRADE_ROWS + i;
			if (index < items->len)
				text = item_text((LfItem *)g_ptr_array_index(items, index));
			bind_row(w, name, index < items->len ? (LfItem *)g_ptr_array_index(items, index) : NULL,
			         LF_TOOLTIP_SOURCE_TRADE, NULL, -1);
			set_button(w, name, text, text != NULL);
		}
	} else {
		show_offer(w, LF_UI_PLAYER_TRADE_WINDOW_NAME "Mine", mine);
	}
	show_offer(w, LF_UI_PLAYER_TRADE_WINDOW_NAME "Theirs", theirs);

	{
		const gchar *line;

		switch (state) {
		case LF_TRADE_STATE_INVITING:
			line = LF_TR("Waiting for an answer...");
			break;
		case LF_TRADE_STATE_INVITED:
			line = LF_TR("wants to trade with you.");
			break;
		case LF_TRADE_STATE_DONE:
			line = LF_TR("The trade is done.");
			break;
		case LF_TRADE_STATE_CANCELLED:
			line = LF_TR("The trade is off.");
			break;
		case LF_TRADE_STATE_OPEN:
		case LF_TRADE_STATE_NONE:
		default:
			line = "";
			break;
		}
		lf_ui_win_set_text(w, LF_UI_PLAYER_TRADE_WINDOW_NAME "Status",
		                   tw->note != NULL ? tw->note : message[0] != '\0' ? message : line);
	}
	set_button(w, LF_UI_PLAYER_TRADE_WINDOW_NAME "Offer", tw->picking ? LF_TR("More") : LF_TR("Offer item"), open);
	set_button(w, LF_UI_PLAYER_TRADE_WINDOW_NAME "Gold", LF_TR("Gold"), open);
	set_button(w, LF_UI_PLAYER_TRADE_WINDOW_NAME "Confirm", LF_TR("Agree"), open && !my_ok);
	set_button(w, LF_UI_PLAYER_TRADE_WINDOW_NAME "Cancel", LF_TR("Cancel"),
	           open || state == LF_TRADE_STATE_INVITING);
	set_button(w, LF_UI_PLAYER_TRADE_WINDOW_NAME "Accept", LF_TR("Accept"), state == LF_TRADE_STATE_INVITED);
	set_button(w, LF_UI_PLAYER_TRADE_WINDOW_NAME "Decline", LF_TR("Decline"), state == LF_TRADE_STATE_INVITED);
}

static void
on_trade_gold(
	LfUiManager *ui,
	gint64       amount
){
	LfOnlineMarket *market;

	market = get_market(ui);
	if (market != NULL)
		lf_online_market_trade(market, LF_TRADE_ACTION_SET_GOLD, NULL, amount, NULL);
}

static void
on_trade_amount(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	gint64 amount;
	gchar *end;

	(void)user_data;
	if (text == NULL)
		return;
	amount = g_ascii_strtoll(text, &end, 10);
	if (end != text && *end == '\0' && amount >= 0)
		on_trade_gold(ui, amount);
}

static const gchar *
trade_partner(LfOnlineMarket *market)
{
	GVariant *trade;
	const gchar *partner;

	trade = market != NULL ? lf_online_market_get_trade(market) : NULL;
	if (trade == NULL)
		return "";
	g_variant_get_child(trade, 2, "&s", &partner);
	return partner;
}

static void
tw_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	LfOnlineMarket *market;
	TwState *tw;

	(void)args;
	tw = tw_state(w->ui);
	market = get_market(w->ui);
	g_clear_pointer(&tw->note, g_free);
	if (market == NULL) {
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PLAYER_TRADE);
		return;
	}
	if (id >= TW_MINE0 && id < TW_MINE0 + TRADE_ROWS) {
		guint row;

		row = (guint)(id - TW_MINE0);
		if (tw->picking) {
			g_autoptr(GPtrArray) items = NULL;
			g_autoptr(GError) error = NULL;
			guint index;

			items = tradable_items(w->ui);
			index = tw->pick_page * TRADE_ROWS + row;
			if (index < items->len &&
			    !lf_online_goods_offer(lf_ui_market_window_get_goods(w->ui),
			                           (LfItem *)g_ptr_array_index(items, index), &error))
				tw->note = g_strdup(error->message);
			tw->picking = FALSE;
		} else {
			/* an offered item comes back out */
			lf_online_market_trade(market, LF_TRADE_ACTION_REMOVE_ITEM, NULL, (gint64)row, NULL);
		}
		tw_refresh(w);
		return;
	}
	if (id >= TW_THEIRS0)
		return;
	switch (id) {
	case TW_OFFER:
		if (tw->picking)
			tw->pick_page++;
		tw->picking = TRUE;
		break;
	case TW_GOLD:
		lf_ui_input_box_open(w->ui, LF_TR("Gold from your purse to give"), NULL, 12, on_trade_amount, NULL,
		                     NULL);
		return;
	case TW_CONFIRM:
		lf_online_market_trade(market, LF_TRADE_ACTION_CONFIRM, NULL, 0, NULL);
		break;
	case TW_ACCEPT:
		lf_online_market_trade(market, LF_TRADE_ACTION_ACCEPT, trade_partner(market), 0, NULL);
		break;
	case TW_DECLINE:
		lf_online_market_trade(market, LF_TRADE_ACTION_DECLINE, trade_partner(market), 0, NULL);
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PLAYER_TRADE);
		return;
	case TW_CANCEL:
		lf_online_market_trade(market, LF_TRADE_ACTION_CANCEL, NULL, 0, NULL);
		break;
	case TW_CLOSE:
	default: {
		LfTradeState state;

		/* closing walks away from a trade in progress */
		state = lf_online_market_get_trade_state(market);
		if (state == LF_TRADE_STATE_OPEN || state == LF_TRADE_STATE_INVITING)
			lf_online_market_trade(market, LF_TRADE_ACTION_CANCEL, NULL, 0, NULL);
		else if (state == LF_TRADE_STATE_INVITED)
			lf_online_market_trade(market, LF_TRADE_ACTION_DECLINE, trade_partner(market), 0, NULL);
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PLAYER_TRADE);
		return;
	}
	}
	tw_refresh(w);
}

static void
on_trade_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	tw_refresh(w);
	lf_ui_windows_state_unref(w);
}

static gboolean
build_trade(
	LfUiWindows  *w,
	GError      **error
){
	GError *local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint i;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_PLAYER_TRADE_WINDOW_NAME, 0.4f, &panel, &local);
	if (root == NULL || panel == NULL)
		return build_failed(w, LF_UI_PLAYER_TRADE_WINDOW_NAME, local, error);
	make_back(w, panel, LF_UI_PLAYER_TRADE_WINDOW_NAME "Back", &local);
	child = make_label(w, panel, LF_UI_PLAYER_TRADE_WINDOW_NAME "Title", "", 8.0f, 5.0f, 304.0f, &local);
	if (child != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
	make_label(w, panel, LF_UI_PLAYER_TRADE_WINDOW_NAME "Mine", "", 8.0f, 20.0f, 148.0f, &local);
	make_label(w, panel, LF_UI_PLAYER_TRADE_WINDOW_NAME "Theirs", "", 164.0f, 20.0f, 148.0f, &local);
	for (i = 0; i < TRADE_ROWS; i++) {
		g_autofree gchar *mine = g_strdup_printf(LF_UI_PLAYER_TRADE_WINDOW_NAME "Mine%u", i);
		g_autofree gchar *theirs = g_strdup_printf(LF_UI_PLAYER_TRADE_WINDOW_NAME "Theirs%u", i);

		make_button(w, panel, mine, "", 8.0f, 32.0f + ROW_H * (gfloat)i, 148.0f, tw_action,
		            TW_MINE0 + (gint)i, &local);
		make_button(w, panel, theirs, "", 164.0f, 32.0f + ROW_H * (gfloat)i, 148.0f, tw_action,
		            TW_THEIRS0 + (gint)i, &local);
	}
	child = make_label(w, panel, LF_UI_PLAYER_TRADE_WINDOW_NAME "Status", "", 8.0f, 112.0f, 304.0f, &local);
	if (child != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.80f, 0.78f, 0.70f, 1.0f);
	make_button(w, panel, LF_UI_PLAYER_TRADE_WINDOW_NAME "Offer", "", 8.0f, 140.0f, 70.0f, tw_action, TW_OFFER,
	            &local);
	make_button(w, panel, LF_UI_PLAYER_TRADE_WINDOW_NAME "Gold", "", 84.0f, 140.0f, 70.0f, tw_action, TW_GOLD,
	            &local);
	make_button(w, panel, LF_UI_PLAYER_TRADE_WINDOW_NAME "Confirm", "", 160.0f, 140.0f, 70.0f, tw_action, TW_CONFIRM,
	            &local);
	make_button(w, panel, LF_UI_PLAYER_TRADE_WINDOW_NAME "Cancel", "", 236.0f, 140.0f, 76.0f, tw_action, TW_CANCEL,
	            &local);
	make_button(w, panel, LF_UI_PLAYER_TRADE_WINDOW_NAME "Accept", "", 8.0f, 160.0f, 70.0f, tw_action, TW_ACCEPT,
	            &local);
	make_button(w, panel, LF_UI_PLAYER_TRADE_WINDOW_NAME "Decline", "", 84.0f, 160.0f, 70.0f, tw_action, TW_DECLINE,
	            &local);
	make_button(w, panel, LF_UI_PLAYER_TRADE_WINDOW_NAME "Close", LF_TR("Close"), 242.0f, 180.0f, 70.0f, tw_action,
	            TW_CLOSE, &local);
	if (local != NULL)
		return build_failed(w, LF_UI_PLAYER_TRADE_WINDOW_NAME, local, error);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_trade_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

static void
on_trade_changed(
	LfOnlineMarket *market,
	gpointer        user_data
){
	LfUiManager *ui;
	LfTradeState state;

	ui = LF_UI_MANAGER(user_data);
	state = lf_online_market_get_trade_state(market);
	/* an invitation or a new trade brings the window up */
	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PLAYER_TRADE) &&
	    (state == LF_TRADE_STATE_INVITED || state == LF_TRADE_STATE_INVITING || state == LF_TRADE_STATE_OPEN))
		lf_ui_player_trade_window_open(ui);
	tw_refresh_open(ui);
	/* a finished trade changed the pack: the Sell tab again */
	if ((state == LF_TRADE_STATE_DONE || state == LF_TRADE_STATE_CANCELLED) &&
	    lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MARKET) && mw_state(ui)->tab == TAB_SELL) {
		load_tab(ui);
		mw_refresh_open(ui);
	}
}

/* ------------------------------------------------------------------ */
/* Entry points                                                       */

void
lf_ui_market_window_set_goods(
	LfUiManager   *ui,
	LfOnlineGoods *goods
){
	LfOnlineGoods *old;
	MwState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(goods == NULL || LF_IS_ONLINE_GOODS(goods));

	old = lf_ui_market_window_get_goods(ui);
	if (old == goods)
		return;
	state = mw_state(ui);
	if (old != NULL) {
		LfOnlineMarket *market;

		market = lf_online_goods_get_market(old);
		if (market != NULL && state->reply_id != 0)
			g_signal_handler_disconnect(market, state->reply_id);
		if (market != NULL && state->trade_id != 0)
			g_signal_handler_disconnect(market, state->trade_id);
	}
	state->reply_id = 0;
	state->trade_id = 0;
	if (goods == NULL) {
		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MARKET))
			lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_MARKET);
		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PLAYER_TRADE))
			lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_PLAYER_TRADE);
	}
	g_object_set_data_full(G_OBJECT(ui), MW_GOODS_KEY, goods != NULL ? g_object_ref(goods) : NULL,
	                       g_object_unref);
	if (goods != NULL) {
		LfOnlineMarket *market;

		market = lf_online_goods_get_market(goods);
		state->reply_id = g_signal_connect_object(market, "reply", G_CALLBACK(on_market_reply), ui,
		                                          (GConnectFlags)0);
		state->trade_id = g_signal_connect_object(market, "trade-changed", G_CALLBACK(on_trade_changed), ui,
		                                          (GConnectFlags)0);
	}
}

static gboolean
online_now(LfUiManager *ui)
{
	LfOnlineMarket *market;

	market = get_market(ui);
	return market != NULL &&
	       lf_online_client_get_state(lf_online_market_get_client(market)) == LF_ONLINE_STATE_ONLINE;
}

gboolean
lf_ui_market_window_open(
	LfUiManager *ui,
	gint         region,
	const gchar *region_name
){
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;
	MwState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || !online_now(ui))
		return FALSE;
	if (lf_ui_manager_get_frame(ui, LF_UI_MARKET_WINDOW_NAME) == NULL && !build_market(w, &error)) {
		g_warning("market window: %s", error->message);
		return FALSE;
	}
	state = mw_state(ui);
	state->region = region >= 0 && region < LF_MARKET_MAX_REGIONS ? region : -1;
	g_free(state->region_name);
	state->region_name = g_strdup(region_name);
	state->realm = state->region < 0;
	state->tab = TAB_BROWSE;
	state->page = 0;
	state->pages = 1;
	g_clear_pointer(&state->rows, g_variant_unref);
	set_status(ui, NULL);
	load_tab(ui);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MARKET)) {
		mw_refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_MARKET);
}

gboolean
lf_ui_market_window_open_auctioneer(
	LfUiManager *ui,
	LfSession   *session
){
	const gchar *name;
	gint region;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if (!online_now(ui))
		return FALSE;
	name = NULL;
	region = capital_region(session, &name);
	if (region < 0)
		return FALSE;
	return lf_ui_market_window_open(ui, region, name);
}

const gchar *
lf_ui_market_window_get_house(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MARKET))
		return NULL;
	return house_id(mw_state(ui));
}

const gchar *
lf_ui_market_window_get_row(
	LfUiManager *ui,
	guint        row
){
	g_autofree gchar *name = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	if (row >= LF_UI_MARKET_WINDOW_ROWS || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MARKET))
		return NULL;
	name = g_strdup_printf(LF_UI_MARKET_WINDOW_NAME "Row%u", row);
	frame = lf_ui_manager_get_frame(ui, name);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return NULL;
	return lf_ui_button_get_text(LF_UI_BUTTON(frame));
}

const gchar *
lf_ui_market_window_get_status(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MARKET))
		return NULL;
	return mw_state(ui)->status != NULL ? mw_state(ui)->status : "";
}

static gboolean
click_part(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	const gchar    *root,
	const gchar    *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	if (!lf_ui_windows_is_open(ui, kind))
		return FALSE;
	full = g_strconcat(root, part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}

gboolean
lf_ui_market_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);
	return click_part(ui, LF_UI_WINDOW_KIND_MARKET, LF_UI_MARKET_WINDOW_NAME, part);
}

gboolean
lf_ui_player_trade_window_open(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || get_market(ui) == NULL)
		return FALSE;
	if (lf_ui_manager_get_frame(ui, LF_UI_PLAYER_TRADE_WINDOW_NAME) == NULL && !build_trade(w, &error)) {
		g_warning("trade window: %s", error->message);
		return FALSE;
	}
	tw_state(ui)->picking = FALSE;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PLAYER_TRADE)) {
		tw_refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_PLAYER_TRADE);
}

gboolean
lf_ui_player_trade_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);
	return click_part(ui, LF_UI_WINDOW_KIND_PLAYER_TRADE, LF_UI_PLAYER_TRADE_WINDOW_NAME, part);
}

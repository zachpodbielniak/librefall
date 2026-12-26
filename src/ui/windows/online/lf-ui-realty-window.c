/*
 * lf-ui-realty-window.c - the realty window: the realm's houses,
 *   businesses, shares and the wagon warden
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.3.  The window keeps the realm's last summary and market
 * answers and the appraisals of the current town's buildings, and turns
 * them into rows for the current tab: a label, up to two buttons, and
 * what the buttons act on.  A click re-reads the rows from the same data
 * and sends one request; an answer refreshes the data (a change asks for
 * a new summary and market) and the status line says what the realm
 * answered.  Nothing here moves a coin: the realm does.  The layout is
 * the estate windows' (docs/economy/windows.org).  See
 * docs/manual/online.org and docs/online/estate.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>
#include <stdlib.h>

#define REALTY_UI_KEY "lf-ui-realty"

#define ROW_CHARS  (50)
#define LINE_CHARS (63)
#define ROW_TOP    (28.0f)
#define ROW_H      (13.0f)
#define BUTTON_H   (10.0f)
#define N_TABS     (6)

/* click ids */
enum {
	CODE_ROW_A = 0,
	CODE_ROW_B = 100,
	CODE_TOOL = 200,
	CODE_PREVIOUS = 300,
	CODE_NEXT,
	CODE_CLOSE,
	CODE_REFRESH
};

G_DEFINE_ENUM_TYPE(LfUiRealtyTab, lf_ui_realty_tab,
	G_DEFINE_ENUM_VALUE(LF_UI_REALTY_TAB_HOLDINGS, "holdings"),
	G_DEFINE_ENUM_VALUE(LF_UI_REALTY_TAB_MARKET, "market"),
	G_DEFINE_ENUM_VALUE(LF_UI_REALTY_TAB_CLAIM, "claim"),
	G_DEFINE_ENUM_VALUE(LF_UI_REALTY_TAB_BUSINESS, "business"),
	G_DEFINE_ENUM_VALUE(LF_UI_REALTY_TAB_SHARES, "shares"),
	G_DEFINE_ENUM_VALUE(LF_UI_REALTY_TAB_WARDEN, "warden"))

static const gchar * const tab_names[N_TABS] = {
	"Holdings", "Market", "Claim", "Business", "Shares", "Warden"
};

/* what a row's buttons do */
typedef enum {
	DO_NONE,
	DO_SELL,          /* deed: ask a price */
	DO_UNSELL,        /* deed */
	DO_LET,           /* deed: ask a weekly rent */
	DO_UNLET,         /* deed: withdraw the offer or evict */
	DO_LEAVE,         /* deed: the player's tenancy */
	DO_BUY,           /* deed, amount: the asking price */
	DO_RENT,          /* deed, amount: the rent */
	DO_INVEST,        /* venture: ask units */
	DO_APPRAISE,      /* key */
	DO_CLAIM,         /* key, amount: the price */
	DO_OPEN,          /* deed: ask a kind */
	DO_HIRE,          /* deed: ask a role */
	DO_CLOSE_SHOP,    /* deed */
	DO_PRICE,         /* deed: ask a price level */
	DO_PAYOUT,        /* deed: ask a percent */
	DO_FIRE,          /* deed, name */
	DO_OFFER_SHARES,  /* deed: ask "units price" */
	DO_PAY,           /* venture: ask an amount */
	DO_CLOSE_VENTURE, /* venture: ask a buyback */
	DO_PARK,          /* ask a wagon number */
	DO_UNPARK,        /* wagon */
	DO_FETCH,         /* wagon */
	DO_KEY,           /* wagon: ask an account */
	/* the M18 integration: the cargo the realm holds */
	DO_LOAD,          /* wagon: its cargo in the game goes to the realm */
	DO_LOOK,          /* wagon: open one of the player's own */
	DO_LOOK_OTHER,    /* ask "owner wagon": open another player's */
	DO_TAKE           /* id owner, deed wagon, amount the cargo entry */
} Do;

typedef struct {
	gchar  *label;
	gchar  *a;
	gchar  *b;
	Do      do_a;
	Do      do_b;
	gchar  *id;       /* a deed, a venture, a staff name */
	gchar  *deed;     /* the deed of a staff row */
	gint64  amount;   /* a price, a rent, a wagon number, a building key */
	gchar  *terms;    /* what the row shows of a deed on offer, as the realm names it */
} Row;

typedef struct {
	LfUiManager    *ui;          /* borrowed: the data lives on it */
	LfOnlineEstate *estate;      /* owned */
	gulong          reply_id;
	LfUiRealtyTab   tab;
	guint           page;
	gchar          *status;
	GVariant       *summary;
	GVariant       *market;
	GHashTable     *prices;      /* building key -> gint64* realm price */
	GHashTable     *owners;      /* building key -> gchar* owner of a claimed one */
	GHashTable     *pending;     /* request id -> GINT action */
	GVariant       *opened;      /* the wagon last opened (open-wagon's view) */
} RealtyUi;


static void refresh(LfUiWindows *w);

static void
row_free(gpointer data)
{
	Row *row;

	row = (Row *)data;
	g_free(row->label);
	g_free(row->a);
	g_free(row->b);
	g_free(row->id);
	g_free(row->deed);
	g_free(row->terms);
	g_free(row);
}

static Row *
add_row(
	GPtrArray   *rows,
	gchar       *label,
	const gchar *a,
	Do           do_a,
	const gchar *b,
	Do           do_b,
	const gchar *id,
	gint64       amount
){
	Row *row;

	row = g_new0(Row, 1);
	row->label = label;
	row->a = g_strdup(a);
	row->b = g_strdup(b);
	row->do_a = a != NULL ? do_a : DO_NONE;
	row->do_b = b != NULL ? do_b : DO_NONE;
	row->id = g_strdup(id);
	row->amount = amount;
	g_ptr_array_add(rows, row);
	return row;
}

static void
realty_ui_free(gpointer data)
{
	RealtyUi *r;

	r = (RealtyUi *)data;
	if (r->estate != NULL && r->reply_id != 0)
		g_signal_handler_disconnect(r->estate, r->reply_id);
	g_clear_object(&r->estate);
	g_free(r->status);
	g_clear_pointer(&r->summary, g_variant_unref);
	g_clear_pointer(&r->market, g_variant_unref);
	g_hash_table_unref(r->prices);
	g_hash_table_unref(r->owners);
	g_hash_table_unref(r->pending);
	g_clear_pointer(&r->opened, g_variant_unref);
	g_free(r);
}

static RealtyUi *
realty_ui(LfUiManager *ui)
{
	RealtyUi *r;

	r = (RealtyUi *)g_object_get_data(G_OBJECT(ui), REALTY_UI_KEY);
	if (r == NULL) {
		r = g_new0(RealtyUi, 1);
		r->ui = ui;
		r->prices = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
		r->owners = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
		r->pending = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
		g_object_set_data_full(G_OBJECT(ui), REALTY_UI_KEY, r, realty_ui_free);
	}
	return r;
}

static void
set_status(
	RealtyUi    *r,
	const gchar *text
){
	g_free(r->status);
	r->status = g_strdup(text);
}

static const gchar *
account_of(RealtyUi *r)
{
	LfOnlineClient *client;

	client = r->estate != NULL ? lf_online_estate_get_client(r->estate) : NULL;
	return client != NULL ? lf_online_client_get_account(client) : NULL;
}

static gboolean
online(RealtyUi *r)
{
	return r->estate != NULL &&
	       lf_online_client_get_state(lf_online_estate_get_client(r->estate)) == LF_ONLINE_STATE_ONLINE;
}

/* sends a request of the window; its id, or 0 (and a status) when it
 * cannot */
static guint64
ask_id(
	RealtyUi             *r,
	LfOnlineEstateAction  action,
	GVariant             *args
){
	gint64 *key;
	guint64 id;

	if (!online(r)) {
		if (args != NULL)
			g_variant_unref(g_variant_ref_sink(args));
		set_status(r, "Not online.");
		return 0;
	}
	id = lf_online_estate_request(r->estate, action, args);
	if (id == 0) {
		set_status(r, "The request could not be sent.");
		return 0;
	}
	key = g_new(gint64, 1);
	*key = (gint64)id;
	g_hash_table_replace(r->pending, key, GINT_TO_POINTER((gint)action));
	return id;
}

static gboolean
ask(
	RealtyUi             *r,
	LfOnlineEstateAction  action,
	GVariant             *args
){
	return ask_id(r, action, args) != 0;
}

/* the session of the open window (a new reference), or NULL */
static LfSession *
window_session(RealtyUi *r)
{
	LfUiWindows *w;

	w = lf_ui_windows_state_peek(r->ui);
	return w != NULL ? (LfSession *)g_weak_ref_get(&w->session) : NULL;
}

/* sends every item of a wagon's cargo in the game into the realm's
 * keeping (M10's wagon @steed, parked in the warden's care): the estate
 * service journals each load and takes the item out of the cargo when the
 * realm holds it (the gaps unit: lf_online_estate_load_wagon(), its gold
 * too).  Returns how many went */
static guint
load_cargo(
	RealtyUi *r,
	guint     steed
){
	g_autoptr(LfSession) session = NULL;

	if (!online(r)) {
		set_status(r, "Not online.");
		return 0;
	}
	session = window_session(r);
	if (session != NULL)
		lf_online_estate_set_session(r->estate, session);
	return lf_online_estate_load_wagon(r->estate, steed);
}

/* puts the items of a cargo list (aa{sv} of market item records under
 * "item") into @into */
static guint
receive_cargo(
	LfSession        *session,
	GVariant         *list,
	LfItemCollection *into
){
	GVariantIter iter;
	GVariant *entry;
	guint got;

	got = 0;
	if (list == NULL || into == NULL)
		return 0;
	g_variant_iter_init(&iter, list);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned = entry;
		g_autoptr(GVariant) record = NULL;

		record = g_variant_lookup_value(owned, "item", G_VARIANT_TYPE_VARDICT);
		if (record != NULL && lf_online_estate_receive_item(session, record, into))
			got++;
		/* the gaps unit: coins the wagon held come back as gold */
		if (record == NULL) {
			LfEntity *player;
			gint64 gold;

			player = LF_ENTITY(lf_session_get_player(session));
			if (player != NULL && g_variant_lookup(owned, "gold", "x", &gold) && gold > 0) {
				lf_entity_set_gold(player, (gint)MIN((gint64)lf_entity_get_gold(player) + gold,
				                                     (gint64)G_MAXINT));
				got++;
			}
		}
	}
	return got;
}

/* asks for what the current tab shows */
static void
ask_contents(RealtyUi *r)
{
	ask(r, LF_ONLINE_ESTATE_ACTION_SUMMARY, NULL);
	if (r->tab == LF_UI_REALTY_TAB_MARKET)
		ask(r, LF_ONLINE_ESTATE_ACTION_MARKET, NULL);
}

/* =========================================================================
 * Rows
 * ========================================================================= */

static GVariant *
list_of(
	GVariant    *dict,
	const gchar *key
){
	return dict != NULL ? g_variant_lookup_value(dict, key, G_VARIANT_TYPE("aa{sv}")) : NULL;
}

static const gchar *
str_of(
	GVariant    *dict,
	const gchar *key
){
	const gchar *text;

	return g_variant_lookup(dict, key, "&s", &text) ? text : "";
}

static gint64
x_of(
	GVariant    *dict,
	const gchar *key
){
	gint64 value;

	return g_variant_lookup(dict, key, "x", &value) ? value : 0;
}

static guint32
u_of(
	GVariant    *dict,
	const gchar *key
){
	guint32 value;

	return g_variant_lookup(dict, key, "u", &value) ? value : 0;
}

/* how many rents of a deed's lease are still to come (all of an offer's) */
static guint32
rents_left(GVariant *deed)
{
	guint32 periods;
	guint32 settled;

	periods = u_of(deed, "periods");
	settled = g_strcmp0(str_of(deed, "lease"), "active") == 0 ? u_of(deed, "settled") : 0;
	return periods > settled ? periods - settled : 0;
}

static gint32
i_of(
	GVariant    *dict,
	const gchar *key
){
	gint32 value;

	return g_variant_lookup(dict, key, "i", &value) ? value : 0;
}

/* the business of @deed in the summary, a new reference or NULL */
static GVariant *
business_of(
	RealtyUi    *r,
	const gchar *deed
){
	g_autoptr(GVariant) list = NULL;
	GVariantIter iter;
	GVariant *b;

	list = list_of(r->summary, "businesses");
	if (list == NULL)
		return NULL;
	g_variant_iter_init(&iter, list);
	while ((b = g_variant_iter_next_value(&iter)) != NULL) {
		if (g_strcmp0(str_of(b, "deed"), deed) == 0)
			return b;
		g_variant_unref(b);
	}
	return NULL;
}

static void
holdings_rows(
	RealtyUi  *r,
	GPtrArray *rows
){
	g_autoptr(GVariant) deeds = NULL;
	g_autoptr(GVariant) tenancies = NULL;
	g_autoptr(GVariant) inbox = NULL;
	GVariantIter iter;
	GVariant *d;
	const gchar *what;
	gint64 amount;

	deeds = list_of(r->summary, "deeds");
	if (deeds != NULL) {
		g_variant_iter_init(&iter, deeds);
		while ((d = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GString) label = g_string_new(str_of(d, "name"));
			const gchar *lease;
			gboolean selling;
			const gchar *b;
			Do do_b;

			selling = x_of(d, "sale-price") > 0;
			lease = str_of(d, "lease");
			if (selling)
				g_string_append_printf(label, ": for sale %" G_GINT64_FORMAT, x_of(d, "sale-price"));
			if (g_strcmp0(lease, "active") == 0)
				g_string_append_printf(label, ", let to %s %" G_GINT64_FORMAT "/%" G_GINT64_FORMAT "wk",
				                       str_of(d, "tenant"), x_of(d, "rent"), x_of(d, "weeks"));
			else if (g_strcmp0(lease, "offered") == 0)
				g_string_append_printf(label, ", to let %" G_GINT64_FORMAT, x_of(d, "rent"));
			b = NULL;
			do_b = DO_NONE;
			if (g_strcmp0(lease, "none") == 0 || lease[0] == '\0') {
				b = "Let";
				do_b = DO_LET;
			} else if (g_strcmp0(lease, "offered") == 0 || x_of(d, "owed") > 0) {
				b = g_strcmp0(lease, "offered") == 0 ? "Unlet" : "Evict";
				do_b = DO_UNLET;
			}
			add_row(rows, g_string_free(g_steal_pointer(&label), FALSE),
			        selling ? "Unsell" : "Sell", selling ? DO_UNSELL : DO_SELL, b, do_b,
			        str_of(d, "deed"), 0);
			g_variant_unref(d);
		}
	}
	tenancies = list_of(r->summary, "tenancies");
	if (tenancies != NULL) {
		g_variant_iter_init(&iter, tenancies);
		while ((d = g_variant_iter_next_value(&iter)) != NULL) {
			add_row(rows, g_strdup_printf("Renting %s from %s: %" G_GINT64_FORMAT " a period",
			                              str_of(d, "name"), str_of(d, "owner"), x_of(d, "rent")),
			        "Leave", DO_LEAVE, NULL, DO_NONE, str_of(d, "deed"), 0);
			g_variant_unref(d);
		}
	}
	inbox = r->summary != NULL ? g_variant_lookup_value(r->summary, "inbox", G_VARIANT_TYPE("a(sx)")) : NULL;
	if (inbox != NULL) {
		g_variant_iter_init(&iter, inbox);
		while (g_variant_iter_next(&iter, "(&sx)", &what, &amount))
			add_row(rows, g_strdup_printf("%s: %+" G_GINT64_FORMAT, what, amount),
			        NULL, DO_NONE, NULL, DO_NONE, NULL, 0);
	}
}

static void
market_rows(
	RealtyUi  *r,
	GPtrArray *rows
){
	g_autoptr(GVariant) sales = NULL;
	g_autoptr(GVariant) leases = NULL;
	g_autoptr(GVariant) ventures = NULL;
	const gchar *me;
	GVariantIter iter;
	GVariant *d;

	me = account_of(r);
	sales = list_of(r->market, "sales");
	if (sales != NULL) {
		g_variant_iter_init(&iter, sales);
		while ((d = g_variant_iter_next_value(&iter)) != NULL) {
			g_autofree gchar *lease = NULL;
			gboolean mine;
			gboolean for_me;

			mine = g_strcmp0(str_of(d, "owner"), me) == 0;
			for_me = str_of(d, "sale-buyer")[0] == '\0' || g_strcmp0(str_of(d, "sale-buyer"), me) == 0;
			/* a tenant comes with the house */
			lease = g_strcmp0(str_of(d, "lease"), "active") == 0
			        ? g_strdup_printf(", let at %" G_GINT64_FORMAT "/%" G_GINT64_FORMAT "wk, %u more",
			                          x_of(d, "rent"), x_of(d, "weeks"), rents_left(d))
			        : g_strdup("");
			add_row(rows, g_strdup_printf("For sale: %s, %" G_GINT64_FORMAT " (%s)%s", str_of(d, "name"),
			                              x_of(d, "sale-price"), str_of(d, "owner"), lease),
			        !mine && for_me ? "Buy" : NULL, DO_BUY, NULL, DO_NONE, str_of(d, "deed"),
			        x_of(d, "sale-price"))->terms = g_strdup(str_of(d, "terms"));
			g_variant_unref(d);
		}
	}
	leases = list_of(r->market, "leases");
	if (leases != NULL) {
		g_variant_iter_init(&iter, leases);
		while ((d = g_variant_iter_next_value(&iter)) != NULL) {
			if (g_strcmp0(str_of(d, "lease"), "offered") == 0) {
				gboolean takes;

				takes = g_strcmp0(str_of(d, "owner"), me) != 0 &&
				        (str_of(d, "tenant")[0] == '\0' || g_strcmp0(str_of(d, "tenant"), me) == 0);
				add_row(rows, g_strdup_printf("To let: %s, %" G_GINT64_FORMAT "/%" G_GINT64_FORMAT
				                              "wk, %u times, deposit %" G_GINT64_FORMAT, str_of(d, "name"),
				                              x_of(d, "rent"), x_of(d, "weeks"), rents_left(d),
				                              x_of(d, "deposit")),
				        takes ? "Rent" : NULL, DO_RENT, NULL, DO_NONE, str_of(d, "deed"),
				        x_of(d, "rent"))->terms = g_strdup(str_of(d, "lease-terms"));
			}
			g_variant_unref(d);
		}
	}
	ventures = list_of(r->market, "ventures");
	if (ventures != NULL) {
		g_variant_iter_init(&iter, ventures);
		while ((d = g_variant_iter_next_value(&iter)) != NULL) {
			add_row(rows, g_strdup_printf("Shares %s: %" G_GINT64_FORMAT " each, %u/%u sold",
			                              str_of(d, "venture"), x_of(d, "unit-price"), u_of(d, "sold"),
			                              u_of(d, "units")),
			        g_strcmp0(str_of(d, "manager"), me) != 0 ? "Invest" : NULL, DO_INVEST,
			        NULL, DO_NONE, str_of(d, "venture"), 0);
			g_variant_unref(d);
		}
	}
}

/* the current town's buildings the realm sells */
static void
claim_rows(
	LfUiWindows *w,
	RealtyUi    *r,
	GPtrArray   *rows
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) buildings = NULL;
	LfWorld *world;
	guint i;

	session = (LfSession *)g_weak_ref_get(&w->session);
	world = session != NULL ? lf_session_get_world(session) : NULL;
	if (world == NULL || lf_world_get_location(world) == NULL)
		return;
	buildings = lf_online_estate_town_buildings(session);
	for (i = 0; i < buildings->len; i++) {
		const LfBuildingInfo *info;
		const gchar *owner;
		gint64 *price;
		gchar *label;

		info = (const LfBuildingInfo *)g_ptr_array_index(buildings, i);
		if (info == NULL || lf_estate_market_get_base_value(info->building_type, info->quality,
		        lf_location_get_summary(lf_world_get_location(world))->location_type) <= 0)
			continue;
		price = (gint64 *)g_hash_table_lookup(r->prices, GINT_TO_POINTER(info->key));
		owner = (const gchar *)g_hash_table_lookup(r->owners, GINT_TO_POINTER(info->key));
		if (owner != NULL)
			label = g_strdup_printf("%s: owned by %s", info->name != NULL ? info->name : "A building", owner);
		else if (price != NULL)
			label = g_strdup_printf("%s: %" G_GINT64_FORMAT " gold", info->name != NULL ? info->name : "A building",
			                        *price);
		else
			label = g_strdup(info->name != NULL ? info->name : "A building");
		add_row(rows, label, "Price", DO_APPRAISE, price != NULL && owner == NULL ? "Claim" : NULL, DO_CLAIM,
		        NULL, price != NULL ? *price : 0)->deed = g_strdup_printf("%d", info->key);
	}
}

static void
business_rows(
	RealtyUi  *r,
	GPtrArray *rows
){
	g_autoptr(GVariant) deeds = NULL;
	g_autoptr(GVariant) ventures = NULL;
	GVariantIter iter;
	GVariant *d;

	deeds = list_of(r->summary, "deeds");
	ventures = list_of(r->summary, "ventures");
	if (deeds == NULL)
		return;
	g_variant_iter_init(&iter, deeds);
	while ((d = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) b = business_of(r, str_of(d, "deed"));
		const gchar *deed;

		deed = str_of(d, "deed");
		if (b == NULL) {
			add_row(rows, g_strdup_printf("%s: no business", str_of(d, "name")),
			        "Open", DO_OPEN, NULL, DO_NONE, deed, 0);
		} else {
			g_autoptr(GVariant) staff = NULL;
			g_autoptr(GVariant) last = NULL;
			g_autofree gchar *venture = g_strdup_printf("v%s", deed);
			gboolean shares;
			GVariantIter si;
			const gchar *member;
			gint32 role;
			gint32 skill;
			gint32 wage;
			gint32 profit;
			guint32 week;

			last = g_variant_lookup_value(b, "last", G_VARIANT_TYPE("(uiiiiiiis)"));
			profit = 0;
			week = 0;
			if (last != NULL)
				g_variant_get(last, "(uiiiiiiis)", &week, NULL, NULL, NULL, NULL, NULL, NULL, &profit, NULL);
			add_row(rows, g_strdup_printf("%s (%s): stock %d, last week %+d", str_of(b, "name"),
			                              str_of(b, "kind"), i_of(b, "stock"), profit),
			        "Hire", DO_HIRE, "Close", DO_CLOSE_SHOP, deed, 0);
			add_row(rows, g_strdup_printf("  prices %d%%, investors' share %u%%", i_of(b, "price-level"),
			                              u_of(b, "payout")),
			        "Price", DO_PRICE, "Payout", DO_PAYOUT, deed, 0);
			staff = g_variant_lookup_value(b, "staff", G_VARIANT_TYPE("a(siii)"));
			if (staff != NULL) {
				g_variant_iter_init(&si, staff);
				while (g_variant_iter_next(&si, "(&siii)", &member, &role, &skill, &wage))
					add_row(rows, g_strdup_printf("  %s, %s, skill %d, %d a week", member,
					                              lf_enum_to_nick(LF_TYPE_STAFF_ROLE, role), skill, wage),
					        "Fire", DO_FIRE, NULL, DO_NONE, member, 0)->deed = g_strdup(deed);
			}
			shares = FALSE;
			if (ventures != NULL) {
				GVariantIter vi;
				GVariant *v;

				g_variant_iter_init(&vi, ventures);
				while ((v = g_variant_iter_next_value(&vi)) != NULL) {
					gboolean open = FALSE;

					if (g_strcmp0(str_of(v, "venture"), venture) == 0 &&
					    g_variant_lookup(v, "open", "b", &open) && open)
						shares = TRUE;
					g_variant_unref(v);
				}
			}
			if (!shares)
				add_row(rows, g_strdup("  no shares on offer"), "Shares", DO_OFFER_SHARES, NULL, DO_NONE,
				        deed, 0);
		}
		g_variant_unref(d);
	}
}

static void
shares_rows(
	RealtyUi  *r,
	GPtrArray *rows
){
	g_autoptr(GVariant) stakes = NULL;
	g_autoptr(GVariant) ventures = NULL;
	const gchar *me;
	GVariantIter iter;
	GVariant *d;

	me = account_of(r);
	stakes = list_of(r->summary, "stakes");
	if (stakes != NULL) {
		g_variant_iter_init(&iter, stakes);
		while ((d = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) holders = NULL;
			const gchar *holder;
			guint32 units;
			guint32 mine;
			GVariantIter hi;

			mine = 0;
			holders = g_variant_lookup_value(d, "holders", G_VARIANT_TYPE("a(su)"));
			if (holders != NULL) {
				g_variant_iter_init(&hi, holders);
				while (g_variant_iter_next(&hi, "(&su)", &holder, &units))
					if (g_strcmp0(holder, me) == 0)
						mine = units;
			}
			add_row(rows, g_strdup_printf("Held: %s, %u of %u units (%s)", str_of(d, "venture"), mine,
			                              u_of(d, "units"), str_of(d, "manager")),
			        NULL, DO_NONE, NULL, DO_NONE, NULL, 0);
			g_variant_unref(d);
		}
	}
	ventures = list_of(r->summary, "ventures");
	if (ventures != NULL) {
		g_variant_iter_init(&iter, ventures);
		while ((d = g_variant_iter_next_value(&iter)) != NULL) {
			gboolean open = FALSE;

			g_variant_lookup(d, "open", "b", &open);
			add_row(rows, g_strdup_printf("Yours: %s, %u/%u sold at %" G_GINT64_FORMAT ", paid %" G_GINT64_FORMAT
			                              "%s", str_of(d, "venture"), u_of(d, "sold"), u_of(d, "units"),
			                              x_of(d, "unit-price"), x_of(d, "paid"), open ? "" : ", closed"),
			        open ? "Pay" : NULL, DO_PAY, open ? "Close" : NULL, DO_CLOSE_VENTURE,
			        str_of(d, "venture"), 0);
			g_variant_unref(d);
		}
	}
}

/* whether the summary lists the player's wagon @steed in the warden's care */
static gboolean
in_care(
	RealtyUi *r,
	guint     steed
){
	g_autoptr(GVariant) wagons = NULL;
	GVariantIter iter;
	GVariant *d;
	gboolean found;

	wagons = list_of(r->summary, "wagons");
	found = FALSE;
	if (wagons == NULL)
		return FALSE;
	g_variant_iter_init(&iter, wagons);
	while (!found && (d = g_variant_iter_next_value(&iter)) != NULL) {
		found = u_of(d, "wagon") == steed;
		g_variant_unref(d);
	}
	return found;
}

static void
warden_rows(
	LfUiWindows *w,
	RealtyUi    *r,
	GPtrArray   *rows
){
	g_autoptr(GVariant) wagons = NULL;
	g_autoptr(LfSession) session = NULL;
	LfSteeds *steeds;
	GVariantIter iter;
	GVariant *d;

	/* M10's wagons the player owns and has with it (M18 integration:
	 * Park reads them; their cargo goes to the realm with them) */
	session = (LfSession *)g_weak_ref_get(&w->session);
	steeds = session != NULL ? lf_steeds_get_for_session(session) : NULL;
	if (steeds != NULL) {
		g_autoptr(GPtrArray) owned = lf_steeds_list(steeds);
		guint i;

		for (i = 0; i < owned->len; i++) {
			LfSteed *steed;
			LfItemCollection *cargo;

			steed = (LfSteed *)g_ptr_array_index(owned, i);
			if (steed->kind != LF_STEED_KIND_WAGON || steed->state == LF_STEED_STATE_STABLED ||
			    in_care(r, steed->id))
				continue;
			cargo = lf_steeds_get_cargo(steeds, steed->id);
			add_row(rows, g_strdup_printf("Your %s %u (%s, %u items): leave it where you stand",
			                              steed->name != NULL ? steed->name : "wagon", steed->id,
			                              lf_enum_to_nick(LF_TYPE_WAGON_SIZE, (gint)steed->size),
			                              cargo != NULL ? lf_item_collection_get_count(cargo) : 0u),
			        "Park", DO_PARK, NULL, DO_NONE, NULL, steed->id);
		}
	}
	add_row(rows, g_strdup("Another player's wagon you hold a key to"), "Open", DO_LOOK_OTHER, NULL,
	        DO_NONE, NULL, 0);
	wagons = list_of(r->summary, "wagons");
	if (wagons != NULL) {
		g_variant_iter_init(&iter, wagons);
		while ((d = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) cargo = NULL;
			gboolean towed = FALSE;

			g_variant_lookup(d, "towed", "b", &towed);
			cargo = list_of(d, "cargo");
			add_row(rows, towed ? g_strdup_printf("%s %u: at the yard, fee %" G_GINT64_FORMAT, str_of(d, "kind"),
			                                      u_of(d, "wagon"), x_of(d, "fee"))
			                    : g_strdup_printf("%s %u: in the warden's care at %s", str_of(d, "kind"),
			                                      u_of(d, "wagon"), str_of(d, "room")),
			        towed ? "Fetch" : "Unpark", towed ? DO_FETCH : DO_UNPARK, towed ? NULL : "Key", DO_KEY,
			        NULL, u_of(d, "wagon"));
			if (!towed)
				add_row(rows, g_strdup_printf("%s %u holds %u items for the realm", str_of(d, "kind"),
				                              u_of(d, "wagon"),
				                              cargo != NULL ? (guint)g_variant_n_children(cargo) : 0u),
				        "Load", DO_LOAD, "Open", DO_LOOK, NULL, u_of(d, "wagon"));
			g_variant_unref(d);
		}
	}
	/* the wagon last opened: its cargo, each to take */
	if (r->opened != NULL) {
		g_autoptr(GVariant) cargo = list_of(r->opened, "cargo");
		g_autofree gchar *wagon = g_strdup_printf("%u", u_of(r->opened, "wagon"));

		if (cargo != NULL) {
			g_variant_iter_init(&iter, cargo);
			while ((d = g_variant_iter_next_value(&iter)) != NULL) {
				g_autoptr(GVariant) record = g_variant_lookup_value(d, "item", G_VARIANT_TYPE_VARDICT);
				guint64 entry = 0;
				gint64 coins = 0;
				Row *row;

				g_variant_lookup(d, "id", "t", &entry);
				g_variant_lookup(d, "gold", "x", &coins);
				row = add_row(rows, record != NULL || coins <= 0
				              ? g_strdup_printf("In %s's %s %u: %s", str_of(r->opened, "owner-name"),
				                                str_of(r->opened, "kind"), u_of(r->opened, "wagon"),
				                                record != NULL ? str_of(record, "name") : "?")
				              : g_strdup_printf("In %s's %s %u: %" G_GINT64_FORMAT " gold",
				                                str_of(r->opened, "owner-name"), str_of(r->opened, "kind"),
				                                u_of(r->opened, "wagon"), coins),
				              "Take", DO_TAKE, NULL, DO_NONE, str_of(r->opened, "owner"), (gint64)entry);
				row->deed = g_strdup(wagon);
				g_variant_unref(d);
			}
		}
	}
}

static GPtrArray *
rows_of(
	LfUiWindows *w,
	RealtyUi    *r
){
	GPtrArray *rows;

	rows = g_ptr_array_new_with_free_func(row_free);
	switch (r->tab) {
	case LF_UI_REALTY_TAB_HOLDINGS:
		holdings_rows(r, rows);
		break;
	case LF_UI_REALTY_TAB_MARKET:
		market_rows(r, rows);
		break;
	case LF_UI_REALTY_TAB_CLAIM:
		claim_rows(w, r, rows);
		break;
	case LF_UI_REALTY_TAB_BUSINESS:
		business_rows(r, rows);
		break;
	case LF_UI_REALTY_TAB_SHARES:
		shares_rows(r, rows);
		break;
	case LF_UI_REALTY_TAB_WARDEN:
	default:
		warden_rows(w, r, rows);
		break;
	}
	return rows;
}

/* =========================================================================
 * Answers
 * ========================================================================= */

/*
 * cargo_answer:
 * What a wagon's answer changes in the game: a parked wagon stays (M10)
 * and its cargo goes into the realm's keeping; loads and takes are the
 * estate service's (journaled, the gaps unit); a wagon back from the
 * warden (or the yard) has its cargo (and its coins) again.
 */
static void
cargo_answer(
	RealtyUi *r,
	gint64    key,
	gint      action,
	GVariant *result
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GVariant) view = NULL;
	g_autoptr(GVariant) cargo = NULL;
	g_autoptr(GVariant) record = NULL;
	LfSteeds *steeds;
	LfEntity *player;

	(void)key;
	session = window_session(r);
	steeds = session != NULL ? lf_steeds_get_for_session(session) : NULL;
	player = session != NULL ? LF_ENTITY(lf_session_get_player(session)) : NULL;
	switch (action) {
	case LF_ONLINE_ESTATE_ACTION_PARK_WAGON:
		view = g_variant_lookup_value(result, "wagon", G_VARIANT_TYPE_VARDICT);
		if (view != NULL && steeds != NULL) {
			(void)lf_steeds_park(steeds, u_of(view, "wagon"), NULL);
			load_cargo(r, u_of(view, "wagon"));
		}
		break;
	case LF_ONLINE_ESTATE_ACTION_LOAD_WAGON:
		/* the estate service took the item out of the cargo (journaled) */
		break;
	case LF_ONLINE_ESTATE_ACTION_TAKE_CARGO:
		/* the estate service gave the item or the coins (journaled) */
		(void)record;
		g_clear_pointer(&r->opened, g_variant_unref);
		break;
	case LF_ONLINE_ESTATE_ACTION_UNPARK_WAGON:
	case LF_ONLINE_ESTATE_ACTION_RETRIEVE_WAGON: {
		LfItemCollection *into;
		guint32 wagon;

		cargo = g_variant_lookup_value(result, "cargo", G_VARIANT_TYPE("aa{sv}"));
		/* back into M10's wagon, or into the pack when the wagon is gone */
		into = NULL;
		if (g_variant_lookup(result, "wagon", "u", &wagon) && steeds != NULL)
			into = lf_steeds_get_cargo(steeds, wagon);
		if (into == NULL && player != NULL)
			into = lf_entity_get_items(player);
		if (cargo != NULL && session != NULL)
			receive_cargo(session, cargo, into);
		break;
	}
	default:
		break;
	}
}

static void
on_reply(
	LfOnlineEstate *estate,
	guint64         id,
	gint            action,
	gint            status,
	GVariant       *result,
	gpointer        user_data
){
	RealtyUi *r;
	LfUiWindows *w;
	gint64 key;
	gboolean ours;

	(void)estate;
	r = realty_ui(LF_UI_MANAGER(user_data));
	key = (gint64)id;
	ours = g_hash_table_remove(r->pending, &key);

	if (status == LF_ONLINE_ESTATE_STATUS_OK && action == LF_ONLINE_ESTATE_ACTION_SUMMARY) {
		g_clear_pointer(&r->summary, g_variant_unref);
		r->summary = g_variant_ref(result);
		/* the gaps unit: the contents came, the window no longer asks */
		if (ours && g_hash_table_size(r->pending) == 0 && g_strcmp0(r->status, "Asking the realm...") == 0)
			set_status(r, "");
	} else if (status == LF_ONLINE_ESTATE_STATUS_OK && action == LF_ONLINE_ESTATE_ACTION_MARKET) {
		g_clear_pointer(&r->market, g_variant_unref);
		r->market = g_variant_ref(result);
		if (ours && g_hash_table_size(r->pending) == 0 && g_strcmp0(r->status, "Asking the realm...") == 0)
			set_status(r, "");
	} else if (action == LF_ONLINE_ESTATE_ACTION_APPRAISE && status == LF_ONLINE_ESTATE_STATUS_OK) {
		g_autoptr(GVariant) claimed = NULL;
		const gchar *deed;
		const gchar *dash;
		gint64 price;
		gint64 *kept;

		/* the building key is the deed's last part */
		if (g_variant_lookup(result, "deed", "&s", &deed) && g_variant_lookup(result, "price", "x", &price) &&
		    (dash = strrchr(deed, '-')) != NULL) {
			gint building;

			building = atoi(dash + 1);
			kept = g_new(gint64, 1);
			*kept = price;
			g_hash_table_replace(r->prices, GINT_TO_POINTER(building), kept);
			claimed = g_variant_lookup_value(result, "claimed", G_VARIANT_TYPE_VARDICT);
			if (claimed != NULL)
				g_hash_table_replace(r->owners, GINT_TO_POINTER(building), g_strdup(str_of(claimed, "owner")));
		}
		if (ours)
			set_status(r, "The realm named its price.");
	} else if (ours && status == LF_ONLINE_ESTATE_STATUS_OK && action == LF_ONLINE_ESTATE_ACTION_OPEN_WAGON) {
		/* its cargo is shown on the warden's tab, each to take */
		g_clear_pointer(&r->opened, g_variant_unref);
		r->opened = g_variant_lookup_value(result, "wagon", G_VARIANT_TYPE_VARDICT);
		set_status(r, "The warden opens the wagon.");
	} else if (ours) {
		const gchar *message;

		if (status == LF_ONLINE_ESTATE_STATUS_OK)
			cargo_answer(r, key, action, result);
		if (status == LF_ONLINE_ESTATE_STATUS_OK) {
			set_status(r, "Done.");
			/* a change: what the window shows is old now */
			ask_contents(r);
		} else if (status == LF_ONLINE_ESTATE_STATUS_REFUSED &&
		           (action == LF_ONLINE_ESTATE_ACTION_BUY || action == LF_ONLINE_ESTATE_ACTION_TAKE_LEASE)) {
			/* most likely not what the window shows any more: show it anew,
			 * and let the player decide again */
			ask_contents(r);
			set_status(r, "The realm refuses: the offer changed. Look at it again.");
		} else if (g_variant_lookup(result, "message", "&s", &message)) {
			g_autofree gchar *text = g_strdup_printf("The realm refuses (%s): %s",
			                                         lf_enum_to_nick(LF_TYPE_ONLINE_ESTATE_STATUS, status),
			                                         message);

			set_status(r, text);
		} else {
			g_autofree gchar *text = g_strdup_printf("The realm refuses: %s",
			                                         lf_enum_to_nick(LF_TYPE_ONLINE_ESTATE_STATUS, status));

			set_status(r, text);
		}
	}
	w = lf_ui_windows_state_peek(r->ui);
	if (w != NULL && lf_ui_windows_is_open(r->ui, LF_UI_WINDOW_KIND_REALTY))
		refresh(w);
}

/* =========================================================================
 * Questions in the input box
 * ========================================================================= */

typedef struct {
	Do      what;
	gchar  *id;
	gint64  amount;
} Question;

static void
question_free(gpointer data)
{
	Question *q;

	q = (Question *)data;
	g_free(q->id);
	g_free(q);
}

static gboolean
number(
	const gchar *text,
	gint64       lo,
	gint64       hi,
	gint64      *out
){
	return text != NULL && g_ascii_string_to_signed(text, 10, lo, hi, out, NULL);
}

static void
on_answer(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	Question *q;
	RealtyUi *r;
	LfUiWindows *w;
	GVariantDict dict;
	gint64 value;

	q = (Question *)user_data;
	r = realty_ui(ui);
	if (text == NULL || text[0] == '\0')
		return;
	g_variant_dict_init(&dict, NULL);
	switch (q->what) {
	case DO_SELL:
		if (!number(text, 1, G_MAXINT64, &value))
			goto bad;
		g_variant_dict_insert(&dict, "deed", "s", q->id);
		g_variant_dict_insert(&dict, "price", "x", value);
		ask(r, LF_ONLINE_ESTATE_ACTION_SELL, g_variant_dict_end(&dict));
		break;
	case DO_LET: {
		g_auto(GStrv) parts = NULL;
		gint64 deposit;
		gint64 term;
		guint n;

		/* "rent [deposit [weeks]]": a deposit of two weeks' rent and a
		 * term of eight weeks unless the player names them */
		parts = g_strsplit_set(g_strstrip((gchar *)text), " ,", -1);
		n = 0;
		while (parts[n] != NULL)
			n++;
		if (n < 1 || n > 3 || !number(parts[0], 1, G_MAXINT64 / 4, &value))
			goto bad;
		deposit = value * 2;
		term = 8;
		if (n >= 2 && !number(parts[1], 0, G_MAXINT64, &deposit))
			goto bad;
		if (n == 3 && !number(parts[2], 1, 520, &term))
			goto bad;
		g_variant_dict_insert(&dict, "deed", "s", q->id);
		g_variant_dict_insert(&dict, "rent", "x", value);
		g_variant_dict_insert(&dict, "deposit", "x", deposit);
		g_variant_dict_insert(&dict, "periods", "u", (guint32)term);
		ask(r, LF_ONLINE_ESTATE_ACTION_OFFER_LEASE, g_variant_dict_end(&dict));
		break;
	}
	case DO_INVEST:
		if (!number(text, 1, G_MAXUINT32, &value))
			goto bad;
		g_variant_dict_insert(&dict, "venture", "s", q->id);
		g_variant_dict_insert(&dict, "units", "u", (guint32)value);
		ask(r, LF_ONLINE_ESTATE_ACTION_INVEST, g_variant_dict_end(&dict));
		break;
	case DO_OPEN:
		g_variant_dict_insert(&dict, "deed", "s", q->id);
		g_variant_dict_insert(&dict, "kind", "s", text);
		ask(r, LF_ONLINE_ESTATE_ACTION_OPEN_BUSINESS, g_variant_dict_end(&dict));
		break;
	case DO_HIRE:
		g_variant_dict_insert(&dict, "deed", "s", q->id);
		g_variant_dict_insert(&dict, "role", "s", text);
		ask(r, LF_ONLINE_ESTATE_ACTION_HIRE, g_variant_dict_end(&dict));
		break;
	case DO_PRICE:
		if (!number(text, 50, 200, &value))
			goto bad;
		g_variant_dict_insert(&dict, "deed", "s", q->id);
		g_variant_dict_insert(&dict, "price-level", "i", (gint32)value);
		ask(r, LF_ONLINE_ESTATE_ACTION_SET_BUSINESS, g_variant_dict_end(&dict));
		break;
	case DO_PAYOUT:
		if (!number(text, 0, 100, &value))
			goto bad;
		g_variant_dict_insert(&dict, "deed", "s", q->id);
		g_variant_dict_insert(&dict, "payout", "u", (guint32)value);
		ask(r, LF_ONLINE_ESTATE_ACTION_SET_BUSINESS, g_variant_dict_end(&dict));
		break;
	case DO_OFFER_SHARES: {
		g_auto(GStrv) parts = g_strsplit(text, " ", 2);
		gint64 units;

		if (g_strv_length(parts) != 2 || !number(parts[0], 1, 1000000, &units) ||
		    !number(g_strstrip(parts[1]), 1, G_MAXINT64, &value))
			goto bad;
		g_variant_dict_insert(&dict, "deed", "s", q->id);
		g_variant_dict_insert(&dict, "units", "u", (guint32)units);
		g_variant_dict_insert(&dict, "unit-price", "x", value);
		ask(r, LF_ONLINE_ESTATE_ACTION_OPEN_VENTURE, g_variant_dict_end(&dict));
		break;
	}
	case DO_PAY:
		if (!number(text, 1, G_MAXINT64, &value))
			goto bad;
		g_variant_dict_insert(&dict, "venture", "s", q->id);
		g_variant_dict_insert(&dict, "amount", "x", value);
		ask(r, LF_ONLINE_ESTATE_ACTION_PAY_DIVIDEND, g_variant_dict_end(&dict));
		break;
	case DO_CLOSE_VENTURE:
		if (!number(text, 0, G_MAXINT64, &value))
			goto bad;
		g_variant_dict_insert(&dict, "venture", "s", q->id);
		g_variant_dict_insert(&dict, "buyback", "x", value);
		ask(r, LF_ONLINE_ESTATE_ACTION_CLOSE_VENTURE, g_variant_dict_end(&dict));
		break;
	case DO_LOOK_OTHER: {
		g_auto(GStrv) parts = g_strsplit(g_strstrip((gchar *)text), " ", 2);

		if (g_strv_length(parts) != 2 || !lf_online_account_is_valid(parts[0]) ||
		    !number(g_strstrip(parts[1]), 0, G_MAXUINT32, &value))
			goto bad;
		g_variant_dict_insert(&dict, "owner", "s", parts[0]);
		g_variant_dict_insert(&dict, "wagon", "u", (guint32)value);
		ask(r, LF_ONLINE_ESTATE_ACTION_OPEN_WAGON, g_variant_dict_end(&dict));
		break;
	}
	case DO_KEY:
		g_variant_dict_insert(&dict, "wagon", "u", (guint32)q->amount);
		g_variant_dict_insert(&dict, "account", "s", text);
		ask(r, LF_ONLINE_ESTATE_ACTION_WAGON_KEY, g_variant_dict_end(&dict));
		break;
	default:
		break;
	}
	g_variant_dict_clear(&dict);
	goto done;
bad:
	g_variant_dict_clear(&dict);
	set_status(r, "That is not a number the realm takes.");
done:
	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_REALTY))
		refresh(w);
}

static void
question(
	LfUiManager *ui,
	const gchar *label,
	const gchar *text,
	Do           what,
	const gchar *id,
	gint64       amount
){
	Question *q;

	q = g_new0(Question, 1);
	q->what = what;
	q->id = g_strdup(id);
	q->amount = amount;
	lf_ui_input_box_open(ui, label, text, 64, on_answer, q, question_free);
}

/* =========================================================================
 * Clicks
 * ========================================================================= */

static void
act(
	LfUiWindows *w,
	RealtyUi    *r,
	Row         *row,
	Do           what
){
	g_autoptr(LfSession) session = NULL;
	GVariantDict dict;

	set_status(r, "Asking the realm...");
	g_variant_dict_init(&dict, NULL);
	switch (what) {
	case DO_SELL:
		question(w->ui, "Asking price in gold", NULL, what, row->id, 0);
		set_status(r, "");
		break;
	case DO_LET:
		question(w->ui, "Rent a week, deposit and weeks, e.g. 20 40 8", NULL, what, row->id, 0);
		set_status(r, "");
		break;
	case DO_INVEST:
		question(w->ui, "Shares to buy", "1", what, row->id, 0);
		set_status(r, "");
		break;
	case DO_OPEN:
		question(w->ui, "Kind: shop, tavern, smithy, caravan, alchemist, bank-branch", "shop", what, row->id, 0);
		set_status(r, "");
		break;
	case DO_HIRE:
		question(w->ui, "Role: clerk, artisan, guard, accountant", "clerk", what, row->id, 0);
		set_status(r, "");
		break;
	case DO_PRICE:
		question(w->ui, "Prices in percent (50 .. 200)", "100", what, row->id, 0);
		set_status(r, "");
		break;
	case DO_PAYOUT:
		question(w->ui, "Investors' share of the profit, percent", "50", what, row->id, 0);
		set_status(r, "");
		break;
	case DO_OFFER_SHARES:
		question(w->ui, "Shares and price each, e.g. 100 20", "100 20", what, row->id, 0);
		set_status(r, "");
		break;
	case DO_PAY:
		question(w->ui, "Dividend to share, gold", NULL, what, row->id, 0);
		set_status(r, "");
		break;
	case DO_CLOSE_VENTURE:
		question(w->ui, "Buy back each share at (gold)", "0", what, row->id, 0);
		set_status(r, "");
		break;
	case DO_PARK: {
		LfOnlineClient *client;
		LfSteeds *steeds;
		g_autoptr(LfSteed) steed = NULL;
		gdouble at[3];

		/* M10's wagon, where the realm knows the player stands */
		session = (LfSession *)g_weak_ref_get(&w->session);
		steeds = session != NULL ? lf_steeds_get_for_session(session) : NULL;
		steed = steeds != NULL ? lf_steeds_get(steeds, (guint)row->amount) : NULL;
		client = lf_online_estate_get_client(r->estate);
		if (steed == NULL || steed->kind != LF_STEED_KIND_WAGON) {
			set_status(r, "That wagon is not yours any more.");
			break;
		}
		if (!lf_online_client_get_server_position(client, at, NULL)) {
			set_status(r, "Enter a place first.");
			break;
		}
		g_variant_dict_insert(&dict, "wagon", "u", (guint32)steed->id);
		g_variant_dict_insert(&dict, "kind", "s", lf_enum_to_nick(LF_TYPE_WAGON_SIZE, (gint)steed->size));
		g_variant_dict_insert(&dict, "x", "d", at[0]);
		g_variant_dict_insert(&dict, "y", "d", at[1]);
		g_variant_dict_insert(&dict, "z", "d", at[2]);
		g_variant_dict_insert(&dict, "yaw", "d", steed->heading);
		ask(r, LF_ONLINE_ESTATE_ACTION_PARK_WAGON, g_variant_dict_end(&dict));
		return;
	}
	case DO_LOAD:
		if (load_cargo(r, (guint)row->amount) == 0)
			set_status(r, "That wagon carries nothing here.");
		break;
	case DO_LOOK: {
		const gchar *account = account_of(r);

		g_variant_dict_insert(&dict, "owner", "s", account != NULL ? account : "");
		g_variant_dict_insert(&dict, "wagon", "u", (guint32)row->amount);
		ask(r, LF_ONLINE_ESTATE_ACTION_OPEN_WAGON, g_variant_dict_end(&dict));
		return;
	}
	case DO_LOOK_OTHER:
		question(w->ui, "Owner and wagon, e.g. bob 1", NULL, what, NULL, 0);
		set_status(r, "");
		break;
	case DO_TAKE: {
		g_autoptr(LfSession) session = NULL;
		gint64 *key;
		guint64 id;

		/* the gaps unit: journaled by the estate service, which gives
		 * the item (or the coins) once the realm answers */
		g_variant_dict_clear(&dict);
		if (!online(r)) {
			set_status(r, "Not online.");
			return;
		}
		session = window_session(r);
		if (session != NULL)
			lf_online_estate_set_session(r->estate, session);
		id = lf_online_estate_take_cargo(r->estate, row->id, (guint)atoi(row->deed), (guint64)row->amount);
		if (id != 0) {
			key = g_new(gint64, 1);
			*key = (gint64)id;
			g_hash_table_replace(r->pending, key, GINT_TO_POINTER((gint)LF_ONLINE_ESTATE_ACTION_TAKE_CARGO));
		}
		return;
	}
	case DO_KEY:
		question(w->ui, "Give a key to (account)", NULL, what, NULL, row->amount);
		set_status(r, "");
		break;
	case DO_UNSELL:
		g_variant_dict_insert(&dict, "deed", "s", row->id);
		ask(r, LF_ONLINE_ESTATE_ACTION_CANCEL_SALE, g_variant_dict_end(&dict));
		return;
	case DO_UNLET:
	case DO_LEAVE:
		g_variant_dict_insert(&dict, "deed", "s", row->id);
		ask(r, LF_ONLINE_ESTATE_ACTION_END_LEASE, g_variant_dict_end(&dict));
		return;
	case DO_BUY:
		g_variant_dict_insert(&dict, "deed", "s", row->id);
		g_variant_dict_insert(&dict, "price", "x", row->amount);
		g_variant_dict_insert(&dict, "terms", "s", row->terms != NULL ? row->terms : "");
		ask(r, LF_ONLINE_ESTATE_ACTION_BUY, g_variant_dict_end(&dict));
		return;
	case DO_RENT:
		g_variant_dict_insert(&dict, "deed", "s", row->id);
		g_variant_dict_insert(&dict, "rent", "x", row->amount);
		g_variant_dict_insert(&dict, "terms", "s", row->terms != NULL ? row->terms : "");
		ask(r, LF_ONLINE_ESTATE_ACTION_TAKE_LEASE, g_variant_dict_end(&dict));
		return;
	case DO_APPRAISE:
	case DO_CLAIM: {
		GVariant *facts;

		session = (LfSession *)g_weak_ref_get(&w->session);
		facts = session != NULL ? lf_online_estate_building_here(session, atoi(row->deed)) : NULL;
		if (facts == NULL) {
			set_status(r, "That building is not here.");
			break;
		}
		g_variant_dict_clear(&dict);
		g_variant_dict_init(&dict, facts);
		g_variant_unref(g_variant_ref_sink(facts));
		if (what == DO_CLAIM)
			g_variant_dict_insert(&dict, "price", "x", row->amount);
		ask(r, what == DO_CLAIM ? LF_ONLINE_ESTATE_ACTION_CLAIM : LF_ONLINE_ESTATE_ACTION_APPRAISE,
		    g_variant_dict_end(&dict));
		return;
	}
	case DO_CLOSE_SHOP:
		g_variant_dict_insert(&dict, "deed", "s", row->id);
		ask(r, LF_ONLINE_ESTATE_ACTION_CLOSE_BUSINESS, g_variant_dict_end(&dict));
		return;
	case DO_FIRE:
		g_variant_dict_insert(&dict, "deed", "s", row->deed);
		g_variant_dict_insert(&dict, "name", "s", row->id);
		ask(r, LF_ONLINE_ESTATE_ACTION_FIRE, g_variant_dict_end(&dict));
		return;
	case DO_UNPARK:
		g_variant_dict_insert(&dict, "wagon", "u", (guint32)row->amount);
		ask(r, LF_ONLINE_ESTATE_ACTION_UNPARK_WAGON, g_variant_dict_end(&dict));
		return;
	case DO_FETCH:
		g_variant_dict_insert(&dict, "wagon", "u", (guint32)row->amount);
		ask(r, LF_ONLINE_ESTATE_ACTION_RETRIEVE_WAGON, g_variant_dict_end(&dict));
		return;
	case DO_NONE:
	default:
		break;
	}
	g_variant_dict_clear(&dict);
}

static void
realty_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	RealtyUi *r;

	(void)args;
	r = realty_ui(w->ui);
	if (id == CODE_CLOSE) {
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_REALTY);
		return;
	}
	if (id == CODE_PREVIOUS) {
		if (r->page > 0)
			r->page--;
	} else if (id == CODE_NEXT) {
		r->page++;
	} else if (id == CODE_REFRESH) {
		set_status(r, "Asking the realm...");
		ask_contents(r);
	} else if (id >= CODE_TOOL) {
		lf_ui_realty_window_show_tab(w->ui, (LfUiRealtyTab)(id - CODE_TOOL));
		return;
	} else {
		g_autoptr(GPtrArray) rows = rows_of(w, r);
		gboolean second;
		guint index;
		Row *row;

		second = id >= CODE_ROW_B;
		index = r->page * LF_UI_REALTY_ROWS + (guint)(id % 100);
		if (index >= rows->len)
			return;
		row = (Row *)g_ptr_array_index(rows, index);
		act(w, r, row, second ? row->do_b : row->do_a);
	}
	refresh(w);
}

/* =========================================================================
 * Refresh
 * ========================================================================= */

static gchar *
fit(
	const gchar *text,
	glong        max
){
	g_autofree gchar *head = NULL;

	if (text == NULL)
		return NULL;
	if (g_utf8_strlen(text, -1) <= max)
		return g_strdup(text);
	head = g_utf8_substring(text, 0, max - 2);
	return g_strconcat(head, "..", NULL);
}

static void
set_button(
	LfUiWindows *w,
	const gchar *name,
	const gchar *text
){
	LfUiFrame *button;

	lf_ui_win_set_shown(w, name, text != NULL);
	button = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
	if (button != NULL && text != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(button), text);
}

static void
refresh(LfUiWindows *w)
{
	g_autoptr(GPtrArray) rows = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *info = NULL;
	g_autofree gchar *status = NULL;
	RealtyUi *r;
	gint64 purse;
	guint pages;
	guint i;

	r = realty_ui(w->ui);
	rows = rows_of(w, r);
	pages = MAX(1u, (rows->len + LF_UI_REALTY_ROWS - 1) / LF_UI_REALTY_ROWS);
	r->page = MIN(r->page, pages - 1);
	title = pages > 1 ? g_strdup_printf("Realty: %s (%u/%u)", tab_names[r->tab], r->page + 1, pages)
	                  : g_strdup_printf("Realty: %s", tab_names[r->tab]);
	lf_ui_win_set_text(w, LF_UI_REALTY_WINDOW_NAME "Title", title);
	purse = r->estate != NULL ? lf_online_estate_get_purse(r->estate) : -1;
	info = purse >= 0 ? g_strdup_printf("Realm purse: %" G_GINT64_FORMAT " gold", purse)
	                  : g_strdup("Realm purse: asking...");
	lf_ui_win_set_text(w, LF_UI_REALTY_WINDOW_NAME "Info", info);

	for (i = 0; i < LF_UI_REALTY_ROWS; i++) {
		g_autofree gchar *label = g_strdup_printf(LF_UI_REALTY_WINDOW_NAME "Row%uLabel", i);
		g_autofree gchar *a = g_strdup_printf(LF_UI_REALTY_WINDOW_NAME "Row%uA", i);
		g_autofree gchar *b = g_strdup_printf(LF_UI_REALTY_WINDOW_NAME "Row%uB", i);
		guint index;
		Row *row;

		index = r->page * LF_UI_REALTY_ROWS + i;
		row = index < rows->len ? (Row *)g_ptr_array_index(rows, index) : NULL;
		lf_ui_win_set_shown(w, label, row != NULL);
		set_button(w, a, row != NULL ? row->a : NULL);
		set_button(w, b, row != NULL ? row->b : NULL);
		if (row != NULL) {
			g_autofree gchar *shown = fit(row->label, row->a != NULL ? ROW_CHARS : LINE_CHARS);

			lf_ui_win_set_text(w, label, shown);
		}
	}
	for (i = 0; i < N_TABS; i++) {
		g_autofree gchar *name = g_strdup_printf(LF_UI_REALTY_WINDOW_NAME "Tool%u", i);

		set_button(w, name, tab_names[i]);
	}
	status = fit(r->status != NULL ? r->status : (rows->len == 0 ? "Nothing to show." : ""), LINE_CHARS);
	lf_ui_win_set_text(w, LF_UI_REALTY_WINDOW_NAME "Status", status);
	lf_ui_win_set_shown(w, LF_UI_REALTY_WINDOW_NAME "Previous", r->page > 0);
	lf_ui_win_set_shown(w, LF_UI_REALTY_WINDOW_NAME "Next", r->page + 1 < pages);
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	RealtyUi *r;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	r = realty_ui(w->ui);
	r->page = 0;
	set_status(r, "Asking the realm...");
	ask_contents(r);
	refresh(w);
	lf_ui_windows_state_unref(w);
}

/* =========================================================================
 * Building
 * ========================================================================= */

static LfUiFrame *
button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *text,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gint          id,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, BUTTON_H);
	lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	lf_ui_win_on_click(frame, w, realty_action, id);
	return frame;
}

static LfUiFrame *
label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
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
	return frame;
}

static gboolean
build(
	LfUiWindows  *w,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint i;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_REALTY_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		child = lf_ui_win_make(w, "Texture", LF_UI_REALTY_WINDOW_NAME "Back", panel, &local);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.06f, 0.07f, 0.05f, 0.95f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
		child = label(w, panel, LF_UI_REALTY_WINDOW_NAME "Title", 6.0f, 5.0f, 308.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		child = label(w, panel, LF_UI_REALTY_WINDOW_NAME "Info", 6.0f, 16.0f, 308.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.8f, 0.78f, 0.7f, 1.0f);
		child = label(w, panel, LF_UI_REALTY_WINDOW_NAME "Status", 6.0f, 147.0f, 308.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.9f, 0.7f, 1.0f);
		for (i = 0; i < LF_UI_REALTY_ROWS; i++) {
			g_autofree gchar *name = g_strdup_printf(LF_UI_REALTY_WINDOW_NAME "Row%uLabel", i);
			g_autofree gchar *a = g_strdup_printf(LF_UI_REALTY_WINDOW_NAME "Row%uA", i);
			g_autofree gchar *b = g_strdup_printf(LF_UI_REALTY_WINDOW_NAME "Row%uB", i);
			gfloat y;

			y = ROW_TOP + ROW_H * (gfloat)i;
			label(w, panel, name, 6.0f, y + 1.0f, 236.0f, &local);
			button(w, panel, a, "", 246.0f, y, 34.0f, CODE_ROW_A + (gint)i, &local);
			button(w, panel, b, "", 282.0f, y, 34.0f, CODE_ROW_B + (gint)i, &local);
		}
		for (i = 0; i < N_TABS; i++) {
			g_autofree gchar *name = g_strdup_printf(LF_UI_REALTY_WINDOW_NAME "Tool%u", i);

			button(w, panel, name, tab_names[i], 4.0f + 52.0f * (gfloat)i, 162.0f, 48.0f,
			       CODE_TOOL + (gint)i, &local);
		}
		button(w, panel, LF_UI_REALTY_WINDOW_NAME "Previous", "Prev", 4.0f, 180.0f, 34.0f, CODE_PREVIOUS,
		       &local);
		button(w, panel, LF_UI_REALTY_WINDOW_NAME "Next", "Next", 40.0f, 180.0f, 34.0f, CODE_NEXT, &local);
		button(w, panel, LF_UI_REALTY_WINDOW_NAME "Refresh", "Refresh", 120.0f, 180.0f, 60.0f, CODE_REFRESH,
		       &local);
		button(w, panel, LF_UI_REALTY_WINDOW_NAME "Close", "Close", 270.0f, 180.0f, 46.0f, CODE_CLOSE, &local);
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_REALTY_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the realty window was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

/* =========================================================================
 * Entry points
 * ========================================================================= */

void
lf_ui_realty_window_set_estate(
	LfUiManager    *ui,
	LfOnlineEstate *estate
){
	RealtyUi *r;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	r = realty_ui(ui);
	if (r->estate == estate)
		return;
	if (r->estate != NULL && r->reply_id != 0)
		g_signal_handler_disconnect(r->estate, r->reply_id);
	r->reply_id = 0;
	g_clear_object(&r->estate);
	g_clear_pointer(&r->summary, g_variant_unref);
	g_clear_pointer(&r->market, g_variant_unref);
	g_hash_table_remove_all(r->prices);
	g_hash_table_remove_all(r->owners);
	g_hash_table_remove_all(r->pending);
	if (estate != NULL) {
		r->estate = (LfOnlineEstate *)g_object_ref(estate);
		r->reply_id = g_signal_connect(estate, "reply", G_CALLBACK(on_reply), ui);
	}
	if (estate == NULL && lf_ui_windows_state_peek(ui) != NULL &&
	    lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_REALTY))
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_REALTY);
}

LfOnlineEstate *
lf_ui_realty_window_get_estate(LfUiManager *ui)
{
	RealtyUi *r;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	r = (RealtyUi *)g_object_get_data(G_OBJECT(ui), REALTY_UI_KEY);
	return r != NULL ? r->estate : NULL;
}

gboolean
lf_ui_realty_window_ensure(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || !online(realty_ui(ui)))
		return FALSE;
	if (lf_ui_manager_get_frame(ui, LF_UI_REALTY_WINDOW_NAME) != NULL)
		return TRUE;
	if (!build(w, &error)) {
		g_warning("realty window: %s", error != NULL ? error->message : "not built");
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_ui_realty_window_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	if (strcmp(action, "realty") != 0)
		return FALSE;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_REALTY)) {
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_REALTY);
		return TRUE;
	}
	if (lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_REALTY))
		return TRUE;
	w = lf_ui_windows_state_peek(ui);
	session = w != NULL ? (LfSession *)g_weak_ref_get(&w->session) : NULL;
	if (session != NULL)
		lf_session_post_message(session, "The realm's holdings open while you are online.");
	return TRUE;
}

gboolean
lf_ui_realty_window_show_tab(
	LfUiManager   *ui,
	LfUiRealtyTab  tab
){
	LfUiWindows *w;
	RealtyUi *r;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_REALTY) ||
	    (guint)tab >= N_TABS)
		return FALSE;
	r = realty_ui(ui);
	r->tab = tab;
	r->page = 0;
	set_status(r, "Asking the realm...");
	ask_contents(r);
	refresh(w);
	return TRUE;
}

gboolean
lf_ui_realty_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_REALTY))
		return FALSE;
	full = g_strconcat(LF_UI_REALTY_WINDOW_NAME, part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}

gchar *
lf_ui_realty_window_get_row(
	LfUiManager *ui,
	guint        row
){
	g_autoptr(GPtrArray) rows = NULL;
	LfUiWindows *w;
	RealtyUi *r;
	guint index;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || row >= LF_UI_REALTY_ROWS || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_REALTY))
		return NULL;
	r = realty_ui(ui);
	rows = rows_of(w, r);
	index = r->page * LF_UI_REALTY_ROWS + row;
	return index < rows->len ? g_strdup(((Row *)g_ptr_array_index(rows, index))->label) : NULL;
}

gint
lf_ui_realty_window_find_row(
	LfUiManager *ui,
	const gchar *text
){
	g_autoptr(GPtrArray) rows = NULL;
	LfUiWindows *w;
	RealtyUi *r;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), -1);
	g_return_val_if_fail(text != NULL, -1);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_REALTY))
		return -1;
	r = realty_ui(ui);
	rows = rows_of(w, r);
	for (i = 0; i < rows->len; i++)
		if (strstr(((Row *)g_ptr_array_index(rows, i))->label, text) != NULL) {
			r->page = i / LF_UI_REALTY_ROWS;
			refresh(w);
			return (gint)(i % LF_UI_REALTY_ROWS);
		}
	return -1;
}

const gchar *
lf_ui_realty_window_get_status(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_REALTY))
		return NULL;
	return realty_ui(ui)->status;
}

gboolean
lf_ui_realty_window_is_waiting(LfUiManager *ui)
{
	RealtyUi *r;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	r = (RealtyUi *)g_object_get_data(G_OBJECT(ui), REALTY_UI_KEY);
	return r != NULL && g_hash_table_size(r->pending) > 0;
}

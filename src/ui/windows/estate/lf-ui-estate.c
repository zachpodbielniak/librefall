/*
 * lf-ui-estate.c - the property market, properties, business and
 *   ledger windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  One layout, four views.  Each view turns the estate
 * into rows (a label, up to two buttons and the holding they act on),
 * an information line and six tool buttons; a click re-reads the rows
 * and acts on the row's holding, so a page never acts on stale data.
 * Built on first open.  See docs/economy/windows.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "economy/lf-economy-private.h"
#include "estate/lf-estate-private.h"

#include <string.h>

#define ESTATE_UI_KEY "lf-ui-estate"

/* the characters a row label and the information line hold (the
 * classic font is about 4.6 panel pixels a character) */
#define ROW_CHARS  (50)
#define LINE_CHARS (63)

#define ROW_TOP   (28.0f)
#define ROW_H     (13.0f)
#define BUTTON_H  (10.0f)

/* the views, in the order of their kinds */
enum {
	VIEW_MARKET,
	VIEW_PROPERTIES,
	VIEW_BUSINESS,
	VIEW_LEDGER,
	N_VIEWS
};

/* click ids: view * 1000 + code */
enum {
	CODE_ROW_A = 0,
	CODE_ROW_B = 100,
	CODE_TOOL = 200,
	CODE_PREVIOUS = 300,
	CODE_NEXT,
	CODE_CLOSE,
	CODE_NAV = 400
};

/* business tabs */
enum {
	TAB_LIST,
	TAB_STAFF,
	TAB_HIRE,
	TAB_STOCK,
	TAB_ACCOUNTS,
	TAB_OPEN
};

/* ledger tabs */
enum {
	TAB_HOLDINGS,
	TAB_OFFERS,
	TAB_ENTRIES,
	TAB_ESTATE,
	TAB_BUSINESS_ENTRIES,
	TAB_INVEST_ENTRIES
};

typedef struct {
	guint  page;
	gchar *status;
	gint   tab;
	guint  selected;   /* a property or business id, 0 none */
	gint   choice;     /* the furniture kind or business kind chosen */
} View;

typedef struct {
	View   views[N_VIEWS];
} EstateUi;

/* one row of a view */
typedef struct {
	gchar *label;
	gchar *a;          /* the first button's text, NULL hidden */
	gchar *b;          /* the second's */
	guint  id;         /* the holding acted on */
	gint   data;       /* more: an offer index, a staff id, a step */
} Row;

static const gchar * const roots[N_VIEWS] = {
	LF_UI_PROPERTY_MARKET_WINDOW_NAME, LF_UI_PROPERTIES_WINDOW_NAME, LF_UI_BUSINESS_WINDOW_NAME,
	LF_UI_LEDGER_WINDOW_NAME
};

static const LfUiWindowKind kinds[N_VIEWS] = {
	LF_UI_WINDOW_KIND_PROPERTY_MARKET, LF_UI_WINDOW_KIND_PROPERTIES, LF_UI_WINDOW_KIND_BUSINESS,
	LF_UI_WINDOW_KIND_LEDGER
};

static const gchar * const nav_names[N_VIEWS] = { "Market", "Properties", "Business", "Ledger" };

static void
row_free(gpointer data)
{
	Row *row;

	row = (Row *)data;
	g_free(row->label);
	g_free(row->a);
	g_free(row->b);
	g_free(row);
}

static Row *
add_row(
	GPtrArray   *rows,
	guint        id,
	gint         data,
	const gchar *a,
	const gchar *b,
	gchar       *label
){
	Row *row;

	row = g_new0(Row, 1);
	row->label = label;
	row->a = g_strdup(a);
	row->b = g_strdup(b);
	row->id = id;
	row->data = data;
	g_ptr_array_add(rows, row);
	return row;
}

static void
estate_ui_free(gpointer data)
{
	EstateUi *e;
	guint i;

	e = (EstateUi *)data;
	for (i = 0; i < N_VIEWS; i++)
		g_free(e->views[i].status);
	g_free(e);
}

static EstateUi *
estate_ui(LfUiManager *ui)
{
	EstateUi *e;

	e = (EstateUi *)g_object_get_data(G_OBJECT(ui), ESTATE_UI_KEY);
	if (e == NULL) {
		e = g_new0(EstateUi, 1);
		g_object_set_data_full(G_OBJECT(ui), ESTATE_UI_KEY, e, estate_ui_free);
	}
	return e;
}

static void
set_status(
	View        *view,
	const gchar *text
){
	g_free(view->status);
	view->status = g_strdup(text);
}

/* the status of an action: @ok's text, or the error's */
static void
report(
	View        *view,
	gboolean     ok,
	GError      *error,
	const gchar *done
){
	set_status(view, ok ? done : (error != NULL ? error->message : "That did not work."));
}

gboolean
lf_ui_estate_is_kind(LfUiWindowKind kind)
{
	return kind == LF_UI_WINDOW_KIND_PROPERTY_MARKET || kind == LF_UI_WINDOW_KIND_PROPERTIES ||
	       kind == LF_UI_WINDOW_KIND_BUSINESS || kind == LF_UI_WINDOW_KIND_LEDGER;
}

static gint
view_of(LfUiWindowKind kind)
{
	guint i;

	for (i = 0; i < N_VIEWS; i++)
		if (kinds[i] == kind)
			return (gint)i;
	return -1;
}

/* the session's estate (a reference on @out_session) */
static LfEstate *
estate_of(
	LfUiWindows  *w,
	LfSession   **out_session
){
	LfSession *session;
	LfEstate *estate;

	session = (LfSession *)g_weak_ref_get(&w->session);
	estate = session != NULL ? lf_estate_get_for_session(session) : NULL;
	*out_session = session;
	return estate;
}

/* the names of the conditions, "" for none */
static gchar *
conditions_text(LfRegionCondition conditions)
{
	GFlagsClass *klass;
	GString *out;
	guint bit;

	out = g_string_new(NULL);
	klass = (GFlagsClass *)g_type_class_ref(LF_TYPE_REGION_CONDITION);
	for (bit = 0; bit < LF_REGION_CONDITION_COUNT; bit++)
		if (conditions & (1u << bit)) {
			GFlagsValue *value;

			value = g_flags_get_first_value(klass, 1u << bit);
			if (out->len > 0)
				g_string_append(out, ", ");
			g_string_append(out, value != NULL ? value->value_nick : "?");
		}
	g_type_class_unref(klass);
	return g_string_free(out, FALSE);
}

/* =========================================================================
 * The views
 * ========================================================================= */

static GPtrArray *
market_rows(LfEstate *estate)
{
	g_autoptr(GPtrArray) listings = NULL;
	GPtrArray *rows;
	guint i;

	rows = g_ptr_array_new_with_free_func(row_free);
	listings = lf_estate_get_listings(estate);
	for (i = 0; i < listings->len; i++) {
		LfPropertyListing *l;

		l = (LfPropertyListing *)g_ptr_array_index(listings, i);
		add_row(rows, (guint)l->building_key, l->for_rent, l->for_rent ? "Rent" : "Buy", NULL,
		        g_strdup_printf("%s (%s, q%d): %s %d", l->name, lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, l->building_type),
		                        l->quality, l->for_rent ? "rent/week" : "price", l->price));
	}
	return rows;
}

static const gchar *
state_word(const LfProperty *p)
{
	return lf_enum_to_nick(LF_TYPE_PROPERTY_STATE, p->state);
}

static GPtrArray *
properties_rows(LfEstate *estate)
{
	GPtrArray *properties;
	GPtrArray *rows;
	guint i;

	rows = g_ptr_array_new_with_free_func(row_free);
	properties = lf_estate_get_properties(estate);
	for (i = 0; i < properties->len; i++) {
		LfProperty *p;
		gchar *label;

		p = (LfProperty *)g_ptr_array_index(properties, i);
		if (p->state == LF_PROPERTY_STATE_LET)
			label = g_strdup_printf("%s, %s: let, %d/wk%s", p->name, p->town, p->rent,
			                        p->arrears > 0 ? " (late)" : "");
		else
			label = g_strdup_printf("%s, %s: %s, cond %d%s", p->name, p->town, state_word(p), p->condition,
			                        p->owed > 0 ? " (owed)" : "");
		add_row(rows, p->id, 0, "Select", p->state == LF_PROPERTY_STATE_RENTED ? "End" : "Sell", label);
	}
	return rows;
}

static GPtrArray *
business_rows(
	LfEstate *estate,
	View     *view
){
	LfBusinesses *businesses;
	LfBusiness *b;
	GPtrArray *rows;
	guint i;

	rows = g_ptr_array_new_with_free_func(row_free);
	businesses = lf_estate_get_businesses(estate);
	b = lf_businesses_get(businesses, view->selected);
	switch (view->tab) {
	case TAB_STAFF:
		for (i = 0; b != NULL && i < b->staff->len; i++) {
			LfStaffMember *m;

			m = (LfStaffMember *)g_ptr_array_index(b->staff, i);
			add_row(rows, b->id, (gint)m->id, "Fire", NULL,
			        g_strdup_printf("%s, %s, skill %d, %d/wk", m->name, lf_enum_to_nick(LF_TYPE_STAFF_ROLE, m->role),
			                        m->skill, m->wage));
		}
		break;
	case TAB_HIRE:
		if (b != NULL) {
			g_autoptr(GPtrArray) candidates = lf_businesses_get_candidates(businesses, b->id);

			for (i = 0; i < candidates->len; i++) {
				LfStaffMember *m;

				m = (LfStaffMember *)g_ptr_array_index(candidates, i);
				add_row(rows, b->id, (gint)i, "Hire", NULL,
				        g_strdup_printf("%s, %s, skill %d, asks %d/wk", m->name,
				                        lf_enum_to_nick(LF_TYPE_STAFF_ROLE, m->role), m->skill, m->wage));
			}
		}
		break;
	case TAB_STOCK:
		if (b != NULL) {
			g_auto(GStrv) sources = lf_businesses_get_stock_source_names(businesses);

			add_row(rows, b->id, 0, "-10", "+10", g_strdup_printf("Prices: %d%% of the usual", b->price_level));
			add_row(rows, b->id, 1, "-10", "+10", g_strdup_printf("Weekly restock to %d units", b->restock_target));
			for (i = 0; sources[i] != NULL; i++)
				add_row(rows, b->id, 10 + (gint)i, "+10", "+50",
				        g_strdup_printf("Stock %d (quality %d) from %s", b->stock, b->stock_quality, sources[i]));
			add_row(rows, b->id, 2, "Collect", NULL, g_strdup_printf("The till: %d gold", b->till));
			add_row(rows, b->id, 3, "Close", NULL, g_strdup("Close the business"));
		}
		break;
	case TAB_ACCOUNTS:
		if (b != NULL) {
			g_autoptr(GPtrArray) entries =
				lf_ledger_get_entries_for(lf_estate_get_ledger(estate), LF_LEDGER_ACCOUNT_BUSINESS, b->id);

			add_row(rows, b->id, 0, NULL, NULL,
			        g_strdup_printf("Last week: %d customers, %d served, %+d gold%s%s", b->last.customers,
			                        b->last.sales, b->last.profit, b->last.events[0] != '\0' ? "; " : "",
			                        b->last.events));
			for (i = 0; i < entries->len; i++) {
				LfLedgerEntry *e;

				e = (LfLedgerEntry *)g_ptr_array_index(entries, i);
				add_row(rows, b->id, 0, NULL, NULL,
				        g_strdup_printf("Day %u: %s %+d", e->minute / LF_ESTATE_MINUTES_PER_DAY, e->what, e->amount));
			}
		}
		break;
	case TAB_OPEN: {
		GPtrArray *properties;

		properties = lf_estate_get_properties(estate);
		for (i = 0; i < properties->len; i++) {
			LfProperty *p;

			p = (LfProperty *)g_ptr_array_index(properties, i);
			if (p->state == LF_PROPERTY_STATE_VACANT || p->state == LF_PROPERTY_STATE_HOME)
				add_row(rows, p->id, 0, "Open", "Kind", g_strdup_printf("%s, %s", p->name, p->town));
		}
		break;
	}
	case TAB_LIST:
	default:
		for (i = 0; i < lf_businesses_get_all(businesses)->len; i++) {
			LfBusiness *one;

			one = (LfBusiness *)g_ptr_array_index(lf_businesses_get_all(businesses), i);
			add_row(rows, one->id, 0, "Select", "Collect",
			        g_strdup_printf("%s%s (%s): till %d, last week %+d", one->id == view->selected ? "> " : "",
			                        one->name, lf_enum_to_nick(LF_TYPE_BUSINESS_KIND, one->kind), one->till,
			                        one->last.profit));
		}
		break;
	}
	return rows;
}

static GPtrArray *
ledger_rows(
	LfEstate *estate,
	View     *view
){
	LfInvestments *investments;
	GPtrArray *rows;
	guint i;

	rows = g_ptr_array_new_with_free_func(row_free);
	investments = lf_estate_get_investments(estate);
	if (view->tab == TAB_HOLDINGS) {
		GPtrArray *all;

		all = lf_investments_get_all(investments);
		for (i = 0; i < all->len; i++) {
			LfInvestment *inv;

			inv = (LfInvestment *)g_ptr_array_index(all, i);
			add_row(rows, inv->id, 0, inv->kind == LF_INVESTMENT_KIND_VENTURE ? NULL : "Withdraw", NULL,
			        g_strdup_printf("%s: worth %d (put in %d, paid %d)", inv->name, inv->value, inv->principal,
			                        inv->earned));
		}
	} else if (view->tab == TAB_OFFERS) {
		g_autoptr(GPtrArray) offers = lf_investments_get_offers_here(investments);

		for (i = 0; i < offers->len; i++) {
			LfInvestmentOffer *o;
			g_autofree gchar *small = NULL;
			g_autofree gchar *large = NULL;

			o = (LfInvestmentOffer *)g_ptr_array_index(offers, i);
			small = g_strdup_printf("%d", MAX(o->minimum, 100));
			large = g_strdup_printf("%d", MAX(o->minimum * 10, 1000));
			add_row(rows, 0, (gint)i, small, large,
			        o->kind == LF_INVESTMENT_KIND_COMPANY
			        ? g_strdup_printf("%s at %d a share", o->name, o->unit_price)
			        : g_strdup_printf("%s (%s %d, risk %d%%)", o->name,
			                          o->kind == LF_INVESTMENT_KIND_VENTURE ? "return %" : "rate", o->rate, o->risk));
		}
	} else {
		g_autoptr(GPtrArray) entries = NULL;
		GPtrArray *all;
		guint n;

		all = lf_ledger_get_entries(lf_estate_get_ledger(estate));
		entries = g_ptr_array_new();
		for (n = all->len; n > 0; n--) {
			LfLedgerEntry *e;

			e = (LfLedgerEntry *)g_ptr_array_index(all, n - 1);
			if ((view->tab == TAB_ESTATE && e->account != LF_LEDGER_ACCOUNT_ESTATE) ||
			    (view->tab == TAB_BUSINESS_ENTRIES && e->account != LF_LEDGER_ACCOUNT_BUSINESS) ||
			    (view->tab == TAB_INVEST_ENTRIES && e->account != LF_LEDGER_ACCOUNT_INVEST))
				continue;
			g_ptr_array_add(entries, e);
		}
		for (i = 0; i < entries->len; i++) {
			LfLedgerEntry *e;

			e = (LfLedgerEntry *)g_ptr_array_index(entries, i);
			add_row(rows, e->id, 0, NULL, NULL,
			        g_strdup_printf("Day %u, %s: %s %+d", e->minute / LF_ESTATE_MINUTES_PER_DAY,
			                        lf_enum_to_nick(LF_TYPE_LEDGER_ACCOUNT, e->account), e->what, e->amount));
		}
	}
	return rows;
}

static GPtrArray *
rows_of(
	LfEstate *estate,
	gint      which,
	View     *view
){
	switch (which) {
	case VIEW_MARKET:
		return market_rows(estate);
	case VIEW_PROPERTIES:
		return properties_rows(estate);
	case VIEW_BUSINESS:
		return business_rows(estate, view);
	case VIEW_LEDGER:
	default:
		return ledger_rows(estate, view);
	}
}

/* the tool buttons' texts of a view (NULL: hidden) */
static void
tools_of(
	LfEstate    *estate,
	gint         which,
	View        *view,
	const gchar *out[LF_UI_ESTATE_TOOLS]
){
	LfProperty *p;

	memset(out, 0, sizeof(const gchar *) * LF_UI_ESTATE_TOOLS);
	switch (which) {
	case VIEW_PROPERTIES:
		p = lf_estate_get_property(estate, view->selected);
		out[0] = "Home";
		out[1] = p != NULL && p->state == LF_PROPERTY_STATE_LET ? "Evict" : "Let";
		out[2] = "Repair";
		out[3] = "Pay owed";
		out[4] = "Furnish";
		out[5] = "Carry";
		break;
	case VIEW_BUSINESS:
		out[0] = "List";
		out[1] = "Staff";
		out[2] = "Hire";
		out[3] = "Stock";
		out[4] = "Accounts";
		out[5] = "New";
		break;
	case VIEW_LEDGER:
		out[0] = "Holdings";
		out[1] = "Offers";
		out[2] = "All";
		out[3] = "Estate";
		out[4] = "Business";
		out[5] = "Invest";
		break;
	case VIEW_MARKET:
	default:
		break;
	}
}

/* the title and information line of a view */
static void
texts_of(
	LfEstate    *estate,
	LfSession   *session,
	gint         which,
	View        *view,
	gchar      **title,
	gchar      **info
){
	g_autofree gchar *conditions = NULL;
	LfLocation *location;
	LfWorld *world;
	gint region;
	guint month;

	world = lf_session_get_world(session);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	region = location != NULL ? (gint)lf_location_get_region_index(location) : -1;
	month = lf_estate_now(estate) / LF_ESTATE_MINUTES_PER_DAY / LF_ESTATE_DAYS_PER_MONTH;
	switch (which) {
	case VIEW_MARKET:
		*title = g_strdup_printf("Property market of %s", location != NULL ? lf_location_get_name(location) : "nowhere");
		if (region < 0) {
			*info = g_strdup("There is no town here.");
			break;
		}
		conditions = conditions_text(lf_estate_get_conditions(estate, region, month));
		*info = g_strdup_printf("Market %d%s%s; your gold %" G_GINT64_FORMAT, lf_estate_get_index(estate, region, month) / 10,
		                        conditions[0] != '\0' ? "%, " : "%", conditions, lf_estate_funds(estate, region));
		break;
	case VIEW_PROPERTIES: {
		LfProperty *p;

		*title = g_strdup("Your properties");
		p = lf_estate_get_property(estate, view->selected);
		if (p == NULL) {
			*info = g_strdup_printf("Select a property.  Furniture to place: %s", "");
		} else {
			g_auto(GStrv) furniture = lf_estate_get_furniture_kinds();
			guint n;

			n = g_strv_length(furniture);
			if (p->state == LF_PROPERTY_STATE_LET)
				*info = g_strdup_printf("Worth %d, upkeep %d/wk; %s pays %d/wk, owes %d",
				                        lf_estate_get_property_value(estate, p), lf_estate_get_upkeep(estate, p),
				                        p->tenant, p->rent, p->arrears);
			else
				*info = g_strdup_printf("Worth %d, upkeep %d/wk, owed %d; furnish: %s (%d)",
				                        lf_estate_get_property_value(estate, p), lf_estate_get_upkeep(estate, p),
				                        p->owed, n > 0 ? furniture[(guint)view->choice % n] : "-",
				                        n > 0 ? lf_estate_get_furniture_price(furniture[(guint)view->choice % n]) : 0);
		}
		break;
	}
	case VIEW_BUSINESS: {
		LfBusiness *b;

		b = lf_businesses_get(lf_estate_get_businesses(estate), view->selected);
		*title = b != NULL ? g_strdup_printf("Business: %s", b->name) : g_strdup("Your businesses");
		if (view->tab == TAB_OPEN) {
			LfBusinessKind kind;

			kind = (LfBusinessKind)(view->choice % LF_BUSINESS_KIND_COUNT);
			*info = g_strdup_printf("Open a %s for %d gold", lf_enum_to_nick(LF_TYPE_BUSINESS_KIND, kind),
			                        lf_businesses_get_setup_cost(kind));
		} else if (b != NULL) {
			*info = g_strdup_printf("%s, reputation %d, %u staff, stock %d, till %d",
			                        lf_enum_to_nick(LF_TYPE_BUSINESS_KIND, b->kind), b->reputation, b->staff->len,
			                        b->stock, b->till);
		} else {
			*info = g_strdup("Select a business, or open one in a property of yours (New).");
		}
		break;
	}
	case VIEW_LEDGER:
	default: {
		LfLedger *ledger;

		ledger = lf_estate_get_ledger(estate);
		*title = g_strdup("Investments and ledger");
		*info = g_strdup_printf("Totals: estate %+" G_GINT64_FORMAT ", business %+" G_GINT64_FORMAT
		                        ", investments %+" G_GINT64_FORMAT,
		                        lf_ledger_get_total(ledger, LF_LEDGER_ACCOUNT_ESTATE),
		                        lf_ledger_get_total(ledger, LF_LEDGER_ACCOUNT_BUSINESS),
		                        lf_ledger_get_total(ledger, LF_LEDGER_ACCOUNT_INVEST));
		break;
	}
	}
}

/* =========================================================================
 * Refresh
 * ========================================================================= */

/* @text cut to @max characters with ".." (a new string) */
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
refresh(
	LfUiWindows *w,
	gint         which
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) rows = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *info = NULL;
	const gchar *tools[LF_UI_ESTATE_TOOLS];
	const gchar *root;
	LfEstate *estate;
	View *view;
	guint pages;
	guint row;
	guint i;

	estate = estate_of(w, &session);
	if (estate == NULL)
		return;
	view = &estate_ui(w->ui)->views[which];
	root = roots[which];
	rows = rows_of(estate, which, view);
	pages = MAX(1u, (rows->len + LF_UI_ESTATE_ROWS - 1) / LF_UI_ESTATE_ROWS);
	view->page = MIN(view->page, pages - 1);

	texts_of(estate, session, which, view, &title, &info);
	if (pages > 1) {
		gchar *paged;

		paged = g_strdup_printf("%s (%u/%u)", title, view->page + 1, pages);
		g_free(title);
		title = paged;
	}
	{
		g_autofree gchar *name = g_strconcat(root, "Title", NULL);
		g_autofree gchar *info_name = g_strconcat(root, "Info", NULL);

		g_autofree gchar *title_fit = fit(title, LINE_CHARS);
		g_autofree gchar *info_fit = fit(info, LINE_CHARS);

		lf_ui_win_set_text(w, name, title_fit);
		lf_ui_win_set_text(w, info_name, info_fit);
	}

	for (row = 0; row < LF_UI_ESTATE_ROWS; row++) {
		g_autofree gchar *label = g_strdup_printf("%sRow%uLabel", root, row);
		g_autofree gchar *a = g_strdup_printf("%sRow%uA", root, row);
		g_autofree gchar *b = g_strdup_printf("%sRow%uB", root, row);
		guint index;
		Row *r;

		index = view->page * LF_UI_ESTATE_ROWS + row;
		r = index < rows->len ? (Row *)g_ptr_array_index(rows, index) : NULL;
		lf_ui_win_set_shown(w, label, r != NULL);
		lf_ui_win_set_shown(w, a, r != NULL && r->a != NULL);
		lf_ui_win_set_shown(w, b, r != NULL && r->b != NULL);
		if (r == NULL)
			continue;
		{
			g_autofree gchar *shown = fit(r->label, r->a != NULL ? ROW_CHARS : LINE_CHARS);

			lf_ui_win_set_text(w, label, shown);
		}
		if (r->a != NULL) {
			LfUiFrame *button = lf_ui_win_get(w, a, LF_TYPE_UI_BUTTON);

			if (button != NULL)
				lf_ui_button_set_text(LF_UI_BUTTON(button), r->a);
		}
		if (r->b != NULL) {
			LfUiFrame *button = lf_ui_win_get(w, b, LF_TYPE_UI_BUTTON);

			if (button != NULL)
				lf_ui_button_set_text(LF_UI_BUTTON(button), r->b);
		}
	}

	tools_of(estate, which, view, tools);
	for (i = 0; i < LF_UI_ESTATE_TOOLS; i++) {
		g_autofree gchar *name = g_strdup_printf("%sTool%u", root, i);
		LfUiFrame *button;

		lf_ui_win_set_shown(w, name, tools[i] != NULL);
		button = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
		if (button != NULL && tools[i] != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(button), tools[i]);
	}
	{
		g_autofree gchar *status = g_strconcat(root, "Status", NULL);
		g_autofree gchar *previous = g_strconcat(root, "Previous", NULL);
		g_autofree gchar *next = g_strconcat(root, "Next", NULL);

		g_autofree gchar *status_fit = NULL;

		if (view->status == NULL)
			set_status(view, rows->len == 0 ? "Nothing to show." : "");
		status_fit = fit(view->status, LINE_CHARS);
		lf_ui_win_set_text(w, status, status_fit);
		lf_ui_win_set_shown(w, previous, view->page > 0);
		lf_ui_win_set_shown(w, next, view->page + 1 < pages);
	}
}

/* refreshes every open estate window */
static void
refresh_open(LfUiWindows *w)
{
	guint i;

	for (i = 0; i < N_VIEWS; i++)
		if (lf_ui_windows_is_open(w->ui, kinds[i]))
			refresh(w, (gint)i);
}

/* =========================================================================
 * Clicks
 * ========================================================================= */

static void
act_market(
	LfEstate *estate,
	View     *view,
	Row      *r
){
	g_autoptr(GError) error = NULL;
	guint id;

	if (r->data)
		id = lf_estate_rent(estate, (gint)r->id, &error);
	else
		id = lf_estate_buy(estate, (gint)r->id, &error);
	report(view, id != 0, error, r->data ? "Rented: see your properties." : "Bought: see your properties.");
}

static void
act_properties_row(
	LfEstate *estate,
	View     *view,
	Row      *r,
	gboolean  second
){
	g_autoptr(GError) error = NULL;
	LfProperty *p;
	gboolean ok;

	p = lf_estate_get_property(estate, r->id);
	if (p == NULL)
		return;
	if (!second) {
		view->selected = r->id;
		set_status(view, "Selected.");
		return;
	}
	if (p->state == LF_PROPERTY_STATE_RENTED) {
		ok = lf_estate_end_rent(estate, r->id, &error);
		report(view, ok, error, "The rental ended.");
	} else {
		ok = lf_estate_sell(estate, r->id, &error);
		report(view, ok, error, "Sold; the gold is in the bank.");
	}
	if (ok && view->selected == r->id)
		view->selected = 0;
}

static void
act_properties_tool(
	LfEstate *estate,
	View     *view,
	guint     tool
){
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) furniture = NULL;
	LfProperty *p;
	gboolean ok;
	guint n;

	p = lf_estate_get_property(estate, view->selected);
	if (p == NULL) {
		set_status(view, "Select a property first.");
		return;
	}
	switch (tool) {
	case 0:
		ok = lf_estate_set_home(estate, p->id, &error);
		report(view, ok, error, "You live there now.");
		break;
	case 1:
		if (p->state == LF_PROPERTY_STATE_LET) {
			ok = lf_estate_evict(estate, p->id, &error);
			report(view, ok, error, "The tenant left.");
		} else {
			ok = lf_estate_let(estate, p->id, &error);
			report(view, ok, error, "A tenant moved in.");
		}
		break;
	case 2:
		ok = lf_estate_repair(estate, p->id, &error);
		report(view, ok, error, "Repaired.");
		break;
	case 3:
		ok = lf_estate_pay_owed(estate, p->id, &error);
		report(view, ok, error, "Paid.");
		break;
	case 4:
		/* inside the property: place the chosen piece; the next click
		 * chooses the next kind */
		furniture = lf_estate_get_furniture_kinds();
		n = g_strv_length(furniture);
		if (n == 0)
			break;
		ok = lf_estate_place_furniture_here(estate, furniture[(guint)view->choice % n], &error) != 0;
		report(view, ok, error, "Placed.");
		view->choice = (view->choice + 1) % (gint)n;
		break;
	case 5:
	default:
		/* the move mode: picks up the piece the player aims at (set down
		 * with the furniture-move key or this button again); chests
		 * are opened by activating them in the world */
		ok = lf_estate_carry_furniture(estate, &error);
		report(view, ok, error, lf_estate_get_held_furniture(estate) != 0
		       ? "Carrying it: walk, then press the furniture key or Carry again to set it down."
		       : "Set down.");
		break;
	}
}

static void
act_business_row(
	LfEstate *estate,
	View     *view,
	Row      *r,
	gboolean  second
){
	g_autoptr(GError) error = NULL;
	LfBusinesses *businesses;
	LfBusiness *b;
	gboolean ok;

	businesses = lf_estate_get_businesses(estate);
	switch (view->tab) {
	case TAB_STAFF:
		ok = lf_businesses_fire(businesses, r->id, (guint)r->data, &error);
		report(view, ok, error, "They left.");
		return;
	case TAB_HIRE:
		ok = lf_businesses_hire(businesses, r->id, (guint)r->data, &error) != 0;
		report(view, ok, error, "Hired.");
		return;
	case TAB_STOCK:
		b = lf_businesses_get(businesses, r->id);
		if (b == NULL)
			return;
		if (r->data == 0) {
			lf_businesses_set_price_level(businesses, b->id, b->price_level + (second ? 10 : -10));
			set_status(view, "Prices set.");
		} else if (r->data == 1) {
			lf_businesses_set_restock_target(businesses, b->id, b->restock_target + (second ? 10 : -10));
			set_status(view, "Restock set.");
		} else if (r->data == 2) {
			gint till = lf_businesses_collect(businesses, b->id);
			g_autofree gchar *text = g_strdup_printf("%d gold went to the bank.", till);

			set_status(view, text);
		} else if (r->data == 3) {
			ok = lf_businesses_close(businesses, b->id, &error);
			report(view, ok, error, "Closed.");
			if (ok) {
				view->selected = 0;
				view->tab = TAB_LIST;
			}
		} else {
			g_auto(GStrv) sources = lf_businesses_get_stock_source_names(businesses);
			guint index;

			index = (guint)(r->data - 10);
			if (index < g_strv_length(sources)) {
				ok = lf_businesses_restock(businesses, b->id, sources[index], second ? 50 : 10, &error) > 0;
				report(view, ok, error, "Stocked.");
			}
		}
		return;
	case TAB_OPEN:
		if (second) {
			view->choice = (view->choice + 1) % LF_BUSINESS_KIND_COUNT;
			set_status(view, "");
			return;
		}
		{
			guint id;

			id = lf_businesses_open(businesses, r->id, (LfBusinessKind)(view->choice % LF_BUSINESS_KIND_COUNT), NULL,
			                        &error);
			report(view, id != 0, error, "Opened.");
			if (id != 0) {
				view->selected = id;
				view->tab = TAB_STAFF;
			}
		}
		return;
	case TAB_ACCOUNTS:
		return;
	case TAB_LIST:
	default:
		if (second) {
			gint till = lf_businesses_collect(businesses, r->id);
			g_autofree gchar *text = g_strdup_printf("%d gold went to the bank.", till);

			set_status(view, text);
		} else {
			view->selected = r->id;
			set_status(view, "Selected.");
		}
		return;
	}
}

static void
act_ledger_row(
	LfEstate *estate,
	View     *view,
	Row      *r,
	gboolean  second
){
	g_autoptr(GError) error = NULL;
	LfInvestments *investments;

	investments = lf_estate_get_investments(estate);
	if (view->tab == TAB_HOLDINGS) {
		gint paid;

		paid = lf_investments_withdraw(investments, r->id, &error);
		if (paid >= 0) {
			g_autofree gchar *text = g_strdup_printf("%d gold went to the bank.", paid);

			set_status(view, text);
		} else {
			report(view, FALSE, error, NULL);
		}
	} else if (view->tab == TAB_OFFERS) {
		g_autoptr(GPtrArray) offers = lf_investments_get_offers_here(investments);
		LfInvestmentOffer *o;
		gint amount;

		if ((guint)r->data >= offers->len)
			return;
		o = (LfInvestmentOffer *)g_ptr_array_index(offers, (guint)r->data);
		amount = second ? MAX(o->minimum * 10, 1000) : MAX(o->minimum, 100);
		report(view, lf_investments_invest(investments, o, amount, &error) != 0, error, "Invested.");
	}
}

static void
estate_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	LfEstate *estate;
	View *view;
	gint which;
	gint code;

	(void)args;
	which = id / 1000;
	code = id % 1000;
	if (which < 0 || which >= N_VIEWS)
		return;
	estate = estate_of(w, &session);
	if (estate == NULL)
		return;
	view = &estate_ui(w->ui)->views[which];

	/* --- paging, closing, the other windows --- */
	if (code == CODE_PREVIOUS) {
		if (view->page > 0)
			view->page--;
	} else if (code == CODE_NEXT) {
		view->page++;
	} else if (code == CODE_CLOSE) {
		lf_ui_windows_close(w->ui, kinds[which]);
		return;
	} else if (code >= CODE_NAV) {
		gint to;

		to = code - CODE_NAV;
		if (to >= 0 && to < N_VIEWS && to != which) {
			lf_ui_windows_close(w->ui, kinds[which]);
			lf_ui_windows_open(w->ui, kinds[to]);
		}
		return;
	} else if (code >= CODE_TOOL) {
		guint tool;

		tool = (guint)(code - CODE_TOOL);
		set_status(view, NULL);
		if (which == VIEW_PROPERTIES) {
			act_properties_tool(estate, view, tool);
		} else if (which == VIEW_BUSINESS || which == VIEW_LEDGER) {
			view->tab = (gint)tool;
			view->page = 0;
		}
	} else {
		g_autoptr(GPtrArray) rows = rows_of(estate, which, view);
		gboolean second;
		guint index;

		second = code >= CODE_ROW_B;
		index = view->page * LF_UI_ESTATE_ROWS + (guint)(code % 100);
		if (index >= rows->len)
			return;
		set_status(view, NULL);
		switch (which) {
		case VIEW_MARKET:
			act_market(estate, view, (Row *)g_ptr_array_index(rows, index));
			break;
		case VIEW_PROPERTIES:
			act_properties_row(estate, view, (Row *)g_ptr_array_index(rows, index), second);
			break;
		case VIEW_BUSINESS:
			act_business_row(estate, view, (Row *)g_ptr_array_index(rows, index), second);
			break;
		case VIEW_LEDGER:
		default:
			act_ledger_row(estate, view, (Row *)g_ptr_array_index(rows, index), second);
			break;
		}
	}
	refresh_open(w);
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	const gchar *name;
	guint i;

	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	name = lf_ui_frame_get_name(frame);
	for (i = 0; i < N_VIEWS; i++)
		if (g_strcmp0(name, roots[i]) == 0) {
			View *view;

			view = &estate_ui(w->ui)->views[i];
			view->page = 0;
			set_status(view, NULL);
			refresh(w, (gint)i);
		}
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
	lf_ui_win_on_click(frame, w, estate_action, id);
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

/* one window of the layout */
static gboolean
build_one(
	LfUiWindows  *w,
	gint          which,
	GError      **error
){
	static const gfloat nav_x[N_VIEWS] = { 76.0f, 128.0f, 180.0f, 232.0f };
	const gchar *root_name;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint row;
	guint i;
	gint base;

	root_name = roots[which];
	base = which * 1000;
	panel = NULL;
	root = lf_ui_win_make_root(w, root_name, 0.5f, &panel, error);
	if (root == NULL || panel == NULL)
		return FALSE;
	{
		g_autofree gchar *name = g_strconcat(root_name, "Back", NULL);

		child = lf_ui_win_make(w, "Texture", name, panel, error);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.08f, 0.07f, 0.05f, 0.95f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
	}
	{
		g_autofree gchar *title = g_strconcat(root_name, "Title", NULL);
		g_autofree gchar *info = g_strconcat(root_name, "Info", NULL);
		g_autofree gchar *status = g_strconcat(root_name, "Status", NULL);

		child = label(w, panel, title, 6.0f, 5.0f, 308.0f, error);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		child = label(w, panel, info, 6.0f, 16.0f, 308.0f, error);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.8f, 0.78f, 0.7f, 1.0f);
		child = label(w, panel, status, 6.0f, 159.0f, 308.0f, error);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.9f, 0.7f, 1.0f);
	}
	for (row = 0; row < LF_UI_ESTATE_ROWS; row++) {
		g_autofree gchar *label_name = g_strdup_printf("%sRow%uLabel", root_name, row);
		g_autofree gchar *a = g_strdup_printf("%sRow%uA", root_name, row);
		g_autofree gchar *b = g_strdup_printf("%sRow%uB", root_name, row);
		gfloat y;

		y = ROW_TOP + ROW_H * (gfloat)row;
		label(w, panel, label_name, 6.0f, y + 1.0f, 236.0f, error);
		button(w, panel, a, "", 246.0f, y, 34.0f, base + CODE_ROW_A + (gint)row, error);
		button(w, panel, b, "", 282.0f, y, 34.0f, base + CODE_ROW_B + (gint)row, error);
	}
	for (i = 0; i < LF_UI_ESTATE_TOOLS; i++) {
		g_autofree gchar *name = g_strdup_printf("%sTool%u", root_name, i);

		button(w, panel, name, "", 4.0f + 52.0f * (gfloat)i, 170.0f, 48.0f, base + CODE_TOOL + (gint)i, error);
	}
	{
		g_autofree gchar *previous = g_strconcat(root_name, "Previous", NULL);
		g_autofree gchar *next = g_strconcat(root_name, "Next", NULL);
		g_autofree gchar *close = g_strconcat(root_name, "Close", NULL);

		button(w, panel, previous, "Prev", 4.0f, 184.0f, 34.0f, base + CODE_PREVIOUS, error);
		button(w, panel, next, "Next", 40.0f, 184.0f, 34.0f, base + CODE_NEXT, error);
		button(w, panel, close, "Close", 284.0f, 184.0f, 32.0f, base + CODE_CLOSE, error);
	}
	for (i = 0; i < N_VIEWS; i++) {
		g_autofree gchar *name = g_strconcat(root_name, nav_names[i], NULL);

		child = button(w, panel, name, nav_names[i], nav_x[i], 184.0f, 50.0f, base + CODE_NAV + (gint)i, error);
		if (child != NULL && (gint)i == which)
			lf_ui_frame_hide(child);
	}
	if (error != NULL && *error != NULL)
		return FALSE;
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

gboolean
lf_ui_estate_ensure(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL)
		return FALSE;
	if (lf_ui_manager_get_frame(ui, roots[0]) != NULL)
		return TRUE;
	for (i = 0; i < N_VIEWS; i++)
		if (!build_one(w, (gint)i, &error)) {
			guint j;

			/* a part failed: nothing half built stays */
			for (j = 0; j <= i; j++) {
				LfUiFrame *root;

				root = lf_ui_manager_get_frame(ui, roots[j]);
				if (root != NULL)
					lf_ui_manager_destroy_frame(ui, root);
			}
			g_warning("estate windows: %s", error != NULL ? error->message : "not built");
			return FALSE;
		}
	estate_ui(ui);
	return TRUE;
}

/* =========================================================================
 * Entry points
 * ========================================================================= */

gboolean
lf_ui_estate_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	LfEstate *estate;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	if (strcmp(action, "estate") != 0)
		return FALSE;
	w = lf_ui_windows_state_peek(ui);
	if (w == NULL)
		return TRUE;
	for (i = 0; i < N_VIEWS; i++)
		if (lf_ui_windows_is_open(ui, kinds[i])) {
			lf_ui_windows_close(ui, kinds[i]);
			return TRUE;
		}
	estate = estate_of(w, &session);
	if (estate == NULL)
		return TRUE;
	if (!lf_estate_is_enabled(estate) && !lf_businesses_is_enabled(lf_estate_get_businesses(estate)) &&
	    !lf_investments_is_enabled(lf_estate_get_investments(estate))) {
		lf_session_post_message(session, "Holdings are off (estate.enabled, business.enabled, invest.enabled).");
		return TRUE;
	}
	lf_ui_windows_open(ui, lf_estate_is_enabled(estate) ? LF_UI_WINDOW_KIND_PROPERTIES : LF_UI_WINDOW_KIND_LEDGER);
	return TRUE;
}

gchar *
lf_ui_estate_get_row(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           row
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) rows = NULL;
	LfUiWindows *w;
	LfEstate *estate;
	View *view;
	guint index;
	gint which;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	which = view_of(kind);
	w = lf_ui_windows_state_peek(ui);
	if (which < 0 || w == NULL || row >= LF_UI_ESTATE_ROWS || !lf_ui_windows_is_open(ui, kind))
		return NULL;
	estate = estate_of(w, &session);
	if (estate == NULL)
		return NULL;
	view = &estate_ui(ui)->views[which];
	rows = rows_of(estate, which, view);
	index = view->page * LF_UI_ESTATE_ROWS + row;
	if (index >= rows->len)
		return NULL;
	return g_strdup(((Row *)g_ptr_array_index(rows, index))->label);
}

const gchar *
lf_ui_estate_get_status(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	gint which;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	which = view_of(kind);
	if (which < 0 || !lf_ui_windows_is_open(ui, kind))
		return NULL;
	return estate_ui(ui)->views[which].status;
}

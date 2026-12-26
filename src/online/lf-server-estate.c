/*
 * lf-server-estate.c - online real estate, player businesses, investments
 * between players and the wagon warden on the realm server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.3.  Who owns what:
 *
 *   coins       LrgMmoMarket "coins" balances (the realm purse, shared
 *               with U18.1's market)
 *   deeds       LrgMmoHoldings deeds "b<X>-<Y>-<KEY>", their sales and
 *               leases; ventures "v<deed>" are a business's shares
 *   businesses  "librefall/business/<deed>" records (format 4, section
 *               "business" v1), listed in the realm's "estate" section
 *   wagons      the "librefall/warden" record (section "wagons" v2: v1
 *               plus each wagon's cargo, the last takes from it and the
 *               last cargo handed back to each account; the M18
 *               integration moved the cargo onto the server)
 *   inboxes     each account's "estate" section: what it earned while
 *               away, told and emptied at its next log-in
 *
 * Every coin movement is one LrgMmoHoldings or LrgMmoMarket transaction
 * with a durable operation id: requests derive it from the account and
 * the client's intent, the sweep from the deed and the week.  A crash
 * between a business week's payment and its record therefore repeats
 * the week at the next start without paying twice (the simulation is a
 * pure function of the record and the week), and a client that lost an
 * answer retries with the same intent and learns what happened.  The
 * inbox notes are written after the coins moved: a crash may lose a note,
 * never a coin.
 */

#include "librefall.h"
#include <libregnum.h>
#include "estate/lf-estate-private.h"
#include "online/lf-server-world-private.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* the estate's work runs at most this often (seconds of its clock) */
#define SWEEP_SECONDS (5)

/* a business catches up at most a year of weeks per sweep */
#define CATCH_UP_WEEKS (52)

/* weeks without paying its losses before a business closes */
#define DEBT_WEEKS (3)

/* entries in an account's inbox; older ones fold into "earned" */
#define INBOX_LIMIT (64)

/* list entries in one reply (a reply is at most 256 KiB) */
#define REPLY_LIMIT (200)

/* wagons in the warden's care across the realm, keys per wagon */
#define REALM_WAGONS (1024)
#define WAGON_KEYS   (8)

/* items one wagon holds in the warden's care, takes remembered per
 * wagon (a retried take is answered again) */
#define WAGON_CARGO  (64)
/* the gaps unit: the most coins one gold entry of a wagon holds */
#define WAGON_GOLD      (G_GINT64_CONSTANT(1000000000))
#define WAGON_TAKEN  (16)

/* rent periods of an offer, in estate weeks */
#define LEASE_WEEKS_MAX (4)

/* sales stand at most this many days */
#define SALE_DAYS_MAX (30)

/* the room objects of wagons: high ids no scene load id reaches */
#define WAGON_OBJECT_BASE (0x57000000u)

/* the gaps unit (G2): the room objects of a business's staff, the i-th
 * hire's is STAFF_OBJECT_BASE + i (one business per building) */
#define STAFF_OBJECT_BASE (0x53000000u)
#define STAFF_OBJECTS_MAX (64u)

/* what lf_estate_market_hash() rolls for the online businesses */
#define ROLL_ID     (0x4800u)
#define ROLL_HIRE   (0x4810u)

/* ------------------------------------------------------------------ */
/* The authority                                                      */

G_DEFINE_INTERFACE(LfServerEstateAuthority, lf_server_estate_authority, G_TYPE_OBJECT)

static void
lf_server_estate_authority_default_init(LfServerEstateAuthorityInterface *iface)
{
	(void)iface;
}

gboolean
lf_server_estate_authority_verify_building(
	LfServerEstateAuthority  *self,
	const gchar              *account,
	LfServerBuilding         *building,
	GError                  **error
){
	LfServerEstateAuthorityInterface *iface;

	g_return_val_if_fail(LF_IS_SERVER_ESTATE_AUTHORITY(self), FALSE);
	g_return_val_if_fail(building != NULL, FALSE);

	iface = LF_SERVER_ESTATE_AUTHORITY_GET_IFACE(self);
	if (iface->verify_building == NULL)
		return TRUE;
	return iface->verify_building(self, account, building, error);
}

struct _LfServerEstateRules {
	GObject parent_instance;
};

static void lf_server_estate_rules_authority_init(LfServerEstateAuthorityInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfServerEstateRules, lf_server_estate_rules, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_SERVER_ESTATE_AUTHORITY, lf_server_estate_rules_authority_init))

/* the structural checks: everything in range, a building the market sells */
static gboolean
rules_verify_building(
	LfServerEstateAuthority  *authority,
	const gchar              *account,
	LfServerBuilding         *b,
	GError                  **error
){
	(void)authority;
	(void)account;
	if (b->map_x < 0 || b->map_x >= 1000 || b->map_y < 0 || b->map_y >= 500 ||
	    b->building_key < 0 || b->building_key > 0xffffff || b->quality < 1 || b->quality > 20 ||
	    b->region < 0 || b->region >= LF_REGION_COUNT || b->building_type < 0 ||
	    b->building_type > LF_BUILDING_TYPE_SPECIAL4 || b->town_type < 0 ||
	    b->town_type > LF_LOCATION_TYPE_HOME_YOUR_SHIPS ||
	    (b->name != NULL && (strlen(b->name) > 64 || !g_utf8_validate(b->name, -1, NULL)))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "that is not a building of this world");
		return FALSE;
	}
	if (lf_estate_market_get_base_value((LfBuildingType)b->building_type, b->quality,
	                                    (LfLocationType)b->town_type) <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "that building is never for sale");
		return FALSE;
	}
	return TRUE;
}

static void
lf_server_estate_rules_authority_init(LfServerEstateAuthorityInterface *iface)
{
	iface->verify_building = rules_verify_building;
}

static void
lf_server_estate_rules_class_init(LfServerEstateRulesClass *klass)
{
	(void)klass;
}

static void
lf_server_estate_rules_init(LfServerEstateRules *self)
{
	(void)self;
}

LfServerEstateRules *
lf_server_estate_rules_new(void)
{
	return (LfServerEstateRules *)g_object_new(LF_TYPE_SERVER_ESTATE_RULES, NULL);
}

/* ------------------------------------------------------------------ */
/* Records                                                            */

typedef struct {
	gchar          *deed;
	gchar          *owner;
	gchar          *name;
	LfBusinessKind  kind;
	gint            region;
	gint            town_type;
	gint            price_level;
	gint            stock;
	gint            stock_quality;
	gint            restock_target;
	gint            reputation;
	guint           rival_weeks;
	guint           debt_weeks;
	guint           weeks;
	guint64         week;        /* the next week to run */
	gint            upkeep;      /* a week's upkeep of its building */
	GPtrArray      *staff;       /* LfStaffMember* */
	guint           payout;      /* percent of a week's profit to the shareholders */
	gint64          earned;
	gboolean        open;
	LfBusinessWeek  last;
} Business;

typedef struct {
	gchar     *id;
	gchar     *owner;
	gchar     *owner_name;
	guint32    wagon;
	gchar     *kind;
	gchar     *room;
	gdouble    pos[3];
	gdouble    yaw;
	gint64     parked;
	GPtrArray *keys;           /* gchar* accounts */
	gboolean   towed;
	gint64     fee;
	guint32    object;         /* its room object id */
	gchar     *published;      /* the room it is shown in, or NULL */
	GPtrArray *cargo;          /* Cargo*: what the realm holds in it */
	GPtrArray *taken;          /* Cargo*: the last takes (intent, taker) */
	guint64    next_cargo;
} Wagon;

/* one item in a wagon, or one taken from it: the item authority's
 * market item, the intent that loaded (or took) it, who took it */
typedef struct {
	guint64       id;
	gchar        *intent;
	gchar        *taker;
	LfMarketItem *item;         /* NULL for coins (the gaps unit) */
	gint64        gold;         /* the coins of a gold entry */
} Cargo;

struct _LfServerEstate {
	GObject                  parent_instance;
	LfServer                *server;       /* borrowed: the server owns us */
	LfServerStore           *store;        /* borrowed from the server */
	LfServerConfig          *config;       /* borrowed from the server */
	LrgMmoHoldings          *holdings;
	LrgMmoMarket            *market;
	LfEstate                *model;        /* detached: prices and the demand model */
	LfServerEstateAuthority *authority;
	gint64                   clock;
	gint64                   last_sweep;
	guint64                  sweeps;
	GHashTable              *businesses;   /* deed -> Business* (open ones) */
	GPtrArray               *wagons;       /* Wagon* */
	guint64                  next_wagon;
	GHashTable              *returned;     /* account -> GVariant: its last cargo handed back */
	GHashTable              *staff_shown;  /* G2: room -> StaffShown* */
	gulong                   joined;
};

G_DEFINE_FINAL_TYPE(LfServerEstate, lf_server_estate, G_TYPE_OBJECT)

static void
business_free(gpointer data)
{
	Business *b;

	b = (Business *)data;
	g_free(b->deed);
	g_free(b->owner);
	g_free(b->name);
	g_ptr_array_unref(b->staff);
	g_free(b);
}

static void
cargo_free(gpointer data)
{
	Cargo *c;

	c = (Cargo *)data;
	g_free(c->intent);
	g_free(c->taker);
	g_clear_pointer(&c->item, lf_market_item_unref);
	g_free(c);
}

static Cargo *
cargo_new(
	guint64       id,
	const gchar  *intent,
	const gchar  *taker,
	LfMarketItem *item
){
	Cargo *c;

	c = g_new0(Cargo, 1);
	c->id = id;
	c->intent = g_strdup(intent != NULL ? intent : "");
	c->taker = g_strdup(taker != NULL ? taker : "");
	c->item = item != NULL ? lf_market_item_ref(item) : NULL;
	return c;
}

/* the gaps unit: coins in a wagon, held as their own cargo entry */
static Cargo *
cargo_new_gold(
	guint64      id,
	const gchar *intent,
	const gchar *taker,
	gint64       gold
){
	Cargo *c;

	c = cargo_new(id, intent, taker, NULL);
	c->gold = gold;
	return c;
}

static void
wagon_free(gpointer data)
{
	Wagon *w;

	w = (Wagon *)data;
	g_ptr_array_unref(w->cargo);
	g_ptr_array_unref(w->taken);
	g_free(w->id);
	g_free(w->owner);
	g_free(w->owner_name);
	g_free(w->kind);
	g_free(w->room);
	g_ptr_array_unref(w->keys);
	g_free(w->published);
	g_free(w);
}

/* ------------------------------------------------------------------ */
/* Helpers                                                            */

/* the status a refused holdings or market call maps to */
static LfOnlineEstateStatus
status_from_error(const GError *error)
{
	if (error == NULL)
		return LF_ONLINE_ESTATE_STATUS_FAILED;
	if (error->domain == G_IO_ERROR) {
		switch (error->code) {
		case G_IO_ERROR_NO_SPACE:
			return LF_ONLINE_ESTATE_STATUS_NO_FUNDS;
		case G_IO_ERROR_PERMISSION_DENIED:
			return LF_ONLINE_ESTATE_STATUS_REFUSED;
		case G_IO_ERROR_NOT_FOUND:
			return LF_ONLINE_ESTATE_STATUS_NOT_FOUND;
		case G_IO_ERROR_EXISTS:
			return LF_ONLINE_ESTATE_STATUS_EXISTS;
		case G_IO_ERROR_WRONG_ETAG:
			return LF_ONLINE_ESTATE_STATUS_CONFLICT;
		case G_IO_ERROR_INVALID_ARGUMENT:
		case G_IO_ERROR_INVALID_DATA:
			return LF_ONLINE_ESTATE_STATUS_INVALID;
		default:
			return LF_ONLINE_ESTATE_STATUS_FAILED;
		}
	}
	if (error->domain == LF_ERROR) {
		switch (error->code) {
		case LF_ERROR_NOT_FOUND:
			return LF_ONLINE_ESTATE_STATUS_NOT_FOUND;
		case LF_ERROR_NOT_ALLOWED:
			return LF_ONLINE_ESTATE_STATUS_REFUSED;
		case LF_ERROR_INVALID_DATA:
			return LF_ONLINE_ESTATE_STATUS_INVALID;
		default:
			return LF_ONLINE_ESTATE_STATUS_FAILED;
		}
	}
	return LF_ONLINE_ESTATE_STATUS_FAILED;
}

/* a durable operation id for @account's @intent of @action */
static gchar *
operation_id(
	const gchar *kind,
	const gchar *account,
	const gchar *intent
){
	g_autofree gchar *text = NULL;
	g_autofree gchar *digest = NULL;

	text = g_strdup_printf("%s\n%s\n%s", kind, account, intent);
	digest = g_compute_checksum_for_string(G_CHECKSUM_SHA256, text, -1);
	/* "e" and 40 hex digits: within the 64 bytes of an operation id */
	return g_strdup_printf("e%.40s", digest);
}

/* the client's intent: 1 to 48 letters, digits, '-' or '_' */
static gboolean
intent_ok(const gchar *intent)
{
	gsize i;
	gsize len;

	if (intent == NULL)
		return FALSE;
	len = strlen(intent);
	if (len == 0 || len > 48)
		return FALSE;
	for (i = 0; i < len; i++)
		if (!g_ascii_isalnum(intent[i]) && intent[i] != '-' && intent[i] != '_')
			return FALSE;
	return TRUE;
}

/* a valid deed id from the arguments */
static const gchar *
arg_deed(GVariant *args)
{
	const gchar *deed;

	if (!g_variant_lookup(args, "deed", "&s", &deed) || !lf_online_account_is_valid(deed))
		return NULL;
	return deed;
}

gint64
lf_server_estate_get_time(LfServerEstate *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ESTATE(self), 0);
	return self->clock > 0 ? self->clock : g_get_real_time() / G_USEC_PER_SEC;
}

static gint64
week_seconds(LfServerEstate *self)
{
	return (gint64)MAX(lf_server_config_get_estate_week_seconds(self->config), 60u);
}

guint64
lf_server_estate_get_week(LfServerEstate *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ESTATE(self), 0);
	return (guint64)(lf_server_estate_get_time(self) / week_seconds(self));
}

/* the classic-style month the price model takes: four estate weeks */
static guint
estate_month(LfServerEstate *self)
{
	return (guint)(lf_server_estate_get_week(self) / 4);
}

/* a stable 32-bit id for the demand model's rolls */
static guint
deed_number(const gchar *deed)
{
	return (guint)(g_str_hash(deed) & 0x7fffffffu) | 1u;
}

/* ------------------------------------------------------------------ */
/* Inboxes                                                            */

/* tells @account that it earned or paid @amount: a notice when it is
 * online, else a line in its inbox, told at its next log-in */
static void
inbox_note(
	LfServerEstate *self,
	const gchar    *account,
	const gchar    *what,
	gint64          amount
){
	g_autoptr(GVariant) section = NULL;
	g_autoptr(GVariant) inbox = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder entries;
	GVariantDict dict;
	GVariantIter iter;
	const gchar *text;
	gint64 value;
	gint64 earned;
	gsize n;
	gsize skip;

	if (account == NULL || what == NULL || g_str_has_prefix(account, "realm-"))
		return;
	/* online: told at once */
	if (lf_server_get_player_display_name(self->server, account) != NULL) {
		g_autofree gchar *text = NULL;

		text = amount != 0 ? g_strdup_printf("%s: %+" G_GINT64_FORMAT " gold.", what, amount)
		                   : g_strdup_printf("%s.", what);
		lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_NOTICE,
		                  g_variant_new("(us)", (guint32)LF_ONLINE_NOTICE_INFO, text));
		return;
	}
	section = lf_server_store_load_account_section(self->store, account, "estate", &error);
	if (section == NULL) {
		/* an account that never logged in has no record to tell */
		g_debug("estate: no inbox for %s: %s", account, error->message);
		return;
	}
	g_variant_dict_init(&dict, section);
	if (!g_variant_dict_lookup(&dict, "earned", "x", &earned))
		earned = 0;
	inbox = g_variant_dict_lookup_value(&dict, "inbox", G_VARIANT_TYPE("a(sx)"));
	g_variant_builder_init(&entries, G_VARIANT_TYPE("a(sx)"));
	n = inbox != NULL ? g_variant_n_children(inbox) : 0;
	skip = n + 1 > INBOX_LIMIT ? n + 1 - INBOX_LIMIT : 0;
	if (inbox != NULL) {
		g_variant_iter_init(&iter, inbox);
		while (g_variant_iter_next(&iter, "(&sx)", &text, &value)) {
			if (skip > 0) {
				skip--;
				continue;
			}
			g_variant_builder_add(&entries, "(sx)", text, value);
		}
	}
	g_variant_builder_add(&entries, "(sx)", what, amount);
	g_variant_dict_insert_value(&dict, "inbox", g_variant_builder_end(&entries));
	g_variant_dict_insert(&dict, "earned", "x", earned + amount);
	if (!lf_server_store_save_account_section(self->store, account, "estate",
	                                          g_variant_dict_end(&dict), &error))
		g_warning("estate: inbox of %s: %s", account, error->message);
}

/* LfServer::player-joined: what the player earned while away */
static void
on_player_joined(
	LfServer    *server,
	const gchar *account,
	const gchar *display_name,
	gpointer     user_data
){
	LfServerEstate *self;
	g_autoptr(GVariant) section = NULL;
	g_autoptr(GVariant) inbox = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GString) text = NULL;
	GVariantDict dict;
	GVariantIter iter;
	const gchar *what;
	gint64 amount;
	gint64 total;
	guint shown;

	(void)display_name;
	self = LF_SERVER_ESTATE(user_data);
	if (lf_server_is_player_guest(server, account))
		return;
	section = lf_server_store_load_account_section(self->store, account, "estate", &error);
	if (section == NULL)
		return;
	inbox = g_variant_lookup_value(section, "inbox", G_VARIANT_TYPE("a(sx)"));
	if (inbox == NULL || g_variant_n_children(inbox) == 0)
		return;

	text = g_string_new("While you were away:");
	total = 0;
	shown = 0;
	g_variant_iter_init(&iter, inbox);
	while (g_variant_iter_next(&iter, "(&sx)", &what, &amount)) {
		total += amount;
		if (shown++ < 6)
			g_string_append_printf(text, " %s %" G_GINT64_FORMAT ";", what, amount);
	}
	if (shown > 6)
		g_string_append_printf(text, " and %u more;", shown - 6);
	g_string_append_printf(text, " in all %" G_GINT64_FORMAT " gold.", total);
	if (text->len > LF_ONLINE_MAX_TEXT)
		g_string_truncate(text, LF_ONLINE_MAX_TEXT);
	lf_server_send_to(server, account, LF_ONLINE_OPCODE_NOTICE,
	                  g_variant_new("(us)", (guint32)LF_ONLINE_NOTICE_INFO, text->str));

	/* told: the inbox empties, the lifetime total stays */
	g_variant_dict_init(&dict, section);
	g_variant_dict_insert_value(&dict, "inbox", g_variant_new_array(G_VARIANT_TYPE("(sx)"), NULL, 0));
	if (!lf_server_store_save_account_section(self->store, account, "estate",
	                                          g_variant_dict_end(&dict), &error))
		g_warning("estate: inbox of %s: %s", account, error->message);
}

/* ------------------------------------------------------------------ */
/* Deeds                                                              */

/* a deed's building facts, from its metadata; @out->name is owned by
 * the caller (building_clear()) */
static gboolean
deed_facts(
	GVariant         *deed,
	LfServerBuilding *out
){
	g_autoptr(GVariant) bytes = NULL;
	g_autoptr(GVariant) facts = NULL;

	memset(out, 0, sizeof(*out));
	bytes = g_variant_lookup_value(deed, "metadata", G_VARIANT_TYPE_BYTESTRING);
	if (bytes == NULL)
		return FALSE;
	facts = g_variant_ref_sink(g_variant_new_from_data(G_VARIANT_TYPE("(iiiiiiis)"),
		g_variant_get_data(bytes), g_variant_get_size(bytes), FALSE,
		(GDestroyNotify)g_variant_unref, g_variant_ref(bytes)));
	if (!g_variant_is_normal_form(facts))
		return FALSE;
	g_variant_get(facts, "(iiiiiiis)", &out->map_x, &out->map_y, &out->building_key,
	              &out->building_type, &out->quality, &out->region, &out->town_type, &out->name);
	return TRUE;
}

static void
building_clear(LfServerBuilding *b)
{
	g_clear_pointer(&b->name, g_free);
}

static Business *business_of(LfServerEstate *self, const gchar *deed);

/* a deed as a reply shows it */
static GVariant *
deed_view(
	LfServerEstate *self,
	const gchar    *id,
	GVariant       *deed
){
	LfServerBuilding facts;
	GVariantDict dict;
	const gchar *text;
	gint64 number;
	guint32 count;
	guint8 lease;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", id);
	if (deed_facts(deed, &facts)) {
		g_variant_dict_insert(&dict, "name", "s", facts.name);
		g_variant_dict_insert(&dict, "map-x", "i", facts.map_x);
		g_variant_dict_insert(&dict, "map-y", "i", facts.map_y);
		g_variant_dict_insert(&dict, "building-key", "i", facts.building_key);
		g_variant_dict_insert(&dict, "building-type", "i", facts.building_type);
		g_variant_dict_insert(&dict, "quality", "i", facts.quality);
		g_variant_dict_insert(&dict, "region", "i", facts.region);
		g_variant_dict_insert(&dict, "town-type", "i", facts.town_type);
	}
	building_clear(&facts);
	if (g_variant_lookup(deed, "owner", "&s", &text))
		g_variant_dict_insert(&dict, "owner", "s", text);
	if (g_variant_lookup(deed, "sale-price", "x", &number))
		g_variant_dict_insert(&dict, "sale-price", "x", number);
	if (g_variant_lookup(deed, "sale-buyer", "&s", &text))
		g_variant_dict_insert(&dict, "sale-buyer", "s", text);
	if (g_variant_lookup(deed, "sale-expiry", "x", &number))
		g_variant_dict_insert(&dict, "sale-expiry", "x", number);
	if (g_variant_lookup(deed, "lease", "y", &lease))
		g_variant_dict_insert(&dict, "lease", "s",
		                      lease == 2 ? "active" : lease == 1 ? "offered" : "none");
	if (g_variant_lookup(deed, "tenant", "&s", &text))
		g_variant_dict_insert(&dict, "tenant", "s", text);
	if (g_variant_lookup(deed, "rent", "x", &number))
		g_variant_dict_insert(&dict, "rent", "x", number);
	if (g_variant_lookup(deed, "period", "x", &number))
		g_variant_dict_insert(&dict, "weeks", "x", number / week_seconds(self));
	if (g_variant_lookup(deed, "periods", "u", &count))
		g_variant_dict_insert(&dict, "periods", "u", count);
	if (g_variant_lookup(deed, "settled", "u", &count))
		g_variant_dict_insert(&dict, "settled", "u", count);
	if (g_variant_lookup(deed, "paid-until", "x", &number))
		g_variant_dict_insert(&dict, "paid-until", "x", number);
	if (g_variant_lookup(deed, "deposit", "x", &number))
		g_variant_dict_insert(&dict, "deposit", "x", number);
	if (g_variant_lookup(deed, "arrears", "u", &count))
		g_variant_dict_insert(&dict, "arrears", "u", count);
	if (g_variant_lookup(deed, "owed", "x", &number))
		g_variant_dict_insert(&dict, "owed", "x", number);
	if (g_variant_lookup(deed, "earned", "x", &number))
		g_variant_dict_insert(&dict, "earned", "x", number);
	/* what a buyer and a tenant send back: the deed and lease shown here */
	if (g_variant_lookup(deed, "terms", "&s", &text))
		g_variant_dict_insert(&dict, "terms", "s", text);
	if (g_variant_lookup(deed, "lease-terms", "&s", &text))
		g_variant_dict_insert(&dict, "lease-terms", "s", text);
	g_variant_dict_insert(&dict, "business", "b", business_of(self, id) != NULL);
	return g_variant_dict_end(&dict);
}

/* the views of every deed of an index, at most REPLY_LIMIT */
static GVariant *
deed_list(
	LfServerEstate *self,
	const gchar    *index,
	gint            region,
	gboolean        open_sales_only
){
	g_autoptr(GVariant) ids = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder list;
	GVariantIter iter;
	const gchar *id;
	guint n;

	g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
	ids = lrg_mmo_holdings_list(self->holdings, index, &error);
	if (ids == NULL)
		return g_variant_builder_end(&list);
	n = 0;
	g_variant_iter_init(&iter, ids);
	while (n < REPLY_LIMIT && g_variant_iter_next(&iter, "&s", &id)) {
		g_autoptr(GVariant) deed = NULL;
		LfServerBuilding facts;
		gboolean known;

		deed = lrg_mmo_holdings_get_deed(self->holdings, id, NULL);
		if (deed == NULL)
			continue;
		known = deed_facts(deed, &facts);
		building_clear(&facts);
		if (region >= 0 && (!known || facts.region != region))
			continue;
		if (open_sales_only) {
			gint64 expiry;

			if (!g_variant_lookup(deed, "sale-expiry", "x", &expiry) ||
			    expiry <= lf_server_estate_get_time(self))
				continue;
		}
		g_variant_builder_add_value(&list, deed_view(self, id, deed));
		n++;
	}
	return g_variant_builder_end(&list);
}

/* the realm's price of a building now */
static gint64
realm_price(
	LfServerEstate         *self,
	const LfServerBuilding *b
){
	gint64 value;

	value = lf_estate_get_value(self->model, (LfBuildingType)b->building_type, b->quality,
	                            (LfLocationType)b->town_type, b->region, estate_month(self));
	return MAX((gint64)1, value * (gint64)lf_server_config_get_estate_price_percent(self->config) / 100);
}

/* the building of a claim or an appraisal; FALSE with @status set */
static gboolean
read_building(
	LfServerEstate        *self,
	const gchar           *account,
	GVariant              *args,
	LfServerBuilding      *b,
	gchar                **name,
	LfOnlineEstateStatus  *status,
	GVariantDict          *result
){
	g_autoptr(GError) error = NULL;
	const gchar *text;

	memset(b, 0, sizeof(*b));
	if (!g_variant_lookup(args, "map-x", "i", &b->map_x) ||
	    !g_variant_lookup(args, "map-y", "i", &b->map_y) ||
	    !g_variant_lookup(args, "building-key", "i", &b->building_key) ||
	    !g_variant_lookup(args, "building-type", "i", &b->building_type) ||
	    !g_variant_lookup(args, "quality", "i", &b->quality) ||
	    !g_variant_lookup(args, "region", "i", &b->region) ||
	    !g_variant_lookup(args, "town-type", "i", &b->town_type)) {
		*status = LF_ONLINE_ESTATE_STATUS_INVALID;
		return FALSE;
	}
	if (g_variant_lookup(args, "name", "&s", &text) && text[0] != '\0')
		b->name = g_strdup(text);
	if (!lf_server_estate_authority_verify_building(self->authority, account, b, &error)) {
		/* the world's authority: a building it does not know is not found */
		*status = error->domain != LF_ERROR ? LF_ONLINE_ESTATE_STATUS_INVALID
		          : error->code == LF_ERROR_NOT_ALLOWED ? LF_ONLINE_ESTATE_STATUS_REFUSED
		          : error->code == LF_ERROR_NOT_FOUND ? LF_ONLINE_ESTATE_STATUS_NOT_FOUND
		          : LF_ONLINE_ESTATE_STATUS_INVALID;
		g_variant_dict_insert(result, "message", "s", error->message);
		g_clear_pointer(&b->name, g_free);
		return FALSE;
	}
	*name = b->name != NULL && b->name[0] != '\0' ? b->name : g_strdup("A building");
	b->name = NULL;
	return TRUE;
}

static LfOnlineEstateStatus
do_appraise(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args,
	GVariantDict   *result
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *id = NULL;
	g_autoptr(GVariant) deed = NULL;
	LfServerBuilding b;
	LfOnlineEstateStatus status;

	if (!read_building(self, account, args, &b, &name, &status, result))
		return status;
	id = lf_online_estate_deed_id(b.map_x, b.map_y, b.building_key);
	g_variant_dict_insert(result, "deed", "s", id);
	g_variant_dict_insert(result, "price", "x", realm_price(self, &b));
	deed = lrg_mmo_holdings_get_deed(self->holdings, id, NULL);
	if (deed != NULL)
		g_variant_dict_insert_value(result, "claimed", deed_view(self, id, deed));
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_claim(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args,
	GVariantDict   *result
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *id = NULL;
	g_autofree gchar *operation = NULL;
	g_autofree gchar *definition = NULL;
	g_autoptr(GVariant) facts = NULL;
	g_autoptr(GVariant) existing = NULL;
	g_autoptr(GBytes) metadata = NULL;
	g_autoptr(GError) error = NULL;
	LfServerBuilding b;
	LfOnlineEstateStatus status;
	const gchar *intent;
	gint64 agreed;
	gint64 price;

	if (!g_variant_lookup(args, "intent", "&s", &intent) || !intent_ok(intent) ||
	    !g_variant_lookup(args, "price", "x", &agreed))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	if (!read_building(self, account, args, &b, &name, &status, result))
		return status;
	id = lf_online_estate_deed_id(b.map_x, b.map_y, b.building_key);
	g_variant_dict_insert(result, "deed", "s", id);

	/* claimed already: by this player (a retried claim) or someone else */
	existing = lrg_mmo_holdings_get_deed(self->holdings, id, NULL);
	if (existing != NULL) {
		const gchar *owner;

		if (g_variant_lookup(existing, "owner", "&s", &owner) && g_strcmp0(owner, account) == 0)
			return LF_ONLINE_ESTATE_STATUS_OK;
		return LF_ONLINE_ESTATE_STATUS_EXISTS;
	}
	price = realm_price(self, &b);
	g_variant_dict_insert(result, "price", "x", price);
	if (agreed != price)
		return LF_ONLINE_ESTATE_STATUS_REFUSED;

	/* the first claim fixes the building's facts for good */
	facts = g_variant_ref_sink(g_variant_new("(iiiiiiis)", b.map_x, b.map_y, b.building_key,
	                                         b.building_type, b.quality, b.region, b.town_type, name));
	metadata = g_variant_get_data_as_bytes(facts);
	definition = g_strdup_printf("building-%d", b.building_type);
	operation = operation_id("claim", account, intent);
	if (!lrg_mmo_holdings_issue(self->holdings, id, account, definition, metadata, price,
	                            LF_SERVER_ESTATE_TREASURY, operation, &error))
		return status_from_error(error);
	g_message("estate: %s claimed %s (%s) for %" G_GINT64_FORMAT, account, id, name, price);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_sell(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args,
	GVariantDict   *result
){
	g_autoptr(GError) error = NULL;
	const gchar *deed;
	const gchar *buyer;
	gint64 price;
	guint32 days;

	(void)result;
	deed = arg_deed(args);
	if (deed == NULL || !g_variant_lookup(args, "price", "x", &price))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	if (!g_variant_lookup(args, "buyer", "&s", &buyer))
		buyer = NULL;
	if (!g_variant_lookup(args, "days", "u", &days))
		days = 7;
	if (days == 0 || days > SALE_DAYS_MAX)
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	if (!lrg_mmo_holdings_offer_sale(self->holdings, account, deed, price, buyer, days * 86400u, &error))
		return status_from_error(error);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_cancel_sale(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args
){
	g_autoptr(GError) error = NULL;
	const gchar *deed;

	deed = arg_deed(args);
	if (deed == NULL)
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	if (!lrg_mmo_holdings_cancel_sale(self->holdings, account, deed, &error))
		return status_from_error(error);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_buy(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) view = NULL;
	g_autofree gchar *operation = NULL;
	g_autofree gchar *note = NULL;
	g_autofree gchar *seller = NULL;
	LfServerBuilding facts = { 0, 0, 0, 0, 0, 0, 0, NULL };
	const gchar *deed;
	const gchar *intent;
	const gchar *owner;
	const gchar *terms;
	gint64 price;
	guint cut;

	/* the terms the player saw: a seller could have let the building to a
	 * friend for years since, at the same price */
	deed = arg_deed(args);
	if (deed == NULL || !g_variant_lookup(args, "price", "x", &price) ||
	    !g_variant_lookup(args, "terms", "&s", &terms) ||
	    !g_variant_lookup(args, "intent", "&s", &intent) || !intent_ok(intent))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	view = lrg_mmo_holdings_get_deed(self->holdings, deed, &error);
	if (view == NULL)
		return status_from_error(error);
	if (g_variant_lookup(view, "owner", "&s", &owner))
		seller = g_strdup(owner);
	cut = lf_server_config_get_estate_sale_cut(self->config);
	operation = operation_id("buy", account, intent);
	if (!lrg_mmo_holdings_buy_seen(self->holdings, account, deed, price, terms, cut,
	                               cut > 0 ? LF_SERVER_ESTATE_TREASURY : NULL, operation, &error))
		return status_from_error(error);
	/* the seller hears of it, online or not (a retry finds itself the owner) */
	if (seller != NULL && g_strcmp0(seller, account) != 0 && deed_facts(view, &facts)) {
		note = g_strdup_printf("sold %s", facts.name);
		inbox_note(self, seller, note, price - (price / 1000) * cut - ((price % 1000) * cut) / 1000);
	}
	building_clear(&facts);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_offer_lease(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args
){
	g_autoptr(GError) error = NULL;
	const gchar *deed;
	const gchar *tenant;
	gint64 rent;
	gint64 deposit;
	guint32 weeks;
	guint32 periods;

	deed = arg_deed(args);
	if (deed == NULL || !g_variant_lookup(args, "rent", "x", &rent))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	if (!g_variant_lookup(args, "weeks", "u", &weeks))
		weeks = 1;
	if (!g_variant_lookup(args, "periods", "u", &periods))
		periods = 4;
	if (!g_variant_lookup(args, "deposit", "x", &deposit))
		deposit = 0;
	if (!g_variant_lookup(args, "tenant", "&s", &tenant))
		tenant = NULL;
	if (weeks == 0 || weeks > LEASE_WEEKS_MAX)
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	if (!lrg_mmo_holdings_offer_lease(self->holdings, account, deed, tenant, rent,
	                                  (gint64)weeks * week_seconds(self), periods, deposit, &error))
		return status_from_error(error);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_take_lease(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *operation = NULL;
	const gchar *deed;
	const gchar *intent;
	const gchar *terms;
	gint64 rent;

	/* the terms the player saw: the rent does not tell the deposit, the
	 * period or the term */
	deed = arg_deed(args);
	if (deed == NULL || !g_variant_lookup(args, "rent", "x", &rent) ||
	    !g_variant_lookup(args, "terms", "&s", &terms) ||
	    !g_variant_lookup(args, "intent", "&s", &intent) || !intent_ok(intent))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	operation = operation_id("lease", account, intent);
	if (!lrg_mmo_holdings_take_lease_seen(self->holdings, account, deed, rent, terms, operation, &error))
		return status_from_error(error);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_end_lease(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args
){
	g_autoptr(GError) error = NULL;
	const gchar *deed;

	deed = arg_deed(args);
	if (deed == NULL)
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	if (!lrg_mmo_holdings_end_lease(self->holdings, account, deed, &error))
		return status_from_error(error);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

/* ------------------------------------------------------------------ */
/* Businesses                                                         */

static Business *
business_of(
	LfServerEstate *self,
	const gchar    *deed
){
	return (Business *)g_hash_table_lookup(self->businesses, deed);
}

static GVariant *
business_to_variant(const Business *b)
{
	GVariantBuilder staff;
	GVariantDict dict;
	guint i;

	g_variant_builder_init(&staff, G_VARIANT_TYPE("a(siii)"));
	for (i = 0; i < b->staff->len; i++) {
		LfStaffMember *m;

		m = (LfStaffMember *)g_ptr_array_index(b->staff, i);
		g_variant_builder_add(&staff, "(siii)", m->name, (gint32)m->role, m->skill, m->wage);
	}
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "owner", "s", b->owner);
	g_variant_dict_insert(&dict, "name", "s", b->name);
	g_variant_dict_insert(&dict, "kind", "s", lf_enum_to_nick(LF_TYPE_BUSINESS_KIND, b->kind));
	g_variant_dict_insert(&dict, "region", "i", b->region);
	g_variant_dict_insert(&dict, "town-type", "i", b->town_type);
	g_variant_dict_insert(&dict, "price-level", "i", b->price_level);
	g_variant_dict_insert(&dict, "stock", "i", b->stock);
	g_variant_dict_insert(&dict, "stock-quality", "i", b->stock_quality);
	g_variant_dict_insert(&dict, "restock-target", "i", b->restock_target);
	g_variant_dict_insert(&dict, "reputation", "i", b->reputation);
	g_variant_dict_insert(&dict, "rival-weeks", "u", b->rival_weeks);
	g_variant_dict_insert(&dict, "debt-weeks", "u", b->debt_weeks);
	g_variant_dict_insert(&dict, "weeks", "u", b->weeks);
	g_variant_dict_insert(&dict, "week", "t", b->week);
	g_variant_dict_insert(&dict, "upkeep", "i", b->upkeep);
	g_variant_dict_insert_value(&dict, "staff", g_variant_builder_end(&staff));
	g_variant_dict_insert(&dict, "payout", "u", b->payout);
	g_variant_dict_insert(&dict, "earned", "x", b->earned);
	g_variant_dict_insert(&dict, "open", "b", b->open);
	g_variant_dict_insert_value(&dict, "last",
		g_variant_new("(uiiiiiiis)", b->last.week, b->last.customers, b->last.sales,
		              b->last.revenue, b->last.wages, b->last.upkeep, b->last.losses,
		              b->last.profit, b->last.events));
	return g_variant_dict_end(&dict);
}

/* a stored business; NULL when the record does not hold together */
static Business *
business_from_variant(
	const gchar *deed,
	GVariant    *dict
){
	g_autoptr(GVariant) staff = NULL;
	g_autoptr(GVariant) last = NULL;
	Business *b;
	const gchar *owner;
	const gchar *name;
	const gchar *kind;
	const gchar *events;
	GVariantIter iter;
	const gchar *member;
	gint32 role;
	gint32 skill;
	gint32 wage;
	gint value;

	if (!g_variant_lookup(dict, "owner", "&s", &owner) || !lf_online_account_is_valid(owner) ||
	    !g_variant_lookup(dict, "name", "&s", &name) || !g_variant_lookup(dict, "kind", "&s", &kind) ||
	    !lf_enum_from_nick(LF_TYPE_BUSINESS_KIND, kind, &value))
		return NULL;
	b = g_new0(Business, 1);
	b->deed = g_strdup(deed);
	b->owner = g_strdup(owner);
	b->name = g_strdup(name);
	b->kind = (LfBusinessKind)value;
	b->staff = g_ptr_array_new_with_free_func((GDestroyNotify)lf_staff_member_unref);
	b->open = TRUE;
	g_variant_lookup(dict, "region", "i", &b->region);
	g_variant_lookup(dict, "town-type", "i", &b->town_type);
	if (!g_variant_lookup(dict, "price-level", "i", &b->price_level))
		b->price_level = 100;
	g_variant_lookup(dict, "stock", "i", &b->stock);
	if (!g_variant_lookup(dict, "stock-quality", "i", &b->stock_quality))
		b->stock_quality = 50;
	g_variant_lookup(dict, "restock-target", "i", &b->restock_target);
	if (!g_variant_lookup(dict, "reputation", "i", &b->reputation))
		b->reputation = 50;
	g_variant_lookup(dict, "rival-weeks", "u", &b->rival_weeks);
	g_variant_lookup(dict, "debt-weeks", "u", &b->debt_weeks);
	g_variant_lookup(dict, "weeks", "u", &b->weeks);
	g_variant_lookup(dict, "week", "t", &b->week);
	g_variant_lookup(dict, "upkeep", "i", &b->upkeep);
	g_variant_lookup(dict, "payout", "u", &b->payout);
	g_variant_lookup(dict, "earned", "x", &b->earned);
	g_variant_lookup(dict, "open", "b", &b->open);
	b->region = CLAMP(b->region, 0, LF_REGION_COUNT - 1);
	b->price_level = CLAMP(b->price_level, 50, 200);
	b->payout = MIN(b->payout, 100u);
	b->stock = MAX(b->stock, 0);
	b->upkeep = MAX(b->upkeep, 0);

	staff = g_variant_lookup_value(dict, "staff", G_VARIANT_TYPE("a(siii)"));
	if (staff != NULL) {
		g_variant_iter_init(&iter, staff);
		while (g_variant_iter_next(&iter, "(&siii)", &member, &role, &skill, &wage)) {
			LfStaffMember *m;

			m = lf_staff_member_new();
			m->id = b->staff->len + 1;
			m->name = g_strdup(member);
			m->role = (LfStaffRole)CLAMP(role, 0, LF_STAFF_ROLE_ACCOUNTANT);
			m->skill = CLAMP(skill, 1, 100);
			m->wage = MAX(wage, 0);
			g_ptr_array_add(b->staff, m);
		}
	}
	last = g_variant_lookup_value(dict, "last", G_VARIANT_TYPE("(uiiiiiiis)"));
	if (last != NULL) {
		g_variant_get(last, "(uiiiiiii&s)", &b->last.week, &b->last.customers, &b->last.sales,
		              &b->last.revenue, &b->last.wages, &b->last.upkeep, &b->last.losses,
		              &b->last.profit, &events);
		g_strlcpy(b->last.events, events, sizeof(b->last.events));
	}
	return b;
}

static gboolean
business_save(
	LfServerEstate *self,
	Business       *b
){
	g_autoptr(GError) error = NULL;

	if (lf_server_store_save_business(self->store, b->deed, business_to_variant(b), &error))
		return TRUE;
	g_warning("estate: business %s: %s", b->deed, error->message);
	return FALSE;
}

/* sorts a GPtrArray of strings */
static gint
compare_ids(
	gconstpointer a,
	gconstpointer b
){
	return strcmp(*(const gchar * const *)a, *(const gchar * const *)b);
}

/* the realm's list of open businesses */
static void
save_realm_estate(LfServerEstate *self)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) ids = NULL;
	GHashTableIter iter;
	gpointer key;
	GVariantDict dict;

	ids = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->businesses);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(ids, key);
	g_ptr_array_sort(ids, compare_ids);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "week", "t", lf_server_estate_get_week(self));
	g_variant_dict_insert(&dict, "sweeps", "t", self->sweeps);
	g_variant_dict_insert_value(&dict, "businesses",
		g_variant_new_strv((const gchar * const *)ids->pdata, (gssize)ids->len));
	if (!lf_server_store_save_realm_section(self->store, "estate", g_variant_dict_end(&dict), &error))
		g_warning("estate: realm section: %s", error->message);
}

/* an owned deed of @account, or a status */
static LfOnlineEstateStatus
require_owner(
	LfServerEstate  *self,
	const gchar     *account,
	const gchar     *deed,
	GVariant       **view
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) found = NULL;
	const gchar *owner;

	found = lrg_mmo_holdings_get_deed(self->holdings, deed, &error);
	if (found == NULL)
		return status_from_error(error);
	if (!g_variant_lookup(found, "owner", "&s", &owner) || g_strcmp0(owner, account) != 0)
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	if (view != NULL)
		*view = g_steal_pointer(&found);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

/* an open business of @account on @deed, or a status */
static Business *
require_business(
	LfServerEstate        *self,
	const gchar           *account,
	GVariant              *args,
	LfOnlineEstateStatus  *status
){
	Business *b;
	const gchar *deed;

	deed = arg_deed(args);
	if (deed == NULL) {
		*status = LF_ONLINE_ESTATE_STATUS_INVALID;
		return NULL;
	}
	b = business_of(self, deed);
	if (b == NULL) {
		*status = LF_ONLINE_ESTATE_STATUS_NOT_FOUND;
		return NULL;
	}
	if (g_strcmp0(b->owner, account) != 0) {
		*status = LF_ONLINE_ESTATE_STATUS_REFUSED;
		return NULL;
	}
	*status = LF_ONLINE_ESTATE_STATUS_OK;
	return b;
}

static LfOnlineEstateStatus
do_open_business(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args,
	GVariantDict   *result
){
	g_autoptr(GVariant) view = NULL;
	LfServerBuilding facts;
	LfOnlineEstateStatus status;
	Business *b;
	const gchar *deed;
	const gchar *kind;
	const gchar *name;
	gint value;

	deed = arg_deed(args);
	if (deed == NULL || !g_variant_lookup(args, "kind", "&s", &kind) ||
	    !lf_enum_from_nick(LF_TYPE_BUSINESS_KIND, kind, &value))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	if (!g_variant_lookup(args, "name", "&s", &name) || name[0] == '\0')
		name = NULL;
	if (name != NULL && (strlen(name) > 64 || !g_utf8_validate(name, -1, NULL)))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	status = require_owner(self, account, deed, &view);
	if (status != LF_ONLINE_ESTATE_STATUS_OK)
		return status;
	if (business_of(self, deed) != NULL)
		return LF_ONLINE_ESTATE_STATUS_EXISTS;
	if (g_hash_table_size(self->businesses) >= LF_SERVER_ESTATE_MAX_BUSINESSES)
		return LF_ONLINE_ESTATE_STATUS_NO_FUNDS;
	if (!deed_facts(view, &facts)) {
		building_clear(&facts);
		return LF_ONLINE_ESTATE_STATUS_FAILED;
	}

	b = g_new0(Business, 1);
	b->deed = g_strdup(deed);
	b->owner = g_strdup(account);
	b->name = g_strdup(name != NULL ? name : facts.name);
	b->kind = (LfBusinessKind)value;
	b->region = facts.region;
	b->town_type = facts.town_type;
	b->price_level = 100;
	b->stock_quality = 50;
	b->reputation = 50;
	b->open = TRUE;
	/* the first week runs at the next boundary */
	b->week = lf_server_estate_get_week(self) + 1;
	/* half a percent of the building's value a week */
	b->upkeep = lf_estate_market_get_base_value((LfBuildingType)facts.building_type, facts.quality,
	                                            (LfLocationType)facts.town_type) / 200;
	b->staff = g_ptr_array_new_with_free_func((GDestroyNotify)lf_staff_member_unref);
	building_clear(&facts);
	if (!business_save(self, b)) {
		business_free(b);
		return LF_ONLINE_ESTATE_STATUS_FAILED;
	}
	g_hash_table_replace(self->businesses, g_strdup(deed), b);
	save_realm_estate(self);
	g_variant_dict_insert_value(result, "business", business_to_variant(b));
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_hire(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args,
	GVariantDict   *result
){
	LfOnlineEstateStatus status;
	LfStaffMember *m;
	Business *b;
	const gchar *role;
	guint64 seed;
	guint number;
	gint value;
	gint lo;
	gint hi;

	b = require_business(self, account, args, &status);
	if (b == NULL)
		return status;
	if (!g_variant_lookup(args, "role", "&s", &role) ||
	    !lf_enum_from_nick(LF_TYPE_STAFF_ROLE, role, &value))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	if ((gint)b->staff->len >= lf_estate_market_table_int("staff-max", 6))
		return LF_ONLINE_ESTATE_STATUS_REFUSED;

	/* a candidate drawn from the business, the week and the hires so far */
	seed = lf_estate_get_seed(self->model);
	number = deed_number(b->deed);
	lf_estate_market_table_range("staff-skill", &lo, &hi, 15, 85);
	m = lf_staff_member_new();
	m->id = b->staff->len + 1;
	m->name = lf_estate_make_name(seed, number, lf_server_estate_get_week(self),
	                              ROLL_HIRE + b->weeks * 16 + b->staff->len);
	m->role = (LfStaffRole)value;
	m->skill = lf_estate_market_roll(seed, number, lf_server_estate_get_week(self),
	                                 ROLL_HIRE + 1 + b->weeks * 16 + b->staff->len, lo, hi);
	m->wage = lf_estate_market_table_int("wage-base", 12) +
	          m->skill * lf_estate_market_table_int("wage-per-skill", 4) / 10;
	g_ptr_array_add(b->staff, m);
	if (!business_save(self, b)) {
		g_ptr_array_remove_index(b->staff, b->staff->len - 1);
		return LF_ONLINE_ESTATE_STATUS_FAILED;
	}
	g_variant_dict_insert(result, "name", "s", m->name);
	g_variant_dict_insert(result, "skill", "i", m->skill);
	g_variant_dict_insert(result, "wage", "i", m->wage);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_fire(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args
){
	LfOnlineEstateStatus status;
	Business *b;
	const gchar *name;
	guint i;

	b = require_business(self, account, args, &status);
	if (b == NULL)
		return status;
	if (!g_variant_lookup(args, "name", "&s", &name))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	for (i = 0; i < b->staff->len; i++) {
		LfStaffMember *m;

		m = (LfStaffMember *)g_ptr_array_index(b->staff, i);
		if (g_strcmp0(m->name, name) == 0) {
			g_ptr_array_remove_index(b->staff, i);
			return business_save(self, b) ? LF_ONLINE_ESTATE_STATUS_OK : LF_ONLINE_ESTATE_STATUS_FAILED;
		}
	}
	return LF_ONLINE_ESTATE_STATUS_NOT_FOUND;
}

static LfOnlineEstateStatus
do_set_business(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args
){
	LfOnlineEstateStatus status;
	Business *b;
	gint price;
	gint restock;
	guint32 payout;

	b = require_business(self, account, args, &status);
	if (b == NULL)
		return status;
	if (g_variant_lookup(args, "price-level", "i", &price)) {
		if (price < 50 || price > 200)
			return LF_ONLINE_ESTATE_STATUS_INVALID;
		b->price_level = price;
	}
	if (g_variant_lookup(args, "restock-target", "i", &restock)) {
		if (restock < 0 || restock > 10000)
			return LF_ONLINE_ESTATE_STATUS_INVALID;
		b->restock_target = restock;
	}
	if (g_variant_lookup(args, "payout", "u", &payout)) {
		if (payout > 100)
			return LF_ONLINE_ESTATE_STATUS_INVALID;
		b->payout = payout;
	}
	return business_save(self, b) ? LF_ONLINE_ESTATE_STATUS_OK : LF_ONLINE_ESTATE_STATUS_FAILED;
}

/* closes @b: the record stays (closed), the realm forgets it */
static void
business_close(
	LfServerEstate *self,
	Business       *b,
	const gchar    *why
){
	g_autofree gchar *note = NULL;
	g_autofree gchar *deed = NULL;

	b->open = FALSE;
	g_ptr_array_set_size(b->staff, 0);
	business_save(self, b);
	note = g_strdup_printf("%s closed (%s)", b->name, why);
	inbox_note(self, b->owner, note, 0);
	deed = g_strdup(b->deed);
	g_hash_table_remove(self->businesses, deed);
	save_realm_estate(self);
}

static LfOnlineEstateStatus
do_close_business(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args
){
	LfOnlineEstateStatus status;
	Business *b;

	b = require_business(self, account, args, &status);
	if (b == NULL)
		return status;
	business_close(self, b, "by its owner");
	return LF_ONLINE_ESTATE_STATUS_OK;
}

/* the venture id of a deed's business */
static gchar *
venture_id(const gchar *deed)
{
	return g_strdup_printf("v%s", deed);
}

static LfOnlineEstateStatus
do_open_venture(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args,
	GVariantDict   *result
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *venture = NULL;
	LfOnlineEstateStatus status;
	Business *b;
	gint64 price;
	guint32 units;

	b = require_business(self, account, args, &status);
	if (b == NULL)
		return status;
	if (!g_variant_lookup(args, "unit-price", "x", &price) || !g_variant_lookup(args, "units", "u", &units))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	venture = venture_id(b->deed);
	if (!lrg_mmo_holdings_open_venture(self->holdings, account, venture, b->deed, price, units, &error))
		return status_from_error(error);
	g_variant_dict_insert(result, "venture", "s", venture);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_invest(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *operation = NULL;
	const gchar *venture;
	const gchar *intent;
	guint32 units;

	if (!g_variant_lookup(args, "venture", "&s", &venture) || !lf_online_account_is_valid(venture) ||
	    !g_variant_lookup(args, "units", "u", &units) ||
	    !g_variant_lookup(args, "intent", "&s", &intent) || !intent_ok(intent))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	operation = operation_id("invest", account, intent);
	if (!lrg_mmo_holdings_invest(self->holdings, account, venture, units, operation, &error))
		return status_from_error(error);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

/* tells every holder of @venture its share of @amount (the formula of
 * lrg_mmo_holdings_pay_dividend()) */
static void
note_dividend(
	LfServerEstate *self,
	const gchar    *venture,
	const gchar    *title,
	gint64          amount
){
	g_autoptr(GVariant) view = NULL;
	g_autoptr(GVariant) holders = NULL;
	g_autofree gchar *note = NULL;
	GVariantIter iter;
	const gchar *holder;
	guint32 units;
	guint32 sold;

	view = lrg_mmo_holdings_get_venture(self->holdings, venture, NULL);
	if (view == NULL || !g_variant_lookup(view, "sold", "u", &sold) || sold == 0)
		return;
	holders = g_variant_lookup_value(view, "holders", G_VARIANT_TYPE("a(su)"));
	if (holders == NULL)
		return;
	note = g_strdup_printf("dividend of %s", title);
	g_variant_iter_init(&iter, holders);
	while (g_variant_iter_next(&iter, "(&su)", &holder, &units))
		inbox_note(self, holder, note, (amount / sold) * units + ((amount % sold) * (gint64)units) / sold);
}

static LfOnlineEstateStatus
do_pay_dividend(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args,
	GVariantDict   *result
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *operation = NULL;
	const gchar *venture;
	const gchar *intent;
	gint64 amount;
	gint64 paid;

	if (!g_variant_lookup(args, "venture", "&s", &venture) || !lf_online_account_is_valid(venture) ||
	    !g_variant_lookup(args, "amount", "x", &amount) ||
	    !g_variant_lookup(args, "intent", "&s", &intent) || !intent_ok(intent))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	operation = operation_id("dividend", account, intent);
	paid = lrg_mmo_holdings_pay_dividend(self->holdings, account, venture, amount, operation, &error);
	if (paid < 0)
		return status_from_error(error);
	g_variant_dict_insert(result, "paid", "x", paid);
	if (paid > 0)
		note_dividend(self, venture, venture, amount);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_close_venture(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *operation = NULL;
	const gchar *venture;
	const gchar *intent;
	gint64 buyback;

	if (!g_variant_lookup(args, "venture", "&s", &venture) || !lf_online_account_is_valid(venture) ||
	    !g_variant_lookup(args, "intent", "&s", &intent) || !intent_ok(intent))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	if (!g_variant_lookup(args, "buyback", "x", &buyback))
		buyback = 0;
	operation = operation_id("close", account, intent);
	if (!lrg_mmo_holdings_close_venture(self->holdings, account, venture, buyback, operation, &error))
		return status_from_error(error);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

/* ------------------------------------------------------------------ */
/* A business's week                                                  */

/* runs week @week of @b: the demand model, the payments, the record */
static void
business_run_week(
	LfServerEstate *self,
	Business       *b,
	guint64         week
){
	g_autoptr(LfBusiness) model = NULL;
	g_autoptr(GVariant) deed = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *grant_op = NULL;
	g_autofree gchar *loss_op = NULL;
	g_autofree gchar *stock_op = NULL;
	g_autofree gchar *dividend_op = NULL;
	g_autofree gchar *venture = NULL;
	g_autofree gchar *note = NULL;
	LfBusinessWeek out;
	const gchar *owner;
	gint64 profit;
	gint64 purse;
	gint per_sale;
	guint i;

	/* a business runs for its deed's owner only: a sold building closes it */
	deed = lrg_mmo_holdings_get_deed(self->holdings, b->deed, NULL);
	if (deed == NULL || !g_variant_lookup(deed, "owner", "&s", &owner) || g_strcmp0(owner, b->owner) != 0) {
		business_close(self, b, "its building changed hands");
		return;
	}

	/* the M13 demand model on a copy of the record */
	model = lf_business_new();
	model->id = deed_number(b->deed);
	model->owner = g_strdup(b->owner);
	model->name = g_strdup(b->name);
	model->kind = b->kind;
	model->region = b->region;
	model->town_type = (LfLocationType)b->town_type;
	model->price_level = b->price_level;
	model->stock = b->stock;
	model->stock_quality = b->stock_quality;
	model->reputation = b->reputation;
	model->rival_weeks = b->rival_weeks;
	for (i = 0; i < b->staff->len; i++)
		g_ptr_array_add(model->staff, lf_staff_member_ref(g_ptr_array_index(b->staff, i)));
	lf_business_simulate_week(lf_estate_get_businesses(self->model), model, (guint)week, &out);
	out.upkeep = b->upkeep;
	out.profit = out.revenue - out.wages - out.upkeep - out.losses;
	profit = out.profit;

	/* the money: once per business and week, whatever happens after */
	if (profit > 0) {
		grant_op = g_strdup_printf("bw%s-%" G_GUINT64_FORMAT, b->deed, week);
		if (!lrg_mmo_market_grant(self->market, b->owner, "coins", profit, grant_op, &error)) {
			/* the operation exists with another amount: this week was paid
			 * before a change of the business (a hire after a crash);
			 * paying again would pay twice */
			if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA)) {
				/* the week stays due and runs again at the next sweep */
				g_warning("estate: business %s week %" G_GUINT64_FORMAT ": %s", b->deed, week,
				          error->message);
				return;
			}
		} else {
			note = g_strdup_printf("%s week", b->name);
			inbox_note(self, b->owner, note, profit);
		}
		b->debt_weeks = 0;
		/* the shareholders' part of the profit */
		venture = venture_id(b->deed);
		if (b->payout > 0 && profit * b->payout / 100 > 0) {
			g_autoptr(GVariant) shares = NULL;
			guint32 units;
			guint32 sold;
			gint64 share;
			gint64 paid;

			/* the shareholders' part: the payout of the profit, in the
			 * proportion of the units they bought to all units offered */
			shares = lrg_mmo_holdings_get_venture(self->holdings, venture, NULL);
			if (shares == NULL || !g_variant_lookup(shares, "units", "u", &units) ||
			    !g_variant_lookup(shares, "sold", "u", &sold) || units == 0)
				sold = 0;
			share = sold > 0 ? profit * b->payout / 100 * sold / units : 0;
			dividend_op = g_strdup_printf("bd%s-%" G_GUINT64_FORMAT, b->deed, week);
			paid = share > 0 ? lrg_mmo_holdings_pay_dividend(self->holdings, b->owner, venture, share,
			                                                 dividend_op, NULL) : 0;
			if (paid > 0)
				note_dividend(self, venture, b->name, share);
		}
	} else if (profit < 0) {
		gint64 loss;

		loss = -profit;
		purse = lf_server_estate_get_purse(self, b->owner);
		loss_op = g_strdup_printf("bl%s-%" G_GUINT64_FORMAT, b->deed, week);
		if (purse >= loss &&
		    lrg_mmo_market_transfer(self->market, b->owner, LF_SERVER_ESTATE_TREASURY, "coins", loss,
		                            loss_op, NULL)) {
			b->debt_weeks = 0;
		} else {
			b->debt_weeks++;
		}
		note = g_strdup_printf("%s week", b->name);
		inbox_note(self, b->owner, note, profit);
	}

	/* stock sold, reputation, rivals */
	per_sale = lf_estate_table_at("stock-per-sale", (guint)b->kind, 1);
	b->stock = MAX(0, b->stock - out.sales * per_sale);
	if (out.customers > 0)
		b->reputation = CLAMP(b->reputation + (out.sales * 100 / out.customers - 50) / 10, 0, 100);
	if (strstr(out.events, "rival") != NULL)
		b->rival_weeks = (guint)MAX(lf_estate_market_table_int("rival-weeks", 4), 0);
	else if (b->rival_weeks > 0)
		b->rival_weeks--;

	/* the wholesale restock, paid by the owner */
	if (b->restock_target > b->stock) {
		gint64 units;
		gint64 cost;

		units = b->restock_target - b->stock;
		cost = units * lf_estate_table_at("unit-price", (guint)b->kind, 10) * 40 / 100;
		stock_op = g_strdup_printf("bs%s-%" G_GUINT64_FORMAT, b->deed, week);
		if (cost > 0 && lf_server_estate_get_purse(self, b->owner) >= cost &&
		    lrg_mmo_market_transfer(self->market, b->owner, LF_SERVER_ESTATE_TREASURY, "coins", cost,
		                            stock_op, NULL))
			b->stock += (gint)units;
	}

	b->last = out;
	b->earned += profit;
	b->weeks++;
	b->week = week + 1;
	business_save(self, b);
	if (b->debt_weeks >= DEBT_WEEKS)
		business_close(self, b, "it could not pay its costs");
}

/* ------------------------------------------------------------------ */
/* The wagon warden                                                   */

static Wagon *
find_wagon(
	LfServerEstate *self,
	const gchar    *owner,
	guint32         wagon
){
	guint i;

	for (i = 0; i < self->wagons->len; i++) {
		Wagon *w;

		w = (Wagon *)g_ptr_array_index(self->wagons, i);
		if (w->wagon == wagon && g_strcmp0(w->owner, owner) == 0)
			return w;
	}
	return NULL;
}

static guint
count_wagons(
	LfServerEstate *self,
	const gchar    *owner
){
	guint i;
	guint n;

	n = 0;
	for (i = 0; i < self->wagons->len; i++)
		if (g_strcmp0(((Wagon *)g_ptr_array_index(self->wagons, i))->owner, owner) == 0)
			n++;
	return n;
}

static GVariant *cargo_list(GPtrArray *list, gboolean stored);

static GVariant *
wagon_view(const Wagon *w)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "owner", "s", w->owner);
	g_variant_dict_insert(&dict, "owner-name", "s", w->owner_name);
	g_variant_dict_insert(&dict, "wagon", "u", w->wagon);
	g_variant_dict_insert(&dict, "kind", "s", w->kind);
	g_variant_dict_insert(&dict, "room", "s", w->room);
	g_variant_dict_insert_value(&dict, "position", g_variant_new("(ddd)", w->pos[0], w->pos[1], w->pos[2]));
	g_variant_dict_insert(&dict, "yaw", "d", w->yaw);
	g_variant_dict_insert(&dict, "parked", "x", w->parked);
	g_variant_dict_insert_value(&dict, "keys",
		g_variant_new_strv((const gchar * const *)w->keys->pdata, (gssize)w->keys->len));
	g_variant_dict_insert(&dict, "towed", "b", w->towed);
	g_variant_dict_insert(&dict, "fee", "x", w->fee);
	g_variant_dict_insert_value(&dict, "cargo", cargo_list(w->cargo, FALSE));
	return g_variant_dict_end(&dict);
}

/* the stored form: the view, the cargo with its intents, the last takes */
static GVariant *
wagon_record(const Wagon *w)
{
	GVariantDict dict;
	g_autoptr(GVariant) view = NULL;

	view = g_variant_ref_sink(wagon_view(w));
	g_variant_dict_init(&dict, view);
	g_variant_dict_insert_value(&dict, "cargo", cargo_list(w->cargo, TRUE));
	g_variant_dict_insert_value(&dict, "taken", cargo_list(w->taken, TRUE));
	g_variant_dict_insert(&dict, "next-cargo", "t", w->next_cargo);
	return g_variant_dict_end(&dict);
}

/* the market items of a cargo list, aa{sv}: "id" t and "item" a{sv};
 * stored also "intent" s and "taker" s */
static GVariant *
cargo_list(
	GPtrArray *list,
	gboolean   stored
){
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; list != NULL && i < list->len; i++) {
		Cargo *c;
		GVariantDict entry;

		c = (Cargo *)g_ptr_array_index(list, i);
		g_variant_dict_init(&entry, NULL);
		g_variant_dict_insert(&entry, "id", "t", c->id);
		/* the gaps unit (wagons v3): coins are an entry of their own */
		if (c->item != NULL)
			g_variant_dict_insert_value(&entry, "item", lf_market_item_to_variant(c->item));
		else
			g_variant_dict_insert(&entry, "gold", "x", c->gold);
		if (stored) {
			g_variant_dict_insert(&entry, "intent", "s", c->intent);
			g_variant_dict_insert(&entry, "taker", "s", c->taker);
		}
		g_variant_builder_add_value(&builder, g_variant_dict_end(&entry));
	}
	return g_variant_builder_end(&builder);
}

/* a stored cargo list back into Cargo* (bad entries are dropped) */
static GPtrArray *
cargo_from_variant(GVariant *list)
{
	GPtrArray *out;
	GVariantIter iter;
	GVariant *entry;

	out = g_ptr_array_new_with_free_func(cargo_free);
	if (list == NULL)
		return out;
	g_variant_iter_init(&iter, list);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned = entry;
		g_autoptr(GVariant) record = NULL;
		g_autoptr(LfMarketItem) item = NULL;
		const gchar *intent;
		const gchar *taker;
		guint64 id;
		gint64 gold;

		record = g_variant_lookup_value(owned, "item", G_VARIANT_TYPE_VARDICT);
		item = record != NULL ? lf_market_item_new_from_variant(record, NULL) : NULL;
		/* the gaps unit (wagons v3): an entry of coins */
		if (!g_variant_lookup(owned, "gold", "x", &gold))
			gold = 0;
		if ((item == NULL && (gold <= 0 || gold > WAGON_GOLD)) || !g_variant_lookup(owned, "id", "t", &id) ||
		    out->len >= WAGON_CARGO)
			continue;
		if (!g_variant_lookup(owned, "intent", "&s", &intent))
			intent = "";
		if (!g_variant_lookup(owned, "taker", "&s", &taker))
			taker = "";
		g_ptr_array_add(out, item != NULL ? cargo_new(id, intent, taker, item)
		                                  : cargo_new_gold(id, intent, taker, gold));
	}
	return out;
}

static gboolean
save_wagons(LfServerEstate *self)
{
	g_autoptr(GError) error = NULL;
	GVariantBuilder list;
	GVariantDict dict;
	guint i;

	g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->wagons->len; i++)
		g_variant_builder_add_value(&list, wagon_record((Wagon *)g_ptr_array_index(self->wagons, i)));
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "next", "t", self->next_wagon);
	g_variant_dict_insert_value(&dict, "wagons", g_variant_builder_end(&list));
	{
		GVariantBuilder returned;
		GHashTableIter iter;
		gpointer key;
		gpointer value;

		g_variant_builder_init(&returned, G_VARIANT_TYPE_VARDICT);
		g_hash_table_iter_init(&iter, self->returned);
		while (g_hash_table_iter_next(&iter, &key, &value))
			g_variant_builder_add(&returned, "{sv}", (const gchar *)key, (GVariant *)value);
		g_variant_dict_insert_value(&dict, "returned", g_variant_builder_end(&returned));
	}
	if (lf_server_store_save_wagons(self->store, g_variant_dict_end(&dict), &error))
		return TRUE;
	g_warning("estate: the warden's record: %s", error->message);
	return FALSE;
}

/* takes a wagon off its room */
static void
wagon_unpublish(
	LfServerEstate *self,
	Wagon          *w
){
	LfServerRoom *room;

	if (w->published == NULL)
		return;
	room = lf_server_get_room(self->server, w->published);
	if (room != NULL)
		lf_server_room_remove(room, w->object);
	g_clear_pointer(&w->published, g_free);
}

/* shows parked wagons in rooms where players are, and only there (an
 * empty room closes) */
static void
publish_wagons(LfServerEstate *self)
{
	guint i;

	for (i = 0; i < self->wagons->len; i++) {
		g_autoptr(GError) error = NULL;
		g_autofree gchar *name = NULL;
		LfServerRoom *room;
		Wagon *w;

		w = (Wagon *)g_ptr_array_index(self->wagons, i);
		room = w->towed ? NULL : lf_server_get_room(self->server, w->room);
		if (room == NULL || lf_server_room_get_player_count(room) == 0) {
			wagon_unpublish(self, w);
			continue;
		}
		if (w->published != NULL)
			continue;
		name = g_strdup_printf("%s's %s", w->owner_name, w->kind);
		if (g_utf8_strlen(name, -1) > 60)
			name[60] = '\0';
		/* flag 1: warded (the warden refuses strangers) */
		if (lf_server_room_publish(room, w->object, LF_ONLINE_ENTITY_OBJECT,
		                           g_utf8_validate(name, -1, NULL) ? name : "A wagon",
		                           w->pos[0], w->pos[1], w->pos[2], w->yaw, 1u, &error) != 0)
			w->published = g_strdup(w->room);
		else
			g_debug("estate: wagon %s: %s", w->id, error->message);
	}
}

/* --- G2: the staff of the businesses stand in their buildings --- */

/* what a room shows of a business's staff: how many, and a signature of
 * who (a hire fired and another hired changes it) */
typedef struct {
	guint   count;
	guint32 signature;
	gboolean wanted;     /* this pass */
} StaffShown;

/* the interior room of a deed ("b<X>-<Y>-<KEY>"), NULL for another id */
static gchar *
deed_room(const gchar *deed)
{
	guint bx;
	guint by;
	guint record;
	gint x;
	gint y;
	gint key;

	if (deed == NULL || sscanf(deed, "b%d-%d-%d", &x, &y, &key) != 3 || key < 0)
		return NULL;
	lf_building_directory_split_key(key, &bx, &by, &record);
	return g_strdup_printf("interior:%d,%d:%u,%u:%u", x, y, bx, by, record);
}

/*
 * staff_spot:
 * Where the @index-th hire stands in @room: round the room's spawn (where
 * players come in), snapped onto the room's walk mesh within reach of the
 * spawn when the room has one, else on a plain ring at the spawn's height.
 */
static void
staff_spot(
	LfServerWorld *world,
	const gchar   *room,
	guint          index,
	gdouble       *out
){
	static const gfloat extents[3] = { 1.0f, 1.5f, 1.0f };
	LrgNavLevel *level;
	gdouble spawn[3];
	guint tries;
	guint n;

	if (!lf_server_world_get_spawn(world, room, spawn))
		spawn[0] = spawn[1] = spawn[2] = 0.0;
	level = lf_server_world_get_room_level(world, room);
	n = 0;
	for (tries = 0; tries < 24u * (index + 1u); tries++) {
		gdouble angle;
		gdouble radius;
		gdouble spot[3];

		angle = (gdouble)tries * 2.39996;
		radius = 1.6 + 0.9 * (gdouble)(tries / 6u);
		spot[0] = spawn[0] + sin(angle) * radius;
		spot[1] = spawn[1];
		spot[2] = spawn[2] + cos(angle) * radius;
		if (level != NULL && lrg_nav_level_is_baked(level)) {
			gfloat p[3];
			gfloat q[3];

			p[0] = (gfloat)spot[0];
			p[1] = (gfloat)spot[1];
			p[2] = (gfloat)spot[2];
			if (!lrg_nav_poly_mesh_find_nearest(lrg_nav_level_get_nav_mesh(level), p, extents, q, NULL))
				continue;
			spot[0] = q[0];
			spot[1] = q[1];
			spot[2] = q[2];
			if (!lf_server_world_can_walk(world, room, spawn, spot))
				continue;
		}
		if (n == index) {
			memcpy(out, spot, sizeof(spot));
			return;
		}
		n++;
	}
	memcpy(out, spawn, sizeof(spawn));
}

/* the signature of a business's staff (their names and roles) */
static guint32
staff_signature(Business *b)
{
	guint32 h;
	guint i;

	h = 5381u;
	for (i = 0; i < b->staff->len; i++) {
		const LfStaffMember *m;

		m = (const LfStaffMember *)g_ptr_array_index(b->staff, i);
		h = h * 33u ^ g_str_hash(m->name != NULL ? m->name : "");
		h = h * 33u ^ (guint32)m->role;
	}
	return h;
}

/* takes the staff objects @from .. @count - 1 out of @room */
static void
staff_remove(
	LfServerEstate *self,
	const gchar    *room,
	guint           from,
	guint           count
){
	LfServerRoom *r;
	guint i;

	r = lf_server_get_room(self->server, room);
	for (i = from; r != NULL && i < count; i++)
		lf_server_room_remove(r, STAFF_OBJECT_BASE + i);
}

/*
 * publish_staff:
 * Every open business's hires stand in its building's interior while
 * players are there (published as LF_ONLINE_ENTITY_NPC with their look,
 * lf_staff_npc_pack_look()); a room nobody is in shows nobody (it may
 * close), a changed staff is shown anew, a closed business's go.
 */
static void
publish_staff(LfServerEstate *self)
{
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	LfServerWorld *world;

	world = lf_server_get_world(self->server);
	g_hash_table_iter_init(&iter, self->staff_shown);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		((StaffShown *)value)->wanted = FALSE;

	g_hash_table_iter_init(&iter, self->businesses);
	while (world != NULL && g_hash_table_iter_next(&iter, NULL, &value)) {
		g_autofree gchar *room = NULL;
		LfServerRoom *r;
		StaffShown *shown;
		Business *b;
		guint32 signature;
		gboolean redguard;
		guint count;
		guint i;

		b = (Business *)value;
		room = deed_room(b->deed);
		r = room != NULL ? lf_server_get_room(self->server, room) : NULL;
		if (!b->open || r == NULL || lf_server_room_get_player_count(r) == 0 || b->staff->len == 0)
			continue;
		count = MIN(b->staff->len, STAFF_OBJECTS_MAX);
		signature = staff_signature(b);
		shown = (StaffShown *)g_hash_table_lookup(self->staff_shown, room);
		if (shown != NULL && shown->count == count && shown->signature == signature) {
			shown->wanted = TRUE;
			continue;
		}
		if (shown == NULL) {
			shown = g_new0(StaffShown, 1);
			g_hash_table_replace(self->staff_shown, g_strdup(room), shown);
		} else if (shown->count > count) {
			staff_remove(self, room, count, shown->count);
		}
		redguard = b->region >= 0 && lf_maps_file_get_region_race((guint)b->region) == 1;
		for (i = 0; i < count; i++) {
			g_autoptr(GError) error = NULL;
			const LfStaffMember *m;
			gdouble at[3];
			const gchar *name;

			m = (const LfStaffMember *)g_ptr_array_index(b->staff, i);
			name = m->name != NULL && g_utf8_validate(m->name, -1, NULL) && strlen(m->name) <= 64
			       ? m->name : "Clerk";
			staff_spot(world, room, i, at);
			if (lf_server_room_publish(r, STAFF_OBJECT_BASE + i, LF_ONLINE_ENTITY_NPC, name, at[0], at[1],
			                           at[2], 0.0, lf_staff_npc_pack_look(m->role, name, redguard),
			                           &error) == 0)
				g_debug("estate: staff of %s: %s", b->deed, error->message);
		}
		shown->count = count;
		shown->signature = signature;
		shown->wanted = TRUE;
	}

	/* rooms whose staff are no longer wanted (nobody there, closed) */
	g_hash_table_iter_init(&iter, self->staff_shown);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		StaffShown *shown;

		shown = (StaffShown *)value;
		if (shown->wanted)
			continue;
		staff_remove(self, (const gchar *)key, 0, shown->count);
		g_hash_table_iter_remove(&iter);
	}
}

guint
lf_server_estate_get_staff_shown(
	LfServerEstate *self,
	const gchar    *room
){
	StaffShown *shown;

	g_return_val_if_fail(LF_IS_SERVER_ESTATE(self), 0);

	shown = room != NULL ? (StaffShown *)g_hash_table_lookup(self->staff_shown, room) : NULL;
	return shown != NULL ? shown->count : 0;
}

/* the player's authoritative room and position, and @w within reach */
static gboolean
within_reach(
	LfServerEstate *self,
	const gchar    *account,
	const gchar    *room,
	const gdouble  *pos
){
	const gchar *here;
	gdouble at[3];
	gdouble dx;
	gdouble dy;
	gdouble dz;
	gdouble reach;

	here = lf_server_get_player_room(self->server, account);
	if (here == NULL || g_strcmp0(here, room) != 0 ||
	    !lf_server_get_player_position(self->server, account, at))
		return FALSE;
	dx = at[0] - pos[0];
	dy = at[1] - pos[1];
	dz = at[2] - pos[2];
	reach = lf_server_config_get_warden_reach(self->config);
	return dx * dx + dy * dy + dz * dz <= reach * reach;
}

static LfOnlineEstateStatus
do_park_wagon(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args,
	GVariantDict   *result
){
	const gchar *room;
	const gchar *kind;
	const gchar *display;
	gdouble pos[3];
	gdouble yaw;
	guint32 wagon;
	Wagon *w;

	if (!g_variant_lookup(args, "wagon", "u", &wagon) || !g_variant_lookup(args, "kind", "&s", &kind) ||
	    !lf_online_account_is_valid(kind) || strlen(kind) > 16 ||
	    !g_variant_lookup(args, "x", "d", &pos[0]) || !g_variant_lookup(args, "y", "d", &pos[1]) ||
	    !g_variant_lookup(args, "z", "d", &pos[2]) || !isfinite(pos[0]) || !isfinite(pos[1]) ||
	    !isfinite(pos[2]))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	if (!g_variant_lookup(args, "yaw", "d", &yaw) || !isfinite(yaw))
		yaw = 0.0;
	/* where the server knows the player is, with the wagon beside it */
	room = lf_server_get_player_room(self->server, account);
	if (room == NULL)
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	if (!within_reach(self, account, room, pos)) {
		g_variant_dict_insert(result, "message", "s", "the wagon must stand beside you");
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	}
	w = find_wagon(self, account, wagon);
	if (w != NULL && w->towed)
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	if (w == NULL) {
		if (count_wagons(self, account) >= LF_SERVER_ESTATE_MAX_WAGONS ||
		    self->wagons->len >= REALM_WAGONS)
			return LF_ONLINE_ESTATE_STATUS_NO_FUNDS;
		w = g_new0(Wagon, 1);
		w->id = g_strdup_printf("w%" G_GUINT64_FORMAT, ++self->next_wagon);
		w->owner = g_strdup(account);
		w->wagon = wagon;
		w->keys = g_ptr_array_new_with_free_func(g_free);
		w->cargo = g_ptr_array_new_with_free_func(cargo_free);
		w->taken = g_ptr_array_new_with_free_func(cargo_free);
		w->next_cargo = 1;
		w->object = WAGON_OBJECT_BASE + (guint32)(self->next_wagon & 0xffffffu);
		g_ptr_array_add(self->wagons, w);
	}
	/* parked again: moves, shown afresh */
	wagon_unpublish(self, w);
	display = lf_server_get_player_display_name(self->server, account);
	g_free(w->owner_name);
	w->owner_name = g_strdup(display != NULL ? display : account);
	g_free(w->kind);
	w->kind = g_strdup(kind);
	g_free(w->room);
	w->room = g_strdup(room);
	memcpy(w->pos, pos, sizeof(pos));
	w->yaw = yaw;
	w->parked = lf_server_estate_get_time(self);
	if (!save_wagons(self))
		return LF_ONLINE_ESTATE_STATUS_FAILED;
	publish_wagons(self);
	g_variant_dict_insert_value(result, "wagon", wagon_view(w));
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_wagon_key(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args
){
	const gchar *holder;
	gboolean grant;
	guint32 wagon;
	Wagon *w;
	guint i;

	if (!g_variant_lookup(args, "wagon", "u", &wagon) || !g_variant_lookup(args, "account", "&s", &holder) ||
	    !lf_online_account_is_valid(holder) || g_strcmp0(holder, account) == 0)
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	if (!g_variant_lookup(args, "grant", "b", &grant))
		grant = TRUE;
	w = find_wagon(self, account, wagon);
	if (w == NULL)
		return LF_ONLINE_ESTATE_STATUS_NOT_FOUND;
	for (i = 0; i < w->keys->len; i++) {
		if (g_strcmp0(g_ptr_array_index(w->keys, i), holder) == 0) {
			if (grant)
				return LF_ONLINE_ESTATE_STATUS_OK;
			g_ptr_array_remove_index(w->keys, i);
			return save_wagons(self) ? LF_ONLINE_ESTATE_STATUS_OK : LF_ONLINE_ESTATE_STATUS_FAILED;
		}
	}
	if (!grant)
		return LF_ONLINE_ESTATE_STATUS_NOT_FOUND;
	if (w->keys->len >= WAGON_KEYS)
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	g_ptr_array_add(w->keys, g_strdup(holder));
	return save_wagons(self) ? LF_ONLINE_ESTATE_STATUS_OK : LF_ONLINE_ESTATE_STATUS_FAILED;
}

/* the owner or a holder of one of its keys */
static gboolean
wagon_keyed(
	const Wagon *w,
	const gchar *account
){
	guint i;

	if (g_strcmp0(w->owner, account) == 0)
		return TRUE;
	for (i = 0; i < w->keys->len; i++)
		if (g_strcmp0(g_ptr_array_index(w->keys, i), account) == 0)
			return TRUE;
	return FALSE;
}

/* the market's item authority: what proves an item and takes it from
 * (or gives it to) a character (U17.1's realm characters once installed) */
static LfServerItemAuthority *
item_authority(LfServerEstate *self)
{
	LfServerMarket *market;

	market = lf_server_get_market(self->server);
	return market != NULL ? lf_server_market_get_authority(market) : NULL;
}

/*
 * do_load_wagon:
 * The owner puts one item of its own into a parked wagon within reach:
 * the item authority claims it (validates it and, with realm characters,
 * takes it from the character), the warden record holds it.  A retry
 * with the same intent is answered with the entry it made.
 */
static LfOnlineEstateStatus
do_load_wagon(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args,
	GVariantDict   *result
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(LfMarketItem) item = NULL;
	g_autoptr(GError) error = NULL;
	LfServerItemAuthority *authority;
	const gchar *intent;
	const gchar *name;
	const gchar *slot;
	guint32 wagon;
	gint64 gold;
	Wagon *w;
	Cargo *c;
	guint i;

	state = g_variant_lookup_value(args, "item", G_VARIANT_TYPE_VARDICT);
	/* the gaps unit: coins instead of an item ("gold") */
	if (!g_variant_lookup(args, "gold", "x", &gold))
		gold = 0;
	if ((state == NULL) == (gold == 0) || gold < 0 || gold > WAGON_GOLD ||
	    !g_variant_lookup(args, "wagon", "u", &wagon) ||
	    !g_variant_lookup(args, "intent", "&s", &intent) || !intent_ok(intent))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	if (!g_variant_lookup(args, "name", "&s", &name))
		name = NULL;
	if (!g_variant_lookup(args, "slot", "&s", &slot))
		slot = NULL;
	w = find_wagon(self, account, wagon);
	if (w == NULL)
		return LF_ONLINE_ESTATE_STATUS_NOT_FOUND;
	/* a retry of a load that went in */
	for (i = 0; i < w->cargo->len; i++) {
		c = (Cargo *)g_ptr_array_index(w->cargo, i);
		if (g_strcmp0(c->intent, intent) == 0) {
			g_variant_dict_insert(result, "cargo", "t", c->id);
			g_variant_dict_insert_value(result, "wagon", wagon_view(w));
			return LF_ONLINE_ESTATE_STATUS_OK;
		}
	}
	if (w->towed)
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	if (!within_reach(self, account, w->room, w->pos)) {
		g_variant_dict_insert(result, "message", "s", "you are too far from the wagon");
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	}
	if (w->cargo->len >= WAGON_CARGO)
		return LF_ONLINE_ESTATE_STATUS_NO_FUNDS;
	authority = item_authority(self);
	if (authority == NULL)
		return LF_ONLINE_ESTATE_STATUS_UNAVAILABLE;
	if (gold > 0) {
		/* the gaps unit: coins go from the owner's character (its realm
		 * character with the authority) into the wagon */
		if (!lf_server_item_authority_claim_gold(authority, account, gold, &error)) {
			g_variant_dict_insert(result, "message", "s", error->message);
			return LF_ONLINE_ESTATE_STATUS_NO_FUNDS;
		}
		c = cargo_new_gold(w->next_cargo++, intent, NULL, gold);
		g_ptr_array_add(w->cargo, c);
		if (!save_wagons(self)) {
			g_ptr_array_remove(w->cargo, c);
			lf_server_item_authority_release_gold(authority, account, gold);
			return LF_ONLINE_ESTATE_STATUS_FAILED;
		}
		g_variant_dict_insert(result, "cargo", "t", c->id);
		g_variant_dict_insert_value(result, "wagon", wagon_view(w));
		return LF_ONLINE_ESTATE_STATUS_OK;
	}
	item = lf_server_item_authority_claim_item(authority, account, state, name, slot, &error);
	if (item == NULL) {
		g_variant_dict_insert(result, "message", "s", error->message);
		return g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND) ? LF_ONLINE_ESTATE_STATUS_NOT_FOUND
		                                                            : LF_ONLINE_ESTATE_STATUS_INVALID;
	}
	c = cargo_new(w->next_cargo++, intent, NULL, item);
	g_ptr_array_add(w->cargo, c);
	if (!save_wagons(self)) {
		/* not held: the character keeps it */
		g_ptr_array_remove(w->cargo, c);
		lf_server_item_authority_release_item(authority, account, item);
		return LF_ONLINE_ESTATE_STATUS_FAILED;
	}
	g_variant_dict_insert(result, "cargo", "t", c->id);
	g_variant_dict_insert_value(result, "wagon", wagon_view(w));
	return LF_ONLINE_ESTATE_STATUS_OK;
}

/*
 * do_take_cargo:
 * The owner or a key holder within reach takes one item out: the entry
 * goes from the warden record first (written), then the item authority
 * releases it to the taker, and the answer carries it.  A retry by the
 * same taker with the same intent is answered again with the same item;
 * an item someone else took is not found.
 */
static LfOnlineEstateStatus
do_take_cargo(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args,
	GVariantDict   *result
){
	LfServerItemAuthority *authority;
	const gchar *owner;
	const gchar *intent;
	guint64 id;
	guint32 wagon;
	Wagon *w;
	Cargo *c;
	guint i;

	if (!g_variant_lookup(args, "owner", "&s", &owner) || !lf_online_account_is_valid(owner) ||
	    !g_variant_lookup(args, "wagon", "u", &wagon) || !g_variant_lookup(args, "cargo", "t", &id) ||
	    !g_variant_lookup(args, "intent", "&s", &intent) || !intent_ok(intent))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	w = find_wagon(self, owner, wagon);
	if (w == NULL)
		return LF_ONLINE_ESTATE_STATUS_NOT_FOUND;
	if (!wagon_keyed(w, account)) {
		g_variant_dict_insert(result, "message", "s", "the warden turns you away");
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	}
	for (i = 0; i < w->taken->len; i++) {
		c = (Cargo *)g_ptr_array_index(w->taken, i);
		if (g_strcmp0(c->intent, intent) == 0 && g_strcmp0(c->taker, account) == 0) {
			if (c->item != NULL)
				g_variant_dict_insert_value(result, "item", lf_market_item_to_variant(c->item));
			else
				g_variant_dict_insert(result, "gold", "x", c->gold);
			g_variant_dict_insert(result, "cargo", "t", c->id);
			return LF_ONLINE_ESTATE_STATUS_OK;
		}
	}
	if (w->towed) {
		g_variant_dict_insert(result, "message", "s", "the warden took it to the yard");
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	}
	if (!within_reach(self, account, w->room, w->pos)) {
		g_variant_dict_insert(result, "message", "s", "you are too far from the wagon");
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	}
	c = NULL;
	for (i = 0; i < w->cargo->len; i++) {
		if (((Cargo *)g_ptr_array_index(w->cargo, i))->id == id) {
			c = (Cargo *)g_ptr_array_index(w->cargo, i);
			break;
		}
	}
	if (c == NULL)
		return LF_ONLINE_ESTATE_STATUS_NOT_FOUND;
	authority = item_authority(self);
	if (authority == NULL)
		return LF_ONLINE_ESTATE_STATUS_UNAVAILABLE;
	/* out of the wagon first: written before anyone receives it */
	(void)g_ptr_array_steal_index(w->cargo, i);
	g_free(c->intent);
	c->intent = g_strdup(intent);
	g_free(c->taker);
	c->taker = g_strdup(account);
	g_ptr_array_add(w->taken, c);
	while (w->taken->len > WAGON_TAKEN)
		g_ptr_array_remove_index(w->taken, 0);
	if (!save_wagons(self)) {
		(void)g_ptr_array_steal_index(w->taken, w->taken->len - 1);
		g_ptr_array_add(w->cargo, c);
		return LF_ONLINE_ESTATE_STATUS_FAILED;
	}
	if (c->item != NULL) {
		lf_server_item_authority_release_item(authority, account, c->item);
		g_variant_dict_insert_value(result, "item", lf_market_item_to_variant(c->item));
	} else {
		/* the gaps unit: coins to the taker's character */
		lf_server_item_authority_release_gold(authority, account, c->gold);
		g_variant_dict_insert(result, "gold", "x", c->gold);
	}
	g_variant_dict_insert(result, "cargo", "t", c->id);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

/*
 * hand_back:
 * A wagon leaving the warden's care (unparked, or fetched from the yard)
 * gives what it still holds back to its owner: the record of what was
 * handed back (with the intent, when the client sent one) replaces the
 * account's last one and is written with the warden record before the
 * items are released.  Returns the a{sv} handed back (floating), the
 * answer's "cargo".
 */
static GVariant *
hand_back(
	LfServerEstate *self,
	Wagon          *w,
	const gchar    *intent
){
	GVariantDict record;
	GVariant *cargo;

	cargo = g_variant_ref_sink(cargo_list(w->cargo, FALSE));
	g_variant_dict_init(&record, NULL);
	g_variant_dict_insert(&record, "intent", "s", intent != NULL ? intent : "");
	g_variant_dict_insert(&record, "wagon", "u", w->wagon);
	g_variant_dict_insert_value(&record, "cargo", cargo);
	g_hash_table_replace(self->returned, g_strdup(w->owner),
	                     g_variant_ref_sink(g_variant_dict_end(&record)));
	return cargo;
}

/* releases every item of a handed-back cargo to its owner */
static void
release_cargo(
	LfServerEstate *self,
	const gchar    *owner,
	GPtrArray      *cargo
){
	LfServerItemAuthority *authority;
	guint i;

	authority = item_authority(self);
	for (i = 0; authority != NULL && cargo != NULL && i < cargo->len; i++) {
		Cargo *c;

		c = (Cargo *)g_ptr_array_index(cargo, i);
		if (c->item != NULL)
			lf_server_item_authority_release_item(authority, owner, c->item);
		else
			lf_server_item_authority_release_gold(authority, owner, c->gold);
	}
}

/* a retried unpark or fetch: the cargo handed back with that intent */
static gboolean
returned_again(
	LfServerEstate *self,
	const gchar    *account,
	guint32         wagon,
	const gchar    *intent,
	GVariantDict   *result
){
	GVariant *record;
	g_autoptr(GVariant) cargo = NULL;
	const gchar *was;
	guint32 which;

	record = intent != NULL ? (GVariant *)g_hash_table_lookup(self->returned, account) : NULL;
	if (record == NULL || !g_variant_lookup(record, "intent", "&s", &was) || g_strcmp0(was, intent) != 0 ||
	    !g_variant_lookup(record, "wagon", "u", &which) || which != wagon)
		return FALSE;
	cargo = g_variant_lookup_value(record, "cargo", G_VARIANT_TYPE("aa{sv}"));
	if (cargo != NULL)
		g_variant_dict_insert_value(result, "cargo", cargo);
	g_variant_dict_insert(result, "wagon", "u", wagon);
	return TRUE;
}

static LfOnlineEstateStatus
do_open_wagon(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args,
	GVariantDict   *result
){
	const gchar *owner;
	gboolean keyed;
	guint32 wagon;
	Wagon *w;
	guint i;

	if (!g_variant_lookup(args, "owner", "&s", &owner) || !lf_online_account_is_valid(owner) ||
	    !g_variant_lookup(args, "wagon", "u", &wagon))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	w = find_wagon(self, owner, wagon);
	if (w == NULL)
		return LF_ONLINE_ESTATE_STATUS_NOT_FOUND;
	if (w->towed) {
		g_variant_dict_insert(result, "message", "s", "the warden took it to the yard");
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	}
	keyed = wagon_keyed(w, account);
	(void)i;
	if (!keyed) {
		g_variant_dict_insert(result, "message", "s", "the warden turns you away");
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	}
	if (!within_reach(self, account, w->room, w->pos)) {
		g_variant_dict_insert(result, "message", "s", "you are too far from the wagon");
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	}
	g_variant_dict_insert_value(result, "wagon", wagon_view(w));
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_unpark_wagon(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args,
	GVariantDict   *result
){
	g_autoptr(GVariant) cargo = NULL;
	g_autoptr(GPtrArray) held = NULL;
	const gchar *intent;
	guint32 wagon;
	Wagon *w;

	if (!g_variant_lookup(args, "wagon", "u", &wagon))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	if (!g_variant_lookup(args, "intent", "&s", &intent) || !intent_ok(intent))
		intent = NULL;
	w = find_wagon(self, account, wagon);
	if (w == NULL)
		return returned_again(self, account, wagon, intent, result) ? LF_ONLINE_ESTATE_STATUS_OK
		                                                             : LF_ONLINE_ESTATE_STATUS_NOT_FOUND;
	if (w->towed)
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	wagon_unpublish(self, w);
	cargo = hand_back(self, w, intent);
	held = g_ptr_array_ref(w->cargo);
	g_ptr_array_remove(self->wagons, w);
	if (!save_wagons(self))
		return LF_ONLINE_ESTATE_STATUS_FAILED;
	/* written: the owner has its goods back */
	release_cargo(self, account, held);
	g_variant_dict_insert_value(result, "cargo", cargo);
	g_variant_dict_insert(result, "wagon", "u", wagon);
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_retrieve_wagon(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *args,
	GVariantDict   *result
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *operation = NULL;
	const gchar *intent;
	guint32 wagon;
	Wagon *w;

	if (!g_variant_lookup(args, "wagon", "u", &wagon) ||
	    !g_variant_lookup(args, "intent", "&s", &intent) || !intent_ok(intent))
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	w = find_wagon(self, account, wagon);
	/* a retry after the wagon came back: its cargo answered again */
	if (w == NULL)
		return returned_again(self, account, wagon, intent, result) ? LF_ONLINE_ESTATE_STATUS_OK
		                                                             : LF_ONLINE_ESTATE_STATUS_NOT_FOUND;
	if (!w->towed)
		return LF_ONLINE_ESTATE_STATUS_REFUSED;
	operation = operation_id("retrieve", account, intent);
	if (w->fee > 0 &&
	    !lrg_mmo_market_transfer(self->market, account, LF_SERVER_ESTATE_TREASURY, "coins", w->fee,
	                             operation, &error))
		return status_from_error(error);
	g_variant_dict_insert(result, "room", "s", w->room);
	g_variant_dict_insert(result, "fee", "x", w->fee);
	{
		g_autoptr(GVariant) cargo = NULL;
		g_autoptr(GPtrArray) held = NULL;

		cargo = hand_back(self, w, intent);
		held = g_ptr_array_ref(w->cargo);
		g_ptr_array_remove(self->wagons, w);
		if (!save_wagons(self))
			return LF_ONLINE_ESTATE_STATUS_FAILED;
		release_cargo(self, account, held);
		g_variant_dict_insert_value(result, "cargo", cargo);
		g_variant_dict_insert(result, "wagon", "u", wagon);
	}
	return LF_ONLINE_ESTATE_STATUS_OK;
}

/* the warden tows wagons left too long */
static void
tow_wagons(LfServerEstate *self)
{
	gint64 limit;
	gint64 now;
	gboolean changed;
	guint i;

	now = lf_server_estate_get_time(self);
	limit = (gint64)lf_server_config_get_warden_tow_hours(self->config) * 3600;
	changed = FALSE;
	for (i = 0; i < self->wagons->len; i++) {
		g_autofree gchar *note = NULL;
		Wagon *w;

		w = (Wagon *)g_ptr_array_index(self->wagons, i);
		if (w->towed || now - w->parked < limit)
			continue;
		wagon_unpublish(self, w);
		w->towed = TRUE;
		w->fee = lf_server_config_get_warden_tow_fee(self->config);
		changed = TRUE;
		note = g_strdup_printf("your %s was towed to the yard (fee)", w->kind);
		inbox_note(self, w->owner, note, -w->fee);
	}
	if (changed)
		save_wagons(self);
}

/* ------------------------------------------------------------------ */
/* Summaries                                                          */

static GVariant *
venture_list(
	LfServerEstate *self,
	const gchar    *index
){
	g_autoptr(GVariant) ids = NULL;
	GVariantBuilder list;
	GVariantIter iter;
	const gchar *id;
	guint n;

	g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
	ids = lrg_mmo_holdings_list(self->holdings, index, NULL);
	if (ids == NULL)
		return g_variant_builder_end(&list);
	n = 0;
	g_variant_iter_init(&iter, ids);
	while (n < REPLY_LIMIT && g_variant_iter_next(&iter, "&s", &id)) {
		g_autoptr(GVariant) view = NULL;
		GVariantDict dict;

		view = lrg_mmo_holdings_get_venture(self->holdings, id, NULL);
		if (view == NULL)
			continue;
		g_variant_dict_init(&dict, view);
		g_variant_dict_insert(&dict, "venture", "s", id);
		g_variant_builder_add_value(&list, g_variant_dict_end(&dict));
		n++;
	}
	return g_variant_builder_end(&list);
}

static LfOnlineEstateStatus
do_summary(
	LfServerEstate *self,
	const gchar    *account,
	GVariantDict   *result
){
	g_autofree gchar *owner = NULL;
	g_autofree gchar *tenant = NULL;
	g_autofree gchar *manager = NULL;
	g_autofree gchar *investor = NULL;
	g_autoptr(GVariant) estate = NULL;
	GVariantBuilder businesses;
	GVariantBuilder wagons;
	GHashTableIter iter;
	gpointer value;
	guint i;

	owner = g_strconcat("owner/", account, NULL);
	tenant = g_strconcat("tenant/", account, NULL);
	manager = g_strconcat("manager/", account, NULL);
	investor = g_strconcat("investor/", account, NULL);
	g_variant_dict_insert_value(result, "deeds", deed_list(self, owner, -1, FALSE));
	g_variant_dict_insert_value(result, "tenancies", deed_list(self, tenant, -1, FALSE));
	g_variant_dict_insert_value(result, "ventures", venture_list(self, manager));
	g_variant_dict_insert_value(result, "stakes", venture_list(self, investor));

	g_variant_builder_init(&businesses, G_VARIANT_TYPE("aa{sv}"));
	g_hash_table_iter_init(&iter, self->businesses);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		g_autoptr(GVariant) base = NULL;
		Business *b;
		GVariantDict dict;

		b = (Business *)value;
		if (g_strcmp0(b->owner, account) != 0)
			continue;
		/* the dictionary only reads its base: a full reference, dropped here */
		base = g_variant_ref_sink(business_to_variant(b));
		g_variant_dict_init(&dict, base);
		g_variant_dict_insert(&dict, "deed", "s", b->deed);
		g_variant_builder_add_value(&businesses, g_variant_dict_end(&dict));
	}
	g_variant_dict_insert_value(result, "businesses", g_variant_builder_end(&businesses));

	g_variant_builder_init(&wagons, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->wagons->len; i++) {
		Wagon *w;

		w = (Wagon *)g_ptr_array_index(self->wagons, i);
		if (g_strcmp0(w->owner, account) == 0)
			g_variant_builder_add_value(&wagons, wagon_view(w));
	}
	g_variant_dict_insert_value(result, "wagons", g_variant_builder_end(&wagons));

	estate = lf_server_store_load_account_section(self->store, account, "estate", NULL);
	if (estate != NULL) {
		g_autoptr(GVariant) inbox = NULL;
		gint64 earned;

		inbox = g_variant_lookup_value(estate, "inbox", G_VARIANT_TYPE("a(sx)"));
		if (inbox != NULL)
			g_variant_dict_insert_value(result, "inbox", inbox);
		if (g_variant_lookup(estate, "earned", "x", &earned))
			g_variant_dict_insert(result, "earned", "x", earned);
	}
	g_variant_dict_insert(result, "week", "t", lf_server_estate_get_week(self));
	return LF_ONLINE_ESTATE_STATUS_OK;
}

static LfOnlineEstateStatus
do_market(
	LfServerEstate *self,
	GVariant       *args,
	GVariantDict   *result
){
	gint region;

	if (!g_variant_lookup(args, "region", "i", &region))
		region = -1;
	if (region < -1 || region >= LF_REGION_COUNT)
		return LF_ONLINE_ESTATE_STATUS_INVALID;
	g_variant_dict_insert_value(result, "sales", deed_list(self, "sales", region, TRUE));
	g_variant_dict_insert_value(result, "leases", deed_list(self, "leases", region, FALSE));
	g_variant_dict_insert_value(result, "ventures", venture_list(self, "ventures"));
	return LF_ONLINE_ESTATE_STATUS_OK;
}

/* ------------------------------------------------------------------ */
/* Requests                                                           */

gint
lf_server_estate_call(
	LfServerEstate  *self,
	const gchar     *account,
	guint            action,
	GVariant        *args,
	GVariant       **result
){
	g_autoptr(GVariant) owned = NULL;
	GVariantDict out;
	LfOnlineEstateStatus status;
	gint64 purse;

	g_return_val_if_fail(LF_IS_SERVER_ESTATE(self), LF_ONLINE_ESTATE_STATUS_FAILED);

	owned = args != NULL ? g_variant_ref_sink(args)
	                     : g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0));
	g_variant_dict_init(&out, NULL);

	if (!lf_server_config_get_estate_enabled(self->config) || !lf_online_account_is_valid(account) ||
	    action > LF_ONLINE_ESTATE_ACTION_LAST) {
		status = action > LF_ONLINE_ESTATE_ACTION_LAST ? LF_ONLINE_ESTATE_STATUS_INVALID
		                                               : LF_ONLINE_ESTATE_STATUS_UNAVAILABLE;
		goto done;
	}
	/* guests look; owning needs an account the realm keeps (an offline
	 * account is acted for by the server itself: tests, server mods) */
	if (lf_server_get_player_display_name(self->server, account) != NULL &&
	    lf_server_is_player_guest(self->server, account) && action != LF_ONLINE_ESTATE_ACTION_SUMMARY &&
	    action != LF_ONLINE_ESTATE_ACTION_MARKET && action != LF_ONLINE_ESTATE_ACTION_APPRAISE) {
		status = LF_ONLINE_ESTATE_STATUS_UNAVAILABLE;
		g_variant_dict_insert(&out, "message", "s", "guests cannot own property; log in with an account");
		goto done;
	}

	switch ((LfOnlineEstateAction)action) {
	case LF_ONLINE_ESTATE_ACTION_SUMMARY:
		status = do_summary(self, account, &out);
		break;
	case LF_ONLINE_ESTATE_ACTION_MARKET:
		status = do_market(self, owned, &out);
		break;
	case LF_ONLINE_ESTATE_ACTION_APPRAISE:
		status = do_appraise(self, account, owned, &out);
		break;
	case LF_ONLINE_ESTATE_ACTION_CLAIM:
		status = do_claim(self, account, owned, &out);
		break;
	case LF_ONLINE_ESTATE_ACTION_SELL:
		status = do_sell(self, account, owned, &out);
		break;
	case LF_ONLINE_ESTATE_ACTION_CANCEL_SALE:
		status = do_cancel_sale(self, account, owned);
		break;
	case LF_ONLINE_ESTATE_ACTION_BUY:
		status = do_buy(self, account, owned);
		break;
	case LF_ONLINE_ESTATE_ACTION_OFFER_LEASE:
		status = do_offer_lease(self, account, owned);
		break;
	case LF_ONLINE_ESTATE_ACTION_TAKE_LEASE:
		status = do_take_lease(self, account, owned);
		break;
	case LF_ONLINE_ESTATE_ACTION_END_LEASE:
		status = do_end_lease(self, account, owned);
		break;
	case LF_ONLINE_ESTATE_ACTION_OPEN_BUSINESS:
		status = do_open_business(self, account, owned, &out);
		break;
	case LF_ONLINE_ESTATE_ACTION_HIRE:
		status = do_hire(self, account, owned, &out);
		break;
	case LF_ONLINE_ESTATE_ACTION_FIRE:
		status = do_fire(self, account, owned);
		break;
	case LF_ONLINE_ESTATE_ACTION_SET_BUSINESS:
		status = do_set_business(self, account, owned);
		break;
	case LF_ONLINE_ESTATE_ACTION_CLOSE_BUSINESS:
		status = do_close_business(self, account, owned);
		break;
	case LF_ONLINE_ESTATE_ACTION_OPEN_VENTURE:
		status = do_open_venture(self, account, owned, &out);
		break;
	case LF_ONLINE_ESTATE_ACTION_INVEST:
		status = do_invest(self, account, owned);
		break;
	case LF_ONLINE_ESTATE_ACTION_PAY_DIVIDEND:
		status = do_pay_dividend(self, account, owned, &out);
		break;
	case LF_ONLINE_ESTATE_ACTION_CLOSE_VENTURE:
		status = do_close_venture(self, account, owned);
		break;
	case LF_ONLINE_ESTATE_ACTION_PARK_WAGON:
		status = do_park_wagon(self, account, owned, &out);
		break;
	case LF_ONLINE_ESTATE_ACTION_WAGON_KEY:
		status = do_wagon_key(self, account, owned);
		break;
	case LF_ONLINE_ESTATE_ACTION_OPEN_WAGON:
		status = do_open_wagon(self, account, owned, &out);
		break;
	case LF_ONLINE_ESTATE_ACTION_UNPARK_WAGON:
		status = do_unpark_wagon(self, account, owned, &out);
		break;
	case LF_ONLINE_ESTATE_ACTION_RETRIEVE_WAGON:
		status = do_retrieve_wagon(self, account, owned, &out);
		break;
	/* the M18 integration: the cargo the realm holds */
	case LF_ONLINE_ESTATE_ACTION_LOAD_WAGON:
		status = do_load_wagon(self, account, owned, &out);
		break;
	case LF_ONLINE_ESTATE_ACTION_TAKE_CARGO:
		status = do_take_cargo(self, account, owned, &out);
		break;
	default:
		status = LF_ONLINE_ESTATE_STATUS_INVALID;
		break;
	}

done:
	/* every reply carries the purse as it is now */
	purse = lf_online_account_is_valid(account) ? lf_server_estate_get_purse(self, account) : -1;
	if (purse >= 0)
		g_variant_dict_insert(&out, "purse", "x", purse);
	if (result != NULL)
		*result = g_variant_ref_sink(g_variant_dict_end(&out));
	else
		g_variant_dict_clear(&out);
	return (gint)status;
}

void
lf_server_estate_handle(
	LfServerEstate *self,
	const gchar    *account,
	GVariant       *payload
){
	g_autoptr(GVariant) args = NULL;
	g_autoptr(GVariant) result = NULL;
	guint64 id;
	guint32 action;
	gint status;

	g_return_if_fail(LF_IS_SERVER_ESTATE(self));
	g_return_if_fail(payload != NULL);

	g_variant_get(payload, "(tu@a{sv})", &id, &action, &args);
	status = lf_server_estate_call(self, account, action, args, &result);
	if (!lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_ESTATE_REPLY,
	                       g_variant_new("(tuu@a{sv})", id, action, (guint32)status, result)))
		g_debug("estate: no reply to %s", account);
}

/* ------------------------------------------------------------------ */
/* The sweep                                                          */

/* rent of every lease due now */
static void
collect_rents(LfServerEstate *self)
{
	g_autoptr(GVariant) ids = NULL;
	GVariantIter iter;
	const gchar *id;
	guint arrears;

	ids = lrg_mmo_holdings_list(self->holdings, "leases", NULL);
	if (ids == NULL)
		return;
	arrears = lf_server_config_get_estate_arrears(self->config);
	g_variant_iter_init(&iter, ids);
	while (g_variant_iter_next(&iter, "&s", &id)) {
		g_autoptr(GVariant) before = NULL;
		g_autoptr(GVariant) after = NULL;
		g_autoptr(GError) error = NULL;
		LfServerBuilding facts = { 0, 0, 0, 0, 0, 0, 0, NULL };
		const gchar *owner;
		gint64 earned_before;
		gint64 earned_after;
		gint settled;

		before = lrg_mmo_holdings_get_deed(self->holdings, id, NULL);
		if (before == NULL || !g_variant_lookup(before, "earned", "x", &earned_before))
			continue;
		settled = lrg_mmo_holdings_collect(self->holdings, id, arrears, &error);
		if (settled < 0) {
			g_warning("estate: rent of %s: %s", id, error->message);
			continue;
		}
		if (settled == 0)
			continue;
		after = lrg_mmo_holdings_get_deed(self->holdings, id, NULL);
		if (after == NULL || !g_variant_lookup(after, "earned", "x", &earned_after) ||
		    !g_variant_lookup(after, "owner", "&s", &owner))
			continue;
		if (earned_after > earned_before && deed_facts(after, &facts)) {
			g_autofree gchar *note = NULL;

			note = g_strdup_printf("rent of %s", facts.name);
			inbox_note(self, owner, note, earned_after - earned_before);
		}
		building_clear(&facts);
	}
}

void
lf_server_estate_sweep(LfServerEstate *self)
{
	g_autoptr(GPtrArray) due = NULL;
	GHashTableIter iter;
	gpointer value;
	guint64 week;
	gint64 now;
	guint i;

	g_return_if_fail(LF_IS_SERVER_ESTATE(self));

	if (!lf_server_config_get_estate_enabled(self->config))
		return;
	/* the wagons follow the players at every pass, and so do the staff (G2) */
	publish_wagons(self);
	publish_staff(self);
	now = lf_server_estate_get_time(self);
	if (self->last_sweep != 0 && now >= self->last_sweep && now - self->last_sweep < SWEEP_SECONDS)
		return;
	self->last_sweep = now;
	self->sweeps++;

	collect_rents(self);

	/* every business's due weeks; closing removes from the table */
	week = lf_server_estate_get_week(self);
	due = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&iter, self->businesses);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (((Business *)value)->week < week)
			g_ptr_array_add(due, g_strdup(((Business *)value)->deed));
	for (i = 0; i < due->len; i++) {
		guint runs;

		runs = 0;
		while (runs < CATCH_UP_WEEKS) {
			Business *b;

			b = business_of(self, g_ptr_array_index(due, i));
			if (b == NULL || b->week >= week)
				break;
			/* a week older than the catch-up window is skipped, not paid */
			if (week - b->week > CATCH_UP_WEEKS)
				b->week = week - CATCH_UP_WEEKS;
			business_run_week(self, b, b->week);
			runs++;
		}
	}

	tow_wagons(self);
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

static void
load_businesses(LfServerEstate *self)
{
	g_autoptr(GVariant) section = NULL;
	g_autoptr(GVariant) ids = NULL;
	GVariantIter iter;
	const gchar *id;

	section = lf_server_store_load_realm_section(self->store, "estate", NULL);
	if (section == NULL)
		return;
	ids = g_variant_lookup_value(section, "businesses", G_VARIANT_TYPE_STRING_ARRAY);
	if (ids == NULL)
		return;
	g_variant_iter_init(&iter, ids);
	while (g_variant_iter_next(&iter, "&s", &id)) {
		g_autoptr(GVariant) record = NULL;
		g_autoptr(GError) error = NULL;
		Business *b;

		record = lf_server_store_load_business(self->store, id, &error);
		if (record == NULL) {
			g_warning("estate: business %s: %s", id, error->message);
			continue;
		}
		b = business_from_variant(id, record);
		if (b == NULL) {
			g_warning("estate: business %s: a record that does not hold together", id);
			continue;
		}
		if (!b->open) {
			business_free(b);
			continue;
		}
		g_hash_table_replace(self->businesses, g_strdup(id), b);
	}
}

static void
load_wagons(LfServerEstate *self)
{
	g_autoptr(GVariant) section = NULL;
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GError) error = NULL;
	GVariantIter iter;
	GVariant *entry;

	section = lf_server_store_load_wagons(self->store, &error);
	if (section == NULL) {
		if (!g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND))
			g_warning("estate: the warden's record: %s", error->message);
		return;
	}
	g_variant_lookup(section, "next", "t", &self->next_wagon);
	{
		g_autoptr(GVariant) returned = NULL;

		returned = g_variant_lookup_value(section, "returned", G_VARIANT_TYPE_VARDICT);
		if (returned != NULL) {
			GVariantIter ri;
			const gchar *who;
			GVariant *what;

			g_variant_iter_init(&ri, returned);
			while (g_variant_iter_next(&ri, "{&sv}", &who, &what)) {
				if (lf_online_account_is_valid(who) && g_variant_is_of_type(what, G_VARIANT_TYPE_VARDICT))
					g_hash_table_replace(self->returned, g_strdup(who), g_variant_ref(what));
				g_variant_unref(what);
			}
		}
	}
	list = g_variant_lookup_value(section, "wagons", G_VARIANT_TYPE("aa{sv}"));
	if (list == NULL)
		return;
	g_variant_iter_init(&iter, list);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) keys = NULL;
		g_autoptr(GVariant) position = NULL;
		const gchar *owner;
		const gchar *name;
		const gchar *kind;
		const gchar *room;
		Wagon *w;
		GVariantIter ki;
		const gchar *key;

		if (!g_variant_lookup(entry, "owner", "&s", &owner) || !lf_online_account_is_valid(owner) ||
		    !g_variant_lookup(entry, "kind", "&s", &kind) || !g_variant_lookup(entry, "room", "&s", &room) ||
		    !lf_online_room_key_parse(room, NULL, NULL, NULL) || self->wagons->len >= REALM_WAGONS) {
			g_variant_unref(entry);
			continue;
		}
		w = g_new0(Wagon, 1);
		w->owner = g_strdup(owner);
		w->owner_name = g_strdup(g_variant_lookup(entry, "owner-name", "&s", &name) ? name : owner);
		w->kind = g_strdup(kind);
		w->room = g_strdup(room);
		g_variant_lookup(entry, "wagon", "u", &w->wagon);
		position = g_variant_lookup_value(entry, "position", G_VARIANT_TYPE("(ddd)"));
		if (position != NULL)
			g_variant_get(position, "(ddd)", &w->pos[0], &w->pos[1], &w->pos[2]);
		g_variant_lookup(entry, "yaw", "d", &w->yaw);
		g_variant_lookup(entry, "parked", "x", &w->parked);
		g_variant_lookup(entry, "towed", "b", &w->towed);
		g_variant_lookup(entry, "fee", "x", &w->fee);
		w->fee = MAX(w->fee, 0);
		w->keys = g_ptr_array_new_with_free_func(g_free);
		keys = g_variant_lookup_value(entry, "keys", G_VARIANT_TYPE_STRING_ARRAY);
		if (keys != NULL) {
			g_variant_iter_init(&ki, keys);
			while (g_variant_iter_next(&ki, "&s", &key) && w->keys->len < WAGON_KEYS)
				if (lf_online_account_is_valid(key))
					g_ptr_array_add(w->keys, g_strdup(key));
		}
		{
			g_autoptr(GVariant) cargo = NULL;
			g_autoptr(GVariant) taken = NULL;
			guint j;

			/* v2: what the realm holds in it (a v1 wagon converted holds nothing) */
			cargo = g_variant_lookup_value(entry, "cargo", G_VARIANT_TYPE("aa{sv}"));
			taken = g_variant_lookup_value(entry, "taken", G_VARIANT_TYPE("aa{sv}"));
			w->cargo = cargo_from_variant(cargo);
			w->taken = cargo_from_variant(taken);
			if (!g_variant_lookup(entry, "next-cargo", "t", &w->next_cargo))
				w->next_cargo = 1;
			for (j = 0; j < w->cargo->len; j++)
				w->next_cargo = MAX(w->next_cargo, ((Cargo *)g_ptr_array_index(w->cargo, j))->id + 1);
		}
		w->id = g_strdup_printf("w%u", self->wagons->len + 1);
		w->object = WAGON_OBJECT_BASE + self->wagons->len + 1;
		g_ptr_array_add(self->wagons, w);
		g_variant_unref(entry);
	}
	/* object ids above every loaded one */
	self->next_wagon = MAX(self->next_wagon, (guint64)self->wagons->len);
}

static void
lf_server_estate_dispose(GObject *object)
{
	LfServerEstate *self;

	self = LF_SERVER_ESTATE(object);
	if (self->server != NULL && self->joined != 0)
		g_signal_handler_disconnect(self->server, self->joined);
	self->joined = 0;
	g_clear_object(&self->holdings);
	g_clear_object(&self->market);
	g_clear_object(&self->model);
	g_clear_object(&self->authority);
	G_OBJECT_CLASS(lf_server_estate_parent_class)->dispose(object);
}

static void
lf_server_estate_finalize(GObject *object)
{
	LfServerEstate *self;

	self = LF_SERVER_ESTATE(object);
	g_clear_pointer(&self->businesses, g_hash_table_unref);
	g_clear_pointer(&self->wagons, g_ptr_array_unref);
	g_clear_pointer(&self->returned, g_hash_table_unref);
	g_clear_pointer(&self->staff_shown, g_hash_table_unref);
	G_OBJECT_CLASS(lf_server_estate_parent_class)->finalize(object);
}

static void
lf_server_estate_class_init(LfServerEstateClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_server_estate_dispose;
	object_class->finalize = lf_server_estate_finalize;
}

static void
lf_server_estate_init(LfServerEstate *self)
{
	self->businesses = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, business_free);
	self->wagons = g_ptr_array_new_with_free_func(wagon_free);
	self->staff_shown = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->returned = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                       (GDestroyNotify)g_variant_unref);
}

LfServerEstate *
lf_server_estate_new(
	LfServer  *server,
	GError   **error
){
	g_autoptr(LfServerEstate) self = NULL;
	LrgMmoStore *backend;
	guint64 seed;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);

	self = (LfServerEstate *)g_object_new(LF_TYPE_SERVER_ESTATE, NULL);
	self->server = server;
	self->store = lf_server_get_store(server);
	self->config = lf_server_get_config(server);
	backend = LRG_MMO_STORE(lf_server_store_get_backend(self->store));
	self->holdings = lrg_mmo_holdings_new(backend);
	self->market = lrg_mmo_market_new(backend);
	/* the realm's market and demand: seeded by the realm's name, so a
	 * restart (or another server on the same store) agrees */
	seed = lf_estate_market_hash(g_str_hash(lf_server_get_realm_name(server)), 0x45535441u, 0, 0);
	self->model = lf_estate_new(seed);
	self->authority = LF_SERVER_ESTATE_AUTHORITY(lf_server_estate_rules_new());
	load_businesses(self);
	load_wagons(self);
	self->joined = g_signal_connect(server, "player-joined", G_CALLBACK(on_player_joined), self);
	(void)error;
	return g_steal_pointer(&self);
}

void
lf_server_estate_set_authority(
	LfServerEstate          *self,
	LfServerEstateAuthority *authority
){
	g_return_if_fail(LF_IS_SERVER_ESTATE(self));

	g_clear_object(&self->authority);
	self->authority = authority != NULL ? (LfServerEstateAuthority *)g_object_ref(authority)
	                                    : LF_SERVER_ESTATE_AUTHORITY(lf_server_estate_rules_new());
}

void
lf_server_estate_set_clock(
	LfServerEstate *self,
	gint64          now
){
	g_return_if_fail(LF_IS_SERVER_ESTATE(self));
	self->clock = MAX(now, 0);
	lrg_mmo_holdings_set_clock(self->holdings, self->clock);
}

gboolean
lf_server_estate_grant(
	LfServerEstate  *self,
	const gchar     *account,
	gint64           coins,
	const gchar     *operation,
	GError         **error
){
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_SERVER_ESTATE(self), FALSE);

	if (!lf_online_account_is_valid(account) || coins <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "estate: bad grant");
		return FALSE;
	}
	if (!lrg_mmo_market_grant(self->market, account, "coins", coins, operation, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "estate: grant: %s", local->message);
		return FALSE;
	}
	return TRUE;
}

gint64
lf_server_estate_get_purse(
	LfServerEstate *self,
	const gchar    *account
){
	g_return_val_if_fail(LF_IS_SERVER_ESTATE(self), -1);
	return lrg_mmo_holdings_get_coins(self->holdings, account, NULL);
}

guint
lf_server_estate_get_business_count(LfServerEstate *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ESTATE(self), 0);
	return g_hash_table_size(self->businesses);
}

guint
lf_server_estate_get_wagon_count(LfServerEstate *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ESTATE(self), 0);
	return self->wagons->len;
}

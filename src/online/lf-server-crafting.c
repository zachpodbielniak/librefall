/*
 * lf-server-crafting.c - online professions, the notice board and
 * crafting orders on the realm server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.2.  The ledger is the market's (a second LrgMmoMarket on
 * the same store, on the market's clock): coins are the purse, realm
 * materials are "m-MATERIAL-TIER" balances, a crafted item is a product
 * ticket minted as a unique item, an order is a libregnum work order.
 * This file keeps what the ledger does not:
 *   - each account's realm professions (an LfProfessions without a
 *     session) in its crafter record, with a journal of results by
 *     intent and the last gather time per node kind;
 *   - the board record: the open orders for browsing.
 *
 * A request that changes both the professions (a skill-up) and the
 * ledger is planned first: the crafter record is written with the new
 * professions and a "planned" journal entry naming the ledger operation
 * and its arguments, the account is named in the realm's "crafting"
 * section, then the ledger operation runs (one commit, its id derived
 * from the account and the intent, so it runs at most once), then the
 * deliveries, then the entry is marked "applied".  The start finishes
 * every planned entry: an operation already committed is followed by its
 * deliveries, one not committed is run now (or marked failed when the
 * ledger refuses it, e.g. the claim lapsed meanwhile).  Deliveries of a
 * ticket are written once (only to the ledger's owner, not when a
 * mailbox entry holds it already).
 *
 * An order is written to the board "pending" before the ledger creates
 * it; at the start a pending entry without a ledger order is dropped
 * (nothing was escrowed), and entries whose ledger order closed are
 * finished (a fulfilled order's ticket delivered) and dropped.
 */

#include "librefall.h"

#include <math.h>
#include "professions/lf-professions-private.h"
#include "online/lf-server-world-private.h"

#include <string.h>
#include <libregnum.h>

/* the board record's name */
#define BOARD_NAME "realm"

/* the definition of every product ticket in the ledger */
#define TICKET_DEFINITION "crafted"

/* the most pending intents one RESOLVE names */
#define RESOLVE_MAX (64)

/* the most orders one board reply carries */
#define BOARD_PAGE (100)

typedef struct {
	LfProfessions *professions;
	GPtrArray     *journal;     /* GVariant* a{sv}, oldest first */
	GHashTable    *gathered;    /* node -> gint64* last gather (market clock) */
} Crafter;

typedef struct {
	gchar    *id;
	gchar    *requester;
	gchar    *requester_name;
	gchar    *recipe;
	gchar    *profession;
	gchar    *crafter;          /* the only account that may claim, "" for anyone */
	gchar    *worker;           /* "" for none */
	gchar    *worker_name;
	gchar    *note;
	GVariant *materials;        /* a{sx}: the escrow */
	gint64    fee;
	gint64    created;
	gint64    expiry;
	gint64    claimed_until;
	guint     cut;
	gboolean  pending;          /* written, not yet created in the ledger */
} Order;

typedef struct {
	gdouble tokens;
	gint64  last_us;
} Bucket;

struct _LfServerCrafting {
	GObject             parent_instance;
	LfServer           *server;     /* borrowed: the server owns this */
	LfServerStore      *store;
	LfServerConfig     *config;
	LfServerMarket     *market;     /* borrowed: the server owns it */
	LrgMmoMarket       *ledger;
	LfProfessionsTable *table;
	LfRandom           *random;
	GHashTable         *crafters;   /* account -> Crafter* */
	GPtrArray          *orders;     /* Order* */
	GHashTable         *pending;    /* accounts with planned entries (set) */
	GHashTable         *buckets;    /* account -> Bucket* */
	gint64              last_sweep;
	gchar              *nonce;
	guint64             serial;
	/* the integration's seam: where gathers and crafts happen */
	LfServerCraftingWorld *world;  /* owned, nullable */
	GHashTable         *rooms;      /* room key -> GVariant description (NULL: unknown) */
	GHashTable         *placed;     /* the gaps unit: room key -> GArray of PlacedStation */
	GHashTable         *spots;      /* "room#spot" -> gint64*: when it has grown back (Unix s) */
};

G_DEFINE_FINAL_TYPE(LfServerCrafting, lf_server_crafting, G_TYPE_OBJECT)

static GVariant *crafter_sections(Crafter *crafter);
static void do_import(LfServerCrafting *self, const gchar *account, guint64 request, Crafter *crafter,
                      GVariant *args);

/* ------------------------------------------------------------------ */
/* Small helpers                                                      */

static void
crafter_free(gpointer data)
{
	Crafter *crafter;

	crafter = (Crafter *)data;
	g_clear_object(&crafter->professions);
	g_ptr_array_unref(crafter->journal);
	g_hash_table_unref(crafter->gathered);
	g_free(crafter);
}

static void
order_free(gpointer data)
{
	Order *order;

	order = (Order *)data;
	g_free(order->id);
	g_free(order->requester);
	g_free(order->requester_name);
	g_free(order->recipe);
	g_free(order->profession);
	g_free(order->crafter);
	g_free(order->worker);
	g_free(order->worker_name);
	g_free(order->note);
	g_clear_pointer(&order->materials, g_variant_unref);
	g_free(order);
}

/* "PREFIX-<40 hex>": a durable operation id from the parts of an intent */
static gchar *
derived_id(
	const gchar *prefix,
	const gchar *account,
	const gchar *what
){
	g_autofree gchar *text = NULL;
	g_autofree gchar *digest = NULL;

	text = g_strdup_printf("%s/%s", account, what);
	digest = g_compute_checksum_for_string(G_CHECKSUM_SHA1, text, -1);
	return g_strdup_printf("%s-%s", prefix, digest);
}

/* an operation id never reused: the process nonce and a serial */
static gchar *
fresh_operation(
	LfServerCrafting *self,
	const gchar      *prefix
){
	g_autofree gchar *what = NULL;

	self->serial++;
	what = g_strdup_printf("%s/%" G_GUINT64_FORMAT, self->nonce, self->serial);
	return derived_id(prefix, "server", what);
}

static gint64
now_seconds(LfServerCrafting *self)
{
	return lf_server_market_now(self->market);
}

static gint64
ledger_clock(gpointer user_data)
{
	return now_seconds(LF_SERVER_CRAFTING(user_data));
}

static const gchar *
player_name(
	LfServerCrafting *self,
	const gchar      *account
){
	const gchar *name;

	name = lf_server_get_player_display_name(self->server, account);
	return name != NULL ? name : account;
}

/* an intent from the request: valid, else NULL */
static const gchar *
intent_of(GVariant *args)
{
	const gchar *intent;

	if (!g_variant_lookup(args, "intent", "&s", &intent) || !lf_online_account_is_valid(intent) ||
	    strlen(intent) > 32)
		return NULL;
	return intent;
}

static LfMarketStatus
ledger_status(GError *error)
{
	if (error == NULL || error->domain != G_IO_ERROR)
		return LF_MARKET_STATUS_FAILED;
	switch (error->code) {
	case G_IO_ERROR_NO_SPACE:
		return LF_MARKET_STATUS_INSUFFICIENT;
	case G_IO_ERROR_PERMISSION_DENIED:
		return LF_MARKET_STATUS_DENIED;
	case G_IO_ERROR_NOT_FOUND:
		return LF_MARKET_STATUS_NOT_FOUND;
	case G_IO_ERROR_INVALID_ARGUMENT:
		return LF_MARKET_STATUS_INVALID;
	default:
		return LF_MARKET_STATUS_FAILED;
	}
}

/* ------------------------------------------------------------------ */
/* Replies                                                            */

static void
send_reply(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	LfCraftAction     action,
	LfMarketStatus    status,
	GVariant         *body
){
	GVariant *owned;

	owned = body != NULL ? body : g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0);
	lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_CRAFT_REPLY,
	                  g_variant_new("(tuu@a{sv})", request, (guint32)action, (guint32)status, owned));
}

static void
refuse(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	LfCraftAction     action,
	LfMarketStatus    status,
	const gchar      *message
){
	GVariantDict body;

	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "message", "s", message != NULL ? message : "");
	send_reply(self, account, request, action, status, g_variant_dict_end(&body));
}

/* a pushed event to a player who is online */
static void
notify(
	LfServerCrafting *self,
	const gchar      *account,
	const gchar      *kind,
	const gchar      *order,
	const gchar      *text
){
	GVariantDict body;

	if (account == NULL || lf_server_get_player_display_name(self->server, account) == NULL)
		return;
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "kind", "s", kind);
	g_variant_dict_insert(&body, "order", "s", order != NULL ? order : "");
	g_variant_dict_insert(&body, "text", "s", text);
	send_reply(self, account, 0, LF_CRAFT_ACTION_NOTIFY, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
}

/* ------------------------------------------------------------------ */
/* Realm materials                                                    */

/* the tiers a realm material may have */
#define FIRST_TIER (LF_ITEM_TIER_POOR)
#define LAST_TIER  (LF_ITEM_TIER_LEGENDARY)

gint64
lf_server_crafting_get_materials(
	LfServerCrafting *self,
	const gchar      *account,
	const gchar      *material,
	LfItemTier        tier
){
	g_autofree gchar *resource = NULL;
	g_autoptr(GError) error = NULL;
	gint64 count;

	g_return_val_if_fail(LF_IS_SERVER_CRAFTING(self), -1);

	resource = lf_craft_material_resource(material, tier);
	if (resource == NULL || !lf_online_account_is_valid(account))
		return -1;
	count = lrg_mmo_market_get_balance(self->ledger, account, resource, &error);
	if (count < 0)
		g_warning("online crafting: materials of %s: %s", account, error->message);
	return count;
}

gboolean
lf_server_crafting_grant_materials(
	LfServerCrafting  *self,
	const gchar       *account,
	const gchar       *material,
	LfItemTier         tier,
	gint64             count,
	const gchar       *operation,
	GError           **error
){
	g_autofree gchar *resource = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_SERVER_CRAFTING(self), FALSE);

	resource = lf_craft_material_resource(material, tier);
	if (resource == NULL || lf_professions_table_find_material(self->table, material) == NULL || count <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "no such material to grant");
		return FALSE;
	}
	if (!lrg_mmo_market_grant(self->ledger, account, resource, count, operation, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "grant: %s", local->message);
		return FALSE;
	}
	return TRUE;
}

/* every realm material the account holds: aa{sv} for replies */
static GVariant *
materials_view(
	LfServerCrafting *self,
	const gchar      *account
){
	const LfPtData *data;
	GVariantBuilder list;
	guint i;
	gint tier;

	data = lf_professions_table_get_data(self->table);
	g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < data->materials->len; i++) {
		const LfPtMaterial *m = (const LfPtMaterial *)g_ptr_array_index(data->materials, i);

		for (tier = FIRST_TIER; tier <= LAST_TIER; tier++) {
			gint64 count;
			GVariantDict entry;

			count = lf_server_crafting_get_materials(self, account, m->id, (LfItemTier)tier);
			if (count <= 0)
				continue;
			g_variant_dict_init(&entry, NULL);
			g_variant_dict_insert(&entry, "material", "s", m->id);
			g_variant_dict_insert(&entry, "name", "s", m->name);
			g_variant_dict_insert(&entry, "tier", "s", lf_enum_to_nick(LF_TYPE_ITEM_TIER, tier));
			g_variant_dict_insert(&entry, "count", "x", count);
			g_variant_builder_add_value(&list, g_variant_dict_end(&entry));
		}
	}
	return g_variant_builder_end(&list);
}

/* the bag's contents as ledger resources (a{sx}); empty bags give NULL */
static GVariant *
bag_resources(LfMaterialsBag *bag)
{
	g_auto(GStrv) materials = NULL;
	GVariantBuilder builder;
	guint n;
	guint i;
	gint tier;

	materials = lf_materials_bag_get_materials(bag);
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sx}"));
	n = 0;
	for (i = 0; materials[i] != NULL; i++) {
		for (tier = FIRST_TIER; tier <= LAST_TIER; tier++) {
			g_autofree gchar *resource = NULL;
			gint count;

			count = lf_materials_bag_get_count(bag, materials[i], (LfItemTier)tier);
			resource = count > 0 ? lf_craft_material_resource(materials[i], (LfItemTier)tier) : NULL;
			if (resource == NULL)
				continue;
			g_variant_builder_add(&builder, "{sx}", resource, (gint64)count);
			n++;
		}
	}
	if (n == 0) {
		g_variant_builder_clear(&builder);
		return NULL;
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* fills @bag with what the account holds of @recipe's reagents (every
 * tier), so the professions take the best tiers first */
static void
bag_fill_reagents(
	LfServerCrafting *self,
	LfMaterialsBag   *bag,
	const gchar      *account,
	const LfPtRecipe *r
){
	guint i;
	gint tier;

	lf_materials_bag_clear(bag);
	for (i = 0; i < r->reagents->len; i++) {
		const LfPtYield *y = (const LfPtYield *)g_ptr_array_index(r->reagents, i);

		for (tier = FIRST_TIER; tier <= LAST_TIER; tier++) {
			gint64 count;

			count = lf_server_crafting_get_materials(self, account, y->material, (LfItemTier)tier);
			if (count > 0 && lf_materials_bag_get_count(bag, y->material, (LfItemTier)tier) == 0)
				lf_materials_bag_add(bag, y->material, (LfItemTier)tier, (gint)MIN(count, (gint64)G_MAXINT));
		}
	}
}

/* a{sx} of @before minus @after: what a craft took from the bag */
static GVariant *
taken_resources(
	GVariant *before,
	GVariant *after
){
	GVariantBuilder builder;
	GVariantIter iter;
	const gchar *resource;
	gint64 count;
	guint n;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sx}"));
	n = 0;
	if (before != NULL) {
		g_variant_iter_init(&iter, before);
		while (g_variant_iter_next(&iter, "{&sx}", &resource, &count)) {
			gint64 left;

			if (after == NULL || !g_variant_lookup(after, resource, "x", &left))
				left = 0;
			if (count > left) {
				g_variant_builder_add(&builder, "{sx}", resource, count - left);
				n++;
			}
		}
	}
	if (n == 0) {
		g_variant_builder_clear(&builder);
		return NULL;
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* ------------------------------------------------------------------ */
/* Crafter records                                                    */

static Crafter *
crafter_load(
	LfServerCrafting  *self,
	const gchar       *account,
	GError           **error
){
	g_autoptr(GVariant) sections = NULL;
	g_autoptr(GVariant) section = NULL;
	g_autoptr(GError) local = NULL;
	Crafter *crafter;

	crafter = (Crafter *)g_hash_table_lookup(self->crafters, account);
	if (crafter != NULL)
		return crafter;
	if (!lf_online_account_is_valid(account)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bad account");
		return NULL;
	}
	crafter = g_new0(Crafter, 1);
	crafter->professions = lf_professions_new(self->table);
	/* the realm has no world: every station counts as at hand */
	lf_professions_set_stations_anywhere(crafter->professions, TRUE);
	crafter->journal = g_ptr_array_new_with_free_func((GDestroyNotify)g_variant_unref);
	crafter->gathered = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);

	sections = lf_server_store_load_record(self->store, LF_SERVER_RECORD_CRAFTER, account, &local);
	if (sections == NULL && !g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND)) {
		crafter_free(crafter);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	if (sections != NULL)
		section = g_variant_lookup_value(sections, "professions", G_VARIANT_TYPE_VARDICT);
	if (section != NULL) {
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) journal = NULL;
		g_autoptr(GVariant) gathered = NULL;

		state = g_variant_lookup_value(section, "state", G_VARIANT_TYPE_VARDICT);
		if (state != NULL && !lf_professions_restore_state(crafter->professions, state, error)) {
			crafter_free(crafter);
			return NULL;
		}
		journal = g_variant_lookup_value(section, "journal", G_VARIANT_TYPE("aa{sv}"));
		if (journal != NULL) {
			GVariantIter iter;
			GVariant *entry;

			g_variant_iter_init(&iter, journal);
			while ((entry = g_variant_iter_next_value(&iter)) != NULL)
				g_ptr_array_add(crafter->journal, entry);
		}
		gathered = g_variant_lookup_value(section, "gathered", G_VARIANT_TYPE("a{sx}"));
		if (gathered != NULL) {
			GVariantIter iter;
			const gchar *node;
			gint64 when;

			g_variant_iter_init(&iter, gathered);
			while (g_variant_iter_next(&iter, "{&sx}", &node, &when))
				g_hash_table_replace(crafter->gathered, g_strdup(node), g_memdup2(&when, sizeof(when)));
		}
	}
	/* the realm materials are the ledger's: the bag stays empty */
	lf_materials_bag_clear(lf_professions_get_bag(crafter->professions));
	g_hash_table_replace(self->crafters, g_strdup(account), crafter);
	return crafter;
}

static gboolean
crafter_save(
	LfServerCrafting  *self,
	const gchar       *account,
	Crafter           *crafter,
	GError           **error
){
	return lf_server_store_save_record(self->store, LF_SERVER_RECORD_CRAFTER, account,
	                                   crafter_sections(crafter), error);
}

/* the crafter record's sections as stored (floating) */
static GVariant *
crafter_sections(Crafter *crafter)
{
	GVariantBuilder journal;
	GVariantBuilder gathered;
	GVariantDict section;
	GVariantDict sections;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_variant_builder_init(&journal, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < crafter->journal->len; i++)
		g_variant_builder_add_value(&journal, (GVariant *)g_ptr_array_index(crafter->journal, i));
	g_variant_builder_init(&gathered, G_VARIANT_TYPE("a{sx}"));
	g_hash_table_iter_init(&iter, crafter->gathered);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&gathered, "{sx}", (const gchar *)key, *(gint64 *)value);
	g_variant_dict_init(&section, NULL);
	g_variant_dict_insert_value(&section, "state", lf_professions_save_state(crafter->professions));
	g_variant_dict_insert_value(&section, "journal", g_variant_builder_end(&journal));
	g_variant_dict_insert_value(&section, "gathered", g_variant_builder_end(&gathered));
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_insert_value(&sections, "professions", g_variant_dict_end(&section));
	return g_variant_dict_end(&sections);
}

LfProfessions *
lf_server_crafting_get_professions(
	LfServerCrafting  *self,
	const gchar       *account,
	GError           **error
){
	Crafter *crafter;

	g_return_val_if_fail(LF_IS_SERVER_CRAFTING(self), NULL);

	crafter = crafter_load(self, account, error);
	return crafter != NULL ? crafter->professions : NULL;
}

/* the realm's "crafting" section: the accounts with planned entries */
static gboolean
save_pending(
	LfServerCrafting  *self,
	GError           **error
){
	GVariantBuilder accounts;
	GVariantDict crafting;
	GHashTableIter iter;
	gpointer key;

	g_variant_builder_init(&accounts, G_VARIANT_TYPE_STRING_ARRAY);
	g_hash_table_iter_init(&iter, self->pending);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_variant_builder_add(&accounts, "s", (const gchar *)key);
	g_variant_dict_init(&crafting, NULL);
	g_variant_dict_insert_value(&crafting, "pending", g_variant_builder_end(&accounts));
	return lf_server_store_save_realm_section(self->store, "crafting", g_variant_dict_end(&crafting), error);
}

/* the journal entry of an intent, or NULL */
static GVariant *
journal_find(
	Crafter     *crafter,
	const gchar *intent
){
	guint i;

	for (i = crafter->journal->len; i > 0; i--) {
		GVariant *entry = (GVariant *)g_ptr_array_index(crafter->journal, i - 1);
		const gchar *found;

		if (g_variant_lookup(entry, "intent", "&s", &found) && g_strcmp0(found, intent) == 0)
			return entry;
	}
	return NULL;
}

/* replaces an entry's status (and adds @extra's keys) */
static void
journal_set_status(
	Crafter     *crafter,
	GVariant    *entry,
	const gchar *status
){
	GVariantDict dict;
	guint index;

	if (!g_ptr_array_find(crafter->journal, entry, &index))
		return;
	g_variant_dict_init(&dict, entry);
	g_variant_dict_insert(&dict, "status", "s", status);
	g_ptr_array_index(crafter->journal, index) = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_variant_unref(entry);
}

/* drops the oldest finished entries past the size */
static void
journal_trim(Crafter *crafter)
{
	guint i;

	i = 0;
	while (crafter->journal->len > LF_SERVER_CRAFTING_JOURNAL_SIZE && i < crafter->journal->len) {
		GVariant *entry = (GVariant *)g_ptr_array_index(crafter->journal, i);
		const gchar *status;

		if (g_variant_lookup(entry, "status", "&s", &status) && g_strcmp0(status, "planned") != 0)
			g_ptr_array_remove_index(crafter->journal, i);
		else
			i++;
	}
}

static gboolean
journal_has_planned(Crafter *crafter)
{
	guint i;

	for (i = 0; i < crafter->journal->len; i++) {
		const gchar *status;

		if (g_variant_lookup((GVariant *)g_ptr_array_index(crafter->journal, i), "status", "&s", &status) &&
		    g_strcmp0(status, "planned") == 0)
			return TRUE;
	}
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Tickets and deliveries                                             */

/* the market item of a product ticket: state, name, group, tier */
static LfMarketItem *
ticket_item(
	LfServerCrafting *self,
	const gchar      *id,
	const LfPtRecipe *r,
	LfItemTier        tier,
	gint              count,
	gboolean          masterwork,
	guint64           seed,
	const gchar      *crafter_name
){
	g_autoptr(GVariant) state = NULL;
	g_autofree gchar *name = NULL;
	LfMarketItem *item;

	(void)self;
	state = g_variant_ref_sink(lf_craft_ticket_new(r->id, tier, count, masterwork, seed, crafter_name));
	name = count > 1 ? g_strdup_printf("%s x%d", r->name, count) : g_strdup(r->name);
	item = lf_market_item_new(state, name, r->product == LF_PT_PRODUCT_ITEM ? r->group : 0,
	                          r->product == LF_PT_PRODUCT_ITEM ? r->index : 0, tier, "none", 0);
	lf_market_item_set_id(item, id);
	return item;
}

static GBytes *
item_metadata(LfMarketItem *item)
{
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) normal = NULL;

	record = g_variant_ref_sink(lf_market_item_to_variant(item));
	normal = g_variant_get_normal_form(record);
	return g_variant_get_data_as_bytes(normal);
}

/* a ticket's market item back from the ledger, NULL when unknown */
static LfMarketItem *
item_from_ledger(
	LfServerCrafting  *self,
	const gchar       *id,
	gchar            **out_owner
){
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) metadata = NULL;
	g_autoptr(GVariant) item_record = NULL;
	g_autoptr(GError) error = NULL;
	gchar *owner;

	if (out_owner != NULL)
		*out_owner = NULL;
	record = lrg_mmo_market_get_item(self->ledger, id, &error);
	if (record == NULL)
		return NULL;
	g_variant_get(record, "(s&s@ay)", &owner, NULL, &metadata);
	if (out_owner != NULL)
		*out_owner = owner;
	else
		g_free(owner);
	{
		g_autoptr(GBytes) bytes = g_variant_get_data_as_bytes(metadata);

		item_record = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, bytes, FALSE));
	}
	if (!g_variant_is_normal_form(item_record))
		return NULL;
	return lf_market_item_new_from_variant(item_record, NULL);
}

/* a ticket's delivery to @account, written once: the ledger must name
 * @account its owner and no mailbox entry may hold it yet */
static void
deliver_ticket(
	LfServerCrafting *self,
	const gchar      *account,
	const gchar      *id,
	const gchar      *from,
	const gchar      *note
){
	g_autoptr(LfMarketItem) item = NULL;
	g_autoptr(GPtrArray) entries = NULL;
	g_autoptr(LfServerDelivery) delivery = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *owner = NULL;
	LfServerDeliveryQueue *queue;
	guint i;

	item = item_from_ledger(self, id, &owner);
	if (item == NULL || g_strcmp0(owner, account) != 0) {
		g_message("online crafting: %s is not %s's (owner %s); no delivery", id, account,
		          owner != NULL ? owner : "unknown");
		return;
	}
	queue = lf_server_market_get_deliveries(self->market);
	entries = lf_server_delivery_queue_list(queue, account, NULL);
	for (i = 0; entries != NULL && i < entries->len; i++) {
		LfMarketItem *held;

		held = lf_server_delivery_get_item((LfServerDelivery *)g_ptr_array_index(entries, i));
		if (held != NULL && g_strcmp0(lf_market_item_get_id(held), id) == 0)
			return;
	}
	delivery = lf_server_delivery_new(LF_MARKET_DELIVERY_CRAFTED, item, 0, from, "", note);
	lf_server_delivery_set_created(delivery, now_seconds(self));
	if (lf_server_delivery_queue_deliver(queue, account, delivery, &error) == 0)
		g_warning("online crafting: cannot deliver %s to %s: %s (it stays in the ledger)", id, account,
		          error->message);
}

/* ------------------------------------------------------------------ */
/* The board                                                          */

static GVariant *
order_to_variant(Order *order)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "order", "s", order->id);
	g_variant_dict_insert(&dict, "requester", "s", order->requester);
	g_variant_dict_insert(&dict, "requester-name", "s", order->requester_name);
	g_variant_dict_insert(&dict, "recipe", "s", order->recipe);
	g_variant_dict_insert(&dict, "profession", "s", order->profession);
	g_variant_dict_insert(&dict, "crafter", "s", order->crafter);
	g_variant_dict_insert(&dict, "worker", "s", order->worker);
	g_variant_dict_insert(&dict, "worker-name", "s", order->worker_name);
	g_variant_dict_insert(&dict, "note", "s", order->note);
	g_variant_dict_insert_value(&dict, "materials", order->materials);
	g_variant_dict_insert(&dict, "fee", "x", order->fee);
	g_variant_dict_insert(&dict, "created", "x", order->created);
	g_variant_dict_insert(&dict, "expiry", "x", order->expiry);
	g_variant_dict_insert(&dict, "claimed-until", "x", order->claimed_until);
	g_variant_dict_insert(&dict, "cut", "u", (guint32)order->cut);
	g_variant_dict_insert(&dict, "pending", "b", order->pending);
	return g_variant_dict_end(&dict);
}

static Order *
order_new_from_variant(GVariant *record)
{
	Order *order;
	const gchar *id;
	const gchar *requester;
	const gchar *recipe;
	const gchar *text;

	if (!g_variant_lookup(record, "order", "&s", &id) || !g_variant_lookup(record, "requester", "&s", &requester) ||
	    !g_variant_lookup(record, "recipe", "&s", &recipe))
		return NULL;
	order = g_new0(Order, 1);
	order->id = g_strdup(id);
	order->requester = g_strdup(requester);
	order->recipe = g_strdup(recipe);
	order->requester_name = g_strdup(g_variant_lookup(record, "requester-name", "&s", &text) ? text : requester);
	order->profession = g_strdup(g_variant_lookup(record, "profession", "&s", &text) ? text : "");
	order->crafter = g_strdup(g_variant_lookup(record, "crafter", "&s", &text) ? text : "");
	order->worker = g_strdup(g_variant_lookup(record, "worker", "&s", &text) ? text : "");
	order->worker_name = g_strdup(g_variant_lookup(record, "worker-name", "&s", &text) ? text : "");
	order->note = g_strdup(g_variant_lookup(record, "note", "&s", &text) ? text : "");
	order->materials = g_variant_lookup_value(record, "materials", G_VARIANT_TYPE("a{sx}"));
	if (order->materials == NULL)
		order->materials = g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("{sx}"), NULL, 0));
	(void)g_variant_lookup(record, "fee", "x", &order->fee);
	(void)g_variant_lookup(record, "created", "x", &order->created);
	(void)g_variant_lookup(record, "expiry", "x", &order->expiry);
	(void)g_variant_lookup(record, "claimed-until", "x", &order->claimed_until);
	(void)g_variant_lookup(record, "cut", "u", &order->cut);
	(void)g_variant_lookup(record, "pending", "b", &order->pending);
	return order;
}

static gboolean
save_board(
	LfServerCrafting  *self,
	GError           **error
){
	GVariantBuilder entries;
	GVariantDict orders;
	GVariantDict sections;
	guint i;

	g_variant_builder_init(&entries, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->orders->len; i++)
		g_variant_builder_add_value(&entries, order_to_variant((Order *)g_ptr_array_index(self->orders, i)));
	g_variant_dict_init(&orders, NULL);
	g_variant_dict_insert_value(&orders, "entries", g_variant_builder_end(&entries));
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_insert_value(&sections, "orders", g_variant_dict_end(&orders));
	return lf_server_store_save_record(self->store, LF_SERVER_RECORD_BOARD, BOARD_NAME,
	                                     g_variant_dict_end(&sections), error);
}

/* saves the board, loudly on failure (the ledger stays the truth; the
 * start rebuilds the board's view of closed orders) */
static void
store_board(LfServerCrafting *self)
{
	g_autoptr(GError) error = NULL;

	if (!save_board(self, &error))
		g_warning("online crafting: cannot write the board: %s", error->message);
}

static Order *
find_order(
	LfServerCrafting *self,
	const gchar      *id
){
	guint i;

	for (i = 0; id != NULL && i < self->orders->len; i++) {
		Order *order = (Order *)g_ptr_array_index(self->orders, i);

		if (g_strcmp0(order->id, id) == 0)
			return order;
	}
	return NULL;
}

static void
remove_order(
	LfServerCrafting *self,
	const gchar      *id
){
	Order *order;

	order = find_order(self, id);
	if (order != NULL)
		g_ptr_array_remove(self->orders, order);
}

/* the ticket id of an order's product */
static gchar *
order_ticket_id(const gchar *order)
{
	g_autofree gchar *digest = NULL;

	digest = g_compute_checksum_for_string(G_CHECKSUM_SHA1, order, -1);
	return g_strconcat("c", digest, NULL);
}

/* syncs a board entry with the ledger's claim */
static void
order_sync(
	LfServerCrafting *self,
	Order            *order,
	GVariant         *ledger
){
	const gchar *worker;
	gint64 claim;

	g_variant_get(ledger, "(&s&s@a{sx}xux&sxy)", NULL, NULL, NULL, NULL, NULL, NULL, &worker, &claim, NULL);
	if (g_strcmp0(order->worker, worker) != 0) {
		g_free(order->worker);
		order->worker = g_strdup(worker);
		g_free(order->worker_name);
		order->worker_name = g_strdup(worker[0] != '\0' ? player_name(self, worker) : "");
	}
	order->claimed_until = claim;
}

/* ------------------------------------------------------------------ */
/* Plans: journal first, then the ledger, then the deliveries         */

/* runs an entry's ledger operation (idempotent by its id) */
static gboolean
plan_run(
	LfServerCrafting  *self,
	const gchar       *account,
	GVariant          *entry,
	GError           **error
){
	g_autoptr(GVariant) take = NULL;
	g_autoptr(GVariant) give = NULL;
	g_autoptr(GVariant) item = NULL;
	g_autoptr(GBytes) metadata = NULL;
	const gchar *kind;
	const gchar *op;
	const gchar *item_id;
	const gchar *order;

	if (!g_variant_lookup(entry, "kind", "&s", &kind) || g_strcmp0(kind, "none") == 0)
		return TRUE;
	if (!g_variant_lookup(entry, "op", "&s", &op)) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "journal entry without an operation");
		return FALSE;
	}
	take = g_variant_lookup_value(entry, "take", G_VARIANT_TYPE("a{sx}"));
	give = g_variant_lookup_value(entry, "give", G_VARIANT_TYPE("a{sx}"));
	item = g_variant_lookup_value(entry, "item", G_VARIANT_TYPE_VARDICT);
	item_id = NULL;
	if (item != NULL) {
		g_autoptr(LfMarketItem) market_item = lf_market_item_new_from_variant(item, NULL);

		if (market_item == NULL) {
			g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "journal entry with a bad item");
			return FALSE;
		}
		metadata = item_metadata(market_item);
		(void)g_variant_lookup(item, "id", "&s", &item_id);
	}
	if (g_strcmp0(kind, "fulfil") == 0) {
		if (!g_variant_lookup(entry, "order", "&s", &order)) {
			g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "journal entry without an order");
			return FALSE;
		}
		return lrg_mmo_market_order_fulfil(self->ledger, account, order, give, item_id,
		                                   item_id != NULL ? TICKET_DEFINITION : NULL, metadata, op, error);
	}
	return lrg_mmo_market_convert(self->ledger, account, take, give, item_id,
	                              item_id != NULL ? TICKET_DEFINITION : NULL, metadata, op, error);
}

/* what follows a committed operation: deliveries, the board, notices */
static void
plan_finish(
	LfServerCrafting *self,
	const gchar      *account,
	GVariant         *entry
){
	g_autoptr(GVariant) item = NULL;
	const gchar *kind;
	const gchar *item_id;
	const gchar *order_id;

	if (!g_variant_lookup(entry, "kind", "&s", &kind))
		return;
	item = g_variant_lookup_value(entry, "item", G_VARIANT_TYPE_VARDICT);
	if (item == NULL || !g_variant_lookup(item, "id", "&s", &item_id))
		item_id = NULL;
	if (g_strcmp0(kind, "fulfil") == 0 && g_variant_lookup(entry, "order", "&s", &order_id)) {
		g_autofree gchar *text = NULL;
		const gchar *requester;
		Order *order;

		order = find_order(self, order_id);
		requester = NULL;
		if (!g_variant_lookup(entry, "requester", "&s", &requester))
			requester = order != NULL ? order->requester : NULL;
		if (requester != NULL && item_id != NULL)
			deliver_ticket(self, requester, item_id, player_name(self, account), "Your crafting order");
		if (requester != NULL) {
			text = g_strdup_printf("%s fulfilled your crafting order.", player_name(self, account));
			notify(self, requester, "fulfilled", order_id, text);
		}
		if (order != NULL) {
			remove_order(self, order_id);
			store_board(self);
		}
		return;
	}
	if (item_id != NULL)
		deliver_ticket(self, account, item_id, player_name(self, account), "Crafted on the realm");
}

/*
 * plan_apply:
 * Journals @entry (floating, "planned") with the professions as they are
 * now, names the account in the realm's crafting section, runs the
 * ledger operation and finishes it.  On a ledger refusal the professions
 * go back to @snapshot and the entry is marked failed.  Returns the
 * status to answer with.
 */
static LfMarketStatus
plan_apply(
	LfServerCrafting  *self,
	const gchar       *account,
	Crafter           *crafter,
	GVariant          *entry,
	GVariant          *snapshot,
	gchar            **message
){
	g_autoptr(GError) error = NULL;
	GVariant *owned;
	gboolean added;

	*message = NULL;
	owned = g_variant_ref_sink(entry);
	g_ptr_array_add(crafter->journal, owned);
	added = g_hash_table_add(self->pending, g_strdup(account));
	if ((added && !save_pending(self, &error)) || !crafter_save(self, account, crafter, &error)) {
		g_warning("online crafting: cannot journal %s's request: %s", account, error->message);
		g_ptr_array_remove(crafter->journal, owned);
		if (added)
			g_hash_table_remove(self->pending, account);
		(void)lf_professions_restore_state(crafter->professions, snapshot, NULL);
		lf_materials_bag_clear(lf_professions_get_bag(crafter->professions));
		*message = g_strdup("The realm could not record that; nothing changed");
		return LF_MARKET_STATUS_FAILED;
	}
	if (!plan_run(self, account, owned, &error)) {
		LfMarketStatus status;

		status = ledger_status(error);
		g_message("online crafting: %s's request refused by the ledger: %s", account, error->message);
		(void)lf_professions_restore_state(crafter->professions, snapshot, NULL);
		lf_materials_bag_clear(lf_professions_get_bag(crafter->professions));
		journal_set_status(crafter, owned, "failed");
		g_clear_error(&error);
		if (!crafter_save(self, account, crafter, &error))
			g_warning("online crafting: cannot record %s's refusal: %s", account, error->message);
		*message = g_strdup(status == LF_MARKET_STATUS_INSUFFICIENT ? "Not enough materials or gold"
		                                                           : "The realm refused that");
		return status;
	}
	plan_finish(self, account, owned);
	journal_set_status(crafter, owned, "applied");
	journal_trim(crafter);
	if (!crafter_save(self, account, crafter, &error))
		g_warning("online crafting: cannot mark %s's request applied: %s", account, error->message);
	if (!journal_has_planned(crafter) && g_hash_table_remove(self->pending, account)) {
		g_clear_error(&error);
		if (!save_pending(self, &error))
			g_warning("online crafting: cannot write the crafting section: %s", error->message);
	}
	return LF_MARKET_STATUS_OK;
}

/* a journal entry: floating a{sv} */
static GVariant *
plan_entry(
	const gchar   *intent,
	LfCraftAction  action,
	const gchar   *kind,
	const gchar   *op,
	GVariant      *take,
	GVariant      *give,
	LfMarketItem  *item,
	GVariant      *body,
	gint64         now
){
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "intent", "s", intent);
	g_variant_dict_insert(&dict, "action", "u", (guint32)action);
	g_variant_dict_insert(&dict, "kind", "s", kind);
	g_variant_dict_insert(&dict, "op", "s", op != NULL ? op : "");
	if (take != NULL)
		g_variant_dict_insert_value(&dict, "take", take);
	if (give != NULL)
		g_variant_dict_insert_value(&dict, "give", give);
	if (item != NULL)
		g_variant_dict_insert_value(&dict, "item", lf_market_item_to_variant(item));
	if (body != NULL)
		g_variant_dict_insert_value(&dict, "body", body);
	g_variant_dict_insert(&dict, "status", "s", "planned");
	g_variant_dict_insert(&dict, "created", "x", now);
	return g_variant_dict_end(&dict);
}

/* answers a repeated intent from its journal entry */
static gboolean
answer_repeat(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	LfCraftAction     action,
	Crafter          *crafter,
	const gchar      *intent
){
	g_autoptr(GVariant) body = NULL;
	GVariant *entry;
	const gchar *status;

	entry = journal_find(crafter, intent);
	if (entry == NULL)
		return FALSE;
	if (g_variant_lookup(entry, "status", "&s", &status) && g_strcmp0(status, "applied") == 0) {
		body = g_variant_lookup_value(entry, "body", G_VARIANT_TYPE_VARDICT);
		send_reply(self, account, request, action, LF_MARKET_STATUS_OK, body);
	} else {
		refuse(self, account, request, action, LF_MARKET_STATUS_DENIED, "That request was refused before");
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Requests: professions                                              */

static void
state_reply(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	LfCraftAction     action,
	Crafter          *crafter,
	const gchar      *text
){
	g_auto(GStrv) known = NULL;
	g_auto(GStrv) recipes = NULL;
	GVariantBuilder list;
	GVariantDict body;
	guint i;

	known = lf_professions_get_known(crafter->professions);
	g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; known[i] != NULL; i++) {
		GVariantDict entry;
		const gchar *rank;
		const gchar *spec;

		rank = lf_professions_get_rank_name(crafter->professions, known[i]);
		spec = lf_professions_get_specialisation(crafter->professions, known[i]);
		g_variant_dict_init(&entry, NULL);
		g_variant_dict_insert(&entry, "id", "s", known[i]);
		g_variant_dict_insert(&entry, "name", "s", lf_professions_table_get_name(self->table, known[i]));
		g_variant_dict_insert(&entry, "skill", "u", (guint32)lf_professions_get_skill(crafter->professions, known[i]));
		g_variant_dict_insert(&entry, "max", "u", (guint32)lf_professions_get_max_skill(crafter->professions, known[i]));
		g_variant_dict_insert(&entry, "rank", "s", rank != NULL ? rank : "");
		g_variant_dict_insert(&entry, "specialisation", "s", spec != NULL ? spec : "");
		g_variant_builder_add_value(&list, g_variant_dict_end(&entry));
	}
	recipes = lf_professions_get_recipes(crafter->professions, NULL);
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert_value(&body, "known", g_variant_builder_end(&list));
	g_variant_dict_insert_value(&body, "recipes", g_variant_new_strv((const gchar *const *)recipes, -1));
	g_variant_dict_insert_value(&body, "bag", materials_view(self, account));
	g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self->market, account), 0));
	if (text != NULL)
		g_variant_dict_insert(&body, "text", "s", text);
	send_reply(self, account, request, action, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
}

/* learn, unlearn, specialise: the record alone changes */
static void
do_professions(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	LfCraftAction     action,
	Crafter          *crafter,
	GVariant         *args
){
	g_autoptr(GVariant) snapshot = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *profession;
	const gchar *spec;
	gboolean ok;

	if (!g_variant_lookup(args, "profession", "&s", &profession)) {
		refuse(self, account, request, action, LF_MARKET_STATUS_INVALID, "Which profession?");
		return;
	}
	snapshot = g_variant_ref_sink(lf_professions_save_state(crafter->professions));
	switch (action) {
	case LF_CRAFT_ACTION_LEARN:
		ok = lf_professions_learn(crafter->professions, profession, &error);
		break;
	case LF_CRAFT_ACTION_UNLEARN:
		ok = lf_professions_unlearn(crafter->professions, profession);
		if (!ok)
			g_set_error(&error, LF_ERROR, LF_ERROR_NOT_FOUND, "you do not know that profession");
		break;
	case LF_CRAFT_ACTION_SPECIALISE:
	default:
		if (!g_variant_lookup(args, "specialisation", "&s", &spec))
			spec = "";
		ok = lf_professions_specialise(crafter->professions, profession, spec, &error);
		break;
	}
	if (!ok) {
		refuse(self, account, request, action, LF_MARKET_STATUS_DENIED, error->message);
		return;
	}
	if (!crafter_save(self, account, crafter, &error)) {
		(void)lf_professions_restore_state(crafter->professions, snapshot, NULL);
		refuse(self, account, request, action, LF_MARKET_STATUS_FAILED, error->message);
		return;
	}
	state_reply(self, account, request, action, crafter, NULL);
}

/* train and learn-recipe: paid from the purse through a plan */
static void
do_paid(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	LfCraftAction     action,
	Crafter          *crafter,
	GVariant         *args
){
	g_autoptr(GVariant) snapshot = NULL;
	g_autoptr(GVariant) take = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *op = NULL;
	g_autofree gchar *message = NULL;
	g_autofree gchar *text = NULL;
	const gchar *intent;
	const gchar *what;
	LfMarketStatus status;
	GVariantDict body;
	gint64 cost;
	gboolean ok;

	intent = intent_of(args);
	if (intent == NULL || !g_variant_lookup(args, action == LF_CRAFT_ACTION_TRAIN ? "profession" : "recipe", "&s",
	                                        &what)) {
		refuse(self, account, request, action, LF_MARKET_STATUS_INVALID, "Which, and an intent");
		return;
	}
	if (answer_repeat(self, account, request, action, crafter, intent))
		return;
	snapshot = g_variant_ref_sink(lf_professions_save_state(crafter->professions));
	if (action == LF_CRAFT_ACTION_TRAIN) {
		cost = lf_professions_get_train_cost(crafter->professions, what, 1000, &error);
		ok = cost >= 0 && lf_professions_train(crafter->professions, what, NULL, &error);
		op = derived_id("tr", account, intent);
	} else {
		const LfPtRecipe *r = lf_professions_table_find_recipe(self->table, what);

		cost = r != NULL ? r->cost : 0;
		ok = lf_professions_learn_recipe(crafter->professions, what, NULL, &error);
		op = derived_id("rcp", account, intent);
	}
	if (!ok) {
		refuse(self, account, request, action, LF_MARKET_STATUS_DENIED, error->message);
		return;
	}
	if (cost > 0 && lf_server_market_get_purse(self->market, account) < cost) {
		(void)lf_professions_restore_state(crafter->professions, snapshot, NULL);
		text = g_strdup_printf("That costs %" G_GINT64_FORMAT " gold from your purse", cost);
		refuse(self, account, request, action, LF_MARKET_STATUS_INSUFFICIENT, text);
		return;
	}
	if (cost > 0) {
		GVariantBuilder builder;

		g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sx}"));
		g_variant_builder_add(&builder, "{sx}", "coins", cost);
		take = g_variant_ref_sink(g_variant_builder_end(&builder));
	}
	text = g_strdup_printf("Paid %" G_GINT64_FORMAT " gold.", MAX(cost, (gint64)0));
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "text", "s", text);
	g_variant_dict_insert(&body, "cost", "x", MAX(cost, (gint64)0));
	status = plan_apply(self, account, crafter,
	                    plan_entry(intent, action, cost > 0 ? "convert" : "none", op, take, NULL, NULL,
	                               g_variant_dict_end(&body), now_seconds(self)),
	                    snapshot, &message);
	if (status != LF_MARKET_STATUS_OK) {
		refuse(self, account, request, action, status, message);
		return;
	}
	state_reply(self, account, request, action, crafter, text);
}

/* ------------------------------------------------------------------ */
/* Requests: materials                                                */

static gboolean
material_args(
	LfServerCrafting  *self,
	GVariant          *args,
	const gchar      **out_material,
	LfItemTier        *out_tier,
	gint64            *out_count
){
	const gchar *nick;
	gint tier;

	if (!g_variant_lookup(args, "material", "&s", out_material) ||
	    lf_professions_table_find_material(self->table, *out_material) == NULL ||
	    !g_variant_lookup(args, "tier", "&s", &nick) || !lf_enum_from_nick(LF_TYPE_ITEM_TIER, nick, &tier) ||
	    tier < FIRST_TIER || tier > LAST_TIER || !g_variant_lookup(args, "count", "x", out_count) ||
	    *out_count <= 0 || *out_count > (gint64)lf_server_config_get_crafting_max_materials(self->config))
		return FALSE;
	*out_tier = (LfItemTier)tier;
	return TRUE;
}

static void
do_material_move(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	LfCraftAction     action,
	GVariant         *args
){
	g_autofree gchar *resource = NULL;
	g_autofree gchar *op = NULL;
	g_autoptr(GVariant) set = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder builder;
	GVariantDict body;
	const gchar *intent;
	const gchar *material;
	LfItemTier tier;
	gint64 count;
	gboolean deposit;
	gboolean ok;

	deposit = action == LF_CRAFT_ACTION_DEPOSIT;
	intent = intent_of(args);
	if (intent == NULL || !material_args(self, args, &material, &tier, &count)) {
		refuse(self, account, request, action, LF_MARKET_STATUS_INVALID, "A known material, a tier and a count");
		return;
	}
	resource = lf_craft_material_resource(material, tier);
	op = derived_id(deposit ? "dmat" : "wmat", account, intent);
	if (deposit && !lf_server_item_authority_claim_materials(lf_server_market_get_authority(self->market),
	                                                         account, material, tier, count, &error)) {
		refuse(self, account, request, action, LF_MARKET_STATUS_ITEM, error->message);
		return;
	}
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sx}"));
	g_variant_builder_add(&builder, "{sx}", resource, count);
	set = g_variant_ref_sink(g_variant_builder_end(&builder));
	ok = lrg_mmo_market_convert(self->ledger, account, deposit ? NULL : set, deposit ? set : NULL, NULL, NULL,
	                            NULL, op, &error);
	if (!ok) {
		refuse(self, account, request, action, ledger_status(error),
		       deposit ? "The realm refused the materials" : "Your realm materials do not hold that many");
		return;
	}
	if (!deposit)
		lf_server_item_authority_release_materials(lf_server_market_get_authority(self->market), account,
		                                           material, tier, count);
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "material", "s", material);
	g_variant_dict_insert(&body, "tier", "s", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier));
	g_variant_dict_insert(&body, "count", "x", count);
	g_variant_dict_insert(&body, "left", "x",
	                      MAX(lf_server_crafting_get_materials(self, account, material, tier), (gint64)0));
	send_reply(self, account, request, action, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
}

/* ------------------------------------------------------------------ */
/* Where: gather spots and stations (the integration's seam)          */

void
lf_server_crafting_set_world(
	LfServerCrafting      *self,
	LfServerCraftingWorld *world
){
	g_return_if_fail(LF_IS_SERVER_CRAFTING(self));
	g_return_if_fail(world == NULL || LF_IS_SERVER_CRAFTING_WORLD(world));

	g_set_object(&self->world, world);
	g_hash_table_remove_all(self->rooms);
}

/*
 * room_of:
 * The description of the room @account plays in (remembered once asked;
 * a world's malformed answer is logged and counts as unknown), with its
 * key; NULL without a world, outside a room or for a room the world does
 * not know.
 */
static GVariant *
room_of(
	LfServerCrafting  *self,
	const gchar       *account,
	const gchar      **out_room
){
	g_autoptr(GVariant) described = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *room;
	gpointer known;

	*out_room = NULL;
	if (self->world == NULL)
		return NULL;
	room = lf_server_get_player_room(self->server, account);
	if (room == NULL)
		return NULL;
	*out_room = room;
	if (g_hash_table_lookup_extended(self->rooms, room, NULL, &known))
		return (GVariant *)known;
	described = lf_server_crafting_world_describe_room(self->world, room, &error);
	if (described != NULL && !lf_server_crafting_description_check(described, &error))
		g_clear_pointer(&described, g_variant_unref);
	if (error != NULL)
		g_warning("online crafting: the world does not describe %s: %s", room, error->message);
	/* an unknown room is remembered as NULL: it is not asked again */
	g_hash_table_insert(self->rooms, g_strdup(room),
	                    described != NULL ? g_variant_ref(described) : NULL);
	return described;
}

/* how many real seconds a node takes to grow back on the realm: its game
 * hours on the realm clock (world-time-scale), at least the cool-down */
static gint64
regrow_seconds(
	LfServerCrafting *self,
	const LfPtNode   *node
){
	gdouble scale;
	gint64 seconds;

	scale = MAX(lf_server_config_get_world_time_scale(self->config), 1.0);
	seconds = (gint64)llround(node->respawn_hours * 3600.0 / scale);
	return MAX(seconds, (gint64)lf_server_config_get_crafting_gather_cooldown(self->config));
}

/*
 * gather_where:
 * Checks where a gather happens.  With an "offset" (the node from the
 * player's feet, ddd) the node must be in reach; in a room the world
 * describes its kind must grow in that place and, when the room names
 * its spots, a spot must lie there and must have grown back (*@out_spot:
 * its timer's key, for the caller to set).  A described room where the
 * node grows refuses a gather of a placed node without its offset.
 * Corpses (skinning) are not checked: the realm does not run the beasts
 * of exteriors.  Returns FALSE with @message (static) when refused.
 */
static gboolean
gather_where(
	LfServerCrafting  *self,
	const gchar       *account,
	const LfPtNode    *node,
	GVariant          *args,
	gchar            **out_spot,
	const gchar      **message
){
	g_autoptr(GVariant) spots = NULL;
	GVariant *room;
	const gchar *key;
	const gchar *place;
	gboolean offset;
	gdouble off[3];
	gdouble feet[3];
	gdouble at[3];
	guint bit;

	*out_spot = NULL;
	offset = g_variant_lookup(args, "offset", "(ddd)", &off[0], &off[1], &off[2]);
	if (offset) {
		gdouble reach;

		reach = LF_PROFESSIONS_REACH + LF_SERVER_CRAFTING_SPOT_SLACK;
		if (!isfinite(off[0]) || !isfinite(off[1]) || !isfinite(off[2]) ||
		    off[0] * off[0] + off[1] * off[1] + off[2] * off[2] > reach * reach) {
			*message = "That is out of your reach";
			return FALSE;
		}
	}
	/*
	 * Skinning a corpse.  G1: where the realm runs the room (a dungeon's
	 * foes, an exterior's encounters) the beasts are the realm's: the
	 * body must be named, be a slain beast the node skins, in reach, and
	 * be skinned once.  Elsewhere the beast is the game's own.
	 */
	if ((node->places & (LF_PT_PLACE_DUNGEON | LF_PT_PLACE_EXTERIOR)) == 0) {
		guint64 body;

		if ((node->places & LF_PT_PLACE_CORPSE) == 0)
			return TRUE;
		if (!g_variant_lookup(args, "body", "t", &body))
			body = 0;
		return lf_server_world_claim_body(lf_server_get_world(self->server), account, body, node->mobiles,
		                                  LF_SERVER_CRAFTING_BODY_REACH, message);
	}
	room = room_of(self, account, &key);
	if (room == NULL)
		return TRUE;
	g_variant_lookup(room, "place", "&s", &place);
	bit = g_strcmp0(place, "dungeon") == 0 ? LF_PT_PLACE_DUNGEON
	      : g_strcmp0(place, "exterior") == 0 ? LF_PT_PLACE_EXTERIOR : 0;
	if ((node->places & bit) == 0) {
		*message = "Nothing like that grows here";
		return FALSE;
	}
	if (!offset) {
		*message = "Which node? (the realm needs where it is)";
		return FALSE;
	}
	spots = g_variant_lookup_value(room, "spots", G_VARIANT_TYPE("a(ddd)"));
	if (spots == NULL)
		return TRUE;
	if (!lf_server_get_player_position(self->server, account, feet)) {
		*message = "You are not in a room";
		return FALSE;
	}
	at[0] = feet[0] + off[0];
	at[1] = feet[1] + off[1];
	at[2] = feet[2] + off[2];
	{
		GVariantIter iter;
		gdouble x;
		gdouble y;
		gdouble z;
		gdouble best;
		gint found;
		gint i;

		/* the nearest spot within the slack (heights a step apart) */
		found = -1;
		best = LF_SERVER_CRAFTING_SPOT_SLACK * LF_SERVER_CRAFTING_SPOT_SLACK;
		i = 0;
		g_variant_iter_init(&iter, spots);
		while (g_variant_iter_next(&iter, "(ddd)", &x, &y, &z)) {
			gdouble flat;

			flat = (x - at[0]) * (x - at[0]) + (z - at[2]) * (z - at[2]);
			if (flat <= best && fabs(y - at[1]) <= 2.5) {
				best = flat;
				found = i;
			}
			i++;
		}
		if (found < 0) {
			*message = "There is nothing to gather there";
			return FALSE;
		}
		*out_spot = g_strdup_printf("%s#%d", key, found);
	}
	{
		gint64 *ready;

		ready = (gint64 *)g_hash_table_lookup(self->spots, *out_spot);
		if (ready != NULL && now_seconds(self) < *ready) {
			g_clear_pointer(out_spot, g_free);
			*message = "That has not grown back yet";
			return FALSE;
		}
	}
	return TRUE;
}

typedef struct {
	gchar  *station;
	gdouble pos[3];
} PlacedStation;

static void
placed_station_clear(gpointer data)
{
	g_free(((PlacedStation *)data)->station);
}

/* whether a station @id stands within the player's reach in @key: the
 * room's described stations and those placed on the realm */
static gboolean
station_near(
	LfServerCrafting *self,
	const gchar      *account,
	const gchar      *key,
	GVariant         *room,
	const gchar      *id
){
	g_autoptr(GVariant) described = NULL;
	GArray *placed;
	gdouble feet[3];
	gdouble reach;
	guint i;

	if (!lf_server_get_player_position(self->server, account, feet))
		return FALSE;
	reach = LF_PROFESSIONS_REACH + LF_SERVER_CRAFTING_SPOT_SLACK;
	described = room != NULL ? g_variant_lookup_value(room, "stations", G_VARIANT_TYPE("a(sddd)")) : NULL;
	if (described != NULL) {
		GVariantIter iter;
		const gchar *station;
		gdouble x;
		gdouble y;
		gdouble z;

		g_variant_iter_init(&iter, described);
		while (g_variant_iter_next(&iter, "(&sddd)", &station, &x, &y, &z))
			if (g_strcmp0(station, id) == 0 &&
			    (x - feet[0]) * (x - feet[0]) + (y - feet[1]) * (y - feet[1]) + (z - feet[2]) * (z - feet[2]) <=
			    reach * reach)
				return TRUE;
	}
	placed = key != NULL ? (GArray *)g_hash_table_lookup(self->placed, key) : NULL;
	for (i = 0; placed != NULL && i < placed->len; i++) {
		const PlacedStation *p;
		gdouble dx;
		gdouble dy;
		gdouble dz;

		p = &g_array_index(placed, PlacedStation, i);
		dx = p->pos[0] - feet[0];
		dy = p->pos[1] - feet[1];
		dz = p->pos[2] - feet[2];
		if (g_strcmp0(p->station, id) == 0 && dx * dx + dy * dy + dz * dz <= reach * reach)
			return TRUE;
	}
	return FALSE;
}

gboolean
lf_server_crafting_place_station(
	LfServerCrafting  *self,
	const gchar       *room,
	const gchar       *station,
	const gdouble     *position,
	GError           **error
){
	PlacedStation placed;
	GArray *list;

	g_return_val_if_fail(LF_IS_SERVER_CRAFTING(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	if (room == NULL || !lf_online_room_key_parse(room, NULL, NULL, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a room: %s", room != NULL ? room : "");
		return FALSE;
	}
	if (station == NULL || lf_professions_table_find_station(self->table, station) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no such station: %s", station != NULL ? station : "");
		return FALSE;
	}
	if (!isfinite(position[0]) || !isfinite(position[1]) || !isfinite(position[2])) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a station stands somewhere");
		return FALSE;
	}
	list = (GArray *)g_hash_table_lookup(self->placed, room);
	if (list == NULL) {
		list = g_array_new(FALSE, TRUE, sizeof(PlacedStation));
		g_array_set_clear_func(list, placed_station_clear);
		g_hash_table_replace(self->placed, g_strdup(room), list);
	}
	if (list->len >= LF_SERVER_CRAFTING_MAX_STATIONS) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the room holds %d stations already",
		            LF_SERVER_CRAFTING_MAX_STATIONS);
		return FALSE;
	}
	placed.station = g_strdup(station);
	memcpy(placed.pos, position, sizeof(placed.pos));
	g_array_append_val(list, placed);
	return TRUE;
}

guint
lf_server_crafting_clear_stations(
	LfServerCrafting *self,
	const gchar      *room
){
	GArray *list;
	guint n;

	g_return_val_if_fail(LF_IS_SERVER_CRAFTING(self), 0);

	list = room != NULL ? (GArray *)g_hash_table_lookup(self->placed, room) : NULL;
	n = list != NULL ? list->len : 0;
	if (room != NULL)
		g_hash_table_remove(self->placed, room);
	return n;
}

/*
 * station_refusal:
 * Whether @account may use @recipe's station here: in a room the world
 * describes a building that holds the station counts, and since the gaps
 * unit a station standing within reach (the world's "stations", or one a
 * server mod placed, lf_server_crafting_place_station()); elsewhere, as
 * without a world, it is not
 * required.  Returns a newly allocated refusal, NULL when allowed.
 */
static gchar *
station_refusal(
	LfServerCrafting *self,
	const gchar      *account,
	const gchar      *recipe
){
	const LfPtRecipe *r;
	const LfPtStation *station;
	GVariant *room;
	const gchar *key;
	gint32 building;

	r = lf_professions_table_find_recipe(self->table, recipe);
	if (r == NULL || r->station == NULL)
		return NULL;
	station = lf_professions_table_find_station(self->table, r->station);
	if (station == NULL)
		return NULL;
	room = room_of(self, account, &key);
	if (room == NULL)
		return NULL;
	g_variant_lookup(room, "building", "i", &building);
	if (building >= 0 && building < 64 && (station->buildings & (G_GUINT64_CONSTANT(1) << building)) != 0)
		return NULL;
	/* the gaps unit: a station standing in the room within reach (one
	 * the world describes, or one a server mod placed) */
	if (station_near(self, account, key, room, r->station))
		return NULL;
	return g_strdup_printf("You need a %s for that", station->name);
}

/* ------------------------------------------------------------------ */
/* Requests: gathering and crafting                                   */

static void
do_gather(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	Crafter          *crafter,
	GVariant         *args
){
	g_autoptr(GVariant) snapshot = NULL;
	g_autoptr(GVariant) give = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *op = NULL;
	g_autofree gchar *message = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *spot = NULL;
	GVariantBuilder yields;
	GVariantDict body;
	LfMarketStatus status;
	const LfPtNode *kind;
	const gchar *intent;
	const gchar *node;
	const gchar *where;
	gint64 *last;
	gint64 now;
	gint units;

	intent = intent_of(args);
	if (intent == NULL || !g_variant_lookup(args, "node", "&s", &node) ||
	    lf_professions_table_find_node(self->table, node) == NULL) {
		refuse(self, account, request, LF_CRAFT_ACTION_GATHER, LF_MARKET_STATUS_INVALID, "No such gather node");
		return;
	}
	if (answer_repeat(self, account, request, LF_CRAFT_ACTION_GATHER, crafter, intent))
		return;
	kind = lf_professions_table_find_node(self->table, node);
	where = NULL;
	if (!gather_where(self, account, kind, args, &spot, &where)) {
		refuse(self, account, request, LF_CRAFT_ACTION_GATHER,
		       g_strcmp0(where, "That has not grown back yet") == 0 ? LF_MARKET_STATUS_RATE_LIMITED
		                                                            : LF_MARKET_STATUS_DENIED,
		       where);
		return;
	}
	now = now_seconds(self);
	/* a spot the realm found has its own timer; the cool-down bounds the rest */
	last = spot == NULL ? (gint64 *)g_hash_table_lookup(crafter->gathered, node) : NULL;
	if (last != NULL && now - *last < (gint64)lf_server_config_get_crafting_gather_cooldown(self->config) &&
	    now >= *last) {
		refuse(self, account, request, LF_CRAFT_ACTION_GATHER, LF_MARKET_STATUS_RATE_LIMITED,
		       "That has not grown back yet");
		return;
	}
	snapshot = g_variant_ref_sink(lf_professions_save_state(crafter->professions));
	lf_materials_bag_clear(lf_professions_get_bag(crafter->professions));
	units = lf_professions_gather(crafter->professions, node, self->random, &error);
	if (units < 0) {
		refuse(self, account, request, LF_CRAFT_ACTION_GATHER, LF_MARKET_STATUS_DENIED, error->message);
		return;
	}
	give = bag_resources(lf_professions_get_bag(crafter->professions));
	lf_materials_bag_clear(lf_professions_get_bag(crafter->professions));
	g_hash_table_replace(crafter->gathered, g_strdup(node), g_memdup2(&now, sizeof(now)));

	/* the reply: what was gathered */
	g_variant_builder_init(&yields, G_VARIANT_TYPE("aa{sv}"));
	if (give != NULL) {
		GVariantIter iter;
		const gchar *resource;
		gint64 count;

		g_variant_iter_init(&iter, give);
		while (g_variant_iter_next(&iter, "{&sx}", &resource, &count)) {
			g_autofree gchar *material = NULL;
			LfItemTier tier;
			GVariantDict entry;

			if (!lf_craft_resource_parse(resource, &material, &tier))
				continue;
			g_variant_dict_init(&entry, NULL);
			g_variant_dict_insert(&entry, "material", "s", material);
			g_variant_dict_insert(&entry, "tier", "s", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier));
			g_variant_dict_insert(&entry, "count", "x", count);
			g_variant_builder_add_value(&yields, g_variant_dict_end(&entry));
		}
	}
	text = units > 0 ? g_strdup_printf("You gather %d units for the realm.", units)
	                 : g_strdup("You find nothing.");
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert_value(&body, "yields", g_variant_builder_end(&yields));
	g_variant_dict_insert(&body, "units", "i", (gint32)units);
	g_variant_dict_insert(&body, "text", "s", text);
	op = derived_id("gat", account, intent);
	status = plan_apply(self, account, crafter,
	                    plan_entry(intent, LF_CRAFT_ACTION_GATHER, give != NULL ? "convert" : "none", op, NULL,
	                               give, NULL, g_variant_dict_end(&body), now),
	                    snapshot, &message);
	if (status != LF_MARKET_STATUS_OK) {
		refuse(self, account, request, LF_CRAFT_ACTION_GATHER, status, message);
		return;
	}
	if (spot != NULL) {
		gint64 ready;

		ready = now + regrow_seconds(self, kind);
		g_hash_table_replace(self->spots, g_steal_pointer(&spot), g_memdup2(&ready, sizeof(ready)));
	}
	answer_repeat(self, account, request, LF_CRAFT_ACTION_GATHER, crafter, intent);
}

/* the outcome of a craft decided here, for plans and replies */
typedef struct {
	const LfPtRecipe *recipe;
	LfItemTier        tier;
	gint              count;
	gboolean          masterwork;
	GVariant         *take;       /* a{sx}, owned */
	GVariant         *product;    /* a{sx} of a material product, owned */
	LfMarketItem     *ticket;     /* an item product, owned */
} Outcome;

static void
outcome_clear(Outcome *outcome)
{
	g_clear_pointer(&outcome->take, g_variant_unref);
	g_clear_pointer(&outcome->product, g_variant_unref);
	g_clear_pointer(&outcome->ticket, lf_market_item_unref);
}

/*
 * roll_craft:
 * Crafts @recipe with @crafter's professions from @source's realm
 * materials (an account's, or the order's escrow when @escrow is given):
 * the reagents taken, the material product or the ticket @ticket_id.
 */
static gboolean
roll_craft(
	LfServerCrafting  *self,
	Crafter           *crafter,
	const gchar       *source,
	GVariant          *escrow,
	const gchar       *recipe,
	LfTimingGrade      grade,
	const gchar       *ticket_id,
	const gchar       *crafter_name,
	Outcome           *out,
	GError           **error
){
	g_autoptr(GVariant) before = NULL;
	g_autoptr(GVariant) after = NULL;
	LfMaterialsBag *bag;
	const LfPtRecipe *r;

	memset(out, 0, sizeof(*out));
	r = lf_professions_table_find_recipe(self->table, recipe);
	if (r == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no recipe \"%s\"", recipe != NULL ? recipe : "");
		return FALSE;
	}
	bag = lf_professions_get_bag(crafter->professions);
	if (escrow != NULL) {
		GVariantIter iter;
		const gchar *resource;
		gint64 count;

		lf_materials_bag_clear(bag);
		g_variant_iter_init(&iter, escrow);
		while (g_variant_iter_next(&iter, "{&sx}", &resource, &count)) {
			g_autofree gchar *material = NULL;
			LfItemTier tier;

			if (lf_craft_resource_parse(resource, &material, &tier))
				lf_materials_bag_add(bag, material, tier, (gint)MIN(count, (gint64)G_MAXINT));
		}
	} else {
		bag_fill_reagents(self, bag, source, r);
	}
	before = bag_resources(bag);
	out->recipe = r;
	out->tier = lf_professions_roll_craft(crafter->professions, recipe, grade, self->random, &out->count,
	                                      &out->masterwork, error);
	if (out->tier == LF_ITEM_TIER_NONE) {
		lf_materials_bag_clear(bag);
		return FALSE;
	}
	if (r->product == LF_PT_PRODUCT_MATERIAL) {
		g_autofree gchar *resource = NULL;
		GVariantBuilder builder;

		/* the product joined the bag: count it out before the diff */
		lf_materials_bag_add(bag, r->product_id, out->tier, -out->count);
		resource = lf_craft_material_resource(r->product_id, out->tier);
		if (resource != NULL) {
			g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sx}"));
			g_variant_builder_add(&builder, "{sx}", resource, (gint64)out->count);
			out->product = g_variant_ref_sink(g_variant_builder_end(&builder));
		}
	} else {
		guint64 seed;

		/* the seed of the item's affix rolls, made by the receiving game */
		seed = ((guint64)(guint32)lf_random_range(self->random, 0, G_MAXINT32) << 32) |
		       (guint64)(guint32)lf_random_range(self->random, 0, G_MAXINT32);
		if (ticket_id != NULL)
			out->ticket = ticket_item(self, ticket_id, r, out->tier, out->count, out->masterwork, seed,
			                          crafter_name);
	}
	after = bag_resources(bag);
	out->take = taken_resources(before, after);
	lf_materials_bag_clear(bag);
	return TRUE;
}

static GVariant *
outcome_body(
	Outcome     *outcome,
	const gchar *extra
){
	g_autofree gchar *text = NULL;
	GVariantDict body;

	text = g_strdup_printf("%s%s (%s)%s%s", outcome->recipe->name, outcome->count > 1 ? " x2" : "",
	                       lf_item_tier_get_label(outcome->tier), outcome->masterwork ? ", masterwork!" : "",
	                       extra != NULL ? extra : "");
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "recipe", "s", outcome->recipe->id);
	g_variant_dict_insert(&body, "tier", "s", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)outcome->tier));
	g_variant_dict_insert(&body, "count", "i", (gint32)outcome->count);
	g_variant_dict_insert(&body, "masterwork", "b", outcome->masterwork);
	g_variant_dict_insert(&body, "item", "b", outcome->ticket != NULL);
	g_variant_dict_insert(&body, "text", "s", text);
	return g_variant_dict_end(&body);
}

static LfTimingGrade
grade_of(GVariant *args)
{
	guint32 grade;

	if (!g_variant_lookup(args, "grade", "u", &grade) || grade > LF_TIMING_GRADE_PERFECT)
		return LF_TIMING_GRADE_GOOD;
	return (LfTimingGrade)grade;
}

static void
do_craft(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	Crafter          *crafter,
	GVariant         *args
){
	g_autoptr(GVariant) snapshot = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *op = NULL;
	g_autofree gchar *ticket = NULL;
	g_autofree gchar *message = NULL;
	Outcome outcome;
	LfMarketStatus status;
	const gchar *intent;
	const gchar *recipe;

	intent = intent_of(args);
	if (intent == NULL || !g_variant_lookup(args, "recipe", "&s", &recipe)) {
		refuse(self, account, request, LF_CRAFT_ACTION_CRAFT, LF_MARKET_STATUS_INVALID, "Which recipe?");
		return;
	}
	if (answer_repeat(self, account, request, LF_CRAFT_ACTION_CRAFT, crafter, intent))
		return;
	message = station_refusal(self, account, recipe);
	if (message != NULL) {
		refuse(self, account, request, LF_CRAFT_ACTION_CRAFT, LF_MARKET_STATUS_DENIED, message);
		return;
	}
	snapshot = g_variant_ref_sink(lf_professions_save_state(crafter->professions));
	op = derived_id("cr", account, intent);
	ticket = derived_id("c", account, intent);
	if (!roll_craft(self, crafter, account, NULL, recipe, grade_of(args), ticket, player_name(self, account),
	                &outcome, &error)) {
		refuse(self, account, request, LF_CRAFT_ACTION_CRAFT, LF_MARKET_STATUS_DENIED, error->message);
		return;
	}
	status = plan_apply(self, account, crafter,
	                    plan_entry(intent, LF_CRAFT_ACTION_CRAFT, "convert", op, outcome.take, outcome.product,
	                               outcome.ticket, outcome_body(&outcome, NULL), now_seconds(self)),
	                    snapshot, &message);
	outcome_clear(&outcome);
	if (status != LF_MARKET_STATUS_OK) {
		refuse(self, account, request, LF_CRAFT_ACTION_CRAFT, status, message);
		return;
	}
	answer_repeat(self, account, request, LF_CRAFT_ACTION_CRAFT, crafter, intent);
}

/* ------------------------------------------------------------------ */
/* Writs                                                              */

const gchar *
lf_server_crafting_writ_recipe(
	LfProfessions *professions,
	const gchar   *profession,
	gint64         day
){
	g_auto(GStrv) recipes = NULL;
	LfProfessionsTable *table;
	GPtrArray *reachable;
	const gchar *chosen;
	guint skill;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_PROFESSIONS(professions), NULL);

	if (!lf_professions_knows(professions, profession))
		return NULL;
	table = lf_professions_get_table(professions);
	recipes = lf_professions_table_get_recipe_ids(table, profession);
	skill = lf_professions_get_skill(professions, profession);
	reachable = g_ptr_array_new();
	for (i = 0; recipes[i] != NULL; i++) {
		const LfPtRecipe *r = lf_professions_table_find_recipe(table, recipes[i]);

		/* the writs ask for what the crafter can make, not specialists' */
		if (r != NULL && (guint)MAX(r->skill, 0) <= skill && r->spec == NULL &&
		    lf_professions_knows_recipe(professions, r->id))
			g_ptr_array_add(reachable, (gpointer)r->id);
	}
	n = reachable->len;
	chosen = n > 0 ? (const gchar *)g_ptr_array_index(reachable,
	                 (guint)(((guint64)day * 2654435761u + (guint64)g_str_hash(profession)) % n)) : NULL;
	g_ptr_array_unref(reachable);
	/* the table owns the ids: they outlive the array */
	return chosen;
}

static gint64
writ_reward(
	LfServerCrafting *self,
	const LfPtRecipe *r
){
	return (gint64)lf_server_config_get_crafting_writ_reward(self->config) * (1 + MAX(r->skill, 0) / 25);
}

static void
do_writs(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	Crafter          *crafter
){
	g_auto(GStrv) known = NULL;
	GVariantBuilder list;
	GVariantDict body;
	gint64 day;
	guint i;

	day = now_seconds(self) / 86400;
	known = lf_professions_get_known(crafter->professions);
	g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; known[i] != NULL; i++) {
		g_autofree gchar *writ = NULL;
		g_autofree gchar *op = NULL;
		const LfPtRecipe *r;
		const gchar *recipe;
		GVariantDict entry;
		gboolean done;

		recipe = lf_server_crafting_writ_recipe(crafter->professions, known[i], day);
		r = recipe != NULL ? lf_professions_table_find_recipe(self->table, recipe) : NULL;
		if (r == NULL)
			continue;
		writ = g_strdup_printf("w%" G_GINT64_FORMAT "-%s", day, known[i]);
		op = derived_id("writ", account, writ);
		done = FALSE;
		(void)lrg_mmo_market_has_operation(self->ledger, op, &done, NULL);
		g_variant_dict_init(&entry, NULL);
		g_variant_dict_insert(&entry, "writ", "s", writ);
		g_variant_dict_insert(&entry, "recipe", "s", r->id);
		g_variant_dict_insert(&entry, "name", "s", r->name);
		g_variant_dict_insert(&entry, "profession", "s", known[i]);
		g_variant_dict_insert(&entry, "reward", "x", writ_reward(self, r));
		g_variant_dict_insert(&entry, "done", "b", done);
		g_variant_builder_add_value(&list, g_variant_dict_end(&entry));
	}
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert_value(&body, "writs", g_variant_builder_end(&list));
	g_variant_dict_insert(&body, "day", "x", day);
	send_reply(self, account, request, LF_CRAFT_ACTION_WRITS, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
}

static void
do_writ(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	Crafter          *crafter,
	GVariant         *args
){
	g_autoptr(GVariant) snapshot = NULL;
	g_autoptr(GVariant) reward = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *op = NULL;
	g_autofree gchar *profession = NULL;
	g_autofree gchar *message = NULL;
	g_autofree gchar *extra = NULL;
	GVariantBuilder builder;
	Outcome outcome;
	LfMarketStatus status;
	const gchar *intent;
	const gchar *writ;
	const gchar *recipe;
	const gchar *dash;
	gint64 day;
	gint64 coins;
	gboolean done;

	intent = intent_of(args);
	day = now_seconds(self) / 86400;
	if (intent == NULL || !g_variant_lookup(args, "writ", "&s", &writ) || writ[0] != 'w' ||
	    (dash = strchr(writ, '-')) == NULL || g_ascii_strtoll(writ + 1, NULL, 10) != day) {
		refuse(self, account, request, LF_CRAFT_ACTION_WRIT, LF_MARKET_STATUS_NOT_FOUND, "No such writ today");
		return;
	}
	if (answer_repeat(self, account, request, LF_CRAFT_ACTION_WRIT, crafter, intent))
		return;
	profession = g_strdup(dash + 1);
	recipe = lf_server_crafting_writ_recipe(crafter->professions, profession, day);
	op = derived_id("writ", account, writ);
	done = FALSE;
	if (recipe == NULL || !lrg_mmo_market_has_operation(self->ledger, op, &done, NULL) || done) {
		refuse(self, account, request, LF_CRAFT_ACTION_WRIT, LF_MARKET_STATUS_DENIED,
		       recipe == NULL ? "No writ for you there today" : "That writ is done for today");
		return;
	}
	message = station_refusal(self, account, recipe);
	if (message != NULL) {
		refuse(self, account, request, LF_CRAFT_ACTION_WRIT, LF_MARKET_STATUS_DENIED, message);
		return;
	}
	snapshot = g_variant_ref_sink(lf_professions_save_state(crafter->professions));
	if (!roll_craft(self, crafter, account, NULL, recipe, grade_of(args), NULL, player_name(self, account),
	                &outcome, &error)) {
		refuse(self, account, request, LF_CRAFT_ACTION_WRIT, LF_MARKET_STATUS_DENIED, error->message);
		return;
	}
	/* the product is handed in: only the reward comes back */
	coins = writ_reward(self, outcome.recipe);
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sx}"));
	g_variant_builder_add(&builder, "{sx}", "coins", coins);
	reward = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_clear_pointer(&outcome.ticket, lf_market_item_unref);
	extra = g_strdup_printf(", handed in for %" G_GINT64_FORMAT " gold", coins);
	status = plan_apply(self, account, crafter,
	                    plan_entry(intent, LF_CRAFT_ACTION_WRIT, "convert", op, outcome.take, reward, NULL,
	                               outcome_body(&outcome, extra), now_seconds(self)),
	                    snapshot, &message);
	outcome_clear(&outcome);
	if (status != LF_MARKET_STATUS_OK) {
		refuse(self, account, request, LF_CRAFT_ACTION_WRIT, status, message);
		return;
	}
	answer_repeat(self, account, request, LF_CRAFT_ACTION_WRIT, crafter, intent);
}

/* ------------------------------------------------------------------ */
/* Orders                                                             */

static gboolean
order_held(
	LfServerCrafting *self,
	Order            *order
){
	return order->worker[0] != '\0' && order->claimed_until > now_seconds(self);
}

static GVariant *
order_view(
	LfServerCrafting *self,
	Order            *order,
	const gchar      *account
){
	const LfPtRecipe *r;
	GVariantDict dict;
	gboolean held;

	r = lf_professions_table_find_recipe(self->table, order->recipe);
	held = order_held(self, order);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "order", "s", order->id);
	g_variant_dict_insert(&dict, "recipe", "s", order->recipe);
	g_variant_dict_insert(&dict, "name", "s", r != NULL ? r->name : order->recipe);
	g_variant_dict_insert(&dict, "profession", "s", order->profession);
	g_variant_dict_insert(&dict, "skill", "u", (guint32)(r != NULL ? MAX(r->skill, 0) : 0));
	g_variant_dict_insert(&dict, "requester-name", "s", order->requester_name);
	g_variant_dict_insert(&dict, "fee", "x", order->fee);
	g_variant_dict_insert(&dict, "time-left", "x", MAX(order->expiry - now_seconds(self), (gint64)0));
	g_variant_dict_insert(&dict, "held", "b", held);
	g_variant_dict_insert(&dict, "worker-name", "s", held ? order->worker_name : "");
	g_variant_dict_insert(&dict, "mine", "b", g_strcmp0(order->requester, account) == 0);
	g_variant_dict_insert(&dict, "holding", "b", held && g_strcmp0(order->worker, account) == 0);
	g_variant_dict_insert(&dict, "addressed", "b", order->crafter[0] != '\0');
	g_variant_dict_insert(&dict, "for-me", "b", g_strcmp0(order->crafter, account) == 0);
	g_variant_dict_insert(&dict, "note", "s", order->note);
	g_variant_dict_insert_value(&dict, "materials", order->materials);
	return g_variant_dict_end(&dict);
}

static void
do_board(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	GVariant         *args
){
	GVariantBuilder list;
	GVariantDict body;
	const gchar *profession;
	gboolean mine;
	guint count;
	guint i;

	if (!g_variant_lookup(args, "profession", "&s", &profession))
		profession = NULL;
	if (!g_variant_lookup(args, "mine", "b", &mine))
		mine = FALSE;
	g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
	count = 0;
	for (i = 0; i < self->orders->len && count < BOARD_PAGE; i++) {
		Order *order = (Order *)g_ptr_array_index(self->orders, i);

		if (order->pending || (profession != NULL && profession[0] != '\0' &&
		                       g_strcmp0(profession, order->profession) != 0))
			continue;
		/* "mine": what I asked for and what I hold */
		if (mine && g_strcmp0(order->requester, account) != 0 &&
		    !(order_held(self, order) && g_strcmp0(order->worker, account) == 0))
			continue;
		/* an order addressed to another crafter is shown to them and its requester only */
		if (!mine && order->crafter[0] != '\0' && g_strcmp0(order->crafter, account) != 0 &&
		    g_strcmp0(order->requester, account) != 0)
			continue;
		g_variant_builder_add_value(&list, order_view(self, order, account));
		count++;
	}
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert_value(&body, "orders", g_variant_builder_end(&list));
	g_variant_dict_insert(&body, "total", "u", (guint32)self->orders->len);
	send_reply(self, account, request, LF_CRAFT_ACTION_BOARD, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
}

/* the escrow of an order: the given resources when they cover the
 * reagents exactly, else the best tiers of the realm materials */
static GVariant *
order_escrow(
	LfServerCrafting  *self,
	const gchar       *account,
	const LfPtRecipe  *r,
	GVariant          *given,
	GError           **error
){
	g_autoptr(LfMaterialsBag) bag = NULL;
	GVariantBuilder builder;
	guint i;

	if (given != NULL) {
		g_autoptr(GHashTable) sums = NULL;
		GVariantIter iter;
		const gchar *resource;
		gint64 count;
		guint distinct;

		sums = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
		g_variant_iter_init(&iter, given);
		distinct = 0;
		while (g_variant_iter_next(&iter, "{&sx}", &resource, &count)) {
			g_autofree gchar *material = NULL;
			gint64 *sum;

			if (count <= 0 || !lf_craft_resource_parse(resource, &material, NULL)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s is no realm material", resource);
				return NULL;
			}
			sum = (gint64 *)g_hash_table_lookup(sums, material);
			if (sum == NULL) {
				sum = g_new0(gint64, 1);
				g_hash_table_insert(sums, g_strdup(material), sum);
			}
			*sum += count;
			distinct++;
		}
		for (i = 0; i < r->reagents->len; i++) {
			const LfPtYield *y = (const LfPtYield *)g_ptr_array_index(r->reagents, i);
			gint64 *sum = (gint64 *)g_hash_table_lookup(sums, y->material);

			if (sum == NULL || *sum != y->lo) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s needs %d %s", r->name, y->lo,
				            y->material);
				return NULL;
			}
		}
		if (g_hash_table_size(sums) != r->reagents->len) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s takes only its reagents", r->name);
			return NULL;
		}
		(void)distinct;
		return g_variant_ref(given);
	}
	/* the best tiers first, as a craft takes them */
	bag = lf_materials_bag_new();
	bag_fill_reagents(self, bag, account, r);
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sx}"));
	for (i = 0; i < r->reagents->len; i++) {
		const LfPtYield *y = (const LfPtYield *)g_ptr_array_index(r->reagents, i);
		gint need;
		gint tier;

		need = y->lo;
		if (lf_materials_bag_get_total(bag, y->material) < need) {
			g_variant_builder_clear(&builder);
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s needs %d %s in your realm materials (you have %d)",
			            r->name, y->lo, lf_professions_table_get_name(self->table, y->material),
			            lf_materials_bag_get_total(bag, y->material));
			return NULL;
		}
		for (tier = LAST_TIER; tier >= FIRST_TIER && need > 0; tier--) {
			g_autofree gchar *resource = NULL;
			gint have;
			gint use;

			have = lf_materials_bag_get_count(bag, y->material, (LfItemTier)tier);
			use = MIN(have, need);
			if (use <= 0)
				continue;
			resource = lf_craft_material_resource(y->material, (LfItemTier)tier);
			g_variant_builder_add(&builder, "{sx}", resource, (gint64)use);
			need -= use;
		}
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

static guint
open_orders_of(
	LfServerCrafting *self,
	const gchar      *account
){
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < self->orders->len; i++)
		if (g_strcmp0(((Order *)g_ptr_array_index(self->orders, i))->requester, account) == 0)
			count++;
	return count;
}

static gchar *
order_id_for(
	const gchar *account,
	const gchar *intent
){
	g_autofree gchar *op = NULL;

	op = derived_id("o", account, intent);
	/* "o-<40 hex>" is a valid ledger id already */
	return g_steal_pointer(&op);
}

static void
do_post(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	GVariant         *args
){
	g_autoptr(GVariant) given = NULL;
	g_autoptr(GVariant) escrow = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *id = NULL;
	const LfPtRecipe *r;
	const gchar *intent;
	const gchar *recipe;
	const gchar *crafter;
	const gchar *note;
	GVariantDict body;
	Order *order;
	guint32 hours;
	gint64 fee;

	intent = intent_of(args);
	if (intent == NULL || !g_variant_lookup(args, "recipe", "&s", &recipe) ||
	    (r = lf_professions_table_find_recipe(self->table, recipe)) == NULL ||
	    !g_variant_lookup(args, "fee", "x", &fee) || !g_variant_lookup(args, "hours", "u", &hours)) {
		refuse(self, account, request, LF_CRAFT_ACTION_POST, LF_MARKET_STATUS_INVALID,
		       "A recipe, a fee and how many hours");
		return;
	}
	id = order_id_for(account, intent);
	order = find_order(self, id);
	if (order != NULL && !order->pending) {
		/* the same intent again: already posted */
		g_variant_dict_init(&body, NULL);
		g_variant_dict_insert(&body, "order", "s", id);
		g_variant_dict_insert(&body, "text", "s", "Your order is on the board.");
		send_reply(self, account, request, LF_CRAFT_ACTION_POST, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
		return;
	}
	if (fee < 0 || fee > (gint64)lf_server_config_get_crafting_max_fee(self->config)) {
		refuse(self, account, request, LF_CRAFT_ACTION_POST, LF_MARKET_STATUS_PRICE, "That fee is out of bounds");
		return;
	}
	if (hours < 1 || hours > LF_CRAFT_MAX_DURATION_HOURS) {
		refuse(self, account, request, LF_CRAFT_ACTION_POST, LF_MARKET_STATUS_INVALID,
		       "An order runs one hour to a week");
		return;
	}
	if (!g_variant_lookup(args, "crafter", "&s", &crafter))
		crafter = "";
	if (crafter[0] != '\0' && (!lf_online_account_is_valid(crafter) || g_strcmp0(crafter, account) == 0)) {
		refuse(self, account, request, LF_CRAFT_ACTION_POST, LF_MARKET_STATUS_INVALID, "No such crafter");
		return;
	}
	if (!g_variant_lookup(args, "note", "&s", &note))
		note = "";
	if (open_orders_of(self, account) >= lf_server_config_get_crafting_max_orders(self->config) ||
	    self->orders->len >= lf_server_config_get_crafting_board_size(self->config)) {
		refuse(self, account, request, LF_CRAFT_ACTION_POST, LF_MARKET_STATUS_LIMIT, "The board is full for you");
		return;
	}
	given = g_variant_lookup_value(args, "materials", G_VARIANT_TYPE("a{sx}"));
	escrow = order_escrow(self, account, r, given, &error);
	if (escrow == NULL) {
		refuse(self, account, request, LF_CRAFT_ACTION_POST, LF_MARKET_STATUS_INSUFFICIENT, error->message);
		return;
	}

	/* --- the board entry first, pending: the start drops it if no order follows --- */
	if (order == NULL) {
		order = g_new0(Order, 1);
		order->id = g_strdup(id);
		g_ptr_array_add(self->orders, order);
	} else {
		g_clear_pointer(&order->materials, g_variant_unref);
		g_free(order->requester);
		g_free(order->requester_name);
		g_free(order->recipe);
		g_free(order->profession);
		g_free(order->crafter);
		g_free(order->worker);
		g_free(order->worker_name);
		g_free(order->note);
	}
	order->requester = g_strdup(account);
	order->requester_name = g_strdup(player_name(self, account));
	order->recipe = g_strdup(r->id);
	order->profession = g_strdup(r->profession);
	order->crafter = g_strdup(crafter);
	order->worker = g_strdup("");
	order->worker_name = g_strdup("");
	order->note = g_utf8_substring(note, 0, MIN(g_utf8_strlen(note, -1), 120));
	order->materials = g_variant_ref(escrow);
	order->fee = fee;
	order->cut = lf_server_config_get_crafting_cut(self->config);
	order->created = now_seconds(self);
	order->expiry = order->created + (gint64)hours * 3600;
	order->pending = TRUE;
	if (!save_board(self, &error)) {
		remove_order(self, id);
		refuse(self, account, request, LF_CRAFT_ACTION_POST, LF_MARKET_STATUS_FAILED, error->message);
		return;
	}
	if (!lrg_mmo_market_order_create(self->ledger, account, id, LF_SERVER_CRAFTING_HOUSE, escrow, fee, order->cut,
	                                 hours * 3600u, &error)) {
		LfMarketStatus status;

		status = ledger_status(error);
		remove_order(self, id);
		store_board(self);
		refuse(self, account, request, LF_CRAFT_ACTION_POST, status,
		       status == LF_MARKET_STATUS_INSUFFICIENT ? "Not enough materials or gold in your purse"
		                                               : "The order could not be posted");
		return;
	}
	order->pending = FALSE;
	store_board(self);
	if (crafter[0] != '\0') {
		g_autofree gchar *text = g_strdup_printf("%s asks you to craft %s.", order->requester_name, r->name);

		notify(self, crafter, "posted", id, text);
	}
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "order", "s", id);
	g_variant_dict_insert(&body, "text", "s", "Your order is on the board.");
	g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self->market, account), 0));
	send_reply(self, account, request, LF_CRAFT_ACTION_POST, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
}

static void
do_claim(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	LfCraftAction     action,
	Crafter          *crafter,
	GVariant         *args
){
	g_autoptr(GVariant) ledger = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *op = NULL;
	g_autofree gchar *text = NULL;
	const LfPtRecipe *r;
	const gchar *id;
	GVariantDict body;
	Order *order;
	gboolean ok;

	if (!g_variant_lookup(args, "order", "&s", &id) || (order = find_order(self, id)) == NULL || order->pending) {
		refuse(self, account, request, action, LF_MARKET_STATUS_NOT_FOUND, "No such order");
		return;
	}
	r = lf_professions_table_find_recipe(self->table, order->recipe);
	if (action == LF_CRAFT_ACTION_CLAIM) {
		if (order->crafter[0] != '\0' && g_strcmp0(order->crafter, account) != 0) {
			refuse(self, account, request, action, LF_MARKET_STATUS_DENIED, "That order is for another crafter");
			return;
		}
		if (r == NULL || !lf_professions_knows_recipe(crafter->professions, r->id) ||
		    lf_professions_get_skill(crafter->professions, r->profession) < (guint)MAX(r->skill, 0)) {
			refuse(self, account, request, action, LF_MARKET_STATUS_DENIED, "You cannot craft that yet");
			return;
		}
		op = fresh_operation(self, "claim");
		ok = lrg_mmo_market_order_claim(self->ledger, account, id,
		                                lf_server_config_get_crafting_claim_seconds(self->config), op, &error);
	} else {
		ok = lrg_mmo_market_order_release(self->ledger, account, id, &error);
	}
	if (!ok) {
		refuse(self, account, request, action, ledger_status(error),
		       action == LF_CRAFT_ACTION_CLAIM ? "Someone else holds that order" : "You do not hold that order");
		return;
	}
	ledger = lrg_mmo_market_order_inspect(self->ledger, id, NULL);
	if (ledger != NULL)
		order_sync(self, order, ledger);
	store_board(self);
	text = g_strdup_printf(action == LF_CRAFT_ACTION_CLAIM ? "%s took your order for %s."
	                                                       : "%s gave your order for %s up.",
	                       player_name(self, account), r != NULL ? r->name : order->recipe);
	notify(self, order->requester, action == LF_CRAFT_ACTION_CLAIM ? "claimed" : "released", id, text);
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert_value(&body, "entry", order_view(self, order, account));
	g_variant_dict_insert(&body, "text", "s", action == LF_CRAFT_ACTION_CLAIM ? "The order is yours to craft."
	                                                                         : "You gave the order up.");
	send_reply(self, account, request, action, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
}

static void
do_fulfil(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	Crafter          *crafter,
	GVariant         *args
){
	g_autoptr(GVariant) snapshot = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *op = NULL;
	g_autofree gchar *ticket = NULL;
	g_autofree gchar *message = NULL;
	g_autofree gchar *extra = NULL;
	g_autofree gchar *order_id = NULL;
	g_autofree gchar *requester = NULL;
	g_autoptr(GVariant) planned = NULL;
	GVariantDict entry;
	Outcome outcome;
	LfMarketStatus status;
	const gchar *intent;
	const gchar *id;
	Order *order;
	gint64 pay;

	intent = intent_of(args);
	if (intent == NULL || !g_variant_lookup(args, "order", "&s", &id)) {
		refuse(self, account, request, LF_CRAFT_ACTION_FULFIL, LF_MARKET_STATUS_INVALID, "Which order?");
		return;
	}
	if (answer_repeat(self, account, request, LF_CRAFT_ACTION_FULFIL, crafter, intent))
		return;
	order = find_order(self, id);
	if (order == NULL || order->pending) {
		refuse(self, account, request, LF_CRAFT_ACTION_FULFIL, LF_MARKET_STATUS_NOT_FOUND, "No such order");
		return;
	}
	if (!order_held(self, order) || g_strcmp0(order->worker, account) != 0) {
		refuse(self, account, request, LF_CRAFT_ACTION_FULFIL, LF_MARKET_STATUS_DENIED, "You do not hold that order");
		return;
	}
	message = station_refusal(self, account, order->recipe);
	if (message != NULL) {
		refuse(self, account, request, LF_CRAFT_ACTION_FULFIL, LF_MARKET_STATUS_DENIED, message);
		return;
	}
	order_id = g_strdup(order->id);
	requester = g_strdup(order->requester);
	snapshot = g_variant_ref_sink(lf_professions_save_state(crafter->professions));
	ticket = order_ticket_id(order_id);
	if (!roll_craft(self, crafter, account, order->materials, order->recipe, grade_of(args), ticket,
	                player_name(self, account), &outcome, &error)) {
		refuse(self, account, request, LF_CRAFT_ACTION_FULFIL, LF_MARKET_STATUS_DENIED, error->message);
		return;
	}
	op = derived_id("ful", account, intent);
	pay = order->fee - lrg_mmo_market_lot_cut(order->fee, order->cut);
	extra = g_strdup_printf(" for %s; %" G_GINT64_FORMAT " gold to your purse", order->requester_name, pay);
	planned = g_variant_ref_sink(plan_entry(intent, LF_CRAFT_ACTION_FULFIL, "fulfil", op, NULL, outcome.product,
	                                        outcome.ticket, outcome_body(&outcome, extra), now_seconds(self)));
	g_variant_dict_init(&entry, planned);
	g_variant_dict_insert(&entry, "order", "s", order_id);
	g_variant_dict_insert(&entry, "requester", "s", requester);
	status = plan_apply(self, account, crafter, g_variant_dict_end(&entry), snapshot, &message);
	outcome_clear(&outcome);
	if (status != LF_MARKET_STATUS_OK) {
		refuse(self, account, request, LF_CRAFT_ACTION_FULFIL, status, message);
		return;
	}
	answer_repeat(self, account, request, LF_CRAFT_ACTION_FULFIL, crafter, intent);
}

static void
do_cancel(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	GVariant         *args
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *worker = NULL;
	g_autofree gchar *id = NULL;
	const gchar *given;
	GVariantDict body;
	Order *order;

	if (!g_variant_lookup(args, "order", "&s", &given) || (order = find_order(self, given)) == NULL ||
	    order->pending) {
		refuse(self, account, request, LF_CRAFT_ACTION_CANCEL, LF_MARKET_STATUS_NOT_FOUND, "No such order");
		return;
	}
	if (g_strcmp0(order->requester, account) != 0) {
		refuse(self, account, request, LF_CRAFT_ACTION_CANCEL, LF_MARKET_STATUS_DENIED, "That is not your order");
		return;
	}
	if (!lrg_mmo_market_order_cancel(self->ledger, account, given, &error)) {
		refuse(self, account, request, LF_CRAFT_ACTION_CANCEL, ledger_status(error),
		       "A crafter holds that order; it can be withdrawn when they give it up or their claim runs out");
		return;
	}
	id = g_strdup(order->id);
	worker = g_strdup(order->worker);
	remove_order(self, id);
	store_board(self);
	if (worker[0] != '\0')
		notify(self, worker, "cancelled", id, "A crafting order you took was withdrawn.");
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "order", "s", id);
	g_variant_dict_insert(&body, "text", "s", "Withdrawn: the materials and the fee are back.");
	g_variant_dict_insert(&body, "coins", "x", MAX(lf_server_market_get_purse(self->market, account), 0));
	send_reply(self, account, request, LF_CRAFT_ACTION_CANCEL, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
}

/* ------------------------------------------------------------------ */
/* Resolve                                                            */

static void
do_resolve(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	Crafter          *crafter,
	GVariant         *args
){
	g_autoptr(GVariant) pending = NULL;
	GVariantBuilder resolved;
	GVariantDict body;
	GVariantIter iter;
	const gchar *intent;
	guint32 action;
	guint count;

	pending = g_variant_lookup_value(args, "pending", G_VARIANT_TYPE("a(us)"));
	if (pending == NULL || g_variant_n_children(pending) > RESOLVE_MAX) {
		refuse(self, account, request, LF_CRAFT_ACTION_RESOLVE, LF_MARKET_STATUS_INVALID, "Nothing to resolve");
		return;
	}
	g_variant_builder_init(&resolved, G_VARIANT_TYPE("aa{sv}"));
	count = 0;
	g_variant_iter_init(&iter, pending);
	while (g_variant_iter_next(&iter, "(u&s)", &action, &intent)) {
		g_autofree gchar *op = NULL;
		GVariantDict outcome;
		gboolean applied;
		GVariant *entry;

		if (!lf_online_account_is_valid(intent))
			continue;
		applied = FALSE;
		switch ((LfCraftAction)action) {
		case LF_CRAFT_ACTION_DEPOSIT:
		case LF_CRAFT_ACTION_WITHDRAW:
			op = derived_id(action == LF_CRAFT_ACTION_DEPOSIT ? "dmat" : "wmat", account, intent);
			(void)lrg_mmo_market_has_operation(self->ledger, op, &applied, NULL);
			break;
		case LF_CRAFT_ACTION_POST: {
			g_autoptr(GVariant) order = NULL;
			g_autofree gchar *id = order_id_for(account, intent);

			order = lrg_mmo_market_order_inspect(self->ledger, id, NULL);
			applied = order != NULL;
			break;
		}
		default: {
			const gchar *status;

			entry = journal_find(crafter, intent);
			applied = entry != NULL && g_variant_lookup(entry, "status", "&s", &status) &&
			          g_strcmp0(status, "applied") == 0;
			break;
		}
		}
		g_variant_dict_init(&outcome, NULL);
		g_variant_dict_insert(&outcome, "action", "u", action);
		g_variant_dict_insert(&outcome, "intent", "s", intent);
		g_variant_dict_insert(&outcome, "applied", "b", applied);
		g_variant_builder_add_value(&resolved, g_variant_dict_end(&outcome));
		count++;
	}
	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert_value(&body, "resolved", g_variant_builder_end(&resolved));
	send_reply(self, account, request, LF_CRAFT_ACTION_RESOLVE, LF_MARKET_STATUS_OK, g_variant_dict_end(&body));
	(void)count;
}

/* ------------------------------------------------------------------ */
/* Dispatch                                                           */

static gboolean
take_token(
	LfServerCrafting *self,
	const gchar      *account
){
	Bucket *bucket;
	gint64 now;
	gdouble burst;

	burst = (gdouble)lf_server_config_get_crafting_burst(self->config);
	now = g_get_monotonic_time();
	bucket = (Bucket *)g_hash_table_lookup(self->buckets, account);
	if (bucket == NULL) {
		bucket = g_new0(Bucket, 1);
		bucket->tokens = burst;
		bucket->last_us = now;
		g_hash_table_replace(self->buckets, g_strdup(account), bucket);
	}
	bucket->tokens = MIN(burst, bucket->tokens + (gdouble)(now - bucket->last_us) / G_USEC_PER_SEC *
	                                             lf_server_config_get_crafting_rate(self->config));
	bucket->last_us = now;
	if (bucket->tokens < 1.0)
		return FALSE;
	bucket->tokens -= 1.0;
	return TRUE;
}

void
lf_server_crafting_handle(
	LfServerCrafting *self,
	const gchar      *account,
	GVariant         *payload
){
	g_autoptr(GVariant) args = NULL;
	g_autoptr(GError) error = NULL;
	Crafter *crafter;
	guint64 request;
	guint32 action;

	g_return_if_fail(LF_IS_SERVER_CRAFTING(self));
	g_return_if_fail(account != NULL && payload != NULL);

	g_variant_get(payload, "(tu@a{sv})", &request, &action, &args);
	if (!lf_server_config_get_crafting(self->config)) {
		refuse(self, account, request, (LfCraftAction)action, LF_MARKET_STATUS_CLOSED,
		       "This realm has no online professions");
		return;
	}
	if (lf_server_is_player_guest(self->server, account)) {
		refuse(self, account, request, (LfCraftAction)action, LF_MARKET_STATUS_CLOSED,
		       "Guests have no realm professions; register an account");
		return;
	}
	if (!take_token(self, account)) {
		refuse(self, account, request, (LfCraftAction)action, LF_MARKET_STATUS_RATE_LIMITED, "Slow down");
		return;
	}
	crafter = crafter_load(self, account, &error);
	if (crafter == NULL) {
		g_warning("online crafting: %s's professions: %s", account, error->message);
		refuse(self, account, request, (LfCraftAction)action, LF_MARKET_STATUS_FAILED,
		       "Your realm professions cannot be read");
		return;
	}
	switch ((LfCraftAction)action) {
	case LF_CRAFT_ACTION_STATE:
		state_reply(self, account, request, LF_CRAFT_ACTION_STATE, crafter, NULL);
		break;
	case LF_CRAFT_ACTION_LEARN:
	case LF_CRAFT_ACTION_UNLEARN:
	case LF_CRAFT_ACTION_SPECIALISE:
		do_professions(self, account, request, (LfCraftAction)action, crafter, args);
		break;
	case LF_CRAFT_ACTION_TRAIN:
	case LF_CRAFT_ACTION_LEARN_RECIPE:
		do_paid(self, account, request, (LfCraftAction)action, crafter, args);
		break;
	case LF_CRAFT_ACTION_DEPOSIT:
	case LF_CRAFT_ACTION_WITHDRAW:
		do_material_move(self, account, request, (LfCraftAction)action, args);
		break;
	case LF_CRAFT_ACTION_GATHER:
		do_gather(self, account, request, crafter, args);
		break;
	case LF_CRAFT_ACTION_CRAFT:
		do_craft(self, account, request, crafter, args);
		break;
	case LF_CRAFT_ACTION_BOARD:
		do_board(self, account, request, args);
		break;
	case LF_CRAFT_ACTION_POST:
		do_post(self, account, request, args);
		break;
	case LF_CRAFT_ACTION_CLAIM:
	case LF_CRAFT_ACTION_RELEASE:
		do_claim(self, account, request, (LfCraftAction)action, crafter, args);
		break;
	case LF_CRAFT_ACTION_FULFIL:
		do_fulfil(self, account, request, crafter, args);
		break;
	case LF_CRAFT_ACTION_CANCEL:
		do_cancel(self, account, request, args);
		break;
	case LF_CRAFT_ACTION_WRITS:
		do_writs(self, account, request, crafter);
		break;
	case LF_CRAFT_ACTION_WRIT:
		do_writ(self, account, request, crafter, args);
		break;
	case LF_CRAFT_ACTION_RESOLVE:
		do_resolve(self, account, request, crafter, args);
		break;
	case LF_CRAFT_ACTION_IMPORT:
		do_import(self, account, request, crafter, args);
		break;
	case LF_CRAFT_ACTION_NOTIFY:
	default:
		refuse(self, account, request, (LfCraftAction)action, LF_MARKET_STATUS_INVALID, "unknown request");
		break;
	}
}

/* ------------------------------------------------------------------ */
/* M18 integration: importing the game's crafts once                  */

/* the most material stacks one import may bring */
#define IMPORT_MAX_STACKS (512)

/*
 * import_check:
 * Everything of an imported professions state the restore does not
 * check itself: every learned profession's cap is one of its ranks'
 * caps, every known recipe's required skill is within its profession's
 * skill, every material of the bag is the table's, no stack too big.
 */
static gboolean
import_check(
	LfServerCrafting  *self,
	LfProfessions     *scratch,
	GError           **error
){
	g_auto(GStrv) known = NULL;
	g_auto(GStrv) recipes = NULL;
	g_auto(GStrv) materials = NULL;
	LfMaterialsBag *bag;
	guint stacks;
	guint i;
	gint tier;

	known = lf_professions_get_known(scratch);
	for (i = 0; known[i] != NULL; i++) {
		const LfPtProfession *p;

		p = lf_professions_table_find_profession(self->table, known[i]);
		if (p == NULL || lrg_profession_def_get_tier_for_cap(p->def,
		                     lf_professions_get_max_skill(scratch, known[i])) < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a rank the game has not", known[i]);
			return FALSE;
		}
	}
	recipes = lf_professions_get_recipes(scratch, NULL);
	for (i = 0; recipes[i] != NULL; i++) {
		const LfPtRecipe *r;

		r = lf_professions_table_find_recipe(self->table, recipes[i]);
		if (r == NULL || !lf_professions_knows(scratch, r->profession) ||
		    (gint)lf_professions_get_skill(scratch, r->profession) < r->skill) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a recipe beyond the skill", recipes[i]);
			return FALSE;
		}
	}
	bag = lf_professions_get_bag(scratch);
	materials = lf_materials_bag_get_materials(bag);
	stacks = 0;
	for (i = 0; materials[i] != NULL; i++) {
		if (lf_professions_table_find_material(self->table, materials[i]) == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: no such material", materials[i]);
			return FALSE;
		}
		for (tier = FIRST_TIER; tier <= LAST_TIER; tier++) {
			gint count;

			count = lf_materials_bag_get_count(bag, materials[i], (LfItemTier)tier);
			if (count <= 0)
				continue;
			if ((gint64)count > LF_SERVER_WORLD_MAX_MATERIALS || ++stacks > IMPORT_MAX_STACKS) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the bag holds more than one may bring");
				return FALSE;
			}
		}
	}
	return TRUE;
}

/*
 * do_import:
 * The game's professions and materials bag, once per account: refused
 * for a second import, once the realm professions were begun, and as a
 * whole on any lie (the restore's own checks and import_check()).  The
 * crafter record and the realm character (its materials and the mark)
 * are written in one store transaction (the gaps unit,
 * lf_server_world_import_crafts_with()): exactly once, all or none.
 */
static void
do_import(
	LfServerCrafting *self,
	const gchar      *account,
	guint64           request,
	Crafter          *crafter,
	GVariant         *args
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) materials = NULL;
	g_autoptr(GVariant) clean = NULL;
	g_autoptr(GVariant) old = NULL;
	g_autoptr(LfProfessions) scratch = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) known = NULL;
	LfServerWorld *world;
	GVariantIter iter;
	const gchar *resource;
	gint64 count;
	gint64 total;

	world = lf_server_get_world(self->server);
	if (lf_server_world_crafts_imported(world, account)) {
		refuse(self, account, request, LF_CRAFT_ACTION_IMPORT, LF_MARKET_STATUS_DENIED,
		       "Your crafts were imported into this realm already");
		return;
	}
	known = lf_professions_get_known(crafter->professions);
	if (known[0] != NULL) {
		refuse(self, account, request, LF_CRAFT_ACTION_IMPORT, LF_MARKET_STATUS_DENIED,
		       "Your realm professions were begun already");
		return;
	}
	state = g_variant_lookup_value(args, "professions", G_VARIANT_TYPE_VARDICT);
	scratch = lf_professions_new(self->table);
	if (state == NULL || !lf_professions_restore_state(scratch, state, &error) ||
	    !import_check(self, scratch, &error)) {
		refuse(self, account, request, LF_CRAFT_ACTION_IMPORT, LF_MARKET_STATUS_INVALID,
		       error != NULL ? error->message : "No professions to import");
		return;
	}
	materials = bag_resources(lf_professions_get_bag(scratch));
	/* the realm materials of the crafter stay the ledger's */
	lf_materials_bag_clear(lf_professions_get_bag(scratch));
	clean = g_variant_ref_sink(lf_professions_save_state(scratch));
	/* the gaps unit: the crafter's professions and the realm character's
	 * materials and mark go in one transaction (exactly once: a crash
	 * leaves both or neither); the professions take effect after it */
	old = g_variant_ref_sink(lf_professions_save_state(crafter->professions));
	if (!lf_professions_restore_state(crafter->professions, clean, &error)) {
		g_warning("online crafting: import of %s: %s", account, error->message);
		refuse(self, account, request, LF_CRAFT_ACTION_IMPORT, LF_MARKET_STATUS_FAILED,
		       "The realm could not keep your professions");
		return;
	}
	if (!lf_server_world_import_crafts_with(world, account, materials, LF_SERVER_RECORD_CRAFTER, account,
	                                        crafter_sections(crafter), &error)) {
		g_autoptr(GError) back = NULL;

		/* nothing was written: the professions as they were */
		if (!lf_professions_restore_state(crafter->professions, old, &back))
			g_warning("online crafting: import of %s: %s", account, back->message);
		refuse(self, account, request, LF_CRAFT_ACTION_IMPORT,
		       g_error_matches(error, LF_ERROR, LF_ERROR_INVALID_DATA) ? LF_MARKET_STATUS_INVALID
		       : (g_error_matches(error, LF_ERROR, LF_ERROR_NOT_ALLOWED) ? LF_MARKET_STATUS_DENIED
		                                                                 : LF_MARKET_STATUS_FAILED),
		       error->message);
		return;
	}
	total = 0;
	if (materials != NULL) {
		g_variant_iter_init(&iter, materials);
		while (g_variant_iter_next(&iter, "{&sx}", &resource, &count))
			total += count;
	}
	{
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("Imported your professions and %" G_GINT64_FORMAT " materials", total);
		state_reply(self, account, request, LF_CRAFT_ACTION_IMPORT, crafter, text);
	}
}

/* ------------------------------------------------------------------ */
/* Expiry                                                             */

guint
lf_server_crafting_sweep(LfServerCrafting *self)
{
	g_autoptr(GPtrArray) due = NULL;
	gint64 now;
	guint settled;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_CRAFTING(self), 0);

	now = now_seconds(self);
	if (now == self->last_sweep)
		return 0;
	self->last_sweep = now;
	due = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < self->orders->len; i++) {
		Order *order = (Order *)g_ptr_array_index(self->orders, i);

		if (!order->pending && order->expiry <= now)
			g_ptr_array_add(due, g_strdup(order->id));
	}
	settled = 0;
	for (i = 0; i < due->len; i++) {
		g_autoptr(GError) error = NULL;
		g_autofree gchar *requester = NULL;
		const gchar *id = (const gchar *)g_ptr_array_index(due, i);
		Order *order;

		if (!lrg_mmo_market_order_settle(self->ledger, id, &error)) {
			g_warning("online crafting: cannot settle %s: %s", id, error->message);
			continue;
		}
		order = find_order(self, id);
		requester = order != NULL ? g_strdup(order->requester) : NULL;
		remove_order(self, id);
		notify(self, requester, "expired", id, "A crafting order of yours expired: the materials and the fee are back.");
		settled++;
	}
	if (settled > 0)
		store_board(self);
	return settled;
}

/* ------------------------------------------------------------------ */
/* The start: board and journals                                      */

static void
reconcile_board(LfServerCrafting *self)
{
	gboolean changed;
	guint i;

	changed = FALSE;
	i = 0;
	while (i < self->orders->len) {
		g_autoptr(GVariant) ledger = NULL;
		g_autoptr(GError) error = NULL;
		Order *order = (Order *)g_ptr_array_index(self->orders, i);
		guchar state;

		ledger = lrg_mmo_market_order_inspect(self->ledger, order->id, &error);
		if (ledger == NULL) {
			if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
				g_warning("online crafting: order %s: %s", order->id, error->message);
				i++;
				continue;
			}
			/* written but never created: nothing was escrowed */
			if (!order->pending)
				g_warning("online crafting: order %s is on the board but not in the ledger; dropped", order->id);
			g_ptr_array_remove_index(self->orders, i);
			changed = TRUE;
			continue;
		}
		g_variant_get(ledger, "(&s&s@a{sx}xux&sxy)", NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &state);
		if (state == LRG_MMO_MARKET_ORDER_OPEN) {
			if (order->pending)
				changed = TRUE;
			order->pending = FALSE;
			order_sync(self, order, ledger);
			i++;
			continue;
		}
		/* closed meanwhile: a fulfilled order's ticket reaches its requester */
		if (state == LRG_MMO_MARKET_ORDER_FULFILLED) {
			g_autofree gchar *ticket = order_ticket_id(order->id);
			g_autoptr(GVariant) item = lrg_mmo_market_get_item(self->ledger, ticket, NULL);

			if (item != NULL)
				deliver_ticket(self, order->requester, ticket, order->worker, "Your crafting order");
		}
		g_ptr_array_remove_index(self->orders, i);
		changed = TRUE;
	}
	if (changed)
		store_board(self);
}

static void
reconcile_journals(LfServerCrafting *self)
{
	g_autoptr(GVariant) section = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) accounts = NULL;
	guint i;

	section = lf_server_store_load_realm_section(self->store, "crafting", NULL);
	if (section == NULL || !g_variant_lookup(section, "pending", "^as", &accounts))
		return;
	for (i = 0; accounts[i] != NULL; i++) {
		g_autoptr(GError) local = NULL;
		Crafter *crafter;
		guint j;

		crafter = crafter_load(self, accounts[i], &local);
		if (crafter == NULL) {
			/* kept named: an administrator looks, the next start tries again */
			g_warning("online crafting: cannot finish %s's crafts: %s", accounts[i], local->message);
			g_hash_table_add(self->pending, g_strdup(accounts[i]));
			continue;
		}
		for (j = 0; j < crafter->journal->len; j++) {
			g_autoptr(GError) run = NULL;
			GVariant *entry = (GVariant *)g_ptr_array_index(crafter->journal, j);
			const gchar *status;
			const gchar *op;
			gboolean applied;

			if (!g_variant_lookup(entry, "status", "&s", &status) || g_strcmp0(status, "planned") != 0)
				continue;
			applied = FALSE;
			if (g_variant_lookup(entry, "op", "&s", &op) && op[0] != '\0')
				(void)lrg_mmo_market_has_operation(self->ledger, op, &applied, NULL);
			if (applied || plan_run(self, accounts[i], entry, &run)) {
				plan_finish(self, accounts[i], entry);
				journal_set_status(crafter, entry, "applied");
				g_message("online crafting: finished a planned craft of %s", accounts[i]);
			} else {
				/* the ledger refuses it now (a claim that lapsed meanwhile):
				 * nothing moved; the skill gained stays */
				journal_set_status(crafter, entry, "failed");
				g_message("online crafting: a planned craft of %s failed at the start: %s", accounts[i],
				          run != NULL ? run->message : "?");
			}
		}
		if (!crafter_save(self, accounts[i], crafter, &local)) {
			g_warning("online crafting: cannot write %s's journal: %s", accounts[i], local->message);
			g_hash_table_add(self->pending, g_strdup(accounts[i]));
		}
	}
	if (!save_pending(self, &error))
		g_warning("online crafting: cannot write the crafting section: %s", error->message);
}

static gboolean
load_board(
	LfServerCrafting  *self,
	GError           **error
){
	g_autoptr(GVariant) sections = NULL;
	g_autoptr(GVariant) orders = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autoptr(GError) local = NULL;
	GVariantIter iter;
	GVariant *record;

	sections = lf_server_store_load_record(self->store, LF_SERVER_RECORD_BOARD, BOARD_NAME, &local);
	if (sections == NULL) {
		if (g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND))
			return TRUE;
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	orders = g_variant_lookup_value(sections, "orders", G_VARIANT_TYPE_VARDICT);
	entries = orders != NULL ? g_variant_lookup_value(orders, "entries", G_VARIANT_TYPE("aa{sv}")) : NULL;
	if (entries == NULL)
		return TRUE;
	g_variant_iter_init(&iter, entries);
	while ((record = g_variant_iter_next_value(&iter)) != NULL) {
		Order *order = order_new_from_variant(record);

		if (order != NULL)
			g_ptr_array_add(self->orders, order);
		else
			g_warning("online crafting: a board entry does not read; skipped");
		g_variant_unref(record);
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Object                                                             */

/* a remembered room description; NULL stands for an unknown room */
static void
description_free(gpointer data)
{
	if (data != NULL)
		g_variant_unref((GVariant *)data);
}

static void
lf_server_crafting_dispose(GObject *object)
{
	LfServerCrafting *self;

	self = LF_SERVER_CRAFTING(object);
	if (self->ledger != NULL)
		lrg_mmo_market_set_clock(self->ledger, NULL, NULL, NULL);
	g_clear_object(&self->ledger);
	g_clear_object(&self->store);
	g_clear_object(&self->config);
	g_clear_object(&self->table);
	g_clear_object(&self->random);
	g_clear_object(&self->world);
	G_OBJECT_CLASS(lf_server_crafting_parent_class)->dispose(object);
}

static void
lf_server_crafting_finalize(GObject *object)
{
	LfServerCrafting *self;

	self = LF_SERVER_CRAFTING(object);
	g_hash_table_unref(self->crafters);
	g_ptr_array_unref(self->orders);
	g_hash_table_unref(self->pending);
	g_hash_table_unref(self->buckets);
	g_hash_table_unref(self->rooms);
	g_hash_table_unref(self->spots);
	g_hash_table_unref(self->placed);
	g_free(self->nonce);
	G_OBJECT_CLASS(lf_server_crafting_parent_class)->finalize(object);
}

static void
lf_server_crafting_class_init(LfServerCraftingClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_server_crafting_dispose;
	object_class->finalize = lf_server_crafting_finalize;
}

static void
lf_server_crafting_init(LfServerCrafting *self)
{
	self->crafters = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, crafter_free);
	self->orders = g_ptr_array_new_with_free_func(order_free);
	self->pending = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->buckets = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->nonce = g_uuid_string_random();
	self->last_sweep = -1;
	self->rooms = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, description_free);
	self->placed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_array_unref);
	self->spots = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
}

LfServerCrafting *
lf_server_crafting_new(
	LfServer        *server,
	LfServerStore   *store,
	LfServerConfig  *config,
	LfServerMarket  *market,
	GError         **error
){
	g_autoptr(LfServerCrafting) self = NULL;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);
	g_return_val_if_fail(LF_IS_SERVER_STORE(store), NULL);
	g_return_val_if_fail(LF_IS_SERVER_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_SERVER_MARKET(market), NULL);

	self = (LfServerCrafting *)g_object_new(LF_TYPE_SERVER_CRAFTING, NULL);
	self->server = server;
	self->store = (LfServerStore *)g_object_ref(store);
	self->config = (LfServerConfig *)g_object_ref(config);
	self->market = market;
	self->table = lf_professions_table_get_default();
	if (self->table == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "online crafting: no professions table");
		return NULL;
	}
	g_object_ref(self->table);
	self->random = lf_random_new((guint64)g_get_real_time() ^ ((guint64)g_random_int() << 32));
	self->ledger = lrg_mmo_market_new((LrgMmoStore *)lf_server_store_get_backend(store));
	lrg_mmo_market_set_clock(self->ledger, ledger_clock, self, NULL);
	if (!load_board(self, error))
		return NULL;
	reconcile_journals(self);
	reconcile_board(self);
	return g_steal_pointer(&self);
}

guint
lf_server_crafting_get_order_count(LfServerCrafting *self)
{
	g_return_val_if_fail(LF_IS_SERVER_CRAFTING(self), 0);
	return self->orders->len;
}

GVariant *
lf_server_crafting_get_order(
	LfServerCrafting *self,
	const gchar      *order
){
	Order *found;

	g_return_val_if_fail(LF_IS_SERVER_CRAFTING(self), NULL);

	found = find_order(self, order);
	return found != NULL ? g_variant_ref_sink(order_to_variant(found)) : NULL;
}

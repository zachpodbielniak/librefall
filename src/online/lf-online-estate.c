/*
 * lf-online-estate.c - the estate's wire checks and the client's service
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.3.  The client keeps the requests it sent (their action
 * and arguments, with the intent id) so one can be retried with the same
 * intent, and the answers of the last 64.  It changes nothing in the
 * game by itself: purses, deeds and businesses live on the server.
 */

#include "librefall.h"
#include "online/lf-feature-online-private.h"

#include <string.h>

G_DEFINE_ENUM_TYPE(LfOnlineEstateAction, lf_online_estate_action,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_SUMMARY, "summary"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_MARKET, "market"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_APPRAISE, "appraise"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_CLAIM, "claim"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_SELL, "sell"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_CANCEL_SALE, "cancel-sale"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_BUY, "buy"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_OFFER_LEASE, "offer-lease"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_TAKE_LEASE, "take-lease"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_END_LEASE, "end-lease"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_OPEN_BUSINESS, "open-business"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_HIRE, "hire"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_FIRE, "fire"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_SET_BUSINESS, "set-business"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_CLOSE_BUSINESS, "close-business"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_OPEN_VENTURE, "open-venture"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_INVEST, "invest"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_PAY_DIVIDEND, "pay-dividend"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_CLOSE_VENTURE, "close-venture"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_PARK_WAGON, "park-wagon"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_WAGON_KEY, "wagon-key"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_OPEN_WAGON, "open-wagon"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_UNPARK_WAGON, "unpark-wagon"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_RETRIEVE_WAGON, "retrieve-wagon"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_LOAD_WAGON, "load-wagon"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_ACTION_TAKE_CARGO, "take-cargo"))

G_DEFINE_ENUM_TYPE(LfOnlineEstateStatus, lf_online_estate_status,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_STATUS_OK, "ok"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_STATUS_REFUSED, "refused"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_STATUS_INVALID, "invalid"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_STATUS_NO_FUNDS, "no-funds"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_STATUS_NOT_FOUND, "not-found"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_STATUS_CONFLICT, "conflict"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_STATUS_EXISTS, "exists"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_STATUS_UNAVAILABLE, "unavailable"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_ESTATE_STATUS_FAILED, "failed"))

/* request arguments: few, small and flat */
#define MAX_ARGS        (24)
#define MAX_ARG_STRING  (256)
#define MAX_KEY         (32)

/* answers kept for lf_online_estate_get_reply() */
#define REPLIES_KEPT    (64)

/* ------------------------------------------------------------------ */
/* Wire checks                                                        */

static gboolean
key_ok(const gchar *key)
{
	gsize i;
	gsize len;

	len = strlen(key);
	if (len == 0 || len > MAX_KEY)
		return FALSE;
	for (i = 0; i < len; i++) {
		if (!g_ascii_islower(key[i]) && !g_ascii_isdigit(key[i]) && key[i] != '-')
			return FALSE;
	}
	return TRUE;
}

gboolean
lf_online_estate_args_valid(
	GVariant *args,
	gboolean  from_client
){
	GVariantIter iter;
	const gchar *key;
	GVariant *value;
	gsize n;

	if (args == NULL || !g_variant_is_of_type(args, G_VARIANT_TYPE_VARDICT))
		return FALSE;
	n = g_variant_n_children(args);
	if (from_client && n > MAX_ARGS)
		return FALSE;

	g_variant_iter_init(&iter, args);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		gboolean ok;

		ok = key_ok(key);
		if (ok && from_client) {
			const GVariantType *type;

			/* requests carry flat values only, but for one item's state
			 * under "item" (load-wagon), checked like the market's */
			type = g_variant_get_type(value);
			if (strcmp(key, "item") == 0)
				ok = g_variant_type_equal(type, G_VARIANT_TYPE_VARDICT) &&
				     lf_server_item_rules_check_state(value, NULL);
			else if (g_variant_type_equal(type, G_VARIANT_TYPE_STRING))
				ok = strlen(g_variant_get_string(value, NULL)) <= MAX_ARG_STRING;
			else
				ok = g_variant_type_equal(type, G_VARIANT_TYPE_BOOLEAN) ||
				     g_variant_type_equal(type, G_VARIANT_TYPE_BYTE) ||
				     g_variant_type_equal(type, G_VARIANT_TYPE_INT32) ||
				     g_variant_type_equal(type, G_VARIANT_TYPE_UINT32) ||
				     g_variant_type_equal(type, G_VARIANT_TYPE_INT64) ||
				     g_variant_type_equal(type, G_VARIANT_TYPE_UINT64) ||
				     g_variant_type_equal(type, G_VARIANT_TYPE_DOUBLE);
		}
		g_variant_unref(value);
		if (!ok)
			return FALSE;
	}
	return TRUE;
}

gchar *
lf_online_estate_deed_id(
	gint map_x,
	gint map_y,
	gint building_key
){
	if (map_x < 0 || map_x >= 1000 || map_y < 0 || map_y >= 500 || building_key < 0)
		return NULL;
	return g_strdup_printf("b%d-%d-%d", map_x, map_y, building_key);
}

/* ------------------------------------------------------------------ */
/* The client's service                                               */

typedef struct {
	guint64               id;
	LfOnlineEstateAction  action;
	GVariant             *args;      /* with the intent */
	gboolean              answered;
	LfOnlineEstateStatus  status;
	GVariant             *result;
} Request;

struct _LfOnlineEstate {
	GObject         parent_instance;
	LfOnlineClient *client;
	gulong          handler;
	guint64         next_id;
	guint32         nonce;       /* this session's intent prefix */
	guint64         next_intent;
	GQueue         *requests;    /* Request*, newest last, at most REPLIES_KEPT */
	GVariant       *summary;
	gint64          purse;
};

G_DEFINE_FINAL_TYPE(LfOnlineEstate, lf_online_estate, G_TYPE_OBJECT)

enum {
	SIGNAL_REPLY,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
request_free(gpointer data)
{
	Request *request;

	request = (Request *)data;
	g_clear_pointer(&request->args, g_variant_unref);
	g_clear_pointer(&request->result, g_variant_unref);
	g_free(request);
}

static Request *
find_request(
	LfOnlineEstate *self,
	guint64         id
){
	GList *l;

	for (l = self->requests->head; l != NULL; l = l->next) {
		if (((Request *)l->data)->id == id)
			return (Request *)l->data;
	}
	return NULL;
}

/* the actions whose effects must happen at most once */
static gboolean
needs_intent(LfOnlineEstateAction action)
{
	switch (action) {
	case LF_ONLINE_ESTATE_ACTION_CLAIM:
	case LF_ONLINE_ESTATE_ACTION_BUY:
	case LF_ONLINE_ESTATE_ACTION_TAKE_LEASE:
	case LF_ONLINE_ESTATE_ACTION_INVEST:
	case LF_ONLINE_ESTATE_ACTION_PAY_DIVIDEND:
	case LF_ONLINE_ESTATE_ACTION_CLOSE_VENTURE:
	case LF_ONLINE_ESTATE_ACTION_RETRIEVE_WAGON:
	/* the M18 integration: goods into and out of a wagon, and back */
	case LF_ONLINE_ESTATE_ACTION_UNPARK_WAGON:
	case LF_ONLINE_ESTATE_ACTION_LOAD_WAGON:
	case LF_ONLINE_ESTATE_ACTION_TAKE_CARGO:
		return TRUE;
	case LF_ONLINE_ESTATE_ACTION_SUMMARY:
	case LF_ONLINE_ESTATE_ACTION_MARKET:
	case LF_ONLINE_ESTATE_ACTION_APPRAISE:
	case LF_ONLINE_ESTATE_ACTION_SELL:
	case LF_ONLINE_ESTATE_ACTION_CANCEL_SALE:
	case LF_ONLINE_ESTATE_ACTION_OFFER_LEASE:
	case LF_ONLINE_ESTATE_ACTION_END_LEASE:
	case LF_ONLINE_ESTATE_ACTION_OPEN_BUSINESS:
	case LF_ONLINE_ESTATE_ACTION_HIRE:
	case LF_ONLINE_ESTATE_ACTION_FIRE:
	case LF_ONLINE_ESTATE_ACTION_SET_BUSINESS:
	case LF_ONLINE_ESTATE_ACTION_CLOSE_BUSINESS:
	case LF_ONLINE_ESTATE_ACTION_OPEN_VENTURE:
	case LF_ONLINE_ESTATE_ACTION_PARK_WAGON:
	case LF_ONLINE_ESTATE_ACTION_WAGON_KEY:
	case LF_ONLINE_ESTATE_ACTION_OPEN_WAGON:
	default:
		return FALSE;
	}
}

static gboolean
send_request(
	LfOnlineEstate *self,
	Request        *request
){
	if (self->client == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	return lf_online_client_send(self->client, LF_ONLINE_OPCODE_ESTATE,
	                             g_variant_new("(tu@a{sv})", request->id, (guint32)request->action,
	                                           request->args));
}

static void
keep_request(
	LfOnlineEstate *self,
	Request        *request
){
	g_queue_push_tail(self->requests, request);
	while (g_queue_get_length(self->requests) > REPLIES_KEPT)
		request_free(g_queue_pop_head(self->requests));
}

guint64
lf_online_estate_request(
	LfOnlineEstate       *self,
	LfOnlineEstateAction  action,
	GVariant             *args
){
	g_autoptr(GVariant) owned = NULL;
	GVariantDict dict;
	Request *request;

	g_return_val_if_fail(LF_IS_ONLINE_ESTATE(self), 0);

	owned = args != NULL ? g_variant_ref_sink(args) : NULL;
	if ((guint)action > LF_ONLINE_ESTATE_ACTION_LAST ||
	    (owned != NULL && !g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)))
		return 0;
	g_variant_dict_init(&dict, owned);
	if (needs_intent(action) && !g_variant_dict_contains(&dict, "intent")) {
		g_autofree gchar *intent = NULL;

		intent = g_strdup_printf("%08x-%" G_GUINT64_FORMAT, self->nonce, ++self->next_intent);
		g_variant_dict_insert(&dict, "intent", "s", intent);
	}

	request = g_new0(Request, 1);
	request->id = ++self->next_id;
	request->action = action;
	request->args = g_variant_ref_sink(g_variant_dict_end(&dict));
	if (!lf_online_estate_args_valid(request->args, TRUE) || !send_request(self, request)) {
		request_free(request);
		return 0;
	}
	keep_request(self, request);
	return request->id;
}

guint64
lf_online_estate_retry(
	LfOnlineEstate *self,
	guint64         id
){
	Request *old;
	Request *request;

	g_return_val_if_fail(LF_IS_ONLINE_ESTATE(self), 0);

	old = find_request(self, id);
	if (old == NULL)
		return 0;
	request = g_new0(Request, 1);
	request->id = ++self->next_id;
	request->action = old->action;
	request->args = g_variant_ref(old->args);
	if (!send_request(self, request)) {
		request_free(request);
		return 0;
	}
	keep_request(self, request);
	return request->id;
}

gboolean
lf_online_estate_get_reply(
	LfOnlineEstate        *self,
	guint64                id,
	LfOnlineEstateStatus  *status,
	GVariant             **result
){
	Request *request;

	g_return_val_if_fail(LF_IS_ONLINE_ESTATE(self), FALSE);

	request = find_request(self, id);
	if (request == NULL || !request->answered)
		return FALSE;
	if (status != NULL)
		*status = request->status;
	if (result != NULL)
		*result = g_variant_ref(request->result);
	return TRUE;
}

GVariant *
lf_online_estate_get_summary(LfOnlineEstate *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_ESTATE(self), NULL);
	return self->summary != NULL ? g_variant_ref(self->summary) : NULL;
}

gint64
lf_online_estate_get_purse(LfOnlineEstate *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_ESTATE(self), -1);
	return self->purse;
}

LfOnlineClient *
lf_online_estate_get_client(LfOnlineEstate *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_ESTATE(self), NULL);
	return self->client;
}

/* LfOnlineClient::message: the estate's replies */
static void
on_message(
	LfOnlineClient *client,
	guint           opcode,
	GVariant       *payload,
	gpointer        user_data
){
	LfOnlineEstate *self;
	g_autoptr(GVariant) result = NULL;
	Request *request;
	guint64 id;
	guint32 action;
	guint32 status;
	gint64 purse;

	(void)client;
	self = LF_ONLINE_ESTATE(user_data);
	if (opcode != LF_ONLINE_OPCODE_ESTATE_REPLY)
		return;
	/* validated on decode: types, ranges and keys */
	g_variant_get(payload, "(tuu@a{sv})", &id, &action, &status, &result);
	request = find_request(self, id);
	if (request != NULL) {
		request->answered = TRUE;
		request->status = (LfOnlineEstateStatus)status;
		g_clear_pointer(&request->result, g_variant_unref);
		request->result = g_variant_ref(result);
	}
	if (g_variant_lookup(result, "purse", "x", &purse) && purse >= 0)
		self->purse = purse;
	if (action == LF_ONLINE_ESTATE_ACTION_SUMMARY && status == LF_ONLINE_ESTATE_STATUS_OK) {
		g_clear_pointer(&self->summary, g_variant_unref);
		self->summary = g_variant_ref(result);
	}
	g_signal_emit(self, signals[SIGNAL_REPLY], 0, id, (gint)action, (gint)status, result);
}

static void
lf_online_estate_dispose(GObject *object)
{
	LfOnlineEstate *self;

	self = LF_ONLINE_ESTATE(object);
	if (self->client != NULL && self->handler != 0)
		g_signal_handler_disconnect(self->client, self->handler);
	self->handler = 0;
	g_clear_object(&self->client);
	G_OBJECT_CLASS(lf_online_estate_parent_class)->dispose(object);
}

static void
lf_online_estate_finalize(GObject *object)
{
	LfOnlineEstate *self;

	self = LF_ONLINE_ESTATE(object);
	g_queue_free_full(self->requests, request_free);
	g_clear_pointer(&self->summary, g_variant_unref);
	G_OBJECT_CLASS(lf_online_estate_parent_class)->finalize(object);
}

static void
lf_online_estate_class_init(LfOnlineEstateClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_online_estate_dispose;
	object_class->finalize = lf_online_estate_finalize;

	/* LfOnlineEstate::reply (guint64 id, gint action, gint status, GVariant result) */
	signals[SIGNAL_REPLY] = g_signal_new("reply", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 4,
		G_TYPE_UINT64, G_TYPE_INT, G_TYPE_INT, G_TYPE_VARIANT);
}

static void
lf_online_estate_init(LfOnlineEstate *self)
{
	self->requests = g_queue_new();
	self->nonce = g_random_int();
	self->purse = -1;
}

LfOnlineEstate *
lf_online_estate_new(LfOnlineClient *client)
{
	LfOnlineEstate *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = (LfOnlineEstate *)g_object_new(LF_TYPE_ONLINE_ESTATE, NULL);
	self->client = (LfOnlineClient *)g_object_ref(client);
	self->handler = g_signal_connect(client, "message", G_CALLBACK(on_message), self);
	return self;
}

/* ------------------------------------------------------------------ */
/* The game's side                                                    */

GPtrArray *
lf_online_estate_town_buildings(LfSession *session)
{
	g_autoptr(GHashTable) seen = NULL;
	LfBuildingDirectory *directory;
	LfEconomy *economy;
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	out = g_ptr_array_new();
	seen = g_hash_table_new(g_direct_hash, g_direct_equal);
	directory = lf_session_get_buildings(session);
	for (i = 0; directory != NULL && i < lf_building_directory_get_count(directory); i++) {
		const LfBuildingInfo *info;

		info = lf_building_directory_get_building(directory, i);
		if (info != NULL && !g_hash_table_contains(seen, GINT_TO_POINTER(info->key))) {
			g_hash_table_add(seen, GINT_TO_POINTER(info->key));
			g_ptr_array_add(out, (gpointer)info);
		}
	}
	economy = lf_session_get_economy(session);
	if (economy != NULL) {
		g_autoptr(GPtrArray) added = lf_economy_get_buildings(economy);

		for (i = 0; added != NULL && i < added->len; i++) {
			const LfBuildingInfo *info;

			info = (const LfBuildingInfo *)g_ptr_array_index(added, i);
			if (!g_hash_table_contains(seen, GINT_TO_POINTER(info->key))) {
				g_hash_table_add(seen, GINT_TO_POINTER(info->key));
				g_ptr_array_add(out, (gpointer)info);
			}
		}
	}
	return out;
}

GVariant *
lf_online_estate_building_here(
	LfSession *session,
	gint       key
){
	g_autoptr(GPtrArray) buildings = NULL;
	LfLocation *location;
	LfWorld *world;
	GVariantDict dict;
	gint x;
	gint y;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	world = lf_session_get_world(session);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	if (location == NULL)
		return NULL;
	x = -1;
	y = -1;
	lf_world_get_map_pixel(world, &x, &y);
	buildings = lf_online_estate_town_buildings(session);
	for (i = 0; i < buildings->len; i++) {
		const LfBuildingInfo *info;

		info = (const LfBuildingInfo *)g_ptr_array_index(buildings, i);
		if (info == NULL || info->key != key)
			continue;
		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert(&dict, "map-x", "i", x);
		g_variant_dict_insert(&dict, "map-y", "i", y);
		g_variant_dict_insert(&dict, "building-key", "i", key);
		g_variant_dict_insert(&dict, "building-type", "i", (gint)info->building_type);
		g_variant_dict_insert(&dict, "quality", "i", info->quality);
		g_variant_dict_insert(&dict, "region", "i", (gint)lf_location_get_region_index(location));
		g_variant_dict_insert(&dict, "town-type", "i", (gint)lf_location_get_summary(location)->location_type);
		if (info->name != NULL && g_utf8_validate(info->name, -1, NULL) && strlen(info->name) <= 64)
			g_variant_dict_insert(&dict, "name", "s", info->name);
		return g_variant_dict_end(&dict);
	}
	return NULL;
}

LfOnlineEstate *
lf_online_estate_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfOnlineEstate *)g_object_get_data(G_OBJECT(session), LF_FEATURE_ONLINE_ESTATE_KEY);
}

gboolean
lf_online_estate_receive_item(
	LfSession        *session,
	GVariant         *record,
	LfItemCollection *into
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autoptr(GError) error = NULL;
	LfItemTemplateTable *templates;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(record != NULL && into != NULL, FALSE);

	templates = lf_session_get_item_templates(session);
	state = g_variant_is_of_type(record, G_VARIANT_TYPE_VARDICT)
	        ? g_variant_lookup_value(record, "state", G_VARIANT_TYPE_VARDICT) : NULL;
	if (templates == NULL || state == NULL)
		return FALSE;
	item = lf_item_new_from_state(templates, state, &error);
	if (item == NULL) {
		/* the realm keeps no copy once handed over: say it loudly */
		g_warning("online estate: an item from the warden does not fit this game: %s", error->message);
		return FALSE;
	}
	lf_item_renew_uid(item);
	lf_item_collection_add(into, item);
	return TRUE;
}

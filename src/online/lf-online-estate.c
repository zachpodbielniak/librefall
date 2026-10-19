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

#include <errno.h>
#include <string.h>
#include <glib/gstdio.h>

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
	/* the gaps unit: journaled wagon loads and takes */
	GPtrArray      *carries;     /* Carry* */
	gchar          *journal_dir;
	gchar          *journal;
	gboolean        journal_held;
	LfSession      *session;     /* weak: the game the carries apply to */
	gulong          state_handler;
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


/* ------------------------------------------------------------------ */
/* The gaps unit: wagon loads and takes, journaled                    */

/*
 * A load of one item (or of coins) into a parked wagon, or a take out of
 * one, is journaled before it is sent: the account's journal file holds
 * the request (its arguments with the intent) and, for a load, the M10
 * wagon and the item's uid it came from.  Its answer applies it to the
 * game once (a loaded item leaves the wagon's cargo, a taken item or the
 * coins join the player) and only then is the entry dropped; a game that
 * stops before the answer finds the entry at the next log-in and sends
 * it again with the same intent, which the warden answers with what it
 * did the first time.  A failed or unavailable answer keeps the entry for
 * the next try; any other refusal drops it (nothing happened).
 */
typedef struct {
	LfOnlineEstateAction  action;
	GVariant             *args;     /* with the intent */
	guint                 steed;    /* a load's M10 wagon */
	guint64               uid;      /* a load's item in it */
	guint64               request;  /* in flight, 0 none */
} Carry;

static void
carry_free(gpointer data)
{
	Carry *carry;

	carry = (Carry *)data;
	g_clear_pointer(&carry->args, g_variant_unref);
	g_free(carry);
}

static const gchar *
carry_intent(Carry *carry)
{
	const gchar *intent;

	return g_variant_lookup(carry->args, "intent", "&s", &intent) ? intent : "";
}

/* a file name part: letters, digits, '-' and '_' */
static gchar *
journal_part(const gchar *text)
{
	gchar *part;
	gchar *p;

	part = g_strdup(text != NULL && text[0] != '\0' ? text : "_");
	for (p = part; *p != '\0'; p++) {
		if (!g_ascii_isalnum(*p) && *p != '-' && *p != '_')
			*p = '_';
	}
	return part;
}

/* rewrites the account's journal, atomically and durably; empty removes it */
static void
journal_write(LfOnlineEstate *self)
{
	g_autoptr(GVariant) root_value = NULL;
	g_autoptr(GVariant) document = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder entries;
	GVariantDict root;
	guint i;

	if (self->journal == NULL || self->journal_held)
		return;
	if (self->carries->len == 0) {
		if (g_unlink(self->journal) != 0 && errno != ENOENT)
			g_warning("online estate: cannot remove %s: %s", self->journal, g_strerror(errno));
		return;
	}
	g_variant_builder_init(&entries, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->carries->len; i++) {
		Carry *carry;
		GVariantDict dict;

		carry = (Carry *)g_ptr_array_index(self->carries, i);
		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert(&dict, "action", "u", (guint32)carry->action);
		g_variant_dict_insert_value(&dict, "args", carry->args);
		g_variant_dict_insert(&dict, "steed", "u", (guint32)carry->steed);
		g_variant_dict_insert(&dict, "uid", "t", carry->uid);
		g_variant_builder_add_value(&entries, g_variant_dict_end(&dict));
	}
	g_variant_dict_init(&root, NULL);
	g_variant_dict_insert(&root, "version", "u", (guint32)LF_ONLINE_ESTATE_JOURNAL_VERSION);
	g_variant_dict_insert_value(&root, "carries", g_variant_builder_end(&entries));
	root_value = g_variant_ref_sink(g_variant_dict_end(&root));
	document = g_variant_get_normal_form(root_value);
	if (!g_file_set_contents_full(self->journal, (const gchar *)g_variant_get_data(document),
	                              (gssize)g_variant_get_size(document),
	                              (GFileSetContentsFlags)(G_FILE_SET_CONTENTS_CONSISTENT |
	                                                      G_FILE_SET_CONTENTS_DURABLE),
	                              0600, &error))
		g_warning("online estate: cannot write the journal %s: %s", self->journal, error->message);
}

static Carry *
find_carry_intent(
	LfOnlineEstate *self,
	const gchar    *intent
){
	guint i;

	for (i = 0; i < self->carries->len; i++) {
		Carry *carry;

		carry = (Carry *)g_ptr_array_index(self->carries, i);
		if (g_strcmp0(carry_intent(carry), intent) == 0)
			return carry;
	}
	return NULL;
}

/* the account logged in: its journal and what a stopped run left in it */
static void
journal_open(LfOnlineEstate *self)
{
	g_autofree gchar *realm = NULL;
	g_autofree gchar *account = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *contents = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GVariant) document = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autoptr(GError) error = NULL;
	GVariantIter iter;
	GVariant *entry;
	guint32 version;
	gsize length;

	g_clear_pointer(&self->journal, g_free);
	self->journal_held = FALSE;
	if (self->journal_dir == NULL || self->client == NULL ||
	    lf_online_client_get_account(self->client) == NULL || lf_online_client_is_guest(self->client))
		return;
	if (g_mkdir_with_parents(self->journal_dir, 0700) != 0) {
		g_warning("online estate: cannot create %s: %s", self->journal_dir, g_strerror(errno));
		return;
	}
	realm = journal_part(lf_online_client_get_realm_name(self->client));
	account = journal_part(lf_online_client_get_account(self->client));
	name = g_strdup_printf("estate-%s-%s.journal", realm, account);
	self->journal = g_build_filename(self->journal_dir, name, NULL);
	if (!g_file_get_contents(self->journal, &contents, &length, &error)) {
		if (!g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
			g_warning("online estate: cannot read %s: %s", self->journal, error->message);
			self->journal_held = TRUE;
		}
		return;
	}
	bytes = g_bytes_new_take(g_steal_pointer(&contents), length);
	document = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, bytes, FALSE));
	entries = g_variant_is_normal_form(document)
	          ? g_variant_lookup_value(document, "carries", G_VARIANT_TYPE("aa{sv}")) : NULL;
	if (entries == NULL || !g_variant_lookup(document, "version", "u", &version) ||
	    version != LF_ONLINE_ESTATE_JOURNAL_VERSION) {
		/* never lose what it may hold */
		g_warning("online estate: %s does not read as a version %u journal; it is left alone",
		          self->journal, (guint)LF_ONLINE_ESTATE_JOURNAL_VERSION);
		self->journal_held = TRUE;
		return;
	}
	g_variant_iter_init(&iter, entries);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned = entry;
		g_autoptr(GVariant) args = NULL;
		const gchar *intent;
		guint32 action;
		guint32 steed;
		guint64 uid;
		Carry *carry;

		args = g_variant_lookup_value(owned, "args", G_VARIANT_TYPE_VARDICT);
		if (args == NULL || !g_variant_lookup(owned, "action", "u", &action) ||
		    (action != LF_ONLINE_ESTATE_ACTION_LOAD_WAGON && action != LF_ONLINE_ESTATE_ACTION_TAKE_CARGO) ||
		    !g_variant_lookup(args, "intent", "&s", &intent) || intent[0] == '\0' ||
		    !lf_online_estate_args_valid(args, TRUE) || find_carry_intent(self, intent) != NULL)
			continue;
		if (!g_variant_lookup(owned, "steed", "u", &steed))
			steed = 0;
		if (!g_variant_lookup(owned, "uid", "t", &uid))
			uid = 0;
		carry = g_new0(Carry, 1);
		carry->action = (LfOnlineEstateAction)action;
		carry->args = g_variant_ref(args);
		carry->steed = steed;
		carry->uid = uid;
		g_ptr_array_add(self->carries, carry);
	}
}

/* sends every journaled carry that has no request in flight, once the
 * player stands in a room (the warden checks the reach) */
static void
carries_send(LfOnlineEstate *self)
{
	guint i;

	if (self->client == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE ||
	    lf_online_client_get_room(self->client) == NULL)
		return;
	for (i = 0; i < self->carries->len; i++) {
		Carry *carry;

		carry = (Carry *)g_ptr_array_index(self->carries, i);
		if (carry->request == 0)
			carry->request = lf_online_estate_request(self, carry->action, g_variant_ref(carry->args));
	}
}

/* a new carry: journaled, then sent; returns the request id (0: kept for
 * the next log-in, or refused as malformed) */
static guint64
carry_start(
	LfOnlineEstate       *self,
	LfOnlineEstateAction  action,
	GVariant             *args,
	guint                 steed,
	guint64               uid
){
	g_autofree gchar *intent = NULL;
	g_autoptr(GVariant) owned = NULL;
	GVariantDict dict;
	Carry *carry;

	owned = g_variant_ref_sink(args);
	intent = g_strdup_printf("%08x-%" G_GUINT64_FORMAT, self->nonce, ++self->next_intent);
	g_variant_dict_init(&dict, owned);
	g_variant_dict_insert(&dict, "intent", "s", intent);
	carry = g_new0(Carry, 1);
	carry->action = action;
	carry->args = g_variant_ref_sink(g_variant_dict_end(&dict));
	carry->steed = steed;
	carry->uid = uid;
	if (!lf_online_estate_args_valid(carry->args, TRUE)) {
		carry_free(carry);
		return 0;
	}
	g_ptr_array_add(self->carries, carry);
	/* written before it goes: a stop after sending finds it */
	journal_write(self);
	if (self->client != NULL && lf_online_client_get_room(self->client) != NULL)
		carry->request = lf_online_estate_request(self, action, g_variant_ref(carry->args));
	return carry->request;
}

/* the gold pieces of @item, 0 for anything else */
static gint64
gold_of(LfItem *item)
{
	return lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY ? (gint64)MAX(lf_item_get_stack_count(item), 0) : 0;
}

/* the answer to a carry: applied to the game once, then dropped */
static void
carry_answered(
	LfOnlineEstate       *self,
	Carry                *carry,
	LfOnlineEstateStatus  status,
	GVariant             *result
){
	LfSession *session;
	LfEntity *player;
	gint64 gold;

	carry->request = 0;
	if (status == LF_ONLINE_ESTATE_STATUS_FAILED || status == LF_ONLINE_ESTATE_STATUS_UNAVAILABLE)
		return;   /* kept: the next log-in tries again */
	session = self->session;
	player = session != NULL ? LF_ENTITY(lf_session_get_player(session)) : NULL;
	if (status == LF_ONLINE_ESTATE_STATUS_OK && session != NULL) {
		if (carry->action == LF_ONLINE_ESTATE_ACTION_LOAD_WAGON) {
			LfSteeds *steeds;
			LfItemCollection *held;
			LfItem *item;

			/* the realm holds it now: out of the M10 wagon's cargo */
			steeds = lf_steeds_get_for_session(session);
			held = steeds != NULL ? lf_steeds_get_cargo(steeds, carry->steed) : NULL;
			item = held != NULL && carry->uid != 0 ? lf_item_collection_find(held, carry->uid) : NULL;
			if (item != NULL)
				lf_item_collection_remove(held, item);
		} else if (player != NULL) {
			g_autoptr(GVariant) record = NULL;

			/* the taker's: the item into the pack, or the coins */
			record = g_variant_lookup_value(result, "item", G_VARIANT_TYPE_VARDICT);
			if (record != NULL)
				(void)lf_online_estate_receive_item(session, record, lf_entity_get_items(player));
			else if (g_variant_lookup(result, "gold", "x", &gold) && gold > 0)
				lf_entity_set_gold(player, (gint)MIN((gint64)lf_entity_get_gold(player) + gold,
				                                     (gint64)G_MAXINT));
		}
	}
	g_ptr_array_remove(self->carries, carry);
	journal_write(self);
}

static void
on_client_state(
	LfOnlineClient *client,
	gint            state,
	gpointer        user_data
){
	LfOnlineEstate *self;
	guint i;

	(void)client;
	self = LF_ONLINE_ESTATE(user_data);
	if (state == LF_ONLINE_STATE_ONLINE) {
		journal_open(self);
		carries_send(self);
		return;
	}
	for (i = 0; i < self->carries->len; i++)
		((Carry *)g_ptr_array_index(self->carries, i))->request = 0;
}

void
lf_online_estate_set_journal_dir(
	LfOnlineEstate *self,
	const gchar    *dir
){
	g_return_if_fail(LF_IS_ONLINE_ESTATE(self));

	g_free(self->journal_dir);
	self->journal_dir = g_strdup(dir);
	if (self->client != NULL && lf_online_client_get_state(self->client) == LF_ONLINE_STATE_ONLINE) {
		journal_open(self);
		carries_send(self);
	}
}

const gchar *
lf_online_estate_get_journal_path(LfOnlineEstate *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_ESTATE(self), NULL);
	return self->journal;
}

void
lf_online_estate_set_session(
	LfOnlineEstate *self,
	LfSession      *session
){
	g_return_if_fail(LF_IS_ONLINE_ESTATE(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	g_set_weak_pointer(&self->session, session);
}

guint
lf_online_estate_load_wagon(
	LfOnlineEstate *self,
	guint           steed
){
	LfItemCollection *cargo;
	LfSteeds *steeds;
	guint sent;
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_ESTATE(self), 0);

	steeds = self->session != NULL ? lf_steeds_get_for_session(self->session) : NULL;
	cargo = steeds != NULL ? lf_steeds_get_cargo(steeds, steed) : NULL;
	sent = 0;
	for (i = 0; cargo != NULL && i < lf_item_collection_get_count(cargo) && sent < 64; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *slot = NULL;
		GVariantDict dict;
		LfItem *item;
		gint64 gold;
		guint before;

		item = lf_item_collection_get_item(cargo, i);
		/* one load per item (and per intent), never twice in flight */
		if (lf_online_estate_is_loading(self, steed, lf_item_get_uid(item)))
			continue;
		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert(&dict, "wagon", "u", (guint32)steed);
		gold = gold_of(item);
		if (gold > 0) {
			/* the gaps unit: the coins go into the warden's keeping too */
			g_variant_dict_insert(&dict, "gold", "x", gold);
		} else {
			g_autoptr(GVariant) state = lf_item_save_state(item);

			name = lf_item_get_name(item);
			slot = lf_market_slot_class(lf_enum_to_nick(LF_TYPE_EQUIP_SLOT,
			                                            (gint)lf_item_get_equip_slot(item)));
			g_variant_dict_insert_value(&dict, "item", state);
			if (name != NULL && strlen(name) <= 64 && g_utf8_validate(name, -1, NULL))
				g_variant_dict_insert(&dict, "name", "s", name);
			g_variant_dict_insert(&dict, "slot", "s", slot);
		}
		before = self->carries->len;
		(void)carry_start(self, LF_ONLINE_ESTATE_ACTION_LOAD_WAGON, g_variant_dict_end(&dict), steed,
		                  lf_item_get_uid(item));
		/* sent, or kept for the next log-in */
		if (self->carries->len > before)
			sent++;
	}
	return sent;
}

gboolean
lf_online_estate_is_loading(
	LfOnlineEstate *self,
	guint           steed,
	guint64         uid
){
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_ESTATE(self), FALSE);

	for (i = 0; i < self->carries->len; i++) {
		Carry *carry;

		carry = (Carry *)g_ptr_array_index(self->carries, i);
		if (carry->action == LF_ONLINE_ESTATE_ACTION_LOAD_WAGON && carry->steed == steed && carry->uid == uid)
			return TRUE;
	}
	return FALSE;
}

guint64
lf_online_estate_take_cargo(
	LfOnlineEstate *self,
	const gchar    *owner,
	guint           wagon,
	guint64         cargo
){
	GVariantDict dict;

	g_return_val_if_fail(LF_IS_ONLINE_ESTATE(self), 0);
	g_return_val_if_fail(owner != NULL, 0);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "owner", "s", owner);
	g_variant_dict_insert(&dict, "wagon", "u", (guint32)wagon);
	g_variant_dict_insert(&dict, "cargo", "t", cargo);
	return carry_start(self, LF_ONLINE_ESTATE_ACTION_TAKE_CARGO, g_variant_dict_end(&dict), 0, 0);
}

void
lf_online_estate_poll(LfOnlineEstate *self)
{
	g_return_if_fail(LF_IS_ONLINE_ESTATE(self));
	if (self->carries->len > 0)
		carries_send(self);
}

guint
lf_online_estate_get_pending_carries(LfOnlineEstate *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_ESTATE(self), 0);
	return self->carries->len;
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
	/* the gaps unit: journaled carries go once the player is somewhere */
	if (self->carries->len > 0)
		carries_send(self);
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
	/* the gaps unit: a journaled load or take is applied once */
	{
		guint i;

		for (i = 0; i < self->carries->len; i++) {
			Carry *carry;

			carry = (Carry *)g_ptr_array_index(self->carries, i);
			if (carry->request == id) {
				carry_answered(self, carry, (LfOnlineEstateStatus)status, result);
				break;
			}
		}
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
	if (self->client != NULL && self->state_handler != 0)
		g_signal_handler_disconnect(self->client, self->state_handler);
	self->state_handler = 0;
	g_clear_weak_pointer(&self->session);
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
	g_clear_pointer(&self->carries, g_ptr_array_unref);
	g_free(self->journal_dir);
	g_free(self->journal);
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
	self->carries = g_ptr_array_new_with_free_func(carry_free);
}

LfOnlineEstate *
lf_online_estate_new(LfOnlineClient *client)
{
	LfOnlineEstate *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = (LfOnlineEstate *)g_object_new(LF_TYPE_ONLINE_ESTATE, NULL);
	self->client = (LfOnlineClient *)g_object_ref(client);
	self->handler = g_signal_connect(client, "message", G_CALLBACK(on_message), self);
	self->state_handler = g_signal_connect(client, "state-changed", G_CALLBACK(on_client_state), self);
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

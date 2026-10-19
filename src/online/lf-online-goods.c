/*
 * lf-online-goods.c - the player's goods between the game and the realm
 * market
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.1.  Every request that moves goods between the pack and
 * the market (a listing, a trade offer, a deposit, a withdrawal, a
 * collected delivery) is a Pending record with its own intent id until
 * the server answers it:
 *   - an answer settles it: a refusal puts listed or offered items and
 *     deposited gold back into the pack, a withdrawal or a collect adds
 *     what the server handed over;
 *   - a lost connection leaves it unresolved: nothing is put back (the
 *     server may have carried the request out) until the client is
 *     online again and RESOLVE says, per intent, whether it was; what
 *     was not is put back, what was is handed over.
 * So a request is applied to the pack exactly once whether or not its
 * answer arrived.  Items received from another player get a fresh uid.
 *
 * The pending requests are also journalled, per realm and account, in a
 * file under the saves directory (written atomically and durably before
 * a request is sent and after every answer): when the game stops with
 * requests unanswered, the next run that logs in to that account loads
 * them as unresolved and resolves them like a lost connection.  The
 * journal's layout is versioned (LF_ONLINE_GOODS_JOURNAL_VERSION); a
 * journal of an unknown version or that does not read is never
 * overwritten or deleted.
 */

#include "librefall.h"

#include <errno.h>
#include <string.h>
#include <glib/gstdio.h>

typedef struct {
	LfMarketAction  action;      /* SELL (a listing or a trade offer), DEPOSIT, WITHDRAW, COLLECT */
	gboolean        offer;       /* a trade offer: matched by the item's uid */
	gchar          *intent;
	guint64         request;     /* the market request, 0 for an offer */
	LfItem         *item;        /* a listing's or an offer's item, out of the pack */
	gint64          coins;       /* a deposit's or a withdrawal's gold */
	gchar          *item_id;     /* a collect's market item id ("" for a notice) */
	guint64         entry;       /* a collect's mailbox entry */
	gboolean        unresolved;  /* the connection dropped before the answer */
} Pending;

struct _LfOnlineGoods {
	GObject         parent_instance;
	LfOnlineMarket *market;
	LfSession      *session;
	gulong          reply_id;
	gulong          trade_id;
	gulong          state_id;
	gboolean        auto_collect;
	GPtrArray      *pending;     /* Pending* */
	GHashTable     *mailboxes;   /* request -> GINT_TO_POINTER(1: traded and returned, 2: all) */
	guint64         resolving;   /* the RESOLVE request in flight, 0 for none */
	gchar          *journal_dir; /* NULL: no journal */
	gchar          *journal;     /* the file of the account logged in last */
	gboolean        journal_held;/* a journal that could not be read: left alone */
};

G_DEFINE_FINAL_TYPE(LfOnlineGoods, lf_online_goods, G_TYPE_OBJECT)

enum {
	SIGNAL_ITEM_RECEIVED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
pending_free(gpointer data)
{
	Pending *pending;

	pending = (Pending *)data;
	g_free(pending->intent);
	g_clear_object(&pending->item);
	g_free(pending->item_id);
	g_free(pending);
}

static Pending *
pending_add(
	LfOnlineGoods  *self,
	LfMarketAction  action,
	gchar          *intent
){
	Pending *pending;

	pending = g_new0(Pending, 1);
	pending->action = action;
	pending->intent = intent;
	g_ptr_array_add(self->pending, pending);
	return pending;
}

static Pending *
find_request(
	LfOnlineGoods *self,
	guint64        request
){
	guint i;

	if (request == 0)
		return NULL;
	for (i = 0; i < self->pending->len; i++) {
		Pending *pending;

		pending = (Pending *)g_ptr_array_index(self->pending, i);
		if (pending->request == request && !pending->unresolved)
			return pending;
	}
	return NULL;
}

static Pending *
find_intent(
	LfOnlineGoods *self,
	const gchar   *intent
){
	guint i;

	for (i = 0; i < self->pending->len; i++) {
		Pending *pending;

		pending = (Pending *)g_ptr_array_index(self->pending, i);
		if (g_strcmp0(pending->intent, intent) == 0)
			return pending;
	}
	return NULL;
}

static void journal_write(LfOnlineGoods *self);

/* an answered (or never sent) request leaves the list and the journal */
static void
pending_remove(
	LfOnlineGoods *self,
	Pending       *pending
){
	g_ptr_array_remove(self->pending, pending);
	journal_write(self);
}

static LfEntity *
player(LfOnlineGoods *self)
{
	LfPlayer *found;

	found = lf_session_get_player(self->session);
	return found != NULL ? LF_ENTITY(found) : NULL;
}

static void
say(
	LfOnlineGoods *self,
	const gchar   *text
){
	if (text != NULL && text[0] != '\0')
		lf_session_post_message(self->session, text);
}

static void
add_gold(
	LfOnlineGoods *self,
	gint64         coins
){
	LfEntity *entity;
	gint64 total;

	entity = player(self);
	if (entity == NULL || coins <= 0)
		return;
	total = (gint64)lf_entity_get_gold(entity) + coins;
	lf_entity_set_gold(entity, (gint)MIN(total, (gint64)G_MAXINT));
}

/* back into the pack */
static void
restore(
	LfOnlineGoods *self,
	LfItem        *item
){
	LfEntity *entity;

	entity = player(self);
	if (entity == NULL || item == NULL)
		return;
	lf_item_collection_add(lf_entity_get_items(entity), item);
	g_signal_emit(self, signals[SIGNAL_ITEM_RECEIVED], 0, item);
}

/* a product ticket made into its item, into the pack */
static void
receive_ticket(
	LfOnlineGoods *self,
	GVariant      *state
){
	g_autoptr(LfProfessions) own = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autoptr(GError) error = NULL;
	LfProfessions *professions;
	const gchar *recipe;
	LfItemTier tier;
	guint64 seed;
	gint count;

	if (!lf_craft_ticket_parse(state, &recipe, &tier, &count, &seed))
		return;
	professions = lf_professions_get_for_session(self->session);
	if (professions == NULL) {
		own = lf_professions_new(NULL);
		if (own != NULL)
			lf_professions_set_item_templates(own, lf_session_get_item_templates(self->session));
		professions = own;
	}
	item = professions != NULL ? lf_professions_make_product(professions, recipe, tier, count, seed, &error)
	                           : NULL;
	if (item == NULL) {
		/* collected: the server keeps no copy, so say it loudly */
		g_warning("online goods: a crafted %s cannot be made in this game: %s", recipe,
		          error != NULL ? error->message : "no professions");
		return;
	}
	restore(self, item);
}

/* an item state from the market into the pack, with a fresh uid */
static void
receive_state(
	LfOnlineGoods *self,
	GVariant      *state
){
	g_autoptr(LfItem) item = NULL;
	g_autoptr(GError) error = NULL;
	LfItemTemplateTable *templates;

	templates = lf_session_get_item_templates(self->session);
	if (templates == NULL) {
		g_warning("online goods: no item templates to restore a delivery");
		return;
	}
	/* M18 (U18.2): a product ticket: the realm decided the craft, the
	 * game makes the item from its recipe, tier, count and seed */
	if (lf_craft_ticket_parse(state, NULL, NULL, NULL, NULL)) {
		receive_ticket(self, state);
		return;
	}
	item = lf_item_new_from_state(templates, state, &error);
	if (item == NULL) {
		/* the server keeps no copy once collected: say it loudly */
		g_warning("online goods: a delivered item does not fit this game: %s", error->message);
		return;
	}
	lf_item_renew_uid(item);
	restore(self, item);
}

/* a collected entry ("item" a{sv} with its "state"): into the pack */
static void
receive_entry(
	LfOnlineGoods *self,
	GVariant      *entry
){
	g_autoptr(GVariant) item = NULL;
	g_autoptr(GVariant) state = NULL;
	const gchar *note;

	item = g_variant_lookup_value(entry, "item", G_VARIANT_TYPE_VARDICT);
	if (item != NULL)
		state = g_variant_lookup_value(item, "state", G_VARIANT_TYPE_VARDICT);
	if (state != NULL)
		receive_state(self, state);
	if (g_variant_lookup(entry, "note", "&s", &note))
		say(self, note);
}

static guint64
mailbox_request(
	LfOnlineGoods *self,
	gboolean       everything
){
	guint64 request;

	request = lf_online_market_request(self->market, LF_MARKET_ACTION_MAILBOX, NULL);
	if (request != 0)
		g_hash_table_replace(self->mailboxes, g_memdup2(&request, sizeof(request)),
		                     GINT_TO_POINTER(everything ? 2 : 1));
	return request;
}

/* a collect of one mailbox entry, pending until answered */
static guint64
collect_entry(
	LfOnlineGoods *self,
	guint64        entry,
	const gchar   *item_id
){
	Pending *pending;
	gchar *intent;
	guint64 request;
	guint i;

	/* one collect per entry at a time */
	for (i = 0; i < self->pending->len; i++) {
		Pending *other;

		other = (Pending *)g_ptr_array_index(self->pending, i);
		if (other->action == LF_MARKET_ACTION_COLLECT && other->entry == entry)
			return other->request;
	}
	/* journalled before it is sent */
	intent = lf_online_market_new_intent();
	pending = pending_add(self, LF_MARKET_ACTION_COLLECT, intent);
	pending->item_id = g_strdup(item_id != NULL ? item_id : "");
	pending->entry = entry;
	journal_write(self);
	request = lf_online_market_collect(self->market, entry, intent);
	if (request == 0) {
		pending_remove(self, pending);
		return 0;
	}
	pending->request = request;
	return request;
}

/* collects the mailbox's entries: traded and returned ones, or all */
static void
collect_entries(
	LfOnlineGoods *self,
	GVariant      *entries,
	gboolean       everything
){
	GVariantIter iter;
	GVariant *entry;

	g_variant_iter_init(&iter, entries);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		const gchar *item_id;
		guint64 id;
		guint32 kind;

		if (!g_variant_lookup(entry, "item-id", "&s", &item_id))
			item_id = "";
		if (g_variant_lookup(entry, "id", "t", &id) && g_variant_lookup(entry, "kind", "u", &kind) &&
		    kind != LF_MARKET_DELIVERY_ESCROW &&
		    (everything || kind == LF_MARKET_DELIVERY_TRADE || kind == LF_MARKET_DELIVERY_RETURNED ||
		     kind == LF_MARKET_DELIVERY_CRAFTED || kind == LF_MARKET_DELIVERY_LOOT))
			collect_entry(self, id, item_id);
		g_variant_unref(entry);
	}
}

/* --- the journal ------------------------------------------------------- */

/* a file name part: letters, digits, '-' and '_' kept, the rest '_' */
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

static GVariant *
journal_record(Pending *pending)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "action", "u", (guint32)pending->action);
	g_variant_dict_insert(&dict, "intent", "s", pending->intent);
	g_variant_dict_insert(&dict, "offer", "b", pending->offer);
	g_variant_dict_insert(&dict, "coins", "x", pending->coins);
	g_variant_dict_insert(&dict, "item-id", "s", pending->item_id != NULL ? pending->item_id : "");
	g_variant_dict_insert(&dict, "entry", "t", pending->entry);
	if (pending->item != NULL)
		{
			g_autoptr(GVariant) state = lf_item_save_state(pending->item);

			g_variant_dict_insert_value(&dict, "item", state);
		}
	return g_variant_dict_end(&dict);
}

/*
 * journal_write:
 * Rewrites the account's journal with every pending request, atomically
 * (a temporary file renamed over it) and durably (synced); no pending
 * request removes it.  A failure is said loudly: the requests still
 * resolve while this run lasts.
 */
static void
journal_write(LfOnlineGoods *self)
{
	g_autoptr(GVariant) document = NULL;
	g_autoptr(GVariant) root_value = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder records;
	GVariantDict root;
	guint i;

	if (self->journal == NULL || self->journal_held)
		return;
	if (self->pending->len == 0) {
		if (g_unlink(self->journal) != 0 && errno != ENOENT)
			g_warning("online goods: cannot remove %s: %s", self->journal, g_strerror(errno));
		return;
	}
	g_variant_builder_init(&records, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->pending->len; i++)
		g_variant_builder_add_value(&records, journal_record((Pending *)g_ptr_array_index(self->pending, i)));
	g_variant_dict_init(&root, NULL);
	g_variant_dict_insert(&root, "version", "u", (guint32)LF_ONLINE_GOODS_JOURNAL_VERSION);
	g_variant_dict_insert_value(&root, "pending", g_variant_builder_end(&records));
	root_value = g_variant_ref_sink(g_variant_dict_end(&root));
	document = g_variant_get_normal_form(root_value);
	if (!g_file_set_contents_full(self->journal, (const gchar *)g_variant_get_data(document),
	                              (gssize)g_variant_get_size(document),
	                              (GFileSetContentsFlags)(G_FILE_SET_CONTENTS_CONSISTENT |
	                                                      G_FILE_SET_CONTENTS_DURABLE),
	                              0600, &error))
		g_warning("online goods: cannot write the market journal %s: %s", self->journal, error->message);
}

static void resolve(LfOnlineGoods *self);

/* one journalled request back as an unresolved pending one */
static void
journal_take(
	LfOnlineGoods *self,
	GVariant      *record
){
	g_autoptr(GVariant) state = NULL;
	Pending *pending;
	const gchar *intent;
	const gchar *item_id;
	guint32 action;

	if (!g_variant_lookup(record, "action", "u", &action) || !g_variant_lookup(record, "intent", "&s", &intent) ||
	    intent[0] == '\0' || find_intent(self, intent) != NULL)
		return;
	if (!g_variant_lookup(record, "item-id", "&s", &item_id))
		item_id = "";
	pending = pending_add(self, (LfMarketAction)action, g_strdup(intent));
	pending->unresolved = TRUE;
	pending->item_id = g_strdup(item_id);
	(void)g_variant_lookup(record, "offer", "b", &pending->offer);
	(void)g_variant_lookup(record, "coins", "x", &pending->coins);
	(void)g_variant_lookup(record, "entry", "t", &pending->entry);
	state = g_variant_lookup_value(record, "item", G_VARIANT_TYPE_VARDICT);
	if (state != NULL) {
		g_autoptr(GError) error = NULL;
		LfItemTemplateTable *templates;

		templates = lf_session_get_item_templates(self->session);
		pending->item = templates != NULL ? lf_item_new_from_state(templates, state, &error) : NULL;
		if (pending->item == NULL)
			g_warning("online goods: a journalled item does not fit this game: %s",
			          error != NULL ? error->message : "no item templates");
		else
			lf_item_renew_uid(pending->item);
	}
}

/*
 * journal_open:
 * The account logged in: its journal file, and the requests a run that
 * stopped left in it, now unresolved (resolve() asks about them).
 */
static void
journal_open(LfOnlineGoods *self)
{
	LfOnlineClient *client;
	g_autofree gchar *realm = NULL;
	g_autofree gchar *account = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *contents = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GVariant) document = NULL;
	g_autoptr(GVariant) records = NULL;
	g_autoptr(GError) error = NULL;
	GVariantIter iter;
	GVariant *record;
	guint32 version;
	gsize length;

	g_clear_pointer(&self->journal, g_free);
	self->journal_held = FALSE;
	client = lf_online_market_get_client(self->market);
	if (self->journal_dir == NULL || lf_online_client_get_account(client) == NULL ||
	    lf_online_client_is_guest(client))
		return;
	if (g_mkdir_with_parents(self->journal_dir, 0700) != 0) {
		g_warning("online goods: cannot create %s: %s", self->journal_dir, g_strerror(errno));
		return;
	}
	realm = journal_part(lf_online_client_get_realm_name(client));
	account = journal_part(lf_online_client_get_account(client));
	name = g_strdup_printf("market-%s-%s.journal", realm, account);
	self->journal = g_build_filename(self->journal_dir, name, NULL);
	if (!g_file_get_contents(self->journal, &contents, &length, &error)) {
		if (!g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
			g_warning("online goods: cannot read %s: %s", self->journal, error->message);
			self->journal_held = TRUE;
		}
		return;
	}
	bytes = g_bytes_new_take(g_steal_pointer(&contents), length);
	document = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, bytes, FALSE));
	records = g_variant_is_normal_form(document)
	          ? g_variant_lookup_value(document, "pending", G_VARIANT_TYPE("aa{sv}")) : NULL;
	if (records == NULL || !g_variant_lookup(document, "version", "u", &version) ||
	    version != LF_ONLINE_GOODS_JOURNAL_VERSION) {
		/* never lose what it may hold: left alone for a newer game or
		 * the player to look at */
		g_warning("online goods: %s does not read as a version %u journal; it is left alone",
		          self->journal, (guint)LF_ONLINE_GOODS_JOURNAL_VERSION);
		self->journal_held = TRUE;
		return;
	}
	g_variant_iter_init(&iter, records);
	while ((record = g_variant_iter_next_value(&iter)) != NULL) {
		journal_take(self, record);
		g_variant_unref(record);
	}
}

void
lf_online_goods_set_journal_dir(
	LfOnlineGoods *self,
	const gchar   *dir
){
	g_return_if_fail(LF_IS_ONLINE_GOODS(self));

	g_free(self->journal_dir);
	self->journal_dir = g_strdup(dir);
	/* the next log-in opens the account's journal there */
	g_clear_pointer(&self->journal, g_free);
	if (dir != NULL && lf_online_client_get_state(lf_online_market_get_client(self->market)) ==
	    LF_ONLINE_STATE_ONLINE) {
		journal_open(self);
		journal_write(self);
		resolve(self);
	}
}

const gchar *
lf_online_goods_get_journal_path(LfOnlineGoods *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), NULL);
	return self->journal;
}

/* --- after a lost connection ------------------------------------------ */

/* asks the server about every unresolved request */
static void
resolve(LfOnlineGoods *self)
{
	GVariantBuilder list;
	guint count;
	guint i;

	if (self->resolving != 0)
		return;
	g_variant_builder_init(&list, G_VARIANT_TYPE("a(uss)"));
	count = 0;
	for (i = 0; i < self->pending->len; i++) {
		Pending *pending;

		pending = (Pending *)g_ptr_array_index(self->pending, i);
		if (!pending->unresolved)
			continue;
		g_variant_builder_add(&list, "(uss)", (guint32)pending->action, pending->intent,
		                      pending->item_id != NULL ? pending->item_id : "");
		count++;
	}
	if (count == 0) {
		g_variant_builder_clear(&list);
		return;
	}
	self->resolving = lf_online_market_resolve(self->market, g_variant_builder_end(&list));
}

/* the server's word on one unresolved request */
static void
settle_resolved(
	LfOnlineGoods *self,
	Pending       *pending,
	gboolean       applied,
	GVariant      *entry
){
	switch (pending->action) {
	case LF_MARKET_ACTION_SELL:
		/* listed or offered: the market has it (an ended trade or a
		 * closed lot sends it back as a delivery); else it never left */
		if (!applied)
			restore(self, pending->item);
		break;
	case LF_MARKET_ACTION_DEPOSIT:
		if (!applied)
			add_gold(self, pending->coins);
		break;
	case LF_MARKET_ACTION_WITHDRAW:
		if (applied)
			add_gold(self, pending->coins);
		break;
	case LF_MARKET_ACTION_COLLECT:
		if (applied && entry != NULL)
			receive_entry(self, entry);
		break;
	default:
		break;
	}
	pending_remove(self, pending);
}

static void
on_resolved(
	LfOnlineGoods *self,
	gint           status,
	GVariant      *body
){
	g_autoptr(GVariant) resolved = NULL;
	GVariantIter iter;
	GVariant *outcome;
	guint i;

	if (status != LF_MARKET_STATUS_OK) {
		/* asked again on the next connection, or the next tick online */
		g_message("online goods: the server could not resolve the open requests");
		return;
	}
	resolved = g_variant_lookup_value(body, "resolved", G_VARIANT_TYPE("aa{sv}"));
	if (resolved != NULL) {
		g_variant_iter_init(&iter, resolved);
		while ((outcome = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) entry = NULL;
			const gchar *intent;
			gboolean applied;
			Pending *pending;

			entry = g_variant_lookup_value(outcome, "entry", G_VARIANT_TYPE_VARDICT);
			if (g_variant_lookup(outcome, "intent", "&s", &intent) &&
			    g_variant_lookup(outcome, "applied", "b", &applied)) {
				pending = find_intent(self, intent);
				if (pending != NULL && pending->unresolved)
					settle_resolved(self, pending, applied, entry);
			}
			g_variant_unref(outcome);
		}
	}
	/* a request the server did not name was not carried out */
	i = 0;
	while (i < self->pending->len) {
		Pending *pending;

		pending = (Pending *)g_ptr_array_index(self->pending, i);
		if (pending->unresolved) {
			settle_resolved(self, pending, FALSE, NULL);
			continue;
		}
		i++;
	}
	if (self->auto_collect)
		mailbox_request(self, FALSE);
}

static void
on_state(
	LfOnlineClient *client,
	gint            state,
	gpointer        user_data
){
	LfOnlineGoods *self;
	guint i;

	(void)client;
	self = LF_ONLINE_GOODS(user_data);
	if (state == LF_ONLINE_STATE_ONLINE) {
		/* the account's journal: what a stopped run left, and this run's
		 * own requests written into it */
		journal_open(self);
		journal_write(self);
		resolve(self);
		return;
	}
	/* every answer still owed is lost with the connection */
	for (i = 0; i < self->pending->len; i++)
		((Pending *)g_ptr_array_index(self->pending, i))->unresolved = TRUE;
	self->resolving = 0;
	g_hash_table_remove_all(self->mailboxes);
}

/* --- answers ------------------------------------------------------------ */

static void
on_reply(
	LfOnlineMarket *market,
	guint64         request,
	gint            action,
	gint            status,
	GVariant       *body,
	gpointer        user_data
){
	LfOnlineGoods *self;
	const gchar *message;
	Pending *pending;

	(void)market;
	self = LF_ONLINE_GOODS(user_data);
	if (!g_variant_lookup(body, "message", "&s", &message))
		message = NULL;
	pending = find_request(self, request);

	switch ((LfMarketAction)action) {
	case LF_MARKET_ACTION_SELL:
	case LF_MARKET_ACTION_FILL:
		if (pending == NULL)
			break;
		if (status != LF_MARKET_STATUS_OK) {
			gboolean returned;

			/* refused before the market took it: back into the pack */
			if (!g_variant_lookup(body, "returned", "b", &returned) || !returned)
				restore(self, pending->item);
			say(self, message);
		} else {
			say(self, LF_TR("The auctioneer takes the item."));
		}
		pending_remove(self, pending);
		break;
	case LF_MARKET_ACTION_DEPOSIT:
		if (pending == NULL)
			break;
		if (status != LF_MARKET_STATUS_OK) {
			add_gold(self, pending->coins);
			say(self, message);
		}
		pending_remove(self, pending);
		break;
	case LF_MARKET_ACTION_WITHDRAW:
		if (pending == NULL)
			break;
		if (status == LF_MARKET_STATUS_OK)
			add_gold(self, pending->coins);
		else
			say(self, message);
		pending_remove(self, pending);
		break;
	case LF_MARKET_ACTION_COLLECT:
		if (pending == NULL)
			break;
		if (status == LF_MARKET_STATUS_OK) {
			g_autoptr(GVariant) entry = NULL;

			entry = g_variant_lookup_value(body, "entry", G_VARIANT_TYPE_VARDICT);
			if (entry != NULL)
				receive_entry(self, entry);
		} else {
			say(self, message);
		}
		pending_remove(self, pending);
		break;
	case LF_MARKET_ACTION_MAILBOX: {
		gpointer mode;

		mode = g_hash_table_lookup(self->mailboxes, &request);
		if (mode == NULL)
			break;
		if (status == LF_MARKET_STATUS_OK) {
			g_autoptr(GVariant) entries = NULL;

			entries = g_variant_lookup_value(body, "entries", G_VARIANT_TYPE("aa{sv}"));
			if (entries != NULL)
				collect_entries(self, entries, GPOINTER_TO_INT(mode) == 2);
		}
		g_hash_table_remove(self->mailboxes, &request);
		break;
	}
	case LF_MARKET_ACTION_RESOLVE:
		if (request == 0 || request != self->resolving)
			break;
		self->resolving = 0;
		on_resolved(self, status, body);
		break;
	case LF_MARKET_ACTION_NOTIFY: {
		const gchar *text;
		guint32 kind;

		if (g_variant_lookup(body, "text", "&s", &text))
			say(self, text);
		if (self->auto_collect && g_variant_lookup(body, "kind", "u", &kind) &&
		    (kind == LF_MARKET_DELIVERY_TRADE || kind == LF_MARKET_DELIVERY_RETURNED ||
		     kind == LF_MARKET_DELIVERY_LOOT))
			mailbox_request(self, FALSE);
		break;
	}
	case LF_MARKET_ACTION_BROWSE:
	case LF_MARKET_ACTION_BID:
	case LF_MARKET_ACTION_BUYOUT:
	case LF_MARKET_ACTION_CANCEL:
	case LF_MARKET_ACTION_MINE:
	case LF_MARKET_ACTION_HISTORY:
	case LF_MARKET_ACTION_PURSE:
	default:
		break;
	}
}

/* the uids of the player's side of a trade state */
static GHashTable *
offered_uids(GVariant *trade)
{
	g_autoptr(GVariant) mine = NULL;
	GHashTable *uids;
	GVariantIter iter;
	GVariant *record;
	const gchar *id;

	uids = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	g_variant_get_child(trade, 5, "@a(sa{sv})", &mine);
	g_variant_iter_init(&iter, mine);
	while (g_variant_iter_next(&iter, "(&s@a{sv})", &id, &record)) {
		g_autoptr(GVariant) state = NULL;
		guint64 uid;

		state = g_variant_lookup_value(record, "state", G_VARIANT_TYPE_VARDICT);
		if (state != NULL && g_variant_lookup(state, "uid", "t", &uid))
			g_hash_table_add(uids, g_memdup2(&uid, sizeof(uid)));
		g_variant_unref(record);
	}
	return uids;
}

/*
 * on_trade:
 * The server answers an offer with the trade's new state before anything
 * else, so an offer whose item shows is in escrow (settled), and one that
 * is missing from a refusal (a state with a message) or from an ended
 * trade was never taken: back into the pack.
 */
static void
on_trade(
	LfOnlineMarket *market,
	gpointer        user_data
){
	LfOnlineGoods *self;
	g_autoptr(GHashTable) present = NULL;
	GVariant *trade;
	const gchar *message;
	guint32 state;
	gboolean ended;
	guint i;

	self = LF_ONLINE_GOODS(user_data);
	trade = lf_online_market_get_trade(market);
	if (trade == NULL)
		return;
	g_variant_get_child(trade, 1, "u", &state);
	g_variant_get_child(trade, 10, "&s", &message);
	ended = state == LF_TRADE_STATE_DONE || state == LF_TRADE_STATE_CANCELLED;
	present = offered_uids(trade);

	i = 0;
	while (i < self->pending->len) {
		Pending *pending;
		guint64 uid;

		pending = (Pending *)g_ptr_array_index(self->pending, i);
		if (!pending->offer || pending->unresolved) {
			i++;
			continue;
		}
		uid = lf_item_get_uid(pending->item);
		if (g_hash_table_contains(present, &uid)) {
			pending_remove(self, pending);
		} else if (ended || message[0] != '\0') {
			restore(self, pending->item);
			pending_remove(self, pending);
		} else {
			i++;
		}
	}
	say(self, message);
	/* what the trade gave, or gave back, is collected at once */
	if (ended && self->auto_collect)
		mailbox_request(self, FALSE);
}

/* --- the object ---------------------------------------------------------- */

static void
lf_online_goods_dispose(GObject *object)
{
	LfOnlineGoods *self;

	self = LF_ONLINE_GOODS(object);
	if (self->market != NULL) {
		LfOnlineClient *client;

		client = lf_online_market_get_client(self->market);
		if (self->reply_id != 0)
			g_signal_handler_disconnect(self->market, self->reply_id);
		if (self->trade_id != 0)
			g_signal_handler_disconnect(self->market, self->trade_id);
		if (self->state_id != 0 && client != NULL)
			g_signal_handler_disconnect(client, self->state_id);
	}
	self->reply_id = 0;
	self->trade_id = 0;
	self->state_id = 0;
	/* nothing goes back unasked: the server may have carried a request
	 * out, and a copy in the pack would double it */
	if (self->pending != NULL && self->pending->len > 0)
		g_message("online goods: %u market requests end unanswered%s", self->pending->len,
		          self->journal != NULL ? "; the journal resolves them at the next log-in"
		                                : " and no journal keeps them");
	/* the journal keeps them for the next run of this account: clear
	 * the list without rewriting it */
	g_clear_pointer(&self->journal, g_free);
	if (self->pending != NULL)
		g_ptr_array_set_size(self->pending, 0);
	g_clear_object(&self->market);
	g_clear_object(&self->session);
	G_OBJECT_CLASS(lf_online_goods_parent_class)->dispose(object);
}

static void
lf_online_goods_finalize(GObject *object)
{
	LfOnlineGoods *self;

	self = LF_ONLINE_GOODS(object);
	g_ptr_array_unref(self->pending);
	g_hash_table_unref(self->mailboxes);
	g_free(self->journal_dir);
	g_free(self->journal);
	G_OBJECT_CLASS(lf_online_goods_parent_class)->finalize(object);
}

static void
lf_online_goods_class_init(LfOnlineGoodsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_online_goods_dispose;
	object_class->finalize = lf_online_goods_finalize;

	/* LfOnlineGoods::item-received (LfItem) */
	signals[SIGNAL_ITEM_RECEIVED] = g_signal_new("item-received", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_ITEM);
}

static void
lf_online_goods_init(LfOnlineGoods *self)
{
	self->auto_collect = TRUE;
	self->pending = g_ptr_array_new_with_free_func(pending_free);
	self->mailboxes = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
}

LfOnlineGoods *
lf_online_goods_new(
	LfOnlineMarket *market,
	LfSession      *session
){
	LfOnlineGoods *self;

	g_return_val_if_fail(LF_IS_ONLINE_MARKET(market), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfOnlineGoods *)g_object_new(LF_TYPE_ONLINE_GOODS, NULL);
	self->market = (LfOnlineMarket *)g_object_ref(market);
	self->session = (LfSession *)g_object_ref(session);
	self->reply_id = g_signal_connect(market, "reply", G_CALLBACK(on_reply), self);
	self->trade_id = g_signal_connect(market, "trade-changed", G_CALLBACK(on_trade), self);
	self->state_id = g_signal_connect(lf_online_market_get_client(market), "state-changed",
	                                  G_CALLBACK(on_state), self);
	return self;
}

LfOnlineMarket *
lf_online_goods_get_market(LfOnlineGoods *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), NULL);
	return self->market;
}

LfSession *
lf_online_goods_get_session(LfOnlineGoods *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), NULL);
	return self->session;
}

void
lf_online_goods_set_auto_collect(
	LfOnlineGoods *self,
	gboolean       auto_collect
){
	g_return_if_fail(LF_IS_ONLINE_GOODS(self));
	self->auto_collect = auto_collect;
}

gboolean
lf_online_goods_get_auto_collect(LfOnlineGoods *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), FALSE);
	return self->auto_collect;
}

gboolean
lf_online_goods_can_trade(
	LfOnlineGoods  *self,
	LfItem         *item,
	GError        **error
){
	LfEntity *entity;

	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	entity = player(self);
	if (entity == NULL || !lf_item_collection_contains(lf_entity_get_items(entity), item)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s", LF_TR("You do not carry that."));
		return FALSE;
	}
	if (lf_equip_table_get_slot(lf_entity_get_equipment(entity), item) != LF_EQUIP_SLOT_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("Take it off first."));
		return FALSE;
	}
	if (lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("Gold goes into the purse."));
		return FALSE;
	}
	if (lf_item_get_group(item) == LF_ITEM_GROUP_QUEST_ITEMS || lf_item_get_quest_uid(item) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("Quest items cannot be traded."));
		return FALSE;
	}
	return TRUE;
}

static gboolean
online(
	LfOnlineGoods  *self,
	GError        **error
){
	if (lf_online_client_get_state(lf_online_market_get_client(self->market)) == LF_ONLINE_STATE_ONLINE)
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("You are not online."));
	return FALSE;
}

guint64
lf_online_goods_sell(
	LfOnlineGoods     *self,
	LfItem            *item,
	const gchar       *house,
	gint64             minimum,
	gint64             buyout,
	LfMarketDuration   duration,
	GError           **error
){
	g_autoptr(GVariant) state = NULL;
	g_autofree gchar *name = NULL;
	Pending *pending;
	gchar *intent;
	guint64 request;

	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);
	g_return_val_if_fail(LF_IS_ITEM(item), 0);
	g_return_val_if_fail(house != NULL, 0);

	if (!online(self, error) || !lf_online_goods_can_trade(self, item, error))
		return 0;
	state = lf_item_save_state(item);
	name = lf_item_get_name(item);
	/* journalled before it is sent */
	intent = lf_online_market_new_intent();
	pending = pending_add(self, LF_MARKET_ACTION_SELL, intent);
	pending->item = (LfItem *)g_object_ref(item);
	journal_write(self);
	request = lf_online_market_sell(self->market, house, state, name,
	                                lf_enum_to_nick(LF_TYPE_EQUIP_SLOT, (gint)lf_item_get_equip_slot(item)),
	                                minimum, buyout, duration, intent);
	if (request == 0) {
		pending_remove(self, pending);
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("You are not online."));
		return 0;
	}
	/* out of the pack until the auctioneer answers */
	pending->request = request;
	lf_item_collection_remove(lf_entity_get_items(player(self)), item);
	return request;
}

/* the gaps unit: a stack listed by the unit, or an item sold into a buy
 * order; both pending as a sale (RESOLVE asks for them as one) */
static guint64
sell_pending(
	LfOnlineGoods  *self,
	LfItem         *item,
	const gchar    *house,
	const gchar    *order,
	gint64          unit_price,
	LfMarketDuration duration,
	GError        **error
){
	g_autoptr(GVariant) state = NULL;
	g_autofree gchar *name = NULL;
	const gchar *slot;
	Pending *pending;
	gchar *intent;
	guint64 request;

	if (!online(self, error) || !lf_online_goods_can_trade(self, item, error))
		return 0;
	state = lf_item_save_state(item);
	name = lf_item_get_name(item);
	slot = lf_enum_to_nick(LF_TYPE_EQUIP_SLOT, (gint)lf_item_get_equip_slot(item));
	intent = lf_online_market_new_intent();
	pending = pending_add(self, LF_MARKET_ACTION_SELL, intent);
	pending->item = (LfItem *)g_object_ref(item);
	journal_write(self);
	request = order != NULL
	          ? lf_online_market_fill(self->market, house, order, state, name, slot, intent)
	          : lf_online_market_sell_bulk(self->market, house, state, name, slot, unit_price, duration, intent);
	if (request == 0) {
		pending_remove(self, pending);
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("You are not online."));
		return 0;
	}
	pending->request = request;
	lf_item_collection_remove(lf_entity_get_items(player(self)), item);
	return request;
}

guint64
lf_online_goods_sell_bulk(
	LfOnlineGoods     *self,
	LfItem            *item,
	const gchar       *house,
	gint64             unit_price,
	LfMarketDuration   duration,
	GError           **error
){
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);
	g_return_val_if_fail(LF_IS_ITEM(item), 0);
	g_return_val_if_fail(house != NULL, 0);

	return sell_pending(self, item, house, NULL, unit_price, duration, error);
}

guint64
lf_online_goods_fill(
	LfOnlineGoods  *self,
	LfItem         *item,
	const gchar    *house,
	const gchar    *order,
	GError        **error
){
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);
	g_return_val_if_fail(LF_IS_ITEM(item), 0);
	g_return_val_if_fail(house != NULL && order != NULL, 0);

	return sell_pending(self, item, house, order, 0, LF_MARKET_DURATION_SHORT, error);
}

gboolean
lf_online_goods_offer(
	LfOnlineGoods  *self,
	LfItem         *item,
	GError        **error
){
	g_autoptr(GVariant) state = NULL;
	Pending *pending;
	gchar *intent;

	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (!online(self, error) || !lf_online_goods_can_trade(self, item, error))
		return FALSE;
	if (lf_online_market_get_trade_state(self->market) != LF_TRADE_STATE_OPEN) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("There is no open trade."));
		return FALSE;
	}
	state = lf_item_save_state(item);
	intent = lf_online_market_new_intent();
	pending = pending_add(self, LF_MARKET_ACTION_SELL, intent);
	pending->offer = TRUE;
	pending->item = (LfItem *)g_object_ref(item);
	journal_write(self);
	/* an offer's intent travels in the target field */
	if (!lf_online_market_trade(self->market, LF_TRADE_ACTION_OFFER_ITEM, intent, 0, state)) {
		pending_remove(self, pending);
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("You are not online."));
		return FALSE;
	}
	lf_item_collection_remove(lf_entity_get_items(player(self)), item);
	return TRUE;
}

guint64
lf_online_goods_deposit(
	LfOnlineGoods  *self,
	gint64          coins,
	GError        **error
){
	LfEntity *entity;
	Pending *pending;
	gchar *intent;
	guint64 request;

	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);

	if (!online(self, error))
		return 0;
	entity = player(self);
	if (entity == NULL || coins <= 0 || coins > (gint64)lf_entity_get_gold(entity)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("You do not carry that much gold."));
		return 0;
	}
	intent = lf_online_market_new_intent();
	pending = pending_add(self, LF_MARKET_ACTION_DEPOSIT, intent);
	pending->coins = coins;
	journal_write(self);
	request = lf_online_market_coins_request(self->market, LF_MARKET_ACTION_DEPOSIT, coins, intent);
	if (request == 0) {
		pending_remove(self, pending);
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s", LF_TR("You are not online."));
		return 0;
	}
	/* out of the pack now; refunded on a refusal */
	lf_entity_set_gold(entity, lf_entity_get_gold(entity) - (gint)coins);
	pending->request = request;
	return request;
}

guint64
lf_online_goods_withdraw(
	LfOnlineGoods *self,
	gint64         coins
){
	Pending *pending;
	gchar *intent;
	guint64 request;

	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);

	if (coins <= 0 || coins > G_MAXINT)
		return 0;
	intent = lf_online_market_new_intent();
	pending = pending_add(self, LF_MARKET_ACTION_WITHDRAW, intent);
	pending->coins = coins;
	journal_write(self);
	request = lf_online_market_coins_request(self->market, LF_MARKET_ACTION_WITHDRAW, coins, intent);
	if (request == 0) {
		pending_remove(self, pending);
		return 0;
	}
	pending->request = request;
	return request;
}

guint64
lf_online_goods_collect(
	LfOnlineGoods *self,
	guint64        entry
){
	GVariant *mailbox;
	g_autofree gchar *item_id = NULL;

	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);

	/* the entry's market item, from the last mailbox the server sent */
	mailbox = lf_online_market_get_mailbox(self->market);
	if (mailbox != NULL) {
		GVariantIter iter;
		GVariant *record;

		g_variant_iter_init(&iter, mailbox);
		while ((record = g_variant_iter_next_value(&iter)) != NULL) {
			guint64 id;
			const gchar *found;

			if (g_variant_lookup(record, "id", "t", &id) && id == entry &&
			    g_variant_lookup(record, "item-id", "&s", &found) && item_id == NULL)
				item_id = g_strdup(found);
			g_variant_unref(record);
		}
	}
	return collect_entry(self, entry, item_id);
}

guint64
lf_online_goods_collect_all(LfOnlineGoods *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);
	return mailbox_request(self, TRUE);
}

guint64
lf_online_goods_check_mailbox(LfOnlineGoods *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);
	if (!self->auto_collect)
		return 0;
	return mailbox_request(self, FALSE);
}

guint
lf_online_goods_get_pending_count(LfOnlineGoods *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);
	return self->pending->len;
}

guint
lf_online_goods_get_unresolved_count(LfOnlineGoods *self)
{
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_GOODS(self), 0);

	count = 0;
	for (i = 0; i < self->pending->len; i++) {
		if (((Pending *)g_ptr_array_index(self->pending, i))->unresolved)
			count++;
	}
	return count;
}

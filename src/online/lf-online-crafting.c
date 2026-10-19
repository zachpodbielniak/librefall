/*
 * lf-online-crafting.c - online professions and crafting orders: the
 * shared helpers and the client's end
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.2.  The client never decides a craft: it sends requests
 * and remembers what the server last said (the realm character's
 * professions and materials, the board, the writs).  Only two requests
 * move goods between the game and the realm: a material deposit (the
 * units leave the game's bag when it is sent; a refusal puts them back)
 * and a withdrawal (the answer puts them into the bag).  Both are
 * pending under their intent until answered, journalled per realm and
 * account like the market's goods (written before the request is sent),
 * and resolved after a lost connection or at the next log-in, so a unit
 * is never lost or doubled.  Crafted items reach the game through the
 * market's mailbox: the goods collect them and make them from their
 * product ticket.
 */

#include "librefall.h"

#include <errno.h>
#include <string.h>
#include <glib/gstdio.h>

G_DEFINE_ENUM_TYPE(LfCraftAction, lf_craft_action,
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_STATE, "state"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_LEARN, "learn"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_UNLEARN, "unlearn"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_TRAIN, "train"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_SPECIALISE, "specialise"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_LEARN_RECIPE, "learn-recipe"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_DEPOSIT, "deposit"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_WITHDRAW, "withdraw"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_GATHER, "gather"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_CRAFT, "craft"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_BOARD, "board"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_POST, "post"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_CLAIM, "claim"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_RELEASE, "release"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_FULFIL, "fulfil"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_CANCEL, "cancel"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_WRITS, "writs"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_WRIT, "writ"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_NOTIFY, "notify"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_RESOLVE, "resolve"),
	G_DEFINE_ENUM_VALUE(LF_CRAFT_ACTION_IMPORT, "import"))

/* the ticket layout of a product ticket (an item state with "product") */
#define TICKET_VERSION (1)

/* ------------------------------------------------------------------ */
/* Shared helpers                                                     */

gchar *
lf_craft_material_resource(
	const gchar *material,
	LfItemTier   tier
){
	gchar *id;
	const gchar *p;

	if (material == NULL || material[0] == '\0' || tier <= LF_ITEM_TIER_NONE || tier > LF_ITEM_TIER_LEGENDARY)
		return NULL;
	for (p = material; *p != '\0'; p++) {
		if (!g_ascii_isalnum(*p) && *p != '-' && *p != '_')
			return NULL;
	}
	id = g_strdup_printf("m-%s-%d", material, (gint)tier);
	if (strlen(id) > 64) {
		g_free(id);
		return NULL;
	}
	return id;
}

gboolean
lf_craft_resource_parse(
	const gchar  *resource,
	gchar       **out_material,
	LfItemTier   *out_tier
){
	const gchar *dash;
	gint64 tier;
	gchar *end;

	if (out_material != NULL)
		*out_material = NULL;
	if (resource == NULL || !g_str_has_prefix(resource, "m-"))
		return FALSE;
	/* the tier is after the last dash: material ids may hold dashes */
	dash = strrchr(resource, '-');
	if (dash == NULL || dash <= resource + 2)
		return FALSE;
	tier = g_ascii_strtoll(dash + 1, &end, 10);
	if (end == dash + 1 || *end != '\0' || tier <= LF_ITEM_TIER_NONE || tier > LF_ITEM_TIER_LEGENDARY)
		return FALSE;
	if (out_material != NULL)
		*out_material = g_strndup(resource + 2, (gsize)(dash - resource - 2));
	if (out_tier != NULL)
		*out_tier = (LfItemTier)tier;
	return TRUE;
}

GVariant *
lf_craft_ticket_new(
	const gchar *recipe,
	LfItemTier   tier,
	gint         count,
	gboolean     masterwork,
	guint64      seed,
	const gchar *crafter
){
	GVariantDict dict;

	g_return_val_if_fail(recipe != NULL, NULL);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "product", "s", recipe);
	g_variant_dict_insert(&dict, "tier", "s", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier));
	g_variant_dict_insert(&dict, "count", "i", (gint32)count);
	g_variant_dict_insert(&dict, "masterwork", "b", masterwork);
	g_variant_dict_insert(&dict, "seed", "t", seed);
	g_variant_dict_insert(&dict, "crafter", "s", crafter != NULL ? crafter : "");
	g_variant_dict_insert(&dict, "version", "u", (guint32)TICKET_VERSION);
	return g_variant_dict_end(&dict);
}

gboolean
lf_craft_ticket_parse(
	GVariant     *state,
	const gchar **out_recipe,
	LfItemTier   *out_tier,
	gint         *out_count,
	guint64      *out_seed
){
	const gchar *recipe;
	const gchar *nick;
	guint64 seed;
	gint32 count;
	gint tier;

	if (state == NULL || !g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(state, "product", "&s", &recipe) || recipe[0] == '\0' ||
	    !g_variant_lookup(state, "tier", "&s", &nick) || !lf_enum_from_nick(LF_TYPE_ITEM_TIER, nick, &tier) ||
	    tier <= LF_ITEM_TIER_NONE || tier > LF_ITEM_TIER_LEGENDARY ||
	    !g_variant_lookup(state, "count", "i", &count) || count < 1 || count > 1000 ||
	    !g_variant_lookup(state, "seed", "t", &seed))
		return FALSE;
	if (out_recipe != NULL)
		*out_recipe = recipe;
	if (out_tier != NULL)
		*out_tier = (LfItemTier)tier;
	if (out_count != NULL)
		*out_count = count;
	if (out_seed != NULL)
		*out_seed = seed;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* LfOnlineCrafting                                                   */

typedef struct {
	LfCraftAction  action;      /* DEPOSIT or WITHDRAW */
	gchar         *intent;
	gchar         *material;
	LfItemTier     tier;
	gint64         count;
	guint64        request;     /* 0 while unresolved */
	gboolean       unresolved;
} Pending;

struct _LfOnlineCrafting {
	GObject         parent_instance;
	LfOnlineClient *client;
	LfSession      *session;     /* weak */
	LfOnlineGoods  *goods;       /* weak */
	gulong          message_handler;
	gulong          state_handler;
	guint64         next_request;
	GPtrArray      *pending;     /* Pending* */
	guint64         resolving;
	GVariant       *state;
	GVariant       *board;
	GVariant       *writs;
	gchar          *last_text;
	gchar          *journal_dir;
	gchar          *journal;
	gboolean        journal_held;
};

G_DEFINE_FINAL_TYPE(LfOnlineCrafting, lf_online_crafting, G_TYPE_OBJECT)

enum {
	SIGNAL_REPLY,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
pending_free(gpointer data)
{
	Pending *pending;

	pending = (Pending *)data;
	g_free(pending->intent);
	g_free(pending->material);
	g_free(pending);
}

static Pending *
find_request(
	LfOnlineCrafting *self,
	guint64           request
){
	guint i;

	for (i = 0; request != 0 && i < self->pending->len; i++) {
		Pending *pending = (Pending *)g_ptr_array_index(self->pending, i);

		if (pending->request == request)
			return pending;
	}
	return NULL;
}

static Pending *
find_intent(
	LfOnlineCrafting *self,
	const gchar      *intent
){
	guint i;

	for (i = 0; intent != NULL && i < self->pending->len; i++) {
		Pending *pending = (Pending *)g_ptr_array_index(self->pending, i);

		if (g_strcmp0(pending->intent, intent) == 0)
			return pending;
	}
	return NULL;
}

static LfMaterialsBag *
bag_of(LfOnlineCrafting *self)
{
	LfProfessions *professions;

	professions = self->session != NULL ? lf_professions_get_for_session(self->session) : NULL;
	return professions != NULL ? lf_professions_get_bag(professions) : NULL;
}

static void
say(
	LfOnlineCrafting *self,
	const gchar      *text
){
	if (text == NULL || text[0] == '\0')
		return;
	g_free(self->last_text);
	self->last_text = g_strdup(text);
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

/* units into the game's bag (a withdrawal, a refused deposit) */
static void
bag_add(
	LfOnlineCrafting *self,
	const gchar      *material,
	LfItemTier        tier,
	gint64            count
){
	LfMaterialsBag *bag;

	bag = bag_of(self);
	if (bag == NULL || count <= 0) {
		g_warning("online crafting: %" G_GINT64_FORMAT " %s have no bag to go to", count, material);
		return;
	}
	lf_materials_bag_add(bag, material, tier, (gint)MIN(count, (gint64)G_MAXINT));
}

/* --- the journal ------------------------------------------------------- */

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

/*
 * journal_write:
 * Rewrites the account's journal with every pending move, atomically and
 * durably; none pending removes it.
 */
static void
journal_write(LfOnlineCrafting *self)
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
			g_warning("online crafting: cannot remove %s: %s", self->journal, g_strerror(errno));
		return;
	}
	g_variant_builder_init(&records, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->pending->len; i++) {
		Pending *pending = (Pending *)g_ptr_array_index(self->pending, i);
		GVariantDict dict;

		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert(&dict, "action", "u", (guint32)pending->action);
		g_variant_dict_insert(&dict, "intent", "s", pending->intent);
		g_variant_dict_insert(&dict, "material", "s", pending->material);
		g_variant_dict_insert(&dict, "tier", "u", (guint32)pending->tier);
		g_variant_dict_insert(&dict, "count", "x", pending->count);
		g_variant_builder_add_value(&records, g_variant_dict_end(&dict));
	}
	g_variant_dict_init(&root, NULL);
	g_variant_dict_insert(&root, "version", "u", (guint32)LF_CRAFT_JOURNAL_VERSION);
	g_variant_dict_insert_value(&root, "pending", g_variant_builder_end(&records));
	root_value = g_variant_ref_sink(g_variant_dict_end(&root));
	document = g_variant_get_normal_form(root_value);
	if (!g_file_set_contents_full(self->journal, (const gchar *)g_variant_get_data(document),
	                              (gssize)g_variant_get_size(document),
	                              (GFileSetContentsFlags)(G_FILE_SET_CONTENTS_CONSISTENT |
	                                                      G_FILE_SET_CONTENTS_DURABLE),
	                              0600, &error))
		g_warning("online crafting: cannot write the journal %s: %s", self->journal, error->message);
}

static void
pending_remove(
	LfOnlineCrafting *self,
	Pending          *pending
){
	g_ptr_array_remove(self->pending, pending);
	journal_write(self);
}

/* the account logged in: its journal and what a stopped run left in it */
static void
journal_open(LfOnlineCrafting *self)
{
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
	if (self->journal_dir == NULL || lf_online_client_get_account(self->client) == NULL ||
	    lf_online_client_is_guest(self->client))
		return;
	if (g_mkdir_with_parents(self->journal_dir, 0700) != 0) {
		g_warning("online crafting: cannot create %s: %s", self->journal_dir, g_strerror(errno));
		return;
	}
	realm = journal_part(lf_online_client_get_realm_name(self->client));
	account = journal_part(lf_online_client_get_account(self->client));
	name = g_strdup_printf("crafting-%s-%s.journal", realm, account);
	self->journal = g_build_filename(self->journal_dir, name, NULL);
	if (!g_file_get_contents(self->journal, &contents, &length, &error)) {
		if (!g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
			g_warning("online crafting: cannot read %s: %s", self->journal, error->message);
			self->journal_held = TRUE;
		}
		return;
	}
	bytes = g_bytes_new_take(g_steal_pointer(&contents), length);
	document = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, bytes, FALSE));
	records = g_variant_is_normal_form(document)
	          ? g_variant_lookup_value(document, "pending", G_VARIANT_TYPE("aa{sv}")) : NULL;
	if (records == NULL || !g_variant_lookup(document, "version", "u", &version) ||
	    version != LF_CRAFT_JOURNAL_VERSION) {
		/* never lose what it may hold */
		g_warning("online crafting: %s does not read as a version %u journal; it is left alone",
		          self->journal, (guint)LF_CRAFT_JOURNAL_VERSION);
		self->journal_held = TRUE;
		return;
	}
	g_variant_iter_init(&iter, records);
	while ((record = g_variant_iter_next_value(&iter)) != NULL) {
		const gchar *intent;
		const gchar *material;
		guint32 action;
		guint32 tier;
		gint64 count;

		if (g_variant_lookup(record, "action", "u", &action) &&
		    (action == LF_CRAFT_ACTION_DEPOSIT || action == LF_CRAFT_ACTION_WITHDRAW) &&
		    g_variant_lookup(record, "intent", "&s", &intent) && intent[0] != '\0' &&
		    find_intent(self, intent) == NULL &&
		    g_variant_lookup(record, "material", "&s", &material) &&
		    g_variant_lookup(record, "tier", "u", &tier) && tier > LF_ITEM_TIER_NONE &&
		    tier <= LF_ITEM_TIER_LEGENDARY && g_variant_lookup(record, "count", "x", &count) && count > 0) {
			Pending *pending;

			pending = g_new0(Pending, 1);
			pending->action = (LfCraftAction)action;
			pending->intent = g_strdup(intent);
			pending->material = g_strdup(material);
			pending->tier = (LfItemTier)tier;
			pending->count = count;
			pending->unresolved = TRUE;
			g_ptr_array_add(self->pending, pending);
		}
		g_variant_unref(record);
	}
}

/* --- resolving ---------------------------------------------------------- */

static void
resolve(LfOnlineCrafting *self)
{
	GVariantBuilder list;
	GVariantDict args;
	guint count;
	guint i;

	if (self->resolving != 0)
		return;
	g_variant_builder_init(&list, G_VARIANT_TYPE("a(us)"));
	count = 0;
	for (i = 0; i < self->pending->len; i++) {
		Pending *pending = (Pending *)g_ptr_array_index(self->pending, i);

		if (!pending->unresolved)
			continue;
		g_variant_builder_add(&list, "(us)", (guint32)pending->action, pending->intent);
		count++;
	}
	if (count == 0) {
		g_variant_builder_clear(&list);
		return;
	}
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert_value(&args, "pending", g_variant_builder_end(&list));
	self->resolving = lf_online_crafting_request(self, LF_CRAFT_ACTION_RESOLVE, g_variant_dict_end(&args));
}

/* the server's answer about unresolved moves */
static void
on_resolved(
	LfOnlineCrafting *self,
	guint32           status,
	GVariant         *body
){
	g_autoptr(GVariant) resolved = NULL;
	GVariantIter iter;
	GVariant *entry;

	if (status != LF_MARKET_STATUS_OK)
		return;
	resolved = g_variant_lookup_value(body, "resolved", G_VARIANT_TYPE("aa{sv}"));
	if (resolved == NULL)
		return;
	g_variant_iter_init(&iter, resolved);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		const gchar *intent;
		gboolean applied;
		Pending *pending;

		if (g_variant_lookup(entry, "intent", "&s", &intent) &&
		    g_variant_lookup(entry, "applied", "b", &applied) &&
		    (pending = find_intent(self, intent)) != NULL && pending->unresolved) {
			/* a deposit not taken comes back; a withdrawal given arrives */
			if (pending->action == LF_CRAFT_ACTION_DEPOSIT && !applied)
				bag_add(self, pending->material, pending->tier, pending->count);
			else if (pending->action == LF_CRAFT_ACTION_WITHDRAW && applied)
				bag_add(self, pending->material, pending->tier, pending->count);
			pending_remove(self, pending);
		}
		g_variant_unref(entry);
	}
}

/* --- messages ----------------------------------------------------------- */

static void
on_reply(
	LfOnlineCrafting *self,
	guint64           request,
	guint32           action,
	guint32           status,
	GVariant         *body
){
	const gchar *text;
	Pending *pending;

	if (g_variant_lookup(body, "text", "&s", &text) || g_variant_lookup(body, "message", "&s", &text))
		say(self, text);
	pending = find_request(self, request);
	switch (action) {
	case LF_CRAFT_ACTION_STATE:
		if (status == LF_MARKET_STATUS_OK) {
			g_clear_pointer(&self->state, g_variant_unref);
			self->state = g_variant_ref(body);
		}
		break;
	case LF_CRAFT_ACTION_BOARD:
		if (status == LF_MARKET_STATUS_OK) {
			g_clear_pointer(&self->board, g_variant_unref);
			self->board = g_variant_lookup_value(body, "orders", G_VARIANT_TYPE("aa{sv}"));
		}
		break;
	case LF_CRAFT_ACTION_WRITS:
		if (status == LF_MARKET_STATUS_OK) {
			g_clear_pointer(&self->writs, g_variant_unref);
			self->writs = g_variant_lookup_value(body, "writs", G_VARIANT_TYPE("aa{sv}"));
		}
		break;
	case LF_CRAFT_ACTION_DEPOSIT:
		if (pending != NULL) {
			/* refused: the units were never taken in */
			if (status != LF_MARKET_STATUS_OK)
				bag_add(self, pending->material, pending->tier, pending->count);
			pending_remove(self, pending);
		}
		break;
	case LF_CRAFT_ACTION_WITHDRAW:
		if (pending != NULL) {
			if (status == LF_MARKET_STATUS_OK)
				bag_add(self, pending->material, pending->tier, pending->count);
			pending_remove(self, pending);
		}
		break;
	case LF_CRAFT_ACTION_RESOLVE:
		if (request != 0 && request == self->resolving) {
			self->resolving = 0;
			on_resolved(self, status, body);
		}
		break;
	case LF_CRAFT_ACTION_CRAFT:
	case LF_CRAFT_ACTION_FULFIL:
	case LF_CRAFT_ACTION_NOTIFY: {
		gboolean item;

		/* an item waits in a mailbox: the goods collect it */
		item = FALSE;
		(void)g_variant_lookup(body, "item", "b", &item);
		if (self->goods != NULL && (item || action == LF_CRAFT_ACTION_NOTIFY))
			lf_online_goods_check_mailbox(self->goods);
		break;
	}
	default:
		break;
	}
	g_signal_emit(self, signals[SIGNAL_REPLY], 0, request, (gint)action, (gint)status, body);
}

static void
on_message(
	LfOnlineClient *client,
	guint           opcode,
	GVariant       *payload,
	gpointer        user_data
){
	g_autoptr(GVariant) body = NULL;
	LfOnlineCrafting *self;
	guint64 request;
	guint32 action;
	guint32 status;

	(void)client;
	self = LF_ONLINE_CRAFTING(user_data);
	if (opcode != LF_ONLINE_OPCODE_CRAFT_REPLY)
		return;
	g_variant_get(payload, "(tuu@a{sv})", &request, &action, &status, &body);
	on_reply(self, request, action, status, body);
}

/* online: the journal and a resolve; offline: everything unanswered
 * becomes unresolved (the server may have carried it out) */
static void
on_client_state(
	LfOnlineClient *client,
	gint            state,
	gpointer        user_data
){
	LfOnlineCrafting *self;
	guint i;

	(void)client;
	self = LF_ONLINE_CRAFTING(user_data);
	if (state == LF_ONLINE_STATE_ONLINE) {
		journal_open(self);
		journal_write(self);
		resolve(self);
		return;
	}
	self->resolving = 0;
	for (i = 0; i < self->pending->len; i++) {
		Pending *pending = (Pending *)g_ptr_array_index(self->pending, i);

		pending->unresolved = TRUE;
		pending->request = 0;
	}
}

static void
lf_online_crafting_dispose(GObject *object)
{
	LfOnlineCrafting *self;

	self = LF_ONLINE_CRAFTING(object);
	if (self->client != NULL && self->message_handler != 0)
		g_signal_handler_disconnect(self->client, self->message_handler);
	if (self->client != NULL && self->state_handler != 0)
		g_signal_handler_disconnect(self->client, self->state_handler);
	self->message_handler = 0;
	self->state_handler = 0;
	if (self->pending != NULL && self->pending->len > 0)
		g_message("online crafting: %u material moves still unanswered stay in the journal",
		          self->pending->len);
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = NULL;
	if (self->goods != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->goods), (gpointer *)&self->goods);
	self->goods = NULL;
	g_clear_object(&self->client);
	G_OBJECT_CLASS(lf_online_crafting_parent_class)->dispose(object);
}

static void
lf_online_crafting_finalize(GObject *object)
{
	LfOnlineCrafting *self;

	self = LF_ONLINE_CRAFTING(object);
	g_ptr_array_unref(self->pending);
	g_clear_pointer(&self->state, g_variant_unref);
	g_clear_pointer(&self->board, g_variant_unref);
	g_clear_pointer(&self->writs, g_variant_unref);
	g_free(self->last_text);
	g_free(self->journal_dir);
	g_free(self->journal);
	G_OBJECT_CLASS(lf_online_crafting_parent_class)->finalize(object);
}

static void
lf_online_crafting_class_init(LfOnlineCraftingClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_online_crafting_dispose;
	object_class->finalize = lf_online_crafting_finalize;

	/* LfOnlineCrafting::reply (guint64 request, gint action, gint status, GVariant body) */
	signals[SIGNAL_REPLY] = g_signal_new("reply", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		0, NULL, NULL, NULL, G_TYPE_NONE, 4, G_TYPE_UINT64, G_TYPE_INT, G_TYPE_INT, G_TYPE_VARIANT);
}

static void
lf_online_crafting_init(LfOnlineCrafting *self)
{
	self->pending = g_ptr_array_new_with_free_func(pending_free);
	/* the wall clock: ids of an earlier run never repeat; offset by 2^56
	 * so they never meet the market's ids of the same client (also seeded
	 * from the wall clock a moment apart: a listener of both replies,
	 * like the tests, could take one for the other) */
	self->next_request = (guint64)g_get_real_time() + (G_GUINT64_CONSTANT(1) << 56);
}

LfOnlineCrafting *
lf_online_crafting_new(
	LfOnlineClient *client,
	LfSession      *session
){
	LfOnlineCrafting *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);
	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), NULL);

	self = (LfOnlineCrafting *)g_object_new(LF_TYPE_ONLINE_CRAFTING, NULL);
	self->client = (LfOnlineClient *)g_object_ref(client);
	self->session = session;
	if (session != NULL)
		g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->message_handler = g_signal_connect(client, "message", G_CALLBACK(on_message), self);
	self->state_handler = g_signal_connect(client, "state-changed", G_CALLBACK(on_client_state), self);
	return self;
}

LfSession *
lf_online_crafting_get_session(LfOnlineCrafting *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CRAFTING(self), NULL);
	return self->session;
}

LfOnlineClient *
lf_online_crafting_get_client(LfOnlineCrafting *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CRAFTING(self), NULL);
	return self->client;
}

void
lf_online_crafting_set_goods(
	LfOnlineCrafting *self,
	LfOnlineGoods    *goods
){
	g_return_if_fail(LF_IS_ONLINE_CRAFTING(self));
	g_return_if_fail(goods == NULL || LF_IS_ONLINE_GOODS(goods));

	if (self->goods == goods)
		return;
	if (self->goods != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->goods), (gpointer *)&self->goods);
	self->goods = goods;
	if (goods != NULL)
		g_object_add_weak_pointer(G_OBJECT(goods), (gpointer *)&self->goods);
}

void
lf_online_crafting_set_journal_dir(
	LfOnlineCrafting *self,
	const gchar      *dir
){
	g_return_if_fail(LF_IS_ONLINE_CRAFTING(self));

	g_free(self->journal_dir);
	self->journal_dir = g_strdup(dir);
	g_clear_pointer(&self->journal, g_free);
	if (dir != NULL && lf_online_client_get_state(self->client) == LF_ONLINE_STATE_ONLINE) {
		journal_open(self);
		journal_write(self);
		resolve(self);
	}
}

const gchar *
lf_online_crafting_get_journal_path(LfOnlineCrafting *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CRAFTING(self), NULL);
	return self->journal;
}

guint64
lf_online_crafting_request(
	LfOnlineCrafting *self,
	LfCraftAction     action,
	GVariant         *args
){
	g_autoptr(GVariant) owned = NULL;
	guint64 request;

	g_return_val_if_fail(LF_IS_ONLINE_CRAFTING(self), 0);

	owned = args != NULL ? g_variant_ref_sink(args)
	                     : g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0));
	if (action == LF_CRAFT_ACTION_NOTIFY || action > LF_CRAFT_ACTION_IMPORT ||
	    !g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT) ||
	    lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return 0;
	request = ++self->next_request;
	if (!lf_online_client_send(self->client, LF_ONLINE_OPCODE_CRAFT,
	                           g_variant_new("(tu@a{sv})", request, (guint32)action, owned)))
		return 0;
	return request;
}

guint64
lf_online_crafting_import(
	LfOnlineCrafting *self,
	LfProfessions    *professions
){
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_CRAFTING(self), 0);
	g_return_val_if_fail(LF_IS_PROFESSIONS(professions), 0);

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert_value(&args, "professions", lf_professions_save_state(professions));
	return lf_online_crafting_request(self, LF_CRAFT_ACTION_IMPORT, g_variant_dict_end(&args));
}

gchar *
lf_online_crafting_new_intent(void)
{
	return lf_online_market_new_intent();
}

/* a material move: journalled before it is sent */
static guint64
send_move(
	LfOnlineCrafting *self,
	LfCraftAction     action,
	const gchar      *material,
	LfItemTier        tier,
	gint64            count
){
	GVariantDict args;
	Pending *pending;
	guint64 request;

	pending = g_new0(Pending, 1);
	pending->action = action;
	pending->intent = lf_online_crafting_new_intent();
	pending->material = g_strdup(material);
	pending->tier = tier;
	pending->count = count;
	g_ptr_array_add(self->pending, pending);
	journal_write(self);
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "material", "s", material);
	g_variant_dict_insert(&args, "tier", "s", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier));
	g_variant_dict_insert(&args, "count", "x", count);
	g_variant_dict_insert(&args, "intent", "s", pending->intent);
	request = lf_online_crafting_request(self, action, g_variant_dict_end(&args));
	if (request == 0) {
		pending_remove(self, pending);
		return 0;
	}
	pending->request = request;
	return request;
}

guint64
lf_online_crafting_deposit(
	LfOnlineCrafting  *self,
	const gchar       *material,
	LfItemTier         tier,
	gint64             count,
	GError           **error
){
	LfMaterialsBag *bag;
	guint64 request;

	g_return_val_if_fail(LF_IS_ONLINE_CRAFTING(self), 0);
	g_return_val_if_fail(material != NULL, 0);

	bag = bag_of(self);
	if (bag == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "there is no materials bag");
		return 0;
	}
	if (count <= 0 || tier <= LF_ITEM_TIER_NONE || tier > LF_ITEM_TIER_LEGENDARY ||
	    lf_materials_bag_get_count(bag, material, tier) < count) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the bag holds %d %s of that tier",
		            lf_materials_bag_get_count(bag, material, tier), material);
		return 0;
	}
	if (lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "not online");
		return 0;
	}
	/* out of the bag before it is sent: a refusal puts it back */
	lf_materials_bag_add(bag, material, tier, -(gint)count);
	request = send_move(self, LF_CRAFT_ACTION_DEPOSIT, material, tier, count);
	if (request == 0) {
		lf_materials_bag_add(bag, material, tier, (gint)count);
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "the request could not be sent");
	}
	return request;
}

guint64
lf_online_crafting_withdraw(
	LfOnlineCrafting *self,
	const gchar      *material,
	LfItemTier        tier,
	gint64            count
){
	g_return_val_if_fail(LF_IS_ONLINE_CRAFTING(self), 0);
	g_return_val_if_fail(material != NULL, 0);

	if (count <= 0 || tier <= LF_ITEM_TIER_NONE || tier > LF_ITEM_TIER_LEGENDARY || bag_of(self) == NULL)
		return 0;
	return send_move(self, LF_CRAFT_ACTION_WITHDRAW, material, tier, count);
}

guint64
lf_online_crafting_simple(
	LfOnlineCrafting *self,
	LfCraftAction     action,
	const gchar      *key,
	const gchar      *value,
	gint              grade
){
	g_autofree gchar *intent = NULL;
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_CRAFTING(self), 0);

	if (action == LF_CRAFT_ACTION_DEPOSIT || action == LF_CRAFT_ACTION_WITHDRAW)
		return 0;
	g_variant_dict_init(&args, NULL);
	if (key != NULL && value != NULL)
		g_variant_dict_insert(&args, key, "s", value);
	switch (action) {
	case LF_CRAFT_ACTION_CRAFT:
	case LF_CRAFT_ACTION_FULFIL:
	case LF_CRAFT_ACTION_WRIT:
		g_variant_dict_insert(&args, "grade", "u", (guint32)CLAMP(grade, 0, LF_TIMING_GRADE_PERFECT));
		/* these carry an intent too */
		G_GNUC_FALLTHROUGH;
	case LF_CRAFT_ACTION_TRAIN:
	case LF_CRAFT_ACTION_LEARN_RECIPE:
	case LF_CRAFT_ACTION_GATHER:
	case LF_CRAFT_ACTION_POST:
		intent = lf_online_crafting_new_intent();
		g_variant_dict_insert(&args, "intent", "s", intent);
		break;
	default:
		break;
	}
	return lf_online_crafting_request(self, action, g_variant_dict_end(&args));
}

guint64
lf_online_crafting_post(
	LfOnlineCrafting *self,
	const gchar      *recipe,
	gint64            fee,
	guint             hours,
	const gchar      *crafter,
	const gchar      *note
){
	g_autofree gchar *intent = NULL;
	GVariantDict args;

	g_return_val_if_fail(LF_IS_ONLINE_CRAFTING(self), 0);
	g_return_val_if_fail(recipe != NULL, 0);

	intent = lf_online_crafting_new_intent();
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "recipe", "s", recipe);
	g_variant_dict_insert(&args, "fee", "x", fee);
	g_variant_dict_insert(&args, "hours", "u", (guint32)hours);
	if (crafter != NULL && crafter[0] != '\0')
		g_variant_dict_insert(&args, "crafter", "s", crafter);
	if (note != NULL && note[0] != '\0')
		g_variant_dict_insert(&args, "note", "s", note);
	g_variant_dict_insert(&args, "intent", "s", intent);
	return lf_online_crafting_request(self, LF_CRAFT_ACTION_POST, g_variant_dict_end(&args));
}

guint
lf_online_crafting_get_pending_count(LfOnlineCrafting *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CRAFTING(self), 0);
	return self->pending->len;
}

GVariant *
lf_online_crafting_get_state(LfOnlineCrafting *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CRAFTING(self), NULL);
	return self->state;
}

GVariant *
lf_online_crafting_get_board(LfOnlineCrafting *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CRAFTING(self), NULL);
	return self->board;
}

GVariant *
lf_online_crafting_get_writs(LfOnlineCrafting *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CRAFTING(self), NULL);
	return self->writs;
}

const gchar *
lf_online_crafting_get_last_text(LfOnlineCrafting *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CRAFTING(self), NULL);
	return self->last_text;
}

gboolean
lf_online_crafting_gather_handler(
	LfProfessions *professions,
	const gchar   *node,
	gpointer       user_data
){
	LfOnlineCrafting *self;

	g_autofree gchar *intent = NULL;
	GVariantDict args;
	gfloat at[3];

	self = LF_ONLINE_CRAFTING(user_data);
	if (lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	intent = lf_online_crafting_new_intent();
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "node", "s", node);
	g_variant_dict_insert(&args, "intent", "s", intent);
	/* G1 (M18): skinning a realm body names it: the realm checks the beast */
	{
		LfContainer *body;
		const guint64 *entity;

		body = lf_professions_get_skinning_container(professions);
		entity = body != NULL ? (const guint64 *)g_object_get_data(G_OBJECT(body), LF_WORLD_BODY_ENTITY_KEY)
		                      : NULL;
		if (entity != NULL)
			g_variant_dict_insert(&args, "body", "t", *entity);
	}
	/* a placed node: where it stands from the player's feet, so the realm
	 * can find the spot in its own frame (docs/online/crafting.org) */
	if (lf_professions_get_gathering_position(professions, at) && self->session != NULL &&
	    lf_session_get_player(self->session) != NULL) {
		gfloat feet[3];

		lf_session_get_player_position(self->session, feet);
		g_variant_dict_insert(&args, "offset", "(ddd)", (gdouble)(at[0] - feet[0]),
		                      (gdouble)(at[1] - feet[1]), (gdouble)(at[2] - feet[2]));
	}
	return lf_online_crafting_request(self, LF_CRAFT_ACTION_GATHER, g_variant_dict_end(&args)) != 0;
}

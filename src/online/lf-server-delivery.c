/*
 * lf-server-delivery.c - market deliveries, the delivery queue interface
 * and the store-backed mailbox
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.1.  A mailbox record ("librefall/mailbox/<account>",
 * kind mailbox, format 4) holds one section, "mailbox" v1:
 *   next     t       the next entry id
 *   entries  aa{sv}  lf_server_delivery_to_variant(entry, TRUE), oldest
 *                    first
 * Every change writes the record at once (the store's revision check
 * keeps two writers apart), so an entry exists durably before the
 * player is told about it.
 */

#include "librefall.h"

/* ------------------------------------------------------------------ */
/* LfServerDelivery                                                   */

struct _LfServerDelivery {
	gint                  ref_count;
	guint64               id;
	LfMarketDeliveryKind  kind;
	LfMarketItem         *item;
	gint64                coins;
	gchar                *from;
	gchar                *house;
	gchar                *note;
	gint64                created;
	guint64               trade;
};

G_DEFINE_BOXED_TYPE(LfServerDelivery, lf_server_delivery, lf_server_delivery_ref,
                    lf_server_delivery_unref)

LfServerDelivery *
lf_server_delivery_new(
	LfMarketDeliveryKind  kind,
	LfMarketItem         *item,
	gint64                coins,
	const gchar          *from,
	const gchar          *house,
	const gchar          *note
){
	LfServerDelivery *self;

	self = g_new0(LfServerDelivery, 1);
	self->ref_count = 1;
	self->kind = kind;
	self->item = item != NULL ? lf_market_item_ref(item) : NULL;
	self->coins = coins;
	self->from = g_strdup(from != NULL ? from : "");
	self->house = g_strdup(house != NULL ? house : "");
	self->note = g_strdup(note != NULL ? note : "");
	self->created = g_get_real_time() / G_USEC_PER_SEC;
	return self;
}

LfServerDelivery *
lf_server_delivery_new_from_variant(
	GVariant  *record,
	GError   **error
){
	g_autoptr(GVariant) item_record = NULL;
	g_autoptr(LfMarketItem) item = NULL;
	LfServerDelivery *self;
	guint64 id;
	guint32 kind;
	gint64 coins;
	gint64 created;
	guint64 trade;
	const gchar *from;
	const gchar *house;
	const gchar *note;

	if (record == NULL || !g_variant_is_of_type(record, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(record, "id", "t", &id) ||
	    !g_variant_lookup(record, "kind", "u", &kind) || kind > LF_MARKET_DELIVERY_ORDER_CLOSED ||
	    !g_variant_lookup(record, "coins", "x", &coins) ||
	    !g_variant_lookup(record, "from", "&s", &from) ||
	    !g_variant_lookup(record, "house", "&s", &house) ||
	    !g_variant_lookup(record, "note", "&s", &note) ||
	    !g_variant_lookup(record, "created", "x", &created) ||
	    !g_variant_lookup(record, "trade", "t", &trade)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "delivery: a field is missing");
		return NULL;
	}
	item_record = g_variant_lookup_value(record, "item", G_VARIANT_TYPE_VARDICT);
	if (item_record != NULL) {
		item = lf_market_item_new_from_variant(item_record, error);
		if (item == NULL)
			return NULL;
	}
	self = lf_server_delivery_new((LfMarketDeliveryKind)kind, item, coins, from, house, note);
	self->id = id;
	self->created = created;
	self->trade = trade;
	return self;
}

LfServerDelivery *
lf_server_delivery_ref(LfServerDelivery *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_server_delivery_unref(LfServerDelivery *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_clear_pointer(&self->item, lf_market_item_unref);
	g_free(self->from);
	g_free(self->house);
	g_free(self->note);
	g_free(self);
}

GVariant *
lf_server_delivery_to_variant(
	LfServerDelivery *self,
	gboolean          with_state
){
	GVariantDict dict;

	g_return_val_if_fail(self != NULL, NULL);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "id", "t", self->id);
	g_variant_dict_insert(&dict, "kind", "u", (guint32)self->kind);
	g_variant_dict_insert(&dict, "coins", "x", self->coins);
	g_variant_dict_insert(&dict, "from", "s", self->from);
	g_variant_dict_insert(&dict, "house", "s", self->house);
	g_variant_dict_insert(&dict, "note", "s", self->note);
	g_variant_dict_insert(&dict, "created", "x", self->created);
	g_variant_dict_insert(&dict, "trade", "t", self->trade);
	g_variant_dict_insert(&dict, "name", "s",
	                      self->item != NULL ? lf_market_item_get_name(self->item) : "");
	/* a listing names the market item (a collect's resolution needs it);
	 * the stored form has it inside "item" */
	if (!with_state)
		g_variant_dict_insert(&dict, "item-id", "s",
		                      self->item != NULL && lf_market_item_get_id(self->item) != NULL
		                      ? lf_market_item_get_id(self->item) : "");
	if (self->item != NULL && with_state)
		g_variant_dict_insert_value(&dict, "item", lf_market_item_to_variant(self->item));
	return g_variant_dict_end(&dict);
}

guint64
lf_server_delivery_get_id(LfServerDelivery *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->id;
}

void
lf_server_delivery_set_id(
	LfServerDelivery *self,
	guint64           id
){
	g_return_if_fail(self != NULL);
	self->id = id;
}

LfMarketDeliveryKind
lf_server_delivery_get_kind(LfServerDelivery *self)
{
	g_return_val_if_fail(self != NULL, LF_MARKET_DELIVERY_RETURNED);
	return self->kind;
}

void
lf_server_delivery_set_kind(
	LfServerDelivery     *self,
	LfMarketDeliveryKind  kind
){
	g_return_if_fail(self != NULL);
	self->kind = kind;
}

LfMarketItem *
lf_server_delivery_get_item(LfServerDelivery *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->item;
}

gint64
lf_server_delivery_get_coins(LfServerDelivery *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->coins;
}

guint64
lf_server_delivery_get_trade(LfServerDelivery *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->trade;
}

void
lf_server_delivery_set_trade(
	LfServerDelivery *self,
	guint64           trade
){
	g_return_if_fail(self != NULL);
	self->trade = trade;
}

gint64
lf_server_delivery_get_created(LfServerDelivery *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->created;
}

void
lf_server_delivery_set_created(
	LfServerDelivery *self,
	gint64            created
){
	g_return_if_fail(self != NULL);
	self->created = created;
}

gboolean
lf_server_delivery_is_collectable(LfServerDelivery *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->kind != LF_MARKET_DELIVERY_ESCROW;
}

/* ------------------------------------------------------------------ */
/* LfServerDeliveryQueue                                              */

G_DEFINE_INTERFACE(LfServerDeliveryQueue, lf_server_delivery_queue, G_TYPE_OBJECT)

static void
lf_server_delivery_queue_default_init(LfServerDeliveryQueueInterface *iface)
{
	(void)iface;
}

guint64
lf_server_delivery_queue_deliver(
	LfServerDeliveryQueue  *self,
	const gchar            *account,
	LfServerDelivery       *delivery,
	GError                **error
){
	g_return_val_if_fail(LF_IS_SERVER_DELIVERY_QUEUE(self), 0);
	g_return_val_if_fail(account != NULL && delivery != NULL, 0);
	return LF_SERVER_DELIVERY_QUEUE_GET_IFACE(self)->deliver(self, account, delivery, error);
}

GPtrArray *
lf_server_delivery_queue_list(
	LfServerDeliveryQueue  *self,
	const gchar            *account,
	GError                **error
){
	g_return_val_if_fail(LF_IS_SERVER_DELIVERY_QUEUE(self), NULL);
	g_return_val_if_fail(account != NULL, NULL);
	return LF_SERVER_DELIVERY_QUEUE_GET_IFACE(self)->list(self, account, error);
}

LfServerDelivery *
lf_server_delivery_queue_take(
	LfServerDeliveryQueue  *self,
	const gchar            *account,
	guint64                 id,
	GError                **error
){
	g_return_val_if_fail(LF_IS_SERVER_DELIVERY_QUEUE(self), NULL);
	g_return_val_if_fail(account != NULL, NULL);
	return LF_SERVER_DELIVERY_QUEUE_GET_IFACE(self)->take(self, account, id, error);
}

gboolean
lf_server_delivery_queue_update(
	LfServerDeliveryQueue  *self,
	const gchar            *account,
	LfServerDelivery       *delivery,
	GError                **error
){
	g_return_val_if_fail(LF_IS_SERVER_DELIVERY_QUEUE(self), FALSE);
	g_return_val_if_fail(account != NULL && delivery != NULL, FALSE);
	return LF_SERVER_DELIVERY_QUEUE_GET_IFACE(self)->update(self, account, delivery, error);
}

/* ------------------------------------------------------------------ */
/* LfServerMailbox                                                    */

typedef struct {
	guint64    next;
	GPtrArray *entries;   /* LfServerDelivery*, oldest first */
} Box;

struct _LfServerMailbox {
	GObject        parent_instance;
	LfServerStore *store;
	GHashTable    *boxes;   /* account -> Box* (loaded on first use) */
};

static void lf_server_mailbox_queue_init(LfServerDeliveryQueueInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfServerMailbox, lf_server_mailbox, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_SERVER_DELIVERY_QUEUE, lf_server_mailbox_queue_init))

static void
box_free(gpointer data)
{
	Box *box;

	box = (Box *)data;
	g_ptr_array_unref(box->entries);
	g_free(box);
}

/* the account's box, read from the store the first time */
static Box *
get_box(
	LfServerMailbox  *self,
	const gchar      *account,
	GError          **error
){
	g_autoptr(GVariant) sections = NULL;
	g_autoptr(GVariant) mailbox = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autoptr(GError) local = NULL;
	Box *box;

	box = (Box *)g_hash_table_lookup(self->boxes, account);
	if (box != NULL)
		return box;
	if (!lf_online_account_is_valid(account)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "mailbox: bad account");
		return NULL;
	}
	box = g_new0(Box, 1);
	box->next = 1;
	box->entries = g_ptr_array_new_with_free_func((GDestroyNotify)lf_server_delivery_unref);
	sections = lf_server_store_load_record(self->store, LF_SERVER_RECORD_DELIVERIES, account, &local);
	if (sections == NULL && !g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND)) {
		g_propagate_error(error, g_steal_pointer(&local));
		box_free(box);
		return NULL;
	}
	if (sections != NULL)
		mailbox = g_variant_lookup_value(sections, "mailbox", G_VARIANT_TYPE_VARDICT);
	if (mailbox != NULL) {
		GVariantIter iter;
		GVariant *record;

		(void)g_variant_lookup(mailbox, "next", "t", &box->next);
		entries = g_variant_lookup_value(mailbox, "entries", G_VARIANT_TYPE("aa{sv}"));
		if (entries != NULL) {
			g_variant_iter_init(&iter, entries);
			while ((record = g_variant_iter_next_value(&iter)) != NULL) {
				LfServerDelivery *entry;

				entry = lf_server_delivery_new_from_variant(record, error);
				g_variant_unref(record);
				if (entry == NULL) {
					/* a damaged mailbox is never half-read and then overwritten */
					box_free(box);
					return NULL;
				}
				g_ptr_array_add(box->entries, entry);
				if (lf_server_delivery_get_id(entry) >= box->next)
					box->next = lf_server_delivery_get_id(entry) + 1;
			}
		}
	}
	g_hash_table_replace(self->boxes, g_strdup(account), box);
	return box;
}

static gboolean
write_box(
	LfServerMailbox  *self,
	const gchar      *account,
	Box              *box,
	GError          **error
){
	GVariantBuilder entries;
	GVariantDict mailbox;
	GVariantDict sections;
	guint i;

	g_variant_builder_init(&entries, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < box->entries->len; i++)
		g_variant_builder_add_value(&entries, lf_server_delivery_to_variant(
			(LfServerDelivery *)g_ptr_array_index(box->entries, i), TRUE));
	g_variant_dict_init(&mailbox, NULL);
	g_variant_dict_insert(&mailbox, "next", "t", box->next);
	g_variant_dict_insert_value(&mailbox, "entries", g_variant_builder_end(&entries));
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_insert_value(&sections, "mailbox", g_variant_dict_end(&mailbox));
	return lf_server_store_save_record(self->store, LF_SERVER_RECORD_DELIVERIES, account,
	                                     g_variant_dict_end(&sections), error);
}

static guint64
mailbox_deliver(
	LfServerDeliveryQueue  *queue,
	const gchar            *account,
	LfServerDelivery       *delivery,
	GError                **error
){
	LfServerMailbox *self;
	Box *box;
	guint64 id;

	self = LF_SERVER_MAILBOX(queue);
	box = get_box(self, account, error);
	if (box == NULL)
		return 0;
	if (box->entries->len >= LF_SERVER_MAILBOX_MAX_ENTRIES) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "mailbox of %s is full", account);
		return 0;
	}
	id = box->next++;
	lf_server_delivery_set_id(delivery, id);
	g_ptr_array_add(box->entries, lf_server_delivery_ref(delivery));
	if (!write_box(self, account, box, error)) {
		/* not written: not delivered */
		g_ptr_array_remove_index(box->entries, box->entries->len - 1);
		box->next--;
		lf_server_delivery_set_id(delivery, 0);
		return 0;
	}
	return id;
}

static GPtrArray *
mailbox_list(
	LfServerDeliveryQueue  *queue,
	const gchar            *account,
	GError                **error
){
	Box *box;
	GPtrArray *list;
	guint i;

	box = get_box(LF_SERVER_MAILBOX(queue), account, error);
	if (box == NULL)
		return NULL;
	list = g_ptr_array_new_with_free_func((GDestroyNotify)lf_server_delivery_unref);
	for (i = 0; i < box->entries->len; i++)
		g_ptr_array_add(list, lf_server_delivery_ref(
			(LfServerDelivery *)g_ptr_array_index(box->entries, i)));
	return list;
}

static gint
find_entry(
	Box     *box,
	guint64  id
){
	guint i;

	for (i = 0; i < box->entries->len; i++) {
		if (lf_server_delivery_get_id((LfServerDelivery *)g_ptr_array_index(box->entries, i)) == id)
			return (gint)i;
	}
	return -1;
}

static LfServerDelivery *
mailbox_take(
	LfServerDeliveryQueue  *queue,
	const gchar            *account,
	guint64                 id,
	GError                **error
){
	LfServerMailbox *self;
	LfServerDelivery *entry;
	Box *box;
	gint index;

	self = LF_SERVER_MAILBOX(queue);
	box = get_box(self, account, error);
	if (box == NULL)
		return NULL;
	index = find_entry(box, id);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "mailbox: no entry %" G_GUINT64_FORMAT, id);
		return NULL;
	}
	entry = (LfServerDelivery *)g_ptr_array_steal_index(box->entries, (guint)index);
	if (!write_box(self, account, box, error)) {
		g_ptr_array_insert(box->entries, index, entry);
		return NULL;
	}
	return entry;
}

static gboolean
mailbox_update(
	LfServerDeliveryQueue  *queue,
	const gchar            *account,
	LfServerDelivery       *delivery,
	GError                **error
){
	LfServerMailbox *self;
	Box *box;
	gint index;

	self = LF_SERVER_MAILBOX(queue);
	box = get_box(self, account, error);
	if (box == NULL)
		return FALSE;
	index = find_entry(box, lf_server_delivery_get_id(delivery));
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "mailbox: no such entry");
		return FALSE;
	}
	if (g_ptr_array_index(box->entries, (guint)index) != (gpointer)delivery) {
		lf_server_delivery_unref((LfServerDelivery *)g_ptr_array_index(box->entries, (guint)index));
		g_ptr_array_index(box->entries, (guint)index) = lf_server_delivery_ref(delivery);
	}
	return write_box(self, account, box, error);
}

static void
lf_server_mailbox_queue_init(LfServerDeliveryQueueInterface *iface)
{
	iface->deliver = mailbox_deliver;
	iface->list = mailbox_list;
	iface->take = mailbox_take;
	iface->update = mailbox_update;
}

static void
lf_server_mailbox_finalize(GObject *object)
{
	LfServerMailbox *self;

	self = LF_SERVER_MAILBOX(object);
	g_clear_pointer(&self->boxes, g_hash_table_unref);
	g_clear_object(&self->store);
	G_OBJECT_CLASS(lf_server_mailbox_parent_class)->finalize(object);
}

static void
lf_server_mailbox_class_init(LfServerMailboxClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_server_mailbox_finalize;
}

static void
lf_server_mailbox_init(LfServerMailbox *self)
{
	self->boxes = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, box_free);
}

LfServerMailbox *
lf_server_mailbox_new(LfServerStore *store)
{
	LfServerMailbox *self;

	g_return_val_if_fail(LF_IS_SERVER_STORE(store), NULL);

	self = (LfServerMailbox *)g_object_new(LF_TYPE_SERVER_MAILBOX, NULL);
	self->store = (LfServerStore *)g_object_ref(store);
	return self;
}

guint
lf_server_mailbox_count(
	LfServerMailbox *self,
	const gchar     *account
){
	Box *box;

	g_return_val_if_fail(LF_IS_SERVER_MAILBOX(self), 0);

	box = get_box(self, account, NULL);
	return box != NULL ? box->entries->len : 0;
}

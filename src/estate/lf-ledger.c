/*
 * lf-ledger.c - the player's accounts of properties, businesses and investments
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.5.  A bounded list of entries plus running totals per
 * account (the totals survive the oldest entries being dropped).  See
 * docs/economy/estate.org.
 */

#include "librefall.h"
#include "estate/lf-estate-private.h"

#include <string.h>

#define ENTRY_TYPE "a(uuiusi)"

G_DEFINE_ENUM_TYPE(LfLedgerAccount, lf_ledger_account,
	G_DEFINE_ENUM_VALUE(LF_LEDGER_ACCOUNT_ESTATE, "estate"),
	G_DEFINE_ENUM_VALUE(LF_LEDGER_ACCOUNT_BUSINESS, "business"),
	G_DEFINE_ENUM_VALUE(LF_LEDGER_ACCOUNT_INVEST, "invest"))

G_DEFINE_BOXED_TYPE(LfLedgerEntry, lf_ledger_entry, lf_ledger_entry_ref, lf_ledger_entry_unref)

#define N_ACCOUNTS (3)

struct _LfLedger {
	GObject     parent_instance;

	GPtrArray  *entries;              /* LfLedgerEntry *, owned, oldest first */
	guint       next_id;
	gint64      totals[N_ACCOUNTS];
};

enum {
	SIGNAL_RECORDED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfLedger, lf_ledger, G_TYPE_OBJECT)

/* --- the boxed entry --- */

static LfLedgerEntry *
entry_new(
	guint            id,
	guint32          minute,
	LfLedgerAccount  account,
	guint            source,
	const gchar     *what,
	gint             amount
){
	LfLedgerEntry *entry;

	entry = g_new0(LfLedgerEntry, 1);
	entry->ref_count = 1;
	entry->id = id;
	entry->minute = minute;
	entry->account = account;
	entry->source = source;
	entry->what = g_strdup(what != NULL ? what : "");
	entry->amount = amount;
	return entry;
}

LfLedgerEntry *
lf_ledger_entry_ref(LfLedgerEntry *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_ledger_entry_unref(LfLedgerEntry *self)
{
	if (self == NULL)
		return;
	if (g_atomic_int_dec_and_test(&self->ref_count)) {
		g_free(self->what);
		g_free(self);
	}
}

/* --- the object --- */

static void
lf_ledger_finalize(GObject *object)
{
	LfLedger *self;

	self = LF_LEDGER(object);
	g_ptr_array_unref(self->entries);
	G_OBJECT_CLASS(lf_ledger_parent_class)->finalize(object);
}

static void
lf_ledger_class_init(LfLedgerClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_ledger_finalize;

	/* LfLedger::recorded (documented in the header) */
	signals[SIGNAL_RECORDED] = g_signal_new("recorded", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                        NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_LEDGER_ENTRY);
}

static void
lf_ledger_init(LfLedger *self)
{
	self->entries = g_ptr_array_new_with_free_func((GDestroyNotify)lf_ledger_entry_unref);
	self->next_id = 1;
}

LfLedger *
lf_ledger_new(void)
{
	return (LfLedger *)g_object_new(LF_TYPE_LEDGER, NULL);
}

/* the entries kept */
static guint
ledger_max(void)
{
	return (guint)CLAMP(lf_estate_market_table_int("ledger-max", 2000), 16, 100000);
}

guint
lf_ledger_record(
	LfLedger         *self,
	guint32           minute,
	LfLedgerAccount   account,
	guint             source,
	const gchar      *what,
	gint              amount
){
	LfLedgerEntry *entry;

	g_return_val_if_fail(LF_IS_LEDGER(self), 0);
	g_return_val_if_fail((guint)account < N_ACCOUNTS, 0);

	entry = entry_new(self->next_id++, minute, account, source, what, amount);
	g_ptr_array_add(self->entries, entry);
	self->totals[account] += amount;
	/* the oldest go; the totals keep them */
	while (self->entries->len > ledger_max())
		g_ptr_array_remove_index(self->entries, 0);
	g_signal_emit(self, signals[SIGNAL_RECORDED], 0, entry);
	return entry->id;
}

GPtrArray *
lf_ledger_get_entries(LfLedger *self)
{
	g_return_val_if_fail(LF_IS_LEDGER(self), NULL);
	return self->entries;
}

GPtrArray *
lf_ledger_get_entries_for(
	LfLedger        *self,
	LfLedgerAccount  account,
	guint            source
){
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_LEDGER(self), NULL);

	out = g_ptr_array_new();
	for (i = self->entries->len; i > 0; i--) {
		LfLedgerEntry *entry;

		entry = (LfLedgerEntry *)g_ptr_array_index(self->entries, i - 1);
		if (entry->account == account && (source == 0 || entry->source == source))
			g_ptr_array_add(out, entry);
	}
	return out;
}

gint64
lf_ledger_sum(
	LfLedger        *self,
	LfLedgerAccount  account,
	guint            source,
	guint32          since
){
	gint64 sum;
	guint i;

	g_return_val_if_fail(LF_IS_LEDGER(self), 0);

	sum = 0;
	for (i = 0; i < self->entries->len; i++) {
		LfLedgerEntry *entry;

		entry = (LfLedgerEntry *)g_ptr_array_index(self->entries, i);
		if (entry->account == account && (source == 0 || entry->source == source) && entry->minute >= since)
			sum += entry->amount;
	}
	return sum;
}

gint64
lf_ledger_get_total(
	LfLedger        *self,
	LfLedgerAccount  account
){
	g_return_val_if_fail(LF_IS_LEDGER(self), 0);
	g_return_val_if_fail((guint)account < N_ACCOUNTS, 0);
	return self->totals[account];
}

void
lf_ledger_clear(LfLedger *self)
{
	g_return_if_fail(LF_IS_LEDGER(self));

	g_ptr_array_set_size(self->entries, 0);
	memset(self->totals, 0, sizeof(self->totals));
	self->next_id = 1;
}

/* --- state --- */

GVariant *
lf_ledger_save_state(LfLedger *self)
{
	GVariantBuilder state;
	GVariantBuilder entries;
	GVariantBuilder totals;
	guint i;

	g_return_val_if_fail(LF_IS_LEDGER(self), NULL);

	g_variant_builder_init(&entries, G_VARIANT_TYPE(ENTRY_TYPE));
	for (i = 0; i < self->entries->len; i++) {
		LfLedgerEntry *e;

		e = (LfLedgerEntry *)g_ptr_array_index(self->entries, i);
		g_variant_builder_add(&entries, "(uuiusi)", e->id, e->minute, (gint32)e->account, e->source, e->what,
		                      (gint32)e->amount);
	}
	g_variant_builder_init(&totals, G_VARIANT_TYPE("ax"));
	for (i = 0; i < N_ACCOUNTS; i++)
		g_variant_builder_add(&totals, "x", self->totals[i]);
	g_variant_builder_init(&state, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&state, "{sv}", "next-id", g_variant_new_uint32(self->next_id));
	g_variant_builder_add(&state, "{sv}", "totals", g_variant_builder_end(&totals));
	g_variant_builder_add(&state, "{sv}", "entries", g_variant_builder_end(&entries));
	return g_variant_ref_sink(g_variant_builder_end(&state));
}

gboolean
lf_ledger_restore_state(
	LfLedger  *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GVariant) totals = NULL;
	g_autoptr(GPtrArray) entries = NULL;
	GVariantIter iter;
	gint64 sums[N_ACCOUNTS];
	guint next_id;
	guint id;
	guint32 minute;
	gint32 account;
	guint source;
	const gchar *what;
	gint32 amount;
	gsize i;

	g_return_val_if_fail(LF_IS_LEDGER(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ledger: not an a{sv}");
		return FALSE;
	}
	list = g_variant_lookup_value(state, "entries", G_VARIANT_TYPE(ENTRY_TYPE));
	totals = g_variant_lookup_value(state, "totals", G_VARIANT_TYPE("ax"));
	if (list == NULL || totals == NULL || g_variant_n_children(totals) != N_ACCOUNTS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ledger: no %s \"entries\" or ax \"totals\"",
		            ENTRY_TYPE);
		return FALSE;
	}
	if (!g_variant_lookup(state, "next-id", "u", &next_id))
		next_id = 1;
	for (i = 0; i < N_ACCOUNTS; i++)
		g_variant_get_child(totals, i, "x", &sums[i]);

	entries = g_ptr_array_new_with_free_func((GDestroyNotify)lf_ledger_entry_unref);
	g_variant_iter_init(&iter, list);
	while (g_variant_iter_next(&iter, "(uuiu&si)", &id, &minute, &account, &source, &what, &amount)) {
		if (id == 0 || account < 0 || account >= N_ACCOUNTS) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "ledger: entry %u is not valid", id);
			return FALSE;
		}
		g_ptr_array_add(entries, entry_new(id, minute, (LfLedgerAccount)account, source, what, amount));
		next_id = MAX(next_id, id + 1);
	}

	g_ptr_array_unref(self->entries);
	self->entries = g_steal_pointer(&entries);
	self->next_id = next_id;
	memcpy(self->totals, sums, sizeof(sums));
	return TRUE;
}

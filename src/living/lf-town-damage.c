/*
 * lf-town-damage.c - the raids' damage to towns
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 gaps (U13.11).  A plundered town keeps the buildings its raiders
 * wrecked (their doors stay shut until they are repaired) and the
 * townspeople they killed (the streets stay emptier).  The town mends
 * itself, a building every few game days; the player may pay for the
 * repairs sooner (lf_living_repair_town()).  This file is the bookkeeping:
 * a table of town name to record, its ageing and its save format.  The
 * living world (lf-living.c) picks which buildings fall.  See
 * docs/living/roads.org.
 */

#include "librefall.h"
#include "living/lf-town-damage-private.h"

#include <string.h>

/* what a town lost, until it is mended */
typedef struct {
	GArray   *wrecked;      /* gint: building keys, oldest first */
	guint     casualties;
	guint64   due;          /* world second of the next repair */
} Record;

struct _LfTownDamageBook {
	GHashTable *towns;      /* gchar * (folded name) -> Record * */
};

static void
record_free(gpointer data)
{
	Record *record;

	record = (Record *)data;
	g_array_unref(record->wrecked);
	g_free(record);
}

static gchar *
fold(const gchar *town)
{
	return g_utf8_strdown(town != NULL ? town : "", -1);
}

static Record *
record_find(
	LfTownDamageBook *self,
	const gchar      *town
){
	g_autofree gchar *key = NULL;

	key = fold(town);
	return (Record *)g_hash_table_lookup(self->towns, key);
}

LfTownDamageBook *
lf_town_damage_book_new(void)
{
	LfTownDamageBook *self;

	self = g_new0(LfTownDamageBook, 1);
	self->towns = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, record_free);
	return self;
}

void
lf_town_damage_book_free(LfTownDamageBook *self)
{
	if (self == NULL)
		return;
	g_hash_table_unref(self->towns);
	g_free(self);
}

void
lf_town_damage_book_clear(LfTownDamageBook *self)
{
	g_return_if_fail(self != NULL);
	g_hash_table_remove_all(self->towns);
}

guint
lf_town_damage_book_add(
	LfTownDamageBook *self,
	const gchar      *town,
	const gint       *keys,
	guint             n,
	guint             casualties,
	guint64           due
){
	Record *record;
	guint added;
	guint i;
	guint j;

	g_return_val_if_fail(self != NULL && town != NULL, 0);

	record = record_find(self, town);
	if (record == NULL) {
		record = g_new0(Record, 1);
		record->wrecked = g_array_new(FALSE, FALSE, sizeof(gint));
		record->due = due;
		g_hash_table_insert(self->towns, fold(town), record);
	}
	added = 0;
	for (i = 0; i < n; i++) {
		gboolean known;

		known = FALSE;
		for (j = 0; j < record->wrecked->len; j++)
			if (g_array_index(record->wrecked, gint, j) == keys[i])
				known = TRUE;
		if (!known) {
			g_array_append_val(record->wrecked, keys[i]);
			added++;
		}
	}
	record->casualties += casualties;
	/* a new raid on a mending town starts the repair clock again */
	record->due = MAX(record->due, due);
	return added;
}

gboolean
lf_town_damage_book_is_wrecked(
	LfTownDamageBook *self,
	const gchar      *town,
	gint              key
){
	Record *record;
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);

	record = record_find(self, town);
	for (i = 0; record != NULL && i < record->wrecked->len; i++)
		if (g_array_index(record->wrecked, gint, i) == key)
			return TRUE;
	return FALSE;
}

guint
lf_town_damage_book_get_wrecked_count(
	LfTownDamageBook *self,
	const gchar      *town
){
	Record *record;

	g_return_val_if_fail(self != NULL, 0);
	record = record_find(self, town);
	return record != NULL ? record->wrecked->len : 0u;
}

GArray *
lf_town_damage_book_get_wrecked(
	LfTownDamageBook *self,
	const gchar      *town
){
	Record *record;
	GArray *copy;

	g_return_val_if_fail(self != NULL, NULL);
	record = record_find(self, town);
	if (record == NULL || record->wrecked->len == 0)
		return NULL;
	copy = g_array_new(FALSE, FALSE, sizeof(gint));
	g_array_append_vals(copy, record->wrecked->data, record->wrecked->len);
	return copy;
}

guint
lf_town_damage_book_get_casualties(
	LfTownDamageBook *self,
	const gchar      *town
){
	Record *record;

	g_return_val_if_fail(self != NULL, 0);
	record = record_find(self, town);
	return record != NULL ? record->casualties : 0u;
}

/* drops a record with nothing left to mend */
static void
prune(
	LfTownDamageBook *self,
	const gchar      *town
){
	Record *record;
	g_autofree gchar *key = NULL;

	record = record_find(self, town);
	if (record != NULL && record->wrecked->len == 0 && record->casualties == 0) {
		key = fold(town);
		g_hash_table_remove(self->towns, key);
	}
}

gboolean
lf_town_damage_book_repair(
	LfTownDamageBook *self,
	const gchar      *town,
	gint              key
){
	Record *record;
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);

	record = record_find(self, town);
	for (i = 0; record != NULL && i < record->wrecked->len; i++) {
		if (g_array_index(record->wrecked, gint, i) != key)
			continue;
		g_array_remove_index(record->wrecked, i);
		/* a rebuilt building brings one of the lost townspeople's places back */
		if (record->casualties > 0)
			record->casualties--;
		prune(self, town);
		return TRUE;
	}
	return FALSE;
}

guint
lf_town_damage_book_advance(
	LfTownDamageBook *self,
	guint64           clock,
	guint64           period
){
	g_autoptr(GPtrArray) names = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint repaired;
	guint i;

	g_return_val_if_fail(self != NULL, 0);

	period = MAX(period, G_GUINT64_CONSTANT(1));
	names = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&iter, self->towns);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_ptr_array_add(names, g_strdup((const gchar *)key));
	repaired = 0;
	for (i = 0; i < names->len; i++) {
		const gchar *name;
		Record *record;
		guint guard;

		name = (const gchar *)g_ptr_array_index(names, i);
		record = record_find(self, name);
		/* a long rest mends several buildings at once, a few hundred at most */
		for (guard = 0; record != NULL && guard < 512 && record->due <= clock; guard++) {
			if (record->wrecked->len > 0) {
				g_array_remove_index(record->wrecked, 0);
				repaired++;
			}
			if (record->casualties > 0)
				record->casualties--;
			record->due += period;
			if (record->wrecked->len == 0 && record->casualties == 0) {
				prune(self, name);
				record = NULL;
			}
		}
	}
	return repaired;
}

guint
lf_town_damage_book_get_town_count(LfTownDamageBook *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return g_hash_table_size(self->towns);
}

GVariant *
lf_town_damage_book_save(LfTownDamageBook *self)
{
	g_autoptr(GPtrArray) names = NULL;
	GVariantBuilder builder;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_val_if_fail(self != NULL, NULL);

	/* sorted by name: the same book saves the same bytes */
	names = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->towns);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_ptr_array_add(names, key);
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a" LF_TOWN_DAMAGE_TYPE));
	for (i = 0; i < names->len; i++) {
		const Record *record;

		record = (const Record *)g_hash_table_lookup(self->towns, g_ptr_array_index(names, i));
		g_variant_builder_add(&builder, "(s@aiut)", (const gchar *)g_ptr_array_index(names, i),
		                      g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, record->wrecked->data,
		                                                record->wrecked->len, sizeof(gint)),
		                      record->casualties, record->due);
	}
	return g_variant_builder_end(&builder);
}

gboolean
lf_town_damage_book_restore(
	LfTownDamageBook  *self,
	GVariant          *state,
	GError           **error
){
	g_autoptr(GHashTable) staged = NULL;
	GVariantIter iter;
	const gchar *name;
	GVariant *keys;
	guint32 casualties;
	guint64 due;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE("a" LF_TOWN_DAMAGE_TYPE))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "living: town damage of type %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}
	staged = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, record_free);
	g_variant_iter_init(&iter, state);
	while (g_variant_iter_next(&iter, "(&s@aiut)", &name, &keys, &casualties, &due)) {
		g_autoptr(GVariant) owned = NULL;
		Record *record;
		const gint32 *values;
		gsize n;

		owned = keys;
		if (name[0] == '\0' || casualties > 100000u) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "living: a town's damage record is malformed");
			return FALSE;
		}
		record = g_new0(Record, 1);
		record->wrecked = g_array_new(FALSE, FALSE, sizeof(gint));
		record->casualties = casualties;
		record->due = due;
		values = (const gint32 *)g_variant_get_fixed_array(owned, &n, sizeof(gint32));
		g_array_append_vals(record->wrecked, values, (guint)n);
		g_hash_table_replace(staged, fold(name), record);
	}
	g_hash_table_unref(self->towns);
	self->towns = (GHashTable *)g_steal_pointer(&staged);
	return TRUE;
}

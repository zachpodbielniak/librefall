/*
 * lf-equipment-sets.c - named sets of equipped items
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A set is a name, an icon and (slot, stable id) pairs captured from the
 * equip table.  Putting it on looks each id up in the carried items, so
 * a set survives saves and reloads (stable ids are saved with the items)
 * and simply skips what was sold or dropped.
 */

#include "librefall.h"

#include <string.h>

/* --- one set --- */

typedef struct {
	LfEquipSlot slot;
	guint64     uid;
} SetItem;

struct _LfEquipmentSet {
	gint    ref_count;
	gchar  *name;
	gchar  *icon;
	GArray *items;   /* SetItem */
};

static LfEquipmentSet *
set_new(
	const gchar *name,
	const gchar *icon
){
	LfEquipmentSet *set;

	set = g_new0(LfEquipmentSet, 1);
	set->ref_count = 1;
	set->name = g_strdup(name);
	set->icon = icon != NULL && *icon != '\0' ? g_strdup(icon) : NULL;
	set->items = g_array_new(FALSE, FALSE, sizeof(SetItem));
	return set;
}

LfEquipmentSet *
lf_equipment_set_ref(LfEquipmentSet *set)
{
	g_return_val_if_fail(set != NULL, NULL);
	g_atomic_int_inc(&set->ref_count);
	return set;
}

void
lf_equipment_set_unref(LfEquipmentSet *set)
{
	g_return_if_fail(set != NULL);
	if (!g_atomic_int_dec_and_test(&set->ref_count))
		return;
	g_free(set->name);
	g_free(set->icon);
	g_array_unref(set->items);
	g_free(set);
}

G_DEFINE_BOXED_TYPE(LfEquipmentSet, lf_equipment_set, lf_equipment_set_ref, lf_equipment_set_unref)

const gchar *
lf_equipment_set_get_name(const LfEquipmentSet *set)
{
	g_return_val_if_fail(set != NULL, NULL);
	return set->name;
}

const gchar *
lf_equipment_set_get_icon(const LfEquipmentSet *set)
{
	g_return_val_if_fail(set != NULL, NULL);
	return set->icon;
}

guint
lf_equipment_set_get_count(const LfEquipmentSet *set)
{
	g_return_val_if_fail(set != NULL, 0);
	return set->items->len;
}

guint64
lf_equipment_set_get_item(
	const LfEquipmentSet *set,
	guint                 index,
	LfEquipSlot          *out_slot
){
	const SetItem *item;

	g_return_val_if_fail(set != NULL, 0);
	if (out_slot != NULL)
		*out_slot = LF_EQUIP_SLOT_NONE;
	if (index >= set->items->len)
		return 0;
	item = &g_array_index(set->items, SetItem, index);
	if (out_slot != NULL)
		*out_slot = item->slot;
	return item->uid;
}

/* --- the character's sets --- */

struct _LfEquipmentSets {
	GObject    parent_instance;
	GPtrArray *sets;   /* LfEquipmentSet */
};

G_DEFINE_FINAL_TYPE(LfEquipmentSets, lf_equipment_sets, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_equipment_sets_finalize(GObject *object)
{
	LfEquipmentSets *self;

	self = LF_EQUIPMENT_SETS(object);
	g_ptr_array_unref(self->sets);
	G_OBJECT_CLASS(lf_equipment_sets_parent_class)->finalize(object);
}

static void
lf_equipment_sets_class_init(LfEquipmentSetsClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_equipment_sets_finalize;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_equipment_sets_init(LfEquipmentSets *self)
{
	self->sets = g_ptr_array_new_with_free_func((GDestroyNotify)lf_equipment_set_unref);
}

LfEquipmentSets *
lf_equipment_sets_new(void)
{
	return (LfEquipmentSets *)g_object_new(LF_TYPE_EQUIPMENT_SETS, NULL);
}

static void
emit_changed(LfEquipmentSets *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

/* the index of @name (case-insensitive), -1 */
static gint
find_index(
	LfEquipmentSets *self,
	const gchar     *name
){
	guint i;

	for (i = 0; name != NULL && i < self->sets->len; i++) {
		LfEquipmentSet *set;

		set = (LfEquipmentSet *)g_ptr_array_index(self->sets, i);
		if (g_utf8_collate(set->name, name) == 0 || g_ascii_strcasecmp(set->name, name) == 0)
			return (gint)i;
	}
	return -1;
}

/* a usable set name: trimmed, not empty, not too long; NULL otherwise */
static gchar *
clean_name(
	const gchar  *name,
	GError      **error
){
	g_autofree gchar *trimmed = NULL;

	trimmed = g_strstrip(g_strdup(name != NULL ? name : ""));
	if (*trimmed == '\0' || !g_utf8_validate(trimmed, -1, NULL) ||
	    g_utf8_strlen(trimmed, -1) > LF_EQUIPMENT_SET_NAME_MAX) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "an equipment set needs a name of 1 to %d characters", LF_EQUIPMENT_SET_NAME_MAX);
		return NULL;
	}
	return g_steal_pointer(&trimmed);
}

guint
lf_equipment_sets_get_count(LfEquipmentSets *self)
{
	g_return_val_if_fail(LF_IS_EQUIPMENT_SETS(self), 0);
	return self->sets->len;
}

LfEquipmentSet *
lf_equipment_sets_get_nth(
	LfEquipmentSets *self,
	guint            index
){
	g_return_val_if_fail(LF_IS_EQUIPMENT_SETS(self), NULL);
	return index < self->sets->len ? (LfEquipmentSet *)g_ptr_array_index(self->sets, index) : NULL;
}

LfEquipmentSet *
lf_equipment_sets_find(
	LfEquipmentSets *self,
	const gchar     *name
){
	gint index;

	g_return_val_if_fail(LF_IS_EQUIPMENT_SETS(self), NULL);
	index = find_index(self, name);
	return index >= 0 ? (LfEquipmentSet *)g_ptr_array_index(self->sets, index) : NULL;
}

LfEquipmentSet *
lf_equipment_sets_save_current(
	LfEquipmentSets  *self,
	LfEntity         *entity,
	const gchar      *name,
	const gchar      *icon,
	GError          **error
){
	g_autofree gchar *clean = NULL;
	LfEquipmentSet *set;
	LfEquipTable *table;
	gint existing;
	gint slot;

	g_return_val_if_fail(LF_IS_EQUIPMENT_SETS(self), NULL);
	g_return_val_if_fail(LF_IS_ENTITY(entity), NULL);

	clean = clean_name(name, error);
	if (clean == NULL)
		return NULL;
	existing = find_index(self, clean);
	if (existing < 0 && self->sets->len >= LF_EQUIPMENT_SETS_MAX) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "a character keeps at most %d equipment sets", LF_EQUIPMENT_SETS_MAX);
		return NULL;
	}

	/* --- what is worn now, slot by slot --- */
	set = set_new(clean, icon);
	table = lf_entity_get_equipment(entity);
	for (slot = 0; table != NULL && slot < LF_EQUIP_SLOT_COUNT; slot++) {
		LfItem *item;
		SetItem entry;

		item = lf_equip_table_get_item(table, (LfEquipSlot)slot);
		if (item == NULL)
			continue;
		entry.slot = (LfEquipSlot)slot;
		entry.uid = lf_item_get_uid(item);
		g_array_append_val(set->items, entry);
	}

	if (existing >= 0) {
		lf_equipment_set_unref((LfEquipmentSet *)g_ptr_array_index(self->sets, existing));
		g_ptr_array_index(self->sets, existing) = set;
	} else {
		g_ptr_array_add(self->sets, set);
	}
	emit_changed(self);
	return set;
}

gboolean
lf_equipment_sets_remove(
	LfEquipmentSets *self,
	const gchar     *name
){
	gint index;

	g_return_val_if_fail(LF_IS_EQUIPMENT_SETS(self), FALSE);
	index = find_index(self, name);
	if (index < 0)
		return FALSE;
	g_ptr_array_remove_index(self->sets, (guint)index);
	emit_changed(self);
	return TRUE;
}

gboolean
lf_equipment_sets_rename(
	LfEquipmentSets  *self,
	const gchar      *name,
	const gchar      *new_name,
	GError          **error
){
	g_autofree gchar *clean = NULL;
	LfEquipmentSet *old;
	LfEquipmentSet *set;
	gint index;
	gint other;

	g_return_val_if_fail(LF_IS_EQUIPMENT_SETS(self), FALSE);

	index = find_index(self, name);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no equipment set '%s'",
		            name != NULL ? name : "");
		return FALSE;
	}
	clean = clean_name(new_name, error);
	if (clean == NULL)
		return FALSE;
	other = find_index(self, clean);
	if (other >= 0 && other != index) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "another equipment set is called '%s'", clean);
		return FALSE;
	}
	/* sets are immutable: a copy under the new name */
	old = (LfEquipmentSet *)g_ptr_array_index(self->sets, index);
	set = set_new(clean, old->icon);
	g_array_append_vals(set->items, old->items->data, old->items->len);
	lf_equipment_set_unref(old);
	g_ptr_array_index(self->sets, index) = set;
	emit_changed(self);
	return TRUE;
}

void
lf_equipment_sets_clear(LfEquipmentSets *self)
{
	g_return_if_fail(LF_IS_EQUIPMENT_SETS(self));
	if (self->sets->len == 0)
		return;
	g_ptr_array_set_size(self->sets, 0);
	emit_changed(self);
}

gboolean
lf_equipment_sets_equip(
	LfEquipmentSets  *self,
	const gchar      *name,
	LfEntity         *entity,
	guint            *out_equipped,
	guint            *out_missing,
	GError          **error
){
	LfEquipmentSet *set;
	LfEquipTable *table;
	LfItemCollection *items;
	guint equipped;
	guint missing;
	guint worn;
	guint i;

	g_return_val_if_fail(LF_IS_EQUIPMENT_SETS(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(entity), FALSE);

	if (out_equipped != NULL)
		*out_equipped = 0;
	if (out_missing != NULL)
		*out_missing = 0;
	set = lf_equipment_sets_find(self, name);
	if (set == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no equipment set '%s'",
		            name != NULL ? name : "");
		return FALSE;
	}
	table = lf_entity_get_equipment(entity);
	items = lf_entity_get_items(entity);
	if (table == NULL || items == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "nothing can be worn now");
		return FALSE;
	}

	/* --- each item still carried goes on (what it replaces comes off) --- */
	equipped = missing = worn = 0;
	for (i = 0; i < set->items->len; i++) {
		LfItem *item;

		item = lf_item_collection_find(items, g_array_index(set->items, SetItem, i).uid);
		if (item == NULL) {
			missing++;
			continue;
		}
		if (lf_equip_table_get_slot(table, item) != LF_EQUIP_SLOT_NONE) {
			worn++;
			continue;
		}
		if (lf_equip_table_equip(table, item, NULL) == LF_EQUIP_SLOT_NONE) {
			missing++;
			continue;
		}
		equipped++;
		worn++;
	}
	if (out_equipped != NULL)
		*out_equipped = equipped;
	if (out_missing != NULL)
		*out_missing = missing;
	if (worn == 0 && set->items->len > 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "none of the items of '%s' is carried any more", set->name);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_equipment_sets_is_worn(
	LfEquipmentSets *self,
	const gchar     *name,
	LfEntity        *entity
){
	LfEquipmentSet *set;
	LfEquipTable *table;
	LfItemCollection *items;
	guint i;

	g_return_val_if_fail(LF_IS_EQUIPMENT_SETS(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(entity), FALSE);

	set = lf_equipment_sets_find(self, name);
	table = lf_entity_get_equipment(entity);
	items = lf_entity_get_items(entity);
	if (set == NULL || set->items->len == 0 || table == NULL || items == NULL)
		return FALSE;
	for (i = 0; i < set->items->len; i++) {
		LfItem *item;

		item = lf_item_collection_find(items, g_array_index(set->items, SetItem, i).uid);
		if (item == NULL || lf_equip_table_get_slot(table, item) == LF_EQUIP_SLOT_NONE)
			return FALSE;
	}
	return TRUE;
}

guint
lf_equipment_sets_count_carried(
	LfEquipmentSets *self,
	const gchar     *name,
	LfEntity        *entity
){
	LfEquipmentSet *set;
	LfItemCollection *items;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_EQUIPMENT_SETS(self), 0);
	g_return_val_if_fail(LF_IS_ENTITY(entity), 0);

	set = lf_equipment_sets_find(self, name);
	items = lf_entity_get_items(entity);
	if (set == NULL || items == NULL)
		return 0;
	count = 0;
	for (i = 0; i < set->items->len; i++) {
		if (lf_item_collection_find(items, g_array_index(set->items, SetItem, i).uid) != NULL)
			count++;
	}
	return count;
}

GVariant *
lf_equipment_sets_save_state(LfEquipmentSets *self)
{
	GVariantBuilder sets;
	guint i;

	g_return_val_if_fail(LF_IS_EQUIPMENT_SETS(self), NULL);

	g_variant_builder_init(&sets, G_VARIANT_TYPE("a(ssa(it))"));
	for (i = 0; i < self->sets->len; i++) {
		LfEquipmentSet *set;
		GVariantBuilder items;
		guint k;

		set = (LfEquipmentSet *)g_ptr_array_index(self->sets, i);
		g_variant_builder_init(&items, G_VARIANT_TYPE("a(it)"));
		for (k = 0; k < set->items->len; k++) {
			const SetItem *item;

			item = &g_array_index(set->items, SetItem, k);
			g_variant_builder_add(&items, "(it)", (gint32)item->slot, item->uid);
		}
		g_variant_builder_add(&sets, "(ssa(it))", set->name, set->icon != NULL ? set->icon : "", &items);
	}
	return g_variant_ref_sink(g_variant_builder_end(&sets));
}

gboolean
lf_equipment_sets_restore_state(
	LfEquipmentSets  *self,
	GVariant         *state,
	GError          **error
){
	g_autoptr(GPtrArray) staged = NULL;
	GVariantIter iter;
	GVariantIter *items;
	const gchar *name;
	const gchar *icon;

	g_return_val_if_fail(LF_IS_EQUIPMENT_SETS(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE("a(ssa(it))"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "equipment sets: expected a(ssa(it)), got %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}

	/* --- staged first: a bad set changes nothing --- */
	staged = g_ptr_array_new_with_free_func((GDestroyNotify)lf_equipment_set_unref);
	g_variant_iter_init(&iter, state);
	while (g_variant_iter_next(&iter, "(&s&sa(it))", &name, &icon, &items)) {
		g_autofree gchar *clean = NULL;
		LfEquipmentSet *set;
		gint32 slot;
		guint64 uid;
		guint k;

		clean = clean_name(name, NULL);
		for (k = 0; clean != NULL && k < staged->len; k++) {
			if (g_ascii_strcasecmp(((LfEquipmentSet *)g_ptr_array_index(staged, k))->name, clean) == 0)
				g_clear_pointer(&clean, g_free);
		}
		if (clean == NULL || staged->len >= LF_EQUIPMENT_SETS_MAX) {
			g_variant_iter_free(items);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "equipment sets: a bad, duplicate or surplus set '%s'", name);
			return FALSE;
		}
		set = set_new(clean, icon);
		g_ptr_array_add(staged, set);
		while (g_variant_iter_next(items, "(it)", &slot, &uid)) {
			SetItem entry;

			if (slot < 0 || slot >= LF_EQUIP_SLOT_COUNT || uid == 0) {
				g_variant_iter_free(items);
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "equipment sets: '%s' has a bad item (slot %d)", name, (gint)slot);
				return FALSE;
			}
			entry.slot = (LfEquipSlot)slot;
			entry.uid = uid;
			g_array_append_val(set->items, entry);
		}
		g_variant_iter_free(items);
	}

	/* --- apply --- */
	g_ptr_array_set_size(self->sets, 0);
	while (staged->len > 0)
		g_ptr_array_add(self->sets, g_ptr_array_steal_index(staged, 0));
	emit_changed(self);
	return TRUE;
}

/*
 * lf-equip-table.c - what an entity wears and wields
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.4's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

struct _LfEquipTable {
	GObject           parent_instance;

	LfItemCollection *items;                       /* weak */
	LfItem           *slots[LF_EQUIP_SLOT_COUNT];  /* borrowed from items */
};

G_DEFINE_FINAL_TYPE(LfEquipTable, lf_equip_table, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_equip_table_dispose(GObject *object)
{
	g_clear_weak_pointer(&LF_EQUIP_TABLE(object)->items);
	G_OBJECT_CLASS(lf_equip_table_parent_class)->dispose(object);
}

static void
lf_equip_table_class_init(LfEquipTableClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_equip_table_dispose;

	/**
	 * LfEquipTable::changed:
	 * @table: the table
	 * @slot: the #LfEquipSlot that changed
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_EQUIP_SLOT);
}

static void
lf_equip_table_init(LfEquipTable *self)
{
	(void)self;
}

/* implemented by the contract: every entity has one */
LfEquipTable *
lf_equip_table_new(LfItemCollection *items)
{
	LfEquipTable *self;

	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(items), NULL);

	self = (LfEquipTable *)g_object_new(LF_TYPE_EQUIP_TABLE, NULL);
	g_set_weak_pointer(&self->items, items);
	return self;
}

LfItem *
lf_equip_table_get_item(
	LfEquipTable *self,
	LfEquipSlot   slot
){
	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), NULL);

	if (slot < 0 || slot >= LF_EQUIP_SLOT_COUNT)
		return NULL;
	return self->slots[slot];
}

/* M3 contract stub: U3.4 implements it */
LfEquipSlot
lf_equip_table_equip(
	LfEquipTable  *self,
	LfItem        *item,
	GPtrArray    **out_unequipped
){
	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), LF_EQUIP_SLOT_NONE);
	(void)item;
	(void)out_unequipped;
	return LF_EQUIP_SLOT_NONE;
}

/* M3 contract stub: U3.4 implements it */
gboolean
lf_equip_table_unequip(
	LfEquipTable *self,
	LfItem       *item
){
	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), FALSE);
	(void)item;
	return FALSE;
}

/* M3 contract stub: U3.4 implements it */
LfEquipSlot
lf_equip_table_get_slot(
	LfEquipTable *self,
	LfItem       *item
){
	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), LF_EQUIP_SLOT_NONE);
	(void)item;
	return LF_EQUIP_SLOT_NONE;
}

/* M3 contract stub: U3.4 implements it */
void
lf_equip_table_clear(LfEquipTable *self)
{
	g_return_if_fail(LF_IS_EQUIP_TABLE(self));
}

/* M3 contract stub: U3.4 implements it */
void
lf_equip_table_get_armor_values(
	LfEquipTable *self,
	gint         *out_values
){
	g_return_if_fail(LF_IS_EQUIP_TABLE(self));
	(void)out_values;
}

/* M3 contract stub: U3.4 implements it */
GVariant *
lf_equip_table_save_state(LfEquipTable *self)
{
	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), g_variant_ref_sink(g_variant_new("at", NULL)));
	return g_variant_ref_sink(g_variant_new("at", NULL));
}

/* M3 contract stub: U3.4 implements it */
gboolean
lf_equip_table_restore_state(
	LfEquipTable  *self,
	GVariant      *state,
	GError       **error
){
	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), FALSE);
	(void)state;
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_equip_table_restore_state is not implemented yet (M3 unit U3.4)");
	return FALSE;
}

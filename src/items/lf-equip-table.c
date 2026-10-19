/*
 * lf-equip-table.c - what an entity wears and wields
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.4 (items).  Ports Daggerfall Unity's ItemEquipTable (EquipItem,
 * UnequipItem, GetEquipSlot, GetFirstSlot, GetItemHands, Serialize/
 * DeserializeEquipTable) and the armor arithmetic of DaggerfallEntity.
 * UpdateEquippedArmorValues (MIT, Copyright (c) 2009-2023 Daggerfall
 * Workshop).  See docs/items/equipment.org.
 *
 * Equipped items stay in the owner's collection; the table borrows
 * them.  When an item leaves the collection (dropped, transferred,
 * restored away) the table lets go of it on the collection's "changed"
 * signal, so a slot never points at an item nobody owns.
 */

#include "librefall.h"
#include "items/lf-items-private.h"

struct _LfEquipTable {
	GObject           parent_instance;

	LfItemCollection *items;                       /* weak */
	LfItem           *slots[LF_EQUIP_SLOT_COUNT];  /* borrowed from items */
	gulong            changed_id;
	gboolean          binds_cursed;                /* G9: a cursed piece stays on */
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
	LfEquipTable *self;

	self = LF_EQUIP_TABLE(object);
	if (self->items != NULL && self->changed_id != 0)
		g_signal_handler_disconnect(self->items, self->changed_id);
	self->changed_id = 0;
	g_clear_weak_pointer(&self->items);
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

/* empties @slot and reports it */
static LfItem *
clear_slot(
	LfEquipTable *self,
	LfEquipSlot   slot
){
	LfItem *item;

	item = self->slots[slot];
	if (item == NULL)
		return NULL;
	self->slots[slot] = NULL;
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0, slot);
	return item;
}

/* the collection changed: drop equipped items it no longer holds */
static void
on_items_changed(
	LfItemCollection *items,
	gpointer          user_data
){
	LfEquipTable *self;
	gint slot;

	self = LF_EQUIP_TABLE(user_data);
	for (slot = 0; slot < LF_EQUIP_SLOT_COUNT; slot++)
		if (self->slots[slot] != NULL && !lf_item_collection_contains(items, self->slots[slot]))
			clear_slot(self, (LfEquipSlot)slot);
}

LfEquipTable *
lf_equip_table_new(LfItemCollection *items)
{
	LfEquipTable *self;

	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(items), NULL);

	self = (LfEquipTable *)g_object_new(LF_TYPE_EQUIP_TABLE, NULL);
	g_set_weak_pointer(&self->items, items);
	self->changed_id = g_signal_connect(items, "changed", G_CALLBACK(on_items_changed), self);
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

/* the hands an item needs (DFU ItemEquipTable.GetItemHands) */
static LfItemHands
item_hands(LfItem *item)
{
	LfItemHands hands;

	if (!lf_item_template_table_get_equip_rule(lf_item_get_templates(item), lf_item_get_group(item),
	                                           lf_item_get_group_index(item), NULL, NULL, &hands))
		return LF_ITEM_HANDS_NONE;
	return hands;
}

/* DFU GetFirstSlot: the first open slot, else the first */
static LfEquipSlot
first_slot(
	LfEquipTable *self,
	LfEquipSlot   slot,
	LfEquipSlot   pair
){
	if (self->slots[slot] == NULL || pair == LF_EQUIP_SLOT_NONE)
		return slot;
	if (self->slots[pair] == NULL)
		return pair;
	return slot;
}

/*
 * pick_slot:
 * DFU GetEquipSlot (+ GetWeaponSlot): the rule's slot, or for pairs the
 * free one; a weapon that is not left-only replaces a two-handed weapon
 * in the right hand.
 */
static LfEquipSlot
pick_slot(
	LfEquipTable *self,
	LfItem       *item
){
	LfEquipSlot slot;
	LfEquipSlot pair;
	LfItemHands hands;
	LfItem *right;

	if (!lf_item_template_table_get_equip_rule(lf_item_get_templates(item), lf_item_get_group(item),
	                                           lf_item_get_group_index(item), &slot, &pair, &hands))
		return LF_EQUIP_SLOT_NONE;

	if (lf_item_get_group(item) == LF_ITEM_GROUP_WEAPONS) {
		right = self->slots[LF_EQUIP_SLOT_RIGHT_HAND];
		if (right != NULL && item_hands(right) == LF_ITEM_HANDS_BOTH &&
		    hands != LF_ITEM_HANDS_LEFT_ONLY)
			return LF_EQUIP_SLOT_RIGHT_HAND;
		switch (hands) {
		case LF_ITEM_HANDS_RIGHT_ONLY:
		case LF_ITEM_HANDS_BOTH:
			return LF_EQUIP_SLOT_RIGHT_HAND;
		case LF_ITEM_HANDS_LEFT_ONLY:
			return LF_EQUIP_SLOT_LEFT_HAND;
		case LF_ITEM_HANDS_EITHER:
			return first_slot(self, LF_EQUIP_SLOT_RIGHT_HAND, LF_EQUIP_SLOT_LEFT_HAND);
		default:
			return LF_EQUIP_SLOT_NONE;
		}
	}
	return first_slot(self, slot, pair);
}

/* moves @slot's item (if any) into @list */
static void
unequip_into(
	LfEquipTable *self,
	LfEquipSlot   slot,
	GPtrArray    *list
){
	LfItem *item;

	item = clear_slot(self, slot);
	if (item != NULL && list != NULL)
		g_ptr_array_add(list, g_object_ref(item));
}

/* does @slot hold a cursed piece? */
static gboolean
slot_is_cursed(
	LfEquipTable *self,
	LfEquipSlot   slot
){
	return self->slots[slot] != NULL && lf_item_is_cursed(self->slots[slot]);
}

/*
 * lf_equip_table_equip:
 * DFU EquipItem with alwaysEquip: arrows never; a two-handed weapon
 * frees both hands; a shield frees a two-handed weapon; the target slot
 * is emptied first.  An item already equipped elsewhere moves.
 */
LfEquipSlot
lf_equip_table_equip(
	LfEquipTable  *self,
	LfItem        *item,
	GPtrArray    **out_unequipped
){
	g_autoptr(GPtrArray) unequipped = NULL;
	LfItemHands hands;
	LfEquipSlot slot;
	LfEquipSlot current;
	LfItem *right;

	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), LF_EQUIP_SLOT_NONE);
	g_return_val_if_fail(LF_IS_ITEM(item), LF_EQUIP_SLOT_NONE);

	if (out_unequipped != NULL)
		*out_unequipped = NULL;
	if (self->items == NULL || !lf_item_collection_contains(self->items, item))
		return LF_EQUIP_SLOT_NONE;
	if (lf_item_get_group(item) == LF_ITEM_GROUP_WEAPONS &&
	    lf_item_get_template_index(item) == LF_ITEM_TEMPLATE_ARROW)
		return LF_EQUIP_SLOT_NONE;

	/* already worn: equipping again is a no-op */
	current = lf_equip_table_get_slot(self, item);
	if (current != LF_EQUIP_SLOT_NONE) {
		if (out_unequipped != NULL)
			*out_unequipped = g_ptr_array_new_with_free_func(g_object_unref);
		return current;
	}

	slot = pick_slot(self, item);
	if (slot == LF_EQUIP_SLOT_NONE)
		return LF_EQUIP_SLOT_NONE;

	hands = item_hands(item);

	/* --- cursed pieces bind: nothing cursed may be pushed out of a slot
	 * the new piece frees (its own, both hands for a two-hander, the
	 * right hand for a shield over a two-hander) --- */
	if (self->binds_cursed) {
		gboolean blocked;

		blocked = slot_is_cursed(self, slot);
		if (lf_item_get_group(item) == LF_ITEM_GROUP_WEAPONS && hands == LF_ITEM_HANDS_BOTH)
			blocked = blocked || slot_is_cursed(self, LF_EQUIP_SLOT_LEFT_HAND) ||
			          slot_is_cursed(self, LF_EQUIP_SLOT_RIGHT_HAND);
		if (hands == LF_ITEM_HANDS_LEFT_ONLY && self->slots[LF_EQUIP_SLOT_RIGHT_HAND] != NULL &&
		    item_hands(self->slots[LF_EQUIP_SLOT_RIGHT_HAND]) == LF_ITEM_HANDS_BOTH)
			blocked = blocked || slot_is_cursed(self, LF_EQUIP_SLOT_RIGHT_HAND);
		if (blocked)
			return LF_EQUIP_SLOT_NONE;
	}
	unequipped = g_ptr_array_new_with_free_func(g_object_unref);

	/* a two-handed weapon empties both hands */
	if (lf_item_get_group(item) == LF_ITEM_GROUP_WEAPONS && hands == LF_ITEM_HANDS_BOTH) {
		unequip_into(self, LF_EQUIP_SLOT_LEFT_HAND, unequipped);
		unequip_into(self, LF_EQUIP_SLOT_RIGHT_HAND, unequipped);
	}

	/* a shield (left only) frees a two-handed weapon */
	if (hands == LF_ITEM_HANDS_LEFT_ONLY) {
		right = self->slots[LF_EQUIP_SLOT_RIGHT_HAND];
		if (right != NULL && item_hands(right) == LF_ITEM_HANDS_BOTH)
			unequip_into(self, LF_EQUIP_SLOT_RIGHT_HAND, unequipped);
	}

	unequip_into(self, slot, unequipped);
	self->slots[slot] = item;
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0, slot);

	if (out_unequipped != NULL)
		*out_unequipped = (GPtrArray *)g_steal_pointer(&unequipped);
	return slot;
}

gboolean
lf_equip_table_unequip(
	LfEquipTable *self,
	LfItem       *item
){
	LfEquipSlot slot;

	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	slot = lf_equip_table_get_slot(self, item);
	if (slot == LF_EQUIP_SLOT_NONE || lf_equip_table_is_stuck(self, item))
		return FALSE;
	clear_slot(self, slot);
	return TRUE;
}

gboolean
lf_equip_table_force_unequip(
	LfEquipTable *self,
	LfItem       *item
){
	LfEquipSlot slot;

	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	slot = lf_equip_table_get_slot(self, item);
	if (slot == LF_EQUIP_SLOT_NONE)
		return FALSE;
	clear_slot(self, slot);
	return TRUE;
}

gboolean
lf_equip_table_is_stuck(
	LfEquipTable *self,
	LfItem       *item
){
	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), FALSE);

	return self->binds_cursed && item != NULL && lf_item_is_cursed(item) &&
	       lf_equip_table_get_slot(self, item) != LF_EQUIP_SLOT_NONE;
}

void
lf_equip_table_set_binds_cursed(
	LfEquipTable *self,
	gboolean      binds
){
	g_return_if_fail(LF_IS_EQUIP_TABLE(self));

	self->binds_cursed = binds;
}

gboolean
lf_equip_table_get_binds_cursed(LfEquipTable *self)
{
	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), FALSE);

	return self->binds_cursed;
}

LfEquipSlot
lf_equip_table_get_slot(
	LfEquipTable *self,
	LfItem       *item
){
	gint slot;

	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), LF_EQUIP_SLOT_NONE);

	if (item == NULL)
		return LF_EQUIP_SLOT_NONE;
	for (slot = 0; slot < LF_EQUIP_SLOT_COUNT; slot++)
		if (self->slots[slot] == item)
			return (LfEquipSlot)slot;
	return LF_EQUIP_SLOT_NONE;
}

void
lf_equip_table_clear(LfEquipTable *self)
{
	gint slot;

	g_return_if_fail(LF_IS_EQUIP_TABLE(self));

	for (slot = 0; slot < LF_EQUIP_SLOT_COUNT; slot++)
		clear_slot(self, (LfEquipSlot)slot);
}

/* the body part an armor slot covers (DFU GetBodyPartForEquipSlot), -1 none */
static gint
body_part_for_slot(LfEquipSlot slot)
{
	switch (slot) {
	case LF_EQUIP_SLOT_HEAD:
		return LF_BODY_PART_HEAD;
	case LF_EQUIP_SLOT_RIGHT_ARM:
		return LF_BODY_PART_RIGHT_ARM;
	case LF_EQUIP_SLOT_LEFT_ARM:
		return LF_BODY_PART_LEFT_ARM;
	case LF_EQUIP_SLOT_CHEST_ARMOR:
		return LF_BODY_PART_CHEST;
	case LF_EQUIP_SLOT_GLOVES:
		return LF_BODY_PART_HANDS;
	case LF_EQUIP_SLOT_LEGS_ARMOR:
		return LF_BODY_PART_LEGS;
	case LF_EQUIP_SLOT_FEET:
		return LF_BODY_PART_FEET;
	default:
		return -1;
	}
}

LfItem *
lf_equip_table_get_item_for_body_part(
	LfEquipTable *self,
	LfBodyPart    part
){
	gint slot;

	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), NULL);

	for (slot = 0; slot < LF_EQUIP_SLOT_COUNT; slot++)
		if (body_part_for_slot((LfEquipSlot)slot) == (gint)part && self->slots[slot] != NULL)
			return self->slots[slot];
	return NULL;
}

/*
 * lf_equip_table_get_armor_values:
 * Classic armor values: 100 bare, minus five per armor point of the
 * piece on that body part; a shield subtracts its bonus on every part
 * it covers.  Shoes and boots count as leather.
 */
void
lf_equip_table_get_armor_values(
	LfEquipTable *self,
	gint         *out_values
){
	gint slot;
	gint part;

	g_return_if_fail(LF_IS_EQUIP_TABLE(self));
	g_return_if_fail(out_values != NULL);

	for (part = 0; part < LF_BODY_PART_COUNT; part++)
		out_values[part] = 100;

	for (slot = 0; slot < LF_EQUIP_SLOT_COUNT; slot++) {
		LfItem *item;
		gint shield;
		guint parts;

		item = self->slots[slot];
		if (item == NULL ||
		    !lf_item_template_table_is_armor_piece(lf_item_get_templates(item), lf_item_get_group(item),
		                                           lf_item_get_template_index(item)))
			continue;

		if (lf_item_get_group(item) == LF_ITEM_GROUP_ARMOR &&
		    lf_item_template_table_get_shield(lf_item_get_templates(item),
		                                      lf_item_get_template_index(item), &shield, &parts)) {
			for (part = 0; part < LF_BODY_PART_COUNT; part++)
				if ((parts & (1u << part)) != 0)
					out_values[part] -= shield * 5;
			continue;
		}

		part = body_part_for_slot((LfEquipSlot)slot);
		if (part >= 0)
			out_values[part] -= lf_item_get_armor_value(item) * 5;
	}
}

GVariant *
lf_equip_table_save_state(LfEquipTable *self)
{
	GVariantBuilder builder;
	gint slot;

	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE("at"));
	for (slot = 0; slot < LF_EQUIP_SLOT_COUNT; slot++)
		g_variant_builder_add(&builder, "t",
		                      self->slots[slot] != NULL ? lf_item_get_uid(self->slots[slot]) : (guint64)0);
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * lf_equip_table_restore_state:
 * Every non-zero uid must name an item of the owner's collection (DFU
 * silently drops unknown ones; a librefall save never has them, so they
 * are an error that leaves the table untouched).
 */
gboolean
lf_equip_table_restore_state(
	LfEquipTable  *self,
	GVariant      *state,
	GError       **error
){
	LfItem *restored[LF_EQUIP_SLOT_COUNT];
	const guint64 *uids;
	gsize n;
	gint slot;

	g_return_val_if_fail(LF_IS_EQUIP_TABLE(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE("at"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "equip table state: expected at, got %s", g_variant_get_type_string(state));
		return FALSE;
	}
	uids = (const guint64 *)g_variant_get_fixed_array(state, &n, sizeof(guint64));
	if (n != LF_EQUIP_SLOT_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "equip table state: %" G_GSIZE_FORMAT " slots, expected %d", n,
		            LF_EQUIP_SLOT_COUNT);
		return FALSE;
	}
	if (self->items == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "equip table: the collection is gone");
		return FALSE;
	}

	for (slot = 0; slot < LF_EQUIP_SLOT_COUNT; slot++) {
		restored[slot] = NULL;
		if (uids[slot] == 0)
			continue;
		restored[slot] = lf_item_collection_find(self->items, uids[slot]);
		if (restored[slot] == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "equip table state: slot %d holds unknown item %" G_GUINT64_FORMAT,
			            slot, uids[slot]);
			return FALSE;
		}
	}

	/* one item is worn in one slot */
	for (slot = 0; slot < LF_EQUIP_SLOT_COUNT; slot++) {
		gint other;

		for (other = slot + 1; restored[slot] != NULL && other < LF_EQUIP_SLOT_COUNT; other++) {
			if (restored[other] == restored[slot]) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "equip table state: item %" G_GUINT64_FORMAT " in two slots",
				            uids[slot]);
				return FALSE;
			}
		}
	}

	/* --- apply, reporting every slot that changed --- */
	for (slot = 0; slot < LF_EQUIP_SLOT_COUNT; slot++) {
		if (self->slots[slot] == restored[slot])
			continue;
		self->slots[slot] = restored[slot];
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0, (LfEquipSlot)slot);
	}
	return TRUE;
}

/*
 * lf-item-template-table.c - item templates by group and group index
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.4's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

struct _LfItemTemplateTable {
	GObject      parent_instance;

	LfItemsFile *items;   /* owned */
};

G_DEFINE_FINAL_TYPE(LfItemTemplateTable, lf_item_template_table, G_TYPE_OBJECT)

static void
lf_item_template_table_dispose(GObject *object)
{
	g_clear_object(&LF_ITEM_TEMPLATE_TABLE(object)->items);
	G_OBJECT_CLASS(lf_item_template_table_parent_class)->dispose(object);
}

static void
lf_item_template_table_class_init(LfItemTemplateTableClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_item_template_table_dispose;
}

static void
lf_item_template_table_init(LfItemTemplateTable *self)
{
	(void)self;
}

/* M3 contract stub: U3.4 implements it */
LfItemTemplateTable *
lf_item_template_table_new(
	LfItemsFile  *items,
	LfTables     *tables,
	GError      **error
){
	g_return_val_if_fail(LF_IS_ITEMS_FILE(items), NULL);
	(void)tables;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_item_template_table_new is not implemented yet (M3 unit U3.4)");
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
LfItemsFile *
lf_item_template_table_get_items_file(LfItemTemplateTable *self)
{
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), NULL);
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
const LfItemTemplate *
lf_item_template_table_get_template(
	LfItemTemplateTable *self,
	gint                 template_index
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), NULL);
	(void)template_index;
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
gint
lf_item_template_table_lookup(
	LfItemTemplateTable *self,
	LfItemGroup          group,
	gint                 group_index
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), -1);
	(void)group;
	(void)group_index;
	return -1;
}

/* M3 contract stub: U3.4 implements it */
LfItemGroup
lf_item_template_table_get_group(
	LfItemTemplateTable *self,
	gint                 template_index,
	gint                *out_group_index
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), LF_ITEM_GROUP_NONE);
	(void)template_index;
	(void)out_group_index;
	return LF_ITEM_GROUP_NONE;
}

/* M3 contract stub: U3.4 implements it */
guint
lf_item_template_table_get_group_count(
	LfItemTemplateTable *self,
	LfItemGroup          group
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), 0);
	(void)group;
	return 0;
}

/* M3 contract stub: U3.4 implements it */
LfEquipSlot
lf_item_template_table_get_equip_slot(
	LfItemTemplateTable *self,
	gint                 template_index
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), LF_EQUIP_SLOT_NONE);
	(void)template_index;
	return LF_EQUIP_SLOT_NONE;
}

/* M3 contract stub: U3.4 implements it */
LfWeaponType
lf_item_template_table_get_weapon_type(
	LfItemTemplateTable *self,
	gint                 template_index
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), LF_WEAPON_TYPE_NONE);
	(void)template_index;
	return LF_WEAPON_TYPE_NONE;
}

/* M3 contract stub: U3.4 implements it */
LfSkill
lf_item_template_table_get_skill(
	LfItemTemplateTable *self,
	gint                 template_index
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), LF_SKILL_NONE);
	(void)template_index;
	return LF_SKILL_NONE;
}

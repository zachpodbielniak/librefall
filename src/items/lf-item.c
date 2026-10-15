/*
 * lf-item.c - one item instance
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.4's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

struct _LfItem {
	GObject              parent_instance;

	LfItemTemplateTable *templates;   /* owned */
	guint64              uid;
	gint                 template_index;
	LfItemGroup          group;
	gint                 group_index;
	gint                 stack;
};

G_DEFINE_FINAL_TYPE(LfItem, lf_item, G_TYPE_OBJECT)

static void
lf_item_dispose(GObject *object)
{
	g_clear_object(&LF_ITEM(object)->templates);
	G_OBJECT_CLASS(lf_item_parent_class)->dispose(object);
}

static void
lf_item_class_init(LfItemClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_item_dispose;
}

static void
lf_item_init(LfItem *self)
{
	self->template_index = -1;
	self->group = LF_ITEM_GROUP_NONE;
	self->group_index = -1;
	self->stack = 1;
}

guint64
lf_item_get_uid(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	return self->uid;
}

void
lf_item_set_uid(
	LfItem  *self,
	guint64  uid
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->uid = uid;
}

/* M3 contract stub: U3.4 implements it */
LfItem *
lf_item_new(
	LfItemTemplateTable  *templates,
	LfItemGroup           group,
	gint                  group_index,
	GError              **error
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	(void)group;
	(void)group_index;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_item_new is not implemented yet (M3 unit U3.4)");
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
LfItem *
lf_item_new_gold(
	LfItemTemplateTable *templates,
	gint                 amount
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	(void)amount;
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
LfItem *
lf_item_new_weapon(
	LfItemTemplateTable  *templates,
	gint                  group_index,
	gint                  material,
	GError              **error
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	(void)group_index;
	(void)material;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_item_new_weapon is not implemented yet (M3 unit U3.4)");
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
LfItem *
lf_item_new_armor(
	LfItemTemplateTable  *templates,
	gint                  group_index,
	gint                  material,
	GError              **error
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	(void)group_index;
	(void)material;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_item_new_armor is not implemented yet (M3 unit U3.4)");
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
LfItemTemplateTable *
lf_item_get_templates(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), NULL);
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
gint
lf_item_get_template_index(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), -1);
	return -1;
}

/* M3 contract stub: U3.4 implements it */
LfItemGroup
lf_item_get_group(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), LF_ITEM_GROUP_NONE);
	return LF_ITEM_GROUP_NONE;
}

/* M3 contract stub: U3.4 implements it */
gint
lf_item_get_group_index(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), -1);
	return -1;
}

/* M3 contract stub: U3.4 implements it */
gchar *
lf_item_get_name(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), NULL);
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
gint
lf_item_get_material(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), -1);
	return -1;
}

/* M3 contract stub: U3.4 implements it */
gdouble
lf_item_get_weight(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0.0);
	return 0.0;
}

/* M3 contract stub: U3.4 implements it */
gint
lf_item_get_value(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);
	return 0;
}

/* M3 contract stub: U3.4 implements it */
gint
lf_item_get_condition(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);
	return 0;
}

/* M3 contract stub: U3.4 implements it */
gint
lf_item_get_max_condition(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);
	return 0;
}

/* M3 contract stub: U3.4 implements it */
void
lf_item_set_condition(
	LfItem *self,
	gint    condition
){
	g_return_if_fail(LF_IS_ITEM(self));
	(void)condition;
}

/* M3 contract stub: U3.4 implements it */
gint
lf_item_get_stack_count(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 1);
	return 1;
}

/* M3 contract stub: U3.4 implements it */
void
lf_item_set_stack_count(
	LfItem *self,
	gint    count
){
	g_return_if_fail(LF_IS_ITEM(self));
	(void)count;
}

/* M3 contract stub: U3.4 implements it */
LfEquipSlot
lf_item_get_equip_slot(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), LF_EQUIP_SLOT_NONE);
	return LF_EQUIP_SLOT_NONE;
}

/* M3 contract stub: U3.4 implements it */
LfWeaponType
lf_item_get_weapon_type(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), LF_WEAPON_TYPE_NONE);
	return LF_WEAPON_TYPE_NONE;
}

/* M3 contract stub: U3.4 implements it */
gboolean
lf_item_is_weapon(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);
	return FALSE;
}

/* M3 contract stub: U3.4 implements it */
gboolean
lf_item_is_two_handed(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);
	return FALSE;
}

/* M3 contract stub: U3.4 implements it */
gboolean
lf_item_is_shield(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);
	return FALSE;
}

/* M3 contract stub: U3.4 implements it */
gint
lf_item_get_armor_value(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);
	return 0;
}

/* M3 contract stub: U3.4 implements it */
void
lf_item_get_inventory_texture(
	LfItem *self,
	gint   *out_archive,
	gint   *out_record
){
	g_return_if_fail(LF_IS_ITEM(self));
	(void)out_archive;
	(void)out_record;
}

/* M3 contract stub: U3.4 implements it */
gboolean
lf_item_is_stackable_with(
	LfItem *self,
	LfItem *other
){
	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);
	(void)other;
	return FALSE;
}

/* M3 contract stub: U3.4 implements it */
GVariant *
lf_item_save_state(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), NULL);
	return NULL;
}

/* M3 contract stub: U3.4 implements it */
LfItem *
lf_item_new_from_state(
	LfItemTemplateTable  *templates,
	GVariant             *state,
	GError              **error
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	(void)state;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_item_new_from_state is not implemented yet (M3 unit U3.4)");
	return NULL;
}

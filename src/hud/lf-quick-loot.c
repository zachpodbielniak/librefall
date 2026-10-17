/*
 * lf-quick-loot.c - the quick-loot plaque's model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  The plaque holds a reference to the container it shows
 * and reads its item collection live (the loot window may take items
 * too); the selection is an index clamped to the collection after every
 * change.
 */

#include "librefall.h"

struct _LfQuickLoot {
	GObject       parent_instance;

	LfLootSystem *loot;        /* owned, nullable */
	LfContainer  *container;   /* owned, nullable */
	gint          selected;
};

G_DEFINE_FINAL_TYPE(LfQuickLoot, lf_quick_loot, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_quick_loot_dispose(GObject *object)
{
	LfQuickLoot *self;

	self = LF_QUICK_LOOT(object);
	g_clear_object(&self->container);
	g_clear_object(&self->loot);
	G_OBJECT_CLASS(lf_quick_loot_parent_class)->dispose(object);
}

static void
lf_quick_loot_class_init(LfQuickLootClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_quick_loot_dispose;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_quick_loot_init(LfQuickLoot *self)
{
	self->selected = -1;
}

LfQuickLoot *
lf_quick_loot_new(LfLootSystem *loot)
{
	LfQuickLoot *self;

	g_return_val_if_fail(loot == NULL || LF_IS_LOOT_SYSTEM(loot), NULL);

	self = (LfQuickLoot *)g_object_new(LF_TYPE_QUICK_LOOT, NULL);
	self->loot = loot != NULL ? (LfLootSystem *)g_object_ref(loot) : NULL;
	return self;
}

static LfItemCollection *
items_of(LfQuickLoot *self)
{
	return self->container != NULL ? lf_container_get_items(self->container) : NULL;
}

guint
lf_quick_loot_get_count(LfQuickLoot *self)
{
	LfItemCollection *items;

	g_return_val_if_fail(LF_IS_QUICK_LOOT(self), 0);
	items = items_of(self);
	return items != NULL ? lf_item_collection_get_count(items) : 0;
}

/* the selection within the items, -1 for none */
static void
clamp_selection(LfQuickLoot *self)
{
	guint count;

	count = lf_quick_loot_get_count(self);
	if (count == 0)
		self->selected = -1;
	else
		self->selected = CLAMP(self->selected, 0, (gint)count - 1);
}

static void
emit_changed(LfQuickLoot *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

void
lf_quick_loot_set_container(
	LfQuickLoot *self,
	LfContainer *container
){
	g_return_if_fail(LF_IS_QUICK_LOOT(self));
	g_return_if_fail(container == NULL || LF_IS_CONTAINER(container));

	if (container == self->container) {
		gint before = self->selected;

		clamp_selection(self);
		if (before != self->selected)
			emit_changed(self);
		return;
	}
	g_set_object(&self->container, container);
	self->selected = 0;
	clamp_selection(self);
	emit_changed(self);
}

LfContainer *
lf_quick_loot_get_container(LfQuickLoot *self)
{
	g_return_val_if_fail(LF_IS_QUICK_LOOT(self), NULL);
	return self->container;
}

LfItem *
lf_quick_loot_get_item(
	LfQuickLoot *self,
	guint        index
){
	LfItemCollection *items;

	g_return_val_if_fail(LF_IS_QUICK_LOOT(self), NULL);

	items = items_of(self);
	if (items == NULL || index >= lf_item_collection_get_count(items))
		return NULL;
	return lf_item_collection_get_item(items, index);
}

gchar *
lf_quick_loot_describe_item(
	LfQuickLoot *self,
	guint        index
){
	g_autofree gchar *name = NULL;
	LfItem *item;
	gint count;

	g_return_val_if_fail(LF_IS_QUICK_LOOT(self), NULL);

	item = lf_quick_loot_get_item(self, index);
	if (item == NULL)
		return NULL;
	name = lf_item_get_name(item);
	count = lf_item_get_stack_count(item);
	/* gold names its own amount ("35 Gold Pieces") */
	if (lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY || count <= 1)
		return g_strdup(name != NULL && *name != '\0' ? name : "Item");
	return g_strdup_printf("%s (%d)", name != NULL && *name != '\0' ? name : "Item", count);
}

gint
lf_quick_loot_get_selected(LfQuickLoot *self)
{
	g_return_val_if_fail(LF_IS_QUICK_LOOT(self), -1);

	clamp_selection(self);
	return self->selected;
}

gboolean
lf_quick_loot_select(
	LfQuickLoot *self,
	guint        index
){
	g_return_val_if_fail(LF_IS_QUICK_LOOT(self), FALSE);

	if (index >= lf_quick_loot_get_count(self))
		return FALSE;
	if (self->selected != (gint)index) {
		self->selected = (gint)index;
		emit_changed(self);
	}
	return TRUE;
}

gint
lf_quick_loot_cycle(
	LfQuickLoot *self,
	gint         steps
){
	gint count;

	g_return_val_if_fail(LF_IS_QUICK_LOOT(self), -1);

	count = (gint)lf_quick_loot_get_count(self);
	if (count == 0) {
		self->selected = -1;
		return -1;
	}
	clamp_selection(self);
	self->selected = (((self->selected + steps) % count) + count) % count;
	emit_changed(self);
	return self->selected;
}

guint
lf_quick_loot_get_first_row(LfQuickLoot *self)
{
	guint count;
	gint selected;

	g_return_val_if_fail(LF_IS_QUICK_LOOT(self), 0);

	count = lf_quick_loot_get_count(self);
	selected = lf_quick_loot_get_selected(self);
	if (count <= LF_QUICK_LOOT_ROWS || selected < 0)
		return 0;
	/* keep the selection on the last row while scrolling down */
	return (guint)MIN(MAX(selected - (gint)LF_QUICK_LOOT_ROWS + 1, 0), (gint)(count - LF_QUICK_LOOT_ROWS));
}

/* an emptied container is no longer shown */
static void
after_take(LfQuickLoot *self)
{
	if (lf_quick_loot_get_count(self) == 0)
		g_clear_object(&self->container);
	clamp_selection(self);
	emit_changed(self);
}

gboolean
lf_quick_loot_take(LfQuickLoot *self)
{
	g_autoptr(LfItem) item = NULL;
	gint selected;

	g_return_val_if_fail(LF_IS_QUICK_LOOT(self), FALSE);

	selected = lf_quick_loot_get_selected(self);
	if (self->loot == NULL || selected < 0)
		return FALSE;
	item = (LfItem *)g_object_ref(lf_quick_loot_get_item(self, (guint)selected));
	if (!lf_loot_system_take(self->loot, self->container, item))
		return FALSE;
	after_take(self);
	return TRUE;
}

guint
lf_quick_loot_take_all(LfQuickLoot *self)
{
	guint taken;

	g_return_val_if_fail(LF_IS_QUICK_LOOT(self), 0);

	if (self->loot == NULL || self->container == NULL || lf_quick_loot_get_count(self) == 0)
		return 0;
	taken = lf_loot_system_take_all(self->loot, self->container);
	after_take(self);
	return taken;
}

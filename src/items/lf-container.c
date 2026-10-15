/*
 * lf-container.c - a lootable container
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.4's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

#include <string.h>

struct _LfContainer {
	GObject           parent_instance;

	LfContainerKind   kind;
	guint64           load_id;
	gfloat            position[3];
	LfItemCollection *items;     /* owned */
	gchar            *name;
	gint              archive;
	gint              record;
	LfEntity         *entity;    /* weak */
	gboolean          generated;
};

G_DEFINE_FINAL_TYPE(LfContainer, lf_container, G_TYPE_OBJECT)

static void
lf_container_dispose(GObject *object)
{
	LfContainer *self;

	self = LF_CONTAINER(object);
	g_clear_object(&self->items);
	g_clear_weak_pointer(&self->entity);
	G_OBJECT_CLASS(lf_container_parent_class)->dispose(object);
}

static void
lf_container_finalize(GObject *object)
{
	g_free(LF_CONTAINER(object)->name);
	G_OBJECT_CLASS(lf_container_parent_class)->finalize(object);
}

static void
lf_container_class_init(LfContainerClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_container_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_container_finalize;
}

static void
lf_container_init(LfContainer *self)
{
	self->items = lf_item_collection_new();
	self->archive = -1;
}

/* the plain record is the contract's */
LfContainer *
lf_container_new(
	LfContainerKind  kind,
	guint64          load_id,
	const gfloat    *position
){
	LfContainer *self;

	g_return_val_if_fail(position != NULL, NULL);

	self = (LfContainer *)g_object_new(LF_TYPE_CONTAINER, NULL);
	self->kind = kind;
	self->load_id = load_id;
	memcpy(self->position, position, sizeof(gfloat) * 3);
	return self;
}

LfContainerKind
lf_container_get_kind(LfContainer *self)
{
	g_return_val_if_fail(LF_IS_CONTAINER(self), LF_CONTAINER_KIND_RANDOM_TREASURE);

	return self->kind;
}

guint64
lf_container_get_load_id(LfContainer *self)
{
	g_return_val_if_fail(LF_IS_CONTAINER(self), 0);

	return self->load_id;
}

void
lf_container_get_position(
	LfContainer *self,
	gfloat      *out_position
){
	g_return_if_fail(LF_IS_CONTAINER(self));
	g_return_if_fail(out_position != NULL);

	memcpy(out_position, self->position, sizeof(gfloat) * 3);
}

void
lf_container_set_position(
	LfContainer  *self,
	const gfloat *position
){
	g_return_if_fail(LF_IS_CONTAINER(self));
	g_return_if_fail(position != NULL);

	memcpy(self->position, position, sizeof(gfloat) * 3);
}

LfItemCollection *
lf_container_get_items(LfContainer *self)
{
	g_return_val_if_fail(LF_IS_CONTAINER(self), NULL);

	return self->items;
}

const gchar *
lf_container_get_name(LfContainer *self)
{
	g_return_val_if_fail(LF_IS_CONTAINER(self), NULL);

	return self->name;
}

void
lf_container_set_name(
	LfContainer *self,
	const gchar *name
){
	g_return_if_fail(LF_IS_CONTAINER(self));

	g_free(self->name);
	self->name = g_strdup(name);
}

void
lf_container_get_texture(
	LfContainer *self,
	gint        *out_archive,
	gint        *out_record
){
	g_return_if_fail(LF_IS_CONTAINER(self));

	if (out_archive != NULL)
		*out_archive = self->archive;
	if (out_record != NULL)
		*out_record = self->record;
}

void
lf_container_set_texture(
	LfContainer *self,
	gint         archive,
	gint         record
){
	g_return_if_fail(LF_IS_CONTAINER(self));

	self->archive = archive;
	self->record = record;
}

LfEntity *
lf_container_get_entity(LfContainer *self)
{
	g_return_val_if_fail(LF_IS_CONTAINER(self), NULL);

	return self->entity;
}

void
lf_container_set_entity(
	LfContainer *self,
	LfEntity    *entity
){
	g_return_if_fail(LF_IS_CONTAINER(self));

	g_set_weak_pointer(&self->entity, entity);
}

gboolean
lf_container_is_generated(LfContainer *self)
{
	g_return_val_if_fail(LF_IS_CONTAINER(self), FALSE);

	return self->generated;
}

void
lf_container_set_generated(
	LfContainer *self,
	gboolean     generated
){
	g_return_if_fail(LF_IS_CONTAINER(self));

	self->generated = generated;
}

/* M3 contract stub: U3.4 implements it */
GVariant *
lf_container_save_state(LfContainer *self)
{
	g_return_val_if_fail(LF_IS_CONTAINER(self), g_variant_ref_sink(g_variant_new("a{sv}", NULL)));
	return g_variant_ref_sink(g_variant_new("a{sv}", NULL));
}

/* M3 contract stub: U3.4 implements it */
LfContainer *
lf_container_new_from_state(
	LfItemTemplateTable  *templates,
	GVariant             *state,
	GError              **error
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	(void)state;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_container_new_from_state is not implemented yet (M3 unit U3.4)");
	return NULL;
}

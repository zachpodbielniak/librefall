/*
 * lf-container.c - a lootable container
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The record is the M3 contract's (U3.0); U3.4 (items) adds the saved
 * state.  Ports the data part of Daggerfall Unity's DaggerfallLoot (MIT,
 * Copyright (c) 2009-2023 Daggerfall Workshop).  See
 * docs/items/containers.org.
 */

#include "librefall.h"

#include <math.h>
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
	gboolean          remote;    /* M17: the realm's, never saved */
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

void
lf_container_set_remote(
	LfContainer *self,
	gboolean     remote
){
	g_return_if_fail(LF_IS_CONTAINER(self));

	self->remote = remote;
}

gboolean
lf_container_get_remote(LfContainer *self)
{
	g_return_val_if_fail(LF_IS_CONTAINER(self), FALSE);

	return self->remote;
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

/*
 * lf_container_save_state:
 * The record and its items; the corpse entity is not saved (the entity
 * manager restores dead enemies and links their corpses by load id).
 */
GVariant *
lf_container_save_state(LfContainer *self)
{
	g_autoptr(GVariant) items = NULL;
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_CONTAINER(self), NULL);

	items = lf_item_collection_save_state(self->items);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "kind",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_CONTAINER_KIND, (gint)self->kind)));
	g_variant_builder_add(&builder, "{sv}", "load-id", g_variant_new_uint64(self->load_id));
	g_variant_builder_add(&builder, "{sv}", "position",
	                      g_variant_new("(ddd)", (gdouble)self->position[0],
	                                    (gdouble)self->position[1], (gdouble)self->position[2]));
	if (self->name != NULL)
		g_variant_builder_add(&builder, "{sv}", "name", g_variant_new_string(self->name));
	g_variant_builder_add(&builder, "{sv}", "archive", g_variant_new_int32(self->archive));
	g_variant_builder_add(&builder, "{sv}", "record", g_variant_new_int32(self->record));
	g_variant_builder_add(&builder, "{sv}", "generated", g_variant_new_boolean(self->generated));
	g_variant_builder_add(&builder, "{sv}", "items", items);
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * lf_container_new_from_state:
 * Validates the record fields, then restores the items into the new
 * container (whose collection is empty, so a failure drops it whole).
 */
LfContainer *
lf_container_new_from_state(
	LfItemTemplateTable  *templates,
	GVariant             *state,
	GError              **error
){
	g_autoptr(LfContainer) self = NULL;
	g_autoptr(GVariant) items = NULL;
	const gchar *kind_nick;
	const gchar *name;
	gfloat position[3];
	gdouble x;
	gdouble y;
	gdouble z;
	guint64 load_id;
	gint kind;
	gint archive;
	gint record;
	gboolean generated;

	g_return_val_if_fail(templates == NULL || LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(state != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "container state: expected a{sv}, got %s", g_variant_get_type_string(state));
		return NULL;
	}
	if (!g_variant_lookup(state, "kind", "&s", &kind_nick) ||
	    !lf_enum_from_nick(LF_TYPE_CONTAINER_KIND, kind_nick, &kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "container state: bad kind");
		return NULL;
	}
	if (!g_variant_lookup(state, "load-id", "t", &load_id) ||
	    !g_variant_lookup(state, "position", "(ddd)", &x, &y, &z) ||
	    !g_variant_lookup(state, "archive", "i", &archive) ||
	    !g_variant_lookup(state, "record", "i", &record) ||
	    !g_variant_lookup(state, "generated", "b", &generated)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "container state: a field is missing or of the wrong type");
		return NULL;
	}
	if (!isfinite(x) || !isfinite(y) || !isfinite(z)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "container state: bad position");
		return NULL;
	}
	items = g_variant_lookup_value(state, "items", G_VARIANT_TYPE("av"));
	if (items == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "container state: no items");
		return NULL;
	}
	name = NULL;
	if (!g_variant_lookup(state, "name", "&s", &name))
		name = NULL;

	position[0] = (gfloat)x;
	position[1] = (gfloat)y;
	position[2] = (gfloat)z;
	self = lf_container_new((LfContainerKind)kind, load_id, position);
	if (g_variant_n_children(items) > 0) {
		/* items need templates to exist */
		if (templates == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "container %" G_GUINT64_FORMAT ": items but no item templates", load_id);
			return NULL;
		}
		if (!lf_item_collection_restore_state(self->items, templates, items, error)) {
			g_prefix_error(error, "container %" G_GUINT64_FORMAT ": ", load_id);
			return NULL;
		}
	}
	lf_container_set_name(self, name);
	self->archive = archive;
	self->record = record;
	self->generated = generated;
	return (LfContainer *)g_steal_pointer(&self);
}

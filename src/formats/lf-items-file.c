/*
 * lf-items-file.c - item templates from FALL.EXE
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.1's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

/* --- LfItemTemplate (boxed) --- */

LfItemTemplate *
lf_item_template_copy(const LfItemTemplate *self)
{
	LfItemTemplate *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = (LfItemTemplate *)g_memdup2(self, sizeof(LfItemTemplate));
	copy->name = g_strdup(self->name);
	return copy;
}

void
lf_item_template_free(LfItemTemplate *self)
{
	if (self == NULL)
		return;
	g_free(self->name);
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfItemTemplate, lf_item_template, lf_item_template_copy, lf_item_template_free)

/* --- LfItemsFile --- */

struct _LfItemsFile {
	GObject  parent_instance;

	GArray  *templates;   /* LfItemTemplate, names owned */
	gchar   *version;
	gchar   *sha256;
	gint64   offset;
};

G_DEFINE_FINAL_TYPE(LfItemsFile, lf_items_file, G_TYPE_OBJECT)

static void
lf_items_file_finalize(GObject *object)
{
	LfItemsFile *self;
	guint i;

	self = LF_ITEMS_FILE(object);
	for (i = 0; i < self->templates->len; i++)
		g_free(g_array_index(self->templates, LfItemTemplate, i).name);
	g_array_unref(self->templates);
	g_free(self->version);
	g_free(self->sha256);
	G_OBJECT_CLASS(lf_items_file_parent_class)->finalize(object);
}

static void
lf_items_file_class_init(LfItemsFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_items_file_finalize;
}

static void
lf_items_file_init(LfItemsFile *self)
{
	self->templates = g_array_new(FALSE, TRUE, sizeof(LfItemTemplate));
	self->offset = -1;
}

/* M3 contract stub: U3.1 implements it */
LfItemsFile *
lf_items_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	(void)bytes;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_items_file_new_from_bytes is not implemented yet (M3 unit U3.1)");
	return NULL;
}

/* M3 contract stub: U3.1 implements it */
LfItemsFile *
lf_items_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	(void)path;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_items_file_new_from_file is not implemented yet (M3 unit U3.1)");
	return NULL;
}

/* M3 contract stub: U3.1 implements it */
gchar *
lf_items_file_find(LfVfs *vfs)
{
	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	return NULL;
}

/* M3 contract stub: U3.1 implements it */
guint
lf_items_file_get_count(LfItemsFile *self)
{
	g_return_val_if_fail(LF_IS_ITEMS_FILE(self), 0);
	return 0;
}

/* M3 contract stub: U3.1 implements it */
const LfItemTemplate *
lf_items_file_get_template(
	LfItemsFile *self,
	guint        index
){
	g_return_val_if_fail(LF_IS_ITEMS_FILE(self), NULL);
	(void)index;
	return NULL;
}

/* M3 contract stub: U3.1 implements it */
const gchar *
lf_items_file_get_version(LfItemsFile *self)
{
	g_return_val_if_fail(LF_IS_ITEMS_FILE(self), NULL);
	return NULL;
}

/* M3 contract stub: U3.1 implements it */
gint64
lf_items_file_get_offset(LfItemsFile *self)
{
	g_return_val_if_fail(LF_IS_ITEMS_FILE(self), 0);
	return 0;
}

/* M3 contract stub: U3.1 implements it */
const gchar *
lf_items_file_get_sha256(LfItemsFile *self)
{
	g_return_val_if_fail(LF_IS_ITEMS_FILE(self), NULL);
	return NULL;
}

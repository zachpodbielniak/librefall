/*
 * lf-magic-def.c - Daggerfall MAGIC.DEF magic item template reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/MagicItemsFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * File layout:
 *   0   i32 template count
 *   4   templates of 62 bytes:
 *       char[32] name, u8 type, u8 group, u8 group index,
 *       (i8 type, i8 param)[10] enchantments,
 *       i16 uses, i32 value, u8 material
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#define NAME_SIZE (32)

G_DEFINE_ENUM_TYPE(LfMagicItemType, lf_magic_item_type,
	G_DEFINE_ENUM_VALUE(LF_MAGIC_ITEM_TYPE_REGULAR, "regular"),
	G_DEFINE_ENUM_VALUE(LF_MAGIC_ITEM_TYPE_ARTIFACT_CLASS1, "artifact-class1"),
	G_DEFINE_ENUM_VALUE(LF_MAGIC_ITEM_TYPE_ARTIFACT_CLASS2, "artifact-class2"))

G_DEFINE_BOXED_TYPE(LfMagicItemTemplate, lf_magic_item_template,
                    lf_magic_item_template_copy, lf_magic_item_template_free)

LfMagicItemTemplate *
lf_magic_item_template_copy(const LfMagicItemTemplate *item)
{
	LfMagicItemTemplate *copy;

	g_return_val_if_fail(item != NULL, NULL);

	copy = g_new0(LfMagicItemTemplate, 1);
	*copy = *item;
	copy->name = g_strdup(item->name);
	return copy;
}

void
lf_magic_item_template_free(LfMagicItemTemplate *item)
{
	if (item == NULL)
		return;
	g_free(item->name);
	g_free(item);
}

struct _LfMagicDef {
	GObject    parent_instance;

	GPtrArray *templates;   /* LfMagicItemTemplate */
};

G_DEFINE_FINAL_TYPE(LfMagicDef, lf_magic_def, G_TYPE_OBJECT)

static void
lf_magic_def_finalize(GObject *object)
{
	LfMagicDef *self;

	self = LF_MAGIC_DEF(object);
	g_clear_pointer(&self->templates, g_ptr_array_unref);

	G_OBJECT_CLASS(lf_magic_def_parent_class)->finalize(object);
}

static void
lf_magic_def_class_init(LfMagicDefClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_magic_def_finalize;
}

static void
lf_magic_def_init(LfMagicDef *self)
{
	self->templates = g_ptr_array_new_with_free_func((GDestroyNotify)lf_magic_item_template_free);
}

/* ReadNextMagicItem() */
static LfMagicItemTemplate *
read_template(LfBinReader *r)
{
	LfMagicItemTemplate *item;
	g_autofree gchar *name = NULL;
	guint i;

	item = g_new0(LfMagicItemTemplate, 1);
	item->offset = lf_bin_reader_tell(r);
	name = lf_bin_reader_fixed_string(r, NAME_SIZE);
	item->name = g_utf8_make_valid(name != NULL ? name : "", -1);
	item->type = lf_bin_reader_u8(r);
	item->group = lf_bin_reader_u8(r);
	item->group_index = lf_bin_reader_u8(r);
	for (i = 0; i < LF_MAGIC_ITEM_ENCHANTMENT_COUNT; i++) {
		item->enchantment_types[i] = lf_bin_reader_i8(r);
		item->enchantment_params[i] = lf_bin_reader_i8(r);
	}
	item->uses = lf_bin_reader_i16(r);
	item->value = lf_bin_reader_i32(r);
	item->material = lf_bin_reader_u8(r);
	return item;
}

/*
 * parse:
 * ReadMagicItems().  The count is checked against the file size before
 * allocating anything; DFU would throw part-way.  Trailing bytes after
 * the last template are ignored as in DFU.
 */
static gboolean
parse(
	LfMagicDef  *self,
	GBytes      *bytes,
	GError     **error
){
	LfBinReader r;
	const guint8 *data;
	gsize length;
	gint32 count;
	gint32 i;

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	lf_bin_reader_init(&r, data, length);

	count = lf_bin_reader_i32(&r);
	if (!lf_bin_reader_check(&r, "MAGIC.DEF header", error))
		return FALSE;
	if (count < 0 || (gsize)count > lf_bin_reader_remaining(&r) / LF_MAGIC_DEF_RECORD_SIZE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MAGIC.DEF claims %d templates, the file holds %" G_GSIZE_FORMAT,
		            count, lf_bin_reader_remaining(&r) / LF_MAGIC_DEF_RECORD_SIZE);
		return FALSE;
	}

	for (i = 0; i < count; i++)
		g_ptr_array_add(self->templates, read_template(&r));
	return lf_bin_reader_check(&r, "MAGIC.DEF template", error);
}

LfMagicDef *
lf_magic_def_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfMagicDef) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfMagicDef *)g_object_new(LF_TYPE_MAGIC_DEF, NULL);
	if (!parse(self, bytes, error))
		return NULL;
	return (LfMagicDef *)g_steal_pointer(&self);
}

LfMagicDef *
lf_magic_def_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autofree gchar *contents = NULL;
	g_autoptr(GBytes) bytes = NULL;
	gsize length;

	g_return_val_if_fail(path != NULL, NULL);

	if (!g_file_get_contents(path, &contents, &length, error))
		return NULL;
	bytes = g_bytes_new_take(g_steal_pointer(&contents), length);
	return lf_magic_def_new_from_bytes(bytes, error);
}

guint
lf_magic_def_get_count(LfMagicDef *self)
{
	g_return_val_if_fail(LF_IS_MAGIC_DEF(self), 0);
	return self->templates->len;
}

const LfMagicItemTemplate *
lf_magic_def_get_template(
	LfMagicDef *self,
	guint       index
){
	g_return_val_if_fail(LF_IS_MAGIC_DEF(self), NULL);
	if (index >= self->templates->len)
		return NULL;
	return (const LfMagicItemTemplate *)g_ptr_array_index(self->templates, index);
}

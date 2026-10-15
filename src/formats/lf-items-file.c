/*
 * lf-items-file.c - item templates from FALL.EXE
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The record layout (DFItem, ItemsFile.ReadNextItem) and the decoding of
 * a record into a template (ItemsFile.GetItemDescription) are ported from
 * Daggerfall Unity's ItemsFile.cs (MIT):
 *
 *   Copyright (C) 2009-2023 Daggerfall Workshop
 *   http://www.dfworkshop.net, https://github.com/Interkarma/daggerfall-unity
 *   Original Author: Gavin Clayton (interkarma@dfworkshop.net)
 *   (MIT License; full text in docs/licenses.org)
 *
 * The version detection is librefall's own: Daggerfall Unity tries one
 * hard-coded offset and then takes the first "Ruby" in the file; this
 * reader looks the file up in data/tables/fall-exe-versions.yaml first and
 * accepts a scanned table only when it is the single candidate whose 288
 * records all pass structural validation.  See docs/formats/items.org.
 */

#include "librefall.h"

#include <string.h>

#include "formats/lf-bin-reader-private.h"
#include "formats/lf-items-file-private.h"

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

/* --- structural validation --- */

/* the signature record the scan looks for (DFU ItemsFile.rubyString) */
#define LF_ITEMS_SIGNATURE        "Ruby"
#define LF_ITEMS_SIGNATURE_LENGTH (4)

/*
 * Bounds of the structural validation.  They are deliberately loose (the
 * shipped tables use far less: weight <= 100000 quarter-kilograms,
 * properties bits 0, 2, 3, 4) and only exclude what cannot be an item
 * record: negative prices or capacities, undefined property bits, a
 * negative inventory texture.
 */
#define LF_ITEMS_MAX_WEIGHT_UNITS (1000000)
#define LF_ITEMS_PROPERTY_MASK    (0x1f)

/* one raw DFItem record */
typedef struct {
	const guint8 *name;
	gint32        weight_units;
	guint16       hit_points;
	gint32        capacity_or_target;
	gint32        base_price;
	gint16        enchantment_points;
	guint8        rarity;
	guint8        variants;
	guint8        draw_order_or_effect;
	guint8        properties;
	gint16        world_texture;
	gint16        player_texture;
} LfRawItem;

/* reads the record at the reader's position (ItemsFile.ReadNextItem) */
static void
read_raw_item(
	LfBinReader *reader,
	LfRawItem   *item
){
	item->name = lf_bin_reader_bytes(reader, LF_ITEMS_FILE_NAME_SIZE);
	item->weight_units = lf_bin_reader_i32(reader);
	item->hit_points = lf_bin_reader_u16(reader);
	item->capacity_or_target = lf_bin_reader_i32(reader);
	item->base_price = lf_bin_reader_i32(reader);
	item->enchantment_points = lf_bin_reader_i16(reader);
	item->rarity = lf_bin_reader_u8(reader);
	item->variants = lf_bin_reader_u8(reader);
	item->draw_order_or_effect = lf_bin_reader_u8(reader);
	item->properties = lf_bin_reader_u8(reader);
	item->world_texture = lf_bin_reader_i16(reader);
	item->player_texture = lf_bin_reader_i16(reader);
}

/*
 * check_name:
 * 1 .. 23 bytes without control characters, then NUL padding to the
 * end of the field.  Returns NULL when valid, otherwise what is wrong.
 */
static const gchar *
check_name(const guint8 *name)
{
	gsize length;
	gsize i;

	for (length = 0; length < LF_ITEMS_FILE_NAME_SIZE && name[length] != 0; length++) {
		if (name[length] < 0x20 || name[length] == 0x7f)
			return "a control character in the name";
	}
	if (length == 0)
		return "an empty name";
	if (length == LF_ITEMS_FILE_NAME_SIZE)
		return "a name without NUL terminator";
	for (i = length; i < LF_ITEMS_FILE_NAME_SIZE; i++) {
		if (name[i] != 0)
			return "bytes after the name's NUL";
	}
	return NULL;
}

/* the per-record checks; NULL when valid, otherwise the failing field */
static const gchar *
check_item(const LfRawItem *item)
{
	const gchar *problem;

	problem = check_name(item->name);
	if (problem != NULL)
		return problem;
	if (item->weight_units < 0 || item->weight_units > LF_ITEMS_MAX_WEIGHT_UNITS)
		return "weight out of range";
	if (item->capacity_or_target < 0)
		return "negative capacity";
	if (item->base_price < 0)
		return "negative price";
	if (item->enchantment_points < 0)
		return "negative enchantment points";
	if ((item->properties & ~LF_ITEMS_PROPERTY_MASK) != 0)
		return "undefined property bits";
	if (item->player_texture < 0)
		return "negative inventory texture";
	return NULL;
}

/*
 * lf_items_file_validate_table:
 * All LF_ITEMS_FILE_ITEM_COUNT records must fit in the file and pass
 * check_item(); with @require_signature the first one must also be the
 * signature record.
 */
gboolean
lf_items_file_validate_table(
	const guint8  *data,
	gsize          size,
	gint64         offset,
	gboolean       require_signature,
	GError       **error
){
	LfBinReader reader;
	guint i;

	if (offset < 0 || (guint64)offset > (guint64)size ||
	    (guint64)size - (guint64)offset < (guint64)LF_ITEMS_FILE_ITEM_COUNT * LF_ITEMS_FILE_RECORD_SIZE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the item table at offset %" G_GINT64_FORMAT " does not fit in %" G_GSIZE_FORMAT " bytes",
		            offset, size);
		return FALSE;
	}
	if (require_signature &&
	    memcmp(data + offset, LF_ITEMS_SIGNATURE, LF_ITEMS_SIGNATURE_LENGTH + 1) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "no signature record at offset %" G_GINT64_FORMAT, offset);
		return FALSE;
	}

	lf_bin_reader_init(&reader, data, size);
	(void)lf_bin_reader_seek(&reader, (gsize)offset);
	for (i = 0; i < LF_ITEMS_FILE_ITEM_COUNT; i++) {
		LfRawItem item;
		const gchar *problem;

		read_raw_item(&reader, &item);
		if (!lf_bin_reader_ok(&reader)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "item record %u at offset %" G_GINT64_FORMAT " is truncated",
			            i, offset + (gint64)i * LF_ITEMS_FILE_RECORD_SIZE);
			return FALSE;
		}
		problem = check_item(&item);
		if (problem != NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "item record %u at offset %" G_GINT64_FORMAT ": %s",
			            i, offset + (gint64)i * LF_ITEMS_FILE_RECORD_SIZE, problem);
			return FALSE;
		}
	}
	return TRUE;
}

/* --- decoding (ItemsFile.GetItemDescription) --- */

/*
 * split_texture:
 * The 16-bit texture fields hold archive << 7 | record.  DFU shifts the
 * signed Int16 arithmetically, so a negative world texture gives a
 * negative archive; the floor division reproduces that portably.
 */
static void
split_texture(
	gint16  value,
	gint   *out_archive,
	gint   *out_record
){
	gint v;

	v = (gint)value;
	*out_record = v & 0x7f;
	*out_archive = (v - *out_record) / 128;
}

/* decodes all templates of a validated table into @self */
static void
decode_templates(
	LfItemsFile  *self,
	const guint8 *data,
	gsize         size,
	gint64        offset
){
	LfBinReader reader;
	guint i;

	lf_bin_reader_init(&reader, data, size);
	(void)lf_bin_reader_seek(&reader, (gsize)offset);
	g_array_set_size(self->templates, 0);
	for (i = 0; i < LF_ITEMS_FILE_ITEM_COUNT; i++) {
		LfItemTemplate entry;
		LfRawItem item;
		gsize length;

		memset(&entry, 0, sizeof(entry));
		entry.file_offset = offset + (gint64)i * LF_ITEMS_FILE_RECORD_SIZE;
		read_raw_item(&reader, &item);

		for (length = 0; length < LF_ITEMS_FILE_NAME_SIZE && item.name[length] != 0; length++)
			;
		entry.index = (gint)i;
		entry.name = g_utf8_make_valid((const gchar *)item.name, (gssize)length);
		entry.base_weight = (gdouble)item.weight_units * 0.25;
		entry.hit_points = (gint)item.hit_points;
		entry.capacity_or_target = (gint)item.capacity_or_target;
		entry.base_price = (gint)item.base_price;
		entry.enchantment_points = (gint)item.enchantment_points;
		entry.rarity = item.rarity;
		entry.variants = item.variants;
		entry.draw_order_or_effect = item.draw_order_or_effect;
		entry.properties = item.properties;
		entry.is_blunt_weapon = ((item.properties >> 4) & 1) != 0;
		entry.is_liquid = ((item.properties >> 3) & 1) != 0;
		entry.is_one_handed = ((item.properties >> 2) & 1) != 0;
		entry.is_ingredient = (item.properties & 1) != 0;
		split_texture(item.world_texture, &entry.world_texture_archive,
		              &entry.world_texture_record);
		split_texture(item.player_texture, &entry.player_texture_archive,
		              &entry.player_texture_record);
		g_array_append_val(self->templates, entry);
	}
}

/* --- version detection --- */

/* an integer of any GVariant integer type */
static gboolean
variant_to_int64(
	GVariant *value,
	gint64   *out
){
	if (value == NULL)
		return FALSE;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		*out = g_variant_get_int64(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT64))
		*out = (gint64)g_variant_get_uint64(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT32))
		*out = (gint64)g_variant_get_int32(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32))
		*out = (gint64)g_variant_get_uint32(value);
	else
		return FALSE;
	return TRUE;
}

/* @value with any number of `v` boxes removed (transfer full) */
static GVariant *
unbox(GVariant *value)
{
	GVariant *current;

	current = g_variant_ref(value);
	while (g_variant_is_of_type(current, G_VARIANT_TYPE_VARIANT)) {
		GVariant *inner;

		inner = g_variant_get_variant(current);
		g_variant_unref(current);
		current = inner;
	}
	return current;
}

/*
 * find_version_row:
 * Step 1: the row whose size and SHA-256 equal the file's.  Returns
 * TRUE with the row's name and offset; rows lacking a key, or not
 * mappings, are skipped.
 */
static gboolean
find_version_row(
	GVariant     *versions,
	gsize         size,
	const gchar  *sha256,
	gchar       **out_name,
	gint64       *out_offset
){
	g_autoptr(GVariant) list = NULL;
	gsize i;

	if (versions == NULL)
		return FALSE;
	list = unbox(versions);
	if (!g_variant_is_container(list) || g_variant_is_of_type(list, G_VARIANT_TYPE_VARDICT))
		return FALSE;
	for (i = 0; i < g_variant_n_children(list); i++) {
		g_autoptr(GVariant) child = NULL;
		g_autoptr(GVariant) row = NULL;
		g_autoptr(GVariant) v_size = NULL;
		g_autoptr(GVariant) v_offset = NULL;
		const gchar *name;
		const gchar *digest;
		gint64 row_size;
		gint64 row_offset;

		child = g_variant_get_child_value(list, i);
		row = unbox(child);
		if (!g_variant_is_of_type(row, G_VARIANT_TYPE_VARDICT))
			continue;
		if (!g_variant_lookup(row, "name", "&s", &name) ||
		    !g_variant_lookup(row, "sha256", "&s", &digest))
			continue;
		v_size = g_variant_lookup_value(row, "size", NULL);
		v_offset = g_variant_lookup_value(row, "offset", NULL);
		if (!variant_to_int64(v_size, &row_size) || !variant_to_int64(v_offset, &row_offset))
			continue;
		if (row_size < 0 || (guint64)row_size != (guint64)size ||
		    g_ascii_strcasecmp(digest, sha256) != 0)
			continue;
		*out_name = g_strdup(name);
		*out_offset = row_offset;
		return TRUE;
	}
	return FALSE;
}

/*
 * scan_signature:
 * Step 2: every "Ruby" NUL-terminated name that starts a fully valid
 * table is a candidate.  Returns the number of candidates (the offset
 * of the first in @out_offset); the caller accepts exactly one.
 */
static guint
scan_signature(
	const guint8 *data,
	gsize         size,
	gint64       *out_offset
){
	const guint8 *p;
	const guint8 *end;
	guint candidates;

	candidates = 0;
	p = data;
	end = data + size;
	while (p < end) {
		const guint8 *hit;

		hit = (const guint8 *)memmem(p, (gsize)(end - p), LF_ITEMS_SIGNATURE,
		                             LF_ITEMS_SIGNATURE_LENGTH + 1);
		if (hit == NULL)
			break;
		if (lf_items_file_validate_table(data, size, (gint64)(hit - data), TRUE, NULL)) {
			if (candidates == 0)
				*out_offset = (gint64)(hit - data);
			candidates++;
		}
		p = hit + 1;
	}
	return candidates;
}

/*
 * lf_items_file_new_from_bytes_with_versions:
 * (1) version table by size and SHA-256 (a matching row whose table
 * does not validate is LF_ERROR_INVALID_DATA: the file is known but
 * damaged), (2) the signature scan accepting exactly one candidate,
 * (3) LF_ERROR_UNKNOWN_VERSION.
 */
LfItemsFile *
lf_items_file_new_from_bytes_with_versions(
	GBytes    *bytes,
	GVariant  *versions,
	GError   **error
){
	g_autoptr(LfItemsFile) self = NULL;
	g_autofree gchar *sha256 = NULL;
	g_autofree gchar *version = NULL;
	g_autoptr(GError) local = NULL;
	const guint8 *data;
	gsize size;
	gint64 offset;
	guint candidates;

	g_return_val_if_fail(bytes != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	data = (const guint8 *)g_bytes_get_data(bytes, &size);
	sha256 = g_compute_checksum_for_bytes(G_CHECKSUM_SHA256, bytes);
	offset = -1;

	if (find_version_row(versions, size, sha256, &version, &offset)) {
		if (!lf_items_file_validate_table(data, size, offset, FALSE, &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "FALL.EXE version %s: %s", version, local->message);
			return NULL;
		}
	} else {
		candidates = scan_signature(data, size, &offset);
		if (candidates != 1) {
			g_set_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION,
			            "unknown FALL.EXE (%" G_GSIZE_FORMAT " bytes, SHA-256 %s): %s",
			            size, sha256,
			            candidates == 0 ? "no valid item table found"
			                            : "several candidate item tables, refusing to guess");
			return NULL;
		}
		version = g_strdup(LF_ITEMS_FILE_VERSION_SCANNED);
	}

	self = (LfItemsFile *)g_object_new(LF_TYPE_ITEMS_FILE, NULL);
	self->version = (gchar *)g_steal_pointer(&version);
	self->sha256 = (gchar *)g_steal_pointer(&sha256);
	self->offset = offset;
	decode_templates(self, data, size, offset);
	return (LfItemsFile *)g_steal_pointer(&self);
}

/* the built-in version table's rows; NULL while LfTables has none */
LfItemsFile *
lf_items_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(GVariant) versions = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	versions = lf_tables_lookup(lf_tables_get_default(), "fall-exe-versions", "versions");
	return lf_items_file_new_from_bytes_with_versions(bytes, versions, error);
}

/* lf_items_file_new_from_file: read failures are LF_ERROR_IO */
LfItemsFile *
lf_items_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(path != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	mapped = g_mapped_file_new(path, FALSE, &local);
	if (mapped == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s", local->message);
		return NULL;
	}
	bytes = g_mapped_file_get_bytes(mapped);
	return lf_items_file_new_from_bytes(bytes, error);
}

/* a regular file named FALL.EXE (any case) inside @dir, or NULL */
static gchar *
find_fall_exe_in(const gchar *dir)
{
	gchar *path;

	path = lf_fs_find_child_ci(dir, "FALL.EXE");
	if (path != NULL && !g_file_test(path, G_FILE_TEST_IS_REGULAR))
		g_clear_pointer(&path, g_free);
	return path;
}

/* beside ARENA2 (the DAGGER directory) first, then inside ARENA2 */
gchar *
lf_items_file_find(LfVfs *vfs)
{
	g_autofree gchar *parent = NULL;
	const gchar *arena2;
	gchar *path;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);

	arena2 = lf_vfs_get_arena2_path(vfs);
	if (arena2 == NULL)
		return NULL;
	parent = g_path_get_dirname(arena2);
	path = find_fall_exe_in(parent);
	if (path == NULL)
		path = find_fall_exe_in(arena2);
	return path;
}

guint
lf_items_file_get_count(LfItemsFile *self)
{
	g_return_val_if_fail(LF_IS_ITEMS_FILE(self), 0);
	return self->templates->len;
}

const LfItemTemplate *
lf_items_file_get_template(
	LfItemsFile *self,
	guint        index
){
	g_return_val_if_fail(LF_IS_ITEMS_FILE(self), NULL);

	if (index >= self->templates->len)
		return NULL;
	return &g_array_index(self->templates, LfItemTemplate, index);
}

const gchar *
lf_items_file_get_version(LfItemsFile *self)
{
	g_return_val_if_fail(LF_IS_ITEMS_FILE(self), NULL);
	return self->version;
}

gint64
lf_items_file_get_offset(LfItemsFile *self)
{
	g_return_val_if_fail(LF_IS_ITEMS_FILE(self), -1);
	return self->offset;
}

const gchar *
lf_items_file_get_sha256(LfItemsFile *self)
{
	g_return_val_if_fail(LF_IS_ITEMS_FILE(self), NULL);
	return self->sha256;
}

/*
 * lf-blocks-file.c - BLOCKS.BSA city and dungeon block archive reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/BlocksFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * BLOCKS.BSA is a name-directory BSA; the record extension selects the
 * decoder (.RMB city block, .RDB dungeon block, .RDI raw data).  The
 * record decoders live in lf-block.c; this file owns the archive, the
 * name and type lookups, and a per-index cache of decoded blocks.
 */

#include "librefall.h"

#include <string.h>

#define BLOCKS_ALT_PREFIX_LEN (4)
#define BLOCKS_ALT_SUFFIX_LEN (6)

G_DEFINE_ENUM_TYPE(LfBlockType, lf_block_type,
	G_DEFINE_ENUM_VALUE(LF_BLOCK_TYPE_UNKNOWN, "unknown"),
	G_DEFINE_ENUM_VALUE(LF_BLOCK_TYPE_RMB, "rmb"),
	G_DEFINE_ENUM_VALUE(LF_BLOCK_TYPE_RDB, "rdb"),
	G_DEFINE_ENUM_VALUE(LF_BLOCK_TYPE_RDI, "rdi"))

struct _LfBlocksFile {
	GObject      parent_instance;

	LfBsaFile   *bsa;
	GMutex       lock;        /* guards both caches */
	GHashTable  *rmb_cache;   /* GUINT_TO_POINTER(index) -> LfRmbBlock */
	GHashTable  *rdb_cache;   /* GUINT_TO_POINTER(index) -> LfRdbBlock */
};

G_DEFINE_FINAL_TYPE(LfBlocksFile, lf_blocks_file, G_TYPE_OBJECT)

static void
lf_blocks_file_finalize(GObject *object)
{
	LfBlocksFile *self;

	self = LF_BLOCKS_FILE(object);
	g_clear_object(&self->bsa);
	g_clear_pointer(&self->rmb_cache, g_hash_table_unref);
	g_clear_pointer(&self->rdb_cache, g_hash_table_unref);
	g_mutex_clear(&self->lock);

	G_OBJECT_CLASS(lf_blocks_file_parent_class)->finalize(object);
}

static void
lf_blocks_file_class_init(LfBlocksFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_blocks_file_finalize;
}

static void
lf_blocks_file_init(LfBlocksFile *self)
{
	g_mutex_init(&self->lock);
	self->rmb_cache = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                        (GDestroyNotify)lf_rmb_block_unref);
	self->rdb_cache = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                        (GDestroyNotify)lf_rdb_block_unref);
}

/* TRUE when @name ends in @suffix, ignoring ASCII case */
static gboolean
has_suffix_nocase(
	const gchar *name,
	const gchar *suffix
){
	gsize n;
	gsize s;

	n = strlen(name);
	s = strlen(suffix);
	if (s > n)
		return FALSE;
	return g_ascii_strcasecmp(name + n - s, suffix) == 0;
}

/*
 * lf_block_type_from_name:
 * DFU GetBlockType tests EndsWith(".RMB") etc. case-sensitively; case
 * is ignored here to match the archive's case-insensitive lookups.
 */
LfBlockType
lf_block_type_from_name(const gchar *block_name)
{
	g_return_val_if_fail(block_name != NULL, LF_BLOCK_TYPE_UNKNOWN);

	if (has_suffix_nocase(block_name, ".RMB"))
		return LF_BLOCK_TYPE_RMB;
	if (has_suffix_nocase(block_name, ".RDB"))
		return LF_BLOCK_TYPE_RDB;
	if (has_suffix_nocase(block_name, ".RDI"))
		return LF_BLOCK_TYPE_RDI;
	return LF_BLOCK_TYPE_UNKNOWN;
}

LfBlocksFile *
lf_blocks_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfBlocksFile) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfBlocksFile *)g_object_new(LF_TYPE_BLOCKS_FILE, NULL);
	self->bsa = lf_bsa_file_new_from_bytes(bytes, "BLOCKS.BSA", error);
	if (self->bsa == NULL)
		return NULL;

	if (lf_bsa_file_get_directory_type(self->bsa) != LF_BSA_DIRECTORY_NAME) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "BLOCKS.BSA must use a name directory");
		return NULL;
	}

	return (LfBlocksFile *)g_steal_pointer(&self);
}

LfBlocksFile *
lf_blocks_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;

	g_return_val_if_fail(path != NULL, NULL);

	mapped = g_mapped_file_new(path, FALSE, error);
	if (mapped == NULL)
		return NULL;

	/* the GBytes keeps the mapping alive for the archive's lifetime */
	bytes = g_mapped_file_get_bytes(mapped);
	return lf_blocks_file_new_from_bytes(bytes, error);
}

LfBsaFile *
lf_blocks_file_get_bsa(LfBlocksFile *self)
{
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(self), NULL);
	return self->bsa;
}

guint
lf_blocks_file_get_count(LfBlocksFile *self)
{
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(self), 0);
	return lf_bsa_file_get_count(self->bsa);
}

const gchar *
lf_blocks_file_get_block_name(
	LfBlocksFile *self,
	guint         index
){
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(self), NULL);
	return lf_bsa_file_get_record_name(self->bsa, index);
}

gboolean
lf_blocks_file_find_block(
	LfBlocksFile *self,
	const gchar  *name,
	guint        *out_index
){
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	return lf_bsa_file_find_by_name(self->bsa, name, out_index);
}

/*
 * lf_blocks_file_check_name:
 * DFU CheckName + SearchAlternateRMBName.  DFU throws on names shorter
 * than 6 characters (Substring); NULL is returned instead.  The scan
 * keeps the last match, as DFU does.
 */
const gchar *
lf_blocks_file_check_name(
	LfBlocksFile *self,
	const gchar  *name
){
	const gchar *found;
	gsize name_len;
	guint index;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	if (lf_bsa_file_find_by_name(self->bsa, name, &index))
		return lf_bsa_file_get_record_name(self->bsa, index);

	name_len = strlen(name);
	if (name_len < BLOCKS_ALT_SUFFIX_LEN)
		return NULL;

	found = NULL;
	count = lf_bsa_file_get_count(self->bsa);
	for (i = 0; i < count; i++) {
		const gchar *test;
		gsize test_len;

		test = lf_bsa_file_get_record_name(self->bsa, i);
		test_len = strlen(test);
		if (test_len < BLOCKS_ALT_PREFIX_LEN || test_len < BLOCKS_ALT_SUFFIX_LEN)
			continue;
		if (g_ascii_strncasecmp(test, name, BLOCKS_ALT_PREFIX_LEN) == 0 &&
		    g_ascii_strcasecmp(test + test_len - BLOCKS_ALT_SUFFIX_LEN,
		                       name + name_len - BLOCKS_ALT_SUFFIX_LEN) == 0)
			found = test;
	}
	return found;
}

LfBlockType
lf_blocks_file_get_block_type(
	LfBlocksFile *self,
	guint         index
){
	const gchar *name;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(self), LF_BLOCK_TYPE_UNKNOWN);

	name = lf_bsa_file_get_record_name(self->bsa, index);
	if (name == NULL)
		return LF_BLOCK_TYPE_UNKNOWN;
	return lf_block_type_from_name(name);
}

/*
 * record_of_type:
 * Fetches record @index after checking that it exists and has type
 * @want; sets NOT_FOUND or UNSUPPORTED otherwise.
 */
static GBytes *
record_of_type(
	LfBlocksFile  *self,
	guint          index,
	LfBlockType    want,
	const gchar   *want_name,
	GError       **error
){
	const gchar *name;

	name = lf_bsa_file_get_record_name(self->bsa, index);
	if (name == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "BLOCKS.BSA has no record %u", index);
		return NULL;
	}
	if (lf_block_type_from_name(name) != want) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "BLOCKS.BSA record %u (%s) is not an %s block",
		            index, name, want_name);
		return NULL;
	}
	return lf_bsa_file_get_record(self->bsa, index);
}

/*
 * lf_blocks_file_get_rmb / _get_rdb:
 * Decoding happens outside the lock; if two threads race on the same
 * index the first insert wins and the loser's copy is dropped.
 */
LfRmbBlock *
lf_blocks_file_get_rmb(
	LfBlocksFile  *self,
	guint          index,
	GError       **error
){
	g_autoptr(GBytes) record = NULL;
	LfRmbBlock *block;
	LfRmbBlock *cached;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(self), NULL);

	g_mutex_lock(&self->lock);
	cached = (LfRmbBlock *)g_hash_table_lookup(self->rmb_cache, GUINT_TO_POINTER(index));
	if (cached != NULL)
		lf_rmb_block_ref(cached);
	g_mutex_unlock(&self->lock);
	if (cached != NULL)
		return cached;

	record = record_of_type(self, index, LF_BLOCK_TYPE_RMB, "RMB", error);
	if (record == NULL)
		return NULL;
	block = lf_rmb_block_new_from_bytes(record, lf_bsa_file_get_record_name(self->bsa, index), error);
	if (block == NULL)
		return NULL;

	g_mutex_lock(&self->lock);
	cached = (LfRmbBlock *)g_hash_table_lookup(self->rmb_cache, GUINT_TO_POINTER(index));
	if (cached != NULL) {
		lf_rmb_block_unref(block);
		block = lf_rmb_block_ref(cached);
	} else {
		g_hash_table_insert(self->rmb_cache, GUINT_TO_POINTER(index), lf_rmb_block_ref(block));
	}
	g_mutex_unlock(&self->lock);
	return block;
}

LfRdbBlock *
lf_blocks_file_get_rdb(
	LfBlocksFile  *self,
	guint          index,
	GError       **error
){
	g_autoptr(GBytes) record = NULL;
	LfRdbBlock *block;
	LfRdbBlock *cached;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(self), NULL);

	g_mutex_lock(&self->lock);
	cached = (LfRdbBlock *)g_hash_table_lookup(self->rdb_cache, GUINT_TO_POINTER(index));
	if (cached != NULL)
		lf_rdb_block_ref(cached);
	g_mutex_unlock(&self->lock);
	if (cached != NULL)
		return cached;

	record = record_of_type(self, index, LF_BLOCK_TYPE_RDB, "RDB", error);
	if (record == NULL)
		return NULL;
	block = lf_rdb_block_new_from_bytes(record, lf_bsa_file_get_record_name(self->bsa, index),
	                                    (gint)index, error);
	if (block == NULL)
		return NULL;

	g_mutex_lock(&self->lock);
	cached = (LfRdbBlock *)g_hash_table_lookup(self->rdb_cache, GUINT_TO_POINTER(index));
	if (cached != NULL) {
		lf_rdb_block_unref(block);
		block = lf_rdb_block_ref(cached);
	} else {
		g_hash_table_insert(self->rdb_cache, GUINT_TO_POINTER(index), lf_rdb_block_ref(block));
	}
	g_mutex_unlock(&self->lock);
	return block;
}

GBytes *
lf_blocks_file_get_rdi(
	LfBlocksFile  *self,
	guint          index,
	GError       **error
){
	g_autoptr(GBytes) record = NULL;
	gsize size;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(self), NULL);

	record = record_of_type(self, index, LF_BLOCK_TYPE_RDI, "RDI", error);
	if (record == NULL)
		return NULL;

	size = g_bytes_get_size(record);
	if (size <= LF_BLOCKS_RDI_SIZE)
		return (GBytes *)g_steal_pointer(&record);
	return g_bytes_new_from_bytes(record, 0, LF_BLOCKS_RDI_SIZE);
}

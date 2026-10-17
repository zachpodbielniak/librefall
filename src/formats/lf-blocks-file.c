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
 *
 * M9 (U9.5): with a world-data registry attached
 * (lf_blocks_file_set_world_data()) the archive is seen through it, as
 * Daggerfall Unity's BlocksFile sees WorldDataReplacement: a block an
 * override names but BLOCKS.BSA lacks gets an index past the archive's
 * count the first time it is looked up (indices are never reused, so a
 * cached index stays valid), and every block is served as
 * lf_world_data_resolve_rmb() / the RDB override says.  The caches are
 * dropped whenever the registry changes.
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

	/* M9 (U9.5): world-data overrides; the lock guards these too */
	LfWorldData *world_data;  /* owned, nullable */
	gulong       changed_id;
	GPtrArray   *new_names;   /* gchar*, block count + i is new_names[i] */
};

G_DEFINE_FINAL_TYPE(LfBlocksFile, lf_blocks_file, G_TYPE_OBJECT)

static void
lf_blocks_file_finalize(GObject *object)
{
	LfBlocksFile *self;

	self = LF_BLOCKS_FILE(object);
	lf_blocks_file_set_world_data(self, NULL);
	g_ptr_array_unref(self->new_names);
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
	self->new_names = g_ptr_array_new_with_free_func(g_free);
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
	const gchar *name;
	guint count;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(self), NULL);

	count = lf_bsa_file_get_count(self->bsa);
	if (index < count)
		return lf_bsa_file_get_record_name(self->bsa, index);

	/* DFU GetNewDFBlockName: a block only world data has; the strings
	 * live as long as the file (never removed) */
	g_mutex_lock(&self->lock);
	name = index - count < self->new_names->len
	       ? (const gchar *)g_ptr_array_index(self->new_names, index - count) : NULL;
	g_mutex_unlock(&self->lock);
	return name;
}

/*
 * find_new_block:
 * DFU GetNewDFBlockIndex + AssignNextIndex: the index of a block that
 * BLOCKS.BSA lacks but an active override names, assigned on first use.
 */
static gboolean
find_new_block(
	LfBlocksFile *self,
	const gchar  *name,
	guint        *out_index
){
	LfWorldData *world_data;
	gboolean found;
	guint i;

	g_mutex_lock(&self->lock);
	world_data = self->world_data != NULL ? (LfWorldData *)g_object_ref(self->world_data) : NULL;
	g_mutex_unlock(&self->lock);
	if (world_data == NULL)
		return FALSE;

	found = lf_world_data_has_block(world_data, name);
	g_object_unref(world_data);
	if (!found)
		return FALSE;

	g_mutex_lock(&self->lock);
	for (i = 0; i < self->new_names->len; i++) {
		if (g_ascii_strcasecmp((const gchar *)g_ptr_array_index(self->new_names, i), name) == 0)
			break;
	}
	if (i == self->new_names->len) {
		g_ptr_array_add(self->new_names, g_ascii_strup(name, -1));
		g_debug("BLOCKS.BSA: new block %s from world data (index %u)", name,
		        lf_bsa_file_get_count(self->bsa) + i);
	}
	g_mutex_unlock(&self->lock);
	if (out_index != NULL)
		*out_index = lf_bsa_file_get_count(self->bsa) + i;
	return TRUE;
}

gboolean
lf_blocks_file_find_block(
	LfBlocksFile *self,
	const gchar  *name,
	guint        *out_index
){
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	if (lf_bsa_file_find_by_name(self->bsa, name, out_index))
		return TRUE;
	return find_new_block(self, name, out_index);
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
	/* a new block from world data is found by its exact name */
	if (find_new_block(self, name, &index))
		return lf_blocks_file_get_block_name(self, index);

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

	name = lf_blocks_file_get_block_name(self, index);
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

/* the attached registry, referenced, or NULL */
static LfWorldData *
world_data_ref(LfBlocksFile *self)
{
	LfWorldData *world_data;

	g_mutex_lock(&self->lock);
	world_data = self->world_data != NULL ? (LfWorldData *)g_object_ref(self->world_data) : NULL;
	g_mutex_unlock(&self->lock);
	return world_data;
}

/* the ref/unref pair of the blocks one cache holds */
typedef struct {
	gpointer (*ref)(gpointer);
	void     (*unref)(gpointer);
} CacheOps;

static gpointer
rmb_ref(gpointer block)
{
	return lf_rmb_block_ref((LfRmbBlock *)block);
}

static void
rmb_unref(gpointer block)
{
	lf_rmb_block_unref((LfRmbBlock *)block);
}

static gpointer
rdb_ref(gpointer block)
{
	return lf_rdb_block_ref((LfRdbBlock *)block);
}

static void
rdb_unref(gpointer block)
{
	lf_rdb_block_unref((LfRdbBlock *)block);
}

static const CacheOps rmb_ops = { rmb_ref, rmb_unref };
static const CacheOps rdb_ops = { rdb_ref, rdb_unref };

/*
 * cache_lookup / cache_store:
 * The per-index caches.  Storing keeps the first block when two threads
 * raced on the same index (the loser's copy is dropped).
 */
static gpointer
cache_lookup(
	LfBlocksFile   *self,
	GHashTable     *cache,
	guint           index,
	const CacheOps *ops
){
	gpointer cached;

	g_mutex_lock(&self->lock);
	cached = g_hash_table_lookup(cache, GUINT_TO_POINTER(index));
	if (cached != NULL)
		ops->ref(cached);
	g_mutex_unlock(&self->lock);
	return cached;
}

static gpointer
cache_store(
	LfBlocksFile   *self,
	GHashTable     *cache,
	guint           index,
	gpointer        block,
	const CacheOps *ops
){
	gpointer cached;

	g_mutex_lock(&self->lock);
	cached = g_hash_table_lookup(cache, GUINT_TO_POINTER(index));
	if (cached != NULL) {
		ops->unref(block);
		block = ops->ref(cached);
	} else {
		g_hash_table_insert(cache, GUINT_TO_POINTER(index), ops->ref(block));
	}
	g_mutex_unlock(&self->lock);
	return block;
}

/*
 * lf_blocks_file_get_rmb / _get_rdb:
 * Decoding happens outside the lock; if two threads race on the same
 * index the first insert wins and the loser's copy is dropped.  With
 * world data, DFU BlocksFile.GetBlock: the override (or the classic
 * block with its building overrides) instead of the record.
 */
LfRmbBlock *
lf_blocks_file_get_rmb(
	LfBlocksFile  *self,
	guint          index,
	GError       **error
){
	g_autoptr(GBytes) record = NULL;
	g_autoptr(LfWorldData) world_data = NULL;
	g_autoptr(LfRmbBlock) classic = NULL;
	LfRmbBlock *block;
	const gchar *name;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(self), NULL);

	block = (LfRmbBlock *)cache_lookup(self, self->rmb_cache, index, &rmb_ops);
	if (block != NULL)
		return block;

	world_data = world_data_ref(self);
	name = lf_blocks_file_get_block_name(self, index);
	if (index < lf_bsa_file_get_count(self->bsa) || world_data == NULL) {
		record = record_of_type(self, index, LF_BLOCK_TYPE_RMB, "RMB", error);
		if (record == NULL)
			return NULL;
		classic = lf_rmb_block_new_from_bytes(record, name, error);
		if (classic == NULL)
			return NULL;
	}

	if (world_data != NULL) {
		block = name != NULL ? lf_world_data_resolve_rmb(world_data, name, classic) : NULL;
		if (block == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "BLOCKS.BSA has no RMB block %u", index);
			return NULL;
		}
	} else {
		block = (LfRmbBlock *)g_steal_pointer(&classic);
	}

	return (LfRmbBlock *)cache_store(self, self->rmb_cache, index, block, &rmb_ops);
}

LfRdbBlock *
lf_blocks_file_get_rdb(
	LfBlocksFile  *self,
	guint          index,
	GError       **error
){
	g_autoptr(GBytes) record = NULL;
	g_autoptr(LfWorldData) world_data = NULL;
	LfRdbBlock *block;
	const gchar *name;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(self), NULL);

	block = (LfRdbBlock *)cache_lookup(self, self->rdb_cache, index, &rdb_ops);
	if (block != NULL)
		return block;

	/* DFU GetDFBlockReplacementData: an RDB override replaces the record */
	world_data = world_data_ref(self);
	name = lf_blocks_file_get_block_name(self, index);
	block = world_data != NULL && name != NULL ? lf_world_data_lookup_rdb(world_data, name) : NULL;
	if (block == NULL) {
		record = record_of_type(self, index, LF_BLOCK_TYPE_RDB, "RDB", error);
		if (record == NULL)
			return NULL;
		block = lf_rdb_block_new_from_bytes(record, name, (gint)index, error);
		if (block == NULL)
			return NULL;
	}

	return (LfRdbBlock *)cache_store(self, self->rdb_cache, index, block, &rdb_ops);
}

/* LfWorldData::changed: what was served may differ now */
static void
on_world_data_changed(
	LfWorldData *world_data,
	gpointer     user_data
){
	LfBlocksFile *self;

	(void)world_data;
	self = LF_BLOCKS_FILE(user_data);
	g_mutex_lock(&self->lock);
	g_hash_table_remove_all(self->rmb_cache);
	g_hash_table_remove_all(self->rdb_cache);
	g_mutex_unlock(&self->lock);
}

void
lf_blocks_file_set_world_data(
	LfBlocksFile *self,
	LfWorldData  *world_data
){
	LfWorldData *old;
	gulong old_id;

	g_return_if_fail(LF_IS_BLOCKS_FILE(self));
	g_return_if_fail(world_data == NULL || LF_IS_WORLD_DATA(world_data));

	g_mutex_lock(&self->lock);
	old = self->world_data;
	old_id = self->changed_id;
	self->world_data = world_data != NULL ? (LfWorldData *)g_object_ref(world_data) : NULL;
	self->changed_id = 0;
	g_hash_table_remove_all(self->rmb_cache);
	g_hash_table_remove_all(self->rdb_cache);
	g_mutex_unlock(&self->lock);

	if (old != NULL) {
		g_signal_handler_disconnect(old, old_id);
		g_object_unref(old);
	}
	if (world_data != NULL)
		self->changed_id = g_signal_connect(world_data, "changed",
		                                    G_CALLBACK(on_world_data_changed), self);
}

LfWorldData *
lf_blocks_file_get_world_data(LfBlocksFile *self)
{
	g_return_val_if_fail(LF_IS_BLOCKS_FILE(self), NULL);
	return self->world_data;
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

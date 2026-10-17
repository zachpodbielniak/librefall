/*
 * lf-unity-bundle.c - UnityFS asset bundle container reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Layout (big endian), from the public descriptions of the format:
 *
 *   "UnityFS\0", format version (u32), player version (cstring),
 *   editor revision (cstring), file size (u64), compressed and
 *   uncompressed blocks info size (u32 each), flags (u32: bits 0-5 the
 *   blocks info compression, 0x40 info and directory combined, 0x80
 *   info at the end of the file, 0x200 data padded to 16)
 *   format >= 7: padding to 16
 *   blocks info (maybe compressed): 16-byte hash, block count, per block
 *   uncompressed size (u32), compressed size (u32), flags (u16, bits 0-5
 *   compression); node count, per node offset (u64), size (u64), flags
 *   (u32), path (cstring)
 *   the data blocks, back to back; nodes are ranges of their
 *   concatenated uncompressed contents.
 */

#include "librefall.h"
#include "formats/lf-unity-private.h"

#include <string.h>

#define FLAG_COMPRESSION_MASK (0x3f)
#define FLAG_INFO_AT_END      (0x80)
#define FLAG_DATA_PADDED      (0x200)

/* sanity bounds against hostile headers */
#define MAX_BLOCKS (1u << 20)
#define MAX_NODES  (1u << 16)

typedef struct {
	guint64 file_offset;  /* of the stored block */
	guint32 stored_size;
	guint32 size;
	guint64 data_offset;  /* in the uncompressed stream */
	guint   compression;
} Block;

typedef struct {
	guint64  offset;
	guint64  size;
	guint32  flags;
	gchar   *path;
} Node;

struct _LfUnityBundle {
	GObject  parent_instance;

	GBytes  *data;
	guint    version;
	gchar   *unity_version;
	gchar   *unity_revision;
	GArray  *blocks;   /* Block */
	GArray  *nodes;    /* Node */
	guint64  total;    /* uncompressed stream size */

	/* the last decompressed block (bundles are read block by block) */
	gint     cached_block;
	GBytes  *cached;
};

G_DEFINE_FINAL_TYPE(LfUnityBundle, lf_unity_bundle, G_TYPE_OBJECT)

static void
node_clear(gpointer data)
{
	g_free(((Node *)data)->path);
}

static void
lf_unity_bundle_finalize(GObject *object)
{
	LfUnityBundle *self;

	self = LF_UNITY_BUNDLE(object);
	if (self->data != NULL)
		g_bytes_unref(self->data);
	g_free(self->unity_version);
	g_free(self->unity_revision);
	g_array_unref(self->blocks);
	g_array_unref(self->nodes);
	if (self->cached != NULL)
		g_bytes_unref(self->cached);

	G_OBJECT_CLASS(lf_unity_bundle_parent_class)->finalize(object);
}

static void
lf_unity_bundle_class_init(LfUnityBundleClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_unity_bundle_finalize;
}

static void
lf_unity_bundle_init(LfUnityBundle *self)
{
	self->blocks = g_array_new(FALSE, TRUE, sizeof(Block));
	self->nodes = g_array_new(FALSE, TRUE, sizeof(Node));
	g_array_set_clear_func(self->nodes, node_clear);
	self->cached_block = -1;
}

/* parses the (decompressed) blocks info: blocks and nodes */
static gboolean
parse_blocks_info(
	LfUnityBundle  *self,
	GBytes         *info,
	guint64         data_start,
	gsize           file_length,
	GError        **error
){
	LfUnityReader r;
	const guint8 *p;
	gsize n;
	guint32 count;
	guint64 file_at;
	guint64 data_at;
	guint i;

	p = (const guint8 *)g_bytes_get_data(info, &n);
	lf_unity_reader_init(&r, p, n, TRUE);
	(void)lf_unity_reader_skip(&r, 16);              /* uncompressed data hash */

	count = lf_unity_reader_u32(&r);
	if (r.failed || count > MAX_BLOCKS || count > (r.length - r.pos) / 10) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bundle blocks info: bad block count");
		return FALSE;
	}
	file_at = data_start;
	data_at = 0;
	for (i = 0; i < count; i++) {
		Block b;

		b.size = lf_unity_reader_u32(&r);
		b.stored_size = lf_unity_reader_u32(&r);
		b.compression = lf_unity_reader_u16(&r) & FLAG_COMPRESSION_MASK;
		b.file_offset = file_at;
		b.data_offset = data_at;
		if (r.failed)
			break;
		if (b.file_offset + b.stored_size > file_length) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "bundle block %u (%u bytes at %" G_GUINT64_FORMAT
			            ") runs past the end of the file", i, b.stored_size, b.file_offset);
			return FALSE;
		}
		if (!lf_unity_compression_available(b.compression)) {
			g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
			            "bundle block %u uses %s compression, which this build cannot read%s",
			            i, lf_unity_compression_name(b.compression),
			            b.compression == LF_UNITY_COMPRESSION_LZMA ? " (needs xz-devel)" :
			            b.compression <= LF_UNITY_COMPRESSION_LZ4HC ? " (needs lz4-devel)" : "");
			return FALSE;
		}
		file_at += b.stored_size;
		data_at += b.size;
		g_array_append_val(self->blocks, b);
	}
	self->total = data_at;

	count = lf_unity_reader_u32(&r);
	if (r.failed || count > MAX_NODES || count > (r.length - r.pos) / 21) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bundle blocks info truncated");
		return FALSE;
	}
	for (i = 0; i < count; i++) {
		Node node;

		node.offset = lf_unity_reader_u64(&r);
		node.size = lf_unity_reader_u64(&r);
		node.flags = lf_unity_reader_u32(&r);
		node.path = lf_unity_reader_cstring(&r);
		if (r.failed || node.path == NULL) {
			g_free(node.path);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bundle node %u truncated", i);
			return FALSE;
		}
		if (node.offset > self->total || node.size > self->total - node.offset) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "bundle node %s lies outside the %" G_GUINT64_FORMAT " data bytes",
			            node.path, self->total);
			g_free(node.path);
			return FALSE;
		}
		g_array_append_val(self->nodes, node);
	}
	return TRUE;
}

LfUnityBundle *
lf_unity_bundle_new_from_bytes(
	GBytes  *data,
	GError **error
){
	g_autoptr(LfUnityBundle) self = NULL;
	g_autoptr(GBytes) info = NULL;
	g_autofree gchar *signature = NULL;
	LfUnityReader r;
	const guint8 *bytes;
	const guint8 *stored;
	gsize length;
	guint32 info_stored;
	guint32 info_size;
	guint32 flags;
	guint64 data_start;

	g_return_val_if_fail(data != NULL, NULL);

	self = (LfUnityBundle *)g_object_new(LF_TYPE_UNITY_BUNDLE, NULL);
	self->data = g_bytes_ref(data);
	bytes = (const guint8 *)g_bytes_get_data(data, &length);
	lf_unity_reader_init(&r, bytes, length, TRUE);

	signature = lf_unity_reader_cstring(&r);
	if (signature == NULL || strcmp(signature, "UnityFS") != 0) {
		if (signature != NULL && (strcmp(signature, "UnityWeb") == 0 ||
		                          strcmp(signature, "UnityRaw") == 0))
			g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
			            "%s bundles (Unity 5.2 and older) are not supported", signature);
		else
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a UnityFS bundle");
		return NULL;
	}

	self->version = lf_unity_reader_u32(&r);
	self->unity_version = lf_unity_reader_cstring(&r);
	self->unity_revision = lf_unity_reader_cstring(&r);
	(void)lf_unity_reader_u64(&r);                   /* the file's size */
	info_stored = lf_unity_reader_u32(&r);
	info_size = lf_unity_reader_u32(&r);
	flags = lf_unity_reader_u32(&r);
	if (r.failed || self->unity_version == NULL || self->unity_revision == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "UnityFS header truncated");
		return NULL;
	}
	if (self->version < 6 || self->version > 8) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION,
		            "UnityFS format %u is not supported (6 .. 8 are)", self->version);
		return NULL;
	}
	if (self->version >= 7)
		lf_unity_reader_align(&r, 16);

	/* the blocks info: here, or at the very end of the file */
	if ((flags & FLAG_INFO_AT_END) != 0) {
		if (info_stored > length) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "UnityFS blocks info truncated");
			return NULL;
		}
		stored = bytes + length - info_stored;
		data_start = r.pos;
	} else {
		stored = lf_unity_reader_bytes(&r, info_stored);
		if (stored == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "UnityFS blocks info truncated");
			return NULL;
		}
		data_start = r.pos;
	}
	if ((flags & FLAG_DATA_PADDED) != 0)
		data_start = (data_start + 15) & ~(guint64)15;
	if (info_size > 16 * 1024 * 1024) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "UnityFS blocks info claims %u bytes", info_size);
		return NULL;
	}

	info = lf_unity_decompress(flags & FLAG_COMPRESSION_MASK, stored, info_stored, info_size, error);
	if (info == NULL) {
		g_prefix_error(error, "UnityFS blocks info: ");
		return NULL;
	}
	if (!parse_blocks_info(self, info, data_start, length, error))
		return NULL;

	return (LfUnityBundle *)g_steal_pointer(&self);
}

LfUnityBundle *
lf_unity_bundle_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;
	LfUnityBundle *bundle;

	g_return_val_if_fail(path != NULL, NULL);

	mapped = g_mapped_file_new(path, FALSE, error);
	if (mapped == NULL)
		return NULL;
	bytes = g_mapped_file_get_bytes(mapped);
	bundle = lf_unity_bundle_new_from_bytes(bytes, error);
	if (bundle == NULL)
		g_prefix_error(error, "%s: ", path);
	return bundle;
}

guint
lf_unity_bundle_get_format_version(LfUnityBundle *self)
{
	g_return_val_if_fail(LF_IS_UNITY_BUNDLE(self), 0);
	return self->version;
}

const gchar *
lf_unity_bundle_get_unity_version(LfUnityBundle *self)
{
	g_return_val_if_fail(LF_IS_UNITY_BUNDLE(self), NULL);
	return self->unity_version;
}

const gchar *
lf_unity_bundle_get_unity_revision(LfUnityBundle *self)
{
	g_return_val_if_fail(LF_IS_UNITY_BUNDLE(self), NULL);
	return self->unity_revision;
}

guint
lf_unity_bundle_get_block_count(LfUnityBundle *self)
{
	g_return_val_if_fail(LF_IS_UNITY_BUNDLE(self), 0);
	return self->blocks->len;
}

const gchar *
lf_unity_bundle_get_block_compression(
	LfUnityBundle *self,
	guint          index
){
	g_return_val_if_fail(LF_IS_UNITY_BUNDLE(self), NULL);
	g_return_val_if_fail(index < self->blocks->len, NULL);
	return lf_unity_compression_name(g_array_index(self->blocks, Block, index).compression);
}

guint
lf_unity_bundle_get_node_count(LfUnityBundle *self)
{
	g_return_val_if_fail(LF_IS_UNITY_BUNDLE(self), 0);
	return self->nodes->len;
}

const gchar *
lf_unity_bundle_get_node_path(
	LfUnityBundle *self,
	guint          index
){
	g_return_val_if_fail(LF_IS_UNITY_BUNDLE(self), NULL);
	g_return_val_if_fail(index < self->nodes->len, NULL);
	return g_array_index(self->nodes, Node, index).path;
}

guint64
lf_unity_bundle_get_node_size(
	LfUnityBundle *self,
	guint          index
){
	g_return_val_if_fail(LF_IS_UNITY_BUNDLE(self), 0);
	g_return_val_if_fail(index < self->nodes->len, 0);
	return g_array_index(self->nodes, Node, index).size;
}

guint32
lf_unity_bundle_get_node_flags(
	LfUnityBundle *self,
	guint          index
){
	g_return_val_if_fail(LF_IS_UNITY_BUNDLE(self), 0);
	g_return_val_if_fail(index < self->nodes->len, 0);
	return g_array_index(self->nodes, Node, index).flags;
}

gint
lf_unity_bundle_find_node(
	LfUnityBundle *self,
	const gchar   *path
){
	const gchar *last;
	guint i;

	g_return_val_if_fail(LF_IS_UNITY_BUNDLE(self), -1);
	g_return_val_if_fail(path != NULL, -1);

	/* "archive:/CAB-x/CAB-x.resS" names the node by its last part */
	last = strrchr(path, '/');
	last = last != NULL ? last + 1 : path;
	for (i = 0; i < self->nodes->len; i++) {
		const gchar *node_path;
		const gchar *node_last;

		node_path = g_array_index(self->nodes, Node, i).path;
		if (g_ascii_strcasecmp(node_path, path) == 0)
			return (gint)i;
		node_last = strrchr(node_path, '/');
		node_last = node_last != NULL ? node_last + 1 : node_path;
		if (g_ascii_strcasecmp(node_last, last) == 0)
			return (gint)i;
	}
	return -1;
}

/* the decompressed contents of block @index (cached: the last one) */
static GBytes *
get_block(
	LfUnityBundle  *self,
	guint           index,
	GError        **error
){
	const Block *b;
	const guint8 *base;
	GBytes *out;

	if ((gint)index == self->cached_block)
		return g_bytes_ref(self->cached);

	b = &g_array_index(self->blocks, Block, index);
	base = (const guint8 *)g_bytes_get_data(self->data, NULL);
	if (b->compression == LF_UNITY_COMPRESSION_NONE) {
		if (b->stored_size != b->size) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "stored bundle block %u has %u bytes but claims %u", index,
			            b->stored_size, b->size);
			return NULL;
		}
		return g_bytes_new_from_bytes(self->data, (gsize)b->file_offset, b->size);
	}

	out = lf_unity_decompress(b->compression, base + b->file_offset, b->stored_size, b->size, error);
	if (out == NULL) {
		g_prefix_error(error, "bundle block %u: ", index);
		return NULL;
	}
	if (self->cached != NULL)
		g_bytes_unref(self->cached);
	self->cached = g_bytes_ref(out);
	self->cached_block = (gint)index;
	return out;
}

GBytes *
lf_unity_bundle_read_node_range(
	LfUnityBundle  *self,
	guint           index,
	guint64         offset,
	guint64         size,
	GError        **error
){
	const Node *node;
	guint64 start;
	guint64 end;
	guint8 *out;
	guint64 written;
	guint i;

	g_return_val_if_fail(LF_IS_UNITY_BUNDLE(self), NULL);
	g_return_val_if_fail(index < self->nodes->len, NULL);

	node = &g_array_index(self->nodes, Node, index);
	if (offset > node->size || size > node->size - offset) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "range %" G_GUINT64_FORMAT "+%" G_GUINT64_FORMAT " is outside node %s (%"
		            G_GUINT64_FORMAT " bytes)", offset, size, node->path, node->size);
		return NULL;
	}
	if (size > G_MAXSIZE / 2) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "node range too large");
		return NULL;
	}
	start = node->offset + offset;
	end = start + size;

	/* one stored block covering the range: a zero-copy slice */
	for (i = 0; i < self->blocks->len; i++) {
		const Block *b;

		b = &g_array_index(self->blocks, Block, i);
		if (start >= b->data_offset && end <= b->data_offset + b->size &&
		    b->compression == LF_UNITY_COMPRESSION_NONE && b->stored_size == b->size)
			return g_bytes_new_from_bytes(self->data,
			                              (gsize)(b->file_offset + (start - b->data_offset)),
			                              (gsize)size);
	}

	out = (guint8 *)g_malloc(size > 0 ? (gsize)size : 1);
	written = 0;
	for (i = 0; i < self->blocks->len && written < size; i++) {
		const Block *b;
		g_autoptr(GBytes) block = NULL;
		guint64 from;
		guint64 to;
		const guint8 *p;

		b = &g_array_index(self->blocks, Block, i);
		if (b->data_offset + b->size <= start || b->data_offset >= end)
			continue;
		block = get_block(self, i, error);
		if (block == NULL) {
			g_free(out);
			return NULL;
		}
		from = MAX(start, b->data_offset);
		to = MIN(end, b->data_offset + b->size);
		p = (const guint8 *)g_bytes_get_data(block, NULL);
		memcpy(out + (from - start), p + (from - b->data_offset), (gsize)(to - from));
		written += to - from;
	}
	if (written != size) {
		g_free(out);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "node %s is not covered by the bundle's blocks", node->path);
		return NULL;
	}
	return g_bytes_new_take(out, (gsize)size);
}

GBytes *
lf_unity_bundle_read_node(
	LfUnityBundle  *self,
	guint           index,
	GError        **error
){
	g_return_val_if_fail(LF_IS_UNITY_BUNDLE(self), NULL);
	g_return_val_if_fail(index < self->nodes->len, NULL);

	return lf_unity_bundle_read_node_range(self, index, 0,
	                                       g_array_index(self->nodes, Node, index).size, error);
}

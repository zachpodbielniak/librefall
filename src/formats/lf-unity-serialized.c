/*
 * lf-unity-serialized.c - Unity serialized files ("CAB-..." bundle nodes)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Written from the public descriptions of the format (the layout every
 * open Unity asset tool documents).  Layout, versions 14 .. 22:
 *
 *   header (big endian): metadata size, file size, version, data offset
 *     (u32 each); version >= 9: endianness byte + 3 reserved; version
 *     >= 22: u32 metadata size, u64 file size, u64 data offset, u64 0
 *   metadata (in the file's endianness):
 *     unity version (cstring), target platform (i32), type trees (bool)
 *     types: count, then per type: class id (i32), stripped (bool, v16+),
 *       script type index (i16, v17+), script hash (16, MonoBehaviour
 *       only), type hash (16), the type tree blob when enabled, the type
 *       dependencies (v21+)
 *     objects: count, then per object (aligned to 4): path id (i64),
 *       byte start (u32, u64 in v22+), byte size (u32), type index (i32)
 *     script types, externals (guid, type, path)
 *
 * A type tree blob is a node count, a string buffer size, the nodes
 * (24 bytes, 32 from v19) and the strings; node strings either index
 * that buffer or, with bit 31 set, the common strings.
 *
 * Objects are then read through their type tree: the tree is a pre-order
 * list of fields with levels, which read_value() walks recursively.
 */

#include "librefall.h"
#include "formats/lf-unity-private.h"

#include <string.h>

/* type trees deeper than this are rejected (real ones stay below 12) */
#define MAX_TREE_DEPTH (64)

/* ------------------------------------------------------------------ */
/* values                                                             */
/* ------------------------------------------------------------------ */

void
lf_unity_value_free(LfUnityValue *value)
{
	if (value == NULL)
		return;
	if (value->bytes != NULL)
		g_bytes_unref(value->bytes);
	if (value->children != NULL)
		g_ptr_array_unref(value->children);
	g_free(value);
}

static LfUnityValue *
value_new(
	LfUnityValueKind       kind,
	const LfUnityTypeNode *node
){
	LfUnityValue *v;

	v = g_new0(LfUnityValue, 1);
	v->kind = kind;
	v->name = node->name;
	v->type = node->type;
	if (kind == LF_UNITY_VALUE_ARRAY || kind == LF_UNITY_VALUE_STRUCT)
		v->children = g_ptr_array_new_with_free_func((GDestroyNotify)lf_unity_value_free);
	return v;
}

LfUnityValue *
lf_unity_value_get(
	LfUnityValue *value,
	const gchar  *path
){
	g_auto(GStrv) steps = NULL;
	LfUnityValue *at;
	guint i;
	guint j;

	if (value == NULL || path == NULL)
		return NULL;

	steps = g_strsplit(path, "/", -1);
	at = value;
	for (i = 0; steps[i] != NULL; i++) {
		LfUnityValue *next;

		if (at->kind != LF_UNITY_VALUE_STRUCT)
			return NULL;
		next = NULL;
		for (j = 0; j < at->children->len; j++) {
			LfUnityValue *child;

			child = (LfUnityValue *)g_ptr_array_index(at->children, j);
			if (g_strcmp0(child->name, steps[i]) == 0) {
				next = child;
				break;
			}
		}
		if (next == NULL)
			return NULL;
		at = next;
	}
	return at;
}

gint64
lf_unity_value_get_int(
	LfUnityValue *value,
	const gchar  *path,
	gint64        fallback
){
	LfUnityValue *v;

	v = lf_unity_value_get(value, path);
	if (v == NULL)
		return fallback;
	if (v->kind == LF_UNITY_VALUE_INT)
		return v->i;
	if (v->kind == LF_UNITY_VALUE_FLOAT)
		return (gint64)v->f;
	return fallback;
}

GBytes *
lf_unity_value_get_bytes(
	LfUnityValue *value,
	const gchar  *path
){
	LfUnityValue *v;

	v = lf_unity_value_get(value, path);
	if (v == NULL || v->kind != LF_UNITY_VALUE_BYTES)
		return NULL;
	return v->bytes;
}

gchar *
lf_unity_value_dup_string(
	LfUnityValue *value,
	const gchar  *path
){
	GBytes *bytes;
	gsize n;
	const gchar *p;

	bytes = lf_unity_value_get_bytes(value, path);
	if (bytes == NULL)
		return NULL;
	p = (const gchar *)g_bytes_get_data(bytes, &n);
	return g_strndup(p != NULL ? p : "", n);
}

/* ------------------------------------------------------------------ */
/* type trees                                                         */
/* ------------------------------------------------------------------ */

static void
type_clear(gpointer data)
{
	LfUnityType *t;

	t = (LfUnityType *)data;
	g_free(t->nodes);
	if (t->strings != NULL)
		g_string_chunk_free(t->strings);
}

/* a node string: the local buffer, or the common table with bit 31 */
static const gchar *
tree_string(
	LfUnityType  *type,
	const guint8 *buffer,
	gsize         buffer_size,
	guint32       offset
){
	const guint8 *nul;

	if ((offset & LF_UNITY_COMMON_STRING_BIT) != 0) {
		const gchar *common;

		common = lf_unity_common_string(offset & ~LF_UNITY_COMMON_STRING_BIT);
		if (common != NULL)
			return common;
		return g_string_chunk_insert_const(type->strings, "?");
	}
	if (offset >= buffer_size)
		return NULL;
	nul = (const guint8 *)memchr(buffer + offset, 0, buffer_size - offset);
	if (nul == NULL)
		return NULL;
	return g_string_chunk_insert_len(type->strings, (const gchar *)buffer + offset,
	                                 (gssize)(nul - (buffer + offset)));
}

/* the version >= 12 type tree blob */
static gboolean
read_type_tree(
	LfUnityReader  *r,
	guint32         version,
	LfUnityType    *type,
	GError        **error
){
	guint32 n_nodes;
	guint32 buffer_size;
	gsize node_size;
	const guint8 *nodes;
	const guint8 *buffer;
	LfUnityReader nr;
	guint i;

	n_nodes = lf_unity_reader_u32(r);
	buffer_size = lf_unity_reader_u32(r);
	node_size = version >= 19 ? 32 : 24;
	if (r->failed || n_nodes == 0 || n_nodes > (r->length - r->pos) / node_size) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "type tree of class %d: bad node count %u", type->class_id, n_nodes);
		return FALSE;
	}
	nodes = lf_unity_reader_bytes(r, (gsize)n_nodes * node_size);
	buffer = lf_unity_reader_bytes(r, buffer_size);
	if (nodes == NULL || buffer == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "type tree of class %d is truncated", type->class_id);
		return FALSE;
	}

	type->strings = g_string_chunk_new(256);
	type->nodes = g_new0(LfUnityTypeNode, n_nodes);
	type->n_nodes = n_nodes;
	lf_unity_reader_init(&nr, nodes, (gsize)n_nodes * node_size, r->big_endian);
	for (i = 0; i < n_nodes; i++) {
		LfUnityTypeNode *node;
		guint32 type_offset;
		guint32 name_offset;

		node = &type->nodes[i];
		(void)lf_unity_reader_u16(&nr);              /* m_Version */
		node->level = lf_unity_reader_u8(&nr);
		node->type_flags = lf_unity_reader_u8(&nr);
		type_offset = lf_unity_reader_u32(&nr);
		name_offset = lf_unity_reader_u32(&nr);
		node->byte_size = (gint32)lf_unity_reader_u32(&nr);
		(void)lf_unity_reader_u32(&nr);              /* m_Index */
		node->meta_flag = lf_unity_reader_u32(&nr);
		if (version >= 19)
			(void)lf_unity_reader_u64(&nr);          /* m_RefTypeHash */

		node->type = tree_string(type, buffer, buffer_size, type_offset);
		node->name = tree_string(type, buffer, buffer_size, name_offset);
		if (node->type == NULL || node->name == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "type tree of class %d: node %u names a string outside the buffer",
			            type->class_id, i);
			return FALSE;
		}

		/* levels: the root is 0, a node is at most one below the previous */
		if ((i == 0 && node->level != 0) ||
		    (i > 0 && (node->level < 1 || node->level > type->nodes[i - 1].level + 1)) ||
		    node->level > MAX_TREE_DEPTH) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "type tree of class %d: node %u has a bad level %d",
			            type->class_id, i, node->level);
			return FALSE;
		}
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* the file                                                           */
/* ------------------------------------------------------------------ */

void
lf_unity_asset_file_free(LfUnityAssetFile *file)
{
	if (file == NULL)
		return;
	if (file->data != NULL)
		g_bytes_unref(file->data);
	g_free(file->unity_version);
	if (file->types != NULL)
		g_array_unref(file->types);
	if (file->objects != NULL)
		g_array_unref(file->objects);
	if (file->externals != NULL)
		g_ptr_array_unref(file->externals);
	if (file->by_path != NULL)
		g_hash_table_unref(file->by_path);
	g_free(file);
}

static gboolean
truncated(
	const LfUnityReader  *r,
	const gchar          *what,
	GError              **error
){
	if (!r->failed)
		return FALSE;
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "serialized file truncated in %s", what);
	return TRUE;
}

LfUnityAssetFile *
lf_unity_asset_file_new(
	GBytes  *data,
	GError **error
){
	g_autoptr(LfUnityAssetFile) file = NULL;
	LfUnityReader r;
	const guint8 *bytes;
	gsize length;
	guint64 file_size;
	guint64 data_offset;
	guint32 count;
	guint i;

	g_return_val_if_fail(data != NULL, NULL);

	bytes = (const guint8 *)g_bytes_get_data(data, &length);
	file = g_new0(LfUnityAssetFile, 1);
	file->data = g_bytes_ref(data);
	file->types = g_array_new(FALSE, TRUE, sizeof(LfUnityType));
	g_array_set_clear_func(file->types, type_clear);
	file->objects = g_array_new(FALSE, TRUE, sizeof(LfUnityObject));
	file->externals = g_ptr_array_new_with_free_func(g_free);
	file->by_path = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);

	/* --- header: always big endian --- */
	lf_unity_reader_init(&r, bytes, length, TRUE);
	(void)lf_unity_reader_u32(&r);                   /* metadata size */
	file_size = lf_unity_reader_u32(&r);
	file->version = lf_unity_reader_u32(&r);
	data_offset = lf_unity_reader_u32(&r);
	if (truncated(&r, "the header", error))
		return NULL;
	if (file->version < 14 || file->version > 22) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION,
		            "serialized file version %u is not supported (14 .. 22 are)", file->version);
		return NULL;
	}
	file->big_endian = lf_unity_reader_u8(&r) != 0;
	(void)lf_unity_reader_skip(&r, 3);
	if (file->version >= 22) {
		(void)lf_unity_reader_u32(&r);
		file_size = lf_unity_reader_u64(&r);
		data_offset = lf_unity_reader_u64(&r);
		(void)lf_unity_reader_u64(&r);
	}
	if (truncated(&r, "the header", error))
		return NULL;
	if (file_size > length || data_offset > length) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "serialized file claims %" G_GUINT64_FORMAT " bytes (data at %"
		            G_GUINT64_FORMAT ") but has %" G_GSIZE_FORMAT,
		            file_size, data_offset, length);
		return NULL;
	}

	/* --- metadata, in the file's byte order --- */
	r.big_endian = file->big_endian;
	file->unity_version = lf_unity_reader_cstring(&r);
	file->platform = (gint32)lf_unity_reader_u32(&r);
	file->has_type_trees = lf_unity_reader_u8(&r) != 0;
	count = lf_unity_reader_u32(&r);
	if (truncated(&r, "the metadata", error))
		return NULL;
	if (count > 100000) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "implausible type count %u", count);
		return NULL;
	}

	for (i = 0; i < count; i++) {
		LfUnityType type;
		LfUnityType *stored;

		memset(&type, 0, sizeof(type));
		type.class_id = (gint32)lf_unity_reader_u32(&r);
		if (file->version >= 16)
			(void)lf_unity_reader_u8(&r);            /* stripped */
		type.script_index = -1;
		if (file->version >= 17)
			type.script_index = (gint16)lf_unity_reader_u16(&r);
		/* MonoBehaviours carry their script's hash before the type hash */
		if (type.class_id == 114)
			(void)lf_unity_reader_skip(&r, 16);
		(void)lf_unity_reader_skip(&r, 16);
		if (truncated(&r, "the type table", error))
			return NULL;

		g_array_append_val(file->types, type);
		stored = &g_array_index(file->types, LfUnityType, file->types->len - 1);
		if (file->has_type_trees) {
			if (!read_type_tree(&r, file->version, stored, error))
				return NULL;
			if (file->version >= 21) {
				guint32 deps;

				deps = lf_unity_reader_u32(&r);
				if (deps > (r.length - r.pos) / 4) {
					r.failed = TRUE;
				} else {
					(void)lf_unity_reader_skip(&r, (gsize)deps * 4);
				}
			}
			if (truncated(&r, "the type trees", error))
				return NULL;
		}
	}

	/* --- objects --- */
	count = lf_unity_reader_u32(&r);
	if (truncated(&r, "the object table", error))
		return NULL;
	if (count > (r.length - r.pos) / 20) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "implausible object count %u", count);
		return NULL;
	}
	for (i = 0; i < count; i++) {
		LfUnityObject object;
		guint64 start;
		guint32 type_id;

		lf_unity_reader_align(&r, 4);
		object.path_id = (gint64)lf_unity_reader_u64(&r);
		start = file->version >= 22 ? lf_unity_reader_u64(&r) : lf_unity_reader_u32(&r);
		object.size = lf_unity_reader_u32(&r);
		type_id = lf_unity_reader_u32(&r);
		if (truncated(&r, "the object table", error))
			return NULL;
		if (type_id >= file->types->len) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "object %" G_GINT64_FORMAT " names type %u of %u",
			            object.path_id, type_id, file->types->len);
			return NULL;
		}
		object.type_index = (gint)type_id;
		object.class_id = g_array_index(file->types, LfUnityType, type_id).class_id;
		object.offset = data_offset + start;
		if (start > length || object.offset > length || object.size > length - object.offset) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "object %" G_GINT64_FORMAT " (%u bytes at %" G_GUINT64_FORMAT
			            ") lies outside the file", object.path_id, object.size, object.offset);
			return NULL;
		}
		g_array_append_val(file->objects, object);
		/* the path index: prefabs resolve many references, and a bundle
		 * holds thousands of objects (the first of a duplicate id wins,
		 * as the linear search did) */
		if (!g_hash_table_contains(file->by_path, &object.path_id)) {
			gint64 *key;

			key = g_new(gint64, 1);
			*key = object.path_id;
			g_hash_table_insert(file->by_path, key, GUINT_TO_POINTER(file->objects->len));
		}
	}

	/* --- script types (skipped), externals --- */
	count = lf_unity_reader_u32(&r);
	if (count > (r.length - r.pos) / 12)
		r.failed = TRUE;
	for (i = 0; i < count && !r.failed; i++) {
		(void)lf_unity_reader_u32(&r);
		lf_unity_reader_align(&r, 4);
		(void)lf_unity_reader_u64(&r);
	}
	count = lf_unity_reader_u32(&r);
	if (count > (r.length - r.pos) / 22)
		r.failed = TRUE;
	for (i = 0; i < count && !r.failed; i++) {
		g_free(lf_unity_reader_cstring(&r));        /* empty */
		(void)lf_unity_reader_skip(&r, 16 + 4);     /* guid, type */
		g_ptr_array_add(file->externals, lf_unity_reader_cstring(&r));
	}
	if (truncated(&r, "the externals", error))
		return NULL;

	return (LfUnityAssetFile *)g_steal_pointer(&file);
}

const LfUnityObject *
lf_unity_asset_file_find_object(
	const LfUnityAssetFile *file,
	gint64                  path_id
){
	guint at;

	at = GPOINTER_TO_UINT(g_hash_table_lookup(file->by_path, &path_id));
	if (at == 0 || at > file->objects->len)
		return NULL;
	return &g_array_index(file->objects, LfUnityObject, at - 1);
}

gchar *
lf_unity_asset_file_peek_name(
	const LfUnityAssetFile *file,
	const LfUnityObject    *object
){
	LfUnityReader r;
	const guint8 *base;
	const guint8 *p;
	guint32 n;

	base = (const guint8 *)g_bytes_get_data(file->data, NULL) + object->offset;
	lf_unity_reader_init(&r, base, object->size, file->big_endian);
	n = lf_unity_reader_u32(&r);
	if (r.failed || n > 1024)
		return NULL;
	p = lf_unity_reader_bytes(&r, n);
	if (p == NULL || !g_utf8_validate((const gchar *)p, (gssize)n, NULL))
		return NULL;
	return g_strndup((const gchar *)p, n);
}

/* ------------------------------------------------------------------ */
/* reading values through a type tree                                 */
/* ------------------------------------------------------------------ */

/* one past the last node of the subtree rooted at @i */
static guint
subtree_end(
	const LfUnityType *type,
	guint              i
){
	guint j;

	for (j = i + 1; j < type->n_nodes; j++) {
		if (type->nodes[j].level <= type->nodes[i].level)
			break;
	}
	return j;
}

/* whether node @i is a leaf we read as a number, and its width */
static gboolean
leaf_width(
	const LfUnityTypeNode *node,
	guint                 *width,
	gboolean              *is_float,
	gboolean              *is_signed
){
	static const struct { const gchar *name; guint width; gboolean is_float; gboolean is_signed; } prims[] = {
		{ "bool", 1, FALSE, FALSE }, { "char", 1, FALSE, FALSE }, { "UInt8", 1, FALSE, FALSE },
		{ "SInt8", 1, FALSE, TRUE }, { "short", 2, FALSE, TRUE }, { "SInt16", 2, FALSE, TRUE },
		{ "UInt16", 2, FALSE, FALSE }, { "unsigned short", 2, FALSE, FALSE },
		{ "int", 4, FALSE, TRUE }, { "SInt32", 4, FALSE, TRUE }, { "UInt32", 4, FALSE, FALSE },
		{ "unsigned int", 4, FALSE, FALSE }, { "Type*", 4, FALSE, FALSE },
		{ "long long", 8, FALSE, TRUE }, { "SInt64", 8, FALSE, TRUE },
		{ "UInt64", 8, FALSE, FALSE }, { "unsigned long long", 8, FALSE, FALSE },
		{ "FileSize", 8, FALSE, FALSE }, { "float", 4, TRUE, TRUE }, { "double", 8, TRUE, TRUE }
	};
	guint k;

	for (k = 0; k < G_N_ELEMENTS(prims); k++) {
		if (strcmp(node->type, prims[k].name) == 0) {
			*width = prims[k].width;
			*is_float = prims[k].is_float;
			*is_signed = prims[k].is_signed;
			return TRUE;
		}
	}
	return FALSE;
}

static LfUnityValue *read_value(const LfUnityType *type, guint i, LfUnityReader *r,
                                guint depth, guint *next, GError **error);

/* reads a leaf number at node @i */
static LfUnityValue *
read_leaf(
	const LfUnityTypeNode  *node,
	LfUnityReader          *r,
	GError                **error
){
	LfUnityValue *v;
	guint width;
	gboolean is_float;
	gboolean is_signed;
	guint64 raw;

	if (!leaf_width(node, &width, &is_float, &is_signed)) {
		/* an unknown leaf of a plain width still reads as unsigned */
		if (node->byte_size != 1 && node->byte_size != 2 &&
		    node->byte_size != 4 && node->byte_size != 8) {
			g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
			            "type tree leaf %s %s of %d bytes", node->type, node->name,
			            node->byte_size);
			return NULL;
		}
		width = (guint)node->byte_size;
		is_float = FALSE;
		is_signed = FALSE;
	}

	switch (width) {
	case 1:  raw = lf_unity_reader_u8(r); break;
	case 2:  raw = lf_unity_reader_u16(r); break;
	case 4:  raw = lf_unity_reader_u32(r); break;
	default: raw = lf_unity_reader_u64(r); break;
	}
	if (r->failed) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "object truncated at %s", node->name);
		return NULL;
	}

	if (is_float) {
		v = value_new(LF_UNITY_VALUE_FLOAT, node);
		if (width == 4) {
			guint32 bits;
			gfloat f;

			bits = (guint32)raw;
			memcpy(&f, &bits, sizeof(f));
			v->f = (gdouble)f;
		} else {
			gdouble d;

			memcpy(&d, &raw, sizeof(d));
			v->f = d;
		}
		return v;
	}

	v = value_new(LF_UNITY_VALUE_INT, node);
	if (is_signed) {
		switch (width) {
		case 1:  v->i = (gint8)raw; break;
		case 2:  v->i = (gint16)raw; break;
		case 4:  v->i = (gint32)raw; break;
		default: v->i = (gint64)raw; break;
		}
	} else {
		v->i = (gint64)raw;
	}
	return v;
}

/* reads a length-prefixed byte run as a BYTES value named after @node */
static LfUnityValue *
read_byte_run(
	const LfUnityTypeNode  *node,
	LfUnityReader          *r,
	gsize                   element_size,
	GError                **error
){
	LfUnityValue *v;
	guint32 count;
	const guint8 *p;
	gsize at;

	count = lf_unity_reader_u32(r);
	if (r->failed || element_size == 0 || count > (r->length - r->pos) / element_size) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s %s: %u elements do not fit the object", node->type, node->name, count);
		return NULL;
	}
	at = r->pos;
	p = lf_unity_reader_bytes(r, (gsize)count * element_size);
	v = value_new(LF_UNITY_VALUE_BYTES, node);
	if (r->owner != NULL)
		v->bytes = g_bytes_new_from_bytes(r->owner, r->owner_offset + at,
		                                  (gsize)count * element_size);
	else
		v->bytes = g_bytes_new(p, (gsize)count * element_size);
	return v;
}

/*
 * read_array:
 * @i is an "Array" node: children "size" (int) and "data" (the element
 * subtree).  Elements that are one-byte leaves become one BYTES value.
 */
static LfUnityValue *
read_array(
	const LfUnityType      *type,
	guint                   i,
	const LfUnityTypeNode  *owner,
	LfUnityReader          *r,
	guint                   depth,
	GError                **error
){
	g_autoptr(LfUnityValue) v = NULL;
	guint data_index;
	const LfUnityTypeNode *data;
	guint32 count;
	guint k;

	if (i + 2 >= type->n_nodes || type->nodes[i + 1].level != type->nodes[i].level + 1 ||
	    type->nodes[i + 2].level != type->nodes[i].level + 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "type tree array %s lacks its size and data", owner->name);
		return NULL;
	}
	data_index = i + 2;
	data = &type->nodes[data_index];

	/* fast path: bytes */
	if (subtree_end(type, data_index) == data_index + 1 && data->byte_size == 1)
		return read_byte_run(owner, r, 1, error);

	count = lf_unity_reader_u32(r);
	/* every element takes at least one byte, which bounds hostile counts */
	if (r->failed || count > r->length - r->pos) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "array %s: %u elements do not fit the object", owner->name, count);
		return NULL;
	}
	v = value_new(LF_UNITY_VALUE_ARRAY, owner);
	for (k = 0; k < count; k++) {
		LfUnityValue *element;
		guint next;
		gsize before;

		before = r->pos;
		element = read_value(type, data_index, r, depth + 1, &next, error);
		if (element == NULL)
			return NULL;
		g_ptr_array_add(v->children, element);
		/* an element that read nothing would let a huge count spin */
		if (r->pos == before && k > 4096) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "array %s: %u empty elements", owner->name, count);
			return NULL;
		}
	}
	return (LfUnityValue *)g_steal_pointer(&v);
}

/*
 * read_value:
 * Reads the field rooted at node @i; *@next receives the node after its
 * subtree.  Alignment follows the m_MetaFlag rule: a field (or the Array
 * inside a vector / string / map field) flagged 0x4000 aligns the stream
 * to 4 bytes after it.
 */
static LfUnityValue *
read_value(
	const LfUnityType  *type,
	guint               i,
	LfUnityReader      *r,
	guint               depth,
	guint              *next,
	GError            **error
){
	const LfUnityTypeNode *node;
	g_autoptr(LfUnityValue) v = NULL;
	gboolean align;
	guint end;

	node = &type->nodes[i];
	end = subtree_end(type, i);
	*next = end;
	align = (node->meta_flag & LF_UNITY_META_ALIGN) != 0;

	if (depth > MAX_TREE_DEPTH) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "type tree nests too deep");
		return NULL;
	}

	if (end == i + 1) {
		/* a leaf */
		v = read_leaf(node, r, error);
	} else if (strcmp(node->type, "string") == 0 && end == i + 4) {
		if ((type->nodes[i + 1].meta_flag & LF_UNITY_META_ALIGN) != 0)
			align = TRUE;
		v = read_byte_run(node, r, 1, error);
	} else if (strcmp(node->type, "TypelessData") == 0) {
		v = read_byte_run(node, r, 1, error);
	} else if ((node->type_flags & 1) != 0 || strcmp(node->type, "Array") == 0) {
		v = read_array(type, i, node, r, depth, error);
	} else if ((type->nodes[i + 1].type_flags & 1) != 0 ||
	           strcmp(type->nodes[i + 1].type, "Array") == 0) {
		/* vector / map / staticvector: the single Array child */
		if ((type->nodes[i + 1].meta_flag & LF_UNITY_META_ALIGN) != 0)
			align = TRUE;
		v = read_array(type, i + 1, node, r, depth, error);
	} else {
		/* a structure: every direct child in order */
		guint j;

		v = value_new(LF_UNITY_VALUE_STRUCT, node);
		j = i + 1;
		while (j < end) {
			LfUnityValue *child;
			guint after;

			child = read_value(type, j, r, depth + 1, &after, error);
			if (child == NULL)
				return NULL;
			g_ptr_array_add(v->children, child);
			j = after;
		}
	}

	if (v == NULL)
		return NULL;
	if (align)
		lf_unity_reader_align(r, 4);
	return (LfUnityValue *)g_steal_pointer(&v);
}

LfUnityValue *
lf_unity_asset_file_read_object(
	const LfUnityAssetFile  *file,
	const LfUnityObject     *object,
	GError                 **error
){
	const LfUnityType *type;
	LfUnityReader r;
	const guint8 *base;
	guint next;

	if (!file->has_type_trees) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "the bundle was built without type trees; object %" G_GINT64_FORMAT
		            " cannot be decoded", object->path_id);
		return NULL;
	}
	if (object->type_index < 0 || (guint)object->type_index >= file->types->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "object %" G_GINT64_FORMAT " has no type", object->path_id);
		return NULL;
	}
	type = &g_array_index(file->types, LfUnityType, object->type_index);
	if (type->n_nodes == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "object %" G_GINT64_FORMAT " has an empty type tree", object->path_id);
		return NULL;
	}

	base = (const guint8 *)g_bytes_get_data(file->data, NULL) + object->offset;
	lf_unity_reader_init(&r, base, object->size, file->big_endian);
	r.owner = file->data;
	r.owner_offset = (gsize)object->offset;
	return read_value(type, 0, &r, 0, &next, error);
}

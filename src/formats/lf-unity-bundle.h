/*
 * lf-unity-bundle.h - UnityFS asset bundle container reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UNITY_BUNDLE_H
#define LF_UNITY_BUNDLE_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_UNITY_NODE_SERIALIZED:
 *
 * The node flag Unity sets on serialized files ("CAB-..."), as opposed
 * to the resource nodes (".resS", ".resource") holding raw data.
 */
#define LF_UNITY_NODE_SERIALIZED (4)

#define LF_TYPE_UNITY_BUNDLE (lf_unity_bundle_get_type())

G_DECLARE_FINAL_TYPE(LfUnityBundle, lf_unity_bundle, LF, UNITY_BUNDLE, GObject)

/**
 * LfUnityBundle:
 *
 * A UnityFS asset bundle (the container of Daggerfall Unity's .dfmod
 * files): the header, the block table and the directory of nodes.  Data
 * blocks may be stored, LZ4 / LZ4HC or LZMA compressed; they are
 * decompressed on demand, so reading one small node of a large
 * chunk-compressed bundle only decodes the blocks it spans.  See
 * docs/formats/dfmod.org.
 */

/**
 * lf_unity_bundle_new_from_bytes:
 * @data: the whole bundle file
 * @error: return location for a #GError
 *
 * Parses the header, the (possibly compressed) blocks info and the node
 * directory.  Fails with %LF_ERROR_INVALID_DATA for a truncated or
 * inconsistent bundle and %LF_ERROR_UNSUPPORTED for another container
 * (UnityWeb, UnityRaw), an unknown compression or one this build lacks.
 *
 * Returns: (transfer full) (nullable): the bundle, or %NULL
 */
LfUnityBundle *
lf_unity_bundle_new_from_bytes(
	GBytes  *data,
	GError **error
);

/**
 * lf_unity_bundle_new_from_file:
 * @path: a bundle file (mapped read-only)
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the bundle, or %NULL
 */
LfUnityBundle *
lf_unity_bundle_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_unity_bundle_get_format_version:
 * @self: an #LfUnityBundle
 *
 * Returns: the UnityFS format version (6 .. 8)
 */
guint
lf_unity_bundle_get_format_version(LfUnityBundle *self);

/**
 * lf_unity_bundle_get_unity_version:
 * @self: an #LfUnityBundle
 *
 * Returns: (transfer none): the player version string, e.g. "5.x.x"
 */
const gchar *
lf_unity_bundle_get_unity_version(LfUnityBundle *self);

/**
 * lf_unity_bundle_get_unity_revision:
 * @self: an #LfUnityBundle
 *
 * Returns: (transfer none): the editor that built it, e.g. "2019.4.10f1"
 */
const gchar *
lf_unity_bundle_get_unity_revision(LfUnityBundle *self);

/**
 * lf_unity_bundle_get_block_count:
 * @self: an #LfUnityBundle
 *
 * Returns: the number of data blocks
 */
guint
lf_unity_bundle_get_block_count(LfUnityBundle *self);

/**
 * lf_unity_bundle_get_block_compression:
 * @self: an #LfUnityBundle
 * @index: a block index
 *
 * Returns: (transfer none): "none", "lzma", "lz4" or "lz4hc"
 */
const gchar *
lf_unity_bundle_get_block_compression(
	LfUnityBundle *self,
	guint          index
);

/**
 * lf_unity_bundle_get_node_count:
 * @self: an #LfUnityBundle
 *
 * Returns: the number of directory nodes
 */
guint
lf_unity_bundle_get_node_count(LfUnityBundle *self);

/**
 * lf_unity_bundle_get_node_path:
 * @self: an #LfUnityBundle
 * @index: a node index
 *
 * Returns: (transfer none): the node's path, e.g. "CAB-0123abcd" or
 *   "CAB-0123abcd.resS"
 */
const gchar *
lf_unity_bundle_get_node_path(
	LfUnityBundle *self,
	guint          index
);

/**
 * lf_unity_bundle_get_node_size:
 * @self: an #LfUnityBundle
 * @index: a node index
 *
 * Returns: the node's size in bytes
 */
guint64
lf_unity_bundle_get_node_size(
	LfUnityBundle *self,
	guint          index
);

/**
 * lf_unity_bundle_get_node_flags:
 * @self: an #LfUnityBundle
 * @index: a node index
 *
 * Returns: the node's flags (%LF_UNITY_NODE_SERIALIZED for asset files)
 */
guint32
lf_unity_bundle_get_node_flags(
	LfUnityBundle *self,
	guint          index
);

/**
 * lf_unity_bundle_find_node:
 * @self: an #LfUnityBundle
 * @path: a node path, or a resource reference such as
 *   "archive:/CAB-0123abcd/CAB-0123abcd.resS" (matched by its last part)
 *
 * Returns: the node index, or -1
 */
gint
lf_unity_bundle_find_node(
	LfUnityBundle *self,
	const gchar   *path
);

/**
 * lf_unity_bundle_read_node:
 * @self: an #LfUnityBundle
 * @index: a node index
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the node's contents
 */
GBytes *
lf_unity_bundle_read_node(
	LfUnityBundle  *self,
	guint           index,
	GError        **error
);

/**
 * lf_unity_bundle_read_node_range:
 * @self: an #LfUnityBundle
 * @index: a node index
 * @offset: a byte offset inside the node
 * @size: the number of bytes
 * @error: return location for a #GError
 *
 * Reads part of a node, decompressing only the blocks it spans.  A range
 * outside the node fails with %LF_ERROR_INVALID_DATA.
 *
 * Returns: (transfer full) (nullable): the bytes
 */
GBytes *
lf_unity_bundle_read_node_range(
	LfUnityBundle  *self,
	guint           index,
	guint64         offset,
	guint64         size,
	GError        **error
);

G_END_DECLS

#endif /* LF_UNITY_BUNDLE_H */

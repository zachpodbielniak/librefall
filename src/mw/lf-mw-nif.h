/*
 * lf-mw-nif.h - Morrowind NetImmerse (NIF 4.0.0.2) files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_NIF_H
#define LF_MW_NIF_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_MW_NIF_VERSION:
 *
 * The only NIF version Morrowind uses, 4.0.0.2.
 */
#define LF_MW_NIF_VERSION (0x04000002u)

/**
 * LF_MW_NIF_MAX_BLOCKS:
 *
 * Largest block count accepted (Morrowind's biggest files have a few
 * thousand), so a corrupted count cannot ask for a huge allocation.
 */
#define LF_MW_NIF_MAX_BLOCKS (1000000u)

/**
 * LfMwKeyType:
 * @LF_MW_KEY_TYPE_NONE: no keys
 * @LF_MW_KEY_TYPE_LINEAR: linear interpolation
 * @LF_MW_KEY_TYPE_QUADRATIC: cubic Hermite with stored tangents
 * @LF_MW_KEY_TYPE_TBC: Kochanek-Bartels (tension, bias, continuity)
 * @LF_MW_KEY_TYPE_XYZ_ROTATION: rotation as three Euler angle tracks
 * @LF_MW_KEY_TYPE_CONSTANT: step, no interpolation
 *
 * How a NIF key group interpolates; the values are the on-disk codes.
 */
typedef enum {
	LF_MW_KEY_TYPE_NONE = 0,
	LF_MW_KEY_TYPE_LINEAR = 1,
	LF_MW_KEY_TYPE_QUADRATIC = 2,
	LF_MW_KEY_TYPE_TBC = 3,
	LF_MW_KEY_TYPE_XYZ_ROTATION = 4,
	LF_MW_KEY_TYPE_CONSTANT = 5
} LfMwKeyType;

GType lf_mw_key_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MW_KEY_TYPE (lf_mw_key_type_get_type())

#define LF_TYPE_MW_NIF (lf_mw_nif_get_type())

G_DECLARE_FINAL_TYPE(LfMwNif, lf_mw_nif, LF, MW_NIF, GObject)

/**
 * LfMwNif:
 *
 * A Morrowind NIF file (meshes and their x*.kf animation files), read
 * from the public NifTools description of version 4.0.0.2: a text
 * header line, the version, the block count, every block preceded by
 * its type name, and the root references.
 *
 * Supported blocks are every type the Morrowind data uses: the node
 * types (NiNode, RootCollisionNode, NiBSAnimationNode,
 * NiBSParticleNode, NiBillboardNode, AvoidNode, NiSwitchNode,
 * NiLODNode, NiCollisionSwitch, NiSortAdjustNode), geometry (NiTriShape,
 * NiTriStrips and their data, particles, lines), properties
 * (texturing, material, alpha, vertex colour, z-buffer, specular,
 * wireframe, dither, shade, stencil, fog), textures (NiSourceTexture,
 * NiPixelData, NiPalette), skinning (NiSkinInstance, NiSkinData), every
 * controller and its data (keyframe, visibility, alpha, material
 * colour, UV, path, morph, particle system, look-at, flip, roll, light
 * colour), the particle modifiers and colliders, extra data (text keys,
 * strings, vertex weights), NiSequenceStreamHelper, lights, cameras and
 * texture effects.
 *
 * Every count is checked against the bytes left before anything is
 * allocated and every reference against the block count, so malformed
 * files fail with %LF_ERROR_INVALID_DATA and unknown block types or
 * other versions with %LF_ERROR_UNSUPPORTED, never a crash.
 *
 * #LfMwMesh turns the geometry into renderable submeshes and
 * #LfMwAnimation reads the keyframes.
 */

/**
 * lf_mw_nif_new_from_bytes:
 * @bytes: the whole file
 * @name: (nullable): a name for error messages
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the parsed file, or %NULL
 */
LfMwNif *
lf_mw_nif_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
);

/**
 * lf_mw_nif_new_from_file:
 * @path: a .nif or .kf file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the parsed file, or %NULL
 */
LfMwNif *
lf_mw_nif_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_mw_nif_get_name:
 * @self: an #LfMwNif
 *
 * Returns: (transfer none): the name given at load (for messages)
 */
const gchar *
lf_mw_nif_get_name(LfMwNif *self);

/**
 * lf_mw_nif_get_block_count:
 * @self: an #LfMwNif
 *
 * Returns: the number of blocks
 */
guint
lf_mw_nif_get_block_count(LfMwNif *self);

/**
 * lf_mw_nif_get_block_type_name:
 * @self: an #LfMwNif
 * @index: a block index
 *
 * Returns: (transfer none) (nullable): the block's type, e.g. "NiNode"
 */
const gchar *
lf_mw_nif_get_block_type_name(
	LfMwNif *self,
	guint    index
);

/**
 * lf_mw_nif_get_block_name:
 * @self: an #LfMwNif
 * @index: a block index
 *
 * Returns: (transfer none) (nullable): the name of a named block
 *   (nodes, geometry, properties, controllers' targets are named
 *   blocks), or %NULL
 */
const gchar *
lf_mw_nif_get_block_name(
	LfMwNif *self,
	guint    index
);

/**
 * lf_mw_nif_get_root_count:
 * @self: an #LfMwNif
 *
 * Returns: the number of root blocks (usually 1)
 */
guint
lf_mw_nif_get_root_count(LfMwNif *self);

/**
 * lf_mw_nif_get_root:
 * @self: an #LfMwNif
 * @index: a root index
 *
 * Returns: the block index of root @index, or -1
 */
gint
lf_mw_nif_get_root(
	LfMwNif *self,
	guint    index
);

/**
 * lf_mw_nif_get_children:
 * @self: an #LfMwNif
 * @index: a block index
 * @out_count: (out): the number of children
 *
 * Returns: (transfer none) (array length=out_count) (nullable): the
 *   child block indices of a node (-1 entries are empty slots), or
 *   %NULL for other blocks
 */
const gint32 *
lf_mw_nif_get_children(
	LfMwNif *self,
	guint    index,
	guint   *out_count
);

/**
 * lf_mw_nif_count_type:
 * @self: an #LfMwNif
 * @type_name: a block type, e.g. "NiTriShape"
 *
 * Returns: the number of blocks of @type_name
 */
guint
lf_mw_nif_count_type(
	LfMwNif     *self,
	const gchar *type_name
);

/**
 * lf_mw_nif_get_texture_names:
 * @self: an #LfMwNif
 *
 * Returns: (transfer full): every external texture file name the file
 *   references (NiSourceTexture), in block order, each once
 */
GStrv
lf_mw_nif_get_texture_names(LfMwNif *self);

/**
 * lf_mw_nif_dump:
 * @self: an #LfMwNif
 *
 * A readable tree: every root and its descendants with type, name,
 * translation, properties, geometry sizes, textures, skins and
 * controllers, then any block no root reaches.
 *
 * Returns: (transfer full): the text
 */
gchar *
lf_mw_nif_dump(LfMwNif *self);

G_END_DECLS

#endif /* LF_MW_NIF_H */

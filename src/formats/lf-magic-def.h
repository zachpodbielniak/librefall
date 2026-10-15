/*
 * lf-magic-def.h - Daggerfall MAGIC.DEF magic item template reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MAGIC_DEF_H
#define LF_MAGIC_DEF_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_MAGIC_DEF_RECORD_SIZE:
 *
 * Bytes of one MAGIC.DEF template.
 */
#define LF_MAGIC_DEF_RECORD_SIZE (62)

/**
 * LF_MAGIC_ITEM_ENCHANTMENT_COUNT:
 *
 * Enchantment slots of a magic item template.
 */
#define LF_MAGIC_ITEM_ENCHANTMENT_COUNT (10)

/**
 * LfMagicItemType:
 * @LF_MAGIC_ITEM_TYPE_REGULAR: an ordinary magic item
 * @LF_MAGIC_ITEM_TYPE_ARTIFACT_CLASS1: an artifact (class 1)
 * @LF_MAGIC_ITEM_TYPE_ARTIFACT_CLASS2: an artifact (class 2)
 *
 * DFU's MagicItemTypes.
 */
typedef enum {
	LF_MAGIC_ITEM_TYPE_REGULAR,
	LF_MAGIC_ITEM_TYPE_ARTIFACT_CLASS1,
	LF_MAGIC_ITEM_TYPE_ARTIFACT_CLASS2
} LfMagicItemType;

GType lf_magic_item_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAGIC_ITEM_TYPE (lf_magic_item_type_get_type())

#define LF_TYPE_MAGIC_ITEM_TEMPLATE (lf_magic_item_template_get_type())

/**
 * LfMagicItemTemplate:
 * @offset: the template's byte offset in the file (DFU's index)
 * @name: the item name
 * @type: the raw type byte (see #LfMagicItemType)
 * @group: item group
 * @group_index: index within the group
 * @enchantment_types: enchantment types, -1 for an unused slot
 * @enchantment_params: enchantment parameters (a SPELLS.STD spell id,
 *   an artifact effect, an enemy or social group, ...)
 * @uses: uses
 * @value: value
 * @material: material
 *
 * One MAGIC.DEF template.  A boxed type.
 */
typedef struct {
	gsize   offset;
	gchar  *name;
	guint   type;
	guint   group;
	guint   group_index;
	gint    enchantment_types[LF_MAGIC_ITEM_ENCHANTMENT_COUNT];
	gint    enchantment_params[LF_MAGIC_ITEM_ENCHANTMENT_COUNT];
	gint    uses;
	gint    value;
	guint   material;
} LfMagicItemTemplate;

GType
lf_magic_item_template_get_type(void) G_GNUC_CONST;

/**
 * lf_magic_item_template_copy:
 * @item: an #LfMagicItemTemplate
 *
 * Returns: (transfer full): a deep copy
 */
LfMagicItemTemplate *
lf_magic_item_template_copy(const LfMagicItemTemplate *item);

/**
 * lf_magic_item_template_free:
 * @item: (nullable): an #LfMagicItemTemplate
 */
void
lf_magic_item_template_free(LfMagicItemTemplate *item);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMagicItemTemplate, lf_magic_item_template_free)

#define LF_TYPE_MAGIC_DEF (lf_magic_def_get_type())

G_DECLARE_FINAL_TYPE(LfMagicDef, lf_magic_def, LF, MAGIC_DEF, GObject)

/**
 * LfMagicDef:
 *
 * MAGIC.DEF: an i32 count followed by fixed 62-byte magic item and
 * artifact templates.
 *
 * Ported from Daggerfall Unity's MagicItemsFile (MIT).
 */

/**
 * lf_magic_def_new_from_bytes:
 * @bytes: the file contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the templates, or %NULL with
 *   %LF_ERROR_INVALID_DATA (negative count, truncated records)
 */
LfMagicDef *
lf_magic_def_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_magic_def_new_from_file:
 * @path: path to MAGIC.DEF
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the templates, or %NULL
 */
LfMagicDef *
lf_magic_def_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_magic_def_get_count:
 * @self: an #LfMagicDef
 *
 * Returns: the number of templates
 */
guint
lf_magic_def_get_count(LfMagicDef *self);

/**
 * lf_magic_def_get_template:
 * @self: an #LfMagicDef
 * @index: a template index
 *
 * Returns: (transfer none) (nullable): the template, %NULL when out of
 *   range
 */
const LfMagicItemTemplate *
lf_magic_def_get_template(
	LfMagicDef *self,
	guint       index
);

G_END_DECLS

#endif /* LF_MAGIC_DEF_H */

/*
 * lf-items-file.h - item templates from the user's FALL.EXE
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.1 (readers).  The record layout
 * and the field decoding follow Daggerfall Unity's ItemsFile.cs (MIT);
 * the version detection is librefall's own (docs/formats/items.org).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ITEMS_FILE_H
#define LF_ITEMS_FILE_H

#include <gio/gio.h>

#include "lf-types.h"
#include "vfs/lf-vfs.h"

G_BEGIN_DECLS

/**
 * LF_ITEMS_FILE_RECORD_SIZE:
 *
 * Size of one item record in FALL.EXE: a 24-byte name followed by the
 * DFU `DFItem` fields (48 bytes in all).
 */
#define LF_ITEMS_FILE_RECORD_SIZE (48)

/**
 * LF_ITEMS_FILE_NAME_SIZE:
 *
 * Size of the NUL-padded name of an item record.
 */
#define LF_ITEMS_FILE_NAME_SIZE (24)

/**
 * LF_ITEMS_FILE_ITEM_COUNT:
 *
 * Number of item templates in FALL.EXE.
 */
#define LF_ITEMS_FILE_ITEM_COUNT (288)

/**
 * LF_ITEMS_FILE_VERSION_SCANNED:
 *
 * The version name lf_items_file_get_version() reports when the file was
 * not in the version table but the signature scan found exactly one
 * table that passed every structural check.
 */
#define LF_ITEMS_FILE_VERSION_SCANNED "signature-scan"

/**
 * LfItemTemplate:
 * @index: the template index (0 .. %LF_ITEMS_FILE_ITEM_COUNT - 1)
 * @name: the display name, from the user's FALL.EXE
 * @base_weight: weight in kilograms before material (file: 0.25 kg units)
 * @hit_points: condition points
 * @capacity_or_target: container capacity or effect target
 * @base_price: price before material, mercantile and condition
 * @enchantment_points: base enchantment points
 * @rarity: rarity; buildings of at least this quality stock it
 * @variants: wearable variants (dye/texture variants)
 * @draw_order_or_effect: paper doll draw order, or ingredient effect
 * @is_blunt_weapon: properties bit 4
 * @is_liquid: properties bit 3
 * @is_one_handed: properties bit 2
 * @is_ingredient: properties bit 0
 * @properties: the raw properties bitfield
 * @world_texture_archive: TEXTURE archive of the dropped item
 * @world_texture_record: record in that archive
 * @player_texture_archive: inventory image archive (TEXTURE.nnn style index)
 * @player_texture_record: record in that archive
 * @file_offset: where the record was read in FALL.EXE
 *
 * One item template (Daggerfall Unity's `ItemTemplate`, decoded from a
 * `DFItem` record).  The group and group index an item uses in play
 * come from #LfItemTemplateTable, not from FALL.EXE.
 */
typedef struct {
	gint      index;
	gchar    *name;
	gdouble   base_weight;
	gint      hit_points;
	gint      capacity_or_target;
	gint      base_price;
	gint      enchantment_points;
	guint8    rarity;
	guint8    variants;
	guint8    draw_order_or_effect;
	gboolean  is_blunt_weapon;
	gboolean  is_liquid;
	gboolean  is_one_handed;
	gboolean  is_ingredient;
	guint8    properties;
	gint      world_texture_archive;
	gint      world_texture_record;
	gint      player_texture_archive;
	gint      player_texture_record;
	gint64    file_offset;
} LfItemTemplate;

GType lf_item_template_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ITEM_TEMPLATE (lf_item_template_get_type())

/**
 * lf_item_template_copy:
 * @self: a template
 *
 * Returns: (transfer full): a copy
 */
LfItemTemplate *
lf_item_template_copy(const LfItemTemplate *self);

/**
 * lf_item_template_free:
 * @self: (transfer full): a template
 */
void
lf_item_template_free(LfItemTemplate *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfItemTemplate, lf_item_template_free)

#define LF_TYPE_ITEMS_FILE (lf_items_file_get_type())

G_DECLARE_FINAL_TYPE(LfItemsFile, lf_items_file, LF, ITEMS_FILE, GObject)

/**
 * LfItemsFile:
 *
 * The %LF_ITEMS_FILE_ITEM_COUNT item templates inside the user's
 * FALL.EXE.  Their offset differs between releases, so the reader:
 *
 * 1. looks the file's size and SHA-256 up in the version table
 *    (`data/tables/fall-exe-versions.yaml`: size, digest, name, offset);
 * 2. otherwise scans for the table's signature (the "Ruby" record, as
 *    Daggerfall Unity does) and accepts a candidate only when all
 *    templates pass structural validation (NUL-padded names of 1 .. 23
 *    characters without control characters, weights in range, no
 *    negative price, capacity, enchantment points or inventory texture,
 *    no undefined property bits) and exactly one candidate passes;
 * 3. otherwise fails with %LF_ERROR_UNKNOWN_VERSION.  It never guesses.
 */

/**
 * lf_items_file_new_from_bytes:
 * @bytes: the whole FALL.EXE
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the templates, or %NULL with
 *   %LF_ERROR_UNKNOWN_VERSION (no table found), or
 *   %LF_ERROR_INVALID_DATA (a table entry matched but its records did
 *   not validate)
 */
LfItemsFile *
lf_items_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_items_file_new_from_file:
 * @path: path to FALL.EXE
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the templates, or %NULL
 */
LfItemsFile *
lf_items_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_items_file_find:
 * @vfs: the data directory
 *
 * FALL.EXE lives next to ARENA2 (the DAGGER directory), any case; some
 * installs keep a copy inside ARENA2, which is checked second.
 *
 * Returns: (transfer full) (nullable): the path of FALL.EXE, or %NULL
 */
gchar *
lf_items_file_find(LfVfs *vfs);

/**
 * lf_items_file_get_count:
 * @self: an #LfItemsFile
 *
 * Returns: the number of templates (%LF_ITEMS_FILE_ITEM_COUNT)
 */
guint
lf_items_file_get_count(LfItemsFile *self);

/**
 * lf_items_file_get_template:
 * @self: an #LfItemsFile
 * @index: a template index
 *
 * Returns: (transfer none) (nullable): the template, or %NULL out of range
 */
const LfItemTemplate *
lf_items_file_get_template(
	LfItemsFile *self,
	guint        index
);

/**
 * lf_items_file_get_version:
 * @self: an #LfItemsFile
 *
 * Returns: (transfer none): the version table entry's name (e.g.
 *   "1.07.213"), or %LF_ITEMS_FILE_VERSION_SCANNED
 */
const gchar *
lf_items_file_get_version(LfItemsFile *self);

/**
 * lf_items_file_get_offset:
 * @self: an #LfItemsFile
 *
 * Returns: the file offset of the first template record
 */
gint64
lf_items_file_get_offset(LfItemsFile *self);

/**
 * lf_items_file_get_sha256:
 * @self: an #LfItemsFile
 *
 * Returns: (transfer none): the lowercase hex SHA-256 of the whole file
 */
const gchar *
lf_items_file_get_sha256(LfItemsFile *self);

G_END_DECLS

#endif /* LF_ITEMS_FILE_H */

/*
 * lf-overhauls.h - the replacement packs on disk and their order
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 unit U9.1.  Players drop Daggerfall Unity loose-file packs (art,
 * sound and music they own; librefall ships none) into the replacements
 * directory, one directory per pack.  #LfOverhauls finds them, keeps
 * their order and on/off state in the configuration
 * (`replacements.order`, `replacements.disabled`) and mounts the enabled
 * ones as the #LfVfs pack layer, above the mods.  The Overhauls window
 * (lf-ui-overhauls-window.h) is its picker.  See
 * docs/mods/loose-files.org and docs/manual/overhauls.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_OVERHAULS_H
#define LF_OVERHAULS_H

#include <glib-object.h>

#include "lf-types.h"
#include "config/lf-config.h"
#include "vfs/lf-vfs.h"

G_BEGIN_DECLS

/**
 * LF_OVERHAULS_LOOSE_PACK_ID:
 * The id of the pack formed by loose files put straight into the
 * replacements directory (its own `Textures/`, `Sound/` or `Fonts/`).
 */
#define LF_OVERHAULS_LOOSE_PACK_ID "loose"

/**
 * LfPackContents:
 * @LF_PACK_CONTENT_NONE: nothing librefall reads
 * @LF_PACK_CONTENT_TEXTURES: world and billboard textures and their
 *   `.xml` sidecars (`Textures/`)
 * @LF_PACK_CONTENT_IMAGES: UI images (`Textures/Img/`)
 * @LF_PACK_CONTENT_CIF: CIF / RCI records: weapons, spell hands, faces,
 *   UI pieces (`Textures/CifRci/`)
 * @LF_PACK_CONTENT_SOUNDS: sound clips (`Sound/<Clip>.wav` or `.ogg`)
 * @LF_PACK_CONTENT_MUSIC: songs (`Sound/song_<name>.ogg` or `.mid`)
 * @LF_PACK_CONTENT_FONTS: classic bitmap fonts (`Fonts/FONTnnnn.FNT`)
 *
 * What a pack replaces.  Images, CIF records and fonts together make a
 * UI pack.  The nicks are "textures", "images", "cif", "sounds",
 * "music" and "fonts".
 */
typedef enum {
	LF_PACK_CONTENT_NONE     = 0,
	LF_PACK_CONTENT_TEXTURES = 1 << 0,
	LF_PACK_CONTENT_IMAGES   = 1 << 1,
	LF_PACK_CONTENT_CIF      = 1 << 2,
	LF_PACK_CONTENT_SOUNDS   = 1 << 3,
	LF_PACK_CONTENT_MUSIC    = 1 << 4,
	LF_PACK_CONTENT_FONTS    = 1 << 5
} LfPackContents;

GType lf_pack_contents_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PACK_CONTENTS (lf_pack_contents_get_type())

/**
 * lf_pack_contents_describe:
 * @contents: a set of #LfPackContents
 *
 * A short phrase for the picker: "textures, UI, sounds, music"
 * (images, CIF records and fonts read as "UI").
 *
 * Returns: (transfer full): the phrase ("nothing" for none)
 */
gchar *
lf_pack_contents_describe(LfPackContents contents);

/**
 * LfOverhaulPack:
 *
 * One pack found in the replacements directory: a reference-counted,
 * immutable record.
 */
typedef struct _LfOverhaulPack LfOverhaulPack;

#define LF_TYPE_OVERHAUL_PACK (lf_overhaul_pack_get_type())

GType lf_overhaul_pack_get_type(void) G_GNUC_CONST;

/**
 * lf_overhaul_pack_ref:
 * @self: an #LfOverhaulPack
 *
 * Returns: (transfer full): @self
 */
LfOverhaulPack *
lf_overhaul_pack_ref(LfOverhaulPack *self);

/**
 * lf_overhaul_pack_unref:
 * @self: (transfer full): an #LfOverhaulPack
 */
void
lf_overhaul_pack_unref(LfOverhaulPack *self);

/**
 * lf_overhaul_pack_get_id:
 * @self: an #LfOverhaulPack
 *
 * Returns: (transfer none): the pack's directory name, or
 *   %LF_OVERHAULS_LOOSE_PACK_ID
 */
const gchar *
lf_overhaul_pack_get_id(LfOverhaulPack *self);

/**
 * lf_overhaul_pack_get_path:
 * @self: an #LfOverhaulPack
 *
 * Returns: (transfer none): the directory mounted for the pack
 */
const gchar *
lf_overhaul_pack_get_path(LfOverhaulPack *self);

/**
 * lf_overhaul_pack_get_contents:
 * @self: an #LfOverhaulPack
 *
 * Returns: what the pack replaces
 */
LfPackContents
lf_overhaul_pack_get_contents(LfOverhaulPack *self);

/**
 * lf_overhaul_pack_get_file_count:
 * @self: an #LfOverhaulPack
 *
 * Returns: the number of replacement files counted in the pack
 */
guint
lf_overhaul_pack_get_file_count(LfOverhaulPack *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfOverhaulPack, lf_overhaul_pack_unref)

#define LF_TYPE_OVERHAULS (lf_overhauls_get_type())

G_DECLARE_FINAL_TYPE(LfOverhauls, lf_overhauls, LF, OVERHAULS, GObject)

/**
 * lf_overhauls_new:
 * @config: the configuration (`replacements.*`); its order and disabled
 *   lists change with the picker
 *
 * Returns: (transfer full): a set with no packs (see lf_overhauls_scan())
 */
LfOverhauls *
lf_overhauls_new(LfConfig *config);

/**
 * lf_overhauls_get_config:
 * @self: an #LfOverhauls
 *
 * Returns: (transfer none): the configuration
 */
LfConfig *
lf_overhauls_get_config(LfOverhauls *self);

/**
 * lf_overhauls_get_directory:
 * @self: an #LfOverhauls
 *
 * Returns: (transfer full): `replacements.dir`, or
 *   `$XDG_DATA_HOME/librefall/replacements` when it is unset
 */
gchar *
lf_overhauls_get_directory(LfOverhauls *self);

/**
 * lf_overhauls_scan:
 * @self: an #LfOverhauls
 * @error: return location for a #GError
 *
 * Finds the packs: every directory under the replacements directory
 * holding something librefall reads (#LfPackContents), and the
 * directory itself as the %LF_OVERHAULS_LOOSE_PACK_ID pack when it holds
 * `Textures/`, `Sound/` or `Fonts/` of its own.  A missing default
 * directory simply has no packs.  Emits #LfOverhauls::changed.
 *
 * Returns: %TRUE; %FALSE with %LF_ERROR_NOT_FOUND when an explicitly
 *   set `replacements.dir` is not a directory (there are no packs then)
 */
gboolean
lf_overhauls_scan(
	LfOverhauls  *self,
	GError      **error
);

/**
 * lf_overhauls_get_packs:
 * @self: an #LfOverhauls
 *
 * The packs in their order, the one that wins first: the ids named in
 * `replacements.order` as listed, then the others by id.
 *
 * Returns: (transfer none) (element-type LfOverhaulPack): the packs
 */
GPtrArray *
lf_overhauls_get_packs(LfOverhauls *self);

/**
 * lf_overhauls_find:
 * @self: an #LfOverhauls
 * @id: a pack id
 *
 * Returns: (transfer none) (nullable): the pack
 */
LfOverhaulPack *
lf_overhauls_find(
	LfOverhauls *self,
	const gchar *id
);

/**
 * lf_overhauls_is_enabled:
 * @self: an #LfOverhauls
 * @id: a pack id
 *
 * Returns: whether the pack is switched on (not in
 *   `replacements.disabled`); %FALSE for an unknown id
 */
gboolean
lf_overhauls_is_enabled(
	LfOverhauls *self,
	const gchar *id
);

/**
 * lf_overhauls_set_enabled:
 * @self: an #LfOverhauls
 * @id: a pack id
 * @enabled: switch it on or off
 *
 * Updates `replacements.disabled` and emits #LfOverhauls::changed.
 * Call lf_overhauls_apply() and lf_overhauls_save() to use and keep it.
 *
 * Returns: %FALSE for an unknown pack
 */
gboolean
lf_overhauls_set_enabled(
	LfOverhauls *self,
	const gchar *id,
	gboolean     enabled
);

/**
 * lf_overhauls_move:
 * @self: an #LfOverhauls
 * @id: a pack id
 * @delta: places to move: negative towards the top (wins more),
 *   positive towards the bottom
 *
 * Reorders the packs (clamped at both ends), writes the whole order to
 * `replacements.order` and emits #LfOverhauls::changed.
 *
 * Returns: %FALSE for an unknown pack or a move that changes nothing
 */
gboolean
lf_overhauls_move(
	LfOverhauls *self,
	const gchar *id,
	gint         delta
);

/**
 * lf_overhauls_apply:
 * @self: an #LfOverhauls
 * @vfs: the filesystem
 *
 * Replaces the pack layer of @vfs with the enabled packs, the first
 * pack on top.  With `replacements.enabled` off no pack is mounted.
 *
 * Returns: the number of packs mounted
 */
guint
lf_overhauls_apply(
	LfOverhauls *self,
	LfVfs       *vfs
);

/**
 * lf_overhauls_save:
 * @self: an #LfOverhauls
 * @path: (nullable): the YAML file; %NULL is lf_config_get_user_yaml_path()
 * @error: return location for a #GError
 *
 * Writes `replacements.order` and `replacements.disabled` into the user
 * configuration: the file as it is on disk (or the first configuration
 * lf_config_find_yaml() finds, or the defaults) with only these two
 * options replaced, as the options window saves.  A file that does not
 * parse is not written over.
 *
 * Returns: %TRUE when written
 */
gboolean
lf_overhauls_save(
	LfOverhauls  *self,
	const gchar  *path,
	GError      **error
);

/**
 * lf_overhauls_describe:
 * @self: an #LfOverhauls
 *
 * The `--list-packs` text: the directory, then one line per pack in
 * order ("1. id [on] textures, UI (42 files)").
 *
 * Returns: (transfer full): the text
 */
gchar *
lf_overhauls_describe(LfOverhauls *self);

/**
 * LfOverhauls::changed:
 * @self: the set
 *
 * The packs, their order or their on/off state changed.
 */

G_END_DECLS

#endif /* LF_OVERHAULS_H */

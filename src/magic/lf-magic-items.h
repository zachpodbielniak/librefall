/*
 * lf-magic-items.h - magic items and artifacts from MAGIC.DEF
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0); implemented by U5.5 (m5-items), ported from Daggerfall
 * Unity's ItemBuilder.CreateRandomMagicItem / CreateRegularMagicItem /
 * CreateItem for artifacts and DaggerfallUnityItem's legacy magic (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop).  Templates and
 * names come from the user's MAGIC.DEF at run time.  See
 * docs/design/m5-contract.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MAGIC_ITEMS_H
#define LF_MAGIC_ITEMS_H

#include <glib-object.h>

#include "lf-types.h"
#include "formats/lf-magic-def.h"

G_BEGIN_DECLS

/**
 * lf_magic_items_create:
 * @magic_def: MAGIC.DEF
 * @index: a template index
 * @templates: the item templates
 * @player_level: the player's level (materials)
 * @random: the random source
 * @error: return location for a #GError
 *
 * DFU `CreateRegularMagicItem` (regular templates) and the artifact
 * creation (artifact templates, flagged with lf_item_set_artifact()):
 * regular items get a random base item of the template's group class,
 * artifacts the base item of their group and group index in their
 * material; then the MAGIC.DEF name, worth (regular items: the
 * enchantments' points; artifacts: MAGIC.DEF's value), uses (condition)
 * and classic enchantments.  Regular items are unidentified, artifacts
 * identified.  The session behind @templates (if any) supplies the
 * spells the worth needs and the player's gender.
 *
 * Returns: (transfer full) (nullable): the item; %LF_ERROR_NOT_FOUND for
 *   a bad index
 */
LfItem *
lf_magic_items_create(
	LfMagicDef           *magic_def,
	guint                 index,
	LfItemTemplateTable  *templates,
	gint                  player_level,
	LfRandom             *random,
	GError              **error
);

/**
 * lf_magic_items_create_random:
 * @magic_def: MAGIC.DEF
 * @templates: the item templates
 * @player_level: the player's level
 * @random: the random source
 * @error: return location for a #GError
 *
 * DFU `CreateRandomMagicItem` (loot, shops): a random regular template.
 *
 * Returns: (transfer full) (nullable): the item; %LF_ERROR_NOT_FOUND
 *   when MAGIC.DEF has no regular template
 */
LfItem *
lf_magic_items_create_random(
	LfMagicDef           *magic_def,
	LfItemTemplateTable  *templates,
	gint                  player_level,
	LfRandom             *random,
	GError              **error
);

/**
 * lf_magic_items_find_artifact:
 * @magic_def: MAGIC.DEF
 * @name: an artifact name as MAGIC.DEF spells it (case-insensitive)
 *
 * Returns: the template index of the artifact, -1 when absent
 */
gint
lf_magic_items_find_artifact(
	LfMagicDef  *magic_def,
	const gchar *name
);

/**
 * lf_magic_items_get_artifact_count:
 * @magic_def: MAGIC.DEF
 *
 * Returns: the number of artifact templates
 */
guint
lf_magic_items_get_artifact_count(LfMagicDef *magic_def);

G_END_DECLS

#endif /* LF_MAGIC_ITEMS_H */

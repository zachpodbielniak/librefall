/*
 * lf-artifacts.h - the classic artifacts: catalogue, creation, rewards
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 lane special (U9.3).  The 23 artifacts of Daggerfall Unity's
 * ArtifactsSubTypes (Game/Items/ItemEnums.cs), the artifact templates of
 * the user's MAGIC.DEF (DFU ItemHelper.GetArtifactTemplate: the n-th
 * artifact template is subtype n), and the creation of artifact items for
 * quest rewards, Daedra and scripts (DFU ItemBuilder / SetArtifact
 * through lf_magic_items_create()).  The artifacts' powers are effects:
 * the ten with a power of their own (Special effects keyed by their DFU
 * names, src/magic/effects/lf-effects-special.c) and MAGIC.DEF's classic
 * enchantments (cast when used / held / strikes, ...) for the others.
 * MIT License, Copyright (C) 2009-2023 Daggerfall Workshop.  See
 * docs/magic/artifacts.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ARTIFACTS_H
#define LF_ARTIFACTS_H

#include <glib-object.h>

#include "lf-types.h"
#include "formats/lf-magic-def.h"

G_BEGIN_DECLS

/**
 * LfArtifact:
 * @LF_ARTIFACT_NONE: not an artifact
 * @LF_ARTIFACT_MASQUE_OF_CLAVICUS: the Masque of Clavicus Vile
 * @LF_ARTIFACT_MEHRUNES_RAZOR: Mehrunes' Razor
 * @LF_ARTIFACT_MACE_OF_MOLAG_BAL: the Mace of Molag Bal
 * @LF_ARTIFACT_HIRCINE_RING: Hircine's Ring
 * @LF_ARTIFACT_SANGUINE_ROSE: Sanguine's Rose
 * @LF_ARTIFACT_OGHMA_INFINIUM: the Oghma Infinium
 * @LF_ARTIFACT_WABBAJACK: the Wabbajack
 * @LF_ARTIFACT_RING_OF_NAMIRA: the Ring of Namira
 * @LF_ARTIFACT_SKULL_OF_CORRUPTION: the Skull of Corruption
 * @LF_ARTIFACT_AZURAS_STAR: Azura's Star
 * @LF_ARTIFACT_VOLENDRUNG: Volendrung
 * @LF_ARTIFACT_WARLOCKS_RING: the Warlock's Ring
 * @LF_ARTIFACT_AURIELS_BOW: Auriel's Bow
 * @LF_ARTIFACT_NECROMANCERS_AMULET: the Necromancer's Amulet
 * @LF_ARTIFACT_CHRYSAMERE: Chrysamere
 * @LF_ARTIFACT_LORDS_MAIL: the Lord's Mail
 * @LF_ARTIFACT_STAFF_OF_MAGNUS: the Staff of Magnus
 * @LF_ARTIFACT_RING_OF_KHAJIIT: the Ring of Khajiiti
 * @LF_ARTIFACT_EBONY_MAIL: the Ebony Mail
 * @LF_ARTIFACT_AURIELS_SHIELD: Auriel's Shield
 * @LF_ARTIFACT_SPELL_BREAKER: Spell Breaker
 * @LF_ARTIFACT_SKELETONS_KEY: the Skeleton's Key
 * @LF_ARTIFACT_EBONY_BLADE: the Ebony Blade
 *
 * The classic artifacts in DFU `ArtifactsSubTypes` order: the value is
 * the parameter of a special artifact enchantment (classic enchantment
 * type 26) and the artifact's ordinal among MAGIC.DEF's artifact
 * templates.  Nicks are DFU's names in lower case with dashes
 * ("masque-of-clavicus", "hircine-ring", ...).
 */
typedef enum {
	LF_ARTIFACT_NONE = -1,
	LF_ARTIFACT_MASQUE_OF_CLAVICUS = 0,
	LF_ARTIFACT_MEHRUNES_RAZOR = 1,
	LF_ARTIFACT_MACE_OF_MOLAG_BAL = 2,
	LF_ARTIFACT_HIRCINE_RING = 3,
	LF_ARTIFACT_SANGUINE_ROSE = 4,
	LF_ARTIFACT_OGHMA_INFINIUM = 5,
	LF_ARTIFACT_WABBAJACK = 6,
	LF_ARTIFACT_RING_OF_NAMIRA = 7,
	LF_ARTIFACT_SKULL_OF_CORRUPTION = 8,
	LF_ARTIFACT_AZURAS_STAR = 9,
	LF_ARTIFACT_VOLENDRUNG = 10,
	LF_ARTIFACT_WARLOCKS_RING = 11,
	LF_ARTIFACT_AURIELS_BOW = 12,
	LF_ARTIFACT_NECROMANCERS_AMULET = 13,
	LF_ARTIFACT_CHRYSAMERE = 14,
	LF_ARTIFACT_LORDS_MAIL = 15,
	LF_ARTIFACT_STAFF_OF_MAGNUS = 16,
	LF_ARTIFACT_RING_OF_KHAJIIT = 17,
	LF_ARTIFACT_EBONY_MAIL = 18,
	LF_ARTIFACT_AURIELS_SHIELD = 19,
	LF_ARTIFACT_SPELL_BREAKER = 20,
	LF_ARTIFACT_SKELETONS_KEY = 21,
	LF_ARTIFACT_EBONY_BLADE = 22
} LfArtifact;

GType lf_artifact_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ARTIFACT (lf_artifact_get_type())

/**
 * LF_ARTIFACT_COUNT:
 *
 * The number of classic artifacts (DFU `ArtifactsSubTypes`).
 */
#define LF_ARTIFACT_COUNT (23)

/**
 * LF_ARTIFACT_OGHMA_BONUS_POOL:
 *
 * Attribute bonus points the Oghma Infinium grants (DFU
 * DaggerfallCharacterSheetWindow `oghmaBonusPool`).
 */
#define LF_ARTIFACT_OGHMA_BONUS_POOL (30)

/**
 * lf_artifact_get_key:
 * @artifact: an artifact
 *
 * DFU's name of @artifact (`ArtifactsSubTypes.ToString()`): the key of
 * its special effect when it has one ("Mehrunes_Razor") and the name
 * quests use for artifact rewards.
 *
 * Returns: (nullable): the name, %NULL for %LF_ARTIFACT_NONE or an
 *   out-of-range value
 */
const gchar *
lf_artifact_get_key(LfArtifact artifact);

/**
 * lf_artifact_from_name:
 * @name: an artifact's DFU name ("Ebony_Mail"), nick ("ebony-mail") or
 *   item name ("Ebony Mail", "Hircine's Ring")
 *
 * Case, apostrophes, spaces, dashes and underscores do not matter (DFU
 * `LegacyGetArtifactSubType` reads names the same way).
 *
 * Returns: the artifact, %LF_ARTIFACT_NONE when @name names none
 */
LfArtifact
lf_artifact_from_name(const gchar *name);

/**
 * lf_artifact_get_effect_key:
 * @artifact: an artifact
 *
 * The key of the Special effect that carries @artifact's own power (DFU
 * Effects/Special: the Masque, the Razor, the Mace, Sanguine's Rose, the
 * Oghma Infinium, the Wabbajack, the Ring of Namira, the Skull of
 * Corruption, Azura's Star).  Hircine's Ring has none: the lycanthropy
 * curse looks for it.  The other artifacts work through their classic
 * enchantments only.
 *
 * Returns: (nullable): the effect key, or %NULL
 */
const gchar *
lf_artifact_get_effect_key(LfArtifact artifact);

/**
 * lf_artifacts_get_template_index:
 * @magic_def: MAGIC.DEF
 * @artifact: an artifact
 *
 * DFU `ItemHelper.GetArtifactTemplate`: the MAGIC.DEF template of the
 * @artifact-th artifact template.
 *
 * Returns: the template index, -1 when MAGIC.DEF has too few artifacts
 */
gint
lf_artifacts_get_template_index(
	LfMagicDef *magic_def,
	LfArtifact  artifact
);

/**
 * lf_artifacts_get_item_artifact:
 * @magic_def: MAGIC.DEF the item was made from
 * @item: an item
 *
 * Returns: the artifact @item is (by its MAGIC.DEF template, see
 *   lf_item_get_artifact()), %LF_ARTIFACT_NONE for other items
 */
LfArtifact
lf_artifacts_get_item_artifact(
	LfMagicDef *magic_def,
	LfItem     *item
);

/**
 * lf_artifacts_create:
 * @session: the session (its MAGIC.DEF, item templates, player, random)
 * @artifact: the artifact
 * @error: return location for a #GError
 *
 * Creates the artifact item (DFU `ItemBuilder.CreateItem(ItemGroups.
 * Artifacts, artifact)`, `SetArtifact`): the base item of the template's
 * group in its material, MAGIC.DEF's name, value, uses and enchantments,
 * the artifact image of the player's gender, identified.
 *
 * Returns: (transfer full) (nullable): the item; %LF_ERROR_NOT_FOUND
 *   without MAGIC.DEF or without the artifact's template
 */
LfItem *
lf_artifacts_create(
	LfSession   *session,
	LfArtifact   artifact,
	GError     **error
);

/**
 * lf_artifacts_create_reward:
 * @session: the session
 * @name: an artifact as lf_artifact_from_name() reads it, or an artifact
 *   name as MAGIC.DEF spells it
 * @error: return location for a #GError
 *
 * The quest reward path (DFU quest `Item _x_ artifact Name`): resolves
 * @name and creates the artifact.
 *
 * Returns: (transfer full) (nullable): the item; %LF_ERROR_NOT_FOUND for
 *   an unknown name
 */
LfItem *
lf_artifacts_create_reward(
	LfSession    *session,
	const gchar  *name,
	GError      **error
);

/**
 * lf_artifacts_give:
 * @session: the session
 * @artifact: the artifact
 * @error: return location for a #GError
 *
 * Creates @artifact into the player's inventory and emits
 * %LF_HOOK_INVENTORY_CHANGED (reason "reward", the item's uid).
 *
 * Returns: (transfer none) (nullable): the stored item; %NULL with an
 *   error without a player or the artifact's template
 */
LfItem *
lf_artifacts_give(
	LfSession   *session,
	LfArtifact   artifact,
	GError     **error
);

/**
 * lf_artifacts_player_has:
 * @session: the session
 * @artifact: an artifact
 *
 * Returns: %TRUE when the player carries @artifact
 */
gboolean
lf_artifacts_player_has(
	LfSession  *session,
	LfArtifact  artifact
);

/**
 * lf_artifacts_take_oghma_level_up:
 * @session: the session
 *
 * The Oghma Infinium's level up (DFU `OghmaLevelUp`): when the player
 * read the book (its effect marks the player), the mark is cleared and
 * %LF_ARTIFACT_OGHMA_BONUS_POOL attribute bonus points become pending in
 * the session's #LfProgression without a new level, for the character
 * sheet's level-up mode.  The lane calls it from its session tick; the
 * character sheet may call it when it opens.
 *
 * Returns: %TRUE when a level up was taken
 */
gboolean
lf_artifacts_take_oghma_level_up(LfSession *session);

G_END_DECLS

#endif /* LF_ARTIFACTS_H */

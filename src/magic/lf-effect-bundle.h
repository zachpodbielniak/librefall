/*
 * lf-effect-bundle.h - spells, potions, diseases: bundles of effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0), implemented by the contract.  Ported from Daggerfall
 * Unity's EffectBundleSettings / EffectEntry (MagicAndEffectsStructs.cs),
 * EntityEffectBundle.cs and LiveEffectBundle.cs (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop).  See docs/magic/effects.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_EFFECT_BUNDLE_H
#define LF_EFFECT_BUNDLE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "magic/lf-effect-types.h"

G_BEGIN_DECLS

/**
 * LF_EFFECT_BUNDLE_VERSION:
 *
 * Current bundle settings version (DFU `CurrentSpellVersion`); bundles
 * of an older version than 1 are refused.
 */
#define LF_EFFECT_BUNDLE_VERSION (1)

/**
 * LF_BUNDLE_RUNTIME_ITEM_RECAST:
 *
 * #LfEffectBundleSettings.runtime_flags bit: a held item's bundle that
 * is removed and recast when the item's effects reroll (DFU
 * `BundleRuntimeFlags.ItemRecastEnabled`).
 */
#define LF_BUNDLE_RUNTIME_ITEM_RECAST (1)

/* ------------------------------------------------------------------ */
/* entries                                                             */

#define LF_TYPE_EFFECT_ENTRY (lf_effect_entry_get_type())

/**
 * LfEffectEntry:
 * @key: the effect key, owned
 * @settings: the effect's settings
 * @enchantment_param: (nullable): the enchantment parameter, owned
 *
 * One effect of a bundle (DFU `EffectEntry`).
 */
typedef struct {
	gchar              *key;
	LfEffectSettings    settings;
	LfEnchantmentParam *enchantment_param;
} LfEffectEntry;

GType
lf_effect_entry_get_type(void) G_GNUC_CONST;

/**
 * lf_effect_entry_new:
 * @key: the effect key
 * @settings: (nullable): the settings (copied); %NULL uses
 *   lf_effect_settings_init_default()
 *
 * Returns: (transfer full): a new entry without enchantment parameter
 */
LfEffectEntry *
lf_effect_entry_new(
	const gchar            *key,
	const LfEffectSettings *settings
);

/**
 * lf_effect_entry_copy:
 * @entry: an #LfEffectEntry
 *
 * Returns: (transfer full): a deep copy
 */
LfEffectEntry *
lf_effect_entry_copy(const LfEffectEntry *entry);

/**
 * lf_effect_entry_free:
 * @entry: (nullable): an #LfEffectEntry
 */
void
lf_effect_entry_free(LfEffectEntry *entry);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfEffectEntry, lf_effect_entry_free)

/* ------------------------------------------------------------------ */
/* bundle settings                                                     */

#define LF_TYPE_EFFECT_BUNDLE_SETTINGS (lf_effect_bundle_settings_get_type())

/**
 * LfEffectBundleSettings:
 * @version: %LF_EFFECT_BUNDLE_VERSION
 * @bundle_type: what the bundle is
 * @target: how it reaches its targets (one #LfEffectTarget value)
 * @element: how it manifests (one #LfEffectElement value)
 * @runtime_flags: %LF_BUNDLE_RUNTIME_ITEM_RECAST and friends
 * @name: (nullable): the spell name (player's input or the user's
 *   SPELLS.STD), owned
 * @icon_index: classic spell icon index
 * @icon_pack: (nullable): a mod's icon pack key, %NULL for the classic
 *   icons, owned
 * @minimum_casting_cost: always costs the minimum 5 spell points
 *   (vampire powers)
 * @no_casting_anims: released without the casting animation
 * @tag: (nullable): free text for mods, owned
 * @effects: (element-type LfEffectEntry): the effects, owned
 * @standard_spell_index: the SPELLS.STD id it came from, -1 for none
 *
 * A spell, potion, disease or item bundle as data (DFU
 * `EffectBundleSettings`): what spellbooks hold, the spellmaker builds,
 * SPELLS.STD records convert to and saves keep.  Reference counted; treat
 * a shared record as read-only (copy before changing).
 */
struct _LfEffectBundleSettings {
	gint             version;
	LfBundleType     bundle_type;
	LfEffectTarget   target;
	LfEffectElement  element;
	guint            runtime_flags;
	gchar           *name;
	gint             icon_index;
	gchar           *icon_pack;
	gboolean         minimum_casting_cost;
	gboolean         no_casting_anims;
	gchar           *tag;
	GPtrArray       *effects;
	gint             standard_spell_index;

	/*< private >*/
	gint             ref_count;
};

GType
lf_effect_bundle_settings_get_type(void) G_GNUC_CONST;

/**
 * lf_effect_bundle_settings_new:
 * @bundle_type: the bundle type
 * @target: the target
 * @element: the element
 *
 * Returns: (transfer full): a version 1 bundle without effects or name
 */
LfEffectBundleSettings *
lf_effect_bundle_settings_new(
	LfBundleType     bundle_type,
	LfEffectTarget   target,
	LfEffectElement  element
);

/**
 * lf_effect_bundle_settings_ref:
 * @settings: an #LfEffectBundleSettings
 *
 * Returns: (transfer full): @settings
 */
LfEffectBundleSettings *
lf_effect_bundle_settings_ref(LfEffectBundleSettings *settings);

/**
 * lf_effect_bundle_settings_unref:
 * @settings: (nullable) (transfer full): an #LfEffectBundleSettings
 */
void
lf_effect_bundle_settings_unref(LfEffectBundleSettings *settings);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfEffectBundleSettings, lf_effect_bundle_settings_unref)

/**
 * lf_effect_bundle_settings_copy:
 * @settings: an #LfEffectBundleSettings
 *
 * Returns: (transfer full): a deep, unshared copy
 */
LfEffectBundleSettings *
lf_effect_bundle_settings_copy(const LfEffectBundleSettings *settings);

/**
 * lf_effect_bundle_settings_set_name:
 * @settings: an #LfEffectBundleSettings
 * @name: (nullable): the name
 */
void
lf_effect_bundle_settings_set_name(
	LfEffectBundleSettings *settings,
	const gchar            *name
);

/**
 * lf_effect_bundle_settings_add_effect:
 * @settings: an #LfEffectBundleSettings
 * @key: the effect key
 * @effect_settings: (nullable): its settings (copied; %NULL defaults)
 *
 * Returns: (transfer none): the new entry
 */
LfEffectEntry *
lf_effect_bundle_settings_add_effect(
	LfEffectBundleSettings *settings,
	const gchar            *key,
	const LfEffectSettings *effect_settings
);

/**
 * lf_effect_bundle_settings_get_effect_count:
 * @settings: an #LfEffectBundleSettings
 *
 * Returns: the number of effects
 */
guint
lf_effect_bundle_settings_get_effect_count(const LfEffectBundleSettings *settings);

/**
 * lf_effect_bundle_settings_get_effect:
 * @settings: an #LfEffectBundleSettings
 * @index: an effect index
 *
 * Returns: (transfer none) (nullable): the entry
 */
LfEffectEntry *
lf_effect_bundle_settings_get_effect(
	const LfEffectBundleSettings *settings,
	guint                         index
);

/**
 * lf_effect_bundle_settings_save_state:
 * @settings: an #LfEffectBundleSettings
 *
 * Returns: (transfer full): an `a{sv}` with "version", "type", "target",
 *   "element" (nicks), "runtime-flags", "name", "icon", "icon-pack",
 *   "minimum-cost", "no-anims", "tag", "standard-spell" and "effects"
 *   (`aa{sv}`: "key", "settings" (ai), optional "param" ((is)))
 */
GVariant *
lf_effect_bundle_settings_save_state(const LfEffectBundleSettings *settings);

/**
 * lf_effect_bundle_settings_new_from_state:
 * @state: a dictionary from lf_effect_bundle_settings_save_state()
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the settings, or %NULL with
 *   %LF_ERROR_INVALID_DATA (unknown nick, missing key, version < 1)
 */
LfEffectBundleSettings *
lf_effect_bundle_settings_new_from_state(
	GVariant  *state,
	GError   **error
);

/* ------------------------------------------------------------------ */
/* a bundle on its way                                                 */

#define LF_TYPE_EFFECT_BUNDLE (lf_effect_bundle_get_type())

G_DECLARE_FINAL_TYPE(LfEffectBundle, lf_effect_bundle, LF, EFFECT_BUNDLE, GObject)

/**
 * LfEffectBundle:
 *
 * A bundle being cast or applied (DFU `EntityEffectBundle`): its
 * settings, the caster (weak), the equipped item it comes from (held
 * items) or the item that cast it, and how often it was reflected.
 * lf_effect_manager_assign_bundle() instances it on a target as an
 * #LfLiveBundle.
 */

/**
 * lf_effect_bundle_new:
 * @settings: the settings (referenced)
 * @caster: (nullable): the caster
 *
 * Returns: (transfer full): a new bundle
 */
LfEffectBundle *
lf_effect_bundle_new(
	LfEffectBundleSettings *settings,
	LfEntity               *caster
);

/**
 * lf_effect_bundle_get_settings:
 * @self: an #LfEffectBundle
 *
 * Returns: (transfer none): the settings
 */
LfEffectBundleSettings *
lf_effect_bundle_get_settings(LfEffectBundle *self);

/**
 * lf_effect_bundle_get_caster:
 * @self: an #LfEffectBundle
 *
 * Returns: (transfer none) (nullable): the caster (weak)
 */
LfEntity *
lf_effect_bundle_get_caster(LfEffectBundle *self);

/**
 * lf_effect_bundle_set_caster:
 * @self: an #LfEffectBundle
 * @caster: (nullable): the caster
 */
void
lf_effect_bundle_set_caster(
	LfEffectBundle *self,
	LfEntity       *caster
);

/**
 * lf_effect_bundle_get_from_equipped_item:
 * @self: an #LfEffectBundle
 *
 * Returns: (transfer none) (nullable): the equipped item of a held bundle
 */
LfItem *
lf_effect_bundle_get_from_equipped_item(LfEffectBundle *self);

/**
 * lf_effect_bundle_set_from_equipped_item:
 * @self: an #LfEffectBundle
 * @item: (nullable): the item (referenced)
 */
void
lf_effect_bundle_set_from_equipped_item(
	LfEffectBundle *self,
	LfItem         *item
);

/**
 * lf_effect_bundle_get_cast_by_item:
 * @self: an #LfEffectBundle
 *
 * Returns: (transfer none) (nullable): the item that cast the bundle
 */
LfItem *
lf_effect_bundle_get_cast_by_item(LfEffectBundle *self);

/**
 * lf_effect_bundle_set_cast_by_item:
 * @self: an #LfEffectBundle
 * @item: (nullable): the item (referenced)
 */
void
lf_effect_bundle_set_cast_by_item(
	LfEffectBundle *self,
	LfItem         *item
);

/**
 * lf_effect_bundle_get_reflected_count:
 * @self: an #LfEffectBundle
 *
 * Returns: how often a target reflected it
 */
gint
lf_effect_bundle_get_reflected_count(LfEffectBundle *self);

/**
 * lf_effect_bundle_increment_reflected_count:
 * @self: an #LfEffectBundle
 */
void
lf_effect_bundle_increment_reflected_count(LfEffectBundle *self);

/* ------------------------------------------------------------------ */
/* a bundle on an entity                                               */

#define LF_TYPE_LIVE_BUNDLE (lf_live_bundle_get_type())

G_DECLARE_FINAL_TYPE(LfLiveBundle, lf_live_bundle, LF, LIVE_BUNDLE, GObject)

/**
 * LfLiveBundle:
 *
 * A bundle instanced on an entity (DFU `LiveEffectBundle`): copies of
 * the settings' version, type, target, element, runtime flags, name and
 * icon, the caster (weak, with its kind and load id for saves), the
 * items it came from, and the live #LfEffect instances it owns.
 */

/**
 * lf_live_bundle_new:
 * @settings: the source settings (values copied)
 * @caster: (nullable): the caster
 *
 * Returns: (transfer full): a bundle without effects
 */
LfLiveBundle *
lf_live_bundle_new(
	const LfEffectBundleSettings *settings,
	LfEntity                     *caster
);

/**
 * lf_live_bundle_get_bundle_type:
 * @self: an #LfLiveBundle
 *
 * Returns: the bundle type
 */
LfBundleType
lf_live_bundle_get_bundle_type(LfLiveBundle *self);

/**
 * lf_live_bundle_get_target:
 * @self: an #LfLiveBundle
 *
 * Returns: the target type it was cast with
 */
LfEffectTarget
lf_live_bundle_get_target(LfLiveBundle *self);

/**
 * lf_live_bundle_get_element:
 * @self: an #LfLiveBundle
 *
 * Returns: the element
 */
LfEffectElement
lf_live_bundle_get_element(LfLiveBundle *self);

/**
 * lf_live_bundle_get_runtime_flags:
 * @self: an #LfLiveBundle
 *
 * Returns: the runtime flags
 */
guint
lf_live_bundle_get_runtime_flags(LfLiveBundle *self);

/**
 * lf_live_bundle_get_name:
 * @self: an #LfLiveBundle
 *
 * Returns: (transfer none): the name ("" without one)
 */
const gchar *
lf_live_bundle_get_name(LfLiveBundle *self);

/**
 * lf_live_bundle_get_icon_index:
 * @self: an #LfLiveBundle
 *
 * Returns: the classic icon index
 */
gint
lf_live_bundle_get_icon_index(LfLiveBundle *self);

/**
 * lf_live_bundle_get_caster:
 * @self: an #LfLiveBundle
 *
 * Returns: (transfer none) (nullable): the caster (weak)
 */
LfEntity *
lf_live_bundle_get_caster(LfLiveBundle *self);

/**
 * lf_live_bundle_get_caster_load_id:
 * @self: an #LfLiveBundle
 *
 * Returns: the caster's load id at assignment, 0 for none
 */
guint64
lf_live_bundle_get_caster_load_id(LfLiveBundle *self);

/**
 * lf_live_bundle_get_from_equipped_item:
 * @self: an #LfLiveBundle
 *
 * Returns: (transfer none) (nullable): the equipped item of a held bundle
 */
LfItem *
lf_live_bundle_get_from_equipped_item(LfLiveBundle *self);

/**
 * lf_live_bundle_set_from_equipped_item:
 * @self: an #LfLiveBundle
 * @item: (nullable): the item (referenced)
 */
void
lf_live_bundle_set_from_equipped_item(
	LfLiveBundle *self,
	LfItem       *item
);

/**
 * lf_live_bundle_get_cast_by_item:
 * @self: an #LfLiveBundle
 *
 * Returns: (transfer none) (nullable): the item that cast it
 */
LfItem *
lf_live_bundle_get_cast_by_item(LfLiveBundle *self);

/**
 * lf_live_bundle_set_cast_by_item:
 * @self: an #LfLiveBundle
 * @item: (nullable): the item (referenced)
 */
void
lf_live_bundle_set_cast_by_item(
	LfLiveBundle *self,
	LfItem       *item
);

/**
 * lf_live_bundle_get_effect_count:
 * @self: an #LfLiveBundle
 *
 * Returns: number of live effects
 */
guint
lf_live_bundle_get_effect_count(LfLiveBundle *self);

/**
 * lf_live_bundle_get_effect:
 * @self: an #LfLiveBundle
 * @index: an effect index
 *
 * Returns: (transfer none) (nullable): the effect
 */
LfEffect *
lf_live_bundle_get_effect(
	LfLiveBundle *self,
	guint         index
);

/**
 * lf_live_bundle_add_effect:
 * @self: an #LfLiveBundle
 * @effect: (transfer none): the effect (referenced; its bundle is set)
 */
void
lf_live_bundle_add_effect(
	LfLiveBundle *self,
	LfEffect     *effect
);

/**
 * lf_live_bundle_find_effect:
 * @self: an #LfLiveBundle
 * @key: an effect key
 *
 * Returns: (transfer none) (nullable): the first effect with @key
 */
LfEffect *
lf_live_bundle_find_effect(
	LfLiveBundle *self,
	const gchar  *key
);

G_END_DECLS

#endif /* LF_EFFECT_BUNDLE_H */

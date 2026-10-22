/*
 * lf-effect-registry.h - effect templates, classic keys, standard spells
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0), implemented by the contract.  Ported from Daggerfall
 * Unity's EntityEffectBroker.cs (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).  See docs/magic/effects.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_EFFECT_REGISTRY_H
#define LF_EFFECT_REGISTRY_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-spells-std.h"
#include "magic/lf-effect-types.h"
#include "magic/lf-effect-bundle.h"

G_BEGIN_DECLS

#define LF_TYPE_EFFECT_REGISTRY (lf_effect_registry_get_type())

G_DECLARE_FINAL_TYPE(LfEffectRegistry, lf_effect_registry, LF, EFFECT_REGISTRY, GObject)

/**
 * LfEffectRegistry:
 *
 * Every known effect (DFU `EntityEffectBroker`): one template instance
 * per key (multi-variant types register one template per variant),
 * the classic effect mapping (lf_magic_make_classic_key() -> key, filled
 * from the templates' classic keys), the potion recipe index, and the
 * standard spells of the user's SPELLS.STD with their conversion to
 * #LfEffectBundleSettings.
 *
 * Built-in effects come from lf_effects_register_builtin() (the ten
 * school files of src/magic/effects/); native mods register GObject
 * types, scripts register #LfScriptedEffect templates; registrations
 * carry an owner (a mod id) so unloading a mod removes its effects.
 */

/**
 * lf_effect_registry_new:
 *
 * Returns: (transfer full): an empty registry
 */
LfEffectRegistry *
lf_effect_registry_new(void);

/**
 * lf_effect_registry_new_builtin:
 *
 * Returns: (transfer full): a registry with every built-in effect
 *   (lf_effects_register_builtin())
 */
LfEffectRegistry *
lf_effect_registry_new_builtin(void);

/**
 * lf_effect_registry_get_default:
 *
 * The process-wide built-in registry, created on first use, used by
 * effect managers without a session (unit tests, tools).  Sessions use
 * their own (lf_magic_get_registry()).
 *
 * Returns: (transfer none): the default registry
 */
LfEffectRegistry *
lf_effect_registry_get_default(void);

/**
 * lf_effect_registry_register_type:
 * @self: an #LfEffectRegistry
 * @type: an #LfEffect subtype
 * @owner: (nullable): who registers ("builtin", a mod id)
 * @allow_replacement: replace templates with the same key
 * @error: return location for a #GError
 *
 * DFU `RegisterEffectTemplate`: instantiates @type; each of its variants
 * (lf_effect_set_current_variant()) is stored under its key, its classic
 * key mapped (the first spell-family mapping of a classic key wins; a
 * duplicate is warned about) and its potion recipes indexed.
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED for a type that is not an
 *   instantiable #LfEffect, an empty key, or (without
 *   @allow_replacement) a key that exists
 */
gboolean
lf_effect_registry_register_type(
	LfEffectRegistry  *self,
	GType              type,
	const gchar       *owner,
	gboolean           allow_replacement,
	GError           **error
);

/**
 * lf_effect_registry_register_scripted:
 * @self: an #LfEffectRegistry
 * @props: the effect's properties (copied; key required)
 * @owner: (nullable): the registering mod
 * @allow_replacement: replace a template with the same key
 * @error: return location for a #GError
 *
 * Registers an #LfScriptedEffect template (lf.magic.register_effect()).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_effect_registry_register_scripted(
	LfEffectRegistry          *self,
	const LfEffectProperties  *props,
	const gchar               *owner,
	gboolean                   allow_replacement,
	GError                   **error
);

/**
 * lf_effect_registry_unregister:
 * @self: an #LfEffectRegistry
 * @key: an effect key
 *
 * Removes the template, its classic mapping and its recipes.
 *
 * Returns: %TRUE when it existed
 */
gboolean
lf_effect_registry_unregister(
	LfEffectRegistry *self,
	const gchar      *key
);

/**
 * lf_effect_registry_unregister_owner:
 * @self: an #LfEffectRegistry
 * @owner: an owner
 *
 * Returns: the number of templates removed
 */
guint
lf_effect_registry_unregister_owner(
	LfEffectRegistry *self,
	const gchar      *owner
);

/**
 * lf_effect_registry_get_count:
 * @self: an #LfEffectRegistry
 *
 * Returns: the number of templates
 */
guint
lf_effect_registry_get_count(LfEffectRegistry *self);

/**
 * lf_effect_registry_get_keys:
 * @self: an #LfEffectRegistry
 *
 * Returns: (transfer full): the keys, sorted
 */
GStrv
lf_effect_registry_get_keys(LfEffectRegistry *self);

/**
 * lf_effect_registry_has_key:
 * @self: an #LfEffectRegistry
 * @key: an effect key
 *
 * Returns: %TRUE when registered
 */
gboolean
lf_effect_registry_has_key(
	LfEffectRegistry *self,
	const gchar      *key
);

/**
 * lf_effect_registry_get_template:
 * @self: an #LfEffectRegistry
 * @key: an effect key
 *
 * Returns: (transfer none) (nullable): the template (never start it)
 */
LfEffect *
lf_effect_registry_get_template(
	LfEffectRegistry *self,
	const gchar      *key
);

/**
 * lf_effect_registry_get_template_by_classic_key:
 * @self: an #LfEffectRegistry
 * @classic_key: a lf_magic_make_classic_key() value
 *
 * Returns: (transfer none) (nullable): the template mapped to it
 */
LfEffect *
lf_effect_registry_get_template_by_classic_key(
	LfEffectRegistry *self,
	gint              classic_key
);

/**
 * lf_effect_registry_get_owner:
 * @self: an #LfEffectRegistry
 * @key: an effect key
 *
 * Returns: (transfer none) (nullable): who registered it
 */
const gchar *
lf_effect_registry_get_owner(
	LfEffectRegistry *self,
	const gchar      *key
);

/**
 * lf_effect_registry_instantiate:
 * @self: an #LfEffectRegistry
 * @key: an effect key
 * @settings: (nullable): the instance settings; %NULL keeps the
 *   template's
 *
 * DFU `InstantiateEffect`: a new instance of the template's type with
 * the template's variant (scripted effects copy the template's
 * properties).
 *
 * Returns: (transfer full) (nullable): the instance, %NULL for an
 *   unknown key
 */
LfEffect *
lf_effect_registry_instantiate(
	LfEffectRegistry       *self,
	const gchar            *key,
	const LfEffectSettings *settings
);

/**
 * lf_effect_registry_get_group_names:
 * @self: an #LfEffectRegistry
 * @stations: a mask of #LfMagicStation values; templates allowed at any
 *   of them count
 *
 * DFU `GetGroupNames`: distinct group names, sorted.
 *
 * Returns: (transfer full): the names
 */
GStrv
lf_effect_registry_get_group_names(
	LfEffectRegistry *self,
	guint             stations
);

/**
 * lf_effect_registry_get_templates_in_group:
 * @self: an #LfEffectRegistry
 * @group_name: a group name
 * @stations: a mask of #LfMagicStation values
 *
 * DFU `GetEffectTemplates(groupName)` (the spellmaker's subgroup list):
 * sorted by subgroup name.
 *
 * Returns: (transfer container) (element-type LfEffect): the templates
 */
GPtrArray *
lf_effect_registry_get_templates_in_group(
	LfEffectRegistry *self,
	const gchar      *group_name,
	guint             stations
);

/**
 * lf_effect_registry_get_enchantment_templates:
 * @self: an #LfEffectRegistry
 *
 * DFU `GetEnchantmentEffectTemplates`: templates allowed at the item
 * maker, sorted by key.
 *
 * Returns: (transfer container) (element-type LfEffect): the templates
 */
GPtrArray *
lf_effect_registry_get_enchantment_templates(LfEffectRegistry *self);

/* --- potion recipes --- */

/**
 * lf_effect_registry_add_recipe:
 * @self: an #LfEffectRegistry
 * @effect_key: the registered effect the recipe brews
 * @recipe: the recipe (copied; its effect key is set to @effect_key)
 * @error: return location for a #GError
 *
 * Indexes a recipe that is not declared by the effect itself (the
 * recipes table, lf_potion_register_recipes(); mods).
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND for an unknown effect,
 *   %LF_ERROR_FAILED for a recipe without ingredients or one whose
 *   ingredient set another recipe already uses
 */
gboolean
lf_effect_registry_add_recipe(
	LfEffectRegistry      *self,
	const gchar           *effect_key,
	const LfPotionRecipe  *recipe,
	GError               **error
);

/**
 * lf_effect_registry_get_recipe_keys:
 * @self: an #LfEffectRegistry
 *
 * Returns: (transfer full) (element-type gint): the recipe keys, sorted
 */
GArray *
lf_effect_registry_get_recipe_keys(LfEffectRegistry *self);

/**
 * lf_effect_registry_get_recipe:
 * @self: an #LfEffectRegistry
 * @recipe_key: lf_potion_recipe_get_key()
 *
 * Returns: (transfer none) (nullable): the recipe
 */
const LfPotionRecipe *
lf_effect_registry_get_recipe(
	LfEffectRegistry *self,
	gint              recipe_key
);

/**
 * lf_effect_registry_get_recipe_effect:
 * @self: an #LfEffectRegistry
 * @recipe_key: a recipe key
 *
 * DFU `GetPotionRecipeEffect`.
 *
 * Returns: (transfer none) (nullable): the template brewing it
 */
LfEffect *
lf_effect_registry_get_recipe_effect(
	LfEffectRegistry *self,
	gint              recipe_key
);

/* --- standard spells (SPELLS.STD) --- */

/**
 * lf_effect_registry_set_standard_spells:
 * @self: an #LfEffectRegistry
 * @spells: (nullable): the user's SPELLS.STD (referenced); %NULL forgets
 *
 * Rebuilds the id -> record map (DFU `RebuildClassicSpellsDict`; the
 * first of two records with one id wins).
 */
void
lf_effect_registry_set_standard_spells(
	LfEffectRegistry *self,
	LfSpellsStd      *spells
);

/**
 * lf_effect_registry_get_standard_spells:
 * @self: an #LfEffectRegistry
 *
 * Returns: (transfer none) (nullable): the spells
 */
LfSpellsStd *
lf_effect_registry_get_standard_spells(LfEffectRegistry *self);

/**
 * lf_effect_registry_add_spell_record:
 * @self: an #LfEffectRegistry
 * @record: a spell record (copied)
 *
 * A mod's spell record: it replaces the standard spell of its index or
 * joins them (ids past SPELLS.STD's, such as an enemy pack's 500 ..),
 * and stays on top when lf_effect_registry_set_standard_spells() loads
 * another SPELLS.STD.  Not offered for sale: the spell shops list
 * SPELLS.STD itself.
 */
void
lf_effect_registry_add_spell_record(
	LfEffectRegistry    *self,
	const LfSpellRecord *record
);

/**
 * lf_effect_registry_get_mod_spell_count:
 * @self: an #LfEffectRegistry
 *
 * Returns: the number of records added by lf_effect_registry_add_spell_record()
 */
guint
lf_effect_registry_get_mod_spell_count(LfEffectRegistry *self);

/**
 * lf_effect_registry_merge_spell_records:
 * @self: an #LfEffectRegistry
 * @json: a mod's `SpellRecords.json`: an array of Daggerfall Unity
 *   SpellRecordData objects (`index`, `spellName`, `element`,
 *   `rangeType`, `cost`, `icon`, `effects` of EffectRecordData: `type`,
 *   `subType`, `durationBase` .. `magnitudePerLevel`)
 * @length: its length, -1 for nul-terminated
 * @origin: (nullable): where it was read, for messages
 * @out_loaded: (out) (optional): records that can be cast
 * @out_skipped: (out) (optional): entries skipped (not an object, no
 *   index) or records nothing of which is implemented
 * @error: return location for a #GError
 *
 * Daggerfall Unity's `TextAssetReader.Merge(spells, "SpellRecords.json")`
 * at `RebuildClassicSpellsDict`: each entry is deserialized over the
 * record of its index (members not given stay) or becomes a new record,
 * added with lf_effect_registry_add_spell_record().  An effect slot no
 * template implements is logged and left out when the spell is cast; a
 * bad entry is logged and skipped.
 *
 * Returns: %FALSE with %LF_ERROR_INVALID_DATA (nothing merged) when the
 *   text is not a JSON array
 */
gboolean
lf_effect_registry_merge_spell_records(
	LfEffectRegistry  *self,
	const gchar       *json,
	gssize             length,
	const gchar       *origin,
	guint             *out_loaded,
	guint             *out_skipped,
	GError           **error
);

/**
 * lf_effect_registry_get_classic_spell:
 * @self: an #LfEffectRegistry
 * @spell_id: a SPELLS.STD spell id
 *
 * Returns: (transfer none) (nullable): the record
 */
const LfSpellRecord *
lf_effect_registry_get_classic_spell(
	LfEffectRegistry *self,
	gint              spell_id
);

/**
 * lf_effect_registry_get_template_for_record:
 * @self: an #LfEffectRegistry
 * @effect: a classic effect slot
 *
 * DFU `GetEffectTemplateFromClassicEffectRecordData`: subtype -1 is
 * looked up as 255.
 *
 * Returns: (transfer none) (nullable): the template, %NULL for an unused
 *   slot or an unimplemented effect
 */
LfEffect *
lf_effect_registry_get_template_for_record(
	LfEffectRegistry    *self,
	const LfSpellEffect *effect
);

/**
 * lf_effect_registry_record_to_settings:
 * @effect: a classic effect slot
 * @support_duration: copy the duration values
 * @support_chance: copy the chance values
 * @support_magnitude: copy the magnitude values
 * @settings: (out caller-allocates): the result
 *
 * DFU `ClassicEffectRecordToEffectSettings`: defaults, then the
 * supported components (per-level values of 0 become 1).
 */
void
lf_effect_registry_record_to_settings(
	const LfSpellEffect *effect,
	gboolean             support_duration,
	gboolean             support_chance,
	gboolean             support_magnitude,
	LfEffectSettings    *settings
);

/**
 * lf_effect_registry_record_to_entry:
 * @self: an #LfEffectRegistry
 * @effect: a classic effect slot
 *
 * DFU `ClassicEffectRecordToEffectEntry`.
 *
 * Returns: (transfer full) (nullable): the entry, %NULL when no template
 *   implements the slot
 */
LfEffectEntry *
lf_effect_registry_record_to_entry(
	LfEffectRegistry    *self,
	const LfSpellEffect *effect
);

/**
 * lf_effect_registry_spell_to_bundle_settings:
 * @self: an #LfEffectRegistry
 * @record: a SPELLS.STD record
 * @bundle_type: the bundle type to build (usually %LF_BUNDLE_TYPE_SPELL)
 * @error: return location for a #GError
 *
 * DFU `ClassicSpellRecordDataToEffectBundleSettings`: target and element
 * from the record (unknown numbers: %LF_ERROR_INVALID_DATA), name, icon
 * and standard spell index; every used slot an implemented effect maps to
 * becomes an entry (spell 10's first slot, classic data's Cure Paralysis
 * 3/2, is patched to Free Action 26/-1 as DFU does).
 *
 * Returns: (transfer full) (nullable): the settings, or %NULL with
 *   %LF_ERROR_NOT_FOUND when no slot is implemented
 */
LfEffectBundleSettings *
lf_effect_registry_spell_to_bundle_settings(
	LfEffectRegistry     *self,
	const LfSpellRecord  *record,
	LfBundleType          bundle_type,
	GError              **error
);

/**
 * lf_effect_registry_classic_spell_settings:
 * @self: an #LfEffectRegistry
 * @spell_id: a SPELLS.STD spell id
 * @error: return location for a #GError
 *
 * lf_effect_registry_get_classic_spell() then
 * lf_effect_registry_spell_to_bundle_settings() as a spell.
 *
 * Returns: (transfer full) (nullable): the settings; %LF_ERROR_NOT_FOUND
 *   for an unknown id
 */
LfEffectBundleSettings *
lf_effect_registry_classic_spell_settings(
	LfEffectRegistry  *self,
	gint               spell_id,
	GError           **error
);

/**
 * lf_effect_registry_all_effects_implemented:
 * @self: an #LfEffectRegistry
 * @record: a SPELLS.STD record
 *
 * DFU `AllEffectsImplemented` (which, despite its name, needs one).
 *
 * Returns: %TRUE when at least one used slot maps to a template
 */
gboolean
lf_effect_registry_all_effects_implemented(
	LfEffectRegistry    *self,
	const LfSpellRecord *record
);

G_END_DECLS

#endif /* LF_EFFECT_REGISTRY_H */

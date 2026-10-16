/*
 * lf-spellbook.h - the spells an entity knows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0), implemented by the contract.  Daggerfall Unity keeps
 * the list in DaggerfallEntity (spellbook, AddSpell, DeleteSpell,
 * GetSpells; MIT License, Copyright (C) 2009-2023 Daggerfall Workshop).
 * See docs/magic/effects.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SPELLBOOK_H
#define LF_SPELLBOOK_H

#include <glib-object.h>

#include "lf-types.h"
#include "magic/lf-effect-bundle.h"

G_BEGIN_DECLS

#define LF_TYPE_SPELLBOOK (lf_spellbook_get_type())

G_DECLARE_FINAL_TYPE(LfSpellbook, lf_spellbook, LF, SPELLBOOK, GObject)

/**
 * LfSpellbook:
 *
 * An ordered list of spells (#LfEffectBundleSettings), owned by every
 * #LfEntity (lf_entity_get_spellbook()): the player's spellbook window,
 * the spellmaker and guild spell sellers add to it; enemies cast from
 * theirs.  #LfSpellbook::changed fires after every change.
 */

/**
 * lf_spellbook_new:
 *
 * Returns: (transfer full): an empty spellbook
 */
LfSpellbook *
lf_spellbook_new(void);

/**
 * lf_spellbook_get_count:
 * @self: an #LfSpellbook
 *
 * Returns: the number of spells
 */
guint
lf_spellbook_get_count(LfSpellbook *self);

/**
 * lf_spellbook_get_spell:
 * @self: an #LfSpellbook
 * @index: a spell index
 *
 * Returns: (transfer none) (nullable): the spell
 */
LfEffectBundleSettings *
lf_spellbook_get_spell(
	LfSpellbook *self,
	guint        index
);

/**
 * lf_spellbook_add_spell:
 * @self: an #LfSpellbook
 * @spell: the spell (referenced)
 *
 * Appends @spell (DFU `AddSpell`).
 */
void
lf_spellbook_add_spell(
	LfSpellbook            *self,
	LfEffectBundleSettings *spell
);

/**
 * lf_spellbook_remove_spell:
 * @self: an #LfSpellbook
 * @index: a spell index
 *
 * Returns: %TRUE when @index existed
 */
gboolean
lf_spellbook_remove_spell(
	LfSpellbook *self,
	guint        index
);

/**
 * lf_spellbook_move_spell:
 * @self: an #LfSpellbook
 * @from: a spell index
 * @to: the new index (clamped)
 *
 * Reorders the list (the spellbook window's sorting).
 *
 * Returns: %TRUE when @from existed
 */
gboolean
lf_spellbook_move_spell(
	LfSpellbook *self,
	guint        from,
	guint        to
);

/**
 * lf_spellbook_find:
 * @self: an #LfSpellbook
 * @name: a spell name (case-insensitive)
 *
 * Returns: the index of the first spell named @name, -1 when absent
 */
gint
lf_spellbook_find(
	LfSpellbook *self,
	const gchar *name
);

/**
 * lf_spellbook_find_standard:
 * @self: an #LfSpellbook
 * @spell_id: a SPELLS.STD id
 *
 * Returns: the index of the first spell converted from @spell_id, -1
 */
gint
lf_spellbook_find_standard(
	LfSpellbook *self,
	gint         spell_id
);

/**
 * lf_spellbook_clear:
 * @self: an #LfSpellbook
 */
void
lf_spellbook_clear(LfSpellbook *self);

/**
 * lf_spellbook_save_state:
 * @self: an #LfSpellbook
 *
 * Returns: (transfer full): an `aa{sv}` of
 *   lf_effect_bundle_settings_save_state()
 */
GVariant *
lf_spellbook_save_state(LfSpellbook *self);

/**
 * lf_spellbook_restore_state:
 * @self: an #LfSpellbook
 * @state: an array from lf_spellbook_save_state()
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA leaves @self unchanged
 */
gboolean
lf_spellbook_restore_state(
	LfSpellbook  *self,
	GVariant     *state,
	GError      **error
);

G_END_DECLS

#endif /* LF_SPELLBOOK_H */

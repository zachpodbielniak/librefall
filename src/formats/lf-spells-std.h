/*
 * lf-spells-std.h - Daggerfall SPELLS.STD standard spell list reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SPELLS_STD_H
#define LF_SPELLS_STD_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_SPELLS_STD_RECORD_SIZE:
 *
 * Bytes of one SPELLS.STD record.
 */
#define LF_SPELLS_STD_RECORD_SIZE (89)

/**
 * LF_SPELL_EFFECT_COUNT:
 *
 * Effect slots of a classic spell.
 */
#define LF_SPELL_EFFECT_COUNT (3)

/**
 * LfSpellEffect:
 * @type: effect type, -1 for an unused slot
 * @subtype: effect subtype, -1 for none
 * @duration_base: duration base
 * @duration_mod: duration modifier
 * @duration_per_level: duration levels per step
 * @chance_base: chance base
 * @chance_mod: chance modifier
 * @chance_per_level: chance levels per step
 * @magnitude_base_low: magnitude base, low end
 * @magnitude_base_high: magnitude base, high end
 * @magnitude_level_base: per-level magnitude, low end
 * @magnitude_level_high: per-level magnitude, high end
 * @magnitude_per_level: magnitude levels per step
 *
 * One effect slot of a classic spell (DFU's EffectRecordData without
 * the text indices, which are not stored in the file).
 */
typedef struct {
	gint  type;
	gint  subtype;
	guint duration_base;
	guint duration_mod;
	guint duration_per_level;
	guint chance_base;
	guint chance_mod;
	guint chance_per_level;
	guint magnitude_base_low;
	guint magnitude_base_high;
	guint magnitude_level_base;
	guint magnitude_level_high;
	guint magnitude_per_level;
} LfSpellEffect;

#define LF_TYPE_SPELL_RECORD (lf_spell_record_get_type())

/**
 * LfSpellRecord:
 * @effects: the three effect slots
 * @element: element (0 fire, 1 cold, 2 poison, 3 shock, 4 magic)
 * @range_type: target type (caster, touch, single at range, ...)
 * @cost: spell point cost
 * @name: the spell name
 * @icon: spell icon index
 * @index: the spell's id (referenced by MAGIC.DEF enchantments)
 *
 * One SPELLS.STD record (DFU's SpellRecordData).  A boxed type.
 */
typedef struct {
	LfSpellEffect  effects[LF_SPELL_EFFECT_COUNT];
	guint          element;
	guint          range_type;
	guint          cost;
	gchar         *name;
	guint          icon;
	guint          index;
} LfSpellRecord;

GType
lf_spell_record_get_type(void) G_GNUC_CONST;

/**
 * lf_spell_record_copy:
 * @record: an #LfSpellRecord
 *
 * Returns: (transfer full): a deep copy
 */
LfSpellRecord *
lf_spell_record_copy(const LfSpellRecord *record);

/**
 * lf_spell_record_free:
 * @record: (nullable): an #LfSpellRecord
 */
void
lf_spell_record_free(LfSpellRecord *record);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSpellRecord, lf_spell_record_free)

/**
 * lf_spell_record_get_effect:
 * @record: an #LfSpellRecord
 * @slot: 0 to %LF_SPELL_EFFECT_COUNT - 1
 *
 * Returns: (transfer none) (nullable): the effect slot, %NULL when out
 *   of range
 */
const LfSpellEffect *
lf_spell_record_get_effect(
	const LfSpellRecord *record,
	guint                slot
);

/**
 * lf_spell_record_has_effects:
 * @record: an #LfSpellRecord
 *
 * Returns: %TRUE when at least one slot has a type (DFU rejects a
 *   record without any)
 */
gboolean
lf_spell_record_has_effects(const LfSpellRecord *record);

#define LF_TYPE_SPELLS_STD (lf_spells_std_get_type())

G_DECLARE_FINAL_TYPE(LfSpellsStd, lf_spells_std, LF, SPELLS_STD, GObject)

/**
 * LfSpellsStd:
 *
 * SPELLS.STD: the standard spells sold by guilds, as fixed 89-byte
 * records.  Not every release ships the file (see lf_spells_std_find()).
 *
 * Ported from Daggerfall Unity's DaggerfallSpellReader (MIT).
 */

/**
 * lf_spells_std_find:
 * @arena2: the ARENA2 directory
 *
 * Probes, case-insensitively, @arena2/SPELLS.STD and then the parent
 * (DAGGER) directory.
 *
 * Returns: (transfer full) (nullable): the path, or %NULL when absent
 */
gchar *
lf_spells_std_find(const gchar *arena2);

/**
 * lf_spells_std_new_from_bytes:
 * @bytes: the file contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the spells, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the size is not a whole number of
 *   records
 */
LfSpellsStd *
lf_spells_std_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_spells_std_new_from_file:
 * @path: path to SPELLS.STD
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the spells, or %NULL
 */
LfSpellsStd *
lf_spells_std_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_spells_std_get_count:
 * @self: an #LfSpellsStd
 *
 * Returns: the number of records
 */
guint
lf_spells_std_get_count(LfSpellsStd *self);

/**
 * lf_spells_std_get_record:
 * @self: an #LfSpellsStd
 * @index: a record position in the file
 *
 * Returns: (transfer none) (nullable): the record, %NULL when out of
 *   range
 */
const LfSpellRecord *
lf_spells_std_get_record(
	LfSpellsStd *self,
	guint        index
);

/**
 * lf_spells_std_lookup:
 * @self: an #LfSpellsStd
 * @spell_index: a spell id (#LfSpellRecord.index)
 *
 * Returns: (transfer none) (nullable): the first record with that id
 */
const LfSpellRecord *
lf_spells_std_lookup(
	LfSpellsStd *self,
	guint        spell_index
);

G_END_DECLS

#endif /* LF_SPELLS_STD_H */

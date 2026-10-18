/*
 * lf-mw-body.h - assembling a Morrowind body: Daggerfall races to
 * Morrowind races, the race's skin parts from BODY records, worn armour
 * and clothing over them, and where each slot attaches on the skeleton
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_BODY_H
#define LF_MW_BODY_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "mw/lf-mw-records.h"
#include "mw/lf-mw-catalog.h"

G_BEGIN_DECLS

/**
 * LF_MW_PART_SLOT_COUNT:
 * Number of #LfMwPartSlot values.
 */
#define LF_MW_PART_SLOT_COUNT (LF_MW_PART_SLOT_TAIL + 1)

/**
 * lf_mw_race_id_for_daggerfall:
 * @race: a Daggerfall race
 *
 * Breton, Redguard, Nord, Dark Elf, High Elf, Wood Elf, Khajiit and
 * Argonian map to the Morrowind races of the same name.
 *
 * Returns: (nullable): the Morrowind RACE id, %NULL for %LF_RACE_NONE
 */
const gchar *
lf_mw_race_id_for_daggerfall(LfRace race);

/**
 * lf_mw_part_slot_get_attach_node:
 * @slot: a slot
 *
 * The skeleton node a part of @slot hangs from ("Chest", "Left
 * Forearm", "Weapon Bone", ...): the same names in base_anim.nif and
 * base_anim.1st.nif.
 *
 * Returns: the node name
 */
const gchar *
lf_mw_part_slot_get_attach_node(LfMwPartSlot slot);

/**
 * lf_mw_part_slot_is_left:
 * @slot: a slot
 *
 * Morrowind stores one mesh for both sides; a left part is the right
 * one mirrored across its attach node's X axis.
 *
 * Returns: %TRUE for the left-side slots
 */
gboolean
lf_mw_part_slot_is_left(LfMwPartSlot slot);

/**
 * lf_mw_part_slot_is_first_person:
 * @slot: a slot
 *
 * Returns: %TRUE for the slots the first-person arms show (hands,
 *   wrists, forearms, upper arms, the shield and the weapon)
 */
gboolean
lf_mw_part_slot_is_first_person(LfMwPartSlot slot);

/**
 * lf_mw_body_part_index_get_slots:
 * @index: a BODY part
 * @out_slots: (out caller-allocates) (array fixed-size=2): the slots it fills
 *
 * Returns: 1 or 2 (paired parts fill the right and the left slot)
 */
guint
lf_mw_body_part_index_get_slots(
	LfMwBodyPartIndex  index,
	LfMwPartSlot      *out_slots
);

#define LF_TYPE_MW_BODY_PLAN (lf_mw_body_plan_get_type())

/**
 * LfMwBodyPlan:
 * Which mesh dresses each slot of a body: the race's skin parts, then
 * worn clothing over them, then armour over that.  Reference-counted
 * boxed type built by lf_mw_body_assemble().
 */
typedef struct _LfMwBodyPlan LfMwBodyPlan;

GType lf_mw_body_plan_get_type(void) G_GNUC_CONST;

/**
 * lf_mw_body_assemble:
 * @catalog: the records
 * @race_id: a Morrowind race id
 * @female: the female body (parts missing for women fall back to men's)
 * @first_person: only the first-person slots, with the ".1st" hands
 * @head: which head (index into the race's heads, wrapping)
 * @hair: which hair (index into the race's hair, wrapping)
 * @worn: (array zero-terminated=1) (nullable): ARMO or CLOT ids worn,
 *   in any order; unknown ids are skipped
 * @error: return location for a #GError
 *
 * Skin parts are the race's BODY records of kind skin, not vampire,
 * not ".1st" (unless @first_person, where ".1st" hands win).  Clothing
 * covers skin and armour covers clothing; within a kind the later item
 * wins.  A helmet hides the hair; beast races wear no boots or shoes.
 *
 * Returns: (transfer full) (nullable): the plan, or %NULL with
 *   %LF_ERROR_NOT_FOUND when the race has no skin parts at all
 */
LfMwBodyPlan *
lf_mw_body_assemble(
	LfMwCatalog        *catalog,
	const gchar        *race_id,
	gboolean            female,
	gboolean            first_person,
	guint               head,
	guint               hair,
	const gchar *const *worn,
	GError            **error
);

/**
 * lf_mw_body_plan_ref:
 * @self: an #LfMwBodyPlan
 * Returns: (transfer full): @self
 */
LfMwBodyPlan *
lf_mw_body_plan_ref(LfMwBodyPlan *self);

/**
 * lf_mw_body_plan_unref:
 * @self: an #LfMwBodyPlan
 */
void
lf_mw_body_plan_unref(LfMwBodyPlan *self);

/**
 * lf_mw_body_plan_get_race:
 * @self: an #LfMwBodyPlan
 * Returns: (transfer none): the Morrowind race id
 */
const gchar *
lf_mw_body_plan_get_race(LfMwBodyPlan *self);

/**
 * lf_mw_body_plan_is_female:
 * @self: an #LfMwBodyPlan
 * Returns: %TRUE for a female body
 */
gboolean
lf_mw_body_plan_is_female(LfMwBodyPlan *self);

/**
 * lf_mw_body_plan_is_first_person:
 * @self: an #LfMwBodyPlan
 * Returns: %TRUE for first-person arms
 */
gboolean
lf_mw_body_plan_is_first_person(LfMwBodyPlan *self);

/**
 * lf_mw_body_plan_get_model:
 * @self: an #LfMwBodyPlan
 * @slot: a slot
 * Returns: (transfer none) (nullable): the NIF under meshes/ dressing
 *   @slot, or %NULL when it is bare
 */
const gchar *
lf_mw_body_plan_get_model(
	LfMwBodyPlan *self,
	LfMwPartSlot  slot
);

/**
 * lf_mw_body_plan_get_body_id:
 * @self: an #LfMwBodyPlan
 * @slot: a slot
 * Returns: (transfer none) (nullable): the BODY id dressing @slot
 */
const gchar *
lf_mw_body_plan_get_body_id(
	LfMwBodyPlan *self,
	LfMwPartSlot  slot
);

/**
 * lf_mw_body_plan_get_kind:
 * @self: an #LfMwBodyPlan
 * @slot: a slot
 * Returns: skin, clothing or armour (skin for a bare slot)
 */
LfMwBodyPartKind
lf_mw_body_plan_get_kind(
	LfMwBodyPlan *self,
	LfMwPartSlot  slot
);

/**
 * lf_mw_body_plan_get_item:
 * @self: an #LfMwBodyPlan
 * @slot: a slot
 * Returns: (transfer none) (nullable): the ARMO or CLOT id dressing
 *   @slot, %NULL for skin or a bare slot
 */
const gchar *
lf_mw_body_plan_get_item(
	LfMwBodyPlan *self,
	LfMwPartSlot  slot
);

/**
 * lf_mw_body_plan_count_parts:
 * @self: an #LfMwBodyPlan
 * Returns: the dressed slots
 */
guint
lf_mw_body_plan_count_parts(LfMwBodyPlan *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMwBodyPlan, lf_mw_body_plan_unref)

G_END_DECLS

#endif /* LF_MW_BODY_H */

/*
 * lf-mastery.h - skills past 100, master perks, the leveling choice,
 * arcane specialisations and signature spells of a session's player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.4 (docs/entity/mastery.org).  #LfMastery is object data
 * of the session (lf_mastery_attach()): it applies the
 * `progression.*` options to the session's #LfProgression (the softcap,
 * the character's leveling mode), works the master perks, the
 * specialisation and the signature spell through formula hooks
 * (docs/rules/formula-hooks.org) and keeps the character's choices in
 * the save section "mastery".  Everything is off by default: a plain run
 * is Daggerfall's.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MASTERY_H
#define LF_MASTERY_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "mastery/lf-mastery-rules.h"
#include "magic/lf-effect-bundle.h"

G_BEGIN_DECLS

/**
 * LF_MASTERY_SAVE_SECTION:
 *
 * The save section of the character's progression choices (version 1):
 * the leveling mode and its allowances, the specialisation and its
 * perks, the signature spell, the master perks announced.
 */
#define LF_MASTERY_SAVE_SECTION "mastery"

#define LF_TYPE_MASTERY (lf_mastery_get_type())
G_DECLARE_FINAL_TYPE(LfMastery, lf_mastery, LF, MASTERY, GObject)

/**
 * lf_mastery_attach:
 * @session: a session
 *
 * Creates the session's #LfMastery once (later calls return it),
 * connects its hooks, follows the `progression.*` options and registers
 * the save section %LF_MASTERY_SAVE_SECTION.
 *
 * Returns: (transfer none): the session's mastery
 */
LfMastery *
lf_mastery_attach(LfSession *session);

/**
 * lf_mastery_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's mastery
 */
LfMastery *
lf_mastery_get_for_session(LfSession *session);

/**
 * lf_mastery_reset:
 * @self: an #LfMastery
 *
 * A new character's state: the leveling mode of `progression.leveling`,
 * no specialisation, perks, signature spell or announced masteries.
 */
void
lf_mastery_reset(LfMastery *self);

/* --- leveling --- */

/**
 * lf_mastery_get_leveling:
 * @self: an #LfMastery
 *
 * Returns: the character's leveling mode
 */
LfLevelingMode
lf_mastery_get_leveling(LfMastery *self);

/**
 * lf_mastery_set_leveling:
 * @self: an #LfMastery
 * @mode: the leveling mode
 *
 * Sets the character's mode (character creation; scripts) and applies
 * it to the session's #LfProgression.
 */
void
lf_mastery_set_leveling(
	LfMastery      *self,
	LfLevelingMode  mode
);

/* --- master perks --- */

/**
 * lf_mastery_is_master:
 * @self: an #LfMastery
 * @skill: a skill
 *
 * Returns: %TRUE when `progression.master-perks` is on and the player's
 *   permanent @skill is 100 or more (its master perk works when it has
 *   one, lf_master_perk_get_kind())
 */
gboolean
lf_mastery_is_master(
	LfMastery *self,
	LfSkill    skill
);

/**
 * lf_mastery_get_master_count:
 * @self: an #LfMastery
 *
 * Returns: the skills whose master perk works now
 */
guint
lf_mastery_get_master_count(LfMastery *self);

/* --- specialisations --- */

/**
 * lf_mastery_get_specialisation:
 * @self: an #LfMastery
 *
 * Returns: the character's specialisation (none without
 *   `progression.specialisations`)
 */
LfSpecialisation
lf_mastery_get_specialisation(LfMastery *self);

/**
 * lf_mastery_specialise:
 * @self: an #LfMastery
 * @specialisation: a school (not none)
 * @error: return location for a #GError
 *
 * Chooses the character's specialisation, once (character creation, or
 * later while there is none).  Refused without
 * `progression.specialisations` (%LF_ERROR_UNSUPPORTED) and when one is
 * chosen already (%LF_ERROR_NOT_ALLOWED).
 *
 * Returns: %TRUE when chosen
 */
gboolean
lf_mastery_specialise(
	LfMastery         *self,
	LfSpecialisation   specialisation,
	GError           **error
);

/**
 * lf_mastery_get_perk_points:
 * @self: an #LfMastery
 *
 * Returns: the perk points the specialisation earned
 *   (lf_arcane_perk_points_for_skill() of its school's permanent skill),
 *   0 without one
 */
gint
lf_mastery_get_perk_points(LfMastery *self);

/**
 * lf_mastery_get_perk_points_spent:
 * @self: an #LfMastery
 *
 * Returns: the perk points spent in the tree
 */
gint
lf_mastery_get_perk_points_spent(LfMastery *self);

/**
 * lf_mastery_get_perk_rank:
 * @self: an #LfMastery
 * @perk: a perk
 *
 * Returns: its rank (0 not taken)
 */
gint
lf_mastery_get_perk_rank(
	LfMastery    *self,
	LfArcanePerk  perk
);

/**
 * lf_mastery_buy_perk:
 * @self: an #LfMastery
 * @perk: a perk
 * @error: return location for a #GError
 *
 * Spends a perk point on @perk's next rank.  Refused without a
 * specialisation, without a free point, at the perk's top rank, or
 * before enough points are spent for it
 * (lf_arcane_perk_get_required_spent()); %LF_ERROR_NOT_ALLOWED.
 *
 * Returns: %TRUE when bought
 */
gboolean
lf_mastery_buy_perk(
	LfMastery     *self,
	LfArcanePerk   perk,
	GError       **error
);

/* --- signature spells --- */

/**
 * lf_mastery_get_signature:
 * @self: an #LfMastery
 *
 * Returns: (nullable): the signature spell's name, %NULL for none
 */
const gchar *
lf_mastery_get_signature(LfMastery *self);

/**
 * lf_mastery_set_signature:
 * @self: an #LfMastery
 * @name: (nullable): a spell of the player's spellbook, %NULL to give
 *   the signature up
 * @error: return location for a #GError
 *
 * Makes @name the character's signature spell, starting at level 1
 * (another spell's growth is lost).  Refused without
 * `progression.signature-spells` (%LF_ERROR_UNSUPPORTED) or when the
 * spellbook has no spell of that name (%LF_ERROR_NOT_FOUND).
 *
 * Returns: %TRUE when set
 */
gboolean
lf_mastery_set_signature(
	LfMastery    *self,
	const gchar  *name,
	GError      **error
);

/**
 * lf_mastery_get_signature_level:
 * @self: an #LfMastery
 *
 * Returns: the signature spell's level (1 .. %LF_SIGNATURE_MAX_LEVEL),
 *   0 without one
 */
gint
lf_mastery_get_signature_level(LfMastery *self);

/**
 * lf_mastery_get_signature_casts:
 * @self: an #LfMastery
 *
 * Returns: casts counted towards the next signature level
 */
gint
lf_mastery_get_signature_casts(LfMastery *self);

/**
 * lf_mastery_note_cast:
 * @self: an #LfMastery
 * @settings: a spell the player just cast (paid)
 *
 * Counts a cast of the signature spell (the effect manager calls it
 * after the cost is paid); every lf_signature_casts_for_level() casts
 * the spell grows a level and #LfMastery::signature-level is emitted.
 *
 * Returns: %TRUE when the spell grew a level
 */
gboolean
lf_mastery_note_cast(
	LfMastery                    *self,
	const LfEffectBundleSettings *settings
);

/**
 * lf_mastery_decorate_spell:
 * @self: an #LfMastery
 * @settings: a spell the player readies
 *
 * From %LF_SIGNATURE_RIDER_LEVEL the signature spell carries an extra
 * effect (a harmful spell drains the target's fatigue, any other
 * restores it), which costs nothing.
 *
 * Returns: (transfer full): @settings with its extra effect, or a new
 *   reference to @settings unchanged
 */
LfEffectBundleSettings *
lf_mastery_decorate_spell(
	LfMastery              *self,
	LfEffectBundleSettings *settings
);

/**
 * lf_mastery_get_best_title:
 * @self: an #LfMastery
 * @out_skill: (out) (optional): the skill the title is for
 *
 * The softcap title (Expert, Master, Grandmaster, Legend) of the
 * player's highest skill past 100, for the places that name the
 * character outside the skills tracker (the character sheet's class
 * line).
 *
 * Returns: (transfer none) (nullable): the title; %NULL with
 *   `progression.softcap` off or no skill past the first milestone
 */
const gchar *
lf_mastery_get_best_title(
	LfMastery *self,
	LfSkill   *out_skill
);

/**
 * lf_mastery_real_use_level:
 * @skill_value: a skill's permanent value
 *
 * The real-use law (`progression.real-use`, after Daggerfall Online's
 * law of skills past 100, re-derived): the level of the foe a fight must
 * be against for a fighting skill of this value to learn from it, 4 at
 * 100 and a point more for every 5 above.
 *
 * Returns: the foe level
 */
gint
lf_mastery_real_use_level(gint skill_value);

/**
 * lf_mastery_get_best_base:
 * @self: an #LfMastery
 *
 * Returns: the highest permanent value among the player's skills (0
 *   without a player)
 */
gint
lf_mastery_get_best_base(LfMastery *self);

/**
 * lf_mastery_get_perk_bonus:
 * @self: an #LfMastery
 * @skill: a skill
 *
 * For the master perks no formula hook carries (healing, pickpocketing,
 * pacifying: the places that roll them ask): the amount of @skill's
 * master perk while `progression.master-perks` is on and the skill is
 * mastered, else 0.
 *
 * Returns: the perk's amount (percent or points, by its kind)
 */
gint
lf_mastery_get_perk_bonus(
	LfMastery *self,
	LfSkill    skill
);

/* --- the bonuses as the formula hooks apply them --- */

/**
 * lf_mastery_get_cost_reduction:
 * @self: an #LfMastery
 * @school: the school most of a spell's points come from
 * @share: that school's part of the points (0 .. 1)
 * @spell: (nullable): the spell's name
 *
 * Returns: percent the player's spell costs less: the master perk of
 *   @school, the specialisation (10, economy, archmage) scaled by
 *   @share, the signature spell's level; at most
 *   %LF_MASTERY_MAX_COST_REDUCTION
 */
gint
lf_mastery_get_cost_reduction(
	LfMastery   *self,
	LfSkill      school,
	gdouble      share,
	const gchar *spell
);

/**
 * lf_mastery_get_magnitude_bonus:
 * @self: an #LfMastery
 * @school: an effect's school
 * @spell: (nullable): the spell's name
 *
 * Returns: percent the player's effect works stronger: the
 *   specialisation (10, potency, archmage) and the signature spell's
 *   level
 */
gint
lf_mastery_get_magnitude_bonus(
	LfMastery   *self,
	LfSkill      school,
	const gchar *spell
);

/**
 * lf_mastery_describe:
 * @self: an #LfMastery
 *
 * Returns: (transfer full): a few lines about the character's path (the
 *   character windows, `lf.progression.describe()`)
 */
gchar *
lf_mastery_describe(LfMastery *self);

/* --- save state --- */

/**
 * lf_mastery_save_state:
 * @self: an #LfMastery
 *
 * Returns: (transfer full): the section's state (`a{sv}`: "version" (u,
 *   1), "leveling" (s), "allowance" (ai, 8), "specialisation" (s),
 *   "perks" (ai, per #LfArcanePerk), "signature" (s, "" none),
 *   "signature-level" (i), "signature-casts" (i), "announced" (as, the
 *   skills whose mastery was announced))
 */
GVariant *
lf_mastery_save_state(LfMastery *self);

/**
 * lf_mastery_restore_state:
 * @self: an #LfMastery
 * @state: a state lf_mastery_save_state() wrote
 * @error: return location for a #GError
 *
 * Validates everything before changing anything, then applies the mode
 * and allowances to the session's #LfProgression.
 *
 * Returns: %TRUE when restored
 */
gboolean
lf_mastery_restore_state(
	LfMastery  *self,
	GVariant   *state,
	GError    **error
);

/**
 * LfMastery::master-perk:
 * @mastery: the #LfMastery
 * @skill: the #LfSkill that reached 100
 *
 * A skill with a master perk reached 100 (once per skill and
 * character, with `progression.master-perks`); the session posts its
 * message.
 */

/**
 * LfMastery::signature-level:
 * @mastery: the #LfMastery
 * @level: the signature spell's new level
 */

G_END_DECLS

#endif /* LF_MASTERY_H */

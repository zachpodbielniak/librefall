/*
 * lf-mastery-rules.h - the numbers of skills past 100, master perks, the
 * remastered leveling, arcane specialisations and signature spells
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.4 (docs/entity/mastery.org).  The value side of the
 * progression options, free of any session: the skill softcap's cost
 * ladder, effective values and milestones (ported from Daggerfall
 * Online's skillSoftcap.js, MIT; see docs/licenses.org), the master
 * perk of every skill that has one, the leveling modes (the remastered
 * mode re-derived from Oblivion Remastered's leveling: no code or text
 * of it), the arcane specialisations with their perk tree, and the
 * signature spell's growth.  #LfMastery (mastery/lf-mastery.h) applies
 * them to a session's player.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MASTERY_RULES_H
#define LF_MASTERY_RULES_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-class-file.h"

G_BEGIN_DECLS

/**
 * LF_SKILL_SOFT_CAP:
 *
 * Daggerfall's skill ceiling, and where the softcap's ladder starts.
 */
#define LF_SKILL_SOFT_CAP (100)

/**
 * LF_SKILL_HARD_CAP:
 *
 * The highest value a skill can reach with `progression.softcap`
 * (Daggerfall Online's hard cap).
 */
#define LF_SKILL_HARD_CAP (200)

/**
 * LF_REMASTERED_POINTS_PER_LEVEL:
 *
 * Skill points (in any skill) the remastered leveling counts per level.
 */
#define LF_REMASTERED_POINTS_PER_LEVEL (10)

/**
 * LF_REMASTERED_LEVEL_POINTS:
 *
 * Attribute points a remastered level up gives to spend by choice.
 */
#define LF_REMASTERED_LEVEL_POINTS (12)

/**
 * LF_REMASTERED_MAX_PER_ATTRIBUTE:
 *
 * The most of a remastered level's points one attribute may take.
 */
#define LF_REMASTERED_MAX_PER_ATTRIBUTE (5)

/**
 * LF_REMASTERED_GAINS_PER_BONUS:
 *
 * Skill points of the skills an attribute governs that earn it one
 * bonus point at the next remastered level up.
 */
#define LF_REMASTERED_GAINS_PER_BONUS (3)

/**
 * LF_REMASTERED_MAX_BONUS:
 *
 * The most bonus points one attribute earns in one remastered level.
 */
#define LF_REMASTERED_MAX_BONUS (3)

/**
 * LF_SIGNATURE_MAX_LEVEL:
 *
 * The highest level a signature spell grows to.
 */
#define LF_SIGNATURE_MAX_LEVEL (5)

/**
 * LF_SIGNATURE_RIDER_LEVEL:
 *
 * The signature level from which the spell carries an extra effect.
 */
#define LF_SIGNATURE_RIDER_LEVEL (4)

/**
 * LF_MASTERY_MAX_COST_REDUCTION:
 *
 * The most percent all progression bonuses together take off a spell's
 * cost.
 */
#define LF_MASTERY_MAX_COST_REDUCTION (60)

/**
 * LfLevelingMode:
 * @LF_LEVELING_MODE_CLASSIC: Daggerfall's leveling: the level follows the
 *   level-up skill sum, a level up rolls 4 .. 6 attribute points
 * @LF_LEVELING_MODE_REMASTERED: a level for every
 *   %LF_REMASTERED_POINTS_PER_LEVEL skill points gained in any skill;
 *   each attribute first takes a bonus point for every
 *   %LF_REMASTERED_GAINS_PER_BONUS points its skills gained (at most
 *   %LF_REMASTERED_MAX_BONUS), then %LF_REMASTERED_LEVEL_POINTS points
 *   are spent by choice, at most %LF_REMASTERED_MAX_PER_ATTRIBUTE each
 *
 * How a character levels, chosen at character creation.  The nicks
 * (`classic`, `remastered`) are saved, configured and used by scripts.
 */
typedef enum {
	LF_LEVELING_MODE_CLASSIC = 0,
	LF_LEVELING_MODE_REMASTERED
} LfLevelingMode;

GType lf_leveling_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LEVELING_MODE (lf_leveling_mode_get_type())

/**
 * LfSpecialisation:
 * @LF_SPECIALISATION_NONE: no specialisation
 * @LF_SPECIALISATION_DESTRUCTION: Destruction
 * @LF_SPECIALISATION_RESTORATION: Restoration
 * @LF_SPECIALISATION_ILLUSION: Illusion
 * @LF_SPECIALISATION_MYSTICISM: Mysticism
 * @LF_SPECIALISATION_ALTERATION: Alteration
 * @LF_SPECIALISATION_THAUMATURGY: Thaumaturgy
 *
 * An arcane specialisation: one school of magic whose spells cost less
 * and work stronger, with a perk tree of its own.  The nicks
 * (`destruction`, ...) are saved and used by scripts.
 */
typedef enum {
	LF_SPECIALISATION_NONE = 0,
	LF_SPECIALISATION_DESTRUCTION,
	LF_SPECIALISATION_RESTORATION,
	LF_SPECIALISATION_ILLUSION,
	LF_SPECIALISATION_MYSTICISM,
	LF_SPECIALISATION_ALTERATION,
	LF_SPECIALISATION_THAUMATURGY
} LfSpecialisation;

GType lf_specialisation_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SPECIALISATION (lf_specialisation_get_type())

/**
 * LfArcanePerk:
 * @LF_ARCANE_PERK_ECONOMY: the school's spells cost 5% less per rank
 *   (two ranks)
 * @LF_ARCANE_PERK_POTENCY: the school's spells work 5% stronger per
 *   rank (two ranks)
 * @LF_ARCANE_PERK_STUDIOUS: the school's skill counts every cast twice
 *   (one rank; needs two points spent)
 * @LF_ARCANE_PERK_ARCHMAGE: the school's spells cost 10% less and work
 *   10% stronger (one rank; needs four points spent)
 *
 * The specialisation's perk tree.  The nicks are saved and used by
 * scripts.
 */
typedef enum {
	LF_ARCANE_PERK_ECONOMY = 0,
	LF_ARCANE_PERK_POTENCY,
	LF_ARCANE_PERK_STUDIOUS,
	LF_ARCANE_PERK_ARCHMAGE
} LfArcanePerk;

GType lf_arcane_perk_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ARCANE_PERK (lf_arcane_perk_get_type())

/**
 * LF_ARCANE_PERK_COUNT:
 *
 * The number of #LfArcanePerk values.
 */
#define LF_ARCANE_PERK_COUNT (4)

/**
 * LfMasterPerkKind:
 * @LF_MASTER_PERK_KIND_NONE: the skill has no master perk
 * @LF_MASTER_PERK_KIND_WEAPON_DAMAGE: the player's hits with the skill's
 *   weapons do more damage (percent)
 * @LF_MASTER_PERK_KIND_TO_HIT: the player's attacks hit more often
 *   (points of the chance)
 * @LF_MASTER_PERK_KIND_DODGE: attacks on the player hit less often
 *   (points of the chance)
 * @LF_MASTER_PERK_KIND_LOCKPICK: locks open more often (points of the
 *   chance)
 * @LF_MASTER_PERK_KIND_PRICES: better prices in shops (percent)
 * @LF_MASTER_PERK_KIND_RUN_SPEED: faster running (percent)
 * @LF_MASTER_PERK_KIND_SWIM_SPEED: faster swimming (percent)
 * @LF_MASTER_PERK_KIND_FALL_DAMAGE: less damage from falls (percent)
 * @LF_MASTER_PERK_KIND_SPELL_COST: the school's spells cost less
 *   (percent)
 * @LF_MASTER_PERK_KIND_HEALING: bandages and healing potions heal more
 *   (percent, G9)
 * @LF_MASTER_PERK_KIND_CLIMB: climbing checks succeed more often
 *   (points of the chance, G9)
 * @LF_MASTER_PERK_KIND_SNEAK_SPEED: sneaking is faster (percent, G9)
 * @LF_MASTER_PERK_KIND_BACKSTAB: backstabs strike harder (percent, G9)
 * @LF_MASTER_PERK_KIND_PICKPOCKET: pockets and shelves are easier to
 *   rob (points of the chance, G9)
 * @LF_MASTER_PERK_KIND_PACIFY: a foe's language, or the right words for
 *   a vampire or a man, pacify it more often (points of the chance, G9)
 *
 * What a skill's master perk does once the skill reaches 100 (with
 * `progression.master-perks`).  Every perk works through a formula hook
 * (docs/rules/formula-hooks.org).
 */
typedef enum {
	LF_MASTER_PERK_KIND_NONE = 0,
	LF_MASTER_PERK_KIND_WEAPON_DAMAGE,
	LF_MASTER_PERK_KIND_TO_HIT,
	LF_MASTER_PERK_KIND_DODGE,
	LF_MASTER_PERK_KIND_LOCKPICK,
	LF_MASTER_PERK_KIND_PRICES,
	LF_MASTER_PERK_KIND_RUN_SPEED,
	LF_MASTER_PERK_KIND_SWIM_SPEED,
	LF_MASTER_PERK_KIND_FALL_DAMAGE,
	LF_MASTER_PERK_KIND_SPELL_COST,
	LF_MASTER_PERK_KIND_HEALING,
	LF_MASTER_PERK_KIND_CLIMB,
	LF_MASTER_PERK_KIND_SNEAK_SPEED,
	LF_MASTER_PERK_KIND_BACKSTAB,
	LF_MASTER_PERK_KIND_PICKPOCKET,
	LF_MASTER_PERK_KIND_PACIFY
} LfMasterPerkKind;

GType lf_master_perk_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MASTER_PERK_KIND (lf_master_perk_kind_get_type())

/* --- the softcap --- */

/**
 * lf_skill_softcap_cost_multiplier:
 * @value: a skill's permanent value
 *
 * The uses multiplier of raising a skill that stands at @value: 1 below
 * 100, then Daggerfall Online's ladder, 4 (100 .. 124), 8 (125 .. 149)
 * and 16 (150 .. 199).
 *
 * Returns: the multiplier, 0 at %LF_SKILL_HARD_CAP (nothing more to buy)
 */
gint
lf_skill_softcap_cost_multiplier(gint value);

/**
 * lf_skill_softcap_milestone_bonus:
 * @value: a skill's permanent value
 *
 * Returns: the effective points of every milestone reached (125: 2,
 *   150: 3, 175: 4, 200: 6)
 */
gint
lf_skill_softcap_milestone_bonus(gint value);

/**
 * lf_skill_softcap_effective:
 * @value: a skill's permanent value
 *
 * What the formulas read for a skill: @value up to 100; above it a
 * quarter point per point plus the milestones (200 reads 140).
 *
 * Returns: the effective value
 */
gint
lf_skill_softcap_effective(gint value);

/**
 * lf_skill_softcap_title:
 * @value: a skill's permanent value
 *
 * Returns: (nullable): the milestone's title the skill holds ("Expert"
 *   at 125, "Master" at 150, "Grandmaster" at 175, "Legend" at 200),
 *   %NULL below 125
 */
const gchar *
lf_skill_softcap_title(gint value);

/**
 * lf_skill_softcap_can_pass:
 * @career: (nullable): the character's career
 * @skill: a skill
 *
 * Only a career's skills (primary, major or minor) climb past 100;
 * miscellaneous skills stop there.
 *
 * Returns: %TRUE when @skill may pass 100
 */
gboolean
lf_skill_softcap_can_pass(
	LfCareer *career,
	LfSkill   skill
);

/**
 * lf_skill_get_governing_attribute:
 * @skill: a skill
 *
 * Daggerfall Unity's DaggerfallSkills.GetPrimaryStat.
 *
 * Returns: the attribute governing @skill
 */
LfAttribute
lf_skill_get_governing_attribute(LfSkill skill);

/* --- master perks --- */

/**
 * lf_master_perk_get_kind:
 * @skill: a skill
 *
 * Returns: what the skill's master perk does
 */
LfMasterPerkKind
lf_master_perk_get_kind(LfSkill skill);

/**
 * lf_master_perk_get_amount:
 * @skill: a skill
 *
 * Returns: the perk's size (percent or points, as its kind says), 0
 *   without a perk
 */
gint
lf_master_perk_get_amount(LfSkill skill);

/**
 * lf_master_perk_get_name:
 * @skill: a skill
 *
 * Returns: (nullable): the perk's name ("Blade Dancer"), %NULL without
 *   a perk
 */
const gchar *
lf_master_perk_get_name(LfSkill skill);

/**
 * lf_master_perk_describe:
 * @skill: a skill
 *
 * Returns: (transfer full) (nullable): one line about the perk, %NULL
 *   without a perk
 */
gchar *
lf_master_perk_describe(LfSkill skill);

/* --- leveling --- */

/**
 * lf_remastered_level_for_gains:
 * @gains: skill points gained since character creation
 *
 * Returns: the remastered level (1 + @gains / 10)
 */
gint
lf_remastered_level_for_gains(gint gains);

/**
 * lf_remastered_attribute_bonus:
 * @gains: points the attribute's skills gained since the last level
 *
 * Returns: the attribute's bonus points at the level up
 */
gint
lf_remastered_attribute_bonus(gint gains);

/* --- specialisations --- */

/**
 * lf_specialisation_get_skill:
 * @specialisation: a specialisation
 *
 * Returns: its school's skill, %LF_SKILL_NONE for none
 */
LfSkill
lf_specialisation_get_skill(LfSpecialisation specialisation);

/**
 * lf_specialisation_from_skill:
 * @skill: a skill
 *
 * Returns: the specialisation of a school's skill, none for others
 */
LfSpecialisation
lf_specialisation_from_skill(LfSkill skill);

/**
 * lf_arcane_perk_get_max_rank:
 * @perk: a perk
 *
 * Returns: its highest rank
 */
gint
lf_arcane_perk_get_max_rank(LfArcanePerk perk);

/**
 * lf_arcane_perk_get_required_spent:
 * @perk: a perk
 *
 * Returns: the points that must be spent in the tree before it opens
 */
gint
lf_arcane_perk_get_required_spent(LfArcanePerk perk);

/**
 * lf_arcane_perk_points_for_skill:
 * @school_skill: the specialised school's permanent skill
 *
 * One perk point for the specialisation, one more at every 25 points
 * of the school's skill (5 at 100).
 *
 * Returns: the perk points earned
 */
gint
lf_arcane_perk_points_for_skill(gint school_skill);

/* --- signature spells --- */

/**
 * lf_signature_casts_for_level:
 * @level: a signature level (1 .. %LF_SIGNATURE_MAX_LEVEL - 1)
 *
 * Returns: the casts that take the spell from @level to the next (10
 *   per level), 0 at the top
 */
gint
lf_signature_casts_for_level(gint level);

/**
 * lf_signature_cost_reduction:
 * @level: a signature level
 *
 * Returns: percent the signature spell costs less (5 per level past 1)
 */
gint
lf_signature_cost_reduction(gint level);

/**
 * lf_signature_magnitude_bonus:
 * @level: a signature level
 *
 * Returns: percent the signature spell works stronger (6 per level past 1)
 */
gint
lf_signature_magnitude_bonus(gint level);

G_END_DECLS

#endif /* LF_MASTERY_RULES_H */

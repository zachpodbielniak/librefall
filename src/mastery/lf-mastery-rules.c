/*
 * lf-mastery-rules.c - the numbers of skills past 100, master perks, the
 * remastered leveling, arcane specialisations and signature spells
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.4.  The softcap's ladder (4x / 8x / 16x past 100), the
 * quarter-weight effective value and the milestones (125, 150, 175,
 * 200 with their titles) are ported from Daggerfall Online's
 * src/systems/skillSoftcap.js (MIT License, Copyright (c) 2026
 * Lattymoy); see docs/licenses.org.  The career-skill rule for who may
 * pass 100 replaces DFO's chosen masteries (re-derived, simpler).  The
 * remastered leveling is re-derived from the behaviour of Oblivion
 * Remastered's leveling (no code or text of it); the master perks, the
 * specialisation tree and the signature spell are our own.
 */

#include "librefall.h"

G_DEFINE_ENUM_TYPE(LfLevelingMode, lf_leveling_mode,
	G_DEFINE_ENUM_VALUE(LF_LEVELING_MODE_CLASSIC, "classic"),
	G_DEFINE_ENUM_VALUE(LF_LEVELING_MODE_REMASTERED, "remastered"))

G_DEFINE_ENUM_TYPE(LfSpecialisation, lf_specialisation,
	G_DEFINE_ENUM_VALUE(LF_SPECIALISATION_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_SPECIALISATION_DESTRUCTION, "destruction"),
	G_DEFINE_ENUM_VALUE(LF_SPECIALISATION_RESTORATION, "restoration"),
	G_DEFINE_ENUM_VALUE(LF_SPECIALISATION_ILLUSION, "illusion"),
	G_DEFINE_ENUM_VALUE(LF_SPECIALISATION_MYSTICISM, "mysticism"),
	G_DEFINE_ENUM_VALUE(LF_SPECIALISATION_ALTERATION, "alteration"),
	G_DEFINE_ENUM_VALUE(LF_SPECIALISATION_THAUMATURGY, "thaumaturgy"))

G_DEFINE_ENUM_TYPE(LfArcanePerk, lf_arcane_perk,
	G_DEFINE_ENUM_VALUE(LF_ARCANE_PERK_ECONOMY, "economy"),
	G_DEFINE_ENUM_VALUE(LF_ARCANE_PERK_POTENCY, "potency"),
	G_DEFINE_ENUM_VALUE(LF_ARCANE_PERK_STUDIOUS, "studious"),
	G_DEFINE_ENUM_VALUE(LF_ARCANE_PERK_ARCHMAGE, "archmage"))

G_DEFINE_ENUM_TYPE(LfMasterPerkKind, lf_master_perk_kind,
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_WEAPON_DAMAGE, "weapon-damage"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_TO_HIT, "to-hit"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_DODGE, "dodge"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_LOCKPICK, "lockpick"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_PRICES, "prices"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_RUN_SPEED, "run-speed"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_SWIM_SPEED, "swim-speed"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_FALL_DAMAGE, "fall-damage"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_SPELL_COST, "spell-cost"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_HEALING, "healing"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_CLIMB, "climb"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_SNEAK_SPEED, "sneak-speed"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_BACKSTAB, "backstab"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_PICKPOCKET, "pickpocket"),
	G_DEFINE_ENUM_VALUE(LF_MASTER_PERK_KIND_PACIFY, "pacify"))

/* --- the softcap (DFO skillSoftcap.js: SOFTCAP_TIERS, SKILL_MILESTONES) --- */

typedef struct {
	gint         from;
	gint         to;
	gint         multiplier;
} SoftcapTier;

static const SoftcapTier softcap_tiers[] = {
	{ 100, 125, 4 },
	{ 125, 150, 8 },
	{ 150, 200, 16 }
};

typedef struct {
	gint         at;
	gint         bonus;
	const gchar *title;
} Milestone;

static const Milestone milestones[] = {
	{ 125, 2, "Expert" },
	{ 150, 3, "Master" },
	{ 175, 4, "Grandmaster" },
	{ 200, 6, "Legend" }
};

gint
lf_skill_softcap_cost_multiplier(gint value)
{
	guint i;

	if (value < LF_SKILL_SOFT_CAP)
		return 1;
	for (i = 0; i < G_N_ELEMENTS(softcap_tiers); i++) {
		if (value < softcap_tiers[i].to)
			return softcap_tiers[i].multiplier;
	}
	return 0;
}

gint
lf_skill_softcap_milestone_bonus(gint value)
{
	gint bonus;
	guint i;

	bonus = 0;
	for (i = 0; i < G_N_ELEMENTS(milestones); i++) {
		if (value >= milestones[i].at)
			bonus += milestones[i].bonus;
	}
	return bonus;
}

/* DFO effectiveSkill: a quarter of a point per point above 100, plus the milestones */
gint
lf_skill_softcap_effective(gint value)
{
	gint clamped;

	if (value <= LF_SKILL_SOFT_CAP)
		return value;
	clamped = MIN(value, LF_SKILL_HARD_CAP);
	return LF_SKILL_SOFT_CAP + (clamped - LF_SKILL_SOFT_CAP) / 4 +
	       lf_skill_softcap_milestone_bonus(clamped);
}

const gchar *
lf_skill_softcap_title(gint value)
{
	const gchar *title;
	guint i;

	title = NULL;
	for (i = 0; i < G_N_ELEMENTS(milestones); i++) {
		if (value >= milestones[i].at)
			title = milestones[i].title;
	}
	return title;
}

gboolean
lf_skill_softcap_can_pass(
	LfCareer *career,
	LfSkill   skill
){
	guint i;

	if (career == NULL || skill < 0 || skill >= LF_SKILL_COUNT)
		return FALSE;
	for (i = 0; i < 3; i++) {
		if (career->primary_skills[i] == skill || career->major_skills[i] == skill)
			return TRUE;
	}
	for (i = 0; i < 6; i++) {
		if (career->minor_skills[i] == skill)
			return TRUE;
	}
	return FALSE;
}

/* DFU DaggerfallSkills.GetPrimaryStat, by classic skill number */
LfAttribute
lf_skill_get_governing_attribute(LfSkill skill)
{
	switch (skill) {
	case LF_SKILL_ETIQUETTE:
	case LF_SKILL_STREETWISE:
	case LF_SKILL_MERCANTILE:
		return LF_ATTRIBUTE_PERSONALITY;
	case LF_SKILL_JUMPING:
	case LF_SKILL_CLIMBING:
	case LF_SKILL_AXE:
	case LF_SKILL_BLUNT_WEAPON:
		return LF_ATTRIBUTE_STRENGTH;
	case LF_SKILL_PICKPOCKET:
	case LF_SKILL_STEALTH:
	case LF_SKILL_BACKSTABBING:
	case LF_SKILL_SHORT_BLADE:
	case LF_SKILL_LONG_BLADE:
	case LF_SKILL_HAND_TO_HAND:
	case LF_SKILL_ARCHERY:
	case LF_SKILL_CRITICAL_STRIKE:
		return LF_ATTRIBUTE_AGILITY;
	case LF_SKILL_SWIMMING:
		return LF_ATTRIBUTE_ENDURANCE;
	case LF_SKILL_DODGING:
	case LF_SKILL_RUNNING:
		return LF_ATTRIBUTE_SPEED;
	case LF_SKILL_DESTRUCTION:
	case LF_SKILL_RESTORATION:
	case LF_SKILL_ILLUSION:
	case LF_SKILL_ALTERATION:
	case LF_SKILL_THAUMATURGY:
	case LF_SKILL_MYSTICISM:
		return LF_ATTRIBUTE_WILLPOWER;
	case LF_SKILL_MEDICAL:
	case LF_SKILL_LOCKPICKING:
	case LF_SKILL_NONE:
	default:
		/* Medical, Lockpicking and the languages */
		return LF_ATTRIBUTE_INTELLIGENCE;
	}
}

/* --- master perks (our own) --- */

typedef struct {
	LfSkill           skill;
	LfMasterPerkKind  kind;
	gint              amount;
	const gchar      *name;
	const gchar      *what;     /* every "%d" stands for the amount */
} MasterPerk;

static const MasterPerk master_perks[] = {
	{ LF_SKILL_SHORT_BLADE, LF_MASTER_PERK_KIND_WEAPON_DAMAGE, 15, "Quick Edge",
	  "Your short blades strike %d% harder." },
	{ LF_SKILL_LONG_BLADE, LF_MASTER_PERK_KIND_WEAPON_DAMAGE, 15, "Blade Dancer",
	  "Your long blades strike %d% harder." },
	{ LF_SKILL_AXE, LF_MASTER_PERK_KIND_WEAPON_DAMAGE, 15, "Cleaver",
	  "Your axes strike %d% harder." },
	{ LF_SKILL_BLUNT_WEAPON, LF_MASTER_PERK_KIND_WEAPON_DAMAGE, 15, "Bonebreaker",
	  "Your blunt weapons strike %d% harder." },
	{ LF_SKILL_HAND_TO_HAND, LF_MASTER_PERK_KIND_WEAPON_DAMAGE, 25, "Iron Fist",
	  "Your bare hands strike %d% harder." },
	{ LF_SKILL_ARCHERY, LF_MASTER_PERK_KIND_WEAPON_DAMAGE, 15, "Deadeye",
	  "Your arrows strike %d% harder." },
	{ LF_SKILL_CRITICAL_STRIKE, LF_MASTER_PERK_KIND_TO_HIT, 5, "Killing Eye",
	  "Your attacks are %d points more likely to land." },
	{ LF_SKILL_DODGING, LF_MASTER_PERK_KIND_DODGE, 5, "Untouchable",
	  "Attacks on you are %d points less likely to land." },
	{ LF_SKILL_LOCKPICKING, LF_MASTER_PERK_KIND_LOCKPICK, 15, "Master Key",
	  "Locks are %d points easier to pick." },
	{ LF_SKILL_MERCANTILE, LF_MASTER_PERK_KIND_PRICES, 10, "Silver Tongue",
	  "You buy %d% cheaper and sell %d% dearer." },
	{ LF_SKILL_RUNNING, LF_MASTER_PERK_KIND_RUN_SPEED, 10, "Fleet Foot",
	  "You run %d% faster." },
	{ LF_SKILL_SWIMMING, LF_MASTER_PERK_KIND_SWIM_SPEED, 20, "Otter",
	  "You swim %d% faster." },
	{ LF_SKILL_JUMPING, LF_MASTER_PERK_KIND_FALL_DAMAGE, 50, "Cat's Landing",
	  "Falls hurt you %d% less." },
	{ LF_SKILL_DESTRUCTION, LF_MASTER_PERK_KIND_SPELL_COST, 15, "Ruinous Will",
	  "Destruction spells cost you %d% less." },
	{ LF_SKILL_RESTORATION, LF_MASTER_PERK_KIND_SPELL_COST, 15, "Wellspring",
	  "Restoration spells cost you %d% less." },
	{ LF_SKILL_ILLUSION, LF_MASTER_PERK_KIND_SPELL_COST, 15, "Veilweaver",
	  "Illusion spells cost you %d% less." },
	{ LF_SKILL_MYSTICISM, LF_MASTER_PERK_KIND_SPELL_COST, 15, "Far Sight",
	  "Mysticism spells cost you %d% less." },
	{ LF_SKILL_ALTERATION, LF_MASTER_PERK_KIND_SPELL_COST, 15, "Shaper",
	  "Alteration spells cost you %d% less." },
	{ LF_SKILL_THAUMATURGY, LF_MASTER_PERK_KIND_SPELL_COST, 15, "Wonderworker",
	  "Thaumaturgy spells cost you %d% less." },
	/* G9: the other sixteen skills */
	{ LF_SKILL_MEDICAL, LF_MASTER_PERK_KIND_HEALING, 25, "Field Surgeon",
	  "Your bandages and healing potions heal %d% more." },
	{ LF_SKILL_CLIMBING, LF_MASTER_PERK_KIND_CLIMB, 15, "Spider Grip",
	  "Climbing checks are %d points easier." },
	{ LF_SKILL_STEALTH, LF_MASTER_PERK_KIND_SNEAK_SPEED, 25, "Shadow Step",
	  "You sneak %d% faster." },
	{ LF_SKILL_BACKSTABBING, LF_MASTER_PERK_KIND_BACKSTAB, 25, "Twist the Knife",
	  "Your backstabs strike %d% harder." },
	{ LF_SKILL_PICKPOCKET, LF_MASTER_PERK_KIND_PICKPOCKET, 10, "Light Fingers",
	  "Pockets and shelves are %d points easier to rob." },
	{ LF_SKILL_ETIQUETTE, LF_MASTER_PERK_KIND_PACIFY, 15, "Courtly Grace",
	  "Those who can be talked down are %d points more likely to listen." },
	{ LF_SKILL_STREETWISE, LF_MASTER_PERK_KIND_PACIFY, 15, "Street Hardened",
	  "Those who can be talked down are %d points more likely to listen." },
	{ LF_SKILL_IMPISH, LF_MASTER_PERK_KIND_PACIFY, 15, "Imp Tongue",
	  "Imps and dreugh are %d points more likely to listen." },
	{ LF_SKILL_ORCISH, LF_MASTER_PERK_KIND_PACIFY, 15, "Orc Tongue",
	  "Orcs are %d points more likely to listen." },
	{ LF_SKILL_GIANTISH, LF_MASTER_PERK_KIND_PACIFY, 15, "Giant Tongue",
	  "Giants are %d points more likely to listen." },
	{ LF_SKILL_DRAGONISH, LF_MASTER_PERK_KIND_PACIFY, 15, "Dragon Tongue",
	  "Dragons are %d points more likely to listen." },
	{ LF_SKILL_DAEDRIC, LF_MASTER_PERK_KIND_PACIFY, 15, "Daedric Tongue",
	  "Daedra are %d points more likely to listen." },
	{ LF_SKILL_HARPY, LF_MASTER_PERK_KIND_PACIFY, 15, "Harpy Tongue",
	  "Harpies are %d points more likely to listen." },
	{ LF_SKILL_CENTAURIAN, LF_MASTER_PERK_KIND_PACIFY, 15, "Centaur Tongue",
	  "Centaurs are %d points more likely to listen." },
	{ LF_SKILL_NYMPH, LF_MASTER_PERK_KIND_PACIFY, 15, "Nymph Tongue",
	  "Nymphs are %d points more likely to listen." },
	{ LF_SKILL_SPRIGGAN, LF_MASTER_PERK_KIND_PACIFY, 15, "Spriggan Tongue",
	  "Spriggans are %d points more likely to listen." }
};

static const MasterPerk *
find_perk(LfSkill skill)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(master_perks); i++) {
		if (master_perks[i].skill == skill)
			return &master_perks[i];
	}
	return NULL;
}

LfMasterPerkKind
lf_master_perk_get_kind(LfSkill skill)
{
	const MasterPerk *perk;

	perk = find_perk(skill);
	return perk != NULL ? perk->kind : LF_MASTER_PERK_KIND_NONE;
}

gint
lf_master_perk_get_amount(LfSkill skill)
{
	const MasterPerk *perk;

	perk = find_perk(skill);
	return perk != NULL ? perk->amount : 0;
}

const gchar *
lf_master_perk_get_name(LfSkill skill)
{
	const MasterPerk *perk;

	perk = find_perk(skill);
	return perk != NULL ? perk->name : NULL;
}

gchar *
lf_master_perk_describe(LfSkill skill)
{
	const MasterPerk *perk;

	perk = find_perk(skill);
	if (perk == NULL)
		return NULL;
	/* the line is ours; every "%d" in it stands for the amount */
	{
		g_auto(GStrv) parts = NULL;
		g_autofree gchar *amount = NULL;

		parts = g_strsplit(perk->what, "%d", -1);
		amount = g_strdup_printf("%d", perk->amount);
		return g_strjoinv(amount, parts);
	}
}

/* --- leveling --- */

gint
lf_remastered_level_for_gains(gint gains)
{
	return 1 + MAX(gains, 0) / LF_REMASTERED_POINTS_PER_LEVEL;
}

gint
lf_remastered_attribute_bonus(gint gains)
{
	return MIN(MAX(gains, 0) / LF_REMASTERED_GAINS_PER_BONUS, LF_REMASTERED_MAX_BONUS);
}

/* --- specialisations --- */

LfSkill
lf_specialisation_get_skill(LfSpecialisation specialisation)
{
	switch (specialisation) {
	case LF_SPECIALISATION_DESTRUCTION:
		return LF_SKILL_DESTRUCTION;
	case LF_SPECIALISATION_RESTORATION:
		return LF_SKILL_RESTORATION;
	case LF_SPECIALISATION_ILLUSION:
		return LF_SKILL_ILLUSION;
	case LF_SPECIALISATION_MYSTICISM:
		return LF_SKILL_MYSTICISM;
	case LF_SPECIALISATION_ALTERATION:
		return LF_SKILL_ALTERATION;
	case LF_SPECIALISATION_THAUMATURGY:
		return LF_SKILL_THAUMATURGY;
	case LF_SPECIALISATION_NONE:
	default:
		return LF_SKILL_NONE;
	}
}

LfSpecialisation
lf_specialisation_from_skill(LfSkill skill)
{
	gint i;

	for (i = LF_SPECIALISATION_DESTRUCTION; i <= LF_SPECIALISATION_THAUMATURGY; i++) {
		if (lf_specialisation_get_skill((LfSpecialisation)i) == skill)
			return (LfSpecialisation)i;
	}
	return LF_SPECIALISATION_NONE;
}

gint
lf_arcane_perk_get_max_rank(LfArcanePerk perk)
{
	switch (perk) {
	case LF_ARCANE_PERK_ECONOMY:
	case LF_ARCANE_PERK_POTENCY:
		return 2;
	case LF_ARCANE_PERK_STUDIOUS:
	case LF_ARCANE_PERK_ARCHMAGE:
		return 1;
	default:
		return 0;
	}
}

gint
lf_arcane_perk_get_required_spent(LfArcanePerk perk)
{
	switch (perk) {
	case LF_ARCANE_PERK_STUDIOUS:
		return 2;
	case LF_ARCANE_PERK_ARCHMAGE:
		return 4;
	case LF_ARCANE_PERK_ECONOMY:
	case LF_ARCANE_PERK_POTENCY:
	default:
		return 0;
	}
}

gint
lf_arcane_perk_points_for_skill(gint school_skill)
{
	return 1 + CLAMP(school_skill, 0, LF_SKILL_SOFT_CAP) / 25;
}

/* --- signature spells --- */

gint
lf_signature_casts_for_level(gint level)
{
	if (level < 1 || level >= LF_SIGNATURE_MAX_LEVEL)
		return 0;
	return 10 * level;
}

gint
lf_signature_cost_reduction(gint level)
{
	return 5 * (CLAMP(level, 1, LF_SIGNATURE_MAX_LEVEL) - 1);
}

gint
lf_signature_magnitude_bonus(gint level)
{
	return 6 * (CLAMP(level, 1, LF_SIGNATURE_MAX_LEVEL) - 1);
}

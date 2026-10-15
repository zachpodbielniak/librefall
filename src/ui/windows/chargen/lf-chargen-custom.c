/*
 * lf-chargen-custom.c - the custom class rules of character creation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The rules of the classic custom class window, ported from Daggerfall
 * Unity's CreateCharCustomClass (hit points, the difficulty dagger and
 * the advancement multiplier it sets, the checks of the exit button),
 * CreateCharSpecialAdvantageWindow (the entries, their options and
 * difficulty points, the incompatible pairs, ParseCareerData),
 * CreateCharReputationWindow (-10 .. 10 per group, a zero balance) and
 * BiogFile.GetClassAffinityIndex (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).  The entry labels are librefall's own short
 * labels.  See docs/ui/chargen.org and docs/licenses.org.
 */

#include "librefall.h"
#include "ui/windows/chargen/lf-chargen-private.h"

#include <math.h>
#include <string.h>

/* one option of a second picker: label, nick, cost, the value it sets */
typedef struct {
	const gchar *label;
	const gchar *nick;
	gint         cost;
	gint         value;
} AdvOption;

/* one entry of the first picker */
typedef struct {
	const gchar     *label;
	const gchar     *nick;
	gint             cost;        /* for entries whose options cost the same */
	const AdvOption *options;     /* NULL: no second picker */
	guint            n_options;
	gboolean         cost_by_option;
} AdvKind;

/* the four enemy groups: value = the career field to change (0 undead,
 * 1 daedra, 2 humanoid, 3 animals), cost = the bonus to hit cost */
static const AdvOption enemy_options[] = {
	{ "Animals", "animals", 6, 3 },
	{ "Daedra", "daedra", 3, 1 },
	{ "Humanoid", "humanoid", 6, 2 },
	{ "Undead", "undead", 6, 0 }
};

/* weapon types: value = LfProficiencyGroup */
static const AdvOption weapon_options[] = {
	{ "Axe", "axe", 0, LF_PROFICIENCY_GROUP_AXES },
	{ "Blunt Weapon", "blunt-weapon", 0, LF_PROFICIENCY_GROUP_BLUNT_WEAPONS },
	{ "Hand-to-Hand", "hand-to-hand", 0, LF_PROFICIENCY_GROUP_HAND_TO_HAND },
	{ "Long Blade", "long-blade", 0, LF_PROFICIENCY_GROUP_LONG_BLADES },
	{ "Missile Weapon", "missile-weapon", 0, LF_PROFICIENCY_GROUP_MISSILE_WEAPONS },
	{ "Short Blade", "short-blade", 0, LF_PROFICIENCY_GROUP_SHORT_BLADES }
};

/* effects: value = LfResistance */
static const AdvOption effect_options[] = {
	{ "To Disease", "disease", 0, LF_RESISTANCE_DISEASE },
	{ "To Fire", "fire", 0, LF_RESISTANCE_FIRE },
	{ "To Frost", "frost", 0, LF_RESISTANCE_FROST },
	{ "To Magic", "magic", 0, LF_RESISTANCE_MAGIC },
	{ "To Paralysis", "paralysis", 0, LF_RESISTANCE_PARALYSIS },
	{ "To Poison", "poison", 0, LF_RESISTANCE_POISON },
	{ "To Shock", "shock", 0, LF_RESISTANCE_SHOCK }
};

/* increased magery: value = the classic spell point multiplier code */
static const AdvOption magery_options[] = {
	{ "1.5x INT in Spell Points", "1.5", 4, 12 },
	{ "1.75x INT in Spell Points", "1.75", 6, 8 },
	{ "2x INT in Spell Points", "2", 8, 4 },
	{ "3x INT in Spell Points", "3", 10, 0 },
	{ "INT in Spell Points", "1", 2, 16 }
};

/* rapid healing: value = DFU RapidHealingFlags */
static const AdvOption healing_options[] = {
	{ "General", "general", 4, 4 },
	{ "In Darkness", "darkness", 3, 2 },
	{ "In Light", "light", 2, 1 }
};

/* spell absorption: value = DFU SpellAbsorptionFlags */
static const AdvOption absorption_options[] = {
	{ "General", "general", 14, 4 },
	{ "In Darkness", "darkness", 12, 2 },
	{ "In Light", "light", 8, 1 }
};

/* regenerate health: value = DFU RegenerationFlags */
static const AdvOption regeneration_options[] = {
	{ "General", "general", 14, 8 },
	{ "In Darkness", "darkness", 10, 2 },
	{ "In Light", "light", 6, 1 },
	{ "While Immersed", "water", 2, 4 }
};

/* damage: value 0 holy places, 1 sunlight */
static const AdvOption damage_options[] = {
	{ "From Holy Places", "holy-places", -6, 0 },
	{ "From Sunlight", "sunlight", -10, 1 }
};

/* darkness powered magery: value = DFU DarknessMageryFlags */
static const AdvOption darkness_options[] = {
	{ "Lower Magic Ability in Daylight", "lower", -7, 2 },
	{ "Unable to Use Magic in Daylight", "unable", -10, 1 }
};

/* light powered magery: value = DFU LightMageryFlags */
static const AdvOption light_options[] = {
	{ "Lower Magic Ability in Darkness", "lower", -10, 2 },
	{ "Unable to Use Magic in Darkness", "unable", -14, 1 }
};

/* forbidden armor: value = DFU ArmorFlags */
static const AdvOption armor_options[] = {
	{ "Chain", "chain", -2, 2 },
	{ "Leather", "leather", -1, 1 },
	{ "Plate", "plate", -5, 4 }
};

/* forbidden material: value = DFU MaterialFlags */
static const AdvOption material_options[] = {
	{ "Adamantium", "adamantium", -5, 64 },
	{ "Daedric", "daedric", -2, 512 },
	{ "Dwarven", "dwarven", -7, 16 },
	{ "Ebony", "ebony", -5, 128 },
	{ "Elven", "elven", -9, 8 },
	{ "Iron", "iron", -1, 1 },
	{ "Mithril", "mithril", -6, 32 },
	{ "Orcish", "orcish", -3, 256 },
	{ "Silver", "silver", -6, 4 },
	{ "Steel", "steel", -10, 2 }
};

/* forbidden shields: value = DFU ShieldFlags */
static const AdvOption shield_options[] = {
	{ "Buckler", "buckler", 0, 1 },
	{ "Kite Shield", "kite-shield", 0, 4 },
	{ "Round Shield", "round-shield", 0, 2 },
	{ "Tower Shield", "tower-shield", 0, 8 }
};

#define OPTS(a) a, G_N_ELEMENTS(a)

/* in LfChargenAdvantageKind order */
static const AdvKind kinds[LF_CHARGEN_ADV_COUNT] = {
	{ "Acute Hearing", "acute-hearing", 1, NULL, 0, FALSE },
	{ "Adrenaline Rush", "adrenaline-rush", 4, NULL, 0, FALSE },
	{ "Athleticism", "athleticism", 4, NULL, 0, FALSE },
	{ "Bonus to Hit", "bonus-to-hit", 0, OPTS(enemy_options), TRUE },
	{ "Expertise In", "expertise", 2, OPTS(weapon_options), FALSE },
	{ "Immunity", "immunity", 10, OPTS(effect_options), FALSE },
	{ "Increased Magery", "increased-magery", 0, OPTS(magery_options), TRUE },
	{ "Rapid Healing", "rapid-healing", 0, OPTS(healing_options), TRUE },
	{ "Regenerate Health", "regenerate-health", 0, OPTS(regeneration_options), TRUE },
	{ "Resistance", "resistance", 5, OPTS(effect_options), FALSE },
	{ "Spell Absorption", "spell-absorption", 0, OPTS(absorption_options), TRUE },
	{ "Critical Weakness", "critical-weakness", -14, OPTS(effect_options), FALSE },
	{ "Damage", "damage", 0, OPTS(damage_options), TRUE },
	{ "Darkness-Powered Magery", "darkness-powered-magery", 0, OPTS(darkness_options), TRUE },
	{ "Forbidden Armor Type", "forbidden-armor", 0, OPTS(armor_options), TRUE },
	{ "Forbidden Material", "forbidden-material", 0, OPTS(material_options), TRUE },
	{ "Forbidden Shield Types", "forbidden-shields", -1, OPTS(shield_options), FALSE },
	{ "Forbidden Weaponry", "forbidden-weaponry", -2, OPTS(weapon_options), FALSE },
	{ "Inability to Regen Spell Points", "inability-to-regen", -14, NULL, 0, FALSE },
	{ "Light-Powered Magery", "light-powered-magery", 0, OPTS(light_options), TRUE },
	{ "Low Tolerance", "low-tolerance", -5, OPTS(effect_options), FALSE },
	{ "Phobia", "phobia", -4, OPTS(enemy_options), FALSE }
};

#undef OPTS

/* the incompatible pairs of CannotAddAdvantage (same option) */
static const LfChargenAdvantageKind conflicts[][2] = {
	{ LF_CHARGEN_ADV_BONUS_TO_HIT, LF_CHARGEN_ADV_PHOBIA },
	{ LF_CHARGEN_ADV_EXPERTISE, LF_CHARGEN_ADV_FORBIDDEN_WEAPONRY },
	{ LF_CHARGEN_ADV_IMMUNITY, LF_CHARGEN_ADV_RESISTANCE },
	{ LF_CHARGEN_ADV_IMMUNITY, LF_CHARGEN_ADV_CRITICAL_WEAKNESS },
	{ LF_CHARGEN_ADV_IMMUNITY, LF_CHARGEN_ADV_LOW_TOLERANCE },
	{ LF_CHARGEN_ADV_RESISTANCE, LF_CHARGEN_ADV_LOW_TOLERANCE },
	{ LF_CHARGEN_ADV_RESISTANCE, LF_CHARGEN_ADV_CRITICAL_WEAKNESS },
	{ LF_CHARGEN_ADV_LOW_TOLERANCE, LF_CHARGEN_ADV_CRITICAL_WEAKNESS }
};

/* ------------------------------------------------------------------ */
/* the entries                                                         */
/* ------------------------------------------------------------------ */

static const AdvKind *
kind_of(LfChargenAdvantageKind kind)
{
	if ((guint)kind >= LF_CHARGEN_ADV_COUNT)
		return NULL;
	return &kinds[kind];
}

/* the option of an entry, NULL when the kind has none or it is out of range */
static const AdvOption *
option_of(const LfChargenAdvantage *entry)
{
	const AdvKind *k;

	k = kind_of(entry->kind);
	if (k == NULL || k->options == NULL || entry->option < 0 ||
	    (guint)entry->option >= k->n_options)
		return NULL;
	return &k->options[entry->option];
}

const gchar *
lf_chargen_advantage_label(LfChargenAdvantageKind kind)
{
	const AdvKind *k;

	k = kind_of(kind);
	return k != NULL ? k->label : NULL;
}

const gchar *
lf_chargen_advantage_nick(LfChargenAdvantageKind kind)
{
	const AdvKind *k;

	k = kind_of(kind);
	return k != NULL ? k->nick : NULL;
}

gboolean
lf_chargen_advantage_is_disadvantage(LfChargenAdvantageKind kind)
{
	return kind >= LF_CHARGEN_ADV_FIRST_DISADVANTAGE && kind < LF_CHARGEN_ADV_COUNT;
}

guint
lf_chargen_advantage_option_count(LfChargenAdvantageKind kind)
{
	const AdvKind *k;

	k = kind_of(kind);
	return k != NULL ? k->n_options : 0;
}

const gchar *
lf_chargen_advantage_option_label(
	LfChargenAdvantageKind kind,
	gint                   option
){
	LfChargenAdvantage entry;
	const AdvOption *o;

	entry.kind = kind;
	entry.option = option;
	o = option_of(&entry);
	return o != NULL ? o->label : NULL;
}

const gchar *
lf_chargen_advantage_option_nick(
	LfChargenAdvantageKind kind,
	gint                   option
){
	LfChargenAdvantage entry;
	const AdvOption *o;

	entry.kind = kind;
	entry.option = option;
	o = option_of(&entry);
	return o != NULL ? o->nick : NULL;
}

/*
 * lf_chargen_advantage_parse:
 * "kind" or "kind:option" by nick; an entry with options needs one.
 */
gboolean
lf_chargen_advantage_parse(
	const gchar        *text,
	LfChargenAdvantage *out
){
	g_auto(GStrv) parts = NULL;
	guint i;
	guint j;

	g_return_val_if_fail(text != NULL, FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	parts = g_strsplit(text, ":", 2);
	if (parts[0] == NULL)
		return FALSE;
	for (i = 0; i < LF_CHARGEN_ADV_COUNT; i++) {
		if (g_strcmp0(kinds[i].nick, g_strstrip(parts[0])) != 0)
			continue;
		out->kind = (LfChargenAdvantageKind)i;
		out->option = -1;
		if (kinds[i].options == NULL)
			return parts[1] == NULL;
		if (parts[1] == NULL)
			return FALSE;
		for (j = 0; j < kinds[i].n_options; j++) {
			if (g_strcmp0(kinds[i].options[j].nick, g_strstrip(parts[1])) == 0) {
				out->option = (gint)j;
				return TRUE;
			}
		}
		return FALSE;
	}
	return FALSE;
}

/* GetAdvDisAdjustment: by option where the options differ */
gint
lf_chargen_advantage_cost(const LfChargenAdvantage *entry)
{
	const AdvKind *k;
	const AdvOption *o;

	g_return_val_if_fail(entry != NULL, 0);

	k = kind_of(entry->kind);
	if (k == NULL)
		return 0;
	if (!k->cost_by_option)
		return k->cost;
	o = option_of(entry);
	return o != NULL ? o->cost : 0;
}

/* whether @a and @b are a CannotAddAdvantage pair of the same option */
static gboolean
is_conflict(
	const LfChargenAdvantage *a,
	const LfChargenAdvantage *b
){
	guint i;

	if (a->option != b->option)
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS(conflicts); i++) {
		if ((a->kind == conflicts[i][0] && b->kind == conflicts[i][1]) ||
		    (a->kind == conflicts[i][1] && b->kind == conflicts[i][0]))
			return TRUE;
	}
	return FALSE;
}

/*
 * lf_chargen_advantage_can_add:
 * The checks of PrimaryPicker_OnItemPicked and CannotAddAdvantage over
 * the combined list (advantages and disadvantages together).
 */
gboolean
lf_chargen_advantage_can_add(
	const LfChargenAdvantage *list,
	guint                     n_list,
	const LfChargenAdvantage *candidate,
	GError                  **error
){
	gboolean disadvantage;
	guint same_side;
	guint i;

	g_return_val_if_fail(candidate != NULL, FALSE);
	g_return_val_if_fail(list != NULL || n_list == 0, FALSE);

	if (kind_of(candidate->kind) == NULL ||
	    (kinds[candidate->kind].options != NULL && option_of(candidate) == NULL) ||
	    (kinds[candidate->kind].options == NULL && candidate->option != -1)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a special advantage or disadvantage");
		return FALSE;
	}

	disadvantage = lf_chargen_advantage_is_disadvantage(candidate->kind);
	same_side = 0;
	for (i = 0; i < n_list; i++) {
		if (lf_chargen_advantage_is_disadvantage(list[i].kind) == disadvantage)
			same_side++;

		/* the same entry twice */
		if (list[i].kind == candidate->kind && list[i].option == candidate->option) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s is already chosen",
			            kinds[candidate->kind].label);
			return FALSE;
		}
		/* one increased magery, one darkness and one light powered magery */
		if (list[i].kind == candidate->kind &&
		    (candidate->kind == LF_CHARGEN_ADV_INCREASED_MAGERY ||
		     candidate->kind == LF_CHARGEN_ADV_DARKNESS_POWERED_MAGERY ||
		     candidate->kind == LF_CHARGEN_ADV_LIGHT_POWERED_MAGERY)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "only one %s is allowed",
			            kinds[candidate->kind].label);
			return FALSE;
		}
		if (is_conflict(&list[i], candidate)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s cannot go with %s",
			            kinds[candidate->kind].label, kinds[list[i].kind].label);
			return FALSE;
		}
	}
	if (same_side >= LF_CHARGEN_CUSTOM_ITEMS_MAX) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "at most %d %s",
		            LF_CHARGEN_CUSTOM_ITEMS_MAX,
		            disadvantage ? "special disadvantages" : "special advantages");
		return FALSE;
	}
	return TRUE;
}

/* the attack modifier field of an enemy group (option value) */
static LfAttackModifier *
attack_field(
	LfCareer *career,
	gint      value
){
	switch (value) {
	case 0:
		return &career->undead_attack_modifier;
	case 1:
		return &career->daedra_attack_modifier;
	case 2:
		return &career->humanoid_attack_modifier;
	default:
		return &career->animals_attack_modifier;
	}
}

/* the classic multiplier of a spell point code (DFCareer) */
static gdouble
spell_point_value(gint code)
{
	switch (code) {
	case 0:
		return 3.0;
	case 4:
		return 2.0;
	case 8:
		return 1.75;
	case 12:
		return 1.5;
	case 16:
		return 1.0;
	default:
		return 0.5;
	}
}

/* ParseCareerData for one entry */
void
lf_chargen_advantage_apply(
	LfCareer                 *career,
	const LfChargenAdvantage *entry
){
	const AdvOption *o;
	guint bit;

	g_return_if_fail(career != NULL);
	g_return_if_fail(entry != NULL);

	o = option_of(entry);
	switch (entry->kind) {
	case LF_CHARGEN_ADV_ACUTE_HEARING:
		career->acute_hearing = TRUE;
		break;
	case LF_CHARGEN_ADV_ADRENALINE_RUSH:
		career->adrenaline_rush = TRUE;
		break;
	case LF_CHARGEN_ADV_ATHLETICISM:
		career->athleticism = TRUE;
		break;
	case LF_CHARGEN_ADV_INABILITY_TO_REGEN:
		career->no_regen_spell_points = TRUE;
		break;
	case LF_CHARGEN_ADV_BONUS_TO_HIT:
		if (o != NULL)
			*attack_field(career, o->value) = LF_ATTACK_MODIFIER_BONUS;
		break;
	case LF_CHARGEN_ADV_PHOBIA:
		if (o != NULL)
			*attack_field(career, o->value) = LF_ATTACK_MODIFIER_PHOBIA;
		break;
	case LF_CHARGEN_ADV_EXPERTISE:
		if (o != NULL) {
			bit = 1u << (guint)o->value;
			career->proficiencies[o->value] = LF_PROFICIENCY_EXPERT;
			career->expert_proficiencies |= bit;
			career->forbidden_proficiencies &= ~bit;
		}
		break;
	case LF_CHARGEN_ADV_FORBIDDEN_WEAPONRY:
		if (o != NULL) {
			bit = 1u << (guint)o->value;
			career->proficiencies[o->value] = LF_PROFICIENCY_FORBIDDEN;
			career->forbidden_proficiencies |= bit;
			career->expert_proficiencies &= ~bit;
		}
		break;
	case LF_CHARGEN_ADV_IMMUNITY:
		if (o != NULL)
			career->tolerances[o->value] = LF_TOLERANCE_IMMUNE;
		break;
	case LF_CHARGEN_ADV_RESISTANCE:
		if (o != NULL)
			career->tolerances[o->value] = LF_TOLERANCE_RESISTANT;
		break;
	case LF_CHARGEN_ADV_CRITICAL_WEAKNESS:
		if (o != NULL)
			career->tolerances[o->value] = LF_TOLERANCE_CRITICAL_WEAKNESS;
		break;
	case LF_CHARGEN_ADV_LOW_TOLERANCE:
		if (o != NULL)
			career->tolerances[o->value] = LF_TOLERANCE_LOW_TOLERANCE;
		break;
	case LF_CHARGEN_ADV_INCREASED_MAGERY:
		if (o != NULL) {
			career->spell_point_multiplier = o->value;
			career->spell_point_multiplier_value = spell_point_value(o->value);
		}
		break;
	case LF_CHARGEN_ADV_RAPID_HEALING:
		if (o != NULL)
			career->rapid_healing = (guint)o->value;
		break;
	case LF_CHARGEN_ADV_SPELL_ABSORPTION:
		if (o != NULL)
			career->spell_absorption = (guint)o->value;
		break;
	case LF_CHARGEN_ADV_REGENERATE_HEALTH:
		if (o != NULL)
			career->regeneration = (guint)o->value;
		break;
	case LF_CHARGEN_ADV_DAMAGE:
		if (o != NULL && o->value == 0)
			career->damage_from_holy_places = TRUE;
		else if (o != NULL)
			career->damage_from_sunlight = TRUE;
		break;
	case LF_CHARGEN_ADV_DARKNESS_POWERED_MAGERY:
		if (o != NULL)
			career->darkness_powered_magery = (guint)o->value;
		break;
	case LF_CHARGEN_ADV_LIGHT_POWERED_MAGERY:
		if (o != NULL)
			career->light_powered_magery = (guint)o->value;
		break;
	case LF_CHARGEN_ADV_FORBIDDEN_ARMOR:
		if (o != NULL)
			career->forbidden_armors |= (guint)o->value;
		break;
	case LF_CHARGEN_ADV_FORBIDDEN_MATERIAL:
		if (o != NULL)
			career->forbidden_materials |= (guint)o->value;
		break;
	case LF_CHARGEN_ADV_FORBIDDEN_SHIELDS:
		if (o != NULL)
			career->forbidden_shields |= (guint)o->value;
		break;
	case LF_CHARGEN_ADV_COUNT:
	default:
		break;
	}
}

/* ------------------------------------------------------------------ */
/* the custom class                                                    */
/* ------------------------------------------------------------------ */

/* CreateCharCustomClass.Setup's new DFCareer */
LfCareer *
lf_chargen_custom_career_new(void)
{
	LfCareer *career;
	guint i;

	career = lf_career_new();
	career->hit_points_per_level = LF_CHARGEN_CUSTOM_HP_DEFAULT;
	career->spell_point_multiplier = 20;
	career->spell_point_multiplier_value = 0.5;
	career->advancement_multiplier = lf_chargen_custom_advancement(0);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		career->attributes[i] = LF_CHARGEN_CUSTOM_ATTRIBUTE_BASE;
	for (i = 0; i < 3; i++) {
		career->primary_skills[i] = LF_SKILL_NONE;
		career->major_skills[i] = LF_SKILL_NONE;
	}
	for (i = 0; i < 6; i++)
		career->minor_skills[i] = LF_SKILL_NONE;
	for (i = 0; i < 7; i++)
		career->tolerances[i] = LF_TOLERANCE_NORMAL;
	for (i = 0; i < 6; i++)
		career->proficiencies[i] = LF_PROFICIENCY_NORMAL;
	career->undead_attack_modifier = LF_ATTACK_MODIFIER_NORMAL;
	career->daedra_attack_modifier = LF_ATTACK_MODIFIER_NORMAL;
	career->humanoid_attack_modifier = LF_ATTACK_MODIFIER_NORMAL;
	career->animals_attack_modifier = LF_ATTACK_MODIFIER_NORMAL;
	return career;
}

/* the summed cost of the options whose value bits are set in @flags */
static gint
flag_costs(
	const AdvOption *options,
	guint            n_options,
	guint            flags
){
	gint total;
	guint i;

	total = 0;
	for (i = 0; i < n_options; i++) {
		if ((flags & (guint)options[i].value) != 0)
			total += options[i].cost;
	}
	return total;
}

/* the cost of an enemy group's attack modifier */
static gint
attack_cost(
	LfAttackModifier modifier,
	gint             group_value
){
	guint i;

	if (modifier == LF_ATTACK_MODIFIER_PHOBIA)
		return kinds[LF_CHARGEN_ADV_PHOBIA].cost;
	if (modifier != LF_ATTACK_MODIFIER_BONUS)
		return 0;
	for (i = 0; i < G_N_ELEMENTS(enemy_options); i++) {
		if (enemy_options[i].value == group_value)
			return enemy_options[i].cost;
	}
	return 0;
}

/*
 * lf_chargen_custom_difficulty:
 * UpdateDifficulty: +1 per hit point above 8, -2 per hit point below,
 * plus the entries the class's fields hold.
 */
gint
lf_chargen_custom_difficulty(const LfCareer *career)
{
	gint points;
	guint i;

	g_return_val_if_fail(career != NULL, 0);

	/* --- hit points per level --- */
	if (career->hit_points_per_level >= LF_CHARGEN_CUSTOM_HP_DEFAULT)
		points = career->hit_points_per_level - LF_CHARGEN_CUSTOM_HP_DEFAULT;
	else
		points = -2 * (LF_CHARGEN_CUSTOM_HP_DEFAULT - career->hit_points_per_level);

	/* --- talents --- */
	if (career->acute_hearing)
		points += kinds[LF_CHARGEN_ADV_ACUTE_HEARING].cost;
	if (career->adrenaline_rush)
		points += kinds[LF_CHARGEN_ADV_ADRENALINE_RUSH].cost;
	if (career->athleticism)
		points += kinds[LF_CHARGEN_ADV_ATHLETICISM].cost;
	if (career->no_regen_spell_points)
		points += kinds[LF_CHARGEN_ADV_INABILITY_TO_REGEN].cost;

	/* --- enemies, weapons, tolerances --- */
	points += attack_cost(career->undead_attack_modifier, 0);
	points += attack_cost(career->daedra_attack_modifier, 1);
	points += attack_cost(career->humanoid_attack_modifier, 2);
	points += attack_cost(career->animals_attack_modifier, 3);
	for (i = 0; i < 6; i++) {
		if (career->proficiencies[i] == LF_PROFICIENCY_EXPERT)
			points += kinds[LF_CHARGEN_ADV_EXPERTISE].cost;
		else if (career->proficiencies[i] == LF_PROFICIENCY_FORBIDDEN)
			points += kinds[LF_CHARGEN_ADV_FORBIDDEN_WEAPONRY].cost;
	}
	for (i = 0; i < 7; i++) {
		switch (career->tolerances[i]) {
		case LF_TOLERANCE_IMMUNE:
			points += kinds[LF_CHARGEN_ADV_IMMUNITY].cost;
			break;
		case LF_TOLERANCE_RESISTANT:
			points += kinds[LF_CHARGEN_ADV_RESISTANCE].cost;
			break;
		case LF_TOLERANCE_LOW_TOLERANCE:
			points += kinds[LF_CHARGEN_ADV_LOW_TOLERANCE].cost;
			break;
		case LF_TOLERANCE_CRITICAL_WEAKNESS:
			points += kinds[LF_CHARGEN_ADV_CRITICAL_WEAKNESS].cost;
			break;
		case LF_TOLERANCE_NORMAL:
		default:
			break;
		}
	}

	/* --- magery --- */
	for (i = 0; i < G_N_ELEMENTS(magery_options); i++) {
		if (fabs(spell_point_value(magery_options[i].value) -
		         career->spell_point_multiplier_value) < 0.001)
			points += magery_options[i].cost;
	}
	points += flag_costs(healing_options, G_N_ELEMENTS(healing_options), career->rapid_healing);
	points += flag_costs(absorption_options, G_N_ELEMENTS(absorption_options),
	                     career->spell_absorption);
	points += flag_costs(regeneration_options, G_N_ELEMENTS(regeneration_options),
	                     career->regeneration);
	points += flag_costs(darkness_options, G_N_ELEMENTS(darkness_options),
	                     career->darkness_powered_magery);
	points += flag_costs(light_options, G_N_ELEMENTS(light_options), career->light_powered_magery);

	/* --- damage and the forbidden lists --- */
	if (career->damage_from_holy_places)
		points += damage_options[0].cost;
	if (career->damage_from_sunlight)
		points += damage_options[1].cost;
	points += flag_costs(armor_options, G_N_ELEMENTS(armor_options), career->forbidden_armors);
	points += flag_costs(material_options, G_N_ELEMENTS(material_options),
	                     career->forbidden_materials);
	for (i = 0; i < G_N_ELEMENTS(shield_options); i++) {
		if ((career->forbidden_shields & (guint)shield_options[i].value) != 0)
			points += kinds[LF_CHARGEN_ADV_FORBIDDEN_SHIELDS].cost;
	}
	return points;
}

/* UpdateDifficulty's AdvancementMultiplier */
gdouble
lf_chargen_custom_advancement(gint difficulty)
{
	return 0.3 + 2.7 * (gdouble)(difficulty + 12) / 52.0;
}

/* UpdateDifficulty's dagger position, clamped to the gauge */
gint
lf_chargen_custom_dagger_y(gint difficulty)
{
	gint y;

	if (difficulty >= 0) {
		y = (gint)(115.0f - 37.0f * ((gfloat)difficulty / 40.0f));
		return MAX(46, y);
	}
	y = (gint)(115.0f + 41.0f * ((gfloat)(-difficulty) / 12.0f));
	return MIN(186, y);
}

/* whether @name is 1 .. 15 printable characters */
static gboolean
valid_class_name(const gchar *name)
{
	const gchar *p;

	if (name == NULL || !g_utf8_validate(name, -1, NULL))
		return FALSE;
	if (g_utf8_strlen(name, -1) < 1 || g_utf8_strlen(name, -1) > LF_CHARGEN_CUSTOM_NAME_MAX)
		return FALSE;
	for (p = name; *p != '\0'; p = g_utf8_next_char(p)) {
		if (!g_unichar_isprint(g_utf8_get_char(p)))
			return FALSE;
	}
	return TRUE;
}

/*
 * lf_chargen_custom_validate:
 * ExitButton_OnMouseClick's checks in its order (name, skills,
 * attributes, the dagger), then the reputation box's balance and the
 * hit point range the spinner enforces.
 */
gboolean
lf_chargen_custom_validate(
	const LfCareer  *career,
	const gint      *reputation,
	gint            *out_record,
	GError         **error
){
	gboolean seen[LF_SKILL_COUNT];
	LfSkill skills[12];
	gint difficulty;
	gint sum;
	guint i;

	g_return_val_if_fail(career != NULL, FALSE);
	g_return_val_if_fail(reputation != NULL, FALSE);

	if (out_record != NULL)
		*out_record = -1;

	/* --- the name --- */
	if (!valid_class_name(career->name)) {
		if (out_record != NULL)
			*out_record = LF_CHARGEN_TEXT_NAME_CLASS;
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the custom class needs a name of 1 to %d printable characters",
		            LF_CHARGEN_CUSTOM_NAME_MAX);
		return FALSE;
	}

	/* --- twelve distinct skills --- */
	memset(seen, 0, sizeof(seen));
	for (i = 0; i < 3; i++) {
		skills[i] = career->primary_skills[i];
		skills[3 + i] = career->major_skills[i];
	}
	for (i = 0; i < 6; i++)
		skills[6 + i] = career->minor_skills[i];
	for (i = 0; i < 12; i++) {
		if (skills[i] < 0 || skills[i] >= LF_SKILL_COUNT || seen[skills[i]]) {
			if (out_record != NULL)
				*out_record = LF_CHARGEN_TEXT_SET_SKILLS;
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "the custom class needs 3 primary, 3 major and 6 minor skills, "
			            "all different");
			return FALSE;
		}
		seen[skills[i]] = TRUE;
	}

	/* --- attributes: 10 .. 75, the 8 x 50 points all distributed --- */
	sum = 0;
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		if (career->attributes[i] < LF_CHARGEN_CUSTOM_ATTRIBUTE_MIN ||
		    career->attributes[i] > LF_CHARGEN_CUSTOM_ATTRIBUTE_MAX) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "custom class attribute %u is %d, outside %d .. %d", i,
			            career->attributes[i], LF_CHARGEN_CUSTOM_ATTRIBUTE_MIN,
			            LF_CHARGEN_CUSTOM_ATTRIBUTE_MAX);
			return FALSE;
		}
		sum += career->attributes[i];
	}
	if (sum != LF_ATTRIBUTE_COUNT * LF_CHARGEN_CUSTOM_ATTRIBUTE_BASE) {
		if (out_record != NULL)
			*out_record = LF_CHARGEN_TEXT_DISTRIBUTE_STATS;
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the custom class attributes add up to %d, not %d", sum,
		            LF_ATTRIBUTE_COUNT * LF_CHARGEN_CUSTOM_ATTRIBUTE_BASE);
		return FALSE;
	}

	/* --- hit points per level (the spinner's range) --- */
	if (career->hit_points_per_level < LF_CHARGEN_CUSTOM_HP_MIN ||
	    career->hit_points_per_level > LF_CHARGEN_CUSTOM_HP_MAX) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%d hit points per level is outside %d .. %d", career->hit_points_per_level,
		            LF_CHARGEN_CUSTOM_HP_MIN, LF_CHARGEN_CUSTOM_HP_MAX);
		return FALSE;
	}

	/* --- the difficulty dagger --- */
	difficulty = lf_chargen_custom_difficulty(career);
	if (difficulty < LF_CHARGEN_CUSTOM_DIFFICULTY_MIN ||
	    difficulty > LF_CHARGEN_CUSTOM_DIFFICULTY_MAX) {
		if (out_record != NULL)
			*out_record = LF_CHARGEN_TEXT_DAGGER_IN_RED;
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the class difficulty %d is outside %d .. %d (the dagger is in the red)",
		            difficulty, LF_CHARGEN_CUSTOM_DIFFICULTY_MIN,
		            LF_CHARGEN_CUSTOM_DIFFICULTY_MAX);
		return FALSE;
	}

	/* --- the reputation box --- */
	sum = 0;
	for (i = 0; i < LF_SOCIAL_GROUP_COUNT; i++) {
		if (reputation[i] < -LF_CHARGEN_CUSTOM_REPUTATION_MAX ||
		    reputation[i] > LF_CHARGEN_CUSTOM_REPUTATION_MAX) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "reputation %d is outside -%d .. %d", reputation[i],
			            LF_CHARGEN_CUSTOM_REPUTATION_MAX, LF_CHARGEN_CUSTOM_REPUTATION_MAX);
			return FALSE;
		}
		sum += reputation[i];
	}
	if (sum != 0) {
		if (out_record != NULL)
			*out_record = LF_CHARGEN_TEXT_BALANCE_ZERO;
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the reputation adjustments must balance to zero (they add up to %d)", sum);
		return FALSE;
	}
	return TRUE;
}

/* whether @skill is one of @career's twelve */
static gboolean
career_has(
	const LfCareer *career,
	LfSkill         skill
){
	guint i;

	if (skill < 0 || skill >= LF_SKILL_COUNT)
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

/*
 * lf_chargen_custom_affinity:
 * GetClassAffinityIndex: the classic class sharing most of the custom
 * class's skills (the first on a tie, class 0 when none shares any).
 */
gint
lf_chargen_custom_affinity(
	const LfCareer *custom,
	GPtrArray      *classes
){
	gint best;
	gint best_index;
	guint i;
	guint j;

	g_return_val_if_fail(custom != NULL, 0);

	best = 0;
	best_index = 0;
	if (classes == NULL)
		return 0;
	for (i = 0; i < classes->len && i < LF_CHARGEN_CLASSIC_CLASSES; i++) {
		const LfCareer *other;
		gint affinity;

		other = (const LfCareer *)g_ptr_array_index(classes, i);
		if (other == NULL)
			continue;
		affinity = 0;
		for (j = 0; j < 3; j++) {
			if (career_has(other, custom->primary_skills[j]))
				affinity++;
			if (career_has(other, custom->major_skills[j]))
				affinity++;
		}
		for (j = 0; j < 6; j++) {
			if (career_has(other, custom->minor_skills[j]))
				affinity++;
		}
		if (affinity > best) {
			best = affinity;
			best_index = (gint)i;
		}
	}
	return best_index;
}

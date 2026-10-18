/*
 * lf-weapon-technique.c - the player's weapon techniques
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 (U12.2).  The technique table.  The idea of a technique per
 * weapon kind that costs fatigue comes from Daggerfall Online's
 * technique key (src/combat/techniques.js, MIT License, Copyright (c)
 * 2026 Lattymoy); librefall's ride the classic swing directions instead
 * of a key of their own and its numbers are its own.  See
 * docs/combat/techniques.org.
 */

#include "librefall.h"

/* a fatigue point in entity units (DFU: 64 per point shown) */
#define POINT (64)

/* one row per technique, in LfWeaponTechnique order */
typedef struct {
	const gchar *name;
	gint         fatigue;  /* on top of the swing's LF_MELEE_SWING_FATIGUE */
	gfloat       damage;
	gfloat       poise;
	gfloat       reach;
} TechniqueRow;

static const TechniqueRow rows[] = {
	{ NULL,           0,         1.0f,  1.0f,  0.0f },
	{ "Power attack", POINT * 3, 1.5f,  2.0f,  0.0f },
	{ "Lunge",        POINT * 3, 1.25f, 1.25f, 1.0f },
	{ "Sweep",        POINT * 5, 0.85f, 1.0f,  0.0f },
	{ "Stun bash",    POINT * 5, 1.0f,  3.0f,  0.0f }
};

static const TechniqueRow *
row(LfWeaponTechnique technique)
{
	if ((guint)technique >= G_N_ELEMENTS(rows))
		return &rows[0];
	return &rows[technique];
}

/* the weapon's skill: hand-to-hand bare-handed */
static LfSkill
weapon_skill(LfItem *weapon)
{
	LfItemTemplateTable *templates;

	if (weapon == NULL)
		return LF_SKILL_HAND_TO_HAND;
	templates = lf_item_get_templates(weapon);
	if (templates == NULL)
		return LF_SKILL_NONE;
	return lf_item_template_table_get_skill(templates, lf_item_get_template_index(weapon));
}

LfSwingDirection
lf_weapon_technique_get_direction(LfItem *weapon)
{
	g_return_val_if_fail(weapon == NULL || LF_IS_ITEM(weapon), LF_SWING_DIRECTION_NONE);

	switch (weapon_skill(weapon)) {
	case LF_SKILL_LONG_BLADE:
	case LF_SKILL_SHORT_BLADE:
		return LF_SWING_DIRECTION_UP;
	case LF_SKILL_AXE:
		return LF_SWING_DIRECTION_RIGHT;
	case LF_SKILL_BLUNT_WEAPON:
		return LF_SWING_DIRECTION_DOWN;
	default:
		return LF_SWING_DIRECTION_NONE;
	}
}

LfWeaponTechnique
lf_weapon_technique_choose(
	LfItem           *weapon,
	LfSwingDirection  direction,
	gboolean          charged
){
	LfSkill skill;

	g_return_val_if_fail(weapon == NULL || LF_IS_ITEM(weapon), LF_WEAPON_TECHNIQUE_NONE);

	if (!charged)
		return LF_WEAPON_TECHNIQUE_NONE;
	skill = weapon_skill(weapon);
	if (skill == LF_SKILL_ARCHERY)
		return LF_WEAPON_TECHNIQUE_NONE;
	if (direction == LF_SWING_DIRECTION_NONE)
		direction = lf_weapon_technique_get_direction(weapon);
	switch (skill) {
	case LF_SKILL_LONG_BLADE:
	case LF_SKILL_SHORT_BLADE:
		if (direction == LF_SWING_DIRECTION_UP || direction == LF_SWING_DIRECTION_UP_LEFT ||
		    direction == LF_SWING_DIRECTION_UP_RIGHT)
			return LF_WEAPON_TECHNIQUE_LUNGE;
		break;
	case LF_SKILL_AXE:
		if (direction == LF_SWING_DIRECTION_LEFT || direction == LF_SWING_DIRECTION_RIGHT)
			return LF_WEAPON_TECHNIQUE_SWEEP;
		break;
	case LF_SKILL_BLUNT_WEAPON:
		if (direction == LF_SWING_DIRECTION_DOWN)
			return LF_WEAPON_TECHNIQUE_STUN_BASH;
		break;
	default:
		break;
	}
	return LF_WEAPON_TECHNIQUE_POWER_ATTACK;
}

gint
lf_weapon_technique_get_fatigue(LfWeaponTechnique technique)
{
	return row(technique)->fatigue;
}

gfloat
lf_weapon_technique_get_damage_scale(LfWeaponTechnique technique)
{
	return row(technique)->damage;
}

gfloat
lf_weapon_technique_get_poise_scale(LfWeaponTechnique technique)
{
	return row(technique)->poise;
}

gfloat
lf_weapon_technique_get_reach_bonus(LfWeaponTechnique technique)
{
	return row(technique)->reach;
}

const gchar *
lf_weapon_technique_get_name(LfWeaponTechnique technique)
{
	return row(technique)->name;
}

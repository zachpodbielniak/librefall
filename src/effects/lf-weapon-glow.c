/*
 * lf-weapon-glow.c - the glow of an enchanted weapon in first person
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.5).  Daggerfall has no glow: the school mapping and the
 * colours are librefall's own (see lf-weapon-glow.h for the table).
 */

#include "librefall.h"

#include <math.h>

/* the school of a magic effect, NONE when it names none */
static LfSkill
effect_school(LfEffect *effect)
{
	const LfEffectProperties *props;

	if (effect == NULL)
		return LF_SKILL_NONE;
	props = lf_effect_get_properties(effect);
	if (props == NULL)
		return LF_SKILL_NONE;
	if (props->magic_skill >= LF_SKILL_DESTRUCTION && props->magic_skill <= LF_SKILL_MYSTICISM)
		return props->magic_skill;
	return LF_SKILL_NONE;
}

/* the first effect slot of a standard spell that names a school */
static LfSkill
spell_school(
	LfEffectRegistry *registry,
	gint              spell_id
){
	const LfSpellRecord *record;
	guint slot;

	record = lf_effect_registry_get_classic_spell(registry, spell_id);
	if (record == NULL)
		return LF_SKILL_NONE;
	for (slot = 0; slot < LF_SPELL_EFFECT_COUNT; slot++) {
		const LfSpellEffect *effect;
		LfSkill school;

		effect = lf_spell_record_get_effect(record, slot);
		if (effect == NULL || effect->type < 0)
			continue;
		school = effect_school(lf_effect_registry_get_template_for_record(registry, effect));
		if (school != LF_SKILL_NONE)
			return school;
	}
	return LF_SKILL_NONE;
}

/* the fixed school of a classic enchantment without a spell */
static LfSkill
type_school(LfEnchantmentType type)
{
	switch (type) {
	case LF_ENCHANTMENT_TYPE_POTENT_VS:
	case LF_ENCHANTMENT_TYPE_HEALTH_LEECH:
		return LF_SKILL_DESTRUCTION;
	case LF_ENCHANTMENT_TYPE_REGENS_HEALTH:
	case LF_ENCHANTMENT_TYPE_REPAIRS_OBJECTS:
		return LF_SKILL_RESTORATION;
	case LF_ENCHANTMENT_TYPE_FEATHER_WEIGHT:
	case LF_ENCHANTMENT_TYPE_INCREASED_WEIGHT_ALLOWANCE:
	case LF_ENCHANTMENT_TYPE_STRENGTHENS_ARMOR:
		return LF_SKILL_ALTERATION;
	case LF_ENCHANTMENT_TYPE_GOOD_REP_WITH:
		return LF_SKILL_ILLUSION;
	case LF_ENCHANTMENT_TYPE_VAMPIRIC_EFFECT:
	case LF_ENCHANTMENT_TYPE_ABSORBS_SPELLS:
	case LF_ENCHANTMENT_TYPE_EXTRA_SPELL_PTS:
	case LF_ENCHANTMENT_TYPE_SOUL_BOUND:
		return LF_SKILL_MYSTICISM;
	case LF_ENCHANTMENT_TYPE_ENHANCES_SKILL:
	case LF_ENCHANTMENT_TYPE_IMPROVES_TALENTS:
		return LF_SKILL_THAUMATURGY;
	default:
		/* drawbacks and the artifacts' special effect do not glow */
		return LF_SKILL_NONE;
	}
}

LfSkill
lf_weapon_glow_get_school(
	LfItem           *item,
	LfEffectRegistry *registry
){
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM(item), LF_SKILL_NONE);
	g_return_val_if_fail(registry == NULL || LF_IS_EFFECT_REGISTRY(registry), LF_SKILL_NONE);

	if (registry == NULL)
		registry = lf_effect_registry_get_default();

	/* --- classic enchantments, in their order --- */
	count = lf_item_get_enchantment_count(item);
	for (i = 0; i < count; i++) {
		LfSkill school;
		gint type;
		gint param;

		if (!lf_item_get_enchantment(item, i, &type, &param))
			continue;
		switch ((LfEnchantmentType)type) {
		case LF_ENCHANTMENT_TYPE_CAST_WHEN_USED:
		case LF_ENCHANTMENT_TYPE_CAST_WHEN_HELD:
		case LF_ENCHANTMENT_TYPE_CAST_WHEN_STRIKES:
			school = registry != NULL ? spell_school(registry, param) : LF_SKILL_NONE;
			break;
		default:
			school = type_school((LfEnchantmentType)type);
			break;
		}
		if (school != LF_SKILL_NONE)
			return school;
	}

	/* --- custom enchantments: their effects' schools --- */
	count = lf_item_get_custom_enchantment_count(item);
	for (i = 0; i < count && registry != NULL; i++) {
		const gchar *key;
		LfSkill school;

		key = NULL;
		if (!lf_item_get_custom_enchantment(item, i, &key, NULL) || key == NULL)
			continue;
		school = effect_school(lf_effect_registry_get_template(registry, key));
		if (school != LF_SKILL_NONE)
			return school;
	}
	return LF_SKILL_NONE;
}

gboolean
lf_weapon_glow_get_color(
	LfSkill  school,
	gfloat  *rgb
){
	static const gfloat colors[6][3] = {
		{ 1.00f, 0.38f, 0.16f },   /* Destruction: embers */
		{ 0.40f, 1.00f, 0.50f },   /* Restoration: green */
		{ 0.78f, 0.42f, 1.00f },   /* Illusion: violet */
		{ 0.35f, 0.62f, 1.00f },   /* Alteration: blue */
		{ 1.00f, 0.85f, 0.32f },   /* Thaumaturgy: gold */
		{ 0.38f, 0.95f, 1.00f }    /* Mysticism: cyan */
	};
	gint index;

	g_return_val_if_fail(rgb != NULL, FALSE);

	if (school < LF_SKILL_DESTRUCTION || school > LF_SKILL_MYSTICISM) {
		rgb[0] = 0.0f;
		rgb[1] = 0.0f;
		rgb[2] = 0.0f;
		return FALSE;
	}
	index = (gint)school - (gint)LF_SKILL_DESTRUCTION;
	rgb[0] = colors[index][0];
	rgb[1] = colors[index][1];
	rgb[2] = colors[index][2];
	return TRUE;
}

gfloat
lf_weapon_glow_pulse(gdouble time)
{
	gdouble phase;

	if (!isfinite(time))
		time = 0.0;
	phase = fmod(time, (gdouble)LF_WEAPON_GLOW_PERIOD) / (gdouble)LF_WEAPON_GLOW_PERIOD;
	return LF_WEAPON_GLOW_MIN_ALPHA + (LF_WEAPON_GLOW_MAX_ALPHA - LF_WEAPON_GLOW_MIN_ALPHA) *
	       (gfloat)(0.5 + 0.5 * sin(phase * 2.0 * G_PI));
}

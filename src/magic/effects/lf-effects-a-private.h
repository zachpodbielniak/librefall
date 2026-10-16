/*
 * lf-effects-a-private.h - helpers of the Destruction and Restoration effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U5.2a (m5-effects-a).  Not installed and not introspected.  Shared by
 * lf-effects-destruction.c and lf-effects-restoration.c, and visible to
 * the hermetic tests (tests/test-effects-a.c) the way the other private
 * headers of librefall are.
 *
 * Ports of Daggerfall Unity (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity):
 * EntityEffect.cs (PlayerAggro), DaggerfallEntityBehaviour.cs
 * (DamageFatigueFromSource, HandleAttackFromSource),
 * Effects/Destruction/DrainEffect.cs and VampiricFortifyEffect.cs.
 */

#ifndef LF_EFFECTS_A_PRIVATE_H
#define LF_EFFECTS_A_PRIVATE_H

#include "librefall.h"
#include "magic/effects/lf-effects-private.h"

G_BEGIN_DECLS

/* HUD messages of the two schools (DFU TextManager keys in brackets) */
#define LF_EFFECTS_A_MSG_DRAINED       "You feel drained."      /* youFeelDrained */
#define LF_EFFECTS_A_MSG_REGENERATING  "You are regenerating."  /* youAreRegenerating */

/*
 * LF_EFFECTS_A_VAMPIRIC_LINK_DISTANCE:
 * Metres beyond which a vampiric fortify link breaks (DFU
 * VampiricFortifyEffect.maxLinkDistance).
 */
#define LF_EFFECTS_A_VAMPIRIC_LINK_DISTANCE (25.0f)

/*
 * lf_effects_a_handle_attack:
 * DFU HandleAttackFromSource as far as librefall has the systems: an
 * enemy hit by the player's magic turns hostile and targets the player.
 * Crimes against town people and Azura's Star arrive with M6 and later.
 */
void
lf_effects_a_handle_attack(
	LfEntity *host,
	LfEntity *caster
);

/*
 * lf_effects_a_player_aggro:
 * DFU BaseEntityEffect.PlayerAggro: lf_effects_a_handle_attack() on the
 * effect's host when its caster is the player.
 */
void
lf_effects_a_player_aggro(LfEffect *effect);

/*
 * lf_effects_a_damage_fatigue:
 * DFU DamageFatigueFromSource(effect, amount, assignMultiplier): a host
 * that is neither the player nor a hostile enemy takes nothing; otherwise
 * fatigue drops by @amount (times LF_FORMULAS_FATIGUE_MULTIPLIER with
 * @multiplier) and the attack is handled.
 */
void
lf_effects_a_damage_fatigue(
	LfEffect *effect,
	gint      amount,
	gboolean  multiplier
);

/*
 * lf_effects_a_drain_get_magnitude:
 * The accumulated magnitude of a drain or transfer (DFU
 * DrainEffect.Magnitude); 0 for any other effect.
 */
gint
lf_effects_a_drain_get_magnitude(LfEffect *effect);

/*
 * lf_effects_a_get_stat:
 * The attribute a drain, transfer, vampiric fortify, fortify or
 * attribute heal works on; -1 for any other effect.
 */
gint
lf_effects_a_get_stat(LfEffect *effect);

/* the Restoration half of lf_effects_a_get_stat() (fortify, heal) */
G_GNUC_INTERNAL gint
lf_effects_a_restoration_get_stat(LfEffect *effect);

/*
 * LfEffectsARow:
 * The DFU SetProperties() of one effect class as data: key, classic
 * group and subgroup (LF_EFFECTS_A_NO_CLASSIC_KEY: none), the short
 * English group names, TEXT.RSC records, components, allowed targets,
 * elements and stations, the school skill, the three cost triples
 * (cost A, cost B, gold offset; all 0: not set) and the attribute of the
 * stat effects (-1 for none).
 */
typedef struct {
	const gchar      *key;
	guint             group;
	guint             subgroup;
	const gchar      *group_name;
	const gchar      *subgroup_name;
	gint              spellmaker_text;
	gint              spellbook_text;
	gboolean          show_spell_icon;
	gboolean          support_duration;
	gboolean          support_chance;
	gboolean          support_magnitude;
	LfChanceFunction  chance_function;
	guint             allowed_targets;
	guint             allowed_elements;
	guint             allowed_stations;
	LfSkill           magic_skill;
	gfloat            duration_costs[3];
	gfloat            chance_costs[3];
	gfloat            magnitude_costs[3];
	gint              stat;
} LfEffectsARow;

/* LfEffectsARow.group of an effect without a classic key */
#define LF_EFFECTS_A_NO_CLASSIC_KEY (G_MAXUINT)

/* fills the effect's properties from @row (DFU SetProperties) */
G_GNUC_INTERNAL void
lf_effects_a_apply_row(
	LfEffect            *effect,
	const LfEffectsARow *row
);

/*
 * LF_EFFECTS_A_LEAF:
 * Defines one concrete effect class TN (type function t_n_get_type)
 * deriving from PARENT_TYPE (instance struct ParentName): its class init
 * calls CLASS_FN(LfEffectClass *) and its instance init
 * INIT_FN(LfEffect *, const LfEffectsARow *) with ROW.
 */
#define LF_EFFECTS_A_LEAF(TN, t_n, T_N, PARENT_TYPE, ParentName, CLASS_FN, INIT_FN, ROW) \
	G_DECLARE_FINAL_TYPE(TN, t_n, LF, T_N, ParentName)                                   \
	struct _##TN {                                                                         \
		ParentName parent_instance;                                                        \
	};                                                                                     \
	G_DEFINE_FINAL_TYPE(TN, t_n, PARENT_TYPE)                                              \
	static void                                                                            \
	t_n##_class_init(TN##Class *klass)                                                     \
	{                                                                                      \
		CLASS_FN(LF_EFFECT_CLASS(klass));                                                  \
	}                                                                                      \
	static void                                                                            \
	t_n##_init(TN *self)                                                                   \
	{                                                                                      \
		INIT_FN(LF_EFFECT(self), &(ROW));                                                  \
	}

/* --- VampiricFortifyEffect (no DFU effect implements it yet) --- */

#define LF_TYPE_VAMPIRIC_FORTIFY_EFFECT (lf_vampiric_fortify_effect_get_type())
G_DECLARE_DERIVABLE_TYPE(LfVampiricFortifyEffect, lf_vampiric_fortify_effect, LF,
                         VAMPIRIC_FORTIFY_EFFECT, LfIncumbentEffect)

/*
 * LfVampiricFortifyEffectClass:
 * DFU's abstract VampiricFortifyEffect: a subclass names its attribute
 * in its instance init (lf_vampiric_fortify_effect_set_stat()) and fills
 * the properties.  The host is drained by the magnitude and the player
 * caster fortified by it (direct modifiers every magic round) while the
 * caster stays within LF_EFFECTS_A_VAMPIRIC_LINK_DISTANCE.
 */
struct _LfVampiricFortifyEffectClass {
	LfIncumbentEffectClass parent_class;

	gpointer padding[4];
};

/* sets the attribute of the link (subclass instance init) */
void
lf_vampiric_fortify_effect_set_stat(
	LfVampiricFortifyEffect *self,
	LfAttribute              stat
);

/* the attribute of the link, -1 for none */
gint
lf_vampiric_fortify_effect_get_stat(LfVampiricFortifyEffect *self);

/* the caster's modifier of @stat sent every magic round */
gint
lf_vampiric_fortify_effect_get_caster_mod(
	LfVampiricFortifyEffect *self,
	LfAttribute              stat
);

/* TRUE while the link holds (DFU forcedRoundsRemaining 1) */
gboolean
lf_vampiric_fortify_effect_is_linked(LfVampiricFortifyEffect *self);

G_END_DECLS

#endif /* LF_EFFECTS_A_PRIVATE_H */

/*
 * lf-effects-c-private.h - helpers of the Enchanting, Special, Diseases
 *                          and Poisons effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U5.2c (m5-effects-c).  Not installed and not introspected.  Shared by
 * lf-effects-enchanting.c, lf-effects-special.c, lf-effects-diseases.c
 * and lf-effects-poisons.c, and visible to the hermetic tests
 * (tests/test-effects-c.c) and to the other M5 units the way the other
 * private headers of librefall are: the item unit (U5.5) maps classic
 * artifact enchantments with lf_effects_c_artifact_key(), Morph Self
 * (U5.2b) shapechanges a lycanthrope with lf_effects_c_morph_self().
 *
 * Ports of Daggerfall Unity (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity):
 * PlayerEnterExit.cs (IsPlayerInSunlight, IsPlayerInHolyPlace),
 * PlayerGPS.cs (GetNearbyObjects), DaggerfallUnityItem.cs
 * (LowerCondition), FormulaHelper.cs (OnMonsterHit, InflictDisease,
 * InflictPoison, FatigueDamage) and EntityEffectManager.cs
 * (GetRacialOverrideEffect, LycanthropyType, EndVampirism ...).
 */

#ifndef LF_EFFECTS_C_PRIVATE_H
#define LF_EFFECTS_C_PRIVATE_H

#include "librefall.h"
#include "magic/effects/lf-effects-private.h"

G_BEGIN_DECLS

/* --- HUD messages (DFU TextManager keys in brackets) --- */

#define LF_EFFECTS_C_MSG_SOMEWHAT_BAD     "You feel somewhat bad."              /* youFeelSomewhatBad */
#define LF_EFFECTS_C_MSG_NO_MONSTERS      "There are no monsters nearby."       /* noMonstersNearby */
#define LF_EFFECTS_C_MSG_ONCE_PER_DAY     "Can only be cast once per day..."    /* canOnlyCastOncePerDay */
#define LF_EFFECTS_C_MSG_DREAM_OF_MOON    "You dream, once again, of the moon..." /* youDreamOfTheMoon */
#define LF_EFFECTS_C_MSG_HUNT_INNOCENT    "You feel the need to hunt the innocent..." /* youNeedToHuntTheInnocent */
#define LF_EFFECTS_C_MSG_SOUL_RELEASED    "The soul is released."               /* TEXT.RSC 32 in DFU */
#define LF_EFFECTS_C_MSG_NO_SOUL          "There is no soul to release."        /* TEXT.RSC 20 in DFU */

/* --- keys of this unit's effects --- */

/* Enchanting: DFU EnchantmentTypes names */
#define LF_EFFECT_KEY_CAST_WHEN_USED              "CastWhenUsed"
#define LF_EFFECT_KEY_CAST_WHEN_HELD              "CastWhenHeld"
#define LF_EFFECT_KEY_CAST_WHEN_STRIKES           "CastWhenStrikes"
#define LF_EFFECT_KEY_EXTRA_SPELL_PTS             "ExtraSpellPts"
#define LF_EFFECT_KEY_POTENT_VS                   "PotentVs"
#define LF_EFFECT_KEY_REGENS_HEALTH               "RegensHealth"
#define LF_EFFECT_KEY_VAMPIRIC_EFFECT             "VampiricEffect"
#define LF_EFFECT_KEY_INCREASED_WEIGHT_ALLOWANCE  "IncreasedWeightAllowance"
#define LF_EFFECT_KEY_REPAIRS_OBJECTS             "RepairsObjects"
#define LF_EFFECT_KEY_ABSORBS_SPELLS              "AbsorbsSpells"
#define LF_EFFECT_KEY_ENHANCES_SKILL              "EnhancesSkill"
#define LF_EFFECT_KEY_FEATHER_WEIGHT              "FeatherWeight"
#define LF_EFFECT_KEY_STRENGTHENS_ARMOR           "StrengthensArmor"
#define LF_EFFECT_KEY_IMPROVES_TALENTS            "ImprovesTalents"
#define LF_EFFECT_KEY_GOOD_REP_WITH               "GoodRepWith"
#define LF_EFFECT_KEY_SOUL_BOUND                  "SoulBound"
#define LF_EFFECT_KEY_ITEM_DETERIORATES           "ItemDeteriorates"
#define LF_EFFECT_KEY_USER_TAKES_DAMAGE           "UserTakesDamage"
#define LF_EFFECT_KEY_LOW_DAMAGE_VS               "LowDamageVs"
#define LF_EFFECT_KEY_HEALTH_LEECH                "HealthLeech"
#define LF_EFFECT_KEY_BAD_REACTIONS_FROM          "BadReactionsFrom"
#define LF_EFFECT_KEY_EXTRA_WEIGHT                "ExtraWeight"
#define LF_EFFECT_KEY_WEAKENS_ARMOR               "WeakensArmor"
#define LF_EFFECT_KEY_BAD_REP_WITH                "BadRepWith"

/* Special: the artifact powers are keyed by DFU ArtifactsSubTypes names */
#define LF_EFFECT_KEY_MASQUE_OF_CLAVICUS   "Masque_of_Clavicus"
#define LF_EFFECT_KEY_MEHRUNES_RAZOR       "Mehrunes_Razor"
#define LF_EFFECT_KEY_MACE_OF_MOLAG_BAL    "Mace_of_Molag_Bal"
#define LF_EFFECT_KEY_SANGUINE_ROSE        "Sanguine_Rose"
#define LF_EFFECT_KEY_OGHMA_INFINIUM       "Oghma_Infinium"
#define LF_EFFECT_KEY_WABBAJACK            "Wabbajack"
#define LF_EFFECT_KEY_RING_OF_NAMIRA       "Ring_of_Namira"
#define LF_EFFECT_KEY_SKULL_OF_CORRUPTION  "Skull_of_Corruption"
#define LF_EFFECT_KEY_AZURAS_STAR          "Azuras_Star"

/* DFU ArtifactsSubTypes numbers (classic parameter of special artifact
 * enchantments) the effects and the queries use */
#define LF_EFFECTS_C_ARTIFACT_HIRCINE_RING (3)
#define LF_EFFECTS_C_ARTIFACT_AZURAS_STAR  (9)
#define LF_EFFECTS_C_ARTIFACT_COUNT        (23)

/* DFU VampireClans (regional vampire faction ids) */
#define LF_EFFECTS_C_CLAN_LYREZI   (153)
#define LF_EFFECTS_C_CLAN_ANTHOTIS (157)

/* the trapped soul mobile ids SoulBound knows (DFU monsterIDCount) */
#define LF_EFFECTS_C_SOUL_COUNT (43)

/*
 * lf_effects_c_artifact_key:
 * The effect key of a classic special artifact enchantment's parameter
 * (DFU `((ArtifactsSubTypes)param).ToString()`), or NULL for an artifact
 * without an effect of its own (its other enchantments carry it).
 */
const gchar *
lf_effects_c_artifact_key(gint subtype);

/* the spellbook tags of the curse spells (DFU vampireSpellTag, lycanthropySpellTag) */
#define LF_EFFECTS_C_VAMPIRE_SPELL_TAG     "vampire"
#define LF_EFFECTS_C_LYCANTHROPY_SPELL_TAG "lycanthrope"

/* --- the game around an effect --- */

/*
 * lf_effects_c_set_attached_session:
 * Remembers @session (weak) for payloads and item maker settings that run
 * on templates; lf_effects_attach() calls it.
 */
void
lf_effects_c_set_attached_session(LfSession *session);

/*
 * lf_effects_c_get_session:
 * The session of @manager, else the session lf_effects_attach() last saw
 * (enchantment payloads and the item maker's settings run on templates,
 * which have no manager).  (transfer none) (nullable)
 */
LfSession *
lf_effects_c_get_session(LfEffectManager *manager);

/*
 * lf_effects_c_classic_minute:
 * Minutes since the classic epoch on the session's clock (DFU
 * ToClassicDaggerfallTime), 0 without a session.
 */
guint32
lf_effects_c_classic_minute(LfEffectManager *manager);

/*
 * lf_effects_c_magic_rounds:
 * DFU EntityEffectBroker.MagicRoundsSinceStartup: lf_magic_get_rounds()
 * of the session, 0 without one.
 */
guint
lf_effects_c_magic_rounds(LfEffectManager *manager);

/* the player is inside a dungeon or building (DFU IsPlayerInside) */
gboolean
lf_effects_c_is_inside(LfEffectManager *manager);

/* in a dungeon (DFU WorldContext.Dungeon) */
gboolean
lf_effects_c_in_dungeon(LfEffectManager *manager);

/* night on the session's clock (DFU WorldTime.Now.IsNight) */
gboolean
lf_effects_c_is_night(LfEffectManager *manager);

/* day outside (DFU PlayerEnterExit.IsPlayerInSunlight) */
gboolean
lf_effects_c_in_sunlight(LfEffectManager *manager);

/*
 * lf_effects_c_in_holy_place:
 * DFU PlayerEnterExit.IsPlayerInHolyPlace: inside a temple, or a building
 * of the Fighter Trainers (faction 849) according to the RMB block.
 */
gboolean
lf_effects_c_in_holy_place(LfEffectManager *manager);

/*
 * lf_effects_c_moon_phase:
 * TRUE when Masser or Secunda shows @phase (DFU MassarLunarPhase /
 * SecundaLunarPhase); a half moon matches both half phases.
 */
gboolean
lf_effects_c_moon_phase(
	LfEffectManager *manager,
	LfLunarPhase     phase
);

/* filters of lf_effects_c_nearby() (DFU PlayerGPS.NearbyObjectFlags) */
typedef enum {
	LF_EFFECTS_C_NEARBY_ENEMY    = 1 << 0,
	LF_EFFECTS_C_NEARBY_UNDEAD   = 1 << 1,
	LF_EFFECTS_C_NEARBY_DAEDRA   = 1 << 2,
	LF_EFFECTS_C_NEARBY_HUMANOID = 1 << 3,
	LF_EFFECTS_C_NEARBY_ANIMAL   = 1 << 4
} LfEffectsCNearby;

/*
 * lf_effects_c_nearby:
 * DFU PlayerGPS.GetNearbyObjects around the host of @manager: living
 * enemies of the session's entity manager within @radius metres that
 * match every bit of @filter (undead, daedra, humanoid by the enemy's
 * mobile affinity; humanoid also every class enemy), never the host.
 * (transfer container) (element-type LfEntity), empty without a session.
 */
GPtrArray *
lf_effects_c_nearby(
	LfEffectManager *manager,
	gfloat           radius,
	guint            filter
);

/* the enemy's mobile affinity, NONE for anything that is not an enemy */
LfMobileAffinity
lf_effects_c_affinity(LfEntity *entity);

/*
 * lf_effects_c_lower_condition:
 * DFU DaggerfallUnityItem.LowerCondition: @amount condition off @item;
 * at 0 an item of @owner's inventory breaks: the "breaks" payloads run
 * (lf_enchant_do_payloads()), and it leaves the inventory and the
 * equipment.
 */
void
lf_effects_c_lower_condition(
	LfItem   *item,
	gint      amount,
	LfEntity *owner
);

/*
 * lf_effects_c_assign_classic_spell:
 * The building block of the cast-when enchantments: SPELLS.STD spell
 * @spell_id as a bundle of @bundle_type cast by @caster (the item's
 * user), assigned to @target_manager with @flags.  @from_item becomes the
 * bundle's equipped item (held bundles), @by_item its casting item.
 * Returns the live bundle, NULL when nothing landed or the spell is
 * unknown.  (transfer none)
 */
LfLiveBundle *
lf_effects_c_assign_classic_spell(
	LfEffectManager *target_manager,
	gint             spell_id,
	LfBundleType     bundle_type,
	LfEntity        *caster,
	LfItem          *from_item,
	LfItem          *by_item,
	guint            runtime_flags,
	guint            flags
);

/* --- enchantment settings (lf-effects-enchanting.c) --- */

/*
 * lf_effects_c_enchantment_cost:
 * The item maker cost of enchantment @key with classic parameter @param
 * (enchantment-effects.yaml), 0 when unknown.
 */
gint
lf_effects_c_enchantment_cost(
	const gchar *key,
	gint         param
);

/*
 * lf_effects_c_make_enchantment:
 * One LfEnchantmentSettings of @key with its classic type, parameter,
 * names and cost from the table.  (transfer full)
 */
LfEnchantmentSettings *
lf_effects_c_make_enchantment(
	const gchar       *key,
	LfEnchantmentType  classic_type,
	gint               classic_param,
	const gchar       *primary,
	const gchar       *secondary
);

/* --- the special state (lf-effects-special.c) --- */

/*
 * lf_effects_c_get_racial_override:
 * DFU GetRacialOverrideEffect: the running incumbent vampirism or
 * lycanthropy curse of @manager.  (transfer none) (nullable)
 */
LfEffect *
lf_effects_c_get_racial_override(LfEffectManager *manager);

/*
 * lf_effects_c_morph_self:
 * DFU LycanthropyEffect.MorphSelf: a lycanthrope changes between beast
 * and human form (once per day into the beast unless @force or Hircine's
 * Ring); health refills.  Returns TRUE when the form changed.
 */
gboolean
lf_effects_c_morph_self(
	LfEffectManager *manager,
	gboolean         force
);

/* lycanthropy: the host killed an innocent and is sated (DFU UpdateSatiation) */
void
lf_effects_c_lycanthrope_sate(LfEffectManager *manager);

/* lycanthropy: the urge to kill is rising (DFU NeedToKill) */
gboolean
lf_effects_c_lycanthrope_needs_to_kill(LfEffectManager *manager);

/* vampirism: the thirst is sated from now (DFU UpdateSatiation) */
void
lf_effects_c_vampire_feed(LfEffectManager *manager);

/* vampirism: fed within a day (DFU IsSatiated); FALSE for non-vampires */
gboolean
lf_effects_c_vampire_is_sated(LfEffectManager *manager);

/* vampirism: the clan (DFU VampireClans), 0 for non-vampires */
gint
lf_effects_c_vampire_clan(LfEffectManager *manager);

/* lycanthropy: the curse's kind (set by the infection that deployed it) */
void
lf_effects_c_set_lycanthropy_type(
	LfEffectManager *manager,
	LfLycanthropy    type
);

/*
 * lf_effects_c_azuras_star_equipped:
 * DFU PlayerEntity.IsAzurasStarEquipped: the star's held effect runs on
 * the host (soul trap fills the star instead of a soul gem).
 */
gboolean
lf_effects_c_azuras_star_equipped(LfEffectManager *manager);

/*
 * lf_effects_c_reaction_mod:
 * DFU PlayerEntity.GetReactionMod as the live effects make it this round
 * (Masque of Clavicus, Good / Bad Rep With) for social group @group
 * (DFU FactionFile.SocialGroups 0 .. 10); 0 for other hosts.  NPC
 * reactions (M6) add it.
 */
gint
lf_effects_c_reaction_mod(
	LfEffectManager *manager,
	gint             group
);

/* drops the enemies Wabbajack replaced (kept referenced until then) */
void
lf_effects_c_release_replaced(void);

/*
 * lf_effects_c_weapon_hit:
 * DFU RacialOverrideEffect.OnWeaponHitEntity for the player's curse: a
 * vampire feeds, a lycanthrope that killed an innocent is sated.
 */
void
lf_effects_c_weapon_hit(
	LfEffectManager *manager,
	LfEntity        *target
);

/* --- infections (lf-effects-diseases.c) --- */

/*
 * lf_effects_c_inflict_disease:
 * DFU FormulaHelper.InflictDisease: only the player above level 1, after
 * a disease saving throw, catches a random disease of @list.  Returns
 * TRUE when a disease bundle landed.
 */
gboolean
lf_effects_c_inflict_disease(
	LfEntity        *target,
	const LfDisease *list,
	guint            n_list
);

/*
 * lf_effects_c_inflict_poison:
 * DFU FormulaHelper.InflictPoison: immune careers and races resist; a
 * poison saving throw (unless @bypass_resistance); a target above level 1
 * gets the poison bundle.  Returns TRUE when it landed.
 */
gboolean
lf_effects_c_inflict_poison(
	LfEntity *attacker,
	LfEntity *target,
	LfPoison  poison,
	gboolean  bypass_resistance
);

/*
 * lf_effects_c_on_monster_hit:
 * DFU FormulaHelper.OnMonsterHit: what a monster's hit of @damage does
 * beyond the damage (diseases, paralysis, fatigue, the special
 * infections), from diseases.yaml.
 */
void
lf_effects_c_on_monster_hit(
	LfEntity *attacker,
	LfEntity *target,
	gint      damage
);

/* the vampire clan a vampirism infection recorded (DFU InfectionVampireClan) */
gint
lf_effects_c_infection_clan(LfEffect *infection);

/* the lycanthropy a werewolf or wereboar infection carries (DFU InfectionType) */
LfLycanthropy
lf_effects_c_infection_lycanthropy(LfEffect *infection);

/*
 * lf_effects_c_disease_get_days_left:
 * Days of symptoms left of a disease effect (DFU DaysOfSymptomsLeft),
 * -1 for any other effect.
 */
gint
lf_effects_c_disease_get_days_left(LfEffect *effect);

/* DFU DiseaseEffect.IncubationOver; FALSE for other effects */
gboolean
lf_effects_c_disease_incubation_over(LfEffect *effect);

/* DFU DiseaseEffect.CureDisease: the disease ends at the next round */
void
lf_effects_c_disease_cure(LfEffect *effect);

/* the classic disease of a disease effect, LF_DISEASE_NONE otherwise */
LfDisease
lf_effects_c_disease_get_type(LfEffect *effect);

/* poison states (DFU PoisonEffect.PoisonStates) */
typedef enum {
	LF_EFFECTS_C_POISON_WAITING,
	LF_EFFECTS_C_POISON_ACTIVE,
	LF_EFFECTS_C_POISON_COMPLETE
} LfEffectsCPoisonState;

/* the state of a poison effect, COMPLETE for other effects */
LfEffectsCPoisonState
lf_effects_c_poison_get_state(LfEffect *effect);

/* minutes left before (waiting) or of (active) the poison, 0 otherwise */
gint
lf_effects_c_poison_get_minutes(LfEffect *effect);

/* DFU PoisonEffect.CurePoison */
void
lf_effects_c_poison_cure(LfEffect *effect);

/* DFU PoisonEffect.IsDrug */
gboolean
lf_effects_c_poison_is_drug(LfEffect *effect);

/*
 * lf_effects_c_create_infection:
 * DFU CreateVampirismDisease / CreateLycanthropyDisease: the stage one
 * disease bundle of @key cast by the host.  (transfer full)
 */
LfEffectBundle *
lf_effects_c_create_infection(
	LfEffectManager *manager,
	const gchar     *key
);

/* --- tables --- */

/* an integer of @table at @path, @fallback when missing */
gint
lf_effects_c_table_int(
	const gchar *table,
	const gchar *path,
	gint         fallback
);

/* a number of @table at @path (integers convert), @fallback when missing */
gdouble
lf_effects_c_table_double(
	const gchar *table,
	const gchar *path,
	gdouble      fallback
);

/*
 * lf_effects_c_table_ints:
 * The integer sequence of @table at @path.  (transfer full), empty when
 * missing.
 */
GArray *
lf_effects_c_table_ints(
	const gchar *table,
	const gchar *path
);

G_END_DECLS

#endif /* LF_EFFECTS_C_PRIVATE_H */

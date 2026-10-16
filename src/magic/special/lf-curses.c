/*
 * lf-curses.c - vampirism and lycanthropy gameplay around the curse effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 lane special (M11 U11.2).  Ported from Daggerfall Unity (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop):
 * VampirismInfection.ProgressDisease / DeployFullBlownVampirism /
 * GetRandomCemetery, LycanthropyInfection.ProgressDisease,
 * VampirismEffect (CheckStartRest, CheckFastTravel, StartQuest,
 * CureVampirism, GetCustomHeadImageData,
 * GetCustomPaperDollBackgroundTexture,
 * GetCustomRaceGenderAttackSoundData), LycanthropyEffect (the suppress
 * properties, SetFPSWeapon, OnWeaponHitEntity, StartQuest, the head and
 * background), PlayerEntity (AssignPlayerVampireSpells,
 * AssignPlayerLycanthropySpell, StartRacialOverrideQuest and its 38 / 84
 * day clock, PreviousVampireClan), FormulaHelper.GetVampireClan and the
 * quest action CurePcDisease.  See docs/magic/curses.org.
 *
 * The curse effects (U5.2c) run their own clocks; this keeper only
 * watches them from the session tick, so it needs no hook into the
 * effect manager.  What a tick notices:
 *
 *   infection appears      remember its key and the region (clan)
 *   infection dreamed      request the dream video once
 *   infection gone         forget it (cured, or the curse took over)
 *   curse appears          with a remembered infection of that curse:
 *                          the transformation (vampire: clan of the
 *                          region of infection, death video, cemetery,
 *                          record 401); always: "transformed"
 *   curse gone             forget it
 *   38 / 84 day marks      racial and cure quests
 */

#include "librefall.h"
#include "magic/special/lf-curses.h"
#include "magic/effects/lf-effects-c-private.h"
#include "magic/effects/lf-effects-special-private.h"

#include <string.h>

/* minutes of a day and the dusk hour (DaggerfallDateTime) */
#define MINUTES_PER_DAY (1440u)

/* the paper doll background's cut (DFU backgroundSubRect) */
#define PAPER_DOLL_X      (8)
#define PAPER_DOLL_Y      (7)
#define PAPER_DOLL_WIDTH  (110)
#define PAPER_DOLL_HEIGHT (184)

/* FactionFile.FactionTypes.Province */
#define FACTION_TYPE_PROVINCE (7)

G_DEFINE_ENUM_TYPE(LfCurse, lf_curse,
	G_DEFINE_ENUM_VALUE(LF_CURSE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_CURSE_VAMPIRE, "vampire"),
	G_DEFINE_ENUM_VALUE(LF_CURSE_WEREWOLF, "werewolf"),
	G_DEFINE_ENUM_VALUE(LF_CURSE_WEREBOAR, "wereboar"))

G_DEFINE_ENUM_TYPE(LfCurseStage, lf_curse_stage,
	G_DEFINE_ENUM_VALUE(LF_CURSE_STAGE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_CURSE_STAGE_INFECTED, "infected"),
	G_DEFINE_ENUM_VALUE(LF_CURSE_STAGE_DREAMED, "dreamed"),
	G_DEFINE_ENUM_VALUE(LF_CURSE_STAGE_CURSED, "cursed"))

G_DEFINE_ENUM_TYPE(LfVampireClan, lf_vampire_clan,
	G_DEFINE_ENUM_VALUE(LF_VAMPIRE_CLAN_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_VAMPIRE_CLAN_VRASETH, "vraseth"),
	G_DEFINE_ENUM_VALUE(LF_VAMPIRE_CLAN_HAARVENU, "haarvenu"),
	G_DEFINE_ENUM_VALUE(LF_VAMPIRE_CLAN_THRAFEY, "thrafey"),
	G_DEFINE_ENUM_VALUE(LF_VAMPIRE_CLAN_LYREZI, "lyrezi"),
	G_DEFINE_ENUM_VALUE(LF_VAMPIRE_CLAN_MONTALION, "montalion"),
	G_DEFINE_ENUM_VALUE(LF_VAMPIRE_CLAN_KHULARI, "khulari"),
	G_DEFINE_ENUM_VALUE(LF_VAMPIRE_CLAN_GARLYTHI, "garlythi"),
	G_DEFINE_ENUM_VALUE(LF_VAMPIRE_CLAN_ANTHOTIS, "anthotis"),
	G_DEFINE_ENUM_VALUE(LF_VAMPIRE_CLAN_SELENU, "selenu"))

G_DEFINE_ENUM_TYPE(LfCurseRefusal, lf_curse_refusal,
	G_DEFINE_ENUM_VALUE(LF_CURSE_REFUSAL_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_CURSE_REFUSAL_NOT_SATED, "not-sated"),
	G_DEFINE_ENUM_VALUE(LF_CURSE_REFUSAL_SUNLIGHT, "sunlight"),
	G_DEFINE_ENUM_VALUE(LF_CURSE_REFUSAL_SHAPECHANGED, "shapechanged"))

/* ------------------------------------------------------------------ */
/* queries on an effect manager                                         */

/* the infection key of @curse */
static const gchar *
infection_key(LfCurse curse)
{
	switch (curse) {
	case LF_CURSE_VAMPIRE:
		return LF_EFFECT_KEY_VAMPIRISM_INFECTION;
	case LF_CURSE_WEREWOLF:
		return LF_EFFECT_KEY_WEREWOLF_INFECTION;
	case LF_CURSE_WEREBOAR:
		return LF_EFFECT_KEY_WEREBOAR_INFECTION;
	case LF_CURSE_NONE:
	default:
		return NULL;
	}
}

/* the curse an infection key leads to */
static LfCurse
curse_of_infection(const gchar *key)
{
	if (g_strcmp0(key, LF_EFFECT_KEY_VAMPIRISM_INFECTION) == 0)
		return LF_CURSE_VAMPIRE;
	if (g_strcmp0(key, LF_EFFECT_KEY_WEREWOLF_INFECTION) == 0)
		return LF_CURSE_WEREWOLF;
	if (g_strcmp0(key, LF_EFFECT_KEY_WEREBOAR_INFECTION) == 0)
		return LF_CURSE_WEREBOAR;
	return LF_CURSE_NONE;
}

/*
 * running_infection:
 * The host's stage one infection that still runs (a cured or completed
 * one keeps its incumbent until the next round: those do not count).
 */
static LfEffect *
running_infection(
	LfEffectManager *manager,
	LfCurse         *out_curse
){
	static const LfCurse curses[] = { LF_CURSE_VAMPIRE, LF_CURSE_WEREWOLF, LF_CURSE_WEREBOAR };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(curses); i++) {
		LfEffect *effect;

		effect = lf_effect_manager_find_incumbent(manager, infection_key(curses[i]));
		if (effect == NULL || lf_effect_get_rounds_remaining(effect) <= 0 ||
		    lf_effect_has_ended(effect))
			continue;
		if (out_curse != NULL)
			*out_curse = curses[i];
		return effect;
	}
	if (out_curse != NULL)
		*out_curse = LF_CURSE_NONE;
	return NULL;
}

LfCurse
lf_curses_get_curse(LfEffectManager *manager)
{
	LfEffect *effect;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), LF_CURSE_NONE);

	/* a cured curse lingers until the next round with no rounds left */
	effect = lf_effects_c_get_racial_override(manager);
	if (effect == NULL || lf_effect_get_rounds_remaining(effect) <= 0)
		return LF_CURSE_NONE;
	if (g_strcmp0(lf_effect_get_key(effect), LF_EFFECT_KEY_VAMPIRISM_CURSE) == 0)
		return LF_CURSE_VAMPIRE;
	switch (lf_effects_get_lycanthropy_type(manager)) {
	case LF_LYCANTHROPY_WEREBOAR:
		return LF_CURSE_WEREBOAR;
	case LF_LYCANTHROPY_WEREWOLF:
		return LF_CURSE_WEREWOLF;
	case LF_LYCANTHROPY_NONE:
	default:
		/* a curse without a kind is a werewolf's (DFU's default) */
		return LF_CURSE_WEREWOLF;
	}
}

LfCurse
lf_curses_get_infection(LfEffectManager *manager)
{
	LfCurse curse;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), LF_CURSE_NONE);

	(void)running_infection(manager, &curse);
	return curse;
}

LfCurseStage
lf_curses_get_stage(LfEffectManager *manager)
{
	LfEffect *infection;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), LF_CURSE_STAGE_NONE);

	if (lf_curses_get_curse(manager) != LF_CURSE_NONE)
		return LF_CURSE_STAGE_CURSED;
	infection = running_infection(manager, NULL);
	if (infection == NULL)
		return LF_CURSE_STAGE_NONE;
	return lf_effects_c_disease_incubation_over(infection) ? LF_CURSE_STAGE_DREAMED
	                                                       : LF_CURSE_STAGE_INFECTED;
}

/* a bundle of the single effect @key, assigned past saving throws */
static gboolean
assign_key(
	LfEffectManager *manager,
	LfBundleType     type,
	const gchar     *key,
	LfAssignFlags    flags
){
	g_autoptr(LfEffectBundle) bundle = NULL;

	bundle = lf_effect_manager_create_bundle_for_key(manager, type, key);
	if (bundle == NULL)
		return FALSE;
	return lf_effect_manager_assign_bundle(manager, bundle,
	                                       flags | LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS) != NULL;
}

gboolean
lf_curses_infect(
	LfEffectManager *manager,
	LfCurse          curse
){
	const gchar *key;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	key = infection_key(curse);
	if (key == NULL || lf_curses_get_curse(manager) != LF_CURSE_NONE)
		return FALSE;
	if (!assign_key(manager, LF_BUNDLE_TYPE_DISEASE, key, LF_ASSIGN_FLAGS_SPECIAL_INFECTION))
		return FALSE;
	return lf_curses_get_infection(manager) != LF_CURSE_NONE;
}

/* --- spells --- */

/*
 * teach_spell:
 * DFU AssignVampireSpell / AssignPlayerLycanthropySpell: SPELLS.STD
 * spell @spell_id at minimum casting cost, tagged; a leading '!' of the
 * name dropped.  FALSE when unknown or already known.
 */
static gboolean
teach_spell(
	LfEffectManager *manager,
	gint             spell_id,
	const gchar     *tag,
	gboolean         no_casting_anims
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	g_autoptr(GError) error = NULL;
	LfEntity *host;
	LfSpellbook *book;

	host = lf_effect_manager_get_entity(manager);
	if (host == NULL)
		return FALSE;
	book = lf_entity_get_spellbook(host);
	if (lf_spellbook_find_standard(book, spell_id) >= 0)
		return FALSE;
	settings = lf_effect_registry_classic_spell_settings(lf_effect_manager_get_registry(manager),
	                                                     spell_id, &error);
	if (settings == NULL) {
		g_debug("curses: spell %d: %s", spell_id, error->message);
		return FALSE;
	}
	if (settings->name != NULL && settings->name[0] == '!') {
		g_autofree gchar *name = NULL;

		name = g_strdup(settings->name + 1);
		lf_effect_bundle_settings_set_name(settings, name);
	}
	settings->minimum_casting_cost = TRUE;
	settings->no_casting_anims = no_casting_anims;
	g_free(settings->tag);
	settings->tag = g_strdup(tag);
	lf_spellbook_add_spell(book, settings);
	return TRUE;
}

/* drops the spellbook's spells tagged @tag (DFU DeleteTaggedSpells) */
static void
forget_tagged_spells(
	LfEffectManager *manager,
	const gchar     *tag
){
	LfEntity *host;
	LfSpellbook *book;
	guint i;

	host = lf_effect_manager_get_entity(manager);
	if (host == NULL)
		return;
	book = lf_entity_get_spellbook(host);
	for (i = lf_spellbook_get_count(book); i > 0; i--) {
		if (g_strcmp0(lf_spellbook_get_spell(book, i - 1)->tag, tag) == 0)
			lf_spellbook_remove_spell(book, i - 1);
	}
}

/* teaches the spells of table list @path; returns how many were added */
static guint
teach_list(
	LfEffectManager *manager,
	const gchar     *path,
	const gchar     *tag,
	gboolean         no_casting_anims
){
	g_autoptr(GArray) ids = NULL;
	guint added;
	guint i;

	ids = lf_effects_c_table_ints("diseases", path);
	added = 0;
	for (i = 0; i < ids->len; i++) {
		if (teach_spell(manager, g_array_index(ids, gint, i), tag, no_casting_anims))
			added++;
	}
	return added;
}

guint
lf_curses_teach_spells(LfEffectManager *manager)
{
	g_autofree gchar *clan_path = NULL;
	guint added;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), 0);

	switch (lf_curses_get_curse(manager)) {
	case LF_CURSE_VAMPIRE:
		added = teach_list(manager, "vampirism/common-spells", LF_EFFECTS_C_VAMPIRE_SPELL_TAG,
		                   FALSE);
		clan_path = g_strdup_printf("vampirism/clan-spells/%d",
		                            lf_effects_c_vampire_clan(manager));
		return added + teach_list(manager, clan_path, LF_EFFECTS_C_VAMPIRE_SPELL_TAG, FALSE);
	case LF_CURSE_WEREWOLF:
	case LF_CURSE_WEREBOAR:
		return teach_spell(manager, lf_effects_c_table_int("diseases", "lycanthropy/spell", 92),
		                   LF_EFFECTS_C_LYCANTHROPY_SPELL_TAG, TRUE) ? 1 : 0;
	case LF_CURSE_NONE:
	default:
		return 0;
	}
}

/* TRUE for a clan of the enum */
static gboolean
valid_clan(LfVampireClan clan)
{
	return clan >= LF_VAMPIRE_CLAN_VRASETH && clan <= LF_VAMPIRE_CLAN_SELENU;
}

gboolean
lf_curses_make_cursed(
	LfEffectManager *manager,
	LfCurse          curse,
	LfVampireClan    clan
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	if (curse == LF_CURSE_NONE)
		return FALSE;
	if (lf_curses_get_curse(manager) == curse)
		return TRUE;
	if (lf_curses_get_curse(manager) != LF_CURSE_NONE)
		return FALSE;
	if (!assign_key(manager, LF_BUNDLE_TYPE_NONE,
	                curse == LF_CURSE_VAMPIRE ? LF_EFFECT_KEY_VAMPIRISM_CURSE
	                                          : LF_EFFECT_KEY_LYCANTHROPY_CURSE,
	                LF_ASSIGN_FLAGS_NONE))
		return FALSE;
	if (curse == LF_CURSE_VAMPIRE)
		lf_effects_c_set_vampire_clan(manager, valid_clan(clan) ? (gint)clan
		                                                        : (gint)LF_VAMPIRE_CLAN_LYREZI);
	else
		lf_effects_c_set_lycanthropy_type(manager, curse == LF_CURSE_WEREBOAR
		                                           ? LF_LYCANTHROPY_WEREBOAR
		                                           : LF_LYCANTHROPY_WEREWOLF);
	lf_curses_teach_spells(manager);
	return lf_curses_get_curse(manager) == curse;
}

gboolean
lf_curses_cure(LfEffectManager *manager)
{
	LfEffect *infection;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	switch (lf_curses_get_curse(manager)) {
	case LF_CURSE_VAMPIRE:
		return lf_effects_end_vampirism(manager);
	case LF_CURSE_WEREWOLF:
	case LF_CURSE_WEREBOAR:
		return lf_effects_end_lycanthropy(manager);
	case LF_CURSE_NONE:
	default:
		break;
	}
	infection = running_infection(manager, NULL);
	if (infection == NULL)
		return FALSE;
	lf_effects_c_disease_cure(infection);
	return TRUE;
}

LfVampireClan
lf_curses_get_vampire_clan(LfEffectManager *manager)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), LF_VAMPIRE_CLAN_NONE);

	if (lf_curses_get_curse(manager) != LF_CURSE_VAMPIRE)
		return LF_VAMPIRE_CLAN_NONE;
	return (LfVampireClan)lf_effects_c_vampire_clan(manager);
}

gboolean
lf_curses_set_vampire_clan(
	LfEffectManager *manager,
	LfVampireClan    clan
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	if (!valid_clan(clan) || lf_curses_get_curse(manager) != LF_CURSE_VAMPIRE)
		return FALSE;
	lf_effects_c_set_vampire_clan(manager, (gint)clan);
	/* the clan's spells replace the old clan's */
	forget_tagged_spells(manager, LF_EFFECTS_C_VAMPIRE_SPELL_TAG);
	lf_curses_teach_spells(manager);
	return TRUE;
}

gboolean
lf_curses_is_sated(LfEffectManager *manager)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), TRUE);

	switch (lf_curses_get_curse(manager)) {
	case LF_CURSE_VAMPIRE:
		return lf_effects_c_vampire_is_sated(manager);
	case LF_CURSE_WEREWOLF:
	case LF_CURSE_WEREBOAR:
		return !lf_effects_c_lycanthrope_needs_to_kill(manager);
	case LF_CURSE_NONE:
	default:
		return TRUE;
	}
}

void
lf_curses_feed(LfEffectManager *manager)
{
	g_return_if_fail(LF_IS_EFFECT_MANAGER(manager));

	switch (lf_curses_get_curse(manager)) {
	case LF_CURSE_VAMPIRE:
		lf_effects_c_vampire_feed(manager);
		break;
	case LF_CURSE_WEREWOLF:
	case LF_CURSE_WEREBOAR:
		lf_effects_c_lycanthrope_sate(manager);
		break;
	case LF_CURSE_NONE:
	default:
		break;
	}
}

gboolean
lf_curses_is_transformed(LfEffectManager *manager)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	return lf_curses_get_curse(manager) != LF_CURSE_NONE &&
	       lf_effects_is_transformed_lycanthrope(manager);
}

gboolean
lf_curses_shapechange(
	LfEffectManager *manager,
	gboolean         force
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	if (lf_curses_get_curse(manager) != LF_CURSE_WEREWOLF &&
	    lf_curses_get_curse(manager) != LF_CURSE_WEREBOAR)
		return FALSE;
	return lf_effects_c_morph_self(manager, force);
}

/* ------------------------------------------------------------------ */
/* rules for other systems                                              */

LfCurseRefusal
lf_curses_check_rest(LfEffectManager *manager)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), LF_CURSE_REFUSAL_NONE);

	if (lf_curses_get_curse(manager) == LF_CURSE_VAMPIRE &&
	    !lf_effects_c_vampire_is_sated(manager))
		return LF_CURSE_REFUSAL_NOT_SATED;
	return LF_CURSE_REFUSAL_NONE;
}

LfCurseRefusal
lf_curses_check_fast_travel(
	LfEffectManager *manager,
	LfWorldTime     *clock
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), LF_CURSE_REFUSAL_NONE);
	g_return_val_if_fail(clock == NULL || LF_IS_WORLD_TIME(clock), LF_CURSE_REFUSAL_NONE);

	if (clock != NULL && lf_curses_get_curse(manager) == LF_CURSE_VAMPIRE &&
	    lf_world_time_is_day(clock))
		return LF_CURSE_REFUSAL_SUNLIGHT;
	return LF_CURSE_REFUSAL_NONE;
}

LfCurseRefusal
lf_curses_check_inventory(LfEffectManager *manager)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), LF_CURSE_REFUSAL_NONE);

	return lf_curses_is_transformed(manager) ? LF_CURSE_REFUSAL_SHAPECHANGED
	                                         : LF_CURSE_REFUSAL_NONE;
}

LfCurseRefusal
lf_curses_check_talk(LfEffectManager *manager)
{
	return lf_curses_check_inventory(manager);
}

/*
 * The English text of DFU's localization table (Daggerfall Unity's own
 * strings, MIT): "sunlightDamageFastTravelDay", "inventoryWhileShapechanged"
 * ("youGetNoResponse" for talk is the same refusal).
 */
const gchar *
lf_curses_refusal_message(LfCurseRefusal refusal)
{
	switch (refusal) {
	case LF_CURSE_REFUSAL_SUNLIGHT:
		return "You would be burned by the sun if you travelled by day.";
	case LF_CURSE_REFUSAL_SHAPECHANGED:
		return "You cannot do that while shapechanged.";
	case LF_CURSE_REFUSAL_NOT_SATED:
	case LF_CURSE_REFUSAL_NONE:
	default:
		return NULL;
	}
}

gboolean
lf_curses_suppresses_crime(LfEffectManager *manager)
{
	return lf_curses_is_transformed(manager);
}

gboolean
lf_curses_suppresses_population(LfEffectManager *manager)
{
	return lf_curses_is_transformed(manager);
}

gboolean
lf_curses_suppresses_combat_voices(LfEffectManager *manager)
{
	return lf_curses_is_transformed(manager);
}

gboolean
lf_curses_suppresses_paper_doll(LfEffectManager *manager)
{
	return lf_curses_is_transformed(manager);
}

LfWeaponType
lf_curses_get_weapon_type(
	LfEffectManager *manager,
	LfWeaponType     weapon_type
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), weapon_type);

	return lf_curses_is_transformed(manager) ? LF_WEAPON_TYPE_WERECREATURE : weapon_type;
}

gint
lf_curses_roll_attack_sound(
	LfEffectManager *manager,
	LfMobileGender   gender,
	LfRandom        *random
){
	gboolean female;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), -1);
	g_return_val_if_fail(LF_IS_RANDOM(random), -1);

	female = gender == LF_MOBILE_GENDER_FEMALE;
	switch (lf_curses_get_curse(manager)) {
	case LF_CURSE_VAMPIRE:
		/* chanceOfBarkSound 20, else the attack */
		if (lf_random_success_roll(random, 20))
			return lf_sound_clip_from_name(female ? "enemy-female-vampire-bark"
			                                      : "enemy-vampire-bark");
		return lf_sound_clip_from_name(female ? "enemy-female-vampire-attack"
		                                      : "enemy-vampire-attack");
	case LF_CURSE_WEREWOLF:
	case LF_CURSE_WEREBOAR:
		if (!lf_curses_is_transformed(manager))
			return -1;
		/* chanceOfAttackSound 10, else chanceOfBarkSound 20 */
		if (lf_random_success_roll(random, 10))
			return lf_sound_clip_from_name(lf_curses_get_curse(manager) == LF_CURSE_WEREBOAR
			                               ? "enemy-wereboar-attack" : "enemy-werewolf-attack");
		if (lf_random_success_roll(random, 20))
			return lf_sound_clip_from_name(lf_curses_get_curse(manager) == LF_CURSE_WEREBOAR
			                               ? "enemy-wereboar-bark" : "enemy-werewolf-bark");
		return -1;
	case LF_CURSE_NONE:
	default:
		return -1;
	}
}

/* DFU's TextManager keys "vampire", "werewolf", "wereboar" */
const gchar *
lf_curses_get_race_name(LfEffectManager *manager)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), NULL);

	switch (lf_curses_get_curse(manager)) {
	case LF_CURSE_VAMPIRE:
		return "Vampire";
	case LF_CURSE_WEREWOLF:
		return "Werewolf";
	case LF_CURSE_WEREBOAR:
		return "Wereboar";
	case LF_CURSE_NONE:
	default:
		return NULL;
	}
}

gboolean
lf_curses_get_head_image(
	LfEffectManager  *manager,
	LfRace            race,
	LfMobileGender    gender,
	const gchar     **out_file,
	gint             *out_record
){
	LfCurse curse;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);
	g_return_val_if_fail(out_file != NULL, FALSE);
	g_return_val_if_fail(out_record != NULL, FALSE);

	*out_file = NULL;
	*out_record = 0;
	curse = lf_curses_get_curse(manager);
	if (curse == LF_CURSE_VAMPIRE) {
		gint race_id;

		/* one head per birth race and gender */
		race_id = race == LF_RACE_NONE ? 1 : (gint)race;
		*out_file = "VAMP00I0.CIF";
		*out_record = gender == LF_MOBILE_GENDER_FEMALE ? race_id - 1 : 8 + race_id - 1;
		return TRUE;
	}
	if (!lf_curses_is_transformed(manager))
		return FALSE;
	*out_file = curse == LF_CURSE_WEREBOAR ? "WERE00I0.IMG" : "WERE01I0.IMG";
	return TRUE;
}

gboolean
lf_curses_get_paper_doll_background(
	LfEffectManager  *manager,
	const gchar     **out_file,
	gint             *out_rect
){
	LfCurse curse;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);
	g_return_val_if_fail(out_file != NULL, FALSE);
	g_return_val_if_fail(out_rect != NULL, FALSE);

	*out_file = NULL;
	curse = lf_curses_get_curse(manager);
	if (curse == LF_CURSE_VAMPIRE)
		*out_file = "SCBG08I0.IMG";
	else if (lf_curses_is_transformed(manager))
		*out_file = curse == LF_CURSE_WEREBOAR ? "BOAR00I0.IMG" : "WOLF00I0.IMG";
	else
		return FALSE;
	out_rect[0] = PAPER_DOLL_X;
	out_rect[1] = PAPER_DOLL_Y;
	out_rect[2] = PAPER_DOLL_WIDTH;
	out_rect[3] = PAPER_DOLL_HEIGHT;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* clans and places                                                     */

const gchar *
lf_vampire_clan_get_name(LfVampireClan clan)
{
	switch (clan) {
	case LF_VAMPIRE_CLAN_VRASETH:
		return "Vraseth";
	case LF_VAMPIRE_CLAN_HAARVENU:
		return "Haarvenu";
	case LF_VAMPIRE_CLAN_THRAFEY:
		return "Thrafey";
	case LF_VAMPIRE_CLAN_LYREZI:
		return "Lyrezi";
	case LF_VAMPIRE_CLAN_MONTALION:
		return "Montalion";
	case LF_VAMPIRE_CLAN_KHULARI:
		return "Khulari";
	case LF_VAMPIRE_CLAN_GARLYTHI:
		return "Garlythi";
	case LF_VAMPIRE_CLAN_ANTHOTIS:
		return "Anthotis";
	case LF_VAMPIRE_CLAN_SELENU:
		return "Selenu";
	case LF_VAMPIRE_CLAN_NONE:
	default:
		return NULL;
	}
}

/*
 * lf_curses_clan_for_region:
 * PersistentFactionData.GetRegionFaction finds the province faction of
 * the region (DFU throws on anything but exactly one; librefall takes
 * the first and logs duplicates), FormulaHelper.GetVampireClan maps its
 * `vam` to a clan and defaults to the Lyrezi.
 */
LfVampireClan
lf_curses_clan_for_region(
	LfFactionFile *factions,
	gint           region
){
	const LfFactionData *found;
	guint matches;
	guint i;

	g_return_val_if_fail(factions == NULL || LF_IS_FACTION_FILE(factions),
	                     LF_VAMPIRE_CLAN_LYREZI);

	if (factions == NULL || region < 0)
		return LF_VAMPIRE_CLAN_LYREZI;
	found = NULL;
	matches = 0;
	for (i = 0; i < lf_faction_file_get_count(factions); i++) {
		const LfFactionData *data;

		data = lf_faction_file_get_faction(factions, i);
		if (data == NULL || data->type != FACTION_TYPE_PROVINCE || data->region != region)
			continue;
		if (found == NULL)
			found = data;
		matches++;
	}
	if (matches > 1)
		g_debug("curses: %u province factions for region %d; the first one counts", matches,
		        region);
	if (found == NULL || !valid_clan((LfVampireClan)found->vam))
		return LF_VAMPIRE_CLAN_LYREZI;
	return (LfVampireClan)found->vam;
}

/* a random location of @region whose dungeon is @type, or NULL */
static LfLocation *
pick_location_with_dungeon(
	LfMapsFile    *maps,
	gint           region,
	LfDungeonType  type,
	LfRandom      *random
){
	g_autoptr(LfRegion) data = NULL;
	g_autoptr(GArray) found = NULL;
	const LfLocationSummary *summaries;
	guint count;
	guint chosen;
	guint i;

	if (region < 0)
		return NULL;
	data = lf_maps_file_get_region(maps, (guint)region, NULL);
	if (data == NULL)
		return NULL;
	summaries = lf_region_get_locations(data, &count);
	found = g_array_new(FALSE, FALSE, sizeof(guint));
	for (i = 0; i < count; i++) {
		if (summaries[i].dungeon_type == type)
			g_array_append_val(found, i);
	}
	if (found->len == 0)
		return NULL;
	chosen = g_array_index(found, guint,
	                       lf_random_range(random, 0, (gint)found->len));
	return lf_maps_file_get_location(maps, (guint)region, chosen, NULL);
}

LfLocation *
lf_curses_pick_cemetery(
	LfMapsFile *maps,
	gint        region,
	LfRandom   *random
){
	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	return pick_location_with_dungeon(maps, region, LF_DUNGEON_TYPE_CEMETERY, random);
}

/* ------------------------------------------------------------------ */
/* the session's keeper                                                 */

struct _LfCurses {
	GObject            parent_instance;

	LfSession         *session;          /* weak */
	LfFactionFile     *factions;         /* FACTION.TXT, loaded once; nullable */
	gboolean           factions_tried;

	/* the infection followed (key NULL: none) */
	gchar             *infection;
	gint               region;           /* region of infection, -1 unknown */
	gboolean           dream;            /* its dream was requested */

	LfCurse            curse;            /* the curse already handled */
	guint32            last_minute;      /* classic minute of the last update, 0 none */
	LfVampireClan      previous_clan;
	gboolean           cure_running;     /* a lycanthropy cure quest was started */
	gboolean           restored;         /* the save section restored during a load */

	LfCursesQuestFunc  quest_func;
	gpointer           quest_data;
	GDestroyNotify     quest_destroy;
};

enum {
	SIGNAL_VIDEO_REQUESTED,
	SIGNAL_TEXT_REQUESTED,
	SIGNAL_QUEST_REQUESTED,
	SIGNAL_TRANSFORMED,
	SIGNAL_CURED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfCurses, lf_curses, G_TYPE_OBJECT)

static void
lf_curses_dispose(GObject *object)
{
	LfCurses *self;

	self = LF_CURSES(object);
	g_clear_weak_pointer(&self->session);
	g_clear_object(&self->factions);
	lf_curses_set_quest_func(self, NULL, NULL, NULL);

	G_OBJECT_CLASS(lf_curses_parent_class)->dispose(object);
}

static void
lf_curses_finalize(GObject *object)
{
	g_free(LF_CURSES(object)->infection);

	G_OBJECT_CLASS(lf_curses_parent_class)->finalize(object);
}

static void
lf_curses_class_init(LfCursesClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_curses_dispose;
	object_class->finalize = lf_curses_finalize;

	/**
	 * LfCurses::video-requested:
	 * @curses: the keeper
	 * @name: an ARENA2 video file
	 *
	 * The presentation plays @name (a key does not skip it, as DFU's
	 * EndOnAnyKey = false).
	 */
	signals[SIGNAL_VIDEO_REQUESTED] = g_signal_new("video-requested", G_TYPE_FROM_CLASS(klass),
	                                               G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                               G_TYPE_NONE, 1, G_TYPE_STRING);

	/**
	 * LfCurses::text-requested:
	 * @curses: the keeper
	 * @record: a TEXT.RSC record id
	 *
	 * The presentation shows the record as a message box.
	 */
	signals[SIGNAL_TEXT_REQUESTED] = g_signal_new("text-requested", G_TYPE_FROM_CLASS(klass),
	                                              G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                              G_TYPE_NONE, 1, G_TYPE_INT);

	/**
	 * LfCurses::quest-requested:
	 * @curses: the keeper
	 * @name: (nullable): the quest, %NULL for a vampire guild quest
	 * @faction_id: the clan of a guild quest, else 0
	 * @is_cure: a cure quest
	 *
	 * A racial quest is due; emitted before the quest function runs.
	 */
	signals[SIGNAL_QUEST_REQUESTED] = g_signal_new("quest-requested", G_TYPE_FROM_CLASS(klass),
	                                               G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                               G_TYPE_NONE, 3, G_TYPE_STRING, G_TYPE_INT,
	                                               G_TYPE_BOOLEAN);

	/**
	 * LfCurses::transformed:
	 * @curses: the keeper
	 * @curse: the curse (an #LfCurse value)
	 *
	 * The player became a vampire or lycanthrope.
	 */
	signals[SIGNAL_TRANSFORMED] = g_signal_new("transformed", G_TYPE_FROM_CLASS(klass),
	                                           G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                           G_TYPE_NONE, 1, LF_TYPE_CURSE);

	/**
	 * LfCurses::cured:
	 * @curses: the keeper
	 * @curse: the curse that ended (an #LfCurse value)
	 *
	 * The player's curse is gone; the quest machine ends the curse's
	 * quests (DFU EndVampireQuests: every running "P0" quest;
	 * EndLycanthropyQuests: $CUREWER).
	 */
	signals[SIGNAL_CURED] = g_signal_new("cured", G_TYPE_FROM_CLASS(klass),
	                                     G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                     G_TYPE_NONE, 1, LF_TYPE_CURSE);
}

static void
lf_curses_init(LfCurses *self)
{
	self->region = -1;
	self->curse = LF_CURSE_NONE;
	self->previous_clan = LF_VAMPIRE_CLAN_NONE;
}

LfCurses *
lf_curses_new(LfSession *session)
{
	LfCurses *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfCurses *)g_object_new(LF_TYPE_CURSES, NULL);
	g_set_weak_pointer(&self->session, session);
	return self;
}

void
lf_curses_set_quest_func(
	LfCurses          *self,
	LfCursesQuestFunc  func,
	gpointer           user_data,
	GDestroyNotify     destroy
){
	g_return_if_fail(LF_IS_CURSES(self));

	if (self->quest_destroy != NULL)
		self->quest_destroy(self->quest_data);
	self->quest_func = func;
	self->quest_data = user_data;
	self->quest_destroy = destroy;
}

/* the player's effect manager, or NULL */
static LfEffectManager *
player_manager(LfCurses *self)
{
	LfPlayer *player;

	if (self->session == NULL)
		return NULL;
	player = lf_session_get_player(self->session);
	return player != NULL ? lf_entity_get_effects(LF_ENTITY(player)) : NULL;
}

/* the session clock in classic minutes, 0 without one */
static guint32
classic_minute(LfCurses *self)
{
	LfWorldTime *clock;

	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	return clock != NULL ? lf_world_time_to_classic(clock) : 0;
}

/*
 * current_region:
 * DFU PlayerGPS.CurrentRegionIndex.  Inside or at a location its MAPS.BSA
 * region; elsewhere the POLITIC.PAK region of the player's map pixel.
 * -1 when unknown (water, no data).
 */
static gint
current_region(LfCurses *self)
{
	LfLocation *location;
	LfWorld *world;
	LfMapsFile *maps;
	gint x;
	gint y;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL)
		return -1;
	location = lf_world_get_location(world);
	if (location != NULL)
		return (gint)lf_location_get_region_index(location);
	maps = lf_world_get_maps(world);
	if (maps == NULL)
		return -1;
	lf_world_get_map_pixel(world, &x, &y);
	return lf_maps_file_get_region_for_map_pixel(maps, x, y);
}

/* FACTION.TXT of the session's data, loaded on first use */
static LfFactionFile *
factions(LfCurses *self)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfVfs *vfs;

	if (self->factions_tried)
		return self->factions;
	self->factions_tried = TRUE;
	vfs = self->session != NULL ? lf_session_get_vfs(self->session) : NULL;
	if (vfs == NULL)
		return NULL;
	bytes = lf_vfs_map_arena2(vfs, "FACTION.TXT", &error);
	if (bytes != NULL)
		self->factions = lf_faction_file_new_from_bytes(bytes, &error);
	if (self->factions == NULL)
		g_debug("curses: no vampire clans by region (FACTION.TXT: %s)",
		        error != NULL ? error->message : "absent");
	return self->factions;
}

/* forgets the followed infection */
static void
forget_infection(LfCurses *self)
{
	g_clear_pointer(&self->infection, g_free);
	self->region = -1;
	self->dream = FALSE;
}

/*
 * adopt:
 * Takes the player as found (a new game, a load without the section):
 * a running curse needs no transformation, a running infection is
 * followed from its current stage with an unknown region.
 */
static void
adopt(LfCurses *self)
{
	LfEffectManager *manager;
	LfCurse infection;

	forget_infection(self);
	self->curse = LF_CURSE_NONE;
	self->cure_running = FALSE;
	self->last_minute = classic_minute(self);
	manager = player_manager(self);
	if (manager == NULL)
		return;
	self->curse = lf_curses_get_curse(manager);
	infection = lf_curses_get_infection(manager);
	if (infection != LF_CURSE_NONE) {
		self->infection = g_strdup(infection_key(infection));
		self->dream = lf_curses_get_stage(manager) == LF_CURSE_STAGE_DREAMED;
	}
}

/* --- quests --- */

/* signals a quest and hands it to the quest function */
static gboolean
request_quest(
	LfCurses    *self,
	const gchar *name,
	gint         faction_id,
	gboolean     is_cure
){
	g_signal_emit(self, signals[SIGNAL_QUEST_REQUESTED], 0, name, faction_id, is_cure);
	if (self->quest_func == NULL)
		return TRUE;
	return self->quest_func(name, faction_id, is_cure, self->quest_data);
}

gboolean
lf_curses_roll_quest(
	LfCurses *self,
	gboolean  is_cure
){
	LfEffectManager *manager;
	LfRandom *random;

	g_return_val_if_fail(LF_IS_CURSES(self), FALSE);

	manager = player_manager(self);
	if (manager == NULL || self->session == NULL)
		return FALSE;
	random = lf_session_get_random(self->session);

	switch (lf_curses_get_curse(manager)) {
	case LF_CURSE_VAMPIRE:
		if (is_cure) {
			/* DFRandom.random_range_inclusive(10, 100) < 30 */
			if (lf_random_range_inclusive(random, 10, 100) < 30)
				return request_quest(self, LF_CURSES_QUEST_CURE_VAMPIRISM, 0, TRUE);
			return FALSE;
		}
		if (lf_effects_c_vampire_started_quest(manager)) {
			/* a quest of the clan's guild pool */
			if (lf_random_range_inclusive(random, 1, 100) < 50)
				return request_quest(self, NULL, lf_effects_c_vampire_clan(manager), FALSE);
			return FALSE;
		}
		if (lf_random_range_inclusive(random, 1, 100) < 50) {
			lf_effects_c_vampire_set_started_quest(manager, TRUE);
			return request_quest(self, LF_CURSES_QUEST_VAMPIRE_INITIAL,
			                     lf_effects_c_vampire_clan(manager), FALSE);
		}
		return FALSE;
	case LF_CURSE_WEREWOLF:
	case LF_CURSE_WEREBOAR:
		/* only cure quests; one at a time */
		if (!is_cure || self->cure_running)
			return FALSE;
		if (lf_random_range_inclusive(random, 1, 100) < 30) {
			self->cure_running = TRUE;
			return request_quest(self, LF_CURSES_QUEST_CURE_LYCANTHROPY, 0, TRUE);
		}
		return FALSE;
	case LF_CURSE_NONE:
	default:
		return FALSE;
	}
}

/* the multiples of @period in [@from, @to) (DFU tests every minute) */
static guint
marks_between(
	guint32 from,
	guint32 to,
	guint32 period
){
	gint64 first;
	gint64 last;

	if (to <= from)
		return 0;
	first = ((gint64)from + (gint64)period - 1) / (gint64)period;   /* ceil */
	last = ((gint64)to - 1) / (gint64)period;                       /* floor */
	return last >= first ? (guint)(last - first + 1) : 0;
}

/* PlayerEntity: racial quests every 38 days, cure quests every 84 */
static void
racial_quests(LfCurses *self)
{
	guint32 now;
	guint racial;
	guint cure;
	guint i;

	now = classic_minute(self);
	if (self->last_minute == 0 || now < self->last_minute) {
		self->last_minute = now;
		return;
	}
	racial = marks_between(self->last_minute, now, LF_CURSES_RACIAL_QUEST_MINUTES);
	cure = marks_between(self->last_minute, now, LF_CURSES_CURE_QUEST_MINUTES);
	self->last_minute = now;
	for (i = 0; i < racial; i++)
		lf_curses_roll_quest(self, FALSE);
	for (i = 0; i < cure; i++)
		lf_curses_roll_quest(self, TRUE);
}

/* --- the transformation --- */

/*
 * wake_in_cemetery:
 * DFU respawns the new vampire inside a random small cemetery of the
 * current region (no enemies imported).  The session's world places
 * the player at the dungeon's start marker; a region without a cemetery
 * (or a world without one) leaves the player where they are.
 */
static void
wake_in_cemetery(LfCurses *self)
{
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfMapsFile *maps;

	world = lf_session_get_world(self->session);
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (maps == NULL)
		return;
	location = lf_curses_pick_cemetery(maps, current_region(self),
	                                   lf_session_get_random(self->session));
	if (location == NULL) {
		g_debug("curses: no cemetery in region %d; the vampire wakes where it fell",
		        current_region(self));
		return;
	}
	/* DFU wakes the vampire in an empty crypt (no imported enemies,
	 * PreventEnemySpawns): M7 integration, special lane request 4 */
	lf_session_suppress_enemy_spawns(self->session);
	if (!lf_world_enter_dungeon(world, location, FALSE, &error))
		g_message("curses: cannot wake in %s: %s", lf_location_get_name(location),
		          error->message);
}

/*
 * transform:
 * DFU DeployFullBlownVampirism after the effects deployed the curse:
 * the clan of the region of infection (and its spells), the death video,
 * the cemetery, record 401.  Lycanthropes need nothing more (DFU
 * DeployFullBlownLycanthropy only assigns the curse and the spell).
 */
static void
transform(
	LfCurses        *self,
	LfEffectManager *manager,
	LfCurse          curse
){
	if (curse == LF_CURSE_VAMPIRE) {
		LfVampireClan clan;

		clan = lf_curses_clan_for_region(factions(self), self->region);
		if (clan != lf_curses_get_vampire_clan(manager))
			lf_curses_set_vampire_clan(manager, clan);
		else
			lf_curses_teach_spells(manager);
		g_signal_emit(self, signals[SIGNAL_VIDEO_REQUESTED], 0, LF_CURSES_VIDEO_VAMPIRE_DEATH);
		wake_in_cemetery(self);
		g_signal_emit(self, signals[SIGNAL_TEXT_REQUESTED], 0,
		              (gint)LF_CURSES_TEXT_DEATH_IS_NOT_ETERNAL);
	} else {
		lf_curses_teach_spells(manager);
	}
}

void
lf_curses_update(LfCurses *self)
{
	LfEffectManager *manager;
	LfCurse curse;
	LfCurse infection;

	g_return_if_fail(LF_IS_CURSES(self));

	manager = player_manager(self);
	if (manager == NULL)
		return;

	/* --- 1. the curse --- */
	curse = lf_curses_get_curse(manager);
	if (curse != self->curse) {
		LfCurse came_from;

		came_from = curse_of_infection(self->infection);
		if (curse != LF_CURSE_NONE) {
			if (came_from == curse)
				transform(self, manager, curse);
			forget_infection(self);
			self->curse = curse;
			g_signal_emit(self, signals[SIGNAL_TRANSFORMED], 0, curse);
		} else {
			LfCurse cured;

			/* cured */
			cured = self->curse;
			self->curse = LF_CURSE_NONE;
			self->cure_running = FALSE;
			g_signal_emit(self, signals[SIGNAL_CURED], 0, cured);
		}
	}

	/* --- 2. the infection --- */
	(void)running_infection(manager, &infection);
	if (infection == LF_CURSE_NONE) {
		if (self->infection != NULL && curse == LF_CURSE_NONE)
			forget_infection(self);
	} else {
		const gchar *key;

		key = infection_key(infection);
		if (g_strcmp0(self->infection, key) != 0) {
			forget_infection(self);
			self->infection = g_strdup(key);
			self->region = current_region(self);
		}
		if (!self->dream && lf_curses_get_stage(manager) == LF_CURSE_STAGE_DREAMED) {
			self->dream = TRUE;
			g_signal_emit(self, signals[SIGNAL_VIDEO_REQUESTED], 0,
			              infection == LF_CURSE_VAMPIRE ? LF_CURSES_VIDEO_VAMPIRE_DREAM
			                                            : LF_CURSES_VIDEO_LYCANTHROPE_DREAM);
		}
	}

	/* --- 3. the racial quests --- */
	racial_quests(self);
}

gint
lf_curses_get_infection_region(LfCurses *self)
{
	g_return_val_if_fail(LF_IS_CURSES(self), -1);

	return self->infection != NULL ? self->region : -1;
}

LfVampireClan
lf_curses_get_previous_clan(LfCurses *self)
{
	g_return_val_if_fail(LF_IS_CURSES(self), LF_VAMPIRE_CLAN_NONE);

	return self->previous_clan;
}

gboolean
lf_curses_cure_player(LfCurses *self)
{
	LfEffectManager *manager;
	LfVampireClan clan;

	g_return_val_if_fail(LF_IS_CURSES(self), FALSE);

	manager = player_manager(self);
	if (manager == NULL)
		return FALSE;
	clan = lf_curses_get_vampire_clan(manager);
	if (!lf_curses_cure(manager))
		return FALSE;
	if (clan != LF_VAMPIRE_CLAN_NONE)
		self->previous_clan = clan;
	self->cure_running = FALSE;
	return TRUE;
}

/* --- state --- */

GVariant *
lf_curses_save_state(LfCurses *self)
{
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_CURSES(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	if (self->infection != NULL)
		g_variant_builder_add(&builder, "{sv}", "infection",
		                      g_variant_new_string(self->infection));
	g_variant_builder_add(&builder, "{sv}", "region", g_variant_new_int32(self->region));
	g_variant_builder_add(&builder, "{sv}", "dream", g_variant_new_boolean(self->dream));
	g_variant_builder_add(&builder, "{sv}", "curse", g_variant_new_int32((gint32)self->curse));
	g_variant_builder_add(&builder, "{sv}", "last-minute", g_variant_new_uint32(self->last_minute));
	g_variant_builder_add(&builder, "{sv}", "previous-clan",
	                      g_variant_new_int32((gint32)self->previous_clan));
	g_variant_builder_add(&builder, "{sv}", "cure-running",
	                      g_variant_new_boolean(self->cure_running));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* reads @key of type @type into @out; FALSE with @error for a wrong type */
static gboolean
lookup_typed(
	GVariant            *state,
	const gchar         *key,
	const GVariantType  *type,
	GVariant           **out,
	GError             **error
){
	g_autoptr(GVariant) value = NULL;

	*out = NULL;
	value = g_variant_lookup_value(state, key, NULL);
	if (value == NULL)
		return TRUE;
	if (!g_variant_is_of_type(value, type)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "curses state: \"%s\" is not %s",
		            key, g_variant_type_peek_string(type));
		return FALSE;
	}
	*out = g_steal_pointer(&value);
	return TRUE;
}

gboolean
lf_curses_restore_state(
	LfCurses  *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) infection = NULL;
	g_autoptr(GVariant) region = NULL;
	g_autoptr(GVariant) dream = NULL;
	g_autoptr(GVariant) curse = NULL;
	g_autoptr(GVariant) last = NULL;
	g_autoptr(GVariant) previous = NULL;
	g_autoptr(GVariant) cure = NULL;

	g_return_val_if_fail(LF_IS_CURSES(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "curses state is not a{sv}");
		return FALSE;
	}
	/* validate everything first */
	if (!lookup_typed(state, "infection", G_VARIANT_TYPE_STRING, &infection, error) ||
	    !lookup_typed(state, "region", G_VARIANT_TYPE_INT32, &region, error) ||
	    !lookup_typed(state, "dream", G_VARIANT_TYPE_BOOLEAN, &dream, error) ||
	    !lookup_typed(state, "curse", G_VARIANT_TYPE_INT32, &curse, error) ||
	    !lookup_typed(state, "last-minute", G_VARIANT_TYPE_UINT32, &last, error) ||
	    !lookup_typed(state, "previous-clan", G_VARIANT_TYPE_INT32, &previous, error) ||
	    !lookup_typed(state, "cure-running", G_VARIANT_TYPE_BOOLEAN, &cure, error))
		return FALSE;
	if (curse != NULL && (g_variant_get_int32(curse) < LF_CURSE_NONE ||
	                      g_variant_get_int32(curse) > LF_CURSE_WEREBOAR)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "curses state: curse %d unknown",
		            g_variant_get_int32(curse));
		return FALSE;
	}
	if (infection != NULL &&
	    curse_of_infection(g_variant_get_string(infection, NULL)) == LF_CURSE_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "curses state: \"%s\" is no infection", g_variant_get_string(infection, NULL));
		return FALSE;
	}

	forget_infection(self);
	if (infection != NULL)
		self->infection = g_variant_dup_string(infection, NULL);
	self->region = region != NULL ? g_variant_get_int32(region) : -1;
	self->dream = dream != NULL && g_variant_get_boolean(dream);
	self->curse = curse != NULL ? (LfCurse)g_variant_get_int32(curse) : LF_CURSE_NONE;
	self->last_minute = last != NULL ? g_variant_get_uint32(last) : classic_minute(self);
	self->previous_clan = previous != NULL ? (LfVampireClan)g_variant_get_int32(previous)
	                                       : LF_VAMPIRE_CLAN_NONE;
	self->cure_running = cure != NULL && g_variant_get_boolean(cure);
	self->restored = TRUE;
	return TRUE;
}

/* --- the session's wiring (M7 contract: the session owns the keeper) --- */

LfCurses *
lf_curses_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return lf_session_get_curses(session);
}

void
lf_curses_session_reset(
	LfCurses *self,
	gboolean  load
){
	g_return_if_fail(LF_IS_CURSES(self));

	if (load && self->restored) {
		self->restored = FALSE;
		return;
	}
	self->restored = FALSE;
	adopt(self);
}

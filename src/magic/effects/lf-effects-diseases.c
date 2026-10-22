/*
 * lf-effects-diseases.c - the Diseases effects and the game's infections
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U5.2c (m5-effects-c).  Ports of Daggerfall Unity's
 * Game/MagicAndEffects/Effects/Diseases (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): DiseaseEffect (a
 * private abstract type) and the 17 classic diseases (BloodRot ..
 * YellowFever), LycanthropyInfection (private abstract),
 * VampirismInfection, WereboarInfection and WerewolfInfection; and of
 * FormulaHelper.cs (MIT, same copyright): OnMonsterHit, InflictDisease,
 * InflictPoison and FatigueDamage, wired to the game by
 * lf_effects_attach().
 *
 * A disease is an incumbent that keeps one round forever and runs on its
 * own day clock (one tick per game day after the day of infection); the
 * classic diseases lower attributes and vitals every day from
 * diseases.yaml until their days of symptoms run out or forever.  The
 * infections count the days to the curse: a warning dream after one day,
 * the curse (Special: Vampirism-Curse, Lycanthropy-Curse) after three.
 * The dream and death videos (ANIM0004.VID, ANIM0012.VID, ANIM0002.VID),
 * the vampire's cemetery and its clan from the region's factions are
 * presentation and M6 systems: the stages run without them (see
 * docs/magic/diseases.org).
 */

#include "librefall.h"
#include "magic/effects/lf-effects-c-private.h"

#include <string.h>

#define MINUTES_PER_DAY    (1440u)
#define SECONDS_PER_WEEK   (7.0 * 24.0 * 3600.0)
#define DUSK_HOUR          (18)

/* DFU permanentDiseaseValue, completedDiseaseValue */
#define DISEASE_PERMANENT  (0xff)
#define DISEASE_COMPLETED  (0xfe)

/* columns of a diseases.yaml row (DFU DiseaseData) */
enum {
	DATA_STR, DATA_INT, DATA_WIL, DATA_AGI, DATA_END, DATA_PER, DATA_SPD, DATA_LUC,
	DATA_HEA, DATA_FAT, DATA_SPL, DATA_MIN_DAMAGE, DATA_MAX_DAMAGE, DATA_MIN_DAYS,
	DATA_MAX_DAYS, DATA_COUNT
};

/* ------------------------------------------------------------------ */
/* Disease (DFU DiseaseEffect, private abstract)                        */

#define LF_TYPE_DISEASE_EFFECT (lf_disease_effect_get_type())
G_DECLARE_DERIVABLE_TYPE(LfDiseaseEffect, lf_disease_effect, LF, DISEASE_EFFECT, LfIncumbentEffect)

/*
 * LfDiseaseEffectClass:
 * update_disease: once per magic round (DFU UpdateDisease)
 * increment_daily: one day's symptoms (DFU IncrementDailyDiseaseEffects)
 * custom_save_data / custom_restore_data: the infections' own state
 */
struct _LfDiseaseEffectClass {
	LfIncumbentEffectClass parent_class;

	void       (*update_disease)      (LfDiseaseEffect *self);
	void       (*increment_daily)     (LfDiseaseEffect *self);
	GVariant * (*custom_save_data)    (LfDiseaseEffect *self);
	void       (*custom_restore_data) (LfDiseaseEffect *self,
	                                   GVariant        *data);
};

typedef struct {
	LfDisease disease;
	gint      data[DATA_COUNT];
	gint      forced_rounds;
	gboolean  incubation_over;
	guint32   last_day;
	gint      days_left;
} LfDiseaseEffectPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfDiseaseEffect, lf_disease_effect, LF_TYPE_INCUMBENT_EFFECT)

static LfDiseaseEffectPrivate *
disease_priv(LfDiseaseEffect *self)
{
	return (LfDiseaseEffectPrivate *)lf_disease_effect_get_instance_private(self);
}

/* DFU RoundsRemaining / RemoveRound: the disease keeps its forced rounds */
static void
disease_set_forced(
	LfDiseaseEffect *self,
	gint             rounds
){
	disease_priv(self)->forced_rounds = rounds;
	lf_effect_set_rounds_remaining(LF_EFFECT(self), rounds);
}

static gint
disease_remove_round(LfEffect *effect)
{
	LfDiseaseEffectPrivate *priv;

	priv = disease_priv(LF_DISEASE_EFFECT(effect));
	lf_effect_set_rounds_remaining(effect, priv->forced_rounds);
	return priv->forced_rounds;
}

static gboolean
disease_is_permanent(LfDiseaseEffect *self)
{
	return disease_priv(self)->data[DATA_MIN_DAYS] == DISEASE_PERMANENT;
}

/* DFU EndDisease: completed, the effect expires at the next round */
static void
disease_end(LfDiseaseEffect *self)
{
	disease_priv(self)->days_left = DISEASE_COMPLETED;
	disease_set_forced(self, 0);
}

static guint32
current_day(LfEffect *effect)
{
	return lf_effects_c_classic_minute(lf_effect_get_manager(effect)) / MINUTES_PER_DAY;
}

/* DFU DiseaseEffect.GetClassicDiseaseData from diseases.yaml */
static void
disease_load_data(
	LfDiseaseEffect *self,
	LfDisease        disease
){
	g_autofree gchar *path = NULL;
	g_autoptr(GArray) row = NULL;
	LfDiseaseEffectPrivate *priv;
	guint i;

	priv = disease_priv(self);
	priv->disease = disease;
	memset(priv->data, 0, sizeof(priv->data));
	priv->data[DATA_MIN_DAYS] = DISEASE_PERMANENT;
	priv->data[DATA_MAX_DAYS] = DISEASE_PERMANENT;
	if (disease == LF_DISEASE_NONE)
		return;
	path = g_strdup_printf("diseases/%d", (gint)disease);
	row = lf_effects_c_table_ints("diseases", path);
	if (row->len != DATA_COUNT) {
		g_critical("magic: diseases.yaml row %d has %u values", (gint)disease, row->len);
		return;
	}
	for (i = 0; i < DATA_COUNT; i++)
		priv->data[i] = g_array_index(row, gint, i);
}

/*
 * DFU Start: only the player above level 1 catches a disease (anything
 * else ends at once); the infection's day is remembered and a temporary
 * disease rolls its days of symptoms.
 */
static void
disease_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfDiseaseEffect *self;
	LfDiseaseEffectPrivate *priv;
	LfEntity *host;

	LF_EFFECT_CLASS(lf_disease_effect_parent_class)->start(effect, manager, caster);
	self = LF_DISEASE_EFFECT(effect);
	priv = disease_priv(self);
	disease_set_forced(self, priv->forced_rounds);
	host = lf_effect_manager_get_entity(manager);
	if (host == NULL || !lf_effect_manager_is_player(manager) || lf_entity_get_level(host) < 2) {
		disease_end(self);
		return;
	}
	priv->last_day = current_day(effect);
	if (!disease_is_permanent(self))
		priv->days_left = lf_random_range_inclusive(lf_effect_manager_get_random(manager),
		                                            priv->data[DATA_MIN_DAYS],
		                                            priv->data[DATA_MAX_DAYS]);
}

static void
disease_resume(
	LfEffect        *effect,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_disease_effect_parent_class)->resume(effect, state, manager, caster);
	/* the forced rounds come back with the save data (restore_data) */
}

/* one disease of a key per host: a second catch changes nothing (DFU) */
static void
disease_add_state(
	LfIncumbentEffect *self,
	LfIncumbentEffect *incumbent
){
	(void)self;
	(void)incumbent;
}

/* DFU IncrementDailyDiseaseEffects: today's damage times each column */
static void
disease_real_increment_daily(LfDiseaseEffect *self)
{
	static const LfAttribute stats[] = {
		LF_ATTRIBUTE_STRENGTH, LF_ATTRIBUTE_INTELLIGENCE, LF_ATTRIBUTE_WILLPOWER,
		LF_ATTRIBUTE_AGILITY, LF_ATTRIBUTE_ENDURANCE, LF_ATTRIBUTE_PERSONALITY,
		LF_ATTRIBUTE_SPEED, LF_ATTRIBUTE_LUCK
	};
	LfDiseaseEffectPrivate *priv;
	LfEffect *effect;
	LfEntity *host;
	gint damage;
	guint i;

	effect = LF_EFFECT(self);
	priv = disease_priv(self);
	host = lf_effect_get_entity(effect);
	if (host == NULL)
		return;
	damage = lf_random_range_inclusive(lf_effect_manager_get_random(lf_effect_get_manager(effect)),
	                                   priv->data[DATA_MIN_DAMAGE], priv->data[DATA_MAX_DAMAGE]);
	for (i = 0; i < G_N_ELEMENTS(stats); i++)
		lf_effect_change_stat_mod(effect, stats[i], -priv->data[DATA_STR + i] * damage);
	if (priv->data[DATA_HEA] * damage > 0)
		lf_entity_damage(host, priv->data[DATA_HEA] * damage, LF_DAMAGE_SOURCE_POISON, NULL);
	lf_entity_set_fatigue(host, lf_entity_get_fatigue(host) - priv->data[DATA_FAT] * damage);
	lf_entity_set_magicka(host, lf_entity_get_magicka(host) - priv->data[DATA_SPL] * damage);
}

/*
 * DFU UpdateDisease: nothing on the day of infection (incubation); then
 * every day passed (fast travel and rests pass several) brings its
 * symptoms, and a temporary disease ends when its days ran out.
 */
static void
disease_real_update(LfDiseaseEffect *self)
{
	LfDiseaseEffectPrivate *priv;
	LfEffect *effect;
	guint32 today;
	gint days_past;
	gint i;

	effect = LF_EFFECT(self);
	priv = disease_priv(self);
	if (priv->forced_rounds == 0)
		return;
	today = current_day(effect);
	days_past = (gint)(today - priv->last_day);
	if (days_past <= 0 || priv->days_left == DISEASE_COMPLETED)
		return;
	priv->incubation_over = TRUE;
	for (i = 0; i < days_past; i++)
		LF_DISEASE_EFFECT_GET_CLASS(self)->increment_daily(self);
	priv->last_day = today;
	if (!disease_is_permanent(self)) {
		priv->days_left -= days_past;
		if (priv->days_left <= 0) {
			priv->days_left = 0;
			disease_end(self);
		}
	}
	if (lf_effect_get_manager(effect) != NULL)
		lf_effect_manager_post_message(lf_effect_get_manager(effect), LF_EFFECTS_C_MSG_SOMEWHAT_BAD);
}

static void
disease_magic_round(LfEffect *effect)
{
	LfDiseaseEffect *self;

	LF_EFFECT_CLASS(lf_disease_effect_parent_class)->magic_round(effect);
	self = LF_DISEASE_EFFECT(effect);
	LF_DISEASE_EFFECT_GET_CLASS(self)->update_disease(self);
}

static GVariant *
disease_real_custom_save(LfDiseaseEffect *self)
{
	(void)self;
	return NULL;
}

static void
disease_real_custom_restore(
	LfDiseaseEffect *self,
	GVariant        *data
){
	(void)self;
	(void)data;
}

/* DFU SaveData_v1: forced rounds, incubation, last day, days left, custom */
static GVariant *
disease_save_data(LfEffect *effect)
{
	LfDiseaseEffect *self;
	LfDiseaseEffectPrivate *priv;
	GVariant *custom;

	self = LF_DISEASE_EFFECT(effect);
	priv = disease_priv(self);
	custom = LF_DISEASE_EFFECT_GET_CLASS(self)->custom_save_data(self);
	return g_variant_new("(ibuimv)", priv->forced_rounds, priv->incubation_over, priv->last_day,
	                     priv->days_left, custom);
}

static gboolean
disease_restore_data(
	LfEffect  *effect,
	GVariant  *data,
	GError   **error
){
	g_autoptr(GVariant) custom = NULL;
	LfDiseaseEffect *self;
	LfDiseaseEffectPrivate *priv;
	gint32 forced;

	self = LF_DISEASE_EFFECT(effect);
	priv = disease_priv(self);
	if (!g_variant_is_of_type(data, G_VARIANT_TYPE("(ibuimv)"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "disease data is not (ibuimv)");
		return FALSE;
	}
	g_variant_get(data, "(ibuimv)", &forced, &priv->incubation_over, &priv->last_day,
	              &priv->days_left, &custom);
	disease_set_forced(self, CLAMP(forced, 0, 1));
	if (custom != NULL)
		LF_DISEASE_EFFECT_GET_CLASS(self)->custom_restore_data(self, custom);
	return TRUE;
}

static void
lf_disease_effect_class_init(LfDiseaseEffectClass *klass)
{
	LfEffectClass *effect_class;

	effect_class = LF_EFFECT_CLASS(klass);
	effect_class->start = disease_start;
	effect_class->resume = disease_resume;
	effect_class->magic_round = disease_magic_round;
	effect_class->remove_round = disease_remove_round;
	effect_class->save_data = disease_save_data;
	effect_class->restore_data = disease_restore_data;
	LF_INCUMBENT_EFFECT_CLASS(klass)->add_state = disease_add_state;
	klass->update_disease = disease_real_update;
	klass->increment_daily = disease_real_increment_daily;
	klass->custom_save_data = disease_real_custom_save;
	klass->custom_restore_data = disease_real_custom_restore;
}

static void
lf_disease_effect_init(LfDiseaseEffect *self)
{
	LfDiseaseEffectPrivate *priv;

	priv = disease_priv(self);
	priv->disease = LF_DISEASE_NONE;
	priv->forced_rounds = 1;
	priv->days_left = 0;
	priv->data[DATA_MIN_DAYS] = DISEASE_PERMANENT;
	priv->data[DATA_MAX_DAYS] = DISEASE_PERMANENT;
}

/* the common SetProperties of every disease (DFU: the key, no icon) */
static void
disease_props(
	LfDiseaseEffect *self,
	const gchar     *key,
	LfDisease        disease
){
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, key);
	props->show_spell_icon = FALSE;
	disease_load_data(self, disease);
}

/* --- queries of lf-effects-c-private.h --- */

gint
lf_effects_c_disease_get_days_left(LfEffect *effect)
{
	if (!LF_IS_DISEASE_EFFECT(effect))
		return -1;
	return disease_priv(LF_DISEASE_EFFECT(effect))->days_left;
}

gboolean
lf_effects_c_disease_incubation_over(LfEffect *effect)
{
	if (!LF_IS_DISEASE_EFFECT(effect))
		return FALSE;
	return disease_priv(LF_DISEASE_EFFECT(effect))->incubation_over;
}

void
lf_effects_c_disease_cure(LfEffect *effect)
{
	if (LF_IS_DISEASE_EFFECT(effect))
		disease_end(LF_DISEASE_EFFECT(effect));
}

LfDisease
lf_effects_c_disease_get_type(LfEffect *effect)
{
	if (!LF_IS_DISEASE_EFFECT(effect))
		return LF_DISEASE_NONE;
	return disease_priv(LF_DISEASE_EFFECT(effect))->disease;
}

/* ------------------------------------------------------------------ */
/* the 17 classic diseases (DFU BloodRot.cs .. YellowFever.cs)          */

/*
 * DEFINE_CLASSIC_DISEASE:
 * One final type per classic disease, as DFU has one class each: the
 * key "Disease-<DFU name>" (lf_disease_get_effect_key()), no icon, the
 * disease data of the classic table.
 */
#define DEFINE_CLASSIC_DISEASE(TypeName, type_name, TYPE_NAME, DISEASE)                     \
	G_DECLARE_FINAL_TYPE(TypeName, type_name, LF, TYPE_NAME, LfDiseaseEffect)               \
	struct _##TypeName {                                                                    \
		LfDiseaseEffect parent_instance;                                                    \
	};                                                                                      \
	G_DEFINE_FINAL_TYPE(TypeName, type_name, LF_TYPE_DISEASE_EFFECT)                        \
	static void                                                                             \
	type_name##_class_init(TypeName##Class *klass)                                          \
	{                                                                                       \
		(void)klass;                                                                        \
	}                                                                                       \
	static void                                                                             \
	type_name##_init(TypeName *self)                                                        \
	{                                                                                       \
		disease_props(LF_DISEASE_EFFECT(self), lf_disease_get_effect_key(DISEASE), DISEASE); \
	}

DEFINE_CLASSIC_DISEASE(LfWitchesPoxEffect, lf_witches_pox_effect, WITCHES_POX_EFFECT,
                       LF_DISEASE_WITCHES_POX)
DEFINE_CLASSIC_DISEASE(LfPlagueEffect, lf_plague_effect, PLAGUE_EFFECT, LF_DISEASE_PLAGUE)
DEFINE_CLASSIC_DISEASE(LfYellowFeverEffect, lf_yellow_fever_effect, YELLOW_FEVER_EFFECT,
                       LF_DISEASE_YELLOW_FEVER)
DEFINE_CLASSIC_DISEASE(LfStomachRotEffect, lf_stomach_rot_effect, STOMACH_ROT_EFFECT,
                       LF_DISEASE_STOMACH_ROT)
DEFINE_CLASSIC_DISEASE(LfConsumptionEffect, lf_consumption_effect, CONSUMPTION_EFFECT,
                       LF_DISEASE_CONSUMPTION)
DEFINE_CLASSIC_DISEASE(LfBrainFeverEffect, lf_brain_fever_effect, BRAIN_FEVER_EFFECT,
                       LF_DISEASE_BRAIN_FEVER)
DEFINE_CLASSIC_DISEASE(LfSwampRotEffect, lf_swamp_rot_effect, SWAMP_ROT_EFFECT,
                       LF_DISEASE_SWAMP_ROT)
DEFINE_CLASSIC_DISEASE(LfCalironsCurseEffect, lf_calirons_curse_effect, CALIRONS_CURSE_EFFECT,
                       LF_DISEASE_CALIRONS_CURSE)
DEFINE_CLASSIC_DISEASE(LfCholeraEffect, lf_cholera_effect, CHOLERA_EFFECT, LF_DISEASE_CHOLERA)
DEFINE_CLASSIC_DISEASE(LfLeprosyEffect, lf_leprosy_effect, LEPROSY_EFFECT, LF_DISEASE_LEPROSY)
DEFINE_CLASSIC_DISEASE(LfWoundRotEffect, lf_wound_rot_effect, WOUND_ROT_EFFECT,
                       LF_DISEASE_WOUND_ROT)
DEFINE_CLASSIC_DISEASE(LfRedDeathEffect, lf_red_death_effect, RED_DEATH_EFFECT,
                       LF_DISEASE_RED_DEATH)
DEFINE_CLASSIC_DISEASE(LfBloodRotEffect, lf_blood_rot_effect, BLOOD_ROT_EFFECT,
                       LF_DISEASE_BLOOD_ROT)
DEFINE_CLASSIC_DISEASE(LfTyphoidFeverEffect, lf_typhoid_fever_effect, TYPHOID_FEVER_EFFECT,
                       LF_DISEASE_TYPHOID_FEVER)
DEFINE_CLASSIC_DISEASE(LfDementiaEffect, lf_dementia_effect, DEMENTIA_EFFECT,
                       LF_DISEASE_DEMENTIA)
DEFINE_CLASSIC_DISEASE(LfChrondiasisEffect, lf_chrondiasis_effect, CHRONDIASIS_EFFECT,
                       LF_DISEASE_CHRONDIASIS)
DEFINE_CLASSIC_DISEASE(LfWizardFeverEffect, lf_wizard_fever_effect, WIZARD_FEVER_EFFECT,
                       LF_DISEASE_WIZARD_FEVER)

/* ------------------------------------------------------------------ */
/* the curse's spells                                                   */

/*
 * add_curse_spell:
 * DFU AssignVampireSpell / AssignPlayerLycanthropySpell: SPELLS.STD spell
 * @spell_id into @host's spellbook with the minimum casting cost and
 * @tag (a leading '!' of the spell's name dropped); nothing when the
 * spell is unknown or already there.
 */
static void
add_curse_spell(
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
		return;
	book = lf_entity_get_spellbook(host);
	if (lf_spellbook_find_standard(book, spell_id) >= 0)
		return;
	settings = lf_effect_registry_classic_spell_settings(lf_effect_manager_get_registry(manager),
	                                                     spell_id, &error);
	if (settings == NULL) {
		g_debug("magic: curse spell %d: %s", spell_id, error->message);
		return;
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
}

/* the curse bundle of @key on the host (DFU CreateVampirismCurse ...) */
static void
assign_curse(
	LfEffectManager *manager,
	const gchar     *key
){
	g_autoptr(LfEffectBundle) bundle = NULL;

	bundle = lf_effect_manager_create_bundle_for_key(manager, LF_BUNDLE_TYPE_NONE, key);
	lf_effect_manager_assign_bundle(manager, bundle, LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS);
}

/* ------------------------------------------------------------------ */
/* Vampirism infection (DFU VampirismInfection)                         */

#define LF_TYPE_VAMPIRISM_INFECTION (lf_vampirism_infection_get_type())
G_DECLARE_FINAL_TYPE(LfVampirismInfection, lf_vampirism_infection, LF, VAMPIRISM_INFECTION,
                     LfDiseaseEffect)

struct _LfVampirismInfection {
	LfDiseaseEffect parent_instance;

	guint32  starting_day;
	gboolean dream_played;
	gboolean death_played;
	gint     region;     /* region of infection, -1 unknown (factions: M6) */
	gint     clan;       /* DFU VampireClans of the region */
};

G_DEFINE_FINAL_TYPE(LfVampirismInfection, lf_vampirism_infection, LF_TYPE_DISEASE_EFFECT)

/* a host that is already a vampire or lycanthrope is not infected */
static void
vampirism_infection_become_incumbent(LfIncumbentEffect *self)
{
	LfEffectManager *manager;

	manager = lf_effect_get_manager(LF_EFFECT(self));
	if (manager != NULL && lf_effects_c_get_racial_override(manager) != NULL)
		disease_end(LF_DISEASE_EFFECT(self));
}

/* a second infection ends at once (no doubled symptoms in time jumps) */
static void
infection_add_state(
	LfIncumbentEffect *self,
	LfIncumbentEffect *incumbent
){
	(void)incumbent;
	disease_end(LF_DISEASE_EFFECT(self));
}

static void
vampirism_infection_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfVampirismInfection *self;

	LF_EFFECT_CLASS(lf_vampirism_infection_parent_class)->start(effect, manager, caster);
	self = LF_VAMPIRISM_INFECTION(effect);
	self->starting_day = current_day(effect);
	self->region = -1;
	self->clan = lf_effects_c_table_int("diseases", "vampirism/default-clan",
	                                    LF_EFFECTS_C_CLAN_LYREZI);
}

/*
 * DFU DeployFullBlownVampirism: an evening two weeks later, the vampire
 * spells of the clan, the curse (which cures the infection), done.
 */
static void
vampirism_infection_deploy(LfVampirismInfection *self)
{
	g_autofree gchar *clan_path = NULL;
	g_autoptr(GArray) common = NULL;
	g_autoptr(GArray) clan = NULL;
	LfEffect *effect;
	LfEffectManager *manager;
	LfSession *session;
	LfWorldTime *clock;
	guint i;

	effect = LF_EFFECT(self);
	manager = lf_effect_get_manager(effect);
	session = lf_effects_c_get_session(manager);
	clock = session != NULL ? lf_session_get_world_time(session) : NULL;
	if (clock != NULL)
		lf_world_time_raise_time(clock, MAX(0.0, 2.0 * SECONDS_PER_WEEK +
		                         (gdouble)(DUSK_HOUR + 1 - lf_world_time_get_hour(clock)) * 3600.0));

	common = lf_effects_c_table_ints("diseases", "vampirism/common-spells");
	for (i = 0; i < common->len; i++)
		add_curse_spell(manager, g_array_index(common, gint, i), LF_EFFECTS_C_VAMPIRE_SPELL_TAG,
		                FALSE);
	clan_path = g_strdup_printf("vampirism/clan-spells/%d", self->clan);
	clan = lf_effects_c_table_ints("diseases", clan_path);
	for (i = 0; i < clan->len; i++)
		add_curse_spell(manager, g_array_index(clan, gint, i), LF_EFFECTS_C_VAMPIRE_SPELL_TAG,
		                FALSE);

	assign_curse(manager, LF_EFFECT_KEY_VAMPIRISM_CURSE);
	disease_end(LF_DISEASE_EFFECT(self));
}

/*
 * DFU ProgressDisease: after a day the warning dream, after three more
 * days the "death" and the curse.  The videos are the presentation's;
 * the stages follow the clock without waiting for them.
 */
static void
vampirism_infection_update(LfDiseaseEffect *disease)
{
	LfVampirismInfection *self;
	LfDiseaseEffectPrivate *priv;
	gint days_past;

	self = LF_VAMPIRISM_INFECTION(disease);
	priv = disease_priv(disease);
	if (!lf_incumbent_effect_is_incumbent(LF_INCUMBENT_EFFECT(self)) || priv->forced_rounds == 0 ||
	    priv->days_left == DISEASE_COMPLETED)
		return;
	days_past = (gint)(current_day(LF_EFFECT(self)) - self->starting_day);
	if (days_past > 0 && !self->dream_played) {
		self->dream_played = TRUE;
		priv->incubation_over = TRUE;
	} else if (days_past > 3 && self->dream_played && !self->death_played) {
		self->death_played = TRUE;
		vampirism_infection_deploy(self);
	}
}

static GVariant *
vampirism_infection_save(LfDiseaseEffect *disease)
{
	LfVampirismInfection *self;

	self = LF_VAMPIRISM_INFECTION(disease);
	return g_variant_new("(bbuii)", self->dream_played, self->death_played, self->starting_day,
	                     self->region, self->clan);
}

static void
vampirism_infection_restore(
	LfDiseaseEffect *disease,
	GVariant        *data
){
	LfVampirismInfection *self;

	self = LF_VAMPIRISM_INFECTION(disease);
	if (g_variant_is_of_type(data, G_VARIANT_TYPE("(bbuii)")))
		g_variant_get(data, "(bbuii)", &self->dream_played, &self->death_played,
		              &self->starting_day, &self->region, &self->clan);
}

static void
lf_vampirism_infection_class_init(LfVampirismInfectionClass *klass)
{
	LF_EFFECT_CLASS(klass)->start = vampirism_infection_start;
	LF_INCUMBENT_EFFECT_CLASS(klass)->become_incumbent = vampirism_infection_become_incumbent;
	LF_INCUMBENT_EFFECT_CLASS(klass)->add_state = infection_add_state;
	LF_DISEASE_EFFECT_CLASS(klass)->update_disease = vampirism_infection_update;
	LF_DISEASE_EFFECT_CLASS(klass)->custom_save_data = vampirism_infection_save;
	LF_DISEASE_EFFECT_CLASS(klass)->custom_restore_data = vampirism_infection_restore;
}

static void
lf_vampirism_infection_init(LfVampirismInfection *self)
{
	disease_props(LF_DISEASE_EFFECT(self), LF_EFFECT_KEY_VAMPIRISM_INFECTION, LF_DISEASE_NONE);
	lf_effect_set_bypass_saving_throws(LF_EFFECT(self), TRUE);
	self->region = -1;
	self->clan = LF_EFFECTS_C_CLAN_LYREZI;
}

gint
lf_effects_c_infection_clan(LfEffect *infection)
{
	if (!LF_IS_VAMPIRISM_INFECTION(infection))
		return LF_EFFECTS_C_CLAN_LYREZI;
	return LF_VAMPIRISM_INFECTION(infection)->clan;
}

/* ------------------------------------------------------------------ */
/* Lycanthropy infections (DFU LycanthropyInfection, private abstract)  */

#define LF_TYPE_LYCANTHROPY_INFECTION (lf_lycanthropy_infection_get_type())
G_DECLARE_DERIVABLE_TYPE(LfLycanthropyInfection, lf_lycanthropy_infection, LF,
                         LYCANTHROPY_INFECTION, LfDiseaseEffect)

struct _LfLycanthropyInfectionClass {
	LfDiseaseEffectClass parent_class;
};

typedef struct {
	LfLycanthropy type;
	guint32       starting_day;
	gboolean      dream_played;
	gboolean      deployed;
} LfLycanthropyInfectionPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfLycanthropyInfection, lf_lycanthropy_infection,
                                    LF_TYPE_DISEASE_EFFECT)

static LfLycanthropyInfectionPrivate *
infection_priv(LfLycanthropyInfection *self)
{
	return (LfLycanthropyInfectionPrivate *)lf_lycanthropy_infection_get_instance_private(self);
}

/*
 * DFU BecomeIncumbent: no infection over a curse or without a kind, and
 * none of the opposite kind while the other one runs.
 */
static void
lycanthropy_infection_become_incumbent(LfIncumbentEffect *incumbent)
{
	LfLycanthropyInfection *self;
	LfEffectManager *manager;
	const gchar *other;

	self = LF_LYCANTHROPY_INFECTION(incumbent);
	manager = lf_effect_get_manager(LF_EFFECT(self));
	if (manager == NULL)
		return;
	if (lf_effects_c_get_racial_override(manager) != NULL ||
	    infection_priv(self)->type == LF_LYCANTHROPY_NONE) {
		disease_end(LF_DISEASE_EFFECT(self));
		return;
	}
	other = infection_priv(self)->type == LF_LYCANTHROPY_WEREWOLF ? LF_EFFECT_KEY_WEREBOAR_INFECTION
	                                                              : LF_EFFECT_KEY_WEREWOLF_INFECTION;
	if (lf_effect_manager_find_incumbent(manager, other) != NULL)
		disease_end(LF_DISEASE_EFFECT(self));
}

static void
lycanthropy_infection_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_lycanthropy_infection_parent_class)->start(effect, manager, caster);
	infection_priv(LF_LYCANTHROPY_INFECTION(effect))->starting_day = current_day(effect);
}

/*
 * DFU DeployFullBlownLycanthropy (Werewolf/WereboarInfection): the
 * shapechange spell, the curse of the infection's kind, done.
 */
static void
lycanthropy_infection_deploy(LfLycanthropyInfection *self)
{
	LfEffectManager *manager;

	manager = lf_effect_get_manager(LF_EFFECT(self));
	add_curse_spell(manager, lf_effects_c_table_int("diseases", "lycanthropy/spell", 92),
	                LF_EFFECTS_C_LYCANTHROPY_SPELL_TAG, TRUE);
	assign_curse(manager, LF_EFFECT_KEY_LYCANTHROPY_CURSE);
	lf_effects_c_set_lycanthropy_type(manager, infection_priv(self)->type);
	disease_end(LF_DISEASE_EFFECT(self));
}

/* DFU ProgressDisease: the dream after a day, the curse after three more */
static void
lycanthropy_infection_update(LfDiseaseEffect *disease)
{
	LfLycanthropyInfection *self;
	LfLycanthropyInfectionPrivate *ipriv;
	LfDiseaseEffectPrivate *priv;
	gint days_past;

	self = LF_LYCANTHROPY_INFECTION(disease);
	ipriv = infection_priv(self);
	priv = disease_priv(disease);
	if (!lf_incumbent_effect_is_incumbent(LF_INCUMBENT_EFFECT(self)) || priv->forced_rounds == 0 ||
	    priv->days_left == DISEASE_COMPLETED)
		return;
	days_past = (gint)(current_day(LF_EFFECT(self)) - ipriv->starting_day);
	if (days_past > 0 && !ipriv->dream_played) {
		ipriv->dream_played = TRUE;
		priv->incubation_over = TRUE;
	} else if (days_past > 3 && ipriv->dream_played && !ipriv->deployed) {
		ipriv->deployed = TRUE;
		lycanthropy_infection_deploy(self);
	}
}

static GVariant *
lycanthropy_infection_save(LfDiseaseEffect *disease)
{
	LfLycanthropyInfectionPrivate *ipriv;

	ipriv = infection_priv(LF_LYCANTHROPY_INFECTION(disease));
	return g_variant_new("(ibbu)", (gint32)ipriv->type, ipriv->dream_played, ipriv->deployed,
	                     ipriv->starting_day);
}

static void
lycanthropy_infection_restore(
	LfDiseaseEffect *disease,
	GVariant        *data
){
	LfLycanthropyInfectionPrivate *ipriv;
	gint32 type;

	ipriv = infection_priv(LF_LYCANTHROPY_INFECTION(disease));
	if (!g_variant_is_of_type(data, G_VARIANT_TYPE("(ibbu)")))
		return;
	g_variant_get(data, "(ibbu)", &type, &ipriv->dream_played, &ipriv->deployed,
	              &ipriv->starting_day);
	if (type == LF_LYCANTHROPY_WEREWOLF || type == LF_LYCANTHROPY_WEREBOAR)
		ipriv->type = (LfLycanthropy)type;
}

static void
lf_lycanthropy_infection_class_init(LfLycanthropyInfectionClass *klass)
{
	LF_EFFECT_CLASS(klass)->start = lycanthropy_infection_start;
	LF_INCUMBENT_EFFECT_CLASS(klass)->become_incumbent = lycanthropy_infection_become_incumbent;
	LF_INCUMBENT_EFFECT_CLASS(klass)->add_state = infection_add_state;
	LF_DISEASE_EFFECT_CLASS(klass)->update_disease = lycanthropy_infection_update;
	LF_DISEASE_EFFECT_CLASS(klass)->custom_save_data = lycanthropy_infection_save;
	LF_DISEASE_EFFECT_CLASS(klass)->custom_restore_data = lycanthropy_infection_restore;
}

static void
lf_lycanthropy_infection_init(LfLycanthropyInfection *self)
{
	infection_priv(self)->type = LF_LYCANTHROPY_NONE;
	lf_effect_set_bypass_saving_throws(LF_EFFECT(self), TRUE);
}

LfLycanthropy
lf_effects_c_infection_lycanthropy(LfEffect *infection)
{
	if (!LF_IS_LYCANTHROPY_INFECTION(infection))
		return LF_LYCANTHROPY_NONE;
	return infection_priv(LF_LYCANTHROPY_INFECTION(infection))->type;
}

/* DFU WerewolfInfection */
#define LF_TYPE_WEREWOLF_INFECTION (lf_werewolf_infection_get_type())
G_DECLARE_FINAL_TYPE(LfWerewolfInfection, lf_werewolf_infection, LF, WEREWOLF_INFECTION,
                     LfLycanthropyInfection)

struct _LfWerewolfInfection {
	LfLycanthropyInfection parent_instance;
};

G_DEFINE_FINAL_TYPE(LfWerewolfInfection, lf_werewolf_infection, LF_TYPE_LYCANTHROPY_INFECTION)

static void
lf_werewolf_infection_class_init(LfWerewolfInfectionClass *klass)
{
	(void)klass;
}

static void
lf_werewolf_infection_init(LfWerewolfInfection *self)
{
	disease_props(LF_DISEASE_EFFECT(self), LF_EFFECT_KEY_WEREWOLF_INFECTION, LF_DISEASE_NONE);
	infection_priv(LF_LYCANTHROPY_INFECTION(self))->type = LF_LYCANTHROPY_WEREWOLF;
}

/* DFU WereboarInfection */
#define LF_TYPE_WEREBOAR_INFECTION (lf_wereboar_infection_get_type())
G_DECLARE_FINAL_TYPE(LfWereboarInfection, lf_wereboar_infection, LF, WEREBOAR_INFECTION,
                     LfLycanthropyInfection)

struct _LfWereboarInfection {
	LfLycanthropyInfection parent_instance;
};

G_DEFINE_FINAL_TYPE(LfWereboarInfection, lf_wereboar_infection, LF_TYPE_LYCANTHROPY_INFECTION)

static void
lf_wereboar_infection_class_init(LfWereboarInfectionClass *klass)
{
	(void)klass;
}

static void
lf_wereboar_infection_init(LfWereboarInfection *self)
{
	disease_props(LF_DISEASE_EFFECT(self), LF_EFFECT_KEY_WEREBOAR_INFECTION, LF_DISEASE_NONE);
	infection_priv(LF_LYCANTHROPY_INFECTION(self))->type = LF_LYCANTHROPY_WEREBOAR;
}

/* ------------------------------------------------------------------ */
/* registration                                                         */

void
lf_effects_register_diseases(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));

	/* DFU's directory order */
	lf_effects_register_one(registry, lf_blood_rot_effect_get_type());
	lf_effects_register_one(registry, lf_brain_fever_effect_get_type());
	lf_effects_register_one(registry, lf_calirons_curse_effect_get_type());
	lf_effects_register_one(registry, lf_cholera_effect_get_type());
	lf_effects_register_one(registry, lf_chrondiasis_effect_get_type());
	lf_effects_register_one(registry, lf_consumption_effect_get_type());
	lf_effects_register_one(registry, lf_dementia_effect_get_type());
	lf_effects_register_one(registry, lf_leprosy_effect_get_type());
	lf_effects_register_one(registry, lf_plague_effect_get_type());
	lf_effects_register_one(registry, lf_red_death_effect_get_type());
	lf_effects_register_one(registry, lf_stomach_rot_effect_get_type());
	lf_effects_register_one(registry, lf_swamp_rot_effect_get_type());
	lf_effects_register_one(registry, lf_typhoid_fever_effect_get_type());
	lf_effects_register_one(registry, LF_TYPE_VAMPIRISM_INFECTION);
	lf_effects_register_one(registry, LF_TYPE_WEREBOAR_INFECTION);
	lf_effects_register_one(registry, LF_TYPE_WEREWOLF_INFECTION);
	lf_effects_register_one(registry, lf_witches_pox_effect_get_type());
	lf_effects_register_one(registry, lf_wizard_fever_effect_get_type());
	lf_effects_register_one(registry, lf_wound_rot_effect_get_type());
	lf_effects_register_one(registry, lf_yellow_fever_effect_get_type());
}

/* ------------------------------------------------------------------ */
/* infections from the game (DFU FormulaHelper)                         */

LfEffectBundle *
lf_effects_c_create_infection(
	LfEffectManager *manager,
	const gchar     *key
){
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), NULL);

	return lf_effect_manager_create_bundle_for_key(manager, LF_BUNDLE_TYPE_DISEASE, key);
}

/* a random number source for the rolls around @entity */
static LfRandom *
entity_random(LfEntity *entity)
{
	return lf_effect_manager_get_random(lf_entity_get_effects(entity));
}

gboolean
lf_effects_c_inflict_disease(
	LfEntity        *target,
	const LfDisease *list,
	guint            n_list
){
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectManager *manager;
	LfDisease disease;

	g_return_val_if_fail(LF_IS_ENTITY(target), FALSE);

	if (list == NULL || n_list == 0 || !LF_IS_PLAYER(target) || lf_entity_get_level(target) == 1)
		return FALSE;
	manager = lf_entity_get_effects(target);
	if (lf_magic_saving_throw(LF_RESIST_ELEMENT_DISEASE_OR_POISON,
	                          LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_DISEASE), target, 0,
	                          entity_random(target)) == 0)
		return FALSE;
	disease = list[lf_random_range(entity_random(target), 0, (gint)n_list)];
	bundle = lf_effect_manager_create_disease(manager, disease);
	return lf_effect_manager_assign_bundle(manager, bundle,
	                                       LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS) != NULL;
}

/* the player's race is immune to poison (DFU GetLiveRaceTemplate) */
static gboolean
race_immune_to_poison(LfEntity *target)
{
	g_autoptr(LfRaceTemplate) race = NULL;

	if (!LF_IS_PLAYER(target))
		return FALSE;
	race = lf_race_template_lookup(lf_tables_get_default(), lf_player_get_race(LF_PLAYER(target)),
	                               NULL);
	return race != NULL &&
	       (race->immunity_flags & LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_POISON)) != 0;
}

gboolean
lf_effects_c_inflict_poison(
	LfEntity *attacker,
	LfEntity *target,
	LfPoison  poison,
	gboolean  bypass_resistance
){
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectManager *manager;
	const gchar *key;

	g_return_val_if_fail(LF_IS_ENTITY(target), FALSE);

	(void)attacker;
	key = lf_poison_get_effect_key(poison);
	if (key == NULL)
		return FALSE;
	/* AI careers' immunity is ignored in classic, but not the player's */
	if (lf_entity_get_tolerance(target, LF_RESISTANCE_POISON) == LF_TOLERANCE_IMMUNE ||
	    race_immune_to_poison(target))
		return FALSE;
	if (!bypass_resistance &&
	    lf_magic_saving_throw(LF_RESIST_ELEMENT_DISEASE_OR_POISON,
	                          LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_POISON), target, 0,
	                          entity_random(target)) == 0)
		return FALSE;
	if (lf_entity_get_level(target) == 1)
		return FALSE;
	manager = lf_entity_get_effects(target);
	bundle = lf_effect_manager_create_bundle_for_key(manager, LF_BUNDLE_TYPE_POISON, key);
	return lf_effect_manager_assign_bundle(manager, bundle,
	                                       LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS) != NULL;
}

/* a disease list of diseases.yaml ("a", "b", "c") */
static GArray *
disease_list(const gchar *name)
{
	g_autofree gchar *path = NULL;

	path = g_strdup_printf("disease-lists/%s", name);
	return lf_effects_c_table_ints("diseases", path);
}

/* InflictDisease with a named list */
static void
inflict_from_list(
	LfEntity    *target,
	const gchar *name
){
	g_autoptr(GArray) list = NULL;
	g_autofree LfDisease *diseases = NULL;
	guint i;

	if (name == NULL)
		return;
	list = disease_list(name);
	if (list->len == 0)
		return;
	diseases = g_new(LfDisease, list->len);
	for (i = 0; i < list->len; i++)
		diseases[i] = (LfDisease)g_array_index(list, gint, i);
	lf_effects_c_inflict_disease(target, diseases, list->len);
}

/* DFU: a special infection lands at specialInfectionChance percent */
static gboolean
special_infection_roll(LfEntity *target)
{
	gdouble chance;

	chance = lf_effects_c_table_double("diseases", "monster-hits/special-infection-chance", 0.6);
	return (gdouble)lf_random_float_range(entity_random(target), 0.0f, 100.0f) <= chance;
}

/* the player catches the stage one infection @key */
static void
special_infection(
	LfEntity    *target,
	const gchar *key
){
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectManager *manager;

	manager = lf_entity_get_effects(target);
	bundle = lf_effects_c_create_infection(manager, key);
	lf_effect_manager_assign_bundle(manager, bundle, LF_ASSIGN_FLAGS_SPECIAL_INFECTION);
	g_debug("magic: the player was infected (%s)", key);
}

/* the string member @key of a row, NULL when missing */
static const gchar *
row_string(
	GVariant    *row,
	const gchar *key
){
	const gchar *value;

	if (!g_variant_lookup(row, key, "&s", &value))
		return NULL;
	return value;
}

/* a number member of a row (integers convert) */
static gdouble
row_number(
	GVariant    *row,
	const gchar *key,
	gdouble      fallback
){
	g_autoptr(GVariant) value = NULL;

	value = g_variant_lookup_value(row, key, NULL);
	if (value == NULL)
		return fallback;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		return (gdouble)g_variant_get_int64(value);
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		return g_variant_get_double(value);
	return fallback;
}

/* the monster-hits row of @mobile_id, NULL when its hits do nothing more */
static GVariant *
monster_rule(gint mobile_id)
{
	g_autoptr(GVariant) rows = NULL;
	gsize i;

	rows = lf_tables_lookup(lf_tables_get_default(), "diseases", "monster-hits/monsters");
	if (rows == NULL || !g_variant_is_of_type(rows, G_VARIANT_TYPE("av")))
		return NULL;
	for (i = 0; i < g_variant_n_children(rows); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) row = NULL;

		boxed = g_variant_get_child_value(rows, i);
		row = g_variant_get_variant(boxed);
		if (g_variant_is_of_type(row, G_VARIANT_TYPE_VARDICT) &&
		    (gint)row_number(row, "mobile", -1.0) == mobile_id)
			return g_steal_pointer(&row);
	}
	return NULL;
}

/*
 * on_hit_rule:
 * The rule of an enemy pack's OnHit code (data/tables/enemy-expansion.yaml
 * `on-hit`): a row naming a classic `mobile` stands for that monster's
 * own rule; any other row is the rule itself.  NULL for an unknown code.
 */
static GVariant *
on_hit_rule(gint code)
{
	g_autoptr(GVariant) rows = NULL;
	gsize i;

	rows = lf_tables_lookup(lf_tables_get_default(), "enemy-expansion", "on-hit");
	if (rows == NULL || !g_variant_is_of_type(rows, G_VARIANT_TYPE("av")))
		return NULL;
	for (i = 0; i < g_variant_n_children(rows); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) row = NULL;

		boxed = g_variant_get_child_value(rows, i);
		row = g_variant_get_variant(boxed);
		if (!g_variant_is_of_type(row, G_VARIANT_TYPE_VARDICT) ||
		    (gint)row_number(row, "code", -1.0) != code)
			continue;
		if (row_number(row, "mobile", -1.0) >= 0.0)
			return monster_rule((gint)row_number(row, "mobile", -1.0));
		return g_steal_pointer(&row);
	}
	return NULL;
}

/*
 * monster_paralyze:
 * DFU (spiders, scorpions): unless the target already is paralysed, the
 * monster readies the standard paralysis spell for free; its manager
 * casts a ready enemy spell at the next tick.
 */
static void
monster_paralyze(
	LfEntity *attacker,
	LfEntity *target,
	gint      spell_id
){
	g_autoptr(GError) error = NULL;

	if (lf_effect_manager_find_incumbent(lf_entity_get_effects(target), LF_EFFECT_KEY_PARALYZE) !=
	    NULL)
		return;
	if (!lf_effect_manager_set_ready_spell_classic(lf_entity_get_effects(attacker), spell_id, TRUE,
	                                               &error))
		g_debug("magic: %s cannot ready spell %d: %s", lf_entity_get_name(attacker), spell_id,
		        error->message);
}

/*
 * monster_ready_spell:
 * An enemy pack's on-hit spell, readied the way the spiders ready their
 * paralysis (free, cast at the next tick): unless the target already
 * carries the effect @unless (NULL: always).
 */
static void
monster_ready_spell(
	LfEntity    *attacker,
	LfEntity    *target,
	gint         spell_id,
	const gchar *unless
){
	g_autoptr(GError) error = NULL;

	if (spell_id < 0)
		return;
	if (unless != NULL &&
	    lf_effect_manager_find_incumbent(lf_entity_get_effects(target), unless) != NULL)
		return;
	if (!lf_effect_manager_set_ready_spell_classic(lf_entity_get_effects(attacker), spell_id, TRUE,
	                                               &error))
		g_debug("magic: %s cannot ready spell %d: %s", lf_entity_get_name(attacker), spell_id,
		        error->message);
}

void
lf_effects_c_on_monster_hit(
	LfEntity *attacker,
	LfEntity *target,
	gint      damage
){
	g_autoptr(GVariant) rule = NULL;
	const LfMobileEnemy *definition;
	const gchar *effect;

	g_return_if_fail(LF_IS_ENTITY(attacker));
	g_return_if_fail(LF_IS_ENTITY(target));

	if (!LF_IS_ENEMY(attacker) || damage <= 0)
		return;
	/* an enemy pack's OnHit code replaces the rule of the mobile id */
	definition = lf_enemy_get_definition(LF_ENEMY(attacker));
	if (definition != NULL && definition->on_hit > 0)
		rule = on_hit_rule(definition->on_hit);
	else
		rule = monster_rule(lf_enemy_get_mobile_id(LF_ENEMY(attacker)));
	if (rule == NULL)
		return;
	effect = row_string(rule, "effect");

	if (g_strcmp0(effect, "disease") == 0) {
		if (lf_random_success_roll(entity_random(target), (gint)row_number(rule, "chance", 0.0)))
			inflict_from_list(target, row_string(rule, "list"));
	} else if (g_strcmp0(effect, "paralyze") == 0) {
		monster_paralyze(attacker, target, (gint)row_number(rule, "spell", 66.0));
	} else if (g_strcmp0(effect, "spell") == 0) {
		monster_ready_spell(attacker, target, (gint)row_number(rule, "spell", -1.0),
		                    row_string(rule, "unless"));
	} else if (g_strcmp0(effect, "fatigue") == 0) {
		/* DFU FatigueDamage: 2 fatigue points (x64) per point of damage */
		lf_entity_set_fatigue(target, lf_entity_get_fatigue(target) - damage * 2 * 64);
	} else if (g_strcmp0(effect, "werewolf") == 0 || g_strcmp0(effect, "wereboar") == 0) {
		if (LF_IS_PLAYER(target) && special_infection_roll(target))
			special_infection(target, g_strcmp0(effect, "werewolf") == 0
			                          ? LF_EFFECT_KEY_WEREWOLF_INFECTION
			                          : LF_EFFECT_KEY_WEREBOAR_INFECTION);
	} else if (g_strcmp0(effect, "vampirism") == 0) {
		gdouble chance;
		gdouble roll;

		/* one roll: below the special chance the vampirism, else a
		 * disease of the list below its own chance */
		chance = lf_effects_c_table_double("diseases", "monster-hits/special-infection-chance",
		                                   0.6);
		roll = (gdouble)lf_random_float_range(entity_random(target), 0.0f, 100.0f);
		if (roll <= chance && LF_IS_PLAYER(target))
			special_infection(target, LF_EFFECT_KEY_VAMPIRISM_INFECTION);
		else if (roll <= row_number(rule, "disease-chance", 2.0))
			inflict_from_list(target, row_string(rule, "disease-list"));
	}
}

/* ------------------------------------------------------------------ */
/* lf_effects_attach()                                                  */

/* the session a hook handler serves (weak: the bus may outlive it) */
typedef struct {
	LfSession *session;
} AttachData;

static void
attach_data_free(gpointer data)
{
	AttachData *attach;

	attach = (AttachData *)data;
	g_clear_weak_pointer(&attach->session);
	g_free(attach);
}

static AttachData *
attach_data_new(LfSession *session)
{
	AttachData *attach;

	attach = g_new0(AttachData, 1);
	g_set_weak_pointer(&attach->session, session);
	return attach;
}

/* the entity of @load_id in @session (the player included) */
static LfEntity *
find_entity(
	LfSession *session,
	gint64     load_id
){
	LfEntityManager *entities;
	LfPlayer *player;

	player = lf_session_get_player(session);
	if (player != NULL && (gint64)lf_entity_get_load_id(LF_ENTITY(player)) == load_id)
		return LF_ENTITY(player);
	entities = lf_session_get_entities(session);
	return entities != NULL ? lf_entity_manager_find(entities, (guint64)load_id) : NULL;
}

/*
 * on_damage:
 * The last handler of the damage transform: a melee or natural hit that
 * still deals damage brings the monster's specials (OnMonsterHit), a
 * poisoned weapon's poison (InflictPoison; the weapon is clean again)
 * and, for the player's strikes, the curses' weapon hit (a vampire
 * feeds).
 */
static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	AttachData *attach;
	LfEntity *target;
	LfEntity *attacker;
	LfItem *weapon;
	const gchar *source;
	gint64 amount;
	gint64 attacker_id;

	attach = (AttachData *)user_data;
	if (attach->session == NULL)
		return FALSE;
	amount = lf_hook_event_get_int(event, "amount", 0);
	source = lf_hook_event_get_string(event, "source");
	/* an absent field means no attacker: the id itself may be any 64-bit
	 * value (run-time ids start at LF_ENTITY_DYNAMIC_LOAD_ID_BASE and are
	 * negative as a gint64), so its sign says nothing */
	attacker_id = lf_hook_event_get_int(event, "attacker-load-id", 0);
	if (amount <= 0 || !lf_hook_event_has_field(event, "attacker-load-id") ||
	    (g_strcmp0(source, "melee") != 0 && g_strcmp0(source, "hand-to-hand") != 0))
		return FALSE;
	target = LF_IS_ENTITY(lf_hook_event_get_subject(event))
	         ? LF_ENTITY(lf_hook_event_get_subject(event)) : NULL;
	attacker = find_entity(attach->session, attacker_id);
	if (target == NULL || attacker == NULL || attacker == target)
		return FALSE;

	/* a poisoned weapon poisons its victim once */
	weapon = lf_equip_table_get_item(lf_entity_get_equipment(attacker), LF_EQUIP_SLOT_RIGHT_HAND);
	if (g_strcmp0(source, "melee") == 0 && weapon != NULL &&
	    lf_item_get_poison(weapon) != LF_POISON_NONE) {
		lf_effects_c_inflict_poison(attacker, target, lf_item_get_poison(weapon), FALSE);
		lf_item_set_poison(weapon, LF_POISON_NONE);
	}

	if (LF_IS_ENEMY(attacker))
		lf_effects_c_on_monster_hit(attacker, target, (gint)amount);
	else if (LF_IS_PLAYER(attacker))
		lf_effects_c_weapon_hit(lf_entity_get_effects(attacker), target);
	return FALSE;
}

/* a lycanthrope player that killed an innocent is sated (DFU KilledInnocent) */
static gboolean
on_entity_died(
	LfHookEvent *event,
	gpointer     user_data
){
	AttachData *attach;
	LfPlayer *player;
	LfEntity *victim;
	gint64 killer_id;

	attach = (AttachData *)user_data;
	if (attach->session == NULL)
		return FALSE;
	player = lf_session_get_player(attach->session);
	killer_id = lf_hook_event_get_int(event, "killer-load-id", -1);
	if (player == NULL || killer_id != (gint64)lf_entity_get_load_id(LF_ENTITY(player)))
		return FALSE;
	victim = LF_IS_ENTITY(lf_hook_event_get_subject(event))
	         ? LF_ENTITY(lf_hook_event_get_subject(event)) : NULL;
	if (victim != NULL)
		lf_effects_c_weapon_hit(lf_entity_get_effects(LF_ENTITY(player)), victim);
	return FALSE;
}

/* the Wabbajack's replaced enemies go at the next magic round */
static gboolean
on_magic_round(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	(void)user_data;
	lf_effects_c_release_replaced();
	return FALSE;
}

/*
 * The handlers are connected once per session to its hook bus (owner
 * "builtin-effects"); they look the player up at every event, so they
 * follow the session's player across new games and loads.  The
 * vampire's sunlight and holy place damage is Passive-Specials' (the
 * player always carries it), as in DFU.
 */
void
lf_effects_attach(LfSession *session)
{
	LfHookBus *hooks;

	g_return_if_fail(LF_IS_SESSION(session));

	lf_effects_c_set_attached_session(session);
	if (g_object_get_data(G_OBJECT(session), "lf-effects-attached") != NULL)
		return;
	hooks = lf_session_get_hooks(session);
	if (hooks == NULL)
		return;
	g_object_set_data(G_OBJECT(session), "lf-effects-attached", GINT_TO_POINTER(1));
	lf_hook_bus_connect_full(hooks, LF_HOOK_DAMAGE, "builtin-effects", on_damage,
	                         attach_data_new(session), attach_data_free, G_MAXINT);
	lf_hook_bus_connect_full(hooks, LF_HOOK_ENTITY_DIED, "builtin-effects", on_entity_died,
	                         attach_data_new(session), attach_data_free, LF_HOOK_PRIORITY_LATE);
	lf_hook_bus_connect_full(hooks, LF_HOOK_MAGIC_ROUND, "builtin-effects", on_magic_round,
	                         NULL, NULL, LF_HOOK_PRIORITY_LATE);
}

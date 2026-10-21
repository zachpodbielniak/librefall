/*
 * lf-mastery.c - skills past 100, master perks, the leveling choice,
 * arcane specialisations and signature spells of a session's player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.4.  Object data of the session.  The options reach the
 * rules in three ways:
 *
 *   - `progression.softcap` and the character's leveling mode go to the
 *     session's LfProgression, which applies them to every player it
 *     follows (lf_player_raise_skills() does the climb and the level);
 *   - the master perks, the specialisation and the signature spell are
 *     handlers of formula hooks (to-hit, attack damage, prices, locks,
 *     speed, falls, skill gains, and the M11 spell cost and magnitude),
 *     connected only while an option needs them, so a plain run emits
 *     no formula event of ours;
 *   - the signature spell's growth and its extra effect come from the
 *     effect manager (lf_mastery_note_cast(), lf_mastery_decorate_spell()).
 *
 * The character's choices are saved in the section "mastery" (version
 * 1); a load without it (an older save) restores a classic character.
 * See docs/entity/mastery.org.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <string.h>

#define MASTERY_DATA_KEY  "lf-mastery"
#define MASTERY_OWNER     "mastery"
#define MASTERY_STATE_VERSION (1u)

/* the arcane perks' sizes (percent) */
#define SPECIALISATION_COST (10)
#define SPECIALISATION_MAGNITUDE (10)
#define ECONOMY_PER_RANK (5)
#define POTENCY_PER_RANK (5)
#define ARCHMAGE_COST (10)
#define ARCHMAGE_MAGNITUDE (10)

/* the signature spell's extra effect */
#define RIDER_HARMFUL "Damage-Fatigue"
#define RIDER_HELPFUL "Heal-Fatigue"

enum {
	HOOK_TO_HIT,
	HOOK_ATTACK_DAMAGE,
	HOOK_PRICE,
	HOOK_LOCKPICK,
	HOOK_MOVE_SPEED,
	HOOK_FALL_DAMAGE,
	HOOK_SKILL_GAIN,
	HOOK_SPELL_COST,
	HOOK_SPELL_MAGNITUDE,
	HOOK_CLIMB,
	HOOK_DAMAGE_SEEN,
	N_FORMULA_HOOKS
};

enum {
	SIGNAL_MASTER_PERK,
	SIGNAL_SIGNATURE_LEVEL,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfMastery {
	GObject           parent_instance;

	LfSession        *session;     /* weak */
	LfHookBus        *hooks;       /* owned */
	LfConfig         *config;      /* owned */
	guint             formula_ids[N_FORMULA_HOOKS];
	guint             skill_raised_id;
	guint             new_game_id;
	guint             created_id;
	guint             load_id;

	/* the character */
	LfLevelingMode    leveling;
	LfSpecialisation  specialisation;
	gint              perks[LF_ARCANE_PERK_COUNT];
	gchar            *signature;
	gint              signature_level;
	gint              signature_casts;
	guint64           announced;   /* 1 << skill: mastery announced */

	/* the real-use law (G9): the best foe fought lately, not saved */
	gint              foe_level;
	gdouble           foe_time;

	/* character-created's choices wait for new-game, which resets */
	gboolean          pending;
	LfLevelingMode    pending_leveling;
	LfSpecialisation  pending_specialisation;

	/* a load restored the section (else the character is classic) */
	gboolean          restored;
};

G_DEFINE_FINAL_TYPE(LfMastery, lf_mastery, G_TYPE_OBJECT)

static void sync_hooks(LfMastery *self);

/* --- small helpers --- */

static gboolean
option_bool(
	LfMastery   *self,
	const gchar *name
){
	gboolean value;

	if (self->config == NULL)
		return FALSE;
	value = FALSE;
	g_object_get(self->config, name, &value, NULL);
	return value;
}

static LfPlayer *
player_of(LfMastery *self)
{
	return self->session != NULL ? lf_session_get_player(self->session) : NULL;
}

static LfProgression *
progression_of(LfMastery *self)
{
	return self->session != NULL ? lf_session_get_progression(self->session) : NULL;
}

static void
post(
	LfMastery   *self,
	const gchar *text
){
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

/* the specialisation counts only with its option */
static LfSpecialisation
active_specialisation(LfMastery *self)
{
	return option_bool(self, "progression-specialisations") ? self->specialisation
	                                                         : LF_SPECIALISATION_NONE;
}

/* the signature counts only with its option */
static const gchar *
active_signature(LfMastery *self)
{
	return option_bool(self, "progression-signature-spells") ? self->signature : NULL;
}

static LfSkill
skill_of_nick(const gchar *nick)
{
	gint value;

	if (nick == NULL || !lf_enum_from_nick(LF_TYPE_SKILL, nick, &value))
		return LF_SKILL_NONE;
	return (LfSkill)value;
}

/* the player's permanent value of @skill, 0 without a player */
static gint
base_skill(
	LfMastery *self,
	LfSkill    skill
){
	LfPlayer *player;

	player = player_of(self);
	if (player == NULL || skill < 0 || skill >= LF_SKILL_COUNT)
		return 0;
	return lf_entity_get_base_skill(LF_ENTITY(player), skill);
}

/* applies the softcap and the mode to the progression (and its player) */
static void
apply_rules(LfMastery *self)
{
	LfProgression *progression;

	progression = progression_of(self);
	if (progression == NULL)
		return;
	lf_progression_set_softcap(progression, option_bool(self, "progression-softcap"));
	if (lf_progression_get_leveling(progression) != self->leveling)
		lf_progression_set_leveling(progression, self->leveling);
}

/* --- GObject --- */

static void
disconnect_all(LfMastery *self)
{
	guint i;

	if (self->hooks == NULL)
		return;
	for (i = 0; i < N_FORMULA_HOOKS; i++) {
		if (self->formula_ids[i] != 0)
			lf_hook_bus_disconnect(self->hooks, self->formula_ids[i]);
		self->formula_ids[i] = 0;
	}
	if (self->skill_raised_id != 0)
		lf_hook_bus_disconnect(self->hooks, self->skill_raised_id);
	if (self->new_game_id != 0)
		lf_hook_bus_disconnect(self->hooks, self->new_game_id);
	if (self->created_id != 0)
		lf_hook_bus_disconnect(self->hooks, self->created_id);
	if (self->load_id != 0)
		lf_hook_bus_disconnect(self->hooks, self->load_id);
	self->skill_raised_id = 0;
	self->new_game_id = 0;
	self->created_id = 0;
	self->load_id = 0;
}

static void
lf_mastery_dispose(GObject *object)
{
	LfMastery *self;

	self = LF_MASTERY(object);
	disconnect_all(self);
	if (self->config != NULL)
		g_signal_handlers_disconnect_by_data(self->config, self);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);
	g_clear_weak_pointer(&self->session);

	G_OBJECT_CLASS(lf_mastery_parent_class)->dispose(object);
}

static void
lf_mastery_finalize(GObject *object)
{
	LfMastery *self;

	self = LF_MASTERY(object);
	g_free(self->signature);

	G_OBJECT_CLASS(lf_mastery_parent_class)->finalize(object);
}

static void
lf_mastery_class_init(LfMasteryClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_mastery_dispose;
	object_class->finalize = lf_mastery_finalize;

	/* documented in lf-mastery.h */
	signals[SIGNAL_MASTER_PERK] = g_signal_new("master-perk", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);
	signals[SIGNAL_SIGNATURE_LEVEL] = g_signal_new("signature-level", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);
}

static void
lf_mastery_init(LfMastery *self)
{
	self->leveling = LF_LEVELING_MODE_CLASSIC;
	self->specialisation = LF_SPECIALISATION_NONE;
	self->signature_level = 0;
}

/* --- the character's state --- */

void
lf_mastery_reset(LfMastery *self)
{
	LfLevelingMode mode;

	g_return_if_fail(LF_IS_MASTERY(self));

	mode = LF_LEVELING_MODE_CLASSIC;
	if (self->config != NULL)
		g_object_get(self->config, "progression-leveling", &mode, NULL);
	self->leveling = mode;
	self->specialisation = LF_SPECIALISATION_NONE;
	memset(self->perks, 0, sizeof(self->perks));
	g_clear_pointer(&self->signature, g_free);
	self->signature_level = 0;
	self->signature_casts = 0;
	self->announced = 0;
	apply_rules(self);
}

LfLevelingMode
lf_mastery_get_leveling(LfMastery *self)
{
	g_return_val_if_fail(LF_IS_MASTERY(self), LF_LEVELING_MODE_CLASSIC);

	return self->leveling;
}

void
lf_mastery_set_leveling(
	LfMastery      *self,
	LfLevelingMode  mode
){
	g_return_if_fail(LF_IS_MASTERY(self));
	g_return_if_fail(mode == LF_LEVELING_MODE_CLASSIC || mode == LF_LEVELING_MODE_REMASTERED);

	self->leveling = mode;
	apply_rules(self);
}

/* --- master perks --- */

gboolean
lf_mastery_is_master(
	LfMastery *self,
	LfSkill    skill
){
	g_return_val_if_fail(LF_IS_MASTERY(self), FALSE);

	if (skill < 0 || skill >= LF_SKILL_COUNT || !option_bool(self, "progression-master-perks"))
		return FALSE;
	return base_skill(self, skill) >= LF_SKILL_SOFT_CAP;
}

guint
lf_mastery_get_master_count(LfMastery *self)
{
	guint count;
	gint i;

	g_return_val_if_fail(LF_IS_MASTERY(self), 0);

	count = 0;
	for (i = 0; i < LF_SKILL_COUNT; i++) {
		if (lf_master_perk_get_kind((LfSkill)i) != LF_MASTER_PERK_KIND_NONE &&
		    lf_mastery_is_master(self, (LfSkill)i))
			count++;
	}
	return count;
}

/* the amount of the master perk of @skill when it works, else 0 */
static gint
perk_amount(
	LfMastery *self,
	LfSkill    skill
){
	return lf_mastery_is_master(self, skill) ? lf_master_perk_get_amount(skill) : 0;
}

const gchar *
lf_mastery_get_best_title(
	LfMastery *self,
	LfSkill   *out_skill
){
	const gchar *title;
	gint best;
	gint i;

	g_return_val_if_fail(LF_IS_MASTERY(self), NULL);

	if (out_skill != NULL)
		*out_skill = LF_SKILL_NONE;
	if (!option_bool(self, "progression-softcap"))
		return NULL;
	best = 0;
	title = NULL;
	for (i = 0; i < LF_SKILL_COUNT; i++) {
		gint value;

		value = base_skill(self, (LfSkill)i);
		if (value > best && lf_skill_softcap_title(value) != NULL) {
			best = value;
			title = lf_skill_softcap_title(value);
			if (out_skill != NULL)
				*out_skill = (LfSkill)i;
		}
	}
	return title;
}

gint
lf_mastery_get_best_base(LfMastery *self)
{
	gint best;
	gint i;

	g_return_val_if_fail(LF_IS_MASTERY(self), 0);

	best = 0;
	for (i = 0; i < LF_SKILL_COUNT; i++)
		best = MAX(best, base_skill(self, (LfSkill)i));
	return best;
}

gint
lf_mastery_get_perk_bonus(
	LfMastery *self,
	LfSkill    skill
){
	g_return_val_if_fail(LF_IS_MASTERY(self), 0);

	if (!option_bool(self, "progression-master-perks"))
		return 0;
	return perk_amount(self, skill);
}

/* --- specialisations --- */

LfSpecialisation
lf_mastery_get_specialisation(LfMastery *self)
{
	g_return_val_if_fail(LF_IS_MASTERY(self), LF_SPECIALISATION_NONE);

	return active_specialisation(self);
}

gboolean
lf_mastery_specialise(
	LfMastery         *self,
	LfSpecialisation   specialisation,
	GError           **error
){
	g_return_val_if_fail(LF_IS_MASTERY(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!option_bool(self, "progression-specialisations")) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "specialise: progression.specialisations is off");
		return FALSE;
	}
	if (specialisation <= LF_SPECIALISATION_NONE ||
	    specialisation > LF_SPECIALISATION_THAUMATURGY) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "specialise: no school %d",
		            (gint)specialisation);
		return FALSE;
	}
	if (self->specialisation != LF_SPECIALISATION_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "specialise: the character is a specialist of %s already",
		            lf_enum_to_nick(LF_TYPE_SPECIALISATION, (gint)self->specialisation));
		return FALSE;
	}
	self->specialisation = specialisation;
	memset(self->perks, 0, sizeof(self->perks));
	return TRUE;
}

gint
lf_mastery_get_perk_points(LfMastery *self)
{
	LfSpecialisation specialisation;

	g_return_val_if_fail(LF_IS_MASTERY(self), 0);

	specialisation = active_specialisation(self);
	if (specialisation == LF_SPECIALISATION_NONE)
		return 0;
	return lf_arcane_perk_points_for_skill(base_skill(self,
	                                                  lf_specialisation_get_skill(specialisation)));
}

gint
lf_mastery_get_perk_points_spent(LfMastery *self)
{
	gint spent;
	gint i;

	g_return_val_if_fail(LF_IS_MASTERY(self), 0);

	spent = 0;
	for (i = 0; i < LF_ARCANE_PERK_COUNT; i++)
		spent += self->perks[i];
	return spent;
}

gint
lf_mastery_get_perk_rank(
	LfMastery    *self,
	LfArcanePerk  perk
){
	g_return_val_if_fail(LF_IS_MASTERY(self), 0);

	if ((gint)perk < 0 || perk >= LF_ARCANE_PERK_COUNT ||
	    active_specialisation(self) == LF_SPECIALISATION_NONE)
		return 0;
	return self->perks[perk];
}

gboolean
lf_mastery_buy_perk(
	LfMastery     *self,
	LfArcanePerk   perk,
	GError       **error
){
	const gchar *nick;
	gint spent;

	g_return_val_if_fail(LF_IS_MASTERY(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if ((gint)perk < 0 || perk >= LF_ARCANE_PERK_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "perk: no perk %d", (gint)perk);
		return FALSE;
	}
	nick = lf_enum_to_nick(LF_TYPE_ARCANE_PERK, (gint)perk);
	if (active_specialisation(self) == LF_SPECIALISATION_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "perk %s: no specialisation", nick);
		return FALSE;
	}
	spent = lf_mastery_get_perk_points_spent(self);
	if (spent >= lf_mastery_get_perk_points(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "perk %s: no perk point left (%d earned)", nick,
		            lf_mastery_get_perk_points(self));
		return FALSE;
	}
	if (self->perks[perk] >= lf_arcane_perk_get_max_rank(perk)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "perk %s: at its top rank", nick);
		return FALSE;
	}
	if (spent < lf_arcane_perk_get_required_spent(perk)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "perk %s: needs %d points spent first (%d spent)", nick,
		            lf_arcane_perk_get_required_spent(perk), spent);
		return FALSE;
	}
	self->perks[perk]++;
	return TRUE;
}

/* --- signature spells --- */

const gchar *
lf_mastery_get_signature(LfMastery *self)
{
	g_return_val_if_fail(LF_IS_MASTERY(self), NULL);

	return active_signature(self);
}

gboolean
lf_mastery_set_signature(
	LfMastery    *self,
	const gchar  *name,
	GError      **error
){
	LfEffectBundleSettings *spell;
	LfSpellbook *book;
	LfPlayer *player;
	gint index;

	g_return_val_if_fail(LF_IS_MASTERY(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!option_bool(self, "progression-signature-spells")) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "signature: progression.signature-spells is off");
		return FALSE;
	}
	if (name == NULL || name[0] == '\0') {
		g_clear_pointer(&self->signature, g_free);
		self->signature_level = 0;
		self->signature_casts = 0;
		return TRUE;
	}
	player = player_of(self);
	book = player != NULL ? lf_entity_get_spellbook(LF_ENTITY(player)) : NULL;
	index = book != NULL ? lf_spellbook_find(book, name) : -1;
	spell = index >= 0 ? lf_spellbook_get_spell(book, (guint)index) : NULL;
	if (spell == NULL || spell->name == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "signature: the spellbook has no spell '%s'", name);
		return FALSE;
	}
	if (self->signature != NULL && g_ascii_strcasecmp(self->signature, name) == 0)
		return TRUE;
	/* the spellbook's own spelling */
	g_free(self->signature);
	self->signature = g_strdup(spell->name);
	self->signature_level = 1;
	self->signature_casts = 0;
	return TRUE;
}

gint
lf_mastery_get_signature_level(LfMastery *self)
{
	g_return_val_if_fail(LF_IS_MASTERY(self), 0);

	return active_signature(self) != NULL ? self->signature_level : 0;
}

gint
lf_mastery_get_signature_casts(LfMastery *self)
{
	g_return_val_if_fail(LF_IS_MASTERY(self), 0);

	return active_signature(self) != NULL ? self->signature_casts : 0;
}

/* whether @name is the active signature spell */
static gboolean
is_signature(
	LfMastery   *self,
	const gchar *name
){
	const gchar *signature;

	signature = active_signature(self);
	return signature != NULL && name != NULL && g_ascii_strcasecmp(signature, name) == 0;
}

gboolean
lf_mastery_note_cast(
	LfMastery                    *self,
	const LfEffectBundleSettings *settings
){
	gint needed;

	g_return_val_if_fail(LF_IS_MASTERY(self), FALSE);
	g_return_val_if_fail(settings != NULL, FALSE);

	if (!is_signature(self, settings->name) || self->signature_level >= LF_SIGNATURE_MAX_LEVEL)
		return FALSE;
	self->signature_casts++;
	needed = lf_signature_casts_for_level(self->signature_level);
	if (needed <= 0 || self->signature_casts < needed)
		return FALSE;
	self->signature_casts = 0;
	self->signature_level++;
	{
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("Your signature spell %s grows to level %d.", self->signature,
		                       self->signature_level);
		post(self, text);
	}
	g_signal_emit(self, signals[SIGNAL_SIGNATURE_LEVEL], 0, self->signature_level);
	return TRUE;
}

/* a spell that damages or drains its target */
static gboolean
is_harmful(const LfEffectBundleSettings *settings)
{
	guint i;

	for (i = 0; i < settings->effects->len; i++) {
		const LfEffectEntry *entry;

		entry = (const LfEffectEntry *)g_ptr_array_index(settings->effects, i);
		if (entry->key != NULL && (g_str_has_prefix(entry->key, "Damage") ||
		                           g_str_has_prefix(entry->key, "Drain") ||
		                           g_str_has_prefix(entry->key, "Paralyze")))
			return TRUE;
	}
	return FALSE;
}

LfEffectBundleSettings *
lf_mastery_decorate_spell(
	LfMastery              *self,
	LfEffectBundleSettings *settings
){
	LfEffectBundleSettings *copy;
	LfEffectSettings rider;
	gint strength;

	g_return_val_if_fail(LF_IS_MASTERY(self), NULL);
	g_return_val_if_fail(settings != NULL, NULL);

	if (!is_signature(self, settings->name) || self->signature_level < LF_SIGNATURE_RIDER_LEVEL)
		return lf_effect_bundle_settings_ref(settings);

	/* the rider: fatigue, 2 .. 5 points (doubled at the top level), and
	 * a point more every two caster levels; it lasts the moment it lands */
	strength = self->signature_level >= LF_SIGNATURE_MAX_LEVEL ? 2 : 1;
	lf_effect_settings_init_default(&rider);
	lf_effect_settings_set_duration(&rider, 1, 0, 1);
	lf_effect_settings_set_chance(&rider, 100, 0, 1);
	lf_effect_settings_set_magnitude(&rider, 2 * strength, 5 * strength, 1, strength, 2);
	copy = lf_effect_bundle_settings_copy(settings);
	lf_effect_bundle_settings_add_effect(copy, is_harmful(settings) ? RIDER_HARMFUL : RIDER_HELPFUL,
	                                     &rider);
	return copy;
}

/* --- the bonuses --- */

gint
lf_mastery_get_cost_reduction(
	LfMastery   *self,
	LfSkill      school,
	gdouble      share,
	const gchar *spell
){
	LfSpecialisation specialisation;
	gdouble school_part;
	gint reduction;

	g_return_val_if_fail(LF_IS_MASTERY(self), 0);

	share = CLAMP(share, 0.0, 1.0);
	school_part = 0.0;

	/* the school's master perk */
	if (lf_master_perk_get_kind(school) == LF_MASTER_PERK_KIND_SPELL_COST)
		school_part += (gdouble)perk_amount(self, school);

	/* the specialisation and its tree */
	specialisation = active_specialisation(self);
	if (specialisation != LF_SPECIALISATION_NONE &&
	    lf_specialisation_get_skill(specialisation) == school) {
		school_part += SPECIALISATION_COST;
		school_part += ECONOMY_PER_RANK * self->perks[LF_ARCANE_PERK_ECONOMY];
		if (self->perks[LF_ARCANE_PERK_ARCHMAGE] > 0)
			school_part += ARCHMAGE_COST;
	}
	reduction = (gint)(school_part * share + 0.5);

	/* the signature spell, whatever its schools */
	if (is_signature(self, spell))
		reduction += lf_signature_cost_reduction(self->signature_level);
	return CLAMP(reduction, 0, LF_MASTERY_MAX_COST_REDUCTION);
}

gint
lf_mastery_get_magnitude_bonus(
	LfMastery   *self,
	LfSkill      school,
	const gchar *spell
){
	LfSpecialisation specialisation;
	gint bonus;

	g_return_val_if_fail(LF_IS_MASTERY(self), 0);

	bonus = 0;
	specialisation = active_specialisation(self);
	if (specialisation != LF_SPECIALISATION_NONE &&
	    lf_specialisation_get_skill(specialisation) == school) {
		bonus += SPECIALISATION_MAGNITUDE;
		bonus += POTENCY_PER_RANK * self->perks[LF_ARCANE_PERK_POTENCY];
		if (self->perks[LF_ARCANE_PERK_ARCHMAGE] > 0)
			bonus += ARCHMAGE_MAGNITUDE;
	}
	if (is_signature(self, spell))
		bonus += lf_signature_magnitude_bonus(self->signature_level);
	return MAX(bonus, 0);
}

/* --- the formula hooks --- */

/* the weapon skill of an attack (the template's, hand-to-hand without) */
static LfSkill
attack_skill(LfHookEvent *event)
{
	gint64 weapon;

	weapon = lf_hook_event_get_int(event, "weapon-template", -1);
	if (weapon < 0)
		return LF_SKILL_HAND_TO_HAND;
	return lf_formulas_weapon_template_skill((gint)weapon);
}

/* scales the event's integer "value" by (100 + @percent) / 100 */
static void
scale_value(
	LfHookEvent *event,
	gint         percent
){
	gdouble value;

	if (percent == 0)
		return;
	value = lf_hook_event_get_double(event, "value", 0.0);
	lf_hook_event_set_int(event, "value",
	                      (gint64)(value * (gdouble)(100 + percent) / 100.0 + 0.5));
}

static gboolean
on_to_hit(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMastery *self;
	LfPlayer *player;
	gint64 value;

	self = LF_MASTERY(user_data);
	player = player_of(self);
	if (player == NULL)
		return FALSE;
	/* integer or floating, whichever an earlier handler stored */
	value = (gint64)floor(lf_hook_event_get_double(event, "value", 0.0) + 0.5);
	if (lf_hook_event_get_boolean(event, "player", FALSE))
		value += perk_amount(self, LF_SKILL_CRITICAL_STRIKE);
	if (lf_hook_event_get_object(event, "target") == (gpointer)player)
		value -= perk_amount(self, LF_SKILL_DODGING);
	lf_hook_event_set_int(event, "value", value);
	return FALSE;
}

static gboolean
on_attack_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMastery *self;
	LfSkill skill;

	self = LF_MASTERY(user_data);
	if (!lf_hook_event_get_boolean(event, "player", FALSE) ||
	    !lf_hook_event_get_boolean(event, "hit", FALSE))
		return FALSE;
	skill = attack_skill(event);
	if (lf_master_perk_get_kind(skill) == LF_MASTER_PERK_KIND_WEAPON_DAMAGE)
		scale_value(event, perk_amount(self, skill));
	/* G9: a backstab strikes harder for the master of the knife */
	if (lf_hook_event_get_boolean(event, "backstab", FALSE))
		scale_value(event, perk_amount(self, LF_SKILL_BACKSTABBING));
	return FALSE;
}

/* G9: the climbing master's checks are easier */
static gboolean
on_climb(
	LfHookEvent *event,
	gpointer     user_data
){
	gint64 value;

	value = (gint64)floor(lf_hook_event_get_double(event, "value", 0.0) + 0.5);
	lf_hook_event_set_int(event, "value", value + perk_amount(LF_MASTERY(user_data), LF_SKILL_CLIMBING));
	return FALSE;
}

static gboolean
on_price(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMastery *self;
	gint amount;

	self = LF_MASTERY(user_data);
	amount = perk_amount(self, LF_SKILL_MERCANTILE);
	scale_value(event, lf_hook_event_get_boolean(event, "selling", FALSE) ? amount : -amount);
	return FALSE;
}

static gboolean
on_lockpick(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMastery *self;

	self = LF_MASTERY(user_data);
	lf_hook_event_set_int(event, "value",
	                      (gint64)floor(lf_hook_event_get_double(event, "value", 0.0) + 0.5) +
	                      perk_amount(self, LF_SKILL_LOCKPICKING));
	return FALSE;
}

static gboolean
on_move_speed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMastery *self;
	gint percent;

	self = LF_MASTERY(user_data);
	percent = 0;
	if (lf_hook_event_get_boolean(event, "swimming", FALSE))
		percent = perk_amount(self, LF_SKILL_SWIMMING);
	else if (lf_hook_event_get_boolean(event, "sneaking", FALSE))
		percent = perk_amount(self, LF_SKILL_STEALTH);
	else if (lf_hook_event_get_boolean(event, "running", FALSE))
		percent = perk_amount(self, LF_SKILL_RUNNING);
	if (percent != 0)
		lf_hook_event_set_double(event, "value", lf_hook_event_get_double(event, "value", 0.0) *
		                         (gdouble)(100 + percent) / 100.0);
	return FALSE;
}

static gboolean
on_fall_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	scale_value(event, -perk_amount(LF_MASTERY(user_data), LF_SKILL_JUMPING));
	return FALSE;
}

/* is @skill one only a fight teaches (the weapon skills, dodging, the
 * schools of spells)? */
static gboolean
is_combat_skill(LfSkill skill)
{
	switch (skill) {
	case LF_SKILL_SHORT_BLADE:
	case LF_SKILL_LONG_BLADE:
	case LF_SKILL_AXE:
	case LF_SKILL_BLUNT_WEAPON:
	case LF_SKILL_HAND_TO_HAND:
	case LF_SKILL_ARCHERY:
	case LF_SKILL_CRITICAL_STRIKE:
	case LF_SKILL_BACKSTABBING:
	case LF_SKILL_DODGING:
	case LF_SKILL_DESTRUCTION:
		return TRUE;
	default:
		return FALSE;
	}
}

/*
 * on_damage_seen:
 * The real-use law's memory: the level of the strongest foe the player
 * struck or was struck by, and when.  A foe is the other side of any
 * blow with the player on one side.
 */
static gboolean
on_damage_seen(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMastery *self;
	LfEntityManager *entities;
	LfEntity *player;
	LfEntity *other;
	GObject *subject;

	self = LF_MASTERY(user_data);
	/* a blow god mode cancelled did not happen, for the real-use law */
	if (lf_hook_event_get_boolean(event, "god-mode", FALSE))
		return FALSE;
	player = player_of(self) != NULL ? LF_ENTITY(player_of(self)) : NULL;
	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	subject = lf_hook_event_get_subject(event);
	if (player == NULL || entities == NULL || !LF_IS_ENTITY(subject))
		return FALSE;
	other = NULL;
	if (subject == (GObject *)player && lf_hook_event_has_field(event, "attacker-load-id"))
		other = lf_entity_manager_find(entities, (guint64)lf_hook_event_get_int(event, "attacker-load-id", 0));
	else if (LF_IS_ENEMY(subject) && lf_hook_event_has_field(event, "attacker-load-id") &&
	         (guint64)lf_hook_event_get_int(event, "attacker-load-id", 0) == lf_entity_get_load_id(player))
		other = LF_ENTITY(subject);
	if (other == NULL || !LF_IS_ENEMY(other))
		return FALSE;
	self->foe_level = MAX(lf_entity_get_level(other), 1);
	self->foe_time = lf_session_get_time(self->session);
	return FALSE;
}

/* a use past 100 counts when a foe worth the trouble was fought lately */
#define REAL_USE_WINDOW_SECONDS (20.0)

gint
lf_mastery_real_use_level(gint skill_value)
{
	return 4 + MAX(skill_value - LF_SKILL_SOFT_CAP, 0) / 5;
}

/* studious: the specialised school's skill counts every use twice */
static gboolean
on_skill_gain(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMastery *self;
	LfSpecialisation specialisation;

	self = LF_MASTERY(user_data);

	/* --- G9: the real-use law (progression.real-use): past 100 a
	 * fighting skill learns only from fights against foes of at least
	 * lf_mastery_real_use_level() --- */
	if (option_bool(self, "progression-real-use")) {
		LfSkill used;

		used = skill_of_nick(lf_hook_event_get_string(event, "skill"));
		if (is_combat_skill(used) && base_skill(self, used) >= LF_SKILL_SOFT_CAP &&
		    (self->session == NULL ||
		     lf_session_get_time(self->session) - self->foe_time > REAL_USE_WINDOW_SECONDS ||
		     self->foe_level < lf_mastery_real_use_level(base_skill(self, used)))) {
			lf_hook_event_set_int(event, "value", 0);
			return FALSE;
		}
	}
	specialisation = active_specialisation(self);
	if (specialisation == LF_SPECIALISATION_NONE || self->perks[LF_ARCANE_PERK_STUDIOUS] <= 0 ||
	    skill_of_nick(lf_hook_event_get_string(event, "skill")) !=
	    lf_specialisation_get_skill(specialisation))
		return FALSE;
	lf_hook_event_set_int(event, "value",
	                      (gint64)floor(lf_hook_event_get_double(event, "value", 0.0) + 0.5) * 2);
	return FALSE;
}

static gboolean
on_spell_cost(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMastery *self;
	gint reduction;

	self = LF_MASTERY(user_data);
	if (!lf_hook_event_get_boolean(event, "player", FALSE))
		return FALSE;
	reduction = lf_mastery_get_cost_reduction(self,
	                                          skill_of_nick(lf_hook_event_get_string(event, "school")),
	                                          lf_hook_event_get_double(event, "share", 0.0),
	                                          lf_hook_event_get_string(event, "spell"));
	scale_value(event, -reduction);
	return FALSE;
}

static gboolean
on_spell_magnitude(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMastery *self;

	self = LF_MASTERY(user_data);
	if (!lf_hook_event_get_boolean(event, "player", FALSE))
		return FALSE;
	scale_value(event, lf_mastery_get_magnitude_bonus(self,
		skill_of_nick(lf_hook_event_get_string(event, "school")),
		lf_hook_event_get_string(event, "spell")));
	return FALSE;
}

/* connects or disconnects one formula handler */
static void
want_hook(
	LfMastery   *self,
	guint        slot,
	LfHookPoint  point,
	LfHookFunc   func,
	gboolean     wanted
){
	if (wanted && self->formula_ids[slot] == 0)
		self->formula_ids[slot] = lf_hook_bus_connect_full(self->hooks, point, MASTERY_OWNER, func,
		                                                   self, NULL, 0);
	else if (!wanted && self->formula_ids[slot] != 0) {
		lf_hook_bus_disconnect(self->hooks, self->formula_ids[slot]);
		self->formula_ids[slot] = 0;
	}
}

/*
 * sync_hooks:
 * The formula handlers follow the options: nothing of ours runs in a
 * plain run, so the formulas stay on their fast path.
 */
static void
sync_hooks(LfMastery *self)
{
	gboolean perks;
	gboolean specialisations;
	gboolean magic;

	if (self->hooks == NULL)
		return;
	perks = option_bool(self, "progression-master-perks");
	specialisations = option_bool(self, "progression-specialisations");
	magic = perks || specialisations || option_bool(self, "progression-signature-spells");
	want_hook(self, HOOK_TO_HIT, LF_HOOK_FORMULA_TO_HIT, on_to_hit, perks);
	want_hook(self, HOOK_ATTACK_DAMAGE, LF_HOOK_FORMULA_ATTACK_DAMAGE, on_attack_damage, perks);
	want_hook(self, HOOK_PRICE, LF_HOOK_FORMULA_PRICE, on_price, perks);
	want_hook(self, HOOK_LOCKPICK, LF_HOOK_FORMULA_LOCKPICK, on_lockpick, perks);
	want_hook(self, HOOK_MOVE_SPEED, LF_HOOK_FORMULA_MOVE_SPEED, on_move_speed, perks);
	want_hook(self, HOOK_FALL_DAMAGE, LF_HOOK_FORMULA_FALL_DAMAGE, on_fall_damage, perks);
	want_hook(self, HOOK_CLIMB, LF_HOOK_FORMULA_CLIMB, on_climb, perks);
	want_hook(self, HOOK_SKILL_GAIN, LF_HOOK_FORMULA_SKILL_GAIN, on_skill_gain,
	          specialisations || option_bool(self, "progression-real-use"));
	want_hook(self, HOOK_DAMAGE_SEEN, LF_HOOK_DAMAGE_APPLIED, on_damage_seen,
	          option_bool(self, "progression-real-use"));
	want_hook(self, HOOK_SPELL_COST, LF_HOOK_FORMULA_SPELL_COST, on_spell_cost, magic);
	want_hook(self, HOOK_SPELL_MAGNITUDE, LF_HOOK_FORMULA_SPELL_MAGNITUDE, on_spell_magnitude,
	          magic);
}

static void
on_option(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfMastery *self;

	(void)config;
	(void)pspec;
	self = LF_MASTERY(user_data);
	sync_hooks(self);
	apply_rules(self);
}

/* --- the other hooks --- */

/* a skill with a master perk reached 100: announced once */
static gboolean
on_skill_raised(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autofree gchar *line = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *name = NULL;
	LfMastery *self;
	LfSkill skill;

	self = LF_MASTERY(user_data);
	skill = skill_of_nick(lf_hook_event_get_string(event, "skill"));

	/* G9: a softcap title earned is told on the message line, not only in
	 * the skills tracker */
	if (skill != LF_SKILL_NONE && option_bool(self, "progression-softcap") &&
	    lf_hook_event_get_int(event, "value", 0) > LF_SKILL_SOFT_CAP &&
	    g_strcmp0(lf_skill_softcap_title((gint)lf_hook_event_get_int(event, "value", 0)),
	              lf_skill_softcap_title((gint)lf_hook_event_get_int(event, "value", 0) - 1)) != 0) {
		g_autofree gchar *title_name = NULL;
		g_autofree gchar *title_text = NULL;

		title_name = lf_skill_get_display_name(skill);
		title_text = g_strdup_printf("Your %s has reached %s.", title_name,
		                             lf_skill_softcap_title((gint)lf_hook_event_get_int(event, "value", 0)));
		post(self, title_text);
	}

	if (skill == LF_SKILL_NONE || lf_hook_event_get_int(event, "value", 0) < LF_SKILL_SOFT_CAP ||
	    !option_bool(self, "progression-master-perks") ||
	    lf_master_perk_get_kind(skill) == LF_MASTER_PERK_KIND_NONE ||
	    (self->announced & ((guint64)1 << skill)) != 0)
		return FALSE;
	self->announced |= (guint64)1 << skill;
	name = lf_skill_get_display_name(skill);
	line = lf_master_perk_describe(skill);
	text = g_strdup_printf("You have mastered %s: %s. %s", name, lf_master_perk_get_name(skill),
	                       line);
	post(self, text);
	g_signal_emit(self, signals[SIGNAL_MASTER_PERK], 0, (gint)skill);
	return FALSE;
}

/* the created character's choices, applied by the new-game that follows */
static gboolean
on_character_created(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMastery *self;
	const gchar *nick;
	gint value;

	self = LF_MASTERY(user_data);
	self->pending = TRUE;
	self->pending_leveling = LF_LEVELING_MODE_CLASSIC;
	if (self->config != NULL)
		g_object_get(self->config, "progression-leveling", &self->pending_leveling, NULL);
	self->pending_specialisation = LF_SPECIALISATION_NONE;
	nick = lf_hook_event_get_string(event, "leveling");
	if (nick != NULL && lf_enum_from_nick(LF_TYPE_LEVELING_MODE, nick, &value))
		self->pending_leveling = (LfLevelingMode)value;
	nick = lf_hook_event_get_string(event, "specialisation");
	if (nick != NULL && lf_enum_from_nick(LF_TYPE_SPECIALISATION, nick, &value))
		self->pending_specialisation = (LfSpecialisation)value;
	/* the leveling counts from the first skill check (new-game resets) */
	self->leveling = self->pending_leveling;
	apply_rules(self);
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMastery *self;

	(void)event;
	self = LF_MASTERY(user_data);
	lf_mastery_reset(self);
	if (self->pending) {
		self->pending = FALSE;
		self->leveling = self->pending_leveling;
		if (self->pending_specialisation != LF_SPECIALISATION_NONE)
			lf_mastery_specialise(self, self->pending_specialisation, NULL);
		apply_rules(self);
	}
	return FALSE;
}

/* a load without the section (an older save) is a classic character */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfMastery *self;

	(void)event;
	self = LF_MASTERY(user_data);
	if (!self->restored) {
		lf_mastery_reset(self);
		self->leveling = LF_LEVELING_MODE_CLASSIC;
	}
	self->restored = FALSE;
	apply_rules(self);
	return FALSE;
}

/* --- describing --- */

gchar *
lf_mastery_describe(LfMastery *self)
{
	LfSpecialisation specialisation;
	GString *text;
	guint masters;
	gint i;

	g_return_val_if_fail(LF_IS_MASTERY(self), NULL);

	text = g_string_new(NULL);
	g_string_append_printf(text, "Leveling: %s.\n", self->leveling == LF_LEVELING_MODE_REMASTERED
	                       ? "remastered (a level every 10 skill points)" : "classic");
	if (option_bool(self, "progression-softcap"))
		g_string_append(text, "Skills: career skills climb past 100 (to 200).\n");
	specialisation = active_specialisation(self);
	if (specialisation != LF_SPECIALISATION_NONE) {
		g_autofree gchar *school = NULL;

		school = lf_skill_get_display_name(lf_specialisation_get_skill(specialisation));
		g_string_append_printf(text, "Specialist of %s: %d of %d perk points spent", school,
		                       lf_mastery_get_perk_points_spent(self),
		                       lf_mastery_get_perk_points(self));
		for (i = 0; i < LF_ARCANE_PERK_COUNT; i++) {
			if (self->perks[i] > 0)
				g_string_append_printf(text, ", %s %d",
				                       lf_enum_to_nick(LF_TYPE_ARCANE_PERK, i), self->perks[i]);
		}
		g_string_append(text, ".\n");
	}
	if (active_signature(self) != NULL)
		g_string_append_printf(text, "Signature spell: %s, level %d (%d casts to the next).\n",
		                       self->signature, self->signature_level,
		                       MAX(lf_signature_casts_for_level(self->signature_level) -
		                           self->signature_casts, 0));
	masters = lf_mastery_get_master_count(self);
	if (masters > 0) {
		g_string_append(text, "Master perks:");
		for (i = 0; i < LF_SKILL_COUNT; i++) {
			if (lf_master_perk_get_kind((LfSkill)i) != LF_MASTER_PERK_KIND_NONE &&
			    lf_mastery_is_master(self, (LfSkill)i))
				g_string_append_printf(text, " %s;", lf_master_perk_get_name((LfSkill)i));
		}
		g_string_truncate(text, text->len - 1);
		g_string_append(text, ".\n");
	}
	if (text->len > 0)
		g_string_truncate(text, text->len - 1);
	return g_string_free(text, FALSE);
}

/* --- save state --- */

GVariant *
lf_mastery_save_state(LfMastery *self)
{
	GVariantBuilder announced;
	GVariantDict dict;
	LfProgression *progression;
	gint32 allowance[LF_ATTRIBUTE_COUNT];
	gint32 perks[LF_ARCANE_PERK_COUNT];
	gint i;

	g_return_val_if_fail(LF_IS_MASTERY(self), NULL);

	progression = progression_of(self);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		allowance[i] = progression != NULL &&
		               lf_progression_get_leveling(progression) == LF_LEVELING_MODE_REMASTERED
		               ? lf_progression_get_attribute_allowance(progression, (LfAttribute)i) : 0;
	for (i = 0; i < LF_ARCANE_PERK_COUNT; i++)
		perks[i] = self->perks[i];
	g_variant_builder_init(&announced, G_VARIANT_TYPE_STRING_ARRAY);
	for (i = 0; i < LF_SKILL_COUNT; i++) {
		if ((self->announced & ((guint64)1 << i)) != 0)
			g_variant_builder_add(&announced, "s", lf_enum_to_nick(LF_TYPE_SKILL, i));
	}

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "version", "u", MASTERY_STATE_VERSION);
	g_variant_dict_insert(&dict, "leveling", "s",
	                      lf_enum_to_nick(LF_TYPE_LEVELING_MODE, (gint)self->leveling));
	g_variant_dict_insert_value(&dict, "allowance",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, allowance,
	                                                      LF_ATTRIBUTE_COUNT, sizeof(gint32)));
	g_variant_dict_insert(&dict, "specialisation", "s",
	                      lf_enum_to_nick(LF_TYPE_SPECIALISATION, (gint)self->specialisation));
	g_variant_dict_insert_value(&dict, "perks",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, perks,
	                                                      LF_ARCANE_PERK_COUNT, sizeof(gint32)));
	g_variant_dict_insert(&dict, "signature", "s", self->signature != NULL ? self->signature : "");
	g_variant_dict_insert(&dict, "signature-level", "i", self->signature_level);
	g_variant_dict_insert(&dict, "signature-casts", "i", self->signature_casts);
	g_variant_dict_insert_value(&dict, "announced", g_variant_builder_end(&announced));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/* a fixed int array of exactly @count values into @out */
static gboolean
read_ints(
	GVariant     *state,
	const gchar  *key,
	gint         *out,
	guint         count,
	gint          low,
	gint          high,
	GError      **error
){
	g_autoptr(GVariant) value = NULL;
	const gint32 *values;
	gsize n;
	guint i;

	value = g_variant_lookup_value(state, key, G_VARIANT_TYPE("ai"));
	if (value == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "mastery state: \"%s\" missing or not ai", key);
		return FALSE;
	}
	values = (const gint32 *)g_variant_get_fixed_array(value, &n, sizeof(gint32));
	if (n != count) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "mastery state: \"%s\" needs %u values, has %u", key, count, (guint)n);
		return FALSE;
	}
	for (i = 0; i < count; i++) {
		if (values[i] < low || values[i] > high) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "mastery state: %s[%u] = %d out of %d .. %d", key, i, values[i], low, high);
			return FALSE;
		}
		out[i] = (gint)values[i];
	}
	return TRUE;
}

/* an enum nick under @key into @out */
static gboolean
read_nick(
	GVariant     *state,
	const gchar  *key,
	GType         type,
	gint         *out,
	GError      **error
){
	const gchar *nick;

	if (!g_variant_lookup(state, key, "&s", &nick)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "mastery state: \"%s\" missing or not a string", key);
		return FALSE;
	}
	if (!lf_enum_from_nick(type, nick, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "mastery state: %s '%s' unknown",
		            key, nick);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_mastery_restore_state(
	LfMastery  *self,
	GVariant   *state,
	GError    **error
){
	g_autoptr(GVariant) announced_v = NULL;
	LfProgression *progression;
	gint allowance[LF_ATTRIBUTE_COUNT];
	gint perks[LF_ARCANE_PERK_COUNT];
	const gchar *signature;
	guint64 announced;
	guint32 version;
	gint leveling;
	gint specialisation;
	gint signature_level;
	gint signature_casts;
	gint spent;
	gint i;

	g_return_val_if_fail(LF_IS_MASTERY(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- validate --- */
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "mastery state: expected a{sv}, got %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}
	if (!g_variant_lookup(state, "version", "u", &version) || version != MASTERY_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "mastery state: version missing or not %u", MASTERY_STATE_VERSION);
		return FALSE;
	}
	if (!read_nick(state, "leveling", LF_TYPE_LEVELING_MODE, &leveling, error) ||
	    !read_nick(state, "specialisation", LF_TYPE_SPECIALISATION, &specialisation, error) ||
	    !read_ints(state, "allowance", allowance, LF_ATTRIBUTE_COUNT, 0,
	               LF_FORMULAS_MAX_STAT_VALUE, error) ||
	    !read_ints(state, "perks", perks, LF_ARCANE_PERK_COUNT, 0, 2, error))
		return FALSE;
	spent = 0;
	for (i = 0; i < LF_ARCANE_PERK_COUNT; i++) {
		if (perks[i] > lf_arcane_perk_get_max_rank((LfArcanePerk)i)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "mastery state: perk %s above its top rank",
			            lf_enum_to_nick(LF_TYPE_ARCANE_PERK, i));
			return FALSE;
		}
		spent += perks[i];
	}
	if (specialisation == LF_SPECIALISATION_NONE && spent > 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "mastery state: perks without a specialisation");
		return FALSE;
	}
	if (!g_variant_lookup(state, "signature", "&s", &signature) ||
	    !g_variant_lookup(state, "signature-level", "i", &signature_level) ||
	    !g_variant_lookup(state, "signature-casts", "i", &signature_casts)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "mastery state: the signature spell is missing or malformed");
		return FALSE;
	}
	if ((signature[0] == '\0' && (signature_level != 0 || signature_casts != 0)) ||
	    (signature[0] != '\0' && (signature_level < 1 || signature_level > LF_SIGNATURE_MAX_LEVEL ||
	                              signature_casts < 0 ||
	                              signature_casts >= MAX(lf_signature_casts_for_level(signature_level), 1)))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "mastery state: signature level %d with %d casts out of range",
		            signature_level, signature_casts);
		return FALSE;
	}
	announced_v = g_variant_lookup_value(state, "announced", G_VARIANT_TYPE_STRING_ARRAY);
	if (announced_v == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "mastery state: \"announced\" missing or not as");
		return FALSE;
	}
	announced = 0;
	for (i = 0; i < (gint)g_variant_n_children(announced_v); i++) {
		const gchar *nick;
		LfSkill skill;

		g_variant_get_child(announced_v, (gsize)i, "&s", &nick);
		skill = skill_of_nick(nick);
		if (skill == LF_SKILL_NONE) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "mastery state: announced skill '%s' unknown", nick);
			return FALSE;
		}
		announced |= (guint64)1 << skill;
	}

	/* --- apply --- */
	self->leveling = (LfLevelingMode)leveling;
	self->specialisation = (LfSpecialisation)specialisation;
	memcpy(self->perks, perks, sizeof(self->perks));
	g_free(self->signature);
	self->signature = signature[0] != '\0' ? g_strdup(signature) : NULL;
	self->signature_level = signature_level;
	self->signature_casts = signature_casts;
	self->announced = announced;
	self->pending = FALSE;
	self->restored = TRUE;
	apply_rules(self);
	progression = progression_of(self);
	if (progression != NULL && self->leveling == LF_LEVELING_MODE_REMASTERED) {
		for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
			lf_progression_set_attribute_allowance(progression, (LfAttribute)i, allowance[i]);
	}
	return TRUE;
}

/* --- the save section --- */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_mastery_save_state(LF_MASTERY(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	/* a broken section costs the choices, never the character */
	if (!lf_mastery_restore_state(LF_MASTERY(user_data), state, &local))
		g_message("mastery: save section skipped: %s", local->message);
	return TRUE;
}

/* --- attaching --- */

static const gchar * const followed_options[] = {
	"notify::progression-softcap", "notify::progression-master-perks",
	"notify::progression-specialisations", "notify::progression-signature-spells",
	"notify::progression-real-use"
};

LfMastery *
lf_mastery_attach(LfSession *session)
{
	LfMastery *self;
	LfSaveGame *save;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_mastery_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfMastery *)g_object_new(LF_TYPE_MASTERY, NULL);
	g_set_weak_pointer(&self->session, session);
	g_object_set_data_full(G_OBJECT(session), MASTERY_DATA_KEY, self, g_object_unref);
	if (lf_session_get_config(session) != NULL) {
		self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
		for (i = 0; i < G_N_ELEMENTS(followed_options); i++)
			g_signal_connect(self->config, followed_options[i], G_CALLBACK(on_option), self);
	}
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		/* late: the skills tracker and achievements see the point first */
		self->skill_raised_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_SKILL_RAISED,
			MASTERY_OWNER, on_skill_raised, self, NULL, 100);
		self->created_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_CHARACTER_CREATED,
			MASTERY_OWNER, on_character_created, self, NULL, 0);
		/* early: the new character's rules before the world fills */
		self->new_game_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, MASTERY_OWNER,
			on_new_game, self, NULL, -50);
		self->load_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, MASTERY_OWNER, on_load,
			self, NULL, -50);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_MASTERY_SAVE_SECTION, LF_SAVE_VERSION_MASTERY,
		                              section_save, section_load, g_object_ref(self),
		                              g_object_unref);
	lf_mastery_reset(self);
	sync_hooks(self);
	return self;
}

LfMastery *
lf_mastery_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfMastery *)g_object_get_data(G_OBJECT(session), MASTERY_DATA_KEY);
}

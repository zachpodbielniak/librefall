/*
 * lf-effects-alteration.c - the Alteration effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U5.2b (m5-effects-b).  Ports of Daggerfall Unity's
 * Game/MagicAndEffects/Effects/Alteration (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity):
 * Climbing.cs, ElementalResistance.cs, Jumping.cs, Paralyze.cs,
 * Shield.cs, Slowfall.cs, WaterBreathing.cs.
 *
 * The file also holds what the four U5.2b files share (see
 * lf-effects-b-private.h): the HUD message and aggro helpers, the binding
 * of the player's effects to the motor and the action system, the
 * private LfFlagEffect base of the effects that only raise a constant
 * flag, and the damage hook that applies Shield and Soul Trap.
 *
 * DFU raises the entity's flags in Start / Resume and lowers them in End;
 * librefall's manager clears the constant state every tick and runs every
 * constant effect again (DFU ClearConstantEffects + DoConstantEffects), so
 * an effect only raises its flag in constant_effect and the flag drops by
 * itself once the effect is gone.  See docs/magic/alteration.org.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-b-private.h"

/* ================================================================== */
/* shared helpers                                                      */

gboolean
lf_effects_b_host_is_player(LfEffect *effect)
{
	LfEntity *host;

	host = lf_effect_get_entity(effect);
	return host != NULL && LF_IS_PLAYER(host);
}

void
lf_effects_b_message(
	LfEffect    *effect,
	const gchar *text
){
	LfEffectManager *manager;

	manager = lf_effect_get_manager(effect);
	if (manager == NULL || !lf_effect_manager_is_player(manager))
		return;
	lf_effect_manager_post_message(manager, text);
}

/* DFU PlayerAggro -> DaggerfallEntityBehaviour.HandleAttackFromSource */
void
lf_effects_b_player_aggro(LfEffect *effect)
{
	LfEntity *caster;
	LfEntity *host;
	LfEnemyAi *ai;

	caster = lf_effect_get_caster(effect);
	host = lf_effect_get_entity(effect);
	if (caster == NULL || host == NULL || !LF_IS_PLAYER(caster) || !LF_IS_ENEMY(host))
		return;
	if (lf_entity_is_dead(host))
		return;
	lf_enemy_set_hostile(LF_ENEMY(host), TRUE);
	ai = lf_enemy_get_ai(LF_ENEMY(host));
	if (ai != NULL)
		lf_enemy_ai_set_target(ai, caster);
}

void
lf_effects_b_bind_world(LfEffect *effect)
{
	LfEffectManager *manager;
	LfSession *session;
	LfPlayer *player;

	manager = lf_effect_get_manager(effect);
	if (manager == NULL)
		return;
	session = lf_effect_manager_get_session(manager);
	if (session == NULL)
		return;
	player = lf_session_get_player(session);
	if (player == NULL || LF_ENTITY(player) != lf_effect_get_entity(effect))
		return;
	if (lf_session_get_player_motor(session) != NULL &&
	    lf_player_motor_get_bound_effects(lf_session_get_player_motor(session)) != manager)
		lf_player_motor_bind_effects(lf_session_get_player_motor(session), manager);
	if (lf_session_get_action_system(session) != NULL)
		lf_action_system_bind_effects(lf_session_get_action_system(session), manager);
}

/* ================================================================== */
/* LfFlagEffect: an incumbent that raises one constant flag            */

/*
 * The effects whose DFU Start*() / Stop*() only set a DaggerfallEntity
 * flag (Climbing, Jumping, Slowfall, Water Breathing, Paralyze, Silence,
 * Levitate, Water Walking).  The subclass fills the class fields:
 *
 *   flag          the LfEntityEffectFlags bit raised every tick;
 *   message       the HUD text shown once to a player host (NULL none);
 *   aggro         a player's spell turns an enemy host hostile
 *                 (PlayerAggro on start and every tick);
 *   bind_world    the motor or the action system reads the flag.
 *
 * Every one of them stacks its rounds onto the incumbent (DFU AddState)
 * and is of a like kind with its own type (DFU IsLikeKind "other is T").
 */
typedef struct {
	gboolean alerted;   /* DFU awakeAlert: the message was shown */
} LfFlagEffectPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfFlagEffect, lf_flag_effect, LF_TYPE_INCUMBENT_EFFECT)

static void
flag_effect_raise(LfEffect *effect)
{
	LfFlagEffectClass *klass;
	LfFlagEffectPrivate *priv;
	LfEffectManager *manager;

	klass = LF_FLAG_EFFECT_GET_CLASS(effect);
	priv = (LfFlagEffectPrivate *)lf_flag_effect_get_instance_private(LF_FLAG_EFFECT(effect));
	manager = lf_effect_get_manager(effect);
	if (manager == NULL || lf_effect_get_entity(effect) == NULL)
		return;
	if (klass->flag != 0)
		lf_effect_manager_set_flag(manager, (LfEntityEffectFlags)klass->flag, TRUE);
	if (klass->aggro)
		lf_effects_b_player_aggro(effect);
	if (klass->bind_world)
		lf_effects_b_bind_world(effect);
	if (klass->message != NULL && !priv->alerted && lf_effect_manager_is_player(manager)) {
		lf_effect_manager_post_message(manager, klass->message);
		priv->alerted = TRUE;
	}
}

static void
flag_effect_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_flag_effect_parent_class)->start(effect, manager, caster);
	if (LF_FLAG_EFFECT_GET_CLASS(effect)->aggro)
		lf_effects_b_player_aggro(effect);
	if (LF_FLAG_EFFECT_GET_CLASS(effect)->bind_world)
		lf_effects_b_bind_world(effect);
}

static void
flag_effect_resume(
	LfEffect        *effect,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_flag_effect_parent_class)->resume(effect, state, manager, caster);
	flag_effect_raise(effect);
}

static void
flag_effect_constant(LfEffect *effect)
{
	LF_EFFECT_CLASS(lf_flag_effect_parent_class)->constant_effect(effect);
	flag_effect_raise(effect);
}

/* DFU IsLikeKind: "other is <the same class>" */
static gboolean
flag_effect_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	return G_TYPE_FROM_INSTANCE(self) == G_TYPE_FROM_INSTANCE(other);
}

static void
lf_flag_effect_class_init(LfFlagEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->start = flag_effect_start;
	LF_EFFECT_CLASS(klass)->resume = flag_effect_resume;
	LF_EFFECT_CLASS(klass)->constant_effect = flag_effect_constant;
	LF_INCUMBENT_EFFECT_CLASS(klass)->is_like_kind = flag_effect_is_like_kind;
}

static void
lf_flag_effect_init(LfFlagEffect *self)
{
	(void)self;
}

/* the common SetProperties of the flag effects */
LfEffectProperties *
lf_effects_b_flag_props(
	LfEffect    *effect,
	const gchar *key,
	guint        group,
	guint        subgroup,
	const gchar *group_name,
	gint         text
){
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(effect);
	lf_effect_properties_set_key(props, key);
	props->classic_key = lf_magic_make_classic_key(group, subgroup, LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, group_name, NULL);
	props->spellmaker_text = text;
	props->spellbook_text = text - 300;
	props->support_duration = TRUE;
	return props;
}

/* ================================================================== */
/* Climbing (DFU Climbing.cs)                                          */

#define LF_TYPE_CLIMBING_EFFECT (lf_climbing_effect_get_type())
G_DECLARE_FINAL_TYPE(LfClimbingEffect, lf_climbing_effect, LF, CLIMBING_EFFECT, LfFlagEffect)

struct _LfClimbingEffect {
	LfFlagEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfClimbingEffect, lf_climbing_effect, LF_TYPE_FLAG_EFFECT)

static void
lf_climbing_effect_class_init(LfClimbingEffectClass *klass)
{
	LF_FLAG_EFFECT_CLASS(klass)->flag = LF_ENTITY_EFFECT_FLAGS_ENHANCED_CLIMBING;
	LF_FLAG_EFFECT_CLASS(klass)->bind_world = TRUE;
}

static void
lf_climbing_effect_init(LfClimbingEffect *self)
{
	LfEffectProperties *props;

	props = lf_effects_b_flag_props(LF_EFFECT(self), "Climbing", 28, LF_MAGIC_SUBGROUP_NONE,
	                                "Climbing", 1578);
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_ALTERATION;
	lf_effects_set_costs(&props->duration_costs, 20.0f, 20.0f);
}

/* ================================================================== */
/* Elemental Resistance (DFU ElementalResistance.cs, five variants)    */

#define ELEMENTAL_VARIANTS (5)

/* DFU subGroupTextKeys: the key suffix and the subgroup name */
static const gchar *const elemental_names[ELEMENTAL_VARIANTS] = {
	"Fire", "Frost", "Poison", "Shock", "Magicka"
};

#define LF_TYPE_ELEMENTAL_RESISTANCE_EFFECT (lf_elemental_resistance_effect_get_type())
G_DECLARE_FINAL_TYPE(LfElementalResistanceEffect, lf_elemental_resistance_effect, LF,
                     ELEMENTAL_RESISTANCE_EFFECT, LfIncumbentEffect)

struct _LfElementalResistanceEffect {
	LfIncumbentEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfElementalResistanceEffect, lf_elemental_resistance_effect,
                    LF_TYPE_INCUMBENT_EFFECT)

/*
 * DFU SetVariantProperties: the variant index is the DFCareer.Elements
 * value resisted (fire, frost, disease or poison, shock, magic).
 */
static void
elemental_set_variant(
	LfEffect *effect,
	gint      variant
){
	g_autofree gchar *key = NULL;
	LfEffectProperties *props;

	variant = CLAMP(variant, 0, ELEMENTAL_VARIANTS - 1);
	props = lf_effect_get_properties_mut(effect);
	key = g_strdup_printf("ElementalResistance-%s", elemental_names[variant]);
	lf_effect_properties_set_key(props, key);
	props->classic_key = lf_magic_make_classic_key(8, (guint)variant, LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Elemental Resistance", elemental_names[variant]);
	props->spellmaker_text = 1527 + variant;
	props->spellbook_text = 1227 + variant;
}

/* DFU ChanceSuccess => true: the chance is the resistance chance instead */
static gboolean
elemental_roll_chance(LfEffect *effect)
{
	(void)effect;
	return TRUE;
}

/* DFU StartResisting: SetResistanceFlag + RaiseResistanceChance */
static void
elemental_resist(LfEffect *effect)
{
	LfEffectManager *manager;
	LfResistElement element;
	gint chance;

	manager = lf_effect_get_manager(effect);
	if (manager == NULL || lf_effect_get_entity(effect) == NULL)
		return;
	element = (LfResistElement)lf_effect_get_current_variant(effect);
	chance = lf_effect_get_chance_value(effect);
	if (lf_effect_manager_is_resisting(manager, element))
		chance = MAX(chance, lf_effect_manager_get_resistance_chance(manager, element));
	lf_effect_manager_set_resistance_chance(manager, element, chance);
}

static void
elemental_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_elemental_resistance_effect_parent_class)->start(effect, manager, caster);
	elemental_resist(effect);
}

static void
elemental_resume(
	LfEffect        *effect,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_elemental_resistance_effect_parent_class)->resume(effect, state, manager,
	                                                                    caster);
	elemental_resist(effect);
}

static void
elemental_constant(LfEffect *effect)
{
	LF_EFFECT_CLASS(lf_elemental_resistance_effect_parent_class)->constant_effect(effect);
	elemental_resist(effect);
}

static void
lf_elemental_resistance_effect_class_init(LfElementalResistanceEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->set_variant = elemental_set_variant;
	LF_EFFECT_CLASS(klass)->roll_chance = elemental_roll_chance;
	LF_EFFECT_CLASS(klass)->start = elemental_start;
	LF_EFFECT_CLASS(klass)->resume = elemental_resume;
	LF_EFFECT_CLASS(klass)->constant_effect = elemental_constant;
	/* IsLikeKind (same element) is the default same-key test: every
	 * variant has its own key */
}

static void
lf_elemental_resistance_effect_init(LfElementalResistanceEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	props->support_duration = TRUE;
	props->support_chance = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER | LF_MAGIC_STATION_POTION_MAKER;
	props->magic_skill = LF_SKILL_ALTERATION;
	lf_effects_set_costs(&props->duration_costs, 100.0f, 100.0f);
	lf_effects_set_costs(&props->chance_costs, 8.0f, 100.0f);
	lf_effect_set_variant_count(LF_EFFECT(self), ELEMENTAL_VARIANTS);
	elemental_set_variant(LF_EFFECT(self), 0);
}

/* ================================================================== */
/* Jumping (DFU Jumping.cs)                                            */

#define LF_TYPE_JUMPING_EFFECT (lf_jumping_effect_get_type())
G_DECLARE_FINAL_TYPE(LfJumpingEffect, lf_jumping_effect, LF, JUMPING_EFFECT, LfFlagEffect)

struct _LfJumpingEffect {
	LfFlagEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfJumpingEffect, lf_jumping_effect, LF_TYPE_FLAG_EFFECT)

static void
lf_jumping_effect_class_init(LfJumpingEffectClass *klass)
{
	LF_FLAG_EFFECT_CLASS(klass)->flag = LF_ENTITY_EFFECT_FLAGS_ENHANCED_JUMPING;
	LF_FLAG_EFFECT_CLASS(klass)->bind_world = TRUE;
}

static void
lf_jumping_effect_init(LfJumpingEffect *self)
{
	LfEffectProperties *props;

	props = lf_effects_b_flag_props(LF_EFFECT(self), "Jumping", 27, LF_MAGIC_SUBGROUP_NONE,
	                                "Jumping", 1577);
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_ALTERATION;
	lf_effects_set_costs(&props->duration_costs, 20.0f, 8.0f);
}

/* ================================================================== */
/* Paralyze (DFU Paralyze.cs)                                          */

#define LF_TYPE_PARALYZE_EFFECT (lf_paralyze_effect_get_type())
G_DECLARE_FINAL_TYPE(LfParalyzeEffect, lf_paralyze_effect, LF, PARALYZE_EFFECT, LfFlagEffect)

struct _LfParalyzeEffect {
	LfFlagEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfParalyzeEffect, lf_paralyze_effect, LF_TYPE_FLAG_EFFECT)

static void
lf_paralyze_effect_class_init(LfParalyzeEffectClass *klass)
{
	LF_FLAG_EFFECT_CLASS(klass)->flag = LF_ENTITY_EFFECT_FLAGS_PARALYZED;
	LF_FLAG_EFFECT_CLASS(klass)->message = LF_EFFECTS_B_MSG_PARALYZED;
	LF_FLAG_EFFECT_CLASS(klass)->aggro = TRUE;
	/* the motor stops a paralysed player */
	LF_FLAG_EFFECT_CLASS(klass)->bind_world = TRUE;
}

static void
lf_paralyze_effect_init(LfParalyzeEffect *self)
{
	LfEffectProperties *props;

	props = lf_effects_b_flag_props(LF_EFFECT(self), LF_EFFECT_KEY_PARALYZE, 0,
	                                LF_MAGIC_SUBGROUP_NONE, "Paralyze", 1502);
	props->support_chance = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_OTHER;
	props->allowed_elements = LF_EFFECT_ELEMENTS_ALL;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_ALTERATION;
	lf_effects_set_costs(&props->duration_costs, 28.0f, 100.0f);
	lf_effects_set_costs(&props->chance_costs, 28.0f, 100.0f);
}

/* ================================================================== */
/* Shield (DFU Shield.cs)                                              */

#define LF_TYPE_SHIELD_EFFECT (lf_shield_effect_get_type())
G_DECLARE_FINAL_TYPE(LfShieldEffect, lf_shield_effect, LF, SHIELD_EFFECT, LfIncumbentEffect)

struct _LfShieldEffect {
	LfIncumbentEffect parent_instance;

	gint starting_shield;
	gint shield_remaining;
};

G_DEFINE_FINAL_TYPE(LfShieldEffect, lf_shield_effect, LF_TYPE_INCUMBENT_EFFECT)

static gboolean
shield_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	(void)self;
	return LF_IS_SHIELD_EFFECT(other);
}

/* DFU AddState: the rounds stack, the shield tops up to its start */
static void
shield_add_state(
	LfIncumbentEffect *self,
	LfIncumbentEffect *incumbent
){
	LfShieldEffect *shield;

	LF_INCUMBENT_EFFECT_CLASS(lf_shield_effect_parent_class)->add_state(self, incumbent);
	shield = LF_SHIELD_EFFECT(incumbent);
	shield->shield_remaining += lf_effect_get_magnitude(LF_EFFECT(self));
	if (shield->shield_remaining > shield->starting_shield)
		shield->shield_remaining = shield->starting_shield;
}

static void
shield_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfShieldEffect *self;

	self = LF_SHIELD_EFFECT(effect);
	LF_EFFECT_CLASS(lf_shield_effect_parent_class)->start(effect, manager, caster);
	self->starting_shield = lf_effect_get_magnitude(effect);
	self->shield_remaining = self->starting_shield;
	lf_effects_b_ensure_damage_hook(effect);
}

static void
shield_resume(
	LfEffect        *effect,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_shield_effect_parent_class)->resume(effect, state, manager, caster);
	lf_effects_b_ensure_damage_hook(effect);
}

/* DFU SaveData_v1: (startingShield, shieldRemaining) */
static GVariant *
shield_save_data(LfEffect *effect)
{
	LfShieldEffect *self;

	self = LF_SHIELD_EFFECT(effect);
	return g_variant_new("(ii)", (gint32)self->starting_shield, (gint32)self->shield_remaining);
}

static gboolean
shield_restore_data(
	LfEffect  *effect,
	GVariant  *data,
	GError   **error
){
	LfShieldEffect *self;
	gint32 starting;
	gint32 remaining;

	self = LF_SHIELD_EFFECT(effect);
	if (data == NULL)
		return TRUE;
	if (!g_variant_is_of_type(data, G_VARIANT_TYPE("(ii)"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "Shield: save data of type %s, expected (ii)",
		            g_variant_get_type_string(data));
		return FALSE;
	}
	g_variant_get(data, "(ii)", &starting, &remaining);
	self->starting_shield = MAX(starting, 0);
	self->shield_remaining = CLAMP(remaining, 0, self->starting_shield);
	return TRUE;
}

static void
lf_shield_effect_class_init(LfShieldEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->start = shield_start;
	LF_EFFECT_CLASS(klass)->resume = shield_resume;
	LF_EFFECT_CLASS(klass)->save_data = shield_save_data;
	LF_EFFECT_CLASS(klass)->restore_data = shield_restore_data;
	LF_INCUMBENT_EFFECT_CLASS(klass)->is_like_kind = shield_is_like_kind;
	LF_INCUMBENT_EFFECT_CLASS(klass)->add_state = shield_add_state;
}

static void
lf_shield_effect_init(LfShieldEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, LF_EFFECTS_B_KEY_SHIELD);
	props->classic_key = lf_magic_make_classic_key(35, LF_MAGIC_SUBGROUP_NONE,
	                                               LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Shield", NULL);
	props->spellmaker_text = 1590;
	props->spellbook_text = 1290;
	props->support_duration = TRUE;
	props->support_magnitude = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_ALTERATION;
	lf_effects_set_costs(&props->duration_costs, 28.0f, 8.0f);
	lf_effects_set_costs(&props->magnitude_costs, 80.0f, 60.0f);
}

/*
 * DFU Shield.DamageShield: the shield takes the damage; when it breaks it
 * resigns, its rounds end and the overflow passes through.
 */
gint
lf_effects_b_shield_absorb(
	LfEffectManager *manager,
	gint             amount
){
	LfEffect *effect;
	LfShieldEffect *shield;

	if (manager == NULL || amount <= 0)
		return amount;
	effect = lf_effect_manager_find_incumbent(manager, LF_EFFECTS_B_KEY_SHIELD);
	if (effect == NULL || !LF_IS_SHIELD_EFFECT(effect))
		return amount;
	shield = LF_SHIELD_EFFECT(effect);
	if (shield->shield_remaining <= 0)
		return amount;
	shield->shield_remaining -= amount;
	if (shield->shield_remaining > 0)
		return 0;
	amount = -shield->shield_remaining;
	shield->shield_remaining = 0;
	lf_incumbent_effect_resign(LF_INCUMBENT_EFFECT(effect));
	lf_effect_set_rounds_remaining(effect, 0);
	return amount;
}

gint
lf_effects_get_shield_remaining(LfEffectManager *manager)
{
	LfEffect *effect;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), 0);

	effect = lf_effect_manager_find_incumbent(manager, LF_EFFECTS_B_KEY_SHIELD);
	if (effect == NULL || !LF_IS_SHIELD_EFFECT(effect))
		return 0;
	return LF_SHIELD_EFFECT(effect)->shield_remaining;
}

/* ------------------------------------------------------------------ */
/* the damage hook: Shield and Soul Trap                               */

#define DAMAGE_HOOK_KEY "lf-effects-b-damage-hook"

/*
 * damage_hook:
 * LF_HOOK_DAMAGE (transform, late): DFU DecreaseHealth runs the damage
 * through the target's Shield; a hit that still kills gives a Soul Trap
 * on the target its roll (DFU EnemyEntity.SetHealth).
 */
static gboolean
damage_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	gpointer subject;
	LfEntity *target;
	gint64 amount;
	gint64 changed;

	(void)user_data;
	subject = lf_hook_event_get_subject(event);
	if (subject == NULL || !LF_IS_ENTITY(subject))
		return FALSE;
	target = LF_ENTITY(subject);
	if (lf_entity_is_dead(target))
		return FALSE;
	amount = lf_hook_event_get_int(event, "amount", 0);
	if (amount <= 0)
		return FALSE;
	changed = lf_effects_b_shield_absorb(lf_entity_get_effects(target),
	                                     (gint)MIN(amount, (gint64)G_MAXINT));
	if (changed >= lf_entity_get_health(target))
		changed = lf_effects_b_soul_trap_on_death(target, (gint)changed);
	if (changed != amount)
		lf_hook_event_set_int(event, "amount", changed);
	return FALSE;
}

void
lf_effects_b_ensure_damage_hook(LfEffect *effect)
{
	LfEntity *host;
	LfHookBus *hooks;

	host = lf_effect_get_entity(effect);
	if (host == NULL)
		return;
	hooks = lf_entity_get_hook_bus(host);
	if (hooks == NULL || g_object_get_data(G_OBJECT(hooks), DAMAGE_HOOK_KEY) != NULL)
		return;
	/*
	 * Owned by "builtin" explicitly: a mod being loaded may have set the
	 * bus's default owner, and its unload must not take this handler.
	 */
	lf_hook_bus_connect_full(hooks, LF_HOOK_DAMAGE, "builtin", damage_hook, NULL, NULL,
	                         LF_HOOK_PRIORITY_LATE);
	g_object_set_data(G_OBJECT(hooks), DAMAGE_HOOK_KEY, GUINT_TO_POINTER(1));
}

/* ================================================================== */
/* Slowfall (DFU Slowfall.cs)                                          */

#define LF_TYPE_SLOWFALL_EFFECT (lf_slowfall_effect_get_type())
G_DECLARE_FINAL_TYPE(LfSlowfallEffect, lf_slowfall_effect, LF, SLOWFALL_EFFECT, LfFlagEffect)

struct _LfSlowfallEffect {
	LfFlagEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfSlowfallEffect, lf_slowfall_effect, LF_TYPE_FLAG_EFFECT)

static void
lf_slowfall_effect_class_init(LfSlowfallEffectClass *klass)
{
	LF_FLAG_EFFECT_CLASS(klass)->flag = LF_ENTITY_EFFECT_FLAGS_SLOW_FALLING;
	LF_FLAG_EFFECT_CLASS(klass)->message = LF_EFFECTS_B_MSG_SLOWFALL;
	LF_FLAG_EFFECT_CLASS(klass)->bind_world = TRUE;
}

static void
lf_slowfall_effect_init(LfSlowfallEffect *self)
{
	LfEffectProperties *props;

	props = lf_effects_b_flag_props(LF_EFFECT(self), "Slowfall", 25, LF_MAGIC_SUBGROUP_NONE,
	                                "Slowfall", 1575);
	props->allowed_targets = LF_EFFECT_TARGET_CASTER;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER | LF_MAGIC_STATION_POTION_MAKER;
	props->magic_skill = LF_SKILL_ALTERATION;
	lf_effects_set_costs(&props->duration_costs, 20.0f, 100.0f);
}

/* ================================================================== */
/* Water Breathing (DFU WaterBreathing.cs)                             */

#define LF_TYPE_WATER_BREATHING_EFFECT (lf_water_breathing_effect_get_type())
G_DECLARE_FINAL_TYPE(LfWaterBreathingEffect, lf_water_breathing_effect, LF,
                     WATER_BREATHING_EFFECT, LfFlagEffect)

struct _LfWaterBreathingEffect {
	LfFlagEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfWaterBreathingEffect, lf_water_breathing_effect, LF_TYPE_FLAG_EFFECT)

static void
lf_water_breathing_effect_class_init(LfWaterBreathingEffectClass *klass)
{
	LF_FLAG_EFFECT_CLASS(klass)->flag = LF_ENTITY_EFFECT_FLAGS_WATER_BREATHING;
}

static void
lf_water_breathing_effect_init(LfWaterBreathingEffect *self)
{
	LfEffectProperties *props;

	props = lf_effects_b_flag_props(LF_EFFECT(self), "WaterBreathing", 30, LF_MAGIC_SUBGROUP_NONE,
	                                "Water Breathing", 1582);
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER | LF_MAGIC_STATION_POTION_MAKER;
	props->magic_skill = LF_SKILL_ALTERATION;
	lf_effects_set_costs(&props->duration_costs, 20.0f, 8.0f);
}

/* ================================================================== */

void
lf_effects_register_alteration(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));

	/* DFU's directory order */
	lf_effects_register_one(registry, LF_TYPE_CLIMBING_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_ELEMENTAL_RESISTANCE_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_JUMPING_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_PARALYZE_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_SHIELD_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_SLOWFALL_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_WATER_BREATHING_EFFECT);
}

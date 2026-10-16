/*
 * lf-effects-illusion.c - the Illusion effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U5.2b (m5-effects-b).  Ports of Daggerfall Unity's
 * Game/MagicAndEffects/Effects/Illusion (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity):
 * ConcealmentEffect.cs (the private abstract base), ChameleonNormal.cs,
 * ChameleonTrue.cs, InvisibilityNormal.cs, InvisibilityTrue.cs,
 * ShadowNormal.cs, ShadowTrue.cs, LightNormal.cs, MageLight.cs,
 * MorphSelf.cs.
 *
 * Concealment raises the host's LfConcealment bits every tick (the
 * enemy senses read them).  Light and Mage Light are lights, not
 * objects: lf_effects_get_spell_light() describes the light the running
 * effect gives and #LfLighting adds it to the point lights each tick
 * (DFU instantiates the MagicCandle prefab or a Unity Light).  Mage Light
 * is DFU's example of a mod effect that opts out of the spellmaker
 * (DisableReflectiveEnumeration); librefall registers it so scripts and
 * mods can use its five keys, without a crafting station.  See
 * docs/magic/illusion.org.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-b-private.h"
#include "magic/effects/lf-effects-c-private.h"

#include <math.h>

/* ================================================================== */
/* ConcealmentEffect (DFU ConcealmentEffect.cs, abstract)              */

#define LF_TYPE_CONCEALMENT_EFFECT (lf_concealment_effect_get_type())
G_GNUC_INTERNAL GType lf_concealment_effect_get_type(void) G_GNUC_CONST;
G_DECLARE_DERIVABLE_TYPE(LfConcealmentEffect, lf_concealment_effect, LF, CONCEALMENT_EFFECT,
                         LfIncumbentEffect)

/*
 * LfConcealmentEffectClass:
 * @concealment: the LfConcealment bit (DFU concealmentFlag)
 * @message: shown once to a player incumbent (DFU
 *   startConcealmentMessageKey)
 */
struct _LfConcealmentEffectClass {
	LfIncumbentEffectClass parent_class;

	LfConcealment  concealment;
	const gchar   *message;
};

typedef struct {
	gboolean alerted;   /* DFU awakeAlert */
} LfConcealmentEffectPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfConcealmentEffect, lf_concealment_effect,
                                    LF_TYPE_INCUMBENT_EFFECT)

/* DFU StartConcealment */
static void
concealment_start_concealment(LfEffect *effect)
{
	LfConcealmentEffectClass *klass;
	LfConcealmentEffectPrivate *priv;
	LfEffectManager *manager;

	klass = LF_CONCEALMENT_EFFECT_GET_CLASS(effect);
	priv = (LfConcealmentEffectPrivate *)lf_concealment_effect_get_instance_private(
		LF_CONCEALMENT_EFFECT(effect));
	manager = lf_effect_get_manager(effect);
	if (manager == NULL || lf_effect_get_entity(effect) == NULL)
		return;
	lf_effect_manager_add_concealment(manager, klass->concealment);
	if (klass->message != NULL && !priv->alerted &&
	    lf_incumbent_effect_is_incumbent(LF_INCUMBENT_EFFECT(effect)) &&
	    lf_effect_manager_is_player(manager)) {
		lf_effect_manager_post_message(manager, klass->message);
		priv->alerted = TRUE;
	}
}

static void
concealment_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_concealment_effect_parent_class)->start(effect, manager, caster);
	concealment_start_concealment(effect);
}

static void
concealment_resume(
	LfEffect        *effect,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_concealment_effect_parent_class)->resume(effect, state, manager, caster);
	concealment_start_concealment(effect);
}

static void
concealment_constant(LfEffect *effect)
{
	LF_EFFECT_CLASS(lf_concealment_effect_parent_class)->constant_effect(effect);
	concealment_start_concealment(effect);
}

/* each concrete class is of a like kind with itself only */
static gboolean
concealment_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	return G_TYPE_FROM_INSTANCE(self) == G_TYPE_FROM_INSTANCE(other);
}

static void
lf_concealment_effect_class_init(LfConcealmentEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->start = concealment_start;
	LF_EFFECT_CLASS(klass)->resume = concealment_resume;
	LF_EFFECT_CLASS(klass)->constant_effect = concealment_constant;
	LF_INCUMBENT_EFFECT_CLASS(klass)->is_like_kind = concealment_is_like_kind;
}

static void
lf_concealment_effect_init(LfConcealmentEffect *self)
{
	(void)self;
}

/* the SetProperties shared by the six concealments */
static void
concealment_props(
	LfEffect    *effect,
	const gchar *key,
	guint        group,
	guint        subgroup,
	const gchar *group_name,
	gint         text,
	gboolean     potion,
	gfloat       cost_a,
	gfloat       cost_b
){
	g_autofree gchar *display = NULL;
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(effect);
	lf_effect_properties_set_key(props, key);
	props->classic_key = lf_magic_make_classic_key(group, subgroup, LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, group_name, subgroup == 0 ? "Normal" : "True");
	/* DFU DisplayName: "<group> (<subgroup>)" */
	display = g_strdup_printf("%s (%s)", group_name, subgroup == 0 ? "Normal" : "True");
	g_free(props->display_name);
	props->display_name = g_steal_pointer(&display);
	props->spellmaker_text = text;
	props->spellbook_text = text - 300;
	props->support_duration = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	if (potion)
		props->allowed_stations |= LF_MAGIC_STATION_POTION_MAKER;
	props->magic_skill = LF_SKILL_ILLUSION;
	lf_effects_set_costs(&props->duration_costs, cost_a, cost_b);
}

/*
 * One concealment class: the type, its class_init setting the flag and
 * message, its instance init calling concealment_props().
 */
#define DEFINE_CONCEALMENT(TN, t_n, TYPE, FLAG, MSG, KEY, GROUP, SUB, NAME, TEXT, POTION, CA, CB) \
	G_DECLARE_FINAL_TYPE(TN, t_n, LF, TYPE, LfConcealmentEffect)                            \
	struct _##TN {                                                                          \
		LfConcealmentEffect parent_instance;                                                \
	};                                                                                      \
	G_DEFINE_FINAL_TYPE(TN, t_n, LF_TYPE_CONCEALMENT_EFFECT)                                \
	static void                                                                             \
	t_n##_class_init(TN##Class *klass)                                                      \
	{                                                                                       \
		LF_CONCEALMENT_EFFECT_CLASS(klass)->concealment = FLAG;                             \
		LF_CONCEALMENT_EFFECT_CLASS(klass)->message = MSG;                                  \
	}                                                                                       \
	static void                                                                             \
	t_n##_init(TN *self)                                                                    \
	{                                                                                       \
		concealment_props(LF_EFFECT(self), KEY, GROUP, SUB, NAME, TEXT, POTION, CA, CB);    \
	}

/* DFU ChameleonNormal.cs */
#define LF_TYPE_CHAMELEON_NORMAL_EFFECT (lf_chameleon_normal_effect_get_type())
DEFINE_CONCEALMENT(LfChameleonNormalEffect, lf_chameleon_normal_effect, CHAMELEON_NORMAL_EFFECT,
                   LF_CONCEALMENT_BLENDING_NORMAL, LF_EFFECTS_B_MSG_BLENDING, "Chameleon-Normal",
                   23, 0, "Chameleon", 1571, TRUE, 20.0f, 80.0f)

/* DFU ChameleonTrue.cs */
#define LF_TYPE_CHAMELEON_TRUE_EFFECT (lf_chameleon_true_effect_get_type())
DEFINE_CONCEALMENT(LfChameleonTrueEffect, lf_chameleon_true_effect, CHAMELEON_TRUE_EFFECT,
                   LF_CONCEALMENT_BLENDING_TRUE, LF_EFFECTS_B_MSG_BLENDING, "Chameleon-True",
                   23, 1, "Chameleon", 1572, FALSE, 40.0f, 120.0f)

/* DFU InvisibilityNormal.cs */
#define LF_TYPE_INVISIBILITY_NORMAL_EFFECT (lf_invisibility_normal_effect_get_type())
DEFINE_CONCEALMENT(LfInvisibilityNormalEffect, lf_invisibility_normal_effect,
                   INVISIBILITY_NORMAL_EFFECT, LF_CONCEALMENT_INVISIBLE_NORMAL,
                   LF_EFFECTS_B_MSG_INVISIBLE, "Invisibility-Normal", 13, 0, "Invisibility",
                   1560, TRUE, 40.0f, 120.0f)

/* DFU InvisibilityTrue.cs */
#define LF_TYPE_INVISIBILITY_TRUE_EFFECT (lf_invisibility_true_effect_get_type())
DEFINE_CONCEALMENT(LfInvisibilityTrueEffect, lf_invisibility_true_effect,
                   INVISIBILITY_TRUE_EFFECT, LF_CONCEALMENT_INVISIBLE_TRUE,
                   LF_EFFECTS_B_MSG_INVISIBLE, "Invisibility-True", 13, 1, "Invisibility",
                   1561, FALSE, 60.0f, 140.0f)

/* DFU ShadowNormal.cs */
#define LF_TYPE_SHADOW_NORMAL_EFFECT (lf_shadow_normal_effect_get_type())
DEFINE_CONCEALMENT(LfShadowNormalEffect, lf_shadow_normal_effect, SHADOW_NORMAL_EFFECT,
                   LF_CONCEALMENT_SHADE_NORMAL, LF_EFFECTS_B_MSG_SHADE, "Shadow-Normal",
                   24, 0, "Shadow", 1573, TRUE, 20.0f, 80.0f)

/* DFU ShadowTrue.cs */
#define LF_TYPE_SHADOW_TRUE_EFFECT (lf_shadow_true_effect_get_type())
DEFINE_CONCEALMENT(LfShadowTrueEffect, lf_shadow_true_effect, SHADOW_TRUE_EFFECT,
                   LF_CONCEALMENT_SHADE_TRUE, LF_EFFECTS_B_MSG_SHADE, "Shadow-True",
                   24, 1, "Shadow", 1574, FALSE, 40.0f, 120.0f)

/* ================================================================== */
/* Light (DFU LightNormal.cs)                                          */

/* the MagicCandle prefab: a white point light of range 15, intensity 1 */
#define CANDLE_RADIUS     (15.0f)
#define CANDLE_INTENSITY  (1.0f)
/* LightNormal.StartMagicCandle: 1.4 m in front of the player */
#define CANDLE_DISTANCE   (1.4f)
/*
 * ... and controller height x 0.25 above the player object, whose origin
 * is the capsule centre: 0.9 + 0.45 above the feet when standing.
 */
#define CANDLE_HEIGHT     (LF_PLAYER_MOTOR_STANDING_HEIGHT * 0.75f)

#define LF_TYPE_LIGHT_EFFECT (lf_light_effect_get_type())
G_DECLARE_FINAL_TYPE(LfLightEffect, lf_light_effect, LF, LIGHT_EFFECT, LfIncumbentEffect)

struct _LfLightEffect {
	LfIncumbentEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfLightEffect, lf_light_effect, LF_TYPE_INCUMBENT_EFFECT)

static gboolean
light_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	(void)self;
	return LF_IS_LIGHT_EFFECT(other);
}

static void
lf_light_effect_class_init(LfLightEffectClass *klass)
{
	/* the light itself is lf_effects_get_spell_light(), read every tick */
	LF_INCUMBENT_EFFECT_CLASS(klass)->is_like_kind = light_is_like_kind;
}

static void
lf_light_effect_init(LfLightEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, LF_EFFECTS_B_KEY_LIGHT);
	props->classic_key = lf_magic_make_classic_key(15, LF_MAGIC_SUBGROUP_NONE,
	                                               LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Light", NULL);
	props->spellmaker_text = 1563;
	props->spellbook_text = 1263;
	props->support_duration = TRUE;
	props->allowed_targets = LF_EFFECT_TARGET_CASTER;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_ILLUSION;
	lf_effects_set_costs(&props->duration_costs, 8.0f, 40.0f);
}

/* ================================================================== */
/* Mage Light (DFU MageLight.cs, five variants)                        */

#define MAGE_LIGHT_VARIANTS  (5)
#define MAGE_LIGHT_RADIUS    (18.0f)
#define MAGE_LIGHT_INTENSITY (1.1f)

static const gchar *const mage_light_names[MAGE_LIGHT_VARIANTS] = {
	"Inferno", "Rime", "Venom", "Storm", "Arcane"
};

/* DFU effectColors (Color32) */
static const guint8 mage_light_colors[MAGE_LIGHT_VARIANTS][3] = {
	{ 154, 24, 8 },
	{ 158, 202, 202 },
	{ 101, 160, 60 },
	{ 68, 124, 192 },
	{ 101, 137, 120 }
};

#define LF_TYPE_MAGE_LIGHT_EFFECT (lf_mage_light_effect_get_type())
G_DECLARE_FINAL_TYPE(LfMageLightEffect, lf_mage_light_effect, LF, MAGE_LIGHT_EFFECT,
                     LfIncumbentEffect)

struct _LfMageLightEffect {
	LfIncumbentEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfMageLightEffect, lf_mage_light_effect, LF_TYPE_INCUMBENT_EFFECT)

static void
mage_light_set_variant(
	LfEffect *effect,
	gint      variant
){
	g_autofree gchar *key = NULL;
	LfEffectProperties *props;

	variant = CLAMP(variant, 0, MAGE_LIGHT_VARIANTS - 1);
	props = lf_effect_get_properties_mut(effect);
	key = g_strdup_printf("MageLight-%s", mage_light_names[variant]);
	lf_effect_properties_set_key(props, key);
	lf_effect_properties_set_names(props, "Mage Light", mage_light_names[variant]);
}

/* DFU IsLikeKind: "other is MageLight" (any variant) */
static gboolean
mage_light_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	(void)self;
	return LF_IS_MAGE_LIGHT_EFFECT(other);
}

static void
lf_mage_light_effect_class_init(LfMageLightEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->set_variant = mage_light_set_variant;
	LF_INCUMBENT_EFFECT_CLASS(klass)->is_like_kind = mage_light_is_like_kind;
}

static void
lf_mage_light_effect_init(LfMageLightEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	/* DFU's descriptions are its own CSV text, not TEXT.RSC records */
	props->spellmaker_text = LF_EFFECT_TEXT_NONE;
	props->spellbook_text = LF_EFFECT_TEXT_NONE;
	props->support_duration = TRUE;
	props->allowed_targets = LF_EFFECT_TARGET_CASTER;
	/* DisableReflectiveEnumeration: not offered by the spellmaker */
	props->allowed_stations = 0;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->magic_skill = LF_SKILL_ILLUSION;
	lf_effects_set_costs(&props->duration_costs, 8.0f, 40.0f);
	lf_effect_set_variant_count(LF_EFFECT(self), MAGE_LIGHT_VARIANTS);
	mage_light_set_variant(LF_EFFECT(self), 0);
}

/* ------------------------------------------------------------------ */
/* the spell light                                                     */

/* the running incumbent of type @type */
static LfEffect *
find_running(
	LfEffectManager *manager,
	GType            type
){
	guint b;

	for (b = 0; b < lf_effect_manager_get_bundle_count(manager); b++) {
		LfLiveBundle *bundle;
		guint e;

		bundle = lf_effect_manager_get_bundle(manager, b);
		for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++) {
			LfEffect *effect;

			effect = lf_live_bundle_get_effect(bundle, e);
			if (G_TYPE_CHECK_INSTANCE_TYPE(effect, type) && !lf_effect_has_ended(effect) &&
			    lf_incumbent_effect_is_incumbent(LF_INCUMBENT_EFFECT(effect)))
				return effect;
		}
	}
	return NULL;
}

gboolean
lf_effects_get_spell_light(
	LfEffectManager *manager,
	LfSession       *session,
	gfloat          *position,
	gfloat          *rgb,
	gfloat          *radius,
	gfloat          *intensity
){
	LfEffect *effect;
	LfEntity *host;
	gfloat feet[3];
	gfloat yaw;
	gfloat pitch;
	guint k;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);
	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(position != NULL && rgb != NULL, FALSE);
	g_return_val_if_fail(radius != NULL && intensity != NULL, FALSE);

	host = lf_effect_manager_get_entity(manager);
	if (host == NULL || lf_entity_is_dead(host))
		return FALSE;
	if (session != NULL && lf_session_get_player(session) != NULL &&
	    LF_ENTITY(lf_session_get_player(session)) == host) {
		lf_session_get_player_position(session, feet);
		lf_session_get_player_look(session, &yaw, &pitch);
	} else {
		lf_entity_get_position(host, feet);
		yaw = lf_entity_get_yaw(host);
	}

	/* the magic candle (DFU's Light: player object only) */
	effect = find_running(manager, LF_TYPE_LIGHT_EFFECT);
	if (effect != NULL) {
		gfloat rad;

		rad = yaw * (gfloat)G_PI / 180.0f;
		position[0] = feet[0] + sinf(rad) * CANDLE_DISTANCE;
		position[1] = feet[1] + CANDLE_HEIGHT;
		position[2] = feet[2] + cosf(rad) * CANDLE_DISTANCE;
		rgb[0] = rgb[1] = rgb[2] = 1.0f;
		*radius = CANDLE_RADIUS;
		*intensity = CANDLE_INTENSITY;
		return TRUE;
	}

	/* Mage Light: on the player object (the capsule centre) */
	effect = find_running(manager, LF_TYPE_MAGE_LIGHT_EFFECT);
	if (effect != NULL) {
		gint variant;

		variant = CLAMP(lf_effect_get_current_variant(effect), 0, MAGE_LIGHT_VARIANTS - 1);
		position[0] = feet[0];
		position[1] = feet[1] + LF_PLAYER_MOTOR_STANDING_HEIGHT * 0.5f;
		position[2] = feet[2];
		for (k = 0; k < 3; k++)
			rgb[k] = (gfloat)mage_light_colors[variant][k] / 255.0f;
		*radius = MAGE_LIGHT_RADIUS;
		*intensity = MAGE_LIGHT_INTENSITY;
		return TRUE;
	}
	return FALSE;
}

/* ================================================================== */
/* Morph Self (DFU MorphSelf.cs)                                       */

#define LF_TYPE_MORPH_SELF_EFFECT (lf_morph_self_effect_get_type())
G_DECLARE_FINAL_TYPE(LfMorphSelfEffect, lf_morph_self_effect, LF, MORPH_SELF_EFFECT, LfEffect)

struct _LfMorphSelfEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfMorphSelfEffect, lf_morph_self_effect, LF_TYPE_EFFECT)

/*
 * DFU MagicRound: the lycanthrope's racial override changes shape (its
 * cooldown and state belong to the override), then the effect ends at
 * once.  The override is U5.2c's Lycanthropy effect: the effect-round
 * hook ("key" "MorphSelf", subject the host) tells scripts, then
 * lf_effects_c_morph_self() changes the shape.  Nothing happens for a
 * host without lycanthropy.
 */
static void
morph_self_magic_round(LfEffect *effect)
{
	LfEffectManager *manager;

	LF_EFFECT_CLASS(lf_morph_self_effect_parent_class)->magic_round(effect);
	manager = lf_effect_get_manager(effect);
	if (manager != NULL && lf_effect_manager_has_lycanthropy(manager)) {
		lf_effect_emit_hook_private(effect, LF_HOOK_EFFECT_ROUND, -1);
		lf_effects_c_morph_self(manager, FALSE);
	}
	lf_effect_set_rounds_remaining(effect, 0);
}

static void
lf_morph_self_effect_class_init(LfMorphSelfEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->magic_round = morph_self_magic_round;
}

static void
lf_morph_self_effect_init(LfMorphSelfEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, "MorphSelf");
	props->classic_key = lf_magic_make_classic_key(29, LF_MAGIC_SUBGROUP_NONE,
	                                               LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Morph Self", NULL);
	props->spellmaker_text = 1579;
	props->spellbook_text = 1279;
	props->allowed_targets = LF_EFFECT_TARGET_CASTER;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = 0;
	props->show_spell_icon = FALSE;
	props->magic_skill = LF_SKILL_ILLUSION;
}

/* ================================================================== */

void
lf_effects_register_illusion(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));

	/* DFU's directory order (ConcealmentEffect is abstract) */
	lf_effects_register_one(registry, LF_TYPE_CHAMELEON_NORMAL_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_CHAMELEON_TRUE_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_INVISIBILITY_NORMAL_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_INVISIBILITY_TRUE_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_LIGHT_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_MAGE_LIGHT_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_MORPH_SELF_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_SHADOW_NORMAL_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_SHADOW_TRUE_EFFECT);
}

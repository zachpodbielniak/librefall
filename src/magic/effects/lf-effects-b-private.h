/*
 * lf-effects-b-private.h - helpers of the Alteration, Illusion,
 *                          Mysticism and Thaumaturgy effects (U5.2b)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  Shared by lf-effects-alteration.c,
 * lf-effects-illusion.c, lf-effects-mysticism.c and
 * lf-effects-thaumaturgy.c, and by the U5.2b blocks of the player motor
 * (src/physics/lf-player-motor.c) and the action system
 * (src/interact/lf-action-system.c), which reach the player's effect
 * manager through the binding functions below.  Ports of Daggerfall
 * Unity (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop); see
 * docs/magic/alteration.org and its siblings.
 */

#ifndef LF_EFFECTS_B_PRIVATE_H
#define LF_EFFECTS_B_PRIVATE_H

#include "librefall.h"
#include "magic/effects/lf-effects-private.h"

G_BEGIN_DECLS

/* --- keys used across the U5.2b files --- */

#define LF_EFFECTS_B_KEY_SHIELD          "Shield"
#define LF_EFFECTS_B_KEY_SOUL_TRAP       "SoulTrap"
#define LF_EFFECTS_B_KEY_LOCK            "Lock"
#define LF_EFFECTS_B_KEY_OPEN            "Open"
#define LF_EFFECTS_B_KEY_LIGHT           "Light"
#define LF_EFFECTS_B_KEY_TELEPORT        "Teleport-Effect"
#define LF_EFFECTS_B_KEY_LEVITATE        "Levitate"
#define LF_EFFECTS_B_KEY_DETECT_ENEMY    "Detect-Enemy"
#define LF_EFFECTS_B_KEY_DETECT_MAGIC    "Detect-Magic"
#define LF_EFFECTS_B_KEY_DETECT_TREASURE "Detect-Treasure"

/* PlayerGPS.GetNearbyObjects' default range (Unity units = metres) */
#define LF_EFFECTS_B_NEARBY_RANGE (14.0f)

/* HUD messages (DFU TextManager keys in brackets) */
#define LF_EFFECTS_B_MSG_PARALYZED       "You are paralyzed."              /* youAreParalyzed */
#define LF_EFFECTS_B_MSG_SLOWFALL        "Slow fall active."               /* slowFallActive */
#define LF_EFFECTS_B_MSG_BLENDING        "You are blending."               /* youAreBlending */
#define LF_EFFECTS_B_MSG_INVISIBLE       "You are invisible."              /* youAreInvisible */
#define LF_EFFECTS_B_MSG_SHADE           "You are a shade."                /* youAreAShade */
#define LF_EFFECTS_B_MSG_READY_TO_LOCK   "Ready to lock."                  /* readyToLock */
#define LF_EFFECTS_B_MSG_ALREADY_LOCKED  "Door already locked."            /* doorAlreadyLocked */
#define LF_EFFECTS_B_MSG_DOOR_LOCKED     "Door is now locked."             /* doorLocked */
#define LF_EFFECTS_B_MSG_READY_TO_OPEN   "Ready to open."                  /* readyToOpen */
#define LF_EFFECTS_B_MSG_OPEN_FAILED     "Lock is too powerful."           /* openFailed */
#define LF_EFFECTS_B_MSG_TRAP_HUMANOID   "Trap will not work on humanoids." /* trapHumanoid */
#define LF_EFFECTS_B_MSG_TRAP_ACTIVE     "Trap active."                    /* trapActive */
#define LF_EFFECTS_B_MSG_TRAP_SUCCESS    "Trapped soul."                   /* trapSuccess */
#define LF_EFFECTS_B_MSG_TRAP_NONE_EMPTY "You have no empty soul traps!"   /* trapNoneEmpty */
#define LF_EFFECTS_B_MSG_TRAP_FAIL       "Trap failed."                    /* trapFail */
#define LF_EFFECTS_B_MSG_DISPEL_SUCCESS  "Dispel magic was a success..."   /* dispelMagicSuccess */
#define LF_EFFECTS_B_MSG_DISPEL_FAILED   "Dispel magic failed..."          /* dispelMagicFailed */
#define LF_EFFECTS_B_MSG_ANCHOR_SET      "Anchor set."                     /* librefall's own */
/* librefall's own wording; DFU shows TEXT.RSC record 4001 */
#define LF_EFFECTS_B_MSG_NO_ANCHOR       "You must set an anchor first."
#define LF_EFFECTS_B_MSG_IDENTIFIED      "Item identified."                /* librefall's own */
#define LF_EFFECTS_B_MSG_NOT_IDENTIFIED  "Identify failed."                /* librefall's own */

/* --- shared helpers (lf-effects-alteration.c) --- */

/*
 * lf_effects_b_host_is_player:
 * TRUE when the effect's host entity is an LfPlayer.
 */
G_GNUC_INTERNAL gboolean
lf_effects_b_host_is_player(LfEffect *effect);

/*
 * lf_effects_b_message:
 * Posts @text to the HUD when the host is the player (DFU
 * DaggerfallUI.AddHUDText guarded by "the host manager is player").
 */
G_GNUC_INTERNAL void
lf_effects_b_message(
	LfEffect    *effect,
	const gchar *text
);

/*
 * lf_effects_b_player_aggro:
 * DFU BaseEntityEffect.PlayerAggro: a spell the player cast on an enemy
 * makes it hostile and turns it on the player.
 */
G_GNUC_INTERNAL void
lf_effects_b_player_aggro(LfEffect *effect);

/*
 * lf_effects_b_bind_world:
 * Lets the session's player motor and action system read the host's
 * effects (the U5.2b blocks of lf-player-motor.c and lf-action-system.c);
 * does nothing unless the host is the session's player.  Called from the
 * start and constant effect of the effects those systems read.
 */
G_GNUC_INTERNAL void
lf_effects_b_bind_world(LfEffect *effect);

/*
 * lf_effects_b_ensure_damage_hook:
 * Connects (once per hook bus) the "builtin" LF_HOOK_DAMAGE handler that
 * applies Shield (DFU DaggerfallEntity.DecreaseHealth) and Soul Trap
 * (DFU EnemyEntity.SetHealth / AttemptSoulTrap) to every entity of the
 * bus.  Called when a Shield or Soul Trap effect starts or resumes.
 */
G_GNUC_INTERNAL void
lf_effects_b_ensure_damage_hook(LfEffect *effect);

/*
 * lf_effects_b_shield_absorb:
 * DFU Shield.DamageShield on the host's running Shield incumbent;
 * returns the damage that passes through.
 */
G_GNUC_INTERNAL gint
lf_effects_b_shield_absorb(
	LfEffectManager *manager,
	gint             amount
);

/*
 * LfFlagEffect (lf-effects-alteration.c):
 * Private abstract incumbent base of the effects whose DFU Start*() /
 * Stop*() only set a DaggerfallEntity flag (Climbing, Jumping, Slowfall,
 * Water Breathing, Paralyze, Silence, Levitate, Water Walking).  The
 * subclass fills the class fields in its class_init:
 *
 *   flag        the LfEntityEffectFlags bit raised every tick;
 *   message     the HUD text shown once to a player host (NULL none);
 *   aggro       a player's spell turns an enemy host hostile
 *               (DFU PlayerAggro on start and every tick);
 *   bind_world  the motor or the action system reads the flag
 *               (lf_effects_b_bind_world()).
 *
 * Rounds stack onto the incumbent (DFU AddState) and an effect is of a
 * like kind with its own type only (DFU IsLikeKind "other is T").
 */
#define LF_TYPE_FLAG_EFFECT (lf_flag_effect_get_type())
G_GNUC_INTERNAL GType lf_flag_effect_get_type(void) G_GNUC_CONST;
G_DECLARE_DERIVABLE_TYPE(LfFlagEffect, lf_flag_effect, LF, FLAG_EFFECT, LfIncumbentEffect)

struct _LfFlagEffectClass {
	LfIncumbentEffectClass parent_class;

	guint        flag;
	const gchar *message;
	gboolean     aggro;
	gboolean     bind_world;
};

/*
 * lf_effects_b_flag_props:
 * The SetProperties every flag effect shares: @key, the classic key of
 * @group / @subgroup, @group_name, the spellmaker TEXT.RSC record @text
 * (the spellbook record is @text - 300), duration support.  Returns the
 * properties for the rest.
 */
G_GNUC_INTERNAL LfEffectProperties *
lf_effects_b_flag_props(
	LfEffect    *effect,
	const gchar *key,
	guint        group,
	guint        subgroup,
	const gchar *group_name,
	gint         text
);

/* --- Soul Trap (lf-effects-mysticism.c) --- */

/*
 * lf_effects_b_soul_trap_on_death:
 * DFU EnemyEntity.AttemptSoulTrap for a hit that would kill @target
 * (@amount >= its health): returns the damage to apply (health - 1 keeps
 * an enemy whose soul has nowhere to go alive).
 */
G_GNUC_INTERNAL gint
lf_effects_b_soul_trap_on_death(
	LfEntity *target,
	gint      amount
);

/* --- choice effects (lf-effects-mysticism.c) --- */

/*
 * LfChoiceEffect:
 * Private abstract base of the effects that wait for the player to pick
 * something (DFU opens a window: Create Item's list picker, Dispel
 * Magic's spell picker, Teleport's anchor/teleport box, Identify's trade
 * window).  librefall keeps the choice on the effect, headless:
 * lf_effects_find_choice() finds it, the UI or a script lists the
 * labels and answers with lf_effects_choose().  While a choice is
 * pending the effect keeps one round so its bundle is not removed.
 */
#define LF_TYPE_CHOICE_EFFECT (lf_choice_effect_get_type())
G_GNUC_INTERNAL GType lf_choice_effect_get_type(void) G_GNUC_CONST;
G_DECLARE_DERIVABLE_TYPE(LfChoiceEffect, lf_choice_effect, LF, CHOICE_EFFECT, LfEffect)

struct _LfChoiceEffectClass {
	LfEffectClass parent_class;

	/* the labels of the current choices (transfer full, element gchar *) */
	GPtrArray *(*get_choices) (LfChoiceEffect  *self);
	/* answers with choice @index; FALSE with @error when refused */
	gboolean   (*choose)      (LfChoiceEffect  *self,
	                           guint            index,
	                           GError         **error);
	/* the player closed the prompt without a choice */
	void       (*cancel)      (LfChoiceEffect  *self);
};

/* opens (TRUE) or closes the prompt; closing lets the effect expire */
G_GNUC_INTERNAL void
lf_choice_effect_set_pending(
	LfChoiceEffect *self,
	gboolean        pending
);

G_GNUC_INTERNAL gboolean
lf_choice_effect_is_pending(LfChoiceEffect *self);

/* --- Open and Lock (lf-effects-mysticism.c) --- */

/*
 * lf_effects_b_door_spell:
 * DFU PlayerActivate.HandleLockEffect / HandleOpenEffect: a running Lock
 * (first) or Open incumbent of @manager acts on @door; returns TRUE when
 * one did (the activation is then consumed).
 */
G_GNUC_INTERNAL gboolean
lf_effects_b_door_spell(
	LfEffectManager *manager,
	LfActionSystem  *actions,
	LfSceneObject   *door
);

/* --- the U5.2b blocks of other files --- */

/*
 * lf_player_motor_bind_effects:
 * (lf-player-motor.c) the motor reads the constant flags of @manager
 * (weak; the player's) every step: levitation, slow falling, enhanced
 * jumping, water walking, paralysis.  %NULL unbinds.
 */
void
lf_player_motor_bind_effects(
	LfPlayerMotor   *motor,
	LfEffectManager *manager
);

/* (lf-player-motor.c) the manager the motor reads, or NULL */
LfEffectManager *
lf_player_motor_get_bound_effects(LfPlayerMotor *motor);

/*
 * lf_action_system_bind_effects:
 * (lf-action-system.c) the player's door activations
 * (lf_action_system_toggle_door()) first give the Open and Lock spells
 * of @manager (weak) a chance.  %NULL unbinds.
 */
void
lf_action_system_bind_effects(
	LfActionSystem  *actions,
	LfEffectManager *manager
);

/*
 * lf_lighting_get_spell_light:
 * (lf-lighting.c) the spell light of the last lf_lighting_update()
 * (lf_effects_get_spell_light() of the player); FALSE when none shines.
 */
gboolean
lf_lighting_get_spell_light(
	LfLighting *self,
	gfloat     *position,
	gfloat     *rgb,
	gfloat     *radius
);

G_END_DECLS

#endif /* LF_EFFECTS_B_PRIVATE_H */

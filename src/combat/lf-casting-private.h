/*
 * lf-casting-private.h - in-library helpers of spell casting (U5.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The pure pieces of LfSpellCast,
 * LfMissile and the enemy spell choice that the hermetic tests check
 * directly: the cast animation table and hand layout, the missile
 * archives, sounds and light colours per element, the entity shapes
 * missiles and touch spells hit, aiming, area selection, and the
 * enemy spell lists of data/tables/enemy-spells.yaml.
 *
 * Ports of Daggerfall Unity (Copyright (C) 2009-2023 Daggerfall
 * Workshop, MIT License): FPSSpellCasting (frames, layout),
 * WeaponBasics.GetMagicAnimFilename, DaggerfallMissile and the missile
 * prefabs (archives, impact sounds, light colours, frame rates),
 * EnemyEntity.SetEnemySpells and EnemyMotor's spell checks.  See
 * docs/licenses.org and docs/combat/spells.org.
 */

#ifndef LF_CASTING_PRIVATE_H
#define LF_CASTING_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* --- the first-person cast animation (DFU FPSSpellCasting) --- */

/* the frame sequence: starts and ends with frame 0 (frameIndices) */
#define LF_CASTING_ANIM_STEPS (7)

/* the classic layout the hands are drawn into (nativeScreenWidth/Height) */
#define LF_CASTING_NATIVE_WIDTH  (300.0f)
#define LF_CASTING_NATIVE_HEIGHT (200.0f)

/* small frames (0, 5 and fire's 4) sit this fraction of the screen
 * further out (smallFrameAdjust) */
#define LF_CASTING_SMALL_FRAME_ADJUST (0.134f)

/* radius of the touch sphere cast (DaggerfallMissile.SphereCastRadius) */
#define LF_CASTING_TOUCH_RADIUS (0.25f)

/* --- missiles (DaggerfallMissile and its prefabs) --- */

/* flight and impact billboard frame rates */
#define LF_CASTING_MISSILE_FPS (5.0f)
#define LF_CASTING_IMPACT_FPS  (15.0f)

/* the missile light: range 6 m, intensity 1, x 1.5 after the impact */
#define LF_CASTING_LIGHT_RADIUS          (6.0f)
#define LF_CASTING_LIGHT_INTENSITY       (1.0f)
#define LF_CASTING_LIGHT_IMPACT_FACTOR   (1.5f)

/* the casting hand's light (librefall): small, while the animation plays */
#define LF_CASTING_HAND_LIGHT_RADIUS     (3.0f)
#define LF_CASTING_HAND_LIGHT_INTENSITY  (0.75f)

/* --- enemy spells (EnemyAttack / EnemyMotor) --- */

/* ranged spells only between these distances (min/maxRangedDistance) */
#define LF_CASTING_ENEMY_MIN_RANGED (6.0f)
#define LF_CASTING_ENEMY_MAX_RANGED (51.2f)

/* one in this many classic updates an enemy in range casts (Random.value
 * < 1/40f) */
#define LF_CASTING_ENEMY_RANGED_ODDS (40)

/* the object data key under which a melee knows its session's caster
 * (the weapon view hides while the player casts) */
#define LF_CASTING_MELEE_KEY "lf-spell-cast"

/*
 * lf_casting_anim_filename:
 * The element's cast animation CIF (WeaponBasics.GetMagicAnimFilename):
 * FIRE00C6.CIF, FRST00C6.CIF, POIS00C6.CIF, SHOK00C6.CIF, MJIC00C6.CIF;
 * NULL for none (no animation).
 */
const gchar *
lf_casting_anim_filename(LfEffectElement element);

/*
 * lf_casting_anim_record:
 * The CIF record shown at animation step (0 .. LF_CASTING_ANIM_STEPS - 1)
 * of frameIndices { 0, 1, 2, 3, 4, 5, 0 }; -1 outside.
 */
gint
lf_casting_anim_record(gint step);

/*
 * lf_casting_hand_layout:
 * DFU UpdateSpellCast + AlignLeftHand / AlignRightHand: the screen
 * rectangles (x, y, w, h) of the left hand (the record as stored) and
 * the right hand (the record mirrored) of record @record of a
 * @width x @height frame on a @screen_width x @screen_height window.
 * @left_handed swaps the two (the unmirrored hand on the right).
 */
void
lf_casting_hand_layout(
	LfEffectElement  element,
	gint             record,
	gint             width,
	gint             height,
	gfloat           screen_width,
	gfloat           screen_height,
	gboolean         left_handed,
	gfloat          *left_rect,
	gfloat          *right_rect
);

/*
 * lf_casting_missile_archive:
 * The TEXTURE archive of the element's missile (record 0 flies, record 1
 * is the impact): fire 375, cold 376, poison 377, shock 378, magic 379
 * (none: cold, as DFU's default).
 */
guint
lf_casting_missile_archive(LfEffectElement element);

/*
 * lf_casting_impact_sound:
 * DAGGER.SND clip of the element's impact (the prefabs' ImpactSound):
 * magic 86, poison 87, shock 88, fire 89, cold 90; -1 for none.
 */
gint
lf_casting_impact_sound(LfEffectElement element);

/*
 * lf_casting_element_color:
 * The element's light colour (the prefabs' Light colour), linear RGB.
 */
void
lf_casting_element_color(
	LfEffectElement  element,
	gfloat          *rgb
);

/*
 * lf_casting_entity_height:
 * The height of an entity's cylinder: an enemy's sprite height, the
 * player's standing capsule otherwise.
 */
gfloat
lf_casting_entity_height(LfEntity *entity);

/*
 * lf_casting_entity_centre:
 * Feet plus half the height (the controller centre DFU aims from).
 */
void
lf_casting_entity_centre(
	LfEntity *entity,
	gfloat   *out
);

/*
 * lf_casting_sweep_entity:
 * Sweeps a sphere of @radius from @origin along the unit @direction up
 * to @max_distance against the entity's vertical cylinder
 * (LF_ENEMY_AI_RADIUS, lf_casting_entity_height()).  Returns the travel
 * distance at first contact (0 when it starts inside), or a negative
 * value for a miss.
 */
gfloat
lf_casting_sweep_entity(
	LfEntity     *entity,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        radius,
	gfloat        max_distance
);

/*
 * lf_casting_distance_to_entity:
 * Distance from @point to the entity's cylinder (0 inside).
 */
gfloat
lf_casting_distance_to_entity(
	LfEntity     *entity,
	const gfloat *point
);

/*
 * lf_casting_candidates:
 * Every living entity a spell of @session can reach: the entity
 * manager's entities and the player (who is not in the manager), and
 * the dead whose bodies spells still strike (lf_entity_get_corpse_health(),
 * foes.expansion).
 * Transfer container; the entities are referenced.
 */
GPtrArray *
lf_casting_candidates(LfSession *session);

/*
 * lf_casting_area_targets:
 * DFU DoAreaOfEffect: every living candidate within @radius of @centre
 * (lf_casting_distance_to_entity()), except @exclude (nullable), in
 * candidate order.  Transfer container; entries referenced.
 */
GPtrArray *
lf_casting_area_targets(
	LfSession    *session,
	const gfloat *centre,
	gfloat        radius,
	LfEntity     *exclude
);

/*
 * lf_casting_aim:
 * DFU GetAimPosition / GetAimDirection: the session's player aims from
 * the eye along the look; any other entity from its centre towards its
 * AI target's centre (its heading without one).  @direction is unit
 * length.
 */
void
lf_casting_aim(
	LfSession *session,
	LfEntity  *caster,
	gfloat    *origin,
	gfloat    *direction
);

/*
 * lf_casting_sweep:
 * The nearest entity (not @exclude) a sphere of @radius from @origin
 * along the unit @direction touches within @max_distance before the
 * collision world's first solid surface; @out_distance gets its travel
 * distance.  @out_wall (optional) gets the distance at which the sphere
 * touches the world (G_MAXFLOAT for none).
 */
LfEntity *
lf_casting_sweep(
	LfSession    *session,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        radius,
	gfloat        max_distance,
	LfEntity     *exclude,
	gfloat       *out_distance,
	gfloat       *out_wall
);

/*
 * lf_casting_is_player:
 * Whether @entity is the session's player.
 */
gboolean
lf_casting_is_player(
	LfSession *session,
	LfEntity  *entity
);

/* --- the player's spells at townsfolk (M7 parity: DFU HandleAttackFromSource) --- */

/*
 * LfCastingHarm:
 * What a bundle does to a townsperson it reaches: nothing (heals,
 * buffs), an assault (the effects whose start calls PlayerAggro or
 * *FromSource: damage, drain, transfer, paralyse, silence) or a lethal
 * assault (damage to health: the person dies, as from a weapon).
 */
typedef enum {
	LF_CASTING_HARM_NONE,
	LF_CASTING_HARM_ASSAULT,
	LF_CASTING_HARM_LETHAL
} LfCastingHarm;

/*
 * lf_casting_bundle_harm:
 * The harm of @bundle's effects by their keys.
 */
LfCastingHarm
lf_casting_bundle_harm(LfEffectBundle *bundle);

/*
 * lf_casting_sweep_townsperson:
 * The nearest walking townsperson (static people are not hit, as by
 * weapons) a spell from @origin along @direction reaches within
 * @max_distance; NULL without one.  @out_distance gets the distance.
 */
LfNpc *
lf_casting_sweep_townsperson(
	LfSession    *session,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        max_distance,
	gfloat       *out_distance
);

/*
 * lf_casting_hit_townsperson:
 * The player's harmful @bundle reached @npc: a lethal one kills a
 * townsperson (a guard survives), then the crime system hears of the
 * assault or murder (lf_crime_system_person_attacked()).  Nothing for
 * another caster or a harmless bundle.
 *
 * Returns: %TRUE when the person was attacked
 */
gboolean
lf_casting_hit_townsperson(
	LfSession      *session,
	LfEffectBundle *bundle,
	LfEntity       *caster,
	LfNpc          *npc
);

/*
 * lf_casting_hit_townsfolk_around:
 * lf_casting_hit_townsperson() on every walking person within @radius
 * of @centre (an area spell's burst).
 *
 * Returns: the number attacked
 */
guint
lf_casting_hit_townsfolk_around(
	LfSession      *session,
	LfEffectBundle *bundle,
	LfEntity       *caster,
	const gfloat   *centre,
	gfloat          radius
);

/* --- LfMissile internals --- */

/*
 * lf_missile_get_impact_age_private:
 * The age at impact, negative before.
 */
gfloat
lf_missile_get_impact_age_private(LfMissile *self);

/*
 * lf_missile_impact_private:
 * Ends the flight where the missile is and delivers its payload: to
 * @target (nullable) for single targets, or to every candidate within
 * LF_MISSILE_EXPLOSION_RADIUS (not @exclude) for areas; plays the impact
 * sound.  The impact animation starts.  Area around caster spells are
 * missiles that impact at once.  Returns the number of entities the
 * payload was delivered to.
 */
guint
lf_missile_impact_private(
	LfMissile *self,
	LfSession *session,
	LfEntity  *target,
	LfEntity  *exclude
);

/* --- LfSpellCast internals --- */

/*
 * lf_spell_cast_finish_private:
 * Plays the rest of the player's cast animation at once (releasing the
 * spell when it was not released yet).  Scripts cast this way.
 */
void
lf_spell_cast_finish_private(LfSpellCast *self);

/*
 * lf_spell_cast_get_element_private:
 * The element of the animation that plays, NONE when idle.
 */
LfEffectElement
lf_spell_cast_get_element_private(LfSpellCast *self);

/* --- enemy spells (data/tables/enemy-spells.yaml) --- */

/*
 * lf_enemy_spells_get_list:
 * The SPELLS.STD ids an enemy of @mobile_id learns: the monster's list,
 * or for a spellcasting class enemy (@casts_spells) the class list of
 * its @level (level / 3, at most the last).  Empty for the rest.
 */
GArray *
lf_enemy_spells_get_list(
	gint     mobile_id,
	gint     level,
	gboolean casts_spells
);

/*
 * lf_enemy_spells_get_max_magicka:
 * SetEnemySpells' spell points: 10 x level + 100.
 */
gint
lf_enemy_spells_get_max_magicka(gint level);

/* --- spell traps (M5 integration, DFU DaggerfallAction.CastSpell) --- */

/* the classic trap cooldown: every trigger takes this off, a cast resets
 * it to LF_SPELL_TRAP_COOLDOWN (DFU's observed approximation) */
#define LF_SPELL_TRAP_COOLDOWN       (1000.0f)
#define LF_SPELL_TRAP_COOLDOWN_STEP  (45.454546f)

/* the height above the action object the trap's missile leaves from
 * (DFU 40 classic units) */
#define LF_SPELL_TRAP_AIM_HEIGHT     (1.0f)

/*
 * lf_spell_trap_attach:
 * Connects the session's action-triggered hook: an RDB action of kind
 * cast-spell (its index is the SPELLS.STD id) readies a caster-only
 * spell on the player for free, or fires the spell at the player from
 * the object as a missile without a caster (touch spells become
 * single target at range), at most once per cooldown.  The session
 * calls it once.
 */
void
lf_spell_trap_attach(LfSession *session);

G_END_DECLS

#endif /* LF_CASTING_PRIVATE_H */

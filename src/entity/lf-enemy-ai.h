/*
 * lf-enemy-ai.h - enemy senses, movement and attacks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.3 (entities), brought to
 * Daggerfall Unity parity by the enemy AI lane.  Ports Daggerfall
 * Unity's EnemySenses, EnemyMotor, EnemyAttack and EnemySounds (MIT):
 * sight, hearing and the stealth check, target prediction and search,
 * pursuit with capsule move-and-slide along walk-grid paths
 * (#LfNavGrid), obstacle checks and detours, doors, flying and
 * swimming, knock-back and fall damage, melee and bow attacks timed by
 * the billboard's hit frame, spells, the enhanced combat AI option
 * (strafing, backing off, retreating), enemy infighting, language
 * pacification and attract sounds.  See docs/entity/ai.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ENEMY_AI_H
#define LF_ENEMY_AI_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_ENEMY_AI_SIGHT_RANGE:
 *
 * Base sight range in metres (DFU EnemySenses `SightRadius`, 4096 DF
 * units); #LfMobileEnemy.sight_modifier adjusts it.
 */
#define LF_ENEMY_AI_SIGHT_RANGE (102.4f)

/**
 * LF_ENEMY_AI_HEARING_RANGE:
 *
 * Base hearing range in metres (DFU `HearingRadius`, 25 m).
 */
#define LF_ENEMY_AI_HEARING_RANGE (25.0f)

/**
 * LF_ENEMY_AI_MELEE_RANGE:
 *
 * Distance in metres at which a melee attack can start (DFU
 * EnemyAttack's `MeleeDistance`, 2.25).
 */
#define LF_ENEMY_AI_MELEE_RANGE (2.25f)

/**
 * LF_ENEMY_AI_RADIUS:
 *
 * Capsule radius of an enemy (collision with the world and the player).
 */
#define LF_ENEMY_AI_RADIUS (0.35f)

/**
 * LF_ENEMY_AI_MIN_RANGED_DISTANCE:
 *
 * Bows and ranged spells are used beyond this distance in metres (DFU
 * EnemyAttack `minRangedDistance`, 240 DF units).
 */
#define LF_ENEMY_AI_MIN_RANGED_DISTANCE (6.0f)

/**
 * LF_ENEMY_AI_MAX_RANGED_DISTANCE:
 *
 * ... and below this one (DFU `maxRangedDistance`, 2048 DF units).
 */
#define LF_ENEMY_AI_MAX_RANGED_DISTANCE (51.2f)

/**
 * LF_ENEMY_AI_ARROW_SPEED:
 *
 * Metres per second of an enemy's arrow (DFU: all arrows fly at 35).
 */
#define LF_ENEMY_AI_ARROW_SPEED (35.0f)

/**
 * LF_ENEMY_AI_ARROW_LIFESPAN:
 *
 * Seconds an arrow flies before it is gone (DFU DaggerfallMissile
 * `LifespanInSeconds`).
 */
#define LF_ENEMY_AI_ARROW_LIFESPAN (8.0f)

/**
 * LF_ENEMY_AI_OPEN_DOOR_DISTANCE:
 *
 * An enemy that can open doors opens an unlocked door in its way within
 * this many metres (DFU EnemyMotor `OpenDoorDistance`).
 */
#define LF_ENEMY_AI_OPEN_DOOR_DISTANCE (2.0f)

/**
 * LF_ENEMY_AI_DORMANT_DISTANCE:
 *
 * An enemy farther than this from the player that has no target and
 * stands still is dormant: it thinks only every
 * %LF_ENEMY_AI_DORMANT_INTERVAL seconds (librefall's update budget).
 */
#define LF_ENEMY_AI_DORMANT_DISTANCE (48.0f)

/**
 * LF_ENEMY_AI_DORMANT_INTERVAL:
 *
 * Seconds between two updates of a dormant enemy.
 */
#define LF_ENEMY_AI_DORMANT_INTERVAL (0.25f)

/**
 * LF_ENEMY_AI_NO_WATER:
 *
 * lf_enemy_ai_set_water_level() value for "no water known".
 */
#define LF_ENEMY_AI_NO_WATER (G_MAXFLOAT)

/**
 * LF_ENEMY_AI_ACTIONS_KEY:
 *
 * Object data key on the #LfEntityManager under which an
 * #LfActionSystem may be stored for enemies that have no session (tests,
 * tools): doors are opened and bashed through it.  Inside a session the
 * session's action system is used.
 */
#define LF_ENEMY_AI_ACTIONS_KEY "lf-enemy-ai-actions"

/**
 * LF_ENEMY_AI_WINDUP_MIN:
 *
 * Shortest wind-up of a telegraphed blow in seconds (`combat.telegraphs`).
 */
#define LF_ENEMY_AI_WINDUP_MIN (0.6f)

/**
 * LF_ENEMY_AI_WINDUP_MAX:
 *
 * Longest wind-up of a telegraphed blow in seconds.
 */
#define LF_ENEMY_AI_WINDUP_MAX (0.9f)

/**
 * LF_ENEMY_AI_TECHNIQUE_CHANCE:
 *
 * Percent of a weapon-bearing foe's wound-up blows that carry a
 * technique (`combat.enemy-techniques`, G9).
 */
#define LF_ENEMY_AI_TECHNIQUE_CHANCE (25)

/**
 * LF_ENEMY_AI_TECHNIQUE_WINDUP:
 *
 * The factor on the wind-up of a blow with a technique: the longer tell.
 */
#define LF_ENEMY_AI_TECHNIQUE_WINDUP (1.5f)

/**
 * LF_ENEMY_AI_TELL_NOW:
 *
 * The last seconds of a wind-up, when its tell burns at full strength.
 */
#define LF_ENEMY_AI_TELL_NOW (0.2f)

#define LF_TYPE_ENEMY_AI (lf_enemy_ai_get_type())

G_DECLARE_FINAL_TYPE(LfEnemyAi, lf_enemy_ai, LF, ENEMY_AI, GObject)

/**
 * LfEnemyAi:
 *
 * The brain of one #LfEnemy, run by #LfEntityManager each tick:
 *
 * 1. senses: the nearest hostile target (the player, or another team's
 *    enemy with `enhancements.enemy-infighting`) within sight with a
 *    clear ray through the #LfCollisionWorld, or within hearing range;
 * 2. motor: turn towards and move to the target (or its last known
 *    position), grounded with gravity, or flying/swimming by
 *    #LfMobileBehaviour; enhanced combat AI (`enhancements.enhanced-combat-ai`)
 *    adds strafing, backing up and fleeing at low health;
 * 3. attack: within %LF_ENEMY_AI_MELEE_RANGE start the primary attack
 *    animation; at its hit frame roll lf_formulas_calculate_attack() and
 *    apply lf_entity_damage() (source %LF_DAMAGE_SOURCE_HAND_TO_HAND for
 *    monsters, melee for armed humanoids) and request the attack sound.
 *
 * GPU-free and deterministic for a given #LfRandom.
 *
 * Arrows of archers fly as simple projectiles the AI owns (invisible,
 * as in classic) until they hit the world, an entity or their
 * lifespan ends.
 *
 * Far, idle enemies are dormant (see %LF_ENEMY_AI_DORMANT_DISTANCE) and
 * path queries share a per-manager budget, so many enemies stay cheap.
 *
 * Signals: #LfEnemyAi::state-changed (new #LfEnemyAiState, previous);
 * #LfEnemyAi::attacked (target #LfEntity, damage int, hit gboolean);
 * #LfEnemyAi::sound (kind string, clip int, volume float);
 * #LfEnemyAi::pacified (#LfSkill used); #LfEnemyAi::door-opened (load
 * id of the door).
 */

/**
 * lf_enemy_ai_new:
 * @enemy: the enemy it drives (weak reference: the enemy owns the AI)
 *
 * Returns: (transfer full): an idle AI
 */
LfEnemyAi *
lf_enemy_ai_new(LfEnemy *enemy);

/**
 * lf_enemy_ai_get_state:
 * @self: an #LfEnemyAi
 *
 * Returns: what it is doing
 */
LfEnemyAiState
lf_enemy_ai_get_state(LfEnemyAi *self);

/**
 * lf_enemy_ai_get_target:
 * @self: an #LfEnemyAi
 *
 * Returns: (transfer none) (nullable): the current target
 */
LfEntity *
lf_enemy_ai_get_target(LfEnemyAi *self);

/**
 * lf_enemy_ai_set_target:
 * @self: an #LfEnemyAi
 * @target: (nullable): force a target (scripts, being hit)
 */
void
lf_enemy_ai_set_target(
	LfEnemyAi *self,
	LfEntity  *target
);

/**
 * lf_enemy_ai_can_see:
 * @self: an #LfEnemyAi
 * @manager: the entity manager (collision world, options)
 * @other: an entity
 *
 * DFU EnemySenses.CanSeeTarget: within sight range, inside the field of
 * view (180 degrees, 190 with `enhancements.enhanced-combat-ai`) and a
 * clear ray between the two eyes through the manager's collision world
 * (no ray test without one).
 *
 * Returns: %TRUE when @other is within sight range with a clear ray
 */
gboolean
lf_enemy_ai_can_see(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	LfEntity        *other
);

/**
 * lf_enemy_ai_update:
 * @self: an #LfEnemyAi
 * @manager: the entity manager of the active space
 * @delta: seconds
 *
 * One think-move-attack step.
 */
void
lf_enemy_ai_update(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           delta
);

/**
 * lf_enemy_ai_is_moving:
 * @self: an #LfEnemyAi
 *
 * Returns: %TRUE when the last update moved the enemy
 */
gboolean
lf_enemy_ai_is_moving(LfEnemyAi *self);

/**
 * lf_enemy_ai_react_to_attacker:
 * @self: an #LfEnemyAi
 * @attacker: who hit the enemy
 *
 * DFU EnemyMotor.MakeEnemyHostileToAttacker: the attacker becomes the
 * target (with its position known) unless the current target is seen
 * within 2 m; an attack by the player makes the enemy hostile and turns
 * a player ally back to its own team.  #LfEnemy calls it for every hit.
 */
void
lf_enemy_ai_react_to_attacker(
	LfEnemyAi *self,
	LfEntity  *attacker
);

/**
 * lf_enemy_ai_knockback:
 * @self: an #LfEnemyAi
 * @speed: metres per second
 * @direction: (array fixed-size=3): direction of the push
 *
 * Starts a knock-back (DFU `KnockbackSpeed` / `KnockbackDirection`):
 * the enemy slides along @direction, losing speed every classic update,
 * playing its hurt animation while fast, and does nothing else.
 */
void
lf_enemy_ai_knockback(
	LfEnemyAi    *self,
	gfloat        speed,
	const gfloat *direction
);

/**
 * lf_enemy_ai_get_knockback:
 * @self: an #LfEnemyAi
 *
 * Returns: the remaining knock-back speed in metres per second
 */
gfloat
lf_enemy_ai_get_knockback(LfEnemyAi *self);

/**
 * lf_enemy_ai_apply_hit_knockback:
 * @self: the AI of the enemy that was hit
 * @attacker: (nullable): who hit it
 * @damage: damage of the hit
 * @direction: (array fixed-size=3): direction of the blow
 *
 * DFU WeaponManager / EnemyAttack knock-back formula: a hit of @damage
 * against the enemy's classic weight (MONSTER weight, or 240 / 350 for
 * female / male humanoids, plus four times its items' weight) pushes
 * it at least 15 classic units per second, unless it is still being
 * pushed.  Monsters of weight 0 are only pushed by humanoid attackers.
 *
 * Returns: the knock-back speed given, 0 for none
 */
gfloat
lf_enemy_ai_apply_hit_knockback(
	LfEnemyAi    *self,
	LfEntity     *attacker,
	gint          damage,
	const gfloat *direction
);

/**
 * lf_enemy_ai_play_pain_voice:
 * @self: the AI of a humanoid enemy that was hurt
 * @heavy: the hit took a quarter of its health or more
 *
 * M7 (enemy AI lane request 6): the hurt humanoid's voice (DFU
 * EnemySounds.PlayCombatVoice), for the player's hits; nothing when
 * `enhancements.combat-voices` is off, for monsters and the dead.
 *
 * Returns: %TRUE when a voice was asked for
 */
gboolean
lf_enemy_ai_play_pain_voice(
	LfEnemyAi *self,
	gboolean   heavy
);

/**
 * lf_enemy_ai_is_target_in_sight:
 * @self: an #LfEnemyAi
 *
 * Returns: %TRUE when the last update saw the target
 */
gboolean
lf_enemy_ai_is_target_in_sight(LfEnemyAi *self);

/**
 * lf_enemy_ai_is_target_detected:
 * @self: an #LfEnemyAi
 *
 * Returns: %TRUE when the last update saw, heard or (stealth check)
 *   sensed the target
 */
gboolean
lf_enemy_ai_is_target_detected(LfEnemyAi *self);

/**
 * lf_enemy_ai_get_last_known_position:
 * @self: an #LfEnemyAi
 * @out: (out caller-allocates) (array fixed-size=3): feet position
 *
 * Returns: %TRUE when the enemy knows where its target was
 */
gboolean
lf_enemy_ai_get_last_known_position(
	LfEnemyAi *self,
	gfloat    *out
);

/**
 * lf_enemy_ai_set_spawn_distance_type:
 * @self: an #LfEnemyAi
 * @type: the classic spawn distance type 0 .. 6 (the RDB marker's sound
 *   index byte; DFU `ClassicSpawnDistanceType`)
 *
 * Inside dungeons and buildings an enemy only looks for targets and
 * makes stealth checks while the player is within the classic spawn
 * box of its type (DFU `WouldBeSpawnedInClassic`); out-of-range types
 * become 0.
 */
void
lf_enemy_ai_set_spawn_distance_type(
	LfEnemyAi *self,
	guint      type
);

/**
 * lf_enemy_ai_get_spawn_distance_type:
 * @self: an #LfEnemyAi
 *
 * Returns: the classic spawn distance type
 */
guint
lf_enemy_ai_get_spawn_distance_type(LfEnemyAi *self);

/**
 * lf_enemy_ai_set_water_level:
 * @self: an #LfEnemyAi
 * @level: engine Y of the water surface, %LF_ENEMY_AI_NO_WATER for none
 *
 * The water an aquatic enemy swims in (DFU `blockWaterLevel`).  Without
 * one the AI looks for a water triangle (%LF_COLLISION_TAG_WATER)
 * straight above the enemy.  Aquatic enemies never move above the
 * surface and do not rise within 2.5 m of it (DFU WaterMove); without
 * any water they do not move at all.
 */
void
lf_enemy_ai_set_water_level(
	LfEnemyAi *self,
	gfloat     level
);

/**
 * lf_enemy_ai_get_water_level:
 * @self: an #LfEnemyAi
 *
 * Returns: the water surface in use, %LF_ENEMY_AI_NO_WATER for none
 */
gfloat
lf_enemy_ai_get_water_level(LfEnemyAi *self);

/**
 * lf_enemy_ai_get_path_length:
 * @self: an #LfEnemyAi
 *
 * Returns: the number of walk-grid waypoints still ahead (0 when the
 *   enemy is not following a path)
 */
guint
lf_enemy_ai_get_path_length(LfEnemyAi *self);

/**
 * lf_enemy_ai_get_waypoint:
 * @self: an #LfEnemyAi
 * @index: below lf_enemy_ai_get_path_length(); 0 is the next one
 * @out: (out caller-allocates) (array fixed-size=3): the waypoint
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_enemy_ai_get_waypoint(
	LfEnemyAi *self,
	guint      index,
	gfloat    *out
);

/**
 * lf_enemy_ai_get_paths_found:
 * @self: an #LfEnemyAi
 *
 * Returns: how many walk-grid paths the enemy has found so far
 */
guint
lf_enemy_ai_get_paths_found(LfEnemyAi *self);

/**
 * lf_enemy_ai_is_dormant:
 * @self: an #LfEnemyAi
 *
 * Returns: %TRUE when the enemy thinks at the reduced dormant rate
 */
gboolean
lf_enemy_ai_is_dormant(LfEnemyAi *self);

/**
 * lf_enemy_ai_get_arrow_count:
 * @self: an #LfEnemyAi
 *
 * Returns: the enemy's arrows in flight
 */
guint
lf_enemy_ai_get_arrow_count(LfEnemyAi *self);

/**
 * lf_enemy_ai_get_arrow_position:
 * @self: an #LfEnemyAi
 * @index: below lf_enemy_ai_get_arrow_count()
 * @out: (out caller-allocates) (array fixed-size=3): its position
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_enemy_ai_get_arrow_position(
	LfEnemyAi *self,
	guint      index,
	gfloat    *out
);

/**
 * lf_enemy_ai_is_bashing:
 * @self: an #LfEnemyAi
 *
 * Returns: %TRUE while the enemy bashes a locked door (enhanced AI)
 */
gboolean
lf_enemy_ai_is_bashing(LfEnemyAi *self);

/**
 * lf_enemy_ai_get_language_skill:
 * @mobile_id: an enemy's mobile id
 *
 * DFU FormulaHelper.GetEnemyEntityLanguageSkill: the language that may
 * pacify the enemy (Orcish for orcs, Etiquette or Streetwise for
 * humanoids by class, ...), %LF_SKILL_NONE for none.
 *
 * Returns: an #LfSkill
 */
LfSkill
lf_enemy_ai_get_language_skill(gint mobile_id);

/**
 * lf_enemy_ai_get_definition_language:
 * @definition: (nullable): an enemy definition
 *
 * The language of a definition: its own (an enemy pack's `Language`
 * column, @definition->has_language), else
 * lf_enemy_ai_get_language_skill() of its mobile id.
 *
 * Returns: an #LfSkill, %LF_SKILL_NONE for %NULL
 */
LfSkill
lf_enemy_ai_get_definition_language(const LfMobileEnemy *definition);

/* --- M12 (U12.2): tactics, telegraphs, poise --- */

/**
 * lf_enemy_ai_get_tactic:
 * @self: an #LfEnemyAi
 *
 * What the tactics layer (`ai.tactics`) has the enemy do; staggered
 * enemies report %LF_ENEMY_TACTIC_STAGGERED with or without it.
 *
 * Returns: an #LfEnemyTactic, %LF_ENEMY_TACTIC_NONE for the classic motor
 */
LfEnemyTactic
lf_enemy_ai_get_tactic(LfEnemyAi *self);

/**
 * lf_enemy_ai_has_strike_token:
 * @self: an #LfEnemyAi
 *
 * Returns: %TRUE while the enemy holds one of its target's melee (or
 *   ranged) strike tokens
 */
gboolean
lf_enemy_ai_has_strike_token(LfEnemyAi *self);

/**
 * lf_enemy_ai_is_winding_up:
 * @self: an #LfEnemyAi
 *
 * Returns: %TRUE during a telegraphed wind-up (`combat.telegraphs`)
 */
gboolean
lf_enemy_ai_is_winding_up(LfEnemyAi *self);

/**
 * lf_enemy_ai_get_windup_remaining:
 * @self: an #LfEnemyAi
 *
 * Returns: seconds until the wound-up blow is swung, 0 when none
 */
gfloat
lf_enemy_ai_get_windup_remaining(LfEnemyAi *self);

/**
 * lf_enemy_ai_is_staggered:
 * @self: an #LfEnemyAi
 *
 * Returns: %TRUE when the last update found the enemy staggered
 *   (#LfPoise)
 */
gboolean
lf_enemy_ai_is_staggered(LfEnemyAi *self);

/**
 * lf_enemy_ai_get_cover:
 * @self: an #LfEnemyAi
 * @out_cover: (out caller-allocates) (array fixed-size=3) (optional):
 *   where it hides between shots
 * @out_peek: (out caller-allocates) (array fixed-size=3) (optional):
 *   where it steps out to shoot
 *
 * Returns: %TRUE when the tactics layer found cover for this shooter
 */
gboolean
lf_enemy_ai_get_cover(
	LfEnemyAi *self,
	gfloat    *out_cover,
	gfloat    *out_peek
);

/**
 * lf_enemy_ai_find_cover:
 * @self: an #LfEnemyAi
 * @manager: its entity manager (collision world, options)
 * @threat_eye: (array fixed-size=3): the eye to hide from
 * @out_cover: (out caller-allocates) (array fixed-size=3): the cover
 * @out_peek: (out caller-allocates) (array fixed-size=3): its peek point
 *
 * The search the tactics layer runs for shooters and casters: points
 * on rings of 1.5, 3 and 4.5 m around the enemy that it can walk to,
 * where the collision world (pillars, door frames, walls) or, with
 * `ai.prop-cover`, a large prop hides its eye from @threat_eye, and
 * with a peek point a metre aside that sees @threat_eye; the nearest
 * ring wins, points closer to the threat than the bow's band last.
 *
 * Returns: %TRUE when cover was found
 */
gboolean
lf_enemy_ai_find_cover(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gfloat    *threat_eye,
	gfloat          *out_cover,
	gfloat          *out_peek
);
/* --- M17 (U17.2): driven by a bot brain --- */

/**
 * lf_enemy_ai_set_commanded:
 * @self: an #LfEnemyAi
 * @commanded: %TRUE when a brain (#LfBodyActor) drives the enemy
 *
 * A commanded enemy keeps its senses, motor and attacks, but never
 * picks a target by itself (the brain sets it with
 * lf_enemy_ai_set_target()), walks to the point of
 * lf_enemy_ai_command_move() instead of fighting while one is set, and,
 * as a player ally, ignores blows from its own side.  See
 * docs/bots/bots.org.
 */
void
lf_enemy_ai_set_commanded(
	LfEnemyAi *self,
	gboolean   commanded
);

/**
 * lf_enemy_ai_is_commanded:
 * @self: an #LfEnemyAi
 *
 * Returns: %TRUE when lf_enemy_ai_set_commanded() handed it to a brain
 */
gboolean
lf_enemy_ai_is_commanded(LfEnemyAi *self);

/**
 * lf_enemy_ai_command_move:
 * @self: an #LfEnemyAi
 * @point: (array fixed-size=3) (nullable): where to walk, %NULL (or a
 *   non-finite point) to stop walking and fight again
 * @tolerance: metres (flat) within which the point counts as reached
 * @run: run instead of walking
 *
 * Only a commanded enemy walks: straight when the way is clear, along
 * the walk grid otherwise, with the pursuit's obstacle checks and
 * detours.
 */
void
lf_enemy_ai_command_move(
	LfEnemyAi    *self,
	const gfloat *point,
	gfloat        tolerance,
	gboolean      run
);

/**
 * lf_enemy_ai_get_command_point:
 * @self: an #LfEnemyAi
 * @out_point: (out caller-allocates) (array fixed-size=3) (optional):
 *   the point
 *
 * Returns: %TRUE while a commanded walk is set
 */
gboolean
lf_enemy_ai_get_command_point(
	LfEnemyAi *self,
	gfloat    *out_point
);

/**
 * lf_enemy_ai_set_aim_error:
 * @self: an #LfEnemyAi
 * @degrees: 0 .. 90
 *
 * A commanded enemy's aim error (a bot's difficulty): each melee hit
 * the attack roll grants misses with the chance @degrees / 90.  Without
 * lf_enemy_ai_set_commanded() it has no effect.
 */
void
lf_enemy_ai_set_aim_error(
	LfEnemyAi *self,
	gfloat     degrees
);

/**
 * lf_enemy_ai_get_aim_error:
 * @self: an #LfEnemyAi
 *
 * Returns: the aim error in degrees
 */
gfloat
lf_enemy_ai_get_aim_error(LfEnemyAi *self);

/**
 * lf_enemy_ai_is_climbing:
 * @self: an #LfEnemyAi
 *
 * The gaps unit (G2): with `ai.climb-ladders` (and `ai.navigation`
 * navmesh) a walker whose path takes a ladder climbs it.
 *
 * Returns: %TRUE while the enemy is on a ladder
 */
gboolean
lf_enemy_ai_is_climbing(LfEnemyAi *self);

/**
 * lf_enemy_ai_get_climb_count:
 * @self: an #LfEnemyAi
 *
 * Returns: how many ladders the enemy climbed (up or down) so far
 */
guint
lf_enemy_ai_get_climb_count(LfEnemyAi *self);

G_END_DECLS

#endif /* LF_ENEMY_AI_H */

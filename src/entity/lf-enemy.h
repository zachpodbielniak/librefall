/*
 * lf-enemy.h - a monster or humanoid enemy
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.3 (entities).  Ports Daggerfall
 * Unity's EnemyEntity setup (MIT): health from the definition or the
 * class formula, level scaling of humanoids, skills, armor.  See
 * docs/entity/enemies.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ENEMY_H
#define LF_ENEMY_H

#include <glib-object.h>

#include "lf-types.h"
#include "entity/lf-entity.h"
#include "entity/lf-enemy-catalog.h"
#include "foes/lf-foe-rank.h"

G_BEGIN_DECLS

#define LF_TYPE_ENEMY (lf_enemy_get_type())

G_DECLARE_FINAL_TYPE(LfEnemy, lf_enemy, LF, ENEMY, LfEntity)

/**
 * LfEnemy:
 *
 * An enemy #LfEntity (kind %LF_ENTITY_KIND_MONSTER or
 * %LF_ENTITY_KIND_CLASS) built from an #LfMobileEnemy definition.  It
 * owns its #LfEnemyAi (senses, motor, attacks) and its
 * #LfMobileBillboard (animation state).  After death it stays in the
 * #LfEntityManager as a corpse: the billboard shows the corpse texture
 * and #LfLootSystem holds its loot container.
 */

/**
 * lf_enemy_new:
 * @catalog: the enemy definitions
 * @mobile_id: which enemy
 * @gender: a gender; unspecified picks one for humanoids
 * @player_level: the player's level (humanoids scale with it, as DFU's
 *   `EnemyEntity.SetEnemyCareer`)
 * @random: the random source (health, gender, level variance)
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the enemy, or %NULL with
 *   %LF_ERROR_NOT_FOUND for an unknown mobile id
 */
LfEnemy *
lf_enemy_new(
	LfEnemyCatalog  *catalog,
	gint             mobile_id,
	LfMobileGender   gender,
	gint             player_level,
	LfRandom        *random,
	GError         **error
);

/**
 * lf_enemy_get_mobile_id:
 * @self: an #LfEnemy
 *
 * Returns: the mobile id
 */
gint
lf_enemy_get_mobile_id(LfEnemy *self);

/**
 * lf_enemy_get_definition:
 * @self: an #LfEnemy
 *
 * Returns: (transfer none): its definition
 */
const LfMobileEnemy *
lf_enemy_get_definition(LfEnemy *self);

/**
 * lf_enemy_get_ai:
 * @self: an #LfEnemy
 *
 * Returns: (transfer none): its AI
 */
LfEnemyAi *
lf_enemy_get_ai(LfEnemy *self);

/**
 * lf_enemy_get_billboard:
 * @self: an #LfEnemy
 *
 * Returns: (transfer none): its animation state
 */
LfMobileBillboard *
lf_enemy_get_billboard(LfEnemy *self);

/**
 * lf_enemy_set_drawn:
 * @self: an #LfEnemy
 * @drawn: %FALSE to keep its billboard out of the entity manager's drawing
 *
 * An enemy that stands for something drawn another way (M19: a PvP
 * rival's puppet, whose player the online feature draws as an M16 peer
 * body) stays a target and a body, but is not drawn.  Enemies are drawn
 * by default.
 */
void
lf_enemy_set_drawn(
	LfEnemy  *self,
	gboolean  drawn
);

/**
 * lf_enemy_is_drawn:
 * @self: an #LfEnemy
 *
 * Returns: %FALSE when lf_enemy_set_drawn() took it out of the drawing
 */
gboolean
lf_enemy_is_drawn(LfEnemy *self);

/**
 * lf_enemy_is_hostile:
 * @self: an #LfEnemy
 *
 * Returns: %TRUE when it attacks the player on sight
 */
gboolean
lf_enemy_is_hostile(LfEnemy *self);

/**
 * lf_enemy_set_hostile:
 * @self: an #LfEnemy
 * @hostile: hostility (a passive enemy turns hostile when hit)
 */
void
lf_enemy_set_hostile(
	LfEnemy  *self,
	gboolean  hostile
);

/**
 * lf_enemy_is_defender:
 * @self: an #LfEnemy
 *
 * A town watch defender (#LfTownWatch, ai.town-watch): a city watch
 * guard friendly to the player who fights the monsters in town.
 *
 * Returns: %TRUE for a defender
 */
gboolean
lf_enemy_is_defender(LfEnemy *self);

/**
 * lf_enemy_set_defender:
 * @self: an #LfEnemy
 * @defender: whether it defends the town (saved with the enemy)
 */
void
lf_enemy_set_defender(
	LfEnemy  *self,
	gboolean  defender
);

/**
 * lf_enemy_is_burnt:
 * @self: an #LfEnemy
 *
 * A corpse burnt down for good: the body of an enemy whose corpse gets
 * back up (#LfMobileEnemy respawn_seconds, an enemy pack's corpse
 * prefab) struck by a spell while it waited turned to ash and stays
 * down (foes.expansion, docs/entity/enemy-expansion.org).
 *
 * Returns: %TRUE when burnt
 */
gboolean
lf_enemy_is_burnt(LfEnemy *self);

/**
 * lf_enemy_set_burnt:
 * @self: an #LfEnemy
 * @burnt: whether its corpse is burnt down (saved with the enemy)
 */
void
lf_enemy_set_burnt(
	LfEnemy  *self,
	gboolean  burnt
);

/**
 * lf_enemy_get_respawn_left:
 * @self: an #LfEnemy
 *
 * The seconds of play before the corpse of an enemy whose corpse gets
 * back up rises as a new enemy (foes.expansion), saved with the enemy.
 *
 * Returns: the seconds left, or -1 when it is not waiting
 */
gdouble
lf_enemy_get_respawn_left(LfEnemy *self);

/**
 * lf_enemy_set_respawn_left:
 * @self: an #LfEnemy
 * @seconds: the seconds left, or a negative value for none
 */
void
lf_enemy_set_respawn_left(
	LfEnemy *self,
	gdouble  seconds
);

/**
 * lf_enemy_is_quest_foe:
 * @self: an #LfEnemy
 *
 * A foe a quest spawned (G9): the player's business, never the town
 * watch's (lf_enemy_is_watch_foe() is %FALSE for it).  Set by the quest
 * world when it spawns one and by the town watch as it meets one; not
 * saved (the quest world's own record says it again after a load).
 *
 * Returns: %TRUE for a quest's foe
 */
gboolean
lf_enemy_is_quest_foe(LfEnemy *self);

/**
 * lf_enemy_set_quest_foe:
 * @self: an #LfEnemy
 * @quest_foe: whether a quest spawned it
 */
void
lf_enemy_set_quest_foe(
	LfEnemy  *self,
	gboolean  quest_foe
);

/**
 * lf_enemy_is_watch_foe:
 * @self: an #LfEnemy
 * @other: another #LfEnemy
 *
 * The town watch's rule, both ways: one of the two is a defender and
 * the other a living hostile monster (neither of the city watch's team
 * nor of the player's allies).  The enemy AI lets such pairs target
 * each other whatever enhancements.enemy-infighting says.
 *
 * Returns: %TRUE when they fight
 */
gboolean
lf_enemy_is_watch_foe(
	LfEnemy *self,
	LfEnemy *other
);

/**
 * lf_enemy_get_corpse:
 * @self: an #LfEnemy
 *
 * Returns: (transfer none) (nullable): its loot container once dead
 */
LfContainer *
lf_enemy_get_corpse(LfEnemy *self);

/**
 * lf_enemy_set_corpse:
 * @self: an #LfEnemy
 * @corpse: (nullable): the loot container (#LfLootSystem sets it)
 */
void
lf_enemy_set_corpse(
	LfEnemy     *self,
	LfContainer *corpse
);

/* --- M11 (U11.2): elite and champion foes, Meaner Monsters --- */

/**
 * lf_enemy_get_rank:
 * @self: an #LfEnemy
 *
 * Returns: what it stands as (%LF_FOE_RANK_PLAIN for Daggerfall's foes)
 */
LfFoeRank
lf_enemy_get_rank(LfEnemy *self);

/**
 * lf_enemy_get_affixes:
 * @self: an #LfEnemy
 *
 * Returns: a champion's powers (`1 << #LfFoeAffix` each; 0 otherwise)
 */
guint
lf_enemy_get_affixes(LfEnemy *self);

/**
 * lf_enemy_has_affix:
 * @self: an #LfEnemy
 * @affix: a power
 *
 * Returns: %TRUE when it is a champion with @affix
 */
gboolean
lf_enemy_has_affix(
	LfEnemy    *self,
	LfFoeAffix  affix
);

/**
 * lf_enemy_get_damage_scale:
 * @self: an #LfEnemy
 *
 * Returns: the factor on the damage it deals (1 for a plain foe);
 *   #LfFoes applies it on the %LF_HOOK_DAMAGE hook
 */
gdouble
lf_enemy_get_damage_scale(LfEnemy *self);

/**
 * lf_enemy_get_kind_name:
 * @self: an #LfEnemy
 *
 * Returns: (transfer none): the name of its kind from the user's data
 *   ("Orc Warlord"), which a special foe's own name ("Grawl the Cruel")
 *   replaces as its entity name
 */
const gchar *
lf_enemy_get_kind_name(LfEnemy *self);

/**
 * lf_enemy_set_rank:
 * @self: an #LfEnemy
 * @rank: the rank
 * @affixes: a champion's powers (ignored for other ranks)
 * @damage_scale: the factor on its damage (clamped to 0.01 .. 100)
 *
 * Stores the rank fields only (saved in the entity record's "foe"
 * dictionary); lf_foes_promote() also scales health, names and draws
 * the foe.
 */
void
lf_enemy_set_rank(
	LfEnemy   *self,
	LfFoeRank  rank,
	guint      affixes,
	gdouble    damage_scale
);

/**
 * lf_enemy_is_meaner:
 * @self: an #LfEnemy
 *
 * Returns: %TRUE when Meaner Monsters' row was applied to it
 */
gboolean
lf_enemy_is_meaner(LfEnemy *self);

/**
 * lf_enemy_apply_meaner_monsters:
 * @self: an #LfEnemy
 * @random: the stream for the new health roll
 *
 * lf_foe_meaner_monsters_apply() on the enemy's own definition, then
 * its level, a health roll in the new range (full health) and its armour
 * from the edited definition, and the mod's sprite scale.  Once per
 * enemy; humanoids and unlisted monsters are left alone.
 *
 * Returns: %TRUE when the row was applied
 */
gboolean
lf_enemy_apply_meaner_monsters(
	LfEnemy  *self,
	LfRandom *random
);

/**
 * lf_enemy_get_summoner:
 * @self: an #LfEnemy
 *
 * Returns: the load id of the champion that called it, 0 for none
 */
guint64
lf_enemy_get_summoner(LfEnemy *self);

/**
 * lf_enemy_set_summoner:
 * @self: an #LfEnemy
 * @load_id: the summoning champion's load id (0: none)
 *
 * A summoned minion is never promoted and leaves no loot.
 */
void
lf_enemy_set_summoner(
	LfEnemy *self,
	guint64  load_id
);

/**
 * LF_ENEMY_CLOCK_SHIELD:
 *
 * Slot of a champion's shield clock in lf_enemy_get_power_clock().
 */
#define LF_ENEMY_CLOCK_SHIELD (0)

/**
 * LF_ENEMY_CLOCK_SHIELD_UP:
 *
 * Slot holding 1.0 while the shield is raised, 0.0 otherwise.
 */
#define LF_ENEMY_CLOCK_SHIELD_UP (1)

/**
 * LF_ENEMY_CLOCK_AURA:
 *
 * Slot of the fire aura's clock.
 */
#define LF_ENEMY_CLOCK_AURA (2)

/**
 * LF_ENEMY_CLOCK_SUMMON:
 *
 * Slot of the summoner's clock.
 */
#define LF_ENEMY_CLOCK_SUMMON (3)

/**
 * LF_ENEMY_CLOCK_TELEPORT:
 *
 * Slot of the teleporter's clock.
 */
#define LF_ENEMY_CLOCK_TELEPORT (4)

/**
 * LF_ENEMY_CLOCK_SUMMONED:
 *
 * Slot counting the minions called so far (for their spread).
 */
#define LF_ENEMY_CLOCK_SUMMONED (5)

/**
 * LF_ENEMY_CLOCK_COUNT:
 *
 * Number of power clock slots (saved with the foe, entities section 5).
 */
#define LF_ENEMY_CLOCK_COUNT (6)

/**
 * lf_enemy_get_power_clock:
 * @self: an #LfEnemy
 * @slot: one of the %LF_ENEMY_CLOCK_SHIELD family
 *
 * A champion's power clocks live on the enemy so a save keeps its
 * cycles (entities section 5).
 *
 * Returns: the clock's value, 0.0 for a slot out of range
 */
gdouble
lf_enemy_get_power_clock(
	LfEnemy *self,
	guint    slot
);

/**
 * lf_enemy_set_power_clock:
 * @self: an #LfEnemy
 * @slot: one of the %LF_ENEMY_CLOCK_SHIELD family
 * @value: the new value (finite, not negative)
 *
 * Sets a power clock; marks the clocks as started.
 */
void
lf_enemy_set_power_clock(
	LfEnemy *self,
	guint    slot,
	gdouble  value
);

/**
 * lf_enemy_get_powers_started:
 * @self: an #LfEnemy
 *
 * Returns: %TRUE once the power clocks were seeded (a fresh champion's
 *   first summon comes a third of the way into a fight)
 */
gboolean
lf_enemy_get_powers_started(LfEnemy *self);

G_END_DECLS

#endif /* LF_ENEMY_H */

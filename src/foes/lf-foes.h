/*
 * lf-foes.h - a session's elite and champion foes, Meaner Monsters
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.2 (docs/entity/foes.org).  #LfFoes promotes a session's
 * fresh spawns to elites and champions (foes.elites, foes.champions),
 * names them, scales their health and damage, draws their glow, adds
 * their extra loot and gives their bodies the boss source of gear tiers,
 * runs the champions' powers, caps an ordinary foe's tiers
 * (foes.plain-loot-cap) and applies Meaner Monsters (foes.meaner-monsters).
 * What a foe stands as is saved with the foe (the entity record's "foe"
 * dictionary, entities section version 3).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FOES_H
#define LF_FOES_H

#include <glib-object.h>

#include "lf-types.h"
#include "foes/lf-foe-rank.h"
#include "items/lf-item-tier.h"
#include "entity/lf-enemy.h"

G_BEGIN_DECLS

/**
 * LF_FOES_HOOK_OWNER:
 * The owner tag of the hook handlers #LfFoes connects.
 */
#define LF_FOES_HOOK_OWNER "foes"

/**
 * LF_FOES_ENGAGE_RANGE:
 * Metres within which a hostile champion counts as fighting the player
 * (its shield, summons and blinks only run then).
 */
#define LF_FOES_ENGAGE_RANGE (20.0f)

/**
 * LF_FOES_SHIELD_CYCLE:
 * Seconds of fighting per shield cycle of a shielding champion.
 */
#define LF_FOES_SHIELD_CYCLE (12.0)

/**
 * LF_FOES_SHIELD_SECONDS:
 * Seconds at the start of each cycle the shield is up.
 */
#define LF_FOES_SHIELD_SECONDS (4.0)

/**
 * LF_FOES_SHIELD_TAKEN:
 * The share of a hit that reaches a shielded champion.
 */
#define LF_FOES_SHIELD_TAKEN (0.25)

/**
 * LF_FOES_AURA_RANGE:
 * Metres of a fire aura.
 */
#define LF_FOES_AURA_RANGE (3.0f)

/**
 * LF_FOES_AURA_SECONDS:
 * Seconds between two burns of a fire aura.
 */
#define LF_FOES_AURA_SECONDS (1.0)

/**
 * LF_FOES_SUMMON_SECONDS:
 * Seconds of fighting between two summons (the first comes after a
 * third of it).
 */
#define LF_FOES_SUMMON_SECONDS (10.0)

/**
 * LF_FOES_SUMMON_MAX:
 * Minions of one summoner alive at a time.
 */
#define LF_FOES_SUMMON_MAX (2)

/**
 * LF_FOES_TELEPORT_SECONDS:
 * Seconds of fighting between two blinks of a teleporter.
 */
#define LF_FOES_TELEPORT_SECONDS (6.0)

/**
 * LF_FOES_TELEPORT_MIN_DISTANCE:
 * A teleporter blinks only when the player is farther than this.
 */
#define LF_FOES_TELEPORT_MIN_DISTANCE (4.0f)

/**
 * LF_FOES_TELEPORT_LANDING:
 * Metres from the player a blink lands.
 */
#define LF_FOES_TELEPORT_LANDING (2.0f)

/**
 * LF_FOES_TELEPORT_STEP_UP:
 *
 * How far above the player's feet the blink's ground probe starts, metres.
 */
#define LF_FOES_TELEPORT_STEP_UP (1.0f)

/**
 * LF_FOES_TELEPORT_DROP:
 *
 * How far below the landing's start the probe still finds ground, metres;
 * a landing over a deeper drop is drawn in towards the player.
 */
#define LF_FOES_TELEPORT_DROP (4.0f)

/**
 * LF_FOES_TELEPORT_RETRY_SECONDS:
 *
 * How soon a teleporter tries again after a blink that found no ground
 * to land on (the player in the air, swimming, or ground nowhere near).
 */
#define LF_FOES_TELEPORT_RETRY_SECONDS (1.0)

/**
 * LF_FOES_ELITE_DUNGEON_ELITE:
 *
 * Per mille of a marked dungeon's eligible spawns promoted to an elite
 * (the Elite Dungeons option, %LF_SPACE_DUNGEON only).
 */
#define LF_FOES_ELITE_DUNGEON_ELITE (500)

/**
 * LF_FOES_ELITE_DUNGEON_CHAMPION:
 *
 * Per mille of a marked dungeon's eligible spawns promoted to a champion
 * (drawn first).
 */
#define LF_FOES_ELITE_DUNGEON_CHAMPION (200)

/**
 * LF_FOES_SWIFT_SPEED:
 * Speed a swift champion gains (its live Speed is capped at 100).
 */
#define LF_FOES_SWIFT_SPEED (30)

#define LF_TYPE_FOES (lf_foes_get_type())
G_DECLARE_FINAL_TYPE(LfFoes, lf_foes, LF, FOES, GObject)

/**
 * LfFoes:
 *
 * A session's special foes (object data of the session, made once by
 * lf_foes_attach()).  Signals:
 *
 * - #LfFoes::promoted (#LfEnemy) after a foe became an elite or a
 *   champion;
 * - #LfFoes::power (#LfEnemy, #LfFoeAffix as int) when a champion's
 *   power acted (its shield rose, it burnt the player, summoned or
 *   blinked).
 */

/**
 * LfFoes::promoted:
 * @self: the foes
 * @enemy: the promoted foe
 */

/**
 * LfFoes::power:
 * @self: the foes
 * @enemy: the champion
 * @affix: the #LfFoeAffix that acted
 */

/**
 * lf_foes_attach:
 * @session: an #LfSession
 *
 * The session's foes: promotes fresh spawns on %LF_HOOK_ENTITY_SPAWNED
 * (restored foes keep what they were and get their look back), scales
 * special foes' damage and a raised shield on %LF_HOOK_DAMAGE, adds the
 * extra loot of special bodies and caps plain ones on
 * %LF_HOOK_LOOT_GENERATED and %LF_HOOK_LOOT_TIER, and runs the
 * champions' powers every %LF_HOOK_POST_UPDATE.
 *
 * Returns: (transfer none): the foes
 */
LfFoes *
lf_foes_attach(LfSession *session);

/**
 * lf_foes_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's foes
 */
LfFoes *
lf_foes_get_for_session(LfSession *session);

/**
 * lf_foes_get_session:
 * @self: an #LfFoes
 *
 * Returns: (transfer none) (nullable): its session
 */
LfSession *
lf_foes_get_session(LfFoes *self);

/**
 * lf_foes_roll_rank:
 * @self: an #LfFoes
 * @enemy: a fresh foe
 * @random: the stream to draw from
 * @out_affixes: (out) (optional): a champion's powers
 *
 * lf_foe_roll_rank() with the options (foes.elites, foes.champions,
 * their chances and foes.min-level) for an eligible foe: hostile, not
 * the city watch, not summoned, not already special.  An ineligible foe
 * makes no draw.
 *
 * Returns: the rank drawn
 */
LfFoeRank
lf_foes_roll_rank(
	LfFoes   *self,
	LfEnemy  *enemy,
	LfRandom *random,
	guint    *out_affixes
);

/**
 * lf_foes_promote:
 * @self: an #LfFoes
 * @enemy: a plain foe
 * @rank: %LF_FOE_RANK_ELITE or %LF_FOE_RANK_CHAMPION
 * @affixes: a champion's powers (0 draws its powers for its level)
 *
 * Makes @enemy special: %LF_HOOK_ENEMY_PROMOTED (a handler may change
 * the rank, "plain" cancelling, the name and the powers), then its name
 * ("Given the Epithet", lf_foe_make_name() seeded by
 * lf_foe_name_seed()), its health (foes.elite-health or
 * foes.champion-health, full), its damage scale, a swift champion's
 * Speed, its glow (foes.glow) and #LfFoes::promoted.
 *
 * Returns: %TRUE when it became special
 */
gboolean
lf_foes_promote(
	LfFoes    *self,
	LfEnemy   *enemy,
	LfFoeRank  rank,
	guint      affixes
);

/**
 * lf_foes_apply_look:
 * @self: an #LfFoes
 * @enemy: an enemy
 *
 * Its sprite's size and glow for its rank (an elite gold, a champion
 * its first power's colour, a raised shield blue; nothing with
 * foes.glow off), times Meaner Monsters' scale (foes.meaner-sizes).
 */
void
lf_foes_apply_look(
	LfFoes  *self,
	LfEnemy *enemy
);

/**
 * lf_foes_update:
 * @self: an #LfFoes
 * @delta: seconds passed
 *
 * The champions' powers of the active space (attached: every
 * post-update): the shield's cycle, the fire aura's burns, the
 * summoner's minions and the teleporter's blinks.
 */
void
lf_foes_update(
	LfFoes  *self,
	gdouble  delta
);

/**
 * lf_foes_is_shield_up:
 * @self: an #LfFoes
 * @enemy: an enemy
 *
 * Returns: %TRUE while a shielding champion's ward is up
 */
gboolean
lf_foes_is_shield_up(
	LfFoes  *self,
	LfEnemy *enemy
);

/**
 * lf_foes_count_summons:
 * @self: an #LfFoes
 * @enemy: a champion
 *
 * Returns: its minions alive in the active space
 */
guint
lf_foes_count_summons(
	LfFoes  *self,
	LfEnemy *enemy
);

/**
 * lf_foes_is_elite_dungeon:
 * @self: an #LfFoes
 * @map_x: the dungeon's world map pixel X
 * @map_y: the dungeon's world map pixel Y
 *
 * Elite Dungeons (option %foes-elite-dungeons): whether the dungeon at a
 * map pixel is one of the marked ones, a stable draw per dungeon and
 * game seed against %foes-elite-dungeon-chance (per mille).  In a marked
 * dungeon the spawns are promoted by lf_foes_roll_rank() at
 * %LF_FOES_ELITE_DUNGEON_ELITE and %LF_FOES_ELITE_DUNGEON_CHAMPION per
 * mille.
 *
 * Returns: %TRUE when the dungeon is marked
 */
gboolean
lf_foes_is_elite_dungeon(
	LfFoes *self,
	gint    map_x,
	gint    map_y
);

/**
 * lf_foes_get_plain_loot_cap:
 * @self: an #LfFoes
 *
 * Returns: the best tier a plain foe's body holds (foes.plain-loot-cap;
 *   %LF_ITEM_TIER_NONE: no cap)
 */
LfItemTier
lf_foes_get_plain_loot_cap(LfFoes *self);

/**
 * lf_foes_count_special:
 * @self: an #LfFoes
 * @rank: %LF_FOE_RANK_ELITE, %LF_FOE_RANK_CHAMPION, or
 *   %LF_FOE_RANK_PLAIN for both
 *
 * Returns: living special foes of @rank in the active space
 */
guint
lf_foes_count_special(
	LfFoes    *self,
	LfFoeRank  rank
);

/**
 * lf_foes_describe:
 * @enemy: an enemy
 *
 * The target frame's badge line: "Elite Orc Warlord", "Champion Orc:
 * Swift, Fire aura"; %NULL for a plain foe.
 *
 * Returns: (transfer full) (nullable): the line
 */
gchar *
lf_foes_describe(LfEnemy *enemy);

G_END_DECLS

#endif /* LF_FOES_H */

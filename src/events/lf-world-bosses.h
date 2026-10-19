/*
 * lf-world-bosses.h - rare named bosses in each region on a timer
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.4 (docs/events/world-bosses.org).  With
 * world-bosses.enabled each region the player visits keeps one world
 * boss: when its timer is up it stirs at a wilderness site a few map
 * pixels from one of the region's towns (announced, marked on the travel
 * map), stands up when the player comes near, and fights in three
 * phases: a champion foe (#LfFoes) with a unique name, much more health
 * and harder blows, calling adds and hitting harder as its health falls
 * below two thirds and one third.  Its body holds tiered loot and, on
 * the region's first kill and then at world-bosses.signature-chance, its
 * signature legendary.  Once it falls the region's next boss stirs after
 * world-bosses.interval-hours.  Bosses scale to the player's level and
 * to a party size (world-bosses.party-size: 1 offline); the first party
 * to hurt a boss tags it and is credited with the kill (offline the
 * player's "solo"), the API the M19 raid form builds on.  Saved as
 * section %LF_WORLD_BOSSES_SAVE_SECTION (version 2: M19 added the weekly
 * lockouts and the mounts won).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WORLD_BOSSES_H
#define LF_WORLD_BOSSES_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_WORLD_BOSSES_SAVE_SECTION:
 *
 * The save section of the world bosses (version 2): every region's
 * boss, its timer, site, name, phase, tag and kills.
 */
#define LF_WORLD_BOSSES_SAVE_SECTION "world-bosses"

/**
 * LF_WORLD_BOSSES_HOOK_OWNER:
 *
 * The owner tag of the hook handlers #LfWorldBosses connects.
 */
#define LF_WORLD_BOSSES_HOOK_OWNER "world-bosses"

/**
 * LF_WORLD_BOSSES_SOLO:
 *
 * The party name of the offline player (lf_world_bosses_tag()).
 */
#define LF_WORLD_BOSSES_SOLO "solo"

/**
 * LF_WORLD_BOSSES_SITE_RANGE:
 *
 * Map pixels from its site within which a stirring boss stands up.
 */
#define LF_WORLD_BOSSES_SITE_RANGE (1)

/**
 * LF_WORLD_BOSSES_PHASE_TWO:
 *
 * The share of its health below which a boss enters its second phase.
 */
#define LF_WORLD_BOSSES_PHASE_TWO (0.66)

/**
 * LF_WORLD_BOSSES_PHASE_THREE:
 *
 * The share of its health below which a boss enters its third phase.
 */
#define LF_WORLD_BOSSES_PHASE_THREE (0.33)

/**
 * LfWorldBossState:
 * @LF_WORLD_BOSS_STATE_WAITING: its timer runs (after a kill)
 * @LF_WORLD_BOSS_STATE_STIRRING: announced at its site, not standing yet
 * @LF_WORLD_BOSS_STATE_STANDING: it stands in the world
 *
 * Where a region's boss is in its cycle.
 */
typedef enum {
	LF_WORLD_BOSS_STATE_WAITING,
	LF_WORLD_BOSS_STATE_STIRRING,
	LF_WORLD_BOSS_STATE_STANDING
} LfWorldBossState;

GType lf_world_boss_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_BOSS_STATE (lf_world_boss_state_get_type())

/**
 * LfWorldBoss:
 * @region: the region index
 * @region_name: the region's name
 * @state: where it is in its cycle
 * @cycle: how many bosses the region had before this one
 * @name: its unique name ("Vorgath the Ashen"), "" while waiting
 * @mobile_id: its kind (a mobile id), -1 while waiting
 * @level: the player's level it was made for
 * @site_x: its site's map pixel X (-1 none)
 * @site_y: its site's map pixel Y
 * @near: the town its site is near
 * @next_spawn: game seconds it stirs at (waiting)
 * @load_id: its entity's load id while it stands, 0 else
 * @phase: its phase, 1 .. 3
 * @defeats: bosses of the region the player killed
 * @tagged_by: the party that hurt it first, %NULL untagged
 * @signature: its signature legendary's id (gear.yaml)
 *
 * A snapshot of one region's boss.  Reference counted; never changes.
 */
typedef struct {
	/*< private >*/
	gint              ref_count;
	/*< public >*/
	gint              region;
	gchar            *region_name;
	LfWorldBossState  state;
	guint             cycle;
	gchar            *name;
	gint              mobile_id;
	gint              level;
	gint              site_x;
	gint              site_y;
	gchar            *near;
	guint64           next_spawn;
	guint64           load_id;
	guint             phase;
	guint             defeats;
	gchar            *tagged_by;
	gchar            *signature;
} LfWorldBoss;

GType lf_world_boss_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_BOSS (lf_world_boss_get_type())

/**
 * lf_world_boss_ref:
 * @self: a boss
 *
 * Returns: (transfer full): @self
 */
LfWorldBoss *
lf_world_boss_ref(LfWorldBoss *self);

/**
 * lf_world_boss_unref:
 * @self: (transfer full): a boss
 */
void
lf_world_boss_unref(LfWorldBoss *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfWorldBoss, lf_world_boss_unref)

/* --- pure rules --- */

/**
 * lf_world_bosses_make_name:
 * @seed: the game's seed
 * @region: the region index
 * @cycle: the region's boss count so far
 *
 * A boss's unique name from our own lists ("Vorgath the Ashen"); the
 * same arguments give the same name.
 *
 * Returns: (transfer full): the name
 */
gchar *
lf_world_bosses_make_name(
	guint32 seed,
	gint    region,
	guint   cycle
);

/**
 * lf_world_bosses_pick_mobile:
 * @seed: the game's seed
 * @region: the region index
 * @cycle: the region's boss count so far
 * @level: the player's level
 *
 * Returns: the boss's kind: orc warlords, giants and wereboars early;
 *   gargoyles, liches, dragonlings and ancient vampires later; ancient
 *   liches and Daedra Lords at the top
 */
gint
lf_world_bosses_pick_mobile(
	guint32 seed,
	gint    region,
	guint   cycle,
	gint    level
);

/**
 * lf_world_bosses_scale:
 * @level: the player's level
 * @party_size: the players it is for (1 offline)
 * @out_health: (out): the health multiplier (times world-bosses.health)
 * @out_damage: (out): the damage multiplier (times world-bosses.damage)
 *
 * 5 % more health a level past the first, 2 % more damage; each player
 * past the first adds 90 % health and 10 % damage.
 */
void
lf_world_bosses_scale(
	gint     level,
	guint    party_size,
	gdouble *out_health,
	gdouble *out_damage
);

/**
 * lf_world_bosses_phase_for:
 * @health: its health
 * @max_health: its maximum health
 *
 * Returns: the phase of a boss at @health: 1 above two thirds, 2 above
 *   one third, else 3
 */
guint
lf_world_bosses_phase_for(
	gint health,
	gint max_health
);

/**
 * lf_world_bosses_phase_damage:
 * @phase: a phase, 1 .. 3
 *
 * Returns: its damage factor on top of the boss's own: 1, 1.25, 1.5
 */
gdouble
lf_world_bosses_phase_damage(guint phase);

/* --- a session's world bosses --- */

#define LF_TYPE_WORLD_BOSSES (lf_world_bosses_get_type())
G_DECLARE_FINAL_TYPE(LfWorldBosses, lf_world_bosses, LF, WORLD_BOSSES, GObject)

/**
 * LfWorldBosses:
 *
 * A session's world bosses (object data of the session, made once by
 * lf_world_bosses_attach()).  Signals:
 *
 * - #LfWorldBosses::stirred (#LfWorldBoss) when a boss is announced;
 * - #LfWorldBosses::spawned (#LfWorldBoss, #LfEnemy) after
 *   %LF_HOOK_WORLD_BOSS_SPAWNED;
 * - #LfWorldBosses::phase (#LfWorldBoss, the new phase) when it enters
 *   its second or third phase;
 * - #LfWorldBosses::defeated (#LfWorldBoss) after
 *   %LF_HOOK_WORLD_BOSS_DEFEATED;
 * - #LfWorldBosses::announce (the herald's text).
 */

/**
 * LfWorldBosses::stirred:
 * @self: the bosses
 * @boss: the boss
 */

/**
 * LfWorldBosses::spawned:
 * @self: the bosses
 * @boss: the boss
 * @enemy: (type LfEnemy): its entity
 */

/**
 * LfWorldBosses::phase:
 * @self: the bosses
 * @boss: the boss
 * @phase: the phase it entered
 */

/**
 * LfWorldBosses::defeated:
 * @self: the bosses
 * @boss: the boss as it fell
 */

/**
 * LfWorldBosses::announce:
 * @self: the bosses
 * @text: the announcement
 */

/**
 * lf_world_bosses_attach:
 * @session: an #LfSession
 *
 * The session's world bosses: the timers, the sites and the phases run
 * every %LF_HOOK_POST_UPDATE while world-bosses.enabled; the first hurt
 * tags a boss (%LF_HOOK_DAMAGE); its death (%LF_HOOK_ENTITY_DIED) and
 * its body's loot (%LF_HOOK_LOOT_GENERATED: the extra pieces and the
 * signature drop); a restored boss gets its name back
 * (%LF_HOOK_ENTITY_SPAWNED); %LF_HOOK_NEW_GAME forgets them; the save
 * section %LF_WORLD_BOSSES_SAVE_SECTION.
 *
 * Returns: (transfer none): the bosses
 */
LfWorldBosses *
lf_world_bosses_attach(LfSession *session);

/**
 * lf_world_bosses_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's world bosses
 */
LfWorldBosses *
lf_world_bosses_get_for_session(LfSession *session);

/**
 * lf_world_bosses_get_session:
 * @self: an #LfWorldBosses
 *
 * Returns: (transfer none) (nullable): its session
 */
LfSession *
lf_world_bosses_get_session(LfWorldBosses *self);

/**
 * lf_world_bosses_is_enabled:
 * @self: an #LfWorldBosses
 *
 * Returns: world-bosses.enabled
 */
gboolean
lf_world_bosses_is_enabled(LfWorldBosses *self);

/**
 * lf_world_bosses_update:
 * @self: an #LfWorldBosses
 *
 * One step (attached: every post-update while world-bosses.enabled):
 * the player's region gets its boss record, a boss whose timer is up
 * stirs, a stirring boss stands up when the player is near its site, a
 * standing boss changes phase.
 */
void
lf_world_bosses_update(LfWorldBosses *self);

/**
 * lf_world_bosses_get_player_region:
 * @self: an #LfWorldBosses
 *
 * Returns: the region the player is in (its map pixel's, else its
 *   location's), -1 at sea or before the world
 */
gint
lf_world_bosses_get_player_region(LfWorldBosses *self);

/**
 * lf_world_bosses_list:
 * @self: an #LfWorldBosses
 *
 * Returns: (transfer container) (element-type LfWorldBoss): every
 *   region's boss, by region
 */
GPtrArray *
lf_world_bosses_list(LfWorldBosses *self);

/**
 * lf_world_bosses_get:
 * @self: an #LfWorldBosses
 * @region: a region index
 *
 * Returns: (transfer full) (nullable): the region's boss, %NULL before
 *   the player came there
 */
LfWorldBoss *
lf_world_bosses_get(
	LfWorldBosses *self,
	gint           region
);

/**
 * lf_world_bosses_stir:
 * @self: an #LfWorldBosses
 * @region: a region index
 * @error: return location for a #GError
 *
 * Makes the region's boss stir now (scripts, the console, tests),
 * whatever its timer says: its name, kind, site, the announcement.
 *
 * Returns: (transfer full) (nullable): the boss; %LF_ERROR_FAILED when
 *   it already stands, %LF_ERROR_NOT_FOUND for a region without towns
 */
LfWorldBoss *
lf_world_bosses_stir(
	LfWorldBosses  *self,
	gint            region,
	GError        **error
);

/**
 * lf_world_bosses_spawn_near_player:
 * @self: an #LfWorldBosses
 * @distance: metres in front of the player
 * @error: return location for a #GError
 *
 * Stands the player's region's boss up @distance in front of the player
 * now, in any space (scripts, tests and window shots): it stirs first
 * when it was waiting.
 *
 * Returns: (transfer none) (nullable): its entity
 */
LfEnemy *
lf_world_bosses_spawn_near_player(
	LfWorldBosses  *self,
	gfloat          distance,
	GError        **error
);

/**
 * lf_world_bosses_find:
 * @self: an #LfWorldBosses
 * @load_id: an entity's load id
 *
 * Returns: the region of the standing boss with @load_id, -1 for any
 *   other entity
 */
gint
lf_world_bosses_find(
	LfWorldBosses *self,
	guint64        load_id
);

/**
 * lf_world_bosses_leash_boss:
 * @self: an #LfWorldBosses
 * @region: a region index
 *
 * The leash: a standing boss in the active space breaks off its fight
 * and resets at its site: back on the site's ground, full health, the
 * first phase's blows, its adds gone, its tag forgotten and its target
 * dropped; the herald says so.  The tick does it when the boss is drawn
 * further than world-bosses.leash metres from the site and when the
 * player dies; scripts and tests can call it directly.
 *
 * Returns: %TRUE when a boss was reset (one standing, with its entity
 *   in the active space and its site's pixel loaded)
 */
gboolean
lf_world_bosses_leash_boss(
	LfWorldBosses *self,
	gint           region
);

/**
 * lf_world_bosses_tag:
 * @self: an #LfWorldBosses
 * @region: a region index
 * @party: a party's name (%LF_WORLD_BOSSES_SOLO offline)
 *
 * The first party to hurt a standing boss tags it: the kill is
 * credited to it (field "tagged-by" of %LF_HOOK_WORLD_BOSS_DEFEATED).
 *
 * Returns: %TRUE when @party tagged it now
 */
gboolean
lf_world_bosses_tag(
	LfWorldBosses *self,
	gint           region,
	const gchar   *party
);

/**
 * lf_world_bosses_get_lockout_until:
 * @self: an #LfWorldBosses
 * @region: a region index
 *
 * With world-bosses.weekly-lockout a kill pays its signature legendary
 * and its mount once per game week (a week of the world clock, resetting
 * as #LrgResetSchedule's default: Tuesday 00:00): the single-player form
 * of an online realm's weekly loot lockout (#LfServerRaids).
 *
 * Returns: the world seconds the region's lockout ends at, 0 when the
 *   region is not locked
 */
gint64
lf_world_bosses_get_lockout_until(
	LfWorldBosses *self,
	gint           region
);

/**
 * lf_world_bosses_has_mount:
 * @self: an #LfWorldBosses
 * @region: a region index
 *
 * Returns: whether the player won the region's boss's mount (world-bosses.mount-chance;
 *   once per region)
 */
gboolean
lf_world_bosses_has_mount(
	LfWorldBosses *self,
	gint           region
);

/**
 * lf_world_bosses_save_state:
 * @self: an #LfWorldBosses
 *
 * Returns: (transfer full): the section's `a{sv}`
 */
GVariant *
lf_world_bosses_save_state(LfWorldBosses *self);

/**
 * lf_world_bosses_restore_state:
 * @self: an #LfWorldBosses
 * @state: a state from lf_world_bosses_save_state()
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; on %LF_ERROR_INVALID_DATA nothing changed
 */
gboolean
lf_world_bosses_restore_state(
	LfWorldBosses  *self,
	GVariant       *state,
	GError        **error
);

/**
 * lf_world_bosses_reset:
 * @self: an #LfWorldBosses
 *
 * Forgets every boss (a new game).
 */
void
lf_world_bosses_reset(LfWorldBosses *self);

G_END_DECLS

#endif /* LF_WORLD_BOSSES_H */

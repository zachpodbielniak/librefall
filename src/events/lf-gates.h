/*
 * lf-gates.h - Oblivion gates: a timed world event near towns
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.4 (docs/events/gates.org).  With gates.enabled an
 * Oblivion gate opens now and then near a town of the region the player
 * is in, one at a time: the scheduler draws each window of
 * gates.interval-hours from the game's seed and the window's number, so
 * the same seed and the same game time give the same gate.  The herald
 * announces it, the travel map marks it, and in the street it stands as
 * a burning portal south of the town.  Walking into it enters its
 * Oblivion plane: a custom dungeon (lf_world_enter_custom_dungeon())
 * grown from Daggerfall's own RDB blocks, red through the colour grade,
 * held by Daedra, with a sigil keep at its far end where the sigil stone
 * waits behind its warden.  Taking the stone closes the gate, gives
 * tiered loot and counts for the achievements; a gate left open sends
 * Daedra raids on its town until it collapses after
 * gates.lifetime-hours.  Everything scales to the player's level and to
 * a party size (gates.party-size: 1 offline, the M19 raid form sets it).
 * Saved as section %LF_GATES_SAVE_SECTION (version 1).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_GATES_H
#define LF_GATES_H

#include <glib-object.h>

#include "lf-types.h"
#include "world/lf-custom-dungeon.h"
#include "formats/lf-blocks-file.h"
#include "look/lf-colour-grade.h"

G_BEGIN_DECLS

/**
 * LF_GATES_SAVE_SECTION:
 *
 * The save section of the gates (version 1): the scheduler (the last
 * window drawn, the cooldown), the open gate, its plane and its progress
 * (the layout, the sigil, the warden, the Daedra slain), the raiders.
 */
#define LF_GATES_SAVE_SECTION "gates"

/**
 * LF_GATES_HOOK_OWNER:
 *
 * The owner tag of the hook handlers #LfGates connects.
 */
#define LF_GATES_HOOK_OWNER "gates"

/**
 * LF_GATES_PLANE_TAG_PREFIX:
 *
 * Custom dungeon tags of Oblivion planes start with this ("plane-7").
 */
#define LF_GATES_PLANE_TAG_PREFIX "plane-"

/**
 * LF_GATES_ENTER_RADIUS:
 *
 * Metres from a gate's centre (on the ground) within which walking into
 * it enters its plane.
 */
#define LF_GATES_ENTER_RADIUS (1.6f)

/**
 * LF_GATES_REACH:
 *
 * Metres within which the activate key works on a gate or a sigil stone.
 */
#define LF_GATES_REACH (3.0f)

/**
 * LF_GATES_TOWN_DISTANCE:
 *
 * Metres south of a town's walls (its last block row) a gate stands.
 */
#define LF_GATES_TOWN_DISTANCE (24.0f)

/**
 * LF_GATES_PORTAL_RADIUS:
 *
 * The portal's radius in metres (drawn and hit by the activate ray).
 */
#define LF_GATES_PORTAL_RADIUS (1.8f)

/**
 * LF_GATES_PORTAL_HEIGHT:
 *
 * The portal's height in metres.
 */
#define LF_GATES_PORTAL_HEIGHT (4.6f)

/**
 * LF_GATES_RAID_RANGE:
 *
 * Metres from a gate within which the player sees its raids come out
 * (else the raid only strikes the town, out of sight).
 */
#define LF_GATES_RAID_RANGE (400.0f)

/**
 * LfGateCloseReason:
 * @LF_GATE_CLOSE_SIGIL: the player took the sigil stone
 * @LF_GATE_CLOSE_COLLAPSED: gates.lifetime-hours passed
 * @LF_GATE_CLOSE_SCRIPT: a script or the console closed it
 *
 * Why a gate closed (field "reason" of %LF_HOOK_GATE_CLOSED).
 */
typedef enum {
	LF_GATE_CLOSE_SIGIL,
	LF_GATE_CLOSE_COLLAPSED,
	LF_GATE_CLOSE_SCRIPT
} LfGateCloseReason;

GType lf_gate_close_reason_get_type(void) G_GNUC_CONST;
#define LF_TYPE_GATE_CLOSE_REASON (lf_gate_close_reason_get_type())

/**
 * LfGate:
 * @id: the gate's number (1, 2, ...; never reused by a character)
 * @region: the region index
 * @location: the town's location index in the region
 * @town: the town's name
 * @region_name: the region's name
 * @map_x: the town's map pixel X
 * @map_y: the town's map pixel Y
 * @opened_at: game seconds (lf_world_time_to_seconds()) it opened
 * @closes_at: game seconds it collapses at
 * @next_raid: game seconds of its next raid (0: no raids)
 * @raids: raids it sent
 * @level: the player's level when it opened (what it scales to)
 * @seed: the seed of its plane
 * @entered: the player has been in its plane
 * @warden_slain: the sigil keep's warden is dead
 * @slain: Daedra of the plane the player killed
 *
 * A snapshot of one gate.  Reference counted; never changes.
 */
typedef struct {
	/*< private >*/
	gint     ref_count;
	/*< public >*/
	guint    id;
	gint     region;
	gint     location;
	gchar   *town;
	gchar   *region_name;
	gint     map_x;
	gint     map_y;
	guint64  opened_at;
	guint64  closes_at;
	guint64  next_raid;
	guint    raids;
	gint     level;
	guint32  seed;
	gboolean entered;
	gboolean warden_slain;
	guint    slain;
} LfGate;

GType lf_gate_get_type(void) G_GNUC_CONST;
#define LF_TYPE_GATE (lf_gate_get_type())

/**
 * lf_gate_ref:
 * @self: a gate
 *
 * Returns: (transfer full): @self
 */
LfGate *
lf_gate_ref(LfGate *self);

/**
 * lf_gate_unref:
 * @self: (transfer full): a gate
 */
void
lf_gate_unref(LfGate *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfGate, lf_gate_unref)

/* --- pure rules --- */

/**
 * lf_gates_schedule_window:
 * @seed: the game's seed (lf_session_get_seed())
 * @window: the window's number (game seconds / its length)
 * @chance: per mille of windows that open a gate (gates.chance)
 * @window_seconds: the window's length in game seconds
 * @out_offset: (out) (optional): game seconds into the window the gate
 *   opens at
 *
 * The scheduler's draw for one window: a hash of @seed and @window, so
 * it is the same in every run and does not depend on what was drawn
 * before.
 *
 * Returns: %TRUE when the window opens a gate
 */
gboolean
lf_gates_schedule_window(
	guint32  seed,
	guint64  window,
	guint    chance,
	guint64  window_seconds,
	guint64 *out_offset
);

/**
 * lf_gates_pick_town:
 * @seed: the game's seed
 * @window: the window's number
 * @region: the region index
 * @n_towns: towns the region has
 *
 * Returns: which of the region's towns the window's gate opens at
 *   (0 .. @n_towns - 1; 0 when there are none)
 */
guint
lf_gates_pick_town(
	guint32 seed,
	guint64 window,
	gint    region,
	guint   n_towns
);

/**
 * lf_gates_scale:
 * @level: the player's level (1 ..)
 * @party_size: the players the encounter is for (1 offline)
 * @out_health: (out): the health multiplier
 * @out_damage: (out): the damage multiplier
 *
 * How the Daedra of a plane and a raid scale: 4 % more health a level
 * past the first, 3 % more damage every 2 levels; each player past the
 * first adds 70 % health and 10 % damage (the M19 raid form).
 */
void
lf_gates_scale(
	gint     level,
	guint    party_size,
	gdouble *out_health,
	gdouble *out_damage
);

/**
 * lf_gates_roster_for_level:
 * @level: the player's level
 * @n_mobiles: (out): the roster's length
 *
 * The Daedra a plane holds at @level (Daggerfall's daedra mobiles:
 * imps early with a rare fire atronach, then atronachs, fire and frost
 * Daedra, Daedroths and Seducers).
 *
 * Returns: (transfer none) (array length=n_mobiles): mobile ids
 */
const gint *
lf_gates_roster_for_level(
	gint   level,
	guint *n_mobiles
);

/**
 * lf_gates_warden_for_level:
 * @level: the player's level
 *
 * Returns: the mobile id of a sigil keep's warden at @level (a Daedroth,
 *   a Daedra Seducer, a Daedra Lord from level 14)
 */
gint
lf_gates_warden_for_level(gint level);

/**
 * lf_gates_generate_plane:
 * @seed: the plane's seed
 * @tag: the custom dungeon's tag ("plane-3")
 * @interior: (array zero-terminated=1): RDB blocks a plane may be grown
 *   from (BLOCKS.BSA's non-border dungeon blocks)
 * @borders: (array zero-terminated=1) (nullable): border blocks ("B"
 *   blocks) that close its open edges; %NULL or empty: none
 * @n_blocks: interior blocks, the sigil keep included (at least 2)
 * @out_keep_x: (out) (optional): the sigil keep's grid column
 * @out_keep_z: (out) (optional): the sigil keep's grid row
 *
 * Grows a plane: the starting block at (0, 0), then blocks added beside
 * random blocks already laid until there are @n_blocks, each a random
 * pick of @interior; every empty cell beside an interior block becomes
 * a border block.  The sigil keep is the interior block the farthest
 * (in steps) from the start.  The same arguments give the same plane.
 *
 * Returns: (transfer full) (nullable): the layout (no roster yet),
 *   %NULL when @interior is empty or @n_blocks is below 2
 */
LfCustomDungeon *
lf_gates_generate_plane(
	guint32              seed,
	const gchar         *tag,
	const gchar * const *interior,
	const gchar * const *borders,
	guint                n_blocks,
	gint                *out_keep_x,
	gint                *out_keep_z
);

/**
 * lf_gates_plane_is_connected:
 * @plane: a layout
 * @borders: (array zero-terminated=1) (nullable): the border block names
 * @error: return location for a #GError
 *
 * Whether a plane can be walked: every interior block is reached from
 * the starting block through neighbouring interior blocks, and (when
 * @borders is given and not empty) every edge of an interior block meets
 * another block and border blocks only stand beside interior ones.
 *
 * Returns: %TRUE when it is; %LF_ERROR_INVALID_DATA naming the first
 *   cell that is not
 */
gboolean
lf_gates_plane_is_connected(
	LfCustomDungeon      *plane,
	const gchar * const  *borders,
	GError              **error
);

/**
 * lf_gates_make_plane:
 * @blocks: BLOCKS.BSA
 * @seed: the plane's seed
 * @tag: the custom dungeon's tag ("plane-3")
 * @level: the gate's level (the roster of its Daedra)
 * @n_blocks: interior blocks, the sigil keep included (at least 2)
 * @out_keep_x: (out) (optional): the sigil keep's grid column
 * @out_keep_z: (out) (optional): the sigil keep's grid row
 * @error: return location for a #GError
 *
 * A whole plane as an open gate grows it on its first visit: BLOCKS.BSA's
 * plain dungeon blocks (no water or special blocks while plain ones
 * exist) and its border blocks into lf_gates_generate_plane(), and the
 * roster of @level (lf_gates_roster_for_level()).  The same arguments
 * give the same plane, so a realm (M19's online gates) and its players'
 * games grow the same one.
 *
 * Returns: (transfer full) (nullable): the plane, %NULL with
 *   %LF_ERROR_NOT_FOUND when BLOCKS.BSA has no dungeon blocks
 */
LfCustomDungeon *
lf_gates_make_plane(
	LfBlocksFile  *blocks,
	guint32        seed,
	const gchar   *tag,
	gint           level,
	guint          n_blocks,
	gint          *out_keep_x,
	gint          *out_keep_z,
	GError       **error
);

/**
 * lf_gates_locate_sigil:
 * @world: a world in the plane (a custom dungeon entered)
 * @keep_x: the sigil keep's grid column
 * @keep_z: the sigil keep's grid row
 * @out_sigil: (out caller-allocates) (array fixed-size=3): the stone's
 *   centre (chest height over its floor), engine space of the plane
 * @out_approach: (out caller-allocates) (array fixed-size=3) (optional):
 *   open floor before the stone (feet)
 *
 * Where a plane's sigil stone stands: on the floor at the keep block's
 * marker nearest the middle of its markers, else the markers farthest
 * from the arrival, else the arrival; its approach as
 * lf_gates_get_sigil_approach() describes.  An open gate places its
 * stone with it; M19's server places the online raid's stone and warden
 * with it in its own headless session.
 *
 * Returns: %TRUE when the world has a scene and an arrival
 */
gboolean
lf_gates_locate_sigil(
	LfWorld *world,
	gint     keep_x,
	gint     keep_z,
	gfloat  *out_sigil,
	gfloat  *out_approach
);

/**
 * lf_gates_warden_feet:
 * @sigil: (array fixed-size=3): the stone's centre (lf_gates_locate_sigil())
 * @approach: (array fixed-size=3): its approach
 * @out_feet: (out caller-allocates) (array fixed-size=3): where the
 *   warden stands
 *
 * The warden's spot: on the floor between the stone and its approach,
 * 1.8 m before the stone (less when the approach is nearer).
 */
void
lf_gates_warden_feet(
	const gfloat *sigil,
	const gfloat *approach,
	gfloat       *out_feet
);

/* --- a session's gates --- */

#define LF_TYPE_GATES (lf_gates_get_type())
G_DECLARE_FINAL_TYPE(LfGates, lf_gates, LF, GATES, GObject)

/**
 * LfGates:
 *
 * A session's Oblivion gates (object data of the session, made once by
 * lf_gates_attach()).  Signals:
 *
 * - #LfGates::opened (#LfGate) after %LF_HOOK_GATE_OPENED;
 * - #LfGates::closed (#LfGate, #LfGateCloseReason as int) after
 *   %LF_HOOK_GATE_CLOSED;
 * - #LfGates::raid (#LfGate, the Daedra that came out, 0 out of sight);
 * - #LfGates::announce (the herald's text).
 */

/**
 * LfGates::opened:
 * @self: the gates
 * @gate: the gate that opened
 */

/**
 * LfGates::closed:
 * @self: the gates
 * @gate: the gate as it was when it closed
 * @reason: the #LfGateCloseReason
 */

/**
 * LfGates::raid:
 * @self: the gates
 * @gate: the raiding gate
 * @daedra: Daedra spawned near the player (0: the raid was out of sight)
 */

/**
 * LfGates::announce:
 * @self: the gates
 * @text: the announcement ("An Oblivion gate has opened near Daggerfall")
 */

/**
 * lf_gates_attach:
 * @session: an #LfSession
 *
 * The session's gates: the scheduler, the portals, the raids and the
 * collapse run every %LF_HOOK_POST_UPDATE while gates.enabled; the
 * activate key on a portal or a sigil stone (%LF_HOOK_ACTIVATE); the
 * planes' Daedra scale on %LF_HOOK_ENTITY_SPAWNED and are counted on
 * %LF_HOOK_ENTITY_DIED; %LF_HOOK_NEW_GAME forgets every gate; the save
 * section %LF_GATES_SAVE_SECTION.
 *
 * Returns: (transfer none): the gates
 */
LfGates *
lf_gates_attach(LfSession *session);

/**
 * lf_gates_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's gates
 */
LfGates *
lf_gates_get_for_session(LfSession *session);

/**
 * lf_gates_get_session:
 * @self: an #LfGates
 *
 * Returns: (transfer none) (nullable): its session
 */
LfSession *
lf_gates_get_session(LfGates *self);

/**
 * lf_gates_is_enabled:
 * @self: an #LfGates
 *
 * Returns: gates.enabled
 */
gboolean
lf_gates_is_enabled(LfGates *self);

/**
 * lf_gates_update:
 * @self: an #LfGates
 *
 * One step (attached: every post-update while gates.enabled): a due
 * window opens its gate (lf_gates_get_next_opening()), the open gate
 * collapses past its time, a due raid strikes, and in the street the
 * player walking into the portal enters its plane.
 */
void
lf_gates_update(LfGates *self);

/**
 * lf_gates_get_next_opening:
 * @self: an #LfGates
 * @out_seconds: (out) (optional): game seconds of the next gate's
 *   opening, if nothing stops it (a gate still open, the cooldown)
 *
 * Looks ahead at most 64 windows from now.
 *
 * Returns: %TRUE when one is due within them
 */
gboolean
lf_gates_get_next_opening(
	LfGates *self,
	guint64 *out_seconds
);

/**
 * lf_gates_get_open:
 * @self: an #LfGates
 *
 * Returns: (transfer full) (nullable): the open gate, %NULL when none is
 */
LfGate *
lf_gates_get_open(LfGates *self);

/**
 * lf_gates_get_closed_count:
 * @self: an #LfGates
 *
 * Returns: gates the character closed by taking their sigil stones
 */
guint
lf_gates_get_closed_count(LfGates *self);

/**
 * lf_gates_open_at:
 * @self: an #LfGates
 * @region: a region index
 * @location: a town's location index in @region
 * @error: return location for a #GError
 *
 * Opens a gate there now (scripts, the console, tests), as the scheduler
 * would, without drawing a window: %LF_HOOK_GATE_OPENED, the herald.
 *
 * Returns: (transfer full) (nullable): the gate; %LF_ERROR_FAILED while
 *   another gate is open, %LF_ERROR_NOT_FOUND for an unknown location
 */
LfGate *
lf_gates_open_at(
	LfGates  *self,
	gint      region,
	gint      location,
	GError  **error
);

/**
 * lf_gates_open_near_player:
 * @self: an #LfGates
 * @error: return location for a #GError
 *
 * lf_gates_open_at() the town of the player's region nearest the
 * player's map pixel.
 *
 * Returns: (transfer full) (nullable): the gate
 */
LfGate *
lf_gates_open_near_player(
	LfGates  *self,
	GError  **error
);

/**
 * lf_gates_close:
 * @self: an #LfGates
 * @reason: why
 *
 * Closes the open gate: its raiders go back through it (they are
 * removed), %LF_HOOK_GATE_CLOSED, the cooldown starts, the herald.  A
 * player inside its plane is put back in the street.  Taking the sigil
 * (lf_gates_take_sigil()) is the way that rewards.
 *
 * Returns: %FALSE when no gate is open
 */
gboolean
lf_gates_close(
	LfGates           *self,
	LfGateCloseReason  reason
);

/**
 * lf_gates_get_position:
 * @self: an #LfGates
 * @out_feet: (out caller-allocates) (array fixed-size=3): the portal's
 *   foot point, engine space
 *
 * Returns: %TRUE when a gate is open and the player is in the street
 *   with its town's map pixel loaded
 */
gboolean
lf_gates_get_position(
	LfGates *self,
	gfloat  *out_feet
);

/**
 * lf_gates_enter:
 * @self: an #LfGates
 * @error: return location for a #GError
 *
 * Enters the open gate's plane (the layout grown on the first visit,
 * lf_gates_generate_plane() with gates.plane-blocks), the player put
 * just outside the portal first so the way back does not lead straight
 * in again.  The warden stands at the sigil the first time.
 *
 * Returns: %TRUE when the player is in the plane; %LF_ERROR_FAILED with
 *   no gate open or not in the street, the world's errors otherwise
 */
gboolean
lf_gates_enter(
	LfGates  *self,
	GError  **error
);

/**
 * lf_gates_leave_plane:
 * @self: an #LfGates
 * @error: return location for a #GError
 *
 * Back out through the gate (lf_world_exit_interior()).
 *
 * Returns: %TRUE when the player left a plane
 */
gboolean
lf_gates_leave_plane(
	LfGates  *self,
	GError  **error
);

/**
 * lf_gates_is_in_plane:
 * @self: an #LfGates
 *
 * Returns: %TRUE while the player is in an Oblivion plane
 */
gboolean
lf_gates_is_in_plane(LfGates *self);

/**
 * lf_gates_get_plane:
 * @self: an #LfGates
 *
 * Returns: (transfer none) (nullable): the open gate's plane once grown
 */
LfCustomDungeon *
lf_gates_get_plane(LfGates *self);

/**
 * lf_gates_get_sigil_position:
 * @self: an #LfGates
 * @out: (out caller-allocates) (array fixed-size=3): the sigil stone's
 *   centre, engine space of the plane
 *
 * Returns: %TRUE in a plane whose sigil is known
 */
gboolean
lf_gates_get_sigil_position(
	LfGates *self,
	gfloat  *out
);

/**
 * lf_gates_get_sigil_approach:
 * @self: an #LfGates
 * @out: (out caller-allocates) (array fixed-size=3): a point of open
 *   floor before the stone (feet), engine space of the plane
 *
 * The nearest other marker of the keep on the stone's floor 2.5 .. 12 m
 * from it in clear sight, else a point 3 or 2 m round it with floor and
 * nothing between, else the stone's own spot.  The warden stands
 * between it and the stone.
 *
 * Returns: %TRUE in a plane whose sigil is known
 */
gboolean
lf_gates_get_sigil_approach(
	LfGates *self,
	gfloat  *out
);

/**
 * lf_gates_get_warden:
 * @self: an #LfGates
 *
 * Returns: the load id of the sigil keep's warden, 0 before it stood
 */
guint64
lf_gates_get_warden(LfGates *self);

/**
 * lf_gates_take_sigil:
 * @self: an #LfGates
 * @error: return location for a #GError
 *
 * The player takes the sigil stone: the reward (tiered Daedric loot and
 * gold, lf_gates_give_reward()), the gate closes (%LF_GATE_CLOSE_SIGIL)
 * and the player is back in the street.
 *
 * Returns: %TRUE when a gate closed; %LF_ERROR_FAILED outside a plane
 */
gboolean
lf_gates_take_sigil(
	LfGates  *self,
	GError  **error
);

/**
 * lf_gates_give_reward:
 * @self: an #LfGates
 * @level: the level the reward is for
 *
 * A sigil's reward into the player's inventory: a weapon, an armour
 * piece and a piece of jewellery (one more every 10 levels) rolled as a
 * Daedra Lord's body (%LF_HOOK_LOOT_GENERATED: gear tiers roll them as a
 * boss's, the daedra theme adds its drops), the best made at least rare
 * when gear tiers are on, and gold (150 + 40 a level).
 *
 * Returns: items given
 */
guint
lf_gates_give_reward(
	LfGates *self,
	gint     level
);

/**
 * lf_gates_get_raiders:
 * @self: an #LfGates
 *
 * Returns: raiders of the open gate alive in the active space
 */
guint
lf_gates_get_raiders(LfGates *self);

/**
 * lf_gates_raid:
 * @self: an #LfGates
 *
 * The open gate's raid now (the timer does this every
 * gates.raid-hours): gates.raid-size Daedra out of the portal when the
 * player is near, else the town is struck out of sight; the herald.
 *
 * Returns: the Daedra spawned (0 when out of sight or no gate is open)
 */
guint
lf_gates_raid(LfGates *self);

/**
 * lf_gates_apply_look:
 * @self: an #LfGates
 * @grade: the look about to be drawn
 *
 * In an Oblivion plane with gates.plane-tint, tints @grade red and
 * burning (warmer, a deep red tint, a little darker and harsher).
 *
 * Returns: %TRUE when @grade changed
 */
gboolean
lf_gates_apply_look(
	LfGates       *self,
	LfColourGrade *grade
);

/**
 * lf_gates_get_last_announcement:
 * @self: an #LfGates
 *
 * Returns: (transfer none) (nullable): the herald's last text
 */
const gchar *
lf_gates_get_last_announcement(LfGates *self);

/**
 * lf_gates_save_state:
 * @self: an #LfGates
 *
 * Returns: (transfer full): the section's `a{sv}`
 */
GVariant *
lf_gates_save_state(LfGates *self);

/**
 * lf_gates_restore_state:
 * @self: an #LfGates
 * @state: a state from lf_gates_save_state()
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; on %LF_ERROR_INVALID_DATA nothing changed
 */
gboolean
lf_gates_restore_state(
	LfGates   *self,
	GVariant  *state,
	GError   **error
);

/**
 * lf_gates_reset:
 * @self: an #LfGates
 *
 * Forgets every gate (a new game): no gate open, no cooldown, the
 * scheduler starts at the current window.
 */
void
lf_gates_reset(LfGates *self);

G_END_DECLS

#endif /* LF_GATES_H */

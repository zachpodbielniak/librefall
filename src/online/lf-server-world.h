/*
 * lf-server-world.h - the shared world on the server: server-run rooms,
 * the realm clock, realm characters, receipts, renown, inspect cards and
 * mail (M17, U17.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.  #LfServerWorld is owned by the #LfServer
 * (lf_server_get_world()) and runs on its thread at the realm's fixed
 * tick:
 *
 * - every busy room runs its plan (lf-server-room-source.h): foes that
 *   draw near players, chase and strike them and fall to their blows
 *   (resolved here against the server's own copy of each player: the
 *   realm character), doors, containers and bodies; everything is
 *   published through the room (lf_server_room_publish()), so the
 *   clients only ever see the server's state;
 * - an empty room remembers its cleared foes, doors and taken loot for
 *   room-memory-seconds, and slain foes stand again after
 *   foe-respawn-seconds;
 * - one realm clock (world time) for every player, and scheduled events
 *   on it (lf_server_world_schedule(), #LfServerWorld::event-due) for the
 *   event systems (gates, world bosses, world quests);
 * - realm characters (the cloud saves) on the store, an offline
 *   character imported once, online death and rest, renown, inspect
 *   cards and mail with attachments;
 * - signed receipts (HMAC-SHA256 with the server's key) of every
 *   important transaction, so no client can forge its history.
 *
 * See docs/online/world.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_WORLD_H
#define LF_SERVER_WORLD_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-server-room-source.h"
#include "items/lf-item-template-table.h"
#include "formats/lf-maps-file.h"
#include "online/lf-online-world.h"

G_BEGIN_DECLS

/**
 * LF_SERVER_WORLD_HISTORY:
 * The receipts a realm character keeps (the newest).
 */
#define LF_SERVER_WORLD_HISTORY (32)

/**
 * LF_SERVER_WORLD_MAILBOX:
 * The letters one mailbox holds.
 */
#define LF_SERVER_WORLD_MAILBOX (32)

/**
 * LF_SERVER_WORLD_HEAL_COST:
 * Spell points the realm's heal spell costs (%LF_WORLD_ACTION_HEAL;
 * U17.3).  A realm character has its intelligence's worth of spell
 * points, full at join and on rest; they are never stored.
 */
#define LF_SERVER_WORLD_HEAL_COST (10)

/**
 * LF_SERVER_WORLD_HEAL_RANGE:
 * World units within which the heal spell reaches the other player.
 */
#define LF_SERVER_WORLD_HEAL_RANGE (12.0)

/**
 * LF_SERVER_WORLD_HEAL_SECONDS:
 * Seconds between two heal spells of one player.
 */
#define LF_SERVER_WORLD_HEAL_SECONDS (1.0)

/**
 * LF_SERVER_WORLD_TAUNT_SECONDS:
 * Seconds between two taunts of one player (%LF_WORLD_ACTION_TAUNT).
 */
#define LF_SERVER_WORLD_TAUNT_SECONDS (3.0)

/**
 * LfServerHarm:
 * @LF_SERVER_HARM_REFUSED: the attack on the player is refused (nick
 *   "refused")
 * @LF_SERVER_HARM_LETHAL: it may hurt and kill (a wild zone, a match)
 *   (nick "lethal")
 * @LF_SERVER_HARM_YIELD: it may hurt, but the last point of health stays
 *   (a duel: the loser yields) (nick "yield")
 * What an #LfServerHarmFunc allows of one player's shot, spell or blow
 * against another (M17 U17.5).
 */
typedef enum {
	LF_SERVER_HARM_REFUSED,
	LF_SERVER_HARM_LETHAL,
	LF_SERVER_HARM_YIELD
} LfServerHarm;

GType lf_server_harm_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SERVER_HARM (lf_server_harm_get_type())

/**
 * LF_SERVER_WORLD_MAX_HEIGHTS:
 * The gaps pass G1: the most rows (and columns) of an exterior plan's
 * ground grid ("heights").
 */
#define LF_SERVER_WORLD_MAX_HEIGHTS (257)

/**
 * LF_SERVER_WORLD_MAX_ENCOUNTERS:
 * The gaps pass G1: the most random encounters one exterior room keeps
 * alive at once.
 */
#define LF_SERVER_WORLD_MAX_ENCOUNTERS (8)

/**
 * LF_SERVER_WORLD_STEP_HEIGHT:
 * The gaps pass G1: the height over the feet at which a player's step
 * is checked against the walls of a room with a walk mesh.
 */
#define LF_SERVER_WORLD_STEP_HEIGHT (0.6)

/**
 * LF_SERVER_WORLD_UNDERGROUND:
 * The gaps pass G1: how far below an exterior's ground (its plan's grid)
 * a player's feet may go before a further fall is refused.
 */
#define LF_SERVER_WORLD_UNDERGROUND (4.0)

#define LF_TYPE_SERVER_WORLD (lf_server_world_get_type())
G_DECLARE_FINAL_TYPE(LfServerWorld, lf_server_world, LF, SERVER_WORLD, GObject)

/**
 * LfServerHarmFunc:
 * @world: the #LfServerWorld
 * @attacker: the account that shoots, casts or strikes
 * @victim: the account it aims at
 * @action: %LF_WORLD_ACTION_SHOOT, %LF_WORLD_ACTION_CAST or
 *   %LF_WORLD_ACTION_ATTACK
 * @user_data: data given to lf_server_world_set_harm_func()
 * The PvP guard (M19 U19.2's duels, wild zone and matches): whether, and
 * how far, @attacker may harm @victim now.
 * Returns: what is allowed
 */
typedef LfServerHarm (*LfServerHarmFunc)(LfServerWorld *world,
                                         const gchar   *attacker,
                                         const gchar   *victim,
                                         LfWorldAction  action,
                                         gpointer       user_data);

/**
 * lf_server_world_set_harm_func:
 * @self: an #LfServerWorld
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   the guard, %NULL for none (every attack on a player is refused: the
 *   realm has no PvP)
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 * Sets the guard of shots, spells (and, through the same world action
 * API, blows) aimed at players (M17 U17.5).  An allowed harm hurts with
 * the classic rules; #LfServerWorld::player-harmed tells the guard's
 * owner what happened.
 */
void
lf_server_world_set_harm_func(
	LfServerWorld    *self,
	LfServerHarmFunc  func,
	gpointer          user_data,
	GDestroyNotify    destroy
);

/**
 * lf_server_world_set_enemies:
 * @self: an #LfServerWorld
 * @catalog: (nullable): the enemy definitions (the server's session's);
 *   %NULL for the built-in tables (no careers from CLASS*.CFG)
 * The classic definitions of the rooms' foes (U17.5): a foe whose
 * mobile id the catalog knows fights with Daggerfall's formulas (to-hit,
 * damage, armour, up to three attacks of a monster), shoots when it has
 * ranged combat and casts its spells; one it does not know keeps the
 * plan's dice.  Rooms already running keep their bodies.
 */
void
lf_server_world_set_enemies(
	LfServerWorld  *self,
	LfEnemyCatalog *catalog
);

/**
 * lf_server_world_get_enemies:
 * @self: an #LfServerWorld
 * Returns: (transfer none): the enemy definitions in use (the built-in
 *   ones until set)
 */
LfEnemyCatalog *
lf_server_world_get_enemies(LfServerWorld *self);

/**
 * lf_server_world_set_magic:
 * @self: an #LfServerWorld
 * @magic: (nullable): a magic system with SPELLS.STD (the server's
 *   session's); %NULL: spellcasting foes have no spells and players'
 *   spells resolve in the built-in effect registry
 * The standard spells spellcasting foes are given
 * (lf_enemy_spells_assign()) and the effect registry spells are priced
 * and run in (U17.5).
 */
void
lf_server_world_set_magic(
	LfServerWorld *self,
	LfMagic       *magic
);

/**
 * lf_server_world_set_room_source:
 * @self: an #LfServerWorld
 * @source: (nullable): where room plans come from; %NULL: rooms hold
 *   nothing (as in M16)
 * Rooms already running keep their plan; the next room to open asks
 * @source.
 */
void
lf_server_world_set_room_source(
	LfServerWorld      *self,
	LfServerRoomSource *source
);

/**
 * lf_server_world_get_room_source:
 * @self: an #LfServerWorld
 * Returns: (transfer none) (nullable): the room source
 */
LfServerRoomSource *
lf_server_world_get_room_source(LfServerWorld *self);

/**
 * lf_server_world_set_item_templates:
 * @self: an #LfServerWorld
 * @templates: (nullable): the item templates of the server's own data
 * With templates, every item a client brings (an import) must parse
 * with lf_item_new_from_state() and its name and value are taken from
 * the parsed item, never from the client.
 */
void
lf_server_world_set_item_templates(
	LfServerWorld       *self,
	LfItemTemplateTable *templates
);

/**
 * lf_server_world_set_maps:
 * @self: an #LfServerWorld
 * @maps: (nullable): MAPS.BSA with CLIMATE.PAK of the server's own data
 * With the map the server plans every online fast journey itself (the
 * classic travel time and cost from the player's authoritative map
 * pixel, the ambush roll when `travel-encounters` is on); without it a
 * journey's minutes are the client's, checked against the shortest
 * time the distance allows, and nothing is charged.
 */
void
lf_server_world_set_maps(
	LfServerWorld *self,
	LfMapsFile    *maps
);

/**
 * lf_server_world_get_weather:
 * @self: an #LfServerWorld
 * @slots: (out caller-allocates) (array fixed-size=6): the realm day's
 *   six climate weathers (#LfWeatherType values)
 * Returns: the realm day they belong to (world seconds / 86400), -1
 *   before the first roll
 */
gint64
lf_server_world_get_weather(
	LfServerWorld *self,
	guint8        *slots
);

/**
 * lf_server_world_set_seed:
 * @self: an #LfServerWorld
 * @seed: the seed of the server's combat dice (tests replay fights)
 */
void
lf_server_world_set_seed(
	LfServerWorld *self,
	guint32        seed
);

/**
 * lf_server_world_check_plan:
 * @plan: a room plan
 * @error: return location for a #GError
 * Checks every field of a plan (lf_server_room_source_build_plan()):
 * the types, ids nonzero and unique across foes, doors and containers, finite
 * positions, health of 1 .. 100000, damage minimum at most the maximum,
 * armor at most 95, at most 256 foes, doors and containers and 64 items
 * each.
 * Returns: %TRUE when the plan is good
 */
gboolean
lf_server_world_check_plan(
	GVariant  *plan,
	GError   **error
);

/**
 * lf_server_world_is_room_run:
 * @self: an #LfServerWorld
 * @key: a room key
 * Returns: whether the server runs foes, doors or loot in that room now
 */
gboolean
lf_server_world_is_room_run(
	LfServerWorld *self,
	const gchar   *key
);

/**
 * lf_server_world_describe_room:
 * @self: an #LfServerWorld
 * @key: a room key
 * A snapshot of a running room for administrators and tests: "foes"
 * a(usbuddd) (id, name, alive, health, x, y, z), "doors" a(ubb) (id,
 * open, locked), "containers" a(usuu) (id, name, gold, items; the
 * bodies of slain foes count as containers with the foe's id), "players"
 * u.
 * Returns: (transfer full) (nullable): the snapshot (a{sv}), %NULL when
 *   the room does not run
 */
GVariant *
lf_server_world_describe_room(
	LfServerWorld *self,
	const gchar   *key
);

/**
 * lf_server_world_get_entity_id:
 * @self: an #LfServerWorld
 * @key: a running room
 * @object_id: a foe, door or container id of its plan
 * Returns: the realm-wide replicated entity id, 0 when unknown
 */
guint64
lf_server_world_get_entity_id(
	LfServerWorld *self,
	const gchar   *key,
	guint32        object_id
);

/* --- the realm clock and scheduled events --- */

/**
 * lf_server_world_get_world_seconds:
 * @self: an #LfServerWorld
 * Returns: the realm clock: seconds since year 0 of the 3rd era
 */
guint64
lf_server_world_get_world_seconds(LfServerWorld *self);

/**
 * lf_server_world_set_world_seconds:
 * @self: an #LfServerWorld
 * @seconds: the new realm time
 * Sets the realm clock and tells every player.
 */
void
lf_server_world_set_world_seconds(
	LfServerWorld *self,
	guint64        seconds
);

/**
 * lf_server_world_advance:
 * @self: an #LfServerWorld
 * @seconds: real seconds
 * Runs the world as if @seconds of real time passed (tests; the server
 * ticks it itself): the clock, the rooms, rest, respawns and the mail.
 */
void
lf_server_world_advance(
	LfServerWorld *self,
	gdouble        seconds
);

/**
 * lf_server_world_schedule:
 * @self: an #LfServerWorld
 * @name: the event's name (1 .. 64 bytes)
 * @period: game seconds between occurrences (at least 60)
 * @offset: game seconds of the first occurrence after year 0, modulo
 *   @period
 * @announce: tell every player when it comes due
 * Schedules a repeating realm event on the realm clock: every time the
 * clock passes offset + N * period, #LfServerWorld::event-due fires
 * with N (and, with @announce, every player gets a scheduled event).
 * Rescheduling a name replaces it.  Not stored: the event system that
 * owns it schedules it at start.
 * Returns: %FALSE for a bad name or period
 */
gboolean
lf_server_world_schedule(
	LfServerWorld *self,
	const gchar   *name,
	guint64        period,
	guint64        offset,
	gboolean       announce
);

/**
 * lf_server_world_unschedule:
 * @self: an #LfServerWorld
 * @name: a scheduled event
 * Returns: %TRUE when it was scheduled
 */
gboolean
lf_server_world_unschedule(
	LfServerWorld *self,
	const gchar   *name
);

/**
 * lf_server_world_skip_wall_clock:
 * @self: an #LfServerWorld
 * @seconds: Unix seconds to move on
 *
 * Moves the world's wall clock (what receipts, mail, respawns and the
 * raids' weekly lockouts read) on by @seconds without running a tick:
 * the tests' and administrators' way across a week.  The realm clock
 * of game time is not moved (lf_server_world_set_world_seconds()).
 */
void
lf_server_world_skip_wall_clock(
	LfServerWorld *self,
	guint64        seconds
);

/* --- receipts --- */

/**
 * lf_server_world_sign:
 * @self: an #LfServerWorld
 * @kind: what the receipt is for ("import", "take", ...)
 * @body: the canonical body ("key=value;...")
 * Returns: (transfer full): a new receipt (%LF_WORLD_RECEIPT_TYPE) with
 *   the next serial, the time and the HMAC-SHA256 of the rest
 */
GVariant *
lf_server_world_sign(
	LfServerWorld *self,
	const gchar   *kind,
	const gchar   *body
);

/**
 * lf_server_world_verify:
 * @self: an #LfServerWorld
 * @receipt: a receipt
 * @error: return location for a #GError
 * Checks a receipt's MAC against the server's key (in constant time).
 * Returns: %TRUE when the server signed exactly this receipt;
 *   %FALSE with %LF_ERROR_INVALID_DATA for a malformed or forged one
 */
gboolean
lf_server_world_verify(
	LfServerWorld  *self,
	GVariant       *receipt,
	GError        **error
);

/* --- realm characters --- */

/**
 * lf_server_world_get_character:
 * @self: an #LfServerWorld
 * @account: an account
 * The realm character of a playing account, or the stored one.
 * Returns: (transfer full) (nullable): its "character" section (a{sv},
 *   the stored layout) with "items" a(tsyuay) added, %NULL when the
 *   account has none
 */
GVariant *
lf_server_world_get_character(
	LfServerWorld *self,
	const gchar   *account
);

/**
 * lf_server_world_get_renown:
 * @self: an #LfServerWorld
 * @account: an account
 * Returns: the realm character's renown (0 without one)
 */
gint
lf_server_world_get_renown(
	LfServerWorld *self,
	const gchar   *account
);

/**
 * lf_server_world_add_renown:
 * @self: an #LfServerWorld
 * @account: a playing account
 * @delta: renown to add (or take; it never falls below zero)
 * @reason: (nullable): why, told to the player
 * For the event systems (world quests, bosses): renown is realm-wide
 * and only the server changes it.
 * Returns: %FALSE when @account is not playing
 */
gboolean
lf_server_world_add_renown(
	LfServerWorld *self,
	const gchar   *account,
	gint           delta,
	const gchar   *reason
);

/**
 * lf_server_world_give_gold:
 * @self: an #LfServerWorld
 * @account: a playing account
 * @gold: gold to give the realm character
 * @reason: (nullable): the receipt's reason
 * For the event systems (rewards).  Signs a receipt.
 * Returns: %FALSE when @account is not playing
 */
gboolean
lf_server_world_give_gold(
	LfServerWorld *self,
	const gchar   *account,
	guint          gold,
	const gchar   *reason
);

/**
 * LfServerWorld::event-due:
 * @world: the #LfServerWorld
 * @name: the scheduled event
 * @occurrence: which occurrence (offset + occurrence * period)
 * A scheduled event came due on the realm clock.
 */

/**
 * LfServerWorld::foe-died:
 * @world: the #LfServerWorld
 * @room: the room key
 * @object_id: the foe's id in the room's plan
 * @killer: the account of the killing blow
 * A foe of a server-run room fell.
 */

/**
 * LfServerWorld::encounter:
 * @world: the #LfServerWorld
 * @room: the exterior room key
 * @id: the foe's plan id
 * @mobile: its mobile id
 * @account: the player it appeared for
 * The gaps pass G1: the realm rolled a random encounter outside.
 */

/**
 * LfServerWorld::player-died:
 * @world: the #LfServerWorld
 * @account: the account
 * @room: the room key
 * A player died in a server-run room.
 */

/**
 * LfServerWorld::player-harmed:
 * @world: the #LfServerWorld
 * @attacker: the account that harmed
 * @victim: the account harmed
 * @action: the #LfWorldAction (shoot, cast or attack)
 * @damage: the health it took
 * @down: whether the victim fell (died for a lethal harm, was left on
 *   one point for a yield)
 * A player's shot or spell (U17.5) hurt another player, as the harm
 * guard (lf_server_world_set_harm_func()) allowed.
 */

/* ------------------------------------------------------------------ */
/* The gaps pass G1: server-run exteriors                             */

/**
 * LfServerFoeMaker:
 * @mobile: the encounter's mobile id
 * @level: the level of the player it appeared for
 * @id: the plan id the foe must have
 * @at: (array fixed-size=3): where it stands, in the room's frame
 * @user_data: data given to lf_server_world_set_foe_maker()
 * Makes the plan entry of an exterior encounter's foe (the server's
 * session: lf_server_session_source_make_foe()).
 * Returns: (transfer floating) (nullable): an a{sv} entry of a plan's
 *   "foes", %NULL when the mobile cannot be made
 */
typedef GVariant *(*LfServerFoeMaker)(gint           mobile,
                                      guint          level,
                                      guint32        id,
                                      const gdouble *at,
                                      gpointer       user_data);

/**
 * lf_server_world_set_foe_maker:
 * @self: an #LfServerWorld
 * @maker: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   the maker, %NULL for the enemy catalog alone (classic level and
 *   health, nothing carried)
 * @user_data: data for @maker
 * @destroy: (nullable): frees @user_data
 * The gaps pass G1: who makes the foes of exterior encounters.
 */
void
lf_server_world_set_foe_maker(
	LfServerWorld    *self,
	LfServerFoeMaker  maker,
	gpointer          user_data,
	GDestroyNotify    destroy
);

/**
 * lf_server_world_get_ground:
 * @self: an #LfServerWorld
 * @key: a running room
 * @x: X in the room's frame
 * @z: Z in the room's frame
 * @out_height: (out): the ground's height there
 * The gaps pass G1: the ground of a running exterior from its plan's
 * grid ("heights", bilinear).
 * Returns: %TRUE when the room runs and has a ground grid
 */
gboolean
lf_server_world_get_ground(
	LfServerWorld *self,
	const gchar   *key,
	gdouble        x,
	gdouble        z,
	gdouble       *out_height
);

/**
 * lf_server_world_spawn_encounter:
 * @self: an #LfServerWorld
 * @account: a playing account in a running exterior
 * @mobile: the foe's mobile id
 * @error: return location for a #GError
 * The gaps pass G1: stands one encounter foe of @mobile for @account,
 * as a spawn minute's roll would (tests, mods, the console).
 * Returns: %TRUE when it stands
 */
gboolean
lf_server_world_spawn_encounter(
	LfServerWorld  *self,
	const gchar    *account,
	gint            mobile,
	GError        **error
);

/**
 * lf_server_world_check_step:
 * @self: an #LfServerWorld
 * @key: the room the step is in
 * @from: (array fixed-size=3): where the player stood
 * @to: (array fixed-size=3): where the step ends
 * The gaps pass G1 (U16.1): whether a player's step agrees with the
 * room's walk data where the realm runs the room: with a walk mesh the
 * step at %LF_SERVER_WORLD_STEP_HEIGHT passes no wall and no shut door;
 * outside, it does not sink further below the ground than
 * %LF_SERVER_WORLD_UNDERGROUND.  A room the realm does not run passes.
 * Returns: %TRUE when the step stands
 */
gboolean
lf_server_world_check_step(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to
);

/**
 * lf_server_world_claim_body:
 * @self: an #LfServerWorld
 * @account: the playing account that skins
 * @body: the body's replicated entity id, 0 when not named
 * @mobiles: (nullable) (element-type gint): the mobile ids the corpse
 *   node skins
 * @reach: how far the body may lie from the player
 * @message: (out) (transfer none): why it is refused
 * The gaps pass G1 (M18): in a room the realm runs the bodies are the
 * realm's: a skinning must name a slain foe of the room within @reach,
 * of a mobile in @mobiles, not skinned since it fell (it is marked
 * skinned).  In a room the realm does not run the beasts are the game's
 * own and nothing is checked.
 * Returns: %TRUE when the skinning may go on
 */
gboolean
lf_server_world_claim_body(
	LfServerWorld  *self,
	const gchar    *account,
	guint64         body,
	GArray         *mobiles,
	gdouble         reach,
	const gchar   **message
);

G_END_DECLS

#endif /* LF_SERVER_WORLD_H */

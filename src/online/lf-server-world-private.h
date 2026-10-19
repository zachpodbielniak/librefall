/*
 * lf-server-world-private.h - how the server makes and drives its
 * shared world
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.  Not installed, not scanned.
 */

#ifndef LF_SERVER_WORLD_PRIVATE_H
#define LF_SERVER_WORLD_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_server_world_new:
 * The shared world of @server (borrowed: the server owns it): reads the
 * realm clock and the receipt counter from the store and loads (or
 * creates, mode 0600) the receipt key.  It follows the server's
 * "player-joined", "player-left" and "room-opened" signals.
 */
LfServerWorld *
lf_server_world_new(
	LfServer  *server,
	GError   **error
);

/* the world messages (and U16.3's loot inside a server-run room) */
gboolean
lf_server_world_handle(
	LfServerWorld *self,
	const gchar   *account,
	guint          opcode,
	GVariant      *payload
);

/* one fixed tick of @step seconds */
void
lf_server_world_tick(
	LfServerWorld *self,
	gdouble        step
);

/* writes the clock, the counters, every character and every room memory */
gboolean
lf_server_world_save(
	LfServerWorld  *self,
	GError        **error
);

/* the gaps unit: a letter from @from (an account, "" for the realm) named
 * @from_name, with @gold, into @account's mailbox at once (an offline
 * whisper is one); the recipient hears of it when next online; the same
 * refusals as lf_server_world_send_realm_mail() */
gboolean
lf_server_world_send_letter(
	LfServerWorld  *self,
	const gchar    *account,
	const gchar    *from,
	const gchar    *from_name,
	const gchar    *subject,
	const gchar    *text,
	guint           gold,
	GError        **error
);

/* U19.1: a letter of the realm with @gold for a stored character (a
 * reward of a player who was away); FALSE with @error for a guest, a
 * full mailbox or the store failing */
gboolean
lf_server_world_send_realm_mail(
	LfServerWorld  *self,
	const gchar    *account,
	const gchar    *subject,
	const gchar    *text,
	guint           gold,
	GError        **error
);

/* M19 integration: the room @key's memory is deleted and never written
 * again (a closed group finder instance) */
void
lf_server_world_forget_room(
	LfServerWorld *self,
	const gchar   *key
);

/* U19.1: writes the memory of every running room (the server stops) */
void
lf_server_world_save_rooms(LfServerWorld *self);

/* --- U17.3: what the server's bots read and set --- */

/* a foe of a running room (strings borrowed for the call) */
typedef struct {
	guint32      id;
	guint64      entity;
	const gchar *name;
	gboolean     alive;
	guint        health;
	guint        max_health;
	guint        level;
	gdouble      pos[3];
	gdouble      yaw;
	const gchar *target;       /* the account it fights, NULL */
	/* the gaps unit G5: its blow (a gate plane's Daedra scale with the raid) */
	guint        damage_min;
	guint        damage_max;
	guint        rank;         /* its LfFoeRank, its LfFoeAffix bits */
	guint        affixes;
} LfServerFoeView;

typedef struct {
	guint64      id;
	const gchar *name;
	guint32      value;
} LfServerItemView;

/* a container, or a slain foe's body (body: the foe's id), with loot */
typedef struct {
	guint64                 entity;
	guint32                 body;
	const gchar            *name;
	gdouble                 pos[3];
	guint                   gold;
	guint                   n_items;
	const LfServerItemView *items;
} LfServerPileView;

typedef void (*LfServerFoeFunc)  (const LfServerFoeView  *foe,
                                  gpointer                user_data);
typedef void (*LfServerPileFunc) (const LfServerPileView *pile,
                                  gpointer                user_data);

/* every foe of the running room @key; FALSE when it does not run */
gboolean
lf_server_world_foreach_foe(
	LfServerWorld   *self,
	const gchar     *key,
	LfServerFoeFunc  func,
	gpointer         user_data
);

/* every pile with gold or items of the running room @key */
gboolean
lf_server_world_foreach_pile(
	LfServerWorld    *self,
	const gchar      *key,
	LfServerPileFunc  func,
	gpointer          user_data
);

typedef struct {
	guint     level;
	guint     health;
	guint     max_health;
	guint     magicka;
	guint     max_magicka;
	gboolean  dead;
	gboolean  resting;
	guint64   last_target;     /* the entity of the foe last struck */
	guint     gold;
	guint     kills;
	guint     deaths;
	guint     items;
} LfServerVitals;

/* a playing realm character's vitals; FALSE when @account is not playing */
gboolean
lf_server_world_get_vitals(
	LfServerWorld  *self,
	const gchar    *account,
	LfServerVitals *out
);

/*
 * lf_server_world_shape_guest:
 * Gives a guest's realm character (a bot's) its class, level, health,
 * spell points and attributes (8, or NULL to keep them).  Refused for
 * a stored character.
 */
gboolean
lf_server_world_shape_guest(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *class_name,
	guint          level,
	guint          max_health,
	guint          max_magicka,
	const guint8  *attributes
);

/* the world's clock (monotonic µs, moved on by lf_server_world_advance()) */
gint64
lf_server_world_now_us(LfServerWorld *self);

/* the account the foe @entity of the running room @key fights, NULL */
const gchar *
lf_server_world_get_foe_target(
	LfServerWorld *self,
	const gchar   *key,
	guint64        entity
);

/* the foe @entity of the running room @key; FALSE when unknown */
gboolean
lf_server_world_get_foe(
	LfServerWorld   *self,
	const gchar     *key,
	guint64          entity,
	LfServerFoeView *out
);

/* where players of the running room @key start; FALSE when it does not run */
gboolean
lf_server_world_get_spawn(
	LfServerWorld *self,
	const gchar   *key,
	gdouble       *out_position
);

/* --- U17.5: what bots need of the rooms' geometry and combat --- */

/*
 * lf_server_world_find_path:
 * A path over the running room @key's walk mesh from @from to @to (feet,
 * three doubles each), crossing closed and locked doors (a bot opens,
 * picks or bashes them) but never magically held ones.  *@out_has_level tells whether the room has a
 * baked walk mesh at all (without one: walk straight).  Returns the
 * points (three floats each, *@n_points of them), NULL without a mesh
 * or a way.
 */
gfloat *
lf_server_world_find_path(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to,
	guint         *n_points,
	gboolean      *out_has_level
);

/* the gaps unit (G2): the speed factor of the leg @from .. @to in the
 * room @key (lf_server_combat_leg_factor(): a ladder is climbed, water
 * swum slower; 1 without a mesh) */
gdouble
lf_server_world_leg_factor(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to
);

/* whether the straight walk from @from to @to stays on the room's walk
 * mesh through open doors (TRUE without a mesh) */
gboolean
lf_server_world_can_walk(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to
);

/* whether an eye at @from sees the chest at @to in the room (TRUE
 * without a mesh) */
gboolean
lf_server_world_sees(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to
);

/* the first closed door the segment @from .. @to passes through (its
 * entity, and whether it is locked) when it is within melee-reach of
 * @from; 0 for none (or while it is further) */
guint64
lf_server_world_door_on_way(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to,
	gboolean      *out_locked
);

/*
 * lf_server_world_equip_guest:
 * Gives a guest's realm character (a bot's) its skills (35, NULL to keep
 * them) and a worn iron weapon of @weapon_template (-1 for none; a bow
 * comes with @arrows arrows) from the item templates.  FALSE for a
 * stored character, or when a weapon was asked for and the realm reads
 * no items.
 */
gboolean
lf_server_world_equip_guest(
	LfServerWorld *self,
	const gchar   *account,
	gint           weapon_template,
	guint          arrows,
	const guint8  *skills
);

/* sets the skills (35) of a playing realm character, stored or a guest
 * (the tests' fighters against classic bodies); FALSE when not playing */
gboolean
lf_server_world_set_skills(
	LfServerWorld *self,
	const gchar   *account,
	const guint8  *skills
);

/* the spell points the realm character's cast of @spell costs, -1 when
 * it does not play or the spell does not parse */
gint
lf_server_world_spell_cost(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *spell
);

/* the arrows the playing realm character carries (0 without a worn bow) */
guint
lf_server_world_count_arrows(
	LfServerWorld *self,
	const gchar   *account
);

/* whether @to is in the walk mesh region of @from (both snapped to the
 * floor; doors do not split regions); TRUE without a mesh */
gboolean
lf_server_world_reachable(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to
);

/* what the realm's combat did since it started (U17.5; tests and the
 * real-data smoke) */
typedef struct {
	guint64 levels;          /* walk and sight meshes made */
	guint64 paths;           /* paths foes asked for */
	guint64 paths_failed;    /* ... that found no way */
	guint64 doors_opened;    /* doors foes opened on their way */
	guint64 player_shots;    /* arrows players (and bots) loosed */
	guint64 player_casts;    /* spells players (and bots) cast */
	guint64 foe_shots;       /* arrows foes loosed */
	guint64 foe_casts;       /* spells foes cast */
	guint64 missile_hits;    /* arrows and spells that struck */
	guint64 missile_misses;  /* ... that missed (moved, out of sight) */
	guint64 foe_kills;       /* foes slain */
	guint64 refusals;        /* world actions refused */
	/* the gaps unit (M15 .. M17) */
	guint64 skills_raised;   /* skill points realm characters gained */
	guint64 damage_hooked;   /* amounts a damage handler changed */
	guint64 strafes;         /* sidesteps of foes with the enhanced tactics */
	guint64 retreats;        /* foes that fell back hurt */
	guint64 landed_shots;    /* shots and casts the game's own flight had landed */
	guint64 flights;         /* steps flying foes flew straight off the walk mesh */
	/* the gaps unit (G2) */
	guint64 climbs;          /* steps foes took on ladders */
	guint64 swims;           /* steps foes swam */
	/* the gaps unit G5 */
	guint64 crimes;          /* crimes the realm's law saw (realm-law) */
} LfServerCombatStats;

void
lf_server_world_get_combat_stats(
	LfServerWorld       *self,
	LfServerCombatStats *out
);

/* the walk and sight mesh of the running room @key (NULL: none yet) */
LrgNavLevel *
lf_server_world_get_room_level(
	LfServerWorld *self,
	const gchar   *key
);

/* --- M18: the realm character as the market's item authority
 * (LfServerCharacterAuthority); every function acts on a playing,
 * non-guest account only --- */

/* the most of one material a realm character holds */
#define LF_SERVER_WORLD_MAX_MATERIALS (G_GINT64_CONSTANT(1000000))

/* whether the realm character is imported: its items and gold are the
 * server's, the market claims from and releases to it */
gboolean
lf_server_world_holds_goods(
	LfServerWorld *self,
	const gchar   *account
);

/* whether the realm character's crafts were imported: its materials are
 * the server's */
gboolean
lf_server_world_holds_materials(
	LfServerWorld *self,
	const gchar   *account
);

/* the realm's stored state (a{sv}, full reference) of the item the
 * realm character holds with @state's uid and template, its realm id in
 * @out_id; NULL with LF_ERROR_NOT_FOUND (not held, or worn) or
 * LF_ERROR_INVALID_DATA (no uid or template) */
GVariant *
lf_server_world_find_item(
	LfServerWorld  *self,
	const gchar    *account,
	GVariant       *state,
	guint64        *out_id,
	GError        **error
);

/* takes the item @id out of the realm character (saved, the character
 * message sent) */
gboolean
lf_server_world_remove_item(
	LfServerWorld *self,
	const gchar   *account,
	guint64        id
);

/* puts an item into the imported realm character (a new realm id) */
gboolean
lf_server_world_add_item(
	LfServerWorld *self,
	const gchar   *account,
	GVariant      *state,
	const gchar   *name,
	guint8         tier,
	guint32        value
);

/* takes gold from the imported realm character; LF_ERROR_NOT_FOUND when
 * it cannot pay */
gboolean
lf_server_world_take_gold(
	LfServerWorld  *self,
	const gchar    *account,
	gint64          gold,
	GError        **error
);

gboolean
lf_server_world_add_gold(
	LfServerWorld *self,
	const gchar   *account,
	gint64         gold
);

/* the realm character's count of a material resource ("m-MATERIAL-TIER"),
 * -1 when the account is not playing */
gint64
lf_server_world_get_materials(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *resource
);

/* takes materials from a realm character with imported crafts;
 * LF_ERROR_NOT_FOUND when it does not hold that many */
gboolean
lf_server_world_take_materials(
	LfServerWorld  *self,
	const gchar    *account,
	const gchar    *resource,
	gint64          count,
	GError        **error
);

gboolean
lf_server_world_add_materials(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *resource,
	gint64         count
);

/* the once-only crafts import: @materials (a{sx} of resources, nullable)
 * become the realm character's, the character marked, a "crafts-import"
 * receipt signed.  LF_ERROR_NOT_ALLOWED for a guest or a second import,
 * LF_ERROR_INVALID_DATA for a bad stack (nothing changes) */
gboolean
lf_server_world_import_crafts(
	LfServerWorld  *self,
	const gchar    *account,
	GVariant       *materials,
	GError        **error
);

/* the gaps unit: lf_server_world_import_crafts() with another record
 * (@with_kind, @with_name, @with_sections: transfer floating, nullable)
 * written in the same store transaction as the character: exactly once,
 * all or none; nothing changes in memory when the write fails */
gboolean
lf_server_world_import_crafts_with(
	LfServerWorld       *self,
	const gchar         *account,
	GVariant            *materials,
	LfServerRecordKind   with_kind,
	const gchar         *with_name,
	GVariant            *with_sections,
	GError             **error
);

/* whether the account's playing realm character imported its crafts */
gboolean
lf_server_world_crafts_imported(
	LfServerWorld *self,
	const gchar   *account
);

/* --- U19.2: what PvP needs of the world --- */

/*
 * G1 (U17.1): the guilds' travel benefits for a realm character's guilds
 * @guilds (a(sus): guild, rank, title, G4's "guilds" section) in the
 * region @region (-1 unknown): with @options it sets the free passage on
 * ships and the free tavern rooms; with @minutes >= 0 (and @options
 * NULL) it returns the trip's minutes the temples shorten.
 */
typedef gint (*LfServerGuildTravelFunc)(GVariant        *guilds,
                                        gint             region,
                                        LfTravelOptions *options,
                                        gint             minutes,
                                        gpointer         user_data);

/* G1: who reads the guilds' travel benefits (the server's session:
 * lf_server_session_source_guild_travel()); NULL: none */
void
lf_server_world_set_guild_travel_func(
	LfServerWorld           *self,
	LfServerGuildTravelFunc  func,
	gpointer                 user_data,
	GDestroyNotify           destroy
);

/* G1 (U17.1): the journey options the realm knows of @account at the
 * pixel (@from_x, @from_y): the horse and cart its realm items hold, the
 * ship it brought, its guilds' free passage and rooms */
void
lf_server_world_journey_options(
	LfServerWorld   *self,
	const gchar     *account,
	gint             from_x,
	gint             from_y,
	LfTravelOptions *options
);

/* G1 (U16.1): how near (horizontally) an entrance of a dungeon's or a
 * building's plan an arrival through its door must stand */
#define LF_SERVER_WORLD_ENTRANCE_REACH (3.0)

/* G1 (U16.1): how far round a town's area an arrival outside may stand
 * (a block: fast travel puts the traveller at a side of the town) */
#define LF_SERVER_WORLD_TOWN_MARGIN (110.0)

/*
 * G1 (U16.1): an arrival the realm can place.  Into a dungeon or a
 * building the realm runs, from the exterior of its pixel (its door):
 * within LF_SERVER_WORLD_ENTRANCE_REACH of one of the plan's entrances
 * (its start and enter markers, its arrival), else the nearest one.  Out
 * into a realm-run exterior after a journey the realm decided (@journey)
 * or from a building or dungeon of the same pixel: inside the pixel by
 * its town (within LF_SERVER_WORLD_TOWN_MARGIN of the plan's town area)
 * and on the ground, else the plan's spawn.  Every other arrival (a log
 * in, a spell's teleport, a custom interior, a room the realm does not
 * run) stays the client's.  Returns TRUE when @position was replaced.
 */
gboolean
lf_server_world_settle_arrival(
	LfServerWorld *self,
	const gchar   *previous,
	const gchar   *key,
	gboolean       journey,
	gdouble       *position
);

/* G1 (U16.1): whether @account may arrive in the room @key where it
 * stands, because the realm decided a journey there (within a minute);
 * the allowance is used up */
gboolean
lf_server_world_take_arrival(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *key
);

/* the world's Unix time (moved on by lf_server_world_advance()) */
gint64
lf_server_world_now_unix(LfServerWorld *self);

/* a realm character's PvP record (character v5; v3 on the U19.2 branch) */
typedef struct {
	guint honor;
	guint kills;
	guint deaths;
	guint duels_won;
	guint duels_lost;
	guint matches_won;
	guint matches_lost;
	guint matches_drawn;
} LfServerPvpTally;

/*
 * lf_server_world_get_pvp_tally:
 * A playing character's tally and titles (@out_titles: transfer full,
 * NULL-terminated, optional); FALSE when @account is not playing.
 */
gboolean
lf_server_world_get_pvp_tally(
	LfServerWorld     *self,
	const gchar       *account,
	LfServerPvpTally  *out,
	gchar           ***out_titles
);

/*
 * lf_server_world_add_pvp_tally:
 * Adds @delta (and @title, when the character lacks it) to the realm
 * character of @account: in memory while it plays, else to its stored
 * record (a season's rewards reach players who are away).  Guests and
 * bots keep nothing.  FALSE with @error when a stored record cannot be
 * read or written (it is never replaced).
 */
gboolean
lf_server_world_add_pvp_tally(
	LfServerWorld           *self,
	const gchar             *account,
	const LfServerPvpTally  *delta,
	const gchar             *title,
	GError                 **error
);

typedef enum {
	LF_SERVER_STRIKE_REFUSED,   /* the world told the attacker why */
	LF_SERVER_STRIKE_MISSED,
	LF_SERVER_STRIKE_HIT,
	LF_SERVER_STRIKE_DOWN       /* the victim fell (lethal) or yielded */
} LfServerStrike;

/*
 * lf_server_world_strike_player:
 * One blow of @account at the player @victim with the world's rules
 * (both alive and playing in the same room, melee-reach,
 * attack-interval, the server's dice; a tenth of the blows miss).  With
 * @lethal the victim may fall to 0 (the caller then calls
 * lf_server_world_pvp_died()); without, the victim keeps 1 point and
 * the blow that would have felled it is DOWN (a duel's yield).
 */
LfServerStrike
lf_server_world_strike_player(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *victim,
	gboolean       lethal,
	guint         *out_damage
);

/*
 * lf_server_world_strike_object:
 * One blow of @account at a match object of its room at @position (a
 * siege gate): reach, interval and the dice as for a player; the caller
 * takes the damage off the object.
 */
LfServerStrike
lf_server_world_strike_object(
	LfServerWorld *self,
	const gchar   *account,
	const gdouble *position,
	const gchar   *name,
	guint64        entity,
	guint         *out_damage
);

/*
 * lf_server_world_pvp_died:
 * @victim fell to @killer (an account): dead, no gold or renown lost,
 * the "died" event, LfServerWorld::player-died; it stands again after
 * @respawn_seconds (where lf_server_pvp_get_respawn() says, else as
 * after any death), or never by itself with a negative value (an
 * arena's fallen wait for lf_server_world_revive()).
 */
void
lf_server_world_pvp_died(
	LfServerWorld *self,
	const gchar   *victim,
	const gchar   *killer,
	gdouble        respawn_seconds
);

/* stands @account again (alive, full health and spell points when
 * @full, else half); FALSE when not playing */
gboolean
lf_server_world_revive(
	LfServerWorld *self,
	const gchar   *account,
	gboolean       full
);

/* a "refused" world event to @account (the answer bots count) */
void
lf_server_world_refuse(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *why
);

/* --- M19: what the raids (lf-server-raids.c) read and set --- */

/*
 * A provider of foes: called when a room opens (and its sim is built)
 * with the room's key, it returns an aa{sv} of plan entries (floating or
 * full reference; see "Room plans" in docs/online/world.org) to stand in
 * the room, or NULL.  Entries with "transient" TRUE are never
 * remembered in the room's memory and never respawn.
 */
typedef GVariant *(*LfServerFoeProvider) (const gchar *key,
                                          gpointer     user_data);

void
lf_server_world_add_foe_provider(
	LfServerWorld       *self,
	LfServerFoeProvider  func,
	gpointer             user_data,
	GDestroyNotify       destroy
);

/* takes a provider away again (its owner goes) */
void
lf_server_world_remove_foe_provider(
	LfServerWorld       *self,
	LfServerFoeProvider  func,
	gpointer             user_data
);

/*
 * Stands @foes (an aa{sv} of plan entries, floating reference consumed)
 * in the running room @key now: an open room that plans nothing runs
 * from now on; a room nobody has open is left to the providers.  The
 * whole list is refused (LF_ERROR_INVALID_DATA) when a plan check fails
 * or an id is taken.
 */
gboolean
lf_server_world_add_foes(
	LfServerWorld  *self,
	const gchar    *key,
	GVariant       *foes,
	GError        **error
);

/* takes a foe out of the running room (its body does not remain) */
gboolean
lf_server_world_remove_foe(
	LfServerWorld *self,
	const gchar   *key,
	guint32        id
);

/* new maximum health and damage of a living foe: its wounds keep their share */
gboolean
lf_server_world_rescale_foe(
	LfServerWorld *self,
	const gchar   *key,
	guint32        id,
	guint          max_health,
	guint          damage_min,
	guint          damage_max
);

/* a living foe back to full health, forgetting who hurt it and who it fights */
gboolean
lf_server_world_heal_foe(
	LfServerWorld *self,
	const gchar   *key,
	guint32        id
);

/* the foe @id of the running room @key (strings borrowed for the call) */
gboolean
lf_server_world_find_foe(
	LfServerWorld   *self,
	const gchar     *key,
	guint32          id,
	LfServerFoeView *out
);

/* a world event to one playing account */
void
lf_server_world_notify(
	LfServerWorld    *self,
	const gchar      *account,
	LfWorldEventKind  kind,
	guint64           entity,
	const gchar      *name,
	const gchar      *text,
	gint              number
);

/* a world event to every playing person (bots are not told) */
void
lf_server_world_broadcast(
	LfServerWorld    *self,
	LfWorldEventKind  kind,
	guint64           entity,
	const gchar      *name,
	const gchar      *text,
	gint              number
);

/*
 * Pays a reward to a playing account: @gold into the realm character and
 * @items (an a(syuay) of plan items, floating reference consumed, may be
 * NULL) into its inventory, each with a signed "reward" receipt naming
 * @reason.  A dead player is paid as well.  FALSE when the account is
 * not playing (nothing paid), or the items are not a(syuay).
 */
gboolean
lf_server_world_grant_reward(
	LfServerWorld *self,
	const gchar   *account,
	guint          gold,
	GVariant      *items,
	const gchar   *reason
);

/*
 * A provider of one more section of the world record (a{sv}, floating
 * reference) written with every save of the world; its owner reads it
 * back from the store itself when it starts (the raids' "raids").
 */
typedef GVariant *(*LfServerSectionFunc) (gpointer user_data);

void
lf_server_world_add_section_provider(
	LfServerWorld        *self,
	const gchar          *name,
	LfServerSectionFunc   func,
	gpointer              user_data,
	GDestroyNotify        destroy
);

/* takes a section provider away again */
void
lf_server_world_remove_section_provider(
	LfServerWorld *self,
	const gchar   *name
);

/*
 * M19: a reward for a stored realm character that is not playing: a
 * letter from @from_name with @gold and @items (a(syuay) plan items,
 * floating reference consumed, may be NULL) in its mailbox, delivered at
 * once and never refused for a full mailbox; the gold and items arrive
 * (with their signed receipts) when the player takes the letter (/mail).
 * LF_ERROR_NOT_FOUND for an account without a stored character (a guest,
 * a bot), or the store's error.
 */
gboolean
lf_server_world_mail_reward(
	LfServerWorld  *self,
	const gchar    *account,
	const gchar    *from_name,
	const gchar    *subject,
	const gchar    *text,
	guint           gold,
	GVariant       *items,
	GError        **error
);

/*
 * The gaps unit (G4): the guild title the plates show for a playing
 * account's realm character (the highest rank: "TITLE, GUILD"), NULL
 * without guilds.  (transfer full)
 */
gchar *
lf_server_world_get_guild_title(
	LfServerWorld *self,
	const gchar   *account
);

/* the gaps unit (G4): a playing account's guilds, a(sus) (transfer full),
 * NULL without; G1 prices the realm's journeys with them */
GVariant *
lf_server_world_get_guilds(
	LfServerWorld *self,
	const gchar   *account
);

/* the world's wall clock in Unix seconds (moved on by lf_server_world_advance()) */
gint64
lf_server_world_unix_now(LfServerWorld *self);

/* --- M19 (U19.4): what the big content reads and sets --- */

/*
 * lf_server_world_get_ledger:
 * The big content's ledger of a playing realm character (a guest's lives
 * in memory), NULL when @account is not playing.  A change of it saves
 * the character.
 */
LfContentLedger *
lf_server_world_get_ledger(
	LfServerWorld *self,
	const gchar   *account
);

/*
 * lf_server_world_set_content_catalogue:
 * The catalogue the realm characters' ledgers refer to (the built-in one
 * until the big content sets the realm's overlaid one); the ledgers of
 * the characters playing now switch too.
 */
void
lf_server_world_set_content_catalogue(
	LfServerWorld      *self,
	LfContentCatalogue *catalogue
);

/* the server's map (lf_server_world_set_maps()), NULL when it has none */
LfMapsFile *
lf_server_world_get_maps(LfServerWorld *self);

/* whether the realm runs foes in the room @key now (the clients defer to it there) */
gboolean
lf_server_world_room_runs_foes(
	LfServerWorld *self,
	const gchar   *key
);

/* the mobile id of the foe @id (its plan id) of the running room @key, -1 when unknown */
gint
lf_server_world_get_foe_mobile(
	LfServerWorld *self,
	const gchar   *key,
	guint32        id
);

/* the gaps unit: the region of the Iliac Bay a room lies in (the region
 * of its map pixel on the server's map, lf_server_world_set_maps()); -1
 * without a map, for a custom interior, the sea or an unknown key */
gint
lf_server_world_get_room_region(
	LfServerWorld *self,
	const gchar   *room
);

/* the gaps unit (tests): a skill of the realm character of @account and
 * the uses tallied towards its next point; -1 when it does not play */
gint
lf_server_world_get_skill(
	LfServerWorld *self,
	const gchar   *account,
	LfSkill        skill,
	guint         *out_uses
);

/* the gaps unit (tests): the foe @foe_id of the running room @key casts
 * @spell (lf_world_spell_from_text()) at the player @account as its own
 * turn would (its classic body, a missile for spells at range); FALSE
 * when there is no such foe with a body, player or spell */
gboolean
lf_server_world_foe_cast(
	LfServerWorld *self,
	const gchar   *key,
	guint32        foe_id,
	const gchar   *account,
	const gchar   *spell
);

/* --- the gaps unit G5: the realm's WoW style death --- */

/* the "spirit" section (v1) of the playing realm character @account (a
 * full reference), NULL when it does not play */
GVariant *
lf_server_world_get_spirit(
	LfServerWorld *self,
	const gchar   *account
);

/* whether the corpse of a playing (dead or ghost) character lies in the
 * room @key; the first such account in *@out_account (borrowed) */
gboolean
lf_server_world_holds_corpse(
	LfServerWorld  *self,
	const gchar    *key,
	const gchar   **out_account
);

/* lights a resurrection stone at @position in the running dungeon room
 * @key (a boss's, a test's) and tells its players; FALSE when the room
 * does not run, is no dungeon or holds its most stones */
gboolean
lf_server_world_add_stone(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *position
);

/*
 * lf_server_world_hold_guest_award:
 * The gaps unit G5: a reward of @gold and @items (a(syuay), floating
 * reference consumed, nullable) for the guest @account, which has no
 * mailbox, held in memory for guest-token-seconds and paid (a signed
 * reward receipt, a line) at the guest's next log-in with its token.
 * FALSE for an account that is no guest or bad items; the realm's mail
 * (lf_server_world_send_realm_mail(), lf_server_world_mail_reward())
 * holds a guest's letter this way.  Lost when the guest does not come
 * back in time or the server restarts (guest tokens end with it too).
 */
gboolean
lf_server_world_hold_guest_award(
	LfServerWorld *self,
	const gchar   *account,
	guint          gold,
	GVariant      *items,
	const gchar   *reason
);

/* the awards held for the guest @account (tests) */
guint
lf_server_world_count_guest_awards(
	LfServerWorld *self,
	const gchar   *account
);

/*
 * lf_server_world_check_points:
 * The gaps unit G5: checks @n points (three doubles each, in place)
 * against the walk mesh of the room @key's plan (its "geometry"), the
 * room running or not: a point must stand on the mesh in the region of
 * @anchor.  A point off it is moved to the nearest mesh point of that
 * region within 2 units; one with none is refused and put at @anchor.
 * Returns the points moved or refused, -1 when the plan has no walk mesh
 * (nothing to check against).
 */
gint
lf_server_world_check_points(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *anchor,
	gdouble       *points,
	guint          n
);

/* the replicated entity of the door @id of the running room @key, 0 when
 * there is none (tests) */
guint64
lf_server_world_get_door_entity(
	LfServerWorld *self,
	const gchar   *key,
	guint32        id
);

/* the stones of the running dungeon room @key (three doubles each, a
 * new array), NULL when it does not run or is no dungeon */
GArray *
lf_server_world_get_stones(
	LfServerWorld *self,
	const gchar   *key
);

G_END_DECLS

#endif /* LF_SERVER_WORLD_PRIVATE_H */

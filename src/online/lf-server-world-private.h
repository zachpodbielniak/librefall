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

/* whether the account's playing realm character imported its crafts */
gboolean
lf_server_world_crafts_imported(
	LfServerWorld *self,
	const gchar   *account
);

/* --- U19.2: what PvP needs of the world --- */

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

G_END_DECLS

#endif /* LF_SERVER_WORLD_PRIVATE_H */

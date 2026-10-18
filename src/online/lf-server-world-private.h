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

/* --- U19.2: what PvP needs of the world --- */

/* the world's Unix time (moved on by lf_server_world_advance()) */
gint64
lf_server_world_now_unix(LfServerWorld *self);

/* a realm character's PvP record (character v3) */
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

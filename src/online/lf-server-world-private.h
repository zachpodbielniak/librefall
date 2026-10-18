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

/* the world's wall clock in Unix seconds (moved on by lf_server_world_advance()) */
gint64
lf_server_world_unix_now(LfServerWorld *self);

G_END_DECLS

#endif /* LF_SERVER_WORLD_PRIVATE_H */

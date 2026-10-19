/*
 * lf-server-actor.h - the server's bodies as bot actors (M17, U17.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.3.  The server runs its rooms without a session
 * (lf-server-world.h): foes, players and loot are its own records.  A
 * bot brain (#LfBot, U17.2) perceives and acts through #LfActor, so the
 * server mirrors the room it runs for its bots:
 *
 * - #LfServerBody is an #LfEntity that stands for one body of a
 *   server-run room: a foe (its health, level, position, the account it
 *   fights) or a player (a person or a bot: health, spell points,
 *   position, heading).  #LfServerBots refreshes the mirror from the
 *   world every tick; nothing else changes it.
 * - #LfServerActor implements #LfActor on such a body.  A driven actor
 *   is a bot: its intents become the server's own requests, the same
 *   world actions a client sends (lf_server_world_handle(): attack,
 *   take, rest, heal, taunt) and moves of its body
 *   (lf_server_place_bot()); a player's actor (not driven) only lets the
 *   brains see a person as their party's leader or member.
 *
 * See docs/online/bots.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_ACTOR_H
#define LF_SERVER_ACTOR_H

#include <glib-object.h>

#include "lf-types.h"
#include "entity/lf-entity.h"
#include "bots/lf-actor.h"
#include "online/lf-server.h"

G_BEGIN_DECLS

/**
 * LF_SERVER_ACTOR_WALK_SPEED:
 * World units per second a bot walks.
 */
#define LF_SERVER_ACTOR_WALK_SPEED (3.0)

/**
 * LF_SERVER_ACTOR_RUN_SPEED:
 * World units per second a bot runs (never above the realm's max-speed).
 */
#define LF_SERVER_ACTOR_RUN_SPEED (5.0)

/**
 * LfServerBodyKind:
 * @LF_SERVER_BODY_PLAYER: a player's body, a person's or a bot's (nick
 *   "player")
 * @LF_SERVER_BODY_FOE: a foe of a server-run room (nick "foe")
 *
 * What an #LfServerBody stands for.
 */
typedef enum {
	LF_SERVER_BODY_PLAYER,
	LF_SERVER_BODY_FOE
} LfServerBodyKind;

GType lf_server_body_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SERVER_BODY_KIND (lf_server_body_kind_get_type())

/* ------------------------------------------------------------------ */
/* LfServerBody                                                       */

#define LF_TYPE_SERVER_BODY (lf_server_body_get_type())

G_DECLARE_FINAL_TYPE(LfServerBody, lf_server_body, LF, SERVER_BODY, LfEntity)

/**
 * lf_server_body_new:
 * @kind: what it stands for
 * @entity_id: its replicated entity id (also its load id)
 * @name: the name shown
 *
 * A player's body is on the player's side (%LF_MOBILE_TEAM_PLAYER_ALLY),
 * a foe's hostile to it.
 *
 * Returns: (transfer full): the body
 */
LfServerBody *
lf_server_body_new(
	LfServerBodyKind  kind,
	guint64           entity_id,
	const gchar      *name
);

/**
 * lf_server_body_get_body_kind:
 * @self: an #LfServerBody
 *
 * Returns: what it stands for
 */
LfServerBodyKind
lf_server_body_get_body_kind(LfServerBody *self);

/**
 * lf_server_body_get_entity_id:
 * @self: an #LfServerBody
 *
 * Returns: its replicated entity id
 */
guint64
lf_server_body_get_entity_id(LfServerBody *self);

/**
 * lf_server_body_set_entity_id:
 * @self: an #LfServerBody
 * @entity_id: a player's body changes id when it logs in again
 */
void
lf_server_body_set_entity_id(
	LfServerBody *self,
	guint64       entity_id
);

/**
 * lf_server_body_get_account:
 * @self: an #LfServerBody
 *
 * Returns: (transfer none) (nullable): the player's account, %NULL for a
 *   foe
 */
const gchar *
lf_server_body_get_account(LfServerBody *self);

/**
 * lf_server_body_set_account:
 * @self: an #LfServerBody
 * @account: (nullable): the player's account
 */
void
lf_server_body_set_account(
	LfServerBody *self,
	const gchar  *account
);

/**
 * lf_server_body_get_target:
 * @self: an #LfServerBody
 *
 * Returns: (transfer none) (nullable): the body a foe fights
 */
LfEntity *
lf_server_body_get_target(LfServerBody *self);

/**
 * lf_server_body_set_target:
 * @self: an #LfServerBody
 * @target: (nullable): the body it fights (a weak reference)
 */
void
lf_server_body_set_target(
	LfServerBody *self,
	LfEntity     *target
);

/**
 * lf_server_body_get_live_count:
 *
 * Bodies alive in the process (the realm's load test checks that the
 * mirrors free them all).
 *
 * Returns: the count
 */
guint
lf_server_body_get_live_count(void);

/* ------------------------------------------------------------------ */
/* LfServerActor                                                      */

#define LF_TYPE_SERVER_ACTOR (lf_server_actor_get_type())

G_DECLARE_FINAL_TYPE(LfServerActor, lf_server_actor, LF, SERVER_ACTOR, GObject)

/**
 * lf_server_actor_new:
 * @server: the server (weak)
 * @account: the player's account
 * @body: its mirrored body (referenced)
 * @driven: %TRUE for a bot the server moves; %FALSE for a person
 *
 * Returns: (transfer full): the actor
 */
LfServerActor *
lf_server_actor_new(
	LfServer     *server,
	const gchar  *account,
	LfServerBody *body,
	gboolean      driven
);

/**
 * lf_server_actor_get_account:
 * @self: an #LfServerActor
 *
 * Returns: (transfer none): the account
 */
const gchar *
lf_server_actor_get_account(LfServerActor *self);

/**
 * lf_server_actor_get_body:
 * @self: an #LfServerActor
 *
 * Returns: (transfer none): the mirrored body
 */
LfServerBody *
lf_server_actor_get_body(LfServerActor *self);

/**
 * lf_server_actor_is_driven:
 * @self: an #LfServerActor
 *
 * Returns: whether the server moves it (a bot)
 */
gboolean
lf_server_actor_is_driven(LfServerActor *self);

/**
 * lf_server_actor_request:
 * @self: a driven #LfServerActor (a bot)
 * @action: a #LfWorldAction
 * @target: its target (an entity, a letter, a travel target)
 * @text: (nullable): its text
 * @number: its number
 *
 * Asks the shared world for anything a client may ask, as the bot:
 * through lf_server_world_handle(), so every rule of a player holds
 * (M19's seams: doors, travel, the event systems' actions).
 *
 * Returns: %TRUE when the world did not refuse it
 */
gboolean
lf_server_actor_request(
	LfServerActor *self,
	LfWorldAction  action,
	guint64        target,
	const gchar   *text,
	guint32        number
);

/**
 * lf_server_actor_open_door:
 * @self: a driven #LfServerActor (a bot)
 * @door: the door's replicated entity id
 *
 * One try at a locked door the way a player would: a pick
 * (%LF_WORLD_ACTION_PICK) while the bot may still try that lock, else a
 * bash (%LF_WORLD_ACTION_BASH).
 *
 * Returns: %TRUE when the door opened
 */
gboolean
lf_server_actor_open_door(
	LfServerActor *self,
	guint64        door
);

/**
 * lf_server_actor_get_swings:
 * @self: an #LfServerActor
 *
 * Returns: the blows it asked the world for
 */
guint
lf_server_actor_get_swings(LfServerActor *self);

/**
 * lf_server_actor_get_whiffs:
 * @self: an #LfServerActor
 *
 * Returns: the blows its aim error wasted (never sent)
 */
guint
lf_server_actor_get_whiffs(LfServerActor *self);

/**
 * lf_server_actor_get_refusals:
 * @self: an #LfServerActor
 *
 * Returns: the requests the world refused (a bot whose view drifted
 *   from the server's would be refused "too far")
 */
guint
lf_server_actor_get_refusals(LfServerActor *self);

/**
 * lf_server_actor_set_ranged:
 * @self: an #LfServerActor
 * @bow: shoot the engaged foe with the realm character's worn bow while it
 *   has arrows (world action shoot)
 * @spell: (nullable): a spell (lf_world_spell_to_text()) to cast at the
 *   engaged foe at range while the spell points last beyond @reserve
 * @reserve: spell points the spell never spends (a healer's heals)
 *
 * How a driven bot fights at range (M17 U17.5): with a bow or a spell it
 * stands and shoots or casts once the foe is within shoot-range or
 * spell-range and in sight, instead of walking into melee; out of
 * arrows or spell points it closes in as before.
 */
void
lf_server_actor_set_ranged(
	LfServerActor *self,
	gboolean       bow,
	const gchar   *spell,
	guint          reserve
);

/**
 * lf_server_actor_get_shots:
 * @self: an #LfServerActor
 *
 * Returns: the arrows the bot loosed (accepted by the world)
 */
guint
lf_server_actor_get_shots(LfServerActor *self);

/**
 * lf_server_actor_get_casts:
 * @self: an #LfServerActor
 *
 * Returns: the offensive spells the bot cast (accepted by the world)
 */
guint
lf_server_actor_get_casts(LfServerActor *self);

/**
 * lf_server_actor_get_path_count:
 * @self: an #LfServerActor
 *
 * Returns: the paths the bot walked on its room's walk mesh (U17.5)
 */
guint
lf_server_actor_get_path_count(LfServerActor *self);

/**
 * lf_server_actor_note_refusal:
 * @self: an #LfServerActor
 * @why: (nullable): the world's reason
 *
 * Counts a refusal the bot heard (#LfServer::bot-message).
 */
void
lf_server_actor_note_refusal(
	LfServerActor *self,
	const gchar   *why
);

/**
 * lf_server_actor_get_last_refusal:
 * @self: an #LfServerActor
 *
 * Returns: (transfer none) (nullable): the last refusal's reason
 */
const gchar *
lf_server_actor_get_last_refusal(LfServerActor *self);

G_END_DECLS

#endif /* LF_SERVER_ACTOR_H */

/*
 * lf-bots.h - the session's bots: companions, the player's brain, budget
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.2.  #LfBots is object data of the session (attached by
 * lf_session's subsystem list): it owns the bots, the offline party
 * (#LfBotLocalParty: the player leads, companions follow), steps every
 * bot every frame and lets at most `bots.thinks-per-frame` of them think
 * (round robin: a count, not a clock, so a seeded run plays the same);
 * it gives companion bodies a new body when the player changes space,
 * saves the companions (section "bots", version 1), registers the
 * `/companion` slash command and tracks the party's focus (the foe the
 * player last hit, or the macro target).  See docs/bots/bots.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BOTS_H
#define LF_BOTS_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "bots/lf-bot.h"
#include "bots/lf-bot-party.h"

G_BEGIN_DECLS

/**
 * LF_BOTS_SAVE_SECTION:
 *
 * The save section of the companions.
 */
#define LF_BOTS_SAVE_SECTION "bots"

/**
 * LF_BOTS_OWNER:
 *
 * The hook and slash command owner of #LfBots.
 */
#define LF_BOTS_OWNER "bots"

#define LF_TYPE_BOTS (lf_bots_get_type())

G_DECLARE_FINAL_TYPE(LfBots, lf_bots, LF, BOTS, GObject)

/**
 * lf_bots_attach:
 * @session: a session
 *
 * Creates the session's bots once (later calls return the same):
 * hooks, the save section, the slash command.
 *
 * Returns: (transfer none): the session's #LfBots
 */
LfBots *
lf_bots_attach(LfSession *session);

/**
 * lf_bots_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's #LfBots
 */
LfBots *
lf_bots_get_for_session(LfSession *session);

/**
 * lf_bots_get_party:
 * @self: an #LfBots
 *
 * Returns: (transfer none): the offline party (the player leads)
 */
LfBotLocalParty *
lf_bots_get_party(LfBots *self);

/**
 * lf_bots_role_get_mobile:
 * @role: a role
 *
 * Returns: the class body a companion of @role gets (Knight, Healer,
 *   Archer)
 */
gint
lf_bots_role_get_mobile(LfBotRole role);

/**
 * lf_bots_recruit:
 * @self: an #LfBots
 * @role: the companion's role
 * @difficulty: its difficulty
 * @personality: its personality
 * @mobile_id: the class body (128 .. 145), -1 for the role's
 * @name: (nullable): its name, %NULL for one of librefall's names
 * @error: return location for a #GError
 *
 * A bot companion beside the player (`bots.companions`): a class body
 * without loot or gold, on the player's side, in the party, following.
 *
 * Returns: (transfer none) (nullable): the bot; %LF_ERROR_NOT_ALLOWED
 *   with companions off, a full party or no game, %LF_ERROR_INVALID_DATA
 *   for a mobile that is not a class, or the spawn's error
 */
LfBot *
lf_bots_recruit(
	LfBots            *self,
	LfBotRole          role,
	LfBotDifficulty    difficulty,
	LfBotPersonality   personality,
	gint               mobile_id,
	const gchar       *name,
	GError           **error
);

/**
 * lf_bots_attach_player:
 * @self: an #LfBots
 * @role: the role the player's character plays
 * @error: return location for a #GError
 *
 * A brain on the player's own character (`bots.enabled`): the same code
 * that drives companions plays the character.  Pressing any bound input
 * action does not stop it; lf_bots_remove() does.
 *
 * Returns: (transfer none) (nullable): the bot; %LF_ERROR_NOT_ALLOWED
 *   when bots are off, the player already has a brain or there is no
 *   player
 */
LfBot *
lf_bots_attach_player(
	LfBots     *self,
	LfBotRole   role,
	GError    **error
);

/**
 * lf_bots_add:
 * @self: an #LfBots
 * @actor: any actor (a server's body, a test's)
 * @role: its role
 * @error: return location for a #GError
 *
 * A brain on @actor in the offline party (`bots.enabled`).
 *
 * Returns: (transfer none) (nullable): the bot
 */
LfBot *
lf_bots_add(
	LfBots     *self,
	LfActor    *actor,
	LfBotRole   role,
	GError    **error
);

/**
 * lf_bots_add_guest:
 * @self: an #LfBots
 * @actor: the actor of a companion the game brings itself (a delve's)
 * @role: its role
 *
 * The gaps unit (G2): a brain on @actor in the offline party whatever
 * `bots.enabled` and `bots.companions` say: the bots run while a guest
 * is among them.  Guests are never saved; their owner removes them
 * (lf_bots_remove()).
 *
 * Returns: (transfer none): the bot
 */
LfBot *
lf_bots_add_guest(
	LfBots    *self,
	LfActor   *actor,
	LfBotRole  role
);

/**
 * lf_bots_remove:
 * @self: an #LfBots
 * @id: a bot's id
 *
 * Dismisses the bot: it says farewell, leaves the party and a
 * companion's body leaves the world.
 *
 * Returns: %TRUE when the bot was there
 */
gboolean
lf_bots_remove(
	LfBots *self,
	guint   id
);

/**
 * lf_bots_clear:
 * @self: an #LfBots
 *
 * Removes every bot (a new game, a load without companions).
 */
void
lf_bots_clear(LfBots *self);

/**
 * lf_bots_get_count:
 * @self: an #LfBots
 *
 * Returns: the bots
 */
guint
lf_bots_get_count(LfBots *self);

/**
 * lf_bots_get_bot:
 * @self: an #LfBots
 * @index: 0 .. count - 1
 *
 * Returns: (transfer none) (nullable): the bot
 */
LfBot *
lf_bots_get_bot(
	LfBots *self,
	guint   index
);

/**
 * lf_bots_find:
 * @self: an #LfBots
 * @id: a bot's id
 *
 * Returns: (transfer none) (nullable): the bot
 */
LfBot *
lf_bots_find(
	LfBots *self,
	guint   id
);

/**
 * lf_bots_find_by_name:
 * @self: an #LfBots
 * @name: a name (case-insensitive)
 *
 * Returns: (transfer none) (nullable): the first bot of that name
 */
LfBot *
lf_bots_find_by_name(
	LfBots      *self,
	const gchar *name
);

/**
 * lf_bots_is_companion:
 * @self: an #LfBots
 * @bot: a bot
 *
 * Returns: %TRUE for a recruited companion (saved, given a body in
 *   every space)
 */
gboolean
lf_bots_is_companion(
	LfBots *self,
	LfBot  *bot
);

/**
 * lf_bots_command_all:
 * @self: an #LfBots
 * @command: a command
 *
 * Gives every companion @command (the player's own brain too).
 *
 * Returns: the bots commanded
 */
guint
lf_bots_command_all(
	LfBots       *self,
	LfBotCommand  command
);

/**
 * lf_bots_update:
 * @self: an #LfBots
 * @delta: seconds
 *
 * One frame (the session's pre-update hook calls it): companion bodies
 * in the current space, fallen companions removed, the party's focus,
 * every bot stepped, at most `bots.thinks-per-frame` thinks.  Nothing
 * runs while `bots.enabled` and `bots.companions` are both off.
 */
void
lf_bots_update(
	LfBots  *self,
	gdouble  delta
);

/**
 * lf_bots_get_last_update_us:
 * @self: an #LfBots
 *
 * Returns: microseconds the last lf_bots_update() took (a measure, not
 *   an input: the budget counts thinks)
 */
gint64
lf_bots_get_last_update_us(LfBots *self);

/**
 * lf_bots_get_last_thinks:
 * @self: an #LfBots
 *
 * Returns: the thinks of the last lf_bots_update()
 */
guint
lf_bots_get_last_thinks(LfBots *self);

/**
 * lf_bots_save_state:
 * @self: an #LfBots
 *
 * The companions as an a{sv} ("next-id", "companions": one a{sv} each
 * with "id", "name", "mobile", "role", "difficulty", "personality",
 * "command", "loot", "health", "magicka").
 *
 * Returns: (transfer full): the state
 */
GVariant *
lf_bots_save_state(LfBots *self);

/**
 * lf_bots_restore_state:
 * @self: an #LfBots
 * @state: a state of lf_bots_save_state()
 * @error: return location for a #GError
 *
 * Replaces the companions; their bodies appear beside the player on the
 * next update.  A companion record that does not parse is skipped.
 *
 * Returns: %TRUE; %FALSE with %LF_ERROR_INVALID_DATA for a state that is
 *   no dictionary (nothing changed)
 */
gboolean
lf_bots_restore_state(
	LfBots    *self,
	GVariant  *state,
	GError   **error
);

G_END_DECLS

#endif /* LF_BOTS_H */

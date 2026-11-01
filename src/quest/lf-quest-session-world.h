/*
 * lf-quest-session-world.h - the quest world on an LfSession
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QUEST_SESSION_WORLD_H
#define LF_QUEST_SESSION_WORLD_H

#include <glib-object.h>
#include "lf-types.h"
#include "quest/lf-quest-world.h"
#include "quest/lf-quest-machine.h"
#include "entity/lf-npc.h"

G_BEGIN_DECLS

#define LF_TYPE_QUEST_SESSION_WORLD (lf_quest_session_world_get_type())

G_DECLARE_FINAL_TYPE(LfQuestSessionWorld, lf_quest_session_world, LF, QUEST_SESSION_WORLD, GObject)

/**
 * LfQuestSessionWorld:
 *
 * #LfQuestWorld implemented on an #LfSession (Daggerfall Unity's quest
 * resources in the world): world time and season (#LfWorldTime), the
 * player's level, skills, attributes and gold; places bound to real
 * sites (local and remote buildings by type through the town's blocks
 * and the #LfBuildingDirectory's names, remote dungeons by type with
 * quest markers, exteriors, fixed places by location id); persons bound
 * to people (the questor clicked, FACTION.TXT individuals, careers,
 * faction types and social groups, NAMEGEN names, a home building) who
 * stand as #LfNpc in the building the quest put them in while the
 * player is there; quest items made from FALL.EXE templates in the
 * player's inventory or waiting at a site's item marker; foes spawned
 * through the #LfEntityManager at a site's spawn markers or next to the
 * player (their deaths and injuries come back through the hook bus);
 * the player's spell casts; reputation through #LfFactionTable, legal
 * reputation through #LfCrimeSystem; quest topics and rumours through
 * #LfTalkManager; map reveals through #LfTravel; teleports through
 * #LfWorld; text macros through #LfMacros; the HUD message line and
 * the notebook (notes, finished quests, messages).
 *
 * Message boxes and prompts are signals for the presentation; what no
 * subsystem performs yet (escort faces, videos and songs, diseases,
 * foe AI orders) is the "request" signal; see docs/quests/world.org.
 * The run-time state the machine does not keep is the save section
 * "quest-world".
 *
 * The world holds the session weakly (the session owns the machine,
 * which owns the world).
 */

/**
 * LfQuestSessionWorld::show-message:
 * @world: the world
 * @uid: the quest run
 * @kind: the #LfQuestMessageKind
 * @message: the message id
 * @lines: (array zero-terminated=1): the expanded text
 *
 * A quest message for the presentation (message box, notebook, rumour).
 */

/**
 * LfQuestSessionWorld::show-prompt:
 * @world: the world
 * @uid: the quest run
 * @prompt: the id to answer with lf_quest_machine_answer_prompt()
 * @message: the question's message id
 * @lines: (array zero-terminated=1): the expanded question
 *
 * A question for the player.
 */

/**
 * LfQuestSessionWorld::request:
 * @world: the world
 * @uid: the quest run, 0 when the request is not tied to one
 * @request: what is asked: "talk:<kind>", "face:add", "face:drop",
 *   "reveal", "teleport", "media:<kind>", "effect:<effect>",
 *   "foe:<command>"
 * @value: the request's number (a resource index, an id), -1
 * @text: (nullable): the request's text
 *
 * A request no simulation subsystem handles yet.
 */

/**
 * lf_quest_session_world_new:
 * @session: the session
 *
 * Returns: (transfer full): the world
 */
LfQuestSessionWorld *
lf_quest_session_world_new(LfSession *session);

/**
 * lf_quest_session_world_get_session:
 * @self: an #LfQuestSessionWorld
 *
 * Returns: (transfer none) (nullable): the session, %NULL once it is
 *   gone
 */
LfSession *
lf_quest_session_world_get_session(LfQuestSessionWorld *self);

/**
 * lf_quest_session_world_attach:
 * @self: an #LfQuestSessionWorld
 * @machine: (nullable): the machine to report kills and injuries to
 *
 * Connects to the session's hook bus and reports to @machine the kills
 * (entity-died) and injuries (damage) of the foes this world spawned
 * and the player's spell casts (spell-cast: the standard spell id;
 * effect-started: the effect key); %NULL detaches.
 * The machine is held weakly.
 */
void
lf_quest_session_world_attach(
	LfQuestSessionWorld *self,
	LfQuestMachine      *machine
);

/**
 * lf_quest_session_world_update:
 * @self: an #LfQuestSessionWorld
 *
 * Spawns the foes placed at the site the player is at.  The session
 * calls it once per simulation step (requested wiring).
 *
 * Returns: the number of enemies spawned
 */
guint
lf_quest_session_world_update(LfQuestSessionWorld *self);

/**
 * lf_quest_session_world_find_foe:
 * @self: an #LfQuestSessionWorld
 * @load_id: an entity load id
 * @uid: (out) (optional): the quest run
 * @foe: (out) (optional): the foe resource
 *
 * Returns: %TRUE when @load_id is an enemy this world spawned for a
 *   quest foe
 */
gboolean
lf_quest_session_world_find_foe(
	LfQuestSessionWorld *self,
	guint64              load_id,
	guint64             *uid,
	guint               *foe
);

/**
 * lf_quest_session_world_share_kill:
 * @self: an #LfQuestSessionWorld
 * @mobile_id: the mobile id of a foe a group member near the player
 *   killed (M16, U16.3)
 *
 * Shared kill credit for "kill N" quest foes, where it is safe: when
 * this world spawned a living enemy of that mobile id for a quest foe,
 * the nearest such enemy to the player falls (lf_entity_die() without a
 * killer, so the foe's kill count and the world stay in step, and its
 * body is left as usual).  A quest foe not yet spawned here, or of
 * another kind, takes no credit.
 *
 * Returns: %TRUE when a quest foe took the credit
 */
gboolean
lf_quest_session_world_share_kill(
	LfQuestSessionWorld *self,
	gint                 mobile_id
);

/*
 * M6 (towns): quest persons, talk events and quest offers
 * (lf-quest-session-world-town.c).  Quest places are bound to the town's
 * buildings (#LfBuildingDirectory), persons to #LfNpc placed by
 * #LfNpcManager; reputation and crimes go to #LfFactionTable and
 * #LfCrimeSystem.  See docs/quests/offers.org.
 */

/**
 * lf_quest_session_world_npc_clicked:
 * @self: an #LfQuestSessionWorld
 * @npc: the person the player clicked
 *
 * A click on a person (%LF_HOOK_NPC_CLICKED): a quest's Person is
 * clicked in the machine (lf_quest_machine_click()), any person's
 * faction reaches lf_quest_machine_npc_clicked().
 *
 * Returns: %TRUE when a quest took the click (the default talk is
 *   skipped)
 */
gboolean
lf_quest_session_world_npc_clicked(
	LfQuestSessionWorld *self,
	LfNpc               *npc
);

/**
 * lf_quest_session_world_get_person:
 * @self: an #LfQuestSessionWorld
 * @uid: a quest run
 * @resource: a Person resource index
 *
 * Returns: (transfer none) (nullable): the person placed for the
 *   resource, %NULL while it is not placed
 */
LfNpc *
lf_quest_session_world_get_person(
	LfQuestSessionWorld *self,
	guint64              uid,
	guint                resource
);

/**
 * lf_quest_session_world_get_offer:
 * @self: an #LfQuestSessionWorld
 * @questor: the questor or guild member asked for work
 * @error: return location for a #GError
 *
 * Picks the quest the person offers (#LfQuestLists: the guild of the
 * person's faction with the player's membership and reputation, or the
 * questor's social group).
 *
 * Returns: (transfer full) (nullable): the quest's name; %NULL with
 *   %LF_ERROR_NOT_FOUND when the person has no work for the player
 */
gchar *
lf_quest_session_world_get_offer(
	LfQuestSessionWorld  *self,
	LfNpc                *questor,
	GError              **error
);

/**
 * lf_quest_session_world_accept_offer:
 * @self: an #LfQuestSessionWorld
 * @name: a quest name from lf_quest_session_world_get_offer()
 * @questor: the person who offered it (the quest's Questor resource)
 * @error: return location for a #GError
 *
 * Starts the quest with @questor bound as its questor.
 *
 * Returns: the run's uid, 0 with the machine's error
 */
guint64
lf_quest_session_world_accept_offer(
	LfQuestSessionWorld  *self,
	const gchar          *name,
	LfNpc                *questor,
	GError              **error
);

/**
 * lf_quest_session_world_list_offers:
 * @self: an #LfQuestSessionWorld
 * @questor: a guild member asked for work
 *
 * The quests the person's guild offers the player now (the guild quest
 * list box of `enhancements.guild-quest-list-box`).
 *
 * Returns: (transfer full) (array zero-terminated=1): quest names, empty
 *   for people who serve no guild
 */
gchar **
lf_quest_session_world_list_offers(
	LfQuestSessionWorld *self,
	LfNpc               *questor
);

/**
 * lf_quest_session_world_prepare_offer:
 * @self: an #LfQuestSessionWorld
 * @name: a quest name from lf_quest_session_world_get_offer()
 * @questor: the person offering it (the quest's Questor resource)
 * @error: return location for a #GError
 *
 * Binds the quest without starting it (lf_quest_machine_prepare_quest())
 * so the offer can be shown with its names
 * (lf_quest_machine_expand_message() of %LF_QUEST_MSG_ID_QUESTOR_OFFER);
 * lf_quest_session_world_accept_offer() starts it,
 * lf_quest_session_world_refuse_offer() drops it.  A previous
 * unanswered offer is dropped.
 *
 * Returns: the held run's uid, 0 with the machine's error
 */
guint64
lf_quest_session_world_prepare_offer(
	LfQuestSessionWorld  *self,
	const gchar          *name,
	LfNpc                *questor,
	GError              **error
);

/**
 * lf_quest_session_world_refuse_offer:
 * @self: an #LfQuestSessionWorld
 *
 * Drops the prepared offer (the player said no).
 *
 * Returns: %TRUE when an offer was waiting
 */
gboolean
lf_quest_session_world_refuse_offer(LfQuestSessionWorld *self);

/**
 * lf_quest_session_world_use_item:
 * @self: an #LfQuestSessionWorld
 * @item: an item of the player's inventory
 *
 * The player used @item (read a letter): when it is a quest item, its
 * quest hears it (lf_quest_machine_item_used(), which shows the item's
 * "used" message).
 *
 * Returns: %TRUE when @item is a quest item
 */
gboolean
lf_quest_session_world_use_item(
	LfQuestSessionWorld *self,
	LfItem              *item
);

/**
 * lf_quest_session_world_is_quest_item:
 * @self: an #LfQuestSessionWorld
 * @item: an item
 *
 * Returns: %TRUE when @item is a running quest's item (shops refuse
 *   them, drops go back unless `quests.can-drop-items`)
 */
gboolean
lf_quest_session_world_is_quest_item(
	LfQuestSessionWorld *self,
	LfItem              *item
);

/**
 * lf_quest_session_world_is_delivery_item:
 * @self: an #LfQuestSessionWorld
 * @item: an item
 *
 * Returns: %TRUE when @item is a running quest's item that the quest
 *   wants carried to a person (a "toting item and clicked npc"), such as
 *   a courier's sealed parchment, which its quest may watch being used
 */
gboolean
lf_quest_session_world_is_delivery_item(
	LfQuestSessionWorld *self,
	LfItem              *item
);

/**
 * lf_quest_session_world_get_item_run:
 * @self: an #LfQuestSessionWorld
 * @item: an item
 * @out_uid: (out) (optional): the run the item belongs to
 *
 * Returns: %TRUE when @item is a running quest's item (@out_uid set)
 */
gboolean
lf_quest_session_world_get_item_run(
	LfQuestSessionWorld *self,
	LfItem              *item,
	guint64             *out_uid
);

/**
 * lf_quest_session_world_get_notes:
 * @self: an #LfQuestSessionWorld
 *
 * The notebook's notes (quest notes, "read map" notes, the player's),
 * oldest first, each entry's lines joined with newlines.
 *
 * Returns: (transfer full) (array zero-terminated=1): the entries
 */
gchar **
lf_quest_session_world_get_notes(LfQuestSessionWorld *self);

/**
 * lf_quest_session_world_get_finished_quests:
 * @self: an #LfQuestSessionWorld
 *
 * The journals of finished quests, oldest first.
 *
 * Returns: (transfer full) (array zero-terminated=1): the entries
 */
gchar **
lf_quest_session_world_get_finished_quests(LfQuestSessionWorld *self);

/**
 * lf_quest_session_world_get_messages:
 * @self: an #LfQuestSessionWorld
 *
 * The quest message boxes shown so far (the notebook's messages).
 *
 * Returns: (transfer full) (array zero-terminated=1): the entries
 */
gchar **
lf_quest_session_world_get_messages(LfQuestSessionWorld *self);

/**
 * lf_quest_session_world_add_note:
 * @self: an #LfQuestSessionWorld
 * @text: the note ("\n" separates lines)
 *
 * Adds a note of the player's to the notebook.
 */
void
lf_quest_session_world_add_note(
	LfQuestSessionWorld *self,
	const gchar         *text
);

/**
 * lf_quest_session_world_remove_note:
 * @self: an #LfQuestSessionWorld
 * @index: a note's index
 *
 * Returns: %TRUE when the note existed
 */
gboolean
lf_quest_session_world_remove_note(
	LfQuestSessionWorld *self,
	guint                index
);

G_END_DECLS

#endif /* LF_QUEST_SESSION_WORLD_H */

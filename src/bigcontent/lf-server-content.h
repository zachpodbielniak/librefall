/*
 * lf-server-content.h - the realm's big content: super dungeons and
 *                       Elite Gates for groups, the sea serpent, the
 *                       shared world quests of a region
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4 (docs/bigcontent/server.org).  The realm runs what
 * #LfBigContent runs offline, for everyone at once, on U17.1's
 * server-run rooms (#LfServerWorld), U16.3's groups and U17.3's bots:
 *
 *   super dungeon runs  a group's leader starts a run (/content start
 *                       super ID): every wing is a room of the realm
 *                       (a custom dungeon "dungeon:X,Y:sd-N-W") planned
 *                       with the foes scaled for the group, the foes
 *                       more numerous, a keeper whose fall opens the
 *                       next wing, and at the last the full reward
 *                       (gold, renown, a sigil, Firmament points, gear
 *                       on the keeper's body for the group's loot
 *                       rules) once a lockout per character;
 *   Elite Gates         open on the realm clock for everyone to see; a
 *                       group runs one as a one-wing run;
 *   the sea serpent     rises on the realm clock in a room of
 *                       content-sea-pixels where enough ships sail; every
 *                       sailor in reach strikes it and is struck, all who
 *                       hurt it enough are paid;
 *   shared quests       every region has one board of world quests
 *                       (M13's, rolled from the realm's seed and kept on
 *                       its clock) that everyone in the region
 *                       contributes to; the community goal paid to each
 *                       contributor.
 *
 * Every character's sigils, Firmament stars, lockouts and clears are its
 * #LfContentLedger, a section of the realm character.  The client talks
 * to this through the world action %LF_WORLD_ACTION_CONTENT and hears
 * %LF_WORLD_EVENT_CONTENT events.  It is off until content-enabled.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_CONTENT_H
#define LF_SERVER_CONTENT_H

#include <glib-object.h>

#include "lf-types.h"
#include "bigcontent/lf-content-defs.h"
#include "bigcontent/lf-serpent-fight.h"

G_BEGIN_DECLS

/**
 * LF_SERVER_CONTENT_MAX_RUNS:
 *
 * The most runs the realm keeps at once.
 */
#define LF_SERVER_CONTENT_MAX_RUNS (64)

/**
 * LF_SERVER_CONTENT_SECTION:
 *
 * The world record's section the realm keeps its runs and open Elite
 * Gates in across a restart (M19 integration; version 1:
 * docs/online/state.org).
 */
#define LF_SERVER_CONTENT_SECTION "bigcontent"

/**
 * LfServerRunInfo:
 * @id: the run's id ("run-3")
 * @kind: "super" or "elite"
 * @def_id: the super dungeon's or the grade's id
 * @leader: the account that started it
 * @size: the group's size at the start (bots included)
 * @level: the group's level (the average of its players)
 * @wing: the wing the group is in (0 ..)
 * @n_wings: the wings the run has
 * @cleared: wings cleared
 * @done: the run ended (completed, abandoned or timed out)
 * @completed: it ended with the last keeper's fall
 * @keeper: the current wing's keeper's foe id in its room
 * @room: the current wing's room key
 *
 * A snapshot of a run; the strings belong to the realm and last until
 * the next call that changes runs.
 */
typedef struct {
	const gchar *id;
	const gchar *kind;
	const gchar *def_id;
	const gchar *leader;
	guint        size;
	gint         level;
	guint        wing;
	guint        n_wings;
	guint        cleared;
	gboolean     done;
	gboolean     completed;
	guint32      keeper;
	const gchar *room;
} LfServerRunInfo;

/**
 * LfSharedQuestInfo:
 * @id: the quest's id ("region:slot:generation")
 * @template_id: its template
 * @title: its title
 * @region: its region
 * @goal: the community goal
 * @progress: what everyone contributed
 * @expires: the realm clock second it leaves the board
 * @completed: the goal was reached
 * @contributors: how many players contributed
 *
 * One shared quest of a region's board.
 */
typedef struct {
	gchar    *id;
	gchar    *template_id;
	gchar    *title;
	gint      region;
	guint     goal;
	guint     progress;
	guint64   expires;
	gboolean  completed;
	guint     contributors;
} LfSharedQuestInfo;

/**
 * lf_shared_quest_info_free:
 * @info: (nullable) (skip): a shared quest's info
 */
void
lf_shared_quest_info_free(LfSharedQuestInfo *info);

#define LF_TYPE_SERVER_CONTENT (lf_server_content_get_type())
G_DECLARE_FINAL_TYPE(LfServerContent, lf_server_content, LF, SERVER_CONTENT, GObject)

/**
 * LfServerContent::run-ended:
 * @self: the content
 * @run: the run's id
 * @completed: whether the last keeper fell
 *
 * A run ended.
 */

/**
 * LfServerContent::serpent-slain:
 * @self: the content
 * @serpent: the serpent's id
 *
 * A sea serpent was slain and its taggers paid.
 */

/**
 * LfServerContent::quest-completed:
 * @self: the content
 * @quest: the shared quest's id
 *
 * A shared quest's community goal was reached and its contributors paid.
 */

/**
 * lf_server_content_new:
 * @server: the server that owns it (borrowed)
 *
 * Follows the server's world (the clock's schedules, foes dying, players
 * leaving).  Nothing runs until `content-enabled`.
 *
 * Returns: (transfer full): the content
 */
LfServerContent *
lf_server_content_new(LfServer *server);

/**
 * lf_server_content_get_catalogue:
 * @self: the content
 *
 * Returns: (transfer none): the catalogue the realm runs
 */
LfContentCatalogue *
lf_server_content_get_catalogue(LfServerContent *self);

/**
 * lf_server_content_set_catalogue:
 * @self: the content
 * @catalogue: the catalogue to run (referenced)
 *
 * Runs @catalogue from now on (a server mod host overlays the built-in
 * one with lf_content_catalogue_parse_overlay() and hands it here); the
 * realm characters' ledgers follow it.  Runs, gates and a serpent of an
 * entry that is gone find nothing more to do.
 */
void
lf_server_content_set_catalogue(
	LfServerContent    *self,
	LfContentCatalogue *catalogue
);

/**
 * lf_server_content_load_catalogue:
 * @self: the content
 * @error: return location for a #GError
 *
 * Reads the overlay files of the `content-catalogue` key in order over
 * the built-in catalogue and runs the result
 * (lf_content_catalogue_parse_overlay_files()).  The server calls it
 * when it is made; an unreadable or invalid file is an error and the
 * catalogue stays as it was.
 *
 * Returns: %TRUE on success (also with no files)
 */
gboolean
lf_server_content_load_catalogue(
	LfServerContent  *self,
	GError          **error
);

/**
 * lf_server_get_content:
 * @server: a server
 *
 * Returns: (transfer none): the server's big content
 */
LfServerContent *
lf_server_get_content(LfServer *server);

/**
 * lf_server_content_is_enabled:
 * @self: the content
 *
 * Returns: whether the realm runs the big content (`content-enabled`)
 */
gboolean
lf_server_content_is_enabled(LfServerContent *self);

/**
 * lf_server_content_handle:
 * @self: the content
 * @account: the player
 * @opcode: a client opcode
 * @payload: its payload
 *
 * The world action %LF_WORLD_ACTION_CONTENT: @text names a command
 * ("list", "start super ID", "start elite GRADE", "leave", "status",
 * "harpoon", "quests REGION", "claim ID N REGION", "ledger", "sigils",
 * "attune ID", "unattune ID", "firmament", "unlock ID", "refund ID",
 * "respec"); the answer comes as events.
 *
 * Returns: %TRUE when the message was a content action (answered, or
 *   refused with an event)
 */
gboolean
lf_server_content_handle(
	LfServerContent *self,
	const gchar     *account,
	guint            opcode,
	GVariant        *payload
);

/**
 * lf_server_content_tick:
 * @self: the content
 * @step: seconds of the realm tick
 *
 * The serpent's strikes, the runs' time, the boards' clock.
 */
void
lf_server_content_tick(
	LfServerContent *self,
	gdouble          step
);

/**
 * lf_server_content_clear:
 * @self: the content
 *
 * Ends every run and forgets the serpent (the realm stops).
 */
void
lf_server_content_clear(LfServerContent *self);

/* --- runs --- */

/**
 * lf_server_content_start_run:
 * @self: the content
 * @account: the leader of the group (or a player alone)
 * @kind: "super" or "elite"
 * @id: the super dungeon's id or the Elite Gate grade's id
 * @error: return location for a #GError
 *
 * Starts a run for the leader's group: the members (the leader's
 * group, a player alone otherwise) must all play, the group within the
 * dungeon's group sizes and every human at its minimum level.  Each
 * human gets a "run-enter" event for the first wing.
 *
 * Returns: (transfer full) (nullable): the run's id; %LF_ERROR_NOT_ALLOWED
 *   (off, not the leader, the size out of range, too low a level, an
 *   Elite Gate that is not open, the member limit or the realm's runs
 *   full), %LF_ERROR_NOT_FOUND (an unknown id)
 */
gchar *
lf_server_content_start_run(
	LfServerContent  *self,
	const gchar      *account,
	const gchar      *kind,
	const gchar      *id,
	GError          **error
);

/**
 * lf_server_content_get_run_count:
 * @self: the content
 *
 * Returns: the runs under way
 */
guint
lf_server_content_get_run_count(LfServerContent *self);

/**
 * lf_server_content_find_run:
 * @self: the content
 * @account: a player
 *
 * Returns: (transfer none) (nullable): the id of the run @account is
 *   a member of, %NULL when none
 */
const gchar *
lf_server_content_find_run(
	LfServerContent *self,
	const gchar     *account
);

/**
 * lf_server_content_get_run_info:
 * @self: the content
 * @run: a run's id
 * @out_info: (out caller-allocates) (skip): its snapshot
 *
 * Returns: %TRUE when the run exists (also for a few seconds after it
 *   ended)
 */
gboolean
lf_server_content_get_run_info(
	LfServerContent *self,
	const gchar     *run,
	LfServerRunInfo *out_info
);

/**
 * lf_server_content_abandon_run:
 * @self: the content
 * @run: a run's id
 *
 * Ends a run without a reward.
 *
 * Returns: %TRUE when it was under way
 */
gboolean
lf_server_content_abandon_run(
	LfServerContent *self,
	const gchar     *run
);

/**
 * lf_server_content_wing_seed:
 * @self: the content
 * @run: a run's id
 * @wing: a wing
 *
 * Returns: the seed of the wing's layout (what the clients are told)
 */
guint32
lf_server_content_wing_seed(
	LfServerContent *self,
	const gchar     *run,
	guint            wing
);

/* --- Elite Gates --- */

/**
 * lf_server_content_open_elite_gate:
 * @self: the content
 * @grade_id: a grade's id
 * @error: return location for a #GError
 *
 * Opens an Elite Gate of the grade now (the realm clock's schedule does
 * it by itself): everyone is told; it stays open for the grade's
 * lifetime.
 *
 * Returns: %TRUE; %LF_ERROR_NOT_ALLOWED when off, %LF_ERROR_NOT_FOUND
 *   for an unknown grade
 */
gboolean
lf_server_content_open_elite_gate(
	LfServerContent  *self,
	const gchar      *grade_id,
	GError          **error
);

/**
 * lf_server_content_is_elite_gate_open:
 * @self: the content
 * @grade_id: a grade's id
 *
 * Returns: whether a gate of the grade is open now
 */
gboolean
lf_server_content_is_elite_gate_open(
	LfServerContent *self,
	const gchar     *grade_id
);

/* --- the sea serpent --- */

/**
 * lf_server_content_raise_serpent:
 * @self: the content
 * @serpent_id: a serpent's id
 * @room: an exterior room key ("exterior:X,Y"); the serpent rises
 *   there beside its sailors
 * @error: return location for a #GError
 *
 * Raises a serpent now (the schedule does it by itself where enough
 * players are): scaled for the players in the room.
 *
 * Returns: %TRUE; %LF_ERROR_NOT_ALLOWED when off, a serpent is up,
 *   nobody is in the room or too few for the serpent's group size
 */
gboolean
lf_server_content_raise_serpent(
	LfServerContent  *self,
	const gchar      *serpent_id,
	const gchar      *room,
	GError          **error
);

/**
 * lf_server_content_get_serpent:
 * @self: the content
 *
 * Returns: (transfer none) (nullable): the serpent's fight, %NULL when
 *   none is up
 */
LfSerpentFight *
lf_server_content_get_serpent(LfServerContent *self);

/**
 * lf_server_content_get_serpent_room:
 * @self: the content
 *
 * Returns: (transfer none) (nullable): the room the serpent is in
 */
const gchar *
lf_server_content_get_serpent_room(LfServerContent *self);

/* --- shared world quests --- */

/**
 * lf_server_content_list_shared_quests:
 * @self: the content
 * @region: a region index
 *
 * Brings the region's board up to the realm clock and lists it.
 *
 * Returns: (transfer full) (element-type LfSharedQuestInfo) (skip):
 *   the board by slot, empty when the region has none
 */
GPtrArray *
lf_server_content_list_shared_quests(
	LfServerContent *self,
	gint             region
);

/**
 * lf_server_content_claim:
 * @self: the content
 * @account: the contributor
 * @region: the region the quest is on
 * @quest_id: the shared quest's id
 * @count: what the player did since the last claim (1 .. claim-cap)
 * @error: return location for a #GError
 *
 * A contribution to a shared quest: refused when the player claims
 * faster than claim-seconds, claims more than the cap, the quest is no
 * longer on the board, is done, or the player already gave the whole
 * goal.  Reaching the goal pays everyone who contributed at least
 * min-share.
 *
 * Returns: %TRUE when counted
 */
gboolean
lf_server_content_claim(
	LfServerContent  *self,
	const gchar      *account,
	gint              region,
	const gchar      *quest_id,
	guint             count,
	GError          **error
);

G_END_DECLS

#endif /* LF_SERVER_CONTENT_H */

/*
 * lf-world-quests.h - the regions' world quest boards
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2 (docs/quests/world-quests.org).  #LfWorldQuests keeps
 * a board of `worldquests.board-size` world quests per region the
 * player has been to.  Each slot holds one quest rolled from the
 * templates that fit the region, the spot's climate and the region's
 * faction, deterministically from the boards' seed, the region, the
 * slot, its generation and the game day; when its time runs out the
 * slot rolls its replacement.  Quests are taken up from the board (or
 * by coming to their spot), show in the quest log under their own zone,
 * on the travel map and with the 3D waypoint (#LfQuestObjectiveSource),
 * and pay their rewards when their objective is met.  Doing
 * `worldquests.emissary-count` in one region on one game day pays the
 * emissary's bonus.  Off by default (`worldquests.enabled`).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WORLD_QUESTS_H
#define LF_WORLD_QUESTS_H

#include <glib-object.h>

#include "lf-types.h"
#include "config/lf-config.h"
#include "formats/lf-maps-file.h"
#include "worldquests/lf-world-quest.h"

G_BEGIN_DECLS

/**
 * LF_WORLD_QUESTS_SAVE_SECTION:
 *
 * The save section (version %LF_SAVE_VERSION_WORLD_QUESTS): the seed,
 * the boards with their quests and objectives, the emissary's day and
 * counts, the mounts earned and the totals.
 */
#define LF_WORLD_QUESTS_SAVE_SECTION "worldquests"

/**
 * LF_WORLD_QUESTS_HOOK_OWNER:
 *
 * The owner of the hook handlers #LfWorldQuests connects.
 */
#define LF_WORLD_QUESTS_HOOK_OWNER "worldquests"

/**
 * LF_WORLD_QUESTS_BUILTIN_OWNER:
 *
 * The owner of the built-in templates (data/world-quests.yaml).
 */
#define LF_WORLD_QUESTS_BUILTIN_OWNER "builtin"

/**
 * LF_WORLD_QUESTS_ZONE:
 *
 * The quest log's zone (header) of world quests.
 */
#define LF_WORLD_QUESTS_ZONE "World Quests"

/**
 * LF_WORLD_QUESTS_DAY:
 *
 * Game seconds of a day (the emissary's and the rolls' day).
 */
#define LF_WORLD_QUESTS_DAY (86400)

#define LF_TYPE_WORLD_QUESTS (lf_world_quests_get_type())
G_DECLARE_FINAL_TYPE(LfWorldQuests, lf_world_quests, LF, WORLD_QUESTS, GObject)

/**
 * LfWorldQuests:
 *
 * The boards (implements #LfQuestObjectiveSource).  Signals:
 * #LfWorldQuests::started, #LfWorldQuests::completed,
 * #LfWorldQuests::expired (the #LfWorldQuest) after their hooks, and
 * #LfWorldQuests::board-changed (a region index) when a board rolled.
 */

/**
 * LfWorldQuests::started:
 * @self: the boards
 * @quest: the world quest taken up
 */

/**
 * LfWorldQuests::completed:
 * @self: the boards
 * @quest: the world quest done
 */

/**
 * LfWorldQuests::expired:
 * @self: the boards
 * @quest: the world quest whose time ran out
 */

/**
 * LfWorldQuests::board-changed:
 * @self: the boards
 * @region: the region whose board rolled
 */

/**
 * lf_world_quests_new:
 * @config: (nullable): the configuration (`worldquests.*`); %NULL: the
 *   defaults with the boards on
 * @maps: (nullable): the map data the spots are chosen from; %NULL:
 *   every quest stands at its region's first map pixel
 * @seed: the boards' seed
 *
 * Boards without a session, with the built-in templates: rolling,
 * expiry and replacement, taking up, completion with the rewards that
 * need no session (mounts, the emissary's count) and the save state
 * work.
 *
 * Returns: (transfer full): the boards
 */
LfWorldQuests *
lf_world_quests_new(
	LfConfig   *config,
	LfMapsFile *maps,
	guint64     seed
);

/**
 * lf_world_quests_attach:
 * @session: a session
 *
 * The session's boards, made on the first call (object data of the
 * session): the save section, the hooks (each update, the new game, a
 * load, the change of space and map pixel, deaths, pick-ups, clicks)
 * and the guidance's objective source.  They do nothing while
 * `worldquests.enabled` is off.
 *
 * Returns: (transfer none): the boards
 */
LfWorldQuests *
lf_world_quests_attach(LfSession *session);

/**
 * lf_world_quests_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's boards
 */
LfWorldQuests *
lf_world_quests_get_for_session(LfSession *session);

/**
 * lf_world_quests_get_session:
 * @self: the boards
 *
 * Returns: (transfer none) (nullable): their session
 */
LfSession *
lf_world_quests_get_session(LfWorldQuests *self);

/**
 * lf_world_quests_is_enabled:
 * @self: the boards
 *
 * Returns: `worldquests.enabled` (always %TRUE without a configuration)
 */
gboolean
lf_world_quests_is_enabled(LfWorldQuests *self);

/**
 * lf_world_quests_get_seed:
 * @self: the boards
 *
 * Returns: the boards' seed
 */
guint64
lf_world_quests_get_seed(LfWorldQuests *self);

/* --- templates --- */

/**
 * lf_world_quests_add_templates:
 * @self: the boards
 * @text: a templates document (lf_world_quest_templates_parse())
 * @owner: (nullable): who adds them (a mod id)
 * @error: return location for a #GError
 *
 * Adds every template of @text, or none: a parse error, or an id that
 * is loaded already, is %LF_ERROR_INVALID_DATA.  Boards rolled before
 * keep their quests; later rolls draw from the new templates too.
 *
 * Returns: the number added, 0 on error
 */
guint
lf_world_quests_add_templates(
	LfWorldQuests  *self,
	const gchar    *text,
	const gchar    *owner,
	GError        **error
);

/**
 * lf_world_quests_remove_owner:
 * @self: the boards
 * @owner: an owner
 *
 * Removes the owner's templates (an unloaded mod); quests rolled from
 * them stay until they expire.
 *
 * Returns: the templates removed
 */
guint
lf_world_quests_remove_owner(
	LfWorldQuests *self,
	const gchar   *owner
);

/**
 * lf_world_quests_get_templates:
 * @self: the boards
 *
 * Returns: (transfer container) (element-type LfWorldQuestTemplate): the
 *   loaded templates in load order
 */
GPtrArray *
lf_world_quests_get_templates(LfWorldQuests *self);

/**
 * lf_world_quests_find_template:
 * @self: the boards
 * @id: a template id
 *
 * Returns: (transfer none) (nullable): the template
 */
LfWorldQuestTemplate *
lf_world_quests_find_template(
	LfWorldQuests *self,
	const gchar   *id
);

/* --- boards --- */

/**
 * lf_world_quests_get_board_size:
 * @self: the boards
 *
 * Returns: quests per board (`worldquests.board-size`)
 */
guint
lf_world_quests_get_board_size(LfWorldQuests *self);

/**
 * lf_world_quests_roll_board:
 * @self: the boards
 * @region: a region index
 * @now: game seconds now
 *
 * Makes the region's board when it has none (every slot rolled at
 * @now), else brings it up to @now (lf_world_quests_update()).
 *
 * Returns: %TRUE when the region can have a board (a known region with
 *   templates that fit)
 */
gboolean
lf_world_quests_roll_board(
	LfWorldQuests *self,
	gint           region,
	guint64        now
);

/**
 * lf_world_quests_get_board:
 * @self: the boards
 * @region: a region index
 *
 * Returns: (transfer container) (element-type LfWorldQuest): the
 *   region's quests by slot (done ones stay until they expire), empty
 *   without a board
 */
GPtrArray *
lf_world_quests_get_board(
	LfWorldQuests *self,
	gint           region
);

/**
 * lf_world_quests_get_regions:
 * @self: the boards
 *
 * Returns: (transfer full) (element-type gint): the regions with a
 *   board, in order
 */
GArray *
lf_world_quests_get_regions(LfWorldQuests *self);

/**
 * lf_world_quests_update:
 * @self: the boards
 * @now: game seconds now
 *
 * Every quest whose time ran out (its expiry at or before @now) leaves
 * its slot: an active one fails with %LF_HOOK_WORLD_QUEST_EXPIRED; the
 * slot rolls its next generation, which appears when the old one
 * expired (several at once after a long rest).  A new game day resets
 * the emissary's counts.
 *
 * Returns: the quests replaced
 */
guint
lf_world_quests_update(
	LfWorldQuests *self,
	guint64        now
);

/**
 * lf_world_quests_find:
 * @self: the boards
 * @uid: a world quest's uid
 *
 * Returns: (transfer none) (nullable): the quest still on a board
 */
LfWorldQuest *
lf_world_quests_find(
	LfWorldQuests *self,
	guint64        uid
);

/**
 * lf_world_quests_get_active:
 * @self: the boards
 *
 * Returns: (transfer container) (element-type LfWorldQuest): the quests
 *   taken up and not done, by uid
 */
GPtrArray *
lf_world_quests_get_active(LfWorldQuests *self);

/**
 * lf_world_quests_start:
 * @self: the boards
 * @uid: an offered quest
 * @error: return location for a #GError
 *
 * Takes the quest up: %LF_HOOK_WORLD_QUEST_STARTED, the objective's
 * start (a delivery's parcel), tracked in the quest log with
 * `quests.auto-track`.  %LF_ERROR_NOT_FOUND for no such quest,
 * %LF_ERROR_NOT_ALLOWED for one not offered or with the boards off.
 *
 * Returns: %TRUE when taken up
 */
gboolean
lf_world_quests_start(
	LfWorldQuests  *self,
	guint64         uid,
	GError        **error
);

/**
 * lf_world_quests_complete:
 * @self: the boards
 * @uid: an active quest
 * @error: return location for a #GError
 *
 * Finishes the quest now, as when its objective is met (scripts, tests,
 * the console): the rewards (attached: gold, the gear piece, the
 * reputation, the materials; the mount and the achievement), the
 * emissary's count and bonus, %LF_HOOK_WORLD_QUEST_COMPLETED.  The
 * objective takes away what it placed.  %LF_ERROR_NOT_FOUND,
 * %LF_ERROR_NOT_ALLOWED for one not active.
 *
 * Returns: %TRUE when done
 */
gboolean
lf_world_quests_complete(
	LfWorldQuests  *self,
	guint64         uid,
	GError        **error
);

/* --- the emissary, the totals --- */

/**
 * lf_world_quests_get_emissary_count:
 * @self: the boards
 *
 * Returns: quests in one region on one day for the bonus
 *   (`worldquests.emissary-count`; 0: no emissary)
 */
guint
lf_world_quests_get_emissary_count(LfWorldQuests *self);

/**
 * lf_world_quests_get_emissary_progress:
 * @self: the boards
 * @region: a region index
 *
 * Returns: quests done in @region on the emissary's day
 */
guint
lf_world_quests_get_emissary_progress(
	LfWorldQuests *self,
	gint           region
);

/**
 * lf_world_quests_is_emissary_paid:
 * @self: the boards
 * @region: a region index
 *
 * Returns: %TRUE when the bonus of @region was paid on the emissary's day
 */
gboolean
lf_world_quests_is_emissary_paid(
	LfWorldQuests *self,
	gint           region
);

/**
 * lf_world_quests_get_emissary_day:
 * @self: the boards
 *
 * Returns: the game day the counts are for
 */
guint64
lf_world_quests_get_emissary_day(LfWorldQuests *self);

/**
 * lf_world_quests_get_completed_total:
 * @self: the boards
 *
 * Returns: world quests done since the new game
 */
guint
lf_world_quests_get_completed_total(LfWorldQuests *self);

/**
 * lf_world_quests_get_mounts:
 * @self: the boards
 *
 * Returns: (transfer full) (array zero-terminated=1): the rare mounts
 *   earned (ids), every one the player ever won
 */
gchar **
lf_world_quests_get_mounts(LfWorldQuests *self);

/**
 * lf_world_quests_get_pending_mounts:
 * @self: the boards
 *
 * Returns: (transfer full) (array zero-terminated=1): the earned mounts
 *   (ids) the steeds have not taken yet (steeds off, no free stall)
 */
gchar **
lf_world_quests_get_pending_mounts(LfWorldQuests *self);

/**
 * lf_world_quests_grant_mounts:
 * @self: the boards
 *
 * Gives every pending mount to the player as a rare horse
 * (lf_steed_new_rare()) through lf_steeds_add(), so it can be called
 * and ridden like any steed.  A refusal keeps the rest pending; the
 * board's update tries again, and so does a new game's load.
 *
 * Returns: the mounts given now
 */
guint
lf_world_quests_grant_mounts(LfWorldQuests *self);

/**
 * lf_world_quests_get_materials:
 * @self: the boards
 *
 * Returns: (transfer full) (array zero-terminated=1): "material=count"
 *   of the materials paid without a materials bag (headless)
 */
gchar **
lf_world_quests_get_materials(LfWorldQuests *self);

/* --- persistence --- */

/**
 * lf_world_quests_save_state:
 * @self: the boards
 *
 * Returns: (transfer floating): the "worldquests" section (a{sv}:
 *   "version" u, "seed" t, "serial" t, "day" t, "boards" av, "emissary"
 *   a(iub), "mounts" as, "mounts-pending" as, "materials" a{si}, "completed" u)
 */
GVariant *
lf_world_quests_save_state(LfWorldQuests *self);

/**
 * lf_world_quests_restore_state:
 * @self: the boards
 * @state: what lf_world_quests_save_state() wrote
 * @error: return location for a #GError
 *
 * Staged: a state of another type, an unknown template's quest is
 * skipped (its slot rolls again), a malformed quest or objective is
 * %LF_ERROR_INVALID_DATA and changes nothing.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_world_quests_restore_state(
	LfWorldQuests  *self,
	GVariant       *state,
	GError        **error
);

/**
 * lf_world_quests_reset:
 * @self: the boards
 *
 * Forgets the boards, the emissary and the totals (a new game).
 */
void
lf_world_quests_reset(LfWorldQuests *self);

G_END_DECLS

#endif /* LF_WORLD_QUESTS_H */

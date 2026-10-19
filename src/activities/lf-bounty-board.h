/*
 * lf-bounty-board.h - the town bounty boards: kill and fetch bounties
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9.  A town's bounty board posts a few notices that turn
 * over every few days (data/tables/bounties.yaml): kill a pack of one
 * beast of the reader's tier, or bring a number of ingredients.  What a
 * board posts is a pure function of the world seed, the town's map
 * pixel, the period and the reader's level, so every board of a town
 * shows the same notices and a reload shows them again.  Taking one
 * moves it into the #LfBountyBoard's list; kills count from the
 * entity-died hook, fetches are handed in at a board; a finished bounty
 * is claimed at any board for gold and reputation with the region's
 * people.  The session side (which boards, the window, the gold) is
 * #LfActivities (lf-activities.h); see docs/activities/bounties.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BOUNTY_BOARD_H
#define LF_BOUNTY_BOARD_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LfBountyKind:
 * @LF_BOUNTY_KIND_KILL: kill a number of one enemy
 * @LF_BOUNTY_KIND_FETCH: bring a number of one item
 *
 * What a bounty asks.  Nicks "kill", "fetch".
 */
typedef enum {
	LF_BOUNTY_KIND_KILL,
	LF_BOUNTY_KIND_FETCH
} LfBountyKind;

GType lf_bounty_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOUNTY_KIND (lf_bounty_kind_get_type())

/**
 * LfBountyState:
 * @LF_BOUNTY_STATE_POSTED: on the board, not taken
 * @LF_BOUNTY_STATE_TAKEN: taken, not done
 * @LF_BOUNTY_STATE_DONE: the kills are made (or the items in hand): claim
 *   it at a board
 * @LF_BOUNTY_STATE_CLAIMED: paid
 * @LF_BOUNTY_STATE_EXPIRED: not done in time
 *
 * Where a bounty stands.  Nicks "posted", "taken", "done", "claimed",
 * "expired".
 */
typedef enum {
	LF_BOUNTY_STATE_POSTED,
	LF_BOUNTY_STATE_TAKEN,
	LF_BOUNTY_STATE_DONE,
	LF_BOUNTY_STATE_CLAIMED,
	LF_BOUNTY_STATE_EXPIRED
} LfBountyState;

GType lf_bounty_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOUNTY_STATE (lf_bounty_state_get_type())

/**
 * LfBounty:
 * @kind: kill or fetch
 * @state: where it stands
 * @town_x: the posting town's map pixel X
 * @town_y: its map pixel Y
 * @region: the town's region (its people pay the reputation)
 * @period: the board period it was posted in (day / period-days)
 * @slot: its place on the board, 0 ..
 * @level: the reader's level it was posted for
 * @mobile_id: the enemy to kill (kill bounties), else -1
 * @group: the item to bring (fetch bounties), else %LF_ITEM_GROUP_NONE
 * @group_index: its index in @group
 * @count: how many
 * @progress: kills made (fetch bounties: 0; the items are counted when
 *   handed in)
 * @gold: the reward
 * @reputation: the reputation with the region's people
 * @taken_day: the classic day it was taken (0 while posted)
 * @expires_day: the classic day it expires (0 while posted)
 * @target: (nullable): the enemy's or item's name, filled by the
 *   activities from the user's data (%NULL until then)
 * @issuer: who pinned it (an invented name)
 *
 * One notice of a bounty board.  Reference counted; a board's own
 * records are handed out borrowed.
 */
typedef struct {
	/*< private >*/
	gint           ref_count;
	/*< public >*/
	LfBountyKind   kind;
	LfBountyState  state;
	gint           town_x;
	gint           town_y;
	gint           region;
	guint          period;
	guint          slot;
	gint           level;
	gint           mobile_id;
	LfItemGroup    group;
	gint           group_index;
	gint           count;
	gint           progress;
	gint           gold;
	gint           reputation;
	guint          taken_day;
	guint          expires_day;
	gchar         *target;
	gchar         *issuer;
} LfBounty;

GType lf_bounty_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOUNTY (lf_bounty_get_type())

/**
 * lf_bounty_ref:
 * @self: a bounty
 *
 * Returns: (transfer full): @self
 */
LfBounty *
lf_bounty_ref(LfBounty *self);

/**
 * lf_bounty_unref:
 * @self: a bounty
 */
void
lf_bounty_unref(LfBounty *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfBounty, lf_bounty_unref)

/**
 * lf_bounty_get_key:
 * @self: a bounty
 *
 * Returns: (transfer full): "x,y:period:slot", the notice's stable key
 */
gchar *
lf_bounty_get_key(const LfBounty *self);

/**
 * lf_bounty_describe:
 * @self: a bounty
 *
 * Returns: (transfer full): one line for the board: "Kill 4 Giant Bats
 *   (2/4) - 64 gold"; the names from @target (a number when unknown)
 */
gchar *
lf_bounty_describe(const LfBounty *self);

/**
 * lf_bounty_board_tier:
 * @level: the reader's level
 *
 * Returns: the tier of data/tables/bounties.yaml the reader gets, from 0
 */
guint
lf_bounty_board_tier(gint level);

/**
 * lf_bounty_board_get_slots:
 *
 * Returns: notices a board posts (the table's `slots`)
 */
guint
lf_bounty_board_get_slots(void);

/**
 * lf_bounty_board_get_period_days:
 *
 * Returns: days a board's notices stay (the table's `period-days`)
 */
guint
lf_bounty_board_get_period_days(void);

/**
 * lf_bounty_board_generate:
 * @seed: the world seed
 * @town_x: the town's map pixel X
 * @town_y: its map pixel Y
 * @region: its region
 * @day: the classic day of the reading
 * @level: the reader's level
 *
 * The notices of a town's boards on @day for a reader of @level: a pure
 * function of its arguments (and the table).
 *
 * Returns: (transfer full) (element-type LfBounty): the posted bounties,
 *   in slot order
 */
GPtrArray *
lf_bounty_board_generate(
	guint64 seed,
	gint    town_x,
	gint    town_y,
	gint    region,
	guint   day,
	gint    level
);

#define LF_TYPE_BOUNTY_BOARD (lf_bounty_board_get_type())

G_DECLARE_FINAL_TYPE(LfBountyBoard, lf_bounty_board, LF, BOUNTY_BOARD, GObject)

/**
 * LfBountyBoard:
 *
 * The player's bounties: the ones taken (and their progress), and the
 * notices already taken so a board does not post them again.
 */

/**
 * lf_bounty_board_new:
 *
 * Returns: (transfer full): an empty list
 */
LfBountyBoard *
lf_bounty_board_new(void);

/**
 * lf_bounty_board_get_taken:
 * @self: an #LfBountyBoard
 *
 * Returns: (transfer none) (element-type LfBounty): the bounties taken and
 *   not yet claimed or expired
 */
GPtrArray *
lf_bounty_board_get_taken(LfBountyBoard *self);

/**
 * lf_bounty_board_get_max_taken:
 *
 * Returns: bounties the player may carry at once (the table's `max-taken`)
 */
guint
lf_bounty_board_get_max_taken(void);

/**
 * lf_bounty_board_was_taken:
 * @self: an #LfBountyBoard
 * @posted: a posted notice
 *
 * Returns: %TRUE when the notice was taken before (it no longer shows)
 */
gboolean
lf_bounty_board_was_taken(
	LfBountyBoard  *self,
	const LfBounty *posted
);

/**
 * lf_bounty_board_take:
 * @self: an #LfBountyBoard
 * @posted: a notice of lf_bounty_board_generate()
 * @day: today's classic day
 * @error: return location for a #GError
 *
 * Takes the notice: a copy enters the list as %LF_BOUNTY_STATE_TAKEN,
 * expiring after the table's `expire-days`.  Refused
 * (%LF_ERROR_NOT_ALLOWED) when it was taken already or the list is full.
 *
 * Returns: (transfer none) (nullable): the taken bounty
 */
LfBounty *
lf_bounty_board_take(
	LfBountyBoard   *self,
	const LfBounty  *posted,
	guint            day,
	GError         **error
);

/**
 * lf_bounty_board_record_kill:
 * @self: an #LfBountyBoard
 * @mobile_id: the enemy the player killed
 *
 * Counts a kill on the first taken kill bounty of that enemy; reaching
 * the count makes it %LF_BOUNTY_STATE_DONE.
 *
 * Returns: (transfer none) (nullable): the bounty that counted it
 */
LfBounty *
lf_bounty_board_record_kill(
	LfBountyBoard *self,
	gint           mobile_id
);

/**
 * lf_bounty_board_record_kill_in:
 * @self: an #LfBountyBoard
 * @mobile_id: the enemy the player killed
 * @region: the region the kill happened in, -1 when unknown
 *
 * As lf_bounty_board_record_kill(), but only a bounty posted in @region
 * counts the kill (activities.bounty-region-kills: the beasts the town
 * wants dead are those of its own country).  An unknown region counts
 * for every bounty.
 *
 * Returns: (transfer none) (nullable): the bounty that counted it
 */
LfBounty *
lf_bounty_board_record_kill_in(
	LfBountyBoard *self,
	gint           mobile_id,
	gint           region
);

/**
 * lf_bounty_board_expire:
 * @self: an #LfBountyBoard
 * @day: today's classic day
 *
 * Takes bounties past their day out of the list (a done one is kept: it
 * only waits to be claimed).
 *
 * Returns: how many expired
 */
guint
lf_bounty_board_expire(
	LfBountyBoard *self,
	guint          day
);

/**
 * lf_bounty_board_claim:
 * @self: an #LfBountyBoard
 * @bounty: a bounty of the list
 * @error: return location for a #GError
 *
 * Marks a done bounty claimed and takes it out of the list (the caller
 * pays it).  Refused with %LF_ERROR_NOT_ALLOWED while not done.
 *
 * Returns: %TRUE when claimed
 */
gboolean
lf_bounty_board_claim(
	LfBountyBoard  *self,
	LfBounty       *bounty,
	GError        **error
);

/**
 * lf_bounty_board_abandon:
 * @self: an #LfBountyBoard
 * @bounty: a bounty of the list
 *
 * Gives a bounty up: it leaves the list (and is not posted again).
 *
 * Returns: %TRUE when it was in the list
 */
gboolean
lf_bounty_board_abandon(
	LfBountyBoard *self,
	LfBounty      *bounty
);

/**
 * lf_bounty_board_clear:
 * @self: an #LfBountyBoard
 *
 * Forgets everything (a new game).
 */
void
lf_bounty_board_clear(LfBountyBoard *self);

/**
 * lf_bounty_board_save_state:
 * @self: an #LfBountyBoard
 *
 * Returns: (transfer full): `a{sv}`: "taken" (the bounties) and "keys"
 *   (the notices taken before)
 */
GVariant *
lf_bounty_board_save_state(LfBountyBoard *self);

/**
 * lf_bounty_board_restore_state:
 * @self: an #LfBountyBoard
 * @state: lf_bounty_board_save_state() output
 * @error: return location for a #GError
 *
 * Validates everything before replacing the list; on
 * %LF_ERROR_INVALID_DATA nothing changes.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_bounty_board_restore_state(
	LfBountyBoard  *self,
	GVariant       *state,
	GError        **error
);

G_END_DECLS

#endif /* LF_BOUNTY_BOARD_H */

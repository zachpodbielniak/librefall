/*
 * lf-activities.h - things to do: the session side of M13's activities
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9.  #LfActivities is attached to every session
 * (lf_activities_attach()) and runs eight small things to do, each
 * behind its own option of the `activities:` section, every one off by
 * default:
 *
 * | Option | What |
 * |--------+------|
 * | activities.bounty-boards | every other town bulletin board posts bounties (#LfBountyBoard) |
 * | activities.searchables | chests, crates, coffins, shelves, gravestones, sacks and remains can be searched once a day with a Luck roll |
 * | activities.world-items | small items lie on the floors of houses, shops and taverns and can be picked up |
 * | activities.ambient-text | now and then a line about the place, time and weather |
 * | activities.gravestones | gravestones are read for their epitaphs |
 * | activities.family-line | the family tree; retiring hands the game to an heir (activities.permadeath: so does death) |
 * | activities.tavern-games | Twenty-One and the mill board against patrons, for wagers |
 * | activities.arena | the arena league of the big cities |
 *
 * It owns the pieces (the bounty list, the searched objects, the items
 * lying in the world, the arena ladder, the account's family tree, the
 * game tables), handles the activate key on boards, searchables,
 * gravestones and world items, counts kills, pays rewards, keeps the
 * save section %LF_ACTIVITIES_SAVE_SECTION (version 2: M21 item states) and announces
 * what happens on %LF_HOOK_ACTIVITY_EVENT.  The windows are
 * lf-ui-activities.h; the script functions lf.activities.*.  See
 * docs/activities/00_index.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ACTIVITIES_H
#define LF_ACTIVITIES_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "activities/lf-activity-games.h"
#include "activities/lf-arena-league.h"
#include "activities/lf-bounty-board.h"
#include "activities/lf-family-line.h"
#include "activities/lf-world-lore.h"

G_BEGIN_DECLS

/**
 * LF_ACTIVITIES_SAVE_SECTION:
 * The save section of the activities (version 1): the bounties, the
 * objects searched and when, the items lying in the world, the arena
 * ladder.  The family tree is the account's file instead.
 */
#define LF_ACTIVITIES_SAVE_SECTION "activities"

/**
 * LF_ACTIVITIES_REACH:
 * Metres within which a searchable, a gravestone or an item lying in the
 * world is in reach of the activate key.
 */
#define LF_ACTIVITIES_REACH (2.5f)

/**
 * LfActivity:
 * @LF_ACTIVITY_BOUNTY_BOARDS: the bounty boards
 * @LF_ACTIVITY_SEARCHABLES: searching furniture and remains
 * @LF_ACTIVITY_WORLD_ITEMS: items lying in the world
 * @LF_ACTIVITY_AMBIENT_TEXT: the ambient lines
 * @LF_ACTIVITY_GRAVESTONES: reading gravestones
 * @LF_ACTIVITY_FAMILY_LINE: the family line
 * @LF_ACTIVITY_TAVERN_GAMES: cards and the mill board
 * @LF_ACTIVITY_ARENA: the arena league
 *
 * The switchable activities.  The nick of each is its option's key in
 * the `activities:` section ("bounty-boards" is
 * `activities.bounty-boards`).
 */
typedef enum {
	LF_ACTIVITY_BOUNTY_BOARDS,
	LF_ACTIVITY_SEARCHABLES,
	LF_ACTIVITY_WORLD_ITEMS,
	LF_ACTIVITY_AMBIENT_TEXT,
	LF_ACTIVITY_GRAVESTONES,
	LF_ACTIVITY_FAMILY_LINE,
	LF_ACTIVITY_TAVERN_GAMES,
	LF_ACTIVITY_ARENA
} LfActivity;

GType lf_activity_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ACTIVITY (lf_activity_get_type())

/**
 * LfWorldItem:
 * @id: the item's id among the items lying in the world, from 1
 * @space: the space key it lies in (lf_world_get_space_key())
 * @position: where it lies, engine space of that space (the gaps pass
 *   G1: the activities keep an exterior's items in their map pixel's
 *   fixed frame and lf_activities_get_world_items() hands them out at
 *   their engine positions of the moment)
 * @item: the item
 *
 * An item lying in the world.  Reference counted; the activities' own
 * records are handed out borrowed.
 */
typedef struct {
	/*< private >*/
	gint     ref_count;
	/*< public >*/
	guint    id;
	gchar   *space;
	gfloat   position[3];
	LfItem  *item;
} LfWorldItem;

GType lf_world_item_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_ITEM (lf_world_item_get_type())

/**
 * lf_world_item_ref:
 * @self: a world item
 *
 * Returns: (transfer full): @self
 */
LfWorldItem *
lf_world_item_ref(LfWorldItem *self);

/**
 * lf_world_item_unref:
 * @self: a world item
 */
void
lf_world_item_unref(LfWorldItem *self);

#define LF_TYPE_ACTIVITIES (lf_activities_get_type())

G_DECLARE_FINAL_TYPE(LfActivities, lf_activities, LF, ACTIVITIES, GObject)

/**
 * LfActivities:
 *
 * The activities of one session.
 */

/**
 * lf_activities_attach:
 * @session: an #LfSession
 *
 * Creates the session's activities (once; the session does it while it
 * is created), connects their hooks and registers their save section.
 * The family tree is read from the active profile's data directory.
 *
 * Returns: (transfer none): the activities
 */
LfActivities *
lf_activities_attach(LfSession *session);

/**
 * lf_activities_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's activities
 */
LfActivities *
lf_activities_get_for_session(LfSession *session);

/**
 * lf_activities_is_enabled:
 * @self: an #LfActivities
 * @activity: one activity
 *
 * Returns: %TRUE when its option is on
 */
gboolean
lf_activities_is_enabled(
	LfActivities *self,
	LfActivity    activity
);

/**
 * lf_activities_get_day:
 * @self: an #LfActivities
 *
 * Returns: today's classic day (the session clock's minutes / 1440)
 */
guint
lf_activities_get_day(LfActivities *self);

/* --- bounty boards --- */

/**
 * lf_activities_get_bounties:
 * @self: an #LfActivities
 *
 * Returns: (transfer none): the player's bounties
 */
LfBountyBoard *
lf_activities_get_bounties(LfActivities *self);

/**
 * lf_activities_get_postings:
 * @self: an #LfActivities
 *
 * The notices of the town the player stands in (any of its boards):
 * lf_bounty_board_generate() for today and the player's level, the ones
 * taken before left out, the targets named from the user's data.
 *
 * Returns: (transfer full) (element-type LfBounty): the notices (empty
 *   outside towns or with bounty boards off)
 */
GPtrArray *
lf_activities_get_postings(LfActivities *self);

/**
 * lf_activities_take_bounty:
 * @self: an #LfActivities
 * @slot: the notice's slot (#LfBounty.slot of lf_activities_get_postings())
 * @error: return location for a #GError
 *
 * Returns: (transfer none) (nullable): the bounty taken
 */
LfBounty *
lf_activities_take_bounty(
	LfActivities  *self,
	guint          slot,
	GError       **error
);

/**
 * lf_activities_claim_bounty:
 * @self: an #LfActivities
 * @index: the bounty's index in lf_bounty_board_get_taken()
 * @error: return location for a #GError
 *
 * Claims a bounty at a board: a kill bounty must be done; a fetch
 * bounty takes the items from the player's inventory (refused,
 * %LF_ERROR_NOT_ALLOWED, while the player has too few).  Pays the gold
 * and the reputation with the posting region's people.
 *
 * Returns: the gold paid, -1 with @error
 */
gint
lf_activities_claim_bounty(
	LfActivities  *self,
	guint          index,
	GError       **error
);

/**
 * lf_activities_abandon_bounty:
 * @self: an #LfActivities
 * @index: the bounty's index in lf_bounty_board_get_taken()
 *
 * Returns: %TRUE when there was such a bounty
 */
gboolean
lf_activities_abandon_bounty(
	LfActivities *self,
	guint         index
);

/**
 * lf_activities_count_items:
 * @self: an #LfActivities
 * @group: an item group
 * @group_index: an index in it
 *
 * Returns: items of that kind in the player's inventory (stacks counted)
 */
gint
lf_activities_count_items(
	LfActivities *self,
	LfItemGroup   group,
	gint          group_index
);

/**
 * lf_activities_is_bounty_board:
 * @self: an #LfActivities
 * @point: (array fixed-size=3): an engine point on a bulletin board
 *
 * Whether the board at @point is one of the town's bounty boards: the
 * town's boards in the order of their positions, every other one from
 * the first; a town with one board keeps it for news.
 *
 * Returns: %TRUE on a bounty board (with bounty boards on)
 */
gboolean
lf_activities_is_bounty_board(
	LfActivities *self,
	const gfloat *point
);

/* --- searchables and gravestones --- */

/**
 * lf_activities_search:
 * @self: an #LfActivities
 * @kind: what is searched
 * @key: its key (lf_searchable_key())
 * @out_find: (out caller-allocates) (optional): what was found
 * @error: return location for a #GError
 *
 * Searches an object: refused (%LF_ERROR_NOT_ALLOWED) when it was
 * searched today; else lf_searchable_roll() with the player's Luck and
 * level, the gold or item given to the player, the day recorded.
 *
 * Returns: %TRUE when searched (whatever was found)
 */
gboolean
lf_activities_search(
	LfActivities      *self,
	LfSearchableKind   kind,
	guint64            key,
	LfSearchFind      *out_find,
	GError           **error
);

/**
 * lf_activities_was_searched_today:
 * @self: an #LfActivities
 * @key: an object's key
 *
 * Returns: %TRUE when the object was searched today
 */
gboolean
lf_activities_was_searched_today(
	LfActivities *self,
	guint64       key
);

/**
 * lf_activities_find_searchable:
 * @self: an #LfActivities
 * @eye: (array fixed-size=3): the ray's origin, engine space
 * @direction: (array fixed-size=3): its unit direction
 * @out_kind: (out) (optional): what it is
 * @out_key: (out) (optional): its key
 *
 * The nearest searchable model or flat of the loaded scenes the ray
 * passes within reach (%LF_ACTIVITIES_REACH) of.
 *
 * Returns: %TRUE when one was found
 */
gboolean
lf_activities_find_searchable(
	LfActivities     *self,
	const gfloat     *eye,
	const gfloat     *direction,
	LfSearchableKind *out_kind,
	guint64          *out_key
);

/**
 * lf_activities_read_gravestone:
 * @self: an #LfActivities
 * @key: the stone's key
 *
 * Returns: (transfer full): the stone's epitaph (lf_epitaph_generate()
 *   with the world seed and the install's NAMEGEN.DAT when present)
 */
gchar *
lf_activities_read_gravestone(
	LfActivities *self,
	guint64       key
);

/* --- items lying in the world --- */

/**
 * lf_activities_place_item:
 * @self: an #LfActivities
 * @item: (transfer full): the item
 * @position: (array fixed-size=3): where it lies in the active space
 *
 * Returns: the world item's id, 0 when there is no active space
 */
guint
lf_activities_place_item(
	LfActivities *self,
	LfItem       *item,
	const gfloat *position
);

/**
 * lf_activities_get_world_items:
 * @self: an #LfActivities
 *
 * Returns: (transfer full) (element-type LfWorldItem): the items lying in
 *   the active space
 */
GPtrArray *
lf_activities_get_world_items(LfActivities *self);

/**
 * lf_activities_get_world_item_count:
 * @self: an #LfActivities
 *
 * Returns: items lying anywhere in the world
 */
guint
lf_activities_get_world_item_count(LfActivities *self);

/**
 * lf_activities_find_world_item:
 * @self: an #LfActivities
 * @eye: (array fixed-size=3): the ray's origin
 * @direction: (array fixed-size=3): its unit direction
 *
 * Returns: the id of the nearest item of the active space the ray passes
 *   in reach of, 0 for none
 */
guint
lf_activities_find_world_item(
	LfActivities *self,
	const gfloat *eye,
	const gfloat *direction
);

/**
 * lf_activities_pick_up:
 * @self: an #LfActivities
 * @id: a world item of the active space
 * @error: return location for a #GError
 *
 * Moves the item into the player's inventory (%LF_HOOK_ITEM_PICKED_UP).
 *
 * Returns: %TRUE when picked up
 */
gboolean
lf_activities_pick_up(
	LfActivities  *self,
	guint          id,
	GError       **error
);

/**
 * lf_activities_scatter_items:
 * @self: an #LfActivities
 *
 * Lays the active interior's items: the first time the player enters a
 * house, shop or tavern (with world items on), one to three small items
 * from the building's kind of goods on its treasure and spawn markers.
 * Called on %LF_HOOK_INTERIOR_ENTER.
 *
 * Returns: the items laid
 */
guint
lf_activities_scatter_items(LfActivities *self);

/* --- ambient text --- */

/**
 * lf_activities_get_ambient_context:
 * @self: an #LfActivities
 * @out_context: (out caller-allocates): where and when the player is (the
 *   strings are static)
 *
 * Returns: %FALSE when there is no world
 */
gboolean
lf_activities_get_ambient_context(
	LfActivities     *self,
	LfAmbientContext *out_context
);

/**
 * lf_activities_ambient_line:
 * @self: an #LfActivities
 * @force: show a line whatever the table's chance says
 *
 * Rolls for an ambient line now (the table's chance, unless @force) and
 * posts it on the message line.
 *
 * Returns: (transfer none) (nullable): the line shown
 */
const gchar *
lf_activities_ambient_line(
	LfActivities *self,
	gboolean      force
);

/* --- the family line --- */

/**
 * lf_activities_get_family_line:
 * @self: an #LfActivities
 *
 * Returns: (transfer none): the account's family tree
 */
LfFamilyLine *
lf_activities_get_family_line(LfActivities *self);

/**
 * lf_activities_record_family:
 * @self: an #LfActivities
 *
 * Writes the player into the family tree (and the file).
 *
 * Returns: (transfer none) (nullable): the player's member
 */
LfFamilyMember *
lf_activities_record_family(LfActivities *self);

/**
 * lf_activities_choose_heirloom:
 * @self: an #LfActivities
 *
 * Returns: (transfer none) (nullable): the player's most valuable item
 *   that is no gold, quest item or deed: the heirloom an heir receives
 */
LfItem *
lf_activities_choose_heirloom(LfActivities *self);

/**
 * lf_activities_continue_line:
 * @self: an #LfActivities
 * @fate: %LF_FAMILY_FATE_RETIRED, or %LF_FAMILY_FATE_DEAD for a death
 * @cause: (nullable): what ended the story
 * @error: return location for a #GError
 *
 * Ends the player's story and hands the game to an heir: the tree
 * records the end and the heir; a new level 1 character of the heir's
 * name, the same race and class, `activities.heir-gold-percent` percent
 * of the gold, every deed (the house) and the heirloom becomes the
 * player where the old one stood.  Refused with %LF_ERROR_NOT_ALLOWED
 * while the family line is off.
 *
 * Returns: (transfer none) (nullable): the heir's member
 */
LfFamilyMember *
lf_activities_continue_line(
	LfActivities  *self,
	LfFamilyFate   fate,
	const gchar   *cause,
	GError       **error
);

/**
 * lf_activities_heir_waits:
 * @self: an #LfActivities
 *
 * Returns: %TRUE when the player died with activities.permadeath on: the
 *   death screen hands the game to the heir instead of the title
 */
gboolean
lf_activities_heir_waits(LfActivities *self);

/* --- tavern games --- */

/**
 * lf_activities_in_tavern:
 * @self: an #LfActivities
 *
 * Returns: %TRUE inside a tavern
 */
gboolean
lf_activities_in_tavern(LfActivities *self);

/**
 * lf_activities_get_card_game:
 * @self: an #LfActivities
 *
 * Returns: (transfer none): the card table
 */
LfCardGame *
lf_activities_get_card_game(LfActivities *self);

/**
 * lf_activities_card_deal:
 * @self: an #LfActivities
 * @wager: the stake
 * @error: return location for a #GError
 *
 * Deals a hand of Twenty-One for @wager: refused (%LF_ERROR_NOT_ALLOWED)
 * with tavern games off, outside a tavern (unless a script runs it with
 * `activities.anywhere`), or when the player cannot cover the
 * stake.  A hand that ends at once is settled.
 *
 * Returns: %TRUE when dealt
 */
gboolean
lf_activities_card_deal(
	LfActivities  *self,
	gint           wager,
	GError       **error
);

/**
 * lf_activities_card_hit:
 * @self: an #LfActivities
 * @error: return location for a #GError
 *
 * Returns: %TRUE when a card was drawn (a bust settles the hand)
 */
gboolean
lf_activities_card_hit(
	LfActivities  *self,
	GError       **error
);

/**
 * lf_activities_card_stand:
 * @self: an #LfActivities
 * @error: return location for a #GError
 *
 * Stands; the patron plays and the hand is settled: a win pays the
 * stake, a natural one and a half times, a loss takes it.
 *
 * Returns: %TRUE when settled
 */
gboolean
lf_activities_card_stand(
	LfActivities  *self,
	GError       **error
);

/**
 * lf_activities_get_board_game:
 * @self: an #LfActivities
 *
 * Returns: (transfer none): the mill board
 */
LfBoardGame *
lf_activities_get_board_game(LfActivities *self);

/**
 * lf_activities_board_start:
 * @self: an #LfActivities
 * @wager: the stake
 * @error: return location for a #GError
 *
 * Sets up a new game of the mill board for @wager (as
 * lf_activities_card_deal() refuses).
 *
 * Returns: %TRUE when started
 */
gboolean
lf_activities_board_start(
	LfActivities  *self,
	gint           wager,
	GError       **error
);

/**
 * lf_activities_board_play:
 * @self: an #LfActivities
 * @move: the player's move
 * @error: return location for a #GError
 *
 * Plays the player's move, then the patron's answer; a won game pays
 * the stake, a lost one takes it, a draw neither.
 *
 * Returns: %TRUE when the move was legal
 */
gboolean
lf_activities_board_play(
	LfActivities       *self,
	const LfBoardMove  *move,
	GError            **error
);

/**
 * lf_activities_board_forfeit:
 * @self: an #LfActivities
 *
 * Gives up the game in play: the stake is lost.
 *
 * Returns: %TRUE when a game was in play
 */
gboolean
lf_activities_board_forfeit(LfActivities *self);

/**
 * lf_activities_get_board_wager:
 * @self: an #LfActivities
 *
 * Returns: the stake of the board game in play, 0 for none
 */
gint
lf_activities_get_board_wager(LfActivities *self);

/* --- the arena --- */

/**
 * lf_activities_get_arena:
 * @self: an #LfActivities
 *
 * Returns: (transfer none): the arena ladder
 */
LfArenaLeague *
lf_activities_get_arena(LfActivities *self);

/**
 * lf_activities_in_city:
 * @self: an #LfActivities
 *
 * Returns: %TRUE in a city (an arena's town), outside or in its buildings
 */
gboolean
lf_activities_in_city(LfActivities *self);

/**
 * lf_activities_arena_challenge:
 * @self: an #LfActivities
 * @error: return location for a #GError
 *
 * Challenges the champion one rank above the player: the entry fee is
 * paid and the champion (a plain enemy scaled to its rank) stands a few
 * paces before the player, hostile.  Killing it wins the rank and the
 * purse; dying or lf_activities_arena_forfeit() loses.  Refused
 * (%LF_ERROR_NOT_ALLOWED) with the arena off, outside a city, during a
 * fight, without the fee or at the top of the ladder.
 *
 * Returns: the champion's load id, 0 with @error
 */
guint64
lf_activities_arena_challenge(
	LfActivities  *self,
	GError       **error
);

/**
 * lf_activities_arena_forfeit:
 * @self: an #LfActivities
 *
 * Yields the fight in progress (the champion leaves).
 *
 * Returns: %TRUE when a fight was in progress
 */
gboolean
lf_activities_arena_forfeit(LfActivities *self);

/**
 * lf_activities_get_arena_fight:
 * @self: an #LfActivities
 *
 * Returns: the load id of the champion being fought, 0 for none
 */
guint64
lf_activities_get_arena_fight(LfActivities *self);

/* --- windows and texts for the presentation --- */

/**
 * lf_activities_request_window:
 * @self: an #LfActivities
 * @kind: a window kind
 *
 * Asks the game window to open @kind (a board was activated); headless
 * runs read it with lf_activities_take_window().
 */
void
lf_activities_request_window(
	LfActivities   *self,
	LfUiWindowKind  kind
);

/**
 * lf_activities_take_window:
 * @self: an #LfActivities
 * @out_kind: (out): the window asked for
 *
 * Returns: %TRUE when a window was asked for since the last call
 */
gboolean
lf_activities_take_window(
	LfActivities   *self,
	LfUiWindowKind *out_kind
);

/**
 * lf_activities_get_last_text:
 * @self: an #LfActivities
 *
 * Returns: (transfer none) (nullable): the last text shown in a box (an
 *   epitaph)
 */
const gchar *
lf_activities_get_last_text(LfActivities *self);

/**
 * lf_activities_take_text:
 * @self: an #LfActivities
 *
 * Returns: (transfer full) (nullable): a text to show in a message box
 *   that was not taken yet (the game window shows it)
 */
gchar *
lf_activities_take_text(LfActivities *self);

/**
 * lf_activities_reset:
 * @self: an #LfActivities
 *
 * Forgets the session's activities (a new game; the family tree stays).
 */
void
lf_activities_reset(LfActivities *self);

/**
 * lf_activities_save_state:
 * @self: an #LfActivities
 *
 * Returns: (transfer full): the save section's `a{sv}`: "bounties",
 *   "searched" (`a{st}`: key in hex -> day), "items" (`a(sdddv)`: space,
 *   x, y, z, the item's state), "scattered" (`as`: spaces laid), "arena"
 */
GVariant *
lf_activities_save_state(LfActivities *self);

/**
 * lf_activities_restore_state:
 * @self: an #LfActivities
 * @state: lf_activities_save_state() output
 * @error: return location for a #GError
 *
 * Validates every part before applying any; on %LF_ERROR_INVALID_DATA
 * nothing changes.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_activities_restore_state(
	LfActivities  *self,
	GVariant      *state,
	GError       **error
);

G_END_DECLS

#endif /* LF_ACTIVITIES_H */

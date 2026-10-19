/*
 * lf-hunts.h - hunts in a session: the boards, the hunt, the vendor
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.3 (docs/entity/hunts.org).  #LfHunts runs the player's
 * hunts (hunts.enabled): a hunt board in taverns and guild halls offers
 * named prey of the day and the living revenants of the feud ledger; the
 * player takes one at a difficulty and follows its signs across the
 * wilderness (each found by walking to the map mark, or heard as a
 * rumour), the area where it lairs shrinking with each; on hard and
 * nightmare hunts it harries the player on a schedule (minions, curses,
 * theft); tracked close it may ambush; killed it pays gold, a tiered
 * piece of gear and hunt marks spent at the hunt vendor.  Saved as the
 * section "hunts" (version 1).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_HUNTS_H
#define LF_HUNTS_H

#include <glib-object.h>

#include "lf-types.h"
#include "hunts/lf-prey.h"
#include "entity/lf-enemy.h"
#include "items/lf-item.h"

G_BEGIN_DECLS

/**
 * LF_HUNTS_HOOK_OWNER:
 * The owner tag of the hook handlers #LfHunts connects.
 */
#define LF_HUNTS_HOOK_OWNER "hunts"

/**
 * LF_HUNTS_SAVE_SECTION:
 * The save section of the hunts (version 1).
 */
#define LF_HUNTS_SAVE_SECTION "hunts"

/**
 * LF_HUNTS_BOARD_PREY:
 * Fresh prey a board offers a day.
 */
#define LF_HUNTS_BOARD_PREY (4)

/**
 * LF_HUNTS_BOARD_REVENANTS:
 * Revenants of the ledger a board offers at most.
 */
#define LF_HUNTS_BOARD_REVENANTS (2)

/**
 * LF_HUNTS_PIN_PREFIX:
 * The name prefix of the hunts' map pins.
 */
#define LF_HUNTS_PIN_PREFIX "Hunt: "

/**
 * LF_HUNTS_TAKEN_MAX:
 * Board offers taken that a character remembers (the newest).
 */
#define LF_HUNTS_TAKEN_MAX (64)

#define LF_TYPE_HUNTS (lf_hunts_get_type())
G_DECLARE_FINAL_TYPE(LfHunts, lf_hunts, LF, HUNTS, GObject)

/**
 * LfHunts:
 *
 * A session's hunts (object data of the session, made once by
 * lf_hunts_attach()).  Signals:
 *
 * - #LfHunts::started (#LfPrey) when a hunt began;
 * - #LfHunts::sign-found (#LfPrey, #LfHuntSignKind, index, text) when a
 *   sign was found or heard;
 * - #LfHunts::revealed (#LfPrey) when the last sign revealed the lair;
 * - #LfHunts::tormented (#LfPrey, #LfHuntTorment, text) when the prey
 *   harried the player;
 * - #LfHunts::ambushed (#LfPrey, #LfEnemy) when it struck first;
 * - #LfHunts::stood (#LfPrey, #LfEnemy) when it stood at its lair;
 * - #LfHunts::ended (#LfPrey, #LfHuntOutcome, text) when a hunt ended;
 * - #LfHunts::changed after any change.
 */

/**
 * LfHunts::started:
 * @self: the hunts
 * @prey: the prey
 */

/**
 * LfHunts::sign-found:
 * @self: the hunts
 * @prey: the prey
 * @kind: an #LfHuntSignKind
 * @index: the sign (0 the first)
 * @text: what the player reads
 */

/**
 * LfHunts::revealed:
 * @self: the hunts
 * @prey: the prey
 */

/**
 * LfHunts::tormented:
 * @self: the hunts
 * @prey: the prey
 * @torment: an #LfHuntTorment
 * @text: what the player reads
 */

/**
 * LfHunts::ambushed:
 * @self: the hunts
 * @prey: the prey
 * @enemy: its foe
 */

/**
 * LfHunts::stood:
 * @self: the hunts
 * @prey: the prey
 * @enemy: its foe
 */

/**
 * LfHunts::ended:
 * @self: the hunts
 * @prey: the prey
 * @outcome: an #LfHuntOutcome
 * @text: what the player reads (the rewards)
 */

/**
 * LfHunts::changed:
 * @self: the hunts
 */

/**
 * lf_hunts_attach:
 * @session: an #LfSession
 *
 * The session's hunts: the hunt's walk, torment, ambush and stand every
 * %LF_HOOK_POST_UPDATE, the prey's strength on %LF_HOOK_ENTITY_SPAWNED,
 * a kill on %LF_HOOK_ENTITY_DIED, a revenant prey's end on
 * %LF_HOOK_REVENANT_ENDED (and its return on
 * %LF_HOOK_REVENANT_RETURNED), a nightmare hunt's failure on
 * %LF_HOOK_PLAYER_DIED, the curses on %LF_HOOK_FORMULA_MOVE_SPEED and
 * %LF_HOOK_FORMULA_TO_HIT, a fresh state on %LF_HOOK_NEW_GAME and the
 * prey relinked on %LF_HOOK_LOAD.  Registers the save section
 * %LF_HUNTS_SAVE_SECTION.
 *
 * Returns: (transfer none): the hunts
 */
LfHunts *
lf_hunts_attach(LfSession *session);

/**
 * lf_hunts_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's hunts
 */
LfHunts *
lf_hunts_get_for_session(LfSession *session);

/**
 * lf_hunts_get_session:
 * @self: an #LfHunts
 *
 * Returns: (transfer none) (nullable): its session
 */
LfSession *
lf_hunts_get_session(LfHunts *self);

/**
 * lf_hunts_is_enabled:
 * @self: an #LfHunts
 *
 * Returns: the option hunts.enabled
 */
gboolean
lf_hunts_is_enabled(LfHunts *self);

/* --- the board --- */

/**
 * lf_hunts_get_lair_dungeon:
 * @self: an #LfHunts
 * @out_name: (out) (optional) (transfer none): the dungeon's name
 * @out_map_x: (out) (optional): its map pixel
 * @out_map_y: (out) (optional): its map pixel
 *
 * Gaps (G10, hunts.dungeon-lairs): the dungeon the hunt's prey lairs in:
 * the nearest dungeon within two map pixels of the lair.  Revealed, the
 * lair moves to it (the pins and the tracker lead there) and the prey
 * waits inside, standing deep in it when the player enters.
 *
 * Returns: %FALSE with the option off, without a hunt, or no dungeon near
 */
gboolean
lf_hunts_get_lair_dungeon(
	LfHunts      *self,
	const gchar **out_name,
	gint         *out_map_x,
	gint         *out_map_y
);

/**
 * lf_hunts_board_available:
 * @self: an #LfHunts
 *
 * Returns: %TRUE where the player may read a hunt board: inside a
 *   tavern or a guild hall, (gaps) within %LF_HUNTS_BOARD_REACH of the
 *   town bulletin board last used for the hunts (lf_hunts_use_board()),
 *   anywhere with hunts.board-anywhere; with hunts.enabled
 */
gboolean
lf_hunts_board_available(LfHunts *self);

/**
 * LF_HUNTS_BOARD_REACH:
 *
 * Gaps (G10): metres from a town bulletin board within which its hunt
 * board is read.
 */
#define LF_HUNTS_BOARD_REACH (4.0f)

/**
 * lf_hunts_use_board:
 * @self: an #LfHunts
 * @centre: (array fixed-size=3): the bulletin board's centre (engine)
 *
 * Gaps (G10): the hunt board as a world object.  The town's bulletin
 * boards carry the hunters' notices: activating one in reach (the
 * session's activate hook does it) records the board, so
 * lf_hunts_board_available() holds near it, and emits
 * #LfHunts::board-requested for the windows.
 *
 * Returns: %FALSE with hunts off
 */
gboolean
lf_hunts_use_board(
	LfHunts      *self,
	const gfloat *centre
);

/**
 * lf_hunts_get_board_point:
 * @self: an #LfHunts
 * @out_centre: (out caller-allocates) (array fixed-size=3) (optional):
 *   the centre of the bulletin board last used
 *
 * Returns: %TRUE once a bulletin board was used
 */
gboolean
lf_hunts_get_board_point(
	LfHunts *self,
	gfloat  *out_centre
);

/**
 * LfHunts::board-requested:
 * @hunts: the #LfHunts
 *
 * Gaps (G10): a town bulletin board was used with hunts on; the windows
 * offer its news and its hunt board.
 */

/**
 * lf_hunts_list_board:
 * @self: an #LfHunts
 *
 * The board of the player's location today: %LF_HUNTS_BOARD_PREY fresh
 * prey (seeded by the character, the location and the day; those
 * taken are gone) at normal difficulty, then up to
 * %LF_HUNTS_BOARD_REVENANTS living revenants of the ledger that bide
 * (strongest first).  Empty outside a location or without the enemy
 * catalog.  Offers do not check the place (lf_hunts_board_available()).
 *
 * Returns: (transfer full) (element-type LfPrey): the offers
 */
GPtrArray *
lf_hunts_list_board(LfHunts *self);

/**
 * lf_hunts_get_offer:
 * @self: an #LfHunts
 * @index: an offer of lf_hunts_list_board()
 * @difficulty: the difficulty to read it at
 *
 * Returns: (transfer full) (nullable): offer @index as it would be
 *   hunted at @difficulty (its level, rank, powers and name)
 */
LfPrey *
lf_hunts_get_offer(
	LfHunts          *self,
	guint             index,
	LfHuntDifficulty  difficulty
);

/**
 * lf_hunts_accept:
 * @self: an #LfHunts
 * @index: an offer of lf_hunts_list_board()
 * @difficulty: the difficulty
 * @error: return location for a #GError
 *
 * Takes offer @index at @difficulty: the hunt begins at the board (its
 * location's map pixel), the lair is set from the prey's seed, the
 * first torment is scheduled, the next sign is marked,
 * %LF_HOOK_HUNT_STARTED and #LfHunts::started.  %LF_ERROR_NOT_ALLOWED
 * with a hunt under way, %LF_ERROR_NOT_FOUND for an offer that is not
 * on the board.
 *
 * Returns: (transfer none) (nullable): the prey
 */
LfPrey *
lf_hunts_accept(
	LfHunts           *self,
	guint              index,
	LfHuntDifficulty   difficulty,
	GError           **error
);

/* --- the hunt under way --- */

/**
 * lf_hunts_get_prey:
 * @self: an #LfHunts
 *
 * Returns: (transfer none) (nullable): the prey of the hunt under way
 */
LfPrey *
lf_hunts_get_prey(LfHunts *self);

/**
 * lf_hunts_get_hunt_id:
 * @self: an #LfHunts
 *
 * Returns: the number of the hunt under way (from 1), 0 for none
 */
guint
lf_hunts_get_hunt_id(LfHunts *self);

/**
 * lf_hunts_get_signs_found:
 * @self: an #LfHunts
 *
 * Returns: signs of the hunt under way found so far
 */
guint
lf_hunts_get_signs_found(LfHunts *self);

/**
 * lf_hunts_get_signs_needed:
 * @self: an #LfHunts
 *
 * Returns: signs that reveal its lair (0 without a hunt)
 */
guint
lf_hunts_get_signs_needed(LfHunts *self);

/**
 * lf_hunts_is_revealed:
 * @self: an #LfHunts
 *
 * Returns: %TRUE once every sign was found: the lair is known
 */
gboolean
lf_hunts_is_revealed(LfHunts *self);

/**
 * lf_hunts_get_sign:
 * @self: an #LfHunts
 * @index: a found sign
 * @out_kind: (out) (optional): what it was
 * @out_x: (out) (optional): its world X
 * @out_z: (out) (optional): its world Z
 *
 * Returns: %TRUE when sign @index was found
 */
gboolean
lf_hunts_get_sign(
	LfHunts        *self,
	guint           index,
	LfHuntSignKind *out_kind,
	gdouble        *out_x,
	gdouble        *out_z
);

/**
 * lf_hunts_get_next_sign:
 * @self: an #LfHunts
 * @out_x: (out) (optional): its world X
 * @out_z: (out) (optional): its world Z
 *
 * Returns: %TRUE while a sign is left to find (its spot, the map mark)
 */
gboolean
lf_hunts_get_next_sign(
	LfHunts *self,
	gdouble *out_x,
	gdouble *out_z
);

/**
 * lf_hunts_get_lair:
 * @self: an #LfHunts
 * @out_x: (out) (optional): the lair's world X
 * @out_z: (out) (optional): the lair's world Z
 *
 * The lair of the hunt under way (known to the player once revealed).
 *
 * Returns: %TRUE with a hunt
 */
gboolean
lf_hunts_get_lair(
	LfHunts *self,
	gdouble *out_x,
	gdouble *out_z
);

/**
 * lf_hunts_get_search_radius:
 * @self: an #LfHunts
 *
 * Returns: metres round the last sign (the board at first) within which
 *   the prey lairs (lf_hunt_search_radius()), 0 once revealed or
 *   without a hunt
 */
gdouble
lf_hunts_get_search_radius(LfHunts *self);

/**
 * lf_hunts_find_signs:
 * @self: an #LfHunts
 * @world_x: the player's world X
 * @world_z: the player's world Z
 *
 * The walk: finds the next sign when (@world_x, @world_z) is within
 * %LF_HUNT_SIGN_FIND_METRES of it (#LfHunts::sign-found; the last one
 * reveals the lair).  Run by lf_hunts_update() in the wilderness.
 *
 * Returns: %TRUE when a sign was found
 */
gboolean
lf_hunts_find_signs(
	LfHunts *self,
	gdouble  world_x,
	gdouble  world_z
);

/**
 * lf_hunts_ask_rumour:
 * @self: an #LfHunts
 * @error: return location for a #GError
 *
 * Asks about the prey at a board: once a game day, a witness's rumour
 * counts as the next sign (%LF_HUNT_SIGN_RUMOUR).
 * %LF_ERROR_NOT_ALLOWED without a hunt, once revealed or when asked
 * today already.  The place is the caller's to check.
 *
 * Returns: %TRUE when a rumour was heard
 */
gboolean
lf_hunts_ask_rumour(
	LfHunts  *self,
	GError  **error
);

/**
 * lf_hunts_get_prey_enemy:
 * @self: an #LfHunts
 *
 * Returns: (transfer none) (nullable): the prey's foe standing in the
 *   active space
 */
LfEnemy *
lf_hunts_get_prey_enemy(LfHunts *self);

/**
 * lf_hunts_stand_prey:
 * @self: an #LfHunts
 * @feet: (array fixed-size=3): engine position in the active space
 * @error: return location for a #GError
 *
 * The prey stands at @feet, hunting the player: a board prey spawns its
 * kind at its level, promoted to its rank with its powers, its health
 * and blows scaled by the difficulty and its name; a revenant prey
 * stands through the ledger (lf_revenants_stand()).
 * %LF_ERROR_NOT_ALLOWED without a hunt or when it stands already.
 *
 * Returns: (transfer none) (nullable): its foe
 */
LfEnemy *
lf_hunts_stand_prey(
	LfHunts       *self,
	const gfloat  *feet,
	GError       **error
);

/**
 * lf_hunts_ambush:
 * @self: an #LfHunts
 * @error: return location for a #GError
 *
 * The prey strikes first: it stands four metres behind the player (away
 * from its lair) and lands lf_hunt_ambush_blow(); #LfHunts::ambushed.
 * Run by the walk when the player comes close and the roll
 * (lf_hunt_ambush_roll()) says so; scripts may force it.
 *
 * Returns: (transfer none) (nullable): its foe
 */
LfEnemy *
lf_hunts_ambush(
	LfHunts  *self,
	GError  **error
);

/**
 * lf_hunts_get_ambush_attempts:
 * @self: an #LfHunts
 *
 * Returns: the approaches rolled for an ambush so far
 */
guint
lf_hunts_get_ambush_attempts(LfHunts *self);

/**
 * lf_hunts_get_next_torment:
 * @self: an #LfHunts
 *
 * Returns: the game time (seconds) of the next torment, 0 for none
 *   (normal hunts, hunts.torment off, no hunt)
 */
guint64
lf_hunts_get_next_torment(LfHunts *self);

/**
 * lf_hunts_get_torment_count:
 * @self: an #LfHunts
 *
 * Returns: torments of the hunt under way so far
 */
guint
lf_hunts_get_torment_count(LfHunts *self);

/**
 * lf_hunts_torment:
 * @self: an #LfHunts
 * @error: return location for a #GError
 *
 * Runs the next torment of the schedule now (lf_hunt_torment_kind();
 * minions only where foes may stand: the wilderness or a dungeon) and
 * schedules the one after; #LfHunts::tormented.  Run by the tick when
 * its time comes; scripts may force it.  %LF_ERROR_NOT_ALLOWED without
 * a hard or nightmare hunt, or for minions in a town or interior (it
 * waits).
 *
 * Returns: the torment run
 */
LfHuntTorment
lf_hunts_torment(
	LfHunts  *self,
	GError  **error
);

/**
 * lf_hunts_get_curse_left:
 * @self: an #LfHunts
 * @torment: %LF_HUNT_TORMENT_HOBBLE or %LF_HUNT_TORMENT_UNNERVE
 *
 * Returns: game seconds the curse still lasts, 0 for none
 */
guint64
lf_hunts_get_curse_left(
	LfHunts       *self,
	LfHuntTorment  torment
);

/**
 * lf_hunts_get_stash:
 * @self: an #LfHunts
 *
 * Returns: gold the prey stole (returned with its death)
 */
gint
lf_hunts_get_stash(LfHunts *self);

/**
 * lf_hunts_abandon:
 * @self: an #LfHunts
 * @error: return location for a #GError
 *
 * Gives up the hunt (its standing foe leaves, a revenant bides again,
 * the stolen gold is lost): %LF_HOOK_HUNT_ENDED (=abandoned=).
 * %LF_ERROR_NOT_ALLOWED without a hunt.
 *
 * Returns: %TRUE when a hunt was abandoned
 */
gboolean
lf_hunts_abandon(
	LfHunts  *self,
	GError  **error
);

/**
 * lf_hunts_describe:
 * @self: an #LfHunts
 *
 * The hunt tracker's lines: the prey and the difficulty, the signs and
 * where the next one (or the lair) lies from the player, the area left,
 * the curses and the stolen gold.
 *
 * Returns: (transfer full) (array zero-terminated=1): the lines, empty
 *   without a hunt
 */
gchar **
lf_hunts_describe(LfHunts *self);

/* --- the record of the character --- */

/**
 * lf_hunts_get_currency:
 * @self: an #LfHunts
 *
 * Returns: hunt marks the player holds
 */
gint
lf_hunts_get_currency(LfHunts *self);

/**
 * lf_hunts_set_currency:
 * @self: an #LfHunts
 * @marks: hunt marks (0 ..)
 */
void
lf_hunts_set_currency(
	LfHunts *self,
	gint     marks
);

/**
 * lf_hunts_get_completed:
 * @self: an #LfHunts
 * @difficulty: a difficulty
 *
 * Returns: prey slain at @difficulty
 */
guint
lf_hunts_get_completed(
	LfHunts          *self,
	LfHuntDifficulty  difficulty
);

/* --- the hunt vendor --- */

/**
 * lf_hunt_vendor_get_count:
 *
 * Returns: the hunt vendor's wares
 */
guint
lf_hunt_vendor_get_count(void);

/**
 * lf_hunt_vendor_get_label:
 * @index: a ware
 *
 * Returns: (transfer none) (nullable): its name ("Hunter's lure",
 *   "Rare weapon", ...)
 */
const gchar *
lf_hunt_vendor_get_label(guint index);

/**
 * lf_hunt_vendor_get_cost:
 * @index: a ware
 *
 * Returns: its price in hunt marks, -1 for no ware
 */
gint
lf_hunt_vendor_get_cost(guint index);

/**
 * lf_hunts_vendor_buy:
 * @self: an #LfHunts
 * @index: a ware
 * @out_item: (out) (optional) (transfer full) (nullable): the piece put
 *   into the player's pack, %NULL for the lure
 * @error: return location for a #GError
 *
 * Pays the marks: a piece of gear of the ware's tier at the player's
 * level, or the lure (the next sign, as a rumour, at once).
 * %LF_ERROR_NOT_ALLOWED short of marks, or for the lure without a hunt
 * that has signs left; %LF_ERROR_NOT_FOUND for no ware.
 *
 * Returns: %TRUE when bought
 */
gboolean
lf_hunts_vendor_buy(
	LfHunts   *self,
	guint      index,
	LfItem   **out_item,
	GError   **error
);

/**
 * lf_hunts_set_vendor_slot:
 * @self: an #LfHunts
 * @slot: the armour slot the vendor's armour wares are made in
 *
 * Gaps (G10): "Rare armour" and "Epic armour" used to be a random piece;
 * with a slot chosen they are a cuirass, gauntlets, greaves, a pauldron, a
 * helm, boots or a shield (the board window's slot button; scripts pass it
 * to lf.hunts.buy()).  %LF_HUNT_ARMOR_ANY is the old random piece.  Not
 * saved: it is a preference of the window.
 */
void
lf_hunts_set_vendor_slot(
	LfHunts         *self,
	LfHuntArmorSlot  slot
);

/**
 * lf_hunts_get_vendor_slot:
 * @self: an #LfHunts
 *
 * Returns: the armour slot the vendor's armour wares are made in
 */
LfHuntArmorSlot
lf_hunts_get_vendor_slot(LfHunts *self);

/**
 * lf_hunt_armor_slot_get_label:
 * @slot: a slot
 *
 * Returns: (transfer none): its name ("Any piece", "Helm", ...)
 */
const gchar *
lf_hunt_armor_slot_get_label(LfHuntArmorSlot slot);

/* --- the tick and the state --- */

/**
 * lf_hunts_update:
 * @self: an #LfHunts
 * @delta: seconds of simulation
 *
 * The hunt's walk in the wilderness (signs, the close approach's ambush
 * roll, the revealed prey's stand) and its torment schedule (attached:
 * every post-update).
 */
void
lf_hunts_update(
	LfHunts *self,
	gdouble  delta
);

/**
 * lf_hunts_save_state:
 * @self: an #LfHunts
 *
 * Returns: (transfer full): the state (a{sv}: "salt", "currency",
 *   "next-hunt", "completed", "taken", "rumour-day" and, with a hunt,
 *   "hunt")
 */
GVariant *
lf_hunts_save_state(LfHunts *self);

/**
 * lf_hunts_restore_state:
 * @self: an #LfHunts
 * @state: a state of lf_hunts_save_state()
 * @error: return location for a #GError
 *
 * Replaces the state.  Everything is checked first: a bad state changes
 * nothing (%LF_ERROR_INVALID_DATA).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_hunts_restore_state(
	LfHunts   *self,
	GVariant  *state,
	GError   **error
);

/**
 * lf_hunts_clear:
 * @self: an #LfHunts
 *
 * No hunt, no marks, a fresh board salt (a new game).
 */
void
lf_hunts_clear(LfHunts *self);

G_END_DECLS

#endif /* LF_HUNTS_H */

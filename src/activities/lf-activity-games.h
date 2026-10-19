/*
 * lf-activity-games.h - the tavern games: Twenty-One and the mill board
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9.  Two games a player can sit down to in a tavern,
 * against a patron who plays by fixed rules:
 *
 * - #LfCardGame, Twenty-One with a Daggerfall-flavoured deck (Daggers,
 *   Wands, Crowns and Moons; Ace, two to ten, Knight, Queen, King): the
 *   player draws while the hand is under 22, the patron deals himself
 *   while under 17; closest to 21 wins, a two-card 21 is a "natural".
 * - #LfBoardGame, the mill board (a nine men's morris): 24 points on
 *   three squares, nine stones each, placed, then moved along the lines
 *   (flown anywhere with three left); three in a line (a mill) takes an
 *   opponent's stone that is not in a mill unless every one is; a side
 *   with two stones, or no move, loses; 200 plies without a winner is a
 *   draw.  The patron searches two plies ahead.
 *
 * Both are pure rules on a seeded #LfRandom: the same seed deals the
 * same cards and the patron answers the same way.  Wagers and the
 * windows are the activities' (lf-activities.h, docs/activities/games.org).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ACTIVITY_GAMES_H
#define LF_ACTIVITY_GAMES_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/* =========================================================================
 * Twenty-One
 * ========================================================================= */

/**
 * LF_CARD_GAME_DECK_SIZE:
 * Cards in the deck (four suits of thirteen).
 */
#define LF_CARD_GAME_DECK_SIZE (52)

/**
 * LF_CARD_GAME_DEALER_STANDS:
 * The patron stands on this total or more.
 */
#define LF_CARD_GAME_DEALER_STANDS (17)

/**
 * LfCardGamePhase:
 * @LF_CARD_GAME_PHASE_BETTING: no hand dealt; lf_card_game_deal() starts one
 * @LF_CARD_GAME_PHASE_PLAYER: the player's turn (hit or stand)
 * @LF_CARD_GAME_PHASE_DONE: the hand is over; lf_card_game_get_outcome() says how
 *
 * Where a hand of Twenty-One stands.  Nicks "betting", "player", "done".
 */
typedef enum {
	LF_CARD_GAME_PHASE_BETTING,
	LF_CARD_GAME_PHASE_PLAYER,
	LF_CARD_GAME_PHASE_DONE
} LfCardGamePhase;

GType lf_card_game_phase_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CARD_GAME_PHASE (lf_card_game_phase_get_type())

/**
 * LfCardGameOutcome:
 * @LF_CARD_GAME_OUTCOME_NONE: the hand is not over
 * @LF_CARD_GAME_OUTCOME_WIN: the player won (pays the wager again)
 * @LF_CARD_GAME_OUTCOME_NATURAL: the player's first two cards made 21
 *   (pays one and a half times the wager)
 * @LF_CARD_GAME_OUTCOME_PUSH: a tie (the wager comes back)
 * @LF_CARD_GAME_OUTCOME_LOSE: the patron won (the wager is lost)
 *
 * How a hand ended.  Nicks "none", "win", "natural", "push", "lose".
 */
typedef enum {
	LF_CARD_GAME_OUTCOME_NONE,
	LF_CARD_GAME_OUTCOME_WIN,
	LF_CARD_GAME_OUTCOME_NATURAL,
	LF_CARD_GAME_OUTCOME_PUSH,
	LF_CARD_GAME_OUTCOME_LOSE
} LfCardGameOutcome;

GType lf_card_game_outcome_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CARD_GAME_OUTCOME (lf_card_game_outcome_get_type())

/**
 * lf_card_name:
 * @card: a card, 0 .. %LF_CARD_GAME_DECK_SIZE - 1 (suit * 13 + rank - 1)
 *
 * Returns: (transfer full): "Knight of Crowns", "Ace of Moons"; "?" for
 *   a value outside the deck
 */
gchar *
lf_card_name(gint card);

/**
 * lf_card_points:
 * @card: a card
 *
 * Returns: its points with the Ace as one: 1 .. 10 (pictures count 10)
 */
gint
lf_card_points(gint card);

/**
 * lf_card_hand_total:
 * @cards: (array length=n_cards): a hand
 * @n_cards: its size
 * @out_soft: (out) (optional): %TRUE when an Ace counts eleven
 *
 * The best total of a hand: every Ace one, then one Ace eleven when that
 * stays at 21 or under.
 *
 * Returns: the total
 */
gint
lf_card_hand_total(
	const gint *cards,
	guint       n_cards,
	gboolean   *out_soft
);

/**
 * lf_card_game_dealer_should_hit:
 * @cards: (array length=n_cards): the patron's hand
 * @n_cards: its size
 *
 * The patron's rule: draw under %LF_CARD_GAME_DEALER_STANDS, stand on it
 * (a soft 17 stands too).
 *
 * Returns: %TRUE when the patron draws
 */
gboolean
lf_card_game_dealer_should_hit(
	const gint *cards,
	guint       n_cards
);

#define LF_TYPE_CARD_GAME (lf_card_game_get_type())

G_DECLARE_FINAL_TYPE(LfCardGame, lf_card_game, LF, CARD_GAME, GObject)

/**
 * LfCardGame:
 *
 * One table of Twenty-One.  Each hand shuffles a fresh deck from the
 * table's random source.
 */

/**
 * lf_card_game_new:
 * @seed: the random seed of the shuffles
 *
 * Returns: (transfer full): a table in %LF_CARD_GAME_PHASE_BETTING
 */
LfCardGame *
lf_card_game_new(guint64 seed);

/**
 * lf_card_game_deal:
 * @self: an #LfCardGame
 * @wager: the gold at stake (at least 1)
 * @error: return location for a #GError
 *
 * Shuffles and deals two cards each.  A natural on either side ends the
 * hand at once.  Refused (%LF_ERROR_NOT_ALLOWED) while a hand is played,
 * %LF_ERROR_INVALID_DATA for a wager under 1.
 *
 * Returns: %TRUE when dealt
 */
gboolean
lf_card_game_deal(
	LfCardGame  *self,
	gint         wager,
	GError     **error
);

/**
 * lf_card_game_hit:
 * @self: an #LfCardGame
 * @error: return location for a #GError
 *
 * The player draws one card; over 21 loses the hand.  Only in
 * %LF_CARD_GAME_PHASE_PLAYER (%LF_ERROR_NOT_ALLOWED otherwise).
 *
 * Returns: %TRUE when a card was drawn
 */
gboolean
lf_card_game_hit(
	LfCardGame  *self,
	GError     **error
);

/**
 * lf_card_game_stand:
 * @self: an #LfCardGame
 * @error: return location for a #GError
 *
 * The player stands: the patron draws by lf_card_game_dealer_should_hit()
 * and the hand is settled.  Only in %LF_CARD_GAME_PHASE_PLAYER.
 *
 * Returns: %TRUE when settled
 */
gboolean
lf_card_game_stand(
	LfCardGame  *self,
	GError     **error
);

/**
 * lf_card_game_get_phase:
 * @self: an #LfCardGame
 *
 * Returns: the phase
 */
LfCardGamePhase
lf_card_game_get_phase(LfCardGame *self);

/**
 * lf_card_game_get_outcome:
 * @self: an #LfCardGame
 *
 * Returns: the outcome of the last hand (%LF_CARD_GAME_OUTCOME_NONE while
 *   one is played or before the first)
 */
LfCardGameOutcome
lf_card_game_get_outcome(LfCardGame *self);

/**
 * lf_card_game_get_wager:
 * @self: an #LfCardGame
 *
 * Returns: the wager of the hand dealt last
 */
gint
lf_card_game_get_wager(LfCardGame *self);

/**
 * lf_card_game_get_payout:
 * @self: an #LfCardGame
 *
 * What the table hands back for the hand settled last, the wager
 * included: twice the wager for a win, two and a half times (rounded
 * down) for a natural, the wager for a push, 0 for a loss or an open
 * hand.
 *
 * Returns: the gold
 */
gint
lf_card_game_get_payout(LfCardGame *self);

/**
 * lf_card_game_get_hand:
 * @self: an #LfCardGame
 * @patron: %TRUE for the patron's hand
 * @out_count: (out): cards in the hand
 *
 * Returns: (transfer none) (array length=out_count): the hand; while the
 *   player's turn lasts the patron's second card is face down (callers
 *   that draw it show only the first)
 */
const gint *
lf_card_game_get_hand(
	LfCardGame *self,
	gboolean    patron,
	guint      *out_count
);

/**
 * lf_card_game_get_total:
 * @self: an #LfCardGame
 * @patron: %TRUE for the patron's hand
 *
 * Returns: the hand's best total (lf_card_hand_total())
 */
gint
lf_card_game_get_total(
	LfCardGame *self,
	gboolean    patron
);

/**
 * lf_card_game_get_cards_left:
 * @self: an #LfCardGame
 *
 * Returns: cards still in the deck
 */
guint
lf_card_game_get_cards_left(LfCardGame *self);

/**
 * lf_card_game_save_state:
 * @self: an #LfCardGame
 *
 * Gaps (G10): the hand in play, for the activities section: the deck in
 * its order, how far it is dealt, both hands, the phase, the outcome, the
 * wager and the stream's state, so a reload deals the same cards.
 *
 * Returns: (transfer full): an `a{sv}`
 */
GVariant *
lf_card_game_save_state(LfCardGame *self);

/**
 * lf_card_game_restore_state:
 * @self: an #LfCardGame
 * @state: a state from lf_card_game_save_state()
 * @error: return location for a #GError
 *
 * Checks everything (the deck a permutation of the 52 cards, the hands
 * inside it, the phase and outcome nicks) before it changes anything.
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA (nothing changes)
 */
gboolean
lf_card_game_restore_state(
	LfCardGame  *self,
	GVariant    *state,
	GError     **error
);

/* =========================================================================
 * The mill board
 * ========================================================================= */

/**
 * LF_BOARD_GAME_POINTS:
 * Points of the mill board.
 */
#define LF_BOARD_GAME_POINTS (24)

/**
 * LF_BOARD_GAME_STONES:
 * Stones each side places.
 */
#define LF_BOARD_GAME_STONES (9)

/**
 * LF_BOARD_GAME_MAX_PLIES:
 * Plies after which a game without a winner is drawn.
 */
#define LF_BOARD_GAME_MAX_PLIES (200)

/**
 * LfBoardGameSide:
 * @LF_BOARD_GAME_SIDE_NONE: an empty point, or no winner
 * @LF_BOARD_GAME_SIDE_PLAYER: the player's stones (moves first)
 * @LF_BOARD_GAME_SIDE_PATRON: the patron's stones
 *
 * The two sides.  Nicks "none", "player", "patron".
 */
typedef enum {
	LF_BOARD_GAME_SIDE_NONE,
	LF_BOARD_GAME_SIDE_PLAYER,
	LF_BOARD_GAME_SIDE_PATRON
} LfBoardGameSide;

GType lf_board_game_side_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOARD_GAME_SIDE (lf_board_game_side_get_type())

/**
 * LfBoardGamePhase:
 * @LF_BOARD_GAME_PHASE_PLACE: the side to move still has stones to place
 * @LF_BOARD_GAME_PHASE_MOVE: stones move along the lines (or fly with three)
 * @LF_BOARD_GAME_PHASE_DONE: the game is over (lf_board_game_get_winner())
 *
 * The phase of the side to move.  Nicks "place", "move", "done".
 */
typedef enum {
	LF_BOARD_GAME_PHASE_PLACE,
	LF_BOARD_GAME_PHASE_MOVE,
	LF_BOARD_GAME_PHASE_DONE
} LfBoardGamePhase;

GType lf_board_game_phase_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOARD_GAME_PHASE (lf_board_game_phase_get_type())

/**
 * LfBoardMove:
 * @from: the point a stone leaves, -1 when placing
 * @to: the point it reaches
 * @take: the opponent's point emptied by a mill, -1 for none
 *
 * One move of the mill board.
 */
typedef struct {
	gint from;
	gint to;
	gint take;
} LfBoardMove;

/**
 * lf_board_game_point_neighbours:
 * @point: a point, 0 .. 23
 * @out_count: (out): neighbours
 *
 * The points joined to @point by a line.
 *
 * Returns: (transfer none) (array length=out_count): the neighbours, %NULL
 *   for a point off the board
 */
const gint *
lf_board_game_point_neighbours(
	gint   point,
	guint *out_count
);

/**
 * lf_board_game_point_position:
 * @point: a point, 0 .. 23
 * @out_column: (out): its column on the 7 x 7 grid, 0 .. 6
 * @out_row: (out): its row
 *
 * Where a point is drawn: the outer square on columns and rows 0 and 6,
 * the middle on 1 and 5, the inner on 2 and 4.
 *
 * Returns: %FALSE for a point off the board
 */
gboolean
lf_board_game_point_position(
	gint  point,
	gint *out_column,
	gint *out_row
);

#define LF_TYPE_BOARD_GAME (lf_board_game_get_type())

G_DECLARE_FINAL_TYPE(LfBoardGame, lf_board_game, LF, BOARD_GAME, GObject)

/**
 * LfBoardGame:
 *
 * One game of the mill board, the player first.
 */

/**
 * lf_board_game_new:
 * @seed: the random seed of the patron's choices between equal moves
 *
 * Returns: (transfer full): an empty board, the player to place
 */
LfBoardGame *
lf_board_game_new(guint64 seed);

/**
 * lf_board_game_reset:
 * @self: an #LfBoardGame
 *
 * Clears the board for a new game (the player first); the random source
 * keeps running.
 */
void
lf_board_game_reset(LfBoardGame *self);

/**
 * lf_board_game_get_point:
 * @self: an #LfBoardGame
 * @point: a point, 0 .. 23
 *
 * Returns: whose stone stands there
 */
LfBoardGameSide
lf_board_game_get_point(
	LfBoardGame *self,
	gint         point
);

/**
 * lf_board_game_get_turn:
 * @self: an #LfBoardGame
 *
 * Returns: the side to move (%LF_BOARD_GAME_SIDE_NONE once over)
 */
LfBoardGameSide
lf_board_game_get_turn(LfBoardGame *self);

/**
 * lf_board_game_get_phase:
 * @self: an #LfBoardGame
 *
 * Returns: the phase of the side to move
 */
LfBoardGamePhase
lf_board_game_get_phase(LfBoardGame *self);

/**
 * lf_board_game_get_winner:
 * @self: an #LfBoardGame
 *
 * Returns: the winner, %LF_BOARD_GAME_SIDE_NONE while playing or for a draw
 */
LfBoardGameSide
lf_board_game_get_winner(LfBoardGame *self);

/**
 * lf_board_game_get_stones:
 * @self: an #LfBoardGame
 * @side: a side
 * @out_in_hand: (out) (optional): stones still to place
 *
 * Returns: the side's stones on the board
 */
guint
lf_board_game_get_stones(
	LfBoardGame     *self,
	LfBoardGameSide  side,
	guint           *out_in_hand
);

/**
 * lf_board_game_get_plies:
 * @self: an #LfBoardGame
 *
 * Returns: moves made so far
 */
guint
lf_board_game_get_plies(LfBoardGame *self);

/**
 * lf_board_game_in_mill:
 * @self: an #LfBoardGame
 * @point: a point
 *
 * Returns: %TRUE when the stone on @point stands in a line of three of
 *   its side
 */
gboolean
lf_board_game_in_mill(
	LfBoardGame *self,
	gint         point
);

/**
 * lf_board_game_legal_moves:
 * @self: an #LfBoardGame
 *
 * Every legal move of the side to move; a move that closes a mill comes
 * once for each stone it may take.
 *
 * Returns: (transfer full) (element-type LfBoardMove): the moves (empty
 *   once the game is over)
 */
GArray *
lf_board_game_legal_moves(LfBoardGame *self);

/**
 * lf_board_game_is_legal:
 * @self: an #LfBoardGame
 * @move: a move
 *
 * Returns: %TRUE when @move is one of lf_board_game_legal_moves()
 */
gboolean
lf_board_game_is_legal(
	LfBoardGame       *self,
	const LfBoardMove *move
);

/**
 * lf_board_game_play:
 * @self: an #LfBoardGame
 * @move: the move of the side to move
 * @error: return location for a #GError
 *
 * Plays a move; refused with %LF_ERROR_NOT_ALLOWED when it is not legal
 * (a mill's take must be given: a closing move without one is illegal).
 * Ends the game when the opponent is left with two stones or no move, or
 * at %LF_BOARD_GAME_MAX_PLIES.
 *
 * Returns: %TRUE when played
 */
gboolean
lf_board_game_play(
	LfBoardGame        *self,
	const LfBoardMove  *move,
	GError            **error
);

/**
 * lf_board_game_closes_mill:
 * @self: an #LfBoardGame
 * @from: the point left, -1 when placing
 * @to: the point reached
 *
 * Returns: %TRUE when the side to move would close a mill on @to
 */
gboolean
lf_board_game_closes_mill(
	LfBoardGame *self,
	gint         from,
	gint         to
);

/**
 * lf_board_game_choose_move:
 * @self: an #LfBoardGame
 * @out_move: (out caller-allocates): the chosen move
 *
 * The patron's choice for the side to move: a two-ply search (its move,
 * the best answer) on stones, mills and mobility, ties broken by the
 * game's random source.
 *
 * Returns: %FALSE when the side to move has no move
 */
gboolean
lf_board_game_choose_move(
	LfBoardGame *self,
	LfBoardMove *out_move
);

/**
 * lf_board_game_patron_turn:
 * @self: an #LfBoardGame
 * @out_move: (out caller-allocates) (optional): the move played
 *
 * Plays lf_board_game_choose_move() when it is the patron's turn.
 *
 * Returns: %TRUE when the patron moved
 */
gboolean
lf_board_game_patron_turn(
	LfBoardGame *self,
	LfBoardMove *out_move
);

/**
 * lf_board_game_save_state:
 * @self: an #LfBoardGame
 *
 * Gaps (G10): the position in play, for the activities section: the 24
 * points, the stones in hand and on the board of each side, whose turn it
 * is, the winner, the ply count and the stream's state.
 *
 * Returns: (transfer full): an `a{sv}`
 */
GVariant *
lf_board_game_save_state(LfBoardGame *self);

/**
 * lf_board_game_restore_state:
 * @self: an #LfBoardGame
 * @state: a state from lf_board_game_save_state()
 * @error: return location for a #GError
 *
 * Checks the shape and that no side has more stones than it started with
 * before anything changes.
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA (nothing changes)
 */
gboolean
lf_board_game_restore_state(
	LfBoardGame  *self,
	GVariant     *state,
	GError      **error
);

G_END_DECLS

#endif /* LF_ACTIVITY_GAMES_H */

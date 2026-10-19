/*
 * lf-activity-games.c - the tavern games: Twenty-One and the mill board
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9.  Pure rules: no session, no gold.  The patrons play by
 * fixed rules on the game's own LfRandom, so a seed replays a game.  See
 * docs/activities/games.org.
 */

#include "librefall.h"

#include <string.h>

G_DEFINE_ENUM_TYPE(LfCardGamePhase, lf_card_game_phase,
	G_DEFINE_ENUM_VALUE(LF_CARD_GAME_PHASE_BETTING, "betting"),
	G_DEFINE_ENUM_VALUE(LF_CARD_GAME_PHASE_PLAYER, "player"),
	G_DEFINE_ENUM_VALUE(LF_CARD_GAME_PHASE_DONE, "done"))

G_DEFINE_ENUM_TYPE(LfCardGameOutcome, lf_card_game_outcome,
	G_DEFINE_ENUM_VALUE(LF_CARD_GAME_OUTCOME_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_CARD_GAME_OUTCOME_WIN, "win"),
	G_DEFINE_ENUM_VALUE(LF_CARD_GAME_OUTCOME_NATURAL, "natural"),
	G_DEFINE_ENUM_VALUE(LF_CARD_GAME_OUTCOME_PUSH, "push"),
	G_DEFINE_ENUM_VALUE(LF_CARD_GAME_OUTCOME_LOSE, "lose"))

G_DEFINE_ENUM_TYPE(LfBoardGameSide, lf_board_game_side,
	G_DEFINE_ENUM_VALUE(LF_BOARD_GAME_SIDE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_BOARD_GAME_SIDE_PLAYER, "player"),
	G_DEFINE_ENUM_VALUE(LF_BOARD_GAME_SIDE_PATRON, "patron"))

G_DEFINE_ENUM_TYPE(LfBoardGamePhase, lf_board_game_phase,
	G_DEFINE_ENUM_VALUE(LF_BOARD_GAME_PHASE_PLACE, "place"),
	G_DEFINE_ENUM_VALUE(LF_BOARD_GAME_PHASE_MOVE, "move"),
	G_DEFINE_ENUM_VALUE(LF_BOARD_GAME_PHASE_DONE, "done"))

/* =========================================================================
 * Cards
 * ========================================================================= */

#define RANKS (13)
#define MAX_HAND (LF_CARD_GAME_DECK_SIZE)

static const gchar * const suit_names[4] = { "Daggers", "Wands", "Crowns", "Moons" };
static const gchar * const rank_names[RANKS] = {
	"Ace", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight", "Nine", "Ten",
	"Knight", "Queen", "King"
};

gchar *
lf_card_name(gint card)
{
	if (card < 0 || card >= LF_CARD_GAME_DECK_SIZE)
		return g_strdup("?");
	return g_strdup_printf("%s of %s", rank_names[card % RANKS], suit_names[card / RANKS]);
}

gint
lf_card_points(gint card)
{
	gint rank;

	if (card < 0 || card >= LF_CARD_GAME_DECK_SIZE)
		return 0;
	rank = card % RANKS + 1;
	return MIN(rank, 10);
}

gint
lf_card_hand_total(
	const gint *cards,
	guint       n_cards,
	gboolean   *out_soft
){
	gboolean ace;
	gint total;
	guint i;

	/* every Ace one; then one of them eleven when that does not bust */
	total = 0;
	ace = FALSE;
	for (i = 0; cards != NULL && i < n_cards; i++) {
		total += lf_card_points(cards[i]);
		if (cards[i] >= 0 && cards[i] % RANKS == 0)
			ace = TRUE;
	}
	if (out_soft != NULL)
		*out_soft = FALSE;
	if (ace && total + 10 <= 21) {
		total += 10;
		if (out_soft != NULL)
			*out_soft = TRUE;
	}
	return total;
}

gboolean
lf_card_game_dealer_should_hit(
	const gint *cards,
	guint       n_cards
){
	return lf_card_hand_total(cards, n_cards, NULL) < LF_CARD_GAME_DEALER_STANDS;
}

struct _LfCardGame {
	GObject            parent_instance;

	LfRandom          *random;          /* owned */
	gint               deck[LF_CARD_GAME_DECK_SIZE];
	guint              next;            /* the next card of the deck */
	gint               hands[2][MAX_HAND];
	guint              counts[2];       /* 0: the player, 1: the patron */
	LfCardGamePhase    phase;
	LfCardGameOutcome  outcome;
	gint               wager;
};

G_DEFINE_FINAL_TYPE(LfCardGame, lf_card_game, G_TYPE_OBJECT)

static void
lf_card_game_finalize(GObject *object)
{
	g_clear_object(&LF_CARD_GAME(object)->random);
	G_OBJECT_CLASS(lf_card_game_parent_class)->finalize(object);
}

static void
lf_card_game_class_init(LfCardGameClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_card_game_finalize;
}

static void
lf_card_game_init(LfCardGame *self)
{
	self->phase = LF_CARD_GAME_PHASE_BETTING;
	self->outcome = LF_CARD_GAME_OUTCOME_NONE;
}

LfCardGame *
lf_card_game_new(guint64 seed)
{
	LfCardGame *self;

	self = (LfCardGame *)g_object_new(LF_TYPE_CARD_GAME, NULL);
	self->random = lf_random_new(seed);
	return self;
}

/* a Fisher-Yates shuffle of a full deck */
static void
shuffle(LfCardGame *self)
{
	gint i;

	for (i = 0; i < LF_CARD_GAME_DECK_SIZE; i++)
		self->deck[i] = i;
	for (i = LF_CARD_GAME_DECK_SIZE - 1; i > 0; i--) {
		gint j;
		gint swap;

		j = lf_random_range(self->random, 0, i + 1);
		swap = self->deck[i];
		self->deck[i] = self->deck[j];
		self->deck[j] = swap;
	}
	self->next = 0;
}

/* one card from the deck into hand @who (the deck of 52 never runs out
 * in one hand: the most two hands can hold without both busting is far
 * below it) */
static void
draw(
	LfCardGame *self,
	guint       who
){
	if (self->next >= LF_CARD_GAME_DECK_SIZE || self->counts[who] >= MAX_HAND)
		return;
	self->hands[who][self->counts[who]++] = self->deck[self->next++];
}

/* the hand is over: the outcome from both totals */
static void
settle(LfCardGame *self)
{
	gint player;
	gint patron;

	player = lf_card_hand_total(self->hands[0], self->counts[0], NULL);
	patron = lf_card_hand_total(self->hands[1], self->counts[1], NULL);
	if (player > 21)
		self->outcome = LF_CARD_GAME_OUTCOME_LOSE;
	else if (player == 21 && self->counts[0] == 2 && !(patron == 21 && self->counts[1] == 2))
		self->outcome = LF_CARD_GAME_OUTCOME_NATURAL;
	else if (patron > 21 || player > patron)
		self->outcome = LF_CARD_GAME_OUTCOME_WIN;
	else if (player == patron)
		self->outcome = LF_CARD_GAME_OUTCOME_PUSH;
	else
		self->outcome = LF_CARD_GAME_OUTCOME_LOSE;
	self->phase = LF_CARD_GAME_PHASE_DONE;
}

gboolean
lf_card_game_deal(
	LfCardGame  *self,
	gint         wager,
	GError     **error
){
	gboolean natural;

	g_return_val_if_fail(LF_IS_CARD_GAME(self), FALSE);

	if (self->phase == LF_CARD_GAME_PHASE_PLAYER) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "A hand is still being played.");
		return FALSE;
	}
	if (wager < 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "The wager must be at least one gold piece.");
		return FALSE;
	}
	shuffle(self);
	self->counts[0] = 0;
	self->counts[1] = 0;
	self->wager = wager;
	self->outcome = LF_CARD_GAME_OUTCOME_NONE;
	self->phase = LF_CARD_GAME_PHASE_PLAYER;
	/* the classic order: player, patron, player, patron */
	draw(self, 0);
	draw(self, 1);
	draw(self, 0);
	draw(self, 1);
	/* a natural on either side ends the hand before anyone acts */
	natural = lf_card_hand_total(self->hands[0], 2, NULL) == 21 || lf_card_hand_total(self->hands[1], 2, NULL) == 21;
	if (natural)
		settle(self);
	return TRUE;
}

gboolean
lf_card_game_hit(
	LfCardGame  *self,
	GError     **error
){
	g_return_val_if_fail(LF_IS_CARD_GAME(self), FALSE);

	if (self->phase != LF_CARD_GAME_PHASE_PLAYER) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "No hand is being played.");
		return FALSE;
	}
	draw(self, 0);
	if (lf_card_hand_total(self->hands[0], self->counts[0], NULL) > 21)
		settle(self);
	return TRUE;
}

gboolean
lf_card_game_stand(
	LfCardGame  *self,
	GError     **error
){
	g_return_val_if_fail(LF_IS_CARD_GAME(self), FALSE);

	if (self->phase != LF_CARD_GAME_PHASE_PLAYER) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "No hand is being played.");
		return FALSE;
	}
	/* the patron's rule, and only now: he never draws in the player's turn */
	while (lf_card_game_dealer_should_hit(self->hands[1], self->counts[1]))
		draw(self, 1);
	settle(self);
	return TRUE;
}

LfCardGamePhase
lf_card_game_get_phase(LfCardGame *self)
{
	g_return_val_if_fail(LF_IS_CARD_GAME(self), LF_CARD_GAME_PHASE_BETTING);
	return self->phase;
}

LfCardGameOutcome
lf_card_game_get_outcome(LfCardGame *self)
{
	g_return_val_if_fail(LF_IS_CARD_GAME(self), LF_CARD_GAME_OUTCOME_NONE);
	return self->outcome;
}

gint
lf_card_game_get_wager(LfCardGame *self)
{
	g_return_val_if_fail(LF_IS_CARD_GAME(self), 0);
	return self->wager;
}

gint
lf_card_game_get_payout(LfCardGame *self)
{
	g_return_val_if_fail(LF_IS_CARD_GAME(self), 0);

	switch (self->outcome) {
	case LF_CARD_GAME_OUTCOME_WIN:
		return self->wager * 2;
	case LF_CARD_GAME_OUTCOME_NATURAL:
		return self->wager * 2 + self->wager / 2;
	case LF_CARD_GAME_OUTCOME_PUSH:
		return self->wager;
	case LF_CARD_GAME_OUTCOME_LOSE:
	case LF_CARD_GAME_OUTCOME_NONE:
	default:
		return 0;
	}
}

const gint *
lf_card_game_get_hand(
	LfCardGame *self,
	gboolean    patron,
	guint      *out_count
){
	g_return_val_if_fail(LF_IS_CARD_GAME(self), NULL);
	g_return_val_if_fail(out_count != NULL, NULL);

	*out_count = self->counts[patron ? 1 : 0];
	return self->hands[patron ? 1 : 0];
}

gint
lf_card_game_get_total(
	LfCardGame *self,
	gboolean    patron
){
	g_return_val_if_fail(LF_IS_CARD_GAME(self), 0);
	return lf_card_hand_total(self->hands[patron ? 1 : 0], self->counts[patron ? 1 : 0], NULL);
}

guint
lf_card_game_get_cards_left(LfCardGame *self)
{
	g_return_val_if_fail(LF_IS_CARD_GAME(self), 0);
	return LF_CARD_GAME_DECK_SIZE - self->next;
}

/* Gaps (G10): the hand in play as a state */
GVariant *
lf_card_game_save_state(LfCardGame *self)
{
	GVariantBuilder builder;
	g_autoptr(GVariant) random = NULL;

	g_return_val_if_fail(LF_IS_CARD_GAME(self), NULL);

	random = lf_random_get_state(self->random);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "deck",
	                      g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, self->deck, LF_CARD_GAME_DECK_SIZE,
	                                                sizeof(gint32)));
	g_variant_builder_add(&builder, "{sv}", "next", g_variant_new_uint32(self->next));
	g_variant_builder_add(&builder, "{sv}", "player-hand",
	                      g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, self->hands[0], self->counts[0],
	                                                sizeof(gint32)));
	g_variant_builder_add(&builder, "{sv}", "patron-hand",
	                      g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, self->hands[1], self->counts[1],
	                                                sizeof(gint32)));
	g_variant_builder_add(&builder, "{sv}", "phase", g_variant_new_string(lf_enum_to_nick(LF_TYPE_CARD_GAME_PHASE,
	                                                                                    (gint)self->phase)));
	g_variant_builder_add(&builder, "{sv}", "outcome", g_variant_new_string(lf_enum_to_nick(LF_TYPE_CARD_GAME_OUTCOME,
	                                                                                      (gint)self->outcome)));
	g_variant_builder_add(&builder, "{sv}", "wager", g_variant_new_int32(self->wager));
	g_variant_builder_add(&builder, "{sv}", "random", random);
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

gboolean
lf_card_game_restore_state(
	LfCardGame  *self,
	GVariant    *state,
	GError     **error
){
	g_autoptr(GVariant) deck = NULL;
	g_autoptr(GVariant) player = NULL;
	g_autoptr(GVariant) patron = NULL;
	g_autoptr(GVariant) random = NULL;
	const gint32 *deck_data;
	const gint32 *player_data;
	const gint32 *patron_data;
	const gchar *phase_nick;
	const gchar *outcome_nick;
	gboolean seen[LF_CARD_GAME_DECK_SIZE];
	gsize n_deck;
	gsize n_player;
	gsize n_patron;
	guint32 next;
	gint32 wager;
	gint phase;
	gint outcome;
	gsize i;

	g_return_val_if_fail(LF_IS_CARD_GAME(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    (deck = g_variant_lookup_value(state, "deck", G_VARIANT_TYPE("ai"))) == NULL ||
	    (player = g_variant_lookup_value(state, "player-hand", G_VARIANT_TYPE("ai"))) == NULL ||
	    (patron = g_variant_lookup_value(state, "patron-hand", G_VARIANT_TYPE("ai"))) == NULL ||
	    (random = g_variant_lookup_value(state, "random", NULL)) == NULL ||
	    !g_variant_lookup(state, "next", "u", &next) || !g_variant_lookup(state, "wager", "i", &wager) ||
	    !g_variant_lookup(state, "phase", "&s", &phase_nick) ||
	    !g_variant_lookup(state, "outcome", "&s", &outcome_nick) ||
	    !lf_enum_from_nick(LF_TYPE_CARD_GAME_PHASE, phase_nick, &phase) ||
	    !lf_enum_from_nick(LF_TYPE_CARD_GAME_OUTCOME, outcome_nick, &outcome)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "card game: a member is missing or of the wrong type");
		return FALSE;
	}
	deck_data = (const gint32 *)g_variant_get_fixed_array(deck, &n_deck, sizeof(gint32));
	player_data = (const gint32 *)g_variant_get_fixed_array(player, &n_player, sizeof(gint32));
	patron_data = (const gint32 *)g_variant_get_fixed_array(patron, &n_patron, sizeof(gint32));
	if (n_deck != LF_CARD_GAME_DECK_SIZE || n_player > MAX_HAND || n_patron > MAX_HAND || next > n_deck ||
	    wager < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "card game: the deck or a hand is the wrong size");
		return FALSE;
	}
	/* a permutation of the whole deck, and hands that were dealt from its front */
	memset(seen, 0, sizeof(seen));
	for (i = 0; i < n_deck; i++) {
		if (deck_data[i] < 0 || deck_data[i] >= LF_CARD_GAME_DECK_SIZE || seen[deck_data[i]]) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "card game: the deck is not 52 different cards");
			return FALSE;
		}
		seen[deck_data[i]] = TRUE;
	}
	if (n_player + n_patron > next) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "card game: more cards in hand than were dealt");
		return FALSE;
	}
	for (i = 0; i < n_player; i++)
		if (player_data[i] < 0 || player_data[i] >= LF_CARD_GAME_DECK_SIZE) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "card game: a card of the player's hand is no card");
			return FALSE;
		}
	for (i = 0; i < n_patron; i++)
		if (patron_data[i] < 0 || patron_data[i] >= LF_CARD_GAME_DECK_SIZE) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "card game: a card of the patron's hand is no card");
			return FALSE;
		}
	if (!lf_random_set_state(self->random, random, error))
		return FALSE;

	for (i = 0; i < n_deck; i++)
		self->deck[i] = deck_data[i];
	self->next = next;
	self->counts[0] = (guint)n_player;
	self->counts[1] = (guint)n_patron;
	for (i = 0; i < n_player; i++)
		self->hands[0][i] = player_data[i];
	for (i = 0; i < n_patron; i++)
		self->hands[1][i] = patron_data[i];
	self->phase = (LfCardGamePhase)phase;
	self->outcome = (LfCardGameOutcome)outcome;
	self->wager = wager;
	return TRUE;
}

/* =========================================================================
 * The mill board
 * ========================================================================= */

/*
 * The points: the outer square 0 1 2 / 9 14 / 21 22 23, the middle
 * 3 4 5 / 10 13 / 18 19 20, the inner 6 7 8 / 11 12 / 15 16 17.
 */
static const gint neighbours[LF_BOARD_GAME_POINTS][4] = {
	{ 1, 9, -1, -1 }, { 0, 2, 4, -1 }, { 1, 14, -1, -1 },
	{ 4, 10, -1, -1 }, { 1, 3, 5, 7 }, { 4, 13, -1, -1 },
	{ 7, 11, -1, -1 }, { 4, 6, 8, -1 }, { 7, 12, -1, -1 },
	{ 0, 10, 21, -1 }, { 3, 9, 11, 18 }, { 6, 10, 15, -1 },
	{ 8, 13, 17, -1 }, { 5, 12, 14, 20 }, { 2, 13, 23, -1 },
	{ 11, 16, -1, -1 }, { 15, 17, 19, -1 }, { 12, 16, -1, -1 },
	{ 10, 19, -1, -1 }, { 16, 18, 20, 22 }, { 13, 19, -1, -1 },
	{ 9, 22, -1, -1 }, { 19, 21, 23, -1 }, { 14, 22, -1, -1 }
};

static const gint neighbour_counts[LF_BOARD_GAME_POINTS] = {
	2, 3, 2, 2, 4, 2, 2, 3, 2, 3, 4, 3, 3, 4, 3, 2, 3, 2, 2, 4, 2, 2, 3, 2
};

/* the sixteen lines of three */
static const gint mills[16][3] = {
	{ 0, 1, 2 }, { 3, 4, 5 }, { 6, 7, 8 }, { 9, 10, 11 },
	{ 12, 13, 14 }, { 15, 16, 17 }, { 18, 19, 20 }, { 21, 22, 23 },
	{ 0, 9, 21 }, { 3, 10, 18 }, { 6, 11, 15 }, { 1, 4, 7 },
	{ 16, 19, 22 }, { 8, 12, 17 }, { 5, 13, 20 }, { 2, 14, 23 }
};

static const gint grid[LF_BOARD_GAME_POINTS][2] = {
	{ 0, 0 }, { 3, 0 }, { 6, 0 }, { 1, 1 }, { 3, 1 }, { 5, 1 }, { 2, 2 }, { 3, 2 },
	{ 4, 2 }, { 0, 3 }, { 1, 3 }, { 2, 3 }, { 4, 3 }, { 5, 3 }, { 6, 3 }, { 2, 4 },
	{ 3, 4 }, { 4, 4 }, { 1, 5 }, { 3, 5 }, { 5, 5 }, { 0, 6 }, { 3, 6 }, { 6, 6 }
};

const gint *
lf_board_game_point_neighbours(
	gint   point,
	guint *out_count
){
	g_return_val_if_fail(out_count != NULL, NULL);

	if (point < 0 || point >= LF_BOARD_GAME_POINTS) {
		*out_count = 0;
		return NULL;
	}
	*out_count = (guint)neighbour_counts[point];
	return neighbours[point];
}

gboolean
lf_board_game_point_position(
	gint  point,
	gint *out_column,
	gint *out_row
){
	if (point < 0 || point >= LF_BOARD_GAME_POINTS)
		return FALSE;
	if (out_column != NULL)
		*out_column = grid[point][0];
	if (out_row != NULL)
		*out_row = grid[point][1];
	return TRUE;
}

/* the whole position: what the search copies */
typedef struct {
	guint8  board[LF_BOARD_GAME_POINTS];   /* LfBoardGameSide values */
	guint   in_hand[3];                    /* by side */
	guint   on_board[3];
	guint8  turn;
	guint8  winner;
	gboolean over;
	guint   plies;
} Position;

struct _LfBoardGame {
	GObject   parent_instance;

	LfRandom *random;      /* owned */
	Position  pos;
};

G_DEFINE_FINAL_TYPE(LfBoardGame, lf_board_game, G_TYPE_OBJECT)

static void
lf_board_game_finalize(GObject *object)
{
	g_clear_object(&LF_BOARD_GAME(object)->random);
	G_OBJECT_CLASS(lf_board_game_parent_class)->finalize(object);
}

static void
lf_board_game_class_init(LfBoardGameClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_board_game_finalize;
}

static void
position_reset(Position *pos)
{
	memset(pos, 0, sizeof(*pos));
	pos->in_hand[LF_BOARD_GAME_SIDE_PLAYER] = LF_BOARD_GAME_STONES;
	pos->in_hand[LF_BOARD_GAME_SIDE_PATRON] = LF_BOARD_GAME_STONES;
	pos->turn = LF_BOARD_GAME_SIDE_PLAYER;
}

static void
lf_board_game_init(LfBoardGame *self)
{
	position_reset(&self->pos);
}

LfBoardGame *
lf_board_game_new(guint64 seed)
{
	LfBoardGame *self;

	self = (LfBoardGame *)g_object_new(LF_TYPE_BOARD_GAME, NULL);
	self->random = lf_random_new(seed);
	return self;
}

void
lf_board_game_reset(LfBoardGame *self)
{
	g_return_if_fail(LF_IS_BOARD_GAME(self));
	position_reset(&self->pos);
}

static guint8
other(guint8 side)
{
	return side == LF_BOARD_GAME_SIDE_PLAYER ? LF_BOARD_GAME_SIDE_PATRON : LF_BOARD_GAME_SIDE_PLAYER;
}

/* whether @point (standing @side's stone, real or supposed) is in a line
 * of three of @side */
static gboolean
pos_in_mill(
	const Position *pos,
	gint            point,
	guint8          side
){
	guint m;

	for (m = 0; m < G_N_ELEMENTS(mills); m++) {
		if (mills[m][0] != point && mills[m][1] != point && mills[m][2] != point)
			continue;
		if (pos->board[mills[m][0]] == side && pos->board[mills[m][1]] == side &&
		    pos->board[mills[m][2]] == side)
			return TRUE;
	}
	return FALSE;
}

/* whether a stone of the side to move going @from -> @to closes a mill */
static gboolean
pos_closes_mill(
	const Position *pos,
	gint            from,
	gint            to
){
	Position next;

	next = *pos;
	if (from >= 0)
		next.board[from] = LF_BOARD_GAME_SIDE_NONE;
	next.board[to] = pos->turn;
	return pos_in_mill(&next, to, pos->turn);
}

static LfBoardGamePhase
pos_phase(const Position *pos)
{
	if (pos->over)
		return LF_BOARD_GAME_PHASE_DONE;
	return pos->in_hand[pos->turn] > 0 ? LF_BOARD_GAME_PHASE_PLACE : LF_BOARD_GAME_PHASE_MOVE;
}

/* the opponent's stones a mill may take: those outside mills, or any
 * when every one stands in a mill */
static void
add_takes(
	const Position *pos,
	gint            from,
	gint            to,
	GArray         *moves
){
	Position next;
	guint8 them;
	gboolean outside;
	gint p;

	next = *pos;
	if (from >= 0)
		next.board[from] = LF_BOARD_GAME_SIDE_NONE;
	next.board[to] = pos->turn;
	them = other(pos->turn);
	outside = FALSE;
	for (p = 0; p < LF_BOARD_GAME_POINTS; p++)
		if (next.board[p] == them && !pos_in_mill(&next, p, them))
			outside = TRUE;
	for (p = 0; p < LF_BOARD_GAME_POINTS; p++) {
		LfBoardMove move;

		if (next.board[p] != them || (outside && pos_in_mill(&next, p, them)))
			continue;
		move.from = from;
		move.to = to;
		move.take = p;
		g_array_append_val(moves, move);
	}
}

/* one step @from -> @to: with its takes when it closes a mill */
static void
add_move(
	const Position *pos,
	gint            from,
	gint            to,
	GArray         *moves
){
	LfBoardMove move;

	if (pos_closes_mill(pos, from, to)) {
		guint before;

		before = moves->len;
		add_takes(pos, from, to, moves);
		/* an opponent without a stone on the board (all still in hand)
		 * leaves nothing to take: the move still stands */
		if (moves->len > before)
			return;
	}
	move.from = from;
	move.to = to;
	move.take = -1;
	g_array_append_val(moves, move);
}

static GArray *
pos_moves(const Position *pos)
{
	GArray *moves;
	guint8 me;
	gint p;

	moves = g_array_new(FALSE, FALSE, sizeof(LfBoardMove));
	if (pos->over)
		return moves;
	me = pos->turn;
	if (pos->in_hand[me] > 0) {
		/* placing: any empty point */
		for (p = 0; p < LF_BOARD_GAME_POINTS; p++)
			if (pos->board[p] == LF_BOARD_GAME_SIDE_NONE)
				add_move(pos, -1, p, moves);
		return moves;
	}
	for (p = 0; p < LF_BOARD_GAME_POINTS; p++) {
		gint q;

		if (pos->board[p] != me)
			continue;
		if (pos->on_board[me] == 3) {
			/* three left: fly anywhere */
			for (q = 0; q < LF_BOARD_GAME_POINTS; q++)
				if (pos->board[q] == LF_BOARD_GAME_SIDE_NONE)
					add_move(pos, p, q, moves);
		} else {
			gint n;

			for (n = 0; n < neighbour_counts[p]; n++) {
				q = neighbours[p][n];
				if (pos->board[q] == LF_BOARD_GAME_SIDE_NONE)
					add_move(pos, p, q, moves);
			}
		}
	}
	return moves;
}

static gboolean
moves_contain(
	GArray            *moves,
	const LfBoardMove *move
){
	guint i;

	for (i = 0; i < moves->len; i++) {
		const LfBoardMove *m;

		m = &g_array_index(moves, LfBoardMove, i);
		if (m->from == move->from && m->to == move->to && m->take == move->take)
			return TRUE;
	}
	return FALSE;
}

/* plays a move known to be legal, then decides whether the game ended */
static void
pos_apply(
	Position          *pos,
	const LfBoardMove *move
){
	guint8 me;
	guint8 them;

	me = pos->turn;
	them = other(me);
	if (move->from < 0) {
		pos->in_hand[me]--;
		pos->on_board[me]++;
	} else {
		pos->board[move->from] = LF_BOARD_GAME_SIDE_NONE;
	}
	pos->board[move->to] = me;
	if (move->take >= 0) {
		pos->board[move->take] = LF_BOARD_GAME_SIDE_NONE;
		pos->on_board[them]--;
	}
	pos->plies++;
	pos->turn = them;

	/* --- the end: two stones left, no move, or the ply limit --- */
	if (pos->in_hand[them] == 0 && pos->on_board[them] < 3) {
		pos->over = TRUE;
		pos->winner = me;
	} else {
		g_autoptr(GArray) answers = pos_moves(pos);

		if (answers->len == 0) {
			pos->over = TRUE;
			pos->winner = me;
		} else if (pos->plies >= LF_BOARD_GAME_MAX_PLIES) {
			pos->over = TRUE;
			pos->winner = LF_BOARD_GAME_SIDE_NONE;
		}
	}
	if (pos->over)
		pos->turn = LF_BOARD_GAME_SIDE_NONE;
}

LfBoardGameSide
lf_board_game_get_point(
	LfBoardGame *self,
	gint         point
){
	g_return_val_if_fail(LF_IS_BOARD_GAME(self), LF_BOARD_GAME_SIDE_NONE);
	if (point < 0 || point >= LF_BOARD_GAME_POINTS)
		return LF_BOARD_GAME_SIDE_NONE;
	return (LfBoardGameSide)self->pos.board[point];
}

LfBoardGameSide
lf_board_game_get_turn(LfBoardGame *self)
{
	g_return_val_if_fail(LF_IS_BOARD_GAME(self), LF_BOARD_GAME_SIDE_NONE);
	return (LfBoardGameSide)self->pos.turn;
}

LfBoardGamePhase
lf_board_game_get_phase(LfBoardGame *self)
{
	g_return_val_if_fail(LF_IS_BOARD_GAME(self), LF_BOARD_GAME_PHASE_DONE);
	return pos_phase(&self->pos);
}

LfBoardGameSide
lf_board_game_get_winner(LfBoardGame *self)
{
	g_return_val_if_fail(LF_IS_BOARD_GAME(self), LF_BOARD_GAME_SIDE_NONE);
	return (LfBoardGameSide)self->pos.winner;
}

guint
lf_board_game_get_stones(
	LfBoardGame     *self,
	LfBoardGameSide  side,
	guint           *out_in_hand
){
	g_return_val_if_fail(LF_IS_BOARD_GAME(self), 0);

	if (side != LF_BOARD_GAME_SIDE_PLAYER && side != LF_BOARD_GAME_SIDE_PATRON) {
		if (out_in_hand != NULL)
			*out_in_hand = 0;
		return 0;
	}
	if (out_in_hand != NULL)
		*out_in_hand = self->pos.in_hand[side];
	return self->pos.on_board[side];
}

guint
lf_board_game_get_plies(LfBoardGame *self)
{
	g_return_val_if_fail(LF_IS_BOARD_GAME(self), 0);
	return self->pos.plies;
}

gboolean
lf_board_game_in_mill(
	LfBoardGame *self,
	gint         point
){
	g_return_val_if_fail(LF_IS_BOARD_GAME(self), FALSE);
	if (point < 0 || point >= LF_BOARD_GAME_POINTS || self->pos.board[point] == LF_BOARD_GAME_SIDE_NONE)
		return FALSE;
	return pos_in_mill(&self->pos, point, self->pos.board[point]);
}

GArray *
lf_board_game_legal_moves(LfBoardGame *self)
{
	g_return_val_if_fail(LF_IS_BOARD_GAME(self), NULL);
	return pos_moves(&self->pos);
}

gboolean
lf_board_game_is_legal(
	LfBoardGame       *self,
	const LfBoardMove *move
){
	g_autoptr(GArray) moves = NULL;

	g_return_val_if_fail(LF_IS_BOARD_GAME(self), FALSE);
	g_return_val_if_fail(move != NULL, FALSE);

	moves = pos_moves(&self->pos);
	return moves_contain(moves, move);
}

gboolean
lf_board_game_play(
	LfBoardGame        *self,
	const LfBoardMove  *move,
	GError            **error
){
	g_return_val_if_fail(LF_IS_BOARD_GAME(self), FALSE);
	g_return_val_if_fail(move != NULL, FALSE);

	if (self->pos.over) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The game is over.");
		return FALSE;
	}
	if (!lf_board_game_is_legal(self, move)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That move is not allowed.");
		return FALSE;
	}
	pos_apply(&self->pos, move);
	return TRUE;
}

gboolean
lf_board_game_closes_mill(
	LfBoardGame *self,
	gint         from,
	gint         to
){
	g_return_val_if_fail(LF_IS_BOARD_GAME(self), FALSE);
	if (to < 0 || to >= LF_BOARD_GAME_POINTS || from >= LF_BOARD_GAME_POINTS || self->pos.over)
		return FALSE;
	return pos_closes_mill(&self->pos, from, to);
}

/*
 * evaluate:
 * The position for @side: stones (on the board and in hand) weigh most,
 * then stones standing in mills, then the moves each side has.  A won
 * game is worth everything.
 */
static gint
evaluate(
	const Position *pos,
	guint8          side
){
	guint8 them;
	gint score;
	gint p;

	them = other(side);
	if (pos->over) {
		if (pos->winner == side)
			return 100000;
		if (pos->winner == them)
			return -100000;
		return 0;
	}
	score = 100 * ((gint)(pos->on_board[side] + pos->in_hand[side]) -
	               (gint)(pos->on_board[them] + pos->in_hand[them]));
	for (p = 0; p < LF_BOARD_GAME_POINTS; p++) {
		if (pos->board[p] == side && pos_in_mill(pos, p, side))
			score += 8;
		else if (pos->board[p] == them && pos_in_mill(pos, p, them))
			score -= 8;
	}
	{
		Position mine;
		Position theirs;
		g_autoptr(GArray) a = NULL;
		g_autoptr(GArray) b = NULL;

		mine = *pos;
		mine.turn = side;
		theirs = *pos;
		theirs.turn = them;
		a = pos_moves(&mine);
		b = pos_moves(&theirs);
		score += (gint)a->len - (gint)b->len;
	}
	return score;
}

gboolean
lf_board_game_choose_move(
	LfBoardGame *self,
	LfBoardMove *out_move
){
	g_autoptr(GArray) moves = NULL;
	g_autoptr(GArray) best = NULL;
	gint best_score;
	guint8 me;
	guint i;

	g_return_val_if_fail(LF_IS_BOARD_GAME(self), FALSE);
	g_return_val_if_fail(out_move != NULL, FALSE);

	moves = pos_moves(&self->pos);
	if (moves->len == 0)
		return FALSE;
	me = self->pos.turn;
	best = g_array_new(FALSE, FALSE, sizeof(guint));
	best_score = G_MININT;

	/* two plies: each move, then the opponent's best reply (the worst
	 * position it leaves us) */
	for (i = 0; i < moves->len; i++) {
		g_autoptr(GArray) replies = NULL;
		Position after;
		gint score;
		guint r;

		after = self->pos;
		pos_apply(&after, &g_array_index(moves, LfBoardMove, i));
		replies = pos_moves(&after);
		if (replies->len == 0) {
			score = evaluate(&after, me);
		} else {
			score = G_MAXINT;
			for (r = 0; r < replies->len; r++) {
				Position reply;
				gint s;

				reply = after;
				pos_apply(&reply, &g_array_index(replies, LfBoardMove, r));
				s = evaluate(&reply, me);
				score = MIN(score, s);
			}
		}
		if (score > best_score) {
			best_score = score;
			g_array_set_size(best, 0);
		}
		if (score == best_score)
			g_array_append_val(best, i);
	}
	i = g_array_index(best, guint, (guint)lf_random_range(self->random, 0, (gint)best->len));
	*out_move = g_array_index(moves, LfBoardMove, i);
	return TRUE;
}

gboolean
lf_board_game_patron_turn(
	LfBoardGame *self,
	LfBoardMove *out_move
){
	LfBoardMove move;

	g_return_val_if_fail(LF_IS_BOARD_GAME(self), FALSE);

	if (self->pos.over || self->pos.turn != LF_BOARD_GAME_SIDE_PATRON)
		return FALSE;
	if (!lf_board_game_choose_move(self, &move))
		return FALSE;
	pos_apply(&self->pos, &move);
	if (out_move != NULL)
		*out_move = move;
	return TRUE;
}

/* Gaps (G10): the position in play as a state */
GVariant *
lf_board_game_save_state(LfBoardGame *self)
{
	GVariantBuilder builder;
	g_autoptr(GVariant) random = NULL;
	guint32 in_hand[3];
	guint32 on_board[3];
	guint i;

	g_return_val_if_fail(LF_IS_BOARD_GAME(self), NULL);

	for (i = 0; i < 3; i++) {
		in_hand[i] = self->pos.in_hand[i];
		on_board[i] = self->pos.on_board[i];
	}
	random = lf_random_get_state(self->random);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "points",
	                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, self->pos.board, LF_BOARD_GAME_POINTS, 1));
	g_variant_builder_add(&builder, "{sv}", "in-hand", g_variant_new_fixed_array(G_VARIANT_TYPE_UINT32, in_hand, 3,
	                                                                               sizeof(guint32)));
	g_variant_builder_add(&builder, "{sv}", "on-board", g_variant_new_fixed_array(G_VARIANT_TYPE_UINT32, on_board, 3,
	                                                                                sizeof(guint32)));
	g_variant_builder_add(&builder, "{sv}", "turn", g_variant_new_byte(self->pos.turn));
	g_variant_builder_add(&builder, "{sv}", "winner", g_variant_new_byte(self->pos.winner));
	g_variant_builder_add(&builder, "{sv}", "over", g_variant_new_boolean(self->pos.over));
	g_variant_builder_add(&builder, "{sv}", "plies", g_variant_new_uint32(self->pos.plies));
	g_variant_builder_add(&builder, "{sv}", "random", random);
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

gboolean
lf_board_game_restore_state(
	LfBoardGame  *self,
	GVariant     *state,
	GError      **error
){
	g_autoptr(GVariant) points = NULL;
	g_autoptr(GVariant) in_hand = NULL;
	g_autoptr(GVariant) on_board = NULL;
	g_autoptr(GVariant) random = NULL;
	const guint8 *point_data;
	const guint32 *hand_data;
	const guint32 *board_data;
	Position pos;
	gsize n_points;
	gsize n_hand;
	gsize n_board;
	guint counted[3];
	guint8 turn;
	guint8 winner;
	gboolean over;
	guint32 plies;
	guint i;

	g_return_val_if_fail(LF_IS_BOARD_GAME(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    (points = g_variant_lookup_value(state, "points", G_VARIANT_TYPE("ay"))) == NULL ||
	    (in_hand = g_variant_lookup_value(state, "in-hand", G_VARIANT_TYPE("au"))) == NULL ||
	    (on_board = g_variant_lookup_value(state, "on-board", G_VARIANT_TYPE("au"))) == NULL ||
	    (random = g_variant_lookup_value(state, "random", NULL)) == NULL ||
	    !g_variant_lookup(state, "turn", "y", &turn) || !g_variant_lookup(state, "winner", "y", &winner) ||
	    !g_variant_lookup(state, "over", "b", &over) || !g_variant_lookup(state, "plies", "u", &plies)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "board game: a member is missing or of the wrong type");
		return FALSE;
	}
	point_data = (const guint8 *)g_variant_get_fixed_array(points, &n_points, 1);
	hand_data = (const guint32 *)g_variant_get_fixed_array(in_hand, &n_hand, sizeof(guint32));
	board_data = (const guint32 *)g_variant_get_fixed_array(on_board, &n_board, sizeof(guint32));
	if (n_points != LF_BOARD_GAME_POINTS || n_hand != 3 || n_board != 3 || turn > LF_BOARD_GAME_SIDE_PATRON ||
	    winner > LF_BOARD_GAME_SIDE_PATRON || plies > LF_BOARD_GAME_MAX_PLIES * 4u) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "board game: the position has the wrong shape");
		return FALSE;
	}
	/* every point holds a side; each side's stones add up to the nine it started with, none lost on the way */
	memset(counted, 0, sizeof(counted));
	for (i = 0; i < LF_BOARD_GAME_POINTS; i++) {
		if (point_data[i] > LF_BOARD_GAME_SIDE_PATRON) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "board game: point %u holds no side", i);
			return FALSE;
		}
		counted[point_data[i]]++;
	}
	for (i = LF_BOARD_GAME_SIDE_PLAYER; i <= LF_BOARD_GAME_SIDE_PATRON; i++) {
		if (board_data[i] != counted[i] || hand_data[i] + board_data[i] > LF_BOARD_GAME_STONES) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "board game: the stones of side %u do not add up", i);
			return FALSE;
		}
	}
	if (!lf_random_set_state(self->random, random, error))
		return FALSE;

	memset(&pos, 0, sizeof(pos));
	memcpy(pos.board, point_data, LF_BOARD_GAME_POINTS);
	for (i = 0; i < 3; i++) {
		pos.in_hand[i] = hand_data[i];
		pos.on_board[i] = board_data[i];
	}
	pos.turn = turn;
	pos.winner = winner;
	pos.over = over;
	pos.plies = plies;
	self->pos = pos;
	return TRUE;
}

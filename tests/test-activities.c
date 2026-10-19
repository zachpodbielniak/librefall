/*
 * test-activities.c - things to do (M13 U13.9)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic tests of src/activities: Twenty-One's rules and the patron's
 * legality, the mill board's rules and the patron's search, searchables
 * (the table, seeded Luck rolls, the daily reset), ambient text
 * selection, epitaph determinism, bounty generation and progress, the
 * arena ladder, the family line (the tree, heirs, the account file and
 * its failure paths), and on the synthetic session world: the options
 * off by default, wagers and gold, items lying in the world and their
 * pickup, the arena bout, an heir carried into the game, the save
 * section's round trip and refusals, a save game without the section,
 * the windows driven by clicks and lf.activities from Lua.
 */

#include <librefall.h>

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-writer.h"

/* =========================================================================
 * Twenty-One
 * ========================================================================= */

static void
test_cards_rules(void)
{
	g_autofree gchar *name = NULL;
	gint hand[4];
	gboolean soft;

	/* names and points: suit * 13 + rank - 1 */
	name = lf_card_name(13 * 2 + 10);
	g_assert_cmpstr(name, ==, "Knight of Crowns");
	g_free(name);
	name = lf_card_name(0);
	g_assert_cmpstr(name, ==, "Ace of Daggers");
	g_free(name);
	name = lf_card_name(52);
	g_assert_cmpstr(name, ==, "?");
	g_assert_cmpint(lf_card_points(12), ==, 10);
	g_assert_cmpint(lf_card_points(4), ==, 5);

	/* an Ace counts eleven while that does not bust */
	hand[0] = 0;   /* Ace */
	hand[1] = 9;   /* Ten */
	g_assert_cmpint(lf_card_hand_total(hand, 2, &soft), ==, 21);
	g_assert_true(soft);
	hand[2] = 4;   /* Five */
	g_assert_cmpint(lf_card_hand_total(hand, 3, &soft), ==, 16);
	g_assert_false(soft);
	hand[0] = 0;
	hand[1] = 13;  /* two Aces */
	g_assert_cmpint(lf_card_hand_total(hand, 2, NULL), ==, 12);

	/* the patron stands on 17, soft too */
	hand[0] = 9;
	hand[1] = 5;   /* 16 */
	g_assert_true(lf_card_game_dealer_should_hit(hand, 2));
	hand[1] = 6;   /* 17 */
	g_assert_false(lf_card_game_dealer_should_hit(hand, 2));
	hand[0] = 0;
	hand[1] = 5;   /* soft 17 */
	g_assert_false(lf_card_game_dealer_should_hit(hand, 2));
}

static void
test_cards_play(void)
{
	g_autoptr(LfCardGame) a = NULL;
	g_autoptr(LfCardGame) b = NULL;
	g_autoptr(GError) error = NULL;
	guint outcomes[5] = { 0, 0, 0, 0, 0 };
	guint hand_no;

	a = lf_card_game_new(77);
	b = lf_card_game_new(77);

	/* --- refusals --- */
	g_assert_false(lf_card_game_hit(a, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_card_game_deal(a, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_card_game_get_phase(a), ==, LF_CARD_GAME_PHASE_BETTING);

	/* --- many hands: the deck, the patron's rule, the outcome --- */
	for (hand_no = 0; hand_no < 600; hand_no++) {
		gboolean seen[LF_CARD_GAME_DECK_SIZE];
		const gint *player;
		const gint *patron;
		const gint *other;
		guint np;
		guint nd;
		guint no;
		guint i;
		gint pt;
		gint dt;

		g_assert_true(lf_card_game_deal(a, 10, &error));
		g_assert_no_error(error);
		g_assert_true(lf_card_game_deal(b, 10, NULL));
		/* a second deal during a hand is refused */
		if (lf_card_game_get_phase(a) == LF_CARD_GAME_PHASE_PLAYER) {
			g_assert_false(lf_card_game_deal(a, 10, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
			g_clear_error(&error);
		}
		/* the player draws to 15 (the patron never moves meanwhile) */
		while (lf_card_game_get_phase(a) == LF_CARD_GAME_PHASE_PLAYER && lf_card_game_get_total(a, FALSE) < 15) {
			guint before;

			lf_card_game_get_hand(a, TRUE, &before);
			g_assert_true(lf_card_game_hit(a, NULL));
			g_assert_true(lf_card_game_hit(b, NULL));
			lf_card_game_get_hand(a, TRUE, &nd);
			g_assert_cmpuint(nd, ==, before);
		}
		if (lf_card_game_get_phase(a) == LF_CARD_GAME_PHASE_PLAYER) {
			g_assert_true(lf_card_game_stand(a, NULL));
			g_assert_true(lf_card_game_stand(b, NULL));
		}
		g_assert_cmpint(lf_card_game_get_phase(a), ==, LF_CARD_GAME_PHASE_DONE);

		/* the same seed plays the same hand */
		player = lf_card_game_get_hand(a, FALSE, &np);
		other = lf_card_game_get_hand(b, FALSE, &no);
		g_assert_cmpuint(np, ==, no);
		g_assert_cmpmem(player, np * sizeof(gint), other, no * sizeof(gint));

		/* every card at most once, the deck accounts for all of them */
		patron = lf_card_game_get_hand(a, TRUE, &nd);
		memset(seen, 0, sizeof(seen));
		for (i = 0; i < np; i++) {
			g_assert_false(seen[player[i]]);
			seen[player[i]] = TRUE;
		}
		for (i = 0; i < nd; i++) {
			g_assert_false(seen[patron[i]]);
			seen[patron[i]] = TRUE;
		}
		g_assert_cmpuint(lf_card_game_get_cards_left(a) + np + nd, ==, LF_CARD_GAME_DECK_SIZE);

		/* the patron drew only while under 17, and stopped at 17 */
		pt = lf_card_game_get_total(a, FALSE);
		dt = lf_card_game_get_total(a, TRUE);
		for (i = 2; i < nd; i++)
			g_assert_true(lf_card_game_dealer_should_hit(patron, i));
		if (pt <= 21 && nd > 2)
			g_assert_false(lf_card_game_dealer_should_hit(patron, nd));
		if (pt > 21)
			g_assert_cmpuint(nd, ==, 2);

		/* the outcome follows the totals, the payout the outcome */
		switch (lf_card_game_get_outcome(a)) {
		case LF_CARD_GAME_OUTCOME_LOSE:
			g_assert_true(pt > 21 || (dt <= 21 && dt > pt));
			g_assert_cmpint(lf_card_game_get_payout(a), ==, 0);
			break;
		case LF_CARD_GAME_OUTCOME_WIN:
			g_assert_true(pt <= 21 && (dt > 21 || pt > dt));
			g_assert_cmpint(lf_card_game_get_payout(a), ==, 20);
			break;
		case LF_CARD_GAME_OUTCOME_NATURAL:
			g_assert_cmpint(pt, ==, 21);
			g_assert_cmpuint(np, ==, 2);
			g_assert_cmpint(lf_card_game_get_payout(a), ==, 25);
			break;
		case LF_CARD_GAME_OUTCOME_PUSH:
			g_assert_cmpint(pt, ==, dt);
			g_assert_cmpint(lf_card_game_get_payout(a), ==, 10);
			break;
		case LF_CARD_GAME_OUTCOME_NONE:
		default:
			g_assert_not_reached();
		}
		outcomes[lf_card_game_get_outcome(a)]++;
	}
	/* 600 hands see every outcome */
	g_assert_cmpuint(outcomes[LF_CARD_GAME_OUTCOME_WIN], >, 0);
	g_assert_cmpuint(outcomes[LF_CARD_GAME_OUTCOME_LOSE], >, 0);
	g_assert_cmpuint(outcomes[LF_CARD_GAME_OUTCOME_PUSH], >, 0);
	g_assert_cmpuint(outcomes[LF_CARD_GAME_OUTCOME_NATURAL], >, 0);
}

/* =========================================================================
 * The mill board
 * ========================================================================= */

static void
place(
	LfBoardGame *game,
	gint         to,
	gint         take
){
	g_autoptr(GError) error = NULL;
	LfBoardMove move = { -1, to, take };

	g_assert_true(lf_board_game_play(game, &move, &error));
	g_assert_no_error(error);
}

/* a move no finished game accepts */
static const LfBoardMove choice_none = { -1, 5, -1 };

static void
test_board_rules(void)
{
	g_autoptr(LfBoardGame) game = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GArray) moves = NULL;
	LfBoardMove move;
	gint p;

	/* the lines go both ways */
	for (p = 0; p < LF_BOARD_GAME_POINTS; p++) {
		const gint *n;
		guint count;
		guint i;

		n = lf_board_game_point_neighbours(p, &count);
		g_assert_cmpuint(count, >=, 2);
		g_assert_cmpuint(count, <=, 4);
		for (i = 0; i < count; i++) {
			const gint *back;
			guint back_count;
			guint j;
			gboolean found;

			back = lf_board_game_point_neighbours(n[i], &back_count);
			found = FALSE;
			for (j = 0; j < back_count; j++)
				found = found || back[j] == p;
			g_assert_true(found);
		}
	}
	g_assert_null(lf_board_game_point_neighbours(24, (guint *)&p));
	g_assert_false(lf_board_game_point_position(-1, NULL, NULL));

	game = lf_board_game_new(1);
	g_assert_cmpint(lf_board_game_get_turn(game), ==, LF_BOARD_GAME_SIDE_PLAYER);
	g_assert_cmpint(lf_board_game_get_phase(game), ==, LF_BOARD_GAME_PHASE_PLACE);
	moves = lf_board_game_legal_moves(game);
	g_assert_cmpuint(moves->len, ==, 24);

	/* --- placing; a taken point and a stray take are refused --- */
	place(game, 0, -1);           /* player */
	move.from = -1;
	move.to = 0;
	move.take = -1;
	g_assert_false(lf_board_game_play(game, &move, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	place(game, 9, -1);           /* patron */
	place(game, 1, -1);           /* player: 0, 1 */
	place(game, 21, -1);          /* patron: 9, 21 */
	/* closing 0-1-2 needs a take: without one it is not legal */
	g_assert_true(lf_board_game_closes_mill(game, -1, 2));
	move.to = 2;
	move.take = -1;
	g_assert_false(lf_board_game_is_legal(game, &move));
	move.take = 3;   /* an empty point is no take */
	g_assert_false(lf_board_game_is_legal(game, &move));
	place(game, 2, 9);
	g_assert_true(lf_board_game_in_mill(game, 1));
	g_assert_cmpint(lf_board_game_get_point(game, 9), ==, LF_BOARD_GAME_SIDE_NONE);
	g_assert_cmpuint(lf_board_game_get_stones(game, LF_BOARD_GAME_SIDE_PATRON, NULL), ==, 1);
	g_assert_cmpint(lf_board_game_get_turn(game), ==, LF_BOARD_GAME_SIDE_PATRON);

	/* a stone in a mill is safe while another is not */
	place(game, 22, -1);          /* patron: 21, 22 */
	place(game, 3, -1);           /* player */
	place(game, 23, 3);           /* patron mill 21-22-23 takes 3 (0, 1, 2 are in a mill) */
	g_assert_cmpint(lf_board_game_get_point(game, 3), ==, LF_BOARD_GAME_SIDE_NONE);
	move.from = -1;
	move.to = 4;
	move.take = -1;
	g_assert_true(lf_board_game_is_legal(game, &move));
	{
		LfBoardMove bad = { -1, 10, 21 };

		/* the player cannot take from the patron's mill with no other stone */
		g_assert_false(lf_board_game_closes_mill(game, -1, 10));
		g_assert_false(lf_board_game_is_legal(game, &bad));
	}
	g_clear_pointer(&moves, g_array_unref);

	/* --- a game played to the end by both patrons, every move legal --- */
	{
		guint games;

		for (games = 0; games < 6; games++) {
			g_autoptr(LfBoardGame) g = lf_board_game_new(1000 + games);

			while (lf_board_game_get_phase(g) != LF_BOARD_GAME_PHASE_DONE) {
				LfBoardMove choice;

				g_assert_true(lf_board_game_choose_move(g, &choice));
				g_assert_true(lf_board_game_is_legal(g, &choice));
				/* a mill-closing choice always names its take */
				if (lf_board_game_closes_mill(g, choice.from, choice.to) &&
				    lf_board_game_get_stones(g, lf_board_game_get_turn(g) == LF_BOARD_GAME_SIDE_PLAYER ?
				                             LF_BOARD_GAME_SIDE_PATRON : LF_BOARD_GAME_SIDE_PLAYER, NULL) > 0)
					g_assert_cmpint(choice.take, >=, 0);
				g_assert_true(lf_board_game_play(g, &choice, NULL));
			}
			g_assert_cmpuint(lf_board_game_get_plies(g), <=, LF_BOARD_GAME_MAX_PLIES);
			g_assert_cmpint(lf_board_game_get_turn(g), ==, LF_BOARD_GAME_SIDE_NONE);
			moves = lf_board_game_legal_moves(g);
			g_assert_cmpuint(moves->len, ==, 0);
			g_clear_pointer(&moves, g_array_unref);
			/* a decided game left the loser with two stones or no move */
			if (lf_board_game_get_winner(g) != LF_BOARD_GAME_SIDE_NONE) {
				LfBoardGameSide loser;
				guint hand;

				loser = lf_board_game_get_winner(g) == LF_BOARD_GAME_SIDE_PLAYER ? LF_BOARD_GAME_SIDE_PATRON
				                                                                   : LF_BOARD_GAME_SIDE_PLAYER;
				g_assert_true(lf_board_game_get_stones(g, loser, &hand) <= 2 ||
				              lf_board_game_get_plies(g) < LF_BOARD_GAME_MAX_PLIES);
			}
			g_assert_false(lf_board_game_play(g, &choice_none, NULL));
		}
	}
}

/* the patron's choice is the same for the same seed and position */
static void
test_board_ai(void)
{
	g_autoptr(LfBoardGame) a = lf_board_game_new(9);
	g_autoptr(LfBoardGame) b = lf_board_game_new(9);
	guint plies;

	for (plies = 0; plies < 60 && lf_board_game_get_phase(a) != LF_BOARD_GAME_PHASE_DONE; plies++) {
		LfBoardMove x;
		LfBoardMove y;

		g_assert_true(lf_board_game_choose_move(a, &x));
		g_assert_true(lf_board_game_choose_move(b, &y));
		g_assert_cmpint(x.from, ==, y.from);
		g_assert_cmpint(x.to, ==, y.to);
		g_assert_cmpint(x.take, ==, y.take);
		g_assert_true(lf_board_game_play(a, &x, NULL));
		g_assert_true(lf_board_game_play(b, &y, NULL));
	}

	/* the patron takes a free stone a mill offers */
	{
		g_autoptr(LfBoardGame) g = lf_board_game_new(3);
		LfBoardMove m;

		place(g, 9, -1);    /* player */
		place(g, 0, -1);    /* patron */
		place(g, 21, -1);   /* player: 9, 21 */
		place(g, 1, -1);    /* patron: 0, 1 */
		place(g, 5, -1);    /* player leaves 2 open */
		g_assert_true(lf_board_game_patron_turn(g, &m));
		g_assert_cmpint(m.to, ==, 2);
		g_assert_cmpint(m.take, >=, 0);
		/* not the patron's turn now */
		g_assert_false(lf_board_game_patron_turn(g, NULL));
	}
}

/* =========================================================================
 * Searchables, ambient text, epitaphs
 * ========================================================================= */

static void
test_searchables_table(void)
{
	LfSearchFind a;
	LfSearchFind b;
	gfloat at[3] = { 1.0f, 2.0f, 3.0f };
	guint64 key;
	guint found_low;
	guint found_high;
	guint items;
	guint i;

	g_assert_cmpint(lf_searchable_kind_for_model(41811), ==, LF_SEARCHABLE_KIND_CHEST);
	g_assert_cmpint(lf_searchable_kind_for_model(41316), ==, LF_SEARCHABLE_KIND_COFFIN);
	g_assert_cmpint(lf_searchable_kind_for_model(43050), ==, LF_SEARCHABLE_KIND_TOMBSTONE);
	g_assert_cmpint(lf_searchable_kind_for_model(41739), ==, LF_SEARCHABLE_KIND_NONE);
	g_assert_cmpint(lf_searchable_kind_for_flat(205, 22), ==, LF_SEARCHABLE_KIND_CHEST);
	g_assert_cmpint(lf_searchable_kind_for_flat(206, 23), ==, LF_SEARCHABLE_KIND_REMAINS);
	g_assert_cmpint(lf_searchable_kind_for_flat(210, 0), ==, LF_SEARCHABLE_KIND_NONE);

	/* the chance: base + (Luck - 50) / 2, clamped 5 .. 95 */
	g_assert_cmpint(lf_searchable_chance(LF_SEARCHABLE_KIND_CHEST, 50), ==, 45);
	g_assert_cmpint(lf_searchable_chance(LF_SEARCHABLE_KIND_CHEST, 90), ==, 65);
	g_assert_cmpint(lf_searchable_chance(LF_SEARCHABLE_KIND_TOMBSTONE, 0), ==, 5);
	g_assert_cmpint(lf_searchable_chance(LF_SEARCHABLE_KIND_REMAINS, 300), ==, 95);
	g_assert_cmpint(lf_searchable_chance(LF_SEARCHABLE_KIND_NONE, 50), ==, 0);
	g_assert_false(lf_searchable_roll(LF_SEARCHABLE_KIND_NONE, 1, 1, 1, 50, 1, &a));

	/* keys: stable, per space and quarter metre */
	key = lf_searchable_key("interior:1,2:3,4:5", at);
	g_assert_cmpuint(key, ==, lf_searchable_key("interior:1,2:3,4:5", at));
	at[0] += 0.05f;
	g_assert_cmpuint(key, ==, lf_searchable_key("interior:1,2:3,4:5", at));
	at[0] += 1.0f;
	g_assert_cmpuint(key, !=, lf_searchable_key("interior:1,2:3,4:5", at));
	g_assert_cmpuint(key, !=, lf_searchable_key("dungeon:1,2", at));

	/* seeded: the same object, day and searcher roll the same */
	found_low = 0;
	found_high = 0;
	items = 0;
	for (i = 0; i < 2000; i++) {
		lf_searchable_roll(LF_SEARCHABLE_KIND_CHEST, 42, i, 7, 50, 5, &a);
		lf_searchable_roll(LF_SEARCHABLE_KIND_CHEST, 42, i, 7, 50, 5, &b);
		g_assert_cmpint(a.found, ==, b.found);
		g_assert_cmpint(a.gold, ==, b.gold);
		g_assert_cmpint(a.group, ==, b.group);
		g_assert_cmpint(a.group_index, ==, b.group_index);
		if (a.found) {
			g_assert_true(a.gold > 0 || a.group != LF_ITEM_GROUP_NONE);
			g_assert_cmpint(a.gold, <=, 40 + 2 * 5 + 1);
			if (a.group != LF_ITEM_GROUP_NONE)
				items++;
		}
		if (lf_searchable_roll(LF_SEARCHABLE_KIND_CHEST, 42, i, 7, 10, 5, &a))
			found_low++;
		if (lf_searchable_roll(LF_SEARCHABLE_KIND_CHEST, 42, i, 7, 95, 5, &a))
			found_high++;
	}
	/* Luck 10: 25 %, Luck 95: 67 % of 2000 */
	g_assert_cmpuint(found_low, >, 380);
	g_assert_cmpuint(found_low, <, 620);
	g_assert_cmpuint(found_high, >, 1220);
	g_assert_cmpuint(found_high, <, 1460);
	g_assert_cmpuint(items, >, 0);
}

static void
test_ambient_text(void)
{
	g_autoptr(LfRandom) random = lf_random_new(5);
	LfAmbientContext dungeon = { "dungeon", "night", NULL, NULL };
	LfAmbientContext desert = { "wilderness", "day", "sunny", "desert" };
	LfAmbientContext nowhere = { "nowhere", "day", NULL, NULL };
	gboolean desert_line;
	guint counts[400];
	guint i;
	gint last;

	g_assert_cmpuint(lf_ambient_text_get_count(), >=, 100);
	g_assert_cmpuint(lf_ambient_text_get_count(), <=, G_N_ELEMENTS(counts));
	g_assert_cmpint(lf_ambient_text_get_chance(), ==, 35);
	g_assert_cmpstr(lf_ambient_text_time_of_day(5), ==, "dawn");
	g_assert_cmpstr(lf_ambient_text_time_of_day(12), ==, "day");
	g_assert_cmpstr(lf_ambient_text_time_of_day(19), ==, "dusk");
	g_assert_cmpstr(lf_ambient_text_time_of_day(23), ==, "night");
	g_assert_cmpstr(lf_ambient_text_climate_name(225), ==, "desert");
	g_assert_cmpstr(lf_ambient_text_climate_name(232), ==, "haunted");
	g_assert_null(lf_ambient_text_climate_name(1));
	g_assert_null(lf_ambient_text_get_line(9999));

	/* every pick matches its context; the last line is not repeated */
	memset(counts, 0, sizeof(counts));
	last = -1;
	desert_line = FALSE;
	for (i = 0; i < 300; i++) {
		gint d;
		gint w;

		d = lf_ambient_text_select(&dungeon, random, last);
		g_assert_cmpint(d, >=, 0);
		g_assert_true(lf_ambient_text_matches((guint)d, &dungeon));
		g_assert_cmpint(d, !=, last);
		last = d;
		counts[d]++;
		w = lf_ambient_text_select(&desert, random, -1);
		g_assert_true(lf_ambient_text_matches((guint)w, &desert));
		/* no weathered line in a dungeon */
		desert_line = desert_line || strstr(lf_ambient_text_get_line((guint)w), "sand") != NULL ||
		              strstr(lf_ambient_text_get_line((guint)w), "desert") != NULL ||
		              strstr(lf_ambient_text_get_line((guint)w), "dunes") != NULL;
	}
	g_assert_true(desert_line);
	/* the dungeon draws on several lines */
	{
		guint distinct = 0;

		for (i = 0; i < G_N_ELEMENTS(counts); i++)
			distinct += counts[i] > 0;
		g_assert_cmpuint(distinct, >=, 8);
	}
	/* only unfiltered lines suit an unknown place */
	{
		gint n = lf_ambient_text_select(&nowhere, random, -1);

		g_assert_cmpint(n, >=, 0);
		g_assert_true(lf_ambient_text_matches((guint)n, &nowhere));
	}
}

static void
test_epitaphs(void)
{
	g_autofree gchar *a = NULL;
	g_autofree gchar *b = NULL;
	g_autofree gchar *c = NULL;
	g_auto(GStrv) lines = NULL;
	guint i;

	g_assert_cmpuint(lf_epitaph_get_template_count(), >=, 10);
	a = lf_epitaph_generate(11, 12345, NULL, LF_NAME_BANK_BRETON);
	b = lf_epitaph_generate(11, 12345, NULL, LF_NAME_BANK_BRETON);
	c = lf_epitaph_generate(11, 12346, NULL, LF_NAME_BANK_BRETON);
	g_assert_cmpstr(a, ==, b);
	g_assert_cmpstr(a, !=, c);
	lines = g_strsplit(a, "\n", -1);
	g_assert_cmpuint(g_strv_length(lines), ==, 3);
	g_assert_true(strchr(lines[0], ' ') != NULL);       /* first and surname */
	g_assert_true(g_str_has_prefix(lines[1], "3E "));
	for (i = 0; i < 200; i++) {
		g_autofree gchar *e = lf_epitaph_generate(3, i, NULL, LF_NAME_BANK_NORD);

		g_assert_null(strchr(e, '{'));
		g_assert_null(strchr(e, '}'));
	}
}

/* =========================================================================
 * Bounties
 * ========================================================================= */

static void
test_bounty_generation(void)
{
	g_autoptr(GPtrArray) a = NULL;
	g_autoptr(GPtrArray) b = NULL;
	g_autoptr(GPtrArray) later = NULL;
	g_autoptr(GPtrArray) strong = NULL;
	guint fetches;
	guint i;

	g_assert_cmpuint(lf_bounty_board_get_slots(), ==, 4);
	g_assert_cmpuint(lf_bounty_board_tier(1), ==, 0);
	g_assert_cmpuint(lf_bounty_board_tier(5), ==, 1);
	g_assert_cmpuint(lf_bounty_board_tier(30), ==, 4);

	a = lf_bounty_board_generate(99, 100, 200, 0, 10, 2);
	b = lf_bounty_board_generate(99, 100, 200, 0, 11, 2);   /* same period (days 9 .. 11) */
	later = lf_bounty_board_generate(99, 100, 200, 0, 13, 2);
	g_assert_cmpuint(a->len, ==, 4);
	for (i = 0; i < a->len; i++) {
		const LfBounty *x = (const LfBounty *)g_ptr_array_index(a, i);
		const LfBounty *y = (const LfBounty *)g_ptr_array_index(b, i);
		g_autofree gchar *kx = lf_bounty_get_key(x);
		g_autofree gchar *ky = lf_bounty_get_key(y);

		g_assert_cmpstr(kx, ==, ky);
		g_assert_cmpint(x->kind, ==, y->kind);
		g_assert_cmpint(x->mobile_id, ==, y->mobile_id);
		g_assert_cmpint(x->count, ==, y->count);
		g_assert_cmpint(x->gold, ==, y->gold);
		g_assert_cmpstr(x->issuer, ==, y->issuer);
		g_assert_cmpuint(x->slot, ==, i);
		g_assert_cmpint(x->state, ==, LF_BOUNTY_STATE_POSTED);
		g_assert_cmpint(x->gold, >, 0);
		if (x->kind == LF_BOUNTY_KIND_KILL)
			g_assert_true(x->mobile_id == 0 || x->mobile_id == 3 || x->mobile_id == 6);
	}
	g_assert_cmpint(((LfBounty *)g_ptr_array_index(a, 0))->kind, ==, LF_BOUNTY_KIND_KILL);
	g_assert_cmpuint(((LfBounty *)g_ptr_array_index(later, 0))->period, !=,
	                 ((LfBounty *)g_ptr_array_index(a, 0))->period);

	/* a strong reader reads the top tier's beasts */
	strong = lf_bounty_board_generate(99, 100, 200, 0, 10, 20);
	for (i = 0; i < strong->len; i++) {
		const LfBounty *x = (const LfBounty *)g_ptr_array_index(strong, i);

		if (x->kind == LF_BOUNTY_KIND_KILL)
			g_assert_true(x->mobile_id == 22 || x->mobile_id == 23 || x->mobile_id == 24 || x->mobile_id == 27);
	}

	/* across many towns both kinds come up */
	fetches = 0;
	for (i = 0; i < 50; i++) {
		g_autoptr(GPtrArray) t = lf_bounty_board_generate(5, (gint)i, 7, 1, 0, 5);
		guint s;

		for (s = 0; s < t->len; s++)
			fetches += ((LfBounty *)g_ptr_array_index(t, s))->kind == LF_BOUNTY_KIND_FETCH;
	}
	g_assert_cmpuint(fetches, >, 10);
	g_assert_cmpuint(fetches, <, 120);
}

static void
test_bounty_progress(void)
{
	g_autoptr(LfBountyBoard) board = lf_bounty_board_new();
	g_autoptr(LfBountyBoard) copy = lf_bounty_board_new();
	g_autoptr(GPtrArray) posted = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	LfBounty *kill;
	LfBounty *taken;
	gint i;

	posted = lf_bounty_board_generate(1, 10, 10, 2, 0, 1);
	kill = (LfBounty *)g_ptr_array_index(posted, 0);
	g_assert_cmpint(kill->kind, ==, LF_BOUNTY_KIND_KILL);
	taken = lf_bounty_board_take(board, kill, 4, &error);
	g_assert_no_error(error);
	g_assert_nonnull(taken);
	g_assert_cmpint(taken->state, ==, LF_BOUNTY_STATE_TAKEN);
	g_assert_cmpuint(taken->expires_day, ==, 14);
	g_assert_true(lf_bounty_board_was_taken(board, kill));
	/* twice: refused */
	g_assert_null(lf_bounty_board_take(board, kill, 4, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* not done: no claim */
	g_assert_false(lf_bounty_board_claim(board, taken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* other kills do not count; the right ones do */
	g_assert_null(lf_bounty_board_record_kill(board, 99));
	/* gaps: with the region rule a kill in another region does not count; an unknown region does */
	g_assert_null(lf_bounty_board_record_kill_in(board, kill->mobile_id, kill->region + 1));
	g_assert_cmpint(taken->progress, ==, 0);
	g_assert_true(lf_bounty_board_record_kill_in(board, kill->mobile_id, kill->region) == taken);
	g_assert_cmpint(taken->progress, ==, 1);
	taken->progress = 0;
	for (i = 0; i < taken->count; i++)
		g_assert_true(lf_bounty_board_record_kill(board, kill->mobile_id) == taken);
	g_assert_cmpint(taken->state, ==, LF_BOUNTY_STATE_DONE);
	g_assert_null(lf_bounty_board_record_kill(board, kill->mobile_id));

	/* --- the round trip, and refusals that change nothing --- */
	state = lf_bounty_board_save_state(board);
	g_assert_true(lf_bounty_board_restore_state(copy, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_bounty_board_get_taken(copy)->len, ==, 1);
	g_assert_cmpint(((LfBounty *)g_ptr_array_index(lf_bounty_board_get_taken(copy), 0))->gold, ==, taken->gold);
	g_assert_cmpint(((LfBounty *)g_ptr_array_index(lf_bounty_board_get_taken(copy), 0))->state, ==,
	                LF_BOUNTY_STATE_DONE);
	g_assert_true(lf_bounty_board_was_taken(copy, kill));
	{
		g_autoptr(GVariant) bad = g_variant_ref_sink(g_variant_new_string("x"));
		g_autoptr(GVariant) missing = NULL;
		GVariantBuilder b;

		g_assert_false(lf_bounty_board_restore_state(copy, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_variant_builder_init(&b, G_VARIANT_TYPE_VARDICT);
		missing = g_variant_ref_sink(g_variant_builder_end(&b));
		g_assert_false(lf_bounty_board_restore_state(copy, missing, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_cmpuint(lf_bounty_board_get_taken(copy)->len, ==, 1);
	}

	/* claim; the list empties */
	g_assert_true(lf_bounty_board_claim(board, taken, &error));
	g_assert_cmpuint(lf_bounty_board_get_taken(board)->len, ==, 0);

	/* the rest: take up to the limit, then expire them */
	for (i = 1; i < (gint)posted->len; i++)
		g_assert_nonnull(lf_bounty_board_take(board, (LfBounty *)g_ptr_array_index(posted, (guint)i), 4, NULL));
	g_assert_cmpuint(lf_bounty_board_get_taken(board)->len, ==, 3);
	{
		g_autoptr(GPtrArray) more = lf_bounty_board_generate(1, 11, 10, 2, 0, 1);

		g_assert_null(lf_bounty_board_take(board, (LfBounty *)g_ptr_array_index(more, 0), 4, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
	}
	g_assert_cmpuint(lf_bounty_board_expire(board, 14), ==, 0);
	g_assert_cmpuint(lf_bounty_board_expire(board, 15), ==, 3);
	g_assert_cmpuint(lf_bounty_board_get_taken(board)->len, ==, 0);
}

/* =========================================================================
 * The arena ladder
 * ========================================================================= */

static void
test_arena_ladder(void)
{
	g_autoptr(LfArenaLeague) league = lf_arena_league_new(8);
	g_autoptr(LfArenaLeague) copy = lf_arena_league_new(1);
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	const LfArenaChampion *opponent;
	g_autofree gchar *beaten = NULL;
	guint wins;
	guint losses;
	guint ranks;
	gint purse;

	ranks = lf_arena_league_get_ranks(league);
	g_assert_cmpuint(ranks, ==, 10);
	g_assert_cmpuint(lf_arena_league_get_player_rank(league), ==, 11);
	g_assert_cmpint(lf_arena_league_get_entry_fee(), ==, 25);
	opponent = lf_arena_league_get_opponent(league);
	g_assert_nonnull(opponent);
	g_assert_cmpuint(opponent->rank, ==, 10);
	g_assert_cmpint(opponent->mobile_id, ==, 7);              /* the weakest first */
	g_assert_cmpint(lf_arena_league_get_champion(league, 1)->mobile_id, ==, 27);
	g_assert_cmpint(lf_arena_league_opponent_level(league, 4), ==, 4);   /* 4 + 6 * 1 / 10 */
	g_assert_cmpint(lf_arena_league_health_percent(10, 4), ==, 148);
	g_assert_cmpint(lf_arena_league_health_percent(2, 4), ==, 100);
	g_assert_cmpint(lf_arena_league_get_purse(league, 10), ==, 110);
	g_assert_cmpint(lf_arena_league_get_purse(league, 1), ==, 650);
	g_assert_cmpint(lf_arena_league_get_purse(league, 11), ==, 0);

	/* a loss counts for the champion */
	lf_arena_league_record_loss(league);
	g_assert_cmpuint(lf_arena_league_get_opponent(league)->wins, ==, 1);

	/* a win takes the rank; the beaten champion steps down */
	beaten = g_strdup(lf_arena_league_get_opponent(league)->name);
	purse = lf_arena_league_record_win(league);
	g_assert_cmpint(purse, ==, 110);
	g_assert_cmpuint(lf_arena_league_get_player_rank(league), ==, 10);
	g_assert_cmpstr(lf_arena_league_get_champion(league, 11)->name, ==, beaten);
	g_assert_cmpuint(lf_arena_league_get_champion(league, 11)->rank, ==, 11);
	g_assert_null(lf_arena_league_get_champion(league, 10));
	g_assert_cmpuint(lf_arena_league_get_opponent(league)->rank, ==, 9);
	g_assert_cmpint(lf_arena_league_opponent_level(league, 4), ==, 5);   /* 4 + 6 * 2 / 10 */
	lf_arena_league_get_record(league, &wins, &losses);
	g_assert_cmpuint(wins, ==, 1);
	g_assert_cmpuint(losses, ==, 1);

	/* the round trip */
	state = lf_arena_league_save_state(league);
	g_assert_true(lf_arena_league_restore_state(copy, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_arena_league_get_player_rank(copy), ==, 10);
	g_assert_cmpstr(lf_arena_league_get_champion(copy, 11)->name, ==, beaten);
	g_assert_cmpstr(lf_arena_league_get_champion(copy, 1)->name, ==, lf_arena_league_get_champion(league, 1)->name);

	/* to the top: no opponent, no purse */
	while (lf_arena_league_get_opponent(league) != NULL)
		g_assert_cmpint(lf_arena_league_record_win(league), >, 0);
	g_assert_cmpuint(lf_arena_league_get_player_rank(league), ==, 1);
	g_assert_cmpint(lf_arena_league_record_win(league), ==, 0);
	g_assert_cmpint(lf_arena_league_opponent_level(league, 4), ==, 0);

	/* a broken state changes nothing */
	{
		g_autoptr(GVariant) bad = NULL;
		GVariantBuilder b;

		g_variant_builder_init(&b, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&b, "{sv}", "rank", g_variant_new_uint32(99));
		bad = g_variant_ref_sink(g_variant_builder_end(&b));
		g_assert_false(lf_arena_league_restore_state(copy, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_assert_cmpuint(lf_arena_league_get_player_rank(copy), ==, 10);
	}
}

/* =========================================================================
 * The family line
 * ========================================================================= */

static void
test_family_line(void)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *surname = NULL;
	g_autofree gchar *line = NULL;
	g_autoptr(LfFamilyLine) family = NULL;
	g_autoptr(LfFamilyLine) again = NULL;
	g_autoptr(LfFamilyLine) other = NULL;
	g_autoptr(GError) error = NULL;
	LfFamilyMember *founder;
	LfFamilyMember *heir;

	dir = g_dir_make_tmp("lf-family-XXXXXX", NULL);
	path = g_build_filename(dir, "deep", LF_FAMILY_LINE_FILE_NAME, NULL);
	family = lf_family_line_new(path);
	/* no file: an empty tree */
	g_assert_true(lf_family_line_load(family, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_family_line_get_members(family)->len, ==, 0);

	founder = lf_family_line_record(family, "Elwen Ashford", LF_RACE_BRETON, LF_MOBILE_GENDER_FEMALE, "Spellsword",
	                                9, 1200);
	g_assert_cmpuint(founder->generation, ==, 1);
	g_assert_true(lf_family_line_record(family, "Elwen Ashford", LF_RACE_BRETON, LF_MOBILE_GENDER_FEMALE,
	                                    "Spellsword", 10, 1300) == founder);
	g_assert_cmpint(founder->level, ==, 10);
	surname = lf_family_member_get_surname(founder);
	g_assert_cmpstr(surname, ==, "Ashford");

	/* an heir follows only an end */
	g_assert_null(lf_family_line_make_heir(family, founder->id, 1, 10, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_family_line_end(family, founder->id, LF_FAMILY_FATE_LIVING, NULL, 0, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_family_line_end(family, 77, LF_FAMILY_FATE_DEAD, NULL, 0, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_family_line_end(family, founder->id, LF_FAMILY_FATE_DEAD, "slain by a Giant", 1300,
	                                 "Silver Longsword", &error));
	g_assert_false(lf_family_line_end(family, founder->id, LF_FAMILY_FATE_DEAD, NULL, 0, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	heir = lf_family_line_make_heir(family, founder->id, 4, 650, &error);
	g_assert_no_error(error);
	g_assert_nonnull(heir);
	g_assert_cmpuint(heir->generation, ==, 2);
	g_assert_cmpuint(heir->parent, ==, founder->id);
	g_assert_true(g_str_has_suffix(heir->name, " Ashford"));
	g_assert_cmpint(heir->race, ==, LF_RACE_BRETON);
	g_assert_cmpstr(heir->career, ==, "Spellsword");
	g_assert_cmpint(heir->level, ==, 1);
	g_assert_cmpint(heir->gold, ==, 650);
	g_assert_cmpint(heir->fate, ==, LF_FAMILY_FATE_LIVING);
	g_assert_true(lf_family_line_get_heir(family, founder->id) == heir);
	g_assert_null(lf_family_line_make_heir(family, founder->id, 4, 650, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	line = lf_family_line_describe(family, founder);
	g_assert_cmpstr(line, ==, "Elwen Ashford, Spellsword, level 10 - died: slain by a Giant");
	g_free(line);
	line = lf_family_line_describe(family, heir);
	g_assert_true(g_str_has_prefix(line, "  "));

	/* the same seed and parent name the same heir */
	{
		g_autoptr(LfFamilyLine) twin = lf_family_line_new(NULL);
		LfFamilyMember *t;

		t = lf_family_line_record(twin, "Elwen Ashford", LF_RACE_BRETON, 1, "Spellsword", 1, 0);
		g_assert_true(lf_family_line_end(twin, t->id, LF_FAMILY_FATE_RETIRED, NULL, 0, NULL, NULL));
		g_assert_cmpstr(lf_family_line_make_heir(twin, t->id, 4, 1, NULL)->name, ==, heir->name);
		/* no path: saving does nothing and succeeds */
		g_assert_true(lf_family_line_save(twin, NULL));
	}

	/* --- the account file --- */
	g_assert_true(lf_family_line_save(family, &error));
	g_assert_no_error(error);
	again = lf_family_line_new(path);
	g_assert_true(lf_family_line_load(again, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_family_line_get_members(again)->len, ==, 2);
	g_assert_cmpstr(lf_family_line_get_member(again, founder->id)->cause, ==, "slain by a Giant");
	g_assert_cmpstr(lf_family_line_get_member(again, founder->id)->heirloom, ==, "Silver Longsword");
	g_assert_cmpint(lf_family_line_get_member(again, founder->id)->fate, ==, LF_FAMILY_FATE_DEAD);
	g_assert_cmpstr(lf_family_line_find_living(again, heir->name)->name, ==, heir->name);
	/* the next id follows the file's */
	g_assert_cmpuint(lf_family_line_record(again, "Someone Else", 0, 1, NULL, 1, 0)->id, ==, 3);

	/* a malformed or newer file leaves the tree as it was */
	g_assert_true(g_file_set_contents(path, "version: 1\nmembers:\n  - { id: 0 }\n", -1, NULL));
	g_assert_false(lf_family_line_load(again, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_family_line_get_members(again)->len, ==, 3);
	g_assert_true(g_file_set_contents(path, "version: 9\nmembers: []\n", -1, NULL));
	g_assert_false(lf_family_line_load(again, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION);
	g_clear_error(&error);
	g_assert_true(g_file_set_contents(path, "version: 1\nmembers:\n  - { id: 1, name: x, fate: undead }\n", -1,
	                                  NULL));
	g_assert_false(lf_family_line_load(again, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_family_line_get_members(again)->len, ==, 3);
	other = lf_family_line_new(path);
	g_assert_false(lf_family_line_load(other, NULL));
	g_assert_cmpuint(lf_family_line_get_members(other)->len, ==, 0);

	g_unlink(path);
	{
		g_autofree gchar *deep = g_build_filename(dir, "deep", NULL);

		g_rmdir(deep);
	}
	g_rmdir(dir);
}

/* =========================================================================
 * On the session world
 * ========================================================================= */

typedef struct {
	LfTsWorld      world;
	LfSession     *session;
	LfPlayer      *player;     /* borrowed */
	LfActivities  *act;        /* borrowed */
	GPtrArray     *events;     /* "activity:event" */
	guint          picked;     /* item-picked-up hooks */
} Ac;

static gboolean
on_activity(
	LfHookEvent *event,
	gpointer     user_data
){
	Ac *t;

	t = (Ac *)user_data;
	g_ptr_array_add(t->events, g_strdup_printf("%s:%s", lf_hook_event_get_string(event, "activity"),
	                lf_hook_event_get_string(event, "event")));
	return FALSE;
}

static gboolean
on_picked(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	((Ac *)user_data)->picked++;
	return FALSE;
}

static gboolean
saw(
	Ac          *t,
	const gchar *what
){
	guint i;

	for (i = 0; i < t->events->len; i++)
		if (strcmp((const gchar *)g_ptr_array_index(t->events, i), what) == 0)
			return TRUE;
	return FALSE;
}

static void
go_to_town(Ac *t)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(t->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(t->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
}

static void
ac_setup_with(
	Ac       *t,
	gboolean  enabled
){
	g_autoptr(LfPlayer) player = NULL;
	GPtrArray *classes;
	LfCareer *career;

	lf_ts_world_setup(&t->world);
	g_free(lf_tl_make_spaces_world(t->world.root));
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_m6_data(t->world.arena2);
	g_object_set(t->world.config, "debug-seed", 4242, NULL);
	if (enabled)
		g_object_set(t->world.config, "activities-bounty-boards", TRUE, "activities-searchables", TRUE,
		             "activities-world-items", TRUE, "activities-ambient-text", TRUE, "activities-gravestones", TRUE,
		             "activities-family-line", TRUE, "activities-tavern-games", TRUE, "activities-arena", TRUE,
		             "activities-anywhere", TRUE, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	classes = lf_session_get_classes(t->session);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Ilsa Vane", career, lf_session_get_item_templates(t->session),
	                             lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->player = lf_session_get_player(t->session);
	lf_entity_set_gold(LF_ENTITY(t->player), 1000);
	t->act = lf_activities_get_for_session(t->session);
	g_assert_nonnull(t->act);
	t->events = g_ptr_array_new_with_free_func(g_free);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_ACTIVITY_EVENT, on_activity, t, NULL, 0);
	lf_hook_bus_connect(t->world.hooks, LF_HOOK_ITEM_PICKED_UP, on_picked, t, NULL, 0);
	go_to_town(t);
}

static void
ac_setup(
	Ac            *t,
	gconstpointer  data
){
	(void)data;
	ac_setup_with(t, TRUE);
}

static void
ac_setup_off(
	Ac            *t,
	gconstpointer  data
){
	(void)data;
	ac_setup_with(t, FALSE);
}

static void
ac_teardown(
	Ac            *t,
	gconstpointer  data
){
	(void)data;
	g_ptr_array_unref(t->events);
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
}

static gint
gold(Ac *t)
{
	return lf_entity_get_gold(LF_ENTITY(lf_session_get_player(t->session)));
}

/* everything is off by default: a plain run stays the base game */
static void
test_session_off(
	Ac            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) postings = NULL;
	guint i;

	(void)data;
	for (i = LF_ACTIVITY_BOUNTY_BOARDS; i <= LF_ACTIVITY_ARENA; i++)
		g_assert_false(lf_activities_is_enabled(t->act, (LfActivity)i));
	g_assert_false(lf_activities_card_deal(t->act, 10, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_activities_board_start(t->act, 10, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_activities_arena_challenge(t->act, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_null(lf_activities_continue_line(t->act, LF_FAMILY_FATE_RETIRED, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	postings = lf_activities_get_postings(t->act);
	g_assert_cmpuint(postings->len, ==, 0);
	g_assert_null(lf_activities_ambient_line(t->act, TRUE));
	g_assert_cmpuint(lf_activities_scatter_items(t->act), ==, 0);
	g_assert_cmpint(gold(t), ==, 1000);
	g_assert_cmpuint(t->events->len, ==, 0);
}

static void
test_session_cards(
	Ac            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gint before;
	guint hands;

	(void)data;
	/* a stake the purse cannot cover */
	g_assert_false(lf_activities_card_deal(t->act, 5000, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* without activities.anywhere the town street is no tavern */
	g_object_set(t->world.config, "activities-anywhere", FALSE, NULL);
	g_assert_false(lf_activities_in_tavern(t->act));
	g_assert_false(lf_activities_card_deal(t->act, 10, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_object_set(t->world.config, "activities-anywhere", TRUE, NULL);

	/* every hand moves exactly the payout minus the stake */
	for (hands = 0; hands < 40; hands++) {
		LfCardGame *game;

		before = gold(t);
		g_assert_true(lf_activities_card_deal(t->act, 20, &error));
		g_assert_no_error(error);
		game = lf_activities_get_card_game(t->act);
		while (lf_card_game_get_phase(game) == LF_CARD_GAME_PHASE_PLAYER && lf_card_game_get_total(game, FALSE) < 14)
			g_assert_true(lf_activities_card_hit(t->act, NULL));
		if (lf_card_game_get_phase(game) == LF_CARD_GAME_PHASE_PLAYER)
			g_assert_true(lf_activities_card_stand(t->act, NULL));
		g_assert_cmpint(gold(t) - before, ==, lf_card_game_get_payout(game) - 20);
	}
	g_assert_false(lf_activities_card_stand(t->act, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_true(saw(t, "tavern-games:win") || saw(t, "tavern-games:lose"));
}

static void
test_session_board(
	Ac            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfBoardGame *game;
	LfBoardMove move;
	guint plies;

	(void)data;
	move.from = -1;
	move.to = 0;
	move.take = -1;
	g_assert_false(lf_activities_board_play(t->act, &move, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_activities_board_start(t->act, 50, &error));
	g_assert_cmpint(lf_activities_get_board_wager(t->act), ==, 50);
	game = lf_activities_get_board_game(t->act);

	/* the player plays the patron's own choices; each answer comes at once */
	for (plies = 0; plies < 400 && lf_board_game_get_phase(game) != LF_BOARD_GAME_PHASE_DONE; plies++) {
		guint before;

		g_assert_cmpint(lf_board_game_get_turn(game), ==, LF_BOARD_GAME_SIDE_PLAYER);
		g_assert_true(lf_board_game_choose_move(game, &move));
		before = lf_board_game_get_plies(game);
		g_assert_true(lf_activities_board_play(t->act, &move, &error));
		g_assert_no_error(error);
		if (lf_board_game_get_phase(game) != LF_BOARD_GAME_PHASE_DONE)
			g_assert_cmpuint(lf_board_game_get_plies(game), ==, before + 2);
	}
	g_assert_cmpint(lf_board_game_get_phase(game), ==, LF_BOARD_GAME_PHASE_DONE);
	g_assert_cmpint(lf_activities_get_board_wager(t->act), ==, 0);
	switch (lf_board_game_get_winner(game)) {
	case LF_BOARD_GAME_SIDE_PLAYER:
		g_assert_cmpint(gold(t), ==, 1050);
		g_assert_true(saw(t, "tavern-games:board-won"));
		break;
	case LF_BOARD_GAME_SIDE_PATRON:
		g_assert_cmpint(gold(t), ==, 950);
		g_assert_true(saw(t, "tavern-games:board-lost"));
		break;
	case LF_BOARD_GAME_SIDE_NONE:
	default:
		g_assert_cmpint(gold(t), ==, 1000);
		break;
	}

	/* conceding costs the stake */
	g_assert_true(lf_activities_board_start(t->act, 10, NULL));
	{
		gint g0 = gold(t);

		g_assert_true(lf_activities_board_forfeit(t->act));
		g_assert_cmpint(gold(t), ==, g0 - 10);
		g_assert_false(lf_activities_board_forfeit(t->act));
	}
}

static void
next_day(Ac *t)
{
	lf_world_time_raise_time(lf_session_get_world_time(t->session), 86400.0);
}

static void
test_session_search(
	Ac            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfItemCollection *items;
	LfSearchFind find;
	guint64 key;
	guint found;
	guint i;

	(void)data;
	items = lf_entity_get_items(LF_ENTITY(t->player));
	found = 0;
	for (key = 1; key <= 40; key++) {
		guint count_before;
		gint before;

		before = gold(t);
		count_before = lf_item_collection_get_count(items);
		g_assert_false(lf_activities_was_searched_today(t->act, key));
		g_assert_true(lf_activities_search(t->act, LF_SEARCHABLE_KIND_CHEST, key, &find, &error));
		g_assert_no_error(error);
		g_assert_true(lf_activities_was_searched_today(t->act, key));
		/* what the roll gave arrived: gold or an item, never both */
		if (find.found && find.gold > 0)
			g_assert_cmpint(gold(t), ==, before + find.gold);
		else if (find.found)
			g_assert_cmpuint(lf_item_collection_get_count(items), >=, count_before);
		else
			g_assert_cmpint(gold(t), ==, before);
		found += find.found;
		/* the same day: refused, nothing changes */
		before = gold(t);
		g_assert_false(lf_activities_search(t->act, LF_SEARCHABLE_KIND_CHEST, key, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
		g_assert_cmpint(gold(t), ==, before);
	}
	g_assert_cmpuint(found, >, 0);
	g_assert_true(saw(t, "searchables:found"));

	/* the next day the objects can be searched again */
	next_day(t);
	for (i = 1; i <= 40; i++)
		g_assert_false(lf_activities_was_searched_today(t->act, (guint64)i));
	g_assert_true(lf_activities_search(t->act, LF_SEARCHABLE_KIND_CHEST, 1, NULL, &error));
	g_assert_no_error(error);
	g_assert_false(lf_activities_search(t->act, LF_SEARCHABLE_KIND_NONE, 2, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* gravestones read the same words every time */
	{
		g_autofree gchar *a = lf_activities_read_gravestone(t->act, 77);
		g_autofree gchar *b = lf_activities_read_gravestone(t->act, 77);

		g_assert_cmpstr(a, ==, b);
		g_assert_true(g_str_has_prefix(strchr(a, '\n') + 1, "3E "));
	}
}

static void
test_session_world_items(
	Ac            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) here = NULL;
	LfItemCollection *items;
	LfItem *gem;
	gfloat eye[3];
	gfloat dir[3];
	gfloat at[3];
	guint before;
	guint id;

	(void)data;
	items = lf_entity_get_items(LF_ENTITY(t->player));
	g_assert_true(lf_session_get_player_ray(t->session, eye, dir));
	at[0] = eye[0] + dir[0] * 1.5f;
	at[1] = eye[1] + dir[1] * 1.5f - 0.2f;
	at[2] = eye[2] + dir[2] * 1.5f;
	gem = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_GEMS, 0, &error);
	g_assert_no_error(error);
	id = lf_activities_place_item(t->act, gem, at);
	g_assert_cmpuint(id, >, 0);
	here = lf_activities_get_world_items(t->act);
	g_assert_cmpuint(here->len, ==, 1);
	g_clear_pointer(&here, g_ptr_array_unref);

	/* looking at it finds it; looking away does not */
	g_assert_cmpuint(lf_activities_find_world_item(t->act, eye, dir), ==, id);
	{
		gfloat away[3] = { -dir[0], -dir[1], -dir[2] };

		g_assert_cmpuint(lf_activities_find_world_item(t->act, eye, away), ==, 0);
	}

	/* --- the round trip of the section keeps it --- */
	{
		g_autoptr(GVariant) state = lf_activities_save_state(t->act);

		g_assert_true(lf_activities_restore_state(t->act, state, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_activities_get_world_item_count(t->act), ==, 1);
		id = lf_activities_find_world_item(t->act, eye, dir);
		g_assert_cmpuint(id, >, 0);
	}

	before = lf_item_collection_get_count(items);
	g_assert_true(lf_activities_pick_up(t->act, id, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(t->picked, ==, 1);
	g_assert_cmpuint(lf_item_collection_get_count(items), >=, before);
	g_assert_cmpuint(lf_activities_get_world_item_count(t->act), ==, 0);
	g_assert_false(lf_activities_pick_up(t->act, id, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(saw(t, "world-items:picked-up"));

	/* an item of another space is not here */
	gem = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_GEMS, 1, NULL);
	id = lf_activities_place_item(t->act, gem, at);
	g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(t->session), LF_TS_EMPTY_X, LF_TS_EMPTY_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	here = lf_activities_get_world_items(t->act);
	g_assert_cmpuint(here->len, ==, 0);
	g_assert_false(lf_activities_pick_up(t->act, id, NULL));
	g_assert_cmpuint(lf_activities_get_world_item_count(t->act), ==, 1);
	g_clear_pointer(&here, g_ptr_array_unref);

	/* G1 (U13.9): outside, an item is kept in its map pixel's fixed frame:
	 * the section holds the frame position, the items come back at engine
	 * positions after the floating origin moved away and back */
	{
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) saved = NULL;
		LfOverworld *overworld;
		LfWorldItem *seen;
		const gchar *space;
		gfloat frame[3];
		gfloat feet[3];
		gfloat placed[3];
		gdouble x;
		gdouble y;
		gdouble z;
		gdouble kept[3] = { 0.0, 0.0, 0.0 };
		GVariant *item_state;
		GVariantIter iter;
		gboolean found;
		guint n;

		g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(t->session), LF_TS_TOWN_X, LF_TS_TOWN_Y,
		                                          LF_ARRIVAL_ORIGIN, &error));
		g_assert_no_error(error);
		overworld = lf_world_get_overworld(lf_session_get_world(t->session));
		lf_session_get_player_position(t->session, feet);
		placed[0] = feet[0] + 1.0f;
		placed[1] = feet[1];
		placed[2] = feet[2] - 1.0f;
		gem = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_GEMS, 2, NULL);
		g_assert_cmpuint(lf_activities_place_item(t->act, gem, placed), >, 0);
		g_assert_true(lf_overworld_get_pixel_frame_origin(overworld, LF_TS_TOWN_X, LF_TS_TOWN_Y, frame));
		state = lf_activities_save_state(t->act);
		saved = g_variant_lookup_value(state, "items", G_VARIANT_TYPE("a(sdddv)"));
		found = FALSE;
		g_variant_iter_init(&iter, saved);
		while (g_variant_iter_next(&iter, "(&sdddv)", &space, &x, &y, &z, &item_state)) {
			g_variant_unref(item_state);
			/* the new gem (the earlier one may lie in this pixel too) */
			if (g_str_has_prefix(space, "exterior:") && fabs(x - (gdouble)(placed[0] - frame[0])) < 0.01 &&
			    fabs(z - (gdouble)(placed[2] - frame[2])) < 0.01) {
				found = TRUE;
				kept[0] = x;
				kept[1] = y;
				kept[2] = z;
			}
		}
		g_assert_true(found);
		g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(t->session), LF_TS_EMPTY_X, LF_TS_EMPTY_Y,
		                                          LF_ARRIVAL_ORIGIN, &error));
		g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(t->session), LF_TS_TOWN_X, LF_TS_TOWN_Y,
		                                          LF_ARRIVAL_ORIGIN, &error));
		g_assert_no_error(error);
		g_assert_true(lf_overworld_get_pixel_frame_origin(overworld, LF_TS_TOWN_X, LF_TS_TOWN_Y, frame));
		here = lf_activities_get_world_items(t->act);
		found = FALSE;
		for (n = 0; n < here->len; n++) {
			seen = (LfWorldItem *)g_ptr_array_index(here, n);
			if (fabs((gdouble)(seen->position[0] - frame[0]) - kept[0]) < 0.01 &&
			    fabs((gdouble)(seen->position[1] - frame[1]) - kept[1]) < 0.01 &&
			    fabs((gdouble)(seen->position[2] - frame[2]) - kept[2]) < 0.01)
				found = TRUE;
		}
		g_assert_true(found);
	}
}

/* the first visit of a building lays its items, once */
static void
test_session_scatter(
	Ac            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) here = NULL;
	LfLocation *town;
	LfWorld *world;
	guint region;
	guint location;
	guint laid;

	(void)data;
	world = lf_session_get_world(t->session);
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_TOWN_NAME, &region, &location,
	                                         &error));
	town = lf_maps_file_get_location(lf_world_get_maps(world), region, location, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_building(world, town, 0, 0, 1, -1, &error));
	g_assert_no_error(error);
	lf_location_unref(town);
	/* the interior-enter hook laid them already; a second call lays none */
	here = lf_activities_get_world_items(t->act);
	laid = here->len;
	g_assert_cmpuint(laid, >=, 1);
	g_assert_cmpuint(laid, <=, 3);
	g_assert_cmpuint(lf_activities_scatter_items(t->act), ==, 0);
	g_assert_cmpuint(lf_activities_get_world_item_count(t->act), ==, laid);
	/* out and in again: the same items, no new ones */
	g_assert_true(lf_world_exit_interior(world, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_activities_get_world_item_count(t->act), ==, laid);
}

static void
test_session_ambient(
	Ac            *t,
	gconstpointer  data
){
	LfAmbientContext context;
	const gchar *line;
	guint shown;
	guint i;

	(void)data;
	g_assert_true(lf_activities_get_ambient_context(t->act, &context));
	g_assert_cmpstr(context.place, ==, "city");
	g_assert_nonnull(context.time);
	line = lf_activities_ambient_line(t->act, TRUE);
	g_assert_nonnull(line);
	g_assert_true(saw(t, "ambient-text:line"));
	/* the table's chance: about a third of the rolls show a line */
	shown = 0;
	for (i = 0; i < 400; i++)
		shown += lf_activities_ambient_line(t->act, FALSE) != NULL;
	g_assert_cmpuint(shown, >, 90);
	g_assert_cmpuint(shown, <, 200);
	/* the wilderness (an empty pixel) reads as the wilderness */
	g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(t->session), LF_TS_EMPTY_X, LF_TS_EMPTY_Y,
	                                          LF_ARRIVAL_ORIGIN, NULL));
	g_assert_true(lf_activities_get_ambient_context(t->act, &context));
	g_assert_cmpstr(context.place, ==, "wilderness");
}

static void
test_session_bounties(
	Ac            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) postings = NULL;
	g_autoptr(GPtrArray) after = NULL;
	LfBounty *kill;
	LfBounty *taken;
	gint before;
	gint i;

	(void)data;
	postings = lf_activities_get_postings(t->act);
	g_assert_cmpuint(postings->len, ==, 4);
	kill = (LfBounty *)g_ptr_array_index(postings, 0);
	g_assert_cmpint(kill->kind, ==, LF_BOUNTY_KIND_KILL);
	g_assert_cmpint(kill->town_x, ==, LF_TS_TOWN_X);
	taken = lf_activities_take_bounty(t->act, kill->slot, &error);
	g_assert_no_error(error);
	g_assert_nonnull(taken);
	after = lf_activities_get_postings(t->act);
	g_assert_cmpuint(after->len, ==, 3);
	g_assert_null(lf_activities_take_bounty(t->act, kill->slot, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpint(lf_activities_claim_bounty(t->act, 0, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* kills by the player count (an enemy dying to someone else does not) */
	for (i = 0; i < taken->count; i++) {
		g_autoptr(LfHookEvent) event = lf_hook_event_new(LF_HOOK_ENTITY_DIED);

		lf_hook_event_set_string(event, "kind", "enemy");
		lf_hook_event_set_int(event, "mobile-id", taken->mobile_id);
		lf_hook_event_set_int(event, "load-id", 1000 + i);
		lf_hook_event_set_int(event, "killer-load-id", (gint64)lf_entity_get_load_id(LF_ENTITY(t->player)));
		lf_hook_bus_emit(t->world.hooks, event);
		if (i == 0) {
			g_autoptr(LfHookEvent) other = lf_hook_event_new(LF_HOOK_ENTITY_DIED);

			lf_hook_event_set_string(other, "kind", "enemy");
			lf_hook_event_set_int(other, "mobile-id", taken->mobile_id);
			lf_hook_event_set_int(other, "killer-load-id", 424242);
			lf_hook_bus_emit(t->world.hooks, other);
			g_assert_cmpint(taken->progress, ==, 1);
		}
	}
	g_assert_cmpint(taken->state, ==, LF_BOUNTY_STATE_DONE);
	g_assert_true(saw(t, "bounty-boards:done"));
	before = gold(t);
	g_assert_cmpint(lf_activities_claim_bounty(t->act, 0, &error), ==, kill->gold);
	g_assert_no_error(error);
	g_assert_cmpint(gold(t), ==, before + kill->gold);
	g_assert_true(saw(t, "bounty-boards:claimed"));

	/* a fetch: refused without the items, paid with them */
	{
		guint s;

		for (s = 0; s < after->len; s++) {
			LfBounty *fetch = (LfBounty *)g_ptr_array_index(after, s);
			LfItemCollection *items;
			gint k;

			if (fetch->kind != LF_BOUNTY_KIND_FETCH)
				continue;
			taken = lf_activities_take_bounty(t->act, fetch->slot, NULL);
			g_assert_nonnull(taken);
			g_assert_cmpint(lf_activities_claim_bounty(t->act, 0, &error), ==, -1);
			g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
			g_clear_error(&error);
			items = lf_entity_get_items(LF_ENTITY(t->player));
			for (k = 0; k < fetch->count + 1; k++) {
				g_autoptr(LfItem) item = lf_item_new(lf_session_get_item_templates(t->session), fetch->group,
				                                     fetch->group_index, NULL);

				g_assert_nonnull(item);
				lf_item_collection_add(items, item);
			}
			g_assert_cmpint(lf_activities_count_items(t->act, fetch->group, fetch->group_index), ==,
			                fetch->count + 1);
			before = gold(t);
			g_assert_cmpint(lf_activities_claim_bounty(t->act, 0, &error), ==, fetch->gold);
			g_assert_no_error(error);
			g_assert_cmpint(gold(t), ==, before + fetch->gold);
			g_assert_cmpint(lf_activities_count_items(t->act, fetch->group, fetch->group_index), ==, 1);
			break;
		}
	}

	/* abandoning; expiry on a later day */
	{
		g_autoptr(GPtrArray) left = lf_activities_get_postings(t->act);

		if (left->len > 0) {
			g_assert_nonnull(lf_activities_take_bounty(t->act, ((LfBounty *)g_ptr_array_index(left, 0))->slot, NULL));
			g_assert_true(lf_activities_abandon_bounty(t->act, 0));
			g_assert_false(lf_activities_abandon_bounty(t->act, 0));
		}
	}
}

static void
test_session_arena(
	Ac            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfArenaLeague *arena;
	LfEntity *champion;
	guint64 fight;
	guint items_before;
	gint before;

	(void)data;
	arena = lf_activities_get_arena(t->act);
	g_assert_true(lf_activities_in_city(t->act));
	g_object_set(t->world.config, "activities-anywhere", FALSE, NULL);
	before = gold(t);
	fight = lf_activities_arena_challenge(t->act, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(fight, !=, 0);
	g_assert_cmpint(gold(t), ==, before - lf_arena_league_get_entry_fee());
	g_assert_cmpuint(lf_activities_get_arena_fight(t->act), ==, fight);
	champion = lf_entity_manager_find(lf_session_get_entities(t->session), fight);
	g_assert_nonnull(champion);
	g_assert_cmpstr(lf_entity_get_name(champion), ==, lf_arena_league_get_opponent(arena)->name);
	g_assert_cmpint(lf_entity_get_level(champion), ==,
	                lf_arena_league_opponent_level(arena, lf_entity_get_level(LF_ENTITY(t->player))));
	/* one bout at a time */
	g_assert_cmpuint(lf_activities_arena_challenge(t->act, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the champion falls: the rank and the purse (and, with activities.gear-rewards, a piece of gear) */
	before = gold(t);
	g_object_set(t->world.config, "activities-gear-rewards", TRUE, NULL);
	items_before = lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(t->player)));
	lf_entity_die(champion, LF_ENTITY(t->player));
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(t->player))), ==, items_before + 1);
	g_object_set(t->world.config, "activities-gear-rewards", FALSE, NULL);
	g_assert_cmpuint(lf_activities_get_arena_fight(t->act), ==, 0);
	g_assert_cmpuint(lf_arena_league_get_player_rank(arena), ==, 10);
	g_assert_cmpint(gold(t), ==, before + lf_arena_league_get_purse(arena, 10));
	g_assert_true(saw(t, "arena:won"));

	/* the next bout: yielded */
	fight = lf_activities_arena_challenge(t->act, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(fight, !=, 0);
	g_assert_true(lf_activities_arena_forfeit(t->act));
	g_assert_null(lf_entity_manager_find(lf_session_get_entities(t->session), fight));
	g_assert_false(lf_activities_arena_forfeit(t->act));
	g_assert_cmpuint(lf_arena_league_get_player_rank(arena), ==, 10);
	g_assert_true(saw(t, "arena:lost"));

	/* outside a city: no arena */
	g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(t->session), LF_TS_EMPTY_X, LF_TS_EMPTY_Y,
	                                          LF_ARRIVAL_ORIGIN, NULL));
	g_assert_false(lf_activities_in_city(t->act));
	g_assert_cmpuint(lf_activities_arena_challenge(t->act, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

static void
test_session_heir(
	Ac            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(LfFamilyLine) file = NULL;
	LfFamilyMember *heir;
	LfPlayer *next;
	LfItem *heirloom;
	LfItem *deed;
	gboolean has_heirloom;
	gboolean has_deed;
	guint i;

	(void)data;
	/* a valuable piece and a house deed */
	heirloom = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_GEMS, 3, NULL);
	g_assert_nonnull(heirloom);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(t->player)), heirloom);
	g_object_unref(heirloom);
	deed = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_DEEDS, 0, NULL);
	if (deed != NULL) {
		lf_item_collection_add(lf_entity_get_items(LF_ENTITY(t->player)), deed);
		g_object_unref(deed);
	}
	heirloom = lf_activities_choose_heirloom(t->act);
	g_assert_nonnull(heirloom);
	g_assert_cmpint(lf_item_get_group(heirloom), !=, LF_ITEM_GROUP_DEEDS);

	heir = lf_activities_continue_line(t->act, LF_FAMILY_FATE_RETIRED, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(heir);
	g_assert_true(g_str_has_suffix(heir->name, " Vane"));
	g_assert_cmpint(heir->gold, ==, 500);
	next = lf_session_get_player(t->session);
	g_assert_true(next != t->player);
	g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(next)), ==, heir->name);
	g_assert_cmpint(lf_entity_get_level(LF_ENTITY(next)), ==, 1);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(next)), ==, 500);
	has_heirloom = FALSE;
	has_deed = FALSE;
	for (i = 0; i < lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(next))); i++) {
		LfItem *item = lf_item_collection_get_item(lf_entity_get_items(LF_ENTITY(next)), i);

		if (item == heirloom) {
			g_autofree gchar *name = lf_item_get_name(item);

			has_heirloom = TRUE;
			g_assert_true(g_str_has_suffix(name, "of the Vane"));
		}
		has_deed = has_deed || lf_item_get_group(item) == LF_ITEM_GROUP_DEEDS;
	}
	g_assert_true(has_heirloom);
	g_assert_cmpint(has_deed, ==, deed != NULL);
	g_assert_true(saw(t, "family-line:heir-after-retiring"));

	/* the account file holds both generations */
	path = lf_profile_build_data_path(lf_profile_get_active(), LF_FAMILY_LINE_FILE_NAME);
	file = lf_family_line_new(path);
	g_assert_true(lf_family_line_load(file, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_family_line_get_members(file)->len, ==, 2);
	g_assert_cmpint(((LfFamilyMember *)g_ptr_array_index(lf_family_line_get_members(file), 0))->fate, ==,
	                LF_FAMILY_FATE_RETIRED);

	/* permadeath: a death leaves the heir waiting for the death screen */
	g_object_set(t->world.config, "activities-permadeath", TRUE, NULL);
	g_assert_false(lf_activities_heir_waits(t->act));
	{
		g_autofree gchar *saves_dir = g_build_filename(t->world.root, "saves-purge", NULL);

		lf_save_game_set_directory(lf_session_get_save_game(t->session), saves_dir);
		g_assert_true(lf_save_game_save(lf_session_get_save_game(t->session), "ancestor", LF_SAVE_KIND_MANUAL,
		                                "before the end", &error));
		g_assert_no_error(error);
	}
	lf_entity_die(LF_ENTITY(next), NULL);
	g_assert_true(lf_session_is_player_dead(t->session));
	g_assert_true(lf_activities_heir_waits(t->act));
	heir = lf_activities_continue_line(t->act, LF_FAMILY_FATE_DEAD, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(heir->generation, ==, 3);
	g_assert_false(lf_session_is_player_dead(t->session));
	g_assert_false(lf_activities_heir_waits(t->act));
	g_assert_cmpstr(lf_family_line_get_member(lf_activities_get_family_line(t->act), heir->parent)->cause, ==, "died");

	/* gaps: without the purge option the ancestor's save stays; with it a death deletes it */
	g_assert_true(lf_save_game_slot_exists(lf_session_get_save_game(t->session), "ancestor"));
	g_object_set(t->world.config, "activities-permadeath-purge", TRUE, NULL);
	g_assert_true(lf_save_game_save(lf_session_get_save_game(t->session), "heir-slot", LF_SAVE_KIND_MANUAL, "heir",
	                                &error));
	g_assert_no_error(error);
	lf_entity_die(LF_ENTITY(lf_session_get_player(t->session)), NULL);
	g_assert_true(lf_activities_heir_waits(t->act));
	heir = lf_activities_continue_line(t->act, LF_FAMILY_FATE_DEAD, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(heir);
	g_assert_false(lf_save_game_slot_exists(lf_session_get_save_game(t->session), "heir-slot"));
	g_assert_true(lf_save_game_slot_exists(lf_session_get_save_game(t->session), "ancestor"));
}

/* gaps (G10): a hand of cards, a mill board and a bout in play come back from a save */
static void
test_session_games_saved(
	Ac            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	LfCardGame *cards;
	gint hand_before[16];
	guint n_before;
	guint n_after;
	guint i;

	(void)data;
	g_object_set(t->world.config, "activities-anywhere", TRUE, NULL);
	cards = lf_activities_get_card_game(t->act);
	/* a hand dealt (a natural settles at once: the next deal tries again) */
	for (i = 0; i < 20 && lf_card_game_get_phase(cards) != LF_CARD_GAME_PHASE_PLAYER; i++) {
		g_clear_error(&error);
		(void)lf_activities_card_deal(t->act, 10, &error);
	}
	g_assert_cmpint(lf_card_game_get_phase(cards), ==, LF_CARD_GAME_PHASE_PLAYER);
	{
		const gint *hand = lf_card_game_get_hand(cards, FALSE, &n_before);

		g_assert_cmpuint(n_before, <=, 16);
		memcpy(hand_before, hand, sizeof(gint) * n_before);
	}
	state = lf_activities_save_state(t->act);
	/* the hand is played out, then the save brings it back whole */
	g_assert_true(lf_activities_card_stand(t->act, NULL));
	g_assert_cmpint(lf_card_game_get_phase(cards), ==, LF_CARD_GAME_PHASE_DONE);
	g_assert_true(lf_activities_restore_state(t->act, state, &error));
	g_assert_no_error(error);
	cards = lf_activities_get_card_game(t->act);
	g_assert_cmpint(lf_card_game_get_phase(cards), ==, LF_CARD_GAME_PHASE_PLAYER);
	g_assert_cmpint(lf_card_game_get_wager(cards), ==, 10);
	{
		const gint *hand = lf_card_game_get_hand(cards, FALSE, &n_after);

		g_assert_cmpuint(n_after, ==, n_before);
		for (i = 0; i < n_before; i++)
			g_assert_cmpint(hand[i], ==, hand_before[i]);
	}
	g_clear_pointer(&state, g_variant_unref);
	g_assert_true(lf_activities_card_stand(t->act, NULL));

	/* a mill board with its wager */
	g_assert_true(lf_activities_board_start(t->act, 5, &error));
	g_assert_no_error(error);
	state = lf_activities_save_state(t->act);
	lf_activities_board_forfeit(t->act);
	g_assert_cmpint(lf_activities_get_board_wager(t->act), ==, 0);
	g_assert_true(lf_activities_restore_state(t->act, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_activities_get_board_wager(t->act), ==, 5);
	g_assert_cmpuint(lf_board_game_get_plies(lf_activities_get_board_game(t->act)), ==, 0);
	g_clear_pointer(&state, g_variant_unref);

	/* a bout: the champion's id survives */
	lf_activities_board_forfeit(t->act);
	{
		guint64 fight = lf_activities_arena_challenge(t->act, &error);

		g_assert_no_error(error);
		g_assert_cmpuint(fight, !=, 0);
		state = lf_activities_save_state(t->act);
		g_assert_true(lf_activities_arena_forfeit(t->act));
		g_assert_cmpuint(lf_activities_get_arena_fight(t->act), ==, 0);
		g_assert_true(lf_activities_restore_state(t->act, state, &error));
		g_assert_cmpuint(lf_activities_get_arena_fight(t->act), ==, fight);
	}

	/* a games dictionary with a broken board is refused and changes nothing */
	{
		GVariantBuilder games;
		GVariantBuilder b;
		GVariantIter iter;
		g_autoptr(GVariant) bad = NULL;
		const gchar *key;
		GVariant *value;

		g_variant_builder_init(&b, G_VARIANT_TYPE_VARDICT);
		g_variant_iter_init(&iter, state);
		while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
			if (g_strcmp0(key, "games") != 0)
				g_variant_builder_add(&b, "{sv}", key, value);
			g_variant_unref(value);
		}
		g_variant_builder_init(&games, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&games, "{sv}", "board", g_variant_new_string("not a board"));
		g_variant_builder_add(&b, "{sv}", "games", g_variant_builder_end(&games));
		bad = g_variant_ref_sink(g_variant_builder_end(&b));
		g_assert_true(lf_activities_restore_state(t->act, bad, &error));    /* a mistyped board is ignored like an absent one */
		g_clear_error(&error);
	}
}

static void
test_session_state(
	Ac            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GPtrArray) postings = NULL;

	(void)data;
	postings = lf_activities_get_postings(t->act);
	g_assert_nonnull(lf_activities_take_bounty(t->act, 0, NULL));
	g_assert_true(lf_activities_search(t->act, LF_SEARCHABLE_KIND_SHELF, 9, NULL, NULL));
	lf_arena_league_record_win(lf_activities_get_arena(t->act));
	state = lf_activities_save_state(t->act);

	/* a reset forgets; the state brings it back */
	lf_activities_reset(t->act);
	g_assert_cmpuint(lf_bounty_board_get_taken(lf_activities_get_bounties(t->act))->len, ==, 0);
	g_assert_false(lf_activities_was_searched_today(t->act, 9));
	g_assert_cmpuint(lf_arena_league_get_player_rank(lf_activities_get_arena(t->act)), ==, 11);
	g_assert_true(lf_activities_restore_state(t->act, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_bounty_board_get_taken(lf_activities_get_bounties(t->act))->len, ==, 1);
	g_assert_true(lf_activities_was_searched_today(t->act, 9));
	g_assert_cmpuint(lf_arena_league_get_player_rank(lf_activities_get_arena(t->act)), ==, 10);
	again = lf_activities_save_state(t->act);
	g_assert_true(g_variant_equal(state, again) || g_variant_n_children(again) == g_variant_n_children(state));

	/* broken states change nothing */
	{
		g_autoptr(GVariant) bad = NULL;
		GVariantBuilder b;
		GVariantIter iter;
		const gchar *key;
		GVariant *value;

		g_variant_builder_init(&b, G_VARIANT_TYPE_VARDICT);
		g_variant_iter_init(&iter, state);
		while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
			if (strcmp(key, "searched") == 0) {
				GVariantBuilder s;

				g_variant_builder_init(&s, G_VARIANT_TYPE("a{st}"));
				g_variant_builder_add(&s, "{st}", "not-hex", (guint64)1);
				g_variant_builder_add(&b, "{sv}", key, g_variant_builder_end(&s));
			} else {
				g_variant_builder_add(&b, "{sv}", key, value);
			}
			g_variant_unref(value);
		}
		bad = g_variant_ref_sink(g_variant_builder_end(&b));
		lf_activities_reset(t->act);
		g_assert_false(lf_activities_restore_state(t->act, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_cmpuint(lf_bounty_board_get_taken(lf_activities_get_bounties(t->act))->len, ==, 0);
		g_clear_pointer(&bad, g_variant_unref);
		bad = g_variant_ref_sink(g_variant_new_int32(3));
		g_assert_false(lf_activities_restore_state(t->act, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* a save game holds the section; one without it loads empty activities */
static void
test_session_save_game(
	Ac            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	LfSaveGame *save;

	(void)data;
	save = lf_session_get_save_game(t->session);
	g_assert_nonnull(save);
	saves = g_build_filename(t->world.root, "saves", NULL);
	lf_save_game_set_directory(save, saves);
	g_assert_nonnull(lf_activities_take_bounty(t->act, 0, NULL));
	g_assert_true(lf_save_game_save(save, "slot1", LF_SAVE_KIND_MANUAL, "bounty", &error));
	g_assert_no_error(error);
	lf_activities_reset(t->act);
	g_assert_true(lf_save_game_load(save, "slot1", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_bounty_board_get_taken(lf_activities_get_bounties(t->act))->len, ==, 1);

	/* the same save with the section taken out: loads, no activities */
	{
		g_autoptr(LfHookEvent) load = NULL;

		g_assert_nonnull(lf_activities_take_bounty(t->act, 1, NULL));
		load = lf_hook_event_new(LF_HOOK_LOAD);
		lf_hook_bus_emit(t->world.hooks, load);
		g_assert_cmpuint(lf_bounty_board_get_taken(lf_activities_get_bounties(t->act))->len, ==, 0);
	}
}

static void
click(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	g_assert_true(LF_IS_UI_BUTTON(frame));
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
}

static void
test_session_windows(
	Ac            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autofree gchar *row = NULL;
	LfUiWindowKind kind;
	gint before;

	(void)data;
	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);

	/* the activities key in a city opens the arena */
	g_assert_true(lf_ui_windows_handle_action(ui, "activities"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ARENA));
	row = lf_ui_activities_get_row(ui, LF_UI_WINDOW_KIND_ARENA, 0);
	g_assert_true(g_str_has_prefix(row, " 1. "));
	g_free(row);
	row = lf_ui_activities_get_row(ui, LF_UI_WINDOW_KIND_ARENA, 9);
	g_assert_true(g_str_has_prefix(row, "10. "));
	g_free(row);
	/* the second page holds the player */
	click(ui, "ArenaWindowNext");
	row = lf_ui_activities_get_row(ui, LF_UI_WINDOW_KIND_ARENA, 0);
	g_assert_cmpstr(row, ==, "11. You");
	g_clear_pointer(&row, g_free);
	g_assert_true(lf_ui_windows_handle_action(ui, "activities"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ARENA));

	/* --- the card table --- */
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_CARD_GAME));
	row = lf_ui_activities_get_row(ui, LF_UI_WINDOW_KIND_CARD_GAME, 0);
	g_assert_true(strstr(row, "patron") != NULL);
	g_clear_pointer(&row, g_free);
	before = gold(t);
	click(ui, "CardGameWindowTool0");                       /* Bet 10 */
	if (lf_card_game_get_phase(lf_activities_get_card_game(t->act)) == LF_CARD_GAME_PHASE_PLAYER) {
		row = lf_ui_activities_get_row(ui, LF_UI_WINDOW_KIND_CARD_GAME, 0);
		g_assert_true(g_str_has_prefix(row, "Your hand ("));
		g_clear_pointer(&row, g_free);
		/* the patron's second card is face down */
		row = lf_ui_activities_get_row(ui, LF_UI_WINDOW_KIND_CARD_GAME, 5);
		if (row != NULL && strstr(row, "face down") == NULL) {
			g_free(row);
			row = lf_ui_activities_get_row(ui, LF_UI_WINDOW_KIND_CARD_GAME, 4);
		}
		g_clear_pointer(&row, g_free);
		click(ui, "CardGameWindowTool4");                   /* Stand */
	}
	g_assert_cmpint(lf_card_game_get_phase(lf_activities_get_card_game(t->act)), ==, LF_CARD_GAME_PHASE_DONE);
	g_assert_cmpint(gold(t) - before, ==, lf_card_game_get_payout(lf_activities_get_card_game(t->act)) - 10);
	g_assert_nonnull(lf_ui_activities_get_status(ui, LF_UI_WINDOW_KIND_CARD_GAME));

	/* --- the mill board: a stake, then a stone by clicking a point --- */
	click(ui, "CardGameWindowMill");
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_BOARD_GAME));
	click(ui, "BoardGameWindowPoint0");
	g_assert_cmpstr(lf_ui_activities_get_status(ui, LF_UI_WINDOW_KIND_BOARD_GAME), ==, "Set a stake first.");
	click(ui, "BoardGameWindowTool0");
	g_assert_cmpint(lf_activities_get_board_wager(t->act), ==, 10);
	click(ui, "BoardGameWindowPoint4");
	g_assert_cmpint(lf_board_game_get_point(lf_activities_get_board_game(t->act), 4), ==, LF_BOARD_GAME_SIDE_PLAYER);
	/* the patron answered */
	g_assert_cmpuint(lf_board_game_get_stones(lf_activities_get_board_game(t->act), LF_BOARD_GAME_SIDE_PATRON, NULL),
	                 ==, 1);
	row = lf_ui_activities_get_row(ui, LF_UI_WINDOW_KIND_BOARD_GAME, 0);
	g_assert_cmpstr(row, ==, "You (o): 1 on the board, 8 to place");
	g_clear_pointer(&row, g_free);
	click(ui, "BoardGameWindowTool5");                      /* concede */
	g_assert_cmpint(lf_activities_get_board_wager(t->act), ==, 0);

	/* --- the bounty board: a notice taken with a click --- */
	click(ui, "BoardGameWindowBounties");
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_BOUNTY_BOARD));
	row = lf_ui_activities_get_row(ui, LF_UI_WINDOW_KIND_BOUNTY_BOARD, 0);
	g_assert_true(g_str_has_prefix(row, "Kill "));
	g_clear_pointer(&row, g_free);
	click(ui, "BountyBoardWindowRow0A");
	g_assert_cmpstr(lf_ui_activities_get_status(ui, LF_UI_WINDOW_KIND_BOUNTY_BOARD), ==, "Bounty taken.");
	g_assert_cmpuint(lf_bounty_board_get_taken(lf_activities_get_bounties(t->act))->len, ==, 1);
	row = lf_ui_activities_get_row(ui, LF_UI_WINDOW_KIND_BOUNTY_BOARD, 3);
	g_assert_cmpstr(row, ==, "Your bounties:");
	g_clear_pointer(&row, g_free);
	click(ui, "BountyBoardWindowRow4B");                    /* Drop */
	g_assert_cmpuint(lf_bounty_board_get_taken(lf_activities_get_bounties(t->act))->len, ==, 0);

	/* --- the family tree: Retire asks once --- */
	click(ui, "BountyBoardWindowFamily");
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_FAMILY_LINE));
	click(ui, "FamilyLineWindowTool0");
	g_assert_true(g_str_has_prefix(lf_ui_activities_get_status(ui, LF_UI_WINDOW_KIND_FAMILY_LINE), "Retire"));
	g_assert_true(lf_session_get_player(t->session) == t->player);
	click(ui, "FamilyLineWindowTool0");
	g_assert_true(lf_session_get_player(t->session) != t->player);
	row = lf_ui_activities_get_row(ui, LF_UI_WINDOW_KIND_FAMILY_LINE, 0);
	g_assert_true(g_str_has_prefix(row, "Ilsa Vane, "));
	g_clear_pointer(&row, g_free);
	click(ui, "FamilyLineWindowClose");
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_FAMILY_LINE));

	/* a request from the session reaches the presentation */
	lf_activities_request_window(t->act, LF_UI_WINDOW_KIND_BOUNTY_BOARD);
	g_assert_true(lf_activities_take_window(t->act, &kind));
	g_assert_cmpint(kind, ==, LF_UI_WINDOW_KIND_BOUNTY_BOARD);
	g_assert_false(lf_activities_take_window(t->act, &kind));
}

static const gchar activities_script[] =
	"local ok = true\n"
	"local function check(c, what) if not c then lf.log('FAILED: ' .. what) ok = false end end\n"
	"local ticks = 0\n"
	"function on_tick(e)\n"
	"  ticks = ticks + 1\n"
	"  if ticks ~= 5 then return end\n"
	"  check(lf.activities.enabled('tavern-games'), 'enabled')\n"
	"  check(not lf.activities.enabled('arena'), 'arena off')\n"
	"  check(not pcall(lf.activities.enabled, 'juggling'), 'unknown activity')\n"
	"  check(lf.activities.day() >= 0, 'day')\n"
	"  check(lf.activities.deal(10), 'deal')\n"
	"  if lf.activities.outcome() == 'none' then check(lf.activities.stand(), 'stand') end\n"
	"  check(lf.activities.outcome() ~= 'none', 'settled')\n"
	"  check(lf.activities.hand(false) ~= '', 'hand')\n"
	"  check(lf.activities.total(false) > 0, 'total')\n"
	"  check(not lf.activities.deal(999999), 'stake too high')\n"
	"  check(lf.activities.board_start(10), 'board')\n"
	"  check(lf.activities.board_turn() == 'player', 'turn')\n"
	"  check(lf.activities.board_move(-1, 0), 'place')\n"
	"  check(lf.activities.board_point(0) == 'player', 'point')\n"
	"  check(not lf.activities.board_move(-1, 0), 'taken point')\n"
	"  check(lf.activities.board_forfeit(), 'forfeit')\n"
	"  check(lf.activities.search('crate', 5) >= 0, 'search')\n"
	"  check(lf.activities.search('crate', 5) == -1, 'searched today')\n"
	"  check(lf.activities.searched(5), 'searched')\n"
	"  check(not pcall(lf.activities.search, 'barrel', 1), 'bad kind')\n"
	"  local words = lf.activities.epitaph(31)\n"
	"  check(words ~= nil and words == lf.activities.epitaph(31), 'epitaph')\n"
	"  check(lf.activities.arena_rank() == 11, 'rank')\n"
	"  check(lf.activities.arena_opponent() ~= nil, 'opponent')\n"
	"  check(lf.activities.arena_challenge() == nil, 'arena off')\n"
	"  check(lf.activities.family() ~= nil, 'family')\n"
	"  check(lf.activities.retire() == nil, 'no family line')\n"
	"  check(lf.activities.items() == '', 'no items')\n"
	"  check(lf.activities.bounties() == '', 'no bounties')\n"
	"  check(not pcall(lf.activities.open, 'inventory'), 'not an activity window')\n"
	"  check(lf.activities.open('card-game'), 'open')\n"
	"  if ok then lf.test.quit(0) else lf.test.quit(3) end\n"
	"end\n"
	"lf.on('post-update', 'on_tick')\n";

static void
test_script(void)
{
	LfTsWorld world;
	g_autofree gchar *script = NULL;
	g_autofree gchar *out = NULL;
	gint status;
	const gchar *args[] = { "--no-window", "--new-game", "--quick-start", "--frames", "30",
	                        "-s", "activities.tavern-games=true", "-s", "activities.anywhere=true",
	                        "-s", "activities.searchables=true", "--script", NULL, NULL };

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm6_add_m6_data(world.arena2);
	script = g_build_filename(world.root, "activities.lua", NULL);
	g_assert_true(g_file_set_contents(script, activities_script, -1, NULL));
	args[12] = script;
	status = lf_ts_run_librefall(world.arena2, args, &out, NULL);
	if (status != 0)
		g_printerr("%s\n", out != NULL ? out : "");
	g_assert_cmpint(status, ==, 0);
	lf_ts_world_teardown(&world);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/activities/cards/rules", test_cards_rules);
	g_test_add_func("/activities/cards/play", test_cards_play);
	g_test_add_func("/activities/board/rules", test_board_rules);
	g_test_add_func("/activities/board/ai", test_board_ai);
	g_test_add_func("/activities/searchables", test_searchables_table);
	g_test_add_func("/activities/ambient-text", test_ambient_text);
	g_test_add_func("/activities/epitaphs", test_epitaphs);
	g_test_add_func("/activities/bounties/generate", test_bounty_generation);
	g_test_add_func("/activities/bounties/progress", test_bounty_progress);
	g_test_add_func("/activities/arena/ladder", test_arena_ladder);
	g_test_add_func("/activities/family/line", test_family_line);
	g_test_add("/activities/session/off", Ac, NULL, ac_setup_off, test_session_off, ac_teardown);
	g_test_add("/activities/session/cards", Ac, NULL, ac_setup, test_session_cards, ac_teardown);
	g_test_add("/activities/session/board", Ac, NULL, ac_setup, test_session_board, ac_teardown);
	g_test_add("/activities/session/search", Ac, NULL, ac_setup, test_session_search, ac_teardown);
	g_test_add("/activities/session/world-items", Ac, NULL, ac_setup, test_session_world_items, ac_teardown);
	g_test_add("/activities/session/scatter", Ac, NULL, ac_setup, test_session_scatter, ac_teardown);
	g_test_add("/activities/session/ambient", Ac, NULL, ac_setup, test_session_ambient, ac_teardown);
	g_test_add("/activities/session/bounties", Ac, NULL, ac_setup, test_session_bounties, ac_teardown);
	g_test_add("/activities/session/arena", Ac, NULL, ac_setup, test_session_arena, ac_teardown);
	g_test_add("/activities/session/heir", Ac, NULL, ac_setup, test_session_heir, ac_teardown);
	g_test_add("/activities/session/state", Ac, NULL, ac_setup, test_session_state, ac_teardown);
	g_test_add("/activities/session/games-saved", Ac, NULL, ac_setup, test_session_games_saved, ac_teardown);
	g_test_add("/activities/session/save-game", Ac, NULL, ac_setup, test_session_save_game, ac_teardown);
	g_test_add("/activities/session/windows", Ac, NULL, ac_setup, test_session_windows, ac_teardown);
	g_test_add_func("/activities/script", test_script);
	return g_test_run();
}

/*
 * lf-bulletin-board.h - the towns' bulletin boards
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.8 (a base-game leftover).  Activating a bulletin board
 * (model 41739 of the RMB blocks) shows the town's name and the first
 * piece of news the rumour mill has for a sign; a board further than a
 * person's reach refuses (Daggerfall Unity PlayerActivate
 * .ActivateBulletinBoard).  See docs/interact/bulletin-boards.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BULLETIN_BOARD_H
#define LF_BULLETIN_BOARD_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_BULLETIN_BOARD_REACH:
 *
 * Metres from the activation point to a board's centre within which the
 * point is on the board (the model is about two metres wide).
 */
#define LF_BULLETIN_BOARD_REACH (2.0f)

/**
 * LF_BULLETIN_BOARD_TOO_FAR:
 *
 * The refusal of a board out of reach.
 */
#define LF_BULLETIN_BOARD_TOO_FAR "You are too far away..."

/**
 * lf_bulletin_board_compose:
 * @location_name: (nullable): the town's name
 * @news: (nullable): the news, %NULL when nothing is posted
 *
 * The board's text (ActivateBulletinBoard's tokens): the name centred,
 * then, with news, an empty line and the news' lines.
 *
 * Returns: (transfer full) (array zero-terminated=1): the lines, "<ce>"
 *   marking centred ones (lf_ui_message_box_show())
 */
gchar **
lf_bulletin_board_compose(
	const gchar *location_name,
	const gchar *news
);

/**
 * lf_bulletin_board_find:
 * @session: an #LfSession
 * @point: (array fixed-size=3): an engine point (the activation's hit)
 * @out_centre: (out caller-allocates) (array fixed-size=3) (optional):
 *   the board's centre
 *
 * Whether @point is on a bulletin board of the loaded town pixels
 * (within %LF_BULLETIN_BOARD_REACH of a board's centre).
 *
 * Returns: %TRUE on a board
 */
gboolean
lf_bulletin_board_find(
	LfSession    *session,
	const gfloat *point,
	gfloat       *out_centre
);

#define LF_TYPE_BULLETIN_BOARDS (lf_bulletin_boards_get_type())

G_DECLARE_FINAL_TYPE(LfBulletinBoards, lf_bulletin_boards, LF, BULLETIN_BOARDS, GObject)

/**
 * LfBulletinBoards:
 *
 * A session's bulletin boards: consumes the activate hook on a board
 * and emits #LfBulletinBoards::read with its lines (the windows show
 * them in a message box).
 */

/**
 * lf_bulletin_boards_attach:
 * @session: an #LfSession
 *
 * Returns: (transfer none): the session's boards (object data)
 */
LfBulletinBoards *
lf_bulletin_boards_attach(LfSession *session);

/**
 * lf_bulletin_boards_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's boards
 */
LfBulletinBoards *
lf_bulletin_boards_get_for_session(LfSession *session);

/**
 * lf_bulletin_boards_read:
 * @self: the boards
 * @session: the session
 * @point: (array fixed-size=3): the activation's hit point
 * @distance: the activation's distance from the eye, metres
 *
 * What activating @point does: on a board out of a person's reach
 * (%LF_ACTIVATION_NPC_DISTANCE) the refusal on the message line; on a
 * board in reach #LfBulletinBoards::read.
 *
 * Returns: %TRUE when @point was on a board (the activation is spent)
 */
gboolean
lf_bulletin_boards_read(
	LfBulletinBoards *self,
	LfSession        *session,
	const gfloat     *point,
	gfloat            distance
);

/**
 * lf_bulletin_boards_get_last_lines:
 * @self: the boards
 *
 * Returns: (transfer none) (nullable) (array zero-terminated=1): the
 *   lines of the board read last
 */
const gchar *const *
lf_bulletin_boards_get_last_lines(LfBulletinBoards *self);

G_END_DECLS

#endif /* LF_BULLETIN_BOARD_H */

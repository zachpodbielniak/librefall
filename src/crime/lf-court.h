/*
 * lf-court.h - sentencing: fines, prison, banishment
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.6 (m6-crime), porting Daggerfall
 * Unity's DaggerfallCourtWindow (the plea, the bribe and the debate with
 * their skill checks, the fine and prison terms by crime and legal
 * reputation, banishment, serving the sentence; MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop).  See docs/crime/court.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_COURT_H
#define LF_COURT_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

#define LF_TYPE_SENTENCE (lf_sentence_get_type())

/**
 * LfSentence:
 * @crime: the crime judged
 * @region: the region of the court
 * @punishment: the punishment
 * @fine: gold to pay (%LF_PUNISHMENT_FINE)
 * @days: days in prison (%LF_PUNISHMENT_PRISON)
 *
 * A court's verdict.  Plain value type.
 */
typedef struct {
	LfCrime       crime;
	gint          region;
	LfPunishment  punishment;
	gint          fine;
	gint          days;
} LfSentence;

GType
lf_sentence_get_type(void) G_GNUC_CONST;

/**
 * lf_sentence_copy:
 * @sentence: a sentence
 *
 * Returns: (transfer full): a copy
 */
LfSentence *
lf_sentence_copy(const LfSentence *sentence);

/**
 * lf_sentence_free:
 * @sentence: (nullable): a sentence
 */
void
lf_sentence_free(LfSentence *sentence);

/**
 * lf_court_sentence:
 * @session: the session (the crime system, the player, the random source)
 * @plea: the plea
 * @out: (out caller-allocates): the verdict
 * @error: return location for a #GError
 *
 * Judges the crime the guards arrested the player for.
 *
 * Returns: %TRUE with a verdict; %LF_ERROR_NOT_ALLOWED without a crime
 */
gboolean
lf_court_sentence(
	LfSession    *session,
	LfCourtPlea   plea,
	LfSentence   *out,
	GError      **error
);

/**
 * lf_court_apply:
 * @session: the session
 * @sentence: a verdict of lf_court_sentence()
 * @error: return location for a #GError
 *
 * Serves the sentence: pays the fine (prison when the player cannot),
 * passes the prison days (the clock, the player's health), banishes
 * (the player is moved out of the region) or ends the game; clears the
 * crime and emits %LF_HOOK_SENTENCED (fields "crime", "punishment",
 * "fine", "days", "region").
 *
 * Returns: %TRUE on success
 */
gboolean
lf_court_apply(
	LfSession         *session,
	const LfSentence  *sentence,
	GError           **error
);

G_END_DECLS

#endif /* LF_COURT_H */

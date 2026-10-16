/*
 * lf-court.c - sentencing: fines, prison, banishment
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the boxed verdict is real, judging and
 * serving are stubs ("M6 contract stub: U6.6 implements it").  U6.6
 * ports Daggerfall Unity's DaggerfallCourtWindow rules here (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

G_DEFINE_BOXED_TYPE(LfSentence, lf_sentence, lf_sentence_copy, lf_sentence_free)

LfSentence *
lf_sentence_copy(const LfSentence *sentence)
{
	g_return_val_if_fail(sentence != NULL, NULL);

	return (LfSentence *)g_memdup2(sentence, sizeof(LfSentence));
}

void
lf_sentence_free(LfSentence *sentence)
{
	g_free(sentence);
}

/* M6 contract stub: U6.6 implements it */
gboolean
lf_court_sentence(
	LfSession    *session,
	LfCourtPlea   plea,
	LfSentence   *out,
	GError      **error
){
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)session;
	(void)plea;
	(void)out;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_court_sentence: not implemented yet (U6.6)");
	return FALSE;
}

/* M6 contract stub: U6.6 implements it */
gboolean
lf_court_apply(
	LfSession         *session,
	const LfSentence  *sentence,
	GError           **error
){
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)session;
	(void)sentence;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_court_apply: not implemented yet (U6.6)");
	return FALSE;
}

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
 * @fine: gold to pay: the fine (%LF_PUNISHMENT_FINE, also with
 *   %LF_PUNISHMENT_PRISON when the court gave both), or the bribe of an
 *   acquittal bought with %LF_COURT_PLEA_NOT_GUILTY_BRIBE
 * @days: days in prison (%LF_PUNISHMENT_PRISON)
 * @rescued_by: the guild that got the player out before the plea
 *   (%LF_GUILD_KIND_THIEVES_GUILD, %LF_GUILD_KIND_DARK_BROTHERHOOD;
 *   %LF_PUNISHMENT_NONE), %LF_GUILD_KIND_NONE otherwise
 *
 * A court's verdict.  Plain value type.
 */
typedef struct {
	LfCrime       crime;
	gint          region;
	LfPunishment  punishment;
	gint          fine;
	gint          days;
	LfGuildKind   rescued_by;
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
 * Judges the crime the guards arrested the player for, as Daggerfall
 * Unity's DaggerfallCourtWindow: a Thieves Guild member charged with a
 * thief's crime or a Dark Brotherhood member charged with assault or
 * murder may be rescued by the guild (rank against a 0 .. 19 roll);
 * otherwise a bad legal reputation may make the charge severe
 * (banishment; two rolls against -reputation and -reputation / 2,
 * capped at 75), and the penalty (lf_crime_get_penalty()) is split
 * unit by unit into 40 gold of fine or 3 days of prison, a fine the
 * player cannot pay becoming prison days.  Pleading guilty halves the
 * fine and the days; pleading not guilty rolls lf_crime_court_chance()
 * with Etiquette (debate) or Mercantile and a bribe of half the penalty's
 * gold (bribe; a player who cannot pay it is at the 5% minimum): free,
 * or found guilty with the fine doubled (the legal reputation plus a
 * d100 under 25), halved (over 75) or kept, and the full prison days.
 * Every roll draws from the session's random source.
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
 * Serves the sentence (DaggerfallCourtWindow's states and
 * ReleaseFromPrison): pays the fine or the bribe (prison days for the
 * gold the player lacks), passes the prison days on the clock, banishes
 * from the region (lf_crime_system_set_banished(); the guards of a
 * banished player's region come for them), or kills the player
 * (execution).  Every outcome but execution refills the player's
 * vitals, gives back the legal reputation of serving the sentence (half
 * the crime's loss less one, as PlayerEntity.RaiseReputationForDoingSentence),
 * puts the player at a random start marker of the town (the map pixel
 * entered again) and lets four more hours pass.  Then the pursuit and
 * the arrest end, the city watch leaves and %LF_HOOK_SENTENCED fires
 * (fields "crime", "punishment", "fine", "days", "region").
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA for a sentence of
 *   an unknown crime or punishment
 */
gboolean
lf_court_apply(
	LfSession         *session,
	const LfSentence  *sentence,
	GError           **error
);

G_END_DECLS

#endif /* LF_COURT_H */

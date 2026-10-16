/*
 * lf-rumor-mill.h - the rumours townsfolk tell when asked for news
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.4 (m6-talk), porting Daggerfall
 * Unity's TalkManager rumour handling (the rumour mill, quest rumours,
 * GetNewsOrRumors, the region and faction filters of RUMOR.DAT records;
 * MIT License, Copyright (C) 2009-2023 Daggerfall Workshop).  See
 * docs/talk/rumors.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_RUMOR_MILL_H
#define LF_RUMOR_MILL_H

#include <glib-object.h>

#include "lf-types.h"
#include "formats/lf-rumor-file.h"
#include "rules/lf-random.h"

G_BEGIN_DECLS

/**
 * LF_RUMOR_MILL_STATE_VERSION:
 *
 * Version of lf_rumor_mill_save_state()'s layout.
 */
#define LF_RUMOR_MILL_STATE_VERSION (1u)

#define LF_TYPE_RUMOR_MILL (lf_rumor_mill_get_type())

G_DECLARE_FINAL_TYPE(LfRumorMill, lf_rumor_mill, LF, RUMOR_MILL, GObject)

/**
 * LfRumorMill:
 *
 * The rumours of a game: general rumours (TEXT.RSC's news records and
 * the RUMOR.DAT records an imported classic save or a quest adds, with
 * their region, faction and expiry) and the rumours running quests
 * publish ("rumor mill" messages, removed when the quest ends).  "Any
 * news?" picks one with `quests.rumor-weight` percent for a quest
 * rumour.  Saved with the talk manager.
 */

/**
 * lf_rumor_mill_new:
 *
 * Returns: (transfer full): an empty mill
 */
LfRumorMill *
lf_rumor_mill_new(void);

/**
 * lf_rumor_mill_add_records:
 * @self: an #LfRumorMill
 * @rumors: a RUMOR.DAT (an imported save's)
 *
 * Daggerfall Unity's ImportClassicRumor: the spoken general rumours;
 * quest rumours, signs' messages and post-quest greetings are skipped.
 *
 * Returns: the number of records taken
 */
guint
lf_rumor_mill_add_records(
	LfRumorMill *self,
	LfRumorFile *rumors
);

/**
 * lf_rumor_mill_add_quest_rumor:
 * @self: an #LfRumorMill
 * @uid: the quest run
 * @lines: (array zero-terminated=1): the rumour's text, macros expanded
 */
void
lf_rumor_mill_add_quest_rumor(
	LfRumorMill        *self,
	guint64             uid,
	const gchar *const *lines
);

/**
 * lf_rumor_mill_remove_quest:
 * @self: an #LfRumorMill
 * @uid: a quest run
 *
 * Returns: the number of rumours removed
 */
guint
lf_rumor_mill_remove_quest(
	LfRumorMill *self,
	guint64      uid
);

/**
 * lf_rumor_mill_get_count:
 * @self: an #LfRumorMill
 *
 * Returns: the number of rumours (general and quest)
 */
guint
lf_rumor_mill_get_count(LfRumorMill *self);

/**
 * lf_rumor_mill_pick:
 * @self: an #LfRumorMill
 * @random: the random source
 * @region: the region asked in, -1 for any
 * @quest_weight: the weight of each quest rumour (1 .. 100) against 1
 *   for each general one
 *
 * Signs' messages and rumours of other regions are never told.  A
 * general rumour comes as written (the talk manager expands its faction
 * macros), a quest rumour as the quest expanded it (one of its variants
 * at random).
 *
 * Returns: (transfer full) (nullable): a rumour's text, %NULL when the
 *   mill has nothing for @region
 */
gchar *
lf_rumor_mill_pick(
	LfRumorMill *self,
	LfRandom    *random,
	gint         region,
	gint         quest_weight
);

/* --- U6.4 additions --- */

/**
 * lf_rumor_mill_add_rumor:
 * @self: an #LfRumorMill
 * @faction1: the first faction of the news (%fx1), 0 none
 * @faction2: the second faction (%fx2), 0 none
 * @region: the region it is told in, -1 everywhere
 * @type: the classic rumour type (100: general news)
 * @flags: 1 for a sign's message (not told), 8 for a spoken rumour
 * @time_limit: when it is forgotten, classic minutes
 *   (lf_world_time_to_classic()), 0 never
 * @text_id: the TEXT.RSC record it came from, 0 none
 * @text: the text as written (macros expanded when told)
 *
 * Daggerfall Unity's AddNonQuestRumor: a general rumour, the faction
 * news FACTION.TXT's politics and the game's events make.
 */
void
lf_rumor_mill_add_rumor(
	LfRumorMill *self,
	gint         faction1,
	gint         faction2,
	gint         region,
	gint         type,
	gint         flags,
	guint32      time_limit,
	gint         text_id,
	const gchar *text
);

/**
 * lf_rumor_mill_expire:
 * @self: an #LfRumorMill
 * @now: the game time, classic minutes
 *
 * Daggerfall Unity's RefreshRumorMill: general rumours past their time
 * limit are forgotten.
 *
 * Returns: the number forgotten
 */
guint
lf_rumor_mill_expire(
	LfRumorMill *self,
	guint32      now
);

/**
 * lf_rumor_mill_clear:
 * @self: an #LfRumorMill
 *
 * No rumours (a new game).
 */
void
lf_rumor_mill_clear(LfRumorMill *self);

/**
 * lf_rumor_mill_save_state:
 * @self: an #LfRumorMill
 *
 * `a{sv}` with "version" (u, %LF_RUMOR_MILL_STATE_VERSION) and the
 * rumours (layout in docs/talk/rumors.org).
 *
 * Returns: (transfer full): the state (not floating)
 */
GVariant *
lf_rumor_mill_save_state(LfRumorMill *self);

/**
 * lf_rumor_mill_restore_state:
 * @self: an #LfRumorMill
 * @state: a state from lf_rumor_mill_save_state()
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success
 */
gboolean
lf_rumor_mill_restore_state(
	LfRumorMill  *self,
	GVariant     *state,
	GError      **error
);

G_END_DECLS

#endif /* LF_RUMOR_MILL_H */

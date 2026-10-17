/*
 * lf-ui-guidance-private.h - what the other windows ask of the guidance UI
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not scanned.  M8 unit U8.2: the quest prompt
 * routing (lf-ui-windows.c) hands dismissed questions over to be asked
 * again, the quest journal opens the travel map on an entry's place.
 */

#ifndef LF_UI_GUIDANCE_PRIVATE_H
#define LF_UI_GUIDANCE_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_ui_guidance_prompt_dismissed:
 * A quest question (@prompt of the session's machine) was closed
 * without an answer: with quests.prompts-ask-again it is shown again
 * after LF_UI_GUIDANCE_PROMPT_DELAY seconds with no window open, while
 * the machine still waits for it.
 */
G_GNUC_INTERNAL void
lf_ui_guidance_prompt_dismissed(
	LfUiManager         *ui,
	guint                prompt,
	const gchar * const *lines
);

/*
 * lf_ui_guidance_show_quest_place:
 * Opens the travel map on the place of a quest run (its first
 * objective's site, else a bound place; Daggerfall Unity's
 * HandleQuestClicks).  FALSE when the run names none or the map
 * refuses (the refusal goes to the HUD).
 */
G_GNUC_INTERNAL gboolean
lf_ui_guidance_show_quest_place(
	LfUiManager *ui,
	guint64      uid
);

G_END_DECLS

#endif /* LF_UI_GUIDANCE_PRIVATE_H */

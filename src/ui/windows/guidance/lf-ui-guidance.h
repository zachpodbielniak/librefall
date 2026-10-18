/*
 * lf-ui-guidance.h - the quest guidance on the HUD and its windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.2.  The presentation of #LfQuestGuidance: the quest log
 * window (lf-ui-quest-log-window.h), the HUD's quest tracker, the
 * herald's announcements, the waypoint's label and screen-edge arrow
 * (the 3D beacon itself is drawn by the game window), the compass mark,
 * dismissed quest questions asked again, and the journal's entries that
 * open the travel map on their place.  See docs/quests/quest-log.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_GUIDANCE_H
#define LF_UI_GUIDANCE_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_GUIDANCE_HUD_NAME:
 *
 * The HUD frame tree of the guidance (stratum low, no clicks): its parts
 * are "HudQuestTracker" (with "HudQuestTrackerBack" and the lines
 * "HudQuestTrackerLine0" ..), "HudQuestHerald", "HudQuestBeaconLabel",
 * "HudQuestBeaconArrow" and, on the compass, "HudCompassQuestMark".
 */
#define LF_UI_GUIDANCE_HUD_NAME "HudGuidance"

/**
 * LF_UI_GUIDANCE_TRACKER_LINES:
 *
 * Lines of the HUD tracker.
 */
#define LF_UI_GUIDANCE_TRACKER_LINES (12)

/**
 * LF_UI_GUIDANCE_HERALD_SECONDS:
 *
 * How long one announcement shows (it fades over the last half second).
 */
#define LF_UI_GUIDANCE_HERALD_SECONDS (3.0)

/**
 * LF_UI_GUIDANCE_PROMPT_DELAY:
 *
 * Seconds after which a dismissed quest question is asked again
 * (`quests.prompts-ask-again`).
 */
#define LF_UI_GUIDANCE_PROMPT_DELAY (3.0)

/**
 * lf_ui_guidance_install:
 * @ui: the UI manager
 * @session: the session (its #LfQuestGuidance)
 * @error: return location for a #GError
 *
 * Builds the quest log window and %LF_UI_GUIDANCE_HUD_NAME, and follows
 * the guidance's herald.  lf_ui_windows_install() calls it.
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED when installed already
 */
gboolean
lf_ui_guidance_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_guidance_handle_action:
 * @ui: the UI manager
 * @action: an input action
 *
 * `quest-log` toggles the quest log (closing other windows first);
 * `pause` while the log's search is typed ends the typing.
 *
 * Returns: %TRUE when the action was taken
 */
gboolean
lf_ui_guidance_handle_action(
	LfUiManager *ui,
	const gchar *action
);

/**
 * lf_ui_guidance_set_view:
 * @ui: the UI manager
 * @eye: (array fixed-size=3): the camera's position
 * @target: (array fixed-size=3): the point it looks at
 * @fovy: the vertical field of view, degrees
 *
 * The 3D view the waypoint's label is placed for (the game window sets
 * it every frame; tests set their own).  The up vector is +Y.
 */
void
lf_ui_guidance_set_view(
	LfUiManager  *ui,
	const gfloat *eye,
	const gfloat *target,
	gfloat        fovy
);

/**
 * lf_ui_guidance_update:
 * @ui: the UI manager
 * @delta: seconds since the last update
 *
 * What the HUD frame's OnUpdate does: the tracker's lines (refreshed a
 * few times a second), the herald's queue, the beacon's label and
 * arrow, the compass mark, the questions to ask again.
 *
 * Returns: %TRUE when the guidance is installed
 */
gboolean
lf_ui_guidance_update(
	LfUiManager *ui,
	gdouble      delta
);

/**
 * lf_ui_guidance_get_tracker_text:
 * @ui: the UI manager
 *
 * Returns: (transfer full) (nullable): the tracker's shown lines joined
 *   by newlines, %NULL while it is hidden
 */
gchar *
lf_ui_guidance_get_tracker_text(LfUiManager *ui);

/**
 * lf_ui_guidance_push_herald:
 * @ui: the UI manager
 * @text: an announcement
 *
 * Queues @text for the herald (with `ui.quest-herald`; the queue keeps
 * the latest four).  M13 (U13.4): the Oblivion gates' and the world
 * bosses' announcements come this way.
 */
void
lf_ui_guidance_push_herald(
	LfUiManager *ui,
	const gchar *text
);

/**
 * lf_ui_guidance_get_herald_text:
 * @ui: the UI manager
 *
 * Returns: (transfer none) (nullable): the announcement showing now
 */
const gchar *
lf_ui_guidance_get_herald_text(LfUiManager *ui);

/**
 * lf_ui_guidance_get_beacon_label:
 * @ui: the UI manager
 * @out_x: (out) (optional): the label's anchor, canvas units
 * @out_y: (out) (optional): the label's anchor, canvas units
 * @out_on_screen: (out) (optional): the waypoint is in view (else the
 *   arrow is at the edge)
 *
 * Returns: (transfer none) (nullable): the label's text while it shows
 */
const gchar *
lf_ui_guidance_get_beacon_label(
	LfUiManager *ui,
	gfloat      *out_x,
	gfloat      *out_y,
	gboolean    *out_on_screen
);

/**
 * lf_ui_guidance_get_compass_mark:
 * @ui: the UI manager
 * @out_lerp: (out) (optional): where on the compass box, 0 left .. 1
 *   right (lf_ui_hud_marker_lerp())
 *
 * Returns: %TRUE while the compass mark shows
 */
gboolean
lf_ui_guidance_get_compass_mark(
	LfUiManager *ui,
	gfloat      *out_lerp
);

/**
 * lf_ui_guidance_get_pending_asks:
 * @ui: the UI manager
 *
 * Returns: the dismissed quest questions waiting to be asked again
 */
guint
lf_ui_guidance_get_pending_asks(LfUiManager *ui);

G_END_DECLS

#endif /* LF_UI_GUIDANCE_H */

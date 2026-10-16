/*
 * lf-ui-hud.h - the classic HUD frame tree
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.7 (UI core + classic HUD).
 * Layout and behaviour follow Daggerfall Unity's HUDCompass, HUDVitals
 * and PopupText (MIT); see docs/ui/hud.org and docs/licenses.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_HUD_H
#define LF_UI_HUD_H

#include <glib-object.h>
#include "lf-types.h"
#include "formats/lf-text-rsc.h"
#include "session/lf-session.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LF_UI_HUD_MESSAGE_SECONDS:
 *
 * How long a HUD message stays on the message line.
 */
#define LF_UI_HUD_MESSAGE_SECONDS (4.0)

/**
 * LF_UI_HUD_MESSAGE_POP_SECONDS:
 *
 * How long the oldest message takes to scroll away once its time is
 * up; later messages each leave after this long (Daggerfall Unity's
 * PopupText popDelay).
 */
#define LF_UI_HUD_MESSAGE_POP_SECONDS (1.0)

/**
 * LF_UI_HUD_MESSAGE_ROWS:
 *
 * Messages shown at once; with more queued the queue scrolls faster.
 */
#define LF_UI_HUD_MESSAGE_ROWS (7)

/**
 * LF_UI_HUD_COMPASS_NAME:
 *
 * Global name of the compass frame (`HudCompassStrip` and
 * `HudCompassBox` are its textures).
 */
#define LF_UI_HUD_COMPASS_NAME "HudCompass"

/**
 * LF_UI_HUD_VITALS_NAME:
 *
 * Global name of the vitals frame (`HudHealthBar`, `HudFatigueBar` and
 * `HudMagickaBar` are its textures).
 */
#define LF_UI_HUD_VITALS_NAME "HudVitals"

/**
 * LF_UI_HUD_MESSAGES_NAME:
 *
 * Global name of the message frame (`HudMessageRow1` ..
 * `HudMessageRow8` are its font strings).
 */
#define LF_UI_HUD_MESSAGES_NAME "HudMessages"

/**
 * LF_UI_HUD_CROSSHAIR_NAME:
 *
 * Global name of the crosshair frame.
 */
#define LF_UI_HUD_CROSSHAIR_NAME "HudCrosshair"

/**
 * lf_ui_hud_create:
 * @ui: the UI manager
 * @session: the session the HUD shows
 * @error: return location for a #GError
 *
 * Builds the built-in HUD as named frames under %LF_UI_HUD_NAME:
 * `HudCompass` (heading, from the session's look yaw), `HudVitals`
 * (health, fatigue, magicka bars; full until entities exist in M3),
 * `HudMessages` (the message line fed by #LfSession::message, one
 * message every %LF_UI_HUD_MESSAGE_SECONDS) and `HudCrosshair`
 * (`ui.crosshair`).  Addons can hide or replace any of them by name.
 * The frames register for UI events (docs/ui/events.org) and update from
 * the session in their OnUpdate scripts.
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED when the HUD exists
 */
gboolean
lf_ui_hud_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
);

/**
 * lf_ui_hud_add_message:
 * @ui: the UI manager holding the HUD
 * @text: a message
 *
 * Queues a message on `HudMessages` (what #LfSession::message does) and
 * fires the `PLAYER_MESSAGE` UI event with "text".
 *
 * Returns: %FALSE when there is no HUD
 */
gboolean
lf_ui_hud_add_message(
	LfUiManager *ui,
	const gchar *text
);

/**
 * lf_ui_hud_add_message_for:
 * @ui: the UI manager holding the HUD
 * @text: a message
 * @seconds: how long it stays before it scrolls away; 0 or less for
 *   %LF_UI_HUD_MESSAGE_SECONDS
 *
 * lf_ui_hud_add_message() with the message's own time (Daggerfall
 * Unity's `PopupText.AddText(text, delay)`).  #LfSession::message
 * comes here with lf_session_get_message_seconds().
 *
 * Returns: %FALSE when there is no HUD
 */
gboolean
lf_ui_hud_add_message_for(
	LfUiManager *ui,
	const gchar *text,
	gdouble      seconds
);

/**
 * lf_ui_hud_get_message_count:
 * @ui: the UI manager holding the HUD
 *
 * Returns: messages queued (shown or waiting), 0 without a HUD
 */
guint
lf_ui_hud_get_message_count(LfUiManager *ui);

/**
 * lf_ui_hud_format_text_tokens:
 * @tokens: (element-type LfTextToken): a TEXT.RSC record's tokens
 *   (lf_text_rsc_get_tokens())
 * @session: (nullable): the session macros read (player name)
 *
 * The HUD lines of a record, as Daggerfall Unity's
 * `TextFile.GetTokenLines`: every text token of the first subrecord is
 * one line.  Macros are expanded by the session's #LfMacros (`%pcn`
 * the player's name, `%cn` the town, `%tim` the time, ...; see
 * lf_macros_expand()); unknown macros stay as they are, and without a
 * session nothing is expanded.
 *
 * Returns: (transfer full) (array zero-terminated=1): the lines
 */
gchar **
lf_ui_hud_format_text_tokens(
	GPtrArray *tokens,
	LfSession *session
);

/**
 * lf_ui_hud_add_text_record:
 * @ui: the UI manager holding the HUD
 * @text: (nullable): the message database, %NULL for the session's
 *   ARENA2 TEXT.RSC (loaded once)
 * @id: a TEXT.RSC record id
 * @error: return location for a #GError
 *
 * Queues every line of a TEXT.RSC record (see
 * lf_ui_hud_format_text_tokens()).
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED without a HUD,
 *   %LF_ERROR_NOT_FOUND for an unknown record or a session without
 *   TEXT.RSC
 */
gboolean
lf_ui_hud_add_text_record(
	LfUiManager  *ui,
	LfTextRsc    *text,
	guint         id,
	GError      **error
);

/**
 * lf_ui_hud_set_vitals:
 * @ui: the UI manager holding the HUD
 * @health: health fraction 0..1
 * @fatigue: fatigue fraction 0..1
 * @magicka: magicka fraction 0..1
 *
 * Sets the bars of `HudVitals` (M3 entities call this every frame).
 *
 * Returns: %FALSE when there is no HUD
 */
gboolean
lf_ui_hud_set_vitals(
	LfUiManager *ui,
	gfloat       health,
	gfloat       fatigue,
	gfloat       magicka
);

/**
 * lf_ui_hud_heading_from_yaw:
 * @yaw: a look yaw in degrees (#LfCameraRig convention: 0 looks along
 *   +Z, which is south)
 *
 * Returns: the compass heading in degrees clockwise from north, in
 *   [0, 360)
 */
gfloat
lf_ui_hud_heading_from_yaw(gfloat yaw);

/**
 * lf_ui_hud_marker_lerp:
 * @yaw: the player's look yaw in degrees (#LfCameraRig convention)
 * @bearing_yaw: the yaw that would look at the target from the player
 *
 * Where a detect spell's marker sits over the compass box (Daggerfall
 * Unity HUDCompass.DrawMarker, M5): the middle straight ahead, a quarter
 * turn to either side at the edges, further targets stay on the edge.
 * The HUD draws the markers (HudCompassMarker0 .. 15) for what the
 * player's Detect-Enemy, Detect-Magic and Detect-Treasure effects found.
 *
 * Returns: 0 (left edge) .. 1 (right edge)
 */
gfloat
lf_ui_hud_marker_lerp(
	gfloat yaw,
	gfloat bearing_yaw
);

G_END_DECLS

#endif /* LF_UI_HUD_H */

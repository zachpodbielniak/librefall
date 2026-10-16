/*
 * lf-ui-active-effects.c - the HUD's active spell icons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0): the frame is real (empty, top left, under HudFrame
 * when it exists); the icons are a stub ("M5 contract stub: U5.4
 * implements it").
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

/* M5 contract stub: U5.4 implements it (an empty frame) */
LfUiFrame *
lf_ui_active_effects_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	LfUiFrame *parent;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_ACTIVE_EFFECTS_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_ACTIVE_EFFECTS_NAME);
		return NULL;
	}
	parent = lf_ui_manager_get_frame(ui, LF_UI_HUD_NAME);
	frame = lf_ui_manager_create_frame(ui, "Frame", LF_UI_ACTIVE_EFFECTS_NAME, parent, NULL,
	                                   error);
	if (frame == NULL)
		return NULL;
	if (parent == NULL)
		lf_ui_frame_set_strata(frame, LF_UI_STRATA_LOW);
	lf_ui_frame_set_point(frame, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 0.0f, 0.0f);
	lf_ui_frame_set_size(frame, 320.0f, 32.0f);
	return frame;
}

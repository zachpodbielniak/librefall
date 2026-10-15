/*
 * lf-ui-private.h - internals shared by the UI frame model files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The manager owns every frame;
 * these helpers let it attach, lay out and detach frames, and let the
 * frames reach the manager's event table and hover state without
 * exposing either in the public API.
 */

#ifndef LF_UI_PRIVATE_H
#define LF_UI_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* number of LfUiScript slots */
#define LF_UI_SCRIPT_COUNT ((guint)LF_UI_SCRIPT_ON_VALUE_CHANGED + 1)

/* number of LfUiPoint values (one anchor per point at most) */
#define LF_UI_POINT_COUNT ((guint)LF_UI_POINT_BOTTOM_RIGHT + 1)

/* --- frame side (lf-ui-frame.c) --- */

/* binds a freshly constructed frame to its manager; called once by
 * lf_ui_manager_create_frame() before the frame is parented */
G_GNUC_INTERNAL void
lf_ui_frame_attach(
	LfUiFrame   *self,
	LfUiManager *manager,
	const gchar *name,
	const gchar *type_name,
	const gchar *owner,
	guint64      serial
);

/* releases scripts and event registrations, unlinks parent and
 * children and forgets the manager; the object itself stays alive
 * until its last reference goes */
G_GNUC_INTERNAL void
lf_ui_frame_detach(LfUiFrame *self);

/* TRUE once lf_ui_frame_detach() ran */
G_GNUC_INTERNAL gboolean
lf_ui_frame_is_destroyed(LfUiFrame *self);

/* creation order; ties in draw order are broken by it */
G_GNUC_INTERNAL guint64
lf_ui_frame_get_serial(LfUiFrame *self);

/* appends @child to @self's children without any checks (creation) */
G_GNUC_INTERNAL void
lf_ui_frame_link_child(
	LfUiFrame *self,
	LfUiFrame *child
);

/* scale and alpha multiplied down from the root */
G_GNUC_INTERNAL gfloat
lf_ui_frame_get_effective_scale(LfUiFrame *self);

G_GNUC_INTERNAL gfloat
lf_ui_frame_get_effective_alpha(LfUiFrame *self);

/* layout pass: forget the previous result */
G_GNUC_INTERNAL void
lf_ui_frame_invalidate_layout(LfUiFrame *self);

/* layout pass: the root covers the canvas */
G_GNUC_INTERNAL void
lf_ui_frame_set_root_rect(
	LfUiFrame      *self,
	const LfUiRect *rect
);

/* layout pass: resolves anchors (recursively through the frames
 * anchored to); FALSE when unresolvable */
G_GNUC_INTERNAL gboolean
lf_ui_frame_resolve(LfUiFrame *self);

/* removes every anchor of @self that points at @target */
G_GNUC_INTERNAL void
lf_ui_frame_drop_anchors_to(
	LfUiFrame *self,
	LfUiFrame *target
);

/* --- manager side (lf-ui-manager.c) --- */

/* event table maintenance for lf_ui_frame_(un)register_event() */
G_GNUC_INTERNAL void
lf_ui_manager_track_event(
	LfUiManager *self,
	LfUiFrame   *frame,
	const gchar *event,
	gboolean     registered
);

/* the frame under the pointer (button highlight), or NULL */
G_GNUC_INTERNAL LfUiFrame *
lf_ui_manager_get_hover(LfUiManager *self);

/* a field bag for script arguments (an LF_HOOK_UI_EVENT event) */
G_GNUC_INTERNAL LfHookEvent *
lf_ui_args_new(void);

/* copies every field of @from into @to (strings, numbers, booleans,
 * objects); the subject is not copied */
G_GNUC_INTERNAL void
lf_ui_args_copy_fields(
	LfHookEvent *to,
	LfHookEvent *from
);

/* --- widgets --- */

/* the text size of a font string through the manager's skin; FALSE
 * without a skin, text or font */
G_GNUC_INTERNAL gboolean
lf_ui_font_string_measure(
	LfUiFontString *self,
	gfloat         *width,
	gfloat         *height
);

/* a pointer click at virtual coordinates (OnClick fields x, y) */
G_GNUC_INTERNAL gboolean
lf_ui_button_click_at(
	LfUiButton *self,
	gint        button,
	gdouble     x,
	gdouble     y
);

/* pressed state while a pointer button is held on the button */
G_GNUC_INTERNAL void
lf_ui_button_set_pressed(
	LfUiButton *self,
	gboolean    pressed
);

/* --- skins (lf-ui-skin-classic.c) --- */

/* the modern skin draws art through an embedded classic skin: it sets
 * the (fractional) scale of a pass itself instead of calling
 * lf_ui_skin_begin(), and wants bilinear filtering */
G_GNUC_INTERNAL void
lf_ui_skin_classic_begin_pass(
	LfUiSkinClassic *self,
	gfloat           scale
);

G_GNUC_INTERNAL gfloat
lf_ui_skin_classic_get_pass_scale(LfUiSkinClassic *self);

/* bilinear (TRUE) or point (FALSE, default) filtering of art; changing
 * it drops the uploaded textures */
G_GNUC_INTERNAL void
lf_ui_skin_classic_set_smooth(
	LfUiSkinClassic *self,
	gboolean         smooth
);

G_GNUC_INTERNAL gboolean
lf_ui_skin_classic_get_smooth(LfUiSkinClassic *self);

G_END_DECLS

#endif /* LF_UI_PRIVATE_H */

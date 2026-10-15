/*
 * lf-ui-frame.c - the frame of the WoW-style UI frame model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract stub (U2.0).  U2.7 implements the frame tree, anchors,
 * scripts and events.  Frames can only be created by LfUiManager, whose
 * creation is itself a stub, so these bodies are never reached before
 * U2.7; they keep the contract compiling with sensible defaults.
 */

#include "librefall.h"

G_DEFINE_TYPE(LfUiFrame, lf_ui_frame, G_TYPE_OBJECT)

/* default hit test: nothing is hit before layout exists (U2.7) */
static gboolean
lf_ui_frame_real_hit_test(
	LfUiFrame *self,
	gfloat     x,
	gfloat     y
){
	(void)self;
	(void)x;
	(void)y;
	return FALSE;
}

static void
lf_ui_frame_class_init(LfUiFrameClass *klass)
{
	klass->draw = NULL;
	klass->hit_test = lf_ui_frame_real_hit_test;
}

static void
lf_ui_frame_init(LfUiFrame *self)
{
	(void)self;
}

const gchar *
lf_ui_frame_get_name(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), NULL);

	return NULL;
}

const gchar *
lf_ui_frame_get_type_name(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), NULL);

	return "Frame";
}

const gchar *
lf_ui_frame_get_owner(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), NULL);

	return NULL;
}

LfUiManager *
lf_ui_frame_get_manager(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), NULL);

	return NULL;
}

LfUiFrame *
lf_ui_frame_get_parent(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), NULL);

	return NULL;
}

void
lf_ui_frame_set_parent(
	LfUiFrame *self,
	LfUiFrame *parent
){
	g_return_if_fail(LF_IS_UI_FRAME(self));
	g_return_if_fail(parent == NULL || LF_IS_UI_FRAME(parent));
}

guint
lf_ui_frame_get_child_count(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), 0);

	return 0;
}

LfUiFrame *
lf_ui_frame_get_child(
	LfUiFrame *self,
	guint      index
){
	g_return_val_if_fail(LF_IS_UI_FRAME(self), NULL);

	(void)index;
	return NULL;
}

LfUiStrata
lf_ui_frame_get_strata(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), LF_UI_STRATA_MEDIUM);

	return LF_UI_STRATA_MEDIUM;
}

void
lf_ui_frame_set_strata(
	LfUiFrame  *self,
	LfUiStrata  strata
){
	g_return_if_fail(LF_IS_UI_FRAME(self));

	(void)strata;
}

gint
lf_ui_frame_get_level(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), 0);

	return 0;
}

void
lf_ui_frame_set_level(
	LfUiFrame *self,
	gint       level
){
	g_return_if_fail(LF_IS_UI_FRAME(self));

	(void)level;
}

void
lf_ui_frame_set_point(
	LfUiFrame *self,
	LfUiPoint  point,
	LfUiFrame *relative_to,
	LfUiPoint  relative_point,
	gfloat     x,
	gfloat     y
){
	g_return_if_fail(LF_IS_UI_FRAME(self));
	g_return_if_fail(relative_to == NULL || LF_IS_UI_FRAME(relative_to));

	(void)point;
	(void)relative_point;
	(void)x;
	(void)y;
}

void
lf_ui_frame_set_all_points(
	LfUiFrame *self,
	LfUiFrame *relative_to
){
	g_return_if_fail(LF_IS_UI_FRAME(self));
	g_return_if_fail(relative_to == NULL || LF_IS_UI_FRAME(relative_to));
}

void
lf_ui_frame_clear_all_points(LfUiFrame *self)
{
	g_return_if_fail(LF_IS_UI_FRAME(self));
}

guint
lf_ui_frame_get_point_count(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), 0);

	return 0;
}

gboolean
lf_ui_frame_get_point(
	LfUiFrame  *self,
	guint       index,
	LfUiPoint  *point,
	LfUiFrame **relative_to,
	LfUiPoint  *relative_point,
	gfloat     *x,
	gfloat     *y
){
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);

	(void)index;
	(void)point;
	(void)relative_to;
	(void)relative_point;
	(void)x;
	(void)y;
	return FALSE;
}

void
lf_ui_frame_set_size(
	LfUiFrame *self,
	gfloat     width,
	gfloat     height
){
	g_return_if_fail(LF_IS_UI_FRAME(self));

	(void)width;
	(void)height;
}

void
lf_ui_frame_get_size(
	LfUiFrame *self,
	gfloat    *width,
	gfloat    *height
){
	g_return_if_fail(LF_IS_UI_FRAME(self));

	if (width != NULL)
		*width = 0.0f;
	if (height != NULL)
		*height = 0.0f;
}

void
lf_ui_frame_set_scale(
	LfUiFrame *self,
	gfloat     scale
){
	g_return_if_fail(LF_IS_UI_FRAME(self));

	(void)scale;
}

gfloat
lf_ui_frame_get_scale(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), 1.0f);

	return 1.0f;
}

void
lf_ui_frame_set_alpha(
	LfUiFrame *self,
	gfloat     alpha
){
	g_return_if_fail(LF_IS_UI_FRAME(self));

	(void)alpha;
}

gfloat
lf_ui_frame_get_alpha(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), 1.0f);

	return 1.0f;
}

void
lf_ui_frame_show(LfUiFrame *self)
{
	g_return_if_fail(LF_IS_UI_FRAME(self));
}

void
lf_ui_frame_hide(LfUiFrame *self)
{
	g_return_if_fail(LF_IS_UI_FRAME(self));
}

gboolean
lf_ui_frame_is_shown(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);

	return TRUE;
}

gboolean
lf_ui_frame_is_visible(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);

	return FALSE;
}

void
lf_ui_frame_set_mouse_enabled(
	LfUiFrame *self,
	gboolean   enabled
){
	g_return_if_fail(LF_IS_UI_FRAME(self));

	(void)enabled;
}

gboolean
lf_ui_frame_get_mouse_enabled(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);

	return FALSE;
}

void
lf_ui_frame_set_keyboard_enabled(
	LfUiFrame *self,
	gboolean   enabled
){
	g_return_if_fail(LF_IS_UI_FRAME(self));

	(void)enabled;
}

gboolean
lf_ui_frame_get_keyboard_enabled(LfUiFrame *self)
{
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);

	return FALSE;
}

gboolean
lf_ui_frame_get_rect(
	LfUiFrame *self,
	LfUiRect  *out
){
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	out->x = 0.0f;
	out->y = 0.0f;
	out->width = 0.0f;
	out->height = 0.0f;
	return FALSE;
}

/* stub: the handler is released at once so callers never leak */
void
lf_ui_frame_set_script(
	LfUiFrame      *self,
	LfUiScript      slot,
	LfUiScriptFunc  func,
	gpointer        user_data,
	GDestroyNotify  destroy
){
	g_return_if_fail(LF_IS_UI_FRAME(self));

	(void)slot;
	(void)func;
	if (destroy != NULL)
		destroy(user_data);
}

gboolean
lf_ui_frame_has_script(
	LfUiFrame  *self,
	LfUiScript  slot
){
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);

	(void)slot;
	return FALSE;
}

gboolean
lf_ui_frame_run_script(
	LfUiFrame   *self,
	LfUiScript   slot,
	LfHookEvent *args
){
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);

	(void)slot;
	(void)args;
	return FALSE;
}

void
lf_ui_frame_register_event(
	LfUiFrame   *self,
	const gchar *event
){
	g_return_if_fail(LF_IS_UI_FRAME(self));
	g_return_if_fail(event != NULL);
}

gboolean
lf_ui_frame_unregister_event(
	LfUiFrame   *self,
	const gchar *event
){
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);
	g_return_val_if_fail(event != NULL, FALSE);

	return FALSE;
}

void
lf_ui_frame_unregister_all_events(LfUiFrame *self)
{
	g_return_if_fail(LF_IS_UI_FRAME(self));
}

gboolean
lf_ui_frame_is_event_registered(
	LfUiFrame   *self,
	const gchar *event
){
	g_return_val_if_fail(LF_IS_UI_FRAME(self), FALSE);
	g_return_val_if_fail(event != NULL, FALSE);

	return FALSE;
}

/*
 * lf-ui-manager.c - owner of the UI frame tree
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract stub (U2.0).  U2.7 implements creation, events, layout,
 * drawing and input routing.  The stub keeps its collaborators and the
 * skin; frame creation reports LF_ERROR_NOT_IMPLEMENTED.
 */

#include "librefall.h"

struct _LfUiManager {
	GObject    parent_instance;

	LfConfig  *config;  /* owned */
	LfHookBus *hooks;   /* owned */
	LfUiSkin  *skin;    /* owned, nullable */
};

G_DEFINE_FINAL_TYPE(LfUiManager, lf_ui_manager, G_TYPE_OBJECT)

static void
lf_ui_manager_dispose(GObject *object)
{
	LfUiManager *self;

	self = LF_UI_MANAGER(object);
	g_clear_object(&self->skin);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_ui_manager_parent_class)->dispose(object);
}

static void
lf_ui_manager_class_init(LfUiManagerClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_ui_manager_dispose;
}

static void
lf_ui_manager_init(LfUiManager *self)
{
	(void)self;
}

LfUiManager *
lf_ui_manager_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfUiManager *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfUiManager *)g_object_new(LF_TYPE_UI_MANAGER, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	return self;
}

/* stub: the root frame is created by U2.7 */
LfUiFrame *
lf_ui_manager_get_root(LfUiManager *self)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), NULL);

	return NULL;
}

void
lf_ui_manager_set_skin(
	LfUiManager *self,
	LfUiSkin    *skin
){
	g_return_if_fail(LF_IS_UI_MANAGER(self));
	g_return_if_fail(skin == NULL || LF_IS_UI_SKIN(skin));

	g_set_object(&self->skin, skin);
}

LfUiSkin *
lf_ui_manager_get_skin(LfUiManager *self)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), NULL);

	return self->skin;
}

/* stub: U2.7 */
LfUiFrame *
lf_ui_manager_create_frame(
	LfUiManager  *self,
	const gchar  *type_name,
	const gchar  *name,
	LfUiFrame    *parent,
	const gchar  *owner,
	GError      **error
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), NULL);
	g_return_val_if_fail(type_name != NULL, NULL);
	g_return_val_if_fail(parent == NULL || LF_IS_UI_FRAME(parent), NULL);

	(void)name;
	(void)owner;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.7)", G_STRFUNC);
	return NULL;
}

LfUiFrame *
lf_ui_manager_get_frame(
	LfUiManager *self,
	const gchar *name
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	return NULL;
}

void
lf_ui_manager_destroy_frame(
	LfUiManager *self,
	LfUiFrame   *frame
){
	g_return_if_fail(LF_IS_UI_MANAGER(self));
	g_return_if_fail(LF_IS_UI_FRAME(frame));
}

guint
lf_ui_manager_destroy_owner(
	LfUiManager *self,
	const gchar *owner
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), 0);
	g_return_val_if_fail(owner != NULL, 0);

	return 0;
}

guint
lf_ui_manager_get_frame_count(LfUiManager *self)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), 0);

	return 0;
}

guint
lf_ui_manager_fire_event(
	LfUiManager *self,
	const gchar *event,
	LfHookEvent *args
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), 0);
	g_return_val_if_fail(event != NULL, 0);

	(void)args;
	return 0;
}

void
lf_ui_manager_update(
	LfUiManager *self,
	gdouble      delta
){
	g_return_if_fail(LF_IS_UI_MANAGER(self));

	(void)delta;
}

void
lf_ui_manager_layout(
	LfUiManager *self,
	gint         screen_width,
	gint         screen_height
){
	g_return_if_fail(LF_IS_UI_MANAGER(self));

	(void)screen_width;
	(void)screen_height;
}

void
lf_ui_manager_get_canvas_size(
	LfUiManager *self,
	gfloat      *width,
	gfloat      *height
){
	g_return_if_fail(LF_IS_UI_MANAGER(self));

	/* the classic virtual canvas until U2.7 lays anything out */
	if (width != NULL)
		*width = 320.0f;
	if (height != NULL)
		*height = 200.0f;
}

void
lf_ui_manager_draw(
	LfUiManager *self,
	gint         screen_width,
	gint         screen_height
){
	g_return_if_fail(LF_IS_UI_MANAGER(self));

	(void)screen_width;
	(void)screen_height;
}

gboolean
lf_ui_manager_pointer_move(
	LfUiManager *self,
	gfloat       x,
	gfloat       y
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), FALSE);

	(void)x;
	(void)y;
	return FALSE;
}

gboolean
lf_ui_manager_pointer_button(
	LfUiManager *self,
	gint         button,
	gboolean     pressed,
	gfloat       x,
	gfloat       y
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), FALSE);

	(void)button;
	(void)pressed;
	(void)x;
	(void)y;
	return FALSE;
}

gboolean
lf_ui_manager_key(
	LfUiManager *self,
	const gchar *key,
	gboolean     pressed
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	(void)pressed;
	return FALSE;
}

LfUiFrame *
lf_ui_manager_get_frame_at(
	LfUiManager *self,
	gfloat       x,
	gfloat       y
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(self), NULL);

	(void)x;
	(void)y;
	return NULL;
}

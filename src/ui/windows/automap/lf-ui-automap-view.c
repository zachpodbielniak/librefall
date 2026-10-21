/*
 * lf-ui-automap-view.c - the UI widget that shows an automap
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The view's draw converts its virtual rectangle to screen pixels with
 * the manager's canvas scale (pointer coordinates use the same factor,
 * the canvas has no offset), renders the dungeon pass into the
 * renderer's texture and draws it there, or draws the town layout and
 * then the name plates through the skin (Daggerfall Unity's
 * DaggerfallExteriorAutomapWindow places its nameplate labels over the
 * rendered layout the same way; MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity).
 */

#include "librefall.h"
#include "ui/lf-ui-private.h"

#include <math.h>
#include <string.h>

typedef enum {
	VIEW_NONE,
	VIEW_DUNGEON,
	VIEW_EXTERIOR
} ViewKind;

/* one name plate: layout anchor and text */
typedef struct {
	gfloat  x;
	gfloat  y;
	gchar  *text;
} Label;

struct _LfUiAutomapView {
	LfUiFrame          parent_instance;

	ViewKind           kind;
	GWeakRef           session;
	LfAutomapRenderer *renderer;

	/* dungeon */
	LfAutomap         *automap;
	LfAutomapCamera   *camera;

	/* town */
	LfExteriorAutomap *exterior;
	gfloat             origin[3];
	gfloat             pivot[2];
	gfloat             zoom;
	gfloat             rotation;
	gboolean           show_all;
	GArray            *labels;   /* Label */
};

G_DEFINE_FINAL_TYPE(LfUiAutomapView, lf_ui_automap_view, LF_TYPE_UI_FRAME)

static void
label_clear(gpointer data)
{
	Label *label;

	label = (Label *)data;
	g_free(label->text);
}

/* --- drawing --- */

/* the player's feet, eye height and heading from the session */
static gboolean
player_state(
	LfUiAutomapView *self,
	gfloat          *feet,
	gfloat          *eye_height,
	gfloat          *yaw
){
	g_autoptr(LfSession) session = NULL;
	LfPlayerMotor *motor;
	gfloat eye[3];
	gfloat pitch;

	session = (LfSession *)g_weak_ref_get(&self->session);
	if (session == NULL)
		return FALSE;
	lf_session_get_player_position(session, feet);
	lf_session_get_player_look(session, yaw, &pitch);
	*eye_height = 1.6f;
	motor = lf_session_get_player_motor(session);
	if (motor != NULL) {
		lf_player_motor_get_eye_position(motor, eye);
		*eye_height = eye[1] - feet[1];
	}
	return TRUE;
}

static void
draw_dungeon(
	LfUiAutomapView *self,
	gfloat           scale,
	const LfUiRect  *rect
){
	gfloat feet[3];
	gfloat eye_height;
	gfloat yaw;
	gint width;
	gint height;

	if (self->automap == NULL || self->camera == NULL)
		return;
	if (!player_state(self, feet, &eye_height, &yaw)) {
		lf_automap_camera_get_pivot(self->camera, feet);
		eye_height = 0.0f;
		yaw = 0.0f;
	}
	width = (gint)lroundf(rect->width * scale);
	height = (gint)lroundf(rect->height * scale);
	/* U8.2: the tracked quests' targets in this space (the exact tier) */
	{
		g_autoptr(LfSession) session = NULL;
		LfQuestGuidance *guidance;

		g_autoptr(GArray) marks = NULL;
		LfMapPins *pins;
		LfChalk *chalk;

		session = (LfSession *)g_weak_ref_get(&self->session);
		guidance = session != NULL ? lf_quest_guidance_get_for_session(session) : NULL;
		marks = g_array_new(FALSE, FALSE, sizeof(gfloat));
		if (guidance != NULL) {
			g_autofree gfloat *points = NULL;
			guint n_floats;

			points = lf_quest_guidance_get_space_targets(guidance, &n_floats);
			if (points != NULL)
				g_array_append_vals(marks, points, n_floats);
		}
		/* U8.8: the character's pins in this space join the marks */
		pins = session != NULL ? lf_map_pins_get_for_session(session) : NULL;
		if (pins != NULL) {
			g_autofree gfloat *points = NULL;
			guint n_floats;

			points = lf_map_pins_get_space_points(pins, session, &n_floats);
			if (points != NULL)
				g_array_append_vals(marks, points, n_floats);
		}
		/* M23 (U23.4): chalk marks in this interior join the 3D automap */
		chalk = session != NULL ? lf_chalk_get_for_session(session) : NULL;
		if (chalk != NULL)
			lf_chalk_append_automap_marks(chalk, marks);
		lf_automap_renderer_set_marks(self->renderer, marks->len > 0 ? (const gfloat *)(gpointer)marks->data
		                                                             : NULL, marks->len);
	}
	if (lf_automap_renderer_render(self->renderer, self->automap, self->camera, feet, eye_height,
	                               yaw, width, height))
		lf_automap_renderer_draw(self->renderer, rect->x * scale, rect->y * scale,
		                         (gfloat)width, (gfloat)height);
}

/*
 * quest_building_points:
 * U8.2: layout positions (x, y pairs) of the town's quest buildings
 * (lf_quest_guidance_get_building_marks() of the location the player is
 * in): the name plate anchors of the buildings with those keys.
 */
static GArray *
quest_building_points(LfUiAutomapView *self)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GArray) keys = NULL;
	LfQuestGuidance *guidance;
	LfLocation *town;
	GArray *points;
	guint i;

	points = g_array_new(FALSE, FALSE, sizeof(gfloat));
	session = (LfSession *)g_weak_ref_get(&self->session);
	guidance = session != NULL ? lf_quest_guidance_get_for_session(session) : NULL;
	town = session != NULL ? lf_world_get_location(lf_session_get_world(session)) : NULL;
	if (guidance == NULL || town == NULL)
		return points;
	keys = lf_quest_guidance_get_building_marks(guidance, (gint)lf_location_get_region_index(town),
	                                            (gint)lf_location_get_location_index(town));
	for (i = 0; keys->len > 0 && i < lf_exterior_automap_get_building_count(self->exterior); i++) {
		const LfExteriorAutomapBuilding *b;
		gint key;
		guint k;

		b = lf_exterior_automap_get_building(self->exterior, i);
		if (b == NULL)
			continue;
		key = lf_building_directory_make_key(b->key.block_x, b->key.block_y, b->key.record);
		for (k = 0; k < keys->len; k++) {
			if (g_array_index(keys, gint, k) == key) {
				g_array_append_val(points, b->x);
				g_array_append_val(points, b->y);
				break;
			}
		}
	}
	return points;
}

static void
draw_exterior(
	LfUiAutomapView *self,
	LfUiSkin        *skin,
	gfloat           scale,
	const LfUiRect  *rect
){
	gfloat px;
	gfloat py;
	gfloat heading;
	gfloat cx;
	gfloat cy;
	guint i;

	if (!lf_ui_automap_view_get_player_layout(self, &px, &py, &heading)) {
		px = -1000.0f;
		py = -1000.0f;
		heading = 0.0f;
	}
	lf_automap_renderer_draw_exterior(self->renderer, self->exterior, self->show_all,
	                                  rect->x * scale, rect->y * scale, rect->width * scale,
	                                  rect->height * scale, self->pivot[0], self->pivot[1],
	                                  self->zoom * scale, self->rotation, px, py, heading);

	/* U8.2: quest buildings (asked about, or tracked at the exact tier) */
	{
		g_autoptr(GArray) points = NULL;

		points = quest_building_points(self);
		/* U8.8: the character's pins outside, at their layout spots */
		{
			g_autoptr(LfSession) session = NULL;
			g_autofree gfloat *spots = NULL;
			LfMapPins *pins;
			guint n_floats;
			guint k;

			session = (LfSession *)g_weak_ref_get(&self->session);
			pins = session != NULL ? lf_map_pins_get_for_session(session) : NULL;
			spots = pins != NULL ? lf_map_pins_get_space_points(pins, session, &n_floats) : NULL;
			for (k = 0; spots != NULL && k + 2 < n_floats; k += 3) {
				gfloat lx;
				gfloat ly;

				lf_exterior_automap_engine_to_layout(self->exterior, self->origin, &spots[k], &lx, &ly);
				g_array_append_val(points, lx);
				g_array_append_val(points, ly);
			}
		}
		if (points->len > 0)
			lf_automap_renderer_draw_exterior_marks(self->renderer, rect->x * scale, rect->y * scale,
			                                        rect->width * scale, rect->height * scale,
			                                        self->pivot[0], self->pivot[1],
			                                        self->zoom * scale, self->rotation,
			                                        (const gfloat *)(gpointer)points->data,
			                                        points->len / 2);
	}

	/* name plates, centred on their anchors, inside the view only */
	cx = rect->x + rect->width * 0.5f;
	cy = rect->y + rect->height * 0.5f;
	for (i = 0; i < self->labels->len; i++) {
		Label *label;
		LfUiRect box;
		gfloat vx;
		gfloat vy;
		gfloat tw;
		gfloat th;

		label = &g_array_index(self->labels, Label, i);
		lf_exterior_automap_layout_to_view(self->pivot[0], self->pivot[1], self->zoom,
		                                   self->rotation, label->x, label->y, &vx, &vy);
		vx += cx;
		vy += cy;
		if (!lf_ui_skin_measure_text(skin, NULL, label->text, &tw, &th)) {
			tw = (gfloat)strlen(label->text) * 4.0f;
			th = 7.0f;
		}
		box.x = vx - tw * 0.5f;
		box.y = vy - th * 0.5f;
		box.width = tw;
		box.height = th;
		if (box.x < rect->x || box.y < rect->y || box.x + tw > rect->x + rect->width ||
		    box.y + th > rect->y + rect->height)
			continue;
		lf_ui_skin_draw_text(skin, NULL, label->text, &box, LF_UI_JUSTIFY_CENTER, NULL);
	}
}

static void
lf_ui_automap_view_draw(
	LfUiFrame      *frame,
	LfUiSkin       *skin,
	const LfUiRect *rect
){
	LfUiAutomapView *self;
	LfUiManager *manager;
	gfloat scale;

	self = LF_UI_AUTOMAP_VIEW(frame);
	manager = lf_ui_frame_get_manager(frame);
	if (manager == NULL || rect->width <= 0.0f || rect->height <= 0.0f)
		return;
	scale = lf_ui_manager_get_canvas_scale(manager);
	if (!(scale > 0.0f))
		return;
	if (self->kind == VIEW_DUNGEON)
		draw_dungeon(self, scale, rect);
	else if (self->kind == VIEW_EXTERIOR && self->exterior != NULL)
		draw_exterior(self, skin, scale, rect);
}

/* --- object --- */

static void
lf_ui_automap_view_dispose(GObject *object)
{
	LfUiAutomapView *self;

	self = LF_UI_AUTOMAP_VIEW(object);
	g_clear_object(&self->automap);
	g_clear_object(&self->camera);
	g_clear_object(&self->exterior);
	g_clear_object(&self->renderer);

	G_OBJECT_CLASS(lf_ui_automap_view_parent_class)->dispose(object);
}

static void
lf_ui_automap_view_finalize(GObject *object)
{
	LfUiAutomapView *self;

	self = LF_UI_AUTOMAP_VIEW(object);
	g_array_unref(self->labels);
	g_weak_ref_clear(&self->session);

	G_OBJECT_CLASS(lf_ui_automap_view_parent_class)->finalize(object);
}

static void
lf_ui_automap_view_class_init(LfUiAutomapViewClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_ui_automap_view_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_ui_automap_view_finalize;
	LF_UI_FRAME_CLASS(klass)->draw = lf_ui_automap_view_draw;
}

static void
lf_ui_automap_view_init(LfUiAutomapView *self)
{
	g_weak_ref_init(&self->session, NULL);
	self->renderer = lf_automap_renderer_new();
	self->zoom = 1.0f;
	self->labels = g_array_new(FALSE, TRUE, sizeof(Label));
	g_array_set_clear_func(self->labels, label_clear);
}

/* --- public --- */

void
lf_ui_automap_view_set_session(
	LfUiAutomapView *self,
	LfSession       *session
){
	g_return_if_fail(LF_IS_UI_AUTOMAP_VIEW(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	g_weak_ref_set(&self->session, session);
}

void
lf_ui_automap_view_show_dungeon(
	LfUiAutomapView *self,
	LfAutomap       *automap,
	LfAutomapCamera *camera
){
	g_return_if_fail(LF_IS_UI_AUTOMAP_VIEW(self));
	g_return_if_fail(LF_IS_AUTOMAP(automap));
	g_return_if_fail(LF_IS_AUTOMAP_CAMERA(camera));

	g_set_object(&self->automap, automap);
	g_set_object(&self->camera, camera);
	self->kind = VIEW_DUNGEON;
}

void
lf_ui_automap_view_refresh_labels(LfUiAutomapView *self)
{
	guint count;
	guint i;

	g_return_if_fail(LF_IS_UI_AUTOMAP_VIEW(self));

	g_array_set_size(self->labels, 0);
	if (self->exterior == NULL)
		return;
	count = lf_exterior_automap_get_building_count(self->exterior);
	for (i = 0; i < count; i++) {
		const LfExteriorAutomapBuilding *building;
		Label label;
		gchar *text;

		text = lf_exterior_automap_get_building_label(self->exterior, i);
		if (text == NULL || *text == '\0') {
			g_free(text);
			continue;
		}
		building = lf_exterior_automap_get_building(self->exterior, i);
		label.x = building->x;
		label.y = building->y;
		label.text = text;
		g_array_append_val(self->labels, label);
	}
}

void
lf_ui_automap_view_show_exterior(
	LfUiAutomapView   *self,
	LfExteriorAutomap *automap,
	const gfloat      *origin
){
	g_return_if_fail(LF_IS_UI_AUTOMAP_VIEW(self));
	g_return_if_fail(LF_IS_EXTERIOR_AUTOMAP(automap));
	g_return_if_fail(origin != NULL);

	g_set_object(&self->exterior, automap);
	memcpy(self->origin, origin, sizeof(self->origin));
	self->kind = VIEW_EXTERIOR;
	lf_ui_automap_view_refresh_labels(self);
	lf_ui_automap_view_reset_exterior(self);
}

void
lf_ui_automap_view_clear(LfUiAutomapView *self)
{
	g_return_if_fail(LF_IS_UI_AUTOMAP_VIEW(self));

	self->kind = VIEW_NONE;
	g_clear_object(&self->automap);
	g_clear_object(&self->camera);
	g_clear_object(&self->exterior);
	g_array_set_size(self->labels, 0);
}

LfExteriorAutomap *
lf_ui_automap_view_get_exterior(LfUiAutomapView *self)
{
	g_return_val_if_fail(LF_IS_UI_AUTOMAP_VIEW(self), NULL);

	return self->kind == VIEW_EXTERIOR ? self->exterior : NULL;
}

gboolean
lf_ui_automap_view_get_player_layout(
	LfUiAutomapView *self,
	gfloat          *out_x,
	gfloat          *out_y,
	gfloat          *out_heading
){
	g_autoptr(LfSession) session = NULL;
	gfloat feet[3];
	gfloat yaw;
	gfloat x;
	gfloat y;

	g_return_val_if_fail(LF_IS_UI_AUTOMAP_VIEW(self), FALSE);

	if (self->exterior == NULL)
		return FALSE;
	session = (LfSession *)g_weak_ref_get(&self->session);
	if (session == NULL)
		return FALSE;
	lf_session_get_player_position(session, feet);
	lf_session_get_player_look(session, &yaw, NULL);
	lf_exterior_automap_engine_to_layout(self->exterior, self->origin, feet, &x, &y);
	if (out_x != NULL)
		*out_x = x;
	if (out_y != NULL)
		*out_y = y;
	if (out_heading != NULL)
		*out_heading = lf_exterior_automap_heading(yaw);
	return TRUE;
}

/*
 * lf_ui_automap_view_reset_exterior:
 * The town's centre at the view's centre, north up, at the zoom that
 * fits the whole layout inside the view (no lower than the zoom range
 * allows, no higher than 4: a hamlet is not blown up beyond reading);
 * a view without a size yet keeps scale 1.
 */
void
lf_ui_automap_view_reset_exterior(LfUiAutomapView *self)
{
	guint width;
	guint height;
	gfloat view_w;
	gfloat view_h;
	gfloat fit;

	g_return_if_fail(LF_IS_UI_AUTOMAP_VIEW(self));

	self->zoom = 1.0f;
	self->rotation = 0.0f;
	if (self->exterior == NULL) {
		self->pivot[0] = 0.0f;
		self->pivot[1] = 0.0f;
		return;
	}
	lf_exterior_automap_get_image_size(self->exterior, &width, &height);
	self->pivot[0] = (gfloat)width * 0.5f;
	self->pivot[1] = (gfloat)height * 0.5f;

	view_w = 0.0f;
	view_h = 0.0f;
	lf_ui_frame_get_size(LF_UI_FRAME(self), &view_w, &view_h);
	if (width == 0 || height == 0 || !(view_w > 0.0f) || !(view_h > 0.0f))
		return;
	fit = MIN(view_w / (gfloat)width, view_h / (gfloat)height);
	self->zoom = CLAMP(fit, LF_UI_AUTOMAP_VIEW_EXTERIOR_ZOOM_MIN,
	                   LF_UI_AUTOMAP_VIEW_EXTERIOR_FIT_MAX);
}

/*
 * lf_ui_automap_view_focus_player:
 * The pivot moves to the player; zoom and rotation stay.
 */
gboolean
lf_ui_automap_view_focus_player(LfUiAutomapView *self)
{
	g_return_val_if_fail(LF_IS_UI_AUTOMAP_VIEW(self), FALSE);

	if (self->exterior == NULL)
		return FALSE;
	return lf_ui_automap_view_get_player_layout(self, &self->pivot[0], &self->pivot[1], NULL);
}

/*
 * lf_ui_automap_view_pan_exterior:
 * The screen offset turned back by the rotation and divided by the
 * scale is the layout offset; the pivot moves towards it.
 */
void
lf_ui_automap_view_pan_exterior(
	LfUiAutomapView *self,
	gfloat           up,
	gfloat           right
){
	gdouble r;
	gdouble sx;
	gdouble sy;

	g_return_if_fail(LF_IS_UI_AUTOMAP_VIEW(self));

	if (!isfinite(up) || !isfinite(right))
		return;
	r = -(gdouble)self->rotation * G_PI / 180.0;
	sx = (gdouble)right / (gdouble)self->zoom;
	sy = -(gdouble)up / (gdouble)self->zoom;
	self->pivot[0] += (gfloat)(sx * cos(r) - sy * sin(r));
	self->pivot[1] += (gfloat)(sx * sin(r) + sy * cos(r));
}

void
lf_ui_automap_view_rotate_exterior(
	LfUiAutomapView *self,
	gfloat           degrees
){
	g_return_if_fail(LF_IS_UI_AUTOMAP_VIEW(self));

	if (!isfinite(degrees))
		return;
	self->rotation = fmodf(self->rotation + degrees, 360.0f);
	if (self->rotation < 0.0f)
		self->rotation += 360.0f;
}

void
lf_ui_automap_view_zoom_exterior(
	LfUiAutomapView *self,
	gfloat           factor
){
	g_return_if_fail(LF_IS_UI_AUTOMAP_VIEW(self));

	if (isfinite(factor) && factor > 0.0f)
		self->zoom = CLAMP(self->zoom * factor, LF_UI_AUTOMAP_VIEW_EXTERIOR_ZOOM_MIN,
		                   LF_UI_AUTOMAP_VIEW_EXTERIOR_ZOOM_MAX);
}

void
lf_ui_automap_view_get_exterior_view(
	LfUiAutomapView *self,
	gfloat          *pivot_x,
	gfloat          *pivot_y,
	gfloat          *scale,
	gfloat          *rotation
){
	g_return_if_fail(LF_IS_UI_AUTOMAP_VIEW(self));

	if (pivot_x != NULL)
		*pivot_x = self->pivot[0];
	if (pivot_y != NULL)
		*pivot_y = self->pivot[1];
	if (scale != NULL)
		*scale = self->zoom;
	if (rotation != NULL)
		*rotation = self->rotation;
}

void
lf_ui_automap_view_set_show_all(
	LfUiAutomapView *self,
	gboolean         show_all
){
	g_return_if_fail(LF_IS_UI_AUTOMAP_VIEW(self));

	self->show_all = show_all != FALSE;
}

gboolean
lf_ui_automap_view_get_show_all(LfUiAutomapView *self)
{
	g_return_val_if_fail(LF_IS_UI_AUTOMAP_VIEW(self), FALSE);

	return self->show_all;
}

guint
lf_ui_automap_view_get_label_count(LfUiAutomapView *self)
{
	g_return_val_if_fail(LF_IS_UI_AUTOMAP_VIEW(self), 0);

	return self->labels->len;
}

LfAutomapRenderer *
lf_ui_automap_view_get_renderer(LfUiAutomapView *self)
{
	g_return_val_if_fail(LF_IS_UI_AUTOMAP_VIEW(self), NULL);

	return self->renderer;
}

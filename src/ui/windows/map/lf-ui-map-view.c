/*
 * lf-ui-map-view.c - the UI widgets that show the map sheets
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Both widgets paint their sheet on the CPU (lf_map_ink_paint_sheet())
 * only when the model's serial or the size changed, and upload it as a
 * texture in their draw.  The window's view draws the sheet over its
 * rectangle; the held map draws it on a tilted trapezoid in horizontal
 * strips (raylib's DrawTexturePro per strip), so the drawing and its
 * inverse (LfHeldMap) agree row for row.  The thumbs that hold the
 * sheet are plain shapes in a leather colour: no picture is shipped.
 */

#include "librefall.h"

#include <graylib.h>
#include <math.h>
#include <string.h>

/* the held map is drawn in this many strips */
#define HELD_STRIPS (64)

/* --- the shared texture --- */

/* (re)uploads @canvas into @texture when its serial changed */
static void
upload(
	LfMapCanvas  *canvas,
	GrlTexture  **texture,
	guint        *serial
){
	g_autoptr(GrlImage) image = NULL;
	const guint8 *pixels;
	gsize n;
	guint w;
	guint h;

	if (*texture != NULL && *serial == lf_map_canvas_get_serial(canvas))
		return;
	w = lf_map_canvas_get_width(canvas);
	h = lf_map_canvas_get_height(canvas);
	pixels = lf_map_canvas_get_data(canvas, &n);
	image = grl_image_new_from_pixels((gint)w, (gint)h, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
	if (image == NULL)
		return;
	if (*texture != NULL && (guint)grl_texture_get_width(*texture) == w &&
	    (guint)grl_texture_get_height(*texture) == h) {
		grl_texture_update(*texture, image);
	} else {
		g_clear_object(texture);
		*texture = grl_texture_new_from_image(image);
		if (*texture != NULL)
			grl_texture_set_filter(*texture, GRL_TEXTURE_FILTER_BILINEAR);
	}
	*serial = lf_map_canvas_get_serial(canvas);
}

/* ======================================================================
 * LfUiMapView
 * ====================================================================== */

struct _LfUiMapView {
	LfUiFrame          parent_instance;

	LfMapModel        *model;
	GWeakRef           session;
	LfMapCanvas       *canvas;
	guint              painted_serial;   /* the model's serial painted */
	LfMapTab           painted_tab;
	GrlTexture        *texture;
	guint              texture_serial;   /* the canvas serial uploaded */

	/* the classic dungeon style */
	LfAutomapRenderer *renderer;
	LfAutomapCamera   *camera;
	gpointer           camera_geometry;

	/* G7: the identify crosshair (the window flashes it) */
	gboolean           identify;
	gint               identify_x;
	gint               identify_y;
};

G_DEFINE_FINAL_TYPE(LfUiMapView, lf_ui_map_view, LF_TYPE_UI_FRAME)

/* the sheet's size in pixels for the frame's virtual size */
static void
sheet_size(
	LfUiFrame *frame,
	guint     *out_w,
	guint     *out_h
){
	gfloat w;
	gfloat h;

	w = 0.0f;
	h = 0.0f;
	lf_ui_frame_get_size(frame, &w, &h);
	*out_w = (guint)MAX(32.0f, ceilf(w * LF_UI_MAP_VIEW_DENSITY));
	*out_h = (guint)MAX(32.0f, ceilf(h * LF_UI_MAP_VIEW_DENSITY));
}

LfMapCanvas *
lf_ui_map_view_paint(LfUiMapView *self)
{
	guint w;
	guint h;

	g_return_val_if_fail(LF_IS_UI_MAP_VIEW(self), NULL);

	if (self->model == NULL)
		return NULL;
	sheet_size(LF_UI_FRAME(self), &w, &h);
	if (self->canvas == NULL) {
		self->canvas = lf_map_canvas_new(w, h);
		self->painted_serial = lf_map_model_get_serial(self->model) - 1u;
	} else if (lf_map_canvas_get_width(self->canvas) != w || lf_map_canvas_get_height(self->canvas) != h) {
		lf_map_canvas_resize(self->canvas, w, h);
		self->painted_serial = lf_map_model_get_serial(self->model) - 1u;
	}
	if (self->painted_serial != lf_map_model_get_serial(self->model) ||
	    self->painted_tab != lf_map_model_get_tab(self->model)) {
		lf_map_ink_paint_sheet(self->model, lf_map_model_get_tab(self->model), self->canvas);
		self->painted_serial = lf_map_model_get_serial(self->model);
		self->painted_tab = lf_map_model_get_tab(self->model);
	}
	return self->canvas;
}

gboolean
lf_ui_map_view_get_transform(
	LfUiMapView    *self,
	LfMapTransform *out_transform
){
	guint w;
	guint h;

	g_return_val_if_fail(LF_IS_UI_MAP_VIEW(self), FALSE);
	g_return_val_if_fail(out_transform != NULL, FALSE);

	if (self->model == NULL)
		return FALSE;
	sheet_size(LF_UI_FRAME(self), &w, &h);
	lf_map_model_get_transform(self->model, lf_map_model_get_tab(self->model), (gdouble)w, (gdouble)h,
	                           out_transform);
	return TRUE;
}

gboolean
lf_ui_map_view_frame_to_sheet(
	LfUiMapView *self,
	gdouble      x,
	gdouble      y,
	gdouble     *out_x,
	gdouble     *out_y
){
	LfUiRect rect;
	guint w;
	guint h;

	g_return_val_if_fail(LF_IS_UI_MAP_VIEW(self), FALSE);

	if (!lf_ui_frame_get_rect(LF_UI_FRAME(self), &rect) || rect.width <= 0.0f || rect.height <= 0.0f)
		return FALSE;
	if (x < rect.x || y < rect.y || x > rect.x + rect.width || y > rect.y + rect.height)
		return FALSE;
	sheet_size(LF_UI_FRAME(self), &w, &h);
	if (out_x != NULL)
		*out_x = (x - rect.x) / rect.width * (gdouble)w;
	if (out_y != NULL)
		*out_y = (y - rect.y) / rect.height * (gdouble)h;
	return TRUE;
}

void
lf_ui_map_view_set_identify(
	LfUiMapView *self,
	gboolean     shown,
	gint         map_x,
	gint         map_y
){
	g_return_if_fail(LF_IS_UI_MAP_VIEW(self));

	self->identify = shown;
	self->identify_x = map_x;
	self->identify_y = map_y;
}

gboolean
lf_ui_map_view_get_identify(
	LfUiMapView *self,
	gint        *out_x,
	gint        *out_y
){
	g_return_val_if_fail(LF_IS_UI_MAP_VIEW(self), FALSE);

	if (out_x != NULL)
		*out_x = self->identify_x;
	if (out_y != NULL)
		*out_y = self->identify_y;
	return self->identify;
}

LfAutomapCamera *
lf_ui_map_view_get_automap_camera(LfUiMapView *self)
{
	g_return_val_if_fail(LF_IS_UI_MAP_VIEW(self), NULL);

	return self->camera;
}

/* the classic automap's 3D render of the dungeon, at the player */
static void
draw_classic(
	LfUiMapView    *self,
	gfloat          scale,
	const LfUiRect *rect
){
	g_autoptr(LfSession) session = NULL;
	LfAutomap *automap;
	LfPlayerMotor *motor;
	gfloat feet[3];
	gfloat eye[3];
	gfloat yaw;
	gint width;
	gint height;

	automap = lf_map_model_get_automap(self->model);
	session = (LfSession *)g_weak_ref_get(&self->session);
	if (automap == NULL || session == NULL)
		return;
	lf_session_get_player_position(session, feet);
	lf_session_get_player_look(session, &yaw, NULL);
	memcpy(eye, feet, sizeof(eye));
	eye[1] += 1.6f;
	motor = lf_session_get_player_motor(session);
	if (motor != NULL)
		lf_player_motor_get_eye_position(motor, eye);
	/* a new dungeon starts the camera at the player */
	if (self->camera_geometry != (gpointer)lf_automap_get_geometry(automap)) {
		lf_automap_camera_reset(self->camera, eye);
		self->camera_geometry = lf_automap_get_geometry(automap);
	}
	{
		LfQuestGuidance *guidance;

		guidance = lf_quest_guidance_get_for_session(session);
		if (guidance != NULL) {
			g_autofree gfloat *points = NULL;
			guint n_floats;

			points = lf_quest_guidance_get_space_targets(guidance, &n_floats);
			lf_automap_renderer_set_marks(self->renderer, points, n_floats);
		} else {
			lf_automap_renderer_set_marks(self->renderer, NULL, 0);
		}
	}
	width = (gint)lroundf(rect->width * scale);
	height = (gint)lroundf(rect->height * scale);
	if (lf_automap_renderer_render(self->renderer, automap, self->camera, feet, eye[1] - feet[1], yaw,
	                               width, height))
		lf_automap_renderer_draw(self->renderer, rect->x * scale, rect->y * scale, (gfloat)width,
		                         (gfloat)height);
}

static void
lf_ui_map_view_draw(
	LfUiFrame      *frame,
	LfUiSkin       *skin,
	const LfUiRect *rect
){
	LfUiMapView *self;
	LfUiManager *manager;
	LfMapCanvas *canvas;
	GrlRectangle src;
	GrlRectangle dst;
	GrlVector2 origin;
	GrlColor white;
	gfloat scale;
	gint selected;

	self = LF_UI_MAP_VIEW(frame);
	manager = lf_ui_frame_get_manager(frame);
	if (manager == NULL || self->model == NULL || rect->width <= 0.0f || rect->height <= 0.0f)
		return;
	scale = lf_ui_manager_get_canvas_scale(manager);
	if (!(scale > 0.0f))
		return;
	if (lf_map_model_get_tab(self->model) == LF_MAP_TAB_DUNGEON &&
	    lf_map_model_get_dungeon_style(self->model) == LF_DUNGEON_MAP_STYLE_CLASSIC) {
		draw_classic(self, scale, rect);
		return;
	}
	canvas = lf_ui_map_view_paint(self);
	if (canvas == NULL)
		return;
	upload(canvas, &self->texture, &self->texture_serial);
	if (self->texture == NULL)
		return;
	src.x = 0.0f;
	src.y = 0.0f;
	src.width = (gfloat)lf_map_canvas_get_width(canvas);
	src.height = (gfloat)lf_map_canvas_get_height(canvas);
	dst.x = rect->x * scale;
	dst.y = rect->y * scale;
	dst.width = rect->width * scale;
	dst.height = rect->height * scale;
	origin.x = 0.0f;
	origin.y = 0.0f;
	white.r = white.g = white.b = white.a = 255;
	grl_draw_texture_pro(self->texture, &src, &dst, &origin, 0.0f, &white);

	/* G7: the identify crosshair across the sheet (FMAP_PAL.COL 244's red
	 * in the classic travel map; here the ink's red) */
	if (self->identify && (lf_map_model_get_tab(self->model) == LF_MAP_TAB_WORLD ||
	                       lf_map_model_get_tab(self->model) == LF_MAP_TAB_REGION)) {
		LfMapTransform transform;
		GrlColor red;
		gdouble sx;
		gdouble sy;

		if (lf_ui_map_view_get_transform(self, &transform)) {
			lf_map_transform_apply(&transform, (gdouble)self->identify_x + 0.5,
			                       (gdouble)self->identify_y + 0.5, &sx, &sy);
			red.r = 200;
			red.g = 32;
			red.b = 24;
			red.a = 255;
			sx = dst.x + sx / LF_UI_MAP_VIEW_DENSITY * scale;
			sy = dst.y + sy / LF_UI_MAP_VIEW_DENSITY * scale;
			if (sx >= dst.x && sx <= dst.x + dst.width)
				grl_draw_rectangle((gint)sx, (gint)dst.y, MAX((gint)scale, 1), (gint)dst.height, &red);
			if (sy >= dst.y && sy <= dst.y + dst.height)
				grl_draw_rectangle((gint)dst.x, (gint)sy, (gint)dst.width, MAX((gint)scale, 1), &red);
		}
	}

	/* the selected place's name beside its ring */
	selected = lf_map_model_get_selected(self->model);
	if (selected >= 0 && skin != NULL) {
		const LfMapPlace *places;
		LfMapTransform transform;
		LfUiRect box;
		gdouble sx;
		gdouble sy;
		gfloat tw;
		gfloat th;
		guint n;
		static const gfloat ink[4] = { 0.23f, 0.15f, 0.09f, 1.0f };

		places = lf_map_model_get_places(self->model, &n);
		if (places == NULL || (guint)selected >= n || !lf_ui_map_view_get_transform(self, &transform))
			return;
		lf_map_transform_apply(&transform, (gdouble)places[selected].map_x + 0.5,
		                       (gdouble)places[selected].map_y + 0.5, &sx, &sy);
		if (!lf_ui_skin_measure_text(skin, NULL, places[selected].name, &tw, &th)) {
			tw = (gfloat)strlen(places[selected].name) * 4.0f;
			th = 7.0f;
		}
		box.x = rect->x + (gfloat)(sx / LF_UI_MAP_VIEW_DENSITY) + 5.0f;
		box.y = rect->y + (gfloat)(sy / LF_UI_MAP_VIEW_DENSITY) - th * 0.5f;
		if (box.x + tw > rect->x + rect->width)
			box.x = rect->x + (gfloat)(sx / LF_UI_MAP_VIEW_DENSITY) - 5.0f - tw;
		box.width = tw;
		box.height = th;
		lf_ui_skin_draw_text(skin, NULL, places[selected].name, &box, LF_UI_JUSTIFY_LEFT, ink);
	}
}

static void
lf_ui_map_view_dispose(GObject *object)
{
	LfUiMapView *self;

	self = LF_UI_MAP_VIEW(object);
	g_clear_object(&self->model);
	g_clear_object(&self->canvas);
	g_clear_object(&self->texture);
	g_clear_object(&self->renderer);
	g_clear_object(&self->camera);

	G_OBJECT_CLASS(lf_ui_map_view_parent_class)->dispose(object);
}

static void
lf_ui_map_view_finalize(GObject *object)
{
	g_weak_ref_clear(&LF_UI_MAP_VIEW(object)->session);

	G_OBJECT_CLASS(lf_ui_map_view_parent_class)->finalize(object);
}

static void
lf_ui_map_view_class_init(LfUiMapViewClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_ui_map_view_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_ui_map_view_finalize;
	LF_UI_FRAME_CLASS(klass)->draw = lf_ui_map_view_draw;
}

static void
lf_ui_map_view_init(LfUiMapView *self)
{
	g_weak_ref_init(&self->session, NULL);
	self->renderer = lf_automap_renderer_new();
	self->camera = lf_automap_camera_new();
}

void
lf_ui_map_view_set_model(
	LfUiMapView *self,
	LfMapModel  *model
){
	g_return_if_fail(LF_IS_UI_MAP_VIEW(self));
	g_return_if_fail(model == NULL || LF_IS_MAP_MODEL(model));

	g_set_object(&self->model, model);
	if (model != NULL)
		self->painted_serial = lf_map_model_get_serial(model) - 1u;
}

LfMapModel *
lf_ui_map_view_get_model(LfUiMapView *self)
{
	g_return_val_if_fail(LF_IS_UI_MAP_VIEW(self), NULL);

	return self->model;
}

void
lf_ui_map_view_set_session(
	LfUiMapView *self,
	LfSession   *session
){
	g_return_if_fail(LF_IS_UI_MAP_VIEW(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	g_weak_ref_set(&self->session, session);
}

/* ======================================================================
 * LfUiHeldMapView
 * ====================================================================== */

struct _LfUiHeldMapView {
	LfUiFrame    parent_instance;

	LfMapModel  *model;
	LfHeldMap   *held;
	LfMapCanvas *canvas;
	guint        painted_serial;
	LfMapTab     painted_tab;
	GrlTexture  *texture;
	guint        texture_serial;
};

G_DEFINE_FINAL_TYPE(LfUiHeldMapView, lf_ui_held_map_view, LF_TYPE_UI_FRAME)

LfMapCanvas *
lf_ui_held_map_view_paint(LfUiHeldMapView *self)
{
	LfMapTab tab;

	g_return_val_if_fail(LF_IS_UI_HELD_MAP_VIEW(self), NULL);

	if (self->model == NULL)
		return NULL;
	if (self->canvas == NULL) {
		self->canvas = lf_map_canvas_new(LF_UI_HELD_MAP_SHEET_WIDTH, LF_UI_HELD_MAP_SHEET_WIDTH * 3u / 4u);
		self->painted_serial = lf_map_model_get_serial(self->model) - 1u;
	}
	/* the held map shows the closest sheet of where the player stands */
	tab = lf_map_context_default_tab(lf_map_model_get_context(self->model));
	if (self->painted_serial != lf_map_model_get_serial(self->model) || self->painted_tab != tab) {
		lf_map_ink_paint_sheet(self->model, tab, self->canvas);
		self->painted_serial = lf_map_model_get_serial(self->model);
		self->painted_tab = tab;
	}
	return self->canvas;
}

/* a gloved thumb over the paper's near edge */
static void
draw_thumb(
	gfloat x,
	gfloat y,
	gfloat size
){
	GrlColor leather;
	GrlColor dark;
	GrlRectangle cuff;

	leather.r = 96;
	leather.g = 64;
	leather.b = 40;
	leather.a = 255;
	dark.r = 52;
	dark.g = 34;
	dark.b = 20;
	dark.a = 255;
	/* the hand under the paper, then the thumb over its edge */
	cuff.x = x - size * 0.9f;
	cuff.y = y + size * 0.35f;
	cuff.width = size * 1.8f;
	cuff.height = size * 1.6f;
	grl_draw_rectangle_rounded(&cuff, 0.5f, 8, &dark);
	grl_draw_ellipse((gint)x, (gint)(y + size * 0.1f), size * 0.42f + 1.5f, size * 0.62f + 1.5f, &dark);
	grl_draw_ellipse((gint)x, (gint)(y + size * 0.1f), size * 0.42f, size * 0.62f, &leather);
}

static void
lf_ui_held_map_view_draw(
	LfUiFrame      *frame,
	LfUiSkin       *skin,
	const LfUiRect *rect
){
	LfUiHeldMapView *self;
	LfUiManager *manager;
	LfMapCanvas *canvas;
	GrlVector2 origin;
	GrlColor white;
	gdouble q[8];
	gdouble u0;
	gdouble v0;
	gdouble u1;
	gdouble v1;
	gfloat scale;
	gfloat sw;
	gfloat sh;
	gfloat tw;
	gfloat th;
	gint i;

	(void)skin;
	self = LF_UI_HELD_MAP_VIEW(frame);
	manager = lf_ui_frame_get_manager(frame);
	if (manager == NULL || self->model == NULL || self->held == NULL ||
	    !lf_held_map_is_visible(self->held))
		return;
	scale = lf_ui_manager_get_canvas_scale(manager);
	if (!(scale > 0.0f))
		return;
	canvas = lf_ui_held_map_view_paint(self);
	if (canvas == NULL)
		return;
	upload(canvas, &self->texture, &self->texture_serial);
	if (self->texture == NULL)
		return;

	sw = rect->width * scale;
	sh = rect->height * scale;
	lf_held_map_get_quad(self->held, (gdouble)sw, (gdouble)sh, q);
	lf_held_map_get_window(self->held, &u0, &v0, &u1, &v1);
	tw = (gfloat)lf_map_canvas_get_width(canvas);
	th = (gfloat)lf_map_canvas_get_height(canvas);
	origin.x = 0.0f;
	origin.y = 0.0f;
	white.r = white.g = white.b = white.a = 255;

	/* the paper in straight rows, each spanning the trapezoid at its middle */
	for (i = 0; i < HELD_STRIPS; i++) {
		GrlRectangle src;
		GrlRectangle dst;
		gdouble a;
		gdouble b;
		gdouble mid;
		gdouble left;
		gdouble right;

		a = (gdouble)i / (gdouble)HELD_STRIPS;
		b = (gdouble)(i + 1) / (gdouble)HELD_STRIPS;
		mid = (a + b) * 0.5;
		left = q[0] + (q[6] - q[0]) * mid;
		right = q[2] + (q[4] - q[2]) * mid;
		src.x = (gfloat)(u0 * tw);
		src.width = (gfloat)((u1 - u0) * tw);
		src.y = (gfloat)((v0 + (v1 - v0) * a) * th);
		src.height = (gfloat)((v1 - v0) * (b - a) * th);
		dst.x = rect->x * scale + (gfloat)left;
		dst.width = (gfloat)(right - left);
		dst.y = rect->y * scale + (gfloat)(q[1] + (q[7] - q[1]) * a);
		/* a hair of overlap so no seam shows between rows */
		dst.height = (gfloat)((q[7] - q[1]) * (b - a)) + 1.0f;
		grl_draw_texture_pro(self->texture, &src, &dst, &origin, 0.0f, &white);
	}

	/* the thumbs at the near corners */
	draw_thumb(rect->x * scale + (gfloat)(q[6] + (q[4] - q[6]) * 0.12),
	           rect->y * scale + (gfloat)q[7] - sh * 0.035f, sh * 0.07f);
	draw_thumb(rect->x * scale + (gfloat)(q[6] + (q[4] - q[6]) * 0.88),
	           rect->y * scale + (gfloat)q[7] - sh * 0.035f, sh * 0.07f);
}

static void
lf_ui_held_map_view_dispose(GObject *object)
{
	LfUiHeldMapView *self;

	self = LF_UI_HELD_MAP_VIEW(object);
	g_clear_object(&self->model);
	g_clear_object(&self->held);
	g_clear_object(&self->canvas);
	g_clear_object(&self->texture);

	G_OBJECT_CLASS(lf_ui_held_map_view_parent_class)->dispose(object);
}

static void
lf_ui_held_map_view_class_init(LfUiHeldMapViewClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_ui_held_map_view_dispose;
	LF_UI_FRAME_CLASS(klass)->draw = lf_ui_held_map_view_draw;
}

static void
lf_ui_held_map_view_init(LfUiHeldMapView *self)
{
	(void)self;
}

void
lf_ui_held_map_view_set_model(
	LfUiHeldMapView *self,
	LfMapModel      *model,
	LfHeldMap       *held
){
	g_return_if_fail(LF_IS_UI_HELD_MAP_VIEW(self));
	g_return_if_fail(model == NULL || LF_IS_MAP_MODEL(model));
	g_return_if_fail(held == NULL || LF_IS_HELD_MAP(held));

	g_set_object(&self->model, model);
	g_set_object(&self->held, held);
	if (model != NULL)
		self->painted_serial = lf_map_model_get_serial(model) - 1u;
}

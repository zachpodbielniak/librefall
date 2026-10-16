/*
 * lf-automap-renderer.c - draws the automaps (presentation, needs a GPU)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The 3D pass mirrors Daggerfall Unity's automap camera and shader
 * (Automap.cs, DaggerfallAutomapWindow.cs, Shaders/DaggerfallAutomap;
 * MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): its own camera into
 * a render texture, geometry above the slice plane cut away, colour
 * fading below it, grey for what was not seen in this visit, a red
 * player marker and beacon, a green entrance beacon and cube, orange
 * note markers, a blue rotation pivot in 3D.  The slicing is done on
 * the CPU (lf_automap_clip_below()) and every triangle goes through
 * rlgl's immediate batch with per-vertex colours, both sides drawn.
 */

#include "automap/lf-automap-private.h"

#include <graylib.h>
#include <math.h>
#include <string.h>

/* beacons are this tall (DFU: 50 m cylinders) */
#define BEACON_HEIGHT (50.0f)

/* arrow size, metres (the 3D map) and pixels (the town map) */
#define ARROW_LENGTH   (1.4f)
#define ARROW_WIDTH    (0.9f)
#define TOWN_ARROW_PX  (6.0f)

struct _LfAutomapRenderer {
	GObject           parent_instance;

	GrlRenderTexture *target;
	GrlCamera3D      *camera;
	guint             triangles;

	/* the uploaded town layout and what it was made from */
	GrlTexture       *layout;
	gpointer          layout_source;   /* the LfExteriorAutomap (pointer only) */
	gboolean          layout_show_all;
};

G_DEFINE_FINAL_TYPE(LfAutomapRenderer, lf_automap_renderer, G_TYPE_OBJECT)

static void
lf_automap_renderer_dispose(GObject *object)
{
	LfAutomapRenderer *self;

	self = LF_AUTOMAP_RENDERER(object);
	g_clear_object(&self->target);
	g_clear_object(&self->camera);
	g_clear_object(&self->layout);

	G_OBJECT_CLASS(lf_automap_renderer_parent_class)->dispose(object);
}

static void
lf_automap_renderer_class_init(LfAutomapRendererClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_automap_renderer_dispose;
}

static void
lf_automap_renderer_init(LfAutomapRenderer *self)
{
	(void)self;
}

LfAutomapRenderer *
lf_automap_renderer_new(void)
{
	return (LfAutomapRenderer *)g_object_new(LF_TYPE_AUTOMAP_RENDERER, NULL);
}

void
lf_automap_renderer_release_gpu(LfAutomapRenderer *self)
{
	g_return_if_fail(LF_IS_AUTOMAP_RENDERER(self));

	g_clear_object(&self->target);
	g_clear_object(&self->layout);
	self->layout_source = NULL;
}

guint
lf_automap_renderer_get_triangle_count(LfAutomapRenderer *self)
{
	g_return_val_if_fail(LF_IS_AUTOMAP_RENDERER(self), 0);

	return self->triangles;
}

/* --- the 3D pass --- */

static guint8
to_byte(gfloat value)
{
	return (guint8)CLAMP(value * 255.0f + 0.5f, 0.0f, 255.0f);
}

/* one coloured vertex of the immediate batch; @shade darkens walls */
static void
emit_vertex(
	const gfloat     *p,
	LfAutomapSurface  surface,
	gfloat            slice_y,
	gboolean          visited,
	gfloat            shade
){
	gfloat rgba[4];

	lf_automap_surface_color(surface, p[1], slice_y, visited, rgba);
	grl_rlgl_color4ub(to_byte(rgba[0] * shade), to_byte(rgba[1] * shade),
	                  to_byte(rgba[2] * shade), 255);
	grl_rlgl_vertex3f(p[0], p[1], p[2]);
}

/*
 * face_shade:
 * DFU lights its automap geometry; the flat palette needs some shading
 * so walls facing different ways read apart in the 3D view: a fixed
 * horizontal light, either side of the face (winding is unreliable).
 * Horizontal surfaces stay at full brightness.
 */
static gfloat
face_shade(
	const gfloat     *t,
	LfAutomapSurface  surface
){
	gfloat u[3];
	gfloat v[3];
	gfloat n[3];
	gfloat length;
	guint i;

	if (surface == LF_AUTOMAP_SURFACE_FLOOR || surface == LF_AUTOMAP_SURFACE_WATER)
		return 1.0f;
	for (i = 0; i < 3; i++) {
		u[i] = t[3 + i] - t[i];
		v[i] = t[6 + i] - t[i];
	}
	n[0] = u[1] * v[2] - u[2] * v[1];
	n[1] = u[2] * v[0] - u[0] * v[2];
	n[2] = u[0] * v[1] - u[1] * v[0];
	length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (!(length > 1e-12f))
		return 0.8f;
	return 0.62f + 0.38f * fabsf((n[0] * 0.6f + n[2] * 0.8f) / length);
}

/* every revealed triangle, cut at the slice plane */
static guint
draw_geometry(
	LfAutomap *automap,
	gfloat     slice_y
){
	LfAutomapGeometry *geometry;
	const gfloat *vertices;
	const guint32 *segments;
	const guint8 *surfaces;
	guint n_floats;
	guint n_segments;
	guint n_surfaces;
	guint drawn;
	guint i;

	geometry = lf_automap_get_geometry(automap);
	if (geometry == NULL)
		return 0;
	vertices = lf_automap_geometry_get_vertices(geometry, &n_floats);
	segments = lf_automap_geometry_get_segments(geometry, &n_segments);
	surfaces = lf_automap_geometry_get_surfaces(geometry, &n_surfaces);

	drawn = 0;
	grl_rlgl_begin(GRL_RLGL_TRIANGLES);
	for (i = 0; i < n_segments && i < n_surfaces && (gsize)i * 9u + 9u <= n_floats; i++) {
		gfloat clipped[18];
		LfAutomapSurface surface;
		gboolean visited;
		gfloat shade;
		guint n;
		guint t;

		if (!lf_automap_is_revealed(automap, segments[i]))
			continue;
		n = lf_automap_clip_below(vertices + (gsize)i * 9u, slice_y, clipped);
		if (n == 0)
			continue;
		surface = (LfAutomapSurface)surfaces[i];
		visited = lf_automap_is_visited(automap, segments[i]);
		shade = face_shade(vertices + (gsize)i * 9u, surface);
		for (t = 0; t < n; t++) {
			emit_vertex(clipped + t * 9u, surface, slice_y, visited, shade);
			emit_vertex(clipped + t * 9u + 3u, surface, slice_y, visited, shade);
			emit_vertex(clipped + t * 9u + 6u, surface, slice_y, visited, shade);
		}
		drawn += n;
	}
	grl_rlgl_end();
	return drawn;
}

/* a vertical beacon and, optionally, a cube at its foot */
static void
draw_beacon(
	const gfloat *foot,
	guint8        r,
	guint8        g,
	guint8        b,
	gfloat        cube
){
	GrlVector3 start;
	GrlVector3 end;
	GrlColor color;

	color.r = r;
	color.g = g;
	color.b = b;
	color.a = 255;
	start.x = foot[0];
	start.y = foot[1];
	start.z = foot[2];
	end.x = foot[0];
	end.y = foot[1] + BEACON_HEIGHT;
	end.z = foot[2];
	grl_draw_line_3d(&start, &end, &color);
	if (cube > 0.0f) {
		start.y = foot[1] + cube * 0.5f;
		grl_draw_cube(&start, cube, cube, cube, &color);
	}
}

/* the player's arrow lying on the floor, pointing along the heading */
static void
draw_player(
	const gfloat *feet,
	gfloat        yaw
){
	gdouble a;
	gfloat dir[3];
	gfloat side[3];
	gfloat y;

	a = (gdouble)yaw * G_PI / 180.0;
	dir[0] = (gfloat)sin(a);
	dir[1] = 0.0f;
	dir[2] = (gfloat)cos(a);
	side[0] = dir[2];
	side[1] = 0.0f;
	side[2] = -dir[0];
	y = feet[1] + 0.05f;

	grl_rlgl_begin(GRL_RLGL_TRIANGLES);
	grl_rlgl_color4ub(255, 0, 0, 255);
	grl_rlgl_vertex3f(feet[0] + dir[0] * ARROW_LENGTH * 0.6f, y,
	                  feet[2] + dir[2] * ARROW_LENGTH * 0.6f);
	grl_rlgl_vertex3f(feet[0] - dir[0] * ARROW_LENGTH * 0.4f + side[0] * ARROW_WIDTH * 0.5f, y,
	                  feet[2] - dir[2] * ARROW_LENGTH * 0.4f + side[2] * ARROW_WIDTH * 0.5f);
	grl_rlgl_vertex3f(feet[0] - dir[0] * ARROW_LENGTH * 0.4f - side[0] * ARROW_WIDTH * 0.5f, y,
	                  feet[2] - dir[2] * ARROW_LENGTH * 0.4f - side[2] * ARROW_WIDTH * 0.5f);
	grl_rlgl_end();
	draw_beacon(feet, 255, 0, 0, 0.0f);
}

/* ensures a render target of the size; FALSE when it cannot be made */
static gboolean
ensure_target(
	LfAutomapRenderer *self,
	gint               width,
	gint               height
){
	if (self->target != NULL && grl_render_texture_get_width(self->target) == width &&
	    grl_render_texture_get_height(self->target) == height)
		return TRUE;
	g_clear_object(&self->target);
	self->target = grl_render_texture_new(width, height);
	if (self->target == NULL || !grl_render_texture_is_valid(self->target)) {
		g_clear_object(&self->target);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_automap_renderer_render(
	LfAutomapRenderer *self,
	LfAutomap         *automap,
	LfAutomapCamera   *camera,
	const gfloat      *player_feet,
	gfloat             eye_height,
	gfloat             player_yaw,
	gint               width,
	gint               height
){
	g_autoptr(GrlVector3) up_vector = NULL;
	gfloat position[3];
	gfloat target[3];
	gfloat up[3];
	gfloat fovy;
	gfloat slice_y;
	gfloat entrance[3];
	gboolean discovered;
	GrlColor clear;
	guint i;

	g_return_val_if_fail(LF_IS_AUTOMAP_RENDERER(self), FALSE);
	g_return_val_if_fail(LF_IS_AUTOMAP(automap), FALSE);
	g_return_val_if_fail(LF_IS_AUTOMAP_CAMERA(camera), FALSE);
	g_return_val_if_fail(player_feet != NULL, FALSE);

	self->triangles = 0;
	if (width <= 0 || height <= 0 || !ensure_target(self, width, height))
		return FALSE;
	if (self->camera == NULL)
		self->camera = grl_camera3d_new();

	lf_automap_camera_compute(camera, position, target, up, &fovy);
	grl_camera3d_set_position_xyz(self->camera, position[0], position[1], position[2]);
	grl_camera3d_set_target_xyz(self->camera, target[0], target[1], target[2]);
	up_vector = grl_vector3_new(up[0], up[1], up[2]);
	grl_camera3d_set_up(self->camera, up_vector);
	grl_camera3d_set_fovy(self->camera, fovy);
	grl_camera3d_set_projection(self->camera, GRL_CAMERA_PERSPECTIVE);
	slice_y = lf_automap_camera_get_slice_y(camera, player_feet[1] + eye_height);

	grl_render_texture_begin(self->target);
	clear.r = 0;
	clear.g = 0;
	clear.b = 0;
	clear.a = 0;
	grl_draw_clear_background(&clear);
	grl_camera3d_begin(self->camera);
	grl_rlgl_disable_backface_culling();

	self->triangles = draw_geometry(automap, slice_y);

	/* markers */
	if (lf_automap_get_entrance(automap, entrance, &discovered) && discovered)
		draw_beacon(entrance, 0, 255, 0, 0.8f);
	for (i = 0; i < lf_automap_get_note_count(automap); i++) {
		gfloat where[3];

		if (lf_automap_get_note(automap, i, NULL, where) != NULL)
			draw_beacon(where, 255, 140, 0, 0.5f);
	}
	if (lf_automap_camera_get_mode(camera) == LF_AUTOMAP_VIEW_3D)
		draw_beacon(target, 0, 0, 255, 0.0f);
	draw_player(player_feet, player_yaw);

	grl_rlgl_enable_backface_culling();
	grl_camera3d_end(self->camera);
	grl_render_texture_end(self->target);
	return TRUE;
}

void
lf_automap_renderer_draw(
	LfAutomapRenderer *self,
	gfloat             x,
	gfloat             y,
	gfloat             width,
	gfloat             height
){
	GrlTexture *texture;
	GrlRectangle src;
	GrlRectangle dst;
	GrlVector2 origin;
	GrlColor white;

	g_return_if_fail(LF_IS_AUTOMAP_RENDERER(self));

	if (self->target == NULL)
		return;
	texture = grl_render_texture_get_texture(self->target);
	if (texture == NULL)
		return;
	/* render textures are stored upside down */
	src.x = 0.0f;
	src.y = 0.0f;
	src.width = (gfloat)grl_render_texture_get_width(self->target);
	src.height = -(gfloat)grl_render_texture_get_height(self->target);
	dst.x = x;
	dst.y = y;
	dst.width = width;
	dst.height = height;
	origin.x = 0.0f;
	origin.y = 0.0f;
	white.r = 255;
	white.g = 255;
	white.b = 255;
	white.a = 255;
	grl_draw_texture_pro(texture, &src, &dst, &origin, 0.0f, &white);
}

/* --- the town map --- */

/* (re)uploads the layout image when the source changed */
static gboolean
ensure_layout(
	LfAutomapRenderer *self,
	LfExteriorAutomap *automap,
	gboolean           show_all
){
	g_autoptr(GBytes) pixels = NULL;
	g_autoptr(GrlImage) image = NULL;
	guint width;
	guint height;

	if (self->layout != NULL && self->layout_source == (gpointer)automap &&
	    self->layout_show_all == show_all)
		return TRUE;
	g_clear_object(&self->layout);
	self->layout_source = NULL;

	lf_exterior_automap_get_image_size(automap, &width, &height);
	if (width == 0 || height == 0)
		return FALSE;
	pixels = lf_exterior_automap_render(automap, show_all);
	image = grl_image_new_from_pixels((gint)width, (gint)height,
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
	                                  (const guint8 *)g_bytes_get_data(pixels, NULL));
	if (image == NULL)
		return FALSE;
	self->layout = grl_texture_new_from_image(image);
	if (self->layout == NULL)
		return FALSE;
	grl_texture_set_filter(self->layout, GRL_TEXTURE_FILTER_POINT);
	self->layout_source = (gpointer)automap;
	self->layout_show_all = show_all;
	return TRUE;
}

void
lf_automap_renderer_draw_exterior(
	LfAutomapRenderer *self,
	LfExteriorAutomap *automap,
	gboolean           show_all,
	gfloat             x,
	gfloat             y,
	gfloat             width,
	gfloat             height,
	gfloat             pivot_x,
	gfloat             pivot_y,
	gfloat             scale,
	gfloat             rotation,
	gfloat             player_x,
	gfloat             player_y,
	gfloat             player_heading
){
	GrlRectangle src;
	GrlRectangle dst;
	GrlVector2 origin;
	GrlVector2 tip;
	GrlVector2 left;
	GrlVector2 right;
	GrlColor white;
	GrlColor red;
	gfloat cx;
	gfloat cy;
	gfloat px;
	gfloat py;
	gfloat size;
	gdouble a;
	guint image_w;
	guint image_h;

	g_return_if_fail(LF_IS_AUTOMAP_RENDERER(self));
	g_return_if_fail(LF_IS_EXTERIOR_AUTOMAP(automap));

	if (!(scale > 0.0f) || width <= 0.0f || height <= 0.0f ||
	    !ensure_layout(self, automap, show_all))
		return;
	lf_exterior_automap_get_image_size(automap, &image_w, &image_h);
	cx = x + width * 0.5f;
	cy = y + height * 0.5f;

	grl_draw_begin_scissor_mode((gint)x, (gint)y, (gint)width, (gint)height);

	/* the layout: the pivot at the view's centre, scaled, rotated */
	src.x = 0.0f;
	src.y = 0.0f;
	src.width = (gfloat)image_w;
	src.height = (gfloat)image_h;
	dst.x = cx;
	dst.y = cy;
	dst.width = (gfloat)image_w * scale;
	dst.height = (gfloat)image_h * scale;
	origin.x = pivot_x * scale;
	origin.y = pivot_y * scale;
	white.r = 255;
	white.g = 255;
	white.b = 255;
	white.a = 255;
	grl_draw_texture_pro(self->layout, &src, &dst, &origin, rotation, &white);

	/* the player's arrow (DFU's red marker), counter-clockwise corners */
	lf_exterior_automap_layout_to_view(pivot_x, pivot_y, scale, rotation, player_x, player_y,
	                                   &px, &py);
	px += cx;
	py += cy;
	a = (gdouble)(player_heading + rotation) * G_PI / 180.0;
	size = MAX(TOWN_ARROW_PX, 3.0f * scale);
	tip.x = px + (gfloat)sin(a) * size;
	tip.y = py - (gfloat)cos(a) * size;
	left.x = px + (gfloat)sin(a - 2.5) * size * 0.7f;
	left.y = py - (gfloat)cos(a - 2.5) * size * 0.7f;
	right.x = px + (gfloat)sin(a + 2.5) * size * 0.7f;
	right.y = py - (gfloat)cos(a + 2.5) * size * 0.7f;
	red.r = 220;
	red.g = 20;
	red.b = 20;
	red.a = 255;
	grl_draw_triangle(&tip, &left, &right, &red);
	grl_draw_triangle(&tip, &right, &left, &red);

	grl_draw_end_scissor_mode();
}

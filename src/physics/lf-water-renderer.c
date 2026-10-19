/*
 * lf-water-renderer.c - dungeon water surfaces and the underwater tint
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Movement lane.  The look of Daggerfall Unity's DungeonWater prefab and
 * UnderwaterFog (Daggerfall Unity, Copyright (c) Daggerfall Workshop,
 * MIT License; see docs/licenses.org).  DFU shades its plane with
 * Unity's standard water textures (normal map and fresnel ramp); those
 * are not Daggerfall data, so the plane here wears the climate's own
 * animated water tile under DFU's horizon colour and transparency, and
 * the exponential fog becomes a full screen tint of the fog colour (the
 * renderer has no fog).  See docs/physics/water.org.
 *
 * M14 (U14.3): with video.water shader the regions are drawn instead
 * with libregnum's #LrgWaterSurface (calm waves, the scene reflected
 * and refracted, foam along the region's edges where it meets the
 * walls); see docs/look/world-look.org.
 */

#include "librefall.h"
#include <libregnum.h>

#include <math.h>
#include <string.h>

/* the record of the water tile in a ground archive */
#define WATER_RECORD        (0)
/* FXDungeonWaterBasic: _transparency 0.6; the horizon colour lightened
 * so the multiplied tile stays readable */
#define SURFACE_TINT_R      (110)
#define SURFACE_TINT_G      (200)
#define SURFACE_TINT_B      (190)
#define SURFACE_ALPHA       (0.6f)
/* UnderwaterFog.waterFogColor and the tint's full opacity */
#define FOG_R               (14)
#define FOG_G               (25)
#define FOG_B               (21)
#define FOG_ALPHA           (0.6f)
/* side of the tint box around the eye (well beyond the near plane) */
#define UNDERWATER_BOX      (1.0f)

struct _LfWaterRenderer {
	GObject         parent_instance;

	LrgStaticBatch *batch;
	guint           quads;
	gint            archive;
	gdouble         signature;   /* of the regions the mesh was built from */
	LfWater        *built_from;  /* weak, compared only */
	gboolean        built;
	LfWater        *scratch;     /* owned: a collision world's water */

	/* M14 (U14.3): the shaded surface and what it was built from */
	LrgWaterSurface *shaded;
	gdouble          shaded_signature;
	LfWater         *shaded_from;  /* weak, compared only */
};

G_DEFINE_FINAL_TYPE(LfWaterRenderer, lf_water_renderer, G_TYPE_OBJECT)

static void
lf_water_renderer_dispose(GObject *object)
{
	LfWaterRenderer *self;

	self = LF_WATER_RENDERER(object);
	g_clear_object(&self->batch);
	g_clear_weak_pointer(&self->built_from);
	g_clear_weak_pointer(&self->shaded_from);
	g_clear_object(&self->scratch);
	g_clear_object(&self->shaded);

	G_OBJECT_CLASS(lf_water_renderer_parent_class)->dispose(object);
}

static void
lf_water_renderer_class_init(LfWaterRendererClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_water_renderer_dispose;
}

static void
lf_water_renderer_init(LfWaterRenderer *self)
{
	self->archive = LF_WATER_RENDERER_DEFAULT_ARCHIVE;
}

LfWaterRenderer *
lf_water_renderer_new(void)
{
	return (LfWaterRenderer *)g_object_new(LF_TYPE_WATER_RENDERER, NULL);
}

/* a cheap fingerprint of the regions (count, bounds, surfaces) */
static gdouble
water_signature(LfWater *water)
{
	gdouble sum;
	guint n;
	guint i;

	if (water == NULL)
		return -1.0;
	n = lf_water_get_region_count(water);
	sum = (gdouble)n;
	for (i = 0; i < n; i++) {
		gfloat bounds[4];
		gfloat surface;

		lf_water_get_region(water, i, bounds, &surface, NULL);
		sum += (gdouble)(i + 1) * ((gdouble)bounds[0] + 3.0 * bounds[1] + 5.0 * bounds[2] +
		                          7.0 * bounds[3] + 11.0 * surface);
	}
	return sum;
}

/*
 * lf_water_renderer_build:
 * One quad per region at its surface, texture coordinates in terrain
 * tiles of world X / Z so the tile repeats at its classic size.
 */
gboolean
lf_water_renderer_build(
	LfWaterRenderer  *self,
	LfWater          *water,
	gint              ground_archive,
	GError          **error
){
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_WATER_RENDERER(self), FALSE);
	g_return_val_if_fail(water == NULL || LF_IS_WATER(water), FALSE);

	g_clear_object(&self->batch);
	self->batch = lrg_static_batch_new();
	self->quads = 0;
	self->archive = ground_archive >= 0 ? ground_archive : LF_WATER_RENDERER_DEFAULT_ARCHIVE;
	self->signature = water_signature(water);
	g_set_weak_pointer(&self->built_from, water);
	self->built = TRUE;

	n = water != NULL ? lf_water_get_region_count(water) : 0;
	for (i = 0; i < n; i++) {
		gfloat bounds[4];
		gfloat y;
		gfloat positions[12];
		gfloat normals[12];
		gfloat texcoords[8];
		const guint32 indices[6] = { 0, 1, 2, 0, 2, 3 };
		guint k;

		lf_water_get_region(water, i, bounds, &y, NULL);
		positions[0] = bounds[0]; positions[1] = y; positions[2] = bounds[1];
		positions[3] = bounds[2]; positions[4] = y; positions[5] = bounds[1];
		positions[6] = bounds[2]; positions[7] = y; positions[8] = bounds[3];
		positions[9] = bounds[0]; positions[10] = y; positions[11] = bounds[3];
		for (k = 0; k < 4; k++) {
			normals[k * 3 + 0] = 0.0f;
			normals[k * 3 + 1] = 1.0f;
			normals[k * 3 + 2] = 0.0f;
			texcoords[k * 2 + 0] = positions[k * 3 + 0] / LF_WATER_RENDERER_TILE_SIDE;
			texcoords[k * 2 + 1] = positions[k * 3 + 2] / LF_WATER_RENDERER_TILE_SIDE;
		}
		if (!lrg_static_batch_add_mesh(self->batch, positions, normals, texcoords, NULL, 4,
		                               indices, 6, NULL, 0, 0, error))
			return FALSE;
		self->quads++;
	}
	return TRUE;
}

guint
lf_water_renderer_get_quad_count(LfWaterRenderer *self)
{
	g_return_val_if_fail(LF_IS_WATER_RENDERER(self), 0);

	return self->quads;
}

gint
lf_water_renderer_get_ground_archive(LfWaterRenderer *self)
{
	g_return_val_if_fail(LF_IS_WATER_RENDERER(self), LF_WATER_RENDERER_DEFAULT_ARCHIVE);

	return self->archive;
}

/* the frame of the water tile to show at @time */
static guint
current_frame(
	LfWaterRenderer *self,
	LfAssets        *assets,
	gdouble          time
){
	LfTextureFile *file;
	guint frames;

	file = lf_assets_get_texture_file(assets, (guint)self->archive, NULL);
	frames = file != NULL ? lf_texture_file_get_frame_count(file, WATER_RECORD) : 1;
	if (frames <= 1 || !isfinite(time) || time < 0.0)
		return 0;
	return (guint)fmod(floor(time * (gdouble)LF_WATER_RENDERER_FPS), (gdouble)frames);
}

void
lf_water_renderer_draw(
	LfWaterRenderer *self,
	LfWater         *water,
	LfAssets        *assets,
	gint             ground_archive,
	gdouble          time
){
	g_autoptr(GError) error = NULL;
	GrlTexture *texture;
	GrlColor tint;
	gint archive;

	g_return_if_fail(LF_IS_WATER_RENDERER(self));
	g_return_if_fail(LF_IS_ASSETS(assets));

	archive = ground_archive >= 0 ? ground_archive : LF_WATER_RENDERER_DEFAULT_ARCHIVE;
	if (!self->built || water != self->built_from || archive != self->archive ||
	    water_signature(water) != self->signature) {
		if (!lf_water_renderer_build(self, water, archive, &error)) {
			g_warning("water renderer: %s", error->message);
			return;
		}
	}
	if (self->quads == 0)
		return;
	if (!lrg_static_batch_is_uploaded(self->batch) && !lrg_static_batch_upload(self->batch, &error)) {
		g_warning("water renderer: %s", error->message);
		return;
	}

	texture = lf_assets_get_texture(assets, (guint)self->archive, WATER_RECORD,
	                                current_frame(self, assets, time), FALSE, &error);
	if (texture == NULL) {
		g_warning("water renderer: TEXTURE.%03d record 0: %s", self->archive, error->message);
		return;
	}
	lrg_static_batch_set_material_texture(self->batch, 0, texture);
	tint.r = SURFACE_TINT_R;
	tint.g = SURFACE_TINT_G;
	tint.b = SURFACE_TINT_B;
	tint.a = (guint8)(SURFACE_ALPHA * 255.0f);
	lrg_static_batch_set_layer_tint(self->batch, 0, &tint);

	/* translucent, seen from above and below, behind nothing it covers */
	grl_draw_begin_blend_mode(GRL_BLEND_ALPHA);
	grl_rlgl_disable_backface_culling();
	grl_rlgl_disable_depth_mask();
	lrg_static_batch_draw(self->batch, 1u);
	grl_rlgl_enable_depth_mask();
	grl_rlgl_enable_backface_culling();
	grl_draw_end_blend_mode();
}

/* --- M14 (U14.3): the shaded dungeon water --- */

/* the region bounds for the foam callback */
typedef struct {
	gfloat bounds[4];
} RegionEdge;

/* foam along the region's edge, where the water meets the walls */
static gfloat
edge_foam(
	gfloat   x,
	gfloat   z,
	gpointer user_data
){
	const RegionEdge *edge = (const RegionEdge *)user_data;
	gfloat d;

	d = MIN(MIN(x - edge->bounds[0], edge->bounds[2] - x), MIN(z - edge->bounds[1], edge->bounds[3] - z));
	return 1.0f - CLAMP(d / LF_WATER_RENDERER_FOAM_WIDTH, 0.0f, 1.0f);
}

gboolean
lf_water_renderer_build_shaded(
	LfWaterRenderer  *self,
	LfWater          *water,
	GError          **error
){
	GrlColor shallow = { 46, 72, 62, 255 };
	GrlColor deep = { 12, 26, 24, 255 };
	GrlColor foam = { 170, 186, 176, 255 };
	GrlColor horizon = { FOG_R * 2, FOG_G * 2, FOG_B * 2, 255 };
	GrlColor zenith = { FOG_R, FOG_G, FOG_B, 255 };
	GrlColor black = { 0, 0, 0, 255 };
	const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_WATER_RENDERER(self), FALSE);
	g_return_val_if_fail(water == NULL || LF_IS_WATER(water), FALSE);

	if (self->shaded == NULL) {
		self->shaded = lrg_water_surface_new();
		/* still dungeon pools: the default waves, a third as high */
		lrg_water_surface_set_wave_scale(self->shaded, LF_WATER_RENDERER_DUNGEON_WAVES);
		lrg_water_surface_set_optics(self->shaded, 0.4f, 0.7f, 0.02f, 6.0f);
		lrg_water_surface_set_colors(self->shaded, &shallow, &deep, &foam);
		lrg_water_surface_set_sky(self->shaded, &horizon, &zenith);
		lrg_water_surface_set_sun(self->shaded, down, &black);
	}
	lrg_water_surface_clear(self->shaded);
	self->shaded_signature = water_signature(water);
	g_set_weak_pointer(&self->shaded_from, water);

	n = water != NULL ? lf_water_get_region_count(water) : 0;
	for (i = 0; i < n; i++) {
		RegionEdge edge;
		gfloat y;
		gint level;
		guint cx;
		guint cz;

		lf_water_get_region(water, i, edge.bounds, &y, &level);
		/* the gaps unit: the sea's surface (M15's deep water lays it round
		 * the player at LF_SEA_SURFACE_LEVEL) is the world look's open sea
		 * with the shader (its waves and shore foam, at the same level),
		 * not a pool with foam at its square's edges */
		if (level == LF_SEA_SURFACE_LEVEL)
			continue;
		/* a vertex about every LF_WATER_RENDERER_SHADED_SPACING, within
		 * the patch limit */
		cx = (guint)CLAMP(ceilf(fabsf(edge.bounds[2] - edge.bounds[0]) / LF_WATER_RENDERER_SHADED_SPACING),
		                  1.0f, 200.0f);
		cz = (guint)CLAMP(ceilf(fabsf(edge.bounds[3] - edge.bounds[1]) / LF_WATER_RENDERER_SHADED_SPACING),
		                  1.0f, 200.0f);
		if (!lrg_water_surface_add_grid(self->shaded, edge.bounds[0], edge.bounds[1], edge.bounds[2],
		                                edge.bounds[3], y, cx, cz, edge_foam, &edge, error))
			return FALSE;
	}
	return TRUE;
}

LrgWaterSurface *
lf_water_renderer_get_shaded(LfWaterRenderer *self)
{
	g_return_val_if_fail(LF_IS_WATER_RENDERER(self), NULL);
	return self->shaded;
}

/* the session's water: the motor's, else its collision world's planes */
static LfWater *
session_water(
	LfWaterRenderer *self,
	LfSession       *session
){
	LfPlayerMotor *motor;
	LfWater *water;

	motor = lf_session_get_player_motor(session);
	if (motor == NULL)
		return NULL;
	water = lf_player_motor_get_water(motor);
	if (water == NULL) {
		if (lf_player_motor_get_collision_world(motor) == NULL)
			return NULL;
		if (self->scratch == NULL)
			self->scratch = lf_water_new();
		lf_collision_world_fill_water(lf_player_motor_get_collision_world(motor), self->scratch);
		water = self->scratch;
	}
	return water;
}

void
lf_water_renderer_draw_session_from(
	LfWaterRenderer *self,
	LfSession       *session,
	const gfloat    *eye
){
	g_autoptr(GError) error = NULL;
	LfWater *water;
	gint look;

	g_return_if_fail(LF_IS_WATER_RENDERER(self));
	g_return_if_fail(LF_IS_SESSION(session));

	g_object_get(lf_session_get_config(session), "video-water", &look, NULL);
	if (eye == NULL || look != LF_WATER_LOOK_SHADER) {
		lf_water_renderer_draw_session(self, session);
		return;
	}
	water = session_water(self, session);
	if (water == NULL || lf_water_get_region_count(water) == 0)
		return;
	if (self->shaded == NULL || water != self->shaded_from || water_signature(water) != self->shaded_signature) {
		if (!lf_water_renderer_build_shaded(self, water, &error)) {
			g_warning("water renderer: %s", error->message);
			lf_water_renderer_draw_session(self, session);
			return;
		}
	}
	/* the room so far, for the reflection and the refraction */
	(void)lrg_water_surface_capture_scene(self->shaded);
	if (!lrg_water_surface_draw(self->shaded, eye, (gfloat)fmod(lf_session_get_time(session), 3600.0)))
		lf_water_renderer_draw_session(self, session);
}

void
lf_water_renderer_draw_session(
	LfWaterRenderer *self,
	LfSession       *session
){
	LfPlayerMotor *motor;
	LfWorld *world;
	LfLocation *location;
	LfWater *water;
	gint archive;

	g_return_if_fail(LF_IS_WATER_RENDERER(self));
	g_return_if_fail(LF_IS_SESSION(session));

	/* the motor's water, else the water planes of its collision world */
	motor = lf_session_get_player_motor(session);
	if (motor == NULL)
		return;
	water = lf_player_motor_get_water(motor);
	if (water == NULL) {
		if (lf_player_motor_get_collision_world(motor) == NULL)
			return;
		if (self->scratch == NULL)
			self->scratch = lf_water_new();
		lf_collision_world_fill_water(lf_player_motor_get_collision_world(motor), self->scratch);
		water = self->scratch;
	}
	archive = LF_WATER_RENDERER_DEFAULT_ARCHIVE;
	world = lf_session_get_world(session);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	if (location != NULL) {
		LfClimateSettings climate;

		lf_location_get_climate_settings(location, &climate);
		if (climate.ground_archive > 0)
			archive = climate.ground_archive;
	}
	lf_water_renderer_draw(self, water, lf_session_get_assets(session), archive,
	                       lf_session_get_time(session));
}

gfloat
lf_water_renderer_get_underwater_alpha(
	LfWaterRenderer *self,
	LfWater         *water,
	const gfloat    *eye
){
	g_return_val_if_fail(LF_IS_WATER_RENDERER(self), 0.0f);
	g_return_val_if_fail(eye != NULL, 0.0f);

	if (water == NULL)
		return 0.0f;
	return lf_water_get_fog_factor(water, eye) * FOG_ALPHA;
}

void
lf_water_renderer_draw_underwater(
	LfWaterRenderer *self,
	LfWater         *water,
	const gfloat    *eye,
	gint             width,
	gint             height
){
	GrlColor colour;
	gfloat alpha;

	g_return_if_fail(LF_IS_WATER_RENDERER(self));
	g_return_if_fail(eye != NULL);

	alpha = lf_water_renderer_get_underwater_alpha(self, water, eye);
	if (alpha <= 0.0f || width <= 0 || height <= 0)
		return;
	colour.r = FOG_R;
	colour.g = FOG_G;
	colour.b = FOG_B;
	colour.a = (guint8)(CLAMP(alpha, 0.0f, 1.0f) * 255.0f);
	grl_draw_rectangle(0, 0, width, height, &colour);
}

/*
 * flush_batch:
 * Draws whatever rlgl has queued.  graylib exposes no flush, but a
 * change of blend mode flushes (raylib's rlSetBlendMode), so switching
 * away from alpha blending and back does it and leaves alpha blending
 * on, as before.
 */
static void
flush_batch(void)
{
	grl_draw_begin_blend_mode(GRL_BLEND_ADDITIVE);
	grl_draw_begin_blend_mode(GRL_BLEND_ALPHA);
}

void
lf_water_renderer_draw_underwater_3d(
	LfWaterRenderer *self,
	LfWater         *water,
	const gfloat    *eye
){
	GrlColor colour;
	GrlVector3 centre;
	gfloat alpha;

	g_return_if_fail(LF_IS_WATER_RENDERER(self));
	g_return_if_fail(eye != NULL);

	alpha = lf_water_renderer_get_underwater_alpha(self, water, eye);
	if (alpha <= 0.0f)
		return;
	colour.r = FOG_R;
	colour.g = FOG_G;
	colour.b = FOG_B;
	colour.a = (guint8)(CLAMP(alpha, 0.0f, 1.0f) * 255.0f);
	centre.x = eye[0];
	centre.y = eye[1];
	centre.z = eye[2];

	/* the box's inside faces cover the view; nothing hides them.  The
	 * cube goes through rlgl's batch, so the batch is flushed before the
	 * state changes and again before they are undone */
	flush_batch();
	grl_rlgl_disable_depth_test();
	grl_rlgl_disable_backface_culling();
	grl_draw_cube(&centre, UNDERWATER_BOX, UNDERWATER_BOX, UNDERWATER_BOX, &colour);
	flush_batch();
	grl_rlgl_enable_backface_culling();
	grl_rlgl_enable_depth_test();
}

void
lf_water_renderer_release_gpu(LfWaterRenderer *self)
{
	g_return_if_fail(LF_IS_WATER_RENDERER(self));

	if (self->batch != NULL)
		lrg_static_batch_unload(self->batch);
	if (self->shaded != NULL)
		lrg_water_surface_release_gpu(self->shaded);
}

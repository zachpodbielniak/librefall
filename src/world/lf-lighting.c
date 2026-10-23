/*
 * lf-lighting.c - ambient, sun, torch and point lights of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/Game/PlayerAmbientLight.cs
 * (UpdateAmbientLight, CalcDaytimeAmbientLight, ChangeAmbientLight),
 * Game/SunlightManager.cs, Game/EnablePlayerTorch.cs, Internal/
 * DaggerfallLight.cs (city lights follow IsCityLightsOn) and
 * Game/PlayerEnterExit.cs (castle block and special area checks).
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * The rules (U4.6) are headless: lf_lighting_update() follows the
 * session's world each tick and keeps the ambient colour, the sun or
 * moon, the torch and the point lights of the active space (copied from
 * the scene light records the builders made, in engine space).  Drawing
 * mirrors that state into a libregnum LrgLightSet between
 * lf_lighting_begin_draw() and lf_lighting_end_draw(): its GLSL 330
 * shader lights the model batches and the terrain (they ask
 * lf_lighting_get_draw_shader()), and binding the set lights every
 * LrgBillboardBatch on the CPU.  Numbers come from
 * data/tables/lighting.yaml.  See docs/world/lighting.org.
 *
 * M5 (U5.2b block): the player's Light or Mage Light spell
 * (lf_effects_get_spell_light()) is a second dynamic point light like
 * the torch.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-b-private.h"
#include "world/lf-lighting-private.h"
#include "world/lf-sky-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

/* the table holding every number below */
#define TABLE "lighting"

/* scene data key of the lighting zones (GArray of Zone) */
#define ZONES_KEY "lf-lighting-zones"

/* M14 (U14.1): scene data key of an interior's windows (GArray of
 * gfloat: centre xyz, normal xyz per window) */
#define WINDOWS_KEY "lf-lighting-windows"

/* the most window lights an interior lights by day */
#define MAX_WINDOW_LIGHTS (24)

/* clustered lights: layer height (a dungeon storey) and layers */
#define CLUSTER_LAYER_HEIGHT (4.0f)
#define CLUSTER_LAYERS       (6)
#define CLUSTER_SLOTS        (32)
#define CLUSTER_CELLS        (64)

/* the near plane the shadow cascades start at (raylib's 3D near plane
 * is closer; nothing that near needs a sharp shadow) */
#define SHADOW_NEAR          (0.05f)

/* frames a shadow pass with an unchanged light and camera is reused */
#define SHADOW_REFRESH_FRAMES (8)

/* the environment variable that switches lighting off (debug) */
#define DISABLE_ENV "LIBREFALL_NO_LIGHTING"

/* the light flats' archive */
#define LIGHT_FLAT_ARCHIVE (210)

/* one lighting zone of a dungeon scene (engine X/Z rectangle) */
typedef struct {
	LfLightingZoneKind kind;
	gfloat             min_x;
	gfloat             min_z;
	gfloat             max_x;
	gfloat             max_z;
} Zone;

/*
 * Params:
 * The numbers of data/tables/lighting.yaml, read once per process.  A
 * missing table leaves the neutral fallbacks (white light, no change
 * from the unlit M3 look) after one warning.
 */
typedef struct {
	gfloat dungeon[3];
	gfloat castle[3];
	gfloat special[3];
	gfloat interior_day[3];
	gfloat interior_night[3];
	gfloat ambient_only_day[3];
	gfloat ambient_only_night[3];
	gfloat exterior_noon[3];
	gfloat exterior_night[3];
	gfloat fade_seconds;
	gfloat exposure;
	gfloat sun_color[3];
	gfloat sun_intensity;
	gfloat moon_color[3];
	gfloat moon_intensity;
	gfloat moon_direction[3];
	gfloat torch_color[3];
	gfloat torch_intensity;
	gfloat torch_item_intensity;
	gfloat dungeon_color[3];
	gfloat dungeon_intensity;
	gfloat dungeon_radius_scale;
	gfloat merge_distance;
	gfloat dungeon_flat_radius;
	gfloat interior_radius;
	gfloat interior_intensity;
	gfloat city_radius;
	gfloat city_intensity;
	gfloat light_limit;
	gfloat grid_cell;
	guint  grid_cells;
	gfloat window_day[3];
	gfloat window_night[3];
} Params;

struct _LfLighting {
	GObject      parent_instance;

	LfConfig    *config;
	GArray      *lights;          /* LfSceneLight of the active space, engine space */
	gfloat       ambient[3];
	gboolean     sun_on;
	gfloat       sun_direction[3];
	gfloat       sun_color[3];
	gboolean     torch_on;
	gfloat       torch_position[3];
	gfloat       torch_color[3];
	gfloat       torch_radius;
	gfloat       torch_intensity;
	gfloat       torch_flicker;   /* M14 (U14.5): the handheld flame, 1 = steady */
	gboolean     enabled;

	/* what the lights were copied from (identity only, never used) */
	LfSpace      space;
	gconstpointer source;         /* the scene of a dungeon or interior */
	guint64      signature;       /* scene, light count, origins, city lights */
	gboolean     have_source;

	/* ambient fade inside dungeons (PlayerAmbientLight.ChangeAmbientLight) */
	gfloat       target[3];
	gfloat       fade_from[3];
	gfloat       fade_progress;   /* 1: done */

	/* M12 (U12.5): a delve's darkness affix (1: none) */
	gfloat       dungeon_scale;

	/* presentation */
	LrgLightSet *light_set;
	gboolean     gpu_dirty;       /* point lights changed since the upload */
	gboolean     gpu_used;        /* the shader exists (needs release_gpu) */
	guint        torch_id;
	gboolean     drawing;

	/* M5 (U5.2b): the player's Light / Mage Light spell */
	gboolean     spell_on;
	gfloat       spell_position[3];
	gfloat       spell_color[3];
	gfloat       spell_radius;
	gfloat       spell_intensity;
	guint        spell_id;
	/* M5 (U5.3): transient spell lights (missiles, impacts, the casting
	 * hand), replaced every tick by lf_lighting_set_cast_lights() */
	GArray      *cast_lights;    /* LfSceneLight, engine space */
	GArray      *cast_ids;       /* guint light set ids of the last upload */

	/* window emission of the space (MaterialReader window styles) */
	gfloat        window[3];

	/* distance fog (DFU WeatherManager) */
	LfFogWeather  fog_weather;
	LfFogSettings fog;            /* resolved by the last update */

	/* M14 (U14.1): shadows, air, clusters, interior rules */
	LrgShadowRenderer *shadows;
	gboolean      synced;         /* the light set got this frame's lights */
	gboolean      shadow_pass;    /* between begin/end_shadow_pass */
	gfloat        sun_height;     /* sine of the sun's elevation, -1 at night */
	gboolean      sun_is_sun;     /* the directional light is the sun (not the moon) */
	gfloat        candle_scale;   /* multiplier of the space's own lights */
	gfloat        uploaded_candle_scale;
	LfInteriorLight interior;     /* the interior rules' answer */
	GArray       *window_ids;     /* guint light set ids of the window lights */
	gboolean      clustered;      /* video.clustered-lights as applied */
	LfScene      *scene;          /* the interior's scene (windows), not owned */
	LfFogSettings fog_override;   /* M14 (U14.6): Better Ambience's dungeon fog */
	gboolean      fog_override_set;
};

G_DEFINE_FINAL_TYPE(LfLighting, lf_lighting, G_TYPE_OBJECT)

/* the shader of the lighting between begin_draw and end_draw (or the
 * caster shader during a shadow pass) */
static GrlShader *draw_shader = NULL;

/* M14: TRUE between lf_lighting_begin_shadow_pass() and its end */
static gboolean in_shadow_pass = FALSE;

/* gaps G8: the renderer of the open pass, and video.billboard-shadows */
static LrgShadowRenderer *pass_renderer = NULL;
static gboolean billboard_shadows_on = TRUE;

/* gaps G8: the entity layer's batches noted this frame, and the ones the
 * passes of this frame cast (last frame's notes) */
static GPtrArray *actors_noted = NULL;
static GPtrArray *actors_casting = NULL;

/* =========================================================================
 * Table
 * ========================================================================= */

static Params params;
static gsize params_once = 0;

/* a number of the table, @fallback when missing */
static gfloat
table_number(
	const gchar *path,
	gfloat       fallback
){
	gdouble value;

	if (!lf_tables_lookup_double(lf_tables_get_default(), TABLE, path, &value))
		return fallback;
	return (gfloat)value;
}

/* a colour (or vector) of three numbers, each @fallback when missing */
static void
table_rgb(
	const gchar *path,
	gfloat      *out,
	gfloat       fallback
){
	guint k;

	for (k = 0; k < 3; k++) {
		g_autofree gchar *item = NULL;

		item = g_strdup_printf("%s/%u", path, k);
		out[k] = table_number(item, fallback);
	}
}

/* loads Params once; neutral values without the table */
static const Params *
get_params(void)
{
	if (g_once_init_enter(&params_once)) {
		Params *p;

		p = &params;
		if (!lf_tables_has_table(lf_tables_get_default(), TABLE))
			g_warning("lighting: no '%s' table; everything is lit white", TABLE);

		table_rgb("ambient/dungeon", p->dungeon, 1.0f);
		table_rgb("ambient/castle", p->castle, 1.0f);
		table_rgb("ambient/special-area", p->special, 1.0f);
		table_rgb("ambient/interior-day", p->interior_day, 1.0f);
		table_rgb("ambient/interior-night", p->interior_night, 1.0f);
		table_rgb("ambient/interior-ambient-only-day", p->ambient_only_day, 1.0f);
		table_rgb("ambient/interior-ambient-only-night", p->ambient_only_night, 1.0f);
		table_rgb("ambient/exterior-noon", p->exterior_noon, 1.0f);
		table_rgb("ambient/exterior-night", p->exterior_night, 1.0f);
		p->fade_seconds = table_number("ambient/fade-seconds", 0.0f);
		p->exposure = table_number("exterior/exposure", 1.0f);
		table_rgb("sun/color", p->sun_color, 0.0f);
		p->sun_intensity = table_number("sun/intensity", 0.0f);
		table_rgb("moon/color", p->moon_color, 0.0f);
		p->moon_intensity = table_number("moon/intensity", 0.0f);
		table_rgb("moon/direction", p->moon_direction, 0.0f);
		if (p->moon_direction[0] == 0.0f && p->moon_direction[1] == 0.0f &&
		    p->moon_direction[2] == 0.0f)
			p->moon_direction[1] = -1.0f;
		table_rgb("torch/color", p->torch_color, 1.0f);
		p->torch_intensity = table_number("torch/intensity", 1.0f);
		p->torch_item_intensity = table_number("torch/item-intensity", 1.0f);
		table_rgb("dungeon-light/color", p->dungeon_color, 1.0f);
		p->dungeon_intensity = table_number("dungeon-light/intensity", 1.0f);
		p->dungeon_radius_scale = table_number("dungeon-light/radius-scale", 1.0f);
		p->merge_distance = table_number("dungeon-light/merge-distance", 0.0f);
		p->dungeon_flat_radius = table_number("dungeon-light/flat-radius", 5.0f);
		p->interior_radius = table_number("interior-light/radius", 10.0f);
		p->interior_intensity = table_number("interior-light/intensity", 1.0f);
		p->city_radius = table_number("city-light/radius", 18.0f);
		p->city_intensity = table_number("city-light/intensity", 1.0f);
		p->light_limit = MAX(table_number("shading/light-limit", 0.0f), 0.0f);
		p->grid_cell = table_number("shading/grid-cell", 8.0f);
		p->grid_cells = (guint)CLAMP(table_number("shading/grid-cells", 128.0f), 0.0f,
		                             (gfloat)LRG_LIGHT_SET_GRID_MAX_CELLS);
		if (p->grid_cell <= 0.0f || p->grid_cells < 2)
			p->grid_cells = 0;
		{
			gfloat intensity;
			guint k;

			table_rgb("windows/day-color", p->window_day, 0.0f);
			intensity = table_number("windows/day-intensity", 0.0f);
			for (k = 0; k < 3; k++)
				p->window_day[k] *= intensity;
			table_rgb("windows/night-color", p->window_night, 0.0f);
			intensity = table_number("windows/night-intensity", 0.0f);
			for (k = 0; k < 3; k++)
				p->window_night[k] *= intensity;
		}

		g_once_init_leave(&params_once, 1);
	}
	return &params;
}

/*
 * flat_color:
 * The flame colour of light flat @record: its kind from `flats/<record>`
 * (or `flat-default`), then `colors/<kind>`.  FALSE for "out" flats.
 */
static gboolean
flat_color(
	gint    record,
	gfloat *out
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *kind = NULL;
	g_autofree gchar *color_path = NULL;

	path = g_strdup_printf("flats/%d", record);
	if (record >= 0)
		kind = lf_tables_lookup_string(lf_tables_get_default(), TABLE, path);
	if (kind == NULL)
		kind = lf_tables_lookup_string(lf_tables_get_default(), TABLE, "flat-default");
	if (kind == NULL)
		kind = g_strdup("lamp");
	if (g_strcmp0(kind, "out") == 0)
		return FALSE;

	color_path = g_strdup_printf("colors/%s", kind);
	table_rgb(color_path, out, 1.0f);
	return TRUE;
}

/* =========================================================================
 * Builder helpers (lf-lighting-private.h)
 * ========================================================================= */

gboolean
lf_lighting_describe_flat(
	LfLightingContext  context,
	gint               record,
	LfSceneLight      *out
){
	const Params *p;

	g_return_val_if_fail(out != NULL, FALSE);

	p = get_params();
	memset(out, 0, sizeof(*out));
	out->kind = LF_SCENE_LIGHT_KIND_FLAT;
	out->texture_archive = LIGHT_FLAT_ARCHIVE;
	out->texture_record = record;
	if (!flat_color(record, out->color))
		return FALSE;

	switch (context) {
	case LF_LIGHTING_CONTEXT_DUNGEON:
		out->radius = p->dungeon_flat_radius;
		out->intensity = p->dungeon_intensity;
		break;
	case LF_LIGHTING_CONTEXT_INTERIOR:
		out->radius = p->interior_radius;
		out->intensity = p->interior_intensity;
		break;
	case LF_LIGHTING_CONTEXT_EXTERIOR:
	default:
		out->radius = p->city_radius;
		out->intensity = p->city_intensity;
		break;
	}
	return TRUE;
}

void
lf_lighting_describe_rdb_light(
	guint          radius,
	LfSceneLight  *out
){
	const Params *p;

	g_return_if_fail(out != NULL);

	p = get_params();
	memset(out, 0, sizeof(*out));
	out->kind = LF_SCENE_LIGHT_KIND_MARKER;
	out->texture_archive = -1;
	out->texture_record = -1;
	memcpy(out->color, p->dungeon_color, sizeof(out->color));
	out->intensity = p->dungeon_intensity;

	/* RDBLayout.AddLight: range = radius x GlobalScale x 3; a zero radius
	 * still gives the flat reach rather than an invisible light */
	out->radius = (gfloat)radius * LF_WORLD_SCALE * p->dungeon_radius_scale;
	if (out->radius <= 0.0f)
		out->radius = p->dungeon_flat_radius;
}

gfloat
lf_lighting_get_merge_distance(void)
{
	return get_params()->merge_distance;
}

void
lf_lighting_scene_add_zone(
	LfScene            *scene,
	LfLightingZoneKind  kind,
	gfloat              min_x,
	gfloat              min_z,
	gfloat              max_x,
	gfloat              max_z
){
	GArray *zones;
	Zone zone;

	g_return_if_fail(LF_IS_SCENE(scene));

	zones = (GArray *)g_object_get_data(G_OBJECT(scene), ZONES_KEY);
	if (zones == NULL) {
		zones = g_array_new(FALSE, FALSE, sizeof(Zone));
		g_object_set_data_full(G_OBJECT(scene), ZONES_KEY, zones,
		                       (GDestroyNotify)g_array_unref);
	}
	zone.kind = kind;
	zone.min_x = MIN(min_x, max_x);
	zone.max_x = MAX(min_x, max_x);
	zone.min_z = MIN(min_z, max_z);
	zone.max_z = MAX(min_z, max_z);
	g_array_append_val(zones, zone);
}

gboolean
lf_lighting_scene_find_zone(
	LfScene            *scene,
	gfloat              x,
	gfloat              z,
	LfLightingZoneKind *kind
){
	GArray *zones;
	guint i;

	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);

	zones = (GArray *)g_object_get_data(G_OBJECT(scene), ZONES_KEY);
	if (zones == NULL)
		return FALSE;
	for (i = 0; i < zones->len; i++) {
		const Zone *zone;

		zone = &g_array_index(zones, Zone, i);
		if (x >= zone->min_x && x <= zone->max_x && z >= zone->min_z && z <= zone->max_z) {
			if (kind != NULL)
				*kind = zone->kind;
			return TRUE;
		}
	}
	return FALSE;
}

GrlShader *
lf_lighting_get_draw_shader(void)
{
	return draw_shader;
}

gboolean
lf_lighting_is_shadow_pass(void)
{
	return in_shadow_pass;
}

LrgShadowRenderer *
lf_lighting_get_pass_renderer(void)
{
	return in_shadow_pass ? pass_renderer : NULL;
}

gboolean
lf_lighting_get_billboard_shadows(void)
{
	return billboard_shadows_on;
}

void
lf_lighting_billboard_actor(LrgBillboardBatch *batch)
{
	g_return_if_fail(LRG_IS_BILLBOARD_BATCH(batch));

	lrg_billboard_batch_set_receive_shadows(batch, billboard_shadows_on);
	if (!billboard_shadows_on || in_shadow_pass)
		return;
	if (actors_noted == NULL)
		actors_noted = g_ptr_array_new_with_free_func(g_object_unref);
	/* a VR frame draws the world twice */
	if (!g_ptr_array_find(actors_noted, batch, NULL))
		g_ptr_array_add(actors_noted, g_object_ref(batch));
}

void
lf_lighting_billboard_receiver(LrgBillboardBatch *batch)
{
	g_return_if_fail(LRG_IS_BILLBOARD_BATCH(batch));

	lrg_billboard_batch_set_receive_shadows(batch, billboard_shadows_on);
}

void
lf_lighting_draw_actor_shadows(const gfloat *eye)
{
	GrlVector3 camera;
	guint i;

	g_return_if_fail(eye != NULL);

	if (!in_shadow_pass || pass_renderer == NULL || !billboard_shadows_on ||
	    actors_casting == NULL)
		return;
	camera.x = eye[0];
	camera.y = eye[1];
	camera.z = eye[2];
	for (i = 0; i < actors_casting->len; i++)
		lrg_billboard_batch_draw_shadow((LrgBillboardBatch *)g_ptr_array_index(actors_casting, i),
		                                pass_renderer, &camera);
}

guint
lf_lighting_get_actor_caster_count(void)
{
	return actors_casting != NULL ? actors_casting->len : 0;
}

/*
 * rotate_actor_casters:
 * A frame begins: last frame's notes become this frame's casters (the
 * entity layers draw after the shadow passes, so they cast one frame
 * late), and the notes start empty.
 */
static void
rotate_actor_casters(void)
{
	g_clear_pointer(&actors_casting, g_ptr_array_unref);
	actors_casting = actors_noted;
	actors_noted = NULL;
}

/* --- M14 (U14.1): the windows of interiors --- */

void
lf_lighting_scene_add_window(
	LfScene      *scene,
	const gfloat *centre,
	const gfloat *normal
){
	GArray *windows;

	g_return_if_fail(LF_IS_SCENE(scene));
	g_return_if_fail(centre != NULL && normal != NULL);

	windows = (GArray *)g_object_get_data(G_OBJECT(scene), WINDOWS_KEY);
	if (windows == NULL) {
		windows = g_array_new(FALSE, FALSE, sizeof(gfloat));
		g_object_set_data_full(G_OBJECT(scene), WINDOWS_KEY, windows,
		                       (GDestroyNotify)g_array_unref);
	}
	g_array_append_vals(windows, centre, 3);
	g_array_append_vals(windows, normal, 3);
}

guint
lf_lighting_scene_get_window_count(LfScene *scene)
{
	GArray *windows;

	g_return_val_if_fail(LF_IS_SCENE(scene), 0);

	windows = (GArray *)g_object_get_data(G_OBJECT(scene), WINDOWS_KEY);
	return windows != NULL ? windows->len / 6 : 0;
}

gboolean
lf_lighting_scene_get_window(
	LfScene *scene,
	guint    index,
	gfloat  *out_centre,
	gfloat  *out_normal
){
	GArray *windows;

	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);

	windows = (GArray *)g_object_get_data(G_OBJECT(scene), WINDOWS_KEY);
	if (windows == NULL || index >= windows->len / 6)
		return FALSE;
	if (out_centre != NULL)
		memcpy(out_centre, &g_array_index(windows, gfloat, index * 6), 3 * sizeof(gfloat));
	if (out_normal != NULL)
		memcpy(out_normal, &g_array_index(windows, gfloat, index * 6 + 3), 3 * sizeof(gfloat));
	return TRUE;
}

void
lf_lighting_window_lights(
	LfScene               *scene,
	const LfInteriorLight *rules,
	GArray                *out_lights
){
	gfloat min[3];
	gfloat max[3];
	gfloat middle[3] = { 0.0f, 0.0f, 0.0f };
	guint count;
	guint i;
	guint k;

	g_return_if_fail(LF_IS_SCENE(scene));
	g_return_if_fail(rules != NULL && out_lights != NULL);

	g_array_set_size(out_lights, 0);
	if (!rules->windows)
		return;
	/* the room's middle decides which side of a window is inside */
	lf_scene_get_bounds(scene, min, max);
	for (k = 0; k < 3; k++)
		middle[k] = (min[k] + max[k]) * 0.5f;
	count = MIN(lf_lighting_scene_get_window_count(scene), MAX_WINDOW_LIGHTS);
	for (i = 0; i < count; i++) {
		LfSceneLight light;
		gfloat centre[3];
		gfloat normal[3];
		gfloat to_middle;

		lf_lighting_scene_get_window(scene, i, centre, normal);
		to_middle = 0.0f;
		for (k = 0; k < 3; k++)
			to_middle += normal[k] * (middle[k] - centre[k]);
		memset(&light, 0, sizeof(light));
		light.kind = LF_SCENE_LIGHT_KIND_MARKER;
		/* a metre inside the glass, toward the room */
		for (k = 0; k < 3; k++) {
			light.position[k] = centre[k] + normal[k] * (to_middle >= 0.0f ? 1.0f : -1.0f);
			light.color[k] = rules->window_rgb[k];
		}
		light.radius = rules->window_radius;
		light.intensity = 1.0f;
		light.texture_archive = -1;
		light.texture_record = -1;
		g_array_append_val(out_lights, light);
	}
}

/* =========================================================================
 * Object
 * ========================================================================= */

static void
lf_lighting_dispose(GObject *object)
{
	LfLighting *self;

	self = LF_LIGHTING(object);
	if (self->drawing)
		lf_lighting_end_draw(self);

	/* the shader can only be unloaded with the window's context: a
	 * lighting dropped without release_gpu() leaks it rather than
	 * calling into a dead context */
	if (self->light_set != NULL && self->gpu_used) {
		g_warning("lighting: disposed without lf_lighting_release_gpu(); the shader leaks");
		self->light_set = NULL;
	}
	g_clear_object(&self->light_set);
	g_clear_object(&self->shadows);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_lighting_parent_class)->dispose(object);
}

static void
lf_lighting_finalize(GObject *object)
{
	LfLighting *self;

	self = LF_LIGHTING(object);
	g_array_unref(self->lights);
	g_array_unref(self->cast_lights);
	g_array_unref(self->cast_ids);
	g_array_unref(self->window_ids);

	G_OBJECT_CLASS(lf_lighting_parent_class)->finalize(object);
}

static void
lf_lighting_class_init(LfLightingClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_lighting_dispose;
	object_class->finalize = lf_lighting_finalize;
}

static void
lf_lighting_init(LfLighting *self)
{
	const gchar *env;
	guint i;

	self->lights = g_array_new(FALSE, FALSE, sizeof(LfSceneLight));
	self->cast_lights = g_array_new(FALSE, FALSE, sizeof(LfSceneLight));
	self->cast_ids = g_array_new(FALSE, FALSE, sizeof(guint));
	self->dungeon_scale = 1.0f;
	self->window_ids = g_array_new(FALSE, FALSE, sizeof(guint));
	self->candle_scale = 1.0f;
	self->uploaded_candle_scale = 1.0f;
	self->sun_height = -1.0f;
	for (i = 0; i < 3; i++) {
		self->ambient[i] = 1.0f;
		self->target[i] = 1.0f;
		self->fade_from[i] = 1.0f;
		self->sun_direction[i] = 0.0f;
		self->sun_color[i] = 0.0f;
		self->torch_position[i] = 0.0f;
		self->torch_color[i] = 0.0f;
	}
	self->sun_direction[1] = -1.0f;
	self->sun_on = FALSE;
	self->torch_on = FALSE;
	self->torch_radius = 0.0f;
	self->torch_intensity = 0.0f;
	self->torch_flicker = 1.0f;
	self->fade_progress = 1.0f;
	self->space = LF_SPACE_NONE;
	self->have_source = FALSE;
	self->gpu_dirty = TRUE;
	self->torch_id = LRG_LIGHT_SET_INVALID_LIGHT;
	self->fog_weather = LF_FOG_WEATHER_SUNNY;
	self->spell_on = FALSE;
	self->spell_id = LRG_LIGHT_SET_INVALID_LIGHT;

	/* debug switch: LIBREFALL_NO_LIGHTING=1 draws everything unlit */
	env = g_getenv(DISABLE_ENV);
	self->enabled = !(env != NULL && env[0] != '\0' && g_strcmp0(env, "0") != 0);
}

LfLighting *
lf_lighting_new(LfConfig *config)
{
	LfLighting *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	self = (LfLighting *)g_object_new(LF_TYPE_LIGHTING, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	return self;
}

/* =========================================================================
 * Rules
 * ========================================================================= */

/* a double option of the configuration */
static gdouble
config_double(
	LfLighting  *self,
	const gchar *name
){
	gdouble value;

	value = 1.0;
	g_object_get(self->config, name, &value, NULL);
	return value;
}

/* mixes one 64-bit value into a running hash (splitmix64 finalizer) */
static guint64
mix(
	guint64 hash,
	guint64 value
){
	guint64 z;

	z = hash + value + G_GUINT64_CONSTANT(0x9e3779b97f4a7c15);
	z = (z ^ (z >> 30)) * G_GUINT64_CONSTANT(0xbf58476d1ce4e5b9);
	z = (z ^ (z >> 27)) * G_GUINT64_CONSTANT(0x94d049bb133111eb);
	return z ^ (z >> 31);
}

/* the bits of a float, for hashing */
static guint64
float_bits(gfloat value)
{
	guint32 bits;

	memcpy(&bits, &value, sizeof(bits));
	return (guint64)bits;
}

/* appends every light of @scene moved by @origin */
static void
copy_scene_lights(
	LfLighting   *self,
	LfScene      *scene,
	const gfloat *origin
){
	guint count;
	guint i;

	count = lf_scene_get_light_count(scene);
	for (i = 0; i < count; i++) {
		LfSceneLight light;
		guint k;

		light = *lf_scene_get_light(scene, i);
		for (k = 0; k < 3; k++)
			light.position[k] += origin[k];
		g_array_append_val(self->lights, light);
	}
}

/*
 * sync_lights:
 * Inside, the one scene's records (engine space already).  Outside, the
 * records of every loaded pixel scene moved to its anchor, but only
 * while the city lights are on (DaggerfallLight).  The copy is redone
 * when what it came from changes: the scene, its light count, a pixel
 * appearing or leaving, the floating origin, the city lights switching.
 */
static void
sync_lights(
	LfLighting  *self,
	LfWorld     *world,
	LfSpace      space,
	gboolean     city_lights
){
	static const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
	LfScene *scene;
	LfOverworld *overworld;
	guint64 signature;

	scene = lf_world_get_scene(world);
	overworld = lf_world_get_overworld(world);
	signature = mix(0, (guint64)space);

	if (space == LF_SPACE_DUNGEON || space == LF_SPACE_INTERIOR) {
		if (scene != NULL)
			signature = mix(signature, (guint64)lf_scene_get_light_count(scene));
		if (self->have_source && self->space == space && self->source == scene &&
		    self->signature == signature)
			return;
		g_array_set_size(self->lights, 0);
		if (scene != NULL)
			copy_scene_lights(self, scene, zero);
		self->source = scene;
	} else if (space == LF_SPACE_EXTERIOR && overworld != NULL) {
		g_autoptr(GArray) pixels = NULL;
		guint64 sum;
		guint i;

		/* order-free signature of the loaded pixels */
		pixels = lf_overworld_list_pixels(overworld);
		sum = 0;
		for (i = 0; i < pixels->len; i++) {
			const LfMapPixel *pixel;
			LfScene *pixel_scene;
			gfloat origin[3];
			guint64 h;

			pixel = &g_array_index(pixels, LfMapPixel, i);
			pixel_scene = lf_overworld_get_pixel_scene(overworld, pixel->x, pixel->y);
			if (pixel_scene == NULL ||
			    !lf_overworld_get_pixel_scene_origin(overworld, pixel->x, pixel->y, origin))
				continue;
			h = mix(0, (guint64)GPOINTER_TO_SIZE(pixel_scene));
			h = mix(h, (guint64)lf_scene_get_light_count(pixel_scene));
			h = mix(h, float_bits(origin[0]));
			h = mix(h, float_bits(origin[1]));
			h = mix(h, float_bits(origin[2]));
			sum += h;
		}
		signature = mix(mix(signature, sum), (guint64)city_lights);
		if (self->have_source && self->space == space && self->signature == signature)
			return;

		g_array_set_size(self->lights, 0);
		for (i = 0; city_lights && i < pixels->len; i++) {
			const LfMapPixel *pixel;
			LfScene *pixel_scene;
			gfloat origin[3];

			pixel = &g_array_index(pixels, LfMapPixel, i);
			pixel_scene = lf_overworld_get_pixel_scene(overworld, pixel->x, pixel->y);
			if (pixel_scene == NULL ||
			    !lf_overworld_get_pixel_scene_origin(overworld, pixel->x, pixel->y, origin))
				continue;
			copy_scene_lights(self, pixel_scene, origin);
		}
		self->source = overworld;
	} else {
		if (self->have_source && self->space == space && self->signature == signature)
			return;
		g_array_set_size(self->lights, 0);
		self->source = NULL;
	}

	self->signature = signature;
	self->have_source = TRUE;
	self->gpu_dirty = TRUE;
	g_debug("lighting: %u point lights for space %d", self->lights->len, (gint)space);
}

/*
 * light_item_reach:
 * player-torch-from-items: the reach of the first light source the
 * player carries with condition left (DFU PlayerEntity.LightSource;
 * librefall has no "use" action for it yet, so carrying one lights it),
 * 0 without one.
 */
static gfloat
light_item_reach(LfSession *session)
{
	LfPlayer *player;
	LfItemCollection *items;
	guint count;
	guint i;

	player = lf_session_get_player(session);
	if (player == NULL)
		return 0.0f;
	items = lf_entity_get_items(LF_ENTITY(player));
	if (items == NULL)
		return 0.0f;

	count = lf_item_collection_get_count(items);
	for (i = 0; i < count; i++) {
		LfItem *item;
		guint n;

		item = lf_item_collection_get_item(items, i);
		if (item == NULL || lf_item_get_condition(item) <= 0)
			continue;
		for (n = 0; ; n++) {
			g_autofree gchar *index_path = NULL;
			g_autofree gchar *reach_path = NULL;
			gint64 template_index;
			gdouble reach;

			index_path = g_strdup_printf("light-items/%u/0", n);
			reach_path = g_strdup_printf("light-items/%u/1", n);
			if (!lf_tables_lookup_int(lf_tables_get_default(), TABLE, index_path,
			                          &template_index))
				break;
			if (template_index != (gint64)lf_item_get_template_index(item))
				continue;
			if (!lf_tables_lookup_double(lf_tables_get_default(), TABLE, reach_path, &reach))
				reach = (gdouble)LF_LIGHTING_TORCH_RADIUS;
			return (gfloat)reach;
		}
	}
	return 0.0f;
}

/* ambient of a dungeon at the player's feet (castle, special, plain) */
static void
dungeon_ambient(
	LfLighting   *self,
	LfScene      *scene,
	const gfloat *feet,
	gfloat       *out
){
	const Params *p;
	LfLightingZoneKind kind;
	gdouble scale;
	guint k;

	p = get_params();
	if (scene != NULL && lf_lighting_scene_find_zone(scene, feet[0], feet[2], &kind)) {
		memcpy(out, kind == LF_LIGHTING_ZONE_SPECIAL ? p->special : p->castle,
		       3 * sizeof(gfloat));
		return;
	}
	/* U8.7: above 1 brightens (the bright-dungeons built-in mod) */
	scale = CLAMP(config_double(self, "enhancements-dungeon-ambient-light-scale"), 0.0, 4.0);
	for (k = 0; k < 3; k++)
		out[k] = p->dungeon[k] * (gfloat)scale * self->dungeon_scale;
}

void
lf_lighting_update(
	LfLighting *self,
	LfSession  *session,
	gdouble     dt
){
	const Params *p;
	LfWorld *world;
	LfWorldTime *clock;
	LfSpace space;
	LfSpace previous_space;
	gconstpointer previous_source;
	gboolean first;
	gfloat feet[3];
	gfloat target[3];
	gfloat daylight;
	gfloat sunlight;
	gboolean night;
	gboolean city_lights;
	gboolean snap;
	gboolean from_items;
	gdouble torch_scale;
	gdouble night_scale;
	guint k;

	g_return_if_fail(LF_IS_LIGHTING(self));
	g_return_if_fail(LF_IS_SESSION(session));

	p = get_params();
	world = lf_session_get_world(session);
	space = world != NULL ? lf_world_get_space(world) : LF_SPACE_NONE;
	clock = lf_session_get_world_time(session);
	daylight = clock != NULL ? lf_world_time_get_daylight_scale(clock) : 1.0f;
	/* WeatherManager.SetSunlightScale: overcast, rain, storms and snow
	 * dim the sun (the session's #LfWeather, M8 travel lane) */
	sunlight = lf_session_get_weather(session) != NULL
	           ? lf_weather_get_sunlight_scale(lf_session_get_weather(session),
	                                           clock != NULL ? lf_world_time_get_season(clock)
	                                                         : LF_WORLD_SEASON_SUMMER)
	           : 1.0f;
	night = clock != NULL && lf_world_time_is_night(clock);
	city_lights = space == LF_SPACE_EXTERIOR && clock != NULL &&
	              lf_world_time_is_city_lights_on(clock);
	night_scale = CLAMP(config_double(self, "enhancements-night-ambient-light-scale"), 0.0, 1.0);
	lf_session_get_player_position(session, feet);

	/* --- 1. the point lights of the space --- */
	previous_space = self->space;
	previous_source = self->source;
	first = !self->have_source;
	if (world != NULL) {
		sync_lights(self, world, space, city_lights);
	} else if (self->lights->len > 0 || self->have_source) {
		g_array_set_size(self->lights, 0);
		self->have_source = FALSE;
		self->source = NULL;
		self->gpu_dirty = TRUE;
	}
	self->space = space;
	/* a new space (or another dungeon) starts at its own ambient */
	snap = first || space != previous_space || self->source != previous_source;

	/* M14: classic rules unless an interior says otherwise */
	{
		static const gfloat unused[3] = { 0.0f, 0.0f, 0.0f };

		lf_interior_lighting_rules(LF_INTERIOR_LIGHTING_CLASSIC, unused, 0.0f, 0.0f,
		                           &self->interior);
	}
	self->scene = (space == LF_SPACE_INTERIOR && world != NULL) ? lf_world_get_scene(world) : NULL;

	/* --- 2. ambient (PlayerAmbientLight.UpdateAmbientLight) --- */
	switch (space) {
	case LF_SPACE_DUNGEON:
		dungeon_ambient(self, lf_world_get_scene(world), feet, target);
		break;
	case LF_SPACE_INTERIOR: {
		gint mode;

		/* lit interiors use the classic levels, interiors without a light
		 * source DFU's ambient-lit levels (never black) */
		if (self->lights->len > 0)
			memcpy(target, night ? p->interior_night : p->interior_day, sizeof(target));
		else
			memcpy(target, night ? p->ambient_only_night : p->ambient_only_day, sizeof(target));
		/* M14 (U14.1): the interior lighting rules (classic: unchanged) */
		g_object_get(self->config, "video-interior-lighting", &mode, NULL);
		lf_interior_lighting_rules((LfInteriorLighting)mode, target, daylight, sunlight,
		                           &self->interior);
		memcpy(target, self->interior.ambient, sizeof(target));
		break;
	}
	case LF_SPACE_EXTERIOR:
		/* CalcDaytimeAmbientLight: lerp(night x scale, noon, daylight) */
		for (k = 0; k < 3; k++)
			target[k] = (p->exterior_night[k] * (gfloat)night_scale +
			             (p->exterior_noon[k] - p->exterior_night[k] * (gfloat)night_scale) *
			             daylight) * p->exposure;
		break;
	case LF_SPACE_NONE:
	default:
		target[0] = target[1] = target[2] = 1.0f;
		break;
	}

	/* M8 (U8.8): the colour preset's and colour.*-ambient-floor's least
	 * light in dungeons and at night (0, classic, changes nothing) */
	{
		g_autoptr(LfColourGrade) look = NULL;

		look = lf_colour_grade_new_from_config(self->config);
		lf_colour_grade_apply_floor(look, space, night, target);
	}

	/* ChangeAmbientLight: snap outside dungeons and on entering one,
	 * fade over FadeDuration when the target moves inside one */
	if (snap || space != LF_SPACE_DUNGEON || p->fade_seconds <= 0.0f) {
		memcpy(self->ambient, target, sizeof(self->ambient));
		memcpy(self->target, target, sizeof(self->target));
		self->fade_progress = 1.0f;
	} else {
		if (memcmp(target, self->target, sizeof(self->target)) != 0) {
			memcpy(self->fade_from, self->ambient, sizeof(self->fade_from));
			memcpy(self->target, target, sizeof(self->target));
			self->fade_progress = 0.0f;
		}
		if (self->fade_progress < 1.0f) {
			self->fade_progress = MIN(self->fade_progress +
			                          (gfloat)dt / p->fade_seconds, 1.0f);
			for (k = 0; k < 3; k++)
				self->ambient[k] = self->fade_from[k] +
				                   (self->target[k] - self->fade_from[k]) * self->fade_progress;
		}
	}

	/* M14: the space's own lights burn at the rules' strength */
	self->candle_scale = self->interior.candle_scale;
	if (fabsf(self->candle_scale - self->uploaded_candle_scale) > 0.01f)
		self->gpu_dirty = TRUE;

	/* --- 3. sun by day, a faint moon by night (exteriors only) --- */
	self->sun_on = FALSE;
	self->sun_is_sun = FALSE;
	self->sun_height = -1.0f;
	if (space == LF_SPACE_EXTERIOR && clock != NULL && daylight > 0.0f) {
		lf_world_time_get_sun_direction(clock, self->sun_direction);
		/* the light travels down from the sun: its height is -y */
		self->sun_height = -self->sun_direction[1];
		self->sun_is_sun = TRUE;
		for (k = 0; k < 3; k++)
			self->sun_color[k] = p->sun_color[k] * p->sun_intensity * daylight * sunlight *
			                     p->exposure;
		self->sun_on = TRUE;
	} else if (space == LF_SPACE_EXTERIOR && night && p->moon_intensity > 0.0f &&
	           night_scale > 0.0) {
		gfloat len;

		len = sqrtf(p->moon_direction[0] * p->moon_direction[0] +
		            p->moon_direction[1] * p->moon_direction[1] +
		            p->moon_direction[2] * p->moon_direction[2]);
		for (k = 0; k < 3; k++) {
			self->sun_direction[k] = p->moon_direction[k] / len;
			self->sun_color[k] = p->moon_color[k] * p->moon_intensity * (gfloat)night_scale;
		}
		self->sun_on = TRUE;
	}

	/* --- 4. the torch (EnablePlayerTorch) at the eye --- */
	torch_scale = CLAMP(config_double(self, "enhancements-player-torch-light-scale"), 0.0, 4.0);
	from_items = FALSE;
	g_object_get(self->config, "enhancements-player-torch-from-items", &from_items, NULL);
	self->torch_on = FALSE;
	self->torch_radius = 0.0f;
	if (from_items) {
		gfloat reach;

		reach = light_item_reach(session);
		if (reach > 0.0f && space != LF_SPACE_NONE) {
			self->torch_on = TRUE;
			self->torch_radius = reach * (gfloat)torch_scale;
			self->torch_intensity = p->torch_intensity * p->torch_item_intensity;
		}
	} else {
		self->torch_on = space == LF_SPACE_DUNGEON || city_lights ||
		                 (space == LF_SPACE_INTERIOR && self->lights->len == 0);
		self->torch_radius = LF_LIGHTING_TORCH_RADIUS * (gfloat)torch_scale;
		self->torch_intensity = p->torch_intensity;
	}
	/* outside, the torch gets the exposure the sun and ambient get, so a
	 * wall next to it is never brighter than at noon */
	if (space == LF_SPACE_EXTERIOR)
		self->torch_intensity *= p->exposure;
	if (self->torch_radius <= 0.0f)
		self->torch_on = FALSE;
	for (k = 0; k < 3; k++)
		self->torch_color[k] = self->torch_on ? p->torch_color[k] : 0.0f;
	self->torch_position[0] = feet[0];
	self->torch_position[1] = feet[1] + LF_CAMERA_RIG_EYE_HEIGHT;
	self->torch_position[2] = feet[2];

	/* --- 5. M5 (U5.2b): the player's Light or Mage Light spell --- */
	self->spell_on = FALSE;
	if (lf_session_get_player(session) != NULL && space != LF_SPACE_NONE)
		self->spell_on = lf_effects_get_spell_light(
			lf_entity_get_effects(LF_ENTITY(lf_session_get_player(session))), session,
			self->spell_position, self->spell_color, &self->spell_radius,
			&self->spell_intensity);

	/* --- 6. windows: day glass, lit at night while the city lights
	 * burn; none inside (DaggerfallInterior: WindowStyle.Disabled) --- */
	for (k = 0; k < 3; k++)
		self->window[k] = space != LF_SPACE_EXTERIOR ? 0.0f :
		                  city_lights ? p->window_night[k] : p->window_day[k];

	/* --- 7. distance fog (WeatherManager.SetFog, SetSkyFogColor) and
	 * the sky set of the weather (DaggerfallSky.WeatherStyle), from the
	 * session's weather when it has one --- */
	if (lf_session_get_weather(session) != NULL) {
		LfWeather *weather;

		weather = lf_session_get_weather(session);
		self->fog_weather = lf_lighting_fog_weather_for(lf_weather_get_weather(weather));
		if (world != NULL && lf_world_get_overworld(world) != NULL)
			lf_overworld_set_sky_weather(lf_world_get_overworld(world),
			                             (gint)lf_weather_get_sky_style(weather));
	}
	lf_lighting_get_fog_settings(space, self->fog_weather, &self->fog);
	if (self->fog.enabled && space == LF_SPACE_EXTERIOR && world != NULL &&
	    lf_world_get_overworld(world) != NULL) {
		LfOverworld *overworld;
		gfloat reach;

		overworld = lf_world_get_overworld(world);
		if (self->fog.sky_color)
			lf_overworld_get_sky_horizon_color(overworld, self->fog.rgb);
		/* the terrain ends at the draw distance: be fully fogged there;
		 * M14 (U14.3): with video.horizon-ring the world reaches the
		 * ring's edge and the clear-weather fog stretches to it (the
		 * aerial haze) */
		reach = lf_overworld_get_view_reach(overworld);
		if (self->fog.type == LRG_FOG_TYPE_LINEAR && reach > lf_overworld_get_draw_distance(overworld))
			self->fog.end = reach;
		else if (self->fog.type == LRG_FOG_TYPE_LINEAR && reach > 0.0f)
			self->fog.end = MIN(self->fog.end, reach);
	}
	/* M14 (U14.6): an override (Better Ambience's dungeon fog) wins */
	if (self->fog_override_set && space != LF_SPACE_NONE)
		self->fog = self->fog_override;
}

/* =========================================================================
 * Fog
 * ========================================================================= */

/* DFU WeatherManager.*FogSettings */
#define FOG_LINEAR_END       (2400.0f)
#define FOG_RAIN_DENSITY     (0.003f)
#define FOG_SNOW_DENSITY     (0.005f)
#define FOG_HEAVY_DENSITY    (0.05f)
#define FOG_INTERIOR_DENSITY (0.001f)
#define FOG_DUNGEON_DENSITY  (0.005f)

void
lf_lighting_get_fog_settings(
	LfSpace        space,
	LfFogWeather   weather,
	LfFogSettings *out
){
	g_return_if_fail(out != NULL);

	memset(out, 0, sizeof(*out));
	switch (space) {
	case LF_SPACE_EXTERIOR:
		out->enabled = TRUE;
		out->sky_color = TRUE;
		switch (weather) {
		case LF_FOG_WEATHER_RAIN:
			out->type = LRG_FOG_TYPE_EXPONENTIAL;
			out->density = FOG_RAIN_DENSITY;
			break;
		case LF_FOG_WEATHER_SNOW:
			/* denser than rain: SetSkyFogColor turns it grey */
			out->type = LRG_FOG_TYPE_EXPONENTIAL;
			out->density = FOG_SNOW_DENSITY;
			out->sky_color = FALSE;
			break;
		case LF_FOG_WEATHER_HEAVY_FOG:
			out->type = LRG_FOG_TYPE_EXPONENTIAL;
			out->density = FOG_HEAVY_DENSITY;
			out->sky_color = FALSE;
			break;
		case LF_FOG_WEATHER_SUNNY:
		case LF_FOG_WEATHER_OVERCAST:
		default:
			out->type = LRG_FOG_TYPE_LINEAR;
			out->start = 0.0f;
			out->end = FOG_LINEAR_END;
			break;
		}
		if (!out->sky_color)
			out->rgb[0] = out->rgb[1] = out->rgb[2] = 0.5f;   /* Color.gray */
		break;
	case LF_SPACE_INTERIOR:
		/* SetFog(isInteriorOrDungeonFog): black */
		out->enabled = TRUE;
		out->type = LRG_FOG_TYPE_EXPONENTIAL;
		out->density = FOG_INTERIOR_DENSITY;
		break;
	case LF_SPACE_DUNGEON:
		out->enabled = TRUE;
		out->type = LRG_FOG_TYPE_EXPONENTIAL;
		out->density = FOG_DUNGEON_DENSITY;
		break;
	case LF_SPACE_NONE:
	default:
		break;
	}
}

gfloat
lf_lighting_get_torch_intensity(LfLighting *self)
{
	g_return_val_if_fail(LF_IS_LIGHTING(self), 0.0f);
	return self->torch_on ? self->torch_intensity : 0.0f;
}

void
lf_lighting_get_window_emission(
	LfLighting *self,
	gfloat     *rgb
){
	g_return_if_fail(LF_IS_LIGHTING(self));
	g_return_if_fail(rgb != NULL);

	memcpy(rgb, self->window, sizeof(self->window));
}

LfFogWeather
lf_lighting_fog_weather_for(LfWeatherType weather)
{
	switch (weather) {
	case LF_WEATHER_TYPE_CLOUDY:
	case LF_WEATHER_TYPE_OVERCAST:
		return LF_FOG_WEATHER_OVERCAST;
	case LF_WEATHER_TYPE_FOG:
		return LF_FOG_WEATHER_HEAVY_FOG;
	case LF_WEATHER_TYPE_RAIN:
	case LF_WEATHER_TYPE_THUNDER:
		return LF_FOG_WEATHER_RAIN;
	case LF_WEATHER_TYPE_SNOW:
		return LF_FOG_WEATHER_SNOW;
	case LF_WEATHER_TYPE_SUNNY:
	default:
		return LF_FOG_WEATHER_SUNNY;
	}
}

void
lf_lighting_set_fog_weather(
	LfLighting   *self,
	LfFogWeather  weather
){
	g_return_if_fail(LF_IS_LIGHTING(self));
	self->fog_weather = weather;
}

LfFogWeather
lf_lighting_get_fog_weather(LfLighting *self)
{
	g_return_val_if_fail(LF_IS_LIGHTING(self), LF_FOG_WEATHER_SUNNY);
	return self->fog_weather;
}

/* M14 (U14.6): see lf-lighting-private.h */
void
lf_lighting_set_fog_override(
	LfLighting          *self,
	const LfFogSettings *fog
){
	g_return_if_fail(LF_IS_LIGHTING(self));

	self->fog_override_set = fog != NULL;
	if (fog != NULL)
		self->fog_override = *fog;
}

gboolean
lf_lighting_get_fog_override(
	LfLighting    *self,
	LfFogSettings *out
){
	g_return_val_if_fail(LF_IS_LIGHTING(self), FALSE);

	if (self->fog_override_set && out != NULL)
		*out = self->fog_override;
	return self->fog_override_set;
}

gboolean
lf_lighting_get_fog(
	LfLighting    *self,
	LfFogSettings *out
){
	g_return_val_if_fail(LF_IS_LIGHTING(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	*out = self->fog;
	return out->enabled;
}

/* =========================================================================
 * Getters
 * ========================================================================= */

void
lf_lighting_get_ambient(
	LfLighting *self,
	gfloat     *rgb
){
	g_return_if_fail(LF_IS_LIGHTING(self));
	g_return_if_fail(rgb != NULL);

	memcpy(rgb, self->ambient, sizeof(self->ambient));
}

void
lf_lighting_get_unlit_tint(
	LfLighting *self,
	gfloat     *rgb
){
	gfloat ambient[3];
	guint k;

	g_return_if_fail(LF_IS_LIGHTING(self));
	g_return_if_fail(rgb != NULL);

	lf_lighting_get_ambient(self, ambient);
	if (!self->fog.enabled) {
		memcpy(rgb, ambient, sizeof(ambient));
		return;
	}
	/* a quarter of the fog colour: smoke sits in the haze, not under it */
	for (k = 0; k < 3; k++)
		rgb[k] = 0.75f * ambient[k] + 0.25f * self->fog.rgb[k];
}

gboolean
lf_lighting_get_sun(
	LfLighting *self,
	gfloat     *direction,
	gfloat     *rgb
){
	g_return_val_if_fail(LF_IS_LIGHTING(self), FALSE);

	if (direction != NULL)
		memcpy(direction, self->sun_direction, sizeof(self->sun_direction));
	if (rgb != NULL)
		memcpy(rgb, self->sun_color, sizeof(self->sun_color));
	return self->sun_on;
}

gboolean
lf_lighting_get_torch(
	LfLighting *self,
	gfloat     *position,
	gfloat     *rgb,
	gfloat     *radius
){
	g_return_val_if_fail(LF_IS_LIGHTING(self), FALSE);

	if (position != NULL)
		memcpy(position, self->torch_position, sizeof(self->torch_position));
	if (rgb != NULL)
		memcpy(rgb, self->torch_color, sizeof(self->torch_color));
	if (radius != NULL)
		*radius = self->torch_on ? self->torch_radius : 0.0f;
	return self->torch_on;
}

guint
lf_lighting_get_light_count(LfLighting *self)
{
	g_return_val_if_fail(LF_IS_LIGHTING(self), 0);

	return self->lights->len;
}

const LfSceneLight *
lf_lighting_get_light(
	LfLighting *self,
	guint       index
){
	g_return_val_if_fail(LF_IS_LIGHTING(self), NULL);

	if (index >= self->lights->len)
		return NULL;
	return &g_array_index(self->lights, LfSceneLight, index);
}

void
lf_lighting_set_enabled(
	LfLighting *self,
	gboolean    enabled
){
	g_return_if_fail(LF_IS_LIGHTING(self));

	self->enabled = enabled;
}

gboolean
lf_lighting_get_enabled(LfLighting *self)
{
	g_return_val_if_fail(LF_IS_LIGHTING(self), FALSE);

	return self->enabled;
}

/* =========================================================================
 * Presentation
 * ========================================================================= */

/* a 0..1 colour as 8-bit channels (alpha opaque) */
static GrlColor
to_color(const gfloat *rgb)
{
	GrlColor color;

	color.r = (guint8)CLAMP(rgb[0] * 255.0f + 0.5f, 0.0f, 255.0f);
	color.g = (guint8)CLAMP(rgb[1] * 255.0f + 0.5f, 0.0f, 255.0f);
	color.b = (guint8)CLAMP(rgb[2] * 255.0f + 0.5f, 0.0f, 255.0f);
	color.a = 255;
	return color;
}

/* re-uploads the point lights (and a fresh torch slot) after a change */
static void
upload_lights(LfLighting *self)
{
	guint i;

	lrg_light_set_clear_point_lights(self->light_set);
	self->torch_id = LRG_LIGHT_SET_INVALID_LIGHT;
	self->spell_id = LRG_LIGHT_SET_INVALID_LIGHT;
	g_array_set_size(self->cast_ids, 0);
	for (i = 0; i < self->lights->len; i++) {
		const LfSceneLight *light;
		GrlColor color;
		guint id;

		light = &g_array_index(self->lights, LfSceneLight, i);
		if (light->radius <= 0.0f || light->intensity <= 0.0f)
			continue;
		color = to_color(light->color);
		id = lrg_light_set_add_point_light(self->light_set, light->position[0],
		                                   light->position[1], light->position[2],
		                                   &color, light->radius);
		/* M14: the interior rules dim candles by day (1: classic) */
		lrg_light_set_set_point_light_intensity(self->light_set, id,
		                                        light->intensity * self->candle_scale);
		/* M14: the space's own lights may get a shadow (key lights) */
		lrg_light_set_set_point_light_shadow(self->light_set, id, LF_SHADOW_PRIORITY_KEY);
	}
	self->uploaded_candle_scale = self->candle_scale;
	self->gpu_dirty = FALSE;
}

/*
 * spell_shadow_priority:
 * video.spell-shadows: spell lights compete for shadow cubes.
 */
static guint
spell_shadow_priority(LfLighting *self)
{
	gboolean on;

	on = TRUE;
	g_object_get(self->config, "video-spell-shadows", &on, NULL);
	return on ? LF_SHADOW_PRIORITY_SPELL : 0;
}

/* M14: the window lights of an interior by day (replaced every frame) */
static void
upload_window_lights(LfLighting *self)
{
	g_autoptr(GArray) lights = NULL;
	guint i;

	for (i = 0; i < self->window_ids->len; i++)
		lrg_light_set_remove_point_light(self->light_set,
		                                 g_array_index(self->window_ids, guint, i));
	g_array_set_size(self->window_ids, 0);
	if (self->scene == NULL || !self->interior.windows)
		return;
	lights = g_array_new(FALSE, FALSE, sizeof(LfSceneLight));
	lf_lighting_window_lights(self->scene, &self->interior, lights);
	for (i = 0; i < lights->len; i++) {
		const LfSceneLight *light;
		GrlColor color;
		gfloat scale;
		guint id;

		light = &g_array_index(lights, LfSceneLight, i);
		/* the colour may pass 1: keep its hue, carry the rest as intensity */
		scale = MAX(MAX(light->color[0], light->color[1]), MAX(light->color[2], 1.0f));
		color.r = (guint8)CLAMP(light->color[0] / scale * 255.0f + 0.5f, 0.0f, 255.0f);
		color.g = (guint8)CLAMP(light->color[1] / scale * 255.0f + 0.5f, 0.0f, 255.0f);
		color.b = (guint8)CLAMP(light->color[2] / scale * 255.0f + 0.5f, 0.0f, 255.0f);
		color.a = 255;
		id = lrg_light_set_add_point_light(self->light_set, light->position[0],
		                                   light->position[1], light->position[2],
		                                   &color, light->radius);
		lrg_light_set_set_point_light_intensity(self->light_set, id, scale);
		g_array_append_val(self->window_ids, id);
	}
}

/* the torch: one point light following the eye */
static void
upload_torch(LfLighting *self)
{
	GrlColor color;

	if (!self->torch_on) {
		if (self->torch_id != LRG_LIGHT_SET_INVALID_LIGHT)
			lrg_light_set_set_point_light_enabled(self->light_set, self->torch_id, FALSE);
		return;
	}

	color = to_color(self->torch_color);
	if (self->torch_id == LRG_LIGHT_SET_INVALID_LIGHT)
		self->torch_id = lrg_light_set_add_point_light(self->light_set,
		                                               self->torch_position[0],
		                                               self->torch_position[1],
		                                               self->torch_position[2],
		                                               &color, self->torch_radius);
	lrg_light_set_set_point_light_position(self->light_set, self->torch_id,
	                                       self->torch_position[0], self->torch_position[1],
	                                       self->torch_position[2]);
	lrg_light_set_set_point_light_color(self->light_set, self->torch_id, &color);
	lrg_light_set_set_point_light_radius(self->light_set, self->torch_id, self->torch_radius);
	lrg_light_set_set_point_light_intensity(self->light_set, self->torch_id,
	                                        self->torch_intensity * self->torch_flicker);
	lrg_light_set_set_point_light_enabled(self->light_set, self->torch_id, TRUE);
	lrg_light_set_set_point_light_shadow(self->light_set, self->torch_id,
	                                     LF_SHADOW_PRIORITY_TORCH);
}

/* M5 (U5.2b): the spell light, a second point light like the torch */
static void
upload_spell_light(LfLighting *self)
{
	GrlColor color;

	if (!self->spell_on) {
		if (self->spell_id != LRG_LIGHT_SET_INVALID_LIGHT)
			lrg_light_set_set_point_light_enabled(self->light_set, self->spell_id, FALSE);
		return;
	}
	color = to_color(self->spell_color);
	if (self->spell_id == LRG_LIGHT_SET_INVALID_LIGHT)
		self->spell_id = lrg_light_set_add_point_light(self->light_set,
		                                               self->spell_position[0],
		                                               self->spell_position[1],
		                                               self->spell_position[2],
		                                               &color, self->spell_radius);
	lrg_light_set_set_point_light_position(self->light_set, self->spell_id,
	                                       self->spell_position[0], self->spell_position[1],
	                                       self->spell_position[2]);
	lrg_light_set_set_point_light_color(self->light_set, self->spell_id, &color);
	lrg_light_set_set_point_light_radius(self->light_set, self->spell_id, self->spell_radius);
	lrg_light_set_set_point_light_intensity(self->light_set, self->spell_id,
	                                        self->spell_intensity);
	lrg_light_set_set_point_light_enabled(self->light_set, self->spell_id, TRUE);
	lrg_light_set_set_point_light_shadow(self->light_set, self->spell_id,
	                                     spell_shadow_priority(self));
}

/* =========================================================================
 * M5 (U5.3): spell lights
 * ========================================================================= */

/*
 * upload_cast_lights:
 * Replaces the light set's spell lights with the current list: the old
 * ids go, the current lights are added (a handful per frame at most).
 */
static void
upload_cast_lights(LfLighting *self)
{
	guint i;

	for (i = 0; i < self->cast_ids->len; i++)
		lrg_light_set_remove_point_light(self->light_set,
		                                 g_array_index(self->cast_ids, guint, i));
	g_array_set_size(self->cast_ids, 0);
	for (i = 0; i < self->cast_lights->len; i++) {
		const LfSceneLight *light;
		GrlColor color;
		guint id;

		light = &g_array_index(self->cast_lights, LfSceneLight, i);
		if (light->radius <= 0.0f || light->intensity <= 0.0f)
			continue;
		color = to_color(light->color);
		id = lrg_light_set_add_point_light(self->light_set, light->position[0],
		                                   light->position[1], light->position[2],
		                                   &color, light->radius);
		lrg_light_set_set_point_light_intensity(self->light_set, id, light->intensity);
		/* M14: spell shadows (the parity audit's last missing row) */
		lrg_light_set_set_point_light_shadow(self->light_set, id, spell_shadow_priority(self));
		g_array_append_val(self->cast_ids, id);
	}
}

/* the list is copied; the next begin_draw uploads it */
void
lf_lighting_set_cast_lights(
	LfLighting         *self,
	const LfSceneLight *lights,
	guint               n_lights
){
	g_return_if_fail(LF_IS_LIGHTING(self));
	g_return_if_fail(lights != NULL || n_lights == 0);

	g_array_set_size(self->cast_lights, 0);
	if (n_lights > 0)
		g_array_append_vals(self->cast_lights, lights, n_lights);
}

guint
lf_lighting_get_cast_light_count(LfLighting *self)
{
	g_return_val_if_fail(LF_IS_LIGHTING(self), 0);

	return self->cast_lights->len;
}

const LfSceneLight *
lf_lighting_get_cast_light(
	LfLighting *self,
	guint       index
){
	g_return_val_if_fail(LF_IS_LIGHTING(self), NULL);

	if (index >= self->cast_lights->len)
		return NULL;
	return &g_array_index(self->cast_lights, LfSceneLight, index);
}

/*
 * ensure_light_set:
 * The light set, made on first use (as M4 did in begin_draw), and its
 * shader; FALSE without a context or GLSL 330 (stay unlit).
 */
static gboolean
ensure_light_set(LfLighting *self)
{
	GrlShader *shader;

	if (self->light_set == NULL) {
		const Params *p;

		p = get_params();
		self->light_set = lrg_light_set_new();
		self->gpu_dirty = TRUE;
		self->clustered = FALSE;
		/* every light lights its own surroundings (a dungeon has 90, a
		 * city 155): the light grid instead of the 16 nearest the eye */
		if (p->grid_cells > 0)
			lrg_light_set_set_grid(self->light_set, p->grid_cell, p->grid_cells);
		lrg_light_set_set_light_limit(self->light_set, p->light_limit);
	}
	shader = lrg_light_set_get_shader(self->light_set);
	if (shader == NULL)
		return FALSE;
	self->gpu_used = TRUE;
	return TRUE;
}

/*
 * apply_render_options:
 * M14 (U14.1): video.clustered-lights, video.shadows and
 * video.volumetric-air on the light set (cheap: a few properties per
 * frame).  Classic: one grid layer of 16, no renderer, no air.
 */
static void
apply_render_options(LfLighting *self)
{
	LfShadowSettings shadow;
	LfAirSettings air;
	gboolean clustered;
	gboolean air_on;
	gdouble distance;
	gdouble density;
	gint quality;

	g_object_get(self->config,
	             "video-clustered-lights", &clustered,
	             "video-shadows", &quality,
	             "video-shadow-distance", &distance,
	             "video-volumetric-air", &air_on,
	             "video-volumetric-density", &density,
	             NULL);

	/* clusters: storeys of 4 m, 32 lights a cell, over a square of at
	 * most CLUSTER_CELLS cells (the full 1024 m grid times layers and
	 * slots would upload 16 MB a frame); only on a change, the grid's
	 * lists are rebuilt from scratch */
	if (clustered != self->clustered) {
		const Params *p;

		p = get_params();
		if (clustered) {
			if (p->grid_cells > 0)
				lrg_light_set_set_grid(self->light_set, p->grid_cell,
				                       MIN(p->grid_cells, CLUSTER_CELLS));
			lrg_light_set_set_grid_layers(self->light_set, CLUSTER_LAYER_HEIGHT, CLUSTER_LAYERS);
			lrg_light_set_set_grid_slots(self->light_set, CLUSTER_SLOTS);
		} else {
			if (p->grid_cells > 0)
				lrg_light_set_set_grid(self->light_set, p->grid_cell, p->grid_cells);
			lrg_light_set_set_grid_layers(self->light_set, CLUSTER_LAYER_HEIGHT, 1);
			lrg_light_set_set_grid_slots(self->light_set, LRG_LIGHT_SET_GRID_SLOTS);
		}
		self->clustered = clustered;
	}

	/* shadows */
	if (lf_shadow_settings_for_quality((LfShadowQuality)quality, distance, &shadow)) {
		if (self->shadows == NULL)
			self->shadows = lrg_shadow_renderer_new();
		lrg_shadow_renderer_set_sun(self->shadows, shadow.sun_resolution, shadow.cascades,
		                            shadow.distance, 0.6f);
		lrg_shadow_renderer_set_points(self->shadows, MAX(shadow.point_resolution, 32u),
		                               shadow.point_lights, shadow.point_distance);
		lrg_shadow_renderer_set_filter(self->shadows, shadow.filter);
		/* a still light or camera reuses its passes; moving casters
		 * (doors, platforms) show within a few frames */
		lrg_shadow_renderer_set_refresh(self->shadows, SHADOW_REFRESH_FRAMES);
		lrg_light_set_set_shadow_renderer(self->light_set, self->shadows);
	} else {
		lrg_light_set_set_shadow_renderer(self->light_set, NULL);
		if (self->shadows != NULL)
			lrg_shadow_renderer_release_gpu(self->shadows);
		g_clear_object(&self->shadows);
	}

	/* the volumetric air of the space */
	if (air_on && lf_air_settings_for(self->space, self->sun_is_sun ? self->sun_height : -1.0f,
	                                  density, &air) && air.density > 0.0f) {
		GrlColor tint;

		tint = to_color(air.tint);
		lrg_light_set_set_air(self->light_set, air.density, air.anisotropy, air.intensity,
		                      air.steps, air.distance, &tint);
	} else {
		lrg_light_set_clear_air(self->light_set);
	}
}

/*
 * sync_light_set:
 * This frame's lights, ambient, sun, fog and emission into the light
 * set; once per frame (the shadow plan and the draw must see the same
 * light ids).
 */
static void
sync_light_set(LfLighting *self)
{
	GrlColor ambient;

	if (self->synced)
		return;
	if (self->gpu_dirty) {
		upload_lights(self);
		/* new lights mean new geometry (another space, streamed
		 * pixels): no cached shadow pass is good any more */
		if (self->shadows != NULL)
			lrg_shadow_renderer_invalidate(self->shadows);
	}
	upload_torch(self);
	upload_spell_light(self);
	upload_cast_lights(self);
	upload_window_lights(self);
	apply_render_options(self);

	ambient = to_color(self->ambient);
	lrg_light_set_set_ambient(self->light_set, &ambient);
	if (self->sun_on) {
		GrlVector3 direction;
		GrlColor sun;

		direction.x = self->sun_direction[0];
		direction.y = self->sun_direction[1];
		direction.z = self->sun_direction[2];
		sun = to_color(self->sun_color);
		lrg_light_set_set_directional(self->light_set, &direction, &sun);
	} else {
		lrg_light_set_set_directional(self->light_set, NULL, NULL);
	}

	/* the fog of the space (uploaded with the other uniforms) */
	if (self->fog.enabled) {
		GrlColor fog_color;

		fog_color = to_color(self->fog.rgb);
		lrg_light_set_set_fog(self->light_set, self->fog.type, &fog_color,
		                      self->fog.density, self->fog.start, self->fog.end);
	} else {
		lrg_light_set_clear_fog(self->light_set);
	}

	/* window emission (lit windows at night) */
	{
		GrlColor window;

		window = to_color(self->window);
		lrg_light_set_set_emission(self->light_set, &window, 1.0f);
	}
	self->synced = TRUE;
}

void
lf_lighting_begin_draw(
	LfLighting   *self,
	const gfloat *eye
){
	GrlShader *shader;

	g_return_if_fail(LF_IS_LIGHTING(self));
	g_return_if_fail(eye != NULL);

	if (!self->enabled || self->drawing)
		return;

	/* without a context or GLSL 330 there is no shader: stay unlit */
	if (!ensure_light_set(self))
		return;
	shader = lrg_light_set_get_shader(self->light_set);
	sync_light_set(self);

	/* sorts the lights into the grid around the eye and uploads the
	 * uniforms (and, M14, the shadow atlases and the air) */
	lrg_light_set_apply(self->light_set, eye[0], eye[1], eye[2]);

	draw_shader = shader;
	lrg_light_set_bind(self->light_set);
	self->drawing = TRUE;
}

guint
lf_lighting_prepare_shadows(
	LfLighting   *self,
	const gfloat *eye,
	const gfloat *forward,
	const gfloat *up,
	gfloat        fovy,
	gfloat        aspect
){
	g_return_val_if_fail(LF_IS_LIGHTING(self), 0);
	g_return_val_if_fail(eye != NULL && forward != NULL && up != NULL, 0);

	/* a frame begins: this frame's lights go to the light set once */
	self->synced = FALSE;
	rotate_actor_casters();
	g_object_get(self->config, "video-billboard-shadows", &billboard_shadows_on, NULL);
	if (!self->enabled || self->drawing || self->space == LF_SPACE_NONE ||
	    !ensure_light_set(self))
		return 0;
	sync_light_set(self);
	if (self->shadows == NULL)
		return 0;
	/* the light set selects with the same eye in begin_draw */
	return lrg_shadow_renderer_update(self->shadows, self->light_set, eye, forward, up,
	                                  fovy, aspect, SHADOW_NEAR);
}

gboolean
lf_lighting_begin_shadow_pass(
	LfLighting *self,
	guint       pass
){
	g_return_val_if_fail(LF_IS_LIGHTING(self), FALSE);

	if (self->shadows == NULL || self->drawing || self->shadow_pass)
		return FALSE;
	if (!lrg_shadow_renderer_begin_pass(self->shadows, pass))
		return FALSE;
	draw_shader = lrg_shadow_renderer_get_caster_shader(self->shadows);
	pass_renderer = self->shadows;
	g_object_get(self->config, "video-billboard-shadows", &billboard_shadows_on, NULL);
	in_shadow_pass = TRUE;
	self->shadow_pass = TRUE;
	return TRUE;
}

gboolean
lf_lighting_shadow_pass_is_current(
	LfLighting *self,
	guint       pass
){
	g_return_val_if_fail(LF_IS_LIGHTING(self), FALSE);

	return self->shadows != NULL && lrg_shadow_renderer_pass_is_current(self->shadows, pass);
}

void
lf_lighting_end_shadow_pass(LfLighting *self)
{
	g_return_if_fail(LF_IS_LIGHTING(self));

	if (!self->shadow_pass)
		return;
	lrg_shadow_renderer_end_pass(self->shadows);
	draw_shader = NULL;
	pass_renderer = NULL;
	in_shadow_pass = FALSE;
	self->shadow_pass = FALSE;
}

LrgShadowRenderer *
lf_lighting_get_shadow_renderer(LfLighting *self)
{
	g_return_val_if_fail(LF_IS_LIGHTING(self), NULL);

	return self->shadows;
}

LrgLightSet *
lf_lighting_get_light_set(LfLighting *self)
{
	g_return_val_if_fail(LF_IS_LIGHTING(self), NULL);

	return self->light_set;
}

void
lf_lighting_get_interior_rules(
	LfLighting      *self,
	LfInteriorLight *out
){
	g_return_if_fail(LF_IS_LIGHTING(self));
	g_return_if_fail(out != NULL);

	*out = self->interior;
}

guint
lf_lighting_get_window_light_count(LfLighting *self)
{
	g_return_val_if_fail(LF_IS_LIGHTING(self), 0);

	return self->window_ids->len;
}

void
lf_lighting_end_draw(LfLighting *self)
{
	g_return_if_fail(LF_IS_LIGHTING(self));

	if (!self->drawing)
		return;
	draw_shader = NULL;
	lrg_light_set_unbind();
	self->drawing = FALSE;
	/* the next frame hands its lights over again */
	self->synced = FALSE;
}

void
lf_lighting_release_gpu(LfLighting *self)
{
	g_return_if_fail(LF_IS_LIGHTING(self));

	lf_lighting_end_draw(self);
	lf_lighting_end_shadow_pass(self);
	if (self->shadows != NULL)
		lrg_shadow_renderer_release_gpu(self->shadows);
	g_clear_object(&self->shadows);
	g_clear_object(&self->light_set);
	g_array_set_size(self->window_ids, 0);
	self->synced = FALSE;
	self->gpu_used = FALSE;
	self->gpu_dirty = TRUE;
	self->torch_id = LRG_LIGHT_SET_INVALID_LIGHT;
	self->spell_id = LRG_LIGHT_SET_INVALID_LIGHT;
	g_array_set_size(self->cast_ids, 0);
}

/* --- M5 (U5.2b): the spell light --- */

gboolean
lf_lighting_get_spell_light(
	LfLighting *self,
	gfloat     *position,
	gfloat     *rgb,
	gfloat     *radius
){
	g_return_val_if_fail(LF_IS_LIGHTING(self), FALSE);

	if (position != NULL)
		memcpy(position, self->spell_position, sizeof(self->spell_position));
	if (rgb != NULL)
		memcpy(rgb, self->spell_color, sizeof(self->spell_color));
	if (radius != NULL)
		*radius = self->spell_on ? self->spell_radius : 0.0f;
	return self->spell_on;
}

/* M12 (U12.5): the darkness affix */
void
lf_lighting_set_dungeon_scale(
	LfLighting *self,
	gfloat      scale
){
	g_return_if_fail(LF_IS_LIGHTING(self));

	self->dungeon_scale = CLAMP(scale, 0.0f, 4.0f);
}

gfloat
lf_lighting_get_dungeon_scale(LfLighting *self)
{
	g_return_val_if_fail(LF_IS_LIGHTING(self), 1.0f);

	return self->dungeon_scale;
}

/* --- M14 (U14.5): the handheld torch's flicker --- */

void
lf_lighting_set_torch_flicker(
	LfLighting *self,
	gfloat      factor
){
	g_return_if_fail(LF_IS_LIGHTING(self));

	if (!isfinite(factor))
		factor = 1.0f;
	/* upload_torch() reads it every lf_lighting_begin_draw() */
	self->torch_flicker = CLAMP(factor, 0.0f, 2.0f);
}

gfloat
lf_lighting_get_torch_flicker(LfLighting *self)
{
	g_return_val_if_fail(LF_IS_LIGHTING(self), 1.0f);

	return self->torch_flicker;
}

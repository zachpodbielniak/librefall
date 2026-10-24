/*
 * lf-world-look.c - the world look of M14 (U14.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * librefall's side of libregnum's world-look helpers
 * (docs/modules/graphics/world-look.org there): which options turn
 * what on, the Daggerfall data each piece reads (tilemaps, climates,
 * WOODS.WLD, nature billboards, window masks) and when it is rebuilt.
 * Everything here is our own; no Daggerfall Online code is used (its
 * low-poly-trees mod is permission-only: the trees are libregnum's
 * procedural meshes).  See docs/look/world-look.org.
 *
 * Space: per-pixel geometry (trees) is built in pixel space (relative
 * to the map pixel's south-west corner, absolute Y) and drawn
 * translated by the pixel's current engine origin, as the overworld
 * draws its scenes, so a floating-origin shift moves nothing.  The
 * water and grass around the camera are built in draw space and
 * rebuilt when the camera leaves their window or the origin moves.
 */

#include "librefall.h"
#include "look/lf-world-look-private.h"
#include "world/lf-lighting-private.h"
#include "world/lf-scene-private.h"
#include "world/lf-sky-private.h"
#include "util/lf-perf-private.h"
#include "world/lf-frustum-private.h"
#include "world/lf-terrain-rivers-private.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#define TDIM            (LF_TERRAIN_TILEMAP_DIM)
#define HDIM_LOOK       (LF_TERRAIN_HEIGHTMAP_DIM)
#define RIVER_MIN_DEPTH (0.05f)   /* metres of water a cell needs at one corner (G8) */
#define RIVER_LIFT      (0.03f)   /* the river surface over its level, against z-fighting */
#define RAISED_WATER_MARGIN (0.25f) /* water tiles this far over the sea are drawn on their ground (G8) */
#define RAISED_WATER_DEPTH  (0.05f) /* raised water over the highest ground of its cells (pack-finish):
                                     * with RIVER_LIFT more than the ripple's 3.5 cm crest */
#define N_TILES         ((gsize)TDIM * TDIM)

/* CLIMATE.PAK values (MapsFile.Climates) */
#define CLIMATE_OCEAN       (223)
#define CLIMATE_DESERT      (224)
#define CLIMATE_DESERT_HOT  (225)
#define CLIMATE_MOUNTAIN    (226)
#define CLIMATE_RAINFOREST  (227)
#define CLIMATE_SWAMP       (228)
#define CLIMATE_SUBTROPICAL (229)
#define CLIMATE_MOUNT_WOODS (230)
#define CLIMATE_WOODLANDS   (231)
#define CLIMATE_HAUNTED     (232)

/* trees: billboards at least this tall and not much wider than tall
 * (Daggerfall's broad oaks are about as wide as they are high) */
#define TREE_MIN_HEIGHT     (2.5f)
#define TREE_MIN_ASPECT     (0.75f)
#define TREE_VARIANTS       (8u)
#define TREE_CHUNK_VERTICES (8192u)

/* water: near patches (waves) in a 4 x 4 window of NEAR_BLOCK, flat far
 * patches of FAR_BLOCK out to the view's reach */
#define NEAR_BLOCK          (128.0)
#define NEAR_CELLS          (32u)
#define FAR_BLOCK           (256.0)
#define FAR_CELLS           (2u)
#define WATER_LIFT          (0.05f)
#define SHORE_REACH         (3)

/* grass: rebuilt when the camera has moved this many cells */
#define GRASS_CELL          (2.0f)
#define GRASS_REBUILD_CELLS (3)

/* horizon ring */
#define RING_SEGMENTS       (128u)
#define RING_RINGS          (14u)
#define RING_SINK           (30.0f)
/* how much a location's distant sample is lifted toward white */
#define PLACE_LIFT          (48)

/* windows: the rooms behind the glass (interior mapping on a world grid
 * of rooms this size), and the glass fades out with distance */
#define WINDOW_ROOM_SIDE    (3.2f)
#define WINDOW_ROOM_HEIGHT  (2.8f)
#define WINDOW_FADE_START   (350.0f)
#define WINDOW_FADE_END     (900.0f)

G_DEFINE_ENUM_TYPE(LfWaterLook, lf_water_look,
	G_DEFINE_ENUM_VALUE(LF_WATER_LOOK_CLASSIC, "classic"),
	G_DEFINE_ENUM_VALUE(LF_WATER_LOOK_SHADER, "shader"))

G_DEFINE_ENUM_TYPE(LfWindowLook, lf_window_look,
	G_DEFINE_ENUM_VALUE(LF_WINDOW_LOOK_CLASSIC, "classic"),
	G_DEFINE_ENUM_VALUE(LF_WINDOW_LOOK_REAL, "real"))

G_DEFINE_ENUM_TYPE(LfTreeLook, lf_tree_look,
	G_DEFINE_ENUM_VALUE(LF_TREE_LOOK_CLASSIC, "classic"),
	G_DEFINE_ENUM_VALUE(LF_TREE_LOOK_LOW_POLY, "low-poly"))

/*
 * The glass pass: the window mask (emission map) over the lit wall.  At
 * night, interior mapping: the ray from the eye through the glass is
 * followed into a world grid of rooms (roomSize) and the face it meets
 * (floor, ceiling or a wall) shades the room's lamplight, so the rooms
 * have depth and shift with the view; each room (the hashed cell of the
 * glass) is lit or dark, brighter or dimmer, steady or flickering.  By
 * day the sky and the sun are reflected (Schlick's Fresnel term).
 */
static const gchar window_vs[] =
	"#version 330\n"
	"in vec3 vertexPosition;\n"
	"in vec2 vertexTexCoord;\n"
	"in vec3 vertexNormal;\n"
	"uniform mat4 mvp;\n"
	"uniform mat4 matModel;\n"
	"uniform mat4 matNormal;\n"
	"out vec3 fragPosition;\n"
	"out vec2 fragTexCoord;\n"
	"out vec3 fragNormal;\n"
	"void main() {\n"
	"    fragPosition = vec3(matModel * vec4(vertexPosition, 1.0));\n"
	"    fragTexCoord = vertexTexCoord;\n"
	"    fragNormal = vec3(matNormal * vec4(vertexNormal, 0.0));\n"
	"    gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
	"}\n";

static const gchar window_fs[] =
	"#version 330\n"
	"in vec3 fragPosition;\n"
	"in vec2 fragTexCoord;\n"
	"in vec3 fragNormal;\n"
	"uniform sampler2D emissionMap;\n"
	"uniform vec3 viewPos;\n"
	"uniform float night;\n"
	"uniform float time;\n"
	"uniform vec3 glowColor;\n"
	"uniform vec3 skyHorizon;\n"
	"uniform vec3 skyZenith;\n"
	"uniform vec3 sunDir;\n"
	"uniform vec3 sunColor;\n"
	"uniform vec2 fade;\n"
	"uniform vec3 roomSize;\n"
	"out vec4 finalColor;\n"
	"float hash13(vec3 p) {\n"
	"    p = fract(p * 0.1031);\n"
	"    p += dot(p, p.zyx + 31.32);\n"
	"    return fract((p.x + p.y) * p.z);\n"
	"}\n"
	"void main() {\n"
	"    vec3 e = texture(emissionMap, fragTexCoord).rgb;\n"
	"    float mask = max(max(e.r, e.g), e.b);\n"
	"    if (mask < 0.05) discard;\n"
	"    float nl = length(fragNormal);\n"
	"    vec3 n = nl > 0.0 ? fragNormal / nl : vec3(0.0, 0.0, 1.0);\n"
	"    vec3 d = viewPos - fragPosition;\n"
	"    float dist = length(d);\n"
	"    vec3 v = d / max(dist, 0.0001);\n"
	"    float far = 1.0 - smoothstep(fade.x, fade.y, dist);\n"
	"    vec3 cell = floor((fragPosition - n * 0.02) / roomSize);\n"
	"    float h = hash13(cell);\n"
	"    float lit = step(0.24, h);\n"
	"    float flick = h > 0.86 ? 0.8 + 0.2 * sin(time * (2.0 + h * 5.0) + h * 40.0) : 1.0;\n"
	"    float lamp = 0.75 + 0.35 * fract(h * 7.31);\n"
	"    vec3 rd = -v;\n"
	"    rd += vec3(rd.x >= 0.0 ? 1e-4 : -1e-4, rd.y >= 0.0 ? 1e-4 : -1e-4, rd.z >= 0.0 ? 1e-4 : -1e-4);\n"
	"    vec3 p = fragPosition - n * 0.02;\n"
	"    vec3 lo = floor(p / roomSize) * roomSize;\n"
	"    vec3 tf = max((lo - p) / rd, (lo + roomSize - p) / rd);\n"
	"    float t = min(min(tf.x, tf.y), tf.z);\n"
	"    vec3 hit = (p + rd * t - lo) / roomSize;\n"
	"    float room;\n"
	"    if (t == tf.y) room = rd.y < 0.0 ? 0.45 : 0.75;\n"
	"    else room = 0.95 - 0.35 * abs(hit.y - 0.75);\n"
	"    room *= 0.8 + 0.2 * smoothstep(0.0, 0.5, min(min(hit.x, 1.0 - hit.x), min(hit.z, 1.0 - hit.z)) * 2.0);\n"
	"    vec3 glow = glowColor * (lit * flick * lamp * room * night);\n"
	"    float cosv = clamp(abs(dot(n, v)), 0.0, 1.0);\n"
	"    float fres = 0.04 + 0.96 * pow(1.0 - cosv, 5.0);\n"
	"    vec3 r = reflect(-v, n);\n"
	"    vec3 sky = mix(skyHorizon, skyZenith, clamp(r.y, 0.0, 1.0));\n"
	"    vec3 glint = sunColor * pow(max(dot(r, -normalize(sunDir)), 0.0), 300.0) * 2.0;\n"
	"    vec3 refl = (sky * (0.18 + 0.7 * fres) + glint) * (1.0 - night);\n"
	"    finalColor = vec4((glow + refl) * mask * far, 1.0);\n"
	"}\n";

/* one streamed pixel's share of the look */
typedef struct {
	gint             x;
	gint             y;
	gint             world_climate;
	guint8          *tiles;       /* rows northward; NULL unsampled */
	gfloat          *shore;       /* per tile, NULL without water */
	gboolean         has_water;
	LrgStaticBatch  *trees;       /* NULL without low-poly trees */
	guint            n_trees;
	gfloat          *river_y;     /* gaps G8: river water, engine Y per height sample in draw
	                               * order (rows southward), NaN dry; NULL without */
	guint8          *river_cells; /* TDIM x TDIM wet cells, same order */
	gfloat          *volume_y;    /* pack-close: each cell's water volume surface (shore
	                               * cells included), NaN none; NULL without */
	guint8          *volume_cells; /* pack-behaviours: the wet cells that are water volumes
	                                * (not a cliff's face), same order; NULL without */
} LookPixel;

struct _LfWorldLook {
	GObject              parent_instance;

	LfConfig            *config;
	LfWorldLookSettings  settings;

	gboolean             water_deferred;   /* the game draws the sea after the actors (G8) */

	/* the frame (lf_world_look_prepare()) */
	gdouble              time;
	gboolean             exterior;
	gboolean             has_sun;
	gfloat               sun_dir[3];
	gfloat               sun_rgb[3];
	gfloat               horizon[3];
	gdouble              hour;
	gboolean             winter;
	gint                 world_climate;
	gdouble              temperature;
	gdouble              felt;
	gboolean             uses_felt;
	gdouble              haze;
	LrgHeatHaze         *haze_effect;

	GHashTable          *pixels;       /* key -> LookPixel */
	GHashTable          *tree_meshes;  /* variant key -> LrgTreeMesh */
	guint                serial;       /* bumped on every load / unload */
	guint                n_trees;

	/* water */
	LrgWaterSurface     *water_near;
	LrgWaterSurface     *water_far;
	gboolean             water_built;
	gint64               water_window[2];
	gdouble              water_origin[3];
	guint                water_serial;
	gfloat               water_reach;
	/* gaps G8: the water in the river beds */
	LrgWaterSurface     *rivers;
	gboolean             rivers_built;
	gdouble              rivers_origin[3];
	guint                rivers_serial;

	/* grass */
	LrgGrassField       *grass;
	GArray              *blades;
	gboolean             grass_built;
	gint64               grass_cell[2];
	gdouble              grass_origin[3];
	guint                grass_serial;
	gdouble              grass_key;     /* density x distance last built for */
	LfOverworld         *grass_ground;  /* the height func's overworld */

	/* horizon */
	LrgHorizonRing      *ring;
	gboolean             ring_built;
	gint                 ring_pixel[2];
	gdouble              ring_origin[3];
	gint                 ring_distance;
	gfloat               ring_inner;
	gboolean             ring_winter;
	gboolean             ring_marks;

	/* windows */
	GrlShader           *window_shader;
	gboolean             window_tried;
	gint                 loc_view;
	gint                 loc_night;
	gint                 loc_time;
	gint                 loc_glow;
	gint                 loc_horizon;
	gint                 loc_zenith;
	gint                 loc_sun_dir;
	gint                 loc_sun_color;
	gint                 loc_fade;
	gint                 loc_room;
};

G_DEFINE_FINAL_TYPE(LfWorldLook, lf_world_look, G_TYPE_OBJECT)

/* ================================================================== */
/* Settings and the pure helpers                                        */

void
lf_world_look_settings_from_config(
	LfConfig            *config,
	LfWorldLookSettings *out
){
	gint water;
	gint windows;
	gint trees;

	g_return_if_fail(LF_IS_CONFIG(config));
	g_return_if_fail(out != NULL);

	g_object_get(config,
	             "video-water", &water,
	             "video-windows", &windows,
	             "video-trees", &trees,
	             "video-heat-haze", &out->heat_haze,
	             "video-horizon-ring", &out->horizon_ring,
	             "video-horizon-distance", &out->horizon_distance,
	             "video-distant-terrain", &out->distant_terrain,
	             "video-landforms", &out->landforms,
	             "video-landform-relief", &out->landform_relief,
	             "video-grass", &out->grass,
	             "video-grass-density", &out->grass_density,
	             "video-grass-distance", &out->grass_distance,
	             NULL);
	out->water = (LfWaterLook)water;
	out->windows = (LfWindowLook)windows;
	out->trees = (LfTreeLook)trees;
	/* the distant-land option is the ring plus location marks */
	if (out->distant_terrain)
		out->horizon_ring = TRUE;
}

gboolean
lf_world_look_settings_is_classic(const LfWorldLookSettings *settings)
{
	g_return_val_if_fail(settings != NULL, TRUE);
	return settings->water == LF_WATER_LOOK_CLASSIC && settings->windows == LF_WINDOW_LOOK_CLASSIC &&
	       settings->trees == LF_TREE_LOOK_CLASSIC && !settings->heat_haze &&
	       !settings->horizon_ring && !settings->distant_terrain &&
	       !settings->landforms && !settings->grass;
}

void
lf_world_look_brighten_place(guint8 rgba[4])
{
	g_return_if_fail(rgba != NULL);

	rgba[0] = (guint8)MIN((gint)rgba[0] + PLACE_LIFT, 255);
	rgba[1] = (guint8)MIN((gint)rgba[1] + PLACE_LIFT, 255);
	rgba[2] = (guint8)MIN((gint)rgba[2] + PLACE_LIFT, 255);
}

gdouble
lf_world_look_get_landform_relief(LfConfig *config)
{
	gboolean on;
	gdouble relief;

	g_return_val_if_fail(LF_IS_CONFIG(config), 0.0);
	g_object_get(config, "video-landforms", &on, "video-landform-relief", &relief, NULL);
	return on ? relief : 0.0;
}

gdouble
lf_world_look_air_temperature(
	gint           world_climate,
	gint           hour,
	gint           minute,
	LfWorldSeason  season,
	LfWeatherType  weather
){
	gdouble base;
	gdouble t;
	gdouble day;

	switch (world_climate) {
	case CLIMATE_DESERT_HOT:
		base = 36.0;
		break;
	case CLIMATE_DESERT:
		base = 33.0;
		break;
	case CLIMATE_SUBTROPICAL:
		base = 29.0;
		break;
	case CLIMATE_RAINFOREST:
		base = 27.0;
		break;
	case CLIMATE_SWAMP:
		base = 24.0;
		break;
	case CLIMATE_MOUNT_WOODS:
		base = 13.0;
		break;
	case CLIMATE_MOUNTAIN:
		base = 9.0;
		break;
	case CLIMATE_OCEAN:
		base = 18.0;
		break;
	case CLIMATE_WOODLANDS:
	case CLIMATE_HAUNTED:
	default:
		base = 17.0;
		break;
	}
	/* the day's swing: coolest at 02:00, warmest at 14:00 */
	day = ((gdouble)CLAMP(hour, 0, 23) + (gdouble)CLAMP(minute, 0, 59) / 60.0 - 14.0) / 24.0;
	t = base + 7.0 * cos(2.0 * G_PI * day);
	switch (season) {
	case LF_WORLD_SEASON_SUMMER:
		t += 4.0;
		break;
	case LF_WORLD_SEASON_WINTER:
		t -= 9.0;
		break;
	case LF_WORLD_SEASON_FALL:
	case LF_WORLD_SEASON_SPRING:
	default:
		break;
	}
	switch (weather) {
	case LF_WEATHER_TYPE_CLOUDY:
		t -= 2.0;
		break;
	case LF_WEATHER_TYPE_OVERCAST:
	case LF_WEATHER_TYPE_FOG:
		t -= 4.0;
		break;
	case LF_WEATHER_TYPE_RAIN:
		t -= 6.0;
		break;
	case LF_WEATHER_TYPE_THUNDER:
		t -= 7.0;
		break;
	case LF_WEATHER_TYPE_SNOW:
		t -= 12.0;
		break;
	case LF_WEATHER_TYPE_SUNNY:
	default:
		break;
	}
	return t;
}

gdouble
lf_world_look_felt_haze_amount(
	gdouble felt,
	gdouble daylight
){
	gdouble t;

	if (!isfinite(felt) || !isfinite(daylight))
		return 0.0;
	t = CLAMP((felt - LF_WORLD_LOOK_HAZE_FELT) / 20.0, 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t) * CLAMP(daylight, 0.0, 1.0);
}

gdouble
lf_world_look_heat_haze_amount(
	gdouble temperature,
	gdouble daylight
){
	gdouble t;

	if (!isfinite(temperature) || !isfinite(daylight))
		return 0.0;
	t = CLAMP((temperature - LF_WORLD_LOOK_HAZE_TEMPERATURE) / 10.0, 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t) * CLAMP(daylight, 0.0, 1.0);
}

gboolean
lf_world_look_is_tree(
	gfloat width,
	gfloat height
){
	if (!(width > 0.0f) || !(height > 0.0f))
		return FALSE;
	return height >= TREE_MIN_HEIGHT && height >= width * TREE_MIN_ASPECT;
}

LrgTreeShape
lf_world_look_tree_shape(
	gint     world_climate,
	gboolean winter,
	guint32  seed
){
	guint pick;
	LrgTreeShape shape;

	/* the seed's low bits pick within the climate's mix */
	pick = (guint)((seed >> 4) % 100u);
	switch (world_climate) {
	case CLIMATE_DESERT:
	case CLIMATE_DESERT_HOT:
		shape = pick < 70 ? LRG_TREE_SHAPE_PALM : (pick < 85 ? LRG_TREE_SHAPE_DEAD : LRG_TREE_SHAPE_SHRUB);
		break;
	case CLIMATE_SUBTROPICAL:
		shape = pick < 55 ? LRG_TREE_SHAPE_PALM : LRG_TREE_SHAPE_BROADLEAF;
		break;
	case CLIMATE_RAINFOREST:
		shape = pick < 75 ? LRG_TREE_SHAPE_BROADLEAF : LRG_TREE_SHAPE_PALM;
		break;
	case CLIMATE_SWAMP:
		shape = pick < 45 ? LRG_TREE_SHAPE_DEAD : LRG_TREE_SHAPE_BROADLEAF;
		break;
	case CLIMATE_MOUNTAIN:
		shape = pick < 90 ? LRG_TREE_SHAPE_CONIFER : LRG_TREE_SHAPE_DEAD;
		break;
	case CLIMATE_MOUNT_WOODS:
		shape = pick < 65 ? LRG_TREE_SHAPE_CONIFER : LRG_TREE_SHAPE_BROADLEAF;
		break;
	case CLIMATE_HAUNTED:
		shape = pick < 55 ? LRG_TREE_SHAPE_DEAD : LRG_TREE_SHAPE_CONIFER;
		break;
	case CLIMATE_WOODLANDS:
	default:
		shape = pick < 65 ? LRG_TREE_SHAPE_BROADLEAF : LRG_TREE_SHAPE_CONIFER;
		break;
	}
	/* bare in winter; the evergreens keep their needles */
	if (winter && shape == LRG_TREE_SHAPE_BROADLEAF)
		shape = LRG_TREE_SHAPE_DEAD;
	return shape;
}

gfloat
lf_world_look_grass_density(
	gint     world_climate,
	gboolean winter,
	guint    tile_record
){
	if (winter || tile_record != LF_TERRAIN_TILE_GRASS)
		return 0.0f;
	switch (world_climate) {
	case CLIMATE_WOODLANDS:
	case CLIMATE_RAINFOREST:
		return 1.0f;
	case CLIMATE_HAUNTED:
	case CLIMATE_MOUNT_WOODS:
		return 0.85f;
	case CLIMATE_SWAMP:
	case CLIMATE_SUBTROPICAL:
		return 0.7f;
	case CLIMATE_MOUNTAIN:
		return 0.55f;
	case CLIMATE_DESERT:
	case CLIMATE_DESERT_HOT:
		return 0.25f;
	case CLIMATE_OCEAN:
	default:
		return 0.0f;
	}
}

static guint
tile_record(
	const guint8 *tiles,
	gint          column,
	gint          row
){
	column = CLAMP(column, 0, TDIM - 1);
	row = CLAMP(row, 0, TDIM - 1);
	return (guint)tiles[(gsize)row * TDIM + (gsize)column] & LF_TERRAIN_TILE_RECORD_MASK;
}

gfloat
lf_world_look_shore_factor(
	const guint8 *tiles,
	gint          column,
	gint          row
){
	gint best;
	gint dx;
	gint dy;

	g_return_val_if_fail(tiles != NULL, 0.0f);

	if (tile_record(tiles, column, row) != LF_TERRAIN_TILE_WATER)
		return 0.0f;
	/* the nearest land within SHORE_REACH tiles (Chebyshev) */
	best = SHORE_REACH + 1;
	for (dy = -SHORE_REACH; dy <= SHORE_REACH; dy++) {
		for (dx = -SHORE_REACH; dx <= SHORE_REACH; dx++) {
			gint c = column + dx;
			gint r = row + dy;
			gint d;

			if (c < 0 || c >= TDIM || r < 0 || r >= TDIM)
				continue;
			if (tile_record(tiles, c, r) == LF_TERRAIN_TILE_WATER)
				continue;
			d = MAX(ABS(dx), ABS(dy));
			best = MIN(best, d);
		}
	}
	if (best > SHORE_REACH)
		return 0.0f;
	return 1.0f - (gfloat)(best - 1) / (gfloat)SHORE_REACH;
}

/* ================================================================== */
/* Lifecycle                                                            */

static gpointer
pixel_key(
	gint x,
	gint y
){
	return GINT_TO_POINTER((y * LF_MAP_PIXEL_WIDTH + x) + 1);
}

static void
look_pixel_free(gpointer data)
{
	LookPixel *pixel = (LookPixel *)data;

	g_clear_object(&pixel->trees);
	g_free(pixel->tiles);
	g_free(pixel->shore);
	g_free(pixel->river_y);
	g_free(pixel->river_cells);
	g_free(pixel->volume_cells);
	g_free(pixel->volume_y);
	g_free(pixel);
}

static void
lf_world_look_dispose(GObject *object)
{
	LfWorldLook *self;

	self = LF_WORLD_LOOK(object);
	g_clear_pointer(&self->pixels, g_hash_table_unref);
	g_clear_pointer(&self->tree_meshes, g_hash_table_unref);
	g_clear_object(&self->water_near);
	g_clear_object(&self->water_far);
	g_clear_object(&self->rivers);
	g_clear_object(&self->grass);
	g_clear_pointer(&self->blades, g_array_unref);
	g_clear_object(&self->ring);
	g_clear_object(&self->haze_effect);
	g_clear_object(&self->window_shader);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_world_look_parent_class)->dispose(object);
}

static void
lf_world_look_class_init(LfWorldLookClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_world_look_dispose;
}

static void
lf_world_look_init(LfWorldLook *self)
{
	self->pixels = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, look_pixel_free);
	self->tree_meshes = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_object_unref);
	self->blades = g_array_new(FALSE, FALSE, sizeof(LrgGrassBlade));
	self->haze_effect = lrg_heat_haze_new();
	lrg_heat_haze_set_strength(self->haze_effect, 0.0f);
	self->sun_dir[1] = -1.0f;
	self->horizon[0] = 0.7f;
	self->horizon[1] = 0.78f;
	self->horizon[2] = 0.85f;
	self->hour = 12.0;
	self->world_climate = CLIMATE_WOODLANDS;
}

LfWorldLook *
lf_world_look_new(LfConfig *config)
{
	LfWorldLook *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	self = (LfWorldLook *)g_object_new(LF_TYPE_WORLD_LOOK, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	lf_world_look_settings_from_config(config, &self->settings);
	return self;
}

void
lf_world_look_get_settings(
	LfWorldLook         *self,
	LfWorldLookSettings *out
){
	g_return_if_fail(LF_IS_WORLD_LOOK(self));
	g_return_if_fail(out != NULL);
	*out = self->settings;
}

/* ================================================================== */
/* The frame                                                            */

void
lf_world_look_prepare(
	LfWorldLook *self,
	LfSession   *session
){
	LfWorld *world;
	LfOverworld *overworld;
	LfWorldTime *clock;
	LfWorldSeason season;
	LfWeatherType weather;
	gdouble daylight;
	gint hour;
	gint minute;

	g_return_if_fail(LF_IS_WORLD_LOOK(self));

	lf_world_look_settings_from_config(self->config, &self->settings);
	self->haze = 0.0;
	self->uses_felt = FALSE;
	self->felt = 0.0;
	lrg_heat_haze_set_strength(self->haze_effect, 0.0f);
	if (session == NULL)
		return;

	self->time = lf_session_get_time(session);
	world = lf_session_get_world(session);
	self->exterior = world != NULL && lf_world_get_space(world) == LF_SPACE_EXTERIOR;
	overworld = world != NULL ? lf_world_get_overworld(world) : NULL;

	/* the sun and the sky the water and the glass reflect */
	self->has_sun = lf_session_get_lighting(session) != NULL &&
	                lf_lighting_get_sun(lf_session_get_lighting(session), self->sun_dir, self->sun_rgb);
	if (!self->has_sun) {
		memset(self->sun_rgb, 0, sizeof(self->sun_rgb));
		self->sun_dir[0] = 0.0f;
		self->sun_dir[1] = -1.0f;
		self->sun_dir[2] = 0.0f;
	}
	if (overworld != NULL)
		lf_overworld_get_sky_horizon_color(overworld, self->horizon);

	/* the clock, the season and the climate under the player */
	clock = lf_session_get_world_time(session);
	hour = clock != NULL ? (gint)lf_world_time_get_hour(clock) : 12;
	minute = clock != NULL ? (gint)lf_world_time_get_minute(clock) : 0;
	season = clock != NULL ? lf_world_time_get_season(clock) : LF_WORLD_SEASON_SUMMER;
	self->hour = (gdouble)hour + (gdouble)minute / 60.0;
	self->winter = clock != NULL && lf_world_time_get_climate_season(clock) == LF_CLIMATE_SEASON_WINTER;
	if (overworld != NULL) {
		gint px;
		gint py;

		lf_overworld_get_current_map_pixel(overworld, &px, &py);
		self->world_climate = lf_maps_file_get_climate_index(lf_overworld_get_maps(overworld), px, py);
	}
	weather = lf_session_get_weather(session) != NULL ?
	          lf_weather_get_weather(lf_session_get_weather(session)) : LF_WEATHER_TYPE_SUNNY;

	/* heat haze: hot air in sunlight, outside only */
	self->temperature = lf_world_look_air_temperature(self->world_climate, hour, minute, season, weather);
	daylight = self->has_sun ? CLAMP(-self->sun_dir[1] / 0.5, 0.0, 1.0) : 0.0;
	/* survival's felt temperature (M13) drives it when survival runs: the
	 * clothes, the wetness and the fires count, so a cloaked wanderer in
	 * the desert shimmers more than a bare one; otherwise the air model */
	self->uses_felt = FALSE;
	self->felt = 0.0;
	if (lf_survival_get_for_session(session) != NULL &&
	    lf_survival_is_enabled(lf_survival_get_for_session(session))) {
		self->uses_felt = TRUE;
		self->felt = lf_survival_get_value(lf_survival_get_for_session(session),
		                                   LF_SURVIVAL_NEED_TEMPERATURE);
	}
	if (self->settings.heat_haze && self->exterior)
		self->haze = self->uses_felt ? lf_world_look_felt_haze_amount(self->felt, daylight)
		                             : lf_world_look_heat_haze_amount(self->temperature, daylight);
	lrg_heat_haze_set_strength(self->haze_effect, (gfloat)(0.0045 * self->haze));
	lrg_heat_haze_set_shape(self->haze_effect, 8.0f, 2.4f, 0.5f, 0.16f);
	lrg_heat_haze_set_time(self->haze_effect, (gfloat)fmod(self->time, 3600.0));
}

gdouble
lf_world_look_get_heat_haze(LfWorldLook *self)
{
	g_return_val_if_fail(LF_IS_WORLD_LOOK(self), 0.0);
	return self->haze;
}

gboolean
lf_world_look_uses_felt_temperature(LfWorldLook *self)
{
	g_return_val_if_fail(LF_IS_WORLD_LOOK(self), FALSE);
	return self->uses_felt;
}

gdouble
lf_world_look_get_felt_temperature(LfWorldLook *self)
{
	g_return_val_if_fail(LF_IS_WORLD_LOOK(self), 0.0);
	return self->felt;
}

gdouble
lf_world_look_get_air_temperature(LfWorldLook *self)
{
	g_return_val_if_fail(LF_IS_WORLD_LOOK(self), 0.0);
	return self->temperature;
}

LrgHeatHaze *
lf_world_look_get_heat_haze_effect(LfWorldLook *self)
{
	g_return_val_if_fail(LF_IS_WORLD_LOOK(self), NULL);
	return self->haze_effect;
}

/* ================================================================== */
/* Pixels: tiles, shore, trees                                          */

static LookPixel *
ensure_pixel(
	LfWorldLook *self,
	gint         x,
	gint         y
){
	LookPixel *pixel;

	pixel = (LookPixel *)g_hash_table_lookup(self->pixels, pixel_key(x, y));
	if (pixel == NULL) {
		pixel = g_new0(LookPixel, 1);
		pixel->x = x;
		pixel->y = y;
		pixel->world_climate = CLIMATE_WOODLANDS;
		g_hash_table_insert(self->pixels, pixel_key(x, y), pixel);
	}
	return pixel;
}

void
lf_world_look_pixel_loaded(
	LfWorldLook     *self,
	gint             map_pixel_x,
	gint             map_pixel_y,
	LfTerrainSample *sample
){
	LookPixel *pixel;
	const guint8 *tiles;
	gsize n_tiles;
	gsize i;

	g_return_if_fail(LF_IS_WORLD_LOOK(self));
	g_return_if_fail(sample != NULL);

	pixel = ensure_pixel(self, map_pixel_x, map_pixel_y);
	pixel->world_climate = lf_terrain_sample_get_world_climate(sample);
	tiles = lf_terrain_sample_get_tilemap(sample, &n_tiles);
	g_clear_pointer(&pixel->tiles, g_free);
	g_clear_pointer(&pixel->shore, g_free);
	pixel->has_water = FALSE;
	if (tiles != NULL && n_tiles == N_TILES) {
		pixel->tiles = (guint8 *)g_memdup2(tiles, N_TILES);
		for (i = 0; i < N_TILES && !pixel->has_water; i++)
			pixel->has_water = (tiles[i] & LF_TERRAIN_TILE_RECORD_MASK) == LF_TERRAIN_TILE_WATER;
	}
	/* the shore factor per tile, once, where there is water */
	if (pixel->has_water) {
		gint r;
		gint c;

		pixel->shore = g_new(gfloat, N_TILES);
		for (r = 0; r < TDIM; r++)
			for (c = 0; c < TDIM; c++)
				pixel->shore[(gsize)r * TDIM + c] = lf_world_look_shore_factor(pixel->tiles, c, r);
	}
	/* gaps G8: the water the river beds hold */
	g_clear_pointer(&pixel->river_y, g_free);
	g_clear_pointer(&pixel->river_cells, g_free);
	(void)lf_world_look_river_water(sample, &pixel->river_y, &pixel->river_cells);
	/* and the water tiles that lie above the sea: a harbour in a town's
	 * flattened ground, a stream's tiles on a hillside */
	(void)lf_world_look_raised_water(sample, &pixel->river_y, &pixel->river_cells);
	/* pack-behaviours: which wet cells are water volumes */
	g_clear_pointer(&pixel->volume_cells, g_free);
	g_clear_pointer(&pixel->volume_y, g_free);
	if (pixel->river_cells != NULL) {
		pixel->volume_cells = lf_world_look_volume_cells(sample, pixel->river_y, pixel->river_cells);
		pixel->volume_y = lf_world_look_volume_levels(sample, pixel->river_y, pixel->river_cells,
		                                              pixel->river_cells);
	}
	self->serial++;
}

guint8 *
lf_world_look_volume_cells(
	LfTerrainSample *sample,
	const gfloat    *river_y,
	const guint8    *cells
){
	const gfloat *heights;
	guint8 *out;
	gfloat scale;
	gint k;
	gint c;

	g_return_val_if_fail(sample != NULL, NULL);
	if (river_y == NULL || cells == NULL)
		return NULL;
	heights = lf_terrain_sample_get_heights(sample, NULL);
	if (heights == NULL)
		return NULL;
	scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(sample);
	out = g_new0(guint8, N_TILES);
	for (k = 0; k < TDIM; k++) {
		for (c = 0; c < TDIM; c++) {
			gfloat lowest;
			gfloat level;
			gint n;
			gint corner;

			if (cells[(gsize)k * TDIM + c] == 0)
				continue;
			lowest = G_MAXFLOAT;
			level = 0.0f;
			n = 0;
			for (corner = 0; corner < 4; corner++) {
				gint ck = k + corner / 2;
				gint cc = c + corner % 2;
				gfloat v = river_y[(gsize)ck * HDIM_LOOK + cc];

				lowest = MIN(lowest, heights[(gsize)(HDIM_LOOK - 1 - ck) * HDIM_LOOK + cc] * scale);
				if (!isnan(v)) {
					level += v;
					n++;
				}
			}
			/* a wet cell whose ground falls away far below its water is a
			 * cliff's face under a raised tile (a harbour's edge over the
			 * shore below): no volume, or the air beside the cliff would
			 * be water */
			if (n > 0 && level / (gfloat)n - lowest <= LF_INLAND_WATER_MAX_DEPTH)
				out[(gsize)k * TDIM + c] = 1;
		}
	}
	return out;
}

gfloat *
lf_world_look_volume_levels(
	LfTerrainSample *sample,
	const gfloat    *river_y,
	const guint8    *cells,
	const guint8    *grow
){
	g_autofree gfloat *wet = NULL;
	g_autofree gfloat *lowest = NULL;

	const gfloat *heights;
	gfloat *out;
	gfloat scale;
	gsize i;
	gint k;
	gint c;

	g_return_val_if_fail(sample != NULL, NULL);
	if (river_y == NULL || cells == NULL)
		return NULL;
	heights = lf_terrain_sample_get_heights(sample, NULL);
	if (heights == NULL)
		return NULL;
	scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(sample);

	/* --- every cell's lowest corner ground --- */
	lowest = g_new(gfloat, N_TILES);
	for (k = 0; k < TDIM; k++) {
		for (c = 0; c < TDIM; c++) {
			gfloat low;
			gint corner;

			low = G_MAXFLOAT;
			for (corner = 0; corner < 4; corner++)
				low = MIN(low, heights[(gsize)(HDIM_LOOK - 1 - (k + corner / 2)) * HDIM_LOOK +
				                       (gsize)(c + corner % 2)] * scale);
			lowest[(gsize)k * TDIM + c] = low;
		}
	}

	/* --- the wet cells at the surface drawn there (not a cliff's face) --- */
	wet = g_new(gfloat, N_TILES);
	for (i = 0; i < N_TILES; i++)
		wet[i] = NAN;
	for (k = 0; k < TDIM; k++) {
		for (c = 0; c < TDIM; c++) {
			gfloat sum;
			gint n;
			gint corner;

			if (cells[(gsize)k * TDIM + c] == 0)
				continue;
			sum = 0.0f;
			n = 0;
			for (corner = 0; corner < 4; corner++) {
				gfloat v = river_y[(gsize)(k + corner / 2) * HDIM_LOOK + (gsize)(c + corner % 2)];

				if (!isnan(v)) {
					sum += v;
					n++;
				}
			}
			if (n > 0 && sum / (gfloat)n - lowest[(gsize)k * TDIM + c] <= LF_INLAND_WATER_MAX_DEPTH)
				wet[(gsize)k * TDIM + c] = sum / (gfloat)n + RIVER_LIFT;
		}
	}

	/* --- pack-close: the shore cells the water reaches into: a dry cell
	 * beside wet ones whose ground dips under their water.  Without them
	 * the volume ended at the wet cells' edge and, under water, the air
	 * over the drowned part of the bank showed the shore above the water
	 * through a hard-edged gap in the surface --- */
	out = g_new(gfloat, N_TILES);
	memcpy(out, wet, N_TILES * sizeof(gfloat));
	for (k = 0; k < TDIM; k++) {
		for (c = 0; c < TDIM; c++) {
			gfloat level;
			gint a;
			gint b;

			if (cells[(gsize)k * TDIM + c] != 0)
				continue;
			level = -G_MAXFLOAT;
			for (a = -1; a <= 1; a++) {
				for (b = -1; b <= 1; b++) {
					gint nk = k + a;
					gint nc = c + b;
					gfloat v;

					if (nk < 0 || nk >= TDIM || nc < 0 || nc >= TDIM || grow == NULL ||
					    grow[(gsize)nk * TDIM + nc] == 0)
						continue;
					v = wet[(gsize)nk * TDIM + nc];
					if (!isnan(v))
						level = MAX(level, v);
				}
			}
			if (level == -G_MAXFLOAT)
				continue;
			/* the drowned foot of a bank (or a cell of the valley below
			 * the water the paint left dry): its ground dips under the
			 * water, by no more than a river bed's depth (a slope that
			 * falls away below a raised tile holds none) */
			if (lowest[(gsize)k * TDIM + c] < level - RIVER_LIFT &&
			    level - lowest[(gsize)k * TDIM + c] <= LF_INLAND_SHORE_DEPTH)
				out[(gsize)k * TDIM + c] = level;
		}
	}
	return out;
}

void
lf_world_look_pixel_unloaded(
	LfWorldLook *self,
	gint         map_pixel_x,
	gint         map_pixel_y
){
	LookPixel *pixel;

	g_return_if_fail(LF_IS_WORLD_LOOK(self));

	pixel = (LookPixel *)g_hash_table_lookup(self->pixels, pixel_key(map_pixel_x, map_pixel_y));
	if (pixel != NULL) {
		self->n_trees -= MIN(self->n_trees, pixel->n_trees);
		g_hash_table_remove(self->pixels, pixel_key(map_pixel_x, map_pixel_y));
	}
	self->serial++;
}

/* the tree colours of a climate family, foliage then trunk */
static void
tree_colours(
	gint          world_climate,
	gboolean      winter,
	LrgTreeShape  shape,
	GrlColor     *foliage,
	GrlColor     *trunk
){
	guint8 f[3] = { 64, 110, 50 };

	trunk->r = 88; trunk->g = 62; trunk->b = 42; trunk->a = 255;
	switch (world_climate) {
	case CLIMATE_DESERT:
	case CLIMATE_DESERT_HOT:
		f[0] = 112; f[1] = 128; f[2] = 64;
		trunk->r = 120; trunk->g = 96; trunk->b = 64;
		break;
	case CLIMATE_SUBTROPICAL:
	case CLIMATE_RAINFOREST:
		f[0] = 52; f[1] = 116; f[2] = 44;
		break;
	case CLIMATE_SWAMP:
		f[0] = 72; f[1] = 88; f[2] = 48;
		trunk->r = 70; trunk->g = 60; trunk->b = 46;
		break;
	case CLIMATE_HAUNTED:
		f[0] = 50; f[1] = 66; f[2] = 50;
		trunk->r = 64; trunk->g = 56; trunk->b = 52;
		break;
	case CLIMATE_MOUNTAIN:
	case CLIMATE_MOUNT_WOODS:
		f[0] = 40; f[1] = 80; f[2] = 50;
		break;
	default:
		break;
	}
	if (shape == LRG_TREE_SHAPE_DEAD) {
		/* a dead tree's "foliage" is its branches */
		f[0] = (guint8)(trunk->r + 12);
		f[1] = (guint8)(trunk->g + 10);
		f[2] = (guint8)(trunk->b + 8);
	}
	if (winter && shape == LRG_TREE_SHAPE_CONIFER) {
		/* snow on the needles */
		f[0] = (guint8)((f[0] + 2 * 225) / 3);
		f[1] = (guint8)((f[1] + 2 * 230) / 3);
		f[2] = (guint8)((f[2] + 2 * 236) / 3);
	}
	foliage->r = f[0];
	foliage->g = f[1];
	foliage->b = f[2];
	foliage->a = 255;
}

/* a cached unit-height tree for (shape, colours, variant) */
static LrgTreeMesh *
tree_mesh_for(
	LfWorldLook  *self,
	LrgTreeShape  shape,
	gint          world_climate,
	gboolean      winter,
	guint         variant
){
	LrgTreeMesh *mesh;
	gpointer key;

	key = GUINT_TO_POINTER(((((guint)world_climate & 0xffu) * 2u + (winter ? 1u : 0u)) * 8u +
	                        (guint)shape) * TREE_VARIANTS + variant + 1u);
	mesh = (LrgTreeMesh *)g_hash_table_lookup(self->tree_meshes, key);
	if (mesh == NULL) {
		GrlColor foliage;
		GrlColor trunk;

		mesh = lrg_tree_mesh_new(shape, 0x7265u + variant * 7919u, 1.0f);
		tree_colours(world_climate, winter, shape, &foliage, &trunk);
		lrg_tree_mesh_set_colors(mesh, &trunk, &foliage);
		g_hash_table_insert(self->tree_meshes, key, mesh);
	}
	return mesh;
}

guint
lf_world_look_take_trees(
	LfWorldLook        *self,
	LfAssets           *assets,
	gint                map_pixel_x,
	gint                map_pixel_y,
	LfTerrainSample    *sample,
	const LfNatureFlat *flats,
	guint               n_flats,
	gboolean           *taken
){
	LookPixel *pixel;
	gint climate;
	gboolean winter;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_LOOK(self), 0);
	g_return_val_if_fail(LF_IS_ASSETS(assets), 0);
	g_return_val_if_fail(sample != NULL, 0);
	g_return_val_if_fail(flats != NULL || n_flats == 0, 0);
	g_return_val_if_fail(taken != NULL || n_flats == 0, 0);

	for (i = 0; i < n_flats; i++)
		taken[i] = FALSE;
	lf_world_look_settings_from_config(self->config, &self->settings);
	if (self->settings.trees != LF_TREE_LOOK_LOW_POLY || n_flats == 0)
		return 0;

	pixel = ensure_pixel(self, map_pixel_x, map_pixel_y);
	climate = lf_terrain_sample_get_world_climate(sample);
	/* the nature archive's winter set (lf_world_nature_layout()) */
	winter = flats[0].archive == (guint)lf_terrain_sample_get_nature_archive(sample, TRUE) &&
	         lf_terrain_sample_get_nature_archive(sample, TRUE) != lf_terrain_sample_get_nature_archive(sample, FALSE);
	self->n_trees -= MIN(self->n_trees, pixel->n_trees);
	g_clear_object(&pixel->trees);
	pixel->n_trees = 0;

	n = 0;
	for (i = 0; i < n_flats; i++) {
		g_autoptr(GrlMatrix) matrix = NULL;
		g_autoptr(GError) error = NULL;
		LrgTreeMesh *mesh;
		LrgTreeShape shape;
		gfloat width;
		gfloat height;
		gfloat yaw;
		gfloat c;
		gfloat s;
		GrlMatrix m;

		if (!lf_assets_get_billboard_size(assets, flats[i].archive, flats[i].record, &width, &height, NULL) ||
		    !lf_world_look_is_tree(width, height))
			continue;
		shape = lf_world_look_tree_shape(climate, winter, flats[i].frame_seed);
		mesh = tree_mesh_for(self, shape, climate, winter, (flats[i].frame_seed >> 12) % TREE_VARIANTS);

		/* translate * rotateY * scale(height): the tree stands where
		 * the billboard stood and is as tall */
		yaw = (gfloat)((flats[i].frame_seed >> 20) % 360u) * (gfloat)(G_PI / 180.0);
		c = cosf(yaw);
		s = sinf(yaw);
		memset(&m, 0, sizeof(m));
		m.m0 = c * height;
		m.m2 = -s * height;
		m.m5 = height;
		m.m8 = s * height;
		m.m10 = c * height;
		m.m12 = flats[i].position[0];
		m.m13 = flats[i].position[1];
		m.m14 = flats[i].position[2];
		m.m15 = 1.0f;
		matrix = grl_matrix_copy(&m);
		if (pixel->trees == NULL) {
			pixel->trees = lrg_static_batch_new();
			/* small chunks: the culling of draw_trees() works per chunk */
			lrg_static_batch_set_max_chunk_vertices(pixel->trees, TREE_CHUNK_VERTICES);
		}
		if (!lrg_tree_mesh_add_to_batch(mesh, pixel->trees, matrix, 0, 0, &error)) {
			g_debug("world look: map pixel (%d, %d): tree skipped: %s", map_pixel_x, map_pixel_y,
			        error->message);
			continue;
		}
		taken[i] = TRUE;
		n++;
	}
	pixel->n_trees = n;
	self->n_trees += n;
	return n;
}

/* ================================================================== */
/* Tile lookups in absolute coordinates                                 */

/*
 * tile_at:
 * The loaded pixel and tile under absolute (X east, Z south) @ax, @az:
 * pixel (floor(X / S), floor(Z / S)), column from the west edge, row
 * counted northward from the south edge.  FALSE where nothing is
 * streamed.
 */
static LookPixel *
tile_at(
	LfWorldLook *self,
	gdouble      ax,
	gdouble      az,
	gint        *out_column,
	gint        *out_row
){
	LookPixel *pixel;
	gint px;
	gint py;
	gint column;
	gint south;

	px = (gint)floor(ax / (gdouble)LF_TERRAIN_SIZE);
	py = (gint)floor(az / (gdouble)LF_TERRAIN_SIZE);
	pixel = (LookPixel *)g_hash_table_lookup(self->pixels, pixel_key(px, py));
	if (pixel == NULL || pixel->tiles == NULL)
		return NULL;
	column = (gint)floor((ax - (gdouble)px * LF_TERRAIN_SIZE) / (gdouble)LF_TERRAIN_TILE_SIZE);
	south = (gint)floor((az - (gdouble)py * LF_TERRAIN_SIZE) / (gdouble)LF_TERRAIN_TILE_SIZE);
	*out_column = CLAMP(column, 0, TDIM - 1);
	*out_row = TDIM - 1 - CLAMP(south, 0, TDIM - 1);
	return pixel;
}

static gboolean
water_at(
	LfWorldLook *self,
	gdouble      ax,
	gdouble      az
){
	LookPixel *pixel;
	gint column;
	gint row;

	pixel = tile_at(self, ax, az, &column, &row);
	return pixel != NULL && pixel->has_water &&
	       tile_record(pixel->tiles, column, row) == LF_TERRAIN_TILE_WATER;
}

/* ================================================================== */
/* Water                                                                */

typedef struct {
	LfWorldLook *look;
	gdouble      origin[3];
} FoamCtx;

/* the shore factor at a draw-space point, bilinear over tile centres */
static gfloat
foam_at(
	gfloat   x,
	gfloat   z,
	gpointer user_data
){
	FoamCtx *ctx = (FoamCtx *)user_data;
	gdouble ax;
	gdouble az;
	gfloat sum;
	gint k;

	ax = (gdouble)x + ctx->origin[0];
	az = (gdouble)z + ctx->origin[2];
	sum = 0.0f;
	for (k = 0; k < 4; k++) {
		LookPixel *pixel;
		gint column;
		gint row;

		pixel = tile_at(ctx->look, ax + ((k & 1) ? 0.5 : -0.5) * LF_TERRAIN_TILE_SIZE,
		                az + ((k & 2) ? 0.5 : -0.5) * LF_TERRAIN_TILE_SIZE, &column, &row);
		if (pixel != NULL && pixel->shore != NULL)
			sum += pixel->shore[(gsize)row * TDIM + column];
	}
	return sum * 0.25f;
}

/* does the absolute block [x0, x0 + side) x [z0, z0 + side) hold water? */
static gboolean
block_has_water(
	LfWorldLook *self,
	gdouble      x0,
	gdouble      z0,
	gdouble      side
){
	gdouble step;
	gdouble x;
	gdouble z;

	step = LF_TERRAIN_TILE_SIZE * 2.0;
	for (z = z0 + step * 0.5; z < z0 + side; z += step)
		for (x = x0 + step * 0.5; x < x0 + side; x += step)
			if (water_at(self, x, z))
				return TRUE;
	return FALSE;
}

/* the sea's colours by climate */
static void
water_colours(
	gint      world_climate,
	GrlColor *shallow,
	GrlColor *deep
){
	shallow->a = 255;
	deep->a = 255;
	switch (world_climate) {
	case CLIMATE_DESERT:
	case CLIMATE_DESERT_HOT:
	case CLIMATE_SUBTROPICAL:
		shallow->r = 70; shallow->g = 150; shallow->b = 140;
		deep->r = 18; deep->g = 70; deep->b = 92;
		break;
	case CLIMATE_SWAMP:
	case CLIMATE_RAINFOREST:
		shallow->r = 70; shallow->g = 96; shallow->b = 64;
		deep->r = 26; deep->g = 48; deep->b = 40;
		break;
	default:
		shallow->r = 58; shallow->g = 110; shallow->b = 112;
		deep->r = 16; deep->g = 50; deep->b = 70;
		break;
	}
}

static void
colour_from(
	const gfloat *rgb,
	gfloat        scale,
	GrlColor     *out
){
	out->r = (guint8)CLAMP(rgb[0] * scale * 255.0f, 0.0f, 255.0f);
	out->g = (guint8)CLAMP(rgb[1] * scale * 255.0f, 0.0f, 255.0f);
	out->b = (guint8)CLAMP(rgb[2] * scale * 255.0f, 0.0f, 255.0f);
	out->a = 255;
}

/* the sky, sun and colours of this frame on a water surface */
static void
water_frame(
	LfWorldLook     *self,
	LrgWaterSurface *water
){
	GrlColor horizon;
	GrlColor zenith;
	GrlColor sun;
	GrlColor shallow;
	GrlColor deep;
	GrlColor foam;
	gfloat zen[3];

	colour_from(self->horizon, 1.0f, &horizon);
	/* the zenith: the horizon deepened towards blue */
	zen[0] = self->horizon[0] * 0.55f;
	zen[1] = self->horizon[1] * 0.7f;
	zen[2] = MIN(self->horizon[2] * 1.05f, 1.0f);
	colour_from(zen, 1.0f, &zenith);
	colour_from(self->sun_rgb, 1.0f, &sun);
	water_colours(self->world_climate, &shallow, &deep);
	foam.r = 228; foam.g = 236; foam.b = 238; foam.a = 255;
	lrg_water_surface_set_sky(water, &horizon, &zenith);
	lrg_water_surface_set_sun(water, self->sun_dir, &sun);
	lrg_water_surface_set_colors(water, &shallow, &deep, &foam);
}

static LrgWaterSurface *
new_sea(gboolean waves)
{
	LrgWaterSurface *water;
	LrgWaterWave wave;

	water = lrg_water_surface_new();
	if (!waves) {
		lrg_water_surface_set_wave_count(water, 0);
		return water;
	}
	/* swell long enough for the 4-unit grid (wavelength >= 12) */
	wave.direction[0] = 1.0f; wave.direction[1] = 0.3f;
	wave.amplitude = 0.22f; wave.wavelength = 26.0f; wave.speed = 3.2f; wave.steepness = 0.45f;
	lrg_water_surface_set_wave(water, 0, &wave);
	wave.direction[0] = 0.35f; wave.direction[1] = 1.0f;
	wave.amplitude = 0.12f; wave.wavelength = 15.0f; wave.speed = 2.4f; wave.steepness = 0.45f;
	lrg_water_surface_set_wave(water, 1, &wave);
	wave.direction[0] = -0.8f; wave.direction[1] = 0.5f;
	wave.amplitude = 0.06f; wave.wavelength = 12.0f; wave.speed = 2.0f; wave.steepness = 0.4f;
	lrg_water_surface_set_wave(water, 2, &wave);
	lrg_water_surface_set_wave_count(water, 3);
	lrg_water_surface_set_optics(water, 0.3f, 0.85f, 0.025f, 40.0f);
	return water;
}

/*
 * build_water:
 * The near window (4 x 4 NEAR_BLOCK patches with waves around the
 * camera, two on each side of it) and the flat far patches out to the
 * view's reach, wherever a block holds water tiles, at the sea level
 * (the ocean elevation every water tile of the terrain lies at) just
 * above the tiles' troughs.
 */
static void
build_water(
	LfWorldLook   *self,
	LfOverworld   *overworld,
	const gdouble *origin,
	gint64         wx,
	gint64         wz,
	gfloat         reach
){
	g_autoptr(GError) error = NULL;
	FoamCtx ctx;
	gdouble near_x0;
	gdouble near_z0;
	gdouble near_side;
	gdouble far_x0;
	gdouble far_z0;
	gint n_far;
	gfloat sea;
	gint i;
	gint j;

	if (self->water_near == NULL) {
		self->water_near = new_sea(TRUE);
		self->water_far = new_sea(FALSE);
	}
	lrg_water_surface_clear(self->water_near);
	lrg_water_surface_clear(self->water_far);
	lrg_water_surface_set_origin(self->water_near, origin[0], origin[2]);
	lrg_water_surface_set_origin(self->water_far, origin[0], origin[2]);
	ctx.look = self;
	memcpy(ctx.origin, origin, sizeof(ctx.origin));

	sea = LF_TERRAIN_OCEAN_ELEVATION * lf_terrain_sampler_get_terrain_scale(lf_overworld_get_sampler(overworld)) +
	      lrg_water_surface_get_max_height(self->water_near) + WATER_LIFT - (gfloat)origin[1];

	/* near: the window starts at block (wx - 2, wz - 2) */
	near_x0 = (gdouble)(wx - 2) * NEAR_BLOCK;
	near_z0 = (gdouble)(wz - 2) * NEAR_BLOCK;
	near_side = 4.0 * NEAR_BLOCK;
	for (j = 0; j < 4; j++) {
		for (i = 0; i < 4; i++) {
			gdouble x0 = near_x0 + (gdouble)i * NEAR_BLOCK;
			gdouble z0 = near_z0 + (gdouble)j * NEAR_BLOCK;

			if (!block_has_water(self, x0, z0, NEAR_BLOCK))
				continue;
			if (!lrg_water_surface_add_grid(self->water_near, (gfloat)(x0 - origin[0]), (gfloat)(z0 - origin[2]),
			                                (gfloat)(x0 + NEAR_BLOCK - origin[0]),
			                                (gfloat)(z0 + NEAR_BLOCK - origin[2]), sea, NEAR_CELLS,
			                                NEAR_CELLS, foam_at, &ctx, &error)) {
				g_warning("world look: water: %s", error->message);
				g_clear_error(&error);
			}
		}
	}

	/* far: FAR_BLOCK squares around the window, outside it */
	n_far = (gint)ceil((gdouble)reach / FAR_BLOCK);
	far_x0 = floor(near_x0 / FAR_BLOCK) * FAR_BLOCK;
	far_z0 = floor(near_z0 / FAR_BLOCK) * FAR_BLOCK;
	for (j = -n_far; j <= n_far + 2; j++) {
		for (i = -n_far; i <= n_far + 2; i++) {
			gdouble x0 = far_x0 + (gdouble)i * FAR_BLOCK;
			gdouble z0 = far_z0 + (gdouble)j * FAR_BLOCK;

			/* the near window is FAR_BLOCK-aligned (wx is even) */
			if (x0 >= near_x0 && x0 < near_x0 + near_side && z0 >= near_z0 && z0 < near_z0 + near_side)
				continue;
			if (!block_has_water(self, x0, z0, FAR_BLOCK))
				continue;
			if (!lrg_water_surface_add_grid(self->water_far, (gfloat)(x0 - origin[0]), (gfloat)(z0 - origin[2]),
			                                (gfloat)(x0 + FAR_BLOCK - origin[0]),
			                                (gfloat)(z0 + FAR_BLOCK - origin[2]), sea, FAR_CELLS, FAR_CELLS,
			                                foam_at, &ctx, &error)) {
				g_warning("world look: water: %s", error->message);
				g_clear_error(&error);
			}
		}
	}
	self->water_built = TRUE;
	self->water_window[0] = wx;
	self->water_window[1] = wz;
	memcpy(self->water_origin, origin, sizeof(self->water_origin));
	self->water_serial = self->serial;
	self->water_reach = reach;
}

guint
lf_world_look_river_water(
	LfTerrainSample  *sample,
	gfloat          **out_y,
	guint8          **out_cells
){
	const gfloat *levels;
	const gfloat *heights;
	g_autofree gfloat *y = NULL;
	g_autofree guint8 *cells = NULL;
	gfloat scale;
	guint wet;
	gint k;
	gint c;

	g_return_val_if_fail(sample != NULL, 0);
	g_return_val_if_fail(out_y != NULL && out_cells != NULL, 0);

	*out_y = NULL;
	*out_cells = NULL;
	levels = lf_terrain_sample_get_river_water(sample);
	heights = lf_terrain_sample_get_heights(sample, NULL);
	if (levels == NULL || heights == NULL)
		return 0;
	scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(sample);
	/* draw order: row k from the north edge is the heights' row HDIM - 1 - k */
	y = g_new(gfloat, (gsize)HDIM_LOOK * HDIM_LOOK);
	for (k = 0; k < HDIM_LOOK; k++)
		for (c = 0; c < HDIM_LOOK; c++)
			y[(gsize)k * HDIM_LOOK + c] = levels[(gsize)(HDIM_LOOK - 1 - k) * HDIM_LOOK + c] * scale;
	/* a cell holds water when its corners are in the channel and the water
	 * stands above the ground at one of them at least */
	cells = g_new0(guint8, N_TILES);
	wet = 0;
	for (k = 0; k < TDIM; k++) {
		for (c = 0; c < TDIM; c++) {
			gboolean in_channel;
			gboolean above;
			gint corner;

			in_channel = TRUE;
			above = FALSE;
			for (corner = 0; corner < 4; corner++) {
				gint ck = k + corner / 2;
				gint cc = c + corner % 2;
				gsize at = (gsize)(HDIM_LOOK - 1 - ck) * HDIM_LOOK + (gsize)cc;

				if (isnan(levels[at])) {
					in_channel = FALSE;
					break;
				}
				if ((levels[at] - heights[at]) * scale > RIVER_MIN_DEPTH)
					above = TRUE;
			}
			if (in_channel && above) {
				cells[(gsize)k * TDIM + c] = 1;
				wet++;
			}
		}
	}
	if (wet == 0)
		return 0;
	*out_y = (gfloat *)g_steal_pointer(&y);
	*out_cells = (guint8 *)g_steal_pointer(&cells);
	return wet;
}

guint
lf_world_look_raised_water(
	LfTerrainSample  *sample,
	gfloat          **inout_y,
	guint8          **inout_cells
){
	const guint8 *tiles;
	const gfloat *heights;
	g_autofree gfloat *top = NULL;
	gfloat scale;
	gfloat sea;
	guint added;
	gsize n_tiles;
	gint k;
	gint c;

	g_return_val_if_fail(sample != NULL, 0);
	g_return_val_if_fail(inout_y != NULL && inout_cells != NULL, 0);

	tiles = lf_terrain_sample_get_tilemap(sample, &n_tiles);
	heights = lf_terrain_sample_get_heights(sample, NULL);
	if (tiles == NULL || heights == NULL || n_tiles != N_TILES)
		return 0;
	scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(sample);
	sea = LF_TERRAIN_OCEAN_ELEVATION * lf_terrain_sample_get_terrain_scale(sample);

	/* --- the raised water cells and the highest ground under each
	 * (NaN: no raised water there) --- */
	top = g_new(gfloat, N_TILES);
	added = 0;
	for (k = 0; k < TDIM; k++) {
		for (c = 0; c < TDIM; c++) {
			gfloat lowest;
			gfloat highest;
			gint corner;

			top[(gsize)k * TDIM + c] = NAN;
			/* draw order row k is the tilemap's row TDIM - 1 - k */
			if ((tiles[(gsize)(TDIM - 1 - k) * TDIM + c] & LF_TERRAIN_TILE_RECORD_MASK) !=
			    LF_TERRAIN_TILE_WATER)
				continue;
			lowest = G_MAXFLOAT;
			highest = -G_MAXFLOAT;
			for (corner = 0; corner < 4; corner++) {
				gint ck = k + corner / 2;
				gint cc = c + corner % 2;
				gfloat h = heights[(gsize)(HDIM_LOOK - 1 - ck) * HDIM_LOOK + cc] * scale;

				lowest = MIN(lowest, h);
				highest = MAX(highest, h);
			}
			if (lowest <= sea + RAISED_WATER_MARGIN)
				continue;   /* the sea's own water */
			/* a cell beside a river or a pond whose level stands under
			 * its ground (or less than RAISED_WATER_DEPTH over it) is that
			 * water's shore: one surface, the river's */
			for (corner = 0; *inout_y != NULL && corner < 4; corner++) {
				gfloat level = (*inout_y)[(gsize)(k + corner / 2) * HDIM_LOOK + (gsize)(c + corner % 2)];

				if (!isnan(level) && level < highest + RAISED_WATER_DEPTH)
					break;
			}
			if (*inout_y != NULL && corner < 4)
				continue;
			top[(gsize)k * TDIM + c] = highest;
		}
	}

	/* --- pack-finish: each vertex at the highest ground of the raised
	 * cells around it, a little over.  Laid on each corner's own ground
	 * the surface split its quads along the other diagonal from the
	 * terrain's, so on a carved bed half of every cell dipped under the
	 * ground (World of Daggerfall's rivers showed light and dark
	 * triangles); this way no cell's ground, along either diagonal,
	 * reaches its water, and the surface stays level across the channel
	 * (docs/look/world-look.org, "Raised water") --- */
	for (k = 0; k <= TDIM; k++) {
		for (c = 0; c <= TDIM; c++) {
			gsize at = (gsize)k * HDIM_LOOK + (gsize)c;
			gfloat level;
			gint dk;
			gint dc;

			level = -G_MAXFLOAT;
			for (dk = -1; dk <= 0; dk++) {
				for (dc = -1; dc <= 0; dc++) {
					gint ck = k + dk;
					gint cc = c + dc;
					gfloat t;

					if (ck < 0 || ck >= TDIM || cc < 0 || cc >= TDIM)
						continue;
					t = top[(gsize)ck * TDIM + cc];
					if (!isnan(t))
						level = MAX(level, t);
				}
			}
			if (level == -G_MAXFLOAT)
				continue;
			if (*inout_y == NULL) {
				gsize i;

				*inout_y = g_new(gfloat, (gsize)HDIM_LOOK * HDIM_LOOK);
				for (i = 0; i < (gsize)HDIM_LOOK * HDIM_LOOK; i++)
					(*inout_y)[i] = NAN;
				*inout_cells = g_new0(guint8, N_TILES);
			}
			/* a river's level wins */
			if (isnan((*inout_y)[at]))
				(*inout_y)[at] = level + RAISED_WATER_DEPTH;
		}
	}
	for (k = 0; k < TDIM; k++) {
		for (c = 0; c < TDIM; c++) {
			if (isnan(top[(gsize)k * TDIM + c]) || (*inout_cells)[(gsize)k * TDIM + c] != 0)
				continue;
			(*inout_cells)[(gsize)k * TDIM + c] = 1;
			added++;
		}
	}
	return added;
}

guint
lf_world_look_fill_inland_water(
	LfWorldLook   *self,
	LfWater       *water,
	const gdouble *origin,
	gdouble        ax0,
	gdouble        az0,
	gdouble        ax1,
	gdouble        az1,
	gint           level
){
	GHashTableIter iter;
	gpointer value;
	guint added;

	g_return_val_if_fail(LF_IS_WORLD_LOOK(self), 0);
	g_return_val_if_fail(LF_IS_WATER(water), 0);
	g_return_val_if_fail(origin != NULL, 0);

	added = 0;
	g_hash_table_iter_init(&iter, self->pixels);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		LookPixel *pixel = (LookPixel *)value;
		gdouble px0;
		gdouble pz0;
		gint c0;
		gint c1;
		gint k0;
		gint k1;
		gint k;
		gint c;

		if (pixel->volume_y == NULL)
			continue;
		/* the pixel's cells, draw order: column c east from its west
		 * edge, row k south from its north edge (engine -Z is north) */
		px0 = (gdouble)pixel->x * LF_TERRAIN_SIZE;
		pz0 = (gdouble)pixel->y * LF_TERRAIN_SIZE;
		if (px0 > ax1 || px0 + LF_TERRAIN_SIZE < ax0 || pz0 > az1 || pz0 + LF_TERRAIN_SIZE < az0)
			continue;
		c0 = CLAMP((gint)floor((ax0 - px0) / LF_TERRAIN_TILE_SIZE), 0, TDIM - 1);
		c1 = CLAMP((gint)floor((ax1 - px0) / LF_TERRAIN_TILE_SIZE), 0, TDIM - 1);
		k0 = CLAMP((gint)floor((az0 - pz0) / LF_TERRAIN_TILE_SIZE), 0, TDIM - 1);
		k1 = CLAMP((gint)floor((az1 - pz0) / LF_TERRAIN_TILE_SIZE), 0, TDIM - 1);
		for (k = k0; k <= k1; k++) {
			gint run_start;
			gfloat run_y;

			/* a row's wet cells, a run of one level as one region */
			run_start = -1;
			run_y = 0.0f;
			for (c = c0; c <= c1 + 1; c++) {
				gfloat y;
				gboolean wet;

				wet = FALSE;
				y = 0.0f;
				/* the cell's surface: its corners' level as drawn, a shore
				 * cell its wet neighbours' (lf_world_look_volume_levels()) */
				if (c <= c1 && !isnan(pixel->volume_y[(gsize)k * TDIM + c])) {
					wet = TRUE;
					y = pixel->volume_y[(gsize)k * TDIM + c];
				}
				if (run_start >= 0 && (!wet || fabsf(y - run_y) > 0.005f)) {
					lf_water_add_region(water,
					                    (gfloat)(px0 + (gdouble)run_start * LF_TERRAIN_TILE_SIZE - origin[0]),
					                    (gfloat)(pz0 + (gdouble)k * LF_TERRAIN_TILE_SIZE - origin[2]),
					                    (gfloat)(px0 + (gdouble)c * LF_TERRAIN_TILE_SIZE - origin[0]),
					                    (gfloat)(pz0 + (gdouble)(k + 1) * LF_TERRAIN_TILE_SIZE - origin[2]),
					                    (gfloat)((gdouble)run_y - origin[1]), level);
					added++;
					run_start = -1;
				}
				if (wet && run_start < 0) {
					run_start = c;
					run_y = y;
				}
			}
		}
	}
	return added;
}

/*
 * eye_under_inland:
 * pack-close: whether @eye (draw space) is under the inland water drawn
 * over it: the wet cell of the river and raised water under its X/Z
 * (lf_world_look_river_water() / _raised_water()), its corners' mean
 * level and the drawn lift above the eye.
 */
static gboolean
eye_under_inland(
	LfWorldLook   *self,
	const gdouble *origin,
	const gfloat  *eye
){
	LookPixel *pixel;
	gdouble ax;
	gdouble az;
	gfloat sum;
	gint px;
	gint py;
	gint c;
	gint k;
	gint n;
	gint corner;

	ax = (gdouble)eye[0] + origin[0];
	az = (gdouble)eye[2] + origin[2];
	px = (gint)floor(ax / (gdouble)LF_TERRAIN_SIZE);
	py = (gint)floor(az / (gdouble)LF_TERRAIN_SIZE);
	pixel = (LookPixel *)g_hash_table_lookup(self->pixels, pixel_key(px, py));
	if (pixel == NULL || pixel->river_y == NULL || pixel->river_cells == NULL)
		return FALSE;
	c = CLAMP((gint)floor((ax - (gdouble)px * LF_TERRAIN_SIZE) / LF_TERRAIN_TILE_SIZE), 0, TDIM - 1);
	k = CLAMP((gint)floor((az - (gdouble)py * LF_TERRAIN_SIZE) / LF_TERRAIN_TILE_SIZE), 0, TDIM - 1);
	if (pixel->river_cells[(gsize)k * TDIM + c] == 0)
		return FALSE;
	sum = 0.0f;
	n = 0;
	for (corner = 0; corner < 4; corner++) {
		gfloat v = pixel->river_y[(gsize)(k + corner / 2) * HDIM_LOOK + (gsize)(c + corner % 2)];

		if (!isnan(v)) {
			sum += v;
			n++;
		}
	}
	return n > 0 && (gdouble)eye[1] + origin[1] < (gdouble)(sum / (gfloat)n + RIVER_LIFT);
}

/*
 * shore_cells:
 * pack-close: the cells of @pixel to draw the river water over: its wet
 * cells and the shore cells its volume reaches into
 * (lf_world_look_volume_levels()); a shore cell's corners that have no
 * river level take its volume's (draw space, into @lifted).  NULL when
 * the pixel has no shore cells (draw its wet cells).
 */
static guint8 *
shore_cells(
	LookPixel     *pixel,
	gfloat        *lifted,
	const gdouble *origin
){
	guint8 *cells;
	gboolean any;
	gint k;
	gint c;

	if (pixel->volume_y == NULL || pixel->river_cells == NULL)
		return NULL;
	cells = (guint8 *)g_memdup2(pixel->river_cells, N_TILES);
	any = FALSE;
	for (k = 0; k < TDIM; k++) {
		for (c = 0; c < TDIM; c++) {
			gfloat level;
			gint corner;

			level = pixel->volume_y[(gsize)k * TDIM + c];
			if (cells[(gsize)k * TDIM + c] != 0 || isnan(level))
				continue;
			cells[(gsize)k * TDIM + c] = 1;
			any = TRUE;
			for (corner = 0; corner < 4; corner++) {
				gsize at = (gsize)(k + corner / 2) * HDIM_LOOK + (gsize)(c + corner % 2);

				if (isnan(pixel->river_y[at]))
					lifted[at] = MAX(lifted[at] + (gfloat)origin[1] < -999.0f ? -G_MAXFLOAT : lifted[at],
					                 level - (gfloat)origin[1]);
			}
		}
	}
	if (!any) {
		g_free(cells);
		return NULL;
	}
	return cells;
}

/*
 * draw_rivers:
 * gaps G8 (U14.3 / U10.2): the water in the river beds of every streamed
 * pixel, one heightfield patch a pixel that draws its wet cells only,
 * with a gentle ripple; rebuilt when a pixel streams or the origin moves.
 * Drawn after the sea so the frame it reflects holds the sea too.
 */
static void
draw_rivers(
	LfWorldLook  *self,
	LfOverworld  *overworld,
	const gfloat *eye
){
	gdouble origin[3];

	lf_streaming_plan_get_absolute_origin(lf_overworld_get_streaming_plan(overworld), origin);
	if (!self->rivers_built || self->serial != self->rivers_serial ||
	    memcmp(origin, self->rivers_origin, sizeof(origin)) != 0) {
		GHashTableIter iter;
		gpointer value;

		if (self->rivers == NULL) {
			self->rivers = new_sea(TRUE);
			lrg_water_surface_set_wave_scale(self->rivers, 0.15f);
		}
		lrg_water_surface_clear(self->rivers);
		lrg_water_surface_set_origin(self->rivers, origin[0], origin[2]);
		g_hash_table_iter_init(&iter, self->pixels);
		while (g_hash_table_iter_next(&iter, NULL, &value)) {
			LookPixel *pixel = (LookPixel *)value;
			g_autofree gfloat *lifted = NULL;
			g_autofree guint8 *shore = NULL;
			g_autoptr(GError) error = NULL;
			gfloat x0;
			gfloat z0;
			gsize i;

			if (pixel->river_y == NULL)
				continue;
			x0 = (gfloat)((gdouble)pixel->x * LF_TERRAIN_SIZE - origin[0]);
			z0 = (gfloat)((gdouble)pixel->y * LF_TERRAIN_SIZE - origin[2]);
			lifted = g_new(gfloat, (gsize)HDIM_LOOK * HDIM_LOOK);
			for (i = 0; i < (gsize)HDIM_LOOK * HDIM_LOOK; i++)
				lifted[i] = isnan(pixel->river_y[i]) ? (gfloat)(-1000.0 - origin[1]) :
				            pixel->river_y[i] + RIVER_LIFT - (gfloat)origin[1];
			/* pack-close: the shore cells the volume reaches into are
			 * drawn too, their outer corners at their volume's level, so
			 * the surface seen from under the water meets the bank */
			shore = shore_cells(pixel, lifted, origin);
			if (!lrg_water_surface_add_heightfield(self->rivers, x0, z0, x0 + (gfloat)LF_TERRAIN_SIZE,
			                                       z0 + (gfloat)LF_TERRAIN_SIZE, TDIM, TDIM, lifted,
			                                       shore != NULL ? shore : pixel->river_cells, NULL, NULL,
			                                       &error))
				g_warning("world look: river water (%d, %d): %s", pixel->x, pixel->y,
				          error->message);
		}
		self->rivers_built = TRUE;
		self->rivers_serial = self->serial;
		memcpy(self->rivers_origin, origin, sizeof(origin));
	}
	if (lrg_water_surface_get_patch_count(self->rivers) == 0)
		return;
	water_frame(self, self->rivers);
	/* pack-close: seen from under it, the surface takes no copy of the
	 * frame: its reflection and refraction sample the screen as a viewer
	 * above would see it, which from below drew pieces of the shore and
	 * the sky (cut at the screen's edges of the reflected points: the
	 * seam of a dive) through the underwater tint; without the copy it
	 * blends its own colour, as the sea's does from below */
	if (eye_under_inland(self, origin, eye))
		lrg_water_surface_drop_scene(self->rivers);
	else
		(void)lrg_water_surface_capture_scene(self->rivers);
	lrg_water_surface_draw(self->rivers, eye, (gfloat)fmod(self->time, 3600.0));
}

static void
draw_water(
	LfWorldLook  *self,
	LfOverworld  *overworld,
	const gfloat *eye
){
	gdouble origin[3];
	gdouble ax;
	gdouble az;
	gint64 wx;
	gint64 wz;
	gfloat reach;

	lf_streaming_plan_get_absolute_origin(lf_overworld_get_streaming_plan(overworld), origin);
	ax = (gdouble)eye[0] + origin[0];
	az = (gdouble)eye[2] + origin[2];
	/* the window's corner block, kept even so it lines up with FAR_BLOCK */
	wx = ((gint64)floor(ax / FAR_BLOCK + 0.5)) * 2;
	wz = ((gint64)floor(az / FAR_BLOCK + 0.5)) * 2;
	reach = lf_overworld_get_draw_distance(overworld);
	if (!self->water_built || wx != self->water_window[0] || wz != self->water_window[1] ||
	    memcmp(origin, self->water_origin, sizeof(origin)) != 0 || self->serial != self->water_serial ||
	    reach != self->water_reach)
		build_water(self, overworld, origin, wx, wz, reach);
	if (lrg_water_surface_get_patch_count(self->water_near) == 0 &&
	    lrg_water_surface_get_patch_count(self->water_far) == 0)
		return;

	water_frame(self, self->water_near);
	water_frame(self, self->water_far);
	/* the frame so far, for the near water's reflection and refraction
	 * (without a copy it blends instead); the far patches always blend */
	/* pack-close: from under the sea, no copy either (draw_rivers()) */
	if ((gdouble)eye[1] + origin[1] <
	    (gdouble)(LF_TERRAIN_OCEAN_ELEVATION * lf_terrain_sampler_get_terrain_scale(lf_overworld_get_sampler(overworld))))
		lrg_water_surface_drop_scene(self->water_near);
	else
		(void)lrg_water_surface_capture_scene(self->water_near);
	lrg_water_surface_draw(self->water_near, eye, (gfloat)fmod(self->time, 3600.0));
	lrg_water_surface_draw(self->water_far, eye, (gfloat)fmod(self->time, 3600.0));
}

/* ================================================================== */
/* Grass                                                                */

static gboolean
grass_ground(
	gfloat    x,
	gfloat    z,
	gfloat   *out_y,
	gpointer  user_data
){
	return lf_overworld_get_ground_height(LF_OVERWORLD(user_data), x, z, out_y);
}

/* the grass colours of a climate (base, tip) */
static void
grass_colours(
	gint      world_climate,
	GrlColor *base,
	GrlColor *tip
){
	base->a = 255;
	tip->a = 255;
	switch (world_climate) {
	case CLIMATE_DESERT:
	case CLIMATE_DESERT_HOT:
		base->r = 96; base->g = 92; base->b = 52;
		tip->r = 176; tip->g = 162; tip->b = 100;
		break;
	case CLIMATE_SWAMP:
	case CLIMATE_HAUNTED:
		base->r = 44; base->g = 56; base->b = 30;
		tip->r = 104; tip->g = 118; tip->b = 62;
		break;
	case CLIMATE_MOUNTAIN:
	case CLIMATE_MOUNT_WOODS:
		base->r = 40; base->g = 66; base->b = 34;
		tip->r = 104; tip->g = 132; tip->b = 70;
		break;
	default:
		base->r = 30; base->g = 56; base->b = 22;
		tip->r = 78; tip->g = 112; tip->b = 44;
		break;
	}
}

static void
build_grass(
	LfWorldLook   *self,
	LfOverworld   *overworld,
	const gdouble *origin,
	gint64         cx,
	gint64         cz
){
	GrlColor base;
	GrlColor tip;
	gint64 radius;
	gint64 i;
	gint64 j;

	if (self->grass == NULL) {
		self->grass = lrg_grass_field_new(0x67726173u);
		lrg_grass_field_set_cell_size(self->grass, GRASS_CELL);
		lrg_grass_field_set_blades_per_cell(self->grass, 16);
		lrg_grass_field_set_blade_size(self->grass, 0.22f, 0.5f, 0.18f, 0.32f);
	}
	lrg_grass_field_set_fade(self->grass, (gfloat)self->settings.grass_distance * 0.7f,
	                         (gfloat)self->settings.grass_distance);
	grass_colours(self->world_climate, &base, &tip);
	lrg_grass_field_set_colors(self->grass, &base, &tip);
	lrg_grass_field_set_wind(self->grass, 0.07f, 1.7f);

	g_array_set_size(self->blades, 0);
	radius = (gint64)ceil(self->settings.grass_distance / GRASS_CELL) + GRASS_REBUILD_CELLS;
	for (j = -radius; j <= radius; j++) {
		for (i = -radius; i <= radius; i++) {
			LookPixel *pixel;
			gdouble ax;
			gdouble az;
			gfloat density;
			gint column;
			gint row;

			if (i * i + j * j > radius * radius)
				continue;
			ax = ((gdouble)(cx + i) + 0.5) * GRASS_CELL;
			az = ((gdouble)(cz + j) + 0.5) * GRASS_CELL;
			pixel = tile_at(self, ax, az, &column, &row);
			if (pixel == NULL)
				continue;
			density = lf_world_look_grass_density(pixel->world_climate, self->winter,
			                                      tile_record(pixel->tiles, column, row)) *
			          (gfloat)self->settings.grass_density;
			if (density <= 0.0f)
				continue;
			lrg_grass_field_place_cell(self->grass, cx + i, cz + j, density, origin[0], origin[2],
			                           grass_ground, overworld, self->blades);
		}
	}
	lrg_grass_field_set_blades(self->grass, (const LrgGrassBlade *)self->blades->data, self->blades->len);
	self->grass_built = TRUE;
	self->grass_cell[0] = cx;
	self->grass_cell[1] = cz;
	memcpy(self->grass_origin, origin, sizeof(self->grass_origin));
	self->grass_serial = self->serial;
	self->grass_key = self->settings.grass_density * 1000.0 + self->settings.grass_distance +
	                  (self->winter ? 0.5 : 0.0);
	self->grass_ground = overworld;
}

static void
draw_grass(
	LfWorldLook  *self,
	LfOverworld  *overworld,
	const gfloat *eye
){
	gdouble origin[3];
	gint64 cx;
	gint64 cz;
	gdouble key;

	lf_streaming_plan_get_absolute_origin(lf_overworld_get_streaming_plan(overworld), origin);
	cx = (gint64)floor(((gdouble)eye[0] + origin[0]) / GRASS_CELL);
	cz = (gint64)floor(((gdouble)eye[2] + origin[2]) / GRASS_CELL);
	key = self->settings.grass_density * 1000.0 + self->settings.grass_distance + (self->winter ? 0.5 : 0.0);
	if (!self->grass_built || ABS(cx - self->grass_cell[0]) >= GRASS_REBUILD_CELLS ||
	    ABS(cz - self->grass_cell[1]) >= GRASS_REBUILD_CELLS ||
	    memcmp(origin, self->grass_origin, sizeof(origin)) != 0 || self->serial != self->grass_serial ||
	    key != self->grass_key || overworld != self->grass_ground)
		build_grass(self, overworld, origin, cx, cz);
	lrg_grass_field_draw(self->grass, eye, (gfloat)fmod(self->time, 3600.0));
}

/* ================================================================== */
/* Horizon ring                                                         */

typedef struct {
	LfWoodsFile *woods;
	LfMapsFile  *maps;
	gfloat       scale;
	gboolean     winter;
	GHashTable  *large;   /* pixel key -> mean of the inner 3 x 3 relief, + 1 */
	GHashTable  *places;  /* pixel keys that hold a location, or NULL */
} RingCtx;

static gfloat
large_mean(
	RingCtx *ctx,
	gint     px,
	gint     py
){
	gpointer key;
	gpointer found;
	guint8 src[25];
	guint sum;
	guint i;
	guint j;

	key = pixel_key(CLAMP(px, 0, LF_MAP_PIXEL_WIDTH - 1), CLAMP(py, 0, LF_MAP_PIXEL_HEIGHT - 1));
	found = g_hash_table_lookup(ctx->large, key);
	if (found != NULL)
		return (gfloat)(GPOINTER_TO_UINT(found) - 1u) / 9.0f;
	lf_woods_file_get_large_map_data(ctx->woods, CLAMP(px, 0, LF_MAP_PIXEL_WIDTH - 1),
	                                 CLAMP(py, 0, LF_MAP_PIXEL_HEIGHT - 1), src);
	sum = 0;
	for (j = 1; j < 4; j++)
		for (i = 1; i < 4; i++)
			sum += src[j * 5 + i];
	g_hash_table_insert(ctx->large, key, GUINT_TO_POINTER(sum + 1u));
	return (gfloat)sum / 9.0f;
}

/* ground colour of a climate base type */
static void
ring_colour(
	RingCtx *ctx,
	gint     px,
	gint     py,
	gboolean sea,
	guint8  *rgba)
{
	LfClimateSettings settings;
	guint32 h;
	gint jitter;
	guint8 c[3];

	if (sea) {
		c[0] = 34; c[1] = 66; c[2] = 86;
	} else {
		lf_maps_file_get_world_climate_settings(lf_maps_file_get_climate_index(ctx->maps, px, py), &settings);
		switch (settings.climate_type) {
		case LF_CLIMATE_BASE_TYPE_DESERT:
			c[0] = 168; c[1] = 142; c[2] = 98;
			break;
		case LF_CLIMATE_BASE_TYPE_MOUNTAIN:
			c[0] = 104; c[1] = 98; c[2] = 86;
			break;
		case LF_CLIMATE_BASE_TYPE_SWAMP:
			c[0] = 78; c[1] = 88; c[2] = 56;
			break;
		case LF_CLIMATE_BASE_TYPE_TEMPERATE:
		default:
			c[0] = 70; c[1] = 98; c[2] = 54;
			break;
		}
		if (ctx->winter && settings.climate_type != LF_CLIMATE_BASE_TYPE_DESERT) {
			c[0] = 214; c[1] = 218; c[2] = 226;
		}
	}
	/* a little variation per pixel so the ring is not flat paint */
	h = (guint32)(px * 73856093) ^ (guint32)(py * 19349663);
	jitter = (gint)(h % 17u) - 8;
	rgba[0] = (guint8)CLAMP(c[0] + jitter, 0, 255);
	rgba[1] = (guint8)CLAMP(c[1] + jitter, 0, 255);
	rgba[2] = (guint8)CLAMP(c[2] + jitter, 0, 255);
	rgba[3] = 255;
	if (ctx->places != NULL &&
	    g_hash_table_lookup(ctx->places, pixel_key(px, py)) != NULL)
		lf_world_look_brighten_place(rgba);
}

/*
 * place_pixels:
 * One walk of every region's location list.  The low 20 bits of a
 * location's map id are the map pixel (the same id the maps reader
 * uses).  A region that will not load is skipped: the ring still draws.
 */
static GHashTable *
place_pixels(LfMapsFile *maps)
{
	GHashTable *places;
	guint n;
	guint r;

	places = g_hash_table_new(g_direct_hash, g_direct_equal);
	if (!LF_IS_MAPS_FILE(maps))
		return places;
	n = lf_maps_file_get_region_count(maps);
	for (r = 0; r < n; r++) {
		g_autoptr(LfRegion) region = NULL;
		g_autoptr(GError) error = NULL;
		const LfLocationSummary *rows;
		guint count;
		guint i;

		region = lf_maps_file_get_region(maps, r, &error);
		if (region == NULL)
			continue;
		rows = lf_region_get_locations(region, &count);
		if (rows == NULL)
			continue;
		for (i = 0; i < count; i++) {
			gint x;
			gint y;

			lf_map_coords_get_pixel_from_pixel_id(rows[i].map_id & 0x000fffff, &x, &y);
			if (x < 0 || y < 0 || x >= LF_MAP_PIXEL_WIDTH || y >= LF_MAP_PIXEL_HEIGHT)
				continue;
			g_hash_table_insert(places, pixel_key(x, y), GINT_TO_POINTER(1));
		}
	}
	return places;
}

/*
 * ring_sample:
 * The coarse height of the world at an absolute point: the small height
 * map (bilinear between pixel centres) times LF_TERRAIN_BASE_HEIGHT_SCALE
 * plus the pixel's mean relief times LF_TERRAIN_NOISE_MAP_SCALE, never
 * below the ocean elevation (lf_terrain_generate_heights() without its
 * bicubic detail), in engine units.
 */
static gboolean
ring_sample(
	gdouble   x,
	gdouble   z,
	gfloat   *out_height,
	guint8   *out_rgba,
	gpointer  user_data
){
	RingCtx *ctx = (RingCtx *)user_data;
	gdouble fx;
	gdouble fz;
	gint px;
	gint py;
	gdouble tx;
	gdouble tz;
	gfloat h00;
	gfloat h10;
	gfloat h01;
	gfloat h11;
	gfloat base;
	gfloat scaled;

	fx = x / (gdouble)LF_TERRAIN_SIZE - 0.5;
	fz = z / (gdouble)LF_TERRAIN_SIZE - 0.5;
	px = (gint)floor(fx);
	py = (gint)floor(fz);
	if (px < -1 || py < -1 || px >= LF_MAP_PIXEL_WIDTH || py >= LF_MAP_PIXEL_HEIGHT)
		return FALSE;
	tx = fx - (gdouble)px;
	tz = fz - (gdouble)py;
	h00 = (gfloat)lf_woods_file_get_height_value(ctx->woods, px, py);
	h10 = (gfloat)lf_woods_file_get_height_value(ctx->woods, px + 1, py);
	h01 = (gfloat)lf_woods_file_get_height_value(ctx->woods, px, py + 1);
	h11 = (gfloat)lf_woods_file_get_height_value(ctx->woods, px + 1, py + 1);
	base = (gfloat)((h00 * (1.0 - tx) + h10 * tx) * (1.0 - tz) + (h01 * (1.0 - tx) + h11 * tx) * tz);
	px = (gint)floor(x / (gdouble)LF_TERRAIN_SIZE);
	py = (gint)floor(z / (gdouble)LF_TERRAIN_SIZE);
	scaled = base * LF_TERRAIN_BASE_HEIGHT_SCALE + large_mean(ctx, px, py) * LF_TERRAIN_NOISE_MAP_SCALE;
	ring_colour(ctx, CLAMP(px, 0, LF_MAP_PIXEL_WIDTH - 1), CLAMP(py, 0, LF_MAP_PIXEL_HEIGHT - 1),
	            scaled <= LF_TERRAIN_OCEAN_ELEVATION + 1.0f, out_rgba);
	scaled = MAX(scaled, LF_TERRAIN_OCEAN_ELEVATION);
	*out_height = MIN(scaled, LF_TERRAIN_MAX_HEIGHT) * ctx->scale;
	return TRUE;
}

gfloat
lf_world_look_far_ground(
	LfWoodsFile *woods,
	gfloat       terrain_scale,
	gdouble      x,
	gdouble      z
){
	guint8 src[25];
	gdouble fx;
	gdouble fz;
	gdouble tx;
	gdouble tz;
	gfloat h00;
	gfloat h10;
	gfloat h01;
	gfloat h11;
	gfloat base;
	gfloat scaled;
	guint sum;
	guint i;
	guint j;
	gint px;
	gint py;

	g_return_val_if_fail(LF_IS_WOODS_FILE(woods), 0.0f);

	/* ring_sample()'s heights, without its colours and cache */
	fx = x / (gdouble)LF_TERRAIN_SIZE - 0.5;
	fz = z / (gdouble)LF_TERRAIN_SIZE - 0.5;
	px = (gint)floor(fx);
	py = (gint)floor(fz);
	tx = fx - (gdouble)px;
	tz = fz - (gdouble)py;
	h00 = (gfloat)lf_woods_file_get_height_value(woods, px, py);
	h10 = (gfloat)lf_woods_file_get_height_value(woods, px + 1, py);
	h01 = (gfloat)lf_woods_file_get_height_value(woods, px, py + 1);
	h11 = (gfloat)lf_woods_file_get_height_value(woods, px + 1, py + 1);
	base = (gfloat)((h00 * (1.0 - tx) + h10 * tx) * (1.0 - tz) + (h01 * (1.0 - tx) + h11 * tx) * tz);
	px = CLAMP((gint)floor(x / (gdouble)LF_TERRAIN_SIZE), 0, LF_MAP_PIXEL_WIDTH - 1);
	py = CLAMP((gint)floor(z / (gdouble)LF_TERRAIN_SIZE), 0, LF_MAP_PIXEL_HEIGHT - 1);
	lf_woods_file_get_large_map_data(woods, px, py, src);
	sum = 0;
	for (j = 1; j < 4; j++)
		for (i = 1; i < 4; i++)
			sum += src[j * 5 + i];
	scaled = base * LF_TERRAIN_BASE_HEIGHT_SCALE + ((gfloat)sum / 9.0f) * LF_TERRAIN_NOISE_MAP_SCALE;
	scaled = MAX(scaled, LF_TERRAIN_OCEAN_ELEVATION);
	return MIN(scaled, LF_TERRAIN_MAX_HEIGHT) * terrain_scale;
}

static void
draw_horizon(
	LfWorldLook *self,
	LfOverworld *overworld
){
	gdouble origin[3];
	gint px;
	gint py;
	gfloat inner;
	gint distance;

	lf_streaming_plan_get_absolute_origin(lf_overworld_get_streaming_plan(overworld), origin);
	lf_overworld_get_current_map_pixel(overworld, &px, &py);
	inner = lf_overworld_get_draw_distance(overworld) - LF_TERRAIN_SIZE * 0.5f;
	distance = CLAMP(self->settings.horizon_distance, 1, 64);
	if (!self->ring_built || px != self->ring_pixel[0] || py != self->ring_pixel[1] ||
	    memcmp(origin, self->ring_origin, sizeof(origin)) != 0 || distance != self->ring_distance ||
	    inner != self->ring_inner || self->winter != self->ring_winter ||
	    self->settings.distant_terrain != self->ring_marks) {
		g_autoptr(GError) error = NULL;
		RingCtx ctx;

		if (self->ring == NULL) {
			self->ring = lrg_horizon_ring_new();
			lrg_horizon_ring_set_resolution(self->ring, RING_SEGMENTS, RING_RINGS);
			lrg_horizon_ring_set_sink(self->ring, RING_SINK);
		}
		lrg_horizon_ring_set_radii(self->ring, MAX(inner, 1.0f),
		                           MAX(inner, 1.0f) + (gfloat)distance * LF_TERRAIN_SIZE);
		ctx.woods = lf_terrain_sampler_get_woods(lf_overworld_get_sampler(overworld));
		ctx.maps = lf_overworld_get_maps(overworld);
		ctx.scale = lf_terrain_sampler_get_terrain_scale(lf_overworld_get_sampler(overworld));
		ctx.winter = self->winter;
		ctx.large = g_hash_table_new(g_direct_hash, g_direct_equal);
		ctx.places = self->settings.distant_terrain ? place_pixels(ctx.maps) : NULL;
		if (!lrg_horizon_ring_build(self->ring, ((gdouble)px + 0.5) * LF_TERRAIN_SIZE,
		                            ((gdouble)py + 0.5) * LF_TERRAIN_SIZE, origin[0], origin[1], origin[2],
		                            ring_sample, &ctx, &error))
			g_warning("world look: horizon ring: %s", error->message);
		g_hash_table_unref(ctx.large);
		g_clear_pointer(&ctx.places, g_hash_table_unref);
		self->ring_built = TRUE;
		self->ring_pixel[0] = px;
		self->ring_pixel[1] = py;
		memcpy(self->ring_origin, origin, sizeof(origin));
		self->ring_distance = distance;
		self->ring_inner = inner;
		self->ring_winter = self->winter;
		self->ring_marks = self->settings.distant_terrain;
	}
	/* lit and fogged as the terrain: its fog is the aerial haze */
	lrg_horizon_ring_draw(self->ring, lf_lighting_get_draw_shader());
}

gfloat
lf_world_look_get_horizon_reach(
	LfWorldLook *self,
	gfloat       draw_distance
){
	g_return_val_if_fail(LF_IS_WORLD_LOOK(self), draw_distance);

	lf_world_look_settings_from_config(self->config, &self->settings);
	if (!self->settings.horizon_ring)
		return draw_distance;
	return draw_distance - LF_TERRAIN_SIZE * 0.5f +
	       (gfloat)CLAMP(self->settings.horizon_distance, 1, 64) * LF_TERRAIN_SIZE;
}

/* ================================================================== */
/* Trees                                                                */

/* the view's frustum in draw space (as the overworld culls its scenes) */
static void
view_frustum(LfFrustum *frustum)
{
	Matrix view;
	Matrix projection;
	gfloat v[16];
	gfloat p[16];

	view = rlGetMatrixModelview();
	projection = rlGetMatrixProjection();
	v[0] = view.m0;   v[1] = view.m1;   v[2] = view.m2;   v[3] = view.m3;
	v[4] = view.m4;   v[5] = view.m5;   v[6] = view.m6;   v[7] = view.m7;
	v[8] = view.m8;   v[9] = view.m9;   v[10] = view.m10; v[11] = view.m11;
	v[12] = view.m12; v[13] = view.m13; v[14] = view.m14; v[15] = view.m15;
	p[0] = projection.m0;   p[1] = projection.m1;   p[2] = projection.m2;   p[3] = projection.m3;
	p[4] = projection.m4;   p[5] = projection.m5;   p[6] = projection.m6;   p[7] = projection.m7;
	p[8] = projection.m8;   p[9] = projection.m9;   p[10] = projection.m10; p[11] = projection.m11;
	p[12] = projection.m12; p[13] = projection.m13; p[14] = projection.m14; p[15] = projection.m15;
	lf_frustum_init(frustum, v, p);
}

/*
 * draw_trees:
 * Every pixel's tree batch under the pixel's translation, chunk by
 * chunk, skipping the chunks outside the view (most of the trees are
 * behind the camera or beside it).
 */
static void
draw_trees(
	LfWorldLook *self,
	LfOverworld *overworld
){
	GHashTableIter iter;
	gpointer value;
	GrlShader *shader;
	LfFrustum frustum;

	shader = lf_lighting_get_draw_shader();
	view_frustum(&frustum);
	g_hash_table_iter_init(&iter, self->pixels);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		g_autoptr(GError) error = NULL;
		LookPixel *pixel = (LookPixel *)value;
		gfloat origin[3];
		guint n;
		guint c;

		if (pixel->trees == NULL)
			continue;
		if (!lrg_static_batch_is_uploaded(pixel->trees) && !lrg_static_batch_upload(pixel->trees, &error)) {
			g_warning("world look: trees of (%d, %d): %s", pixel->x, pixel->y, error->message);
			g_clear_object(&pixel->trees);
			continue;
		}
		lf_streaming_plan_get_map_pixel_origin(lf_overworld_get_streaming_plan(overworld), pixel->x,
		                                       pixel->y, origin);
		if (shader != NULL)
			lrg_static_batch_set_shader(pixel->trees, shader);
		grl_rlgl_push_matrix();
		grl_rlgl_translatef(origin[0], origin[1], origin[2]);
		n = lrg_static_batch_get_chunk_count(pixel->trees);
		for (c = 0; c < n; c++) {
			gfloat lo[3];
			gfloat hi[3];

			lrg_static_batch_get_chunk_bounds(pixel->trees, c, &lo[0], &lo[1], &lo[2], &hi[0], &hi[1], &hi[2]);
			lo[0] += origin[0]; lo[1] += origin[1]; lo[2] += origin[2];
			hi[0] += origin[0]; hi[1] += origin[1]; hi[2] += origin[2];
			if (!lf_frustum_test_box(&frustum, lo, hi))
				continue;
			lrg_static_batch_draw_chunk(pixel->trees, c);
		}
		grl_rlgl_pop_matrix();
		if (shader != NULL)
			lrg_static_batch_set_shader(pixel->trees, NULL);
	}
}

/* ================================================================== */
/* The pass                                                             */

void
lf_world_look_draw(
	LfWorldLook  *self,
	LfOverworld  *overworld,
	const gfloat *eye
){
	g_return_if_fail(LF_IS_WORLD_LOOK(self));
	g_return_if_fail(LF_IS_OVERWORLD(overworld));
	g_return_if_fail(eye != NULL);

	lf_world_look_settings_from_config(self->config, &self->settings);
	lf_perf_begin(LF_PERF_WORLD_LOOK);
	if (self->settings.horizon_ring)
		draw_horizon(self, overworld);
	if (self->settings.trees == LF_TREE_LOOK_LOW_POLY)
		draw_trees(self, overworld);
	if (self->settings.grass)
		draw_grass(self, overworld, eye);
	else if (self->grass != NULL && self->grass_built) {
		self->grass_built = FALSE;
		g_array_set_size(self->blades, 0);
		lrg_grass_field_set_blades(self->grass, NULL, 0);
	}
	if (self->settings.water == LF_WATER_LOOK_SHADER && !self->water_deferred)
		draw_water(self, overworld, eye);
	/* gaps G8: river water, whatever the sea's look (the beds have no
	 * classic water tiles), after the actors when the sea is deferred */
	if (!self->water_deferred)
		draw_rivers(self, overworld, eye);
	lf_perf_end(LF_PERF_WORLD_LOOK);
}

void
lf_world_look_set_water_deferred(
	LfWorldLook *self,
	gboolean     deferred
){
	g_return_if_fail(LF_IS_WORLD_LOOK(self));

	self->water_deferred = deferred;
}

gboolean
lf_world_look_draw_water(
	LfWorldLook  *self,
	LfOverworld  *overworld,
	const gfloat *eye
){
	g_return_val_if_fail(LF_IS_WORLD_LOOK(self), FALSE);
	g_return_val_if_fail(LF_IS_OVERWORLD(overworld), FALSE);
	g_return_val_if_fail(eye != NULL, FALSE);

	if (!self->water_deferred)
		return FALSE;
	lf_perf_begin(LF_PERF_WORLD_LOOK);
	if (self->settings.water == LF_WATER_LOOK_SHADER)
		draw_water(self, overworld, eye);
	draw_rivers(self, overworld, eye);
	lf_perf_end(LF_PERF_WORLD_LOOK);
	return self->settings.water == LF_WATER_LOOK_SHADER;
}

/* ================================================================== */
/* Windows                                                              */

static GrlShader *
window_shader(LfWorldLook *self)
{
	g_autoptr(GError) error = NULL;
	Shader *handle;
	gint unit;

	if (self->window_shader != NULL || self->window_tried)
		return self->window_shader;
	if (!IsWindowReady())
		return NULL;
	self->window_tried = TRUE;
	self->window_shader = grl_shader_new_from_memory(window_vs, window_fs, &error);
	if (self->window_shader == NULL) {
		g_warning("world look: window glass: %s", error != NULL ? error->message : "no shader");
		return NULL;
	}
	handle = grl_shader_get_handle(self->window_shader);
	if (handle->id == 0 || handle->id == rlGetShaderIdDefault()) {
		g_warning("world look: the window glass shader did not compile (GLSL 330 needed)");
		g_clear_object(&self->window_shader);
		return NULL;
	}
	self->loc_view = grl_shader_get_location(self->window_shader, "viewPos");
	self->loc_night = grl_shader_get_location(self->window_shader, "night");
	self->loc_time = grl_shader_get_location(self->window_shader, "time");
	self->loc_glow = grl_shader_get_location(self->window_shader, "glowColor");
	self->loc_horizon = grl_shader_get_location(self->window_shader, "skyHorizon");
	self->loc_zenith = grl_shader_get_location(self->window_shader, "skyZenith");
	self->loc_sun_dir = grl_shader_get_location(self->window_shader, "sunDir");
	self->loc_sun_color = grl_shader_get_location(self->window_shader, "sunColor");
	self->loc_fade = grl_shader_get_location(self->window_shader, "fade");
	self->loc_room = grl_shader_get_location(self->window_shader, "roomSize");
	/* DrawMesh binds the material's emission map to its own unit and
	 * sets this sampler to it */
	handle->locs[SHADER_LOC_MAP_EMISSION] = GetShaderLocation(*handle, "emissionMap");
	unit = MATERIAL_MAP_EMISSION;
	SetShaderValue(*handle, handle->locs[SHADER_LOC_MAP_EMISSION], &unit, SHADER_UNIFORM_INT);
	return self->window_shader;
}

/* night: 0 by day .. 1 at night, with an hour's dusk and dawn */
static gfloat
night_amount(gdouble hour)
{
	gdouble t;

	if (hour >= 7.0 && hour <= 17.5)
		return 0.0f;
	if (hour > 17.5 && hour < 19.0) {
		t = (hour - 17.5) / 1.5;
		return (gfloat)(t * t * (3.0 - 2.0 * t));
	}
	if (hour > 5.5 && hour < 7.0) {
		t = (7.0 - hour) / 1.5;
		return (gfloat)(t * t * (3.0 - 2.0 * t));
	}
	return 1.0f;
}

void
lf_world_look_draw_scene_windows(
	LfWorldLook  *self,
	LfScene      *scene,
	const gfloat *eye
){
	GrlShader *shader;
	gfloat night;
	gfloat time;
	gfloat glow[3] = { 1.0f, 0.72f, 0.38f };
	gfloat zenith[3];
	gfloat fade[2] = { WINDOW_FADE_START, WINDOW_FADE_END };

	g_return_if_fail(LF_IS_WORLD_LOOK(self));
	g_return_if_fail(LF_IS_SCENE(scene));
	g_return_if_fail(eye != NULL);

	if (self->settings.windows != LF_WINDOW_LOOK_REAL || !lf_scene_has_window_materials(scene))
		return;
	shader = window_shader(self);
	if (shader == NULL)
		return;

	night = night_amount(self->hour);
	time = (gfloat)fmod(self->time, 3600.0);
	zenith[0] = self->horizon[0] * 0.55f;
	zenith[1] = self->horizon[1] * 0.7f;
	zenith[2] = MIN(self->horizon[2] * 1.05f, 1.0f);
	grl_shader_set_value_vec3(shader, self->loc_view, eye[0], eye[1], eye[2]);
	grl_shader_set_value_float(shader, self->loc_night, night);
	grl_shader_set_value_float(shader, self->loc_time, time);
	grl_shader_set_value_vec3(shader, self->loc_glow, glow[0], glow[1], glow[2]);
	grl_shader_set_value_vec3(shader, self->loc_horizon, self->horizon[0], self->horizon[1], self->horizon[2]);
	grl_shader_set_value_vec3(shader, self->loc_zenith, zenith[0], zenith[1], zenith[2]);
	grl_shader_set_value_vec3(shader, self->loc_sun_dir, self->sun_dir[0], self->sun_dir[1], self->sun_dir[2]);
	grl_shader_set_value_vec3(shader, self->loc_sun_color, self->sun_rgb[0], self->sun_rgb[1], self->sun_rgb[2]);
	grl_shader_set_value_vec2(shader, self->loc_fade, fade[0], fade[1]);
	grl_shader_set_value_vec3(shader, self->loc_room, WINDOW_ROOM_SIDE, WINDOW_ROOM_HEIGHT, WINDOW_ROOM_SIDE);

	/* the glass over the wall it belongs to: the same triangles again,
	 * added, behind nothing nearer (depth equal passes LEQUAL) */
	rlDrawRenderBatchActive();
	grl_draw_begin_blend_mode(GRL_BLEND_ADDITIVE);
	grl_rlgl_disable_depth_mask();
	lf_scene_draw_windows(scene, shader);
	grl_rlgl_enable_depth_mask();
	grl_draw_end_blend_mode();
}

/* ================================================================== */
/* Counters and GPU                                                     */

guint
lf_world_look_get_tree_count(LfWorldLook *self)
{
	g_return_val_if_fail(LF_IS_WORLD_LOOK(self), 0);
	return self->n_trees;
}

guint
lf_world_look_get_grass_count(LfWorldLook *self)
{
	g_return_val_if_fail(LF_IS_WORLD_LOOK(self), 0);
	return self->grass != NULL && self->grass_built ? lrg_grass_field_get_instance_count(self->grass) : 0;
}

guint
lf_world_look_get_water_vertex_count(LfWorldLook *self)
{
	g_return_val_if_fail(LF_IS_WORLD_LOOK(self), 0);
	if (self->water_near == NULL)
		return 0;
	return lrg_water_surface_get_vertex_count(self->water_near) +
	       lrg_water_surface_get_vertex_count(self->water_far);
}

guint
lf_world_look_get_horizon_vertex_count(LfWorldLook *self)
{
	g_return_val_if_fail(LF_IS_WORLD_LOOK(self), 0);
	return self->ring != NULL && self->settings.horizon_ring ? lrg_horizon_ring_get_vertex_count(self->ring) : 0;
}

void
lf_world_look_release_gpu(LfWorldLook *self)
{
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_WORLD_LOOK(self));

	if (self->water_near != NULL) {
		lrg_water_surface_release_gpu(self->water_near);
		lrg_water_surface_release_gpu(self->water_far);
	}
	if (self->grass != NULL)
		lrg_grass_field_release_gpu(self->grass);
	if (self->ring != NULL)
		lrg_horizon_ring_release_gpu(self->ring);
	g_hash_table_iter_init(&iter, self->pixels);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		LookPixel *pixel = (LookPixel *)value;

		if (pixel->trees != NULL)
			lrg_static_batch_unload(pixel->trees);
	}
	g_clear_object(&self->window_shader);
	self->window_tried = FALSE;
	lrg_post_effect_shutdown(LRG_POST_EFFECT(self->haze_effect));
}

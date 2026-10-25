/*
 * lf-overworld.c - the streamed overworld: terrain, nature, locations, sky
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The scene half of Daggerfall Unity's StreamingWorld (MIT, Daggerfall
 * Workshop): UpdateWorld/UpdateTerrains/UpdateLocations, driven by the
 * headless LfStreamingPlan, LfTerrainSampler and LfWorldTime.
 *
 * Ownership: one LrgTerrain holds a chunk per loaded map pixel, chunk
 * (cx, cz) = (map pixel x, map pixel y) at absolute coordinates; its
 * floating origin is the streaming plan's absolute origin, so moving
 * the origin re-uploads nothing.  Every loaded map pixel has a
 * PixelRecord with its own LfScene (location models and flats, nature
 * flats) built in a frame anchored at the pixel's location origin.
 * Scenes cannot move once uploaded, so drawing translates each one by
 * the anchor's current engine position (rlgl matrix stack: DrawMesh
 * and the billboard batch both apply it).
 *
 * M2: an overworld on a shared clock (lf_overworld_new_with_clock(),
 * the session's) never advances it; the pixel-loaded / pixel-unloaded
 * signals let LfWorld keep one collision chunk per loaded pixel.
 *
 * Material ids of the terrain encode the ground archive, so pixels of
 * different climates share one LrgTerrain: material = archive * 64 +
 * record (records are 0-55).
 */

#include "librefall.h"
#include "world/lf-wod-locations-private.h"
#include "world/lf-lighting-private.h"
#include "util/lf-perf-private.h"
#include "world/lf-frustum-private.h"
#include "world/lf-scene-private.h"
#include "world/lf-terrain-rivers-private.h"
#include "world/lf-sky-private.h"

#include <libregnum.h>
#include <rlgl.h>

/* material id = ground archive * MATERIAL_STRIDE + tile record */
#define MATERIAL_STRIDE (64u)

/* the sky dome sits well inside the far plane */
#define SKY_RADIUS_RATIO (0.9f)

/* threaded streaming (M7 contract, perf lane request 5): pending pixels
 * sampled ahead on worker threads, at most this many at once */
#define PREFETCH_IN_FLIGHT (6)
#define PREFETCH_THREADS   (2)

/*
 * Prefetch:
 * One map pixel sampled on a worker: the terrain sample and its nature
 * layout.  Reference counted: the table and the worker each hold one,
 * so a pixel dropped from the queue while it is sampled is freed by
 * whichever lets go last.  `done` and the results are read only under
 * the overworld's prefetch lock.
 */
typedef struct {
	gint              ref_count;
	gint              x;
	gint              y;
	gboolean          winter;      /* the season the nature was laid out for */
	gboolean          done;
	LfTerrainSampler *sampler;     /* owned */
	LfTerrainSample  *sample;      /* NULL when sampling failed */
	LfNatureFlat     *flats;
	guint             n_flats;
	gchar            *error;
} Prefetch;

typedef struct {
	gint         x;
	gint         y;
	LfScene     *scene;           /* NULL after lf_overworld_release_gpu() */
	LfLocation  *location;        /* the pixel's location, or NULL */
	gfloat       anchor[3];       /* scene origin relative to the pixel origin */
	gboolean     has_chunk;       /* sampling succeeded, terrain chunk set */
	guint8      *tiles;           /* M7: the ground tilemap (rows north), NULL unsampled */
	gboolean     location_built;
	gboolean     uploaded;
	guint        wod;             /* World of Daggerfall locations built in the scene */
} PixelRecord;

/* a ground tile whose replacement is still streaming; shown is not owned */
typedef struct {
	guint       material;
	GrlTexture *shown;
} GroundUpgrade;

struct _LfOverworld {
	GObject            parent_instance;

	LfBuildingTintFunc building_tint;       /* gaps (G10): burnt buildings, nullable */
	gpointer           building_tint_data;

	LfConfig          *config;
	LfHookBus         *hooks;
	LfAssets          *assets;
	LfMapsFile        *maps;
	LfBlocksFile      *blocks;

	LfTerrainSampler  *sampler;
	LfStreamingPlan   *plan;
	LfWorldTime       *clock;
	LrgTerrain        *terrain;
	LrgSkyDome        *sky;
	LfSky             *painted;           /* SKY??.DAT band on the dome */
	gint               sky_weather;       /* LF_SKY_WEATHER_* */
	gboolean           sky_warned;        /* painted sky failed once */
	gfloat             sky_horizon[3];    /* last drawn horizon colour */
	LfSkyView         *sky_view;          /* M14 U14.2: owned, nullable */
	gboolean           snow_ground;       /* weather.snow-cover: no winter tiles */
	gboolean           seasonal_flats;    /* weather.seasonal-flats */

	GHashTable        *pixels;            /* pixel id + 1 -> PixelRecord */
	GArray            *pending;           /* LfMapPixel, nearest first */
	GHashTable        *known_materials;   /* material ids seen */
	GArray            *new_materials;     /* guint, textures not yet set */
	GArray            *upgrading;         /* GroundUpgrade, still streaming */
	LfLocation        *current_location;  /* location of the player's pixel */

	gfloat             start[3];
	gfloat             sky_radius;        /* last radius given to the dome */
	guint              budget;
	guint              n_locations;
	gboolean           needs_upload;
	gboolean           upload_warned;
	gboolean           clock_shared;      /* the clock's owner advances it */

	/* M7 contract: streaming on worker threads (lf_overworld_set_threaded()) */
	gboolean           threaded;
	GThreadPool       *pool;              /* NULL until threaded */
	GMutex             prefetch_lock;
	GHashTable        *prefetch;          /* pixel key -> Prefetch * (a ref) */

	/* M14 (U14.3): water shader, windows, horizon, grass, trees */
	LfWorldLook       *look;

	/* M23: the player is at a ship's helm, so a built Crux hides its entrance */
	gboolean           from_ship;

	/* World of Daggerfall's locations (nullable; docs/world/wod-locations.org) */
	LfWodLocations    *wod;
	LfWodStats         wod_stats;         /* summed over every pixel built */
	guint              n_wod;             /* placements in the loaded pixels */
};

enum {
	SIGNAL_PIXEL_LOADED,
	SIGNAL_PIXEL_UNLOADED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfOverworld, lf_overworld, G_TYPE_OBJECT)

/* --- records --- */

static gpointer
pixel_key(
	gint x,
	gint y
){
	/* map pixel ids start at 0; the hash table needs non-NULL keys */
	return GINT_TO_POINTER(lf_map_coords_get_map_pixel_id(x, y) + 1);
}

static void
pixel_record_free(gpointer data)
{
	PixelRecord *rec;

	rec = (PixelRecord *)data;
	g_clear_object(&rec->scene);
	g_clear_pointer(&rec->location, lf_location_unref);
	g_free(rec->tiles);
	g_free(rec);
}

static PixelRecord *
lookup_record(
	LfOverworld *self,
	gint         x,
	gint         y
){
	return (PixelRecord *)g_hash_table_lookup(self->pixels, pixel_key(x, y));
}

/* --- threaded sampling --- */

static Prefetch *
prefetch_ref(Prefetch *job)
{
	g_atomic_int_inc(&job->ref_count);
	return job;
}

static void
prefetch_unref(gpointer data)
{
	Prefetch *job;

	job = (Prefetch *)data;
	if (job == NULL || !g_atomic_int_dec_and_test(&job->ref_count))
		return;
	g_clear_object(&job->sampler);
	g_clear_pointer(&job->sample, lf_terrain_sample_unref);
	g_free(job->flats);
	g_free(job->error);
	g_free(job);
}

/*
 * prefetch_run:
 * The worker: TerrainHelper's sampling and the nature layout, both pure
 * functions of the pixel and the read-only archives (MAPS.BSA decodes
 * its regions under its own lock, BLOCKS.BSA its blocks).
 */
static void
prefetch_run(
	gpointer data,
	gpointer user_data
){
	LfOverworld *self;
	Prefetch *job;
	LfTerrainSample *sample;
	LfNatureFlat *flats;
	guint n_flats;
	GError *error;

	job = (Prefetch *)data;
	self = (LfOverworld *)user_data;
	error = NULL;
	flats = NULL;
	n_flats = 0;
	sample = lf_terrain_sampler_sample(job->sampler, job->x, job->y, &error);
	if (sample != NULL)
		flats = lf_world_nature_layout(sample, job->winter, &n_flats);

	g_mutex_lock(&self->prefetch_lock);
	job->sample = sample;
	job->flats = flats;
	job->n_flats = n_flats;
	if (error != NULL)
		job->error = g_strdup(error->message);
	job->done = TRUE;
	g_mutex_unlock(&self->prefetch_lock);
	g_clear_error(&error);
	prefetch_unref(job);
}

/* --- GObject --- */

static void
lf_overworld_dispose(GObject *object)
{
	LfOverworld *self;

	self = LF_OVERWORLD(object);
	/* the workers finish before anything they read goes */
	if (self->pool != NULL) {
		g_thread_pool_free(self->pool, TRUE, TRUE);
		self->pool = NULL;
	}
	if (self->prefetch != NULL)
		g_hash_table_remove_all(self->prefetch);
	if (self->pixels != NULL)
		g_hash_table_remove_all(self->pixels);
	g_clear_pointer(&self->current_location, lf_location_unref);
	g_clear_object(&self->sky);
	g_clear_object(&self->painted);
	g_clear_object(&self->sky_view);
	g_clear_object(&self->terrain);
	g_clear_object(&self->clock);
	g_clear_object(&self->plan);
	g_clear_object(&self->sampler);
	g_clear_object(&self->wod);
	g_clear_object(&self->look);
	g_clear_object(&self->blocks);
	g_clear_object(&self->maps);
	g_clear_object(&self->assets);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_overworld_parent_class)->dispose(object);
}

static void
lf_overworld_finalize(GObject *object)
{
	LfOverworld *self;

	self = LF_OVERWORLD(object);
	g_hash_table_unref(self->pixels);
	g_array_unref(self->pending);
	g_hash_table_unref(self->known_materials);
	g_array_unref(self->new_materials);
	g_array_unref(self->upgrading);
	g_hash_table_unref(self->prefetch);
	g_mutex_clear(&self->prefetch_lock);

	G_OBJECT_CLASS(lf_overworld_parent_class)->finalize(object);
}

static void
lf_overworld_class_init(LfOverworldClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_overworld_dispose;
	object_class->finalize = lf_overworld_finalize;

	/* documented in lf-overworld.h (LfOverworld::pixel-loaded) */
	signals[SIGNAL_PIXEL_LOADED] = g_signal_new("pixel-loaded",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_INT);

	/* documented in lf-overworld.h (LfOverworld::pixel-unloaded) */
	signals[SIGNAL_PIXEL_UNLOADED] = g_signal_new("pixel-unloaded",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_INT);
}

static void
lf_overworld_init(LfOverworld *self)
{
	self->pixels = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, pixel_record_free);
	self->pending = g_array_new(FALSE, FALSE, sizeof(LfMapPixel));
	self->known_materials = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->new_materials = g_array_new(FALSE, FALSE, sizeof(guint));
	self->upgrading = g_array_new(FALSE, FALSE, sizeof(GroundUpgrade));
	self->budget = LF_OVERWORLD_DEFAULT_LOAD_BUDGET;
	g_mutex_init(&self->prefetch_lock);
	self->prefetch = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, prefetch_unref);
}

/*
 * overworld_new:
 * Both constructors: @clock is the shared clock, or NULL for an own
 * clock bound to world.time-scale.
 */
static LfOverworld *
overworld_new(
	LfConfig     *config,
	LfHookBus    *hooks,
	LfAssets     *assets,
	LfWoodsFile  *woods,
	LfMapsFile   *maps,
	LfBlocksFile *blocks,
	LfWorldTime  *clock
){
	LfOverworld *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_ASSETS(assets), NULL);
	g_return_val_if_fail(LF_IS_WOODS_FILE(woods), NULL);
	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), NULL);
	g_return_val_if_fail(blocks == NULL || LF_IS_BLOCKS_FILE(blocks), NULL);

	self = (LfOverworld *)g_object_new(LF_TYPE_OVERWORLD, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->assets = (LfAssets *)g_object_ref(assets);
	self->maps = (LfMapsFile *)g_object_ref(maps);
	self->blocks = blocks != NULL ? (LfBlocksFile *)g_object_ref(blocks) : NULL;

	self->sampler = lf_terrain_sampler_new(woods, maps, blocks);
	/* M14 (U14.3): landforms are part of the heights from the first
	 * pixel on (video.landforms applies to overworlds made after it
	 * changes: the next game or load) */
	lf_terrain_sampler_set_landform_relief(self->sampler, lf_world_look_get_landform_relief(config));
	{
		gdouble river_depth;

		river_depth = 0.0;
		g_object_get(config, "video-river-beds", &river_depth, NULL);
		lf_terrain_sampler_set_river_depth(self->sampler, river_depth);
	}
	{
		gboolean streams;

		/* gaps G8: Basic Roads' streams, generated */
		streams = FALSE;
		g_object_get(config, "travel-streams", &streams, NULL);
		if (streams)
			lf_terrain_sampler_set_streams(self->sampler, TRUE);
	}
	/* World of Daggerfall's locations: the mounted bundles' index (built
	 * once per VFS), flattened into the terrain by the sampler and built
	 * into each pixel's scene as it loads */
	self->wod = lf_wod_locations_get_for_vfs(lf_assets_get_vfs(assets));
	if (self->wod != NULL) {
		g_object_ref(self->wod);
		/* the wod-docks unit: each dock's whole extent (its landing, pier
		 * and boats) measured once, before any worker digs its basin */
		(void)lf_wod_locations_measure_docks(self->wod, assets, blocks);
		lf_terrain_sampler_set_wod_locations(self->sampler, self->wod);
	}
	/* World of Daggerfall - Terrain's relief and - Biomes' ground sets
	 * and rivers, when their bundles are mounted (docs/world/wod-terrain.org) */
	{
		LfWodTerrain *wod_terrain;
		LfWodBiomes *wod_biomes;

		wod_terrain = lf_wod_terrain_get_for_vfs(lf_assets_get_vfs(assets));
		if (wod_terrain != NULL)
			lf_terrain_sampler_set_wod_terrain(self->sampler, wod_terrain);
		wod_biomes = lf_wod_biomes_get_for_vfs(lf_assets_get_vfs(assets));
		if (wod_biomes != NULL)
			lf_terrain_sampler_set_wod_biomes(self->sampler, wod_biomes);
	}
	self->look = lf_world_look_new(config);
	self->plan = lf_streaming_plan_new_from_config(config);
	self->terrain = lrg_terrain_new(LF_TERRAIN_TILEMAP_DIM, LF_TERRAIN_SIZE);
	self->sky = lrg_sky_dome_new();
	self->painted = lf_sky_new(lf_assets_get_vfs(assets));
	self->sky_weather = LF_SKY_WEATHER_NORMAL;

	if (clock != NULL) {
		/* the owner polls its clock's changes; never steal them */
		self->clock = (LfWorldTime *)g_object_ref(clock);
		self->clock_shared = TRUE;
	} else {
		self->clock = lf_world_time_new_from_config(config);
		/* the first poll must not report the initial date as a change */
		lf_world_time_poll_changes(self->clock);
	}
	return self;
}

LfOverworld *
lf_overworld_new(
	LfConfig     *config,
	LfHookBus    *hooks,
	LfAssets     *assets,
	LfWoodsFile  *woods,
	LfMapsFile   *maps,
	LfBlocksFile *blocks
){
	return overworld_new(config, hooks, assets, woods, maps, blocks, NULL);
}

LfOverworld *
lf_overworld_new_with_clock(
	LfConfig     *config,
	LfHookBus    *hooks,
	LfAssets     *assets,
	LfWoodsFile  *woods,
	LfMapsFile   *maps,
	LfBlocksFile *blocks,
	LfWorldTime  *clock
){
	g_return_val_if_fail(LF_IS_WORLD_TIME(clock), NULL);

	return overworld_new(config, hooks, assets, woods, maps, blocks, clock);
}

gboolean
lf_overworld_get_clock_shared(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);
	return self->clock_shared;
}

/* --- accessors --- */

LfHookBus *
lf_overworld_get_hooks(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), NULL);
	return self->hooks;
}

LfAssets *
lf_overworld_get_assets(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), NULL);
	return self->assets;
}

LfMapsFile *
lf_overworld_get_maps(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), NULL);
	return self->maps;
}

LfTerrainSampler *
lf_overworld_get_sampler(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), NULL);
	return self->sampler;
}

LfStreamingPlan *
lf_overworld_get_streaming_plan(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), NULL);
	return self->plan;
}

LfWorldTime *
lf_overworld_get_world_time(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), NULL);
	return self->clock;
}

guint
lf_overworld_get_load_budget(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), 0);
	return self->budget;
}

void
lf_overworld_set_load_budget(
	LfOverworld *self,
	guint        budget
){
	g_return_if_fail(LF_IS_OVERWORLD(self));
	self->budget = MAX(budget, 1u);
}

/* --- floating origin --- */

/* LrgTerrain draws absolute chunk positions minus the plan's origin */
static void
sync_terrain_origin(LfOverworld *self)
{
	gdouble origin[3];

	lf_streaming_plan_get_absolute_origin(self->plan, origin);
	lrg_terrain_set_origin(self->terrain, origin[0], origin[1], origin[2]);
}

/* --- loading and unloading --- */

static gboolean
is_winter(LfOverworld *self)
{
	return lf_world_time_get_climate_season(self->clock) == LF_CLIMATE_SEASON_WINTER;
}

/*
 * set_chunk:
 * Hands the sample's heights and ground tiles to the LrgTerrain chunk
 * (map pixel x, map pixel y).  Records are turned into archive-qualified
 * material ids; first-seen materials are queued for texturing at the
 * next upload.
 */
static gboolean
set_chunk(
	LfOverworld      *self,
	PixelRecord      *rec,
	LfTerrainSample  *sample,
	GError          **error
){
	g_autofree gfloat *heights = NULL;
	g_autofree guint *materials = NULL;
	g_autofree guint8 *variants = NULL;
	gsize n_heights;
	gsize n_cells;
	guint archive;
	gsize i;

	lf_terrain_sample_get_chunk_data(sample, &heights, &n_heights, &materials, &variants, &n_cells);
	/* with lying snow (M14) the ground keeps its own tiles in winter */
	archive = (guint)lf_terrain_sample_get_ground_archive(sample, is_winter(self) && !self->snow_ground);

	for (i = 0; i < n_cells; i++) {
		guint material;

		material = archive * MATERIAL_STRIDE + (materials[i] % MATERIAL_STRIDE);
		materials[i] = material;
		if (!g_hash_table_contains(self->known_materials, GUINT_TO_POINTER(material))) {
			g_hash_table_add(self->known_materials, GUINT_TO_POINTER(material));
			g_array_append_val(self->new_materials, material);
		}
	}

	return lrg_terrain_set_chunk(self->terrain, rec->x, rec->y, heights, (guint)n_heights,
	                             materials, variants, error);
}

/*
 * set_models_location:
 * pack-behaviours: the material swaps of mod prefabs follow the map
 * pixel's climate and region and the calendar's winter
 * (lf_model_registry_set_location()), for the location and World of
 * Daggerfall's placements built into it.
 */
static void
set_models_location(
	LfOverworld     *self,
	LfTerrainSample *sample
){
	gint politic;
	gint region;

	politic = lf_terrain_sample_get_world_politic(sample);
	region = politic >= 128 ? politic - 128 : -1;
	if (lf_terrain_sample_get_location(sample) != NULL)
		region = (gint)lf_location_get_region_index(lf_terrain_sample_get_location(sample));
	lf_model_registry_set_location(lf_assets_get_model_registry(self->assets),
	                               lf_terrain_sample_get_world_climate(sample) >= 0,
	                               lf_terrain_sample_get_world_climate(sample), region,
	                               lf_world_time_get_season(self->clock) == LF_WORLD_SEASON_WINTER);
}

/*
 * stamp_scene_climate:
 * Crop fields and winter-only smoke read the climate while the location
 * is built, so the scene is told before the builder runs.  -1 (a sample
 * with no climate) follows the calendar, as an interior does.
 */
static void
stamp_scene_climate(
	LfOverworld     *self,
	LfScene         *scene,
	LfTerrainSample *sample
){
	if (scene == NULL || sample == NULL)
		return;
	lf_scene_set_rmb_climate(scene, lf_terrain_sample_get_world_climate(sample));
	if (self->clock != NULL)
		lf_scene_set_season(scene, lf_world_time_get_season(self->clock));
}

/*
 * build_location:
 * Builds the pixel's location (without the flat ground plane: the
 * terrain carries the location's ground tiles) into a fresh scene, so
 * a failure leaves no half-built location behind.
 */
static LfScene *
build_location(
	LfOverworld      *self,
	PixelRecord      *rec,
	LfTerrainSample  *sample
){
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(GError) error = NULL;
	LfClimateSettings settings;
	LfBuildOptions options;

	lf_terrain_sample_get_climate_settings(sample, &settings);
	lf_build_options_from_climate(&options, &settings,
	                              lf_world_time_get_climate_season(self->clock));
	options.ground = FALSE;
	set_models_location(self, sample);
	options.building_tint = self->building_tint;
	options.building_tint_data = self->building_tint_data;
	lf_build_options_apply_exteriors(&options, self->config, self->from_ship);

	scene = lf_scene_new(self->assets, self->hooks);
	stamp_scene_climate(self, scene, sample);
	if (!lf_location_builder_build(scene, self->blocks, rec->location, &options, &error)) {
		g_warning("overworld: map pixel (%d, %d): location %s not built: %s",
		          rec->x, rec->y, lf_location_get_name(rec->location), error->message);
		return NULL;
	}
	rec->location_built = TRUE;
	return (LfScene *)g_steal_pointer(&scene);
}

/*
 * add_nature:
 * Lays out the pixel's nature billboards and adds them relative to the
 * scene anchor.  Flats whose texture record is missing are skipped one
 * by one (a mod or a partial install must not cost the whole pixel).
 */
static void
add_nature(
	LfOverworld        *self,
	PixelRecord        *rec,
	LfTerrainSample    *sample,
	const LfNatureFlat *ready,
	guint               n_ready
){
	g_autofree LfNatureFlat *own = NULL;
	g_autofree LfNatureFlat *kept = NULL;
	g_autofree guint8 *clear = NULL;
	g_autofree gboolean *taken = NULL;
	const LfNatureFlat *flats;
	gfloat origin[3];
	guint n_flats;
	guint skipped;
	guint i;

	/* a worker's layout (same season), else laid out here */
	if (ready != NULL) {
		flats = ready;
		n_flats = n_ready;
	} else {
		own = lf_world_nature_layout(sample, is_winter(self), &n_flats);
		flats = own;
	}

	/* nothing grows inside World of Daggerfall's locations, as nothing
	 * grows inside a town (docs/world/wod-locations.org) */
	if (self->wod != NULL && n_flats > 0) {
		clear = g_new0(guint8, (gsize)LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM);
		if (lf_wod_locations_clearance(self->wod, sample, clear)) {
			guint n_kept;

			kept = g_new(LfNatureFlat, n_flats);
			n_kept = 0;
			for (i = 0; i < n_flats; i++) {
				gint tx;
				gint ty;

				tx = CLAMP(flats[i].tile_x, 0, LF_TERRAIN_TILEMAP_DIM - 1);
				ty = CLAMP(flats[i].tile_y, 0, LF_TERRAIN_TILEMAP_DIM - 1);
				if (clear[ty * LF_TERRAIN_TILEMAP_DIM + tx])
					continue;
				kept[n_kept++] = flats[i];
			}
			flats = kept;
			n_flats = n_kept;
		}
	}
	origin[0] = -rec->anchor[0];
	origin[1] = -rec->anchor[1];
	origin[2] = -rec->anchor[2];

	/* M14 (U14.3): with video.trees low-poly the tree billboards become
	 * the world look's meshes and are left out here */
	taken = g_new0(gboolean, MAX(n_flats, 1u));
	lf_world_look_take_trees(self->look, self->assets, rec->x, rec->y, sample, flats, n_flats, taken);

	skipped = 0;
	for (i = 0; i < n_flats; i++) {
		g_autoptr(GError) error = NULL;
		guint before;

		if (taken[i])
			continue;

		before = lf_scene_get_flat_count(rec->scene);
		if (!lf_world_nature_add_to_scene(rec->scene, &flats[i], 1, origin, &error)) {
			if (skipped == 0)
				g_debug("overworld: map pixel (%d, %d): nature flat %u.%u skipped: %s",
				        rec->x, rec->y, flats[i].archive, flats[i].record, error->message);
			skipped++;
			continue;
		}
		/* M14 U14.2: nature sways in the wind; seasonal colours */
		if (lf_scene_get_flat_count(rec->scene) > before) {
			guint8 tint[4];

			lf_scene_set_flat_sway(rec->scene, before, 1.0f);
			if (self->seasonal_flats &&
			    lf_sky_view_seasonal_tint(lf_world_time_get_season(self->clock), flats[i].record, tint))
				lf_scene_set_flat_tint(rec->scene, before, tint);
		}
	}
	if (skipped > 0)
		g_debug("overworld: map pixel (%d, %d): %u of %u nature flats skipped",
		        rec->x, rec->y, skipped, n_flats);
}

/*
 * load_pixel:
 * StreamingWorld.UpdateTerrainData + UpdateLocations for one pixel:
 * sample it, set its terrain chunk, build its location at the location
 * origin and scatter nature.  A pixel that fails to sample still gets
 * a record (without a chunk) so it is not retried every frame.
 * Returns the record, or NULL when the pixel was loaded already.
 */
static PixelRecord *
load_pixel_from(
	LfOverworld *self,
	gint         x,
	gint         y,
	Prefetch    *ready
){
	g_autoptr(LfTerrainSample) sample = NULL;
	g_autoptr(GError) error = NULL;
	PixelRecord *rec;
	LfLocation *location;
	gboolean use_flats;

	if (lookup_record(self, x, y) != NULL)
		return NULL;

	rec = g_new0(PixelRecord, 1);
	rec->x = x;
	rec->y = y;
	g_hash_table_insert(self->pixels, pixel_key(x, y), rec);
	self->needs_upload = TRUE;

	/* a worker's sample, or sampled here (the same pure function) */
	use_flats = FALSE;
	if (ready != NULL && ready->sample != NULL) {
		sample = lf_terrain_sample_ref(ready->sample);
		use_flats = ready->winter == is_winter(self);
	} else if (ready != NULL) {
		g_set_error_literal(&error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    ready->error != NULL ? ready->error : "sampling failed");
	} else {
		sample = lf_terrain_sampler_sample(self->sampler, x, y, &error);
	}
	if (sample == NULL) {
		g_warning("overworld: map pixel (%d, %d) not sampled: %s", x, y, error->message);
		rec->scene = lf_scene_new(self->assets, self->hooks);
		g_signal_emit(self, signals[SIGNAL_PIXEL_LOADED], 0, x, y);
		return rec;
	}

	/* M7 (movement lane request 1.3/6): the tiles under the player's feet */
	{
		const guint8 *tilemap;
		gsize n_tiles;

		tilemap = lf_terrain_sample_get_tilemap(sample, &n_tiles);
		if (tilemap != NULL && n_tiles == (gsize)LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM)
			rec->tiles = (guint8 *)g_memdup2(tilemap, n_tiles);
	}
	/* M14 (U14.3): the tiles and climate the world look reads */
	lf_world_look_pixel_loaded(self->look, x, y, sample);

	if (!set_chunk(self, rec, sample, &error)) {
		g_warning("overworld: map pixel (%d, %d): terrain chunk rejected: %s",
		          x, y, error->message);
		g_clear_error(&error);
	} else {
		rec->has_chunk = TRUE;
	}

	/* the location fixes the scene anchor; without one it is the pixel origin */
	location = lf_terrain_sample_get_location(sample);
	if (location != NULL) {
		rec->location = lf_location_ref(location);
		if (self->blocks != NULL) {
			lf_terrain_sample_get_location_origin(sample, rec->anchor);
			rec->scene = build_location(self, rec, sample);
			if (rec->location_built)
				self->n_locations++;
		}
	}
	if (rec->scene == NULL)
		rec->scene = lf_scene_new(self->assets, self->hooks);
	/* a pixel with no location still tells its scene, before WoD lays crops */
	stamp_scene_climate(self, rec->scene, sample);

	/* World of Daggerfall's locations go into the pixel's scene, so its
	 * collision chunk carries them and they leave with the pixel */
	if (self->wod != NULL) {
		set_models_location(self, sample);
		rec->wod = lf_wod_locations_instantiate(self->wod, rec->scene, sample, self->blocks,
		                                        lf_world_time_get_climate_season(self->clock),
		                                        rec->anchor, &self->wod_stats);
		self->n_wod += rec->wod;
	}

	add_nature(self, rec, sample, use_flats ? ready->flats : NULL, use_flats ? ready->n_flats : 0);
	g_signal_emit(self, signals[SIGNAL_PIXEL_LOADED], 0, x, y);
	return rec;
}

/* a pixel sampled on this thread */
static PixelRecord *
load_pixel(
	LfOverworld *self,
	gint         x,
	gint         y
){
	return load_pixel_from(self, x, y, NULL);
}

/* forgets a pixel's prefetch (a worker still sampling it keeps its ref) */
static void
drop_prefetch(
	LfOverworld *self,
	gint         x,
	gint         y
){
	if (g_hash_table_size(self->prefetch) == 0)
		return;
	g_mutex_lock(&self->prefetch_lock);
	g_hash_table_remove(self->prefetch, pixel_key(x, y));
	g_mutex_unlock(&self->prefetch_lock);
}

/*
 * submit_prefetches:
 * Threaded streaming: the pending pixels, nearest first, go to the
 * workers until PREFETCH_IN_FLIGHT are being sampled or wait to be
 * built.
 */
static void
submit_prefetches(LfOverworld *self)
{
	guint i;

	if (!self->threaded || self->pool == NULL)
		return;
	for (i = 0; i < self->pending->len; i++) {
		LfMapPixel *p;
		Prefetch *job;

		if (g_hash_table_size(self->prefetch) >= PREFETCH_IN_FLIGHT)
			return;
		p = &g_array_index(self->pending, LfMapPixel, i);
		if (g_hash_table_contains(self->prefetch, pixel_key(p->x, p->y)))
			continue;
		job = g_new0(Prefetch, 1);
		job->ref_count = 1;
		job->x = p->x;
		job->y = p->y;
		job->winter = is_winter(self);
		job->sampler = (LfTerrainSampler *)g_object_ref(self->sampler);
		g_mutex_lock(&self->prefetch_lock);
		g_hash_table_insert(self->prefetch, pixel_key(p->x, p->y), job);
		g_mutex_unlock(&self->prefetch_lock);
		/* the worker's reference */
		g_thread_pool_push(self->pool, prefetch_ref(job), NULL);
	}
}

/*
 * take_prefetch:
 * The finished prefetch of a pixel (the caller owns the reference), or
 * NULL while it is still being sampled or was never submitted (@pending
 * tells which).
 */
static Prefetch *
take_prefetch(
	LfOverworld *self,
	gint         x,
	gint         y,
	gboolean    *pending
){
	Prefetch *job;

	*pending = FALSE;
	g_mutex_lock(&self->prefetch_lock);
	job = (Prefetch *)g_hash_table_lookup(self->prefetch, pixel_key(x, y));
	if (job != NULL && !job->done) {
		*pending = TRUE;
		job = NULL;
	} else if (job != NULL) {
		prefetch_ref(job);
		g_hash_table_remove(self->prefetch, pixel_key(x, y));
	}
	g_mutex_unlock(&self->prefetch_lock);
	return job;
}

/*
 * clear_pixels:
 * Drops every loaded pixel (start functions), announcing each one as
 * unloaded first.  The keys are copied: a handler must not see a table
 * being iterated.
 */
static void
clear_pixels(LfOverworld *self)
{
	g_autoptr(GArray) gone = NULL;
	guint i;

	gone = lf_overworld_list_pixels(self);
	for (i = 0; i < gone->len; i++) {
		LfMapPixel *p;

		p = &g_array_index(gone, LfMapPixel, i);
		g_signal_emit(self, signals[SIGNAL_PIXEL_UNLOADED], 0, p->x, p->y);
		lf_world_look_pixel_unloaded(self->look, p->x, p->y);
	}
	g_hash_table_remove_all(self->pixels);
	self->n_wod = 0;
}

static void
unload_pixel(
	LfOverworld *self,
	gint         x,
	gint         y
){
	PixelRecord *rec;

	rec = lookup_record(self, x, y);
	if (rec == NULL)
		return;
	g_signal_emit(self, signals[SIGNAL_PIXEL_UNLOADED], 0, x, y);
	lf_world_look_pixel_unloaded(self->look, x, y);
	if (rec->has_chunk)
		lrg_terrain_remove_chunk(self->terrain, x, y);
	if (rec->location_built)
		self->n_locations--;
	self->n_wod -= MIN(self->n_wod, rec->wod);
	g_hash_table_remove(self->pixels, pixel_key(x, y));
}

/* drops @x, @y from the pending queue */
static void
unqueue(
	LfOverworld *self,
	gint         x,
	gint         y
){
	guint i;

	for (i = 0; i < self->pending->len; i++) {
		LfMapPixel *p;

		p = &g_array_index(self->pending, LfMapPixel, i);
		if (p->x == x && p->y == y) {
			g_array_remove_index(self->pending, i);
			drop_prefetch(self, x, y);
			return;
		}
	}
}

/*
 * sort_pending:
 * Stable insertion sort by Chebyshev distance to the player's pixel, so
 * leftovers from an earlier pixel and fresh loads interleave nearest
 * first while each ring keeps the plan's scan order.
 */
static void
sort_pending(LfOverworld *self)
{
	guint i;

	for (i = 1; i < self->pending->len; i++) {
		LfMapPixel key;
		gint key_dist;
		guint j;

		key = g_array_index(self->pending, LfMapPixel, i);
		key_dist = lf_streaming_plan_get_terrain_distance(self->plan, key.x, key.y);
		j = i;
		while (j > 0) {
			LfMapPixel *prev;

			prev = &g_array_index(self->pending, LfMapPixel, j - 1);
			if (lf_streaming_plan_get_terrain_distance(self->plan, prev->x, prev->y) <= key_dist)
				break;
			g_array_index(self->pending, LfMapPixel, j) = *prev;
			j--;
		}
		g_array_index(self->pending, LfMapPixel, j) = key;
	}
}

/* applies the plan's last unloads and queues its loads */
static void
apply_plan(LfOverworld *self)
{
	const LfMapPixel *pixels;
	guint n;
	guint i;

	pixels = lf_streaming_plan_get_unloads(self->plan, &n);
	for (i = 0; i < n; i++) {
		unqueue(self, pixels[i].x, pixels[i].y);
		unload_pixel(self, pixels[i].x, pixels[i].y);
	}

	pixels = lf_streaming_plan_get_loads(self->plan, &n);
	for (i = 0; i < n; i++) {
		if (lookup_record(self, pixels[i].x, pixels[i].y) != NULL)
			continue;
		unqueue(self, pixels[i].x, pixels[i].y);
		g_array_append_val(self->pending, pixels[i]);
	}
	sort_pending(self);
}

/*
 * load_queued:
 * Loads up to @max queued pixels, nearest first; returns how many were
 * loaded.  Synchronous streaming samples each one here.  Threaded
 * streaming (@wait FALSE) builds only pixels whose sample is ready and
 * leaves the others queued for a later frame, so the main thread only
 * builds scenes; with @wait (lf_overworld_load_pending()) a pixel still
 * being sampled is sampled here again rather than waited for.
 */
static guint
load_queued(
	LfOverworld *self,
	guint        max,
	gboolean     wait
){
	guint loaded;
	guint i;

	loaded = 0;
	i = 0;
	while (loaded < max && i < self->pending->len) {
		LfMapPixel p;
		Prefetch *job;
		gboolean in_flight;

		p = g_array_index(self->pending, LfMapPixel, i);
		job = NULL;
		in_flight = FALSE;
		if (self->threaded) {
			job = take_prefetch(self, p.x, p.y, &in_flight);
			if (job == NULL && !wait) {
				i++;
				continue;
			}
		}
		g_array_remove_index(self->pending, i);
		if (in_flight)
			drop_prefetch(self, p.x, p.y);
		if (load_pixel_from(self, p.x, p.y, job) != NULL)
			loaded++;
		prefetch_unref(job);
	}
	submit_prefetches(self);
	return loaded;
}

guint
lf_overworld_load_pending(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), 0);
	return load_queued(self, G_MAXUINT, TRUE);
}

void
lf_overworld_set_building_tint(
	LfOverworld        *self,
	LfBuildingTintFunc  func,
	gpointer            user_data
){
	g_return_if_fail(LF_IS_OVERWORLD(self));

	self->building_tint = func;
	self->building_tint_data = user_data;
}

void
lf_overworld_set_threaded(
	LfOverworld *self,
	gboolean     threaded
){
	g_autoptr(GError) error = NULL;

	g_return_if_fail(LF_IS_OVERWORLD(self));

	threaded = threaded != FALSE;
	if (threaded == self->threaded)
		return;
	if (!threaded) {
		/* back to synchronous: the workers finish, their results go */
		if (self->pool != NULL)
			g_thread_pool_free(self->pool, TRUE, TRUE);
		self->pool = NULL;
		g_mutex_lock(&self->prefetch_lock);
		g_hash_table_remove_all(self->prefetch);
		g_mutex_unlock(&self->prefetch_lock);
		self->threaded = FALSE;
		return;
	}
	self->pool = g_thread_pool_new(prefetch_run, self, PREFETCH_THREADS, FALSE, &error);
	if (self->pool == NULL) {
		g_warning("overworld: no streaming threads (%s); sampling stays on the main thread",
		          error != NULL ? error->message : "unknown error");
		return;
	}
	self->threaded = TRUE;
	submit_prefetches(self);
}

gboolean
lf_overworld_get_threaded(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);

	return self->threaded;
}

/* --- start --- */

/*
 * start_position:
 * The built location's start marker (an eye-level point, lowered to the
 * feet), else the pixel centre on the ground.
 */
static void
start_position(
	LfOverworld *self,
	PixelRecord *rec,
	gfloat      *out
){
	gfloat origin[3];
	gfloat marker[3];
	gfloat height;

	lf_overworld_get_pixel_scene_origin(self, rec->x, rec->y, origin);
	if (rec->location_built && rec->scene != NULL &&
	    lf_scene_get_start(rec->scene, marker)) {
		out[0] = origin[0] + marker[0];
		out[1] = origin[1] + marker[1] - LF_CAMERA_RIG_EYE_HEIGHT;
		out[2] = origin[2] + marker[2];
		return;
	}

	lf_streaming_plan_get_map_pixel_origin(self->plan, rec->x, rec->y, origin);
	out[0] = origin[0] + LF_TERRAIN_SIZE * 0.5f;
	out[1] = origin[1];
	out[2] = origin[2] - LF_TERRAIN_SIZE * 0.5f;
	if (lf_overworld_get_ground_height(self, out[0], out[2], &height))
		out[1] = height;
}

gboolean
lf_overworld_start_at_map_pixel(
	LfOverworld  *self,
	gint          map_pixel_x,
	gint          map_pixel_y,
	gfloat       *out_position,
	GError      **error
){
	PixelRecord *rec;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);

	/* InitWorld: forget everything, the start pixel becomes the origin
	 * (the plan clamps it to the map) */
	g_array_set_size(self->pending, 0);
	g_mutex_lock(&self->prefetch_lock);
	g_hash_table_remove_all(self->prefetch);
	g_mutex_unlock(&self->prefetch_lock);
	clear_pixels(self);
	lrg_terrain_clear(self->terrain);
	self->n_locations = 0;
	lf_streaming_plan_reset(self->plan, map_pixel_x, map_pixel_y);
	lf_streaming_plan_get_current_map_pixel(self->plan, &map_pixel_x, &map_pixel_y);
	sync_terrain_origin(self);

	rec = load_pixel(self, map_pixel_x, map_pixel_y);
	if (rec == NULL || !rec->has_chunk) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "start map pixel (%d, %d) could not be sampled", map_pixel_x, map_pixel_y);
		clear_pixels(self);
		lrg_terrain_clear(self->terrain);
		self->n_locations = 0;
		return FALSE;
	}

	start_position(self, rec, self->start);
	if (out_position != NULL) {
		out_position[0] = self->start[0];
		out_position[1] = self->start[1];
		out_position[2] = self->start[2];
	}
	return TRUE;
}

gboolean
lf_overworld_start_at_location(
	LfOverworld  *self,
	LfLocation   *location,
	gfloat       *out_position,
	GError      **error
){
	const LfLocationSummary *summary;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);
	g_return_val_if_fail(location != NULL, FALSE);

	summary = lf_location_get_summary(location);
	return lf_overworld_start_at_map_pixel(self, summary->map_pixel_x, summary->map_pixel_y,
	                                       out_position, error);
}

void
lf_overworld_get_start_position(
	LfOverworld *self,
	gfloat      *out_position
){
	g_return_if_fail(LF_IS_OVERWORLD(self));
	g_return_if_fail(out_position != NULL);

	out_position[0] = self->start[0];
	out_position[1] = self->start[1];
	out_position[2] = self->start[2];
}

/* --- hooks --- */

/* time-of-day: hour, day, month, year (day and month zero-based) */
static void
emit_time_of_day(LfOverworld *self)
{
	g_autoptr(LfHookEvent) event = NULL;

	if (lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_TIME_OF_DAY) == 0)
		return;
	event = lf_hook_event_new(LF_HOOK_TIME_OF_DAY);
	lf_hook_event_set_int(event, "hour", lf_world_time_get_hour(self->clock));
	lf_hook_event_set_int(event, "day", lf_world_time_get_day(self->clock));
	lf_hook_event_set_int(event, "month", lf_world_time_get_month(self->clock));
	lf_hook_event_set_int(event, "year", lf_world_time_get_year(self->clock));
	lf_hook_bus_emit(self->hooks, event);
}

/* map-pixel-changed: map-x, map-y, climate (CLIMATE.PAK value), climate-name */
static void
emit_map_pixel_changed(
	LfOverworld *self,
	gint         x,
	gint         y
){
	g_autoptr(LfHookEvent) event = NULL;
	const gchar *nick;
	gint climate;

	if (lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_MAP_PIXEL_CHANGED) == 0)
		return;
	climate = lf_maps_file_get_climate_index(self->maps, x, y);
	event = lf_hook_event_new(LF_HOOK_MAP_PIXEL_CHANGED);
	lf_hook_event_set_int(event, "map-x", x);
	lf_hook_event_set_int(event, "map-y", y);
	lf_hook_event_set_int(event, "climate", climate);
	nick = climate >= 0 ? lf_enum_to_nick(LF_TYPE_CLIMATE, climate) : NULL;
	if (nick != NULL)
		lf_hook_event_set_string(event, "climate-name", nick);
	lf_hook_bus_emit(self->hooks, event);
}

/* location-enter / location-exit: name, region, pixel, type, region index */
static void
emit_location(
	LfOverworld *self,
	LfHookPoint  point,
	LfLocation  *location
){
	g_autoptr(LfHookEvent) event = NULL;
	const LfLocationSummary *summary;
	const gchar *type_nick;

	summary = lf_location_get_summary(location);
	event = lf_hook_event_new(point);
	lf_hook_event_set_string(event, "location-name", lf_location_get_name(location));
	lf_hook_event_set_string(event, "region-name", lf_location_get_region_name(location));
	lf_hook_event_set_int(event, "map-x", summary->map_pixel_x);
	lf_hook_event_set_int(event, "map-y", summary->map_pixel_y);
	type_nick = lf_enum_to_nick(LF_TYPE_LOCATION_TYPE, (gint)summary->location_type);
	if (type_nick != NULL)
		lf_hook_event_set_string(event, "location-type", type_nick);
	lf_hook_event_set_int(event, "region-index", (gint64)lf_location_get_region_index(location));
	lf_hook_bus_emit(self->hooks, event);
}

/*
 * find_location:
 * The location of a map pixel: from its record when loaded, otherwise
 * from MAPS.BSA (ContentReader.HasLocation).  Returns a new reference.
 */
static LfLocation *
find_location(
	LfOverworld *self,
	gint         x,
	gint         y
){
	g_autoptr(GError) error = NULL;
	PixelRecord *rec;
	guint region;
	guint index;
	LfLocation *location;

	rec = lookup_record(self, x, y);
	if (rec != NULL)
		return rec->location != NULL ? lf_location_ref(rec->location) : NULL;

	if (!lf_maps_file_find_location_at_map_pixel(self->maps, x, y, &region, &index, &error)) {
		if (!g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND))
			g_debug("overworld: map pixel (%d, %d): %s", x, y, error->message);
		return NULL;
	}
	location = lf_maps_file_get_location(self->maps, region, index, &error);
	if (location == NULL)
		g_debug("overworld: map pixel (%d, %d): %s", x, y, error->message);
	return location;
}

static void
map_pixel_changed(LfOverworld *self)
{
	LfLocation *location;
	gint x;
	gint y;

	lf_streaming_plan_get_current_map_pixel(self->plan, &x, &y);
	emit_map_pixel_changed(self, x, y);

	location = find_location(self, x, y);
	if (self->current_location != NULL)
		emit_location(self, LF_HOOK_LOCATION_EXIT, self->current_location);
	g_clear_pointer(&self->current_location, lf_location_unref);
	self->current_location = location;
	if (location != NULL)
		emit_location(self, LF_HOOK_LOCATION_ENTER, location);
}

/*
 * refresh_ground_textures:
 * The terrain copies Texture2D when a material is set.  A replacement
 * that arrives later is a different GrlTexture, so it has to be set
 * again.  Tiles still streaming stay on the list; a settled one leaves.
 */
static void
refresh_ground_textures(LfOverworld *self)
{
	guint i;

	if (self->assets == NULL || self->upgrading->len == 0)
		return;

	i = 0;
	while (i < self->upgrading->len) {
		g_autoptr(GError) error = NULL;
		GroundUpgrade *up;
		GrlTexture *texture;
		GrlTexture *shown;
		guint material;
		guint archive;
		guint record;
		gboolean pending;

		up = &g_array_index(self->upgrading, GroundUpgrade, i);
		material = up->material;
		shown = up->shown;
		archive = material / MATERIAL_STRIDE;
		record = material % MATERIAL_STRIDE;
		texture = lf_assets_get_texture(self->assets, archive, record, 0, FALSE, &error);
		pending = lf_assets_texture_is_pending(self->assets, archive, record, 0, FALSE);
		if (texture != NULL && texture != shown) {
			lrg_terrain_set_material_texture(self->terrain, material, texture);
			up = &g_array_index(self->upgrading, GroundUpgrade, i);
			up->shown = texture;
		}
		if (pending) {
			i++;
			continue;
		}
		if (texture == NULL) {
			g_warning("overworld: ground texture %u.%u: %s", archive, record,
			          error != NULL ? error->message : "no texture");
		}
		g_array_remove_index_fast(self->upgrading, i);
	}
}

/* --- per frame --- */

gboolean
lf_overworld_update(
	LfOverworld  *self,
	const gfloat *player_position,
	gdouble       delta,
	gfloat       *out_offset
){
	GHashTableIter iter;
	gpointer value;
	gfloat offset[3];
	gboolean moved;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);
	g_return_val_if_fail(player_position != NULL, FALSE);

	/* 1. clock (a shared clock belongs to its owner) */
	if (!self->clock_shared) {
		lf_world_time_update(self->clock, MAX(delta, 0.0));
		if (lf_world_time_poll_changes(self->clock) & LF_WORLD_TIME_CHANGE_HOUR)
			emit_time_of_day(self);
	}

	/* 2. map pixel */
	if (lf_streaming_plan_update(self->plan, player_position))
		map_pixel_changed(self);

	/* 3. and 4. stream */
	lf_perf_begin(LF_PERF_STREAM);
	apply_plan(self);
	load_queued(self, self->budget, FALSE);
	lf_perf_end(LF_PERF_STREAM);

	/* 5. animate */
	g_hash_table_iter_init(&iter, self->pixels);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		PixelRecord *rec;

		rec = (PixelRecord *)value;
		if (rec->scene != NULL) {
			/* pack-finish: a mill turns by the clock's hour */
			if (self->clock != NULL) {
				lf_scene_set_hour(rec->scene, lf_world_time_get_hour(self->clock));
				/* pack-behaviours: what exists in winter only follows the calendar */
				lf_scene_set_season(rec->scene, lf_world_time_get_season(self->clock));
			}
			lf_scene_update(rec->scene, (gfloat)delta);
		}
	}
	/* after the scenes, so flats spend this frame's read budget first */
	refresh_ground_textures(self);

	/* 6. floating origin */
	moved = lf_streaming_plan_rebase(self->plan, player_position, offset);
	if (moved) {
		sync_terrain_origin(self);
		self->start[0] += offset[0];
		self->start[1] += offset[1];
		self->start[2] += offset[2];
	}
	if (out_offset != NULL) {
		out_offset[0] = offset[0];
		out_offset[1] = offset[1];
		out_offset[2] = offset[2];
	}
	return moved;
}

/* --- queries --- */

guint
lf_overworld_get_pending_count(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), 0);
	return self->pending->len;
}

guint
lf_overworld_get_loaded_count(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), 0);
	return g_hash_table_size(self->pixels);
}

GArray *
lf_overworld_list_pixels(LfOverworld *self)
{
	GHashTableIter iter;
	gpointer value;
	GArray *pixels;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), NULL);

	pixels = g_array_sized_new(FALSE, FALSE, sizeof(LfMapPixel), g_hash_table_size(self->pixels));
	g_hash_table_iter_init(&iter, self->pixels);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		LfMapPixel p;

		p.x = ((PixelRecord *)value)->x;
		p.y = ((PixelRecord *)value)->y;
		g_array_append_val(pixels, p);
	}
	return pixels;
}

guint
lf_overworld_reload_pixels(
	LfOverworld            *self,
	LfOverworldPixelFilter  filter,
	gpointer                user_data
){
	g_autoptr(GArray) loaded = NULL;
	guint queued;
	guint i;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), 0);
	g_return_val_if_fail(filter != NULL, 0);

	/* the list is a copy: unloading changes the table */
	loaded = lf_overworld_list_pixels(self);
	queued = 0;
	for (i = 0; i < loaded->len; i++) {
		LfMapPixel p;

		p = g_array_index(loaded, LfMapPixel, i);
		if (!filter(p.x, p.y, user_data))
			continue;
		unqueue(self, p.x, p.y);
		unload_pixel(self, p.x, p.y);
		g_array_append_val(self->pending, p);
		queued++;
	}
	if (queued > 0)
		sort_pending(self);
	return queued;
}

gboolean
lf_overworld_is_pixel_loaded(
	LfOverworld *self,
	gint         map_pixel_x,
	gint         map_pixel_y
){
	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);
	return lookup_record(self, map_pixel_x, map_pixel_y) != NULL;
}

guint
lf_overworld_get_terrain_chunk_count(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), 0);
	return lrg_terrain_get_chunk_count(self->terrain);
}

gboolean
lf_overworld_has_terrain_chunk(
	LfOverworld *self,
	gint         map_pixel_x,
	gint         map_pixel_y
){
	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);
	return lrg_terrain_has_chunk(self->terrain, map_pixel_x, map_pixel_y);
}

guint
lf_overworld_get_flat_count(LfOverworld *self)
{
	GHashTableIter iter;
	gpointer value;
	guint total;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), 0);

	total = 0;
	g_hash_table_iter_init(&iter, self->pixels);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		PixelRecord *rec;

		rec = (PixelRecord *)value;
		if (rec->scene != NULL)
			total += lf_scene_get_flat_count(rec->scene);
	}
	return total;
}

guint
lf_overworld_get_location_count(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), 0);
	return self->n_locations;
}

LfWodLocations *
lf_overworld_get_wod_locations(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), NULL);
	return self->wod;
}

guint
lf_overworld_get_wod_location_count(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), 0);
	return self->n_wod;
}

void
lf_overworld_get_wod_stats(
	LfOverworld *self,
	LfWodStats  *out_stats
){
	g_return_if_fail(LF_IS_OVERWORLD(self));
	g_return_if_fail(out_stats != NULL);
	*out_stats = self->wod_stats;
}

void
lf_overworld_get_current_map_pixel(
	LfOverworld *self,
	gint        *map_pixel_x,
	gint        *map_pixel_y
){
	g_return_if_fail(LF_IS_OVERWORLD(self));
	lf_streaming_plan_get_current_map_pixel(self->plan, map_pixel_x, map_pixel_y);
}

LfLocation *
lf_overworld_get_current_location(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), NULL);
	return self->current_location;
}

/*
 * lf_overworld_get_object_location:
 * Load ids are scoped per region, location and block, so two pixels can
 * number a door the same way.  Pointer identity is the check that the
 * object really lives in that pixel's scene.
 */
LfLocation *
lf_overworld_get_object_location(
	LfOverworld   *self,
	LfSceneObject *object
){
	GHashTableIter iter;
	gpointer value;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), NULL);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(object), NULL);

	g_hash_table_iter_init(&iter, self->pixels);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		PixelRecord *rec;
		LfSceneObject *found;

		rec = (PixelRecord *)value;
		if (rec->scene == NULL)
			continue;
		found = lf_scene_find_object(rec->scene, lf_scene_object_get_load_id(object));
		if (found == object)
			return rec->location;
	}
	return NULL;
}

LfScene *
lf_overworld_get_pixel_scene(
	LfOverworld *self,
	gint         map_pixel_x,
	gint         map_pixel_y
){
	PixelRecord *rec;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), NULL);

	rec = lookup_record(self, map_pixel_x, map_pixel_y);
	return rec != NULL ? rec->scene : NULL;
}

gboolean
lf_overworld_get_pixel_scene_origin(
	LfOverworld *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	gfloat      *out_origin
){
	PixelRecord *rec;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);
	g_return_val_if_fail(out_origin != NULL, FALSE);

	rec = lookup_record(self, map_pixel_x, map_pixel_y);
	if (rec == NULL)
		return FALSE;
	lf_streaming_plan_get_map_pixel_origin(self->plan, map_pixel_x, map_pixel_y, out_origin);
	out_origin[0] += rec->anchor[0];
	out_origin[1] += rec->anchor[1];
	out_origin[2] += rec->anchor[2];
	return TRUE;
}

gboolean
lf_overworld_get_pixel_frame_origin(
	LfOverworld *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	gfloat      *out_origin
){
	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);
	g_return_val_if_fail(out_origin != NULL, FALSE);

	/* the map pixel origin carries the floating origin's height: engine Y of world height 0 */
	lf_streaming_plan_get_map_pixel_origin(self->plan, map_pixel_x, map_pixel_y, out_origin);
	return TRUE;
}

gboolean
lf_overworld_get_pixel_location_rect(
	LfOverworld *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	gfloat       clearance,
	gfloat      *out_rect
){
	PixelRecord *rec;
	gfloat origin[3];
	gfloat width;
	gfloat height;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);
	g_return_val_if_fail(out_rect != NULL, FALSE);

	rec = lookup_record(self, map_pixel_x, map_pixel_y);
	/* without BLOCKS.BSA the location has no anchor: no area either */
	if (rec == NULL || rec->location == NULL || self->blocks == NULL)
		return FALSE;
	lf_overworld_get_pixel_scene_origin(self, map_pixel_x, map_pixel_y, origin);
	width = (gfloat)lf_location_get_width(rec->location) * LF_RMB_SIDE;
	height = (gfloat)lf_location_get_height(rec->location) * LF_RMB_SIDE;
	/* the blocks run east (+X) and north (-Z) from the location's origin */
	out_rect[0] = origin[0] - clearance;
	out_rect[1] = origin[2] - height - clearance;
	out_rect[2] = origin[0] + width + clearance;
	out_rect[3] = origin[2] + clearance;
	return TRUE;
}

gboolean
lf_overworld_get_map_pixel_start(
	LfOverworld *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	gfloat      *out_position
){
	PixelRecord *rec;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);
	g_return_val_if_fail(out_position != NULL, FALSE);

	rec = lookup_record(self, map_pixel_x, map_pixel_y);
	if (rec == NULL)
		return FALSE;
	start_position(self, rec, out_position);
	return TRUE;
}

gboolean
lf_overworld_get_ground_height(
	LfOverworld *self,
	gfloat       x,
	gfloat       z,
	gfloat      *out_height
){
	gdouble origin[3];
	gfloat height;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);

	/* engine -> absolute, query, absolute height -> engine */
	lf_streaming_plan_get_absolute_origin(self->plan, origin);
	if (!lrg_terrain_height_at(self->terrain, (gdouble)x + origin[0], (gdouble)z + origin[2], &height))
		return FALSE;
	if (out_height != NULL)
		*out_height = (gfloat)((gdouble)height - origin[1]);
	return TRUE;
}

guint
lf_overworld_fill_inland_water(
	LfOverworld  *self,
	LfWater      *water,
	const gfloat *centre,
	gfloat        radius,
	gint          level
){
	gdouble origin[3];
	gdouble ax;
	gdouble az;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), 0);
	g_return_val_if_fail(LF_IS_WATER(water), 0);
	g_return_val_if_fail(centre != NULL, 0);

	if (self->look == NULL || !isfinite(centre[0]) || !isfinite(centre[2]) || !(radius > 0.0f))
		return 0;
	lf_streaming_plan_get_absolute_origin(self->plan, origin);
	ax = (gdouble)centre[0] + origin[0];
	az = (gdouble)centre[2] + origin[2];
	return lf_world_look_fill_inland_water(self->look, water, origin, ax - radius, az - radius, ax + radius,
	                                       az + radius, level);
}

gboolean
lf_overworld_get_tile_at(
	LfOverworld *self,
	gfloat       x,
	gfloat       z,
	guint       *out_record
){
	gdouble origin[3];
	gdouble abs_x;
	gdouble abs_z;
	PixelRecord *rec;
	gint px;
	gint py;
	gint col;
	gint south;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);

	/* engine -> absolute: X from the map's west edge, Z from its north
	 * edge (map pixel Y grows south) */
	lf_streaming_plan_get_absolute_origin(self->plan, origin);
	abs_x = (gdouble)x + origin[0];
	abs_z = (gdouble)z + origin[2];
	px = (gint)floor(abs_x / (gdouble)LF_TERRAIN_SIZE);
	py = (gint)floor(abs_z / (gdouble)LF_TERRAIN_SIZE);
	rec = lookup_record(self, px, py);
	if (rec == NULL || rec->tiles == NULL)
		return FALSE;
	col = (gint)floor((abs_x - (gdouble)px * LF_TERRAIN_SIZE) / (gdouble)LF_TERRAIN_TILE_SIZE);
	south = (gint)floor((abs_z - (gdouble)py * LF_TERRAIN_SIZE) / (gdouble)LF_TERRAIN_TILE_SIZE);
	col = CLAMP(col, 0, LF_TERRAIN_TILEMAP_DIM - 1);
	south = CLAMP(south, 0, LF_TERRAIN_TILEMAP_DIM - 1);
	/* rows grow north */
	if (out_record != NULL)
		*out_record = rec->tiles[(gsize)(LF_TERRAIN_TILEMAP_DIM - 1 - south) * LF_TERRAIN_TILEMAP_DIM +
		                         (gsize)col] & 0x3fu;
	return TRUE;
}

gboolean
lf_overworld_ground_func(
	gfloat    x,
	gfloat    z,
	gfloat   *height,
	gpointer  user_data
){
	g_return_val_if_fail(LF_IS_OVERWORLD(user_data), FALSE);
	return lf_overworld_get_ground_height(LF_OVERWORLD(user_data), x, z, height);
}

void
lf_overworld_set_from_ship(
	LfOverworld *self,
	gboolean     from_ship
){
	g_return_if_fail(LF_IS_OVERWORLD(self));

	self->from_ship = from_ship;
}

gboolean
lf_overworld_get_from_ship(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);

	return self->from_ship;
}

gfloat
lf_overworld_get_draw_distance(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), 0.0f);
	return ((gfloat)lf_streaming_plan_get_view_distance(self->plan) + 0.5f) * LF_TERRAIN_SIZE;
}

/* --- GPU --- */

/*
 * assign_materials:
 * Gives every newly seen terrain material its ground tile texture.  A
 * missing texture is logged and the material keeps raylib's white
 * texture.  A replacement that is still streaming is drawn as classic
 * art and remembered so refresh_ground_textures() can replace it.
 */
static void
assign_materials(LfOverworld *self)
{
	guint i;

	for (i = 0; i < self->new_materials->len; i++) {
		g_autoptr(GError) error = NULL;
		GrlTexture *texture;
		guint material;
		guint archive;
		guint record;
		gboolean pending;

		material = g_array_index(self->new_materials, guint, i);
		archive = material / MATERIAL_STRIDE;
		record = material % MATERIAL_STRIDE;
		texture = lf_assets_get_texture(self->assets, archive, record, 0, FALSE, &error);
		pending = lf_assets_texture_is_pending(self->assets, archive, record, 0, FALSE);
		if (pending) {
			GroundUpgrade up;

			up.material = material;
			up.shown = texture;
			if (texture != NULL)
				lrg_terrain_set_material_texture(self->terrain, material, texture);
			g_array_append_val(self->upgrading, up);
			continue;
		}
		if (texture == NULL) {
			g_warning("overworld: ground texture %u.%u: %s", archive, record,
			          error != NULL ? error->message : "no texture");
			continue;
		}
		lrg_terrain_set_material_texture(self->terrain, material, texture);
	}
	g_array_set_size(self->new_materials, 0);
}

gboolean
lf_overworld_upload(
	LfOverworld  *self,
	GError      **error
){
	GHashTableIter iter;
	gpointer value;

	g_return_val_if_fail(LF_IS_OVERWORLD(self), FALSE);

	assign_materials(self);
	if (!lrg_terrain_upload(self->terrain, error))
		return FALSE;

	g_hash_table_iter_init(&iter, self->pixels);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		PixelRecord *rec;

		rec = (PixelRecord *)value;
		if (rec->scene == NULL || rec->uploaded)
			continue;
		if (!lf_scene_upload(rec->scene, error))
			return FALSE;
		rec->uploaded = TRUE;
	}
	self->needs_upload = FALSE;
	return TRUE;
}

/*
 * update_painted_sky:
 * Daggerfall's sky (DaggerfallSky.ApplyTimeAndSpace): the set of the
 * player's climate by season or weather, the frame by the sky curve, the
 * night picture at night.  Returns %FALSE when the SKY/NITE files cannot
 * be read; the gradient dome stays then (warned once).
 */
static gboolean
update_painted_sky(LfOverworld *self)
{
	g_autoptr(GError) error = NULL;
	LfClimateSettings settings;
	LfSkySelection selection;
	gint x;
	gint y;

	if (self->sky_warned)
		return FALSE;

	lf_streaming_plan_get_current_map_pixel(self->plan, &x, &y);
	lf_maps_file_get_world_climate_settings(lf_maps_file_get_climate_index(self->maps, x, y),
	                                        &settings);
	lf_sky_select(settings.sky_base, (gint)lf_world_time_get_season(self->clock),
	              self->sky_weather, lf_world_time_is_night(self->clock),
	              lf_world_time_get_sky_frame(self->clock), &selection);

	if (!lf_sky_set_selection(self->painted, &selection, &error)) {
		g_warning("overworld: no classic sky (%s); using the gradient sky", error->message);
		self->sky_warned = TRUE;
		return FALSE;
	}
	return lf_sky_apply(self->painted, self->sky);
}

/*
 * update_sky:
 * The painted sky when the data has it; otherwise colours from the
 * dome's time-of-day keyframes at the clock's hour with the sun
 * following LfWorldTime (SunlightManager), whose direction is the way
 * the light travels, so the dome gets its negation.  Either way the
 * horizon colour is kept for the fog.
 */
static void
update_sky(LfOverworld *self)
{
	GrlVector3 towards_sun;
	GrlColor horizon;
	gfloat direction[3];
	gfloat hours;

	/* M14 U14.2: the procedural sky replaces the painted one */
	if (self->sky_view != NULL && lf_sky_view_is_procedural(self->sky_view)) {
		lf_sky_view_apply_dome(self->sky_view, self->sky);
	} else if (!update_painted_sky(self)) {
		hours = (gfloat)lf_world_time_get_hour(self->clock) +
		        (gfloat)lf_world_time_get_minute(self->clock) / 60.0f +
		        (gfloat)(lf_world_time_get_second(self->clock) / 3600.0);
		lrg_sky_dome_set_time_of_day(self->sky, hours);

		lf_world_time_get_sun_direction(self->clock, direction);
		towards_sun.x = -direction[0];
		towards_sun.y = -direction[1];
		towards_sun.z = -direction[2];
		lrg_sky_dome_set_sun_direction(self->sky, &towards_sun);
	}

	lrg_sky_dome_get_horizon_color(self->sky, &horizon);
	self->sky_horizon[0] = (gfloat)horizon.r / 255.0f;
	self->sky_horizon[1] = (gfloat)horizon.g / 255.0f;
	self->sky_horizon[2] = (gfloat)horizon.b / 255.0f;
}

/* documented in lf-sky-private.h */
void
lf_overworld_get_sky_horizon_color(
	LfOverworld *self,
	gfloat      *rgb
){
	g_return_if_fail(LF_IS_OVERWORLD(self));
	g_return_if_fail(rgb != NULL);

	memcpy(rgb, self->sky_horizon, sizeof(self->sky_horizon));
}

/* documented in lf-sky-private.h */
void
lf_overworld_set_sky_view(
	LfOverworld *self,
	LfSkyView   *view
){
	g_return_if_fail(LF_IS_OVERWORLD(self));
	g_return_if_fail(view == NULL || LF_IS_SKY_VIEW(view));

	g_set_object(&self->sky_view, view);
}

/* documented in lf-sky-private.h */
void
lf_overworld_set_snow_ground(
	LfOverworld *self,
	gboolean     snow_ground
){
	g_return_if_fail(LF_IS_OVERWORLD(self));
	self->snow_ground = snow_ground ? TRUE : FALSE;
}

/* documented in lf-sky-private.h */
void
lf_overworld_set_seasonal_flats(
	LfOverworld *self,
	gboolean     seasonal
){
	g_return_if_fail(LF_IS_OVERWORLD(self));
	self->seasonal_flats = seasonal ? TRUE : FALSE;
}

/* documented in lf-sky-private.h */
void
lf_overworld_set_sky_weather(
	LfOverworld *self,
	gint         weather_style
){
	g_return_if_fail(LF_IS_OVERWORLD(self));

	self->sky_weather = weather_style;
}

/* the environment variable that turns map pixel culling off (debug) */
#define NO_CULL_ENV "LIBREFALL_NO_CULL"

/*
 * current_frustum:
 * The frustum of the camera rlgl draws with now (the template's 3D
 * mode: the modelview is the camera's view).  Returns %FALSE when
 * culling is switched off.
 */
static gboolean
current_frustum(LfFrustum *frustum)
{
	static gint culling = -1;
	Matrix view;
	Matrix projection;
	gfloat v[16];
	gfloat p[16];

	if (culling < 0)
		culling = g_getenv(NO_CULL_ENV) == NULL ? 1 : 0;
	if (!culling)
		return FALSE;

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
	return TRUE;
}

/*
 * draw_terrain_chunks:
 * The loaded chunks whose box (in draw space: absolute minus the
 * terrain's origin) the camera can see.
 */
static void
draw_terrain_chunks(
	LfOverworld     *self,
	const LfFrustum *frustum
){
	GHashTableIter iter;
	gpointer value;
	gdouble origin[3];

	if (frustum == NULL) {
		lrg_terrain_draw(self->terrain);
		lf_perf_count(LF_PERF_COUNT_CHUNKS, lrg_terrain_get_chunk_count(self->terrain));
		return;
	}

	lrg_terrain_get_origin(self->terrain, &origin[0], &origin[1], &origin[2]);
	g_hash_table_iter_init(&iter, self->pixels);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		PixelRecord *rec;
		gdouble lo[3];
		gdouble hi[3];
		gfloat min[3];
		gfloat max[3];
		guint axis;

		rec = (PixelRecord *)value;
		if (!rec->has_chunk ||
		    !lrg_terrain_get_chunk_bounds(self->terrain, rec->x, rec->y, &lo[0], &lo[1], &lo[2],
		                                  &hi[0], &hi[1], &hi[2]))
			continue;
		for (axis = 0; axis < 3; axis++) {
			min[axis] = (gfloat)(lo[axis] - origin[axis]);
			max[axis] = (gfloat)(hi[axis] - origin[axis]);
		}
		if (!lf_frustum_test_box(frustum, min, max))
			continue;
		lrg_terrain_draw_chunk(self->terrain, rec->x, rec->y);
		lf_perf_count(LF_PERF_COUNT_CHUNKS, 1);
	}
}

void
lf_overworld_draw(
	LfOverworld  *self,
	const gfloat *camera_position
){
	LfFrustum frustum;
	gboolean culling;
	g_autoptr(GError) error = NULL;
	GHashTableIter iter;
	gpointer value;
	GrlVector3 eye;
	GrlShader *shader;

	g_return_if_fail(LF_IS_OVERWORLD(self));
	g_return_if_fail(camera_position != NULL);

	/* lazy upload of what the last updates loaded */
	lf_perf_begin(LF_PERF_UPLOAD);
	if (self->needs_upload && !lf_overworld_upload(self, &error) && !self->upload_warned) {
		g_warning("overworld: upload failed: %s", error->message);
		self->upload_warned = TRUE;
	}
	lf_perf_end(LF_PERF_UPLOAD);

	/* 1. sky, centred on the eye with depth off */
	eye.x = camera_position[0];
	eye.y = camera_position[1];
	eye.z = camera_position[2];
	if (self->sky_radius != lf_overworld_get_draw_distance(self) * SKY_RADIUS_RATIO) {
		self->sky_radius = lf_overworld_get_draw_distance(self) * SKY_RADIUS_RATIO;
		lrg_sky_dome_set_radius(self->sky, self->sky_radius);
	}
	/* M14: a shadow pass casts with the terrain and the scenes only */
	if (!lf_lighting_is_shadow_pass()) {
		lf_perf_begin(LF_PERF_SKY);
		update_sky(self);
		lrg_sky_dome_draw(self->sky, &eye);
		/* M14 U14.2: the bodies, the horizon's weather and the clouds */
		if (self->sky_view != NULL)
			lf_sky_view_draw_sky(self->sky_view, camera_position, self->sky_radius);
		lf_perf_end(LF_PERF_SKY);
	}

	/* 2. terrain (its own floating origin), lit while a lighting draws
	 * (the shader reference is dropped again right away, as for the
	 * model batches) */
	lf_perf_begin(LF_PERF_TERRAIN);
	culling = current_frustum(&frustum);
	shader = lf_lighting_get_draw_shader();
	if (shader != NULL)
		lrg_terrain_set_shader(self->terrain, shader);
	draw_terrain_chunks(self, culling ? &frustum : NULL);
	if (shader != NULL)
		lrg_terrain_set_shader(self->terrain, NULL);
	/* M14 U14.2: lying snow, its tracks and the cloud shadows, a second
	 * blended pass over the same chunks; only when no lighting draws them:
	 * the lit shader applies the same overlay in its own pass (U14.10,
	 * lf_sky_view_get_lit_overlay()), terrain and buildings alike */
	if (shader == NULL && !lf_lighting_is_shadow_pass() && self->sky_view != NULL &&
	    lf_sky_view_begin_ground(self->sky_view, self->terrain)) {
		draw_terrain_chunks(self, culling ? &frustum : NULL);
		lf_sky_view_end_ground(self->sky_view, self->terrain);
	}
	lf_perf_end(LF_PERF_TERRAIN);

	/* 3. pixel scenes the camera can see, each translated to its anchor */
	g_hash_table_iter_init(&iter, self->pixels);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		PixelRecord *rec;
		gfloat origin[3];
		gfloat local_eye[3];

		rec = (PixelRecord *)value;
		if (rec->scene == NULL || !rec->uploaded)
			continue;
		lf_overworld_get_pixel_scene_origin(self, rec->x, rec->y, origin);
		if (culling) {
			gfloat min[3];
			gfloat max[3];
			guint axis;

			if (!lf_scene_get_draw_bounds(rec->scene, min, max))
				continue;
			for (axis = 0; axis < 3; axis++) {
				min[axis] += origin[axis];
				max[axis] += origin[axis];
			}
			if (!lf_frustum_test_box(&frustum, min, max)) {
				lf_perf_count(LF_PERF_COUNT_SCENES_CULLED, 1);
				continue;
			}
		}
		local_eye[0] = camera_position[0] - origin[0];
		local_eye[1] = camera_position[1] - origin[1];
		local_eye[2] = camera_position[2] - origin[2];
		/* M14 U14.2: the day's wind in the trees */
		if (self->sky_view != NULL) {
			gfloat wind[5];
			gdouble wind_time;

			lf_sky_view_get_wind(self->sky_view, &wind[0], &wind[1], &wind[2], &wind[3], &wind[4],
			                     &wind_time);
			lf_scene_set_wind(rec->scene, wind[0], wind[1], wind[2], wind[3], wind[4], wind_time);
		}

		lf_perf_count(LF_PERF_COUNT_SCENES, 1);
		grl_rlgl_push_matrix();
		grl_rlgl_translatef(origin[0], origin[1], origin[2]);
		lf_scene_draw(rec->scene, local_eye);
		/* M14 (U14.3): video.windows real, the glass over the walls */
		lf_world_look_draw_scene_windows(self->look, rec->scene, local_eye);
		grl_rlgl_pop_matrix();
	}

	/* 4. M14 (U14.3): the world look's own pass (nothing when classic) */
	lf_world_look_draw(self->look, self, camera_position);
}

void
lf_overworld_set_particle_light(
	LfOverworld  *self,
	const gfloat *rgb
){
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_OVERWORLD(self));
	g_return_if_fail(rgb != NULL);

	g_hash_table_iter_init(&iter, self->pixels);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		PixelRecord *rec;

		rec = (PixelRecord *)value;
		if (rec->scene != NULL)
			lf_scene_set_particle_light(rec->scene, rgb);
	}
}

void
lf_overworld_draw_particles(
	LfOverworld  *self,
	const gfloat *camera_position
){
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_OVERWORLD(self));
	g_return_if_fail(camera_position != NULL);

	if (lf_lighting_is_shadow_pass())
		return;
	/* every loaded pixel scene with emitters, in its own frame: the
	 * emitters cull by distance (a scene behind the eye still steps, so
	 * its smoke is there when the eye turns) */
	g_hash_table_iter_init(&iter, self->pixels);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		PixelRecord *rec;
		gfloat origin[3];
		gfloat local_eye[3];

		rec = (PixelRecord *)value;
		if (rec->scene == NULL || !rec->uploaded || lf_scene_get_particles(rec->scene) == NULL)
			continue;
		lf_overworld_get_pixel_scene_origin(self, rec->x, rec->y, origin);
		local_eye[0] = camera_position[0] - origin[0];
		local_eye[1] = camera_position[1] - origin[1];
		local_eye[2] = camera_position[2] - origin[2];
		grl_rlgl_push_matrix();
		grl_rlgl_translatef(origin[0], origin[1], origin[2]);
		lf_scene_draw_particles(rec->scene, local_eye);
		grl_rlgl_pop_matrix();
	}
}

LfWorldLook *
lf_overworld_get_world_look(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), NULL);
	return self->look;
}

gfloat
lf_overworld_get_view_reach(LfOverworld *self)
{
	g_return_val_if_fail(LF_IS_OVERWORLD(self), 0.0f);
	return lf_world_look_get_horizon_reach(self->look, lf_overworld_get_draw_distance(self));
}

void
lf_overworld_release_gpu(LfOverworld *self)
{
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_OVERWORLD(self));

	lrg_terrain_unload(self->terrain);
	lf_world_look_release_gpu(self->look);
	lf_sky_release_gpu(self->painted);
	lrg_sky_dome_set_band_texture(self->sky, NULL);
	if (self->sky_view != NULL)
		lf_sky_view_release_gpu(self->sky_view);

	/* LfScene has no unload: dropping the scene frees its meshes now,
	 * while the context is alive */
	g_hash_table_iter_init(&iter, self->pixels);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		PixelRecord *rec;

		rec = (PixelRecord *)value;
		g_clear_object(&rec->scene);
		rec->uploaded = FALSE;
	}
	self->needs_upload = TRUE;
}

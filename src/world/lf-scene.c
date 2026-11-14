/*
 * lf-scene.c - a built area: batched models, billboards and markers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Billboard materials: every (archive, record, frame) gets its own
 * material id in the libregnum billboard batch; animation switches a
 * flat's material to its next frame.  A replacement frame of 512x512
 * texels or more is uploaded later, two per tick (the frame on screen,
 * then the next); until then the flat keeps the latest uploaded frame.
 *
 * Scene objects (M2, U2.2): models of movable and activatable objects
 * stay out of the static batch.  Each distinct object model gets one
 * small LfModelBatch built at the origin; drawing pushes the object's
 * transform onto the rlgl matrix stack and draws that batch, so a
 * moving door or platform costs no re-upload.  The scene also caches
 * one model-space LfCollisionGeometry per object model, shared by every
 * object of that model.
 *
 * Lighting (M4, U4.6): the models draw with the lighting shader through
 * LfModelBatch; the flats are lit per quad by the bound LrgLightSet,
 * except burning light flats (TEXTURE.210), which shine by themselves
 * (emissive).  See docs/world/lighting.org.
 */

#include "librefall.h"
#include "world/lf-scene-private.h"
#include "world/lf-scene-geometry-private.h"
#include "world/lf-lighting-private.h"
#include "world/lf-mesh-rig-private.h"
#include "formats/lf-mesh-private.h"
#include "mod/lf-dfmod-private.h"
#include "util/lf-perf-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfSceneMarker, lf_scene_marker,
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_START, "start"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_ENTER, "enter"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_LIGHT, "light"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_REST, "rest"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_TREASURE, "treasure"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_LADDER_BOTTOM, "ladder-bottom"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_LADDER_TOP, "ladder-top"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_DOOR, "door"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_SPAWN, "spawn"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_BULLETIN_BOARD, "bulletin-board"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_PRISON, "prison"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_PRISON_EXIT, "prison-exit"))

typedef struct {
	guint  archive;
	guint  record;
	guint  frames;
	guint  frame;
	gfloat position[3];
	guint  billboard;       /* index in the billboard batch */
	guint  first_material;  /* material of frame 0; frames are consecutive */
	gboolean visible;
	gfloat width;           /* billboard size (lf_scene_get_draw_bounds) */
	gfloat height;
	gint   prop;            /* the model prop drawing it in its place, or -1 (U9.3) */
	/* crops-parity: the texture drawn (lf_scene_set_flat_look()); the
	 * flat's own archive / record unless another look is set */
	guint  shown_archive;
	guint  shown_record;
	gfloat scale;           /* the placement's own scale (add_flat()) */
	gboolean centered;      /* placed by its centre (add_flat()) */
	gint   seasonal;        /* index in the scene's seasonal looks, or -1 */
	gboolean scenery;       /* an RMB crop-field quad: not a harvestable crop */
	guint  drawn_frame;     /* the frame the billboard material shows */
} Flat;

/*
 * SeasonalLook (crops-parity):
 * A flat drawn with another texture in some seasons
 * (lf_scene_set_flat_seasonal_look()): per #LfWorldSeason, the archive
 * and record drawn (the flat's own when unset).
 */
typedef struct {
	guint flat;
	guint archive[4];
	guint record[4];
} SeasonalLook;

/*
 * crops-parity: Daggerfall Expanded Textures' seasonal crops (Ninelan's,
 * placed by Beautiful Cities' and Beautiful Villages' blocks and named
 * by DET Harvestable Crops): archive 10035 is the spring look of each
 * record, and the pack ships the same records grown on in 10036
 * (summer: flowering, leaves), 10037 (fall: ripe fruit, seed heads) and
 * 10038 (winter: under snow).  Each is drawn only when an installed
 * pack provides it (docs/items/harvesting.org, "Seasons").
 */
#define SEASONAL_CROP_ARCHIVE (10035u)

/*
 * ModelProp (U9.3):
 * A model drawn on its own with a transform: an added model
 * (lf_scene_add_model_mesh()) or a billboard's 3D replacement.
 */
typedef struct {
	LfMesh      *mesh;       /* referenced */
	LfTransform  transform;  /* engine space */
	gboolean     visible;
	gdouble      clock;      /* seconds into the rig's clip (a moving glTF, G8) */
} ModelProp;

typedef struct {
	LfSceneMarker kind;
	gfloat        position[3];
} Marker;

typedef struct {
	guint archive;
	guint record;
	guint frame;
	gboolean ready;  /* uploaded, or failed once */
	gboolean sized;  /* large has been decided */
	gboolean large;  /* a bundle frame of at least 512x512 texels */
	gboolean bound;  /* a texture (classic or final) is on the billboard */
} FlatMaterial;

/* see upload_flat_textures(): classic art is eager, bundle frames are not */
#define FLAT_EAGER_TEXELS ((guint64)512 * 512)
#define FLAT_LARGE_BUDGET (2u)

struct _LfScene {
	GObject            parent_instance;

	LfAssets          *assets;
	LfHookBus         *hooks;
	LfModelBatch      *models;
	LrgBillboardBatch *billboards;
	GArray            *flats;       /* Flat */
	GArray            *animated;    /* guint: the flats with more than one frame (each listed once) */
	GArray            *markers;     /* Marker */
	GArray            *spawns;      /* LfSceneSpawn (M3 contract) */
	GArray            *lights;      /* LfSceneLight (M4 contract) */
	GArray            *materials;   /* FlatMaterial, indexed by material id */
	GHashTable        *first_frame; /* (archive << 8 | record) -> first material + 1 */
	gfloat             anim_time;
	guint              anim_step;
	guint              large_left;   /* bundle frames still uploaded this tick */
	gboolean           uploaded;     /* lf_scene_upload() succeeded */
	gboolean           flats_uploading; /* upload_flat_textures() ran once: frames may be ready */
	LfCollisionGeometry *collision;       /* static collision triangles */
	GPtrArray         *objects;           /* LfSceneObject, insertion order */
	GHashTable        *objects_by_id;     /* guint64 load id -> LfSceneObject (borrowed) */
	GHashTable        *object_models;     /* model id -> LfModelBatch (owned) */
	GHashTable        *model_collision;   /* model id -> LfCollisionGeometry (owned) */
	guint              emissive_checked;  /* flats already given their emissive flag */
	guint              content_serial;    /* lf_scene_get_content_serial() */
	guint              bounds_serial;     /* content_serial + 1 of the cached box */
	gboolean           static_any;        /* the cached box holds something */
	gfloat             static_min[3];     /* models and flats (draw bounds) */
	gfloat             static_max[3];
	GArray            *props;             /* ModelProp (U9.3) */
	GHashTable        *prop_batches;      /* LfMesh* -> LfModelBatch (owned) */
	GArray            *placements;        /* Placement (U13.9) */
	LfParticleFxSet   *fx;                /* particle systems of mod prefabs, nullable */
	gfloat             fx_pending;        /* seconds the particles have not stepped yet */
	GArray            *spinners;          /* Spinner (pack-finish) */
	gint               hour;              /* the hour the spinners turn by (lf_scene_set_hour()) */
	/* pack-behaviours: what exists in winter only (DisableOutsideWinter) */
	LfWorldSeason      season;            /* lf_scene_set_season(); summer until set */
	gint               rmb_climate;       /* CLIMATE.PAK, or -1: winter-only follows the calendar */
	GArray            *winter_fx;         /* guint: emitters of winter-only prefabs */
	GArray            *winter_props;      /* guint: models of winter-only prefabs */
	GArray            *crop_fields;       /* CropField: queued, not laid yet */
	GArray            *seasonal;          /* SeasonalLook (crops-parity) */
};

/* pack-behaviours: a crop field waiting for its block's models */
typedef struct {
	LfMeshCropBatch batch;
	LfTransform     engine;
} CropField;

/*
 * Spinner (pack-finish):
 * A turning part of a placed mod prefab (lf_mesh_get_spinners()): drawn
 * on its own with @base (the owner's placement) and its turn, the angle
 * a function of @turned alone so it is the same for any frame rate.
 */
typedef struct {
	LfMeshSpinner *spinner;   /* referenced */
	LfTransform    base;      /* the owner's placement, engine space */
	gfloat         centre[3]; /* the pivot in scene space, for the cull */
	gdouble        turned;    /* seconds it has turned */
	LfTransform    pose;      /* the transform it was last drawn with */
} Spinner;

/* one static model as a builder placed it (M13, U13.9) */
typedef struct {
	guint32 model_id;
	gfloat  centre[3];
	gfloat  radius;
} Placement;

/* LfSceneSpawn holds no pointers: copies are plain memory copies */
LfSceneSpawn *
lf_scene_spawn_copy(const LfSceneSpawn *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	return (LfSceneSpawn *)g_memdup2(self, sizeof(LfSceneSpawn));
}

void
lf_scene_spawn_free(LfSceneSpawn *self)
{
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfSceneSpawn, lf_scene_spawn, lf_scene_spawn_copy, lf_scene_spawn_free)

/* LfSceneLight holds no pointers either (M4 contract) */
LfSceneLight *
lf_scene_light_copy(const LfSceneLight *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	return (LfSceneLight *)g_memdup2(self, sizeof(LfSceneLight));
}

void
lf_scene_light_free(LfSceneLight *self)
{
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfSceneLight, lf_scene_light, lf_scene_light_copy, lf_scene_light_free)

G_DEFINE_FINAL_TYPE(LfScene, lf_scene, G_TYPE_OBJECT)

static void
spinner_clear(gpointer data)
{
	Spinner *sp;

	sp = (Spinner *)data;
	g_clear_pointer(&sp->spinner, lf_mesh_spinner_unref);
}

static void
model_prop_clear(gpointer data)
{
	ModelProp *prop;

	prop = (ModelProp *)data;
	g_clear_pointer(&prop->mesh, lf_mesh_unref);
}

static gint add_prop(LfScene *self, LfMesh *mesh, const LfTransform *engine, gboolean collide,
                     GError **error);
static void set_prop_translation(LfScene *self, gint prop, const gfloat *position);

static void
lf_scene_dispose(GObject *object)
{
	LfScene *self;

	self = LF_SCENE(object);
	g_clear_object(&self->billboards);
	g_clear_object(&self->models);
	g_clear_object(&self->collision);
	if (self->object_models != NULL)
		g_hash_table_remove_all(self->object_models);
	if (self->model_collision != NULL)
		g_hash_table_remove_all(self->model_collision);
	if (self->prop_batches != NULL)
		g_hash_table_remove_all(self->prop_batches);
	if (self->objects_by_id != NULL)
		g_hash_table_remove_all(self->objects_by_id);
	if (self->objects != NULL)
		g_ptr_array_set_size(self->objects, 0);
	g_clear_object(&self->hooks);
	g_clear_object(&self->assets);

	G_OBJECT_CLASS(lf_scene_parent_class)->dispose(object);
}

static void
lf_scene_finalize(GObject *object)
{
	LfScene *self;

	self = LF_SCENE(object);
	g_array_unref(self->flats);
	g_array_unref(self->animated);
	g_array_unref(self->markers);
	g_array_unref(self->spawns);
	g_array_unref(self->lights);
	g_array_unref(self->materials);
	g_hash_table_unref(self->first_frame);
	g_hash_table_unref(self->objects_by_id);
	g_hash_table_unref(self->object_models);
	g_hash_table_unref(self->model_collision);
	g_ptr_array_unref(self->objects);
	g_array_unref(self->props);
	g_hash_table_unref(self->prop_batches);
	g_array_unref(self->placements);
	g_array_unref(self->spinners);
	g_array_unref(self->winter_fx);
	g_array_unref(self->winter_props);
	g_array_unref(self->crop_fields);
	g_array_unref(self->seasonal);
	lf_particle_fx_set_free(self->fx);

	G_OBJECT_CLASS(lf_scene_parent_class)->finalize(object);
}

static void
lf_scene_class_init(LfSceneClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_scene_dispose;
	object_class->finalize = lf_scene_finalize;
}

static void
lf_scene_init(LfScene *self)
{
	self->billboards = lrg_billboard_batch_new();
	self->placements = g_array_new(FALSE, FALSE, sizeof(Placement));
	self->flats = g_array_new(FALSE, FALSE, sizeof(Flat));
	self->animated = g_array_new(FALSE, FALSE, sizeof(guint));
	self->markers = g_array_new(FALSE, FALSE, sizeof(Marker));
	self->spawns = g_array_new(FALSE, FALSE, sizeof(LfSceneSpawn));
	self->lights = g_array_new(FALSE, FALSE, sizeof(LfSceneLight));
	self->materials = g_array_new(FALSE, FALSE, sizeof(FlatMaterial));
	self->first_frame = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->large_left = FLAT_LARGE_BUDGET;
	self->uploaded = FALSE;
	self->collision = lf_collision_geometry_new();
	self->objects = g_ptr_array_new_with_free_func(g_object_unref);
	/* keys are owned copies of the load ids; values are borrowed from
	 * the objects array, which holds the references */
	self->objects_by_id = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->object_models = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                            g_object_unref);
	self->model_collision = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                              g_object_unref);
	self->props = g_array_new(FALSE, TRUE, sizeof(ModelProp));
	g_array_set_clear_func(self->props, model_prop_clear);
	self->prop_batches = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                           g_object_unref);
	self->spinners = g_array_new(FALSE, TRUE, sizeof(Spinner));
	g_array_set_clear_func(self->spinners, spinner_clear);
	self->hour = 12;
	self->season = LF_WORLD_SEASON_SUMMER;
	self->rmb_climate = -1;
	self->winter_fx = g_array_new(FALSE, FALSE, sizeof(guint));
	self->winter_props = g_array_new(FALSE, FALSE, sizeof(guint));
	self->crop_fields = g_array_new(FALSE, FALSE, sizeof(CropField));
	self->seasonal = g_array_new(FALSE, FALSE, sizeof(SeasonalLook));
}

LfScene *
lf_scene_new(
	LfAssets  *assets,
	LfHookBus *hooks
){
	LfScene *self;

	g_return_val_if_fail(LF_IS_ASSETS(assets), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfScene *)g_object_new(LF_TYPE_SCENE, NULL);
	self->assets = (LfAssets *)g_object_ref(assets);
	self->hooks = hooks != NULL ? (LfHookBus *)g_object_ref(hooks) : NULL;
	self->models = lf_model_batch_new(assets);
	return self;
}

LfAssets *
lf_scene_get_assets(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), NULL);
	return self->assets;
}

LfModelBatch *
lf_scene_get_models(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), NULL);
	return self->models;
}

/*
 * materials_for:
 * Registers consecutive material ids for every frame of a texture
 * record (once) and returns the id of frame 0.
 */
static guint
materials_for(
	LfScene *self,
	guint    archive,
	guint    record,
	guint    frames
){
	guint key;
	gpointer stored;
	guint first;
	guint f;

	key = (archive << 8) | (record & 0xff);
	stored = g_hash_table_lookup(self->first_frame, GUINT_TO_POINTER(key));
	if (stored != NULL)
		return GPOINTER_TO_UINT(stored) - 1;

	first = self->materials->len;
	for (f = 0; f < frames; f++) {
		FlatMaterial m;

		m.archive = archive;
		m.record = record;
		m.frame = f;
		m.ready = FALSE;
		m.sized = FALSE;
		m.large = FALSE;
		m.bound = FALSE;
		g_array_append_val(self->materials, m);
	}
	g_hash_table_insert(self->first_frame, GUINT_TO_POINTER(key), GUINT_TO_POINTER(first + 1));
	return first;
}

static void upload_flat_textures(LfScene *self);
static void refresh_model_batches(LfScene *self);
static void bind_flat_materials(LfScene *self);

/* lists flat @index among the animated ones, once */
static void
note_animated(
	LfScene *self,
	guint    index
){
	guint i;

	for (i = self->animated->len; i > 0; i--)
		if (g_array_index(self->animated, guint, i - 1) == index)
			return;
	g_array_append_val(self->animated, index);
}
static LfModelBatch *object_model_batch(LfScene *self, guint32 model_id);
static void add_seasonal_crop(LfScene *self, guint index, guint record);

static gboolean
add_flat(
	LfScene       *self,
	guint          archive,
	guint          record,
	const gfloat  *position,
	gboolean       centered,
	gfloat         scale,
	GError       **error
){
	LfMesh *replacement;
	Flat flat;
	gfloat width;
	gfloat height;
	GrlVector3 pos;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	flat.position[0] = position[0];
	flat.position[1] = position[1];
	flat.position[2] = position[2];

	/* the spawn hook may move, retexture or veto the flat */
	if (self->hooks != NULL &&
	    lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_SPAWN_FLAT) > 0) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_SPAWN_FLAT);
		lf_hook_event_set_int(event, "archive", archive);
		lf_hook_event_set_int(event, "record", record);
		lf_hook_event_set_double(event, "x", position[0]);
		lf_hook_event_set_double(event, "y", position[1]);
		lf_hook_event_set_double(event, "z", position[2]);
		lf_hook_bus_emit(self->hooks, event);

		if (lf_hook_event_get_boolean(event, "skip", FALSE))
			return TRUE;
		archive = (guint)lf_hook_event_get_int(event, "archive", archive);
		record = (guint)lf_hook_event_get_int(event, "record", record);
		flat.position[0] = (gfloat)lf_hook_event_get_double(event, "x", position[0]);
		flat.position[1] = (gfloat)lf_hook_event_get_double(event, "y", position[1]);
		flat.position[2] = (gfloat)lf_hook_event_get_double(event, "z", position[2]);
	}

	/* a custom archive's flat whose image no pack provides is skipped
	 * (lf_assets reports it once); the rest of the build goes on */
	if (lf_assets_is_custom_archive(self->assets, archive) &&
	    lf_assets_get_flat_frame_count(self->assets, archive, record) == 0)
		return TRUE;
	if (!lf_assets_get_billboard_size(self->assets, archive, record, &width, &height, error))
		return FALSE;
	/* a placement's own scale (World of Daggerfall's prefabs) */
	width *= scale;
	height *= scale;

	/* the batch pivots at the base; lift centred placements down */
	if (centered)
		flat.position[1] -= height / 2.0f;

	flat.archive = archive;
	flat.record = record;
	flat.shown_archive = archive;
	flat.shown_record = record;
	flat.scale = scale;
	flat.centered = centered;
	flat.seasonal = -1;
	flat.scenery = FALSE;
	flat.drawn_frame = 0;
	flat.frames = MAX(lf_assets_get_flat_frame_count(self->assets, archive, record), 1u);
	flat.frame = 0;
	flat.visible = TRUE;
	flat.width = width;
	flat.height = height;
	flat.first_material = materials_for(self, archive, record, flat.frames);
	self->content_serial++;

	pos.x = flat.position[0];
	pos.y = flat.position[1];
	pos.z = flat.position[2];
	flat.billboard = lrg_billboard_batch_add(self->billboards, flat.first_material,
	                                         &pos, width, height);

	/* a mod's 3D model in the billboard's place, standing on its base
	 * (docs/mods/models.org); the flat stays a flat for everything
	 * else (records, visibility, position), its billboard hidden */
	flat.prop = -1;
	replacement = lf_assets_get_flat_model(self->assets, archive, record);
	if (replacement != NULL) {
		LfTransform engine;

		lf_transform_identity(&engine);
		engine.m[12] = flat.position[0];
		engine.m[13] = flat.position[1];
		engine.m[14] = flat.position[2];
		flat.prop = add_prop(self, replacement, &engine, TRUE, NULL);
		if (flat.prop >= 0)
			lrg_billboard_batch_set_visible(self->billboards, flat.billboard, FALSE);
	}
	g_array_append_val(self->flats, flat);
	/* (a new flat's index is past every listed one) */
	if (flat.frames > 1) {
		guint index = self->flats->len - 1;

		g_array_append_val(self->animated, index);
	}

	/* crops-parity: DET's seasonal crops grow through the year */
	if (archive == SEASONAL_CROP_ARCHIVE)
		add_seasonal_crop(self, self->flats->len - 1, record);

	/* flats spawned while the game runs share this tick's upload budget */
	if (self->uploaded) {
		upload_flat_textures(self);
		bind_flat_materials(self);
	}
	return TRUE;
}

gboolean
lf_scene_add_flat(
	LfScene       *self,
	guint          archive,
	guint          record,
	const gfloat  *position,
	GError       **error
){
	return add_flat(self, archive, record, position, FALSE, 1.0f, error);
}

gboolean
lf_scene_add_flat_centered(
	LfScene       *self,
	guint          archive,
	guint          record,
	const gfloat  *position,
	GError       **error
){
	return add_flat(self, archive, record, position, TRUE, 1.0f, error);
}

gboolean
lf_scene_add_flat_scaled(
	LfScene       *self,
	guint          archive,
	guint          record,
	const gfloat  *position,
	gfloat         scale,
	GError       **error
){
	g_return_val_if_fail(scale > 0.0f, FALSE);
	return add_flat(self, archive, record, position, FALSE, scale, error);
}

guint
lf_scene_get_flat_count(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), 0);
	return self->flats->len;
}

gboolean
lf_scene_get_flat(
	LfScene *self,
	guint    index,
	guint   *archive,
	guint   *record,
	gfloat  *position
){
	Flat *flat;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);

	if (index >= self->flats->len)
		return FALSE;
	flat = &g_array_index(self->flats, Flat, index);
	if (archive != NULL)
		*archive = flat->archive;
	if (record != NULL)
		*record = flat->record;
	if (position != NULL) {
		position[0] = flat->position[0];
		position[1] = flat->position[1];
		position[2] = flat->position[2];
	}
	return TRUE;
}

/* the frame a flat shows and its frame count (lf_scene_update steps it) */
gboolean
lf_scene_get_flat_frame(
	LfScene *self,
	guint    index,
	guint   *frame,
	guint   *frames
){
	Flat *flat;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);

	if (index >= self->flats->len)
		return FALSE;
	flat = &g_array_index(self->flats, Flat, index);
	if (frame != NULL)
		*frame = flat->frame;
	if (frames != NULL)
		*frames = flat->frames;
	return TRUE;
}

void
lf_scene_set_flat_position(
	LfScene      *self,
	guint         index,
	const gfloat *position
){
	Flat *flat;
	GrlVector3 pos;

	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(position != NULL);
	g_return_if_fail(index < self->flats->len);

	flat = &g_array_index(self->flats, Flat, index);
	flat->position[0] = position[0];
	flat->position[1] = position[1];
	flat->position[2] = position[2];
	self->content_serial++;
	pos.x = position[0];
	pos.y = position[1];
	pos.z = position[2];
	lrg_billboard_batch_set_position(self->billboards, flat->billboard, &pos);
	if (flat->prop >= 0)
		set_prop_translation(self, flat->prop, position);
}

/* documented in lf-scene-private.h */
void
lf_scene_set_flat_sway(
	LfScene *self,
	guint    index,
	gfloat   weight
){
	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(index < self->flats->len);

	lrg_billboard_batch_set_sway(self->billboards, g_array_index(self->flats, Flat, index).billboard,
	                             weight);
}

/* documented in lf-scene-private.h */
void
lf_scene_set_flat_tint(
	LfScene      *self,
	guint         index,
	const guint8 *rgba
){
	GrlColor tint;

	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(index < self->flats->len);

	if (rgba == NULL) {
		lrg_billboard_batch_set_tint(self->billboards,
		                             g_array_index(self->flats, Flat, index).billboard, NULL);
		return;
	}
	tint.r = rgba[0];
	tint.g = rgba[1];
	tint.b = rgba[2];
	tint.a = rgba[3];
	lrg_billboard_batch_set_tint(self->billboards, g_array_index(self->flats, Flat, index).billboard,
	                             &tint);
}

/* documented in lf-scene-private.h */
void
lf_scene_set_wind(
	LfScene *self,
	gfloat   direction_x,
	gfloat   direction_z,
	gfloat   lean,
	gfloat   gust,
	gfloat   frequency,
	gdouble  time
){
	g_return_if_fail(LF_IS_SCENE(self));

	lrg_billboard_batch_set_wind(self->billboards, direction_x, direction_z, lean, gust, frequency);
	lrg_billboard_batch_set_wind_time(self->billboards, time);
}

/* crops-parity: the flat is drawn with another texture than its own */
static gboolean
flat_looks_other(const Flat *flat)
{
	return flat->shown_archive != flat->archive || flat->shown_record != flat->record;
}

void
lf_scene_set_flat_visible(
	LfScene  *self,
	guint     index,
	gboolean  visible
){
	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(index < self->flats->len);

	g_array_index(self->flats, Flat, index).visible = visible ? TRUE : FALSE;
	self->content_serial++;
	if (g_array_index(self->flats, Flat, index).prop >= 0 &&
	    !flat_looks_other(&g_array_index(self->flats, Flat, index))) {
		/* a replaced flat shows and hides its model, never the billboard */
		g_array_index(self->props, ModelProp,
		              g_array_index(self->flats, Flat, index).prop).visible = visible ? TRUE : FALSE;
		return;
	}
	lrg_billboard_batch_set_visible(self->billboards,
	                                g_array_index(self->flats, Flat, index).billboard,
	                                visible);
}

gboolean
lf_scene_get_flat_visible(
	LfScene *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);
	g_return_val_if_fail(index < self->flats->len, FALSE);

	return g_array_index(self->flats, Flat, index).visible;
}

void
lf_scene_add_marker(
	LfScene       *self,
	LfSceneMarker  kind,
	const gfloat  *position
){
	Marker m;

	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(position != NULL);

	m.kind = kind;
	m.position[0] = position[0];
	m.position[1] = position[1];
	m.position[2] = position[2];
	g_array_append_val(self->markers, m);
}

guint
lf_scene_get_marker_count(
	LfScene       *self,
	LfSceneMarker  kind
){
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_SCENE(self), 0);

	count = 0;
	for (i = 0; i < self->markers->len; i++) {
		if (g_array_index(self->markers, Marker, i).kind == kind)
			count++;
	}
	return count;
}

gboolean
lf_scene_get_marker(
	LfScene       *self,
	LfSceneMarker  kind,
	guint          index,
	gfloat        *position
){
	guint seen;
	guint i;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	seen = 0;
	for (i = 0; i < self->markers->len; i++) {
		Marker *m;

		m = &g_array_index(self->markers, Marker, i);
		if (m->kind != kind)
			continue;
		if (seen++ == index) {
			position[0] = m->position[0];
			position[1] = m->position[1];
			position[2] = m->position[2];
			return TRUE;
		}
	}
	return FALSE;
}

/*
 * lf_scene_add_spawn:
 * Spawn records are kept in build order; the entity manager and the loot
 * system walk them on every space change (M3 contract, U3.0).
 */
void
lf_scene_add_spawn(
	LfScene            *self,
	const LfSceneSpawn *spawn
){
	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(spawn != NULL);

	g_array_append_val(self->spawns, *spawn);
}

guint
lf_scene_get_spawn_count(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), 0);

	return self->spawns->len;
}

const LfSceneSpawn *
lf_scene_get_spawn(
	LfScene *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_SCENE(self), NULL);

	if (index >= self->spawns->len)
		return NULL;
	return &g_array_index(self->spawns, LfSceneSpawn, index);
}

gboolean
lf_scene_set_spawn_enemy(
	LfScene *self,
	guint    index,
	gint     mobile_id
){
	LfSceneSpawn *spawn;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);

	if (index >= self->spawns->len || mobile_id < 0 || mobile_id > 0xff)
		return FALSE;
	spawn = &g_array_index(self->spawns, LfSceneSpawn, index);
	if (spawn->kind != LF_SPAWN_KIND_FIXED_ENEMY && spawn->kind != LF_SPAWN_KIND_RANDOM_ENEMY)
		return FALSE;
	spawn->kind = LF_SPAWN_KIND_FIXED_ENEMY;
	spawn->faction_or_mobile_id = (guint16)mobile_id;
	spawn->flags = 0;
	return TRUE;
}

/*
 * lf_scene_add_light:
 * Light records are kept in build order (M4 contract); #LfLighting
 * reads them when the space becomes active.
 */
void
lf_scene_add_light(
	LfScene            *self,
	const LfSceneLight *light
){
	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(light != NULL);

	g_array_append_val(self->lights, *light);
}

guint
lf_scene_get_light_count(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), 0);

	return self->lights->len;
}

const LfSceneLight *
lf_scene_get_light(
	LfScene *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_SCENE(self), NULL);

	if (index >= self->lights->len)
		return NULL;
	return &g_array_index(self->lights, LfSceneLight, index);
}

gboolean
lf_scene_get_start(
	LfScene *self,
	gfloat  *position
){
	gfloat min[3];
	gfloat max[3];
	gfloat mid_x;
	gfloat mid_z;
	gfloat best;
	gboolean found;
	guint i;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	lf_scene_get_bounds(self, min, max);
	mid_x = (min[0] + max[0]) * 0.5f;
	mid_z = (min[2] + max[2]) * 0.5f;

	found = FALSE;
	best = 0.0f;
	for (i = 0; i < self->markers->len; i++) {
		Marker *m;
		gfloat dx;
		gfloat dz;
		gfloat d;

		m = &g_array_index(self->markers, Marker, i);
		if (m->kind != LF_SCENE_MARKER_START)
			continue;
		dx = m->position[0] - mid_x;
		dz = m->position[2] - mid_z;
		d = dx * dx + dz * dz;
		if (!found || d < best) {
			best = d;
			found = TRUE;
			position[0] = m->position[0];
			position[1] = m->position[1];
			position[2] = m->position[2];
		}
	}
	return found;
}

void
lf_scene_get_bounds(
	LfScene *self,
	gfloat  *min,
	gfloat  *max
){
	LrgStaticBatch *batch;
	gboolean any;
	guint axis;
	guint i;

	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(min != NULL && max != NULL);

	any = FALSE;
	for (axis = 0; axis < 3; axis++) {
		min[axis] = 0.0f;
		max[axis] = 0.0f;
	}

	batch = (LrgStaticBatch *)lf_model_batch_get_static_batch(self->models);
	for (i = 0; i < lrg_static_batch_get_chunk_count(batch); i++) {
		gfloat cmin[3];
		gfloat cmax[3];

		lrg_static_batch_get_chunk_bounds(batch, i, &cmin[0], &cmin[1], &cmin[2],
		                                  &cmax[0], &cmax[1], &cmax[2]);
		for (axis = 0; axis < 3; axis++) {
			if (!any || cmin[axis] < min[axis])
				min[axis] = cmin[axis];
			if (!any || cmax[axis] > max[axis])
				max[axis] = cmax[axis];
		}
		any = TRUE;
	}

	for (i = 0; i < self->flats->len; i++) {
		Flat *flat;

		flat = &g_array_index(self->flats, Flat, i);
		for (axis = 0; axis < 3; axis++) {
			if (!any || flat->position[axis] < min[axis])
				min[axis] = flat->position[axis];
			if (!any || flat->position[axis] > max[axis])
				max[axis] = flat->position[axis];
		}
		any = TRUE;
	}

	/* scene objects: their models left the static batch, so they count here */
	for (i = 0; i < self->objects->len; i++) {
		gfloat omin[3];
		gfloat omax[3];

		lf_scene_object_get_world_bounds((LfSceneObject *)g_ptr_array_index(self->objects, i),
		                                 omin, omax);
		for (axis = 0; axis < 3; axis++) {
			if (!any || omin[axis] < min[axis])
				min[axis] = omin[axis];
			if (!any || omax[axis] > max[axis])
				max[axis] = omax[axis];
		}
		any = TRUE;
	}
}

/* grows the box [min, max] (empty while !*any) by [bmin, bmax] */
static void
grow_box(
	gboolean     *any,
	gfloat       *min,
	gfloat       *max,
	const gfloat *bmin,
	const gfloat *bmax
){
	guint axis;

	for (axis = 0; axis < 3; axis++) {
		if (!*any || bmin[axis] < min[axis])
			min[axis] = bmin[axis];
		if (!*any || bmax[axis] > max[axis])
			max[axis] = bmax[axis];
	}
	*any = TRUE;
}

/*
 * lf_scene_get_draw_bounds:
 * The static part (model chunks, flat quads) is cached until the
 * content serial moves; objects can turn or slide (doors, platforms),
 * so their current boxes are added on every call.
 */
gboolean
lf_scene_get_draw_bounds(
	LfScene *self,
	gfloat  *min,
	gfloat  *max
){
	gboolean any;
	guint i;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);
	g_return_val_if_fail(min != NULL && max != NULL, FALSE);

	if (self->bounds_serial != self->content_serial + 1) {
		LrgStaticBatch *batch;
		gboolean sany;

		sany = FALSE;
		batch = (LrgStaticBatch *)lf_model_batch_get_static_batch(self->models);
		for (i = 0; i < lrg_static_batch_get_chunk_count(batch); i++) {
			gfloat cmin[3];
			gfloat cmax[3];

			lrg_static_batch_get_chunk_bounds(batch, i, &cmin[0], &cmin[1], &cmin[2],
			                                  &cmax[0], &cmax[1], &cmax[2]);
			grow_box(&sany, self->static_min, self->static_max, cmin, cmax);
		}
		for (i = 0; i < self->flats->len; i++) {
			const Flat *flat;
			gfloat fmin[3];
			gfloat fmax[3];
			gfloat half;

			flat = &g_array_index(self->flats, Flat, i);
			if (!flat->visible)
				continue;
			half = flat->width * 0.5f;
			fmin[0] = flat->position[0] - half;
			fmin[1] = flat->position[1];
			fmin[2] = flat->position[2] - half;
			fmax[0] = flat->position[0] + half;
			fmax[1] = flat->position[1] + flat->height;
			fmax[2] = flat->position[2] + half;
			grow_box(&sany, self->static_min, self->static_max, fmin, fmax);
		}
		self->static_any = sany;
		self->bounds_serial = self->content_serial + 1;
	}

	any = FALSE;
	if (self->static_any)
		grow_box(&any, min, max, self->static_min, self->static_max);
	for (i = 0; i < self->objects->len; i++) {
		gfloat omin[3];
		gfloat omax[3];

		lf_scene_object_get_world_bounds((LfSceneObject *)g_ptr_array_index(self->objects, i),
		                                 omin, omax);
		grow_box(&any, min, max, omin, omax);
	}
	if (!any) {
		memset(min, 0, 3 * sizeof(gfloat));
		memset(max, 0, 3 * sizeof(gfloat));
	}
	return any;
}

/* documented in lf-scene-private.h */
guint
lf_scene_get_content_serial(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), 0);
	return self->content_serial;
}

void
lf_scene_update(
	LfScene *self,
	gfloat   delta
){
	guint steps;
	guint i;

	g_return_if_fail(LF_IS_SCENE(self));

	/* pack gaps: the particles step when the scene is drawn (they need
	 * the eye to cull); the time gathers until then, a second at most */
	if (self->fx != NULL && isfinite(delta) && delta > 0.0f)
		self->fx_pending = MIN(self->fx_pending + delta, 1.0f);

	/* pack-finish: the spinners turn while their clock allows */
	for (i = 0; isfinite(delta) && delta > 0.0f && i < self->spinners->len; i++) {
		Spinner *sp;

		sp = &g_array_index(self->spinners, Spinner, i);
		if (lf_mesh_spinner_turns_at(sp->spinner, self->hour))
			sp->turned += delta;
	}

	/* gaps G8: the moving glTF props keep their own clocks */
	for (i = 0; i < self->props->len; i++) {
		ModelProp *prop;

		prop = &g_array_index(self->props, ModelProp, i);
		if (lf_mesh_get_rig(prop->mesh) != NULL)
			prop->clock += delta;
	}

	/* advance in whole frames; every animated flat steps together.
	 * The logical frame moves even when its texture is not uploaded
	 * yet (lf_scene_get_flat_frame() reports it).  The billboard keeps
	 * the latest uploaded frame until the new one is ready. */
	self->anim_time += delta;
	steps = (guint)(self->anim_time * LF_SCENE_FLAT_FPS);
	if (steps > 0) {
		self->anim_time -= (gfloat)steps / LF_SCENE_FLAT_FPS;
		for (i = 0; i < self->animated->len; i++) {
			Flat *flat;

			flat = &g_array_index(self->flats, Flat, g_array_index(self->animated, guint, i));
			if (flat->frames < 2)
				continue;
			flat->frame = (flat->frame + steps) % flat->frames;
		}
	}

	/* headless scenes never upload, so they do not ask the GPU for
	 * textures they will not draw.  The material index still tracks
	 * the logical frame (bind, below). */
	if (self->uploaded) {
		self->large_left = FLAT_LARGE_BUDGET;
		upload_flat_textures(self);
		refresh_model_batches(self);
	}
	bind_flat_materials(self);
}

/*
 * classify_flat_material:
 * A bundle texture whose header is at least 512x512 is large.  Loose
 * files and the game's own art are not: they upload with the scene.
 */
static void
classify_flat_material(
	LfScene      *self,
	FlatMaterial *fm
){
	guint w;
	guint h;

	if (fm->sized)
		return;
	fm->sized = TRUE;
	fm->large = FALSE;
	w = 0;
	h = 0;
	if (!lf_dfu_texture_size(lf_assets_get_vfs(self->assets), fm->archive, fm->record, fm->frame,
	                         LF_DFU_TEXTURE_MAP_ALBEDO, &w, &h))
		return;
	if ((guint64)w * (guint64)h >= FLAT_EAGER_TEXELS)
		fm->large = TRUE;
}

/* one material.  Failure is remembered so the warning is not repeated. */
static void
upload_one_material(
	LfScene *self,
	guint    index
){
	FlatMaterial *fm;
	GrlTexture *texture;
	g_autoptr(GError) tex_error = NULL;

	fm = &g_array_index(self->materials, FlatMaterial, index);
	if (fm->ready)
		return;
	texture = lf_assets_get_texture(self->assets, fm->archive, fm->record, fm->frame, TRUE,
	                                &tex_error);
	/* a replacement still decoding is not a failure and not ready: the
	 * billboard shows the classic frame until the replacement is set */
	if (lf_assets_texture_is_pending(self->assets, fm->archive, fm->record, fm->frame, TRUE)) {
		if (texture != NULL && !fm->bound) {
			lrg_billboard_batch_set_material_texture(self->billboards, index, texture);
			fm->bound = TRUE;
		}
		return;
	}
	fm->ready = TRUE;
	if (texture == NULL) {
		g_warning("scene: flat TEXTURE.%03u %u-%u: %s", fm->archive, fm->record, fm->frame,
		          tex_error != NULL ? tex_error->message : "no texture");
		return;
	}
	lrg_billboard_batch_set_material_texture(self->billboards, index, texture);
	fm->bound = TRUE;
}

/*
 * upload_flat_textures:
 * Every small frame, then up to FLAT_LARGE_BUDGET new large frames: the
 * one each flat is on, then each flat's next frame.  A large frame that
 * is already streaming does not spend the budget again; the poll is what
 * binds the replacement when it arrives.  large_left is this tick's
 * budget; callers that run in a loop share it.
 */
static gboolean
large_frame_started(
	LfScene            *self,
	const FlatMaterial *fm
){
	if (fm->bound)
		return TRUE;
	return lf_assets_texture_is_pending(self->assets, fm->archive, fm->record, fm->frame, TRUE);
}
static void
upload_flat_textures(LfScene *self)
{
	guint m;
	guint i;

	self->flats_uploading = TRUE;
	for (m = 0; m < self->materials->len; m++) {
		FlatMaterial *fm;

		fm = &g_array_index(self->materials, FlatMaterial, m);
		if (fm->ready)
			continue;
		classify_flat_material(self, fm);
		if (!fm->large)
			upload_one_material(self, m);
	}

	for (i = 0; i < self->flats->len; i++) {
		Flat *flat;
		FlatMaterial *fm;
		guint index;

		flat = &g_array_index(self->flats, Flat, i);
		index = flat->first_material + flat->frame;
		if (index >= self->materials->len)
			continue;
		fm = &g_array_index(self->materials, FlatMaterial, index);
		if (!fm->large || fm->ready)
			continue;
		if (!large_frame_started(self, fm)) {
			if (self->large_left == 0)
				continue;
			self->large_left--;
		}
		upload_one_material(self, index);
	}

	for (i = 0; i < self->flats->len; i++) {
		Flat *flat;
		FlatMaterial *fm;
		guint next;
		guint index;

		flat = &g_array_index(self->flats, Flat, i);
		if (flat->frames < 2)
			continue;
		next = (flat->frame + 1u) % flat->frames;
		index = flat->first_material + next;
		if (index >= self->materials->len)
			continue;
		fm = &g_array_index(self->materials, FlatMaterial, index);
		if (!fm->large || fm->ready)
			continue;
		if (!large_frame_started(self, fm)) {
			if (self->large_left == 0)
				continue;
			self->large_left--;
		}
		upload_one_material(self, index);
	}
}

/* the billboard shows the latest uploaded frame at or before the logical one */
static guint
shown_flat_frame(
	LfScene     *self,
	const Flat  *flat
){
	guint back;

	/* a scene that never uploads (headless) has no frame ready: the
	 * logical frame, without looking through every frame of every flat
	 * each tick (seven of ten samples of a brain run's exterior ticks) */
	if (!self->flats_uploading)
		return flat->frame;
	for (back = 0; back < flat->frames; back++) {
		guint cand;
		FlatMaterial *fm;

		cand = (flat->frame + flat->frames - back) % flat->frames;
		if (flat->first_material + cand >= self->materials->len)
			continue;
		fm = &g_array_index(self->materials, FlatMaterial, flat->first_material + cand);
		if (fm->ready || fm->bound)
			return cand;
	}
	/* nothing uploaded yet: the material index still tracks the logical
	 * frame, which is what animation did before any texture existed */
	return flat->frame;
}

static void
bind_flat_materials(LfScene *self)
{
	guint i;

	/* only the animated flats: a flat of one frame shows it from its
	 * creation on (in a city's exterior the loop over every flat was
	 * eight of fifteen samples of a headless tick) */
	for (i = 0; i < self->animated->len; i++) {
		Flat *flat;
		guint shown;

		flat = &g_array_index(self->flats, Flat, g_array_index(self->animated, guint, i));
		if (flat->frames == 0)
			continue;
		shown = shown_flat_frame(self, flat);
		if (shown == flat->drawn_frame)
			continue;
		flat->drawn_frame = shown;
		lrg_billboard_batch_set_material(self->billboards, flat->billboard,
		                                 flat->first_material + shown);
	}
}

/* replacements that finished after the static batch copied its handles */
static void
refresh_model_batches(LfScene *self)
{
	GHashTableIter iter;
	gpointer value;

	lf_model_batch_refresh_textures(self->models);
	g_hash_table_iter_init(&iter, self->object_models);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		lf_model_batch_refresh_textures((LfModelBatch *)value);
	g_hash_table_iter_init(&iter, self->prop_batches);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		lf_model_batch_refresh_textures((LfModelBatch *)value);
}

/*
 * upload_object_model:
 * Uploads one object model batch unless it already is; failures are
 * warnings (the object stays undrawn), never scene upload errors.
 */
static void
upload_object_model(
	guint32       model_id,
	LfModelBatch *batch
){
	g_autoptr(GError) error = NULL;

	if (lrg_static_batch_is_uploaded((LrgStaticBatch *)lf_model_batch_get_static_batch(batch)))
		return;
	if (!lf_model_batch_upload(batch, &error))
		g_warning("scene: object model %u: %s", model_id, error->message);
}

gboolean
lf_scene_upload(
	LfScene  *self,
	GError  **error
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);

	/* the first upload spends this tick's large-frame budget; a later
	 * call does not grant another, so a repeat does not decode the
	 * rest of a bundle's frames before the first drawn tick */
	if (!self->uploaded)
		self->large_left = FLAT_LARGE_BUDGET;
	upload_flat_textures(self);
	bind_flat_materials(self);
	if (self->uploaded)
		return TRUE;
	if (!lf_model_batch_upload(self->models, error))
		return FALSE;

	/* object models are built here, not when objects are added, so
	 * headless scenes (and hand-made objects in tests) never load them */
	for (i = 0; i < self->objects->len; i++) {
		guint32 model_id;

		model_id = lf_scene_object_get_model_id((LfSceneObject *)g_ptr_array_index(self->objects, i));
		if (model_id != 0)
			object_model_batch(self, model_id);
	}
	g_hash_table_iter_init(&iter, self->object_models);
	while (g_hash_table_iter_next(&iter, &key, &value))
		upload_object_model(GPOINTER_TO_UINT(key), (LfModelBatch *)value);
	g_hash_table_iter_init(&iter, self->prop_batches);
	while (g_hash_table_iter_next(&iter, &key, &value))
		upload_object_model(0, (LfModelBatch *)value);

	self->uploaded = TRUE;
	return TRUE;
}

/*
 * draw_objects:
 * One draw of the object's model batch under its current transform
 * (column-major, as rlgl expects), nested in whatever matrix the caller
 * pushed (the overworld translates every pixel scene).
 */
static void
draw_props(LfScene *self)
{
	guint i;

	for (i = 0; i < self->props->len; i++) {
		const ModelProp *prop;
		LfModelBatch *batch;
		LfMeshRig *rig;

		prop = &g_array_index(self->props, ModelProp, i);
		if (!prop->visible)
			continue;
		batch = (LfModelBatch *)g_hash_table_lookup(self->prop_batches, prop->mesh);
		if (batch == NULL ||
		    !lrg_static_batch_is_uploaded((LrgStaticBatch *)lf_model_batch_get_static_batch(batch)))
			continue;
		grl_rlgl_push_matrix();
		grl_rlgl_mult_matrixf(prop->transform.m);
		rig = lf_mesh_get_rig(prop->mesh);
		if (rig != NULL) {
			/* gaps G8: a moving glTF is drawn posed by its own clock */
			lf_mesh_rig_draw(rig, self->assets, prop->clock);
		} else {
			lf_model_batch_draw(batch, LRG_STATIC_BATCH_ALL_LAYERS);
		}
		grl_rlgl_pop_matrix();
	}
}

/* the uploaded batch drawing @mesh as a prop, or NULL */
static LfModelBatch *
uploaded_prop_batch(
	LfScene *self,
	LfMesh  *mesh
){
	LfModelBatch *batch;

	batch = (LfModelBatch *)g_hash_table_lookup(self->prop_batches, mesh);
	if (batch == NULL ||
	    !lrg_static_batch_is_uploaded((LrgStaticBatch *)lf_model_batch_get_static_batch(batch)))
		return NULL;
	return batch;
}

/*
 * rotate_about:
 * Rodrigues' rotation about @axis through @pivot, column-major, into
 * @turn.  Positive @angle is right-handed about @axis.
 */
static void
rotate_about(
	LfTransform  *turn,
	const gfloat *axis,
	const gfloat *pivot,
	gdouble       angle
){
	gfloat c;
	gfloat n;
	gfloat t;
	gfloat x;
	gfloat y;
	gfloat z;
	guint k;

	c = (gfloat)cos(angle);
	n = (gfloat)sin(angle);
	t = 1.0f - c;
	x = axis[0];
	y = axis[1];
	z = axis[2];
	lf_transform_identity(turn);
	turn->m[0] = t * x * x + c;
	turn->m[1] = t * x * y + n * z;
	turn->m[2] = t * x * z - n * y;
	turn->m[4] = t * x * y - n * z;
	turn->m[5] = t * y * y + c;
	turn->m[6] = t * y * z + n * x;
	turn->m[8] = t * x * z + n * y;
	turn->m[9] = t * y * z - n * x;
	turn->m[10] = t * z * z + c;
	/* about the pivot: p - R p */
	for (k = 0; k < 3; k++)
		turn->m[12 + k] = pivot[k] - (turn->m[k] * pivot[0] + turn->m[4 + k] * pivot[1] +
		                               turn->m[8 + k] * pivot[2]);
}

/*
 * spinner_pose:
 * A local axis: @base x R(axis, pivot) in the owner's model space.
 * A world axis (Transform.Rotate Space.World): R(scene axis, scene
 * pivot) x @base, so the building's yaw does not take the axis with it.
 */
static void
spinner_pose(
	const Spinner *sp,
	LfTransform   *out
){
	const LfMeshSpinner *s;
	LfTransform turn;
	gdouble angle;
	gfloat pivot[3];

	s = sp->spinner;
	angle = fmod(sp->turned * (gdouble)s->rpm / 60.0, 1.0) * 2.0 * G_PI;
	if (s->world_axis) {
		lf_transform_apply(&sp->base, s->pivot, pivot);
		rotate_about(&turn, s->axis, pivot, angle);
		lf_transform_multiply(&turn, &sp->base, out);
	} else {
		rotate_about(&turn, s->axis, s->pivot, angle);
		lf_transform_multiply(&sp->base, &turn, out);
	}
}

/*
 * draw_spinners:
 * pack-finish: every spinner under its turn.  Within
 * LF_SCENE_SPINNER_CULL_DISTANCE of @eye (scene space; NULL in a shadow
 * pass) the pose follows the clock; farther out the part is drawn at
 * the pose it last had, a few pixels that need no new matrix.
 */
static void
draw_spinners(
	LfScene      *self,
	const gfloat *eye
){
	guint i;

	for (i = 0; i < self->spinners->len; i++) {
		Spinner *sp;
		LfModelBatch *batch;

		sp = &g_array_index(self->spinners, Spinner, i);
		batch = uploaded_prop_batch(self, sp->spinner->mesh);
		if (batch == NULL)
			continue;
		if (eye != NULL) {
			gfloat dx;
			gfloat dy;
			gfloat dz;

			dx = sp->centre[0] - eye[0];
			dy = sp->centre[1] - eye[1];
			dz = sp->centre[2] - eye[2];
			if (dx * dx + dy * dy + dz * dz <=
			    LF_SCENE_SPINNER_CULL_DISTANCE * LF_SCENE_SPINNER_CULL_DISTANCE)
				spinner_pose(sp, &sp->pose);
		}
		grl_rlgl_push_matrix();
		grl_rlgl_mult_matrixf(sp->pose.m);
		lf_model_batch_draw(batch, LRG_STATIC_BATCH_ALL_LAYERS);
		grl_rlgl_pop_matrix();
	}
}

static void
draw_objects(LfScene *self)
{
	guint i;

	for (i = 0; i < self->objects->len; i++) {
		LfSceneObject *object;
		LfModelBatch *batch;
		LfTransform transform;
		guint32 model_id;

		object = (LfSceneObject *)g_ptr_array_index(self->objects, i);
		model_id = lf_scene_object_get_model_id(object);
		if (model_id == 0)
			continue;
		batch = (LfModelBatch *)g_hash_table_lookup(self->object_models,
		                                            GUINT_TO_POINTER(model_id));
		if (batch == NULL ||
		    !lrg_static_batch_is_uploaded((LrgStaticBatch *)lf_model_batch_get_static_batch(batch)))
			continue;

		lf_scene_object_get_transform(object, &transform);
		grl_rlgl_push_matrix();
		grl_rlgl_mult_matrixf(transform.m);
		lf_model_batch_draw(batch, LRG_STATIC_BATCH_ALL_LAYERS);
		grl_rlgl_pop_matrix();
	}
}

/*
 * mark_emissive_flats:
 * Burning light flats keep their own colour under any light; flats
 * added since the last draw are checked once (extinguished light flats
 * are lit like any other flat).
 */
static void
mark_emissive_flats(LfScene *self)
{
	for (; self->emissive_checked < self->flats->len; self->emissive_checked++) {
		const Flat *flat;
		LfSceneLight light;

		flat = &g_array_index(self->flats, Flat, self->emissive_checked);
		if (flat->archive == LF_CLIMATE_ARCHIVE_LIGHTS &&
		    lf_lighting_describe_flat(LF_LIGHTING_CONTEXT_DUNGEON, (gint)flat->record, &light))
			lrg_billboard_batch_set_emissive(self->billboards, flat->billboard, TRUE);
	}
}

void
lf_scene_draw(
	LfScene      *self,
	const gfloat *camera_position
){
	GrlVector3 eye;

	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(camera_position != NULL);

	eye.x = camera_position[0];
	eye.y = camera_position[1];
	eye.z = camera_position[2];

	/* M14: a shadow pass draws the static models; gaps G8: the flats and
	 * trees too, upright and facing the light (video.billboard-shadows) */
	if (lf_lighting_is_shadow_pass()) {
		LrgShadowRenderer *renderer;

		lf_model_batch_draw(self->models, LRG_STATIC_BATCH_ALL_LAYERS);
		draw_objects(self);
		draw_props(self);
		draw_spinners(self, NULL);
		renderer = lf_lighting_get_pass_renderer();
		if (renderer != NULL && lf_lighting_get_billboard_shadows()) {
			gint mode;

			/* the sun's and the moon's cascades only: a torch's cube
			 * faces would draw a town pixel's thousands of flats six
			 * times for a few metres of shadow (about a millisecond at
			 * night on ultra); the actors still cast into them */
			mode = 0;
			if (lrg_shadow_renderer_get_pass_state(renderer, &mode, NULL, NULL) && mode == 0)
				lrg_billboard_batch_draw_shadow(self->billboards, renderer, &eye);
		}
		return;
	}
	lrg_billboard_batch_set_receive_shadows(self->billboards, lf_lighting_get_billboard_shadows());

	mark_emissive_flats(self);
	lf_perf_begin(LF_PERF_MODELS);
	lf_model_batch_draw(self->models, LRG_STATIC_BATCH_ALL_LAYERS);
	draw_objects(self);
	draw_props(self);
	draw_spinners(self, camera_position);
	lf_perf_end(LF_PERF_MODELS);
	lf_perf_begin(LF_PERF_FLATS);
	lf_perf_count(LF_PERF_COUNT_FLATS, lrg_billboard_batch_get_count(self->billboards));
	lf_perf_count(LF_PERF_COUNT_FLAT_BATCHES, 1);
	lrg_billboard_batch_draw(self->billboards, &eye);
	lf_perf_end(LF_PERF_FLATS);
}

/* --- M14 (U14.3): the window glass pass (documented in lf-scene-private.h) --- */

gboolean
lf_scene_has_window_materials(LfScene *self)
{
	GHashTableIter iter;
	gpointer value;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);

	if (lf_model_batch_has_windows(self->models))
		return TRUE;
	g_hash_table_iter_init(&iter, self->object_models);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (lf_model_batch_has_windows((LfModelBatch *)value))
			return TRUE;
	g_hash_table_iter_init(&iter, self->prop_batches);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (lf_model_batch_has_windows((LfModelBatch *)value))
			return TRUE;
	return FALSE;
}

void
lf_scene_draw_windows(
	LfScene   *self,
	GrlShader *shader
){
	guint i;

	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(GRL_IS_SHADER(shader));

	lf_model_batch_draw_windows(self->models, shader);
	/* objects and props as draw_objects() and draw_props() place them */
	for (i = 0; i < self->objects->len; i++) {
		LfSceneObject *object;
		LfModelBatch *batch;
		LfTransform transform;
		guint32 model_id;

		object = (LfSceneObject *)g_ptr_array_index(self->objects, i);
		model_id = lf_scene_object_get_model_id(object);
		batch = model_id != 0 ? (LfModelBatch *)g_hash_table_lookup(self->object_models,
		                                                            GUINT_TO_POINTER(model_id)) : NULL;
		if (batch == NULL || !lf_model_batch_has_windows(batch))
			continue;
		lf_scene_object_get_transform(object, &transform);
		grl_rlgl_push_matrix();
		grl_rlgl_mult_matrixf(transform.m);
		lf_model_batch_draw_windows(batch, shader);
		grl_rlgl_pop_matrix();
	}
	for (i = 0; i < self->props->len; i++) {
		const ModelProp *prop;
		LfModelBatch *batch;

		prop = &g_array_index(self->props, ModelProp, i);
		if (!prop->visible)
			continue;
		batch = (LfModelBatch *)g_hash_table_lookup(self->prop_batches, prop->mesh);
		if (batch == NULL || !lf_model_batch_has_windows(batch))
			continue;
		grl_rlgl_push_matrix();
		grl_rlgl_mult_matrixf(prop->transform.m);
		lf_model_batch_draw_windows(batch, shader);
		grl_rlgl_pop_matrix();
	}
}

/* --- M2: collision sink and scene objects (contract U2.0) --- */

LfCollisionGeometry *
lf_scene_get_collision_geometry(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), NULL);

	return self->collision;
}

/*
 * object_model_batch:
 * The draw batch of an object model, created on first use with the
 * static batch's current texture settings.  Returns NULL (after a
 * warning) when the model cannot be loaded.
 */
static LfModelBatch *
object_model_batch(
	LfScene *self,
	guint32  model_id
){
	LfModelBatch *batch;
	g_autoptr(GError) error = NULL;

	batch = (LfModelBatch *)g_hash_table_lookup(self->object_models, GUINT_TO_POINTER(model_id));
	if (batch != NULL)
		return batch;

	batch = lf_model_batch_new(self->assets);
	lf_model_batch_copy_texture_settings(batch, self->models);
	if (!lf_model_batch_add_model(batch, model_id, NULL, 0, &error)) {
		g_warning("scene: object model %u: %s", model_id, error->message);
		g_object_unref(batch);
		return NULL;
	}
	g_hash_table_insert(self->object_models, GUINT_TO_POINTER(model_id), batch);
	return batch;
}

/*
 * lf_scene_add_object:
 * Objects are kept in insertion order and indexed by load id.  The
 * batch that draws an object's model is built at upload time (or right
 * away when the scene already is uploaded).
 */
void
lf_scene_add_object(
	LfScene       *self,
	LfSceneObject *object
){
	guint64 *key;
	guint64 load_id;

	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(LF_IS_SCENE_OBJECT(object));

	load_id = lf_scene_object_get_load_id(object);
	if (g_hash_table_contains(self->objects_by_id, &load_id)) {
		g_warning("scene: duplicate scene object load id %" G_GUINT64_FORMAT " ignored",
		          load_id);
		return;
	}

	key = g_new(guint64, 1);
	*key = load_id;
	self->content_serial++;
	g_ptr_array_add(self->objects, g_object_ref(object));
	g_hash_table_insert(self->objects_by_id, key, object);

	/* after the upload (objects spawned while playing) the model is
	 * built and uploaded right away; before, lf_scene_upload() does it */
	if (self->uploaded && lf_scene_object_get_model_id(object) != 0) {
		LfModelBatch *batch;

		batch = object_model_batch(self, lf_scene_object_get_model_id(object));
		if (batch != NULL)
			upload_object_model(lf_scene_object_get_model_id(object), batch);
	}
}

guint
lf_scene_get_object_count(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), 0);

	return self->objects->len;
}

LfSceneObject *
lf_scene_get_object(
	LfScene *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_SCENE(self), NULL);

	if (index >= self->objects->len)
		return NULL;
	return (LfSceneObject *)g_ptr_array_index(self->objects, index);
}

LfSceneObject *
lf_scene_find_object(
	LfScene *self,
	guint64  load_id
){
	g_return_val_if_fail(LF_IS_SCENE(self), NULL);

	return (LfSceneObject *)g_hash_table_lookup(self->objects_by_id, &load_id);
}

/*
 * lf_scene_find_closest_static_door:
 * Linear scan; scenes hold tens of doors, and this runs on transitions
 * only.
 */
LfSceneObject *
lf_scene_find_closest_static_door(
	LfScene      *self,
	const gfloat *position,
	gint          door_type
){
	LfSceneObject *best;
	gfloat best_d;
	guint i;

	g_return_val_if_fail(LF_IS_SCENE(self), NULL);
	g_return_val_if_fail(position != NULL, NULL);

	best = NULL;
	best_d = 0.0f;
	for (i = 0; i < self->objects->len; i++) {
		LfSceneObject *object;
		const LfSceneObjectStaticDoor *door;
		gfloat centre[3];
		gfloat d;
		guint k;

		object = (LfSceneObject *)g_ptr_array_index(self->objects, i);
		door = lf_scene_object_get_static_door(object);
		if (door == NULL)
			continue;
		if (door_type >= 0 && (gint)door->type != door_type)
			continue;

		lf_scene_object_get_static_door_world(object, centre, NULL);
		d = 0.0f;
		for (k = 0; k < 3; k++)
			d += (centre[k] - position[k]) * (centre[k] - position[k]);
		if (best == NULL || d < best_d) {
			best = object;
			best_d = d;
		}
	}
	return best;
}

LfSceneObject *
lf_scene_find_building_door(
	LfScene             *self,
	const LfBuildingKey *key,
	gboolean             any_door
){
	LfSceneObject *fallback;
	guint i;

	g_return_val_if_fail(LF_IS_SCENE(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	fallback = NULL;
	for (i = 0; i < self->objects->len; i++) {
		LfSceneObject *object;
		const LfBuildingKey *other;

		object = (LfSceneObject *)g_ptr_array_index(self->objects, i);
		other = lf_scene_object_get_building(object);
		if (other == NULL || other->block_x != key->block_x ||
		    other->block_y != key->block_y || other->record != key->record)
			continue;
		if (other->door_index == key->door_index)
			return object;
		if (fallback == NULL)
			fallback = object;
	}
	return any_door ? fallback : NULL;
}

/*
 * lf_scene_get_model_collision:
 * Model-space triangles (Daggerfall points through
 * lf_coords_df_to_engine(), no placement), cached per model id for the
 * lifetime of the scene.
 */
LfCollisionGeometry *
lf_scene_get_model_collision(
	LfScene  *self,
	guint32   model_id,
	GError  **error
){
	LfCollisionGeometry *geometry;
	LfMesh *mesh;

	g_return_val_if_fail(LF_IS_SCENE(self), NULL);

	geometry = (LfCollisionGeometry *)g_hash_table_lookup(self->model_collision,
	                                                      GUINT_TO_POINTER(model_id));
	if (geometry != NULL)
		return geometry;

	mesh = lf_assets_get_mesh(self->assets, model_id, error);
	if (mesh == NULL)
		return NULL;
	geometry = lf_collision_geometry_new();
	lf_collision_geometry_append_mesh(geometry, mesh, NULL,
	                                  lf_scene_geometry_model_tag(model_id));
	g_hash_table_insert(self->model_collision, GUINT_TO_POINTER(model_id), geometry);
	return geometry;
}

/* --- M9 (U9.3): added models and billboard replacements --- */

/*
 * add_prop:
 * Registers a model drawn with @engine; its batch is shared by every
 * prop of the same mesh, built now with the scene's texture settings and
 * uploaded right away when the scene already is.  Collision is appended
 * to the static sink (it collides once the collision world is built from
 * it, i.e. for props added while the scene is built).  Returns the prop
 * index, or -1 (with @error, or a warning when @error is NULL) when the
 * batch rejects the mesh.
 */
static gint
add_prop(
	LfScene            *self,
	LfMesh             *mesh,
	const LfTransform  *engine,
	gboolean            collide,
	GError            **error
){
	LfModelBatch *batch;
	ModelProp prop;

	batch = (LfModelBatch *)g_hash_table_lookup(self->prop_batches, mesh);
	if (batch == NULL) {
		g_autoptr(GError) local = NULL;

		batch = lf_model_batch_new(self->assets);
		lf_model_batch_copy_texture_settings(batch, self->models);
		if (!lf_model_batch_add_mesh(batch, mesh, NULL, 0, &local)) {
			g_object_unref(batch);
			if (error != NULL)
				g_propagate_error(error, g_steal_pointer(&local));
			else
				g_warning("scene: model %s: %s", lf_mesh_get_source(mesh) != NULL ?
				          lf_mesh_get_source(mesh) : "?", local->message);
			return -1;
		}
		g_hash_table_insert(self->prop_batches, mesh, batch);
		if (self->uploaded)
			upload_object_model(0, batch);
	}

	memset(&prop, 0, sizeof(prop));
	prop.mesh = lf_mesh_ref(mesh);
	prop.transform = *engine;
	prop.visible = TRUE;
	g_array_append_val(self->props, prop);
	if (collide)
		lf_collision_geometry_append_mesh(self->collision, mesh, engine, LF_COLLISION_TAG_STATIC);
	self->content_serial++;
	return (gint)self->props->len - 1;
}

static void
set_prop_translation(
	LfScene      *self,
	gint          prop,
	const gfloat *position
){
	ModelProp *p;

	p = &g_array_index(self->props, ModelProp, prop);
	p->transform.m[12] = position[0];
	p->transform.m[13] = position[1];
	p->transform.m[14] = position[2];
}

gint
lf_scene_add_model_mesh(
	LfScene            *self,
	LfMesh             *mesh,
	const LfTransform  *engine,
	gboolean            collide,
	GError            **error
){
	LfTransform identity;
	g_autoptr(GError) local = NULL;
	gint index;

	g_return_val_if_fail(LF_IS_SCENE(self), -1);
	g_return_val_if_fail(mesh != NULL, -1);

	if (engine == NULL) {
		lf_transform_identity(&identity);
		engine = &identity;
	}
	index = add_prop(self, mesh, engine, collide, &local);
	if (index < 0)
		g_propagate_error(error, g_steal_pointer(&local));
	return index;
}

gint
lf_scene_add_named_model(
	LfScene            *self,
	const gchar        *name,
	const LfTransform  *engine,
	gboolean            collide,
	GError            **error
){
	LfMesh *mesh;

	g_return_val_if_fail(LF_IS_SCENE(self), -1);

	mesh = lf_assets_get_named_model(self->assets, name, error);
	if (mesh == NULL)
		return -1;
	return lf_scene_add_model_mesh(self, mesh, engine, collide, error);
}

guint
lf_scene_get_model_count(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), 0);
	return self->props->len;
}

LfMesh *
lf_scene_get_model(
	LfScene     *self,
	guint        index,
	LfTransform *engine
){
	const ModelProp *prop;

	g_return_val_if_fail(LF_IS_SCENE(self), NULL);

	if (index >= self->props->len)
		return NULL;
	prop = &g_array_index(self->props, ModelProp, index);
	if (engine != NULL)
		*engine = prop->transform;
	return prop->mesh;
}

void
lf_scene_set_model_visible(
	LfScene  *self,
	guint     index,
	gboolean  visible
){
	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(index < self->props->len);

	g_array_index(self->props, ModelProp, index).visible = visible ? TRUE : FALSE;
	self->content_serial++;
}

gboolean
lf_scene_get_model_visible(
	LfScene *self,
	guint    index
){
	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);
	if (index >= self->props->len)
		return FALSE;
	return g_array_index(self->props, ModelProp, index).visible;
}

gboolean
lf_scene_set_model_transform(
	LfScene            *self,
	guint               index,
	const LfTransform  *engine
){
	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);
	g_return_val_if_fail(engine != NULL, FALSE);

	if (index >= self->props->len)
		return FALSE;
	g_array_index(self->props, ModelProp, index).transform = *engine;
	self->content_serial++;
	return TRUE;
}

gint
lf_scene_get_flat_model(
	LfScene *self,
	guint    flat
){
	g_return_val_if_fail(LF_IS_SCENE(self), -1);
	g_return_val_if_fail(flat < self->flats->len, -1);

	return g_array_index(self->flats, Flat, flat).prop;
}

/* --- M13 (U13.9): the placed static models --- */

void
lf_scene_add_placement(
	LfScene      *self,
	guint32       model_id,
	const gfloat *centre,
	gfloat        radius
){
	Placement p;

	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(centre != NULL);

	p.model_id = model_id;
	memcpy(p.centre, centre, sizeof(p.centre));
	p.radius = radius;
	g_array_append_val(self->placements, p);
}

guint
lf_scene_get_placement_count(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), 0);

	return self->placements->len;
}

gboolean
lf_scene_get_placement(
	LfScene *self,
	guint    index,
	guint32 *model_id,
	gfloat  *centre,
	gfloat  *radius
){
	const Placement *p;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);

	if (index >= self->placements->len)
		return FALSE;
	p = &g_array_index(self->placements, Placement, index);
	if (model_id != NULL)
		*model_id = p->model_id;
	if (centre != NULL)
		memcpy(centre, p->centre, sizeof(p->centre));
	if (radius != NULL)
		*radius = p->radius;
	return TRUE;
}

/* --- the pack-gaps unit: particle systems of mod prefabs --- */

guint
lf_scene_add_particles(
	LfScene           *self,
	LfParticleFxDef   *def,
	const LfTransform *engine
){
	guint64 seed;
	guint k;

	g_return_val_if_fail(LF_IS_SCENE(self), 0);
	g_return_val_if_fail(def != NULL, 0);
	g_return_val_if_fail(engine != NULL, 0);

	if (self->fx == NULL)
		self->fx = lf_particle_fx_set_new();
	/* the seed: the definition's name and where it stands in the scene,
	 * so a placement draws the same smoke whichever order it is built in */
	seed = g_str_hash(def->name);
	for (k = 0; k < 3; k++) {
		gint32 cm;

		cm = (gint32)lrintf(engine->m[12 + k] * 100.0f);
		seed = seed * 1000003u ^ (guint32)cm;
	}
	return lf_particle_fx_set_add(self->fx, def, engine, seed);
}

LfParticleFxSet *
lf_scene_get_particles(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), NULL);
	return self->fx;
}

void
lf_scene_step_particles(
	LfScene      *self,
	gfloat        delta,
	const gfloat *eye
){
	g_return_if_fail(LF_IS_SCENE(self));

	if (self->fx == NULL)
		return;
	lf_particle_fx_set_step(self->fx, delta, eye, LF_PARTICLE_FX_CULL_DISTANCE);
}

void
lf_scene_set_particle_light(
	LfScene      *self,
	const gfloat *rgb
){
	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(rgb != NULL);

	if (self->fx != NULL)
		lf_particle_fx_set_set_light(self->fx, rgb);
}

void
lf_scene_draw_particles(
	LfScene      *self,
	const gfloat *eye
){
	gfloat pending;

	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(eye != NULL);

	if (self->fx == NULL || lf_lighting_is_shadow_pass())
		return;
	/* the time gathered since the last draw, then the quads */
	lf_perf_begin(LF_PERF_PARTICLES);
	pending = self->fx_pending;
	self->fx_pending = 0.0f;
	lf_particle_fx_set_step(self->fx, pending, eye, LF_PARTICLE_FX_CULL_DISTANCE);
	lf_particle_fx_set_draw(self->fx, self->assets, eye);
	lf_perf_count(LF_PERF_COUNT_PARTICLES, lf_particle_fx_set_get_particle_count(self->fx));
	lf_perf_end(LF_PERF_PARTICLES);
}

void
lf_scene_release_particles_gpu(LfScene *self)
{
	g_return_if_fail(LF_IS_SCENE(self));
	lf_particle_fx_set_release_gpu(self->fx);
}

/* --- pack-finish: the spinning parts of mod prefabs --- */

guint
lf_scene_add_spinner(
	LfScene           *self,
	LfMeshSpinner     *spinner,
	const LfTransform *engine
){
	LfModelBatch *batch;
	Spinner sp;

	g_return_val_if_fail(LF_IS_SCENE(self), G_MAXUINT);
	g_return_val_if_fail(spinner != NULL, G_MAXUINT);
	g_return_val_if_fail(engine != NULL, G_MAXUINT);

	/* its batch, shared by every placement of the same part */
	batch = (LfModelBatch *)g_hash_table_lookup(self->prop_batches, spinner->mesh);
	if (batch == NULL) {
		g_autoptr(GError) error = NULL;

		batch = lf_model_batch_new(self->assets);
		lf_model_batch_copy_texture_settings(batch, self->models);
		if (!lf_model_batch_add_mesh(batch, spinner->mesh, NULL, 0, &error)) {
			g_warning("scene: spinner %s: %s", spinner->name, error->message);
			g_object_unref(batch);
			return G_MAXUINT;
		}
		g_hash_table_insert(self->prop_batches, spinner->mesh, batch);
		if (self->uploaded)
			upload_object_model(0, batch);
	}

	memset(&sp, 0, sizeof(sp));
	sp.spinner = lf_mesh_spinner_ref(spinner);
	sp.base = *engine;
	lf_transform_apply(engine, spinner->pivot, sp.centre);
	spinner_pose(&sp, &sp.pose);
	g_array_append_val(self->spinners, sp);
	self->content_serial++;
	return self->spinners->len - 1;
}

guint
lf_scene_get_spinner_count(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), 0);
	return self->spinners->len;
}

LfMeshSpinner *
lf_scene_get_spinner(
	LfScene     *self,
	guint        index,
	gdouble     *out_degrees,
	LfTransform *out_pose
){
	Spinner *sp;

	g_return_val_if_fail(LF_IS_SCENE(self), NULL);

	if (index >= self->spinners->len)
		return NULL;
	sp = &g_array_index(self->spinners, Spinner, index);
	if (out_degrees != NULL)
		*out_degrees = fmod(sp->turned * (gdouble)sp->spinner->rpm / 60.0, 1.0) * 360.0;
	if (out_pose != NULL)
		spinner_pose(sp, out_pose);
	return sp->spinner;
}

gboolean
lf_scene_get_spinner_sound(
	LfScene *self,
	guint    index,
	gint    *out_clip,
	gfloat  *out_position,
	gfloat  *out_min,
	gfloat  *out_max,
	gfloat  *out_rolloff
){
	Spinner *sp;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);

	if (index >= self->spinners->len)
		return FALSE;
	sp = &g_array_index(self->spinners, Spinner, index);
	if (sp->spinner->sound_clip < 0)
		return FALSE;
	if (out_clip != NULL)
		*out_clip = sp->spinner->sound_clip;
	if (out_position != NULL) {
		out_position[0] = sp->centre[0];
		out_position[1] = sp->centre[1];
		out_position[2] = sp->centre[2];
	}
	if (out_min != NULL)
		*out_min = sp->spinner->sound_min;
	if (out_max != NULL)
		*out_max = sp->spinner->sound_max;
	if (out_rolloff != NULL)
		*out_rolloff = sp->spinner->sound_rolloff;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* crops-parity: flat looks and seasonal looks                        */
/* ------------------------------------------------------------------ */

/* documented in lf-scene-private.h */
gboolean
lf_scene_set_flat_look(
	LfScene *self,
	guint    index,
	guint    archive,
	guint    record
){
	Flat *flat;
	guint frames;
	gfloat width;
	gfloat height;
	GrlVector3 pos;
	gboolean own;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);
	g_return_val_if_fail(index < self->flats->len, FALSE);

	flat = &g_array_index(self->flats, Flat, index);
	if (flat->shown_archive == archive && flat->shown_record == record)
		return TRUE;
	/* a look no installed pack (or ARENA2) can draw is refused, the flat
	 * keeps the one it has */
	if (lf_assets_is_custom_archive(self->assets, archive) &&
	    lf_assets_get_flat_frame_count(self->assets, archive, record) == 0)
		return FALSE;
	if (!lf_assets_get_billboard_size(self->assets, archive, record, &width, &height, NULL))
		return FALSE;
	width *= flat->scale;
	height *= flat->scale;
	frames = MAX(lf_assets_get_flat_frame_count(self->assets, archive, record), 1u);

	/* a centred placement keeps its centre: its base moves by the
	 * difference of the half heights */
	if (flat->centered) {
		flat->position[1] += (flat->height - height) / 2.0f;
		pos.x = flat->position[0];
		pos.y = flat->position[1];
		pos.z = flat->position[2];
		lrg_billboard_batch_set_position(self->billboards, flat->billboard, &pos);
	}
	flat->shown_archive = archive;
	flat->shown_record = record;
	flat->frames = frames;
	flat->frame = 0;
	flat->drawn_frame = 0;
	if (frames > 1)
		note_animated(self, index);
	flat->width = width;
	flat->height = height;
	flat->first_material = materials_for(self, archive, record, frames);
	lrg_billboard_batch_set_size(self->billboards, flat->billboard, width, height);
	lrg_billboard_batch_set_material(self->billboards, flat->billboard, flat->first_material);

	/* a flat a model replaces draws the model only in its own look; any
	 * other look is the billboard's */
	own = !flat_looks_other(flat);
	if (flat->prop >= 0) {
		g_array_index(self->props, ModelProp, flat->prop).visible = own && flat->visible;
		lrg_billboard_batch_set_visible(self->billboards, flat->billboard, !own && flat->visible);
	}
	self->content_serial++;
	if (self->uploaded) {
		upload_flat_textures(self);
		bind_flat_materials(self);
	}
	return TRUE;
}

/* documented in lf-scene-private.h */
gboolean
lf_scene_get_flat_look(
	LfScene *self,
	guint    index,
	guint   *archive,
	guint   *record
){
	const Flat *flat;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);

	if (index >= self->flats->len)
		return FALSE;
	flat = &g_array_index(self->flats, Flat, index);
	if (archive != NULL)
		*archive = flat->shown_archive;
	if (record != NULL)
		*record = flat->shown_record;
	return TRUE;
}

/* the look of @look for the scene's season, drawn now */
static void
apply_seasonal_look(
	LfScene            *self,
	const SeasonalLook *look
){
	guint s;

	s = (guint)self->season < 4 ? (guint)self->season : (guint)LF_WORLD_SEASON_SUMMER;
	if (!lf_scene_set_flat_look(self, look->flat, look->archive[s], look->record[s])) {
		const Flat *flat = &g_array_index(self->flats, Flat, look->flat);

		/* the season's look is gone (its pack unmounted): the flat's own */
		(void)lf_scene_set_flat_look(self, look->flat, flat->archive, flat->record);
	}
}

static void
apply_seasonal_looks(LfScene *self)
{
	guint i;

	for (i = 0; i < self->seasonal->len; i++)
		apply_seasonal_look(self, &g_array_index(self->seasonal, SeasonalLook, i));
}

/* documented in lf-scene-private.h */
void
lf_scene_set_flat_seasonal_look(
	LfScene       *self,
	guint          index,
	LfWorldSeason  season,
	guint          archive,
	guint          record
){
	Flat *flat;
	SeasonalLook *look;

	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(index < self->flats->len);
	g_return_if_fail((guint)season < 4);

	flat = &g_array_index(self->flats, Flat, index);
	if (flat->seasonal < 0) {
		SeasonalLook fresh;
		guint s;

		fresh.flat = index;
		for (s = 0; s < 4; s++) {
			fresh.archive[s] = flat->archive;
			fresh.record[s] = flat->record;
		}
		g_array_append_val(self->seasonal, fresh);
		flat->seasonal = (gint)self->seasonal->len - 1;
	}
	look = &g_array_index(self->seasonal, SeasonalLook, flat->seasonal);
	look->archive[season] = archive;
	look->record[season] = record;
	apply_seasonal_look(self, look);
}

/* documented in lf-scene-private.h */
void
lf_scene_clear_flat_seasonal_look(
	LfScene *self,
	guint    index
){
	Flat *flat;
	SeasonalLook *look;
	guint s;

	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(index < self->flats->len);

	flat = &g_array_index(self->flats, Flat, index);
	if (flat->seasonal < 0)
		return;
	/* the entry stays (indices are kept) with the flat's own look */
	look = &g_array_index(self->seasonal, SeasonalLook, flat->seasonal);
	for (s = 0; s < 4; s++) {
		look->archive[s] = flat->archive;
		look->record[s] = flat->record;
	}
	(void)lf_scene_set_flat_look(self, index, flat->archive, flat->record);
}

/*
 * add_seasonal_crop:
 * crops-parity: a flat of DET's seasonal crop archive draws the season's
 * archive of its record where a pack provides it (summer 10036, fall
 * 10037, winter 10038; spring is 10035 itself).
 */
static void
add_seasonal_crop(
	LfScene *self,
	guint    index,
	guint    record
){
	static const struct {
		LfWorldSeason season;
		guint         archive;
	} grown[] = {
		{ LF_WORLD_SEASON_SUMMER, SEASONAL_CROP_ARCHIVE + 1 },
		{ LF_WORLD_SEASON_FALL, SEASONAL_CROP_ARCHIVE + 2 },
		{ LF_WORLD_SEASON_WINTER, SEASONAL_CROP_ARCHIVE + 3 },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(grown); i++) {
		if (lf_assets_get_flat_frame_count(self->assets, grown[i].archive, record) == 0)
			continue;
		lf_scene_set_flat_seasonal_look(self, index, grown[i].season, grown[i].archive, record);
	}
}

/* ------------------------------------------------------------------ */
/* pack-behaviours: winter only                                       */
/* ------------------------------------------------------------------ */

/* calendar winter, and a climate that snows (unset climate: the calendar) */
static gboolean
winter_props_shown(const LfScene *self)
{
	if (self->season != LF_WORLD_SEASON_WINTER)
		return FALSE;
	return lf_dfmod_rmb_climate_snows(self->rmb_climate);
}

static void
apply_winter_only(LfScene *self)
{
	gboolean show;
	guint i;

	show = winter_props_shown(self);
	for (i = 0; i < self->winter_props->len; i++)
		lf_scene_set_model_visible(self, g_array_index(self->winter_props, guint, i), show);
	for (i = 0; self->fx != NULL && i < self->winter_fx->len; i++)
		lf_particle_fx_set_set_emitter_on(self->fx, g_array_index(self->winter_fx, guint, i), show);
}

void
lf_scene_add_winter_only(
	LfScene *self,
	gint     prop,
	gint     emitter
){
	gboolean show;

	g_return_if_fail(LF_IS_SCENE(self));

	show = winter_props_shown(self);
	if (prop >= 0 && (guint)prop < self->props->len) {
		guint i = (guint)prop;

		g_array_append_val(self->winter_props, i);
		lf_scene_set_model_visible(self, i, show);
	}
	if (emitter >= 0 && self->fx != NULL) {
		guint i = (guint)emitter;

		g_array_append_val(self->winter_fx, i);
		lf_particle_fx_set_set_emitter_on(self->fx, i, show);
	}
}

void
lf_scene_set_season(
	LfScene       *self,
	LfWorldSeason  season
){
	g_return_if_fail(LF_IS_SCENE(self));

	if (season == self->season)
		return;
	self->season = season;
	/* crops-parity: the seasonal looks follow every season */
	apply_seasonal_looks(self);
	/* winter-only props follow the calendar and the RMB climate */
	apply_winter_only(self);
}

void
lf_scene_set_rmb_climate(
	LfScene *self,
	gint     world_climate
){
	g_return_if_fail(LF_IS_SCENE(self));

	if (self->rmb_climate == world_climate)
		return;
	self->rmb_climate = world_climate;
	apply_winter_only(self);
}

gint
lf_scene_get_rmb_climate(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), -1);
	return self->rmb_climate;
}

void
lf_scene_set_flat_scenery(
	LfScene  *self,
	guint     index,
	gboolean  scenery
){
	Flat *flat;

	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(index < self->flats->len);

	flat = &g_array_index(self->flats, Flat, index);
	flat->scenery = scenery;
}

gboolean
lf_scene_flat_is_scenery(
	LfScene *self,
	guint    index
){
	Flat *flat;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);

	if (index >= self->flats->len)
		return FALSE;
	flat = &g_array_index(self->flats, Flat, index);
	return flat->scenery;
}

void
lf_scene_add_crop_field(
	LfScene               *self,
	const LfMeshCropBatch *batch,
	const LfTransform     *engine
){
	CropField field;

	g_return_if_fail(LF_IS_SCENE(self));
	g_return_if_fail(batch != NULL && engine != NULL);

	field.batch = *batch;
	field.engine = *engine;
	g_array_append_val(self->crop_fields, field);
}

gboolean
lf_scene_take_crop_field(
	LfScene         *self,
	LfMeshCropBatch *batch,
	LfTransform     *engine
){
	CropField *field;

	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);

	if (self->crop_fields->len == 0)
		return FALSE;
	field = &g_array_index(self->crop_fields, CropField, 0);
	*batch = field->batch;
	*engine = field->engine;
	g_array_remove_index(self->crop_fields, 0);
	return TRUE;
}

LfWorldSeason
lf_scene_get_season(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), LF_WORLD_SEASON_SUMMER);
	return self->season;
}

guint
lf_scene_get_winter_only_count(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), 0);
	return self->winter_props->len + self->winter_fx->len;
}

void
lf_scene_set_hour(
	LfScene *self,
	gint     hour
){
	g_return_if_fail(LF_IS_SCENE(self));
	self->hour = hour;
}

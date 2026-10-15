/*
 * lf-scene.c - a built area: batched models, billboards and markers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Billboard materials: every (archive, record, frame) gets its own
 * material id in the libregnum billboard batch; animation switches a
 * flat's material to its next frame.
 */

#include "librefall.h"

#include <libregnum.h>

G_DEFINE_ENUM_TYPE(LfSceneMarker, lf_scene_marker,
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_START, "start"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_ENTER, "enter"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_LIGHT, "light"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_REST, "rest"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_TREASURE, "treasure"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_LADDER_BOTTOM, "ladder-bottom"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_LADDER_TOP, "ladder-top"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_DOOR, "door"),
	G_DEFINE_ENUM_VALUE(LF_SCENE_MARKER_SPAWN, "spawn"))

typedef struct {
	guint  archive;
	guint  record;
	guint  frames;
	guint  frame;
	gfloat position[3];
	guint  billboard;       /* index in the billboard batch */
	guint  first_material;  /* material of frame 0; frames are consecutive */
	gboolean visible;
} Flat;

typedef struct {
	LfSceneMarker kind;
	gfloat        position[3];
} Marker;

typedef struct {
	guint archive;
	guint record;
	guint frame;
} FlatMaterial;

struct _LfScene {
	GObject            parent_instance;

	LfAssets          *assets;
	LfHookBus         *hooks;
	LfModelBatch      *models;
	LrgBillboardBatch *billboards;
	GArray            *flats;       /* Flat */
	GArray            *markers;     /* Marker */
	GArray            *materials;   /* FlatMaterial, indexed by material id */
	GHashTable        *first_frame; /* (archive << 8 | record) -> first material + 1 */
	gfloat             anim_time;
	guint              anim_step;
	guint              textures_uploaded; /* materials with a GPU texture */
	gboolean           uploaded;          /* lf_scene_upload() succeeded */
	LfCollisionGeometry *collision;       /* static collision triangles */
	GPtrArray         *objects;           /* LfSceneObject, insertion order */
	GHashTable        *objects_by_id;     /* guint64 load id -> LfSceneObject (borrowed) */
};

G_DEFINE_FINAL_TYPE(LfScene, lf_scene, G_TYPE_OBJECT)

static void
lf_scene_dispose(GObject *object)
{
	LfScene *self;

	self = LF_SCENE(object);
	g_clear_object(&self->billboards);
	g_clear_object(&self->models);
	g_clear_object(&self->collision);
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
	g_array_unref(self->markers);
	g_array_unref(self->materials);
	g_hash_table_unref(self->first_frame);
	g_hash_table_unref(self->objects_by_id);
	g_ptr_array_unref(self->objects);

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
	self->flats = g_array_new(FALSE, FALSE, sizeof(Flat));
	self->markers = g_array_new(FALSE, FALSE, sizeof(Marker));
	self->materials = g_array_new(FALSE, FALSE, sizeof(FlatMaterial));
	self->first_frame = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->textures_uploaded = 0;
	self->uploaded = FALSE;
	self->collision = lf_collision_geometry_new();
	self->objects = g_ptr_array_new_with_free_func(g_object_unref);
	/* keys are owned copies of the load ids; values are borrowed from
	 * the objects array, which holds the references */
	self->objects_by_id = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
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
		g_array_append_val(self->materials, m);
	}
	g_hash_table_insert(self->first_frame, GUINT_TO_POINTER(key), GUINT_TO_POINTER(first + 1));
	return first;
}

static void upload_flat_textures(LfScene *self);

static gboolean
add_flat(
	LfScene       *self,
	guint          archive,
	guint          record,
	const gfloat  *position,
	gboolean       centered,
	GError       **error
){
	LfTextureFile *file;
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

	if (!lf_assets_get_billboard_size(self->assets, archive, record, &width, &height, error))
		return FALSE;
	file = lf_assets_get_texture_file(self->assets, archive, NULL);

	/* the batch pivots at the base; lift centred placements down */
	if (centered)
		flat.position[1] -= height / 2.0f;

	flat.archive = archive;
	flat.record = record;
	flat.frames = MAX(lf_texture_file_get_frame_count(file, record), 1u);
	flat.frame = 0;
	flat.visible = TRUE;
	flat.first_material = materials_for(self, archive, record, flat.frames);

	pos.x = flat.position[0];
	pos.y = flat.position[1];
	pos.z = flat.position[2];
	flat.billboard = lrg_billboard_batch_add(self->billboards, flat.first_material,
	                                         &pos, width, height);
	g_array_append_val(self->flats, flat);

	/* flats spawned while the game runs need their textures right away */
	if (self->uploaded)
		upload_flat_textures(self);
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
	return add_flat(self, archive, record, position, FALSE, error);
}

gboolean
lf_scene_add_flat_centered(
	LfScene       *self,
	guint          archive,
	guint          record,
	const gfloat  *position,
	GError       **error
){
	return add_flat(self, archive, record, position, TRUE, error);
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
	pos.x = position[0];
	pos.y = position[1];
	pos.z = position[2];
	lrg_billboard_batch_set_position(self->billboards, flat->billboard, &pos);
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
}

void
lf_scene_update(
	LfScene *self,
	gfloat   delta
){
	guint steps;
	guint i;

	g_return_if_fail(LF_IS_SCENE(self));

	/* advance in whole frames; every animated flat steps together */
	self->anim_time += delta;
	steps = (guint)(self->anim_time * LF_SCENE_FLAT_FPS);
	if (steps == 0)
		return;
	self->anim_time -= (gfloat)steps / LF_SCENE_FLAT_FPS;

	for (i = 0; i < self->flats->len; i++) {
		Flat *flat;

		flat = &g_array_index(self->flats, Flat, i);
		if (flat->frames < 2)
			continue;
		flat->frame = (flat->frame + steps) % flat->frames;
		lrg_billboard_batch_set_material(self->billboards, flat->billboard,
		                                 flat->first_material + flat->frame);
	}
}

/*
 * upload_flat_textures:
 * Gives every flat material that has none yet its GPU texture.  A
 * missing texture is logged and leaves that material untextured.
 */
static void
upload_flat_textures(LfScene *self)
{
	guint m;

	for (m = self->textures_uploaded; m < self->materials->len; m++) {
		FlatMaterial *fm;
		GrlTexture *texture;
		g_autoptr(GError) tex_error = NULL;

		fm = &g_array_index(self->materials, FlatMaterial, m);
		texture = lf_assets_get_texture(self->assets, fm->archive, fm->record,
		                                fm->frame, TRUE, &tex_error);
		if (texture == NULL) {
			g_warning("scene: flat TEXTURE.%03u %u-%u: %s",
			          fm->archive, fm->record, fm->frame, tex_error->message);
			continue;
		}
		lrg_billboard_batch_set_material_texture(self->billboards, m, texture);
	}
	self->textures_uploaded = self->materials->len;
}

gboolean
lf_scene_upload(
	LfScene  *self,
	GError  **error
){
	g_return_val_if_fail(LF_IS_SCENE(self), FALSE);

	upload_flat_textures(self);
	if (self->uploaded)
		return TRUE;
	if (!lf_model_batch_upload(self->models, error))
		return FALSE;
	self->uploaded = TRUE;
	return TRUE;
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

	lf_model_batch_draw(self->models, LRG_STATIC_BATCH_ALL_LAYERS);
	lrg_billboard_batch_draw(self->billboards, &eye);
}

/* --- M2: collision sink and scene objects (contract U2.0) --- */

LfCollisionGeometry *
lf_scene_get_collision_geometry(LfScene *self)
{
	g_return_val_if_fail(LF_IS_SCENE(self), NULL);

	return self->collision;
}

/*
 * lf_scene_add_object:
 * Objects are kept in insertion order and indexed by load id.  Drawing
 * the objects' models is added by U2.2.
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
	g_ptr_array_add(self->objects, g_object_ref(object));
	g_hash_table_insert(self->objects_by_id, key, object);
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

/*
 * lf-automap.c - discovery, markers and notes of the dungeon and interior automap
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Discovery follows Daggerfall Unity's Automap (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity,
 * Assets/Scripts/Game/Automap.cs): ScanWithRaycastInDirectionAnd-
 * UpdateMeshesAndMaterials / CheckForNewlyDiscoveredMeshes (rays down
 * from the head, along the view, then stepping down along the view ray
 * every metre), the entrance marker discovery (in sight within 100 m),
 * visitedInThisRun (grey until seen again), the user note markers and
 * the per-dungeon discovery state kept for a limited number of
 * dungeons.  DFU's protection rays against holes are replaced by the
 * occluder test (the full collision world must not hit nearer), since
 * librefall's segments are finer than DFU's models; the fan of view
 * rays makes up for one centre ray revealing whole models in DFU.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* view fan: yaw and pitch offsets (degrees) around the view direction */
static const gfloat fan_yaw[] = { -30.0f, -15.0f, 0.0f, 15.0f, 30.0f };
static const gfloat fan_pitch[] = { 0.0f, -15.0f, 10.0f };

/* an occluder this much nearer than the automap hit blocks the ray */
#define OCCLUDER_SLACK (0.05f)

/* the room ring's pitches (degrees): level, and down to the floor */
static const gfloat ring_pitch[] = { 0.0f, -25.0f };

/* step of the downward rays along a view ray (DFU: one metre) */
#define DOWN_STEP (1.0f)

/* one user note */
typedef struct {
	guint   id;
	gfloat  position[3];
	gchar  *text;
} AutomapNote;

/* what is remembered of one space */
typedef struct {
	gchar     *key;
	guint      triangles;      /* fingerprint of the geometry the bits are for */
	guint      segments;
	guint8    *revealed;       /* (segments + 7) / 8 bytes */
	gboolean   has_entrance;
	gboolean   entrance_discovered;
	gfloat     entrance[3];
	guint      next_note_id;
	GPtrArray *notes;          /* AutomapNote */
} SpaceRecord;

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfAutomap {
	GObject            parent_instance;

	GPtrArray         *records;     /* SpaceRecord, oldest first */
	guint              memory_limit;

	SpaceRecord       *current;     /* in records, or NULL outside */
	LfAutomapGeometry *geometry;    /* of the current space (ref) */
	guint8            *visited;     /* bit set over the geometry's segments */
	gdouble            scan_clock;  /* seconds accumulated towards a scan */
	gboolean           scan_now;    /* the next step scans at once */

	/* lf_automap_attach() */
	GWeakRef           session;
	GWeakRef           world;
	gulong             space_id;
};

G_DEFINE_FINAL_TYPE(LfAutomap, lf_automap, G_TYPE_OBJECT)

/* --- records --- */

static void
note_free(gpointer data)
{
	AutomapNote *note;

	note = (AutomapNote *)data;
	g_free(note->text);
	g_free(note);
}

static void
record_free(gpointer data)
{
	SpaceRecord *record;

	record = (SpaceRecord *)data;
	g_free(record->key);
	g_free(record->revealed);
	g_ptr_array_unref(record->notes);
	g_free(record);
}

static SpaceRecord *
record_new(const gchar *key)
{
	SpaceRecord *record;

	record = g_new0(SpaceRecord, 1);
	record->key = g_strdup(key);
	record->next_note_id = 1;
	record->notes = g_ptr_array_new_with_free_func(note_free);
	return record;
}

static gsize
bitset_bytes(guint bits)
{
	return ((gsize)bits + 7u) / 8u;
}

static gboolean
bit_get(
	const guint8 *set,
	guint         bit
){
	return (set[bit >> 3] & (guint8)(1u << (bit & 7u))) != 0;
}

static void
bit_set(
	guint8 *set,
	guint   bit
){
	set[bit >> 3] |= (guint8)(1u << (bit & 7u));
}

/* index of a record, or -1 */
static gint
find_record(
	LfAutomap   *self,
	const gchar *key
){
	guint i;

	for (i = 0; i < self->records->len; i++) {
		SpaceRecord *record;

		record = (SpaceRecord *)g_ptr_array_index(self->records, i);
		if (g_strcmp0(record->key, key) == 0)
			return (gint)i;
	}
	return -1;
}

/* drops the oldest records beyond the limit, never the current one */
static void
trim_records(LfAutomap *self)
{
	guint i;

	i = 0;
	while (self->records->len > self->memory_limit && i < self->records->len) {
		if (g_ptr_array_index(self->records, i) == self->current) {
			i++;
			continue;
		}
		g_ptr_array_remove_index(self->records, i);
	}
}

/*
 * bind_geometry:
 * Makes the current record's bit set fit the current geometry: a record
 * made for other counts (a changed BLOCKS.BSA, a different build)
 * starts over rather than revealing the wrong segments.
 */
static void
bind_geometry(LfAutomap *self)
{
	guint triangles;
	guint segments;

	g_clear_pointer(&self->visited, g_free);
	if (self->current == NULL || self->geometry == NULL)
		return;

	triangles = lf_automap_geometry_get_triangle_count(self->geometry);
	segments = lf_automap_geometry_get_segment_count(self->geometry);
	if (self->current->revealed == NULL || self->current->triangles != triangles ||
	    self->current->segments != segments) {
		if (self->current->revealed != NULL)
			g_debug("automap: %s changed shape (%u/%u -> %u/%u segments/triangles); "
			        "its discovery starts over", self->current->key,
			        self->current->segments, self->current->triangles, segments, triangles);
		g_free(self->current->revealed);
		self->current->revealed = g_malloc0(MAX(bitset_bytes(segments), (gsize)1));
		self->current->triangles = triangles;
		self->current->segments = segments;
	}
	self->visited = g_malloc0(MAX(bitset_bytes(segments), (gsize)1));
}

static void
emit_changed(LfAutomap *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

/* --- object --- */

static void
detach(LfAutomap *self)
{
	LfWorld *world;

	world = (LfWorld *)g_weak_ref_get(&self->world);
	if (world != NULL) {
		if (self->space_id != 0)
			g_signal_handler_disconnect(world, self->space_id);
		g_object_unref(world);
	}
	self->space_id = 0;
	g_weak_ref_set(&self->world, NULL);
	g_weak_ref_set(&self->session, NULL);
}

static void
lf_automap_dispose(GObject *object)
{
	LfAutomap *self;

	self = LF_AUTOMAP(object);
	detach(self);
	g_clear_object(&self->geometry);

	G_OBJECT_CLASS(lf_automap_parent_class)->dispose(object);
}

static void
lf_automap_finalize(GObject *object)
{
	LfAutomap *self;

	self = LF_AUTOMAP(object);
	g_ptr_array_unref(self->records);
	g_free(self->visited);
	g_weak_ref_clear(&self->session);
	g_weak_ref_clear(&self->world);

	G_OBJECT_CLASS(lf_automap_parent_class)->finalize(object);
}

static void
lf_automap_class_init(LfAutomapClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_automap_dispose;
	object_class->finalize = lf_automap_finalize;

	/* documented in lf-automap.h (LfAutomap::changed) */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_automap_init(LfAutomap *self)
{
	self->records = g_ptr_array_new_with_free_func(record_free);
	self->memory_limit = LF_AUTOMAP_DEFAULT_MEMORY;
	g_weak_ref_init(&self->session, NULL);
	g_weak_ref_init(&self->world, NULL);
}

LfAutomap *
lf_automap_new(void)
{
	return (LfAutomap *)g_object_new(LF_TYPE_AUTOMAP, NULL);
}

/* --- the current space --- */

void
lf_automap_set_space(
	LfAutomap         *self,
	const gchar       *space_key,
	LfAutomapGeometry *geometry,
	const gfloat      *entrance
){
	SpaceRecord *record;
	gint index;

	g_return_if_fail(LF_IS_AUTOMAP(self));
	g_return_if_fail(geometry == NULL || LF_IS_AUTOMAP_GEOMETRY(geometry));

	g_clear_object(&self->geometry);
	g_clear_pointer(&self->visited, g_free);
	self->current = NULL;
	self->scan_clock = 0.0;
	self->scan_now = TRUE;

	if (space_key == NULL) {
		emit_changed(self);
		return;
	}

	/* recall (most recent last) or create the record */
	index = find_record(self, space_key);
	if (index >= 0) {
		record = (SpaceRecord *)g_ptr_array_steal_index(self->records, (guint)index);
	} else {
		record = record_new(space_key);
	}
	g_ptr_array_add(self->records, record);
	self->current = record;

	if (entrance != NULL && !record->has_entrance && isfinite(entrance[0]) &&
	    isfinite(entrance[1]) && isfinite(entrance[2])) {
		memcpy(record->entrance, entrance, sizeof(record->entrance));
		record->has_entrance = TRUE;
	}

	if (geometry != NULL)
		self->geometry = g_object_ref(geometry);
	bind_geometry(self);
	trim_records(self);
	emit_changed(self);
}

const gchar *
lf_automap_get_space_key(LfAutomap *self)
{
	g_return_val_if_fail(LF_IS_AUTOMAP(self), NULL);

	return self->current != NULL ? self->current->key : NULL;
}

LfAutomapGeometry *
lf_automap_get_geometry(LfAutomap *self)
{
	g_return_val_if_fail(LF_IS_AUTOMAP(self), NULL);

	return self->geometry;
}

/* --- discovery --- */

/* reveals and visits; TRUE when newly revealed */
static gboolean
reveal(
	LfAutomap *self,
	guint      segment
){
	gboolean fresh;

	if (self->current == NULL || self->visited == NULL ||
	    segment >= self->current->segments)
		return FALSE;
	fresh = !bit_get(self->current->revealed, segment);
	bit_set(self->current->revealed, segment);
	bit_set(self->visited, segment);
	return fresh;
}

/*
 * cast:
 * One discovery ray.  Reveals the segment hit unless the full collision
 * world hits something nearer (a door, an object).  Returns the distance
 * the ray travelled (the nearer hit), or -1 when nothing was hit.
 */
static gfloat
cast(
	LfAutomap        *self,
	const gfloat     *origin,
	const gfloat     *direction,
	gfloat            reach,
	LfCollisionWorld *occluders,
	guint            *fresh
){
	guint segment;
	gfloat distance;

	if (!lf_automap_geometry_raycast(self->geometry, origin, direction, reach, &segment,
	                                 &distance)) {
		LfCollisionHit hit;

		/* the automap has nothing here, but a door may still stop the ray */
		if (occluders != NULL &&
		    lf_collision_world_raycast(occluders, origin, direction, reach, &hit))
			return hit.distance;
		return -1.0f;
	}
	if (occluders != NULL) {
		LfCollisionHit hit;

		if (lf_collision_world_raycast(occluders, origin, direction, distance, &hit) &&
		    hit.distance < distance - OCCLUDER_SLACK)
			return hit.distance;
	}
	if (reveal(self, segment))
		(*fresh)++;
	return distance;
}

/* view direction of the session convention */
static void
look_direction(
	gfloat  yaw_degrees,
	gfloat  pitch_degrees,
	gfloat *out
){
	gdouble yaw;
	gdouble pitch;

	yaw = (gdouble)yaw_degrees * G_PI / 180.0;
	pitch = CLAMP((gdouble)pitch_degrees, -89.0, 89.0) * G_PI / 180.0;
	out[0] = (gfloat)(sin(yaw) * cos(pitch));
	out[1] = (gfloat)sin(pitch);
	out[2] = (gfloat)(cos(yaw) * cos(pitch));
}

/* DFU's entrance discovery: within reach and nothing in between */
static gboolean
check_entrance(
	LfAutomap        *self,
	const gfloat     *eye,
	LfCollisionWorld *occluders
){
	gfloat target[3];
	gfloat dir[3];
	gfloat distance;
	gfloat hit;
	guint i;

	if (self->current == NULL || !self->current->has_entrance ||
	    self->current->entrance_discovered)
		return FALSE;

	/* aim a little above the entrance's floor point */
	memcpy(target, self->current->entrance, sizeof(target));
	target[1] += 1.0f;
	for (i = 0; i < 3; i++)
		dir[i] = target[i] - eye[i];
	distance = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	if (distance > LF_AUTOMAP_ENTRANCE_REVEAL)
		return FALSE;
	if (distance > 0.3f) {
		if (lf_automap_geometry_raycast(self->geometry, eye, dir, distance - 0.3f, NULL, &hit))
			return FALSE;
		if (occluders != NULL) {
			LfCollisionHit chit;

			if (lf_collision_world_raycast(occluders, eye, dir, distance - 0.3f, &chit))
				return FALSE;
		}
	}
	self->current->entrance_discovered = TRUE;
	return TRUE;
}

guint
lf_automap_scan(
	LfAutomap        *self,
	const gfloat     *eye,
	gfloat            yaw,
	gfloat            pitch,
	LfCollisionWorld *occluders
){
	const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	gboolean entrance;
	guint fresh;
	guint y;
	guint p;

	g_return_val_if_fail(LF_IS_AUTOMAP(self), 0);
	g_return_val_if_fail(eye != NULL, 0);
	g_return_val_if_fail(occluders == NULL || LF_IS_COLLISION_WORLD(occluders), 0);

	if (self->current == NULL || self->geometry == NULL || self->visited == NULL)
		return 0;
	if (!isfinite(eye[0]) || !isfinite(eye[1]) || !isfinite(eye[2]))
		return 0;

	fresh = 0;

	/* below the head */
	cast(self, eye, down, LF_AUTOMAP_RAY_DOWN, occluders, &fresh);

	/* the view fan, each ray followed by rays down along it */
	for (p = 0; p < G_N_ELEMENTS(fan_pitch); p++) {
		for (y = 0; y < G_N_ELEMENTS(fan_yaw); y++) {
			gfloat dir[3];
			gfloat reach;
			gfloat step;

			look_direction(yaw + fan_yaw[y], pitch + fan_pitch[p], dir);
			reach = cast(self, eye, dir, LF_AUTOMAP_RAY_VIEW, occluders, &fresh);
			if (reach < 0.0f)
				reach = LF_AUTOMAP_RAY_VIEW;
			for (step = DOWN_STEP; step < reach; step += DOWN_STEP) {
				gfloat start[3];

				start[0] = eye[0] + dir[0] * step;
				start[1] = eye[1] + dir[1] * step;
				start[2] = eye[2] + dir[2] * step;
				cast(self, start, down, LF_AUTOMAP_RAY_DOWN, occluders, &fresh);
			}
		}
	}

	/* the room around the player, all round (DFU reveals whole models) */
	for (p = 0; p < G_N_ELEMENTS(ring_pitch); p++) {
		for (y = 0; y < LF_AUTOMAP_ROOM_RAYS; y++) {
			gfloat dir[3];

			look_direction((gfloat)y * (360.0f / (gfloat)LF_AUTOMAP_ROOM_RAYS),
			               ring_pitch[p], dir);
			cast(self, eye, dir, LF_AUTOMAP_RAY_ROOM, occluders, &fresh);
		}
	}

	entrance = check_entrance(self, eye, occluders);
	if (fresh > 0 || entrance)
		emit_changed(self);
	return fresh;
}

guint
lf_automap_step(
	LfAutomap        *self,
	gdouble           delta,
	const gfloat     *eye,
	gfloat            yaw,
	gfloat            pitch,
	LfCollisionWorld *occluders
){
	g_return_val_if_fail(LF_IS_AUTOMAP(self), 0);
	g_return_val_if_fail(eye != NULL, 0);

	if (isfinite(delta) && delta > 0.0)
		self->scan_clock += delta;
	if (!self->scan_now && self->scan_clock < 1.0 / LF_AUTOMAP_SCAN_HZ)
		return 0;
	self->scan_now = FALSE;
	self->scan_clock = fmod(self->scan_clock, 1.0 / LF_AUTOMAP_SCAN_HZ);
	return lf_automap_scan(self, eye, yaw, pitch, occluders);
}

/* --- following a session --- */

/* the world's current space becomes the automap's */
static void
follow_world(
	LfAutomap *self,
	LfWorld   *world
){
	g_autoptr(LfAutomapGeometry) geometry = NULL;
	g_autofree gchar *key = NULL;
	LfArrivalPoint arrival;
	LfScene *scene;
	LfSpace space;

	space = lf_world_get_space(world);
	if (space != LF_SPACE_DUNGEON && space != LF_SPACE_INTERIOR) {
		lf_automap_set_space(self, NULL, NULL, NULL);
		return;
	}
	scene = lf_world_get_scene(world);
	if (scene == NULL) {
		lf_automap_set_space(self, NULL, NULL, NULL);
		return;
	}
	key = lf_world_get_space_key(world);
	geometry = lf_automap_geometry_new_from_scene(scene);
	if (lf_world_get_arrival(world, &arrival))
		lf_automap_set_space(self, key, geometry, arrival.position);
	else
		lf_automap_set_space(self, key, geometry, NULL);
}

static void
on_space_changed(
	LfWorld  *world,
	LfSpace   space,
	LfSpace   previous,
	gpointer  user_data
){
	(void)space;
	(void)previous;

	follow_world(LF_AUTOMAP(user_data), world);
}

void
lf_automap_attach(
	LfAutomap *self,
	LfSession *session
){
	LfWorld *world;

	g_return_if_fail(LF_IS_AUTOMAP(self));
	g_return_if_fail(LF_IS_SESSION(session));

	detach(self);
	world = lf_session_get_world(session);
	g_weak_ref_set(&self->session, session);
	if (world == NULL)
		return;
	g_weak_ref_set(&self->world, world);
	self->space_id = g_signal_connect_object(world, "space-changed",
	                                         G_CALLBACK(on_space_changed), self, 0);
	follow_world(self, world);
}

guint
lf_automap_update(
	LfAutomap *self,
	LfSession *session,
	gdouble    delta
){
	LfPlayerMotor *motor;
	LfWorld *world;
	gfloat eye[3];
	gfloat yaw;
	gfloat pitch;

	g_return_val_if_fail(LF_IS_AUTOMAP(self), 0);
	g_return_val_if_fail(LF_IS_SESSION(session), 0);

	if (self->current == NULL || self->geometry == NULL || lf_session_is_player_dead(session))
		return 0;
	motor = lf_session_get_player_motor(session);
	world = lf_session_get_world(session);
	if (motor == NULL)
		return 0;
	lf_player_motor_get_eye_position(motor, eye);
	lf_session_get_player_look(session, &yaw, &pitch);
	return lf_automap_step(self, delta, eye, yaw, pitch,
	                       world != NULL ? lf_world_get_collision(world) : NULL);
}

/* --- queries and edits --- */

gboolean
lf_automap_is_revealed(
	LfAutomap *self,
	guint      segment
){
	g_return_val_if_fail(LF_IS_AUTOMAP(self), FALSE);

	if (self->current == NULL || self->current->revealed == NULL ||
	    segment >= self->current->segments)
		return FALSE;
	return bit_get(self->current->revealed, segment);
}

gboolean
lf_automap_is_visited(
	LfAutomap *self,
	guint      segment
){
	g_return_val_if_fail(LF_IS_AUTOMAP(self), FALSE);

	if (self->current == NULL || self->visited == NULL || segment >= self->current->segments)
		return FALSE;
	return bit_get(self->visited, segment);
}

gboolean
lf_automap_reveal_segment(
	LfAutomap *self,
	guint      segment
){
	gboolean fresh;

	g_return_val_if_fail(LF_IS_AUTOMAP(self), FALSE);

	fresh = reveal(self, segment);
	if (fresh)
		emit_changed(self);
	return fresh;
}

guint
lf_automap_get_revealed_count(LfAutomap *self)
{
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_AUTOMAP(self), 0);

	if (self->current == NULL || self->current->revealed == NULL)
		return 0;
	count = 0;
	for (i = 0; i < self->current->segments; i++) {
		if (bit_get(self->current->revealed, i))
			count++;
	}
	return count;
}

void
lf_automap_reveal_all(LfAutomap *self)
{
	guint i;

	g_return_if_fail(LF_IS_AUTOMAP(self));

	if (self->current == NULL)
		return;
	for (i = 0; self->visited != NULL && i < self->current->segments; i++)
		reveal(self, i);
	if (self->current->has_entrance)
		self->current->entrance_discovered = TRUE;
	emit_changed(self);
}

void
lf_automap_hide_all(LfAutomap *self)
{
	g_return_if_fail(LF_IS_AUTOMAP(self));

	if (self->current == NULL)
		return;
	if (self->current->revealed != NULL)
		memset(self->current->revealed, 0, bitset_bytes(self->current->segments));
	if (self->visited != NULL)
		memset(self->visited, 0, bitset_bytes(self->current->segments));
	self->current->entrance_discovered = FALSE;
	emit_changed(self);
}

gboolean
lf_automap_get_entrance(
	LfAutomap *self,
	gfloat    *position,
	gboolean  *discovered
){
	g_return_val_if_fail(LF_IS_AUTOMAP(self), FALSE);

	if (self->current == NULL || !self->current->has_entrance)
		return FALSE;
	if (position != NULL)
		memcpy(position, self->current->entrance, sizeof(self->current->entrance));
	if (discovered != NULL)
		*discovered = self->current->entrance_discovered;
	return TRUE;
}

/* the note with @id in the current space, or NULL */
static AutomapNote *
find_note(
	LfAutomap *self,
	guint      id,
	guint     *out_index
){
	guint i;

	if (self->current == NULL)
		return NULL;
	for (i = 0; i < self->current->notes->len; i++) {
		AutomapNote *note;

		note = (AutomapNote *)g_ptr_array_index(self->current->notes, i);
		if (note->id == id) {
			if (out_index != NULL)
				*out_index = i;
			return note;
		}
	}
	return NULL;
}

guint
lf_automap_add_note(
	LfAutomap    *self,
	const gfloat *position,
	const gchar  *text
){
	AutomapNote *note;

	g_return_val_if_fail(LF_IS_AUTOMAP(self), 0);
	g_return_val_if_fail(position != NULL, 0);

	if (self->current == NULL)
		return 0;
	if (!isfinite(position[0]) || !isfinite(position[1]) || !isfinite(position[2]))
		return 0;
	note = g_new0(AutomapNote, 1);
	note->id = self->current->next_note_id++;
	memcpy(note->position, position, sizeof(note->position));
	note->text = g_strdup(text != NULL ? text : "");
	g_ptr_array_add(self->current->notes, note);
	emit_changed(self);
	return note->id;
}

gboolean
lf_automap_edit_note(
	LfAutomap   *self,
	guint        id,
	const gchar *text
){
	AutomapNote *note;

	g_return_val_if_fail(LF_IS_AUTOMAP(self), FALSE);

	note = find_note(self, id, NULL);
	if (note == NULL)
		return FALSE;
	g_free(note->text);
	note->text = g_strdup(text != NULL ? text : "");
	emit_changed(self);
	return TRUE;
}

gboolean
lf_automap_remove_note(
	LfAutomap *self,
	guint      id
){
	guint index;

	g_return_val_if_fail(LF_IS_AUTOMAP(self), FALSE);

	if (find_note(self, id, &index) == NULL)
		return FALSE;
	g_ptr_array_remove_index(self->current->notes, index);
	emit_changed(self);
	return TRUE;
}

guint
lf_automap_get_note_count(LfAutomap *self)
{
	g_return_val_if_fail(LF_IS_AUTOMAP(self), 0);

	return self->current != NULL ? self->current->notes->len : 0;
}

const gchar *
lf_automap_get_note(
	LfAutomap *self,
	guint      index,
	guint     *out_id,
	gfloat    *out_position
){
	AutomapNote *note;

	g_return_val_if_fail(LF_IS_AUTOMAP(self), NULL);

	if (self->current == NULL || index >= self->current->notes->len)
		return NULL;
	note = (AutomapNote *)g_ptr_array_index(self->current->notes, index);
	if (out_id != NULL)
		*out_id = note->id;
	if (out_position != NULL)
		memcpy(out_position, note->position, sizeof(note->position));
	return note->text;
}

guint
lf_automap_find_note(
	LfAutomap    *self,
	const gfloat *position,
	gfloat        radius
){
	gfloat best;
	guint id;
	guint i;

	g_return_val_if_fail(LF_IS_AUTOMAP(self), 0);
	g_return_val_if_fail(position != NULL, 0);

	if (self->current == NULL)
		return 0;
	id = 0;
	best = radius * radius;
	for (i = 0; i < self->current->notes->len; i++) {
		AutomapNote *note;
		gfloat d[3];
		gfloat dist;

		note = (AutomapNote *)g_ptr_array_index(self->current->notes, i);
		d[0] = note->position[0] - position[0];
		d[1] = note->position[1] - position[1];
		d[2] = note->position[2] - position[2];
		dist = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
		if (dist <= best) {
			best = dist;
			id = note->id;
		}
	}
	return id;
}

/* --- memory --- */

guint
lf_automap_get_memory_limit(LfAutomap *self)
{
	g_return_val_if_fail(LF_IS_AUTOMAP(self), 0);

	return self->memory_limit;
}

void
lf_automap_set_memory_limit(
	LfAutomap *self,
	guint      limit
){
	g_return_if_fail(LF_IS_AUTOMAP(self));

	self->memory_limit = MAX(limit, 1u);
	trim_records(self);
}

guint
lf_automap_get_record_count(LfAutomap *self)
{
	g_return_val_if_fail(LF_IS_AUTOMAP(self), 0);

	return self->records->len;
}

gboolean
lf_automap_has_record(
	LfAutomap   *self,
	const gchar *space_key
){
	g_return_val_if_fail(LF_IS_AUTOMAP(self), FALSE);

	return space_key != NULL && find_record(self, space_key) >= 0;
}

/* --- persistence --- */

#define RECORD_TYPE "(suuaybb(ddd)ua(uddds))"

GVariant *
lf_automap_save_state(LfAutomap *self)
{
	GVariantBuilder state;
	GVariantBuilder spaces;
	guint i;

	g_return_val_if_fail(LF_IS_AUTOMAP(self), NULL);

	g_variant_builder_init(&spaces, G_VARIANT_TYPE("a" RECORD_TYPE));
	for (i = 0; i < self->records->len; i++) {
		SpaceRecord *record;
		GVariantBuilder notes;
		GVariant *bits;
		guint n;

		record = (SpaceRecord *)g_ptr_array_index(self->records, i);
		g_variant_builder_init(&notes, G_VARIANT_TYPE("a(uddds)"));
		for (n = 0; n < record->notes->len; n++) {
			AutomapNote *note;

			note = (AutomapNote *)g_ptr_array_index(record->notes, n);
			g_variant_builder_add(&notes, "(uddds)", note->id, (gdouble)note->position[0],
			                      (gdouble)note->position[1], (gdouble)note->position[2],
			                      note->text);
		}
		bits = g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE,
		                                 record->revealed != NULL ? record->revealed : (guint8 *)"",
		                                 record->revealed != NULL ? bitset_bytes(record->segments) : 0,
		                                 sizeof(guint8));
		g_variant_builder_add(&spaces, "(suu@aybb(ddd)ua(uddds))", record->key, record->triangles,
		                      record->revealed != NULL ? record->segments : 0u, bits,
		                      record->has_entrance, record->entrance_discovered,
		                      (gdouble)record->entrance[0], (gdouble)record->entrance[1],
		                      (gdouble)record->entrance[2], record->next_note_id, &notes);
	}

	g_variant_builder_init(&state, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&state, "{sv}", "version", g_variant_new_uint32(LF_AUTOMAP_STATE_VERSION));
	g_variant_builder_add(&state, "{sv}", "memory-limit", g_variant_new_uint32(self->memory_limit));
	g_variant_builder_add(&state, "{sv}", "spaces", g_variant_builder_end(&spaces));
	return g_variant_ref_sink(g_variant_builder_end(&state));
}

/* a finite double that fits a float */
static gboolean
good_coordinate(gdouble value)
{
	return isfinite(value) && fabs(value) < 1e30;
}

/*
 * parse_record:
 * One saved record, fully validated; NULL with an error otherwise.
 */
static SpaceRecord *
parse_record(
	GVariant  *value,
	GError   **error
){
	g_autoptr(GVariant) bits = NULL;
	g_autoptr(GVariantIter) notes = NULL;
	SpaceRecord *record;
	const gchar *key;
	const guint8 *data;
	gsize n_bytes;
	guint triangles;
	guint segments;
	gboolean has_entrance;
	gboolean discovered;
	gdouble ex;
	gdouble ey;
	gdouble ez;
	guint next_id;
	guint id;
	gdouble x;
	gdouble y;
	gdouble z;
	const gchar *text;

	g_variant_get(value, "(&suu@aybb(ddd)ua(uddds))", &key, &triangles, &segments, &bits,
	              &has_entrance, &discovered, &ex, &ey, &ez, &next_id, &notes);
	if (*key == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "automap: a record has no space key");
		return NULL;
	}
	data = (const guint8 *)g_variant_get_fixed_array(bits, &n_bytes, sizeof(guint8));
	if ((segments > 0 || n_bytes > 0) && n_bytes != bitset_bytes(segments)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "automap: %s: %" G_GSIZE_FORMAT " bytes of discovery for %u segments", key,
		            n_bytes, segments);
		return NULL;
	}
	if (has_entrance && !(good_coordinate(ex) && good_coordinate(ey) && good_coordinate(ez))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "automap: %s: the entrance is not a finite position", key);
		return NULL;
	}

	record = record_new(key);
	record->triangles = triangles;
	record->segments = segments;
	if (segments > 0) {
		record->revealed = g_malloc0(bitset_bytes(segments));
		memcpy(record->revealed, data, n_bytes);
	}
	record->has_entrance = has_entrance;
	record->entrance_discovered = has_entrance && discovered;
	record->entrance[0] = (gfloat)ex;
	record->entrance[1] = (gfloat)ey;
	record->entrance[2] = (gfloat)ez;
	record->next_note_id = MAX(next_id, 1u);
	while (g_variant_iter_next(notes, "(uddd&s)", &id, &x, &y, &z, &text)) {
		AutomapNote *note;

		if (!good_coordinate(x) || !good_coordinate(y) || !good_coordinate(z) || id == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "automap: %s: a note has a bad id or position", key);
			record_free(record);
			return NULL;
		}
		note = g_new0(AutomapNote, 1);
		note->id = id;
		note->position[0] = (gfloat)x;
		note->position[1] = (gfloat)y;
		note->position[2] = (gfloat)z;
		note->text = g_strdup(text);
		g_ptr_array_add(record->notes, note);
		record->next_note_id = MAX(record->next_note_id, id + 1u);
	}
	return record;
}

gboolean
lf_automap_restore_state(
	LfAutomap  *self,
	GVariant   *state,
	GError    **error
){
	g_autoptr(GVariant) version = NULL;
	g_autoptr(GVariant) limit = NULL;
	g_autoptr(GVariant) spaces = NULL;
	g_autoptr(GPtrArray) records = NULL;
	g_autoptr(LfAutomapGeometry) geometry = NULL;
	g_autofree gchar *current_key = NULL;
	GVariantIter iter;
	GVariant *child;

	g_return_val_if_fail(LF_IS_AUTOMAP(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- validate everything before touching the automap --- */
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "automap: the state is %s, not a{sv}", g_variant_get_type_string(state));
		return FALSE;
	}
	version = g_variant_lookup_value(state, "version", G_VARIANT_TYPE_UINT32);
	if (version == NULL || g_variant_get_uint32(version) != LF_AUTOMAP_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "automap: unknown state version %u (expected %u)",
		            version != NULL ? g_variant_get_uint32(version) : 0u,
		            LF_AUTOMAP_STATE_VERSION);
		return FALSE;
	}
	spaces = g_variant_lookup_value(state, "spaces", G_VARIANT_TYPE("a" RECORD_TYPE));
	if (spaces == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "automap: the state has no \"spaces\" of type a%s", RECORD_TYPE);
		return FALSE;
	}
	limit = g_variant_lookup_value(state, "memory-limit", G_VARIANT_TYPE_UINT32);

	records = g_ptr_array_new_with_free_func(record_free);
	g_variant_iter_init(&iter, spaces);
	while ((child = g_variant_iter_next_value(&iter)) != NULL) {
		SpaceRecord *record;

		record = parse_record(child, error);
		g_variant_unref(child);
		if (record == NULL)
			return FALSE;
		g_ptr_array_add(records, record);
	}

	/* --- apply --- */
	current_key = g_strdup(lf_automap_get_space_key(self));
	if (self->geometry != NULL)
		geometry = g_object_ref(self->geometry);
	self->current = NULL;
	g_ptr_array_set_size(self->records, 0);
	while (records->len > 0)
		g_ptr_array_add(self->records, g_ptr_array_steal_index(records, 0));
	if (limit != NULL)
		self->memory_limit = MAX(g_variant_get_uint32(limit), 1u);

	/* the current space recalls its saved record (or starts a new one) */
	if (current_key != NULL) {
		lf_automap_set_space(self, current_key, geometry, NULL);
	} else {
		trim_records(self);
		g_clear_pointer(&self->visited, g_free);
		emit_changed(self);
	}
	return TRUE;
}

/* M12 (U12.5): a delve run's instance starts afresh (another layout) */
gboolean
lf_automap_forget_space(
	LfAutomap   *self,
	const gchar *space_key
){
	gint index;

	g_return_val_if_fail(LF_IS_AUTOMAP(self), FALSE);
	g_return_val_if_fail(space_key != NULL, FALSE);

	index = find_record(self, space_key);
	if (index < 0 || (self->current != NULL && g_strcmp0(self->current->key, space_key) == 0))
		return FALSE;
	g_ptr_array_remove_index(self->records, (guint)index);
	return TRUE;
}

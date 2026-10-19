/*
 * lf-dungeon-sense.c - the dungeon sense pulse and the lever echo
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.8 (docs/explore/dungeon-sense.org).  Re-derived from the
 * behaviour of Daggerfall Online's dungeonSense.js and dungeonEcho.js
 * (MIT): no code ported.  The pulse reads the active scene's doors and
 * action objects and the loot system's containers; the echo listens to
 * the action system's action-triggered broadcast, where every link after
 * the first of a chain is something the used object moved.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

#define SENSE_DATA_KEY   "lf-dungeon-sense"
#define SENSE_HOOK_OWNER "dungeon-sense"

G_DEFINE_ENUM_TYPE(LfSenseKind, lf_sense_kind,
	G_DEFINE_ENUM_VALUE(LF_SENSE_KIND_DOOR, "door"),
	G_DEFINE_ENUM_VALUE(LF_SENSE_KIND_MECHANISM, "mechanism"),
	G_DEFINE_ENUM_VALUE(LF_SENSE_KIND_ITEM, "item"),
	G_DEFINE_ENUM_VALUE(LF_SENSE_KIND_MOVED, "moved"),
	G_DEFINE_ENUM_VALUE(LF_SENSE_KIND_LEVER, "lever"))

G_DEFINE_BOXED_TYPE(LfSenseMark, lf_sense_mark, lf_sense_mark_copy, lf_sense_mark_free)

/* an echo: a mark and how long it still shows */
typedef struct {
	LfSenseMark mark;
	gdouble     left;
} Echo;

struct _LfDungeonSense {
	GObject     parent_instance;

	LfConfig   *config;      /* owned */
	GArray     *marks;       /* LfSenseMark */
	GArray     *echoes;      /* Echo */
	gdouble     reveal_left;
	gdouble     cooldown_left;
	LfSession  *session;     /* weak */
	LfHookBus  *hooks;       /* owned, nullable */
	gchar      *owner;       /* this instance's hook owner: sessions share a bus */
};

enum {
	SIGNAL_PULSED,
	SIGNAL_ECHOED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfDungeonSense, lf_dungeon_sense, G_TYPE_OBJECT)

LfSenseMark *
lf_sense_mark_copy(const LfSenseMark *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return (LfSenseMark *)g_memdup2(self, sizeof(LfSenseMark));
}

void
lf_sense_mark_free(LfSenseMark *self)
{
	g_free(self);
}

static void
lf_dungeon_sense_dispose(GObject *object)
{
	LfDungeonSense *self;

	self = LF_DUNGEON_SENSE(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	g_clear_pointer(&self->owner, g_free);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_dungeon_sense_parent_class)->dispose(object);
}

static void
lf_dungeon_sense_finalize(GObject *object)
{
	LfDungeonSense *self;

	self = LF_DUNGEON_SENSE(object);
	g_array_unref(self->marks);
	g_array_unref(self->echoes);
	G_OBJECT_CLASS(lf_dungeon_sense_parent_class)->finalize(object);
}

static void
lf_dungeon_sense_class_init(LfDungeonSenseClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_dungeon_sense_dispose;
	object_class->finalize = lf_dungeon_sense_finalize;

	/**
	 * LfDungeonSense::pulsed:
	 * @self: the sense
	 * @count: the marks found
	 *
	 * After a pulse.
	 */
	signals[SIGNAL_PULSED] = g_signal_new("pulsed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                      0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);

	/**
	 * LfDungeonSense::echoed:
	 * @self: the sense
	 * @load_id: the object that moved
	 *
	 * When a lever's chain moved an object (with explore.lever-echo).
	 */
	signals[SIGNAL_ECHOED] = g_signal_new("echoed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                      0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT64);
}

static void
lf_dungeon_sense_init(LfDungeonSense *self)
{
	self->marks = g_array_new(FALSE, FALSE, sizeof(LfSenseMark));
	self->echoes = g_array_new(FALSE, FALSE, sizeof(Echo));
}

LfDungeonSense *
lf_dungeon_sense_new(LfConfig *config)
{
	LfDungeonSense *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	self = (LfDungeonSense *)g_object_new(LF_TYPE_DUNGEON_SENSE, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	return self;
}

static gdouble
config_double(
	LfDungeonSense *self,
	const gchar    *key
){
	gdouble value;

	value = 0.0;
	g_object_get(self->config, key, &value, NULL);
	return value;
}

static gboolean
config_bool(
	LfDungeonSense *self,
	const gchar    *key
){
	gboolean value;

	value = FALSE;
	g_object_get(self->config, key, &value, NULL);
	return value;
}

static gfloat
distance3(
	const gfloat *a,
	const gfloat *b
){
	return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
	             (a[2] - b[2]) * (a[2] - b[2]));
}

/* an object's centre: its world box's middle */
static void
object_centre(
	LfSceneObject *object,
	gfloat        *out
){
	gfloat min[3];
	gfloat max[3];
	guint k;

	lf_scene_object_get_world_bounds(object, min, max);
	for (k = 0; k < 3; k++)
		out[k] = (min[k] + max[k]) * 0.5f;
}

static gint
compare_marks(
	gconstpointer a,
	gconstpointer b
){
	gfloat da;
	gfloat db;

	da = ((const LfSenseMark *)a)->distance;
	db = ((const LfSenseMark *)b)->distance;
	return da < db ? -1 : (da > db ? 1 : 0);
}

GPtrArray *
lf_dungeon_sense_collect(
	LfSession *session,
	gfloat     radius
){
	g_autoptr(GArray) found = NULL;
	GPtrArray *marks;
	LfWorld *world;
	LfScene *scene;
	LfLootSystem *loot;
	LfSpace space;
	gfloat feet[3];
	gfloat eye[3];
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	marks = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sense_mark_free);
	world = lf_session_get_world(session);
	space = world != NULL ? lf_world_get_space(world) : LF_SPACE_NONE;
	if (space != LF_SPACE_DUNGEON && space != LF_SPACE_INTERIOR)
		return marks;
	lf_session_get_player_position(session, feet);
	/* distances from the chest, so a lever overhead is as near as one ahead */
	memcpy(eye, feet, sizeof(eye));
	eye[1] += 1.0f;
	found = g_array_new(FALSE, FALSE, sizeof(LfSenseMark));

	/* --- the scene's doors and mechanisms --- */
	scene = lf_world_get_scene(world);
	for (i = 0; scene != NULL && i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		LfSenseMark mark;

		object = lf_scene_get_object(scene, i);
		switch (lf_scene_object_get_kind(object)) {
		case LF_SCENE_OBJECT_KIND_DOOR:
			mark.kind = LF_SENSE_KIND_DOOR;
			object_centre(object, mark.position);
			break;
		case LF_SCENE_OBJECT_KIND_STATIC_DOOR:
			mark.kind = LF_SENSE_KIND_DOOR;
			if (!lf_scene_object_get_static_door_world(object, mark.position, NULL))
				continue;
			break;
		case LF_SCENE_OBJECT_KIND_ACTION: {
			const LfSceneObjectAction *action;

			/* G7: what the player works by hand (a direct trigger) is a lever, the rest of the
			 * action objects (pads, platforms, walls that move on their own) are mechanisms */
			action = lf_scene_object_get_action(object);
			mark.kind = action != NULL && (action->trigger_flags == LF_ACTION_TRIGGER_FLAG_DIRECT ||
			                               action->trigger_flags == LF_ACTION_TRIGGER_FLAG_DIRECT6)
			            ? LF_SENSE_KIND_LEVER : LF_SENSE_KIND_MECHANISM;
			object_centre(object, mark.position);
			break;
		}
		default:
			continue;
		}
		mark.load_id = lf_scene_object_get_load_id(object);
		mark.distance = distance3(eye, mark.position);
		if (mark.distance <= radius)
			g_array_append_val(found, mark);
	}

	/* --- containers that hold something --- */
	loot = lf_session_get_loot(session);
	for (i = 0; loot != NULL && i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container;
		LfSenseMark mark;

		container = lf_loot_system_get_container(loot, i);
		if (lf_container_get_items(container) == NULL ||
		    lf_item_collection_get_count(lf_container_get_items(container)) == 0)
			continue;
		mark.kind = LF_SENSE_KIND_ITEM;
		mark.load_id = lf_container_get_load_id(container);
		lf_container_get_position(container, mark.position);
		mark.distance = distance3(eye, mark.position);
		if (mark.distance <= radius)
			g_array_append_val(found, mark);
	}

	g_array_sort(found, compare_marks);
	for (i = 0; i < found->len; i++)
		g_ptr_array_add(marks, lf_sense_mark_copy(&g_array_index(found, LfSenseMark, i)));
	return marks;
}

gboolean
lf_dungeon_sense_pulse(
	LfDungeonSense  *self,
	LfSession       *session,
	GError         **error
){
	g_autoptr(GPtrArray) marks = NULL;
	LfWorld *world;
	LfSpace space;
	guint i;

	g_return_val_if_fail(LF_IS_DUNGEON_SENSE(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!config_bool(self, "explore-sense-pulse")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The dungeon sense is off.");
		return FALSE;
	}
	world = lf_session_get_world(session);
	space = world != NULL ? lf_world_get_space(world) : LF_SPACE_NONE;
	if (space != LF_SPACE_DUNGEON && space != LF_SPACE_INTERIOR) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is nothing to sense here.");
		return FALSE;
	}
	if (self->cooldown_left > 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Your senses need %d more seconds.",
		            (gint)ceil(self->cooldown_left));
		return FALSE;
	}
	marks = lf_dungeon_sense_collect(session, (gfloat)config_double(self, "explore-sense-radius"));
	g_array_set_size(self->marks, 0);
	for (i = 0; i < marks->len; i++)
		g_array_append_val(self->marks, *(LfSenseMark *)g_ptr_array_index(marks, i));
	self->reveal_left = config_double(self, "explore-sense-seconds");
	self->cooldown_left = config_double(self, "explore-sense-cooldown");
	g_signal_emit(self, signals[SIGNAL_PULSED], 0, (guint)self->marks->len);
	return TRUE;
}

void
lf_dungeon_sense_update(
	LfDungeonSense *self,
	LfSession      *session,
	gdouble         delta
){
	LfWorld *world;
	guint i;

	g_return_if_fail(LF_IS_DUNGEON_SENSE(self));

	if (delta <= 0.0)
		return;
	self->cooldown_left = MAX(self->cooldown_left - delta, 0.0);
	if (self->reveal_left > 0.0) {
		self->reveal_left = MAX(self->reveal_left - delta, 0.0);
		if (self->reveal_left <= 0.0)
			g_array_set_size(self->marks, 0);
	}
	/* echoes fade, and follow what they mark while it moves */
	world = session != NULL ? lf_session_get_world(session) : NULL;
	for (i = self->echoes->len; i > 0; i--) {
		Echo *echo;
		LfSceneObject *object;

		echo = &g_array_index(self->echoes, Echo, i - 1);
		echo->left -= delta;
		if (echo->left <= 0.0) {
			g_array_remove_index(self->echoes, i - 1);
			continue;
		}
		object = world != NULL ? lf_world_find_object(world, echo->mark.load_id) : NULL;
		if (object != NULL)
			object_centre(object, echo->mark.position);
	}
}

/* the copies of an array of marks */
static GPtrArray *
copy_marks(
	GArray *array,
	gsize   stride
){
	GPtrArray *marks;
	guint i;

	marks = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sense_mark_free);
	for (i = 0; i < array->len; i++)
		g_ptr_array_add(marks, lf_sense_mark_copy((const LfSenseMark *)(gconstpointer)
		                                          (array->data + (gsize)i * stride)));
	return marks;
}

GPtrArray *
lf_dungeon_sense_get_marks(LfDungeonSense *self)
{
	g_return_val_if_fail(LF_IS_DUNGEON_SENSE(self), NULL);
	return copy_marks(self->marks, sizeof(LfSenseMark));
}

gdouble
lf_dungeon_sense_get_reveal_left(LfDungeonSense *self)
{
	g_return_val_if_fail(LF_IS_DUNGEON_SENSE(self), 0.0);
	return self->reveal_left;
}

gdouble
lf_dungeon_sense_get_cooldown_left(LfDungeonSense *self)
{
	g_return_val_if_fail(LF_IS_DUNGEON_SENSE(self), 0.0);
	return self->cooldown_left;
}

gboolean
lf_dungeon_sense_echo(
	LfDungeonSense *self,
	LfSession      *session,
	guint64         load_id
){
	LfSceneObject *object;
	LfWorld *world;
	Echo echo;
	gfloat feet[3];
	guint i;

	g_return_val_if_fail(LF_IS_DUNGEON_SENSE(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	world = lf_session_get_world(session);
	object = world != NULL ? lf_world_find_object(world, load_id) : NULL;
	if (object == NULL)
		return FALSE;
	lf_session_get_player_position(session, feet);
	memset(&echo, 0, sizeof(echo));
	echo.mark.kind = LF_SENSE_KIND_MOVED;
	echo.mark.load_id = load_id;
	object_centre(object, echo.mark.position);
	echo.mark.distance = distance3(feet, echo.mark.position);
	echo.left = config_double(self, "explore-lever-echo-seconds");
	/* a chain that runs again renews its marks */
	for (i = 0; i < self->echoes->len; i++) {
		if (g_array_index(self->echoes, Echo, i).mark.load_id == load_id) {
			g_array_index(self->echoes, Echo, i) = echo;
			g_signal_emit(self, signals[SIGNAL_ECHOED], 0, load_id);
			return TRUE;
		}
	}
	g_array_append_val(self->echoes, echo);
	g_signal_emit(self, signals[SIGNAL_ECHOED], 0, load_id);
	return TRUE;
}

GPtrArray *
lf_dungeon_sense_get_echoes(LfDungeonSense *self)
{
	g_return_val_if_fail(LF_IS_DUNGEON_SENSE(self), NULL);
	return copy_marks(self->echoes, sizeof(Echo));
}

gchar *
lf_dungeon_sense_describe_echo(
	LfDungeonSense *self,
	LfSession      *session
){
	static const gchar *const directions[8] = {
		"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"
	};
	const Echo *nearest;
	gfloat feet[3];
	gfloat best;
	gfloat bearing;
	gfloat heading;
	gfloat rise;
	guint i;

	g_return_val_if_fail(LF_IS_DUNGEON_SENSE(self), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	lf_session_get_player_position(session, feet);
	nearest = NULL;
	best = G_MAXFLOAT;
	for (i = 0; i < self->echoes->len; i++) {
		const Echo *echo;
		gfloat d;

		echo = &g_array_index(self->echoes, Echo, i);
		d = distance3(feet, echo->mark.position);
		if (d < best) {
			best = d;
			nearest = echo;
		}
	}
	if (nearest == NULL)
		return NULL;
	if (best < 2.0f)
		return g_strdup("Something moved right here.");
	/* the HUD compass's convention: a bearing of the look yaw's kind */
	bearing = atan2f(nearest->mark.position[0] - feet[0], nearest->mark.position[2] - feet[2]) *
	          180.0f / (gfloat)G_PI;
	heading = lf_ui_hud_heading_from_yaw(bearing);
	rise = nearest->mark.position[1] - feet[1];
	return g_strdup_printf("Something moved %d m to the %s%s.", (gint)lroundf(best),
	                       directions[(guint)lroundf(heading / 45.0f) % 8],
	                       rise > 3.0f ? ", above" : (rise < -3.0f ? ", below" : ""));
}

void
lf_dungeon_sense_clear(
	LfDungeonSense *self,
	gboolean        cooldown
){
	g_return_if_fail(LF_IS_DUNGEON_SENSE(self));

	g_array_set_size(self->marks, 0);
	g_array_set_size(self->echoes, 0);
	self->reveal_left = 0.0;
	if (cooldown)
		self->cooldown_left = 0.0;
}

/* --- attached to a session --- */

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfDungeonSense *self;

	self = LF_DUNGEON_SENSE(user_data);
	lf_dungeon_sense_update(self, self->session, lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

/* every link after the first of a chain is something the chain moved */
static gboolean
on_action_triggered(
	LfHookEvent *event,
	gpointer     user_data
){
	LfDungeonSense *self;

	self = LF_DUNGEON_SENSE(user_data);
	if (self->session == NULL || !config_bool(self, "explore-lever-echo") ||
	    lf_hook_event_get_int(event, "chain-index", 0) < 1)
		return FALSE;
	lf_dungeon_sense_echo(self, self->session, (guint64)lf_hook_event_get_int(event, "load-id", 0));
	return FALSE;
}

static gboolean
on_space_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_dungeon_sense_clear(LF_DUNGEON_SENSE(user_data), FALSE);
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_dungeon_sense_clear(LF_DUNGEON_SENSE(user_data), TRUE);
	return FALSE;
}

LfDungeonSense *
lf_dungeon_sense_attach(LfSession *session)
{
	LfDungeonSense *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_dungeon_sense_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_dungeon_sense_new(lf_session_get_config(session));
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), SENSE_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", SENSE_HOOK_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, self->owner, on_post_update,
		                         self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_ACTION_TRIGGERED, self->owner,
		                         on_action_triggered, self, NULL, LF_HOOK_PRIORITY_LATE);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_SPACE_CHANGED, self->owner, on_space_changed,
		                         self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, self->owner, on_space_changed, self,
		                         NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner, on_new_game, self,
		                         NULL, 0);
	}
	return self;
}

LfDungeonSense *
lf_dungeon_sense_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfDungeonSense *)g_object_get_data(G_OBJECT(session), SENSE_DATA_KEY);
}

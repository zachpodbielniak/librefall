/*
 * lf-action-system.c - RDB action chains and action doors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U2.5 (interaction).  Ports Daggerfall Unity's DaggerfallAction
 * (Receive, Play, IsPlaying, the action delegates) and
 * DaggerfallActionDoor (ToggleDoor, Open, Close, AttemptBash).
 *
 * Daggerfall Unity: Copyright (C) 2009-2023 Daggerfall Workshop,
 * MIT License (http://www.opensource.org/licenses/mit-license.php).
 * Original author Gavin Clayton, contributors Lypyl, Allofich and
 * others; see docs/licenses.org.
 *
 * Design: every object the system touched has an LfActionEntry with
 * two independent animation phases in [0, 1]: the action move (start
 * pose 0 .. end pose 1) and the door swing (closed 0 .. open 1).  The
 * object's transform is always recomputed from its start transform and
 * both phases, so repeated moves never accumulate float error.  iTween
 * in DFU is linear; so are the phases here.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* Daggerfall Unity's ActionState */
typedef enum {
	LF_ACTION_STATE_START,
	LF_ACTION_STATE_PLAYING_FORWARD,
	LF_ACTION_STATE_PLAYING_REVERSE,
	LF_ACTION_STATE_END
} LfActionState;

/* per-object animation and bookkeeping */
typedef struct {
	LfSceneObject *object;            /* owned */
	LfActionState  action_state;
	gfloat         action_phase;      /* 0 start pose, 1 end pose */
	LfActionState  door_state;
	gfloat         door_phase;        /* 0 closed, 1 open */
	guint          activation_count;
	gboolean       door_detached;     /* removed from the collision world while open */
} LfActionEntry;

/* one swing that ended during an update, reported after the loop */
typedef struct {
	LfSceneObject *object;            /* owned */
	gboolean       open;
} LfDoorFinished;

struct _LfActionSystem {
	GObject           parent_instance;

	LfHookBus        *hooks;          /* owned */
	LfWorld          *world;          /* owned, nullable */
	LfScene          *scene;          /* owned, nullable */
	LfCollisionWorld *collision;      /* owned, nullable */
	gulong            space_handler;  /* on world, 0 without one */

	GPtrArray        *entries;        /* LfActionEntry *, insertion order */
	GHashTable       *by_object;      /* LfSceneObject * -> LfActionEntry * (borrowed) */
};

G_DEFINE_FINAL_TYPE(LfActionSystem, lf_action_system, G_TYPE_OBJECT)

G_DEFINE_ENUM_TYPE(LfActionTrigger, lf_action_trigger,
	G_DEFINE_ENUM_VALUE(LF_ACTION_TRIGGER_ACTION_OBJECT, "action-object"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_TRIGGER_DIRECT, "direct"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_TRIGGER_WALK_ON, "walk-on"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_TRIGGER_WALK_INTO, "walk-into"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_TRIGGER_ATTACK, "attack"),
	G_DEFINE_ENUM_VALUE(LF_ACTION_TRIGGER_DOOR, "door"))

enum {
	SIGNAL_MESSAGE,
	SIGNAL_TELEPORT_PLAYER,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* player-facing texts (librefall's own wording) */
#define LF_ACTION_TEXT_LOCKED        "This door is locked."
#define LF_ACTION_TEXT_MAGICALLY_HELD "This door is held shut by magic."

static void
entry_free(gpointer data)
{
	LfActionEntry *entry;

	entry = (LfActionEntry *)data;
	g_clear_object(&entry->object);
	g_free(entry);
}

/* ---------------------------------------------------------------- */
/* transform helpers                                                */
/* ---------------------------------------------------------------- */

/* a pure translation */
static void
transform_translation(
	const gfloat *offset,
	LfTransform  *out
){
	lf_transform_identity(out);
	out->m[12] = offset[0];
	out->m[13] = offset[1];
	out->m[14] = offset[2];
}

/*
 * transform_axis_angle:
 * Right-handed rotation of @degrees about the unit @axis (Rodrigues),
 * column-major like LfTransform.  A zero axis gives the identity.
 */
static void
transform_axis_angle(
	const gfloat *axis,
	gfloat        degrees,
	LfTransform  *out
){
	gdouble x;
	gdouble y;
	gdouble z;
	gdouble len;
	gdouble rad;
	gdouble c;
	gdouble s;
	gdouble t;

	lf_transform_identity(out);
	x = (gdouble)axis[0];
	y = (gdouble)axis[1];
	z = (gdouble)axis[2];
	len = sqrt(x * x + y * y + z * z);
	if (len < 1e-9)
		return;
	x /= len;
	y /= len;
	z /= len;

	rad = (gdouble)degrees * G_PI / 180.0;
	c = cos(rad);
	s = sin(rad);
	t = 1.0 - c;

	/* column 0 */
	out->m[0] = (gfloat)(t * x * x + c);
	out->m[1] = (gfloat)(t * x * y + s * z);
	out->m[2] = (gfloat)(t * x * z - s * y);
	/* column 1 */
	out->m[4] = (gfloat)(t * x * y - s * z);
	out->m[5] = (gfloat)(t * y * y + c);
	out->m[6] = (gfloat)(t * y * z + s * x);
	/* column 2 */
	out->m[8] = (gfloat)(t * x * z + s * y);
	out->m[9] = (gfloat)(t * y * z - s * x);
	out->m[10] = (gfloat)(t * z * z + c);
}

/*
 * rotate_about:
 * @m = T(pivot) R(axis, degrees) T(-pivot) @m: turns a placement about
 * a world-space pivot.
 */
static void
rotate_about(
	LfTransform  *m,
	const gfloat *pivot,
	const gfloat *axis,
	gfloat        degrees
){
	LfTransform rot;
	LfTransform to;
	LfTransform back;
	gfloat neg[3];

	neg[0] = -pivot[0];
	neg[1] = -pivot[1];
	neg[2] = -pivot[2];
	transform_axis_angle(axis, degrees, &rot);
	transform_translation(pivot, &to);
	transform_translation(neg, &back);
	lf_transform_multiply(&back, m, m);
	lf_transform_multiply(&rot, m, m);
	lf_transform_multiply(&to, m, m);
}

/* ---------------------------------------------------------------- */
/* action records                                                   */
/* ---------------------------------------------------------------- */

static gboolean
kind_is_translation(LfActionKind kind)
{
	switch (kind) {
	case LF_ACTION_KIND_TRANSLATION:
	case LF_ACTION_KIND_POSITIVE_X:
	case LF_ACTION_KIND_NEGATIVE_X:
	case LF_ACTION_KIND_POSITIVE_Y:
	case LF_ACTION_KIND_NEGATIVE_Y:
	case LF_ACTION_KIND_POSITIVE_Z:
	case LF_ACTION_KIND_NEGATIVE_Z:
		return TRUE;
	default:
		return FALSE;
	}
}

static gboolean
kind_is_move(LfActionKind kind)
{
	return kind_is_translation(kind) || kind == LF_ACTION_KIND_ROTATION;
}

/*
 * action_axis:
 * The record's axis, or for the axis-named moves with a zero axis the
 * engine direction of DFU's GetTranslationActionVector after the
 * Unity -> engine Z mirror (PositiveX: Unity -X; PositiveZ: Unity -Z,
 * i.e. engine +Z).
 */
static void
action_axis(
	const LfSceneObjectAction *action,
	gfloat                    *out
){
	out[0] = action->axis[0];
	out[1] = action->axis[1];
	out[2] = action->axis[2];
	if (out[0] != 0.0f || out[1] != 0.0f || out[2] != 0.0f)
		return;

	switch (action->kind) {
	case LF_ACTION_KIND_POSITIVE_X:
		out[0] = -1.0f;
		break;
	case LF_ACTION_KIND_NEGATIVE_X:
		out[0] = 1.0f;
		break;
	case LF_ACTION_KIND_POSITIVE_Y:
		out[1] = 1.0f;
		break;
	case LF_ACTION_KIND_NEGATIVE_Y:
		out[1] = -1.0f;
		break;
	case LF_ACTION_KIND_POSITIVE_Z:
		out[2] = 1.0f;
		break;
	case LF_ACTION_KIND_NEGATIVE_Z:
		out[2] = -1.0f;
		break;
	default:
		break;
	}
}

/* seconds a move takes; DFU forces 50 classic ticks on the axis-named moves */
static gfloat
action_duration(const LfSceneObjectAction *action)
{
	if (action->duration > 0.0f)
		return action->duration;
	if (kind_is_translation(action->kind) &&
	    action->kind != LF_ACTION_KIND_TRANSLATION)
		return LF_ACTION_AXIS_MOVE_DURATION;
	return 0.0f;
}

/* door swing parameters with the contract defaults for unset fields */
static gfloat
door_angle(const LfSceneObjectDoor *door)
{
	return door->open_angle != 0.0f ? door->open_angle : LF_ACTION_DOOR_OPEN_ANGLE;
}

static gfloat
door_duration(const LfSceneObjectDoor *door)
{
	return door->open_duration > 0.0f ? door->open_duration : LF_ACTION_DOOR_OPEN_DURATION;
}

/*
 * apply_pose:
 * Recomputes @entry's object transform from its start transform: the
 * door swing about the hinge first (the hinge is a start-pose point),
 * then the action move.
 */
static void
apply_pose(LfActionEntry *entry)
{
	LfTransform m;
	const LfSceneObjectDoor *door;
	const LfSceneObjectAction *action;
	gfloat pivot[3];
	gfloat axis[3];
	gfloat offset[3];
	gfloat up[3];
	LfTransform shift;

	lf_scene_object_get_start_transform(entry->object, &m);

	/* door swing: open_angle about +Y through the hinge */
	door = lf_scene_object_get_door(entry->object);
	if (door != NULL && entry->door_phase > 0.0f) {
		pivot[0] = door->hinge[0];
		pivot[1] = door->hinge[1];
		pivot[2] = door->hinge[2];
		if (pivot[0] == 0.0f && pivot[1] == 0.0f && pivot[2] == 0.0f) {
			pivot[0] = m.m[12];
			pivot[1] = m.m[13];
			pivot[2] = m.m[14];
		}
		up[0] = 0.0f;
		up[1] = 1.0f;
		up[2] = 0.0f;
		rotate_about(&m, pivot, up, door_angle(door) * entry->door_phase);
	}

	/* action move */
	action = lf_scene_object_get_action(entry->object);
	if (action != NULL && kind_is_move(action->kind) && entry->action_phase > 0.0f) {
		action_axis(action, axis);
		if (action->kind == LF_ACTION_KIND_ROTATION) {
			lf_scene_object_get_start_transform(entry->object, &shift);
			pivot[0] = shift.m[12];
			pivot[1] = shift.m[13];
			pivot[2] = shift.m[14];
			rotate_about(&m, pivot, axis,
				(gfloat)action->magnitude * 360.0f / LF_ACTION_ANGLE_UNITS *
				entry->action_phase);
		} else {
			offset[0] = axis[0] * (gfloat)action->magnitude * LF_WORLD_SCALE * entry->action_phase;
			offset[1] = axis[1] * (gfloat)action->magnitude * LF_WORLD_SCALE * entry->action_phase;
			offset[2] = axis[2] * (gfloat)action->magnitude * LF_WORLD_SCALE * entry->action_phase;
			transform_translation(offset, &shift);
			lf_transform_multiply(&shift, &m, &m);
		}
	}

	lf_scene_object_set_transform(entry->object, &m);
}

/* ---------------------------------------------------------------- */
/* entries                                                          */
/* ---------------------------------------------------------------- */

static LfActionEntry *
entry_lookup(
	LfActionSystem *self,
	LfSceneObject  *object
){
	return (LfActionEntry *)g_hash_table_lookup(self->by_object, object);
}

/*
 * entry_get:
 * The object's entry, created on first use.  A door already flagged
 * open by its builder starts in the end state (its transform is left
 * as built until it moves).
 */
static LfActionEntry *
entry_get(
	LfActionSystem *self,
	LfSceneObject  *object
){
	LfActionEntry *entry;

	entry = entry_lookup(self, object);
	if (entry != NULL)
		return entry;

	entry = g_new0(LfActionEntry, 1);
	entry->object = (LfSceneObject *)g_object_ref(object);
	entry->action_state = LF_ACTION_STATE_START;
	entry->door_state = LF_ACTION_STATE_START;
	if (lf_scene_object_get_open(object)) {
		entry->door_state = LF_ACTION_STATE_END;
		entry->door_phase = 1.0f;
	}
	g_ptr_array_add(self->entries, entry);
	g_hash_table_insert(self->by_object, object, entry);
	return entry;
}

static gboolean
state_is_playing(LfActionState state)
{
	return state == LF_ACTION_STATE_PLAYING_FORWARD ||
	       state == LF_ACTION_STATE_PLAYING_REVERSE;
}

static gboolean
entry_is_moving(const LfActionEntry *entry)
{
	return entry != NULL &&
	       (state_is_playing(entry->action_state) || state_is_playing(entry->door_state));
}

/*
 * chain_is_playing:
 * DFU's IsPlaying: the action move of this object or of any object
 * after it in its chain is playing.  A door swing does not count (in
 * DFU the door and the action keep separate states).  Bounded by
 * LF_ACTION_CHAIN_MAX against cyclic links.
 */
static gboolean
chain_is_playing(
	LfActionSystem *self,
	LfSceneObject  *object
){
	LfSceneObject *cur;
	LfActionEntry *entry;
	const LfSceneObjectAction *action;
	guint i;

	cur = object;
	for (i = 0; cur != NULL && i < (guint)LF_ACTION_CHAIN_MAX; i++) {
		entry = entry_lookup(self, cur);
		if (entry != NULL && state_is_playing(entry->action_state))
			return TRUE;
		action = lf_scene_object_get_action(cur);
		if (action == NULL || action->next_load_id == LF_SCENE_OBJECT_LOAD_ID_NONE)
			return FALSE;
		cur = lf_action_system_find_object(self, action->next_load_id);
		if (cur == object)
			return FALSE;
	}
	return FALSE;
}

/* ---------------------------------------------------------------- */
/* collision                                                        */
/* ---------------------------------------------------------------- */

/* a door leaves the collision world while it is open (DFU MakeTrigger) */
static void
door_detach(
	LfActionSystem *self,
	LfActionEntry  *entry
){
	if (entry->door_detached || self->collision == NULL)
		return;
	entry->door_detached = lf_collision_world_remove_object(self->collision, entry->object);
}

static void
door_attach(
	LfActionSystem *self,
	LfActionEntry  *entry
){
	g_autoptr(GError) error = NULL;

	if (!entry->door_detached)
		return;
	entry->door_detached = FALSE;
	if (self->collision == NULL)
		return;
	if (!lf_collision_world_add_object(self->collision, entry->object, &error))
		g_warning("action system: door %" G_GUINT64_FORMAT " lost its collision: %s",
		          lf_scene_object_get_load_id(entry->object), error->message);
}

/* ---------------------------------------------------------------- */
/* hooks and messages                                               */
/* ---------------------------------------------------------------- */

static void
post_message(
	LfActionSystem *self,
	const gchar    *text
){
	g_signal_emit(self, signals[SIGNAL_MESSAGE], 0, text);
}

static void
event_set_position(
	LfHookEvent   *event,
	LfSceneObject *object
){
	gfloat pos[3];

	lf_scene_object_get_position(object, pos);
	lf_hook_event_set_double(event, "x", (gdouble)pos[0]);
	lf_hook_event_set_double(event, "y", (gdouble)pos[1]);
	lf_hook_event_set_double(event, "z", (gdouble)pos[2]);
}

/* LF_HOOK_ACTION_TRIGGERED for one chain link */
static void
emit_action_triggered(
	LfActionSystem            *self,
	LfSceneObject             *object,
	const LfSceneObjectAction *action,
	guint                      chain_index
){
	g_autoptr(LfHookEvent) event = NULL;
	const gchar *nick;

	if (self->hooks == NULL)
		return;
	nick = lf_enum_to_nick(LF_TYPE_ACTION_KIND, (gint)action->kind);
	event = lf_hook_event_new(LF_HOOK_ACTION_TRIGGERED);
	lf_hook_event_set_int(event, "load-id", (gint64)lf_scene_object_get_load_id(object));
	lf_hook_event_set_string(event, "action", nick != NULL ? nick : "none");
	lf_hook_event_set_int(event, "model-id", (gint64)lf_scene_object_get_model_id(object));
	lf_hook_event_set_int(event, "chain-index", (gint64)chain_index);
	lf_hook_event_set_int(event, "magnitude", (gint64)action->magnitude);
	lf_hook_event_set_int(event, "index", (gint64)action->sound_index);
	event_set_position(event, object);
	lf_hook_event_set_subject(event, object);
	lf_hook_bus_emit(self->hooks, event);
}

/* LF_HOOK_DOOR_OPENED once a swing finished */
static void
emit_door_opened(
	LfActionSystem *self,
	LfSceneObject  *door,
	gboolean        open
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->hooks == NULL)
		return;
	event = lf_hook_event_new(LF_HOOK_DOOR_OPENED);
	lf_hook_event_set_int(event, "load-id", (gint64)lf_scene_object_get_load_id(door));
	lf_hook_event_set_boolean(event, "open", open);
	lf_hook_event_set_int(event, "lock-level", (gint64)lf_action_system_get_door_lock(self, door));
	event_set_position(event, door);
	lf_hook_event_set_subject(event, door);
	lf_hook_bus_emit(self->hooks, event);
}

/* ---------------------------------------------------------------- */
/* doors                                                            */
/* ---------------------------------------------------------------- */

static void
door_set_lock(
	LfSceneObject *door,
	gint           lock_level
){
	LfSceneObjectDoor record;
	const LfSceneObjectDoor *current;

	current = lf_scene_object_get_door(door);
	if (current == NULL)
		return;
	record = *current;
	record.lock_level = lock_level < 0 ? 0 : lock_level;
	lf_scene_object_set_door(door, &record);
}

/*
 * door_start_open:
 * DFU DaggerfallActionDoor.Open after its lock check: unlocks, leaves
 * the collision world and swings forward.
 */
static void
door_start_open(
	LfActionSystem *self,
	LfActionEntry  *entry
){
	door_set_lock(entry->object, 0);
	door_detach(self, entry);
	entry->door_state = LF_ACTION_STATE_PLAYING_FORWARD;
}

/* DFU Close: swings back; collision returns once fully closed */
static void
door_start_close(LfActionEntry *entry)
{
	entry->door_state = LF_ACTION_STATE_PLAYING_REVERSE;
	lf_scene_object_set_open(entry->object, FALSE);
}

static gboolean
door_is_open_state(const LfActionEntry *entry)
{
	return entry->door_state == LF_ACTION_STATE_END;
}

/*
 * door_toggle:
 * DFU ToggleDoor.  @check_lock is the player path (locked doors refuse
 * to open); @by_player also sends the door's own action a door trigger
 * (ExecuteActionOnToggle).  Returns TRUE when the door started moving.
 */
static gboolean
door_toggle(
	LfActionSystem  *self,
	LfSceneObject   *door,
	gboolean         check_lock,
	gboolean         by_player,
	GError         **error
){
	LfActionEntry *entry;
	gint lock;

	entry = entry_get(self, door);
	if (entry_is_moving(entry))
		return FALSE;

	if (door_is_open_state(entry)) {
		door_start_close(entry);
	} else {
		lock = lf_action_system_get_door_lock(self, door);
		if (check_lock && lock > 0) {
			post_message(self, lock >= LF_ACTION_DOOR_MAGIC_LOCK ?
			             LF_ACTION_TEXT_MAGICALLY_HELD : LF_ACTION_TEXT_LOCKED);
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
			            "door %" G_GUINT64_FORMAT " is locked (lock level %d)",
			            lf_scene_object_get_load_id(door), lock);
			return FALSE;
		}
		door_start_open(self, entry);
	}

	/* the door's own action hears about it (doors carrying DoorText etc.) */
	if (by_player && lf_scene_object_get_action(door) != NULL)
		lf_action_system_receive(self, door, LF_ACTION_TRIGGER_DOOR, NULL);
	return TRUE;
}

/* ---------------------------------------------------------------- */
/* action delegates (DFU DaggerfallAction.actionFunctions)          */
/* ---------------------------------------------------------------- */

/* 1-8: Move.  Start -> forward, End -> reverse, moving -> nothing */
static void
run_move(
	LfActionSystem *self,
	LfActionEntry  *entry
){
	(void)self;

	if (entry->action_state == LF_ACTION_STATE_START)
		entry->action_state = LF_ACTION_STATE_PLAYING_FORWARD;
	else if (entry->action_state == LF_ACTION_STATE_END)
		entry->action_state = LF_ACTION_STATE_PLAYING_REVERSE;
}

/* 14: Teleport the player to the next object's position and heading */
static void
run_teleport(
	LfActionSystem            *self,
	const LfSceneObjectAction *action
){
	LfSceneObject *target;
	LfTransform m;
	gdouble yaw;

	if (action->next_load_id == LF_SCENE_OBJECT_LOAD_ID_NONE)
		return;
	target = lf_action_system_find_object(self, action->next_load_id);
	if (target == NULL) {
		g_debug("action system: teleport target %" G_GUINT64_FORMAT " not found",
		        action->next_load_id);
		return;
	}
	lf_scene_object_get_transform(target, &m);
	/* forward (+Z) of the target's placement; yaw 0 = +Z, 90 = +X */
	yaw = atan2((gdouble)m.m[8], (gdouble)m.m[10]) * 180.0 / G_PI;
	g_signal_emit(self, signals[SIGNAL_TELEPORT_PLAYER], 0,
	              (gdouble)m.m[12], (gdouble)m.m[13], (gdouble)m.m[14], yaw);
}

/*
 * run_door_action:
 * 16-20 act on the object itself when it is an action door (in DFU the
 * DaggerfallActionDoor sits on the same GameObject as the action).
 */
static void
run_door_action(
	LfActionSystem *self,
	LfSceneObject  *object,
	LfActionKind    kind
){
	const LfSceneObjectDoor *door;
	LfActionEntry *entry;

	door = lf_scene_object_get_door(object);
	if (door == NULL) {
		g_debug("action system: %s on %" G_GUINT64_FORMAT " which is no door",
		        lf_enum_to_nick(LF_TYPE_ACTION_KIND, (gint)kind),
		        lf_scene_object_get_load_id(object));
		return;
	}
	entry = entry_get(self, object);

	switch (kind) {
	case LF_ACTION_KIND_LOCK_DOOR:
		if (door->lock_level <= 0)
			door_set_lock(object, LF_ACTION_DOOR_ACTION_LOCK);
		break;
	case LF_ACTION_KIND_UNLOCK_DOOR:
		door_set_lock(object, 0);
		break;
	case LF_ACTION_KIND_OPEN_DOOR:
		/* unlock and open unless open or moving */
		if (door_is_open_state(entry) || entry_is_moving(entry))
			break;
		door_set_lock(object, 0);
		door_start_open(self, entry);
		break;
	case LF_ACTION_KIND_CLOSE_DOOR:
		/* close and relock to the built lock level */
		if (!door_is_open_state(entry))
			break;
		door_start_close(entry);
		door_set_lock(object, door->start_lock_level);
		break;
	default:
		break;
	}
}

/*
 * run_link:
 * One object's own action (DFU Play without ActivateNext): counts the
 * activation, emits LF_HOOK_ACTION_TRIGGERED and runs the delegate.
 * Kinds without M2 behaviour (spells, damage, text, dialogue, global
 * variables) only emit the hook.
 */
static void
run_link(
	LfActionSystem *self,
	LfSceneObject  *object,
	guint           chain_index
){
	const LfSceneObjectAction *action;
	LfActionEntry *entry;
	LfSceneObjectAction copy;

	action = lf_scene_object_get_action(object);
	if (action == NULL)
		return;
	/* hook handlers may replace the record; work on a copy */
	copy = *action;
	entry = entry_get(self, object);
	entry->activation_count++;

	if (kind_is_move(copy.kind)) {
		run_move(self, entry);
	} else {
		switch (copy.kind) {
		case LF_ACTION_KIND_TELEPORT:
			run_teleport(self, &copy);
			break;
		case LF_ACTION_KIND_LOCK_DOOR:
		case LF_ACTION_KIND_UNLOCK_DOOR:
		case LF_ACTION_KIND_OPEN_DOOR:
		case LF_ACTION_KIND_CLOSE_DOOR:
			run_door_action(self, object, copy.kind);
			break;
		default:
			break;
		}
	}

	emit_action_triggered(self, object, &copy, chain_index);
}

/*
 * run_chain:
 * DFU Play/ActivateNext/Receive(ActionObject) unrolled.  DFU checks
 * every next link's IsPlaying before any delegate of the chain runs
 * (ActivateNext comes first in Play), so the links are collected first
 * and run afterwards, in chain order.  Collection stops at a link
 * whose own chain is playing, after a text-input action (it would
 * continue after a right answer), at a missing or repeated object or
 * after LF_ACTION_CHAIN_MAX links.
 */
static void
run_chain(
	LfActionSystem *self,
	LfSceneObject  *first
){
	g_autoptr(GPtrArray) links = NULL;
	LfSceneObject *cur;
	LfSceneObject *next;
	const LfSceneObjectAction *action;
	guint i;

	links = g_ptr_array_new_with_free_func(g_object_unref);
	cur = first;
	while (cur != NULL && links->len < (guint)LF_ACTION_CHAIN_MAX) {
		action = lf_scene_object_get_action(cur);
		if (action == NULL)
			break;
		if (links->len > 0 && chain_is_playing(self, cur))
			break;
		g_ptr_array_add(links, g_object_ref(cur));
		if (action->kind == LF_ACTION_KIND_SHOW_TEXT_WITH_INPUT ||
		    action->next_load_id == LF_SCENE_OBJECT_LOAD_ID_NONE)
			break;
		next = lf_action_system_find_object(self, action->next_load_id);
		if (next == NULL)
			g_debug("action system: next object %" G_GUINT64_FORMAT " not found",
			        action->next_load_id);
		if (next != NULL && g_ptr_array_find(links, next, NULL))
			break;
		cur = next;
	}

	for (i = 0; i < links->len; i++)
		run_link(self, (LfSceneObject *)g_ptr_array_index(links, i), i);
}

/* DFU Receive's trigger flag switch */
static gboolean
flags_accept(
	guint           flags,
	LfActionTrigger trigger
){
	if (trigger == LF_ACTION_TRIGGER_ACTION_OBJECT)
		return TRUE;

	switch (flags) {
	case LF_ACTION_TRIGGER_FLAG_NONE:
		return FALSE;
	case LF_ACTION_TRIGGER_FLAG_WALK_ON:
		return trigger == LF_ACTION_TRIGGER_WALK_ON;
	case LF_ACTION_TRIGGER_FLAG_DIRECT:
	case LF_ACTION_TRIGGER_FLAG_DIRECT6:
		return trigger == LF_ACTION_TRIGGER_DIRECT;
	case LF_ACTION_TRIGGER_FLAG_WALK_INTO:
		return trigger == LF_ACTION_TRIGGER_WALK_INTO;
	case LF_ACTION_TRIGGER_FLAG_ATTACK:
		return trigger == LF_ACTION_TRIGGER_ATTACK;
	case LF_ACTION_TRIGGER_FLAG_MULTI:
		return trigger == LF_ACTION_TRIGGER_DIRECT ||
		       trigger == LF_ACTION_TRIGGER_ATTACK ||
		       trigger == LF_ACTION_TRIGGER_WALK_INTO;
	case LF_ACTION_TRIGGER_FLAG_WALK_ON9:
		return trigger == LF_ACTION_TRIGGER_DIRECT ||
		       trigger == LF_ACTION_TRIGGER_WALK_INTO;
	case LF_ACTION_TRIGGER_FLAG_DOOR:
		return trigger == LF_ACTION_TRIGGER_DOOR;
	default:
		return FALSE;
	}
}

/* ---------------------------------------------------------------- */
/* GObject                                                          */
/* ---------------------------------------------------------------- */

static void
lf_action_system_dispose(GObject *object)
{
	LfActionSystem *self;

	self = LF_ACTION_SYSTEM(object);
	if (self->world != NULL && self->space_handler != 0)
		g_signal_handler_disconnect(self->world, self->space_handler);
	self->space_handler = 0;
	if (self->by_object != NULL)
		g_hash_table_remove_all(self->by_object);
	if (self->entries != NULL)
		g_ptr_array_set_size(self->entries, 0);
	g_clear_object(&self->collision);
	g_clear_object(&self->scene);
	g_clear_object(&self->world);
	g_clear_object(&self->hooks);

	G_OBJECT_CLASS(lf_action_system_parent_class)->dispose(object);
}

static void
lf_action_system_finalize(GObject *object)
{
	LfActionSystem *self;

	self = LF_ACTION_SYSTEM(object);
	g_clear_pointer(&self->by_object, g_hash_table_unref);
	g_clear_pointer(&self->entries, g_ptr_array_unref);

	G_OBJECT_CLASS(lf_action_system_parent_class)->finalize(object);
}

static void
lf_action_system_class_init(LfActionSystemClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_action_system_dispose;
	object_class->finalize = lf_action_system_finalize;

	/* documented in the header (LfActionSystem::message) */
	signals[SIGNAL_MESSAGE] = g_signal_new("message",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, G_TYPE_STRING);

	/* documented in the header (LfActionSystem::teleport-player) */
	signals[SIGNAL_TELEPORT_PLAYER] = g_signal_new("teleport-player",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 4, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
}

static void
lf_action_system_init(LfActionSystem *self)
{
	self->entries = g_ptr_array_new_with_free_func(entry_free);
	self->by_object = g_hash_table_new(g_direct_hash, g_direct_equal);
}

/* follows the world: a new space brings a new scene, same collision world */
static void
on_space_changed(
	LfWorld  *world,
	gint      space,
	gint      previous,
	gpointer  user_data
){
	LfActionSystem *self;

	(void)space;
	(void)previous;
	self = LF_ACTION_SYSTEM(user_data);
	lf_action_system_set_scene(self, lf_world_get_scene(world));
	lf_action_system_set_collision_world(self, lf_world_get_collision(world));
}

/*
 * lf_action_system_new:
 * With a world, takes its current scene and collision and follows
 * space-changed (the handler dies with the system).
 */
LfActionSystem *
lf_action_system_new(
	LfHookBus *hooks,
	LfWorld   *world
){
	LfActionSystem *self;

	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(world == NULL || LF_IS_WORLD(world), NULL);

	self = (LfActionSystem *)g_object_new(LF_TYPE_ACTION_SYSTEM, NULL);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	if (world != NULL) {
		self->world = (LfWorld *)g_object_ref(world);
		self->space_handler = g_signal_connect_object(world, "space-changed",
			G_CALLBACK(on_space_changed), self, G_CONNECT_DEFAULT);
		lf_action_system_set_scene(self, lf_world_get_scene(world));
		lf_action_system_set_collision_world(self, lf_world_get_collision(world));
	}
	return self;
}

/* resets, then switches scene */
void
lf_action_system_set_scene(
	LfActionSystem *self,
	LfScene        *scene
){
	g_return_if_fail(LF_IS_ACTION_SYSTEM(self));
	g_return_if_fail(scene == NULL || LF_IS_SCENE(scene));

	lf_action_system_reset(self);
	g_set_object(&self->scene, scene);
}

void
lf_action_system_set_collision_world(
	LfActionSystem   *self,
	LfCollisionWorld *collision
){
	g_return_if_fail(LF_IS_ACTION_SYSTEM(self));
	g_return_if_fail(collision == NULL || LF_IS_COLLISION_WORLD(collision));

	g_set_object(&self->collision, collision);
}

LfScene *
lf_action_system_get_scene(LfActionSystem *self)
{
	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), NULL);

	return self->scene;
}

LfCollisionWorld *
lf_action_system_get_collision_world(LfActionSystem *self)
{
	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), NULL);

	return self->collision;
}

/* scene first, then the world (exterior pixel scenes) */
LfSceneObject *
lf_action_system_find_object(
	LfActionSystem *self,
	guint64         load_id
){
	LfSceneObject *object;

	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), NULL);

	if (load_id == LF_SCENE_OBJECT_LOAD_ID_NONE)
		return NULL;
	if (self->scene != NULL) {
		object = lf_scene_find_object(self->scene, load_id);
		if (object != NULL)
			return object;
	}
	if (self->world != NULL)
		return lf_world_find_object(self->world, load_id);
	return NULL;
}

gboolean
lf_action_system_accepts(
	LfActionSystem  *self,
	LfSceneObject   *object,
	LfActionTrigger  trigger
){
	const LfSceneObjectAction *action;

	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(object), FALSE);

	action = lf_scene_object_get_action(object);
	if (action == NULL)
		return FALSE;
	return flags_accept(action->trigger_flags, trigger);
}

/* DFU Receive: flag check, playing check, then Play */
gboolean
lf_action_system_receive(
	LfActionSystem   *self,
	LfSceneObject    *object,
	LfActionTrigger   trigger,
	GError          **error
){
	const LfSceneObjectAction *action;

	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(object), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	action = lf_scene_object_get_action(object);
	if (action == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "object %" G_GUINT64_FORMAT " has no action record",
		            lf_scene_object_get_load_id(object));
		return FALSE;
	}
	if (chain_is_playing(self, object))
		return FALSE;
	if (!flags_accept(action->trigger_flags, trigger))
		return FALSE;

	run_chain(self, object);
	return TRUE;
}

/* trigger = receive from an action object; doors without actions toggle */
gboolean
lf_action_system_trigger(
	LfActionSystem  *self,
	LfSceneObject   *object,
	GError         **error
){
	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(object), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (lf_scene_object_get_action(object) != NULL)
		return lf_action_system_receive(self, object, LF_ACTION_TRIGGER_ACTION_OBJECT, error);
	if (lf_scene_object_get_door(object) != NULL)
		return door_toggle(self, object, FALSE, FALSE, error);

	g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
	            "object %" G_GUINT64_FORMAT " has neither an action nor a door",
	            lf_scene_object_get_load_id(object));
	return FALSE;
}

/* the player's toggle (lock check, door trigger to its own action) */
gboolean
lf_action_system_toggle_door(
	LfActionSystem  *self,
	LfSceneObject   *door,
	GError         **error
){
	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(door), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (lf_scene_object_get_door(door) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "object %" G_GUINT64_FORMAT " is not an action door",
		            lf_scene_object_get_load_id(door));
		return FALSE;
	}
	return door_toggle(self, door, TRUE, TRUE, error);
}

/* DFU AttemptBash with the d100 roll injected */
gboolean
lf_action_system_bash_door(
	LfActionSystem  *self,
	LfSceneObject   *door,
	gint             roll,
	GError         **error
){
	LfActionEntry *entry;
	gint lock;

	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(door), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (lf_scene_object_get_door(door) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "object %" G_GUINT64_FORMAT " is not an action door",
		            lf_scene_object_get_load_id(door));
		return FALSE;
	}
	entry = entry_get(self, door);
	if (entry_is_moving(entry))
		return FALSE;
	if (door_is_open_state(entry))
		return door_toggle(self, door, FALSE, TRUE, error);

	lock = lf_action_system_get_door_lock(self, door);
	if (lock >= LF_ACTION_DOOR_MAGIC_LOCK)
		return FALSE;
	/* Dice100.SuccessRoll(chance): roll 1..100 succeeds when roll <= chance */
	if (roll > 20 - lock)
		return FALSE;
	door_set_lock(door, 0);
	return door_toggle(self, door, FALSE, TRUE, error);
}

void
lf_action_system_set_door_lock(
	LfActionSystem *self,
	LfSceneObject  *door,
	gint            lock_level
){
	g_return_if_fail(LF_IS_ACTION_SYSTEM(self));
	g_return_if_fail(LF_IS_SCENE_OBJECT(door));

	door_set_lock(door, lock_level);
}

gint
lf_action_system_get_door_lock(
	LfActionSystem *self,
	LfSceneObject  *door
){
	const LfSceneObjectDoor *record;

	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), 0);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(door), 0);

	record = lf_scene_object_get_door(door);
	if (record == NULL || record->lock_level < 0)
		return 0;
	return record->lock_level;
}

gboolean
lf_action_system_is_open(
	LfActionSystem *self,
	LfSceneObject  *door
){
	LfActionEntry *entry;

	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(door), FALSE);

	entry = entry_lookup(self, door);
	if (entry == NULL)
		return lf_scene_object_get_open(door);
	return door_is_open_state(entry);
}

guint
lf_action_system_get_activation_count(
	LfActionSystem *self,
	LfSceneObject  *object
){
	LfActionEntry *entry;

	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), 0);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(object), 0);

	entry = entry_lookup(self, object);
	return entry != NULL ? entry->activation_count : 0;
}

gboolean
lf_action_system_is_moving(
	LfActionSystem *self,
	LfSceneObject  *object
){
	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(object), FALSE);

	return entry_is_moving(entry_lookup(self, object));
}

guint
lf_action_system_get_moving_count(LfActionSystem *self)
{
	guint i;
	guint n;

	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), 0);

	n = 0;
	for (i = 0; i < self->entries->len; i++)
		if (entry_is_moving((LfActionEntry *)g_ptr_array_index(self->entries, i)))
			n++;
	return n;
}

/*
 * advance_phase:
 * Moves a phase towards its target at 1 / @duration per second; a
 * zero duration jumps.  Returns TRUE when the target was reached.
 */
static gboolean
advance_phase(
	LfActionState *state,
	gfloat        *phase,
	gfloat         duration,
	gfloat         delta
){
	gfloat step;

	step = duration > 0.0f ? delta / duration : 1.0f;
	if (*state == LF_ACTION_STATE_PLAYING_FORWARD) {
		*phase += step;
		if (*phase >= 1.0f) {
			*phase = 1.0f;
			*state = LF_ACTION_STATE_END;
			return TRUE;
		}
	} else if (*state == LF_ACTION_STATE_PLAYING_REVERSE) {
		*phase -= step;
		if (*phase <= 0.0f) {
			*phase = 0.0f;
			*state = LF_ACTION_STATE_START;
			return TRUE;
		}
	}
	return FALSE;
}

static void
door_finished_free(gpointer data)
{
	LfDoorFinished *finished;

	finished = (LfDoorFinished *)data;
	g_clear_object(&finished->object);
	g_free(finished);
}

/*
 * lf_action_system_update:
 * Advances all phases, applies poses, syncs collision.  Door swings that
 * ended are reported after the loop: hook handlers may trigger actions
 * or reset the system, which changes the entry list.
 */
void
lf_action_system_update(
	LfActionSystem *self,
	gfloat          delta
){
	g_autoptr(GPtrArray) finished = NULL;
	LfActionEntry *entry;
	const LfSceneObjectAction *action;
	const LfSceneObjectDoor *door;
	LfDoorFinished *done;
	gboolean moved;
	gboolean ended;
	guint i;

	g_return_if_fail(LF_IS_ACTION_SYSTEM(self));

	if (!(delta >= 0.0f))
		delta = 0.0f;
	finished = g_ptr_array_new_with_free_func(door_finished_free);

	for (i = 0; i < self->entries->len; i++) {
		entry = (LfActionEntry *)g_ptr_array_index(self->entries, i);
		if (!entry_is_moving(entry))
			continue;
		moved = FALSE;

		/* the action move */
		if (state_is_playing(entry->action_state)) {
			action = lf_scene_object_get_action(entry->object);
			if (action == NULL || !kind_is_move(action->kind)) {
				/* record removed under us: settle at the target */
				entry->action_state = entry->action_state == LF_ACTION_STATE_PLAYING_FORWARD ?
					LF_ACTION_STATE_END : LF_ACTION_STATE_START;
			} else {
				advance_phase(&entry->action_state, &entry->action_phase,
				              action_duration(action), delta);
				moved = TRUE;
			}
		}

		/* the door swing */
		if (state_is_playing(entry->door_state)) {
			door = lf_scene_object_get_door(entry->object);
			ended = advance_phase(&entry->door_state, &entry->door_phase,
			                      door != NULL ? door_duration(door) : 0.0f, delta);
			moved = TRUE;
			if (ended) {
				done = g_new0(LfDoorFinished, 1);
				done->object = (LfSceneObject *)g_object_ref(entry->object);
				done->open = entry->door_state == LF_ACTION_STATE_END;
				g_ptr_array_add(finished, done);
				lf_scene_object_set_open(entry->object, done->open);
			}
		}

		if (!moved)
			continue;
		apply_pose(entry);
		if (entry->door_state == LF_ACTION_STATE_START && entry->door_detached)
			door_attach(self, entry);
		else if (!entry->door_detached && self->collision != NULL)
			lf_collision_world_update_object(self->collision, entry->object);
	}

	for (i = 0; i < finished->len; i++) {
		done = (LfDoorFinished *)g_ptr_array_index(finished, i);
		emit_door_opened(self, done->object, done->open);
	}
}

/* forgets every entry; objects keep their transforms */
void
lf_action_system_reset(LfActionSystem *self)
{
	g_return_if_fail(LF_IS_ACTION_SYSTEM(self));

	g_hash_table_remove_all(self->by_object);
	g_ptr_array_set_size(self->entries, 0);
}

/* ------------------------------------------------------------------ */
/* M3 contract (U3.0): persistence stubs, implemented by U3.6           */

GVariant *
lf_action_system_save_state(
	LfActionSystem *self,
	const gchar    *space_key
){
	GVariantDict dict;

	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), NULL);
	(void)space_key;

	g_variant_dict_init(&dict, NULL);
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

gboolean
lf_action_system_restore_state(
	LfActionSystem  *self,
	GVariant        *state,
	const gchar     *space_key,
	GError         **error
){
	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);
	(void)space_key;

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_action_system_restore_state is not implemented yet (M3 unit U3.6)");
	return FALSE;
}

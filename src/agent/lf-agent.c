/*
 * lf-agent.c - the player on autopilot: walking, waypoints, fights, loot, "play itself"
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.7.  The agent is a small state machine run from the
 * session's pre-update hook, late (after the keyboard's input and the
 * scripts' latched input, so its own movement wins while a goal runs):
 *
 *   follow()    the shared walker.  Inside (a dungeon or an interior) it
 *               asks the walk grid for a path through the doors (the
 *               grid's door links, as the quest guidance does) and walks
 *               corner by corner; outside it walks straight and casts
 *               three rays ahead at knee height, turning to the freest
 *               side when the way is blocked.  No progress for a second
 *               counts as stuck: the agent then tries, in turn, to open
 *               what it faces (lf_session_activate()), to jump, to step
 *               aside and to plan again; ten stuck seconds fail the goal.
 *   goals       the walker towards a point, the guidance's waypoint, the
 *               nearest foe (then swings), the nearest body or pile
 *               (then takes everything), the exit door (then goes
 *               through).
 *
 * "Play itself" only listens: a pressed input action ends it, the
 * playing task's end ends it.  The task is cancelled through the
 * session's script scheduler (#LfMacroRunner).
 */

#include "librefall.h"
#include "agent/lf-agent.h"

#include <libregnum.h>

#include <math.h>
#include <string.h>

/* object data key on the session */
#define AGENT_KEY "lf-agent"

/* hook owner of the agent's handlers */
#define AGENT_OWNER "agent"

/* a path corner counts as passed within this many metres (flat) */
#define CORNER_REACHED (0.45f)

/* a goal off the walk grid is approached from the floor within this radius */
#define GOAL_NEAR_RADIUS (2.5f)

/* re-plan a path after this many seconds, or when the goal moved this far */
#define REPLAN_SECONDS (3.0)
#define REPLAN_MOVED   (0.75f)

/* stuck: less than this many metres in STUCK_WINDOW seconds */
#define STUCK_DISTANCE (0.25f)
#define STUCK_WINDOW   (1.0)
#define STUCK_GIVE_UP  (10)

/* how far ahead obstacle rays look outside, and at what height */
#define AVOID_DISTANCE (1.4f)
#define AVOID_HEIGHT   (0.5f)

/* the agent opens a door or the exit within this distance of it */
#define DOOR_REACH (2.0f)

/* a target (person, item, foe) is reached within this distance */
#define TARGET_REACH (1.6f)

/* melee: the agent stops and swings within this distance of a foe */
#define SWING_DISTANCE (LF_MELEE_REACH * 0.8f)

/* how often the fight picks its target, in seconds */
#define RETARGET_SECONDS (0.5)

/* a foe not hurt for this long while out of the swings' reach is given
 * up on (a flyer above, a foe across a gap); one in reach that the
 * swings keep missing gets FOE_GIVE_UP_IN_REACH_SECONDS */
#define FOE_GIVE_UP_SECONDS (20.0)
#define FOE_GIVE_UP_IN_REACH_SECONDS (120.0)

/* a foe higher or lower than this above the feet is out of the swings' reach */
#define FOE_REACH_HEIGHT (1.8f)

/* the loot goal takes from a pile within this distance */
#define LOOT_REACH (1.5f)

G_DEFINE_ENUM_TYPE(LfAgentGoal, lf_agent_goal,
	G_DEFINE_ENUM_VALUE(LF_AGENT_GOAL_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_AGENT_GOAL_POINT, "point"),
	G_DEFINE_ENUM_VALUE(LF_AGENT_GOAL_WAYPOINT, "waypoint"),
	G_DEFINE_ENUM_VALUE(LF_AGENT_GOAL_FIGHT, "fight"),
	G_DEFINE_ENUM_VALUE(LF_AGENT_GOAL_LOOT, "loot"),
	G_DEFINE_ENUM_VALUE(LF_AGENT_GOAL_EXIT, "exit"),
	G_DEFINE_ENUM_VALUE(LF_AGENT_GOAL_TOWN, "town"))

G_DEFINE_ENUM_TYPE(LfAgentStatus, lf_agent_status,
	G_DEFINE_ENUM_VALUE(LF_AGENT_STATUS_IDLE, "idle"),
	G_DEFINE_ENUM_VALUE(LF_AGENT_STATUS_RUNNING, "running"),
	G_DEFINE_ENUM_VALUE(LF_AGENT_STATUS_DONE, "done"),
	G_DEFINE_ENUM_VALUE(LF_AGENT_STATUS_FAILED, "failed"),
	G_DEFINE_ENUM_VALUE(LF_AGENT_STATUS_CANCELLED, "cancelled"))

struct _LfAgent {
	GObject        parent_instance;

	LfSession     *session;        /* weak pointer */
	LfHookBus     *hooks;          /* owned */
	guint          tick_handler;
	guint          input_handler;

	/* --- the goal --- */
	LfAgentGoal    goal;
	LfAgentStatus  status;
	gchar         *message;
	gboolean       run;
	gdouble        timeout;        /* per goal, seconds */
	gdouble        elapsed;        /* in this goal */
	gfloat         target[3];
	gfloat         tolerance;
	guint64        uid;            /* waypoint: the quest run */
	gfloat         radius;         /* fight, loot */
	LfSpace        space;          /* where the goal started or last saw */

	/* --- the walker --- */
	gfloat        *path;           /* owned, 3 floats a corner */
	guint          path_floats;
	guint          path_index;
	gfloat         path_goal[3];
	gdouble        path_age;
	gboolean       path_direct;    /* no grid path: walk straight */
	gfloat         progress_from[3];
	gdouble        progress_time;
	guint          stuck_count;
	gdouble        sidestep;       /* seconds left stepping aside */
	gboolean       jump_next;      /* unstick(): jump on the next step */
	gfloat         sidestep_dir;   /* -1 left, 1 right */

	/* --- fights and loot --- */
	LfEntity      *foe;            /* owned, nullable */
	gdouble        retarget;
	gdouble        foe_time;       /* seconds out of reach since the foe was last hurt */
	gdouble        foe_unhurt;     /* seconds in all since it was last hurt */
	gint           foe_health;     /* its health then */
	GHashTable    *ignored_foes;   /* LfEntity* given up on in this fight */
	guint          swing;
	guint          kills;
	GHashTable    *looted_piles;   /* load ids (guint64*) taken from */
	guint64        pile;           /* the pile walked to, 0 for none */
	guint          looted;

	/* --- play itself --- */
	gboolean       autoplay;
	gchar         *autoplay_owner;
	guint          autoplay_task;
	guint          ending_task;    /* cancelled, its grace step still to run */
	gulong         finished_handler;
	GObject       *scheduler;      /* owned while connected */
};

enum {
	SIGNAL_FINISHED,
	SIGNAL_AUTOPLAY_CHANGED,
	SIGNAL_CONTROL_RELEASED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfAgent, lf_agent, G_TYPE_OBJECT)

/* =========================================================================
 * Small helpers
 * ========================================================================= */

static gfloat
flat_distance(
	const gfloat *a,
	const gfloat *b
){
	return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* the session's world, NULL before it has one */
static LfWorld *
agent_world(LfAgent *self)
{
	return self->session != NULL ? lf_session_get_world(self->session) : NULL;
}

/* lets go of the player's movement */
static void
release_input(LfAgent *self)
{
	if (self->session != NULL)
		lf_session_set_player_input(self->session, NULL);
}

/* forgets the walker's path and its stuck state */
static void
reset_walker(LfAgent *self)
{
	g_clear_pointer(&self->path, g_free);
	self->path_floats = 0;
	self->path_index = 0;
	self->path_age = 0.0;
	self->path_direct = FALSE;
	self->progress_time = 0.0;
	self->stuck_count = 0;
	self->sidestep = 0.0;
	if (self->session != NULL)
		lf_session_get_player_position(self->session, self->progress_from);
}

/* ends the running goal */
static void
finish(
	LfAgent       *self,
	LfAgentStatus  status,
	const gchar   *message
){
	if (self->status != LF_AGENT_STATUS_RUNNING)
		return;
	self->status = status;
	g_free(self->message);
	self->message = g_strdup(message);
	reset_walker(self);
	g_clear_object(&self->foe);
	release_input(self);
	g_debug("agent: %s %s%s%s", lf_enum_to_nick(LF_TYPE_AGENT_GOAL, (gint)self->goal),
	        lf_enum_to_nick(LF_TYPE_AGENT_STATUS, (gint)status),
	        message != NULL ? ": " : "", message != NULL ? message : "");
	g_signal_emit(self, signals[SIGNAL_FINISHED], 0, (gint)status);
}

/* starts a goal: the previous one is cancelled first */
static void
begin(
	LfAgent     *self,
	LfAgentGoal  goal
){
	finish(self, LF_AGENT_STATUS_CANCELLED, "replaced by another goal");
	self->goal = goal;
	self->status = LF_AGENT_STATUS_RUNNING;
	g_clear_pointer(&self->message, g_free);
	self->elapsed = 0.0;
	self->retarget = 0.0;
	self->pile = 0;
	g_hash_table_remove_all(self->ignored_foes);
	reset_walker(self);
	self->space = agent_world(self) != NULL ? lf_world_get_space(agent_world(self)) : LF_SPACE_NONE;
}

/* turns the look from the eye towards @point (yaw and pitch) */
static void
face(
	LfAgent      *self,
	const gfloat *point
){
	LfPlayerMotor *motor;
	gfloat eye[3];
	gdouble dx;
	gdouble dy;
	gdouble dz;

	motor = lf_session_get_player_motor(self->session);
	if (motor != NULL) {
		lf_player_motor_get_eye_position(motor, eye);
	} else {
		lf_session_get_player_position(self->session, eye);
		eye[1] += LF_PLAYER_MOTOR_STANDING_HEIGHT - LF_PLAYER_MOTOR_EYE_OFFSET;
	}
	dx = (gdouble)(point[0] - eye[0]);
	dy = (gdouble)(point[1] - eye[1]);
	dz = (gdouble)(point[2] - eye[2]);
	if (fabs(dx) + fabs(dz) < 1e-4)
		return;
	lf_session_set_player_look(self->session, (gfloat)(atan2(dx, dz) * 180.0 / G_PI),
	                           (gfloat)(atan2(dy, sqrt(dx * dx + dz * dz)) * 180.0 / G_PI));
}

/* walks along the yaw (degrees) this tick, optionally running and jumping */
static void
walk_yaw(
	LfAgent  *self,
	gdouble   yaw,
	gfloat    right,
	gboolean  run,
	gboolean  jump
){
	LfMotorInput input;

	lf_session_set_player_look(self->session, (gfloat)yaw, 0.0f);
	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	input.right = right;
	input.run = run;
	input.jump = jump;
	lf_session_set_player_input(self->session, &input);
}

/* stands still this tick */
static void
stand(LfAgent *self)
{
	LfMotorInput input;

	memset(&input, 0, sizeof(input));
	lf_session_set_player_input(self->session, &input);
}

/* =========================================================================
 * The walker
 * ========================================================================= */

/* the walk grid's door links: action doors the walker opens */
/* what the walk grid's door links ask (door_links()) */
typedef struct {
	LfScene        *scene;
	LfActionSystem *actions;   /* nullable */
} DoorQuery;

/* the walk grid's door links: action doors the walker can open (a locked
 * closed door is a wall; nobody here picks locks) */
static gboolean
door_links(
	guint64  load_id,
	gpointer user_data
){
	DoorQuery *query;
	LfSceneObject *object;

	query = (DoorQuery *)user_data;
	object = lf_scene_find_object(query->scene, load_id);
	if (object == NULL || lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_DOOR)
		return FALSE;
	return query->actions == NULL || lf_action_system_is_open(query->actions, object) ||
	       lf_action_system_get_door_lock(query->actions, object) <= 0;
}

/* =========================================================================
 * The exterior planner (U8.9)
 *
 * Exteriors have no walk grid, and a straight walk with obstacle rays
 * stalls behind the first house of a Daggerfall town.  Outside, the
 * agent plans on a grid of EXT_CELL metre cells over the rectangle of
 * the feet and the goal (EXT_MARGIN around, at most EXT_MAX_CELLS a
 * side; a farther goal is clamped into it and the next plan goes on):
 * A* over eight neighbours, a cell's ground probed from its parent's
 * height (EXT_PROBE_UP above, EXT_PROBE_DROP down), an edge walkable
 * when the height step is small and two rays (knee and chest height)
 * along it hit nothing.  Probes happen only for the cells the search
 * touches.  When the goal cell cannot be reached (a door in a wall) the
 * path ends at the reached cell nearest to it, and the goal follows.
 * ========================================================================= */

#define EXT_CELL        (1.0f)
#define EXT_MARGIN      (24.0f)
#define EXT_MAX_CELLS   (360)
#define EXT_MAX_EXPAND  (90000)
#define EXT_PROBE_UP    (1.6f)
#define EXT_PROBE_DROP  (5.0f)
#define EXT_MAX_STEP    (0.6f)
#define EXT_RAY_KNEE    (0.55f)
#define EXT_RAY_CHEST   (1.4f)
#define EXT_CLEARANCE   (0.5f)   /* a cell this near a wall costs EXT_TIGHT_COST */
#define EXT_TIGHT_COST  (4.0f)
#define EXT_CORNER      (0.9f)   /* an exterior corner counts as passed this near */

typedef struct {
	gint      width;
	gint      depth;
	gfloat    x0;              /* engine X of cell column 0's centre */
	gfloat    z0;              /* engine Z of cell row 0's centre */
	gfloat   *height;          /* ground per cell, NAN unknown */
	guint8   *state;           /* 0 unseen, 1 open, 2 closed, 3 no ground */
	guint8   *edge_known;      /* per cell, a bit per direction (dx/dz order) */
	guint8   *edge_ok;
	guint8   *tight;           /* 0 unknown, 1 open, 2 near a wall */
	gfloat   *cost;            /* g */
	gint32   *parent;
	gint32   *heap;            /* open cells, by f */
	gint      heap_len;
	gfloat   *f;
} ExtPlan;

static void
ext_heap_push(
	ExtPlan *p,
	gint32   cell
){
	gint i;

	i = p->heap_len++;
	p->heap[i] = cell;
	while (i > 0) {
		gint up = (i - 1) / 2;
		gint32 t;

		if (p->f[p->heap[up]] <= p->f[p->heap[i]])
			break;
		t = p->heap[up];
		p->heap[up] = p->heap[i];
		p->heap[i] = t;
		i = up;
	}
}

static gint32
ext_heap_pop(ExtPlan *p)
{
	gint32 top;
	gint i;

	top = p->heap[0];
	p->heap[0] = p->heap[--p->heap_len];
	i = 0;
	for (;;) {
		gint l = i * 2 + 1;
		gint r = l + 1;
		gint m = i;
		gint32 t;

		if (l < p->heap_len && p->f[p->heap[l]] < p->f[p->heap[m]])
			m = l;
		if (r < p->heap_len && p->f[p->heap[r]] < p->f[p->heap[m]])
			m = r;
		if (m == i)
			break;
		t = p->heap[m];
		p->heap[m] = p->heap[i];
		p->heap[i] = t;
		i = m;
	}
	return top;
}

/* the ground of @cell probed from @from_height; FALSE: none (water, a cliff) */
static gboolean
ext_ground(
	ExtPlan          *p,
	LfCollisionWorld *collision,
	gint32            cell,
	gfloat            from_height
){
	gfloat probe[3];
	gfloat height;

	if (!isnan(p->height[cell]))
		return TRUE;
	if (p->state[cell] == 3)
		return FALSE;
	probe[0] = p->x0 + (gfloat)(cell % p->width) * EXT_CELL;
	probe[1] = from_height + EXT_PROBE_UP;
	probe[2] = p->z0 + (gfloat)(cell / p->width) * EXT_CELL;
	if (!lf_collision_world_probe_ground(collision, probe, EXT_PROBE_UP + EXT_PROBE_DROP, &height)) {
		p->state[cell] = 3;
		return FALSE;
	}
	p->height[cell] = height;
	return TRUE;
}

/* the edge between two probed cells: a small step and nothing in the way */
static gboolean
ext_edge_clear(
	ExtPlan          *p,
	LfCollisionWorld *collision,
	gint32            a,
	gint32            b
){
	static const gfloat heights[] = { EXT_RAY_KNEE, EXT_RAY_CHEST };
	gfloat from[3];
	gfloat to[3];
	gfloat direction[3];
	gfloat length;
	guint i;

	if (fabsf(p->height[a] - p->height[b]) > EXT_MAX_STEP)
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS(heights); i++) {
		from[0] = p->x0 + (gfloat)(a % p->width) * EXT_CELL;
		from[1] = p->height[a] + heights[i];
		from[2] = p->z0 + (gfloat)(a / p->width) * EXT_CELL;
		to[0] = p->x0 + (gfloat)(b % p->width) * EXT_CELL;
		to[1] = p->height[b] + heights[i];
		to[2] = p->z0 + (gfloat)(b / p->width) * EXT_CELL;
		direction[0] = to[0] - from[0];
		direction[1] = to[1] - from[1];
		direction[2] = to[2] - from[2];
		length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
		if (length <= 0.0f)
			continue;
		direction[0] /= length;
		direction[1] /= length;
		direction[2] /= length;
		/* a little past the cell: the capsule's radius */
		if (lf_collision_world_raycast(collision, from, direction, length + 0.3f, NULL))
			return FALSE;
	}
	return TRUE;
}

/* the eight directions (dx/dz below) and their opposites */
static const gint ext_dx[] = { 1, -1, 0, 0, 1, 1, -1, -1 };
static const gint ext_dz[] = { 0, 0, 1, -1, 1, -1, 1, -1 };
static const gint ext_opposite[] = { 1, 0, 3, 2, 7, 6, 5, 4 };

/* ext_edge_clear() of @a towards direction @k (to @b), cached both ways */
static gboolean
ext_edge(
	ExtPlan          *p,
	LfCollisionWorld *collision,
	gint32            a,
	gint32            b,
	gint              k
){
	gboolean ok;

	if ((p->edge_known[a] & (1u << k)) != 0)
		return (p->edge_ok[a] & (1u << k)) != 0;
	ok = ext_edge_clear(p, collision, a, b);
	p->edge_known[a] |= (guint8)(1u << k);
	p->edge_known[b] |= (guint8)(1u << ext_opposite[k]);
	if (ok) {
		p->edge_ok[a] |= (guint8)(1u << k);
		p->edge_ok[b] |= (guint8)(1u << ext_opposite[k]);
	}
	return ok;
}

/* a probed cell with a wall within EXT_CLEARANCE (four diagonal knee rays) */
static gboolean
ext_tight(
	ExtPlan          *p,
	LfCollisionWorld *collision,
	gint32            cell
){
	static const gfloat dirs[4][2] = { { 0.7071f, 0.7071f }, { 0.7071f, -0.7071f },
	                                   { -0.7071f, 0.7071f }, { -0.7071f, -0.7071f } };
	gfloat origin[3];
	gfloat direction[3];
	guint i;

	if (p->tight[cell] != 0)
		return p->tight[cell] == 2;
	origin[0] = p->x0 + (gfloat)(cell % p->width) * EXT_CELL;
	origin[1] = p->height[cell] + EXT_RAY_KNEE;
	origin[2] = p->z0 + (gfloat)(cell / p->width) * EXT_CELL;
	p->tight[cell] = 1;
	for (i = 0; i < G_N_ELEMENTS(dirs); i++) {
		direction[0] = dirs[i][0];
		direction[1] = 0.0f;
		direction[2] = dirs[i][1];
		if (lf_collision_world_raycast(collision, origin, direction, EXT_CLEARANCE, NULL)) {
			p->tight[cell] = 2;
			break;
		}
	}
	return p->tight[cell] == 2;
}

static void
ext_plan_free(ExtPlan *p)
{
	g_free(p->height);
	g_free(p->state);
	g_free(p->edge_known);
	g_free(p->edge_ok);
	g_free(p->tight);
	g_free(p->cost);
	g_free(p->parent);
	g_free(p->heap);
	g_free(p->f);
}

/*
 * plan_exterior:
 * The grid search above.  Returns the corners from the feet to @goal
 * (n_floats set), or NULL when the start has no ground or nothing could
 * be searched (the caller then walks straight).
 */
static gfloat *
plan_exterior(
	LfCollisionWorld *collision,
	const gfloat     *feet,
	const gfloat     *goal,
	guint            *n_floats
){
	ExtPlan p;
	gfloat target[3];
	gfloat min_x;
	gfloat min_z;
	gfloat span;
	gint32 start;
	gint32 end;
	gint32 best;
	gfloat best_h;
	gint32 cell;
	gint n;
	gint expanded;
	GArray *corners;
	gint32 i;

	*n_floats = 0;
	memcpy(target, goal, sizeof(target));

	/* --- the rectangle: feet and goal, the goal clamped into the cap --- */
	span = (gfloat)(EXT_MAX_CELLS - 1) * EXT_CELL - 2.0f * EXT_MARGIN;
	if (fabsf(target[0] - feet[0]) > span || fabsf(target[2] - feet[2]) > span) {
		gfloat scale;

		scale = span / MAX(fabsf(target[0] - feet[0]), fabsf(target[2] - feet[2]));
		target[0] = feet[0] + (target[0] - feet[0]) * scale;
		target[2] = feet[2] + (target[2] - feet[2]) * scale;
	}
	min_x = MIN(feet[0], target[0]) - EXT_MARGIN;
	min_z = MIN(feet[2], target[2]) - EXT_MARGIN;
	memset(&p, 0, sizeof(p));
	p.width = (gint)ceilf((MAX(feet[0], target[0]) + EXT_MARGIN - min_x) / EXT_CELL) + 1;
	p.depth = (gint)ceilf((MAX(feet[2], target[2]) + EXT_MARGIN - min_z) / EXT_CELL) + 1;
	p.width = MIN(p.width, EXT_MAX_CELLS);
	p.depth = MIN(p.depth, EXT_MAX_CELLS);
	p.x0 = min_x;
	p.z0 = min_z;
	n = p.width * p.depth;
	p.height = g_new(gfloat, n);
	for (i = 0; i < n; i++)
		p.height[i] = NAN;
	p.state = g_new0(guint8, n);
	p.edge_known = g_new0(guint8, n);
	p.edge_ok = g_new0(guint8, n);
	p.tight = g_new0(guint8, n);
	p.cost = g_new0(gfloat, n);
	p.parent = g_new(gint32, n);
	p.heap = g_new(gint32, n);
	p.f = g_new0(gfloat, n);

	start = (gint32)lroundf((feet[2] - p.z0) / EXT_CELL) * p.width + (gint32)lroundf((feet[0] - p.x0) / EXT_CELL);
	end = (gint32)lroundf((target[2] - p.z0) / EXT_CELL) * p.width + (gint32)lroundf((target[0] - p.x0) / EXT_CELL);
	if (start < 0 || start >= n || end < 0 || end >= n || !ext_ground(&p, collision, start, feet[1])) {
		ext_plan_free(&p);
		return NULL;
	}

	/* --- A*: octile distance, the reached cell nearest the goal kept --- */
	p.parent[start] = -1;
	p.cost[start] = 0.0f;
	p.f[start] = 0.0f;
	p.state[start] = 1;
	ext_heap_push(&p, start);
	best = start;
	best_h = G_MAXFLOAT;
	expanded = 0;
	while (p.heap_len > 0 && expanded < EXT_MAX_EXPAND) {
		gint cx;
		gint cz;
		gint k;
		gfloat h;

		cell = ext_heap_pop(&p);
		if (p.state[cell] == 2)
			continue;
		p.state[cell] = 2;
		expanded++;
		cx = cell % p.width;
		cz = cell / p.width;
		h = hypotf((gfloat)(cx - end % p.width), (gfloat)(cz - end / p.width));
		if (h < best_h) {
			best_h = h;
			best = cell;
		}
		if (cell == end)
			break;
		for (k = 0; k < 8; k++) {
			gint nx = cx + ext_dx[k];
			gint nz = cz + ext_dz[k];
			gint32 next;
			gfloat g;
			gfloat ex;
			gfloat ez;

			if (nx < 0 || nz < 0 || nx >= p.width || nz >= p.depth)
				continue;
			next = nz * p.width + nx;
			if (p.state[next] == 2 || p.state[next] == 3)
				continue;
			/* diagonals only past two free sides (no cutting corners) */
			if (k >= 4) {
				gint32 side_a = cz * p.width + nx;
				gint32 side_b = nz * p.width + cx;

				/* the orthogonal directions of dx and dz: 0/1 and 2/3 */
				if (!ext_ground(&p, collision, side_a, p.height[cell]) ||
				    !ext_ground(&p, collision, side_b, p.height[cell]) ||
				    !ext_edge(&p, collision, cell, side_a, ext_dx[k] > 0 ? 0 : 1) ||
				    !ext_edge(&p, collision, cell, side_b, ext_dz[k] > 0 ? 2 : 3))
					continue;
			}
			if (!ext_ground(&p, collision, next, p.height[cell]) || !ext_edge(&p, collision, cell, next, k))
				continue;
			g = p.cost[cell] + (k >= 4 ? 1.4142f : 1.0f) * EXT_CELL *
			    (ext_tight(&p, collision, next) ? EXT_TIGHT_COST : 1.0f);
			if (p.state[next] == 1 && g >= p.cost[next])
				continue;
			ex = (gfloat)abs(nx - end % p.width);
			ez = (gfloat)abs(nz - end / p.width);
			p.cost[next] = g;
			p.parent[next] = cell;
			p.f[next] = g + (MAX(ex, ez) + 0.4142f * MIN(ex, ez)) * EXT_CELL;
			p.state[next] = 1;
			ext_heap_push(&p, next);
		}
	}

	/* --- the corners back from the best cell, then the goal itself --- */
	corners = g_array_new(FALSE, FALSE, sizeof(gfloat));
	for (cell = best; cell >= 0; cell = p.parent[cell]) {
		gfloat point[3];

		point[0] = p.x0 + (gfloat)(cell % p.width) * EXT_CELL;
		point[1] = p.height[cell];
		point[2] = p.z0 + (gfloat)(cell / p.width) * EXT_CELL;
		g_array_prepend_vals(corners, point, 3);
		if (cell == start)
			break;
	}
	g_array_append_vals(corners, target, 3);
	g_debug("agent: exterior plan %dx%d cells, %d expanded, %u corners, %.1f m short of the goal",
	        p.width, p.depth, expanded, corners->len / 3, (gdouble)(best_h * EXT_CELL));
	ext_plan_free(&p);
	*n_floats = corners->len;
	return (gfloat *)(gpointer)g_array_free(corners, FALSE);
}

/* asks the grid (inside) or the exterior planner (outside) for a path to
 * @goal; without one, straight */
static void
plan(
	LfAgent      *self,
	const gfloat *goal
){
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfNavigator *grid;
	DoorQuery doors;
	gfloat feet[3];

	g_clear_pointer(&self->path, g_free);
	self->path_floats = 0;
	self->path_index = 0;
	self->path_age = 0.0;
	self->path_direct = TRUE;
	memcpy(self->path_goal, goal, sizeof(gfloat) * 3);

	world = agent_world(self);
	if (world == NULL)
		return;
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR) {
		if (lf_world_get_collision(world) == NULL)
			return;
		lf_session_get_player_position(self->session, feet);
		self->path = plan_exterior(lf_world_get_collision(world), feet, goal, &self->path_floats);
		self->path_direct = self->path == NULL || self->path_floats < 6;
		/* outside, plans are dearer: keep one for longer */
		self->path_age = -REPLAN_SECONDS * 2.0;
		return;
	}
	grid = lf_navigator_ensure_for_world(world, &error);
	if (grid == NULL)
		return;
	doors.scene = lf_world_get_scene(world);
	doors.actions = lf_session_get_action_system(self->session);
	lf_session_get_player_position(self->session, feet);
	self->path = lf_navigator_find_path(grid, feet, goal, 0, door_links, &doors,
	                                    NULL, &self->path_floats, NULL);
	if (self->path == NULL) {
		gfloat near[3];

		/* a goal off the grid (a door in a wall, a person on a table):
		 * the path goes to the floor beside it, the goal follows */
		if (lf_navigator_project_near(grid, goal, feet, GOAL_NEAR_RADIUS, near)) {
			self->path = lf_navigator_find_path(grid, feet, near, 0, door_links, &doors,
			                                    NULL, &self->path_floats, NULL);
			if (self->path != NULL) {
				self->path = g_renew(gfloat, self->path, self->path_floats + 3);
				memcpy(&self->path[self->path_floats], goal, sizeof(gfloat) * 3);
				self->path_floats += 3;
			}
		}
	}
	self->path_direct = self->path == NULL || self->path_floats < 3;
}

/*
 * avoid_yaw:
 * Outside: three rays at knee height (straight, then 35 and 70 degrees
 * to each side); the first free direction closest to @yaw wins.  A wall
 * everywhere keeps @yaw (the stuck handling takes over).
 */
static gdouble
avoid_yaw(
	LfAgent *self,
	gdouble  yaw
){
	static const gdouble offsets[] = { 0.0, 35.0, -35.0, 70.0, -70.0, 105.0, -105.0 };
	LfCollisionWorld *collision;
	gfloat origin[3];
	gfloat direction[3];
	guint i;

	collision = lf_world_get_collision(agent_world(self));
	if (collision == NULL)
		return yaw;
	lf_session_get_player_position(self->session, origin);
	origin[1] += AVOID_HEIGHT;
	for (i = 0; i < G_N_ELEMENTS(offsets); i++) {
		gdouble a;

		a = (yaw + offsets[i]) * G_PI / 180.0;
		direction[0] = (gfloat)sin(a);
		direction[1] = 0.0f;
		direction[2] = (gfloat)cos(a);
		if (!lf_collision_world_raycast(collision, origin, direction, AVOID_DISTANCE, NULL))
			return yaw + offsets[i];
	}
	return yaw;
}

/* tries something when the walker made no progress for a while */
static void
unstick(LfAgent *self)
{
	LfActivationResult result;

	self->stuck_count++;
	switch (self->stuck_count % 4) {
	case 1:
		/* a closed door (or a lever) in front: open it */
		memset(&result, 0, sizeof(result));
		lf_session_activate(self->session, &result, NULL);
		break;
	case 2:
		/* a sill or a low step */
		self->sidestep = 0.0;
		self->jump_next = TRUE;
		break;
	case 3:
		/* round a corner post */
		self->sidestep = 0.6;
		self->sidestep_dir = (self->stuck_count / 4) % 2 == 0 ? 1.0f : -1.0f;
		break;
	default:
		/* the path itself may be wrong: plan again */
		self->path_age = REPLAN_SECONDS;
		break;
	}
}

/*
 * follow:
 * One tick of walking towards @goal.  Returns TRUE once within
 * @tolerance (flat) and the step's height; FALSE while walking (and when
 * the walker gave up: the goal is then finished as failed).
 */
static gboolean
follow(
	LfAgent      *self,
	const gfloat *goal,
	gfloat        tolerance,
	gboolean      run,
	gdouble       delta
){
	gfloat feet[3];
	gfloat corner[3];
	gdouble yaw;
	gboolean jump;

	lf_session_get_player_position(self->session, feet);
	if (flat_distance(feet, goal) <= tolerance && fabsf(feet[1] - goal[1]) < 2.5f) {
		stand(self);
		return TRUE;
	}

	/* --- the path: planned once, again when stale or the goal moved --- */
	self->path_age += delta;
	if ((self->path == NULL && !self->path_direct) || self->path_age >= REPLAN_SECONDS ||
	    flat_distance(self->path_goal, goal) > REPLAN_MOVED)
		plan(self, goal);
	while (!self->path_direct && self->path_index + 3 < self->path_floats &&
	       flat_distance(&self->path[self->path_index], feet) <=
	       (lf_world_get_space(agent_world(self)) == LF_SPACE_EXTERIOR ? EXT_CORNER : CORNER_REACHED))
		self->path_index += 3;
	if (self->path_direct)
		memcpy(corner, goal, sizeof(corner));
	else
		memcpy(corner, &self->path[self->path_index], sizeof(corner));

	/* --- progress: stuck after a second without a quarter metre --- */
	self->progress_time += delta;
	if (self->progress_time >= STUCK_WINDOW) {
		if (flat_distance(feet, self->progress_from) < STUCK_DISTANCE) {
			if (self->stuck_count >= STUCK_GIVE_UP) {
				finish(self, LF_AGENT_STATUS_FAILED, "stuck");
				return FALSE;
			}
			g_debug("agent: no progress at %.2f %.2f %.2f towards %.2f %.2f %.2f (corner %u of %u, straight %d)",
			        (gdouble)feet[0], (gdouble)feet[1], (gdouble)feet[2], (gdouble)corner[0], (gdouble)corner[1],
			        (gdouble)corner[2], self->path_index / 3, self->path_floats / 3, self->path_direct);
			unstick(self);
		} else if (self->stuck_count > 0) {
			self->stuck_count--;
		}
		self->progress_time = 0.0;
		memcpy(self->progress_from, feet, sizeof(feet));
	}

	/* --- steer --- */
	yaw = atan2((gdouble)(corner[0] - feet[0]), (gdouble)(corner[2] - feet[2])) * 180.0 / G_PI;
	if (self->path_direct && lf_world_get_space(agent_world(self)) == LF_SPACE_EXTERIOR)
		yaw = avoid_yaw(self, yaw);
	jump = self->jump_next;
	self->jump_next = FALSE;
	if (self->sidestep > 0.0) {
		self->sidestep -= delta;
		walk_yaw(self, yaw, self->sidestep_dir, run, jump);
		return FALSE;
	}
	walk_yaw(self, yaw, 0.0f, run, jump);
	return FALSE;
}

/* =========================================================================
 * Doors
 * ========================================================================= */

/* the exit door of the dungeon or building the player is in */
static gboolean
exit_door(
	LfAgent *self,
	gfloat  *out
){
	LfWorld *world;
	LfScene *scene;
	LfSceneObject *door;
	gfloat feet[3];
	gfloat normal[3];

	world = agent_world(self);
	scene = world != NULL ? lf_world_get_scene(world) : NULL;
	if (scene == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	door = lf_scene_find_closest_static_door(scene, feet,
		lf_world_get_space(world) == LF_SPACE_DUNGEON ? (gint)LF_STATIC_DOOR_TYPE_DUNGEON_EXIT : -1);
	if (door == NULL)
		door = lf_scene_find_closest_static_door(scene, feet, -1);
	return door != NULL && lf_scene_object_get_static_door_world(door, out, normal);
}

/*
 * go_through:
 * Within DOOR_REACH of @door: face its middle and activate.  TRUE when
 * the activation changed the space (the caller then continues there).
 */
static gboolean
go_through(
	LfAgent      *self,
	const gfloat *door
){
	LfActivationResult result;
	LfSpace before;

	before = lf_world_get_space(agent_world(self));
	stand(self);
	face(self, door);
	memset(&result, 0, sizeof(result));
	if (!lf_session_activate(self->session, &result, NULL))
		return FALSE;
	return lf_world_get_space(agent_world(self)) != before ||
	       result.outcome == LF_ACTIVATION_OUTCOME_EXITED ||
	       result.outcome == LF_ACTIVATION_OUTCOME_ENTERED_BUILDING;
}

/* =========================================================================
 * Goals
 * ========================================================================= */

static void
tick_point(
	LfAgent *self,
	gdouble  delta
){
	if (follow(self, self->target, self->tolerance, self->run, delta))
		finish(self, LF_AGENT_STATUS_DONE, NULL);
}

/* the town goal's second half: the middle of the location outside */
static gboolean
location_middle(
	LfAgent *self,
	gfloat  *out
){
	LfWorld *world;
	LfOverworld *overworld;
	gint map_x;
	gint map_y;

	world = agent_world(self);
	overworld = lf_world_get_overworld(world);
	if (overworld == NULL || lf_world_get_location(world) == NULL)
		return FALSE;
	lf_world_get_map_pixel(world, &map_x, &map_y);
	return lf_overworld_get_map_pixel_start(overworld, map_x, map_y, out);
}

static void
tick_exit(
	LfAgent *self,
	gdouble  delta
){
	LfSpace space;
	gfloat door[3];
	gfloat feet[3];

	space = lf_world_get_space(agent_world(self));
	if (space == LF_SPACE_EXTERIOR) {
		if (self->goal == LF_AGENT_GOAL_EXIT) {
			finish(self, LF_AGENT_STATUS_DONE, NULL);
			return;
		}
		/* the town goal walks on to the location's middle */
		if (self->space != LF_SPACE_EXTERIOR) {
			self->space = LF_SPACE_EXTERIOR;
			reset_walker(self);
			if (!location_middle(self, self->target)) {
				finish(self, LF_AGENT_STATUS_DONE, "wilderness");
				return;
			}
		}
		if (follow(self, self->target, 8.0f, self->run, delta))
			finish(self, LF_AGENT_STATUS_DONE, NULL);
		return;
	}
	if (!exit_door(self, door)) {
		finish(self, LF_AGENT_STATUS_FAILED, "no exit door here");
		return;
	}
	lf_session_get_player_position(self->session, feet);
	if (flat_distance(feet, door) <= DOOR_REACH) {
		if (go_through(self, door))
			reset_walker(self);
		else
			follow(self, door, 0.6f, FALSE, delta);
		return;
	}
	follow(self, door, DOOR_REACH * 0.8f, self->run, delta);
}

static void
tick_waypoint(
	LfAgent *self,
	gdouble  delta
){
	g_autoptr(LfQuestWaypoint) waypoint = NULL;
	g_autofree gchar *message = NULL;
	LfQuestGuidance *guidance;
	LfSpace space;
	gfloat feet[3];
	gfloat door[3];

	guidance = lf_quest_guidance_get_for_session(self->session);
	if (guidance == NULL) {
		finish(self, LF_AGENT_STATUS_FAILED, "no quest guidance");
		return;
	}
	space = lf_world_get_space(agent_world(self));
	if (space != self->space) {
		/* through a door: plan afresh in the new space */
		self->space = space;
		reset_walker(self);
		lf_quest_guidance_update(guidance);
	}
	waypoint = lf_quest_guidance_get_waypoint(guidance, self->uid);
	if (waypoint == NULL) {
		finish(self, LF_AGENT_STATUS_FAILED, "no objective to follow");
		return;
	}
	lf_session_get_player_position(self->session, feet);

	switch (waypoint->step) {
	case LF_QUEST_WAYPOINT_STEP_HERE:
		finish(self, LF_AGENT_STATUS_DONE, NULL);
		return;
	case LF_QUEST_WAYPOINT_STEP_TRAVEL:
	case LF_QUEST_WAYPOINT_STEP_AREA:
		message = g_strdup_printf("travel: %s", waypoint->label != NULL ? waypoint->label : "");
		finish(self, LF_AGENT_STATUS_DONE, message);
		return;
	case LF_QUEST_WAYPOINT_STEP_NONE:
		finish(self, LF_AGENT_STATUS_FAILED, "the waypoint points nowhere (journal tier?)");
		return;
	case LF_QUEST_WAYPOINT_STEP_EXIT:
		/* the exit door itself: open it when close, else the next corner */
		if (exit_door(self, door) && flat_distance(feet, door) <= DOOR_REACH) {
			if (!go_through(self, door))
				follow(self, door, 0.6f, FALSE, delta);
			return;
		}
		break;
	case LF_QUEST_WAYPOINT_STEP_ENTER:
		if (waypoint->has_position && flat_distance(feet, waypoint->position) <= DOOR_REACH) {
			if (!go_through(self, waypoint->position))
				follow(self, waypoint->position, 0.6f, FALSE, delta);
			return;
		}
		break;
	case LF_QUEST_WAYPOINT_STEP_TARGET:
		if (waypoint->has_target && flat_distance(feet, waypoint->target) <= TARGET_REACH &&
		    fabsf(feet[1] - waypoint->target[1]) < 2.5f) {
			stand(self);
			face(self, waypoint->target);
			finish(self, LF_AGENT_STATUS_DONE, NULL);
			return;
		}
		break;
	default:
		break;
	}
	if (!waypoint->has_position) {
		finish(self, LF_AGENT_STATUS_FAILED, "the waypoint has no position here");
		return;
	}
	follow(self, waypoint->position, CORNER_REACHED, self->run, delta);
}

/* the nearest living hostile foe within the radius, NULL for none */
static LfEntity *
nearest_foe(LfAgent *self)
{
	LfEntityManager *entities;
	LfEntity *best;
	gfloat best_distance;
	gfloat feet[3];
	guint i;

	entities = lf_session_get_entities(self->session);
	if (entities == NULL)
		return NULL;
	lf_session_get_player_position(self->session, feet);
	best = NULL;
	best_distance = self->radius;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		gfloat position[3];
		gfloat distance;

		entity = lf_entity_manager_get_entity(entities, i);
		if (!LF_IS_ENEMY(entity) || lf_entity_is_dead(entity) || !lf_enemy_is_hostile(LF_ENEMY(entity)) ||
		    g_hash_table_contains(self->ignored_foes, entity))
			continue;
		lf_entity_get_position(entity, position);
		distance = flat_distance(feet, position);
		if (distance <= best_distance && fabsf(position[1] - feet[1]) < 4.0f) {
			best = entity;
			best_distance = distance;
		}
	}
	return best;
}

static void
tick_fight(
	LfAgent *self,
	gdouble  delta
){
	static const LfSwingDirection swings[] = {
		LF_SWING_DIRECTION_DOWN, LF_SWING_DIRECTION_LEFT, LF_SWING_DIRECTION_RIGHT,
		LF_SWING_DIRECTION_DOWN_LEFT, LF_SWING_DIRECTION_DOWN_RIGHT, LF_SWING_DIRECTION_UP
	};
	LfMelee *melee;
	gfloat feet[3];
	gfloat position[3];
	gfloat chest[3];

	melee = lf_session_get_melee(self->session);
	if (melee == NULL) {
		finish(self, LF_AGENT_STATUS_FAILED, "no melee");
		return;
	}

	/* --- the foe: kept until it dies, re-picked twice a second --- */
	if (self->foe != NULL && lf_entity_is_dead(self->foe)) {
		self->kills++;
		g_clear_object(&self->foe);
		self->retarget = 0.0;
	}
	self->retarget -= delta;
	if (self->foe == NULL || self->retarget <= 0.0) {
		LfEntity *foe;

		foe = nearest_foe(self);
		if (foe != self->foe) {
			g_clear_object(&self->foe);
			self->foe = foe != NULL ? (LfEntity *)g_object_ref(foe) : NULL;
			self->foe_time = 0.0;
			self->foe_unhurt = 0.0;
			self->foe_health = foe != NULL ? lf_entity_get_health(foe) : 0;
			reset_walker(self);
		}
		self->retarget = RETARGET_SECONDS;
	}
	if (self->foe == NULL) {
		g_autofree gchar *message = NULL;

		if (g_hash_table_size(self->ignored_foes) > 0)
			message = g_strdup_printf("gave up on %u foe(s) out of reach",
			                          g_hash_table_size(self->ignored_foes));
		finish(self, LF_AGENT_STATUS_DONE, message);
		return;
	}

	/* --- a foe the swings never hurt is given up on: soon when it stays
	 * out of reach (a flyer), much later when the swings only miss --- */
	lf_session_get_player_position(self->session, feet);
	lf_entity_get_position(self->foe, position);
	self->foe_unhurt += delta;
	if (flat_distance(feet, position) > SWING_DISTANCE * 1.5f ||
	    fabsf(position[1] - feet[1]) > FOE_REACH_HEIGHT)
		self->foe_time += delta;
	if (lf_entity_get_health(self->foe) < self->foe_health) {
		self->foe_health = lf_entity_get_health(self->foe);
		self->foe_time = 0.0;
		self->foe_unhurt = 0.0;
	} else if (self->foe_time > FOE_GIVE_UP_SECONDS || self->foe_unhurt > FOE_GIVE_UP_IN_REACH_SECONDS) {
		g_hash_table_add(self->ignored_foes, g_object_ref(self->foe));
		g_clear_object(&self->foe);
		self->retarget = 0.0;
		return;
	}

	/* --- close in, then swing --- */
	lf_session_get_player_position(self->session, feet);
	lf_entity_get_position(self->foe, position);
	if (flat_distance(feet, position) > SWING_DISTANCE) {
		follow(self, position, SWING_DISTANCE * 0.9f, TRUE, delta);
		return;
	}
	stand(self);
	memcpy(chest, position, sizeof(chest));
	chest[1] += 0.9f;
	face(self, chest);
	if (!lf_melee_is_ready(melee))
		lf_melee_toggle_ready(melee);
	if (!lf_melee_is_swinging(melee) &&
	    lf_melee_attack(melee, swings[self->swing % G_N_ELEMENTS(swings)]))
		self->swing++;
}

/* the nearest body or treasure pile with something in it, NULL for none */
static LfContainer *
nearest_pile(LfAgent *self)
{
	LfLootSystem *loot;
	LfContainer *best;
	gfloat best_distance;
	gfloat feet[3];
	guint i;

	loot = lf_session_get_loot(self->session);
	if (loot == NULL)
		return NULL;
	lf_session_get_player_position(self->session, feet);
	best = NULL;
	best_distance = self->radius;
	for (i = 0; i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container;
		LfContainerKind kind;
		guint64 load_id;
		gfloat position[3];
		gfloat distance;

		container = lf_loot_system_get_container(loot, i);
		if (container == NULL)
			continue;
		kind = lf_container_get_kind(container);
		if (kind != LF_CONTAINER_KIND_CORPSE && kind != LF_CONTAINER_KIND_RANDOM_TREASURE)
			continue;
		load_id = lf_container_get_load_id(container);
		if (g_hash_table_contains(self->looted_piles, &load_id) ||
		    lf_item_collection_get_count(lf_container_get_items(container)) == 0)
			continue;
		lf_container_get_position(container, position);
		distance = flat_distance(feet, position);
		if (distance <= best_distance && fabsf(position[1] - feet[1]) < 4.0f) {
			best = container;
			best_distance = distance;
		}
	}
	return best;
}

static void
tick_loot(
	LfAgent *self,
	gdouble  delta
){
	LfLootSystem *loot;
	LfContainer *pile;
	gfloat feet[3];
	gfloat position[3];

	loot = lf_session_get_loot(self->session);
	pile = self->pile != 0 && loot != NULL ? lf_loot_system_find(loot, self->pile) : NULL;
	if (pile == NULL) {
		pile = nearest_pile(self);
		if (pile == NULL) {
			finish(self, LF_AGENT_STATUS_DONE, NULL);
			return;
		}
		self->pile = lf_container_get_load_id(pile);
		reset_walker(self);
	}
	lf_session_get_player_position(self->session, feet);
	lf_container_get_position(pile, position);
	if (flat_distance(feet, position) <= LOOT_REACH) {
		guint64 *key;

		stand(self);
		face(self, position);
		self->looted += lf_loot_system_take_all(loot, pile);
		key = g_new(guint64, 1);
		*key = self->pile;
		g_hash_table_add(self->looted_piles, key);
		self->pile = 0;
		return;
	}
	if (!follow(self, position, LOOT_REACH * 0.8f, self->run, delta))
		return;
}

/* the pre-update handler: one step of the running goal */
static gboolean
on_tick(
	LfHookEvent *event,
	gpointer     user_data
){
	LfAgent *self;
	gdouble delta;

	self = LF_AGENT(user_data);
	if (self->status != LF_AGENT_STATUS_RUNNING || self->session == NULL)
		return FALSE;
	if (agent_world(self) == NULL) {
		finish(self, LF_AGENT_STATUS_FAILED, "the session has no world");
		return FALSE;
	}
	delta = lf_hook_event_get_double(event, "delta", lf_session_get_fixed_dt(self->session));
	if (!isfinite(delta) || delta <= 0.0)
		delta = 1.0 / 60.0;
	self->elapsed += delta;
	if (self->elapsed > self->timeout) {
		finish(self, LF_AGENT_STATUS_FAILED, "timed out");
		return FALSE;
	}

	switch (self->goal) {
	case LF_AGENT_GOAL_POINT:
		tick_point(self, delta);
		break;
	case LF_AGENT_GOAL_WAYPOINT:
		tick_waypoint(self, delta);
		break;
	case LF_AGENT_GOAL_FIGHT:
		tick_fight(self, delta);
		break;
	case LF_AGENT_GOAL_LOOT:
		tick_loot(self, delta);
		break;
	case LF_AGENT_GOAL_EXIT:
	case LF_AGENT_GOAL_TOWN:
		tick_exit(self, delta);
		break;
	case LF_AGENT_GOAL_NONE:
	default:
		finish(self, LF_AGENT_STATUS_DONE, NULL);
		break;
	}
	return FALSE;
}

/* =========================================================================
 * Play itself
 * ========================================================================= */

static void
emit_autoplay(
	LfAgent     *self,
	const gchar *reason
){
	g_signal_emit(self, signals[SIGNAL_AUTOPLAY_CHANGED], 0, self->autoplay, reason);
	if (self->hooks != NULL && lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_AUTOPLAY_CHANGED) > 0) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_AUTOPLAY_CHANGED);
		lf_hook_event_set_boolean(event, "active", self->autoplay);
		lf_hook_event_set_string(event, "reason", reason);
		lf_hook_event_set_string(event, "owner", self->autoplay_owner);
		lf_hook_event_set_int(event, "task", (gint64)self->autoplay_task);
		lf_hook_bus_emit(self->hooks, event);
	}
}

/* any pressed input action takes the game back */
static gboolean
on_input_action(
	LfHookEvent *event,
	gpointer     user_data
){
	LfAgent *self;

	self = LF_AGENT(user_data);
	if (self->autoplay && lf_hook_event_get_boolean(event, "pressed", FALSE))
		lf_agent_end_autoplay(self, "input");
	return FALSE;
}

static void disconnect_scheduler(LfAgent *self);

/*
 * release_control:
 * The script is done with the game: whatever its last (grace) step
 * latched or started is dropped, then #LfAgent::control-released.
 */
static void
release_control(LfAgent *self)
{
	self->ending_task = 0;
	lf_agent_stop(self);
	release_input(self);
	g_signal_emit(self, signals[SIGNAL_CONTROL_RELEASED], 0);
	if (!self->autoplay)
		disconnect_scheduler(self);
}

/*
 * on_task_finished:
 * The playing task ended on its own (play itself ends: "finished"), or
 * the one cancelled at the end of play itself ran its grace step (the
 * control is released only now: that step may still have moved).
 */
static void
on_task_finished(
	GObject  *scheduler,
	GObject  *task,
	gpointer  user_data
){
	LfAgent *self;
	guint id;

	(void)scheduler;
	self = LF_AGENT(user_data);
	id = lrg_script_task_get_id(LRG_SCRIPT_TASK(task));
	if (self->ending_task != 0 && id == self->ending_task) {
		release_control(self);
		return;
	}
	if (self->autoplay && self->autoplay_task != 0 && id == self->autoplay_task) {
		self->autoplay_task = 0;
		lf_agent_end_autoplay(self, "finished");
	}
}

/* the session's script scheduler (#LfMacroRunner), NULL without one */
static LrgScriptScheduler *
scheduler(LfAgent *self)
{
	LfMacroRunner *runner;

	runner = self->session != NULL ? lf_macro_runner_get_for_session(self->session) : NULL;
	return runner != NULL ? LRG_SCRIPT_SCHEDULER(lf_macro_runner_get_scheduler(runner)) : NULL;
}

static void
disconnect_scheduler(LfAgent *self)
{
	if (self->scheduler != NULL && self->finished_handler != 0)
		g_signal_handler_disconnect(self->scheduler, self->finished_handler);
	self->finished_handler = 0;
	g_clear_object(&self->scheduler);
}

void
lf_agent_begin_autoplay(
	LfAgent     *self,
	const gchar *owner,
	guint        task_id
){
	LrgScriptScheduler *tasks;

	g_return_if_fail(LF_IS_AGENT(self));

	/* a second start replaces the playing task */
	if (self->autoplay && self->autoplay_task != 0 && self->autoplay_task != task_id &&
	    scheduler(self) != NULL)
		lrg_script_scheduler_cancel(scheduler(self), self->autoplay_task);

	self->autoplay = TRUE;
	g_free(self->autoplay_owner);
	self->autoplay_owner = g_strdup(owner);
	self->autoplay_task = task_id;
	if (self->input_handler == 0 && self->hooks != NULL)
		self->input_handler = lf_hook_bus_connect_full(self->hooks, LF_HOOK_INPUT_ACTION, AGENT_OWNER,
		                                               on_input_action, self, NULL,
		                                               LF_HOOK_PRIORITY_EARLY);
	tasks = scheduler(self);
	if (tasks != NULL && self->finished_handler == 0) {
		self->scheduler = (GObject *)g_object_ref(tasks);
		self->finished_handler = g_signal_connect(tasks, "task-finished",
		                                          G_CALLBACK(on_task_finished), self);
	}
	emit_autoplay(self, "started");
}

void
lf_agent_end_autoplay(
	LfAgent     *self,
	const gchar *reason
){
	guint task;

	g_return_if_fail(LF_IS_AGENT(self));

	if (!self->autoplay)
		return;
	self->autoplay = FALSE;
	task = self->autoplay_task;
	lf_agent_stop(self);
	release_input(self);
	emit_autoplay(self, reason != NULL ? reason : "stopped");
	self->autoplay_task = 0;
	g_clear_pointer(&self->autoplay_owner, g_free);

	/* the task's grace step runs later: the control is released after it */
	if (task != 0 && scheduler(self) != NULL && self->scheduler != NULL &&
	    lrg_script_scheduler_get_task(scheduler(self), task) != NULL) {
		self->ending_task = task;
		lrg_script_scheduler_cancel(scheduler(self), task);
		return;
	}
	release_control(self);
}

gboolean
lf_agent_is_autoplay(LfAgent *self)
{
	g_return_val_if_fail(LF_IS_AGENT(self), FALSE);
	return self->autoplay;
}

guint
lf_agent_get_autoplay_task(LfAgent *self)
{
	g_return_val_if_fail(LF_IS_AGENT(self), 0);
	return self->autoplay_task;
}

const gchar *
lf_agent_get_autoplay_owner(LfAgent *self)
{
	g_return_val_if_fail(LF_IS_AGENT(self), NULL);
	return self->autoplay_owner;
}

/* =========================================================================
 * GObject
 * ========================================================================= */

static void
lf_agent_dispose(GObject *object)
{
	LfAgent *self;

	self = LF_AGENT(object);
	disconnect_scheduler(self);
	if (self->hooks != NULL) {
		if (self->tick_handler != 0)
			lf_hook_bus_disconnect(self->hooks, self->tick_handler);
		if (self->input_handler != 0)
			lf_hook_bus_disconnect(self->hooks, self->input_handler);
	}
	self->tick_handler = 0;
	self->input_handler = 0;
	g_clear_object(&self->hooks);
	g_clear_object(&self->foe);
	g_hash_table_remove_all(self->ignored_foes);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_agent_parent_class)->dispose(object);
}

static void
lf_agent_finalize(GObject *object)
{
	LfAgent *self;

	self = LF_AGENT(object);
	g_free(self->message);
	g_free(self->path);
	g_free(self->autoplay_owner);
	g_hash_table_unref(self->looted_piles);
	g_hash_table_unref(self->ignored_foes);
	G_OBJECT_CLASS(lf_agent_parent_class)->finalize(object);
}

static void
lf_agent_class_init(LfAgentClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_agent_dispose;
	object_class->finalize = lf_agent_finalize;

	/**
	 * LfAgent::finished:
	 * @agent: the agent
	 * @status: the #LfAgentStatus the goal ended with
	 *
	 * A goal ended (done, failed or cancelled).
	 */
	signals[SIGNAL_FINISHED] = g_signal_new("finished", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);

	/**
	 * LfAgent::autoplay-changed:
	 * @agent: the agent
	 * @active: "play itself" is on
	 * @reason: "started", "input", "stopped" or "finished"
	 *
	 * "Play itself" started or ended.
	 */
	signals[SIGNAL_AUTOPLAY_CHANGED] = g_signal_new("autoplay-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_BOOLEAN, G_TYPE_STRING);

	/**
	 * LfAgent::control-released:
	 * @agent: the agent
	 *
	 * After "play itself" ended, the playing task is gone (its grace
	 * step included): scripts drop what they latched.
	 */
	signals[SIGNAL_CONTROL_RELEASED] = g_signal_new("control-released", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_agent_init(LfAgent *self)
{
	self->run = TRUE;
	self->timeout = LF_AGENT_DEFAULT_TIMEOUT;
	self->looted_piles = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->ignored_foes = g_hash_table_new_full(g_direct_hash, g_direct_equal, g_object_unref, NULL);
}

LfAgent *
lf_agent_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfAgent *)g_object_get_data(G_OBJECT(session), AGENT_KEY);
}

LfAgent *
lf_agent_ensure_for_session(LfSession *session)
{
	LfAgent *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_agent_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfAgent *)g_object_new(LF_TYPE_AGENT, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	/* a session made without lf_session_new() has no bus: goals refuse */
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->tick_handler = lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE, AGENT_OWNER,
		                                              on_tick, self, NULL, LF_HOOK_PRIORITY_LATE + 10);
	}
	g_object_set_data_full(G_OBJECT(session), AGENT_KEY, self, g_object_unref);
	return self;
}

/* =========================================================================
 * Goals: the public side
 * ========================================================================= */

LfAgentGoal
lf_agent_get_goal(LfAgent *self)
{
	g_return_val_if_fail(LF_IS_AGENT(self), LF_AGENT_GOAL_NONE);
	return self->goal;
}

LfAgentStatus
lf_agent_get_status(LfAgent *self)
{
	g_return_val_if_fail(LF_IS_AGENT(self), LF_AGENT_STATUS_IDLE);
	return self->status;
}

gboolean
lf_agent_is_busy(LfAgent *self)
{
	g_return_val_if_fail(LF_IS_AGENT(self), FALSE);
	return self->status == LF_AGENT_STATUS_RUNNING;
}

const gchar *
lf_agent_get_message(LfAgent *self)
{
	g_return_val_if_fail(LF_IS_AGENT(self), NULL);
	return self->message;
}

void
lf_agent_set_running(
	LfAgent  *self,
	gboolean  run
){
	g_return_if_fail(LF_IS_AGENT(self));
	self->run = run;
}

void
lf_agent_set_timeout(
	LfAgent *self,
	gdouble  seconds
){
	g_return_if_fail(LF_IS_AGENT(self));
	self->timeout = isfinite(seconds) && seconds > 0.0 ? seconds : LF_AGENT_DEFAULT_TIMEOUT;
}

/* the checks every goal shares */
static gboolean
require_world(
	LfAgent      *self,
	const gchar  *what,
	GError      **error
){
	if (self->session == NULL || agent_world(self) == NULL ||
	    lf_world_get_space(agent_world(self)) == LF_SPACE_NONE ||
	    lf_session_get_player_motor(self->session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no world or player yet", what);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_agent_goto(
	LfAgent       *self,
	const gfloat  *point,
	gfloat         tolerance,
	GError       **error
){
	g_return_val_if_fail(LF_IS_AGENT(self), FALSE);
	g_return_val_if_fail(point != NULL, FALSE);

	if (!require_world(self, "lf_agent_goto", error))
		return FALSE;
	if (!isfinite(point[0]) || !isfinite(point[1]) || !isfinite(point[2]) ||
	    !isfinite(tolerance) || tolerance <= 0.0f) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf_agent_goto: the point must be finite and the tolerance positive");
		return FALSE;
	}
	begin(self, LF_AGENT_GOAL_POINT);
	memcpy(self->target, point, sizeof(self->target));
	self->tolerance = tolerance;
	return TRUE;
}

gboolean
lf_agent_goto_waypoint(
	LfAgent  *self,
	guint64   uid,
	GError  **error
){
	g_return_val_if_fail(LF_IS_AGENT(self), FALSE);

	if (!require_world(self, "lf_agent_goto_waypoint", error))
		return FALSE;
	if (lf_quest_guidance_get_for_session(self->session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "lf_agent_goto_waypoint: the session has no quest guidance");
		return FALSE;
	}
	begin(self, LF_AGENT_GOAL_WAYPOINT);
	self->uid = uid;
	return TRUE;
}

gboolean
lf_agent_fight(
	LfAgent  *self,
	gfloat    radius,
	GError  **error
){
	g_return_val_if_fail(LF_IS_AGENT(self), FALSE);

	if (!require_world(self, "lf_agent_fight", error))
		return FALSE;
	if (lf_session_get_melee(self->session) == NULL || lf_session_get_entities(self->session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf_agent_fight: the session has no melee");
		return FALSE;
	}
	begin(self, LF_AGENT_GOAL_FIGHT);
	self->radius = isfinite(radius) && radius > 0.0f ? radius : LF_AGENT_FIGHT_RADIUS;
	return TRUE;
}

gboolean
lf_agent_loot(
	LfAgent  *self,
	gfloat    radius,
	GError  **error
){
	g_return_val_if_fail(LF_IS_AGENT(self), FALSE);

	if (!require_world(self, "lf_agent_loot", error))
		return FALSE;
	if (lf_session_get_loot(self->session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf_agent_loot: the session has no loot");
		return FALSE;
	}
	begin(self, LF_AGENT_GOAL_LOOT);
	self->radius = isfinite(radius) && radius > 0.0f ? radius : LF_AGENT_LOOT_RADIUS;
	return TRUE;
}

gboolean
lf_agent_exit(
	LfAgent   *self,
	gboolean   to_town,
	GError   **error
){
	g_return_val_if_fail(LF_IS_AGENT(self), FALSE);

	if (!require_world(self, "lf_agent_exit", error))
		return FALSE;
	begin(self, to_town ? LF_AGENT_GOAL_TOWN : LF_AGENT_GOAL_EXIT);
	return TRUE;
}

void
lf_agent_stop(LfAgent *self)
{
	g_return_if_fail(LF_IS_AGENT(self));
	finish(self, LF_AGENT_STATUS_CANCELLED, "stopped");
}

guint
lf_agent_get_looted(LfAgent *self)
{
	g_return_val_if_fail(LF_IS_AGENT(self), 0);
	return self->looted;
}

guint
lf_agent_get_kills(LfAgent *self)
{
	g_return_val_if_fail(LF_IS_AGENT(self), 0);
	return self->kills;
}

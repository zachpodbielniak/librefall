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
 *               asks the space's navigator (the walk grid or the
 *               navigation mesh) for a path through the doors (door
 *               links, as the quest guidance does) and walks corner by
 *               corner, turning to the next corner once the capsule
 *               sees it (M24: lf_agent_sight_clear()), opening a closed
 *               door ahead before reaching it and leaning off drops
 *               beside it.  No route on the same floor fails the
 *               goal ("no path") instead of walking into the wall, which
 *               starts a climb; a goal more than STEP_HEIGHT above the
 *               feet and within CLIMB_REACH is still walked straight so
 *               a door on a landing can be climbed.  A climb or a
 *               hang toward a corner that is not up there stands and
 *               fails ("stuck").  Outside it
 *               walks straight and casts three rays ahead at knee height,
 *               turning to the freest side when the way is blocked.  No
 *               progress for a second counts as stuck: a lesser lock
 *               ahead is then picked or bashed (not counted), else the
 *               agent tries, in turn, to open what it faces
 *               (lf_session_activate()), to jump, to step aside and to
 *               plan again; ten stuck seconds fail the goal.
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
#include "agent/lf-agent-private.h"
#include "entity/lf-nav-mesh-private.h"

#include <libregnum.h>

#include <math.h>
#include <string.h>

/* object data key on the session */
#define AGENT_KEY "lf-agent"

/* hook owner of the agent's handlers */
#define AGENT_OWNER "agent"

/* a path corner counts as passed within this many metres (flat) when
 * the next one is in the capsule's sight (lf_agent_sight_clear()), within
 * CORNER_TIGHT whatever lies between: the player's capsule (0.35 m) is
 * wider than the mesh's erosion (0.2 m), so turning early toward a
 * corner round a wall end walks the shoulder into the wall (the landing
 * above Privateer's Hold's first stairs) */
#define CORNER_REACHED (0.45f)
#define CORNER_TIGHT   (0.15f)

/* the sight test toward the next corner: rays just over the motor's
 * step above both ends (a skirting bevel or a kerb taller than a step
 * stops the capsule: the landing above Privateer's Hold's first stairs)
 * and at the chest, from the middle and this far to either side (a
 * little past the capsule's radius, so its shoulders clear) */
#define SIGHT_LOW    (LF_PLAYER_MOTOR_STEP_HEIGHT + 0.02f)
#define SIGHT_HIGH   (1.2f)
#define SIGHT_SIDE   (0.4f)

/* M24: inside, the walker leans away (a sideways input of EDGE_PUSH)
 * from a drop beside it: the mesh's floor reaches a cell past a ledge
 * or a stair's edge (the slot beside Privateer's Hold's long stairs),
 * and a capsule half over an edge cannot take the next riser (it climbs
 * and slips).  The floor is looked for EDGE_PROBE to either side, from
 * EDGE_LIFT above the feet down to EDGE_DROP below them. */
#define EDGE_PROBE (0.4f)
#define EDGE_LIFT  (0.5f)
#define EDGE_DROP  (0.6f)
#define EDGE_PUSH  (0.5f)

/* an exterior corner counts as passed this near (two metre cells) */
#define EXT_CORNER (1.2f)

/* a goal off the walk grid is approached from the floor within this radius */
#define GOAL_NEAR_RADIUS (2.5f)

/* same floor as the feet, and the height a climb is for (a door on a
 * landing, as at Castle Daggerfall).  A same-floor goal with no route
 * is "no path": walking it straight holds forward into the wall and the
 * motor climbs. */
#define STEP_HEIGHT (2.5f)

/* M24: a goal with no route that is more than STEP_HEIGHT above the
 * feet is walked straight (climbed) only within this distance (flat):
 * the door on a landing overhead; one farther off is in another part of
 * the dungeon, and walking at it holds forward into the nearest wall */
#define CLIMB_REACH (10.0f)

/* a climb toward a corner no higher than STEP_HEIGHT above the feet is
 * given up once the feet are this far above the corner, or after this
 * many seconds: past that it is a wall, not a ledge on the route */
#define CLIMB_OVERSHOOT (1.0f)
#define CLIMB_GIVE_UP   (3.0)
/* M24: a wall climbed toward a corner overhead within CLIMB_NEAR (flat)
 * is faced straight (climb_yaw()): a wall within CLIMB_WALL of the chest,
 * whose top CLIMB_OVER past its face is floored within CLIMB_TOP_GIVE of
 * the corner's height */
#define CLIMB_NEAR      (1.5f)
#define CLIMB_WALL      (1.0f)
#define CLIMB_OVER      (0.6f)
#define CLIMB_TOP_GIVE  (0.6f)

/* re-plan a path after this many seconds, or when the goal moved this far */
#define REPLAN_SECONDS (3.0)
#define REPLAN_MOVED   (0.75f)

/* stuck: less than this many metres in STUCK_WINDOW seconds */
#define STUCK_DISTANCE (0.25f)
#define STUCK_WINDOW   (1.0)
#define STUCK_GIVE_UP  (10)

/* M24: a lesser lock in the way is picked or bashed at most this often
 * (a bash a stuck second, DFU's 20 - lock chance per hit; lock 15 is a
 * twentieth) before the walker counts it as a wall */
#define BASH_GIVE_UP (150)

/* how far ahead obstacle rays look outside, and at what height */
#define AVOID_DISTANCE (1.4f)
#define AVOID_HEIGHT   (0.5f)

/* the agent opens a door or the exit within this distance of it */
#define DOOR_REACH (2.0f)
/* M24: the spot in front of a door the walk came over the top of
 * (door_front(), DOOR_FRONT out along its normal) is reached within this */
#define DOOR_FRONT_REACH (0.3f)

/* M24: a flight to a door high on its wall ends this far out from it */
#define DOOR_FRONT (1.0f)

/* M24: a static door's middle stands DOOR_MIDDLE over its floor; it is
 * used from within DOOR_RISE of that floor */
#define DOOR_MIDDLE (1.1f)
#define DOOR_RISE   (1.2f)

/* M24: a closed action door whose slab's middle lies this near ahead
 * (flat, within DOOR_AHEAD_COS of the way to the corner) is opened
 * before the walker reaches it, then waited for while it swings: walked
 * into, a slab starts a climb and an open one is shut again by the
 * stuck handling's use */
#define DOOR_AHEAD     (2.4f)
#define DOOR_AHEAD_COS (0.5f)
#define DOOR_RETRY     (1.5)
/* M24: seconds a goal waits on swinging doors before it walks on */
#define DOOR_SWING_WAIT (3.0)

/* M24: a door is opened only with the feet this far beyond the reach of
 * its swing (the slab's width round its hinge): a slab that swings
 * through the capsule leaves the player wedged in it.  Closer, the
 * walker backs off for DOOR_BACK_OFF seconds first. */
#define DOOR_SWING_CLEAR (LF_PLAYER_MOTOR_RADIUS + 0.15f)
#define DOOR_BACK_OFF    (0.25)
#define DOOR_BACK_LIMIT  (1.5)

/* M24: a goal with no route sends the walker to the mechanisms first
 * (find_mechanism()): at most MECH_TRIES levers or buttons a goal,
 * each used within MECH_REACH (its middle, flat; the activation reaches
 * 3.2 m) and waited for while
 * the dungeon moves, at most MECH_WAIT seconds (60 since v0.25.3: a
 * lift called down 32 m in Woodborne Hall still moved after 15, and the
 * ride's use on it did nothing); a lever's chain is followed MECH_HOPS
 * objects deep */
#define MECH_TRIES (4)
#define MECH_REACH (2.6f)
#define MECH_WAIT  (60.0)
/* M24: a ride left on the way (a mechanism plan's step_off): its floor
 * is walked onto from within OFF_HEIGHT of its height, and is reached
 * within OFF_REACH (flat) */
#define OFF_HEIGHT (0.6f)
#define OFF_REACH  (0.6f)
#define MECH_HOPS  (16)
#define MECH_DEPTH (7.0f)

/* M24: moving walls (wall_ahead()): an action model at least
 * WALL_MIN_HEIGHT tall (as lf-nav-mesh.c tags), across the way within
 * WALL_AHEAD of the feet, its box WALL_MARGIN wider */
#define WALL_MIN_HEIGHT (1.5f)

/* M24: the mechanism planner (lf-agent-mechanisms.c): the meshes one
 * search may bake; seconds the walker keeps walking onto a trigger the
 * feet set off before it gives up on it */
#define MECH_PLAN_BAKES (64u)
/* ... and the plans a goal may drop when the walk to a use lost its
 * route (a climb let go, a trap's fall): the planner runs again from
 * where the walker landed */
#define MECH_REPLANS    (3u)
#define MECH_ONTO       (3.0)
#define MECH_ON         (0.3f)

/* M24: a used mechanism whose object opened a gap in the floor (a tomb's
 * lid over a shaft, Scourg Barrow's way down) with no route on the mesh:
 * the box it filled is searched every GAP_STEP for a fall at least
 * LEAP_LEAST below the feet and at most GAP_FALL, GAP_CLEAR wide every
 * way; the walker gets within GAP_NEAR (flat) of its middle on the mesh,
 * then walks into it, climbing a rim in the way (a held walk into a wall
 * climbs it; a jump against it only hops), for at most GAP_JUMP seconds */
#define GAP_STEP        (0.25f)
#define GAP_FALL        (12.0f)
#define GAP_CLEAR       (0.15f)
#define GAP_NEAR        (2.5f)
#define GAP_JUMP        (8.0)
/* ... the gaps fallen through are kept (GAPS_KEPT of them) for a flight
 * back up (gap_flight()): GAP_OVER over the floor beside it, the rim
 * cleared */
#define GAPS_KEPT       (8u)
#define GAP_OVER        (2.0f)
/* M24: a hop's flight search (lattice points; hop_ahead()) */
#define HOP_SEARCH      (60000u)
/* M24: a jump link on the route (a leg over a pit: no floor under its
 * middle within HOP_FLOOR of its lower end), flight on, is flown from
 * within HOP_TAKE_OFF (flat) of its take-off: a hop (hop_ahead()) */
#define HOP_LEAST       (0.8f)
/* ... and at most this long (a jump link spans 5 m at most; a hall's
 * leg whose middle projected on no floor was flown 32 m in Woodborne) */
#define HOP_MOST        (6.0f)
/* M24: no route while the dungeon moves: stood at most this long (seconds) */
#define MOVE_WAIT       (20.0)
#define HOP_FLOOR       (1.0f)
#define HOP_TAKE_OFF    (1.2f)
/* ... landed within HOP_LAND (flat) of the landing, at its height; at
 * most HOP_TRIES hops from one spot */
#define HOP_LAND        (0.3f)
#define HOP_TRIES       (3u)

/* M24: a swimmer heads for its corner's floor this much higher, within
 * SWIM_BAND before it rises or dives */
#define SWIM_ABOVE      (0.3f)
#define SWIM_BAND       (0.25f)
#define SWIM_AHEAD      (1.5f)
#define SWIM_DEEP       (7.5f)

/* M24: a corner the walker is held short of within this is passed */
#define CORNER_SKIP     (0.5f)

/* M24: feet off the mesh (a landing on a ledge it lacks) walk back onto
 * its nearest floor within this (route()) */
#define OFF_MESH        (5.0f)
/* ... else a floor under the ledge they stand on, OFF_MESH_STEP out and
 * at most OFF_MESH_DROP down */
#define OFF_MESH_STEP   (1.5f)
#define OFF_MESH_DROP   (40.0f)

/* M24: feet this far over the floor they project onto stand on something
 * the mesh lacks (a guild hall's stairs, a shelf): the route starts from a
 * mapped floor near their own height first (lifted_start()) */
#define LIFTED          (1.0f)

/* M24: a goal off the mesh this near (flat) and within this height of
 * the feet, in plain sight, is walked straight (near_in_sight()) */
#define NEAR_SIGHT      (8.0f)
#define NEAR_SIGHT_RISE (1.5f)

static gboolean
near_in_sight(
	LfWorld      *world,
	const gfloat *feet,
	const gfloat *goal
);

/* M24: a flight's lattice search (lattice points) and how near a waypoint
 * is passed (metres, 3D) */
#define FLY_SEARCH      (400000u)
/* ... a hop's landing among FLY_HOP_CANDIDATES of the mesh's floors,
 * each FLY_HOP_GAIN nearer the goal than the feet (the reached one
 * nearest the goal, FLY_HOP_TRIES of them tried); FLY_HOPS a goal */
#define FLY_HOP_CANDIDATES (1024u)
#define FLY_HOP_TRIES      (4u)
#define FLY_HOP_GAIN       (5.0f)
#define FLY_HOPS           (12u)
/* ... a landing with no route on to the goal is passed over, at most
 * this many of them a flight */
#define FLY_HOP_DEAD_ENDS  (32u)
/* ... and the flight's spell takes hold within this (seconds) */
#define FLY_CAST_WAIT      (3.0)
#define FLY_REACH       (0.8f)
/* ... a flight that comes no nearer its waypoint by FLY_GAIN in FLY_STILL
 * seconds is planned again from where it hangs, FLY_REPLANS a goal (in
 * Lysandus' Tomb a leg up the shaft pressed on an edge the lattice's
 * sweep had passed, Levitate cast fourteen times) */
#define FLY_GAIN        (0.2f)
#define FLY_STILL       (3.0)
#define FLY_REPLANS     (12u)

/* M24: a long fall is taken only with this much health left after it */
#define FALL_MARGIN     (10)

/* M24: a drop's edge is walked off creeping (DROP_CREEP of the forward
 * input, no run) within DROP_NEAR (flat) of its foot, when the foot is
 * more than LEAP_LEAST below the feet */
#define DROP_CREEP      (0.2f)
#define DROP_NEAR       (2.0f)
#define LEAP_LEAST      (2.5f)
#define WALL_AHEAD      (2.5f)
#define WALL_MARGIN     (0.3f)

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

G_DEFINE_ENUM_TYPE(LfAgentTravel, lf_agent_travel,
	G_DEFINE_ENUM_VALUE(LF_AGENT_TRAVEL_STOP, "stop"),
	G_DEFINE_ENUM_VALUE(LF_AGENT_TRAVEL_WALK, "walk"),
	G_DEFINE_ENUM_VALUE(LF_AGENT_TRAVEL_FAST, "fast"))

/* M24: the player held by a paralysis (tick_fight(), on_tick()) */
static gboolean player_paralyzed(LfAgent *self);

/* M24: a gap fallen through (find_gap()): where, from and to */
typedef struct {
	gchar  *location;  /* the dungeon's name */
	gfloat  rim[3];    /* the floor beside it the walker went in from */
	gfloat  gap[3];    /* its middle, at the rim's height */
	gfloat  land[3];   /* where the walker landed */
} AgentGap;

static void
agent_gap_clear(gpointer data)
{
	g_free(((AgentGap *)data)->location);
}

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
	LfAgentTravel  travel;         /* what a travel step does */
	guint          journeys;       /* fast journeys this goal started */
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
	gdouble        climb_time;     /* seconds climbing or hanging toward a low corner */
	gfloat         climb_best;     /* the highest feet toward a corner overhead */
	gdouble        sidestep;       /* seconds left stepping aside */
	gboolean       jump_next;      /* unstick(): jump on the next step */
	gfloat         sidestep_dir;   /* -1 left, 1 right */
	guint          bashes;         /* tries at a lesser lock in this goal */
	guint64        door_used;      /* the door ahead last opened, 0 none */
	gdouble        back_off;       /* seconds left backing away from a door */
	gdouble        backed;         /* seconds backed away from the door ahead */
	gdouble        swing_wait;     /* seconds waited on swinging doors this goal (DOOR_SWING_WAIT) */
	gdouble        door_wait;      /* seconds before it is used again */

	/* --- mechanisms (M24) --- */
	GHashTable    *used_mechs;     /* load ids (guint64*) of levers the walker used, this goal */
	GHashTable    *tried_walls;    /* moving walls (guint64*) gone for this goal (wall_ahead()) */
	guint          mech_tries;     /* levers tried in this goal */
	guint64        mech;           /* the lever walked to, 0 none */
	gfloat         mech_at[3];     /* the floor it is used from */
	gint           mech_phase;     /* 1 walking to it, 2 waiting for the motion, 3 for it thrown back,
	                                * 4 walking to a gap it opened, 5 jumping into it */
	gfloat         mech_lo[3];     /* the box it filled before its use */
	gfloat         mech_hi[3];
	gfloat         drop_at[3];     /* the gap's middle (phases 4, 5) */
	gfloat         drop_from;      /* the feet's height when the jump began */
	gfloat         drop_rim[3];    /* the floor beside the gap the walker went in from */
	gboolean       mech_open;      /* the gap's object stood moved already: not used, nor thrown back */
	GArray        *gaps;           /* AgentGap: the gaps fallen through, for a flight back up */
	gboolean       gap_walk;       /* walking to a gap's landing for the flight up */
	gfloat         gap_to[3];      /* that landing */
	gfloat         mech_goal[3];   /* the goal it is for */
	gboolean       goal_overhead;  /* a point goal above STEP_HEIGHT: outside, a climb may be the way */
	gdouble        mech_time;
	gboolean       in_mech;        /* follow() walking to the lever */
	GArray        *mech_plan;      /* LfAgentMechStep: the planner's uses (M24), NULL none */
	guint          mech_step;      /* the use under way */
	gboolean       mech_planned;   /* the planner ran for this goal */
	guint          mech_replans;   /* plans dropped for a walk that lost its route, this goal */
	gboolean       swim_set;       /* M24: the height the swimmer heads for, this tick */
	gboolean       creep;          /* M24: this tick's walk creeps (off a drop's edge) */
	gboolean       flight;         /* M24: the player may fly (lf_agent_set_flight()) */
	gchar         *flight_spell;   /* the spell cast to fly */
	gfloat        *fly_points;     /* the flight under way, NULL none */
	guint          fly_count;
	guint          fly_index;
	gboolean       fly_tried;      /* a flight was planned for this goal */
	guint          fly_hops;       /* flights flown for this goal */
	gdouble        fly_cast;       /* seconds since the flight's spell was cast, 0 none */
	gfloat         fly_best;       /* the nearest the flight came to its waypoint */
	gdouble        fly_still;      /* seconds the flight came no nearer */
	guint          fly_replans;    /* flights planned again for a stall, this goal */
	gboolean       fly_hop;        /* M24: the flight is a jump link's hop (hop_ahead()) */
	gdouble        move_wait;      /* M24: seconds stood with no route while the dungeon moves */
	gfloat         hop_from[3];    /* where the last hop started */
	guint          hop_tries;      /* hops from there */
	gfloat         swim_to;
	guint          mech_count;     /* the walk-on trigger's activations before it was walked onto */
	gdouble        mech_onto;      /* seconds spent on a walk-on trigger */
	gboolean       mech_off;       /* the ride under way is being stepped off (its floor beside) */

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
	self->climb_time = 0.0;
	self->sidestep = 0.0;
	self->door_used = 0;
	self->door_wait = 0.0;
	self->back_off = 0.0;
	self->backed = 0.0;
	if (self->session != NULL)
		lf_session_get_player_position(self->session, self->progress_from);
	self->climb_best = self->progress_from[1];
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
	self->swing_wait = 0.0;
	self->journeys = 0;
	self->bashes = 0;
	self->mech_tries = 0;
	self->mech = 0;
	self->mech_phase = 0;
	/* M24: the levers used are a goal's: kept for the agent's life, the
	 * tomb's lid of Scourg Barrow, used on one visit, was never tried on
	 * the next, and every walk to the King of Worms was "no path" */
	g_hash_table_remove_all(self->used_mechs);
	g_hash_table_remove_all(self->tried_walls);
	self->gap_walk = FALSE;
	self->mech_open = FALSE;
	g_clear_pointer(&self->mech_plan, g_array_unref);
	self->mech_planned = FALSE;
	self->mech_replans = 0;
	g_clear_pointer(&self->fly_points, g_free);
	self->fly_tried = FALSE;
	self->fly_hops = 0;
	self->fly_cast = 0.0;
	self->fly_replans = 0;
	self->fly_hop = FALSE;
	self->move_wait = 0.0;
	self->hop_tries = 0;
	self->goal_overhead = FALSE;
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

/* M24: the mesh's floor SWIM_AHEAD ahead of @feet toward @corner (as
 * deep as SWIM_DEEP below the feet), the corner's own height without one */
static gfloat
swim_floor_ahead(
	LfAgent      *self,
	const gfloat *feet,
	const gfloat *corner
){
	g_autoptr(GError) error = NULL;
	LfNavigator *grid;
	gfloat dx;
	gfloat dz;
	gfloat length;
	gfloat drop;

	grid = agent_world(self) != NULL ? lf_navigator_ensure_for_world(agent_world(self), &error) : NULL;
	dx = corner[0] - feet[0];
	dz = corner[2] - feet[2];
	length = sqrtf(dx * dx + dz * dz);
	if (grid == NULL || length < 1e-3f)
		return corner[1];
	for (drop = 0.0f; drop <= SWIM_DEEP; drop += 2.5f) {
		gfloat probe[3];
		gfloat floor[3];

		probe[0] = feet[0] + dx / length * MIN(SWIM_AHEAD, length);
		probe[1] = feet[1] - drop;
		probe[2] = feet[2] + dz / length * MIN(SWIM_AHEAD, length);
		if (lf_navigator_project(grid, probe, floor))
			return floor[1];
	}
	return corner[1];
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
	input.forward = self->creep ? DROP_CREEP : 1.0f;
	input.right = right;
	input.run = run && !self->creep;
	input.jump = jump;
	/* M24: swimming, the body rises or dives toward the way's height
	 * (a passage under a wall, a ledge out of the pool) */
	if (self->swim_set) {
		LfPlayerMotor *motor = lf_session_get_player_motor(self->session);
		gfloat feet[3];

		lf_session_get_player_position(self->session, feet);
		if (motor != NULL && lf_player_motor_get_mode(motor) == LF_MOTOR_MODE_SWIM) {
			if (feet[1] < self->swim_to - SWIM_BAND)
				input.up = 1.0f;
			else if (feet[1] > self->swim_to + SWIM_BAND)
				input.up = -1.0f;
		}
	}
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
	gboolean        leaps;     /* M24: the mesh's leap links may be taken */
	gboolean        drops;     /* and its one-way drops (a target's walk) */
	gboolean        walls;     /* M24: through a moving wall (its lever used first) */
	gboolean        jumps;     /* M24: the mesh's jump links, flown across */
	LfSession      *session;   /* M24: the player, who judges long falls */
} DoorQuery;

/* the walk grid's door links: action doors the walker can open (a door
 * magically held is a wall; a lesser lock is picked or bashed) */
static gboolean
door_links(
	guint64  load_id,
	gpointer user_data
){
	DoorQuery *query;
	LfSceneObject *object;

	query = (DoorQuery *)user_data;
	/* M24: a leap (a drop off a ledge the player survives, the climb
	 * back up the wall) is a way for the player, on the second plan only
	 * (plan()) */
	if (load_id == LF_NAV_MESH_LEAP_ID)
		return query->leaps;
	if (load_id == LF_NAV_MESH_DROP_ID)
		return query->leaps && query->drops;
	/* M24: a jump link (a pit's gap): flown across, flight on */
	if ((load_id & ~G_GUINT64_CONSTANT(0xffff)) == LF_NAV_MESH_JUMP_ID)
		return query->jumps;
	/* M24: a long fall (one way, like a drop): taken when the landing is
	 * survived, in god mode or with FALL_MARGIN of health left after
	 * lf_formulas_fall_damage() */
	{
		gfloat height;

		if (lf_nav_mesh_decode_fall(load_id, &height)) {
			LfPlayer *player = lf_session_get_player(query->session);

			if (!query->leaps || !query->drops || player == NULL)
				return FALSE;
			return lf_player_get_god_mode(player) ||
			       lf_formulas_fall_damage(height) + FALL_MARGIN < lf_entity_get_health(LF_ENTITY(player));
		}
	}
	object = lf_scene_find_object(query->scene, load_id);
	if (object == NULL)
		return FALSE;
	/* M24: a moving wall, a trapdoor, a secret door: an action object the
	 * player opens by using it (the walker uses what it faces when it
	 * stands stuck), so the way through it is a way */
	if (lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_ACTION)
		return query->walls;
	if (lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_DOOR) {
		g_debug("agent: link %" G_GUINT64_FORMAT " of kind %d: not passed", load_id,
		        (gint)lf_scene_object_get_kind(object));
		return FALSE;
	}
	/* M24: a lock below the magic hold is a way too: the walker picks it
	 * or bashes it in (open_locked_door()) */
	if (query->actions == NULL || lf_action_system_is_open(query->actions, object) ||
	    lf_action_system_get_door_lock(query->actions, object) < LF_ACTION_DOOR_MAGIC_LOCK)
		return TRUE;
	g_debug("agent: door %" G_GUINT64_FORMAT " locked (%d): a wall", load_id,
	        lf_action_system_get_door_lock(query->actions, object));
	return FALSE;
}

/* whether a goal without a route is the climb overhead (CLIMB_REACH) */
static gboolean
climb_to(
	const gfloat *feet,
	const gfloat *goal
){
	return (goal[1] - feet[1]) > STEP_HEIGHT && flat_distance(feet, goal) <= CLIMB_REACH;
}

/* the navigator's route from @feet to @goal into self->path: straight,
 * else to the floor beside the goal, else from the floor beside the feet
 * (plan()) */
/*
 * lifted_start:
 * Feet more than LIFTED over the floor below them (stairs the mesh lacks:
 * the Daggerfall Fighters Guild's, between its hall and gallery): a
 * mapped floor within LIFTED of their own height, the nearest of eight
 * directions 1 .. OFF_MESH out, in @start.  The path then walks straight
 * there (the stairs are walkable; only the mesh lacks them) instead of
 * toward the floor under the feet, which the player cannot reach.
 */
static gboolean
lifted_start(
	LfNavigator  *grid,
	const gfloat *feet,
	gfloat       *start
){
	gfloat below[3];
	gfloat best_d;
	gfloat r;
	guint k;

	if (!lf_navigator_project(grid, feet, below) || feet[1] - below[1] <= LIFTED)
		return FALSE;
	best_d = -1.0f;
	for (r = 1.0f; r <= OFF_MESH && best_d < 0.0f; r += 1.0f) {
		for (k = 0; k < 8; k++) {
			gdouble a = (gdouble)k * G_PI / 4.0;
			gfloat probe[3];
			gfloat floor[3];

			probe[0] = feet[0] + (gfloat)sin(a) * r;
			probe[1] = feet[1] + LIFTED;
			probe[2] = feet[2] + (gfloat)cos(a) * r;
			if (!lf_navigator_project(grid, probe, floor) || fabsf(floor[1] - feet[1]) > LIFTED)
				continue;
			if (best_d < 0.0f || r < best_d) {
				best_d = r;
				memcpy(start, floor, sizeof(gfloat) * 3);
			}
		}
	}
	return best_d >= 0.0f;
}

static void
route(
	LfAgent      *self,
	LfNavigator  *grid,
	const gfloat *feet,
	const gfloat *goal,
	DoorQuery    *doors
){
	gfloat lifted[3];

	/* M24: feet over a floor they cannot reach: from a floor at their height */
	if (lifted_start(grid, feet, lifted)) {
		gfloat *rest;
		guint n;

		rest = lf_navigator_find_path(grid, lifted, goal, 0, door_links, doors, NULL, &n, NULL);
		if (rest != NULL) {
			self->path = g_new(gfloat, n + 3);
			memcpy(self->path, lifted, sizeof(gfloat) * 3);
			memcpy(&self->path[3], rest, sizeof(gfloat) * n);
			self->path_floats = n + 3;
			g_free(rest);
			g_debug("agent: over a floor the mesh reaches not at %.1f %.1f %.1f: from %.1f %.1f %.1f",
			        (gdouble)feet[0], (gdouble)feet[1], (gdouble)feet[2],
			        (gdouble)lifted[0], (gdouble)lifted[1], (gdouble)lifted[2]);
			return;
		}
	}
	self->path = lf_navigator_find_path(grid, feet, goal, 0, door_links, doors,
	                                    NULL, &self->path_floats, NULL);
	if (self->path == NULL) {
		gfloat near[3];

		/* a goal off the grid (a door in a wall, a person on a table):
		 * the path goes to the floor beside it, the goal follows */
		if (lf_navigator_project_near(grid, goal, feet, GOAL_NEAR_RADIUS, near)) {
			self->path = lf_navigator_find_path(grid, feet, near, 0, door_links, doors,
			                                    NULL, &self->path_floats, NULL);
			if (self->path != NULL) {
				self->path = g_renew(gfloat, self->path, self->path_floats + 3);
				memcpy(&self->path[self->path_floats], goal, sizeof(gfloat) * 3);
				self->path_floats += 3;
			}
		}
	}
	/* M24: feet off the grid (on a body, a ledge's lip, a step the samples
	 * skip after a fight): the route from the floor sample nearest them */
	if (self->path == NULL) {
		gfloat start[3];

		if (lf_navigator_project_near(grid, feet, goal, GOAL_NEAR_RADIUS, start) &&
		    (start[0] != feet[0] || start[2] != feet[2])) {
			gfloat near_goal[3];

			self->path = lf_navigator_find_path(grid, start, goal, 0, door_links, doors,
			                                    NULL, &self->path_floats, NULL);
			if (self->path == NULL &&
			    lf_navigator_project_near(grid, goal, start, GOAL_NEAR_RADIUS, near_goal)) {
				self->path = lf_navigator_find_path(grid, start, near_goal, 0, door_links, doors,
				                                    NULL, &self->path_floats, NULL);
				if (self->path != NULL) {
					self->path = g_renew(gfloat, self->path, self->path_floats + 3);
					memcpy(&self->path[self->path_floats], goal, sizeof(gfloat) * 3);
					self->path_floats += 3;
				}
			}
		}
	}
	/* M24: feet off the mesh after a landing (a ledge the mesh lacks, a
	 * fall's drift): the nearest floor of any region within OFF_MESH,
	 * walked to first, and the route from there */
	if (self->path == NULL && !lf_navigator_project(grid, feet, NULL)) {
		gfloat start[3];
		gfloat *rest;
		guint n;

		/* the floor beside the feet, else one under the ledge they stand
		 * on, stepped off toward it (a long fall's survival is the
		 * caller's, as a fall link's) */
		gboolean found = lf_navigator_project_near(grid, feet, NULL, OFF_MESH, start);
		guint k;

		for (k = 0; !found && k < 8 && agent_world(self) != NULL &&
		     lf_world_get_collision(agent_world(self)) != NULL; k++) {
			static const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
			LfCollisionHit hit;
			gfloat origin[3];
			gdouble a = (gdouble)k * G_PI / 4.0;

			origin[0] = feet[0] + (gfloat)sin(a) * OFF_MESH_STEP;
			origin[1] = feet[1] + 0.5f;
			origin[2] = feet[2] + (gfloat)cos(a) * OFF_MESH_STEP;
			if (lf_collision_world_raycast(lf_world_get_collision(agent_world(self)), origin, down, OFF_MESH_DROP,
			                               &hit) &&
			    hit.position[1] < feet[1] - LF_NAV_MESH_MAX_CLIMB &&
			    lf_navigator_project(grid, hit.position, start))
				found = TRUE;
		}
		if (found &&
		    (rest = lf_navigator_find_path(grid, start, goal, 0, door_links, doors, NULL, &n, NULL)) != NULL) {
			self->path = g_new(gfloat, n + 3);
			memcpy(self->path, start, sizeof(gfloat) * 3);
			memcpy(&self->path[3], rest, sizeof(gfloat) * n);
			self->path_floats = n + 3;
			g_free(rest);
			g_debug("agent: off the mesh at %.1f %.1f %.1f: back onto it at %.1f %.1f %.1f", (gdouble)feet[0],
			        (gdouble)feet[1], (gdouble)feet[2], (gdouble)start[0], (gdouble)start[1], (gdouble)start[2]);
		}
	}
}

/* M24: the dungeon's own floors first; the leaps (drops a player
 * survives, the climbs back, the steps) only when they have no route */
static void
route_both(
	LfAgent      *self,
	LfNavigator  *grid,
	const gfloat *feet,
	const gfloat *goal,
	DoorQuery    *doors
){
	doors->leaps = FALSE;
	route(self, grid, feet, goal, doors);
	if (self->path == NULL || self->path_floats < 3) {
		g_clear_pointer(&self->path, g_free);
		self->path_floats = 0;
		doors->leaps = TRUE;
		route(self, grid, feet, goal, doors);
		if (self->path != NULL && self->path_floats >= 3)
			g_debug("agent: no route on the floors; one with leaps (%u corners)", self->path_floats / 3);
	}
}

/* M24: whether a drop with no climb back may be on the route: on the
 * way to a point a script asked for and to a quest's waypoint, never
 * toward an exit door (the player would be left in a pit the exit cannot
 * be walked from).  Direnni Tower's way to Medora drops a storey and
 * climbs back further on; a walk left in a pit is the brain's trap (the
 * save at the door) */
static gboolean
one_way_ok(LfAgent *self)
{
	return self->goal == LF_AGENT_GOAL_POINT || self->goal == LF_AGENT_GOAL_WAYPOINT;
}

/* asks the grid (inside) or the exterior planner (outside) for a path to
 * @goal.  Outside, or toward a goal more than STEP_HEIGHT above the
 * feet, no route means walk straight (the climb to a door overhead).
 * On the same floor, no route leaves path_direct clear so follow()
 * fails the goal with "no path" instead of walking into the wall. */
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
		self->path = lf_exterior_path_plan(lf_world_get_collision(world), feet, goal, &self->path_floats, NULL);
		self->path_direct = self->path == NULL || self->path_floats < 6;
		/* outside, plans are dearer: keep one for longer */
		self->path_age = -REPLAN_SECONDS * 2.0;
		return;
	}
	lf_session_get_player_position(self->session, feet);
	grid = lf_navigator_ensure_for_world(world, &error);
	if (grid == NULL) {
		self->path_direct = climb_to(feet, goal);
		return;
	}
	doors.scene = lf_world_get_scene(world);
	doors.session = self->session;
	doors.jumps = self->flight;
	doors.actions = lf_session_get_action_system(self->session);
	doors.drops = one_way_ok(self);
	/* M24: walking to a lever, the route keeps off moving walls (the
	 * lever is what opens them) */
	doors.walls = !self->in_mech;
	route_both(self, grid, feet, goal, &doors);
	/* M24: the enemies' path repair (lf_navigator_block()) removes the
	 * mesh's portals their capsules could not take, for every walker;
	 * when no route is left while repairs hold, the mesh is baked again
	 * (a cached bake) without them and asked once more */
	if ((self->path == NULL || self->path_floats < 3) && LF_IS_NAV_MESH(grid) &&
	    lf_nav_mesh_get_block_count(LF_NAV_MESH(grid)) > 0) {
		g_debug("agent: no route while %u portals are repaired away: the mesh baked again",
		        lf_nav_mesh_get_block_count(LF_NAV_MESH(grid)));
		g_clear_pointer(&self->path, g_free);
		self->path_floats = 0;
		lf_navigator_forget_for_world(world);
		g_clear_error(&error);
		grid = lf_navigator_ensure_for_world(world, &error);
		if (grid == NULL) {
			self->path_direct = climb_to(feet, goal);
			return;
		}
		route_both(self, grid, feet, goal, &doors);
	}
	/* an empty result is no route.  Only a goal above the feet is then
	 * walked straight; the wall under a same-floor goal is not a climb. */
	if (self->path == NULL || self->path_floats < 3) {
		g_debug("agent: no route from (%.1f, %.1f, %.1f) region %u to (%.1f, %.1f, %.1f) region %u",
		        (gdouble)feet[0], (gdouble)feet[1], (gdouble)feet[2], lf_navigator_get_region(grid, feet),
		        (gdouble)goal[0], (gdouble)goal[1], (gdouble)goal[2], lf_navigator_get_region(grid, goal));
		g_clear_pointer(&self->path, g_free);
		self->path_floats = 0;
		self->path_direct = climb_to(feet, goal) || near_in_sight(world, feet, goal);
	} else {
		self->path_direct = FALSE;
	}
}

/*
 * near_in_sight:
 * M24: a goal off the mesh but near and in plain sight on about the
 * feet's floor (a rat a house's "create foe" put beside a bed, a spot the
 * bake's walls ate): nothing at the knee or the chest between, within
 * NEAR_SIGHT flat and NEAR_SIGHT_RISE up or down.  It is walked straight
 * (the fight's "no path" stood 5 m from the rat until the quest ended).
 */
static gboolean
near_in_sight(
	LfWorld      *world,
	const gfloat *feet,
	const gfloat *goal
){
	static const gfloat heights[] = { 0.5f, 1.2f };
	LfCollisionWorld *collision;
	guint i;

	collision = world != NULL ? lf_world_get_collision(world) : NULL;
	if (collision == NULL || flat_distance(feet, goal) > NEAR_SIGHT || fabsf(goal[1] - feet[1]) > NEAR_SIGHT_RISE)
		return FALSE;
	/* a floor under the goal (nothing to walk to over a void) */
	{
		gfloat probe[3];
		gfloat ground;

		probe[0] = goal[0];
		probe[1] = goal[1] + 1.0f;
		probe[2] = goal[2];
		if (!lf_collision_world_probe_ground(collision, probe, 2.0f, &ground) || fabsf(ground - goal[1]) > 0.5f)
			return FALSE;
	}
	for (i = 0; i < G_N_ELEMENTS(heights); i++) {
		gfloat from[3];
		gfloat direction[3];
		gfloat length;

		from[0] = feet[0];
		from[1] = feet[1] + heights[i];
		from[2] = feet[2];
		direction[0] = goal[0] - feet[0];
		direction[1] = goal[1] - feet[1];
		direction[2] = goal[2] - feet[2];
		length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
		if (length < 0.1f)
			return TRUE;
		direction[0] /= length;
		direction[1] /= length;
		direction[2] /= length;
		if (lf_collision_world_raycast(collision, from, direction, length, NULL))
			return FALSE;
	}
	return TRUE;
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

/*
 * open_locked_door:
 * M24: a closed door that is locked (below the magic hold) within reach:
 * a try at its lock in steal mode (the activation's lock picking, one
 * try per Lockpicking level), then a bash (DaggerfallActionDoor.AttemptBash:
 * a d100 under 20 minus the lock bursts it open).  @toward (nullable):
 * only a door on that side of the feet.  TRUE when one was tried.
 */
static gboolean
open_locked_door(
	LfAgent      *self,
	const gfloat *toward
){
	LfWorld *world = agent_world(self);
	LfActionSystem *actions = lf_session_get_action_system(self->session);
	LfActivation *activation = lf_session_get_activation(self->session);
	LfScene *scene;
	LfSceneObject *best = NULL;
	gfloat best_d = DOOR_REACH * 1.5f;
	gfloat feet[3];
	guint i;

	if (world == NULL || actions == NULL || (scene = lf_world_get_scene(world)) == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object = lf_scene_get_object(scene, i);
		gfloat at[3];
		gfloat d;
		gint lock;

		if (object == NULL || lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_DOOR ||
		    lf_action_system_is_open(actions, object))
			continue;
		lock = lf_action_system_get_door_lock(actions, object);
		if (lock <= 0 || lock >= LF_ACTION_DOOR_MAGIC_LOCK)
			continue;
		lf_scene_object_get_position(object, at);
		d = flat_distance(feet, at);
		/* only a door ahead, toward the corner walked to: one beside the
		 * way is not what holds the walker */
		if (toward != NULL && (at[0] - feet[0]) * (toward[0] - feet[0]) +
		    (at[2] - feet[2]) * (toward[2] - feet[2]) < 0.0f)
			continue;
		if (d < best_d) {
			best_d = d;
			best = object;
		}
	}
	if (best == NULL)
		return FALSE;
	/* the lock picked in steal mode first */
	if (activation != NULL) {
		LfActivationMode mode = lf_activation_get_mode(activation);
		LfActivationResult result;

		memset(&result, 0, sizeof(result));
		lf_activation_set_mode(activation, LF_ACTIVATION_MODE_STEAL);
		(void)lf_activation_activate_object(activation, best, &result, NULL);
		lf_activation_set_mode(activation, mode);
	}
	/* then bashed */
	if (!lf_action_system_is_open(actions, best) && lf_action_system_get_door_lock(actions, best) > 0) {
		LfRandom *random = lf_session_get_random(self->session);

		(void)lf_action_system_bash_door(actions, best, random != NULL ? lf_random_range_inclusive(random, 1, 100) : 1,
		                                 NULL);
	}
	g_debug("agent: the locked door %" G_GUINT64_FORMAT ": picked or bashed (%s)",
	        (guint64)lf_scene_object_get_load_id(best),
	        lf_action_system_get_door_lock(actions, best) > 0 ? "still locked" : "open");
	return TRUE;
}

/* M24: whether an open (or opening) action door stands within DOOR_AHEAD
 * of the feet in the half the player looks into */
static gboolean
open_door_in_front(LfAgent *self)
{
	LfWorld *world = agent_world(self);
	LfScene *scene;
	gfloat feet[3];
	gfloat yaw;
	gfloat pitch;
	guint i;

	if (world == NULL || (scene = lf_world_get_scene(world)) == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	lf_session_get_player_look(self->session, &yaw, &pitch);
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object = lf_scene_get_object(scene, i);
		gfloat lo[3];
		gfloat hi[3];
		gfloat mid[3];

		if (object == NULL || lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_DOOR ||
		    !lf_scene_object_get_open(object))
			continue;
		lf_scene_object_get_world_bounds(object, lo, hi);
		mid[0] = (lo[0] + hi[0]) * 0.5f;
		mid[1] = lo[1];
		mid[2] = (lo[2] + hi[2]) * 0.5f;
		if (flat_distance(feet, mid) > DOOR_AHEAD || fabsf(mid[1] - feet[1]) > STEP_HEIGHT)
			continue;
		if ((mid[0] - feet[0]) * sinf(yaw * (gfloat)G_PI / 180.0f) +
		    (mid[2] - feet[2]) * cosf(yaw * (gfloat)G_PI / 180.0f) > 0.0f)
			return TRUE;
	}
	return FALSE;
}

/* tries something when the walker made no progress for a while */
/* the activation in front would use a static door (a building's, a
 * dungeon's entrance or exit) */
static gboolean
static_door_in_front(LfAgent *self)
{
	LfActivation *activation = lf_session_get_activation(self->session);
	LfSceneObject *object;
	gfloat eye[3];
	gfloat direction[3];

	if (activation == NULL)
		return FALSE;
	lf_session_get_player_ray(self->session, eye, direction);
	object = lf_activation_probe(activation, eye, direction, NULL, NULL);
	return object != NULL && lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_STATIC_DOOR;
}

static void
unstick(LfAgent *self)
{
	LfActivationResult result;

	self->stuck_count++;
	switch (self->stuck_count % 4) {
	case 1:
		/* a closed door (or a lever) in front: open it; a locked one
		 * near: pick or bash it */
		memset(&result, 0, sizeof(result));
		/* M24: an open door in front is not used: that would shut it
		 * (the walker is held by its swung slab: stepping aside is
		 * what gets round it) */
		/* (never a static door: it changes the space, and a walk to a
		 * building's exit stuck in Daggerfall's streets went in and out
		 * of the castle every tick, a nav mesh baked and an autosave
		 * written each time, for a quarter of an hour) */
		if (!open_door_in_front(self) && !static_door_in_front(self))
			lf_session_activate(self->session, &result, NULL);
		(void)open_locked_door(self, NULL);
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
 * open_door_ahead:
 * Inside: a closed action door between the feet and @corner within
 * DOOR_AHEAD (its slab's middle, flat; the feet's floor give or take
 * STEP_HEIGHT) is opened as the player opens one in reach
 * (lf_activation_activate_object(), so the hook and the messages run;
 * a locked one is left to open_locked_door()), and waited for while it
 * swings.  TRUE while the walker should stand: the door was
 * just used or is moving.
 */
static gboolean
open_door_ahead(
	LfAgent      *self,
	const gfloat *feet,
	const gfloat *corner,
	gdouble       delta
){
	LfWorld *world = agent_world(self);
	LfActionSystem *actions = lf_session_get_action_system(self->session);
	LfActivation *activation = lf_session_get_activation(self->session);
	LfScene *scene;
	LfSceneObject *best = NULL;
	gfloat best_d = DOOR_AHEAD;
	gfloat way[2];
	gfloat way_length;
	guint i;

	if (self->door_wait > 0.0)
		self->door_wait -= delta;
	if (world == NULL || actions == NULL || activation == NULL ||
	    lf_world_get_space(world) == LF_SPACE_EXTERIOR || (scene = lf_world_get_scene(world)) == NULL)
		return FALSE;
	way[0] = corner[0] - feet[0];
	way[1] = corner[2] - feet[2];
	way_length = sqrtf(way[0] * way[0] + way[1] * way[1]);
	if (way_length < 1e-3f)
		return FALSE;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object = lf_scene_get_object(scene, i);
		gfloat lo[3];
		gfloat hi[3];
		gfloat mid[3];
		gfloat d;

		if (object == NULL || lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_DOOR)
			continue;
		lf_scene_object_get_position(object, mid);
		if (flat_distance(feet, mid) > DOOR_AHEAD + 2.0f)
			continue;
		lf_scene_object_get_world_bounds(object, lo, hi);
		mid[0] = (lo[0] + hi[0]) * 0.5f;
		mid[1] = lo[1];
		mid[2] = (lo[2] + hi[2]) * 0.5f;
		d = flat_distance(feet, mid);
		if (d >= best_d || fabsf(mid[1] - feet[1]) > STEP_HEIGHT)
			continue;
		/* ahead: toward the corner, not beside or behind the way */
		if (d > 1e-3f && ((mid[0] - feet[0]) * way[0] + (mid[2] - feet[2]) * way[1]) / (d * way_length) <
		    DOOR_AHEAD_COS)
			continue;
		/* a swinging door is waited for, whichever way it goes, a
		 * while: one that never comes to rest (its swing blocked by the
		 * player, a guild hall's door in Wayrest) held the exit until it
		 * timed out; past DOOR_SWING_WAIT it is walked on as open */
		if (lf_action_system_is_moving(actions, object)) {
			self->swing_wait += delta;
			if (self->swing_wait < DOOR_SWING_WAIT)
				return TRUE;
			continue;
		}
		/* open, or locked: a lock is open_locked_door()'s (in steal
		 * mode, then a bash), not a use that only says it is locked */
		if (lf_scene_object_get_open(object) || lf_action_system_get_door_lock(actions, object) > 0)
			continue;
		best_d = d;
		best = object;
	}
	if (best == NULL)
		return FALSE;
	/* the same closed door again: a lock (open_locked_door()'s), or
	 * one that does not open; tried again now and then */
	if (self->door_used == lf_scene_object_get_load_id(best) && self->door_wait > 0.0)
		return FALSE;
	/* inside the slab's swing: back off first, then open it */
	{
		gfloat hinge[3];
		gfloat lo[3];
		gfloat hi[3];

		lf_scene_object_get_position(best, hinge);
		lf_scene_object_get_local_bounds(best, lo, hi);
		if (flat_distance(feet, hinge) < MAX(hi[0] - lo[0], hi[2] - lo[2]) + DOOR_SWING_CLEAR &&
		    self->backed < DOOR_BACK_LIMIT) {
			self->back_off = DOOR_BACK_OFF;
			self->backed += delta;
			return TRUE;
		}
	}
	self->backed = 0.0;
	{
		LfActivationResult result;

		memset(&result, 0, sizeof(result));
		(void)lf_activation_activate_object(activation, best, &result, NULL);
	}
	self->door_used = lf_scene_object_get_load_id(best);
	/* a door that stays shut is left to the stuck handling a while */
	self->door_wait = lf_action_system_is_moving(actions, best) ? DOOR_RETRY : DOOR_RETRY * 5.0;
	g_debug("agent: the door %" G_GUINT64_FORMAT " ahead: opened (%s)", self->door_used,
	        lf_action_system_is_moving(actions, best) ? "swinging" : "still shut");
	return lf_action_system_is_moving(actions, best);
}

/*
 * lf_agent_sight_clear:
 * Whether the player's capsule walks straight from @feet to @corner:
 * rays SIGHT_LOW and SIGHT_HIGH above both ends, from the middle and
 * SIGHT_SIDE to either side, meet nothing (walls, a bevel, a closed
 * door, the crest of a ramp all hide the corner).
 */
gboolean
lf_agent_sight_clear(
	LfCollisionWorld *collision,
	const gfloat     *feet,
	const gfloat     *corner
){
	static const gfloat heights[2] = { SIGHT_LOW, SIGHT_HIGH };
	gfloat dx;
	gfloat dz;
	gfloat length;
	guint h;
	gint k;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(collision), TRUE);

	dx = corner[0] - feet[0];
	dz = corner[2] - feet[2];
	length = sqrtf(dx * dx + dz * dz);
	if (length < 1e-3f)
		return TRUE;
	for (h = 0; h < G_N_ELEMENTS(heights); h++) {
		for (k = -1; k <= 1; k++) {
			gfloat origin[3];
			gfloat direction[3];

			origin[0] = feet[0] + (gfloat)k * (-dz / length) * SIGHT_SIDE;
			origin[1] = feet[1] + heights[h];
			origin[2] = feet[2] + (gfloat)k * (dx / length) * SIGHT_SIDE;
			direction[0] = dx;
			direction[1] = corner[1] - feet[1];
			direction[2] = dz;
			if (lf_collision_world_raycast(collision, origin, direction,
			                               sqrtf(dx * dx + direction[1] * direction[1] + dz * dz), NULL))
				return FALSE;
		}
	}
	return TRUE;
}

/*
 * lf_agent_edge_lean:
 * The sideways input (positive right) that keeps the capsule on its
 * floor while it walks along @yaw: EDGE_PUSH away from a side with no
 * floor under it when the other side has one.
 */
gfloat
lf_agent_edge_lean(
	LfCollisionWorld *collision,
	const gfloat     *feet,
	gdouble           yaw
){
	gboolean ground[2];
	gdouble rad;
	gint side;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(collision), 0.0f);

	rad = yaw * G_PI / 180.0;
	for (side = 0; side < 2; side++) {
		gfloat sign = side == 0 ? -1.0f : 1.0f;
		gfloat probe[3];

		/* the motor's right is (-cos, 0, sin) of the yaw */
		probe[0] = feet[0] - sign * (gfloat)cos(rad) * EDGE_PROBE;
		probe[1] = feet[1] + EDGE_LIFT;
		probe[2] = feet[2] + sign * (gfloat)sin(rad) * EDGE_PROBE;
		ground[side] = lf_collision_world_probe_ground(collision, probe, EDGE_LIFT + EDGE_DROP, NULL);
	}
	if (!ground[0] && ground[1])
		return EDGE_PUSH;
	if (ground[0] && !ground[1])
		return -EDGE_PUSH;
	return 0.0f;
}

/* =========================================================================
 * Mechanisms (M24)
 * ========================================================================= */

static gboolean follow(LfAgent *self, const gfloat *goal, gfloat tolerance, gboolean run, gdouble delta);

/* the middle of an object's box where it stands now */
static void
object_middle(
	LfSceneObject *object,
	gfloat        *out
){
	gfloat lo[3];
	gfloat hi[3];
	guint k;

	lf_scene_object_get_world_bounds(object, lo, hi);
	for (k = 0; k < 3; k++)
		out[k] = (lo[k] + hi[k]) * 0.5f;
}

/* whether an action moves its object (a lift, a trapdoor, a moving wall)
 * or opens a door */
static gboolean
moving_action(LfActionKind kind)
{
	switch (kind) {
	case LF_ACTION_KIND_TRANSLATION:
	case LF_ACTION_KIND_POSITIVE_X:
	case LF_ACTION_KIND_NEGATIVE_X:
	case LF_ACTION_KIND_POSITIVE_Y:
	case LF_ACTION_KIND_NEGATIVE_Y:
	case LF_ACTION_KIND_POSITIVE_Z:
	case LF_ACTION_KIND_NEGATIVE_Z:
	case LF_ACTION_KIND_ROTATION:
	case LF_ACTION_KIND_UNLOCK_DOOR:
	case LF_ACTION_KIND_OPEN_DOOR:
		return TRUE;
	default:
		return FALSE;
	}
}

/*
 * chain_reach:
 * Follows @trigger's action chain (MECH_HOPS deep): TRUE when an object
 * of it moves or opens a door other than the trigger's own swing, with
 * the flat distance from @goal to the nearest moved object and whether
 * one of them stands over the goal's region (*@out_onto).
 */
/* whether the goal's region lies under @at (a trapdoor over its shaft,
 * a lift over its floor), within MECH_DEPTH */
static gboolean
over_region(
	LfNavigator  *grid,
	const gfloat *at,
	guint         region
){
	gfloat probe[3];
	gfloat depth;

	if (grid == NULL || region == 0)
		return FALSE;
	memcpy(probe, at, sizeof(probe));
	for (depth = 0.0f; depth <= MECH_DEPTH; depth += 0.5f) {
		probe[1] = at[1] - depth;
		if (lf_navigator_get_region(grid, probe) == region)
			return TRUE;
	}
	return FALSE;
}

static gboolean
chain_reach(
	LfScene       *scene,
	LfSceneObject *trigger,
	const gfloat  *goal,
	LfNavigator   *grid,
	guint          goal_region,
	gboolean      *out_onto,
	gfloat        *out_distance
){
	LfSceneObject *object = trigger;
	gboolean moves = FALSE;
	guint hops;

	*out_distance = G_MAXFLOAT;
	*out_onto = FALSE;
	for (hops = 0; object != NULL && hops < MECH_HOPS; hops++) {
		const LfSceneObjectAction *action = lf_scene_object_get_action(object);
		gfloat at[3];

		if (action == NULL)
			break;
		/* a lever's own throw is not the way opened, unless it is the
		 * only object (a wall that is pushed) */
		if (moving_action(action->kind) && (object != trigger || action->next_load_id == 0)) {
			moves = TRUE;
			object_middle(object, at);
			*out_distance = MIN(*out_distance, flat_distance(at, goal));
			if (over_region(grid, at, goal_region))
				*out_onto = TRUE;
		}
		if (action->next_load_id == 0 || action->next_load_id == lf_scene_object_get_load_id(trigger))
			break;
		object = lf_scene_find_object(scene, action->next_load_id);
		if (object != NULL && lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_DOOR) {
			gfloat at2[3];

			moves = TRUE;
			object_middle(object, at2);
			*out_distance = MIN(*out_distance, flat_distance(at2, goal));
			break;
		}
	}
	return moves;
}

/*
 * find_mechanism:
 * A goal with no route: the lever or button (an action object set off
 * by use, not used by the walker yet) on the walker's side of the
 * dungeon whose chain moves something, the one whose moved objects lie
 * nearest the goal first, then the shortest walk; the floor it is used
 * from in self->mech_at.  FALSE when there is none.
 */
static gboolean
find_mechanism(
	LfAgent      *self,
	const gfloat *goal
){
	g_autoptr(GError) error = NULL;
	LfWorld *world = agent_world(self);
	LfActionSystem *actions = lf_session_get_action_system(self->session);
	LfNavigator *grid;
	LfScene *scene;
	DoorQuery doors;
	gfloat feet[3];
	gfloat best_score = G_MAXFLOAT;
	guint64 best = 0;
	guint goal_region;
	guint i;

	if (world == NULL || actions == NULL || (scene = lf_world_get_scene(world)) == NULL ||
	    lf_world_get_space(world) == LF_SPACE_EXTERIOR)
		return FALSE;
	grid = lf_navigator_ensure_for_world(world, &error);
	if (grid == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	goal_region = lf_navigator_get_region(grid, goal);
	doors.scene = scene;
	doors.session = self->session;
	doors.jumps = self->flight;
	doors.actions = actions;
	doors.leaps = TRUE;
	doors.drops = FALSE;
	doors.walls = FALSE;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object = lf_scene_get_object(scene, i);
		g_autofree gfloat *path = NULL;
		guint64 load_id;
		gfloat middle[3];
		gfloat near[3];
		gfloat to_goal;
		gfloat length;
		gfloat score;
		gboolean onto;
		guint n;
		guint k;

		if (object == NULL || lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_DOOR ||
		    lf_scene_object_get_action(object) == NULL ||
		    !lf_action_system_accepts(actions, object, LF_ACTION_TRIGGER_DIRECT))
			continue;
		load_id = lf_scene_object_get_load_id(object);
		if (g_hash_table_contains(self->used_mechs, &load_id) ||
		    !chain_reach(scene, object, goal, grid, goal_region, &onto, &to_goal))
			continue;
		/* the floor beside it on the walker's side, within an arm's
		 * reach of its middle */
		object_middle(object, middle);
		if (!lf_navigator_project_near(grid, middle, NULL, MECH_REACH, near) ||
		    fabsf(near[1] + 1.0f - middle[1]) > STEP_HEIGHT) {
			g_debug("agent:   mechanism %" G_GUINT64_FORMAT ": no floor at hand (%.1f %.1f %.1f)", load_id,
			        (gdouble)middle[0], (gdouble)middle[1], (gdouble)middle[2]);
			continue;
		}
		path = lf_navigator_find_path(grid, feet, near, 0, door_links, &doors, NULL, &n, NULL);
		if (path == NULL && flat_distance(feet, near) > MECH_REACH) {
			g_debug("agent:   mechanism %" G_GUINT64_FORMAT ": no way there", load_id);
			continue;
		}
		length = 0.0f;
		for (k = 0; path != NULL && k + 6 <= n; k += 3)
			length += flat_distance(&path[k], &path[k + 3]);
		g_debug("agent:   mechanism %" G_GUINT64_FORMAT ": onto %d, %.1f m from the goal, %.1f m walk%s",
		        load_id, onto, (gdouble)to_goal, (gdouble)length, path == NULL ? " (at hand)" : "");
		/* what opens onto the goal's region first, then the nearest */
		score = (onto ? 0.0f : 1000.0f + to_goal) + 0.25f * length;
		if (score < best_score) {
			best_score = score;
			best = load_id;
			memcpy(self->mech_at, near, sizeof(near));
		}
	}
	if (best == 0)
		return FALSE;
	self->mech = best;
	memcpy(self->mech_goal, goal, sizeof(self->mech_goal));
	self->mech_phase = 1;
	self->mech_time = 0.0;
	self->mech_tries++;
	g_debug("agent: no route; the mechanism %" G_GUINT64_FORMAT " is tried first (%u of %u)", best,
	        self->mech_tries, MECH_TRIES);
	return TRUE;
}

/* M24: the planner's use under way rides a mover (a lift) */
static gboolean
riding_step(LfAgent *self)
{
	return self->mech_plan != NULL && g_array_index(self->mech_plan, LfAgentMechStep, self->mech_step).rides;
}

/* M24: the planner's use under way becomes the walker's mechanism */
static void
load_step(LfAgent *self)
{
	const LfAgentMechStep *step = &g_array_index(self->mech_plan, LfAgentMechStep, self->mech_step);

	self->mech = step->trigger;
	memcpy(self->mech_at, step->stand, sizeof(self->mech_at));
	self->mech_phase = 1;
	self->mech_time = 0.0;
	self->mech_onto = 0.0;
	self->mech_off = FALSE;
	g_debug("agent: mechanism plan: use %u of %u, %" G_GUINT64_FORMAT " from (%.1f %.1f %.1f)%s%s%s",
	        self->mech_step + 1, self->mech_plan->len, step->trigger, (gdouble)step->stand[0],
	        (gdouble)step->stand[1], (gdouble)step->stand[2], step->walk_on ? ", walked onto" : "",
	        step->teleports ? ", teleports" : "", step->rides ? ", rides" : "");
}

/*
 * plan_mechanisms:
 * M24: a goal with no route on the mesh: the mechanism planner
 * (lf_agent_plan_mechanisms()) searches the uses that open one, once a
 * goal; found, the walker makes them in order (follow_mechanism()).
 */
static gboolean
plan_mechanisms(
	LfAgent      *self,
	const gfloat *goal
){
	g_autoptr(GError) error = NULL;
	LfWorld *world = agent_world(self);
	LfActionSystem *actions = lf_session_get_action_system(self->session);
	LfNavigator *grid;
	DoorQuery doors;
	gfloat feet[3];

	if (world == NULL || actions == NULL || lf_world_get_space(world) == LF_SPACE_EXTERIOR)
		return FALSE;
	/* the dungeon still moving (a lift settling): asked again later */
	if (lf_action_system_get_moving_count(actions) > 0)
		return FALSE;
	self->mech_planned = TRUE;
	grid = lf_navigator_ensure_for_world(world, &error);
	if (grid == NULL || !LF_IS_NAV_MESH(grid))
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	doors.scene = lf_world_get_scene(world);
	doors.session = self->session;
	doors.jumps = self->flight;
	doors.actions = actions;
	doors.leaps = TRUE;
	doors.drops = one_way_ok(self);
	doors.walls = FALSE;
	g_clear_pointer(&self->mech_plan, g_array_unref);
	self->mech_plan = lf_agent_plan_mechanisms(world, actions, feet, goal, door_links, &doors, MECH_PLAN_BAKES);
	if (self->mech_plan == NULL)
		return FALSE;
	if (self->mech_plan->len == 0) {
		g_clear_pointer(&self->mech_plan, g_array_unref);
		return FALSE;
	}
	self->mech_step = 0;
	memcpy(self->mech_goal, goal, sizeof(self->mech_goal));
	load_step(self);
	return TRUE;
}

/* whether a thin ray down from @x, @top, @z lands on a floor LEAP_LEAST
 * to GAP_FALL below @feet_y; the landing in @out_land */
static gboolean
falls_through(
	LfCollisionWorld *collision,
	gfloat            x,
	gfloat            top,
	gfloat            z,
	gfloat            feet_y,
	gfloat           *out_land
){
	static const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	LfCollisionHit hit;
	gfloat origin[3];

	origin[0] = x;
	origin[1] = top;
	origin[2] = z;
	if (!lf_collision_world_raycast(collision, origin, down, top - feet_y + GAP_FALL, &hit))
		return FALSE;
	if (hit.position[1] > feet_y - LEAP_LEAST || hit.position[1] < feet_y - GAP_FALL)
		return FALSE;
	if (out_land != NULL)
		memcpy(out_land, hit.position, sizeof(gfloat) * 3);
	return TRUE;
}

/*
 * find_gap:
 * M24: the mechanism used opened no route on the mesh, but its object
 * may have uncovered a gap the mesh's samples are too coarse to see (a
 * tomb's lid over a shaft barely wider than a walker): the box the
 * object filled before its use (self->mech_lo, mech_hi) is searched for
 * a point a walker falls through, GAP_CLEAR clear every way, landing on
 * a floor from which the goal has a route.  The most open one is kept
 * in self->drop_at.  FALSE when there is none.
 */
static gboolean
find_gap(
	LfAgent      *self,
	const gfloat *goal
){
	g_autoptr(GError) error = NULL;
	LfWorld *world = agent_world(self);
	LfCollisionWorld *collision;
	LfNavigator *grid;
	gfloat feet[3];
	gfloat top;
	gfloat x;
	gfloat z;
	gint best_open = -1;

	if (world == NULL || (collision = lf_world_get_collision(world)) == NULL)
		return FALSE;
	grid = lf_navigator_ensure_for_world(world, &error);
	if (grid == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	top = self->mech_hi[1] + 0.5f;
	for (x = self->mech_lo[0]; x <= self->mech_hi[0]; x += GAP_STEP) {
		for (z = self->mech_lo[2]; z <= self->mech_hi[2]; z += GAP_STEP) {
			g_autofree gfloat *rest = NULL;
			gfloat land[3];
			gfloat floor[3];
			gint open;
			gint k;
			guint n;

			if (!falls_through(collision, x, top, z, feet[1], land))
				continue;
			/* clear GAP_CLEAR every way, then counted how far beyond */
			if (!falls_through(collision, x - GAP_CLEAR, top, z, feet[1], NULL) ||
			    !falls_through(collision, x + GAP_CLEAR, top, z, feet[1], NULL) ||
			    !falls_through(collision, x, top, z - GAP_CLEAR, feet[1], NULL) ||
			    !falls_through(collision, x, top, z + GAP_CLEAR, feet[1], NULL))
				continue;
			open = 0;
			for (k = 0; k < 8; k++) {
				gdouble a = (gdouble)k * G_PI / 4.0;

				if (falls_through(collision, x + (gfloat)sin(a) * GAP_CLEAR * 2.0f, top,
				                  z + (gfloat)cos(a) * GAP_CLEAR * 2.0f, feet[1], NULL))
					open++;
			}
			if (open <= best_open)
				continue;
			/* the landing must lead to the goal */
			if (!lf_navigator_project_near(grid, land, NULL, 1.0f, floor))
				continue;
			if (lf_navigator_get_region(grid, floor) != lf_navigator_get_region(grid, goal) &&
			    (rest = lf_navigator_find_path(grid, floor, goal, 0, NULL, NULL, NULL, &n, NULL)) == NULL)
				continue;
			best_open = open;
			self->drop_at[0] = x;
			self->drop_at[1] = feet[1];
			self->drop_at[2] = z;
		}
	}
	if (best_open < 0)
		return FALSE;
	g_debug("agent: the mechanism %" G_GUINT64_FORMAT " opened a gap at (%.1f %.1f %.1f): walked into",
	        self->mech, (gdouble)self->drop_at[0], (gdouble)self->drop_at[1], (gdouble)self->drop_at[2]);
	return TRUE;
}

/*
 * find_open_gap:
 * M24: a goal with no route, before any lever: an action object already
 * moved off its start (a tomb's lid a past visit swung aside, kept by the
 * save) may stand clear of a gap under where it started; used, it would
 * close it (the walk to the King of Worms found "no path" from such a
 * save).  The first such gap leading to the goal is walked into
 * (self->mech_open: the object is neither used nor thrown back).
 */
static gboolean
find_open_gap(
	LfAgent      *self,
	const gfloat *goal
){
	LfWorld *world = agent_world(self);
	LfScene *scene;
	guint i;

	if (world == NULL || (scene = lf_world_get_scene(world)) == NULL ||
	    lf_world_get_space(world) == LF_SPACE_EXTERIOR)
		return FALSE;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object = lf_scene_get_object(scene, i);
		const LfSceneObjectAction *action;
		LfTransform start;
		gfloat min[3];
		gfloat max[3];
		gfloat now_lo[3];
		gfloat now_hi[3];
		guint64 load_id;
		guint corner;
		guint k;

		if (object == NULL || lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_ACTION ||
		    (action = lf_scene_object_get_action(object)) == NULL || !moving_action(action->kind))
			continue;
		load_id = lf_scene_object_get_load_id(object);
		if (g_hash_table_contains(self->used_mechs, &load_id))
			continue;
		/* the box it filled at its start, against the one it fills now */
		lf_scene_object_get_start_transform(object, &start);
		lf_scene_object_get_local_bounds(object, min, max);
		for (k = 0; k < 3; k++) {
			self->mech_lo[k] = G_MAXFLOAT;
			self->mech_hi[k] = -G_MAXFLOAT;
		}
		for (corner = 0; corner < 8; corner++) {
			gfloat p[3];
			gfloat q[3];

			p[0] = (corner & 1u) ? max[0] : min[0];
			p[1] = (corner & 2u) ? max[1] : min[1];
			p[2] = (corner & 4u) ? max[2] : min[2];
			lf_transform_apply(&start, p, q);
			for (k = 0; k < 3; k++) {
				self->mech_lo[k] = MIN(self->mech_lo[k], q[k]);
				self->mech_hi[k] = MAX(self->mech_hi[k], q[k]);
			}
		}
		lf_scene_object_get_world_bounds(object, now_lo, now_hi);
		if (fabsf((now_lo[0] + now_hi[0]) - (self->mech_lo[0] + self->mech_hi[0])) < 0.4f &&
		    fabsf((now_lo[1] + now_hi[1]) - (self->mech_lo[1] + self->mech_hi[1])) < 0.4f &&
		    fabsf((now_lo[2] + now_hi[2]) - (self->mech_lo[2] + self->mech_hi[2])) < 0.4f)
			continue;
		self->mech = load_id;
		if (!find_gap(self, goal)) {
			self->mech = 0;
			continue;
		}
		{
			guint64 *key = g_new(guint64, 1);

			*key = load_id;
			g_hash_table_add(self->used_mechs, key);
		}
		self->mech_open = TRUE;
		self->mech_phase = 4;
		self->mech_time = 0.0;
		self->mech_tries++;
		memcpy(self->mech_goal, goal, sizeof(self->mech_goal));
		g_debug("agent: no route; the gap under %" G_GUINT64_FORMAT ", moved already, is walked into", load_id);
		return TRUE;
	}
	return FALSE;
}

/* the name of the dungeon the walker is in, NULL outside one */
static const gchar *
dungeon_name(LfAgent *self)
{
	LfWorld *world = agent_world(self);

	if (world == NULL || lf_world_get_space(world) != LF_SPACE_DUNGEON || lf_world_get_location(world) == NULL)
		return NULL;
	return lf_location_get_name(lf_world_get_location(world));
}

/* M24: a gap fallen through, kept for a flight back up (gap_flight()) */
static void
remember_gap(
	LfAgent      *self,
	const gfloat *land
){
	AgentGap gap;

	if (dungeon_name(self) == NULL)
		return;
	if (self->gaps->len >= GAPS_KEPT)
		g_array_remove_index(self->gaps, 0);
	memset(&gap, 0, sizeof(gap));
	gap.location = g_strdup(dungeon_name(self));
	memcpy(gap.rim, self->drop_rim, sizeof(gap.rim));
	memcpy(gap.gap, self->drop_at, sizeof(gap.gap));
	memcpy(gap.land, land, sizeof(gap.land));
	g_array_append_val(self->gaps, gap);
}

/*
 * gap_flight:
 * M24: a goal with no route, flight on: a gap this dungeon's walker fell
 * through from the goal's side (Scourg Barrow's tomb shaft, one way on
 * foot: no climb gets out of it, and the flight search's lattice is too
 * coarse for it) is flown back up: over its landing, straight up through
 * it to GAP_OVER over the rim, across to the floor it was entered from.
 * FALSE when no kept gap serves.
 */
static gboolean
gap_flight(
	LfAgent      *self,
	const gfloat *goal
){
	g_autoptr(GError) error = NULL;
	LfWorld *world = agent_world(self);
	const gchar *here = dungeon_name(self);
	LfNavigator *grid;
	gfloat feet[3];
	guint feet_region;
	guint i;

	if (!self->flight || here == NULL || world == NULL ||
	    (grid = lf_navigator_ensure_for_world(world, &error)) == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	feet_region = lf_navigator_get_region(grid, feet);
	for (i = self->gaps->len; i > 0; i--) {
		const AgentGap *gap = &g_array_index(self->gaps, AgentGap, i - 1);
		g_autofree gfloat *rest = NULL;
		gfloat *points;
		guint n;

		if (g_strcmp0(gap->location, here) != 0 || feet_region == 0 ||
		    lf_navigator_get_region(grid, gap->land) != feet_region)
			continue;
		/* M24: one region is no walk there since jump links and drops
		 * join regions one way (Scourg Barrow: the landing of a gap
		 * high above, its region the deepest floor's): a route to the
		 * landing, or the feet on it */
		if (flat_distance(feet, gap->land) > 1.0f || fabsf(feet[1] - gap->land[1]) > STEP_HEIGHT) {
			DoorQuery doors;
			gfloat *to_land;
			guint n_land;

			memset(&doors, 0, sizeof(doors));
			doors.scene = lf_world_get_scene(world);
			doors.session = self->session;
			doors.actions = lf_session_get_action_system(self->session);
			doors.leaps = TRUE;
			doors.drops = one_way_ok(self);
			doors.jumps = self->flight;
			to_land = lf_navigator_find_path(grid, feet, gap->land, 0, door_links, &doors, NULL, &n_land, NULL);
			if (to_land == NULL)
				continue;
			g_free(to_land);
		}
		if (lf_navigator_get_region(grid, gap->rim) != lf_navigator_get_region(grid, goal) &&
		    (rest = lf_navigator_find_path(grid, gap->rim, goal, 0, NULL, NULL, NULL, &n, NULL)) == NULL)
			continue;
		/* away from its landing: walked there first, then flown */
		if (flat_distance(feet, gap->land) > 1.0f || fabsf(feet[1] - gap->land[1]) > STEP_HEIGHT) {
			self->gap_walk = TRUE;
			memcpy(self->gap_to, gap->land, sizeof(self->gap_to));
			g_debug("agent: to the landing of the gap at %.1f %.1f %.1f, to fly back up it", (gdouble)gap->gap[0],
			        (gdouble)gap->gap[1], (gdouble)gap->gap[2]);
			return TRUE;
		}
		self->fly_tried = TRUE;
		/* the feet, over the landing, up the gap, over the rim, down */
		points = g_new(gfloat, 15);
		memcpy(&points[0], feet, sizeof(gfloat) * 3);
		points[3] = gap->land[0];
		points[4] = feet[1] + 0.5f;
		points[5] = gap->land[2];
		points[6] = gap->gap[0];
		points[7] = gap->rim[1] + GAP_OVER;
		points[8] = gap->gap[2];
		points[9] = gap->rim[0];
		points[10] = gap->rim[1] + GAP_OVER;
		points[11] = gap->rim[2];
		memcpy(&points[12], gap->rim, sizeof(gfloat) * 3);
		points[13] += 0.1f;
		g_clear_pointer(&self->fly_points, g_free);
		self->fly_points = points;
		self->fly_count = 5;
		self->fly_index = 1;
		g_debug("agent: a flight back up the gap at %.1f %.1f %.1f", (gdouble)gap->gap[0], (gdouble)gap->gap[1],
		        (gdouble)gap->gap[2]);
		return TRUE;
	}
	return FALSE;
}


/*
 * hop_ahead:
 * M24: the route's next leg a jump link (a pit's gap the mesh joins,
 * taken with flight on: door_links()): a leg HOP_LEAST or longer (flat)
 * with no floor under its middle within HOP_FLOOR of its lower end.
 * From within HOP_TAKE_OFF of its take-off the hop is flown (a short
 * flight search to the landing, fly_tick()); the route goes on from the
 * landing.  A leg up or down (a leap) the walker is stuck on is flown
 * the same way.  TRUE when the hop starts.
 */
static gboolean
hop_ahead(
	LfAgent      *self,
	const gfloat *feet
){
	g_autoptr(GError) error = NULL;
	LfWorld *world = agent_world(self);
	LfCollisionWorld *collision;
	LfNavigator *grid;
	const gfloat *from;
	const gfloat *to;
	gfloat middle[3];
	gfloat floor[3];
	gfloat landing[3];
	gfloat *points;
	guint n;

	if (!self->flight || self->path_direct || self->path == NULL || self->path_index < 3 ||
	    self->path_index + 3 > self->path_floats || self->fly_points != NULL || world == NULL ||
	    lf_world_get_space(world) == LF_SPACE_EXTERIOR || (collision = lf_world_get_collision(world)) == NULL)
		return FALSE;
	from = &self->path[self->path_index - 3];
	to = &self->path[self->path_index];
	/* a leg up or down the walker is stuck on (more than the motor's
	 * step: a lift's platform at the bottom of Lysandus' Tomb stands
	 * 0.87 m over the floor and the climb onto it never mantled) is
	 * flown too, from where the feet are */
	if (self->stuck_count >= 2 && fabsf(to[1] - feet[1]) > LF_PLAYER_MOTOR_STEP_HEIGHT &&
	    flat_distance(feet, to) < HOP_TAKE_OFF * 4.0f) {
		g_debug("agent: stuck on a leap's leg at %.1f %.1f %.1f: flown", (gdouble)feet[0], (gdouble)feet[1],
		        (gdouble)feet[2]);
	} else {
		if (flat_distance(from, to) < HOP_LEAST || flat_distance(from, to) > HOP_MOST ||
		    flat_distance(feet, from) > HOP_TAKE_OFF ||
		    fabsf(feet[1] - from[1]) > STEP_HEIGHT)
			return FALSE;
		/* the floor under the leg's middle: none, or under the lower end */
		grid = lf_navigator_ensure_for_world(world, &error);
		if (grid == NULL)
			return FALSE;
		middle[0] = (from[0] + to[0]) * 0.5f;
		middle[1] = MAX(from[1], to[1]);
		middle[2] = (from[2] + to[2]) * 0.5f;
		if (lf_navigator_project(grid, middle, floor) && floor[1] >= MIN(from[1], to[1]) - HOP_FLOOR &&
		    flat_distance(floor, middle) < 0.5f)
			return FALSE;
	}
	/* the same spot again: HOP_TRIES at most */
	if (self->hop_tries > 0 && flat_distance(feet, self->hop_from) < 0.5f &&
	    fabsf(feet[1] - self->hop_from[1]) < 0.5f) {
		if (self->hop_tries >= HOP_TRIES)
			return FALSE;
		self->hop_tries++;
	} else {
		self->hop_tries = 1;
		memcpy(self->hop_from, feet, sizeof(self->hop_from));
	}
	memcpy(landing, to, sizeof(landing));
	landing[1] += 0.1f;
	points = lf_flight_path_find(collision, feet, landing, LF_PLAYER_MOTOR_RADIUS, LF_PLAYER_MOTOR_STANDING_HEIGHT,
	                             0.0f, HOP_SEARCH, &n, NULL);
	if (points == NULL || n < 6) {
		g_free(points);
		return FALSE;
	}
	g_clear_pointer(&self->fly_points, g_free);
	self->fly_points = points;
	self->fly_count = n / 3;
	self->fly_index = 1;
	self->fly_best = G_MAXFLOAT;
	self->fly_still = 0.0;
	self->fly_hop = TRUE;
	g_debug("agent: a hop over the gap from %.1f %.1f %.1f to %.1f %.1f %.1f", (gdouble)from[0], (gdouble)from[1],
	        (gdouble)from[2], (gdouble)to[0], (gdouble)to[1], (gdouble)to[2]);
	return TRUE;
}

/*
 * follow_mechanism:
 * One tick of the walk to the lever (the shared walker toward its
 * floor), its use (lf_activation_activate_object(), as a player in
 * reach), and the wait while the dungeon moves.  Then the space's
 * navigator is baked again where the objects stand now and the goal is
 * planned afresh.
 */
static void
follow_mechanism(
	LfAgent  *self,
	gboolean  run,
	gdouble   delta
){
	LfWorld *world = agent_world(self);
	LfActionSystem *actions = lf_session_get_action_system(self->session);
	LfActivation *activation = lf_session_get_activation(self->session);
	LfSceneObject *object;
	gfloat middle[3];
	gfloat feet[3];

	object = world != NULL && lf_world_get_scene(world) != NULL ?
	         lf_scene_find_object(lf_world_get_scene(world), self->mech) : NULL;
	if (object == NULL || actions == NULL || activation == NULL) {
		self->mech = 0;
		self->mech_phase = 0;
		return;
	}
	object_middle(object, middle);
	lf_session_get_player_position(self->session, feet);
	if (self->mech_phase == 1) {
		gboolean there;

		self->in_mech = TRUE;
		/* a ride's floor is the mover's top: walked onto, not near */
		there = follow(self, self->mech_at, riding_step(self) ? MECH_ON : MECH_REACH * 0.5f, run, delta);
		self->in_mech = FALSE;
		if (self->status != LF_AGENT_STATUS_RUNNING)
			return;
		/* M24: a trigger the feet set off (a plate, a teleporter walked
		 * into): walked onto, its middle, until it ran */
		if (self->mech_plan != NULL &&
		    g_array_index(self->mech_plan, LfAgentMechStep, self->mech_step).walk_on) {
			if (!there && self->mech_onto == 0.0)
				return;
			if (self->mech_onto == 0.0)
				self->mech_count = lf_action_system_get_activation_count(actions, object);
			self->mech_onto += delta;
			if (lf_action_system_get_activation_count(actions, object) == self->mech_count &&
			    self->mech_onto < MECH_ONTO) {
				face(self, middle);
				walk_yaw(self, atan2((gdouble)(middle[0] - feet[0]), (gdouble)(middle[2] - feet[2])) * 180.0 / G_PI,
				         0.0f, FALSE, FALSE);
				return;
			}
			g_debug("agent: the mechanism %" G_GUINT64_FORMAT " walked onto (%s)", self->mech,
			        lf_action_system_get_activation_count(actions, object) != self->mech_count ? "it ran" : "nothing");
			self->mech_phase = 2;
			self->mech_time = 0.0;
			return;
		}
		if (!there && (riding_step(self) ||
		               !(flat_distance(feet, middle) <= MECH_REACH && fabsf(feet[1] + 1.0f - middle[1]) < STEP_HEIGHT)))
			return;
		{
			LfActivationResult result;
			guint64 *key;

			stand(self);
			face(self, middle);
			lf_scene_object_get_world_bounds(object, self->mech_lo, self->mech_hi);
			memset(&result, 0, sizeof(result));
			(void)lf_activation_activate_object(activation, object, &result, NULL);
			key = g_new(guint64, 1);
			*key = self->mech;
			g_hash_table_add(self->used_mechs, key);
			g_debug("agent: the mechanism %" G_GUINT64_FORMAT " used (%s)", self->mech,
			        lf_enum_to_nick(LF_TYPE_ACTIVATION_OUTCOME, (gint)result.outcome));
		}
		self->mech_phase = 2;
		self->mech_time = 0.0;
		return;
	}
	/* --- M24: into a gap it opened: the floor beside it, then over the rim --- */
	if (self->mech_phase == 4) {
		gfloat near[3];
		g_autoptr(GError) error = NULL;
		LfNavigator *grid = world != NULL ? lf_navigator_ensure_for_world(world, &error) : NULL;

		if (grid == NULL || !lf_navigator_project_near(grid, self->drop_at, feet, GAP_NEAR, near))
			memcpy(near, feet, sizeof(near));
		self->in_mech = TRUE;
		(void)follow(self, near, 0.4f, run, delta);
		self->in_mech = FALSE;
		if (self->status != LF_AGENT_STATUS_RUNNING)
			return;
		if (flat_distance(feet, near) > 0.6f)
			return;
		self->mech_phase = 5;
		self->mech_time = 0.0;
		self->drop_from = feet[1];
		memcpy(self->drop_rim, feet, sizeof(self->drop_rim));
		return;
	}
	if (self->mech_phase == 5) {
		self->mech_time += delta;
		if (feet[1] < self->drop_from - LEAP_LEAST) {
			LfPlayerMotor *motor = lf_session_get_player_motor(self->session);

			/* fell through: once landed, the goal afresh from the floor
			 * below */
			stand(self);
			if (motor != NULL && !lf_player_motor_is_grounded(motor) && self->mech_time < GAP_JUMP * 2.0)
				return;
			g_debug("agent: into the gap of %" G_GUINT64_FORMAT ": landed at %.1f", self->mech, (gdouble)feet[1]);
			remember_gap(self, feet);
			self->mech_open = FALSE;
			stand(self);
			self->mech = 0;
			self->mech_phase = 0;
			reset_walker(self);
			return;
		}
		if (self->mech_time < GAP_JUMP) {
			face(self, self->drop_at);
			walk_yaw(self, atan2((gdouble)(self->drop_at[0] - feet[0]), (gdouble)(self->drop_at[2] - feet[2])) *
			         180.0 / G_PI, 0.0f, FALSE, FALSE);
			return;
		}
		/* never fell: the lever is thrown back, as below (one found moved
		 * is left as it stood) */
		if (self->mech_open) {
			g_debug("agent: the gap of %" G_GUINT64_FORMAT " was not reached", self->mech);
			self->mech_open = FALSE;
			self->mech = 0;
			self->mech_phase = 0;
			reset_walker(self);
			return;
		}
		{
			LfActivationResult result;

			memset(&result, 0, sizeof(result));
			(void)lf_activation_activate_object(activation, object, &result, NULL);
		}
		g_debug("agent: the gap of %" G_GUINT64_FORMAT " was not reached: used again", self->mech);
		self->mech_phase = 3;
		self->mech_time = 0.0;
		return;
	}
	/* --- M24: a ride left on the way: as the platform passes the floor
	 * beside the shaft (within OFF_HEIGHT of it), the feet walk onto it;
	 * there, the next use without waiting for the mover's rest --- */
	if (self->mech_plan != NULL &&
	    g_array_index(self->mech_plan, LfAgentMechStep, self->mech_step).step_off) {
		const LfAgentMechStep *step = &g_array_index(self->mech_plan, LfAgentMechStep, self->mech_step);

		self->mech_time += delta;
		if (!self->mech_off && fabsf(feet[1] - step->off[1]) < OFF_HEIGHT)
			self->mech_off = TRUE;
		if (self->mech_off && !(flat_distance(feet, step->off) <= OFF_REACH &&
		                        fabsf(feet[1] - step->off[1]) < OFF_HEIGHT)) {
			if (self->mech_time < MECH_WAIT) {
				face(self, step->off);
				walk_yaw(self, atan2((gdouble)(step->off[0] - feet[0]), (gdouble)(step->off[2] - feet[2])) *
				         180.0 / G_PI, 0.0f, FALSE, FALSE);
				return;
			}
		} else if (!self->mech_off && self->mech_time < MECH_WAIT) {
			stand(self);
			return;
		}
		stand(self);
		g_debug("agent: the ride of %" G_GUINT64_FORMAT " left at (%.1f %.1f %.1f)%s", self->mech,
		        (gdouble)feet[0], (gdouble)feet[1], (gdouble)feet[2],
		        self->mech_time >= MECH_WAIT ? ": the floor was not reached in time" : "");
		self->mech_off = FALSE;
		lf_navigator_forget_for_world(world);
		self->mech_step++;
		if (self->mech_step < self->mech_plan->len) {
			load_step(self);
			reset_walker(self);
			return;
		}
		g_clear_pointer(&self->mech_plan, g_array_unref);
		self->mech = 0;
		self->mech_phase = 0;
		reset_walker(self);
		return;
	}
	/* --- the dungeon moving --- */
	stand(self);
	self->mech_time += delta;
	if ((self->mech_time < 0.5 || lf_action_system_get_moving_count(actions) > 0) && self->mech_time < MECH_WAIT)
		return;
	lf_navigator_forget_for_world(world);
	/* M24: the planner's uses: the next one, else the goal afresh */
	if (self->mech_plan != NULL) {
		self->mech_step++;
		if (self->mech_step < self->mech_plan->len) {
			load_step(self);
			reset_walker(self);
			return;
		}
		g_clear_pointer(&self->mech_plan, g_array_unref);
		self->mech = 0;
		self->mech_phase = 0;
		reset_walker(self);
		return;
	}
	if (self->mech_phase == 2) {
		/* the way did not open: the lever is thrown back, so the
		 * dungeon stands as it was found (a lift moved away is a way
		 * lost) */
		plan(self, self->mech_goal);
		if (self->path == NULL && !self->path_direct && find_gap(self, self->mech_goal)) {
			self->mech_phase = 4;
			self->mech_time = 0.0;
			reset_walker(self);
			return;
		}
		if (self->path == NULL && !self->path_direct) {
			LfActivationResult result;

			memset(&result, 0, sizeof(result));
			(void)lf_activation_activate_object(activation, object, &result, NULL);
			g_debug("agent: the mechanism %" G_GUINT64_FORMAT " opened no way: used again", self->mech);
			self->mech_phase = 3;
			self->mech_time = 0.0;
			return;
		}
	}
	self->mech = 0;
	self->mech_phase = 0;
	reset_walker(self);
}

/* whether @trigger's action chain (MECH_HOPS deep) sets off @target */
static gboolean
chain_contains(
	LfScene       *scene,
	LfSceneObject *trigger,
	guint64        target
){
	LfSceneObject *object = trigger;
	guint hops;

	for (hops = 0; object != NULL && hops < MECH_HOPS; hops++) {
		const LfSceneObjectAction *action = lf_scene_object_get_action(object);

		if (action == NULL || action->next_load_id == 0 ||
		    action->next_load_id == lf_scene_object_get_load_id(trigger))
			return FALSE;
		if (action->next_load_id == target)
			return TRUE;
		object = lf_scene_find_object(scene, action->next_load_id);
	}
	return FALSE;
}

/* whether @object is a wall its own action moves (lf-nav-mesh.c tags
 * the floor at its foot as a doorway) */
static gboolean
moving_wall(LfSceneObject *object)
{
	const LfSceneObjectAction *action = lf_scene_object_get_action(object);
	gfloat lo[3];
	gfloat hi[3];

	if (lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_ACTION || action == NULL ||
	    !moving_action(action->kind) || action->kind == LF_ACTION_KIND_UNLOCK_DOOR ||
	    action->kind == LF_ACTION_KIND_OPEN_DOOR)
		return FALSE;
	lf_scene_object_get_world_bounds(object, lo, hi);
	return hi[1] - lo[1] >= WALL_MIN_HEIGHT;
}

/*
 * wall_ahead:
 * M24: a moving wall standing across the way from @feet to @corner
 * within WALL_AHEAD (its box, flat, WALL_MARGIN wider; its foot at the
 * feet's floor give or take STEP_HEIGHT), not tried yet this goal: the
 * walker goes for what moves it, the wall itself when a player in reach
 * sets it off, else the nearest lever or button on the walker's side
 * whose action chain reaches it (follow_mechanism(): walked to, used,
 * the motion waited for, the mesh baked again).  TRUE when a mechanism
 * was taken on.
 */
static gboolean
wall_ahead(
	LfAgent      *self,
	const gfloat *feet,
	const gfloat *corner,
	const gfloat *goal
){
	g_autoptr(GError) error = NULL;
	LfWorld *world = agent_world(self);
	LfActionSystem *actions = lf_session_get_action_system(self->session);
	LfNavigator *grid;
	LfScene *scene;
	LfSceneObject *wall = NULL;
	DoorQuery doors;
	gfloat best_length = G_MAXFLOAT;
	guint64 best = 0;
	guint64 wall_id;
	guint64 *key;
	guint i;

	if (world == NULL || actions == NULL || (scene = lf_world_get_scene(world)) == NULL ||
	    lf_world_get_space(world) == LF_SPACE_EXTERIOR)
		return FALSE;
	/* --- the wall across the way --- */
	for (i = 0; i < lf_scene_get_object_count(scene) && wall == NULL; i++) {
		LfSceneObject *object = lf_scene_get_object(scene, i);
		gfloat lo[3];
		gfloat hi[3];
		gfloat t;
		guint64 id;

		if (object == NULL || !moving_wall(object))
			continue;
		id = lf_scene_object_get_load_id(object);
		if (g_hash_table_contains(self->tried_walls, &id) || lf_action_system_is_moving(actions, object))
			continue;
		lf_scene_object_get_world_bounds(object, lo, hi);
		if (fabsf(lo[1] - feet[1]) > STEP_HEIGHT * 0.5f)
			continue;
		/* the segment's samples, every 0.2 m up to WALL_AHEAD */
		for (t = 0.0f; t <= 1.0f; t += 0.05f) {
			gfloat p[2];

			p[0] = feet[0] + (corner[0] - feet[0]) * t;
			p[1] = feet[2] + (corner[2] - feet[2]) * t;
			if (flat_distance(feet, (const gfloat[3]){ p[0], feet[1], p[1] }) > WALL_AHEAD)
				break;
			if (p[0] >= lo[0] - WALL_MARGIN && p[0] <= hi[0] + WALL_MARGIN &&
			    p[1] >= lo[2] - WALL_MARGIN && p[1] <= hi[2] + WALL_MARGIN) {
				wall = object;
				break;
			}
		}
	}
	if (wall == NULL)
		return FALSE;
	wall_id = lf_scene_object_get_load_id(wall);
	key = g_new(guint64, 1);
	*key = wall_id;
	g_hash_table_add(self->tried_walls, key);

	/* --- what moves it: itself in reach, else a lever on this side --- */
	grid = lf_navigator_ensure_for_world(world, &error);
	if (grid == NULL)
		return FALSE;
	doors.scene = scene;
	doors.session = self->session;
	doors.jumps = self->flight;
	doors.actions = actions;
	doors.leaps = TRUE;
	doors.drops = FALSE;
	doors.walls = FALSE;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object = lf_scene_get_object(scene, i);
		g_autofree gfloat *path = NULL;
		gfloat middle[3];
		gfloat near[3];
		gfloat length;
		guint64 id;
		guint n;
		guint k;

		if (object == NULL || lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_DOOR ||
		    lf_scene_object_get_action(object) == NULL ||
		    !lf_action_system_accepts(actions, object, LF_ACTION_TRIGGER_DIRECT))
			continue;
		id = lf_scene_object_get_load_id(object);
		if (object != wall && !chain_contains(scene, object, wall_id))
			continue;
		object_middle(object, middle);
		if (!lf_navigator_project_near(grid, middle, feet, MECH_REACH, near) ||
		    fabsf(near[1] + 1.0f - middle[1]) > STEP_HEIGHT)
			continue;
		path = lf_navigator_find_path(grid, feet, near, 0, door_links, &doors, NULL, &n, NULL);
		if (path == NULL && flat_distance(feet, near) > MECH_REACH)
			continue;
		length = 0.0f;
		for (k = 0; path != NULL && k + 6 <= n; k += 3)
			length += flat_distance(&path[k], &path[k + 3]);
		if (length < best_length) {
			best_length = length;
			best = id;
			memcpy(self->mech_at, near, sizeof(near));
		}
	}
	if (best == 0) {
		g_debug("agent: the moving wall %" G_GUINT64_FORMAT " ahead: nothing on this side moves it", wall_id);
		return FALSE;
	}
	self->mech = best;
	memcpy(self->mech_goal, goal, sizeof(self->mech_goal));
	self->mech_phase = 1;
	self->mech_time = 0.0;
	g_debug("agent: the moving wall %" G_GUINT64_FORMAT " ahead: the mechanism %" G_GUINT64_FORMAT
	        " moves it (%.1f m walk)", wall_id, best, (gdouble)best_length);
	return TRUE;
}

/* M24: the walker is on a leap's climb: the corner it heads for is more
 * than a drop link's height (LF_NAV_MESH_MAX_DROP) above the one before
 * it, within LEAP_LEG (flat): a wall the route goes up, not a stair */
#define LEAP_LEG (1.5f)

static gboolean
on_climb_leg(LfAgent *self)
{
	const gfloat *corner;
	const gfloat *before;

	if (self->path_direct || self->path == NULL || self->path_index < 3 || self->path_index + 3 > self->path_floats)
		return FALSE;
	corner = &self->path[self->path_index];
	before = &self->path[self->path_index - 3];
	return corner[1] - before[1] > LF_NAV_MESH_MAX_DROP && flat_distance(corner, before) < LEAP_LEG;
}

/* on the wall of a leap's climb: the feet are on no floor, so the plan is
 * kept until the climb ends */
static gboolean
climbing_up(LfAgent *self)
{
	LfPlayerMotor *motor = lf_session_get_player_motor(self->session);
	LfMotorMode mode;

	if (motor == NULL || !on_climb_leg(self))
		return FALSE;
	mode = lf_player_motor_get_mode(motor);
	return mode == LF_MOTOR_MODE_CLIMB || mode == LF_MOTOR_MODE_HANG;
}

/*
 * plan_flight:
 * M24: a goal nothing walks to, with flight on: a route through the
 * space's collision (lf_flight_path_find(), the player's capsule) from
 * the feet to the goal's floor (or the goal), once a goal.  TRUE when the
 * flight starts (fly_tick() flies it).
 */
static gboolean
plan_flight(
	LfAgent      *self,
	const gfloat *goal
){
	g_autoptr(GError) error = NULL;
	LfWorld *world = agent_world(self);
	LfCollisionWorld *collision;
	LfNavigator *grid;
	DoorQuery doors;
	gfloat feet[3];
	gfloat target[3];
	gfloat *points;
	guint dead_ends = 0;
	guint first_dead = G_MAXUINT;
	guint n;

	self->fly_tried = TRUE;
	if (!self->flight || world == NULL || (collision = lf_world_get_collision(world)) == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	memcpy(target, goal, sizeof(target));
	grid = lf_navigator_ensure_for_world(world, &error);
	memset(&doors, 0, sizeof(doors));
	doors.scene = lf_world_get_scene(world);
	doors.session = self->session;
	doors.actions = lf_session_get_action_system(self->session);
	doors.leaps = TRUE;
	doors.drops = one_way_ok(self);
	doors.jumps = TRUE;
	if (grid != NULL && !lf_navigator_project_near(grid, goal, NULL, GOAL_NEAR_RADIUS, target))
		memcpy(target, goal, sizeof(target));
	target[1] += 0.1f;
	points = lf_flight_path_find(collision, feet, target, LF_PLAYER_MOTOR_RADIUS, LF_PLAYER_MOTOR_STANDING_HEIGHT,
	                             0.0f, FLY_SEARCH, &n, NULL);
	/* not in one flight: a hop to the mesh's floor nearest the goal that
	 * a flight from here reaches (FLY_HOP_CANDIDATES of them, nearer the
	 * goal than the feet by FLY_HOP_GAIN), the walk planned from there */
	if ((points == NULL || n < 6) && grid != NULL && LF_IS_NAV_MESH(grid)) {
		g_autoptr(GArray) floors = g_array_new(FALSE, FALSE, sizeof(gfloat));
		g_autofree gboolean *reached = NULL;
		gfloat here = sqrtf((feet[0] - goal[0]) * (feet[0] - goal[0]) + (feet[1] - goal[1]) * (feet[1] - goal[1]) +
		                    (feet[2] - goal[2]) * (feet[2] - goal[2]));
		guint count = lf_navigator_get_node_count(grid);
		guint i;
		guint k;

		g_free(points);
		points = NULL;
		/* the candidates: every polygon's floor nearer the goal than the
		 * feet by FLY_HOP_GAIN, thinned to FLY_HOP_CANDIDATES */
		{
			guint stride = MAX(1u, count / FLY_HOP_CANDIDATES);

			for (i = 0; i < count; i += stride) {
				gfloat f[3];
				gfloat d;

				if (!lf_nav_mesh_get_floor_point(LF_NAV_MESH(grid), i, f))
					continue;
				d = sqrtf((f[0] - goal[0]) * (f[0] - goal[0]) + (f[1] - goal[1]) * (f[1] - goal[1]) +
				          (f[2] - goal[2]) * (f[2] - goal[2]));
				if (d > here - FLY_HOP_GAIN)
					continue;
				f[1] += 0.1f;
				g_array_append_vals(floors, f, 3);
			}
		}
		if (floors->len > 0) {
			reached = g_new0(gboolean, floors->len / 3);
			if (lf_flight_path_reach(collision, feet, (const gfloat *)(gpointer)floors->data, floors->len,
			                         LF_PLAYER_MOTOR_RADIUS, LF_PLAYER_MOTOR_STANDING_HEIGHT, 0.0f, FLY_SEARCH,
			                         reached, NULL) > 0) {
				/* the reached floor nearest the goal first */
				for (k = 0; k < FLY_HOP_TRIES && points == NULL; k++) {
					gfloat best_d = G_MAXFLOAT;
					guint best = G_MAXUINT;

					for (i = 0; i < floors->len / 3; i++) {
						const gfloat *f = &g_array_index(floors, gfloat, i * 3);
						gfloat d;

						if (!reached[i])
							continue;
						d = sqrtf((f[0] - goal[0]) * (f[0] - goal[0]) + (f[1] - goal[1]) * (f[1] - goal[1]) +
						          (f[2] - goal[2]) * (f[2] - goal[2]));
						if (d < best_d) {
							best_d = d;
							best = i;
						}
					}
					if (best == G_MAXUINT)
						break;
					reached[best] = FALSE;
					/* M24: a landing the walk goes on from to the goal (in
					 * Woodborne Hall the floor nearest the knight lay 6 m
					 * under his room with no way up, and the walk stuck
					 * there): no route from it, the next one */
					{
						g_autofree gfloat *onward = NULL;
						guint n_onward;
						gfloat at[3];

						memcpy(at, &g_array_index(floors, gfloat, best * 3), sizeof(at));
						at[1] -= 0.1f;
						onward = lf_navigator_find_path(grid, at, goal, 0, door_links, &doors, NULL, &n_onward, NULL);
						if (onward == NULL && flat_distance(at, goal) > GOAL_NEAR_RADIUS &&
						    ++dead_ends <= FLY_HOP_DEAD_ENDS) {
							if (first_dead == G_MAXUINT)
								first_dead = best;
							k--;
							continue;
						}
					}
					memcpy(target, &g_array_index(floors, gfloat, best * 3), sizeof(target));
					points = lf_flight_path_find(collision, feet, target, LF_PLAYER_MOTOR_RADIUS,
					                             LF_PLAYER_MOTOR_STANDING_HEIGHT, 0.0f, FLY_SEARCH, &n, NULL);
				}
				/* every landing a dead end: the nearest the goal still
				 * (the Mantellan Crux: no floor a flight reaches has a
				 * route on, and a hop is how its search goes on) */
				if (points == NULL && first_dead != G_MAXUINT) {
					memcpy(target, &g_array_index(floors, gfloat, first_dead * 3), sizeof(target));
					points = lf_flight_path_find(collision, feet, target, LF_PLAYER_MOTOR_RADIUS,
					                             LF_PLAYER_MOTOR_STANDING_HEIGHT, 0.0f, FLY_SEARCH, &n, NULL);
				}
			}
		}
	}
	if (points == NULL || n < 6) {
		g_free(points);
		g_debug("agent: no flight from %.1f %.1f %.1f to %.1f %.1f %.1f", (gdouble)feet[0], (gdouble)feet[1],
		        (gdouble)feet[2], (gdouble)target[0], (gdouble)target[1], (gdouble)target[2]);
		return FALSE;
	}
	g_clear_pointer(&self->fly_points, g_free);
	self->fly_points = points;
	self->fly_count = n / 3;
	self->fly_index = 1;
	g_debug("agent: a flight of %u legs to %.1f %.1f %.1f", self->fly_count - 1, (gdouble)target[0],
	        (gdouble)target[1], (gdouble)target[2]);
	self->fly_best = G_MAXFLOAT;
	self->fly_still = 0.0;
	return TRUE;
}

/*
 * fly_to_door:
 * A flight (plan_flight()) to the eyes' height before @door, DOOR_FRONT
 * out from it toward @feet, which stand under it: the door is then
 * tried from the air (tick_waypoint()).  FALSE when there is no flight.
 */
static gboolean
fly_to_door(
	LfAgent      *self,
	const gfloat *feet,
	const gfloat *door
){
	gfloat front[3];
	gfloat dx;
	gfloat dz;
	gfloat length;

	dx = feet[0] - door[0];
	dz = feet[2] - door[2];
	length = sqrtf(dx * dx + dz * dz);
	if (length < 0.01f)
		return FALSE;
	front[0] = door[0] + dx / length * DOOR_FRONT;
	front[1] = door[1] - (LF_PLAYER_MOTOR_STANDING_HEIGHT - LF_PLAYER_MOTOR_EYE_OFFSET);
	front[2] = door[2] + dz / length * DOOR_FRONT;
	return plan_flight(self, front);
}

/* M24: the player's levitation ended (each bundle with a Levitate
 * effect removed): after a hop the route goes on on foot */
static void
end_levitation(LfAgent *self)
{
	LfPlayer *player = lf_session_get_player(self->session);
	LfEffectManager *effects = player != NULL ? lf_entity_get_effects(LF_ENTITY(player)) : NULL;
	guint i;

	if (effects == NULL)
		return;
	for (i = lf_effect_manager_get_bundle_count(effects); i > 0; i--) {
		LfLiveBundle *bundle = lf_effect_manager_get_bundle(effects, i - 1);

		if (bundle != NULL && lf_live_bundle_find_effect(bundle, "Levitate") != NULL)
			lf_effect_manager_remove_bundle(effects, bundle);
	}
}

/* whether the player levitates now */
static gboolean
levitating(LfAgent *self)
{
	LfPlayer *player = lf_session_get_player(self->session);
	LfEffectManager *effects = player != NULL ? lf_entity_get_effects(LF_ENTITY(player)) : NULL;

	return effects != NULL && (lf_effect_manager_get_flags(effects) & LF_ENTITY_EFFECT_FLAGS_LEVITATING) != 0;
}

/*
 * fly_tick:
 * One tick of the flight under way: the spell cast first (the player's
 * own cast; refused, the goal fails "cannot fly"), then the look turned
 * to the next waypoint, pitch included, and forward; waypoints within
 * FLY_REACH are passed.  Past the last one the walk takes over from
 * there.
 */
static void
fly_tick(
	LfAgent *self,
	gdouble  delta
){
	LfMotorInput input;
	gfloat feet[3];
	gdouble dx = 0.0;
	gdouble dy = 0.0;
	gdouble dz = 0.0;

	if (!levitating(self)) {
		g_autoptr(GError) error = NULL;
		LfEffectBundleSettings *spell;

		/* cast: the effect takes hold within FLY_CAST_WAIT (the cast's
		 * release), else the flight fails */
		if (self->fly_cast > 0.0) {
			self->fly_cast += delta;
			stand(self);
			if (self->fly_cast < FLY_CAST_WAIT)
				return;
			g_debug("agent: the flight's spell %s did not take hold", self->flight_spell);
			g_clear_pointer(&self->fly_points, g_free);
			finish(self, LF_AGENT_STATUS_FAILED, "cannot fly");
			return;
		}
		spell = lf_player_actions_find_spell(self->session, self->flight_spell);
		if (spell == NULL || !lf_player_actions_cast_spell(self->session, spell, &error)) {
			g_debug("agent: the flight's spell %s: %s", self->flight_spell,
			        error != NULL ? error->message : "not in the spellbook");
			g_clear_pointer(&self->fly_points, g_free);
			finish(self, LF_AGENT_STATUS_FAILED, "cannot fly");
			return;
		}
		g_debug("agent: %s cast for the flight", self->flight_spell);
		self->fly_cast = delta;
		stand(self);
		return;
	}
	self->fly_cast = 0.0;
	lf_session_get_player_position(self->session, feet);
	while (self->fly_index < self->fly_count) {
		const gfloat *w = &self->fly_points[self->fly_index * 3];

		dx = (gdouble)(w[0] - feet[0]);
		dy = (gdouble)(w[1] - feet[1]);
		dz = (gdouble)(w[2] - feet[2]);
		if (sqrt(dx * dx + dy * dy + dz * dz) > (gdouble)FLY_REACH)
			break;
		/* a hop's landing: on it, not beside it (the levitation ends
		 * there: a lift's platform reached within FLY_REACH left the
		 * feet at its foot) */
		if (self->fly_hop && self->fly_index + 1 >= self->fly_count &&
		    (sqrt(dx * dx + dz * dz) > (gdouble)HOP_LAND || dy > 0.05))
			break;
		self->fly_index++;
		self->fly_best = G_MAXFLOAT;
		self->fly_still = 0.0;
	}
	/* no nearer for FLY_STILL: planned again from here */
	if (self->fly_index < self->fly_count) {
		gfloat d = (gfloat)sqrt(dx * dx + dy * dy + dz * dz);

		if (d < self->fly_best - FLY_GAIN) {
			self->fly_best = d;
			self->fly_still = 0.0;
		} else {
			self->fly_still += delta;
		}
		if (self->fly_still >= FLY_STILL && self->fly_hop) {
			g_debug("agent: the hop hangs at %.1f %.1f %.1f: walked on", (gdouble)feet[0], (gdouble)feet[1],
			        (gdouble)feet[2]);
			g_clear_pointer(&self->fly_points, g_free);
			self->fly_hop = FALSE;
			stand(self);
			reset_walker(self);
			return;
		}
		if (self->fly_still >= FLY_STILL && self->fly_replans < FLY_REPLANS) {
			self->fly_replans++;
			g_debug("agent: the flight hangs at %.1f %.1f %.1f, %.1f m from its waypoint: planned again (%u of %u)",
			        (gdouble)feet[0], (gdouble)feet[1], (gdouble)feet[2], (gdouble)d, self->fly_replans, FLY_REPLANS);
			g_clear_pointer(&self->fly_points, g_free);
			self->fly_tried = FALSE;
			self->fly_still = 0.0;
			stand(self);
			reset_walker(self);
			return;
		}
	}
	if (self->fly_index >= self->fly_count) {
		g_debug("agent: the flight landed at %.1f %.1f %.1f", (gdouble)feet[0], (gdouble)feet[1], (gdouble)feet[2]);
		g_clear_pointer(&self->fly_points, g_free);
		/* a hop: the route goes on from its landing, on foot (a
		 * levitating capsule climbs no step: in Lysandus' Tomb the walk
		 * on from a hop stalled at a riser for good) */
		if (self->fly_hop) {
			self->fly_hop = FALSE;
			end_levitation(self);
			stand(self);
			reset_walker(self);
			return;
		}
		/* another hop may follow, FLY_HOPS a goal */
		if (++self->fly_hops < FLY_HOPS)
			self->fly_tried = FALSE;
		/* a new place: its mechanisms are searched afresh */
		self->mech_planned = FALSE;
		stand(self);
		reset_walker(self);
		return;
	}
	lf_session_set_player_look(self->session, (gfloat)(atan2(dx, dz) * 180.0 / G_PI),
	                           (gfloat)(atan2(dy, sqrt(dx * dx + dz * dz)) * 180.0 / G_PI));
	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	lf_session_set_player_input(self->session, &input);
}

/*
 * climb_yaw:
 * M24: a corner overhead and near (a wall to climb): the heading straight
 * into the wall whose top is the corner's floor, among the walls within
 * an arm's reach around @yaw (rays at the chest every 30 degrees).  In
 * Direnni Tower's corner the diagonal toward the corner climbed the
 * other wall and mantled onto a stair that ran down and off its side;
 * straight into the wall below the ledge, the climb ends on it.  @yaw
 * when no wall serves.
 */
static gdouble
climb_yaw(
	LfAgent      *self,
	const gfloat *feet,
	const gfloat *corner,
	gdouble       yaw
){
	LfWorld *world = agent_world(self);
	LfCollisionWorld *collision = world != NULL ? lf_world_get_collision(world) : NULL;
	gdouble best = yaw;
	gdouble best_turn = G_MAXDOUBLE;
	gint k;

	if (collision == NULL || corner[1] < feet[1] + STEP_HEIGHT || flat_distance(feet, corner) > CLIMB_NEAR)
		return yaw;
	for (k = -3; k <= 3; k++) {
		static const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
		gdouble a = (yaw + (gdouble)k * 30.0) * G_PI / 180.0;
		LfCollisionHit hit;
		LfCollisionHit top;
		gfloat origin[3];
		gfloat ahead[3];
		gfloat over[3];
		gdouble into;
		gdouble turn;

		origin[0] = feet[0];
		origin[1] = feet[1] + 1.0f;
		origin[2] = feet[2];
		ahead[0] = (gfloat)sin(a);
		ahead[1] = 0.0f;
		ahead[2] = (gfloat)cos(a);
		if (!lf_collision_world_raycast(collision, origin, ahead, CLIMB_WALL, &hit) || fabsf(hit.normal[1]) > 0.5f)
			continue;
		/* the floor just over the wall's top, on its far side */
		over[0] = hit.position[0] - hit.normal[0] * CLIMB_OVER;
		over[1] = corner[1] + 1.5f;
		over[2] = hit.position[2] - hit.normal[2] * CLIMB_OVER;
		if (!lf_collision_world_raycast(collision, over, down, 3.0f, &top) ||
		    fabsf(top.position[1] - corner[1]) > CLIMB_TOP_GIVE)
			continue;
		into = atan2(-(gdouble)hit.normal[0], -(gdouble)hit.normal[2]) * 180.0 / G_PI;
		turn = fabs(fmod(into - yaw + 540.0, 360.0) - 180.0);
		if (turn < best_turn) {
			best_turn = turn;
			best = into;
		}
	}
	return best;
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

	/* --- a lever on the way first (M24) --- */
	if (self->mech != 0 && !self->in_mech) {
		follow_mechanism(self, run, delta);
		return FALSE;
	}
	/* --- a flight under way (M24; a hop's in a lever's walk too) --- */
	if (self->fly_points != NULL && (!self->in_mech || self->fly_hop)) {
		fly_tick(self, delta);
		return FALSE;
	}
	/* --- M24: to a gap's landing, then the flight back up it --- */
	if (self->gap_walk && !self->in_mech) {
		gboolean there;

		self->in_mech = TRUE;
		there = follow(self, self->gap_to, 0.5f, run, delta);
		self->in_mech = FALSE;
		if (self->status != LF_AGENT_STATUS_RUNNING || !there)
			return FALSE;
		self->gap_walk = FALSE;
		if (!gap_flight(self, goal) || self->fly_points == NULL)
			self->fly_tried = TRUE;
		reset_walker(self);
		return FALSE;
	}
	lf_session_get_player_position(self->session, feet);
	if (flat_distance(feet, goal) <= tolerance && fabsf(feet[1] - goal[1]) < STEP_HEIGHT) {
		stand(self);
		return TRUE;
	}

	/* --- the path: planned once, again when stale or the goal moved --- */
	self->path_age += delta;
	if ((self->path == NULL && !self->path_direct) ||
	    ((self->path_age >= REPLAN_SECONDS || flat_distance(self->path_goal, goal) > REPLAN_MOVED) &&
	     !climbing_up(self)))
		plan(self, goal);
	/* M24: no route on the mesh (the goal overhead included, which is
	 * otherwise climbed straight): the mechanism planner first */
	if (self->path == NULL && !self->in_mech && !self->mech_planned && self->mech == 0 &&
	    lf_world_get_space(agent_world(self)) != LF_SPACE_EXTERIOR && plan_mechanisms(self, goal))
		return FALSE;
	/* plan() cleared path_direct: there is no route and the goal is not a climb */
	if (!self->path_direct && self->path == NULL) {
		/* M24: a mechanism may open the way: a lever is walked to and
		 * used, then the goal planned again (MECH_TRIES a goal) */
		/* the planner waits while the dungeon moves (a lift settling);
		 * M24: so does the rest, MOVE_WAIT at most at a time (Woodborne
		 * Hall: on a lift still rising the old lever search sent the
		 * walker to a lever far off, and the goal failed "no path") */
		if (!self->in_mech && lf_session_get_action_system(self->session) != NULL &&
		    lf_action_system_get_moving_count(lf_session_get_action_system(self->session)) > 0 &&
		    (!self->mech_planned || self->move_wait < MOVE_WAIT)) {
			self->move_wait += delta;
			stand(self);
			return FALSE;
		}
		self->move_wait = 0.0;
		/* M24: flight on, where nothing else reaches; never while the
		 * dungeon moves (Woodborne Hall: a flight planned from a lift
		 * still rising landed on a dead end, and the walk failed "no
		 * path" where the ride's top had a route) */
		if (!self->in_mech && !self->fly_tried &&
		    (lf_session_get_action_system(self->session) == NULL ||
		     lf_action_system_get_moving_count(lf_session_get_action_system(self->session)) == 0) &&
		    (gap_flight(self, goal) || plan_flight(self, goal)))
			return FALSE;
		if (!self->in_mech && self->mech_tries < MECH_TRIES &&
		    (find_open_gap(self, goal) || find_mechanism(self, goal)))
			return FALSE;
		/* M24: the walk to a planned use lost its route (in Direnni
		 * Tower a climb let go and the walker fell to a floor below):
		 * the plan is dropped and the planner runs from here */
		if (self->in_mech && self->mech_plan != NULL && self->mech_replans < MECH_REPLANS) {
			self->mech_replans++;
			g_debug("agent: the walk to the mechanism %" G_GUINT64_FORMAT " lost its route: planned again (%u of %u)",
			        self->mech, self->mech_replans, MECH_REPLANS);
			g_clear_pointer(&self->mech_plan, g_array_unref);
			self->mech = 0;
			self->mech_phase = 0;
			self->mech_planned = FALSE;
			stand(self);
			reset_walker(self);
			return FALSE;
		}
		finish(self, LF_AGENT_STATUS_FAILED, "no path");
		return FALSE;
	}
	/* the corner: passed when near; inside, near and the next in sight,
	 * or at it */
	while (!self->path_direct && self->path_index + 3 < self->path_floats) {
		gfloat near;

		near = flat_distance(&self->path[self->path_index], feet);
		if (lf_world_get_space(agent_world(self)) == LF_SPACE_EXTERIOR) {
			if (near > EXT_CORNER)
				break;
		} else if (near > CORNER_REACHED ||
		           /* M24: a leap's corner (the top of a climb, the foot of
		            * a drop) is passed only at its height */
		           fabsf(self->path[self->path_index + 1] - feet[1]) > LF_NAV_MESH_MAX_DROP ||
		           (near > CORNER_TIGHT && lf_world_get_collision(agent_world(self)) != NULL &&
		            !lf_agent_sight_clear(lf_world_get_collision(agent_world(self)), feet,
		                                  &self->path[self->path_index + 3]))) {
			break;
		}
		self->path_index += 3;
	}
	if (self->path_direct)
		memcpy(corner, goal, sizeof(corner));
	else
		memcpy(corner, &self->path[self->path_index], sizeof(corner));

	/* --- a jump link ahead (M24): flown across, flight on --- */
	if (hop_ahead(self, feet))
		return FALSE;

	/* --- a moving wall ahead (M24): what moves it is gone for first --- */
	if (!self->in_mech && !self->path_direct && wall_ahead(self, feet, corner, goal))
		return FALSE;

	/* --- a closed door ahead: opened, and waited for while it swings --- */
	if (lf_world_get_space(agent_world(self)) != LF_SPACE_EXTERIOR &&
	    open_door_ahead(self, feet, self->path_direct ? goal : corner, delta)) {
		if (self->back_off > 0.0) {
			LfMotorInput input;

			/* away from the door, still facing it */
			self->back_off -= delta;
			face(self, corner);
			memset(&input, 0, sizeof(input));
			input.forward = -1.0f;
			lf_session_set_player_input(self->session, &input);
		} else {
			stand(self);
			face(self, corner);
		}
		self->progress_time = 0.0;
		memcpy(self->progress_from, feet, sizeof(feet));
		return FALSE;
	}

	/* holding a wall whose top is not the goal: forward keeps the climb
	 * going and the flat stuck test never trips, because the scrape
	 * moves.  Standing clears forward, which aborts a classic climb.
	 * A short climb onto a ledge or a raised floor on the route is
	 * walking, so only a climb that has risen past the corner or has
	 * lasted CLIMB_GIVE_UP seconds is given up. */
	{
		LfWorld *world;
		LfPlayerMotor *motor;
		LfMotorMode mode;

		world = agent_world(self);
		/* M24: outside too for a walk to a point (walk-to, approach)
		 * unless the point itself is up there (a door on a landing): a
		 * walk to a door through a town's streets climbed a house's wall
		 * and stayed on its top (Daggerfall's streets, "approach: stuck"
		 * for hours of a brain run).  A waypoint's walk, a fight, the
		 * loot and the exit keep Daggerfall's climbing outside (Castle
		 * Daggerfall's landing, tests/play/m8-waypoint.lua) */
		if (world != NULL && (lf_world_get_space(world) != LF_SPACE_EXTERIOR ||
		                      (self->goal == LF_AGENT_GOAL_POINT && !self->goal_overhead))) {
			motor = lf_session_get_player_motor(self->session);
			mode = motor != NULL ? lf_player_motor_get_mode(motor) : LF_MOTOR_MODE_GROUND;
			if ((mode == LF_MOTOR_MODE_CLIMB || mode == LF_MOTOR_MODE_HANG) &&
			    corner[1] <= feet[1] + STEP_HEIGHT) {
				self->climb_time += delta;
				if (feet[1] > corner[1] + CLIMB_OVERSHOOT || self->climb_time >= CLIMB_GIVE_UP) {
					/* M24: a climb up a wall the route does not go up: let
					 * go and count it as stuck (aside, plan again); only
					 * STUCK_GIVE_UP of them fail the goal */
					stand(self);
					self->climb_time = 0.0;
					if (self->stuck_count >= STUCK_GIVE_UP) {
						finish(self, LF_AGENT_STATUS_FAILED, "stuck");
						return FALSE;
					}
					unstick(self);
					return FALSE;
				}
			} else {
				self->climb_time = 0.0;
			}
		}
	}

	/* --- progress: stuck after a second without a quarter metre (M24:
	 * on a leap's climb, a new height counts too: the wall moves no metre
	 * flat, and a climb that slips back has to beat its best) --- */
	self->progress_time += delta;
	if (self->progress_time >= STUCK_WINDOW) {
		gfloat moved;

		moved = flat_distance(feet, self->progress_from);
		if (!on_climb_leg(self) || corner[1] <= feet[1] + 1.0f) {
			self->climb_best = feet[1];
		} else if (feet[1] > self->climb_best + STUCK_DISTANCE) {
			moved += feet[1] - self->climb_best;
			self->climb_best = feet[1];
		}
		if (moved < STUCK_DISTANCE &&
		    self->bashes < BASH_GIVE_UP && open_locked_door(self, corner)) {
			/* M24: a lesser lock ahead holds the walker: a try at it a
			 * stuck second (picked once a Lockpicking level, then bashed),
			 * as a player keeps hitting it; not counted as stuck */
			self->bashes++;
		} else if (moved < STUCK_DISTANCE && !self->path_direct && self->path_index + 3 < self->path_floats &&
		           flat_distance(feet, corner) < CORNER_SKIP && fabsf(corner[1] - feet[1]) < LF_NAV_MESH_MAX_CLIMB &&
		           !on_climb_leg(self)) {
			/* M24: held just short of a corner (a prop's foot the mesh
			 * counts as floor and the capsule does not reach): the
			 * corner is passed and the next one walked to */
			g_debug("agent: held %.2f m short of corner %u: passed", (gdouble)flat_distance(feet, corner),
			        self->path_index / 3);
			self->path_index += 3;
		} else if (moved < STUCK_DISTANCE) {
			if (self->stuck_count >= STUCK_GIVE_UP) {
				finish(self, LF_AGENT_STATUS_FAILED, "stuck");
				return FALSE;
			}
			g_debug("agent: no progress at %.2f %.2f %.2f towards %.2f %.2f %.2f (corner %u of %u, straight %d, %s)",
			        (gdouble)feet[0], (gdouble)feet[1], (gdouble)feet[2], (gdouble)corner[0], (gdouble)corner[1],
			        (gdouble)corner[2], self->path_index / 3, self->path_floats / 3, self->path_direct,
			        lf_session_get_player_motor(self->session) != NULL ?
			        lf_enum_to_nick(LF_TYPE_MOTOR_MODE,
			                        (gint)lf_player_motor_get_mode(lf_session_get_player_motor(self->session))) : "-");
			unstick(self);
		} else if (self->stuck_count > 0) {
			self->stuck_count--;
		}
		self->progress_time = 0.0;
		memcpy(self->progress_from, feet, sizeof(feet));
	}

	/* --- M24: off a drop's edge (its foot more than a leap's least
	 * height below, within DROP_NEAR), creeping: there is no steering in
	 * the air, and a run carried the body metres past a long fall's
	 * landing --- */
	self->creep = !self->path_direct && corner[1] < feet[1] - LEAP_LEAST && flat_distance(feet, corner) < DROP_NEAR;

	/* --- steer (swimming: toward the corner's height) --- */
	self->swim_set = !self->path_direct;
	self->swim_to = corner[1] + SWIM_ABOVE;
	if (self->swim_set) {
		LfPlayerMotor *motor = lf_session_get_player_motor(self->session);

		/* under water, the floor a little ahead decides first (a
		 * passage under a wall lies lower than the corner beyond) */
		if (motor != NULL && lf_player_motor_get_mode(motor) == LF_MOTOR_MODE_SWIM)
			self->swim_to = MIN(self->swim_to, swim_floor_ahead(self, feet, corner) + SWIM_ABOVE);
	}
	yaw = atan2((gdouble)(corner[0] - feet[0]), (gdouble)(corner[2] - feet[2])) * 180.0 / G_PI;
	if (self->path_direct && lf_world_get_space(agent_world(self)) == LF_SPACE_EXTERIOR)
		yaw = avoid_yaw(self, yaw);
	else if (lf_world_get_space(agent_world(self)) != LF_SPACE_EXTERIOR)
		yaw = climb_yaw(self, feet, corner, yaw);
	/* M24: still levitating after a flight (the spell lasts): the walk
	 * is flown, the look pitched at the corner's floor (a level look
	 * holds the height and the walker never comes down a leap) */
	if (levitating(self) && lf_world_get_space(agent_world(self)) != LF_SPACE_EXTERIOR) {
		LfMotorInput input;
		gdouble dy = (gdouble)(corner[1] + 0.1f - feet[1]);
		gdouble flat = (gdouble)flat_distance(feet, corner);

		lf_session_set_player_look(self->session, (gfloat)yaw, (gfloat)(atan2(dy, MAX(flat, 0.3)) * 180.0 / G_PI));
		memset(&input, 0, sizeof(input));
		input.forward = 1.0f;
		lf_session_set_player_input(self->session, &input);
		return FALSE;
	}
	jump = self->jump_next;
	self->jump_next = FALSE;
	if (self->sidestep > 0.0) {
		self->sidestep -= delta;
		walk_yaw(self, yaw, self->sidestep_dir, run, jump);
		return FALSE;
	}
	/* inside, on a planned route and short of its corner: lean off the
	 * edges and the walls */
	if (!self->path_direct && lf_world_get_space(agent_world(self)) != LF_SPACE_EXTERIOR &&
	    lf_world_get_collision(agent_world(self)) != NULL && flat_distance(feet, corner) > CORNER_REACHED) {
		walk_yaw(self, yaw, lf_agent_edge_lean(lf_world_get_collision(agent_world(self)), feet, yaw), run, jump);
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
 * door_front:
 * The spot DOOR_FRONT in front of the static door whose centre is
 * nearest @door (centre + normal * DOOR_FRONT, the door's arrival rule),
 * at the centre's height.  Outside the door is in the scene of the
 * waypoint's map pixel (@map_x, @map_y; a pixel's scene is local to its
 * origin), elsewhere in the space's own scene.  FALSE without a static
 * door there.
 */
static gboolean
door_front(
	LfAgent      *self,
	gint          map_x,
	gint          map_y,
	const gfloat *door,
	gfloat       *out
){
	LfWorld *world;
	LfOverworld *overworld;
	LfScene *scene;
	LfSceneObject *object;
	gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	gfloat local[3];
	gfloat centre[3];
	gfloat normal[3];

	world = agent_world(self);
	if (world == NULL)
		return FALSE;
	scene = NULL;
	overworld = lf_world_get_overworld(world);
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR && overworld != NULL && map_x >= 0 && map_y >= 0) {
		scene = lf_overworld_get_pixel_scene(overworld, map_x, map_y);
		if (scene != NULL && !lf_overworld_get_pixel_scene_origin(overworld, map_x, map_y, origin))
			scene = NULL;
	} else {
		scene = lf_world_get_scene(world);
	}
	if (scene == NULL)
		return FALSE;
	local[0] = door[0] - origin[0];
	local[1] = door[1] - origin[1];
	local[2] = door[2] - origin[2];
	object = lf_scene_find_closest_static_door(scene, local, -1);
	if (object == NULL || !lf_scene_object_get_static_door_world(object, centre, normal))
		return FALSE;
	out[0] = origin[0] + centre[0] + normal[0] * DOOR_FRONT;
	out[1] = origin[1] + centre[1];
	out[2] = origin[2] + centre[2] + normal[2] * DOOR_FRONT;
	return TRUE;
}

/*
 * go_through:
 * Within DOOR_REACH of @door: face its middle and activate.  TRUE when
 * the activation changed the space (the caller then continues there),
 * or when a locked building's door failed the goal ("locked").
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
	/* M24: a building whose door is locked now (a house's is always,
	 * HOUSE1; a quest's residence in a manor): its lock is picked in
	 * steal mode as a player would (the crime system: one try per
	 * Lockpicking level, a crime when seen).  Still locked, the goal
	 * fails "locked" at once instead of standing at the door until it
	 * times out */
	if (result.outcome == LF_ACTIVATION_OUTCOME_DOOR_LOCKED &&
	    lf_world_get_space(agent_world(self)) == LF_SPACE_EXTERIOR) {
		LfActivation *activation = lf_session_get_activation(self->session);

		if (activation != NULL) {
			LfActivationMode mode = lf_activation_get_mode(activation);

			lf_activation_set_mode(activation, LF_ACTIVATION_MODE_STEAL);
			memset(&result, 0, sizeof(result));
			(void)lf_session_activate(self->session, &result, NULL);
			lf_activation_set_mode(activation, mode);
		}
		if (lf_world_get_space(agent_world(self)) == before &&
		    result.outcome != LF_ACTIVATION_OUTCOME_ENTERED_BUILDING) {
			g_debug("agent: the building's door is locked and its lock was not picked");
			finish(self, LF_AGENT_STATUS_FAILED, "locked");
			return TRUE;
		}
	}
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
	gfloat feet[3];

	lf_session_get_player_position(self->session, feet);
	self->goal_overhead = self->target[1] > feet[1] + STEP_HEIGHT;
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
	gfloat floor[3];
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
	/* M24: the door's floor (its middle stands DOOR_MIDDLE over it): the
	 * walk heads there and the door is used from that floor only, not
	 * from a gallery above it (the player stood over a guild hall's
	 * door, the walk "arrived" within its 2.5 m of height, the use from
	 * up there met nothing, until the goal timed out) */
	memcpy(floor, door, sizeof(floor));
	floor[1] = door[1] - DOOR_MIDDLE;
	if (flat_distance(feet, door) <= DOOR_REACH && fabsf(feet[1] - floor[1]) < DOOR_RISE) {
		if (go_through(self, door))
			reset_walker(self);
		else
			follow(self, floor, 0.6f, FALSE, delta);
		return;
	}
	if (follow(self, floor, DOOR_REACH * 0.8f, self->run, delta) && fabsf(feet[1] - floor[1]) >= DOOR_RISE) {
		/* "there" by the walk's own measure, but on another floor */
		reset_walker(self);
		self->path_age = REPLAN_SECONDS;
	}
}

/*
 * travel_step:
 * A travel step with travel mode "walk" or "fast": the waypoint's
 * position is the next map pixel of the roads' route, walked to with
 * the exterior planner; "fast" starts an accelerated journey to the
 * waypoint's pixel (lf_journey_travel_to()) and waits for it, a stopped
 * journey (a foe, a place) is resumed twice, then the walk takes over.
 * Returns %FALSE when nothing can be done (the caller ends the goal with
 * "travel: place" or "travel: place @x,y").
 */
static gboolean
travel_step(
	LfAgent         *self,
	LfQuestWaypoint *waypoint,
	gdouble          delta
){
	LfJourney *journey;

	journey = lf_journey_get_for_session(self->session);
	if (self->travel == LF_AGENT_TRAVEL_FAST && journey != NULL && waypoint->map_x >= 0) {
		g_autoptr(GError) error = NULL;

		if (lf_journey_get_state(journey) == LF_JOURNEY_STATE_TRAVELLING) {
			/* the journey moves the player: the goal's clock waits */
			self->elapsed = 0.0;
			return TRUE;
		}
		if (self->journeys < 3) {
			self->journeys++;
			if (lf_journey_get_state(journey) == LF_JOURNEY_STATE_STOPPED ?
			    lf_journey_resume(journey, &error) :
			    lf_journey_travel_to(journey, waypoint->map_x, waypoint->map_y,
			                         LF_JOURNEY_MODE_WALK, &error))
				return TRUE;
			g_debug("agent: no fast travel (%s), walking", error != NULL ? error->message : "?");
		}
	}
	if (!waypoint->has_position)
		return FALSE;
	follow(self, waypoint->position, EXT_CORNER, self->run, delta);
	return TRUE;
}

static void
tick_waypoint(
	LfAgent *self,
	gdouble  delta
){
	g_autoptr(LfQuestWaypoint) waypoint = NULL;
	g_autofree gchar *message = NULL;
	g_autofree gchar *place = NULL;
	LfQuestGuidance *guidance;
	LfSpace space;
	gfloat feet[3];
	gfloat door[3];
	gfloat front[3];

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
		if (self->travel != LF_AGENT_TRAVEL_STOP && travel_step(self, waypoint, delta))
			return;
		/* fall through */
	case LF_QUEST_WAYPOINT_STEP_AREA:
		/* the pixel rides along: a world quest's title is not a location */
		place = lf_travel_format_destination(waypoint->label, waypoint->map_x, waypoint->map_y);
		message = g_strdup_printf("travel: %s", place);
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
		/* outside the position is a corner of the planned path, the door is the target */
		memcpy(door, waypoint->has_target ? waypoint->target : waypoint->position, sizeof(door));
		if (waypoint->has_position && flat_distance(feet, door) <= DOOR_REACH) {
			/* M24: a flight under way to the door is flown first */
			if (self->fly_points == NULL && go_through(self, door))
				return;
			/* M24: a door high on its wall (Shedungent's, four metres
			 * up Nulfaga's tower) is flown up to where flight is on */
			if (self->fly_points == NULL && !self->fly_tried && door[1] > feet[1] + STEP_HEIGHT &&
			    fly_to_door(self, feet, door))
				return;
			/* M24: the feet over the door's middle: the walk came over
			 * the entrance's own model (The Masoleum of Inverivaran's
			 * mound, Hircine's wereboar, r195) and the look down at the
			 * door hits the ground the player stands on.  The spot in
			 * front of the door, out along its normal, is walked to,
			 * and the door is opened from there */
			if (feet[1] > door[1] && door_front(self, waypoint->map_x, waypoint->map_y, door, front) &&
			    flat_distance(feet, front) > DOOR_FRONT_REACH) {
				follow(self, front, DOOR_FRONT_REACH, FALSE, delta);
				return;
			}
			follow(self, door, 0.6f, FALSE, delta);
			return;
		}
		/* the batch 3 integration: a corner over the walker's head (the
		 * plan went up onto a raised landing the walker stands under, as
		 * at Castle Daggerfall's entrance): head for the door itself, as
		 * before G7's planned corners; its wall is climbed (Daggerfall's
		 * climbing) when the way up is not walked */
		if (waypoint->has_target && waypoint->has_position &&
		    flat_distance(feet, waypoint->position) <= DOOR_REACH &&
		    fabsf(waypoint->position[1] - feet[1]) > STEP_HEIGHT) {
			follow(self, door, 0.6f, self->run, delta);
			return;
		}
		break;
	case LF_QUEST_WAYPOINT_STEP_TARGET:
		if (waypoint->has_target && flat_distance(feet, waypoint->target) <= TARGET_REACH &&
		    fabsf(feet[1] - waypoint->target[1]) < STEP_HEIGHT) {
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

/* TRUE while a spell holds the player still (LF_ENTITY_EFFECT_FLAGS_PARALYZED) */
static gboolean
player_paralyzed(LfAgent *self)
{
	LfPlayer *player;
	LfEffectManager *effects;

	player = lf_session_get_player(self->session);
	effects = player != NULL ? lf_entity_get_effects(LF_ENTITY(player)) : NULL;
	return effects != NULL && (lf_effect_manager_get_flags(effects) & LF_ENTITY_EFFECT_FLAGS_PARALYZED) != 0;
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
	/* M24: a paralyzed player (a ghost's spell) swings at nothing: the
	 * clocks wait for the paralysis to end */
	if (player_paralyzed(self)) {
		stand(self);
		return;
	}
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
	/* M24: a dead player walks nowhere: the goal fails "dead" at once,
	 * instead of standing (the motor takes no input) until "stuck" or
	 * "timed out" */
	if (lf_session_is_player_dead(self->session)) {
		finish(self, LF_AGENT_STATUS_FAILED, "dead");
		return FALSE;
	}
	delta = lf_hook_event_get_double(event, "delta", lf_session_get_fixed_dt(self->session));
	if (!isfinite(delta) || delta <= 0.0)
		delta = 1.0 / 60.0;
	/* a paralysis holds the goal's clock too (M24) */
	if (!player_paralyzed(self))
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
	g_hash_table_unref(self->used_mechs);
	g_array_unref(self->gaps);
	g_hash_table_unref(self->tried_walls);
	g_clear_pointer(&self->fly_points, g_free);
	g_clear_pointer(&self->flight_spell, g_free);
	g_clear_pointer(&self->mech_plan, g_array_unref);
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
	self->used_mechs = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->gaps = g_array_new(FALSE, TRUE, sizeof(AgentGap));
	g_array_set_clear_func(self->gaps, agent_gap_clear);
	self->tried_walls = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->flight_spell = g_strdup("Levitate");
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
lf_agent_set_flight(
	LfAgent     *self,
	gboolean     flight,
	const gchar *spell
){
	g_return_if_fail(LF_IS_AGENT(self));
	self->flight = flight;
	g_free(self->flight_spell);
	self->flight_spell = g_strdup(spell != NULL && *spell != '\0' ? spell : "Levitate");
}

void
lf_agent_set_travel(
	LfAgent       *self,
	LfAgentTravel  travel
){
	g_return_if_fail(LF_IS_AGENT(self));
	self->travel = travel;
}

LfAgentTravel
lf_agent_get_travel(LfAgent *self)
{
	g_return_val_if_fail(LF_IS_AGENT(self), LF_AGENT_TRAVEL_STOP);
	return self->travel;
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

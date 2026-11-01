/*
 * lf-player-motor-private.h - the player motor's state, shared by its
 * movement modes
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  LfPlayerMotor is one object
 * whose step is split over files as Daggerfall Unity splits it over
 * components: lf-player-motor.c (PlayerMotor, AcrobatMotor,
 * FrictionMotor, PlayerSpeedChanger, PlayerHeightChanger,
 * PlayerGroundMotor, LevitateMotor's levitation), lf-motor-climb.c
 * (ClimbingMotor, HangingMotor, RappelMotor, the PlayerMoveScanner rays
 * they use) and lf-motor-swim.c (PlayerEnterExit's water tests,
 * LevitateMotor's swimming, the footstep cadence of PlayerFootsteps).
 * See docs/physics/movement.org.
 */

#ifndef LF_PLAYER_MOTOR_PRIVATE_H
#define LF_PLAYER_MOTOR_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* RappelMotor.RappelStage (Activated is folded into the first swoop) */
typedef enum {
	LF_RAPPEL_INACTIVE,
	LF_RAPPEL_SWOOPING,
	LF_RAPPEL_GRAPPLING
} LfRappelStage;

/* the motor's signals */
enum {
	LF_MOTOR_SIGNAL_FOOTSTEP,
	LF_MOTOR_SIGNAL_SPLASH,
	LF_MOTOR_SIGNAL_SKILL_USED,
	LF_MOTOR_SIGNAL_MODE_CHANGED,
	LF_MOTOR_SIGNAL_PARKOUR_CHANGED,
	LF_MOTOR_SIGNAL_PARKOUR_FATIGUE,
	LF_MOTOR_N_SIGNALS
};

extern G_GNUC_INTERNAL guint lf_player_motor_signals[LF_MOTOR_N_SIGNALS];

struct _LfPlayerMotor {
	GObject           parent_instance;

	LfConfig         *config;          /* owned */
	LfHookBus        *hooks;           /* owned, nullable */
	LfCollisionWorld *collision;       /* owned, nullable */

	gfloat            feet[3];
	gfloat            velocity[3];     /* actual displacement per second */
	gfloat            move[3];         /* intended velocity (DFU moveDirection) */
	gfloat            height;          /* current capsule height */
	gboolean          crouched;
	gboolean          grounded;
	gfloat            grounded_time;
	gboolean          jumping;
	gboolean          falling;
	gboolean          wedged;  /* M24: held up by steep faces only (stands) */
	gfloat            fall_start;
	gfloat            last_fall;
	gboolean          running;
	gboolean          sneaking;
	gboolean          moving;
	gfloat            plane_y;         /* ground without a collision world */
	guint64           platform_id;
	gfloat            platform_local[3];
	LfMotorState      state;
	gint              speed_attribute;
	gboolean          noclip;

	/* M5 (U5.2b): the player's effects (weak), read every step */
	LfEffectManager  *effects;

	/* --- movement lane --- */
	LfMotorMode       mode;
	LfMotorAbilities  abilities;
	LfRandom         *random;          /* owned: the session's or our own */
	gboolean          advanced_climbing;
	guint             magic;           /* effect flags of this step */
	gfloat            speed;           /* DFU PlayerMotor.Speed */
	gfloat            freeze;          /* PlayerMotor.FreezeMotor seconds */

	/* M7 parity (U7.3): riding a horse or cart (PlayerMotor.IsRiding);
	 * the PlayerSpeedChanger ride base, 0 on foot */
	gfloat            ride_base;

	/* M7 acceptance: the scene objects the body touched this step
	 * (DFU DaggerfallActionCollision): stood on, walked into; NONE */
	guint64           contact_ground;
	guint64           contact_wall;

	/* collision flags of the last move (DFU CollisionFlags) */
	gboolean          touch_sides;
	gboolean          touch_above;
	gboolean          touch_below;

	/* water (lf-motor-swim.c) */
	LfWater          *water;           /* owned, nullable: else the collision's water */
	LfWaterDepth      depth;
	gboolean          swimming;        /* PlayerEnterExit.IsPlayerSwimming */
	gboolean          on_water_tile;   /* exterior water tile */
	gboolean          tile_swimming;   /* sunk on an exterior water tile */
	gfloat            step_distance;   /* PlayerFootsteps' distance */
	gfloat            step_last[2];
	gboolean          step_have_last;

	/* climbing (lf-motor-climb.c, ClimbingMotor) */
	gboolean          climbing;
	gboolean          was_climbing;
	gboolean          slipping;
	gboolean          released_from_ceiling;
	gboolean          override_skill;
	gboolean          wall_eject;
	gboolean          touch_restore;   /* touchingSidesRestoreForce */
	gfloat            climb_start_timer;
	gfloat            climb_continue_timer;
	gfloat            last_horizontal[2];
	gfloat            wall_dir[3];     /* horizontal, into the wall, or 0 */

	/* hanging (HangingMotor) */
	gboolean          hanging;
	gboolean          losing_grip;
	gfloat            hang_start_timer;
	gfloat            hang_continue_timer;
	gfloat            hang_last_horizontal[2];

	/* rappelling (RappelMotor) */
	LfRappelStage     rappel_stage;
	gfloat            rappel_timer;
	gfloat            swoop_base[3];
	gfloat            grapple_dir[3];
	gboolean          grapple_measured;
	gfloat            grapple_start[2];

	/* parkour (lf-motor-parkour.c, M10 U10.4) */
	LfParkourFlags    parkour_flags;   /* NONE: off */
	LfParkourState    parkour;
	LfLedge           pk_hold;         /* the lip held (hang) or the face (climb) */
	gfloat            pk_grip;         /* 0..1 of a full hold */
	gint              fatigue;         /* the body's Fatigue, < 0 unknown */
	gint              max_fatigue;
	gfloat            pk_fatigue_owed; /* fractional fatigue not billed yet */
	gfloat            pk_wall_timer;   /* forward held against a wall */
	gint              pk_climb_gate;   /* gaps: the Climbing skill the free climb asks for, 0 none */
	gboolean          pk_gate_refused; /* gaps: the last start was refused by the gate */
	gboolean          pk_crack;        /* gaps: the free climber's hands are in a crack (a seam, a recess, an inside corner) */
	gfloat            pk_wr_dir[3];    /* gaps: the wall run's way along the wall */
	gfloat            pk_wr_speed;     /* gaps: its speed along the wall */
	gfloat            pk_wr_vy;        /* gaps: its rise (falls under a share of gravity) */
	gfloat            pk_wr_time;      /* gaps: seconds run */
	gfloat            pk_wr_max;       /* gaps: seconds the run may last (Jumping) */
	gfloat            pk_quiet;        /* seconds the air catch rests (a refusal, an eject) */
	gfloat            pk_off_ground;   /* seconds since the feet left the ground */
	gboolean          pk_was_running;  /* running when the feet left the ground */
	gboolean          pk_jump_spent;   /* the jump that started a move is still held */
	gboolean          pk_crouch_spent; /* the crouch that started a lower is still held */
	gboolean          pk_request;      /* a move asked for outside a jump */
	gfloat            pk_yaw;          /* the heading of the last step */
	/* a scripted move: from, over up, to (parkour.js movePoint) */
	gboolean          pk_moving;
	LfParkourState    pk_then;         /* NONE (stand or fall), HANG or CLIMB */
	gfloat            pk_from[3];
	gfloat            pk_up[3];
	gfloat            pk_to[3];
	gfloat            pk_split;
	gfloat            pk_arc;
	gfloat            pk_time;
	gfloat            pk_duration;
	gboolean          pk_crouch;       /* the move (or the landing) is crouched */
	gboolean          pk_has_exit;
	gfloat            pk_exit[3];      /* velocity when the move lets go */
	LfLedge           pk_next;         /* the hold a move ends in */
	/* a second move chained on the first (over a parapet, then down into a hang) */
	gboolean          pk_chain;
	gfloat            pk_chain_to[3];
	gfloat            pk_chain_duration;
};

/* --- lf-player-motor.c helpers --- */

/* forward (yaw 0 = +Z, 90 = +X) and right, as LfCameraRig */
G_GNUC_INTERNAL void
lf_motor_heading_vectors(
	gfloat  yaw,
	gfloat *forward,
	gfloat *right
);

/*
 * lf_motor_move:
 * The capsule move of every mode: through the collision world, or on
 * the flat plane without one; records the collision flags (touch_*).
 */
G_GNUC_INTERNAL void
lf_motor_move(
	LfPlayerMotor   *self,
	const gfloat    *motion,
	gfloat           step_height,
	gboolean         snap,
	LfCollisionMove *out
);

/* PlayerSpeedChanger.GetWalkSpeed for the motor's Speed attribute */
G_GNUC_INTERNAL gfloat
lf_motor_walk_speed(LfPlayerMotor *self);

/* sets the mode, emitting LfPlayerMotor::mode-changed when it changes */
G_GNUC_INTERNAL void
lf_motor_set_mode(
	LfPlayerMotor *self,
	LfMotorMode    mode
);

/* AcrobatMotor.CheckInitFall */
G_GNUC_INTERNAL void
lf_motor_init_fall(LfPlayerMotor *self);

/* PlayerMotor.CancelMovement: no move, no fall in progress */
G_GNUC_INTERNAL void
lf_motor_cancel_movement(LfPlayerMotor *self);

/* raycast through the collision world (FALSE without one) */
G_GNUC_INTERNAL gboolean
lf_motor_raycast(
	LfPlayerMotor  *self,
	const gfloat   *origin,
	const gfloat   *direction,
	gfloat          distance,
	LfCollisionHit *out_hit
);

/* --- lf-motor-climb.c --- */

/*
 * lf_motor_rappel_checks:
 * RappelMotor.RappelChecks: may start or continue a rappel and move the
 * body; TRUE while rappelling.
 */
G_GNUC_INTERNAL gboolean
lf_motor_rappel_checks(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
);

/*
 * lf_motor_climbing_check:
 * ClimbingMotor.ClimbingCheck: may start, continue or end a climb and
 * moves the body while climbing; TRUE while climbing.
 */
G_GNUC_INTERNAL gboolean
lf_motor_climbing_check(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
);

/*
 * lf_motor_hanging_checks:
 * HangingMotor.HangingChecks (advanced climbing): TRUE while hanging.
 */
G_GNUC_INTERNAL gboolean
lf_motor_hanging_checks(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
);

/* every climbing, hanging and rappel flag back to rest */
G_GNUC_INTERNAL void
lf_motor_climb_reset(LfPlayerMotor *self);

/* ClimbingMotor.ClimbingSkillCheck (tallies Climbing) */
G_GNUC_INTERNAL gboolean
lf_motor_climbing_skill_check(
	LfPlayerMotor *self,
	gint           base_chance
);

/* PlayerSpeedChanger.GetClimbingSpeed */
G_GNUC_INTERNAL gfloat
lf_motor_climbing_speed(LfPlayerMotor *self);

/* --- lf-motor-swim.c --- */

/*
 * lf_motor_water_update:
 * PlayerEnterExit's water tests for the current body: depth, swimming
 * (a large splash and a cancelled fall when it starts), the exterior
 * water tile.  Levitation never swims.
 */
G_GNUC_INTERNAL void
lf_motor_water_update(LfPlayerMotor *self);

/* LevitateMotor's swimming: one step of moving in water */
G_GNUC_INTERNAL void
lf_motor_swim_step(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
);

/*
 * lf_motor_water_surface:
 * The water over @position: the motor's LfWater when one is set, else
 * the collision world's water planes (lf_collision_world_get_water_
 * surface(): what the dungeon builder emitted).
 */
G_GNUC_INTERNAL gboolean
lf_motor_water_surface(
	LfPlayerMotor *self,
	const gfloat  *position,
	gfloat        *surface
);

/* the body's depth in that water now */
G_GNUC_INTERNAL LfWaterDepth
lf_motor_water_depth(LfPlayerMotor *self);

/* PlayerSpeedChanger.GetSwimSpeed */
G_GNUC_INTERNAL gfloat
lf_motor_swim_speed(
	LfPlayerMotor *self,
	gfloat         base
);

/*
 * lf_motor_water_walk_clamp:
 * Water walking: the surface carries a body that came down onto it;
 * TRUE (feet on the surface) when it did.
 */
G_GNUC_INTERNAL gboolean
lf_motor_water_walk_clamp(
	LfPlayerMotor *self,
	const gfloat  *start
);

/* PlayerFootsteps: distance travelled -> LfPlayerMotor::footstep */
G_GNUC_INTERNAL void
lf_motor_footsteps(LfPlayerMotor *self);

/* --- lf-motor-parkour.c (M10 U10.4) --- */

/*
 * lf_motor_parkour_step:
 * The parkour moves: may start, continue or end a move, a hang, a free
 * climb or a leap, and moves the body; TRUE while parkour owns the step
 * (every state but NONE and FLIGHT).  A running leap only launches the
 * body (FALSE: the ground motor flies it).
 */
G_GNUC_INTERNAL gboolean
lf_motor_parkour_step(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
);

/* TRUE while parkour holds the body (a move, a hang, a climb) */
G_GNUC_INTERNAL gboolean
lf_motor_parkour_holds(LfPlayerMotor *self);

/* every parkour flag back to rest (a teleport, a restore, parkour off) */
G_GNUC_INTERNAL void
lf_motor_parkour_reset(LfPlayerMotor *self);

/* the parkour part of lf_player_motor_save_state(): a{sv} */
G_GNUC_INTERNAL GVariant *
lf_motor_parkour_save(
	LfPlayerMotor *self,
	gfloat        *feet
);

/* validates @state (a{sv}); FALSE with @error and nothing changed */
G_GNUC_INTERNAL gboolean
lf_motor_parkour_check(
	GVariant  *state,
	GError   **error
);

/* applies a state lf_motor_parkour_check() accepted */
G_GNUC_INTERNAL void
lf_motor_parkour_apply(
	LfPlayerMotor *self,
	GVariant      *state
);

G_END_DECLS

#endif /* LF_PLAYER_MOTOR_PRIVATE_H */

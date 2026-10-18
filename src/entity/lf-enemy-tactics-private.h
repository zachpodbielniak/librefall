/*
 * lf-enemy-tactics-private.h - the tactics layer of the enemy AI
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 (U12.2).  Not installed, not scanned.  The decision layer
 * `ai.tactics` puts over the enhanced combat AI's motor: the AI fills a
 * context, the layer answers with an order (a tactic, where to step,
 * whether a blow or a shot may go); #LfEnemyAi does the walking.  See
 * docs/combat/tactics.org.
 */

#ifndef LF_ENEMY_TACTICS_PRIVATE_H
#define LF_ENEMY_TACTICS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* every number of the layer (metres, seconds, shares); after
 * Daggerfall Online's TACT table (src/ai/tactics.js, MIT) */
#define LF_TACTICS_MELEE_TOKENS     (2)
#define LF_TACTICS_RANGED_TOKENS    (2)
#define LF_TACTICS_ENGAGE_RANGE     (14.0f)
#define LF_TACTICS_RING_GAP         (1.5f)
#define LF_TACTICS_CIRCLE_SPEED     (0.4f)
#define LF_TACTICS_STEP_SPEED       (0.7f)
#define LF_TACTICS_SLOT_TURN        (0.15f)
#define LF_TACTICS_RECOVER_MIN      (0.5f)
#define LF_TACTICS_RECOVER_MAX      (0.9f)
#define LF_TACTICS_PATIENCE         (6.0f)
#define LF_TACTICS_TOKEN_LEASE      (5.0f)
#define LF_TACTICS_HURT_SHARE       (0.25f)
#define LF_TACTICS_HURT_WINDOW      (3.0f)
#define LF_TACTICS_BACKOFF          (2.0f)
#define LF_TACTICS_BACKOFF_GAP      (2.0f)
#define LF_TACTICS_BACKOFF_COOLDOWN (10.0f)
#define LF_TACTICS_FLEE_SHARE       (0.2f)
#define LF_TACTICS_FLEE_SECONDS     (8.0f)
#define LF_TACTICS_KITE_IN          (6.0f)
#define LF_TACTICS_KITE_OUT         (7.0f)
#define LF_TACTICS_KITE_MAX         (2.0f)
#define LF_TACTICS_KITE_COOLDOWN    (8.0f)
#define LF_TACTICS_BACK_TURNED      (110.0f)
#define LF_TACTICS_ALERT_RADIUS     (15.0f)
#define LF_TACTICS_COVER_MIN        (1.5f)
#define LF_TACTICS_COVER_MAX        (2.5f)
#define LF_TACTICS_COVER_SEARCH     (2.0f)
#define LF_TACTICS_PEEK_STEP        (1.0f)

/* the layer's state, one per AI */
typedef struct {
	LfEnemyTactic tactic;
	gboolean      token;            /* a melee strike token on the target */
	gboolean      ranged_token;     /* a ranged one */
	gfloat        waiting;          /* seconds on the ring since the last token */
	gfloat        held;             /* seconds the token has been held without a blow */
	gfloat        timer;            /* seconds left of RECOVER, BACK_OFF, FLEE, KITE, COVER */
	gfloat        slot_angle;       /* radians around the target (sin x, cos z) */
	gboolean      has_slot;
	gfloat        slot_drift;       /* +1 or -1: which way the slot circles */
	gfloat        backoff_cooldown;
	gfloat        kite_cooldown;
	gint          window_health;    /* health at the hurt window's start */
	gfloat        window_timer;
	gboolean      has_cover;
	gfloat        cover[3];
	gfloat        peek[3];
	gfloat        cover_search;     /* seconds until the next cover search */
	gconstpointer target_key;       /* identity of the target the state is for (never dereferenced) */
	gconstpointer alerted_key;      /* the target the allies were called for */
} LfEnemyTactics;

/* what the AI knows this update */
typedef struct {
	LfEntity *me;
	LfEntity *target;
	gfloat    feet[3];
	gfloat    target_feet[3];
	gfloat    target_yaw;
	gfloat    distance;            /* xz to the target */
	gfloat    reach;               /* the melee range */
	gboolean  in_sight;
	gboolean  shooter;             /* bows or ranged spells */
	gboolean  struck;              /* a melee blow started this update */
	gboolean  attacking;           /* its melee swing is still playing */
	gboolean  shot;                /* a shot or a spell went out this update */
	gint      health;
	gint      max_health;
} LfTacticsContext;

/* what the AI is to do */
typedef struct {
	LfEnemyTactic tactic;
	gboolean      has_goal;
	gfloat        goal[3];
	gfloat        speed_share;     /* of the walk */
	gboolean      may_strike;
	gboolean      may_shoot;
	gboolean      face_target;     /* turn to the target, not the way it walks */
} LfTacticsOrder;

/* the AI's tactics state (lf-enemy-ai.c) */
G_GNUC_INTERNAL LfEnemyTactics *
lf_enemy_ai_get_tactics_private(LfEnemyAi *self);

/* a fresh state (a new target, death) */
G_GNUC_INTERNAL void
lf_enemy_tactics_reset(LfEnemyTactics *tactics);

/* one decision; @ai's own state is @tactics */
G_GNUC_INTERNAL void
lf_enemy_tactics_decide(
	LfEnemyTactics         *tactics,
	LfEnemyAi              *ai,
	LfEntityManager        *manager,
	const LfTacticsContext *context,
	gfloat                  delta,
	LfTacticsOrder         *out
);

/* calls the allies within LF_TACTICS_ALERT_RADIUS that hear @ai onto
 * @target; returns how many answered */
G_GNUC_INTERNAL guint
lf_enemy_tactics_alert_allies(
	LfEnemyAi       *ai,
	LfEntityManager *manager,
	LfEntity        *target
);

/* an ally of @ai's (any other living enemy) stands across the line from
 * @from to @to */
G_GNUC_INTERNAL gboolean
lf_enemy_tactics_ally_in_line(
	LfEnemyAi       *ai,
	LfEntityManager *manager,
	const gfloat    *from,
	const gfloat    *to
);

/*
 * lf_enemy_tactics_find_cover:
 * A point within reach of @feet where the world (or a prop with
 * ai.prop-cover) hides an eye at @eye_height from @threat_eye, with a
 * peek point a step aside that sees it; the nearest such.  FALSE when
 * none.
 */
G_GNUC_INTERNAL gboolean
lf_enemy_tactics_find_cover(
	LfCollisionWorld *collision,
	LfConfig         *config,
	const gfloat     *feet,
	const gfloat     *threat_eye,
	gfloat            eye_height,
	gfloat           *out_cover,
	gfloat           *out_peek
);

G_END_DECLS

#endif /* LF_ENEMY_TACTICS_PRIVATE_H */

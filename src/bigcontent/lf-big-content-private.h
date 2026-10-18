/*
 * lf-big-content-private.h - the offline big content's state and the
 *                            helpers its files share
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4.  Not installed, not scanned.  lf-big-content.c holds
 * the core (the ledger, options, effects, rewards, saving and the
 * command), lf-big-content-super.c the super dungeons,
 * lf-big-content-elite.c the Elite Gates and lf-big-content-serpent.c
 * the sea serpent.
 */

#ifndef LF_BIG_CONTENT_PRIVATE_H
#define LF_BIG_CONTENT_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* the hours of game time in seconds */
#define BC_HOUR (3600u)

/* the formula hooks an effect uses, one handler each */
enum {
	BC_HOOK_TO_HIT,
	BC_HOOK_ARMOR,
	BC_HOOK_DAMAGE,
	BC_HOOK_GOLD,
	BC_HOOK_PRICE,
	BC_HOOK_SPEED,
	BC_HOOK_COST,
	BC_HOOK_MAGNITUDE,
	BC_HOOK_COUNT
};

/* the super dungeon being run */
typedef struct {
	gchar    *id;
	guint     serial;      /* the run's number: tags and seeds */
	guint64   seed;
	guint     cleared;     /* wings cleared, a bit each */
	gint      wing;        /* the wing the player is in, -1 outside */
	guint64   keeper;      /* the load id of the wing's keeper */
	gboolean  keeper_slain;
	gboolean  locked;      /* began under a lockout: no full reward */
	gboolean  rewarded;    /* the full clear was paid */
	guint     slain;       /* foes of the run's wings the player killed */
} BcSuperRun;

/* one scheduler window cursor (an Elite Gate grade's, a serpent's) */
typedef struct {
	gchar    *id;
	guint64   next_window;
} BcWindow;

/* the realm's sea serpent as the realm tells the game (online only):
 * the realm runs the fight, the game only draws it */
typedef struct {
	gboolean        up;
	gchar          *room;      /* the exterior room key it is in */
	gchar          *id;
	gchar          *name;
	gdouble         x;         /* in the room's frame */
	gdouble         z;
	guint           health;
	guint           max_health;
	LfSerpentPhase  phase;
	gint64          heard_us;  /* monotonic time the realm last spoke of it */
} BcRealmSerpent;

/* the open gate when it is an Elite Gate */
typedef struct {
	gchar    *grade;
	guint     gate_id;
	gint      level;
	gboolean  warden_scaled;
} BcEliteOpen;

struct _LfBigContent {
	GObject              parent_instance;

	LfSession           *session;
	LfHookBus           *hooks;
	LfContentCatalogue  *catalogue;
	LfContentLedger     *ledger;

	/* hook handlers: the fixed ones and the effects' (0: not connected) */
	guint                hook_update;
	guint                hook_new_game;
	guint                hook_load;
	guint                hook_level_up;
	guint                hook_spawned;
	guint                hook_died;
	guint                hook_gate_closed;
	guint                hook_effects[BC_HOOK_COUNT];
	gulong               changed_id;
	gulong               config_id;

	/* a realm: the online feature's side of /content and the realm ledger's totals */
	LfBigContentRemoteFunc remote;
	gpointer             remote_data;
	GDestroyNotify       remote_notify;
	gint                 remote_effects[LF_CONTENT_EFFECT_COUNT];
	gboolean             has_remote_effects;

	gchar               *last_announcement;
	LfConfig            *config;        /* referenced: the option watcher */
	gboolean             busy;          /* inside a space change we caused */
	gboolean             spawning_keeper; /* the scaling skips the keeper being raised */

	/* super dungeons */
	guint                next_run_serial;
	BcSuperRun          *run;

	/* Elite Gates */
	GPtrArray           *elite_windows; /* BcWindow */
	BcEliteOpen         *elite;

	/* the sea serpent */
	GPtrArray           *serpent_windows; /* BcWindow */
	LfSerpentFight      *serpent;
	gdouble              harpoon_wait;  /* real seconds until the next harpoon */
	gdouble              crew_charge;   /* the crew's harpoon damage not yet dealt */
	BcRealmSerpent       realm_serpent; /* online: the realm's, drawn only */

	/* mods: the overlay files the catalogue was read from ("" none) */
	gchar               *catalogue_signature;
};

/* --- the core: lf-big-content.c --- */

gboolean
bc_option_bool(
	LfBigContent *self,
	const gchar  *name
);

gint
bc_option_int(
	LfBigContent *self,
	const gchar  *name,
	gint          fallback
);

guint64
bc_now(LfBigContent *self);

LfEntity *
bc_player(LfBigContent *self);

gint
bc_player_level(LfBigContent *self);

void
bc_announce(
	LfBigContent *self,
	const gchar  *text
);

void
bc_post(
	LfBigContent *self,
	const gchar  *text
);

/* the signal and the hook of one event (kind, id and a few numbers) */
void
bc_emit_event(
	LfBigContent *self,
	const gchar  *kind,
	const gchar  *id,
	gint          number
);

/* a deterministic 64-bit seed of the session's seed and two numbers */
guint64
bc_seed(
	LfBigContent *self,
	guint64       a,
	guint64       b
);

/* a window cursor list helper: the cursor of @id, made when missing */
BcWindow *
bc_window_get(
	GPtrArray   *windows,
	const gchar *id
);

void
bc_window_free(gpointer data);

GVariant *
bc_windows_save(GPtrArray *windows);

gboolean
bc_windows_restore(
	GPtrArray  *out,
	GVariant   *value
);

/* the next window to draw for a scheduler: draws the windows of
 * @interval_hours up to @now with the grade's @seed; sets
 * @out_open to the window's opening time when one has come and
 * returns TRUE (the cursor moved past it) */
gboolean
bc_window_draw(
	BcWindow *cursor,
	guint32   seed,
	guint     interval_hours,
	gint      chance,
	guint64   now
);

/* the first window not drawn: its opening time unknown until drawn;
 * returns the time the cursor's window opens at (0: none soon) */
guint64
bc_window_peek(
	const BcWindow *cursor,
	guint32         seed,
	guint           interval_hours,
	gint            chance
);

/* --- the realm's serpent (online): lf-big-content.c --- */

/* what the realm said of its serpent: risen, or its state every second */
void
bc_realm_serpent_set(
	LfBigContent   *self,
	const gchar    *room,
	const gchar    *id,
	const gchar    *name,
	gdouble         x,
	gdouble         z,
	guint           health,
	guint           max_health,
	LfSerpentPhase  phase
);

/* the health a harpoon's answer told */
void
bc_realm_serpent_set_health(
	LfBigContent *self,
	guint         health,
	guint         max_health
);

/* slain, gone, or the game left the realm */
void
bc_realm_serpent_clear(LfBigContent *self);

/* the realm's serpent, NULL when none is up */
const BcRealmSerpent *
bc_realm_serpent_get(LfBigContent *self);

/* --- shared world quests: what a kill or pick-up counts for --- */

/* the world quest template of @id (the built-in templates the realm's
 * boards roll from), NULL when unknown */
const LfWorldQuestTemplate *
bc_world_quest_template_find(const gchar *id);

/* whether a kill of the mobile @mobile (@kill) or a pick-up of the item
 * @group / @index (!@kill) counts for a quest of @template */
gboolean
bc_world_quest_template_fits(
	const LfWorldQuestTemplate *template,
	gboolean                    kill,
	gint                        mobile,
	gint                        group,
	gint                        index
);

/* --- super dungeons: lf-big-content-super.c --- */

void
bc_super_update(
	LfBigContent *self,
	gdouble       delta
);

void
bc_super_on_spawned(
	LfBigContent *self,
	LfEnemy      *enemy
);

void
bc_super_on_died(
	LfBigContent *self,
	guint64       load_id
);

GVariant *
bc_super_save(LfBigContent *self);

gboolean
bc_super_restore(
	LfBigContent  *self,
	GVariant      *value,
	BcSuperRun   **out_run,
	GError       **error
);

void
bc_super_free_run(BcSuperRun *run);

void
bc_super_reset(LfBigContent *self);

/* --- Elite Gates: lf-big-content-elite.c --- */

void
bc_elite_update(LfBigContent *self);

void
bc_elite_on_spawned(
	LfBigContent *self,
	LfEnemy      *enemy
);

void
bc_elite_on_gate_closed(
	LfBigContent *self,
	LfHookEvent  *event
);

GVariant *
bc_elite_save(LfBigContent *self);

gboolean
bc_elite_restore(
	LfBigContent  *self,
	GVariant      *value,
	GPtrArray    **out_windows,
	BcEliteOpen  **out_open,
	GError       **error
);

void
bc_elite_free_open(BcEliteOpen *open);

void
bc_elite_reset(LfBigContent *self);

/* --- the sea serpent: lf-big-content-serpent.c --- */

void
bc_serpent_update(
	LfBigContent *self,
	gdouble       delta
);

GVariant *
bc_serpent_save(LfBigContent *self);

gboolean
bc_serpent_restore(
	LfBigContent     *self,
	GVariant         *value,
	GPtrArray       **out_windows,
	LfSerpentFight  **out_fight,
	GError          **error
);

void
bc_serpent_reset(LfBigContent *self);

G_END_DECLS

#endif /* LF_BIG_CONTENT_PRIVATE_H */

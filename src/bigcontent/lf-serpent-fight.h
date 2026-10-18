/*
 * lf-serpent-fight.h - one sea serpent's fight: its health, phases,
 *                      strikes and who hurt it
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4 (docs/bigcontent/sea-serpent.org).  The state machine
 * of a sea serpent, free of sessions, ships and networks so the offline
 * game (#LfBigContent: the helm's ship takes the strikes) and the
 * realm (#LfServerContent: every sailor in reach tags it) run the very
 * same fight.  The owner moves time on (lf_serpent_fight_update()) and
 * tells the fight what is near; the fight says who it strikes and for
 * how much hull.
 *
 *   rising     the first %LF_SERPENT_RISE_SECONDS: it breaks the
 *              surface and cannot be hurt
 *   surfaced   above two thirds of its health: strikes at its pace
 *   thrashing  below two thirds: strikes a quarter sooner
 *   enraged    below a third: strikes half as often again and a second
 *              target with each strike
 *   slain      its health is gone
 *   gone       its time ran out (lf_serpent_fight_expire())
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERPENT_FIGHT_H
#define LF_SERPENT_FIGHT_H

#include <glib-object.h>

#include "lf-types.h"
#include "bigcontent/lf-content-defs.h"
#include "bigcontent/lf-group-scale.h"

G_BEGIN_DECLS

/**
 * LF_SERPENT_RISE_SECONDS:
 *
 * Seconds a serpent takes to rise before it can strike or be struck.
 */
#define LF_SERPENT_RISE_SECONDS (2.5)

/**
 * LF_SERPENT_MIN_SHARE:
 *
 * Per mille of a serpent's health a player must have taken off it to
 * share its reward.
 */
#define LF_SERPENT_MIN_SHARE (10)

/**
 * LfSerpentPhase:
 * @LF_SERPENT_PHASE_RISING: breaking the surface, untouchable
 * @LF_SERPENT_PHASE_SURFACED: above two thirds of its health
 * @LF_SERPENT_PHASE_THRASHING: between a third and two thirds
 * @LF_SERPENT_PHASE_ENRAGED: below a third
 * @LF_SERPENT_PHASE_SLAIN: dead
 * @LF_SERPENT_PHASE_GONE: dived for good, its time ran out
 *
 * Where a fight is (nicks "rising", "surfaced", "thrashing",
 * "enraged", "slain", "gone").
 */
typedef enum {
	LF_SERPENT_PHASE_RISING,
	LF_SERPENT_PHASE_SURFACED,
	LF_SERPENT_PHASE_THRASHING,
	LF_SERPENT_PHASE_ENRAGED,
	LF_SERPENT_PHASE_SLAIN,
	LF_SERPENT_PHASE_GONE
} LfSerpentPhase;

GType lf_serpent_phase_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SERPENT_PHASE (lf_serpent_phase_get_type())

/**
 * LfSerpentTarget:
 * @who: the name the owner knows the target by (a ship's, an account)
 * @distance: metres from the serpent
 *
 * Something the serpent could strike.
 */
typedef struct {
	const gchar *who;
	gdouble      distance;
} LfSerpentTarget;

/**
 * LfSerpentStrike:
 * @who: the target (a copy owned by the strike list)
 * @hull: hull points it loses
 *
 * One strike of an update.
 */
typedef struct {
	gchar  *who;
	guint   hull;
} LfSerpentStrike;

/**
 * LfSerpentContribution:
 * @who: the player
 * @damage: the health they took off the serpent
 * @share: their part of all the damage dealt, 0 .. 1
 * @paid: they took at least %LF_SERPENT_MIN_SHARE per mille of its health
 *
 * One tagger of a serpent.
 */
typedef struct {
	gchar   *who;
	guint    damage;
	gdouble  share;
	gboolean paid;
} LfSerpentContribution;

#define LF_TYPE_SERPENT_FIGHT (lf_serpent_fight_get_type())
G_DECLARE_FINAL_TYPE(LfSerpentFight, lf_serpent_fight, LF, SERPENT_FIGHT, GObject)

/**
 * lf_serpent_fight_new:
 * @def: (skip): the serpent (copied: the fight keeps its numbers)
 * @scale: (nullable) (skip): the group scale, %NULL for a party of one
 *   (the serpent's health is scaled by it)
 * @expires_at: the time it dives for good, in the owner's seconds
 *
 * Returns: (transfer full): a serpent rising, at its full health
 */
LfSerpentFight *
lf_serpent_fight_new(
	const LfSerpentDef  *def,
	const LfGroupScale  *scale,
	guint64              expires_at
);

/**
 * lf_serpent_fight_get_id:
 * @self: a fight
 *
 * Returns: (transfer none): the serpent's catalogue id
 */
const gchar *
lf_serpent_fight_get_id(LfSerpentFight *self);

/**
 * lf_serpent_fight_get_name:
 * @self: a fight
 *
 * Returns: (transfer none): the serpent's name
 */
const gchar *
lf_serpent_fight_get_name(LfSerpentFight *self);

/**
 * lf_serpent_fight_get_health:
 * @self: a fight
 *
 * Returns: the health left
 */
guint
lf_serpent_fight_get_health(LfSerpentFight *self);

/**
 * lf_serpent_fight_get_max_health:
 * @self: a fight
 *
 * Returns: the health it began with (scaled)
 */
guint
lf_serpent_fight_get_max_health(LfSerpentFight *self);

/**
 * lf_serpent_fight_get_phase:
 * @self: a fight
 *
 * Returns: the phase
 */
LfSerpentPhase
lf_serpent_fight_get_phase(LfSerpentFight *self);

/**
 * lf_serpent_fight_get_reach:
 * @self: a fight
 *
 * Returns: metres within which it strikes and is struck
 */
gdouble
lf_serpent_fight_get_reach(LfSerpentFight *self);

/**
 * lf_serpent_fight_get_expires_at:
 * @self: a fight
 *
 * Returns: the time it dives for good
 */
guint64
lf_serpent_fight_get_expires_at(LfSerpentFight *self);

/**
 * lf_serpent_fight_is_over:
 * @self: a fight
 *
 * Returns: whether it is slain or gone
 */
gboolean
lf_serpent_fight_is_over(LfSerpentFight *self);

/**
 * lf_serpent_fight_set_position:
 * @self: a fight
 * @x: the serpent's Daggerfall world X
 * @z: its world Z
 */
void
lf_serpent_fight_set_position(
	LfSerpentFight *self,
	gdouble         x,
	gdouble         z
);

/**
 * lf_serpent_fight_get_position:
 * @self: a fight
 * @out_x: (out) (optional): its world X
 * @out_z: (out) (optional): its world Z
 */
void
lf_serpent_fight_get_position(
	LfSerpentFight *self,
	gdouble        *out_x,
	gdouble        *out_z
);

/**
 * lf_serpent_fight_damage:
 * @self: a fight
 * @who: the player who strikes (a name of 1 .. 64 bytes)
 * @amount: the damage rolled
 * @distance: metres between the striker and the serpent
 *
 * A harpoon, a cannon ball, a blow.  Nothing happens while it rises, is
 * over, or when @distance is past its reach.  A blow that takes more
 * than the health left takes the rest.
 *
 * Returns: the health taken off (0 when nothing happened)
 */
guint
lf_serpent_fight_damage(
	LfSerpentFight  *self,
	const gchar     *who,
	guint            amount,
	gdouble          distance
);

/**
 * lf_serpent_fight_update:
 * @self: a fight
 * @delta: seconds that passed (0 .. 60)
 * @targets: (array length=n_targets) (nullable) (skip): what is near
 * @n_targets: how many
 *
 * Moves the fight on: the rise ends, the strike timer runs, and each
 * strike hits the nearest target in reach (a second one when enraged).
 * The strike's hull damage is the serpent's, a third higher while
 * enraged.
 *
 * Returns: (transfer full) (element-type LfSerpentStrike) (skip): the
 *   strikes of this update (free with lf_serpent_strike_free())
 */
GPtrArray *
lf_serpent_fight_update(
	LfSerpentFight        *self,
	gdouble                delta,
	const LfSerpentTarget *targets,
	guint                  n_targets
);

/**
 * lf_serpent_strike_free:
 * @strike: (nullable) (skip): a strike
 */
void
lf_serpent_strike_free(LfSerpentStrike *strike);

/**
 * lf_serpent_fight_expire:
 * @self: a fight
 * @now: the time now, in the owner's seconds
 *
 * Returns: %TRUE when its time ran out just now (it dives, phase gone)
 */
gboolean
lf_serpent_fight_expire(
	LfSerpentFight *self,
	guint64         now
);

/**
 * lf_serpent_fight_get_contributions:
 * @self: a fight
 *
 * Returns: (transfer full) (element-type LfSerpentContribution) (skip):
 *   who hurt it, the most damage first (free with
 *   lf_serpent_contribution_free())
 */
GPtrArray *
lf_serpent_fight_get_contributions(LfSerpentFight *self);

/**
 * lf_serpent_contribution_free:
 * @contribution: (nullable) (skip): a contribution
 */
void
lf_serpent_contribution_free(LfSerpentContribution *contribution);

/**
 * lf_serpent_fight_get_strikes:
 * @self: a fight
 *
 * Returns: strikes it made in all
 */
guint
lf_serpent_fight_get_strikes(LfSerpentFight *self);

/**
 * lf_serpent_fight_save_state:
 * @self: a fight
 *
 * Returns: (transfer full): the state, an a{sv}
 */
GVariant *
lf_serpent_fight_save_state(LfSerpentFight *self);

/**
 * lf_serpent_fight_new_from_state:
 * @catalogue: the catalogue that names the serpent
 * @state: a state of lf_serpent_fight_save_state()
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the fight; %LF_ERROR_INVALID_DATA
 *   for a state of the wrong type, an unknown serpent, health past its
 *   maximum, a phase out of range, or contributions past the limit
 */
LfSerpentFight *
lf_serpent_fight_new_from_state(
	LfContentCatalogue  *catalogue,
	GVariant            *state,
	GError             **error
);

G_END_DECLS

#endif /* LF_SERPENT_FIGHT_H */

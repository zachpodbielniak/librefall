/*
 * lf-revenant-arc.c - the feud's later arc: habits, weakness, last stand,
 * signature blow
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The gaps unit G9 (U12.3's "Left": Daggerfall Online's later feud arc,
 * re-derived on our own numbers and lines; no code copied).  With
 * foes.revenants and foes.revenant-arc a standing revenant
 *
 *   - meets the player's blows of the habit it learned (the way the
 *     player hurt it most in the fight of its last deed) at a quarter
 *     less (LF_REVENANT_HABIT_SCALE),
 *   - hides a weakness drawn from its seed: blows of that way do half as
 *     much again (LF_REVENANT_WEAKNESS_SCALE), and the first one found
 *     is told and remembered (saved, "weakness-known"),
 *   - makes a last stand once a return under a quarter of its health:
 *     its blows do half as much again for LF_REVENANT_LAST_STAND_SECONDS,
 *   - strikes its signature blow (a name drawn from its seed) ten
 *     seconds after its first blow and as often again: twice the damage.
 *
 * Each moment is told through LfRevenants::taunted (a HUD line, the
 * same path as its taunt).  The state of a fight lives on the foe
 * (object data ARC_DATA_KEY) and is not saved: a reload starts the
 * fight's clocks again; the habit and the found weakness are saved on
 * the record (revenants section 2).  The arc's clock is the sum of the
 * ledger's ticks (lf_revenants_update()), so paused play does not count.
 */

#include "librefall.h"
#include "foes/lf-revenant-private.h"

#include <math.h>

#define ARC_DATA_KEY      "lf-revenant-arc"
#define ARC_SESSION_KEY   "lf-revenant-arc-hooks"
#define ARC_DAMAGE_PRIORITY (850)  /* before the ledger's yield (900) */

/* one foe's part of the arc (object data ARC_DATA_KEY) */
typedef struct {
	guint    tallies[LF_REVENANT_N_HABITS]; /* the player's blows on it, per way */
	gboolean struck;          /* it has struck once: the signature clock runs */
	gdouble  signature_at;    /* arc clock of its next signature blow */
	gboolean stood;           /* its last stand is spent this return */
	gdouble  stand_until;     /* arc clock its last stand ends */
	gboolean habit_told;      /* "it has learned them" said this return */
} FoeArc;

enum {
	ARC_HOOK_DAMAGE,
	ARC_HOOK_DAMAGE_APPLIED,
	N_ARC_HOOKS
};

/* the arc of one ledger (object data of the LfRevenants) */
typedef struct {
	LfRevenants *revenants;   /* weak: the data dies with it */
	LfHookBus   *hooks;       /* owned */
	guint        ids[N_ARC_HOOKS];
	gdouble      clock;       /* seconds of play */
} Arc;

static void
arc_free(gpointer data)
{
	Arc *arc;
	guint i;

	arc = (Arc *)data;
	for (i = 0; i < N_ARC_HOOKS; i++)
		if (arc->ids[i] != 0)
			lf_hook_bus_disconnect(arc->hooks, arc->ids[i]);
	g_clear_object(&arc->hooks);
	g_free(arc);
}

static FoeArc *
foe_arc_of(LfEnemy *enemy)
{
	FoeArc *foe;

	foe = (FoeArc *)g_object_get_data(G_OBJECT(enemy), ARC_DATA_KEY);
	if (foe == NULL) {
		foe = g_new0(FoeArc, 1);
		g_object_set_data_full(G_OBJECT(enemy), ARC_DATA_KEY, foe, g_free);
	}
	return foe;
}

/* is the arc on: revenants enabled and foes.revenant-arc */
static gboolean
arc_on(Arc *arc)
{
	LfSession *session;
	gboolean on;

	if (arc->revenants == NULL || !lf_revenants_is_enabled(arc->revenants))
		return FALSE;
	session = lf_revenants_get_session(arc->revenants);
	if (session == NULL || lf_session_get_config(session) == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(lf_session_get_config(session), "foes-revenant-arc", &on, NULL);
	return on;
}

/* the way a hook event's blow was struck */
static LfRevenantHabit
habit_of_event(LfHookEvent *event)
{
	const gchar *nick;
	gint source;

	nick = lf_hook_event_get_string(event, "source");
	if (nick == NULL || !lf_enum_from_nick(LF_TYPE_DAMAGE_SOURCE, nick, &source))
		return LF_REVENANT_HABIT_NONE;
	return lf_revenant_habit_for_source((LfDamageSource)source);
}

/* a standing (not kneeling, not ended) revenant's record for @object */
static LfRevenant *
standing_record(GObject *object)
{
	LfRevenant *revenant;

	if (object == NULL || !LF_IS_ENEMY(object))
		return NULL;
	revenant = lf_revenants_find_for_enemy(LF_ENEMY(object));
	if (revenant == NULL || lf_revenant_get_state(revenant) != LF_REVENANT_STATE_OUT)
		return NULL;
	return revenant;
}

/* tells a moment of the arc (the HUD line of LfRevenants::taunted) */
static void
tell(
	Arc         *arc,
	LfRevenant  *revenant,
	LfEnemy     *enemy,
	const gchar *moment
){
	g_autofree gchar *line = NULL;

	line = lf_revenant_make_arc_line(revenant, moment);
	if (line != NULL)
		g_signal_emit_by_name(arc->revenants, "taunted", revenant, enemy, line);
}

/* damage, before the ledger's yield: the habit, the weakness, the last
 * stand and the signature blow change the blow */
static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	Arc *arc;
	LfSession *session;
	LfRevenant *revenant;
	GObject *subject;
	gint64 amount;
	guint64 attacker;
	gdouble scale;

	arc = (Arc *)user_data;
	if (!arc_on(arc))
		return FALSE;
	amount = lf_hook_event_get_int(event, "amount", 0);
	if (amount <= 0)
		return FALSE;
	subject = lf_hook_event_get_subject(event);
	attacker = (guint64)lf_hook_event_get_int(event, "attacker-load-id", 0);
	scale = 1.0;

	/* --- the player's blow on a standing revenant --- */
	revenant = standing_record(subject);
	if (revenant != NULL && attacker == LF_ENTITY_PLAYER_LOAD_ID) {
		LfRevenantHabit habit;
		FoeArc *foe;

		habit = habit_of_event(event);
		if (habit == LF_REVENANT_HABIT_NONE)
			return FALSE;
		foe = foe_arc_of(LF_ENEMY(subject));
		scale = lf_revenant_blow_scale(revenant, habit);
		if (habit == lf_revenant_get_weakness(revenant) && !lf_revenant_is_weakness_known(revenant)) {
			revenant->weakness_known = TRUE;
			lf_revenants_touch(arc->revenants, revenant);
			tell(arc, revenant, LF_ENEMY(subject), "weakness");
		} else if (habit == lf_revenant_get_habit(revenant) && habit != lf_revenant_get_weakness(revenant) &&
		           !foe->habit_told) {
			foe->habit_told = TRUE;
			tell(arc, revenant, LF_ENEMY(subject), "habit");
		}
	}

	/* --- a standing revenant's blow on the player --- */
	else if (subject != NULL && LF_IS_ENTITY(subject) &&
	         lf_entity_get_load_id(LF_ENTITY(subject)) == LF_ENTITY_PLAYER_LOAD_ID && attacker != 0) {
		LfEntity *striker;
		FoeArc *foe;

		session = lf_revenants_get_session(arc->revenants);
		striker = session != NULL && lf_session_get_entities(session) != NULL
		          ? lf_entity_manager_find(lf_session_get_entities(session), attacker) : NULL;
		revenant = striker != NULL ? standing_record(G_OBJECT(striker)) : NULL;
		if (revenant == NULL)
			return FALSE;
		foe = foe_arc_of(LF_ENEMY(striker));
		if (!foe->struck) {
			/* its first blow starts the signature clock */
			foe->struck = TRUE;
			foe->signature_at = arc->clock + LF_REVENANT_SIGNATURE_SECONDS;
		} else if (arc->clock >= foe->signature_at) {
			foe->signature_at = arc->clock + LF_REVENANT_SIGNATURE_SECONDS;
			scale *= LF_REVENANT_SIGNATURE_SCALE;
			tell(arc, revenant, LF_ENEMY(striker), "signature");
		}
		if (foe->stood && arc->clock < foe->stand_until)
			scale *= LF_REVENANT_LAST_STAND_SCALE;
	} else
		return FALSE;

	if (scale != 1.0)
		lf_hook_event_set_int(event, "amount", MAX((gint64)1, (gint64)llround((gdouble)amount * scale)));
	return FALSE;
}

/* damage-applied: the tallies a deed learns from; the last stand */
static gboolean
on_damage_applied(
	LfHookEvent *event,
	gpointer     user_data
){
	Arc *arc;
	LfRevenant *revenant;
	GObject *subject;
	LfRevenantHabit habit;
	FoeArc *foe;
	gint64 health;
	gint64 max_health;

	arc = (Arc *)user_data;
	subject = lf_hook_event_get_subject(event);
	if (subject == NULL || !LF_IS_ENEMY(subject) || arc->revenants == NULL ||
	    !lf_revenants_is_enabled(arc->revenants) ||
	    (guint64)lf_hook_event_get_int(event, "attacker-load-id", 0) != LF_ENTITY_PLAYER_LOAD_ID)
		return FALSE;

	/* --- every foe the player hurts keeps count (a deed learns from it) --- */
	habit = habit_of_event(event);
	foe = foe_arc_of(LF_ENEMY(subject));
	if (habit != LF_REVENANT_HABIT_NONE)
		foe->tallies[habit]++;

	/* --- a standing revenant under the line makes its last stand --- */
	revenant = standing_record(subject);
	if (revenant == NULL || foe->stood || lf_hook_event_get_boolean(event, "fatal", FALSE) || !arc_on(arc))
		return FALSE;
	health = lf_hook_event_get_int(event, "health", 0);
	max_health = lf_hook_event_get_int(event, "max-health", 1);
	if (health <= 0 || max_health <= 0 || (gdouble)health >= LF_REVENANT_LAST_STAND_HEALTH * (gdouble)max_health)
		return FALSE;
	foe->stood = TRUE;
	foe->stand_until = arc->clock + LF_REVENANT_LAST_STAND_SECONDS;
	tell(arc, revenant, LF_ENEMY(subject), "last-stand");
	return FALSE;
}

void
lf_revenants_arc_attach(
	LfRevenants *self,
	LfHookBus   *hooks
){
	Arc *arc;

	g_return_if_fail(LF_IS_REVENANTS(self));

	if (hooks == NULL || g_object_get_data(G_OBJECT(self), ARC_SESSION_KEY) != NULL)
		return;
	arc = g_new0(Arc, 1);
	arc->revenants = self;
	arc->hooks = (LfHookBus *)g_object_ref(hooks);
	arc->ids[ARC_HOOK_DAMAGE] = lf_hook_bus_connect_full(hooks, LF_HOOK_DAMAGE, LF_REVENANTS_HOOK_OWNER,
	                                                     on_damage, arc, NULL, ARC_DAMAGE_PRIORITY);
	arc->ids[ARC_HOOK_DAMAGE_APPLIED] = lf_hook_bus_connect_full(hooks, LF_HOOK_DAMAGE_APPLIED,
	                                                             LF_REVENANTS_HOOK_OWNER, on_damage_applied,
	                                                             arc, NULL, -10);
	g_object_set_data_full(G_OBJECT(self), ARC_SESSION_KEY, arc, arc_free);
}

void
lf_revenants_arc_learn(
	LfRevenant *revenant,
	LfEnemy    *enemy
){
	FoeArc *foe;
	LfRevenantHabit habit;

	g_return_if_fail(revenant != NULL);

	if (enemy == NULL)
		return;
	foe = (FoeArc *)g_object_get_data(G_OBJECT(enemy), ARC_DATA_KEY);
	if (foe == NULL)
		return;
	habit = lf_revenant_pick_habit(foe->tallies);
	if (habit != LF_REVENANT_HABIT_NONE)
		revenant->habit = habit;
}

void
lf_revenants_arc_tick(
	LfRevenants *self,
	gdouble      delta
){
	Arc *arc;

	arc = (Arc *)g_object_get_data(G_OBJECT(self), ARC_SESSION_KEY);
	if (arc != NULL && isfinite(delta) && delta > 0.0)
		arc->clock += delta;
}

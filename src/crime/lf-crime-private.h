/*
 * lf-crime-private.h - the law's internals shared by the activation, the rest, the court and its window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.6 (m6-crime).  Not installed and not introspected.  The building
 * door block of lf-activation.c, the vagrancy block of lf-rest.c, the
 * court (lf-court.c) and the court window reach the crime system
 * through these.
 */

#ifndef LF_CRIME_PRIVATE_H
#define LF_CRIME_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* what the building door block does with a door (lf_crime_building_door()) */
typedef enum {
	LF_CRIME_DOOR_ENTER,      /* open, or the lock was picked: go in */
	LF_CRIME_DOOR_LOCKED      /* locked: a message was posted, stay out */
} LfCrimeDoorVerdict;

/* one integer / double of data/tables/crimes.yaml below "data" */
G_GNUC_INTERNAL gint
lf_crime_table_int(
	const gchar *path,
	gint         fallback
);

G_GNUC_INTERNAL gdouble
lf_crime_table_double(
	const gchar *path,
	gdouble      fallback
);

/* frees the GWeakRef the crime system leaves on its world */
G_GNUC_INTERNAL void
lf_crime_weak_ref_free(gpointer data);

/*
 * lf_crime_system_find_for_world:
 * The crime system attached to the session that owns @world (the
 * activation only knows its world), or NULL before any attach.
 */
G_GNUC_INTERNAL LfCrimeSystem *
lf_crime_system_find_for_world(LfWorld *world);

/* the attached session (transfer none), or NULL */
G_GNUC_INTERNAL LfSession *
lf_crime_system_peek_session(LfCrimeSystem *self);

/*
 * lf_crime_building_door:
 * The building door block of the activation (PlayerActivate's
 * ActivateStaticDoor for building doors outside): the building's
 * name for the enter-building hook (@out_name, never NULL on return),
 * the lock (lf_building_directory_is_door_locked()), the lock's
 * description outside steal mode, lock picking in steal mode (one try
 * per Lockpicking level, lf_crime_exterior_lockpick_chance()), the
 * breaking in.  @key is the activation's (unpacked) building key.
 */
G_GNUC_INTERNAL LfCrimeDoorVerdict
lf_crime_building_door(
	LfCrimeSystem       *self,
	LfActivationMode     mode,
	const LfBuildingKey *key,
	gint                 building_type,
	gchar              **out_name
);

/*
 * lf_crime_pick_action_door:
 * DaggerfallActionDoor.AttemptLockpicking for a locked, closed action
 * door in steal mode: one try per Lockpicking level, a magically held
 * lock never opens, lf_crime_interior_lockpick_chance(); success
 * unlocks and opens the door.  Returns TRUE when the door was opened.
 */
G_GNUC_INTERNAL gboolean
lf_crime_pick_action_door(
	LfCrimeSystem  *self,
	LfActionSystem *actions,
	LfSceneObject  *door
);

/*
 * lf_crime_system_check_rest:
 * The vagrancy block of lf_rest_start(): resting (not loitering)
 * outside in a town's area is vagrancy.  With ui.illegal-rest-warning
 * the first try is refused with the warning and a second try within the
 * same game hour camps anyway (the window's "yes"); without the warning
 * the rest is refused.  Either way the camping that happens or is
 * refused commits %LF_CRIME_VAGRANCY.  Returns FALSE with
 * %LF_ERROR_NOT_ALLOWED when the rest must not start.
 */
G_GNUC_INTERNAL gboolean
lf_crime_system_check_rest(
	LfCrimeSystem  *self,
	LfSession      *session,
	LfRestMode      mode,
	GError        **error
);

/* the legal reputation the court gives back (PlayerEntity's half of the loss) */
G_GNUC_INTERNAL gint
lf_crime_system_get_half_lost(LfCrimeSystem *self);

/*
 * lf_crime_system_finish_sentence:
 * The crime is answered: the pursuit, the arrest and the guards end
 * (the city watch entities are removed, as ReleaseFromPrison's
 * ClearEnemies).
 */
G_GNUC_INTERNAL void
lf_crime_system_finish_sentence(
	LfCrimeSystem *self,
	LfSession     *session
);

/* --- the court in steps (lf-court.c; the window plays them one by one) --- */

/*
 * lf_court_try_rescue:
 * The guilds' rescue before the plea: a Dark Brotherhood member charged
 * with assault or murder, or a Thieves Guild member charged with
 * (attempted) breaking and entering, trespassing or pickpocketing, is
 * freed when the guild's rank is at least a 0 .. 19 roll.  TRUE with
 * @out filled (%LF_PUNISHMENT_NONE, rescued_by the guild).
 */
G_GNUC_INTERNAL gboolean
lf_court_try_rescue(
	LfSession  *session,
	LfSentence *out
);

/*
 * lf_court_charge:
 * HandleCourtLogic's state 0: the severe roll (banishment), the penalty
 * split into the fine and prison, limited by the player's gold.  @out is
 * the sentence before the plea.
 */
G_GNUC_INTERNAL gboolean
lf_court_charge(
	LfSession   *session,
	LfSentence  *out,
	GError     **error
);

/*
 * lf_court_plead:
 * The plea on a charge of lf_court_charge(): guilty halves the fine and
 * the prison days (a severe charge is banishment); not guilty rolls
 * lf_crime_court_chance() (debate: Etiquette, bribe: Mercantile and the
 * bribe's gold): freed, or found guilty (banishment for a severe
 * charge, else the fine doubled, kept or halved by the legal
 * reputation plus a d100).  @charge and @out may be the same.
 */
G_GNUC_INTERNAL void
lf_court_plead(
	LfSession        *session,
	LfCourtPlea       plea,
	const LfSentence *charge,
	LfSentence       *out
);

/* the bribe a not-guilty bribe plea costs for @charge */
G_GNUC_INTERNAL gint
lf_court_get_bribe(const LfSentence *charge);

/* --- M13 (U13.8): what the law (lf-law.c) needs of the crime system --- */

/*
 * lf_crime_system_charge:
 * A pursuit of @crime in @region without a new reputation loss (the
 * bounty's crime, for a player who surrenders to a challenge): the
 * pursuit's map pixel is the player's, no guards are called.
 */
G_GNUC_INTERNAL void
lf_crime_system_charge(
	LfCrimeSystem *self,
	LfSession     *session,
	LfCrime        crime,
	gint           region
);

/* a living person (any building) sees the player */
G_GNUC_INTERNAL gboolean
lf_crime_system_seen_by_person(LfSession *session);

/* the nearest living city watch guard within @reach metres, or NULL */
G_GNUC_INTERNAL LfEntity *
lf_crime_system_guard_within(
	LfSession *session,
	gfloat     reach
);

G_END_DECLS

#endif /* LF_CRIME_PRIVATE_H */

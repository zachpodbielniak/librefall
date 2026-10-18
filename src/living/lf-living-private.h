/*
 * lf-living-private.h - the living world's internals shared with the
 * people of the town (lf-npc-manager.c) and the script API
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.6.  Not installed, not scanned.
 */

#ifndef LF_LIVING_PRIVATE_H
#define LF_LIVING_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* one standing body of a party near the player */
typedef struct {
	gfloat  position[3];
	gfloat  yaw;
	gint    archive;
	gint    record;
	gboolean walking;
} LfLivingBody;

/* the group's data, written by lf-living.c (lf-living-group.c reads it) */
struct _LfLivingGroup {
	GObject              parent_instance;

	guint                id;
	LfLivingGroupKind    kind;
	LfLivingGroupState   state;
	gchar               *origin;
	gchar               *destination;
	LfRoadRoute         *route;
	gdouble             *cumulative;   /* world units from the start to each point */
	gdouble              length;       /* world units */
	gdouble              travelled;    /* world units */
	gdouble              timer;        /* game seconds left of a fight, a stay, the remains */
	gint                 members;
	gint                 guards;
	gint                 gold;
	gint                 quality;
	guint32              seed;
	LfRaidOutcome        outcome;
	gint                 defenders;
	gint                 foes;         /* the bandits' strength in a fight */
	gboolean             announced;

	/* near the player (not saved) */
	gboolean             near;
	GArray              *bodies;       /* LfLivingBody */
	GArray              *foe_ids;      /* guint64 load ids of its enemies (hostile, or bandits) */
	gboolean             real_fight;   /* bandits stand as enemies */
};

/* the world position at @travelled world units along the route */
void
lf_living_group_position_at(
	LfLivingGroup *self,
	gdouble        travelled,
	gdouble       *out_x,
	gdouble       *out_z,
	gdouble       *out_heading
);

/* sets the route and its cumulative lengths (takes a reference) */
void
lf_living_group_set_route(
	LfLivingGroup *self,
	LfRoadRoute   *route
);

/* a new, empty group (lf-living.c fills it) */
LfLivingGroup *
lf_living_group_new_internal(void);

/* the world position of a map pixel's centre */
void
lf_living_pixel_centre(
	gint     x,
	gint     y,
	gdouble *wx,
	gdouble *wz
);

/*
 * lf_living_presence_of:
 * Under `living.schedules`: the presence of a static person placed in
 * a building of @building_type that is open now or not, at the clock's
 * hour (the person's seed is their load id), through
 * %LF_HOOK_LIVING_ACTIVITY.  Asleep people are marked
 * (lf_living_npc_is_asleep()).
 */
LfLivingPresence
lf_living_presence_of(
	LfLiving *self,
	LfNpc    *npc,
	gint      building_type,
	gboolean  open_now
);

/* whether a person is asleep (marked by lf_living_presence_of()) */
gboolean
lf_living_npc_is_asleep(LfNpc *npc);

/*
 * lf_living_collect_beds:
 * The engine positions (x, z of each bed's model record; y unset) of
 * the beds (models 41000 .. 41002) of an interior, in record order.
 */
GArray *
lf_living_collect_beds(
	LfRmbBlock *block,
	guint       record
);

/*
 * lf_living_street_allowance:
 * The walkers a town allows out now: the classic all by day and none
 * by night, or under `living.schedules` the hour's share.
 */
guint
lf_living_street_allowance(
	LfSession *session,
	guint      max_population,
	gboolean   day
);

/* the hour of the session's clock, 0 .. 23 (12 without a clock) */
gint
lf_living_session_hour(LfSession *session);

G_END_DECLS

#endif /* LF_LIVING_PRIVATE_H */

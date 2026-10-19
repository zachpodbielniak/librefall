/*
 * lf-steeds-private.h - the steeds' state shared by their source files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.3.  Not installed and not introspected: lf-steeds.c (the
 * owned steeds, care, following, saves), lf-steeds-yards.c (the merchant
 * yards), lf-steeds-caravan.c (the caravan's inside) and
 * lf-steeds-draw.c (the presentation) share the struct below.
 */

#ifndef LF_STEEDS_PRIVATE_H
#define LF_STEEDS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

#define LF_STEEDS_DATA_KEY     "lf-steeds"
#define LF_STEEDS_CARAVAN      "caravan"

/* map pixel side in engine units (32768 Daggerfall units / 40) */
#define LF_STEEDS_PIXEL_UNITS  (819.2)

struct _LfSteeds {
	GObject          parent_instance;

	LfSession       *session;       /* weak: the session owns us */
	LfHookBus       *hooks;         /* owned, nullable */
	gchar           *owner;         /* this instance's hook owner */
	LfConfig        *config;        /* owned, nullable */
	gulong           config_id;

	GPtrArray       *steeds;        /* LfSteed *, owned, oldest first */
	GHashTable      *cargo;         /* id -> LfItemCollection, wagons not active */
	guint            next_id;
	guint            active_horse;
	guint            active_wagon;

	/* the clock and the rider, for the tick */
	gboolean         have_clock;
	guint64          last_seconds;
	gboolean         have_ride;
	gdouble          ride_world[2];  /* Daggerfall world X, Z of the last tick */
	gdouble          changed_minutes;

	/* a fast-travel journey under way (travel-request .. arrival) */
	gboolean         journey;
	gint             journey_to[2];
	gdouble          journey_km;
	gboolean         journey_cart;

	gboolean         restored;      /* the section was read in this load */
	gdouble          combat_clock;  /* G2: seconds since the horses' last fight round */
	guint            kicks;         /* G2: kicks the horses dealt */
	gboolean         reconciling;   /* our own inventory changes */
	gboolean         yards_placed;

	/* the presentation (lf-steeds-draw.c) */
	gpointer         view;
	gboolean         view_third_person;  /* gaps G8: the rider seen from behind */
	gfloat           view_yaw;           /* the rider's look yaw (the camera rig's) */
	GDestroyNotify   view_free;
};

/* the owned steed @id, or NULL */
G_GNUC_INTERNAL LfSteed *
lf_steeds_find(
	LfSteeds *self,
	guint     id
);

/*
 * lf_steeds_set_rider_view:
 * gaps G8: whether the player is seen in third person and the yaw the
 * rider faces (the camera rig's: 0 looks along +Z, 90 along +X), for the
 * next lf_steeds_draw(): a wagon ridden in cart mode is then drawn behind
 * the player, its harness on the horse under them, trailing the way the
 * player last moved (the look yaw until they move).
 */
void
lf_steeds_set_rider_view(
	LfSteeds *self,
	gboolean  third_person,
	gfloat    yaw
);

/*
 * lf_steeds_rider_wagon_pose:
 * Where the wagon ridden behind a player standing at @feet and facing @yaw
 * (the camera rig's yaw) stands: its heading the rider's, its singletree
 * LF_STEEDS_RIDDEN_HITCH metres behind the player's feet, on their ground.
 */
#define LF_STEEDS_RIDDEN_HITCH (1.4f)
void
lf_steeds_rider_wagon_pose(
	const gfloat *feet,
	gfloat        yaw,
	LfWagonSize   size,
	gpointer      out_pose
);

/* the player's feet outside (engine), FALSE elsewhere */
G_GNUC_INTERNAL gboolean
lf_steeds_player_outside(
	LfSteeds *self,
	gfloat   *out_feet
);

/* a steed's feet outside (engine), FALSE without a position here */
G_GNUC_INTERNAL gboolean
lf_steeds_resolve(
	LfSteeds      *self,
	const LfSteed *steed,
	gfloat        *out_feet
);

/* stores an engine position as the steed's world position */
G_GNUC_INTERNAL void
lf_steeds_store(
	LfSteeds *self,
	LfSteed  *steed,
	const gfloat *feet
);

/* the "changed" signal, now */
G_GNUC_INTERNAL void
lf_steeds_emit_changed(LfSteeds *self);

/* owns a copy of @steed beside the player; the purchase path */
G_GNUC_INTERNAL guint
lf_steeds_own(
	LfSteeds  *self,
	LfSteed   *steed,
	GError   **error
);

/* gives or takes the horse (or cart) item without reconciling */
G_GNUC_INTERNAL void
lf_steeds_set_item(
	LfSteeds    *self,
	LfSteedKind  kind,
	gboolean     present
);

/* registers the caravan's interior builder with the session's world */
G_GNUC_INTERNAL void
lf_steeds_caravan_register(LfSteeds *self);

/* the yards for the session's world data (steeds.enabled + yards) */
G_GNUC_INTERNAL void
lf_steeds_yards_update(LfSteeds *self);

/* an activation at a yard's post or the caravan's door: TRUE consumed */
G_GNUC_INTERNAL gboolean
lf_steeds_yards_activate(
	LfSteeds    *self,
	LfHookEvent *event
);

/* the town's name for a stable (the current location's), or NULL */
G_GNUC_INTERNAL gchar *
lf_steeds_place_name(LfSteeds *self);

G_END_DECLS

#endif /* LF_STEEDS_PRIVATE_H */

/*
 * lf-sea-private.h - LfSea's insides, shared by lf-sea.c and
 * lf-sea-draw.c
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef LF_SEA_PRIVATE_H
#define LF_SEA_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* M15 (U15.2): sees the helm's keys after the ship stepped (naval
 * combat's broadsides on Crouch) */
typedef void (*LfSeaHelmInputFunc)(LfSea              *sea,
                                   const LfMotorInput *input,
                                   gdouble             delta,
                                   gpointer            user_data);

struct _LfSea {
	GObject      parent_instance;

	LfSession   *session;        /* weak */
	gchar       *owner;          /* the hook owner */
	LfConfig    *config;         /* owned */
	gulong       config_id;
	LfHookBus   *hooks;          /* owned */

	LfShipTable *table;          /* owned */
	LfSeabed    *seabed;         /* owned, made on first need */
	gboolean     seabed_tried;
	LfTerrainSampler *sampler;   /* weak: the sampler the seabed is set on */

	GPtrArray   *ships;          /* LfShip *, owned */
	guint        next_id;
	guint        helm;           /* the ship at the helm, 0 none */
	gboolean     anchor;         /* her anchor */
	gboolean     jump_held;      /* the anchor key's edge */
	gboolean     aground;        /* said once per grounding */
	gboolean     restored;       /* a save section was read */

	GHashTable  *harbours;       /* pixel key -> LfHarbour * */
	GHashTable  *no_harbour;     /* pixel keys without one */

	gboolean     have_override;
	LfWind       wind_override;

	gpointer       view;         /* lf-sea-draw.c's GPU side */
	GDestroyNotify view_free;

	/* M15 (U15.2): LfNaval's look at the helm's keys */
	LfSeaHelmInputFunc helm_input;
	gpointer           helm_input_data;
	/* M15 (U15.3): water past the seabed (the Eltheric Ocean) */
	LfSeaOpenWaterFunc open_water;
	gpointer           open_water_data;
	GDestroyNotify     open_water_destroy;

	/* M15 (U15.3): the detailed ships draw the hulls (their models) */
	gboolean           hide_hulls;
	/* the gaps unit: the quays near the player in the exterior's
	 * collision (LfHarbour * borrowed from harbours -> LfSceneObject *) */
	GHashTable        *quays;
	LfCollisionWorld  *quay_world;     /* owned ref while quays stand in it */
	guint64            next_quay;
};

/* lf-sea.c: a boolean option (FALSE without a config) */
gboolean
lf_sea_config_bool(
	LfSea       *self,
	const gchar *name
);

/* lf-sea.c: the streaming plan outside, else NULL */
LfStreamingPlan *
lf_sea_plan(LfSea *self);

/* engine position of a world point at engine height @y */
gboolean
lf_sea_world_to_engine(
	LfSea   *self,
	gdouble  world_x,
	gdouble  world_z,
	gfloat   y,
	gfloat  *out
);

/* the ground's engine height at a world point (the overworld, else the seabed) */
gfloat
lf_sea_ground_engine_y(
	LfSea   *self,
	gdouble  world_x,
	gdouble  world_z
);

/* lf-sea.c (U15.3): lets go of the helm, the player stays where they
 * are and the ship as she is (the walkable decks: the player steps
 * away from the helm onto her deck) */
void
lf_sea_release_helm(LfSea *self);

/* lf-sea.c (U15.3): a free berth lies near the ship at the helm, so
 * leaving the helm would tie her up there */
gboolean
lf_sea_helm_can_dock(LfSea *self);

G_END_DECLS

#endif /* LF_SEA_PRIVATE_H */

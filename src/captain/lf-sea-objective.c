/*
 * lf-sea-objective.c - LfSeaObjectiveSource: the ships attacked and sunk
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/captain.org).  The interface only carries two
 * signals; whoever sinks ships (U15.2's naval combat, a mod) emits them.
 */

#include "librefall.h"

G_DEFINE_ENUM_TYPE(LfSeaVessel, lf_sea_vessel,
	G_DEFINE_ENUM_VALUE(LF_SEA_VESSEL_PIRATE, "pirate"),
	G_DEFINE_ENUM_VALUE(LF_SEA_VESSEL_MERCHANT, "merchant"),
	G_DEFINE_ENUM_VALUE(LF_SEA_VESSEL_NAVY, "navy"))

G_DEFINE_INTERFACE(LfSeaObjectiveSource, lf_sea_objective_source, G_TYPE_OBJECT)

enum {
	SIGNAL_SHIP_ATTACKED,
	SIGNAL_SHIP_SUNK,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static const gchar *
default_get_name(LfSeaObjectiveSource *self)
{
	return G_OBJECT_TYPE_NAME(self);
}

static void
lf_sea_objective_source_default_init(LfSeaObjectiveSourceInterface *iface)
{
	iface->get_name = default_get_name;

	/**
	 * LfSeaObjectiveSource::ship-attacked:
	 * @source: the source
	 * @vessel: whose ship (#LfSeaVessel)
	 * @region: the region whose flag she flies, -1 for none
	 * @world_x: Daggerfall world X
	 * @world_z: Daggerfall world Z
	 * @by_player: the player attacked her
	 *
	 * A ship was attacked (once per engagement).
	 */
	signals[SIGNAL_SHIP_ATTACKED] = g_signal_new("ship-attacked", G_TYPE_FROM_INTERFACE(iface),
	                                             G_SIGNAL_RUN_LAST,
	                                             G_STRUCT_OFFSET(LfSeaObjectiveSourceInterface, ship_attacked),
	                                             NULL, NULL, NULL, G_TYPE_NONE, 5, LF_TYPE_SEA_VESSEL, G_TYPE_INT,
	                                             G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_BOOLEAN);

	/**
	 * LfSeaObjectiveSource::ship-sunk:
	 * @source: the source
	 * @vessel: whose ship (#LfSeaVessel)
	 * @region: the region whose flag she flew, -1 for none
	 * @world_x: Daggerfall world X
	 * @world_z: Daggerfall world Z
	 * @by_player: the player sank her
	 *
	 * A ship went down.
	 */
	signals[SIGNAL_SHIP_SUNK] = g_signal_new("ship-sunk", G_TYPE_FROM_INTERFACE(iface), G_SIGNAL_RUN_LAST,
	                                         G_STRUCT_OFFSET(LfSeaObjectiveSourceInterface, ship_sunk), NULL,
	                                         NULL, NULL, G_TYPE_NONE, 5, LF_TYPE_SEA_VESSEL, G_TYPE_INT,
	                                         G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_BOOLEAN);
}

const gchar *
lf_sea_objective_source_get_name(LfSeaObjectiveSource *self)
{
	LfSeaObjectiveSourceInterface *iface;

	g_return_val_if_fail(LF_IS_SEA_OBJECTIVE_SOURCE(self), NULL);

	iface = LF_SEA_OBJECTIVE_SOURCE_GET_IFACE(self);
	return iface->get_name != NULL ? iface->get_name(self) : G_OBJECT_TYPE_NAME(self);
}

void
lf_sea_objective_source_emit_ship_attacked(
	LfSeaObjectiveSource *self,
	LfSeaVessel           vessel,
	gint                  region,
	gdouble               world_x,
	gdouble               world_z,
	gboolean              by_player
){
	g_return_if_fail(LF_IS_SEA_OBJECTIVE_SOURCE(self));

	g_signal_emit(self, signals[SIGNAL_SHIP_ATTACKED], 0, vessel, region, world_x, world_z, by_player);
}

void
lf_sea_objective_source_emit_ship_sunk(
	LfSeaObjectiveSource *self,
	LfSeaVessel           vessel,
	gint                  region,
	gdouble               world_x,
	gdouble               world_z,
	gboolean              by_player
){
	g_return_if_fail(LF_IS_SEA_OBJECTIVE_SOURCE(self));

	g_signal_emit(self, signals[SIGNAL_SHIP_SUNK], 0, vessel, region, world_x, world_z, by_player);
}

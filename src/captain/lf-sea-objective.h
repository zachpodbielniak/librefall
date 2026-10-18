/*
 * lf-sea-objective.h - the ships that are fought and sunk: the
 * interface naval combat feeds Captain's Sea through
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/captain.org, "Objective sources").  Naval
 * combat (U15.2) decides when a ship is attacked or sinks; Captain's
 * Sea only listens: a hunt contract counts the pirates sunk, a letter
 * of marque decides whether an attack was lawful.  Anything that sinks
 * ships implements #LfSeaObjectiveSource and is handed to
 * lf_captain_add_objective_source(); scripts and tests call
 * lf_captain_notify_ship_sunk() directly.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SEA_OBJECTIVE_H
#define LF_SEA_OBJECTIVE_H

#include <glib-object.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LfSeaVessel:
 * @LF_SEA_VESSEL_PIRATE: a pirate (no flag: fair game for anyone)
 * @LF_SEA_VESSEL_MERCHANT: a kingdom's merchantman
 * @LF_SEA_VESSEL_NAVY: a kingdom's warship
 *
 * Whose ship was attacked or sunk.  Nicks "pirate", "merchant", "navy".
 */
typedef enum {
	LF_SEA_VESSEL_PIRATE,
	LF_SEA_VESSEL_MERCHANT,
	LF_SEA_VESSEL_NAVY
} LfSeaVessel;

GType lf_sea_vessel_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SEA_VESSEL (lf_sea_vessel_get_type())

#define LF_TYPE_SEA_OBJECTIVE_SOURCE (lf_sea_objective_source_get_type())

G_DECLARE_INTERFACE(LfSeaObjectiveSource, lf_sea_objective_source, LF, SEA_OBJECTIVE_SOURCE, GObject)

/**
 * LfSeaObjectiveSourceInterface:
 * @parent_iface: the parent interface
 * @get_name: what the source is ("naval combat"), for the log; the
 *   default is the type's name
 * @ship_attacked: class closure of #LfSeaObjectiveSource::ship-attacked
 * @ship_sunk: class closure of #LfSeaObjectiveSource::ship-sunk
 *
 * Something that attacks and sinks ships at sea.  Implementers emit the
 * two signals (lf_sea_objective_source_emit_ship_attacked() and
 * lf_sea_objective_source_emit_ship_sunk()); listeners connect to them.
 */
struct _LfSeaObjectiveSourceInterface {
	GTypeInterface parent_iface;

	const gchar *(*get_name)(LfSeaObjectiveSource *self);

	void (*ship_attacked)(LfSeaObjectiveSource *self,
	                      LfSeaVessel           vessel,
	                      gint                  region,
	                      gdouble               world_x,
	                      gdouble               world_z,
	                      gboolean              by_player);
	void (*ship_sunk)(LfSeaObjectiveSource *self,
	                  LfSeaVessel           vessel,
	                  gint                  region,
	                  gdouble               world_x,
	                  gdouble               world_z,
	                  gboolean              by_player);

	/*< private >*/
	gpointer padding[8];
};

/**
 * lf_sea_objective_source_get_name:
 * @self: an #LfSeaObjectiveSource
 *
 * Returns: (transfer none): the source's name
 */
const gchar *
lf_sea_objective_source_get_name(LfSeaObjectiveSource *self);

/**
 * lf_sea_objective_source_emit_ship_attacked:
 * @self: an #LfSeaObjectiveSource
 * @vessel: whose ship
 * @region: the region (kingdom) whose flag she flies, -1 for none
 * @world_x: Daggerfall world X of the fight
 * @world_z: Daggerfall world Z
 * @by_player: the player (or the player's ship) attacked her
 *
 * Emits #LfSeaObjectiveSource::ship-attacked: once per engagement, when
 * the first blow lands.
 */
void
lf_sea_objective_source_emit_ship_attacked(
	LfSeaObjectiveSource *self,
	LfSeaVessel           vessel,
	gint                  region,
	gdouble               world_x,
	gdouble               world_z,
	gboolean              by_player
);

/**
 * lf_sea_objective_source_emit_ship_sunk:
 * @self: an #LfSeaObjectiveSource
 * @vessel: whose ship
 * @region: the region (kingdom) whose flag she flew, -1 for none
 * @world_x: Daggerfall world X where she went down
 * @world_z: Daggerfall world Z
 * @by_player: the player (or the player's ship) sank her
 *
 * Emits #LfSeaObjectiveSource::ship-sunk.
 */
void
lf_sea_objective_source_emit_ship_sunk(
	LfSeaObjectiveSource *self,
	LfSeaVessel           vessel,
	gint                  region,
	gdouble               world_x,
	gdouble               world_z,
	gboolean              by_player
);

G_END_DECLS

#endif /* LF_SEA_OBJECTIVE_H */

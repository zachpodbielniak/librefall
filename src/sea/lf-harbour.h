/*
 * lf-harbour.h - quays, berths, shipyards, crew halls and lighthouses
 * at the coastal towns
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.1 (docs/sea/harbours.org).  Our own.  A harbour is laid
 * out for a town whose map pixel is on the coast (or which Daggerfall
 * marks a port town): a quay from the shore nearest the town out to
 * water deep enough for the largest ship, its berths at the quay's head,
 * a shipyard and a crew hall at its foot and a lighthouse on the shore
 * beside it.  The town is read through the world-data layer, so a mod
 * that moves or replaces it (#LfWorldData) moves its harbour too.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_HARBOUR_H
#define LF_HARBOUR_H

#include <glib-object.h>
#include "lf-types.h"
#include "formats/lf-maps-file.h"
#include "sea/lf-seabed.h"
#include "sea/lf-ship.h"

G_BEGIN_DECLS

/**
 * LfHarbourPlace:
 * @LF_HARBOUR_PLACE_QUAY: the quay's foot on the shore (its post boards
 *   your berthed ship)
 * @LF_HARBOUR_PLACE_BERTH: a berth at the quay's head
 * @LF_HARBOUR_PLACE_SHIPYARD: the shipyard (buy, repair, upgrade, sell)
 * @LF_HARBOUR_PLACE_CREW_HALL: the crew hall (hire and dismiss hands)
 * @LF_HARBOUR_PLACE_LIGHTHOUSE: the lighthouse (lit at night)
 *
 * The places of a harbour.
 */
typedef enum {
	LF_HARBOUR_PLACE_QUAY,
	LF_HARBOUR_PLACE_BERTH,
	LF_HARBOUR_PLACE_SHIPYARD,
	LF_HARBOUR_PLACE_CREW_HALL,
	LF_HARBOUR_PLACE_LIGHTHOUSE
} LfHarbourPlace;

GType lf_harbour_place_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HARBOUR_PLACE (lf_harbour_place_get_type())

/**
 * LF_HARBOUR_PORT_REACH:
 *
 * Metres from a port town's middle within which its harbour's shore may
 * lie (Daggerfall marks towns ports that stand a few kilometres inland:
 * their port is on the nearest coast); other towns' shore lies within
 * 900 m.
 */
#define LF_HARBOUR_PORT_REACH (6000.0)

/**
 * LF_HARBOUR_MAX_BERTHS:
 *
 * The most berths a harbour has.
 */
#define LF_HARBOUR_MAX_BERTHS (8)

#define LF_TYPE_HARBOUR (lf_harbour_get_type())

/**
 * LfHarbour:
 * @id: the harbour's id: "map x,map y" of its town's pixel
 * @name: the town's name
 * @map_x: the town's map pixel X
 * @map_y: the town's map pixel Y
 * @region: the town's region index
 * @location: the town's location index
 * @location_type: the town's #LfLocationType
 * @port_town: Daggerfall marks the town a port
 * @quay: (array fixed-size=4): world X, Z of the quay's foot, then of its head
 * @heading: yaw (degrees, the camera convention) from the foot out to the head
 * @n_berths: berths at the head
 * @berths: (array fixed-size=24): world X, Z and the yaw a ship lies at, per berth
 * @shipyard: (array fixed-size=2): world X, Z of the shipyard's post
 * @crew_hall: (array fixed-size=2): world X, Z of the crew hall's post
 * @lighthouse: (array fixed-size=2): world X, Z of the lighthouse
 * @depth: metres of water at the shallowest berth
 *
 * One town's harbour (Daggerfall world coordinates).  Reference counted.
 */
typedef struct {
	gchar   *id;
	gchar   *name;
	gint     map_x;
	gint     map_y;
	guint    region;
	guint    location;
	gint     location_type;
	gboolean port_town;
	gdouble  quay[4];
	gdouble  heading;
	guint    n_berths;
	gdouble  berths[LF_HARBOUR_MAX_BERTHS * 3];
	gdouble  shipyard[2];
	gdouble  crew_hall[2];
	gdouble  lighthouse[2];
	gdouble  depth;
	/*< private >*/
	gint     ref_count;
} LfHarbour;

GType
lf_harbour_get_type(void) G_GNUC_CONST;

/**
 * lf_harbour_ref:
 * @self: a harbour
 *
 * Returns: (transfer full): @self
 */
LfHarbour *
lf_harbour_ref(LfHarbour *self);

/**
 * lf_harbour_unref:
 * @self: (transfer full): a harbour
 */
void
lf_harbour_unref(LfHarbour *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfHarbour, lf_harbour_unref)

/**
 * lf_harbour_lay_out:
 * @seabed: the seabed
 * @table: the ships table (the berth depth, the quay's reach, the berths)
 * @maps: MAPS.BSA
 * @world_data: (nullable): the world-data layer; a location it replaces
 *   is the one laid out
 * @map_x: a map pixel X
 * @map_y: a map pixel Y
 * @error: return location for a #GError
 *
 * The harbour of the town at the pixel.  From the town's middle, 32
 * bearings are walked out in three-metre steps; the bearing whose first
 * water reaches the table's berth depth soonest (within its quay reach
 * of the shore) carries the quay.  The berths lie at its head on both
 * sides, the shipyard and the crew hall on the land at its foot either
 * side, the lighthouse on the nearest point of the shore 40 to 200
 * metres along it.  A port town's shore may lie up to
 * %LF_HARBOUR_PORT_REACH from its middle (its port on the nearest coast).
 *
 * Returns: (transfer full) (nullable): the harbour, %NULL with
 *   %LF_ERROR_NOT_FOUND (no town there) or %LF_ERROR_NOT_ALLOWED (not a
 *   town, not on the coast, no deep water in reach)
 */
LfHarbour *
lf_harbour_lay_out(
	LfSeabed      *seabed,
	LfShipTable   *table,
	LfMapsFile    *maps,
	LfWorldData   *world_data,
	gint           map_x,
	gint           map_y,
	GError       **error
);

/**
 * lf_harbour_get_place:
 * @self: a harbour
 * @place: a place
 * @index: the berth's index (0 for the other places)
 * @world_x: (out) (optional): its world X
 * @world_z: (out) (optional): its world Z
 * @heading: (out) (optional): its yaw (a berth's ship, the quay's way)
 *
 * Returns: %FALSE for a berth past @n_berths
 */
gboolean
lf_harbour_get_place(
	const LfHarbour *self,
	LfHarbourPlace   place,
	guint            index,
	gdouble         *world_x,
	gdouble         *world_z,
	gdouble         *heading
);

/**
 * lf_harbour_find_place:
 * @self: a harbour
 * @world_x: a world X
 * @world_z: a world Z
 * @reach: metres
 * @out_place: (out) (optional): the nearest place in reach
 * @out_index: (out) (optional): its berth index
 *
 * Returns: %TRUE when a place lies within @reach
 */
gboolean
lf_harbour_find_place(
	const LfHarbour *self,
	gdouble          world_x,
	gdouble          world_z,
	gdouble          reach,
	LfHarbourPlace  *out_place,
	guint           *out_index
);

/**
 * lf_harbour_make_id:
 * @map_x: a map pixel X
 * @map_y: a map pixel Y
 *
 * Returns: (transfer full): the id of the harbour of that pixel
 */
gchar *
lf_harbour_make_id(
	gint map_x,
	gint map_y
);

G_END_DECLS

#endif /* LF_HARBOUR_H */

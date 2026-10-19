/*
 * lf-sea.h - the sea of a session: owned ships at the helm, the harbours,
 * the shipyards and crew halls, the lighthouses, deep water
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.1 (docs/sea/00_index.org).  #LfSea is the session's sea
 * (sea.* options, all off by default: a plain run keeps Daggerfall's
 * flat sea and its ship travel).  It owns the player's ships and their
 * crews (save section "sea", version 1), lays out a harbour at each
 * coastal town near the player (lf_harbour_lay_out()), takes the helm
 * (the player's movement keys steer the ship through the session's input
 * filter), docks at berths, sells, mends and upgrades ships and hires
 * hands at the harbours, lights the lighthouses at night, samples the
 * wind and, with sea.deep-water, lowers the sea's ground to the seabed
 * and lays the sea's surface into the player's water so swimming and
 * diving reach the floor.  Its presentation (procedural low-poly ships,
 * quays, posts and lighthouses) is lf_sea_draw().
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SEA_H
#define LF_SEA_H

#include <glib-object.h>
#include "lf-types.h"
#include "session/lf-session.h"
#include "assets/lf-assets.h"
#include "sea/lf-ship.h"
#include "sea/lf-seabed.h"
#include "sea/lf-harbour.h"

G_BEGIN_DECLS

/**
 * LF_SEA_SAVE_SECTION:
 *
 * The save section of the owned ships, their crews and the voyage.
 */
#define LF_SEA_SAVE_SECTION "sea"

/**
 * LF_SEA_REACH:
 *
 * Metres within which a harbour's post, a berth or a ship is reached
 * (activation, boarding, docking).
 */
#define LF_SEA_REACH (5.0)

/**
 * LF_SEA_DOCK_REACH:
 *
 * Metres from a free berth within which leaving the helm docks the ship.
 */
#define LF_SEA_DOCK_REACH (30.0)

/**
 * LF_SEA_QUAY_LOAD_ID:
 *
 * The load ids of the quays' collision objects (the gaps unit: a quay
 * is walked on): this base plus a counter.
 */
#define LF_SEA_QUAY_LOAD_ID (G_GUINT64_CONSTANT(0x9a40000000000000))

/**
 * LF_SEA_SURFACE_LEVEL:
 *
 * The classic level the sea's surface region carries in the player's
 * #LfWater (sea.deep-water): a renderer (M14's water shader) tells the
 * sea from a dungeon's water by it.
 */
#define LF_SEA_SURFACE_LEVEL (-24000)

/**
 * LfSeaService:
 * @LF_SEA_SERVICE_SHIPYARD: the shipyard: buy, repair, upgrade, sell
 * @LF_SEA_SERVICE_CREW_HALL: the crew hall: hire and dismiss hands
 *
 * The harbours' trades.
 */
typedef enum {
	LF_SEA_SERVICE_SHIPYARD,
	LF_SEA_SERVICE_CREW_HALL
} LfSeaService;

GType lf_sea_service_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SEA_SERVICE (lf_sea_service_get_type())

/**
 * LfSeaOfferAction:
 * @LF_SEA_OFFER_BUY: buy a new ship of @klass (berthed here)
 * @LF_SEA_OFFER_REPAIR: mend @ship's hull
 * @LF_SEA_OFFER_UPGRADE: the next level of @upgrade on @ship
 * @LF_SEA_OFFER_SELL: sell @ship
 * @LF_SEA_OFFER_HIRE: sign @count hands onto @ship
 * @LF_SEA_OFFER_DISMISS: pay @count hands of @ship off
 *
 * What a harbour offer does.
 */
typedef enum {
	LF_SEA_OFFER_BUY,
	LF_SEA_OFFER_REPAIR,
	LF_SEA_OFFER_UPGRADE,
	LF_SEA_OFFER_SELL,
	LF_SEA_OFFER_HIRE,
	LF_SEA_OFFER_DISMISS
} LfSeaOfferAction;

GType lf_sea_offer_action_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SEA_OFFER_ACTION (lf_sea_offer_action_get_type())

#define LF_TYPE_SEA_OFFER (lf_sea_offer_get_type())

/**
 * LfSeaOffer:
 * @action: what it does
 * @label: the line the window shows
 * @price: gold (negative: paid to the player)
 * @ship: the ship it acts on (0 for a purchase)
 * @klass: the type bought
 * @upgrade: the upgrade bought
 * @count: hands hired or dismissed
 * @available: it can be taken now (gold, room, levels)
 *
 * One line of a shipyard's or crew hall's offers.  Reference counted.
 */
typedef struct {
	LfSeaOfferAction action;
	gchar           *label;
	gint             price;
	guint            ship;
	LfShipClass      klass;
	LfShipUpgrade    upgrade;
	guint            count;
	gboolean         available;
	/*< private >*/
	gint             ref_count;
} LfSeaOffer;

GType
lf_sea_offer_get_type(void) G_GNUC_CONST;

/**
 * lf_sea_offer_ref:
 * @self: an offer
 *
 * Returns: (transfer full): @self
 */
LfSeaOffer *
lf_sea_offer_ref(LfSeaOffer *self);

/**
 * lf_sea_offer_unref:
 * @self: (transfer full): an offer
 */
void
lf_sea_offer_unref(LfSeaOffer *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSeaOffer, lf_sea_offer_unref)

#define LF_TYPE_SEA (lf_sea_get_type())

G_DECLARE_FINAL_TYPE(LfSea, lf_sea, LF, SEA, GObject)

/**
 * LfSea:
 *
 * The session's sea (see the file comment).  Signals: #LfSea::changed
 * (the ships, their crews or the helm changed) and
 * #LfSea::service-activated (the player activated a shipyard's or crew
 * hall's post: the windows open on it).
 */

/**
 * lf_sea_attach:
 * @session: a session
 *
 * Creates the session's sea once (the session calls it after the M10
 * subsystems): connects the hooks, registers the save section, the
 * input filter and, with sea.deep-water, the seabed on the terrain.
 *
 * Returns: (transfer none): the session's sea
 */
LfSea *
lf_sea_attach(LfSession *session);

/**
 * lf_sea_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's sea
 */
LfSea *
lf_sea_get_for_session(LfSession *session);

/**
 * lf_sea_is_enabled:
 * @self: the sea
 *
 * Returns: sea.enabled
 */
gboolean
lf_sea_is_enabled(LfSea *self);

/**
 * lf_sea_get_table:
 * @self: the sea
 *
 * Returns: (transfer none): the ships table it sails by
 */
LfShipTable *
lf_sea_get_table(LfSea *self);

/**
 * lf_sea_get_seabed:
 * @self: the sea
 *
 * Returns: (transfer none) (nullable): the seabed (%NULL without
 *   WOODS.WLD)
 */
LfSeabed *
lf_sea_get_seabed(LfSea *self);

/**
 * lf_sea_reset:
 * @self: the sea
 *
 * Forgets every ship and leaves the helm (a new game).
 */
void
lf_sea_reset(LfSea *self);

/* --- owned ships --- */

/**
 * lf_sea_get_ships:
 * @self: the sea
 *
 * Returns: (transfer container) (element-type LfShip): the owned ships,
 *   oldest first
 */
GPtrArray *
lf_sea_get_ships(LfSea *self);

/**
 * lf_sea_find_ship:
 * @self: the sea
 * @id: a ship's id
 *
 * Returns: (transfer none) (nullable): the ship
 */
LfShip *
lf_sea_find_ship(
	LfSea *self,
	guint  id
);

/**
 * lf_sea_own_ship:
 * @self: the sea
 * @ship: a ship (copied)
 * @error: return location for a #GError
 *
 * Takes @ship into the fleet with a new id.
 *
 * Returns: her id, 0 with %LF_ERROR_NOT_ALLOWED when sea.enabled is off
 */
guint
lf_sea_own_ship(
	LfSea         *self,
	const LfShip  *ship,
	GError       **error
);

/**
 * lf_sea_remove_ship:
 * @self: the sea
 * @id: a ship's id
 * @error: return location for a #GError
 *
 * Returns: %TRUE when removed; %LF_ERROR_NOT_FOUND, or
 *   %LF_ERROR_NOT_ALLOWED for the ship at the helm
 */
gboolean
lf_sea_remove_ship(
	LfSea   *self,
	guint    id,
	GError **error
);

/**
 * lf_sea_berth_ship:
 * @self: the sea
 * @id: a ship's id
 * @harbour: a harbour id
 * @berth: a berth index
 * @error: return location for a #GError
 *
 * Ties the ship up at the berth (she lies there, furled, stopped).
 *
 * Returns: %TRUE when berthed; %LF_ERROR_NOT_FOUND (ship, harbour or
 *   berth), %LF_ERROR_NOT_ALLOWED (taken, or the ship at the helm)
 */
gboolean
lf_sea_berth_ship(
	LfSea        *self,
	guint         id,
	const gchar  *harbour,
	guint         berth,
	GError      **error
);

/**
 * lf_sea_place_ship:
 * @self: the sea
 * @id: a ship's id
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 * @heading: her yaw
 * @error: return location for a #GError
 *
 * Puts the ship at anchor at the point (scripts, tests).
 *
 * Returns: %TRUE when placed; %LF_ERROR_NOT_FOUND,
 *   %LF_ERROR_NOT_ALLOWED where the water is too shallow for her
 */
gboolean
lf_sea_place_ship(
	LfSea    *self,
	guint     id,
	gdouble   world_x,
	gdouble   world_z,
	gdouble   heading,
	GError  **error
);

/* --- harbours --- */

/**
 * lf_sea_get_harbour:
 * @self: the sea
 * @map_x: a map pixel X
 * @map_y: a map pixel Y
 *
 * The harbour of the town at the pixel, laid out once and kept.
 *
 * Returns: (transfer none) (nullable): the harbour, %NULL where none is
 */
LfHarbour *
lf_sea_get_harbour(
	LfSea *self,
	gint   map_x,
	gint   map_y
);

/**
 * lf_sea_find_harbour:
 * @self: the sea
 * @id: a harbour id
 *
 * Returns: (transfer none) (nullable): the harbour (laid out when its id
 *   names a pixel)
 */
LfHarbour *
lf_sea_find_harbour(
	LfSea       *self,
	const gchar *id
);

/**
 * lf_sea_get_harbours_near:
 * @self: the sea
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 *
 * The harbours of the towns within 8 map pixels whose quay lies within
 * 1.6 map pixels (about 1.3 km) of the point (a port town's port may lie
 * kilometres from the town).
 *
 * Returns: (transfer container) (element-type LfHarbour): the harbours
 */
GPtrArray *
lf_sea_get_harbours_near(
	LfSea   *self,
	gdouble  world_x,
	gdouble  world_z
);

/**
 * lf_sea_get_quay:
 * @self: the sea
 * @harbour: a harbour
 *
 * The gaps unit: the quay's object in the exterior's collision world
 * while the harbour is near the player (sea.harbours, outside): its
 * plank deck and head as they are drawn, at the quay's foot and heading.
 *
 * Returns: (transfer none) (nullable): the quay's collision object
 */
LfSceneObject *
lf_sea_get_quay(
	LfSea     *self,
	LfHarbour *harbour
);

/**
 * lf_sea_find_place:
 * @self: the sea
 * @reach: metres from the player
 * @out_harbour: (out) (optional) (transfer none): the harbour
 * @out_place: (out) (optional): the nearest place in reach
 * @out_index: (out) (optional): its berth index
 *
 * Returns: %TRUE when the player (outside) stands within @reach of a
 *   harbour's place
 */
gboolean
lf_sea_find_place(
	LfSea           *self,
	gdouble          reach,
	LfHarbour      **out_harbour,
	LfHarbourPlace  *out_place,
	guint           *out_index
);

/**
 * lf_sea_berth_taken:
 * @self: the sea
 * @harbour: a harbour id
 * @berth: a berth index
 *
 * Returns: the id of the ship berthed there, 0 for a free berth
 */
guint
lf_sea_berth_taken(
	LfSea       *self,
	const gchar *harbour,
	guint        berth
);

/* --- the helm --- */

/**
 * lf_sea_board:
 * @self: the sea
 * @id: a ship's id, 0 for the first one in reach (berthed at the quay
 *   the player stands at, or lying within %LF_SEA_REACH of her hull)
 * @error: return location for a #GError
 *
 * Takes the ship's helm: she is under way (furled, unanchored), the
 * player stands at her helm and the movement keys steer her.
 *
 * Returns: %TRUE at the helm; %LF_ERROR_NOT_ALLOWED (sea off, inside,
 *   too far, wrecked), %LF_ERROR_NOT_FOUND (no ship)
 */
gboolean
lf_sea_board(
	LfSea   *self,
	guint    id,
	GError **error
);

/**
 * lf_sea_leave_helm:
 * @self: the sea
 * @error: return location for a #GError
 *
 * Leaves the helm: within %LF_SEA_DOCK_REACH of a free berth she docks
 * there and the player steps onto the quay's foot; near a shore she is
 * anchored and the player wades ashore; anywhere else she is anchored
 * and the player goes over her side into the water.
 *
 * Returns: %TRUE when left; %LF_ERROR_NOT_ALLOWED when not at a helm
 */
gboolean
lf_sea_leave_helm(
	LfSea   *self,
	GError **error
);

/**
 * lf_sea_get_helm_ship:
 * @self: the sea
 *
 * Returns: the id of the ship whose helm the player holds, 0 for none
 */
guint
lf_sea_get_helm_ship(LfSea *self);

/**
 * lf_sea_set_anchor:
 * @self: the sea
 * @down: drop (%TRUE) or weigh the anchor of the ship at the helm
 *
 * Returns: %FALSE when not at a helm
 */
gboolean
lf_sea_set_anchor(
	LfSea    *self,
	gboolean  down
);

/**
 * lf_sea_get_anchor:
 * @self: the sea
 *
 * Returns: the anchor of the ship at the helm is down
 */
gboolean
lf_sea_get_anchor(LfSea *self);

/**
 * lf_sea_set_sail:
 * @self: the sea
 * @sail: the canvas to set, 0 .. 1
 *
 * Sets the sail of the ship at the helm at once (a notch from the
 * actions, a script's trim).
 *
 * Returns: %FALSE when not at a helm or she has no sails
 */
gboolean
lf_sea_set_sail(
	LfSea   *self,
	gdouble  sail
);

/**
 * lf_sea_get_deck_position:
 * @self: the sea
 * @id: a ship's id
 * @out_feet: (out caller-allocates) (array fixed-size=3): engine
 *   position of her helm's deck
 *
 * Returns: %TRUE when she is in the loaded world
 */
gboolean
lf_sea_get_deck_position(
	LfSea   *self,
	guint    id,
	gfloat  *out_feet
);

/* --- wind and water --- */

/**
 * lf_sea_get_wind:
 * @self: the sea
 * @out: (out caller-allocates): the wind now
 *
 * The override when one is set, else lf_wind_sample() of the session's
 * seed, the clock and the weather.
 */
void
lf_sea_get_wind(
	LfSea  *self,
	LfWind *out
);

/**
 * lf_sea_set_wind_override:
 * @self: the sea
 * @wind: (nullable): a fixed wind, %NULL for the sampled one
 */
void
lf_sea_set_wind_override(
	LfSea        *self,
	const LfWind *wind
);

/**
 * lf_sea_get_sea_level:
 * @self: the sea
 * @out_y: (out): engine Y of the sea's surface
 *
 * Returns: %FALSE outside or without a streamed overworld
 */
gboolean
lf_sea_get_sea_level(
	LfSea  *self,
	gfloat *out_y
);

/**
 * lf_sea_get_depth:
 * @self: the sea
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 *
 * Returns: metres of water there (0 on land, or without a seabed)
 */
gdouble
lf_sea_get_depth(
	LfSea   *self,
	gdouble  world_x,
	gdouble  world_z
);

/**
 * LfSeaOpenWaterFunc:
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 * @out_depth: (out): metres of water there; negative on dry land, its
 *   height above the sea
 * @user_data: the data given to lf_sea_set_open_water_func()
 *
 * Water the seabed does not know (U15.3: the Eltheric Ocean past the
 * map's edge and its islands).
 *
 * Returns: %TRUE when the function decides the point, %FALSE to leave
 *   it to the seabed
 */
typedef gboolean (*LfSeaOpenWaterFunc)(
	gdouble   world_x,
	gdouble   world_z,
	gdouble  *out_depth,
	gpointer  user_data
);

/**
 * lf_sea_set_open_water_func:
 * @self: the sea
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): the
 *   function, %NULL for none
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data when replaced
 *
 * M15 (U15.3): the depth, the ground and the regions ask @func first
 * (lf_sea_get_depth(), the ships' grounding, wading ashore), so water
 * past the map's edge floats a ship and an island's beach is land.
 */
void
lf_sea_set_open_water_func(
	LfSea              *self,
	LfSeaOpenWaterFunc  func,
	gpointer            user_data,
	GDestroyNotify      destroy
);

/**
 * lf_sea_get_player_region:
 * @self: the sea
 *
 * The deep-water region API at the player (M13's deep-sea fishing).
 *
 * Returns: the sea region where the player is (land inside)
 */
LfSeaRegion
lf_sea_get_player_region(LfSea *self);

/**
 * lf_sea_get_player_world:
 * @self: the sea
 * @world_x: (out) (optional): the player's Daggerfall world X
 * @world_z: (out) (optional): the player's Daggerfall world Z
 *
 * Returns: %FALSE inside
 */
gboolean
lf_sea_get_player_world(
	LfSea   *self,
	gdouble *world_x,
	gdouble *world_z
);

/* --- lighthouses --- */

/**
 * lf_sea_lighthouses_lit:
 * @self: the sea
 *
 * Returns: the lighthouses burn (night, from the city lights' hour)
 */
gboolean
lf_sea_lighthouses_lit(LfSea *self);

/**
 * lf_sea_get_nearest_lighthouse:
 * @self: the sea
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 * @out_bearing: (out) (optional): yaw from the point to the light
 * @out_distance: (out) (optional): metres
 *
 * Navigation by the lights: the nearest lighthouse of the harbours
 * around the point.
 *
 * Returns: (transfer none) (nullable): its harbour
 */
LfHarbour *
lf_sea_get_nearest_lighthouse(
	LfSea   *self,
	gdouble  world_x,
	gdouble  world_z,
	gdouble *out_bearing,
	gdouble *out_distance
);

/* --- the harbours' trades --- */

/**
 * lf_sea_get_offers:
 * @self: the sea
 * @harbour: (nullable): a harbour id, %NULL for the one the player
 *   stands at
 * @service: the trade
 *
 * The shipyard: every type to buy, and for each owned ship berthed
 * there a repair (when damaged), its upgrades and a sale.  The crew
 * hall: for each owned ship berthed there, hire one, hire five (to her
 * crew maximum) and dismiss one.
 *
 * Returns: (transfer container) (element-type LfSeaOffer): the offers,
 *   empty away from a harbour
 */
GPtrArray *
lf_sea_get_offers(
	LfSea        *self,
	const gchar  *harbour,
	LfSeaService  service
);

/**
 * lf_sea_take_offer:
 * @self: the sea
 * @harbour: (nullable): a harbour id, %NULL for the one the player
 *   stands at
 * @service: the trade
 * @index: the offer's index in lf_sea_get_offers()
 * @error: return location for a #GError
 *
 * Returns: %TRUE when done; %LF_ERROR_NOT_FOUND (no such offer),
 *   %LF_ERROR_NOT_ALLOWED (gold, no free berth, crew limits)
 */
gboolean
lf_sea_take_offer(
	LfSea         *self,
	const gchar   *harbour,
	LfSeaService   service,
	guint          index,
	GError       **error
);

/* --- saves --- */

/**
 * lf_sea_save_state:
 * @self: the sea
 *
 * Returns: (transfer floating): the section's `a{sv}`: "ships" (each
 *   lf_ship_save_state()), "next-id", "helm" (the ship at the helm, 0
 *   for none) and "anchor"
 */
GVariant *
lf_sea_save_state(LfSea *self);

/**
 * lf_sea_restore_state:
 * @self: the sea
 * @state: an `a{sv}` from lf_sea_save_state()
 * @error: return location for a #GError
 *
 * Validates everything before replacing the fleet.
 *
 * Returns: %TRUE when restored; %LF_ERROR_INVALID_DATA leaves the fleet
 *   unchanged
 */
gboolean
lf_sea_restore_state(
	LfSea     *self,
	GVariant  *state,
	GError   **error
);

/* --- presentation --- */

/**
 * lf_sea_draw:
 * @self: the sea
 * @assets: the session's assets
 * @eye: (array fixed-size=3): the camera's engine position
 * @time: seconds of game time (the swell)
 *
 * Draws the owned ships near the player and the harbours around them
 * (quays, berths, posts, lighthouses and their lights at night) with
 * procedural low-poly shapes.  Outside only, with sea.enabled.
 */
void
lf_sea_draw(
	LfSea        *self,
	LfAssets     *assets,
	const gfloat *eye,
	gdouble       time
);

/**
 * lf_sea_release_gpu:
 * @self: the sea
 *
 * Frees what lf_sea_draw() keeps on the GPU.
 */
void
lf_sea_release_gpu(LfSea *self);

/**
 * lf_sea_describe_helm:
 * @self: the sea
 *
 * Returns: (transfer full) (nullable): the helm's line for the HUD
 *   ("Cog Wanderer  4.2 kn  sail 75%  wind SW 6 m/s  hull 240/260"),
 *   %NULL when not at a helm
 */
gchar *
lf_sea_describe_helm(LfSea *self);

G_END_DECLS

#endif /* LF_SEA_H */

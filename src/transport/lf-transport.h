/*
 * lf-transport.h - riding a horse or cart, the wagon and the owned ship
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Ports Daggerfall Unity's TransportManager
 * (transport modes, HasHorse, HasCart, ToggleMount, the ship's boarding
 * and return), PlayerSpeedChanger's riding speeds, PlayerEntity's
 * WagonItems with ItemHelper.WagonKgLimit and the inventory window's
 * wagon rules (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop, https://github.com/Interkarma/daggerfall-unity).  See
 * docs/travel/transport.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TRANSPORT_H
#define LF_TRANSPORT_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LfTransportMode:
 * @LF_TRANSPORT_MODE_FOOT: walking
 * @LF_TRANSPORT_MODE_HORSE: riding the horse
 * @LF_TRANSPORT_MODE_CART: riding the horse and cart
 * @LF_TRANSPORT_MODE_SHIP: boarding or leaving the owned ship (never a
 *   lasting mode: the trip ends on foot, as Daggerfall Unity's
 *   TransportModes.Ship)
 *
 * Daggerfall Unity's TransportModes.  The nicks ("foot", "horse",
 * "cart", "ship") are the names scripts and saves use.
 */
typedef enum {
	LF_TRANSPORT_MODE_FOOT,
	LF_TRANSPORT_MODE_HORSE,
	LF_TRANSPORT_MODE_CART,
	LF_TRANSPORT_MODE_SHIP
} LfTransportMode;

GType lf_transport_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TRANSPORT_MODE (lf_transport_mode_get_type())

/**
 * LF_TRANSPORT_SAVE_SECTION:
 *
 * The save section of the transport state ("mode", "wagon", "ship").
 */
#define LF_TRANSPORT_SAVE_SECTION "transport"

/**
 * LF_TRANSPORT_HORSE_RIDE_BASE:
 *
 * PlayerSpeedChanger.dfRideBase (dfWalkBase 150 + 225): the riding speed
 * base of the horse.
 */
#define LF_TRANSPORT_HORSE_RIDE_BASE (375.0f)

/**
 * LF_TRANSPORT_CART_RIDE_BASE:
 *
 * PlayerSpeedChanger.dfCartBase (dfWalkBase 150 + 100): the riding speed
 * base of the horse and cart.
 */
#define LF_TRANSPORT_CART_RIDE_BASE (250.0f)

/**
 * LF_TRANSPORT_WAGON_KG_LIMIT:
 *
 * ItemHelper.WagonKgLimit: what the wagon carries, in kilograms.
 */
#define LF_TRANSPORT_WAGON_KG_LIMIT (750.0)

/**
 * LF_TRANSPORT_FRAME_SECONDS:
 *
 * TransportManager.animFrameTime: one riding animation frame (four
 * frames loop while the rider moves).
 */
#define LF_TRANSPORT_FRAME_SECONDS (0.125)

/**
 * LF_TRANSPORT_FRAME_COUNT:
 *
 * Frames of the riding animation (MRED00I0.CFA, MRED01I0.CFA).
 */
#define LF_TRANSPORT_FRAME_COUNT (4)

/**
 * LF_TRANSPORT_WAGON_EXIT_DISTANCE:
 *
 * DaggerfallInventoryWindow's proximityWagonAccessDistance: inside a
 * dungeon the wagon is reached within this distance (engine units) of
 * the dungeon's exit.
 */
#define LF_TRANSPORT_WAGON_EXIT_DISTANCE (5.0f)

/**
 * LF_TRANSPORT_WAGON_LOAD_ID:
 *
 * The load id of the wagon's #LfContainer (never one of the world's).
 */
#define LF_TRANSPORT_WAGON_LOAD_ID (G_GUINT64_CONSTANT(0xffffffffff000001))

/**
 * lf_transport_ship_coords:
 * @ship: the ship owned (0 the small ship, 1 the large one)
 * @out_x: (out): map pixel column
 * @out_y: (out): map pixel row
 *
 * DaggerfallBankManager.shipCoords: where each ship lies.
 *
 * Returns: %FALSE for no ship
 */
gboolean
lf_transport_ship_coords(
	gint  ship,
	gint *out_x,
	gint *out_y
);

#define LF_TYPE_TRANSPORT (lf_transport_get_type())

G_DECLARE_FINAL_TYPE(LfTransport, lf_transport, LF, TRANSPORT, GObject)

/**
 * LfTransport:
 *
 * How the player travels in the world, one per #LfSession
 * (lf_transport_attach()):
 *
 * - the mode: on foot, on the horse (an item of the transportation
 *   group, index 1) or on the cart (index 0); riding sets the player
 *   motor's ride base (lf_player_motor_set_ride_base()), which also
 *   makes the head bob a horse's; entering a building or a dungeon, or
 *   losing the horse or cart, puts the player back on foot;
 * - the riding animation frame (lf_transport_get_frame()) for the
 *   presentation's riding view, advanced while the rider moves;
 * - the wagon: a cart owner's second inventory (an #LfContainer that is
 *   not part of the world), limited to %LF_TRANSPORT_WAGON_KG_LIMIT and
 *   refusing horses and carts; reachable outside, and inside a dungeon
 *   near its exit or after the exit's wagon prompt
 *   (lf_transport_allow_dungeon_wagon());
 * - the owned ship: %LF_TRANSPORT_MODE_SHIP boards it (the player's map
 *   pixel and feet are kept, the world jumps to the ship's pixel) or,
 *   on board, returns to the kept place.
 *
 * Headless and deterministic.  New game: on foot, an empty wagon, no
 * boarding point.  Saved as section %LF_TRANSPORT_SAVE_SECTION; a save
 * without the section restores the new-game state.
 *
 * Signals: #LfTransport::mode-changed (new mode, previous mode).
 */

/**
 * LfTransport::mode-changed:
 * @transport: the #LfTransport
 * @mode: the new #LfTransportMode
 * @previous: the previous #LfTransportMode
 *
 * The mode changed (after a ship trip the new mode is foot).
 */

/**
 * lf_transport_attach:
 * @session: an #LfSession
 *
 * Creates the session's transport once (later calls return it),
 * registers its save section and its hooks (interior and dungeon entry,
 * inventory changes, the new game, the load, the tick).  The session
 * calls it while it creates its M7 subsystems.
 *
 * Returns: (transfer none): the session's transport
 */
LfTransport *
lf_transport_attach(LfSession *session);

/**
 * lf_transport_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the transport of @session, %NULL
 *   before lf_transport_attach()
 */
LfTransport *
lf_transport_get_for_session(LfSession *session);

/**
 * lf_transport_get_mode:
 * @self: an #LfTransport
 *
 * Returns: the current mode (never %LF_TRANSPORT_MODE_SHIP)
 */
LfTransportMode
lf_transport_get_mode(LfTransport *self);

/**
 * lf_transport_is_riding:
 * @self: an #LfTransport
 *
 * Returns: %TRUE on the horse or the cart
 */
gboolean
lf_transport_is_riding(LfTransport *self);

/**
 * lf_transport_set_mode:
 * @self: an #LfTransport
 * @mode: the wanted mode
 * @error: return location for a #GError
 *
 * DaggerfallUI's transport rules and TransportManager.UpdateMode: foot
 * always works; the horse and the cart need their item and the
 * exterior; the ship needs one owned and boards it, or returns from it
 * when the player is aboard.
 *
 * Returns: %TRUE when the mode changed or was already @mode;
 *   %LF_ERROR_NOT_ALLOWED inside, without the horse, the cart or a
 *   ship; a failed ship jump passes the world's error on
 */
gboolean
lf_transport_set_mode(
	LfTransport      *self,
	LfTransportMode   mode,
	GError          **error
);

/**
 * lf_transport_toggle_mount:
 * @self: an #LfTransport
 *
 * TransportManager.ToggleMount: a rider walks; a walker mounts the
 * horse, else the cart.
 *
 * Returns: the new mode
 */
LfTransportMode
lf_transport_toggle_mount(LfTransport *self);

/**
 * lf_transport_has_horse:
 * @self: an #LfTransport
 *
 * Returns: %TRUE when the player carries a horse
 */
gboolean
lf_transport_has_horse(LfTransport *self);

/**
 * lf_transport_has_cart:
 * @self: an #LfTransport
 *
 * Returns: %TRUE when the player carries a cart
 */
gboolean
lf_transport_has_cart(LfTransport *self);

/**
 * lf_transport_has_ship:
 * @self: an #LfTransport
 *
 * Returns: %TRUE when the player owns a ship (the bank's record)
 */
gboolean
lf_transport_has_ship(LfTransport *self);

/**
 * lf_transport_is_on_ship:
 * @self: an #LfTransport
 *
 * TransportManager.IsOnShip: boarded and still at the ship's pixel.
 *
 * Returns: %TRUE aboard the owned ship
 */
gboolean
lf_transport_is_on_ship(LfTransport *self);

/**
 * lf_transport_get_frame:
 * @self: an #LfTransport
 *
 * Returns: the riding animation frame, 0 .. %LF_TRANSPORT_FRAME_COUNT - 1
 *   (0 while standing or on foot)
 */
gint
lf_transport_get_frame(LfTransport *self);

/**
 * lf_transport_update:
 * @self: an #LfTransport
 * @delta: seconds
 *
 * TransportManager.Update: advances the riding animation while the
 * rider moves on the ground, resets it otherwise.  Called from the
 * session's post-update hook; tests may call it directly.
 */
void
lf_transport_update(
	LfTransport *self,
	gdouble      delta
);

/**
 * lf_transport_get_wagon:
 * @self: an #LfTransport
 *
 * Returns: (transfer none): the wagon (a container of kind
 *   %LF_CONTAINER_KIND_HOUSE_CONTAINER named "Wagon", load id
 *   %LF_TRANSPORT_WAGON_LOAD_ID; it exists even without a cart)
 */
LfContainer *
lf_transport_get_wagon(LfTransport *self);

/**
 * lf_transport_is_wagon:
 * @container: (nullable): a container
 *
 * Returns: %TRUE when @container is some session's wagon
 */
gboolean
lf_transport_is_wagon(LfContainer *container);

/**
 * lf_transport_can_access_wagon:
 * @self: an #LfTransport
 * @error: return location for a #GError
 *
 * WagonButton_OnMouseClick and CheckWagonAccess: the player has a cart,
 * and is outside, or in a dungeon within
 * %LF_TRANSPORT_WAGON_EXIT_DISTANCE of an exit door or allowed by the
 * exit's wagon prompt.  Inside a building the wagon is out of reach.
 *
 * Returns: %TRUE when the wagon may be opened; else
 *   %LF_ERROR_NOT_ALLOWED ("You have no wagon.", "The exit is too far
 *   away.")
 */
gboolean
lf_transport_can_access_wagon(
	LfTransport  *self,
	GError      **error
);

/**
 * lf_transport_allow_dungeon_wagon:
 * @self: an #LfTransport
 * @allowed: whether the wagon may be opened in this dungeon
 *
 * The dungeon exit's wagon prompt (`ui.dungeon-exit-wagon-prompt`)
 * allows the wagon for the rest of the dungeon visit; leaving the
 * dungeon forgets it.
 */
void
lf_transport_allow_dungeon_wagon(
	LfTransport *self,
	gboolean     allowed
);

/**
 * lf_transport_wagon_can_hold:
 * @self: an #LfTransport
 * @item: an item to put into the wagon
 * @error: return location for a #GError
 *
 * TransferItem's rules for the wagon: no horse or cart, and the load
 * stays within lf_transport_get_wagon_kg_limit() (%LF_TRANSPORT_WAGON_KG_LIMIT
 * unless the steeds set another).
 *
 * Returns: %TRUE when @item fits; else %LF_ERROR_NOT_ALLOWED
 */
gboolean
lf_transport_wagon_can_hold(
	LfTransport  *self,
	LfItem       *item,
	GError      **error
);

/**
 * lf_transport_put_in_wagon:
 * @self: an #LfTransport
 * @item: an item of the player's inventory
 * @error: return location for a #GError
 *
 * Moves @item into the wagon (lf_transport_wagon_can_hold() and
 * lf_transport_can_access_wagon() first) and emits
 * %LF_HOOK_INVENTORY_CHANGED with reason "drop".
 *
 * Returns: %TRUE when moved
 */
gboolean
lf_transport_put_in_wagon(
	LfTransport  *self,
	LfItem       *item,
	GError      **error
);

/**
 * lf_transport_take_from_wagon:
 * @self: an #LfTransport
 * @item: an item of the wagon
 * @error: return location for a #GError
 *
 * Moves @item into the player's inventory (gold into the purse) and
 * emits %LF_HOOK_INVENTORY_CHANGED with reason "take".
 *
 * Returns: %TRUE when moved; %LF_ERROR_NOT_FOUND when @item is not in
 *   the wagon, %LF_ERROR_NOT_ALLOWED out of reach
 */
gboolean
lf_transport_take_from_wagon(
	LfTransport  *self,
	LfItem       *item,
	GError      **error
);

/**
 * lf_transport_reset:
 * @self: an #LfTransport
 *
 * The new-game state: on foot, an empty wagon, not aboard.
 */
void
lf_transport_reset(LfTransport *self);

/**
 * lf_transport_save_state:
 * @self: an #LfTransport
 *
 * Returns: (transfer full): `a{sv}`: "version" (`u`, 1), "mode" (`s`,
 *   the nick), "wagon" (lf_item_collection_save_state()), "aboard"
 *   (`b`), "board-x", "board-y" (`i`, the map pixel left), "board-feet"
 *   (`(ddd)`)
 */
GVariant *
lf_transport_save_state(LfTransport *self);

/**
 * lf_transport_restore_state:
 * @self: an #LfTransport
 * @state: a state from lf_transport_save_state()
 * @error: return location for a #GError
 *
 * Validates everything first; on error nothing changes.  A riding mode
 * whose item is gone restores on foot.
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA
 */
gboolean
lf_transport_restore_state(
	LfTransport  *self,
	GVariant     *state,
	GError      **error
);

/* --- M10 (U10.3): the steeds' rules ---------------------------------- */

/**
 * LF_TRANSPORT_SPEED_UNIT_RATIO:
 *
 * PlayerSpeedChanger's classic-to-engine speed divisor: a riding speed
 * is (Speed attribute + ride base) / this, in units per second.
 */
#define LF_TRANSPORT_SPEED_UNIT_RATIO (39.5f)

/**
 * LfTransportCheckFunc:
 * @transport: the #LfTransport
 * @what: "horse" or "cart" (mounting) or "wagon" (opening the wagon)
 * @error: return location for the refusal's message
 * @user_data: the data given to lf_transport_set_check_func()
 *
 * Consulted before the classic rules: %LF_HOOK_DECISION_DENY refuses
 * (with @error set, else "Your WHAT is not here."); for "wagon",
 * %LF_HOOK_DECISION_ALLOW grants access where the classic rules would
 * refuse it (a wagon standing beside the player, the caravan's inside);
 * %LF_HOOK_DECISION_NO_OPINION keeps the classic rules.  Mounting still
 * needs the horse or cart item.
 *
 * Returns: the decision
 */
typedef LfHookDecision (*LfTransportCheckFunc) (LfTransport  *transport,
                                                const gchar  *what,
                                                GError      **error,
                                                gpointer      user_data);

/**
 * lf_transport_get_ride_base:
 * @self: an #LfTransport
 * @mode: a mode
 *
 * The riding speed base the motor gets for @mode:
 * %LF_TRANSPORT_HORSE_RIDE_BASE or %LF_TRANSPORT_CART_RIDE_BASE times
 * the mode's scale (lf_transport_set_ride_scale()).
 *
 * Returns: the base, 0 on foot or ship
 */
gfloat
lf_transport_get_ride_base(
	LfTransport     *self,
	LfTransportMode  mode
);

/**
 * lf_transport_get_ride_speed:
 * @self: an #LfTransport
 * @mode: a mode
 *
 * The walking pace of @mode for the player's Speed attribute, in units
 * per second (the run key adds the motor's run bonus on top).  Real-time
 * travel and the autopilot use it to know how fast the player rides a
 * horse or cart, steeds' care included.
 *
 * Returns: units per second; on foot (or ship) the walking speed
 */
gfloat
lf_transport_get_ride_speed(
	LfTransport     *self,
	LfTransportMode  mode
);

/**
 * lf_transport_set_ride_scale:
 * @self: an #LfTransport
 * @mode: %LF_TRANSPORT_MODE_HORSE or %LF_TRANSPORT_MODE_CART
 * @scale: the factor, clamped to 0.05 .. 4 (a bad value is 1)
 *
 * Scales the riding speed base of @mode (the steeds' care and wagon,
 * M10 U10.3); a rider of @mode feels it at once.  Not saved: the owner
 * sets it again after a load.  New transport: 1.
 */
void
lf_transport_set_ride_scale(
	LfTransport     *self,
	LfTransportMode  mode,
	gfloat           scale
);

/**
 * lf_transport_get_ride_scale:
 * @self: an #LfTransport
 * @mode: a mode
 *
 * Returns: the scale of @mode (1 on foot or ship)
 */
gfloat
lf_transport_get_ride_scale(
	LfTransport     *self,
	LfTransportMode  mode
);

/**
 * lf_transport_set_wagon_kg_limit:
 * @self: an #LfTransport
 * @kg: what the wagon carries (a bad value is
 *   %LF_TRANSPORT_WAGON_KG_LIMIT)
 *
 * The wagon's weight limit (the steeds' wagon sizes).  Items already in
 * the wagon stay when the limit falls; only new ones are refused.  Not
 * saved.
 */
void
lf_transport_set_wagon_kg_limit(
	LfTransport *self,
	gdouble      kg
);

/**
 * lf_transport_get_wagon_kg_limit:
 * @self: an #LfTransport
 *
 * Returns: the wagon's weight limit in kilograms
 */
gdouble
lf_transport_get_wagon_kg_limit(LfTransport *self);

/**
 * lf_transport_set_check_func:
 * @self: an #LfTransport
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): the check,
 *   %NULL for none
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data when replaced or disposed
 *
 * Installs the check consulted before mounting and opening the wagon
 * (#LfTransportCheckFunc).  One check at a time; the steeds install it.
 */
void
lf_transport_set_check_func(
	LfTransport          *self,
	LfTransportCheckFunc  func,
	gpointer              user_data,
	GDestroyNotify        destroy
);

G_END_DECLS

#endif /* LF_TRANSPORT_H */

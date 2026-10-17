/*
 * lf-transport.c - riding a horse or cart, the wagon and the owned ship
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity):
 * Game/TransportManager.cs (modes, HasHorse / HasCart, ToggleMount,
 * HandleTransition, the animation frame timer, UpdateMode's ship jump),
 * Game/Player/PlayerSpeedChanger.cs (dfRideBase, dfCartBase),
 * Game/UserInterfaceWindows/DaggerfallInventoryWindow.cs (the wagon:
 * WagonButton_OnMouseClick, CheckWagonAccess,
 * DungeonWagonAccessProximityCheck, TransferItem's blockTransport and
 * the weight limit), Game/Items/ItemHelper.cs (WagonKgLimit) and
 * Game/DaggerfallBankManager.cs (shipCoords).
 *
 * The transport is attached to its session as object data and works
 * through the session's hooks only:
 *
 *   interior-enter, dungeon-enter  back on foot (HandleTransition);
 *   dungeon-exit                    the prompt's wagon permission ends;
 *   inventory-changed               a rider whose horse or cart left the
 *                                   inventory walks;
 *   new-game                        lf_transport_reset();
 *   load                            reset unless the save restored the
 *                                   section;
 *   post-update                     lf_transport_update().
 *
 * Differences from Daggerfall Unity: returning from the ship arrives at
 * a start marker of the pixel the player boarded from (DFU restores the
 * exact feet, which the floating origin does not keep stable); the
 * riding sounds are the presentation's (see docs/travel/transport.org).
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"
#include "items/lf-items-private.h"

#include <math.h>
#include <string.h>

#define TRANSPORT_DATA_KEY "lf-transport"
#define TRANSPORT_HOOK_OWNER "transport"
#define TRANSPORT_STATE_VERSION (1)

/* ItemGroups.Transportation indices (DFU Transportation enum) */
#define TRANSPORT_INDEX_CART  (0)
#define TRANSPORT_INDEX_HORSE (1)

/* the two ships' map pixels (DaggerfallBankManager.shipCoords) */
static const gint ship_pixels[2][2] = { { 2, 2 }, { 5, 5 } };

enum {
	SIGNAL_MODE_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfTransport {
	GObject          parent_instance;

	LfSession       *session;           /* weak pointer: the session owns us */
	LfHookBus       *hooks;             /* owned, for the disconnects */
	GArray          *hook_ids;          /* guint */

	LfTransportMode  mode;
	LfContainer     *wagon;             /* owned */
	gboolean         dungeon_wagon;     /* the exit's prompt allowed it */

	/* the ship (TransportManager.boardShipPosition) */
	gboolean         aboard;
	gint             board_x;
	gint             board_y;
	gfloat           board_feet[3];

	/* the riding animation */
	gint             frame;
	gdouble          frame_time;

	/* the save section was restored during the running load */
	gboolean         restored;

	/* M10 (U10.3): the steeds' rules, set at run time and never saved:
	 * riding speed scales (horse, cart), the wagon's weight limit, the
	 * check consulted before mounting and opening the wagon */
	gfloat               ride_scale[2];
	gdouble              wagon_limit;
	LfTransportCheckFunc check_func;
	gpointer             check_data;
	GDestroyNotify       check_destroy;
};

G_DEFINE_FINAL_TYPE(LfTransport, lf_transport, G_TYPE_OBJECT)

G_DEFINE_ENUM_TYPE(LfTransportMode, lf_transport_mode,
	G_DEFINE_ENUM_VALUE(LF_TRANSPORT_MODE_FOOT, "foot"),
	G_DEFINE_ENUM_VALUE(LF_TRANSPORT_MODE_HORSE, "horse"),
	G_DEFINE_ENUM_VALUE(LF_TRANSPORT_MODE_CART, "cart"),
	G_DEFINE_ENUM_VALUE(LF_TRANSPORT_MODE_SHIP, "ship"))

gboolean
lf_transport_ship_coords(
	gint  ship,
	gint *out_x,
	gint *out_y
){
	if (ship < 0 || ship > 1)
		return FALSE;
	if (out_x != NULL)
		*out_x = ship_pixels[ship][0];
	if (out_y != NULL)
		*out_y = ship_pixels[ship][1];
	return TRUE;
}

/* --- GObject --- */

static void
lf_transport_dispose(GObject *object)
{
	LfTransport *self;
	guint i;

	self = LF_TRANSPORT(object);
	if (self->hooks != NULL) {
		for (i = 0; i < self->hook_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->hook_ids, guint, i));
		g_array_set_size(self->hook_ids, 0);
	}
	g_clear_object(&self->hooks);
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = NULL;
	lf_transport_set_check_func(self, NULL, NULL, NULL);
	G_OBJECT_CLASS(lf_transport_parent_class)->dispose(object);
}

static void
lf_transport_finalize(GObject *object)
{
	LfTransport *self;

	self = LF_TRANSPORT(object);
	g_clear_object(&self->wagon);
	g_array_unref(self->hook_ids);
	G_OBJECT_CLASS(lf_transport_parent_class)->finalize(object);
}

static void
lf_transport_class_init(LfTransportClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_transport_dispose;
	object_class->finalize = lf_transport_finalize;

	signals[SIGNAL_MODE_CHANGED] = g_signal_new("mode-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2,
		LF_TYPE_TRANSPORT_MODE, LF_TYPE_TRANSPORT_MODE);
}

static void
lf_transport_init(LfTransport *self)
{
	gfloat origin[3];

	origin[0] = 0.0f;
	origin[1] = 0.0f;
	origin[2] = 0.0f;
	self->hook_ids = g_array_new(FALSE, FALSE, sizeof(guint));
	self->mode = LF_TRANSPORT_MODE_FOOT;
	self->ride_scale[0] = 1.0f;
	self->ride_scale[1] = 1.0f;
	self->wagon_limit = LF_TRANSPORT_WAGON_KG_LIMIT;
	self->wagon = lf_container_new(LF_CONTAINER_KIND_HOUSE_CONTAINER, LF_TRANSPORT_WAGON_LOAD_ID,
	                               origin);
	lf_container_set_name(self->wagon, "Wagon");
	g_object_set_data(G_OBJECT(self->wagon), TRANSPORT_DATA_KEY, GINT_TO_POINTER(1));
}

/* --- helpers --- */

/* the player's items, or NULL */
static LfItemCollection *
player_items(LfTransport *self)
{
	LfPlayer *player;

	if (self->session == NULL)
		return NULL;
	player = lf_session_get_player(self->session);
	return player != NULL ? lf_entity_get_items(LF_ENTITY(player)) : NULL;
}

/* ItemCollection.Contains(ItemGroups.Transportation, index) */
static gboolean
carries_transport(
	LfTransport *self,
	gint         index
){
	LfItemCollection *items;
	guint i;

	items = player_items(self);
	if (items == NULL)
		return FALSE;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_item_get_group(item) == LF_ITEM_GROUP_TRANSPORTATION &&
		    lf_item_get_group_index(item) == index)
			return TRUE;
	}
	return FALSE;
}

static LfSpace
current_space(LfTransport *self)
{
	if (self->session == NULL || lf_session_get_world(self->session) == NULL)
		return LF_SPACE_NONE;
	return lf_world_get_space(lf_session_get_world(self->session));
}

/* the bank's ship, -1 for none */
static gint
owned_ship(LfTransport *self)
{
	LfEconomy *economy;

	if (self->session == NULL)
		return -1;
	economy = lf_session_get_economy(self->session);
	if (economy == NULL || lf_economy_get_bank(economy) == NULL)
		return -1;
	return lf_bank_get_ship(lf_economy_get_bank(economy));
}

/* the steeds' check (M10, U10.3); no check has no opinion */
static LfHookDecision
run_check(
	LfTransport  *self,
	const gchar  *what,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfHookDecision decision;

	if (self->check_func == NULL)
		return LF_HOOK_DECISION_NO_OPINION;
	decision = self->check_func(self, what, &local, self->check_data);
	if (decision == LF_HOOK_DECISION_DENY) {
		if (local == NULL)
			local = g_error_new(LF_ERROR, LF_ERROR_NOT_ALLOWED, "Your %s is not here.", what);
		g_propagate_error(error, g_steal_pointer(&local));
	}
	return decision;
}

/* the motor follows the mode (PlayerMotor.IsRiding) */
static void
apply_motor(LfTransport *self)
{
	LfPlayerMotor *motor;
	gfloat base;

	if (self->session == NULL)
		return;
	motor = lf_session_get_player_motor(self->session);
	if (motor == NULL)
		return;
	base = lf_transport_get_ride_base(self, self->mode);
	lf_player_motor_set_ride_base(motor, base);
}

/* changes the mode and tells everyone */
static void
change_mode(
	LfTransport     *self,
	LfTransportMode  mode
){
	LfTransportMode previous;

	previous = self->mode;
	self->mode = mode;
	self->frame = 0;
	self->frame_time = 0.0;
	apply_motor(self);
	if (previous != mode)
		g_signal_emit(self, signals[SIGNAL_MODE_CHANGED], 0, mode, previous);
}

/* emits inventory-changed for the player */
static void
inventory_changed(
	LfTransport *self,
	const gchar *reason,
	LfItem      *item
){
	g_autoptr(LfHookEvent) event = NULL;
	LfPlayer *player;

	if (self->session == NULL || self->hooks == NULL)
		return;
	player = lf_session_get_player(self->session);
	if (player == NULL)
		return;
	event = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
	lf_hook_event_set_subject(event, G_OBJECT(player));
	lf_hook_event_set_int(event, "load-id", (gint64)lf_entity_get_load_id(LF_ENTITY(player)));
	lf_hook_event_set_string(event, "reason", reason);
	if (item != NULL)
		lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
	lf_hook_bus_emit(self->hooks, event);
}

/*
 * board_or_leave_ship:
 * UpdateMode(Ship): aboard, back to the pixel boarded from; else keep
 * the pixel and jump to the ship's.  The world's own transition places
 * the player (the session's space-changed handler).
 */
static gboolean
board_or_leave_ship(
	LfTransport  *self,
	GError      **error
){
	LfWorld *world;
	gint ship;
	gint x;
	gint y;
	gint here_x;
	gint here_y;
	gfloat feet[3];

	ship = owned_ship(self);
	if (ship < 0 || !lf_transport_ship_coords(ship, &x, &y)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You do not own a ship.");
		return FALSE;
	}
	world = lf_session_get_world(self->session);
	if (lf_transport_is_on_ship(self)) {
		if (!lf_world_teleport_map_pixel(world, self->board_x, self->board_y,
		                                 LF_ARRIVAL_RANDOM_START_MARKER, error))
			return FALSE;
		self->aboard = FALSE;
		return TRUE;
	}

	if (!lf_world_get_map_pixel(world, &here_x, &here_y)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You cannot board your ship from here.");
		return FALSE;
	}
	lf_session_get_player_position(self->session, feet);
	if (!lf_world_teleport_map_pixel(world, x, y, LF_ARRIVAL_RANDOM_START_MARKER, error))
		return FALSE;
	self->aboard = TRUE;
	self->board_x = here_x;
	self->board_y = here_y;
	memcpy(self->board_feet, feet, sizeof(feet));
	return TRUE;
}

/* --- hooks --- */

/* HandleTransition: buildings and dungeons are entered on foot */
static gboolean
on_enter_inside(
	LfHookEvent *event,
	gpointer     user_data
){
	LfTransport *self;

	(void)event;
	self = LF_TRANSPORT(user_data);
	if (self->mode != LF_TRANSPORT_MODE_FOOT)
		change_mode(self, LF_TRANSPORT_MODE_FOOT);
	if (lf_hook_event_get_point(event) == LF_HOOK_DUNGEON_ENTER)
		self->dungeon_wagon = FALSE;
	return FALSE;
}

static gboolean
on_dungeon_exit(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	LF_TRANSPORT(user_data)->dungeon_wagon = FALSE;
	return FALSE;
}

/* a rider whose horse or cart is gone walks */
static gboolean
on_inventory_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfTransport *self;

	(void)event;
	self = LF_TRANSPORT(user_data);
	if ((self->mode == LF_TRANSPORT_MODE_HORSE && !lf_transport_has_horse(self)) ||
	    (self->mode == LF_TRANSPORT_MODE_CART && !lf_transport_has_cart(self)))
		change_mode(self, LF_TRANSPORT_MODE_FOOT);
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_transport_reset(LF_TRANSPORT(user_data));
	return FALSE;
}

/* a save without the section is a game from before the transport */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfTransport *self;

	(void)event;
	self = LF_TRANSPORT(user_data);
	if (!self->restored)
		lf_transport_reset(self);
	self->restored = FALSE;
	/* the loaded player has a fresh motor state */
	apply_motor(self);
	return FALSE;
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_transport_update(LF_TRANSPORT(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

/* --- save section --- */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_transport_save_state(LF_TRANSPORT(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	LfTransport *self;

	self = LF_TRANSPORT(user_data);
	if (!lf_transport_restore_state(self, state, error))
		return FALSE;
	self->restored = TRUE;
	return TRUE;
}

/* --- attaching --- */

static void
connect_hook(
	LfTransport  *self,
	LfHookPoint   point,
	LfHookFunc    func,
	gint          priority
){
	guint id;

	id = lf_hook_bus_connect_full(self->hooks, point, TRANSPORT_HOOK_OWNER, func, self, NULL,
	                              priority);
	g_array_append_val(self->hook_ids, id);
}

LfTransport *
lf_transport_attach(LfSession *session)
{
	LfTransport *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_transport_get_for_session(session);
	if (self != NULL)
		return self;

	self = (LfTransport *)g_object_new(LF_TYPE_TRANSPORT, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), TRANSPORT_DATA_KEY, self, g_object_unref);

	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		connect_hook(self, LF_HOOK_INTERIOR_ENTER, on_enter_inside, 0);
		connect_hook(self, LF_HOOK_DUNGEON_ENTER, on_enter_inside, 0);
		connect_hook(self, LF_HOOK_DUNGEON_EXIT, on_dungeon_exit, 0);
		connect_hook(self, LF_HOOK_INVENTORY_CHANGED, on_inventory_changed, 50);
		connect_hook(self, LF_HOOK_NEW_GAME, on_new_game, -50);
		connect_hook(self, LF_HOOK_LOAD, on_load, -50);
		connect_hook(self, LF_HOOK_POST_UPDATE, on_post_update, 0);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_TRANSPORT_SAVE_SECTION, LF_SAVE_VERSION_TRANSPORT, section_save,
		                              section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfTransport *
lf_transport_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfTransport *)g_object_get_data(G_OBJECT(session), TRANSPORT_DATA_KEY);
}

/* --- modes --- */

LfTransportMode
lf_transport_get_mode(LfTransport *self)
{
	g_return_val_if_fail(LF_IS_TRANSPORT(self), LF_TRANSPORT_MODE_FOOT);

	return self->mode;
}

gboolean
lf_transport_is_riding(LfTransport *self)
{
	g_return_val_if_fail(LF_IS_TRANSPORT(self), FALSE);

	return self->mode == LF_TRANSPORT_MODE_HORSE || self->mode == LF_TRANSPORT_MODE_CART;
}

gboolean
lf_transport_has_horse(LfTransport *self)
{
	g_return_val_if_fail(LF_IS_TRANSPORT(self), FALSE);

	return carries_transport(self, TRANSPORT_INDEX_HORSE);
}

gboolean
lf_transport_has_cart(LfTransport *self)
{
	g_return_val_if_fail(LF_IS_TRANSPORT(self), FALSE);

	return carries_transport(self, TRANSPORT_INDEX_CART);
}

gboolean
lf_transport_has_ship(LfTransport *self)
{
	g_return_val_if_fail(LF_IS_TRANSPORT(self), FALSE);

	return owned_ship(self) >= 0;
}

gboolean
lf_transport_is_on_ship(LfTransport *self)
{
	gint ship;
	gint x;
	gint y;
	gint here_x;
	gint here_y;

	g_return_val_if_fail(LF_IS_TRANSPORT(self), FALSE);

	if (!self->aboard || self->session == NULL)
		return FALSE;
	ship = owned_ship(self);
	if (!lf_transport_ship_coords(ship, &x, &y) ||
	    !lf_world_get_map_pixel(lf_session_get_world(self->session), &here_x, &here_y))
		return FALSE;
	return here_x == x && here_y == y;
}

/*
 * lf_transport_set_mode:
 * DaggerfallUI's dfuiOpenTransportWindow (not inside) and the transport
 * window's disabled buttons (no horse, cart or ship).
 */
gboolean
lf_transport_set_mode(
	LfTransport      *self,
	LfTransportMode   mode,
	GError          **error
){
	g_return_val_if_fail(LF_IS_TRANSPORT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (mode == LF_TRANSPORT_MODE_FOOT) {
		change_mode(self, mode);
		return TRUE;
	}
	if (self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no player to carry.");
		return FALSE;
	}
	if (current_space(self) != LF_SPACE_EXTERIOR) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "You cannot change your transportation indoors.");
		return FALSE;
	}
	if ((mode == LF_TRANSPORT_MODE_HORSE || mode == LF_TRANSPORT_MODE_CART) &&
	    run_check(self, mode == LF_TRANSPORT_MODE_HORSE ? "horse" : "cart", error) ==
	    LF_HOOK_DECISION_DENY)
		return FALSE;
	switch (mode) {
	case LF_TRANSPORT_MODE_HORSE:
		if (!lf_transport_has_horse(self)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You have no horse.");
			return FALSE;
		}
		break;
	case LF_TRANSPORT_MODE_CART:
		if (!lf_transport_has_cart(self)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You have no cart.");
			return FALSE;
		}
		break;
	case LF_TRANSPORT_MODE_SHIP:
		/* the trip itself; the player ends up on foot */
		if (!board_or_leave_ship(self, error))
			return FALSE;
		change_mode(self, LF_TRANSPORT_MODE_FOOT);
		return TRUE;
	case LF_TRANSPORT_MODE_FOOT:
	default:
		break;
	}
	change_mode(self, mode);
	return TRUE;
}

LfTransportMode
lf_transport_toggle_mount(LfTransport *self)
{
	g_return_val_if_fail(LF_IS_TRANSPORT(self), LF_TRANSPORT_MODE_FOOT);

	if (lf_transport_is_riding(self))
		change_mode(self, LF_TRANSPORT_MODE_FOOT);
	else if (!lf_transport_set_mode(self, LF_TRANSPORT_MODE_HORSE, NULL))
		(void)lf_transport_set_mode(self, LF_TRANSPORT_MODE_CART, NULL);
	return self->mode;
}

/* --- the riding animation --- */

gint
lf_transport_get_frame(LfTransport *self)
{
	g_return_val_if_fail(LF_IS_TRANSPORT(self), 0);

	return self->frame;
}

/*
 * lf_transport_update:
 * Standing still, in the air or on foot: frame 0; moving: the next
 * frame every LF_TRANSPORT_FRAME_SECONDS (DFU uses unscaled real time;
 * the session's tick is the simulation's equivalent).
 */
void
lf_transport_update(
	LfTransport *self,
	gdouble      delta
){
	LfPlayerMotor *motor;
	gfloat velocity[3];
	gboolean moving;

	g_return_if_fail(LF_IS_TRANSPORT(self));

	if (!lf_transport_is_riding(self) || self->session == NULL ||
	    !(delta > 0.0)) {
		if (!lf_transport_is_riding(self)) {
			self->frame = 0;
			self->frame_time = 0.0;
		}
		return;
	}
	motor = lf_session_get_player_motor(self->session);
	moving = FALSE;
	if (motor != NULL && lf_player_motor_is_grounded(motor)) {
		lf_player_motor_get_velocity(motor, velocity);
		moving = velocity[0] * velocity[0] + velocity[2] * velocity[2] > 0.01f;
	}
	if (!moving) {
		self->frame = 0;
		self->frame_time = 0.0;
		return;
	}
	self->frame_time += delta;
	while (self->frame_time >= LF_TRANSPORT_FRAME_SECONDS) {
		self->frame_time -= LF_TRANSPORT_FRAME_SECONDS;
		self->frame = (self->frame + 1) % LF_TRANSPORT_FRAME_COUNT;
	}
}

/* --- the wagon --- */

LfContainer *
lf_transport_get_wagon(LfTransport *self)
{
	g_return_val_if_fail(LF_IS_TRANSPORT(self), NULL);

	return self->wagon;
}

gboolean
lf_transport_is_wagon(LfContainer *container)
{
	if (container == NULL || !LF_IS_CONTAINER(container))
		return FALSE;
	return g_object_get_data(G_OBJECT(container), TRANSPORT_DATA_KEY) != NULL;
}

/* DungeonWagonAccessProximityCheck: an exit door within reach */
static gboolean
near_dungeon_exit(LfTransport *self)
{
	LfScene *scene;
	LfSceneObject *door;
	gfloat feet[3];
	gfloat centre[3];
	gfloat dx;
	gfloat dy;
	gfloat dz;

	scene = lf_world_get_scene(lf_session_get_world(self->session));
	if (scene == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	door = lf_scene_find_closest_static_door(scene, feet, (gint)LF_STATIC_DOOR_TYPE_DUNGEON_EXIT);
	if (door == NULL || !lf_scene_object_get_static_door_world(door, centre, NULL))
		return FALSE;
	dx = centre[0] - feet[0];
	dy = centre[1] - feet[1];
	dz = centre[2] - feet[2];
	return dx * dx + dy * dy + dz * dz <
	       LF_TRANSPORT_WAGON_EXIT_DISTANCE * LF_TRANSPORT_WAGON_EXIT_DISTANCE;
}

gboolean
lf_transport_can_access_wagon(
	LfTransport  *self,
	GError      **error
){
	LfHookDecision decision;
	LfSpace space;

	g_return_val_if_fail(LF_IS_TRANSPORT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_transport_has_cart(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You have no wagon.");
		return FALSE;
	}
	/* M10 (U10.3): the steeds decide where the wagon stands */
	decision = run_check(self, "wagon", error);
	if (decision == LF_HOOK_DECISION_DENY)
		return FALSE;
	if (decision == LF_HOOK_DECISION_ALLOW)
		return TRUE;
	space = current_space(self);
	if (space == LF_SPACE_INTERIOR) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Your wagon is outside.");
		return FALSE;
	}
	if (space == LF_SPACE_DUNGEON && !self->dungeon_wagon && !near_dungeon_exit(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The exit is too far away.");
		return FALSE;
	}
	return TRUE;
}

void
lf_transport_allow_dungeon_wagon(
	LfTransport *self,
	gboolean     allowed
){
	g_return_if_fail(LF_IS_TRANSPORT(self));

	self->dungeon_wagon = allowed != FALSE;
}

gboolean
lf_transport_wagon_can_hold(
	LfTransport  *self,
	LfItem       *item,
	GError      **error
){
	gdouble load;
	gdouble weight;

	g_return_val_if_fail(LF_IS_TRANSPORT(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* TransferItem's blockTransport */
	if (lf_item_get_group(item) == LF_ITEM_GROUP_TRANSPORTATION) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That does not fit in the wagon.");
		return FALSE;
	}
	load = lf_item_collection_get_weight(lf_container_get_items(self->wagon));
	weight = (gdouble)lf_item_get_weight(item) * (gdouble)MAX(lf_item_get_stack_count(item), 1);
	if (load + weight > self->wagon_limit) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Your wagon is full.");
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_transport_put_in_wagon(
	LfTransport  *self,
	LfItem       *item,
	GError      **error
){
	g_autoptr(LfItem) held = NULL;
	LfItemCollection *items;

	g_return_val_if_fail(LF_IS_TRANSPORT(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	items = player_items(self);
	if (items == NULL || !lf_item_collection_contains(items, item)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "You do not carry that.");
		return FALSE;
	}
	if (!lf_transport_can_access_wagon(self, error) ||
	    !lf_transport_wagon_can_hold(self, item, error))
		return FALSE;
	held = (LfItem *)g_object_ref(item);
	if (!lf_item_collection_transfer(items, item, lf_container_get_items(self->wagon))) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "The item did not move.");
		return FALSE;
	}
	inventory_changed(self, "drop", held);
	return TRUE;
}

gboolean
lf_transport_take_from_wagon(
	LfTransport  *self,
	LfItem       *item,
	GError      **error
){
	g_autoptr(LfItem) held = NULL;
	LfItemCollection *wagon;
	LfItemCollection *items;
	LfPlayer *player;

	g_return_val_if_fail(LF_IS_TRANSPORT(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	wagon = lf_container_get_items(self->wagon);
	if (!lf_item_collection_contains(wagon, item)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "That is not in the wagon.");
		return FALSE;
	}
	if (!lf_transport_can_access_wagon(self, error))
		return FALSE;
	items = player_items(self);
	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	if (items == NULL || player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no player to carry it.");
		return FALSE;
	}
	held = (LfItem *)g_object_ref(item);
	if (lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY && lf_item_get_template_index(item) == LF_ITEM_TEMPLATE_GOLD) {
		/* gold pieces go into the purse, as picked-up gold does */
		lf_item_collection_remove(wagon, item);
		lf_entity_set_gold(LF_ENTITY(player),
		                   lf_entity_get_gold(LF_ENTITY(player)) + lf_item_get_stack_count(held));
	} else if (!lf_item_collection_transfer(wagon, item, items)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "The item did not move.");
		return FALSE;
	}
	inventory_changed(self, "take", held);
	return TRUE;
}

/* --- state --- */

void
lf_transport_reset(LfTransport *self)
{
	g_return_if_fail(LF_IS_TRANSPORT(self));

	lf_item_collection_clear(lf_container_get_items(self->wagon));
	self->dungeon_wagon = FALSE;
	self->aboard = FALSE;
	self->board_x = 0;
	self->board_y = 0;
	memset(self->board_feet, 0, sizeof(self->board_feet));
	change_mode(self, LF_TRANSPORT_MODE_FOOT);
}

GVariant *
lf_transport_save_state(LfTransport *self)
{
	g_autoptr(GVariant) wagon = NULL;
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_TRANSPORT(self), NULL);

	/* the collection's state is a full (sunk) reference: the builder
	 * takes its own */
	wagon = lf_item_collection_save_state(lf_container_get_items(self->wagon));
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(TRANSPORT_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "mode",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_TRANSPORT_MODE,
	                                                           (gint)self->mode)));
	g_variant_builder_add(&builder, "{sv}", "wagon", wagon);
	g_variant_builder_add(&builder, "{sv}", "aboard", g_variant_new_boolean(self->aboard));
	g_variant_builder_add(&builder, "{sv}", "board-x", g_variant_new_int32(self->board_x));
	g_variant_builder_add(&builder, "{sv}", "board-y", g_variant_new_int32(self->board_y));
	g_variant_builder_add(&builder, "{sv}", "board-feet",
	                      g_variant_new("(ddd)", (gdouble)self->board_feet[0],
	                                    (gdouble)self->board_feet[1], (gdouble)self->board_feet[2]));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

gboolean
lf_transport_restore_state(
	LfTransport  *self,
	GVariant     *state,
	GError      **error
){
	g_autoptr(LfItemCollection) wagon = NULL;
	g_autoptr(GVariant) items = NULL;
	g_autoptr(GVariant) feet = NULL;
	LfItemTemplateTable *templates;
	const gchar *mode_nick;
	gboolean aboard;
	guint32 version;
	gint32 board_x;
	gint32 board_y;
	gdouble f[3];
	gint mode;

	g_return_val_if_fail(LF_IS_TRANSPORT(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- validate everything first --- */
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(state, "version", "u", &version) ||
	    version != TRANSPORT_STATE_VERSION ||
	    !g_variant_lookup(state, "mode", "&s", &mode_nick) ||
	    !lf_enum_from_nick(LF_TYPE_TRANSPORT_MODE, mode_nick, &mode) ||
	    mode == (gint)LF_TRANSPORT_MODE_SHIP ||
	    !g_variant_lookup(state, "aboard", "b", &aboard) ||
	    !g_variant_lookup(state, "board-x", "i", &board_x) ||
	    !g_variant_lookup(state, "board-y", "i", &board_y)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "transport: malformed state");
		return FALSE;
	}
	feet = g_variant_lookup_value(state, "board-feet", G_VARIANT_TYPE("(ddd)"));
	items = g_variant_lookup_value(state, "wagon", NULL);
	if (feet == NULL || items == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "transport: malformed state");
		return FALSE;
	}
	g_variant_get(feet, "(ddd)", &f[0], &f[1], &f[2]);
	if (!isfinite(f[0]) || !isfinite(f[1]) || !isfinite(f[2])) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "transport: bad boarding point");
		return FALSE;
	}
	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	wagon = lf_item_collection_new();
	if (lf_item_collection_get_count(lf_container_get_items(self->wagon)) > 0 ||
	    g_variant_n_children(items) > 0) {
		if (templates == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "transport: wagon items without item templates");
			return FALSE;
		}
		if (!lf_item_collection_restore_state(wagon, templates, items, error))
			return FALSE;
	}

	/* --- apply --- */
	lf_item_collection_clear(lf_container_get_items(self->wagon));
	lf_item_collection_transfer_all(wagon, lf_container_get_items(self->wagon));
	self->aboard = aboard;
	self->board_x = board_x;
	self->board_y = board_y;
	self->board_feet[0] = (gfloat)f[0];
	self->board_feet[1] = (gfloat)f[1];
	self->board_feet[2] = (gfloat)f[2];
	self->dungeon_wagon = FALSE;
	change_mode(self, (LfTransportMode)mode);
	/* a riding mode without its animal walks */
	on_inventory_changed(NULL, self);
	return TRUE;
}

/* --- M10 (U10.3): the steeds' rules --- */

gfloat
lf_transport_get_ride_base(
	LfTransport     *self,
	LfTransportMode  mode
){
	g_return_val_if_fail(LF_IS_TRANSPORT(self), 0.0f);

	if (mode == LF_TRANSPORT_MODE_HORSE)
		return LF_TRANSPORT_HORSE_RIDE_BASE * self->ride_scale[0];
	if (mode == LF_TRANSPORT_MODE_CART)
		return LF_TRANSPORT_CART_RIDE_BASE * self->ride_scale[1];
	return 0.0f;
}

gfloat
lf_transport_get_ride_speed(
	LfTransport     *self,
	LfTransportMode  mode
){
	LfPlayerMotor *motor;
	gint attribute;

	g_return_val_if_fail(LF_IS_TRANSPORT(self), 0.0f);

	motor = self->session != NULL ? lf_session_get_player_motor(self->session) : NULL;
	attribute = motor != NULL ? lf_player_motor_get_speed_attribute(motor) :
	            LF_PLAYER_MOTOR_DEFAULT_SPEED_ATTRIBUTE;
	if (mode != LF_TRANSPORT_MODE_HORSE && mode != LF_TRANSPORT_MODE_CART)
		return motor != NULL ? lf_player_motor_get_speed(motor, LF_MOTOR_STATE_WALK) :
		       ((gfloat)attribute + 150.0f) / LF_TRANSPORT_SPEED_UNIT_RATIO;
	return ((gfloat)attribute + lf_transport_get_ride_base(self, mode)) / LF_TRANSPORT_SPEED_UNIT_RATIO;
}

void
lf_transport_set_ride_scale(
	LfTransport     *self,
	LfTransportMode  mode,
	gfloat           scale
){
	gint index;

	g_return_if_fail(LF_IS_TRANSPORT(self));
	g_return_if_fail(mode == LF_TRANSPORT_MODE_HORSE || mode == LF_TRANSPORT_MODE_CART);

	index = mode == LF_TRANSPORT_MODE_HORSE ? 0 : 1;
	if (!isfinite(scale) || scale <= 0.0f)
		scale = 1.0f;
	scale = CLAMP(scale, 0.05f, 4.0f);
	if (self->ride_scale[index] == scale)
		return;
	self->ride_scale[index] = scale;
	/* a rider feels the change at once */
	if (self->mode == mode)
		apply_motor(self);
}

gfloat
lf_transport_get_ride_scale(
	LfTransport     *self,
	LfTransportMode  mode
){
	g_return_val_if_fail(LF_IS_TRANSPORT(self), 1.0f);

	if (mode == LF_TRANSPORT_MODE_HORSE)
		return self->ride_scale[0];
	if (mode == LF_TRANSPORT_MODE_CART)
		return self->ride_scale[1];
	return 1.0f;
}

void
lf_transport_set_wagon_kg_limit(
	LfTransport *self,
	gdouble      kg
){
	g_return_if_fail(LF_IS_TRANSPORT(self));

	self->wagon_limit = isfinite(kg) && kg > 0.0 ? kg : LF_TRANSPORT_WAGON_KG_LIMIT;
}

gdouble
lf_transport_get_wagon_kg_limit(LfTransport *self)
{
	g_return_val_if_fail(LF_IS_TRANSPORT(self), LF_TRANSPORT_WAGON_KG_LIMIT);

	return self->wagon_limit;
}

void
lf_transport_set_check_func(
	LfTransport          *self,
	LfTransportCheckFunc  func,
	gpointer              user_data,
	GDestroyNotify        destroy
){
	GDestroyNotify old_destroy;
	gpointer old_data;

	g_return_if_fail(LF_IS_TRANSPORT(self));

	old_destroy = self->check_destroy;
	old_data = self->check_data;
	self->check_func = func;
	self->check_data = user_data;
	self->check_destroy = destroy;
	if (old_destroy != NULL)
		old_destroy(old_data);
}

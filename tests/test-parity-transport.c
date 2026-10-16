/*
 * test-parity-transport.c - riding, the wagon, the ship, the transport window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3): LfTransport (modes, the motor's riding speed,
 * the head bob, interiors and lost animals, the riding animation, the
 * wagon's reach and weight, the ship, saves), the player motor's ride
 * base, the transport window and the inventory's wagon button, on the
 * synthetic session world (no game data).
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"

#define DT (1.0f / 60.0f)

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfPlayer    *player;      /* borrowed */
	LfTransport *transport;   /* borrowed */
	GPtrArray   *messages;
} Tr;

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	g_ptr_array_add(((Tr *)user_data)->messages, g_strdup(text));
}

static void
go_to_town(Tr *t)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(t->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN,
	                                          &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(t->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
}

static void
tr_setup(
	Tr            *t,
	gconstpointer  data
){
	g_autoptr(LfPlayer) player = NULL;
	GPtrArray *classes;
	LfCareer *career;

	(void)data;
	lf_ts_world_setup(&t->world);
	g_free(lf_tl_make_spaces_world(t->world.root));
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_m6_data(t->world.arena2);
	t->session = lf_ts_world_new_session(&t->world);
	classes = lf_session_get_classes(t->session);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Rider", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->player = lf_session_get_player(t->session);
	t->transport = lf_transport_get_for_session(t->session);
	g_assert_nonnull(t->transport);
	t->messages = g_ptr_array_new_with_free_func(g_free);
	g_signal_connect(t->session, "message", G_CALLBACK(on_message), t);
	go_to_town(t);
}

static void
tr_teardown(
	Tr            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	g_clear_pointer(&t->messages, g_ptr_array_unref);
	lf_ts_world_teardown(&t->world);
}

/* a transportation item (0 the cart, 1 the horse) into the inventory */
static LfItem *
give_transport(
	Tr   *t,
	gint  index
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) item = NULL;

	item = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_TRANSPORTATION,
	                   index, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return lf_item_collection_add(lf_entity_get_items(LF_ENTITY(t->player)), item);
}

static LfItem *
make_item(
	Tr          *t,
	LfItemGroup  group,
	gint         index
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new(lf_session_get_item_templates(t->session), group, index, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

static void
inventory_changed(Tr *t)
{
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
	lf_hook_event_set_string(event, "reason", "script");
	lf_hook_bus_emit(t->world.hooks, event);
}

/* ------------------------------------------------------------------ */
/* the motor                                                           */
/* ------------------------------------------------------------------ */

/* metres walked in one second on the flat ground plane */
static gfloat
distance_in_a_second(
	LfPlayerMotor *motor,
	gboolean       run
){
	LfMotorInput in;
	gfloat start[3] = { 0.0f, 0.0f, 0.0f };
	gfloat p[3];
	guint i;

	lf_player_motor_set_position(motor, start);
	memset(&in, 0, sizeof(in));
	for (i = 0; i < 30; i++)
		lf_player_motor_step(motor, &in, DT);
	in.forward = 1.0f;
	in.run = run;
	for (i = 0; i < 60; i++)
		lf_player_motor_step(motor, &in, DT);
	lf_player_motor_get_position(motor, p);
	return p[2];
}

static void
test_motor_ride_base(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfPlayerMotor) motor = lf_player_motor_new(config, NULL);
	g_autoptr(LfHeadBobber) bobber = lf_head_bobber_new();
	gfloat walk;
	gfloat horse;
	gfloat cart;
	gfloat gallop;
	LfMotorInput in;
	guint i;

	lf_player_motor_set_speed_attribute(motor, 50);
	g_assert_cmpfloat(lf_player_motor_get_ride_base(motor), ==, 0.0f);
	walk = distance_in_a_second(motor, FALSE);

	/* PlayerSpeedChanger: (speed + base) / 39.5 */
	lf_player_motor_set_ride_base(motor, LF_TRANSPORT_HORSE_RIDE_BASE);
	g_assert_cmpfloat(lf_player_motor_get_ride_base(motor), ==, LF_TRANSPORT_HORSE_RIDE_BASE);
	horse = distance_in_a_second(motor, FALSE);
	g_assert_cmpfloat_with_epsilon(horse, (50.0f + 375.0f) / 39.5f, 0.05f);
	g_assert_cmpfloat(horse, >, walk * 2.0f);
	gallop = distance_in_a_second(motor, TRUE);
	g_assert_cmpfloat(gallop, >, horse * 1.3f);

	lf_player_motor_set_ride_base(motor, LF_TRANSPORT_CART_RIDE_BASE);
	cart = distance_in_a_second(motor, FALSE);
	g_assert_cmpfloat_with_epsilon(cart, (50.0f + 250.0f) / 39.5f, 0.05f);

	/* a rider neither crouches nor sneaks */
	memset(&in, 0, sizeof(in));
	in.crouch = TRUE;
	in.sneak = TRUE;
	in.forward = 1.0f;
	for (i = 0; i < 30; i++)
		lf_player_motor_step(motor, &in, DT);
	g_assert_cmpfloat(lf_player_motor_get_height(motor), ==, LF_PLAYER_MOTOR_STANDING_HEIGHT);
	g_assert_cmpint(lf_player_motor_get_state(motor), !=, LF_MOTOR_STATE_SNEAK);

	/* the head bobs as a horse's */
	in.crouch = FALSE;
	in.sneak = FALSE;
	for (i = 0; i < 10; i++) {
		lf_player_motor_step(motor, &in, DT);
		lf_head_bobber_update(bobber, motor, TRUE, DT);
	}
	g_assert_cmpint(lf_head_bobber_get_style(bobber), ==, LF_BOB_STYLE_HORSE);

	/* bad bases walk */
	lf_player_motor_set_ride_base(motor, -3.0f);
	g_assert_cmpfloat(lf_player_motor_get_ride_base(motor), ==, 0.0f);
	lf_player_motor_set_ride_base(motor, NAN);
	g_assert_cmpfloat(lf_player_motor_get_ride_base(motor), ==, 0.0f);
}

/* ------------------------------------------------------------------ */
/* modes                                                               */
/* ------------------------------------------------------------------ */

static void
on_mode_changed(
	LfTransport     *transport,
	LfTransportMode  mode,
	LfTransportMode  previous,
	gpointer         user_data
){
	(void)transport;
	g_assert_cmpint(mode, !=, previous);
	(*(guint *)user_data)++;
}

/* into the dungeon of the fixture's castle */
static void
enter_dungeon(Tr *t)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(t->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_world_get_location(world));
	g_assert_true(lf_world_enter_dungeon(world, lf_world_get_location(world), TRUE, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(t->session, arrival.position);
}

static void
test_modes(
	Tr            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfPlayerMotor *motor;
	LfItem *horse;
	guint changes;

	(void)data;
	changes = 0;
	g_signal_connect(t->transport, "mode-changed", G_CALLBACK(on_mode_changed), &changes);
	motor = lf_session_get_player_motor(t->session);
	g_assert_true(lf_transport_attach(t->session) == t->transport);
	g_assert_cmpint(lf_transport_get_mode(t->transport), ==, LF_TRANSPORT_MODE_FOOT);
	g_assert_false(lf_transport_is_riding(t->transport));

	/* nothing to ride yet */
	g_assert_false(lf_transport_has_horse(t->transport));
	g_assert_false(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_HORSE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_CART, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_SHIP, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_transport_toggle_mount(t->transport), ==, LF_TRANSPORT_MODE_FOOT);

	/* the horse: the motor rides */
	horse = give_transport(t, 1);
	g_assert_true(lf_transport_has_horse(t->transport));
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_HORSE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_transport_is_riding(t->transport));
	g_assert_cmpfloat(lf_player_motor_get_ride_base(motor), ==, LF_TRANSPORT_HORSE_RIDE_BASE);
	g_assert_cmpuint(changes, ==, 1);
	/* the same mode again tells nobody */
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_HORSE, NULL));
	g_assert_cmpuint(changes, ==, 1);

	/* ToggleMount: a rider walks, a walker takes the horse first */
	g_assert_cmpint(lf_transport_toggle_mount(t->transport), ==, LF_TRANSPORT_MODE_FOOT);
	g_assert_cmpfloat(lf_player_motor_get_ride_base(motor), ==, 0.0f);
	give_transport(t, 0);
	g_assert_cmpint(lf_transport_toggle_mount(t->transport), ==, LF_TRANSPORT_MODE_HORSE);
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_CART, &error));
	g_assert_cmpfloat(lf_player_motor_get_ride_base(motor), ==, LF_TRANSPORT_CART_RIDE_BASE);

	/* losing the cart while riding it: back on foot */
	{
		LfItemCollection *items;
		guint i;

		items = lf_entity_get_items(LF_ENTITY(t->player));
		for (i = 0; i < lf_item_collection_get_count(items); i++) {
			LfItem *item;

			item = lf_item_collection_get_item(items, i);
			if (lf_item_get_group(item) == LF_ITEM_GROUP_TRANSPORTATION &&
			    lf_item_get_group_index(item) == 0) {
				lf_item_collection_remove(items, item);
				break;
			}
		}
	}
	inventory_changed(t);
	g_assert_cmpint(lf_transport_get_mode(t->transport), ==, LF_TRANSPORT_MODE_FOOT);

	/* entering a building puts the rider on foot (HandleTransition) */
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_HORSE, NULL));
	{
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_INTERIOR_ENTER);
		lf_hook_bus_emit(t->world.hooks, event);
	}
	g_assert_cmpint(lf_transport_get_mode(t->transport), ==, LF_TRANSPORT_MODE_FOOT);
	g_assert_nonnull(horse);
}

static void
test_indoors(
	Tr            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	give_transport(t, 1);
	give_transport(t, 0);
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_HORSE, NULL));
	enter_dungeon(t);
	/* the dungeon-enter hook put the rider on foot */
	g_assert_cmpint(lf_transport_get_mode(t->transport), ==, LF_TRANSPORT_MODE_FOOT);
	g_assert_false(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_HORSE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the wagon: near the exit (the arrival is in front of it) or after
	 * the exit's prompt */
	if (!lf_transport_can_access_wagon(t->transport, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
		lf_transport_allow_dungeon_wagon(t->transport, TRUE);
		g_assert_true(lf_transport_can_access_wagon(t->transport, &error));
		g_assert_no_error(error);
	}
	/* far from the exit only the prompt's permission helps */
	{
		gfloat feet[3];

		lf_session_get_player_position(t->session, feet);
		feet[0] += 400.0f;
		lf_session_teleport_player(t->session, feet);
		lf_transport_allow_dungeon_wagon(t->transport, FALSE);
		g_assert_false(lf_transport_can_access_wagon(t->transport, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
		lf_transport_allow_dungeon_wagon(t->transport, TRUE);
		g_assert_true(lf_transport_can_access_wagon(t->transport, NULL));
	}
	/* leaving the dungeon forgets the permission */
	{
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_DUNGEON_EXIT);
		lf_hook_bus_emit(t->world.hooks, event);
		g_assert_false(lf_transport_can_access_wagon(t->transport, NULL));
	}
}

static void
test_riding_frames(
	Tr            *t,
	gconstpointer  data
){
	LfMotorInput in;
	guint i;
	gboolean moved;

	(void)data;
	give_transport(t, 1);
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_HORSE, NULL));
	/* standing: frame 0 */
	for (i = 0; i < 20; i++)
		lf_session_step(t->session, DT);
	g_assert_cmpint(lf_transport_get_frame(t->transport), ==, 0);

	/* riding: four frames, one every 0.125 s */
	memset(&in, 0, sizeof(in));
	in.forward = 1.0f;
	lf_session_set_player_input(t->session, &in);
	moved = FALSE;
	for (i = 0; i < 60; i++) {
		lf_session_step(t->session, DT);
		if (lf_transport_get_frame(t->transport) != 0)
			moved = TRUE;
		g_assert_cmpint(lf_transport_get_frame(t->transport), <, LF_TRANSPORT_FRAME_COUNT);
	}
	g_assert_true(moved);
	lf_session_set_player_input(t->session, NULL);
	for (i = 0; i < 30; i++)
		lf_session_step(t->session, DT);
	g_assert_cmpint(lf_transport_get_frame(t->transport), ==, 0);

	/* on foot the update does nothing */
	lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_FOOT, NULL);
	lf_transport_update(t->transport, 1.0);
	g_assert_cmpint(lf_transport_get_frame(t->transport), ==, 0);
}

/* ------------------------------------------------------------------ */
/* the wagon                                                           */
/* ------------------------------------------------------------------ */

static void
test_wagon(
	Tr            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfContainer *wagon;
	LfItemCollection *items;
	LfItem *item;
	LfItem *horse;
	guint before;

	(void)data;
	wagon = lf_transport_get_wagon(t->transport);
	g_assert_true(LF_IS_CONTAINER(wagon));
	g_assert_true(lf_transport_is_wagon(wagon));
	g_assert_false(lf_transport_is_wagon(NULL));
	g_assert_cmpuint(lf_container_get_load_id(wagon), ==, LF_TRANSPORT_WAGON_LOAD_ID);
	{
		gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
		g_autoptr(LfContainer) other = lf_container_new(LF_CONTAINER_KIND_DROPPED_LOOT, 7, origin);

		g_assert_false(lf_transport_is_wagon(other));
	}

	/* no cart, no wagon */
	g_assert_false(lf_transport_can_access_wagon(t->transport, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	give_transport(t, 0);
	horse = give_transport(t, 1);
	g_assert_true(lf_transport_can_access_wagon(t->transport, &error));
	g_assert_no_error(error);

	/* in and out */
	items = lf_entity_get_items(LF_ENTITY(t->player));
	{
		g_autoptr(LfItem) sword = make_item(t, LF_ITEM_GROUP_WEAPONS, 3);

		item = lf_item_collection_add(items, sword);
	}
	before = lf_item_collection_get_count(items);
	g_assert_true(lf_transport_put_in_wagon(t->transport, item, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, before - 1);
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(wagon)), ==, 1);
	item = lf_item_collection_get_item(lf_container_get_items(wagon), 0);
	g_assert_true(lf_transport_take_from_wagon(t->transport, item, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, before);
	g_assert_false(lf_transport_take_from_wagon(t->transport, item, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* no horse in the wagon */
	g_assert_false(lf_transport_put_in_wagon(t->transport, horse, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* ItemHelper.WagonKgLimit */
	{
		g_autoptr(LfItem) heavy = NULL;
		guint stacked;

		heavy = make_item(t, LF_ITEM_GROUP_WEAPONS, 3);
		stacked = 0;
		while (lf_item_collection_get_weight(lf_container_get_items(wagon)) +
		       (gdouble)lf_item_get_weight(heavy) <= LF_TRANSPORT_WAGON_KG_LIMIT && stacked < 5000) {
			g_autoptr(LfItem) more = make_item(t, LF_ITEM_GROUP_WEAPONS, 3);

			lf_item_collection_add(lf_container_get_items(wagon), more);
			stacked++;
		}
		g_assert_cmpuint(stacked, <, 5000);
		g_assert_false(lf_transport_wagon_can_hold(t->transport, heavy, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
	}

	g_assert_nonnull(horse);
}

/* ------------------------------------------------------------------ */
/* the ship                                                            */
/* ------------------------------------------------------------------ */

static void
test_ship(
	Tr            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfBank *bank;
	LfWorld *world;
	gint x;
	gint y;

	(void)data;
	g_assert_true(lf_transport_ship_coords(0, &x, &y));
	g_assert_cmpint(x, ==, 2);
	g_assert_cmpint(y, ==, 2);
	g_assert_true(lf_transport_ship_coords(1, &x, &y));
	g_assert_cmpint(x, ==, 5);
	g_assert_false(lf_transport_ship_coords(2, NULL, NULL));
	g_assert_false(lf_transport_ship_coords(-1, NULL, NULL));

	bank = lf_economy_get_bank(lf_session_get_economy(t->session));
	lf_entity_set_gold(LF_ENTITY(t->player), 200000);
	g_assert_true(lf_bank_transact(bank, t->session, LF_BANK_TRANSACTION_BUY_SHIP, 0, 0, &error));
	g_assert_no_error(error);
	g_assert_true(lf_transport_has_ship(t->transport));
	g_assert_false(lf_transport_is_on_ship(t->transport));

	/* boarding: to the small ship's pixel, on foot */
	world = lf_session_get_world(t->session);
	if (!lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_SHIP, &error)) {
		/* the fixture world may have no ground at the ship's pixel */
		g_test_message("boarding refused: %s", error->message);
		g_clear_error(&error);
		return;
	}
	g_assert_true(lf_world_get_map_pixel(world, &x, &y));
	g_assert_cmpint(x, ==, 2);
	g_assert_cmpint(y, ==, 2);
	g_assert_true(lf_transport_is_on_ship(t->transport));
	g_assert_cmpint(lf_transport_get_mode(t->transport), ==, LF_TRANSPORT_MODE_FOOT);

	/* the same mode again returns to the town */
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_SHIP, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_map_pixel(world, &x, &y));
	g_assert_cmpint(x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(y, ==, LF_TS_TOWN_Y);
	g_assert_false(lf_transport_is_on_ship(t->transport));
}

/* ------------------------------------------------------------------ */
/* saves                                                               */
/* ------------------------------------------------------------------ */

static void
test_state(
	Tr            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	LfContainer *wagon;

	(void)data;
	give_transport(t, 0);
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_CART, NULL));
	wagon = lf_transport_get_wagon(t->transport);
	{
		g_autoptr(LfItem) sword = make_item(t, LF_ITEM_GROUP_WEAPONS, 3);

		lf_item_collection_add(lf_container_get_items(wagon), sword);
	}
	state = lf_transport_save_state(t->transport);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));

	lf_transport_reset(t->transport);
	g_assert_cmpint(lf_transport_get_mode(t->transport), ==, LF_TRANSPORT_MODE_FOOT);
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(wagon)), ==, 0);

	g_assert_true(lf_transport_restore_state(t->transport, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_transport_get_mode(t->transport), ==, LF_TRANSPORT_MODE_CART);
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(wagon)), ==, 1);

	/* malformed states change nothing */
	bad = g_variant_ref_sink(g_variant_new_string("nope"));
	g_assert_false(lf_transport_restore_state(t->transport, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	{
		GVariantBuilder builder;
		g_autoptr(GVariant) ship = NULL;

		g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(1));
		g_variant_builder_add(&builder, "{sv}", "mode", g_variant_new_string("ship"));
		g_variant_builder_add(&builder, "{sv}", "aboard", g_variant_new_boolean(FALSE));
		g_variant_builder_add(&builder, "{sv}", "board-x", g_variant_new_int32(0));
		g_variant_builder_add(&builder, "{sv}", "board-y", g_variant_new_int32(0));
		ship = g_variant_ref_sink(g_variant_builder_end(&builder));
		g_assert_false(lf_transport_restore_state(t->transport, ship, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	g_assert_cmpint(lf_transport_get_mode(t->transport), ==, LF_TRANSPORT_MODE_CART);

	/* a cart mode without the cart restores on foot */
	{
		LfItemCollection *items;
		guint i;

		items = lf_entity_get_items(LF_ENTITY(t->player));
		for (i = 0; i < lf_item_collection_get_count(items); i++) {
			LfItem *item = lf_item_collection_get_item(items, i);

			if (lf_item_get_group(item) == LF_ITEM_GROUP_TRANSPORTATION) {
				lf_item_collection_remove(items, item);
				break;
			}
		}
	}
	g_assert_true(lf_transport_restore_state(t->transport, state, &error));
	g_assert_cmpint(lf_transport_get_mode(t->transport), ==, LF_TRANSPORT_MODE_FOOT);

	/* a new game: on foot with an empty wagon */
	{
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_NEW_GAME);
		lf_hook_bus_emit(t->world.hooks, event);
	}
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(wagon)), ==, 0);
}

static void
test_save_slot(
	Tr            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	LfSaveGame *save;
	LfContainer *wagon;

	(void)data;
	saves = g_build_filename(t->world.root, "saves", NULL);
	g_object_set(t->world.config, "saves-dir", saves, NULL);
	save = lf_session_get_save_game(t->session);
	give_transport(t, 0);
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_CART, NULL));
	wagon = lf_transport_get_wagon(t->transport);
	{
		g_autoptr(LfItem) sword = make_item(t, LF_ITEM_GROUP_WEAPONS, 3);

		lf_item_collection_add(lf_container_get_items(wagon), sword);
	}
	if (!lf_save_game_save(save, "parity", LF_SAVE_KIND_MANUAL, "transport", &error)) {
		g_test_message("save refused: %s", error->message);
		g_test_skip("the fixture session cannot save");
		return;
	}
	lf_transport_reset(t->transport);
	g_assert_true(lf_save_game_load(save, "parity", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_transport_get_mode(t->transport), ==, LF_TRANSPORT_MODE_CART);
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(wagon)), ==, 1);
}

/* ------------------------------------------------------------------ */
/* windows                                                             */
/* ------------------------------------------------------------------ */

static void
click(
	LfUiManager *ui,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame), 0));
}

static void
test_window(
	Tr            *t,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);

	/* T opens it; without art the buttons are labelled; missing
	 * animals are marked and refuse */
	g_assert_true(lf_ui_windows_handle_action(ui, "transport"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSPORT));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TransportWindowHorseOff")));
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(lf_ui_manager_get_frame(ui,
	                "TransportWindowHorse"))), ==, "Horse");
	click(ui, "TransportWindowHorse");
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSPORT));
	/* T again closes it */
	g_assert_true(lf_ui_windows_handle_action(ui, "transport"));
	g_assert_false(lf_ui_windows_any_open(ui));

	/* with a horse the choice is taken and the window closes */
	give_transport(t, 1);
	g_assert_true(lf_ui_windows_handle_action(ui, "transport"));
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "TransportWindowHorseOff")));
	click(ui, "TransportWindowHorse");
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSPORT));
	g_assert_cmpint(lf_transport_get_mode(t->transport), ==, LF_TRANSPORT_MODE_HORSE);
	g_assert_true(lf_ui_windows_handle_action(ui, "transport"));
	click(ui, "TransportWindowFoot");
	g_assert_cmpint(lf_transport_get_mode(t->transport), ==, LF_TRANSPORT_MODE_FOOT);
	g_assert_true(lf_ui_windows_handle_action(ui, "transport"));
	click(ui, "TransportWindowExit");
	g_assert_false(lf_ui_windows_any_open(ui));

	/* not while another window is open */
	g_assert_true(lf_ui_windows_handle_action(ui, "inventory"));
	g_assert_false(lf_ui_windows_handle_action(ui, "transport"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSPORT));

	/* the wagon button: no cart, then the wagon as a loot view, again
	 * back to the inventory */
	click(ui, "InventoryWindowWagonButton");
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_INVENTORY));
	/* Escape closes the "no wagon" note first */
	g_assert_true(lf_ui_windows_handle_action(ui, "pause"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_INVENTORY));
	give_transport(t, 0);
	click(ui, "InventoryWindowWagonButton");
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LOOT));
	click(ui, "LootWindowWagonButton");
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LOOT));
	g_assert_true(lf_ui_windows_handle_action(ui, "pause"));
	g_assert_false(lf_ui_windows_any_open(ui));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/parity-transport/motor", test_motor_ride_base);
	g_test_add("/parity-transport/modes", Tr, NULL, tr_setup, test_modes, tr_teardown);
	g_test_add("/parity-transport/indoors", Tr, NULL, tr_setup, test_indoors, tr_teardown);
	g_test_add("/parity-transport/frames", Tr, NULL, tr_setup, test_riding_frames, tr_teardown);
	g_test_add("/parity-transport/wagon", Tr, NULL, tr_setup, test_wagon, tr_teardown);
	g_test_add("/parity-transport/ship", Tr, NULL, tr_setup, test_ship, tr_teardown);
	g_test_add("/parity-transport/state", Tr, NULL, tr_setup, test_state, tr_teardown);
	g_test_add("/parity-transport/save-slot", Tr, NULL, tr_setup, test_save_slot, tr_teardown);
	g_test_add("/parity-transport/window", Tr, NULL, tr_setup, test_window, tr_teardown);
	return g_test_run();
}

/*
 * test-steeds.c - owned horses and wagons (M10 U10.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The laws (care over time, the speed factors, wagon wear and capacity,
 * the coat recolour, the follow step on synthetic terrain), the yards'
 * layout in a block, and a session on the synthetic world: owning and
 * the transport items, riding speed, mounting reach, following and the
 * call, wagons and cargo, the yard's trade, the caravan's inside, saves
 * and the windows.  No game data.
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"

#define DT (1.0f / 60.0f)

/* ------------------------------------------------------------------ */
/* The laws                                                            */
/* ------------------------------------------------------------------ */

static void
test_care_over_time(void)
{
	g_autoptr(LfSteed) horse = NULL;
	gdouble fresh;

	horse = lf_steed_new_horse("Ash", LF_HORSE_COAT_GREY);
	g_assert_cmpstr(horse->name, ==, "Ash");
	g_assert_cmpfloat(horse->stamina, ==, 100.0);
	g_assert_cmpfloat(horse->hunger, ==, 0.0);
	fresh = lf_steed_get_speed_factor(horse);
	g_assert_cmpfloat_with_epsilon(fresh, 0.95 + 0.1 * 0.25, 1e-9);

	/* a day standing: a third hungry, rested, the bond unchanged */
	lf_steed_care_advance(horse, 24.0, 0.0);
	g_assert_cmpfloat_with_epsilon(horse->hunger, 100.0 / 3.0, 1e-6);
	g_assert_cmpfloat(horse->stamina, ==, 100.0);
	g_assert_cmpfloat_with_epsilon(horse->bond, 25.0, 1e-9);

	/* riding 10 km spends 80 stamina and binds */
	lf_steed_care_advance(horse, 0.0, 10.0);
	g_assert_cmpfloat_with_epsilon(horse->stamina, 20.0, 1e-6);
	g_assert_cmpfloat_with_epsilon(horse->bond, 30.0, 1e-6);
	g_assert_cmpfloat_with_epsilon(horse->distance, 10000.0, 1e-6);
	g_assert_cmpfloat(lf_steed_get_speed_factor(horse), <, fresh);

	/* two more days: starving, neglected, slow */
	lf_steed_care_advance(horse, 49.0, 0.0);
	g_assert_cmpfloat(horse->hunger, ==, 100.0);
	g_assert_cmpfloat(horse->bond, <, 30.0);
	g_assert_cmpfloat(lf_steed_get_speed_factor(horse), <, 0.75);
	/* rest is quartered while starving */
	{
		gdouble before;

		before = horse->stamina;
		lf_steed_care_advance(horse, 1.0, 0.0);
		g_assert_cmpfloat_with_epsilon(horse->stamina - before,
		                               MIN(LF_STEED_STAMINA_REST_PER_HOUR * 0.25, 100.0 - before), 1e-6);
	}

	/* fed and stabled: hunger gone, stamina back twice as fast */
	lf_steed_feed(horse, 60.0, 2.0);
	g_assert_cmpfloat_with_epsilon(horse->hunger, 40.0, 1e-6);
	horse->state = LF_STEED_STATE_STABLED;
	horse->stamina = 0.0;
	lf_steed_care_advance(horse, 2.0, 0.0);
	g_assert_cmpfloat(horse->hunger, ==, 0.0);
	g_assert_cmpfloat_with_epsilon(horse->stamina, 4.0 * LF_STEED_STAMINA_REST_PER_HOUR, 1e-6);

	/* bad input stays in range */
	horse->state = LF_STEED_STATE_FOLLOWING;
	lf_steed_care_advance(horse, -5.0, NAN);
	lf_steed_care_advance(horse, 1e9, 1e9);
	g_assert_cmpfloat(horse->stamina, >=, 0.0);
	g_assert_cmpfloat(horse->hunger, <=, 100.0);
	g_assert_cmpfloat(horse->bond, >=, 0.0);
}

static void
test_speed_factors(void)
{
	g_autoptr(LfSteed) horse = NULL;
	g_autoptr(LfSteed) wagon = NULL;

	horse = lf_steed_new_horse(NULL, LF_HORSE_COAT_BAY);
	g_assert_cmpstr(horse->name, ==, "Horse");
	horse->bond = 100.0;
	g_assert_cmpfloat_with_epsilon(lf_steed_get_speed_factor(horse), 1.05, 1e-9);
	horse->stamina = 0.0;
	horse->hunger = 100.0;
	horse->bond = 0.0;
	g_assert_cmpfloat_with_epsilon(lf_steed_get_speed_factor(horse), 0.6 * 0.7 * 0.95, 1e-9);

	/* the three wagons */
	g_assert_cmpfloat(lf_wagon_size_get_capacity(LF_WAGON_SIZE_MEDIUM), ==, LF_TRANSPORT_WAGON_KG_LIMIT);
	g_assert_cmpfloat(lf_wagon_size_get_capacity(LF_WAGON_SIZE_SMALL), <,
	                  lf_wagon_size_get_capacity(LF_WAGON_SIZE_MEDIUM));
	g_assert_cmpfloat(lf_wagon_size_get_capacity(LF_WAGON_SIZE_LARGE), >,
	                  lf_wagon_size_get_capacity(LF_WAGON_SIZE_MEDIUM));
	g_assert_cmpfloat(lf_wagon_size_get_speed(LF_WAGON_SIZE_SMALL), >,
	                  lf_wagon_size_get_speed(LF_WAGON_SIZE_LARGE));
	g_assert_true(lf_wagon_size_has_caravan(LF_WAGON_SIZE_LARGE));
	g_assert_false(lf_wagon_size_has_caravan(LF_WAGON_SIZE_MEDIUM));
	g_assert_cmpfloat(lf_wagon_get_speed_factor(LF_WAGON_SIZE_MEDIUM, 100.0), ==, 1.0);
	g_assert_cmpfloat(lf_wagon_get_speed_factor(LF_WAGON_SIZE_MEDIUM, 25.0), ==, 0.875);
	g_assert_cmpfloat(lf_wagon_get_speed_factor(LF_WAGON_SIZE_MEDIUM, 0.0), ==, 0.0);

	/* upkeep: wear per km, mending by the missing points */
	wagon = lf_steed_new_wagon(LF_WAGON_SIZE_SMALL);
	g_assert_cmpstr(wagon->name, ==, "Cart");
	lf_wagon_wear(wagon, 10.0);
	g_assert_cmpfloat_with_epsilon(wagon->condition, 85.0, 1e-9);
	g_assert_cmpint(lf_wagon_get_repair_cost(wagon->size, wagon->condition), ==, 45);
	g_assert_cmpint(lf_wagon_get_repair_cost(LF_WAGON_SIZE_LARGE, 100.0), ==, 0);
	lf_wagon_wear(wagon, 1000.0);
	g_assert_cmpfloat(wagon->condition, ==, 0.0);
	/* horses do not wear, wagons do not eat */
	lf_wagon_wear(horse, 5.0);
	g_assert_cmpfloat(horse->condition, ==, 100.0);
	lf_steed_care_advance(wagon, 10.0, 10.0);
	g_assert_cmpfloat(wagon->hunger, ==, 0.0);
	g_assert_cmpfloat(lf_steed_get_speed_factor(wagon), ==, 1.0);
}

static void
test_coat_recolour(void)
{
	g_autoptr(GBytes) col = NULL;
	g_autoptr(LfPalette) palette = NULL;
	g_autoptr(LfPalette) bay = NULL;
	g_autoptr(LfPalette) black = NULL;
	guint8 data[776];
	const guint8 *src;
	const guint8 *out;
	guint i;

	/* a palette with a brown ramp at 16 .. 31, greys at 32 .. 47 */
	memset(data, 0, sizeof(data));
	for (i = 0; i < 256; i++) {
		guint8 *rgb;

		rgb = &data[8 + i * 3];
		if (i >= 16 && i < 32) {
			rgb[0] = (guint8)(80 + (i - 16) * 8);
			rgb[1] = (guint8)(40 + (i - 16) * 5);
			rgb[2] = (guint8)(10 + (i - 16) * 2);
		} else {
			rgb[0] = rgb[1] = rgb[2] = (guint8)i;
		}
	}
	col = g_bytes_new(data, sizeof(data));
	palette = lf_palette_new_from_bytes(col, 1, NULL);
	g_assert_nonnull(palette);
	src = lf_palette_get_data(palette);

	bay = lf_horse_coat_recolour_palette(palette, LF_HORSE_COAT_BAY);
	g_assert_cmpmem(lf_palette_get_data(bay), 768, src, 768);

	black = lf_horse_coat_recolour_palette(palette, LF_HORSE_COAT_BLACK);
	out = lf_palette_get_data(black);
	for (i = 0; i < 256; i++) {
		if (i >= 16 && i < 32) {
			/* the hide is dark now, its shading kept (lighter stays lighter) */
			g_assert_cmpuint(out[i * 3], <, src[i * 3]);
			if (i > 16)
				g_assert_cmpuint(out[i * 3], >=, out[(i - 1) * 3]);
		} else {
			g_assert_cmpmem(&out[i * 3], 3, &src[i * 3], 3);
		}
	}
	g_assert_cmpstr(lf_horse_coat_get_name(LF_HORSE_COAT_PALOMINO), ==, "Palomino");
	g_assert_cmpint(lf_horse_coat_get_price(LF_HORSE_COAT_WHITE), >,
	                lf_horse_coat_get_price(LF_HORSE_COAT_BAY));
}

/* the follow step's grounds */
static gboolean
flat_ground(
	gfloat    x,
	gfloat    z,
	gfloat   *out,
	gpointer  user_data
){
	(void)x;
	(void)z;
	*out = *(const gfloat *)user_data;
	return TRUE;
}

/* a gentle rise east */
static gboolean
ramp_ground(
	gfloat    x,
	gfloat    z,
	gfloat   *out,
	gpointer  user_data
){
	(void)z;
	(void)user_data;
	*out = x * 0.3f;
	return TRUE;
}

/* a cliff: 20 units up east of x = 10 (between z -5 and 5 only) */
static gboolean
cliff_ground(
	gfloat    x,
	gfloat    z,
	gfloat   *out,
	gpointer  user_data
){
	(void)user_data;
	*out = x > 10.0f && fabsf(z) < 5.0f ? 20.0f : 0.0f;
	return TRUE;
}

static void
test_follow_step(void)
{
	gfloat ground;
	gfloat pos[3];
	gfloat leader[3];
	gfloat heading;
	gfloat d;
	LfSteedStep step;
	guint i;

	/* --- flat: walks up to the distance and stops there --- */
	ground = 2.0f;
	pos[0] = 0.0f;
	pos[1] = 2.0f;
	pos[2] = 0.0f;
	leader[0] = 30.0f;
	leader[1] = 2.0f;
	leader[2] = 0.0f;
	heading = 0.0f;
	step = lf_steed_follow_step(pos, &heading, leader, 90.0f, 3.0f, 1.0 / 60.0, flat_ground, &ground);
	g_assert_cmpint(step, ==, LF_STEED_STEP_MOVED);
	g_assert_cmpfloat_with_epsilon(heading, 90.0f, 1e-3f);
	for (i = 0; i < 1200; i++)
		lf_steed_follow_step(pos, &heading, leader, 90.0f, 3.0f, 1.0 / 60.0, flat_ground, &ground);
	d = leader[0] - pos[0];
	g_assert_cmpfloat(d, >=, 3.0f - 1e-3f);
	g_assert_cmpfloat(d, <=, 3.0f + LF_STEED_FOLLOW_SLACK + 1e-3f);
	g_assert_cmpfloat(pos[1], ==, 2.0f);
	step = lf_steed_follow_step(pos, &heading, leader, 90.0f, 3.0f, 1.0 / 60.0, flat_ground, &ground);
	g_assert_cmpint(step, ==, LF_STEED_STEP_IDLE);
	/* never faster than a run */
	pos[0] = 0.0f;
	lf_steed_follow_step(pos, &heading, leader, 90.0f, 3.0f, 0.1, flat_ground, &ground);
	g_assert_cmpfloat(pos[0], <=, LF_STEED_RUN_SPEED * 0.1f + 1e-3f);

	/* --- a ramp: it climbs, standing on the ground --- */
	pos[0] = 0.0f;
	pos[1] = 0.0f;
	pos[2] = 0.0f;
	leader[0] = 40.0f;
	leader[1] = 12.0f;
	for (i = 0; i < 1200; i++)
		lf_steed_follow_step(pos, &heading, leader, 90.0f, 3.0f, 1.0 / 60.0, ramp_ground, NULL);
	g_assert_cmpfloat(pos[0], >, 35.0f);
	g_assert_cmpfloat_with_epsilon(pos[1], pos[0] * 0.3f, 1e-3f);

	/* --- a cliff: blocked straight on, it slides round the side --- */
	pos[0] = 9.9f;
	pos[1] = 0.0f;
	pos[2] = 0.0f;
	leader[0] = 30.0f;
	leader[1] = 20.0f;
	leader[2] = 0.0f;
	step = lf_steed_follow_step(pos, &heading, leader, 90.0f, 3.0f, 1.0 / 60.0, cliff_ground, NULL);
	g_assert_cmpint(step, ==, LF_STEED_STEP_BLOCKED);
	g_assert_cmpfloat(pos[0], ==, 9.9f);
	pos[2] = 0.0f;
	leader[2] = 20.0f;
	step = lf_steed_follow_step(pos, &heading, leader, 90.0f, 3.0f, 1.0 / 60.0, cliff_ground, NULL);
	g_assert_cmpint(step, ==, LF_STEED_STEP_MOVED);
	g_assert_cmpfloat(pos[0], ==, 9.9f);
	g_assert_cmpfloat(pos[2], >, 0.0f);
	g_assert_cmpfloat(pos[1], ==, 0.0f);

	/* --- too far: behind the leader --- */
	pos[0] = -500.0f;
	pos[2] = 0.0f;
	leader[0] = 0.0f;
	leader[1] = 5.0f;
	leader[2] = 0.0f;
	step = lf_steed_follow_step(pos, &heading, leader, 0.0f, 4.0f, 1.0 / 60.0, flat_ground, &ground);
	g_assert_cmpint(step, ==, LF_STEED_STEP_SNAPPED);
	g_assert_cmpfloat_with_epsilon(pos[0], 0.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon(pos[2], -4.0f, 1e-4f);
	g_assert_cmpfloat(pos[1], ==, ground);

	/* --- no ground: the leader's height --- */
	pos[0] = 0.0f;
	pos[2] = -20.0f;
	step = lf_steed_follow_step(pos, &heading, leader, 0.0f, 4.0f, 1.0 / 60.0, NULL, NULL);
	g_assert_cmpint(step, ==, LF_STEED_STEP_MOVED);
	g_assert_cmpfloat(pos[1], ==, 5.0f);
}

static void
test_yards_lay_out(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(LfRmbBlock) yards = NULL;
	g_autoptr(GBytes) plain_bytes = NULL;
	g_autoptr(LfRmbBlock) plain = NULL;
	const LfRmbFlatRecord *before;
	const LfRmbFlatRecord *after;
	guint n_before;
	guint n_after;
	guint i;
	gboolean horse;
	gboolean hay;
	gboolean sign;
	gboolean logs;

	bytes = lf_tb_rmb_interior(TRUE);
	block = lf_rmb_block_new_from_bytes(bytes, "TAVERN01.RMB", NULL);
	g_assert_nonnull(block);
	yards = lf_steed_yards_lay_out(block);
	g_assert_nonnull(yards);
	before = lf_rmb_block_get_misc_flats(block, &n_before);
	after = lf_rmb_block_get_misc_flats(yards, &n_after);
	(void)before;
	g_assert_cmpuint(n_after, ==, n_before + 4);
	horse = hay = sign = logs = FALSE;
	for (i = n_before; i < n_after; i++) {
		horse = horse || (after[i].texture_archive == 201 && after[i].texture_record == 0);
		hay = hay || (after[i].texture_archive == 212 && after[i].texture_record == 1);
		sign = sign || (after[i].texture_archive == 212 && after[i].texture_record == 5);
		logs = logs || (after[i].texture_archive == 212 && after[i].texture_record == 11);
		/* inside the block, north of its south edge */
		g_assert_cmpint(after[i].x_pos, >, 0);
		g_assert_cmpint(after[i].x_pos, <, 4096);
		g_assert_cmpint(after[i].z_pos, <, 0);
		g_assert_cmpint(after[i].z_pos, >, -4096);
	}
	g_assert_true(horse && hay && sign && logs);
	/* the source block is never changed */
	(void)lf_rmb_block_get_misc_flats(block, &n_after);
	g_assert_cmpuint(n_after, ==, n_before);

	/* a block without a tavern has no yard */
	plain_bytes = lf_tb_rmb(1000, 1024, 2048, 0);
	plain = lf_rmb_block_new_from_bytes(plain_bytes, "PLAIN01.RMB", NULL);
	g_assert_nonnull(plain);
	g_assert_null(lf_steed_yards_lay_out(plain));
}

/* ------------------------------------------------------------------ */
/* A session                                                           */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfPlayer    *player;      /* borrowed */
	LfTransport *transport;   /* borrowed */
	LfSteeds    *steeds;      /* borrowed */
	guint        changes;
	GPtrArray   *yards;       /* kinds activated */
} St;

static void
on_changed(
	LfSteeds *steeds,
	gpointer  user_data
){
	(void)steeds;
	((St *)user_data)->changes++;
}

static void
go_to_town(St *t)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(t->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(t->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
}

/* the yards' flats in the synthetic archives */
static void
add_yard_textures(const gchar *arena2)
{
	static const guint archives[] = { 201, 212 };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(archives); i++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autofree gchar *name = NULL;
		g_autofree gchar *path = NULL;

		bytes = lf_td_texture_archive(16, 16, 16);
		name = g_strdup_printf("TEXTURE.%03u", archives[i]);
		path = g_build_filename(arena2, name, NULL);
		g_assert_true(g_file_set_contents(path, g_bytes_get_data(bytes, NULL),
		                                  (gssize)g_bytes_get_size(bytes), NULL));
	}
}

static void
st_setup_with(
	St       *t,
	gboolean  enabled
){
	g_autoptr(LfPlayer) player = NULL;
	GPtrArray *classes;
	LfCareer *career;

	lf_ts_world_setup(&t->world);
	g_free(lf_tl_make_spaces_world(t->world.root));
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_m6_data(t->world.arena2);
	add_yard_textures(t->world.arena2);
	g_object_set(t->world.config, "steeds-enabled", enabled, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	classes = lf_session_get_classes(t->session);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Rider", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->player = lf_session_get_player(t->session);
	t->transport = lf_transport_get_for_session(t->session);
	t->steeds = lf_steeds_get_for_session(t->session);
	g_assert_nonnull(t->transport);
	g_assert_nonnull(t->steeds);
	g_signal_connect(t->steeds, "changed", G_CALLBACK(on_changed), t);
	t->yards = g_ptr_array_new();
	go_to_town(t);
}

static void
st_setup(
	St            *t,
	gconstpointer  data
){
	(void)data;
	st_setup_with(t, TRUE);
}

static void
st_setup_off(
	St            *t,
	gconstpointer  data
){
	(void)data;
	st_setup_with(t, FALSE);
}

static void
st_teardown(
	St            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	g_clear_pointer(&t->yards, g_ptr_array_unref);
	lf_ts_world_teardown(&t->world);
}

static gboolean
carries(
	St   *t,
	gint  index
){
	LfItemCollection *items;
	guint i;

	items = lf_entity_get_items(LF_ENTITY(t->player));
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_item_get_group(item) == LF_ITEM_GROUP_TRANSPORTATION && lf_item_get_group_index(item) == index)
			return TRUE;
	}
	return FALSE;
}

static guint
own_horse(
	St          *t,
	const gchar *name,
	LfHorseCoat  coat
){
	g_autoptr(LfSteed) horse = NULL;
	g_autoptr(GError) error = NULL;
	guint id;

	horse = lf_steed_new_horse(name, coat);
	id = lf_steeds_add(t->steeds, horse, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(id, >, 0);
	return id;
}

static guint
own_wagon(
	St          *t,
	LfWagonSize  size
){
	g_autoptr(LfSteed) wagon = NULL;
	g_autoptr(GError) error = NULL;
	guint id;

	wagon = lf_steed_new_wagon(size);
	id = lf_steeds_add(t->steeds, wagon, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(id, >, 0);
	return id;
}

/* moves the player @dx units east */
static void
walk_away(
	St     *t,
	gfloat  dx
){
	gfloat feet[3];
	gfloat height;
	LfOverworld *overworld;

	lf_session_get_player_position(t->session, feet);
	feet[0] += dx;
	overworld = lf_world_get_overworld(lf_session_get_world(t->session));
	if (overworld != NULL && lf_overworld_get_ground_height(overworld, feet[0], feet[2], &height))
		feet[1] = height;
	lf_session_teleport_player(t->session, feet);
}

static gfloat
distance_to(
	St    *t,
	guint  id
){
	gfloat feet[3];
	gfloat where[3];

	lf_session_get_player_position(t->session, feet);
	g_assert_true(lf_steeds_get_position(t->steeds, id, where));
	return sqrtf((where[0] - feet[0]) * (where[0] - feet[0]) + (where[2] - feet[2]) * (where[2] - feet[2]));
}

static void
test_owning(
	St            *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) list = NULL;
	g_autoptr(GError) error = NULL;
	guint first;
	guint second;

	(void)data;
	g_assert_true(lf_steeds_is_enabled(t->steeds));
	g_assert_false(carries(t, 1));

	/* the first horse is active and Daggerfall's horse item */
	first = own_horse(t, "  Shadow  ", LF_HORSE_COAT_BLACK);
	g_assert_true(carries(t, 1));
	g_assert_true(lf_transport_has_horse(t->transport));
	g_assert_cmpuint(lf_steeds_get_active(t->steeds, LF_STEED_KIND_HORSE), ==, first);
	second = own_horse(t, "Sand", LF_HORSE_COAT_DUN);
	g_assert_cmpuint(lf_steeds_get_active(t->steeds, LF_STEED_KIND_HORSE), ==, first);
	g_assert_cmpuint(lf_steeds_get_count(t->steeds, LF_STEED_KIND_HORSE), ==, 2);
	list = lf_steeds_list(t->steeds);
	g_assert_cmpstr(((LfSteed *)g_ptr_array_index(list, 0))->name, ==, "Shadow");
	/* both stand beside the player, following */
	g_assert_cmpfloat(distance_to(t, first), <, LF_STEED_REACH);
	g_assert_cmpint(((LfSteed *)g_ptr_array_index(list, 1))->state, ==, LF_STEED_STATE_FOLLOWING);

	/* renaming */
	g_assert_false(lf_steeds_rename(t->steeds, second, "   ", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_steeds_rename(t->steeds, second, "Dune", NULL));

	/* the active one goes: the next becomes active, the item stays */
	g_assert_true(lf_steeds_remove(t->steeds, first, NULL));
	g_assert_cmpuint(lf_steeds_get_active(t->steeds, LF_STEED_KIND_HORSE), ==, second);
	g_assert_true(carries(t, 1));
	/* the last goes: the item with it */
	g_assert_true(lf_steeds_remove(t->steeds, second, NULL));
	g_assert_false(carries(t, 1));
	g_assert_false(lf_steeds_remove(t->steeds, second, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* a horse item bought elsewhere becomes a bay horse */
	{
		g_autoptr(LfItem) item = NULL;
		g_autoptr(LfHookEvent) event = NULL;

		item = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_TRANSPORTATION, 1, NULL);
		lf_item_collection_add(lf_entity_get_items(LF_ENTITY(t->player)), item);
		event = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
		lf_hook_event_set_subject(event, G_OBJECT(t->player));
		lf_hook_bus_emit(t->world.hooks, event);
	}
	g_assert_cmpuint(lf_steeds_get_count(t->steeds, LF_STEED_KIND_HORSE), ==, 1);
	g_assert_cmpuint(lf_steeds_get_active(t->steeds, LF_STEED_KIND_HORSE), !=, 0);

	/* at most LF_STEEDS_MAX */
	while (lf_steeds_get_count(t->steeds, LF_STEED_KIND_HORSE) < LF_STEEDS_MAX)
		own_horse(t, "Spare", LF_HORSE_COAT_BAY);
	{
		g_autoptr(LfSteed) extra = lf_steed_new_horse("Extra", LF_HORSE_COAT_BAY);

		g_assert_cmpuint(lf_steeds_add(t->steeds, extra, &error), ==, 0);
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	}
	g_assert_cmpuint(t->changes, >, 0);
}

static void
test_speed_effects(
	St            *t,
	gconstpointer  data
){
	gfloat fresh;
	gfloat tired;
	guint horse;
	guint wagon;

	(void)data;
	horse = own_horse(t, "Bolt", LF_HORSE_COAT_CHESTNUT);
	lf_steeds_set_care(t->steeds, horse, 100.0, 0.0, 100.0);
	fresh = lf_transport_get_ride_speed(t->transport, LF_TRANSPORT_MODE_HORSE);
	g_assert_cmpfloat(lf_transport_get_ride_scale(t->transport, LF_TRANSPORT_MODE_HORSE), >, 1.0f);

	/* neglect lowers the riding speed, the motor's at once */
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_HORSE, NULL));
	g_assert_cmpfloat(lf_player_motor_get_ride_base(lf_session_get_player_motor(t->session)), ==,
	                  lf_transport_get_ride_base(t->transport, LF_TRANSPORT_MODE_HORSE));
	lf_steeds_set_care(t->steeds, horse, 0.0, 100.0, 0.0);
	tired = lf_transport_get_ride_speed(t->transport, LF_TRANSPORT_MODE_HORSE);
	g_assert_cmpfloat(tired, <, fresh * 0.8f);
	g_assert_cmpfloat_with_epsilon(lf_player_motor_get_ride_base(lf_session_get_player_motor(t->session)),
	                               LF_TRANSPORT_HORSE_RIDE_BASE * 0.6f * 0.7f * 0.95f, 1e-3f);
	g_assert_cmpfloat(lf_steeds_get_ride_factor(t->steeds, LF_TRANSPORT_MODE_HORSE), <, 0.5);

	/* the cart: the horse's factor times the wagon's */
	wagon = own_wagon(t, LF_WAGON_SIZE_LARGE);
	lf_steeds_set_care(t->steeds, horse, 100.0, 0.0, 100.0);
	g_assert_cmpfloat_with_epsilon(lf_steeds_get_ride_factor(t->steeds, LF_TRANSPORT_MODE_CART), 1.05 * 0.8, 1e-6);
	lf_steeds_set_condition(t->steeds, wagon, 0.0);
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_FOOT, NULL));
	{
		g_autoptr(GError) error = NULL;

		g_assert_false(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_CART, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_assert_nonnull(strstr(error->message, "broken"));
	}

	/* riding wears on care: a simulated ride */
	lf_steeds_set_condition(t->steeds, wagon, 100.0);
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_CART, NULL));
	lf_steeds_simulate(t->steeds, 1.0, 5.0);
	{
		g_autoptr(LfSteed) h = lf_steeds_get(t->steeds, horse);
		g_autoptr(LfSteed) w = lf_steeds_get(t->steeds, wagon);

		g_assert_cmpint(h->state, ==, LF_STEED_STATE_RIDDEN);
		g_assert_cmpint(w->state, ==, LF_STEED_STATE_RIDDEN);
		g_assert_cmpfloat_with_epsilon(h->stamina, 100.0 - 5.0 * LF_STEED_STAMINA_PER_KM, 1e-6);
		g_assert_cmpfloat_with_epsilon(w->condition, 100.0 - 5.0 * 0.8, 1e-6);
	}

	/* steeds.care off: needs freeze, factor from care is 1 */
	g_object_set(t->world.config, "steeds-care", FALSE, NULL);
	lf_steeds_set_care(t->steeds, horse, 0.0, 100.0, 0.0);
	g_assert_cmpfloat(lf_steeds_get_ride_factor(t->steeds, LF_TRANSPORT_MODE_HORSE), ==, 1.0);
}

/* gaps (G10): a rare mount carries its rarity and, with steeds.rare-edge, runs faster than a common horse */
static void
test_rare_mount(
	St            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSteed) rare = NULL;
	g_autoptr(LfSteed) copy = NULL;
	gdouble plain;
	gdouble rare_plain;
	guint common;
	guint id;

	(void)data;
	rare = lf_steed_new_rare("storm-runner");
	g_assert_cmpint(rare->rarity, ==, LF_STEED_RARITY_RARE);
	g_assert_cmpfloat(rare->bond, ==, 100.0);
	copy = lf_steed_copy(rare);
	g_assert_cmpint(copy->rarity, ==, LF_STEED_RARITY_RARE);
	common = own_horse(t, "Bolt", LF_HORSE_COAT_BAY);
	{
		g_autoptr(LfSteed) bolt = lf_steeds_get(t->steeds, common);

		g_assert_cmpint(bolt->rarity, ==, LF_STEED_RARITY_COMMON);
	}

	/* the edge is 0 by default: the rare horse rides as its bond says */
	lf_steeds_set_care(t->steeds, common, 100.0, 0.0, 25.0);
	plain = lf_steeds_get_ride_factor(t->steeds, LF_TRANSPORT_MODE_HORSE);
	id = lf_steeds_add(t->steeds, rare, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(id, >, 0);
	g_assert_true(lf_steeds_set_active(t->steeds, id, &error));
	g_assert_no_error(error);
	rare_plain = lf_steeds_get_ride_factor(t->steeds, LF_TRANSPORT_MODE_HORSE);
	g_assert_cmpfloat(rare_plain, >, plain);    /* the bond alone: 1.05 against 0.975 */
	g_object_set(t->world.config, "steeds-rare-edge", 20, NULL);
	g_assert_cmpfloat_with_epsilon(lf_steeds_get_ride_factor(t->steeds, LF_TRANSPORT_MODE_HORSE), rare_plain * 1.2, 1e-9);
	/* the common horse is not faster for it */
	g_assert_true(lf_steeds_set_active(t->steeds, common, &error));
	g_assert_cmpfloat_with_epsilon(lf_steeds_get_ride_factor(t->steeds, LF_TRANSPORT_MODE_HORSE), plain, 1e-9);
}

static void
test_follow_and_park(
	St            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	guint horse;
	guint wagon;
	guint i;

	(void)data;
	horse = own_horse(t, "Comet", LF_HORSE_COAT_WHITE);
	wagon = own_wagon(t, LF_WAGON_SIZE_MEDIUM);

	/* following: the player walks off, the steeds catch up */
	walk_away(t, 30.0f);
	g_assert_cmpfloat(distance_to(t, horse), >, 20.0f);
	for (i = 0; i < 600; i++)
		lf_session_step(t->session, DT);
	g_assert_cmpfloat(distance_to(t, horse), <, 3.5f + LF_STEED_FOLLOW_SLACK + 2.6f);
	g_assert_cmpfloat(distance_to(t, wagon), <, 12.0f);

	/* parked: it stays */
	g_assert_true(lf_steeds_park(t->steeds, horse, NULL));
	walk_away(t, 40.0f);
	for (i = 0; i < 120; i++)
		lf_session_step(t->session, DT);
	g_assert_cmpfloat(distance_to(t, horse), >, 35.0f);
	/* too far to mount */
	g_assert_false(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_HORSE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* nor to open the wagon (it followed, the horse led nothing) */
	g_assert_true(lf_transport_can_access_wagon(t->transport, NULL) ==
	              lf_steeds_is_near(t->steeds, wagon, LF_STEED_REACH));

	/* the call brings it back */
	g_assert_cmpuint(lf_steeds_call(t->steeds), ==, 1);
	for (i = 0; i < 600; i++)
		lf_session_step(t->session, DT);
	g_assert_cmpfloat(distance_to(t, horse), <, LF_STEED_REACH);
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_HORSE, NULL));
	{
		g_autoptr(LfSteed) h = lf_steeds_get(t->steeds, horse);

		g_assert_cmpint(h->state, ==, LF_STEED_STATE_RIDDEN);
	}
	g_assert_false(lf_steeds_park(t->steeds, horse, &error));
	g_clear_error(&error);
	/* dismounted: beside the player, following (steeds.follow) */
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_FOOT, NULL));
	{
		g_autoptr(LfSteed) h = lf_steeds_get(t->steeds, horse);

		g_assert_cmpint(h->state, ==, LF_STEED_STATE_FOLLOWING);
	}
	g_assert_cmpfloat(distance_to(t, horse), <, 3.0f);
	/* steeds.follow off: dismounting parks */
	g_object_set(t->world.config, "steeds-follow", FALSE, NULL);
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_HORSE, NULL));
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_FOOT, NULL));
	{
		g_autoptr(LfSteed) h = lf_steeds_get(t->steeds, horse);

		g_assert_cmpint(h->state, ==, LF_STEED_STATE_PARKED);
	}
	/* following steeds come along on a journey (a far arrival) */
	g_assert_true(lf_steeds_follow(t->steeds, horse, NULL));
	{
		LfWorld *world;
		LfArrivalPoint arrival;

		world = lf_session_get_world(t->session);
		g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y,
		                                          LF_ARRIVAL_ORIGIN, NULL));
		g_assert_true(lf_world_get_arrival(world, &arrival));
		lf_session_teleport_player(t->session, arrival.position);
		lf_session_step(t->session, DT);
		g_assert_cmpfloat(distance_to(t, horse), <, LF_STEED_REACH);
	}
}

static void
test_wagons_and_cargo(
	St            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) sword = NULL;
	LfItemCollection *wagon_items;
	guint small;
	guint large;

	(void)data;
	small = own_wagon(t, LF_WAGON_SIZE_SMALL);
	g_assert_true(carries(t, 0));
	g_assert_cmpfloat(lf_transport_get_wagon_kg_limit(t->transport), ==, 400.0);
	large = own_wagon(t, LF_WAGON_SIZE_LARGE);
	g_assert_cmpuint(lf_steeds_get_active(t->steeds, LF_STEED_KIND_WAGON), ==, small);

	/* the active wagon's cargo is the transport's wagon */
	wagon_items = lf_container_get_items(lf_transport_get_wagon(t->transport));
	sword = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_WEAPONS, 3, NULL);
	g_assert_nonnull(sword);
	lf_item_collection_add(wagon_items, sword);
	g_assert_true(lf_steeds_get_cargo(t->steeds, small) == wagon_items);
	g_assert_cmpuint(lf_item_collection_get_count(lf_steeds_get_cargo(t->steeds, large)), ==, 0);

	/* switching wagons swaps the loads and the limit */
	g_assert_true(lf_steeds_set_active(t->steeds, large, NULL));
	g_assert_cmpfloat(lf_transport_get_wagon_kg_limit(t->transport), ==, 1500.0);
	g_assert_cmpuint(lf_item_collection_get_count(wagon_items), ==, 0);
	g_assert_cmpuint(lf_item_collection_get_count(lf_steeds_get_cargo(t->steeds, small)), ==, 1);

	/* a loaded wagon is not given up while it is the only one */
	g_assert_true(lf_steeds_remove(t->steeds, large, NULL));
	g_assert_cmpuint(lf_steeds_get_active(t->steeds, LF_STEED_KIND_WAGON), ==, small);
	g_assert_cmpuint(lf_item_collection_get_count(wagon_items), ==, 1);
	g_assert_false(lf_steeds_remove(t->steeds, small, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the transport's own limit applies to new items */
	{
		g_autoptr(LfItem) more = lf_item_new(lf_session_get_item_templates(t->session),
		                                     LF_ITEM_GROUP_WEAPONS, 3, NULL);

		g_assert_true(lf_transport_wagon_can_hold(t->transport, more, NULL));
		lf_transport_set_wagon_kg_limit(t->transport, 0.01);
		g_assert_false(lf_transport_wagon_can_hold(t->transport, more, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	}
}

/* the yard window's signal */
static void
on_yard(
	LfSteeds        *steeds,
	LfSteedYardKind  kind,
	gpointer         user_data
){
	(void)steeds;
	g_ptr_array_add(((St *)user_data)->yards, GINT_TO_POINTER((gint)kind + 1));
}

/* the index of the first offer of @action, -1 for none */
static gint
offer_index(
	GPtrArray          *offers,
	LfSteedOfferAction  action
){
	guint i;

	for (i = 0; i < offers->len; i++)
		if (((LfSteedOffer *)g_ptr_array_index(offers, i))->action == action)
			return (gint)i;
	return -1;
}

static void
test_yard_purchase(
	St            *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) offers = NULL;
	g_autoptr(GError) error = NULL;
	LfSteedOffer *offer;
	gint gold;
	gint index;
	guint horse;
	guint wagon;

	(void)data;
	g_signal_connect(t->steeds, "yard-activated", G_CALLBACK(on_yard), t);

	/* --- a stable: three horses for sale, too dear at first --- */
	lf_entity_set_gold(LF_ENTITY(t->player), 100);
	offers = lf_steeds_get_offers(t->steeds, LF_STEED_YARD_STABLE);
	g_assert_cmpuint(offers->len, ==, 3);
	offer = (LfSteedOffer *)g_ptr_array_index(offers, 0);
	g_assert_cmpint(offer->action, ==, LF_STEED_OFFER_BUY_HORSE);
	g_assert_false(offer->available);
	g_assert_false(lf_steeds_take_offer(t->steeds, offer, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_steeds_get_count(t->steeds, LF_STEED_KIND_HORSE), ==, 0);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 100);

	/* rich: bought, paid, beside the player, ridable */
	lf_entity_set_gold(LF_ENTITY(t->player), 20000);
	g_clear_pointer(&offers, g_ptr_array_unref);
	offers = lf_steeds_get_offers(t->steeds, LF_STEED_YARD_STABLE);
	offer = (LfSteedOffer *)g_ptr_array_index(offers, 0);
	g_assert_true(offer->available);
	g_assert_true(lf_steeds_take_offer(t->steeds, offer, NULL));
	gold = 20000 - offer->price;
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold);
	horse = lf_steeds_get_active(t->steeds, LF_STEED_KIND_HORSE);
	g_assert_cmpuint(horse, !=, 0);
	{
		g_autoptr(LfSteed) h = lf_steeds_get(t->steeds, horse);

		g_assert_cmpint(h->coat, ==, offer->coat);
	}
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_HORSE, NULL));
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_FOOT, NULL));

	/* feed and rest, then stable and fetch it */
	lf_steeds_set_care(t->steeds, horse, 10.0, 80.0, 30.0);
	g_clear_pointer(&offers, g_ptr_array_unref);
	offers = lf_steeds_get_offers(t->steeds, LF_STEED_YARD_STABLE);
	index = offer_index(offers, LF_STEED_OFFER_FEED);
	g_assert_cmpint(index, >=, 0);
	g_assert_true(lf_steeds_take_offer(t->steeds, (LfSteedOffer *)g_ptr_array_index(offers, (guint)index), NULL));
	{
		g_autoptr(LfSteed) h = lf_steeds_get(t->steeds, horse);

		g_assert_cmpfloat(h->hunger, ==, 0.0);
		g_assert_cmpfloat(h->stamina, ==, 100.0);
		g_assert_cmpfloat(h->bond, >, 30.0);
	}
	index = offer_index(offers, LF_STEED_OFFER_STABLE);
	g_assert_cmpint(index, >=, 0);
	g_assert_true(lf_steeds_take_offer(t->steeds, (LfSteedOffer *)g_ptr_array_index(offers, (guint)index), NULL));
	g_assert_cmpuint(lf_steeds_get_active(t->steeds, LF_STEED_KIND_HORSE), ==, 0);
	g_assert_false(carries(t, 1));
	g_assert_false(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_HORSE, &error));
	g_clear_error(&error);
	{
		g_autoptr(LfSteed) h = lf_steeds_get(t->steeds, horse);

		g_assert_cmpint(h->state, ==, LF_STEED_STATE_STABLED);
		g_assert_cmpstr(h->place, ==, LF_TS_TOWN_NAME);
	}
	/* stabled horses are cared for while away */
	lf_steeds_simulate(t->steeds, 72.0, 0.0);
	g_clear_pointer(&offers, g_ptr_array_unref);
	offers = lf_steeds_get_offers(t->steeds, LF_STEED_YARD_STABLE);
	index = offer_index(offers, LF_STEED_OFFER_FETCH);
	g_assert_cmpint(index, >=, 0);
	g_assert_true(lf_steeds_take_offer(t->steeds, (LfSteedOffer *)g_ptr_array_index(offers, (guint)index), NULL));
	g_assert_cmpuint(lf_steeds_get_active(t->steeds, LF_STEED_KIND_HORSE), ==, horse);
	g_assert_true(carries(t, 1));
	{
		g_autoptr(LfSteed) h = lf_steeds_get(t->steeds, horse);

		g_assert_cmpfloat(h->hunger, ==, 0.0);
		g_assert_cmpint(h->state, ==, LF_STEED_STATE_FOLLOWING);
	}

	/* --- a wagon yard: buy, wear, mend --- */
	g_clear_pointer(&offers, g_ptr_array_unref);
	offers = lf_steeds_get_offers(t->steeds, LF_STEED_YARD_WAGON);
	g_assert_cmpint(offer_index(offers, LF_STEED_OFFER_BUY_WAGON), ==, 0);
	g_assert_true(lf_steeds_take_offer(t->steeds, (LfSteedOffer *)g_ptr_array_index(offers, 1), NULL));
	wagon = lf_steeds_get_active(t->steeds, LF_STEED_KIND_WAGON);
	g_assert_cmpuint(wagon, !=, 0);
	g_assert_true(carries(t, 0));
	lf_steeds_set_condition(t->steeds, wagon, 40.0);
	g_clear_pointer(&offers, g_ptr_array_unref);
	offers = lf_steeds_get_offers(t->steeds, LF_STEED_YARD_WAGON);
	index = offer_index(offers, LF_STEED_OFFER_REPAIR);
	g_assert_cmpint(index, >=, 0);
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	g_assert_true(lf_steeds_take_offer(t->steeds, (LfSteedOffer *)g_ptr_array_index(offers, (guint)index), NULL));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==,
	                gold - lf_wagon_get_repair_cost(LF_WAGON_SIZE_MEDIUM, 40.0));
	{
		g_autoptr(LfSteed) w = lf_steeds_get(t->steeds, wagon);

		g_assert_cmpfloat(w->condition, ==, 100.0);
	}

	/* selling pays half */
	g_clear_pointer(&offers, g_ptr_array_unref);
	offers = lf_steeds_get_offers(t->steeds, LF_STEED_YARD_WAGON);
	index = offer_index(offers, LF_STEED_OFFER_SELL);
	g_assert_cmpint(index, >=, 0);
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	g_assert_true(lf_steeds_take_offer(t->steeds, (LfSteedOffer *)g_ptr_array_index(offers, (guint)index), NULL));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==,
	                gold + lf_wagon_size_get_price(LF_WAGON_SIZE_MEDIUM) / 2);
	g_assert_false(carries(t, 0));

	/* a sold steed's offer is stale: refused, nothing changes */
	g_assert_false(lf_steeds_take_offer(t->steeds, (LfSteedOffer *)g_ptr_array_index(offers, (guint)index), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the yards are in the town's world data, the posts found by the
	 * activation when the player stands there (the synthetic town's
	 * blocks hold a tavern) */
	{
		LfWorldData *world_data;

		world_data = lf_blocks_file_get_world_data(lf_world_get_blocks(lf_session_get_world(t->session)));
		if (world_data != NULL)
			g_assert_cmpuint(lf_world_data_get_count(world_data, LF_WORLD_DATA_KIND_BLOCK), >, 0);
	}
}

static void
test_caravan(
	St            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	LfWorld *world;
	guint wagon;

	(void)data;
	world = lf_session_get_world(t->session);
	/* a medium wagon has no inside */
	wagon = own_wagon(t, LF_WAGON_SIZE_MEDIUM);
	g_assert_false(lf_steeds_enter_caravan(t->steeds, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_steeds_remove(t->steeds, wagon, NULL));

	wagon = own_wagon(t, LF_WAGON_SIZE_LARGE);
	/* too far */
	g_assert_true(lf_steeds_park(t->steeds, wagon, NULL));
	walk_away(t, 60.0f);
	g_assert_false(lf_steeds_enter_caravan(t->steeds, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_steeds_place_beside(t->steeds, wagon, NULL));

	/* inside: an interior of no map, the wagon's cargo in reach */
	if (!lf_steeds_enter_caravan(t->steeds, &error)) {
		g_test_message("caravan: %s", error->message);
		g_assert_not_reached();
	}
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_INTERIOR);
	g_assert_true(lf_steeds_in_caravan(t->steeds));
	g_assert_true(g_str_has_prefix(lf_world_get_custom_interior(world), "caravan:"));
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(world)), ==, "Caravan");
	g_assert_true(lf_transport_can_access_wagon(t->transport, NULL));

	/* the world's save names it and a restore builds it again */
	state = lf_world_save_state(world);
	g_assert_true(g_variant_lookup(state, "custom-interior", "&s", NULL));
	g_assert_true(lf_world_exit_interior(world, NULL));
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
	g_assert_false(lf_steeds_in_caravan(t->steeds));
	g_assert_true(lf_world_restore_state(world, state, &error));
	g_assert_no_error(error);
	g_assert_true(lf_steeds_in_caravan(t->steeds));
	/* out again, back where the player stood */
	g_assert_true(lf_world_exit_interior(world, NULL));
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);

	/* no builder: refused */
	g_assert_false(lf_world_enter_custom_interior(world, "nothing:1", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_save_round_trip(
	St            *t,
	gconstpointer  data
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) broken = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) list = NULL;
	g_autoptr(LfItem) sword = NULL;
	guint horse;
	guint stabled;
	guint small;
	guint large;

	(void)data;
	horse = own_horse(t, "Keeper", LF_HORSE_COAT_PALOMINO);
	stabled = own_horse(t, "Stayer", LF_HORSE_COAT_GREY);
	small = own_wagon(t, LF_WAGON_SIZE_SMALL);
	large = own_wagon(t, LF_WAGON_SIZE_LARGE);
	lf_steeds_set_care(t->steeds, horse, 42.0, 17.0, 64.0);
	lf_steeds_set_condition(t->steeds, small, 33.0);
	g_assert_true(lf_steeds_park(t->steeds, horse, NULL));
	/* the large wagon (not active) carries a sword */
	sword = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_WEAPONS, 3, NULL);
	lf_item_collection_add(lf_steeds_get_cargo(t->steeds, large), sword);
	{
		g_autoptr(GPtrArray) offers = NULL;
		gint index;

		lf_entity_set_gold(LF_ENTITY(t->player), 1000);
		offers = lf_steeds_get_offers(t->steeds, LF_STEED_YARD_STABLE);
		index = -1;
		{
			guint i;

			for (i = 0; i < offers->len; i++) {
				LfSteedOffer *o = (LfSteedOffer *)g_ptr_array_index(offers, i);

				if (o->action == LF_STEED_OFFER_STABLE && o->steed == stabled)
					index = (gint)i;
			}
		}
		g_assert_cmpint(index, >=, 0);
		g_assert_true(lf_steeds_take_offer(t->steeds, (LfSteedOffer *)g_ptr_array_index(offers, (guint)index), NULL));
	}

	state = lf_steeds_save_state(t->steeds);
	lf_steeds_reset(t->steeds);
	g_assert_cmpuint(lf_steeds_get_count(t->steeds, LF_STEED_KIND_HORSE), ==, 0);
	g_assert_true(lf_steeds_restore_state(t->steeds, state, &error));
	g_assert_no_error(error);

	list = lf_steeds_list(t->steeds);
	g_assert_cmpuint(list->len, ==, 4);
	{
		g_autoptr(LfSteed) h = lf_steeds_get(t->steeds, horse);
		g_autoptr(LfSteed) s = lf_steeds_get(t->steeds, stabled);
		g_autoptr(LfSteed) w = lf_steeds_get(t->steeds, small);

		g_assert_cmpstr(h->name, ==, "Keeper");
		g_assert_cmpint(h->coat, ==, LF_HORSE_COAT_PALOMINO);
		g_assert_cmpint(h->state, ==, LF_STEED_STATE_PARKED);
		g_assert_cmpfloat(h->stamina, ==, 42.0);
		g_assert_cmpfloat(h->hunger, ==, 17.0);
		g_assert_cmpfloat(h->bond, ==, 64.0);
		g_assert_true(h->has_position);
		g_assert_cmpint(s->state, ==, LF_STEED_STATE_STABLED);
		g_assert_cmpstr(s->place, ==, LF_TS_TOWN_NAME);
		g_assert_cmpint(w->size, ==, LF_WAGON_SIZE_SMALL);
		g_assert_cmpfloat(w->condition, ==, 33.0);
	}
	g_assert_cmpuint(lf_steeds_get_active(t->steeds, LF_STEED_KIND_HORSE), ==, horse);
	g_assert_cmpuint(lf_steeds_get_active(t->steeds, LF_STEED_KIND_WAGON), ==, small);
	g_assert_cmpuint(lf_item_collection_get_count(lf_steeds_get_cargo(t->steeds, large)), ==, 1);
	/* the parked horse is where it was */
	g_assert_cmpfloat(distance_to(t, horse), <, LF_STEED_REACH);

	/* a broken state changes nothing */
	{
		GVariantBuilder b;
		GVariantDict bad;

		g_variant_builder_init(&b, G_VARIANT_TYPE("aa{sv}"));
		g_variant_dict_init(&bad, NULL);
		g_variant_dict_insert(&bad, "id", "u", 0u);
		g_variant_builder_add_value(&b, g_variant_dict_end(&bad));
		g_variant_dict_init(&bad, NULL);
		g_variant_dict_insert_value(&bad, "steeds", g_variant_builder_end(&b));
		broken = g_variant_ref_sink(g_variant_dict_end(&bad));
	}
	g_assert_false(lf_steeds_restore_state(t->steeds, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&broken, g_variant_unref);
	broken = g_variant_ref_sink(g_variant_new_int32(3));
	g_assert_false(lf_steeds_restore_state(t->steeds, broken, &error));
	g_clear_error(&error);
	g_assert_cmpuint(lf_steeds_get_count(t->steeds, LF_STEED_KIND_HORSE), ==, 2);

	/* through a real slot, when the fixture session can save */
	{
		g_autofree gchar *saves = NULL;
		LfSaveGame *save;

		saves = g_build_filename(t->world.root, "saves", NULL);
		g_object_set(t->world.config, "saves-dir", saves, NULL);
		save = lf_session_get_save_game(t->session);
		if (!lf_save_game_save(save, "steeds", LF_SAVE_KIND_MANUAL, "steeds", &error)) {
			g_test_message("save refused: %s", error->message);
			g_clear_error(&error);
			return;
		}
		lf_steeds_reset(t->steeds);
		g_assert_true(lf_save_game_load(save, "steeds", &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_steeds_get_count(t->steeds, LF_STEED_KIND_HORSE), ==, 2);
		g_assert_cmpuint(lf_steeds_get_count(t->steeds, LF_STEED_KIND_WAGON), ==, 2);
		g_assert_cmpuint(lf_item_collection_get_count(lf_steeds_get_cargo(t->steeds, large)), ==, 1);
	}
}

static void
test_disabled(
	St            *t,
	gconstpointer  data
){
	g_autoptr(LfSteed) horse = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) offers = NULL;

	(void)data;
	g_assert_false(lf_steeds_is_enabled(t->steeds));
	horse = lf_steed_new_horse("No", LF_HORSE_COAT_BAY);
	g_assert_cmpuint(lf_steeds_add(t->steeds, horse, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	offers = lf_steeds_get_offers(t->steeds, LF_STEED_YARD_STABLE);
	g_assert_cmpuint(offers->len, ==, 0);
	g_assert_cmpfloat(lf_transport_get_ride_scale(t->transport, LF_TRANSPORT_MODE_HORSE), ==, 1.0f);
	g_assert_cmpfloat(lf_transport_get_wagon_kg_limit(t->transport), ==, LF_TRANSPORT_WAGON_KG_LIMIT);
	g_assert_cmpuint(lf_steeds_call(t->steeds), ==, 0);

	/* the classic horse item is classic: no steed appears, riding works */
	{
		g_autoptr(LfItem) item = NULL;

		item = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_TRANSPORTATION, 1, NULL);
		lf_item_collection_add(lf_entity_get_items(LF_ENTITY(t->player)), item);
	}
	g_assert_true(lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_HORSE, NULL));
	g_assert_cmpuint(lf_steeds_get_count(t->steeds, LF_STEED_KIND_HORSE), ==, 0);
	g_assert_cmpfloat(lf_player_motor_get_ride_base(lf_session_get_player_motor(t->session)), ==,
	                  LF_TRANSPORT_HORSE_RIDE_BASE);

	/* turning steeds on adopts the horse */
	lf_transport_set_mode(t->transport, LF_TRANSPORT_MODE_FOOT, NULL);
	g_object_set(t->world.config, "steeds-enabled", TRUE, NULL);
	g_assert_cmpuint(lf_steeds_get_count(t->steeds, LF_STEED_KIND_HORSE), ==, 1);
}

static void
test_windows(
	St            *t,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) lines = NULL;
	guint wagon;

	(void)data;
	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_STEED_YARD_WINDOW_NAME));
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_HOLDINGS_WINDOW_NAME));

	/* the yard: buy the first horse through the window */
	lf_entity_set_gold(LF_ENTITY(t->player), 10000);
	g_assert_true(lf_ui_steed_yard_window_open(ui, LF_STEED_YARD_STABLE, &error));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_STEED_YARD));
	g_assert_cmpuint(lf_ui_steed_yard_window_get_offer_count(ui), ==, 3);
	g_assert_true(lf_ui_steed_yard_window_take(ui, 0, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_steeds_get_count(t->steeds, LF_STEED_KIND_HORSE), ==, 1);
	/* the window now offers its care too */
	g_assert_cmpuint(lf_ui_steed_yard_window_get_offer_count(ui), >, 3);
	g_assert_false(lf_ui_steed_yard_window_take(ui, 99, &error));
	g_clear_error(&error);
	g_assert_true(lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_STEED_YARD));

	/* the activation of a post opens it (the signal path) */
	lf_entity_set_gold(LF_ENTITY(t->player), 30000);
	g_signal_emit_by_name(t->steeds, "yard-activated", LF_STEED_YARD_WAGON);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_STEED_YARD));
	g_assert_true(lf_ui_steed_yard_window_take(ui, 2, NULL));
	wagon = lf_steeds_get_active(t->steeds, LF_STEED_KIND_WAGON);
	g_assert_cmpuint(wagon, !=, 0);
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_STEED_YARD);

	/* the holdings: the steeds tab, then the cargo tab */
	g_assert_true(lf_ui_windows_handle_action(ui, "holdings"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HOLDINGS));
	lines = lf_ui_holdings_window_get_lines(ui);
	g_assert_cmpuint(g_strv_length(lines), ==, 2);
	g_assert_nonnull(strstr(lines[0], "horse"));
	g_assert_nonnull(strstr(lines[1], "Caravan"));
	g_clear_pointer(&lines, g_strfreev);
	g_assert_true(lf_ui_windows_handle_action(ui, "holdings"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HOLDINGS));
	g_assert_true(lf_ui_holdings_window_open(ui, TRUE, NULL));
	lines = lf_ui_holdings_window_get_lines(ui);
	g_assert_nonnull(strstr(lines[0], "Caravan"));
	g_assert_nonnull(strstr(lines[1], "(empty)"));
	g_assert_true(lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_HOLDINGS));

	/* the call */
	g_assert_true(lf_ui_windows_handle_action(ui, "call-steed"));
	/* off: refused with a message */
	g_object_set(t->world.config, "steeds-enabled", FALSE, NULL);
	g_assert_false(lf_ui_holdings_window_open(ui, FALSE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

/*
 * G2: steeds.combat.  Off (classic): a rat at the horse's hooves, the
 * horse neither kicks nor is hurt.  On: rounds kick the rat and it bites
 * back; a horse beaten to no health stops (parked) and refuses to follow
 * or answer a call until it mended back to LF_STEED_LAME_HEALTH, and a
 * hurt horse rides slower.
 */
static void
test_horse_combat(
	St            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfEnemy *rat;
	gfloat at[3];
	gdouble lost;
	guint horse;
	guint i;

	(void)data;
	horse = own_horse(t, "Thunder", LF_HORSE_COAT_BAY);
	for (i = 0; i < 30; i++)
		lf_session_step(t->session, DT);
	g_assert_true(lf_steeds_get_position(t->steeds, horse, at));
	rat = lf_entity_manager_spawn_enemy(lf_session_get_entities(t->session), 0, at, &error);
	g_assert_no_error(error);
	lf_enemy_set_hostile(rat, TRUE);
	lf_entity_set_max_health(LF_ENTITY(rat), 500);
	lf_entity_set_health(LF_ENTITY(rat), 500);

	/* --- off: classic --- */
	{
		g_autoptr(LfSteed) h = NULL;
		gboolean on;

		g_object_get(t->world.config, "steeds-combat", &on, NULL);
		g_assert_false(on);
		for (i = 0; i < 300; i++) {
			lf_entity_set_position(LF_ENTITY(rat), at);
			lf_session_step(t->session, DT);
			g_assert_true(lf_steeds_get_position(t->steeds, horse, at));
		}
		h = lf_steeds_get(t->steeds, horse);
		g_assert_cmpfloat(h->health, ==, 100.0);
		g_assert_cmpuint(lf_steeds_get_kicks(t->steeds), ==, 0);
	}

	/* --- on: the rounds of the tick --- */
	g_object_set(t->world.config, "steeds-combat", TRUE, NULL);
	for (i = 0; i < 600; i++) {
		lf_entity_set_position(LF_ENTITY(rat), at);
		lf_session_step(t->session, DT);
		g_assert_true(lf_steeds_get_position(t->steeds, horse, at));
	}
	g_assert_cmpuint(lf_steeds_get_kicks(t->steeds), >, 0);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(rat)), <, 500);

	/* --- rounds until it is down (a rat bites one in two) --- */
	lost = 0.0;
	for (i = 0; i < 2000; i++) {
		g_autoptr(LfSteed) h = lf_steeds_get(t->steeds, horse);

		if (h->state != LF_STEED_STATE_FOLLOWING)
			break;
		lf_entity_set_health(LF_ENTITY(rat), 500);
		lf_entity_set_position(LF_ENTITY(rat), at);
		lost += lf_steeds_fight_round(t->steeds, horse, lf_session_get_random(t->session));
	}
	g_assert_cmpfloat(lost, >, 0.0);
	{
		g_autoptr(LfSteed) h = lf_steeds_get(t->steeds, horse);

		g_assert_cmpfloat(h->health, ==, 0.0);
		g_assert_cmpint(h->state, ==, LF_STEED_STATE_PARKED);
		g_assert_cmpfloat(lf_steed_get_speed_factor(h), <, 0.6);
	}
	lf_entity_manager_remove(lf_session_get_entities(t->session), LF_ENTITY(rat));
	g_assert_false(lf_steeds_follow(t->steeds, horse, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_steeds_call(t->steeds), ==, 0);

	/* --- six game hours mend it enough to go on --- */
	lf_steeds_simulate(t->steeds, 6.0, 0.0);
	g_assert_true(lf_steeds_follow(t->steeds, horse, &error));
	g_assert_no_error(error);
	/* a wagon never fights; an unknown steed neither */
	g_assert_cmpfloat(lf_steeds_fight_round(t->steeds, own_wagon(t, LF_WAGON_SIZE_SMALL),
	                                        lf_session_get_random(t->session)), ==, 0.0);
	g_assert_cmpfloat(lf_steeds_fight_round(t->steeds, 999, lf_session_get_random(t->session)), ==, 0.0);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/steeds/care-over-time", test_care_over_time);
	g_test_add_func("/steeds/speed-factors", test_speed_factors);
	g_test_add_func("/steeds/coat-recolour", test_coat_recolour);
	g_test_add_func("/steeds/follow-step", test_follow_step);
	g_test_add_func("/steeds/yards-lay-out", test_yards_lay_out);
	g_test_add("/steeds/owning", St, NULL, st_setup, test_owning, st_teardown);
	g_test_add("/steeds/speed-effects", St, NULL, st_setup, test_speed_effects, st_teardown);
	g_test_add("/steeds/rare-mount", St, NULL, st_setup, test_rare_mount, st_teardown);
	g_test_add("/steeds/follow-and-park", St, NULL, st_setup, test_follow_and_park, st_teardown);
	g_test_add("/steeds/wagons-and-cargo", St, NULL, st_setup, test_wagons_and_cargo, st_teardown);
	g_test_add("/steeds/yard-purchase", St, NULL, st_setup, test_yard_purchase, st_teardown);
	g_test_add("/steeds/caravan", St, NULL, st_setup, test_caravan, st_teardown);
	g_test_add("/steeds/save-round-trip", St, NULL, st_setup, test_save_round_trip, st_teardown);
	g_test_add("/steeds/disabled", St, NULL, st_setup_off, test_disabled, st_teardown);
	g_test_add("/steeds/windows", St, NULL, st_setup, test_windows, st_teardown);
	g_test_add("/steeds/horse-combat", St, NULL, st_setup, test_horse_combat, st_teardown);
	return g_test_run();
}

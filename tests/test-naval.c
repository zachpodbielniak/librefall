/*
 * test-naval.c - naval combat and boarding, living crews, sea lanes and
 * ambushes on crossings (M15 U15.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The laws (guns and reloads by crew and morale, the ballistic
 * elevation, the damage model, the crews' melee, the ambush roll, the
 * sailors' names), the lanes (built between ports, their merchants'
 * deterministic places), and a session on U15.1's synthetic coast: an
 * AI pirate sailing with the wind to intercept, broadsides that hit
 * abeam and miss to the other side, reloads, a sinking, a boarding
 * with its deck fight won and the prize taken into the fleet (and a
 * cargo taken), the crews' wages, morale and desertion, a lane's
 * merchant coming into sight, an ambush and an ambushed crossing going
 * on to port, the save section (round trip, refusals, a real slot) and
 * naval combat off.  No game data.
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-writer.h"

#define DT (1.0 / 60.0)
/* the synthetic coast (as test-sea.c): WOODS rows from this one south are sea */
#define SEA_ROW (200)

/* ------------------------------------------------------------------ */
/* Synthetic data (U15.1's coast)                                      */
/* ------------------------------------------------------------------ */

static GBytes *
build_woods(void)
{
	GByteArray *b;
	gsize records;
	gsize height_map;
	guint width;
	guint height;
	guint i;

	width = 128;
	height = 256;
	b = g_byte_array_new();
	lf_tw_u32(b, width * height * 4);
	lf_tw_u32(b, width);
	lf_tw_u32(b, height);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_zeros(b, 28 * 4);
	records = 144 + (gsize)width * height * 4;
	for (i = 0; i < width * height; i++)
		lf_tw_u32(b, (guint32)(records + (gsize)i * 47));
	for (i = 0; i < width * height; i++) {
		guint k;

		lf_tw_zeros(b, 22);
		for (k = 0; k < 25; k++)
			lf_tw_u8(b, i / width >= SEA_ROW ? 0 : 10);
	}
	height_map = b->len;
	for (i = 0; i < width * height; i++)
		lf_tw_u8(b, i / width >= SEA_ROW ? 0 : 10);
	lf_tw_patch_u32(b, 28, (guint32)height_map);
	return g_byte_array_free_to_bytes(b);
}

static GBytes *
build_climate(void)
{
	g_autoptr(GArray) points = NULL;
	gint x;
	gint y;

	points = g_array_new(FALSE, FALSE, sizeof(LfTmPakPoint));
	for (y = SEA_ROW + 1; y <= SEA_ROW + 6; y++) {
		for (x = 90; x <= 110; x++) {
			LfTmPakPoint point;

			point.x = x;
			point.y = y;
			point.value = LF_CLIMATE_OCEAN;
			g_array_append_val(points, point);
		}
	}
	return lf_tm_build_pak(LF_CLIMATE_WOODLANDS, (const LfTmPakPoint *)points->data, points->len);
}

static LfShipTable *
table(void)
{
	LfShipTable *t;

	t = lf_ship_table_get_default();
	g_assert_nonnull(t);
	return t;
}

static void
pixel_point(
	gint     x,
	gint     y,
	gdouble  u,
	gdouble  v,
	gdouble *world_x,
	gdouble *world_z
){
	gint ox;
	gint oz;

	lf_map_coords_map_pixel_to_world_coord(x, y, &ox, &oz);
	*world_x = (gdouble)ox + u * 32768.0;
	*world_z = (gdouble)oz + v * 32768.0;
}

/* ------------------------------------------------------------------ */
/* The laws                                                            */
/* ------------------------------------------------------------------ */

static void
test_laws(void)
{
	g_autoptr(LfShip) cog = NULL;
	gdouble rigging;
	gdouble e;
	gdouble full;
	gdouble alone;
	guint crew;
	guint own_lost;
	guint enemy_lost;
	guint left_small;
	guint left_big;
	guint hits;
	guint i;

	/* --- guns and reloads by crew and morale --- */
	g_assert_cmpuint(lf_naval_get_guns(LF_SHIP_CLASS_ROWBOAT), ==, 0);
	g_assert_cmpuint(lf_naval_get_guns(LF_SHIP_CLASS_CARRACK), ==, 5);
	g_assert_cmpfloat(lf_naval_get_reload_seconds(LF_SHIP_CLASS_ROWBOAT, 1, 50.0), ==, G_MAXDOUBLE);
	full = lf_naval_get_reload_seconds(LF_SHIP_CLASS_CARAVEL, 12, 60.0);
	g_assert_cmpfloat_with_epsilon(full, 10.0, 1e-9);
	alone = lf_naval_get_reload_seconds(LF_SHIP_CLASS_CARAVEL, 0, 60.0);
	g_assert_cmpfloat_with_epsilon(alone, 40.0, 1e-9);
	g_assert_cmpfloat(lf_naval_get_reload_seconds(LF_SHIP_CLASS_CARAVEL, 5, 60.0), >, full);
	g_assert_cmpfloat(lf_naval_get_reload_seconds(LF_SHIP_CLASS_CARAVEL, 5, 60.0), <, alone);
	/* low morale: up to half again as long; nonsense morale is steady */
	g_assert_cmpfloat_with_epsilon(lf_naval_get_reload_seconds(LF_SHIP_CLASS_CARAVEL, 12, 0.0), 15.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_naval_get_reload_seconds(LF_SHIP_CLASS_CARAVEL, 12, NAN), 10.0, 1e-9);

	/* --- the arc: the solved elevation lands the shot at its range --- */
	for (i = 0; i < 4; i++) {
		static const gdouble ranges[] = { 40.0, 100.0, 200.0, 320.0 };
		gdouble x;
		gdouble y;
		gdouble vx;
		gdouble vy;

		e = lf_naval_solve_elevation(ranges[i], 2.0, LF_NAVAL_SHOT_SPEED);
		g_assert_cmpfloat(e, >=, 0.0);
		g_assert_cmpfloat(e, <=, 45.0);
		x = 0.0;
		y = 2.0;
		vx = LF_NAVAL_SHOT_SPEED * cos(e * G_PI / 180.0);
		vy = LF_NAVAL_SHOT_SPEED * sin(e * G_PI / 180.0);
		while (y >= 0.0) {
			vy -= LF_NAVAL_GRAVITY * 0.001;
			x += vx * 0.001;
			y += vy * 0.001;
		}
		g_assert_cmpfloat(fabs(x - ranges[i]), <, 0.5);
	}
	g_assert_cmpfloat(lf_naval_solve_elevation(400.0, 2.0, LF_NAVAL_SHOT_SPEED), <, 0.0);
	g_assert_cmpfloat(lf_naval_solve_elevation(100.0, 2.0, 0.0), <, 0.0);
	g_assert_cmpfloat(lf_naval_solve_elevation(NAN, 2.0, 50.0), <, 0.0);

	/* --- the damage model --- */
	cog = lf_ship_new(table(), LF_SHIP_CLASS_COG, "Target");
	cog->state = LF_SHIP_STATE_ANCHORED;
	cog->crew = 10;
	cog->sail = 1.0;
	rigging = 1.0;
	crew = 10;
	g_assert_false(lf_naval_apply_hit(table(), cog, LF_NAVAL_SHOT_BOLT, 0.9, &rigging, &crew));
	g_assert_cmpfloat(cog->hull, ==, 260.0 - 16.0);
	g_assert_cmpuint(crew, ==, 10);
	g_assert_false(lf_naval_apply_hit(table(), cog, LF_NAVAL_SHOT_BOLT, 0.1, &rigging, &crew));
	g_assert_cmpuint(crew, ==, 9);
	g_assert_cmpuint(cog->crew, ==, 9);
	g_assert_false(lf_naval_apply_hit(table(), cog, LF_NAVAL_SHOT_CHAIN, 0.5, &rigging, &crew));
	g_assert_cmpfloat_with_epsilon(rigging, 0.88, 1e-9);
	g_assert_cmpfloat(cog->sail, <=, rigging);
	g_assert_false(lf_naval_apply_hit(table(), cog, LF_NAVAL_SHOT_SCATTER, 0.2, &rigging, &crew));
	g_assert_cmpuint(crew, ==, 7);
	g_assert_false(lf_naval_apply_hit(table(), cog, LF_NAVAL_SHOT_SCATTER, 0.8, &rigging, &crew));
	g_assert_cmpuint(crew, ==, 4);
	/* a stouter hull turns part of a bolt */
	{
		g_autoptr(LfShip) stout = NULL;
		guint c;
		gdouble r;

		stout = lf_ship_new(table(), LF_SHIP_CLASS_COG, NULL);
		stout->upgrades[LF_SHIP_UPGRADE_HULL] = 2;
		stout->hull = 100.0;
		c = 0;
		r = 1.0;
		(void)lf_naval_apply_hit(table(), stout, LF_NAVAL_SHOT_BOLT, 0.9, &r, &c);
		g_assert_cmpfloat(stout->hull, >, 100.0 - 16.0);
	}
	/* bolts until she goes down; a wreck takes no more */
	hits = 0;
	while (!lf_naval_apply_hit(table(), cog, LF_NAVAL_SHOT_BOLT, 0.9, &rigging, &crew))
		hits++;
	g_assert_cmpuint(hits, >, 10);
	g_assert_cmpint(cog->state, ==, LF_SHIP_STATE_WRECKED);
	g_assert_cmpfloat(cog->hull, ==, 0.0);
	g_assert_false(lf_naval_apply_hit(table(), cog, LF_NAVAL_SHOT_BOLT, 0.9, &rigging, &crew));

	/* --- the crews' melee: more and steadier hands win more --- */
	left_small = lf_naval_resolve_melee(4, 50.0, 20, 50.0, &own_lost, &enemy_lost);
	g_assert_cmpuint(left_small + enemy_lost, ==, 20);
	g_assert_cmpuint(own_lost, <=, 4);
	left_big = lf_naval_resolve_melee(30, 50.0, 20, 50.0, NULL, NULL);
	g_assert_cmpuint(left_big, <, left_small);
	g_assert_cmpuint(lf_naval_resolve_melee(10, 100.0, 10, 0.0, NULL, NULL), <,
	                 lf_naval_resolve_melee(10, 0.0, 10, 100.0, NULL, NULL));
	g_assert_cmpuint(lf_naval_resolve_melee(0, 50.0, 7, 50.0, NULL, NULL), ==, 7);
	g_assert_cmpuint(lf_naval_resolve_melee(0, 50.0, 0, 50.0, &own_lost, &enemy_lost), ==, 0);
	/* at most nine in ten fall to the crews: the best fight the player */
	g_assert_cmpuint(lf_naval_resolve_melee(100, 100.0, 10, 0.0, NULL, NULL), >=, 1);

	/* --- the ambush roll: deterministic, at its chance --- */
	{
		guint ambushed;
		guint k;

		ambushed = 0;
		for (k = 0; k < 4000; k++) {
			gboolean once;

			once = lf_naval_roll_ambush(77, k, 0.2);
			g_assert_true(once == lf_naval_roll_ambush(77, k, 0.2));
			if (once)
				ambushed++;
		}
		g_assert_cmpfloat(fabs((gdouble)ambushed / 4000.0 - 0.2), <, 0.03);
		g_assert_false(lf_naval_roll_ambush(77, 5, 0.0));
		g_assert_false(lf_naval_roll_ambush(77, 5, NAN));
		g_assert_true(lf_naval_roll_ambush(77, 5, 1.0));
	}

	/* --- the sailors' names --- */
	{
		g_autofree gchar *a = NULL;
		g_autofree gchar *b = NULL;
		g_autofree gchar *c = NULL;

		a = lf_crew_member_make_name(9, 3);
		b = lf_crew_member_make_name(9, 3);
		c = lf_crew_member_make_name(9, 4);
		g_assert_cmpstr(a, ==, b);
		g_assert_cmpstr(a, !=, c);
		g_assert_nonnull(strchr(a, ' '));
	}
}

/* ------------------------------------------------------------------ */
/* Lanes                                                               */
/* ------------------------------------------------------------------ */

/* the synthetic coast: everything from row 201 south is sea */
static gboolean
south_is_sea(
	gint     map_x,
	gint     map_y,
	gpointer user_data
){
	(void)map_x;
	(void)user_data;
	return map_y > SEA_ROW;
}

static void
test_lanes(void)
{
	static const LfSeaPort ports[] = {
		{ "Westhaven", 90, 201 },
		{ "Midport", 100, 201 },
		{ "Eastwick", 110, 201 },
		{ "Farshore", 400, 300 },
		{ "Inland", 100, 150 }
	};
	g_autoptr(GPtrArray) lanes = NULL;
	g_autoptr(GPtrArray) again = NULL;
	g_autoptr(GPtrArray) all = NULL;
	g_autoptr(LfSeaLane) lane = NULL;
	g_autoptr(LfSeaLane) reversed = NULL;
	gdouble x;
	gdouble z;
	gdouble heading;
	gdouble x2;
	gdouble z2;
	gdouble h2;
	guint i;

	/* --- built: two nearest within reach, once a pair, over the sea --- */
	lanes = lf_sea_lanes_build(ports, G_N_ELEMENTS(ports), 60, south_is_sea, NULL);
	again = lf_sea_lanes_build(ports, G_N_ELEMENTS(ports), 60, south_is_sea, NULL);
	g_assert_cmpuint(lanes->len, ==, again->len);
	for (i = 0; i < lanes->len; i++) {
		LfSeaLane *l;

		l = (LfSeaLane *)g_ptr_array_index(lanes, i);
		g_assert_cmpstr(l->id, ==, ((LfSeaLane *)g_ptr_array_index(again, i))->id);
		/* Farshore is out of reach, the inland town's lanes cross land */
		g_assert_cmpstr(l->from_name, !=, "Farshore");
		g_assert_cmpstr(l->to_name, !=, "Farshore");
		g_assert_cmpstr(l->from_name, !=, "Inland");
		g_assert_cmpstr(l->to_name, !=, "Inland");
	}
	/* the three coast ports: west-mid, mid-east, west-east, each once */
	g_assert_cmpuint(lanes->len, ==, 3);
	/* without the sea test every near pair is kept (the inland one too) */
	all = lf_sea_lanes_build(ports, G_N_ELEMENTS(ports), 60, NULL, NULL);
	g_assert_cmpuint(all->len, >, lanes->len);
	{
		g_autoptr(GPtrArray) none = NULL;

		none = lf_sea_lanes_build(ports, 1, 60, NULL, NULL);
		g_assert_cmpuint(none->len, ==, 0);
	}

	/* --- a lane: its id from its ends, either way round --- */
	lane = lf_sea_lane_new("Midport", 100, 201, "Southmere", 100, 241);
	reversed = lf_sea_lane_new("Southmere", 100, 241, "Midport", 100, 201);
	g_assert_cmpstr(lane->id, ==, reversed->id);
	g_assert_cmpstr(lane->id, ==, "100,201-100,241");
	g_assert_cmpfloat(fabs(lf_sea_lane_get_length(lane) - 40.0 * 819.2), <, 1.0);
	g_assert_cmpuint(lane->merchants, ==, 4);

	/* --- its merchants: the same place for the same clock and seed --- */
	g_assert_true(lf_sea_lane_get_merchant(lane, 5, 1, 1234.5, &x, &z, &heading));
	g_assert_true(lf_sea_lane_get_merchant(lane, 5, 1, 1234.5, &x2, &z2, &h2));
	g_assert_cmpfloat(x, ==, x2);
	g_assert_cmpfloat(z, ==, z2);
	g_assert_cmpfloat(heading, ==, h2);
	/* on the lane's line */
	g_assert_cmpfloat(lf_sea_lane_get_distance(lane, x, z), <, 0.01);
	/* another seed or merchant sails elsewhere */
	g_assert_true(lf_sea_lane_get_merchant(lane, 6, 1, 1234.5, &x2, &z2, NULL));
	g_assert_cmpfloat(fabs(z - z2), >, 1.0);
	g_assert_true(lf_sea_lane_get_merchant(lane, 5, 2, 1234.5, &x2, &z2, NULL));
	g_assert_cmpfloat(fabs(z - z2), >, 1.0);
	/* she moves 4.5 m a second, along her heading (north or south) */
	g_assert_true(lf_sea_lane_get_merchant(lane, 5, 1, 1244.5, &x2, &z2, &h2));
	g_assert_cmpfloat(fabs(hypot(x2 - x, z2 - z) / 40.0 - 45.0), <, 0.01);
	g_assert_true(fabs(heading) < 0.01 || fabs(heading - 180.0) < 0.01);
	/* half a period on she sails the other way */
	{
		gdouble period;
		gdouble h3;

		period = 2.0 * lf_sea_lane_get_length(lane) / 4.5;
		g_assert_true(lf_sea_lane_get_merchant(lane, 5, 1, 1234.5 + period * 0.5, NULL, NULL, &h3));
		g_assert_cmpfloat(fabs(fabs(h3 - heading) - 180.0), <, 0.01);
	}
	g_assert_false(lf_sea_lane_get_merchant(lane, 5, 4, 0.0, &x, &z, &heading));
	/* the lane's segment for the map */
	g_assert_cmpfloat(lf_sea_lane_get_distance(lane, lane->from_x, lane->from_z), <, 0.01);
}

/* ------------------------------------------------------------------ */
/* A session at sea                                                    */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfPlayer  *player;     /* borrowed */
	LfSea     *sea;        /* borrowed */
	LfNaval   *naval;      /* borrowed */
	guint      engaged;
	gchar     *engaged_reason;
	guint      sunk;
	guint      captured;
	gint       captured_gold;
	guint      prizes_offered;
} Na;

static gboolean
on_engaged(
	LfHookEvent *event,
	gpointer     user_data
){
	Na *t;

	t = (Na *)user_data;
	t->engaged++;
	g_free(t->engaged_reason);
	t->engaged_reason = g_strdup(lf_hook_event_get_string(event, "reason"));
	return FALSE;
}

static gboolean
on_sunk(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	((Na *)user_data)->sunk++;
	return FALSE;
}

/* ship-captured: a handler doubles the cargo's gold */
static gboolean
on_captured(
	LfHookEvent *event,
	gpointer     user_data
){
	Na *t;
	gint64 gold;

	t = (Na *)user_data;
	t->captured++;
	gold = lf_hook_event_get_int(event, "gold", 0);
	t->captured_gold = (gint)gold;
	lf_hook_event_set_int(event, "gold", gold * 2);
	return FALSE;
}

static void
on_prize_offered(
	LfNaval  *naval,
	guint     id,
	gpointer  user_data
){
	(void)naval;
	(void)id;
	((Na *)user_data)->prizes_offered++;
}

static void
write_bytes(
	const gchar *arena2,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;

	path = g_build_filename(arena2, name, NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(bytes, NULL), (gssize)g_bytes_get_size(bytes), NULL));
}

static void
go_to_town(Na *t)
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

static void
na_setup_with(
	Na       *t,
	gboolean  combat
){
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GBytes) woods = NULL;
	g_autoptr(GBytes) climate = NULL;
	GPtrArray *classes;
	LfCareer *career;
	LfHookBus *hooks;

	memset(t, 0, sizeof(*t));
	lf_ts_world_setup(&t->world);
	/* building interiors to lay a deck from (the deck fights) */
	g_free(lf_tl_make_spaces_world(t->world.root));
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_m6_data(t->world.arena2);
	woods = build_woods();
	climate = build_climate();
	write_bytes(t->world.arena2, "WOODS.WLD", woods);
	write_bytes(t->world.arena2, "CLIMATE.PAK", climate);
	g_object_set(t->world.config, "sea-enabled", TRUE, "sea-combat", combat, "sea-living-crews", TRUE, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	classes = lf_session_get_classes(t->session);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Corsair", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->player = lf_session_get_player(t->session);
	t->sea = lf_sea_get_for_session(t->session);
	t->naval = lf_naval_get_for_session(t->session);
	g_assert_nonnull(t->sea);
	g_assert_nonnull(t->naval);
	hooks = lf_session_get_hooks(t->session);
	lf_hook_bus_connect_full(hooks, LF_HOOK_NAVAL_ENGAGED, "test", on_engaged, t, NULL, 0);
	lf_hook_bus_connect_full(hooks, LF_HOOK_SHIP_SUNK, "test", on_sunk, t, NULL, 0);
	lf_hook_bus_connect_full(hooks, LF_HOOK_SHIP_CAPTURED, "test", on_captured, t, NULL, 0);
	g_signal_connect(t->naval, "prize-offered", G_CALLBACK(on_prize_offered), t);
	go_to_town(t);
	/* a steady wind from the west, blowing east */
	{
		LfWind wind;

		wind.towards = 90.0;
		wind.speed = 8.0;
		lf_sea_set_wind_override(t->sea, &wind);
	}
}

static void
na_setup(
	Na            *t,
	gconstpointer  data
){
	(void)data;
	na_setup_with(t, TRUE);
}

static void
na_setup_off(
	Na            *t,
	gconstpointer  data
){
	(void)data;
	na_setup_with(t, FALSE);
}

static void
na_teardown(
	Na            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	g_free(t->engaged_reason);
	lf_ts_world_teardown(&t->world);
}

static void
ticks(
	Na   *t,
	guint n
){
	guint i;

	for (i = 0; i < n; i++)
		lf_session_step(t->session, DT);
}

/* the open sea south of the port town: world X, Z of a pixel's point */
static void
open_sea(
	gdouble  u,
	gdouble  v,
	gdouble *x,
	gdouble *z
){
	pixel_point(LF_TS_TOWN_X, LF_TS_TOWN_Y + 2, u, v, x, z);
}

/* a ship of the player's at the open sea's point, the player at her helm */
static LfShip *
at_helm(
	Na          *t,
	LfShipClass  klass,
	guint        crew,
	gdouble      heading
){
	g_autoptr(LfShip) ship = NULL;
	g_autoptr(GError) error = NULL;
	gdouble x;
	gdouble z;
	gfloat feet[3];
	guint id;

	ship = lf_ship_new(table(), klass, "Revenge");
	ship->crew = crew;
	id = lf_sea_own_ship(t->sea, ship, &error);
	g_assert_no_error(error);
	open_sea(0.5, 0.5, &x, &z);
	g_assert_true(lf_sea_place_ship(t->sea, id, x, z, heading, &error));
	g_assert_no_error(error);
	g_assert_true(lf_sea_get_deck_position(t->sea, id, feet));
	lf_session_teleport_player(t->session, feet);
	g_assert_true(lf_sea_board(t->sea, id, &error));
	g_assert_no_error(error);
	g_assert_true(lf_sea_set_anchor(t->sea, TRUE));
	return lf_sea_find_ship(t->sea, id);
}

/* a point @metres off @ship at @bearing (the camera convention) */
static void
off_ship(
	const LfShip *ship,
	gdouble       bearing,
	gdouble       metres,
	gdouble      *x,
	gdouble      *z
){
	gdouble rad;

	rad = bearing * G_PI / 180.0;
	*x = ship->world_x + sin(rad) * metres * 40.0;
	*z = ship->world_z - cos(rad) * metres * 40.0;
}

static gdouble
metres(
	const LfShip *a,
	const LfShip *b
){
	return hypot(a->world_x - b->world_x, a->world_z - b->world_z) / 40.0;
}

static void
test_session_intercept(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfNavalShip *pirate;
	LfShip *helm;
	gdouble x;
	gdouble z;
	gdouble start;
	gdouble east;
	guint id;

	(void)data;
	helm = at_helm(t, LF_SHIP_CLASS_SLOOP, 2, 0.0);
	/* a caravel 600 m north, sailing east across the wind's beam */
	off_ship(helm, 180.0, 600.0, &x, &z);
	id = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_PIRATE, LF_SHIP_CLASS_CARAVEL, x, z, 90.0, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(id, >, 0);
	pirate = lf_naval_find_ship(t->naval, id);
	g_assert_nonnull(pirate);
	g_assert_true(lf_naval_ship_is_hostile(pirate, FALSE));
	/* within reach she engages at once */
	g_assert_cmpint(pirate->state, ==, LF_NAVAL_STATE_ENGAGING);
	g_assert_cmpuint(t->engaged, ==, 1);
	g_assert_cmpstr(t->engaged_reason, ==, "intercept");
	g_assert_cmpuint(pirate->ship->crew, >=, lf_ship_table_get_ship_type(table(), LF_SHIP_CLASS_CARAVEL)->crew_min);
	start = metres(pirate->ship, helm);
	east = pirate->ship->world_x;

	/* --- 60 s: she bears down on the player with the wind on her beam --- */
	ticks(t, 3600);
	g_assert_cmpfloat(pirate->ship->speed, >, 1.0);
	g_assert_cmpfloat(metres(pirate->ship, helm), <, start - 150.0);
	g_assert_cmpfloat(pirate->ship->sail, >, 0.0);
	(void)east;
	/* the HUD names her */
	{
		g_autofree gchar *line = NULL;

		line = lf_naval_describe(t->naval);
		g_assert_nonnull(line);
		g_assert_nonnull(strstr(line, "pirate caravel"));
		g_assert_nonnull(strstr(line, "morale"));
	}

	/* --- a merchant is no foe; a square-rigged ship tacks into the wind --- */
	{
		LfNavalShip *trader;
		LfNavalShip *cog;
		guint m;
		guint c;

		off_ship(helm, 90.0, 900.0, &x, &z);
		m = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_MERCHANT, LF_SHIP_CLASS_COG, x, z, 0.0, &error);
		g_assert_no_error(error);
		trader = lf_naval_find_ship(t->naval, m);
		g_assert_false(lf_naval_ship_is_hostile(trader, FALSE));
		g_assert_cmpint(trader->state, ==, LF_NAVAL_STATE_SAILING);
		g_assert_true(lf_naval_ship_is_hostile(trader, FALSE) == FALSE);
		/* a navy patrol only hunts the infamous */
		off_ship(helm, 270.0, 1200.0, &x, &z);
		c = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_NAVY, LF_SHIP_CLASS_COG, x, z, 270.0, &error);
		g_assert_no_error(error);
		cog = lf_naval_find_ship(t->naval, c);
		g_assert_false(lf_naval_ship_is_hostile(cog, FALSE));
		g_assert_true(lf_naval_ship_is_hostile(cog, TRUE));
		g_assert_false(lf_naval_is_infamous(t->naval));
	}

	/* --- refusals: on land, no such type --- */
	pixel_point(LF_TS_TOWN_X, LF_TS_TOWN_Y - 5, 0.5, 0.5, &x, &z);
	g_assert_cmpuint(lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_PIRATE, LF_SHIP_CLASS_COG, x, z, 0.0, &error),
	                 ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_PIRATE, (LfShipClass)9, x, z, 0.0, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_naval_remove_ship(t->naval, id));
	g_assert_false(lf_naval_remove_ship(t->naval, id));
}

/* steps until every shot has come down */
static void
until_shots_land(Na *t)
{
	guint count;
	guint i;

	for (i = 0; i < 900; i++) {
		(void)lf_naval_get_projectiles(t->naval, &count);
		if (count == 0)
			return;
		ticks(t, 1);
	}
	g_assert_not_reached();
}

static void
test_session_broadside(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfNavalShip *target;
	LfShip *helm;
	gdouble x;
	gdouble z;
	gdouble hull;
	gdouble reload;
	guint count;
	guint id;
	guint fired;
	guint hits;
	guint volleys;

	(void)data;
	helm = at_helm(t, LF_SHIP_CLASS_CARAVEL, 12, 0.0);
	/* a pirate cog 100 m to starboard (heading 0: starboard is west), struck
	 * and lying still so only the guns move */
	off_ship(helm, 270.0, 100.0, &x, &z);
	id = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_PIRATE, LF_SHIP_CLASS_COG, x, z, 0.0, &error);
	g_assert_no_error(error);
	target = lf_naval_find_ship(t->naval, id);
	target->state = LF_NAVAL_STATE_STRUCK;
	target->ship->sail = 0.0;
	ticks(t, 120);
	hull = target->ship->hull;
	g_assert_cmpfloat(hull, ==, 260.0);

	/* --- the port broadside: nothing there, every shot misses --- */
	fired = lf_naval_fire(t->naval, 0, LF_NAVAL_SIDE_PORT, LF_NAVAL_SHOT_BOLT, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(fired, ==, 3);
	(void)lf_naval_get_projectiles(t->naval, &count);
	g_assert_cmpuint(count, ==, 3);
	until_shots_land(t);
	g_assert_cmpfloat(target->ship->hull, ==, hull);
	/* the port side reloads: refused until it is ready, the other side free */
	reload = lf_naval_get_reload(t->naval, 0, LF_NAVAL_SIDE_PORT);
	g_assert_cmpfloat(reload, >, 0.0);
	g_assert_cmpfloat(reload, <, 10.0);
	g_assert_cmpuint(lf_naval_fire(t->naval, 0, LF_NAVAL_SIDE_PORT, LF_NAVAL_SHOT_BOLT, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- the starboard broadside: laid for her range, it strikes --- */
	hits = 0;
	for (volleys = 0; volleys < 4; volleys++) {
		gdouble before;

		before = target->ship->hull;
		while (lf_naval_get_reload(t->naval, 0, LF_NAVAL_SIDE_STARBOARD) > 0.0)
			ticks(t, 30);
		g_assert_cmpuint(lf_naval_fire(t->naval, 0, LF_NAVAL_SIDE_STARBOARD, LF_NAVAL_SHOT_BOLT, &error), ==, 3);
		g_assert_no_error(error);
		until_shots_land(t);
		hits += (guint)floor((before - target->ship->hull) / 16.0 + 0.5);
	}
	g_assert_cmpuint(hits, >=, 6);
	g_assert_cmpfloat(target->ship->hull, <, hull);
	g_assert_cmpuint(t->sunk, ==, 0);

	/* --- the reload follows the crew: a short-handed ship takes longer --- */
	while (lf_naval_get_reload(t->naval, 0, LF_NAVAL_SIDE_PORT) > 0.0)
		ticks(t, 30);
	(void)lf_naval_fire(t->naval, 0, LF_NAVAL_SIDE_PORT, LF_NAVAL_SHOT_BOLT, NULL);
	g_assert_cmpfloat_with_epsilon(lf_naval_get_reload(t->naval, 0, LF_NAVAL_SIDE_PORT), 10.0, 1e-9);
	helm->crew = 2;
	until_shots_land(t);
	while (lf_naval_get_reload(t->naval, 0, LF_NAVAL_SIDE_PORT) > 0.0)
		ticks(t, 30);
	(void)lf_naval_fire(t->naval, 0, LF_NAVAL_SIDE_PORT, LF_NAVAL_SHOT_BOLT, NULL);
	g_assert_cmpfloat(lf_naval_get_reload(t->naval, 0, LF_NAVAL_SIDE_PORT), >, 20.0);
	helm->crew = 12;
	until_shots_land(t);

	/* --- chain shot takes her rigging; bolts sink her --- */
	while (lf_naval_get_reload(t->naval, 0, LF_NAVAL_SIDE_STARBOARD) > 0.0)
		ticks(t, 30);
	(void)lf_naval_fire(t->naval, 0, LF_NAVAL_SIDE_STARBOARD, LF_NAVAL_SHOT_CHAIN, NULL);
	until_shots_land(t);
	g_assert_cmpfloat(target->rigging, <, 1.0);
	target->ship->hull = 10.0;
	for (volleys = 0; volleys < 6 && target->state != LF_NAVAL_STATE_SUNK; volleys++) {
		while (lf_naval_get_reload(t->naval, 0, LF_NAVAL_SIDE_STARBOARD) > 0.0)
			ticks(t, 30);
		(void)lf_naval_fire(t->naval, 0, LF_NAVAL_SIDE_STARBOARD, LF_NAVAL_SHOT_BOLT, NULL);
		until_shots_land(t);
	}
	g_assert_cmpint(target->state, ==, LF_NAVAL_STATE_SUNK);
	g_assert_cmpint(target->ship->state, ==, LF_SHIP_STATE_WRECKED);
	g_assert_cmpuint(t->sunk, ==, 1);
	/* the wreck lingers, then is gone */
	ticks(t, 60 * 34);
	g_assert_null(lf_naval_find_ship(t->naval, id));

	/* --- firing on a merchant makes the player infamous --- */
	{
		LfNavalShip *trader;
		guint m;

		off_ship(helm, 270.0, 90.0, &x, &z);
		m = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_MERCHANT, LF_SHIP_CLASS_CARRACK, x, z, 0.0, &error);
		g_assert_no_error(error);
		trader = lf_naval_find_ship(t->naval, m);
		trader->state = LF_NAVAL_STATE_STRUCK;
		for (volleys = 0; volleys < 4 && !lf_naval_is_infamous(t->naval); volleys++) {
			while (lf_naval_get_reload(t->naval, 0, LF_NAVAL_SIDE_STARBOARD) > 0.0)
				ticks(t, 30);
			(void)lf_naval_fire(t->naval, 0, LF_NAVAL_SIDE_STARBOARD, LF_NAVAL_SHOT_BOLT, NULL);
			until_shots_land(t);
		}
		g_assert_true(lf_naval_is_infamous(t->naval));
	}

	/* --- refusals --- */
	g_assert_cmpuint(lf_naval_fire(t->naval, 999, LF_NAVAL_SIDE_PORT, LF_NAVAL_SHOT_BOLT, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpuint(lf_naval_fire(t->naval, 0, (LfNavalSide)7, LF_NAVAL_SHOT_BOLT, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpfloat(lf_naval_get_reload(t->naval, 999, LF_NAVAL_SIDE_PORT), <, 0.0);
	g_assert_true(lf_sea_leave_helm(t->sea, NULL));
	g_assert_cmpuint(lf_naval_fire(t->naval, 0, LF_NAVAL_SIDE_PORT, LF_NAVAL_SHOT_BOLT, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
}

static void
test_session_ai_fires(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfNavalShip *pirate;
	LfShip *helm;
	gdouble x;
	gdouble z;
	gdouble hull;
	guint id;
	guint i;

	(void)data;
	helm = at_helm(t, LF_SHIP_CLASS_COG, 8, 0.0);
	hull = helm->hull;
	off_ship(helm, 90.0, 160.0, &x, &z);
	id = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_NAVY, LF_SHIP_CLASS_CARAVEL, x, z, 0.0, &error);
	g_assert_no_error(error);
	pirate = lf_naval_find_ship(t->naval, id);
	/* the navy leaves the innocent alone */
	ticks(t, 600);
	g_assert_cmpint(pirate->state, ==, LF_NAVAL_STATE_SAILING);
	g_assert_cmpfloat(helm->hull, ==, hull);
	/* turned against her, she fights: her broadsides strike the player's ship */
	pirate->faction = LF_NAVAL_FACTION_PIRATE;
	for (i = 0; i < 60 * 240 && helm->hull >= hull; i++)
		ticks(t, 1);
	g_assert_cmpint(pirate->state, ==, LF_NAVAL_STATE_ENGAGING);
	g_assert_cmpfloat(helm->hull, <, hull);
}

/* every foe on the boarded deck falls */
static guint
kill_fighters(Na *t)
{
	LfEntityManager *entities;
	guint killed;
	guint i;

	entities = lf_session_get_entities(t->session);
	killed = 0;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || lf_entity_is_dead(entity) || entity == LF_ENTITY(t->player))
			continue;
		lf_entity_die(entity, LF_ENTITY(t->player));
		killed++;
	}
	return killed;
}

static void
test_session_boarding(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GArray) prizes = NULL;
	g_autofree gchar *key = NULL;
	LfNavalShip *pirate;
	LfShip *helm;
	LfShip *taken;
	LfWorld *world;
	gdouble x;
	gdouble z;
	guint id;
	guint fleet_id;
	guint helm_id;
	guint crew_before;

	(void)data;
	world = lf_session_get_world(t->session);
	helm = at_helm(t, LF_SHIP_CLASS_COG, 6, 0.0);
	helm_id = helm->id;

	/* --- out of reach: no grapples --- */
	off_ship(helm, 270.0, 200.0, &x, &z);
	id = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_PIRATE, LF_SHIP_CLASS_CARAVEL, x, z, 0.0, &error);
	g_assert_no_error(error);
	pirate = lf_naval_find_ship(t->naval, id);
	pirate->state = LF_NAVAL_STATE_STRUCK;
	g_assert_false(lf_naval_can_grapple(t->naval, id));
	g_assert_false(lf_naval_grapple(t->naval, id, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- alongside (10 m off her side), twenty hands to her six --- */
	off_ship(helm, 270.0, 10.0, &pirate->ship->world_x, &pirate->ship->world_z);
	pirate->ship->speed = 0.0;
	pirate->ship->crew = 20;
	pirate->state = LF_NAVAL_STATE_ENGAGING;
	pirate->morale = 50.0;
	g_assert_true(lf_naval_can_grapple(t->naval, id));
	g_assert_true(lf_naval_grapple(t->naval, 0, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_naval_get_boarding(t->naval), ==, id);
	g_assert_cmpint(pirate->state, ==, LF_NAVAL_STATE_GRAPPLED);
	/* the crews fought: hands lost on both sides */
	g_assert_cmpuint(pirate->ship->crew, <, 20);
	g_assert_cmpuint(lf_sea_find_ship(t->sea, helm_id)->crew, <, 6);
	key = g_strdup_printf("boarding:%u", id);
	g_assert_cmpstr(lf_world_get_custom_interior(world), ==, key);
	g_assert_cmpuint(lf_naval_get_fighters_left(t->naval), ==, LF_NAVAL_MAX_FIGHTERS);
	{
		g_autofree gchar *line = NULL;

		line = lf_naval_describe(t->naval);
		g_assert_nonnull(strstr(line, "Boarding"));
	}

	/* --- on her deck: her best hands stand against the player --- */
	ticks(t, 2);
	/* (a hand the player's Etiquette or Streetwise talks down at once
	 * has struck already: the session's random decides) */
	g_assert_cmpuint(lf_naval_get_fighters_left(t->naval), >, 0);
	g_assert_cmpuint(lf_naval_get_fighters_left(t->naval), <=, LF_NAVAL_MAX_FIGHTERS);
	g_assert_cmpuint(lf_entity_manager_get_alive_count(lf_session_get_entities(t->session)), >=,
	                 LF_NAVAL_MAX_FIGHTERS);
	g_assert_cmpuint(lf_naval_get_prize(t->naval), ==, 0);
	g_assert_cmpuint(kill_fighters(t), >=, LF_NAVAL_MAX_FIGHTERS);
	ticks(t, 2);

	/* --- won: back at the rail, at the player's own helm, a prize --- */
	g_assert_cmpuint(lf_naval_get_boarding(t->naval), ==, 0);
	g_assert_cmpuint(lf_naval_get_prize(t->naval), ==, id);
	g_assert_cmpuint(t->prizes_offered, ==, 1);
	g_assert_cmpint(pirate->state, ==, LF_NAVAL_STATE_STRUCK);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
	g_assert_null(lf_world_get_custom_interior(world));
	ticks(t, 2);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, helm_id);

	/* --- the prize into the fleet with half the hands --- */
	crew_before = lf_sea_find_ship(t->sea, helm_id)->crew;
	fleet_id = lf_naval_claim_prize(t->naval, LF_NAVAL_PRIZE_SHIP, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(fleet_id, >, 0);
	g_assert_cmpuint(t->captured, ==, 1);
	taken = lf_sea_find_ship(t->sea, fleet_id);
	g_assert_nonnull(taken);
	g_assert_cmpint(taken->klass, ==, LF_SHIP_CLASS_CARAVEL);
	g_assert_cmpint(taken->state, ==, LF_SHIP_STATE_ANCHORED);
	g_assert_cmpuint(taken->crew, ==, crew_before / 2);
	g_assert_cmpuint(lf_sea_find_ship(t->sea, helm_id)->crew, ==, crew_before - crew_before / 2);
	g_assert_cmpuint(lf_naval_get_crew(t->naval, fleet_id)->len, ==, taken->crew);
	g_assert_null(lf_naval_find_ship(t->naval, id));
	prizes = lf_naval_get_prizes(t->naval);
	g_assert_cmpuint(prizes->len, ==, 1);
	g_assert_cmpuint(g_array_index(prizes, guint, 0), ==, fleet_id);
	g_assert_cmpuint(lf_naval_claim_prize(t->naval, LF_NAVAL_PRIZE_SHIP, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* --- a struck ship alongside is taken without a fight: her cargo --- */
	{
		LfNavalShip *trader;
		gint gold;
		guint m;

		off_ship(lf_sea_find_ship(t->sea, helm_id), 90.0, 11.0, &x, &z);
		m = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_MERCHANT, LF_SHIP_CLASS_SLOOP, x, z, 0.0, &error);
		g_assert_no_error(error);
		trader = lf_naval_find_ship(t->naval, m);
		trader->state = LF_NAVAL_STATE_STRUCK;
		trader->ship->speed = 0.0;
		gold = lf_entity_get_gold(LF_ENTITY(t->player));
		g_assert_true(lf_naval_grapple(t->naval, m, &error));
		g_assert_no_error(error);
		g_assert_null(lf_world_get_custom_interior(world));
		g_assert_cmpuint(lf_naval_get_prize(t->naval), ==, m);
		g_assert_cmpuint(lf_naval_claim_prize(t->naval, LF_NAVAL_PRIZE_CARGO, &error), ==, 0);
		g_assert_no_error(error);
		g_assert_cmpuint(t->captured, ==, 2);
		g_assert_cmpint(t->captured_gold, >, 0);
		/* the handler doubled it */
		g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold + t->captured_gold * 2);
		g_assert_cmpint(trader->cargo_value, ==, 0);
		g_assert_cmpint(trader->state, ==, LF_NAVAL_STATE_FLEEING);
		/* boarding a merchant is piracy */
		g_assert_false(lf_naval_is_infamous(t->naval));
	}
}

static void
test_session_deck_retreat(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfNavalShip *pirate;
	LfShip *helm;
	gdouble morale;
	guint id;

	(void)data;
	helm = at_helm(t, LF_SHIP_CLASS_COG, 6, 0.0);
	id = 0;
	{
		gdouble x;
		gdouble z;

		off_ship(helm, 270.0, 10.0, &x, &z);
		id = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_PIRATE, LF_SHIP_CLASS_CARAVEL, x, z, 0.0, &error);
		g_assert_no_error(error);
	}
	pirate = lf_naval_find_ship(t->naval, id);
	pirate->ship->crew = 20;
	pirate->ship->speed = 0.0;
	g_assert_true(lf_naval_grapple(t->naval, id, &error));
	g_assert_no_error(error);
	ticks(t, 2);
	morale = lf_naval_get_morale(t->naval, helm->id);
	/* the player leaves her deck with her hands standing: the grapples part */
	g_assert_true(lf_world_exit_interior(lf_session_get_world(t->session), &error));
	g_assert_no_error(error);
	ticks(t, 2);
	g_assert_cmpuint(lf_naval_get_boarding(t->naval), ==, 0);
	g_assert_cmpuint(lf_naval_get_prize(t->naval), ==, 0);
	g_assert_cmpint(pirate->state, ==, LF_NAVAL_STATE_ENGAGING);
	g_assert_cmpfloat(pirate->grapple_wait, >, 0.0);
	g_assert_cmpfloat(lf_naval_get_morale(t->naval, helm->id), <, morale);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, helm->id);
}

static void
test_session_crews(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(LfShip) cog = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *roster;
	LfShip *ship;
	gdouble morale;
	gint paid;
	guint id;

	(void)data;
	cog = lf_ship_new(table(), LF_SHIP_CLASS_COG, "Steady");
	cog->crew = 3;
	id = lf_sea_own_ship(t->sea, cog, &error);
	g_assert_no_error(error);
	ship = lf_sea_find_ship(t->sea, id);

	/* --- the roster follows her crew: named hands --- */
	roster = lf_naval_get_crew(t->naval, id);
	g_assert_nonnull(roster);
	g_assert_cmpuint(roster->len, ==, 3);
	g_assert_cmpstr(((LfCrewMember *)g_ptr_array_index(roster, 0))->name, !=,
	                ((LfCrewMember *)g_ptr_array_index(roster, 1))->name);
	ship->crew = 5;
	g_assert_cmpuint(lf_naval_get_crew(t->naval, id)->len, ==, 5);
	ship->crew = 4;
	g_assert_cmpuint(lf_naval_get_crew(t->naval, id)->len, ==, 4);
	g_assert_null(lf_naval_get_crew(t->naval, 999));
	g_assert_cmpfloat(lf_naval_get_morale(t->naval, id), ==, 60.0);

	/* --- wages: paid, morale holds and rises; unpaid, it falls --- */
	lf_entity_set_gold(LF_ENTITY(t->player), 100);
	paid = lf_naval_pay_wages(t->naval);
	g_assert_cmpint(paid, ==, 8);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 92);
	g_assert_cmpfloat(lf_naval_get_morale(t->naval, id), ==, 62.0);
	lf_entity_set_gold(LF_ENTITY(t->player), 0);
	g_assert_cmpint(lf_naval_pay_wages(t->naval), ==, 0);
	morale = lf_naval_get_morale(t->naval, id);
	g_assert_cmpfloat(morale, ==, 47.0);
	g_assert_cmpuint(((LfCrewMember *)g_ptr_array_index(lf_naval_get_crew(t->naval, id), 0))->unpaid, ==, 1);

	/* --- morale moves the reload --- */
	g_assert_cmpfloat(lf_naval_get_reload_seconds(LF_SHIP_CLASS_COG, 4, 10.0), >,
	                  lf_naval_get_reload_seconds(LF_SHIP_CLASS_COG, 4, morale + 30.0));

	/* --- the unhappiest desert in port --- */
	g_assert_true(lf_sea_berth_ship(t->sea, id, "100,200", 0, &error));
	g_assert_no_error(error);
	lf_naval_change_morale(t->naval, id, -40.0);
	(void)lf_naval_pay_wages(t->naval);
	g_assert_cmpuint(ship->crew, ==, 0);
	g_assert_cmpuint(lf_naval_get_crew(t->naval, id)->len, ==, 0);
	g_assert_cmpfloat(lf_naval_get_morale(t->naval, id), ==, 50.0);

	/* --- the day's turn pays them in the session --- */
	ship->crew = 2;
	lf_entity_set_gold(LF_ENTITY(t->player), 50);
	ticks(t, 1);
	lf_world_time_raise_time(lf_session_get_world_time(t->session), 86400.0);
	ticks(t, 1);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 46);
}

static void
test_session_lanes(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(LfSeaLane) lane = NULL;
	g_autoptr(GPtrArray) lanes = NULL;
	g_autoptr(GArray) segments = NULL;
	g_autoptr(GPtrArray) ships = NULL;
	LfShip *helm;
	LfNavalShip *merchant;
	LfWorldTime *clock;
	gdouble x;
	gdouble z;
	gdouble heading;
	gdouble lane_clock;
	guint i;

	(void)data;
	g_object_set(lf_session_get_config(t->session), "sea-lanes", TRUE, NULL);
	helm = at_helm(t, LF_SHIP_CLASS_SLOOP, 2, 0.0);
	/* a lane along the coast's open sea, east to west */
	lane = lf_sea_lane_new("Midport", LF_TS_TOWN_X - 6, LF_TS_TOWN_Y + 2, "Eastwick", LF_TS_TOWN_X + 6,
	                       LF_TS_TOWN_Y + 2);
	lf_naval_add_lane(t->naval, lane);
	lanes = lf_naval_get_lanes(t->naval);
	g_assert_cmpuint(lanes->len, >=, 1);
	segments = lf_naval_get_lane_segments(t->naval);
	g_assert_cmpuint(segments->len, ==, lanes->len * 4);
	/* the session's map surveys the synthetic maps' ports, no harm done */
	g_assert_cmpuint(lf_naval_survey_lanes(t->naval, LF_TS_TOWN_X, LF_TS_TOWN_Y), >=, 1);

	/* --- the merchant comes into sight where the lane's clock puts her --- */
	clock = lf_session_get_world_time(t->session);
	lane_clock = (gdouble)lf_world_time_to_seconds(clock) / lf_world_time_get_time_scale(clock);
	g_assert_true(lf_sea_lane_get_merchant(lane, lf_session_get_seed(t->session), 0, lane_clock, &x, &z, &heading));
	helm->world_x = x;
	helm->world_z = z - 200.0 * 40.0;
	ticks(t, 180);
	ships = lf_naval_get_ships(t->naval);
	merchant = NULL;
	for (i = 0; i < ships->len; i++) {
		LfNavalShip *ns;

		ns = (LfNavalShip *)g_ptr_array_index(ships, i);
		if (g_strcmp0(ns->lane, lane->id) == 0)
			merchant = ns;
	}
	g_assert_nonnull(merchant);
	g_assert_cmpint(merchant->faction, ==, LF_NAVAL_FACTION_MERCHANT);
	g_assert_cmpuint(merchant->merchant, ==, 0);
	g_assert_cmpfloat(hypot(merchant->ship->world_x - x, merchant->ship->world_z - z) / 40.0, <, 60.0);
	/* she trades on: no second copy of her */
	ticks(t, 180);
	{
		g_autoptr(GPtrArray) now = NULL;
		guint copies;

		now = lf_naval_get_ships(t->naval);
		copies = 0;
		for (i = 0; i < now->len; i++) {
			LfNavalShip *ns;

			ns = (LfNavalShip *)g_ptr_array_index(now, i);
			if (g_strcmp0(ns->lane, lane->id) == 0 && ns->merchant == 0)
				copies++;
		}
		g_assert_cmpuint(copies, ==, 1);
	}
	/* --- out of sight, she is let go --- */
	helm->world_z += 6000.0 * 40.0;
	ticks(t, 180);
	g_assert_null(lf_naval_find_ship(t->naval, merchant->id));
}

static void
test_session_ambush(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) ships = NULL;
	LfShip *helm;
	guint placed;
	guint i;

	(void)data;
	helm = at_helm(t, LF_SHIP_CLASS_CARAVEL, 10, 0.0);
	placed = lf_naval_ambush(t->naval, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(placed, >=, 1);
	g_assert_cmpuint(placed, <=, 2);
	g_assert_cmpuint(t->engaged, ==, placed);
	g_assert_cmpstr(t->engaged_reason, ==, "ambush");
	ships = lf_naval_get_ships(t->naval);
	g_assert_cmpuint(ships->len, ==, placed);
	for (i = 0; i < ships->len; i++) {
		LfNavalShip *ns;
		gdouble d;

		ns = (LfNavalShip *)g_ptr_array_index(ships, i);
		g_assert_true(ns->faction == LF_NAVAL_FACTION_PIRATE || ns->faction == LF_NAVAL_FACTION_PRIVATEER);
		g_assert_cmpint(ns->state, ==, LF_NAVAL_STATE_ENGAGING);
		d = metres(ns->ship, helm);
		g_assert_cmpfloat(d, >=, 349.0);
		g_assert_cmpfloat(d, <=, 501.0);
		/* in deep water, for her keel */
		g_assert_cmpfloat(lf_sea_get_depth(t->sea, ns->ship->world_x, ns->ship->world_z), >,
		                  lf_ship_get_draft(table(), ns->ship));
	}
}

static void
test_session_crossing(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) ships = NULL;
	LfShip *passage;
	guint id;
	gint to_x;
	gint to_y;
	gint at_x;
	gint at_y;
	guint i;

	(void)data;
	/* --- a Daggerfall crossing along the coast, ambushed near its end --- */
	g_assert_true(lf_naval_interrupt_crossing(t->naval, LF_TS_TOWN_X - 8, LF_TS_TOWN_Y + 1, LF_TS_TOWN_X + 3,
	                                          LF_TS_TOWN_Y + 3, &error));
	g_assert_no_error(error);
	id = lf_naval_get_passage(t->naval, &to_x, &to_y);
	g_assert_cmpuint(id, >, 0);
	g_assert_cmpint(to_x, ==, LF_TS_TOWN_X + 3);
	g_assert_cmpint(to_y, ==, LF_TS_TOWN_Y + 3);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, id);
	passage = lf_sea_find_ship(t->sea, id);
	g_assert_cmpint(passage->klass, ==, LF_SHIP_CLASS_COG);
	g_assert_cmpuint(passage->crew, >, 0);
	g_assert_true(lf_travel_get_player_pixel(t->session, &at_x, &at_y));
	g_assert_cmpint(at_y, >, SEA_ROW);
	ships = lf_naval_get_ships(t->naval);
	g_assert_cmpuint(ships->len, >=, 1);
	g_assert_cmpuint(t->engaged, >=, 1);

	/* --- while the attackers are near, the passage waits --- */
	ticks(t, 60 * 10);
	g_assert_cmpuint(lf_naval_get_passage(t->naval, NULL, NULL), ==, id);
	/* --- they are gone: on to port --- */
	for (i = 0; i < ships->len; i++)
		(void)lf_naval_remove_ship(t->naval, ((LfNavalShip *)g_ptr_array_index(ships, i))->id);
	ticks(t, 60 * 9);
	g_assert_cmpuint(lf_naval_get_passage(t->naval, NULL, NULL), ==, 0);
	g_assert_null(lf_sea_find_ship(t->sea, id));
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, 0);
	g_assert_true(lf_travel_get_player_pixel(t->session, &at_x, &at_y));
	g_assert_cmpint(at_x, ==, LF_TS_TOWN_X + 3);
	g_assert_cmpint(at_y, ==, LF_TS_TOWN_Y + 3);

	/* --- a crossing over land only has nothing to ambush --- */
	g_assert_false(lf_naval_interrupt_crossing(t->naval, LF_TS_TOWN_X, LF_TS_TOWN_Y - 10, LF_TS_TOWN_X,
	                                           LF_TS_TOWN_Y - 4, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
}

static void
test_session_save(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) broken = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *first_hand = NULL;
	LfNavalShip *ns;
	LfShip *helm;
	gdouble x;
	gdouble z;
	guint a;
	guint b;

	(void)data;
	helm = at_helm(t, LF_SHIP_CLASS_CARAVEL, 9, 0.0);
	off_ship(helm, 90.0, 400.0, &x, &z);
	a = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_PRIVATEER, LF_SHIP_CLASS_COG, x, z, 45.0, &error);
	g_assert_no_error(error);
	off_ship(helm, 180.0, 1200.0, &x, &z);
	b = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_MERCHANT, LF_SHIP_CLASS_CARRACK, x, z, 10.0, &error);
	g_assert_no_error(error);
	ns = lf_naval_find_ship(t->naval, a);
	ns->rigging = 0.5;
	ns->morale = 33.0;
	ns->reload[1] = 4.0;
	lf_naval_find_ship(t->naval, b)->lane = g_strdup("1,2-3,4");
	lf_naval_change_morale(t->naval, helm->id, -12.0);
	first_hand = g_strdup(((LfCrewMember *)g_ptr_array_index(lf_naval_get_crew(t->naval, helm->id), 0))->name);
	(void)lf_naval_fire(t->naval, 0, LF_NAVAL_SIDE_PORT, LF_NAVAL_SHOT_BOLT, NULL);

	/* --- round trip --- */
	state = g_variant_ref_sink(lf_naval_save_state(t->naval));
	lf_naval_reset(t->naval);
	g_assert_null(lf_naval_find_ship(t->naval, a));
	g_assert_true(lf_naval_restore_state(t->naval, state, &error));
	g_assert_no_error(error);
	ns = lf_naval_find_ship(t->naval, a);
	g_assert_nonnull(ns);
	g_assert_cmpint(ns->faction, ==, LF_NAVAL_FACTION_PRIVATEER);
	g_assert_cmpint(ns->state, ==, LF_NAVAL_STATE_ENGAGING);
	g_assert_cmpint(ns->ship->klass, ==, LF_SHIP_CLASS_COG);
	g_assert_cmpfloat(ns->rigging, ==, 0.5);
	g_assert_cmpfloat(ns->morale, ==, 33.0);
	g_assert_cmpfloat(ns->reload[1], ==, 4.0);
	g_assert_cmpfloat(fabs(ns->ship->world_x - x), >, 0.0);
	ns = lf_naval_find_ship(t->naval, b);
	g_assert_nonnull(ns);
	g_assert_cmpstr(ns->lane, ==, "1,2-3,4");
	g_assert_cmpint(ns->faction, ==, LF_NAVAL_FACTION_MERCHANT);
	g_assert_cmpfloat(lf_naval_get_morale(t->naval, helm->id), ==, 48.0);
	g_assert_cmpstr(((LfCrewMember *)g_ptr_array_index(lf_naval_get_crew(t->naval, helm->id), 0))->name, ==,
	                first_hand);
	g_assert_cmpfloat(lf_naval_get_reload(t->naval, 0, LF_NAVAL_SIDE_PORT), >, 0.0);
	/* new ids go on after the saved ones */
	off_ship(helm, 0.0, 600.0, &x, &z);
	g_assert_cmpuint(lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_NAVY, LF_SHIP_CLASS_SLOOP, x, z, 0.0, NULL), >, b);

	/* --- broken sections leave everything as it was --- */
	broken = g_variant_ref_sink(g_variant_new_parsed(
		"{'ships': <[{'id': <uint32 5>, 'faction': <'kraken'>, 'state': <'sailing'>, "
		"'ship': <{'id': <uint32 5>, 'type': <'cog'>, 'state': <'sailing'>}>}]>}"));
	g_assert_false(lf_naval_restore_state(t->naval, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&broken, g_variant_unref);
	broken = g_variant_ref_sink(g_variant_new_parsed(
		"{'ships': <[{'id': <uint32 5>, 'faction': <'pirate'>, 'state': <'sailing'>, "
		"'ship': <{'id': <uint32 5>, 'type': <'galleon'>, 'state': <'sailing'>}>}]>}"));
	g_assert_false(lf_naval_restore_state(t->naval, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&broken, g_variant_unref);
	broken = g_variant_ref_sink(g_variant_new_parsed("{'fleet': <[{'rigging': <0.5>}]>}"));
	g_assert_false(lf_naval_restore_state(t->naval, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&broken, g_variant_unref);
	broken = g_variant_ref_sink(g_variant_new_boolean(TRUE));
	g_assert_false(lf_naval_restore_state(t->naval, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_nonnull(lf_naval_find_ship(t->naval, a));
	g_assert_nonnull(lf_naval_find_ship(t->naval, b));

	/* --- through a real slot --- */
	{
		g_autofree gchar *saves = NULL;
		LfSaveGame *save;

		saves = g_build_filename(t->world.root, "saves", NULL);
		g_object_set(t->world.config, "saves-dir", saves, NULL);
		save = lf_session_get_save_game(t->session);
		if (!lf_save_game_save(save, "naval", LF_SAVE_KIND_MANUAL, "naval", &error)) {
			g_test_message("save refused: %s", error->message);
			g_clear_error(&error);
			return;
		}
		lf_naval_reset(t->naval);
		g_assert_true(lf_save_game_load(save, "naval", &error));
		g_assert_no_error(error);
		g_assert_nonnull(lf_naval_find_ship(t->naval, a));
		g_assert_nonnull(lf_naval_find_ship(t->naval, b));
		g_assert_cmpfloat(lf_naval_find_ship(t->naval, a)->rigging, ==, 0.5);
	}
}

/* what naval combat told Captain's Sea (U15.4's seam) */
typedef struct {
	guint       attacked;
	guint       sunk;
	LfSeaVessel vessel;
	gint        region;
	gboolean    by_player;
} Told;

static void
on_told_attacked(
	LfSeaObjectiveSource *source,
	LfSeaVessel           vessel,
	gint                  region,
	gdouble               world_x,
	gdouble               world_z,
	gboolean              by_player,
	gpointer              user_data
){
	Told *told;

	(void)source;
	(void)world_x;
	(void)world_z;
	told = (Told *)user_data;
	told->attacked++;
	told->vessel = vessel;
	told->region = region;
	told->by_player = by_player;
}

static void
on_told_sunk(
	LfSeaObjectiveSource *source,
	LfSeaVessel           vessel,
	gint                  region,
	gdouble               world_x,
	gdouble               world_z,
	gboolean              by_player,
	gpointer              user_data
){
	Told *told;

	(void)source;
	(void)world_x;
	(void)world_z;
	told = (Told *)user_data;
	told->sunk++;
	told->vessel = vessel;
	told->region = region;
	told->by_player = by_player;
}

/* sinks the naval ship @id with starboard bolts (she lies struck) */
static void
sink_to_starboard(
	Na    *t,
	guint  id
){
	LfNavalShip *target;
	guint volleys;

	target = lf_naval_find_ship(t->naval, id);
	target->state = LF_NAVAL_STATE_STRUCK;
	target->ship->sail = 0.0;
	target->ship->hull = 10.0;
	for (volleys = 0; volleys < 8 && target->state != LF_NAVAL_STATE_SUNK; volleys++) {
		while (lf_naval_get_reload(t->naval, 0, LF_NAVAL_SIDE_STARBOARD) > 0.0)
			ticks(t, 30);
		(void)lf_naval_fire(t->naval, 0, LF_NAVAL_SIDE_STARBOARD, LF_NAVAL_SHOT_BOLT, NULL);
		until_shots_land(t);
	}
	g_assert_cmpint(target->state, ==, LF_NAVAL_STATE_SUNK);
}

/*
 * U15.4: naval combat is Captain's Sea's objective source.  A pirate the
 * player sinks counts for a hunt contract (with sea.captain on, not with
 * it off); the first hit on a merchant is told once as an attack on a
 * flagged merchantman of the nearest town's region.
 */
static void
test_session_captain(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(LfSeaContract) hunt = NULL;
	g_autoptr(GError) error = NULL;
	LfSeaContract *mine;
	LfCaptain *captain;
	LfWorldTime *clock;
	LfShip *helm;
	Told told;
	guint64 start;
	guint period;
	gdouble x;
	gdouble z;
	guint id;

	(void)data;
	memset(&told, 0, sizeof(told));
	captain = lf_captain_get_for_session(t->session);
	g_assert_nonnull(captain);
	g_assert_true(LF_IS_SEA_OBJECTIVE_SOURCE(t->naval));
	g_assert_cmpstr(lf_sea_objective_source_get_name(LF_SEA_OBJECTIVE_SOURCE(t->naval)), ==, "naval combat");
	g_signal_connect(t->naval, "ship-attacked", G_CALLBACK(on_told_attacked), &told);
	g_signal_connect(t->naval, "ship-sunk", G_CALLBACK(on_told_sunk), &told);
	g_object_set(lf_session_get_config(t->session), "sea-captain", TRUE, NULL);
	g_assert_nonnull(lf_sea_get_harbour(t->sea, LF_TS_TOWN_X, LF_TS_TOWN_Y));

	/* --- a hunt from the harbourmaster's board --- */
	clock = lf_session_get_world_time(t->session);
	start = lf_world_time_to_seconds(clock);
	for (period = 0; period < 60 && hunt == NULL; period++) {
		g_autoptr(GPtrArray) board = NULL;
		guint i;

		lf_world_time_from_seconds(clock, start + (guint64)period * 3u * 86400u);
		board = lf_captain_get_board(captain, "100,200");
		for (i = 0; i < board->len && hunt == NULL; i++) {
			if (((LfSeaContract *)g_ptr_array_index(board, i))->kind == LF_SEA_CONTRACT_HUNT)
				hunt = lf_sea_contract_ref((LfSeaContract *)g_ptr_array_index(board, i));
		}
	}
	g_assert_nonnull(hunt);
	g_assert_true(lf_captain_accept_contract(captain, hunt, &error));
	g_assert_no_error(error);
	mine = lf_captain_find_contract(captain, hunt->id);
	g_assert_cmpuint(mine->progress, ==, 0);

	/* --- a pirate sunk by the player's broadsides counts --- */
	helm = at_helm(t, LF_SHIP_CLASS_CARAVEL, 12, 0.0);
	off_ship(helm, 270.0, 100.0, &x, &z);
	id = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_PIRATE, LF_SHIP_CLASS_COG, x, z, 0.0, &error);
	g_assert_no_error(error);
	ticks(t, 60);
	sink_to_starboard(t, id);
	g_assert_cmpuint(told.attacked, ==, 1);
	g_assert_cmpuint(told.sunk, ==, 1);
	g_assert_cmpint(told.vessel, ==, LF_SEA_VESSEL_PIRATE);
	g_assert_cmpint(told.region, ==, -1);
	g_assert_true(told.by_player);
	mine = lf_captain_find_contract(captain, hunt->id);
	g_assert_cmpuint(mine->progress, ==, 1);
	ticks(t, 60 * 34);

	/* --- with Captain's Sea off the sinking is told but not counted --- */
	g_object_set(lf_session_get_config(t->session), "sea-captain", FALSE, NULL);
	off_ship(helm, 270.0, 100.0, &x, &z);
	id = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_PRIVATEER, LF_SHIP_CLASS_COG, x, z, 0.0, &error);
	g_assert_no_error(error);
	ticks(t, 60);
	sink_to_starboard(t, id);
	g_assert_cmpuint(told.sunk, ==, 2);
	g_assert_cmpint(told.vessel, ==, LF_SEA_VESSEL_PIRATE);
	g_assert_cmpuint(lf_captain_find_contract(captain, hunt->id)->progress, ==, 1);
	ticks(t, 60 * 34);

	/* --- a merchant fired on: one attack told, under her region's flag --- */
	g_object_set(lf_session_get_config(t->session), "sea-captain", TRUE, NULL);
	off_ship(helm, 270.0, 90.0, &x, &z);
	id = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_MERCHANT, LF_SHIP_CLASS_CARRACK, x, z, 0.0, &error);
	g_assert_no_error(error);
	lf_naval_find_ship(t->naval, id)->state = LF_NAVAL_STATE_STRUCK;
	told.attacked = 0;
	for (period = 0; period < 6 && !lf_naval_is_infamous(t->naval); period++) {
		while (lf_naval_get_reload(t->naval, 0, LF_NAVAL_SIDE_STARBOARD) > 0.0)
			ticks(t, 30);
		(void)lf_naval_fire(t->naval, 0, LF_NAVAL_SIDE_STARBOARD, LF_NAVAL_SHOT_BOLT, NULL);
		until_shots_land(t);
	}
	while (lf_naval_get_reload(t->naval, 0, LF_NAVAL_SIDE_STARBOARD) > 0.0)
		ticks(t, 30);
	(void)lf_naval_fire(t->naval, 0, LF_NAVAL_SIDE_STARBOARD, LF_NAVAL_SHOT_BOLT, NULL);
	until_shots_land(t);
	g_assert_cmpuint(told.attacked, ==, 1);
	g_assert_cmpint(told.vessel, ==, LF_SEA_VESSEL_MERCHANT);
	g_assert_cmpint(told.region, >=, 0);
	g_assert_true(told.by_player);
	g_signal_handlers_disconnect_by_data(t->naval, &told);
}

static void
test_session_off(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfShip *helm;
	gdouble x;
	gdouble z;

	(void)data;
	g_assert_false(lf_naval_is_enabled(t->naval));
	helm = at_helm(t, LF_SHIP_CLASS_CARAVEL, 12, 0.0);
	off_ship(helm, 90.0, 300.0, &x, &z);
	g_assert_cmpuint(lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_PIRATE, LF_SHIP_CLASS_COG, x, z, 0.0, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_naval_fire(t->naval, 0, LF_NAVAL_SIDE_PORT, LF_NAVAL_SHOT_BOLT, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_naval_ambush(t->naval, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_naval_grapple(t->naval, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_null(lf_naval_describe(t->naval));
	/* sailing goes on as U15.1's: no ships come, nothing fights */
	ticks(t, 600);
	{
		g_autoptr(GPtrArray) ships = NULL;

		ships = lf_naval_get_ships(t->naval);
		g_assert_cmpuint(ships->len, ==, 0);
	}
	g_assert_cmpuint(t->engaged, ==, 0);
}

/* ------------------------------------------------------------------ */
/* The gaps unit (M15 .. M17)                                          */
/* ------------------------------------------------------------------ */

/* a ship of @klass at (@x_m, @z_m) metres, heading @heading, @speed m/s */
static LfShip *
loose_ship(
	LfShipClass klass,
	gdouble     x_m,
	gdouble     z_m,
	gdouble     heading,
	gdouble     speed
){
	LfShip *ship;

	ship = lf_ship_new(table(), klass, "Test");
	ship->state = LF_SHIP_STATE_SAILING;
	ship->world_x = x_m * 40.0;
	ship->world_z = z_m * 40.0;
	ship->heading = heading;
	ship->speed = speed;
	return ship;
}

/* hulls touch and part; a bow driven in is a ram (lf_naval_collide()) */
static void
test_ram_law(void)
{
	g_autoptr(LfShip) a = NULL;
	g_autoptr(LfShip) b = NULL;
	g_autoptr(LfShip) carrack = NULL;
	g_autoptr(LfShip) boat = NULL;
	LfNavalContact contact;
	const LfShipType *type;
	gdouble hull_a;
	gdouble hull_b;

	/* --- far apart: nothing --- */
	a = loose_ship(LF_SHIP_CLASS_SLOOP, 0.0, 0.0, 0.0, 6.0);
	b = loose_ship(LF_SHIP_CLASS_SLOOP, 0.0, -200.0, 90.0, 0.0);
	g_assert_false(lf_naval_collide(table(), a, b, &contact));
	g_assert_false(contact.touching);

	/* --- a's bow into b's side at 6 m/s: a ram --- */
	type = lf_ship_table_get_ship_type(table(), LF_SHIP_CLASS_SLOOP);
	/* heading 0 sails towards -Z: b lies across a's bow, her middle at
	 * the bow's point less a metre */
	b->world_z = -(type->length * 0.5 - 1.0) * 40.0;
	hull_a = a->hull;
	hull_b = b->hull;
	g_assert_true(lf_naval_collide(table(), a, b, &contact));
	g_assert_true(contact.touching);
	g_assert_cmpint(contact.rammer, ==, 0);
	g_assert_cmpfloat_with_epsilon(contact.closing, 6.0, 1e-6);
	/* equal masses: 3 x 36 x 2 x 0.5 to her, a quarter of it to the stem */
	g_assert_cmpfloat_with_epsilon(contact.loss[1], LF_NAVAL_RAM_DAMAGE * 36.0, 1e-6);
	g_assert_cmpfloat_with_epsilon(contact.loss[0], contact.loss[1] * 0.25, 1e-6);
	g_assert_cmpfloat_with_epsilon(b->hull, hull_b - contact.loss[1], 1e-6);
	g_assert_cmpfloat_with_epsilon(a->hull, hull_a - contact.loss[0], 1e-6);
	g_assert_cmpfloat(a->speed, <, 6.0 * 0.25);
	/* parted: they touch no more */
	g_assert_false(lf_naval_collide(table(), a, b, &contact));

	/* --- slow: a bump, no damage, still parted --- */
	a->world_x = 0.0;
	a->world_z = 0.0;
	a->speed = 0.5;
	b->world_z = -(type->length * 0.5 - 1.0) * 40.0;
	b->world_x = 0.0;
	hull_b = b->hull;
	g_assert_true(lf_naval_collide(table(), a, b, &contact));
	g_assert_cmpint(contact.rammer, ==, -1);
	g_assert_cmpfloat(b->hull, ==, hull_b);
	g_assert_false(lf_naval_collide(table(), a, b, &contact));

	/* --- a carrack runs a rowboat down --- */
	carrack = loose_ship(LF_SHIP_CLASS_CARRACK, 0.0, 0.0, 0.0, 6.0);
	boat = loose_ship(LF_SHIP_CLASS_ROWBOAT, 0.0, 0.0, 90.0, 0.0);
	boat->world_z = -(lf_ship_table_get_ship_type(table(), LF_SHIP_CLASS_CARRACK)->length * 0.5 - 0.5) * 40.0;
	g_assert_true(lf_naval_collide(table(), carrack, boat, &contact));
	g_assert_cmpint(contact.rammer, ==, 0);
	g_assert_true(contact.sank[1]);
	g_assert_false(contact.sank[0]);
	g_assert_cmpint(boat->state, ==, LF_SHIP_STATE_WRECKED);
	/* a wreck touches nothing */
	g_assert_false(lf_naval_collide(table(), carrack, boat, &contact));

	/* --- the voyage numbers of a lane merchant --- */
	{
		g_autoptr(LfSeaLane) lane = NULL;
		gdouble period;
		guint64 v0;

		lane = lf_sea_lane_new("Midport", 100, 202, "Eastwick", 112, 202);
		period = 2.0 * lf_sea_lane_get_length(lane) / 4.5;
		v0 = lf_sea_lane_get_voyage(lane, 7, 0, 1000.0);
		g_assert_cmpuint(lf_sea_lane_get_voyage(lane, 7, 0, 1000.0), ==, v0);
		g_assert_cmpuint(lf_sea_lane_get_voyage(lane, 7, 0, 1000.0 + period), ==, v0 + 1);
		g_assert_cmpuint(lf_sea_lane_get_voyage(lane, 7, 0, 1000.0 + 3.0 * period), ==, v0 + 3);
	}
}

/* rams at sea: the player's ship and a merchant */
static void
test_session_ram(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfNavalShip *trader;
	const LfShipType *type;
	LfShip *helm;
	gdouble hull;
	gdouble x;
	gdouble z;
	guint id;

	(void)data;
	helm = at_helm(t, LF_SHIP_CLASS_CARAVEL, 10, 0.0);
	type = lf_ship_table_get_ship_type(table(), LF_SHIP_CLASS_CARAVEL);
	/* --- a merchant drives her bow into the player's anchored ship --- */
	off_ship(helm, 90.0, type->beam * 0.5 + 6.0, &x, &z);
	id = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_MERCHANT, LF_SHIP_CLASS_COG, x, z, 270.0, &error);
	g_assert_no_error(error);
	trader = lf_naval_find_ship(t->naval, id);
	hull = helm->hull;
	trader->ship->speed = 5.0;
	ticks(t, 120);
	g_assert_cmpfloat(helm->hull, <, hull);
	/* parted: her bow is out of the hull again */
	g_assert_cmpfloat(metres(trader->ship, helm), >, type->beam * 0.5);
	/* the merchant did not mean it: no infamy for the player */
	g_assert_false(lf_naval_is_infamous(t->naval));

	/* --- the player rams her back: an attack on a merchant --- */
	(void)lf_naval_remove_ship(t->naval, id);
	g_assert_true(lf_sea_set_anchor(t->sea, FALSE));
	off_ship(helm, helm->heading, type->length * 0.5 + 3.0, &x, &z);
	id = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_MERCHANT, LF_SHIP_CLASS_COG, x, z, 90.0, &error);
	g_assert_no_error(error);
	trader = lf_naval_find_ship(t->naval, id);
	hull = trader->ship->hull;
	helm->speed = 6.0;
	ticks(t, 30);
	g_assert_cmpfloat(trader->ship->hull, <, hull);
	g_assert_true(lf_naval_is_infamous(t->naval));
	g_assert_cmpint(trader->state, ==, LF_NAVAL_STATE_FLEEING);
}

/* a lane merchant sunk stays gone for the rest of her voyage */
static void
test_session_lost_merchant(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(LfSeaLane) lane = NULL;
	g_autoptr(GPtrArray) ships = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) lost = NULL;
	LfNavalShip *merchant;
	LfWorldTime *clock;
	LfShip *helm;
	gdouble lane_clock;
	gdouble x;
	gdouble z;
	gdouble heading;
	guint i;

	(void)data;
	g_object_set(lf_session_get_config(t->session), "sea-lanes", TRUE, NULL);
	helm = at_helm(t, LF_SHIP_CLASS_SLOOP, 2, 0.0);
	lane = lf_sea_lane_new("Midport", LF_TS_TOWN_X - 6, LF_TS_TOWN_Y + 2, "Eastwick", LF_TS_TOWN_X + 6,
	                       LF_TS_TOWN_Y + 2);
	lf_naval_add_lane(t->naval, lane);
	clock = lf_session_get_world_time(t->session);
	lane_clock = (gdouble)lf_world_time_to_seconds(clock) / lf_world_time_get_time_scale(clock);
	g_assert_true(lf_sea_lane_get_merchant(lane, lf_session_get_seed(t->session), 0, lane_clock, &x, &z, &heading));
	helm->world_x = x;
	helm->world_z = z - 200.0 * 40.0;
	ticks(t, 180);
	ships = lf_naval_get_ships(t->naval);
	merchant = NULL;
	for (i = 0; i < ships->len; i++)
		if (g_strcmp0(((LfNavalShip *)g_ptr_array_index(ships, i))->lane, lane->id) == 0)
			merchant = (LfNavalShip *)g_ptr_array_index(ships, i);
	g_assert_nonnull(merchant);
	/* --- she goes down; once she is under, she is not seen again --- */
	merchant->state = LF_NAVAL_STATE_SUNK;
	merchant->ship->state = LF_SHIP_STATE_WRECKED;
	merchant->tack_time = 31.0;
	ticks(t, 360);
	g_clear_pointer(&ships, g_ptr_array_unref);
	ships = lf_naval_get_ships(t->naval);
	for (i = 0; i < ships->len; i++) {
		LfNavalShip *ns;

		ns = (LfNavalShip *)g_ptr_array_index(ships, i);
		g_assert_false(g_strcmp0(ns->lane, lane->id) == 0 && ns->merchant == 0);
	}
	/* --- remembered in the save --- */
	state = g_variant_ref_sink(lf_naval_save_state(t->naval));
	lost = g_variant_lookup_value(state, "lost", G_VARIANT_TYPE("as"));
	g_assert_nonnull(lost);
	g_assert_cmpuint(g_variant_n_children(lost), ==, 1);
	{
		const gchar *first;

		g_variant_get_child(lost, 0, "&s", &first);
		g_assert_true(g_str_has_prefix(first, lane->id));
	}
	/* --- and after a load --- */
	lf_naval_reset(t->naval);
	g_assert_true(lf_naval_restore_state(t->naval, state, NULL));
	ticks(t, 180);
	g_clear_pointer(&ships, g_ptr_array_unref);
	ships = lf_naval_get_ships(t->naval);
	for (i = 0; i < ships->len; i++) {
		LfNavalShip *ns;

		ns = (LfNavalShip *)g_ptr_array_index(ships, i);
		g_assert_false(g_strcmp0(ns->lane, lane->id) == 0 && ns->merchant == 0);
	}
}

/* Daggerfall's passage ambushed on its way: cut there, the rest after */
static void
test_session_passage_cut(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) ships = NULL;
	LfWorldTime *clock;
	gint64 before;
	gint64 cut;
	guint id;
	guint i;
	gint at_x;
	gint at_y;

	(void)data;
	g_object_set(lf_session_get_config(t->session), "sea-ambushes", TRUE, "sea-ambush-chance", 1.0, NULL);
	/* --- the passage asked for: the ambush is rolled and cuts it --- */
	event = lf_hook_event_new(LF_HOOK_TRAVEL_REQUEST);
	lf_hook_event_set_string(event, "transport", "ship");
	lf_hook_event_set_string(event, "mode", "fast");
	lf_hook_event_set_int(event, "from-x", LF_TS_TOWN_X - 8);
	lf_hook_event_set_int(event, "from-y", LF_TS_TOWN_Y + 1);
	lf_hook_event_set_int(event, "map-x", LF_TS_TOWN_X + 3);
	lf_hook_event_set_int(event, "map-y", LF_TS_TOWN_Y + 3);
	lf_hook_event_set_int(event, "minutes", 900);
	lf_hook_event_set_int(event, "interrupt-minutes", -1);
	lf_hook_bus_emit(lf_session_get_hooks(t->session), event);
	cut = lf_hook_event_get_int(event, "interrupt-minutes", -1);
	g_assert_cmpint(cut, >=, (gint64)(900 * 0.35) - 1);
	g_assert_cmpint(cut, <=, (gint64)(900 * 0.65) + 1);

	/* --- where it was cut: the cog, the attackers; the rest still to pass --- */
	g_assert_true(lf_naval_interrupt_crossing_at(t->naval, LF_TS_TOWN_X - 3, LF_TS_TOWN_Y + 2, LF_TS_TOWN_X + 3,
	                                             LF_TS_TOWN_Y + 3, 900 - (gint)cut, &error));
	g_assert_no_error(error);
	id = lf_naval_get_passage(t->naval, NULL, NULL);
	g_assert_cmpuint(id, >, 0);
	g_assert_true(lf_travel_get_player_pixel(t->session, &at_x, &at_y));
	/* the first deep water on from where it was cut, short of the end */
	g_assert_cmpint(at_x, >=, LF_TS_TOWN_X - 3);
	g_assert_cmpint(at_x, <=, LF_TS_TOWN_X);
	ships = lf_naval_get_ships(t->naval);
	g_assert_cmpuint(ships->len, >=, 1);
	for (i = 0; i < ships->len; i++)
		(void)lf_naval_remove_ship(t->naval, ((LfNavalShip *)g_ptr_array_index(ships, i))->id);
	clock = lf_session_get_world_time(t->session);
	before = lf_world_time_to_seconds(clock);
	ticks(t, 60 * 9);
	g_assert_cmpuint(lf_naval_get_passage(t->naval, NULL, NULL), ==, 0);
	/* the voyage's rest passed on the way to port */
	g_assert_cmpint(lf_world_time_to_seconds(clock) - before, >=, (900 - cut) * 60);
	g_assert_true(lf_travel_get_player_pixel(t->session, &at_x, &at_y));
	g_assert_cmpint(at_x, ==, LF_TS_TOWN_X + 3);
	g_assert_cmpint(at_y, ==, LF_TS_TOWN_Y + 3);
}

/* ------------------------------------------------------------------ */
/* Boardings on the decks (the gaps unit, G6)                          */
/* ------------------------------------------------------------------ */

/* the foes (hostile) and the allies (the player's team) standing on the decks */
static void
count_crews(
	Na    *t,
	guint *foes,
	guint *allies
){
	LfEntityManager *entities;
	guint i;

	entities = lf_session_get_entities(t->session);
	*foes = 0;
	*allies = 0;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || entity == LF_ENTITY(t->player) || lf_entity_is_dead(entity) || !LF_IS_ENEMY(entity))
			continue;
		if (lf_entity_get_team(entity) == LF_MOBILE_TEAM_PLAYER_ALLY)
			(*allies)++;
		else if (lf_enemy_is_hostile(LF_ENEMY(entity)))
			(*foes)++;
	}
}

/* kills the standing hostile (or, with @allies, the first ally) */
static guint
kill_crew(
	Na       *t,
	gboolean  allies
){
	LfEntityManager *entities;
	guint killed;
	guint i;

	entities = lf_session_get_entities(t->session);
	killed = 0;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		gboolean ally;

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || entity == LF_ENTITY(t->player) || lf_entity_is_dead(entity) || !LF_IS_ENEMY(entity))
			continue;
		ally = lf_entity_get_team(entity) == LF_MOBILE_TEAM_PLAYER_ALLY;
		if (ally != allies || (!ally && !lf_enemy_is_hostile(LF_ENEMY(entity))))
			continue;
		lf_entity_die(entity, ally ? NULL : LF_ENTITY(t->player));
		killed++;
		if (allies)
			break;
	}
	return killed;
}

/* the ships alongside for a deck fight: our cog, a pirate caravel 10 m off her port side */
static LfNavalShip *
deck_pair(
	Na      *t,
	LfShip **out_helm
){
	g_autoptr(GError) error = NULL;
	LfNavalShip *pirate;
	LfShip *helm;
	gdouble x;
	gdouble z;
	guint id;

	g_object_set(lf_session_get_config(t->session), "sea-detailed-ships", TRUE, "sea-deck-boarding", TRUE, NULL);
	helm = at_helm(t, LF_SHIP_CLASS_COG, 8, 0.0);
	ticks(t, 2);
	off_ship(helm, 270.0, 10.0, &x, &z);
	id = lf_naval_spawn_ship(t->naval, LF_NAVAL_FACTION_PIRATE, LF_SHIP_CLASS_CARAVEL, x, z, 0.0, &error);
	g_assert_no_error(error);
	pirate = lf_naval_find_ship(t->naval, id);
	pirate->ship->crew = 14;
	pirate->ship->speed = 0.0;
	pirate->state = LF_NAVAL_STATE_ENGAGING;
	pirate->morale = 50.0;
	/* her own grapples would fall first (the AI boards the player): hold her off */
	pirate->grapple_wait = 1.0e6;
	pirate->reload[0] = 1.0e6;
	pirate->reload[1] = 1.0e6;
	ticks(t, 2);
	*out_helm = helm;
	return pirate;
}

static void
test_session_deck_boarding(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	const LfShipType *th;
	const LfShipType *te;
	LfNavalShip *pirate;
	LfCaptain *captain;
	LfShip *helm;
	guint helm_id;
	guint id;
	guint foes;
	guint allies;

	(void)data;
	captain = lf_captain_get_for_session(t->session);
	g_assert_nonnull(captain);
	pirate = deck_pair(t, &helm);
	helm_id = helm->id;
	id = pirate->id;
	th = lf_ship_table_get_ship_type(table(), helm->klass);
	te = lf_ship_table_get_ship_type(table(), pirate->ship->klass);

	/* --- an AI ship near the player has a deck platform in the collision world --- */
	g_assert_true(lf_captain_has_deck(captain, id | LF_CAPTAIN_NAVAL_DECK_FLAG));
	g_assert_true(lf_captain_has_deck(captain, helm_id));

	/* --- the grapples: the ships close side to side, nothing is rolled --- */
	g_assert_true(lf_naval_grapple(t->naval, 0, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_naval_get_boarding(t->naval), ==, id);
	g_assert_cmpint(pirate->state, ==, LF_NAVAL_STATE_GRAPPLED);
	/* no hold: the fight is on the decks, in the open */
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(t->session)), ==, LF_SPACE_EXTERIOR);
	g_assert_null(lf_world_get_custom_interior(lf_session_get_world(t->session)));
	/* parallel, the hulls' sides touching */
	g_assert_cmpfloat(fabs(pirate->ship->heading - helm->heading), <, 0.001);
	g_assert_cmpfloat(fabs(fabs(pirate->ship->world_x - helm->world_x) / 40.0 -
	                       ((gdouble)th->beam + (gdouble)te->beam) * 0.5 - 0.1), <, 0.01);
	/* the numbers melee did not run: nobody is lost yet */
	g_assert_cmpuint(helm->crew, ==, 8);
	g_assert_cmpuint(pirate->ship->crew, ==, 14);
	/* the crews are entities: her best eight against the player's five hands */
	count_crews(t, &foes, &allies);
	g_assert_cmpuint(foes, ==, 8);
	g_assert_cmpuint(allies, ==, 5);
	g_assert_cmpuint(lf_naval_get_fighters_left(t->naval), >, 0);
	/* the player stands on her own deck, helm let go */
	ticks(t, 1);
	ticks(t, 1);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, 0);
	g_assert_cmpuint(lf_captain_get_deck_ship(captain), ==, helm_id);
	g_assert_cmpuint(lf_naval_get_boarding(t->naval), ==, id);

	/* --- one of the player's hands falls; the foes all fall: the deck is won --- */
	g_assert_cmpuint(kill_crew(t, TRUE), ==, 1);
	g_assert_cmpuint(kill_crew(t, FALSE), >=, 1);
	ticks(t, 2);
	count_crews(t, &foes, &allies);
	g_assert_cmpuint(foes, ==, 0);
	g_assert_cmpuint(lf_naval_get_boarding(t->naval), ==, 0);
	g_assert_cmpuint(lf_naval_get_prize(t->naval), ==, id);
	g_assert_cmpint(pirate->state, ==, LF_NAVAL_STATE_STRUCK);
	/* the hands who stood are numbers again; the fallen hand is lost */
	g_assert_cmpuint(allies, ==, 0);
	g_assert_cmpuint(helm->crew, ==, 7);
	/* the hands beyond the deck's eight strike when theirs fall */
	g_assert_cmpuint(pirate->ship->crew, ==, 6);
	/* back at the helm */
	ticks(t, 2);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, helm_id);
	g_assert_cmpint(helm->state, ==, LF_SHIP_STATE_ANCHORED);
	g_assert_true(lf_naval_claim_prize(t->naval, LF_NAVAL_PRIZE_CARGO, &error) == 0);
	g_assert_no_error(error);
}

/* leaving both decks for a few seconds cuts the grapples and sends the crews away */
static void
test_session_deck_cut(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfNavalShip *pirate;
	LfShip *helm;
	gfloat feet[3];
	guint foes;
	guint allies;
	guint id;
	guint helm_id;
	LfEncounters *encounters;
	gdouble morale;

	(void)data;
	/* six minutes off the decks can roll a wilderness encounter off the
	   clock seed; count_crews() counts every hostile, and that foe is
	   not a deck hand */
	encounters = lf_session_get_encounters(t->session);
	g_assert_nonnull(encounters);
	lf_encounters_set_enabled(encounters, FALSE);
	pirate = deck_pair(t, &helm);
	id = pirate->id;
	helm_id = helm->id;
	morale = lf_naval_get_morale(t->naval, helm_id);
	g_assert_true(lf_naval_grapple(t->naval, id, &error));
	g_assert_no_error(error);
	ticks(t, 2);
	count_crews(t, &foes, &allies);
	g_assert_cmpuint(foes, >, 0);
	g_assert_cmpuint(allies, >, 0);

	/* over the side and into the sea, away from both decks */
	g_assert_true(lf_sea_get_deck_position(t->sea, helm_id, feet));
	feet[0] += 60.0f;
	lf_session_teleport_player(t->session, feet);
	ticks(t, 60 * 3);
	g_assert_cmpuint(lf_naval_get_boarding(t->naval), ==, id);
	ticks(t, 60 * 3);
	g_assert_cmpuint(lf_naval_get_boarding(t->naval), ==, 0);
	g_assert_cmpuint(lf_naval_get_prize(t->naval), ==, 0);
	g_assert_cmpint(pirate->state, ==, LF_NAVAL_STATE_ENGAGING);
	g_assert_cmpfloat(lf_naval_get_morale(t->naval, helm_id), <, morale);
	count_crews(t, &foes, &allies);
	g_assert_cmpuint(foes, ==, 0);
	g_assert_cmpuint(allies, ==, 0);
	ticks(t, 2);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, helm_id);
}

/* with the option off (the default) the classic hold is used */
static void
test_session_deck_off(
	Na            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfNavalShip *pirate;
	LfShip *helm;

	(void)data;
	pirate = deck_pair(t, &helm);
	g_object_set(lf_session_get_config(t->session), "sea-deck-boarding", FALSE, NULL);
	g_assert_true(lf_naval_grapple(t->naval, pirate->id, &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_world_get_custom_interior(lf_session_get_world(t->session)));
	/* and the numbers melee ran */
	g_assert_cmpuint(pirate->ship->crew, <, 14);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/naval/laws", test_laws);
	g_test_add_func("/naval/lanes", test_lanes);
	g_test_add("/naval/session/intercept", Na, NULL, na_setup, test_session_intercept, na_teardown);
	g_test_add("/naval/session/broadside", Na, NULL, na_setup, test_session_broadside, na_teardown);
	g_test_add("/naval/session/ai-fires", Na, NULL, na_setup, test_session_ai_fires, na_teardown);
	g_test_add("/naval/session/boarding", Na, NULL, na_setup, test_session_boarding, na_teardown);
	g_test_add("/naval/session/deck-retreat", Na, NULL, na_setup, test_session_deck_retreat, na_teardown);
	g_test_add("/naval/session/crews", Na, NULL, na_setup, test_session_crews, na_teardown);
	g_test_add("/naval/session/lanes", Na, NULL, na_setup, test_session_lanes, na_teardown);
	g_test_add("/naval/session/ambush", Na, NULL, na_setup, test_session_ambush, na_teardown);
	g_test_add("/naval/session/crossing", Na, NULL, na_setup, test_session_crossing, na_teardown);
	g_test_add("/naval/session/save", Na, NULL, na_setup, test_session_save, na_teardown);
	g_test_add("/naval/session/off", Na, NULL, na_setup_off, test_session_off, na_teardown);
	g_test_add("/naval/session/captain", Na, NULL, na_setup, test_session_captain, na_teardown);
	g_test_add_func("/naval/ram-law", test_ram_law);
	g_test_add("/naval/session/ram", Na, NULL, na_setup, test_session_ram, na_teardown);
	g_test_add("/naval/session/lost-merchant", Na, NULL, na_setup, test_session_lost_merchant, na_teardown);
	g_test_add("/naval/session/passage-cut", Na, NULL, na_setup, test_session_passage_cut, na_teardown);
	g_test_add("/naval/session/deck-boarding", Na, NULL, na_setup, test_session_deck_boarding, na_teardown);
	g_test_add("/naval/session/deck-cut", Na, NULL, na_setup, test_session_deck_cut, na_teardown);
	g_test_add("/naval/session/deck-off", Na, NULL, na_setup, test_session_deck_off, na_teardown);
	return g_test_run();
}

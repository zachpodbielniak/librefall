/*
 * test-spirit.c - M21 unit U21.6: WoW style death
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The pure rules (the healers' placement, the closest healer by road
 * route against the straight line, the closest resurrection stone by
 * walking path against the straight line on a U shaped navigation mesh,
 * the ghost's grade and speed), then LfSpirit on synthetic sessions
 * (fixtures/lf-test-session.c): the release prompt, the ghost at the
 * stone or the healer, the corpse and its direction, the ghost's
 * restrictions, the resurrections (corpse, healer with the sickness and
 * the durability loss, offers), the hooks, hardcore unaffected, the save
 * state and a real save slot, and lf.spirit from Lua.  Nothing reads
 * the developer's game data.
 */

#include <glib.h>
#include <math.h>
#include <string.h>

#include "librefall.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m5.h"
#include "fixtures/lf-test-session.h"

#define W (LF_MAP_PIXEL_WIDTH)
#define H (LF_MAP_PIXEL_HEIGHT)

#define TEMPLATE_DAGGER (113)

/* =========================================================================
 * Healers
 * ========================================================================= */

/* a healer record for the choice tests */
static LfSpiritHealer *
make_healer(
	gint             region,
	gint             map_x,
	gint             map_y,
	const gchar     *name,
	LfSpiritSiteKind kind
){
	LfSpiritHealer *healer;

	healer = g_new0(LfSpiritHealer, 1);
	healer->region = region;
	healer->location = 0;
	healer->map_x = map_x;
	healer->map_y = map_y;
	healer->name = g_strdup(name);
	healer->kind = kind;
	return healer;
}

static GPtrArray *
healer_array(void)
{
	return g_ptr_array_new_with_free_func((GDestroyNotify)lf_spirit_healer_free);
}

/* a flat map with a water wall across x = 120, open only at y 300 .. 305 */
static LfRoadNetwork *
walled_network(void)
{
	g_autofree guint8 *heights = NULL;
	g_autofree guint8 *water = NULL;
	g_autoptr(GError) error = NULL;
	static const LfRoadNode nodes[] = { { 400, 400, LF_LOCATION_TYPE_TOWN_CITY } };
	LfRoadNetwork *net;
	gint x;
	gint y;

	heights = g_new(guint8, W * H);
	water = g_new0(guint8, W * H);
	memset(heights, 20, (gsize)W * H);
	for (y = 0; y < H; y++) {
		x = 120;
		if (y < 300 || y > 305)
			water[y * W + x] = 1;
	}
	net = lf_road_network_build(nodes, G_N_ELEMENTS(nodes), heights, water, &error);
	g_assert_no_error(error);
	g_assert_nonnull(net);
	return net;
}

static void
test_healer_choice(void)
{
	g_autoptr(GPtrArray) healers = NULL;
	g_autoptr(LfRoadNetwork) net = NULL;
	const LfSpiritHealer *chosen;
	gdouble distance;
	gboolean by_road;

	/* --- nothing to choose from --- */
	g_assert_null(lf_spirit_healer_choose(NULL, NULL, 10, 10, NULL, NULL));
	healers = healer_array();
	g_assert_null(lf_spirit_healer_choose(healers, NULL, 10, 10, &distance, &by_road));
	g_assert_cmpfloat(distance, ==, 0.0);
	g_assert_false(by_road);

	/* --- without roads the straight map distance decides (the fallback) --- */
	g_ptr_array_add(healers, make_healer(0, 122, 100, "East Temple", LF_SPIRIT_SITE_TEMPLE));
	g_ptr_array_add(healers, make_healer(0, 100, 60, "North Graveyard", LF_SPIRIT_SITE_GRAVEYARD));
	chosen = lf_spirit_healer_choose(healers, NULL, 118, 100, &distance, &by_road);
	g_assert_cmpstr(chosen->name, ==, "East Temple");
	g_assert_false(by_road);
	g_assert_cmpfloat_with_epsilon(distance, 4.0, 1e-9);

	/* --- with roads the route decides: the water wall puts the near
	 * temple a long way round, the graveyard on this side is cheaper --- */
	net = walled_network();
	chosen = lf_spirit_healer_choose(healers, net, 118, 100, &distance, &by_road);
	g_assert_cmpstr(chosen->name, ==, "North Graveyard");
	g_assert_true(by_road);
	g_assert_cmpfloat(distance, >, 0.0);
	{
		g_autoptr(LfRoadRoute) around = NULL;

		around = lf_road_network_find_route(net, 118, 100, 122, 100, NULL);
		g_assert_nonnull(around);
		/* the straight-line winner really is the dearer trip */
		g_assert_cmpfloat(lf_road_route_get_cost(around), >, distance);
	}

	/* --- a healer no route reaches is passed over; none reachable falls back --- */
	g_ptr_array_remove_index(healers, 1);
	chosen = lf_spirit_healer_choose(healers, net, 118, 100, &distance, &by_road);
	g_assert_cmpstr(chosen->name, ==, "East Temple");
	g_assert_true(by_road);
	g_ptr_array_add(healers, make_healer(0, 0, 0, "Nowhere", LF_SPIRIT_SITE_WAYSIDE));
	g_ptr_array_remove_index(healers, 0);
	chosen = lf_spirit_healer_choose(healers, net, 118, 100, &distance, &by_road);
	g_assert_cmpstr(chosen->name, ==, "Nowhere");

	/* --- ties go to the earlier healer --- */
	g_ptr_array_set_size(healers, 0);
	g_ptr_array_add(healers, make_healer(0, 90, 100, "First", LF_SPIRIT_SITE_TEMPLE));
	g_ptr_array_add(healers, make_healer(0, 110, 100, "Second", LF_SPIRIT_SITE_TEMPLE));
	chosen = lf_spirit_healer_choose(healers, NULL, 100, 100, NULL, NULL);
	g_assert_cmpstr(chosen->name, ==, "First");
}

static void
test_healer_copy_and_enums(void)
{
	g_autoptr(LfSpiritHealer) one = NULL;
	g_autoptr(LfSpiritHealer) two = NULL;

	one = make_healer(3, 12, 34, "Wayrest Temple", LF_SPIRIT_SITE_TEMPLE);
	two = lf_spirit_healer_copy(one);
	g_assert_true(one->name != two->name);
	g_assert_cmpstr(two->name, ==, "Wayrest Temple");
	g_assert_cmpint(two->map_y, ==, 34);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SPIRIT_SITE_KIND, LF_SPIRIT_SITE_GRAVEYARD), ==, "graveyard");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SPIRIT_STATE, LF_SPIRIT_STATE_GHOST), ==, "ghost");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SPIRIT_HOW, LF_SPIRIT_HOW_OFFER), ==, "offer");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_DEATH_MODE, LF_DEATH_MODE_SPIRIT), ==, "spirit");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, LF_HOOK_SPIRIT_RELEASE), ==, "spirit-release");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, LF_HOOK_SPIRIT_HEALER), ==, "spirit-healer");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, LF_HOOK_SPIRIT_RESURRECT), ==, "spirit-resurrect");
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_SPIRIT_RELEASE), ==, LF_HOOK_REDUCTION_TRANSFORM);
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_SPIRIT_HEALER), ==, LF_HOOK_REDUCTION_TRANSFORM);
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_SPIRIT_RESURRECT), ==, LF_HOOK_REDUCTION_TRANSFORM);
}

/* =========================================================================
 * Stones: the walking path, never the straight line
 * ========================================================================= */

/* two triangles of a floor rectangle at y = 0 */
static void
add_floor(
	LrgNavPolyMesh *mesh,
	gfloat          x0,
	gfloat          z0,
	gfloat          x1,
	gfloat          z1
){
	const gfloat quad[18] = {
		x0, 0.0f, z0,  x1, 0.0f, z0,  x1, 0.0f, z1,
		x0, 0.0f, z0,  x1, 0.0f, z1,  x0, 0.0f, z1
	};

	g_assert_cmpuint(lrg_nav_poly_mesh_add_triangles(mesh, quad, 18, TRUE), ==, 2);
}

/*
 * The U: two arms (x 0 .. 10 and x 14 .. 24, z 0 .. 30) joined along the
 * bottom (z -6 .. 0), a void between the arms.  The dead stand at the top
 * of the west arm.
 */
static LrgNavPolyMesh *
u_mesh(void)
{
	g_autoptr(GError) error = NULL;
	LrgNavPolyMesh *mesh;

	mesh = lrg_nav_poly_mesh_new();
	add_floor(mesh, 0.0f, 0.0f, 10.0f, 30.0f);
	add_floor(mesh, 14.0f, 0.0f, 24.0f, 30.0f);
	add_floor(mesh, 0.0f, -6.0f, 24.0f, 0.0f);
	g_assert_true(lrg_nav_poly_mesh_bake(mesh, &error));
	g_assert_no_error(error);
	return mesh;
}

typedef struct {
	LrgNavPolyMesh *mesh;
	guint           calls;
} MeshPath;

static gdouble
mesh_path(
	const gfloat *from,
	const gfloat *to,
	gpointer      user_data
){
	MeshPath *path;

	path = (MeshPath *)user_data;
	path->calls++;
	return lf_spirit_poly_mesh_path_length(path->mesh, from, to);
}

static gdouble
no_path(
	const gfloat *from,
	const gfloat *to,
	gpointer      user_data
){
	(void)from;
	(void)to;
	(void)user_data;
	return -1.0;
}

static void
test_path_length(void)
{
	const gfloat flat[9] = { 0.0f, 0.0f, 0.0f,  3.0f, 0.0f, 4.0f,  3.0f, 0.0f, 16.0f };

	g_assert_cmpfloat_with_epsilon(lf_spirit_path_points_length(flat, 9), 17.0, 1e-5);
	g_assert_cmpfloat(lf_spirit_path_points_length(flat, 3), ==, 0.0);
	g_assert_cmpfloat(lf_spirit_path_points_length(NULL, 0), ==, 0.0);
}

static void
test_stone_by_path_not_straight_line(void)
{
	g_autoptr(LrgNavPolyMesh) mesh = NULL;
	MeshPath path;
	/* the dead stand at the top of the west arm */
	const gfloat from[3] = { 5.0f, 0.0f, 28.0f };
	/* stone 0: the top of the east arm, 14 m away across the void; stone 1:
	 * down the west arm, 23 m away */
	const gfloat stones[6] = { 19.0f, 0.0f, 28.0f,  5.0f, 0.0f, 5.0f };
	gfloat straight[2];
	gdouble length;
	gdouble to_east;
	gdouble to_west;
	gint index;
	guint i;

	mesh = u_mesh();
	path.mesh = mesh;
	path.calls = 0;

	/* --- the straight line prefers the east stone ... --- */
	for (i = 0; i < 2; i++) {
		gfloat dx;
		gfloat dz;

		dx = stones[i * 3] - from[0];
		dz = stones[i * 3 + 2] - from[2];
		straight[i] = sqrtf(dx * dx + dz * dz);
	}
	g_assert_cmpfloat(straight[0], <, straight[1]);

	/* --- ... but the walk to it goes round the whole U --- */
	to_east = lf_spirit_poly_mesh_path_length(mesh, from, &stones[0]);
	to_west = lf_spirit_poly_mesh_path_length(mesh, from, &stones[3]);
	g_assert_cmpfloat(to_east, >, 50.0);
	g_assert_cmpfloat(to_west, <, 30.0);
	g_assert_cmpfloat(to_west, >=, (gdouble)straight[1] - 0.5);
	g_assert_cmpfloat(to_east, >, to_west);

	/* --- so the nearer stone by path is the west one --- */
	index = lf_spirit_stone_choose(mesh_path, &path, from, stones, 2, &length);
	g_assert_cmpint(index, ==, 1);
	g_assert_cmpuint(path.calls, ==, 2);
	g_assert_cmpfloat_with_epsilon(length, to_west, 1e-4);

	/* the order of the stones does not matter */
	{
		const gfloat swapped[6] = { 5.0f, 0.0f, 5.0f,  19.0f, 0.0f, 28.0f };

		index = lf_spirit_stone_choose(mesh_path, &path, from, swapped, 2, &length);
		g_assert_cmpint(index, ==, 0);
	}

	/* --- from the east arm's top the east stone wins, as the line says --- */
	{
		const gfloat east_from[3] = { 19.0f, 0.0f, 27.0f };

		index = lf_spirit_stone_choose(mesh_path, &path, east_from, stones, 2, &length);
		g_assert_cmpint(index, ==, 0);
		g_assert_cmpfloat(length, <, 5.0);
	}

	/* --- an unreachable stone is passed over (a point off the mesh) --- */
	{
		const gfloat off[9] = { 100.0f, 0.0f, 100.0f,  19.0f, 0.0f, 28.0f,  5.0f, 0.0f, 5.0f };

		index = lf_spirit_stone_choose(mesh_path, &path, from, off, 3, &length);
		g_assert_cmpint(index, ==, 2);
		g_assert_cmpfloat(length, >=, 0.0);
	}
	{
		const gfloat void_point[3] = { 100.0f, 0.0f, 100.0f };

		g_assert_cmpfloat(lf_spirit_poly_mesh_path_length(mesh, from, void_point), <, 0.0);
	}

	/* --- nothing reachable by path: the straight-line nearest, length -1 --- */
	index = lf_spirit_stone_choose(no_path, NULL, from, stones, 2, &length);
	g_assert_cmpint(index, ==, 0);
	g_assert_cmpfloat(length, <, 0.0);
	index = lf_spirit_stone_choose(NULL, NULL, from, stones, 2, &length);
	g_assert_cmpint(index, ==, 0);

	/* --- no stones --- */
	g_assert_cmpint(lf_spirit_stone_choose(mesh_path, &path, from, NULL, 0, &length), ==, -1);
	g_assert_cmpfloat(length, <, 0.0);

	/* --- ties go to the earlier stone --- */
	{
		const gfloat twins[6] = { 5.0f, 0.0f, 10.0f,  5.0f, 0.0f, 10.0f };

		g_assert_cmpint(lf_spirit_stone_choose(mesh_path, &path, from, twins, 2, NULL), ==, 0);
	}
}

/* =========================================================================
 * The ghost's look and speed
 * ========================================================================= */

static void
test_look_and_speed(void)
{
	g_autoptr(LfColourGrade) look = NULL;
	gdouble saturation;
	gdouble warmth;

	look = lf_colour_grade_new_for_preset(LF_COLOUR_PRESET_CLASSIC);
	g_assert_true(lf_colour_grade_is_identity(look));
	saturation = look->saturation;
	warmth = look->warmth;
	lf_spirit_apply_ghost_look(look);
	g_assert_false(lf_colour_grade_is_identity(look));
	g_assert_cmpfloat(look->saturation, <, saturation * 0.2);
	g_assert_cmpfloat(look->warmth, <, warmth);
	g_assert_cmpfloat(look->exposure, <, 0.0);

	/* the ghost runs half again as fast, whatever its Speed */
	g_assert_cmpfloat_with_epsilon(lf_spirit_ghost_speed(4.0), 4.0 * LF_SPIRIT_GHOST_SPEED_MULTIPLIER, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_spirit_ghost_speed(10.0), 15.0, 1e-9);
	g_assert_cmpfloat(lf_spirit_ghost_speed(0.0), ==, 0.0);
	g_assert_cmpfloat(lf_spirit_ghost_speed(-3.0), ==, 0.0);
	g_assert_cmpfloat(lf_spirit_ghost_speed(NAN), ==, 0.0);

	/* the healer's figure made ghostly: shape kept, pale and luminous */
	{
		guint8 pixels[12] = {
			0, 0, 0, 255,          /* a black robe: still glows */
			255, 255, 255, 255,    /* white: the brightest */
			10, 200, 30, 0         /* transparent: untouched */
		};

		guint8 half[4] = { 0, 0, 0, 255 };

		lf_spirit_ghostly_pixels(pixels, sizeof(pixels), 1.0);
		g_assert_cmpuint(pixels[0], ==, 150);
		g_assert_cmpuint(pixels[1], ==, 190);
		g_assert_cmpuint(pixels[2], ==, 255);
		g_assert_cmpuint(pixels[3], ==, 255);
		g_assert_cmpuint(pixels[4], >=, 244);
		g_assert_cmpuint(pixels[5], >=, 249);
		g_assert_cmpuint(pixels[6], ==, 255);
		g_assert_cmpuint(pixels[8], ==, 10);
		g_assert_cmpuint(pixels[9], ==, 200);
		g_assert_cmpuint(pixels[11], ==, 0);
		lf_spirit_ghostly_pixels(NULL, 0, 1.0);
		/* half way for a stone's glow; nothing at 0 */
		lf_spirit_ghostly_pixels(half, sizeof(half), 0.5);
		g_assert_cmpuint(half[0], ==, 75);
		g_assert_cmpuint(half[2], ==, 128);
		lf_spirit_ghostly_pixels(half, sizeof(half), 0.0);
		g_assert_cmpuint(half[0], ==, 75);
	}
}

/* the motor's speed formula as the motor reports it (the hook's result) */
static gdouble
formula_speed(gdouble speed)
{
	return lf_formula_hooks_finish_double(lf_formula_hooks_begin(LF_HOOK_FORMULA_MOVE_SPEED), speed);
}


/* =========================================================================
 * The healers' placement and the sights' picking (pure)
 * ========================================================================= */

static void
set_location(
	LfLocationSummary *l,
	const gchar       *name,
	LfLocationType     type,
	gint               x,
	gint               y
){
	memset(l, 0, sizeof(*l));
	l->name = name;
	l->location_type = type;
	l->map_pixel_x = x;
	l->map_pixel_y = y;
}

static gdouble
nearest_healer(
	GPtrArray *healers,
	gint       x,
	gint       y
){
	gdouble best;
	guint i;

	best = G_MAXDOUBLE;
	for (i = 0; i < healers->len; i++) {
		const LfSpiritHealer *h;

		h = (const LfSpiritHealer *)g_ptr_array_index(healers, i);
		best = MIN(best, hypot((gdouble)(h->map_x - x), (gdouble)(h->map_y - y)));
	}
	return best;
}

static void
test_healer_placement(void)
{
	g_autoptr(GPtrArray) healers = NULL;
	g_autoptr(GPtrArray) none = NULL;
	LfLocationSummary l[10];
	static const gint regions[10] = { 0, 0, 0, 0, 0, 1, 1, 1, 1, 1 };
	static const struct {
		const gchar      *name;
		LfSpiritSiteKind  kind;
		gint              region;
		gint              location;
	} want[] = {
		{ "Shrine of Arkay", LF_SPIRIT_SITE_TEMPLE, 0, 0 },
		{ "Old Graves", LF_SPIRIT_SITE_GRAVEYARD, 1, 4 },
		{ "Hamlet", LF_SPIRIT_SITE_TOWN, 0, 2 },
		{ "Far Village", LF_SPIRIT_SITE_TOWN, 0, 4 },
		{ "Crypt", LF_SPIRIT_SITE_WAYSIDE, 1, 0 },
		{ "Deep Barrow", LF_SPIRIT_SITE_WAYSIDE, 1, 2 }
	};
	guint i;

	set_location(&l[0], "Shrine of Arkay", LF_LOCATION_TYPE_RELIGION_TEMPLE, 10, 10);
	set_location(&l[1], "Near City", LF_LOCATION_TYPE_TOWN_CITY, 11, 10);        /* 1 px: covered */
	set_location(&l[2], "Hamlet", LF_LOCATION_TYPE_TOWN_HAMLET, 21, 10);         /* its own */
	set_location(&l[3], "Village", LF_LOCATION_TYPE_TOWN_VILLAGE, 20, 10);       /* the hamlet's */
	set_location(&l[4], "Far Village", LF_LOCATION_TYPE_TOWN_VILLAGE, 40, 40);   /* its own */
	set_location(&l[5], "Crypt", LF_LOCATION_TYPE_DUNGEON_RUIN, 30, 10);         /* wayside */
	set_location(&l[6], "Barrow", LF_LOCATION_TYPE_DUNGEON_RUIN, 32, 10);        /* 2 px: the crypt's */
	set_location(&l[7], "Deep Barrow", LF_LOCATION_TYPE_DUNGEON_KEEP, 36, 10);   /* wayside */
	set_location(&l[8], "Inn", LF_LOCATION_TYPE_TAVERN, 12, 12);                 /* 2.8 px: the temple's */
	set_location(&l[9], "Old Graves", LF_LOCATION_TYPE_GRAVEYARD, 60, 60);       /* pass 1 */

	healers = lf_spirit_healers_place(l, regions, G_N_ELEMENTS(l));
	g_assert_nonnull(healers);
	g_assert_cmpuint(healers->len, ==, G_N_ELEMENTS(want));
	for (i = 0; i < G_N_ELEMENTS(want); i++) {
		const LfSpiritHealer *h;

		h = (const LfSpiritHealer *)g_ptr_array_index(healers, i);
		g_assert_cmpstr(h->name, ==, want[i].name);
		g_assert_cmpint(h->kind, ==, want[i].kind);
		g_assert_cmpint(h->region, ==, want[i].region);
		g_assert_cmpint(h->location, ==, want[i].location);
	}

	/* --- the promise: settlements within the town reach, all within the wild one --- */
	for (i = 0; i < G_N_ELEMENTS(l); i++) {
		gdouble d;

		d = nearest_healer(healers, l[i].map_pixel_x, l[i].map_pixel_y);
		g_assert_cmpfloat(d, <=, LF_SPIRIT_WILD_REACH);
		if (l[i].location_type <= LF_LOCATION_TYPE_TOWN_VILLAGE)
			g_assert_cmpfloat(d, <=, LF_SPIRIT_TOWN_REACH);
	}
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SPIRIT_SITE_KIND, LF_SPIRIT_SITE_TOWN), ==, "town");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SPIRIT_SITE_KIND, LF_SPIRIT_SITE_WAYSIDE), ==, "wayside");

	/* --- an empty world has none --- */
	none = lf_spirit_healers_place(NULL, NULL, 0);
	g_assert_nonnull(none);
	g_assert_cmpuint(none->len, ==, 0);
}

static LfSpiritSight *
make_sight(
	LfSpiritSightKind kind,
	gfloat            x,
	gfloat            y,
	gfloat            z
){
	LfSpiritSight *sight;

	sight = g_new0(LfSpiritSight, 1);
	sight->kind = kind;
	sight->position[0] = x;
	sight->position[1] = y;
	sight->position[2] = z;
	sight->scale = 1.0f;
	sight->name = g_strdup("sight");
	return sight;
}

static void
normalise(gfloat *v)
{
	gfloat n;

	n = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	v[0] /= n;
	v[1] /= n;
	v[2] /= n;
}

static void
test_sight_pick(void)
{
	g_autoptr(GPtrArray) sights = NULL;
	g_autoptr(LfSpiritSight) copy = NULL;
	gfloat eye[3] = { 0.0f, 1.6f, 0.0f };
	gfloat ahead[3] = { 0.0f, 0.0f, 1.0f };
	gfloat down[3];
	gdouble distance;

	sights = g_ptr_array_new_with_free_func((GDestroyNotify)lf_spirit_sight_free);
	g_ptr_array_add(sights, make_sight(LF_SPIRIT_SIGHT_HEALER, 0.0f, 0.0f, 5.0f));
	g_ptr_array_add(sights, make_sight(LF_SPIRIT_SIGHT_STONE, 0.0f, 0.0f, 10.0f));
	g_ptr_array_add(sights, make_sight(LF_SPIRIT_SIGHT_CORPSE, 3.0f, 0.0f, 5.0f));

	/* --- out of reach (its near side 4.3 m off), then within it: the first along the ray --- */
	g_assert_cmpint(lf_spirit_sight_pick(sights, eye, ahead, 4.0, NULL), ==, -1);
	g_assert_cmpint(lf_spirit_sight_pick(sights, eye, ahead, 4.4, NULL), ==, 0);
	g_assert_cmpint(lf_spirit_sight_pick(sights, eye, ahead, 20.0, &distance), ==, 0);
	g_assert_cmpfloat_with_epsilon(distance, 5.0, 1e-4);
	eye[2] = 2.0f;
	g_assert_cmpint(lf_spirit_sight_pick(sights, eye, ahead, 4.0, NULL), ==, 0);

	/* --- the corpse lies low: looked at, down --- */
	down[0] = 3.0f - eye[0];
	down[1] = 0.4f - eye[1];
	down[2] = 5.0f - eye[2];
	normalise(down);
	g_assert_cmpint(lf_spirit_sight_pick(sights, eye, down, 6.0, NULL), ==, 2);

	/* --- over their heads, nothing --- */
	eye[1] = 5.0f;
	g_assert_cmpint(lf_spirit_sight_pick(sights, eye, ahead, 20.0, NULL), ==, -1);

	/* --- standing in the healer's place: the stone behind it --- */
	eye[0] = 0.2f;
	eye[1] = 1.6f;
	eye[2] = 5.0f;
	g_assert_cmpint(lf_spirit_sight_pick(sights, eye, ahead, 6.0, NULL), ==, 1);
	g_assert_cmpint(lf_spirit_sight_pick(NULL, eye, ahead, 6.0, NULL), ==, -1);

	/* --- the record copies --- */
	copy = lf_spirit_sight_copy((const LfSpiritSight *)g_ptr_array_index(sights, 2));
	g_assert_cmpint(copy->kind, ==, LF_SPIRIT_SIGHT_CORPSE);
	g_assert_cmpstr(copy->name, ==, "sight");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_SPIRIT_SIGHT_KIND, LF_SPIRIT_SIGHT_HEALER), ==, "healer");
}

/* =========================================================================
 * Session fixture
 * ========================================================================= */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfSpirit  *spirit;
} Fx;

/* setup data: the mode before the new game starts (so the entrance stone is lit) */
static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	lf_tm5_add_m5_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, NULL);
	if (GPOINTER_TO_INT(data) >= 1)
		g_object_set(f->world.config, "death-mode", LF_DEATH_MODE_SPIRIT, NULL);
	/* 2: delves on, the game starts outside (an instance is entered by a run) */
	if (GPOINTER_TO_INT(data) == 2)
		g_object_set(f->world.config, "delves-enabled", TRUE, "start-in-dungeon", FALSE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->spirit = lf_spirit_get_for_session(f->session);
	g_assert_nonnull(f->spirit);
	g_assert_true(lf_spirit_attach(f->session) == f->spirit);
	g_assert_true(lf_spirit_get_session(f->spirit) == f->session);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static LfEntity *
player(Fx *f)
{
	return LF_ENTITY(lf_session_get_player(f->session));
}

static void
step_seconds(
	Fx      *f,
	gdouble  seconds
){
	gdouble done;

	for (done = 0.0; done < seconds; done += 0.1)
		lf_session_step(f->session, 0.1);
}

static gfloat
distance(
	const gfloat *a,
	const gfloat *b
){
	return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
	             (a[2] - b[2]) * (a[2] - b[2]));
}

static LfWorld *
world(Fx *f)
{
	return lf_session_get_world(f->session);
}

/* the player moves @dx metres east and is stepped once (so the tick runs) */
static void
walk_to(
	Fx     *f,
	gfloat  dx
){
	gfloat feet[3];

	lf_session_get_player_position(f->session, feet);
	feet[0] += dx;
	lf_session_teleport_player(f->session, feet);
}

/* the player dies in the world; the death is the session's */
static void
die(Fx *f)
{
	lf_entity_die(player(f), NULL);
	g_assert_true(lf_session_is_player_dead(f->session));
}

/* =========================================================================
 * Healers of the synthetic world
 * ========================================================================= */

static void
test_world_healers(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) again = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *healers;
	const LfSpiritHealer *first;
	const LfSpiritHealer *second;

	(void)data;
	healers = lf_spirit_get_healers(f->spirit);
	g_assert_nonnull(healers);
	/* no temple or graveyard: the city of region 0 and the village of
	 * region 2 get a town healer each (the dungeon beside the city is in
	 * its reach); region 1 has no locations */
	g_assert_cmpuint(healers->len, ==, 2);
	first = (const LfSpiritHealer *)g_ptr_array_index(healers, 0);
	second = (const LfSpiritHealer *)g_ptr_array_index(healers, 1);
	g_assert_cmpint(first->region, ==, 0);
	g_assert_cmpint(first->kind, ==, LF_SPIRIT_SITE_TOWN);
	/* the city, not the dungeon */
	g_assert_cmpstr(first->name, ==, LF_TS_TOWN_NAME);
	g_assert_cmpint(first->map_x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(first->map_y, ==, LF_TS_TOWN_Y);
	g_assert_cmpint(second->region, ==, 2);
	g_assert_cmpint(second->kind, ==, LF_SPIRIT_SITE_TOWN);
	g_assert_cmpint(second->map_x, ==, 5);
	g_assert_cmpint(second->map_y, ==, 5);

	/* deterministic: the same maps, the same healers, in the same order */
	again = lf_spirit_healers_collect(lf_world_get_maps(world(f)), &error);
	g_assert_no_error(error);
	g_assert_cmpuint(again->len, ==, healers->len);
	g_assert_cmpstr(((const LfSpiritHealer *)g_ptr_array_index(again, 0))->name, ==, first->name);
	g_assert_cmpint(((const LfSpiritHealer *)g_ptr_array_index(again, 1))->map_x, ==, second->map_x);
}

/* =========================================================================
 * The flow in a dungeon: stones, release, ghost, resurrection
 * ========================================================================= */

static void
test_stones_lit_by_walking(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) stones = NULL;
	const LfSpiritStone *stone;
	LfArrivalPoint arrival;
	g_autofree gchar *key = NULL;

	(void)data;
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_DUNGEON);
	g_assert_true(lf_spirit_is_enabled(f->spirit));
	key = lf_world_get_space_key(world(f));

	/* --- the entrance stone, where the dungeon was entered --- */
	stones = lf_spirit_get_stones(f->spirit, NULL);
	g_assert_cmpuint(stones->len, ==, 1);
	stone = (const LfSpiritStone *)g_ptr_array_index(stones, 0);
	g_assert_true(stone->entrance);
	g_assert_cmpstr(stone->name, ==, "Entrance stone");
	g_assert_cmpstr(stone->space, ==, key);
	g_assert_true(lf_world_get_arrival(world(f), &arrival));
	g_assert_cmpfloat_with_epsilon(stone->position[0], arrival.position[0], 1e-4);
	g_assert_cmpfloat_with_epsilon(stone->position[2], arrival.position[2], 1e-4);
	g_clear_pointer(&stones, g_ptr_array_unref);

	/* --- a walk close to a stone lights none ... --- */
	walk_to(f, 20.0f);
	step_seconds(f, 1.1);
	stones = lf_spirit_get_stones(f->spirit, NULL);
	g_assert_cmpuint(stones->len, ==, 1);
	g_clear_pointer(&stones, g_ptr_array_unref);

	/* --- ... far from every stone it lights a checkpoint, once --- */
	walk_to(f, 80.0f);
	step_seconds(f, 1.1);
	stones = lf_spirit_get_stones(f->spirit, NULL);
	g_assert_cmpuint(stones->len, ==, 2);
	stone = (const LfSpiritStone *)g_ptr_array_index(stones, 1);
	g_assert_false(stone->entrance);
	g_assert_cmpstr(stone->name, ==, "Checkpoint stone 1");
	g_clear_pointer(&stones, g_ptr_array_unref);
	step_seconds(f, 1.1);
	stones = lf_spirit_get_stones(f->spirit, NULL);
	g_assert_cmpuint(stones->len, ==, 2);
	g_clear_pointer(&stones, g_ptr_array_unref);

	/* --- scripts and mods light them too --- */
	g_assert_true(lf_spirit_add_stone(f->spirit, "Crypt door", NULL));
	stones = lf_spirit_get_stones(f->spirit, NULL);
	g_assert_cmpuint(stones->len, ==, 3);
	g_assert_cmpstr(((const LfSpiritStone *)g_ptr_array_index(stones, 2))->name, ==, "Crypt door");
	g_clear_pointer(&stones, g_ptr_array_unref);

	/* --- the dead light none --- */
	walk_to(f, 100.0f);
	die(f);
	step_seconds(f, 1.1);
	stones = lf_spirit_get_stones(f->spirit, NULL);
	g_assert_cmpuint(stones->len, ==, 3);
}

typedef struct {
	guint    releases;
	guint    healers;
	guint    resurrections;
	gchar   *kind;
	gchar   *name;
	gdouble  length;
	gint     set_health;
	gint     set_debuff;
	gboolean cancel_release;
	gboolean cancel_healer;
	gboolean cancel_resurrect;
	gchar   *how;
	gboolean override_stone;
	gdouble  stone_xyz[3];
} Spy;

static gboolean
spy_release(
	LfHookEvent *event,
	gpointer     user_data
){
	Spy *spy;

	spy = (Spy *)user_data;
	spy->releases++;
	g_assert_true(LF_IS_PLAYER(lf_hook_event_get_subject(event)));
	g_free(spy->kind);
	spy->kind = g_strdup(lf_hook_event_get_string(event, "kind"));
	if (spy->cancel_release)
		lf_hook_event_set_boolean(event, "cancel", TRUE);
	return FALSE;
}

static gboolean
spy_healer(
	LfHookEvent *event,
	gpointer     user_data
){
	Spy *spy;

	spy = (Spy *)user_data;
	spy->healers++;
	g_free(spy->name);
	spy->name = g_strdup(lf_hook_event_get_string(event, "name"));
	g_free(spy->kind);
	spy->kind = g_strdup(lf_hook_event_get_string(event, "kind"));
	spy->length = lf_hook_event_get_double(event, "length", -2.0);
	if (spy->cancel_healer)
		lf_hook_event_set_boolean(event, "cancel", TRUE);
	if (spy->override_stone) {
		lf_hook_event_set_double(event, "x", spy->stone_xyz[0]);
		lf_hook_event_set_double(event, "y", spy->stone_xyz[1]);
		lf_hook_event_set_double(event, "z", spy->stone_xyz[2]);
		lf_hook_event_set_string(event, "name", "A mod's stone");
	}
	return FALSE;
}

static gboolean
spy_resurrect(
	LfHookEvent *event,
	gpointer     user_data
){
	Spy *spy;

	spy = (Spy *)user_data;
	spy->resurrections++;
	g_free(spy->how);
	spy->how = g_strdup(lf_hook_event_get_string(event, "how"));
	if (spy->set_health > 0)
		lf_hook_event_set_int(event, "health", spy->set_health);
	if (spy->set_debuff >= 0)
		lf_hook_event_set_int(event, "debuff-seconds", spy->set_debuff);
	if (spy->cancel_resurrect)
		lf_hook_event_set_boolean(event, "cancel", TRUE);
	return FALSE;
}

static void
spy_clear(Spy *spy)
{
	g_free(spy->kind);
	g_free(spy->name);
	g_free(spy->how);
	memset(spy, 0, sizeof(*spy));
}

static void
test_dungeon_release_and_corpse(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) stones = NULL;
	LfMapPins *pins;
	const LfSpiritPlace *corpse;
	const LfSpiritPlace *home;
	const gchar *name;
	gboolean is_stone;
	gfloat entrance[3];
	gfloat far_stone[3];
	gfloat dead_at[3];
	gfloat feet[3];
	gdouble bearing;
	gdouble metres;
	gboolean elsewhere;
	LfArrivalPoint arrival;
	Spy spy;
	guint released;
	guint id_release;
	guint id_healer;

	(void)data;
	pins = lf_map_pins_get_for_session(f->session);
	g_assert_nonnull(pins);
	g_assert_true(lf_world_get_arrival(world(f), &arrival));
	memcpy(entrance, arrival.position, sizeof(entrance));

	/* --- a second stone far on --- */
	walk_to(f, 90.0f);
	step_seconds(f, 1.1);
	lf_session_get_player_position(f->session, far_stone);

	/* --- not dead, nothing to release --- */
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_ALIVE);
	g_assert_false(lf_spirit_release(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_spirit_session_is_ghost(f->session));

	/* --- the death: at the prompt, the corpse where the player fell --- */
	walk_to(f, 3.0f);
	lf_session_get_player_position(f->session, dead_at);
	released = 0;
	g_signal_connect_swapped(f->spirit, "released", G_CALLBACK(g_atomic_int_inc), &released);
	die(f);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_DEAD);
	g_assert_false(lf_spirit_session_is_ghost(f->session));
	corpse = lf_spirit_get_corpse(f->spirit);
	g_assert_nonnull(corpse);
	g_assert_cmpfloat_with_epsilon(corpse->position[0], dead_at[0], 1e-3);
	g_assert_cmpfloat_with_epsilon(corpse->position[2], dead_at[2], 1e-3);
	g_assert_cmpint(corpse->map_x, ==, LF_TS_DUNGEON_X);
	g_assert_cmpstr(lf_spirit_get_killer(f->spirit), ==, "");
	/* nothing to resurrect at yet, and no ghost home */
	g_assert_null(lf_spirit_get_home(f->spirit, NULL, NULL));
	g_assert_false(lf_spirit_can_resurrect_at_corpse(f->spirit));
	g_assert_false(lf_spirit_resurrect_at_corpse(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_null(lf_spirit_describe(f->spirit));

	/* --- a mod may refuse the release; the prompt stays --- */
	memset(&spy, 0, sizeof(spy));
	spy.set_debuff = -1;
	spy.cancel_release = TRUE;
	id_release = lf_hook_bus_connect(f->world.hooks, LF_HOOK_SPIRIT_RELEASE, spy_release, &spy, NULL, 0);
	id_healer = lf_hook_bus_connect(f->world.hooks, LF_HOOK_SPIRIT_HEALER, spy_healer, &spy, NULL, 0);
	g_assert_false(lf_spirit_release(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(spy.releases, ==, 1);
	g_assert_cmpstr(spy.kind, ==, "dungeon");
	g_assert_cmpuint(spy.healers, ==, 0);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_DEAD);
	g_assert_true(lf_session_is_player_dead(f->session));

	/* --- the choose hook can refuse too --- */
	spy.cancel_release = FALSE;
	spy.cancel_healer = TRUE;
	g_assert_false(lf_spirit_release(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(spy.healers, ==, 1);
	g_assert_cmpstr(spy.kind, ==, "stone");
	g_assert_true(lf_session_is_player_dead(f->session));

	/* --- the release: the stone nearest the corpse (the far one), a ghost --- */
	spy.cancel_healer = FALSE;
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(spy.healers, ==, 2);
	g_assert_cmpstr(spy.name, ==, "Checkpoint stone 1");
	g_assert_cmpuint(released, ==, 1);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_GHOST);
	g_assert_true(lf_spirit_session_is_ghost(f->session));
	g_assert_false(lf_session_is_player_dead(f->session));
	g_assert_false(lf_entity_is_dead(player(f)));
	g_assert_true(lf_spirit_entity_is_ghost(player(f)));
	g_assert_true(lf_player_get_god_mode(LF_PLAYER(player(f))));
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, lf_entity_get_max_health(player(f)));
	lf_session_get_player_position(f->session, feet);
	g_assert_cmpfloat(fabsf(feet[0] - far_stone[0]) + fabsf(feet[2] - far_stone[2]), <, 0.5f);
	g_assert_cmpfloat(distance(feet, entrance), >, 40.0f);
	home = lf_spirit_get_home(f->spirit, &name, &is_stone);
	g_assert_nonnull(home);
	g_assert_true(is_stone);
	g_assert_cmpstr(name, ==, "Checkpoint stone 1");
	g_assert_true(lf_spirit_can_resurrect_at_healer(f->spirit));

	/* --- the corpse stays where it fell, marked on the map and the compass --- */
	corpse = lf_spirit_get_corpse(f->spirit);
	g_assert_nonnull(corpse);
	g_assert_cmpfloat_with_epsilon(corpse->position[0], dead_at[0], 1e-3);
	g_assert_cmpuint(lf_map_pins_get_count(pins), ==, 1);
	{
		LfMapPin *pin;

		pin = lf_map_pins_get(pins, lf_map_pins_get_chosen(pins));
		g_assert_nonnull(pin);
		g_assert_cmpstr(pin->name, ==, LF_SPIRIT_CORPSE_PIN);
		g_assert_cmpstr(pin->space, ==, corpse->space);
		lf_map_pin_unref(pin);
	}
	g_assert_true(lf_spirit_get_corpse_direction(f->spirit, &bearing, &metres, &elsewhere));
	g_assert_false(elsewhere);
	g_assert_cmpfloat_with_epsilon(metres, 3.0, 1.5);
	g_assert_cmpfloat(bearing, >, 0.0);
	g_test_message("the corpse's bearing from the stone: %.1f", bearing);
	{
		g_autofree gchar *line = NULL;

		line = lf_spirit_describe(f->spirit);
		g_assert_nonnull(line);
		g_assert_true(g_str_has_prefix(line, "Ghost: Your corpse lies"));
	}

	/* --- a ghost does not tire and is fast --- */
	lf_entity_set_fatigue(player(f), 1);
	step_seconds(f, 0.3);
	g_assert_cmpint(lf_entity_get_fatigue(player(f)), ==, lf_entity_get_max_fatigue(player(f)));
	g_assert_cmpfloat_with_epsilon(formula_speed(4.0), 4.0 * LF_SPIRIT_GHOST_SPEED_MULTIPLIER, 1e-6);

	/* --- it cannot be released twice --- */
	g_assert_false(lf_spirit_release(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- the ghost's grade is on only while it is one --- */
	{
		g_autoptr(LfColourGrade) look = NULL;

		look = lf_colour_grade_new_for_preset(LF_COLOUR_PRESET_CLASSIC);
		g_assert_true(lf_spirit_apply_look(f->spirit, look));
		g_assert_false(lf_colour_grade_is_identity(look));
	}

	/* --- the corpse is 3 m from the stone's walk: the ghost may rise there --- */
	g_assert_true(lf_spirit_can_resurrect_at_corpse(f->spirit));
	lf_hook_bus_disconnect(f->world.hooks, id_release);
	lf_hook_bus_disconnect(f->world.hooks, id_healer);
	spy_clear(&spy);
	(void)stones;
}

static void
test_ghost_restrictions(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfActivationResult result;
	LfMelee *melee;

	(void)data;
	melee = lf_session_get_melee(f->session);
	g_assert_nonnull(melee);

	/* --- alive: the weapon can be readied --- */
	lf_melee_toggle_ready(melee);
	g_assert_true(lf_melee_is_ready(melee));

	die(f);
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);

	/* --- a ghost: no weapon in hand and none can be readied --- */
	g_assert_false(lf_melee_is_ready(melee));
	lf_melee_toggle_ready(melee);
	g_assert_false(lf_melee_is_ready(melee));
	g_assert_false(lf_melee_attack(melee, LF_SWING_DIRECTION_UP));

	/* --- touches nothing: no activation --- */
	g_assert_false(lf_session_activate(f->session, &result, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- cannot rest or travel --- */
	g_assert_false(lf_rest_start(lf_session_get_rest(f->session), f->session, LF_REST_MODE_FOR_HOURS, 1,
	                             &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- cannot use an item (a spell is refused the same way) --- */
	{
		LfItem *dagger;

		dagger = lf_item_builder_create_weapon(lf_session_get_item_templates(f->session), TEMPLATE_DAGGER, 0,
		                                       lf_entity_get_gender(player(f)),
		                                       lf_session_get_random(f->session), NULL);
		g_assert_nonnull(dagger);
		lf_item_collection_add(lf_entity_get_items(player(f)), dagger);
		/* the builder's reference: the pack holds its own */
		g_object_unref(dagger);
		g_assert_null(lf_player_actions_use_item(f->session, dagger, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
	}

	/* --- hits do nothing --- */
	g_assert_cmpint(lf_entity_damage(player(f), 50, LF_DAMAGE_SOURCE_MELEE, NULL), ==, 0);
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, lf_entity_get_max_health(player(f)));

	/* --- resurrected: all of it again --- */
	g_assert_true(lf_spirit_resurrect_at_healer(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_false(lf_spirit_entity_is_ghost(player(f)));
	lf_melee_toggle_ready(melee);
	g_assert_true(lf_melee_is_ready(melee));
}

static void
test_corpse_resurrection(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfEquipTable *equipment;
	LfItem *dagger;
	LfMapPins *pins;
	gfloat dead_at[3];
	gfloat far_off[3];
	gint max_condition;
	Spy spy;
	guint id;
	guint resurrected;

	(void)data;
	pins = lf_map_pins_get_for_session(f->session);
	equipment = lf_entity_get_equipment(player(f));
	lf_equip_table_clear(equipment);
	dagger = lf_item_builder_create_weapon(lf_session_get_item_templates(f->session), TEMPLATE_DAGGER, 0,
	                                       lf_entity_get_gender(player(f)),
	                                       lf_session_get_random(f->session), NULL);
	g_assert_nonnull(dagger);
	lf_item_collection_add(lf_entity_get_items(player(f)), dagger);
	/* the builder's reference: the pack holds its own */
	g_object_unref(dagger);
	g_assert_cmpint(lf_equip_table_equip(equipment, dagger, NULL), !=, LF_EQUIP_SLOT_NONE);
	max_condition = lf_item_get_max_condition(dagger);
	lf_item_set_condition(dagger, max_condition);
	lf_entity_set_gold(player(f), 400);

	/* --- a pin the player had chosen comes back after --- */
	{
		g_autoptr(GError) pin_error = NULL;
		guint mine;

		mine = lf_map_pins_add(pins, "Camp", 1, 1, NULL, NULL, &pin_error);
		g_assert_cmpuint(mine, !=, 0);
		g_assert_true(lf_map_pins_set_chosen(pins, mine));
	}

	lf_session_get_player_position(f->session, dead_at);
	die(f);
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	/* the corpse pin took the compass */
	g_assert_cmpuint(lf_map_pins_get_count(pins), ==, 2);
	g_assert_cmpuint(lf_map_pins_get_chosen(pins), !=, 0);

	/* --- far from the corpse the ghost cannot rise there --- */
	memcpy(far_off, dead_at, sizeof(far_off));
	far_off[0] += 300.0f;
	lf_session_teleport_player(f->session, far_off);
	g_assert_false(lf_spirit_can_resurrect_at_corpse(f->spirit));
	g_assert_false(lf_spirit_resurrect_at_corpse(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_spirit_session_is_ghost(f->session));

	/* just outside the radius (30 m) still no, just inside yes */
	memcpy(far_off, dead_at, sizeof(far_off));
	far_off[0] += 31.0f;
	lf_session_teleport_player(f->session, far_off);
	g_assert_false(lf_spirit_can_resurrect_at_corpse(f->spirit));
	far_off[0] = dead_at[0] + 29.0f;
	lf_session_teleport_player(f->session, far_off);
	g_assert_true(lf_spirit_can_resurrect_at_corpse(f->spirit));
	/* the radius is an option */
	g_object_set(f->world.config, "death-spirit-corpse-radius", 10, NULL);
	g_assert_false(lf_spirit_can_resurrect_at_corpse(f->spirit));
	g_object_set(f->world.config, "death-spirit-corpse-radius", 30, NULL);

	/* --- the hook changes the health and may refuse --- */
	memset(&spy, 0, sizeof(spy));
	spy.set_debuff = -1;
	spy.cancel_resurrect = TRUE;
	id = lf_hook_bus_connect(f->world.hooks, LF_HOOK_SPIRIT_RESURRECT, spy_resurrect, &spy, NULL, 0);
	g_assert_false(lf_spirit_resurrect_at_corpse(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_spirit_session_is_ghost(f->session));
	spy.cancel_resurrect = FALSE;
	spy.set_health = 80;

	/* --- the resurrection at the corpse: reduced, no sickness, no wear --- */
	resurrected = 0;
	g_signal_connect_swapped(f->spirit, "resurrected", G_CALLBACK(g_atomic_int_inc), &resurrected);
	g_assert_true(lf_spirit_resurrect_at_corpse(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(spy.how, ==, "corpse");
	g_assert_cmpuint(resurrected, ==, 1);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_ALIVE);
	g_assert_false(lf_spirit_session_is_ghost(f->session));
	g_assert_false(lf_spirit_entity_is_ghost(player(f)));
	g_assert_false(lf_player_get_god_mode(LF_PLAYER(player(f))));
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, lf_entity_get_max_health(player(f)) * 80 / 100);
	g_assert_cmpint(lf_entity_get_fatigue(player(f)), ==, lf_entity_get_max_fatigue(player(f)) * 80 / 100);
	g_assert_cmpint(lf_entity_get_magicka(player(f)), ==, lf_entity_get_max_magicka(player(f)) * 80 / 100);
	g_assert_cmpint(lf_item_get_condition(dagger), ==, max_condition);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, 400);
	g_assert_cmpfloat(lf_combat_feel_get_debuff_remaining(lf_combat_feel_get_for_session(f->session), NULL),
	                  ==, 0.0);
	g_assert_null(lf_spirit_get_corpse(f->spirit));
	g_assert_null(lf_spirit_describe(f->spirit));

	/* the corpse pin is gone and the chosen pin is the player's own again */
	g_assert_cmpuint(lf_map_pins_get_count(pins), ==, 1);
	{
		g_autoptr(LfMapPin) chosen = lf_map_pins_get(pins, lf_map_pins_get_chosen(pins));

		g_assert_nonnull(chosen);
	}
	lf_hook_bus_disconnect(f->world.hooks, id);
	spy_clear(&spy);

	/* --- the run speed is the player's own again --- */
	g_assert_cmpfloat_with_epsilon(formula_speed(4.0), 4.0, 1e-6);
	step_seconds(f, 0.3);
	g_assert_cmpint(lf_player_motor_get_speed_attribute(lf_session_get_player_motor(f->session)), ==,
	                MIN(lf_entity_get_attribute(player(f), LF_ATTRIBUTE_SPEED), 100));
}

static void
test_healer_resurrection(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfCombatFeel *feel;
	LfEquipTable *equipment;
	LfItem *dagger;
	gfloat feet[3];
	gfloat away[3];
	gint max_condition;
	gint attributes;
	Spy spy;
	guint id;

	(void)data;
	feel = lf_combat_feel_get_for_session(f->session);
	equipment = lf_entity_get_equipment(player(f));
	lf_equip_table_clear(equipment);
	dagger = lf_item_builder_create_weapon(lf_session_get_item_templates(f->session), TEMPLATE_DAGGER, 0,
	                                       lf_entity_get_gender(player(f)),
	                                       lf_session_get_random(f->session), NULL);
	lf_item_collection_add(lf_entity_get_items(player(f)), dagger);
	/* the builder's reference: the pack holds its own */
	g_object_unref(dagger);
	g_assert_cmpint(lf_equip_table_equip(equipment, dagger, NULL), !=, LF_EQUIP_SLOT_NONE);
	max_condition = lf_item_get_max_condition(dagger);
	lf_item_set_condition(dagger, max_condition);

	die(f);
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);

	/* --- away from the healer: refused --- */
	lf_session_get_player_position(f->session, feet);
	memcpy(away, feet, sizeof(away));
	away[0] += 40.0f;
	lf_session_teleport_player(f->session, away);
	g_assert_false(lf_spirit_can_resurrect_at_healer(f->spirit));
	g_assert_false(lf_spirit_resurrect_at_healer(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_session_teleport_player(f->session, feet);
	g_assert_true(lf_spirit_can_resurrect_at_healer(f->spirit));

	/* --- at the healer: the sickness and the wear --- */
	g_assert_true(lf_spirit_resurrect_at_healer(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_ALIVE);
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, MAX(lf_entity_get_max_health(player(f)) / 2, 1));
	g_assert_cmpint(lf_item_get_condition(dagger), ==,
	                max_condition - lf_combat_feel_condition_loss(max_condition, 10));
	g_assert_cmpfloat(lf_combat_feel_get_debuff_remaining(feel, &attributes), ==, 300.0);
	g_assert_cmpint(attributes, ==, 10);
	lf_session_step(f->session, 0.02);
	g_assert_cmpint(lf_effect_manager_get_stat_mod(lf_entity_get_effects(player(f)), LF_ATTRIBUTE_STRENGTH),
	                ==, -10);

	/* --- the sickness is a timer: it runs out --- */
	g_object_set(f->world.config, "death-debuff-seconds", 2, "death-durability-loss", 0, NULL);
	die(f);
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	max_condition = lf_item_get_condition(dagger);
	g_assert_true(lf_spirit_resurrect_at_healer(f->spirit, &error));
	g_assert_no_error(error);
	/* the durability loss is optional: off, the piece keeps its condition */
	g_assert_cmpint(lf_item_get_condition(dagger), ==, max_condition);
	g_assert_cmpfloat(lf_combat_feel_get_debuff_remaining(feel, NULL), ==, 2.0);
	step_seconds(f, 2.5);
	g_assert_cmpfloat(lf_combat_feel_get_debuff_remaining(feel, &attributes), ==, 0.0);
	g_assert_cmpint(attributes, ==, 0);
	lf_session_step(f->session, 0.02);
	g_assert_cmpint(lf_effect_manager_get_stat_mod(lf_entity_get_effects(player(f)), LF_ATTRIBUTE_STRENGTH),
	                ==, 0);

	/* --- a mod can waive the sickness --- */
	g_object_set(f->world.config, "death-debuff-seconds", 300, NULL);
	memset(&spy, 0, sizeof(spy));
	spy.set_debuff = 0;
	id = lf_hook_bus_connect(f->world.hooks, LF_HOOK_SPIRIT_RESURRECT, spy_resurrect, &spy, NULL, 0);
	die(f);
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_true(lf_spirit_resurrect_at_healer(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(spy.how, ==, "healer");
	g_assert_cmpfloat(lf_combat_feel_get_debuff_remaining(feel, NULL), ==, 0.0);
	lf_hook_bus_disconnect(f->world.hooks, id);
	spy_clear(&spy);
}

/* =========================================================================
 * Outdoors: the spirit healer closest by travel
 * ========================================================================= */

static void
test_outdoor_release(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	const LfSpiritPlace *corpse;
	const LfSpiritPlace *home;
	const gchar *name;
	gboolean is_stone;
	gchar *dead_space;
	Spy spy;
	guint id;
	gint map_x;
	gint map_y;

	(void)data;
	/* --- out of the dungeon, into the town's pixel --- */
	g_assert_true(lf_world_exit_interior(world(f), &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_EXTERIOR);
	/* walk a little from the arrival so the corpse is not at the healer */
	walk_to(f, 6.0f);
	lf_session_step(f->session, 0.05);

	memset(&spy, 0, sizeof(spy));
	spy.set_debuff = -1;
	id = lf_hook_bus_connect(f->world.hooks, LF_HOOK_SPIRIT_HEALER, spy_healer, &spy, NULL, 0);
	die(f);
	corpse = lf_spirit_get_corpse(f->spirit);
	g_assert_nonnull(corpse);
	g_assert_cmpstr(corpse->space, ==, "exterior");
	dead_space = g_strdup(corpse->space);

	/* --- the release: the closest healer, here the town's own --- */
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(spy.kind, ==, "healer");
	g_assert_cmpstr(spy.name, ==, LF_TS_TOWN_NAME);
	g_assert_cmpfloat(spy.length, >=, 0.0);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_EXTERIOR);
	g_assert_true(lf_world_get_map_pixel(world(f), &map_x, &map_y));
	g_assert_cmpint(map_x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(map_y, ==, LF_TS_TOWN_Y);
	home = lf_spirit_get_home(f->spirit, &name, &is_stone);
	g_assert_nonnull(home);
	g_assert_false(is_stone);
	g_assert_cmpstr(name, ==, LF_TS_TOWN_NAME);
	g_assert_cmpstr(home->space, ==, dead_space);
	g_assert_true(lf_spirit_can_resurrect_at_healer(f->spirit));
	/* the corpse is where it fell, a pin marks it */
	corpse = lf_spirit_get_corpse(f->spirit);
	g_assert_cmpstr(corpse->space, ==, "exterior");
	g_assert_cmpuint(lf_map_pins_get_count(lf_map_pins_get_for_session(f->session)), ==, 1);

	/* --- a mod picks another graveyard: the far village --- */
	lf_hook_bus_disconnect(f->world.hooks, id);
	spy_clear(&spy);
	g_free(dead_space);
	g_assert_true(lf_spirit_resurrect_at_healer(f->spirit, &error));
	g_assert_no_error(error);
}

static gboolean
pick_other_graveyard(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	lf_hook_event_set_int(event, "map-x", 5);
	lf_hook_event_set_int(event, "map-y", 5);
	lf_hook_event_set_string(event, "name", "A mod's graveyard");
	return FALSE;
}

static void
test_choose_graveyard_hook(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	const gchar *name;
	gint map_x;
	gint map_y;
	guint id;

	(void)data;
	g_assert_true(lf_world_exit_interior(world(f), &error));
	g_assert_no_error(error);
	id = lf_hook_bus_connect(f->world.hooks, LF_HOOK_SPIRIT_HEALER, pick_other_graveyard, NULL, NULL, 0);
	die(f);
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_map_pixel(world(f), &map_x, &map_y));
	g_assert_cmpint(map_x, ==, 5);
	g_assert_cmpint(map_y, ==, 5);
	g_assert_nonnull(lf_spirit_get_home(f->spirit, &name, NULL));
	g_assert_cmpstr(name, ==, "A mod's graveyard");
	lf_hook_bus_disconnect(f->world.hooks, id);
}

/* a corpse in a building: the ghost is at the healer, the corpse behind its door */
static void
test_corpse_behind_a_door(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gdouble bearing;
	gdouble metres;
	gboolean elsewhere;
	gfloat start[3];

	(void)data;
	/* the dungeon is the corpse's space; the healer is outside it */
	die(f);
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_DUNGEON);

	/* the ghost leaves the dungeon (a script, a door): the corpse is behind its door */
	g_assert_true(lf_world_exit_interior(world(f), &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_EXTERIOR);
	g_assert_true(lf_spirit_session_is_ghost(f->session));
	g_assert_true(lf_spirit_get_corpse_direction(f->spirit, &bearing, &metres, &elsewhere));
	g_assert_true(elsewhere);
	g_assert_cmpfloat(bearing, >=, 0.0);
	g_assert_cmpfloat(bearing, <, 360.0);
	{
		g_autofree gchar *line = NULL;

		line = lf_spirit_describe(f->spirit);
		g_assert_nonnull(strstr(line, "behind a door"));
	}

	/* at the door the ghost may rise: it is taken to the corpse inside */
	lf_session_get_player_position(f->session, start);
	if (lf_spirit_can_resurrect_at_corpse(f->spirit)) {
		g_assert_true(lf_spirit_resurrect_at_corpse(f->spirit, &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_DUNGEON);
		g_assert_false(lf_spirit_session_is_ghost(f->session));
	}
}


/* =========================================================================
 * What the dead see and touch: the corpse, the healer, the stones
 * ========================================================================= */

/* the sight of @kind in the active space, NULL for none (owned by @sights) */
static const LfSpiritSight *
find_sight(
	GPtrArray         *sights,
	LfSpiritSightKind  kind
){
	guint i;

	for (i = 0; i < sights->len; i++)
		if (((const LfSpiritSight *)g_ptr_array_index(sights, i))->kind == kind)
			return (const LfSpiritSight *)g_ptr_array_index(sights, i);
	return NULL;
}

static guint
count_sights(
	LfSpirit          *spirit,
	LfSpiritSightKind  kind
){
	g_autoptr(GPtrArray) sights = NULL;
	guint count;
	guint i;

	sights = lf_spirit_get_sights(spirit);
	count = 0;
	for (i = 0; i < sights->len; i++)
		if (((const LfSpiritSight *)g_ptr_array_index(sights, i))->kind == kind)
			count++;
	return count;
}

/* the player stands @metres from @target (west of it) and looks at its middle */
static void
face_from(
	Fx           *f,
	const gfloat *target,
	gfloat        metres,
	gfloat        lift
){
	gfloat feet[3];
	gfloat eye[3];
	gfloat direction[3];
	gdouble dx;
	gdouble dy;
	gdouble dz;

	feet[0] = target[0] - metres;
	feet[1] = target[1];
	feet[2] = target[2];
	lf_session_teleport_player(f->session, feet);
	g_assert_true(lf_session_get_player_ray(f->session, eye, direction));
	dx = (gdouble)target[0] - eye[0];
	dy = (gdouble)target[1] + lift - eye[1];
	dz = (gdouble)target[2] - eye[2];
	lf_session_set_player_look(f->session, (gfloat)(atan2(dx, dz) * 180.0 / G_PI),
	                           (gfloat)(atan2(dy, hypot(dx, dz)) * 180.0 / G_PI));
}

static void
test_sights_in_a_dungeon(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) sights = NULL;
	g_autoptr(GError) error = NULL;
	const LfSpiritSight *corpse;
	const LfSpiritPlace *place;
	LfActivationResult result;
	gfloat at[3];
	gfloat eye[3];
	gfloat direction[3];
	Spy spy;
	guint id;

	(void)data;
	/* --- the living see the stones, never a corpse or a healer --- */
	sights = lf_spirit_get_sights(f->spirit);
	g_assert_cmpuint(sights->len, ==, 1);
	g_assert_cmpint(((const LfSpiritSight *)g_ptr_array_index(sights, 0))->kind, ==, LF_SPIRIT_SIGHT_STONE);
	g_assert_cmpuint(((const LfSpiritSight *)g_ptr_array_index(sights, 0))->archive, ==, LF_SPIRIT_STONE_ARCHIVE);
	g_assert_cmpuint(((const LfSpiritSight *)g_ptr_array_index(sights, 0))->record, ==, LF_SPIRIT_STONE_RECORD);
	g_assert_false(((const LfSpiritSight *)g_ptr_array_index(sights, 0))->home);
	g_clear_pointer(&sights, g_ptr_array_unref);

	/* --- the dead: the body lies where it fell --- */
	walk_to(f, 6.0f);
	lf_session_get_player_position(f->session, at);
	die(f);
	sights = lf_spirit_get_sights(f->spirit);
	corpse = find_sight(sights, LF_SPIRIT_SIGHT_CORPSE);
	g_assert_nonnull(corpse);
	g_assert_cmpuint(corpse->archive, ==, LF_SPIRIT_CORPSE_ARCHIVE);
	g_assert_cmpuint(corpse->record, ==, LF_SPIRIT_CORPSE_RECORD);
	g_assert_cmpfloat(distance(corpse->position, at), <, 0.01f);
	g_assert_null(find_sight(sights, LF_SPIRIT_SIGHT_HEALER));
	g_clear_pointer(&sights, g_ptr_array_unref);

	/* --- the ghost: at its stone (the home one), the corpse, no healer in a dungeon --- */
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	sights = lf_spirit_get_sights(f->spirit);
	g_assert_nonnull(find_sight(sights, LF_SPIRIT_SIGHT_CORPSE));
	g_assert_null(find_sight(sights, LF_SPIRIT_SIGHT_HEALER));
	g_assert_true(find_sight(sights, LF_SPIRIT_SIGHT_STONE)->home);
	g_clear_pointer(&sights, g_ptr_array_unref);

	/* --- standing on its stone and looking away it touches nothing --- */
	g_assert_true(lf_session_get_player_ray(f->session, eye, direction));
	g_assert_false(lf_spirit_activate(f->spirit, eye, direction, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* --- the corpse looked at from 2 m and activated: the ghost rises there --- */
	memset(&spy, 0, sizeof(spy));
	spy.set_debuff = -1;
	id = lf_hook_bus_connect(f->world.hooks, LF_HOOK_SPIRIT_RESURRECT, spy_resurrect, &spy, NULL, 0);
	face_from(f, at, 2.0f, 0.3f);
	memset(&result, 0, sizeof(result));
	g_assert_true(lf_session_activate(f->session, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_CONSUMED);
	g_assert_cmpstr(spy.how, ==, "corpse");
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_ALIVE);
	g_assert_cmpuint(count_sights(f->spirit, LF_SPIRIT_SIGHT_CORPSE), ==, 0);
	g_assert_cmpuint(count_sights(f->spirit, LF_SPIRIT_SIGHT_STONE), >=, 1);

	/* --- the living touch no sight: the spirit answers nothing --- */
	g_assert_false(lf_spirit_activate(f->spirit, eye, direction, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* --- a stone other than the ghost's own: it rises there, at the healer's price --- */
	lf_session_get_player_position(f->session, at);
	g_assert_true(lf_spirit_add_stone(f->spirit, "Side stone", at));
	{
		g_autoptr(GPtrArray) stones = NULL;
		const LfSpiritStone *entrance;
		gfloat by_door[3];
		const gchar *name;

		stones = lf_spirit_get_stones(f->spirit, NULL);
		entrance = (const LfSpiritStone *)g_ptr_array_index(stones, 0);
		g_assert_true(entrance->entrance);
		by_door[0] = (gfloat)entrance->position[0] + 0.5f;
		by_door[1] = (gfloat)entrance->position[1];
		by_door[2] = (gfloat)entrance->position[2];
		lf_session_teleport_player(f->session, by_door);
		die(f);
		g_assert_true(lf_spirit_release(f->spirit, &error));
		g_assert_no_error(error);
		place = lf_spirit_get_home(f->spirit, &name, NULL);
		g_assert_nonnull(place);
		g_assert_cmpstr(name, ==, "Entrance stone");
	}
	g_clear_pointer(&spy.how, g_free);
	face_from(f, at, 2.5f, 1.0f);
	g_assert_true(lf_session_activate(f->session, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(spy.how, ==, "healer");
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_ALIVE);
	g_assert_cmpfloat(lf_combat_feel_get_debuff_remaining(lf_combat_feel_get_for_session(f->session), NULL),
	                  >, 0.0);
	lf_hook_bus_disconnect(f->world.hooks, id);
	spy_clear(&spy);
}

static void
test_spirit_healer_figure(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) sights = NULL;
	g_autoptr(GError) error = NULL;
	const LfSpiritSight *healer;
	const LfSpiritPlace *home;
	LfActivationResult result;
	gfloat healer_at[3];
	gfloat home_at[3];
	gfloat eye[3];
	gfloat direction[3];
	gfloat metres;
	gchar *line;

	(void)data;
	g_assert_true(lf_world_exit_interior(world(f), &error));
	g_assert_no_error(error);
	walk_to(f, 6.0f);
	lf_session_step(f->session, 0.05);

	/* --- outside, the living see nothing of the dead --- */
	sights = lf_spirit_get_sights(f->spirit);
	g_assert_cmpuint(sights->len, ==, 0);
	g_clear_pointer(&sights, g_ptr_array_unref);

	/* --- the ghost at the healer: the healer stands before it --- */
	die(f);
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	lf_session_get_player_position(f->session, home_at);
	home = lf_spirit_get_home(f->spirit, NULL, NULL);
	g_assert_nonnull(home);
	sights = lf_spirit_get_sights(f->spirit);
	healer = find_sight(sights, LF_SPIRIT_SIGHT_HEALER);
	g_assert_nonnull(healer);
	g_assert_cmpuint(healer->archive, ==, LF_SPIRIT_HEALER_ARCHIVE);
	g_assert_cmpuint(healer->record, ==, LF_SPIRIT_HEALER_RECORD);
	g_assert_true(healer->home);
	g_assert_cmpstr(healer->name, ==, LF_TS_TOWN_NAME);
	memcpy(healer_at, healer->position, sizeof(healer_at));
	metres = hypotf(healer_at[0] - home_at[0], healer_at[2] - home_at[2]);
	g_assert_cmpfloat(metres, >=, 1.19f);
	g_assert_cmpfloat(metres, <=, (gfloat)LF_SPIRIT_HEALER_DISTANCE + 0.01f);
	/* the same spot every time it is asked */
	g_clear_pointer(&sights, g_ptr_array_unref);
	sights = lf_spirit_get_sights(f->spirit);
	g_assert_cmpfloat(distance(find_sight(sights, LF_SPIRIT_SIGHT_HEALER)->position, healer_at), <, 0.01f);
	/* the corpse lies 6 m back, outside, also seen */
	g_assert_nonnull(find_sight(sights, LF_SPIRIT_SIGHT_CORPSE));

	/* --- spoken to: the healer's question first --- */
	face_from(f, healer_at, 2.0f, 1.2f);
	g_assert_true(lf_session_get_player_ray(f->session, eye, direction));
	memset(&result, 0, sizeof(result));
	g_assert_true(lf_session_activate(f->session, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_CONSUMED);
	g_assert_true(lf_spirit_is_healer_asking(f->spirit));
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_GHOST);
	line = lf_spirit_describe(f->spirit);
	g_assert_nonnull(strstr(line, "spirit healer asks"));
	g_free(line);

	/* --- the question lapses --- */
	step_seconds(f, LF_SPIRIT_HEALER_ASK_SECONDS + 0.5);
	g_assert_false(lf_spirit_is_healer_asking(f->spirit));

	/* --- asked again, answered: the healer raises it with the sickness --- */
	{
		LfSpiritSightKind kind;

		face_from(f, healer_at, 2.0f, 1.2f);
		g_assert_true(lf_session_get_player_ray(f->session, eye, direction));
		g_assert_true(lf_spirit_activate(f->spirit, eye, direction, &kind, &error));
		g_assert_no_error(error);
		g_assert_cmpint(kind, ==, LF_SPIRIT_SIGHT_HEALER);
		g_assert_true(lf_spirit_is_healer_asking(f->spirit));
		g_assert_true(lf_spirit_activate(f->spirit, eye, direction, &kind, &error));
		g_assert_no_error(error);
	}
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_ALIVE);
	g_assert_false(lf_spirit_is_healer_asking(f->spirit));
	g_assert_cmpfloat(lf_combat_feel_get_debuff_remaining(lf_combat_feel_get_for_session(f->session), NULL),
	                  >, 0.0);

	/* --- alive again: the healer is gone from sight --- */
	g_assert_cmpuint(count_sights(f->spirit, LF_SPIRIT_SIGHT_HEALER), ==, 0);
	g_assert_cmpuint(count_sights(f->spirit, LF_SPIRIT_SIGHT_CORPSE), ==, 0);
}

/* the stone at the dungeon's door: the enter marker on the ground, else the start */
static void
door_of(
	Fx     *f,
	gfloat *out
){
	LfScene *scene;

	scene = lf_world_get_scene(world(f));
	g_assert_nonnull(scene);
	if (!lf_scene_get_marker(scene, LF_SCENE_MARKER_ENTER, 0, out))
		g_assert_true(lf_scene_get_marker(scene, LF_SCENE_MARKER_START, 0, out));
}

static void
test_entrance_stone_late(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) stones = NULL;
	g_autoptr(GVariant) bare = NULL;
	g_autoptr(GError) error = NULL;
	const LfSpiritStone *stone;
	GVariantDict dict;
	gfloat door[3];

	(void)data;
	/* --- classic: in the dungeon, no stone --- */
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_DUNGEON);
	stones = lf_spirit_get_stones(f->spirit, NULL);
	g_assert_cmpuint(stones->len, ==, 0);
	g_clear_pointer(&stones, g_ptr_array_unref);
	door_of(f, door);

	/* --- the mode switched on inside: the entrance stone at the door at once --- */
	g_object_set(f->world.config, "death-mode", LF_DEATH_MODE_SPIRIT, NULL);
	stones = lf_spirit_get_stones(f->spirit, NULL);
	g_assert_cmpuint(stones->len, ==, 1);
	stone = (const LfSpiritStone *)g_ptr_array_index(stones, 0);
	g_assert_true(stone->entrance);
	g_assert_cmpfloat_with_epsilon(stone->position[0], door[0], 1e-3);
	g_assert_cmpfloat_with_epsilon(stone->position[2], door[2], 1e-3);
	g_assert_cmpfloat(stone->position[1], <=, door[1] + 1e-3);
	g_clear_pointer(&stones, g_ptr_array_unref);
	/* switching again lights no second one */
	g_object_set(f->world.config, "death-mode", LF_DEATH_MODE_CLASSIC, NULL);
	g_object_set(f->world.config, "death-mode", LF_DEATH_MODE_SPIRIT, NULL);
	g_assert_cmpuint(count_sights(f->spirit, LF_SPIRIT_SIGHT_STONE), ==, 1);

	/* --- a state without stones (an older save): lit lazily at the release --- */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "state", "s", "alive");
	bare = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_true(lf_spirit_restore_state(f->spirit, bare, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(count_sights(f->spirit, LF_SPIRIT_SIGHT_STONE), ==, 0);
	walk_to(f, 5.0f);
	die(f);
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	stones = lf_spirit_get_stones(f->spirit, NULL);
	g_assert_cmpuint(stones->len, ==, 1);
	stone = (const LfSpiritStone *)g_ptr_array_index(stones, 0);
	g_assert_true(stone->entrance);
	g_assert_cmpfloat_with_epsilon(stone->position[0], door[0], 1e-3);
	g_assert_cmpfloat_with_epsilon(stone->position[2], door[2], 1e-3);
}

static void
test_ghost_speed_hook(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gfloat before[3];
	gfloat after[3];
	gfloat alive_metres;
	gfloat ghost_metres;
	LfMotorInput input;
	guint i;

	(void)data;
	/* --- the living: the formula is the motor's own --- */
	g_assert_cmpfloat_with_epsilon(formula_speed(4.0), 4.0, 1e-9);

	/* --- a walk of one second, alive then as a ghost --- */
	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	input.yaw = 90.0f;
	lf_session_set_player_look(f->session, 90.0f, 0.0f);
	lf_session_get_player_position(f->session, before);
	lf_session_set_player_input(f->session, &input);
	for (i = 0; i < 30; i++)
		lf_session_step(f->session, 1.0 / 30.0);
	lf_session_get_player_position(f->session, after);
	alive_metres = hypotf(after[0] - before[0], after[2] - before[2]);

	die(f);
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_cmpfloat_with_epsilon(formula_speed(4.0), 4.0 * LF_SPIRIT_GHOST_SPEED_MULTIPLIER, 1e-6);
	lf_session_set_player_look(f->session, 90.0f, 0.0f);
	lf_session_get_player_position(f->session, before);
	lf_session_set_player_input(f->session, &input);
	for (i = 0; i < 30; i++)
		lf_session_step(f->session, 1.0 / 30.0);
	lf_session_get_player_position(f->session, after);
	ghost_metres = hypotf(after[0] - before[0], after[2] - before[2]);
	g_test_message("a second's walk: alive %.2f m, ghost %.2f m", alive_metres, ghost_metres);
	if (alive_metres > 0.5f)
		g_assert_cmpfloat(ghost_metres, >, alive_metres * 1.3f);

	/* --- risen: the hook is gone --- */
	g_assert_true(lf_spirit_offer_resurrection(f->spirit, "a test", 10.0));
	g_assert_true(lf_spirit_accept_offer(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_cmpfloat_with_epsilon(formula_speed(4.0), 4.0, 1e-9);
}

/* =========================================================================
 * Instances: the ghost runs back into the delve that holds its corpse
 * ========================================================================= */

static void
test_instance_reentry(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) stones = NULL;
	g_autoptr(LfSceneObject) door = NULL;
	g_autofree gchar *key = NULL;
	LfTransform identity;
	LfDelves *delves;
	gboolean handled;
	gfloat dead_at[3];
	gfloat feet[3];

	(void)data;
	delves = lf_delves_get_for_session(f->session);
	g_assert_nonnull(delves);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_EXTERIOR);

	/* --- a run: the instance's own entrance stone --- */
	g_assert_true(lf_delves_start(delves, 0, 1, 1, 1, &error));
	g_assert_no_error(error);
	key = lf_world_get_space_key(world(f));
	g_assert_true(g_str_has_suffix(key, ":delve"));
	g_assert_cmpstr(lf_delves_get_run_space_key(delves), ==, key);
	stones = lf_spirit_get_stones(f->spirit, key);
	g_assert_cmpuint(stones->len, ==, 1);
	g_clear_pointer(&stones, g_ptr_array_unref);

	/* --- the death in the instance, the ghost at its stone --- */
	walk_to(f, 4.0f);
	lf_session_get_player_position(f->session, dead_at);
	die(f);
	g_assert_true(lf_spirit_holds_space(f->session, key));
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_spirit_get_corpse(f->spirit)->space, ==, key);

	/* --- the ghost walks out: the run is kept for it, and its stones --- */
	g_assert_true(lf_world_exit_interior(world(f), &error));
	g_assert_no_error(error);
	step_seconds(f, 0.3);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_EXTERIOR);
	g_assert_true(lf_delves_in_run(delves));
	g_assert_true(lf_spirit_holds_space(f->session, key));
	g_assert_false(lf_spirit_holds_space(f->session, "exterior"));
	g_assert_false(lf_spirit_holds_space(NULL, key));
	stones = lf_spirit_get_stones(f->spirit, key);
	g_assert_cmpuint(stones->len, >=, 1);
	g_clear_pointer(&stones, g_ptr_array_unref);

	/* --- a building door is the activation's; the dungeon's leads back in --- */
	lf_transform_identity(&identity);
	door = lf_scene_object_new(LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0, 4242, &identity);
	{
		LfBuildingKey building;

		memset(&building, 0, sizeof(building));
		lf_scene_object_set_building(door, &building);
		g_assert_true(lf_spirit_ghost_door(f->spirit, door, &handled, &error));
		g_assert_false(handled);
		g_clear_object(&door);
	}
	door = lf_scene_object_new(LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0, 4243, &identity);
	g_assert_true(lf_spirit_ghost_door(f->spirit, door, &handled, &error));
	g_assert_no_error(error);
	g_assert_true(handled);
	{
		g_autofree gchar *now = NULL;

		now = lf_world_get_space_key(world(f));
		g_assert_cmpstr(now, ==, key);
	}
	g_assert_true(lf_delves_in_run(delves));
	g_assert_true(lf_spirit_session_is_ghost(f->session));
	/* the ghost runs to its corpse inside and rises there */
	lf_session_teleport_player(f->session, dead_at);
	g_assert_true(lf_spirit_resurrect_at_corpse(f->spirit, &error));
	g_assert_no_error(error);
	step_seconds(f, 0.3);
	g_assert_true(lf_delves_in_run(delves));

	/* --- a ghost that rises outside lets the run go --- */
	walk_to(f, 1.0f);
	lf_session_get_player_position(f->session, feet);
	die(f);
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_exit_interior(world(f), &error));
	g_assert_no_error(error);
	step_seconds(f, 0.3);
	g_assert_true(lf_delves_in_run(delves));
	g_assert_true(lf_spirit_offer_resurrection(f->spirit, "a passer-by", 10.0));
	g_assert_true(lf_spirit_accept_offer(f->spirit, &error));
	g_assert_no_error(error);
	step_seconds(f, 0.3);
	g_assert_false(lf_delves_in_run(delves));

	/* --- without a run nothing offline keeps an instance --- */
	walk_to(f, 1.0f);
	die(f);
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	{
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) moved = NULL;
		GVariantDict dict;

		/* the corpse in a delve instance that no run holds */
		state = lf_spirit_save_state(f->spirit);
		g_variant_dict_init(&dict, state);
		g_variant_dict_insert_value(&dict, "corpse",
			g_variant_new("(siiiiidddd)", key, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y, 0, 0, 0,
			              (gdouble)feet[0], (gdouble)feet[1], (gdouble)feet[2], 0.0));
		moved = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_true(lf_spirit_restore_state(f->spirit, moved, &error));
		g_assert_no_error(error);
	}
	g_assert_false(lf_spirit_enter_corpse_space(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
}

/* =========================================================================
 * Offers
 * ========================================================================= */

static void
test_offers(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gdouble seconds;

	(void)data;
	/* --- none while alive --- */
	g_assert_false(lf_spirit_offer_resurrection(f->spirit, "a cleric", 30.0));
	g_assert_false(lf_spirit_accept_offer(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_null(lf_spirit_get_offer(f->spirit, NULL));

	/* --- a dead player at the prompt accepts where the corpse lies --- */
	die(f);
	g_assert_true(lf_spirit_offer_resurrection(f->spirit, "a cleric", 30.0));
	g_assert_cmpstr(lf_spirit_get_offer(f->spirit, &seconds), ==, "a cleric");
	g_assert_cmpfloat(seconds, ==, 30.0);
	g_assert_true(lf_spirit_accept_offer(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_ALIVE);
	g_assert_false(lf_session_is_player_dead(f->session));
	g_assert_false(lf_entity_is_dead(player(f)));
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, MAX(lf_entity_get_max_health(player(f)) / 2, 1));
	g_assert_null(lf_spirit_get_offer(f->spirit, NULL));

	/* --- an offer runs out on its timer --- */
	die(f);
	g_assert_true(lf_spirit_offer_resurrection(f->spirit, NULL, 2.0));
	g_assert_cmpstr(lf_spirit_get_offer(f->spirit, NULL), ==, "someone");
	step_seconds(f, 1.0);
	g_assert_nonnull(lf_spirit_get_offer(f->spirit, &seconds));
	g_assert_cmpfloat(seconds, <, 1.5);
	step_seconds(f, 1.5);
	g_assert_null(lf_spirit_get_offer(f->spirit, NULL));
	g_assert_false(lf_spirit_accept_offer(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- the default timer is the option's; 0 never runs out --- */
	g_object_set(f->world.config, "death-spirit-offer-seconds", 45, NULL);
	g_assert_true(lf_spirit_offer_resurrection(f->spirit, "a mod", -1.0));
	g_assert_cmpstr(lf_spirit_get_offer(f->spirit, &seconds), ==, "a mod");
	g_assert_cmpfloat(seconds, ==, 45.0);
	g_assert_true(lf_spirit_offer_resurrection(f->spirit, "a priest", 0.0));
	step_seconds(f, 5.0);
	g_assert_cmpstr(lf_spirit_get_offer(f->spirit, &seconds), ==, "a priest");
	g_assert_cmpfloat(seconds, ==, 0.0);

	/* --- a ghost may decline, or accept where it stands --- */
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_true(lf_spirit_offer_resurrection(f->spirit, "a bard", 20.0));
	g_assert_true(lf_spirit_decline_offer(f->spirit));
	g_assert_false(lf_spirit_decline_offer(f->spirit));
	g_assert_true(lf_spirit_offer_resurrection(f->spirit, "a bard", 20.0));
	{
		g_autofree gchar *line = NULL;

		line = lf_spirit_describe(f->spirit);
		g_assert_nonnull(strstr(line, "a bard offers resurrection"));
	}
	g_assert_true(lf_spirit_resurrect(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_ALIVE);
	g_assert_false(lf_spirit_resurrect(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
}

/* =========================================================================
 * Classic and hardcore are untouched
 * ========================================================================= */

static void
test_classic_unaffected(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) stones = NULL;

	(void)data;
	g_assert_cmpint(lf_combat_feel_get_death_mode(lf_combat_feel_get_for_session(f->session)), ==,
	                LF_DEATH_MODE_CLASSIC);
	g_assert_false(lf_spirit_is_enabled(f->spirit));
	/* no stones are lit in the classic game */
	stones = lf_spirit_get_stones(f->spirit, NULL);
	g_assert_cmpuint(stones->len, ==, 0);
	g_clear_pointer(&stones, g_ptr_array_unref);
	walk_to(f, 100.0f);
	step_seconds(f, 1.1);
	stones = lf_spirit_get_stones(f->spirit, NULL);
	g_assert_cmpuint(stones->len, ==, 0);

	/* the death is the classic one: dead, no prompt, nothing to release */
	die(f);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_ALIVE);
	g_assert_null(lf_spirit_get_corpse(f->spirit));
	g_assert_false(lf_spirit_release(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_spirit_offer_resurrection(f->spirit, "a cleric", 10.0));
	g_assert_true(lf_session_is_player_dead(f->session));
	g_assert_false(lf_spirit_entity_is_ghost(player(f)));
}

static void
test_hardcore_unaffected(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	/* death.mode spirit, but the hardcore option keeps its own death */
	g_object_set(f->world.config, "activities-permadeath", TRUE, NULL);
	g_assert_cmpint(lf_combat_feel_get_death_mode(lf_combat_feel_get_for_session(f->session)), ==,
	                LF_DEATH_MODE_SPIRIT);
	g_assert_false(lf_spirit_is_enabled(f->spirit));
	die(f);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_ALIVE);
	g_assert_null(lf_spirit_get_corpse(f->spirit));
	g_assert_false(lf_spirit_release(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_session_is_player_dead(f->session));
	g_assert_false(lf_spirit_offer_resurrection(f->spirit, "a cleric", 10.0));
	g_assert_false(lf_spirit_session_is_ghost(f->session));
}

/* =========================================================================
 * Save
 * ========================================================================= */

static void
test_save_state(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) stones = NULL;
	const LfSpiritPlace *corpse;
	const gchar *name;
	gboolean is_stone;
	gdouble seconds;
	guint i;
	static const gchar * const broken[] = {
		"{'state': <'sleeping'>}",
		"{'state': <'ghost'>}",
		"{'state': <'dead'>}",
		"{'killer': <'x'>}",
		"{'state': <'alive'>, 'offer-from': <'a'>, 'offer-left': <-3.0>}",
		"{'state': <'alive'>, 'stones': <[('', 1.0, 2.0, 3.0, 'bad', false)]>}",
		"{'state': <'dead'>, 'corpse': <('dungeon:1,1', 5000, 1, 0, 0, 0, 1.0, 2.0, 3.0, 0.0)>}"
	};

	(void)data;
	/* --- a ghost with stones and an offer --- */
	walk_to(f, 90.0f);
	step_seconds(f, 1.1);
	die(f);
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_true(lf_spirit_offer_resurrection(f->spirit, "a cleric", 40.0));
	state = g_variant_ref_sink(lf_spirit_save_state(f->spirit));
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));

	/* --- a round trip through the state --- */
	lf_spirit_reset(f->spirit);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_ALIVE);
	g_assert_null(lf_spirit_get_corpse(f->spirit));
	g_assert_true(lf_spirit_restore_state(f->spirit, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_GHOST);
	corpse = lf_spirit_get_corpse(f->spirit);
	g_assert_nonnull(corpse);
	g_assert_cmpstr(corpse->space, !=, "");
	g_assert_nonnull(lf_spirit_get_home(f->spirit, &name, &is_stone));
	g_assert_true(is_stone);
	g_assert_cmpstr(name, ==, "Checkpoint stone 1");
	g_assert_cmpstr(lf_spirit_get_offer(f->spirit, &seconds), ==, "a cleric");
	g_assert_cmpfloat(seconds, >, 0.0);
	stones = lf_spirit_get_stones(f->spirit, NULL);
	g_assert_cmpuint(stones->len, ==, 2);
	g_clear_pointer(&stones, g_ptr_array_unref);

	/* --- broken states change nothing --- */
	for (i = 0; i < G_N_ELEMENTS(broken); i++) {
		g_autoptr(GVariant) bad = NULL;

		bad = g_variant_parse(NULL, broken[i], NULL, NULL, &error);
		g_assert_no_error(error);
		g_assert_false(lf_spirit_restore_state(f->spirit, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_GHOST);
	}
	{
		g_autoptr(GVariant) scalar = NULL;

		scalar = g_variant_ref_sink(g_variant_new_int32(3));
		g_assert_false(lf_spirit_restore_state(f->spirit, scalar, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
}

static void
test_save_slot(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) stones = NULL;
	LfSaveGame *save;
	LfMapPins *pins;
	const LfSpiritPlace *corpse;
	const LfSpiritPlace *home;
	gfloat dead_at[3];
	gfloat feet[3];
	gdouble before_x;
	gdouble before_z;

	(void)data;
	walk_to(f, 90.0f);
	step_seconds(f, 1.1);
	walk_to(f, 4.0f);
	lf_session_get_player_position(f->session, dead_at);
	die(f);

	/* --- the dead cannot be saved --- */
	save = lf_session_get_save_game(f->session);
	g_assert_false(lf_save_game_save(save, "dead", LF_SAVE_KIND_MANUAL, "Dead", &error));
	g_clear_error(&error);

	/* --- the ghost can --- */
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	corpse = lf_spirit_get_corpse(f->spirit);
	before_x = corpse->position[0];
	before_z = corpse->position[2];
	g_assert_true(lf_save_game_save(save, "ghost", LF_SAVE_KIND_MANUAL, "Ghost", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_save_game_get_section_version(save, LF_SPIRIT_SAVE_SECTION), ==, 1);
	g_assert_cmpuint(lf_save_game_get_builtin_version(LF_SPIRIT_SAVE_SECTION), ==, 1);

	/* --- the player lives and wanders; the load brings the ghost back --- */
	lf_spirit_reset(f->spirit);
	g_assert_false(lf_spirit_session_is_ghost(f->session));
	g_assert_true(lf_save_game_load(save, "ghost", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_GHOST);
	g_assert_true(lf_spirit_session_is_ghost(f->session));
	g_assert_true(lf_spirit_entity_is_ghost(player(f)));
	g_assert_true(lf_player_get_god_mode(LF_PLAYER(player(f))));
	g_assert_false(lf_session_is_player_dead(f->session));
	corpse = lf_spirit_get_corpse(f->spirit);
	g_assert_nonnull(corpse);
	g_assert_cmpfloat_with_epsilon(corpse->position[0], before_x, 1e-3);
	g_assert_cmpfloat_with_epsilon(corpse->position[2], before_z, 1e-3);
	home = lf_spirit_get_home(f->spirit, NULL, NULL);
	g_assert_nonnull(home);
	stones = lf_spirit_get_stones(f->spirit, NULL);
	g_assert_cmpuint(stones->len, ==, 2);
	/* the corpse pin came back with the pins and still is the compass mark */
	pins = lf_map_pins_get_for_session(f->session);
	g_assert_cmpuint(lf_map_pins_get_count(pins), ==, 1);
	{
		g_autoptr(LfMapPin) chosen = lf_map_pins_get(pins, lf_map_pins_get_chosen(pins));

		g_assert_nonnull(chosen);
	}
	/* the player stands at the stone and can walk back and rise */
	lf_session_get_player_position(f->session, feet);
	g_assert_cmpfloat(distance(feet, dead_at), <, 8.0f);
	g_assert_true(lf_spirit_can_resurrect_at_corpse(f->spirit));
	g_assert_true(lf_spirit_resurrect_at_corpse(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_false(lf_spirit_session_is_ghost(f->session));
	g_assert_false(lf_player_get_god_mode(LF_PLAYER(player(f))));

	/* --- an alive save clears a ghost: the load of an older state --- */
	g_assert_true(lf_save_game_save(save, "alive", LF_SAVE_KIND_MANUAL, "Alive", &error));
	g_assert_no_error(error);
	die(f);
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_true(lf_save_game_load(save, "alive", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_ALIVE);
	g_assert_false(lf_spirit_session_is_ghost(f->session));
	g_assert_false(lf_spirit_entity_is_ghost(player(f)));
	g_assert_null(lf_spirit_get_corpse(f->spirit));
}

/* =========================================================================
 * lf.spirit from Lua
 * ========================================================================= */

static void
test_script(
	Fx            *f,
	gconstpointer  data
){
	static const gchar source[] =
		"ok = true\n"
		"local function check(c) if not c then ok = false end end\n"
		"check(lf.spirit.enabled())\n"
		"check(lf.spirit.state() == 'alive')\n"
		"check(lf.spirit.corpse() == nil)\n"
		"check(lf.spirit.home() == nil)\n"
		"check(lf.spirit.describe() == nil)\n"
		"check(lf.spirit.stones() ~= nil)\n"
		"check(lf.spirit.add_stone('Scripted'))\n"
		"check(lf.spirit.release() == false)\n"
		"lf.entity.kill(lf.entity.player())\n"
		"check(lf.spirit.state() == 'dead')\n"
		"check(lf.spirit.corpse() ~= nil)\n"
		"check(lf.spirit.offer('a script', 30))\n"
		"check(lf.spirit.offer_state() ~= nil)\n"
		"check(lf.spirit.decline())\n"
		"check(lf.spirit.release())\n"
		"check(lf.spirit.state() == 'ghost')\n"
		"check(lf.spirit.home() ~= nil)\n"
		"check(lf.spirit.direction() ~= nil)\n"
		"check(lf.spirit.describe() ~= nil)\n"
		"check(lf.spirit.healers() ~= nil)\n"
		"check(lf.spirit.can_healer())\n"
		"check(lf.spirit.resurrect_corpse() == false or lf.spirit.state() == 'alive')\n"
		"if lf.spirit.state() == 'ghost' then check(lf.spirit.resurrect()) end\n"
		"check(lf.spirit.state() == 'alive')\n";
	g_autoptr(GError) error = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	LrgScripting *scripting;
	GValue value = G_VALUE_INIT;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend in the linked libregnum");
		return;
	}
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "spirit.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(host, f->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
}

/* =========================================================================
 * The gaps unit G5: a realm runs the death
 * ========================================================================= */

typedef struct {
	GPtrArray *asked;   /* gchar*: the requests sent to the "realm" */
	gboolean   online;
} Realm;

static gboolean
realm_ask(
	LfSpirit    *spirit,
	const gchar *request,
	gpointer     user_data
){
	Realm *realm;

	(void)spirit;
	realm = (Realm *)user_data;
	if (!realm->online)
		return FALSE;
	g_ptr_array_add(realm->asked, g_strdup(request));
	return TRUE;
}

static const gchar *
last_asked(Realm *realm)
{
	return realm->asked->len > 0 ? (const gchar *)g_ptr_array_index(realm->asked, realm->asked->len - 1) : "";
}

/*
 * With a realm (classic death.mode, as an online game whose realm runs
 * death-spirit): the spirit is on, the realm's death opens the prompt,
 * every step is asked of the realm and nothing happens until it answers,
 * the release and the rising take the realm's places and numbers (no
 * mods' say), leaving the realm ends a death.
 */
static void
test_realm(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	const gchar *name;
	gboolean stone;
	gfloat feet[3];
	gfloat stone_at[3];
	Realm realm;

	(void)data;
	realm.asked = g_ptr_array_new_with_free_func(g_free);
	realm.online = TRUE;
	g_assert_false(lf_spirit_is_enabled(f->spirit));
	lf_spirit_set_realm(f->spirit, realm_ask, &realm, NULL);
	g_assert_true(lf_spirit_is_realm(f->spirit));
	g_assert_true(lf_spirit_is_enabled(f->spirit));

	/* --- the realm's death: the prompt, the corpse here --- */
	lf_session_get_player_position(f->session, feet);
	g_assert_true(lf_spirit_realm_died(f->spirit, "Rat"));
	g_assert_true(lf_session_is_player_dead(f->session));
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_DEAD);
	g_assert_cmpstr(lf_spirit_get_killer(f->spirit), ==, "Rat");
	g_assert_nonnull(lf_spirit_get_corpse(f->spirit));
	/* told again (a log-in): nothing changes but the name */
	g_assert_true(lf_spirit_realm_died(f->spirit, "Rat Lord"));
	g_assert_cmpstr(lf_spirit_get_killer(f->spirit), ==, "Rat Lord");

	/* --- the release is asked, not done --- */
	g_assert_true(lf_spirit_release(f->spirit, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(last_asked(&realm), ==, "release");
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_DEAD);
	/* the realm cannot be reached: refused, still dead */
	realm.online = FALSE;
	g_assert_false(lf_spirit_release(f->spirit, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	realm.online = TRUE;

	/* --- the realm's answer: a stone 5 m off, the ghost there --- */
	stone_at[0] = feet[0] + 5.0f;
	stone_at[1] = feet[1];
	stone_at[2] = feet[2];
	g_assert_true(lf_spirit_realm_released(f->spirit, TRUE, "the entrance stone", -1, -1, stone_at, TRUE, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_GHOST);
	g_assert_false(lf_session_is_player_dead(f->session));
	g_assert_nonnull(lf_spirit_get_home(f->spirit, &name, &stone));
	g_assert_cmpstr(name, ==, "the entrance stone");
	g_assert_true(stone);
	lf_session_get_player_position(f->session, feet);
	g_assert_cmpfloat_with_epsilon(feet[0], stone_at[0], 1e-3);

	/* --- the realm's stones replace the space's --- */
	lf_spirit_realm_set_stones(f->spirit, NULL, stone_at, 1);
	{
		g_autoptr(GPtrArray) stones = lf_spirit_get_stones(f->spirit, NULL);

		g_assert_cmpuint(stones->len, ==, 1);
	}

	/* --- the steps are asked: corpse, healer, the spirit action --- */
	g_assert_true(lf_spirit_resurrect_at_corpse(f->spirit, &error));
	g_assert_cmpstr(last_asked(&realm), ==, "corpse");
	g_assert_true(lf_spirit_resurrect_at_healer(f->spirit, &error));
	g_assert_cmpstr(last_asked(&realm), ==, "healer");
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_GHOST);

	/* --- an offer: accepted is asked; the realm's lapse forgets it --- */
	g_assert_true(lf_spirit_offer_resurrection(f->spirit, "Brienne", 0.0));
	g_assert_true(lf_spirit_accept_offer(f->spirit, &error));
	g_assert_cmpstr(last_asked(&realm), ==, "accept");
	lf_spirit_realm_offer_ended(f->spirit);
	g_assert_null(lf_spirit_get_offer(f->spirit, NULL));

	/* --- the rising with the realm's numbers: a healer's, sick and worn --- */
	g_assert_true(lf_spirit_realm_risen(f->spirit, LF_SPIRIT_HOW_HEALER, 50, 10, 300, 10, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_ALIVE);
	g_assert_cmpint(lf_entity_get_health(player(f)), ==, MAX(lf_entity_get_max_health(player(f)) / 2, 1));
	g_assert_false(lf_spirit_realm_risen(f->spirit, LF_SPIRIT_HOW_HEALER, 50, 0, 0, 0, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- leaving the realm in a death: offline the character lives --- */
	g_assert_true(lf_spirit_realm_died(f->spirit, "Rat"));
	lf_spirit_set_realm(f->spirit, NULL, NULL, NULL);
	g_assert_false(lf_spirit_is_realm(f->spirit));
	g_assert_cmpint(lf_spirit_get_state(f->spirit), ==, LF_SPIRIT_STATE_ALIVE);
	g_assert_false(lf_session_is_player_dead(f->session));
	g_assert_false(lf_spirit_is_enabled(f->spirit));
	g_ptr_array_unref(realm.asked);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/spirit/healer-choice", test_healer_choice);
	g_test_add_func("/spirit/healer-copy-and-enums", test_healer_copy_and_enums);
	g_test_add_func("/spirit/path-length", test_path_length);
	g_test_add_func("/spirit/stone-by-path-not-straight-line", test_stone_by_path_not_straight_line);
	g_test_add_func("/spirit/look-and-speed", test_look_and_speed);
	g_test_add_func("/spirit/healer-placement", test_healer_placement);
	g_test_add_func("/spirit/sight-pick", test_sight_pick);

#define ADD(path, mode, func) \
	g_test_add(path, Fx, GINT_TO_POINTER(mode), fx_setup, func, fx_teardown)
	ADD("/spirit/world-healers", 1, test_world_healers);
	ADD("/spirit/stones", 1, test_stones_lit_by_walking);
	ADD("/spirit/dungeon-release", 1, test_dungeon_release_and_corpse);
	ADD("/spirit/ghost-restrictions", 1, test_ghost_restrictions);
	ADD("/spirit/corpse-resurrection", 1, test_corpse_resurrection);
	ADD("/spirit/healer-resurrection", 1, test_healer_resurrection);
	ADD("/spirit/outdoor-release", 1, test_outdoor_release);
	ADD("/spirit/choose-graveyard-hook", 1, test_choose_graveyard_hook);
	ADD("/spirit/corpse-behind-a-door", 1, test_corpse_behind_a_door);
	ADD("/spirit/offers", 1, test_offers);
	ADD("/spirit/sights-in-a-dungeon", 1, test_sights_in_a_dungeon);
	ADD("/spirit/healer-figure", 1, test_spirit_healer_figure);
	ADD("/spirit/entrance-stone-late", 0, test_entrance_stone_late);
	ADD("/spirit/ghost-speed", 1, test_ghost_speed_hook);
	ADD("/spirit/instance-reentry", 2, test_instance_reentry);
	ADD("/spirit/classic-unaffected", 0, test_classic_unaffected);
	ADD("/spirit/hardcore-unaffected", 1, test_hardcore_unaffected);
	ADD("/spirit/save-state", 1, test_save_state);
	ADD("/spirit/save-slot", 1, test_save_slot);
	ADD("/spirit/script", 1, test_script);
	ADD("/spirit/realm", 0, test_realm);
#undef ADD

	return g_test_run();
}

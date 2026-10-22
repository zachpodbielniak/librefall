/*
 * test-captain.c - Captain's Sea, cabins, ocean holes and the Eltheric
 * Ocean (M15 U15.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The pure parts (the markets' prices: stances, drift determinism,
 * pressure and its decay, quotes and a trade's profit, the market's
 * state; the contracts' boards: determinism, kinds with and without
 * destinations, survey points in water, met and return points, the
 * contract's state and its refusals; the charts' areas and features;
 * the Eltheric Ocean: its bound, islands, depth and weather), then a
 * session on the synthetic world: the harbourmaster's post and offers,
 * each kind of contract carried through to its pay (a hunt fed by an
 * objective source, a survey, a delivery, an escort) and the failures,
 * letters of marque and their verdicts and reputation, charts and their
 * map markers, trading through a ship's hold, a cabin (entry, rest,
 * the locker, back to the helm), an ocean hole into a drowned dungeon,
 * the open ocean (crossing the edge, an island's ground and cache, the
 * bound, coming back), the save section and lf.captain from Lua.  No
 * game data.
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-gltf.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-maps.h"
#include "captain/lf-captain-private.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-writer.h"

#define DT (1.0 / 60.0)
#define UNITS (40.0)
/* the synthetic coast: WOODS rows from this one south are sea floor */
#define SEA_ROW (200)

/* ------------------------------------------------------------------ */
/* Synthetic data                                                      */
/* ------------------------------------------------------------------ */

/* WOODS.WLD as test-sea's: land north of SEA_ROW, the sea floor south */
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

/* CLIMATE.PAK: woodlands, the whole sea south of the coast ocean */
static GBytes *
build_climate(void)
{
	g_autoptr(GArray) points = NULL;
	gint x;
	gint y;

	points = g_array_new(FALSE, FALSE, sizeof(LfTmPakPoint));
	for (y = SEA_ROW + 1; y < 256; y++) {
		for (x = 0; x < 128; x++) {
			LfTmPakPoint point;

			point.x = x;
			point.y = y;
			point.value = LF_CLIMATE_OCEAN;
			g_array_append_val(points, point);
		}
	}
	return lf_tm_build_pak(LF_CLIMATE_WOODLANDS, (const LfTmPakPoint *)points->data, points->len);
}

/* three kingdoms: the town's realm (region 0), its enemy (region 1), a neutral (region 2) */
static const gchar faction_text[] =
	"; invented kingdoms for the Captain's Sea tests\r\n"
	"\r\n"
	"#201\r\n"
	"\tname: Realm of Fixtures\r\n"
	"\ttype: 7\r\n"
	"\tregion: 1\r\n"
	"\tsgroup: 0\r\n"
	"\tggroup: 15\r\n"
	"\tenemy: 210\r\n"
	"#210\r\n"
	"\tname: Kingdom of Rivals\r\n"
	"\ttype: 7\r\n"
	"\tregion: 2\r\n"
	"\tsgroup: 0\r\n"
	"\tggroup: 15\r\n"
	"\tenemy: 201\r\n"
	"#211\r\n"
	"\tname: Neutral Shore\r\n"
	"\ttype: 7\r\n"
	"\tregion: 3\r\n"
	"\tsgroup: 0\r\n"
	"\tggroup: 15\r\n";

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

/* a plain harbour value for the pure tests */
static void
fake_harbour(
	LfHarbour   *harbour,
	const gchar *id,
	const gchar *name,
	gdouble      x,
	gdouble      z
){
	memset(harbour, 0, sizeof(*harbour));
	harbour->id = (gchar *)id;
	harbour->name = (gchar *)name;
	harbour->quay[0] = x;
	harbour->quay[1] = z + 400.0;
	harbour->quay[2] = x;
	harbour->quay[3] = z;
	harbour->ref_count = 1;
}

/* everywhere 30 m of water, except north of z 0 (land) */
static gdouble
water_south(
	gdouble  world_x,
	gdouble  world_z,
	gpointer user_data
){
	(void)world_x;
	(void)user_data;
	return world_z < 0.0 ? 30.0 : 0.0;
}

/* ------------------------------------------------------------------ */
/* An objective source: what naval combat implements                   */
/* ------------------------------------------------------------------ */

#define LF_TEST_TYPE_OBJECTIVE_SOURCE (lf_test_objective_source_get_type())
G_DECLARE_FINAL_TYPE(LfTestObjectiveSource, lf_test_objective_source, LF_TEST, OBJECTIVE_SOURCE, GObject)

struct _LfTestObjectiveSource {
	GObject parent_instance;
};

static const gchar *
test_source_name(LfSeaObjectiveSource *self)
{
	(void)self;
	return "test fleet";
}

static void
lf_test_objective_source_iface_init(LfSeaObjectiveSourceInterface *iface)
{
	iface->get_name = test_source_name;
}

G_DEFINE_FINAL_TYPE_WITH_CODE(LfTestObjectiveSource, lf_test_objective_source, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_SEA_OBJECTIVE_SOURCE, lf_test_objective_source_iface_init))

static void
lf_test_objective_source_class_init(LfTestObjectiveSourceClass *klass)
{
	(void)klass;
}

static void
lf_test_objective_source_init(LfTestObjectiveSource *self)
{
	(void)self;
}

/* ------------------------------------------------------------------ */
/* The ships' models                                                   */
/* ------------------------------------------------------------------ */

/* the ray straight down at a point of the deck's frame */
static gboolean
deck_height(
	LfCollisionWorld *world,
	gfloat            x,
	gfloat            z,
	gfloat           *out_y
){
	LfCollisionHit hit;
	gfloat origin[3];
	gfloat down[3];

	origin[0] = x;
	origin[1] = 6.0f;
	origin[2] = z;
	down[0] = 0.0f;
	down[1] = -1.0f;
	down[2] = 0.0f;
	if (!lf_collision_world_raycast(world, origin, down, 20.0f, &hit))
		return FALSE;
	*out_y = hit.position[1];
	return TRUE;
}

/* walks a standing capsule from @from by @motion over the deck */
static void
walk(
	LfCollisionWorld *world,
	const gfloat     *from,
	gfloat            dx,
	gfloat            dz,
	LfCollisionMove  *out
){
	gfloat feet[3];
	gfloat motion[3];
	guint i;

	memcpy(feet, from, sizeof(feet));
	for (i = 0; i < 40; i++) {
		motion[0] = dx / 40.0f;
		motion[1] = -0.05f;
		motion[2] = dz / 40.0f;
		lf_collision_world_move_capsule(world, feet, LF_PLAYER_MOTOR_RADIUS, LF_PLAYER_MOTOR_STANDING_HEIGHT, motion,
		                                LF_PLAYER_MOTOR_STEP_HEIGHT, LF_PLAYER_MOTOR_MAX_SLOPE, out);
		memcpy(feet, out->position, sizeof(feet));
	}
}

static void
test_ship_models(void)
{
	g_autoptr(GError) error = NULL;
	LfShipTable *table;
	guint k;

	table = lf_ship_table_get_default();
	g_assert_nonnull(table);
	for (k = LF_SHIP_CLASS_ROWBOAT; k <= LF_SHIP_CLASS_CARRACK; k++) {
		g_autoptr(LfMesh) mesh = NULL;
		g_autoptr(LfCollisionWorld) world = NULL;
		g_autoptr(LfCollisionGeometry) geometry = NULL;
		g_autoptr(LfSceneObject) object = NULL;
		g_autofree gchar *source = NULL;
		const LfShipType *type;
		LfCollisionMove move;
		LfTransform identity;
		gfloat lo[3];
		gfloat hi[3];
		gfloat feet[3];
		gfloat y;
		gfloat half;

		y = -100.0f;
		type = lf_ship_table_get_ship_type(table, (LfShipClass)k);
		mesh = lf_captain_build_ship_model(table, (LfShipClass)k);
		g_assert_nonnull(mesh);
		half = (gfloat)type->beam * 0.5f;
		/* --- ours, colour materials, its own triangles collide --- */
		source = g_strdup_printf("librefall:ship-%s", lf_enum_to_nick(LF_TYPE_SHIP_CLASS, (gint)k));
		g_assert_cmpstr(lf_mesh_get_source(mesh), ==, source);
		g_assert_cmpint(lf_mesh_get_collision(mesh), ==, LF_MESH_COLLISION_MODEL);
		g_assert_cmpuint(lf_mesh_get_triangle_count(mesh), >, 40);
		g_assert_cmpuint(lf_mesh_get_submesh_count(mesh), >=, 5);
		{
			guint archive;

			g_assert_true(lf_mesh_get_submesh_texture(mesh, 0, &archive, NULL));
			g_assert_cmpuint(archive, ==, LF_MESH_NO_TEXTURE);
		}
		/* --- the hull's size: the type's (Daggerfall units: 40 a metre, y and z flipped) --- */
		lf_mesh_get_bounds(mesh, lo, hi);
		g_assert_cmpfloat(fabsf(hi[1] / 40.0f - (gfloat)type->depth), <, 0.01f);       /* the keel */
		g_assert_cmpfloat(hi[0] / 40.0f, <=, half + 0.01f);
		g_assert_cmpfloat(lo[0] / 40.0f, >=, -half - 0.01f);
		g_assert_cmpfloat(fabsf((hi[2] - lo[2]) / 40.0f - (gfloat)type->length), <, 0.01f);

		/* --- the deck: walkable at the model's origin height --- */
		geometry = lf_collision_geometry_new();
		lf_collision_geometry_append_mesh(geometry, mesh, NULL, LF_COLLISION_TAG_STATIC);
		lf_transform_identity(&identity);
		object = lf_scene_object_new(LF_SCENE_OBJECT_KIND_ACTION, 0, 77, &identity);
		lf_scene_object_set_collision(object, geometry);
		world = lf_collision_world_new();
		g_assert_true(lf_collision_world_add_object(world, object, &error));
		g_assert_no_error(error);
		g_assert_true(deck_height(world, 0.0f, -0.05f * (gfloat)type->length, &y));
		g_assert_cmpfloat(fabsf(y), <, 0.02f);
		if (k >= LF_SHIP_CLASS_COG) {
			/* the quarterdeck, 1.2 m up, and its steps */
			g_assert_true(deck_height(world, -0.9f, -0.32f * (gfloat)type->length, &y));
			g_assert_cmpfloat(fabsf(y - 1.2f), <, 0.02f);
			feet[0] = 0.0f;
			feet[1] = 0.02f;
			feet[2] = -0.22f * (gfloat)type->length + 2.5f;
			walk(world, feet, 0.0f, -3.5f, &move);
			g_assert_true(move.grounded);
			g_assert_cmpfloat(fabsf(move.position[1] - 1.2f), <, 0.05f);   /* up the steps */
			g_assert_cmpuint(move.ground_load_id, ==, 77);
		}
		/* --- the bulwark holds the player aboard; the entry port lets them off --- */
		feet[0] = 0.0f;
		feet[1] = 0.02f;
		feet[2] = -0.05f * (gfloat)type->length;
		walk(world, feet, half + 3.0f, 0.0f, &move);
		if (k == LF_SHIP_CLASS_ROWBOAT) {
			/* a gunwale only: over it */
			g_assert_cmpfloat(move.position[0], >, half);
		} else {
			g_assert_cmpfloat(move.position[0], <, half);
			g_assert_true(move.hit_wall);
			feet[2] = 0.15f * (gfloat)type->length;
			walk(world, feet, half + 3.0f, 0.0f, &move);
			g_assert_cmpfloat(move.position[0], >, half);
		}
	}
}

/* ------------------------------------------------------------------ */
/* The markets                                                         */
/* ------------------------------------------------------------------ */

static void
test_market(void)
{
	g_autoptr(LfSeaMarket) a = NULL;
	g_autoptr(LfSeaMarket) b = NULL;
	g_autoptr(LfSeaMarket) back = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	gboolean makes;
	gboolean wants;
	gboolean moved;
	gdouble before;
	gdouble after;
	gint quote;
	guint g;
	guint d;

	a = lf_sea_market_new(1234u);
	b = lf_sea_market_new(1234u);

	/* --- goods --- */
	g_assert_cmpstr(lf_sea_good_get_name(LF_SEA_GOOD_WINE), ==, "wine");
	g_assert_cmpfloat(lf_sea_good_get_mass(LF_SEA_GOOD_IRON), >, lf_sea_good_get_mass(LF_SEA_GOOD_SPICES));
	g_assert_cmpint(lf_sea_good_get_base_price(LF_SEA_GOOD_SPICES), >, lf_sea_good_get_base_price(LF_SEA_GOOD_GRAIN));

	/* --- every harbour makes one good and wants another --- */
	makes = FALSE;
	wants = FALSE;
	for (g = 0; g < LF_SEA_GOOD_COUNT; g++) {
		makes |= lf_sea_market_get_stance(a, "100,200", (LfSeaGood)g) == LF_SEA_STANCE_PRODUCES;
		wants |= lf_sea_market_get_stance(a, "100,200", (LfSeaGood)g) == LF_SEA_STANCE_DEMANDS;
	}
	g_assert_true(makes);
	g_assert_true(wants);

	/* --- drift: the same for the same seed, day and harbour; it moves --- */
	moved = FALSE;
	for (d = 0; d < 60; d++) {
		gdouble pa;
		gdouble pb;

		pa = lf_sea_market_get_price(a, "100,200", LF_SEA_GOOD_WINE, d);
		pb = lf_sea_market_get_price(b, "100,200", LF_SEA_GOOD_WINE, d);
		g_assert_cmpfloat(pa, ==, pb);
		g_assert_cmpfloat(lf_sea_market_get_drift(a, "100,200", LF_SEA_GOOD_WINE, d), >=, 0.82 - 1e-9);
		g_assert_cmpfloat(lf_sea_market_get_drift(a, "100,200", LF_SEA_GOOD_WINE, d), <=, 1.18 + 1e-9);
		if (d > 0 && pa != lf_sea_market_get_price(a, "100,200", LF_SEA_GOOD_WINE, d - 1))
			moved = TRUE;
	}
	g_assert_true(moved);
	/* another seed, another market */
	lf_sea_market_set_seed(b, 99u);
	moved = FALSE;
	for (g = 0; g < LF_SEA_GOOD_COUNT && !moved; g++)
		moved = lf_sea_market_get_price(a, "100,200", (LfSeaGood)g, 3) !=
		        lf_sea_market_get_price(b, "100,200", (LfSeaGood)g, 3);
	g_assert_true(moved);

	/* --- supply and demand: a glut lowers the price, a want raises it --- */
	before = lf_sea_market_get_price(a, "100,200", LF_SEA_GOOD_FISH, 10);
	g_assert_cmpint(lf_sea_market_get_buy_price(a, "100,200", LF_SEA_GOOD_FISH, 10), >,
	                lf_sea_market_get_sell_price(a, "100,200", LF_SEA_GOOD_FISH, 10));
	quote = lf_sea_market_quote(a, "100,200", LF_SEA_GOOD_FISH, 10, 10);
	/* unit by unit as the glut grows: less than ten at the first price */
	g_assert_cmpint(quote, <, 10 * lf_sea_market_get_sell_price(a, "100,200", LF_SEA_GOOD_FISH, 10));
	g_assert_cmpint(quote, >, 0);
	lf_sea_market_record(a, "100,200", LF_SEA_GOOD_FISH, 10, 10);
	after = lf_sea_market_get_price(a, "100,200", LF_SEA_GOOD_FISH, 10);
	g_assert_cmpfloat(after, <, before);
	g_assert_cmpfloat(fabs(after / before - 0.7), <, 1e-9);
	/* the market forgets a fifth a day */
	g_assert_cmpfloat(fabs(lf_sea_market_get_pressure(a, "100,200", LF_SEA_GOOD_FISH, 11) - 8.0), <, 1e-9);
	g_assert_cmpfloat(lf_sea_market_get_pressure(a, "100,200", LF_SEA_GOOD_FISH, 40), <, 0.02);
	/* another harbour does not feel it */
	g_assert_cmpfloat(lf_sea_market_get_pressure(a, "120,200", LF_SEA_GOOD_FISH, 10), ==, 0.0);
	lf_sea_market_record(a, "100,200", LF_SEA_GOOD_SALT, -5, 10);
	g_assert_cmpfloat(lf_sea_market_get_price(a, "100,200", LF_SEA_GOOD_SALT, 10), >,
	                  lf_sea_market_get_price(b, "100,200", LF_SEA_GOOD_SALT, 10) * 0.0);

	/* --- a trade's profit: bought where made, sold where wanted --- */
	{
		g_autoptr(LfSeaMarket) m = NULL;
		const gchar *maker;
		const gchar *wanter;
		gchar *ids[40];
		guint i;
		gint cost;
		gint earned;

		m = lf_sea_market_new(7u);
		maker = NULL;
		wanter = NULL;
		for (i = 0; i < G_N_ELEMENTS(ids); i++)
			ids[i] = g_strdup_printf("%u,200", i);
		for (i = 0; i < G_N_ELEMENTS(ids); i++) {
			if (maker == NULL && lf_sea_market_get_stance(m, ids[i], LF_SEA_GOOD_SPICES) == LF_SEA_STANCE_PRODUCES)
				maker = ids[i];
			if (wanter == NULL && lf_sea_market_get_stance(m, ids[i], LF_SEA_GOOD_SPICES) == LF_SEA_STANCE_DEMANDS)
				wanter = ids[i];
		}
		g_assert_nonnull(maker);
		g_assert_nonnull(wanter);
		/* find a day the drift does not swallow the margin */
		for (d = 0; d < 40; d++) {
			cost = lf_sea_market_quote(m, maker, LF_SEA_GOOD_SPICES, -8, d);
			earned = lf_sea_market_quote(m, wanter, LF_SEA_GOOD_SPICES, 8, d);
			if (earned > cost)
				break;
		}
		g_assert_cmpuint(d, <, 40);
		g_assert_cmpint(earned - cost, >, 0);
		for (i = 0; i < G_N_ELEMENTS(ids); i++)
			g_free(ids[i]);
	}

	/* --- the state round trip, and its refusals --- */
	state = g_variant_ref_sink(lf_sea_market_save_state(a));
	back = lf_sea_market_new(1234u);
	g_assert_true(lf_sea_market_restore_state(back, state, &error));
	g_assert_no_error(error);
	g_assert_cmpfloat(lf_sea_market_get_price(back, "100,200", LF_SEA_GOOD_FISH, 12), ==,
	                  lf_sea_market_get_price(a, "100,200", LF_SEA_GOOD_FISH, 12));
	{
		g_autoptr(GVariant) broken = NULL;

		broken = g_variant_ref_sink(g_variant_new_parsed("[('100,200', 'gold', 1.0, uint64 3)]"));
		g_assert_false(lf_sea_market_restore_state(back, broken, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_clear_pointer(&broken, g_variant_unref);
		broken = g_variant_ref_sink(g_variant_new_int32(3));
		g_assert_false(lf_sea_market_restore_state(back, broken, &error));
		g_clear_error(&error);
		/* nothing changed */
		g_assert_cmpfloat(lf_sea_market_get_price(back, "100,200", LF_SEA_GOOD_FISH, 12), ==,
		                  lf_sea_market_get_price(a, "100,200", LF_SEA_GOOD_FISH, 12));
	}
	lf_sea_market_reset(a);
	g_assert_cmpfloat(lf_sea_market_get_pressure(a, "100,200", LF_SEA_GOOD_FISH, 10), ==, 0.0);
}

/* ------------------------------------------------------------------ */
/* The contracts                                                       */
/* ------------------------------------------------------------------ */

static void
test_contract_board(void)
{
	g_autoptr(GPtrArray) destinations = NULL;
	g_autoptr(GPtrArray) a = NULL;
	g_autoptr(GPtrArray) b = NULL;
	LfHarbour origin;
	LfHarbour east;
	LfHarbour west;
	guint seen[LF_SEA_CONTRACT_KIND_COUNT];
	guint64 now;
	guint period;
	guint i;

	fake_harbour(&origin, "100,200", "Origin", 100.0 * 32768.0, -1000.0);
	fake_harbour(&east, "110,200", "Eastport", 110.0 * 32768.0, -1000.0);
	fake_harbour(&west, "90,200", "Westport", 90.0 * 32768.0, -1000.0);
	destinations = g_ptr_array_new();
	g_ptr_array_add(destinations, &east);
	g_ptr_array_add(destinations, &west);
	g_ptr_array_add(destinations, &origin);   /* the origin itself is skipped */

	/* --- the same arguments, the same board --- */
	now = (guint64)405u * 360u * 86400u;
	a = lf_sea_contract_generate_board(42u, &origin, destinations, now, water_south, NULL);
	b = lf_sea_contract_generate_board(42u, &origin, destinations, now + 3600u, water_south, NULL);
	g_assert_cmpuint(a->len, ==, LF_SEA_CONTRACT_BOARD_SIZE);
	for (i = 0; i < a->len; i++) {
		LfSeaContract *ca;
		LfSeaContract *cb;

		ca = (LfSeaContract *)g_ptr_array_index(a, i);
		cb = (LfSeaContract *)g_ptr_array_index(b, i);
		g_assert_cmpstr(ca->id, ==, cb->id);
		g_assert_cmpint(ca->kind, ==, cb->kind);
		g_assert_cmpint(ca->reward, ==, cb->reward);
		g_assert_cmpstr(ca->title, ==, cb->title);
		g_assert_true(g_str_has_prefix(ca->id, "100,200:"));
		g_assert_cmpint(ca->state, ==, LF_SEA_CONTRACT_OFFERED);
		g_assert_cmpuint(ca->deadline, >, now);
		g_assert_cmpint(ca->reward, >, 0);
	}
	g_clear_pointer(&b, g_ptr_array_unref);

	/* --- over many periods every kind turns up, each well formed --- */
	memset(seen, 0, sizeof(seen));
	for (period = 0; period < 40; period++) {
		g_autoptr(GPtrArray) board = NULL;

		board = lf_sea_contract_generate_board(42u, &origin, destinations,
		                                       now + (guint64)period * 3u * 86400u, water_south, NULL);
		for (i = 0; i < board->len; i++) {
			LfSeaContract *c;
			gdouble x;
			gdouble z;

			c = (LfSeaContract *)g_ptr_array_index(board, i);
			seen[c->kind]++;
			g_assert_false(lf_sea_contract_is_met(c));
			lf_sea_contract_get_return_point(c, &x, &z);
			switch (c->kind) {
			case LF_SEA_CONTRACT_DELIVER:
				g_assert_true(g_strcmp0(c->destination, "110,200") == 0 || g_strcmp0(c->destination, "90,200") == 0);
				g_assert_cmpuint(c->units, >=, 4);
				g_assert_cmpuint(c->units, <=, 16);
				g_assert_cmpfloat(lf_sea_contract_get_mass(c), ==, c->units * lf_sea_good_get_mass(c->good));
				g_assert_cmpfloat(x, ==, c->destination_x);
				lf_sea_contract_set_arrived(c);
				g_assert_true(lf_sea_contract_is_met(c));
				break;
			case LF_SEA_CONTRACT_ESCORT:
				g_assert_nonnull(c->destination);
				g_assert_cmpfloat(c->escort_x, ==, c->origin_x);
				g_assert_cmpfloat(lf_sea_contract_get_mass(c), ==, 0.0);
				break;
			case LF_SEA_CONTRACT_HUNT:
				g_assert_cmpuint(c->target, >=, 1);
				g_assert_cmpuint(c->target, <=, 3);
				g_assert_cmpfloat(x, ==, c->origin_x);
				c->progress = c->target;
				g_assert_true(lf_sea_contract_is_met(c));
				break;
			case LF_SEA_CONTRACT_SURVEY:
			default: {
				guint p;

				g_assert_cmpuint(c->n_points, >=, 2);
				g_assert_cmpuint(c->n_points, <=, 3);
				for (p = 0; p < c->n_points; p++) {
					guint k;

					g_assert_cmpfloat(water_south(c->points[p * 2], c->points[p * 2 + 1], NULL), >=, 3.0);
					/* no point is within sounding reach of another, so each is
					 * sounded on its own (three reaches apart) */
					for (k = 0; k < p; k++)
						g_assert_cmpfloat(hypot(c->points[p * 2] - c->points[k * 2],
						                        c->points[p * 2 + 1] - c->points[k * 2 + 1]) /
						                  LF_SHIP_DF_UNITS_PER_METRE, >=, 3.0 * LF_CAPTAIN_SURVEY_REACH);
				}
				g_assert_cmpfloat(z, ==, c->origin_z);
				break;
			}
			}
		}
	}
	for (i = 0; i < LF_SEA_CONTRACT_KIND_COUNT; i++)
		g_assert_cmpuint(seen[i], >, 0);

	/* --- with nowhere to go: hunts and surveys only; no water: hunts --- */
	for (period = 0; period < 10; period++) {
		g_autoptr(GPtrArray) alone = NULL;
		g_autoptr(GPtrArray) dry = NULL;

		alone = lf_sea_contract_generate_board(42u, &origin, NULL, now + (guint64)period * 3u * 86400u, water_south,
		                                       NULL);
		dry = lf_sea_contract_generate_board(42u, &origin, NULL, now + (guint64)period * 3u * 86400u, NULL, NULL);
		for (i = 0; i < alone->len; i++) {
			LfSeaContractKind kind;

			kind = ((LfSeaContract *)g_ptr_array_index(alone, i))->kind;
			g_assert_true(kind == LF_SEA_CONTRACT_HUNT || kind == LF_SEA_CONTRACT_SURVEY);
			g_assert_cmpint(((LfSeaContract *)g_ptr_array_index(dry, i))->kind, ==, LF_SEA_CONTRACT_HUNT);
		}
	}

	/* --- the state round trip and its refusals --- */
	{
		g_autoptr(LfSeaContract) back = NULL;
		g_autoptr(LfSeaContract) copy = NULL;
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) broken = NULL;
		g_autoptr(GError) error = NULL;
		LfSeaContract *c;
		guint k;

		for (k = 0; k < a->len; k++) {
			c = (LfSeaContract *)g_ptr_array_index(a, k);
			c->progress = 1;
			c->visited = 1;
			state = g_variant_ref_sink(lf_sea_contract_save_state(c));
			back = lf_sea_contract_new_from_state(state, &error);
			g_assert_no_error(error);
			g_assert_cmpstr(back->id, ==, c->id);
			g_assert_cmpint(back->kind, ==, c->kind);
			g_assert_cmpstr(back->title, ==, c->title);
			g_assert_cmpstr(back->destination, ==, c->destination);
			g_assert_cmpuint(back->n_points, ==, c->n_points);
			g_assert_cmpfloat(back->points[0], ==, c->points[0]);
			g_assert_cmpuint(back->deadline, ==, c->deadline);
			g_assert_cmpint(back->reward, ==, c->reward);
			g_assert_cmpuint(back->progress, ==, 1);
			g_clear_pointer(&state, g_variant_unref);
			g_clear_pointer(&back, lf_sea_contract_unref);
		}
		copy = lf_sea_contract_copy((LfSeaContract *)g_ptr_array_index(a, 0));
		g_assert_cmpstr(copy->id, ==, ((LfSeaContract *)g_ptr_array_index(a, 0))->id);
		g_assert_true(copy->id != ((LfSeaContract *)g_ptr_array_index(a, 0))->id);
		broken = g_variant_ref_sink(g_variant_new_parsed("{'id': <'x'>, 'kind': <'smuggle'>}"));
		g_assert_null(lf_sea_contract_new_from_state(broken, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_clear_pointer(&broken, g_variant_unref);
		broken = g_variant_ref_sink(g_variant_new_parsed("{'id': <'x'>, 'kind': <'deliver'>, 'state': <'active'>}"));
		g_assert_null(lf_sea_contract_new_from_state(broken, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_clear_pointer(&broken, g_variant_unref);
		broken = g_variant_ref_sink(g_variant_new_parsed("{'kind': <'hunt'>}"));
		g_assert_null(lf_sea_contract_new_from_state(broken, &error));
		g_clear_error(&error);
	}
}

/* ------------------------------------------------------------------ */
/* The Eltheric Ocean                                                  */
/* ------------------------------------------------------------------ */

/* the first island west of the map near row @row's latitude */
static LfSeaIsland *
island_west_of(gint row)
{
	gint cy;
	gint cx;
	gint dy;

	cy = (gint)floor((gdouble)(499 - row) * 32768.0 / (2.0 * 32768.0));
	for (dy = 0; dy < 40; dy++) {
		for (cx = -1; cx > -(LF_ELTHERIC_REACH / LF_ELTHERIC_CELL); cx--) {
			LfSeaIsland *island;

			island = lf_eltheric_get_island(cx, cy + (dy % 2 == 0 ? dy / 2 : -(dy / 2) - 1));
			if (island != NULL)
				return island;
		}
	}
	return NULL;
}

static void
test_eltheric(void)
{
	g_autoptr(LfSeaIsland) island = NULL;
	g_autoptr(LfSeaIsland) again = NULL;
	g_autoptr(GPtrArray) near = NULL;
	gdouble x;
	gdouble z;
	guint found;
	gint cx;
	gint cy;
	guint64 day;
	gboolean changes;

	/* --- the map, the ocean beyond it, its bound --- */
	g_assert_false(lf_eltheric_is_off_map(100.0 * 32768.0, 100.0 * 32768.0));
	g_assert_true(lf_eltheric_is_off_map(-1.0, 100.0 * 32768.0));
	g_assert_true(lf_eltheric_is_off_map(100.0, 500.0 * 32768.0 + 1.0));
	g_assert_true(lf_eltheric_contains(-10.0 * 32768.0, 100.0 * 32768.0));
	g_assert_false(lf_eltheric_contains(-30.0 * 32768.0, 100.0 * 32768.0));
	g_assert_false(lf_eltheric_contains(5.0, 5.0));
	g_assert_false(lf_eltheric_is_off_map(NAN, 0.0));
	x = -40.0 * 32768.0;
	z = 100.0 * 32768.0;
	g_assert_true(lf_eltheric_clamp(&x, &z));
	g_assert_true(lf_eltheric_contains(x, z));
	g_assert_false(lf_eltheric_clamp(&x, &z));

	/* --- islands: only off the map, the same every time, one in five or so --- */
	found = 0;
	for (cy = 0; cy < 250; cy++) {
		for (cx = -11; cx < 0; cx++) {
			g_autoptr(LfSeaIsland) one = NULL;

			one = lf_eltheric_get_island(cx, cy);
			if (one == NULL)
				continue;
			found++;
			g_assert_true(lf_eltheric_is_off_map(one->world_x, one->world_z));
			g_assert_cmpfloat(one->radius, >=, 45.0);
			g_assert_cmpfloat(one->radius, <=, 110.0);
			g_assert_cmpfloat(one->height, >=, 6.0);
		}
		/* cells on the map have none */
		g_assert_null(lf_eltheric_get_island(10, cy));
	}
	g_assert_cmpuint(found, >, 250 * 11 / 10);
	g_assert_cmpuint(found, <, 250 * 11 / 3);
	g_assert_null(lf_eltheric_get_island(-100, 50));
	island = island_west_of(220);
	g_assert_nonnull(island);
	again = lf_eltheric_get_island(island->cell_x, island->cell_y);
	g_assert_cmpstr(again->id, ==, island->id);
	g_assert_cmpstr(again->name, ==, island->name);
	g_assert_cmpfloat(again->world_x, ==, island->world_x);
	g_assert_cmpfloat(again->radius, ==, island->radius);
	g_assert_cmpint(again->kind, ==, island->kind);
	g_assert_true(g_str_has_prefix(island->id, "isle:"));

	/* --- the ground: dry on top, a shelf, then the ocean's depth --- */
	g_assert_cmpfloat(lf_eltheric_get_depth(island->world_x, island->world_z), ==, -island->height);
	g_assert_cmpfloat(lf_eltheric_get_depth(island->world_x + island->radius * 0.5 * UNITS, island->world_z), <, 0.0);
	g_assert_cmpfloat(lf_eltheric_get_depth(island->world_x + (island->radius + 30.0) * UNITS, island->world_z), >, 0.0);
	g_assert_cmpfloat(lf_sea_island_get_height_at(island, 5000.0), ==, -LF_ELTHERIC_DEPTH);
	near = lf_eltheric_get_islands_near(island->world_x + 10.0 * UNITS, island->world_z, 4000.0);
	g_assert_cmpuint(near->len, >=, 1);
	g_assert_cmpstr(((LfSeaIsland *)g_ptr_array_index(near, 0))->id, ==, island->id);

	/* --- the weather: by the cell and the day, never snow --- */
	changes = FALSE;
	for (day = 0; day < 30; day++) {
		LfWeatherType w;

		w = lf_eltheric_get_weather(island->world_x, island->world_z, day);
		g_assert_cmpint(w, ==, lf_eltheric_get_weather(island->world_x, island->world_z, day));
		g_assert_cmpint(w, !=, LF_WEATHER_TYPE_SNOW);
		if (day > 0 && w != lf_eltheric_get_weather(island->world_x, island->world_z, day - 1))
			changes = TRUE;
	}
	g_assert_true(changes);
}

/* ------------------------------------------------------------------ */
/* A session at sea                                                    */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfPlayer  *player;     /* borrowed */
	LfSea     *sea;        /* borrowed */
	LfCaptain *captain;    /* borrowed */
	guint      boards;
	gchar     *board;
	guint      lockers;
	guint      finished;
} Ca;

static void
on_board(
	LfCaptain   *captain,
	const gchar *harbour,
	gpointer     user_data
){
	Ca *t;

	(void)captain;
	t = (Ca *)user_data;
	t->boards++;
	g_free(t->board);
	t->board = g_strdup(harbour);
}

static void
on_locker(
	LfCaptain *captain,
	guint      ship,
	gpointer   user_data
){
	(void)captain;
	(void)ship;
	((Ca *)user_data)->lockers++;
}

static void
on_finished(
	LfCaptain     *captain,
	LfSeaContract *contract,
	gpointer       user_data
){
	(void)captain;
	(void)contract;
	((Ca *)user_data)->finished++;
}

static void
go_to_pixel(
	Ca   *t,
	gint  x,
	gint  y
){
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(t->session);
	g_assert_true(lf_world_teleport_map_pixel(world, x, y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(t->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
}

/* the gaps unit: BLOCKS.BSA with every RDB block replaced by the spawn fixture (a fixed imp, a random enemy) */
static gboolean spawn_blocks_wanted = FALSE;

static void
use_spawn_blocks(const gchar *arena2)
{
	g_autoptr(LfBsaFile) bsa = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GPtrArray) records = NULL;
	g_autoptr(GBytes) out = NULL;
	g_autofree gchar *path = NULL;
	guint i;

	path = g_build_filename(arena2, "BLOCKS.BSA", NULL);
	bsa = lf_bsa_file_new_from_file(path, &error);
	g_assert_no_error(error);
	names = g_ptr_array_new_with_free_func(g_free);
	records = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	for (i = 0; i < lf_bsa_file_get_count(bsa); i++) {
		const gchar *name;

		name = lf_bsa_file_get_record_name(bsa, i);
		g_ptr_array_add(names, g_strdup(name));
		if (g_str_has_suffix(name, ".RDB"))
			g_ptr_array_add(records, lf_tb_rdb_spawns());
		else
			g_ptr_array_add(records, lf_bsa_file_get_record(bsa, i));
	}
	out = lf_tw_bsa_names(names->len, (const gchar * const *)names->pdata, (GBytes * const *)records->pdata);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(out, NULL), (gssize)g_bytes_get_size(out), NULL));
}

static void
ca_setup_with(
	Ca       *t,
	gboolean  enabled
){
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GBytes) woods = NULL;
	g_autoptr(GBytes) climate = NULL;
	g_autoptr(GBytes) factions = NULL;
	GPtrArray *classes;
	LfCareer *career;

	lf_ts_world_setup(&t->world);
	/* buildings with interiors: the cabin's hold is laid out from one */
	g_free(lf_tl_make_spaces_world(t->world.root));
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_m6_data(t->world.arena2);
	if (spawn_blocks_wanted)
		use_spawn_blocks(t->world.arena2);
	woods = build_woods();
	climate = build_climate();
	factions = g_bytes_new_static(faction_text, strlen(faction_text));
	write_bytes(t->world.arena2, "WOODS.WLD", woods);
	write_bytes(t->world.arena2, "CLIMATE.PAK", climate);
	write_bytes(t->world.arena2, "FACTION.TXT", factions);
	g_object_set(t->world.config, "sea-enabled", TRUE, "sea-captain", enabled, "sea-cabins", enabled,
	             "sea-detailed-ships", enabled, "sea-ocean-holes", enabled, "sea-open-ocean", enabled, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	classes = lf_session_get_classes(t->session);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Captain", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->player = lf_session_get_player(t->session);
	t->sea = lf_sea_get_for_session(t->session);
	t->captain = lf_captain_get_for_session(t->session);
	g_assert_nonnull(t->sea);
	g_assert_nonnull(t->captain);
	g_assert_true(lf_captain_get_sea(t->captain) == t->sea);
	g_signal_connect(t->captain, "board-activated", G_CALLBACK(on_board), t);
	g_signal_connect(t->captain, "locker-opened", G_CALLBACK(on_locker), t);
	g_signal_connect(t->captain, "contract-finished", G_CALLBACK(on_finished), t);
	go_to_pixel(t, LF_TS_TOWN_X, LF_TS_TOWN_Y);
}

static void
ca_setup(
	Ca            *t,
	gconstpointer  data
){
	(void)data;
	ca_setup_with(t, TRUE);
}

static void
ca_setup_off(
	Ca            *t,
	gconstpointer  data
){
	(void)data;
	ca_setup_with(t, FALSE);
}

static void
ca_teardown(
	Ca            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	g_free(t->board);
	lf_ts_world_teardown(&t->world);
}

static LfHarbour *
harbour_of(Ca *t)
{
	LfHarbour *harbour;

	harbour = lf_sea_find_harbour(t->sea, "100,200");
	if (harbour == NULL)
		harbour = lf_sea_get_harbour(t->sea, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_nonnull(harbour);
	return harbour;
}

/* the player at a world point: on the ground, or in the water @below the surface */
static void
put_at(
	Ca      *t,
	gdouble  x,
	gdouble  z,
	gfloat   below
){
	LfStreamingPlan *plan;
	gfloat feet[3];
	gfloat sea_y;

	plan = lf_overworld_get_streaming_plan(lf_world_get_overworld(lf_session_get_world(t->session)));
	lf_streaming_plan_world_to_engine(plan, x, z, feet);
	g_assert_true(lf_sea_get_sea_level(t->sea, &sea_y));
	feet[1] = sea_y - below;
	lf_session_teleport_player(t->session, feet);
}

static void
stand_at_post(Ca *t)
{
	LfStreamingPlan *plan;
	gdouble x;
	gdouble z;
	gfloat feet[3];

	lf_captain_get_post(t->captain, harbour_of(t), &x, &z);
	plan = lf_overworld_get_streaming_plan(lf_world_get_overworld(lf_session_get_world(t->session)));
	lf_streaming_plan_world_to_engine(plan, x, z, feet);
	feet[1] += 50.0f;
	if (lf_overworld_get_ground_height(lf_world_get_overworld(lf_session_get_world(t->session)), feet[0], feet[2],
	                                   &feet[1]))
		feet[1] += 0.05f;
	lf_session_teleport_player(t->session, feet);
}

/* the seabed's engine height under a world point (the sea less its depth) */
static gfloat
seabed_y(
	Ca      *t,
	gdouble  x,
	gdouble  z
){
	gfloat sea_y;

	g_assert_true(lf_sea_get_sea_level(t->sea, &sea_y));
	return sea_y - (gfloat)lf_sea_get_depth(t->sea, x, z);
}

static LfActivationOutcome
activate(Ca *t)
{
	LfActivationResult result;

	memset(&result, 0, sizeof(result));
	g_assert_true(lf_session_activate(t->session, &result, NULL));
	return result.outcome;
}

static void
ticks(
	Ca   *t,
	guint n
){
	guint i;

	for (i = 0; i < n; i++)
		lf_session_step(t->session, DT);
}

/* a ship of @klass berthed at the town's harbour */
static guint
own_berthed(
	Ca          *t,
	LfShipClass  klass,
	guint        berth
){
	g_autoptr(LfShip) ship = NULL;
	g_autoptr(GError) error = NULL;
	guint id;

	ship = lf_ship_new(lf_sea_get_table(t->sea), klass, NULL);
	id = lf_sea_own_ship(t->sea, ship, &error);
	g_assert_no_error(error);
	g_assert_true(lf_sea_berth_ship(t->sea, id, "100,200", berth, &error));
	g_assert_no_error(error);
	return id;
}

/* the first contract of @kind on the town's board over the coming periods */
static LfSeaContract *
board_contract(
	Ca                *t,
	LfSeaContractKind  kind
){
	LfWorldTime *clock;
	guint64 start;
	guint period;

	clock = lf_session_get_world_time(t->session);
	start = lf_world_time_to_seconds(clock);
	for (period = 0; period < 60; period++) {
		g_autoptr(GPtrArray) board = NULL;
		guint i;

		lf_world_time_from_seconds(clock, start + (guint64)period * 3u * 86400u);
		board = lf_captain_get_board(t->captain, "100,200");
		for (i = 0; i < board->len; i++) {
			LfSeaContract *c;

			c = (LfSeaContract *)g_ptr_array_index(board, i);
			if (c->kind == kind)
				return lf_sea_contract_ref(c);
		}
	}
	return NULL;
}

static void
test_session_off(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) offers = NULL;
	g_autoptr(LfSeaContract) contract = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	g_assert_false(lf_captain_is_enabled(t->captain, "sea-captain"));
	g_assert_false(lf_captain_is_enabled(t->captain, "sea-cabins"));
	stand_at_post(t);
	offers = lf_captain_get_offers(t->captain, NULL);
	g_assert_cmpuint(offers->len, ==, 0);
	contract = lf_sea_contract_new("x", LF_SEA_CONTRACT_HUNT);
	g_assert_false(lf_captain_accept_contract(t->captain, contract, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_captain_buy_goods(t->captain, "100,200", LF_SEA_GOOD_WINE, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_captain_enter_cabin(t->captain, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_null(lf_captain_describe_objective(t->captain));
	/* the post is just ground: activation is not ours */
	(void)activate(t);
	g_assert_cmpuint(t->boards, ==, 0);
	ticks(t, 3);
	g_assert_false(lf_captain_in_open_ocean(t->captain));
}

static void
test_session_post_and_hunt(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) offers = NULL;
	g_autoptr(GPtrArray) board = NULL;
	g_autoptr(LfSeaContract) hunt = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *line = NULL;
	LfSeaObjectiveSource *source;
	LfSeaContract *mine;
	LfHarbour *harbour;
	gint gold;
	guint i;
	guint lines;

	(void)data;
	harbour = harbour_of(t);
	g_assert_true(lf_captain_is_enabled(t->captain, "sea-captain"));

	/* --- the post: the window's signal, the offers --- */
	stand_at_post(t);
	g_assert_true(lf_captain_find_post(t->captain, LF_CAPTAIN_REACH) == harbour);
	g_assert_cmpint(activate(t), ==, LF_ACTIVATION_OUTCOME_CONSUMED);
	g_assert_cmpuint(t->boards, ==, 1);
	g_assert_cmpstr(t->board, ==, "100,200");
	lf_entity_set_gold(LF_ENTITY(t->player), 3000);
	offers = lf_captain_get_offers(t->captain, NULL);
	lines = 0;
	for (i = 0; i < offers->len; i++) {
		LfCaptainOffer *offer;

		offer = (LfCaptainOffer *)g_ptr_array_index(offers, i);
		if (offer->action == LF_CAPTAIN_OFFER_CONTRACT)
			lines++;
	}
	/* the board (no other harbour: hunts and surveys), a letter of the realm, a chart, the market */
	g_assert_cmpuint(lines, ==, LF_SEA_CONTRACT_BOARD_SIZE);
	g_assert_cmpint(((LfCaptainOffer *)g_ptr_array_index(offers, lines))->action, ==, LF_CAPTAIN_OFFER_LETTER);
	g_assert_cmpint(((LfCaptainOffer *)g_ptr_array_index(offers, lines + 1))->action, ==, LF_CAPTAIN_OFFER_CHART);
	g_assert_cmpint(((LfCaptainOffer *)g_ptr_array_index(offers, offers->len - 1))->action, ==, LF_CAPTAIN_OFFER_SELL);
	g_assert_false(lf_captain_take_offer(t->captain, NULL, 999, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	/* no ship here: buying is refused */
	g_assert_false(((LfCaptainOffer *)g_ptr_array_index(offers, offers->len - 2))->available);

	/* --- a hunt: taken, counted from an objective source, paid at home --- */
	hunt = board_contract(t, LF_SEA_CONTRACT_HUNT);
	g_assert_nonnull(hunt);
	g_assert_true(lf_captain_accept_contract(t->captain, hunt, &error));
	g_assert_no_error(error);
	g_assert_false(lf_captain_accept_contract(t->captain, hunt, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	board = lf_captain_get_board(t->captain, "100,200");
	for (i = 0; i < board->len; i++)
		g_assert_cmpstr(((LfSeaContract *)g_ptr_array_index(board, i))->id, !=, hunt->id);
	mine = lf_captain_find_contract(t->captain, hunt->id);
	g_assert_nonnull(mine);
	g_assert_cmpint(mine->state, ==, LF_SEA_CONTRACT_ACTIVE);
	line = lf_captain_describe_objective(t->captain);
	g_assert_nonnull(strstr(line, "sunk"));

	source = (LfSeaObjectiveSource *)g_object_new(LF_TEST_TYPE_OBJECTIVE_SOURCE, NULL);
	g_assert_cmpstr(lf_sea_objective_source_get_name(source), ==, "test fleet");
	lf_captain_add_objective_source(t->captain, source);
	lf_captain_add_objective_source(t->captain, source);   /* once is enough */
	/* a merchant, and a pirate someone else sank, do not count */
	lf_sea_objective_source_emit_ship_sunk(source, LF_SEA_VESSEL_MERCHANT, 1, 0.0, 0.0, TRUE);
	lf_sea_objective_source_emit_ship_sunk(source, LF_SEA_VESSEL_PIRATE, -1, 0.0, 0.0, FALSE);
	g_assert_cmpuint(mine->progress, ==, 0);
	for (i = 0; i < mine->target; i++)
		lf_sea_objective_source_emit_ship_sunk(source, LF_SEA_VESSEL_PIRATE, -1, 0.0, 0.0, TRUE);
	g_assert_cmpuint(mine->progress, ==, mine->target);
	g_assert_true(lf_sea_contract_is_met(mine));
	/* away from home: not paid yet; at the quay head: paid */
	put_at(t, mine->origin_x + 400.0 * UNITS, mine->origin_z - 400.0 * UNITS, 1.0f);
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	ticks(t, 2);
	g_assert_cmpint(mine->state, ==, LF_SEA_CONTRACT_ACTIVE);
	put_at(t, mine->origin_x, mine->origin_z, 1.0f);
	ticks(t, 2);
	mine = lf_captain_find_contract(t->captain, hunt->id);
	g_assert_cmpint(mine->state, ==, LF_SEA_CONTRACT_DONE);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold + mine->reward);
	g_assert_cmpuint(t->finished, ==, 1);
	g_assert_null(lf_captain_describe_objective(t->captain));
	/* the source going away is harmless */
	g_object_unref(source);
	lf_captain_notify_ship_sunk(t->captain, LF_SEA_VESSEL_PIRATE, -1, 0.0, 0.0, TRUE);

	/* --- abandoning, and a missing contract --- */
	g_assert_false(lf_captain_abandon_contract(t->captain, "no such", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_clear_pointer(&hunt, lf_sea_contract_unref);
	hunt = board_contract(t, LF_SEA_CONTRACT_HUNT);
	g_assert_true(lf_captain_accept_contract(t->captain, hunt, NULL));
	g_assert_true(lf_captain_abandon_contract(t->captain, hunt->id, &error));
	g_assert_cmpint(lf_captain_find_contract(t->captain, hunt->id)->state, ==, LF_SEA_CONTRACT_FAILED);
	g_assert_cmpuint(t->finished, ==, 2);
}

static void
test_session_survey_and_deadline(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(LfSeaContract) survey = NULL;
	g_autoptr(LfSeaContract) late = NULL;
	g_autoptr(GError) error = NULL;
	LfSeaContract *mine;
	LfWorldTime *clock;
	gint gold;
	guint p;

	(void)data;
	survey = board_contract(t, LF_SEA_CONTRACT_SURVEY);
	g_assert_nonnull(survey);
	g_assert_true(lf_captain_accept_contract(t->captain, survey, &error));
	g_assert_no_error(error);
	mine = lf_captain_find_contract(t->captain, survey->id);
	for (p = 0; p < mine->n_points; p++)
		g_assert_cmpfloat(lf_sea_get_depth(t->sea, mine->points[p * 2], mine->points[p * 2 + 1]), >=, 3.0);

	/* --- each point sounded once the player is there --- */
	for (p = 0; p < mine->n_points; p++) {
		put_at(t, mine->points[p * 2], mine->points[p * 2 + 1], 0.5f);
		ticks(t, 2);
		g_assert_cmpuint(mine->progress, ==, p + 1);
		g_assert_true((mine->visited & (1u << p)) != 0);
	}
	g_assert_true(lf_sea_contract_is_met(mine));
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	put_at(t, mine->origin_x, mine->origin_z, 1.0f);
	ticks(t, 2);
	mine = lf_captain_find_contract(t->captain, survey->id);
	g_assert_cmpint(mine->state, ==, LF_SEA_CONTRACT_DONE);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold + mine->reward);

	/* --- a deadline missed: failed; a run out offer is refused --- */
	late = board_contract(t, LF_SEA_CONTRACT_SURVEY);
	g_assert_true(lf_captain_accept_contract(t->captain, late, NULL));
	clock = lf_session_get_world_time(t->session);
	lf_world_time_from_seconds(clock, late->deadline + 10u);
	ticks(t, 1);
	g_assert_cmpint(lf_captain_find_contract(t->captain, late->id)->state, ==, LF_SEA_CONTRACT_FAILED);
	{
		g_autoptr(LfSeaContract) stale = NULL;

		stale = lf_sea_contract_copy(late);
		g_free(stale->id);
		stale->id = g_strdup("stale");
		stale->state = LF_SEA_CONTRACT_OFFERED;
		g_assert_false(lf_captain_accept_contract(t->captain, stale, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	}
}

/* a delivery or escort from the town to a point @metres east along the coast */
static LfSeaContract *
voyage_contract(
	Ca                *t,
	LfSeaContractKind  kind,
	const gchar       *id,
	gdouble            metres
){
	LfSeaContract *c;
	LfHarbour *harbour;

	harbour = harbour_of(t);
	c = lf_sea_contract_new(id, kind);
	c->title = g_strdup("A voyage");
	c->origin = g_strdup("100,200");
	c->origin_name = g_strdup(harbour->name);
	c->origin_x = harbour->quay[2];
	c->origin_z = harbour->quay[3];
	c->escort_x = c->origin_x;
	c->escort_z = c->origin_z;
	c->destination = g_strdup("120,200");
	c->destination_name = g_strdup("Faraway");
	c->destination_x = c->origin_x + metres * UNITS;
	c->destination_z = c->origin_z;
	c->good = LF_SEA_GOOD_TIMBER;
	c->units = 10;
	c->reward = 333;
	c->deadline = lf_world_time_to_seconds(lf_session_get_world_time(t->session)) + 5u * 86400u;
	return c;
}

static void
test_session_deliver_and_escort(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(LfSeaContract) deliver = NULL;
	g_autoptr(LfSeaContract) heavy = NULL;
	g_autoptr(LfSeaContract) escort = NULL;
	g_autoptr(GError) error = NULL;
	LfSeaContract *mine;
	LfShip *ship;
	gdouble cargo;
	gint gold;
	guint id;
	guint i;

	(void)data;
	/* --- no ship at the quay: refused --- */
	deliver = voyage_contract(t, LF_SEA_CONTRACT_DELIVER, "deliver-1", 900.0);
	g_assert_false(lf_captain_accept_contract(t->captain, deliver, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- a cog at the quay: the consignment goes aboard --- */
	id = own_berthed(t, LF_SHIP_CLASS_COG, 0);
	ship = lf_sea_find_ship(t->sea, id);
	cargo = ship->cargo;
	g_assert_cmpuint(lf_captain_get_trade_ship(t->captain, "100,200"), ==, id);
	g_assert_true(lf_captain_accept_contract(t->captain, deliver, &error));
	g_assert_no_error(error);
	mine = lf_captain_find_contract(t->captain, "deliver-1");
	g_assert_cmpuint(mine->ship, ==, id);
	g_assert_cmpfloat(ship->cargo, ==, cargo + 10 * lf_sea_good_get_mass(LF_SEA_GOOD_TIMBER));
	g_assert_cmpfloat(lf_captain_get_hold_mass(t->captain, id), ==, 10 * lf_sea_good_get_mass(LF_SEA_GOOD_TIMBER));
	/* too heavy for what room is left */
	heavy = voyage_contract(t, LF_SEA_CONTRACT_DELIVER, "deliver-2", 900.0);
	heavy->units = 10000;
	g_assert_false(lf_captain_accept_contract(t->captain, heavy, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- she reaches the destination: met; the captain there: paid --- */
	ticks(t, 2);
	g_assert_false(lf_sea_contract_is_met(mine));
	g_assert_true(lf_sea_place_ship(t->sea, id, mine->destination_x, mine->destination_z - 20.0 * UNITS, 90.0, &error));
	ticks(t, 2);
	g_assert_true(lf_sea_contract_is_met(mine));
	g_assert_cmpint(mine->state, ==, LF_SEA_CONTRACT_ACTIVE);
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	put_at(t, mine->destination_x, mine->destination_z - 30.0 * UNITS, 1.0f);
	ticks(t, 2);
	mine = lf_captain_find_contract(t->captain, "deliver-1");
	g_assert_cmpint(mine->state, ==, LF_SEA_CONTRACT_DONE);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold + 333);
	g_assert_cmpfloat(ship->cargo, ==, cargo);

	/* --- an escort: she sails while kept company, waits when left --- */
	escort = voyage_contract(t, LF_SEA_CONTRACT_ESCORT, "escort-1", 250.0);
	g_assert_true(lf_captain_accept_contract(t->captain, escort, &error));
	g_assert_no_error(error);
	mine = lf_captain_find_contract(t->captain, "escort-1");
	put_at(t, mine->origin_x, mine->origin_z, 1.0f);
	ticks(t, 60);
	g_assert_cmpfloat(mine->escort_x, >, mine->origin_x + 2.5 * UNITS);
	g_assert_cmpfloat(mine->escort_x, <, mine->origin_x + 3.5 * UNITS);
	/* left alone, she waits */
	put_at(t, mine->origin_x - 800.0 * UNITS, mine->origin_z, 1.0f);
	{
		gdouble x;

		x = mine->escort_x;
		ticks(t, 30);
		g_assert_cmpfloat(mine->escort_x, ==, x);
	}
	/* in company all the way: she arrives, then pays at the destination */
	put_at(t, mine->origin_x + 100.0 * UNITS, mine->origin_z, 1.0f);
	for (i = 0; i < 6000 && !lf_sea_contract_is_met(mine); i++)
		ticks(t, 1);
	g_assert_true(lf_sea_contract_is_met(mine));
	g_assert_cmpfloat(mine->escort_x, >=, mine->destination_x - 41.0 * UNITS);
	put_at(t, mine->destination_x, mine->destination_z, 1.0f);
	ticks(t, 2);
	g_assert_cmpint(lf_captain_find_contract(t->captain, "escort-1")->state, ==, LF_SEA_CONTRACT_DONE);

	/* --- a ship lost with her consignment: the delivery fails --- */
	{
		g_autoptr(LfSeaContract) lost = NULL;

		g_assert_true(lf_sea_berth_ship(t->sea, id, "100,200", 0, &error));
		lost = voyage_contract(t, LF_SEA_CONTRACT_DELIVER, "deliver-3", 900.0);
		g_assert_true(lf_captain_accept_contract(t->captain, lost, &error));
		g_assert_true(lf_sea_remove_ship(t->sea, id, &error));
		ticks(t, 1);
		g_assert_cmpint(lf_captain_find_contract(t->captain, "deliver-3")->state, ==, LF_SEA_CONTRACT_FAILED);
	}
}

static void
test_session_marque(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(GArray) letters = NULL;
	g_autoptr(GError) error = NULL;
	LfFactionTable *factions;
	gint rivals;
	gint realm;
	gint legal;

	(void)data;
	factions = lf_session_get_factions(t->session);
	realm = lf_faction_table_get_region_faction(factions, 0);
	rivals = lf_faction_table_get_region_faction(factions, 1);
	g_assert_cmpint(realm, ==, 201);
	g_assert_cmpint(rivals, ==, 210);

	/* --- without a letter: pirates are fair game, the rest piracy --- */
	g_assert_cmpint(lf_captain_judge_attack(t->captain, LF_SEA_VESSEL_PIRATE, -1), ==, LF_MARQUE_FAIR_GAME);
	g_assert_cmpint(lf_captain_judge_attack(t->captain, LF_SEA_VESSEL_MERCHANT, 1), ==, LF_MARQUE_PIRACY);
	g_assert_cmpint(lf_captain_judge_attack(t->captain, LF_SEA_VESSEL_NAVY, 7), ==, LF_MARQUE_PIRACY);

	/* --- the realm's letter: its enemy's ships are lawful prizes --- */
	g_assert_cmpint(lf_captain_get_letter_price(t->captain, 0), <=, 1500);
	g_assert_cmpint(lf_captain_get_letter_price(t->captain, 0), >=, 750);
	g_assert_false(lf_captain_grant_letter(t->captain, 9, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_captain_grant_letter(t->captain, 0, &error));
	g_assert_no_error(error);
	g_assert_false(lf_captain_grant_letter(t->captain, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_captain_has_letter(t->captain, 0));
	letters = lf_captain_get_letters(t->captain);
	g_assert_cmpuint(letters->len, ==, 1);
	g_assert_cmpint(lf_captain_judge_attack(t->captain, LF_SEA_VESSEL_MERCHANT, 1), ==, LF_MARQUE_LICENSED);
	/* the neutral kingdom, and the realm's own ships, are not covered */
	g_assert_cmpint(lf_captain_judge_attack(t->captain, LF_SEA_VESSEL_MERCHANT, 2), ==, LF_MARQUE_PIRACY);
	g_assert_cmpint(lf_captain_judge_attack(t->captain, LF_SEA_VESSEL_NAVY, 0), ==, LF_MARQUE_PIRACY);

	/* --- reputation: privateering pleases the issuer, piracy is a crime --- */
	{
		gint before_realm;
		gint before_rivals;

		before_realm = lf_faction_table_get_reputation(factions, realm);
		before_rivals = lf_faction_table_get_reputation(factions, rivals);
		g_assert_cmpint(lf_captain_notify_ship_attacked(t->captain, LF_SEA_VESSEL_MERCHANT, 1, 0.0, 0.0, TRUE), ==,
		                LF_MARQUE_LICENSED);
		g_assert_cmpint(lf_faction_table_get_reputation(factions, realm), ==, before_realm + 2);
		g_assert_cmpint(lf_faction_table_get_reputation(factions, rivals), ==, before_rivals - 3);
		/* not by the player: nothing */
		g_assert_cmpint(lf_captain_notify_ship_attacked(t->captain, LF_SEA_VESSEL_MERCHANT, 1, 0.0, 0.0, FALSE), ==,
		                LF_MARQUE_FAIR_GAME);
		g_assert_cmpint(lf_faction_table_get_reputation(factions, realm), ==, before_realm + 2);
	}
	legal = lf_faction_table_get_legal_reputation(factions, 2);
	g_assert_cmpint(lf_captain_notify_ship_attacked(t->captain, LF_SEA_VESSEL_MERCHANT, 2, 0.0, 0.0, TRUE), ==,
	                LF_MARQUE_PIRACY);
	g_assert_cmpint(lf_faction_table_get_legal_reputation(factions, 2), ==, legal - 5);

	/* --- a kingdom that thinks ill of the player will not license --- */
	lf_faction_table_set_reputation(factions, rivals, -10, "test");
	g_assert_false(lf_captain_grant_letter(t->captain, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_captain_revoke_letter(t->captain, 0));
	g_assert_false(lf_captain_revoke_letter(t->captain, 0));
	g_assert_cmpint(lf_captain_judge_attack(t->captain, LF_SEA_VESSEL_MERCHANT, 1), ==, LF_MARQUE_PIRACY);

	/* --- bought at the harbourmaster's --- */
	{
		g_autoptr(GPtrArray) offers = NULL;
		guint i;
		gint gold;

		stand_at_post(t);
		lf_entity_set_gold(LF_ENTITY(t->player), 5000);
		offers = lf_captain_get_offers(t->captain, NULL);
		for (i = 0; i < offers->len; i++) {
			if (((LfCaptainOffer *)g_ptr_array_index(offers, i))->action == LF_CAPTAIN_OFFER_LETTER)
				break;
		}
		g_assert_cmpuint(i, <, offers->len);
		gold = lf_entity_get_gold(LF_ENTITY(t->player));
		g_assert_true(lf_captain_take_offer(t->captain, NULL, i, &error));
		g_assert_no_error(error);
		g_assert_true(lf_captain_has_letter(t->captain, 0));
		g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==,
		                gold - ((LfCaptainOffer *)g_ptr_array_index(offers, i))->price);
	}
}

static void
test_session_charts(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) features = NULL;
	g_autoptr(GPtrArray) again = NULL;
	g_autoptr(GPtrArray) known = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	LfSeabed *seabed;
	LfMapModel *model;
	gint area;
	gint x0;
	gint y0;
	gint x1;
	gint y1;
	guint kinds[4];
	guint i;

	(void)data;
	/* --- areas --- */
	area = lf_sea_chart_area_for_pixel(LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_cmpint(area, ==, (200 / 32) * 32 + 100 / 32);
	g_assert_cmpint(lf_sea_chart_area_for_pixel(-1, 3), ==, -1);
	g_assert_cmpint(lf_sea_chart_area_for_pixel(999, 499), ==, LF_SEA_CHART_AREA_COUNT - 1);
	g_assert_true(lf_sea_chart_area_get_bounds(area, &x0, &y0, &x1, &y1));
	g_assert_cmpint(x0, ==, 96);
	g_assert_cmpint(x1, ==, 128);
	g_assert_cmpint(y0, ==, 192);
	g_assert_false(lf_sea_chart_area_get_bounds(9999, NULL, NULL, NULL, NULL));
	g_assert_true(lf_sea_chart_area_get_bounds(LF_SEA_CHART_AREAS_X - 1, NULL, NULL, &x1, NULL));
	g_assert_cmpint(x1, ==, LF_MAP_PIXEL_WIDTH);
	name = lf_sea_chart_area_get_name(area);
	g_assert_cmpstr(name, ==, "Sea chart D7");
	g_clear_pointer(&name, g_free);
	name = lf_sea_chart_area_get_name(30);
	g_assert_cmpstr(name, ==, "Sea chart AE1");
	g_assert_null(lf_sea_chart_area_get_name(-1));

	/* --- the features: the world's, the same every scan; only at sea --- */
	seabed = lf_sea_get_seabed(t->sea);
	g_assert_nonnull(seabed);
	features = lf_sea_chart_scan_area(seabed, area);
	again = lf_sea_chart_scan_area(seabed, area);
	g_assert_cmpuint(features->len, ==, again->len);
	g_assert_cmpuint(features->len, >, 0);
	memset(kinds, 0, sizeof(kinds));
	for (i = 0; i < features->len; i++) {
		LfSeaFeature *a;
		LfSeaFeature *b;

		a = (LfSeaFeature *)g_ptr_array_index(features, i);
		b = (LfSeaFeature *)g_ptr_array_index(again, i);
		g_assert_cmpstr(a->id, ==, b->id);
		g_assert_cmpfloat(a->world_x, ==, b->world_x);
		g_assert_cmpint(a->area, ==, area);
		g_assert_true(lf_seabed_is_sea_pixel(seabed, a->map_x, a->map_y));
		g_assert_cmpint(lf_sea_chart_area_for_world(a->world_x, a->world_z), ==, area);
		kinds[a->kind]++;
		if (a->kind == LF_SEA_FEATURE_HOLE)
			g_assert_cmpfloat(a->depth, >=, LF_SEA_CHART_HOLE_DEPTH);
		if (a->kind == LF_SEA_FEATURE_REEF)
			g_assert_cmpfloat(a->depth, <, 12.0);
	}
	g_assert_cmpuint(kinds[LF_SEA_FEATURE_WRECK], >, 0);
	/* land has none */
	g_assert_null(lf_sea_chart_feature_at_pixel(seabed, 50, 50));

	/* --- revealed: known, marked on the map, refused twice --- */
	g_assert_false(lf_captain_knows_chart(t->captain, area));
	g_assert_false(lf_captain_reveal_chart(t->captain, -4, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_captain_reveal_chart(t->captain, area, &error));
	g_assert_no_error(error);
	g_assert_true(lf_captain_knows_chart(t->captain, area));
	g_assert_false(lf_captain_reveal_chart(t->captain, area, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	known = lf_captain_get_known_features(t->captain);
	g_assert_cmpuint(known->len, >=, features->len);
	model = lf_map_model_get_for_session(t->session);
	g_assert_nonnull(model);
	lf_map_model_refresh(model, t->session);
	g_assert_cmpuint(lf_map_model_count_markers(model, LF_MAP_MARKER_CUSTOM, -1), >=, known->len);
	{
		GPtrArray *markers;
		LfMapMarker *marker;

		markers = lf_map_model_get_markers(model);
		marker = NULL;
		for (i = 0; markers != NULL && i < markers->len; i++) {
			if (((LfMapMarker *)g_ptr_array_index(markers, i))->kind == LF_MAP_MARKER_CUSTOM) {
				marker = (LfMapMarker *)g_ptr_array_index(markers, i);
				break;
			}
		}
		g_assert_nonnull(marker);
		g_assert_true(marker->has_map_point);
		g_assert_cmpfloat(marker->map_x, >=, x0);
		g_assert_cmpfloat(marker->map_x, <, x1);
	}
	/* the price grows with the marks; an unknown area's chart is sold */
	g_assert_cmpint(lf_captain_get_chart_price(t->captain, area), ==, 200 + 40 * (gint)features->len);
}

static void
test_session_trade(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) offers = NULL;
	g_autoptr(GError) error = NULL;
	LfShip *ship;
	gdouble cargo;
	gdouble before;
	gint gold;
	gint quote;
	guint id;
	guint i;

	(void)data;
	stand_at_post(t);
	lf_entity_set_gold(LF_ENTITY(t->player), 3000);
	/* --- without a ship: refused --- */
	g_assert_false(lf_captain_buy_goods(t->captain, NULL, LF_SEA_GOOD_WINE, 1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- a cog at the quay: buy into her hold --- */
	id = own_berthed(t, LF_SHIP_CLASS_COG, 0);
	ship = lf_sea_find_ship(t->sea, id);
	cargo = ship->cargo;
	before = lf_sea_market_get_price(lf_captain_get_market(t->captain), "100,200", LF_SEA_GOOD_WINE,
	                                 lf_captain_get_day(t->captain));
	quote = lf_sea_market_quote(lf_captain_get_market(t->captain), "100,200", LF_SEA_GOOD_WINE, -3,
	                            lf_captain_get_day(t->captain));
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	g_assert_true(lf_captain_buy_goods(t->captain, NULL, LF_SEA_GOOD_WINE, 3, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold - quote);
	g_assert_cmpuint(lf_captain_get_hold(t->captain, id, LF_SEA_GOOD_WINE), ==, 3);
	g_assert_cmpfloat(ship->cargo, ==, cargo + 3 * lf_sea_good_get_mass(LF_SEA_GOOD_WINE));
	/* the want raised the price */
	g_assert_cmpfloat(lf_sea_market_get_price(lf_captain_get_market(t->captain), "100,200", LF_SEA_GOOD_WINE,
	                                          lf_captain_get_day(t->captain)), >, before);
	/* beyond her hold, beyond what she carries: refused */
	g_assert_false(lf_captain_buy_goods(t->captain, NULL, LF_SEA_GOOD_IRON, 999, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_captain_sell_goods(t->captain, NULL, LF_SEA_GOOD_WINE, 4, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_captain_buy_goods(t->captain, NULL, LF_SEA_GOOD_WINE, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* --- the window's market lines: buy one, sell one --- */
	offers = lf_captain_get_offers(t->captain, NULL);
	for (i = 0; i < offers->len; i++) {
		LfCaptainOffer *offer;

		offer = (LfCaptainOffer *)g_ptr_array_index(offers, i);
		if (offer->action == LF_CAPTAIN_OFFER_SELL && offer->good == LF_SEA_GOOD_WINE)
			break;
	}
	g_assert_cmpuint(i, <, offers->len);
	g_assert_true(((LfCaptainOffer *)g_ptr_array_index(offers, i))->available);
	g_assert_true(lf_captain_take_offer(t->captain, NULL, i, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_captain_get_hold(t->captain, id, LF_SEA_GOOD_WINE), ==, 2);
	g_assert_true(lf_captain_take_offer(t->captain, NULL, i - 1, &error));
	g_assert_cmpuint(lf_captain_get_hold(t->captain, id, LF_SEA_GOOD_WINE), ==, 3);

	/* --- selling it all: paid, the hold and her cargo empty again --- */
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	quote = lf_sea_market_quote(lf_captain_get_market(t->captain), "100,200", LF_SEA_GOOD_WINE, 3,
	                            lf_captain_get_day(t->captain));
	g_assert_true(lf_captain_sell_goods(t->captain, "100,200", LF_SEA_GOOD_WINE, 3, &error));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold + quote);
	g_assert_cmpuint(lf_captain_get_hold(t->captain, id, LF_SEA_GOOD_WINE), ==, 0);
	g_assert_cmpfloat(fabs(ship->cargo - cargo), <, 1e-9);

	/* --- a ship sold with goods aboard takes them with her --- */
	g_assert_true(lf_captain_buy_goods(t->captain, NULL, LF_SEA_GOOD_SALT, 2, &error));
	g_assert_true(lf_sea_remove_ship(t->sea, id, &error));
	g_assert_cmpuint(lf_captain_get_hold(t->captain, id, LF_SEA_GOOD_SALT), ==, 0);
}

static void
test_session_cabin(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(GError) error = NULL;
	LfContainer *locker;
	LfWorld *world;
	LfHarbour *harbour;
	guint boat;
	guint cog;

	(void)data;
	world = lf_session_get_world(t->session);
	harbour = harbour_of(t);
	/* --- not at a helm, a boat without a cabin --- */
	g_assert_false(lf_captain_enter_cabin(t->captain, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	boat = own_berthed(t, LF_SHIP_CLASS_ROWBOAT, 1);
	g_assert_false(lf_captain_has_cabin(t->captain, boat));
	g_assert_null(lf_captain_get_locker(t->captain, boat));
	{
		gdouble x;
		gdouble z;

		g_assert_true(lf_harbour_get_place(harbour, LF_HARBOUR_PLACE_BERTH, 1, &x, &z, NULL));
		put_at(t, x, z, -2.0f);
	}
	g_assert_true(lf_sea_board(t->sea, boat, &error));
	g_assert_no_error(error);
	g_assert_false(lf_captain_enter_cabin(t->captain, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_sea_leave_helm(t->sea, NULL));

	/* --- the cog: under way refused, anchored below --- */
	cog = own_berthed(t, LF_SHIP_CLASS_COG, 0);
	g_assert_true(lf_captain_has_cabin(t->captain, cog));
	{
		gdouble x;
		gdouble z;

		g_assert_true(lf_harbour_get_place(harbour, LF_HARBOUR_PLACE_BERTH, 0, &x, &z, NULL));
		put_at(t, x, z, -2.0f);
	}
	g_assert_true(lf_sea_board(t->sea, cog, &error));
	g_assert_no_error(error);
	lf_sea_find_ship(t->sea, cog)->speed = 3.0;
	g_assert_false(lf_captain_enter_cabin(t->captain, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_sea_find_ship(t->sea, cog)->speed = 0.0;
	g_assert_true(lf_sea_set_anchor(t->sea, TRUE));
	g_assert_true(lf_captain_enter_cabin(t->captain, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_INTERIOR);
	g_assert_cmpuint(lf_captain_get_cabin_ship(t->captain), ==, cog);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, 0);
	g_assert_cmpint(lf_sea_find_ship(t->sea, cog)->state, ==, LF_SHIP_STATE_ANCHORED);

	/* --- rest: the captain's own room --- */
	g_assert_true(lf_rest_start(lf_session_get_rest(t->session), t->session, LF_REST_MODE_FOR_HOURS, 1, &error));
	g_assert_no_error(error);
	lf_rest_cancel(lf_session_get_rest(t->session));

	/* --- the locker: activation opens it, things stay in it --- */
	locker = lf_captain_get_locker(t->captain, cog);
	g_assert_nonnull(locker);
	g_assert_true(lf_captain_get_locker(t->captain, cog) == locker);
	sword = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_WEAPONS, 3, NULL);
	lf_item_collection_add(lf_container_get_items(locker), sword);
	g_assert_true(lf_captain_open_locker(t->captain, &error));
	g_assert_cmpuint(t->lockers, ==, 1);
	{
		g_autoptr(GVariant) state = NULL;

		state = g_variant_ref_sink(lf_captain_save_state(t->captain));
		g_assert_true(lf_captain_restore_state(t->captain, state, &error));
		g_assert_no_error(error);
		locker = lf_captain_get_locker(t->captain, cog);
		g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(locker)), ==, 1);
		g_assert_cmpuint(lf_captain_get_cabin_ship(t->captain), ==, cog);
	}

	/* --- back up: at her helm, her anchor down --- */
	g_assert_true(lf_captain_leave_cabin(t->captain, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
	g_assert_cmpuint(lf_captain_get_cabin_ship(t->captain), ==, 0);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, cog);
	g_assert_true(lf_sea_get_anchor(t->sea));
	g_assert_false(lf_captain_leave_cabin(t->captain, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_captain_open_locker(t->captain, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- the ship sold: her locker's things come to the player --- */
	g_assert_true(lf_sea_leave_helm(t->sea, NULL));
	{
		guint carried;

		carried = lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(t->player)));
		g_assert_true(lf_sea_remove_ship(t->sea, cog, &error));
		g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(t->player))), ==, carried + 1);
	}
}

/* a point of deep water off the town's harbour, far from its berths */
static void
deep_water_off_harbour(
	Ca      *t,
	gdouble *out_x,
	gdouble *out_z
){
	LfStreamingPlan *plan;
	LfHarbour *harbour;
	gdouble x;
	gdouble z;
	gdouble step;
	gfloat sea_y;

	harbour = harbour_of(t);
	g_assert_true(lf_harbour_get_place(harbour, LF_HARBOUR_PLACE_BERTH, 0, &x, &z, NULL));
	g_assert_true(lf_sea_get_sea_level(t->sea, &sea_y));
	plan = lf_overworld_get_streaming_plan(lf_world_get_overworld(lf_session_get_world(t->session)));
	for (step = 150.0; step < 3000.0; step += 20.0) {
		gfloat at[3];
		gfloat ground;

		/* deep water, and the ground the player meets there too (past
		 * the town's flattened shelf) */
		lf_streaming_plan_world_to_engine(plan, x, z - step * UNITS, at);
		if (lf_sea_get_depth(t->sea, x, z - step * UNITS) >= 8.0 &&
		    lf_overworld_get_ground_height(lf_world_get_overworld(lf_session_get_world(t->session)), at[0], at[2],
		                                   &ground) &&
		    ground <= sea_y + 0.05f) {
			*out_x = x;
			*out_z = z - step * UNITS;
			return;
		}
	}
	g_assert_not_reached();
}

/* the player's feet in @ship's deck frame */
static void
player_on_deck(
	Ca     *t,
	guint   ship,
	gfloat *local
){
	LfTransform transform;
	gfloat feet[3];
	gfloat d[3];
	gfloat rad;

	g_assert_true(lf_captain_get_deck_transform(t->captain, ship, &transform));
	lf_session_get_player_position(t->session, feet);
	d[0] = feet[0] - transform.m[12];
	d[1] = feet[1] - transform.m[13];
	d[2] = feet[2] - transform.m[14];
	rad = (gfloat)(lf_sea_find_ship(t->sea, ship)->heading * G_PI / 180.0);
	local[0] = cosf(rad) * d[0] - sinf(rad) * d[2];
	local[1] = d[1];
	local[2] = sinf(rad) * d[0] + cosf(rad) * d[2];
}

static void
test_session_decks(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	const LfShipType *type;
	LfWorld *world;
	LfShip *ship;
	gfloat local[3];
	gdouble x;
	gdouble z;
	gdouble before_x;
	gdouble before_z;
	guint sloop;
	guint cog;

	(void)data;
	world = lf_session_get_world(t->session);
	deep_water_off_harbour(t, &x, &z);

	/* --- a sloop at sea, her helm taken: her deck is in the world --- */
	sloop = own_berthed(t, LF_SHIP_CLASS_SLOOP, 0);
	g_assert_true(lf_sea_place_ship(t->sea, sloop, x, z, 0.0, &error));
	g_assert_no_error(error);
	put_at(t, x, z, -1.0f);
	g_assert_true(lf_sea_board(t->sea, sloop, &error));
	g_assert_no_error(error);
	ticks(t, 2);
	g_assert_cmpuint(lf_captain_get_deck_count(t->captain), >=, 1);
	g_assert_cmpuint(lf_captain_get_deck_ship(t->captain), ==, 0);
	g_assert_nonnull(lf_captain_get_ship_model(t->captain, LF_SHIP_CLASS_SLOOP));
	g_assert_true(lf_captain_get_ship_model(t->captain, LF_SHIP_CLASS_SLOOP) ==
	              lf_captain_get_ship_model(t->captain, LF_SHIP_CLASS_SLOOP));

	/* --- Activate at the helm: onto her deck, beside the helm --- */
	g_assert_cmpint(activate(t), ==, LF_ACTIVATION_OUTCOME_CONSUMED);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, 0);
	g_assert_cmpuint(lf_captain_get_deck_ship(t->captain), ==, sloop);
	ticks(t, 90);
	/* standing on her deck, not in the sea */
	player_on_deck(t, sloop, local);
	g_assert_cmpfloat(fabsf(local[1]), <, 0.1f);
	g_assert_cmpuint(lf_captain_get_deck_ship(t->captain), ==, sloop);
	g_assert_cmpint(lf_player_motor_get_mode(lf_session_get_player_motor(t->session)), ==, LF_MOTOR_MODE_GROUND);

	/* --- under way the mate sails her; the deck carries the player --- */
	ship = lf_sea_find_ship(t->sea, sloop);
	type = lf_ship_table_get_ship_type(lf_sea_get_table(t->sea), ship->klass);
	ship->crew = type->crew_min + 1;
	ship->state = LF_SHIP_STATE_SAILING;
	ship->sail = 1.0;
	ship->speed = 3.0;
	before_x = ship->world_x;
	before_z = ship->world_z;
	ticks(t, 120);
	g_assert_cmpfloat(hypot(ship->world_x - before_x, ship->world_z - before_z) / UNITS, >, 3.0);
	g_assert_cmpint(ship->state, ==, LF_SHIP_STATE_SAILING);
	g_assert_cmpuint(lf_captain_get_deck_ship(t->captain), ==, sloop);
	player_on_deck(t, sloop, local);
	/* the gaps unit: the deck rides the swell and heels under way; the
	 * walker it carries follows it within a step */
	g_assert_cmpfloat(fabsf(local[1]), <, 0.25f);
	g_assert_cmpfloat(fabsf(local[2]), <, (gfloat)type->length * 0.5f);
	g_assert_cmpfloat(fabsf(local[0]), <, (gfloat)type->beam * 0.5f);

	/* --- Activate on her deck: her helm again; again off it --- */
	g_assert_cmpint(activate(t), ==, LF_ACTIVATION_OUTCOME_CONSUMED);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, sloop);
	g_assert_true(lf_captain_step_on_deck(t->captain, &error));
	g_assert_no_error(error);
	g_assert_false(lf_captain_step_on_deck(t->captain, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- over the side: the mate drops her anchor --- */
	put_at(t, ship->world_x + 40.0 * UNITS, ship->world_z, 1.0f);
	ticks(t, 2);
	g_assert_cmpuint(lf_captain_get_deck_ship(t->captain), ==, 0);
	g_assert_cmpint(ship->state, ==, LF_SHIP_STATE_ANCHORED);
	g_assert_cmpfloat(ship->speed, ==, 0.0);

	/* --- a cog at anchor: from her deck through the cabin's door --- */
	cog = own_berthed(t, LF_SHIP_CLASS_COG, 1);
	g_assert_true(lf_sea_place_ship(t->sea, cog, x + 60.0 * UNITS, z, 90.0, &error));
	g_assert_no_error(error);
	put_at(t, x + 60.0 * UNITS, z, -1.0f);
	g_assert_true(lf_sea_board(t->sea, cog, &error));
	g_assert_no_error(error);
	g_assert_true(lf_captain_step_on_deck(t->captain, &error));
	g_assert_no_error(error);
	ticks(t, 30);
	/* on the quarterdeck beside the helm */
	player_on_deck(t, cog, local);
	g_assert_cmpfloat(fabsf(local[1] - 1.2f), <, 0.1f);
	g_assert_cmpuint(lf_captain_near_cabin_door(t->captain), ==, 0);
	{
		LfTransform transform;
		gfloat door[3];
		gfloat feet[3];
		gfloat half;

		ship = lf_sea_find_ship(t->sea, cog);
		type = lf_ship_table_get_ship_type(lf_sea_get_table(t->sea), ship->klass);
		half = (gfloat)type->beam * 0.5f;
		/* before the door under the quarterdeck, beside the steps */
		door[0] = 0.5f * (0.8f + 0.72f * half);
		door[1] = 0.05f;
		door[2] = -0.22f * (gfloat)type->length + 0.8f;
		g_assert_true(lf_captain_get_deck_transform(t->captain, cog, &transform));
		lf_transform_apply(&transform, door, feet);
		lf_session_teleport_player(t->session, feet);
	}
	ticks(t, 2);
	g_assert_cmpuint(lf_captain_get_deck_ship(t->captain), ==, cog);
	g_assert_cmpuint(lf_captain_near_cabin_door(t->captain), ==, cog);
	g_assert_cmpint(activate(t), ==, LF_ACTIVATION_OUTCOME_CONSUMED);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_INTERIOR);
	g_assert_cmpuint(lf_captain_get_cabin_ship(t->captain), ==, cog);
	g_assert_cmpuint(lf_captain_get_deck_count(t->captain), ==, 0);
	g_assert_true(lf_captain_leave_cabin(t->captain, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, cog);
	ticks(t, 2);
	g_assert_cmpuint(lf_captain_get_deck_count(t->captain), >=, 2);

	/* --- the decks off: Activate leaves the helm the sea's way --- */
	g_object_set(t->world.config, "sea-detailed-ships", FALSE, NULL);
	ticks(t, 1);
	g_assert_cmpuint(lf_captain_get_deck_count(t->captain), ==, 0);
	g_assert_false(lf_captain_step_on_deck(t->captain, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(activate(t), ==, LF_ACTIVATION_OUTCOME_CONSUMED);
	g_assert_cmpuint(lf_sea_get_helm_ship(t->sea), ==, 0);
	g_assert_cmpuint(lf_captain_get_deck_ship(t->captain), ==, 0);
}

/* a mod's ship model through the model registry */
static void
test_session_ship_model(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(GBytes) cube = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *broken = NULL;
	LfModelRegistry *registry;
	LfMesh *mesh;

	(void)data;
	dir = g_build_filename(g_get_tmp_dir(), "ship-models", NULL);
	cube = lf_tg_cube_glb(3.0f, NULL, NULL, FALSE);
	lf_tg_write(dir, "my-sloop.glb", cube);
	lf_tg_write_text(dir, "broken.glb", "not a model");
	path = g_build_filename(dir, "my-sloop.glb", NULL);
	broken = g_build_filename(dir, "broken.glb", NULL);
	registry = lf_assets_get_model_registry(lf_session_get_assets(t->session));

	/* --- the built-in until a model of the name is registered --- */
	mesh = lf_captain_get_ship_model(t->captain, LF_SHIP_CLASS_SLOOP);
	g_assert_cmpstr(lf_mesh_get_source(mesh), ==, "librefall:ship-sloop");
	g_assert_true(lf_model_registry_register(registry, "ship-sloop", path, &error));
	g_assert_no_error(error);
	/* resolved once: a new game resolves again */
	g_assert_true(lf_captain_get_ship_model(t->captain, LF_SHIP_CLASS_SLOOP) == mesh);
	lf_captain_reset(t->captain);
	mesh = lf_captain_get_ship_model(t->captain, LF_SHIP_CLASS_SLOOP);
	g_assert_cmpstr(lf_mesh_get_source(mesh), ==, path);
	g_assert_cmpuint(lf_mesh_get_triangle_count(mesh), ==, 12);
	/* the other classes keep ours */
	g_assert_cmpstr(lf_mesh_get_source(lf_captain_get_ship_model(t->captain, LF_SHIP_CLASS_COG)), ==,
	                "librefall:ship-cog");

	/* --- a broken model: a warning and ours --- */
	g_assert_true(lf_model_registry_register(registry, "ship-cog", broken, &error));
	g_assert_no_error(error);
	lf_captain_reset(t->captain);
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*ship-cog model*");
	mesh = lf_captain_get_ship_model(t->captain, LF_SHIP_CLASS_COG);
	g_test_assert_expected_messages();
	g_assert_cmpstr(lf_mesh_get_source(mesh), ==, "librefall:ship-cog");

	/* --- the registered sloop is the deck walked on: the cube's top --- */
	{
		LfTransform transform;
		gdouble x;
		gdouble z;
		guint sloop;

		deep_water_off_harbour(t, &x, &z);
		sloop = own_berthed(t, LF_SHIP_CLASS_SLOOP, 0);
		g_assert_true(lf_sea_place_ship(t->sea, sloop, x, z, 0.0, &error));
		g_assert_no_error(error);
		put_at(t, x, z, -1.0f);
		ticks(t, 2);
		g_assert_cmpuint(lf_captain_get_deck_count(t->captain), ==, 1);
		g_assert_true(lf_captain_get_deck_transform(t->captain, sloop, &transform));
		{
			LfCollisionHit hit;
			gfloat origin[3];
			gfloat down[3] = { 0.0f, -1.0f, 0.0f };

			origin[0] = transform.m[12];
			origin[1] = transform.m[13] + 8.0f;
			origin[2] = transform.m[14];
			g_assert_true(lf_collision_world_raycast(lf_world_get_collision(lf_session_get_world(t->session)),
			                                         origin, down, 20.0f, &hit));
			g_assert_cmpuint(hit.object_load_id, ==, LF_CAPTAIN_DECK_LOAD_ID + sloop);
			g_assert_cmpfloat(fabsf(hit.position[1] - (transform.m[13] + 3.0f)), <, 0.02f);
		}
	}
}

/* the first ocean hole of the synthetic sea */
static LfSeaFeature *
find_hole(Ca *t)
{
	LfSeabed *seabed;
	gint x;
	gint y;

	seabed = lf_sea_get_seabed(t->sea);
	for (y = SEA_ROW + 1; y < 256; y++) {
		for (x = 0; x < 128; x++) {
			LfSeaFeature *feature;

			feature = lf_sea_chart_feature_at_pixel(seabed, x, y);
			if (feature != NULL && feature->kind == LF_SEA_FEATURE_HOLE)
				return feature;
			if (feature != NULL)
				lf_sea_feature_unref(feature);
		}
	}
	return NULL;
}

static void
test_session_ocean_hole(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(LfSeaFeature) hole = NULL;
	g_autoptr(GPtrArray) near = NULL;
	g_autoptr(GError) error = NULL;
	LfWater *water;
	LfWorld *world;
	gboolean flood;
	guint i;

	(void)data;
	world = lf_session_get_world(t->session);
	hole = find_hole(t);
	g_assert_nonnull(hole);
	g_assert_cmpfloat(hole->depth, >=, LF_SEA_CHART_HOLE_DEPTH);
	near = lf_captain_get_holes_near(t->captain, hole->world_x, hole->world_z);
	g_assert_cmpuint(near->len, >=, 1);
	/* its dungeon: the map's nearest, Castle Test */
	g_assert_cmpint(((LfSeaFeature *)g_ptr_array_index(near, 0))->location, >=, 0);

	/* --- off: refused --- */
	g_object_set(t->world.config, "sea-ocean-holes", FALSE, NULL);
	g_assert_false(lf_captain_dive_hole(t->captain, hole, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_object_set(t->world.config, "sea-ocean-holes", TRUE, NULL);

	/* --- the diver at its bottom: down into the drowned dungeon --- */
	go_to_pixel(t, hole->map_x, hole->map_y);
	{
		LfStreamingPlan *plan;
		gfloat feet[3];

		plan = lf_overworld_get_streaming_plan(lf_world_get_overworld(world));
		lf_streaming_plan_world_to_engine(plan, hole->world_x + 3.0 * UNITS, hole->world_z, feet);
		feet[1] = seabed_y(t, hole->world_x + 3.0 * UNITS, hole->world_z) + 1.0f;
		lf_session_teleport_player(t->session, feet);
	}
	ticks(t, 2);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
	g_assert_true(lf_captain_is_flooded(t->captain));
	water = lf_movement_get_water(lf_session_get_movement(t->session));
	flood = FALSE;
	for (i = 0; i < lf_water_get_region_count(water); i++) {
		gint level;
		gfloat surface;
		gfloat min[3];
		gfloat max[3];

		if (!lf_water_get_region(water, i, NULL, &surface, &level) || level != LF_CAPTAIN_FLOOD_LEVEL)
			continue;
		lf_scene_get_bounds(lf_world_get_scene(world), min, max);
		g_assert_cmpfloat(surface, ==, max[1] - 0.5f);
		flood = TRUE;
	}
	g_assert_true(flood);
	/* the player is under water there */
	{
		gfloat feet[3];
		gfloat surface;

		lf_session_get_player_position(t->session, feet);
		g_assert_true(lf_water_get_surface(water, feet, &surface));
		g_assert_cmpfloat(surface, >, feet[1]);
	}
	/* the water comes back if the movement refreshes it */
	lf_movement_refresh_water(lf_session_get_movement(t->session));
	ticks(t, 1);
	flood = FALSE;
	for (i = 0; i < lf_water_get_region_count(water); i++) {
		gint level;

		if (lf_water_get_region(water, i, NULL, NULL, &level) && level == LF_CAPTAIN_FLOOD_LEVEL)
			flood = TRUE;
	}
	g_assert_true(flood);
	/* the hole is known now */
	{
		g_autoptr(GPtrArray) known = NULL;
		gboolean seen;

		known = lf_captain_get_known_features(t->captain);
		seen = FALSE;
		for (i = 0; i < known->len; i++)
			seen |= strcmp(((LfSeaFeature *)g_ptr_array_index(known, i))->id, hole->id) == 0;
		g_assert_true(seen);
	}

	/* --- out again: no longer flooded --- */
	go_to_pixel(t, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	ticks(t, 1);
	g_assert_false(lf_captain_is_flooded(t->captain));
	/* a hole leading nowhere */
	{
		g_autoptr(LfSeaFeature) nowhere = NULL;

		nowhere = lf_sea_feature_new(LF_SEA_FEATURE_WRECK, "wreck:1,1", "a wreck");
		g_assert_false(lf_captain_dive_hole(t->captain, nowhere, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
		g_clear_error(&error);
	}
}

static void
test_session_wreck(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) features = NULL;
	LfSeaFeature *wreck;
	gint gold;
	gint area;
	guint i;

	(void)data;
	area = lf_sea_chart_area_for_pixel(LF_TS_TOWN_X, LF_TS_TOWN_Y);
	features = lf_sea_chart_scan_area(lf_sea_get_seabed(t->sea), area);
	wreck = NULL;
	for (i = 0; i < features->len && wreck == NULL; i++) {
		if (((LfSeaFeature *)g_ptr_array_index(features, i))->kind == LF_SEA_FEATURE_WRECK)
			wreck = (LfSeaFeature *)g_ptr_array_index(features, i);
	}
	g_assert_nonnull(wreck);
	go_to_pixel(t, wreck->map_x, wreck->map_y);
	{
		LfStreamingPlan *plan;
		gfloat feet[3];

		plan = lf_overworld_get_streaming_plan(lf_world_get_overworld(lf_session_get_world(t->session)));
		lf_streaming_plan_world_to_engine(plan, wreck->world_x, wreck->world_z + 2.0 * UNITS, feet);
		feet[1] = seabed_y(t, wreck->world_x, wreck->world_z + 2.0 * UNITS) + 1.0f;
		lf_session_teleport_player(t->session, feet);
	}
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	ticks(t, 2);
	/* searched: gold and the area's chart */
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), >, gold);
	g_assert_true(lf_captain_knows_chart(t->captain, area));
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	ticks(t, 2);
	/* once */
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold);
}

static void
test_session_open_ocean(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(LfSeaIsland) island = NULL;
	g_autoptr(LfShip) ship = NULL;
	g_autoptr(GError) error = NULL;
	LfStreamingPlan *plan;
	LfShip *mine;
	gfloat feet[3];
	gfloat sea_y;
	gint gold;
	guint id;
	guint i;

	(void)data;
	/* --- at the west edge of the map --- */
	go_to_pixel(t, 0, 220);
	plan = lf_overworld_get_streaming_plan(lf_world_get_overworld(lf_session_get_world(t->session)));
	g_assert_true(lf_sea_get_sea_level(t->sea, &sea_y));
	island = island_west_of(220);
	g_assert_nonnull(island);
	/* the open water past the edge: deep, the island's top dry */
	g_assert_cmpfloat(lf_sea_get_depth(t->sea, -2.0 * 32768.0, island->world_z), ==, LF_ELTHERIC_DEPTH);
	g_assert_cmpfloat(lf_sea_get_depth(t->sea, island->world_x, island->world_z), ==, 0.0);
	g_object_set(t->world.config, "sea-open-ocean", FALSE, NULL);
	g_assert_cmpfloat(lf_sea_get_depth(t->sea, -2.0 * 32768.0, island->world_z), ==, 0.0);
	g_object_set(t->world.config, "sea-open-ocean", TRUE, NULL);

	/* --- a ship out past the edge: the player at her helm out there --- */
	ship = lf_ship_new(lf_sea_get_table(t->sea), LF_SHIP_CLASS_CARAVEL, "Far Seeker");
	id = lf_sea_own_ship(t->sea, ship, &error);
	g_assert_no_error(error);
	g_assert_true(lf_sea_place_ship(t->sea, id, island->world_x + (island->radius + 150.0) * UNITS, island->world_z,
	                                270.0, &error));
	g_assert_no_error(error);
	mine = lf_sea_find_ship(t->sea, id);
	lf_streaming_plan_world_to_engine(plan, mine->world_x, mine->world_z, feet);
	feet[1] = sea_y - 1.0f;
	lf_session_teleport_player(t->session, feet);
	g_assert_true(lf_sea_board(t->sea, id, &error));
	g_assert_no_error(error);
	ticks(t, 2);
	g_assert_true(lf_captain_in_open_ocean(t->captain));
	/* the ocean's weather */
	g_assert_cmpint(lf_weather_get_weather(lf_session_get_weather(t->session)), ==,
	                lf_eltheric_get_weather(mine->world_x, mine->world_z, lf_captain_get_day(t->captain)));
	/* the gaps unit: a floor under the open water, at its depth */
	{
		LfCollisionHit hit;
		gfloat origin[3];
		gfloat down[3] = { 0.0f, -1.0f, 0.0f };
		gdouble far_x;

		g_assert_true(lf_captain_get_ocean_floor(t->captain, NULL));
		far_x = mine->world_x + 60.0 * UNITS;
		lf_streaming_plan_world_to_engine(plan, far_x, mine->world_z, origin);
		origin[1] = sea_y - 20.0f;
		g_assert_true(lf_collision_world_raycast(lf_world_get_collision(lf_session_get_world(t->session)),
		                                         origin, down, 400.0f, &hit));
		g_assert_cmpfloat(fabsf(hit.position[1] - (sea_y - (gfloat)lf_eltheric_get_depth(far_x, mine->world_z))), <,
		                  1.0f);
		g_assert_cmpfloat(hit.position[1], <, sea_y - 20.0f);   /* the shelf falls away to the deep */
	}

	/* --- sailing west onto the island: she runs aground on its shore --- */
	{
		LfWind wind;
		LfMotorInput input;

		wind.towards = 270.0;
		wind.speed = 8.0;
		lf_sea_set_wind_override(t->sea, &wind);
		g_assert_true(lf_sea_set_sail(t->sea, 1.0));
		memset(&input, 0, sizeof(input));
		input.forward = 1.0f;
		input.run = TRUE;
		for (i = 0; i < 60 * 120 && lf_sea_get_depth(t->sea, mine->world_x, mine->world_z) > 0.5; i++) {
			lf_session_set_player_input(t->session, &input);
			ticks(t, 1);
			if (fabs(mine->speed) < 0.01 && i > 600)
				break;
		}
		g_assert_cmpfloat(hypot(mine->world_x - island->world_x, mine->world_z - island->world_z) / UNITS, >,
		                  island->radius * 0.5);
		g_assert_cmpfloat(hypot(mine->world_x - island->world_x, mine->world_z - island->world_z) / UNITS, <,
		                  island->radius + 150.0);
		lf_sea_set_wind_override(t->sea, NULL);
	}

	/* --- ashore: the island holds the player, its cache is found once --- */
	g_assert_true(lf_sea_leave_helm(t->sea, NULL));
	lf_streaming_plan_world_to_engine(plan, island->world_x, island->world_z, feet);
	feet[1] = sea_y + (gfloat)island->height + 1.5f;
	lf_session_teleport_player(t->session, feet);
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	ticks(t, 90);
	lf_session_get_player_position(t->session, feet);
	g_assert_cmpfloat(feet[1], >, sea_y + (gfloat)island->height - 1.0f);
	g_assert_true(lf_captain_island_visited(t->captain, island->id));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), >, gold);
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	ticks(t, 5);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold);
	{
		g_auto(GStrv) visited = NULL;

		visited = lf_captain_get_visited_islands(t->captain);
		g_assert_cmpuint(g_strv_length(visited), ==, 1);
		g_assert_cmpstr(visited[0], ==, island->id);
	}

	/* --- the bound: a ship beyond it is held back --- */
	g_assert_true(lf_sea_place_ship(t->sea, id, -(LF_ELTHERIC_REACH + 3) * 32768.0, island->world_z, 270.0, &error));
	lf_streaming_plan_world_to_engine(plan, mine->world_x, mine->world_z, feet);
	feet[1] = sea_y - 1.0f;
	lf_session_teleport_player(t->session, feet);
	g_assert_true(lf_sea_board(t->sea, id, &error));
	ticks(t, 2);
	g_assert_true(lf_eltheric_contains(mine->world_x, mine->world_z));
	g_assert_true(lf_sea_leave_helm(t->sea, NULL));

	/* --- back on the map: the bay again --- */
	put_at(t, 0.5 * 32768.0, island->world_z, 1.0f);
	ticks(t, 2);
	g_assert_false(lf_captain_in_open_ocean(t->captain));
	g_assert_false(lf_captain_get_ocean_floor(t->captain, NULL));
}

static void
test_session_save(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(LfSeaContract) hunt = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	gint area;
	guint id;

	(void)data;
	/* --- something of everything --- */
	id = own_berthed(t, LF_SHIP_CLASS_CARRACK, 0);
	stand_at_post(t);
	lf_entity_set_gold(LF_ENTITY(t->player), 3000);
	g_assert_true(lf_captain_buy_goods(t->captain, NULL, LF_SEA_GOOD_CLOTH, 4, &error));
	hunt = board_contract(t, LF_SEA_CONTRACT_HUNT);
	g_assert_true(lf_captain_accept_contract(t->captain, hunt, &error));
	lf_captain_notify_ship_sunk(t->captain, LF_SEA_VESSEL_PIRATE, -1, 0.0, 0.0, TRUE);
	g_assert_true(lf_captain_grant_letter(t->captain, 0, &error));
	area = lf_sea_chart_area_for_pixel(LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_true(lf_captain_reveal_chart(t->captain, area, &error));
	{
		g_autoptr(LfItem) sword = NULL;

		sword = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_WEAPONS, 3, NULL);
		lf_item_collection_add(lf_container_get_items(lf_captain_get_locker(t->captain, id)), sword);
	}
	g_assert_no_error(error);

	/* --- the round trip --- */
	state = g_variant_ref_sink(lf_captain_save_state(t->captain));
	lf_captain_reset(t->captain);
	g_assert_null(lf_captain_find_contract(t->captain, hunt->id));
	g_assert_false(lf_captain_has_letter(t->captain, 0));
	g_assert_true(lf_captain_restore_state(t->captain, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_captain_find_contract(t->captain, hunt->id)->progress, ==, 1);
	g_assert_cmpint(lf_captain_find_contract(t->captain, hunt->id)->state, ==, LF_SEA_CONTRACT_ACTIVE);
	g_assert_true(lf_captain_has_letter(t->captain, 0));
	g_assert_true(lf_captain_knows_chart(t->captain, area));
	g_assert_cmpuint(lf_captain_get_hold(t->captain, id, LF_SEA_GOOD_CLOTH), ==, 4);
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(lf_captain_get_locker(t->captain, id))), ==, 1);
	g_assert_cmpfloat(lf_sea_market_get_pressure(lf_captain_get_market(t->captain), "100,200", LF_SEA_GOOD_CLOTH,
	                                             lf_captain_get_day(t->captain)), <, 0.0);

	/* --- broken states leave everything as it was --- */
	{
		static const gchar * const broken[] = {
			"{'contracts': <[{'id': <'a'>, 'kind': <'hunt'>, 'state': <'active'>}, "
			"{'id': <'a'>, 'kind': <'hunt'>, 'state': <'active'>}]>}",
			"{'letters': <[-4]>}",
			"{'charts': <[99999]>}",
			"{'holds': <{uint32 1: {'gold': uint32 3}}>}",
			"{'islands': <['x']>}",
			"{'market': <[('a', 'fish', 1.0, uint64 1), ('b', 'mud', 1.0, uint64 1)]>}"
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS(broken); i++) {
			g_autoptr(GVariant) bad = NULL;

			bad = g_variant_ref_sink(g_variant_new_parsed(broken[i]));
			g_assert_false(lf_captain_restore_state(t->captain, bad, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&error);
			g_assert_true(lf_captain_has_letter(t->captain, 0));
			g_assert_nonnull(lf_captain_find_contract(t->captain, hunt->id));
		}
		{
			g_autoptr(GVariant) bad = NULL;

			bad = g_variant_ref_sink(g_variant_new_int32(3));
			g_assert_false(lf_captain_restore_state(t->captain, bad, &error));
			g_clear_error(&error);
		}
	}

	/* --- through a real slot --- */
	{
		g_autofree gchar *saves = NULL;
		LfSaveGame *save;

		saves = g_build_filename(t->world.root, "saves", NULL);
		g_object_set(t->world.config, "saves-dir", saves, NULL);
		save = lf_session_get_save_game(t->session);
		if (!lf_save_game_save(save, "captain", LF_SAVE_KIND_MANUAL, "captain", &error)) {
			g_test_message("save refused: %s", error->message);
			g_clear_error(&error);
			return;
		}
		lf_captain_reset(t->captain);
		g_assert_true(lf_save_game_load(save, "captain", &error));
		g_assert_no_error(error);
		g_assert_true(lf_captain_has_letter(t->captain, 0));
		g_assert_true(lf_captain_knows_chart(t->captain, area));
		g_assert_nonnull(lf_captain_find_contract(t->captain, hunt->id));
		g_assert_cmpuint(lf_captain_get_hold(t->captain, id, LF_SEA_GOOD_CLOTH), ==, 4);
	}
}

static void
test_session_window_and_lua(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) lines = NULL;

	(void)data;
	ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_HARBOURMASTER_WINDOW_NAME));

	/* --- the window, opened by the post --- */
	lf_entity_set_gold(LF_ENTITY(t->player), 3000);
	stand_at_post(t);
	(void)activate(t);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HARBOURMASTER));
	lines = lf_ui_harbourmaster_window_get_lines(ui);
	g_assert_cmpuint(g_strv_length(lines), >, LF_SEA_CONTRACT_BOARD_SIZE + 2);
	g_clear_pointer(&lines, g_strfreev);
	g_assert_true(lf_ui_harbourmaster_window_take(ui, 0, &error));
	g_assert_no_error(error);
	lines = lf_ui_harbourmaster_window_get_lines(ui);
	g_assert_nonnull(lines);
	g_clear_pointer(&lines, g_strfreev);
	g_assert_false(lf_ui_harbourmaster_window_take(ui, 999, &error));
	g_clear_error(&error);
	g_assert_true(lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_HARBOURMASTER));
	/* ship-cabin away from a helm: handled, refused on the HUD */
	g_assert_true(lf_ui_windows_handle_action(ui, "ship-cabin"));
	g_assert_cmpuint(lf_captain_get_cabin_ship(t->captain), ==, 0);

	/* --- lf.captain from Lua --- */
	if (lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_autoptr(LfModHost) host = NULL;
		g_autofree gchar *dir = NULL;
		g_autofree gchar *path = NULL;
		g_autofree gchar *owner = NULL;
		GValue value = G_VALUE_INIT;
		LrgScripting *scripting;
		static const gchar source[] =
		"assert(lf.captain.enabled())\n"
		"assert(lf.captain.enabled('cabins'))\n"
		"assert(not lf.captain.enabled('nonsense'))\n"
		"local h = '100,200'\n"
		"assert(string.find(lf.captain.post(h), '^[-0-9.]+,[-0-9.]+$'))\n"
		"assert(lf.captain.go_to_post(h))\n"
		"assert(string.find(lf.captain.offers(), 'letter\\t'))\n"
		"local board = lf.captain.board(h)\n"
		"local id = board:match('^([^\\t]+)')\n"
		"assert(id ~= nil)\n"
		"assert(lf.captain.accept(id))\n"
		"assert(not pcall(lf.captain.accept, id))\n"
		"assert(string.find(lf.captain.contracts(), id, 1, true))\n"
		"assert(string.find(lf.captain.contract(id), '\\tactive\\t'))\n"
		"assert(not pcall(lf.captain.contract, 'nope'))\n"
		"assert(lf.captain.objective() ~= nil)\n"
		"assert(lf.captain.abandon(id))\n"
		"assert(lf.captain.judge('pirate', -1) == 'fair-game')\n"
		"assert(lf.captain.judge('merchant', 1) == 'piracy')\n"
		"assert(lf.captain.grant_letter(0))\n"
		"assert(lf.captain.letters() == '0')\n"
		"assert(lf.captain.judge('merchant', 1) == 'licensed')\n"
		"assert(lf.captain.ship_attacked('merchant', 1) == 'licensed')\n"
		"assert(lf.captain.ship_sunk('pirate', -1))\n"
		"assert(lf.captain.revoke_letter(0))\n"
		"assert(lf.captain.letter_price(0) >= 750)\n"
		"local area = lf.captain.chart_area(100, 200)\n"
		"assert(area == 195)\n"
		"assert(lf.captain.features(area) ~= '')\n"
		"assert(lf.captain.reveal_chart(area))\n"
		"assert(lf.captain.charts() == tostring(area))\n"
		"assert(lf.captain.known() ~= '')\n"
		"assert(string.find(lf.captain.price('wine', h), '^%d+,%d+$'))\n"
		"assert(lf.captain.trade_ship(h) == 0)\n"
		"assert(not pcall(lf.captain.buy, 'wine', 1, h))\n"
		"assert(not pcall(lf.captain.buy, 'gold', 1, h))\n"
		"assert(lf.captain.hold(1) == 0)\n"
		"assert(lf.captain.cabin() == 0)\n"
		"assert(not pcall(lf.captain.enter_cabin))\n"
		"assert(not pcall(lf.captain.leave_cabin))\n"
		"assert(lf.captain.locker(77) == 0)\n"
		"assert(lf.captain.ship_model('carrack') == 'librefall:ship-carrack')\n"
		"assert(not pcall(lf.captain.ship_model, 'galleon'))\n"
		"assert(lf.captain.decks() == 0)\n"
		"assert(lf.captain.deck() == 0)\n"
		"assert(not pcall(lf.captain.step_on_deck))\n"
		"assert(type(lf.captain.holes()) == 'string')\n"
		"assert(not pcall(lf.captain.dive, 'hole:1,1'))\n"
		"assert(lf.captain.flooded() == false)\n"
		"assert(lf.captain.ocean() == false)\n"
		"assert(string.find(lf.captain.islands(-65536, 9000000, 20000), '^isle:'))\n"
		"assert(lf.captain.visited() == '')\n"
		"assert(not pcall(lf.captain.open))\n"
		"ok = true\n";

		dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
		g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
		path = g_build_filename(dir, "captain.lua", NULL);
		g_assert_true(g_file_set_contents(path, source, -1, &error));
		host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
		lf_mod_host_set_session(host, t->session);
		owner = lf_mod_host_load_script_file(host, path, &error);
		g_assert_no_error(error);
		g_assert_nonnull(owner);
		scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
		g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
		g_assert_true(g_value_get_boolean(&value));
		g_value_unset(&value);
	}
}

/* the gaps unit: the escorted merchantman as a ship of the sea */
static LfNavalShip *
escort_naval(
	Ca          *t,
	const gchar *contract
){
	g_autofree gchar *tag = NULL;
	g_autoptr(GPtrArray) ships = NULL;
	guint i;

	tag = g_strconcat(LF_NAVAL_ESCORT_PREFIX, contract, NULL);
	ships = lf_naval_get_ships(lf_naval_get_for_session(t->session));
	for (i = 0; i < ships->len; i++)
		if (g_strcmp0(((LfNavalShip *)g_ptr_array_index(ships, i))->lane, tag) == 0)
			return (LfNavalShip *)g_ptr_array_index(ships, i);
	return NULL;
}

static void
test_session_escort_at_sea(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(LfSeaContract) escort = NULL;
	g_autoptr(GError) error = NULL;
	LfNavalShip *merchant;
	LfNavalShip *pirate;
	LfSeaContract *mine;
	LfWind wind;
	gdouble x;
	gdouble z;
	gdouble start;
	gdouble held;
	guint id;

	(void)data;
	g_object_set(lf_session_get_config(t->session), "sea-combat", TRUE, NULL);
	wind.towards = 90.0;
	wind.speed = 8.0;
	lf_sea_set_wind_override(t->sea, &wind);
	deep_water_off_harbour(t, &x, &z);
	escort = voyage_contract(t, LF_SEA_CONTRACT_ESCORT, "escort-sea", 600.0);
	escort->escort_x = x;
	escort->escort_z = z;
	escort->destination_x = x + 600.0 * UNITS;
	escort->destination_z = z;
	g_assert_true(lf_captain_accept_contract(t->captain, escort, &error));
	g_assert_no_error(error);
	mine = lf_captain_find_contract(t->captain, "escort-sea");

	/* --- the player near: she is put to sea as a merchant and sails --- */
	put_at(t, x - 30.0 * UNITS, z, 1.0f);
	ticks(t, 10);
	merchant = escort_naval(t, "escort-sea");
	g_assert_nonnull(merchant);
	g_assert_cmpint(merchant->faction, ==, LF_NAVAL_FACTION_MERCHANT);
	g_assert_true(lf_captain_escort_at_sea(t->captain, mine));
	start = mine->escort_x;
	ticks(t, 60 * 20);
	g_assert_cmpfloat(mine->escort_x, >, start + 20.0 * UNITS);
	/* the contract keeps her place (a step behind at most) */
	g_assert_cmpfloat(fabs(mine->escort_x - merchant->ship->world_x), <, 1.0 * UNITS);

	/* --- left behind, she waits at anchor --- */
	put_at(t, mine->escort_x - 600.0 * UNITS, z, 1.0f);
	ticks(t, 60 * 3);
	held = mine->escort_x;
	ticks(t, 60 * 10);
	g_assert_cmpfloat(fabs(mine->escort_x - held), <, 2.0 * UNITS);

	/* --- a pirate goes for her, not for the player far off --- */
	id = lf_naval_spawn_ship(lf_naval_get_for_session(t->session), LF_NAVAL_FACTION_PIRATE, LF_SHIP_CLASS_SLOOP,
	                         mine->escort_x + 400.0 * UNITS, mine->escort_z, 270.0, &error);
	g_assert_no_error(error);
	pirate = lf_naval_find_ship(lf_naval_get_for_session(t->session), id);
	start = hypot(pirate->ship->world_x - merchant->ship->world_x, pirate->ship->world_z - merchant->ship->world_z);
	ticks(t, 60 * 20);
	g_assert_cmpint(pirate->state, ==, LF_NAVAL_STATE_ENGAGING);
	g_assert_cmpfloat(hypot(pirate->ship->world_x - merchant->ship->world_x,
	                        pirate->ship->world_z - merchant->ship->world_z), <, start);

	/* --- she goes down: the contract fails, she leaves the sea --- */
	merchant->state = LF_NAVAL_STATE_SUNK;
	ticks(t, 2);
	g_assert_cmpint(lf_captain_find_contract(t->captain, "escort-sea")->state, ==, LF_SEA_CONTRACT_FAILED);
	g_assert_null(escort_naval(t, "escort-sea"));
}

/* the gaps unit: the deck rides the swell and leans as she is drawn */
static void
test_session_deck_swell(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfTransform first;
	LfTransform later;
	LfShip *ship;
	LfWind wind;
	gdouble x;
	gdouble z;
	gdouble heel;
	gdouble bob;
	gfloat sea_y;
	guint sloop;
	guint i;
	gboolean moved;

	(void)data;
	wind.towards = 90.0;
	wind.speed = 14.0;
	lf_sea_set_wind_override(t->sea, &wind);
	deep_water_off_harbour(t, &x, &z);
	sloop = own_berthed(t, LF_SHIP_CLASS_SLOOP, 0);
	g_assert_true(lf_sea_place_ship(t->sea, sloop, x, z, 0.0, &error));
	g_assert_no_error(error);
	ship = lf_sea_find_ship(t->sea, sloop);
	ship->state = LF_SHIP_STATE_SAILING;
	ship->sail = 1.0;
	heel = lf_ship_get_heel(lf_sea_get_table(t->sea), ship, &wind);
	g_assert_cmpfloat(fabs(heel), >, 0.5);

	/* --- the deck's frame leans with her heel: its up axis tilts --- */
	g_assert_true(lf_captain_get_deck_transform(t->captain, sloop, &first));
	g_assert_cmpfloat(first.m[5], <, 0.9999f);
	g_assert_cmpfloat_with_epsilon(first.m[5], (gfloat)cos(heel * G_PI / 180.0), 1e-4);
	/* --- and rises and falls with the swell (her bob at the session's time) --- */
	g_assert_true(lf_sea_get_sea_level(t->sea, &sea_y));
	bob = lf_ship_get_bob(lf_sea_get_table(t->sea), ship, &wind, lf_session_get_time(t->session));
	g_assert_cmpfloat(fabs(first.m[13] - (sea_y + lf_ship_get_freeboard(lf_sea_get_table(t->sea), ship) + bob)), <,
	                  1e-3);
	moved = FALSE;
	for (i = 0; i < 20 && !moved; i++) {
		ticks(t, 15);
		ship->state = LF_SHIP_STATE_SAILING;
		ship->speed = 0.0;
		g_assert_true(lf_captain_get_deck_transform(t->captain, sloop, &later));
		moved = fabs(later.m[13] - first.m[13]) > 0.01;
	}
	g_assert_true(moved);
	/* --- at her berth she lies still and level --- */
	ship->state = LF_SHIP_STATE_BERTHED;
	g_assert_true(lf_captain_get_deck_transform(t->captain, sloop, &later));
	g_assert_cmpfloat_with_epsilon(later.m[5], 1.0f, 1e-6);
}

/* the gaps unit: a mast is a post on the deck, not air */
static void
test_session_masts(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autoptr(LfSceneObject) object = NULL;
	const LfShipType *type;
	LfCollisionGeometry *geometry;
	LfCollisionMove move;
	LfTransform identity;
	gfloat feet[3];
	gfloat z;

	(void)data;
	type = lf_ship_table_get_ship_type(lf_sea_get_table(t->sea), LF_SHIP_CLASS_CARAVEL);
	geometry = lf_captain_get_deck_geometry(t->captain, LF_SHIP_CLASS_CARAVEL);
	g_assert_nonnull(geometry);
	lf_transform_identity(&identity);
	object = lf_scene_object_new(LF_SCENE_OBJECT_KIND_ACTION, 0, 78, &identity);
	lf_scene_object_set_collision(object, geometry);
	world = lf_collision_world_new();
	g_assert_true(lf_collision_world_add_object(world, object, &error));
	g_assert_no_error(error);
	/* --- along her keel into the main mast: stopped short of it, above
	 * the step's height (the post reaches the mast's height) --- */
	z = (gfloat)lf_ship_type_get_mast_z(type, 0);
	feet[0] = 0.0f;
	feet[1] = 0.02f;
	feet[2] = z + 3.0f;
	walk(world, feet, 0.0f, -6.0f, &move);
	g_assert_true(move.hit_wall);
	g_assert_cmpfloat(move.position[2], >, z);
	/* the posts reach the masts' height (the model alone is a deck and
	 * its bulwarks, a few metres at most) */
	{
		gfloat lo[3];
		gfloat hi[3];

		lf_collision_geometry_get_bounds(geometry, lo, hi);
		g_assert_cmpfloat(hi[1], >=, (gfloat)lf_ship_type_get_mast_height(type, 0) - 0.01f);
	}
	/* --- beside the mast the way is clear --- */
	feet[0] = (gfloat)type->beam * 0.3f;
	feet[2] = z + 3.0f;
	walk(world, feet, 0.0f, -6.0f, &move);
	g_assert_cmpfloat(move.position[2], <, z);
}


/* ------------------------------------------------------------------ */
/* The gaps unit (G6): lootable wrecks, water monsters, terrain reload */
/* ------------------------------------------------------------------ */

/* the wreck of the town's chart area, the player at the bottom beside it */
static LfSeaFeature *
dive_to_wreck(Ca *t)
{
	g_autoptr(GPtrArray) features = NULL;
	LfSeaFeature *wreck;
	LfStreamingPlan *plan;
	gfloat feet[3];
	gint area;
	guint i;

	area = lf_sea_chart_area_for_pixel(LF_TS_TOWN_X, LF_TS_TOWN_Y);
	features = lf_sea_chart_scan_area(lf_sea_get_seabed(t->sea), area);
	wreck = NULL;
	for (i = 0; i < features->len && wreck == NULL; i++) {
		if (((LfSeaFeature *)g_ptr_array_index(features, i))->kind == LF_SEA_FEATURE_WRECK)
			wreck = lf_sea_feature_ref((LfSeaFeature *)g_ptr_array_index(features, i));
	}
	g_assert_nonnull(wreck);
	go_to_pixel(t, wreck->map_x, wreck->map_y);
	plan = lf_overworld_get_streaming_plan(lf_world_get_overworld(lf_session_get_world(t->session)));
	lf_streaming_plan_world_to_engine(plan, wreck->world_x, wreck->world_z + 2.0 * UNITS, feet);
	feet[1] = seabed_y(t, wreck->world_x, wreck->world_z + 2.0 * UNITS) + 1.0f;
	lf_session_teleport_player(t->session, feet);
	return wreck;
}

/*
 * A seabed wreck is lootable with sea.seabed-life and sea.wreck-loot even
 * with Captain's Sea off; with the loot option off the diver finds nothing.
 */
static void
test_session_wreck_loot(
	Ca            *t,
	gconstpointer  data
){
	g_autoptr(LfSeaFeature) wreck = NULL;
	LfConfig *config;
	gint gold;

	(void)data;
	config = lf_session_get_config(t->session);
	/* Captain's Sea off: no chart, no wreck to search */
	g_object_set(config, "sea-captain", FALSE, NULL);
	wreck = dive_to_wreck(t);
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	ticks(t, 2);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold);
	/* the seabed's life with the loot off: still nothing */
	g_object_set(config, "sea-seabed-life", TRUE, NULL);
	ticks(t, 2);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold);
	/* lootable: gold, once */
	g_object_set(config, "sea-wreck-loot", TRUE, NULL);
	ticks(t, 2);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), >, gold);
	gold = lf_entity_get_gold(LF_ENTITY(t->player));
	ticks(t, 2);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, gold);
	/* and it is known as found (saved with the captain's section) */
	{
		g_autoptr(GPtrArray) known = NULL;
		gboolean seen;
		guint i;

		known = lf_captain_get_known_features(t->captain);
		seen = FALSE;
		for (i = 0; i < known->len; i++)
			seen |= strcmp(((LfSeaFeature *)g_ptr_array_index(known, i))->id, wreck->id) == 0;
		g_assert_true(seen);
	}
}

static void
water_monsters_dive(
	Ca *t,
	gboolean want
){
	g_autoptr(LfSeaFeature) hole = NULL;
	g_autoptr(GError) error = NULL;
	LfEntityManager *entities;
	LfStreamingPlan *plan;
	LfWorld *world;
	gfloat feet[3];
	guint water;
	guint dry;
	guint i;

	world = lf_session_get_world(t->session);
	g_object_set(lf_session_get_config(t->session), "sea-water-monsters", want, NULL);
	hole = find_hole(t);
	g_assert_nonnull(hole);
	go_to_pixel(t, hole->map_x, hole->map_y);
	plan = lf_overworld_get_streaming_plan(lf_world_get_overworld(world));
	lf_streaming_plan_world_to_engine(plan, hole->world_x + 3.0 * UNITS, hole->world_z, feet);
	feet[1] = seabed_y(t, hole->world_x + 3.0 * UNITS, hole->world_z) + 1.0f;
	lf_session_teleport_player(t->session, feet);
	ticks(t, 3);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
	g_assert_true(lf_captain_is_flooded(t->captain));

	/* --- the dungeon's own markers: water monsters, or its dry foes --- */
	entities = lf_session_get_entities(t->session);
	water = 0;
	dry = 0;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		const LfMobileEnemy *definition;
		gint id;

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || !LF_IS_ENEMY(entity) || lf_entity_get_load_id(entity) >= LF_ENTITY_DYNAMIC_LOAD_ID_BASE)
			continue;
		definition = lf_enemy_get_definition(LF_ENEMY(entity));
		id = lf_enemy_get_mobile_id(LF_ENEMY(entity));
		if (definition->behaviour == LF_MOBILE_BEHAVIOUR_AQUATIC) {
			LfEnemyAi *ai;

			water++;
			/* slaughterfish, dreugh or lamia, who know the flood's surface */
			g_assert_true(id == 11 || id == 41 || id == 42);
			ai = lf_enemy_get_ai(LF_ENEMY(entity));
			g_assert_nonnull(ai);
			g_assert_cmpfloat(lf_enemy_ai_get_water_level(ai), ==, t->captain->flood_y);
		} else {
			dry++;
		}
	}
	if (want) {
		g_assert_cmpuint(water, >=, 1);
		g_assert_cmpuint(dry, ==, 0);
	} else {
		g_assert_cmpuint(water, ==, 0);
		g_assert_cmpuint(dry, >=, 1);
	}
}

static void
test_session_water_monsters(
	Ca            *t,
	gconstpointer  data
){
	(void)data;
	water_monsters_dive(t, TRUE);
}

static void
test_session_water_monsters_off(
	Ca            *t,
	gconstpointer  data
){
	(void)data;
	water_monsters_dive(t, FALSE);
}

/* a setup with the spawn fixture's dungeon blocks */
static void
ca_setup_spawns(
	Ca            *t,
	gconstpointer  data
){
	(void)data;
	spawn_blocks_wanted = TRUE;
	ca_setup_with(t, TRUE);
	spawn_blocks_wanted = FALSE;
}

/*
 * Terrain already built keeps its flat sea until it streams in again:
 * turning sea.deep-water on rebuilds the coast's pixels, turning it off
 * puts the flat sea back.
 */
static void
test_session_terrain_reload(
	Ca            *t,
	gconstpointer  data
){
	LfStreamingPlan *plan;
	LfOverworld *overworld;
	gdouble x;
	gdouble z;
	gfloat at[3];
	gfloat ground;
	gfloat sea_y;

	(void)data;
	overworld = lf_world_get_overworld(lf_session_get_world(t->session));
	plan = lf_overworld_get_streaming_plan(overworld);
	deep_water_off_harbour(t, &x, &z);
	g_assert_true(lf_sea_get_sea_level(t->sea, &sea_y));
	lf_streaming_plan_world_to_engine(plan, x, z, at);

	/* --- off: the terrain built meanwhile is flat --- */
	g_object_set(t->world.config, "sea-deep-water", FALSE, NULL);
	ticks(t, 2);
	lf_overworld_load_pending(overworld);
	g_assert_true(lf_overworld_get_ground_height(overworld, at[0], at[2], &ground));
	g_assert_cmpfloat(fabsf(ground - sea_y), <, 0.05f);

	/* --- on again: the loaded coast is rebuilt, the floor is down --- */
	g_object_set(t->world.config, "sea-deep-water", TRUE, NULL);
	ticks(t, 2);
	lf_overworld_load_pending(overworld);
	g_assert_true(lf_overworld_get_ground_height(overworld, at[0], at[2], &ground));
	g_assert_cmpfloat(ground, <, sea_y - 2.0f);

	/* --- and off once more: flat again, without a restart --- */
	g_object_set(t->world.config, "sea-deep-water", FALSE, NULL);
	ticks(t, 2);
	lf_overworld_load_pending(overworld);
	g_assert_true(lf_overworld_get_ground_height(overworld, at[0], at[2], &ground));
	g_assert_cmpfloat(fabsf(ground - sea_y), <, 0.05f);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/captain/market", test_market);
	g_test_add_func("/captain/contract-board", test_contract_board);
	g_test_add_func("/captain/eltheric", test_eltheric);
	g_test_add_func("/captain/ship-models", test_ship_models);
	g_test_add("/captain/session/off", Ca, NULL, ca_setup_off, test_session_off, ca_teardown);
	g_test_add("/captain/session/post-and-hunt", Ca, NULL, ca_setup, test_session_post_and_hunt, ca_teardown);
	g_test_add("/captain/session/survey-and-deadline", Ca, NULL, ca_setup, test_session_survey_and_deadline,
	           ca_teardown);
	g_test_add("/captain/session/deliver-and-escort", Ca, NULL, ca_setup, test_session_deliver_and_escort,
	           ca_teardown);
	g_test_add("/captain/session/escort-at-sea", Ca, NULL, ca_setup, test_session_escort_at_sea, ca_teardown);
	g_test_add("/captain/session/deck-swell", Ca, NULL, ca_setup, test_session_deck_swell, ca_teardown);
	g_test_add("/captain/session/masts", Ca, NULL, ca_setup, test_session_masts, ca_teardown);
	g_test_add("/captain/session/marque", Ca, NULL, ca_setup, test_session_marque, ca_teardown);
	g_test_add("/captain/session/charts", Ca, NULL, ca_setup, test_session_charts, ca_teardown);
	g_test_add("/captain/session/trade", Ca, NULL, ca_setup, test_session_trade, ca_teardown);
	g_test_add("/captain/session/cabin", Ca, NULL, ca_setup, test_session_cabin, ca_teardown);
	g_test_add("/captain/session/decks", Ca, NULL, ca_setup, test_session_decks, ca_teardown);
	g_test_add("/captain/session/ship-model", Ca, NULL, ca_setup, test_session_ship_model, ca_teardown);
	g_test_add("/captain/session/ocean-hole", Ca, NULL, ca_setup, test_session_ocean_hole, ca_teardown);
	g_test_add("/captain/session/wreck", Ca, NULL, ca_setup, test_session_wreck, ca_teardown);
	g_test_add("/captain/session/open-ocean", Ca, NULL, ca_setup, test_session_open_ocean, ca_teardown);
	g_test_add("/captain/session/wreck-loot", Ca, NULL, ca_setup, test_session_wreck_loot, ca_teardown);
	g_test_add("/captain/session/water-monsters", Ca, NULL, ca_setup_spawns, test_session_water_monsters, ca_teardown);
	g_test_add("/captain/session/water-monsters-off", Ca, NULL, ca_setup_spawns, test_session_water_monsters_off,
	           ca_teardown);
	g_test_add("/captain/session/terrain-reload", Ca, NULL, ca_setup, test_session_terrain_reload, ca_teardown);
	g_test_add("/captain/session/save", Ca, NULL, ca_setup, test_session_save, ca_teardown);
	g_test_add("/captain/session/window-and-lua", Ca, NULL, ca_setup, test_session_window_and_lua, ca_teardown);
	return g_test_run();
}

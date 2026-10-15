/*
 * test-world.c - coordinate and transform tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Expected values follow Unity's documented conventions, which
 * Daggerfall Unity's layout code relies on.
 */

#include <librefall.h>

#define EPS (1e-5f)

static void
assert_point(
	const gfloat *p,
	gfloat        x,
	gfloat        y,
	gfloat        z
){
	g_assert_cmpfloat_with_epsilon(p[0], x, EPS);
	g_assert_cmpfloat_with_epsilon(p[1], y, EPS);
	g_assert_cmpfloat_with_epsilon(p[2], z, EPS);
}

static void
test_unity_euler(void)
{
	const gfloat zero[3] = { 0, 0, 0 };
	const gfloat right[3] = { 1, 0, 0 };
	const gfloat forward[3] = { 0, 0, 1 };
	const gfloat yaw[3] = { 0, 90, 0 };
	const gfloat pitch[3] = { 90, 0, 0 };
	const gfloat both[3] = { 90, 90, 0 };
	const gfloat roll_yaw[3] = { 0, 90, 90 };
	LfTransform t;
	gfloat out[3];

	/* Quaternion.Euler (0, 90, 0) * right == back */
	lf_transform_unity_trs(zero, yaw, NULL, &t);
	lf_transform_apply(&t, right, out);
	assert_point(out, 0, 0, -1);

	/* positive pitch tilts forward downwards */
	lf_transform_unity_trs(zero, pitch, NULL, &t);
	lf_transform_apply(&t, forward, out);
	assert_point(out, 0, -1, 0);

	/* order Z, X, Y: pitch first, then yaw leaves "down" alone */
	lf_transform_unity_trs(zero, both, NULL, &t);
	lf_transform_apply(&t, forward, out);
	assert_point(out, 0, -1, 0);

	/* Z then Y: roll right -> up, yaw keeps up */
	lf_transform_unity_trs(zero, roll_yaw, NULL, &t);
	lf_transform_apply(&t, right, out);
	assert_point(out, 0, 1, 0);
}

static void
test_trs_and_multiply(void)
{
	const gfloat pos[3] = { 10, 20, 30 };
	const gfloat yaw[3] = { 0, 90, 0 };
	const gfloat scale[3] = { 2, 3, 4 };
	const gfloat zero[3] = { 0, 0, 0 };
	const gfloat none[3] = { 0, 0, 0 };
	const gfloat p[3] = { 1, 1, 1 };
	LfTransform t;
	LfTransform parent;
	LfTransform child;
	LfTransform both;
	gfloat out[3];

	/* scale, then rotate, then translate */
	lf_transform_unity_trs(pos, yaw, scale, &t);
	lf_transform_apply(&t, p, out);
	assert_point(out, 10 + 4, 20 + 3, 30 - 2);

	/* parent * child applies the child first (DFU sub-record nesting) */
	lf_transform_unity_trs(pos, none, NULL, &parent);
	lf_transform_unity_trs(zero, yaw, NULL, &child);
	lf_transform_multiply(&parent, &child, &both);
	lf_transform_apply(&both, p, out);
	assert_point(out, 11, 21, 29);

	/* aliasing the output with an operand is allowed */
	lf_transform_multiply(&parent, &child, &parent);
	lf_transform_apply(&parent, p, out);
	assert_point(out, 11, 21, 29);
}

/*
 * Conjugating by the Z mirror must commute with the vertex conversion:
 * converting a placed vertex equals placing the converted vertex.
 */
static void
test_from_unity(void)
{
	const gfloat pos[3] = { 3, 4, 5 };
	const gfloat euler[3] = { 20, 35, -50 };
	const gfloat scale[3] = { 1, 2, 1 };
	const gfloat local_unity[3] = { 0.5f, -1.0f, 2.0f };
	LfTransform unity;
	LfTransform engine;
	gfloat placed_unity[3];
	gfloat expected[3];
	gfloat local_engine[3];
	gfloat got[3];

	lf_transform_unity_trs(pos, euler, scale, &unity);
	lf_transform_from_unity(&unity, &engine);

	lf_transform_apply(&unity, local_unity, placed_unity);
	expected[0] = placed_unity[0];
	expected[1] = placed_unity[1];
	expected[2] = -placed_unity[2];

	local_engine[0] = local_unity[0];
	local_engine[1] = local_unity[1];
	local_engine[2] = -local_unity[2];
	lf_transform_apply(&engine, local_engine, got);
	assert_point(got, expected[0], expected[1], expected[2]);
}

static void
test_to_grl(void)
{
	const gfloat pos[3] = { 7, 8, 9 };
	const gfloat none[3] = { 0, 0, 0 };
	LfTransform t;
	g_autoptr(GrlMatrix) m = NULL;

	lf_transform_unity_trs(pos, none, NULL, &t);
	m = lf_transform_to_grl(&t);
	g_assert_cmpfloat(m->m12, ==, 7.0f);
	g_assert_cmpfloat(m->m13, ==, 8.0f);
	g_assert_cmpfloat(m->m14, ==, 9.0f);
	g_assert_cmpfloat(m->m0, ==, 1.0f);
}

/* expected values computed by hand from DFU's ClimateSwaps rules */
static void
test_climate(void)
{
	/* CityA (12): temperate 312, winter 313, desert never snows */
	g_assert_cmpint(lf_climate_apply(312, 0, LF_CLIMATE_BASE_TEMPERATE, LF_CLIMATE_SEASON_SUMMER), ==, 312);
	g_assert_cmpint(lf_climate_apply(312, 0, LF_CLIMATE_BASE_TEMPERATE, LF_CLIMATE_SEASON_WINTER), ==, 313);
	g_assert_cmpint(lf_climate_apply(312, 0, LF_CLIMATE_BASE_DESERT, LF_CLIMATE_SEASON_WINTER), ==, 12);
	g_assert_cmpint(lf_climate_apply(12, 0, LF_CLIMATE_BASE_SWAMP, LF_CLIMATE_SEASON_SUMMER), ==, 412);

	/* terrain (2) supports rain */
	g_assert_cmpint(lf_climate_apply(302, 0, LF_CLIMATE_BASE_MOUNTAIN, LF_CLIMATE_SEASON_RAIN), ==, 104);

	/* door record 3 and non-climate sets are untouched */
	g_assert_cmpint(lf_climate_apply(374, 3, LF_CLIMATE_BASE_DESERT, LF_CLIMATE_SEASON_WINTER), ==, 374);
	g_assert_cmpint(lf_climate_apply(333, 0, LF_CLIMATE_BASE_DESERT, LF_CLIMATE_SEASON_SUMMER), ==, 333);

	/* castle records above 3 have no winter variant, in any climate */
	g_assert_cmpint(lf_climate_apply(309, 4, LF_CLIMATE_BASE_TEMPERATE, LF_CLIMATE_SEASON_WINTER), ==, 309);
	g_assert_cmpint(lf_climate_apply(309, 2, LF_CLIMATE_BASE_TEMPERATE, LF_CLIMATE_SEASON_WINTER), ==, 310);

	/* swamp has no marble floors; CitySpec keeps its archive */
	g_assert_cmpint(lf_climate_apply(341, 0, LF_CLIMATE_BASE_SWAMP, LF_CLIMATE_SEASON_SUMMER), ==, 341);
	g_assert_cmpint(lf_climate_apply(79, 0, LF_CLIMATE_BASE_SWAMP, LF_CLIMATE_SEASON_WINTER), ==, 80);

	/* nature archives keep their number; snow only where it exists */
	g_assert_cmpint(lf_climate_apply(504, 1, LF_CLIMATE_BASE_DESERT, LF_CLIMATE_SEASON_SUMMER), ==, 504);
	g_assert_cmpint(lf_climate_apply(504, 1, LF_CLIMATE_BASE_TEMPERATE, LF_CLIMATE_SEASON_WINTER), ==, 505);
	g_assert_cmpint(lf_climate_get_nature_archive(LF_CLIMATE_NATURE_DESERT, LF_CLIMATE_SEASON_WINTER), ==, 503);
	g_assert_cmpint(lf_climate_get_nature_archive(LF_CLIMATE_NATURE_MOUNTAINS, LF_CLIMATE_SEASON_WINTER), ==, 511);
	g_assert_cmpint(lf_climate_get_ground_archive(LF_CLIMATE_BASE_SWAMP, LF_CLIMATE_SEASON_RAIN), ==, 404);

	g_assert_true(lf_climate_is_exterior_window(312, 3));
	g_assert_false(lf_climate_is_exterior_window(312, 2));
	g_assert_false(lf_climate_is_exterior_window(210, 3));
	g_assert_true(lf_climate_is_exterior_window(79, 2));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/world/transform/unity-euler", test_unity_euler);
	g_test_add_func("/world/transform/trs-and-multiply", test_trs_and_multiply);
	g_test_add_func("/world/transform/from-unity", test_from_unity);
	g_test_add_func("/world/transform/to-grl", test_to_grl);
	g_test_add_func("/world/climate", test_climate);

	return g_test_run();
}

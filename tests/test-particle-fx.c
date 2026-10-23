/*
 * test-particle-fx.c - mod prefabs' particle systems on libregnum's particles (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The pack-gaps unit (docs/mods/models.org, "Particle systems"): Unity's
 * curves and gradients as librefall evaluates them, and LfParticleFxSet's
 * emitters: placed through the prefab node and the placement, emitting
 * at their rate, moved by the velocity module and gravity, shrinking and
 * fading with the over-lifetime modules, culled by distance, prewarmed,
 * stopping after the duration of a system that does not loop, and the
 * same particles for the same seed every run.  Our own numbers only.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>
#include "world/lf-particle-fx-private.h"

#define EPS (1e-4f)

/* ------------------------------------------------------------------ */
/* curves and gradients                                               */
/* ------------------------------------------------------------------ */

static void
test_curves(void)
{
	LfFxCurve curve;
	LfFxMinMax mm;

	/* no key: 1 */
	memset(&curve, 0, sizeof(curve));
	g_assert_cmpfloat_with_epsilon(lf_fx_curve_evaluate(&curve, 0.3f), 1.0f, EPS);

	/* a straight line 0 -> 2 with matching slopes is linear */
	curve.n_keys = 2;
	curve.keys[0].time = 0.0f;
	curve.keys[0].value = 0.0f;
	curve.keys[0].out_slope = 2.0f;
	curve.keys[1].time = 1.0f;
	curve.keys[1].value = 2.0f;
	curve.keys[1].in_slope = 2.0f;
	g_assert_cmpfloat_with_epsilon(lf_fx_curve_evaluate(&curve, 0.25f), 0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_fx_curve_evaluate(&curve, 0.5f), 1.0f, EPS);
	/* clamped outside the keys */
	g_assert_cmpfloat_with_epsilon(lf_fx_curve_evaluate(&curve, -1.0f), 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_fx_curve_evaluate(&curve, 3.0f), 2.0f, EPS);
	/* flat slopes: a smoothstep, the middle exact */
	curve.keys[0].out_slope = 0.0f;
	curve.keys[1].in_slope = 0.0f;
	g_assert_cmpfloat_with_epsilon(lf_fx_curve_evaluate(&curve, 0.5f), 1.0f, EPS);
	g_assert_cmpfloat(lf_fx_curve_evaluate(&curve, 0.25f), <, 0.5f);
	/* an infinite slope: a step (the first key's value) */
	curve.keys[0].out_slope = INFINITY;
	g_assert_cmpfloat_with_epsilon(lf_fx_curve_evaluate(&curve, 0.9f), 0.0f, EPS);

	/* MinMaxCurve modes */
	memset(&mm, 0, sizeof(mm));
	mm.mode = LF_FX_CURVE_CONSTANT;
	mm.scalar = 3.0f;
	g_assert_cmpfloat_with_epsilon(lf_fx_min_max_evaluate(&mm, 0.5f, 0.9f), 3.0f, EPS);
	mm.mode = LF_FX_CURVE_TWO_CONSTANTS;
	mm.min_scalar = 1.0f;
	g_assert_cmpfloat_with_epsilon(lf_fx_min_max_evaluate(&mm, 0.5f, 0.0f), 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_fx_min_max_evaluate(&mm, 0.5f, 0.5f), 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_fx_min_max_evaluate(&mm, 0.5f, 1.0f), 3.0f, EPS);
	mm.mode = LF_FX_CURVE_CURVE;
	mm.scalar = 2.0f;
	mm.max_curve.n_keys = 2;
	mm.max_curve.keys[0].value = 1.0f;
	mm.max_curve.keys[0].out_slope = -1.0f;
	mm.max_curve.keys[1].time = 1.0f;
	mm.max_curve.keys[1].value = 0.0f;
	mm.max_curve.keys[1].in_slope = -1.0f;
	g_assert_cmpfloat_with_epsilon(lf_fx_min_max_evaluate(&mm, 0.5f, 0.0f), 1.0f, EPS);
	mm.mode = LF_FX_CURVE_TWO_CURVES;
	mm.min_curve.n_keys = 0;   /* 1 everywhere */
	g_assert_cmpfloat_with_epsilon(lf_fx_min_max_evaluate(&mm, 0.5f, 0.0f), 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_fx_min_max_evaluate(&mm, 0.5f, 1.0f), 1.0f, EPS);
}

static void
test_gradients(void)
{
	LfFxMinMaxGradient mg;
	LfFxGradient g;
	gfloat rgba[4];

	memset(&g, 0, sizeof(g));
	/* no keys: white, opaque */
	lf_fx_gradient_evaluate(&g, 0.5f, rgba);
	g_assert_cmpfloat_with_epsilon(rgba[0], 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(rgba[3], 1.0f, EPS);

	/* black to white over 0 .. 1, alpha 1 -> 0 from 0.5 */
	g.n_color = 2;
	g.ctime[1] = 1.0f;
	g.color[1][0] = g.color[1][1] = g.color[1][2] = 1.0f;
	g.n_alpha = 2;
	g.alpha[0] = 1.0f;
	g.atime[0] = 0.5f;
	g.alpha[1] = 0.0f;
	g.atime[1] = 1.0f;
	lf_fx_gradient_evaluate(&g, 0.25f, rgba);
	g_assert_cmpfloat_with_epsilon(rgba[0], 0.25f, EPS);
	g_assert_cmpfloat_with_epsilon(rgba[3], 1.0f, EPS);
	lf_fx_gradient_evaluate(&g, 0.75f, rgba);
	g_assert_cmpfloat_with_epsilon(rgba[1], 0.75f, EPS);
	g_assert_cmpfloat_with_epsilon(rgba[3], 0.5f, EPS);
	/* fixed: the key at or after t */
	g.fixed = TRUE;
	lf_fx_gradient_evaluate(&g, 0.25f, rgba);
	g_assert_cmpfloat_with_epsilon(rgba[0], 1.0f, EPS);

	/* MinMaxGradient: two colours lerped by the particle's random */
	memset(&mg, 0, sizeof(mg));
	mg.mode = LF_FX_GRADIENT_TWO_COLORS;
	mg.min_color[0] = 0.0f;
	mg.max_color[0] = 1.0f;
	mg.min_color[3] = mg.max_color[3] = 1.0f;
	lf_fx_min_max_gradient_evaluate(&mg, 0.0f, 0.25f, rgba);
	g_assert_cmpfloat_with_epsilon(rgba[0], 0.25f, EPS);
	mg.mode = LF_FX_GRADIENT_COLOR;
	lf_fx_min_max_gradient_evaluate(&mg, 0.0f, 0.25f, rgba);
	g_assert_cmpfloat_with_epsilon(rgba[0], 1.0f, EPS);
}

/* ------------------------------------------------------------------ */
/* emitters                                                           */
/* ------------------------------------------------------------------ */

/* smoke rising at 1 m/s, 10 a second, 2 s each, from a point */
static LfParticleFxDef *
smoke_def(
	const gfloat *node,
	gboolean      looping,
	gboolean      prewarm
){
	LfParticleFxParams p;
	gfloat identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

	lf_particle_fx_params_init(&p);
	p.duration = 1.0f;
	p.looping = looping;
	p.prewarm = prewarm;
	p.world_space = TRUE;
	p.start_lifetime.scalar = p.start_lifetime.min_scalar = 2.0f;
	p.start_speed.scalar = p.start_speed.min_scalar = 0.0f;
	p.rate.scalar = p.rate.min_scalar = 10.0f;
	p.shape = LF_FX_SHAPE_POINT;
	p.velocity_enabled = TRUE;
	p.velocity_world = TRUE;
	p.velocity[1].scalar = 1.0f;
	/* size 1 -> 0 over the lifetime */
	p.size_enabled = TRUE;
	p.size.mode = LF_FX_CURVE_CURVE;
	p.size.scalar = 1.0f;
	p.size.max_curve.n_keys = 2;
	p.size.max_curve.keys[0].value = 1.0f;
	p.size.max_curve.keys[0].out_slope = -1.0f;
	p.size.max_curve.keys[1].time = 1.0f;
	p.size.max_curve.keys[1].in_slope = -1.0f;
	return lf_particle_fx_def_new(&p, node != NULL ? node : identity, NULL, NULL, "smoke");
}

typedef struct {
	GArray *positions;   /* gfloat x 5: position, size, alpha */
	gfloat  max_up;
} Collect;

static void
collect(
	const LrgParticle *p,
	gpointer           user_data
){
	Collect *c;
	gfloat v[5];

	c = (Collect *)user_data;
	v[0] = p->position_x;
	v[1] = p->position_y;
	v[2] = p->position_z;
	v[3] = p->size;
	v[4] = p->color_a;
	g_array_append_vals(c->positions, v, 5);
}

/* the particles of @set as floats (position, size, alpha each) */
static GArray *
snapshot(LfParticleFxSet *set)
{
	Collect c;

	c.positions = g_array_new(FALSE, FALSE, sizeof(gfloat));
	lf_particle_fx_set_foreach(set, collect, &c);
	return c.positions;
}

static void
translate(
	LfTransform *t,
	gfloat       x,
	gfloat       y,
	gfloat       z
){
	lf_transform_identity(t);
	t->m[12] = x;
	t->m[13] = y;
	t->m[14] = z;
}

static void
test_emit(void)
{
	g_autoptr(LfParticleFxDef) def = NULL;
	g_autoptr(GArray) first = NULL;
	g_autoptr(GArray) again = NULL;
	g_autoptr(GArray) other = NULL;
	LfParticleFxSet *set;
	LfParticleFxSet *twin;
	LfTransform place;
	const gfloat eye[3] = { 10.0f, 0.0f, 0.0f };
	gfloat at[3];
	gfloat youngest;
	gfloat oldest;
	guint n;
	guint i;
	guint s;

	def = smoke_def(NULL, TRUE, FALSE);
	set = lf_particle_fx_set_new();
	translate(&place, 10.0f, 2.0f, -5.0f);
	g_assert_cmpuint(lf_particle_fx_set_add(set, def, &place, 42), ==, 0);
	g_assert_cmpuint(lf_particle_fx_set_get_emitter_count(set), ==, 1);
	g_assert_cmpuint(lf_particle_fx_set_get_system_count(set), ==, 1);
	g_assert_true(lf_particle_fx_set_get_emitter(set, 0, at, &n));
	g_assert_cmpfloat_with_epsilon(at[0], 10.0f, EPS);
	g_assert_cmpfloat_with_epsilon(at[1], 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon(at[2], -5.0f, EPS);
	g_assert_cmpuint(n, ==, 0);

	/* 1.5 s at 10 a second, 2 s each: 14 .. 15 alive */
	for (s = 0; s < 90; s++)
		lf_particle_fx_set_step(set, 1.0f / 60.0f, eye, LF_PARTICLE_FX_CULL_DISTANCE);
	n = lf_particle_fx_set_get_particle_count(set);
	g_assert_cmpuint(n, >=, 13);
	g_assert_cmpuint(n, <=, 16);
	g_assert_cmpuint(lf_particle_fx_set_get_active_emitter_count(set), ==, 1);
	first = snapshot(set);
	g_assert_cmpuint(first->len, ==, n * 5);
	youngest = 1e9f;
	oldest = -1e9f;
	for (i = 0; i < n; i++) {
		const gfloat *v = &g_array_index(first, gfloat, i * 5);

		/* straight up from the emitter at 1 m/s, shrinking as they rise */
		g_assert_cmpfloat_with_epsilon(v[0], 10.0f, 1e-3f);
		g_assert_cmpfloat_with_epsilon(v[2], -5.0f, 1e-3f);
		g_assert_cmpfloat(v[1], >=, 2.0f - 1e-3f);
		g_assert_cmpfloat(v[1], <=, 3.6f);
		g_assert_cmpfloat_with_epsilon(v[3], 1.0f - (v[1] - 2.0f) / 2.0f, 0.06f);
		youngest = MIN(youngest, v[1]);
		oldest = MAX(oldest, v[1]);
	}
	g_assert_cmpfloat(oldest - youngest, >, 1.0f);

	/* the same seed, the same steps: the same particles */
	twin = lf_particle_fx_set_new();
	(void)lf_particle_fx_set_add(twin, def, &place, 42);
	for (s = 0; s < 90; s++)
		lf_particle_fx_set_step(twin, 1.0f / 60.0f, eye, LF_PARTICLE_FX_CULL_DISTANCE);
	again = snapshot(twin);
	g_assert_cmpuint(again->len, ==, first->len);
	g_assert_cmpmem(again->data, again->len * sizeof(gfloat), first->data, first->len * sizeof(gfloat));

	/* a sphere shape draws its randoms from the seed: another seed differs */
	{
		g_autoptr(LfParticleFxDef) round = NULL;
		g_autoptr(GArray) one = NULL;
		g_autoptr(GArray) two = NULL;
		LfParticleFxParams p;
		LfParticleFxSet *a;
		LfParticleFxSet *b;
		gfloat identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

		lf_particle_fx_params_init(&p);
		p.shape = LF_FX_SHAPE_SPHERE;
		p.radius = 1.0f;
		p.radius_thickness = 0.0f;   /* from the surface */
		p.start_speed.scalar = p.start_speed.min_scalar = 1.0f;
		round = lf_particle_fx_def_new(&p, identity, NULL, NULL, "round");
		a = lf_particle_fx_set_new();
		b = lf_particle_fx_set_new();
		(void)lf_particle_fx_set_add(a, round, &place, 1);
		(void)lf_particle_fx_set_add(b, round, &place, 2);
		lf_particle_fx_set_step(a, 0.5f, eye, LF_PARTICLE_FX_CULL_DISTANCE);
		lf_particle_fx_set_step(b, 0.5f, eye, LF_PARTICLE_FX_CULL_DISTANCE);
		one = snapshot(a);
		two = snapshot(b);
		g_assert_cmpuint(one->len, >, 0);
		g_assert_true(one->len != two->len ||
		              memcmp(one->data, two->data, one->len * sizeof(gfloat)) != 0);
		/* on the sphere (1 m) and moving out from it */
		for (i = 0; i < one->len / 5; i++) {
			const gfloat *v = &g_array_index(one, gfloat, i * 5);
			gfloat d;

			d = sqrtf((v[0] - 10.0f) * (v[0] - 10.0f) + (v[1] - 2.0f) * (v[1] - 2.0f) +
			          (v[2] + 5.0f) * (v[2] + 5.0f));
			g_assert_cmpfloat(d, >=, 1.0f - 1e-3f);
			g_assert_cmpfloat(d, <=, 1.6f);
		}
		lf_particle_fx_set_free(a);
		lf_particle_fx_set_free(b);
	}

	/* a step with a bad delta changes nothing */
	lf_particle_fx_set_step(set, NAN, eye, LF_PARTICLE_FX_CULL_DISTANCE);
	lf_particle_fx_set_step(set, -1.0f, eye, LF_PARTICLE_FX_CULL_DISTANCE);
	other = snapshot(set);
	g_assert_cmpmem(other->data, other->len * sizeof(gfloat), first->data, first->len * sizeof(gfloat));

	lf_particle_fx_set_free(twin);
	lf_particle_fx_set_free(set);
}

/* beyond the cull distance nothing is emitted; the last fifth fades */
static void
test_cull(void)
{
	g_autoptr(LfParticleFxDef) def = NULL;
	LfParticleFxSet *set;
	LfTransform place;
	gfloat far[3] = { 1000.0f, 0.0f, 0.0f };
	gfloat edge[3];
	guint s;

	def = smoke_def(NULL, TRUE, FALSE);
	set = lf_particle_fx_set_new();
	translate(&place, 0.0f, 0.0f, 0.0f);
	(void)lf_particle_fx_set_add(set, def, &place, 3);
	for (s = 0; s < 60; s++)
		lf_particle_fx_set_step(set, 1.0f / 60.0f, far, LF_PARTICLE_FX_CULL_DISTANCE);
	g_assert_cmpuint(lf_particle_fx_set_get_particle_count(set), ==, 0);
	g_assert_cmpuint(lf_particle_fx_set_get_active_emitter_count(set), ==, 0);

	/* near the edge: emitting, the particles faded */
	edge[0] = LF_PARTICLE_FX_CULL_DISTANCE * 0.95f;
	edge[1] = 0.0f;
	edge[2] = 0.0f;
	for (s = 0; s < 60; s++)
		lf_particle_fx_set_step(set, 1.0f / 60.0f, edge, LF_PARTICLE_FX_CULL_DISTANCE);
	g_assert_cmpuint(lf_particle_fx_set_get_particle_count(set), >, 0);
	{
		g_autoptr(GArray) v = snapshot(set);
		guint i;

		for (i = 0; i < v->len / 5; i++)
			g_assert_cmpfloat(g_array_index(v, gfloat, i * 5 + 4), <, 0.5f);
	}
	lf_particle_fx_set_free(set);
}

/* prewarm: the first step finds a duration's particles already; a system
 * that does not loop stops after its duration and its particles die */
static void
test_prewarm_and_duration(void)
{
	g_autoptr(LfParticleFxDef) warm = NULL;
	g_autoptr(LfParticleFxDef) once = NULL;
	LfParticleFxSet *set;
	LfTransform place;
	const gfloat eye[3] = { 0.0f, 0.0f, 0.0f };
	guint s;

	warm = smoke_def(NULL, TRUE, TRUE);
	set = lf_particle_fx_set_new();
	translate(&place, 0.0f, 0.0f, 0.0f);
	(void)lf_particle_fx_set_add(set, warm, &place, 5);
	lf_particle_fx_set_step(set, 0.0f, eye, LF_PARTICLE_FX_CULL_DISTANCE);
	/* one duration (1 s) at 10 a second */
	g_assert_cmpuint(lf_particle_fx_set_get_particle_count(set), >=, 8);
	lf_particle_fx_set_free(set);

	once = smoke_def(NULL, FALSE, FALSE);
	set = lf_particle_fx_set_new();
	(void)lf_particle_fx_set_add(set, once, &place, 5);
	for (s = 0; s < 60; s++)
		lf_particle_fx_set_step(set, 1.0f / 60.0f, eye, LF_PARTICLE_FX_CULL_DISTANCE);
	g_assert_cmpuint(lf_particle_fx_set_get_particle_count(set), >=, 8);
	/* 4 s on: no new ones after the first second, the last gone at 3 s */
	for (s = 0; s < 240; s++)
		lf_particle_fx_set_step(set, 1.0f / 60.0f, eye, LF_PARTICLE_FX_CULL_DISTANCE);
	g_assert_cmpuint(lf_particle_fx_set_get_particle_count(set), ==, 0);
	lf_particle_fx_set_free(set);
}

/* a cone's axis (+Z) through a node turned to point up, a placement
 * turned about Y: the particles fly up; two placements of one definition
 * share one system */
static void
test_cone_through_node(void)
{
	g_autoptr(LfParticleFxDef) def = NULL;
	g_autoptr(GArray) v = NULL;
	LfParticleFxParams p;
	LfParticleFxSet *set;
	LfTransform place;
	LfTransform second;
	const gfloat eye[3] = { 0.0f, 0.0f, 0.0f };
	/* column-major: +Z of the node is Unity +Y (a -90 degree turn about X) */
	const gfloat node[16] = {
		1.0f, 0.0f, 0.0f, 0.0f,
		0.0f, 0.0f, -1.0f, 0.0f,
		0.0f, 1.0f, 0.0f, 0.0f,
		0.0f, 0.5f, 0.0f, 1.0f
	};
	guint i;

	lf_particle_fx_params_init(&p);
	p.shape = LF_FX_SHAPE_CONE;
	p.angle = 0.0f;
	p.radius = 0.0f;
	p.start_speed.scalar = p.start_speed.min_scalar = 4.0f;
	p.rate.scalar = p.rate.min_scalar = 20.0f;
	def = lf_particle_fx_def_new(&p, node, NULL, NULL, "cone");
	g_assert_null(p.skipped);
	set = lf_particle_fx_set_new();
	translate(&place, 3.0f, 0.0f, 0.0f);
	lf_transform_rotation(1, 90.0f, &second);
	second.m[12] = -3.0f;
	(void)lf_particle_fx_set_add(set, def, &place, 9);
	(void)lf_particle_fx_set_add(set, def, &second, 9);
	g_assert_cmpuint(lf_particle_fx_set_get_system_count(set), ==, 1);
	lf_particle_fx_set_step(set, 0.25f, eye, LF_PARTICLE_FX_CULL_DISTANCE);
	v = snapshot(set);
	g_assert_cmpuint(v->len, >, 0);
	for (i = 0; i < v->len / 5; i++) {
		const gfloat *q = &g_array_index(v, gfloat, i * 5);

		/* straight up from 0.5 m, at x 3 or -3 */
		g_assert_cmpfloat_with_epsilon(fabsf(q[0]), 3.0f, 1e-3f);
		g_assert_cmpfloat_with_epsilon(q[2], 0.0f, 1e-3f);
		g_assert_cmpfloat(q[1], >=, 0.5f - 1e-3f);
	}
	lf_particle_fx_set_free(set);
}

/* pack smoke takes a tint: 1 until set, then that colour on every particle */
static void
shade_is(
	const LrgParticle *p,
	gpointer           user_data
){
	const gfloat *want;

	want = (const gfloat *)user_data;
	g_assert_cmpfloat_with_epsilon(p->color_r, want[0], EPS);
	g_assert_cmpfloat_with_epsilon(p->color_g, want[1], EPS);
	g_assert_cmpfloat_with_epsilon(p->color_b, want[2], EPS);
}

static void
test_light(void)
{
	g_autoptr(LfParticleFxDef) def = NULL;
	LfParticleFxSet *set;
	LfTransform place;
	const gfloat eye[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat white[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat shade[3] = { 0.25f, 0.50f, 0.75f };

	def = smoke_def(NULL, TRUE, FALSE);
	set = lf_particle_fx_set_new();
	translate(&place, 0.0f, 0.0f, 0.0f);
	(void)lf_particle_fx_set_add(set, def, &place, 1);
	lf_particle_fx_set_step(set, 0.2f, eye, LF_PARTICLE_FX_CULL_DISTANCE);
	g_assert_cmpuint(lf_particle_fx_set_get_particle_count(set), >, 0);
	lf_particle_fx_set_foreach(set, shade_is, (gpointer)white);
	lf_particle_fx_set_set_light(set, shade);
	lf_particle_fx_set_step(set, 0.2f, eye, LF_PARTICLE_FX_CULL_DISTANCE);
	lf_particle_fx_set_foreach(set, shade_is, (gpointer)shade);
	lf_particle_fx_set_free(set);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/particle-fx/curves", test_curves);
	g_test_add_func("/particle-fx/gradients", test_gradients);
	g_test_add_func("/particle-fx/emit", test_emit);
	g_test_add_func("/particle-fx/cull", test_cull);
	g_test_add_func("/particle-fx/prewarm-and-duration", test_prewarm_and_duration);
	g_test_add_func("/particle-fx/cone-through-node", test_cone_through_node);
	g_test_add_func("/particle-fx/light", test_light);
	return g_test_run();
}
